// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/history/browsing_history_bridge.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "base/android/scoped_java_ref.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/history/web_history_service_factory.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/keyed_service/core/service_access_type.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/default_conversions.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/history/native_unit_test_support_jni/BrowsingHistoryBridgeNativeUnitTestSupport_jni.h"

namespace {

using base::android::ScopedJavaGlobalRef;

struct JavaHistoryItem {
  GURL url;
  std::u16string title;
  std::optional<std::string> app_id;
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
      JNIEnv* env = base::android::AttachCurrentThread();
      Java_BrowsingHistoryBridgeNativeUnitTestSupport_destroy(env,
                                                              java_support_);
      java_support_.Reset();
    }
    history_service_ = nullptr;
    bridge_profile_.reset();
  }

  // Builds a `TestingProfile` with a local SQLite-backed `HistoryService` and
  // null sync/web-history services, then constructs a real Java
  // `BrowsingHistoryBridge` (and its native peer) via
  // `BrowsingHistoryBridgeNativeUnitTestSupport`.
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

    JNIEnv* env = base::android::AttachCurrentThread();
    java_support_.Reset(
        Java_BrowsingHistoryBridgeNativeUnitTestSupport_Constructor(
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

  std::vector<JavaHistoryItem> ReadHistoryItems(JNIEnv* env) {
    int count = Java_BrowsingHistoryBridgeNativeUnitTestSupport_getResultCount(
        env, java_support_);
    std::vector<JavaHistoryItem> items;
    items.reserve(count);
    for (int i = 0; i < count; ++i) {
      JavaHistoryItem item;
      item.url = Java_BrowsingHistoryBridgeNativeUnitTestSupport_getUrl(
          env, java_support_, i);
      item.title = Java_BrowsingHistoryBridgeNativeUnitTestSupport_getTitle(
          env, java_support_, i);
      item.app_id = Java_BrowsingHistoryBridgeNativeUnitTestSupport_getAppId(
          env, java_support_, i);
      item.is_actor_visit =
          Java_BrowsingHistoryBridgeNativeUnitTestSupport_isActorVisit(
              env, java_support_, i);
      items.push_back(std::move(item));
    }
    return items;
  }

  std::vector<JavaHistoryItem> QueryHistory(const QueryParams& params = {}) {
    JNIEnv* env = base::android::AttachCurrentThread();
    Java_BrowsingHistoryBridgeNativeUnitTestSupport_queryHistory(
        env, java_support_, params.query, params.app_id, params.hostname_suffix,
        params.client_ids, params.include_user_visits,
        params.include_actor_visits, params.begin_time_ms, params.end_time_ms);
    FlushHistory();
    return ReadHistoryItems(env);
  }

  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  std::unique_ptr<TestingProfile> bridge_profile_;
  raw_ptr<history::HistoryService> history_service_ = nullptr;
  ScopedJavaGlobalRef<jobject> java_support_;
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

}  // namespace

DEFINE_JNI(BrowsingHistoryBridgeNativeUnitTestSupport)
