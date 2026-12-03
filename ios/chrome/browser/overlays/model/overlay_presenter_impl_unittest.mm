// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/overlays/model/overlay_presenter_impl.h"

#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/application_delegate/fake_startup_information.h"
#import "ios/chrome/app/profile/profile_init_stage.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/app/profile/profile_state_test_utils.h"
#import "ios/chrome/browser/overlays/model/overlay_request_queue_impl.h"
#import "ios/chrome/browser/overlays/model/public/overlay_modality.h"
#import "ios/chrome/browser/overlays/model/public/overlay_presenter_observer.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request.h"
#import "ios/chrome/browser/overlays/model/test/fake_overlay_presentation_context.h"
#import "ios/chrome/browser/overlays/model/test/fake_overlay_request_cancel_handler.h"
#import "ios/chrome/browser/overlays/model/test/fake_overlay_user_data.h"
#import "ios/chrome/browser/shared/coordinator/scene/test/fake_scene_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_opener.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/platform_test.h"

namespace {
// Mock queue observer.
class MockOverlayPresenterObserver : public OverlayPresenterObserver {
 public:
  MockOverlayPresenterObserver() {}
  ~MockOverlayPresenterObserver() override {}

  MOCK_METHOD3(WillShowOverlay, void(OverlayPresenter*, OverlayRequest*, bool));
  MOCK_METHOD2(DidHideOverlay, void(OverlayPresenter*, OverlayRequest*));

  // OverlayPresenter's ObserverList checks that it is empty upon deallocation,
  // so a custom verification implemetation must be created.
  void OverlayPresenterDestroyed(OverlayPresenter* presenter) override {
    presenter_destroyed_ = true;
    presenter->RemoveObserver(this);
    presenter->SetPresentationContext(nullptr);
  }
  bool presenter_destroyed() const { return presenter_destroyed_; }

 private:
  bool presenter_destroyed_ = false;
};
}  // namespace

// Test fixture for OverlayPresenterImpl.
class OverlayPresenterImplTest : public PlatformTest {
 public:
  OverlayPresenterImplTest() {
    profile_ = TestProfileIOS::Builder().Build();
    startup_information_ = [[FakeStartupInformation alloc] init];
    app_state_ =
        [[AppState alloc] initWithStartupInformation:startup_information_];
    profile_state_ = [[ProfileState alloc] initWithAppState:app_state_];
    scene_state_ = [[FakeSceneState alloc] initWithProfile:profile_.get()];
    scene_state_.profileState = profile_state_;
    profile_state_.profile = profile_.get();
    browser_ = std::make_unique<TestBrowser>(profile_.get(), scene_state_);
    OverlayPresenterImpl::Container::CreateForUserData(browser_.get(),
                                                       browser_.get());
    presenter().AddObserver(&observer_);
  }
  ~OverlayPresenterImplTest() override {
    [scene_state_ shutdown];
    scene_state_ = nil;

    if (browser_) {
      presenter().RemoveObserver(&observer_);
      presenter().SetPresentationContext(nullptr);
    }
  }
  ProfileState* profile_state() { return profile_state_; }
  WebStateList* web_state_list() { return browser_->GetWebStateList(); }
  web::WebState* active_web_state() {
    return web_state_list()->GetActiveWebState();
  }
  OverlayPresenterImpl& presenter() {
    return PresenterForBrowser(browser_.get());
  }
  OverlayPresenterImpl& PresenterForBrowser(Browser* browser) {
    return *OverlayPresenterImpl::Container::FromUserData(browser)
                ->PresenterForModality(OverlayModality::kWebContentArea);
  }
  // Sets up `presenter()` to present in `presentation_context()`, then
  // activates a new WebState with a request. Returns the presented request.
  OverlayRequest* PresentRequestInNewActiveWebState() {
    SetProfileStateInitStage(profile_state_, ProfileInitStage::kNormalUI);
    presenter().SetPresentationContext(&presentation_context_);
    web_state_list()->InsertWebState(
        std::make_unique<web::FakeWebState>(),
        WebStateList::InsertionParams::Automatic().Activate());
    OverlayRequest* request = AddRequest(active_web_state());
    EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
              presentation_context_.GetPresentationState(request));
    return request;
  }
  // Moves `web_state` to a new Browser in the same profile, as when the user
  // drags a tab to another window, while the UI of its presented `request` is
  // being dismissed. Verifies that observers are notified that `request` was
  // hidden during the move, since the new Browser's presenter takes over the
  // queue owning `request` and may destroy it. Returns the new Browser.
  std::unique_ptr<Browser> MoveWebStateToNewBrowserWhileDismissing(
      web::WebState* web_state,
      OverlayRequest* request) {
    std::unique_ptr<Browser> browser = CreateBrowserWithPresenter();
    EXPECT_CALL(observer_, DidHideOverlay(&presenter(), request));
    MoveWebStateToBrowser(web_state, browser.get());
    testing::Mock::VerifyAndClearExpectations(&observer_);
    return browser;
  }
  // Creates a Browser in the same profile, as for another window. Its
  // presenter is created eagerly so that it becomes the delegate of the queues
  // of inserted WebStates.
  std::unique_ptr<Browser> CreateBrowserWithPresenter() {
    auto browser = std::make_unique<TestBrowser>(profile_.get(), scene_state_);
    OverlayPresenterImpl::Container::CreateForUserData(browser.get(),
                                                       browser.get());
    PresenterForBrowser(browser.get());
    return browser;
  }
  // Moves `web_state` from the fixture's Browser to `browser`.
  void MoveWebStateToBrowser(web::WebState* web_state, Browser* browser) {
    browser->GetWebStateList()->InsertWebState(
        web_state_list()->DetachWebStateAt(
            web_state_list()->GetIndexOfWebState(web_state)),
        WebStateList::InsertionParams::Automatic().Activate());
  }
  FakeOverlayPresentationContext& presentation_context() {
    return presentation_context_;
  }
  MockOverlayPresenterObserver& observer() { return observer_; }
  FakeStartupInformation* startup_information() { return startup_information_; }

  OverlayRequestQueueImpl* GetQueueForWebState(web::WebState* web_state) {
    if (!web_state) {
      return nullptr;
    }
    OverlayRequestQueueImpl::Container::CreateForWebState(web_state);
    return OverlayRequestQueueImpl::Container::FromWebState(web_state)
        ->QueueForModality(OverlayModality::kWebContentArea);
  }

  OverlayRequest* InsertRequest(web::WebState* web_state,
                                size_t index,
                                bool expect_presentation = true) {
    OverlayRequestQueueImpl* queue = GetQueueForWebState(web_state);
    if (!queue) {
      return nullptr;
    }
    std::unique_ptr<OverlayRequest> inserted_request =
        OverlayRequest::CreateWithConfig<FakeOverlayUserData>();
    OverlayRequest* request = inserted_request.get();
    if (expect_presentation) {
      EXPECT_CALL(observer(), WillShowOverlay(&presenter(), request,
                                              /*initial_presentation=*/true));
    }
    GetQueueForWebState(web_state)->InsertRequest(index,
                                                  std::move(inserted_request));
    return request;
  }

  OverlayRequest* AddRequest(web::WebState* web_state,
                             bool expect_presentation = true) {
    return InsertRequest(web_state, GetQueueForWebState(web_state)->size(),
                         expect_presentation);
  }

  void DeleteBrowser() { browser_ = nullptr; }

 private:
  web::WebTaskEnvironment task_environment_;
  MockOverlayPresenterObserver observer_;
  FakeStartupInformation* startup_information_;
  AppState* app_state_;
  ProfileState* profile_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  FakeSceneState* scene_state_;
  std::unique_ptr<Browser> browser_;
  FakeOverlayPresentationContext presentation_context_;
};

