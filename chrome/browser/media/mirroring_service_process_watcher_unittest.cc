// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/media/mirroring_service_process_watcher.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/process/process.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "content/public/browser/service_process_host.h"
#include "content/public/browser/service_process_info.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace mirroring {

namespace {

constexpr base::TimeDelta kKillDelay =
    MirroringServiceProcessWatcher::kServiceProcessKillDelay;
constexpr base::TimeDelta kEpsilon = base::Milliseconds(1);
constexpr content::ServiceProcessId kProcessId(42);

class MirroringServiceProcessWatcherTest : public testing::Test {
 protected:
  // Creates a watcher, as if the Mirroring Service were launched with it.
  void StartWatching() {
    auto watcher = std::make_unique<MirroringServiceProcessWatcher>(
        base::BindLambdaForTesting([this](content::ServiceProcessId id) {
          EXPECT_FALSE(killed_process_id_);
          killed_process_id_ = id;
        }));
    watcher->Watch(options_);
    watcher_ = std::move(watcher);
  }

  // Hands the watcher off, as when the session stops or the host is
  // destroyed.
  void StopSession() {
    MirroringServiceProcessWatcher::OnSessionStopped(std::move(watcher_));
  }

  // The notifications below are sent the same way content sends them: through
  // the WeakPtr and process callback given in `options_`.
  void Launch() {
    ASSERT_TRUE(options_.observer);
    options_.observer->OnServiceProcessLaunched(Info());
    std::move(options_.process_callback).Run(base::Process());
  }
  void AbandonLaunch() { options_.process_callback.Reset(); }
  void TerminateNormally() {
    ASSERT_TRUE(options_.observer);
    options_.observer->OnServiceProcessTerminatedNormally(Info());
  }
  void Crash() {
    ASSERT_TRUE(options_.observer);
    options_.observer->OnServiceProcessCrashed(Info());
  }

  // Whether the watcher has been freed.
  bool IsWatcherGone() const { return !watcher_ && !options_.observer; }

  static content::ServiceProcessInfo Info() {
    return content::ServiceProcessInfo("mirroring.mojom.MirroringService",
                                       std::nullopt, kProcessId,
                                       base::Process());
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  content::ServiceProcessHost::Options options_;
  std::unique_ptr<MirroringServiceProcessWatcher> watcher_;
  std::optional<content::ServiceProcessId> killed_process_id_;
};

}  // namespace

TEST_F(MirroringServiceProcessWatcherTest, ProcessThatExitsIsNotKilled) {
  StartWatching();
  Launch();
  StopSession();
  task_environment_.FastForwardBy(kKillDelay - kEpsilon);
  TerminateNormally();

  task_environment_.FastForwardBy(kKillDelay * 2);
  EXPECT_FALSE(killed_process_id_);
  EXPECT_TRUE(IsWatcherGone());
}

TEST_F(MirroringServiceProcessWatcherTest, ProcessThatCrashesIsNotKilled) {
  StartWatching();
  Launch();
  StopSession();
  Crash();

  task_environment_.FastForwardBy(kKillDelay * 2);
  EXPECT_FALSE(killed_process_id_);
  EXPECT_TRUE(IsWatcherGone());
}

// If the process already exited, stopping the session frees the watcher right
// away instead of scheduling a check.
TEST_F(MirroringServiceProcessWatcherTest, ExitBeforeStopFreesWatcherAtOnce) {
  StartWatching();
  Launch();
  TerminateNormally();
  StopSession();

  EXPECT_TRUE(IsWatcherGone());
  EXPECT_EQ(task_environment_.GetPendingMainThreadTaskCount(), 0u);
  EXPECT_FALSE(killed_process_id_);
}

TEST_F(MirroringServiceProcessWatcherTest, ProcessThatKeepsRunningIsKilled) {
  StartWatching();
  Launch();
  StopSession();

  task_environment_.FastForwardBy(kKillDelay - kEpsilon);
  EXPECT_FALSE(killed_process_id_);
  task_environment_.FastForwardBy(kEpsilon);
  EXPECT_EQ(killed_process_id_, kProcessId);
  EXPECT_TRUE(IsWatcherGone());
  EXPECT_EQ(task_environment_.GetPendingMainThreadTaskCount(), 0u);
}

// The delay counts from when the session stops, not from the launch, if the
// process has been running for a while.
TEST_F(MirroringServiceProcessWatcherTest, DelayCountsFromSessionStop) {
  StartWatching();
  Launch();
  task_environment_.FastForwardBy(kKillDelay * 3);
  StopSession();

  task_environment_.FastForwardBy(kKillDelay - kEpsilon);
  EXPECT_FALSE(killed_process_id_);
  task_environment_.FastForwardBy(kEpsilon);
  EXPECT_EQ(killed_process_id_, kProcessId);
}

// The process may still be launching when the session stops. It gets the full
// delay once it launches.
TEST_F(MirroringServiceProcessWatcherTest,
       ProcessThatLaunchesAfterStopIsKilledAfterFullDelay) {
  StartWatching();
  StopSession();
  task_environment_.FastForwardBy(kKillDelay * 2 + kKillDelay / 2);
  EXPECT_FALSE(killed_process_id_);

  Launch();
  task_environment_.FastForwardBy(kKillDelay - kEpsilon);
  EXPECT_FALSE(killed_process_id_);
  task_environment_.FastForwardBy(kEpsilon);
  EXPECT_EQ(killed_process_id_, kProcessId);
  EXPECT_TRUE(IsWatcherGone());
}

TEST_F(MirroringServiceProcessWatcherTest, AbandonedLaunchFreesWatcher) {
  StartWatching();
  StopSession();
  task_environment_.FastForwardBy(kKillDelay * 2);
  AbandonLaunch();

  task_environment_.FastForwardBy(kKillDelay);
  EXPECT_FALSE(killed_process_id_);
  EXPECT_TRUE(IsWatcherGone());
  EXPECT_EQ(task_environment_.GetPendingMainThreadTaskCount(), 0u);
}

// Once handed off, the watcher keeps working without its owner, such as after
// the host is destroyed.
TEST_F(MirroringServiceProcessWatcherTest, WatcherOutlivesItsOwner) {
  StartWatching();
  Launch();
  StopSession();
  ASSERT_FALSE(watcher_);
  EXPECT_TRUE(options_.observer);

  task_environment_.FastForwardBy(kKillDelay);
  EXPECT_EQ(killed_process_id_, kProcessId);
  EXPECT_FALSE(options_.observer);
}

}  // namespace mirroring
