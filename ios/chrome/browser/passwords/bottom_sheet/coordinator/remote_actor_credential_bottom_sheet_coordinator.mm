// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/bottom_sheet/coordinator/remote_actor_credential_bottom_sheet_coordinator.h"

#import <optional>
#import <utility>

#import "base/check.h"
#import "base/memory/scoped_refptr.h"
#import "components/device_reauth/device_authenticator_common.h"
#import "components/password_manager/core/browser/password_store/password_store_interface.h"
#import "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/device_reauth/model/ios_device_authenticator_factory.h"
#import "ios/chrome/browser/device_reauth/model/reauthentication_service.h"
#import "ios/chrome/browser/device_reauth/model/reauthentication_service_factory.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_favicon_loader_factory.h"
#import "ios/chrome/browser/passwords/bottom_sheet/coordinator/remote_actor_credential_bottom_sheet_mediator.h"
#import "ios/chrome/browser/passwords/bottom_sheet/ui/remote_actor_credential_bottom_sheet_view_controller.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_account_password_store_factory.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_profile_password_store_factory.h"
#import "ios/chrome/browser/passwords/model/remote_actor/ios_chrome_remote_actor_credential_sharing_service_factory.h"
#import "ios/chrome/browser/passwords/model/remote_actor/proto/remote_actor_password_upload_request.pb.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/common/ui/reauthentication/reauthentication_protocol.h"

@interface RemoteActorCredentialBottomSheetCoordinator () <
    RemoteActorCredentialBottomSheetMediatorDelegate>
@end

@implementation RemoteActorCredentialBottomSheetCoordinator {
  // Remote actor request forwarded to the mediator on start. Reset after being
  // moved so it is not left in a moved-from state.
  std::optional<remote_actor::proto::RemoteActorPasswordUploadRequest> _request;

  // Completion block called with the result of the flow.
  RemoteActorCredentialBottomSheetCompletion _completion;

  // Mediator for the remote actor credential bottom sheet.
  RemoteActorCredentialBottomSheetMediator* _mediator;

  // View controller for the remote actor credential bottom sheet.
  RemoteActorCredentialBottomSheetViewController* _viewController;
}

- (instancetype)
    initWithBaseViewController:(UIViewController*)viewController
                       browser:(Browser*)browser
                       request:(remote_actor::proto::
                                    RemoteActorPasswordUploadRequest)request
                    completion:
                        (RemoteActorCredentialBottomSheetCompletion)completion {
  CHECK(completion);
  self = [super initWithBaseViewController:viewController browser:browser];
  if (self) {
    _request = std::move(request);
    _completion = [completion copy];
  }
  return self;
}

#pragma mark - ChromeCoordinator

- (void)start {
  CHECK(_request);
  ProfileIOS* profile = self.profile;
  CHECK(profile);

  FaviconLoader* faviconLoader =
      IOSChromeFaviconLoaderFactory::GetForProfile(profile);
  CHECK(faviconLoader);

  signin::IdentityManager* identityManager =
      IdentityManagerFactory::GetForProfile(profile);
  syncer::SyncService* syncService = SyncServiceFactory::GetForProfile(profile);
  scoped_refptr<password_manager::PasswordStoreInterface> profilePasswordStore =
      IOSChromeProfilePasswordStoreFactory::GetForProfile(
          profile, ServiceAccessType::EXPLICIT_ACCESS);
  scoped_refptr<password_manager::PasswordStoreInterface> accountPasswordStore =
      IOSChromeAccountPasswordStoreFactory::GetForProfile(
          profile, ServiceAccessType::EXPLICIT_ACCESS);
  password_manager::RemoteActorCredentialSharingService* sharingService =
      IOSChromeRemoteActorCredentialSharingServiceFactory::GetForProfile(
          profile);
  id<ReauthenticationProtocol> reauthModule =
      ReauthenticationServiceFactory::GetForProfile(profile)->GetReauthModule();
  DeviceAuthenticatorProxy* deviceAuthenticatorProxy =
      DeviceAuthenticatorProxyFactory::GetForProfile(profile);

  const bool hasProvidedCredential = _request->has_new_credential_options();
  _mediator = [[RemoteActorCredentialBottomSheetMediator alloc]
       initWithIdentityManager:identityManager
                   syncService:syncService
          profilePasswordStore:profilePasswordStore.get()
          accountPasswordStore:accountPasswordStore.get()
                sharingService:sharingService
                  reauthModule:reauthModule
      deviceAuthenticatorProxy:deviceAuthenticatorProxy
                   prefService:profile->GetPrefs()
                 faviconLoader:faviconLoader
                       request:std::move(*_request)];
  _request.reset();
  _mediator.delegate = self;
  [_mediator start];

  // When `hasProvidedCredential` is `true`, no bottom sheet UI is presented;
  // `[_mediator start]` immediately saves and shares the credential and
  // notifies `mediator:didFinishWithResult:` on completion.
  if (!hasProvidedCredential) {
    _viewController =
        [[RemoteActorCredentialBottomSheetViewController alloc] init];
    _viewController.mutator = _mediator;
    _viewController.sceneHandler =
        HandlerForProtocol(self.browser->GetCommandDispatcher(), SceneCommands);
    _mediator.consumer = _viewController;
    [self.baseViewController presentViewController:_viewController
                                          animated:YES
                                        completion:nil];
  }
}

- (void)stop {
  _viewController.mutator = nil;
  _viewController.sceneHandler = nil;
  _mediator.consumer = nil;
  [_viewController.presentingViewController dismissViewControllerAnimated:YES
                                                               completion:nil];
  _viewController = nil;

  [_mediator disconnect];
  _mediator = nil;

  // Ensure the caller is always notified, even if the flow is torn down
  // before it finished.
  [self runCompletionWithResult:password_manager::
                                    RemoteActorCredentialSharingResult::
                                        kUserCancelledDialog];

  [super stop];
}

#pragma mark - RemoteActorCredentialBottomSheetMediatorDelegate

- (void)mediator:(RemoteActorCredentialBottomSheetMediator*)mediator
    didFinishWithResult:
        (password_manager::RemoteActorCredentialSharingResult)result {
  // The owner is responsible for stopping the coordinator once notified.
  [self runCompletionWithResult:result];
}

#pragma mark - Private

// Runs `_completion` with `result` if it hasn't already been run.
- (void)runCompletionWithResult:
    (password_manager::RemoteActorCredentialSharingResult)result {
  if (!_completion) {
    return;
  }
  RemoteActorCredentialBottomSheetCompletion completion = _completion;
  _completion = nil;
  completion(result);
}

@end
