// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/credential_provider_extension/reauthentication_handler.h"

#import "base/ios/block_types.h"
#import "base/logging.h"
#import "base/strings/sys_string_conversions.h"
#import "ios/chrome/common/app_group/app_group_command.h"
#import "ios/chrome/common/app_group/app_group_constants.h"
#import "ios/chrome/common/extension_open_url.h"
#import "ios/chrome/common/ui/reauthentication/reauthentication_module.h"
#import "ios/chrome/credential_provider_extension/generated_localized_strings.h"

namespace {

// Maximum number of retries when waiting for an in-flight view controller
// presentation or dismissal transition to finish.
constexpr int kMaxPresentationRetries = 1;

// Reports reauthentication failure via `completion` if non-`nil`.
void CompleteWithFailure(ReauthenticationResultBlock completion) {
  if (completion) {
    completion(ReauthenticationResult::kFailure);
  }
}

// Opens the passcode setup help article in the main app through an
// `AppGroupCommand` using the responder chain starting from `responder`, then
// invokes `completion` with failure once the URL-open request finishes (or
// immediately if `responder` was torn down or dispatch fails). Note that iOS
// may suspend the extension on app switch before `completion` runs; here
// `completion` only performs non-critical UI cleanup.
void HandleLearnHowAction(UIResponder* responder,
                          ReauthenticationResultBlock completion) {
  if (!responder) {
    CompleteWithFailure(completion);
    return;
  }

  __block bool dispatched = false;
  AppGroupCommand* command = [[AppGroupCommand alloc]
      initWithSourceApp:app_group::kOpenCommandSourceCredentialsExtension
         URLOpenerBlock:^(NSURL* open_url) {
           dispatched = true;
           ExtensionOpenURL(open_url, responder, nil, ^(BOOL success) {
             CompleteWithFailure(completion);
           });
         }];

  NSURL* passcode_article_url =
      [NSURL URLWithString:base::SysUTF8ToNSString(kPasscodeArticleURL)];
  [command prepareToOpenURL:passcode_article_url];
  [command executeInApp];
  if (!dispatched) {
    CompleteWithFailure(completion);
  }
}

// Schedules `retry_block` once on the main queue after `transition_coordinator`
// finishes (if active), or on the next main-queue turn otherwise. Uses GCD
// because Chromium task runners are not initialized in app extensions.
void ScheduleTransitionRetry(
    id<UIViewControllerTransitionCoordinator> transition_coordinator,
    ProceduralBlock retry_block) {
  if (!transition_coordinator) {
    // When no transition coordinator is active (e.g. non-animated transitions),
    // retry on the next main-queue turn after UIKit clears transition flags.
    dispatch_async(dispatch_get_main_queue(), retry_block);
    return;
  }

  __block ProceduralBlock pending_retry = [retry_block copy];
  ProceduralBlock run_once = ^{
    ProceduralBlock block = pending_retry;
    pending_retry = nil;
    if (block) {
      block();
    }
  };
  auto completion =
      ^(id<UIViewControllerTransitionCoordinatorContext> context) {
        // Hop to the next main-queue turn so UIKit finishes clearing
        // `presentedViewController` and `beingDismissed` after the transition
        // completion callback returns.
        dispatch_async(dispatch_get_main_queue(), run_once);
      };
  if (![transition_coordinator animateAlongsideTransition:nil
                                               completion:completion]) {
    // `NO` only means alongside animations were not queued; `completion` may
    // still fire. Schedule a fallback on the next main-queue turn guarded by
    // `run_once` so `retry_block` executes at most once.
    dispatch_async(dispatch_get_main_queue(), run_once);
  }
}

// Walks up to the topmost presented view controller and displays the passcode
// setup alert, retrying up to `remaining_retries` times if a presentation or
// dismissal transition is in flight, or completing with failure if presentation
// cannot proceed.
void ShowSetPasscodeDialog(UIViewController* view_controller,
                           ReauthenticationResultBlock completion,
                           int remaining_retries) {
  UIViewController* presenter = view_controller;
  UIViewController* presented_view_controller =
      presenter.presentedViewController;
  while (presented_view_controller &&
         !presented_view_controller.beingDismissed) {
    presenter = presented_view_controller;
    presented_view_controller = presenter.presentedViewController;
  }
  if (!presenter) {
    CompleteWithFailure(completion);
    return;
  }

  bool is_transitioning = presenter.beingDismissed ||
                          presenter.beingPresented ||
                          presented_view_controller != nil;
  if (is_transitioning) {
    if (remaining_retries > 0) {
      __weak UIViewController* weak_view_controller = view_controller;
      id<UIViewControllerTransitionCoordinator> transition_coordinator =
          presented_view_controller.transitionCoordinator
              ?: presenter.transitionCoordinator;
      ScheduleTransitionRetry(transition_coordinator, ^{
        ShowSetPasscodeDialog(weak_view_controller, completion,
                              remaining_retries - 1);
      });
      return;
    }
    CompleteWithFailure(completion);
    return;
  }

  if (!presenter.viewIfLoaded.window) {
    CompleteWithFailure(completion);
    return;
  }

  UIAlertController* alert_controller = [UIAlertController
      alertControllerWithTitle:CredentialProviderSetUpScreenlockTitleString()
                       message:CredentialProviderSetUpScreenlockContentString()
                preferredStyle:UIAlertControllerStyleAlert];

  __weak UIResponder* weak_responder = presenter;
  UIAlertAction* learn_action = [UIAlertAction
      actionWithTitle:CredentialProviderSetUpScreenlockLearnHowString()
                style:UIAlertActionStyleDefault
              handler:^(UIAlertAction*) {
                HandleLearnHowAction(weak_responder, completion);
              }];
  [alert_controller addAction:learn_action];
  UIAlertAction* ok_action =
      [UIAlertAction actionWithTitle:CredentialProviderOkString()
                               style:UIAlertActionStyleDefault
                             handler:^(UIAlertAction*) {
                               CompleteWithFailure(completion);
                             }];
  [alert_controller addAction:ok_action];
  alert_controller.preferredAction = ok_action;
  [presenter presentViewController:alert_controller
                          animated:YES
                        completion:nil];
}

}  // namespace

@implementation ReauthenticationHandler {
  // Module containing the reauthentication mechanism used accessing passwords.
  __weak id<ReauthenticationProtocol> _weakReauthenticationModule;
}

- (instancetype)initWithReauthenticationModule:
    (id<ReauthenticationProtocol>)reauthenticationModule {
  DCHECK(reauthenticationModule);
  self = [super init];
  if (self) {
    _weakReauthenticationModule = reauthenticationModule;
  }
  return self;
}

- (void)verifyUserToAccessPasskeys:(BOOL)forPasskeys
              withCompletionHandler:
                  (ReauthenticationResultBlock)completionHandler
    presentReminderOnViewController:(UIViewController*)viewController {
  NSString* localizedReason =
      forPasskeys ? CredentialProviderScreenlockReasonPasskeysString()
                  : CredentialProviderScreenlockReasonPasswordsString();
  if ([_weakReauthenticationModule canAttemptReauth]) {
    [_weakReauthenticationModule
        attemptReauthWithLocalizedReason:localizedReason
                    canReusePreviousAuth:YES
                                 handler:completionHandler];
  } else {
    ShowSetPasscodeDialog(viewController, completionHandler,
                          kMaxPresentationRetries);
  }
}

- (BOOL)canAttemptReauthWithBiometrics {
  return [_weakReauthenticationModule canAttemptReauthWithBiometrics];
}

@end
