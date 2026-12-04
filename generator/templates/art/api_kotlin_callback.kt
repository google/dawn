/*
 * Copyright 2026 The Android Open Source Project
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
package {{ kotlin_package }}

import java.util.concurrent.atomic.AtomicReference
import kotlin.coroutines.ContinuationInterceptor
import kotlin.coroutines.CoroutineContext
import kotlin.coroutines.EmptyCoroutineContext
import kotlin.coroutines.resume
import kotlin.coroutines.resumeWithException
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.suspendCancellableCoroutine

private sealed interface AwaitState {
  object PendingInBlock : AwaitState
  object Pending : AwaitState
  object BlockFailed : AwaitState
  class PendingSyncDelivery(val resource: AutoCloseable) : AwaitState
  object Resumed : AwaitState
  object Completed : AwaitState
}

private fun closeQuietly(resource: AutoCloseable) {
  try {
    resource.close()
  } catch (_: Exception) {
    // Ignore cleanup exceptions (for example, DeviceLostException fired synchronously by
    // GPUDevice.close()) so cancellation cleanup cannot crash or mask cancellation.
  }
}

private fun closeWithSuppressed(resource: AutoCloseable, failure: Throwable) {
  try {
    resource.close()
  } catch (closeError: Exception) {
    if (closeError !== failure) {
      failure.addSuppressed(closeError)
    }
  }
}

private fun closeOnDispatcher(context: CoroutineContext, resource: AutoCloseable) {
  val dispatcher = context[ContinuationInterceptor] as? CoroutineDispatcher
  if (dispatcher != null) {
    try {
      if (dispatcher.isDispatchNeeded(EmptyCoroutineContext)) {
        dispatcher.dispatch(EmptyCoroutineContext, Runnable { closeQuietly(resource) })
        return
      }
    } catch (_: Exception) {
      // Fall back to closing inline if the dispatcher rejects the cleanup task.
    }
  }
  closeQuietly(resource)
}

private fun claimForCancellationClose(
  state: AtomicReference<AwaitState>,
  syncState: AwaitState.PendingSyncDelivery?,
): Boolean {
  while (true) {
    val current = state.get()
    val canClaim = current === AwaitState.Resumed || (syncState != null && current === syncState)
    if (!canClaim) return false
    if (state.compareAndSet(current, AwaitState.Completed)) return true
  }
}

private fun claimForResumeFailureClose(
  state: AtomicReference<AwaitState>,
  syncState: AwaitState.PendingSyncDelivery?,
  context: CoroutineContext,
): Boolean {
  while (true) {
    val current = state.get()
    val canClaim =
      (syncState != null && current === syncState) ||
        (current === AwaitState.Resumed && context[ContinuationInterceptor] is CoroutineDispatcher)
    if (!canClaim) return false
    if (state.compareAndSet(current, AwaitState.Completed)) return true
  }
}

/**
 * A generic callback interface for asynchronous GPU requests.
 * @param T The type of the successful result object.
 */
public interface GPURequestCallback<T> {
  public fun onResult(result: T)
  public fun onError(exception: Exception)
}

