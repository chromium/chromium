// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/profile_registry/profile_registry_sweeper.h"

#import <Foundation/Foundation.h>
#import <Security/Security.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/apple/bridging.h"
#include "base/apple/foundation_util.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/strings/sys_string_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_names.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_service_name.h"
#include "chrome/browser/browser_actuator/profile_registry/profile_registry_keychain_store_mac.h"
#include "chrome/browser/browser_actuator/profile_registry/profile_registry_metrics.h"
#include "chrome/browser/browser_actuator/profile_registry/profile_registry_service.h"
#include "chrome/browser/profiles/nuke_profile_directory_utils.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_init_params.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/common/chrome_paths_internal.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/browser_actuator/public/features.h"
#include "components/browser_actuator/public/profile_registry/profile_registry_entry_serializer.h"
#include "components/browser_actuator/public/profile_registry/proto/chrome_profile_registry_entry.pb.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync_device_info/fake_device_info_sync_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_task_environment.h"
#include "crypto/apple/fake_keychain_v2.h"
#include "crypto/apple/scoped_fake_keychain_v2.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace browser_actuator {
namespace {

using ::base::apple::CFToNSPtrCast;
using ::testing::IsEmpty;
using ::testing::UnorderedElementsAre;

constexpr char kProfile1Dir[] = "Profile 1";
constexpr char kProfile2Dir[] = "Profile 2";
constexpr char kOrphanProfileDir[] = "Deleted Profile";
constexpr char kGaia1[] = "gaia-1";
constexpr char kGaia2[] = "gaia-2";
constexpr char kClientId1[] = "client-id-1";

// Serializes a `google.protobuf.Any` with <128-byte fields (`checkdeps` blocks
// `google/protobuf/any.pb.h` here).
std::string EncodeRawAnyProto(std::string_view type_url,
                              std::string_view value) {
  CHECK_LT(type_url.size(), 128u);
  CHECK_LT(value.size(), 128u);
  std::string encoded;
  encoded.push_back(0x0a);
  encoded.push_back(static_cast<char>(type_url.size()));
  encoded.append(type_url);
  encoded.push_back(0x12);
  encoded.push_back(static_cast<char>(value.size()));
  encoded.append(value);
  return encoded;
}

std::unique_ptr<KeyedService> BuildFakeDeviceInfoSyncService(
    content::BrowserContext* context) {
  return std::make_unique<syncer::FakeDeviceInfoSyncService>();
}

class ProfileRegistrySweeperTest : public testing::Test {
 protected:
  ProfileRegistrySweeperTest()
      : ProfileRegistrySweeperTest(
            base::test::TaskEnvironment::TimeSource::SYSTEM_TIME) {}
  explicit ProfileRegistrySweeperTest(
      base::test::TaskEnvironment::TimeSource time_source)
      : task_environment_(time_source) {}

  void SetUp() override {
    chrome::SetUsingDefaultUserDataDirectoryForTesting(true);
    ASSERT_TRUE(profile_manager_->SetUp());
  }

  void TearDown() override {
    FlushKeychainSequence();
    chrome::SetUsingDefaultUserDataDirectoryForTesting(std::nullopt);
  }

  const base::FilePath& user_data_dir() {
    return profile_manager_->profiles_dir();
  }

  ProfileAttributesStorage& storage() {
    return *profile_manager_->profile_attributes_storage();
  }

  ProfileAttributesEntry* AddProfileToStorage(std::string_view profile_dir,
                                              std::string_view gaia_id) {
    const base::FilePath path = user_data_dir().AppendASCII(profile_dir);
    ProfileAttributesInitParams params;
    params.profile_path = path;
    params.profile_name = base::UTF8ToUTF16(profile_dir);
    storage().AddProfile(std::move(params));
    ProfileAttributesEntry* entry =
        storage().GetProfileAttributesWithPath(path);
    if (entry && !gaia_id.empty()) {
      entry->SetAuthInfo(GaiaId(std::string(gaia_id)), u"user@example.com",
                         /*is_consented_primary_account=*/false);
    }
    return entry;
  }

