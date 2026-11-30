// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/manage_accounts/coordinator/manage_accounts_mediator.h"

#import <UIKit/UIKit.h>

#import <utility>
#import <vector>

#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/base/signin_pref_names.h"
#import "google_apis/gaia/gaia_id.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/settings/manage_accounts/coordinator/manage_accounts_mediator_delegate.h"
#import "ios/chrome/browser/settings/manage_accounts/ui/identity_view_data.h"
#import "ios/chrome/browser/settings/manage_accounts/ui/manage_accounts_consumer.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/avatar/avatar_provider.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service_factory.h"
#import "ios/chrome/browser/signin/model/constants.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/system_identity.h"
#import "ios/chrome/browser/signin/model/system_identity_manager.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMArg.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

class ManageAccountsMediatorTest : public PlatformTest {
 protected:
  // testing::Test:
  void SetUp() final {
    PlatformTest::SetUp();
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));
    consumer_mock_ = OCMStrictProtocolMock(@protocol(ManageAccountsConsumer));
    delegate_mock_ =
        OCMStrictProtocolMock(@protocol(ManageAccountsMediatorDelegate));
    mediator_ = [[ManageAccountsMediator alloc]
        initWithAccountManagerService:ChromeAccountManagerServiceFactory::
                                          GetForProfile(profile_)
                          authService:AuthenticationServiceFactory::
                                          GetForProfile(profile_)
                      identityManager:IdentityManagerFactory::GetForProfile(
                                          profile_)];
    mediator_.consumer = consumer_mock_;
    mediator_.delegate = delegate_mock_;
  }

  void TearDown() final {
    [mediator_ disconnect];
    mediator_ = nil;
    profile_ = nullptr;
    EXPECT_OCMOCK_VERIFY((id)consumer_mock_);
    EXPECT_OCMOCK_VERIFY((id)delegate_mock_);
    PlatformTest::TearDown();
  }

  PrefService* local_state() {
    return GetApplicationContext()->GetLocalState();
  }

  FakeSystemIdentityManager* fake_system_identity_manager() {
    return FakeSystemIdentityManager::FromSystemIdentityManager(
        GetApplicationContext()->GetSystemIdentityManager());
  }

  AuthenticationService* authentication_service() {
    return AuthenticationServiceFactory::GetForProfile(profile_);
  }

  // Adds `identity` to the fake system identity manager and consumes the
  // resulting consumer notifications.
  void AddIdentity(id<SystemIdentity> identity) {
    if (authentication_service()->HasPrimaryIdentity()) {
      OCMExpect([consumer_mock_ reloadAllItems]);
    }
    // Adding a managed identity does not call `updateIdentityViewItem:`.
    NSString* hosted_domain =
        fake_system_identity_manager()->GetCachedHostedDomainForIdentity(
            identity);
    if (hosted_domain.length == 0) {
      OCMExpect([consumer_mock_ updateIdentityViewItem:[OCMArg any]]);
    }
    fake_system_identity_manager()->AddIdentity(identity);
    EXPECT_OCMOCK_VERIFY((id)consumer_mock_);
  }

  // Adds `identity` to the fake system identity manager and signs into it.
  void AddAndSignInIdentity(id<SystemIdentity> identity) {
    AddIdentity(identity);
    authentication_service()->SignIn(identity,
                                     signin_metrics::AccessPoint::kSettings);
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  // Non-owning pointer to the profile owned by `profile_manager_`.
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  id<ManageAccountsConsumer> consumer_mock_;
  id<ManageAccountsMediatorDelegate> delegate_mock_;
  ManageAccountsMediator* mediator_;
};

// Tests that the mediator informs the delegate when sign-in becomes disabled.
TEST_F(ManageAccountsMediatorTest, TestSigninDisabled) {
  OCMExpect([delegate_mock_ manageAccountsMediatorWantsToBeStopped:mediator_]);
  local_state()->SetBoolean(prefs::kSigninAllowedOnDevice, false);
}

// Tests that the mediator does not stop when the sign-in service status changes
// while sign-in remains enabled.
TEST_F(ManageAccountsMediatorTest, TestSigninRemainsEnabledOnPolicyForced) {
  local_state()->SetInteger(prefs::kBrowserSigninPolicy,
                            static_cast<int>(BrowserSigninMode::kForced));
}

