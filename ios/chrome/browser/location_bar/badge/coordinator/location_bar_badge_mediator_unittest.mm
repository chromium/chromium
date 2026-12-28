// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/location_bar/badge/coordinator/location_bar_badge_mediator.h"

#import <memory>
#import <string>
#import <vector>

#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/time/time.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/feature_engagement/test/scoped_iph_feature_list.h"
#import "components/feature_engagement/test/test_tracker.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#import "components/signin/public/identity_manager/identity_test_environment.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "ios/chrome/browser/contextual_panel/model/contextual_panel_item_type.h"
#import "ios/chrome/browser/contextual_panel/model/contextual_panel_model.h"
#import "ios/chrome/browser/contextual_panel/model/contextual_panel_tab_helper.h"
#import "ios/chrome/browser/contextual_panel/model/contextual_panel_tab_helper_observer.h"
#import "ios/chrome/browser/contextual_panel/sample/model/sample_panel_item_configuration.h"
#import "ios/chrome/browser/contextual_panel/utils/contextual_panel_metrics.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/test/test_fullscreen_controller.h"
#import "ios/chrome/browser/infobars/model/infobar_badge_tab_helper.h"
#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_browser_agent.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_capabilities_manager_factory.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_factory.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_tab_helper.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/contextual_cueing_tab_helper.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/location_bar/badge/coordinator/location_bar_badge_mediator_delegate.h"
#import "ios/chrome/browser/location_bar/badge/model/badge_type.h"
#import "ios/chrome/browser/location_bar/badge/model/location_bar_badge_configuration.h"
#import "ios/chrome/browser/location_bar/badge/ui/location_bar_badge_consumer.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service_factory.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/contextual_panel_entrypoint_iph_commands.h"
#import "ios/chrome/browser/shared/public/commands/contextual_sheet_commands.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/browser/sync/model/mock_sync_service_utils.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/url_loading/model/fake_url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_browser_state.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state_observer_bridge.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {
NSString* const kTestAccessibilityLabel = @"testBadge";
constexpr char kLocationBarBadgeShownHistogram[] = "IOS.LocationBar.BadgeShown";
constexpr base::TimeDelta kChipExpandDelay = base::Seconds(2);
}  // namespace

// Test fake to allow easier triggering of ContextualPanelTabHelperObserver
// methods.
class FakeContextualPanelTabHelper : public ContextualPanelTabHelper {
 public:
  explicit FakeContextualPanelTabHelper(
      web::WebState* web_state,
      std::map<ContextualPanelItemType, raw_ptr<ContextualPanelModel>> models)
      : ContextualPanelTabHelper(web_state, models) {}

  static void CreateForWebState(
      web::WebState* web_state,
      std::map<ContextualPanelItemType, raw_ptr<ContextualPanelModel>> models) {
    web_state->SetUserData(
        UserDataKey(),
        std::make_unique<FakeContextualPanelTabHelper>(web_state, models));
  }

  void AddObserver(ContextualPanelTabHelperObserver* observer) override {
    ContextualPanelTabHelper::AddObserver(observer);
    observers_.AddObserver(observer);
  }
  void RemoveObserver(ContextualPanelTabHelperObserver* observer) override {
    ContextualPanelTabHelper::RemoveObserver(observer);
    observers_.RemoveObserver(observer);
  }

  void CallContextualPanelTabHelperDestroyed() {
    for (auto& observer : observers_) {
      observer.ContextualPanelTabHelperDestroyed(this);
    }
  }

  void CallContextualPanelHasNewData(
      std::vector<base::WeakPtr<ContextualPanelItemConfiguration>>
          item_configurations) {
    for (auto& observer : observers_) {
      observer.ContextualPanelHasNewData(this, item_configurations);
    }
  }

  base::WeakPtr<ContextualPanelItemConfiguration> GetFirstCachedConfig()
      override {
    return !configs_.empty() ? configs_[0]->weak_ptr_factory.GetWeakPtr()
                             : nullptr;
  }

  // Helper to add configs to the front of the Fake tab helper cached
  // `configs_`.
  void AddToCachedConfigs(
      std::unique_ptr<SamplePanelItemConfiguration> configuration) {
    configs_.insert(configs_.begin(), std::move(configuration));
  }

  base::ObserverList<ContextualPanelTabHelperObserver, true> observers_;
  std::vector<std::unique_ptr<ContextualPanelItemConfiguration>> configs_;
};

// Exposes `CRWWebStateObserver` conformance on `LocationBarBadgeMediator`.
@interface LocationBarBadgeMediator (Testing) <CRWWebStateObserver>
@end