  ChromeProfileRegistryEntry MakeEntry(
      std::string_view profile_dir,
      std::string_view gaia_id,
      std::string_view client_id = kClientId1,
      std::string_view bundle_id = base::apple::BaseBundleID(),
      std::optional<std::string> mach_service_name = std::nullopt) {
    ChromeProfileRegistryEntry entry;
    entry.set_gaia_id(std::string(gaia_id));
    entry.set_profile_dir(std::string(profile_dir));
    entry.set_bundle_id(std::string(bundle_id));
    entry.set_mach_service_name(mach_service_name.value_or(
        GetLocalActuationInstallId(bundle_id, user_data_dir())));
    entry.set_client_id(std::string(client_id));
    return entry;
  }

  std::string ProfileKey(std::string_view profile_dir) {
    return GetLocalActuationProfileKey(
        user_data_dir().AppendASCII(profile_dir));
  }

  void SeedEntry(std::string_view key,
                 const ChromeProfileRegistryEntry& entry) {
    std::string serialized = SerializeProfileRegistryEntryAsAny(entry);
    ASSERT_TRUE(WriteProfileRegistryEntryToKeychain(
        key, base::as_byte_span(serialized)));
  }

  void SeedProfileEntry(std::string_view profile_dir,
                        std::string_view gaia_id,
                        std::string_view client_id = kClientId1) {
    SeedEntry(ProfileKey(profile_dir),
              MakeEntry(profile_dir, gaia_id, client_id));
  }

  void RunSweep() {
    base::RunLoop run_loop;
    SweepProfileRegistryForTesting(storage(), user_data_dir(),
                                   run_loop.QuitClosure());
    run_loop.Run();
  }

  void FlushKeychainSequence() {
    base::RunLoop run_loop;
    GetProfileRegistryKeychainTaskRunner()->PostTaskAndReply(
        FROM_HERE, base::DoNothing(), run_loop.QuitClosure());
    run_loop.Run();
  }

  std::vector<std::string> StoredKeys() {
    std::vector<std::string> keys;
    const std::optional<std::vector<ProfileRegistryKeychainItem>> items =
        ReadAllProfileRegistryEntriesFromKeychain();
    if (!items.has_value()) {
      return keys;
    }
    for (const ProfileRegistryKeychainItem& item : *items) {
      keys.push_back(item.key);
    }
    return keys;
  }

  base::test::ScopedFeatureList feature_list_{kBrowserActuatorProfileRegistry};
  std::optional<crypto::apple::ScopedFakeKeychainV2> fake_keychain_{
      std::in_place, kLocalActuationKeychainAccessGroup};
  content::BrowserTaskEnvironment task_environment_;
  // Optional so that a test can destroy it, as browser shutdown does.
  std::optional<TestingProfileManager> profile_manager_{
      std::in_place, TestingBrowserProcess::GetGlobal()};
};

TEST_F(ProfileRegistrySweeperTest,
       DeletesOrphanedProfileAndKeepsSignedInProfile) {
  ASSERT_NE(AddProfileToStorage(kProfile1Dir, kGaia1), nullptr);
  SeedProfileEntry(kProfile1Dir, kGaia1);
  SeedProfileEntry(kOrphanProfileDir, kGaia2);
  base::HistogramTester histogram_tester;

  RunSweep();

  EXPECT_THAT(StoredKeys(), UnorderedElementsAre(ProfileKey(kProfile1Dir)));
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.DeleteReason",
      ProfileRegistryDeleteReason::kSweepOrphan, 1);
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.Sweep.RemovedCount", 1, 1);
}

TEST_F(ProfileRegistrySweeperTest, DeletesSignedOutProfileEntry) {
  ASSERT_NE(AddProfileToStorage(kProfile1Dir, /*gaia_id=*/""), nullptr);
  SeedProfileEntry(kProfile1Dir, kGaia1);
  base::HistogramTester histogram_tester;

  RunSweep();

  EXPECT_THAT(StoredKeys(), IsEmpty());
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.DeleteReason",
      ProfileRegistryDeleteReason::kSweepSignedOut, 1);
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.Sweep.RemovedCount", 1, 1);
}