// Tests that `-disconnect` unregisters all observers so subsequent service and
// identity updates do not notify the consumer or delegate.
TEST_F(ManageAccountsMediatorTest, TestDisconnectStopsObserving) {
  FakeSystemIdentity* fake_identity = [FakeSystemIdentity fakeIdentity1];
  AddAndSignInIdentity(fake_identity);

  [mediator_ disconnect];

  local_state()->SetBoolean(prefs::kSigninAllowedOnDevice, false);
  fake_system_identity_manager()->FireIdentityUpdatedNotification(
      fake_identity);
  authentication_service()->SignOut(signin_metrics::ProfileSignout::kTest);
}

// Tests that `-identityWithGaiaID:` returns matching identities on the device
// and `nil` for unknown Gaia IDs.
TEST_F(ManageAccountsMediatorTest, TestIdentityWithGaiaID) {
  FakeSystemIdentity* fake_identity = [FakeSystemIdentity fakeIdentity1];
  AddIdentity(fake_identity);

  EXPECT_NSEQ(fake_identity,
              [mediator_ identityWithGaiaID:fake_identity.gaiaId]);
  EXPECT_EQ(nil, [mediator_ identityWithGaiaID:GaiaId("unknown_gaia_id")]);
}

// Tests that `-identityAvatarWithSizeForIdentity:size:` returns the avatar
// provided by `AvatarProvider`.
TEST_F(ManageAccountsMediatorTest, TestIdentityAvatarWithSize) {
  FakeSystemIdentity* fake_identity = [FakeSystemIdentity fakeIdentity1];
  AddIdentity(fake_identity);

  UIImage* avatar =
      [mediator_ identityAvatarWithSizeForIdentity:fake_identity
                                              size:IdentityAvatarSize::Regular];
  UIImage* expected_avatar =
      GetApplicationContext()->GetIdentityAvatarProvider()->GetIdentityAvatar(
          fake_identity, IdentityAvatarSize::TableViewIcon);
  EXPECT_NE(nil, avatar);
  EXPECT_NSEQ(expected_avatar, avatar);
}

// Tests that `-primaryIdentityEmail` returns the email of the primary signed-in
// identity.
TEST_F(ManageAccountsMediatorTest, TestPrimaryIdentityEmail) {
  FakeSystemIdentity* primary_identity = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentity* secondary_identity = [FakeSystemIdentity fakeIdentity2];
  AddAndSignInIdentity(primary_identity);
  AddIdentity(secondary_identity);

  EXPECT_NSEQ(primary_identity.userEmail, [mediator_ primaryIdentityEmail]);
}

// Tests that `-identityViewDataArray` returns an empty vector when no
// identities exist on the device.
TEST_F(ManageAccountsMediatorTest, TestIdentityViewDataArrayEmpty) {
  EXPECT_TRUE([mediator_ identityViewDataArray].empty());
}

// Tests that `-identityViewDataArray` returns populated `IdentityViewData`
// items for both personal and managed identities on the device.
TEST_F(ManageAccountsMediatorTest, TestIdentityViewDataArray) {
  FakeSystemIdentity* personal_identity = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentity* managed_identity =
      [FakeSystemIdentity fakeManagedIdentity];
  AddAndSignInIdentity(personal_identity);
  AddIdentity(managed_identity);

  std::vector<IdentityViewData*> view_data_array =
      [mediator_ identityViewDataArray];
  ASSERT_EQ(2u, view_data_array.size());

  EXPECT_NSEQ(personal_identity.userEmail, view_data_array[0].userEmail);
  EXPECT_NSEQ(personal_identity.userFullName, view_data_array[0].userFullName);
  EXPECT_EQ(personal_identity.gaiaId, view_data_array[0].gaiaID);
  EXPECT_FALSE(view_data_array[0].managed);
  EXPECT_NE(nil, view_data_array[0].avatar);
  EXPECT_NSEQ(personal_identity.userEmail,
              view_data_array[0].accessibilityIdentifier);

  EXPECT_NSEQ(managed_identity.userEmail, view_data_array[1].userEmail);
  EXPECT_NSEQ(managed_identity.userFullName, view_data_array[1].userFullName);
  EXPECT_EQ(managed_identity.gaiaId, view_data_array[1].gaiaID);
  EXPECT_TRUE(view_data_array[1].managed);
  EXPECT_NE(nil, view_data_array[1].avatar);
  EXPECT_NSEQ(managed_identity.userEmail,
              view_data_array[1].accessibilityIdentifier);
}

