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

package androidx.webgpu

import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicReference
import kotlin.coroutines.AbstractCoroutineContextElement
import kotlin.coroutines.Continuation
import kotlin.coroutines.ContinuationInterceptor
import kotlin.coroutines.CoroutineContext
import kotlin.coroutines.EmptyCoroutineContext
import kotlin.coroutines.startCoroutine
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineExceptionHandler
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Assert.fail
import org.junit.Test

class AwaitGPURequestTest {
  private class FakeResource(
    private val onClose: (() -> Unit)? = null,
  ) : AutoCloseable {
    var closeCount: Int = 0
      private set

    override fun close() {
      closeCount++
      onClose?.invoke()
    }
  }

  private class QueuedDispatcher : CoroutineDispatcher() {
    private val queue = ArrayDeque<Runnable>()
    var isRunningOnDispatcher: Boolean = false
      private set

    override fun dispatch(context: CoroutineContext, block: Runnable) {
      queue.addLast(block)
    }

    fun runAll() {
      while (queue.isNotEmpty()) {
        val task = queue.removeFirst()
        isRunningOnDispatcher = true
        try {
          task.run()
        } finally {
          isRunningOnDispatcher = false
        }
      }
    }
  }

  @Test
  fun onResultResumesWithResultWithoutClosing() = runBlocking {
    val callbackRef = AtomicReference<GPURequestCallback<FakeResource>>()
    val received = AtomicReference<FakeResource>()
    val job =
      launch(start = CoroutineStart.UNDISPATCHED) {
        received.set(awaitGPURequest { callback -> callbackRef.set(callback) })
      }
    assertTrue(job.isActive)

    val resource = FakeResource()
    val callback = callbackRef.get()
    assertNotNull(callback)
    callback.onResult(resource)
    job.join()

    assertSame(resource, received.get())
    assertEquals(0, resource.closeCount)
  }

  @Test
  fun cancelledBeforeOnResultClosesAutoCloseableOnDispatcher() = runBlocking {
    val dispatcher = QueuedDispatcher()
    val callbackRef = AtomicReference<GPURequestCallback<FakeResource>>()
    val resumed = AtomicBoolean(false)
    val job =
      launch(dispatcher) {
        val result = awaitGPURequest { callback -> callbackRef.set(callback) }
        resumed.set(true)
        fail("Expected cancellation, got $result")
      }
    dispatcher.runAll()
    assertTrue(job.isActive)

    job.cancel()
    dispatcher.runAll()
    job.join()

    val closedOnDispatcher = AtomicBoolean(false)
    val resource = FakeResource { closedOnDispatcher.set(dispatcher.isRunningOnDispatcher) }
    val callback = callbackRef.get()
    assertNotNull(callback)
    // Deliver off-dispatcher (e.g., from a worker thread) after cancellation; cleanup must
    // be posted to the coroutine's dispatcher instead of running inline off-thread.
    callback.onResult(resource)
    assertEquals(0, resource.closeCount)

    dispatcher.runAll()

    assertTrue(job.isCancelled)
    assertFalse(resumed.get())
    assertEquals(1, resource.closeCount)
    assertTrue(closedOnDispatcher.get())
  }

  @Test
  fun cancelledWhileResumptionQueuedClosesAutoCloseableOnDispatcher() = runBlocking {
    val dispatcher = QueuedDispatcher()
    val callbackRef = AtomicReference<GPURequestCallback<FakeResource>>()
    val received = AtomicReference<FakeResource>()
    val job =
      launch(dispatcher) {
        received.set(awaitGPURequest { callback -> callbackRef.set(callback) })
      }
    dispatcher.runAll()
    assertTrue(job.isActive)

    val closedOnDispatcher = AtomicBoolean(false)
    val resource = FakeResource { closedOnDispatcher.set(dispatcher.isRunningOnDispatcher) }
    val callback = callbackRef.get()
    assertNotNull(callback)
    // Resume while active so resumption is queued on the dispatcher, then cancel before
    // the resumed coroutine runs.
    callback.onResult(resource)
    job.cancel()
    dispatcher.runAll()
    job.join()

    assertTrue(job.isCancelled)
    assertNull(received.get())
    assertEquals(1, resource.closeCount)
    assertTrue(closedOnDispatcher.get())
  }