TEST_F(ProfileRegistrySweeperTest, DeletesEntryWithMismatchedGaiaId) {
  ASSERT_NE(AddProfileToStorage(kProfile1Dir, kGaia2), nullptr);
  SeedProfileEntry(kProfile1Dir, kGaia1);
  base::HistogramTester histogram_tester;

  RunSweep();

  EXPECT_THAT(StoredKeys(), IsEmpty());
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.DeleteReason",
      ProfileRegistryDeleteReason::kSweepEntryMismatch, 1);
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.Sweep.RemovedCount", 1, 1);
}

TEST_F(ProfileRegistrySweeperTest,
       DeletesEphemeralAndMarkedForDeletionProfiles) {
  ProfileAttributesEntry* ephemeral = AddProfileToStorage(kProfile1Dir, kGaia1);
  ASSERT_NE(ephemeral, nullptr);
  ephemeral->SetIsEphemeral(true);
  SeedProfileEntry(kProfile1Dir, kGaia1);

  ProfileAttributesEntry* deleting = AddProfileToStorage(kProfile2Dir, kGaia2);
  ASSERT_NE(deleting, nullptr);
  MarkProfileDirectoryForDeletion(deleting->GetPath());
  SeedProfileEntry(kProfile2Dir, kGaia2);
  base::HistogramTester histogram_tester;

  RunSweep();

  EXPECT_THAT(StoredKeys(), IsEmpty());
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.DeleteReason",
      ProfileRegistryDeleteReason::kSweepEphemeral, 2);
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.Sweep.RemovedCount", 2, 1);
}

TEST_F(ProfileRegistrySweeperTest, DeletesEntryWithEmptyClientId) {
  ASSERT_NE(AddProfileToStorage(kProfile1Dir, kGaia1), nullptr);
  SeedProfileEntry(kProfile1Dir, kGaia1, /*client_id=*/"");
  base::HistogramTester histogram_tester;

  RunSweep();

  EXPECT_THAT(StoredKeys(), IsEmpty());
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.DeleteReason",
      ProfileRegistryDeleteReason::kSweepEntryMismatch, 1);
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.Sweep.RemovedCount", 1, 1);
}

TEST_F(ProfileRegistrySweeperTest, DeletesStaleOrMismatchedKeyForThisInstall) {
  ASSERT_NE(AddProfileToStorage(kProfile1Dir, kGaia1), nullptr);
  ASSERT_NE(AddProfileToStorage(kProfile2Dir, kGaia2), nullptr);
  // Legacy Sync-client-ID key whose entry fields match `kProfile1Dir`.
  SeedEntry(kClientId1, MakeEntry(kProfile1Dir, kGaia1));
  // The key and account of `kProfile2Dir`, but the entry names
  // `kProfile1Dir`.
  SeedEntry(ProfileKey(kProfile2Dir), MakeEntry(kProfile1Dir, kGaia2));
  base::HistogramTester histogram_tester;

  RunSweep();

  EXPECT_THAT(StoredKeys(), IsEmpty());
  histogram_tester.ExpectBucketCount(
      "Browser.Actuator.ProfileRegistry.DeleteReason",
      ProfileRegistryDeleteReason::kSweepOrphan, 1);
  histogram_tester.ExpectBucketCount(
      "Browser.Actuator.ProfileRegistry.DeleteReason",
      ProfileRegistryDeleteReason::kSweepEntryMismatch, 1);
  histogram_tester.ExpectTotalCount(
      "Browser.Actuator.ProfileRegistry.DeleteReason", 2);
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.Sweep.RemovedCount", 2, 1);
}

