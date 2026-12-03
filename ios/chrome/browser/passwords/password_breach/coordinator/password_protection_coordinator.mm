// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/password_breach/coordinator/password_protection_coordinator.h"

#import <utility>

#import "base/check.h"
#import "base/memory/weak_ptr.h"
#import "components/safe_browsing/core/browser/password_protection/metrics_util.h"
#import "ios/chrome/browser/passwords/password_breach/ui/password_protection_view_controller.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/password_protection_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/common/ui/confirmation_alert/confirmation_alert_action_handler.h"
#import "url/gurl.h"

@interface PasswordProtectionCoordinator () <ConfirmationAlertActionHandler>

// Main view controller for this coordinator.
@property(nonatomic, strong) PasswordProtectionViewController* viewController;

// The warning text to display.
@property(nonatomic, copy) NSString* warningText;

// The completion block.
@property(nonatomic, copy) void (^completion)(safe_browsing::WarningAction);

@end

@implementation PasswordProtectionCoordinator {
  // Navigation controller for the view controller.
  UINavigationController* _navigationController;
  // Enterprise change password URL to open when valid; empty for saved password
  // warnings.
  GURL _changePasswordURL;
  // YES after `-stop` has been called.
  BOOL _stopped;
}

- (instancetype)initWithBaseViewController:(UIViewController*)baseViewController
                                   browser:(Browser*)browser
                               warningText:(NSString*)warningText
                         changePasswordURL:(GURL)changePasswordURL {
  self = [super initWithBaseViewController:baseViewController browser:browser];
  if (self) {
    _warningText = [warningText copy];
    _changePasswordURL = std::move(changePasswordURL);
  }
  return self;
}

- (instancetype)initWithBaseViewController:(UIViewController*)baseViewController
                                   browser:(Browser*)browser
                               warningText:(NSString*)warningText {
  return [self initWithBaseViewController:baseViewController
                                  browser:browser
                              warningText:warningText
                        changePasswordURL:GURL()];
}

- (void)startWithCompletion:(void (^)(safe_browsing::WarningAction))completion {
  DCHECK(completion);
  _stopped = NO;
  self.completion = completion;
  self.viewController =
      [self hasValidChangePasswordURL]
          ? [[PasswordProtectionViewController alloc] initForEnterpriseWarning]
          : [[PasswordProtectionViewController alloc]
                initForSavedPasswordWarning];
  self.viewController.subtitleString = self.warningText;
  self.viewController.actionHandler = self;

  self.viewController.navigationItem.rightBarButtonItem =
      [[UIBarButtonItem alloc]
          initWithBarButtonSystemItem:UIBarButtonSystemItemClose
                               target:self
                               action:@selector(dismiss)];

  _navigationController = [[UINavigationController alloc]
      initWithRootViewController:self.viewController];

  _navigationController.modalPresentationStyle = UIModalPresentationFormSheet;
  _navigationController.modalInPresentation = YES;
  [self.baseViewController presentViewController:_navigationController
                                        animated:YES
                                      completion:nil];
}

- (void)stop {
  _stopped = YES;
  self.completion = nil;
  self.viewController.actionHandler = nil;
  [_navigationController.presentingViewController
      dismissViewControllerAnimated:YES
                         completion:nil];
  self.viewController = nil;
  _navigationController = nil;
}

#pragma mark - ConfirmationAlertActionHandler

- (void)confirmationAlertPrimaryAction {
  void (^completion)(safe_browsing::WarningAction) = self.completion;
  if (_stopped || !completion) {
    return;
  }
  base::WeakPtr<Browser> weakBrowser = self.browser->AsWeakPtr();
  self.completion = nil;
  completion(safe_browsing::WarningAction::CHANGE_PASSWORD);
  if (_stopped || !weakBrowser) {
    return;
  }
  // `showSavedPasswordsSettingsFromViewController:` dismisses modals via
  // `SceneCoordinator`, while `openURLInNewTab:` does so indirectly via
  // `SceneUrlLoadingService` (`from_chrome`) and skips dismissal when incognito
  // re-auth is pending (which is why `dismiss` remains functional after
  // primary action).
  if ([self hasValidChangePasswordURL]) {
    id<SceneCommands> handler =
        HandlerForProtocol(weakBrowser->GetCommandDispatcher(), SceneCommands);
    [handler
        openURLInNewTab:[OpenNewTabCommand
                            commandWithURLFromChrome:_changePasswordURL
                                         inIncognito:[self isOffTheRecord]]];
  } else {
    id<SettingsCommands> handler = HandlerForProtocol(
        weakBrowser->GetCommandDispatcher(), SettingsCommands);
    [handler
        showSavedPasswordsSettingsFromViewController:self.baseViewController];
  }
}

#pragma mark - Private

// Returns YES if `_changePasswordURL` is a valid HTTP or HTTPS URL.
- (BOOL)hasValidChangePasswordURL {
  return _changePasswordURL.is_valid() &&
         _changePasswordURL.SchemeIsHTTPOrHTTPS();
}

// Dismisses the sheet.
- (void)dismiss {
  if (_stopped) {
    return;
  }
  base::WeakPtr<Browser> weakBrowser = self.browser->AsWeakPtr();
  void (^completion)(safe_browsing::WarningAction) = self.completion;
  self.completion = nil;
  if (completion) {
    completion(safe_browsing::WarningAction::CLOSE);
  }
  if (_stopped || !weakBrowser) {
    return;
  }
  id<PasswordProtectionCommands> handler = HandlerForProtocol(
      weakBrowser->GetCommandDispatcher(), PasswordProtectionCommands);
  [handler dismissPasswordProtectionWarning];
}

@end
