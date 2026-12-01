// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/performance_manager/persistence/site_data/site_data_cache_service.h"

#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "chrome/browser/performance_manager/persistence/site_data/unittest_utils.h"
#include "chrome/test/base/testing_profile.h"
#include "components/performance_manager/performance_manager_impl.h"
#include "components/performance_manager/persistence/site_data/leveldb_site_data_store.h"
#include "components/performance_manager/persistence/site_data/site_data_cache_impl.h"
#include "content/public/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace performance_manager {

namespace {

// Mock version of a SiteDataCacheImpl.
class LenientMockSiteDataCacheImpl : public SiteDataCacheImpl {
 public:
  LenientMockSiteDataCacheImpl() = default;
  ~LenientMockSiteDataCacheImpl() override = default;

  MOCK_METHOD(void,
              ClearSiteDataForOrigins,
              (const std::vector<url::Origin>&),
              (override));
  MOCK_METHOD(void, ClearAllSiteData, (), (override));
};
using MockSiteDataCache = ::testing::StrictMock<LenientMockSiteDataCacheImpl>;

}  // namespace

class SiteDataCacheServiceTest : public testing::TestWithPerformanceManager {
 public:
  SiteDataCacheServiceTest() = default;
  ~SiteDataCacheServiceTest() override = default;

  void SetUp() override {
    testing::TestWithPerformanceManager::SetUp();
    profile_ = std::make_unique<TestingProfile>();
    use_in_memory_db_for_testing_ =
        LevelDBSiteDataStore::UseInMemoryDBForTesting();
  }

  void TearDown() override {
    use_in_memory_db_for_testing_.RunAndReset();
    profile_.reset();
    testing::TestWithPerformanceManager::TearDown();
  }

  TestingProfile* profile() { return profile_.get(); }

  // Replace the SiteDataCache owned by `service` with a mock one.
  MockSiteDataCache* SetUpMockCache(SiteDataCacheService& service) {
    auto mock_cache = std::make_unique<MockSiteDataCache>();
    MockSiteDataCache* mock_cache_raw = mock_cache.get();
    service.SetCacheForTesting(std::move(mock_cache));
    return mock_cache_raw;
  }

 private:
  std::unique_ptr<TestingProfile> profile_;
  base::ScopedClosureRunner use_in_memory_db_for_testing_;
};

TEST_F(SiteDataCacheServiceTest, IsDataCacheRecordingForTesting) {
  SiteDataCacheService service(profile());
  service.WaitUntilCacheInitializedForTesting();
  EXPECT_TRUE(service.IsDataCacheRecordingForTesting());

  SiteDataCacheService off_record_service(
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true));
  EXPECT_FALSE(off_record_service.IsDataCacheRecordingForTesting());
}

// Verify that an origin is removed from the data cache (in memory and on disk)
// when there are no more references to it in the history, after the history is
// partially cleared.
TEST_F(SiteDataCacheServiceTest, OnURLsDeleted_Partial_OriginNotReferenced) {
  const auto kOrigin1 = url::Origin::Create(GURL("http://www.a.com"));
  const auto kOrigin2 = url::Origin::Create(GURL("http://www.b.com"));
  history::URLRows urls_to_delete = {history::URLRow(kOrigin1.GetURL()),
                                     history::URLRow(kOrigin2.GetURL())};
  history::DeletionInfo deletion_info =
      history::DeletionInfo::ForUrls(urls_to_delete, std::set<GURL>());
  deletion_info.set_deleted_urls_origin_map({
      {kOrigin1.GetURL(), {0, base::Time::Now()}},
      {kOrigin2.GetURL(), {0, base::Time::Now()}},
  });

  SiteDataCacheService service(profile());
  service.WaitUntilCacheInitializedForTesting();

  auto* mock_cache_raw = SetUpMockCache(service);
  EXPECT_CALL(*mock_cache_raw, ClearSiteDataForOrigins(
                                   ::testing::ElementsAre(kOrigin1, kOrigin2)));
  service.OnHistoryDeletions(nullptr, deletion_info);
}

// Verify that an origin is *not* removed from the data cache (in memory and on
// disk) when there remain references to it in the history, after the history is
// partially cleared.
TEST_F(SiteDataCacheServiceTest, OnURLsDeleted_Partial_OriginStillReferenced) {
  const auto kOrigin1 = url::Origin::Create(GURL("http://www.a.com"));
  const auto kOrigin2 = url::Origin::Create(GURL("http://www.b.com"));
  history::URLRows urls_to_delete = {history::URLRow(kOrigin1.GetURL()),
                                     history::URLRow(kOrigin2.GetURL())};
  history::DeletionInfo deletion_info =
      history::DeletionInfo::ForUrls(urls_to_delete, std::set<GURL>());
  deletion_info.set_deleted_urls_origin_map({
      {kOrigin1.GetURL(), {0, base::Time::Now()}},
      {kOrigin2.GetURL(), {3, base::Time::Now()}},
  });

  SiteDataCacheService service(profile());
  service.WaitUntilCacheInitializedForTesting();

  auto* mock_cache_raw = SetUpMockCache(service);
  // |kOrigin2| shouldn't be removed as there's still some references to it
  // in the history.
  EXPECT_CALL(*mock_cache_raw,
              ClearSiteDataForOrigins(::testing::ElementsAre(kOrigin1)));
  service.OnHistoryDeletions(nullptr, deletion_info);
}

// Verify that origins are removed from the data cache (in memory and on disk)
// when the history is completely cleared.
TEST_F(SiteDataCacheServiceTest, OnURLsDeleted_Full) {
  SiteDataCacheService service(profile());
  service.WaitUntilCacheInitializedForTesting();

  auto* mock_cache_raw = SetUpMockCache(service);
  EXPECT_CALL(*mock_cache_raw, ClearAllSiteData());
  service.OnHistoryDeletions(nullptr, history::DeletionInfo::ForAllHistory());
}

}  // namespace performance_manager
