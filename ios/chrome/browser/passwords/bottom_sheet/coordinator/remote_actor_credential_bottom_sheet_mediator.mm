// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/bottom_sheet/coordinator/remote_actor_credential_bottom_sheet_mediator.h"

#import <memory>
#import <optional>
#import <utility>
#import <vector>

#import "base/check.h"
#import "base/check_op.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/memory/raw_ptr.h"
#import "base/notreached.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/timer/timer.h"
#import "base/types/expected.h"
#import "components/autofill/core/browser/suggestions/suggestion.h"
#import "components/autofill/core/browser/suggestions/suggestion_type.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "components/device_reauth/device_authenticator.h"
#import "components/password_manager/core/browser/password_form.h"
#import "components/password_manager/core/browser/password_string.h"
#import "components/password_manager/core/browser/password_ui_utils.h"
#import "components/password_manager/core/browser/remote_actor/remote_actor_config.h"
#import "components/password_manager/core/browser/remote_actor/remote_actor_credential_saving_controller.h"
#import "components/password_manager/core/browser/remote_actor/remote_actor_credential_saving_result.h"
#import "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_controller.h"
#import "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"
#import "components/password_manager/core/browser/remote_actor/remote_actor_utils.h"
#import "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#import "components/password_manager/core/common/remote_actor/remote_actor_features.h"
#import "components/password_manager/ios/features.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/favicon/model/favicon_loader.h"
#import "ios/chrome/browser/passwords/bottom_sheet/ui/remote_actor_credential_bottom_sheet_consumer.h"
#import "ios/chrome/browser/passwords/model/password_manager_reauth_util.h"
#import "ios/chrome/browser/passwords/model/remote_actor/proto/remote_actor_password_upload_request.pb.h"
#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_credential_sharing_delegate_bridge.h"
#import "ios/chrome/browser/passwords/password_suggestion/ui/password_suggestion_utils.h"
#import "ios/chrome/browser/shared/ui/util/accessibility_util.h"
#import "ios/chrome/common/ui/favicon/favicon_constants.h"
#import "ios/chrome/common/ui/reauthentication/reauthentication_protocol.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {

using password_manager::RemoteActorCredentialSavingResult;
using password_manager::RemoteActorCredentialSharingResult;

// TODO(crbug.com/577146791): Remove this conversion once saving and sharing
// result handling are separated (or reported via a flow-level outcome enum).
//
// Maps a `RemoteActorCredentialSavingResult` to the corresponding
// `RemoteActorCredentialSharingResult` reported by
// `mediator:didFinishWithResult:`.
RemoteActorCredentialSharingResult ToSharingResult(
    RemoteActorCredentialSavingResult result) {
  switch (result) {
    case RemoteActorCredentialSavingResult::kSuccess:
      return RemoteActorCredentialSharingResult::kSuccess;
    case RemoteActorCredentialSavingResult::kUserIdentityOrSyncStateInvalid:
      return RemoteActorCredentialSharingResult::
          kUserIdentityOrSyncStateInvalid;
    case RemoteActorCredentialSavingResult::kNoSyncOrAccountStorage:
      return RemoteActorCredentialSharingResult::kNoSyncOrAccountStorage;
    case RemoteActorCredentialSavingResult::kBlockedByPolicy:
      return RemoteActorCredentialSharingResult::kBlockedByPolicy;
    case RemoteActorCredentialSavingResult::kSharingServiceUnavailable:
      return RemoteActorCredentialSharingResult::kSharingServiceUnavailable;
    case RemoteActorCredentialSavingResult::kSharingFailed:
      return RemoteActorCredentialSharingResult::kSharingFailed;
    case RemoteActorCredentialSavingResult::kCancelled:
      return RemoteActorCredentialSharingResult::kUserCancelledDialog;
    case RemoteActorCredentialSavingResult::kOtherError:
    case RemoteActorCredentialSavingResult::kCredentialAlreadyExists:
      // Mapped to `kOtherError` until saving results are reported separately.
      return RemoteActorCredentialSharingResult::kOtherError;
  }
  NOTREACHED();
}

}  // namespace

