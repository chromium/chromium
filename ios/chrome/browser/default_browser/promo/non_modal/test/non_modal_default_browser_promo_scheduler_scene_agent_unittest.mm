// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/promo/non_modal/model/non_modal_default_browser_promo_scheduler_scene_agent.h"

#import <memory>
#import <utility>

#import "base/feature_list.h"
#import "base/functional/callback_helpers.h"
#import "base/ios/ios_util.h"
#import "base/memory/raw_ptr.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/time/time.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/feature_engagement/test/test_tracker.h"
#import "components/infobars/core/confirm_infobar_delegate.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/application_delegate/fake_startup_information.h"
#import "ios/chrome/browser/browser_view/model/browser_view_visibility_notifier_browser_agent.h"
#import "ios/chrome/browser/browser_view/public/browser_view_visibility_state.h"
#import "ios/chrome/browser/default_browser/model/features.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/default_browser/model/utils_test_support.h"
#import "ios/chrome/browser/default_browser/promo/non_modal/public/default_browser_promo_non_modal_metrics_util.h"
#import "ios/chrome/browser/feature_engagement/model/event_exporter.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/infobars/model/infobar_ios.h"
#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"
#import "ios/chrome/browser/infobars/model/test/fake_infobar_ios.h"
#import "ios/chrome/browser/overlays/model/public/common/infobars/infobar_overlay_request_config.h"
#import "ios/chrome/browser/overlays/model/public/infobar_banner/infobar_banner_overlay_responses.h"
#import "ios/chrome/browser/overlays/model/public/overlay_callback_manager.h"
#import "ios/chrome/browser/overlays/model/public/overlay_presenter.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue.h"
#import "ios/chrome/browser/overlays/model/public/overlay_response.h"
#import "ios/chrome/browser/overlays/model/test/fake_overlay_presentation_context.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/incognito_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/test/fake_scene_state.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_opener.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/picture_in_picture_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state_observer.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

class NonModalDefaultBrowserPromoSchedulerSceneAgentTest : public PlatformTest {
 protected:
  NonModalDefaultBrowserPromoSchedulerSceneAgentTest() {}

  void SetUp() override {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        base::BindOnce(
            &std::make_unique<feature_engagement::test::MockTracker>));
    profile_ = std::move(builder).Build();

    mock_tracker_ = static_cast<feature_engagement::test::MockTracker*>(
        feature_engagement::TrackerFactory::GetForProfile(profile_.get()));

    scene_state_ = [[FakeSceneState alloc] initWithProfile:profile_.get()];
    scene_state_.scene = static_cast<UIWindowScene*>(
        [[[UIApplication sharedApplication] connectedScenes] anyObject]);

    OverlayPresenter::FromBrowser(browser(), OverlayModality::kInfobarBanner)
        ->SetPresentationContext(&overlay_presentation_context_);
    BrowserViewVisibilityNotifierBrowserAgent::CreateForBrowser(browser());

