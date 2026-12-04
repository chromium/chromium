// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/model/gemini_tab_helper.h"

#import <memory>
#import <optional>
#import <string>
#import <vector>

#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/run_loop.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/simple_test_clock.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/feature_engagement/test/scoped_iph_feature_list.h"
#import "components/feature_engagement/test/test_tracker.h"
#import "components/optimization_guide/core/model_quality/model_quality_util.h"
#import "components/optimization_guide/proto/contextual_cueing_metadata.pb.h"
#import "components/optimization_guide/proto/hints.pb.h"
#import "components/prefs/testing_pref_service.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "components/signin/public/identity_manager/signin_constants.h"
#import "components/sync/test/test_sync_service.h"
#import "components/unified_consent/pref_names.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_page_context.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_factory.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_prefs.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_test_utils.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/fake_page_context_wrapper.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/fake_page_context_wrapper_factory.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper.h"
#import "ios/chrome/browser/intelligence/zero_state_suggestions/zero_state_suggestions_service.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service_factory.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/model/utils/first_run_test_util.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/help_commands.h"
#import "ios/chrome/browser/shared/public/commands/location_bar_badge_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/providers/intelligence/proto_wrappers/test_page_context_wrapper_api.h"
#import "ios/public/provider/chrome/browser/bwg/gemini_api.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "mojo/public/cpp/bindings/remote.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"

class GeminiTabHelperTest : public PlatformTest {
 protected:
  GeminiTabHelperTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    PlatformTest::SetUp();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        OptimizationGuideServiceFactory::GetInstance(),
        OptimizationGuideServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        feature_engagement::TrackerFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(
        IdentityManagerFactory::GetInstance(),
        base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                           BuildIdentityManagerForTests));
    profile_ = std::move(builder).Build();

    gemini::test::SetUpEligibleAccount(profile_.get());
    profile_->GetPrefs()->SetInteger(prefs::kGeminiEnabledByPolicy, 0);

    web_state_ = std::make_unique<web::FakeWebState>();
    web_state_->SetBrowserState(profile_.get());
    web_state_->WasShown();
    GeminiTabHelper::CreateForWebState(web_state_.get(),
                                       &fake_page_context_wrapper_factory_);

    mock_gemini_handler_ = OCMProtocolMock(@protocol(GeminiCommands));
    tab_helper()->SetGeminiHandler(mock_gemini_handler_);
    mock_location_bar_badge_handler_ =
        OCMProtocolMock(@protocol(LocationBarBadgeCommands));
    tab_helper()->SetLocationBarBadgeCommandsHandler(
        mock_location_bar_badge_handler_);
    mock_help_handler_ = OCMProtocolMock(@protocol(HelpCommands));
    tab_helper()->SetHelpCommandsHandler(mock_help_handler_);
  }

  void TearDown() override {
    ios::provider::ResetGemini();
    ios::provider::test::SetProtectedUrlForTesting(false);
    PlatformTest::TearDown();
  }

  // Environment objects are declared first, so they are destroyed last.
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  web::WebTaskEnvironment task_environment_;
  base::test::ScopedFeatureList feature_list_;

  base::SimpleTestClock test_clock_;
  base::RunLoop run_loop_;

  // Profile and services that depend on the environment are declared next.
  std::unique_ptr<TestProfileIOS> profile_;
  FakePageContextWrapperFactory fake_page_context_wrapper_factory_;
  std::unique_ptr<web::FakeWebState> web_state_;

  GeminiTabHelper* tab_helper() {
    return GeminiTabHelper::FromWebState(web_state_.get());
  }

  // Replaces `web_state_` with a visible off-the-record web state loaded with
  // an extractable HTTPS HTML page and attaches `GeminiTabHelper`.
  void SetUpOffTheRecordWebState() {
    web_state_ = std::make_unique<web::FakeWebState>();
    web_state_->SetBrowserState(profile_->GetOffTheRecordProfile());
    web_state_->WasShown();
    web_state_->SetCurrentURL(GURL("https://www.google.com"));
    web_state_->SetContentsMimeType("text/html");
    GeminiTabHelper::CreateForWebState(web_state_.get());
  }

  bool IsInGeminiLiveMode() { return tab_helper()->IsInGeminiLiveMode(); }

  // Mock BWG handler.
  id mock_gemini_handler_;
  // Mock Location Bar Badge handler.
  id mock_location_bar_badge_handler_;
  // Mock Help commands handler.
  id mock_help_handler_;

  base::RepeatingCallback<void(bool)> BoolArgumentQuitClosure() {
    return base::IgnoreArgs<bool>(run_loop_.QuitClosure());
  }

  feature_engagement::Tracker* InitializeTracker() {
    feature_engagement::Tracker* tracker =
        feature_engagement::TrackerFactory::GetForProfile(profile_.get());
    // Make sure tracker is initialized.
    tracker->AddOnInitializedCallback(BoolArgumentQuitClosure());
    run_loop_.Run();
    return tracker;
  }

  // Marks the primary account as a consumer (unmanaged) account. Accounts whose
  // hosted domain is unknown are treated as managed for MQLS logging.
  void MarkPrimaryAccountAsConsumer() {
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile_.get());
    AccountInfo account_info = identity_manager->FindExtendedAccountInfo(
        identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin));
    signin::UpdateAccountInfoForAccount(
        identity_manager,
        AccountInfo::Builder(account_info)
            .SetHostedDomain(signin::constants::kNoHostedDomainFound)
            .Build());
  }

  void AddOptimizationGuideHint(const GURL& url) {
    OptimizationGuideService* optimization_guide_service =
        OptimizationGuideServiceFactory::GetForProfile(profile_.get());
    optimization_guide::proto::GlicContextualCueingMetadata cueing_metadata;
    cueing_metadata.add_cueing_configurations();
    optimization_guide::proto::Any any_metadata;
    any_metadata.set_type_url(
        "type.googleapis.com/"
        "optimization_guide.proto.GlicContextualCueingMetadata");
    cueing_metadata.SerializeToString(any_metadata.mutable_value());
    optimization_guide::OptimizationMetadata metadata;
    metadata.set_any_metadata(any_metadata);
    optimization_guide_service->AddHintForTesting(
        GURL(url), optimization_guide::proto::GLIC_CONTEXTUAL_CUEING, metadata);
  }

  void AddZeroStateSuggestionsHint(const GURL& url,
                                   bool should_simulate_eligibility) {
    OptimizationGuideService* optimization_guide_service =
        OptimizationGuideServiceFactory::GetForProfile(profile_.get());
    optimization_guide::proto::GlicZeroStateSuggestionsMetadata
        suggestions_metadata;
    suggestions_metadata.set_contextual_suggestions_eligible(true);
    optimization_guide::proto::Any any_metadata;
    any_metadata.set_type_url(
        "type.googleapis.com/"
        "optimization_guide.proto.GlicZeroStateSuggestionsMetadata");
    suggestions_metadata.SerializeToString(any_metadata.mutable_value());
    optimization_guide::OptimizationMetadata metadata;
    metadata.set_any_metadata(any_metadata);
    optimization_guide_service->AddHintForTesting(
        GURL(url), optimization_guide::proto::GLIC_ZERO_STATE_SUGGESTIONS,
        metadata);
    if (should_simulate_eligibility) {
      SimulateGeminiEligibilityDecisionReceived(url, metadata);
    }
  }

  void SimulateFirstRunRecency(feature_engagement::Tracker* tracker, int days) {
    // Make first run not recent.
    tracker->NotifyEvent(feature_engagement::events::kIOSFirstRunComplete);
    task_environment_.FastForwardBy(base::Days(days));
    ForceFirstRunRecency(days);
  }

  // Flushes the current task runner. Used to wait for posted tasks to complete.
  void FlushTaskRunner() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  void SimulateGeminiEligibilityDecisionReceived(
      const GURL& url,
      const optimization_guide::OptimizationMetadata& metadata) {
    tab_helper()->current_url_ = url;
    bool user_enabled = profile_->GetPrefs()->GetBoolean(
        unified_consent::prefs::kUrlKeyedAnonymizedDataCollectionEnabled);
    if (user_enabled) {
      tab_helper()->OnGeminiEligibilityDecision(
          url, /*was_proactive_fetch_used=*/true,
          optimization_guide::OptimizationGuideDecision::kTrue, metadata);
    } else {
      base::flat_map<optimization_guide::proto::OptimizationType,
                     optimization_guide::OptimizationGuideDecisionWithMetadata>
          decisions;
      decisions[optimization_guide::proto::GLIC_ZERO_STATE_SUGGESTIONS] = {
          optimization_guide::OptimizationGuideDecision::kTrue, metadata};
      tab_helper()->OnGeminiEligibilityOnDemandDecision(url, decisions);
    }
  }

  void CreateOrUpdateSessionInStorage(const std::string& server_id) {
    gemini::CreateOrUpdateConversationIdPrefs(
        server_id, web_state_->GetVisibleURL().spec(), profile_->GetPrefs());
  }
};

