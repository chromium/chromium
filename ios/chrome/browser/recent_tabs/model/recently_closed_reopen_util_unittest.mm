// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/recent_tabs/model/recently_closed_reopen_util.h"

#import "base/test/task_environment.h"
#import "base/time/time.h"
#import "components/prefs/pref_registry_simple.h"
#import "components/prefs/testing_pref_service.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "testing/platform_test.h"

class RecentlyClosedReopenUtilTest : public PlatformTest {
 protected:
  RecentlyClosedReopenUtilTest() {
    prefs_.registry()->RegisterTimePref(prefs::kIosRecentlyClosedLastReopenTime,
                                        base::Time());
  }

  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingPrefServiceSimple prefs_;
};

// Tests that recording a reopen writes the current time to prefs and
// overwrites previous values.
TEST_F(RecentlyClosedReopenUtilTest, RecordStoresCurrentTime) {
  RecordRecentlyClosedTabReopen(&prefs_);
  EXPECT_EQ(prefs_.GetTime(prefs::kIosRecentlyClosedLastReopenTime),
            base::Time::Now());

  task_environment_.FastForwardBy(base::Seconds(5));
  RecordRecentlyClosedTabReopen(&prefs_);
  EXPECT_EQ(prefs_.GetTime(prefs::kIosRecentlyClosedLastReopenTime),
            base::Time::Now());
}
