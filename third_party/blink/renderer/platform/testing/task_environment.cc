// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/testing/task_environment.h"

#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/public/web/blink.h"
#include "third_party/blink/renderer/platform/fonts/font_cache.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/loader/fetch/memory_cache.h"
#include "third_party/blink/renderer/platform/network/network_state_notifier.h"
#include "third_party/blink/renderer/platform/scheduler/main_thread/main_thread_scheduler_impl.h"
#include "third_party/blink/renderer/platform/scheduler/public/main_thread_scheduler.h"
#include "third_party/blink/renderer/platform/wtf/wtf.h"

namespace blink::test {

TaskEnvironment::~TaskEnvironment() {
  // Evict MemoryCache resources (e.g., cached data URIs keeping
  // `IsolatedSVGDocumentHost`s alive) and run a full GC before `RunUntilIdle()`
  // so unreachable objects from the test run their prefinalizers/destructors
  // (e.g., cancelling Mojo watchers) before pending tasks are drained.
  MemoryCache::Get()->EvictResources();
  ThreadState::Current()->CollectAllGarbageForTesting();
  RunUntilIdle();

  // Since `SimpleFontData` is associated with `v8::isolate`, invalidate
  // `FontCache` after draining tasks so the GC below destroys any
  // `SimpleFontData` before the isolate is torn down.
  FontCache::Get().Invalidate();

  // Clear caches and run a full GC before resetting `main_thread_overrider_`
  // and destroying the isolate. Repeat if GC posted any cleanup tasks (e.g.,
  // deferred `IsolatedSVGDocumentHost::Shutdown()` from sweeping a nested or
  // task-retained `SVGImage`).
  bool ran_tasks = false;
  for (;;) {
    main_thread_isolate_->ClearCachesAndCollectAllGarbage();
    if (MainThreadIsIdle()) {
      break;
    }
    RunUntilIdle();
    ran_tasks = true;
  }

  // If additional tasks ran above, they may have repopulated `FontCache`.
  // Invalidate `FontCache` once more and collect the resulting `SimpleFontData`
  // before tearing down the isolate.
  if (ran_tasks) {
    FontCache::Get().Invalidate();
    main_thread_isolate_->ClearCachesAndCollectAllGarbage();
  }

  // Restore process-global NetworkStateNotifier state (such as save-data or
  // connection overrides) to its pre-test snapshot so tests cannot pollute
  // subsequent tests in the same batch while preserving process-level test
  // harness initialization.
  network_state_restorer_.reset();

  main_thread_overrider_.reset();
  main_thread_isolate_->DestroyIsolate();
  main_thread_isolate_.reset();
  scheduler_->Shutdown();
}

TaskEnvironment::TaskEnvironment(
    base::test::TaskEnvironment&& scoped_task_environment)
    : base::test::TaskEnvironment(std::move(scoped_task_environment)) {
  CHECK(IsMainThread());
  network_state_restorer_ =
      std::make_unique<ScopedNetworkStateNotifierStateForTesting>(
          GetNetworkStateNotifier());
  scheduler_ =
      std::make_unique<scheduler::MainThreadSchedulerImpl>(sequence_manager());
  DeferredInitFromSubclass(scheduler_->DefaultTaskQueue()->GetTaskQueue());

  main_thread_isolate_.emplace();

  main_thread_overrider_.emplace(scheduler_->CreateMainThread());
}

}  // namespace blink::test
