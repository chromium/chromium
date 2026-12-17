// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_POINTER_SNAPSHOT_CACHE_H_
#define CHROME_BROWSER_TTC_CORE_POINTER_SNAPSHOT_CACHE_H_

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/actor/tools/get_pointer/pointer_snapshot.h"
#include "components/ttc/app/public/page_context_types.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect_f.h"

class GURL;

namespace actor {
class EnterprisePolicyChecker;
}  // namespace actor

namespace content {
class Page;
class WebContents;
}  // namespace content

namespace ttc {

class PointerTracker;

// Captures and caches per-word PointerSnapshots for the current user turn.
//
// When a deictic word ("this", "that", etc.) is detected, looks up the pointer
// position at the word's spoken time, checks that the current page is allowed,
// and captures a cropped, redacted PointerSnapshot via actor. Snapshots are
// bounded in count and age, and are dropped on word retraction, turn end,
// navigation, tab change, WebContents destruction, or when taken for a
// get_pointer call.
class PointerSnapshotCache : public content::WebContentsObserver {
 public:
  // What happened to a snapshot once its capture started, for the
  // Ttc.GetPointer.Speech.SnapshotDisposition histogram.
  //
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  //
  // LINT.IfChange(TtcGetPointerSnapshotDisposition)
  enum class SnapshotDisposition {
    // Returned to a get_pointer call.
    kSent = 0,
    // Dropped because the spoken word was retracted.
    kRetracted = 1,
    // Dropped because it aged past `Config::max_age`.
    kExpired = 2,
    // Dropped to stay within `Config::max_snapshots`.
    kEvicted = 3,
    // The capture failed and returned no snapshot.
    kCaptureFailed = 4,
    // Dropped at the end of the turn without being sent.
    kTurnEnded = 5,
    // Dropped because the page navigated, the tab changed, or the tab closed.
    kPageOrTabChanged = 6,
    // Dropped because the session ended or the cache was cleared or destroyed.
    kSessionEnded = 7,
    // Still in flight when a waiting TakeSnapshots() call timed out.
    kTakeTimedOut = 8,
    kMaxValue = kTakeTimedOut,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/ttc/enums.xml:TtcGetPointerSnapshotDisposition)

  struct Config {
    size_t max_snapshots = 3;
    base::TimeDelta max_age = base::Seconds(20);
    base::TimeDelta capture_timeout = base::Seconds(3);
    // Minimum pointer displacement (in DIPs) required for OnWordTimeUpdated()
    // to re-capture a slot's snapshot when per-word SODA timing refines
    // `word_time`. Keeps existing captures when refined timing still points at
    // the same target (preserving pre-scroll snapshots).
    float target_update_threshold_dip = 12.0f;
  };

  using TakeSnapshotsCallback =
      base::OnceCallback<void(std::vector<actor::PointerSnapshot>)>;

  using PageCheckCallback = base::RepeatingCallback<void(
      const GURL&,
      base::OnceCallback<void(std::optional<PageRestrictionReason>)>)>;
  using CaptureCallback = base::RepeatingCallback<void(
      content::WebContents*,
      actor::PointerSnapshotTarget,
      actor::PointerSnapshotCapturer::SnapshotCallback)>;
  // Takes where the pointer was when a word was spoken, in root-widget DIPs.
  using CaptureStartedCallback =
      base::RepeatingCallback<void(const gfx::PointF&)>;

  // Production constructor. `pointer_tracker` must outlive this cache.
  // `enterprise_policy_checker` may be null and must outlive this cache if
  // non-null.
  PointerSnapshotCache(
      const PointerTracker& pointer_tracker,
      const actor::EnterprisePolicyChecker* enterprise_policy_checker,
      const Config& config);

  // Makes a cache for a test. `page_check_callback` stands in for the page
  // eligibility check, and `capture_callback` and `cancel_captures_callback`
  // for the capturer's Capture() and Cancel().
  static std::unique_ptr<PointerSnapshotCache> CreateForTesting(
      const PointerTracker& pointer_tracker,
      const Config& config,
      PageCheckCallback page_check_callback,
      CaptureCallback capture_callback,
      base::RepeatingClosure cancel_captures_callback);

  PointerSnapshotCache(const PointerSnapshotCache&) = delete;
  PointerSnapshotCache& operator=(const PointerSnapshotCache&) = delete;
  ~PointerSnapshotCache() override;

  // Switches the observed tab. Clears any cached or pending snapshots if the
  // WebContents changed.
  void SetWebContents(content::WebContents* web_contents);

  // Has `callback` run each time the capture for a word starts, which is as
  // soon as the page is found to be one that may be captured. It does not run
  // for a word that gets no capture, or whose capture fails at once.
  void SetCaptureStartedCallback(CaptureStartedCallback callback);

  // Called when a deictic word is detected at `word_time`. Starts a capture of
  // where the pointer was then, if it was over the page. Ignored while a
  // TakeSnapshots() call is waiting, since accepting the word would extend that
  // wait: the word is then never captured, not even for a later call in the
  // same turn.
  void OnWordDetected(uint64_t slot_id,
                      std::string_view word,
                      base::TimeTicks word_time);

  // Refines an existing `slot_id`'s spoken time when a revised or final
  // hypothesis supplies more accurate per-word timing. Re-captures the
  // snapshot only if the resolved pointer target moved beyond
  // `config_.target_update_threshold_dip`.
  void OnWordTimeUpdated(uint64_t slot_id,
                         std::string_view word,
                         base::TimeTicks refined_word_time);

