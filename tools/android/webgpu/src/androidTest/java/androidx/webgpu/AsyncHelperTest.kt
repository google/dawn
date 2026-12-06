/*
 * Copyright 2025 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
package androidx.webgpu

import android.app.ActivityManager
import android.app.ApplicationExitInfo
import android.app.Service
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.ServiceConnection
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.HandlerThread
import android.os.IBinder
import android.os.Looper
import android.os.Message
import android.os.Messenger
import android.os.ParcelFileDescriptor
import android.os.Process
import android.os.RemoteException
import android.os.SystemClock
import android.system.OsConstants
import androidx.annotation.RequiresApi
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.filters.SmallTest
import androidx.test.platform.app.InstrumentationRegistry
import androidx.webgpu.GPU.createGPUInstance
import androidx.webgpu.helper.WebGpu
import androidx.webgpu.helper.createWebGpu
import androidx.webgpu.helper.initLibrary
import java.io.File
import java.nio.ByteBuffer
import java.util.concurrent.CountDownLatch
import java.util.concurrent.Executor
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicReference
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.ExecutorCoroutineDispatcher
import kotlinx.coroutines.Job
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.cancel
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeoutOrNull
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertSame
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Assume.assumeTrue
import org.junit.Test
import org.junit.runner.RunWith

private fun testShaderSource(seed: Int): String = """
        @vertex fn vertexMain(@builtin(vertex_index) i : u32) ->
        @builtin(position) vec4f {
            return vec4f(${seed}.0, 0.0, 0.0, 1.0);
        }
        @fragment fn fragmentMain() -> @location(0) vec4f {
            return vec4f(0.0, ${seed}.0, 0.0, 1.0);
        } """

private fun GPUDevice.createAsyncPipeline(
  shaderSeed: Int,
  onResult: () -> Unit,
  onError: (Exception) -> Unit
) {
  val shaderModule = createShaderModule(
    GPUShaderModuleDescriptor(shaderSourceWGSL = GPUShaderSourceWGSL(testShaderSource(shaderSeed)))
  )
  createRenderPipelineAsync(
    descriptor = GPURenderPipelineDescriptor(
      vertex = GPUVertexState(module = shaderModule),
      fragment = GPUFragmentState(
        module = shaderModule,
        targets = arrayOf(GPUColorTargetState(format = TextureFormat.RGBA8Unorm))
      )
    ),
    callbackExecutor = Executor(Runnable::run),
    callback = object : GPURequestCallback<GPURenderPipeline> {
      override fun onResult(result: GPURenderPipeline) {
        result.close()
        shaderModule.close()
        onResult()
      }

      override fun onError(exception: Exception) {
        shaderModule.close()
        onError(exception)
      }
    }
  )
}

/**
 * Runs unhandled-callback death probes in a separate `:probe` process so tests can verify
 * [ApplicationExitInfo] and native tombstone records in a real Zygote-forked Android app process.
 */
class CallbackAbortProbeService : Service() {
  companion object {
    const val MSG_RUN_PROBE = 1
    const val MSG_PROBE_STARTED = 2
    const val MSG_PROBE_CALLBACK_ENTERED = 3
    const val MSG_PROBE_SKIPPED = 4
    const val MSG_PROBE_SURVIVED = 5
    const val MSG_PROBE_ERROR = 6

    const val EXTRA_MODE = "mode"
    const val EXTRA_DETAIL = "detail"
    const val EXTRA_DEFAULT_HANDLER_CLASS = "default_handler_class"
    const val EXTRA_CALLBACK_THREAD_NAME = "callback_thread_name"

    const val MODE_DEFAULT = "default"
    const val MODE_UNSET = "unset"
    const val MODE_THROWING = "throwing"
    const val MODE_THROWING_THREAD = "throwing-thread"
    const val MODE_BROKEN_TOSTRING = "broken-tostring"

    // Keep probe serialization process-wide so a cached :probe process cannot overlap two Service
    // instances across sequential tests.
    private val started = AtomicBoolean(false)
    private val probeExecutor = Executors.newSingleThreadExecutor { runnable ->
      Thread(runnable, "CallbackAbortProbe")
    }
  }

  private lateinit var messenger: Messenger

  override fun onCreate() {
    super.onCreate()
    messenger =
      Messenger(
        Handler(Looper.getMainLooper()) { msg ->
          if (msg.what != MSG_RUN_PROBE) {
            return@Handler false
          }
          val mode = msg.data.getString(EXTRA_MODE)
          val replyTo = msg.replyTo
          if (started.compareAndSet(false, true)) {
            probeExecutor.execute { runProbe(mode, replyTo) }
          } else {
            sendReply(
              replyTo = replyTo,
              what = MSG_PROBE_ERROR,
              extras = Bundle().apply {
                putString(EXTRA_DETAIL, "A previous probe is still running in :probe process")
              }
            )
          }
          true
        }
      )
  }

  override fun onBind(intent: Intent?): IBinder = messenger.binder

  private fun sendReply(
    replyTo: Messenger?,
    what: Int,
    arg1: Int = 0,
    extras: Bundle? = null
  ) {
    if (replyTo == null) return
    val message = Message.obtain(null, what, arg1, 0)
    if (extras != null) {
      message.data = extras
    }
    runCatching { replyTo.send(message) }
  }

  private fun runProbe(mode: String?, replyTo: Messenger?) {
    val stockHandler = Thread.getDefaultUncaughtExceptionHandler()
    var nonFatalReply: Pair<Int, String>? = null
    try {
      val probeMode = requireNotNull(mode) { "Expected probe mode argument" }
      sendReply(
        replyTo = replyTo,
        what = MSG_PROBE_STARTED,
        arg1 = Process.myPid(),
        extras = Bundle().apply {
          putString(EXTRA_DEFAULT_HANDLER_CLASS, stockHandler?.javaClass?.name)
        }
      )

      when (probeMode) {
        MODE_DEFAULT -> {
          checkNotNull(stockHandler) {
            "Expected stock Android default UncaughtExceptionHandler in :probe process"
          }
        }
        MODE_UNSET,
        MODE_THROWING,
        MODE_THROWING_THREAD,
        MODE_BROKEN_TOSTRING -> Unit
        else -> error("Unknown probe mode: $probeMode")
      }

      val callbackEntered = CompletableDeferred<Unit>()
      val callbackError = AtomicReference<Exception>()
      runBlocking {
        createWebGpu().use { childWebGpu ->
          val backendType = childWebGpu.execute { childWebGpu.adapter.getInfo().backendType }
          if (backendType != BackendType.Vulkan) {
            nonFatalReply =
              MSG_PROBE_SKIPPED to
                ("Expected Vulkan backend in probe service, but got " +
                  BackendType.toString(backendType))
            return@runBlocking
          }

          when (probeMode) {
            MODE_DEFAULT -> Unit
            MODE_UNSET,
            MODE_BROKEN_TOSTRING -> Thread.setDefaultUncaughtExceptionHandler(null)
            MODE_THROWING ->
              Thread.setDefaultUncaughtExceptionHandler { _, _ ->
                throw IllegalArgumentException("Secondary handler failure")
              }
            MODE_THROWING_THREAD ->
              // Install a no-op default handler so that any fallback to
              // defaultUncaughtExceptionHandler when the per-thread handler throws would survive
              // instead of aborting with SIGABRT.
              Thread.setDefaultUncaughtExceptionHandler { _, _ -> }
          }

          childWebGpu.execute {
            childWebGpu.device.createAsyncPipeline(
              shaderSeed = 201,
              onResult = {
                if (probeMode == MODE_THROWING_THREAD) {
                  Thread.currentThread().uncaughtExceptionHandler =
                    Thread.UncaughtExceptionHandler { _, _ ->
                      throw IllegalArgumentException("Per-thread handler failure")
                    }
                }
                sendReply(
                  replyTo = replyTo,
                  what = MSG_PROBE_CALLBACK_ENTERED,
                  arg1 = Process.myPid(),
                  extras = Bundle().apply {
                    putString(EXTRA_CALLBACK_THREAD_NAME, Thread.currentThread().name)
                  }
                )
                callbackEntered.complete(Unit)
                when (probeMode) {
                  MODE_DEFAULT ->
                    throw IllegalStateException("Uncaught callback failure with default handler")
                  MODE_UNSET ->
                    throw IllegalStateException("Uncaught callback failure without default handler")
                  MODE_THROWING -> throw IllegalStateException("Primary callback failure")
                  MODE_THROWING_THREAD ->
                    throw IllegalStateException("Primary per-thread callback failure")
                  MODE_BROKEN_TOSTRING ->
                    throw object : RuntimeException("Callback failure with broken toString") {
                      override fun toString(): String {
                        throw IllegalStateException("toString failure")
                      }
                    }
                  else -> error("Unknown probe mode: $probeMode")
                }
              },
              onError = { exception ->
                callbackError.set(exception)
                callbackEntered.complete(Unit)
              }
            )
          }

          checkNotNull(withTimeoutOrNull(10_000L) { callbackEntered.await() }) {
            "Timed out waiting for async callback in probe service"
          }
          callbackError.get()?.let {
            throw IllegalStateException("Unexpected pipeline error in probe service", it)
          }

          // Enqueue a sequential follow-up task after callbackEntered unblocks so the same
          // DawnWorker thread runs it immediately if ScopedCallbackException returns without
          // terminating the process.
          val followUpDone = CompletableDeferred<Unit>()
          val followUpError = AtomicReference<Exception>()
          childWebGpu.execute {
            childWebGpu.device.createAsyncPipeline(
              shaderSeed = 202,
              onResult = { followUpDone.complete(Unit) },
              onError = { exception ->
                followUpError.set(exception)
                followUpDone.complete(Unit)
              }
            )
          }
          checkNotNull(withTimeoutOrNull(10_000L) { followUpDone.await() }) {
            "Timed out waiting for follow-up async callback in probe service"
          }
          followUpError.get()?.let {
            throw IllegalStateException("Unexpected follow-up pipeline error in probe service", it)
          }
          nonFatalReply =
            MSG_PROBE_SURVIVED to
              "Follow-up async callback completed without process termination"
        }
      }
    } catch (t: Throwable) {
      nonFatalReply = MSG_PROBE_ERROR to t.stackTraceToString()
    } finally {
      // Restore the stock handler and probe lock after childWebGpu.close() has finished and before
      // replying to the test, so unbinding/rebinding a cached :probe process cannot overlap cleanup
      // or observe mutated global handler state.
      Thread.setDefaultUncaughtExceptionHandler(stockHandler)
      started.set(false)
    }
    nonFatalReply?.let { (what, detail) ->
      sendReply(
        replyTo = replyTo,
        what = what,
        extras = Bundle().apply { putString(EXTRA_DETAIL, detail) }
      )
    }
  }
}