  @Test
  fun cancelledDuringSyncBlockAfterOnResultClosesAutoCloseableOnDispatcher() = runBlocking {
    val dispatcher = QueuedDispatcher()
    val closedOnDispatcher = AtomicBoolean(false)
    val resource = FakeResource { closedOnDispatcher.set(dispatcher.isRunningOnDispatcher) }
    val received = AtomicReference<FakeResource>()
    lateinit var job: Job
    job =
      launch(dispatcher) {
        received.set(
          awaitGPURequest { callback ->
            callback.onResult(resource)
            job.cancel()
            assertEquals(0, resource.closeCount)
          }
        )
      }
    dispatcher.runAll()
    job.join()

    assertTrue(job.isCancelled)
    assertNull(received.get())
    assertEquals(1, resource.closeCount)
    assertTrue(closedOnDispatcher.get())
  }

  @Test
  fun cancelledBeforeOnErrorIgnoresException() = runBlocking {
    val callbackRef = AtomicReference<GPURequestCallback<Unit>>()
    val caughtError = AtomicReference<Throwable>()
    val job =
      launch(start = CoroutineStart.UNDISPATCHED) {
        try {
          awaitGPURequest { callback -> callbackRef.set(callback) }
        } catch (e: Throwable) {
          caughtError.set(e)
          throw e
        }
      }
    assertTrue(job.isActive)

    job.cancel()
    job.join()

    val callback = callbackRef.get()
    assertNotNull(callback)
    callback.onError(WebGpuException(status = Status.Error, reason = "late error"))

    assertTrue(job.isCancelled)
    assertTrue(caughtError.get() is CancellationException)
  }

  @Test
  fun preCancelledCoroutineSkipsBlock() = runBlocking {
    val blockCalled = AtomicBoolean(false)
    val caughtError = AtomicReference<Throwable>()
    val job =
      launch(start = CoroutineStart.UNDISPATCHED) {
        coroutineContext[Job]!!.cancel()
        try {
          val result = awaitGPURequest<FakeResource> { _ -> blockCalled.set(true) }
          fail("Expected CancellationException, got $result")
        } catch (e: Throwable) {
          caughtError.set(e)
          throw e
        }
      }
    job.join()

    assertTrue(job.isCancelled)
    assertTrue(caughtError.get() is CancellationException)
    assertFalse(blockCalled.get())
  }

  @Test
  fun closeExceptionOnCancellationDoesNotCrash() = runBlocking {
    val dispatcher = QueuedDispatcher()
    val uncaught = AtomicReference<Throwable>()
    val exceptionHandler = CoroutineExceptionHandler { _, t -> uncaught.set(t) }

    // Case 1: close() throws during dispatched cleanup after queued-resumption cancellation.
    // Cleanup runs as a plain Runnable on EmptyCoroutineContext, so an uncaught close() exception
    // would throw out of dispatcher.runAll() rather than reaching exceptionHandler.
    val callbackRef1 = AtomicReference<GPURequestCallback<FakeResource>>()
    val job1 =
      launch(dispatcher + exceptionHandler) {
        val result = awaitGPURequest<FakeResource> { callback -> callbackRef1.set(callback) }
        fail("Expected cancellation, got $result")
      }
    dispatcher.runAll()
    val resource1 = FakeResource { throw WebGpuException(status = Status.Error, reason = "lost") }
    callbackRef1.get().onResult(resource1)
    job1.cancel()
    dispatcher.runAll()
    job1.join()

    assertEquals(1, resource1.closeCount)
    assertNull(uncaught.get())

    // Case 2: close() throws on late onResult after cancellation (dispatched Runnable must not
    // throw out of dispatcher.runAll()).
    val callbackRef2 = AtomicReference<GPURequestCallback<FakeResource>>()
    val job2 =
      launch(dispatcher) {
        val result = awaitGPURequest<FakeResource> { callback -> callbackRef2.set(callback) }
        fail("Expected cancellation, got $result")
      }
    dispatcher.runAll()
    job2.cancel()
    dispatcher.runAll()
    job2.join()
    val resource2 = FakeResource { throw WebGpuException(status = Status.Error, reason = "lost") }
    callbackRef2.get().onResult(resource2)
    dispatcher.runAll()

    assertEquals(1, resource2.closeCount)

    // Case 3: close() throws during inline cleanup (isDispatchNeeded == false), where an uncaught
    // exception in resume's onCancellation handler would route to exceptionHandler.
    val inlineDispatcher =
      object : CoroutineDispatcher() {
        override fun isDispatchNeeded(context: CoroutineContext): Boolean = false

        override fun dispatch(context: CoroutineContext, block: Runnable) {
          fail("dispatch should not be called when isDispatchNeeded is false")
        }
      }
    val callbackRef3 = AtomicReference<GPURequestCallback<FakeResource>>()
    val job3 =
      launch(inlineDispatcher + exceptionHandler) {
        val result = awaitGPURequest<FakeResource> { callback -> callbackRef3.set(callback) }
        fail("Expected cancellation, got $result")
      }
    job3.cancel()
    job3.join()
    val resource3 = FakeResource { throw WebGpuException(status = Status.Error, reason = "lost") }
    callbackRef3.get().onResult(resource3)

    assertEquals(1, resource3.closeCount)
    assertNull(uncaught.get())
  }

