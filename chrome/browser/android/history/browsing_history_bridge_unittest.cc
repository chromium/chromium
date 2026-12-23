// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/history/browsing_history_bridge.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/android/callback_android.h"
#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/history/web_history_service_factory.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/critical_actions/core/browser/critical_action_types.h"
#include "components/critical_actions/core/browser/features.h"
#include "components/history/core/browser/features.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/history/core/common/pref_names.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/history/native_unit_test_support_jni/BrowsingHistoryBridgeNativeUnitTestSupport_jni.h"

namespace {

using jni_zero::ScopedJavaGlobalRef;
using testing::ElementsAre;
using testing::UnorderedElementsAre;

struct JavaHistoryItem {
  GURL url;
  std::u16string domain;
  std::u16string title;
  std::optional<std::string> app_id;
  int64_t most_recent_timestamp_ms = 0;
  std::map<GURL, std::vector<int64_t>> all_timestamps;
  bool is_actor_visit = false;
};

struct QueryParams {
  std::u16string query;
  std::optional<std::string> app_id;
  std::optional<std::string> hostname_suffix;
  std::vector<std::string> client_ids;
  bool include_user_visits = true;
  bool include_actor_visits = false;
  int64_t begin_time_ms = 0;
  int64_t end_time_ms = 0;
};

// Mirrors kMaxQueryCount in browsing_history_bridge.cc.
constexpr size_t kMaxQueryCount = 150;

int64_t ToWindowsEpochMicros(base::Time time) {
  return time.ToDeltaSinceWindowsEpoch().InMicroseconds();
}

base::Time YesterdayNoon() {
  return base::Time::Now().LocalMidnight() - base::Days(1) + base::Hours(12);
}

std::unique_ptr<KeyedService> BuildNullService(content::BrowserContext*) {
  return nullptr;
}

class BrowsingHistoryBridgeTest : public testing::Test {
 protected:
  void TearDown() override {
    if (java_support_) {
      JNIEnv* env = jni_zero::AttachCurrentThread();
      java_support_->destroy(env);
      java_support_.Reset();
    }
    history_service_ = nullptr;
    bridge_profile_.reset();
  }

  // Builds a `TestingProfile` with a local SQLite-backed `HistoryService` and
  // null sync/web-history services, then constructs a real Java
  // `BrowsingHistoryBridge` (and its native peer) via
  // `BrowsingHistoryBridgeNativeUnitTestSupport`.
  // Any `feature_list_` overrides must be initialized before calling this.
  void InitBridge() {
    TestingProfile::Builder builder;
    builder.AddTestingFactory(HistoryServiceFactory::GetInstance(),
                              HistoryServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(DeviceInfoSyncServiceFactory::GetInstance(),
                              base::BindRepeating(&BuildNullService));
    builder.AddTestingFactory(WebHistoryServiceFactory::GetInstance(),
                              base::BindRepeating(&BuildNullService));
    bridge_profile_ = builder.Build();
    history_service_ = HistoryServiceFactory::GetForProfile(
        bridge_profile_.get(), ServiceAccessType::EXPLICIT_ACCESS);
    ASSERT_TRUE(history_service_);

    JNIEnv* env = jni_zero::AttachCurrentThread();
    java_support_.Reset(BrowsingHistoryBridgeNativeUnitTestSupportJni::New(
        env, bridge_profile_->GetJavaObject()));
  }

  void FlushHistory() {
    // Two backend round trips drain both the initial HistoryService request
    // and any follow-up task posted on the UI reply (e.g. QueryComplete).
    for (int i = 0; i < 2; ++i) {
      base::RunLoop run_loop;
      history_service_->FlushForTest(run_loop.QuitClosure());
      run_loop.Run();
    }
  }

  void AddVisit(const GURL& url,
                base::Time time,
                const std::u16string& title,
                std::optional<std::string> app_id = std::nullopt,
                history::VisitSource source = history::SOURCE_BROWSED) {
    history::HistoryAddPageArgs args;
    args.url = url;
    args.time = time;
    args.title = title;
    args.app_id = std::move(app_id);
    args.visit_source = source;
    history_service_->AddPage(std::move(args));
  }

  void AddNumberedVisits(const std::string& prefix, int count) {
    const base::Time base_time = YesterdayNoon() - base::Hours(6);
    for (int i = 0; i < count; ++i) {
      AddVisit(
          GURL(base::StringPrintf("https://%s%d.example.com/", prefix.c_str(),
                                  i)),
          base_time + base::Minutes(i),
          base::UTF8ToUTF16(base::StringPrintf("%s %d", prefix.c_str(), i)));
    }
  }

  std::vector<JavaHistoryItem> ReadHistoryItems(JNIEnv* env) {
    int count = java_support_->getResultCount(env);
    std::vector<JavaHistoryItem> items;
    items.reserve(count);
    for (int i = 0; i < count; ++i) {
      JavaHistoryItem item;
      item.url = java_support_->getUrl(env, i);
      item.domain = java_support_->getDomain(env, i);
      item.title = java_support_->getTitle(env, i);
      item.app_id = java_support_->getAppId(env, i);
      item.most_recent_timestamp_ms = java_support_->getTimestamp(env, i);
      item.is_actor_visit = java_support_->isActorVisit(env, i);
      std::vector<GURL> timestamp_urls =
          java_support_->getTimestampUrls(env, i);
      for (const GURL& ts_url : timestamp_urls) {
        item.all_timestamps.emplace(
            ts_url, java_support_->getTimestampsForUrl(env, i, ts_url));
      }
      items.push_back(std::move(item));
    }
    return items;
  }

  std::vector<JavaHistoryItem> QueryHistory(const QueryParams& params = {}) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    java_support_->queryHistory(
        env, params.query, params.app_id, params.hostname_suffix,
        params.client_ids, params.include_user_visits,
        params.include_actor_visits, params.begin_time_ms, params.end_time_ms);
    FlushHistory();
    return ReadHistoryItems(env);
  }

