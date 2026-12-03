// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/bottom_sheet/coordinator/credential_suggestion_bottom_sheet_coordinator.h"

#import <optional>

#import "base/apple/foundation_util.h"
#import "base/not_fatal_until.h"
#import "base/task/thread_pool.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "components/keyed_service/core/service_access_type.h"
#import "components/password_manager/core/browser/ui/credential_ui_entry.h"
#import "components/password_manager/core/browser/ui/saved_passwords_presenter.h"
#import "components/password_manager/ios/features.h"
#import "components/segmentation_platform/embedder/home_modules/tips_manager/signal_constants.h"
#import "ios/chrome/browser/device_reauth/model/reauthentication_service.h"
#import "ios/chrome/browser/device_reauth/model/reauthentication_service_factory.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_favicon_loader_factory.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/passwords/bottom_sheet/coordinator/credential_suggestion_bottom_sheet_mediator.h"
#import "ios/chrome/browser/passwords/bottom_sheet/coordinator/passkey_suggestion_bottom_sheet_mediator.h"
#import "ios/chrome/browser/passwords/bottom_sheet/coordinator/password_suggestion_bottom_sheet_exit_reason.h"
#import "ios/chrome/browser/passwords/bottom_sheet/coordinator/preset_credential_suggestion_bottom_sheet_mediator.h"
#import "ios/chrome/browser/passwords/bottom_sheet/ui/credential_suggestion_bottom_sheet_view_controller.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_account_password_store_factory.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_profile_password_store_factory.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/utils/web_state_keyboard_util.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/credential_bottom_sheet_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/tips_manager/model/tips_manager_ios.h"
#import "ios/chrome/browser/tips_manager/model/tips_manager_ios_factory.h"
#import "ios/chrome/common/ui/reauthentication/reauthentication_protocol.h"
#import "ios/web/public/web_state.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"

using PasswordSuggestionBottomSheetExitReason::kCouldNotPresent;
using PasswordSuggestionBottomSheetExitReason::kDismissal;
using PasswordSuggestionBottomSheetExitReason::kShowPasswordDetails;
using PasswordSuggestionBottomSheetExitReason::kShowPasswordManager;
using PasswordSuggestionBottomSheetExitReason::kUsePasskeySuggestion;
using PasswordSuggestionBottomSheetExitReason::kUsePasswordSuggestion;

@interface CredentialSuggestionBottomSheetCoordinator ()

@property(nonatomic, strong) UINavigationController* navigationController;

@end

@implementation CredentialSuggestionBottomSheetCoordinator {
  // Currently in the process of dismissing the bottom sheet.
  bool _dismissing;

  // Whether the user tapped the secondary action button ("Use Keyboard",
  // "More Passkeys", or "Cancel") to dismiss the bottom sheet.
  BOOL _secondaryButtonTapped;

  // This mediator is used to fetch data related to the bottom sheet.
  CredentialSuggestionBottomSheetMediatorBase* _mediator;

  // This view controller is used to display the bottom sheet.
  CredentialSuggestionBottomSheetViewController* _viewController;

  // Form activity parameters giving the context around the sheet trigger.
  std::optional<autofill::FormActivityParams> _params;

  // Information of the passkey request.
  std::optional<webauthn::IOSPasskeyClient::RequestInfo> _requestInfo;

  // Preset suggestions to be displayed in the bottom sheet.
  NSArray<FormSuggestion*>* _suggestions;

  // The index of the suggestion that should be initially selected.
  NSInteger _activeIndex;

  // One-shot callback invoked when the preset credential sheet finishes before
  // `-start` transfers ownership to `_mediator`.
  CredentialSuggestionSelectionCompletion _completion;
}

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                                    params:(const autofill::FormActivityParams&)
                                               params {
  self = [super initWithBaseViewController:viewController browser:browser];
  if (self) {
    _dismissing = NO;
    _params = params;
  }
  return self;
}

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                               requestInfo:
                                   (webauthn::IOSPasskeyClient::RequestInfo)
                                       requestInfo {
  self = [super initWithBaseViewController:viewController browser:browser];
  if (self) {
    _dismissing = NO;
    _requestInfo = std::move(requestInfo);
  }
  return self;
}