@interface RemoteActorCredentialBottomSheetMediator () <
    RemoteActorCredentialSharingDelegate>
@end

@implementation RemoteActorCredentialBottomSheetMediator {
  // Dependencies of the sharing controller.
  raw_ptr<signin::IdentityManager> _identityManager;
  raw_ptr<syncer::SyncService> _syncService;
  raw_ptr<password_manager::PasswordStoreInterface> _profilePasswordStore;
  raw_ptr<password_manager::PasswordStoreInterface> _accountPasswordStore;
  raw_ptr<password_manager::RemoteActorCredentialSharingService>
      _sharingService;

  // Module and proxy used for device reauthentication.
  id<ReauthenticationProtocol> _reauthModule;
  raw_ptr<DeviceAuthenticatorProxy> _deviceAuthenticatorProxy;

  // Pref service used by the saving controller for enterprise policy checks.
  raw_ptr<const PrefService> _prefService;

  // C++ bridge implementing the sharing controller's `Delegate` interface.
  std::unique_ptr<RemoteActorCredentialSharingDelegateBridge> _delegateBridge;

  // Controller coordinating the sharing flow with password stores and backend.
  std::unique_ptr<password_manager::RemoteActorCredentialSharingController>
      _controller;

  // Controller coordinating saving and sharing a provided credential.
  std::unique_ptr<password_manager::RemoteActorCredentialSavingController>
      _savingController;

  // Pending callback to return the chosen credential or error to the
  // controller.
  RemoteActorCredentialSelectionCallback _credentialSelectedCallback;

  // Stored password forms matching `_origin`.
  std::vector<std::unique_ptr<password_manager::PasswordForm>> _credentials;

  // Origin for which credentials are being selected.
  url::Origin _origin;

  // `FaviconLoader` used to load the favicon.
  raw_ptr<FaviconLoader> _faviconLoader;

  // Remote actor request forwarded to the sharing controller on start.
  remote_actor::proto::RemoteActorPasswordUploadRequest _request;

  // Whether `_request` provides a credential to save and share directly,
  // without presenting the bottom sheet.
  BOOL _hasProvidedCredential;

  // Whether the controller found no saved passwords for the request. The
  // result is held back until the user leaves the bottom sheet.
  BOOL _noPasswordsFound;

  // Whether a credential is currently being shared with the remote actor.
  BOOL _isLoading;

  // Whether the credential is being auto-shared using prior user consent.
  BOOL _isAutoSharing;

  // Timer delaying the end of a successful flow so the confirmation checkmark
  // is visible before the bottom sheet is dismissed.
  base::OneShotTimer _confirmationTimer;

  // Overrides `GetConfirmationDismissDelay()` in tests.
  std::optional<base::TimeDelta> _confirmationFallbackDelayForTesting;
}

- (instancetype)
     initWithIdentityManager:(signin::IdentityManager*)identityManager
                 syncService:(syncer::SyncService*)syncService
        profilePasswordStore:
            (password_manager::PasswordStoreInterface*)profilePasswordStore
        accountPasswordStore:
            (password_manager::PasswordStoreInterface*)accountPasswordStore
              sharingService:
                  (password_manager::RemoteActorCredentialSharingService*)
                      sharingService
                reauthModule:(id<ReauthenticationProtocol>)reauthModule
    deviceAuthenticatorProxy:(DeviceAuthenticatorProxy*)deviceAuthenticatorProxy
                 prefService:(PrefService*)prefService
               faviconLoader:(FaviconLoader*)faviconLoader
                     request:
                         (remote_actor::proto::RemoteActorPasswordUploadRequest)
                             request {
  CHECK(reauthModule);
  CHECK(deviceAuthenticatorProxy);
  self = [super init];
  if (self) {
    _identityManager = identityManager;
    _syncService = syncService;
    _profilePasswordStore = profilePasswordStore;
    _accountPasswordStore = accountPasswordStore;
    _sharingService = sharingService;
    _reauthModule = reauthModule;
    _deviceAuthenticatorProxy = deviceAuthenticatorProxy;
    _prefService = prefService;
    _faviconLoader = faviconLoader;
    _request = std::move(request);
    _hasProvidedCredential = _request.has_new_credential_options();
  }
  return self;
}