// Test fixture for LocationBarBadgeMediator.
class LocationBarBadgeMediatorTest : public PlatformTest {
 protected:
  explicit LocationBarBadgeMediatorTest(
      std::vector<base::test::FeatureRef> enabled_features =
          {kPageActionMenu, kLocationBarBadgeMigration},
      std::vector<base::test::FeatureRef> disabled_features = {}) {
    scoped_feature_list_.InitWithFeatures(enabled_features, disabled_features);

    iph_feature_list_.InitAndEnableFeatures(
        {feature_engagement::kIPHiOSContextualPanelSampleModelFeature});

    // Set up test factories.
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<
                testing::NiceMock<feature_engagement::test::MockTracker>>));
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateMockSyncService));
    builder.AddTestingFactory(
        OptimizationGuideServiceFactory::GetInstance(),
        OptimizationGuideServiceFactory::GetDefaultFactory());

    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));
    SetUpPrefs(profile_->GetPrefs());
    browser_ = std::make_unique<TestBrowser>(profile_);
    tracker_ = static_cast<feature_engagement::test::MockTracker*>(
        feature_engagement::TrackerFactory::GetForProfile(profile_));
    web_state_list_ = browser_->GetWebStateList();

    // Insert an initial active tab with Gemini eligibility and tab helpers.
    InsertAndActivateTab();

    // Seed fullscreen and URL loading agents to satisfy the
    // `GeminiBrowserAgent` dependencies without crashing.
    FullscreenBrowserAgent::CreateForBrowser(browser_.get());
    TestFullscreenController::CreateForBrowser(browser_.get());
    UrlLoadingNotifierBrowserAgent::CreateForBrowser(browser_.get());
    FakeUrlLoadingBrowserAgent::InjectForBrowser(browser_.get());
    GeminiBrowserAgent::CreateForBrowser(
        browser_.get(), IdentityManagerFactory::GetForProfile(profile_.get()),
        AuthenticationServiceFactory::GetForProfile(profile_.get()),
        feature_engagement::TrackerFactory::GetForProfile(profile_.get()),
        GeminiCapabilitiesManagerFactory::GetForProfile(profile_.get()));

    mediator_ = [[LocationBarBadgeMediator alloc]
        initWithWebStateList:web_state_list_
                     tracker:feature_engagement::TrackerFactory::GetForProfile(
                                 profile_)
                 prefService:profile_->GetPrefs()
               geminiService:GeminiServiceFactory::GetForProfile(profile_)
          geminiBrowserAgent:GeminiBrowserAgent::FromBrowser(browser_.get())];
    mediator_.active = YES;
    SignInAndSetCapability(true);

    mock_consumer_ = OCMProtocolMock(@protocol(LocationBarBadgeConsumer));
    mediator_.consumer = mock_consumer_;
    mock_delegate_ =
        OCMProtocolMock(@protocol(LocationBarBadgeMediatorDelegate));
    mediator_.delegate = mock_delegate_;

    mock_contextual_sheet_handler_ =
        OCMProtocolMock(@protocol(ContextualSheetCommands));
    mock_entrypoint_iph_handler_ =
        OCMProtocolMock(@protocol(ContextualPanelEntrypointIPHCommands));
    mediator_.contextualSheetHandler = mock_contextual_sheet_handler_;
    mediator_.entrypointHelpHandler = mock_entrypoint_iph_handler_;
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_contextual_sheet_handler_
                     forProtocol:@protocol(ContextualSheetCommands)];
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_entrypoint_iph_handler_
                     forProtocol:@protocol(
                                     ContextualPanelEntrypointIPHCommands)];
  }

  void TearDown() override {
    [mediator_ disconnect];
    mediator_ = nil;
    mock_consumer_ = nil;
    mock_delegate_ = nil;
    mock_contextual_sheet_handler_ = nil;
    mock_entrypoint_iph_handler_ = nil;
    mock_gemini_handler_ = nil;
    tracker_ = nullptr;
    web_state_list_ = nullptr;
    browser_.reset();
    profile_ = nullptr;
    PlatformTest::TearDown();
  }

  void SetUpPrefs(PrefService* pref_service) {
    pref_service->SetInteger(prefs::kGeminiEnabledByPolicy, 0);
    pref_service->SetBoolean(prefs::kAIHubEligibilityTriggered, false);
    pref_service->SetBoolean(prefs::kIOSBwgConsent, true);
  }

  // Signs in a user and sets their model execution capability.
  void SignInAndSetCapability(bool capability) {
    FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
    FakeSystemIdentityManager* system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    system_identity_manager->AddIdentity(identity);

    AuthenticationService* auth_service =
        AuthenticationServiceFactory::GetForProfile(profile_);
    auth_service->SignIn(identity, signin_metrics::AccessPoint::kStartPage);

    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile_);
    AccountInfo account_info =
        identity_manager->FindExtendedAccountInfoByAccountId(
            identity_manager->GetPrimaryAccountId(
                signin::ConsentLevel::kSignin));
    AccountCapabilitiesTestMutator mutator(&account_info);
    mutator.set_can_use_model_execution_features(capability);
    mutator.set_can_use_gemini_in_chrome(capability);

    signin::UpdateAccountInfoForAccount(identity_manager, account_info);
  }

  // Creates a test badge configuration.
  LocationBarBadgeConfiguration* CreateBadgeConfiguration(
      LocationBarBadgeType badge_type) {
    return [[LocationBarBadgeConfiguration alloc]
         initWithBadgeType:badge_type
        accessibilityLabel:kTestAccessibilityLabel
                badgeImage:[[UIImage alloc] init]];
  }

  // Sets up OCMocks for Gemini contextual cue chip criteria.
  void AllowGeminiChipToShow(bool show_gemini_chip,
                             bool trigger_help_ui,
                             bool badge_is_visible) {
    EXPECT_CALL(*tracker_, WouldTriggerHelpUI(testing::_))
        .WillRepeatedly(testing::Return(trigger_help_ui));
    OCMExpect([mock_consumer_ isBadgeVisible]).andReturn(badge_is_visible);
    if (!show_gemini_chip) {
      // Triggers an early return, so no badge should be shown.
      OCMReject([mock_consumer_ showBadge]);
    }
  }

  void MockValidChipCheck() {
    OCMExpect([mock_consumer_ expandBadgeContainer]);
    OCMStub([mock_delegate_ canShowChip:[OCMArg any]]).andReturn(YES);
    EXPECT_CALL(*tracker_, ShouldTriggerHelpUI(testing::_))
        .WillRepeatedly(testing::Return(true));
  }

  // Sets a contextual cue with `prompt` on the `ContextualCueingTabHelper` of
  // the active `WebState` and returns the tab helper, or `nullptr` if
  // unavailable.
  contextual_cueing::ContextualCueingTabHelper* SetContextualCuePrompt(
      const std::string& prompt) {
    web::WebState* active_web_state = web_state_list_->GetActiveWebState();
    contextual_cueing::ContextualCueingTabHelper* tab_helper =
        active_web_state
            ? contextual_cueing::ContextualCueingTabHelper::FromWebState(
                  active_web_state)
            : nullptr;
    if (!tab_helper) {
      return nullptr;
    }
    optimization_guide::proto::ContextualCue cue;
    cue.mutable_gemini_in_chrome_surface()->set_prompt(prompt);
    tab_helper->SetContextualCueForTesting(std::move(cue));
    return tab_helper;
  }

  // Sets a contextual cue with `prompt` on the active `WebState` and begins cue
  // presentation on the Feature Engagement Tracker. Returns the tab helper on
  // success, or `nullptr` if unavailable or presentation fails.
  contextual_cueing::ContextualCueingTabHelper* BeginContextualCuePresentation(
      const std::string& prompt) {
    contextual_cueing::ContextualCueingTabHelper* tab_helper =
        SetContextualCuePrompt(prompt);
    if (!tab_helper) {
      return nullptr;
    }
    EXPECT_CALL(*tracker_,
                ShouldTriggerHelpUI(testing::Ref(
                    feature_engagement::kIPHiOSGeminiContextualCueChip)))
        .WillOnce(testing::Return(true));
    return tab_helper->BeginCuePresentation() ? tab_helper : nullptr;
  }

  // Creates a badge configuration for `badge_type` and passes it to
  // `updateBadgeConfig:`.
  LocationBarBadgeConfiguration* ShowBadge(LocationBarBadgeType badge_type) {
    LocationBarBadgeConfiguration* config =
        CreateBadgeConfiguration(badge_type);
    [mediator_ updateBadgeConfig:config];
    return config;
  }

  // Inserts a new tab with the tab helpers the mediator uses.
  web::FakeWebState* InsertTab(WebStateList::InsertionParams params) {
    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetBrowserState(profile_.get());
    web_state->SetCurrentURL(GURL("https://www.google.com"));
    web_state->SetContentsMimeType("text/html");
    web_state->WasShown();
    FakeContextualPanelTabHelper::CreateForWebState(web_state.get(), {});
    InfoBarManagerImpl::CreateForWebState(web_state.get());
    InfobarBadgeTabHelper::CreateForWebState(web_state.get());
    GeminiTabHelper::CreateForWebState(web_state.get());
    contextual_cueing::ContextualCueingTabHelper::CreateForWebState(
        web_state.get());
    web::FakeWebState* raw_web_state = web_state.get();
    web_state_list_->InsertWebState(std::move(web_state), params);
    return raw_web_state;
  }

  // Inserts and activates a new tab with the tab helpers the mediator uses.
  web::FakeWebState* InsertAndActivateTab() {
    return InsertTab(WebStateList::InsertionParams::Automatic().Activate());
  }

  // Returns the `GeminiTabHelper` for the active `WebState`, or `nullptr` if
  // there is no active `WebState`.
  GeminiTabHelper* ActiveGeminiTabHelper() {
    web::WebState* active_web_state = web_state_list_->GetActiveWebState();
    return active_web_state ? GeminiTabHelper::FromWebState(active_web_state)
                            : nullptr;
  }

  // Returns an Ask Gemini cue chip configuration with chip text.
  LocationBarBadgeConfiguration* CreateAskGeminiCueConfig() {
    LocationBarBadgeConfiguration* config = CreateBadgeConfiguration(
        LocationBarBadgeType::kGeminiContextualCueChip);
    config.badgeText = kTestAccessibilityLabel;
    return config;
  }

  // Shows the chip of a server-driven contextual cue on the active tab and
  // returns its config.
  LocationBarBadgeConfiguration* ShowServerContextualCueChip() {
    LocationBarBadgeConfiguration* config = CreateBadgeConfiguration(
        LocationBarBadgeType::kGeminiServerContextualCueChip);
    config.badgeText = kTestAccessibilityLabel;
    [mediator_ updateBadgeConfig:config];
    return config;
  }

  // Shows the Ask Gemini cue badge on the active tab and returns its config.
  LocationBarBadgeConfiguration* ShowAskGeminiCue() {
    EXPECT_CALL(*tracker_,
                ShouldTriggerHelpUI(testing::Ref(
                    feature_engagement::kIPHiOSGeminiContextualCueChip)))
        .WillOnce(testing::Return(true));
    LocationBarBadgeConfiguration* config = CreateAskGeminiCueConfig();
    [mediator_ updateBadgeConfig:config];
    return config;
  }

  // Fires the promo timer so the active badge expands into a chip.
  void ExpandActiveChip() {
    OCMStub([mock_delegate_ canShowChip:[OCMArg any]]).andReturn(YES);
    task_environment_.FastForwardBy(kChipExpandDelay);
  }

  // Restores prefs (`ClearConsentPref()` runs during `FastForwardBy()`) and
  // clears the cooldown timestamp so an unexpanded cue can show on the active
  // tab.
  void ResetPrefsAndShowAskGeminiCue() {
    PrefService* prefs = profile_->GetPrefs();
    SetUpPrefs(prefs);
    prefs->ClearPref(prefs::kLastGeminiContextualChipDisplayedTimestamp);
    ShowAskGeminiCue();
  }

  // Expects the Ask Gemini cue Feature Engagement Tracker promo to dismiss.
  void ExpectGeminiCueDismissed() {
    EXPECT_CALL(*tracker_,
                Dismissed(testing::Ref(
                    feature_engagement::kIPHiOSGeminiContextualCueChip)));
  }

  web::WebTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  signin::IdentityTestEnvironment identity_test_env_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  std::unique_ptr<TestBrowser> browser_;
  raw_ptr<WebStateList> web_state_list_ = nullptr;
  raw_ptr<feature_engagement::test::MockTracker> tracker_ = nullptr;
  LocationBarBadgeMediator* mediator_ = nil;
  id mock_gemini_handler_ = nil;
  id mock_consumer_ = nil;
  id mock_delegate_ = nil;
  base::test::ScopedFeatureList scoped_feature_list_;
  feature_engagement::test::ScopedIphFeatureList iph_feature_list_;
  id mock_contextual_sheet_handler_ = nil;
  id mock_entrypoint_iph_handler_ = nil;
};

// Tests that the consumer is updated when the badge configuration is updated.
TEST_F(LocationBarBadgeMediatorTest, TestBadgeUpdateRequest) {
  OCMExpect([mock_consumer_ showBadge]);

  LocationBarBadgeConfiguration* config =
      CreateBadgeConfiguration(LocationBarBadgeType::kReaderMode);
  [mediator_ updateBadgeConfig:config];
  EXPECT_OCMOCK_VERIFY(mock_consumer_);
}

// Tests that badge isn't shown if a badge is already visible.
TEST_F(LocationBarBadgeMediatorTest, TestCurrentVisibleBadge) {
  OCMExpect([mock_consumer_ isBadgeVisible]).andReturn(true);
  OCMReject([mock_consumer_ setBadgeConfig:[OCMArg any]]);

  LocationBarBadgeConfiguration* config =
      CreateBadgeConfiguration(LocationBarBadgeType::kReaderMode);
  [mediator_ updateBadgeConfig:config];
  EXPECT_OCMOCK_VERIFY(mock_consumer_);
}