TEST_F(GeminiTabHelperTest, TestContextualChipCommandSent) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{kPageActionMenu},
      /*disabled_features=*/{});
  GURL url("https://www.chromium.org");
  AddOptimizationGuideHint(url);

  // Check if LocationBarBadge command was sent as a response to receiving a
  // contextual cue.
  OCMExpect([mock_location_bar_badge_handler_ updateBadgeConfig:[OCMArg any]]);
  std::unique_ptr<web::FakeNavigationContext> context =
      std::make_unique<web::FakeNavigationContext>();
  context->SetHasCommitted(true);
  context->SetUrl(url);
  tab_helper()->DidFinishNavigation(web_state_.get(), context.get());
  EXPECT_OCMOCK_VERIFY(mock_location_bar_badge_handler_);
}

TEST_F(GeminiTabHelperTest, TestContextualChipCommandNotSentWhenHidden) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{kPageActionMenu},
      /*disabled_features=*/{});
  GURL url("https://www.chromium.org");
  AddOptimizationGuideHint(url);

  web_state_->WasHidden();

  OCMReject([mock_location_bar_badge_handler_ updateBadgeConfig:[OCMArg any]]);

  std::unique_ptr<web::FakeNavigationContext> context =
      std::make_unique<web::FakeNavigationContext>();
  context->SetHasCommitted(true);
  context->SetUrl(url);
  tab_helper()->DidFinishNavigation(web_state_.get(), context.get());
  EXPECT_OCMOCK_VERIFY(mock_location_bar_badge_handler_);
}

TEST_F(GeminiTabHelperTest, TestIsLastInteractionUrlDifferent_SameURL) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{kPageActionMenu}, /*disabled_features=*/{});
  GURL url("https://www.chromium.org");
  web_state_->SetCurrentURL(url);
  CreateOrUpdateSessionInStorage("server_id");
  ASSERT_FALSE(tab_helper()->IsLastInteractionUrlDifferent());
}

