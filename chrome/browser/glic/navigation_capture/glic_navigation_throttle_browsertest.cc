// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/navigation_capture/glic_navigation_throttle.h"

#include "base/memory/raw_ptr.h"
#include "base/strings/escape.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_service_factory.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/glic/test_support/mock_glic_keyed_service.h"
#include "chrome/browser/glic/test_support/scoped_glic_provider_override.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "extensions/common/extension_features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"

using ::testing::_;
using ::testing::AllOf;
using ::testing::Eq;
using ::testing::Field;
using ::testing::Property;
using ::testing::VariantWith;

namespace glic {

namespace {

// Helper function to build the continue URL
GURL BuildContinueUrl(const GURL& target_url,
                      std::optional<std::string> cid,
                      std::optional<std::string> turn_id) {
  std::string query =
      "?targetUrl=" + base::EscapeQueryParamValue(target_url.spec(), false);
  if (cid) {
    query += "&cid=" + base::EscapeQueryParamValue(*cid, false);
  }
  if (turn_id) {
    query += "&turnId=" + base::EscapeQueryParamValue(*turn_id, false);
  }
  return GURL(features::kGlicWebContinuityUrl.Get() + query);
}

class NavigationParamsObserver : public content::WebContentsObserver {
 public:
  NavigationParamsObserver(content::WebContents* web_contents,
                           const GURL& target_url)
      : content::WebContentsObserver(web_contents), target_url_(target_url) {}

  void DidStartNavigation(
      content::NavigationHandle* navigation_handle) override {
    if (navigation_handle->GetURL() == target_url_) {
      captured_initiator_origin_ = navigation_handle->GetInitiatorOrigin();
      captured_is_renderer_initiated_ =
          navigation_handle->IsRendererInitiated();
      captured_user_gesture_ = navigation_handle->HasUserGesture();
      run_loop_.Quit();
    }
  }

  void WaitForNavigation() { run_loop_.Run(); }

  std::optional<url::Origin> captured_initiator_origin() const {
    return captured_initiator_origin_;
  }
  std::optional<bool> captured_is_renderer_initiated() const {
    return captured_is_renderer_initiated_;
  }

 private:
  std::optional<url::Origin> captured_initiator_origin_;
  std::optional<bool> captured_is_renderer_initiated_;
  std::optional<bool> captured_user_gesture_;
  GURL target_url_;
  base::RunLoop run_loop_;
};

}  // namespace

std::unique_ptr<KeyedService> CreateMockGlicKeyedService(
    content::BrowserContext* context) {
  return std::make_unique<MockGlicKeyedService>(
      context,
      IdentityManagerFactory::GetForProfile(
          Profile::FromBrowserContext(context)),
      g_browser_process->profile_manager(), GlicProfileManager::GetInstance(),
      ContextualCueingServiceFactory::GetForProfile(
          Profile::FromBrowserContext(context)),
      actor::ActorKeyedServiceFactory::GetActorKeyedService(context));
}

void NavigateToURL(BrowserWindowInterface* browser, const GURL& url) {
  content::TestNavigationObserver observer(
      browser->tab_strip_model()->GetActiveWebContents());
  content::NavigationController::LoadURLParams params(url);
  params.initiator_origin = url::Origin::Create(
      GURL(features::kGlicWebContinuityOriginatingHost.Get()));
  params.transition_type = ui::PAGE_TRANSITION_LINK;
  browser->tab_strip_model()
      ->GetActiveWebContents()
      ->GetController()
      .LoadURLWithParams(params);
  observer.Wait();
}

class GlicNavigationThrottleBrowserTest : public InProcessBrowserTest {
 public:
  GlicNavigationThrottleBrowserTest() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicWebContinuity,
          {{features::kGlicWebContinuityUrl.name,
            "https://example.com/continuity_test/"},
           {features::kGlicWebContinuityOriginatingHost.name,
            "https://example.com/"}}},
         {features::kGlic, {}}},
        {extensions_features::kApiGlicAccessFromWebContinuity});

    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating(&GlicNavigationThrottleBrowserTest::
                                        OnWillCreateBrowserContextServices,
                                    base::Unretained(this)));

    glic_test_environment_.SetForceSigninAndModelExecutionCapability(false);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(switches::kGlicDev);
  }

  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    GlicKeyedServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&CreateMockGlicKeyedService));
  }

 private:
  GlicTestEnvironment glic_test_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  base::CallbackListSubscription create_services_subscription_;
};

