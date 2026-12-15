// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_credential_sharing_delegate_bridge.h"

#import <cstdint>
#import <memory>
#import <string>
#import <utility>
#import <vector>

#import "base/functional/callback.h"
#import "base/test/test_future.h"
#import "base/types/expected.h"
#import "components/device_reauth/device_authenticator.h"
#import "components/device_reauth/mock_device_authenticator.h"
#import "components/password_manager/core/browser/password_form.h"
#import "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {

using CredentialOrError = password_manager::
    RemoteActorCredentialSharingController::Delegate::CredentialOrError;

constexpr char16_t kUsername[] = u"user@example.com";
constexpr char kOriginURL[] = "https://example.com";

}  // namespace

// Fake Objective-C delegate capturing calls forwarded by the bridge.
@interface FakeRemoteActorCredentialSharingDelegate
    : NSObject <RemoteActorCredentialSharingDelegate>

// Number of credentials received in
// `showCredentialSelectionWithCredentials:origin:callback:`.
@property(nonatomic, readonly) int credentialsCount;
// Username of the first credential received, if any.
@property(nonatomic, readonly) std::u16string firstUsername;
// Origin received in the most recent delegate call.
@property(nonatomic, readonly) url::Origin receivedOrigin;
// Number of times `didStartAutoSharingCredential:origin:` was called.
@property(nonatomic, readonly) int autoShareCalledCount;
// Username of the credential received in
// `didStartAutoSharingCredential:origin:`.
@property(nonatomic, readonly) std::u16string autoSharedUsername;
// Origin received in `didStartAutoSharingCredential:origin:`.
@property(nonatomic, readonly) url::Origin autoSharedOrigin;
// Number of times `checkIfReauthBeforeFillingRequiredWithCallback:` was called.
@property(nonatomic, readonly) int checkReauthCalledCount;
// Address of the most recent `DeviceAuthenticator` created by
// `deviceAuthenticator`.
@property(nonatomic, readonly) uintptr_t createdAuthenticatorAddress;

// Runs the stored credential selection callback with `form`.
- (void)invokeCredentialCallbackWithForm:
    (const password_manager::PasswordForm&)form;

// Runs the stored reauth check callback with `required`.
- (void)invokeReauthCallbackWithRequired:(BOOL)required;

@end

@implementation FakeRemoteActorCredentialSharingDelegate {
  // Pending callback passed to
  // `showCredentialSelectionWithCredentials:origin:callback:`.
  RemoteActorCredentialSelectionCallback _credentialCallback;
  // Pending callback passed to
  // `checkIfReauthBeforeFillingRequiredWithCallback:`.
  RemoteActorReauthRequiredCallback _reauthCallback;
}

- (void)
    showCredentialSelectionWithCredentials:
        (std::vector<std::unique_ptr<password_manager::PasswordForm>>)
            credentials
                                    origin:(const url::Origin&)origin
                                  callback:
                                      (RemoteActorCredentialSelectionCallback)
                                          callback {
  _credentialsCount = static_cast<int>(credentials.size());
  if (!credentials.empty()) {
    _firstUsername = credentials[0]->username_value;
  }
  _receivedOrigin = origin;
  _credentialCallback = std::move(callback);
}

- (void)checkIfReauthBeforeFillingRequiredWithCallback:
    (RemoteActorReauthRequiredCallback)callback {
  ++_checkReauthCalledCount;
  _reauthCallback = std::move(callback);
}

- (std::unique_ptr<device_reauth::DeviceAuthenticator>)deviceAuthenticator {
  auto authenticator = std::make_unique<
      testing::NiceMock<device_reauth::MockDeviceAuthenticator>>();
  _createdAuthenticatorAddress =
      reinterpret_cast<uintptr_t>(authenticator.get());
  return authenticator;
}

- (void)invokeCredentialCallbackWithForm:
    (const password_manager::PasswordForm&)form {
  if (_credentialCallback) {
    std::move(_credentialCallback).Run(form);
  }
}

- (void)invokeReauthCallbackWithRequired:(BOOL)required {
  if (_reauthCallback) {
    std::move(_reauthCallback).Run(required);
  }
}

- (void)didStartAutoSharingCredential:
            (const password_manager::PasswordForm&)credential
                               origin:(const url::Origin&)origin {
  ++_autoShareCalledCount;
  _autoSharedUsername = credential.username_value;
  _autoSharedOrigin = origin;
}

@end

// Unit tests for `RemoteActorCredentialSharingDelegateBridge`.
class RemoteActorCredentialSharingDelegateBridgeTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    delegate_ = [[FakeRemoteActorCredentialSharingDelegate alloc] init];
    bridge_ =
        std::make_unique<RemoteActorCredentialSharingDelegateBridge>(delegate_);
  }

  FakeRemoteActorCredentialSharingDelegate* delegate_;
  std::unique_ptr<RemoteActorCredentialSharingDelegateBridge> bridge_;
};

// Tests that `ShowCredentialSelection` forwards credentials, origin, and
// callback to the Objective-C delegate.
TEST_F(RemoteActorCredentialSharingDelegateBridgeTest,
       TestShowCredentialSelectionForwardsToDelegate) {
  auto form = std::make_unique<password_manager::PasswordForm>();
  form->username_value = kUsername;
  std::vector<std::unique_ptr<password_manager::PasswordForm>> credentials;
  credentials.push_back(std::move(form));

  url::Origin origin = url::Origin::Create(GURL(kOriginURL));
  base::test::TestFuture<CredentialOrError> future;

  bridge_->ShowCredentialSelection(std::move(credentials), origin,
                                   future.GetCallback());

  EXPECT_EQ(1, delegate_.credentialsCount);
  EXPECT_EQ(kUsername, delegate_.firstUsername);
  EXPECT_EQ(origin, delegate_.receivedOrigin);

  password_manager::PasswordForm selected_form;
  selected_form.username_value = kUsername;
  [delegate_ invokeCredentialCallbackWithForm:selected_form];

  ASSERT_TRUE(future.IsReady());
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_EQ(kUsername, future.Get()->username_value);
}