TEST_F(GeminiTabHelperTest, TestIsLastInteractionUrlDifferent_DifferentURL) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{kPageActionMenu}, /*disabled_features=*/{});
  GURL url1("https://www.chromium.org");
  web_state_->SetCurrentURL(url1);
  CreateOrUpdateSessionInStorage("server_id");

  GURL url2("https://www.google.com");
  web_state_->SetCurrentURL(url2);
  ASSERT_TRUE(tab_helper()->IsLastInteractionUrlDifferent());
}

TEST_F(GeminiTabHelperTest,
       TestIsLastInteractionUrlDifferent_GeminiCrossTabEnabled_SameURL) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{kPageActionMenu},
      /*disabled_features=*/{});
  GURL url("https://www.chromium.org");
  web_state_->SetCurrentURL(url);
  CreateOrUpdateSessionInStorage("server_id");
  ASSERT_FALSE(tab_helper()->IsLastInteractionUrlDifferent());
}

TEST_F(GeminiTabHelperTest,
       TestIsLastInteractionUrlDifferent_GeminiCrossTabEnabled_DifferentURL) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{kPageActionMenu},
      /*disabled_features=*/{});
  GURL url1("https://www.chromium.org");
  web_state_->SetCurrentURL(url1);
  CreateOrUpdateSessionInStorage("server_id");

  GURL url2("https://www.google.com");
  web_state_->SetCurrentURL(url2);
  ASSERT_TRUE(tab_helper()->IsLastInteractionUrlDifferent());
}

// TODO(crbug.com/430313339): Add a test for the last interaction case.
TEST_F(GeminiTabHelperTest, TestShouldShowSuggestionChips) {
  web_state_->SetCurrentURL(GURL("https://www.google.com/search?q=test"));
  ASSERT_FALSE(tab_helper()->ShouldShowSuggestionChips());

  web_state_->SetCurrentURL(GURL("https://www.not-google.com"));
  ASSERT_TRUE(tab_helper()->ShouldShowSuggestionChips());
}

TEST_F(GeminiTabHelperTest, TestDidStartNavigation_ShowsImageRemixTooltip) {
  feature_engagement::test::ScopedIphFeatureList iph_feature_list;
  iph_feature_list.InitAndEnableFeatures(
      {feature_engagement::kIPHiOSGeminiImageRemixFeature, kPageActionMenu,
       kZeroStateSuggestions});

  web_state_ = std::make_unique<web::FakeWebState>();
  web_state_->SetBrowserState(profile_.get());
  GeminiTabHelper::CreateForWebState(web_state_.get());
  tab_helper()->SetGeminiHandler(mock_gemini_handler_);
  tab_helper()->SetLocationBarBadgeCommandsHandler(
      mock_location_bar_badge_handler_);
  tab_helper()->SetHelpCommandsHandler(mock_help_handler_);
  web_state_->SetCurrentURL(GURL("https://www.chromium.org"));
  web_state_->SetContentsMimeType("text/html");
  web_state_->SetLoading(false);
  web_state_->WasShown();

  feature_engagement::Tracker* tracker = InitializeTracker();
  SimulateFirstRunRecency(tracker, 2);

  profile_->GetPrefs()->SetBoolean(
      unified_consent::prefs::kUrlKeyedAnonymizedDataCollectionEnabled, true);

  OCMExpect([mock_help_handler_
      presentInProductHelpWithType:InProductHelpType::kGeminiImageRemix]);

  AddZeroStateSuggestionsHint(web_state_->GetVisibleURL(), true);
  FlushTaskRunner();

  EXPECT_OCMOCK_VERIFY(mock_help_handler_);
}

TEST_F(GeminiTabHelperTest,
       TestDidStartNavigation_DoesNotShowImageRemixTooltip_WhenNotMSBB) {
  feature_engagement::test::ScopedIphFeatureList iph_feature_list;
  iph_feature_list.InitAndEnableFeatures(
      {feature_engagement::kIPHiOSGeminiImageRemixFeature, kPageActionMenu,
       kZeroStateSuggestions});

  web_state_ = std::make_unique<web::FakeWebState>();
  web_state_->SetBrowserState(profile_.get());
  GeminiTabHelper::CreateForWebState(web_state_.get());
  tab_helper()->SetGeminiHandler(mock_gemini_handler_);
  tab_helper()->SetLocationBarBadgeCommandsHandler(
      mock_location_bar_badge_handler_);
  tab_helper()->SetHelpCommandsHandler(mock_help_handler_);
  web_state_->SetCurrentURL(GURL("https://www.chromium.org"));
  web_state_->SetContentsMimeType("text/html");
  web_state_->SetLoading(false);
  web_state_->WasShown();

  feature_engagement::Tracker* tracker = InitializeTracker();
  SimulateFirstRunRecency(tracker, 2);

  profile_->GetPrefs()->SetBoolean(
      unified_consent::prefs::kUrlKeyedAnonymizedDataCollectionEnabled, false);

  OCMReject([mock_help_handler_
      presentInProductHelpWithType:InProductHelpType::kGeminiImageRemix]);

  AddZeroStateSuggestionsHint(web_state_->GetVisibleURL(), true);
  FlushTaskRunner();

  EXPECT_OCMOCK_VERIFY(mock_help_handler_);
}

