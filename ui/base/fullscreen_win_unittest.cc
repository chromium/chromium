// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/fullscreen_win.h"

#include <windows.h>

#include <shellapi.h>

#include "base/auto_reset.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/win/iat_patch_function.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ui {
namespace {

class FullscreenWinTest : public testing::Test {
 protected:
  void SetUp() override {
    // The fullscreen helper calls Win32 directly and has no test override.
    // It is linked into this executable, so patch the executable's imports
    // to control API results and elapsed time without using the real desktop.
    HMODULE module = ::GetModuleHandleW(nullptr);
    ASSERT_NE(nullptr, module);
    ASSERT_EQ(static_cast<DWORD>(NO_ERROR),
              shell_query_patch_.PatchFromModule(
                  module, "shell32.dll", "SHQueryUserNotificationState",
                  reinterpret_cast<void*>(&FakeQueryNotificationState)));
    ASSERT_EQ(static_cast<DWORD>(NO_ERROR),
              foreground_patch_.PatchFromModule(
                  module, "user32.dll", "GetForegroundWindow",
                  reinterpret_cast<void*>(&FakeGetForegroundWindow)));
  }

  int ExpectedSamples(int count) const {
    // Microsecond histograms omit clients with low-resolution clocks.
    return base::TimeTicks::IsHighResolution() ? count : 0;
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};

  // Return values and call count for the fake Shell query.
  HRESULT query_result_ = S_OK;
  QUERY_USER_NOTIFICATION_STATE notification_state_ =
      QUNS_ACCEPTS_NOTIFICATIONS;
  int query_count_ = 0;

  // Time to advance inside each fake Windows API call.
  base::TimeDelta query_duration_;
  base::TimeDelta foreground_window_duration_;

 private:
  static HRESULT WINAPI
  FakeQueryNotificationState(QUERY_USER_NOTIFICATION_STATE* state) {
    ++current_test_->query_count_;
    current_test_->task_environment_.AdvanceClock(
        current_test_->query_duration_);
    *state = current_test_->notification_state_;
    return current_test_->query_result_;
  }

  static HWND WINAPI FakeGetForegroundWindow() {
    // Simulate time in the other fullscreen checks. It must not be included
    // in the Shell query's duration histogram.
    current_test_->task_environment_.AdvanceClock(
        current_test_->foreground_window_duration_);
    // Report no foreground window instead of inspecting the real desktop
    // or attaching to another process's console.
    return nullptr;
  }

  inline static FullscreenWinTest* current_test_ = nullptr;
  base::AutoReset<FullscreenWinTest*> reset_current_test_{&current_test_, this};
  base::win::IATPatchFunction shell_query_patch_;
  base::win::IATPatchFunction foreground_patch_;
};

TEST_F(FullscreenWinTest, RecordsShellTimeWithoutWindowCheckTime) {
  base::HistogramTester histograms;
  query_duration_ = base::Microseconds(250);
  foreground_window_duration_ = base::Milliseconds(50);

  // Check the histogram's timing boundary, not the fake APIs' performance.
  EXPECT_FALSE(IsFullScreenMode());
  histograms.ExpectBucketCount("Notifications.Fullscreen.ShellQueryDuration",
                               query_duration_.InMicroseconds(),
                               ExpectedSamples(1));

  query_duration_ = base::Seconds(7);
  notification_state_ = QUNS_PRESENTATION_MODE;
  EXPECT_TRUE(IsFullScreenMode());
  EXPECT_EQ(2, query_count_);
  histograms.ExpectBucketCount("Notifications.Fullscreen.ShellQueryDuration",
                               query_duration_.InMicroseconds(),
                               ExpectedSamples(1));
  histograms.ExpectTotalCount("Notifications.Fullscreen.ShellQueryDuration",
                              ExpectedSamples(2));
}

TEST_F(FullscreenWinTest, RecordsFailedShellQueries) {
  base::HistogramTester histograms;
  query_result_ = E_FAIL;
  notification_state_ = QUNS_PRESENTATION_MODE;
  query_duration_ = base::Microseconds(250);

  EXPECT_FALSE(IsFullScreenMode());
  EXPECT_EQ(1, query_count_);
  histograms.ExpectUniqueSample("Notifications.Fullscreen.ShellQueryDuration",
                                query_duration_.InMicroseconds(),
                                ExpectedSamples(1));
}

}  // namespace
}  // namespace ui
