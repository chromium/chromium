// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/profile_registry/profile_registry_service_factory.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_names.h"
#include "chrome/browser/browser_actuator/profile_registry/profile_registry_keychain_store_mac.h"
#include "chrome/browser/browser_actuator/profile_registry/profile_registry_metrics.h"
#include "chrome/browser/browser_actuator/profile_registry/profile_registry_service.h"
#include "chrome/browser/prefs/browser_prefs.h"
#include "chrome/browser/profiles/nuke_profile_directory_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_init_params.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/common/chrome_paths_internal.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/browser_actuator/public/features.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync_device_info/fake_device_info_sync_service.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_task_environment.h"
#include "crypto/apple/scoped_fake_keychain_v2.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace browser_actuator {
namespace {

std::unique_ptr<KeyedService> BuildFakeDeviceInfoSyncService(
    content::BrowserContext* context) {
  return std::make_unique<syncer::FakeDeviceInfoSyncService>();
}

std::unique_ptr<KeyedService> BuildNoService(content::BrowserContext* context) {
  return nullptr;
}

class ProfileRegistryServiceFactoryTest : public testing::Test {
 protected:
  void SetUp() override {
    chrome::SetUsingDefaultUserDataDirectoryForTesting(true);
  }

  void TearDown() override {
    chrome::SetUsingDefaultUserDataDirectoryForTesting(std::nullopt);
  }

  std::unique_ptr<TestingProfile> BuildProfile(
      TestingProfile::Builder& builder) {
    builder.AddTestingFactory(DeviceInfoSyncServiceFactory::GetInstance(),
                              base::BindOnce(&BuildFakeDeviceInfoSyncService));
    return builder.Build();
  }

  std::unique_ptr<TestingProfile> BuildProfile() {
    TestingProfile::Builder builder;
    return BuildProfile(builder);
  }

  // Creates a profile at `path` whose `ProfileAttributesEntry` starts out
  // ephemeral and omitted if `created_hidden`, signs it in, then finishes
  // profile setup the way `FinalizeNewProfileSetup()` does. Returns the number
  // of registry items in the Keychain afterwards. Expects no item to exist
  // while the profile is hidden.
  size_t CountRegistryItemsAfterSignInAndSetup(
      TestingProfileManager& profile_manager,
      const base::FilePath& path,
      bool created_hidden) {
    ProfileAttributesInitParams init_params;
    init_params.profile_path = path;
    init_params.profile_name = u"New";
    profile_manager.profile_attributes_storage()->AddProfile(
        std::move(init_params));
    ProfileAttributesEntry* entry =
        profile_manager.profile_attributes_storage()
            ->GetProfileAttributesWithPath(path);
    CHECK(entry);
    if (created_hidden) {
      entry->SetIsEphemeral(true);
      entry->SetIsOmitted(true);
    }

    TestingProfile::Builder builder;
    builder.SetPath(path);
    builder.AddTestingFactory(DeviceInfoSyncServiceFactory::GetInstance(),
                              base::BindOnce(&BuildFakeDeviceInfoSyncService));
    std::unique_ptr<TestingProfile> profile =
        IdentityTestEnvironmentProfileAdaptor::
            CreateProfileForIdentityTestEnvironment(builder);
    IdentityTestEnvironmentProfileAdaptor identity_adaptor(profile.get());
    identity_adaptor.identity_test_env()->MakePrimaryAccountAvailable(
        "user@example.com", signin::ConsentLevel::kSignin);

    auto flush = [&] {
      if (ProfileRegistryService* service =
              ProfileRegistryServiceFactory::GetForProfile(profile.get())) {
        base::test::TestFuture<void> flushed;
        service->FlushForTesting(flushed.GetCallback());
        EXPECT_TRUE(flushed.Wait());
      }
    };
    if (created_hidden) {
      flush();
      const std::optional<std::vector<ProfileRegistryKeychainItem>> items =
          ReadAllProfileRegistryEntriesFromKeychain();
      EXPECT_TRUE(items.has_value() && items->empty());
    }

    entry->SetIsOmitted(false);
    entry->SetIsEphemeral(false);

    flush();
    const std::optional<std::vector<ProfileRegistryKeychainItem>> items =
        ReadAllProfileRegistryEntriesFromKeychain();
    return items.has_value() ? items->size() : 0u;
  }

  base::test::ScopedFeatureList feature_list_{kBrowserActuatorProfileRegistry};
  // The fake keychain reports its own access group as the binary's
  // entitlement.
  std::optional<crypto::apple::ScopedFakeKeychainV2> fake_keychain_{
      std::in_place, kLocalActuationKeychainAccessGroup};
  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(ProfileRegistryServiceFactoryTest, CreatesServiceWithRegularProfile) {
  base::HistogramTester histogram_tester;
  std::unique_ptr<TestingProfile> profile = BuildProfile();
  // With this gate closed, `GetForProfile()` can only return a service that
  // was created along with the profile.
  chrome::SetUsingDefaultUserDataDirectoryForTesting(false);

  EXPECT_NE(ProfileRegistryServiceFactory::GetForProfile(profile.get()),
            nullptr);
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.ServiceCreationResult",
      ProfileRegistryServiceCreationResult::kCreated, 1);
}

TEST_F(ProfileRegistryServiceFactoryTest, NoServiceWhenFeatureDisabled) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList disabled;
  disabled.InitAndDisableFeature(kBrowserActuatorProfileRegistry);
  std::unique_ptr<TestingProfile> profile = BuildProfile();