// Tests that setting the presentation context will present overlays requested
// before the delegate is provided.
TEST_F(OverlayPresenterImplTest, PresentAfterSettingPresentationContext) {
  SetProfileStateInitStage(profile_state(), ProfileInitStage::kNormalUI);
  // Add a WebState to the list and add a request to that WebState's queue.
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  OverlayRequest* request = AddRequest(active_web_state());
  ASSERT_EQ(FakeOverlayPresentationContext::PresentationState::kNotPresented,
            presentation_context().GetPresentationState(request));

  // Set the UI delegate and verify that the request has been presented.
  presenter().SetPresentationContext(&presentation_context());
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(request));
  EXPECT_TRUE(presenter().IsShowingOverlayUI());
}

// Tests that the overlays will only present when the profile init stage is
// normal, queueing the request until then.
TEST_F(OverlayPresenterImplTest, PresentAfterProfileInitStageNormal) {
  // Add a WebState to the list and add a request to that WebState's queue.
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  OverlayRequest* request = AddRequest(active_web_state());
  ASSERT_EQ(FakeOverlayPresentationContext::PresentationState::kNotPresented,
            presentation_context().GetPresentationState(request));

  // Set the UI delegate and verify that the request has been presented.
  presenter().SetPresentationContext(&presentation_context());

  SetProfileStateInitStage(profile_state(), ProfileInitStage::kStart);
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kNotPresented,
            presentation_context().GetPresentationState(request));
  EXPECT_FALSE(presenter().IsShowingOverlayUI());

  SetProfileStateInitStage(profile_state(), ProfileInitStage::kNormalUI);
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(request));
  EXPECT_TRUE(presenter().IsShowingOverlayUI());
}

// Tests that requested overlays are presented when added to the active queue
// after the presentation context has been provided.
TEST_F(OverlayPresenterImplTest, PresentAfterRequestAddedToActiveQueue) {
  SetProfileStateInitStage(profile_state(), ProfileInitStage::kNormalUI);
  // Add a WebState to the list and add a request to that WebState's queue.
  presenter().SetPresentationContext(&presentation_context());
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  OverlayRequest* request = AddRequest(active_web_state());
  // Verify that the requested overlay has been presented.
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(request));
  EXPECT_TRUE(presenter().IsShowingOverlayUI());
}

// Tests that the requested overlay is presented when inserted to the front of
// the active queue while already presenting overlay UI for its front request.
TEST_F(OverlayPresenterImplTest,
       PresentAfterRequestInsertedToFrontOfActiveQueue) {
  SetProfileStateInitStage(profile_state(), ProfileInitStage::kNormalUI);
  // Add a WebState to the list and add a request to that WebState's queue.
  presenter().SetPresentationContext(&presentation_context());
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  OverlayRequest* request = AddRequest(active_web_state());
  // Verify that the requested overlay has been presented.
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(request));
  EXPECT_TRUE(presenter().IsShowingOverlayUI());
  // Insert a request in front of the `request` and verify that the inserted
  // request's UI is presented while `request`'s UI is hidden.
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), request));
  OverlayRequest* inserted_request =
      InsertRequest(active_web_state(), /*index=*/0);
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(inserted_request));
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kHidden,
            presentation_context().GetPresentationState(request));
  EXPECT_TRUE(presenter().IsShowingOverlayUI());
  // Dismiss `inserted_request`'s UI check that the `request`'s UI is presented
  // again.
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), inserted_request));
  EXPECT_CALL(observer(), WillShowOverlay(&presenter(), request,
                                          /*initial_presentation=*/false));
  presentation_context().SimulateDismissalForRequest(
      inserted_request, OverlayDismissalReason::kUserInteraction);
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kUserDismissed,
            presentation_context().GetPresentationState(inserted_request));
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(request));
  EXPECT_TRUE(presenter().IsShowingOverlayUI());
}