  std::vector<JavaHistoryItem> QueryHistoryContinuation() {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    java_support_->queryHistoryContinuation(env);
    FlushHistory();
    return ReadHistoryItems(env);
  }

  void MarkItemForRemoval(const GURL& url,
                          const std::map<GURL, int64_t>& all_timestamps) {
    std::vector<GURL> entry_urls;
    std::vector<int64_t> entry_timestamps;
    entry_urls.reserve(all_timestamps.size());
    entry_timestamps.reserve(all_timestamps.size());
    for (const auto& [entry_url, timestamp] : all_timestamps) {
      entry_urls.push_back(entry_url);
      entry_timestamps.push_back(timestamp);
    }
    JNIEnv* env = jni_zero::AttachCurrentThread();
    Java_BrowsingHistoryBridgeNativeUnitTestSupport_markItemForRemoval(
        env, java_support_, url, entry_urls, entry_timestamps);
  }

  void RemoveItems() {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    Java_BrowsingHistoryBridgeNativeUnitTestSupport_removeItems(env,
                                                                java_support_);
    FlushHistory();
  }

  void QueryApps() {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    Java_BrowsingHistoryBridgeNativeUnitTestSupport_queryApps(env,
                                                              java_support_);
    FlushHistory();
  }

  int GetQueryCompleteCount() {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    return java_support_->getQueryCompleteCount(env);
  }

  bool HasMorePotentialMatches() {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    return java_support_->hasMorePotentialMatches(env);
  }

  int GetHistoryDeletedCount() {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    return Java_BrowsingHistoryBridgeNativeUnitTestSupport_getHistoryDeletedCount(
        env, java_support_);
  }

  bool HasOtherFormsOfBrowsingDataCalled() {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    return Java_BrowsingHistoryBridgeNativeUnitTestSupport_hasOtherFormsOfBrowsingDataCalled(
        env, java_support_);
  }

  bool GetLastHasOtherForms() {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    return Java_BrowsingHistoryBridgeNativeUnitTestSupport_getLastHasOtherForms(
        env, java_support_);
  }

  std::optional<std::vector<std::string>> GetAppIds() {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    return Java_BrowsingHistoryBridgeNativeUnitTestSupport_getAppIds(
        env, java_support_);
  }

  int64_t GetLastVisitToHostBeforeRecentNavigations(const std::string& host) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    base::test::TestFuture<int64_t> future;
    Java_BrowsingHistoryBridgeNativeUnitTestSupport_getLastVisitToHostBeforeRecentNavigations(
        env, java_support_, host,
        base::android::ToJniCallback<JLong>(future.GetCallback()));
    return future.Get();
  }

  critical_actions::OpenConversationResult OpenCriticalActionConversation(
      const std::string& critical_action_id) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    base::test::TestFuture<int32_t> future;
    Java_BrowsingHistoryBridgeNativeUnitTestSupport_openCriticalActionConversation(
        env, java_support_, critical_action_id,
        base::android::ToJniCallback<JInteger>(future.GetCallback()));
    return static_cast<critical_actions::OpenConversationResult>(future.Get());
  }

  // Declared first so it outlives `task_environment_`, `bridge_profile_`, and
  // `java_support_` during teardown.
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  std::unique_ptr<TestingProfile> bridge_profile_;
  raw_ptr<history::HistoryService> history_service_ = nullptr;
  ScopedJavaGlobalRef<JBrowsingHistoryBridgeNativeUnitTestSupport>
      java_support_;
};

