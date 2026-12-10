// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/profile_registry/profile_registry_service.h"

#include <Security/Security.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/apple/foundation_util.h"
#include "base/callback_list.h"
#include "base/check.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/version_info/channel.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_names.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_service_name.h"
#include "chrome/browser/browser_actuator/profile_registry/profile_registry_keychain_store_mac.h"
#include "chrome/browser/browser_actuator/profile_registry/profile_registry_metrics.h"
#include "chrome/browser/profiles/nuke_profile_directory_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_init_params.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/common/chrome_paths_internal.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/browser_actuator/public/profile_registry/profile_registry_entry_serializer.h"
#include "components/browser_actuator/public/profile_registry/proto/chrome_profile_registry_entry.pb.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync/base/data_type.h"
#include "components/sync/model/data_type_controller_delegate.h"
#include "components/sync/test/fake_data_type_controller_delegate.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/device_info_sync_service.h"
#include "components/sync_device_info/fake_device_info_tracker.h"
#include "components/sync_device_info/local_device_info_provider.h"
#include "components/sync_device_info/test_device_info_builder.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_task_environment.h"
#include "crypto/apple/fake_keychain_v2.h"
#include "crypto/apple/scoped_fake_keychain_v2.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace browser_actuator {
namespace {

constexpr char kTestEmail[] = "user@example.com";
constexpr char kClientId1[] = "client-id-1";
constexpr char kClientId2[] = "client-id-2";
constexpr char kProfileDirName[] = "Profile 1";

class TestLocalDeviceInfoProvider : public syncer::LocalDeviceInfoProvider {
 public:
  TestLocalDeviceInfoProvider() = default;
  TestLocalDeviceInfoProvider(const TestLocalDeviceInfoProvider&) = delete;
  TestLocalDeviceInfoProvider& operator=(const TestLocalDeviceInfoProvider&) =
      delete;
  ~TestLocalDeviceInfoProvider() override = default;

  // syncer::LocalDeviceInfoProvider:
  version_info::Channel GetChannel() const override {
    return version_info::Channel::UNKNOWN;
  }

  const syncer::DeviceInfo* GetLocalDeviceInfo() const override {
    return device_info_.get();
  }

  base::CallbackListSubscription RegisterOnInitializedCallback(
      const base::RepeatingClosure& callback) override {
    // Matches `LocalDeviceInfoProviderImpl`.
    CHECK(!device_info_);
    return initialized_callbacks_.Add(callback);
  }

  void SetLocalDeviceGuid(std::string_view guid, bool notify_initialized) {
    device_info_ =
        syncer::TestDeviceInfoBuilder().WithGuid(std::string(guid)).Build();
    if (notify_initialized) {
      initialized_callbacks_.Notify();
    }
  }

  void ClearLocalDeviceInfo() { device_info_.reset(); }

 private:
  std::unique_ptr<syncer::DeviceInfo> device_info_;
  base::RepeatingClosureList initialized_callbacks_;
};

class TestDeviceInfoSyncService : public syncer::DeviceInfoSyncService {
 public:
  TestDeviceInfoSyncService() = default;
  TestDeviceInfoSyncService(const TestDeviceInfoSyncService&) = delete;
  TestDeviceInfoSyncService& operator=(const TestDeviceInfoSyncService&) =
      delete;
  ~TestDeviceInfoSyncService() override = default;

  // syncer::DeviceInfoSyncService:
  TestLocalDeviceInfoProvider* GetLocalDeviceInfoProvider() override {
    return &local_provider_;
  }

  syncer::FakeDeviceInfoTracker* GetDeviceInfoTracker() override {
    return &tracker_;
  }

  base::WeakPtr<syncer::DataTypeControllerDelegate> GetControllerDelegate()
      override {
    return controller_delegate_.GetWeakPtr();
  }

  void RefreshLocalDeviceInfo() override {}

  void NotifyDeviceInfoChanged() { tracker_.SetIsSyncingOverride(true); }