private data class TombstoneSummary(
  val pid: Int,
  val tid: Int,
  val signalNumber: Int,
  val signalName: String?,
  val abortMessage: String?,
  val crashingThreadName: String?,
)

private class ProtoWireReader(
  private val bytes: ByteArray,
  start: Int = 0,
  private val end: Int = bytes.size,
) {
  private var pos: Int = start

  fun hasRemaining(): Boolean = pos < end

  fun readVarint(): Long {
    var shift = 0
    var value = 0L
    while (pos < end) {
      val b = bytes[pos++].toInt() and 0xFF
      value = value or ((b and 0x7F).toLong() shl shift)
      if ((b and 0x80) == 0) {
        return value
      }
      shift += 7
      check(shift < 64) { "Malformed protobuf varint at offset $pos" }
    }
    error("Truncated protobuf varint at offset $pos")
  }

  private fun readLength(): Int {
    val len = readVarint()
    check(len in 0L..(end - pos).toLong()) {
      "Invalid protobuf length $len at offset $pos (end=$end)"
    }
    return len.toInt()
  }

  fun readSubReader(): ProtoWireReader {
    val len = readLength()
    val subStart = pos
    pos += len
    return ProtoWireReader(bytes, subStart, pos)
  }

  fun readString(): String {
    val len = readLength()
    val strStart = pos
    pos += len
    return String(bytes, strStart, len, Charsets.UTF_8)
  }

  private fun skipVarint() {
    var shift = 0
    while (pos < end) {
      val b = bytes[pos++].toInt() and 0xFF
      if ((b and 0x80) == 0) {
        return
      }
      shift += 7
      check(shift < 64) { "Malformed protobuf varint at offset $pos" }
    }
    error("Truncated protobuf varint at offset $pos")
  }

  fun skipField(wireType: Int) {
    when (wireType) {
      0 -> skipVarint()
      1 -> {
        check(pos + 8 <= end) { "Truncated 64-bit protobuf field at offset $pos" }
        pos += 8
      }
      2 -> {
        val len = readLength()
        pos += len
      }
      5 -> {
        check(pos + 4 <= end) { "Truncated 32-bit protobuf field at offset $pos" }
        pos += 4
      }
      else -> error("Unsupported protobuf wire type $wireType at offset $pos")
    }
  }
}

/**
 * Decodes the fields used by assertions from an Android protobuf Tombstone stream
 * (`system/core/debuggerd/proto/tombstone.proto`) without pulling in a protobuf dependency.
 */
private fun parseTombstoneSummary(bytes: ByteArray): TombstoneSummary {
  val reader = ProtoWireReader(bytes)
  var pid = 0
  var tid = 0
  var signalNumber = 0
  var signalName: String? = null
  var abortMessage: String? = null
  val threadNames = mutableMapOf<Int, String>()

  while (reader.hasRemaining()) {
    val tag = reader.readVarint()
    val fieldNumber = (tag ushr 3).toInt()
    val wireType = (tag and 0x7L).toInt()
    when {
      fieldNumber == 5 && wireType == 0 -> pid = reader.readVarint().toInt()
      fieldNumber == 6 && wireType == 0 -> tid = reader.readVarint().toInt()
      fieldNumber == 10 && wireType == 2 -> {
        val signalReader = reader.readSubReader()
        while (signalReader.hasRemaining()) {
          val sigTag = signalReader.readVarint()
          val sigField = (sigTag ushr 3).toInt()
          val sigWire = (sigTag and 0x7L).toInt()
          when {
            sigField == 1 && sigWire == 0 -> signalNumber = signalReader.readVarint().toInt()
            sigField == 2 && sigWire == 2 -> signalName = signalReader.readString()
            else -> signalReader.skipField(sigWire)
          }
        }
      }
      // Android 12/12L (API 31-32) libdebuggerd includes the trailing NUL byte from
      // android_set_abort_message() in Tombstone.abort_message; Android 13+ trims it.
      fieldNumber == 14 && wireType == 2 -> abortMessage = reader.readString().trimEnd('\u0000')
      fieldNumber == 16 && wireType == 2 -> {
        val entryReader = reader.readSubReader()
        var entryTid = -1
        var entryName: String? = null
        while (entryReader.hasRemaining()) {
          val entryTag = entryReader.readVarint()
          val entryField = (entryTag ushr 3).toInt()
          val entryWire = (entryTag and 0x7L).toInt()
          when {
            entryField == 1 && entryWire == 0 -> entryTid = entryReader.readVarint().toInt()
            entryField == 2 && entryWire == 2 -> {
              val threadReader = entryReader.readSubReader()
              while (threadReader.hasRemaining()) {
                val threadTag = threadReader.readVarint()
                val threadField = (threadTag ushr 3).toInt()
                val threadWire = (threadTag and 0x7L).toInt()
                if (threadField == 2 && threadWire == 2) {
                  entryName = threadReader.readString()
                } else {
                  threadReader.skipField(threadWire)
                }
              }
            }
            else -> entryReader.skipField(entryWire)
          }
        }
        if (entryTid >= 0 && entryName != null) {
          threadNames[entryTid] = entryName
        }
      }
      else -> reader.skipField(wireType)
    }
  }

  return TombstoneSummary(
    pid = pid,
    tid = tid,
    signalNumber = signalNumber,
    signalName = signalName,
    abortMessage = abortMessage,
    crashingThreadName = threadNames[tid],
  )
}

private data class ProbeStartInfo(
  val pid: Int,
  val defaultHandlerClass: String?,
)

private sealed class ProbeOutcome {
  data object Died : ProbeOutcome()
  data class Skipped(val reason: String) : ProbeOutcome()
  data class Survived(val detail: String) : ProbeOutcome()
  data class Error(val detail: String) : ProbeOutcome()
}

private sealed class ProbeStartOrOutcome {
  data class Started(val info: ProbeStartInfo) : ProbeStartOrOutcome()
  data class EarlyOutcome(val outcome: ProbeOutcome) : ProbeStartOrOutcome()
}

private data class ProbeExitResult(
  val pid: Int,
  val defaultHandlerClass: String?,
  val callbackThreadName: String?,
  val reason: Int,
  val status: Int,
  val tombstone: TombstoneSummary?,
  val hasTraceStream: Boolean,
  val exitHistorySummary: String,
)

private fun executeShellCommand(command: String): String {
  val uiAutomation = InstrumentationRegistry.getInstrumentation().uiAutomation
  return ParcelFileDescriptor.AutoCloseInputStream(uiAutomation.executeShellCommand(command))
    .bufferedReader()
    .use { it.readText().trim() }
}

private fun runShellCommand(command: String) {
  val uiAutomation = InstrumentationRegistry.getInstrumentation().uiAutomation
  ParcelFileDescriptor.AutoCloseInputStream(uiAutomation.executeShellCommand(command)).use { stream
    ->
    val buffer = ByteArray(1024)
    while (stream.read(buffer) != -1) {
      // Drain stdout so the shell command completes before returning.
    }
  }
}

/**
 * Suppresses Android crash dialogs around `:probe` crashes so `ActivityManager` does not block
 * `RuntimeInit.KillApplicationHandler.handleApplicationCrash()` behind an `AppErrorDialog` on
 * awake, unlocked devices when `:probe` crashes repeatedly within `MIN_CRASH_INTERVAL`.
 */
private suspend fun <T> withHiddenErrorDialogs(block: suspend () -> T): T {
  val overrides =
    listOf(
      Triple("global", "hide_error_dialogs", "1"),
      Triple("secure", "anr_show_background", "0"),
    )
  val savedSettings = mutableListOf<Triple<String, String, String?>>()
  for ((namespace, key, desiredValue) in overrides) {
    val previous =
      runCatching { executeShellCommand("settings get $namespace $key") }.getOrNull() ?: continue
    // UiAutomation.executeShellCommand drops stderr and exit code, so empty stdout may indicate a
    // failed command; only literal "null" represents an unset key.
    val isUnset = previous == "null"
    val isValidPrevious = isUnset || (previous.isNotEmpty() && previous.all { it.isDigit() })
    val alreadySatisfied = previous == desiredValue || (desiredValue == "0" && isUnset)
    if (isValidPrevious && !alreadySatisfied) {
      val updated =
        runCatching {
            runShellCommand("settings put $namespace $key $desiredValue")
            executeShellCommand("settings get $namespace $key") == desiredValue
          }
          .getOrDefault(false)
      if (updated) {
        savedSettings.add(Triple(namespace, key, if (isUnset) null else previous))
      }
    }
  }
  try {
    return block()
  } finally {
    for ((namespace, key, previous) in savedSettings.asReversed()) {
      try {
        if (previous == null) {
          runShellCommand("settings delete $namespace $key")
        } else {
          runShellCommand("settings put $namespace $key $previous")
        }
      } catch (_: Throwable) {
        // Best-effort cleanup of test device settings.
      }
    }
  }
}