TEST_F(BrowsingHistoryBridgeTest,
       GetPageTitleForUrl_ReturnsStoredHistoryTitleAndEmptyForUnvisitedUrl) {
  // Setup.
  auto* history_service = static_cast<history::HistoryService*>(
      HistoryServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          &profile_, HistoryServiceFactory::GetDefaultFactory()));
  ASSERT_TRUE(history_service);

  const GURL kVisitedUrl("https://espn.com");
  const GURL kUnvisitedUrl("https://unvisited.example.com");
  history_service->AddPage(kVisitedUrl, base::Time::Now(),
                           history::SOURCE_BROWSED);
  history_service->SetPageTitle(kVisitedUrl, u"ESPN - Serving Sports Fans");

  // Act.
  base::test::TestFuture<std::string> stored_future;
  BrowsingHistoryBridge::GetPageTitleForUrl(
      &profile_, kVisitedUrl, stored_future.GetCallback<const std::string&>());

  base::test::TestFuture<std::string> unvisited_future;
  BrowsingHistoryBridge::GetPageTitleForUrl(
      &profile_, kUnvisitedUrl,
      unvisited_future.GetCallback<const std::string&>());

  // Verify.
  EXPECT_EQ("ESPN - Serving Sports Fans", stored_future.Get());
  EXPECT_EQ("", unvisited_future.Get());
}

TEST_F(BrowsingHistoryBridgeTest,
       GetPageTitleForUrl_ReturnsEmptyForNullProfileOrInvalidUrl) {
  // Act & Verify: null profile returns empty string immediately.
  base::test::TestFuture<std::string> null_profile_future;
  BrowsingHistoryBridge::GetPageTitleForUrl(
      /*profile=*/nullptr, GURL("https://example.com"),
      null_profile_future.GetCallback<const std::string&>());
  EXPECT_EQ("", null_profile_future.Get());

  // Act & Verify: invalid GURL returns empty string immediately.
  base::test::TestFuture<std::string> invalid_url_future;
  BrowsingHistoryBridge::GetPageTitleForUrl(
      &profile_, GURL("not a valid url"),
      invalid_url_future.GetCallback<const std::string&>());
  EXPECT_EQ("", invalid_url_future.Get());
}

TEST_F(BrowsingHistoryBridgeTest,
       GetPageTitleForUrl_IsolatesTitlesAcrossProfiles) {
  // Setup two distinct profiles with independent HistoryService instances.
  TestingProfile second_profile;
  auto* history_service_one = static_cast<history::HistoryService*>(
      HistoryServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          &profile_, HistoryServiceFactory::GetDefaultFactory()));
  auto* history_service_two = static_cast<history::HistoryService*>(
      HistoryServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          &second_profile, HistoryServiceFactory::GetDefaultFactory()));
  ASSERT_TRUE(history_service_one);
  ASSERT_TRUE(history_service_two);
  ASSERT_NE(history_service_one, history_service_two);

  const GURL kProfileOneOnlyUrl("https://profile1.example.com");
  const GURL kProfileTwoOnlyUrl("https://profile2.example.com");
  const GURL kSharedUrl("https://shared.example.com");
  const base::Time kVisitTime = base::Time::Now();

  history_service_one->AddPage(kProfileOneOnlyUrl, kVisitTime,
                               history::SOURCE_BROWSED);
  history_service_one->SetPageTitle(kProfileOneOnlyUrl, u"Profile One Only");
  history_service_one->AddPage(kSharedUrl, kVisitTime, history::SOURCE_BROWSED);
  history_service_one->SetPageTitle(kSharedUrl, u"Profile One Title");

  history_service_two->AddPage(kProfileTwoOnlyUrl, kVisitTime,
                               history::SOURCE_BROWSED);
  history_service_two->SetPageTitle(kProfileTwoOnlyUrl, u"Profile Two Only");
  history_service_two->AddPage(kSharedUrl, kVisitTime, history::SOURCE_BROWSED);
  history_service_two->SetPageTitle(kSharedUrl, u"Profile Two Title");

  // Act.
  base::test::TestFuture<std::string> profile_one_only_in_one;
  BrowsingHistoryBridge::GetPageTitleForUrl(
      &profile_, kProfileOneOnlyUrl,
      profile_one_only_in_one.GetCallback<const std::string&>());

  base::test::TestFuture<std::string> profile_one_only_in_two;
  BrowsingHistoryBridge::GetPageTitleForUrl(
      &second_profile, kProfileOneOnlyUrl,
      profile_one_only_in_two.GetCallback<const std::string&>());

  base::test::TestFuture<std::string> profile_two_only_in_one;
  BrowsingHistoryBridge::GetPageTitleForUrl(
      &profile_, kProfileTwoOnlyUrl,
      profile_two_only_in_one.GetCallback<const std::string&>());

  base::test::TestFuture<std::string> profile_two_only_in_two;
  BrowsingHistoryBridge::GetPageTitleForUrl(
      &second_profile, kProfileTwoOnlyUrl,
      profile_two_only_in_two.GetCallback<const std::string&>());

  base::test::TestFuture<std::string> shared_in_one;
  BrowsingHistoryBridge::GetPageTitleForUrl(
      &profile_, kSharedUrl, shared_in_one.GetCallback<const std::string&>());

  base::test::TestFuture<std::string> shared_in_two;
  BrowsingHistoryBridge::GetPageTitleForUrl(
      &second_profile, kSharedUrl,
      shared_in_two.GetCallback<const std::string&>());

  // Verify.
  EXPECT_EQ("Profile One Only", profile_one_only_in_one.Get());
  EXPECT_EQ("", profile_one_only_in_two.Get());
  EXPECT_EQ("", profile_two_only_in_one.Get());
  EXPECT_EQ("Profile Two Only", profile_two_only_in_two.Get());
  EXPECT_EQ("Profile One Title", shared_in_one.Get());
  EXPECT_EQ("Profile Two Title", shared_in_two.Get());
}

