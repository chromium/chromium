// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_device_info/device_info_prefs.h"

#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_clock.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/prefs/testing_pref_service.h"
#include "components/sync/base/features.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace syncer {
namespace {

using base::test::ScopedFeatureList;

class DeviceInfoPrefsTest : public testing::Test {
 protected:
  DeviceInfoPrefsTest() : device_info_prefs_(&pref_service_, &clock_) {
    DeviceInfoPrefs::RegisterProfilePrefs(pref_service_.registry());
  }
  ~DeviceInfoPrefsTest() override = default;

  DeviceInfoPrefs device_info_prefs_;
  base::SimpleTestClock clock_;
  TestingPrefServiceSimple pref_service_;
};

// Verifies that local cache GUIDs expire after 10 days when
// `kSyncCrossDevice14DayExpiry` is disabled.
TEST_F(DeviceInfoPrefsTest, ShouldGarbageCollectExpiredCacheGuids) {
  ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kSyncCrossDevice14DayExpiry);
  const base::TimeDelta kMaxDaysLocalCacheGuidsStored = base::Days(10);

  device_info_prefs_.AddLocalCacheGuid("guid1");
  clock_.Advance(kMaxDaysLocalCacheGuidsStored - base::Minutes(1));
  device_info_prefs_.AddLocalCacheGuid("guid2");

  // First garbage collection immediately before taking effect, hence a no-op.
  device_info_prefs_.GarbageCollectExpiredCacheGuids();
  EXPECT_TRUE(device_info_prefs_.IsRecentLocalCacheGuid("guid1"));
  EXPECT_TRUE(device_info_prefs_.IsRecentLocalCacheGuid("guid2"));

  // Advancing one day causes the first GUID to be garbage-collected.
  clock_.Advance(base::Days(1));
  device_info_prefs_.GarbageCollectExpiredCacheGuids();
  EXPECT_FALSE(device_info_prefs_.IsRecentLocalCacheGuid("guid1"));
  EXPECT_TRUE(device_info_prefs_.IsRecentLocalCacheGuid("guid2"));
}

// Verifies that local cache GUIDs are retained through the exact 14-day
// boundary and evicted once past 14 days when `kSyncCrossDevice14DayExpiry` is
// enabled.
TEST_F(DeviceInfoPrefsTest,
       ShouldGarbageCollectExpiredCacheGuidsWithUnifiedExpiry) {
  ScopedFeatureList feature_list{kSyncCrossDevice14DayExpiry};

  device_info_prefs_.AddLocalCacheGuid("guid1");
  clock_.Advance(base::Days(11));
  device_info_prefs_.AddLocalCacheGuid("guid2");

  // At 11 days, "guid1" exceeds the 10-day default but is still retained under
  // the 14-day threshold.
  device_info_prefs_.GarbageCollectExpiredCacheGuids();
  EXPECT_TRUE(device_info_prefs_.IsRecentLocalCacheGuid("guid1"));
  EXPECT_TRUE(device_info_prefs_.IsRecentLocalCacheGuid("guid2"));

  // At the exact 14-day boundary, "guid1" is still retained (`<` comparison).
  clock_.Advance(base::Days(3));
  device_info_prefs_.GarbageCollectExpiredCacheGuids();
  EXPECT_TRUE(device_info_prefs_.IsRecentLocalCacheGuid("guid1"));
  EXPECT_TRUE(device_info_prefs_.IsRecentLocalCacheGuid("guid2"));

  // Advancing 1 second past 14 days causes "guid1" to expire while "guid2"
  // (3 days + 1 second old) remains.
  clock_.Advance(base::Seconds(1));
  device_info_prefs_.GarbageCollectExpiredCacheGuids();
  EXPECT_FALSE(device_info_prefs_.IsRecentLocalCacheGuid("guid1"));
  EXPECT_TRUE(device_info_prefs_.IsRecentLocalCacheGuid("guid2"));
}

// Regression test for crbug.com/1029673.
TEST_F(DeviceInfoPrefsTest, ShouldCleanUpCorruptEntriesUponGarbageCollection) {
  const char kDeviceInfoRecentGUIDsWithTimestamps[] =
      "sync.local_device_guids_with_timestamp";

  // Add one valid entry for sanity-checking (should not be deleted).
  device_info_prefs_.AddLocalCacheGuid("guid1");

  // Manipulate the preference directly to add a corrupt entry to the list,
  // which is a string instead of a dictionary.
  ScopedListPrefUpdate cache_guids_update(&pref_service_,
                                          kDeviceInfoRecentGUIDsWithTimestamps);
  base::ListValue& update_list = cache_guids_update.Get();
  update_list.Append(base::Value("corrupt_string_entry"));

  // Add another corrupt entry: in this case the entry is a dictionary, but it
  // contains no timestamp.
  update_list.Append(base::DictValue{});

  // The end result is the list contains three entries among which one is valid.
  ASSERT_EQ(3u,
            pref_service_.GetList(kDeviceInfoRecentGUIDsWithTimestamps).size());
  ASSERT_TRUE(device_info_prefs_.IsRecentLocalCacheGuid("guid1"));

  // Garbage collection should clean up the corrupt entries.
  device_info_prefs_.GarbageCollectExpiredCacheGuids();
  ASSERT_TRUE(device_info_prefs_.IsRecentLocalCacheGuid("guid1"));

  // |guid1| should be the only entry in the list.
  EXPECT_EQ(1u,
            pref_service_.GetList(kDeviceInfoRecentGUIDsWithTimestamps).size());
}

TEST_F(DeviceInfoPrefsTest, ShouldTruncateAfterMaximumNumberOfGuids) {
  const int kMaxLocalCacheGuidsStored = 30;

  device_info_prefs_.AddLocalCacheGuid("orig_guid");

  // Fill up exactly the maximum number, without triggering a truncation.
  for (int i = 0; i < kMaxLocalCacheGuidsStored - 1; i++) {
    device_info_prefs_.AddLocalCacheGuid(base::StringPrintf("guid%d", i));
  }

  EXPECT_TRUE(device_info_prefs_.IsRecentLocalCacheGuid("orig_guid"));

  // Adding one more should truncate exactly one.
  device_info_prefs_.AddLocalCacheGuid("newest_guid");
  EXPECT_FALSE(device_info_prefs_.IsRecentLocalCacheGuid("orig_guid"));
  EXPECT_TRUE(device_info_prefs_.IsRecentLocalCacheGuid("newest_guid"));
  EXPECT_TRUE(device_info_prefs_.IsRecentLocalCacheGuid("guid1"));
}

}  // namespace

}  // namespace syncer
