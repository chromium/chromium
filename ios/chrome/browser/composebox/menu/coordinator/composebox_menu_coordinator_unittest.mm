// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/menu/coordinator/composebox_menu_coordinator.h"

#import <UIKit/UIKit.h>

#import <memory>

#import "base/apple/foundation_util.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/unguessable_token.h"
#import "ios/chrome/browser/composebox/menu/ui/composebox_menu_item_type.h"
#import "ios/chrome/browser/composebox/menu/ui/composebox_menu_mutator.h"
#import "ios/chrome/browser/composebox/menu/ui/composebox_menu_view_controller.h"
#import "ios/chrome/browser/composebox/public/composebox_entrypoint.h"
#import "ios/chrome/browser/composebox/shared/metrics/composebox_metrics_recorder.h"
#import "ios/chrome/browser/composebox/ui/composebox_ui_config.h"
#import "ios/chrome/browser/composebox/ui/composebox_ui_input_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/drive_file_picker_commands.h"
#import "ios/chrome/browser/shared/public/commands/tab_picker_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/omnibox_proto/model_mode.pb.h"
#import "third_party/omnibox_proto/tool_mode.pb.h"

@interface FakeTabPickerCommands : NSObject <TabPickerCommands>
@end

@implementation FakeTabPickerCommands

- (void)showTabPickerWithParams:(TabPickerParams*)params
                     completion:(TabPickerCompletionBlock)completion {
}

- (void)hideTabPicker {
}

@end

@interface FakeDriveFilePickerCommands : NSObject <DriveFilePickerCommands>
@end

@implementation FakeDriveFilePickerCommands

- (void)showDriveFilePicker {
}

- (void)hideDriveFilePickerAnimated:(BOOL)animated {
}

- (void)setDriveFilePickerSelectedIdentity:
    (id<SystemIdentity>)selectedIdentity {
}

- (void)
    showDriveFilePickerWithResponseHandler:
        (id<DriveFilePickerResponseCommands>)responseHandler
                        baseViewController:(UIViewController*)baseViewController
                        maxAttachmentCount:(NSUInteger)maxAttachmentCount
                         snackbarPresenter:
                             (ComposeboxSnackbarPresenter*)snackbarPresenter {
}

@end

@interface FakeComposeboxMenuCoordinatorDelegate
    : NSObject <ComposeboxMenuCoordinatorDelegate>
@end

@implementation FakeComposeboxMenuCoordinatorDelegate

- (void)composeboxMenuCoordinatorDidDismissMenu:
    (ComposeboxMenuCoordinator*)composeboxMenuCoordinator {
}

@end

@interface FakeComposeboxMenuCoordinatorInputPlateDelegate
    : NSObject <ComposeboxMenuCoordinatorInputPlateDelegate>
@end

@implementation FakeComposeboxMenuCoordinatorInputPlateDelegate

- (void)composeboxMenuCoordinator:(ComposeboxMenuCoordinator*)coordinator
                   didTapToolMode:(omnibox::ToolMode)toolMode {
}

- (void)composeboxMenuCoordinator:(ComposeboxMenuCoordinator*)coordinator
                      didTapModel:(omnibox::ModelMode)model {
}

- (void)composeboxMenuCoordinator:(ComposeboxMenuCoordinator*)coordinator
             didUpdateAttachments:(ComposeboxAttachmentSelection*)attachments {
}

- (void)composeboxMenuCoordinator:(ComposeboxMenuCoordinator*)coordinator
    didRemoveTabWithInputItemIdentifier:
        (const base::UnguessableToken&)inputItemIdentifier {
}

- (ComposeboxUIInputState*)currentUIInputStateForMenuCoordinator:
    (ComposeboxMenuCoordinator*)coordinator {
  return nil;
}

@end

class ComposeboxMenuCoordinatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    animations_were_enabled_ = [UIView areAnimationsEnabled];
    [UIView setAnimationsEnabled:NO];

    profile_ = TestProfileIOS::Builder().Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    base_view_controller_ = [[UIViewController alloc] init];
    [scoped_key_window_.Get() setRootViewController:base_view_controller_];
    delegate_ = [[FakeComposeboxMenuCoordinatorDelegate alloc] init];
    input_plate_delegate_ =
        [[FakeComposeboxMenuCoordinatorInputPlateDelegate alloc] init];
    tab_picker_handler_ = [[FakeTabPickerCommands alloc] init];
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:tab_picker_handler_
                     forProtocol:@protocol(TabPickerCommands)];
    drive_file_picker_handler_ = [[FakeDriveFilePickerCommands alloc] init];
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:drive_file_picker_handler_
                     forProtocol:@protocol(DriveFilePickerCommands)];
  }

  void TearDown() override {
    [coordinator_ stop];
    coordinator_ = nil;
    [browser_->GetCommandDispatcher()
        stopDispatchingForProtocol:@protocol(TabPickerCommands)];
    [browser_->GetCommandDispatcher()
        stopDispatchingForProtocol:@protocol(DriveFilePickerCommands)];
    [UIView setAnimationsEnabled:animations_were_enabled_];
    PlatformTest::TearDown();
  }

  ComposeboxMenuCoordinator* CreateCoordinator(
      ComposeboxEntrypoint entrypoint = ComposeboxEntrypoint::kCobrowse) {
    ComposeboxUIInputState* input_state = [[ComposeboxUIInputState alloc] init];
    input_state.uiConfig = [ComposeboxUIConfig localFallbackUIConfig];
    metrics_recorder_ =
        [[ComposeboxMetricsRecorder alloc] initWithEntrypoint:entrypoint];
    ComposeboxMenuCoordinator* coordinator = [[ComposeboxMenuCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:browser_.get()
            preselectedAttachments:nil
                        inputState:input_state
                   metricsRecorder:metrics_recorder_
                        entrypoint:entrypoint];
    coordinator.delegate = delegate_;
    coordinator.inputPlateDelegate = input_plate_delegate_;
    return coordinator;
  }

  bool WaitForBottomSheetDismissal() {
    return base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout, ^{
          return base_view_controller_.presentedViewController == nil;
        });
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  ScopedKeyWindow scoped_key_window_;
  UIViewController* base_view_controller_;
  FakeComposeboxMenuCoordinatorDelegate* delegate_;
  FakeComposeboxMenuCoordinatorInputPlateDelegate* input_plate_delegate_;
  FakeTabPickerCommands* tab_picker_handler_;
  FakeDriveFilePickerCommands* drive_file_picker_handler_;
  ComposeboxMetricsRecorder* metrics_recorder_;
  ComposeboxMenuCoordinator* coordinator_;
  BOOL animations_were_enabled_ = YES;
};

