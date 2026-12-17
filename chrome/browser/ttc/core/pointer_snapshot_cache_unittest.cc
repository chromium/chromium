// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/pointer_snapshot_cache.h"

#include <cmath>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/process/kill.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/actor/tools/get_pointer/pointer_snapshot.h"
#include "chrome/browser/ttc/core/pointer_tracker.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/ttc/app/public/page_context_types.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/web_contents_tester.h"
#include "net/base/net_errors.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect_f.h"
#include "url/gurl.h"

namespace ttc {
namespace {

// Histogram name for the fate of each speech-triggered snapshot capture.
constexpr char kDisposition[] = "Ttc.GetPointer.Speech.SnapshotDisposition";

actor::PointerSnapshot MakeSnapshot(
    std::string word,
    gfx::PointF point,
    std::optional<gfx::RectF> area_bounds = std::nullopt) {
  actor::PointerSnapshot snapshot;
  snapshot.word = std::move(word);
  snapshot.point = point;
  snapshot.area_bounds = area_bounds;
  snapshot.viewport = gfx::Size(1000, 600);
  snapshot.crop_region = gfx::Rect(0, 0, 200, 200);
  snapshot.crop_jpeg = {0xFF, 0xD8, 0xFF, 0xD9};
  return snapshot;
}

class PointerSnapshotCacheTest : public ChromeRenderViewHostTestHarness {
 public:
  PointerSnapshotCacheTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    NavigateAndCommit(GURL("https://example.com/page1"));
    ResetCache(PointerSnapshotCache::Config{});
  }

  void TearDown() override {
    cache_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  void ResetCache(const PointerSnapshotCache::Config& config) {
    page_checks_.clear();
    captures_.clear();
    cache_ = PointerSnapshotCache::CreateForTesting(
        tracker_, config,
        base::BindRepeating(&PointerSnapshotCacheTest::OnPageCheck,
                            base::Unretained(this)),
        base::BindRepeating(&PointerSnapshotCacheTest::OnCapture,
                            base::Unretained(this)),
        base::BindRepeating(&PointerSnapshotCacheTest::OnCancelCaptures,
                            base::Unretained(this)));
    cache_->SetWebContents(web_contents());
    cancel_count_ = 0;
  }

  struct PendingCapture {
    std::string word;
    gfx::PointF point;
    std::optional<gfx::RectF> area_bounds;
    actor::PointerSnapshotCapturer::SnapshotCallback callback;
  };

  void OnPageCheck(
      const GURL& url,
      base::OnceCallback<void(std::optional<PageRestrictionReason>)> callback) {
    if (auto_allow_page_checks_) {
      std::move(callback).Run(std::nullopt);
      return;
    }
    page_checks_.push_back(std::move(callback));
  }

  void OnCapture(content::WebContents* contents,
                 actor::PointerSnapshotTarget target,
                 actor::PointerSnapshotCapturer::SnapshotCallback callback) {
    if (fail_captures_at_once_) {
      std::move(callback).Run(std::nullopt);
      return;
    }
    captures_.push_back({.word = std::move(target.word),
                         .point = target.point,
                         .area_bounds = target.area_bounds,
                         .callback = std::move(callback)});
  }

  void OnCancelCaptures() { ++cancel_count_; }

  void CompleteCapture(size_t index) {
    ASSERT_LT(index, captures_.size());
    PendingCapture& cap = captures_[index];
    std::move(cap.callback)
        .Run(MakeSnapshot(cap.word, cap.point, cap.area_bounds));
  }

  std::vector<actor::PointerSnapshot> TakeSnapshotsSync() {
    base::test::TestFuture<std::vector<actor::PointerSnapshot>> future;
    cache_->TakeSnapshots(future.GetCallback());
    EXPECT_TRUE(future.IsReady());
    return future.Take();
  }

  PointerTracker tracker_;
  std::unique_ptr<PointerSnapshotCache> cache_;
  bool auto_allow_page_checks_ = true;
  // Whether a capture fails before OnCapture() returns, as the capturer's does
  // for a tab that has crashed.
  bool fail_captures_at_once_ = false;
  std::vector<base::OnceCallback<void(std::optional<PageRestrictionReason>)>>
      page_checks_;
  std::vector<PendingCapture> captures_;
  // How many times the cache cancelled the capturer's captures.
  int cancel_count_ = 0;
};

TEST_F(PointerSnapshotCacheTest, CapturesAtWordTimeAndReturnsInDetectionOrder) {
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(100, 120));
  task_environment()->FastForwardBy(base::Seconds(1));
  const base::TimeTicks t1 = base::TimeTicks::Now();
  tracker_.RecordSample(t1, gfx::PointF(400, 320));

  cache_->OnWordDetected(/*slot_id=*/1, "this", t0);
  cache_->OnWordDetected(/*slot_id=*/2, "that", t1);
  ASSERT_EQ(captures_.size(), 2u);
  EXPECT_EQ(captures_[0].point, gfx::PointF(100, 120));
  EXPECT_EQ(captures_[1].point, gfx::PointF(400, 320));

  // Complete out of order: slot 2 finishes before slot 1.
  CompleteCapture(1);
  CompleteCapture(0);
  EXPECT_EQ(cache_->snapshot_count_for_testing(), 2u);

  std::vector<actor::PointerSnapshot> snapshots = TakeSnapshotsSync();
  ASSERT_EQ(snapshots.size(), 2u);
  EXPECT_EQ(snapshots[0].word, "this");
  EXPECT_EQ(snapshots[0].point, gfx::PointF(100, 120));
  EXPECT_EQ(snapshots[1].word, "that");
  EXPECT_EQ(snapshots[1].point, gfx::PointF(400, 320));