TEST_F(ProfileRegistrySweeperTest,
       LeavesOtherChannelsAndUserDataDirsUntouched) {
  static constexpr char kOtherBundleId[] = "com.google.Chrome.canary";
  const std::string other_channel_key = GetLocalActuationProfileKey(
      kOtherBundleId, user_data_dir().AppendASCII(kOrphanProfileDir));
  SeedEntry(other_channel_key,
            MakeEntry(kOrphanProfileDir, kGaia1, kClientId1, kOtherBundleId));

  base::ScopedTempDir other_data_dir;
  ASSERT_TRUE(other_data_dir.CreateUniqueTempDir());
  const std::string other_install_id =
      GetLocalActuationInstallId(other_data_dir.GetPath());
  const std::string other_dir_key = GetLocalActuationProfileKey(
      other_data_dir.GetPath().AppendASCII(kOrphanProfileDir));
  SeedEntry(other_dir_key,
            MakeEntry(kOrphanProfileDir, kGaia2, kClientId1,
                      base::apple::BaseBundleID(), other_install_id));
  base::HistogramTester histogram_tester;

  RunSweep();

  EXPECT_THAT(StoredKeys(),
              UnorderedElementsAre(other_channel_key, other_dir_key));
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.Sweep.RemovedCount", 0, 1);
  histogram_tester.ExpectTotalCount(
      "Browser.Actuator.ProfileRegistry.DeleteReason", 0);
}

TEST_F(ProfileRegistrySweeperTest, SweepEmitsZeroWhenKeychainIsEmpty) {
  ASSERT_NE(AddProfileToStorage(kProfile1Dir, kGaia1), nullptr);
  base::HistogramTester histogram_tester;

  RunSweep();

  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.Keychain.ReadAllStatus",
      errSecItemNotFound, 1);
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.Sweep.RemovedCount", 0, 1);
  histogram_tester.ExpectTotalCount(
      "Browser.Actuator.ProfileRegistry.DeleteReason", 0);
  EXPECT_THAT(StoredKeys(), IsEmpty());
}

TEST_F(ProfileRegistrySweeperTest,
       SweepSkipsRemovedCountWhenKeychainReadFails) {
  ASSERT_NE(AddProfileToStorage(kProfile1Dir, kGaia1), nullptr);
  fake_keychain_.emplace("TEAMID.com.example.other-group");
  base::HistogramTester histogram_tester;

  RunSweep();

  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.ProfileRegistry.Keychain.ReadAllStatus",
      errSecMissingEntitlement, 1);
  histogram_tester.ExpectTotalCount(
      "Browser.Actuator.ProfileRegistry.Sweep.RemovedCount", 0);
  histogram_tester.ExpectTotalCount(
      "Browser.Actuator.ProfileRegistry.DeleteReason", 0);
}

TEST_F(ProfileRegistrySweeperTest, SkipsUnparsableForeignTypeAndEmptyKeyItems) {
  static constexpr char kCorruptKey[] = "corrupt-key";
  static constexpr char kFutureTypeKey[] = "future-type-key";
  static constexpr uint8_t kGarbageBytes[] = {0xff, 0x00, 0xfe};
  ASSERT_TRUE(WriteProfileRegistryEntryToKeychain(kCorruptKey, kGarbageBytes));

  const std::string future_any = EncodeRawAnyProto(
      "type.googleapis.com/browser_actuator.FutureEntry", "\x08\x01");
  ASSERT_EQ(ParseProfileRegistryEntryFromAny(base::as_byte_span(future_any)),
            std::nullopt);
  ASSERT_TRUE(WriteProfileRegistryEntryToKeychain(
      kFutureTypeKey, base::as_byte_span(future_any)));

  const std::string orphan_bytes =
      SerializeProfileRegistryEntryAsAny(MakeEntry(kOrphanProfileDir, kGaia1));
  NSDictionary* empty_key_item = @{
    CFToNSPtrCast(kSecClass) : CFToNSPtrCast(kSecClassGenericPassword),
    CFToNSPtrCast(kSecAttrAccessGroup) :
        base::SysUTF8ToNSString(kLocalActuationKeychainAccessGroup),
    CFToNSPtrCast(kSecAttrService) :
        base::SysUTF8ToNSString(kProfileRegistryKeychainService),
    CFToNSPtrCast(kSecAttrAccount) : @"",
    CFToNSPtrCast(kSecUseDataProtectionKeychain) : @YES,
    CFToNSPtrCast(kSecValueData) : [NSData dataWithBytes:orphan_bytes.data()
                                                  length:orphan_bytes.size()],
  };
  ASSERT_EQ(fake_keychain_->keychain()->ItemAdd(
                base::apple::NSToCFPtrCast(empty_key_item), /*result=*/nullptr),
            errSecSuccess);

  SeedProfileEntry(kOrphanProfileDir, kGaia1);

  RunSweep();

  EXPECT_THAT(StoredKeys(),
              UnorderedElementsAre(kCorruptKey, kFutureTypeKey, ""));
}