@RequiresApi(Build.VERSION_CODES.R)
private suspend fun runCallbackAbortProbeService(
  mode: String,
  expectedReason: Int,
): ProbeExitResult = withHiddenErrorDialogs {
  val context = InstrumentationRegistry.getInstrumentation().context
  val activityManager =
    checkNotNull(context.getSystemService(ActivityManager::class.java)) {
      "ActivityManager service is unavailable"
    }

  val serviceConnected = CompletableDeferred<Messenger>()
  val probeStarted = CompletableDeferred<ProbeStartInfo>()
  val callbackEntered = CompletableDeferred<String?>()
  val probeOutcome = CompletableDeferred<ProbeOutcome>()
  val startOrOutcome = CompletableDeferred<ProbeStartOrOutcome>()

  fun completeStarted(info: ProbeStartInfo) {
    probeStarted.complete(info)
    startOrOutcome.complete(ProbeStartOrOutcome.Started(info))
  }

  fun completeOutcome(outcome: ProbeOutcome) {
    probeOutcome.complete(outcome)
    startOrOutcome.complete(ProbeStartOrOutcome.EarlyOutcome(outcome))
  }

  val replyThread = HandlerThread("CallbackAbortProbeReply").apply { start() }
  val unbound = AtomicBoolean(false)
  fun unbindOnce(conn: ServiceConnection) {
    if (unbound.compareAndSet(false, true)) {
      runCatching { context.unbindService(conn) }
    }
  }

  val connection =
    object : ServiceConnection {
      override fun onServiceConnected(name: ComponentName, binder: IBinder) {
        try {
          binder.linkToDeath(
            {
              unbindOnce(this)
              completeOutcome(ProbeOutcome.Died)
            },
            0
          )
        } catch (_: RemoteException) {
          unbindOnce(this)
          completeOutcome(ProbeOutcome.Died)
        }
        serviceConnected.complete(Messenger(binder))
      }

      override fun onServiceDisconnected(name: ComponentName) {
        unbindOnce(this)
        completeOutcome(ProbeOutcome.Died)
      }

      override fun onBindingDied(name: ComponentName) {
        unbindOnce(this)
        completeOutcome(ProbeOutcome.Died)
      }
    }

  var serviceBound = false
  try {
    val replyMessenger =
      Messenger(
        Handler(replyThread.looper) { msg ->
          when (msg.what) {
            CallbackAbortProbeService.MSG_PROBE_STARTED -> {
              completeStarted(
                ProbeStartInfo(
                  pid = msg.arg1,
                  defaultHandlerClass =
                    msg.data.getString(CallbackAbortProbeService.EXTRA_DEFAULT_HANDLER_CLASS),
                )
              )
              true
            }
            CallbackAbortProbeService.MSG_PROBE_CALLBACK_ENTERED -> {
              callbackEntered.complete(
                msg.data.getString(CallbackAbortProbeService.EXTRA_CALLBACK_THREAD_NAME)
              )
              true
            }
            CallbackAbortProbeService.MSG_PROBE_SKIPPED -> {
              completeOutcome(
                ProbeOutcome.Skipped(
                  msg.data.getString(CallbackAbortProbeService.EXTRA_DETAIL)
                    ?: "Probe skipped on unsupported backend"
                )
              )
              true
            }
            CallbackAbortProbeService.MSG_PROBE_SURVIVED -> {
              completeOutcome(
                ProbeOutcome.Survived(
                  msg.data.getString(CallbackAbortProbeService.EXTRA_DETAIL)
                    ?: "Probe survived unexpectedly"
                )
              )
              true
            }
            CallbackAbortProbeService.MSG_PROBE_ERROR -> {
              completeOutcome(
                ProbeOutcome.Error(
                  msg.data.getString(CallbackAbortProbeService.EXTRA_DETAIL)
                    ?: "Unknown probe error"
                )
              )
              true
            }
            else -> false
          }
        }
      )

    val intent = Intent(context, CallbackAbortProbeService::class.java)
    serviceBound = context.bindService(intent, connection, Context.BIND_AUTO_CREATE)
    assertTrue(
      "Failed to bind CallbackAbortProbeService; check androidTest AndroidManifest.xml",
      serviceBound
    )

    val serviceMessenger =
      checkNotNull(withTimeoutOrNull(10_000L) { serviceConnected.await() }) {
        "Timed out binding to CallbackAbortProbeService($mode)"
      }

    val probeStartTimeMs = System.currentTimeMillis()
    val runMsg =
      Message.obtain(null, CallbackAbortProbeService.MSG_RUN_PROBE).apply {
        replyTo = replyMessenger
        data = Bundle().apply { putString(CallbackAbortProbeService.EXTRA_MODE, mode) }
      }
    serviceMessenger.send(runMsg)

    fun handleNonFatalOutcome(outcome: ProbeOutcome) {
      when (outcome) {
        is ProbeOutcome.Skipped -> assumeTrue(outcome.reason, false)
        is ProbeOutcome.Error -> fail("CallbackAbortProbeService($mode) failed:\n${outcome.detail}")
        is ProbeOutcome.Survived ->
          fail(
            "CallbackAbortProbeService($mode) survived unhandled callback exception: " +
              outcome.detail
          )
        ProbeOutcome.Died -> Unit
      }
    }

    val startInfo =
      when (
        val startEvent =
          checkNotNull(withTimeoutOrNull(10_000L) { startOrOutcome.await() }) {
            "Timed out waiting for CallbackAbortProbeService($mode) startup acknowledgement"
          }
      ) {
        is ProbeStartOrOutcome.Started -> startEvent.info
        is ProbeStartOrOutcome.EarlyOutcome -> {
          handleNonFatalOutcome(startEvent.outcome)
          // Drain any oneway startup IPC queued right before process death.
          checkNotNull(withTimeoutOrNull(2_000L) { probeStarted.await() }) {
            "CallbackAbortProbeService($mode) exited before sending startup acknowledgement"
          }
        }
      }

    val outcome =
      checkNotNull(withTimeoutOrNull(30_000L) { probeOutcome.await() }) {
        "Timed out waiting for CallbackAbortProbeService($mode) pid=${startInfo.pid} to exit"
      }
    handleNonFatalOutcome(outcome)

    // Drain any oneway callback-entered IPC queued before the crash.
    val callbackThreadName = withTimeoutOrNull(2_000L) { callbackEntered.await() }
    assertTrue(
      "CallbackAbortProbeService($mode) pid=${startInfo.pid} died before entering async callback",
      callbackEntered.isCompleted
    )

    val expectedProcessName = "${context.packageName}:probe"
    var lastMatchingInfo: ApplicationExitInfo? = null
    var lastTraceBytes: ByteArray? = null
    var lastHistorySummary = "<none>"
    var api30NativeZeroStatusFirstSeenAtMs: Long? = null

    val pollResult: Pair<ApplicationExitInfo, ByteArray?>? =
      withTimeoutOrNull(15_000L) {
        var found: Pair<ApplicationExitInfo, ByteArray?>? = null
        while (found == null) {
          val exitInfos =
            activityManager
              .getHistoricalProcessExitReasons(context.packageName, startInfo.pid, 0)
              .filter { info ->
                info.timestamp >= probeStartTimeMs - 1_000L &&
                  info.processName == expectedProcessName
              }
          if (exitInfos.isNotEmpty()) {
            lastHistorySummary =
              exitInfos.joinToString(separator = "; ") { info ->
                "pid=${info.pid},proc=${info.processName},ts=${info.timestamp}," +
                  "reason=${info.reason},status=${info.status},desc=${info.description}"
              }
            val matching =
              exitInfos.firstOrNull { it.reason == expectedReason } ?: exitInfos.first()
            val traceBytes =
              runCatching { matching.traceInputStream?.use { it.readBytes() } }.getOrNull()
            lastMatchingInfo = matching
            lastTraceBytes = traceBytes

            val ready =
              when (expectedReason) {
                ApplicationExitInfo.REASON_CRASH_NATIVE ->
                  if (matching.reason != ApplicationExitInfo.REASON_CRASH_NATIVE) {
                    false
                  } else if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                    // On API 31+, the protobuf Tombstone carries the authoritative SIGABRT signal
                    // even when AMS resets ApplicationExitInfo.status to 0 after Zygote status
                    // consumption.
                    traceBytes != null && traceBytes.isNotEmpty()
                  } else if (matching.status == OsConstants.SIGABRT) {
                    true
                  } else if (matching.status == 0) {
                    val nowMs = SystemClock.elapsedRealtime()
                    val firstSeenMs =
                      api30NativeZeroStatusFirstSeenAtMs
                        ?: nowMs.also { api30NativeZeroStatusFirstSeenAtMs = it }
                    nowMs - firstSeenMs >= 1_000L
                  } else {
                    false
                  }
                ApplicationExitInfo.REASON_CRASH ->
                  matching.reason == ApplicationExitInfo.REASON_CRASH ||
                    matching.reason == ApplicationExitInfo.REASON_CRASH_NATIVE
                else -> matching.reason == expectedReason
              }
            if (ready) {
              found = matching to traceBytes
            }
          }
          if (found == null) {
            delay(50)
          }
        }
        found
      }

    val finalInfo =
      pollResult?.first
        ?: lastMatchingInfo
        ?: throw AssertionError(
          "No ApplicationExitInfo found for CallbackAbortProbeService($mode) " +
            "pid=${startInfo.pid}; history=[$lastHistorySummary]"
        )
    val finalTraceBytes = if (pollResult != null) pollResult.second else lastTraceBytes
    val tombstone =
      if (
        finalTraceBytes != null &&
          finalTraceBytes.isNotEmpty() &&
          finalInfo.reason == ApplicationExitInfo.REASON_CRASH_NATIVE
      ) {
        parseTombstoneSummary(finalTraceBytes)
      } else {
        null
      }

    ProbeExitResult(
      pid = startInfo.pid,
      defaultHandlerClass = startInfo.defaultHandlerClass,
      callbackThreadName = callbackThreadName,
      reason = finalInfo.reason,
      status = finalInfo.status,
      tombstone = tombstone,
      hasTraceStream = finalTraceBytes != null && finalTraceBytes.isNotEmpty(),
      exitHistorySummary = lastHistorySummary,
    )
  } finally {
    if (serviceBound) {
      unbindOnce(connection)
    }
    replyThread.quitSafely()
  }
}

