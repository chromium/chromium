// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/safari_data_import/coordinator/safari_data_import_main_coordinator.h"

#import <UIKit/UIKit.h>

#import <memory>

#import "base/check.h"
#import "base/feature_list.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager_factory.h"
#import "ios/chrome/browser/safari_data_import/coordinator/safari_data_import_child_coordinator_delegate.h"
#import "ios/chrome/browser/safari_data_import/coordinator/safari_data_import_entry_point_mediator.h"
#import "ios/chrome/browser/safari_data_import/coordinator/safari_data_import_export_coordinator.h"
#import "ios/chrome/browser/safari_data_import/model/features.h"
#import "ios/chrome/browser/safari_data_import/public/metrics.h"
#import "ios/chrome/browser/safari_data_import/public/safari_data_import_entry_point.h"
#import "ios/chrome/browser/safari_data_import/public/safari_data_import_ui_handler.h"
#import "ios/chrome/browser/safari_data_import/ui/safari_data_import_entry_point_view_controller.h"
#import "ios/chrome/browser/scoped_ui_blocker/ui_bundled/scoped_ui_blocker.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/common/ui/confirmation_alert/confirmation_alert_action_handler.h"

@interface SafariDataImportMainCoordinator () <
    ConfirmationAlertActionHandler,
    SafariDataImportChildCoordinatorDelegate>

@end

@implementation SafariDataImportMainCoordinator {
  /// How the Safari data workflow is started.
  SafariDataImportEntryPoint _entryPoint;
  /// Mediator for the main workflow.
  SafariDataImportEntryPointMediator* _mediator;
  /// View controller for the entry point of the Ssafari data import workflow.
  SafariDataImportEntryPointViewController* _viewController;
  /// The navigation controller for the view controller.
  UINavigationController* _navigationController;
  /// Coordinator that displays the next step in the Safari data importing
  /// process. Its view controller will be presented on top of
  /// `_viewController`.
  SafariDataImportExportCoordinator* _exportCoordinator;
  /// UI blocker used while the workflow is presenting. This makes sure that the
  /// promos manager would not attempt to show another promo in the meantime.
  std::unique_ptr<ScopedUIBlocker> _UIBlocker;
}

- (instancetype)initFromEntryPoint:(SafariDataImportEntryPoint)entryPoint
            withBaseViewController:(UIViewController*)viewController
                           browser:(Browser*)browser {
  self = [super initWithBaseViewController:viewController browser:browser];
  if (self) {
    _entryPoint = entryPoint;
  }
  return self;
}

#pragma mark - ChromeCoordinator

- (void)start {
  if (!self.profile) {
    return;
  }
  CHECK(ShouldShowSafariDataImportEntryPoint(self.profile->GetPrefs()));
  _viewController = [[SafariDataImportEntryPointViewController alloc] init];
  _viewController.showReminderButton =
      _entryPoint != SafariDataImportEntryPoint::kSetting;
  _viewController.modalInPresentation = YES;
  _viewController.actionHandler = self;
  SceneState* sceneState = self.sceneState;
  CHECK(sceneState);
  _UIBlocker = ScopedUIBlocker::ProfileScoped(sceneState);
  PromosManager* promosManager =
      PromosManagerFactory::GetForProfile(self.profile);
  feature_engagement::Tracker* tracker =
      feature_engagement::TrackerFactory::GetForProfile(self.profile);
  _mediator = [[SafariDataImportEntryPointMediator alloc]
         initWithPromosManager:promosManager
      featureEngagementTracker:tracker
                   prefService:GetApplicationContext()->GetLocalState()];
  _navigationController = [[UINavigationController alloc]
      initWithRootViewController:_viewController];
  [self.baseViewController presentViewController:_navigationController
                                        animated:YES
                                      completion:nil];
}

#pragma mark - AnimatedCoordinator

- (void)stopAnimated:(BOOL)animated {
  [super stopAnimated:animated];
  self.delegate = nil;
  [_exportCoordinator stop];
  _exportCoordinator = nil;
  [_mediator disconnect];
  _mediator = nil;
  __weak id<SafariDataImportUIHandler> UIHandler = self.UIHandler;
  self.UIHandler = nil;
  UINavigationController* navigationController = _navigationController;
  _navigationController = nil;
  _viewController = nil;
  std::unique_ptr<ScopedUIBlocker> UIBlocker = std::move(_UIBlocker);
  if (navigationController.presentingViewController) {
    // Wrap `UIHandler` cleanup in a `ScopedClosureRunner` so it runs once
    // whether UIKit invokes the completion block or drops it during teardown.
    __block base::ScopedClosureRunner dismissRunner(base::BindOnce(
        [](id<SafariDataImportUIHandler> strongUIHandler) {
          [strongUIHandler safariDataImportDidDismiss];
        },
        UIHandler));
    [navigationController.presentingViewController
        dismissViewControllerAnimated:animated
                           completion:^{
                             dismissRunner.RunAndReset();
                           }];
    // Release `UIBlocker` synchronously so it still resets if UIKit drops the
    // dismissal completion block. Starting dismissal first ensures the view is
    // already dismissing before the UI blocker is released, so observers
    // waiting on the unblock don't try to present over it and get dropped.
    UIBlocker.reset();
  } else {
    // `UIBlocker` needs to be released before notifying `UIHandler`, as it may
    // immediately present the next flow (e.g., post-FRE screens).
    UIBlocker.reset();
    // This call can destroy `self`, so nothing should be added after it.
    [UIHandler safariDataImportDidDismiss];
  }
}

#pragma mark - ConfirmationAlertActionHandler

- (void)confirmationAlertPrimaryAction {
  if (_exportCoordinator) {
    return;
  }
  RecordSafariImportActionOnEntryPoint(
      SafariDataImportEntryPointAction::kImport, _entryPoint);
  [_mediator notifyUsedOrDismissed];
  _exportCoordinator = [[SafariDataImportExportCoordinator alloc]
      initWithBaseViewController:_navigationController
                         browser:self.browser];
  _exportCoordinator.delegate = self;
  // Presenting the Safari data import flow is not always sufficient to mark the
  // setup list item as complete. In some cases (e.g. when the view controller
  // is automatically presented as part of the FRE), the item should remain
  // incomplete until the user explicitly engages with the flow.
  if (_entryPoint != SafariDataImportEntryPoint::kFirstRun) {
    [_mediator markSetUpListItemAsComplete];
  }
  [_exportCoordinator start];
}

- (void)confirmationAlertSecondaryAction {
  RecordSafariImportActionOnEntryPoint(
      SafariDataImportEntryPointAction::kDismiss, _entryPoint);
  [_mediator notifyUsedOrDismissed];
  [self.delegate safariImportWorkflowDidEndForCoordinator:self];
}

- (void)confirmationAlertTertiaryAction {
  CHECK(_viewController.showReminderButton);
  RecordSafariImportActionOnEntryPoint(
      SafariDataImportEntryPointAction::kRemindMeLater, _entryPoint);
  [_mediator registerReminder];
  [self.delegate safariImportWorkflowDidEndForCoordinator:self];
}

#pragma mark - SafariDataImportChildCoordinatorDelegate

- (void)safariDataImportCoordinatorWillDismissWorkflow:
    (ChromeCoordinator*)coordinator {
  [self.delegate safariImportWorkflowDidEndForCoordinator:self];
}

@end
