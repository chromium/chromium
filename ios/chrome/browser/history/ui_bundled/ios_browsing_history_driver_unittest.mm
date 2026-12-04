// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/history/ui_bundled/ios_browsing_history_driver.h"

#import "components/history/core/browser/history_types.h"
#import "components/history/core/common/pref_names.h"
#import "components/previous_session_info/previous_session_info.h"
#import "components/previous_session_info/previous_session_info_private.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "ios/chrome/browser/crash_report/model/crash_helper.h"
#import "ios/chrome/browser/history/ui_bundled/ios_browsing_history_driver_delegate.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

NSString* const kPreviousSessionURL = @"https://previous.example.com/path";
NSString* const kCurrentSessionURL = @"https://current.example.com/path";

class FakeBrowsingHistoryDriverDelegate
    : public IOSBrowsingHistoryDriverDelegate {
 public:
  FakeBrowsingHistoryDriverDelegate() = default;
  ~FakeBrowsingHistoryDriverDelegate() override = default;

  // IOSBrowsingHistoryDriverDelegate:
  void HistoryQueryCompleted(
      const std::vector<history::BrowsingHistoryService::HistoryEntry>& results,
      const history::BrowsingHistoryService::QueryResultsInfo&
          query_results_info,
      base::OnceClosure continuation_closure) override {}

  void HistoryWasDeleted() override {}

  void ShowNoticeAboutOtherFormsOfBrowsingHistory(
      BOOL should_show_notice) override {}
};

class IOSBrowsingHistoryDriverTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    pref_service_.registry()->RegisterBooleanPref(
        prefs::kAllowDeletingBrowserHistory, true);
  }

  void TearDown() override {
    crash_helper::ClearPreviousSessionURL();
    [PreviousSessionInfo resetSharedInstanceForTesting];
    PlatformTest::TearDown();
  }

  // Sets both the previous-session and current-session URL in
  // PreviousSessionInfo.
  void SetPreviousSessionURLs() {
    PreviousSessionInfo* info = [PreviousSessionInfo sharedInstance];
    NSString* url_key = crash_helper::kPreviousSessionURLKey;
    info.reportParameters = @{url_key : kPreviousSessionURL};
    [info setReportParameterValue:kCurrentSessionURL forKey:url_key];
  }

  sync_preferences::TestingPrefServiceSyncable pref_service_;
  FakeBrowsingHistoryDriverDelegate delegate_;
};

// Tests that `AllowHistoryDeletions()` returns true when the
// `kAllowDeletingBrowserHistory` pref is enabled.
TEST_F(IOSBrowsingHistoryDriverTest, AllowHistoryDeletionsEnabled) {
  pref_service_.SetBoolean(prefs::kAllowDeletingBrowserHistory, true);
  IOSBrowsingHistoryDriver driver(&pref_service_, &delegate_);
  EXPECT_TRUE(driver.AllowHistoryDeletions());
}

// Tests that `AllowHistoryDeletions()` returns false when the
// `kAllowDeletingBrowserHistory` pref is disabled.
TEST_F(IOSBrowsingHistoryDriverTest, AllowHistoryDeletionsDisabled) {
  pref_service_.SetBoolean(prefs::kAllowDeletingBrowserHistory, false);
  IOSBrowsingHistoryDriver driver(&pref_service_, &delegate_);
  EXPECT_FALSE(driver.AllowHistoryDeletions());
}

// Tests that removing history visits clears the URL saved in
// PreviousSessionInfo, for both the current and the previous session.
TEST_F(IOSBrowsingHistoryDriverTest, OnRemoveVisitsClearsPreviousSessionURL) {
  SetPreviousSessionURLs();
  NSString* url_key = crash_helper::kPreviousSessionURLKey;
  PreviousSessionInfo* info = [PreviousSessionInfo sharedInstance];
  ASSERT_NSEQ(kCurrentSessionURL, [info reportParameterValueForKey:url_key]);

  IOSBrowsingHistoryDriver driver(&pref_service_, &delegate_);
  driver.OnRemoveVisits({history::ExpireHistoryArgs()});

  EXPECT_FALSE(info.reportParameters[url_key]);
  EXPECT_FALSE([info reportParameterValueForKey:url_key]);
}

// Tests that an empty visit removal keeps the URL saved in PreviousSessionInfo.
TEST_F(IOSBrowsingHistoryDriverTest,
       OnRemoveVisitsEmptyKeepsPreviousSessionURL) {
  SetPreviousSessionURLs();
  NSString* url_key = crash_helper::kPreviousSessionURLKey;
  PreviousSessionInfo* info = [PreviousSessionInfo sharedInstance];

  IOSBrowsingHistoryDriver driver(&pref_service_, &delegate_);
  driver.OnRemoveVisits({});

  EXPECT_NSEQ(kPreviousSessionURL, info.reportParameters[url_key]);
  EXPECT_NSEQ(kCurrentSessionURL, [info reportParameterValueForKey:url_key]);
}

}  // namespace