@RequiresApi(Build.VERSION_CODES.R)
private fun assertNativeAbortExit(result: ProbeExitResult, expectedAbortMessage: String) {
  assertEquals("DawnWorker", result.callbackThreadName)
  assertEquals(
    "Expected REASON_CRASH_NATIVE (${ApplicationExitInfo.REASON_CRASH_NATIVE}); " +
      "history=[${result.exitHistorySummary}]",
    ApplicationExitInfo.REASON_CRASH_NATIVE,
    result.reason
  )
  // AMS can reset ApplicationExitInfo.status to 0 if MSG_CHILD_PROC_DIED was consumed before
  // NativeCrashReporter's noteAppKill(REASON_CRASH_NATIVE); on API 31+, tombstone.signalNumber is
  // authoritative.
  assertTrue(
    "Expected SIGABRT (${OsConstants.SIGABRT}) or 0; got status=${result.status}, " +
      "history=[${result.exitHistorySummary}]",
    result.status == OsConstants.SIGABRT || result.status == 0
  )
  // ApplicationExitInfo.description only reports "crash" for native crashes on Android;
  // android_set_abort_message() is attached in the protobuf Tombstone trace starting on API 31.
  if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
    val tombstone =
      checkNotNull(result.tombstone) {
        "Expected native tombstone trace on API ${Build.VERSION.SDK_INT}; " +
          "history=[${result.exitHistorySummary}]"
      }
    assertEquals(
      "Expected tombstone PID to match probe PID, got $tombstone",
      result.pid,
      tombstone.pid
    )
    assertEquals(
      "Expected tombstone signal SIGABRT, got $tombstone",
      OsConstants.SIGABRT,
      tombstone.signalNumber
    )
    assertEquals(
      "Expected crashing thread DawnWorker, got $tombstone",
      "DawnWorker",
      tombstone.crashingThreadName
    )
    assertEquals(
      "Expected exact abort message in tombstone, got $tombstone",
      expectedAbortMessage,
      tombstone.abortMessage
    )
  }
}

@RunWith(AndroidJUnit4::class)
@SmallTest
class AsyncHelperTest {

  private val dispatcher: CoroutineDispatcher = Executors.newSingleThreadExecutor { runnable ->
    Thread(runnable, "Test-WebGPU-Thread")
  }.asCoroutineDispatcher()
  private val testScope = CoroutineScope(dispatcher)
  private var processEventsJob: Job? = null
  private lateinit var device: GPUDevice
  private lateinit var webGpu: WebGpu

  private val BASIC_SHADER = """
        @vertex fn vertexMain(@builtin(vertex_index) i : u32) ->
        @builtin(position) vec4f {
            return vec4f();
        }
        @fragment fn fragmentMain() -> @location(0) vec4f {
            return vec4f();
        } """

  private suspend fun ensureInProcessWebGpu(startPollingLoop: Boolean = true) {
    if (!::webGpu.isInitialized) {
      webGpu = createWebGpu(dispatcher)
      device = webGpu.device
    }
    if (startPollingLoop) {
      if (processEventsJob == null) {
        processEventsJob = testScope.launch {
          webGpu.processEventsLoop()
        }
      }
    } else {
      processEventsJob?.cancelAndJoin()
      processEventsJob = null
    }
  }

  private fun assumeAsyncPipelineUsesWorkerThread() {
    val isVulkan = runBlocking {
      ensureInProcessWebGpu(startPollingLoop = false)
      webGpu.execute {
        webGpu.adapter.getInfo().backendType == BackendType.Vulkan
      }
    }
    assumeTrue("Async pipeline worker threads require the Vulkan backend", isVulkan)
  }

  @After
  fun teardown() {
    runBlocking {
      processEventsJob?.cancelAndJoin()
    }
    if (::webGpu.isInitialized) {
      webGpu.close()
    }
    testScope.cancel()
    (dispatcher as? ExecutorCoroutineDispatcher)?.close()
  }

  @Test
  fun asyncMethodTest() {
    runBlocking {
      ensureInProcessWebGpu(startPollingLoop = true)
      webGpu.execute {
        /* Set up a shader module to support the async call. */
        val shaderModule = device.createShaderModule(
          GPUShaderModuleDescriptor(shaderSourceWGSL = GPUShaderSourceWGSL(""))
        )

        val exception = assertThrowsSuspend(WebGpuException::class.java) {
          /* Call an asynchronous method, converted from a callback pattern by a helper. */
          device.createRenderPipelineAndAwait(
            GPURenderPipelineDescriptor(vertex = GPUVertexState(module = shaderModule))
          ).close()
        }

        assertEquals(
          """Create render pipeline (async) should fail when no shader entry point exists.
                       The result was: ${exception.status}""",
          CreatePipelineAsyncStatus.ValidationError,
          exception.status
        )
      }
    }
  }

  @Test
  fun asyncMethodTestValidationPasses() {
    runBlocking {
      ensureInProcessWebGpu(startPollingLoop = true)
      webGpu.execute {
        /* Set up a valid shader module and descriptor */
        val shaderModule = device.createShaderModule(
          GPUShaderModuleDescriptor(shaderSourceWGSL = GPUShaderSourceWGSL(BASIC_SHADER))
        )

        /* Call an asynchronous method, converted from a callback pattern by a helper. */
        @Suppress("UNUSED_VARIABLE")
        val unused = device.createRenderPipelineAndAwait(
          GPURenderPipelineDescriptor(
            vertex = GPUVertexState(module = shaderModule), fragment = GPUFragmentState(
              module = shaderModule,
              targets = arrayOf(GPUColorTargetState(format = TextureFormat.RGBA8Unorm))
            )
          )
        )

        /* Create render pipeline (async) should pass with a simple shader.. */
      }
    }
  }

  private fun baseCancellationTest(doCancel: Boolean): Boolean {
    val hasReturned = AtomicBoolean(false)

    runBlocking {
      ensureInProcessWebGpu(startPollingLoop = false)
      webGpu.execute {
        val backendType = webGpu.adapter.getInfo().backendType
        device.getQueue().use { queue ->
          device
            .createBuffer(
              GPUBufferDescriptor(
                size = 16,
                usage = BufferUsage.MapRead or BufferUsage.CopyDst,
              )
            )
            .use { buffer ->
              val startAsyncRequest: suspend () -> Unit =
                if (backendType == BackendType.Null) {
                  // On the Null backend, Buffer::MapAsyncImpl advances the submitted serial
                  // without ticking the device and completes the map inline (mLastUsageSerial ==
                  // 0), so a subsequent queue.onSubmittedWorkDone() stays pending until
                  // processEvents() runs.
                  buffer.mapAsync(
                    mode = MapMode.Read,
                    offset = 0,
                    size = 16,
                    callbackExecutor = Executor(Runnable::run),
                    callback = object : GPURequestCallback<Unit> {
                      override fun onResult(result: Unit) {}

                      override fun onError(exception: Exception) {
                        throw AssertionError("Unexpected Null-backend mapAsync error", exception)
                      }
                    },
                  )
                  suspend { queue.onSubmittedWorkDone() }
                } else {
                  // Record a prior GPU write so GPU backends keep mapAndAwait() pending until
                  // processEvents() runs (Vulkan takes the staged CopyFromStagingToBuffer path on
                  // queue.writeBuffer() instead of host-visible CPU memory; OpenGLES marks the
                  // buffer used in pending commands and defers the fence sync).
                  device.createCommandEncoder().use { encoder ->
                    encoder.clearBuffer(buffer, 0, 16)
                    encoder.finish().use { cmd ->
                      queue.submit(arrayOf(cmd))
                    }
                  }
                  queue.writeBuffer(buffer, 0, ByteBuffer.allocateDirect(16))
                  suspend { buffer.mapAndAwait(mode = MapMode.Read, offset = 0, size = 16) }
                }

              // Start UNDISPATCHED on the WebGPU dispatcher so the coroutine registers its native
              // callback on this thread and suspends inside awaitGPURequest before returning here,
              // avoiding both cross-thread Dawn access and races with job.cancel().
              val job =
                launch(dispatcher, start = CoroutineStart.UNDISPATCHED) {
                  startAsyncRequest()
                  hasReturned.set(true)
                }
              try {
                assertTrue(
                  "The job completed before we could test cancellation",
                  job.isActive,
                )

                if (doCancel) {
                  job.cancel()
                  // Flush the pending serial first so the subsequent work-done marker tracks it,
                  // then drain until the cancelled request's native callback has run safely.
                  webGpu.instance.processEvents()
                  val drainDone = AtomicBoolean(false)
                  val drainError = AtomicReference<Exception>()
                  queue.onSubmittedWorkDone(
                    callbackExecutor = Executor(Runnable::run),
                    callback = object : GPURequestCallback<Unit> {
                      override fun onResult(result: Unit) {
                        drainDone.set(true)
                      }

                      override fun onError(exception: Exception) {
                        drainError.set(exception)
                        drainDone.set(true)
                      }
                    },
                  )
                  val drained =
                    withTimeoutOrNull(10_000L) {
                      while (!drainDone.get()) {
                        webGpu.instance.processEvents()
                        if (!drainDone.get()) {
                          delay(1L)
                        }
                      }
                      true
                    }
                  assertEquals("Timed out draining cancelled WebGPU callback", true, drained)
                  assertNull(
                    "Unexpected error draining cancelled WebGPU callback: ${drainError.get()}",
                    drainError.get(),
                  )
                } else {
                  val completed =
                    withTimeoutOrNull(10_000L) {
                      while (!job.isCompleted) {
                        webGpu.instance.processEvents()
                        delay(1L)
                      }
                      true
                    }
                  assertEquals(
                    "Timed out waiting for async WebGPU job to complete",
                    true,
                    completed,
                  )
                }
                job.join()
              } finally {
                job.cancel()
              }
            }
        }
      }
    }
    return hasReturned.get()
  }

