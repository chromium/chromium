// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/signin/model/chrome_account_manager_service.h"

#import <set>
#import <string>
#import <vector>

#import "base/memory/raw_ptr.h"
#import "base/values.h"
#import "components/signin/public/base/signin_pref_names.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/system_identity.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

FakeSystemIdentity* foo1_identity =
    [FakeSystemIdentity identityWithEmail:@"foo1@gmail.com"];
FakeSystemIdentity* foo2_identity =
    [FakeSystemIdentity identityWithEmail:@"foo2@gmail.com"];
FakeSystemIdentity* bar1_identity =
    [FakeSystemIdentity identityWithEmail:@"bar1@gmail.com"];
FakeSystemIdentity* bar2_identity =
    [FakeSystemIdentity identityWithEmail:@"bar2@gmail.com"];
FakeSystemIdentity* foo_managed_identity =
    [FakeSystemIdentity identityWithEmail:@"foo_managed@example.com"];
FakeSystemIdentity* bar_managed_identity =
    [FakeSystemIdentity identityWithEmail:@"bar_managed@example.com"];

}  // namespace

class ChromeAccountManagerServiceTest : public PlatformTest {
 public:
  ChromeAccountManagerServiceTest() {
    profile_ =
        profile_manager_.AddProfileWithBuilder(TestProfileIOS::Builder());

    account_manager_ =
        ChromeAccountManagerServiceFactory::GetForProfile(profile_);
  }

  ~ChromeAccountManagerServiceTest() override {
    account_manager_ = nullptr;
    profile_ = nullptr;
  }

  // Adds identities to the identity service.
  void AddIdentities() {
    FakeSystemIdentityManager* system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    system_identity_manager->AddIdentity(foo1_identity);
    system_identity_manager->AddIdentity(foo2_identity);
    system_identity_manager->AddIdentity(bar1_identity);
    system_identity_manager->AddIdentity(bar2_identity);
  }

  // Adds managed identities to the identity service. They are assigned to
  // separate profiles, so `IsValidIdentity()` is false for them in `profile_`.
  void AddManagedIdentities() {
    FakeSystemIdentityManager* system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    system_identity_manager->AddIdentity(foo_managed_identity);
    system_identity_manager->AddIdentity(bar_managed_identity);
  }

  // Sets a restricted pattern.
  void SetPattern(const std::string& pattern) {
    base::ListValue allowed_patterns;
    allowed_patterns.Append(pattern);
    GetApplicationContext()->GetLocalState()->SetList(
        prefs::kRestrictAccountsToPatterns, std::move(allowed_patterns));
  }

 protected:
  class ChromeAccountManagerServiceObserver
      : public ChromeAccountManagerService::Observer {
   public:
    // ChromeAccountManagerService::Observer:
    void OnIdentitiesInProfileChanged() final {
      on_identities_in_profile_changed_called_count += 1;
      list_change_events.push_back("in_profile");
    }
    void OnIdentitiesOnDeviceChanged() final {
      on_identities_on_device_changed_called_count += 1;
      list_change_events.push_back("on_device");
    }
    void OnIdentityInProfileUpdated(id<SystemIdentity> identity) final {
      on_identity_in_profile_updated_called_count += 1;
    }
    void OnIdentityOnDeviceUpdated(id<SystemIdentity> identity) final {
      on_identity_on_device_updated_called_count += 1;
    }
    void OnAccessTokenRefreshFailed(id<SystemIdentity> identity,
                                    id<RefreshAccessTokenError> error,
                                    const std::set<std::string>& scopes) final {
      on_access_token_refresh_failed_called_count += 1;
    }
    void OnAccountRestrictionChanged() final {
      on_account_restriction_changed_called_count += 1;
    }

    int on_identities_in_profile_changed_called_count = 0;
    int on_identities_on_device_changed_called_count = 0;
    int on_identity_in_profile_updated_called_count = 0;
    int on_identity_on_device_updated_called_count = 0;
    int on_access_token_refresh_failed_called_count = 0;
    int on_account_restriction_changed_called_count = 0;
    std::vector<std::string> list_change_events;
  };

  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  web::WebTaskEnvironment task_environment_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  raw_ptr<ChromeAccountManagerService> account_manager_ = nullptr;
};

// Tests to get identities when the restricted pattern is not set.
TEST_F(ChromeAccountManagerServiceTest, TestHasIdentities) {
  EXPECT_FALSE(account_manager_->HasIdentities());
  EXPECT_EQ((int)[account_manager_->GetAllIdentities() count], 0);

  AddIdentities();
  EXPECT_TRUE(account_manager_->HasIdentities());
  EXPECT_EQ((int)[account_manager_->GetAllIdentities() count], 4);
}