    // Add initial web state
    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    InfoBarManagerImpl::CreateForWebState(web_state.get());
    browser()->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());

    ClearDefaultBrowserPromoData();

    pip_commands_handler_ =
        OCMStrictProtocolMock(@protocol(PictureInPictureCommands));
    [browser()->GetCommandDispatcher()
        startDispatchingToTarget:pip_commands_handler_
                     forProtocol:@protocol(PictureInPictureCommands)];

    scheduler_ = [[NonModalDefaultBrowserPromoSchedulerSceneAgent alloc] init];
    scheduler_.sceneState = scene_state_;

    [scheduler_ sceneStateDidEnableUI:scene_state_];

    // Stub application so the settings panel doesn't actually open.
    application_ = OCMClassMock([UIApplication class]);
    OCMStub([application_ sharedApplication]).andReturn(application_);
  }

  ~NonModalDefaultBrowserPromoSchedulerSceneAgentTest() override {
    [application_ stopMocking];
    [scene_state_ shutdown];
    scene_state_ = nil;
    EXPECT_OCMOCK_VERIFY(pip_commands_handler_);
    EXPECT_OCMOCK_VERIFY(application_);
  }

  void TearDown() override {
    ClearDefaultBrowserPromoData();
    OverlayPresenter::FromBrowser(browser(), OverlayModality::kInfobarBanner)
        ->SetPresentationContext(nullptr);
  }

  Browser* browser() {
    return scene_state_.browserProviderInterface.mainBrowser;
  }

  web::FakeWebState* test_web_state() {
    return static_cast<web::FakeWebState*>(
        browser()->GetWebStateList()->GetActiveWebState());
  }

  base::RepeatingCallback<void(bool)> BoolArgumentQuitClosure() {
    return base::IgnoreArgs<bool>(run_loop_.QuitClosure());
  }

  // Stubs `mock_tracker_` so that `feature` passes the eligibility checks.
  void AllowPromoFeatureEligibility(const base::Feature& feature) {
    EXPECT_CALL(*mock_tracker_, WouldTriggerHelpUI(testing::Ref(feature)))
        .WillRepeatedly(testing::Return(true));
  }

  // Stubs `mock_tracker_` to allow `feature` to trigger.
  void AllowPromoFeature(const base::Feature& feature) {
    AllowPromoFeatureEligibility(feature);
    EXPECT_CALL(*mock_tracker_, ShouldTriggerHelpUI(testing::Ref(feature)))
        .WillRepeatedly(testing::Return(true));
  }

  // Allows `feature` to pass eligibility checks but expects it never to be
  // triggered (i.e. the promo is cancelled before it would show).
  void ExpectPromoFeatureNeverTriggers(const base::Feature& feature) {
    AllowPromoFeatureEligibility(feature);
    EXPECT_CALL(*mock_tracker_, ShouldTriggerHelpUI(testing::Ref(feature)))
        .Times(0);
  }

  // Inserts a new `FakeWebState` into the `WebStateList` and returns it.
  web::FakeWebState* InsertNewWebState(bool activate) {
    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    InfoBarManagerImpl::CreateForWebState(web_state.get());
    web::FakeWebState* raw_web_state = web_state.get();
    WebStateList::InsertionParams params =
        WebStateList::InsertionParams::Automatic();
    if (activate) {
      params = params.Activate();
    }
    browser()->GetWebStateList()->InsertWebState(std::move(web_state), params);
    return raw_web_state;
  }

  // Simulates a successful page load on `web_state`.
  void SimulatePageLoad(web::FakeWebState* web_state) {
    web_state->SetLoading(true);
    web_state->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
    web_state->SetLoading(false);
  }

  // Makes the FET tracker allow (or not) the promo for `feature`.
  void SetTrackerAllowsPromo(const base::Feature& feature, bool allowed) {
    EXPECT_CALL(*mock_tracker_, WouldTriggerHelpUI(testing::Ref(feature)))
        .WillRepeatedly(testing::Return(allowed));
    EXPECT_CALL(*mock_tracker_, ShouldTriggerHelpUI(testing::Ref(feature)))
        .WillRepeatedly(testing::Return(allowed));
  }

  // Simulates a successful page load in the active WebState.
  void FinishPageLoad() {
    test_web_state()->SetLoading(true);
    test_web_state()->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
    test_web_state()->SetLoading(false);
  }

  // Returns the promo infobar in any WebState of the browser, or null if the
  // promo isn't showing.
  InfoBarIOS* GetPromoInfobar() {
    WebStateList* web_state_list = browser()->GetWebStateList();
    for (int index = 0; index < web_state_list->count(); ++index) {
      InfoBarManagerImpl* manager = InfoBarManagerImpl::FromWebState(
          web_state_list->GetWebStateAt(index));
      if (!manager) {
        continue;
      }
      for (infobars::InfoBar* infobar : manager->infobars()) {
        if (infobar->delegate()->GetIdentifier() ==
            infobars::InfoBarDelegate::
                DEFAULT_BROWSER_NON_MODAL_PROMO_INFOBAR_DELEGATE_IOS) {
          return static_cast<InfoBarIOS*>(infobar);
        }
      }
    }
    return nullptr;
  }

  // Simulates a tap on the promo banner's action button.
  void AcceptPromo() {
    InfoBarIOS* infobar = GetPromoInfobar();
    ASSERT_TRUE(infobar);
    infobar->delegate()->AsConfirmInfoBarDelegate()->Accept();
  }

  // Simulates the dismissal of the promo banner, e.g. after its timeout.
  void RemovePromoInfobar() {
    InfoBarIOS* infobar = GetPromoInfobar();
    ASSERT_TRUE(infobar);
    infobar->owner()->RemoveInfoBar(infobar);
  }

  // Returns the number of interactions with the Omnibox Paste promo recorded
  // in the FET.
  int GetOmniboxPastePromoInteractionCount() {
    std::unique_ptr<feature_engagement::Tracker> tracker =
        feature_engagement::CreateTestTracker(
            std::make_unique<EventExporter>());
    tracker->AddOnInitializedCallback(BoolArgumentQuitClosure());
    run_loop_.Run();
    std::vector<std::pair<feature_engagement::EventConfig, int>> events =
        tracker->ListEvents(
            feature_engagement::
                kIPHiOSPromoNonModalUrlPasteDefaultBrowserFeature);
    for (const auto& event : events) {
      if (event.first.name == feature_engagement::events::
                                  kNonModalDefaultBrowserPromoUrlPasteTrigger) {
        return event.second;
      }
    }
    return 0;
  }

  // Presents the banner of `infobar` in the active WebState and returns its
  // request.
  OverlayRequest* PresentBanner(InfoBarIOS* infobar) {
    std::unique_ptr<OverlayRequest> added_request =
        OverlayRequest::CreateWithConfig<InfobarOverlayRequestConfig>(
            infobar, InfobarOverlayType::kBanner, infobar->high_priority());
    OverlayRequest* request = added_request.get();
    OverlayRequestQueue::FromWebState(test_web_state(),
                                      OverlayModality::kInfobarBanner)
        ->AddRequest(std::move(added_request));
    return request;
  }

  // Adds an infobar with a banner, other than the promo, to the active
  // WebState and returns it.
  InfoBarIOS* AddOtherInfobar() {
    std::unique_ptr<InfoBarIOS> added_infobar =
        std::make_unique<FakeInfobarIOS>(InfobarType::kInfobarTypePasswordSave,
                                         u"");
    InfoBarIOS* infobar = added_infobar.get();
    InfoBarManagerImpl::FromWebState(test_web_state())
        ->AddInfoBar(std::move(added_infobar));
    return infobar;
  }

  // Triggers the Omnibox Paste promo, without presenting its banner.
  void TriggerOmniboxPastePromo() {
    SetTrackerAllowsPromo(
        feature_engagement::kIPHiOSPromoNonModalUrlPasteDefaultBrowserFeature,
        true);
    [scheduler_ logUserPastedInOmnibox];
    FinishPageLoad();
    task_env_.FastForwardBy(base::Seconds(3));
    ASSERT_TRUE(GetPromoInfobar());
  }

  // Shows the Omnibox Paste promo and presents its banner. If not null,
  // `out_request` is set to the banner request.
  void ShowOmniboxPastePromo(OverlayRequest** out_request = nullptr) {
    TriggerOmniboxPastePromo();
    InfoBarIOS* infobar = GetPromoInfobar();
    ASSERT_TRUE(infobar);
    OverlayRequest* request = PresentBanner(infobar);
    if (out_request) {
      *out_request = request;
    }
    // Presenting its own banner must not dismiss the promo.
    ASSERT_TRUE(GetPromoInfobar());
  }

  web::WebTaskEnvironment task_env_{
      web::WebTaskEnvironment::TimeSource::MOCK_TIME};
  base::test::ScopedFeatureList feature_list_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  raw_ptr<feature_engagement::test::MockTracker> mock_tracker_;
  FakeOverlayPresentationContext overlay_presentation_context_;
  id pip_commands_handler_;
  NonModalDefaultBrowserPromoSchedulerSceneAgent* scheduler_;
  id application_ = nil;
  base::RunLoop run_loop_;
  FakeSceneState* scene_state_;
};