IN_PROC_BROWSER_TEST_F(GlicNavigationThrottleBrowserTest,
                       InterceptGlicContinueUrlFromGeminiAndOpenGlicUi) {
  base::HistogramTester histogram_tester;
  MockGlicKeyedService* mock_service = static_cast<MockGlicKeyedService*>(
      GlicKeyedServiceFactory::GetGlicKeyedService(browser()->GetProfile(),
                                                   /*create=*/true));
  ASSERT_TRUE(mock_service);

  std::string cid = "123";
  std::string turn_id = "turnA";
  GURL target_url("https://www.google.com/");
  GURL continue_url = BuildContinueUrl(target_url, cid, turn_id);

  auto conversation_matcher = VariantWith<ConversationId>(
      AllOf(Field(&ConversationId::conversation_id, Eq(cid)),
            Field(&ConversationId::turn_id, Eq(std::make_optional(turn_id)))));

  EXPECT_CALL(
      *mock_service,
      Invoke(
          AllOf(Property(&GlicInvokeOptions::GetInvocationSource,
                         Eq(glic::mojom::InvocationSource::kNavigationCapture)),
                Field(&GlicInvokeOptions::target,
                      Field(&Target::conversation, conversation_matcher)),
                Field(&GlicInvokeOptions::fre_completion_wait_mode,
                      Eq(FreCompletionWaitMode::kNever)),
                Field(&GlicInvokeOptions::supersede_if_in_progress, Eq(true)))))
      .Times(1);

  NavigateToURL(browser(), continue_url);

  EXPECT_EQ(browser()->tab_strip_model()->GetActiveWebContents()->GetURL(),
            target_url);

  histogram_tester.ExpectUniqueSample(
      "Glic.NavigationCapture.GlicWebContinuityFeatureEnabled",
      GeminiNavigationCaptureResult::kSuccess, 1);
}

IN_PROC_BROWSER_TEST_F(GlicNavigationThrottleBrowserTest,
                       InterceptGlicContinueUrlSequentially) {
  base::HistogramTester histogram_tester;
  MockGlicKeyedService* mock_service = static_cast<MockGlicKeyedService*>(
      GlicKeyedServiceFactory::GetGlicKeyedService(browser()->GetProfile(),
                                                   /*create=*/true));
  ASSERT_TRUE(mock_service);

  std::string cid = "123";
  std::string turn_id1 = "turnA";
  std::string turn_id2 = "turnB";
  GURL target_url1("https://www.google.com/1");
  GURL target_url2("https://www.google.com/2");
  GURL continue_url1 = BuildContinueUrl(target_url1, cid, turn_id1);
  GURL continue_url2 = BuildContinueUrl(target_url2, cid, turn_id2);

  auto conversation_matcher1 = VariantWith<ConversationId>(
      AllOf(Field(&ConversationId::conversation_id, Eq(cid)),
            Field(&ConversationId::turn_id, Eq(std::make_optional(turn_id1)))));

  auto conversation_matcher2 = VariantWith<ConversationId>(
      AllOf(Field(&ConversationId::conversation_id, Eq(cid)),
            Field(&ConversationId::turn_id, Eq(std::make_optional(turn_id2)))));

  EXPECT_CALL(
      *mock_service,
      Invoke(
          AllOf(Property(&GlicInvokeOptions::GetInvocationSource,
                         Eq(glic::mojom::InvocationSource::kNavigationCapture)),
                Field(&GlicInvokeOptions::target,
                      Field(&Target::conversation, conversation_matcher1)),
                Field(&GlicInvokeOptions::fre_completion_wait_mode,
                      Eq(FreCompletionWaitMode::kNever)),
                Field(&GlicInvokeOptions::supersede_if_in_progress, Eq(true)))))
      .Times(1);

  NavigateToURL(browser(), continue_url1);

  EXPECT_EQ(browser()->tab_strip_model()->GetActiveWebContents()->GetURL(),
            target_url1);

  EXPECT_CALL(
      *mock_service,
      Invoke(
          AllOf(Property(&GlicInvokeOptions::GetInvocationSource,
                         Eq(glic::mojom::InvocationSource::kNavigationCapture)),
                Field(&GlicInvokeOptions::target,
                      Field(&Target::conversation, conversation_matcher2)),
                Field(&GlicInvokeOptions::fre_completion_wait_mode,
                      Eq(FreCompletionWaitMode::kNever)),
                Field(&GlicInvokeOptions::supersede_if_in_progress, Eq(true)))))
      .Times(1);

  NavigateToURL(browser(), continue_url2);

  EXPECT_EQ(browser()->tab_strip_model()->GetActiveWebContents()->GetURL(),
            target_url2);

  histogram_tester.ExpectUniqueSample(
      "Glic.NavigationCapture.GlicWebContinuityFeatureEnabled",
      GeminiNavigationCaptureResult::kSuccess, 2);
}