// Tests that `-requestRemoveIdentityWithGaiaID:itemView:` forwards the resolved
// identity and `itemView` to the delegate.
TEST_F(ManageAccountsMediatorTest, TestRequestRemoveIdentityWithGaiaID) {
  FakeSystemIdentity* fake_identity = [FakeSystemIdentity fakeIdentity1];
  AddIdentity(fake_identity);
  UIView* item_view = [[UIView alloc] init];

  OCMExpect([delegate_mock_ handleRemoveIdentity:fake_identity
                                        itemView:item_view]);
  [mediator_ requestRemoveIdentityWithGaiaID:fake_identity.gaiaId
                                    itemView:item_view];

  OCMExpect([delegate_mock_ handleRemoveIdentity:nil itemView:item_view]);
  [mediator_ requestRemoveIdentityWithGaiaID:GaiaId("unknown_gaia_id")
                                    itemView:item_view];
}

// Tests that `-requestAddIdentityToDevice` forwards to the delegate.
TEST_F(ManageAccountsMediatorTest, TestRequestAddIdentityToDevice) {
  OCMExpect([delegate_mock_ showAddAccountToDevice]);
  [mediator_ requestAddIdentityToDevice];
}

// Tests that `-requestSignOutWithItemView:` forwards `itemView` to the
// delegate.
TEST_F(ManageAccountsMediatorTest, TestRequestSignOutWithItemView) {
  UIView* item_view = [[UIView alloc] init];
  OCMExpect([delegate_mock_ signOutWithItemView:item_view]);
  [mediator_ requestSignOutWithItemView:item_view];
}

// Tests that updating an identity updates the consumer with the updated
// `IdentityViewData`.
TEST_F(ManageAccountsMediatorTest, TestExtendedAccountInfoUpdated) {
  FakeSystemIdentity* fake_identity = [FakeSystemIdentity fakeIdentity1];
  AddAndSignInIdentity(fake_identity);

  fake_identity.userFullName = @"Updated Name";
  OCMExpect([consumer_mock_
      updateIdentityViewItem:[OCMArg checkWithBlock:^BOOL(
                                         IdentityViewData* view_data) {
        return view_data.gaiaID == fake_identity.gaiaId &&
               [view_data.userEmail isEqualToString:fake_identity.userEmail] &&
               [view_data.userFullName isEqualToString:@"Updated Name"] &&
               [view_data.accessibilityIdentifier
                   isEqualToString:fake_identity.userEmail] &&
               !view_data.managed && view_data.avatar != nil;
      }]]);
  fake_system_identity_manager()->FireIdentityUpdatedNotification(
      fake_identity);
}

// Tests that `-accountsOnDeviceDidChange` does not reload the consumer when the
// primary identity is removed from the device, and that the mediator asks to be
// stopped once the sign-out posted by `AuthenticationService` completes.
TEST_F(ManageAccountsMediatorTest,
       TestAccountsOnDeviceChangedWhenPrimaryIdentityForgotten) {
  FakeSystemIdentity* primary_identity = [FakeSystemIdentity fakeIdentity1];
  AddAndSignInIdentity(primary_identity);

  fake_system_identity_manager()->ForgetIdentityFromOtherApplication(
      primary_identity);

  OCMExpect([delegate_mock_ manageAccountsMediatorWantsToBeStopped:mediator_]);
  task_environment_.RunUntilIdle();
}

