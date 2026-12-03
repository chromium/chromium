// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/aw_content_browser_client.h"

#include <memory>
#include <vector>

#include "android_webview/browser/aw_feature_list_creator.h"
#include "android_webview/common/aw_features.h"
#include "base/android/yield_to_looper_checker.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "content/public/test/browser_task_environment.h"
#include "net/base/features.h"
#include "net/dns/public/insecure_dns_mode.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace android_webview {

namespace {

using ::testing::InSequence;
using StrictMockTask =
    testing::StrictMock<base::MockCallback<base::RepeatingCallback<void()>>>;
using base::android::YieldToLooperChecker;

class TestAwContentBrowserClient : public AwContentBrowserClient {
 public:
  explicit TestAwContentBrowserClient(AwFeatureListCreator* creator)
      : AwContentBrowserClient(creator) {}

  MOCK_METHOD(bool,
              AreThirdPartyCookiesGenerallyAllowed,
              (content::BrowserContext*, content::WebContents*),
              (override));
};

class AwContentBrowserClientTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  std::unique_ptr<AwFeatureListCreator> feature_list_creator_{
      std::make_unique<AwFeatureListCreator>()};
  TestAwContentBrowserClient client_{feature_list_creator_.get()};
  scoped_refptr<base::SequencedTaskRunner> task_runner_ =
      base::ThreadPool::CreateSequencedTaskRunner({});
};

TEST_F(AwContentBrowserClientTest, ClientTaskNotRunBeforeStartupComplete) {
  StrictMockTask client_task;
  StrictMockTask loop_quitting_task;

  client_.PostAfterStartupTask(FROM_HERE, task_runner_, client_task.Get());

  // Run loop to confirm that client task is not executed.
  base::RunLoop run_loop;
  EXPECT_CALL(loop_quitting_task, Run)
      .WillOnce(base::test::RunOnceClosure(run_loop.QuitClosure()));
  task_runner_->PostTask(FROM_HERE, loop_quitting_task.Get());
  run_loop.Run();

  base::RunLoop task_run_loop;
  EXPECT_CALL(client_task, Run)
      .WillOnce(base::test::RunOnceClosure(task_run_loop.QuitClosure()));
  client_.OnStartupComplete();
  task_run_loop.Run();
}

TEST_F(AwContentBrowserClientTest, TaskRunAfterStartupComplete) {
  StrictMockTask task;

  client_.OnStartupComplete();

  base::RunLoop run_loop;
  EXPECT_CALL(task, Run).WillOnce(
      base::test::RunOnceClosure(run_loop.QuitClosure()));
  client_.PostAfterStartupTask(FROM_HERE, task_runner_, task.Get());

  run_loop.Run();
}

TEST_F(AwContentBrowserClientTest, MultipleTasksBeforeStartup) {
  StrictMockTask task1;
  StrictMockTask task2;
  StrictMockTask task3;

  base::RunLoop run_loop;
  auto setup_call_expectations = [&] {
    InSequence s;
    EXPECT_CALL(task1, Run);
    EXPECT_CALL(task2, Run);
    EXPECT_CALL(task3, Run)
        .WillOnce(base::test::RunOnceClosure(run_loop.QuitClosure()));
  };

  auto post_after_startup_tasks = [&] {
    client_.PostAfterStartupTask(FROM_HERE, task_runner_, task1.Get());
    client_.PostAfterStartupTask(FROM_HERE, task_runner_, task2.Get());
    client_.PostAfterStartupTask(FROM_HERE, task_runner_, task3.Get());
  };

  // AfterStartupTasks only running after startup is marked as complete.
  post_after_startup_tasks();
  setup_call_expectations();
  client_.OnStartupComplete();
  run_loop.Run();
}

TEST_F(AwContentBrowserClientTest,
       OnUiTaskRunnerReadyCallbackRunAfterStartupComplete) {
  StrictMockTask task;

  client_.OnUiTaskRunnerReady(task.Get());

  base::RunLoop run_loop;
  EXPECT_CALL(task, Run).WillOnce(
      base::test::RunOnceClosure(run_loop.QuitClosure()));

  client_.OnStartupComplete();

  run_loop.Run();
}

TEST_F(AwContentBrowserClientTest, StartupStatesSetCorrectly) {
  client_.OnUiTaskRunnerReady(base::DoNothing());
  EXPECT_TRUE(YieldToLooperChecker::GetInstance().ShouldYield());

  client_.OnStartupComplete();
  EXPECT_FALSE(YieldToLooperChecker::GetInstance().ShouldYield());
}

