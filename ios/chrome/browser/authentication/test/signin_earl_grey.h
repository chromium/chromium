// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTHENTICATION_TEST_SIGNIN_EARL_GREY_H_
#define IOS_CHROME_BROWSER_AUTHENTICATION_TEST_SIGNIN_EARL_GREY_H_

#import <Foundation/Foundation.h>

#import "base/containers/flat_set.h"
#import "components/policy/core/browser/signin/profile_separation_policies.h"
#import "components/sync/base/user_selectable_type.h"
#import "google_apis/gaia/core_account_id.h"
#import "ios/testing/earl_grey/base_eg_test_helper_impl.h"

@class ExpectedSigninHistograms;

@class FakeSystemIdentity;
class GaiaId;
@protocol GREYMatcher;
class GURL;

#define SigninEarlGrey \
  [SigninEarlGreyImpl invokedFromFile:@"" __FILE__ lineNumber:__LINE__]

// Methods used for the EarlGrey tests.
// TODO(crbug.com/41465348): Consider moving these into ChromeEarlGrey.
@interface SigninEarlGreyImpl : BaseEGTestHelperImpl

#pragma mark - Fake Identities and Capabilities

// Adds `fakeIdentity` via `-[SigninEarlGreyImpl addFakeIdentity:fakeIdentity
// withUnknownCapabilities:NO]`.
- (void)addFakeIdentity:(FakeSystemIdentity*)fakeIdentity;

// Adds `fakeIdentity` to the fake identity service with capabilities set or
// unset according to `usingUnknownCapabilities`. Does nothing if the identity
// is already added.
- (void)addFakeIdentity:(FakeSystemIdentity*)fakeIdentity
    withUnknownCapabilities:(BOOL)usingUnknownCapabilities;

// Adds `fakeIdentity` and sets the `capabilities` before firing the list
// changed notification.
- (void)addFakeIdentity:(FakeSystemIdentity*)fakeIdentity
       withCapabilities:(NSDictionary<NSString*, NSNumber*>*)capabilities;

// Updates the `capabilities` of an already added `fakeIdentity`, and makes them
// visible to the browser, simulating a capabilities fetch.
- (void)setCapabilities:(NSDictionary<NSString*, NSNumber*>*)capabilities
            forIdentity:(FakeSystemIdentity*)fakeIdentity;

// Adds `fakeIdentity` via `-[SigninEarlGreyImpl
// addFakeIdentityForSSOAuthAddAccountFlow:fakeIdentity
// withUnknownCapabilities:NO]`.
- (void)addFakeIdentityForSSOAuthAddAccountFlow:
    (FakeSystemIdentity*)fakeIdentity;

// Adds `fakeIdentity` to the fake system identity interaction manager with
// capabilities set or unset according to `usingUnknownCapabilities`. This is
// used to simulate adding the `fakeIdentity` through the fake SSO Auth flow
// done by `FakeSystemIdentityInteractionManager`. Use `[SigninEarlGreyUI
// addFakeAccountInFakeAddAccountMenu:fakeIdentity];` to trigger the add account
// flow.
- (void)addFakeIdentityForSSOAuthAddAccountFlow:
            (FakeSystemIdentity*)fakeIdentity
                        withUnknownCapabilities:(BOOL)usingUnknownCapabilities;

// Removes `fakeIdentity` from the fake identity service asynchronously to
// simulate identity removal from the device.
- (void)forgetFakeIdentity:(FakeSystemIdentity*)fakeIdentity;

// Returns YES if `fakeIdentity` was added to the fake identity service.
- (BOOL)isIdentityAdded:(FakeSystemIdentity*)fakeIdentity;

#pragma mark - Sign-In, Sign-Out, and Account Verification

// Returns the gaia ID of the signed-in account.
// If there is no signed-in account returns an empty string.
- (GaiaId)primaryAccountGaiaID;

// Returns YES if no identity is signed in.
- (BOOL)isSignedOut;

// Signs the user out of the primary account. Induces a GREYAssert if the
// app fails to sign out.
- (void)signOut;

// Signs in with `identity` and, if `waitForSync` is true, waits for the
// Sync machinery to become active.
// Adds the fake-identity to the identity manager if necessary.
// Only intended for tests requiring sign-in but not covering the sign-in UI
// behavior to speed up and simplify those tests.
// Will bypass the usual verifications before signin and other
// entry-point-implemented behavior (e.g. history & tabs sync will be disabled,
// no check for management status, sign-in related metrics will not be sent).
- (void)signinWithFakeIdentity:(FakeSystemIdentity*)identity
    waitForSyncTransportActive:(BOOL)waitForSync;

// Signs in with `identity` with `waitForSyncTransportActive:YES`.
- (void)signinWithFakeIdentity:(FakeSystemIdentity*)identity;