  // TakeSnapshots clears the cache.
  EXPECT_TRUE(TakeSnapshotsSync().empty());
}

TEST_F(PointerSnapshotCacheTest, SkipsWhenPointerUnavailableOrPageRestricted) {
  const base::TimeTicks t0 = base::TimeTicks::Now();
  // No pointer samples recorded.
  cache_->OnWordDetected(/*slot_id=*/1, "this", t0);
  EXPECT_TRUE(captures_.empty());

  tracker_.RecordSample(t0, gfx::PointF(50, 60));
  auto_allow_page_checks_ = false;
  cache_->OnWordDetected(/*slot_id=*/2, "this", t0);
  ASSERT_EQ(page_checks_.size(), 1u);
  std::move(page_checks_[0]).Run(PageRestrictionReason::kSafetyPolicy);
  EXPECT_TRUE(captures_.empty());
  EXPECT_EQ(cache_->pending_count_for_testing(), 0u);
}

TEST_F(PointerSnapshotCacheTest, ReportsWhereEachCaptureStarts) {
  std::vector<gfx::PointF> started;
  cache_->SetCaptureStartedCallback(base::BindLambdaForTesting(
      [&started](const gfx::PointF& point) { started.push_back(point); }));
  const base::TimeTicks t0 = base::TimeTicks::Now();

  // A word without a pointer position gets no capture.
  cache_->OnWordDetected(/*slot_id=*/1, "this", t0);
  EXPECT_TRUE(started.empty());

  // A capture starts when the page is found to be allowed, not before.
  tracker_.RecordSample(t0, gfx::PointF(50, 60));
  auto_allow_page_checks_ = false;
  cache_->OnWordDetected(/*slot_id=*/2, "this", t0);
  ASSERT_EQ(page_checks_.size(), 1u);
  EXPECT_TRUE(started.empty());
  std::move(page_checks_[0]).Run(std::nullopt);
  EXPECT_EQ(captures_.size(), 1u);
  EXPECT_EQ(started, std::vector<gfx::PointF>{gfx::PointF(50, 60)});

  // So does the capture for the next word, where the pointer was then.
  task_environment()->FastForwardBy(base::Seconds(1));
  const base::TimeTicks t1 = base::TimeTicks::Now();
  tracker_.RecordSample(t1, gfx::PointF(400, 320));
  cache_->OnWordDetected(/*slot_id=*/3, "that", t1);
  ASSERT_EQ(page_checks_.size(), 2u);
  std::move(page_checks_[1]).Run(std::nullopt);
  EXPECT_EQ(captures_.size(), 2u);
  EXPECT_EQ(started, (std::vector<gfx::PointF>{gfx::PointF(50, 60),
                                               gfx::PointF(400, 320)}));
}

TEST_F(PointerSnapshotCacheTest, DoesNotReportAWordThatGetsNoCapture) {
  std::vector<gfx::PointF> started;
  cache_->SetCaptureStartedCallback(base::BindLambdaForTesting(
      [&started](const gfx::PointF& point) { started.push_back(point); }));
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(50, 60));
  auto_allow_page_checks_ = false;

  // A page that may not be captured.
  cache_->OnWordDetected(/*slot_id=*/1, "this", t0);
  ASSERT_EQ(page_checks_.size(), 1u);
  std::move(page_checks_[0]).Run(PageRestrictionReason::kSafetyPolicy);

  // A word that is retracted before the page is checked.
  cache_->OnWordDetected(/*slot_id=*/2, "that", t0);
  ASSERT_EQ(page_checks_.size(), 2u);
  cache_->OnWordRetracted(/*slot_id=*/2);
  std::move(page_checks_[1]).Run(std::nullopt);
  EXPECT_TRUE(captures_.empty());

  // A capture that fails at once.
  fail_captures_at_once_ = true;
  cache_->OnWordDetected(/*slot_id=*/3, "here", t0);
  ASSERT_EQ(page_checks_.size(), 3u);
  std::move(page_checks_[2]).Run(std::nullopt);

  EXPECT_TRUE(started.empty());
  EXPECT_EQ(cache_->pending_count_for_testing(), 0u);
}

TEST_F(PointerSnapshotCacheTest, CanBeDestroyedWhenACaptureFailsAtOnce) {
  bool started = false;
  cache_->SetCaptureStartedCallback(base::BindLambdaForTesting(
      [&started](const gfx::PointF& point) { started = true; }));
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(50, 60));
  auto_allow_page_checks_ = false;
  cache_->OnWordDetected(/*slot_id=*/1, "this", t0);
  ASSERT_EQ(page_checks_.size(), 1u);

  // A caller waits for the word's capture, and destroys the cache when it is
  // answered.
  bool answered = false;
  cache_->TakeSnapshots(base::BindLambdaForTesting(
      [this, &answered](std::vector<actor::PointerSnapshot> snapshots) {
        EXPECT_TRUE(snapshots.empty());
        answered = true;
        cache_.reset();
      }));
  EXPECT_FALSE(answered);

  // The capture fails inside the call that starts it, which answers the
  // caller.
  fail_captures_at_once_ = true;
  std::move(page_checks_[0]).Run(std::nullopt);
  EXPECT_TRUE(answered);
  EXPECT_FALSE(cache_);
  EXPECT_FALSE(started);
}

TEST_F(PointerSnapshotCacheTest, RetractionDropsPendingAndCompleted) {
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(100, 100));

  cache_->OnWordDetected(/*slot_id=*/1, "this", t0);
  cache_->OnWordDetected(/*slot_id=*/2, "that", t0);
  cache_->OnWordDetected(/*slot_id=*/3, "here", t0);
  ASSERT_EQ(captures_.size(), 3u);

  // Retract slot 1 before capture finishes; complete it afterwards.
  cache_->OnWordRetracted(/*slot_id=*/1);
  CompleteCapture(0);

  // Complete slot 2, then retract it.
  CompleteCapture(1);
  cache_->OnWordRetracted(/*slot_id=*/2);

  // Keep slot 3.
  CompleteCapture(2);

  std::vector<actor::PointerSnapshot> snapshots = TakeSnapshotsSync();
  ASSERT_EQ(snapshots.size(), 1u);
  EXPECT_EQ(snapshots[0].word, "here");
}

TEST_F(PointerSnapshotCacheTest, EnforcesMaxSnapshotsAndPendingCap) {
  ResetCache({.max_snapshots = 2});
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(100, 100));

  // Concurrent pending entries are capped at max_snapshots, dropping the oldest
  // pending entry.
  cache_->OnWordDetected(/*slot_id=*/10, "pending1", t0);
  cache_->OnWordDetected(/*slot_id=*/11, "pending2", t0);
  cache_->OnWordDetected(/*slot_id=*/12, "pending3", t0);
  EXPECT_EQ(cache_->pending_count_for_testing(), 2u);
  CompleteCapture(0);
  CompleteCapture(1);
  CompleteCapture(2);
  std::vector<actor::PointerSnapshot> pending_result = TakeSnapshotsSync();
  ASSERT_EQ(pending_result.size(), 2u);
  EXPECT_EQ(pending_result[0].word, "pending2");
  EXPECT_EQ(pending_result[1].word, "pending3");

  captures_.clear();
  cache_->OnWordDetected(/*slot_id=*/1, "this", t0);
  CompleteCapture(0);
  cache_->OnWordDetected(/*slot_id=*/2, "that", t0);
  CompleteCapture(1);

  // A failed capture does not evict existing completed snapshots.
  cache_->OnWordDetected(/*slot_id=*/3, "failed", t0);
  ASSERT_EQ(captures_.size(), 3u);
  std::move(captures_[2].callback).Run(std::nullopt);
  EXPECT_EQ(cache_->snapshot_count_for_testing(), 2u);
  EXPECT_EQ(cache_->pending_count_for_testing(), 0u);

  // A third completed snapshot evicts the oldest completed one ("this").
  cache_->OnWordDetected(/*slot_id=*/4, "here", t0);
  CompleteCapture(3);

  std::vector<actor::PointerSnapshot> snapshots = TakeSnapshotsSync();
  ASSERT_EQ(snapshots.size(), 2u);
  EXPECT_EQ(snapshots[0].word, "that");
  EXPECT_EQ(snapshots[1].word, "here");
}