TEST_F(BrowsingHistoryBridgeTest,
       GetPageTitleForUrl_ReturnsEmptyWhenHistoryServiceIsNull) {
  base::test::TestFuture<std::string> future;
  BrowsingHistoryBridge::GetPageTitleForUrl(
      &profile_, GURL("https://example.com"),
      future.GetCallback<const std::string&>());
  EXPECT_EQ("", future.Get());
}

TEST_F(BrowsingHistoryBridgeTest, QueryHistory_FiltersByQueryText) {
  ASSERT_NO_FATAL_FAILURE(InitBridge());
  const base::Time base_time = YesterdayNoon();
  const GURL kMatchingUrl("https://news.example.com/chromium");
  const GURL kOtherUrl("https://other.example.com/recipes");

  AddVisit(kMatchingUrl, base_time, u"Chromium Release Notes");
  AddVisit(kOtherUrl, base_time + base::Minutes(1), u"Sourdough Bread Recipe");
  FlushHistory();

  std::vector<JavaHistoryItem> items = QueryHistory({.query = u"Chromium"});
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0].url, kMatchingUrl);
  EXPECT_EQ(items[0].title, u"Chromium Release Notes");
}

TEST_F(BrowsingHistoryBridgeTest, QueryHistory_FiltersByAppId) {
  ASSERT_NO_FATAL_FAILURE(InitBridge());
  const base::Time base_time = YesterdayNoon();
  const GURL kAppUrl("https://app.example.com/one");
  const GURL kOtherAppUrl("https://app.example.com/two");
  const GURL kChromeUrl("https://chrome.example.com/three");

  AddVisit(kAppUrl, base_time, u"App One", "com.example.app");
  AddVisit(kOtherAppUrl, base_time + base::Minutes(1), u"App Two",
           "com.other.app");
  AddVisit(kChromeUrl, base_time + base::Minutes(2), u"Chrome Page",
           std::nullopt);
  FlushHistory();

  std::vector<JavaHistoryItem> items =
      QueryHistory({.app_id = "com.example.app"});
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0].url, kAppUrl);
  EXPECT_EQ(items[0].app_id, "com.example.app");
}

TEST_F(BrowsingHistoryBridgeTest, QueryHistory_FiltersByHostnameSuffix) {
  ASSERT_NO_FATAL_FAILURE(InitBridge());
  const base::Time base_time = YesterdayNoon();
  const GURL kMatchingUrl("https://news.example.com/a");
  const GURL kOtherUrl("https://other.org/b");

  AddVisit(kMatchingUrl, base_time, u"News");
  AddVisit(kOtherUrl, base_time + base::Minutes(1), u"Other");
  FlushHistory();

  std::vector<JavaHistoryItem> items =
      QueryHistory({.hostname_suffix = "example.com"});
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0].url, kMatchingUrl);
}

TEST_F(BrowsingHistoryBridgeTest, QueryHistory_FiltersByClientIds) {
  ASSERT_NO_FATAL_FAILURE(InitBridge());
  const base::Time base_time = YesterdayNoon();
  const GURL kLocalUrl("https://local.example.com/page");

  AddVisit(kLocalUrl, base_time, u"Local Visit");
  FlushHistory();

  std::vector<JavaHistoryItem> unfiltered = QueryHistory();
  ASSERT_EQ(unfiltered.size(), 1u);
  EXPECT_EQ(unfiltered[0].url, kLocalUrl);

  std::vector<JavaHistoryItem> remote_only =
      QueryHistory({.client_ids = {"remote-device-guid"}});
  EXPECT_TRUE(remote_only.empty());

  std::vector<JavaHistoryItem> local_guid = QueryHistory({.client_ids = {""}});
  ASSERT_EQ(local_guid.size(), 1u);
  EXPECT_EQ(local_guid[0].url, kLocalUrl);
}