 private:
  TestLocalDeviceInfoProvider local_provider_;
  syncer::FakeDeviceInfoTracker tracker_;
  syncer::FakeDataTypeControllerDelegate controller_delegate_{
      syncer::DEVICE_INFO};
};

class ProfileRegistryServiceTest : public testing::Test {
 protected:
  // testing::Test:
  void SetUp() override {
    // Keeps `ProfileRegistryServiceFactory` from attaching a second service to
    // `profile_` when the feature is enabled.
    chrome::SetUsingDefaultUserDataDirectoryForTesting(false);
    ASSERT_TRUE(user_data_dir_.CreateUniqueTempDir());
    TestingProfile::Builder builder;
    builder.SetPath(user_data_dir_.GetPath().Append(kProfileDirName));
    builder.AddTestingFactory(
        DeviceInfoSyncServiceFactory::GetInstance(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<TestDeviceInfoSyncService>();
            }));
    profile_ = IdentityTestEnvironmentProfileAdaptor::
        CreateProfileForIdentityTestEnvironment(builder);
    identity_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_.get());
  }

  void TearDown() override {
    if (service_) {
      FlushService(service_.get());
      service_->Shutdown();
      service_.reset();
    }
    identity_adaptor_.reset();
    profile_.reset();
    chrome::SetUsingDefaultUserDataDirectoryForTesting(std::nullopt);
  }

  void CreateService(ProfileManager* profile_manager = nullptr) {
    service_ = std::make_unique<ProfileRegistryService>(
        profile_.get(), IdentityManagerFactory::GetForProfile(profile_.get()),
        device_info_sync_service(), profile_manager);
  }

  // Waits for the service's queued Keychain tasks to finish.
  void FlushService(ProfileRegistryService* service = nullptr) {
    ProfileRegistryService* target = service ? service : service_.get();
    ASSERT_NE(target, nullptr);
    base::RunLoop run_loop;
    target->FlushForTesting(run_loop.QuitClosure());
    run_loop.Run();
  }

  TestDeviceInfoSyncService* device_info_sync_service() {
    return static_cast<TestDeviceInfoSyncService*>(
        DeviceInfoSyncServiceFactory::GetForProfile(profile_.get()));
  }

  TestLocalDeviceInfoProvider* local_provider() {
    return device_info_sync_service()->GetLocalDeviceInfoProvider();
  }

  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_adaptor_->identity_test_env();
  }

  std::string MachServiceName() {
    return GetLocalActuationInstallId(user_data_dir_.GetPath());
  }

  // Stores a registry entry directly, as an earlier session would have.
  void SeedEntry(std::string_view client_id,
                 std::string_view profile_dir,
                 std::string_view mach_service_name) {
    ChromeProfileRegistryEntry entry;
    entry.set_gaia_id("gaia");
    entry.set_profile_dir(std::string(profile_dir));
    entry.set_bundle_id(std::string(base::apple::BaseBundleID()));
    entry.set_mach_service_name(std::string(mach_service_name));
    entry.set_client_id(std::string(client_id));
    ASSERT_TRUE(WriteProfileRegistryEntryToKeychain(
        base::StrCat({mach_service_name, "/", profile_dir}),
        base::as_byte_span(SerializeProfileRegistryEntryAsAny(entry))));
  }

  // Returns the client ID in every stored registry entry.
  std::vector<std::string> StoredClientIds() {
    std::vector<std::string> client_ids;
    const std::optional<std::vector<ProfileRegistryKeychainItem>> items =
        ReadAllProfileRegistryEntriesFromKeychain();
    if (!items.has_value()) {
      return client_ids;
    }
    for (const auto& item : *items) {
      std::optional<ChromeProfileRegistryEntry> entry =
          ParseProfileRegistryEntryFromAny(item.entry_bytes);
      client_ids.push_back(entry ? entry->client_id() : std::string());
    }
    return client_ids;
  }

  // Adds a storage entry for `profile_` in the state the profile picker
  // creates profiles in: ephemeral and omitted.
  ProfileAttributesEntry* AddHiddenStorageEntry(
      TestingProfileManager& profile_manager) {
    ProfileAttributesInitParams init_params;
    init_params.profile_path = profile_->GetPath();
    init_params.profile_name = u"New";
    init_params.is_ephemeral = true;
    init_params.is_omitted = true;
    profile_manager.profile_attributes_storage()->AddProfile(
        std::move(init_params));
    return profile_manager.profile_attributes_storage()
        ->GetProfileAttributesWithPath(profile_->GetPath());
  }

  CoreAccountInfo SignIn(std::string_view email = kTestEmail) {
    return identity_test_env()
        ->MakePrimaryAccountAvailable(std::string(email),
                                      signin::ConsentLevel::kSignin)
        .GetCoreAccountInfo();
  }

  // Outlives `task_environment_`, whose destructor runs pending Keychain
  // tasks.
  std::optional<crypto::apple::ScopedFakeKeychainV2> fake_keychain_{
      std::in_place, kLocalActuationKeychainAccessGroup};
  content::BrowserTaskEnvironment task_environment_;
  base::ScopedTempDir user_data_dir_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor> identity_adaptor_;
  std::unique_ptr<ProfileRegistryService> service_;
};

