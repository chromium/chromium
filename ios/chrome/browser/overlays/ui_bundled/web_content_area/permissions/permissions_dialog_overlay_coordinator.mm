// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/overlays/ui_bundled/web_content_area/permissions/permissions_dialog_overlay_coordinator.h"

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/time/time.h"
#import "base/timer/timer.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/overlays/model/public/overlay_callback_manager.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request.h"
#import "ios/chrome/browser/overlays/model/public/overlay_response.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/alert_constants.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/permissions_dialog_overlay.h"
#import "ios/chrome/browser/overlays/ui_bundled/overlay_request_coordinator+subclassing.h"
#import "ios/chrome/browser/overlays/ui_bundled/overlay_request_coordinator_delegate.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/strings/grit/ui_strings.h"

namespace {

// Delay before enabling permission decision buttons to mitigate tapjacking.
constexpr base::TimeDelta kEnableActionButtonsDelay = base::Milliseconds(500);

}  // namespace

@interface PermissionsDialogOverlayCoordinator () <
    UIPopoverPresentationControllerDelegate>
@end

@implementation PermissionsDialogOverlayCoordinator {
  // The native action sheet alert controller currently presented.
  UIAlertController* _alertController;
  // Handler for Gemini commands, used to hide and restore the floaty while the
  // permissions sheet is presented.
  __weak id<GeminiCommands> _geminiHandler;
  // One-shot timer that enables decision buttons after
  // `kEnableActionButtonsDelay`.
  base::OneShotTimer _enableActionsTimer;
  // Tracks a `-stopAnimated:` call that arrived while `_alertController` was
  // still mid-presentation so dismissal runs once UIKit completes presenting.
  BOOL _pendingStop;
  BOOL _pendingStopAnimated;
}

#pragma mark - OverlayRequestCoordinator

+ (const OverlayRequestSupport*)requestSupport {
  return PermissionsDialogRequest::RequestSupport();
}

- (UIViewController*)viewController {
  return _alertController;
}

- (void)startAnimated:(BOOL)animated {
  CHECK(IsDomainLevelSitePermissionsEnabled());
  OverlayRequest* request = self.request;
  if (self.started || !request) {
    return;
  }
  PermissionsDialogRequest* config =
      request->GetConfig<PermissionsDialogRequest>();
  CHECK(config);

  if (IsPageActionMenuEnabled()) {
    _geminiHandler = HandlerForProtocol(self.browser->GetCommandDispatcher(),
                                        GeminiCommands);
    [_geminiHandler
        hideFloatyIfInvokedAnimated:NO
                         fromSource:gemini::FloatyUpdateSource::Alert];
  }

  _pendingStop = NO;
  _pendingStopAnimated = NO;

  _alertController = [UIAlertController
      alertControllerWithTitle:config->message()
                       message:nil
                preferredStyle:UIAlertControllerStyleActionSheet];
  _alertController.view.accessibilityIdentifier =
      kPermissionsDialogAccessibilityIdentifier;

  [self addDecisionActionWithTitleID:
            IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_ALLOW_THIS_TIME
                            decision:PermissionDialogDecision::kAllowThisTime];
  [self addDecisionActionWithTitleID:
            IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_ALWAYS_ALLOW
                            decision:PermissionDialogDecision::kAlwaysAllow];
  [self addDecisionActionWithTitleID:
            IDS_IOS_PERMISSIONS_ALERT_DIALOG_BUTTON_TEXT_NEVER_ALLOW
                            decision:PermissionDialogDecision::kDontAllow];

  __weak __typeof(self) weakSelf = self;
  UIAlertAction* cancelAction = [UIAlertAction
      actionWithTitle:l10n_util::GetNSString(IDS_APP_CANCEL)
                style:UIAlertActionStyleCancel
              handler:^(UIAlertAction*) {
                [weakSelf handleDecision:PermissionDialogDecision::kDismissed];
              }];
  [_alertController addAction:cancelAction];

  [self configurePopoverPresentation];

  _enableActionsTimer.Start(FROM_HERE, kEnableActionButtonsDelay,
                            base::BindOnce(^{
                              [weakSelf enableDecisionActions];
                            }));

  self.started = YES;
  [self.baseViewController presentViewController:_alertController
                                        animated:animated
                                      completion:^{
                                        [weakSelf didFinishPresentation];
                                      }];
}

- (void)stopAnimated:(BOOL)animated {
  if (!self.started) {
    return;
  }
  self.started = NO;
  _enableActionsTimer.Stop();

  if (_alertController.presentingViewController &&
      _alertController.beingPresented) {
    // UIKit ignores dismissal while presentation is still in flight; defer
    // until `-didFinishPresentation` runs.
    _pendingStop = YES;
    _pendingStopAnimated = animated;
    return;
  }
  [self dismissPresentedAlertAnimated:animated];
}

#pragma mark - UIAdaptivePresentationControllerDelegate

- (void)presentationControllerDidDismiss:
    (UIPresentationController*)presentationController {
  [self handleDecision:PermissionDialogDecision::kDismissed];
}

#pragma mark - Private

