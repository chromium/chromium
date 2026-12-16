// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTHENTICATION_TEST_SIGNIN_EARL_GREY_APP_INTERFACE_H_
#define IOS_CHROME_BROWSER_AUTHENTICATION_TEST_SIGNIN_EARL_GREY_APP_INTERFACE_H_

#import <UIKit/UIKit.h>

#import "components/policy/core/browser/signin/profile_separation_policies.h"

@class FakeSystemIdentity;
@protocol GREYMatcher;

namespace syncer {
enum class UserSelectableType;
}

// SigninEarlGreyAppInterface contains the app-side implementation for
// helpers that primarily work via direct model access. These helpers are
// compiled into the app binary and can be called from either app or test code.
@interface SigninEarlGreyAppInterface : NSObject

// Adds `fakeIdentity` to the fake identity service with capabilities set or
// unset according to `usingUnknownCapabilities`. Does nothing if the fake
// identity is already added.
+ (void)addFakeIdentity:(FakeSystemIdentity*)fakeIdentity
    withUnknownCapabilities:(BOOL)usingUnknownCapabilities;

// Adds `fakeIdentity` and sets the `capabilities` before firing the list
// changed notification.
+ (void)addFakeIdentity:(FakeSystemIdentity*)fakeIdentity
       withCapabilities:(NSDictionary<NSString*, NSNumber*>*)capabilities;

// Updates the `capabilities` of an already added `fakeIdentity`, and makes them
// visible to the browser, simulating a capabilities fetch.
+ (void)setCapabilities:(NSDictionary<NSString*, NSNumber*>*)capabilities
            forIdentity:(FakeSystemIdentity*)fakeIdentity;

// Adds `fakeIdentity` to the fake system identity interaction manager, with
// capabilities set or unset according to `usingUnknownCapabilities`. This is
// used to simulate adding the `fakeIdentity` through the fake SSO Auth flow
// done by `FakeSystemIdentityInteractionManager`. See
// `kFakeAuthAddAccountButtonIdentifier` to trigger the add account flow.
+ (void)addFakeIdentityForSSOAuthAddAccountFlow:
            (FakeSystemIdentity*)fakeIdentity
                        withUnknownCapabilities:(BOOL)usingUnknownCapabilities;

// Removes `fakeIdentity` from the fake chrome identity service asynchronously
// to simulate identity removal from the device.
+ (void)forgetFakeIdentity:(FakeSystemIdentity*)fakeIdentity;

// Returns YES if `fakeIdentity` was added to the fake identity service.
+ (BOOL)isIdentityAdded:(FakeSystemIdentity*)fakeIdentity;

// Simulates a persistent authentication error for an account with
// `accountGaiaId`.
+ (void)setPersistentAuthErrorForAccount:(NSString*)accountGaiaId;

// Returns the gaia ID of the primary account.
// If there is no primary account returns an empty string.
+ (NSString*)primaryAccountGaiaIDString;

// Returns the email of the primary account.
// If there is no signed-in account returns an empty string.
+ (NSString*)primaryAccountEmail;

// Checks that no identity is signed in.
+ (BOOL)isSignedOut;

// Signs out the current user.
+ (void)signOut;

// Signs in with the fake `identity`.
// Adds the fake-identity to the identity manager if necessary.
// Call `[SigninEarlGrey signinWithFakeIdentity:identity]` instead.
// `identity` is added if it was not added yet.
+ (void)signinWithFakeIdentity:(FakeSystemIdentity*)identity;

// Signs in with the fake managed `identity`.
// Adds the fake-identity to the identity manager if necessary.
// Converts the personal profile into a managed one.
// Call `[SigninEarlGrey
// signinWithFakeManagedIdentityInPersonalProfile:identity]` instead.
// `identity` is added if it was not added yet.
+ (void)signinWithFakeManagedIdentityInPersonalProfile:
    (FakeSystemIdentity*)identity;

// Triggers the reauth dialog with `identity`. This is done by sending
// ShowSigninCommand to SceneController, without any UI interaction to open the
// dialog.
// TODO(crbug.com/40916763): To be consistent, this method should be renamed to
// `triggerSigninAndSyncReauthWithFakeIdentity:`.
+ (void)triggerReauthDialogWithFakeIdentity:(FakeSystemIdentity*)identity;

// Triggers the web sign-in consistency dialog. This is done by calling
// directly the current SceneController with `url` that triggered the dialog.
// `prefilledEmail` optionally specifies the email of the account to pre-select.
+ (void)triggerConsistencyPromoSigninDialogWithURL:(NSURL*)url
                                    prefilledEmail:(NSString*)prefilledEmail;

// Triggers the manage accounts dialog directly from the current scene (as when
// triggered from a web page).
+ (void)triggerManageAccountsDialog;

// Sets whether the sync data `type` is `enabled`.
+ (void)setSelectedType:(syncer::UserSelectableType)type enabled:(BOOL)enabled;

// Returns if the data `type` is enabled for the sync service.
+ (BOOL)isSelectedTypeEnabled:(syncer::UserSelectableType)type;

// Sets a global flag to return fake default responses for all profile
// separation policy fetch requests (unless a specific response is set for the
// next request, see `setPolicyResponseForNextProfileSeparationPolicyRequest:`).
// If a test sets this (typically in `setUpForTestCase`), it must also unset it
// again (in `tearDown`).
+ (void)setUseFakeResponsesForProfileSeparationPolicyRequests;

// Clears the global flag to return fake default responses for profile
// separation policy fetch requests.
+ (void)clearUseFakeResponsesForProfileSeparationPolicyRequests;

// Stores a policy that will be returned for the next fetch profile separation
// policy request using `profileSeparationDataMigrationSettings`.
+ (void)setPolicyResponseForNextProfileSeparationPolicyRequest:
    (policy::ProfileSeparationDataMigrationSettings)
        profileSeparationDataMigrationSettings;

// Triggers a persistent MDM error for `fakeIdentity`, setting actionable status
// to `userActionable`.
+ (void)setMDMErrorForIdentity:(FakeSystemIdentity*)fakeIdentity
                userActionable:(BOOL)userActionable;

// Clears the persistent MDM error for `fakeIdentity`.
+ (void)clearMDMErrorForIdentity:(FakeSystemIdentity*)fakeIdentity;

// Resets the recorded MDM notification display status in
// `FakeSystemIdentityManager`.
+ (void)resetMDMNotificationDisplayed;

// Returns YES if `DisplayMDMNotification()` was called on
// `FakeSystemIdentityManager`.
+ (BOOL)wasMDMNotificationDisplayed;

// Sets the preferred account in `TestAccountPreviewDataService` when offering
// signed-out users to sign in. If `fakeIdentity` is nil, clears the preferred
// account.
+ (void)setPreferredAccountForSignin:(FakeSystemIdentity*)fakeIdentity;

@end

#endif  // IOS_CHROME_BROWSER_AUTHENTICATION_TEST_SIGNIN_EARL_GREY_APP_INTERFACE_H_