  // Drops any pending or completed snapshot for `slot_id`.
  void OnWordRetracted(uint64_t slot_id);

  // Clears snapshots when the turn finishes.
  void OnTurnEnded();

  // Drops all cached snapshots and cancels any in-flight checks or captures.
  // Answers every waiting TakeSnapshots() caller with an empty vector,
  // synchronously, before returning. This is also what happens to a waiting
  // caller when the turn ends, the page or tab changes, or the WebContents is
  // destroyed, so its callback can run from inside a WebContentsObserver
  // notification.
  void Clear();

  // Prunes expired snapshots and invokes `callback` with completed snapshots in
  // detection order, then clears the cache. If captures or page checks are in
  // flight, waits for them to finish (bounded by `config_.capture_timeout`)
  // before invoking `callback`; otherwise invokes `callback` synchronously.
  // A caller that arrives while another is waiting gets an empty vector when
  // the wait ends. Destroying the cache drops a waiting `callback` without
  // running it.
  void TakeSnapshots(TakeSnapshotsCallback callback);

  // content::WebContentsObserver:
  void PrimaryPageChanged(content::Page& page) override;
  void WebContentsDestroyed() override;

  // Whether no word has a snapshot, made or under way.
  bool empty() const { return entries_.empty(); }

  size_t snapshot_count_for_testing() const { return CompletedSnapshotCount(); }
  size_t pending_count_for_testing() const { return PendingEntryCount(); }
  // How many TakeSnapshots() callers are waiting.
  size_t waiting_take_count_for_testing() const {
    return pending_take_callbacks_.size();
  }
  // Makes entries expire `max_age` after their word instead of
  // `Config::max_age`, from now on and for those already here. For tests that
  // capture a real page and give the capture longer than `Config::max_age`. A
  // shorter age can drop the last entry whose capture is under way, which
  // answers waiting `TakeSnapshots()` callers before this returns.
  void SetMaxAgeForTesting(base::TimeDelta max_age);

 private:
  // For CreateForTesting(). Leaves `capturer_` null.
  PointerSnapshotCache(const PointerTracker& pointer_tracker,
                       const Config& config,
                       PageCheckCallback page_check_callback,
                       CaptureCallback capture_callback,
                       base::RepeatingClosure cancel_captures_callback);

  struct Entry {
    Entry(uint64_t slot_id, base::TimeTicks word_time);
    Entry(Entry&&);
    Entry& operator=(Entry&&);
    ~Entry();

    uint64_t slot_id = 0;
    base::TimeTicks word_time;
    // Whether `capture_callback_` has been invoked for this entry.
    bool capture_started = false;
    // Whether an initial capture or re-capture is currently in flight for this
    // entry. Kept separate from `snapshot` so an already-completed snapshot
    // stays available if a re-capture fails or TakeSnapshots() times out.
    bool capture_pending = false;
    // DIP pointer position and optional area bounds resolved at `word_time`,
    // compared against `config_.target_update_threshold_dip` when refined
    // timings arrive.
    gfx::PointF resolved_point;
    std::optional<gfx::RectF> resolved_area_bounds;
    // Initialized to 1 on initial capture and incremented on each re-capture
    // to discard stale in-flight OnPageChecked/OnSnapshotCaptured callbacks.
    uint64_t capture_generation = 0;
    std::optional<actor::PointerSnapshot> snapshot;
  };

  size_t CompletedSnapshotCount() const;
  size_t PendingEntryCount() const;
  bool HasPendingEntries() const;
  void PruneExpired(base::TimeTicks now);
  void ScheduleExpiryTimer();
  void OnExpiryTimerFired();
  void ClearWithReason(SnapshotDisposition reason);
  void FlushPendingTakes();
  void MaybeFlushPendingTakes();
  void EraseSlot(uint64_t slot_id);
  void StartCaptureForSlot(uint64_t slot_id, std::string_view word);

  void OnPageChecked(uint64_t slot_id,
                     uint64_t capture_generation,
                     base::WeakPtr<content::Page> target_page,
                     actor::PointerSnapshotTarget target,
                     std::optional<PageRestrictionReason> restriction);
  void OnSnapshotCaptured(uint64_t slot_id,
                          uint64_t capture_generation,
                          std::optional<actor::PointerSnapshot> snapshot);

  const raw_ref<const PointerTracker> pointer_tracker_;
  // Only `max_age` changes after construction, by `SetMaxAgeForTesting()`.
  // `capturer_` has its own copy of `capture_timeout`.
  Config config_;
  // Null in a cache made by CreateForTesting(). Declared before the callbacks
  // that are bound to it.
  std::unique_ptr<actor::PointerSnapshotCapturer> capturer_;
  PageCheckCallback page_check_callback_;
  CaptureCallback capture_callback_;
  base::RepeatingClosure cancel_captures_callback_;
  CaptureStartedCallback capture_started_callback_;

  // In the order the words were detected. That is the order they were spoken
  // in, unless a revised hypothesis adds a word before one already detected.
  std::vector<Entry> entries_;
  base::OneShotTimer expiry_timer_;
  std::vector<TakeSnapshotsCallback> pending_take_callbacks_;
  base::OneShotTimer take_timeout_timer_;

  base::WeakPtrFactory<PointerSnapshotCache> capture_weak_factory_{this};
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_POINTER_SNAPSHOT_CACHE_H_
