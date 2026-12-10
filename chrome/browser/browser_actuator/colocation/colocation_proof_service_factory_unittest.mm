// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/colocation/colocation_proof_service_factory.h"

#import <Foundation/Foundation.h>
#import <Security/Security.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/apple/bridging.h"
#include "base/apple/scoped_cftyperef.h"
#include "base/containers/to_vector.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/strings/sys_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/browser_actuator/colocation/colocation_proof_signer.h"
#include "chrome/browser/browser_actuator/colocation/test_support/fake_colocation_proof_signer.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_names.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_service_name.h"
#include "chrome/browser/prefs/browser_prefs.h"
#include "chrome/browser/profiles/nuke_profile_directory_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_init_params.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/common/chrome_paths_internal.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/browser_actuator/public/features.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/fake_device_info_sync_service.h"
#include "components/sync_device_info/fake_device_info_tracker.h"
#include "components/sync_device_info/fake_local_device_info_provider.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_task_environment.h"
#include "crypto/apple/fake_keychain_v2.h"
#include "crypto/apple/scoped_fake_keychain_v2.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/gtest_mac.h"

namespace browser_actuator {
namespace {

using ::base::apple::CFToNSPtrCast;

constexpr auto kKeyset = std::to_array<uint8_t>({0x08, 0x01, 0x02, 0x03});

// Enables `kBrowserActuatorColocationProof`, the default user data directory,
// the Keychain access group entitlement, and a fake signer so individual tests
// can flip one gate at a time.
class ColocationProofServiceFactoryTest : public testing::Test {
 protected:
  ColocationProofServiceFactoryTest() {
    feature_list_.InitAndEnableFeature(kBrowserActuatorColocationProof);
    chrome::SetUsingDefaultUserDataDirectoryForTesting(true);
    ColocationProofServiceFactory::SetSignerFactoryForTesting(
        base::BindRepeating(
            [](Profile*) -> std::unique_ptr<ColocationProofSigner> {
              return std::make_unique<FakeColocationProofSigner>();
            }));
  }

  ~ColocationProofServiceFactoryTest() override {
    ColocationProofServiceFactory::SetSignerFactoryForTesting({});
    chrome::SetUsingDefaultUserDataDirectoryForTesting(std::nullopt);
  }

  TestingProfileManager& EnsureProfileManager() {
    if (!profile_manager_) {
      profile_manager_ = std::make_unique<TestingProfileManager>(
          TestingBrowserProcess::GetGlobal());
      EXPECT_TRUE(profile_manager_->SetUp());
    }
    return *profile_manager_;
  }

  // Makes the factory's signers sign with `kKeyset`.
  void UseSigningKey() {
    ColocationProofServiceFactory::SetSignerFactoryForTesting(
        base::BindRepeating(
            [](Profile*) -> std::unique_ptr<ColocationProofSigner> {
              auto signer = std::make_unique<FakeColocationProofSigner>();
              static constexpr auto kSignature =
                  std::to_array<uint8_t>({0x30, 0x06, 0xaa, 0xbb});
              signer->SetSigningKey(kKeyset, kSignature);
              return signer;
            }));
  }

  // Returns factories that give a profile local `DeviceInfo` publishing
  // `kKeyset`.
  TestingProfile::TestingFactories DeviceInfoWithKeysetFactories() {
    TestingProfile::TestingFactories testing_factories;
    testing_factories.emplace_back(
        DeviceInfoSyncServiceFactory::GetInstance(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              auto service =
                  std::make_unique<syncer::FakeDeviceInfoSyncService>();
              service->GetLocalDeviceInfoProvider()
                  ->GetMutableDeviceInfo()
                  ->set_browser_actuator_info(
                      syncer::DeviceInfo::BrowserActuatorInfo{
                          .colocation_serialized_tink_keyset =
                              base::ToVector(kKeyset)});
              return service;
            }));
    return testing_factories;
  }