// Tests that the omnibox paste event triggers the promo to show.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestOmniboxPasteShowsPromo) {
  SetTrackerAllowsPromo(
      feature_engagement::kIPHiOSPromoNonModalUrlPasteDefaultBrowserFeature,
      true);

  [scheduler_ logUserPastedInOmnibox];
  FinishPageLoad();

  // First advance the timer by a small delay. This should not trigger the
  // promo.
  task_env_.FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(GetPromoInfobar());

  // Then advance the timer by the remaining post-load delay. This should
  // trigger the promo.
  task_env_.FastForwardBy(base::Seconds(2));
  InfoBarIOS* infobar = GetPromoInfobar();
  ASSERT_TRUE(infobar);
  EXPECT_EQ(InfobarType::kInfobarTypeConfirm, infobar->infobar_type());
}

// Tests that the entering the app via first party scheme event triggers the
// promo.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestFirstPartySchemeShowsPromo) {
  SetTrackerAllowsPromo(
      feature_engagement::kIPHiOSPromoNonModalAppSwitcherDefaultBrowserFeature,
      true);

  [scheduler_ logUserEnteredAppViaFirstPartyScheme];
  FinishPageLoad();

  // First advance the timer by a small delay. This should not trigger the
  // promo.
  task_env_.FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(GetPromoInfobar());

  // Then advance the timer by the remaining post-load delay. This should
  // trigger the promo.
  task_env_.FastForwardBy(base::Seconds(2));
  EXPECT_TRUE(GetPromoInfobar());
}

// Tests that when the app is entered via a first party scheme and the link
// opens in a new, activated tab, the promo shows after that tab loads.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       FirstPartySchemeInNewTabShowsPromo) {
  AllowPromoFeature(
      feature_engagement::kIPHiOSPromoNonModalAppSwitcherDefaultBrowserFeature);

  [scheduler_ logUserEnteredAppViaFirstPartyScheme];

  // The link opens in a new tab, which becomes active.
  web::FakeWebState* new_web_state = InsertNewWebState(/*activate=*/true);
  SimulatePageLoad(new_web_state);

  task_env_.FastForwardBy(base::Seconds(3));
  EXPECT_TRUE(GetPromoInfobar());
}

// Tests that when the app is entered via a first party scheme with an empty
// `WebStateList` and the link opens in a new, activated tab, the promo shows
// after that tab loads.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       FirstPartySchemeInNewTabWhenWebStateListEmptyShowsPromo) {
  browser()->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kDefault);
  ASSERT_TRUE(browser()->GetWebStateList()->empty());
  AllowPromoFeature(
      feature_engagement::kIPHiOSPromoNonModalAppSwitcherDefaultBrowserFeature);

  [scheduler_ logUserEnteredAppViaFirstPartyScheme];

  web::FakeWebState* new_web_state = InsertNewWebState(/*activate=*/true);
  SimulatePageLoad(new_web_state);

  task_env_.FastForwardBy(base::Seconds(3));
  EXPECT_TRUE(GetPromoInfobar());
}

// Tests that when the app is entered via a first party scheme and a tab is
// inserted in the background, the scheduler keeps listening to the active tab
// rather than retargeting to the background tab.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       FirstPartySchemeBackgroundNewTabDoesNotRetargetPromo) {
  AllowPromoFeature(
      feature_engagement::kIPHiOSPromoNonModalAppSwitcherDefaultBrowserFeature);

  [scheduler_ logUserEnteredAppViaFirstPartyScheme];

  // Inserting a background tab leaves the initial active tab as the target.
  InsertNewWebState(/*activate=*/false);
  SimulatePageLoad(test_web_state());

  task_env_.FastForwardBy(base::Seconds(3));
  EXPECT_TRUE(GetPromoInfobar());
}