TEST_F(ProfileRegistryServiceTest,
       SignedOutWritesNothingEvenAfterDeviceInfoReady) {
  base::HistogramTester histogram_tester;
  CreateService();
  FlushService();
  EXPECT_THAT(ReadAllProfileRegistryEntriesFromKeychain(),
              testing::Optional(testing::IsEmpty()));

  local_provider()->SetLocalDeviceGuid(kClientId1, /*notify_initialized=*/true);
  device_info_sync_service()->NotifyDeviceInfoChanged();
  FlushService();

  EXPECT_THAT(ReadAllProfileRegistryEntriesFromKeychain(),
              testing::Optional(testing::IsEmpty()));
  histogram_tester.ExpectTotalCount(
      "Browser.Actuator.ProfileRegistry.DeleteReason", 0);
}

TEST_F(ProfileRegistryServiceTest,
       SignedOutDeletesLeftoverEntryForThisProfileOnly) {
  // Simulates a sign-out the service never saw, e.g. while the feature was
  // disabled: this profile's item from an earlier session is still there,
  // next to items of another profile and another user data directory.
  SeedEntry(kClientId1, kProfileDirName, MachServiceName());
  SeedEntry(kClientId2, "Profile 2", MachServiceName());
  SeedEntry("other-install", kProfileDirName, "other.local-actuation.name");
  base::HistogramTester histogram_tester;

  CreateService();
  FlushService();

  EXPECT_THAT(StoredClientIds(),
              testing::UnorderedElementsAre(kClientId2, "other-install"));
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.DeleteReason",
      ProfileRegistryDeleteReason::kSignOut, 1);
}

TEST_F(ProfileRegistryServiceTest,
       SignedInWaitsForDeviceInfoThenWritesExpectedEntry) {
  base::HistogramTester histogram_tester;
  const CoreAccountInfo account = SignIn();
  CreateService();
  FlushService();
  EXPECT_THAT(ReadAllProfileRegistryEntriesFromKeychain(),
              testing::Optional(testing::IsEmpty()));

  local_provider()->SetLocalDeviceGuid(kClientId1, /*notify_initialized=*/true);
  ASSERT_TRUE(base::test::RunUntil([&] {
    const std::optional<std::vector<ProfileRegistryKeychainItem>> items =
        ReadAllProfileRegistryEntriesFromKeychain();
    return items.has_value() && !items->empty();
  }));

  std::optional<std::vector<ProfileRegistryKeychainItem>> items =
      ReadAllProfileRegistryEntriesFromKeychain();
  ASSERT_TRUE(items.has_value());
  ASSERT_EQ(items->size(), 1u);
  EXPECT_EQ((*items)[0].key, base::StrCat({MachServiceName(), "/Profile 1"}));

  std::optional<ChromeProfileRegistryEntry> parsed =
      ParseProfileRegistryEntryFromAny((*items)[0].entry_bytes);
  ASSERT_TRUE(parsed.has_value());
  EXPECT_EQ(parsed->client_id(), kClientId1);
  EXPECT_EQ(parsed->gaia_id(), account.gaia.ToString());
  EXPECT_EQ(parsed->profile_dir(), kProfileDirName);
  EXPECT_EQ(parsed->bundle_id(), base::apple::BaseBundleID());
  EXPECT_EQ(parsed->mach_service_name(),
            GetLocalActuationInstallId(user_data_dir_.GetPath()));
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.Keychain.WriteStatus", errSecSuccess,
      1);
}

TEST_F(ProfileRegistryServiceTest,
       UnchangedDeviceInfoPulseDoesNotRewriteKeychain) {
  SignIn();
  local_provider()->SetLocalDeviceGuid(kClientId1,
                                       /*notify_initialized=*/false);
  CreateService();
  FlushService();
  ASSERT_THAT(ReadAllProfileRegistryEntriesFromKeychain(),
              testing::Optional(testing::SizeIs(1)));

  // Overwrite the stored item directly. A `DeviceInfo` notification that leaves
  // the local GUID and entry unchanged must not write the item again.
  SeedEntry(kClientId1, kProfileDirName, MachServiceName());
  device_info_sync_service()->NotifyDeviceInfoChanged();
  FlushService();

  std::optional<std::vector<ProfileRegistryKeychainItem>> items =
      ReadAllProfileRegistryEntriesFromKeychain();
  ASSERT_TRUE(items.has_value());
  ASSERT_EQ(items->size(), 1u);
  std::optional<ChromeProfileRegistryEntry> parsed =
      ParseProfileRegistryEntryFromAny((*items)[0].entry_bytes);
  ASSERT_TRUE(parsed.has_value());
  EXPECT_EQ(parsed->gaia_id(), "gaia");
}

