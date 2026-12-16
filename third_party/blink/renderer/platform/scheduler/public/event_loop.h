// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_SCHEDULER_PUBLIC_EVENT_LOOP_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_SCHEDULER_PUBLIC_EVENT_LOOP_H_

#include <memory>

#include "base/check.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/platform_export.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/deque.h"
#include "third_party/blink/renderer/platform/wtf/wtf.h"
#include "v8/include/v8-cpp-heap-external.h"
#include "v8/include/v8-forward.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-microtask-queue.h"
#include "v8/include/v8-persistent-handle.h"

namespace blink {

class Agent;

namespace scheduler {

class MainThreadSchedulerImpl;

// Represents an event loop. The instance is held by ExecutionContexts.
// https://html.spec.whatwg.org/C#event-loop
//
// Browsing contexts must share the same EventLoop if they have a chance to
// access each other synchronously.
// That is:
//  - Two Documents must share the same EventLoop if they are scriptable with
//    each other.
//  - Workers and Worklets can have its own EventLoop, as no other browsing
//    context can access it synchronously.
//
// The specification says an event loop has (non-micro) task queues. However,
// we process regular tasks in a different granularity; in our implementation,
// a frame has task queues. This is an intentional violation of the
// specification.
//
// Therefore, currently, EventLoop is a unit that just manages a microtask
// queue: <https://html.spec.whatwg.org/C#microtask-queue>
//
// Microtasks queued during a task are executed at the end of the task or
// after a user script is executed (for the exact timings, refer to the
// specification). Some web platform features require this functionality.
//
// Implementation notes: Originally, microtask queues were created in V8
// for JavaScript promises. V8 allocates a default microtask queue per isolate,
// and it still uses the default queue, not the one in this EventLoop class.
// This is not correct in terms of the standards conformance, and we'll
// eventually merge the queues so both Blink and V8 can use the microtask queue
// allocated in the correct granularity.
class PLATFORM_EXPORT EventLoop final {
  USING_FAST_MALLOC(EventLoop);

 public:
  // A pure virtual class implemented by the `environment settings object`.
  // Callbacks exist for steps completed in the microtask completion
  // algorithm.
  class Delegate : public GarbageCollectedMixin {
   public:
    virtual void NotifyRejectedPromises() = 0;
  };

  EventLoop(const EventLoop&) = delete;
  EventLoop& operator=(const EventLoop&) = delete;
  ~EventLoop();

  // Queues |cb| to the backing v8::MicrotaskQueue.
  void EnqueueMicrotask(base::OnceClosure cb);

  // Runs |cb| at the end of microtask checkpoint.
  // The tasks are run when control is returning to C++ from script, after
  // executing a script task (e.g. callback, event) or microtasks
  // (e.g. promise). This is explicitly needed for Indexed DB transactions
  // per spec, but should in general be avoided.
  void EnqueueEndOfMicrotaskCheckpointTask(base::OnceClosure cb);

  // Run any pending tasks.
  void RunEndOfMicrotaskCheckpointTasks();

  // Returns a counter that is incremented each time pending microtasks are
  // discarded without being run. This happens when script execution is
  // terminated during a microtask checkpoint (e.g. by DevTools, when reloading
  // or terminating script while paused). Callers can compare values of this
  // counter to detect that a microtask they enqueued was dropped.
  uint64_t MicrotaskDiscardCount() const { return microtask_discard_count_; }

  // Runs pending microtasks until the queue is empty.
  void PerformMicrotaskCheckpoint();

  // Runs pending microtasks on the isolate's default MicrotaskQueue until it's
  // empty.
  static void PerformIsolateGlobalMicrotasksCheckpoint(v8::Isolate* isolate);

  // Returns the MicrotaskQueue instance to be associated to v8::Context. Pass
  // it to v8::Context::New().
  v8::MicrotaskQueue* microtask_queue() const { return microtask_queue_; }

  class PLATFORM_EXPORT PauseMicrotasksHandle {
   public:
    ~PauseMicrotasksHandle();
    PauseMicrotasksHandle(const PauseMicrotasksHandle& r) = delete;
    PauseMicrotasksHandle& operator=(const PauseMicrotasksHandle& r) = delete;

   private:
    friend class EventLoop;
    explicit PauseMicrotasksHandle(EventLoop& loop)
        : loop_(loop.weak_ptr_factory_.GetWeakPtr()) {
      ++loop.microtasks_pause_count_;
    }
    base::WeakPtr<EventLoop> loop_;
  };