  /**
   * Test that the async-based job will complete if it's not cancelled.
   */
  @Test
  fun asyncMethodCancellationTestControl() {
    assertEquals(
      "The async job should have completed but it failed to do so.",
      true,
      baseCancellationTest(false)
    )
  }

  /**
   * Test that the async-based job will not complete if it is cancelled.
   */
  @Test
  fun asyncMethodCancellationTest() {
    assertEquals(
      "The async job should have been cancelled but it completed.",
      false,
      baseCancellationTest(true)
    )
  }

  @Test
  fun asyncCallbackAttachesThreadWithKernelName() {
    assumeAsyncPipelineUsesWorkerThread()
    for (iteration in 1..2) {
      val latch = CountDownLatch(1)
      val callbackThreadName = AtomicReference<String>()
      val callbackKernelComm = AtomicReference<String>()
      val callbackError = AtomicReference<Throwable>()

      runBlocking {
        ensureInProcessWebGpu(startPollingLoop = false)
        webGpu.execute {
          device.createAsyncPipeline(
            shaderSeed = iteration,
            onResult = {
              try {
                callbackThreadName.set(Thread.currentThread().name)
                callbackKernelComm.set(
                  File("/proc/self/task/${Process.myTid()}/comm").readText().trim()
                )
              } finally {
                latch.countDown()
              }
            },
            onError = { exception ->
              callbackError.set(exception)
              latch.countDown()
            }
          )
        }
      }

      assertTrue("Timed out waiting for async pipeline callback", latch.await(10, TimeUnit.SECONDS))
      assertNull("Unexpected callback error", callbackError.get())
      assertEquals("DawnWorker", callbackThreadName.get())
      assertEquals("DawnWorker", callbackKernelComm.get())
    }
  }

  private fun launchThrowingAsyncPipelineCallback(
    shaderSeed: Int,
    failureMessage: String,
    handlerLatch: CountDownLatch,
    beforeThrow: () -> Unit = {}
  ): AtomicReference<Exception> {
    val pipelineError = AtomicReference<Exception>()
    runBlocking {
      ensureInProcessWebGpu(startPollingLoop = false)
      webGpu.execute {
        device.createAsyncPipeline(
          shaderSeed = shaderSeed,
          onResult = {
            beforeThrow()
            throw IllegalStateException(failureMessage)
          },
          onError = { exception ->
            pipelineError.set(exception)
            handlerLatch.countDown()
          }
        )
      }
    }
    return pipelineError
  }

  private fun awaitAsyncPipelineCallbackThreadName(shaderSeed: Int): String? {
    val latch = CountDownLatch(1)
    val callbackThreadName = AtomicReference<String>()
    val callbackError = AtomicReference<Throwable>()
    runBlocking {
      ensureInProcessWebGpu(startPollingLoop = false)
      webGpu.execute {
        device.createAsyncPipeline(
          shaderSeed = shaderSeed,
          onResult = {
            callbackThreadName.set(Thread.currentThread().name)
            latch.countDown()
          },
          onError = { exception ->
            callbackError.set(exception)
            latch.countDown()
          }
        )
      }
    }
    assertTrue("Follow-up async callback timed out", latch.await(10, TimeUnit.SECONDS))
    assertNull("Unexpected follow-up callback error", callbackError.get())
    return callbackThreadName.get()
  }

  @Test
  fun asyncCallbackForwardsUncaughtExceptionToHandler() {
    assumeAsyncPipelineUsesWorkerThread()
    val expectedMessage = "Uncaught async callback failure"
    val handlerLatch = CountDownLatch(1)
    val caughtThreadName = AtomicReference<String>()
    val caughtThrowable = AtomicReference<Throwable>()
    val previousHandler = Thread.getDefaultUncaughtExceptionHandler()

    Thread.setDefaultUncaughtExceptionHandler { thread, throwable ->
      if (throwable.message == expectedMessage) {
        caughtThreadName.set(thread.name)
        caughtThrowable.set(throwable)
        handlerLatch.countDown()
      } else {
        previousHandler?.uncaughtException(thread, throwable)
      }
    }

    try {
      val pipelineError =
        launchThrowingAsyncPipelineCallback(
          shaderSeed = 101,
          failureMessage = expectedMessage,
          handlerLatch = handlerLatch
        )

      assertTrue(
        "Timed out waiting for UncaughtExceptionHandler",
        handlerLatch.await(10, TimeUnit.SECONDS)
      )
      assertNull("Unexpected pipeline error", pipelineError.get())
      assertEquals("DawnWorker", caughtThreadName.get())
      assertEquals(IllegalStateException::class.java, caughtThrowable.get()?.javaClass)
      assertEquals(expectedMessage, caughtThrowable.get()?.message)
      assertEquals("DawnWorker", awaitAsyncPipelineCallbackThreadName(shaderSeed = 102))
    } finally {
      Thread.setDefaultUncaughtExceptionHandler(previousHandler)
    }
  }

  @Test
  fun asyncCallbackForwardsUncaughtExceptionToThreadHandlerWhenDefaultIsUnset() {
    assumeAsyncPipelineUsesWorkerThread()
    val expectedMessage = "Per-thread uncaught async callback failure"
    val handlerLatch = CountDownLatch(1)
    val caughtThreadName = AtomicReference<String>()
    val caughtThrowable = AtomicReference<Throwable>()
    val workerThreadRef = AtomicReference<Thread>()
    val previousThreadHandlerRef = AtomicReference<Thread.UncaughtExceptionHandler?>()
    val previousDefaultHandler = Thread.getDefaultUncaughtExceptionHandler()

    // While the default handler is null, an unrelated uncaught exception on another thread will not
    // kill the instrumentation process, so a 10 s timeout on handlerLatch is the symptom to look for.
    Thread.setDefaultUncaughtExceptionHandler(null)
    try {
      val pipelineError =
        launchThrowingAsyncPipelineCallback(
          shaderSeed = 103,
          failureMessage = expectedMessage,
          handlerLatch = handlerLatch,
          beforeThrow = {
            val worker = Thread.currentThread()
            workerThreadRef.set(worker)
            previousThreadHandlerRef.set(worker.uncaughtExceptionHandler)
            worker.uncaughtExceptionHandler =
              Thread.UncaughtExceptionHandler { thread, throwable ->
                caughtThreadName.set(thread.name)
                caughtThrowable.set(throwable)
                handlerLatch.countDown()
              }
          }
        )

      assertTrue(
        "Timed out waiting for per-thread UncaughtExceptionHandler",
        handlerLatch.await(10, TimeUnit.SECONDS)
      )
      assertNull("Unexpected pipeline error", pipelineError.get())
      assertEquals("DawnWorker", caughtThreadName.get())
      assertEquals(IllegalStateException::class.java, caughtThrowable.get()?.javaClass)
      assertEquals(expectedMessage, caughtThrowable.get()?.message)
      assertEquals("DawnWorker", awaitAsyncPipelineCallbackThreadName(shaderSeed = 104))
    } finally {
      workerThreadRef.get()?.uncaughtExceptionHandler = previousThreadHandlerRef.get()
      Thread.setDefaultUncaughtExceptionHandler(previousDefaultHandler)
    }
  }

  @Test
  fun asyncCallbackPrefersThreadHandlerOverDefaultHandler() {
    assumeAsyncPipelineUsesWorkerThread()
    val expectedMessage = "Per-thread precedence callback failure"
    val handlerLatch = CountDownLatch(1)
    val defaultInvoked = AtomicBoolean(false)
    val caughtThreadName = AtomicReference<String>()
    val caughtThrowable = AtomicReference<Throwable>()
    val workerThreadRef = AtomicReference<Thread>()
    val previousThreadHandlerRef = AtomicReference<Thread.UncaughtExceptionHandler?>()
    val previousDefaultHandler = Thread.getDefaultUncaughtExceptionHandler()

    Thread.setDefaultUncaughtExceptionHandler { thread, throwable ->
      if (throwable.message == expectedMessage) {
        defaultInvoked.set(true)
        handlerLatch.countDown()
      } else {
        previousDefaultHandler?.uncaughtException(thread, throwable)
      }
    }
    try {
      val pipelineError =
        launchThrowingAsyncPipelineCallback(
          shaderSeed = 105,
          failureMessage = expectedMessage,
          handlerLatch = handlerLatch,
          beforeThrow = {
            val worker = Thread.currentThread()
            workerThreadRef.set(worker)
            previousThreadHandlerRef.set(worker.uncaughtExceptionHandler)
            worker.uncaughtExceptionHandler =
              Thread.UncaughtExceptionHandler { thread, throwable ->
                caughtThreadName.set(thread.name)
                caughtThrowable.set(throwable)
                handlerLatch.countDown()
              }
          }
        )

      assertTrue(
        "Timed out waiting for per-thread UncaughtExceptionHandler",
        handlerLatch.await(10, TimeUnit.SECONDS)
      )
      assertNull("Unexpected pipeline error", pipelineError.get())
      assertEquals(false, defaultInvoked.get())
      assertEquals("DawnWorker", caughtThreadName.get())
      assertEquals(IllegalStateException::class.java, caughtThrowable.get()?.javaClass)
      assertEquals(expectedMessage, caughtThrowable.get()?.message)
      assertEquals("DawnWorker", awaitAsyncPipelineCallbackThreadName(shaderSeed = 106))
    } finally {
      workerThreadRef.get()?.uncaughtExceptionHandler = previousThreadHandlerRef.get()
      Thread.setDefaultUncaughtExceptionHandler(previousDefaultHandler)
    }
  }