TEST_F(GeminiTabHelperTest,
       TestImageRemixTooltip_DelayedUntilVisibleAndLoaded) {
  feature_engagement::test::ScopedIphFeatureList iph_feature_list;
  iph_feature_list.InitAndEnableFeatures(
      {feature_engagement::kIPHiOSGeminiImageRemixFeature, kPageActionMenu,
       kZeroStateSuggestions});

  web_state_ = std::make_unique<web::FakeWebState>();
  web_state_->SetBrowserState(profile_.get());
  GeminiTabHelper::CreateForWebState(web_state_.get());
  tab_helper()->SetHelpCommandsHandler(mock_help_handler_);
  web_state_->SetCurrentURL(GURL("https://www.chromium.org"));
  web_state_->SetContentsMimeType("text/html");

  // WebState is not visible and is loading by default.
  web_state_->SetLoading(true);

  feature_engagement::Tracker* tracker = InitializeTracker();
  SimulateFirstRunRecency(tracker, 2);

  profile_->GetPrefs()->SetBoolean(
      unified_consent::prefs::kUrlKeyedAnonymizedDataCollectionEnabled, true);

  // The decision arrives but the UI is not ready. IPH should not be shown.
  id early_mock_help_handler = OCMProtocolMock(@protocol(HelpCommands));
  tab_helper()->SetHelpCommandsHandler(early_mock_help_handler);
  OCMReject([early_mock_help_handler
      presentInProductHelpWithType:InProductHelpType::kGeminiImageRemix]);
  AddZeroStateSuggestionsHint(web_state_->GetVisibleURL(), true);
  FlushTaskRunner();
  EXPECT_OCMOCK_VERIFY(early_mock_help_handler);

  // Now, the tab becomes visible, but still loading.
  web_state_->WasShown();
  FlushTaskRunner();
  EXPECT_OCMOCK_VERIFY(early_mock_help_handler);

  // Now, the page finishes loading. The IPH should be triggered!
  tab_helper()->SetHelpCommandsHandler(mock_help_handler_);
  OCMExpect([mock_help_handler_
      presentInProductHelpWithType:InProductHelpType::kGeminiImageRemix]);
  web_state_->SetLoading(false);
  auto navigation_context = std::make_unique<web::FakeNavigationContext>();
  navigation_context->SetUrl(web_state_->GetVisibleURL());
  navigation_context->SetHasCommitted(true);
  tab_helper()->PageLoaded(web_state_.get(),
                           web::PageLoadCompletionStatus::SUCCESS);
  FlushTaskRunner();

  EXPECT_OCMOCK_VERIFY(mock_help_handler_);
}

TEST_F(GeminiTabHelperTest, WebStateDestroyed) {
  // Destroy the webstate.
  web_state_.reset();

  // The test passes if it doesn't crash.
}

TEST_F(GeminiTabHelperTest,
       WebStateDestroyed_DoesNotCleanUpSession_GeminiCrossTabEnabled) {
  feature_list_.InitWithFeatures({kPageActionMenu}, {});
  std::string server_id = "test_server_id";
  CreateOrUpdateSessionInStorage(server_id);
  ASSERT_EQ(gemini::GetConversationId(profile_->GetPrefs()).value(), server_id);

  // Destroy the webstate.
  web_state_.reset();

  // Create a new webstate and tab helper to check the prefs.
  web_state_ = std::make_unique<web::FakeWebState>();
  web_state_->SetBrowserState(profile_.get());
  GeminiTabHelper::CreateForWebState(web_state_.get());

  ASSERT_EQ(gemini::GetConversationId(profile_->GetPrefs()).value(), server_id);
}

TEST_F(GeminiTabHelperTest, TestGeneratePageContext) {
  web_state_->SetCurrentURL(GURL("https://example.com"));
  web_state_->SetContentsMimeType("text/html");

  tab_helper()->GeneratePageContext(base::DoNothing());

  FakePageContextWrapper* wrapper =
      fake_page_context_wrapper_factory_.last_wrapper();
  ASSERT_NE(nil, wrapper);
  EXPECT_TRUE(wrapper.shouldGetAnnotatedPageContent);
  EXPECT_TRUE(wrapper.shouldGetSnapshot);
  EXPECT_TRUE(wrapper.populateCalled);
}

// Test that PDF extraction is triggered for PDFs when the feature is enabled.
TEST_F(GeminiTabHelperTest, TestGeneratePageContext_Pdf) {
  feature_list_.InitWithFeatures(/*enabled_features=*/{kPageContextPdf},
                                 /*disabled_features=*/{});
  web_state_->SetCurrentURL(GURL("https://example.com/test.pdf"));
  web_state_->SetContentsMimeType("application/pdf");

  tab_helper()->GeneratePageContext(base::DoNothing());

  FakePageContextWrapper* wrapper =
      fake_page_context_wrapper_factory_.last_wrapper();
  ASSERT_NE(nil, wrapper);
  EXPECT_FALSE(wrapper.shouldGetAnnotatedPageContent);
  EXPECT_TRUE(wrapper.shouldGetFullPagePDF);
  EXPECT_TRUE(wrapper.shouldGetSnapshot);
  EXPECT_TRUE(wrapper.populateCalled);
}