// Tests that retargeting to an inserted active tab happens at most once per
// first party scheme entry, so opening a second active tab before page load
// cancels the promo.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       FirstPartySchemeSecondNewTabCancelsPromo) {
  ExpectPromoFeatureNeverTriggers(
      feature_engagement::kIPHiOSPromoNonModalAppSwitcherDefaultBrowserFeature);

  [scheduler_ logUserEnteredAppViaFirstPartyScheme];

  // The external link opens in a first new active tab, then the user opens a
  // second active tab before the first finishes loading.
  InsertNewWebState(/*activate=*/true);
  web::FakeWebState* second_web_state = InsertNewWebState(/*activate=*/true);
  SimulatePageLoad(second_web_state);

  task_env_.FastForwardBy(base::Seconds(3));
  EXPECT_FALSE(GetPromoInfobar());
}

// Tests that once the initial tab finishes loading, closing the sole tab and
// inserting a new active tab cancels the pending promo instead of re-arming it.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       FirstPartySchemeNewTabAfterPageLoadCancelsPendingPromo) {
  ExpectPromoFeatureNeverTriggers(
      feature_engagement::kIPHiOSPromoNonModalAppSwitcherDefaultBrowserFeature);

  [scheduler_ logUserEnteredAppViaFirstPartyScheme];
  SimulatePageLoad(test_web_state());

  browser()->GetWebStateList()->CloseWebStateAt(
      0, WebStateList::ClosingReason::kDefault);
  web::FakeWebState* new_web_state = InsertNewWebState(/*activate=*/true);
  SimulatePageLoad(new_web_state);

  task_env_.FastForwardBy(base::Seconds(3));
  EXPECT_FALSE(GetPromoInfobar());
}

// Tests that retargeting is only allowed for the first insertion after a first
// party scheme entry, so a background insertion followed by a new active tab
// cancels the promo instead of retargeting to the unrelated tab.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       FirstPartySchemeBackgroundThenActiveNewTabCancelsPromo) {
  ExpectPromoFeatureNeverTriggers(
      feature_engagement::kIPHiOSPromoNonModalAppSwitcherDefaultBrowserFeature);

  [scheduler_ logUserEnteredAppViaFirstPartyScheme];

  InsertNewWebState(/*activate=*/false);
  web::FakeWebState* new_web_state = InsertNewWebState(/*activate=*/true);
  SimulatePageLoad(new_web_state);

  task_env_.FastForwardBy(base::Seconds(3));
  EXPECT_FALSE(GetPromoInfobar());
}

// Tests that when the link opens in Incognito, a later unrelated new active tab
// in the main `WebStateList` cancels the promo instead of retargeting.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       FirstPartySchemeIncognitoThenNewTabCancelsPromo) {
  ExpectPromoFeatureNeverTriggers(
      feature_engagement::kIPHiOSPromoNonModalAppSwitcherDefaultBrowserFeature);

  [scheduler_ logUserEnteredAppViaFirstPartyScheme];

  // The link opens in Incognito, then the user returns to regular mode and
  // opens a new tab.
  scene_state_.incognitoState.incognitoContentVisible = YES;
  scene_state_.incognitoState.incognitoContentVisible = NO;
  web::FakeWebState* new_web_state = InsertNewWebState(/*activate=*/true);
  SimulatePageLoad(new_web_state);

  task_env_.FastForwardBy(base::Seconds(3));
  EXPECT_FALSE(GetPromoInfobar());
}

// Tests that the completed share event triggers the promo.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestShareCompletedShowsPromo) {
  SetTrackerAllowsPromo(
      feature_engagement::kIPHiOSPromoNonModalShareDefaultBrowserFeature, true);

  [scheduler_ logUserFinishedActivityFlow];
  FinishPageLoad();

  // Advance the timer by the post-share delay. This should trigger the promo.
  task_env_.FastForwardBy(base::Seconds(1));
  EXPECT_TRUE(GetPromoInfobar());
}

// Tests that if the promo can't be shown when the show timer fires, the pending
// state is cleared, so a later trigger can show the promo.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       FailedShowAttemptDoesNotBlockFuturePromos) {
  AllowPromoFeatureEligibility(
      feature_engagement::kIPHiOSPromoNonModalShareDefaultBrowserFeature);
  EXPECT_CALL(
      *mock_tracker_,
      ShouldTriggerHelpUI(testing::Ref(
          feature_engagement::kIPHiOSPromoNonModalShareDefaultBrowserFeature)))
      .WillOnce(testing::Return(false))
      .WillRepeatedly(testing::Return(true));

  // The first attempt is rejected by the tracker when the timer fires.
  [scheduler_ logUserFinishedActivityFlow];
  task_env_.FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(GetPromoInfobar());

  // A later trigger shows the promo.
  [scheduler_ logUserFinishedActivityFlow];
  task_env_.FastForwardBy(base::Seconds(1));
  EXPECT_TRUE(GetPromoInfobar());
}