  @Test
  fun asyncCallbackCrashesWithStockAndroidHandler() =
    ApiLevelSkipRule.assumeMinApi(Build.VERSION_CODES.R) {
      assumeAsyncPipelineUsesWorkerThread()
      val result = runBlocking {
        runCallbackAbortProbeService(
          mode = CallbackAbortProbeService.MODE_DEFAULT,
          expectedReason = ApplicationExitInfo.REASON_CRASH,
        )
      }
      assertEquals("DawnWorker", result.callbackThreadName)
      assertNotNull(
        "Expected stock Android default UncaughtExceptionHandler in :probe process",
        result.defaultHandlerClass
      )
      assertEquals(
        "Expected Java crash REASON_CRASH (${ApplicationExitInfo.REASON_CRASH}) via stock " +
          "Android handler (${result.defaultHandlerClass}); history=[${result.exitHistorySummary}]",
        ApplicationExitInfo.REASON_CRASH,
        result.reason
      )
      assertFalse(
        "Expected no native tombstone trace for stock Java crash; " +
          "history=[${result.exitHistorySummary}]",
        result.hasTraceStream
      )
    }

  @Test
  fun asyncCallbackAbortsWhenDefaultUncaughtExceptionHandlerIsUnset() =
    ApiLevelSkipRule.assumeMinApi(Build.VERSION_CODES.R) {
      assumeAsyncPipelineUsesWorkerThread()
      val result = runBlocking {
        runCallbackAbortProbeService(
          mode = CallbackAbortProbeService.MODE_UNSET,
          expectedReason = ApplicationExitInfo.REASON_CRASH_NATIVE,
        )
      }
      assertNativeAbortExit(
        result,
        "Uncaught exception in WebGPU callback: java.lang.IllegalStateException: " +
          "Uncaught callback failure without default handler"
      )
    }

  @Test
  fun asyncCallbackAbortsWhenUncaughtExceptionHandlerThrows() =
    ApiLevelSkipRule.assumeMinApi(Build.VERSION_CODES.R) {
      assumeAsyncPipelineUsesWorkerThread()
      val result = runBlocking {
        runCallbackAbortProbeService(
          mode = CallbackAbortProbeService.MODE_THROWING,
          expectedReason = ApplicationExitInfo.REASON_CRASH_NATIVE,
        )
      }
      assertNativeAbortExit(
        result,
        "Uncaught exception in WebGPU callback: java.lang.IllegalStateException: " +
          "Primary callback failure (UncaughtExceptionHandler threw: " +
          "java.lang.IllegalArgumentException: Secondary handler failure)"
      )
    }

  @Test
  fun asyncCallbackAbortsWhenThreadUncaughtExceptionHandlerThrows() =
    ApiLevelSkipRule.assumeMinApi(Build.VERSION_CODES.R) {
      assumeAsyncPipelineUsesWorkerThread()
      val result = runBlocking {
        runCallbackAbortProbeService(
          mode = CallbackAbortProbeService.MODE_THROWING_THREAD,
          expectedReason = ApplicationExitInfo.REASON_CRASH_NATIVE,
        )
      }
      assertNativeAbortExit(
        result,
        "Uncaught exception in WebGPU callback: java.lang.IllegalStateException: " +
          "Primary per-thread callback failure (UncaughtExceptionHandler threw: " +
          "java.lang.IllegalArgumentException: Per-thread handler failure)"
      )
    }

  @Test
  fun asyncCallbackAbortsWhenThrowableToStringThrows() =
    ApiLevelSkipRule.assumeMinApi(Build.VERSION_CODES.R) {
      assumeAsyncPipelineUsesWorkerThread()
      val result = runBlocking {
        runCallbackAbortProbeService(
          mode = CallbackAbortProbeService.MODE_BROKEN_TOSTRING,
          expectedReason = ApplicationExitInfo.REASON_CRASH_NATIVE,
        )
      }
      assertNativeAbortExit(
        result,
        "Uncaught exception in WebGPU callback: <Throwable.toString() failed>"
      )
    }

  private fun assertSyncRequestAdapterPropagatesCallbackException(expectedMessage: String) {
    initLibrary()
    createGPUInstance().use { instance ->
      val thrown = assertThrows(IllegalStateException::class.java) {
        instance.requestAdapter(
          callbackExecutor = Executor(Runnable::run),
          callback = object : GPURequestCallback<GPUAdapter> {
            override fun onResult(result: GPUAdapter) {
              result.close()
              throw IllegalStateException(expectedMessage)
            }

            override fun onError(exception: Exception) {
              throw IllegalStateException(expectedMessage, exception)
            }
          }
        )
      }
      assertEquals(expectedMessage, thrown.message)
    }
  }

  @Test
  fun syncCallbackPropagatesUncaughtExceptionToCallerWhenDefaultHandlerIsSet() {
    val callerThread = Thread.currentThread()
    val unexpectedDispatch = AtomicReference<Throwable>()
    val previousHandler = Thread.getDefaultUncaughtExceptionHandler()
    Thread.setDefaultUncaughtExceptionHandler { thread, throwable ->
      if (thread === callerThread) {
        unexpectedDispatch.set(throwable)
      } else {
        previousHandler?.uncaughtException(thread, throwable)
      }
    }
    try {
      assertSyncRequestAdapterPropagatesCallbackException("Synchronous callback failure")
      assertNull(
        "Default UncaughtExceptionHandler should not run on caller-attached synchronous callback",
        unexpectedDispatch.get()
      )
    } finally {
      Thread.setDefaultUncaughtExceptionHandler(previousHandler)
    }
  }

  @Test
  fun syncCallbackPropagatesUncaughtExceptionToCallerWhenDefaultHandlerIsUnset() {
    val previousHandler = Thread.getDefaultUncaughtExceptionHandler()
    Thread.setDefaultUncaughtExceptionHandler(null)
    try {
      assertSyncRequestAdapterPropagatesCallbackException("Synchronous callback failure (unset)")
    } finally {
      Thread.setDefaultUncaughtExceptionHandler(previousHandler)
    }
  }

  private class PendingCallbackHandle(
    private val buffers: List<GPUBuffer>,
    private val tearingDown: AtomicBoolean,
  ) : AutoCloseable {
    override fun close() {
      tearingDown.set(true)
      buffers.forEach { buffer -> runCatching { buffer.close() } }
    }
  }

  private fun queuePendingCallbacks(
    backendType: Int,
    targetDevice: GPUDevice,
    queue: GPUQueue,
    onErrorCallback: ((Exception) -> Unit)? = null,
    vararg onResultCallbacks: () -> Unit,
  ): PendingCallbackHandle {
    val tearingDown = AtomicBoolean(false)
    val effectiveOnError: (Exception) -> Unit =
      onErrorCallback ?: { exception ->
        if (!tearingDown.get()) {
          throw AssertionError("Unexpected pending callback error", exception)
        }
      }
    if (backendType == BackendType.Null) {
      // On the Null backend, Buffer::MapAsyncImpl increments mLastSubmittedSerial without ticking
      // the device, so subsequent queue.onSubmittedWorkDone() callbacks stay pending until
      // processEvents() or device.destroy().
      val triggerBuffer =
        targetDevice.createBuffer(GPUBufferDescriptor(size = 16, usage = BufferUsage.MapRead))
      triggerBuffer.mapAsync(
        mode = MapMode.Read,
        offset = 0,
        size = 16,
        callbackExecutor = Executor(Runnable::run),
        callback = object : GPURequestCallback<Unit> {
          override fun onResult(result: Unit) {}

          override fun onError(exception: Exception) {
            throw AssertionError("Unexpected Null-backend mapAsync error", exception)
          }
        },
      )
      for (onResultBlock in onResultCallbacks) {
        queue.onSubmittedWorkDone(
          callbackExecutor = Executor(Runnable::run),
          callback = object : GPURequestCallback<Unit> {
            override fun onResult(result: Unit) = onResultBlock()

            override fun onError(exception: Exception) = effectiveOnError(exception)
          },
        )
      }
      return PendingCallbackHandle(listOf(triggerBuffer), tearingDown)
    }

    val buffers =
      onResultCallbacks.map {
        targetDevice.createBuffer(
          GPUBufferDescriptor(size = 16, usage = BufferUsage.MapRead or BufferUsage.CopyDst)
        )
      }
    // Issue an initial GPU write to each buffer so GPU backends keep the subsequent
    // queue.writeBuffer() calls pending (Vulkan takes the staged CopyFromStagingToBuffer path
    // instead of host-visible CPU memory, and OpenGLES marks the buffer used in pending commands
    // with a deferred fence sync).
    targetDevice.createCommandEncoder().use { encoder ->
      for (buffer in buffers) {
        encoder.clearBuffer(buffer, 0, 16)
      }
      encoder.finish().use { cmd ->
        queue.submit(arrayOf(cmd))
      }
    }

    // Record unsubmitted pending writes (below DynamicUploader's auto-submit threshold), pinning
    // each buffer's last-usage serial to the pending command serial (> completed serial). Calling
    // mapAsync() before processEvents() therefore keeps every callback pending regardless of GPU
    // speed until processEvents() flushes and completes that serial (or device.destroy() aborts
    // the pending map).
    val data = ByteBuffer.allocateDirect(16)
    for (buffer in buffers) {
      data.rewind()
      queue.writeBuffer(buffer, 0, data)
    }
    for (i in onResultCallbacks.indices) {
      val onResultBlock = onResultCallbacks[i]
      buffers[i].mapAsync(
        mode = MapMode.Read,
        offset = 0,
        size = 16,
        callbackExecutor = Executor(Runnable::run),
        callback = object : GPURequestCallback<Unit> {
          override fun onResult(result: Unit) = onResultBlock()

          override fun onError(exception: Exception) = effectiveOnError(exception)
        },
      )
    }
    return PendingCallbackHandle(buffers, tearingDown)
  }