// Adds a neutral (`UIAlertActionStyleDefault`) action that is initially
// disabled for `kEnableActionButtonsDelay` to mitigate tapjacking.
- (void)addDecisionActionWithTitleID:(int)titleID
                            decision:(PermissionDialogDecision)decision {
  __weak __typeof(self) weakSelf = self;
  UIAlertAction* action =
      [UIAlertAction actionWithTitle:l10n_util::GetNSString(titleID)
                               style:UIAlertActionStyleDefault
                             handler:^(UIAlertAction*) {
                               [weakSelf handleDecision:decision];
                             }];
  action.enabled = NO;
  [_alertController addAction:action];
}

// Configures the popover anchor to point at the active location bar steady
// view, falling back to the presenter view center if the guide view is
// unavailable.
- (void)configurePopoverPresentation {
  UIPopoverPresentationController* popoverController =
      _alertController.popoverPresentationController;
  if (!popoverController) {
    return;
  }
  popoverController.delegate = self;

  LayoutGuideCenter* layoutGuideCenter =
      LayoutGuideCenterForBrowser(self.browser);
  UIView* steadyView =
      [layoutGuideCenter referencedViewUnderName:kLocationBarSteadyViewGuide];
  CGRect steadyBounds = steadyView.bounds;
  if (steadyView.window && !steadyView.hidden && !CGRectIsEmpty(steadyBounds)) {
    popoverController.sourceView = steadyView;
    popoverController.sourceRect = steadyBounds;
    popoverController.permittedArrowDirections =
        UIPopoverArrowDirectionUp | UIPopoverArrowDirectionDown;
  } else {
    UIView* fallbackView = self.baseViewController.view;
    CGRect fallbackBounds = fallbackView.bounds;
    popoverController.sourceView = fallbackView;
    popoverController.sourceRect = CGRectMake(
        CGRectGetMidX(fallbackBounds), CGRectGetMidY(fallbackBounds), 0, 0);
    popoverController.permittedArrowDirections = 0;
  }
}

// Re-enables all actions after the anti-tapjacking delay elapses.
- (void)enableDecisionActions {
  for (UIAlertAction* action in _alertController.actions) {
    action.enabled = YES;
  }
}

// Dismisses `_alertController` from its presenting view controller if still
// presented, or immediately finishes dismissal otherwise.
- (void)dismissPresentedAlertAnimated:(BOOL)animated {
  UIViewController* presentingViewController =
      _alertController.presentingViewController;
  if (!presentingViewController) {
    [self didFinishDismissal];
    return;
  }
  __weak __typeof(self) weakSelf = self;
  if (_alertController.beingDismissed) {
    id<UIViewControllerTransitionCoordinator> transitionCoordinator =
        _alertController.transitionCoordinator;
    if (!transitionCoordinator) {
      [self didFinishDismissal];
      return;
    }
    auto completion = ^(id<UIViewControllerTransitionCoordinatorContext>) {
      [weakSelf didFinishDismissal];
    };
    [transitionCoordinator animateAlongsideTransition:nil
                                           completion:completion];
    return;
  }
  [presentingViewController dismissViewControllerAnimated:animated
                                               completion:^{
                                                 [weakSelf didFinishDismissal];
                                               }];
}

// Records the user's `decision` on the overlay request and notifies the
// overlay presentation delegate of dismissal.
- (void)handleDecision:(PermissionDialogDecision)decision {
  if (!self.started) {
    return;
  }
  self.started = NO;

  OverlayRequest* request = self.request;
  if (request) {
    request->GetCallbackManager()->SetCompletionResponse(
        OverlayResponse::CreateWithInfo<PermissionsDialogResponse>(decision));
  }
  [self didFinishDismissal];
}

// Notifies the delegate once UIKit completes presenting `_alertController`, or
// executes a deferred dismissal if `-stopAnimated:` arrived mid-presentation.
- (void)didFinishPresentation {
  if (_pendingStop) {
    BOOL animated = _pendingStopAnimated;
    _pendingStop = NO;
    _pendingStopAnimated = NO;
    [self dismissPresentedAlertAnimated:animated];
    return;
  }
  OverlayRequest* request = self.request;
  if (!self.started || !request) {
    return;
  }
  OverlayRequestCoordinatorDelegate* delegate = self.delegate;
  if (delegate) {
    delegate->OverlayUIDidFinishPresentation(request);
  }
}

// Cleans up presentation state, restores the Gemini floaty, and notifies the
// delegate that dismissal completed.
- (void)didFinishDismissal {
  _enableActionsTimer.Stop();
  _pendingStop = NO;
  _alertController = nil;

  if (IsPageActionMenuEnabled() &&
      [_geminiHandler
          respondsToSelector:@selector(updateFloatyVisibilityIfEligibleAnimated:
                                       fromSource:)]) {
    [_geminiHandler
        updateFloatyVisibilityIfEligibleAnimated:NO
                                      fromSource:gemini::FloatyUpdateSource::
                                                     Alert];
  }
  _geminiHandler = nil;

  OverlayRequestCoordinatorDelegate* delegate = self.delegate;
  if (delegate) {
    delegate->OverlayUIDidFinishDismissal(self.requestId);
  }
}

@end