// Tests that if the promo becomes ineligible before the show timer fires, the
// pending state is cleared, so a later trigger can show the promo.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       PromoBecomingIneligibleBeforeTimerFiresDoesNotBlockFuturePromos) {
  // Eligibility is checked several times while scheduling, so it is toggled
  // around the pending timer rather than stubbed per call.
  bool eligible = true;
  EXPECT_CALL(
      *mock_tracker_,
      WouldTriggerHelpUI(testing::Ref(
          feature_engagement::kIPHiOSPromoNonModalShareDefaultBrowserFeature)))
      .WillRepeatedly(testing::ReturnPointee(&eligible));
  EXPECT_CALL(
      *mock_tracker_,
      ShouldTriggerHelpUI(testing::Ref(
          feature_engagement::kIPHiOSPromoNonModalShareDefaultBrowserFeature)))
      .WillRepeatedly(testing::Return(true));

  // Eligible when scheduled, ineligible when the timer fires.
  [scheduler_ logUserFinishedActivityFlow];
  eligible = false;
  task_env_.FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(GetPromoInfobar());
  eligible = true;

  // A later trigger shows the promo.
  [scheduler_ logUserFinishedActivityFlow];
  task_env_.FastForwardBy(base::Seconds(1));
  EXPECT_TRUE(GetPromoInfobar());
}

// Tests that if the promo can't be shown when the show timer fires,
// backgrounding the app afterwards doesn't record a cancel.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       FailedShowAttemptDoesNotRecordBackgroundCancel) {
  AllowPromoFeatureEligibility(
      feature_engagement::kIPHiOSPromoNonModalShareDefaultBrowserFeature);
  EXPECT_CALL(
      *mock_tracker_,
      ShouldTriggerHelpUI(testing::Ref(
          feature_engagement::kIPHiOSPromoNonModalShareDefaultBrowserFeature)))
      .WillRepeatedly(testing::Return(false));

  base::HistogramTester histogram_tester;
  [scheduler_ logUserFinishedActivityFlow];
  task_env_.FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(GetPromoInfobar());

  [scheduler_ sceneState:nil
      transitionedToActivationLevel:SceneActivationLevelBackground];

  histogram_tester.ExpectBucketCount("IOS.DefaultBrowserPromo.NonModal.Share",
                                     NonModalPromoAction::kBackgroundCancel, 0);
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserPromo.NonModal.FirstImpression",
      NonModalPromoAction::kBackgroundCancel, 0);
}

// Tests that the dismissal of the banner by its timeout is recorded.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestTimeoutDismissesPromo) {
  base::HistogramTester histogram_tester;
  ShowOmniboxPastePromo();

  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserPromo.NonModal.VisitPastedLink",
      NonModalPromoAction::kAppear, 1);

  RemovePromoInfobar();

  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserPromo.NonModal.VisitPastedLink",
      NonModalPromoAction::kTimeout, 1);
  // Check that NSUserDefaults has been updated.
  EXPECT_EQ(UserInteractionWithNonModalPromoCount(), 1);
}

// Tests that if the user takes the promo action, that is handled correctly.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestActionDismissesPromo) {
  base::HistogramTester histogram_tester;
  ShowOmniboxPastePromo();

  if (IsDefaultAppsDestinationAvailable()) {
    [[pip_commands_handler_ expect]
        showPictureInPictureWithConfig:[OCMArg any]];
  } else {
    NSURL* url = [NSURL URLWithString:UIApplicationOpenSettingsURLString];
    [[application_ expect] openURL:url options:{} completionHandler:nil];
  }
  AcceptPromo();

  if (IsDefaultAppsDestinationAvailable()) {
    EXPECT_OCMOCK_VERIFY(pip_commands_handler_);
  } else {
    EXPECT_OCMOCK_VERIFY(application_);
  }

  // The banner is dismissed after the action, which must not be recorded as a
  // timeout.
  RemovePromoInfobar();
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserPromo.NonModal.VisitPastedLink",
      NonModalPromoAction::kAccepted, 1);
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserPromo.NonModal.VisitPastedLink",
      NonModalPromoAction::kTimeout, 0);

  // Check that NSUserDefaults has been updated.
  EXPECT_EQ(UserInteractionWithNonModalPromoCount(), 1);

  // Check that the FET has been updated.
  EXPECT_EQ(GetOmniboxPastePromoInteractionCount(), 1);
}

// Tests that if the user manages to trigger multiple interactions, the
// interactions count is only incremented once.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestMultipleInteractionsOnlyIncrementsCountOnce) {
  ShowOmniboxPastePromo();

  if (IsDefaultAppsDestinationAvailable()) {
    OCMStub(
        [pip_commands_handler_ showPictureInPictureWithConfig:[OCMArg any]]);
  }

  // Attempt to accept the promo 3 times.
  AcceptPromo();
  AcceptPromo();
  AcceptPromo();

  // Check that NSUserDefaults has been updated, incremented only by 1.
  EXPECT_EQ(UserInteractionWithNonModalPromoCount(), 1);

  // Check that the FET has been updated.
  EXPECT_EQ(GetOmniboxPastePromoInteractionCount(), 1);
}

