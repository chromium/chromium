// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_TOP_CHROME_WEBUI_CONTENTS_PRERENDERER_H_
#define CHROME_BROWSER_UI_WEBUI_TOP_CHROME_WEBUI_CONTENTS_PRERENDERER_H_

#include <memory>
#include <optional>
#include <string_view>

#include "base/memory/raw_ref.h"
#include "base/memory_coordinator/memory_consumer.h"
#include "base/memory_coordinator/memory_limit.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "content/public/browser/web_contents_observer.h"

namespace content {
class WebContents;
}  // namespace content

// Holds one spare WebUI WebContents for the next consumer to take, and builds
// a new one after each take.
//
// After a take, the refill waits for the taken WebContents to complete its
// first visually non-empty paint (or immediately if already painted), or for
// the paint deadline, and then for a delay, so that the build stays off a
// renderer that may be shared with the taken WebContents while it renders.
// Destroying the watched WebContents before it paints does not cancel the
// refill: the prerenderer waits for the rest of the paint deadline, as if no
// WebContents were watched.
//
// The refill runs on the UI thread at best-effort priority, yielding to input
// and startup tasks. If the memory limit is at or below
// `Params::skip_memory_limit` when the delay elapses, the refill is skipped,
// to avoid competing for system resources. With `Params::evict_memory_limit`,
// the prerenderer also drops the spare whenever it is asked to release memory
// at or below that limit, and skips refills there too. The delegate builds
// each spare and decides whether what a spare read when it navigated is still
// current.
class WebUIContentsPrerenderer : public content::WebContentsObserver,
                                 public base::MemoryConsumer {
 public:
  struct Params {
    // Upper bound on how long a refill waits for the watched contents to paint
    // before starting `delay` anyway.
    base::TimeDelta paint_deadline;
    // How long to wait after the paint or the paint deadline.
    base::TimeDelta delay;
    // The memory limit at or below which the refill is skipped.
    base::MemoryLimit skip_memory_limit;
    // The memory limit at or below which the spare is dropped and the refill
    // is skipped, or nullopt to keep the spare under any memory pressure.
    std::optional<base::MemoryLimit> evict_memory_limit;
    // The name under which the prerenderer registers as a memory consumer.
    // Instances that share it in a process must agree on whether
    // `evict_memory_limit` is set: it selects the consumer traits, and the
    // registry CHECKs that consumers of one name have the same traits.
    std::string_view consumer_name;
  };

  // The outcome of `Take()`. These values are persisted to logs. Entries should
  // not be renumbered and numeric values should never be reused.
  //
  // LINT.IfChange(WebUIContentsPrerenderTakeResult2)
  enum class TakeResult {
    // The consumer took the spare.
    kAdopted = 0,
    // The spare was dropped because what it read when it navigated has changed
    // since.
    kDroppedStale = 1,
    // The spare was dropped because its renderer is gone.
    kDroppedCrashed = 2,
    // The spare was dropped because it already completed its first visually
    // non-empty paint. First-paint notifications are one-shot, so adopting it
    // would leave the consumer's surface-sync deadline uncleared.
    kDroppedAlreadyPainted = 3,
    // No spare has been built yet, or the previous spare was taken without
    // scheduling a refill.
    kNoSpareNotScheduled = 4,
    // The spare and any pending refill were cleared by `Reset()`.
    kNoSpareReset = 5,
    // A refill is waiting for the watched WebContents to paint or for the paint
    // deadline.
    kNoSpareRefillWaitingForPaint = 6,
    // A refill is waiting for the post-paint `delay` to elapse.
    kNoSpareRefillWaitingForDelay = 7,
    // The post-paint `delay` has elapsed, but the BEST_EFFORT refill task has
    // not run on the UI thread yet.
    kNoSpareRefillQueued = 8,
    // The last refill was skipped due to memory pressure.
    kNoSpareSkippedMemoryPressure = 9,
    // The existing spare was dropped by `OnReleaseMemory()`.
    kNoSpareEvictedMemoryPressure = 10,
    // The last refill got null from `Delegate::CreateSpare()`.
    kNoSpareCreateReturnedNull = 11,
    kMaxValue = kNoSpareCreateReturnedNull,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/ui/enums.xml:WebUIContentsPrerenderTakeResult2)

  class Delegate {
   public:
    virtual ~Delegate() = default;

    // Builds a new spare. Returns null to skip this refill.
    virtual std::unique_ptr<content::WebContents> CreateSpare() = 0;

    // Returns whether what `spare` read when it navigated is still current.
    // Only called for a spare whose renderer still runs and that has not
    // painted yet.
    virtual bool IsSpareCurrent(content::WebContents& spare) = 0;
  };

  struct TakeOutcome {
    // The spare, or null if there was none or it was dropped.
    std::unique_ptr<content::WebContents> contents;
    TakeResult result;
  };

  // `delegate` must outlive this object.
  WebUIContentsPrerenderer(Delegate& delegate, const Params& params);
  WebUIContentsPrerenderer(const WebUIContentsPrerenderer&) = delete;
  WebUIContentsPrerenderer& operator=(const WebUIContentsPrerenderer&) = delete;
  ~WebUIContentsPrerenderer() override;

  // Takes the spare if it can be adopted. A dropped spare is destroyed
  // synchronously. Does not schedule a refill.
  TakeOutcome Take();

  // Builds the next spare after `taken_contents` paints. A null
  // `taken_contents` (the consumer will build its own WebContents) waits for
  // the paint deadline unless `ObservePendingRefill()` later attaches it.
  // Replaces any refill that is already pending.
  void ScheduleRefill(content::WebContents* taken_contents);

  // Attaches an inline-built `contents` to a pending refill that was scheduled
  // with a null `taken_contents`, so the refill advances on its first paint
  // instead of waiting for the full paint deadline. No-op if `contents` is
  // null or no unwatched refill is awaiting a WebContents.
  void ObservePendingRefill(content::WebContents* contents);

  // Builds a spare now, as a refill would, unless one exists. Cancels any
  // pending refill if a spare exists afterward.
  void BuildSpareNow();

  // Drops the spare and any pending refill.
  void Reset();

  // Returns whether a spare is waiting to be taken. It may still be dropped
  // when taken.
  bool has_spare() const { return spare_ != nullptr; }

  content::WebContents* spare_for_testing() { return spare_.get(); }
  bool is_refill_pending_for_testing() const { return timer_.IsRunning(); }
  // Overrides the paint deadline for later `ScheduleRefill()` calls.
  void set_paint_deadline_for_testing(base::TimeDelta deadline) {
    params_.paint_deadline = deadline;
  }

  // content::WebContentsObserver:
  void DidFirstVisuallyNonEmptyPaint() override;

  // base::MemoryConsumer:
  // Without `Params::evict_memory_limit`, the prerenderer only reads the
  // memory limit before each refill.
  bool IsPassive() const override;

 private:
  // Why `spare_` is null when no refill timer is running. Only read by `Take()`
  // when `!spare_ && !timer_.IsRunning()`.
  enum class IdleReason {
    kNotScheduled,
    kReset,
    kSkippedMemoryPressure,
    kEvictedMemoryPressure,
    kCreateReturnedNull,
  };

  // base::MemoryConsumer:
  void OnReleaseMemory() override;
  void OnUpdateMemoryLimit() override;

  void StartDelay();
  void Refill();
  void CancelRefill();

  const raw_ref<Delegate> delegate_;
  Params params_;
  std::unique_ptr<content::WebContents> spare_;
  IdleReason idle_reason_ = IdleReason::kNotScheduled;
  base::OneShotTimer timer_;
  // True after `ScheduleRefill(nullptr)` until `ObservePendingRefill()`
  // attaches a WebContents, the paint deadline starts the delay, or the refill
  // is cancelled.
  bool awaiting_refill_contents_ = false;
  // True while `timer_` runs the post-paint delay rather than the paint
  // deadline. Only read when `timer_.IsRunning()`.
  bool waiting_for_delay_ = false;
  std::optional<base::MemoryConsumerRegistration> memory_consumer_registration_;
};

#endif  // CHROME_BROWSER_UI_WEBUI_TOP_CHROME_WEBUI_CONTENTS_PRERENDERER_H_
