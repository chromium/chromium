// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/overlays/ui_bundled/web_content_area/permissions/permissions_dialog_overlay_coordinator.h"

#import <array>
#import <optional>
#import <utility>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/ios/ios_util.h"
#import "base/test/ios/wait_util.h"
#import "base/test/scoped_feature_list.h"
#import "base/time/time.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/overlays/model/public/overlay_callback_manager.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request.h"
#import "ios/chrome/browser/overlays/model/public/overlay_response.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/alert_constants.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/permissions_dialog_overlay.h"
#import "ios/chrome/browser/overlays/ui_bundled/test/fake_overlay_request_coordinator_delegate.h"
#import "ios/chrome/browser/permissions/model/permissions.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_scene_agent.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/device_form_factor.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/strings/grit/ui_strings.h"
#import "url/gurl.h"

using base::test::ios::kWaitForUIElementTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

// Test fixture for `PermissionsDialogOverlayCoordinator`.
class PermissionsDialogOverlayCoordinatorTest : public PlatformTest {
 public:
  explicit PermissionsDialogOverlayCoordinatorTest(
      const std::vector<base::test::FeatureRef>& enabled_features =
          {kDomainLevelSitePermissions},
      const std::vector<base::test::FeatureRef>& disabled_features = {})
      : scoped_feature_list_(enabled_features, disabled_features),
        task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    profile_ = TestProfileIOS::Builder().Build();
    scene_state_ = [[SceneState alloc] init];
    [scene_state_ addAgent:[[LayoutGuideSceneAgent alloc] init]];
    browser_.emplace(profile_.get(), scene_state_);
    mock_gemini_handler_ = OCMProtocolMock(@protocol(GeminiCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_gemini_handler_
                     forProtocol:@protocol(GeminiCommands)];
    root_view_controller_ = [[UIViewController alloc] init];
    scoped_window_.Get().rootViewController = root_view_controller_;
    [scoped_window_.Get() makeKeyAndVisible];
    CreateCoordinatorForNewRequest();
  }

  ~PermissionsDialogOverlayCoordinatorTest() override {
    [coordinator_ stopAnimated:NO];
    DismissPresentedViewControllerIfNeeded();
    [browser_->GetCommandDispatcher()
        stopDispatchingForProtocol:@protocol(GeminiCommands)];
    mock_gemini_handler_ = nil;
  }

 protected:
  // Creates a new `PermissionsDialogRequest` and coordinator instance.
  void CreateCoordinatorForNewRequest() {
    request_ = OverlayRequest::CreateWithConfig<PermissionsDialogRequest>(
        GURL("https://example.com"),
        @[ @(std::to_underlying(ContentPermission::kMicrophone)) ]);
    coordinator_ = [[PermissionsDialogOverlayCoordinator alloc]
        initWithBaseViewController:root_view_controller_
                           browser:&browser_.value()
                           request:request_.get()
                          delegate:&delegate_];
  }

  // Starts `coordinator_` and waits for UIKit presentation to finish.
  void StartCoordinatorAndWait() {
    [coordinator_ startAnimated:NO];
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^bool {
      return delegate_.HasUIBeenPresented(request_.get());
    }));
  }

  // Waits for `delegate_` to be notified that `request_` was dismissed.
  void WaitForDismissal() {
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^bool {
      return delegate_.HasUIBeenDismissed(request_.get());
    }));
  }

  // Dismisses any view controller still presented on `root_view_controller_`
  // and waits for UIKit dismissal to finish.
  void DismissPresentedViewControllerIfNeeded() {
    UIViewController* presented = root_view_controller_.presentedViewController;
    if (!presented) {
      return;
    }
    if (!presented.beingDismissed) {
      [root_view_controller_ dismissViewControllerAnimated:NO completion:nil];
    }
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^bool {
      return root_view_controller_.presentedViewController == nil;
    }));
  }

  // Declared before `task_environment_` so feature overrides outlive task
  // environment teardown.
  base::test::ScopedFeatureList scoped_feature_list_;
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  SceneState* scene_state_ = nil;
  std::optional<TestBrowser> browser_;
  ScopedKeyWindow scoped_window_;
  UIViewController* root_view_controller_ = nil;
  std::unique_ptr<OverlayRequest> request_;
  FakeOverlayRequestCoordinatorDelegate delegate_;
  id<GeminiCommands> mock_gemini_handler_ = nil;
  PermissionsDialogOverlayCoordinator* coordinator_ = nil;
};