  base::test::ScopedFeatureList feature_list_;
  std::optional<crypto::apple::ScopedFakeKeychainV2> fake_keychain_{
      std::in_place, kLocalActuationKeychainAccessGroup};
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  std::unique_ptr<TestingProfileManager> profile_manager_;
};

TEST_F(ColocationProofServiceFactoryTest, CreatesServiceForRegularProfile) {
  TestingProfile* profile =
      EnsureProfileManager().CreateTestingProfile("regular");
  // Closing this gate proves the service was created along with the profile.
  chrome::SetUsingDefaultUserDataDirectoryForTesting(false);
  EXPECT_NE(ColocationProofServiceFactory::GetForProfile(profile), nullptr);
}

TEST_F(ColocationProofServiceFactoryTest, WritesProofUnderProfileKey) {
  UseSigningKey();
  TestingProfile* profile = EnsureProfileManager().CreateTestingProfile(
      "regular", DeviceInfoWithKeysetFactories());

  ASSERT_NE(ColocationProofServiceFactory::GetForProfile(profile), nullptr);
  task_environment_.RunUntilIdle();

  const std::vector<base::apple::ScopedCFTypeRef<CFDictionaryRef>> items =
      fake_keychain_->keychain()->items();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_NSEQ(
      CFToNSPtrCast(items[0].get())[CFToNSPtrCast(kSecAttrAccount)],
      base::SysUTF8ToNSString(GetLocalActuationProfileKey(profile->GetPath())));
}

TEST_F(ColocationProofServiceFactoryTest,
       ReturnsNullWithoutProfileManagerInTests) {
  ASSERT_EQ(TestingBrowserProcess::GetGlobal()->profile_manager(), nullptr);
  TestingProfile profile;
  EXPECT_EQ(ColocationProofServiceFactory::GetForProfile(&profile), nullptr);
}

TEST_F(ColocationProofServiceFactoryTest,
       ReturnsNullByDefaultUntilSignerWiredUp) {
  ColocationProofServiceFactory::SetSignerFactoryForTesting({});

  TestingProfile* profile =
      EnsureProfileManager().CreateTestingProfile("regular");
  EXPECT_EQ(ColocationProofServiceFactory::GetForProfile(profile), nullptr);
}

TEST_F(ColocationProofServiceFactoryTest, ReturnsNullWhenFeatureDisabled) {
  base::test::ScopedFeatureList disabled_feature;
  disabled_feature.InitAndDisableFeature(kBrowserActuatorColocationProof);

  TestingProfile* profile =
      EnsureProfileManager().CreateTestingProfile("regular");
  EXPECT_EQ(ColocationProofServiceFactory::GetForProfile(profile), nullptr);
}

TEST_F(ColocationProofServiceFactoryTest, ReturnsNullForOffTheRecordProfile) {
  TestingProfile* profile =
      EnsureProfileManager().CreateTestingProfile("regular");
  Profile* otr_profile =
      profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);

  EXPECT_EQ(ColocationProofServiceFactory::GetForProfile(otr_profile), nullptr);
}

TEST_F(ColocationProofServiceFactoryTest, ReturnsNullForGuestProfile) {
  TestingProfile* guest = EnsureProfileManager().CreateGuestProfile();
  EXPECT_EQ(ColocationProofServiceFactory::GetForProfile(guest), nullptr);
}

TEST_F(ColocationProofServiceFactoryTest,
       ReturnsNullForNonDefaultUserDataDirectory) {
  chrome::SetUsingDefaultUserDataDirectoryForTesting(false);

  TestingProfile* profile =
      EnsureProfileManager().CreateTestingProfile("regular");
  EXPECT_EQ(ColocationProofServiceFactory::GetForProfile(profile), nullptr);
}

TEST_F(ColocationProofServiceFactoryTest,
       ReturnsNullWithoutKeychainEntitlement) {
  fake_keychain_.reset();
  crypto::apple::ScopedFakeKeychainV2 wrong_group_keychain{
      "TEST.other.access-group"};

  TestingProfile* profile =
      EnsureProfileManager().CreateTestingProfile("regular");
  EXPECT_EQ(ColocationProofServiceFactory::GetForProfile(profile), nullptr);
}