// Tests that `-accountsOnDeviceDidChange` reloads the consumer when signed in.
TEST_F(ManageAccountsMediatorTest, TestAccountsOnDeviceChangedWhenSignedIn) {
  FakeSystemIdentity* primary_identity = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentity* secondary_identity = [FakeSystemIdentity fakeIdentity2];
  AddAndSignInIdentity(primary_identity);

  OCMExpect([consumer_mock_ reloadAllItems]);
  OCMExpect([consumer_mock_ updateIdentityViewItem:[OCMArg any]]);
  fake_system_identity_manager()->AddIdentity(secondary_identity);
  EXPECT_OCMOCK_VERIFY((id)consumer_mock_);

  OCMExpect([consumer_mock_ reloadAllItems]);
  fake_system_identity_manager()->ForgetIdentityFromOtherApplication(
      secondary_identity);
  fake_system_identity_manager()->WaitForServiceCallbacksToComplete();
}

// Tests that signing out notifies the delegate that the mediator wants to be
// stopped.
TEST_F(ManageAccountsMediatorTest, TestPrimaryAccountSignOutStopsMediator) {
  FakeSystemIdentity* fake_identity = [FakeSystemIdentity fakeIdentity1];
  AddAndSignInIdentity(fake_identity);

  OCMExpect([delegate_mock_ manageAccountsMediatorWantsToBeStopped:mediator_]);
  authentication_service()->SignOut(signin_metrics::ProfileSignout::kTest);
}

// Tests that when an identity's hosted domain is not cached, fetching a
// managed hosted domain updates the consumer asynchronously.
TEST_F(ManageAccountsMediatorTest,
       TestFetchManagedStatusUpdatesConsumerWhenManaged) {
  FakeSystemIdentity* personal_identity = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentity* managed_identity =
      [FakeSystemIdentity fakeManagedIdentity];
  AddAndSignInIdentity(personal_identity);
  AddIdentity(managed_identity);

  SystemIdentityManager::HostedDomainCallback captured_callback;
  base::ScopedClosureRunner override_runner =
      fake_system_identity_manager()->OverrideGetHostedDomainImplementation(
          base::BindRepeating(
              [](FakeSystemIdentity* target_identity,
                 SystemIdentityManager::HostedDomainCallback* out_callback,
                 id<SystemIdentity> identity,
                 SystemIdentityManager::HostedDomainCallback callback) {
                if ([identity isEqual:target_identity]) {
                  *out_callback = std::move(callback);
                } else {
                  std::move(callback).Run(@"", nil);
                }
              },
              managed_identity, &captured_callback));

  std::vector<IdentityViewData*> view_data_array =
      [mediator_ identityViewDataArray];
  ASSERT_EQ(2u, view_data_array.size());
  EXPECT_FALSE(view_data_array[1].managed);
  ASSERT_TRUE(captured_callback);

  OCMExpect([consumer_mock_
      updateIdentityViewItem:[OCMArg checkWithBlock:^BOOL(
                                         IdentityViewData* view_data) {
        return view_data.gaiaID == managed_identity.gaiaId && view_data.managed;
      }]]);
  std::move(captured_callback).Run(@"example.com", nil);
  fake_system_identity_manager()->WaitForServiceCallbacksToComplete();
}

// Tests that when an identity's hosted domain is not cached, fetching an
// unmanaged hosted domain does not notify the consumer.
TEST_F(ManageAccountsMediatorTest,
       TestFetchManagedStatusDoesNotUpdateConsumerWhenUnmanaged) {
  FakeSystemIdentity* fake_identity = [FakeSystemIdentity fakeIdentity1];
  AddAndSignInIdentity(fake_identity);

  SystemIdentityManager::HostedDomainCallback captured_callback;
  base::ScopedClosureRunner override_runner =
      fake_system_identity_manager()->OverrideGetHostedDomainImplementation(
          base::BindRepeating(
              [](SystemIdentityManager::HostedDomainCallback* out_callback,
                 id<SystemIdentity> identity,
                 SystemIdentityManager::HostedDomainCallback callback) {
                *out_callback = std::move(callback);
              },
              &captured_callback));

  std::vector<IdentityViewData*> view_data_array =
      [mediator_ identityViewDataArray];
  ASSERT_EQ(1u, view_data_array.size());
  EXPECT_FALSE(view_data_array[0].managed);
  ASSERT_TRUE(captured_callback);

  std::move(captured_callback).Run(@"", nil);
  fake_system_identity_manager()->WaitForServiceCallbacksToComplete();
}
