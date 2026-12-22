// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/manage_accounts/coordinator/manage_accounts_mediator.h"

#import <UIKit/UIKit.h>

#import <utility>
#import <vector>

#import "base/callback_list.h"
#import "base/check.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "base/values.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/base/signin_pref_names.h"
#import "google_apis/gaia/gaia_id.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/settings/manage_accounts/coordinator/manage_accounts_mediator_delegate.h"
#import "ios/chrome/browser/settings/manage_accounts/ui/identity_view_data.h"
#import "ios/chrome/browser/settings/manage_accounts/ui/manage_accounts_consumer.h"
#import "ios/chrome/browser/settings/manage_accounts/ui/manage_accounts_model_identity_data_source.h"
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
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

using HostedDomainCallbackList = base::OnceCallbackList<
    SystemIdentityManager::HostedDomainCallback::RunType>;

// Matches an `IdentityViewData*` whose `gaiaID` equals `gaia_id`.
MATCHER_P(HasGaiaID, gaia_id, "") {
  return arg && arg.gaiaID == gaia_id;
}

}  // namespace

// Fake consumer that stores the `IdentityViewData` items provided by the
// mediator.
@interface FakeManageAccountsConsumer : NSObject <ManageAccountsConsumer>

// Data source used to populate `identityViewItems` when `-reloadAllItems` is
// called.
@property(nonatomic, weak) id<ManageAccountsModelIdentityDataSource>
    modelIdentityDataSource;

// The identity view items currently held by the consumer.
@property(nonatomic, readonly)
    const std::vector<IdentityViewData*>& identityViewItems;

// Number of times `-reloadAllItems` was called.
@property(nonatomic, readonly) int reloadAllItemsCallCount;

@end

@implementation FakeManageAccountsConsumer {
  std::vector<IdentityViewData*> _identityViewItems;
}

#pragma mark - Public Properties

- (const std::vector<IdentityViewData*>&)identityViewItems {
  return _identityViewItems;
}

#pragma mark - ManageAccountsConsumer

- (void)reloadAllItems {
  id<ManageAccountsModelIdentityDataSource> dataSource =
      self.modelIdentityDataSource;
  CHECK(dataSource);
  ++_reloadAllItemsCallCount;
  _identityViewItems = [dataSource identityViewDataArray];
}

- (void)updateIdentityViewItem:(IdentityViewData*)identityViewData {
  CHECK(identityViewData);
  for (auto& item : _identityViewItems) {
    if (item.gaiaID == identityViewData.gaiaID) {
      item = identityViewData;
      return;
    }
  }
}