// Tests that deallocating the Objective-C delegate clears the bridge's weak
// reference, so subsequent calls resolve the callback with an error.
TEST_F(RemoteActorCredentialSharingDelegateBridgeTest,
       TestDeallocatedDelegateResolvesCallbackWithError) {
  __weak FakeRemoteActorCredentialSharingDelegate* weak_delegate = delegate_;
  delegate_ = nil;
  ASSERT_FALSE(weak_delegate);

  url::Origin origin = url::Origin::Create(GURL(kOriginURL));
  base::test::TestFuture<CredentialOrError> future;
  bridge_->ShowCredentialSelection({}, origin, future.GetCallback());

  ASSERT_TRUE(future.IsReady());
  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(password_manager::RemoteActorCredentialSharingResult::kOtherError,
            future.Get().error());
}

// Tests that `OnAutoSharingCredential` forwards the credential and origin to
// the Objective-C delegate.
TEST_F(RemoteActorCredentialSharingDelegateBridgeTest,
       TestOnAutoSharingCredentialForwardsToDelegate) {
  password_manager::PasswordForm form;
  form.username_value = kUsername;
  url::Origin origin = url::Origin::Create(GURL(kOriginURL));

  bridge_->OnAutoSharingCredential(form, origin);

  EXPECT_EQ(1, delegate_.autoShareCalledCount);
  EXPECT_EQ(kUsername, delegate_.autoSharedUsername);
  EXPECT_EQ(origin, delegate_.autoSharedOrigin);
}

// Tests that `OnAutoSharingCredential` is a safe no-op after the Objective-C
// delegate is deallocated.
TEST_F(RemoteActorCredentialSharingDelegateBridgeTest,
       TestOnAutoSharingCredentialDeallocatedDelegateIsNoOp) {
  __weak FakeRemoteActorCredentialSharingDelegate* weak_delegate = delegate_;
  delegate_ = nil;
  ASSERT_FALSE(weak_delegate);

  password_manager::PasswordForm form;
  form.username_value = kUsername;
  url::Origin origin = url::Origin::Create(GURL(kOriginURL));

  bridge_->OnAutoSharingCredential(form, origin);
}

// Tests that `GetDeviceAuthenticator` forwards to the Objective-C delegate.
TEST_F(RemoteActorCredentialSharingDelegateBridgeTest,
       TestGetDeviceAuthenticatorForwardsToDelegate) {
  std::unique_ptr<device_reauth::DeviceAuthenticator> authenticator =
      bridge_->GetDeviceAuthenticator();
  ASSERT_NE(nullptr, authenticator);
  EXPECT_EQ(delegate_.createdAuthenticatorAddress,
            reinterpret_cast<uintptr_t>(authenticator.get()));
}

// Tests that `CheckIfReauthBeforeFillingRequired` forwards to the Objective-C
// delegate and relays both false and true results.
TEST_F(RemoteActorCredentialSharingDelegateBridgeTest,
       TestCheckIfReauthBeforeFillingRequiredForwardsToDelegate) {
  base::test::TestFuture<bool> reauth_not_required;
  bridge_->CheckIfReauthBeforeFillingRequired(
      reauth_not_required.GetCallback());
  EXPECT_EQ(1, delegate_.checkReauthCalledCount);
  EXPECT_FALSE(reauth_not_required.IsReady());
  [delegate_ invokeReauthCallbackWithRequired:NO];
  ASSERT_TRUE(reauth_not_required.IsReady());
  EXPECT_FALSE(reauth_not_required.Get());

  base::test::TestFuture<bool> reauth_required;
  bridge_->CheckIfReauthBeforeFillingRequired(reauth_required.GetCallback());
  EXPECT_EQ(2, delegate_.checkReauthCalledCount);
  EXPECT_FALSE(reauth_required.IsReady());
  [delegate_ invokeReauthCallbackWithRequired:YES];
  ASSERT_TRUE(reauth_required.IsReady());
  EXPECT_TRUE(reauth_required.Get());
}

// Tests that `CheckIfReauthBeforeFillingRequired` defensively reports that
// reauthentication is required after the Objective-C delegate is deallocated.
TEST_F(
    RemoteActorCredentialSharingDelegateBridgeTest,
    TestCheckIfReauthBeforeFillingRequiredDeallocatedDelegateRequiresReauth) {
  __weak FakeRemoteActorCredentialSharingDelegate* weak_delegate = delegate_;
  delegate_ = nil;
  ASSERT_FALSE(weak_delegate);

  base::test::TestFuture<bool> future;
  bridge_->CheckIfReauthBeforeFillingRequired(future.GetCallback());

  ASSERT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get());
}

// Tests that `GetDeviceAuthenticator` returns null after the Objective-C
// delegate is deallocated.
TEST_F(RemoteActorCredentialSharingDelegateBridgeTest,
       TestGetDeviceAuthenticatorDeallocatedDelegateReturnsNull) {
  __weak FakeRemoteActorCredentialSharingDelegate* weak_delegate = delegate_;
  delegate_ = nil;
  ASSERT_FALSE(weak_delegate);

  EXPECT_EQ(nullptr, bridge_->GetDeviceAuthenticator());
}