TEST_F(ProfileRegistryServiceTest, SignOutDeletesEntry) {
  SignIn();
  local_provider()->SetLocalDeviceGuid(kClientId1,
                                       /*notify_initialized=*/false);
  CreateService();
  FlushService();
  ASSERT_THAT(ReadAllProfileRegistryEntriesFromKeychain(),
              testing::Optional(testing::SizeIs(1)));

  base::HistogramTester histogram_tester;
  // Sync may clear local `DeviceInfo` before this service hears about the
  // sign-out.
  local_provider()->ClearLocalDeviceInfo();
  identity_test_env()->ClearPrimaryAccount();
  FlushService();

  EXPECT_THAT(ReadAllProfileRegistryEntriesFromKeychain(),
              testing::Optional(testing::IsEmpty()));
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.DeleteReason",
      ProfileRegistryDeleteReason::kSignOut, 1);
}

TEST_F(ProfileRegistryServiceTest,
       ClearingLocalDeviceInfoWhileSignedInDeletesEntryAndRewritesOnReinit) {
  const CoreAccountInfo account = SignIn();
  local_provider()->SetLocalDeviceGuid(kClientId1,
                                       /*notify_initialized=*/false);
  CreateService();
  FlushService();
  ASSERT_THAT(ReadAllProfileRegistryEntriesFromKeychain(),
              testing::Optional(testing::SizeIs(1)));

  base::HistogramTester histogram_tester;
  // Stopping `DEVICE_INFO` sync with `CLEAR_METADATA` while still signed in
  // clears local `DeviceInfo` and notifies `DeviceInfoTracker` observers.
  local_provider()->ClearLocalDeviceInfo();
  device_info_sync_service()->NotifyDeviceInfoChanged();
  FlushService();
  EXPECT_THAT(ReadAllProfileRegistryEntriesFromKeychain(),
              testing::Optional(testing::IsEmpty()));
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.DeleteReason",
      ProfileRegistryDeleteReason::kLocalDeviceInfoCleared, 1);

  // Re-initializing `LocalDeviceInfo` with a new GUID re-publishes the entry.
  local_provider()->SetLocalDeviceGuid(kClientId2, /*notify_initialized=*/true);
  FlushService();
  std::optional<std::vector<ProfileRegistryKeychainItem>> items =
      ReadAllProfileRegistryEntriesFromKeychain();
  ASSERT_TRUE(items.has_value());
  ASSERT_EQ(items->size(), 1u);
  EXPECT_THAT(StoredClientIds(), testing::ElementsAre(kClientId2));
  std::optional<ChromeProfileRegistryEntry> parsed =
      ParseProfileRegistryEntryFromAny((*items)[0].entry_bytes);
  ASSERT_TRUE(parsed.has_value());
  EXPECT_EQ(parsed->gaia_id(), account.gaia.ToString());
}

TEST_F(ProfileRegistryServiceTest,
       ImmediateSignOutBeforeWriteCompletesLeavesNoOrphanItem) {
  local_provider()->SetLocalDeviceGuid(kClientId1,
                                       /*notify_initialized=*/false);
  CreateService();

  // Sign in and immediately sign out before the queued Keychain write runs.
  SignIn();
  local_provider()->ClearLocalDeviceInfo();
  identity_test_env()->ClearPrimaryAccount();
  FlushService();

  EXPECT_THAT(ReadAllProfileRegistryEntriesFromKeychain(),
              testing::Optional(testing::IsEmpty()));
}

