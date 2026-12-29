// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_MODEL_PROFILE_TEST_TEST_PROFILE_MANAGER_IOS_H_
#define IOS_CHROME_BROWSER_SHARED_MODEL_PROFILE_TEST_TEST_PROFILE_MANAGER_IOS_H_

#include <map>
#include <memory>

#include "base/gtest_prod_util.h"
#include "base/observer_list.h"
#include "ios/chrome/browser/shared/model/profile/mutable_profile_attributes_storage_ios.h"
#include "ios/chrome/browser/shared/model/profile/profile_ios.h"
#include "ios/chrome/browser/shared/model/profile/profile_manager_ios.h"
#include "ios/chrome/browser/shared/model/profile/profile_manager_observer_ios.h"
#include "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"

class AccountProfileMapper;
class GaiaId;

// ProfileManagerIOS implementation for tests.
//
// Register itself with the TestApplicationContext on creation. Requires
// the ApplicationContext's local State to be created before this object.
class TestProfileManagerIOS : public ProfileManagerIOS {
 public:
  TestProfileManagerIOS();

  TestProfileManagerIOS(const TestProfileManagerIOS&) = delete;
  TestProfileManagerIOS& operator=(const TestProfileManagerIOS&) = delete;

  ~TestProfileManagerIOS() override;

  // ProfileManagerIOS:
  void PrepareForDestruction() override;
  void AddObserver(ProfileManagerObserverIOS* observer) override;
  void RemoveObserver(ProfileManagerObserverIOS* observer) override;
  ProfileIOS* GetProfileWithName(std::string_view name) override;
  std::vector<ProfileIOS*> GetLoadedProfiles() const override;
  bool HasProfileWithName(std::string_view name) const override;
  bool CanCreateProfileWithName(std::string_view name) const override;
  std::string ReserveNewProfileName() override;
  bool CanDeleteProfileWithName(std::string_view name) const override;
  bool LoadProfileAsync(std::string_view name,
                        ProfileLoadedCallback initialized_callback,
                        ProfileLoadedCallback created_callback) override;
  bool CreateProfileAsync(std::string_view name,
                          ProfileLoadedCallback initialized_callback,
                          ProfileLoadedCallback created_callback) override;
  void MarkProfileForDeletion(std::string_view name) override;
  bool IsProfileMarkedForDeletion(std::string_view name) const override;
  void PurgeProfilesMarkedForDeletion(base::OnceClosure callback) override;
  ProfileAttributesStorageIOS* GetProfileAttributesStorage() override;
  base::FilePath GetProfilePath(std::string_view name) override;

  // Builds and adds the personal `TestProfileIOS` using `builder`. If no
  // personal profile name has been reserved yet, reserves a new one; otherwise
  // builds the already-reserved unloaded personal profile (e.g. after
  // `AccountProfileMapper::MakePersonalProfileManagedWithGaiaID()`). Must only
  // be called when the current personal profile has not been added yet. To add
  // a managed profile, use `AddManagedProfileWithBuilder()` from
  // `ios/chrome/browser/signin/model/signin_test_util.h`. Returns a pointer to
  // the new object.
  TestProfileIOS* AddProfileWithBuilder(TestProfileIOS::Builder builder);

 private:
  // Only `AddManagedProfileWithBuilder()` (via `SigninTestUtil`) and the
  // allowlisted tests below may create a managed profile directly without
  // signing it in via `AuthenticationService`. Other tests should use
  // `AddManagedProfileWithBuilder()` from
  // `ios/chrome/browser/signin/model/signin_test_util.h`.
  friend class AuthenticationFlowTest;
  friend class SigninTestUtil;
  FRIEND_TEST_ALL_PREFIXES(
      RemoteActorPolicyUtilTest,
      NonPersonalProfileRequiresPolicyEnabledBeforeAccountInfoLoads);
  FRIEND_TEST_ALL_PREFIXES(TestProfileManagerIOSTest,
                           AddManagedProfileForGaiaIDWithBuilder);

  // Builds and adds a `TestProfileIOS` for the managed profile associated with
  // `gaia_id` using `builder`. The personal profile must already have been
  // added, and the managed identity must already be registered in
  // `SystemIdentityManager` so that `AccountProfileMapper` has reserved a
  // profile name for `gaia_id`. Returns a pointer to the new object.
  TestProfileIOS* AddManagedProfileForGaiaIDWithBuilder(
      const GaiaId& gaia_id,
      TestProfileIOS::Builder builder);

  // Builds and adds a `TestProfileIOS` with `profile_name` using `builder`.
  TestProfileIOS* AddProfileWithBuilderAndName(TestProfileIOS::Builder builder,
                                               std::string_view profile_name);

  // Returns a ScopedProfileKeepAliveIOS for `profile`.
  ScopedProfileKeepAliveIOS CreateScopedProfileKeepAlive(ProfileIOS* profile);

  // Storage for the TestProfileIOS.
  using ProfileMap =
      std::map<std::string, std::unique_ptr<TestProfileIOS>, std::less<>>;

  // The ProfileAttributesStorageIOS owned by this instance.
  std::unique_ptr<MutableProfileAttributesStorageIOS>
      profile_attributes_storage_;

  std::unique_ptr<AccountProfileMapper> account_profile_mapper_;

  // The path in which the Profiles' data are stored.
  const base::FilePath profile_data_dir_;

  // Mapping of name to TestProfileIOS instances.
  ProfileMap profiles_map_;

  // The list of registered observers.
  // TODO(crbug.com/484371187): Investigate if reentrancy can be removed.
  base::ObserverList<
      ProfileManagerObserverIOS,
      true,
      base::ObserverListReentrancyPolicy::kAllowReentrancyUntriaged>
      observers_;
};

#endif  // IOS_CHROME_BROWSER_SHARED_MODEL_PROFILE_TEST_TEST_PROFILE_MANAGER_IOS_H_