TEST_F(BrowsingHistoryBridgeTest, QueryHistory_FiltersUserAndActorVisits) {
  ASSERT_NO_FATAL_FAILURE(InitBridge());
  const base::Time base_time = YesterdayNoon();
  const GURL kUserUrl("https://user.example.com/page");
  const GURL kActorUrl("https://actor.example.com/page");

  AddVisit(kUserUrl, base_time, u"User Visit", std::nullopt,
           history::SOURCE_BROWSED);
  AddVisit(kActorUrl, base_time + base::Minutes(1), u"Actor Visit",
           std::nullopt, history::SOURCE_ACTOR);
  FlushHistory();

  std::vector<JavaHistoryItem> user_only = QueryHistory(
      {.include_user_visits = true, .include_actor_visits = false});
  ASSERT_EQ(user_only.size(), 1u);
  EXPECT_EQ(user_only[0].url, kUserUrl);
  EXPECT_FALSE(user_only[0].is_actor_visit);

  std::vector<JavaHistoryItem> actor_only = QueryHistory(
      {.include_user_visits = false, .include_actor_visits = true});
  ASSERT_EQ(actor_only.size(), 1u);
  EXPECT_EQ(actor_only[0].url, kActorUrl);
  EXPECT_TRUE(actor_only[0].is_actor_visit);

  std::vector<JavaHistoryItem> both =
      QueryHistory({.include_user_visits = true, .include_actor_visits = true});
  ASSERT_EQ(both.size(), 2u);
  EXPECT_EQ(both[0].url, kActorUrl);
  EXPECT_TRUE(both[0].is_actor_visit);
  EXPECT_EQ(both[1].url, kUserUrl);
  EXPECT_FALSE(both[1].is_actor_visit);
}

TEST_F(BrowsingHistoryBridgeTest, QueryHistory_ZeroTimeBoundsAreUnbounded) {
  ASSERT_NO_FATAL_FAILURE(InitBridge());
  const base::Time t1 = YesterdayNoon() - base::Hours(2);
  const base::Time t2 = t1 + base::Hours(1);
  const base::Time t3 = t2 + base::Hours(1);
  const GURL kUrl1("https://bounds.example.com/1");
  const GURL kUrl2("https://bounds.example.com/2");
  const GURL kUrl3("https://bounds.example.com/3");

  AddVisit(kUrl1, t1, u"First");
  AddVisit(kUrl2, t2, u"Second");
  AddVisit(kUrl3, t3, u"Third");
  FlushHistory();

  // Zero bounds mean unbounded.
  std::vector<JavaHistoryItem> all_items =
      QueryHistory({.begin_time_ms = 0, .end_time_ms = 0});
  ASSERT_EQ(all_items.size(), 3u);
}

TEST_F(BrowsingHistoryBridgeTest,
       QueryHistory_TimeBoundsBeginInclusiveEndExclusive) {
  ASSERT_NO_FATAL_FAILURE(InitBridge());
  const base::Time t1 = YesterdayNoon() - base::Hours(2);
  const base::Time t2 = t1 + base::Hours(1);
  const base::Time t3 = t2 + base::Hours(1);
  const GURL kUrl1("https://bounds.example.com/1");
  const GURL kUrl2("https://bounds.example.com/2");
  const GURL kUrl3("https://bounds.example.com/3");

  AddVisit(kUrl1, t1, u"First");
  AddVisit(kUrl2, t2, u"Second");
  AddVisit(kUrl3, t3, u"Third");
  FlushHistory();

  // begin_time is inclusive and end_time is exclusive.
  std::vector<JavaHistoryItem> bounded =
      QueryHistory({.begin_time_ms = t1.InMillisecondsSinceUnixEpoch(),
                    .end_time_ms = t3.InMillisecondsSinceUnixEpoch()});
  ASSERT_EQ(bounded.size(), 2u);
  EXPECT_EQ(bounded[0].url, kUrl2);
  EXPECT_EQ(bounded[1].url, kUrl1);
}

TEST_F(BrowsingHistoryBridgeTest,
       QueryHistoryContinuation_NoOpWithoutStoredContinuation) {
  ASSERT_NO_FATAL_FAILURE(InitBridge());

  EXPECT_TRUE(QueryHistoryContinuation().empty());
  EXPECT_EQ(GetQueryCompleteCount(), 0);
}

TEST_F(BrowsingHistoryBridgeTest,
       QueryHistoryContinuation_PaginatesBeyondMaxQueryCount) {
  ASSERT_NO_FATAL_FAILURE(InitBridge());
  constexpr int kTotalVisits = kMaxQueryCount + 5;
  AddNumberedVisits("page", kTotalVisits);
  FlushHistory();

  std::vector<JavaHistoryItem> first_page = QueryHistory();
  EXPECT_EQ(first_page.size(), kMaxQueryCount);
  EXPECT_TRUE(HasMorePotentialMatches());

  std::vector<JavaHistoryItem> second_page = QueryHistoryContinuation();
  EXPECT_EQ(second_page.size(), 5u);
  EXPECT_FALSE(HasMorePotentialMatches());
}