IN_PROC_BROWSER_TEST_F(GlicNavigationThrottleBrowserTest, Metrics_CIDTooLong) {
  base::HistogramTester histogram_tester;
  MockGlicKeyedService* mock_service = static_cast<MockGlicKeyedService*>(
      GlicKeyedServiceFactory::GetGlicKeyedService(browser()->GetProfile(),
                                                   /*create=*/true));
  ASSERT_TRUE(mock_service);

  EXPECT_CALL(*mock_service, Invoke(_)).Times(0);

  GURL target_url("https://www.google.com/");
  std::string long_cid(features::kGlicWebContinuityMaxCIDLength.Get() + 1, 'a');
  GURL continue_url = BuildContinueUrl(target_url, long_cid, std::nullopt);

  NavigateToURL(browser(), continue_url);

  histogram_tester.ExpectUniqueSample(
      "Glic.NavigationCapture.GlicWebContinuityFeatureEnabled",
      GeminiNavigationCaptureResult::kCIDTooLong, 1);
}

IN_PROC_BROWSER_TEST_F(GlicNavigationThrottleBrowserTest,
                       Metrics_TargetUrlTooLong) {
  base::HistogramTester histogram_tester;
  MockGlicKeyedService* mock_service = static_cast<MockGlicKeyedService*>(
      GlicKeyedServiceFactory::GetGlicKeyedService(browser()->GetProfile(),
                                                   /*create=*/true));
  ASSERT_TRUE(mock_service);

  EXPECT_CALL(*mock_service, Invoke(_)).Times(0);

  std::string long_target_url(
      features::kGlicWebContinuityMaxTargetUrlLength.Get() + 1, 'a');
  GURL target_url("https://" + long_target_url + ".com/");
  GURL continue_url = BuildContinueUrl(target_url, "123", std::nullopt);

  NavigateToURL(browser(), continue_url);

  histogram_tester.ExpectUniqueSample(
      "Glic.NavigationCapture.GlicWebContinuityFeatureEnabled",
      GeminiNavigationCaptureResult::kTargetUrlTooLong, 1);
}

IN_PROC_BROWSER_TEST_F(GlicNavigationThrottleBrowserTest, Metrics_InvalidUrl) {
  base::HistogramTester histogram_tester;
  MockGlicKeyedService* mock_service = static_cast<MockGlicKeyedService*>(
      GlicKeyedServiceFactory::GetGlicKeyedService(browser()->GetProfile(),
                                                   /*create=*/true));
  ASSERT_TRUE(mock_service);

  EXPECT_CALL(*mock_service, Invoke(_)).Times(0);

  GURL continue_url = BuildContinueUrl(GURL("invalidurl"), "123", std::nullopt);

  NavigateToURL(browser(), continue_url);

  histogram_tester.ExpectUniqueSample(
      "Glic.NavigationCapture.GlicWebContinuityFeatureEnabled",
      GeminiNavigationCaptureResult::kInvalidUrl, 1);
}

IN_PROC_BROWSER_TEST_F(GlicNavigationThrottleBrowserTest,
                       Metrics_TurnIdTooLong) {
  base::HistogramTester histogram_tester;
  MockGlicKeyedService* mock_service = static_cast<MockGlicKeyedService*>(
      GlicKeyedServiceFactory::GetGlicKeyedService(browser()->GetProfile(),
                                                   /*create=*/true));
  ASSERT_TRUE(mock_service);

  EXPECT_CALL(*mock_service, Invoke(_)).Times(0);

  std::string long_turn_id(
      features::kGlicWebContinuityMaxTurnIdLength.Get() + 1, 'a');
  GURL target_url("https://www.google.com/");
  GURL continue_url = BuildContinueUrl(target_url, "123", long_turn_id);

  NavigateToURL(browser(), continue_url);

  histogram_tester.ExpectUniqueSample(
      "Glic.NavigationCapture.GlicWebContinuityFeatureEnabled",
      GeminiNavigationCaptureResult::kTurnIdTooLong, 1);
}