// Tests that an Ask Gemini cue update while another badge is already visible
// does not trigger Feature Engagement Tracker state or suppress contextual
// panel entrypoints.
TEST_F(LocationBarBadgeMediatorTest,
       IgnoresAskGeminiCueWhenBadgeAlreadyVisible) {
  GeminiTabHelper* tab_gemini = ActiveGeminiTabHelper();
  ASSERT_TRUE(tab_gemini);
  ASSERT_FALSE(tab_gemini->ShouldPreventContextualPanelEntryPoint());

  OCMExpect([mock_consumer_ isBadgeVisible]).andReturn(YES);
  OCMReject([mock_consumer_ setBadgeConfig:[OCMArg any]]);
  OCMReject([mock_consumer_ showBadge]);
  EXPECT_CALL(*tracker_, ShouldTriggerHelpUI(testing::_)).Times(0);

  [mediator_
      updateBadgeConfig:CreateBadgeConfiguration(
                            LocationBarBadgeType::kGeminiContextualCueChip)];

  testing::Mock::VerifyAndClearExpectations(tracker_);
  EXPECT_OCMOCK_VERIFY(mock_consumer_);
  EXPECT_FALSE(tab_gemini->ShouldPreventContextualPanelEntryPoint());
}

// Tests that the consumer is updated when the color is updated for IPH.
TEST_F(LocationBarBadgeMediatorTest, UpdateColorForIPH) {
  OCMExpect([mock_consumer_ highlightBadge:YES]);
  [mediator_ updateColorForIPH];
  EXPECT_OCMOCK_VERIFY(mock_consumer_);
}

// Tests that the consumer is updated when the IPH is dismissed.
TEST_F(LocationBarBadgeMediatorTest, DismissIPHAnimated) {
  OCMExpect([mock_consumer_ highlightBadge:NO]);
  [mediator_ dismissIPHAnimated:YES];
  EXPECT_OCMOCK_VERIFY(mock_consumer_);
}