TEST_F(GeminiTabHelperTest, TestGeneratePageContext_WaitsForLoad) {
  web_state_->SetCurrentURL(GURL("https://example.com"));
  web_state_->SetContentsMimeType("text/html");
  web_state_->SetLoading(true);

  tab_helper()->GeneratePageContext(base::DoNothing());

  // Should NOT be called immediately.
  EXPECT_EQ(nil, fake_page_context_wrapper_factory_.last_wrapper());

  // Now simulate page load finish.
  tab_helper()->PageLoaded(web_state_.get(),
                           web::PageLoadCompletionStatus::SUCCESS);

  FakePageContextWrapper* wrapper =
      fake_page_context_wrapper_factory_.last_wrapper();
  ASSERT_NE(nil, wrapper);
  EXPECT_TRUE(wrapper.shouldGetAnnotatedPageContent);
  EXPECT_TRUE(wrapper.shouldGetSnapshot);
  EXPECT_TRUE(wrapper.populateCalled);
}

TEST_F(
    GeminiTabHelperTest,
    TestDidStartNavigation_DoesNotShowImageRemixTooltip_WhenBwgNotAvailable) {
  feature_engagement::test::ScopedIphFeatureList iph_feature_list;
  iph_feature_list.InitAndEnableFeatures(
      {feature_engagement::kIPHiOSGeminiImageRemixFeature, kPageActionMenu,
       kZeroStateSuggestions});

  web_state_ = std::make_unique<web::FakeWebState>();
  web_state_->SetBrowserState(profile_.get());
  GeminiTabHelper::CreateForWebState(web_state_.get());
  tab_helper()->SetGeminiHandler(mock_gemini_handler_);
  tab_helper()->SetLocationBarBadgeCommandsHandler(
      mock_location_bar_badge_handler_);
  tab_helper()->SetHelpCommandsHandler(mock_help_handler_);
  web_state_->SetCurrentURL(GURL("https://www.chromium.org"));
  web_state_->SetContentsMimeType("text/html");

  // Disable Gemini by policy to simulate BWG not being available.
  profile_->GetPrefs()->SetInteger(prefs::kGeminiEnabledByPolicy, 1);

  feature_engagement::Tracker* tracker = InitializeTracker();
  SimulateFirstRunRecency(tracker, 2);

  profile_->GetPrefs()->SetBoolean(
      unified_consent::prefs::kUrlKeyedAnonymizedDataCollectionEnabled, true);

  AddZeroStateSuggestionsHint(web_state_->GetVisibleURL(), false);

  OCMReject([mock_help_handler_
      presentInProductHelpWithType:InProductHelpType::kGeminiImageRemix]);

  auto navigation_context = std::make_unique<web::FakeNavigationContext>();
  navigation_context->SetUrl(web_state_->GetVisibleURL());
  tab_helper()->DidStartNavigation(web_state_.get(), navigation_context.get());

  EXPECT_OCMOCK_VERIFY(mock_help_handler_);
}

TEST_F(GeminiTabHelperTest, TestForcePageContextGeneration) {
  web_state_->SetCurrentURL(GURL("https://example.com"));
  web_state_->SetContentsMimeType("text/html");
  web_state_->SetLoading(true);

  tab_helper()->GeneratePageContext(base::DoNothing());

  // Should NOT be called immediately.
  EXPECT_EQ(nil, fake_page_context_wrapper_factory_.last_wrapper());

  // Force generation.
  tab_helper()->ForcePageContextGeneration();

  ASSERT_NE(nil, fake_page_context_wrapper_factory_.last_wrapper());
  EXPECT_TRUE(fake_page_context_wrapper_factory_.last_wrapper().populateCalled);
}

TEST_F(GeminiTabHelperTest, TestGeneratePageContext_Timeout) {
  web_state_->SetCurrentURL(GURL("https://example.com"));
  web_state_->SetContentsMimeType("text/html");
  web_state_->SetLoading(true);

  tab_helper()->GeneratePageContext(base::DoNothing());

  // Should NOT be called immediately.
  EXPECT_EQ(nil, fake_page_context_wrapper_factory_.last_wrapper());

  // Fast forward by timeout.
  task_environment_.FastForwardBy(base::Seconds(3) + base::Milliseconds(100));

  ASSERT_NE(nil, fake_page_context_wrapper_factory_.last_wrapper());
  EXPECT_TRUE(fake_page_context_wrapper_factory_.last_wrapper().populateCalled);
}

// Tests that Gemini is available for a web state when the user is eligible and
// the web state is not off the record.
TEST_F(GeminiTabHelperTest, IsGeminiAvailableForWebState_WhenUserIsEligible) {
  web_state_->SetBrowserState(profile_.get());
  web_state_->SetCurrentURL(GURL("https://www.google.com"));
  web_state_->SetContentsMimeType("text/html");
  GeminiTabHelper::CreateForWebState(web_state_.get());
  EXPECT_TRUE(tab_helper()->IsGeminiAvailableForWebState());
}

// Tests that Gemini is not available for a web state when the user is not
// eligible.
TEST_F(GeminiTabHelperTest,
       IsGeminiAvailableForWebState_WhenUserIsNotEligible) {
  feature_list_.InitAndDisableFeature(kChromeNextIa);
  web_state_ = std::make_unique<web::FakeWebState>();
  web_state_->SetBrowserState(profile_.get());
  web_state_->WasShown();
  GeminiTabHelper::CreateForWebState(web_state_.get());
  EXPECT_FALSE(tab_helper()->IsGeminiAvailableForWebState());
}