// Tests that a user-initiated dismissal of the banner is recorded as such.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestUserDismissalIsRecorded) {
  base::HistogramTester histogram_tester;
  OverlayRequest* request = nullptr;
  ShowOmniboxPastePromo(&request);
  ASSERT_TRUE(request);

  request->GetCallbackManager()->DispatchResponse(
      OverlayResponse::CreateWithInfo<
          InfobarBannerUserInitiatedDismissalResponse>());
  RemovePromoInfobar();

  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserPromo.NonModal.VisitPastedLink",
      NonModalPromoAction::kDismiss, 1);
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserPromo.NonModal.VisitPastedLink",
      NonModalPromoAction::kTimeout, 0);
}

// Tests that switching to another tab dismisses the shown promo and records it
// as a timeout.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestTabSwitchDismissesShownPromo) {
  base::HistogramTester histogram_tester;
  ShowOmniboxPastePromo();

  auto web_state = std::make_unique<web::FakeWebState>();
  browser()->GetWebStateList()->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::Automatic().Activate());

  EXPECT_FALSE(GetPromoInfobar());
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserPromo.NonModal.VisitPastedLink",
      NonModalPromoAction::kTimeout, 1);
}

// Tests that if the user switches to a different tab before the post-load timer
// finishes, the promo does not show.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestTabSwitchPreventsPromoShown) {
  SetTrackerAllowsPromo(
      feature_engagement::kIPHiOSPromoNonModalUrlPasteDefaultBrowserFeature,
      true);
  [scheduler_ logUserPastedInOmnibox];
  FinishPageLoad();

  // Switch to a new tab.
  auto web_state = std::make_unique<web::FakeWebState>();
  browser()->GetWebStateList()->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::Automatic().Activate());

  task_env_.FastForwardBy(base::Seconds(60));
  EXPECT_FALSE(GetPromoInfobar());
}

// Tests that if a message is triggered on page load, the promo is not shown.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestMessagePreventsPromoShown) {
  SetTrackerAllowsPromo(
      feature_engagement::kIPHiOSPromoNonModalUrlPasteDefaultBrowserFeature,
      true);
  [scheduler_ logUserPastedInOmnibox];
  FinishPageLoad();

  InfobarType type = InfobarType::kInfobarTypePasswordSave;

  std::unique_ptr<InfoBarIOS> added_infobar =
      std::make_unique<FakeInfobarIOS>(type, u"");
  InfoBarIOS* infobar = added_infobar.get();
  InfoBarManagerImpl::FromWebState(test_web_state())
      ->AddInfoBar(std::move(added_infobar));

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      test_web_state(), OverlayModality::kInfobarBanner);
  queue->AddRequest(
      OverlayRequest::CreateWithConfig<InfobarOverlayRequestConfig>(
          infobar, InfobarOverlayType::kBanner, infobar->high_priority()));

  task_env_.FastForwardBy(base::Seconds(60));
  EXPECT_FALSE(GetPromoInfobar());
}

// Tests that another banner being shown dismisses the promo, without recording
// a timeout.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestMessageDismissesShownPromo) {
  base::HistogramTester histogram_tester;
  ShowOmniboxPastePromo();

  // Banners are presented one at a time, so the promo makes room for the new
  // banner.
  AddOtherInfobar();

  EXPECT_FALSE(GetPromoInfobar());
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserPromo.NonModal.VisitPastedLink",
      NonModalPromoAction::kTimeout, 0);
}

// Tests that the promo isn't shown while another banner is presented.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestPresentedBannerPreventsPromoShown) {
  PresentBanner(AddOtherInfobar());

  SetTrackerAllowsPromo(
      feature_engagement::kIPHiOSPromoNonModalUrlPasteDefaultBrowserFeature,
      true);
  [scheduler_ logUserPastedInOmnibox];
  FinishPageLoad();
  task_env_.FastForwardBy(base::Seconds(60));

  EXPECT_FALSE(GetPromoInfobar());
}

// Tests that a promo whose banner was never presented is neither recorded as
// shown nor as timed out.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestUnpresentedPromoIsNotRecorded) {
  base::HistogramTester histogram_tester;
  TriggerOmniboxPastePromo();

  EXPECT_CALL(*mock_tracker_,
              Dismissed(testing::Ref(
                  feature_engagement::
                      kIPHiOSPromoNonModalUrlPasteDefaultBrowserFeature)));
  RemovePromoInfobar();

  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserPromo.NonModal.VisitPastedLink",
      NonModalPromoAction::kAppear, 0);
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserPromo.NonModal.VisitPastedLink",
      NonModalPromoAction::kTimeout, 0);
}

// Tests that opening the popup menu dismisses the promo.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestPopupMenuDismissesPromo) {
  ShowOmniboxPastePromo();

  [scheduler_ logPopupMenuEntered];

  EXPECT_FALSE(GetPromoInfobar());
  EXPECT_EQ(UserInteractionWithNonModalPromoCount(), 0);
}

// Tests that backgrounding the app with the promo showing hides the promo but
// does not update the shown promo count.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestBackgroundingDismissesPromo) {
  ShowOmniboxPastePromo();

  // Background the app.
  [scheduler_ sceneState:nil
      transitionedToActivationLevel:SceneActivationLevelBackground];
  EXPECT_FALSE(GetPromoInfobar());

  // Check that NSUserDefaults has not been updated.
  EXPECT_EQ(UserInteractionWithNonModalPromoCount(), 0);

  // Check that the FET has not been updated.
  EXPECT_EQ(GetOmniboxPastePromoInteractionCount(), 0);
}