  // Defers microtask checkpoints across all main-thread EventLoops for the
  // lifetime of this scope without modifying per-EventLoop
  // AreMicrotasksPaused() state. Main-thread only.
  class PLATFORM_EXPORT ScopedDeferMicrotasks final {
    DISALLOW_NEW();

   public:
    ScopedDeferMicrotasks();
    ScopedDeferMicrotasks(const ScopedDeferMicrotasks&) = delete;
    ScopedDeferMicrotasks& operator=(const ScopedDeferMicrotasks&) = delete;
    ~ScopedDeferMicrotasks();
  };

  // Returns true if any ScopedDeferMicrotasks is active on the main thread.
  // Main-thread only.
  static bool IsMainThreadMicrotaskCheckpointDeferred() {
    DCHECK(IsMainThread());
    return main_thread_microtask_deferral_depth_ > 0;
  }

  // Suppresses microtask execution for the lifetime of the returned handle.
  // Pending microtasks would be executed as soon as all issued handles go
  // out of scope.
  [[nodiscard]] std::unique_ptr<PauseMicrotasksHandle> PauseMicrotasks();
  bool AreMicrotasksPaused() const { return !!microtasks_pause_count_; }

  // Returns true if microtask checkpoints should be deferred, either because
  // this EventLoop is explicitly paused, an active V8RunMicrotasksScope on
  // this EventLoop was downgraded to kDoNotRunMicrotasks, or a main-thread
  // ScopedDeferMicrotasks is active.
  bool ShouldDeferMicrotaskCheckpoints() const {
    return AreMicrotasksPaused() || deferred_microtasks_scope_depth_ > 0 ||
           (is_main_thread_ && IsMainThreadMicrotaskCheckpointDeferred());
  }

  // Tracks active V8RunMicrotasksScope instances on this EventLoop that were
  // downgraded to kDoNotRunMicrotasks due to deferred checkpoints (which V8
  // does not count in v8::MicrotaskQueue::GetMicrotasksScopeDepth()).
  int DeferredMicrotasksScopeDepth() const {
    return deferred_microtasks_scope_depth_;
  }
  void IncrementDeferredMicrotasksScopeDepth() {
    ++deferred_microtasks_scope_depth_;
  }
  void DecrementDeferredMicrotasksScopeDepth();

 private:
  friend blink::Agent;
  friend class MainThreadSchedulerImpl;

  EventLoop(Delegate* delegate,
            v8::Isolate* isolate,
            v8::MicrotaskQueue* microtask_queue);

  // Tracks whether a main-thread ScopedDeferMicrotasks scope ended since the
  // start of the last MainThreadSchedulerImpl::PerformMicrotaskCheckpoint()
  // pass, so a scripted pause entered inside a microtask re-drains queues that
  // were already visited earlier in that pass. Main-thread only.
  static bool HasDeferredMicrotaskCheckpointPending() {
    DCHECK(IsMainThread());
    return main_thread_deferred_checkpoint_pending_;
  }
  static void ClearDeferredMicrotaskCheckpointPending() {
    DCHECK(IsMainThread());
    main_thread_deferred_checkpoint_pending_ = false;
  }

  static void RunPendingMicrotask(v8::Local<v8::Data> data);
  static void RunEndOfCheckpointTasks(v8::Isolate* isolat, void* data);

  // Main-thread only. Worker EventLoops never read these because
  // `is_main_thread_` short-circuits ShouldDeferMicrotaskCheckpoints().
  static int main_thread_microtask_deferral_depth_;
  static bool main_thread_deferred_checkpoint_pending_;

  WeakPersistent<Delegate> delegate_;
  const raw_ptr<v8::Isolate> isolate_;
  const bool is_main_thread_;
  int microtasks_pause_count_ = 0;
  int deferred_microtasks_scope_depth_ = 0;
  uint64_t microtask_discard_count_ = 0;
  Deque<base::OnceClosure> pending_microtasks_;
  Vector<base::OnceClosure> end_of_checkpoint_tasks_;
  Persistent<v8::MicrotaskQueue> microtask_queue_;
  v8::Global<v8::CppHeapExternal> microtask_data_;

  base::WeakPtrFactory<EventLoop> weak_ptr_factory_{this};
};

}  // namespace scheduler
}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_SCHEDULER_PUBLIC_EVENT_LOOP_H_
