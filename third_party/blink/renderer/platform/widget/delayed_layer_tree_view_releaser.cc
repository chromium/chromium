// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/widget/delayed_layer_tree_view_releaser.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

#include "base/byte_size.h"
#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory_coordinator/memory_consumer.h"
#include "base/memory_coordinator/memory_consumer_registry.h"
#include "base/memory_coordinator/memory_limit.h"
#include "base/memory_coordinator/traits.h"
#include "base/sequence_checker.h"
#include "base/system/sys_info.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/renderer/platform/instrumentation/memory_coordinator/memory_consumer_registration.h"
#include "third_party/blink/renderer/platform/scheduler/public/main_thread_scheduler.h"
#include "third_party/blink/renderer/platform/scheduler/public/thread_scheduler.h"
#include "third_party/blink/renderer/platform/scheduler/public/widget_scheduler.h"
#include "third_party/blink/renderer/platform/widget/compositing/layer_tree_view.h"
#include "third_party/blink/renderer/platform/widget/input/widget_input_handler_manager.h"
#include "third_party/blink/renderer/platform/wtf/ref_counted.h"
#include "third_party/blink/renderer/platform/wtf/wtf.h"

namespace blink {

namespace {

void ReleaseLayerTreeViewAndShutdown(
    scoped_refptr<scheduler::WidgetScheduler> scheduler,
    scoped_refptr<WidgetInputHandlerManager> manager,
    std::unique_ptr<LayerTreeView> view) {
  const bool released_view = !!view;
  view.reset();
  manager.reset();
  scheduler->Shutdown();
  if (Platform* platform = Platform::Current();
      released_view && platform &&
      base::FeatureList::IsEnabled(
          features::kFlushGpuChannelOnLayerTreeViewRelease)) {
    // Releasing the `LayerTreeView` destroyed its SharedImages (e.g.
    // all of its tile resources). Their destruction requests are
    // deferred GPU channel messages, which are only sent with the
    // next flush, or after `GpuChannelHost::kDelayForEnsuringFlush`.
    // On an idle page the next flush is often the next
    // navigation's first raster, and the GPU service then has to
    // destroy the whole backlog before it can create that
    // navigation's SharedImages. Send them right away instead.
    platform->FlushGpuChannelIfEstablished();
  }
}

bool ShouldDeferLayerTreeViewDeletion() {
  ThreadScheduler* thread_scheduler = ThreadScheduler::Current();
  MainThreadScheduler* main_thread_scheduler =
      thread_scheduler ? thread_scheduler->ToMainThreadScheduler() : nullptr;
  return main_thread_scheduler &&
         main_thread_scheduler
             ->IsWaitingForMainFrameContentfulPaintPresentation();
}

// Holds a detached `LayerTreeView` across post-FCP deferral retries so that
// memory pressure, subsequent swaps, or FCP/hide hints can flush teardown
// without waiting for the retry timer or deadline.
//
// Refcounted rather than uniquely owned by a single task because retry timers,
// early eviction (`FlushSoon`), and FCP/visibility hints (`NotifyPending`) can
// leave multiple non-nestable callbacks queued concurrently. `ReleaseNow()`
// eagerly frees `view_`, `manager_`, and `scheduler_` on the first task to
// execute; any remaining queued callbacks exit early and drop the last ref.
class DelayedLayerTreeViewReleaser final
    : public RefCounted<DelayedLayerTreeViewReleaser>,
      public base::MemoryConsumer {
 public:
  static void Start(scoped_refptr<base::SingleThreadTaskRunner> cleanup_runner,
                    scoped_refptr<scheduler::WidgetScheduler> scheduler,
                    scoped_refptr<WidgetInputHandlerManager> manager,
                    std::unique_ptr<LayerTreeView> view,
                    base::TimeTicks earliest_release_time,
                    base::TimeTicks max_deferral_deadline,
                    base::TimeDelta task_delay) {
    auto releaser = base::AdoptRef(new DelayedLayerTreeViewReleaser(
        std::move(cleanup_runner), std::move(scheduler), std::move(manager),
        std::move(view), earliest_release_time, max_deferral_deadline));
    DCHECK_CALLED_ON_VALID_SEQUENCE(releaser->sequence_checker_);
    DelayedLayerTreeViewReleaser*& pending_releaser = PendingSlot();
    if (pending_releaser) {
      // Keep at most one detached `LayerTreeView` deferred at a time so rapid
      // redirects do not accumulate compositor/GPU resources.
      pending_releaser->FlushSoon();
    }
    pending_releaser = releaser.get();
    releaser->ScheduleTryRelease(task_delay);
  }

  static void NotifyPending() {
    if (DelayedLayerTreeViewReleaser* pending_releaser = PendingSlot()) {
      pending_releaser->MaybeRetryAfterHint();
    }
  }

 private:
  friend class RefCounted<DelayedLayerTreeViewReleaser>;

  DelayedLayerTreeViewReleaser(
      scoped_refptr<base::SingleThreadTaskRunner> cleanup_runner,
      scoped_refptr<scheduler::WidgetScheduler> scheduler,
      scoped_refptr<WidgetInputHandlerManager> manager,
      std::unique_ptr<LayerTreeView> view,
      base::TimeTicks earliest_release_time,
      base::TimeTicks max_deferral_deadline)
      : cleanup_runner_(std::move(cleanup_runner)),
        scheduler_(std::move(scheduler)),
        manager_(std::move(manager)),
        view_(std::move(view)),
        earliest_release_time_(earliest_release_time),
        max_deferral_deadline_(max_deferral_deadline) {
    CHECK(view_);
    if (base::MemoryConsumerRegistry::Exists()) {
      static constexpr base::MemoryConsumerTraits kTraits{
          base::MemoryConsumerTraits::EstimatedMemoryUsage::kMedium,
          base::MemoryConsumerTraits::ReleaseMemoryDataAccess::kReads,
          base::MemoryConsumerTraits::InformationRetention::kLossless,
          base::MemoryConsumerTraits::ExecutionType::kAsynchronous,
          base::MemoryConsumerTraits::SupportsMemoryLimit::kNo,
          base::MemoryConsumerTraits::IsStateful::kNo};
      memory_consumer_registration_.emplace(
          "DelayedLayerTreeViewReleaser", kTraits, this,
          MemoryConsumerRegistration::CheckUnregister::kDisabled);
    }
  }

  ~DelayedLayerTreeViewReleaser() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    ClearPendingSlotIfThis();
    UnregisterMemoryConsumer();
  }