IN_PROC_BROWSER_TEST_F(GlicNavigationThrottleBrowserTest,
                       InterceptGlicContinueUrlFromGemini_NonHttpsTargetUrl) {
  base::HistogramTester histogram_tester;
  MockGlicKeyedService* mock_service = static_cast<MockGlicKeyedService*>(
      GlicKeyedServiceFactory::GetGlicKeyedService(browser()->GetProfile(),
                                                   /*create=*/true));
  ASSERT_TRUE(mock_service);

  EXPECT_CALL(*mock_service, Invoke(_)).Times(0);

  GURL target_url("http://www.example.com/");
  GURL continue_url = BuildContinueUrl(target_url, "123", std::nullopt);

  NavigateToURL(browser(), continue_url);

  histogram_tester.ExpectUniqueSample(
      "Glic.NavigationCapture.GlicWebContinuityFeatureEnabled",
      GeminiNavigationCaptureResult::kNonHttpsScheme, 1);
}

IN_PROC_BROWSER_TEST_F(GlicNavigationThrottleBrowserTest,
                       InterceptGlicContinueUrlFromGemini_NoTargetURL) {
  base::HistogramTester histogram_tester;
  MockGlicKeyedService* mock_service = static_cast<MockGlicKeyedService*>(
      GlicKeyedServiceFactory::GetGlicKeyedService(browser()->GetProfile(),
                                                   /*create=*/true));
  ASSERT_TRUE(mock_service);

  EXPECT_CALL(*mock_service, Invoke(_)).Times(0);

  GURL continue_url = GURL(
      features::kGlicWebContinuityUrl.Get() +
      "?cid=123");  // Does not use BuildContinueUrl as targetUrl is missing

  NavigateToURL(browser(), continue_url);

  histogram_tester.ExpectUniqueSample(
      "Glic.NavigationCapture.GlicWebContinuityFeatureEnabled",
      GeminiNavigationCaptureResult::kNoTargetUrl, 1);
}

IN_PROC_BROWSER_TEST_F(GlicNavigationThrottleBrowserTest, Incognito) {
  base::HistogramTester histogram_tester;

  GURL target_url("https://www.google.com/");
  GURL continue_url = BuildContinueUrl(target_url, "123", std::nullopt);

  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();

  NavigateToURL(incognito_browser, continue_url);

  EXPECT_EQ(
      incognito_browser->tab_strip_model()->GetActiveWebContents()->GetURL(),
      target_url);

  histogram_tester.ExpectUniqueSample(
      "Glic.NavigationCapture.GlicWebContinuityFeatureDisabled",
      GeminiNavigationCaptureResult::kSuccess, 1);
}

class GlicNavigationThrottleBrowserTestWithNoFeatures
    : public InProcessBrowserTest {
 public:
  GlicNavigationThrottleBrowserTestWithNoFeatures() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicWebContinuity,
          {{features::kGlicWebContinuityUrl.name,
            "https://example.com/continuity_test/"},
           {features::kGlicWebContinuityOriginatingHost.name,
            "https://example.com/"}}}},
        {features::kGlic,
         extensions_features::kApiGlicAccessFromWebContinuity});

    glic_test_environment_.SetForceSigninAndModelExecutionCapability(false);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(switches::kGlicDev);
  }

 private:
  GlicTestEnvironment glic_test_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicNavigationThrottleBrowserTestWithNoFeatures,
                       InterceptGlicContinueUrlFromGemini) {
  base::HistogramTester histogram_tester;
  GURL target_url("https://www.google.com/");
  GURL continue_url = BuildContinueUrl(target_url, "123", std::nullopt);

  NavigateToURL(browser(), continue_url);

  EXPECT_EQ(browser()->tab_strip_model()->GetActiveWebContents()->GetURL(),
            target_url);

  histogram_tester.ExpectUniqueSample(
      "Glic.NavigationCapture.GlicWebContinuityFeatureDisabled",
      GeminiNavigationCaptureResult::kSuccess, 1);
}

class GlicNavigationThrottleBrowserTestWithPref : public InProcessBrowserTest {
 public:
  GlicNavigationThrottleBrowserTestWithPref() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicWebContinuity,
          {{features::kGlicWebContinuityUrl.name,
            "https://example.com/continuity_test/"}}},
         {features::kGlic, {}}},
        {extensions_features::kApiGlicAccessFromWebContinuity});

    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating(&GlicNavigationThrottleBrowserTestWithPref::
                                        OnWillCreateBrowserContextServices,
                                    base::Unretained(this)));

    glic_test_environment_.SetForceSigninAndModelExecutionCapability(false);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(switches::kGlicDev);
  }

  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    GlicKeyedServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&CreateMockGlicKeyedService));
  }

 private:
  GlicTestEnvironment glic_test_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  base::CallbackListSubscription create_services_subscription_;
};