TEST_F(ProfileRegistryServiceTest, ClientIdChangeRewritesEntry) {
  const CoreAccountInfo account = SignIn();
  local_provider()->SetLocalDeviceGuid(kClientId1,
                                       /*notify_initialized=*/false);
  CreateService();
  FlushService();
  ASSERT_THAT(ReadAllProfileRegistryEntriesFromKeychain(),
              testing::Optional(testing::SizeIs(1)));

  local_provider()->SetLocalDeviceGuid(kClientId2,
                                       /*notify_initialized=*/false);
  device_info_sync_service()->NotifyDeviceInfoChanged();
  FlushService();

  std::optional<std::vector<ProfileRegistryKeychainItem>> items =
      ReadAllProfileRegistryEntriesFromKeychain();
  ASSERT_TRUE(items.has_value());
  ASSERT_EQ(items->size(), 1u);
  EXPECT_THAT(StoredClientIds(), testing::ElementsAre(kClientId2));
  std::optional<ChromeProfileRegistryEntry> parsed =
      ParseProfileRegistryEntryFromAny((*items)[0].entry_bytes);
  ASSERT_TRUE(parsed.has_value());
  EXPECT_EQ(parsed->gaia_id(), account.gaia.ToString());
}

TEST_F(ProfileRegistryServiceTest,
       ProfilePermanentDeletionDeletesThisProfileOnlyAndStopsObserving) {
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp());

  SignIn();
  local_provider()->SetLocalDeviceGuid(kClientId1,
                                       /*notify_initialized=*/false);
  SeedEntry(kClientId2, "Profile 2", MachServiceName());
  CreateService(profile_manager.profile_manager());
  FlushService();
  ASSERT_THAT(StoredClientIds(),
              testing::UnorderedElementsAre(kClientId1, kClientId2));

  TestingProfile* other_profile =
      profile_manager.CreateTestingProfile("Profile 2");
  profile_manager.profile_manager()->NotifyOnProfileMarkedForPermanentDeletion(
      other_profile);
  FlushService();
  EXPECT_THAT(StoredClientIds(),
              testing::UnorderedElementsAre(kClientId1, kClientId2));

  base::HistogramTester histogram_tester;
  profile_manager.profile_manager()->NotifyOnProfileMarkedForPermanentDeletion(
      profile_.get());
  FlushService();
  EXPECT_THAT(StoredClientIds(), testing::ElementsAre(kClientId2));
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.DeleteReason",
      ProfileRegistryDeleteReason::kProfileDeleted, 1);

  // Later `DeviceInfo` changes during profile teardown must not publish the
  // deleted profile's entry again.
  local_provider()->SetLocalDeviceGuid("client-id-3",
                                       /*notify_initialized=*/true);
  device_info_sync_service()->NotifyDeviceInfoChanged();
  FlushService();
  EXPECT_THAT(StoredClientIds(), testing::ElementsAre(kClientId2));
}

TEST_F(ProfileRegistryServiceTest, DeletesEntryOfProfileLoadedForDeletion) {
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp(user_data_dir_.GetPath()));
  ProfileAttributesInitParams init_params;
  init_params.profile_path = profile_->GetPath();
  init_params.profile_name = u"Deleted";
  profile_manager.profile_attributes_storage()->AddProfile(
      std::move(init_params));
  MarkProfileDirectoryForDeletion(profile_->GetPath());
  SeedEntry(kClientId1, kProfileDirName, MachServiceName());
  SignIn();
  local_provider()->SetLocalDeviceGuid(kClientId1,
                                       /*notify_initialized=*/false);
  base::HistogramTester histogram_tester;

  CreateService(profile_manager.profile_manager());
  FlushService();

  EXPECT_THAT(StoredClientIds(), testing::IsEmpty());
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.DeleteReason",
      ProfileRegistryDeleteReason::kProfileDeleted, 1);
}

TEST_F(ProfileRegistryServiceTest, OmittedProfileIsPublishedOnceShown) {
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp(user_data_dir_.GetPath()));
  ProfileAttributesEntry* entry = AddHiddenStorageEntry(profile_manager);
  ASSERT_NE(entry, nullptr);
  SignIn();
  local_provider()->SetLocalDeviceGuid(kClientId1,
                                       /*notify_initialized=*/false);

  CreateService(profile_manager.profile_manager());
  device_info_sync_service()->NotifyDeviceInfoChanged();
  FlushService();
  EXPECT_THAT(StoredClientIds(), testing::IsEmpty());

  // `FinalizeNewProfileSetup()` clears the omitted bit before the ephemeral
  // bit.
  entry->SetIsOmitted(false);
  FlushService();
  EXPECT_THAT(StoredClientIds(), testing::ElementsAre(kClientId1));
}