// Tests that requested overlays are presented when the presentation context is
// activated.
TEST_F(OverlayPresenterImplTest, PresentAfterContextActivation) {
  SetProfileStateInitStage(profile_state(), ProfileInitStage::kNormalUI);
  // Add a WebState to the list and add a request to that WebState's queue.
  presentation_context().SetPresentationCapabilities(
      OverlayPresentationContext::UIPresentationCapabilities::kNone);
  presenter().SetPresentationContext(&presentation_context());
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  OverlayRequest* request = AddRequest(active_web_state());
  ASSERT_EQ(FakeOverlayPresentationContext::PresentationState::kNotPresented,
            presentation_context().GetPresentationState(request));

  // Activate the presentation context and verify that the UI is presented.
  presentation_context().SetPresentationCapabilities(
      OverlayPresentationContext::UIPresentationCapabilities::kPresented);
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(request));
  EXPECT_TRUE(presenter().IsShowingOverlayUI());
}

// Tests that presented overlay UI is hidden when the presentation context is
// deactivated.
TEST_F(OverlayPresenterImplTest, HideAfterContextDeactivation) {
  SetProfileStateInitStage(profile_state(), ProfileInitStage::kNormalUI);
  // Add a WebState to the list and add a request to that WebState's queue.
  presenter().SetPresentationContext(&presentation_context());
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  OverlayRequest* request = AddRequest(active_web_state());
  ASSERT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(request));
  ASSERT_TRUE(presenter().IsShowingOverlayUI());

  // Deactivate the presentation context and verify that the UI is hidden.
  presentation_context().SetPresentationCapabilities(
      OverlayPresentationContext::UIPresentationCapabilities::kNone);
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kHidden,
            presentation_context().GetPresentationState(request));
  EXPECT_FALSE(presenter().IsShowingOverlayUI());
}

// Tests resetting the presentation context.  The UI should be cancelled in the
// previous context and presented in the new context.
TEST_F(OverlayPresenterImplTest, ResetPresentationContext) {
  SetProfileStateInitStage(profile_state(), ProfileInitStage::kNormalUI);
  // Add a WebState to the list and add a request to that WebState's queue.
  presenter().SetPresentationContext(&presentation_context());
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  web::WebState* web_state = active_web_state();
  OverlayRequest* request = AddRequest(web_state);
  OverlayRequestQueueImpl* queue = GetQueueForWebState(web_state);

  ASSERT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(request));
  ASSERT_TRUE(presenter().IsShowingOverlayUI());

  // Reset the presentation context and verify that the overlay UI is cancelled
  // in the previous context and presented in the new context.
  FakeOverlayPresentationContext new_presentation_context;
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), request));
  EXPECT_CALL(observer(), WillShowOverlay(&presenter(), request,
                                          /*initial_presentation=*/true));
  presenter().SetPresentationContext(&new_presentation_context);
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kCancelled,
            presentation_context().GetPresentationState(request));
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            new_presentation_context.GetPresentationState(request));
  EXPECT_EQ(request, queue->front_request());
  EXPECT_TRUE(presenter().IsShowingOverlayUI());

  // Reset the UI delegate to nullptr and verify that the overlay UI is
  // cancelled in `new_presentation_context`'s context.
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), request));
  presenter().SetPresentationContext(nullptr);
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kCancelled,
            new_presentation_context.GetPresentationState(request));
  EXPECT_EQ(request, queue->front_request());
  EXPECT_FALSE(presenter().IsShowingOverlayUI());
}

// Tests changing the active WebState while no overlays are presented over the
// current active WebState.
TEST_F(OverlayPresenterImplTest, ChangeActiveWebStateWhileNotPresenting) {
  SetProfileStateInitStage(profile_state(), ProfileInitStage::kNormalUI);
  // Add a WebState to the list and activate it.
  presenter().SetPresentationContext(&presentation_context());
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());

  // Create a new WebState with a queued request and add it as the new active
  // WebState.
  auto passed_web_state = std::make_unique<web::FakeWebState>();
  web::WebState* second_web_state = passed_web_state.get();
  OverlayRequest* request = AddRequest(second_web_state);
  web_state_list()->InsertWebState(
      std::move(passed_web_state),
      WebStateList::InsertionParams::Automatic().Activate());

  // Verify that the new active WebState's overlay is being presented.
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(request));
  EXPECT_TRUE(presenter().IsShowingOverlayUI());
}

// Tests changing the active WebState while is it presenting an overlay.
TEST_F(OverlayPresenterImplTest, ChangeActiveWebStateWhilePresenting) {
  SetProfileStateInitStage(profile_state(), ProfileInitStage::kNormalUI);
  // Add a WebState to the list and add a request to that WebState's queue.
  presenter().SetPresentationContext(&presentation_context());
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  web::WebState* first_web_state = active_web_state();
  OverlayRequest* first_request = AddRequest(first_web_state);
  ASSERT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(first_request));
  ASSERT_TRUE(presenter().IsShowingOverlayUI());

  // Create a new WebState with a queued request and add it as the new active
  // WebState.
  auto passed_web_state = std::make_unique<web::FakeWebState>();
  web::WebState* second_web_state = passed_web_state.get();
  OverlayRequest* second_request = AddRequest(second_web_state);
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), first_request));
  web_state_list()->InsertWebState(
      std::move(passed_web_state),
      WebStateList::InsertionParams::Automatic().Activate());

  // Verify that the previously shown overlay is hidden and that the overlay for
  // the new active WebState is presented.
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kHidden,
            presentation_context().GetPresentationState(first_request));
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(second_request));
  EXPECT_TRUE(presenter().IsShowingOverlayUI());

  // Reactivate the first WebState and verify that its overlay is presented
  // while the second WebState's overlay is hidden.
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), second_request));
  EXPECT_CALL(observer(), WillShowOverlay(&presenter(), first_request,
                                          /*initial_presentation=*/false));
  web_state_list()->ActivateWebStateAt(0);
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(first_request));
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kHidden,
            presentation_context().GetPresentationState(second_request));
  EXPECT_TRUE(presenter().IsShowingOverlayUI());
}