TEST_F(ColocationProofServiceFactoryTest,
       ReturnsNullWithoutDeviceInfoSyncService) {
  TestingProfile::TestingFactories testing_factories;
  testing_factories.emplace_back(
      DeviceInfoSyncServiceFactory::GetInstance(),
      base::BindRepeating(
          [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            return nullptr;
          }));
  TestingProfile* profile = EnsureProfileManager().CreateTestingProfile(
      "regular", std::move(testing_factories));

  EXPECT_EQ(ColocationProofServiceFactory::GetForProfile(profile), nullptr);
}

TEST_F(ColocationProofServiceFactoryTest,
       CreatesServiceWhenEphemeralProfilesAreForced) {
  UseSigningKey();
  auto prefs = std::make_unique<sync_preferences::TestingPrefServiceSyncable>();
  RegisterUserProfilePrefs(prefs->registry());
  prefs->SetBoolean(prefs::kForceEphemeralProfiles, true);

  TestingProfile* profile = EnsureProfileManager().CreateTestingProfile(
      "ephemeral_pref", std::move(prefs), u"ephemeral_pref", /*avatar_id=*/0,
      DeviceInfoWithKeysetFactories());
  EXPECT_NE(ColocationProofServiceFactory::GetForProfile(profile), nullptr);
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(fake_keychain_->keychain()->items().empty());
}

TEST_F(ColocationProofServiceFactoryTest,
       WritesProofOnceProfileCreatedHiddenIsShown) {
  UseSigningKey();
  // The profile picker creates profiles ephemeral and omitted.
  TestingProfileManager& manager = EnsureProfileManager();
  const base::FilePath profile_path =
      manager.profiles_dir().AppendASCII("hidden_profile");
  ProfileAttributesInitParams init_params;
  init_params.profile_path = profile_path;
  init_params.profile_name = u"Hidden";
  init_params.is_ephemeral = true;
  init_params.is_omitted = true;
  manager.profile_attributes_storage()->AddProfile(std::move(init_params));

  const base::FilePath other_profile_path =
      manager.profiles_dir().AppendASCII("other_hidden");
  ProfileAttributesInitParams other_init_params;
  other_init_params.profile_path = other_profile_path;
  other_init_params.profile_name = u"OtherHidden";
  other_init_params.is_ephemeral = true;
  other_init_params.is_omitted = true;
  manager.profile_attributes_storage()->AddProfile(
      std::move(other_init_params));

  std::unique_ptr<TestingProfile> profile =
      TestingProfile::Builder()
          .SetPath(profile_path)
          .AddTestingFactories(DeviceInfoWithKeysetFactories())
          .Build();
  ASSERT_NE(ColocationProofServiceFactory::GetForProfile(profile.get()),
            nullptr);
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(fake_keychain_->keychain()->items().empty());

  // Showing a different profile keeps this profile's proof unwritten.
  ProfileAttributesEntry* other_entry =
      manager.profile_attributes_storage()->GetProfileAttributesWithPath(
          other_profile_path);
  ASSERT_TRUE(other_entry);
  other_entry->SetIsOmitted(false);
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(fake_keychain_->keychain()->items().empty());

  ProfileAttributesEntry* entry =
      manager.profile_attributes_storage()->GetProfileAttributesWithPath(
          profile_path);
  ASSERT_TRUE(entry);
  entry->SetIsOmitted(false);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(fake_keychain_->keychain()->items().size(), 1u);
}