TEST_F(PointerSnapshotCacheTest, ActivelyExpiresSnapshotsAfterMaxAge) {
  ResetCache({.max_age = base::Seconds(20)});
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(100, 100));
  cache_->OnWordDetected(/*slot_id=*/1, "old", t0);
  CompleteCapture(0);

  task_environment()->FastForwardBy(base::Seconds(15));
  const base::TimeTicks t1 = base::TimeTicks::Now();
  tracker_.RecordSample(t1, gfx::PointF(200, 200));
  cache_->OnWordDetected(/*slot_id=*/2, "fresh", t1);
  CompleteCapture(1);
  EXPECT_EQ(cache_->snapshot_count_for_testing(), 2u);

  // At t0 + 20s, the expiry timer actively purges slot 1 without waiting for
  // TakeSnapshots() or another word.
  task_environment()->FastForwardBy(base::Seconds(5));
  EXPECT_EQ(cache_->snapshot_count_for_testing(), 1u);

  std::vector<actor::PointerSnapshot> snapshots = TakeSnapshotsSync();
  ASSERT_EQ(snapshots.size(), 1u);
  EXPECT_EQ(snapshots[0].word, "fresh");
}

TEST_F(PointerSnapshotCacheTest, SetMaxAgeForTestingChangesWhenEntriesExpire) {
  // A snapshot that is already there when the age is set.
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(100, 100));
  cache_->OnWordDetected(/*slot_id=*/1, "this", t0);
  CompleteCapture(0);
  cache_->SetMaxAgeForTesting(base::Seconds(60));

  // A word detected afterwards, whose capture stays under way.
  task_environment()->FastForwardBy(base::Seconds(10));
  const base::TimeTicks t1 = base::TimeTicks::Now();
  tracker_.RecordSample(t1, gfx::PointF(200, 200));
  cache_->OnWordDetected(/*slot_id=*/2, "that", t1);

  // Both outlast the default of 20 s, and go 60 s after their words.
  task_environment()->FastForwardBy(base::Seconds(49));
  EXPECT_EQ(cache_->snapshot_count_for_testing(), 1u);
  EXPECT_EQ(cache_->pending_count_for_testing(), 1u);
  task_environment()->FastForwardBy(base::Seconds(1));
  EXPECT_EQ(cache_->snapshot_count_for_testing(), 0u);
  EXPECT_EQ(cache_->pending_count_for_testing(), 1u);
  task_environment()->FastForwardBy(base::Seconds(9));
  EXPECT_EQ(cache_->pending_count_for_testing(), 1u);
  task_environment()->FastForwardBy(base::Seconds(1));
  EXPECT_EQ(cache_->pending_count_for_testing(), 0u);

  // A shorter age drops what is past it at once.
  const base::TimeTicks t2 = base::TimeTicks::Now();
  tracker_.RecordSample(t2, gfx::PointF(300, 300));
  cache_->OnWordDetected(/*slot_id=*/3, "these", t2);
  CompleteCapture(2);
  task_environment()->FastForwardBy(base::Seconds(25));
  ASSERT_EQ(cache_->snapshot_count_for_testing(), 1u);
  cache_->SetMaxAgeForTesting(base::Seconds(5));
  EXPECT_EQ(cache_->snapshot_count_for_testing(), 0u);
}

TEST_F(PointerSnapshotCacheTest, ClearsOnTurnEndNavigationAndTabChange) {
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(100, 100));

  // Turn end drops completed and cancels in-flight.
  cache_->OnWordDetected(/*slot_id=*/1, "this", t0);
  CompleteCapture(0);
  cache_->OnWordDetected(/*slot_id=*/2, "that", t0);
  EXPECT_EQ(cancel_count_, 0);
  cache_->OnTurnEnded();
  EXPECT_EQ(cancel_count_, 1);
  CompleteCapture(1);
  EXPECT_TRUE(TakeSnapshotsSync().empty());

  // Navigation clears completed and cancels in-flight.
  cache_->OnWordDetected(/*slot_id=*/3, "this", t0);
  CompleteCapture(2);
  cache_->OnWordDetected(/*slot_id=*/4, "that", t0);
  NavigateAndCommit(GURL("https://example.com/page2"));
  CompleteCapture(3);
  EXPECT_TRUE(TakeSnapshotsSync().empty());

  // Switching WebContents clears completed and cancels in-flight.
  cache_->OnWordDetected(/*slot_id=*/5, "this", t0);
  CompleteCapture(4);
  std::unique_ptr<content::WebContents> other_contents =
      CreateTestWebContents();
  cache_->SetWebContents(other_contents.get());
  EXPECT_TRUE(TakeSnapshotsSync().empty());

  // Destroying the observed WebContents clears snapshots.
  content::WebContentsTester::For(other_contents.get())
      ->NavigateAndCommit(GURL("https://example.com/page3"));
  cache_->OnWordDetected(/*slot_id=*/6, "this", t0);
  CompleteCapture(5);
  EXPECT_EQ(cache_->snapshot_count_for_testing(), 1u);
  other_contents.reset();
  EXPECT_TRUE(TakeSnapshotsSync().empty());
}