// Tests that the coordinator presents a native action sheet with three neutral
// initially-disabled choices, an enabled cancel action, and re-enables choices
// after 500ms.
TEST_F(PermissionsDialogOverlayCoordinatorTest, ActionSheetConfiguration) {
  StartCoordinatorAndWait();

  UIAlertController* alert = base::apple::ObjCCastStrict<UIAlertController>(
      coordinator_.viewController);
  EXPECT_EQ(UIAlertControllerStyleActionSheet, alert.preferredStyle);
  EXPECT_NSEQ(request_->GetConfig<PermissionsDialogRequest>()->message(),
              alert.title);
  EXPECT_EQ(nil, alert.message);
  EXPECT_EQ(nil, alert.preferredAction);
  EXPECT_NSEQ(kPermissionsDialogAccessibilityIdentifier,
              alert.view.accessibilityIdentifier);

  NSArray<UIAlertAction*>* actions = alert.actions;
  struct ExpectedAction {
    int title_id;
    UIAlertActionStyle style;
    bool initially_enabled;
  };
  constexpr auto kExpectedActions = std::to_array<ExpectedAction>({
      {IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_ALLOW_THIS_TIME,
       UIAlertActionStyleDefault, false},
      {IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_ALWAYS_ALLOW,
       UIAlertActionStyleDefault, false},
      {IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_NEVER_ALLOW,
       UIAlertActionStyleDefault, false},
      {IDS_APP_CANCEL, UIAlertActionStyleCancel, true},
  });
  ASSERT_EQ(kExpectedActions.size(), actions.count);
  for (size_t i = 0; i < kExpectedActions.size(); ++i) {
    SCOPED_TRACE(i);
    EXPECT_NSEQ(l10n_util::GetNSString(kExpectedActions[i].title_id),
                actions[i].title);
    EXPECT_EQ(kExpectedActions[i].style, actions[i].style);
    EXPECT_EQ(kExpectedActions[i].initially_enabled, actions[i].enabled);
  }

  // Advance past the 500ms anti-tapjacking delay and verify all actions enable.
  task_environment_.FastForwardBy(base::Milliseconds(500));
  for (UIAlertAction* action in actions) {
    EXPECT_TRUE(action.enabled);
  }
}

// Tests that the popover anchors to `kLocationBarSteadyViewGuide` when
// available and falls back to the base view otherwise.
TEST_F(PermissionsDialogOverlayCoordinatorTest, PopoverAnchoring) {
  // Without a registered steady view, falls back to base view with no arrow.
  StartCoordinatorAndWait();
  UIAlertController* fallback_alert =
      base::apple::ObjCCastStrict<UIAlertController>(
          coordinator_.viewController);
  UIPopoverPresentationController* fallback_popover =
      fallback_alert.popoverPresentationController;
  UIView* root_view = root_view_controller_.view;
  if (fallback_popover) {
    EXPECT_EQ(root_view, fallback_popover.sourceView);
    EXPECT_EQ(static_cast<UIPopoverArrowDirection>(0),
              fallback_popover.permittedArrowDirections);
  }
  [coordinator_ stopAnimated:NO];
  WaitForDismissal();

  // Register a visible steady view under `kLocationBarSteadyViewGuide`.
  UIView* steady_view =
      [[UIView alloc] initWithFrame:CGRectMake(20, 40, 200, 36)];
  [root_view addSubview:steady_view];
  LayoutGuideCenter* layout_guide_center =
      LayoutGuideCenterForBrowser(&browser_.value());
  [layout_guide_center referenceView:steady_view
                           underName:kLocationBarSteadyViewGuide];

  CreateCoordinatorForNewRequest();
  StartCoordinatorAndWait();
  UIAlertController* anchored_alert =
      base::apple::ObjCCastStrict<UIAlertController>(
          coordinator_.viewController);
  UIPopoverPresentationController* anchored_popover =
      anchored_alert.popoverPresentationController;
  if (anchored_popover) {
    EXPECT_EQ(steady_view, anchored_popover.sourceView);
    EXPECT_TRUE(
        CGRectEqualToRect(steady_view.bounds, anchored_popover.sourceRect));
    EXPECT_EQ(UIPopoverArrowDirectionUp | UIPopoverArrowDirectionDown,
              anchored_popover.permittedArrowDirections);
  }
}

// Tests that popover outside-tap dismissal via
// `-presentationControllerDidDismiss:` records `kDismissed`.
TEST_F(PermissionsDialogOverlayCoordinatorTest,
       PopoverOutsideTapRecordsDismissed) {
  if (ui::GetDeviceFormFactor() != ui::DEVICE_FORM_FACTOR_TABLET &&
      !base::ios::IsRunningOnIOS26OrLater()) {
    GTEST_SKIP() << "Action sheets only use popovers on iPad and iOS 26+.";
  }
  StartCoordinatorAndWait();
  UIAlertController* alert = base::apple::ObjCCastStrict<UIAlertController>(
      coordinator_.viewController);
  UIPopoverPresentationController* popover =
      alert.popoverPresentationController;
  ASSERT_NE(nil, popover);
  id<UIPopoverPresentationControllerDelegate> popover_delegate =
      popover.delegate;
  ASSERT_NE(nil, popover_delegate);

  [popover_delegate presentationControllerDidDismiss:popover];
  EXPECT_TRUE(delegate_.HasUIBeenDismissed(request_.get()));

  OverlayResponse* response =
      request_->GetCallbackManager()->GetCompletionResponse();
  ASSERT_TRUE(response);
  PermissionsDialogResponse* permissions_response =
      response->GetInfo<PermissionsDialogResponse>();
  ASSERT_TRUE(permissions_response);
  EXPECT_EQ(PermissionDialogDecision::kDismissed,
            permissions_response->decision());
  EXPECT_FALSE(permissions_response->capture_allow());
}