- (instancetype)
    initWithBaseViewController:(UIViewController*)viewController
                       browser:(Browser*)browser
                   suggestions:(NSArray<FormSuggestion*>*)suggestions
                   activeIndex:(NSInteger)activeIndex
                    completion:
                        (CredentialSuggestionSelectionCompletion)completion {
  CHECK_GE(activeIndex, 0);
  CHECK_GT(suggestions.count, static_cast<NSUInteger>(activeIndex),
           base::NotFatalUntil::M166);
  self = [super initWithBaseViewController:viewController browser:browser];
  if (self) {
    _dismissing = NO;
    _suggestions = [suggestions copy];
    _activeIndex = activeIndex;
    _completion = [completion copy];
  }
  return self;
}

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                               suggestions:
                                   (NSArray<FormSuggestion*>*)suggestions
                               activeIndex:(NSInteger)activeIndex {
  return [self initWithBaseViewController:viewController
                                  browser:browser
                              suggestions:suggestions
                              activeIndex:activeIndex
                               completion:nil];
}

#pragma mark - ChromeCoordinator

- (void)start {
  if (!_params.has_value() && !_requestInfo.has_value() && !_suggestions) {
    // Cleanup the coordinator if it couldn't be started.
    [self dismissCredentialSuggestions];
    // Do not add any logic past this point in this specific context since the
    // the coordinator was torn down at this point hence now unusable.
    return;
  }

  Browser* browser = self.browser;
  WebStateList* webStateList = browser ? browser->GetWebStateList() : nullptr;
  web::WebState* activeWebState =
      webStateList ? webStateList->GetActiveWebState() : nullptr;
  const GURL& URL =
      activeWebState ? activeWebState->GetLastCommittedURL() : GURL();

  ProfileIOS* profile =
      browser ? browser->GetProfile()->GetOriginalProfile() : nullptr;
  FaviconLoader* faviconLoader =
      profile ? IOSChromeFaviconLoaderFactory::GetForProfile(profile) : nullptr;

  if (_params.has_value()) {
    auto profilePasswordStore =
        IOSChromeProfilePasswordStoreFactory::GetForProfile(
            profile, ServiceAccessType::EXPLICIT_ACCESS);
    auto accountPasswordStore =
        IOSChromeAccountPasswordStoreFactory::GetForProfile(
            profile, ServiceAccessType::EXPLICIT_ACCESS);

    id<ReauthenticationProtocol> reauthModule =
        ReauthenticationServiceFactory::GetForProfile(profile)
            ->GetReauthModule();

    PrefService* prefService = profile->GetPrefs();
    scoped_refptr<network::SharedURLLoaderFactory> sharedURLLoaderFactory =
        profile->GetSharedURLLoaderFactory();
    feature_engagement::Tracker* engagementTracker =
        feature_engagement::TrackerFactory::GetForProfile(profile);

    _mediator = [[CredentialSuggestionBottomSheetMediator alloc]
          initWithWebStateList:webStateList
                 faviconLoader:faviconLoader
                   prefService:prefService
                        params:*_params
                  reauthModule:reauthModule
          profilePasswordStore:profilePasswordStore
          accountPasswordStore:accountPasswordStore
        sharedURLLoaderFactory:sharedURLLoaderFactory
             engagementTracker:engagementTracker];
  } else if (_requestInfo.has_value()) {
    id<ReauthenticationProtocol> reauthModule =
        ReauthenticationServiceFactory::GetForProfile(profile)
            ->GetReauthModule();

    _mediator = [[PasskeySuggestionBottomSheetMediator alloc]
        initWithWebStateList:webStateList
                 requestInfo:std::move(*_requestInfo)
                reauthModule:reauthModule];

    _requestInfo.reset();
  } else {
    CHECK(_suggestions);
    _mediator = [[PresetCredentialSuggestionBottomSheetMediator alloc]
        initWithWebStateList:webStateList
               faviconLoader:faviconLoader
                 suggestions:_suggestions
                  completion:_completion];
    _suggestions = nil;
    _completion = nil;
  }
  _mediator.presenter = self;

  _viewController = [[CredentialSuggestionBottomSheetViewController alloc]
      initWithHandler:self
                  URL:URL];
  _viewController.selectedRow = _activeIndex;

  _navigationController = [[UINavigationController alloc]
      initWithRootViewController:_viewController];

  _viewController.delegate = _mediator;
  _mediator.consumer = _viewController;

  // If the bottom sheet has no suggestion to show, stop the presentation right
  // away.
  if (![_mediator hasSuggestions]) {
    // If there is an active passkey request, defer it to the renderer.
    [_mediator deferPasskeyRequestToRenderer];
    // Cleanup the coordinator if it couldn't be started.
    [self dismissCredentialSuggestions];
    // Do not add any logic past this point in this specific context since the
    // the coordinator was torn down at this point hence now unusable.
    return;
  }

  _viewController.parentViewControllerHeight =
      self.baseViewController.view.frame.size.height;
  __weak __typeof(self) weakSelf = self;
  [self.baseViewController presentViewController:_navigationController
                                        animated:YES
                                      completion:^{
                                        [weakSelf setInitialVoiceOverFocus];
                                      }];

  // Dismiss right away if the presentation failed to avoid having a zombie
  // coordinator. The check is performed asynchronously in the main queue to
  // prevent the credential suggestion bottom sheet from being dismissed
  // prematurely due to UIKit's asynchronous presentation timing. This is the
  // best proxy we have to know whether the view controller for the bottom sheet
  // could really be presented as the completion block is only called when
  // presentation really happens, and we can't get any error message or signal.
  //
  // Keep this line at the end of -start because the
  // delegate will likely -stop the coordinator when closing suggestions, so the
  // coordinator should be in the most up to date state where it can be safely
  // stopped.

  ExecuteWhenTransitionsComplete(
      ^{
        [weakSelf verifyPresentation];
      },
      self.baseViewController);
}