TEST_F(PointerSnapshotCacheTest,
       TakeSnapshotsWaitsForInFlightCaptureAndTimesOut) {
  ResetCache({.capture_timeout = base::Seconds(3)});
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(100, 100));

  // When a capture is in flight, TakeSnapshots waits for it and delivers both.
  cache_->OnWordDetected(/*slot_id=*/1, "this", t0);
  cache_->OnWordDetected(/*slot_id=*/2, "that", t0);
  CompleteCapture(0);

  base::test::TestFuture<std::vector<actor::PointerSnapshot>> waited;
  cache_->TakeSnapshots(waited.GetCallback());
  EXPECT_FALSE(waited.IsReady());

  CompleteCapture(1);
  ASSERT_TRUE(waited.IsReady());
  std::vector<actor::PointerSnapshot> snapshots = waited.Take();
  ASSERT_EQ(snapshots.size(), 2u);
  EXPECT_EQ(snapshots[0].word, "this");
  EXPECT_EQ(snapshots[1].word, "that");

  // If a pending capture does not finish within capture_timeout, TakeSnapshots
  // returns completed snapshots and cancels the still-pending capture.
  captures_.clear();
  cache_->OnWordDetected(/*slot_id=*/3, "done", t0);
  cache_->OnWordDetected(/*slot_id=*/4, "slow", t0);
  CompleteCapture(0);

  base::test::TestFuture<std::vector<actor::PointerSnapshot>> timed_out;
  cache_->TakeSnapshots(timed_out.GetCallback());
  EXPECT_FALSE(timed_out.IsReady());

  task_environment()->FastForwardBy(base::Seconds(3));
  ASSERT_TRUE(timed_out.IsReady());
  std::vector<actor::PointerSnapshot> partial = timed_out.Take();
  ASSERT_EQ(partial.size(), 1u);
  EXPECT_EQ(partial[0].word, "done");

  // Slot 4 completing after timeout is discarded.
  CompleteCapture(1);
  EXPECT_TRUE(TakeSnapshotsSync().empty());

  // Navigation while waiting flushes the callback with an empty vector.
  captures_.clear();
  cache_->OnWordDetected(/*slot_id=*/5, "nav", t0);
  base::test::TestFuture<std::vector<actor::PointerSnapshot>> cleared;
  cache_->TakeSnapshots(cleared.GetCallback());
  EXPECT_FALSE(cleared.IsReady());
  NavigateAndCommit(GURL("https://example.com/page2"));
  ASSERT_TRUE(cleared.IsReady());
  EXPECT_TRUE(cleared.Take().empty());
}

// A word that is detected while a TakeSnapshots() call waits is ignored, so
// that it cannot extend the wait. It is not captured for a later call either.
TEST_F(PointerSnapshotCacheTest, IgnoresWordDetectedWhileTakeIsWaiting) {
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(100, 100));

  cache_->OnWordDetected(/*slot_id=*/1, "this", t0);
  base::test::TestFuture<std::vector<actor::PointerSnapshot>> waited;
  cache_->TakeSnapshots(waited.GetCallback());
  EXPECT_FALSE(waited.IsReady());

  cache_->OnWordDetected(/*slot_id=*/2, "that", t0);
  EXPECT_EQ(captures_.size(), 1u);
  EXPECT_EQ(cache_->pending_count_for_testing(), 1u);

  CompleteCapture(0);
  ASSERT_TRUE(waited.IsReady());
  std::vector<actor::PointerSnapshot> snapshots = waited.Take();
  ASSERT_EQ(snapshots.size(), 1u);
  EXPECT_EQ(snapshots[0].word, "this");
  EXPECT_TRUE(TakeSnapshotsSync().empty());
}

// Only the first of two waiting callers gets the snapshots.
TEST_F(PointerSnapshotCacheTest, SecondWaitingCallerGetsNoSnapshots) {
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(100, 100));

  cache_->OnWordDetected(/*slot_id=*/1, "this", t0);
  base::test::TestFuture<std::vector<actor::PointerSnapshot>> first;
  base::test::TestFuture<std::vector<actor::PointerSnapshot>> second;
  cache_->TakeSnapshots(first.GetCallback());
  cache_->TakeSnapshots(second.GetCallback());
  EXPECT_FALSE(first.IsReady());
  EXPECT_FALSE(second.IsReady());
  EXPECT_EQ(cache_->waiting_take_count_for_testing(), 2u);

  CompleteCapture(0);
  ASSERT_TRUE(first.IsReady());
  ASSERT_TRUE(second.IsReady());
  EXPECT_EQ(first.Take().size(), 1u);
  EXPECT_TRUE(second.Take().empty());
}

// The wait ends as soon as nothing is pending any more, however that comes
// about, and the caller gets the snapshots that were completed by then.
TEST_F(PointerSnapshotCacheTest, WaitingTakeEndsWhenNothingIsPending) {
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(100, 100));

  // The last pending word is retracted. Its capture is cancelled.
  cache_->OnWordDetected(/*slot_id=*/1, "done", t0);
  CompleteCapture(0);
  cache_->OnWordDetected(/*slot_id=*/2, "retracted", t0);
  {
    base::test::TestFuture<std::vector<actor::PointerSnapshot>> waited;
    cache_->TakeSnapshots(waited.GetCallback());
    EXPECT_FALSE(waited.IsReady());
    const int cancel_count = cancel_count_;
    cache_->OnWordRetracted(/*slot_id=*/2);
    EXPECT_GT(cancel_count_, cancel_count);
    ASSERT_TRUE(waited.IsReady());
    std::vector<actor::PointerSnapshot> snapshots = waited.Take();
    ASSERT_EQ(snapshots.size(), 1u);
    EXPECT_EQ(snapshots[0].word, "done");
  }

  // The page check reports a restriction.
  captures_.clear();
  auto_allow_page_checks_ = false;
  cache_->OnWordDetected(/*slot_id=*/3, "restricted", t0);
  ASSERT_EQ(page_checks_.size(), 1u);
  {
    base::test::TestFuture<std::vector<actor::PointerSnapshot>> waited;
    cache_->TakeSnapshots(waited.GetCallback());
    EXPECT_FALSE(waited.IsReady());
    std::move(page_checks_[0]).Run(PageRestrictionReason::kSafetyPolicy);
    ASSERT_TRUE(waited.IsReady());
    EXPECT_TRUE(waited.Take().empty());
    EXPECT_TRUE(captures_.empty());
  }
  auto_allow_page_checks_ = true;

  // The capture fails.
  cache_->OnWordDetected(/*slot_id=*/4, "failed", t0);
  ASSERT_EQ(captures_.size(), 1u);
  {
    base::test::TestFuture<std::vector<actor::PointerSnapshot>> waited;
    cache_->TakeSnapshots(waited.GetCallback());
    EXPECT_FALSE(waited.IsReady());
    std::move(captures_[0].callback).Run(std::nullopt);
    ASSERT_TRUE(waited.IsReady());
    EXPECT_TRUE(waited.Take().empty());
  }
}

// A pending word that gets too old ends the wait too.
TEST_F(PointerSnapshotCacheTest, WaitingTakeEndsWhenLastPendingEntryExpires) {
  ResetCache(
      {.max_age = base::Seconds(2), .capture_timeout = base::Seconds(10)});
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(100, 100));

  cache_->OnWordDetected(/*slot_id=*/1, "slow", t0);
  base::test::TestFuture<std::vector<actor::PointerSnapshot>> waited;
  cache_->TakeSnapshots(waited.GetCallback());
  EXPECT_FALSE(waited.IsReady());

  task_environment()->FastForwardBy(base::Seconds(2));
  ASSERT_TRUE(waited.IsReady());
  EXPECT_TRUE(waited.Take().empty());
}

