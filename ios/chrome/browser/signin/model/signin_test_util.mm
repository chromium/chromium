// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/signin/model/signin_test_util.h"

#import <string_view>
#import <utility>

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/values.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/signin_pref_names.h"
#import "google_apis/gaia/gaia_id.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/system_identity.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"

// C++ bridge declared in the global (not anonymous) namespace so
// `TestProfileManagerIOS` can friend it. Lets `AddManagedProfileWithBuilder()`
// call `AddManagedProfileForGaiaIDWithBuilder()` without adding Objective-C
// types to `test_profile_manager_ios.h`.
class SigninTestUtil {
 public:
  static TestProfileIOS* AddManagedProfileForGaiaIDWithBuilder(
      TestProfileManagerIOS& profile_manager,
      const GaiaId& gaia_id,
      TestProfileIOS::Builder builder) {
    return profile_manager.AddManagedProfileForGaiaIDWithBuilder(
        gaia_id, std::move(builder));
  }
};

TestProfileIOS* AddManagedProfileWithBuilder(
    TestProfileManagerIOS& profile_manager,
    id<SystemIdentity> managed_identity,
    TestProfileIOS::Builder builder) {
  // `CHECK()`s are used in this function because `ASSERT_*()`s produce a void
  // return, which cannot be used in a function returning a pointer.
  CHECK(managed_identity);
  FakeSystemIdentityManager* system_identity_manager =
      FakeSystemIdentityManager::FromSystemIdentityManager(
          GetApplicationContext()->GetSystemIdentityManager());
  if (!system_identity_manager->ContainsIdentity(managed_identity)) {
    system_identity_manager->AddIdentity(managed_identity);
  }
  builder.AddTestingFactory(AuthenticationServiceFactory::GetInstance(),
                            AuthenticationServiceFactory::GetDefaultFactory());
  builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                            base::BindOnce(&CreateTestSyncService));
  TestProfileIOS* managed_profile =
      SigninTestUtil::AddManagedProfileForGaiaIDWithBuilder(
          profile_manager, managed_identity.gaiaId, std::move(builder));
  AuthenticationService* authentication_service =
      AuthenticationServiceFactory::GetForProfile(managed_profile);
  CHECK(authentication_service);
  CHECK(authentication_service->HasPrimaryIdentity());
  return managed_profile;
}

void SetRestrictAccountsToPattern(std::string_view pattern) {
  // In unit tests, `GetApplicationContext()->GetLocalState()` is owned by a
  // per-test `IOSChromeScopedTestingLocalState` (the only caller allowed to
  // set it via `base::PassKey` on
  // `TestingApplicationContext::SetLocalState()`), and
  // `IOSChromeUnitTestSuiteInitializer` creates a fresh
  // `TestingApplicationContext` per test (asserting `!local_state_` on
  // teardown). The modified pref is therefore destroyed at the end of each test
  // and does not leak to subsequent tests.
  GetApplicationContext()->GetLocalState()->SetList(
      prefs::kRestrictAccountsToPatterns, base::ListValue().Append(pattern));
}