  EXPECT_EQ(ProfileRegistryServiceFactory::GetForProfile(profile.get()),
            nullptr);
  histogram_tester.ExpectTotalCount(
      "Browser.Actuator.ProfileRegistry.ServiceCreationResult", 0);
}

TEST_F(ProfileRegistryServiceFactoryTest, NoServiceForNonDefaultUserDataDir) {
  base::HistogramTester histogram_tester;
  chrome::SetUsingDefaultUserDataDirectoryForTesting(false);
  std::unique_ptr<TestingProfile> profile = BuildProfile();

  EXPECT_EQ(ProfileRegistryServiceFactory::GetForProfile(profile.get()),
            nullptr);
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.ServiceCreationResult",
      ProfileRegistryServiceCreationResult::kNonDefaultUserDataDir, 1);
}

TEST_F(ProfileRegistryServiceFactoryTest, NoServiceWithoutEntitlement) {
  base::HistogramTester histogram_tester;
  fake_keychain_.emplace("TEAMID.com.example.other-group");
  std::unique_ptr<TestingProfile> profile = BuildProfile();

  EXPECT_EQ(ProfileRegistryServiceFactory::GetForProfile(profile.get()),
            nullptr);
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.ServiceCreationResult",
      ProfileRegistryServiceCreationResult::kMissingKeychainEntitlement, 1);
}

TEST_F(ProfileRegistryServiceFactoryTest, NoServiceForOffTheRecordProfile) {
  std::unique_ptr<TestingProfile> profile = BuildProfile();
  base::HistogramTester histogram_tester;
  Profile* otr_profile =
      profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);

  EXPECT_EQ(ProfileRegistryServiceFactory::GetForProfile(otr_profile), nullptr);
  histogram_tester.ExpectTotalCount(
      "Browser.Actuator.ProfileRegistry.ServiceCreationResult", 0);
}

// Control for the test below: the same steps for a profile that was never
// ephemeral.
TEST_F(ProfileRegistryServiceFactoryTest, PublishesProfileCreatedVisible) {
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp());

  EXPECT_EQ(CountRegistryItemsAfterSignInAndSetup(
                profile_manager,
                profile_manager.profiles_dir().AppendASCII("VisibleProfile"),
                /*created_hidden=*/false),
            1u);
}

// The profile picker creates a profile hidden (ephemeral and omitted) and
// clears both once the user finishes setting it up.
TEST_F(ProfileRegistryServiceFactoryTest,
       PublishesProfileCreatedHiddenOnceSetupFinishes) {
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp());

  EXPECT_EQ(CountRegistryItemsAfterSignInAndSetup(
                profile_manager,
                profile_manager.profiles_dir().AppendASCII("HiddenProfile"),
                /*created_hidden=*/true),
            1u);
}

TEST_F(ProfileRegistryServiceFactoryTest,
       CreatesServiceWhenEphemeralProfilesForced) {
  auto pref_service =
      std::make_unique<sync_preferences::TestingPrefServiceSyncable>();
  RegisterUserProfilePrefs(pref_service->registry());
  pref_service->SetBoolean(prefs::kForceEphemeralProfiles, true);
  TestingProfile::Builder builder;
  builder.SetPrefService(std::move(pref_service));
  std::unique_ptr<TestingProfile> profile = BuildProfile(builder);

  EXPECT_NE(ProfileRegistryServiceFactory::GetForProfile(profile.get()),
            nullptr);
}

TEST_F(ProfileRegistryServiceFactoryTest,
       CreatesServiceForProfileBeingDeleted) {
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp());
  const base::FilePath path =
      profile_manager.profiles_dir().AppendASCII("DeletedProfile");
  ProfileAttributesInitParams init_params;
  init_params.profile_path = path;
  init_params.profile_name = u"Deleted";
  profile_manager.profile_attributes_storage()->AddProfile(
      std::move(init_params));
  // `MarkProfileDirectoryForDeletion()` marks the profile ephemeral before
  // profile init, as when Chrome deletes an unloaded profile.
  MarkProfileDirectoryForDeletion(path);
  TestingProfile::Builder builder;
  builder.SetPath(path);
  std::unique_ptr<TestingProfile> profile = BuildProfile(builder);

  EXPECT_NE(ProfileRegistryServiceFactory::GetForProfile(profile.get()),
            nullptr);
}

TEST_F(ProfileRegistryServiceFactoryTest,
       NoServiceWithoutDeviceInfoSyncService) {
  base::HistogramTester histogram_tester;
  TestingProfile::Builder builder;
  builder.AddTestingFactory(DeviceInfoSyncServiceFactory::GetInstance(),
                            base::BindOnce(&BuildNoService));
  std::unique_ptr<TestingProfile> profile = builder.Build();

  EXPECT_EQ(ProfileRegistryServiceFactory::GetForProfile(profile.get()),
            nullptr);
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.ServiceCreationResult",
      ProfileRegistryServiceCreationResult::kMissingDependencies, 1);
}

}  // namespace
}  // namespace browser_actuator