// Clearing the cache answers a waiting caller at once, with nothing. When the
// tab changes, the caller finds the cache attached to the new tab.
TEST_F(PointerSnapshotCacheTest, ClearAnswersWaitingTakeSynchronously) {
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(100, 100));

  cache_->OnWordDetected(/*slot_id=*/1, "this", t0);
  base::test::TestFuture<std::vector<actor::PointerSnapshot>> cleared;
  cache_->TakeSnapshots(cleared.GetCallback());
  EXPECT_FALSE(cleared.IsReady());
  cache_->OnTurnEnded();
  ASSERT_TRUE(cleared.IsReady());
  EXPECT_TRUE(cleared.Take().empty());

  std::unique_ptr<content::WebContents> other_contents =
      CreateTestWebContents();
  cache_->OnWordDetected(/*slot_id=*/2, "that", t0);
  bool answered = false;
  cache_->TakeSnapshots(base::BindLambdaForTesting(
      [&](std::vector<actor::PointerSnapshot> snapshots) {
        answered = true;
        EXPECT_TRUE(snapshots.empty());
        EXPECT_EQ(cache_->web_contents(), other_contents.get());
      }));
  EXPECT_FALSE(answered);
  cache_->SetWebContents(other_contents.get());
  EXPECT_TRUE(answered);

  // Stop observing `other_contents` before it is destroyed.
  cache_->SetWebContents(web_contents());
}

// A waiting caller is not answered when the cache is destroyed.
TEST_F(PointerSnapshotCacheTest, DestructionDropsWaitingTake) {
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(100, 100));

  cache_->OnWordDetected(/*slot_id=*/1, "this", t0);
  base::test::TestFuture<std::vector<actor::PointerSnapshot>> waited;
  cache_->TakeSnapshots(waited.GetCallback());
  cache_.reset();
  EXPECT_FALSE(waited.IsReady());
}

TEST_F(PointerSnapshotCacheTest, IgnoresDuplicateSlotId) {
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(100, 100));

  cache_->OnWordDetected(/*slot_id=*/1, "this", t0);
  cache_->OnWordDetected(/*slot_id=*/1, "this", t0);
  EXPECT_EQ(captures_.size(), 1u);
  EXPECT_EQ(cache_->pending_count_for_testing(), 1u);
}

TEST_F(PointerSnapshotCacheTest, IgnoresWordsOnErrorPageOrCrashedTab) {
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(100, 100));
  auto_allow_page_checks_ = false;

  content::NavigationSimulator::NavigateAndFailFromBrowser(
      web_contents(), GURL("https://example.com/error"), net::ERR_FAILED);
  ASSERT_TRUE(web_contents()->GetPrimaryMainFrame()->IsErrorDocument());
  cache_->OnWordDetected(/*slot_id=*/1, "this", t0);
  EXPECT_TRUE(page_checks_.empty());
  EXPECT_EQ(cache_->pending_count_for_testing(), 0u);

  NavigateAndCommit(GURL("https://example.com/page2"));
  content::WebContentsTester::For(web_contents())
      ->SetIsCrashed(base::TERMINATION_STATUS_PROCESS_CRASHED, 0);
  cache_->OnWordDetected(/*slot_id=*/2, "that", t0);
  EXPECT_TRUE(page_checks_.empty());
  EXPECT_EQ(cache_->pending_count_for_testing(), 0u);
}

TEST_F(PointerSnapshotCacheTest, NavigationDuringPageCheckSkipsCapture) {
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(100, 100));
  auto_allow_page_checks_ = false;

  cache_->OnWordDetected(/*slot_id=*/1, "this", t0);
  ASSERT_EQ(page_checks_.size(), 1u);

  NavigateAndCommit(GURL("https://example.com/page2"));
  std::move(page_checks_[0]).Run(std::nullopt);
  EXPECT_TRUE(captures_.empty());
  EXPECT_EQ(cache_->pending_count_for_testing(), 0u);
}

TEST_F(PointerSnapshotCacheTest, RecordsLatencyAndTakeWait) {
  using Disposition = PointerSnapshotCache::SnapshotDisposition;
  base::HistogramTester histograms;

  // Empty cache does not record TakeWaitedForCapture.
  EXPECT_TRUE(TakeSnapshotsSync().empty());
  histograms.ExpectTotalCount("Ttc.GetPointer.Speech.TakeWaitedForCapture", 0);

  // Ready snapshot records latency, kSent, and TakeWaitedForCapture=false.
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(100, 120));
  cache_->OnWordDetected(/*slot_id=*/1, "this", t0);
  task_environment()->FastForwardBy(base::Milliseconds(250));
  CompleteCapture(0);
  EXPECT_EQ(TakeSnapshotsSync().size(), 1u);
  histograms.ExpectUniqueTimeSample(
      "Ttc.GetPointer.Speech.WordToCaptureLatency", base::Milliseconds(250), 1);
  histograms.ExpectBucketCount("Ttc.GetPointer.Speech.TakeWaitedForCapture",
                               false, 1);
  histograms.ExpectUniqueSample(kDisposition, Disposition::kSent, 1);

  // Waiting for an in-flight capture records TakeWaitedForCapture=true once
  // even when a second caller overlaps.
  cache_->OnWordDetected(/*slot_id=*/2, "that", t0);
  base::test::TestFuture<std::vector<actor::PointerSnapshot>> first_take;
  base::test::TestFuture<std::vector<actor::PointerSnapshot>> second_take;
  cache_->TakeSnapshots(first_take.GetCallback());
  cache_->TakeSnapshots(second_take.GetCallback());
  histograms.ExpectBucketCount("Ttc.GetPointer.Speech.TakeWaitedForCapture",
                               true, 1);
  CompleteCapture(1);
  EXPECT_EQ(first_take.Take().size(), 1u);
  EXPECT_TRUE(second_take.Take().empty());
  histograms.ExpectUniqueSample(kDisposition, Disposition::kSent, 2);
}