// Tests that calling `-stopAnimated:` while UIKit presentation is still in
// flight defers dismissal until presentation completes and still notifies
// `OverlayUIDidFinishDismissal`.
TEST_F(PermissionsDialogOverlayCoordinatorTest, StopWhileBeingPresented) {
  [coordinator_ startAnimated:YES];
  [coordinator_ stopAnimated:NO];

  WaitForDismissal();
  EXPECT_FALSE(delegate_.HasUIBeenPresented(request_.get()));
  EXPECT_EQ(nil, coordinator_.viewController);
  EXPECT_EQ(nil, root_view_controller_.presentedViewController);
  EXPECT_EQ(nullptr, request_->GetCallbackManager()->GetCompletionResponse());
}

// Tests that calling `-stopAnimated:` while UIKit dismissal is already in
// flight still notifies `OverlayUIDidFinishDismissal` once dismissal finishes.
TEST_F(PermissionsDialogOverlayCoordinatorTest, StopWhileBeingDismissed) {
  StartCoordinatorAndWait();
  [root_view_controller_ dismissViewControllerAnimated:YES completion:nil];
  [coordinator_ stopAnimated:NO];

  WaitForDismissal();
  EXPECT_EQ(nil, coordinator_.viewController);
  EXPECT_EQ(nullptr, request_->GetCallbackManager()->GetCompletionResponse());
}

// Tests that programmatic `stopAnimated:` dismisses without setting a
// completion response and allows re-presentation on the same coordinator.
TEST_F(PermissionsDialogOverlayCoordinatorTest, StopAndRepresent) {
  StartCoordinatorAndWait();
  [coordinator_ stopAnimated:NO];
  WaitForDismissal();
  EXPECT_EQ(nil, coordinator_.viewController);
  EXPECT_EQ(nullptr, request_->GetCallbackManager()->GetCompletionResponse());

  // Re-presenting (e.g., after returning to the tab) succeeds cleanly.
  [coordinator_ startAnimated:NO];
  ASSERT_NE(nil, coordinator_.viewController);
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForUIElementTimeout, ^bool {
    return root_view_controller_.presentedViewController ==
           coordinator_.viewController;
  }));
}

// Parameterized test fixture verifying `GeminiCommands` floaty calls with
// `kPageActionMenu` enabled and disabled.
class PermissionsDialogOverlayCoordinatorPageActionMenuTest
    : public PermissionsDialogOverlayCoordinatorTest,
      public testing::WithParamInterface<bool> {
 public:
  PermissionsDialogOverlayCoordinatorPageActionMenuTest()
      : PermissionsDialogOverlayCoordinatorTest(
            /*enabled_features=*/GetParam()
                ? std::vector<
                      base::test::FeatureRef>{kDomainLevelSitePermissions,
                                              kPageActionMenu}
                : std::vector<
                      base::test::FeatureRef>{kDomainLevelSitePermissions},
            /*disabled_features=*/GetParam()
                ? std::vector<base::test::FeatureRef>{}
                : std::vector<base::test::FeatureRef>{kPageActionMenu}) {}
};

// Tests that the Gemini floaty is hidden on presentation and restored on
// dismissal only when `kPageActionMenu` is enabled.
TEST_P(PermissionsDialogOverlayCoordinatorPageActionMenuTest,
       HidesAndRestoresGeminiFloaty) {
  ASSERT_EQ(GetParam(), IsPageActionMenuEnabled());
  if (GetParam()) {
    OCMExpect([mock_gemini_handler_
        hideFloatyIfInvokedAnimated:NO
                         fromSource:gemini::FloatyUpdateSource::Alert]);
    OCMExpect([mock_gemini_handler_
        updateFloatyVisibilityIfEligibleAnimated:NO
                                      fromSource:gemini::FloatyUpdateSource::
                                                     Alert]);
  } else {
    OCMReject(
        [mock_gemini_handler_
            hideFloatyIfInvokedAnimated:NO
                             fromSource:gemini::FloatyUpdateSource::Alert])
        .ignoringNonObjectArgs();
    OCMReject([mock_gemini_handler_
                  updateFloatyVisibilityIfEligibleAnimated:NO
                                                fromSource:
                                                    gemini::FloatyUpdateSource::
                                                        Alert])
        .ignoringNonObjectArgs();
  }

  StartCoordinatorAndWait();
  [coordinator_ stopAnimated:NO];
  WaitForDismissal();

  EXPECT_OCMOCK_VERIFY(static_cast<id>(mock_gemini_handler_));
}

INSTANTIATE_TEST_SUITE_P(
    /* No InstantiationName */,
    PermissionsDialogOverlayCoordinatorPageActionMenuTest,
    testing::Bool());
