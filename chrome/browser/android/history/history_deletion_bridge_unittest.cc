// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/history/history_deletion_bridge.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/time/time.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/history/core/browser/url_row.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/keyed_service/core/service_access_type.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/history/native_unit_test_support_jni/HistoryDeletionBridgeNativeUnitTestSupport_jni.h"

namespace {

using jni_zero::ScopedJavaGlobalRef;
using testing::ElementsAre;
using testing::UnorderedElementsAre;

std::unique_ptr<KeyedService> BuildNullHistoryService(
    content::BrowserContext*) {
  return nullptr;
}

class HistoryDeletionBridgeTest : public testing::Test {
 protected:
  void TearDown() override {
    DestroyBridge();
    history_service_ = nullptr;
    profile_.reset();
  }

  void InitBridge(bool with_history_service) {
    TestingProfile::Builder builder;
    if (with_history_service) {
      builder.AddTestingFactory(HistoryServiceFactory::GetInstance(),
                                HistoryServiceFactory::GetDefaultFactory());
    } else {
      builder.AddTestingFactory(HistoryServiceFactory::GetInstance(),
                                base::BindRepeating(&BuildNullHistoryService));
    }
    profile_ = builder.Build();
    history_service_ = HistoryServiceFactory::GetForProfile(
        profile_.get(), ServiceAccessType::IMPLICIT_ACCESS);

    JNIEnv* env = jni_zero::AttachCurrentThread();
    java_support_.Reset(HistoryDeletionBridgeNativeUnitTestSupportJni::New(
        env, profile_->GetJavaObject()));
    bridge_destroyed_ = false;
  }

  void DestroyBridge() {
    if (java_support_ && !bridge_destroyed_) {
      JNIEnv* env = jni_zero::AttachCurrentThread();
      java_support_->destroy(env);
      bridge_destroyed_ = true;
    }
  }

  void FlushHistory() {
    ASSERT_NE(history_service_, nullptr);
    for (int i = 0; i < 2; ++i) {
      base::RunLoop run_loop;
      history_service_->FlushForTest(run_loop.QuitClosure());
      run_loop.Run();
    }
  }

  int GetOnUrlsDeletedCount() const {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    return java_support_->getOnUrlsDeletedCount(env);
  }

  std::vector<std::string> GetLastDeletedUrls() const {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    return java_support_->getLastDeletedUrls(env);
  }

  bool GetLastIsTimeRangeValid() const {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    return java_support_->getLastIsTimeRangeValid(env);
  }

  bool GetLastIsTimeRangeForAllTime() const {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    return java_support_->getLastIsTimeRangeForAllTime(env);
  }

  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<history::HistoryService> history_service_ = nullptr;
  ScopedJavaGlobalRef<JHistoryDeletionBridgeNativeUnitTestSupport>
      java_support_;
  bool bridge_destroyed_ = false;
};

}  // namespace

TEST(HistoryDeletionBridge, TestSanitizeDeletionInfo) {
  history::DeletionInfo info = history::DeletionInfo::ForUrls(
      {history::URLResult(GURL("https://google.com/"), base::Time()),
       history::URLResult(GURL("https://google.com/foo"), base::Time()),
       history::URLResult(GURL("htt\\invalido\\gle.com"), base::Time()),
       history::URLResult(GURL(""), base::Time())},
      {});

  std::vector<GURL> expected = {GURL("https://google.com/"),
                                GURL("https://google.com/foo")};
  std::vector<history::URLRow> actual =
      HistoryDeletionBridge::SanitizeDeletionInfo(info).deleted_rows();
  EXPECT_EQ(expected.size(), actual.size());

  for (auto row : actual)
    EXPECT_TRUE(std::ranges::contains(expected, row.url()));
}

TEST(HistoryDeletionBridge, TestAllHistoryDeletion) {
  history::DeletionInfo info = history::DeletionInfo::ForAllHistory();
  history::DeletionInfo sanitized_info =
      HistoryDeletionBridge::SanitizeDeletionInfo(info);
  EXPECT_TRUE(sanitized_info.IsAllHistory());
}