// Tests that entering the tab grid with the promo showing hides the promo but
// does not update the shown promo count.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestTabGridDismissesPromo) {
  ShowOmniboxPastePromo();

  // Enter the tab grid.
  EXPECT_CALL(*mock_tracker_,
              Dismissed(testing::Ref(
                  feature_engagement::
                      kIPHiOSPromoNonModalUrlPasteDefaultBrowserFeature)));
  [scheduler_ logTabGridEntered];
  EXPECT_FALSE(GetPromoInfobar());

  // Check that NSUserDefaults has not been updated.
  EXPECT_EQ(UserInteractionWithNonModalPromoCount(), 0);

  // Check that the FET has not been updated.
  EXPECT_EQ(GetOmniboxPastePromoInteractionCount(), 0);
}

// Tests background cancel metric logs correctly.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestBackgroundCancelMetric) {
  SetTrackerAllowsPromo(
      feature_engagement::kIPHiOSPromoNonModalUrlPasteDefaultBrowserFeature,
      true);

  base::HistogramTester histogram_tester;
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultBrowserPromo.NonModal.VisitPastedLink",
      NonModalPromoAction::kBackgroundCancel, 0);

  [scheduler_ logUserPastedInOmnibox];

  [scheduler_ sceneState:nil
      transitionedToActivationLevel:SceneActivationLevelBackground];

  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultBrowserPromo.NonModal.VisitPastedLink",
      NonModalPromoAction::kBackgroundCancel, 1);
}

// Tests background cancel metric is not logged after a promo is shown.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestBackgroundCancelMetricNotLogAfterPromoShown) {
  base::HistogramTester histogram_tester;
  ShowOmniboxPastePromo();

  [scheduler_ sceneState:nil
      transitionedToActivationLevel:SceneActivationLevelBackground];

  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserPromo.NonModal.VisitPastedLink",
      NonModalPromoAction::kBackgroundCancel, 0);
}

// Tests background cancel metric is not logged after a promo is dismissed.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestBackgroundCancelMetricNotLogAfterPromoDismiss) {
  base::HistogramTester histogram_tester;
  ShowOmniboxPastePromo();

  RemovePromoInfobar();

  [scheduler_ sceneState:nil
      transitionedToActivationLevel:SceneActivationLevelBackground];

  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserPromo.NonModal.VisitPastedLink",
      NonModalPromoAction::kBackgroundCancel, 0);
}

// Tests background cancel metric is not logged when a promo can't be shown.
// Prevents crbug.com/1221379 regression.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestBackgroundCancelMetricDoesNotLogWhenPromoNotShown) {
  base::HistogramTester histogram_tester;
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultBrowserPromo.NonModal.VisitPastedLink",
      NonModalPromoAction::kBackgroundCancel, 0);

  // Disable the promo by creating a fake cool down.
  NSUserDefaults* standardDefaults = [NSUserDefaults standardUserDefaults];
  [standardDefaults setObject:[NSDate date]
                       forKey:@"lastTimeUserInteractedWithFullscreenPromo"];
  SetTrackerAllowsPromo(
      feature_engagement::kIPHiOSPromoNonModalUrlPasteDefaultBrowserFeature,
      false);

  [scheduler_ logUserPastedInOmnibox];
  FinishPageLoad();

  // Advance the timer by the post-load delay. This should not trigger the
  // promo.
  task_env_.FastForwardBy(base::Seconds(3));
  task_env_.FastForwardBy(base::Seconds(100));
  EXPECT_FALSE(GetPromoInfobar());

  [scheduler_ sceneState:nil
      transitionedToActivationLevel:SceneActivationLevelBackground];

  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserPromo.NonModal.VisitPastedLink",
      NonModalPromoAction::kBackgroundCancel, 0);
}

// Tests that if the user currently has Chrome as default, the promo does not
// show. Prevents regression of crbug.com/1224875
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest, NoPromoIfDefault) {
  // Mark Chrome as currently default
  LogOpenHTTPURLFromExternalURL();

  [scheduler_ logUserPastedInOmnibox];
  FinishPageLoad();

  task_env_.FastForwardBy(base::Seconds(60));
  EXPECT_FALSE(GetPromoInfobar());
}

// Tests that if the promo can't be shown, the state is cleaned up, so a
// DCHECK is not fired on the next page load. Prevents regression of
// crbug.com/1224427
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       NoDCHECKIfPromoNotShown) {
  SetTrackerAllowsPromo(
      feature_engagement::kIPHiOSPromoNonModalUrlPasteDefaultBrowserFeature,
      true);

  [scheduler_ logUserPastedInOmnibox];

  // Switch to a new tab before loading a page. This will prevent the promo from
  // showing.
  auto web_state = std::make_unique<web::FakeWebState>();
  browser()->GetWebStateList()->InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::Automatic().Activate());

  // Activate the first page again.
  browser()->GetWebStateList()->ActivateWebStateAt(0);
  FinishPageLoad();

  // Advance the timer, the promo should not show and there should be no
  // DCHECK.
  task_env_.FastForwardBy(base::Seconds(60));
  EXPECT_FALSE(GetPromoInfobar());
}

