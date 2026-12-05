// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/extensions/chrome_extensions_browser_client.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/extension_features.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace extensions {

namespace {

constexpr base::TimeDelta kDefaultTestTimeout = base::Seconds(2);

}  // namespace

class ServiceWorkerStartupDeferralTest
    : public ChromeRenderViewHostTestHarness {
 public:
  ServiceWorkerStartupDeferralTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    client_ = ChromeExtensionsBrowserClient::Get();
    ASSERT_TRUE(client_);
  }

  void TearDown() override {
    client_ = nullptr;
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  ChromeExtensionsBrowserClient& client() { return *client_; }

  [[nodiscard]] base::CallbackListSubscription RegisterCallbackCounter(
      int& count) {
    return client().RegisterOnServiceWorkerStartupDeferralComplete(
        base::BindOnce([](int* counter) { ++(*counter); }, &count));
  }

  base::test::ScopedFeatureList scoped_feature_list_{
      extensions_features::kDeferExtensionServiceWorkerStartup};
  raw_ptr<ChromeExtensionsBrowserClient> client_ = nullptr;
};

TEST_F(ServiceWorkerStartupDeferralTest, DeferralStateTransitionsAndCallbacks) {
  EXPECT_FALSE(client().IsDeferringServiceWorkerStartup());

  // Monitoring before arming is a no-op.
  client().MonitorFirstWebContentsPaintForStartupDeferral(web_contents());
  EXPECT_FALSE(client().IsDeferringServiceWorkerStartup());

  // Arming transitions to active deferral; repeated arm calls are idempotent.
  client().ArmServiceWorkerStartupDeferral(kDefaultTestTimeout);
  EXPECT_TRUE(client().IsDeferringServiceWorkerStartup());
  client().ArmServiceWorkerStartupDeferral(kDefaultTestTimeout);
  EXPECT_TRUE(client().IsDeferringServiceWorkerStartup());

  int active_count = 0;
  int cancelled_count = 0;
  auto active_sub = RegisterCallbackCounter(active_count);
  auto cancelled_sub = RegisterCallbackCounter(cancelled_count);
  cancelled_sub = {};

  // Passing nullptr completes deferral asynchronously on the UI thread.
  client().MonitorFirstWebContentsPaintForStartupDeferral(nullptr);
  EXPECT_FALSE(client().IsDeferringServiceWorkerStartup());
  EXPECT_EQ(0, active_count);

  task_environment()->RunUntilIdle();
  EXPECT_EQ(1, active_count);
  EXPECT_EQ(0, cancelled_count);

  // Deferral cannot be re-armed once completed.
  client().ArmServiceWorkerStartupDeferral(kDefaultTestTimeout);
  EXPECT_FALSE(client().IsDeferringServiceWorkerStartup());
}

TEST_F(ServiceWorkerStartupDeferralTest, NonPositiveTimeoutDoesNotArmDeferral) {
  client().ArmServiceWorkerStartupDeferral(base::TimeDelta());
  EXPECT_FALSE(client().IsDeferringServiceWorkerStartup());

  // One-shot arming prevents a subsequent positive timeout from arming.
  client().ArmServiceWorkerStartupDeferral(kDefaultTestTimeout);
  EXPECT_FALSE(client().IsDeferringServiceWorkerStartup());
}

TEST_F(ServiceWorkerStartupDeferralTest, NegativeTimeoutDoesNotArmDeferral) {
  client().ArmServiceWorkerStartupDeferral(base::Seconds(-1));
  EXPECT_FALSE(client().IsDeferringServiceWorkerStartup());
}

TEST_F(ServiceWorkerStartupDeferralTest,
       TimeoutBeforeMonitoringCompletesDeferralAndMakesMonitorNoOp) {
  client().ArmServiceWorkerStartupDeferral(base::Milliseconds(500));
  EXPECT_TRUE(client().IsDeferringServiceWorkerStartup());

  int callback_count = 0;
  auto sub = RegisterCallbackCounter(callback_count);

  task_environment()->FastForwardBy(base::Milliseconds(499));
  EXPECT_TRUE(client().IsDeferringServiceWorkerStartup());
  EXPECT_EQ(0, callback_count);

  task_environment()->FastForwardBy(base::Milliseconds(1));
  EXPECT_FALSE(client().IsDeferringServiceWorkerStartup());
  task_environment()->RunUntilIdle();
  EXPECT_EQ(1, callback_count);

  // Subsequent monitoring after early timeout is a safe no-op.
  client().MonitorFirstWebContentsPaintForStartupDeferral(web_contents());
  EXPECT_FALSE(client().IsDeferringServiceWorkerStartup());
}

TEST_F(ServiceWorkerStartupDeferralTest,
       FirstVisuallyNonEmptyPaintCompletesDeferral) {
  NavigateAndCommit(GURL("https://example.com/"));
  client().ArmServiceWorkerStartupDeferral(kDefaultTestTimeout);
  client().MonitorFirstWebContentsPaintForStartupDeferral(web_contents());
  EXPECT_TRUE(client().IsDeferringServiceWorkerStartup());

  // Subsequent monitoring calls while already observing `web_contents()` are
  // ignored rather than switching targets or completing early on nullptr.
  client().MonitorFirstWebContentsPaintForStartupDeferral(nullptr);
  EXPECT_TRUE(client().IsDeferringServiceWorkerStartup());

  int callback_count = 0;
  auto sub = RegisterCallbackCounter(callback_count);

  content::WebContentsTester::For(web_contents())
      ->TestDidFirstVisuallyNonEmptyPaint();
  EXPECT_FALSE(client().IsDeferringServiceWorkerStartup());
  task_environment()->RunUntilIdle();
  EXPECT_EQ(1, callback_count);
}

