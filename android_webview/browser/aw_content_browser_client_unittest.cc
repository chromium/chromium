// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/aw_content_browser_client.h"

#include <memory>
#include <vector>

#include "android_webview/browser/aw_feature_list_creator.h"
#include "android_webview/browser/aw_settings.h"
#include "android_webview/common/aw_features.h"
#include "base/android/yield_to_looper_checker.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/referrer.h"
#include "content/public/common/window_container_type.mojom-shared.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_client_initializer.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "net/base/features.h"
#include "net/dns/public/insecure_dns_mode.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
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

class AwContentBrowserClientUnattachedWebContentsTest : public testing::Test {
 protected:
  static void FlushNetworkTaskRunner() {
    if (content::GetNetworkTaskRunner()) {
      base::RunLoop run_loop;
      content::GetNetworkTaskRunner()->PostTaskAndReply(
          FROM_HERE, base::DoNothing(), run_loop.QuitClosure());
      run_loop.Run();
    }
  }

  void TearDown() override {
    if (browser_context_) {
      // Drain deferred WebContents / ThreadPool tasks (e.g.
      // CalculateAndSetSharedDictionaryCacheMaxSize) before flushing.
      task_environment_.RunUntilIdle();
      // WebContentsTester::CreateTestWebContents() eagerly initializes a
      // NetworkContext on the persistent dedicated NetworkService thread.
      // Wait for CreateNetworkContext() to bind NetworkContext's receiver
      // before closing the client pipe.
      browser_context_->ForEachLoadedStoragePartition(
          [](content::StoragePartition* partition) {
            if (partition->IsNetworkContextInitialized()) {
              partition->FlushNetworkInterfaceForTesting();
            }
          });
      browser_context_.reset();
      // First barrier covers any in-flight Connector::ArmOrNotify() running
      // concurrently with pipe closure; second barrier guarantees the queued
      // OnConnectionError() -> ~NetworkContext() runs (and posts UI cleanup
      // such as ~AsyncMemoryConsumerRegistration and SimpleWatcher::Notify)
      // before RunUntilIdle().
      FlushNetworkTaskRunner();
      FlushNetworkTaskRunner();
      task_environment_.RunUntilIdle();
    }
    content_client_initializer_.reset();
  }

  std::unique_ptr<content::WebContents> CreateTestWebContents() {
    if (!content_client_initializer_) {
      content_client_initializer_ =
          std::make_unique<content::TestContentClientInitializer>();
    }
    if (!browser_context_) {
      browser_context_ = std::make_unique<content::TestBrowserContext>();
      // Keep storage partitions in memory so `NetworkContext` uses
      // `SharedDictionaryManagerInMemory` instead of posting `BLOCK_SHUTDOWN`
      // SQLite cleanup tasks from the persistent `NetworkService` thread.
      browser_context_->set_is_off_the_record(true);
    }
    return content::WebContentsTester::CreateTestWebContents(
        browser_context_.get(), nullptr);
  }

  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<content::TestContentClientInitializer>
      content_client_initializer_;
  std::unique_ptr<content::TestBrowserContext> browser_context_;
  AwFeatureListCreator feature_list_creator_;
  AwContentBrowserClient client_{&feature_list_creator_};
};

TEST_F(AwContentBrowserClientUnattachedWebContentsTest,
       WillInterceptWebSocketBlocksWithoutAwSettings) {
  std::unique_ptr<content::WebContents> web_contents = CreateTestWebContents();
  ASSERT_EQ(nullptr, AwSettings::FromWebContents(web_contents.get()));
  EXPECT_TRUE(client_.WillInterceptWebSocket(
      web_contents->GetPrimaryMainFrame(), browser_context_.get()));
}

TEST_F(AwContentBrowserClientUnattachedWebContentsTest,
       WillInterceptWebSocketRespectsKillSwitchWithoutAwSettings) {
  feature_list_.InitAndDisableFeature(
      features::kWebViewBlockNetworkLoadsForWebSockets);
  std::unique_ptr<content::WebContents> web_contents = CreateTestWebContents();
  ASSERT_EQ(nullptr, AwSettings::FromWebContents(web_contents.get()));
  EXPECT_FALSE(client_.WillInterceptWebSocket(
      web_contents->GetPrimaryMainFrame(), browser_context_.get()));
}

TEST_F(AwContentBrowserClientUnattachedWebContentsTest,
       CanCreateWindowRequiresDelegate) {
  class TestWebContentsDelegate : public content::WebContentsDelegate {};
  TestWebContentsDelegate delegate;
  std::unique_ptr<content::WebContents> web_contents = CreateTestWebContents();
  const GURL origin_url("https://example.com/");
  auto can_create = [&]() {
    bool no_javascript_access = true;
    return client_.CanCreateWindow(
        web_contents->GetPrimaryMainFrame(), origin_url, origin_url,
        url::Origin::Create(origin_url),
        content::mojom::WindowContainerType::NORMAL, GURL("about:blank"),
        content::Referrer(), /*frame_name=*/"",
        ui::mojom::WindowOpenDisposition::kNewPopup,
        blink::mojom::WindowFeatures(), /*user_gesture=*/true,
        /*opener_suppressed=*/false, &no_javascript_access);
  };

  EXPECT_FALSE(can_create());

  web_contents->SetDelegate(&delegate);
  EXPECT_TRUE(can_create());
  web_contents->SetDelegate(nullptr);
}

}  // namespace

}  // namespace android_webview