// Tests replacing the active WebState while it is presenting an overlay.
TEST_F(OverlayPresenterImplTest, ReplaceActiveWebState) {
  SetProfileStateInitStage(profile_state(), ProfileInitStage::kNormalUI);
  // Add a WebState to the list and add a request to that WebState's queue.
  presenter().SetPresentationContext(&presentation_context());
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  web::WebState* first_web_state = active_web_state();
  OverlayRequest* first_request = AddRequest(first_web_state);
  ASSERT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(first_request));
  ASSERT_TRUE(presenter().IsShowingOverlayUI());

  // Replace `first_web_state` with a new active WebState with a queued request.
  auto passed_web_state = std::make_unique<web::FakeWebState>();
  web::WebState* replacement_web_state = passed_web_state.get();
  OverlayRequest* replacement_request = AddRequest(replacement_web_state);
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), first_request));
  web_state_list()->ReplaceWebStateAt(/*index=*/0, std::move(passed_web_state));

  // Verify that the previously shown overlay is canceled and that the overlay
  // for the replacement WebState is presented.
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kCancelled,
            presentation_context().GetPresentationState(first_request));
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(replacement_request));
  EXPECT_TRUE(presenter().IsShowingOverlayUI());
}

// Tests removing the active WebState while it is presenting an overlay.
TEST_F(OverlayPresenterImplTest, RemoveActiveWebState) {
  SetProfileStateInitStage(profile_state(), ProfileInitStage::kNormalUI);
  // Add a WebState to the list and add a request to that WebState's queue.
  presenter().SetPresentationContext(&presentation_context());
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  web::WebState* web_state = active_web_state();
  OverlayRequest* request = AddRequest(web_state);
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(request));
  EXPECT_TRUE(presenter().IsShowingOverlayUI());

  // Remove the WebState and verify that its overlay was cancelled.
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), request));
  web_state_list()->CloseWebStateAt(/*index=*/0,
                                    WebStateList::ClosingReason::kDefault);
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kCancelled,
            presentation_context().GetPresentationState(request));
}

// Tests detaching the active WebState while it is presenting an overlay and
// removing the presenter as the queue's delegate.
TEST_F(OverlayPresenterImplTest, DetachWebStateRemoveDelegate) {
  SetProfileStateInitStage(profile_state(), ProfileInitStage::kNormalUI);
  // Add a WebState to the list and add a request to that WebState's queue.
  presenter().SetPresentationContext(&presentation_context());
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  web::WebState* web_state = active_web_state();
  OverlayRequest* request = AddRequest(web_state);
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(request));
  EXPECT_TRUE(presenter().IsShowingOverlayUI());

  presentation_context().SetDismissalCallbacksEnabled(false);
  // Remove the WebState and verify that its overlay was cancelled.
  std::unique_ptr<web::WebState> detached_web_state =
      web_state_list()->DetachWebStateAt(/*index=*/0);
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), request));
  GetQueueForWebState(detached_web_state.get())->SetDelegate(nullptr);
  presentation_context().SetDismissalCallbacksEnabled(true);
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kCancelled,
            presentation_context().GetPresentationState(request));
}

// Tests detaching the active WebState while it is presenting an overlay and
// cancelling all requests before the dismissal callback for the presenting
// overlay executes.
TEST_F(OverlayPresenterImplTest,
       DetachWebStateCancelRequestBeforeDismissalCallback) {
  SetProfileStateInitStage(profile_state(), ProfileInitStage::kNormalUI);
  // Add a WebState to the list and add a request to that WebState's queue.
  presenter().SetPresentationContext(&presentation_context());
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  web::WebState* web_state = active_web_state();
  OverlayRequest* request = AddRequest(web_state);
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(request));
  EXPECT_TRUE(presenter().IsShowingOverlayUI());

  presentation_context().SetDismissalCallbacksEnabled(false);
  // Remove the WebState and verify that its overlay was cancelled.
  std::unique_ptr<web::WebState> detached_web_state =
      web_state_list()->DetachWebStateAt(/*index=*/0);
  GetQueueForWebState(detached_web_state.get())->CancelAllRequests();
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), request));
  presentation_context().SetDismissalCallbacksEnabled(true);
}

// Tests detaching the active WebState while it is presenting an overlay and
// executing the dismissal callback after detachment.
TEST_F(OverlayPresenterImplTest,
       DetachWebStateDismissalCallbackCallsDidHideOverlay) {
  SetProfileStateInitStage(profile_state(), ProfileInitStage::kNormalUI);
  // Add a WebState to the list and add a request to that WebState's queue.
  presenter().SetPresentationContext(&presentation_context());
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  web::WebState* web_state = active_web_state();
  OverlayRequest* request = AddRequest(web_state);
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(request));
  EXPECT_TRUE(presenter().IsShowingOverlayUI());

  presentation_context().SetDismissalCallbacksEnabled(false);
  // Remove the WebState and verify that its overlay was cancelled.
  std::unique_ptr<web::WebState> detached_web_state =
      web_state_list()->DetachWebStateAt(/*index=*/0);
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), request));
  presentation_context().SetDismissalCallbacksEnabled(true);
}