- (void)start {
  CHECK(!_controller);
  CHECK(!_savingController);

  password_manager::RemoteActorConfig actorConfig =
      password_manager::GetRemoteActorConfig(
          password_manager::RemoteActorType::kGemini);
  __weak __typeof(self) weakSelf = self;

  if (_hasProvidedCredential) {
    _savingController = std::make_unique<
        password_manager::RemoteActorCredentialSavingController>(
        _identityManager, _syncService, _profilePasswordStore,
        _accountPasswordStore, _sharingService, _prefService);
    _savingController->SetActorParameters(actorConfig.actor_type,
                                          actorConfig.oauth_client_id,
                                          actorConfig.task_namespace_id);

    const remote_actor::proto::RemoteActorPasswordNewCredentialOptions&
        newCredentialOptions = _request.new_credential_options();
    password_manager::RemoteActorCredentialSavingController::
        NewCredentialParameters params;
    params.gaia_id = _request.gaia_id();
    params.domain_or_origin = _request.domain();
    params.task_id = _request.task_id();
    params.username = base::UTF8ToUTF16(newCredentialOptions.username());
    params.password = password_manager::PasswordString(
        base::UTF8ToUTF16(newCredentialOptions.password()));
    params.save_to_gpm = true;
    params.save_to_passbox = password_manager::features::
        RemoteActorCredentialSharingUploadNewCredentialEnabled();

    _savingController->Start(
        std::move(params),
        base::BindOnce(^(RemoteActorCredentialSavingResult result) {
          [weakSelf handleSharingResult:ToSharingResult(result)];
        }));
    // The controller keeps its own copy, so the plaintext password isn't kept
    // for the rest of the flow.
    _request.clear_new_credential_options();
    return;
  }

  _delegateBridge =
      std::make_unique<RemoteActorCredentialSharingDelegateBridge>(self);
  _controller = std::make_unique<
      password_manager::RemoteActorCredentialSharingController>(
      _identityManager, _syncService, _profilePasswordStore,
      _accountPasswordStore, _sharingService, _delegateBridge.get());
  _controller->SetActorParameters(actorConfig.actor_type,
                                  actorConfig.oauth_client_id,
                                  actorConfig.task_namespace_id);

  if (_request.has_existing_credential_options() &&
      _request.existing_credential_options().user_has_already_consented()) {
    _controller->SetUserHasAlreadyConsented(true);
  }

  _controller->Start(
      _request.gaia_id(), _request.domain(), _request.task_id(),
      base::BindOnce(^(RemoteActorCredentialSharingResult result) {
        [weakSelf handleSharingResult:result];
      }));
}

- (void)disconnect {
  if (_confirmationTimer.IsRunning()) {
    [self finishWithSuccess];
  }

  if (_credentialSelectedCallback) {
    std::move(_credentialSelectedCallback)
        .Run(base::unexpected(
            RemoteActorCredentialSharingResult::kUserCancelledDialog));
  }

  if (_savingController) {
    _savingController->Cancel();
    _savingController.reset();
  }
  if (_controller) {
    _controller->Cancel();
    _controller.reset();
  }
  _delegateBridge.reset();
  _identityManager = nullptr;
  _syncService = nullptr;
  _profilePasswordStore = nullptr;
  _accountPasswordStore = nullptr;
  _sharingService = nullptr;
  _reauthModule = nil;
  _deviceAuthenticatorProxy = nullptr;
  _prefService = nullptr;
  _consumer = nil;
  _delegate = nil;
  _faviconLoader = nullptr;
  _credentials.clear();
  _origin = url::Origin();
  _request.Clear();
  _isLoading = NO;
  _isAutoSharing = NO;
}