  @Test
  fun duplicateOnResultIgnoresSubsequentCalls() = runBlocking {
    val dispatcher = QueuedDispatcher()
    val callbackRef = AtomicReference<GPURequestCallback<FakeResource>>()
    val received = AtomicReference<FakeResource>()
    val job =
      launch(dispatcher) {
        received.set(awaitGPURequest { callback -> callbackRef.set(callback) })
      }
    dispatcher.runAll()

    val first = FakeResource()
    val second = FakeResource()
    val callback = callbackRef.get()
    assertNotNull(callback)
    callback.onResult(first)
    // Duplicate calls before and after delivery are ignored under the single-shot contract.
    callback.onResult(first)
    dispatcher.runAll()
    job.join()
    callback.onResult(first)
    callback.onResult(second)
    dispatcher.runAll()

    assertSame(first, received.get())
    assertEquals(0, first.closeCount)
    assertEquals(0, second.closeCount)
  }

  @Test
  fun duplicateOnResultAfterCancellationDoesNotDoubleClose() = runBlocking {
    val dispatcher = QueuedDispatcher()

    // Case 1: duplicate onResult(same) after cancellation before first onResult.
    val callbackRef1 = AtomicReference<GPURequestCallback<FakeResource>>()
    val job1 =
      launch(dispatcher) {
        val result = awaitGPURequest<FakeResource> { callback -> callbackRef1.set(callback) }
        fail("Expected cancellation, got $result")
      }
    dispatcher.runAll()
    job1.cancel()
    dispatcher.runAll()
    job1.join()

    val resource1 = FakeResource()
    val callback1 = callbackRef1.get()
    assertNotNull(callback1)
    callback1.onResult(resource1)
    callback1.onResult(resource1)
    dispatcher.runAll()
    assertEquals(1, resource1.closeCount)

    // Case 2: duplicate onResult(same) after cancellation while resumption was queued.
    val callbackRef2 = AtomicReference<GPURequestCallback<FakeResource>>()
    val job2 =
      launch(dispatcher) {
        val result = awaitGPURequest<FakeResource> { callback -> callbackRef2.set(callback) }
        fail("Expected cancellation, got $result")
      }
    dispatcher.runAll()

    val resource2 = FakeResource()
    val callback2 = callbackRef2.get()
    assertNotNull(callback2)
    callback2.onResult(resource2)
    job2.cancel()
    dispatcher.runAll()
    job2.join()
    callback2.onResult(resource2)
    dispatcher.runAll()
    assertEquals(1, resource2.closeCount)
  }

  @Test
  fun blockThrowingClosesAutoCloseable() = runBlocking {
    val resource = FakeResource()
    val expected = IllegalStateException("block failed")
    try {
      awaitGPURequest<FakeResource> { callback ->
        callback.onResult(resource)
        throw expected
      }
      fail("Expected IllegalStateException")
    } catch (actual: IllegalStateException) {
      assertSame(expected, actual)
    }
    assertEquals(1, resource.closeCount)
  }