TEST_F(BrowsingHistoryBridgeTest,
       QueryHistory_SupersedingQueryResetsContinuation) {
  ASSERT_NO_FATAL_FAILURE(InitBridge());
  constexpr int kTotalVisits = kMaxQueryCount + 5;
  AddNumberedVisits("site", kTotalVisits);
  history_service_->SetPageTitle(GURL("https://site0.example.com/"),
                                 u"UniqueNeedleTitle");
  FlushHistory();

  std::vector<JavaHistoryItem> first_page = QueryHistory();
  ASSERT_EQ(first_page.size(), kMaxQueryCount);
  ASSERT_TRUE(HasMorePotentialMatches());

  std::vector<JavaHistoryItem> needle_results =
      QueryHistory({.query = u"UniqueNeedleTitle"});
  ASSERT_EQ(needle_results.size(), 1u);
  EXPECT_FALSE(HasMorePotentialMatches());

  // Continuing after the superseding query must not return the remaining 5
  // items from the superseded 155-visit query.
  EXPECT_TRUE(QueryHistoryContinuation().empty());
  EXPECT_FALSE(HasMorePotentialMatches());
}

TEST_F(BrowsingHistoryBridgeTest,
       OnQueryComplete_FormatsIdnDomainAndFileScheme) {
  ASSERT_NO_FATAL_FAILURE(InitBridge());
  const base::Time base_time = YesterdayNoon();
  const GURL kIdnUrl("https://xn--bcher-kva.example/");
  const GURL kFileUrl("file:///sdcard/doc.html");

  AddVisit(kIdnUrl, base_time, u"IDN Page");
  AddVisit(kFileUrl, base_time + base::Minutes(1), u"Local File");
  FlushHistory();

  std::vector<JavaHistoryItem> items = QueryHistory();
  ASSERT_EQ(items.size(), 2u);
  EXPECT_EQ(items[0].url, kFileUrl);
  EXPECT_EQ(items[0].domain, u"file:");
  EXPECT_EQ(items[1].url, kIdnUrl);
  EXPECT_EQ(items[1].domain, u"bücher.example");
}

TEST_F(BrowsingHistoryBridgeTest,
       OnQueryComplete_GroupingEnabledMergesSimilarVisits) {
  feature_list_.InitAndEnableFeature(
      history::kBrowsingHistorySimilarVisitsGrouping);
  ASSERT_NO_FATAL_FAILURE(InitBridge());

  const base::Time t1 = YesterdayNoon();
  const base::Time t2 = t1 + base::Minutes(5);
  const GURL kUrlA("https://example.com/a");
  const GURL kUrlB("https://example.com/b");

  AddVisit(kUrlA, t1, u"Shared Title");
  AddVisit(kUrlB, t2, u"Shared Title");
  FlushHistory();

  std::vector<JavaHistoryItem> items = QueryHistory();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0].most_recent_timestamp_ms,
            t2.InMillisecondsSinceUnixEpoch());
  ASSERT_EQ(items[0].all_timestamps.size(), 2u);
  EXPECT_THAT(items[0].all_timestamps.at(kUrlA),
              ElementsAre(ToWindowsEpochMicros(t1)));
  EXPECT_THAT(items[0].all_timestamps.at(kUrlB),
              ElementsAre(ToWindowsEpochMicros(t2)));
}

TEST_F(BrowsingHistoryBridgeTest,
       OnQueryComplete_GroupingDisabledKeepsUrlsSeparate) {
  feature_list_.InitAndDisableFeature(
      history::kBrowsingHistorySimilarVisitsGrouping);
  ASSERT_NO_FATAL_FAILURE(InitBridge());

  const base::Time t1 = YesterdayNoon();
  const base::Time t2 = t1 + base::Minutes(5);
  const base::Time t3 = t2 + base::Minutes(5);
  const GURL kUrlA("https://example.com/a");
  const GURL kUrlB("https://example.com/b");

  AddVisit(kUrlA, t1, u"Shared Title");
  AddVisit(kUrlA, t2, u"Shared Title");
  AddVisit(kUrlB, t3, u"Shared Title");
  FlushHistory();

  std::vector<JavaHistoryItem> items = QueryHistory();
  ASSERT_EQ(items.size(), 2u);

  EXPECT_EQ(items[0].url, kUrlB);
  EXPECT_EQ(items[0].most_recent_timestamp_ms,
            t3.InMillisecondsSinceUnixEpoch());
  ASSERT_EQ(items[0].all_timestamps.size(), 1u);
  EXPECT_THAT(items[0].all_timestamps.at(kUrlB),
              ElementsAre(ToWindowsEpochMicros(t3)));

  EXPECT_EQ(items[1].url, kUrlA);
  EXPECT_EQ(items[1].most_recent_timestamp_ms,
            t2.InMillisecondsSinceUnixEpoch());
  ASSERT_EQ(items[1].all_timestamps.size(), 1u);
  EXPECT_THAT(items[1].all_timestamps.at(kUrlA),
              ElementsAre(ToWindowsEpochMicros(t1), ToWindowsEpochMicros(t2)));
}