#pragma mark - Properties

- (void)setConsumer:(id<RemoteActorCredentialBottomSheetConsumer>)consumer {
  if (_consumer == consumer) {
    return;
  }
  _consumer = consumer;
  [_consumer setDomain:[self shownDomain]];
  [self pushStateToConsumer];
}

#pragma mark - RemoteActorCredentialSharingDelegate

- (void)
    showCredentialSelectionWithCredentials:
        (std::vector<std::unique_ptr<password_manager::PasswordForm>>)
            credentials
                                    origin:(const url::Origin&)origin
                                  callback:
                                      (RemoteActorCredentialSelectionCallback)
                                          callback {
  // The controller resolves the flow itself when no credentials are found.
  CHECK(!credentials.empty());
  _origin = origin;
  _credentialSelectedCallback = std::move(callback);
  _credentials = std::move(credentials);
  [self pushStateToConsumer];
}

- (void)didStartAutoSharingCredential:
            (const password_manager::PasswordForm&)credential
                               origin:(const url::Origin&)origin {
  _origin = origin;
  _credentials.clear();
  _credentials.push_back(
      std::make_unique<password_manager::PasswordForm>(credential));
  _isLoading = YES;
  _isAutoSharing = YES;
  [self pushStateToConsumer];
}

- (void)checkIfReauthBeforeFillingRequiredWithCallback:
    (RemoteActorReauthRequiredCallback)callback {
  CheckIfPasswordManagerReauthBeforeFillingRequired(
      _reauthModule, _deviceAuthenticatorProxy, std::move(callback));
}

- (std::unique_ptr<device_reauth::DeviceAuthenticator>)deviceAuthenticator {
  return CreatePasswordManagerDeviceAuthenticator(_reauthModule,
                                                  _deviceAuthenticatorProxy);
}

#pragma mark - RemoteActorCredentialBottomSheetMutator

- (void)didSelectCredentialAtIndex:(NSInteger)index {
  if (!_credentialSelectedCallback) {
    return;
  }
  CHECK_GE(index, 0);
  CHECK_LT(static_cast<size_t>(index), _credentials.size());
  _isLoading = YES;
  [_consumer setLoading:YES];
  std::move(_credentialSelectedCallback).Run(*_credentials[index]);
}

- (void)didCancel {
  if (_credentialSelectedCallback) {
    // The controller reports the final result through `handleSharingResult:`.
    std::move(_credentialSelectedCallback)
        .Run(base::unexpected(
            RemoteActorCredentialSharingResult::kUserCancelledDialog));
    return;
  }
  if (_savingController) {
    _savingController->Cancel();
  }
  if (_controller) {
    _controller->Cancel();
  }
  // Dismissing the sheet while the confirmation is shown is reported as a
  // cancellation.
  _confirmationTimer.Stop();
  // Leaving the no saved passwords sheet reports why the flow couldn't
  // continue rather than a user cancellation.
  RemoteActorCredentialSharingResult result =
      _noPasswordsFound
          ? RemoteActorCredentialSharingResult::kNoPasswordsFound
          : RemoteActorCredentialSharingResult::kUserCancelledDialog;
  [self.delegate mediator:self didFinishWithResult:result];
}

- (void)didFinishConfirmationAnnouncement {
  if (_confirmationTimer.IsRunning()) {
    [self finishWithSuccess];
  }
}

#pragma mark - Testing

- (void)setConfirmationFallbackDelayForTesting:(base::TimeDelta)delay {
  _confirmationFallbackDelayForTesting = delay;
}

#pragma mark - Private

// Returns the requested domain formatted for display, or an empty string if the
// request does not hold a valid origin (the controller then rejects the
// request). `GetShownOrigin()` is needed to handle look-alike domains.
- (NSString*)shownDomain {
  std::optional<url::Origin> origin =
      password_manager::GetOriginFromDomainOrOrigin(_request.domain());
  if (!origin) {
    return @"";
  }
  return base::SysUTF8ToNSString(password_manager::GetShownOrigin(*origin));
}