TEST_F(ColocationProofServiceFactoryTest, ProfileBecomingOmittedStopsRefresh) {
  FakeColocationProofSigner* raw_signer = nullptr;
  ColocationProofServiceFactory::SetSignerFactoryForTesting(base::BindRepeating(
      [](FakeColocationProofSigner** out_signer,
         Profile*) -> std::unique_ptr<ColocationProofSigner> {
        auto signer = std::make_unique<FakeColocationProofSigner>();
        static constexpr auto kSignature =
            std::to_array<uint8_t>({0x30, 0x06, 0xaa, 0xbb});
        signer->SetSigningKey(kKeyset, kSignature);
        *out_signer = signer.get();
        return signer;
      },
      &raw_signer));

  TestingProfileManager& manager = EnsureProfileManager();
  const base::FilePath profile_path =
      manager.profiles_dir().AppendASCII("regular_omitted_later");
  ProfileAttributesInitParams init_params;
  init_params.profile_path = profile_path;
  init_params.profile_name = u"Regular";
  manager.profile_attributes_storage()->AddProfile(std::move(init_params));

  std::unique_ptr<TestingProfile> profile =
      TestingProfile::Builder()
          .SetPath(profile_path)
          .AddTestingFactories(DeviceInfoWithKeysetFactories())
          .Build();
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(raw_signer);
  ASSERT_EQ(raw_signer->sign_call_count(), 1);
  ASSERT_EQ(fake_keychain_->keychain()->items().size(), 1u);

  ProfileAttributesEntry* entry =
      manager.profile_attributes_storage()->GetProfileAttributesWithPath(
          profile_path);
  ASSERT_TRUE(entry);
  entry->SetIsEphemeral(true);
  entry->SetIsOmitted(true);
  task_environment_.FastForwardBy(base::Hours(25));
  EXPECT_EQ(raw_signer->sign_call_count(), 1);

  profile.reset();
  ColocationProofServiceFactory::SetSignerFactoryForTesting({});
}

TEST_F(ColocationProofServiceFactoryTest,
       ProfileShownWhileEphemeralProfilesForcedStillDoesNotWrite) {
  UseSigningKey();
  TestingProfileManager& manager = EnsureProfileManager();
  const base::FilePath profile_path =
      manager.profiles_dir().AppendASCII("hidden_ephemeral");
  ProfileAttributesInitParams init_params;
  init_params.profile_path = profile_path;
  init_params.profile_name = u"HiddenEphemeral";
  init_params.is_ephemeral = true;
  init_params.is_omitted = true;
  manager.profile_attributes_storage()->AddProfile(std::move(init_params));

  auto prefs = std::make_unique<sync_preferences::TestingPrefServiceSyncable>();
  RegisterUserProfilePrefs(prefs->registry());
  prefs->SetBoolean(prefs::kForceEphemeralProfiles, true);

  std::unique_ptr<TestingProfile> profile =
      TestingProfile::Builder()
          .SetPath(profile_path)
          .SetPrefService(std::move(prefs))
          .AddTestingFactories(DeviceInfoWithKeysetFactories())
          .Build();
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(fake_keychain_->keychain()->items().empty());

  ProfileAttributesEntry* entry =
      manager.profile_attributes_storage()->GetProfileAttributesWithPath(
          profile_path);
  ASSERT_TRUE(entry);
  entry->SetIsOmitted(false);
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(fake_keychain_->keychain()->items().empty());
}

TEST_F(ColocationProofServiceFactoryTest,
       CreatesServiceForProfileBeingDeleted) {
  UseSigningKey();
  TestingProfileManager& manager = EnsureProfileManager();
  const base::FilePath profile_path =
      manager.profiles_dir().AppendASCII("deleted_profile");
  ProfileAttributesInitParams init_params;
  init_params.profile_path = profile_path;
  init_params.profile_name = u"Deleted";
  manager.profile_attributes_storage()->AddProfile(std::move(init_params));
  MarkProfileDirectoryForDeletion(profile_path);

  std::unique_ptr<TestingProfile> profile =
      TestingProfile::Builder()
          .SetPath(profile_path)
          .AddTestingFactories(DeviceInfoWithKeysetFactories())
          .Build();
  EXPECT_NE(ColocationProofServiceFactory::GetForProfile(profile.get()),
            nullptr);
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(fake_keychain_->keychain()->items().empty());

  // Removing the attributes entry before the doomed `Profile` finishes tearing
  // down must not re-enable proof writes.
  manager.profile_attributes_storage()->RemoveProfile(profile_path);
  static_cast<syncer::FakeDeviceInfoSyncService*>(
      DeviceInfoSyncServiceFactory::GetForProfile(profile.get()))
      ->GetDeviceInfoTracker()
      ->SetIsSyncingOverride(true);
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(fake_keychain_->keychain()->items().empty());
}

}  // namespace
}  // namespace browser_actuator