// Signs in with `identity` and, if `waitForSync` is true, waits for the
// Sync machinery to become active.
// Adds the fake-identity to the identity manager if necessary.
// Converts the personal profile into a managed one.
// Only intended for tests requiring sign-in but not covering the sign-in UI
// behavior to speed up and simplify those tests.
// Will bypass the usual verifications before signin and other
// entry-point-implemented behavior (e.g. history & tabs sync will be disabled,
// no check for management status, sign-in related metrics will not be sent).
- (void)signinWithFakeManagedIdentityInPersonalProfile:
            (FakeSystemIdentity*)identity
                            waitForSyncTransportActive:(BOOL)waitForSync;

// Signs in with managed `identity` with `waitForSyncTransportActive:YES`.
- (void)signinWithFakeManagedIdentityInPersonalProfile:
    (FakeSystemIdentity*)identity;

// Triggers the web sign-in consistency dialog. This is done by calling
// directly the current SceneController.
// `url` that triggered the web sign-in/consistency dialog.
// `prefilledEmail` optionally specifies the email of the account to pre-select.
- (void)triggerConsistencyPromoSigninDialogWithURL:(GURL)url
                                    prefilledEmail:(NSString*)prefilledEmail;

// Triggers the reauth dialog for `identity`. This is done by sending
// ShowSigninCommand to SceneController, without any UI interaction to open the
// dialog.
// TODO(crbug.com/40916763): To be consistent, this method should be renamed to
// `triggerSigninAndSyncReauthWithFakeIdentity:`.
- (void)triggerReauthDialogWithFakeIdentity:(FakeSystemIdentity*)identity;

// Triggers the manage accounts dialog directly from the current scene (as when
// triggered from a web page).
- (void)triggerManageAccountsDialog;

// Induces a GREYAssert if `fakeIdentity` is not signed in to the active
// profile.
- (void)verifySignedInWithFakeIdentity:(FakeSystemIdentity*)fakeIdentity;

// Induces a GREYAssert if the user is not signed in with `expectedEmail`.
- (void)verifyPrimaryAccountWithEmail:(NSString*)expectedEmail;

// Induces a GREYAssert if an identity is signed in.
- (void)verifySignedOut;

// Closes the managed account sign-in confirmation dialog when necessary, if
// `fakeIdentity` is a managed account. That dialog may be shown on signing in
// if User Policy is enabled.
- (void)closeManagedAccountSignInDialogIfAny:(FakeSystemIdentity*)fakeIdentity;

// Sets the preferred account in `TestAccountPreviewDataService` when offering
// signed-out users to sign in. If `fakeIdentity` is nil, clears the preferred
// account.
- (void)setPreferredAccountForSignin:(FakeSystemIdentity*)fakeIdentity;

#pragma mark - Auth Errors, Sync Types, and Policies

// Simulates a persistent authentication error for `accountId`.
- (void)setPersistentAuthErrorForAccount:(const CoreAccountId&)accountId;

// Triggers a persistent MDM error for `fakeIdentity` with `userActionable`.
- (void)setMDMErrorForIdentity:(FakeSystemIdentity*)fakeIdentity
                userActionable:(BOOL)userActionable;

// Clears the persistent MDM error for `fakeIdentity`.
- (void)clearMDMErrorForIdentity:(FakeSystemIdentity*)fakeIdentity;

// Resets the recorded MDM notification display status in
// `FakeSystemIdentityManager`.
- (void)resetMDMNotificationDisplayed;

// Returns YES if `DisplayMDMNotification()` was called on
// `FakeSystemIdentityManager`.
- (BOOL)wasMDMNotificationDisplayed;

// Waits for the MDM notification to be displayed.
- (void)waitForMDMNotificationDisplayed;

// Sets the sync selected `type` to `enabled`.
- (void)setSelectedType:(syncer::UserSelectableType)type enabled:(BOOL)enabled;

// Returns YES if the data `type` is enabled for the sync service.
- (BOOL)isSelectedTypeEnabled:(syncer::UserSelectableType)type;

// Checks that for each histogram listed in `expecteds`, it is emitted the
// expected number of times for `accessPoint`.
- (void)assertExpectedSigninHistograms:(ExpectedSigninHistograms*)expecteds;

// Sets a global flag to return fake default responses for all profile
// separation policy fetch requests (unless a specific response is set for the
// next request, see `setPolicyResponseForNextProfileSeparationPolicyRequest:`).
// If a test sets this (typically in `setUpForTestCase`), it must also unset it
// again (in `tearDown`).
- (void)setUseFakeResponsesForProfileSeparationPolicyRequests;

// Clears the global flag returning fake default responses for profile
// separation policy fetch requests.
- (void)clearUseFakeResponsesForProfileSeparationPolicyRequests;

// Stores `profileSeparationDataMigrationSettings` as the policy that will be
// returned for the next fetch profile separation policy request.
- (void)setPolicyResponseForNextProfileSeparationPolicyRequest:
    (policy::ProfileSeparationDataMigrationSettings)
        profileSeparationDataMigrationSettings;

@end

#endif  // IOS_CHROME_BROWSER_AUTHENTICATION_TEST_SIGNIN_EARL_GREY_H_