- (void)stop {
  _dismissing = YES;
  [_navigationController.presentingViewController
      dismissViewControllerAnimated:NO
                         completion:nil];
  _navigationController = nil;
  [_mediator disconnect];
  _mediator.consumer = nil;
  _mediator = nil;
  _viewController.delegate = nil;
  _viewController = nil;
  _suggestions = nil;
  _activeIndex = 0;
  _secondaryButtonTapped = NO;
  _completion = nil;
  [super stop];
}

#pragma mark - CredentialSuggestionBottomSheetHandler

- (void)displayPasswordManager {
  if (_dismissing || _secondaryButtonTapped) {
    return;
  }
  _viewController.view.userInteractionEnabled = NO;
  _dismissing = YES;
  [_mediator logExitReason:kShowPasswordManager];

  __weak __typeof(self) weakSelf = self;
  [_navigationController.presentingViewController
      dismissViewControllerAnimated:NO
                         completion:^{
                           [weakSelf showSavedPasswordsSettings];
                           [weakSelf dismissCredentialSuggestions];
                         }];
}

- (void)displayPasswordDetailsForFormSuggestion:
    (FormSuggestion*)formSuggestion {
  if (_dismissing || _secondaryButtonTapped) {
    return;
  }
  _viewController.view.userInteractionEnabled = NO;
  _dismissing = YES;

  [_mediator logExitReason:kShowPasswordDetails];
  std::optional<password_manager::CredentialUIEntry> credential =
      [_mediator getCredentialForFormSuggestion:formSuggestion];
  [_mediator logDetailsValidCredential:credential.has_value()];

  __weak __typeof(self) weakSelf = self;
  [_navigationController.presentingViewController
      dismissViewControllerAnimated:NO
                         completion:^{
                           if (credential.has_value()) {
                             [weakSelf
                                 showPasswordDetailsForCredential:credential
                                                                      .value()];
                           }
                           [weakSelf dismissCredentialSuggestions];
                         }];
}