TEST_F(ProfileRegistrySweeperTest, AcceptsUserDataDirWithTrailingSeparator) {
  ASSERT_NE(AddProfileToStorage(kProfile1Dir, kGaia1), nullptr);
  SeedProfileEntry(kProfile1Dir, kGaia1);
  SeedProfileEntry(kOrphanProfileDir, kGaia2);

  base::RunLoop run_loop;
  SweepProfileRegistryForTesting(storage(),
                                 user_data_dir().AsEndingWithSeparator(),
                                 run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_THAT(StoredKeys(), UnorderedElementsAre(ProfileKey(kProfile1Dir)));
}

TEST_F(ProfileRegistrySweeperTest, IgnoresProfilesOutsideUserDataDir) {
  ASSERT_NE(AddProfileToStorage(kProfile1Dir, kGaia1), nullptr);
  base::ScopedTempDir other_data_dir;
  ASSERT_TRUE(other_data_dir.CreateUniqueTempDir());
  // An item of the install at `other_data_dir`, stored under the key of a
  // profile in `user_data_dir()`. That profile must not keep it.
  SeedEntry(
      ProfileKey(kProfile1Dir),
      MakeEntry(kProfile1Dir, kGaia1, kClientId1, base::apple::BaseBundleID(),
                GetLocalActuationInstallId(other_data_dir.GetPath())));

  base::RunLoop run_loop;
  SweepProfileRegistryForTesting(storage(), other_data_dir.GetPath(),
                                 run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_THAT(StoredKeys(), IsEmpty());
}

// Runs on mock time to step over the startup delay. The Keychain entitlement
// gate is not covered: the fake keychain holds items only in the access group
// it reports as the entitlement.
class ProfileRegistryStartupSweepTest : public ProfileRegistrySweeperTest {
 protected:
  ProfileRegistryStartupSweepTest()
      : ProfileRegistrySweeperTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  // Advances mock time by `delta`, then runs every pending task, including
  // Keychain tasks.
  void FastForwardAndRunTasks(base::TimeDelta delta) {
    task_environment_.FastForwardBy(delta);
    task_environment_.RunUntilIdle();
  }
};

TEST_F(ProfileRegistryStartupSweepTest, SweepsAfterStartupDelay) {
  ASSERT_NE(AddProfileToStorage(kProfile1Dir, kGaia1), nullptr);
  SeedProfileEntry(kProfile1Dir, kGaia1);
  SeedProfileEntry(kOrphanProfileDir, kGaia2);

  MaybeSweepProfileRegistryOnStartup();
  FastForwardAndRunTasks(kProfileRegistryStartupSweepDelay - base::Seconds(1));
  EXPECT_THAT(StoredKeys(),
              UnorderedElementsAre(ProfileKey(kProfile1Dir),
                                   ProfileKey(kOrphanProfileDir)));

  FastForwardAndRunTasks(base::Seconds(1));
  EXPECT_THAT(StoredKeys(), UnorderedElementsAre(ProfileKey(kProfile1Dir)));
}

TEST_F(ProfileRegistryStartupSweepTest, HonorsFeatureAndDataDirGates) {
  ASSERT_NE(AddProfileToStorage(kProfile1Dir, kGaia1), nullptr);
  SeedProfileEntry(kProfile1Dir, kGaia1);
  SeedProfileEntry(kOrphanProfileDir, kGaia2);

  {
    base::test::ScopedFeatureList disabled;
    disabled.InitAndDisableFeature(kBrowserActuatorProfileRegistry);
    MaybeSweepProfileRegistryOnStartup();
    FastForwardAndRunTasks(kProfileRegistryStartupSweepDelay);
    EXPECT_THAT(StoredKeys(),
                UnorderedElementsAre(ProfileKey(kProfile1Dir),
                                     ProfileKey(kOrphanProfileDir)));
  }

  chrome::SetUsingDefaultUserDataDirectoryForTesting(false);
  MaybeSweepProfileRegistryOnStartup();
  FastForwardAndRunTasks(kProfileRegistryStartupSweepDelay);
  EXPECT_THAT(StoredKeys(),
              UnorderedElementsAre(ProfileKey(kProfile1Dir),
                                   ProfileKey(kOrphanProfileDir)));
}

TEST_F(ProfileRegistryStartupSweepTest, DoesNothingOnceProfileManagerIsGone) {
  ASSERT_NE(AddProfileToStorage(kProfile1Dir, kGaia1), nullptr);
  SeedProfileEntry(kOrphanProfileDir, kGaia2);
  const std::string orphan_key = ProfileKey(kOrphanProfileDir);
  base::HistogramTester histogram_tester;

  MaybeSweepProfileRegistryOnStartup();
  profile_manager_.reset();
  FastForwardAndRunTasks(kProfileRegistryStartupSweepDelay);

  EXPECT_THAT(StoredKeys(), UnorderedElementsAre(orphan_key));
  histogram_tester.ExpectTotalCount(
      "Browser.Actuator.ProfileRegistry.Sweep.RemovedCount", 0);
  histogram_tester.ExpectTotalCount(
      "Browser.Actuator.ProfileRegistry.DeleteReason", 0);
}

TEST_F(ProfileRegistrySweeperTest,
       SerializesWithProfileRegistryServiceOnSharedSequence) {
  // Prevent the factory from attaching a duplicate service to `profile` when
  // `TestingProfile` initializes.
  chrome::SetUsingDefaultUserDataDirectoryForTesting(false);
  ASSERT_NE(AddProfileToStorage(kProfile1Dir, /*gaia_id=*/""), nullptr);
  SeedProfileEntry(kProfile1Dir, kGaia1);

  // Queue the startup sweep while `kProfile1Dir` is still signed out, without
  // draining the Keychain sequence yet.
  SweepProfileRegistryForTesting(storage(), user_data_dir(), base::DoNothing());

  TestingProfile::Builder builder;
  builder.SetPath(user_data_dir().AppendASCII(kProfile1Dir));
  builder.AddTestingFactory(
      DeviceInfoSyncServiceFactory::GetInstance(),
      base::BindRepeating(&BuildFakeDeviceInfoSyncService));
  std::unique_ptr<TestingProfile> profile =
      IdentityTestEnvironmentProfileAdaptor::
          CreateProfileForIdentityTestEnvironment(builder);
  IdentityTestEnvironmentProfileAdaptor identity_adaptor(profile.get());
  const AccountInfo account =
      identity_adaptor.identity_test_env()->MakePrimaryAccountAvailable(
          "user@example.com", signin::ConsentLevel::kSignin);

  auto service = std::make_unique<ProfileRegistryService>(
      profile.get(), IdentityManagerFactory::GetForProfile(profile.get()),
      DeviceInfoSyncServiceFactory::GetForProfile(profile.get()),
      profile_manager_->profile_manager());

  FlushKeychainSequence();
  service->Shutdown();

  const std::optional<std::vector<ProfileRegistryKeychainItem>> items =
      ReadAllProfileRegistryEntriesFromKeychain();
  ASSERT_TRUE(items.has_value());
  ASSERT_EQ(items->size(), 1u);
  EXPECT_EQ((*items)[0].key, ProfileKey(kProfile1Dir));
  std::optional<ChromeProfileRegistryEntry> parsed =
      ParseProfileRegistryEntryFromAny((*items)[0].entry_bytes);
  ASSERT_TRUE(parsed.has_value());
  EXPECT_EQ(parsed->gaia_id(), account.GetGaiaId().ToString());
}

}  // namespace
}  // namespace browser_actuator