TEST_F(ProfileRegistryServiceTest, IgnoresOtherProfilesLeavingOmittedState) {
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp(user_data_dir_.GetPath()));
  ProfileAttributesEntry* entry = AddHiddenStorageEntry(profile_manager);
  ASSERT_NE(entry, nullptr);
  SignIn();
  local_provider()->SetLocalDeviceGuid(kClientId1,
                                       /*notify_initialized=*/false);
  CreateService(profile_manager.profile_manager());

  // Fail the write that showing the profile triggers, so that any later
  // update would write again.
  fake_keychain_->keychain()->set_item_add_result(errSecInteractionNotAllowed);
  entry->SetIsOmitted(false);
  FlushService();
  ASSERT_THAT(StoredClientIds(), testing::IsEmpty());
  fake_keychain_->keychain()->set_item_add_result(errSecSuccess);

  profile_manager.profile_attributes_storage()->NotifyProfileIsOmittedChanged(
      user_data_dir_.GetPath().AppendASCII("Profile 2"));
  FlushService();
  EXPECT_THAT(StoredClientIds(), testing::IsEmpty());

  profile_manager.profile_attributes_storage()->NotifyProfileIsOmittedChanged(
      profile_->GetPath());
  FlushService();
  EXPECT_THAT(StoredClientIds(), testing::ElementsAre(kClientId1));
}

TEST_F(ProfileRegistryServiceTest,
       ProfileForcedEphemeralDuringSetupIsNotPublished) {
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp(user_data_dir_.GetPath()));
  ProfileAttributesEntry* entry = AddHiddenStorageEntry(profile_manager);
  ASSERT_NE(entry, nullptr);
  SignIn();
  local_provider()->SetLocalDeviceGuid(kClientId1,
                                       /*notify_initialized=*/false);
  CreateService(profile_manager.profile_manager());

  // Cloud policy arrives with the account, after the profile was created.
  // `FinalizeNewProfileSetup()` then shows the profile but leaves it
  // ephemeral.
  profile_->GetPrefs()->SetBoolean(prefs::kForceEphemeralProfiles, true);
  entry->SetIsOmitted(false);
  FlushService();

  EXPECT_THAT(StoredClientIds(), testing::IsEmpty());
}

TEST_F(ProfileRegistryServiceTest,
       ForcingProfileEphemeralDeletesEntryUntilPolicyIsLifted) {
  SignIn();
  local_provider()->SetLocalDeviceGuid(kClientId1,
                                       /*notify_initialized=*/false);
  CreateService();
  FlushService();
  ASSERT_THAT(StoredClientIds(), testing::ElementsAre(kClientId1));

  base::HistogramTester histogram_tester;
  profile_->GetPrefs()->SetBoolean(prefs::kForceEphemeralProfiles, true);
  FlushService();
  EXPECT_THAT(StoredClientIds(), testing::IsEmpty());
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.DeleteReason",
      ProfileRegistryDeleteReason::kForcedEphemeral, 1);

  profile_->GetPrefs()->SetBoolean(prefs::kForceEphemeralProfiles, false);
  FlushService();
  EXPECT_THAT(StoredClientIds(), testing::ElementsAre(kClientId1));
}

TEST_F(ProfileRegistryServiceTest,
       ProfileLoadedForcedEphemeralDeletesLeftoverEntryUntilPolicyIsLifted) {
  // Policy turned on while Chrome was closed: an earlier session's item is
  // still there when the profile loads.
  SeedEntry(kClientId2, kProfileDirName, MachServiceName());
  profile_->GetPrefs()->SetBoolean(prefs::kForceEphemeralProfiles, true);
  SignIn();
  local_provider()->SetLocalDeviceGuid(kClientId1,
                                       /*notify_initialized=*/false);
  base::HistogramTester histogram_tester;

  CreateService();
  FlushService();
  EXPECT_THAT(StoredClientIds(), testing::IsEmpty());
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.DeleteReason",
      ProfileRegistryDeleteReason::kForcedEphemeral, 1);

  profile_->GetPrefs()->SetBoolean(prefs::kForceEphemeralProfiles, false);
  FlushService();
  EXPECT_THAT(StoredClientIds(), testing::ElementsAre(kClientId1));
}

TEST_F(ProfileRegistryServiceTest,
       OmittedProfileIsNotPublishedAfterProfileManagerDestruction) {
  SignIn();
  {
    TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
    ASSERT_TRUE(profile_manager.SetUp(user_data_dir_.GetPath()));
    ASSERT_NE(AddHiddenStorageEntry(profile_manager), nullptr);
    CreateService(profile_manager.profile_manager());
    FlushService();
  }

  // `~ProfileManager()` notifies `OnProfileManagerDestroying()` before
  // destroying owned profiles.
  local_provider()->SetLocalDeviceGuid(kClientId1, /*notify_initialized=*/true);
  device_info_sync_service()->NotifyDeviceInfoChanged();
  FlushService();

  EXPECT_THAT(StoredClientIds(), testing::IsEmpty());
}