- (void)primaryButtonTappedForSuggestion:(FormSuggestion*)formSuggestion
                                 atIndex:(NSInteger)index {
  if (_dismissing || _secondaryButtonTapped) {
    // Do not handle an action if the view controller is already being
    // dismissed. Only one action is allowed on the sheet.
    return;
  }
  // Disable user interactions on the root view of the view controller so any
  // further user action isn't allowed. Only one action is allowed on the sheet.
  _viewController.view.userInteractionEnabled = NO;

  _dismissing = YES;
  PasswordSuggestionBottomSheetExitReason exitReason =
      formSuggestion.type == autofill::SuggestionType::kWebauthnCredential
          ? kUsePasskeySuggestion
          : kUsePasswordSuggestion;
  [_mediator logExitReason:exitReason];
  [_mediator logSuggestionAccepted:formSuggestion atIndex:index];
  __weak __typeof(self) weakSelf = self;

  if (password_manager::features::kAutoSubmissionTypeParam.Get() ==
      password_manager::features::AutoSubmissionType::kSubmitThenDismiss) {
    // When using kSubmitThenDismiss auto-submit, do not dismiss the sheet yet.
    // Pass the dismissal logic to the mediator to be executed after the
    // auto-submission sequence is complete.
    ProceduralBlock completion = ^{
      [weakSelf.navigationController.presentingViewController
          dismissViewControllerAnimated:YES
                             completion:^{
                               [weakSelf dismissCredentialSuggestions];
                             }];
    };
    [self didSelectSuggestion:formSuggestion
                      atIndex:index
                   completion:completion];
  } else {
    ProceduralBlock completion = ^{
      [weakSelf dismissCredentialSuggestions];
    };
    [_navigationController.presentingViewController
        dismissViewControllerAnimated:YES
                           completion:^{
                             [weakSelf didSelectSuggestion:formSuggestion
                                                   atIndex:index
                                                completion:completion];
                           }];

    // Dismiss the soft keyboard right after starting the animation so it
    // doesn't flicker.
    [self dismissSoftKeyboard];
  }

  // Records the usage of password autofill. This notifies the Tips Manager,
  // which may trigger tips or guidance related to password management features.
  // Skip for modal passkey suggestion sheets, which are not password autofill.
  if (!base::apple::ObjCCast<PasskeySuggestionBottomSheetMediator>(_mediator)) {
    TipsManagerIOS* tipsManager =
        TipsManagerIOSFactory::GetForProfile(self.profile);

    if (tipsManager) {
      tipsManager->NotifySignal(
          segmentation_platform::tips_manager::signals::kUsedPasswordAutofill);
    }
  }
}

- (void)secondaryButtonTapped {
  if (_dismissing || _secondaryButtonTapped) {
    return;
  }
  _secondaryButtonTapped = YES;
  _viewController.view.userInteractionEnabled = NO;
  // "Use Keyboard" / "More Passkeys" / "Cancel" button, which dismisses the
  // bottom sheet.
  [_navigationController.presentingViewController
      dismissViewControllerAnimated:YES
                         completion:nil];
}

- (void)viewDidDisappear {
  if (_dismissing) {
    return;
  }

  CredentialSuggestionBottomSheetMediator*
      credentialSuggestionBottomSheetMediator =
          base::apple::ObjCCast<CredentialSuggestionBottomSheetMediator>(
              _mediator);
  if (credentialSuggestionBottomSheetMediator) {
    // Terminate dismissal if the entrypoint that dismissed the bottom sheet
    // wasn't handled yet (e.g. when swipped away).
    // Explicitly refocus the field if the sheet is dismissed without using any
    // of its features. The listeners are detached as soon as the sheet is
    // presented which requires another means to refocus the blurred field once
    // the sheet is dismissed.
    [credentialSuggestionBottomSheetMediator refocus];
  }

  if (_secondaryButtonTapped) {
    [_mediator logSecondaryAction];
  } else {
    [_mediator logExitReason:kDismissal];
  }
  [_mediator onDismissWithoutAnyCredentialAction];

  // Disconnect as a last step of cleaning up the presentation. This should
  // always be kept as the last step.
  [_mediator disconnect];
  [self dismissCredentialSuggestions];
}