  private suspend fun pollProcessEventsUntilException(
    instance: GPUInstance,
    firstCallbackRan: AtomicBoolean,
  ): Throwable? =
    withTimeoutOrNull(10_000L) {
      while (!firstCallbackRan.get()) {
        try {
          instance.processEvents()
        } catch (t: Throwable) {
          return@withTimeoutOrNull t
        }
        if (!firstCallbackRan.get()) {
          delay(1)
        }
      }
      null
    }

  @Test
  fun processEventsDeliversSubsequentCallbackWhenEarlierCallbackThrows() {
    runBlocking {
      ensureInProcessWebGpu(startPollingLoop = false)
      webGpu.execute {
        val backendType = webGpu.adapter.getInfo().backendType
        val firstCallbackRan = AtomicBoolean(false)
        val secondCallbackRan = AtomicBoolean(false)
        val secondCallbackJniCallSucceeded = AtomicBoolean(false)

        device.getQueue().use { queue ->
          queuePendingCallbacks(
            backendType,
            device,
            queue,
            onResultCallbacks = arrayOf(
              {
                firstCallbackRan.set(true)
                throw IllegalStateException("First processEvents callback failure")
              },
              {
                secondCallbackRan.set(true)
                // Execute a nested JNI WebGPU call inside the second callback to prove JNIEnv
                // has no pending exception while the second callback is running.
                device.createBuffer(
                  GPUBufferDescriptor(size = 16, usage = BufferUsage.CopyDst)
                ).close()
                secondCallbackJniCallSucceeded.set(true)
              },
            ),
          ).use {
            assertFalse(
              "First callback should remain pending until processEvents()",
              firstCallbackRan.get(),
            )
            assertFalse(
              "Second callback should remain pending until processEvents()",
              secondCallbackRan.get(),
            )

            val thrown = pollProcessEventsUntilException(webGpu.instance, firstCallbackRan)
            assertTrue("First callback should have run", firstCallbackRan.get())
            assertNotNull("processEvents() should propagate the first callback exception", thrown)
            assertEquals(IllegalStateException::class.java, thrown!!::class.java)
            assertEquals("First processEvents callback failure", thrown.message)
            assertEquals(0, thrown.suppressed.size)
            assertTrue(
              "Second callback in the same processEvents() batch should still run",
              secondCallbackRan.get(),
            )
            assertTrue(
              "Nested WebGPU JNI call in second callback should succeed cleanly",
              secondCallbackJniCallSucceeded.get(),
            )
          }
        }
      }
    }
  }

  @Test
  fun processEventsPreservesSuppressedExceptionWhenMultipleCallbacksThrow() {
    runBlocking {
      ensureInProcessWebGpu(startPollingLoop = false)
      webGpu.execute {
        val backendType = webGpu.adapter.getInfo().backendType
        val firstCallbackRan = AtomicBoolean(false)
        val secondCallbackRan = AtomicBoolean(false)
        val thirdCallbackRan = AtomicBoolean(false)

        device.getQueue().use { queue ->
          queuePendingCallbacks(
            backendType,
            device,
            queue,
            onResultCallbacks = arrayOf(
              {
                firstCallbackRan.set(true)
                throw IllegalStateException("First batch failure")
              },
              {
                secondCallbackRan.set(true)
                throw IllegalArgumentException("Second batch failure")
              },
              {
                thirdCallbackRan.set(true)
                throw UnsupportedOperationException("Third batch failure")
              },
            ),
          ).use {
            assertFalse(
              "Callbacks should remain pending until processEvents()",
              firstCallbackRan.get() || secondCallbackRan.get() || thirdCallbackRan.get(),
            )

            val thrown = pollProcessEventsUntilException(webGpu.instance, firstCallbackRan)
            assertTrue("First callback should have run", firstCallbackRan.get())
            assertTrue("Second callback should have run", secondCallbackRan.get())
            assertTrue("Third callback should have run", thirdCallbackRan.get())
            assertNotNull("processEvents() should propagate the primary exception", thrown)
            assertEquals(IllegalStateException::class.java, thrown!!::class.java)
            assertEquals("First batch failure", thrown.message)
            assertEquals(2, thrown.suppressed.size)
            assertEquals(IllegalArgumentException::class.java, thrown.suppressed[0]::class.java)
            assertEquals("Second batch failure", thrown.suppressed[0].message)
            assertEquals(UnsupportedOperationException::class.java, thrown.suppressed[1]::class.java)
            assertEquals("Third batch failure", thrown.suppressed[1].message)
          }
        }
      }
    }
  }

  @Test
  fun processEventsHandlesSameExceptionInstanceThrownByMultipleCallbacks() {
    runBlocking {
      ensureInProcessWebGpu(startPollingLoop = false)
      webGpu.execute {
        val backendType = webGpu.adapter.getInfo().backendType
        val sharedException = IllegalStateException("Shared callback failure")
        val firstCallbackRan = AtomicBoolean(false)
        val secondCallbackRan = AtomicBoolean(false)

        device.getQueue().use { queue ->
          queuePendingCallbacks(
            backendType,
            device,
            queue,
            onResultCallbacks = arrayOf(
              {
                firstCallbackRan.set(true)
                throw sharedException
              },
              {
                secondCallbackRan.set(true)
                throw sharedException
              },
            ),
          ).use {
            assertFalse(
              "Callbacks should remain pending until processEvents()",
              firstCallbackRan.get() || secondCallbackRan.get(),
            )

            val thrown = pollProcessEventsUntilException(webGpu.instance, firstCallbackRan)
            assertTrue("First callback should have run", firstCallbackRan.get())
            assertTrue("Second callback should have run", secondCallbackRan.get())
            assertSame(sharedException, thrown)
            assertEquals(0, sharedException.suppressed.size)
          }
        }
      }
    }
  }

  @Test
  fun processEventsRestoresOuterExceptionWhenNestedCallbackExceptionIsCaught() {
    runBlocking {
      ensureInProcessWebGpu(startPollingLoop = false)
      webGpu.execute {
        val backendType = webGpu.adapter.getInfo().backendType
        val firstCallbackRan = AtomicBoolean(false)
        val secondCallbackRan = AtomicBoolean(false)
        val thirdCallbackRan = AtomicBoolean(false)
        val nestedCaught = AtomicReference<Throwable>()

        device.getQueue().use { queue ->
          queuePendingCallbacks(
            backendType,
            device,
            queue,
            onResultCallbacks = arrayOf(
              {
                firstCallbackRan.set(true)
                throw IllegalStateException("First batch failure")
              },
              {
                secondCallbackRan.set(true)
                try {
                  webGpu.instance.requestAdapter(
                    callbackExecutor = Executor(Runnable::run),
                    callback = object : GPURequestCallback<GPUAdapter> {
                      override fun onResult(result: GPUAdapter) {
                        result.close()
                        throw IllegalArgumentException("Nested caught failure")
                      }

                      override fun onError(exception: Exception) {
                        throw IllegalArgumentException("Nested caught failure", exception)
                      }
                    },
                  )
                } catch (e: IllegalArgumentException) {
                  nestedCaught.set(e)
                }
              },
              { thirdCallbackRan.set(true) },
            ),
          ).use {
            assertFalse(
              "Callbacks should remain pending until processEvents()",
              firstCallbackRan.get() || secondCallbackRan.get() || thirdCallbackRan.get(),
            )

            val thrown = pollProcessEventsUntilException(webGpu.instance, firstCallbackRan)
            assertTrue("First callback should have run", firstCallbackRan.get())
            assertTrue("Second callback should have run", secondCallbackRan.get())
            assertTrue("Third callback should have run", thirdCallbackRan.get())
            assertNotNull("Nested throwing callback should have been caught", nestedCaught.get())
            assertEquals("Nested caught failure", nestedCaught.get()!!.message)
            assertNotNull("processEvents() should restore the outer exception", thrown)
            assertEquals(IllegalStateException::class.java, thrown!!::class.java)
            assertEquals("First batch failure", thrown.message)
            assertEquals(0, thrown.suppressed.size)
          }
        }
      }
    }
  }

  @Test
  fun processEventsAttachesUncaughtNestedCallbackExceptionAsSuppressed() {
    runBlocking {
      ensureInProcessWebGpu(startPollingLoop = false)
      webGpu.execute {
        val backendType = webGpu.adapter.getInfo().backendType
        val firstCallbackRan = AtomicBoolean(false)
        val secondCallbackRan = AtomicBoolean(false)
        val thirdCallbackRan = AtomicBoolean(false)

        device.getQueue().use { queue ->
          queuePendingCallbacks(
            backendType,
            device,
            queue,
            onResultCallbacks = arrayOf(
              {
                firstCallbackRan.set(true)
                throw IllegalStateException("First batch failure")
              },
              {
                secondCallbackRan.set(true)
                webGpu.instance.requestAdapter(
                  callbackExecutor = Executor(Runnable::run),
                  callback = object : GPURequestCallback<GPUAdapter> {
                    override fun onResult(result: GPUAdapter) {
                      result.close()
                      throw IllegalArgumentException("Nested uncaught failure")
                    }

                    override fun onError(exception: Exception) {
                      throw IllegalArgumentException("Nested uncaught failure", exception)
                    }
                  },
                )
              },
              { thirdCallbackRan.set(true) },
            ),
          ).use {
            assertFalse(
              "Callbacks should remain pending until processEvents()",
              firstCallbackRan.get() || secondCallbackRan.get() || thirdCallbackRan.get(),
            )

            val thrown = pollProcessEventsUntilException(webGpu.instance, firstCallbackRan)
            assertTrue("First callback should have run", firstCallbackRan.get())
            assertTrue("Second callback should have run", secondCallbackRan.get())
            assertTrue("Third callback should have run", thirdCallbackRan.get())
            assertNotNull("processEvents() should propagate the outer exception", thrown)
            assertEquals(IllegalStateException::class.java, thrown!!::class.java)
            assertEquals("First batch failure", thrown.message)
            assertEquals(1, thrown.suppressed.size)
            assertEquals(IllegalArgumentException::class.java, thrown.suppressed[0]::class.java)
            assertEquals("Nested uncaught failure", thrown.suppressed[0].message)
          }
        }
      }
    }
  }