// Tests moving the active WebState to another Browser while its presented
// overlay is being hidden for a request inserted in front of it. The presented
// request is no longer the front request, but the presenter must still release
// it when replaced as the queue's delegate, since the other Browser can destroy
// it before the dismissal finishes.
TEST_F(OverlayPresenterImplTest,
       MoveWebStateWhileHidingForRequestInsertedToFront) {
  OverlayRequest* request = PresentRequestInNewActiveWebState();
  web::WebState* web_state = active_web_state();

  // Insert a request in front of `request` while `request`'s UI dismissal is
  // still in progress.
  presentation_context().SetDismissalCallbacksEnabled(false);
  InsertRequest(web_state, /*index=*/0, /*expect_presentation=*/false);
  ASSERT_EQ(request, GetQueueForWebState(web_state)->GetRequest(/*index=*/1));
  std::unique_ptr<Browser> other_browser =
      MoveWebStateToNewBrowserWhileDismissing(web_state, request);

  // Destroy `request` from the other Browser, then finish the dismissal. The
  // presenter must not access `request` anymore.
  GetQueueForWebState(web_state)->CancelRequest(request);
  presentation_context().SetDismissalCallbacksEnabled(true);
  EXPECT_FALSE(presenter().IsShowingOverlayUI());
}

// Tests moving an inactive WebState to another Browser while its presented
// overlay is being hidden for a WebState activation, after a request was
// inserted in front of the presented request.
TEST_F(OverlayPresenterImplTest,
       MoveInactiveWebStateWhileHidingWithRequestInsertedToFront) {
  OverlayRequest* request = PresentRequestInNewActiveWebState();
  web::WebState* web_state = active_web_state();

  // Activate another WebState while `request`'s UI dismissal is still in
  // progress, then insert a request in front of `request`.
  presentation_context().SetDismissalCallbacksEnabled(false);
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  ASSERT_NE(web_state, active_web_state());
  InsertRequest(web_state, /*index=*/0, /*expect_presentation=*/false);
  ASSERT_EQ(request, GetQueueForWebState(web_state)->GetRequest(/*index=*/1));
  std::unique_ptr<Browser> other_browser =
      MoveWebStateToNewBrowserWhileDismissing(web_state, request);

  // Destroy `request` from the other Browser, then finish the dismissal. The
  // presenter must not access `request` anymore.
  GetQueueForWebState(web_state)->CancelRequest(request);
  presentation_context().SetDismissalCallbacksEnabled(true);
  EXPECT_FALSE(presenter().IsShowingOverlayUI());
}

// Tests moving the presenting WebState to another Browser before its overlay
// UI is dismissed, then destroying the presented request from the other
// Browser before the dismissal finishes. Unlike the case where a request was
// inserted in front of the presented request, the presented request is the
// front request here.
TEST_F(OverlayPresenterImplTest, MoveWebStateWhileDismissingThenCancelRequest) {
  OverlayRequest* request = PresentRequestInNewActiveWebState();
  web::WebState* web_state = active_web_state();

  presentation_context().SetDismissalCallbacksEnabled(false);
  std::unique_ptr<Browser> other_browser =
      MoveWebStateToNewBrowserWhileDismissing(web_state, request);

  GetQueueForWebState(web_state)->CancelRequest(request);
  presentation_context().SetDismissalCallbacksEnabled(true);
  EXPECT_FALSE(presenter().IsShowingOverlayUI());
}

// Tests moving the active WebState to another Browser while its presented
// overlay is being hidden for a request inserted in front of it, then closing
// the WebState in the other Browser before the dismissal finishes.
TEST_F(OverlayPresenterImplTest,
       MoveWebStateWhileHidingForRequestInsertedToFrontThenClose) {
  OverlayRequest* request = PresentRequestInNewActiveWebState();
  web::WebState* web_state = active_web_state();

  presentation_context().SetDismissalCallbacksEnabled(false);
  InsertRequest(web_state, /*index=*/0, /*expect_presentation=*/false);
  std::unique_ptr<Browser> other_browser =
      MoveWebStateToNewBrowserWhileDismissing(web_state, request);

  WebStateList* other_web_state_list = other_browser->GetWebStateList();
  other_web_state_list->CloseWebStateAt(
      other_web_state_list->GetIndexOfWebState(web_state),
      WebStateList::ClosingReason::kUserAction);
  presentation_context().SetDismissalCallbacksEnabled(true);
  EXPECT_FALSE(presenter().IsShowingOverlayUI());
}

// Tests activating a WebState after the presenting WebState was moved to
// another Browser, while the presented overlay's dismissal is still in
// progress. The presenter has already released the presented request, so there
// is no UI to hide, and it must present the new active request once the
// dismissal finishes.
TEST_F(OverlayPresenterImplTest,
       ActivateWebStateAfterMovingPresentingWebState) {
  OverlayRequest* request = PresentRequestInNewActiveWebState();
  web::WebState* web_state = active_web_state();

  presentation_context().SetDismissalCallbacksEnabled(false);
  std::unique_ptr<Browser> other_browser =
      MoveWebStateToNewBrowserWhileDismissing(web_state, request);

  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  OverlayRequest* next_request = AddRequest(active_web_state());
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kNotPresented,
            presentation_context().GetPresentationState(next_request));

  presentation_context().SetDismissalCallbacksEnabled(true);
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(next_request));
  EXPECT_TRUE(presenter().IsShowingOverlayUI());
}