IN_PROC_BROWSER_TEST_F(GlicNavigationThrottleBrowserTestWithPref,
                       FallbackToPref) {
  const std::string pref_url = "https://pref.example.com/";
  g_browser_process->local_state()->SetString(
      prefs::kGlicWebContinuityOriginatingHostUrlPreset, pref_url);

  MockGlicKeyedService* mock_service = static_cast<MockGlicKeyedService*>(
      GlicKeyedServiceFactory::GetGlicKeyedService(browser()->GetProfile(),
                                                   /*create=*/true));
  ASSERT_TRUE(mock_service);

  std::string cid = "123";
  std::string turn_id = "turnA";
  GURL target_url("https://www.google.com/");
  GURL continue_url = BuildContinueUrl(target_url, cid, turn_id);
  auto conversation_matcher = VariantWith<ConversationId>(
      AllOf(Field(&ConversationId::conversation_id, Eq(cid)),
            Field(&ConversationId::turn_id, Eq(std::make_optional(turn_id)))));

  EXPECT_CALL(
      *mock_service,
      Invoke(
          AllOf(Property(&GlicInvokeOptions::GetInvocationSource,
                         Eq(glic::mojom::InvocationSource::kNavigationCapture)),
                Field(&GlicInvokeOptions::target,
                      Field(&Target::conversation, conversation_matcher)))))
      .Times(1);

  content::TestNavigationObserver observer(
      browser()->tab_strip_model()->GetActiveWebContents());
  content::NavigationController::LoadURLParams params(continue_url);
  params.initiator_origin = url::Origin::Create(GURL(pref_url));
  params.transition_type = ui::PAGE_TRANSITION_LINK;
  browser()
      ->tab_strip_model()
      ->GetActiveWebContents()
      ->GetController()
      .LoadURLWithParams(params);
  observer.Wait();

  EXPECT_EQ(browser()->tab_strip_model()->GetActiveWebContents()->GetURL(),
            target_url);

  // Clear the pref to avoid affecting other tests.
  g_browser_process->local_state()->ClearPref(
      prefs::kGlicWebContinuityOriginatingHostUrlPreset);
}

IN_PROC_BROWSER_TEST_F(GlicNavigationThrottleBrowserTest,
                       InterceptGlicContinueUrlFromGemini_PreservesParams) {
  base::HistogramTester histogram_tester;
  MockGlicKeyedService* mock_service = static_cast<MockGlicKeyedService*>(
      GlicKeyedServiceFactory::GetGlicKeyedService(browser()->GetProfile(),
                                                   /*create=*/true));
  ASSERT_TRUE(mock_service);

  std::string cid = "123";
  GURL target_url("https://www.google.com/");
  GURL continue_url = BuildContinueUrl(target_url, cid, std::nullopt);

  NavigationParamsObserver observer(
      browser()->tab_strip_model()->GetActiveWebContents(), target_url);

  EXPECT_CALL(*mock_service, Invoke(_)).Times(1);

  content::NavigationController::LoadURLParams params(continue_url);
  url::Origin expected_origin = url::Origin::Create(
      GURL(features::kGlicWebContinuityOriginatingHost.Get()));
  params.initiator_origin = expected_origin;
  params.transition_type = ui::PAGE_TRANSITION_LINK;
  params.is_renderer_initiated = true;

  browser()
      ->tab_strip_model()
      ->GetActiveWebContents()
      ->GetController()
      .LoadURLWithParams(params);

  observer.WaitForNavigation();

  EXPECT_EQ(observer.captured_initiator_origin(), expected_origin);
  EXPECT_TRUE(observer.captured_is_renderer_initiated());
}