TEST_F(ServiceWorkerStartupDeferralTest,
       AlreadyPaintedWebContentsCompletesImmediately) {
  NavigateAndCommit(GURL("https://example.com/"));
  content::WebContentsTester::For(web_contents())
      ->TestDidFirstVisuallyNonEmptyPaint();
  ASSERT_TRUE(web_contents()->CompletedFirstVisuallyNonEmptyPaint());

  client().ArmServiceWorkerStartupDeferral(kDefaultTestTimeout);
  client().MonitorFirstWebContentsPaintForStartupDeferral(web_contents());
  EXPECT_FALSE(client().IsDeferringServiceWorkerStartup());
}

TEST_F(ServiceWorkerStartupDeferralTest,
       WebContentsDestructionCompletesDeferral) {
  client().ArmServiceWorkerStartupDeferral(kDefaultTestTimeout);
  client().MonitorFirstWebContentsPaintForStartupDeferral(web_contents());
  EXPECT_TRUE(client().IsDeferringServiceWorkerStartup());

  DeleteContents();
  EXPECT_FALSE(client().IsDeferringServiceWorkerStartup());
}

TEST_F(ServiceWorkerStartupDeferralTest,
       ConfigurableTimeoutCompletesDeferralAndNotifiesCallbacks) {
  client().ArmServiceWorkerStartupDeferral(base::Milliseconds(500));
  client().MonitorFirstWebContentsPaintForStartupDeferral(web_contents());
  EXPECT_TRUE(client().IsDeferringServiceWorkerStartup());

  int callback_count = 0;
  auto sub = RegisterCallbackCounter(callback_count);

  task_environment()->FastForwardBy(base::Milliseconds(499));
  EXPECT_TRUE(client().IsDeferringServiceWorkerStartup());
  EXPECT_EQ(0, callback_count);

  task_environment()->FastForwardBy(base::Milliseconds(1));
  EXPECT_FALSE(client().IsDeferringServiceWorkerStartup());
  task_environment()->RunUntilIdle();
  EXPECT_EQ(1, callback_count);
}

TEST_F(ServiceWorkerStartupDeferralTest, MonitoringRestartsFailsafeTimeout) {
  client().ArmServiceWorkerStartupDeferral(base::Milliseconds(500));
  task_environment()->FastForwardBy(base::Milliseconds(400));
  client().MonitorFirstWebContentsPaintForStartupDeferral(web_contents());

  // The pre-monitoring timer would have fired at 500ms.
  task_environment()->FastForwardBy(base::Milliseconds(499));
  EXPECT_TRUE(client().IsDeferringServiceWorkerStartup());

  task_environment()->FastForwardBy(base::Milliseconds(1));
  EXPECT_FALSE(client().IsDeferringServiceWorkerStartup());
}

TEST_F(ServiceWorkerStartupDeferralTest,
       StartTearDownDisarmsDeferralWithoutNotifying) {
  client().ArmServiceWorkerStartupDeferral(kDefaultTestTimeout);
  client().MonitorFirstWebContentsPaintForStartupDeferral(web_contents());

  int callback_count = 0;
  auto sub = RegisterCallbackCounter(callback_count);

  client().StartTearDown();
  EXPECT_FALSE(client().IsDeferringServiceWorkerStartup());
  task_environment()->FastForwardBy(kDefaultTestTimeout);
  task_environment()->RunUntilIdle();
  EXPECT_EQ(0, callback_count);

  // Deferral cannot be armed after teardown.
  client().ArmServiceWorkerStartupDeferral(kDefaultTestTimeout);
  EXPECT_FALSE(client().IsDeferringServiceWorkerStartup());
}

TEST_F(ServiceWorkerStartupDeferralTest,
       StartTearDownDuringCallbackNotificationIsSafe) {
  client().ArmServiceWorkerStartupDeferral(kDefaultTestTimeout);

  int second_callback_count = 0;
  auto teardown_sub = client().RegisterOnServiceWorkerStartupDeferralComplete(
      base::BindOnce(&ChromeExtensionsBrowserClient::StartTearDown,
                     base::Unretained(&client())));
  auto second_sub = RegisterCallbackCounter(second_callback_count);

  client().MonitorFirstWebContentsPaintForStartupDeferral(nullptr);
  task_environment()->RunUntilIdle();
  EXPECT_EQ(1, second_callback_count);
}

TEST_F(ServiceWorkerStartupDeferralTest, FeatureDisabledDoesNotArmDeferral) {
  base::test::ScopedFeatureList disabled_feature_list;
  disabled_feature_list.InitAndDisableFeature(
      extensions_features::kDeferExtensionServiceWorkerStartup);

  client().ArmServiceWorkerStartupDeferral(kDefaultTestTimeout);
  EXPECT_FALSE(client().IsDeferringServiceWorkerStartup());
}

}  // namespace extensions