// Tests resetting the presentation context after the presenting WebState was
// moved to another Browser, while the presented overlay's dismissal is still in
// progress. Dismissals in the new presentation context must be handled
// normally.
TEST_F(OverlayPresenterImplTest,
       ResetPresentationContextAfterMovingPresentingWebState) {
  OverlayRequest* request = PresentRequestInNewActiveWebState();
  web::WebState* web_state = active_web_state();

  presentation_context().SetDismissalCallbacksEnabled(false);
  std::unique_ptr<Browser> other_browser =
      MoveWebStateToNewBrowserWhileDismissing(web_state, request);

  // Switch to a new presentation context, then finish the dismissal in the old
  // one, which the presenter ignores.
  FakeOverlayPresentationContext new_presentation_context;
  presenter().SetPresentationContext(&new_presentation_context);
  presentation_context().SetDismissalCallbacksEnabled(true);

  // Present a request in the new context and verify that dismissing it for
  // user interaction pops it from its queue and notifies observers.
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  OverlayRequest* next_request = AddRequest(active_web_state());
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            new_presentation_context.GetPresentationState(next_request));
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), next_request));
  new_presentation_context.SimulateDismissalForRequest(
      next_request, OverlayDismissalReason::kUserInteraction);
  EXPECT_EQ(0u, GetQueueForWebState(active_web_state())->size());
  EXPECT_FALSE(presenter().IsShowingOverlayUI());

  // Reset the presentation context before `new_presentation_context` is
  // destroyed.
  presenter().SetPresentationContext(nullptr);
}

// Tests that the presenter stops being the delegate of a detached WebState's
// queue once the dismissal of its presented overlay finishes, so that the queue
// does not keep a dangling delegate after the presenter is destroyed.
TEST_F(OverlayPresenterImplTest, DetachedQueueDropsDelegateAfterDismissal) {
  OverlayRequest* request = PresentRequestInNewActiveWebState();
  presentation_context().SetDismissalCallbacksEnabled(false);
  std::unique_ptr<web::WebState> detached_web_state =
      web_state_list()->DetachWebStateAt(/*index=*/0);

  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), request));
  presentation_context().SetDismissalCallbacksEnabled(true);
  testing::Mock::VerifyAndClearExpectations(&observer());

  // Cancelling `request` would call into the destroyed presenter if it were
  // still the queue's delegate.
  DeleteBrowser();
  GetQueueForWebState(detached_web_state.get())->CancelRequest(request);
}

// Tests destroying the presenter while the dismissal of the overlay of a
// detached WebState is in progress. The detached WebState's queue must not keep
// a dangling delegate.
TEST_F(OverlayPresenterImplTest, DestroyPresenterWhileDetachedPresenting) {
  OverlayRequest* request = PresentRequestInNewActiveWebState();
  presentation_context().SetDismissalCallbacksEnabled(false);
  std::unique_ptr<web::WebState> detached_web_state =
      web_state_list()->DetachWebStateAt(/*index=*/0);

  // Cancelling `request` would call into the destroyed presenter if it were
  // still the queue's delegate.
  DeleteBrowser();
  GetQueueForWebState(detached_web_state.get())->CancelRequest(request);
}

// Tests resetting the presentation context while the dismissal of the overlay
// of a WebState that was detached, but not inserted into another Browser, is in
// progress. Observers are notified that the overlay was hidden, and the
// presenter must not keep stale state that affects later requests in the new
// context.
TEST_F(OverlayPresenterImplTest,
       ResetPresentationContextWhileDetachedPresenting) {
  OverlayRequest* request = PresentRequestInNewActiveWebState();
  presentation_context().SetDismissalCallbacksEnabled(false);
  std::unique_ptr<web::WebState> detached_web_state =
      web_state_list()->DetachWebStateAt(/*index=*/0);

  FakeOverlayPresentationContext new_presentation_context;
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), request));
  presenter().SetPresentationContext(&new_presentation_context);
  testing::Mock::VerifyAndClearExpectations(&observer());

  // Cancel a request presented in the new context, then present another one
  // and dismiss it for user interaction. It must be popped from its queue.
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  OverlayRequestQueueImpl* queue = GetQueueForWebState(active_web_state());
  OverlayRequest* cancelled_request = AddRequest(active_web_state());
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), cancelled_request));
  queue->CancelRequest(cancelled_request);
  OverlayRequest* dismissed_request = AddRequest(active_web_state());
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), dismissed_request));
  new_presentation_context.SimulateDismissalForRequest(
      dismissed_request, OverlayDismissalReason::kUserInteraction);
  EXPECT_EQ(0u, queue->size());
  EXPECT_FALSE(presenter().IsShowingOverlayUI());

  // Reset the presentation context before `new_presentation_context` is
  // destroyed.
  presenter().SetPresentationContext(nullptr);
}

// Tests closing a WebState after cancelling its presented request, while the
// request's overlay dismissal is in progress. The presenter owns the cancelled
// request, so it must not keep a reference to the destroyed WebState's queue.
TEST_F(OverlayPresenterImplTest,
       CancelRequestThenCloseWebStateWhileDismissing) {
  OverlayRequest* request = PresentRequestInNewActiveWebState();
  presentation_context().SetDismissalCallbacksEnabled(false);
  GetQueueForWebState(active_web_state())->CancelRequest(request);

  web_state_list()->CloseWebStateAt(/*index=*/0,
                                    WebStateList::ClosingReason::kUserAction);
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), request));
  presentation_context().SetDismissalCallbacksEnabled(true);
  EXPECT_FALSE(presenter().IsShowingOverlayUI());
}