TEST(HistoryDeletionBridge, TestTimeRangeDeletion) {
  base::Time now = base::Time::Now();
  history::DeletionTimeRange time_range(now - base::Days(2), now);
  history::DeletionInfo info(time_range,
                             /*is_from_expiration=*/false, /*deleted_rows=*/{},
                             /*favicon_urls=*/{},
                             /*restrict_urls=*/std::nullopt);
  history::DeletionInfo sanitized_info =
      HistoryDeletionBridge::SanitizeDeletionInfo(info);
  EXPECT_EQ(time_range.begin(), sanitized_info.time_range().begin());
  EXPECT_EQ(time_range.end(), sanitized_info.time_range().end());
}

TEST(HistoryDeletionBridge, SanitizeDeletionInfo_PreservesMetadataFields) {
  const base::Time now = base::Time::Now();
  const history::DeletionTimeRange time_range(now - base::Days(2), now);
  const std::set<GURL> favicon_urls = {GURL("https://example.com/favicon.ico")};
  const std::optional<std::set<GURL>> restrict_urls =
      std::set<GURL>{GURL("https://example.com/restricted")};
  const history::URLRows deleted_rows = {
      history::URLResult(GURL("https://example.com/valid"), base::Time()),
      history::URLResult(GURL("htt\\invalido\\gle.com"), base::Time())};

  history::DeletionInfo info(time_range, /*is_from_expiration=*/true,
                             deleted_rows, favicon_urls, restrict_urls);
  history::DeletionInfo sanitized_info =
      HistoryDeletionBridge::SanitizeDeletionInfo(info);

  EXPECT_EQ(time_range.begin(), sanitized_info.time_range().begin());
  EXPECT_EQ(time_range.end(), sanitized_info.time_range().end());
  EXPECT_TRUE(sanitized_info.is_from_expiration());
  EXPECT_EQ(favicon_urls, sanitized_info.favicon_urls());
  EXPECT_EQ(restrict_urls, sanitized_info.restrict_urls());
  ASSERT_EQ(1u, sanitized_info.deleted_rows().size());
  EXPECT_EQ(GURL("https://example.com/valid"),
            sanitized_info.deleted_rows()[0].url());
}

TEST(HistoryDeletionBridge, SanitizeDeletionInfo_DropsAllInvalidOrEmptyUrls) {
  history::DeletionInfo info = history::DeletionInfo::ForUrls(
      {history::URLResult(GURL(""), base::Time()),
       history::URLResult(GURL("htt\\invalido\\gle.com"), base::Time()),
       history::URLResult(GURL("not a valid url"), base::Time())},
      {});

  history::DeletionInfo sanitized_info =
      HistoryDeletionBridge::SanitizeDeletionInfo(info);
  EXPECT_TRUE(sanitized_info.deleted_rows().empty());
}

TEST_F(HistoryDeletionBridgeTest, NullHistoryService_ConstructAndDestroy) {
  InitBridge(/*with_history_service=*/false);
  ASSERT_EQ(history_service_, nullptr);
  EXPECT_EQ(0, GetOnUrlsDeletedCount());

  DestroyBridge();
  EXPECT_EQ(0, GetOnUrlsDeletedCount());
}

TEST_F(HistoryDeletionBridgeTest,
       Destroy_DetachesObserverBeforeHistoryServiceShutdown) {
  InitBridge(/*with_history_service=*/true);
  ASSERT_NE(history_service_, nullptr);

  const GURL kUrl("https://example.com/before-destroy");
  history_service_->AddPage(kUrl, base::Time::Now(), history::SOURCE_BROWSED);
  FlushHistory();

  DestroyBridge();

  // Subsequent deletions and HistoryService shutdown must not notify or touch
  // the destroyed bridge.
  history_service_->DeleteURLs({kUrl});
  FlushHistory();
  history_service_ = nullptr;
  profile_.reset();

  EXPECT_EQ(0, GetOnUrlsDeletedCount());
}