class GlicNavigationThrottleInvokeBrowserTest
    : public GlicNavigationThrottleBrowserTest {
 public:
  GlicNavigationThrottleInvokeBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(
        extensions_features::kApiGlicAccessFromWebContinuity);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicNavigationThrottleInvokeBrowserTest,
                       GlicWebContinuityInvokeFlagDisablesThrottle) {
  base::HistogramTester histogram_tester;
  MockGlicKeyedService* mock_service = static_cast<MockGlicKeyedService*>(
      GlicKeyedServiceFactory::GetGlicKeyedService(browser()->GetProfile(),
                                                   /*create=*/true));
  ASSERT_TRUE(mock_service);

  std::string cid = "123";
  std::string turn_id = "turnA";
  GURL target_url("https://www.google.com/");
  GURL continue_url = BuildContinueUrl(target_url, cid, turn_id);

  // Expect NO calls to Invoke or InvokeWithAutoSubmit.
  EXPECT_CALL(*mock_service, InvokeWithAutoSubmit(_, _)).Times(0);
  EXPECT_CALL(*mock_service, Invoke(_)).Times(0);

  NavigateToURL(browser(), continue_url);

  // Since the throttle is disabled, we should NOT have redirected to
  // target_url.
  EXPECT_NE(browser()->tab_strip_model()->GetActiveWebContents()->GetURL(),
            target_url);

  // No metrics should be logged because the throttle didn't run.
  histogram_tester.ExpectTotalCount(
      "Glic.NavigationCapture.GlicWebContinuityFeatureEnabled", 0);
  histogram_tester.ExpectTotalCount(
      "Glic.NavigationCapture.GlicWebContinuityFeatureDisabled", 0);
}

IN_PROC_BROWSER_TEST_F(GlicNavigationThrottleBrowserTest,
                       TabClosedBeforePostTaskExecutes) {
  GURL target_url("https://www.google.com/");
  GURL continue_url = BuildContinueUrl(target_url, "123", std::nullopt);

  // Open a second tab so closing one tab doesn't close the browser window.
  chrome::AddTabAt(browser(), GURL("about:blank"), -1, true);
  ASSERT_EQ(2, browser()->tab_strip_model()->count());

  content::WebContents* tab_to_close =
      browser()->tab_strip_model()->GetWebContentsAt(1);

  content::NavigationController::LoadURLParams params(continue_url);
  params.initiator_origin = url::Origin::Create(
      GURL(features::kGlicWebContinuityOriginatingHost.Get()));
  params.transition_type = ui::PAGE_TRANSITION_LINK;

  // Start the navigation which creates the throttle, cancels the navigation in
  // WillStartRequest, and posts a task to navigate to the target URL.
  tab_to_close->GetController().LoadURLWithParams(params);

  // Close the tab immediately before the posted task executes.
  browser()->tab_strip_model()->CloseWebContentsAt(
      1, TabCloseTypes::CLOSE_USER_GESTURE);

  // Flush pending tasks on the UI thread to ensure the posted Navigate task
  // executes safely without dereferencing a dangling WebContents pointer.
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

class GlicNavigationThrottleGeminiEnterpriseBrowserTest
    : public GlicNavigationThrottleBrowserTest {
 private:
  ScopedGlicProviderOverride provider_override_{
      GlicProvider::kGeminiEnterprise};
};

// Gemini Enterprise doesn't support web continuity: the throttle still
// redirects to the target URL, but doesn't open Glic.
IN_PROC_BROWSER_TEST_F(GlicNavigationThrottleGeminiEnterpriseBrowserTest,
                       RedirectsToTargetUrlWithoutOpeningGlic) {
  ASSERT_TRUE(GlicEnabling::IsEnabledForProfile(browser()->GetProfile()));
  base::HistogramTester histogram_tester;
  MockGlicKeyedService* mock_service = static_cast<MockGlicKeyedService*>(
      GlicKeyedServiceFactory::GetGlicKeyedService(browser()->GetProfile(),
                                                   /*create=*/true));
  ASSERT_TRUE(mock_service);

  EXPECT_CALL(*mock_service, Invoke(_)).Times(0);
  EXPECT_CALL(*mock_service, InvokeWithAutoSubmit(_, _)).Times(0);

  GURL target_url("https://www.google.com/");
  NavigateToURL(browser(), BuildContinueUrl(target_url, "123", "turnA"));

  EXPECT_EQ(browser()->tab_strip_model()->GetActiveWebContents()->GetURL(),
            target_url);
  histogram_tester.ExpectUniqueSample(
      "Glic.NavigationCapture.GlicWebContinuityFeatureDisabled",
      GeminiNavigationCaptureResult::kSuccess, 1);
  histogram_tester.ExpectTotalCount(
      "Glic.NavigationCapture.GlicWebContinuityFeatureEnabled", 0);
}

}  // namespace glic