// Tests moving a WebState to another Browser after cancelling its presented
// request, while the request's overlay dismissal is in progress. Finishing the
// dismissal must not remove the other Browser's presenter as the delegate of
// the WebState's queue.
TEST_F(OverlayPresenterImplTest, CancelRequestThenMoveWebStateWhileDismissing) {
  OverlayRequest* request = PresentRequestInNewActiveWebState();
  web::WebState* web_state = active_web_state();
  presentation_context().SetDismissalCallbacksEnabled(false);
  GetQueueForWebState(web_state)->CancelRequest(request);

  std::unique_ptr<Browser> other_browser = CreateBrowserWithPresenter();
  MoveWebStateToBrowser(web_state, other_browser.get());
  OverlayPresenterImpl& other_presenter =
      PresenterForBrowser(other_browser.get());
  FakeOverlayPresentationContext other_presentation_context;
  other_presenter.SetPresentationContext(&other_presentation_context);

  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), request));
  presentation_context().SetDismissalCallbacksEnabled(true);
  testing::Mock::VerifyAndClearExpectations(&observer());

  // Present a request from the other Browser and dismiss it for user
  // interaction. It must be popped from its queue.
  OverlayRequestQueueImpl* queue = GetQueueForWebState(web_state);
  OverlayRequest* other_request =
      AddRequest(web_state, /*expect_presentation=*/false);
  ASSERT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            other_presentation_context.GetPresentationState(other_request));
  other_presentation_context.SimulateDismissalForRequest(
      other_request, OverlayDismissalReason::kUserInteraction);
  EXPECT_EQ(0u, queue->size());
  EXPECT_FALSE(other_presenter.IsShowingOverlayUI());

  // Reset the presentation context before `other_presentation_context` is
  // destroyed.
  other_presenter.SetPresentationContext(nullptr);
}

// Tests resetting the presentation context while the dismissal of a removed
// request's overlay is in progress. Activating another WebState must then hide
// the overlay presented in the new context.
TEST_F(OverlayPresenterImplTest,
       ResetPresentationContextWhileRemovedRequestDismissing) {
  OverlayRequest* request = PresentRequestInNewActiveWebState();
  presentation_context().SetDismissalCallbacksEnabled(false);
  GetQueueForWebState(active_web_state())->CancelRequest(request);

  FakeOverlayPresentationContext new_presentation_context;
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), request));
  presenter().SetPresentationContext(&new_presentation_context);
  testing::Mock::VerifyAndClearExpectations(&observer());

  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  OverlayRequest* next_request = AddRequest(active_web_state());
  ASSERT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            new_presentation_context.GetPresentationState(next_request));

  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), next_request));
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kHidden,
            new_presentation_context.GetPresentationState(next_request));

  // Reset the presentation context before `new_presentation_context` is
  // destroyed.
  presenter().SetPresentationContext(nullptr);
}

// Tests that resetting the presentation context while the presented overlay's
// dismissal is in progress notifies observers that it was hidden exactly once,
// since the previous context's dismissal callback is ignored.
TEST_F(OverlayPresenterImplTest,
       ResetPresentationContextWhileDismissingNotifiesDidHideOverlay) {
  OverlayRequest* request = PresentRequestInNewActiveWebState();
  presentation_context().SetDismissalCallbacksEnabled(false);

  FakeOverlayPresentationContext new_presentation_context;
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), request));
  EXPECT_CALL(observer(), WillShowOverlay(&presenter(), request,
                                          /*initial_presentation=*/true));
  presenter().SetPresentationContext(&new_presentation_context);
  presentation_context().SetDismissalCallbacksEnabled(true);
  testing::Mock::VerifyAndClearExpectations(&observer());

  // Reset the presentation context before `new_presentation_context` is
  // destroyed.
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), request));
  presenter().SetPresentationContext(nullptr);
}

// Tests that resetting the presentation context while the previous context
// dismisses overlays synchronously notifies observers that the presented
// overlay was hidden exactly once.
TEST_F(OverlayPresenterImplTest,
       ResetPresentationContextWithSyncDismissalNotifiesDidHideOverlayOnce) {
  OverlayRequest* request = PresentRequestInNewActiveWebState();

  FakeOverlayPresentationContext new_presentation_context;
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), request));
  EXPECT_CALL(observer(), WillShowOverlay(&presenter(), request,
                                          /*initial_presentation=*/true));
  presenter().SetPresentationContext(&new_presentation_context);
  testing::Mock::VerifyAndClearExpectations(&observer());

  // Reset the presentation context before `new_presentation_context` is
  // destroyed.
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), request));
  presenter().SetPresentationContext(nullptr);
}

// Tests dismissing an overlay for user interaction.
TEST_F(OverlayPresenterImplTest, DismissForUserInteraction) {
  SetProfileStateInitStage(profile_state(), ProfileInitStage::kNormalUI);
  // Add a WebState to the list and add two request to that WebState's queue.
  presenter().SetPresentationContext(&presentation_context());
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  web::WebState* web_state = active_web_state();
  OverlayRequestQueueImpl* queue = GetQueueForWebState(web_state);
  OverlayRequest* first_request = AddRequest(web_state);
  OverlayRequest* second_request = AddRequest(web_state);

  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(first_request));
  EXPECT_TRUE(presenter().IsShowingOverlayUI());
  EXPECT_EQ(first_request, queue->front_request());
  EXPECT_EQ(2U, queue->size());

  // Dismiss the overlay and check that the second request's overlay is
  // presented.
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), first_request));
  presentation_context().SimulateDismissalForRequest(
      first_request, OverlayDismissalReason::kUserInteraction);

  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kUserDismissed,
            presentation_context().GetPresentationState(first_request));
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(second_request));
  EXPECT_EQ(second_request, queue->front_request());
  EXPECT_EQ(1U, queue->size());
  EXPECT_TRUE(presenter().IsShowingOverlayUI());
}