// Tests that Gemini is not available for a web state when the web state is off
// the record, even on an extractable HTTPS page.
TEST_F(GeminiTabHelperTest,
       IsGeminiAvailableForWebState_WhenWebStateIsOffTheRecord) {
  feature_list_.InitAndDisableFeature(kChromeNextIa);
  SetUpOffTheRecordWebState();
  EXPECT_FALSE(tab_helper()->IsGeminiAvailableForWebState());
  EXPECT_FALSE(tab_helper()->IsGeminiChatAvailableForWebState());
}

// Tests that Gemini is not available for an off-the-record web state when
// `kChromeNextIa` is enabled.
TEST_F(
    GeminiTabHelperTest,
    IsGeminiAvailableForWebState_WhenWebStateIsOffTheRecord_ChromeNextIaEnabled) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{kChromeNextIa, kPageActionMenu},
      /*disabled_features=*/{});
  SetUpOffTheRecordWebState();
  EXPECT_FALSE(tab_helper()->IsGeminiAvailableForWebState());
  EXPECT_FALSE(tab_helper()->IsGeminiChatAvailableForWebState());
}

// Tests that Gemini is not available for an off-the-record web state when
// Gemini Live mode is active.
TEST_F(GeminiTabHelperTest,
       IsGeminiAvailableForWebState_WhenWebStateIsOffTheRecord_LiveMode) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{kPageActionMenu, kGeminiLive,
                            kEnableGeminiLiveInBottomSheet},
      /*disabled_features=*/{});
  ios::provider::SwitchToMode(ios::provider::GeminiViewMode::kLive,
                              /*animated=*/false);
  ASSERT_TRUE(IsInGeminiLiveMode());

  SetUpOffTheRecordWebState();
  EXPECT_FALSE(tab_helper()->IsGeminiAvailableForWebState());
  EXPECT_FALSE(tab_helper()->IsGeminiChatAvailableForWebState());
}

// Tests that Gemini availability handles protected URLs.
TEST_F(GeminiTabHelperTest, IsContextualEntryPointAllowed_ProtectedURL) {
  web_state_->SetBrowserState(profile_.get());
  web_state_->SetCurrentURL(GURL("https://example.com"));
  web_state_->SetContentsMimeType("text/html");
  GeminiTabHelper::CreateForWebState(web_state_.get());

  // Contextual entry points are allowed on an unprotected URL.
  ios::provider::test::SetProtectedUrlForTesting(false);
  EXPECT_TRUE(tab_helper()->IsGeminiAvailableForWebState());
  EXPECT_TRUE(tab_helper()->IsContextualEntryPointAllowed());

  // Contextual entry points are blocked on a protected URL.
  ios::provider::test::SetProtectedUrlForTesting(true);
  EXPECT_TRUE(tab_helper()->IsGeminiAvailableForWebState());
  EXPECT_FALSE(tab_helper()->IsContextualEntryPointAllowed());
}

// Tests that Gemini is not available for a web state when the URL is an AIM
// URL.
TEST_F(GeminiTabHelperTest, IsGeminiAvailableForWebState_WhenUrlIsAimUrl) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{kPageActionMenu},
      /*disabled_features=*/{kChromeNextIa});
  web_state_ = std::make_unique<web::FakeWebState>();
  web_state_->SetBrowserState(profile_.get());
  web_state_->WasShown();
  web_state_->SetCurrentURL(
      GURL("https://www.google.com/search?q=test&udm=50"));
  web_state_->SetContentsMimeType("text/html");
  GeminiTabHelper::CreateForWebState(web_state_.get());
  EXPECT_FALSE(tab_helper()->IsGeminiAvailableForWebState());
}

// Tests that Gemini is available for a web state when the URL is the Google
// home page.
TEST_F(GeminiTabHelperTest,
       IsGeminiAvailableForWebState_WhenUrlIsGoogleHomePage) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{kPageActionMenu},
      /*disabled_features=*/{});
  web_state_ = std::make_unique<web::FakeWebState>();
  web_state_->SetBrowserState(profile_.get());
  web_state_->WasShown();
  web_state_->SetCurrentURL(GURL("https://www.google.com"));
  web_state_->SetContentsMimeType("text/html");
  GeminiTabHelper::CreateForWebState(web_state_.get());
  EXPECT_TRUE(tab_helper()->IsGeminiAvailableForWebState());
}

// Tests that Gemini is available for a web state when the URL is a Google
// Search URL but not an AIM URL.
TEST_F(GeminiTabHelperTest,
       IsGeminiAvailableForWebState_WhenUrlIsNotAimUrlButIsGoogleSearch) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{kPageActionMenu},
      /*disabled_features=*/{});
  web_state_ = std::make_unique<web::FakeWebState>();
  web_state_->SetBrowserState(profile_.get());
  web_state_->WasShown();
  web_state_->SetCurrentURL(GURL("https://www.google.com/search?q=test"));
  web_state_->SetContentsMimeType("text/html");
  GeminiTabHelper::CreateForWebState(web_state_.get());
  EXPECT_TRUE(tab_helper()->IsGeminiAvailableForWebState());
}

// Tests that Gemini is available for a web state when the URL is not a Google
// Search URL and thus not an AIM URL.
TEST_F(GeminiTabHelperTest,
       IsGeminiAvailableForWebState_WhenUrlIsNotAimUrlAndNotGoogleSearch) {
  web_state_ = std::make_unique<web::FakeWebState>();
  web_state_->SetBrowserState(profile_.get());
  web_state_->WasShown();
  web_state_->SetCurrentURL(GURL("https://www.example.com"));
  web_state_->SetContentsMimeType("text/html");
  GeminiTabHelper::CreateForWebState(web_state_.get());
  EXPECT_TRUE(tab_helper()->IsGeminiAvailableForWebState());
}