TEST_F(PointerSnapshotCacheTest, RecordsDroppedSnapshotDispositions) {
  using Disposition = PointerSnapshotCache::SnapshotDisposition;
  base::HistogramTester histograms;
  ResetCache(PointerSnapshotCache::Config{.max_snapshots = 1});
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(50, 60));

  cache_->OnWordDetected(/*slot_id=*/1, "this", t0);
  cache_->OnWordRetracted(/*slot_id=*/1);
  histograms.ExpectBucketCount(kDisposition, Disposition::kRetracted, 1);

  cache_->OnWordDetected(/*slot_id=*/2, "that", t0);
  std::move(captures_.back().callback).Run(std::nullopt);
  histograms.ExpectBucketCount(kDisposition, Disposition::kCaptureFailed, 1);

  // Synchronous capture failure inside capture_callback_.Run() records once.
  fail_captures_at_once_ = true;
  cache_->OnWordDetected(/*slot_id=*/3, "here", t0);
  fail_captures_at_once_ = false;
  histograms.ExpectBucketCount(kDisposition, Disposition::kCaptureFailed, 2);

  // Newer completed snapshot evicts the older one (cap=1).
  cache_->OnWordDetected(/*slot_id=*/4, "this", t0);
  CompleteCapture(captures_.size() - 1);
  cache_->OnWordDetected(/*slot_id=*/5, "that", t0);
  CompleteCapture(captures_.size() - 1);
  histograms.ExpectBucketCount(kDisposition, Disposition::kEvicted, 1);

  task_environment()->FastForwardBy(base::Seconds(21));
  histograms.ExpectBucketCount(kDisposition, Disposition::kExpired, 1);
}

TEST_F(PointerSnapshotCacheTest, RecordsLifecycleSnapshotDispositions) {
  using Disposition = PointerSnapshotCache::SnapshotDisposition;
  base::HistogramTester histograms;
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(60, 70));

  cache_->OnWordDetected(/*slot_id=*/1, "here", t0);
  CompleteCapture(captures_.size() - 1);
  cache_->OnTurnEnded();
  histograms.ExpectBucketCount(kDisposition, Disposition::kTurnEnded, 1);

  cache_->OnWordDetected(/*slot_id=*/2, "there", t0);
  CompleteCapture(captures_.size() - 1);
  NavigateAndCommit(GURL("https://example.com/page2"));
  histograms.ExpectBucketCount(kDisposition, Disposition::kPageOrTabChanged, 1);

  cache_->OnWordDetected(/*slot_id=*/3, "this", t0);
  CompleteCapture(captures_.size() - 1);
  cache_->SetWebContents(nullptr);
  histograms.ExpectBucketCount(kDisposition, Disposition::kPageOrTabChanged, 2);
  cache_->SetWebContents(web_contents());

  cache_->OnWordDetected(/*slot_id=*/4, "that", t0);
  base::test::TestFuture<std::vector<actor::PointerSnapshot>> timed_out_take;
  cache_->TakeSnapshots(timed_out_take.GetCallback());
  task_environment()->FastForwardBy(base::Seconds(4));
  EXPECT_TRUE(timed_out_take.Take().empty());
  histograms.ExpectBucketCount(kDisposition, Disposition::kTakeTimedOut, 1);

  const base::TimeTicks t1 = base::TimeTicks::Now();
  tracker_.RecordSample(t1, gfx::PointF(70, 80));
  cache_->OnWordDetected(/*slot_id=*/5, "these", t1);
  CompleteCapture(captures_.size() - 1);
  cache_->Clear();
  histograms.ExpectBucketCount(kDisposition, Disposition::kSessionEnded, 1);

  cache_->OnWordDetected(/*slot_id=*/6, "those", t1);
  CompleteCapture(captures_.size() - 1);
  cache_.reset();
  histograms.ExpectBucketCount(kDisposition, Disposition::kSessionEnded, 2);
}

TEST_F(PointerSnapshotCacheTest, SkipsDispositionsBeforeCaptureStarts) {
  using Disposition = PointerSnapshotCache::SnapshotDisposition;
  base::HistogramTester histograms;
  ResetCache(PointerSnapshotCache::Config{.max_snapshots = 1});
  auto_allow_page_checks_ = false;
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(50, 60));

  // Page-restricted word never starts capture -> no disposition.
  cache_->OnWordDetected(/*slot_id=*/1, "this", t0);
  std::move(page_checks_.back()).Run(PageRestrictionReason::kSafetyPolicy);
  histograms.ExpectTotalCount(kDisposition, 0);

  // Pending entry evicted before page check -> no disposition; evicted after
  // capture starts -> kEvicted.
  cache_->OnWordDetected(/*slot_id=*/2, "that", t0);
  cache_->OnWordDetected(/*slot_id=*/3, "here", t0);
  histograms.ExpectTotalCount(kDisposition, 0);
  std::move(page_checks_.back()).Run(std::nullopt);
  cache_->OnWordDetected(/*slot_id=*/4, "there", t0);
  histograms.ExpectUniqueSample(kDisposition, Disposition::kEvicted, 1);
}

TEST_F(PointerSnapshotCacheTest, CapturesAreaGestureWithBounds) {
  const base::TimeTicks t0 = base::TimeTicks::Now();
  constexpr int kSteps = 16;
  for (int i = 0; i <= kSteps; ++i) {
    const float angle = (2.0f * std::numbers::pi_v<float> * i) / kSteps;
    tracker_.RecordSample(
        t0 + base::Milliseconds(i * 20),
        gfx::PointF(300 + 60 * std::cos(angle), 220 + 40 * std::sin(angle)));
  }
  task_environment()->FastForwardBy(base::Milliseconds(320));
  cache_->OnWordDetected(/*slot_id=*/1, "this", t0 + base::Milliseconds(280));
  ASSERT_EQ(captures_.size(), 1u);
  ASSERT_TRUE(captures_[0].area_bounds.has_value());
  EXPECT_NEAR(captures_[0].point.x(), 300.0f, 10.0f);
  EXPECT_NEAR(captures_[0].point.y(), 220.0f, 10.0f);
  EXPECT_NEAR(captures_[0].area_bounds->width(), 120.0f, 5.0f);
  EXPECT_NEAR(captures_[0].area_bounds->height(), 80.0f, 5.0f);

  CompleteCapture(0);
  std::vector<actor::PointerSnapshot> snapshots = TakeSnapshotsSync();
  ASSERT_EQ(snapshots.size(), 1u);
  ASSERT_TRUE(snapshots[0].area_bounds.has_value());
  EXPECT_EQ(*snapshots[0].area_bounds, *captures_[0].area_bounds);
}