TEST_F(BrowsingHistoryBridgeTest,
       MarkItemForRemoval_GroupingEnabledDeletesAllMappedUrls) {
  feature_list_.InitAndEnableFeature(
      history::kBrowsingHistorySimilarVisitsGrouping);
  ASSERT_NO_FATAL_FAILURE(InitBridge());

  const base::Time t1 = YesterdayNoon();
  const base::Time t2 = t1 + base::Minutes(5);
  const base::Time t3 = t2 + base::Minutes(5);
  const GURL kUrl1("https://remove.example.com/1");
  const GURL kUrl2("https://remove.example.com/2");
  const GURL kUrl3("https://remove.example.com/3");

  AddVisit(kUrl1, t1, u"One");
  AddVisit(kUrl2, t2, u"Two");
  FlushHistory();

  MarkItemForRemoval(kUrl1, {{kUrl1, ToWindowsEpochMicros(t1)},
                             {kUrl2, ToWindowsEpochMicros(t2)}});
  RemoveItems();
  EXPECT_TRUE(QueryHistory().empty());
  EXPECT_EQ(GetHistoryDeletedCount(), 0);

  // Verify OnRemoveVisitsComplete() reset Java mRemovingItems so a follow-up
  // removal succeeds instead of returning early.
  AddVisit(kUrl3, t3, u"Three");
  FlushHistory();
  MarkItemForRemoval(kUrl3, {{kUrl3, ToWindowsEpochMicros(t3)}});
  RemoveItems();
  EXPECT_TRUE(QueryHistory().empty());
  EXPECT_EQ(GetHistoryDeletedCount(), 0);
}

TEST_F(BrowsingHistoryBridgeTest,
       MarkItemForRemoval_GroupingDisabledDeletesOnlyPrimaryUrl) {
  feature_list_.InitAndDisableFeature(
      history::kBrowsingHistorySimilarVisitsGrouping);
  ASSERT_NO_FATAL_FAILURE(InitBridge());

  const base::Time t1 = YesterdayNoon();
  const base::Time t2 = t1 + base::Minutes(5);
  const GURL kUrl1("https://remove.example.com/1");
  const GURL kUrl2("https://remove.example.com/2");

  AddVisit(kUrl1, t1, u"One");
  AddVisit(kUrl2, t2, u"Two");
  FlushHistory();

  // Map containing both URLs deletes only primary kUrl1 when grouping is off.
  MarkItemForRemoval(kUrl1, {{kUrl1, ToWindowsEpochMicros(t1)},
                             {kUrl2, ToWindowsEpochMicros(t2)}});
  RemoveItems();
  EXPECT_EQ(GetHistoryDeletedCount(), 0);

  std::vector<JavaHistoryItem> remaining = QueryHistory();
  ASSERT_EQ(remaining.size(), 1u);
  EXPECT_EQ(remaining[0].url, kUrl2);
}

TEST_F(BrowsingHistoryBridgeTest, RemoveItems_ClearsMarkedItemsAfterRemoval) {
  ASSERT_NO_FATAL_FAILURE(InitBridge());
  const base::Time t1 = YesterdayNoon();
  const GURL kUrl("https://clear.example.com/page");

  AddVisit(kUrl, t1, u"Clearable");
  FlushHistory();

  MarkItemForRemoval(kUrl, {{kUrl, ToWindowsEpochMicros(t1)}});
  RemoveItems();
  ASSERT_TRUE(QueryHistory().empty());
  EXPECT_EQ(GetHistoryDeletedCount(), 0);

  // Re-add at the same timestamp and call RemoveItems() without re-marking.
  AddVisit(kUrl, t1, u"Clearable");
  FlushHistory();
  RemoveItems();

  std::vector<JavaHistoryItem> items = QueryHistory();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0].url, kUrl);

  // Mark and remove the remaining item to verify the earlier RemoveItems() did
  // not pass vacuously due to mRemovingItems staying true.
  MarkItemForRemoval(kUrl, {{kUrl, ToWindowsEpochMicros(t1)}});
  RemoveItems();
  EXPECT_TRUE(QueryHistory().empty());
  EXPECT_EQ(GetHistoryDeletedCount(), 0);
}