  // Tracks at most one deferred `LayerTreeView` on the renderer main thread so
  // rapid redirects evict older detached views immediately and FCP/visibility
  // hints can trigger teardown without waiting for the retry timer.
  static DelayedLayerTreeViewReleaser*& PendingSlot() {
    CHECK(IsMainThread());
    static DelayedLayerTreeViewReleaser* pending_releaser = nullptr;
    return pending_releaser;
  }

  void MaybeRetryAfterHint() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (scheduler_ && base::TimeTicks::Now() >= earliest_release_time_) {
      // Bounce through a non-nestable task so the triggering callback finishes
      // updating scheduler FCP/visibility state before checking
      // `ShouldDeferLayerTreeViewDeletion()`.
      ScheduleTryRelease(base::TimeDelta());
    }
  }

  void ClearPendingSlotIfThis() {
    DelayedLayerTreeViewReleaser*& pending_releaser = PendingSlot();
    if (pending_releaser == this) {
      pending_releaser = nullptr;
    }
  }

  void UnregisterMemoryConsumer() {
    if (memory_consumer_registration_) {
      memory_consumer_registration_->Dispose();
      memory_consumer_registration_.reset();
    }
  }

  void ScheduleTryRelease(base::TimeDelta delay) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    const uint64_t try_id = ++next_try_release_id_;
    cleanup_runner_->PostNonNestableDelayedTask(
        FROM_HERE,
        base::BindOnce(&DelayedLayerTreeViewReleaser::TryRelease,
                       base::WrapRefCounted(this), try_id),
        delay);
  }

  void FlushSoon() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (!scheduler_) {
      return;
    }
    ++next_try_release_id_;
    ClearPendingSlotIfThis();
    cleanup_runner_->PostNonNestableTask(
        FROM_HERE, base::BindOnce(&DelayedLayerTreeViewReleaser::ReleaseNow,
                                  base::WrapRefCounted(this)));
  }

  void TryRelease(uint64_t try_id) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (!scheduler_ || try_id != next_try_release_id_) {
      return;
    }

    // Mark the detached widget hidden once the initial delay has elapsed so it
    // does not keep `RenderWidgetSignals` visible during post-FCP retries.
    scheduler_->SetHidden(true);

    // Deferring the synchronous `ProxyMain::Stop()` teardown avoids stalling
    // both `CrRendererMain` and `Compositor` behind the new document's
    // first-paint raster work when a same-process navigation takes longer than
    // `deletion_task_delay`. Skip deferral if the process is already under
    // memory pressure.
    if (memory_limit() > base::MemoryLimit::ModeratePressureThreshold()) {
      const base::TimeTicks now = base::TimeTicks::Now();
      if (now < max_deferral_deadline_ && ShouldDeferLayerTreeViewDeletion()) {
        const base::TimeDelta configured_retry = std::max(
            base::Milliseconds(1),
            features::kDeferLayerTreeViewDeletionUntilPostFcpRetryDelayParam
                .Get());
        const base::TimeDelta retry_delay =
            std::min(configured_retry, max_deferral_deadline_ - now);
        ScheduleTryRelease(retry_delay);
        return;
      }
    }

    ReleaseNow();
  }

  void ReleaseNow() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (!scheduler_) {
      return;
    }
    ClearPendingSlotIfThis();
    UnregisterMemoryConsumer();
    ReleaseLayerTreeViewAndShutdown(std::move(scheduler_), std::move(manager_),
                                    std::move(view_));
  }

  // base::MemoryConsumer:
  void OnUpdateMemoryLimit() override {}
  void OnReleaseMemory() override { FlushSoon(); }

  scoped_refptr<base::SingleThreadTaskRunner> cleanup_runner_;
  // Destruction order is load-bearing if this releaser is destroyed before
  // `ReleaseNow()`: `view_` (`LayerTreeHost`) must be destroyed before
  // `manager_` (`WidgetInputHandlerManager`), which must be destroyed before
  // `scheduler_` (`WidgetScheduler`).
  scoped_refptr<scheduler::WidgetScheduler> scheduler_;
  scoped_refptr<WidgetInputHandlerManager> manager_;
  std::unique_ptr<LayerTreeView> view_;
  const base::TimeTicks earliest_release_time_;
  const base::TimeTicks max_deferral_deadline_;
  uint64_t next_try_release_id_ = 0;
  std::optional<MemoryConsumerRegistration> memory_consumer_registration_;
  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace

void ScheduleLayerTreeViewRelease(
    scoped_refptr<base::SingleThreadTaskRunner> cleanup_runner,
    scoped_refptr<scheduler::WidgetScheduler> scheduler,
    scoped_refptr<WidgetInputHandlerManager> manager,
    std::unique_ptr<LayerTreeView> view,
    bool delay_release) {
  base::TimeDelta task_delay;
  if (delay_release) {
#if BUILDFLAG(IS_ANDROID)
    CHECK(!Platform::Current()
               ->IsSynchronousCompositingEnabledForAndroidWebView());
#endif
    CHECK(base::FeatureList::IsEnabled(
        blink::features::kDelayLayerTreeViewDeletionOnLocalSwap));
    task_delay =
        features::kDelayLayerTreeViewDeletionOnLocalSwapTaskDelayParam.Get();
    if (view && base::FeatureList::IsEnabled(
                    features::kDeferLayerTreeViewDeletionUntilPostFcp)) {
      const int min_ram_mb =
          features::kDeferLayerTreeViewDeletionUntilPostFcpMinRamMbParam.Get();
      const bool has_sufficient_ram =
          min_ram_mb <= 0 || base::SysInfo::AmountOfTotalPhysicalMemory() >=
                                 base::MiB(static_cast<uint64_t>(min_ram_mb));
      const base::TimeDelta max_delay =
          features::kDeferLayerTreeViewDeletionUntilPostFcpMaxDelayParam.Get();
      if (has_sufficient_ram && max_delay > task_delay) {
        const base::TimeTicks now = base::TimeTicks::Now();
        DelayedLayerTreeViewReleaser::Start(
            std::move(cleanup_runner), std::move(scheduler), std::move(manager),
            std::move(view), now + task_delay, now + max_delay, task_delay);
        return;
      }
    }
  }
  cleanup_runner->PostNonNestableDelayedTask(
      FROM_HERE,
      base::BindOnce(&ReleaseLayerTreeViewAndShutdown, std::move(scheduler),
                     std::move(manager), std::move(view)),
      task_delay);
}

void NotifyPendingDelayedLayerTreeViewReleaser() {
  DelayedLayerTreeViewReleaser::NotifyPending();
}

}  // namespace blink
