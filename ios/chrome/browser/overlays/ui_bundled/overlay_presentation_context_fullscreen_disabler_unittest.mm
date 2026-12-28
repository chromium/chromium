// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/overlays/ui_bundled/overlay_presentation_context_fullscreen_disabler.h"

#import <WebKit/WebKit.h>

#import <optional>

#import "base/check_op.h"
#import "ios/chrome/browser/fullscreen/public/fullscreen_metrics.h"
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
@property(nonatomic, assign) std::optional<FullscreenModeTransitionTrigger>
    lastDisableTrigger;
@property(nonatomic, assign, getter=isLastDisableAnimated)
    BOOL lastDisableAnimated;
@end

@implementation FakeOverlayFullscreenCommandsHandler

- (void)enterFullscreenWithTrigger:(FullscreenModeTransitionTrigger)trigger
                          animated:(BOOL)animated {
}

- (void)exitFullscreenWithTrigger:(FullscreenModeTransitionTrigger)trigger
                         animated:(BOOL)animated {
}

- (void)disableFullscreenWithTrigger:(FullscreenModeTransitionTrigger)trigger
                            animated:(BOOL)animated {
  self.disabledCount++;
  self.lastDisableTrigger = trigger;
  self.lastDisableAnimated = animated;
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

// Test fixture for OverlayPresentationContextFullscreenDisabler.
class OverlayPresentationContextFullscreenDisablerTest : public PlatformTest {
 public:
  OverlayPresentationContextFullscreenDisablerTest() {
    profile_ = TestProfileIOS::Builder().Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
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
    return fake_fullscreen_handler_.disabledCount == 0;
  }
  OverlayPresenter* overlay_presenter() {
    return OverlayPresenter::FromBrowser(browser_.get(), kModality);
  }
  OverlayRequestQueue* queue() {
    return OverlayRequestQueue::FromWebState(
        browser_->GetWebStateList()->GetActiveWebState(), kModality);
  }

  // Presents a dummy overlay at `modality` (distinct from `kModality`),
  // verifies fullscreen is disabled with `expected_trigger` and animation,
  // then cancels the request and verifies fullscreen is re-enabled.
  void VerifyDisableTriggerForModality(
      OverlayModality modality,
      FullscreenModeTransitionTrigger expected_trigger) {
    CHECK_NE(modality, kModality);
    EXPECT_TRUE(fullscreen_enabled());
    fake_fullscreen_handler_.lastDisableTrigger = std::nullopt;
    fake_fullscreen_handler_.lastDisableAnimated = NO;

    FakeOverlayPresentationContext presentation_context;
    OverlayPresenter* presenter =
        OverlayPresenter::FromBrowser(browser_.get(), modality);
    OverlayContainerFullscreenDisabler disabler(browser_.get(), modality);
    presenter->SetPresentationContext(&presentation_context);

    OverlayRequestQueue* modality_queue = OverlayRequestQueue::FromWebState(
        browser_->GetWebStateList()->GetActiveWebState(), modality);
    modality_queue->AddRequest(OverlayRequest::CreateWithConfig<kConfig>());
    EXPECT_FALSE(fullscreen_enabled());
    EXPECT_EQ(expected_trigger, fake_fullscreen_handler_.lastDisableTrigger);
    EXPECT_TRUE(fake_fullscreen_handler_.lastDisableAnimated);

    modality_queue->CancelAllRequests();
    EXPECT_TRUE(fullscreen_enabled());
    presenter->SetPresentationContext(nullptr);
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
TEST_F(OverlayPresentationContextFullscreenDisablerTest,
       DisableForPresentedOverlays) {
  ASSERT_TRUE(fullscreen_enabled());

  // Add an OverlayRequest to the active WebState's queue and verify that
  // fullscreen is disabled with `kDisabledByOverlay`.
  queue()->AddRequest(OverlayRequest::CreateWithConfig<kConfig>());
  EXPECT_FALSE(fullscreen_enabled());
  EXPECT_EQ(FullscreenModeTransitionTrigger::kDisabledByOverlay,
            fake_fullscreen_handler_.lastDisableTrigger);
  EXPECT_TRUE(fake_fullscreen_handler_.lastDisableAnimated);

  // Cancel the request and verify that fullscreen is re-enabled.
  queue()->CancelAllRequests();
  EXPECT_TRUE(fullscreen_enabled());
}

// Tests that infobar banner and modal overlays disable fullscreen with
// `kDisabledByInfobar`.
TEST_F(OverlayPresentationContextFullscreenDisablerTest,
       DisableForInfobarOverlays) {
  VerifyDisableTriggerForModality(
      OverlayModality::kInfobarBanner,
      FullscreenModeTransitionTrigger::kDisabledByInfobar);
  VerifyDisableTriggerForModality(
      OverlayModality::kInfobarModal,
      FullscreenModeTransitionTrigger::kDisabledByInfobar);
}