  @Test
  fun blockThrowingBeforeLateAsyncOnResultClosesAutoCloseableOnDispatcher() = runBlocking {
    val dispatcher = QueuedDispatcher()
    val callbackRef = AtomicReference<GPURequestCallback<FakeResource>>()
    val caughtError = AtomicReference<Throwable>()
    val expected = IllegalStateException("block failed before callback")
    val job =
      launch(dispatcher) {
        try {
          val result =
            awaitGPURequest<FakeResource> { callback ->
              callbackRef.set(callback)
              throw expected
            }
          fail("Expected IllegalStateException, got $result")
        } catch (e: IllegalStateException) {
          caughtError.set(e)
        }
      }
    dispatcher.runAll()
    job.join()

    assertSame(expected, caughtError.get())
    assertFalse(job.isCancelled)

    val closedOnDispatcher = AtomicBoolean(false)
    val resource = FakeResource { closedOnDispatcher.set(dispatcher.isRunningOnDispatcher) }
    val callback = callbackRef.get()
    assertNotNull(callback)
    callback.onResult(resource)
    assertEquals(0, resource.closeCount)

    dispatcher.runAll()
    // A duplicate late onResult after cleanup must not double-close the handle.
    callback.onResult(resource)
    dispatcher.runAll()

    assertEquals(1, resource.closeCount)
    assertTrue(closedOnDispatcher.get())
  }

  @Test
  fun blockThrowingWithThrowingCloseAttachesSuppressedAndGuardsSelfSuppression() = runBlocking {
    // Distinct close exception is attached as suppressed on the primary block failure.
    val blockFailure = IllegalStateException("block failed")
    val closeFailure = WebGpuException(status = Status.Error, reason = "close failed")
    val resource1 = FakeResource { throw closeFailure }
    try {
      awaitGPURequest<FakeResource> { callback ->
        callback.onResult(resource1)
        throw blockFailure
      }
      fail("Expected IllegalStateException")
    } catch (actual: IllegalStateException) {
      assertSame(blockFailure, actual)
      assertEquals(1, actual.suppressed.size)
      assertSame(closeFailure, actual.suppressed[0])
    }
    assertEquals(1, resource1.closeCount)

    // Throwing the exact same exception instance from close() must not trigger self-suppression.
    val sharedFailure = IllegalStateException("shared failure")
    val resource2 = FakeResource { throw sharedFailure }
    try {
      awaitGPURequest<FakeResource> { callback ->
        callback.onResult(resource2)
        throw sharedFailure
      }
      fail("Expected IllegalStateException")
    } catch (actual: IllegalStateException) {
      assertSame(sharedFailure, actual)
      assertEquals(0, actual.suppressed.size)
    }
    assertEquals(1, resource2.closeCount)
  }

  @Test
  fun closeOnDispatcherFallsBackInline() = runBlocking {
    // Case 1: CoroutineDispatcher with isDispatchNeeded == false closes inline without dispatching.
    val dispatchCalled = AtomicBoolean(false)
    val inlineDispatcher =
      object : CoroutineDispatcher() {
        override fun isDispatchNeeded(context: CoroutineContext): Boolean = false

        override fun dispatch(context: CoroutineContext, block: Runnable) {
          dispatchCalled.set(true)
          block.run()
        }
      }
    val callbackRef1 = AtomicReference<GPURequestCallback<FakeResource>>()
    val job1 =
      launch(inlineDispatcher) {
        val result = awaitGPURequest<FakeResource> { callback -> callbackRef1.set(callback) }
        fail("Expected cancellation, got $result")
      }
    job1.cancel()
    job1.join()
    val resource1 = FakeResource()
    callbackRef1.get().onResult(resource1)
    assertEquals(1, resource1.closeCount)
    assertFalse(dispatchCalled.get())

    // Case 2: No CoroutineDispatcher in context closes inline.
    val bareJob = Job()
    val callbackRef2 = AtomicReference<GPURequestCallback<FakeResource>>()
    val completionResult = AtomicReference<Result<FakeResource>>()
    val suspendBlock: suspend () -> FakeResource = {
      awaitGPURequest { callback -> callbackRef2.set(callback) }
    }
    suspendBlock.startCoroutine(
      object : Continuation<FakeResource> {
        override val context: CoroutineContext = bareJob + EmptyCoroutineContext

        override fun resumeWith(result: Result<FakeResource>) {
          completionResult.set(result)
        }
      }
    )
    bareJob.cancel()
    val resource2 = FakeResource()
    callbackRef2.get().onResult(resource2)
    assertEquals(1, resource2.closeCount)
    assertTrue(completionResult.get()?.exceptionOrNull() is CancellationException)

    // Case 3: CoroutineDispatcher rejecting cleanup dispatch falls back to closing inline.
    var rejectCleanupDispatch = false
    val rejectingDispatcher =
      object : CoroutineDispatcher() {
        private val queue = ArrayDeque<Runnable>()

        override fun dispatch(context: CoroutineContext, block: Runnable) {
          if (rejectCleanupDispatch) {
            throw IllegalStateException("dispatcher shut down")
          }
          queue.addLast(block)
        }

        fun runAll() {
          while (queue.isNotEmpty()) {
            queue.removeFirst().run()
          }
        }
      }
    val callbackRef3 = AtomicReference<GPURequestCallback<FakeResource>>()
    val job3 =
      launch(rejectingDispatcher) {
        val result = awaitGPURequest<FakeResource> { callback -> callbackRef3.set(callback) }
        fail("Expected cancellation, got $result")
      }
    rejectingDispatcher.runAll()
    job3.cancel()
    rejectingDispatcher.runAll()
    job3.join()
    rejectCleanupDispatch = true
    val resource3 = FakeResource()
    callbackRef3.get().onResult(resource3)
    assertEquals(1, resource3.closeCount)
  }