TEST_F(PointerSnapshotCacheTest,
       OnWordTimeUpdatedRecapturesWhenTargetShiftsAndIgnoresStaleCapture) {
  using Disposition = PointerSnapshotCache::SnapshotDisposition;
  base::HistogramTester histograms;
  std::vector<gfx::PointF> started;
  cache_->SetCaptureStartedCallback(base::BindLambdaForTesting(
      [&started](const gfx::PointF& point) { started.push_back(point); }));

  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(214, 115));
  task_environment()->FastForwardBy(base::Milliseconds(1200));
  const base::TimeTicks t1 = base::TimeTicks::Now();
  tracker_.RecordSample(t1, gfx::PointF(256, 115));

  // Case 1: Initial capture is still in flight when refined timing arrives.
  cache_->OnWordDetected(/*slot_id=*/1, "this", t1);
  ASSERT_EQ(captures_.size(), 1u);
  EXPECT_EQ(captures_[0].point, gfx::PointF(256, 115));

  cache_->OnWordTimeUpdated(/*slot_id=*/1, "this", t0);
  ASSERT_EQ(captures_.size(), 2u);
  EXPECT_EQ(captures_[1].point, gfx::PointF(214, 115));
  EXPECT_EQ(started, (std::vector<gfx::PointF>{gfx::PointF(256, 115),
                                               gfx::PointF(214, 115)}));

  // Completing the superseded first capture must be ignored.
  CompleteCapture(0);
  EXPECT_EQ(cache_->snapshot_count_for_testing(), 0u);
  EXPECT_EQ(cache_->pending_count_for_testing(), 1u);

  CompleteCapture(1);
  EXPECT_EQ(cache_->snapshot_count_for_testing(), 1u);
  std::vector<actor::PointerSnapshot> snapshots = TakeSnapshotsSync();
  ASSERT_EQ(snapshots.size(), 1u);
  EXPECT_EQ(snapshots[0].point, gfx::PointF(214, 115));
  // Replacement recapture must record kSent once (not double-counted).
  histograms.ExpectUniqueSample(kDisposition, Disposition::kSent, 1);

  // Case 2: Initial capture already completed; shifting > 12 DIP keeps the
  // prior snapshot intact until the replacement capture lands.
  cache_->OnWordDetected(/*slot_id=*/2, "that", t1);
  ASSERT_EQ(captures_.size(), 3u);
  CompleteCapture(2);
  EXPECT_EQ(cache_->snapshot_count_for_testing(), 1u);

  cache_->OnWordTimeUpdated(/*slot_id=*/2, "that", t0);
  EXPECT_EQ(cache_->snapshot_count_for_testing(), 1u);
  EXPECT_EQ(cache_->pending_count_for_testing(), 1u);
  ASSERT_EQ(captures_.size(), 4u);
  EXPECT_EQ(captures_[3].point, gfx::PointF(214, 115));

  CompleteCapture(3);
  snapshots = TakeSnapshotsSync();
  ASSERT_EQ(snapshots.size(), 1u);
  EXPECT_EQ(snapshots[0].point, gfx::PointF(214, 115));
  histograms.ExpectUniqueSample(kDisposition, Disposition::kSent, 2);
  // WordToCaptureLatency is recorded only for initial generation-1 captures
  // (Slot 2's first capture), skipping re-captures triggered by
  // OnWordTimeUpdated.
  histograms.ExpectTotalCount("Ttc.GetPointer.Speech.WordToCaptureLatency", 1);

  // Case 3: Refined word time already past max_age records kExpired once.
  const base::TimeTicks t2 = base::TimeTicks::Now();
  tracker_.RecordSample(t2, gfx::PointF(256, 115));
  cache_->OnWordDetected(/*slot_id=*/3, "here", t2);
  cache_->OnWordTimeUpdated(/*slot_id=*/3, "here", t2 - base::Seconds(21));
  EXPECT_EQ(cache_->pending_count_for_testing(), 0u);
  histograms.ExpectBucketCount(kDisposition, Disposition::kExpired, 1);
}

TEST_F(PointerSnapshotCacheTest,
       OnWordTimeUpdatedPreservesSnapshotWhenTargetDoesNotShift) {
  std::vector<gfx::PointF> started;
  cache_->SetCaptureStartedCallback(base::BindLambdaForTesting(
      [&started](const gfx::PointF& point) { started.push_back(point); }));

  // Sub-50 ms gate: a press at `t_press` sits just outside `t_end`'s 500 ms
  // lookback window, so `t_end` resolves `(304, 222)`, whereas `t_end - 30ms`
  // would pull `t_press` into the window if not gated by the 50 ms floor.
  const base::TimeTicks t_press = base::TimeTicks::Now();
  tracker_.RecordSample(t_press, gfx::PointF(600, 420), /*is_press=*/true);
  task_environment()->FastForwardBy(base::Milliseconds(520));
  const base::TimeTicks t_end = base::TimeTicks::Now();
  tracker_.RecordSample(t_end, gfx::PointF(304, 222));

  cache_->OnWordDetected(/*slot_id=*/1, "this", t_end);
  ASSERT_EQ(captures_.size(), 1u);
  CompleteCapture(0);
  EXPECT_EQ(cache_->snapshot_count_for_testing(), 1u);
  EXPECT_EQ(started, std::vector<gfx::PointF>{gfx::PointF(304, 222)});

  // Small time delta (< 50 ms) is ignored before resolving `ResolveAt()`.
  cache_->OnWordTimeUpdated(/*slot_id=*/1, "this",
                            t_end - base::Milliseconds(30));
  EXPECT_EQ(captures_.size(), 1u);
  EXPECT_EQ(started.size(), 1u);

  // Clean dwell across >= 50 ms shift stays within 12 DIP and keeps the
  // existing eager snapshot without re-capturing or re-notifying observers.
  task_environment()->FastForwardBy(base::Seconds(2));
  const base::TimeTicks t_dwell0 = base::TimeTicks::Now();
  tracker_.RecordSample(t_dwell0, gfx::PointF(300, 220));
  task_environment()->FastForwardBy(base::Milliseconds(200));
  tracker_.RecordSample(t_dwell0 + base::Milliseconds(200),
                        gfx::PointF(305, 224));
  task_environment()->FastForwardBy(base::Milliseconds(200));
  const base::TimeTicks t_dwell_end = base::TimeTicks::Now();
  tracker_.RecordSample(t_dwell_end, gfx::PointF(304, 222));

  cache_->OnWordDetected(/*slot_id=*/2, "that", t_dwell_end);
  ASSERT_EQ(captures_.size(), 2u);
  CompleteCapture(1);
  cache_->OnWordTimeUpdated(/*slot_id=*/2, "that",
                            t_dwell0 + base::Milliseconds(100));
  EXPECT_EQ(captures_.size(), 2u);
  EXPECT_EQ(started.size(), 2u);
  EXPECT_EQ(cache_->snapshot_count_for_testing(), 2u);
  std::vector<actor::PointerSnapshot> snapshots = TakeSnapshotsSync();
  ASSERT_EQ(snapshots.size(), 2u);
}