// Pushes the suggestions and favicon to `_consumer`. The consumer may be set
// before the credentials arrive asynchronously, so this is a no-op until both
// are available.
- (void)pushStateToConsumer {
  if (!_consumer || _credentials.empty()) {
    return;
  }
  NSMutableArray<FormSuggestion*>* suggestions =
      [NSMutableArray arrayWithCapacity:_credentials.size()];
  for (const auto& credential : _credentials) {
    [suggestions
        addObject:
            [FormSuggestion
                suggestionWithValue:base::SysUTF16ToNSString(
                                        credential->username_value)
                 displayDescription:nil
                               icon:nil
                               type:autofill::SuggestionType::kPasswordEntry
                            payload:autofill::Suggestion::Payload()
                     requiresReauth:YES]];
  }
  [_consumer setSuggestions:suggestions];
  [self fetchFavicon];
  if (_isAutoSharing) {
    [_consumer showAutoSharingState];
  }
  if (_isLoading) {
    [_consumer setLoading:YES];
  }
}

// Handles the final sharing `result` from the controller.
- (void)handleSharingResult:(RemoteActorCredentialSharingResult)result {
  _isLoading = NO;
  // Keeps the sheet open so the user learns why the remote actor can't sign
  // in, until they go back to it. Nothing was shared, so there is no loading
  // state to end.
  if (result == RemoteActorCredentialSharingResult::kNoPasswordsFound &&
      password_manager::features::
          IsRemoteActorCredentialSharingNoPasswordsUIEnabled()) {
    _noPasswordsFound = YES;
    [_consumer showNoSavedPasswords];
    return;
  }
  // The checkmark replaces the spinner, which also ends the loading state.
  if (result == RemoteActorCredentialSharingResult::kSuccess) {
    if (_hasProvidedCredential) {
      // No bottom sheet UI is presented when sharing a provided credential, so
      // finish immediately without waiting for the confirmation checkmark.
      [self finishWithSuccess];
    } else {
      [self showConfirmation];
    }
    return;
  }
  [_consumer setLoading:NO];
  [self.delegate mediator:self didFinishWithResult:result];
}

// Shows the success checkmark and finishes the flow once VoiceOver finishes its
// announcement, or after a delay (used as a fallback when VoiceOver is
// running).
- (void)showConfirmation {
  // `_confirmationTimer` must be running before
  // `[_consumer showConfirmationState]` posts the accessibility announcement,
  // because `didFinishConfirmationAnnouncement` checks
  // `_confirmationTimer.IsRunning()` and would otherwise ignore an immediate
  // completion callback.
  __weak __typeof(self) weakSelf = self;
  _confirmationTimer.Start(FROM_HERE,
                           _confirmationFallbackDelayForTesting.value_or(
                               GetConfirmationDismissDelay()),
                           base::BindOnce(^{
                             [weakSelf finishWithSuccess];
                           }));

  [_consumer showConfirmationState];
}

// Notifies the delegate that the credential was shared successfully.
- (void)finishWithSuccess {
  _confirmationTimer.Stop();
  [self.delegate mediator:self
      didFinishWithResult:RemoteActorCredentialSharingResult::kSuccess];
}

// Fetches the favicon for `_origin` and forwards the attributes to the
// consumer.
- (void)fetchFavicon {
  GURL faviconURL = _origin.GetURL();
  if (!_faviconLoader || !faviconURL.is_valid()) {
    [_consumer setFaviconAttributes:GetDefaultGlobeFaviconAttributes()];
    return;
  }

  __weak id<RemoteActorCredentialBottomSheetConsumer> weakConsumer = _consumer;
  _faviconLoader->FaviconForPageUrl(
      faviconURL, kDesiredMediumFaviconSizePt, kMinFaviconSizePt,
      /*fallback_to_google_server=*/false,
      ^(FaviconAttributes* attributes, bool cached) {
        [weakConsumer setFaviconAttributes:attributes];
      });
}

@end
