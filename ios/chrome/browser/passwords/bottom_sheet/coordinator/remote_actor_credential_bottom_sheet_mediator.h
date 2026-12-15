// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_PASSWORDS_BOTTOM_SHEET_COORDINATOR_REMOTE_ACTOR_CREDENTIAL_BOTTOM_SHEET_MEDIATOR_H_
#define IOS_CHROME_BROWSER_PASSWORDS_BOTTOM_SHEET_COORDINATOR_REMOTE_ACTOR_CREDENTIAL_BOTTOM_SHEET_MEDIATOR_H_

#import <Foundation/Foundation.h>

#import "base/time/time.h"
#import "ios/chrome/browser/passwords/bottom_sheet/ui/remote_actor_credential_bottom_sheet_mutator.h"

class DeviceAuthenticatorProxy;
class FaviconLoader;
class PrefService;
@class RemoteActorCredentialBottomSheetMediator;
@protocol ReauthenticationProtocol;
@protocol RemoteActorCredentialBottomSheetConsumer;

namespace password_manager {
class PasswordStoreInterface;
enum class RemoteActorCredentialSharingResult;
class RemoteActorCredentialSharingService;
}  // namespace password_manager

namespace remote_actor::proto {
class RemoteActorPasswordUploadRequest;
}  // namespace remote_actor::proto

namespace signin {
class IdentityManager;
}  // namespace signin

namespace syncer {
class SyncService;
}  // namespace syncer

// Delegate protocol for `RemoteActorCredentialBottomSheetMediator` to
// communicate the progress of the sharing flow back to the coordinator.
@protocol RemoteActorCredentialBottomSheetMediatorDelegate <NSObject>

// Called when the sharing flow finished with `result`.
- (void)mediator:(RemoteActorCredentialBottomSheetMediator*)mediator
    didFinishWithResult:
        (password_manager::RemoteActorCredentialSharingResult)result;

@end

// Mediator for the remote actor credential bottom sheet. Drives either the
// `RemoteActorCredentialSharingController` flow (which retrieves saved
// credentials, lets the user pick one, and shares the chosen credential using
// `reauthModule` and `deviceAuthenticatorProxy` for device reauthentication) or
// the `RemoteActorCredentialSavingController` flow (which directly saves and
// shares the credential provided in `request` using `prefService` without
// prompting for selection).
@interface RemoteActorCredentialBottomSheetMediator
    : NSObject <RemoteActorCredentialBottomSheetMutator>

// Consumer of the mediator.
@property(nonatomic, weak) id<RemoteActorCredentialBottomSheetConsumer>
    consumer;

// Delegate handling the flow progress.
@property(nonatomic, weak) id<RemoteActorCredentialBottomSheetMediatorDelegate>
    delegate;

// Initializes the mediator for the remote actor `request`. `identityManager`,
// `syncService`, `profilePasswordStore`, `accountPasswordStore`, and
// `sharingService` are passed to `RemoteActorCredentialSharingController` or
// `RemoteActorCredentialSavingController`; `reauthModule` and
// `deviceAuthenticatorProxy` are used for device reauthentication before
// sharing, and `prefService` is passed to
// `RemoteActorCredentialSavingController` to check password-saving policy.
// `identityManager`, `syncService`, `sharingService`, and `prefService` may be
// null when unavailable; `reauthModule`, `deviceAuthenticatorProxy`, and the
// store matching the user's sync state must be non-null. `faviconLoader` is
// used to load the favicon of the requested domain.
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
                             request NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

// Starts the sharing flow by retrieving the credentials for the domain, or by
// saving and sharing the credential provided in `request` when present. The
// delegate is notified when the flow finished.
- (void)start;

// Disconnects the mediator and cleans up dependencies. Must be called before
// deallocation.
- (void)disconnect;

// Overrides the `delay` after which the confirmation is dismissed if the
// VoiceOver announcement does not finish first. Defaults to
// `kConfirmationDismissDelay`, or `kConfirmationDismissDelayIfVoiceOverRunning`
// when VoiceOver is running.
- (void)setConfirmationFallbackDelayForTesting:(base::TimeDelta)delay;

@end

#endif  // IOS_CHROME_BROWSER_PASSWORDS_BOTTOM_SHEET_COORDINATOR_REMOTE_ACTOR_CREDENTIAL_BOTTOM_SHEET_MEDIATOR_H_