// Tests that stopping the coordinator without presenting a bottom sheet (e.g.,
// in context menu mode) does not record the menu shown metric.
TEST_F(ComposeboxMenuCoordinatorTest,
       StopWithoutPresentingBottomSheetDoesNotRecordMenuShown) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kComposeboxPlusButtonBottomSheet);
  coordinator_ = CreateCoordinator(ComposeboxEntrypoint::kNTPPlusButton);
  [coordinator_ start];
  base::HistogramTester histogram_tester;

  [coordinator_ stop];

  histogram_tester.ExpectTotalCount(
      "Omnibox.MobileFusebox.AttachmentsPopupToggled", 0);
}

// Tests that presenting the bottom sheet does not eagerly record the menu
// shown metric before the sheet is dismissed.
TEST_F(ComposeboxMenuCoordinatorTest,
       PresentBottomSheetDoesNotRecordMenuShownBeforeDismissal) {
  coordinator_ = CreateCoordinator();
  [coordinator_ start];
  base::HistogramTester histogram_tester;

  [coordinator_ presentBottomSheetMenu];

  histogram_tester.ExpectTotalCount(
      "Omnibox.MobileFusebox.AttachmentsPopupToggled", 0);
}

// Tests that dismissing the bottom sheet programmatically without performing an
// action logs `false` once and does not log again on stop.
TEST_F(ComposeboxMenuCoordinatorTest,
       DismissMenuWithoutActionRecordsMenuShownFalseOnce) {
  coordinator_ = CreateCoordinator();
  [coordinator_ start];
  [coordinator_ presentBottomSheetMenu];
  base::HistogramTester histogram_tester;

  [coordinator_ dismissMenu];
  [coordinator_ stop];

  histogram_tester.ExpectUniqueSample(
      "Omnibox.MobileFusebox.AttachmentsPopupToggled", false, 1);
}

// Tests that interactively dismissing the bottom sheet without performing an
// action logs `false` once and does not log again on stop.
TEST_F(ComposeboxMenuCoordinatorTest,
       InteractiveDismissalWithoutActionRecordsMenuShownFalseOnce) {
  coordinator_ = CreateCoordinator();
  [coordinator_ start];
  [coordinator_ presentBottomSheetMenu];
  ComposeboxMenuViewController* menu_vc =
      base::apple::ObjCCastStrict<ComposeboxMenuViewController>(
          base_view_controller_.presentedViewController);
  base::HistogramTester histogram_tester;

  UISheetPresentationController* sheetPresentationController =
      menu_vc.sheetPresentationController;
  [sheetPresentationController.delegate
      presentationControllerDidDismiss:sheetPresentationController];
  [coordinator_ stop];

  histogram_tester.ExpectUniqueSample(
      "Omnibox.MobileFusebox.AttachmentsPopupToggled", false, 1);
}

// Tests that performing an action in the bottom sheet logs `true` once on
// dismissal and does not log `false` on stop.
TEST_F(ComposeboxMenuCoordinatorTest,
       PerformingActionInBottomSheetRecordsMenuShownTrueOnceOnDismissal) {
  coordinator_ = CreateCoordinator();
  [coordinator_ start];
  [coordinator_ presentBottomSheetMenu];
  ComposeboxMenuViewController* menu_vc =
      base::apple::ObjCCastStrict<ComposeboxMenuViewController>(
          base_view_controller_.presentedViewController);
  base::HistogramTester histogram_tester;

  [menu_vc.mutator handleItemPickedWithType:ComposeboxMenuItemType::kAIM];
  ASSERT_TRUE(WaitForBottomSheetDismissal());
  [coordinator_ stop];

  histogram_tester.ExpectUniqueSample(
      "Omnibox.MobileFusebox.AttachmentsPopupToggled", true, 1);
}

// Tests that re-presenting the bottom sheet resets the action-performed state
// so a subsequent cancelled presentation logs `false`.
TEST_F(ComposeboxMenuCoordinatorTest,
       RePresentingBottomSheetAfterActionResetsActionOutcome) {
  coordinator_ = CreateCoordinator();
  [coordinator_ start];
  [coordinator_ presentBottomSheetMenu];
  ComposeboxMenuViewController* menu_vc =
      base::apple::ObjCCastStrict<ComposeboxMenuViewController>(
          base_view_controller_.presentedViewController);
  [menu_vc.mutator handleItemPickedWithType:ComposeboxMenuItemType::kAIM];
  ASSERT_TRUE(WaitForBottomSheetDismissal());
  base::HistogramTester histogram_tester;

  [coordinator_ presentBottomSheetMenu];
  [coordinator_ dismissMenu];

  histogram_tester.ExpectUniqueSample(
      "Omnibox.MobileFusebox.AttachmentsPopupToggled", false, 1);
}