// Tests to get identity when the restricted pattern matches only one identity.
TEST_F(ChromeAccountManagerServiceTest,
       TestGetIdentityWithValidRestrictedPattern) {
  AddIdentities();
  EXPECT_TRUE(account_manager_->HasIdentities());

  SetPattern("foo1*");
  EXPECT_TRUE(account_manager_->IsValidIdentity(foo1_identity.gaiaId));
  EXPECT_FALSE(account_manager_->IsValidIdentity(foo2_identity.gaiaId));
  EXPECT_FALSE(account_manager_->IsValidIdentity(bar1_identity.gaiaId));
  EXPECT_FALSE(account_manager_->IsValidIdentity(bar2_identity.gaiaId));
  EXPECT_TRUE(account_manager_->HasIdentities());
  EXPECT_EQ((int)[account_manager_->GetAllIdentities() count], 1);

  SetPattern("foo2*");
  EXPECT_FALSE(account_manager_->IsValidIdentity(foo1_identity.gaiaId));
  EXPECT_TRUE(account_manager_->IsValidIdentity(foo2_identity.gaiaId));
  EXPECT_FALSE(account_manager_->IsValidIdentity(bar1_identity.gaiaId));
  EXPECT_FALSE(account_manager_->IsValidIdentity(bar2_identity.gaiaId));
  EXPECT_TRUE(account_manager_->HasIdentities());
  EXPECT_EQ((int)[account_manager_->GetAllIdentities() count], 1);
}

// Tests to get identities when the restricted pattern matches several
// identities.
TEST_F(ChromeAccountManagerServiceTest,
       TestGetIdentitiesWithValidRestrictedPattern) {
  AddIdentities();
  EXPECT_TRUE(account_manager_->HasIdentities());

  SetPattern("bar*");
  EXPECT_FALSE(account_manager_->IsValidIdentity(foo1_identity.gaiaId));
  EXPECT_FALSE(account_manager_->IsValidIdentity(foo2_identity.gaiaId));
  EXPECT_TRUE(account_manager_->IsValidIdentity(bar1_identity.gaiaId));
  EXPECT_TRUE(account_manager_->IsValidIdentity(bar2_identity.gaiaId));
  EXPECT_TRUE(account_manager_->HasIdentities());
  EXPECT_EQ((int)[account_manager_->GetAllIdentities() count], 2);
}

// Tests to get identity when the restricted pattern doesn't match any identity.
TEST_F(ChromeAccountManagerServiceTest,
       TestGetIdentityWithInvalidRestrictedPattern) {
  AddIdentities();
  EXPECT_TRUE(account_manager_->HasIdentities());

  SetPattern("none*");
  EXPECT_FALSE(account_manager_->IsValidIdentity(foo1_identity.gaiaId));
  EXPECT_FALSE(account_manager_->IsValidIdentity(foo2_identity.gaiaId));
  EXPECT_FALSE(account_manager_->IsValidIdentity(bar1_identity.gaiaId));
  EXPECT_FALSE(account_manager_->IsValidIdentity(bar2_identity.gaiaId));
  EXPECT_FALSE(account_manager_->HasIdentities());
  EXPECT_EQ((int)[account_manager_->GetAllIdentities() count], 0);
}

// Tests to get identity when all identities are matched by pattern.
TEST_F(ChromeAccountManagerServiceTest,
       TestGetIdentityWithAllInclusivePattern) {
  AddIdentities();
  EXPECT_TRUE(account_manager_->HasIdentities());

  SetPattern("*");
  EXPECT_TRUE(account_manager_->IsValidIdentity(foo1_identity.gaiaId));
  EXPECT_TRUE(account_manager_->IsValidIdentity(foo2_identity.gaiaId));
  EXPECT_TRUE(account_manager_->IsValidIdentity(bar1_identity.gaiaId));
  EXPECT_TRUE(account_manager_->IsValidIdentity(bar2_identity.gaiaId));
  EXPECT_TRUE(account_manager_->HasIdentities());
  EXPECT_EQ((int)[account_manager_->GetAllIdentities() count], 4);
}

// Tests that changing `kRestrictAccountsToPatterns` notifies about on-device
// identities before in-profile identities.
TEST_F(ChromeAccountManagerServiceTest, TestRestrictionChangeNotifiesLists) {
  ChromeAccountManagerServiceObserver observer;
  account_manager_->AddObserver(&observer);

  SetPattern("bar*");
  EXPECT_EQ(observer.on_identities_in_profile_changed_called_count, 1);
  EXPECT_EQ(observer.on_identities_on_device_changed_called_count, 1);
  EXPECT_THAT(observer.list_change_events,
              testing::ElementsAre("on_device", "in_profile"));

  account_manager_->RemoveObserver(&observer);
}