TEST_F(ProfileRegistryServiceTest, SurvivesProfileManagerDestruction) {
  {
    TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
    ASSERT_TRUE(profile_manager.SetUp());
    CreateService(profile_manager.profile_manager());
    FlushService();
  }
  // `TearDown()` destroys the service after the `ProfileManager` it observed.
}

TEST_F(ProfileRegistryServiceTest, FailedWriteIsRetriedOnNextDeviceInfoChange) {
  SignIn();
  local_provider()->SetLocalDeviceGuid(kClientId1,
                                       /*notify_initialized=*/false);
  fake_keychain_->keychain()->set_item_add_result(errSecInteractionNotAllowed);
  CreateService();
  FlushService();
  ASSERT_THAT(StoredClientIds(), testing::IsEmpty());

  fake_keychain_->keychain()->set_item_add_result(errSecSuccess);
  device_info_sync_service()->NotifyDeviceInfoChanged();
  FlushService();

  EXPECT_THAT(StoredClientIds(), testing::ElementsAre(kClientId1));
}

TEST_F(ProfileRegistryServiceTest, FailedWriteKeepsOlderEntry) {
  SignIn();
  local_provider()->SetLocalDeviceGuid(kClientId1,
                                       /*notify_initialized=*/false);
  CreateService();
  FlushService();
  ASSERT_THAT(StoredClientIds(), testing::ElementsAre(kClientId1));

  fake_keychain_->keychain()->set_item_update_result(
      errSecInteractionNotAllowed);
  local_provider()->SetLocalDeviceGuid(kClientId2,
                                       /*notify_initialized=*/false);
  device_info_sync_service()->NotifyDeviceInfoChanged();
  FlushService();

  EXPECT_THAT(StoredClientIds(), testing::ElementsAre(kClientId1));
}

TEST_F(ProfileRegistryServiceTest, FailedDeleteIsRetriedOnNextUpdate) {
  SignIn();
  local_provider()->SetLocalDeviceGuid(kClientId1,
                                       /*notify_initialized=*/false);
  CreateService();
  FlushService();
  ASSERT_THAT(StoredClientIds(), testing::ElementsAre(kClientId1));

  base::HistogramTester histogram_tester;
  // Another access group makes `ItemDelete` fail with
  // `errSecMissingEntitlement`.
  fake_keychain_.emplace("TEAMID.com.example.other-group");
  local_provider()->ClearLocalDeviceInfo();
  identity_test_env()->ClearPrimaryAccount();
  FlushService();
  histogram_tester.ExpectTotalCount(
      "Browser.Actuator.ProfileRegistry.DeleteReason", 0);
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.Keychain.DeleteStatus",
      errSecMissingEntitlement, 1);

  // Restore the access group with the item still present, as after a failed
  // delete.
  fake_keychain_.emplace(kLocalActuationKeychainAccessGroup);
  SeedEntry(kClientId1, kProfileDirName, MachServiceName());
  device_info_sync_service()->NotifyDeviceInfoChanged();
  FlushService();

  EXPECT_THAT(StoredClientIds(), testing::IsEmpty());
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.DeleteReason",
      ProfileRegistryDeleteReason::kSignOut, 1);
}

TEST_F(ProfileRegistryServiceTest,
       SignInAfterStartupWritesEntryOnceDeviceInfoReady) {
  CreateService();
  FlushService();
  ASSERT_THAT(StoredClientIds(), testing::IsEmpty());

  const CoreAccountInfo account = SignIn();
  FlushService();
  EXPECT_THAT(StoredClientIds(), testing::IsEmpty());

  local_provider()->SetLocalDeviceGuid(kClientId1, /*notify_initialized=*/true);
  FlushService();

  std::optional<std::vector<ProfileRegistryKeychainItem>> items =
      ReadAllProfileRegistryEntriesFromKeychain();
  ASSERT_TRUE(items.has_value());
  ASSERT_EQ(items->size(), 1u);
  EXPECT_THAT(StoredClientIds(), testing::ElementsAre(kClientId1));
  std::optional<ChromeProfileRegistryEntry> parsed =
      ParseProfileRegistryEntryFromAny((*items)[0].entry_bytes);
  ASSERT_TRUE(parsed.has_value());
  EXPECT_EQ(parsed->gaia_id(), account.gaia.ToString());
}