@end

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
    consumer_ = [[FakeManageAccountsConsumer alloc] init];
    delegate_mock_ =
        OCMStrictProtocolMock(@protocol(ManageAccountsMediatorDelegate));
    mediator_ = [[ManageAccountsMediator alloc]
        initWithAccountManagerService:ChromeAccountManagerServiceFactory::
                                          GetForProfile(profile_)
                          authService:AuthenticationServiceFactory::
                                          GetForProfile(profile_)
                      identityManager:IdentityManagerFactory::GetForProfile(
                                          profile_)];
    consumer_.modelIdentityDataSource = mediator_;
    mediator_.consumer = consumer_;
    mediator_.delegate = delegate_mock_;
  }

  void TearDown() final {
    [mediator_ disconnect];
    mediator_ = nil;
    consumer_ = nil;
    profile_ = nullptr;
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

  // Adds `identity` to the fake system identity manager and waits for any
  // resulting service callbacks to complete.
  void AddIdentity(id<SystemIdentity> identity) {
    fake_system_identity_manager()->AddIdentity(identity);
    fake_system_identity_manager()->WaitForServiceCallbacksToComplete();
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
  FakeManageAccountsConsumer* consumer_;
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

  id<ManageAccountsConsumer> strict_consumer_mock =
      OCMStrictProtocolMock(@protocol(ManageAccountsConsumer));
  mediator_.consumer = strict_consumer_mock;
  [mediator_ disconnect];

  local_state()->SetBoolean(prefs::kSigninAllowedOnDevice, false);
  fake_system_identity_manager()->FireIdentityUpdatedNotification(
      fake_identity);
  authentication_service()->SignOut(signin_metrics::ProfileSignout::kTest);
  EXPECT_OCMOCK_VERIFY((id)strict_consumer_mock);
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
  // The mediator ignores `-accountsOnDeviceDidChange` when there is no primary
  // account, so `AddAndSignInIdentity()` does not trigger a reload.
  [consumer_ reloadAllItems];

  fake_identity.userFullName = @"Updated Name";
  fake_system_identity_manager()->FireIdentityUpdatedNotification(
      fake_identity);

  EXPECT_EQ(1, consumer_.reloadAllItemsCallCount);
  const std::vector<IdentityViewData*>& items = consumer_.identityViewItems;
  ASSERT_THAT(items, testing::ElementsAre(HasGaiaID(fake_identity.gaiaId)));
  IdentityViewData* view_data = items[0];
  EXPECT_NSEQ(fake_identity.userEmail, view_data.userEmail);
  EXPECT_NSEQ(@"Updated Name", view_data.userFullName);
  EXPECT_NSEQ(fake_identity.userEmail, view_data.accessibilityIdentifier);
  EXPECT_FALSE(view_data.managed);
  EXPECT_NE(nil, view_data.avatar);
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
  EXPECT_EQ(0, consumer_.reloadAllItemsCallCount);
}

// Tests that `-accountsOnDeviceDidChange` reloads the consumer when signed in.
TEST_F(ManageAccountsMediatorTest, TestAccountsOnDeviceChangedWhenSignedIn) {
  FakeSystemIdentity* primary_identity = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentity* secondary_identity = [FakeSystemIdentity fakeIdentity2];
  AddAndSignInIdentity(primary_identity);

  fake_system_identity_manager()->AddIdentity(secondary_identity);
  EXPECT_EQ(1, consumer_.reloadAllItemsCallCount);
  EXPECT_THAT(consumer_.identityViewItems,
              testing::ElementsAre(HasGaiaID(primary_identity.gaiaId),
                                   HasGaiaID(secondary_identity.gaiaId)));

  fake_system_identity_manager()->ForgetIdentityFromOtherApplication(
      secondary_identity);
  fake_system_identity_manager()->WaitForServiceCallbacksToComplete();
  EXPECT_EQ(2, consumer_.reloadAllItemsCallCount);
  EXPECT_THAT(consumer_.identityViewItems,
              testing::ElementsAre(HasGaiaID(primary_identity.gaiaId)));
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

  HostedDomainCallbackList captured_callbacks;
  base::ScopedClosureRunner override_runner =
      fake_system_identity_manager()->OverrideGetHostedDomainImplementation(
          base::BindRepeating(
              [](FakeSystemIdentity* target_identity,
                 HostedDomainCallbackList* out_callbacks,
                 id<SystemIdentity> identity,
                 SystemIdentityManager::HostedDomainCallback callback) {
                if ([identity isEqual:target_identity]) {
                  out_callbacks->AddUnsafe(std::move(callback));
                } else {
                  std::move(callback).Run(@"", nil);
                }
              },
              managed_identity, &captured_callbacks));

  AddIdentity(managed_identity);

  EXPECT_EQ(1, consumer_.reloadAllItemsCallCount);
  const std::vector<IdentityViewData*>& initial_items =
      consumer_.identityViewItems;
  ASSERT_THAT(initial_items,
              testing::ElementsAre(HasGaiaID(personal_identity.gaiaId),
                                   HasGaiaID(managed_identity.gaiaId)));
  EXPECT_FALSE(initial_items[1].managed);

  ASSERT_FALSE(captured_callbacks.empty());
  captured_callbacks.Notify(@"example.com", nil);
  fake_system_identity_manager()->WaitForServiceCallbacksToComplete();

  EXPECT_EQ(1, consumer_.reloadAllItemsCallCount);
  const std::vector<IdentityViewData*>& updated_items =
      consumer_.identityViewItems;
  ASSERT_THAT(updated_items,
              testing::ElementsAre(HasGaiaID(personal_identity.gaiaId),
                                   HasGaiaID(managed_identity.gaiaId)));
  EXPECT_TRUE(updated_items[1].managed);
}

// Tests that when an identity's hosted domain is not cached, fetching an
// unmanaged hosted domain keeps the identity unmanaged without triggering a
// reload.
TEST_F(ManageAccountsMediatorTest,
       TestFetchManagedStatusKeepsIdentityUnmanaged) {
  FakeSystemIdentity* fake_identity = [FakeSystemIdentity fakeIdentity1];
  AddAndSignInIdentity(fake_identity);

  HostedDomainCallbackList captured_callbacks;
  base::ScopedClosureRunner override_runner =
      fake_system_identity_manager()->OverrideGetHostedDomainImplementation(
          base::BindRepeating(
              [](HostedDomainCallbackList* out_callbacks,
                 id<SystemIdentity> identity,
                 SystemIdentityManager::HostedDomainCallback callback) {
                out_callbacks->AddUnsafe(std::move(callback));
              },
              &captured_callbacks));

  // The mediator ignores `-accountsOnDeviceDidChange` when there is no primary
  // account, so `AddAndSignInIdentity()` does not trigger a reload.
  [consumer_ reloadAllItems];

  const std::vector<IdentityViewData*>& initial_items =
      consumer_.identityViewItems;
  ASSERT_THAT(initial_items,
              testing::ElementsAre(HasGaiaID(fake_identity.gaiaId)));
  EXPECT_FALSE(initial_items[0].managed);

  ASSERT_FALSE(captured_callbacks.empty());
  captured_callbacks.Notify(@"", nil);
  fake_system_identity_manager()->WaitForServiceCallbacksToComplete();

  EXPECT_EQ(1, consumer_.reloadAllItemsCallCount);
  const std::vector<IdentityViewData*>& updated_items =
      consumer_.identityViewItems;
  ASSERT_THAT(updated_items,
              testing::ElementsAre(HasGaiaID(fake_identity.gaiaId)));
  EXPECT_FALSE(updated_items[0].managed);
}

// Tests that updating `kRestrictAccountsToPatterns` while signed in reloads the
// consumer, and that updating a restricted identity on the device is ignored.
TEST_F(ManageAccountsMediatorTest,
       TestRestrictionReloadsConsumerAndIgnoresRestrictedIdentityUpdate) {
  FakeSystemIdentity* primary_identity =
      [FakeSystemIdentity identityWithEmail:@"allowed@gmail.com"];
  FakeSystemIdentity* restricted_identity =
      [FakeSystemIdentity identityWithEmail:@"restricted@gmail.com"];
  AddAndSignInIdentity(primary_identity);
  AddIdentity(restricted_identity);
  // Adding an identity on the device while signed in reloads the consumer.
  EXPECT_EQ(1, consumer_.reloadAllItemsCallCount);

  // Restricting accounts while signed in should reload the consumer.
  local_state()->SetList(prefs::kRestrictAccountsToPatterns,
                         base::ListValue().Append("allowed*"));
  EXPECT_EQ(2, consumer_.reloadAllItemsCallCount);
  EXPECT_THAT(consumer_.identityViewItems,
              testing::ElementsAre(HasGaiaID(primary_identity.gaiaId)));

  // Updating the restricted identity should be ignored.
  fake_system_identity_manager()->FireIdentityUpdatedNotification(
      restricted_identity);
  EXPECT_EQ(2, consumer_.reloadAllItemsCallCount);
  EXPECT_THAT(consumer_.identityViewItems,
              testing::ElementsAre(HasGaiaID(primary_identity.gaiaId)));

  // Updating the allowed identity should update the consumer.
  primary_identity.userFullName = @"Updated Name";
  fake_system_identity_manager()->FireIdentityUpdatedNotification(
      primary_identity);
  EXPECT_EQ(2, consumer_.reloadAllItemsCallCount);
  const std::vector<IdentityViewData*>& items = consumer_.identityViewItems;
  ASSERT_THAT(items, testing::ElementsAre(HasGaiaID(primary_identity.gaiaId)));
  EXPECT_NSEQ(@"Updated Name", items[0].userFullName);

  // Lifting the restriction while signed in should reload the consumer.
  local_state()->SetList(prefs::kRestrictAccountsToPatterns, base::ListValue());
  EXPECT_EQ(3, consumer_.reloadAllItemsCallCount);
  EXPECT_THAT(consumer_.identityViewItems,
              testing::ElementsAre(HasGaiaID(primary_identity.gaiaId),
                                   HasGaiaID(restricted_identity.gaiaId)));
}