TEST_F(PointerSnapshotCacheTest,
       OnWordTimeUpdatedPreservesSnapshotOnRecaptureFailureAndTimeout) {
  using Disposition = PointerSnapshotCache::SnapshotDisposition;
  base::HistogramTester histograms;

  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(100, 100));
  task_environment()->FastForwardBy(base::Milliseconds(400));
  const base::TimeTicks t1 = base::TimeTicks::Now();
  tracker_.RecordSample(t1, gfx::PointF(260, 100));

  // Failed re-capture preserves the prior completed snapshot.
  cache_->OnWordDetected(/*slot_id=*/1, "this", t1);
  ASSERT_EQ(captures_.size(), 1u);
  CompleteCapture(0);
  cache_->OnWordTimeUpdated(/*slot_id=*/1, "this", t0);
  ASSERT_EQ(captures_.size(), 2u);
  std::move(captures_[1].callback).Run(std::nullopt);
  EXPECT_EQ(cache_->snapshot_count_for_testing(), 1u);
  EXPECT_EQ(cache_->pending_count_for_testing(), 0u);
  std::vector<actor::PointerSnapshot> snapshots = TakeSnapshotsSync();
  ASSERT_EQ(snapshots.size(), 1u);
  EXPECT_EQ(snapshots[0].point, gfx::PointF(260, 100));
  histograms.ExpectBucketCount(kDisposition, Disposition::kCaptureFailed, 0);
  histograms.ExpectBucketCount(kDisposition, Disposition::kSent, 1);

  // Timing out in TakeSnapshots() while a re-capture is in flight also returns
  // the preserved prior snapshot instead of dropping it.
  const base::TimeTicks t2 = base::TimeTicks::Now();
  tracker_.RecordSample(t2, gfx::PointF(120, 140));
  task_environment()->FastForwardBy(base::Milliseconds(400));
  const base::TimeTicks t3 = base::TimeTicks::Now();
  tracker_.RecordSample(t3, gfx::PointF(300, 140));

  cache_->OnWordDetected(/*slot_id=*/2, "that", t3);
  ASSERT_EQ(captures_.size(), 3u);
  CompleteCapture(2);
  cache_->OnWordTimeUpdated(/*slot_id=*/2, "that", t2);
  ASSERT_EQ(captures_.size(), 4u);

  base::test::TestFuture<std::vector<actor::PointerSnapshot>> take_future;
  cache_->TakeSnapshots(take_future.GetCallback());
  EXPECT_FALSE(take_future.IsReady());
  task_environment()->FastForwardBy(base::Seconds(4));
  snapshots = take_future.Take();
  ASSERT_EQ(snapshots.size(), 1u);
  EXPECT_EQ(snapshots[0].point, gfx::PointF(300, 140));
  histograms.ExpectBucketCount(kDisposition, Disposition::kTakeTimedOut, 0);
  histograms.ExpectBucketCount(kDisposition, Disposition::kSent, 2);
}

TEST_F(PointerSnapshotCacheTest,
       OnWordTimeUpdatedRestoresResolvedPointOnRecaptureFailureAndCancel) {
  // Failed re-capture restores `resolved_point` to the preserved snapshot's
  // point so a subsequent OnWordTimeUpdated targeting that same point still
  // triggers a re-capture.
  const base::TimeTicks t0 = base::TimeTicks::Now();
  tracker_.RecordSample(t0, gfx::PointF(100, 100));
  task_environment()->FastForwardBy(base::Milliseconds(60));
  const base::TimeTicks t0_later = base::TimeTicks::Now();
  tracker_.RecordSample(t0_later, gfx::PointF(100, 100));
  task_environment()->FastForwardBy(base::Milliseconds(400));
  const base::TimeTicks t1 = base::TimeTicks::Now();
  tracker_.RecordSample(t1, gfx::PointF(260, 100));

  cache_->OnWordDetected(/*slot_id=*/1, "this", t1);
  ASSERT_EQ(captures_.size(), 1u);
  CompleteCapture(0);

  cache_->OnWordTimeUpdated(/*slot_id=*/1, "this", t0_later);
  ASSERT_EQ(captures_.size(), 2u);
  std::move(captures_[1].callback).Run(std::nullopt);

  // Use `t0` (>= 50 ms earlier than `t0_later`, still at (100, 100)) so the
  // time-delta gate allows re-checking ResolveAt(t0, ...).
  cache_->OnWordTimeUpdated(/*slot_id=*/1, "this", t0);
  ASSERT_EQ(captures_.size(), 3u);
  EXPECT_EQ(captures_[2].point, gfx::PointF(100, 100));
  CompleteCapture(2);
  std::vector<actor::PointerSnapshot> snapshots = TakeSnapshotsSync();
  ASSERT_EQ(snapshots.size(), 1u);
  EXPECT_EQ(snapshots[0].point, gfx::PointF(100, 100));

  // Canceling an in-flight re-capture due to the pending limit also restores
  // `resolved_point` to the preserved snapshot's point. Default
  // max_snapshots=3: fill 3 other pending slots after slot 2 starts
  // re-capturing to cancel slot 2.
  task_environment()->FastForwardBy(base::Milliseconds(500));
  const base::TimeTicks t2 = base::TimeTicks::Now();
  tracker_.RecordSample(t2, gfx::PointF(140, 200));
  task_environment()->FastForwardBy(base::Milliseconds(60));
  const base::TimeTicks t2_later = base::TimeTicks::Now();
  tracker_.RecordSample(t2_later, gfx::PointF(140, 200));
  task_environment()->FastForwardBy(base::Milliseconds(400));
  const base::TimeTicks t3 = base::TimeTicks::Now();
  tracker_.RecordSample(t3, gfx::PointF(320, 200));

  cache_->OnWordDetected(/*slot_id=*/2, "that", t3);
  ASSERT_EQ(captures_.size(), 4u);
  CompleteCapture(3);

  cache_->OnWordTimeUpdated(/*slot_id=*/2, "that", t2_later);
  ASSERT_EQ(captures_.size(), 5u);

  for (uint64_t slot = 3; slot <= 5; ++slot) {
    cache_->OnWordDetected(slot, "here", t3);
  }
  ASSERT_EQ(captures_.size(), 8u);
  // Retract slots 3..5 so slot 2 stays under the pending/completed caps while
  // keeping its preserved snapshot intact.
  for (uint64_t slot = 3; slot <= 5; ++slot) {
    cache_->OnWordRetracted(slot);
  }

  // Subsequent refinement to `t2` (still resolving to (140, 200)) must
  // compare against preserved (320, 200) and trigger a new re-capture.
  cache_->OnWordTimeUpdated(/*slot_id=*/2, "that", t2);
  ASSERT_EQ(captures_.size(), 9u);
  EXPECT_EQ(captures_[8].point, gfx::PointF(140, 200));
  CompleteCapture(8);

  snapshots = TakeSnapshotsSync();
  ASSERT_EQ(snapshots.size(), 1u);
  EXPECT_EQ(snapshots[0].point, gfx::PointF(140, 200));
}

}  // namespace
}  // namespace ttc