TEST_F(ProfileRegistryServiceTest,
       SignInAfterStartupWithReadyDeviceInfoWritesImmediately) {
  local_provider()->SetLocalDeviceGuid(kClientId1,
                                       /*notify_initialized=*/false);
  CreateService();
  FlushService();
  ASSERT_THAT(StoredClientIds(), testing::IsEmpty());

  const CoreAccountInfo account = SignIn();
  FlushService();

  std::optional<std::vector<ProfileRegistryKeychainItem>> items =
      ReadAllProfileRegistryEntriesFromKeychain();
  ASSERT_TRUE(items.has_value());
  ASSERT_EQ(items->size(), 1u);
  EXPECT_THAT(StoredClientIds(), testing::ElementsAre(kClientId1));
  std::optional<ChromeProfileRegistryEntry> parsed =
      ParseProfileRegistryEntryFromAny((*items)[0].entry_bytes);
  ASSERT_TRUE(parsed.has_value());
  EXPECT_EQ(parsed->gaia_id(), account.gaia.ToString());
}

TEST_F(ProfileRegistryServiceTest,
       NewServiceDeleteRunsAfterWriteQueuedByDestroyedService) {
  SignIn();
  local_provider()->SetLocalDeviceGuid(kClientId1,
                                       /*notify_initialized=*/false);
  CreateService();
  // The write may still be queued when the service is destroyed, as when a
  // profile is unloaded.
  service_->Shutdown();
  service_.reset();

  local_provider()->ClearLocalDeviceInfo();
  identity_test_env()->ClearPrimaryAccount();
  CreateService();
  FlushService();

  EXPECT_THAT(StoredClientIds(), testing::IsEmpty());
}

TEST_F(ProfileRegistryServiceTest,
       ClearingLocalDeviceInfoAfterFailedWriteDeletesOlderEntry) {
  SignIn();
  local_provider()->SetLocalDeviceGuid(kClientId1,
                                       /*notify_initialized=*/false);
  CreateService();
  FlushService();
  ASSERT_THAT(StoredClientIds(), testing::ElementsAre(kClientId1));

  // The write with the new client ID fails, so the older entry stays.
  fake_keychain_->keychain()->set_item_update_result(
      errSecInteractionNotAllowed);
  local_provider()->SetLocalDeviceGuid(kClientId2,
                                       /*notify_initialized=*/false);
  device_info_sync_service()->NotifyDeviceInfoChanged();
  FlushService();
  ASSERT_THAT(StoredClientIds(), testing::ElementsAre(kClientId1));

  local_provider()->ClearLocalDeviceInfo();
  device_info_sync_service()->NotifyDeviceInfoChanged();
  FlushService();

  EXPECT_THAT(StoredClientIds(), testing::IsEmpty());
}

TEST_F(ProfileRegistryServiceTest,
       ClearingLocalDeviceInfoBeforeFirstWriteDeletesEarlierSessionEntry) {
  SeedEntry(kClientId1, kProfileDirName, MachServiceName());
  SignIn();
  CreateService();
  FlushService();
  // Local `DeviceInfo` may only be loading, so the entry stays for now.
  ASSERT_THAT(StoredClientIds(), testing::ElementsAre(kClientId1));

  // Sync then clears local `DeviceInfo` and notifies observers before this
  // session writes an entry.
  device_info_sync_service()->NotifyDeviceInfoChanged();
  FlushService();

  EXPECT_THAT(StoredClientIds(), testing::IsEmpty());
}

TEST_F(ProfileRegistryServiceTest, ShutdownLeavesKeychainEntryInPlace) {
  SignIn();
  local_provider()->SetLocalDeviceGuid(kClientId1,
                                       /*notify_initialized=*/false);
  CreateService();
  FlushService();
  ASSERT_THAT(ReadAllProfileRegistryEntriesFromKeychain(),
              testing::Optional(testing::SizeIs(1)));

  service_->Shutdown();
  FlushService();
  service_.reset();

  std::optional<std::vector<ProfileRegistryKeychainItem>> items =
      ReadAllProfileRegistryEntriesFromKeychain();
  ASSERT_TRUE(items.has_value());
  ASSERT_EQ(items->size(), 1u);
  EXPECT_THAT(StoredClientIds(), testing::ElementsAre(kClientId1));
}

}  // namespace
}  // namespace browser_actuator