TEST_F(BrowsingHistoryBridgeTest,
       RemoveItems_DeletionsDisallowed_KeepsItemAndResetsRemoving) {
  ASSERT_NO_FATAL_FAILURE(InitBridge());
  const base::Time t1 = YesterdayNoon();
  const GURL kUrl("https://protected.example.com/page");

  AddVisit(kUrl, t1, u"Protected");
  FlushHistory();

  bridge_profile_->GetPrefs()->SetBoolean(prefs::kAllowDeletingBrowserHistory,
                                          false);
  MarkItemForRemoval(kUrl, {{kUrl, ToWindowsEpochMicros(t1)}});
  RemoveItems();

  std::vector<JavaHistoryItem> items = QueryHistory();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0].url, kUrl);

  // Re-enabling deletions proves OnRemoveVisitsFailed() reset Java
  // mRemovingItems so a subsequent removal proceeds.
  bridge_profile_->GetPrefs()->SetBoolean(prefs::kAllowDeletingBrowserHistory,
                                          true);
  MarkItemForRemoval(kUrl, {{kUrl, ToWindowsEpochMicros(t1)}});
  RemoveItems();
  EXPECT_TRUE(QueryHistory().empty());
  EXPECT_EQ(GetHistoryDeletedCount(), 0);
}

TEST_F(BrowsingHistoryBridgeTest,
       HistoryDeleted_NotifiesObserverOnExternalDeletion) {
  ASSERT_NO_FATAL_FAILURE(InitBridge());
  const base::Time t1 = YesterdayNoon();
  const GURL kUrl("https://deleted.example.com/page");

  AddVisit(kUrl, t1, u"External Delete");
  FlushHistory();

  history_service_->DeleteURLs({kUrl});
  FlushHistory();

  EXPECT_EQ(GetHistoryDeletedCount(), 1);
}

TEST_F(BrowsingHistoryBridgeTest,
       HasOtherFormsOfBrowsingHistory_ReportsFalseWithoutWebHistory) {
  ASSERT_NO_FATAL_FAILURE(InitBridge());
  const base::Time t1 = YesterdayNoon();
  AddVisit(GURL("https://forms.example.com/page"), t1, u"Forms");
  FlushHistory();

  QueryHistory();
  EXPECT_TRUE(HasOtherFormsOfBrowsingDataCalled());
  EXPECT_FALSE(GetLastHasOtherForms());
}

TEST_F(BrowsingHistoryBridgeTest,
       GetAllAppIds_ReturnsDistinctAppIdsToObserver) {
  ASSERT_NO_FATAL_FAILURE(InitBridge());
  const base::Time t1 = YesterdayNoon();
  AddVisit(GURL("https://a.example.com/1"), t1, u"One", "app.one");
  AddVisit(GURL("https://b.example.com/2"), t1 + base::Minutes(1), u"Two",
           "app.two");
  FlushHistory();

  EXPECT_FALSE(GetAppIds().has_value());

  QueryApps();

  std::optional<std::vector<std::string>> app_ids = GetAppIds();
  ASSERT_TRUE(app_ids.has_value());
  EXPECT_THAT(*app_ids, UnorderedElementsAre("app.one", "app.two"));
}

TEST_F(BrowsingHistoryBridgeTest,
       GetLastVisitToHostBeforeRecentNavigations_ReturnsOlderVisitTimestamp) {
  ASSERT_NO_FATAL_FAILURE(InitBridge());
  // Truncate to whole milliseconds to match Java's ms-precision return value.
  const base::Time older_visit = base::Time::FromMillisecondsSinceUnixEpoch(
      (base::Time::Now() - base::Minutes(10)).InMillisecondsSinceUnixEpoch());
  const base::Time recent_visit = base::Time::FromMillisecondsSinceUnixEpoch(
      (base::Time::Now() - base::Seconds(10)).InMillisecondsSinceUnixEpoch());
  AddVisit(GURL("https://host.example/older"), older_visit, u"Older Visit");
  AddVisit(GURL("https://host.example/recent"), recent_visit, u"Recent Visit");
  FlushHistory();

  EXPECT_EQ(GetLastVisitToHostBeforeRecentNavigations("host.example"),
            older_visit.InMillisecondsSinceUnixEpoch());
}

TEST_F(BrowsingHistoryBridgeTest,
       OpenCriticalActionConversation_EmptyId_ReturnsInvalidActionEntry) {
  ASSERT_NO_FATAL_FAILURE(InitBridge());
  EXPECT_EQ(OpenCriticalActionConversation(""),
            critical_actions::OpenConversationResult::kErrorInvalidActionEntry);
}

TEST_F(BrowsingHistoryBridgeTest,
       OpenCriticalActionConversation_NoService_ReturnsInternalError) {
  feature_list_.InitAndDisableFeature(
      critical_actions::features::kCriticalActionHistory);
  ASSERT_NO_FATAL_FAILURE(InitBridge());
  EXPECT_EQ(OpenCriticalActionConversation("action-123"),
            critical_actions::OpenConversationResult::kErrorInternal);
}

}  // namespace

DEFINE_JNI(BrowsingHistoryBridgeNativeUnitTestSupport)
