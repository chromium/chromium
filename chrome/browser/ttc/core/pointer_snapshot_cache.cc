// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/pointer_snapshot_cache.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/time/time.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/ttc/core/page_context_util.h"
#include "chrome/browser/ttc/core/pointer_tracker.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content_metadata.mojom.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect_f.h"
#include "url/gurl.h"

namespace ttc {

namespace {

void RecordSnapshotDisposition(
    PointerSnapshotCache::SnapshotDisposition disposition) {
  base::UmaHistogramEnumeration("Ttc.GetPointer.Speech.SnapshotDisposition",
                                disposition);
}

// Ignore tiny word-timing refinements below 50 ms so sub-frame SODA rounding
// cannot cause churn.
constexpr base::TimeDelta kMinWordTimeUpdateDelta = base::Milliseconds(50);

bool IsWithinThreshold(const gfx::PointF& a,
                       const gfx::PointF& b,
                       float threshold_dip) {
  const float effective_threshold =
      std::isfinite(threshold_dip) ? std::max(0.0f, threshold_dip) : 0.0f;
  return (a - b).LengthSquared() <= effective_threshold * effective_threshold;
}

bool IsSameTarget(const gfx::PointF& old_point,
                  std::optional<gfx::RectF> old_area,
                  const PointerTracker::ResolvedTarget& next,
                  float threshold_dip) {
  if (old_area.has_value() != next.is_area ||
      !IsWithinThreshold(old_point, next.point, threshold_dip)) {
    return false;
  }
  if (!old_area.has_value()) {
    return true;
  }
  const float effective_threshold =
      std::isfinite(threshold_dip) ? std::max(0.0f, threshold_dip) : 0.0f;
  return std::abs(old_area->x() - next.area_bounds.x()) <=
             effective_threshold &&
         std::abs(old_area->y() - next.area_bounds.y()) <=
             effective_threshold &&
         std::abs(old_area->right() - next.area_bounds.right()) <=
             effective_threshold &&
         std::abs(old_area->bottom() - next.area_bounds.bottom()) <=
             effective_threshold;
}

}  // namespace

PointerSnapshotCache::Entry::Entry(uint64_t slot_id, base::TimeTicks word_time)
    : slot_id(slot_id), word_time(word_time) {}
PointerSnapshotCache::Entry::Entry(Entry&&) = default;
PointerSnapshotCache::Entry& PointerSnapshotCache::Entry::operator=(Entry&&) =
    default;
PointerSnapshotCache::Entry::~Entry() = default;

PointerSnapshotCache::PointerSnapshotCache(
    const PointerTracker& pointer_tracker,
    const actor::EnterprisePolicyChecker* enterprise_policy_checker,
    const Config& config)
    : pointer_tracker_(pointer_tracker),
      config_(config),
      capturer_(std::make_unique<actor::PointerSnapshotCapturer>(
          config_.capture_timeout)),
      page_check_callback_(base::BindRepeating(
          [](const actor::EnterprisePolicyChecker* checker,
             const GURL& url,
             base::OnceCallback<void(std::optional<PageRestrictionReason>)>
                 callback) {
            GetPageRestrictionForUrl(url, checker, /*page_metadata=*/nullptr,
                                     std::move(callback));
          },
          base::Unretained(enterprise_policy_checker))),
      capture_callback_(
          base::BindRepeating(&actor::PointerSnapshotCapturer::Capture,
                              base::Unretained(capturer_.get()))),
      cancel_captures_callback_(
          base::BindRepeating(&actor::PointerSnapshotCapturer::Cancel,
                              base::Unretained(capturer_.get()))) {}

// static
std::unique_ptr<PointerSnapshotCache> PointerSnapshotCache::CreateForTesting(
    const PointerTracker& pointer_tracker,
    const Config& config,
    PageCheckCallback page_check_callback,
    CaptureCallback capture_callback,
    base::RepeatingClosure cancel_captures_callback) {
  return base::WrapUnique(new PointerSnapshotCache(
      pointer_tracker, config, std::move(page_check_callback),
      std::move(capture_callback), std::move(cancel_captures_callback)));
}

PointerSnapshotCache::PointerSnapshotCache(
    const PointerTracker& pointer_tracker,
    const Config& config,
    PageCheckCallback page_check_callback,
    CaptureCallback capture_callback,
    base::RepeatingClosure cancel_captures_callback)
    : pointer_tracker_(pointer_tracker),
      config_(config),
      page_check_callback_(std::move(page_check_callback)),
      capture_callback_(std::move(capture_callback)),
      cancel_captures_callback_(std::move(cancel_captures_callback)) {}

PointerSnapshotCache::~PointerSnapshotCache() {
  pending_take_callbacks_.clear();
  Clear();
}

void PointerSnapshotCache::SetWebContents(content::WebContents* web_contents) {
  if (web_contents == this->web_contents()) {
    return;
  }
  // ClearWithReason() runs the callbacks of waiting TakeSnapshots() callers.
  // Observe the new tab first, so that they find the cache attached to it and
  // nothing here runs after them.
  Observe(web_contents);
  ClearWithReason(SnapshotDisposition::kPageOrTabChanged);
}

void PointerSnapshotCache::SetCaptureStartedCallback(
    CaptureStartedCallback callback) {
  capture_started_callback_ = std::move(callback);
}

void PointerSnapshotCache::OnWordDetected(uint64_t slot_id,
                                          std::string_view word,
                                          base::TimeTicks word_time) {
  if (!web_contents() || web_contents()->IsCrashed() ||
      web_contents()->GetPrimaryMainFrame()->IsErrorDocument() ||
      config_.max_snapshots == 0 || !pending_take_callbacks_.empty()) {
    return;
  }
  const base::TimeTicks now = base::TimeTicks::Now();
  PruneExpired(now);

  const std::optional<PointerTracker::ResolvedTarget> resolved =
      pointer_tracker_->ResolveAt(word_time, now);
  if (!resolved) {
    return;
  }

  // Ignore duplicate slot ids defensively.
  if (std::ranges::any_of(entries_, [slot_id](const Entry& entry) {
        return entry.slot_id == slot_id;
      })) {
    return;
  }

  Entry& entry = entries_.emplace_back(slot_id, word_time);
  entry.resolved_point = resolved->point;
  if (resolved->is_area) {
    entry.resolved_area_bounds = resolved->area_bounds;
  }
  StartCaptureForSlot(slot_id, word);
}

void PointerSnapshotCache::OnWordTimeUpdated(
    uint64_t slot_id,
    std::string_view word,
    base::TimeTicks refined_word_time) {
  if (!web_contents() || web_contents()->IsCrashed() ||
      web_contents()->GetPrimaryMainFrame()->IsErrorDocument() ||
      !pending_take_callbacks_.empty()) {
    return;
  }
  auto it = std::ranges::find(entries_, slot_id, &Entry::slot_id);
  if (it == entries_.end()) {
    return;
  }
  if ((refined_word_time - it->word_time).magnitude() <
      kMinWordTimeUpdateDelta) {
    return;
  }
  const base::TimeTicks now = base::TimeTicks::Now();
  if (now - refined_word_time >= config_.max_age) {
    if (it->capture_started) {
      RecordSnapshotDisposition(SnapshotDisposition::kExpired);
    }
    entries_.erase(it);
    ScheduleExpiryTimer();
    return;
  }
  const std::optional<PointerTracker::ResolvedTarget> resolved =
      pointer_tracker_->ResolveAt(refined_word_time, now);
  if (!resolved) {
    return;
  }
  if (IsSameTarget(it->resolved_point, it->resolved_area_bounds, *resolved,
                   config_.target_update_threshold_dip)) {
    it->word_time = refined_word_time;
    ScheduleExpiryTimer();
    return;
  }

  it->word_time = refined_word_time;
  it->resolved_point = resolved->point;
  it->resolved_area_bounds = resolved->is_area
                                 ? std::make_optional(resolved->area_bounds)
                                 : std::nullopt;
  StartCaptureForSlot(slot_id, word);
}

void PointerSnapshotCache::StartCaptureForSlot(uint64_t slot_id,
                                               std::string_view word) {
  // Bound concurrent in-flight work to `max_snapshots` while still allowing
  // later words in a turn (e.g. self-corrections) to capture and replace older
  // entries. Re-capturing an entry leaves any completed `snapshot` intact until
  // the replacement capture lands, so bound concurrent pending captures to
  // `max_snapshots` (excluding `slot_id` itself) before flagging it pending.
  const size_t max_other_pending =
      config_.max_snapshots > 0 ? config_.max_snapshots - 1 : 0;
  auto other_pending_count = [this, slot_id]() {
    return static_cast<size_t>(
        std::ranges::count_if(entries_, [slot_id](const Entry& e) {
          return e.slot_id != slot_id && e.capture_pending;
        }));
  };
  while (other_pending_count() > max_other_pending) {
    auto oldest_pending =
        std::ranges::find_if(entries_, [slot_id](const Entry& e) {
          return e.slot_id != slot_id && e.capture_pending;
        });
    if (oldest_pending == entries_.end()) {
      break;
    }
    if (oldest_pending->snapshot.has_value()) {
      // Cancel only the in-flight re-capture and keep its completed snapshot.
      oldest_pending->capture_pending = false;
      ++oldest_pending->capture_generation;
      oldest_pending->resolved_point = oldest_pending->snapshot->point;
      oldest_pending->resolved_area_bounds =
          oldest_pending->snapshot->area_bounds;
    } else {
      if (oldest_pending->capture_started) {
        RecordSnapshotDisposition(SnapshotDisposition::kEvicted);
      }
      entries_.erase(oldest_pending);
    }
  }

  auto entry_it = std::ranges::find(entries_, slot_id, &Entry::slot_id);
  CHECK(entry_it != entries_.end());
  ++entry_it->capture_generation;
  entry_it->capture_pending = true;
  const uint64_t generation = entry_it->capture_generation;
  ScheduleExpiryTimer();

  actor::PointerSnapshotTarget target{
      .word = std::string(word),
      .point = entry_it->resolved_point,
      .area_bounds = entry_it->resolved_area_bounds};
  content::Page& page = web_contents()->GetPrimaryPage();
  page_check_callback_.Run(
      page.GetMainDocument().GetLastCommittedURL(),
      base::BindOnce(&PointerSnapshotCache::OnPageChecked,
                     capture_weak_factory_.GetWeakPtr(), slot_id, generation,
                     page.GetWeakPtr(), std::move(target)));
}

void PointerSnapshotCache::OnWordRetracted(uint64_t slot_id) {
  EraseSlot(slot_id);
  ScheduleExpiryTimer();
  if (!HasPendingEntries()) {
    capture_weak_factory_.InvalidateWeakPtrs();
    cancel_captures_callback_.Run();
    MaybeFlushPendingTakes();
  }
}

void PointerSnapshotCache::OnTurnEnded() {
  ClearWithReason(SnapshotDisposition::kTurnEnded);
}

void PointerSnapshotCache::Clear() {
  ClearWithReason(SnapshotDisposition::kSessionEnded);
}

void PointerSnapshotCache::ClearWithReason(SnapshotDisposition reason) {
  for (const Entry& entry : entries_) {
    if (entry.capture_started) {
      RecordSnapshotDisposition(reason);
    }
  }
  entries_.clear();
  expiry_timer_.Stop();
  take_timeout_timer_.Stop();
  capture_weak_factory_.InvalidateWeakPtrs();
  cancel_captures_callback_.Run();
  if (!pending_take_callbacks_.empty()) {
    std::vector<TakeSnapshotsCallback> callbacks =
        std::move(pending_take_callbacks_);
    pending_take_callbacks_.clear();
    for (TakeSnapshotsCallback& callback : callbacks) {
      std::move(callback).Run({});
    }
  }
}

void PointerSnapshotCache::TakeSnapshots(TakeSnapshotsCallback callback) {
  PruneExpired(base::TimeTicks::Now());
  if (pending_take_callbacks_.empty() && !entries_.empty()) {
    base::UmaHistogramBoolean("Ttc.GetPointer.Speech.TakeWaitedForCapture",
                              HasPendingEntries());
  }
  pending_take_callbacks_.push_back(std::move(callback));
  if (!HasPendingEntries()) {
    FlushPendingTakes();
    return;
  }
  if (!take_timeout_timer_.IsRunning()) {
    take_timeout_timer_.Start(
        FROM_HERE, config_.capture_timeout,
        base::BindOnce(&PointerSnapshotCache::FlushPendingTakes,
                       base::Unretained(this)));
  }
}

void PointerSnapshotCache::PrimaryPageChanged(content::Page& page) {
  ClearWithReason(SnapshotDisposition::kPageOrTabChanged);
}

void PointerSnapshotCache::WebContentsDestroyed() {
  ClearWithReason(SnapshotDisposition::kPageOrTabChanged);
}

void PointerSnapshotCache::SetMaxAgeForTesting(base::TimeDelta max_age) {
  config_.max_age = max_age;
  // Drops what is past the new age, and sets the timer for the rest.
  OnExpiryTimerFired();
}

size_t PointerSnapshotCache::CompletedSnapshotCount() const {
  return static_cast<size_t>(std::ranges::count_if(
      entries_, [](const Entry& entry) { return entry.snapshot.has_value(); }));
}

size_t PointerSnapshotCache::PendingEntryCount() const {
  return static_cast<size_t>(std::ranges::count_if(
      entries_, [](const Entry& entry) { return entry.capture_pending; }));
}

bool PointerSnapshotCache::HasPendingEntries() const {
  return std::ranges::any_of(
      entries_, [](const Entry& entry) { return entry.capture_pending; });
}

void PointerSnapshotCache::PruneExpired(base::TimeTicks now) {
  std::erase_if(entries_, [this, now](const Entry& entry) {
    if (now - entry.word_time < config_.max_age) {
      return false;
    }
    if (entry.capture_started) {
      RecordSnapshotDisposition(SnapshotDisposition::kExpired);
    }
    return true;
  });
  ScheduleExpiryTimer();
}

void PointerSnapshotCache::ScheduleExpiryTimer() {
  if (entries_.empty()) {
    expiry_timer_.Stop();
    return;
  }
  base::TimeTicks earliest = entries_.front().word_time;
  for (const Entry& entry : entries_) {
    earliest = std::min(earliest, entry.word_time);
  }
  const base::TimeDelta delay = std::max(
      base::TimeDelta(), (earliest + config_.max_age) - base::TimeTicks::Now());
  expiry_timer_.Start(FROM_HERE, delay,
                      base::BindOnce(&PointerSnapshotCache::OnExpiryTimerFired,
                                     base::Unretained(this)));
}

void PointerSnapshotCache::OnExpiryTimerFired() {
  PruneExpired(base::TimeTicks::Now());
  if (!HasPendingEntries()) {
    MaybeFlushPendingTakes();
  }
}

void PointerSnapshotCache::FlushPendingTakes() {
  take_timeout_timer_.Stop();
  PruneExpired(base::TimeTicks::Now());
  std::vector<actor::PointerSnapshot> result;
  for (Entry& entry : entries_) {
    if (entry.snapshot.has_value()) {
      result.push_back(std::move(*entry.snapshot));
      RecordSnapshotDisposition(SnapshotDisposition::kSent);
    } else if (entry.capture_started) {
      RecordSnapshotDisposition(SnapshotDisposition::kTakeTimedOut);
    }
  }
  // `entries_` is cleared before Clear() so Clear() records no extra
  // dispositions; `pending_take_callbacks_` is moved out so Clear() does not
  // answer them with empty vectors before we deliver `result`.
  entries_.clear();
  std::vector<TakeSnapshotsCallback> callbacks =
      std::move(pending_take_callbacks_);
  pending_take_callbacks_.clear();
  Clear();
  if (!callbacks.empty()) {
    std::move(callbacks[0]).Run(std::move(result));
    for (size_t i = 1; i < callbacks.size(); ++i) {
      std::move(callbacks[i]).Run({});
    }
  }
}

void PointerSnapshotCache::MaybeFlushPendingTakes() {
  if (!pending_take_callbacks_.empty() && !HasPendingEntries()) {
    FlushPendingTakes();
  }
}

void PointerSnapshotCache::EraseSlot(uint64_t slot_id) {
  std::erase_if(entries_, [slot_id](const Entry& entry) {
    if (entry.slot_id != slot_id) {
      return false;
    }
    if (entry.capture_started) {
      RecordSnapshotDisposition(SnapshotDisposition::kRetracted);
    }
    return true;
  });
}

void PointerSnapshotCache::OnPageChecked(
    uint64_t slot_id,
    uint64_t capture_generation,
    base::WeakPtr<content::Page> target_page,
    actor::PointerSnapshotTarget target,
    std::optional<PageRestrictionReason> restriction) {
  auto it = std::ranges::find(entries_, slot_id, &Entry::slot_id);
  if (it == entries_.end() || it->capture_generation != capture_generation) {
    return;
  }
  // Every way the page or tab changes goes through ClearWithReason(), which
  // drops this callback, so the checks on the page below are not expected to
  // fail. They stay as a second line of defence: a page other than the one
  // that was checked must never be captured, whatever order the notifications
  // come in.
  if (restriction.has_value() || !web_contents() || !target_page ||
      &*target_page != &web_contents()->GetPrimaryPage()) {
    if (it->capture_started) {
      RecordSnapshotDisposition(restriction.has_value()
                                    ? SnapshotDisposition::kCaptureFailed
                                    : SnapshotDisposition::kPageOrTabChanged);
    }
    entries_.erase(it);
    ScheduleExpiryTimer();
    MaybeFlushPendingTakes();
    return;
  }
  it->capture_started = true;
  const gfx::PointF point = target.point;
  const base::WeakPtr<PointerSnapshotCache> weak_this =
      capture_weak_factory_.GetWeakPtr();
  capture_callback_.Run(
      web_contents(), std::move(target),
      base::BindOnce(&PointerSnapshotCache::OnSnapshotCaptured, weak_this,
                     slot_id, capture_generation));
  // The capture can fail before Run() returns, e.g. for a tab that has
  // crashed. That drops the entry, and can answer a waiting TakeSnapshots()
  // caller, whose callback may destroy the cache.
  if (!weak_this) {
    return;
  }
  auto post_run_it = std::ranges::find(entries_, slot_id, &Entry::slot_id);
  if (post_run_it == entries_.end() ||
      post_run_it->capture_generation != capture_generation) {
    return;
  }
  // Run last: the callback is the owner's code.
  if (capture_started_callback_) {
    capture_started_callback_.Run(point);
  }
}

void PointerSnapshotCache::OnSnapshotCaptured(
    uint64_t slot_id,
    uint64_t capture_generation,
    std::optional<actor::PointerSnapshot> snapshot) {
  auto it = std::ranges::find(entries_, slot_id, &Entry::slot_id);
  if (it == entries_.end() || it->capture_generation != capture_generation) {
    return;
  }
  it->capture_pending = false;
  if (!snapshot.has_value()) {
    // If this was a re-capture of an already-completed slot, keep the prior
    // snapshot rather than dropping it.
    if (!it->snapshot.has_value()) {
      RecordSnapshotDisposition(SnapshotDisposition::kCaptureFailed);
      entries_.erase(it);
    } else {
      it->resolved_point = it->snapshot->point;
      it->resolved_area_bounds = it->snapshot->area_bounds;
    }
    ScheduleExpiryTimer();
    MaybeFlushPendingTakes();
    return;
  }
  // Measure speech-to-capture latency only for initial captures so re-captures
  // triggered later by final hypotheses do not skew the distribution.
  if (capture_generation == 1u) {
    base::UmaHistogramTimes(
        "Ttc.GetPointer.Speech.WordToCaptureLatency",
        std::max(base::TimeDelta(), base::TimeTicks::Now() - it->word_time));
  }
  it->snapshot = std::move(*snapshot);

  // Enforce the snapshot cap on completed snapshots so a failed check or
  // capture never evicts an already-captured snapshot.
  size_t completed = CompletedSnapshotCount();
  while (completed > config_.max_snapshots) {
    auto oldest = std::ranges::find_if(entries_, [](const Entry& entry) {
      return entry.snapshot.has_value();
    });
    if (oldest == entries_.end()) {
      break;
    }
    if (oldest->capture_started) {
      RecordSnapshotDisposition(SnapshotDisposition::kEvicted);
    }
    entries_.erase(oldest);
    --completed;
  }
  ScheduleExpiryTimer();
  MaybeFlushPendingTakes();
}

}  // namespace ttc