  private fun withCustomDevice(
    deviceLostCallback: DeviceLostCallback? = null,
    uncapturedErrorCallback: UncapturedErrorCallback? = null,
    block: (Int, GPUDevice) -> Unit,
  ) {
    initLibrary()
    createGPUInstance().use { instance ->
      val adapterRef = AtomicReference<GPUAdapter>()
      instance.requestAdapter(
        callbackExecutor = Executor(Runnable::run),
        callback = object : GPURequestCallback<GPUAdapter> {
          override fun onResult(result: GPUAdapter) {
            adapterRef.set(result)
          }

          override fun onError(exception: Exception) {
            throw AssertionError("Failed to request adapter", exception)
          }
        },
      )
      checkNotNull(adapterRef.get()).use { adapter ->
        val backendType = adapter.getInfo().backendType
        val deviceRef = AtomicReference<GPUDevice>()
        val descriptor =
          GPUDeviceDescriptor(
            deviceLostCallbackExecutor = Executor(Runnable::run),
            uncapturedErrorCallbackExecutor = Executor(Runnable::run),
            deviceLostCallback = deviceLostCallback,
            uncapturedErrorCallback = uncapturedErrorCallback,
          )
        adapter.requestDevice(
          callbackExecutor = Executor(Runnable::run),
          descriptor = descriptor,
          callback = object : GPURequestCallback<GPUDevice> {
            override fun onResult(result: GPUDevice) {
              deviceRef.set(result)
            }

            override fun onError(exception: Exception) {
              throw AssertionError("Failed to request device", exception)
            }
          },
        )
        checkNotNull(deviceRef.get()).use { customDevice -> block(backendType, customDevice) }
      }
    }
  }

  @Test
  fun syncErrorCallbackDoesNotDropMapAsyncCallbackOrCrashJni() {
    val uncapturedErrorRan = AtomicBoolean(false)
    withCustomDevice(
      uncapturedErrorCallback = UncapturedErrorCallback { _, _, _ ->
        uncapturedErrorRan.set(true)
        throw IllegalStateException("Uncaptured error failure")
      }
    ) { _, customDevice ->
      // 1. Trigger a validation error on mapAsync(): Dawn fires uncapturedErrorCallback first
      // and then synchronously delivers mapAsync's onError callback in the same native call.
      customDevice.createBuffer(
        GPUBufferDescriptor(size = 16, usage = BufferUsage.CopyDst)
      ).use { nonMappableBuffer ->
        val mapAsyncError = AtomicReference<Exception>()
        val thrown =
          assertThrows(IllegalStateException::class.java) {
            nonMappableBuffer.mapAsync(
              mode = MapMode.Write,
              offset = 0,
              size = 16,
              callbackExecutor = Executor(Runnable::run),
              callback = object : GPURequestCallback<Unit> {
                override fun onResult(result: Unit) {
                  throw AssertionError("Non-mappable buffer should not map successfully")
                }

                override fun onError(exception: Exception) {
                  mapAsyncError.set(exception)
                }
              },
            )
          }
        assertTrue("uncapturedErrorCallback should have run", uncapturedErrorRan.get())
        assertEquals("Uncaptured error failure", thrown.message)
        assertNotNull(
          "mapAsync onError callback should still be delivered when uncapturedErrorCallback throws",
          mapAsyncError.get(),
        )
        assertEquals(WebGpuException::class.java, mapAsyncError.get()!!::class.java)
      }

      // 2. Trigger a synchronous uncapturedErrorCallback during an object-returning JNI call
      // (createBuffer returns an error WGPUBuffer handle while the callback throws).
      uncapturedErrorRan.set(false)
      val createBufferThrown =
        assertThrows(IllegalStateException::class.java) {
          customDevice.createBuffer(
            GPUBufferDescriptor(size = 16, usage = BufferUsage.None)
          ).close()
        }
      assertTrue("uncapturedErrorCallback should have run", uncapturedErrorRan.get())
      assertEquals("Uncaptured error failure", createBufferThrown.message)
    }
  }

  @Test
  fun deviceDestroyDeliversPendingCallbacksWhenDeviceLostCallbackThrows() {
    val deviceLostRan = AtomicBoolean(false)
    withCustomDevice(
      deviceLostCallback = DeviceLostCallback { _, _, _ ->
        deviceLostRan.set(true)
        throw IllegalStateException("Device lost failure")
      }
    ) { backendType, customDevice ->
      val pendingCallbackRan = AtomicBoolean(false)
      customDevice.getQueue().use { queue ->
        queuePendingCallbacks(
          backendType,
          customDevice,
          queue,
          onErrorCallback = { pendingCallbackRan.set(true) },
          onResultCallbacks = arrayOf({ pendingCallbackRan.set(true) }),
        ).use {
          assertFalse(
            "Pending callback should not run before device.destroy()",
            pendingCallbackRan.get(),
          )
          val thrown =
            assertThrows(IllegalStateException::class.java) {
              customDevice.destroy()
            }
          assertTrue("deviceLostCallback should have run", deviceLostRan.get())
          assertEquals("Device lost failure", thrown.message)
          assertEquals(0, thrown.suppressed.size)
          assertTrue(
            "Pending callback should still be delivered during device.destroy()",
            pendingCallbackRan.get(),
          )
        }
      }
    }
  }

  @Test
  fun deviceDestroyPreservesSuppressedExceptionWhenDeviceLostAndPendingCallbacksThrow() {
    val deviceLostRan = AtomicBoolean(false)
    withCustomDevice(
      deviceLostCallback = DeviceLostCallback { _, _, _ ->
        deviceLostRan.set(true)
        throw IllegalStateException("Device lost failure")
      }
    ) { backendType, customDevice ->
      val pendingCallbackRan = AtomicBoolean(false)
      val throwPendingFailure: () -> Unit = {
        pendingCallbackRan.set(true)
        throw IllegalArgumentException("Pending callback failure")
      }
      customDevice.getQueue().use { queue ->
        queuePendingCallbacks(
          backendType,
          customDevice,
          queue,
          onErrorCallback = { throwPendingFailure() },
          onResultCallbacks = arrayOf(throwPendingFailure),
        ).use {
          assertFalse(
            "Pending callback should not run before device.destroy()",
            pendingCallbackRan.get(),
          )
          val thrown =
            assertThrows(IllegalStateException::class.java) {
              customDevice.destroy()
            }
          assertTrue("deviceLostCallback should have run", deviceLostRan.get())
          assertTrue(
            "Pending callback should still be delivered during device.destroy()",
            pendingCallbackRan.get(),
          )
          assertEquals("Device lost failure", thrown.message)
          assertEquals(1, thrown.suppressed.size)
          assertEquals(IllegalArgumentException::class.java, thrown.suppressed[0]::class.java)
          assertEquals("Pending callback failure", thrown.suppressed[0].message)
        }
      }
    }
  }

  @Test
  fun requestDeviceDeliversDeviceLostCallbackWhenRequestDeviceErrorCallbackThrows() {
    initLibrary()
    createGPUInstance().use { instance ->
      val adapterRef = AtomicReference<GPUAdapter>()
      instance.requestAdapter(
        callbackExecutor = Executor(Runnable::run),
        callback = object : GPURequestCallback<GPUAdapter> {
          override fun onResult(result: GPUAdapter) {
            adapterRef.set(result)
          }

          override fun onError(exception: Exception) {
            throw AssertionError("Failed to request adapter", exception)
          }
        },
      )
      checkNotNull(adapterRef.get()).use { adapter ->
        val requestDeviceErrorRan = AtomicBoolean(false)
        val deviceLostReason = AtomicReference<Int>()
        val descriptor =
          GPUDeviceDescriptor(
            requiredLimits = GPULimits(minUniformBufferOffsetAlignment = 255),
            deviceLostCallbackExecutor = Executor(Runnable::run),
            uncapturedErrorCallbackExecutor = Executor(Runnable::run),
            deviceLostCallback = DeviceLostCallback { _, reason, _ ->
              deviceLostReason.set(reason)
            },
            uncapturedErrorCallback = null,
          )
        val thrown =
          assertThrows(IllegalStateException::class.java) {
            adapter.requestDevice(
              callbackExecutor = Executor(Runnable::run),
              descriptor = descriptor,
              callback = object : GPURequestCallback<GPUDevice> {
                override fun onResult(result: GPUDevice) {
                  result.close()
                  throw AssertionError("Invalid alignment limit should fail requestDevice")
                }

                override fun onError(exception: Exception) {
                  requestDeviceErrorRan.set(true)
                  throw IllegalStateException("Request device failure")
                }
              },
            )
          }
        assertTrue("requestDevice onError callback should have run", requestDeviceErrorRan.get())
        assertEquals("Request device failure", thrown.message)
        assertEquals(0, thrown.suppressed.size)
        assertEquals(
          "deviceLostCallback should still run with FailedCreation when requestDevice onError throws",
          DeviceLostReason.FailedCreation,
          deviceLostReason.get(),
        )
      }
    }
  }
}