// Tests that Gemini is available for a web state when the URL is a PDF.
TEST_F(GeminiTabHelperTest, IsGeminiAvailableForWebState_WhenUrlIsPdf) {
  feature_list_.InitWithFeatures(/*enabled_features=*/{kPageContextPdf},
                                 /*disabled_features=*/{});
  web_state_ = std::make_unique<web::FakeWebState>();
  web_state_->SetBrowserState(profile_.get());
  web_state_->WasShown();
  web_state_->SetCurrentURL(GURL("https://www.example.com/test.pdf"));
  web_state_->SetContentsMimeType("application/pdf");
  GeminiTabHelper::CreateForWebState(web_state_.get());
  EXPECT_TRUE(tab_helper()->IsGeminiAvailableForWebState());
}

// Tests that Gemini is available for a web state when the URL is a PDF and
// the AllPages flag is enabled.
TEST_F(GeminiTabHelperTest,
       IsGeminiAvailableForWebState_WhenUrlIsPdf_AllPagesEnabled) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{kPageActionMenu, kPageContextPdf},
      /*disabled_features=*/{});
  web_state_ = std::make_unique<web::FakeWebState>();
  web_state_->SetBrowserState(profile_.get());
  web_state_->WasShown();
  web_state_->SetCurrentURL(GURL("https://www.example.com/test.pdf"));
  web_state_->SetContentsMimeType("application/pdf");
  GeminiTabHelper::CreateForWebState(web_state_.get());
  EXPECT_TRUE(tab_helper()->IsGeminiAvailableForWebState());
}

// Tests `IsGeminiAvailableForWebState` with `kChromeNextIa` disabled.
TEST_F(GeminiTabHelperTest, IsGeminiAvailableForWebState_DefaultConfig) {
  feature_list_.InitAndDisableFeature(kChromeNextIa);
  web_state_->SetContentsMimeType("text/html");

  // Valid HTTPS URL should be available.
  web_state_->SetCurrentURL(GURL("https://www.example.com"));
  EXPECT_TRUE(tab_helper()->IsGeminiAvailableForWebState());

  // Valid HTTP URL should be available.
  web_state_->SetCurrentURL(GURL("http://www.example.com"));
  EXPECT_TRUE(tab_helper()->IsGeminiAvailableForWebState());

  // Invalid scheme (chrome) should not be available.
  web_state_->SetCurrentURL(GURL("chrome://settings"));
  EXPECT_FALSE(tab_helper()->IsGeminiAvailableForWebState());

  // Invalid scheme (about) should not be available.
  web_state_->SetCurrentURL(GURL("about:blank"));
  EXPECT_FALSE(tab_helper()->IsGeminiAvailableForWebState());

  // NTP should not be available.
  web_state_->SetCurrentURL(GURL(kChromeUINewTabURL));
  EXPECT_FALSE(tab_helper()->IsGeminiAvailableForWebState());
}

// Tests `IsGeminiAvailableForWebState` under Copresence configuration with SRP
// Check enabled.

// Tests `IsGeminiAvailableForWebState` under Copresence configuration.
TEST_F(GeminiTabHelperTest, IsGeminiAvailableForWebState_Copresence) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kPageActionMenu}, {kChromeNextIa});

  web_state_->SetContentsMimeType("text/html");

  // Valid HTTPS URL should be available.
  web_state_->SetCurrentURL(GURL("https://www.example.com"));
  EXPECT_TRUE(tab_helper()->IsGeminiAvailableForWebState());

  // NTP should not be available.
  web_state_->SetCurrentURL(GURL(kChromeUINewTabURL));
  EXPECT_FALSE(tab_helper()->IsGeminiAvailableForWebState());

  // AIM URL should not be available.
  web_state_->SetCurrentURL(
      GURL("https://www.google.com/search?q=test&udm=50"));
  EXPECT_FALSE(tab_helper()->IsGeminiAvailableForWebState());

  // SRP URL (Google Home Page) should be available.
  web_state_->SetCurrentURL(GURL("https://www.google.com"));
  EXPECT_TRUE(tab_helper()->IsGeminiAvailableForWebState());

  // SRP URL (Google Search) should be available.
  web_state_->SetCurrentURL(GURL("https://www.google.com/search?q=test"));
  EXPECT_TRUE(tab_helper()->IsGeminiAvailableForWebState());
}

// Tests that Gemini is available for the NTP when the ChromeNextIa feature
// is enabled.
TEST_F(GeminiTabHelperTest,
       IsGeminiAvailableForWebState_WhenUrlIsNtp_ChromeNextIaEnabled) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{kChromeNextIa, kPageActionMenu},
      /*disabled_features=*/{});

  web_state_->SetBrowserState(profile_.get());
  web_state_->SetCurrentURL(GURL(kChromeUINewTabURL));
  GeminiTabHelper::CreateForWebState(web_state_.get());
  EXPECT_TRUE(tab_helper()->IsGeminiAvailableForWebState());
}