// Tests cancelling the requests.
TEST_F(OverlayPresenterImplTest, CancelRequests) {
  SetProfileStateInitStage(profile_state(), ProfileInitStage::kNormalUI);
  // Add a WebState to the list and a request to that WebState's queue.
  presenter().SetPresentationContext(&presentation_context());
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  OverlayRequestQueueImpl* queue = GetQueueForWebState(active_web_state());
  OverlayRequest* active_request = AddRequest(active_web_state());
  OverlayRequest* queued_request =
      AddRequest(active_web_state(), /*expect_presentation=*/false);

  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kPresented,
            presentation_context().GetPresentationState(active_request));
  ASSERT_TRUE(presenter().IsShowingOverlayUI());

  // Cancel the queue's requests and verify that the UI is also cancelled.
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), active_request));
  queue->CancelAllRequests();
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kCancelled,
            presentation_context().GetPresentationState(active_request));
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kCancelled,
            presentation_context().GetPresentationState(queued_request));
}

// Tests that the presented UI is correctly hidden if the presentation
// capabilities change to kNone during the dismissal of overlay UI whose request
// is owned by an inactive WebState.
TEST_F(OverlayPresenterImplTest,
       ChangePresentationCapabilitiesDuringDismissalForInactiveWebState) {
  SetProfileStateInitStage(profile_state(), ProfileInitStage::kNormalUI);
  // Insert an activated WebState to the list and add a request.
  presenter().SetPresentationContext(&presentation_context());
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  OverlayRequest* request = AddRequest(active_web_state());

  // Disable dismissal callbacks in the fake context and activate a new
  // WebState.
  presentation_context().SetDismissalCallbacksEnabled(false);
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());

  // Reset the presentation capabilities to kNone.  Since the context can no
  // longer support presenting `request`, it will be hidden.
  presentation_context().SetPresentationCapabilities(
      OverlayPresentationContext::UIPresentationCapabilities::kNone);

  // Re-enable dismissal callbacks to dimulate the dismissal finishing after the
  // presentation capability reset.
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), request));
  presentation_context().SetDismissalCallbacksEnabled(true);
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kHidden,
            presentation_context().GetPresentationState(request));
}

// Tests that the presented UI is correctly hidden if the presentation
// capabilities change to kNone during the dismissal of overlay UI whose request
// that was cancelled.
TEST_F(OverlayPresenterImplTest,
       ChangePresentationCapabilitiesDuringDismissalForCancelledRequest) {
  SetProfileStateInitStage(profile_state(), ProfileInitStage::kNormalUI);
  // Insert an activated WebState to the list.
  presenter().SetPresentationContext(&presentation_context());
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());
  OverlayRequestQueueImpl* queue = GetQueueForWebState(active_web_state());

  // Add a request with a fake cancel handler.
  std::unique_ptr<OverlayRequest> inserted_request =
      OverlayRequest::CreateWithConfig<FakeOverlayUserData>();
  OverlayRequest* request = inserted_request.get();
  std::unique_ptr<FakeOverlayRequestCancelHandler> inserted_cancel_handler =
      std::make_unique<FakeOverlayRequestCancelHandler>(request, queue);
  FakeOverlayRequestCancelHandler* cancel_handler =
      inserted_cancel_handler.get();
  EXPECT_CALL(observer(), WillShowOverlay(&presenter(), request,
                                          /*initial_presentation=*/true));
  queue->AddRequest(std::move(inserted_request),
                    std::move(inserted_cancel_handler));

  // Disable dismissal callbacks in the fake context and cancel the request.
  presentation_context().SetDismissalCallbacksEnabled(false);
  cancel_handler->TriggerCancellation();
  EXPECT_FALSE(queue->front_request());

  // Reset the presentation capabilities to kNone.  Since the context can no
  // longer support presenting `request`, it will be hidden.
  presentation_context().SetPresentationCapabilities(
      OverlayPresentationContext::UIPresentationCapabilities::kNone);

  // Re-enable dismissal callbacks to dimulate the dismissal finishing after the
  // presentation capability reset.
  EXPECT_CALL(observer(), DidHideOverlay(&presenter(), request));
  presentation_context().SetDismissalCallbacksEnabled(true);
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kHidden,
            presentation_context().GetPresentationState(request));
}

// Tests that deleting the presenter
TEST_F(OverlayPresenterImplTest, PresenterWasDestroyed) {
  DeleteBrowser();
  EXPECT_TRUE(observer().presenter_destroyed());
}

// Tests that overlays are not presented when the app is terminating.
TEST_F(OverlayPresenterImplTest, NoPresentationDuringTermination) {
  SetProfileStateInitStage(profile_state(), ProfileInitStage::kNormalUI);
  // Add a WebState to the list.
  web_state_list()->InsertWebState(
      std::make_unique<web::FakeWebState>(),
      WebStateList::InsertionParams::Automatic().Activate());

  // Set the app as terminating.
  startup_information().isTerminating = YES;

  // Add a request to the active WebState's queue.
  // We expect no presentation, so we pass expect_presentation=false.
  OverlayRequest* request =
      AddRequest(active_web_state(), /*expect_presentation=*/false);
  ASSERT_EQ(FakeOverlayPresentationContext::PresentationState::kNotPresented,
            presentation_context().GetPresentationState(request));

  // Set the UI delegate and verify that the request remains not presented.
  presenter().SetPresentationContext(&presentation_context());
  EXPECT_EQ(FakeOverlayPresentationContext::PresentationState::kNotPresented,
            presentation_context().GetPresentationState(request));
  EXPECT_FALSE(presenter().IsShowingOverlayUI());
}