public suspend fun <T> awaitGPURequest(
  block: (callback: GPURequestCallback<T>) -> Unit,
): T = suspendCancellableCoroutine { continuation ->
  if (!continuation.isActive) {
    return@suspendCancellableCoroutine
  }
  val state = AtomicReference<AwaitState>(AwaitState.PendingInBlock)
  try {
    block(object : GPURequestCallback<T> {
      override fun onResult(result: T) {
        while (true) {
          when (val current = state.get()) {
            AwaitState.PendingInBlock, AwaitState.Pending -> {
              if (result is AutoCloseable) {
                val syncState =
                  if (current === AwaitState.PendingInBlock) {
                    AwaitState.PendingSyncDelivery(result)
                  } else {
                    null
                  }
                val next = syncState ?: AwaitState.Resumed
                if (!state.compareAndSet(current, next)) continue
                try {
                  continuation.resume<T>(result) { _, value, context ->
                    if (
                      value is AutoCloseable && claimForCancellationClose(state, syncState)
                    ) {
                      closeOnDispatcher(context, value)
                    }
                  }
                } catch (t: Throwable) {
                  if (claimForResumeFailureClose(state, syncState, continuation.context)) {
                    closeWithSuppressed(result, t)
                  }
                  throw t
                }
              } else {
                if (!state.compareAndSet(current, AwaitState.Completed)) continue
                continuation.resume(result)
              }
              return
            }
            AwaitState.BlockFailed -> {
              if (!state.compareAndSet(AwaitState.BlockFailed, AwaitState.Completed)) continue
              if (result is AutoCloseable) {
                closeOnDispatcher(continuation.context, result)
              }
              return
            }
            is AwaitState.PendingSyncDelivery, AwaitState.Resumed, AwaitState.Completed -> return
          }
        }
      }

      override fun onError(exception: Exception) {
        while (true) {
          when (val current = state.get()) {
            AwaitState.PendingInBlock, AwaitState.Pending -> {
              if (!state.compareAndSet(current, AwaitState.Completed)) continue
              continuation.resumeWithException(exception)
              return
            }
            AwaitState.BlockFailed -> {
              if (!state.compareAndSet(AwaitState.BlockFailed, AwaitState.Completed)) continue
              return
            }
            is AwaitState.PendingSyncDelivery, AwaitState.Resumed, AwaitState.Completed -> return
          }
        }
      }
    })
  } catch (t: Throwable) {
    while (true) {
      when (val current = state.get()) {
        AwaitState.PendingInBlock -> {
          if (state.compareAndSet(AwaitState.PendingInBlock, AwaitState.BlockFailed)) break
        }
        is AwaitState.PendingSyncDelivery -> {
          if (state.compareAndSet(current, AwaitState.Completed)) {
            closeWithSuppressed(current.resource, t)
            break
          }
        }
        else -> break
      }
    }
    // Detach the aborted continuation from its parent Job without cancelling the parent.
    continuation.cancel(t)
    throw t
  }
  while (true) {
    when (val current = state.get()) {
      AwaitState.PendingInBlock -> {
        if (state.compareAndSet(AwaitState.PendingInBlock, AwaitState.Pending)) break
      }
      is AwaitState.PendingSyncDelivery -> {
        if (state.compareAndSet(current, AwaitState.Resumed)) break
      }
      else -> break
    }
  }
}

/**
 * Common Base Class for all JNI Runnables.
 *
 * This handles the "Transport Layer" errors. If the native side reports a non-Success
 * status (like DeviceLost or Unknown), this class handles it immediately.
 *
 * @param T The type expected by the callback.
 */
internal abstract class BaseGPURequestRunnable<T>(
  protected val callback: GPURequestCallback<T>,
  protected val status: Int,
  protected val message: String
) : Runnable {

  override fun run() {
    if (status != Status.Success) {
      callback.onError(WebGpuException(status = status, reason = message))
      return
    }

    handleSuccess()
  }

  /**
   * Called only if status == Status.Success.
   * Implementations should check their specific 'result' payload here.
   */
  abstract fun handleSuccess()
}

/**
 * Handles cases where a Result Object (T) is returned.
 */
internal class GPURequestCallbackRunnable<T>(
  callback: GPURequestCallback<T>,
  status: Int,
  message: String,
  private val result: T?,
) : BaseGPURequestRunnable<T>(callback, status, message) {

  override fun handleSuccess() {
    if (result == null) {
      callback.onError(WebGpuException(status = status, reason = "Null value returned"))
    } else {
      callback.onResult(result)
    }
  }
}

/**
 * Handles cases where the native function returns void (Kotlin Unit).
 */
internal class GPURequestCallbackVoidRunnable(
  callback: GPURequestCallback<Unit>,
  status: Int,
  message: String,
) : BaseGPURequestRunnable<Unit>(callback, status, message) {

  override fun handleSuccess() {
    callback.onResult(Unit)
  }
}

/**
 * Handles cases where the "Success" payload is actually an Error Code integer.
 */
internal class GPURequestCallbackErrorTypeRunnable(
  callback: GPURequestCallback<@ErrorType.Type Int>,
  status: Int,
  private val type: @ErrorType.Type Int,
  message: String,
) : BaseGPURequestRunnable<Int>(callback, status, message) {

  override fun handleSuccess() {
    if (type != ErrorType.NoError) {
      callback.onError(WebGpuRuntimeException.create(type, message))
    } else {
      callback.onResult(type)
    }
  }
}