// Tests that Gemini is not available for the NTP when the ChromeNextIa feature
// is disabled.
TEST_F(GeminiTabHelperTest,
       IsGeminiAvailableForWebState_WhenUrlIsNtp_ChromeNextIaDisabled) {
  feature_list_.InitWithFeatures(
      /*enabled_features=*/{kPageActionMenu},
      /*disabled_features=*/{kChromeNextIa});

  web_state_->SetBrowserState(profile_.get());
  web_state_->SetCurrentURL(GURL(kChromeUINewTabURL));
  GeminiTabHelper::CreateForWebState(web_state_.get());
  EXPECT_FALSE(tab_helper()->IsGeminiAvailableForWebState());
}

// Tests that `GetCurrentPageType` correctly categorizes NTP URLs.
TEST_F(GeminiTabHelperTest, GetCurrentPageType_Ntp) {
  web_state_->SetCurrentURL(GURL(kChromeUINewTabURL));
  EXPECT_EQ(tab_helper()->GetCurrentPageType(),
            IOSGeminiInvocationPageType::kNewTabPage);
}

// Tests that `GetCurrentPageType` correctly categorizes Chrome internal URLs.
TEST_F(GeminiTabHelperTest, GetCurrentPageType_ChromeInternal) {
  web_state_->SetCurrentURL(GURL("chrome://settings"));
  EXPECT_EQ(tab_helper()->GetCurrentPageType(),
            IOSGeminiInvocationPageType::kChromeInternalOther);
}

// Tests that `GetCurrentPageType` correctly categorizes PDF documents.
TEST_F(GeminiTabHelperTest, GetCurrentPageType_Pdf) {
  feature_list_.InitWithFeatures(/*enabled_features=*/{kPageContextPdf},
                                 /*disabled_features=*/{});
  web_state_->SetCurrentURL(GURL("https://www.example.com/test.pdf"));
  web_state_->SetContentsMimeType("application/pdf");
  EXPECT_EQ(tab_helper()->GetCurrentPageType(),
            IOSGeminiInvocationPageType::kPdfDocument);
}

// Tests that `GetCurrentPageType` correctly categorizes extractable HTML pages.
TEST_F(GeminiTabHelperTest, GetCurrentPageType_ExtractableWebPage_Html) {
  web_state_->SetCurrentURL(GURL("https://www.example.com"));
  web_state_->SetContentsMimeType("text/html");
  EXPECT_EQ(tab_helper()->GetCurrentPageType(),
            IOSGeminiInvocationPageType::kExtractableWebPage);
}

// Tests that `GetCurrentPageType` correctly categorizes extractable images.
TEST_F(GeminiTabHelperTest, GetCurrentPageType_ExtractableWebPage_Image) {
  web_state_->SetCurrentURL(GURL("https://www.example.com/image.png"));
  web_state_->SetContentsMimeType("image/png");
  EXPECT_EQ(tab_helper()->GetCurrentPageType(),
            IOSGeminiInvocationPageType::kExtractableWebPage);
}

// Tests that `GetCurrentPageType` correctly categorizes other non-extractable
// content.
TEST_F(GeminiTabHelperTest, GetCurrentPageType_Other) {
  web_state_->SetCurrentURL(GURL("https://www.example.com/file.bin"));
  web_state_->SetContentsMimeType("application/octet-stream");
  EXPECT_EQ(tab_helper()->GetCurrentPageType(),
            IOSGeminiInvocationPageType::kOtherNonExtractable);
}

// Tests that `GetPartialPageContext` returns a blocked state on the NTP.
TEST_F(GeminiTabHelperTest, GetPartialPageContext_Ntp) {
  web_state_->SetBrowserState(profile_.get());
  web_state_->SetCurrentURL(GURL(kChromeUINewTabURL));
  GeminiTabHelper::CreateForWebState(web_state_.get());

  struct TestResult {
    GeminiPageContext* context = nil;
  };
  TestResult result;
  tab_helper()->GeneratePageContext(base::BindRepeating(
      [](TestResult* tr, GeminiPageContext* response) {
        tr->context = response;
      },
      &result));

  ASSERT_NE(result.context, nil);
  EXPECT_EQ(result.context.geminiPageContextComputationState,
            ios::provider::GeminiPageContextComputationState::kBlocked);
}

// Tests that `GetPartialPageContext` populates `modelQualityClientID` when the
// feature is enabled.
TEST_F(GeminiTabHelperTest,
       GetPartialPageContext_PopulatesModelQualityClientIDWhenEnabled) {
  feature_list_.InitWithFeatures({kGeminiModelQualityClientID, kPageActionMenu},
                                 {});
  MarkPrimaryAccountAsConsumer();
  web_state_->SetCurrentURL(GURL("https://example.com"));

  GeminiPageContext* context = tab_helper()->GetPartialPageContext();
  ASSERT_NE(context, nil);
  EXPECT_NSEQ(context.modelQualityClientID,
              base::SysUTF8ToNSString(
                  optimization_guide::GetOrCreateGlicModelQualityClientId(
                      GetApplicationContext()->GetLocalState())));
}

// Tests that `GetPartialPageContext` does not populate `modelQualityClientID`
// when the feature is disabled.
TEST_F(GeminiTabHelperTest,
       GetPartialPageContext_DoesNotPopulateModelQualityClientIDWhenDisabled) {
  feature_list_.InitWithFeatures({kPageActionMenu},
                                 {kGeminiModelQualityClientID});
  MarkPrimaryAccountAsConsumer();
  web_state_->SetCurrentURL(GURL("https://example.com"));

  GeminiPageContext* context = tab_helper()->GetPartialPageContext();
  ASSERT_NE(context, nil);
  EXPECT_EQ(context.modelQualityClientID, nil);
}