// Tests that `OnIdentityInProfileUpdated()` doesn't send notification for
// identities that are filtered out or assigned to another profile.
TEST_F(ChromeAccountManagerServiceTest, TestFilterIdentityInProfileUpdate) {
  ChromeAccountManagerServiceObserver observer;
  account_manager_->AddObserver(&observer);
  // Keep only bar identities.
  SetPattern("bar*");
  AddIdentities();
  AddManagedIdentities();
  EXPECT_EQ(observer.on_identity_in_profile_updated_called_count, 0);

  // Foo identity is filtered out, an update doesn't call the observer.
  account_manager_->OnIdentityInProfileUpdated(foo2_identity);
  EXPECT_EQ(observer.on_identity_in_profile_updated_called_count, 0);
  // Bar identity is not filtered out, an update calls the observer.
  account_manager_->OnIdentityInProfileUpdated(bar1_identity);
  EXPECT_EQ(observer.on_identity_in_profile_updated_called_count, 1);
  // Managed identities are not in `profile_`, updates don't call the observer.
  account_manager_->OnIdentityInProfileUpdated(foo_managed_identity);
  account_manager_->OnIdentityInProfileUpdated(bar_managed_identity);
  EXPECT_EQ(observer.on_identity_in_profile_updated_called_count, 1);

  EXPECT_EQ(observer.on_identity_on_device_updated_called_count, 0);
  EXPECT_EQ(observer.on_access_token_refresh_failed_called_count, 0);
  account_manager_->RemoveObserver(&observer);
}

// Tests that `OnIdentityOnDeviceUpdated()` doesn't send notification for
// identities that are filtered out, including identities assigned to another
// profile, and forwards allowed identities assigned to another profile.
TEST_F(ChromeAccountManagerServiceTest, TestFilterIdentityOnDeviceUpdate) {
  ChromeAccountManagerServiceObserver observer;
  account_manager_->AddObserver(&observer);
  // Keep only bar identities.
  SetPattern("bar*");
  AddIdentities();
  AddManagedIdentities();
  EXPECT_EQ(observer.on_identity_on_device_updated_called_count, 0);

  // Foo identity is filtered out, an update doesn't call the observer.
  account_manager_->OnIdentityOnDeviceUpdated(foo2_identity);
  EXPECT_EQ(observer.on_identity_on_device_updated_called_count, 0);
  // Bar identity is not filtered out, an update calls the observer.
  account_manager_->OnIdentityOnDeviceUpdated(bar1_identity);
  EXPECT_EQ(observer.on_identity_on_device_updated_called_count, 1);
  // Restricted managed identity is filtered out.
  account_manager_->OnIdentityOnDeviceUpdated(foo_managed_identity);
  EXPECT_EQ(observer.on_identity_on_device_updated_called_count, 1);
  // Allowed managed identity is forwarded even though it is not in `profile_`.
  account_manager_->OnIdentityOnDeviceUpdated(bar_managed_identity);
  EXPECT_EQ(observer.on_identity_on_device_updated_called_count, 2);

  EXPECT_EQ(observer.on_identity_in_profile_updated_called_count, 0);
  EXPECT_EQ(observer.on_access_token_refresh_failed_called_count, 0);
  account_manager_->RemoveObserver(&observer);
}

// Tests that `OnIdentityAccessTokenRefreshFailed()` doesn't send notification
// for identities that are filtered out.
TEST_F(ChromeAccountManagerServiceTest, TestFilterAccessTokenRefreshFailed) {
  ChromeAccountManagerServiceObserver observer;
  account_manager_->AddObserver(&observer);
  // Keep only bar identities.
  SetPattern("bar*");
  AddIdentities();
  EXPECT_EQ(observer.on_access_token_refresh_failed_called_count, 0);

  // Foo identity is filtered out, an update doesn't call the observer.
  account_manager_->OnIdentityAccessTokenRefreshFailed(foo2_identity, nil,
                                                       std::set<std::string>());
  EXPECT_EQ(observer.on_access_token_refresh_failed_called_count, 0);
  // Bar identity is not filtered out, an update calls the observer.
  account_manager_->OnIdentityAccessTokenRefreshFailed(bar1_identity, nil,
                                                       std::set<std::string>());
  EXPECT_EQ(observer.on_access_token_refresh_failed_called_count, 1);

  EXPECT_EQ(observer.on_identity_in_profile_updated_called_count, 0);
  EXPECT_EQ(observer.on_identity_on_device_updated_called_count, 0);
  account_manager_->RemoveObserver(&observer);
}

// Tests that `OnAccountRestrictionChanged()` is called when
// `kRestrictAccountsToPatterns` changes until the observer is removed.
TEST_F(ChromeAccountManagerServiceTest, TestOnAccountRestrictionChanged) {
  ChromeAccountManagerServiceObserver observer;
  account_manager_->AddObserver(&observer);
  EXPECT_EQ(observer.on_account_restriction_changed_called_count, 0);

  SetPattern("*@example.com");
  EXPECT_EQ(observer.on_account_restriction_changed_called_count, 1);
  EXPECT_TRUE(account_manager_->IsEmailRestricted("foo1@gmail.com"));
  EXPECT_FALSE(account_manager_->IsEmailRestricted("foo1@example.com"));

  account_manager_->RemoveObserver(&observer);
  SetPattern("*@gmail.com");
  EXPECT_EQ(observer.on_account_restriction_changed_called_count, 1);
}