TEST_F(AwContentBrowserClientTest, IsFullCookieAccessAllowed) {
  GURL url("https://example.com");
  blink::StorageKey storage_key_without_nonce =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(url));
  blink::StorageKey storage_key_with_nonce = blink::StorageKey::CreateWithNonce(
      url::Origin::Create(url), base::UnguessableToken::Create());

  // By default, AreThirdPartyCookiesGenerallyAllowed returns true if third
  // party cookies are allowed, but we mock it here to isolate the test.
  EXPECT_CALL(client_,
              AreThirdPartyCookiesGenerallyAllowed(testing::_, testing::_))
      .WillRepeatedly(testing::Return(true));

  EXPECT_TRUE(client_.IsFullCookieAccessAllowed(nullptr, nullptr, url,
                                                storage_key_without_nonce,
                                                net::CookieSettingOverrides()));

  EXPECT_FALSE(client_.IsFullCookieAccessAllowed(
      nullptr, nullptr, url, storage_key_with_nonce,
      net::CookieSettingOverrides()));
}

TEST_F(AwContentBrowserClientTest, IsHandledURL) {
  EXPECT_TRUE(client_.IsHandledURL(GURL("https://example.com")));
  EXPECT_TRUE(client_.IsHandledURL(GURL("file:///etc/hosts")));
  EXPECT_TRUE(client_.IsHandledURL(GURL("file:///android_asset/test.html")));
  EXPECT_TRUE(client_.IsHandledURL(GURL("file:///android_res/raw/test.png")));
  EXPECT_FALSE(client_.IsHandledURL(GURL("custom-scheme://example")));
}

TEST_F(AwContentBrowserClientTest, GetInitialInsecureDnsModeDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kWebViewEnableDnsPlatform);

  EXPECT_EQ(client_.GetInitialInsecureDnsMode(),
            net::InsecureDnsMode::kDisabled);
}

TEST_F(AwContentBrowserClientTest, GetInitialInsecureDnsModeEnabledDefault) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kWebViewEnableDnsPlatform);

  if (net::features::IsDnsPlatformSupported()) {
    EXPECT_EQ(client_.GetInitialInsecureDnsMode(),
              net::InsecureDnsMode::kEnabledPlatformNoSystem);
  } else {
    EXPECT_EQ(client_.GetInitialInsecureDnsMode(),
              net::InsecureDnsMode::kDisabled);
  }
}

TEST_F(AwContentBrowserClientTest, GetInitialInsecureDnsModeEnabledWithSystem) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kWebViewEnableDnsPlatform, {{"no_system", "false"}});

  if (net::features::IsDnsPlatformSupported()) {
    EXPECT_EQ(client_.GetInitialInsecureDnsMode(),
              net::InsecureDnsMode::kEnabledPlatform);
  } else {
    EXPECT_EQ(client_.GetInitialInsecureDnsMode(),
              net::InsecureDnsMode::kDisabled);
  }
}

TEST_F(AwContentBrowserClientTest, GetInitialInsecureDnsModeEnabledNoSystem) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kWebViewEnableDnsPlatform, {{"no_system", "true"}});

  if (net::features::IsDnsPlatformSupported()) {
    EXPECT_EQ(client_.GetInitialInsecureDnsMode(),
              net::InsecureDnsMode::kEnabledPlatformNoSystem);
  } else {
    EXPECT_EQ(client_.GetInitialInsecureDnsMode(),
              net::InsecureDnsMode::kDisabled);
  }
}

TEST_F(AwContentBrowserClientTest,
       AllowNonActivatedCrossOriginPaintHoldingDefault) {
  EXPECT_FALSE(client_.AllowNonActivatedCrossOriginPaintHolding());
}

TEST_F(AwContentBrowserClientTest,
       AllowNonActivatedCrossOriginPaintHoldingKillSwitch) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kWebViewLimitCrossOriginNonActivatedPaintHolding);

  EXPECT_TRUE(client_.AllowNonActivatedCrossOriginPaintHolding());
}

TEST_F(AwContentBrowserClientTest, IsClipboardPasteAllowedNullHost) {
  EXPECT_FALSE(client_.IsClipboardPasteAllowed(nullptr));
}

}  // namespace

}  // namespace android_webview