// Tests that the delegate is notified when the label is centered.
TEST_F(LocationBarBadgeMediatorTest,
       SetLocationBarLabelCenteredBetweenContent) {
  OCMExpect([mock_delegate_ setLocationBarLabelCenteredBetweenContent:mediator_
                                                             centered:YES]);
  [mediator_ setLocationBarLabelCenteredBetweenContent:YES];
  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

// Tests that the timestamp pref is updated when the Gemini contextual cue chip
// is shown.
TEST_F(LocationBarBadgeMediatorTest, TestGeminiContextualChipTimestampUpdated) {
  AllowGeminiChipToShow(/*show_gemini_chip=*/true, /*trigger_help_ui=*/true,
                        /*badge_is_visible=*/false);
  LocationBarBadgeConfiguration* config =
      CreateBadgeConfiguration(LocationBarBadgeType::kGeminiContextualCueChip);
  config.badgeText = kTestAccessibilityLabel;
  MockValidChipCheck();

  [mediator_ updateBadgeConfig:config];
  task_environment_.FastForwardBy(base::Seconds(3));

  EXPECT_NE(base::Time(),
            profile_->GetPrefs()->GetTime(
                prefs::kLastGeminiContextualChipDisplayedTimestamp));
  EXPECT_OCMOCK_VERIFY(mock_consumer_);
}

// Tests that tapping the chip of a server-driven contextual cue cleans up the
// chip state before starting Gemini with the cue entry point and prompt, and
// records the cue as clicked.
TEST_F(LocationBarBadgeMediatorTest, TestGeminiChipTapped) {
  const base::HistogramTester histogram_tester;
  ASSERT_TRUE(BeginContextualCuePresentation("Summarize this page"));
  GeminiTabHelper* tab_gemini = ActiveGeminiTabHelper();
  ASSERT_TRUE(tab_gemini);

  LocationBarBadgeConfiguration* config = CreateBadgeConfiguration(
      LocationBarBadgeType::kGeminiServerContextualCueChip);
  config.badgeText = kTestAccessibilityLabel;
  [mediator_ updateBadgeConfig:config];
  ASSERT_TRUE(tab_gemini->ShouldPreventContextualPanelEntryPoint());

  OCMExpect([mock_delegate_
                  locationBarBadgeMediator:mediator_
      startGeminiEntryFlowWithStartupState:[OCMArg checkWithBlock:^BOOL(
                                                       GeminiStartupState*
                                                           state) {
        return !tab_gemini->ShouldPreventContextualPanelEntryPoint() &&
               state.entryPoint == gemini::EntryPoint::ContextualCueChip &&
               [state.prepopulatedPrompt
                   isEqualToString:@"Summarize this page"] &&
               state.shouldAutoSubmit == NO;
      }]]);

  EXPECT_CALL(
      *tracker_,
      NotifyEvent(feature_engagement::events::kIOSGeminiContextualCueChipUsed));
  [mediator_ badgeTapped:config];

  EXPECT_OCMOCK_VERIFY(mock_delegate_);
  histogram_tester.ExpectTotalCount(kContextualCueInteractionHistogram, 1);
}

// Tests that the chip of a server-driven contextual cue is shown and expanded
// regardless of the "Ask Gemini" chip criteria, is reported with its own badge
// type, and does not update the "Ask Gemini" chip timestamp pref.
TEST_F(LocationBarBadgeMediatorTest, TestGeminiServerContextualCueChipShown) {
  const base::HistogramTester histogram_tester;
  // The "Ask Gemini" chip would not show: the floaty is invoked.
  GeminiBrowserAgent::FromBrowser(browser_.get())->SetContainerInvoked(true);
  OCMExpect([mock_consumer_ isBadgeVisible]).andReturn(NO);
  OCMExpect([mock_consumer_ showBadge]);
  OCMExpect([mock_consumer_ expandBadgeContainer]);
  OCMStub([mock_delegate_ canShowChip:[OCMArg any]]).andReturn(YES);

  LocationBarBadgeConfiguration* config = CreateBadgeConfiguration(
      LocationBarBadgeType::kGeminiServerContextualCueChip);
  config.badgeText = kTestAccessibilityLabel;
  [mediator_ updateBadgeConfig:config];
  task_environment_.FastForwardBy(base::Seconds(3));

  EXPECT_OCMOCK_VERIFY(mock_consumer_);
  histogram_tester.ExpectUniqueSample(
      kLocationBarBadgeShownHistogram,
      LocationBarBadgeType::kGeminiServerContextualCueChip, 1);
  EXPECT_EQ(base::Time(),
            profile_->GetPrefs()->GetTime(
                prefs::kLastGeminiContextualChipDisplayedTimestamp));
}

// Tests that an inactive mediator ignores server-driven contextual cue chip
// updates so hidden location bars do not double-count `BadgeShown` or arm
// duplicate expand/collapse timers.
TEST_F(LocationBarBadgeMediatorTest,
       TestGeminiServerContextualCueChipIgnoredWhenInactive) {
  const base::HistogramTester histogram_tester;
  GeminiTabHelper* tab_gemini = ActiveGeminiTabHelper();
  ASSERT_TRUE(tab_gemini);
  ASSERT_FALSE(tab_gemini->ShouldPreventContextualPanelEntryPoint());

  mediator_.active = NO;
  OCMExpect([mock_consumer_ isBadgeVisible]).andReturn(NO);
  OCMReject([mock_consumer_ setBadgeConfig:[OCMArg any]]);
  OCMReject([mock_consumer_ showBadge]);
  OCMReject([mock_consumer_ expandBadgeContainer]);
  OCMStub([mock_delegate_ canShowChip:[OCMArg any]]).andReturn(YES);

  ShowServerContextualCueChip();
  task_environment_.FastForwardBy(base::Seconds(3));

  EXPECT_OCMOCK_VERIFY(mock_consumer_);
  EXPECT_FALSE(tab_gemini->ShouldPreventContextualPanelEntryPoint());
  histogram_tester.ExpectTotalCount(kLocationBarBadgeShownHistogram, 0);
}

// Tests that tapping the "Ask Gemini" chip cleans up its state before starting
// Gemini with its own entry point and no prompt, and does not record a click
// for the contextual cue presented on the same page.
TEST_F(LocationBarBadgeMediatorTest, TestAskGeminiChipTapped) {
  const base::HistogramTester histogram_tester;
  contextual_cueing::ContextualCueingTabHelper* tab_helper =
      BeginContextualCuePresentation("Summarize this page");
  ASSERT_TRUE(tab_helper);
  GeminiTabHelper* tab_gemini = ActiveGeminiTabHelper();
  ASSERT_TRUE(tab_gemini);

  LocationBarBadgeConfiguration* config = ShowAskGeminiCue();
  ASSERT_TRUE(tab_gemini->ShouldPreventContextualPanelEntryPoint());

  bool fet_dismissed = false;
  bool* fet_dismissed_ptr = &fet_dismissed;
  EXPECT_CALL(*tracker_,
              Dismissed(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .WillOnce(testing::Assign(fet_dismissed_ptr, true));
  OCMExpect([mock_delegate_
                  locationBarBadgeMediator:mediator_
      startGeminiEntryFlowWithStartupState:[OCMArg checkWithBlock:^BOOL(
                                                       GeminiStartupState*
                                                           state) {
        return *fet_dismissed_ptr &&
               !tab_gemini->ShouldPreventContextualPanelEntryPoint() &&
               state.entryPoint == gemini::EntryPoint::OmniboxChip &&
               state.prepopulatedPrompt == nil && state.shouldAutoSubmit == NO;
      }]]);

  EXPECT_CALL(
      *tracker_,
      NotifyEvent(feature_engagement::events::kIOSGeminiContextualCueChipUsed));
  [mediator_ badgeTapped:config];
  testing::Mock::VerifyAndClearExpectations(tracker_);
  EXPECT_OCMOCK_VERIFY(mock_delegate_);
  EXPECT_FALSE(tab_gemini->ShouldPreventContextualPanelEntryPoint());
  histogram_tester.ExpectTotalCount(kContextualCueInteractionHistogram, 0);
  EXPECT_TRUE(tab_helper->HasActiveCuePresentationForTesting());
}

// Tests that hideBadgeForType hides the badge when the current badge type
// matches, and ignores when it does not match.
TEST_F(LocationBarBadgeMediatorTest, TestHideBadgeForType) {
  GeminiTabHelper* tab_gemini = ActiveGeminiTabHelper();
  ASSERT_TRUE(tab_gemini);
  LocationBarBadgeConfiguration* config =
      CreateBadgeConfiguration(LocationBarBadgeType::kGeminiContextualCueChip);
  config.badgeText = kTestAccessibilityLabel;
  AllowGeminiChipToShow(/*show_gemini_chip=*/true, /*trigger_help_ui=*/true,
                        /*badge_is_visible=*/false);
  MockValidChipCheck();
  [mediator_ updateBadgeConfig:config];
  task_environment_.FastForwardBy(base::Seconds(3));
  EXPECT_OCMOCK_VERIFY(mock_consumer_);
  ASSERT_TRUE(tab_gemini->ShouldPreventContextualPanelEntryPoint());

  // Calling hide for an unrelated badge type should not hide the badge.
  [[mock_consumer_ reject] hideBadge];
  [mediator_ hideBadgeForType:LocationBarBadgeType::kReaderMode];
  EXPECT_OCMOCK_VERIFY(mock_consumer_);
  EXPECT_TRUE(tab_gemini->ShouldPreventContextualPanelEntryPoint());

  // Reset consumer to clear previous reject expectation before testing hide.
  mock_consumer_ = OCMProtocolMock(@protocol(LocationBarBadgeConsumer));
  mediator_.consumer = mock_consumer_;

  // Calling hide for the matching badge type hides the badge.
  OCMExpect([mock_consumer_ hideBadge]);
  ExpectGeminiCueDismissed();
  [mediator_ hideBadgeForType:LocationBarBadgeType::kGeminiContextualCueChip];
  testing::Mock::VerifyAndClearExpectations(tracker_);
  EXPECT_OCMOCK_VERIFY(mock_consumer_);
  EXPECT_FALSE(tab_gemini->ShouldPreventContextualPanelEntryPoint());
}
// Tests that the Gemini contextual cue chip is not shown if it was recently
// displayed.
TEST_F(LocationBarBadgeMediatorTest, TestGeminiChipNotShownIfTooRecent) {
  // Expect the badge to be shown and metrics logged the first time.
  AllowGeminiChipToShow(/*show_gemini_chip=*/true, /*trigger_help_ui=*/true,
                        /*badge_is_visible=*/false);
  LocationBarBadgeConfiguration* config =
      CreateBadgeConfiguration(LocationBarBadgeType::kGeminiContextualCueChip);
  config.badgeText = kTestAccessibilityLabel;
  MockValidChipCheck();

  [mediator_ updateBadgeConfig:config];
  task_environment_.FastForwardBy(base::Seconds(3));

  EXPECT_NE(base::Time(),
            profile_->GetPrefs()->GetTime(
                prefs::kLastGeminiContextualChipDisplayedTimestamp));
  EXPECT_OCMOCK_VERIFY(mock_consumer_);

  // Simulate that the timestamp check fails, causing badge to not show.
  AllowGeminiChipToShow(/*show_gemini_chip=*/false, /*trigger_help_ui=*/true,
                        /*badge_is_visible=*/false);
  [mediator_ updateBadgeConfig:config];
  EXPECT_OCMOCK_VERIFY(mock_consumer_);
}

// Tests that the Gemini contextual cue chip is not shown if the floaty is
// already invoked.
TEST_F(LocationBarBadgeMediatorTest, TestGeminiChipNotShownIfFloatyInvoked) {
  GeminiBrowserAgent::FromBrowser(browser_.get())->SetContainerInvoked(true);

  AllowGeminiChipToShow(/*show_gemini_chip=*/false, /*trigger_help_ui=*/true,
                        /*badge_is_visible=*/false);

  LocationBarBadgeConfiguration* config =
      CreateBadgeConfiguration(LocationBarBadgeType::kGeminiContextualCueChip);
  config.badgeText = kTestAccessibilityLabel;

  [mediator_ updateBadgeConfig:config];
  EXPECT_OCMOCK_VERIFY(mock_consumer_);
}

// Tests that collapsing the chip of a server-driven contextual cue dismisses
// the Feature Engagement Tracker promo but keeps the cue presentation, so that
// tapping the badge that stays in the location bar is recorded as a click.
TEST_F(LocationBarBadgeMediatorTest,
       TestGeminiContextualCueChipCollapseKeepsBadgeTappable) {
  const base::HistogramTester histogram_tester;
  contextual_cueing::ContextualCueingTabHelper* tab_helper =
      BeginContextualCuePresentation("Summarize this page");
  ASSERT_TRUE(tab_helper);
  LocationBarBadgeConfiguration* config = ShowServerContextualCueChip();
  ExpandActiveChip();

  ExpectGeminiCueDismissed();

  [mediator_ handleBadgeContainerCollapse:LocationBarBadgeType::
                                              kGeminiServerContextualCueChip];

  testing::Mock::VerifyAndClearExpectations(tracker_);
  EXPECT_TRUE(tab_helper->HasActiveCuePresentationForTesting());
  histogram_tester.ExpectTotalCount(kContextualCueInteractionHistogram, 0);

  OCMExpect([mock_delegate_ locationBarBadgeMediator:mediator_
                startGeminiEntryFlowWithStartupState:[OCMArg any]]);
  [mediator_ badgeTapped:config];

  EXPECT_OCMOCK_VERIFY(mock_delegate_);
  EXPECT_FALSE(tab_helper->HasActiveCuePresentationForTesting());
  histogram_tester.ExpectTotalCount(kContextualCueInteractionHistogram, 1);
}

// Tests that collapsing the "Ask Gemini" chip does not end the presentation of
// the contextual cue presented on the same page.
TEST_F(LocationBarBadgeMediatorTest, TestAskGeminiChipCollapseKeepsCue) {
  base::test::ScopedFeatureList ignore_criteria_feature_list;
  ignore_criteria_feature_list.InitAndEnableFeature(
      kAskGeminiChipIgnoreCriteria);
  [mediator_ updateBadgeConfig:CreateAskGeminiCueConfig()];
  ExpandActiveChip();

  contextual_cueing::ContextualCueingTabHelper* tab_helper =
      BeginContextualCuePresentation("Summarize this page");
  ASSERT_TRUE(tab_helper);

  [mediator_ handleBadgeContainerCollapse:LocationBarBadgeType::
                                              kGeminiContextualCueChip];

  EXPECT_TRUE(tab_helper->HasActiveCuePresentationForTesting());
}

#pragma mark - Contextual Panel Tests

// Tests that tapping the entrypoint opens the panel if it's closed and vice
// versa.
TEST_F(LocationBarBadgeMediatorTest, TestContextualPanelEntrypointTapped) {
  ContextualPanelTabHelper* tab_helper = ContextualPanelTabHelper::FromWebState(
      web_state_list_->GetActiveWebState());

  // Set the metrics data for the current entrypoint appearing.
  ContextualPanelTabHelper::EntrypointMetricsData metrics_data;
  metrics_data.entrypoint_item_type = ContextualPanelItemType::SamplePanelItem;
  metrics_data.appearance_time = base::Time::Now() - base::Seconds(10);
  tab_helper->SetMetricsData(metrics_data);

  LocationBarBadgeConfiguration* config =
      ShowBadge(LocationBarBadgeType::kContextualPanelEntryPointSample);

  const base::HistogramTester histogram_tester;
  OCMExpect([mock_contextual_sheet_handler_ openContextualSheet]);
  OCMExpect(
      [mock_entrypoint_iph_handler_ dismissContextualPanelEntrypointIPH:YES]);
  [mediator_ badgeTapped:config];
  tab_helper->OpenContextualPanel();

  OCMExpect([mock_contextual_sheet_handler_ closeContextualSheet]);
  OCMExpect(
      [mock_entrypoint_iph_handler_ dismissContextualPanelEntrypointIPH:YES]);
  [mediator_ badgeTapped:config];
  tab_helper->CloseContextualPanel();

  EXPECT_OCMOCK_VERIFY(mock_contextual_sheet_handler_);
  EXPECT_OCMOCK_VERIFY(mock_entrypoint_iph_handler_);

  histogram_tester.ExpectUniqueSample("IOS.ContextualPanel.Entrypoint.Regular",
                                      EntrypointInteractionType::Tapped, 1);
  histogram_tester.ExpectUniqueSample(
      "IOS.ContextualPanel.Entrypoint.Regular.SamplePanelItem",
      EntrypointInteractionType::Tapped, 1);

  histogram_tester.ExpectUniqueSample("IOS.ContextualPanel.EntrypointTapped",
                                      ContextualPanelItemType::SamplePanelItem,
                                      1);

  histogram_tester.ExpectTimeBucketCount(
      "IOS.ContextualPanel.Entrypoint.Regular.UptimeBeforeTap",
      base::Seconds(10), 1);
  histogram_tester.ExpectTimeBucketCount(
      "IOS.ContextualPanel.Entrypoint.Regular.SamplePanelItem.UptimeBeforeTap",
      base::Seconds(10), 1);
}

TEST_F(LocationBarBadgeMediatorTest, TestContextualPanelTabHelperDestroyed) {
  OCMExpect(
      [mock_entrypoint_iph_handler_ dismissContextualPanelEntrypointIPH:NO]);
  OCMExpect([mock_consumer_ hideBadge]);

  FakeContextualPanelTabHelper* tab_helper =
      static_cast<FakeContextualPanelTabHelper*>(
          FakeContextualPanelTabHelper::FromWebState(
              web_state_list_->GetActiveWebState()));
  tab_helper->CallContextualPanelTabHelperDestroyed();

  EXPECT_OCMOCK_VERIFY(mock_entrypoint_iph_handler_);
  EXPECT_OCMOCK_VERIFY(mock_consumer_);
}

// Tests that if one configuration is provided, the entrypoint becomes shown.
TEST_F(LocationBarBadgeMediatorTest, TestContextualPanelOneConfiguration) {
  const base::HistogramTester histogram_tester;
  OCMExpect(
      [mock_entrypoint_iph_handler_ dismissContextualPanelEntrypointIPH:NO]);
  OCMExpect([mock_consumer_ showBadge]);
  OCMExpect([mock_consumer_ setBadgeConfig:[OCMArg any]]);
  OCMReject([mock_consumer_ expandBadgeContainer]);

  ContextualPanelItemConfiguration configuration(
      ContextualPanelItemType::SamplePanelItem);
  configuration.entrypoint_symbol = SymbolChromeProduct;

  FakeContextualPanelTabHelper* tab_helper =
      static_cast<FakeContextualPanelTabHelper*>(
          FakeContextualPanelTabHelper::FromWebState(
              web_state_list_->GetActiveWebState()));

  std::vector<base::WeakPtr<ContextualPanelItemConfiguration>>
      item_configurations;
  item_configurations.push_back(configuration.weak_ptr_factory.GetWeakPtr());

  tab_helper->CallContextualPanelHasNewData(item_configurations);

  EXPECT_OCMOCK_VERIFY(mock_entrypoint_iph_handler_);
  EXPECT_OCMOCK_VERIFY(mock_consumer_);

  histogram_tester.ExpectUniqueSample("IOS.ContextualPanel.EntrypointDisplayed",
                                      ContextualPanelItemType::SamplePanelItem,
                                      1);

  histogram_tester.ExpectUniqueSample("IOS.ContextualPanel.Entrypoint.Regular",
                                      EntrypointInteractionType::Displayed, 1);
  histogram_tester.ExpectUniqueSample(
      "IOS.ContextualPanel.Entrypoint.Regular.SamplePanelItem",
      EntrypointInteractionType::Displayed, 1);
}

// Tests that -disconnect doesn't crash and that nothing is observing the tab
// helper after disconnecting.
TEST_F(LocationBarBadgeMediatorTest, TestContextualPanelDisconnect) {
  FakeContextualPanelTabHelper* tab_helper =
      static_cast<FakeContextualPanelTabHelper*>(
          FakeContextualPanelTabHelper::FromWebState(
              web_state_list_->GetActiveWebState()));

  EXPECT_FALSE(tab_helper->observers_.empty());
  [mediator_ disconnect];
  mediator_ = nil;
  EXPECT_TRUE(tab_helper->observers_.empty());
}

TEST_F(LocationBarBadgeMediatorTest,
       TestContextualPanelLargeEntrypointAppears) {
  const base::HistogramTester histogram_tester;
  OCMExpect(
      [mock_entrypoint_iph_handler_ dismissContextualPanelEntrypointIPH:NO]);
  OCMStub([mock_delegate_ canShowChip:[OCMArg any]]).andReturn(YES);

  OCMExpect([mock_consumer_ showBadge]);
  OCMExpect([mock_consumer_ setBadgeConfig:[OCMArg any]]);

  std::unique_ptr<SamplePanelItemConfiguration> configuration =
      std::make_unique<SamplePanelItemConfiguration>();
  configuration->relevance = ContextualPanelItemConfiguration::high_relevance;
  configuration->entrypoint_message = "test";
  configuration->entrypoint_symbol = SymbolChromeProduct;

  FakeContextualPanelTabHelper* tab_helper =
      static_cast<FakeContextualPanelTabHelper*>(
          FakeContextualPanelTabHelper::FromWebState(
              web_state_list_->GetActiveWebState()));

  std::vector<base::WeakPtr<ContextualPanelItemConfiguration>>
      item_configurations;
  item_configurations.push_back(configuration->weak_ptr_factory.GetWeakPtr());
  tab_helper->AddToCachedConfigs(std::move(configuration));

  tab_helper->CallContextualPanelHasNewData(item_configurations);

  // At first, the small entrypoint should be displayed.
  EXPECT_OCMOCK_VERIFY(mock_consumer_);
  EXPECT_OCMOCK_VERIFY(mock_delegate_);

  // Advance time so that the large entrypoint is displayed.
  OCMExpect([mock_consumer_ expandBadgeContainer]);
  task_environment_.FastForwardBy(base::Seconds(5));
  EXPECT_OCMOCK_VERIFY(mock_consumer_);

  OCMExpect([mock_consumer_ collapseBadgeContainer]);
  // Advance time until the large entrypoint transitions back to small.
  task_environment_.FastForwardBy(base::Seconds(5));
  EXPECT_OCMOCK_VERIFY(mock_consumer_);
  EXPECT_OCMOCK_VERIFY(mock_entrypoint_iph_handler_);

  histogram_tester.ExpectUniqueSample("IOS.ContextualPanel.EntrypointDisplayed",
                                      ContextualPanelItemType::SamplePanelItem,
                                      1);

  histogram_tester.ExpectUniqueSample("IOS.ContextualPanel.Entrypoint.Regular",
                                      EntrypointInteractionType::Displayed, 1);
  histogram_tester.ExpectUniqueSample(
      "IOS.ContextualPanel.Entrypoint.Regular.SamplePanelItem",
      EntrypointInteractionType::Displayed, 1);

  histogram_tester.ExpectUniqueSample("IOS.ContextualPanel.Entrypoint.Large",
                                      EntrypointInteractionType::Displayed, 1);
  histogram_tester.ExpectUniqueSample(
      "IOS.ContextualPanel.Entrypoint.Large.SamplePanelItem",
      EntrypointInteractionType::Displayed, 1);
}

TEST_F(LocationBarBadgeMediatorTest, TestContextualPanelIPHEntrypointAppears) {
  OCMStub([mock_delegate_ canShowChip:[OCMArg any]]).andReturn(YES);
  EXPECT_CALL(
      *tracker_,
      WouldTriggerHelpUI(testing::Ref(
          feature_engagement::kIPHiOSContextualPanelSampleModelFeature)))
      .WillRepeatedly(testing::Return(true));

  const base::HistogramTester histogram_tester;
  std::unique_ptr<SamplePanelItemConfiguration> configuration =
      std::make_unique<SamplePanelItemConfiguration>();
  configuration->relevance = ContextualPanelItemConfiguration::high_relevance;
  configuration->entrypoint_message = "test";
  configuration->iph_entrypoint_used_event_name = "testUsedEvent";
  configuration->iph_entrypoint_explicitly_dismissed =
      "testExplicitlyDismissedEvent";
  configuration->iph_feature =
      &feature_engagement::kIPHiOSContextualPanelSampleModelFeature;
  configuration->iph_text = "test_text";
  configuration->iph_title = "test_title";
  configuration->entrypoint_symbol = SymbolChromeProduct;

  OCMStub([mock_entrypoint_iph_handler_
              showContextualPanelEntrypointIPHWithConfig:configuration.get()
                                             anchorPoint:CGPointMake(0, 0)
                                         isBottomOmnibox:NO])
      .andReturn(YES);

  OCMExpect(
      [mock_entrypoint_iph_handler_ dismissContextualPanelEntrypointIPH:NO]);

  FakeContextualPanelTabHelper* tab_helper =
      static_cast<FakeContextualPanelTabHelper*>(
          FakeContextualPanelTabHelper::FromWebState(
              web_state_list_->GetActiveWebState()));

  std::vector<base::WeakPtr<ContextualPanelItemConfiguration>>
      item_configurations;
  item_configurations.push_back(configuration->weak_ptr_factory.GetWeakPtr());
  tab_helper->AddToCachedConfigs(std::move(configuration));

  tab_helper->CallContextualPanelHasNewData(item_configurations);

  OCMExpect([mock_consumer_ highlightBadge:YES]);
  // Advance time so that the IPH entrypoint is displayed.
  task_environment_.FastForwardBy(base::Seconds(5));
  EXPECT_OCMOCK_VERIFY(mock_consumer_);

  // Advance time until the IPH is dismissed.
  OCMExpect(
      [mock_entrypoint_iph_handler_ dismissContextualPanelEntrypointIPH:YES]);
  OCMExpect([mock_delegate_ enableFullscreen]);
  task_environment_.FastForwardBy(base::Seconds(5));

  EXPECT_OCMOCK_VERIFY(mock_entrypoint_iph_handler_);
  EXPECT_OCMOCK_VERIFY(mock_delegate_);

  histogram_tester.ExpectUniqueSample("IOS.ContextualPanel.EntrypointDisplayed",
                                      ContextualPanelItemType::SamplePanelItem,
                                      1);

  histogram_tester.ExpectUniqueSample("IOS.ContextualPanel.Entrypoint.Regular",
                                      EntrypointInteractionType::Displayed, 1);
  histogram_tester.ExpectUniqueSample(
      "IOS.ContextualPanel.Entrypoint.Regular.SamplePanelItem",
      EntrypointInteractionType::Displayed, 1);

  histogram_tester.ExpectUniqueSample("IOS.ContextualPanel.Entrypoint.IPH",
                                      EntrypointInteractionType::Displayed, 1);
  histogram_tester.ExpectUniqueSample(
      "IOS.ContextualPanel.Entrypoint.IPH.SamplePanelItem",
      EntrypointInteractionType::Displayed, 1);
}

// Tests a change in the active WebState.
TEST_F(LocationBarBadgeMediatorTest, TestContextualPanelWebStateListChanged) {
  OCMExpect(
      [mock_entrypoint_iph_handler_ dismissContextualPanelEntrypointIPH:NO]);
  OCMExpect([mock_consumer_ hideBadge]);

  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetBrowserState(profile_.get());
  web_state->WasShown();
  std::map<ContextualPanelItemType, raw_ptr<ContextualPanelModel>> models;
  FakeContextualPanelTabHelper::CreateForWebState(web_state.get(), models);
  InfoBarManagerImpl::CreateForWebState(web_state.get());
  InfobarBadgeTabHelper::CreateForWebState(web_state.get());

  web_state_list_->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::Automatic().Activate(true));

  EXPECT_OCMOCK_VERIFY(mock_entrypoint_iph_handler_);
  EXPECT_OCMOCK_VERIFY(mock_consumer_);
}

// Tests that the consumer is not updated when there is a same-page navigation.
TEST_F(LocationBarBadgeMediatorTest, TestDidStartNavigationSamePage) {
  OCMReject([mock_consumer_ hideBadge]);

  web::WebState* activeWebState = web_state_list_->GetActiveWebState();
  auto navigation_context = std::make_unique<web::FakeNavigationContext>();
  navigation_context->SetIsSameDocument(true);
  [mediator_ webState:activeWebState
      didStartNavigation:navigation_context.get()];

  EXPECT_OCMOCK_VERIFY(mock_consumer_);
}

// Tests that the consumer is updated when there is a different-page navigation.
TEST_F(LocationBarBadgeMediatorTest, TestDidStartNavigationDifferentPage) {
  OCMExpect([mock_consumer_ hideBadge]);

  web::WebState* activeWebState = web_state_list_->GetActiveWebState();
  auto navigation_context = std::make_unique<web::FakeNavigationContext>();
  navigation_context->SetIsSameDocument(false);
  [mediator_ webState:activeWebState
      didStartNavigation:navigation_context.get()];

  EXPECT_OCMOCK_VERIFY(mock_consumer_);
}

// Tests that the Ask Gemini contextual cue chip has strict priority over the
// Reader Mode contextual panel entrypoint and is not hidden or replaced when
// `ContextualPanelTabHelper` updates arrive.
TEST_F(LocationBarBadgeMediatorTest,
       TestGeminiContextualCueChipPreventsReaderModeEntrypoint) {
  web::WebState* active_web_state = web_state_list_->GetActiveWebState();
  GeminiTabHelper* gemini_tab_helper =
      GeminiTabHelper::FromWebState(active_web_state);
  ASSERT_TRUE(gemini_tab_helper);
  ASSERT_FALSE(gemini_tab_helper->ShouldPreventContextualPanelEntryPoint());

  // Present the Gemini contextual cue chip using `kAskGeminiChipIgnoreCriteria`
  // so that suppression relies on `ShouldPreventContextualPanelEntryPoint()`
  // rather than `_isFETPromoShowing`.
  base::test::ScopedFeatureList ignore_criteria_feature_list;
  ignore_criteria_feature_list.InitAndEnableFeature(
      kAskGeminiChipIgnoreCriteria);

  OCMExpect([mock_consumer_ isBadgeVisible]).andReturn(NO);
  OCMExpect([mock_consumer_ setBadgeConfig:[OCMArg any]]);
  OCMExpect([mock_consumer_ showBadge]);

  LocationBarBadgeConfiguration* gemini_config =
      CreateBadgeConfiguration(LocationBarBadgeType::kGeminiContextualCueChip);
  gemini_config.badgeText = kTestAccessibilityLabel;
  [mediator_ updateBadgeConfig:gemini_config];

  EXPECT_TRUE(gemini_tab_helper->ShouldPreventContextualPanelEntryPoint());
  EXPECT_OCMOCK_VERIFY(mock_consumer_);

  // Reset consumer mock to strictly reject any hide or override while the
  // Gemini chip is active.
  mock_consumer_ = OCMProtocolMock(@protocol(LocationBarBadgeConsumer));
  mediator_.consumer = mock_consumer_;
  OCMReject([mock_consumer_ hideBadge]);
  OCMReject([mock_consumer_ setBadgeConfig:[OCMArg any]]);

  FakeContextualPanelTabHelper* contextual_panel_tab_helper =
      static_cast<FakeContextualPanelTabHelper*>(
          FakeContextualPanelTabHelper::FromWebState(active_web_state));

  // Case 1: `ReaderModeModel` returns `nullptr` at 1s, delivering empty
  // configs.
  contextual_panel_tab_helper->CallContextualPanelHasNewData({});

  // Case 2: Even if a `ReaderModeItem` config is delivered, it is suppressed.
  ContextualPanelItemConfiguration reader_mode_config(
      ContextualPanelItemType::ReaderModeItem);
  reader_mode_config.entrypoint_symbol = SymbolReaderMode;
  contextual_panel_tab_helper->CallContextualPanelHasNewData(
      {reader_mode_config.weak_ptr_factory.GetWeakPtr()});

  // The Gemini chip should still expand on schedule at 2s.
  OCMStub([mock_delegate_ canShowChip:[OCMArg any]]).andReturn(YES);
  OCMExpect([mock_consumer_ expandBadgeContainer]);
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_OCMOCK_VERIFY(mock_consumer_);

  // Once the Gemini chip collapses, Contextual Panel suppression is cleared.
  [mediator_ handleBadgeContainerCollapse:LocationBarBadgeType::
                                              kGeminiContextualCueChip];
  EXPECT_FALSE(gemini_tab_helper->ShouldPreventContextualPanelEntryPoint());
}

// Tests that when `GeminiTabHelper::ShouldPreventContextualPanelEntryPoint()`
// is true while a non-Gemini badge (such as `kReaderMode`) is displayed, an
// entrypoint update still resets state and hides the non-Gemini badge without
// presenting a new entrypoint.
TEST_F(LocationBarBadgeMediatorTest,
       TestGeminiPreventionHidesNonGeminiBadgeOnEntrypointUpdate) {
  web::WebState* active_web_state = web_state_list_->GetActiveWebState();
  GeminiTabHelper* gemini_tab_helper =
      GeminiTabHelper::FromWebState(active_web_state);
  ASSERT_TRUE(gemini_tab_helper);

  OCMExpect([mock_consumer_ isBadgeVisible]).andReturn(NO);
  OCMExpect([mock_consumer_ setBadgeConfig:[OCMArg any]]);
  OCMExpect([mock_consumer_ showBadge]);

  LocationBarBadgeConfiguration* reader_mode_badge_config =
      CreateBadgeConfiguration(LocationBarBadgeType::kReaderMode);
  [mediator_ updateBadgeConfig:reader_mode_badge_config];
  EXPECT_OCMOCK_VERIFY(mock_consumer_);

  gemini_tab_helper->SetPreventContextualPanelEntryPoint(true);
  ASSERT_TRUE(gemini_tab_helper->ShouldPreventContextualPanelEntryPoint());

  mock_consumer_ = OCMProtocolMock(@protocol(LocationBarBadgeConsumer));
  mediator_.consumer = mock_consumer_;
  OCMExpect([mock_consumer_ collapseBadgeContainer]);
  OCMExpect([mock_consumer_ hideBadge]);
  OCMReject([mock_consumer_ setBadgeConfig:[OCMArg any]]);
  OCMReject([mock_consumer_ showBadge]);

  FakeContextualPanelTabHelper* contextual_panel_tab_helper =
      static_cast<FakeContextualPanelTabHelper*>(
          FakeContextualPanelTabHelper::FromWebState(active_web_state));
  ContextualPanelItemConfiguration reader_mode_config(
      ContextualPanelItemType::ReaderModeItem);
  reader_mode_config.entrypoint_symbol = SymbolReaderMode;
  contextual_panel_tab_helper->CallContextualPanelHasNewData(
      {reader_mode_config.weak_ptr_factory.GetWeakPtr()});

  EXPECT_OCMOCK_VERIFY(mock_consumer_);
}

// Tests that destroying `GeminiBrowserAgent` before `-disconnect` leaves the
// mediator able to process badge updates and disconnect safely.
TEST_F(LocationBarBadgeMediatorTest,
       HandlesGeminiBrowserAgentDestroyedBeforeDisconnect) {
  browser_->RemoveUserData(GeminiBrowserAgent::UserDataKey());

  EXPECT_CALL(*tracker_,
              ShouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .WillOnce(testing::Return(true));
  OCMExpect([mock_consumer_ isBadgeVisible]).andReturn(NO);
  OCMExpect([mock_consumer_ showBadge]);

  [mediator_
      updateBadgeConfig:CreateBadgeConfiguration(
                            LocationBarBadgeType::kGeminiContextualCueChip)];
  EXPECT_OCMOCK_VERIFY(mock_consumer_);

  [mediator_ disconnect];
}

// Tests that calling `-disconnect` more than once is safe.
TEST_F(LocationBarBadgeMediatorTest, DisconnectsSafelyWhenCalledTwice) {
  [mediator_ disconnect];
  [mediator_ disconnect];
}

// Tests that an active `WebState` without `InfobarBadgeTabHelper`,
// `ContextualPanelTabHelper`, or `ContextualCueingTabHelper` is handled safely.
TEST_F(LocationBarBadgeMediatorTest,
       IgnoresActionsWhenActiveWebStateMissingTabHelpers) {
  std::unique_ptr<web::FakeWebState> web_state =
      std::make_unique<web::FakeWebState>();
  web_state->SetBrowserState(profile_.get());
  web_state_list_->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::Automatic().Activate());

  OCMReject([mock_contextual_sheet_handler_ openContextualSheet]);
  [mediator_ cancelContextualPanelEntrypointLoudMoment];
  [mediator_ handleBadgeContainerCollapse:LocationBarBadgeType::
                                              kGeminiContextualCueChip];
  [mediator_
      badgeTapped:CreateBadgeConfiguration(LocationBarBadgeType::kReaderMode)];
  EXPECT_OCMOCK_VERIFY(mock_contextual_sheet_handler_);
}

// Tests that closing the last tab hides any visible badge.
TEST_F(LocationBarBadgeMediatorTest, HidesBadgeWhenLastTabCloses) {
  ShowBadge(LocationBarBadgeType::kReaderMode);

  OCMExpect([mock_consumer_ hideBadge]);
  web_state_list_->CloseWebStateAt(0, WebStateList::ClosingReason::kUserAction);

  EXPECT_OCMOCK_VERIFY(mock_consumer_);
}

// Tests that `nil`/mismatched taps are ignored, and that badge taps, updates,
// and loud-moment cancellations are ignored when no `WebState` is active.
TEST_F(LocationBarBadgeMediatorTest,
       IgnoresInvalidTapsAndCallsWhenNoWebStateIsActive) {
  LocationBarBadgeConfiguration* config =
      ShowBadge(LocationBarBadgeType::kReaderMode);

  OCMReject([mock_contextual_sheet_handler_ openContextualSheet]);
  OCMReject([mock_delegate_ locationBarBadgeMediator:mediator_
                startGeminiEntryFlowWithStartupState:[OCMArg any]]);
  OCMReject([mock_consumer_ hideBadge]);
  [mediator_ badgeTapped:nil];
  [mediator_ badgeTapped:CreateBadgeConfiguration(
                             LocationBarBadgeType::kGeminiContextualCueChip)];
  EXPECT_OCMOCK_VERIFY(mock_consumer_);
  EXPECT_OCMOCK_VERIFY(mock_delegate_);

  mock_consumer_ = OCMProtocolMock(@protocol(LocationBarBadgeConsumer));
  mediator_.consumer = mock_consumer_;
  web_state_list_->CloseWebStateAt(0, WebStateList::ClosingReason::kUserAction);
  ASSERT_EQ(nullptr, web_state_list_->GetActiveWebState());

  OCMReject([mock_consumer_ showBadge]);
  OCMReject([mock_consumer_ hideBadge]);
  [mediator_ badgeTapped:config];
  [mediator_ updateBadgeConfig:config];
  [mediator_ cancelContextualPanelEntrypointLoudMoment];

  EXPECT_OCMOCK_VERIFY(mock_consumer_);
  EXPECT_OCMOCK_VERIFY(mock_contextual_sheet_handler_);
}

// Tests that switching to or closing a `WebState` without
// `ContextualPanelTabHelper` hides active badges without crashing, tapping
// hides the badge without opening the sheet, and
// `-cancelContextualPanelEntrypointLoudMoment` is safely ignored without
// crashing.
TEST_F(LocationBarBadgeMediatorTest,
       HidesBadgeOnTapWhenActiveWebStateLacksContextualPanelTabHelper) {
  ShowBadge(LocationBarBadgeType::kReaderMode);

  OCMExpect([mock_consumer_ hideBadge]);
  std::unique_ptr<web::FakeWebState> web_state =
      std::make_unique<web::FakeWebState>();
  web_state->SetBrowserState(profile_.get());
  web_state_list_->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::Automatic().Activate());
  EXPECT_OCMOCK_VERIFY(mock_consumer_);

  mock_consumer_ = OCMProtocolMock(@protocol(LocationBarBadgeConsumer));
  mediator_.consumer = mock_consumer_;
  LocationBarBadgeConfiguration* config =
      ShowBadge(LocationBarBadgeType::kReaderMode);

  OCMExpect([mock_consumer_ hideBadge]);
  OCMReject([mock_contextual_sheet_handler_ openContextualSheet]);
  [mediator_ badgeTapped:config];
  [mediator_ cancelContextualPanelEntrypointLoudMoment];

  EXPECT_OCMOCK_VERIFY(mock_consumer_);
  EXPECT_OCMOCK_VERIFY(mock_contextual_sheet_handler_);

  web_state_list_->CloseWebStateAt(1, WebStateList::ClosingReason::kUserAction);
  EXPECT_EQ(web_state_list_->GetWebStateAt(0),
            web_state_list_->GetActiveWebState());
}

// Tests that destroying the `WebStateList` disconnects the mediator and
// dismisses any active Feature Engagement Tracker promo before clearing the
// tracker pointer.
TEST_F(LocationBarBadgeMediatorTest, DisconnectsWhenWebStateListDestroyed) {
  EXPECT_CALL(*tracker_,
              ShouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .WillOnce(testing::Return(true));
  ShowBadge(LocationBarBadgeType::kGeminiContextualCueChip);

  EXPECT_CALL(*tracker_,
              Dismissed(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)));
  web_state_list_ = nullptr;
  browser_.reset();
  testing::Mock::VerifyAndClearExpectations(tracker_);
}

// Tests that disconnecting the mediator dismisses an active Ask Gemini cue
// promo and clears contextual panel suppression on the active tab.
TEST_F(LocationBarBadgeMediatorTest, CleansUpGeminiCueWhenDisconnected) {
  GeminiTabHelper* tab_gemini = ActiveGeminiTabHelper();
  ASSERT_TRUE(tab_gemini);
  ShowAskGeminiCue();
  ASSERT_TRUE(tab_gemini->ShouldPreventContextualPanelEntryPoint());

  ExpectGeminiCueDismissed();
  [mediator_ disconnect];
  mediator_ = nil;

  EXPECT_FALSE(tab_gemini->ShouldPreventContextualPanelEntryPoint());
  testing::Mock::VerifyAndClearExpectations(tracker_);
}

// Tests that destroying the active `WebState` hides any visible badge and
// resets `InfobarBadgeTabHelper` observation.
TEST_F(LocationBarBadgeMediatorTest,
       HidesBadgeAndResetsObservationWhenActiveWebStateDestroyed) {
  web::WebState* active_web_state = web_state_list_->GetActiveWebState();
  ASSERT_TRUE(active_web_state);
  ShowBadge(LocationBarBadgeType::kReaderMode);

  OCMExpect([mock_consumer_ hideBadge]);
  web::WebStateObserverBridge bridge(mediator_);
  bridge.WebStateDestroyed(active_web_state);
  EXPECT_OCMOCK_VERIFY(mock_consumer_);

  // Removing `InfobarBadgeTabHelper` triggers its `ObserverList` emptiness
  // check, confirming `webStateDestroyed:` reset the observation.
  active_web_state->RemoveUserData(InfobarBadgeTabHelper::UserDataKey());
}

// Tests that destroying the active `WebState` dismisses an active Ask Gemini
// cue promo.
TEST_F(LocationBarBadgeMediatorTest,
       DismissesPromoWhenActiveWebStateDestroyed) {
  ShowAskGeminiCue();

  OCMExpect([mock_consumer_ hideBadge]);
  ExpectGeminiCueDismissed();
  web::WebStateObserverBridge bridge(mediator_);
  bridge.WebStateDestroyed(web_state_list_->GetActiveWebState());
  testing::Mock::VerifyAndClearExpectations(tracker_);
  EXPECT_OCMOCK_VERIFY(mock_consumer_);
}

// Tests that switching tabs hides the cue UI, clears suppression, and displays
// the incoming tab's cached contextual panel entrypoint during activation.
TEST_F(LocationBarBadgeMediatorTest,
       CleansUpGeminiCueWhenSwitchingTabsBeforeExpansion) {
  GeminiTabHelper* tab_a_gemini = ActiveGeminiTabHelper();
  ASSERT_TRUE(tab_a_gemini);
  ShowAskGeminiCue();
  ASSERT_TRUE(tab_a_gemini->ShouldPreventContextualPanelEntryPoint());

  web::FakeWebState* tab_b =
      InsertTab(WebStateList::InsertionParams::Automatic());
  auto sample_config = std::make_unique<SamplePanelItemConfiguration>();
  sample_config->entrypoint_symbol = SymbolChromeProduct;
  static_cast<FakeContextualPanelTabHelper*>(
      FakeContextualPanelTabHelper::FromWebState(tab_b))
      ->AddToCachedConfigs(std::move(sample_config));

  OCMExpect([mock_consumer_ hideBadge]);
  OCMExpect([mock_consumer_ showBadge]);
  ExpectGeminiCueDismissed();
  const int tab_b_index = web_state_list_->GetIndexOfWebState(tab_b);
  ASSERT_NE(WebStateList::kInvalidIndex, tab_b_index);
  web_state_list_->ActivateWebStateAt(tab_b_index);
  testing::Mock::VerifyAndClearExpectations(tracker_);

  EXPECT_OCMOCK_VERIFY(mock_consumer_);
  EXPECT_FALSE(tab_a_gemini->ShouldPreventContextualPanelEntryPoint());
}

// Tests that a stale collapse callback after switching tabs does not dismiss
// the new tab's cue.
TEST_F(LocationBarBadgeMediatorTest,
       IgnoresStaleCollapseAfterTabSwitchWithExpandedGeminiCue) {
  ShowAskGeminiCue();
  ExpandActiveChip();

  ExpectGeminiCueDismissed();
  web::FakeWebState* tab_b = InsertAndActivateTab();
  ResetPrefsAndShowAskGeminiCue();
  GeminiTabHelper* tab_b_gemini = GeminiTabHelper::FromWebState(tab_b);
  ASSERT_TRUE(tab_b_gemini);
  ASSERT_TRUE(tab_b_gemini->ShouldPreventContextualPanelEntryPoint());

  EXPECT_CALL(*tracker_,
              Dismissed(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .Times(0);
  [mediator_ handleBadgeContainerCollapse:LocationBarBadgeType::
                                              kGeminiContextualCueChip];

  EXPECT_TRUE(tab_b_gemini->ShouldPreventContextualPanelEntryPoint());
  testing::Mock::VerifyAndClearExpectations(tracker_);
}

// Tests that a stale collapse callback after a cross-document navigation does
// not dismiss the new page's cue.
TEST_F(LocationBarBadgeMediatorTest,
       IgnoresStaleCollapseAfterCrossDocumentNavigationWithExpandedGeminiCue) {
  ShowAskGeminiCue();
  ExpandActiveChip();

  web::WebState* active_web_state = web_state_list_->GetActiveWebState();
  ASSERT_TRUE(active_web_state);
  ExpectGeminiCueDismissed();
  web::FakeNavigationContext navigation_context;
  navigation_context.SetIsSameDocument(false);
  [mediator_ webState:active_web_state didStartNavigation:&navigation_context];

  ResetPrefsAndShowAskGeminiCue();
  GeminiTabHelper* gemini_tab_helper =
      GeminiTabHelper::FromWebState(active_web_state);
  ASSERT_TRUE(gemini_tab_helper);
  ASSERT_TRUE(gemini_tab_helper->ShouldPreventContextualPanelEntryPoint());

  EXPECT_CALL(*tracker_,
              Dismissed(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .Times(0);
  [mediator_ handleBadgeContainerCollapse:LocationBarBadgeType::
                                              kGeminiContextualCueChip];

  EXPECT_TRUE(gemini_tab_helper->ShouldPreventContextualPanelEntryPoint());
  testing::Mock::VerifyAndClearExpectations(tracker_);
}

// Tests that cross-document navigation ends an active contextual cueing
// presentation via `RecordCueTimedOut()` before hiding the badge.
TEST_F(LocationBarBadgeMediatorTest,
       DismissesContextualCueingPromoOnCrossDocumentNavigation) {
  const base::HistogramTester histogram_tester;
  web::WebState* active_web_state = web_state_list_->GetActiveWebState();
  ASSERT_TRUE(active_web_state);
  contextual_cueing::ContextualCueingTabHelper* tab_helper =
      BeginContextualCuePresentation("Summarize this page");
  ASSERT_TRUE(tab_helper);
  ShowServerContextualCueChip();

  ExpectGeminiCueDismissed();
  web::FakeNavigationContext navigation_context;
  navigation_context.SetIsSameDocument(false);
  [mediator_ webState:active_web_state didStartNavigation:&navigation_context];

  testing::Mock::VerifyAndClearExpectations(tracker_);
  EXPECT_FALSE(tab_helper->HasActiveCuePresentationForTesting());
  histogram_tester.ExpectTotalCount(kContextualCueInteractionHistogram, 0);
}

// Tests that a collapse callback for a mismatched badge type is ignored while
// an Ask Gemini cue chip is expanded, and that the real collapse still cleans
// up the cue afterward.
TEST_F(LocationBarBadgeMediatorTest,
       IgnoresMismatchedBadgeTypeCollapseWhileChipExpanded) {
  GeminiTabHelper* gemini_tab_helper = ActiveGeminiTabHelper();
  ASSERT_TRUE(gemini_tab_helper);
  ShowAskGeminiCue();
  ExpandActiveChip();
  ASSERT_TRUE(gemini_tab_helper->ShouldPreventContextualPanelEntryPoint());

  EXPECT_CALL(*tracker_,
              Dismissed(testing::Ref(
                  feature_engagement::kIPHiOSGeminiContextualCueChip)))
      .Times(0);
  [mediator_ handleBadgeContainerCollapse:LocationBarBadgeType::kReaderMode];
  EXPECT_TRUE(gemini_tab_helper->ShouldPreventContextualPanelEntryPoint());
  testing::Mock::VerifyAndClearExpectations(tracker_);

  ExpectGeminiCueDismissed();
  [mediator_ handleBadgeContainerCollapse:LocationBarBadgeType::
                                              kGeminiContextualCueChip];
  EXPECT_FALSE(gemini_tab_helper->ShouldPreventContextualPanelEntryPoint());
  testing::Mock::VerifyAndClearExpectations(tracker_);
}

// Tests that canceling a loud moment while an Ask Gemini cue chip is expanded
// still lets `-handleBadgeContainerCollapse:` finish cue cleanup.
TEST_F(LocationBarBadgeMediatorTest,
       CleansUpExpandedGeminiCueWhenLoudMomentCanceled) {
  GeminiTabHelper* gemini_tab_helper = ActiveGeminiTabHelper();
  ASSERT_TRUE(gemini_tab_helper);
  LocationBarBadgeConfiguration* config = ShowAskGeminiCue();
  config.shouldHideBadgeAfterChipCollapse = YES;
  ExpandActiveChip();
  ASSERT_TRUE(gemini_tab_helper->ShouldPreventContextualPanelEntryPoint());

  [mediator_ cancelContextualPanelEntrypointLoudMoment];

  ExpectGeminiCueDismissed();
  [mediator_ handleBadgeContainerCollapse:LocationBarBadgeType::
                                              kGeminiContextualCueChip];
  EXPECT_FALSE(gemini_tab_helper->ShouldPreventContextualPanelEntryPoint());
  testing::Mock::VerifyAndClearExpectations(tracker_);

  OCMReject([mock_consumer_ hideBadge]);
  [mediator_ hideBadgeForType:LocationBarBadgeType::kGeminiContextualCueChip];
  EXPECT_OCMOCK_VERIFY(mock_consumer_);
}

// Test fixture for location bar badge behavior with badge migration disabled.
class LocationBarBadgeMediatorWithoutMigrationTest
    : public LocationBarBadgeMediatorTest {
 protected:
  LocationBarBadgeMediatorWithoutMigrationTest()
      : LocationBarBadgeMediatorTest({kPageActionMenu},
                                     {kLocationBarBadgeMigration}) {}
};

// Tests that switching tabs clears cue state with badge migration disabled.
TEST_F(LocationBarBadgeMediatorWithoutMigrationTest,
       CleansUpGeminiCueWhenSwitchingTabs) {
  GeminiTabHelper* tab_a_gemini = ActiveGeminiTabHelper();
  ASSERT_TRUE(tab_a_gemini);
  ShowAskGeminiCue();

  OCMExpect([mock_consumer_ hideBadge]);
  ExpectGeminiCueDismissed();
  InsertAndActivateTab();
  testing::Mock::VerifyAndClearExpectations(tracker_);

  EXPECT_OCMOCK_VERIFY(mock_consumer_);
  EXPECT_FALSE(tab_a_gemini->ShouldPreventContextualPanelEntryPoint());
}

// Tests that a cue configured to stay visible after chip collapse is still
// hidden when switching tabs while badge migration is disabled.
TEST_F(LocationBarBadgeMediatorWithoutMigrationTest,
       HidesPersistentCollapsedCueWhenSwitchingTabsWithoutMigration) {
  LocationBarBadgeConfiguration* config = ShowAskGeminiCue();
  config.shouldHideBadgeAfterChipCollapse = NO;
  ExpandActiveChip();
  ExpectGeminiCueDismissed();
  [mediator_ handleBadgeContainerCollapse:LocationBarBadgeType::
                                              kGeminiContextualCueChip];
  testing::Mock::VerifyAndClearExpectations(tracker_);

  OCMExpect([mock_consumer_ hideBadge]);
  InsertAndActivateTab();

  EXPECT_OCMOCK_VERIFY(mock_consumer_);
}