  @Test
  fun customInterceptorThrowingAfterInlineResumeDoesNotCloseLiveResource() {
    val interceptorFailure = IllegalStateException("interceptor failed after delivery")
    var throwAfterResume = false
    val throwingInterceptor =
      object :
        AbstractCoroutineContextElement(ContinuationInterceptor),
        ContinuationInterceptor {
        override fun <T> interceptContinuation(continuation: Continuation<T>): Continuation<T> =
          object : Continuation<T> {
            override val context: CoroutineContext = continuation.context

            override fun resumeWith(result: Result<T>) {
              continuation.resumeWith(result)
              if (throwAfterResume) {
                throw interceptorFailure
              }
            }
          }
      }

    val callbackRef = AtomicReference<GPURequestCallback<FakeResource>>()
    val received = AtomicReference<FakeResource>()
    val suspendBlock: suspend () -> FakeResource = {
      awaitGPURequest { callback -> callbackRef.set(callback) }
    }
    suspendBlock.startCoroutine(
      object : Continuation<FakeResource> {
        override val context: CoroutineContext = Job() + throwingInterceptor

        override fun resumeWith(result: Result<FakeResource>) {
          received.set(result.getOrThrow())
        }
      }
    )

    throwAfterResume = true
    val resource = FakeResource()
    val callback = callbackRef.get()
    assertNotNull(callback)
    try {
      callback.onResult(resource)
      fail("Expected interceptor failure")
    } catch (actual: IllegalStateException) {
      assertSame(interceptorFailure, actual)
    }
    // Live resource was already delivered to the caller and must not be closed, even on duplicate
    // onResult after the interceptor threw.
    callback.onResult(resource)
    assertSame(resource, received.get())
    assertEquals(0, resource.closeCount)
  }

  @Test
  fun dispatchFailureDuringResumeClosesAutoCloseable() {
    val dispatchFailure = IllegalStateException("dispatcher rejected resumption")
    var failNextDispatch = false
    val dispatcher =
      object : CoroutineDispatcher() {
        private val queue = ArrayDeque<Runnable>()

        override fun dispatch(context: CoroutineContext, block: Runnable) {
          if (failNextDispatch) {
            throw dispatchFailure
          }
          queue.addLast(block)
        }

        fun runAll() {
          while (queue.isNotEmpty()) {
            queue.removeFirst().run()
          }
        }
      }

    // Use a standalone scope because a failed dispatch leaves the coroutine unable to complete.
    val scope = CoroutineScope(Job() + dispatcher)
    val callbackRef = AtomicReference<GPURequestCallback<FakeResource>>()
    val job =
      scope.launch {
        val result = awaitGPURequest<FakeResource> { callback -> callbackRef.set(callback) }
        fail("Expected dispatch failure, got $result")
      }
    dispatcher.runAll()
    assertTrue(job.isActive)

    failNextDispatch = true
    val resource = FakeResource()
    try {
      callbackRef.get().onResult(resource)
      fail("Expected dispatch failure")
    } catch (e: Throwable) {
      // Coroutines 1.10+ wraps dispatch failures in DispatchException; 1.9.0 throws directly.
      assertTrue(e === dispatchFailure || e.cause === dispatchFailure)
    }
    assertEquals(1, resource.closeCount)
  }
}