#pragma mark - CredentialSuggestionBottomSheetPresenter

- (void)endPresentation {
  if (_dismissing) {
    // The bottom sheet was already dismissed by another entrypoint, so no need
    // to do it twice.
    return;
  }

  // Dismiss the bottom sheet, then the presentation will be fully torn down
  // upon calling -viewDidDisappear.
  [_navigationController.presentingViewController
      dismissViewControllerAnimated:NO
                         completion:nil];
}

#pragma mark - Public

- (BOOL)hasPendingRequest:
    (const webauthn::IOSPasskeyClient::RequestInfo&)requestInfo {
  if (_mediator) {
    return [_mediator hasPendingRequest:requestInfo];
  }

  return _requestInfo.has_value() && *_requestInfo == requestInfo;
}

#pragma mark - Private

// Returns the handler for settings commands.
- (id<SettingsCommands>)settingsHandler {
  return HandlerForProtocol(self.browser->GetCommandDispatcher(),
                            SettingsCommands);
}

- (void)setInitialVoiceOverFocus {
  UIAccessibilityPostNotification(UIAccessibilityScreenChangedNotification,
                                  _viewController.aboveTitleView);
}

// Opens the list of saved passwords in the settings.
- (void)showSavedPasswordsSettings {
  [[self settingsHandler]
      showSavedPasswordsSettingsFromViewController:self.baseViewController];
}

// Sends the information about which suggestion from the bottom sheet was
// selected by the user, which is expected to fill the relevant fields.
- (void)didSelectSuggestion:(FormSuggestion*)formSuggestion
                    atIndex:(NSInteger)index
                 completion:(ProceduralBlock)completion {
  if (self.delegate) {
    [self.delegate credentialSuggestionBottomSheetCoordinator:self
                                          didSelectSuggestion:formSuggestion
                                                      atIndex:index];
  }
  [_mediator didSelectSuggestion:formSuggestion
                         atIndex:index
                      completion:completion];
}

// Opens the password details for `credential`.
- (void)showPasswordDetailsForCredential:
    (password_manager::CredentialUIEntry)credential {
  [[self settingsHandler] showPasswordDetailsForCredential:std::move(credential)
                                                inEditMode:NO];
}

// Dismisses the soft keyboard. Make sure to only call this when there is an
// active webstate.
- (void)dismissSoftKeyboard {
  web::WebState* activeWebState =
      self.browser->GetWebStateList()->GetActiveWebState();
  CHECK(activeWebState);
  DismissKeyboardForWebState(activeWebState);
}

// Verifies whether the bottom sheet view controller was successfully presented.
// If not, logs an exit reason and dismisses the credential suggestions.
- (void)verifyPresentation {
  if (!_navigationController.presentingViewController &&
      !_navigationController.beingPresented) {
    [_mediator logExitReason:kCouldNotPresent];
    [_mediator deferPasskeyRequestToRenderer];
    [self dismissCredentialSuggestions];
  }
}

// Dismisses the credential suggestions bottom sheet.
- (void)dismissCredentialSuggestions {
  if (self.delegate) {
    [self.delegate credentialSuggestionBottomSheetCoordinatorDidDismiss:self];
    return;
  }
  id<CredentialBottomSheetCommands> credentialBottomSheetHandler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(),
                         CredentialBottomSheetCommands);
  [credentialBottomSheetHandler dismissCredentialBottomSheet];
}

@end
