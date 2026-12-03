// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/overlays/ui_bundled/overlay_presentation_context_fullscreen_disabler.h"

#import <WebKit/WebKit.h>

#import "base/test/scoped_feature_list.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_controller.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_config.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue.h"
#import "ios/chrome/browser/overlays/model/test/fake_overlay_presentation_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_opener.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/web/model/web_view_proxy/web_view_proxy_tab_helper.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "ios/web/public/ui/crw_web_view_scroll_view_proxy.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

namespace {
// The modality used in tests.
const OverlayModality kModality = OverlayModality::kWebContentArea;
// Request config used in tests.
DEFINE_STATELESS_OVERLAY_REQUEST_CONFIG(kConfig);
}  // namespace

// Fake handler tracking fullscreen disable/re-enable commands.
@interface FakeOverlayFullscreenCommandsHandler : NSObject <FullscreenCommands>
@property(nonatomic, assign) NSInteger disabledCount;
@end

@implementation FakeOverlayFullscreenCommandsHandler

- (void)enterFullscreenWithTrigger:(FullscreenModeTransitionTrigger)trigger
                          animated:(BOOL)animated {
}

- (void)exitFullscreenWithTrigger:(FullscreenModeTransitionTrigger)trigger
                         animated:(BOOL)animated {
}

- (void)disableFullscreenAnimated:(BOOL)animated {
  self.disabledCount++;
}

- (void)reenableFullscreen {
  self.disabledCount--;
}

- (void)forceFullscreen:(BOOL)enable feature:(ForceFullscreenFeature)feature {
}

- (void)exitForceFullscreenWithTrigger:
    (FullscreenModeTransitionTrigger)trigger {
}

@end

// Configures `kFullscreenRefactoring` before `web::WebTaskEnvironment` starts
// worker threads and tears it down after they finish.
class OverlayFullscreenRefactoringFeatureState {
 protected:
  explicit OverlayFullscreenRefactoringFeatureState(
      bool fullscreen_refactoring_enabled) {
    if (fullscreen_refactoring_enabled) {
      feature_list_.InitAndEnableFeature(kFullscreenRefactoring);
    } else {
      feature_list_.InitWithFeatures({},
                                     {kChromeNextIa, kFullscreenRefactoring});
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Test fixture for OverlayPresentationContextFullscreenDisabler, parameterized
// by whether `kFullscreenRefactoring` is enabled.
class OverlayPresentationContextFullscreenDisablerTest
    : public PlatformTest,
      public testing::WithParamInterface<bool>,
      private OverlayFullscreenRefactoringFeatureState {
 public:
  OverlayPresentationContextFullscreenDisablerTest()
      : OverlayFullscreenRefactoringFeatureState(GetParam()) {
    profile_ = TestProfileIOS::Builder().Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    FullscreenController::CreateForBrowser(browser_.get());
    fake_fullscreen_handler_ =
        [[FakeOverlayFullscreenCommandsHandler alloc] init];
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:fake_fullscreen_handler_
                     forProtocol:@protocol(FullscreenCommands)];

    disabler_ = std::make_unique<OverlayContainerFullscreenDisabler>(
        browser_.get(), kModality);
    content_view_ = [[UIView alloc] init];
    // Set up the fake presentation context so OverlayPresenterObserver
    // callbacks are sent.
    overlay_presenter()->SetPresentationContext(&presentation_context_);

    auto web_state = std::make_unique<web::FakeWebState>();
    WebViewProxyTabHelper::CreateForWebState(web_state.get());
    web_state->SetView(content_view_);
    CRWWebViewScrollViewProxy* scroll_view_proxy =
        [[CRWWebViewScrollViewProxy alloc] init];
    UIScrollView* scroll_view = [[UIScrollView alloc] init];
    [scroll_view_proxy setScrollView:scroll_view];
    id web_view_proxy_mock = OCMProtocolMock(@protocol(CRWWebViewProxy));
    [[[web_view_proxy_mock stub] andReturn:scroll_view_proxy] scrollViewProxy];
    web_state->SetWebViewProxy(web_view_proxy_mock);
    // Insert and activate a WebState.
    browser_->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());
  }
  ~OverlayPresentationContextFullscreenDisablerTest() override {
    overlay_presenter()->SetPresentationContext(nullptr);
  }

  bool fullscreen_enabled() {
    if (GetParam()) {
      return fake_fullscreen_handler_.disabledCount == 0;
    }
    return FullscreenController::FromBrowser(browser_.get())->IsEnabled();
  }
  OverlayPresenter* overlay_presenter() {
    return OverlayPresenter::FromBrowser(browser_.get(), kModality);
  }
  OverlayRequestQueue* queue() {
    return OverlayRequestQueue::FromWebState(
        browser_->GetWebStateList()->GetActiveWebState(), kModality);
  }

 protected:
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  std::unique_ptr<OverlayContainerFullscreenDisabler> disabler_;
  FakeOverlayPresentationContext presentation_context_;
  ScopedKeyWindow scoped_window_;
  UIView* content_view_ = nil;
  FakeOverlayFullscreenCommandsHandler* fake_fullscreen_handler_ = nil;
};

// Tests that OverlayPresentationContextFullscreenDisabler disables fullscreen
// when overlays are displayed.
TEST_P(OverlayPresentationContextFullscreenDisablerTest,
       DisableForPresentedOverlays) {
  ASSERT_TRUE(fullscreen_enabled());

  // Add an OverlayRequest to the active WebState's queue and verify that
  // fullscreen is disabled.
  queue()->AddRequest(OverlayRequest::CreateWithConfig<kConfig>());
  EXPECT_FALSE(fullscreen_enabled());

  // Cancel the request and verify that fullscreen is re-enabled.
  queue()->CancelAllRequests();
  EXPECT_TRUE(fullscreen_enabled());
}

INSTANTIATE_TEST_SUITE_P(All,
                         OverlayPresentationContextFullscreenDisablerTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "FullscreenRefactoring"
                                             : "LegacyFullscreen";
                         });