TEST_F(HistoryDeletionBridgeTest,
       HistoryServiceBeingDeleted_DetachesObserverBeforeDestroy) {
  InitBridge(/*with_history_service=*/true);
  ASSERT_NE(history_service_, nullptr);

  // Shut down HistoryService while the bridge is still alive, exercising
  // HistoryServiceBeingDeleted() before Destroy() to guard against UAF on
  // teardown.
  history_service_ = nullptr;
  profile_.reset();

  DestroyBridge();
}

TEST_F(HistoryDeletionBridgeTest,
       OnHistoryDeletions_ForwardsUrlDeletionToJava) {
  InitBridge(/*with_history_service=*/true);
  ASSERT_NE(history_service_, nullptr);

  const GURL kUrl1("https://example.com/one");
  const GURL kUrl2("https://example.com/two");
  const base::Time now = base::Time::Now();
  history_service_->AddPage(kUrl1, now, history::SOURCE_BROWSED);
  history_service_->AddPage(kUrl2, now + base::Seconds(1),
                            history::SOURCE_BROWSED);
  FlushHistory();

  history_service_->DeleteURLs({kUrl1, kUrl2});
  FlushHistory();

  EXPECT_EQ(1, GetOnUrlsDeletedCount());
  EXPECT_THAT(GetLastDeletedUrls(),
              UnorderedElementsAre("https://example.com/one",
                                   "https://example.com/two"));
  EXPECT_FALSE(GetLastIsTimeRangeValid());
  EXPECT_FALSE(GetLastIsTimeRangeForAllTime());
}

TEST_F(HistoryDeletionBridgeTest,
       OnHistoryDeletions_ForwardsAllTimeDeletionToJava) {
  InitBridge(/*with_history_service=*/true);
  ASSERT_NE(history_service_, nullptr);

  const GURL kUrl("https://example.com/all-time");
  history_service_->AddPage(kUrl, base::Time::Now(), history::SOURCE_BROWSED);
  FlushHistory();

  base::CancelableTaskTracker tracker;
  history_service_->ExpireHistoryBetween(
      /*restrict_urls=*/{}, /*restrict_app_id=*/std::nullopt,
      /*begin_time=*/base::Time(), /*end_time=*/base::Time::Max(),
      /*user_initiated=*/true, base::DoNothing(), &tracker);
  FlushHistory();

  EXPECT_EQ(1, GetOnUrlsDeletedCount());
  EXPECT_TRUE(GetLastDeletedUrls().empty());
  EXPECT_TRUE(GetLastIsTimeRangeValid());
  EXPECT_TRUE(GetLastIsTimeRangeForAllTime());
}

TEST_F(HistoryDeletionBridgeTest,
       OnHistoryDeletions_SanitizesInvalidAndEmptyUrlsBeforeForwarding) {
  // Use a null HistoryService so the Java support's own native bridge does not
  // observe any service events; OnHistoryDeletions() is invoked directly below
  // on a second native peer pointing at the same Java HistoryDeletionBridge.
  InitBridge(/*with_history_service=*/false);

  JNIEnv* env = jni_zero::AttachCurrentThread();
  auto* bridge =
      new HistoryDeletionBridge(java_support_->getBridge(env), profile_.get());

  const base::Time now = base::Time::Now();
  const history::DeletionTimeRange time_range(now - base::Hours(1), now);
  history::DeletionInfo info(
      time_range, /*is_from_expiration=*/false,
      {history::URLResult(GURL("https://example.com/valid"), now),
       history::URLResult(GURL("htt\\invalido\\gle.com"), now),
       history::URLResult(GURL(""), now)},
      /*favicon_urls=*/{}, /*restrict_urls=*/std::nullopt);

  bridge->OnHistoryDeletions(/*history_service=*/nullptr, info);
  bridge->Destroy();

  EXPECT_EQ(1, GetOnUrlsDeletedCount());
  EXPECT_THAT(GetLastDeletedUrls(), ElementsAre("https://example.com/valid"));
  EXPECT_TRUE(GetLastIsTimeRangeValid());
  EXPECT_FALSE(GetLastIsTimeRangeForAllTime());
}