// Tests that backgrounding the app will not record anything if promo couldn't
// have been displayed. See b/326565601.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestBackgroundingDoesNotRecordIfCannotDisplayPromo) {
  SetTrackerAllowsPromo(
      feature_engagement::kIPHiOSPromoNonModalUrlPasteDefaultBrowserFeature,
      false);

  base::HistogramTester histogram_tester;
  [scheduler_ logUserPastedInOmnibox];

  // Background the app before page is finished loading.
  test_web_state()->SetLoading(true);
  [scheduler_ sceneState:nil
      transitionedToActivationLevel:SceneActivationLevelBackground];

  // Check that backgrounding did not record any metrics.
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultBrowserPromo.NonModal.VisitPastedLink",
      NonModalPromoAction::kBackgroundCancel, 0);
}

// Tests that entering the tab grid cancels a pending show timer.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestTabGridEnteredCancelsPendingTimer) {
  ExpectPromoFeatureNeverTriggers(
      feature_engagement::kIPHiOSPromoNonModalShareDefaultBrowserFeature);

  [scheduler_ logUserFinishedActivityFlow];
  [scheduler_ logTabGridEntered];

  task_env_.FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(GetPromoInfobar());
}

// Tests that opening the popup menu cancels a pending show timer.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestPopupMenuEnteredCancelsPendingTimer) {
  ExpectPromoFeatureNeverTriggers(
      feature_engagement::kIPHiOSPromoNonModalShareDefaultBrowserFeature);

  [scheduler_ logUserFinishedActivityFlow];
  [scheduler_ logPopupMenuEntered];

  task_env_.FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(GetPromoInfobar());
}

// Tests that the promo is not triggered while the tab grid is visible.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestDoesNotShowPromoWhenTabGridVisible) {
  ExpectPromoFeatureNeverTriggers(
      feature_engagement::kIPHiOSPromoNonModalShareDefaultBrowserFeature);

  scene_state_.tabGridState.tabGridVisible = YES;
  [scheduler_ logUserFinishedActivityFlow];

  task_env_.FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(GetPromoInfobar());
}

// Tests that the browser view leaving the hierarchy cancels a pending timer
// and dismisses a showing promo without recording a timeout.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestBrowserViewLeavingHierarchyDismissesPromo) {
  BrowserViewVisibilityNotifierBrowserAgent* visibility_notifier =
      BrowserViewVisibilityNotifierBrowserAgent::FromBrowser(browser());
  ASSERT_TRUE(visibility_notifier);
  auto notify_visibility = visibility_notifier->GetNotificationCallback();

  // Leaving the view hierarchy cancels a pending show timer.
  ExpectPromoFeatureNeverTriggers(
      feature_engagement::kIPHiOSPromoNonModalShareDefaultBrowserFeature);
  [scheduler_ logUserFinishedActivityFlow];
  notify_visibility.Run(BrowserViewVisibilityState::kNotInViewHierarchy,
                        BrowserViewVisibilityState::kVisible);
  task_env_.FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(GetPromoInfobar());

  // Returning to visible allows a subsequent promo to show, and leaving again
  // dismisses it without recording a timeout.
  notify_visibility.Run(BrowserViewVisibilityState::kVisible,
                        BrowserViewVisibilityState::kNotInViewHierarchy);
  base::HistogramTester histogram_tester;
  ShowOmniboxPastePromo();

  notify_visibility.Run(BrowserViewVisibilityState::kNotInViewHierarchy,
                        BrowserViewVisibilityState::kVisible);
  EXPECT_FALSE(GetPromoInfobar());
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserPromo.NonModal.VisitPastedLink",
      NonModalPromoAction::kTimeout, 0);
}

// Tests that backgrounding after the infobar is queued, before the banner is
// presented, records a background cancel.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestBackgroundingBeforeBannerPresentedRecordsCancel) {
  base::HistogramTester histogram_tester;
  TriggerOmniboxPastePromo();

  [scheduler_ sceneState:nil
      transitionedToActivationLevel:SceneActivationLevelBackground];

  EXPECT_FALSE(GetPromoInfobar());
  histogram_tester.ExpectUniqueSample(
      "IOS.DefaultBrowserPromo.NonModal.VisitPastedLink",
      NonModalPromoAction::kBackgroundCancel, 1);
}

// Tests that disabling scene UI cancels a pending show timer so it does not
// fire after UI is re-enabled.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestDisablingUICancelsPendingTimer) {
  ExpectPromoFeatureNeverTriggers(
      feature_engagement::kIPHiOSPromoNonModalShareDefaultBrowserFeature);

  [scheduler_ logUserFinishedActivityFlow];
  [scheduler_ sceneStateDidDisableUI:scene_state_];
  [scheduler_ sceneStateDidEnableUI:scene_state_];

  task_env_.FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(GetPromoInfobar());
}

// Tests that accepting or user-dismissing before the banner is presented does
// not record action or dismissal metrics.
TEST_F(NonModalDefaultBrowserPromoSchedulerSceneAgentTest,
       TestActionAndDismissIgnoredBeforeBannerPresented) {
  base::HistogramTester histogram_tester;
  TriggerOmniboxPastePromo();

  AcceptPromo();

  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserPromo.NonModal.VisitPastedLink",
      NonModalPromoAction::kAccepted, 0);
}
}  // namespace
