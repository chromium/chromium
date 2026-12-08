// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>

#include "base/containers/span.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/protobuf_matchers.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/metrics/chrome_metrics_service_accessor.h"
#include "chrome/browser/metrics/testing/metrics_consent_override.h"
#include "chrome/browser/personal_context/personal_context_eligibility_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/browser/sync/test/integration/bookmarks_helper.h"
#include "chrome/browser/sync/test/integration/committed_all_nudged_changes_checker.h"
#include "chrome/browser/sync/test/integration/device_info_helper.h"
#include "chrome/browser/sync/test/integration/sync_service_impl_harness.h"
#include "chrome/browser/sync/test/integration/sync_test.h"
#include "components/browser_sync/browser_sync_switches.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/personal_context/core/mock_personal_context_eligibility_service.h"
#include "components/personal_context/core/personal_context_features.h"
#include "components/personal_context/core/personal_context_key_manager.h"
#include "components/personal_context/core/personal_context_prefs.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/hybrid_encryption_key.pb.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/base/tink_key.pb.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/time.h"
#include "components/sync/protocol/device_info_specifics.pb.h"
#include "components/sync/protocol/entity_specifics.pb.h"
#include "components/sync/protocol/sync.pb.h"
#include "components/sync/protocol/sync_entity.pb.h"
#include "components/sync/protocol/sync_enums.pb.h"
#include "components/sync/service/device_statistics_scheduler.h"
#include "components/sync/service/device_statistics_tracker.h"
#include "components/sync/test/fake_server.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/device_info_sync_service.h"
#include "components/sync_device_info/device_info_tracker.h"
#include "components/sync_device_info/device_info_util.h"
#include "components/sync_device_info/device_name_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_launcher.h"
#include "google_apis/gaia/gaia_urls.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/android_info.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace {

using base::test::EqualsProto;
using bookmarks_helper::GetBookmarkModel;
using bookmarks_helper::StoreType;
using device_info_helper::HasCacheGuid;
using device_info_helper::HasSharingFields;
using syncer::DataType;
using syncer::DataTypeSet;
using testing::AllOf;
using testing::Contains;
using testing::ElementsAre;
using testing::ExplainMatchResult;
using testing::IsEmpty;
using testing::IsSupersetOf;
using testing::Not;
using testing::UnorderedElementsAre;

MATCHER(HasFullHardwareClass, "") {
  return !arg.specifics().device_info().full_hardware_class().empty();
}

MATCHER(IsFullHardwareClassEmpty, "") {
  return arg.specifics().device_info().full_hardware_class().empty();
}

MATCHER_P(ModelEntryHasCacheGuid, expected_cache_guid, "") {
  return arg->guid() == expected_cache_guid;
}

MATCHER_P(HasInterestedDataType, expected_data_type, "") {
  for (int32_t interested_data_type_id : arg.specifics()
                                             .device_info()
                                             .invalidation_fields()
                                             .interested_data_type_ids()) {
    if (interested_data_type_id ==
        syncer::GetSpecificsFieldNumberFromDataType(expected_data_type)) {
      return true;
    }
  }
  return false;
}

MATCHER_P(HasPersonalContextFields, matcher, "") {
  return ExplainMatchResult(
      matcher, arg.specifics().device_info().personal_context_fields(),
      result_listener);
}

MATCHER_P(HasSendTabToSelfReceivingEnabled, expected_enabled, "") {
  const sync_pb::FeatureSpecificFields& feature_fields =
      arg.specifics().device_info().feature_fields();
  if (!feature_fields.has_send_tab_to_self_receiving_enabled()) {
    *result_listener << "which does not set send_tab_to_self_receiving_enabled";
    return false;
  }
  return ExplainMatchResult(expected_enabled,
                            feature_fields.send_tab_to_self_receiving_enabled(),
                            result_listener);
}

std::string CacheGuidForSuffix(int suffix) {
  return base::StringPrintf("cache guid %d", suffix);
}

std::string ClientNameForSuffix(int suffix) {
  return base::StringPrintf("client name %d", suffix);
}

std::string SyncUserAgentForSuffix(int suffix) {
  return base::StringPrintf("sync user agent %d", suffix);
}

std::string ChromeVersionForSuffix(int suffix) {
  return base::StringPrintf("chrome version %d", suffix);
}

std::string SigninScopedDeviceIdForSuffix(int suffix) {
  return base::StringPrintf("signin scoped device id %d", suffix);
}

DataTypeSet DefaultInterestedDataTypes() {
  return Difference(syncer::ProtocolTypes(), syncer::CommitOnlyTypes());
}

sync_pb::DeviceInfoSpecifics CreateSpecifics(
    int suffix,
    const std::string& fcm_registration_token,
    const DataTypeSet& interested_data_types) {
  sync_pb::DeviceInfoSpecifics specifics;
  specifics.set_cache_guid(CacheGuidForSuffix(suffix));
  specifics.set_client_name(ClientNameForSuffix(suffix));
  specifics.set_os_type(sync_pb::SyncEnums_OsType_OS_TYPE_LINUX);
  specifics.set_device_form_factor(
      sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP);
  specifics.set_sync_user_agent(SyncUserAgentForSuffix(suffix));
  specifics.mutable_chrome_version_info()->set_version_number(
      ChromeVersionForSuffix(suffix));
  specifics.set_signin_scoped_device_id(SigninScopedDeviceIdForSuffix(suffix));
  specifics.set_last_updated_timestamp(
      syncer::TimeToProtoTime(base::Time::Now()));
  auto& mutable_interested_data_type_ids =
      *specifics.mutable_invalidation_fields()
           ->mutable_interested_data_type_ids();
  for (DataType type : interested_data_types) {
    mutable_interested_data_type_ids.Add(
        syncer::GetSpecificsFieldNumberFromDataType(type));
  }
  if (!fcm_registration_token.empty()) {
    specifics.mutable_invalidation_fields()->set_instance_id_token(
        fcm_registration_token);
  }
  return specifics;
}

// Creates specifics for a client without sync standalone invalidations.
sync_pb::DeviceInfoSpecifics CreateSpecifics(int suffix) {
  return CreateSpecifics(suffix, /*fcm_registration_token=*/"",
                         DefaultInterestedDataTypes());
}

// Waits for a DeviceInfo entity to be committed to the fake server (regardless
// whether the commit succeeds or not). Note that it doesn't handle disabled
// network case.
class DeviceInfoCommitChecker : public SingleClientStatusChangeChecker {
  // SingleClientStatusChangeChecker is used instead of
  // FakeServerMatchStatusChecker because current checker is used when there is
  // an HTTP error on the fake server.
 public:
  DeviceInfoCommitChecker(syncer::SyncServiceImpl* service,
                          fake_server::FakeServer* fake_server)
      : SingleClientStatusChangeChecker(service), fake_server_(fake_server) {}

  // StatusChangeChecker overrides.
  bool IsExitConditionSatisfied(std::ostream* os) override {
    *os << "Waiting for DeviceInfo to be committed.";

    sync_pb::ClientToServerMessage message;
    fake_server_->GetLastCommitMessage(&message);
    for (const sync_pb::SyncEntity& entity : message.commit().entries()) {
      if (entity.specifics().has_device_info()) {
        return true;
      }
    }

    return false;
  }

 private:
  const raw_ptr<fake_server::FakeServer> fake_server_;
};

class SingleClientDeviceInfoSyncTest
    : public SyncTest,
      public testing::WithParamInterface<SyncTest::SetupSyncMode> {
 public:
  SingleClientDeviceInfoSyncTest() : SyncTest(SINGLE_CLIENT) {
    std::vector<base::test::FeatureRefAndParams> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;
    if (GetSetupSyncMode() == SetupSyncMode::kSyncTransportOnly) {
      enabled_features.emplace_back(
          switches::kSyncEnableBookmarksInTransportMode,
          base::FieldTrialParams{});
    } else {
      // Skip sync-to-signin migration for sync-the-feature tests. This is to
      // avoid the sync state changing between the PRE_ tests.
      disabled_features.push_back(switches::kMigrateSyncingUserToSignedIn);
    }
    scoped_feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                       disabled_features);
  }

  SingleClientDeviceInfoSyncTest(const SingleClientDeviceInfoSyncTest&) =
      delete;
  SingleClientDeviceInfoSyncTest& operator=(
      const SingleClientDeviceInfoSyncTest&) = delete;

  ~SingleClientDeviceInfoSyncTest() override = default;

  [[nodiscard]] bool SetupSync() {
    if (!SyncTest::SetupSync()) {
      return false;
    }

    // Wait for committing DeviceInfo with sharing_fields, it may happen
    // asynchronously due to FCM token registration.
    return device_info_helper::WaitForFullDeviceInfoCommitted(
        GetFakeServer(), GetLocalCacheGuid());
  }

  SyncTest::SetupSyncMode GetSetupSyncMode() const override {
    return GetParam();
  }

  std::string GetLocalCacheGuid() const {
    return GetCacheGuid(/*profile_index=*/0);
  }

  syncer::DeviceInfoTracker* GetDeviceInfoTracker() {
    return DeviceInfoSyncServiceFactory::GetForProfile(GetProfile(0))
        ->GetDeviceInfoTracker();
  }

  // Injects a test DeviceInfo entity to the fake server with disabled sync
  // standalone invalidations, given |suffix|.
  void InjectDeviceInfoEntityToServer(int suffix,
                                      int64_t creation_time = 0,
                                      int64_t last_modified_time = 0) {
    InjectDeviceInfoSpecificsToServer(CreateSpecifics(suffix), creation_time,
                                      last_modified_time);
  }

  // Injects an arbitrary test DeviceInfo entity to the fake server.
  void InjectDeviceInfoSpecificsToServer(
      const sync_pb::DeviceInfoSpecifics& device_info_specifics,
      int64_t creation_time = 0,
      int64_t last_modified_time = 0) {
    sync_pb::EntitySpecifics specifics;
    *specifics.mutable_device_info() = device_info_specifics;
    GetFakeServer()->InjectEntity(
        syncer::PersistentUniqueClientEntity::CreateFromSpecificsForTesting(
            /*non_unique_name=*/"",
            /*client_tag=*/
            syncer::DeviceInfoUtil::SpecificsToTag(specifics.device_info()),
            specifics, creation_time, last_modified_time));
  }

  StoreType GetStoreType() const {
    return GetSetupSyncMode() == SyncTest::SetupSyncMode::kSyncTransportOnly
               ? StoreType::kAccountStore
               : StoreType::kLocalOrSyncableStore;
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(,
                         SingleClientDeviceInfoSyncTest,
                         GetSyncTestModes(),
                         testing::PrintToStringParamName());

#if BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTest,
                       UmaEnabledSetFullHardwareClass) {
  bool uma_enabled = true;
  ChromeMetricsServiceAccessor::SetMetricsAndCrashReportingForTesting(
      &uma_enabled);
  ASSERT_TRUE(SetupSync());

  EXPECT_THAT(fake_server_->GetSyncEntitiesByDataType(syncer::DEVICE_INFO),
              Contains(HasFullHardwareClass()));

  ChromeMetricsServiceAccessor::SetMetricsAndCrashReportingForTesting(nullptr);
}

IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTest,
                       UmaDisabledFullHardwareClassEmpty) {
  bool uma_enabled = false;
  ChromeMetricsServiceAccessor::SetMetricsAndCrashReportingForTesting(
      &uma_enabled);
  ASSERT_TRUE(SetupSync());

  EXPECT_THAT(fake_server_->GetSyncEntitiesByDataType(syncer::DEVICE_INFO),
              Contains(IsFullHardwareClassEmpty()));

  ChromeMetricsServiceAccessor::SetMetricsAndCrashReportingForTesting(nullptr);
}
#else
IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTest,
                       UmaEnabledFullHardwareClassOnNonChromeOS) {
  bool uma_enabled = true;
  ChromeMetricsServiceAccessor::SetMetricsAndCrashReportingForTesting(
      &uma_enabled);
  ASSERT_TRUE(SetupSync());

  EXPECT_THAT(fake_server_->GetSyncEntitiesByDataType(syncer::DEVICE_INFO),
              Contains(IsFullHardwareClassEmpty()));

  ChromeMetricsServiceAccessor::SetMetricsAndCrashReportingForTesting(nullptr);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

// Verifies that the local Chrome browser commits its `DeviceInfo` entity to the
// server with `send_tab_to_self_receiving_enabled` set to `true`.
IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTest, CommitLocalDevice) {
  ASSERT_TRUE(SetupSync());

  // The local device should eventually be committed to the server.
  EXPECT_TRUE(ServerDeviceInfoMatchChecker(
                  GetFakeServer(),
                  ElementsAre(AllOf(HasCacheGuid(GetLocalCacheGuid()),
                                    HasSendTabToSelfReceivingEnabled(true))))
                  .Wait());
}

// ChromeOS doesn't support sign-out.
#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTest,
                       ShouldDeleteDeviceInfoOnServerWhenSignedOut) {
  ASSERT_TRUE(SetupSync());

  // The local device should eventually be committed to the server.
  ASSERT_TRUE(
      ServerDeviceInfoMatchChecker(
          GetFakeServer(), ElementsAre(HasCacheGuid(GetLocalCacheGuid())))
          .Wait());

  // Sign out. This should trigger a SyncDisabledEvent to the server.
  GetClient(0)->SignOutPrimaryAccount();

  // The FakeServer should receive a SyncDisabledEvent and generate a tombstone,
  // leaving 0 normal DeviceInfo entities. Wait for it.
  EXPECT_TRUE(ServerDeviceInfoMatchChecker(GetFakeServer(), IsEmpty()).Wait());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTest, DownloadRemoteDevices) {
  InjectDeviceInfoEntityToServer(/*suffix=*/1);
  InjectDeviceInfoEntityToServer(/*suffix=*/2);

  ASSERT_TRUE(SetupSync());

  // The local device may or may not already be committed at this point.
  ASSERT_THAT(fake_server_->GetSyncEntitiesByDataType(syncer::DEVICE_INFO),
              IsSupersetOf({HasCacheGuid(CacheGuidForSuffix(1)),
                            HasCacheGuid(CacheGuidForSuffix(2))}));

  EXPECT_THAT(
      GetDeviceInfoTracker()->GetAllDeviceInfo(),
      UnorderedElementsAre(ModelEntryHasCacheGuid(GetLocalCacheGuid()),
                           ModelEntryHasCacheGuid(CacheGuidForSuffix(1)),
                           ModelEntryHasCacheGuid(CacheGuidForSuffix(2))));
}

// Verifies that a remote device's `server_determined_model_name` is synced and
// used as its display name by `syncer::GetDeviceDisplayName()`.
IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTest,
                       UseServerDeterminedDeviceName) {
  constexpr char kServerDeterminedModelName[] = "Galaxy S22 Ultra";

  // Inject a remote Android device with a server-determined model name.
  sync_pb::DeviceInfoSpecifics specifics = CreateSpecifics(/*suffix=*/1);
  specifics.set_os_type(sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID);
  specifics.set_device_form_factor(
      sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE);
  specifics.set_server_determined_model_name(kServerDeterminedModelName);
  InjectDeviceInfoSpecificsToServer(specifics);

  ASSERT_TRUE(SetupSync());

  // Verify the remote device is downloaded.
  ASSERT_THAT(
      GetDeviceInfoTracker()->GetAllDeviceInfo(),
      UnorderedElementsAre(ModelEntryHasCacheGuid(GetLocalCacheGuid()),
                           ModelEntryHasCacheGuid(CacheGuidForSuffix(1))));

  // Get the remote device info.
  const syncer::DeviceInfo* remote_device =
      GetDeviceInfoTracker()->GetChromeDeviceInfo(CacheGuidForSuffix(1));
  ASSERT_TRUE(remote_device);
  EXPECT_EQ(remote_device->server_determined_model_name(),
            kServerDeterminedModelName);

  // Verify the display name uses the server-determined name.
  EXPECT_EQ(syncer::GetDeviceDisplayName(remote_device),
            kServerDeterminedModelName);
}

class SingleClientDeviceInfoSyncTestWithPersonalContext
    : public SingleClientDeviceInfoSyncTest {
 public:
  SingleClientDeviceInfoSyncTestWithPersonalContext() {
    feature_list_.InitWithFeatures(
        {personal_context::features::kPersonalContext,
         personal_context::features::kPersonalContextHandleEncryptedPayloads,
         personal_context::features::kAutofillAmbientAutofillPassport,
         personal_context::features::kAutofillAmbientAutofillDriversLicense},
        {});
  }

  void SetUpInProcessBrowserTestFixture() override {
    SingleClientDeviceInfoSyncTest::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                &SingleClientDeviceInfoSyncTestWithPersonalContext::
                    OnWillCreateBrowserContextServices,
                base::Unretained(this)));
  }

 private:
  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    PersonalContextEligibilityServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext*)
                                         -> std::unique_ptr<KeyedService> {
          auto mock = std::make_unique<testing::NiceMock<
              personal_context::MockPersonalContextEligibilityService>>();
          ON_CALL(*mock, IsInitialized).WillByDefault(testing::Return(true));
          ON_CALL(*mock, IsEligibleForEncryption)
              .WillByDefault(testing::Return(true));
          return mock;
        }));
  }

  base::test::ScopedFeatureList feature_list_;
  base::CallbackListSubscription create_services_subscription_;
};

IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTestWithPersonalContext,
                       UploadLocalPersonalContextPublicKey) {
  ASSERT_TRUE(SetupSync());

  std::vector<uint8_t> expected_public_key = personal_context::
      PersonalContextKeyManager::GetOrCreateLocalPublicKeyBytes(
          GetProfile(0)->GetPrefs(),
          PersonalContextEligibilityServiceFactory::GetForProfile(
              GetProfile(0)));
  ASSERT_FALSE(expected_public_key.empty());

  tink::Keyset keyset;
  ASSERT_TRUE(keyset.ParseFromArray(expected_public_key.data(),
                                    expected_public_key.size()));
  ASSERT_EQ(keyset.primary_key_id(), 1u);
  ASSERT_EQ(keyset.key_size(), 1);
  ASSERT_EQ(keyset.key(0).key_data().type_url(),
            "type.googleapis.com/google.crypto.tink.HpkePublicKey");

  tink::HpkePublicKey hpke_public_key;
  ASSERT_TRUE(hpke_public_key.ParseFromString(
      keyset.key(0).key_data().value()));
  EXPECT_EQ(hpke_public_key.version(), 0u);
  EXPECT_EQ(hpke_public_key.params().kem(), tink::HpkeKem::ML_KEM768);
  EXPECT_EQ(hpke_public_key.params().kdf(), tink::HpkeKdf::HKDF_SHA256);
  EXPECT_EQ(hpke_public_key.params().aead(), tink::HpkeAead::AES_128_GCM);
  EXPECT_EQ(hpke_public_key.public_key().size(), 1184u);

  sync_pb::PersonalContextSpecificFields expected_personal_context_fields;
  expected_personal_context_fields.set_serialized_tink_keyset(
      expected_public_key.data(), expected_public_key.size());
  expected_personal_context_fields.set_eligible_for_spii(true);

  // The local device with the personal context public key should be committed
  // to the server.
  EXPECT_TRUE(ServerDeviceInfoMatchChecker(
                  GetFakeServer(),
                  ElementsAre(AllOf(HasCacheGuid(GetLocalCacheGuid()),
                                    HasPersonalContextFields(EqualsProto(
                                        expected_personal_context_fields)))))
                  .Wait());

  // Verify that the local DeviceInfo in the tracker contains the personal
  // context info.
  const syncer::DeviceInfo* local_device =
      GetDeviceInfoTracker()->GetChromeDeviceInfo(GetLocalCacheGuid());
  ASSERT_TRUE(local_device);
  ASSERT_TRUE(local_device->personal_context_info().has_value());
  EXPECT_EQ(local_device->personal_context_info()->serialized_tink_keyset,
            expected_public_key);
}

IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTestWithPersonalContext,
                       KeyGenerationTriggersImmediateDeviceInfoCommit) {
  ASSERT_TRUE(SetupSync());

  const syncer::DeviceInfo* local_device =
      GetDeviceInfoTracker()->GetChromeDeviceInfo(GetLocalCacheGuid());
  ASSERT_TRUE(local_device);

  // Clear existing private key from prefs to simulate first-time generation.
  GetProfile(0)->GetPrefs()->ClearPref(
      personal_context::prefs::kPersonalContextPrivateKey);

  personal_context::PersonalContextEligibilityService* eligibility_service =
      PersonalContextEligibilityServiceFactory::GetForProfile(GetProfile(0));

  // Trigger key generation via PersonalContextKeyManager with DeviceInfoSyncService.
  personal_context::PersonalContextKeyManager key_manager(
      GetProfile(0)->GetPrefs(),
      DeviceInfoSyncServiceFactory::GetForProfile(GetProfile(0)),
      eligibility_service);
  std::vector<uint8_t> expected_public_key = personal_context::
      PersonalContextKeyManager::GetOrCreateLocalPublicKeyBytes(
          GetProfile(0)->GetPrefs(), eligibility_service);

  sync_pb::PersonalContextSpecificFields expected_personal_context_fields;
  expected_personal_context_fields.set_serialized_tink_keyset(
      expected_public_key.data(), expected_public_key.size());
  expected_personal_context_fields.set_eligible_for_spii(true);

  // Verify that RefreshLocalDeviceInfo() was called and immediately triggered
  // a commit to the server with the new public key.
  EXPECT_TRUE(ServerDeviceInfoMatchChecker(
                  GetFakeServer(),
                  ElementsAre(AllOf(HasCacheGuid(GetLocalCacheGuid()),
                                    HasPersonalContextFields(EqualsProto(
                                        expected_personal_context_fields)))))
                  .Wait());
}

IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTestWithPersonalContext,
                       DownloadRemoteDeviceWithPersonalContextInfo) {
  const std::vector<uint8_t> kRemoteKeyset = {1, 2, 3, 4, 5};
  sync_pb::DeviceInfoSpecifics specifics = CreateSpecifics(/*suffix=*/1);
  specifics.mutable_personal_context_fields()->set_serialized_tink_keyset(
      kRemoteKeyset.data(), kRemoteKeyset.size());
  specifics.mutable_personal_context_fields()->set_eligible_for_spii(true);
  InjectDeviceInfoSpecificsToServer(specifics);

  ASSERT_TRUE(SetupSync());

  // Verify the remote device is downloaded.
  ASSERT_THAT(
      GetDeviceInfoTracker()->GetAllDeviceInfo(),
      UnorderedElementsAre(ModelEntryHasCacheGuid(GetLocalCacheGuid()),
                           ModelEntryHasCacheGuid(CacheGuidForSuffix(1))));

  const syncer::DeviceInfo* remote_device =
      GetDeviceInfoTracker()->GetChromeDeviceInfo(CacheGuidForSuffix(1));
  ASSERT_TRUE(remote_device);
  ASSERT_TRUE(remote_device->personal_context_info().has_value());
  EXPECT_EQ(remote_device->personal_context_info()->serialized_tink_keyset,
            kRemoteKeyset);
  EXPECT_TRUE(remote_device->personal_context_info()->eligible_for_spii);
}


INSTANTIATE_TEST_SUITE_P(,
                         SingleClientDeviceInfoSyncTestWithPersonalContext,
                         GetSyncTestModes(),
                         testing::PrintToStringParamName());

IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTest,
                       DownloadRemoteDeviceWithoutChromeVersion) {
  sync_pb::DeviceInfoSpecifics device_info_specifics =
      CreateSpecifics(/*suffix=*/1);
  device_info_specifics.clear_chrome_version();
  device_info_specifics.clear_chrome_version_info();
  InjectDeviceInfoSpecificsToServer(device_info_specifics);

  ASSERT_TRUE(SetupSync());

  // Devices without a chrome_version/chrome_version_info correspond to
  // non-Chromium-based clients and should be excluded.
  EXPECT_THAT(
      GetDeviceInfoTracker()->GetAllChromeDeviceInfo(),
      UnorderedElementsAre(ModelEntryHasCacheGuid(GetLocalCacheGuid())));
  EXPECT_THAT(
      GetDeviceInfoTracker()->GetAllDeviceInfo(),
      UnorderedElementsAre(ModelEntryHasCacheGuid(GetLocalCacheGuid()),
                           ModelEntryHasCacheGuid(CacheGuidForSuffix(1))));
}

IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTest,
                       DownloadRemoteDeviceWithOldVersionFieldOnly) {
  sync_pb::DeviceInfoSpecifics device_info_specifics =
      CreateSpecifics(/*suffix=*/1);
  device_info_specifics.clear_chrome_version_info();
  device_info_specifics.set_chrome_version("someversion");
  InjectDeviceInfoSpecificsToServer(device_info_specifics);

  ASSERT_TRUE(SetupSync());

  // Devices with only the deprecated `chrome_version` should still be
  // recognized as Chrome devices.
  EXPECT_THAT(
      GetDeviceInfoTracker()->GetAllChromeDeviceInfo(),
      UnorderedElementsAre(ModelEntryHasCacheGuid(GetLocalCacheGuid()),
                           ModelEntryHasCacheGuid(CacheGuidForSuffix(1))));
}

IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTest,
                       DownloadRemoteDeviceWithNewVersionFieldOnly) {
  sync_pb::DeviceInfoSpecifics device_info_specifics =
      CreateSpecifics(/*suffix=*/1);
  device_info_specifics.clear_chrome_version();
  device_info_specifics.mutable_chrome_version_info()->set_version_number(
      "someversion");
  InjectDeviceInfoSpecificsToServer(device_info_specifics);

  ASSERT_TRUE(SetupSync());

  // Devices with only the new `chrome_version_info` should be recognized as
  // Chrome devices.
  EXPECT_THAT(
      GetDeviceInfoTracker()->GetAllChromeDeviceInfo(),
      UnorderedElementsAre(ModelEntryHasCacheGuid(GetLocalCacheGuid()),
                           ModelEntryHasCacheGuid(CacheGuidForSuffix(1))));
}

// On ChromeOS, Sync-the-feature gets started automatically once a primary
// account is signed in and transport mode is not a thing.
#if !BUILDFLAG(IS_CHROMEOS)

// TODO(crbug.com/40756482): Flaky on Android.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_CommitLocalDevice_TransportOnly \
  DISABLED_CommitLocalDevice_TransportOnly
#else
#define MAYBE_CommitLocalDevice_TransportOnly CommitLocalDevice_TransportOnly
#endif  // BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTest,
                       MAYBE_CommitLocalDevice_TransportOnly) {
  // Setup a primary account, but don't actually enable Sync-the-feature (so
  // that Sync will start in transport mode).
  ASSERT_TRUE(SignIn());

  ASSERT_FALSE(GetSyncService(0)->IsSyncFeatureEnabled());
  ASSERT_TRUE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::DEVICE_INFO));

  // The local device should eventually be committed to the server.
  EXPECT_TRUE(
      ServerDeviceInfoMatchChecker(
          GetFakeServer(), ElementsAre(HasCacheGuid(GetLocalCacheGuid())))
          .Wait());
}

// TODO(crbug.com/40756482): Flaky on Android.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_DownloadRemoteDevices_TransportOnly \
  DISABLED_DownloadRemoteDevices_TransportOnly
#else
#define MAYBE_DownloadRemoteDevices_TransportOnly \
  DownloadRemoteDevices_TransportOnly
#endif  // BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTest,
                       MAYBE_DownloadRemoteDevices_TransportOnly) {
  InjectDeviceInfoEntityToServer(/*suffix=*/1);
  InjectDeviceInfoEntityToServer(/*suffix=*/2);

  // Setup a primary account, but don't actually enable Sync-the-feature (so
  // that Sync will start in transport mode).
  ASSERT_TRUE(SignIn());

  ASSERT_FALSE(GetSyncService(0)->IsSyncFeatureEnabled());
  ASSERT_TRUE(GetSyncService(0)->GetActiveDataTypes().Has(syncer::DEVICE_INFO));

  EXPECT_THAT(fake_server_->GetSyncEntitiesByDataType(syncer::DEVICE_INFO),
              IsSupersetOf({HasCacheGuid(CacheGuidForSuffix(1)),
                            HasCacheGuid(CacheGuidForSuffix(2))}));
}

#endif  // !BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTest,
                       ShouldSetTheOnlyClientFlag) {
  ASSERT_TRUE(SetupSync());

  const std::vector<sync_pb::SyncEntity> entities_before =
      fake_server_->GetSyncEntitiesByDataType(syncer::DEVICE_INFO);

  // Single client flag could be dropped due to a DeviceInfo update in the last
  // GetUpdates request. The next sync cycle may download the latest committed
  // DeviceInfo reflection and drop optimization flags. Hence, make it sure that
  // there are at least 2 sync cycles and check the second one only.
  bookmarks_helper::AddURL(/*profile=*/0, u"Title", GURL("http://foo.com"),
                           GetStoreType());
  ASSERT_TRUE(bookmarks_helper::BookmarkModelMatchesFakeServerChecker(
                  GetBookmarkModel(0), GetSyncService(0), GetFakeServer(),
                  GetStoreType())
                  .Wait());

  // Perform the second sync cycle.
  bookmarks_helper::AddURL(/*profile=*/0, u"Title", GURL("http://foo.com"),
                           GetStoreType());
  ASSERT_TRUE(bookmarks_helper::BookmarkModelMatchesFakeServerChecker(
                  GetBookmarkModel(0), GetSyncService(0), GetFakeServer(),
                  GetStoreType())
                  .Wait());

  // Double check that DeviceInfo hasn't been committed during the test. It may
  // happen if there are any DeviceInfo fields are initialized asynchronously.
  const std::vector<sync_pb::SyncEntity> entities_after =
      fake_server_->GetSyncEntitiesByDataType(syncer::DEVICE_INFO);
  ASSERT_EQ(1U, entities_before.size());
  ASSERT_EQ(1U, entities_after.size());
  ASSERT_EQ(entities_before.front().mtime(), entities_after.front().mtime());

  sync_pb::ClientToServerMessage message;
  GetFakeServer()->GetLastCommitMessage(&message);

  EXPECT_TRUE(message.commit().config_params().single_client());
  EXPECT_TRUE(message.commit()
                  .config_params()
                  .single_client_with_standalone_invalidations());
}

IN_PROC_BROWSER_TEST_P(
    SingleClientDeviceInfoSyncTest,
    ShouldSetTheOnlyClientFlagForStandaloneInvalidationsOnly) {
  // A client without standalone invalidations shouldn't affect |single_client|
  // flag.
  InjectDeviceInfoEntityToServer(/*suffix=*/1);

  ASSERT_TRUE(SetupSync());

  // Single client flag could be dropped due to a DeviceInfo update in the last
  // GetUpdates request. The next sync cycle may download the latest committed
  // DeviceInfo reflection and drop optimization flags. Hence, make it sure that
  // there are at least 2 sync cycles and check the second one only.
  bookmarks_helper::AddURL(/*profile=*/0, u"Title", GURL("http://foo.com"),
                           GetStoreType());
  ASSERT_TRUE(bookmarks_helper::BookmarkModelMatchesFakeServerChecker(
                  GetBookmarkModel(0), GetSyncService(0), GetFakeServer(),
                  GetStoreType())
                  .Wait());

  // Perform the second sync cycle.
  bookmarks_helper::AddURL(/*profile=*/0, u"Title", GURL("http://foo.com"),
                           GetStoreType());
  ASSERT_TRUE(bookmarks_helper::BookmarkModelMatchesFakeServerChecker(
                  GetBookmarkModel(0), GetSyncService(0), GetFakeServer(),
                  GetStoreType())
                  .Wait());

  sync_pb::ClientToServerMessage message;
  GetFakeServer()->GetLastCommitMessage(&message);

  EXPECT_FALSE(message.commit().config_params().single_client());
  EXPECT_TRUE(message.commit()
                  .config_params()
                  .single_client_with_standalone_invalidations());
}

IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTest,
                       ShouldSetTheOnlyClientFlagForDataType) {
  constexpr char kRemoteFcmRegistrationToken[] = "fcm_token_1";
  // Subscribe the remote client only to NIGORI so unrelated data types (e.g.,
  // SESSIONS or PREFERENCES) committed alongside BOOKMARKS do not clear the
  // `single_client` flags.
  InjectDeviceInfoSpecificsToServer(CreateSpecifics(
      /*suffix=*/1, kRemoteFcmRegistrationToken, {syncer::NIGORI}));

  ASSERT_TRUE(SetupSync());

  // Single client flag could be dropped due to a DeviceInfo update in the last
  // GetUpdates request. The next sync cycle may download the latest committed
  // DeviceInfo reflection and drop optimization flags. Hence, make it sure that
  // there are at least 2 sync cycles and check the second one only.
  bookmarks_helper::AddURL(/*profile=*/0, u"Title", GURL("http://foo.com"),
                           GetStoreType());
  ASSERT_TRUE(bookmarks_helper::BookmarkModelMatchesFakeServerChecker(
                  GetBookmarkModel(0), GetSyncService(0), GetFakeServer(),
                  GetStoreType())
                  .Wait());

  // Perform the second sync cycle.
  bookmarks_helper::AddURL(/*profile=*/0, u"Title", GURL("http://foo.com"),
                           GetStoreType());
  ASSERT_TRUE(bookmarks_helper::BookmarkModelMatchesFakeServerChecker(
                  GetBookmarkModel(0), GetSyncService(0), GetFakeServer(),
                  GetStoreType())
                  .Wait());

  sync_pb::ClientToServerMessage message;
  ASSERT_TRUE(GetFakeServer()->GetLastCommitMessage(&message));

  // Confirm the remote device is factored into `config_params`. A trailing
  // non-NIGORI commit (e.g., SESSIONS or PREFERENCES) can still land after the
  // second BOOKMARKS commit before `GetLastCommitMessage()` runs, so do not
  // assert that `message` contains a bookmark entry; any non-NIGORI commit
  // exercises the same single-client behavior here.
  const sync_pb::ClientConfigParams& config_params =
      message.commit().config_params();
  ASSERT_THAT(config_params.devices_fcm_registration_tokens(),
              ElementsAre(kRemoteFcmRegistrationToken));
  EXPECT_TRUE(config_params.single_client());
  EXPECT_TRUE(config_params.single_client_with_standalone_invalidations());
  EXPECT_THAT(config_params.fcm_registration_tokens_for_interested_clients(),
              IsEmpty());
}

IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTest,
                       ShouldNotProvideTheOnlyClientFlag) {
  InjectDeviceInfoSpecificsToServer(CreateSpecifics(
      /*suffix=*/1, "fcm_token_1", DefaultInterestedDataTypes()));

  ASSERT_TRUE(SetupSync());

  // Verify that both DeviceInfos are present on the server.
  ASSERT_THAT(GetFakeServer()->GetSyncEntitiesByDataType(syncer::DEVICE_INFO),
              UnorderedElementsAre(HasCacheGuid(GetLocalCacheGuid()),
                                   HasCacheGuid(CacheGuidForSuffix(1))));

  // Download all the updates from the server to prevent DeviceInfo update while
  // committing.
  GetSyncService(0)->TriggerRefresh(
      syncer::SyncService::TriggerRefreshSource::kUnknown,
      {syncer::DEVICE_INFO});

  // Everything's ready to verify that the next commit request contains
  // single_client which is false. Commit a bookmark to trigger a commit
  // request.
  bookmarks_helper::AddURL(/*profile=*/0, u"Title", GURL("http://foo.com"),
                           GetStoreType());
  ASSERT_TRUE(bookmarks_helper::BookmarkModelMatchesFakeServerChecker(
                  GetBookmarkModel(0), GetSyncService(0), GetFakeServer(),
                  GetStoreType())
                  .Wait());

  sync_pb::ClientToServerMessage message;
  GetFakeServer()->GetLastCommitMessage(&message);

  EXPECT_FALSE(message.commit().config_params().single_client());
  EXPECT_FALSE(message.commit()
                   .config_params()
                   .single_client_with_standalone_invalidations());
}

// This test verifies that single_client optimization flag is not set after
// DeviceInfo has been received (even within the same sync cycle).
IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTest,
                       ShouldNotPopulateTheOnlyClientWhenDeviceInfoUpdated) {
  ASSERT_TRUE(SetupSync());

  const std::vector<sync_pb::SyncEntity> server_device_infos =
      GetFakeServer()->GetSyncEntitiesByDataType(syncer::DEVICE_INFO);
  ASSERT_THAT(server_device_infos,
              ElementsAre(HasCacheGuid(GetLocalCacheGuid())));

  // Simulate going offline to have both downloading and committing updates in
  // the same sync cycle.
  DisableNetwork();

  // Add a DeviceInfo tombstone to cause a commit request (removing local
  // DeviceInfo will cause its reupload).
  GetFakeServer()->InjectEntity(
      syncer::PersistentTombstoneEntity::CreateFromEntity(
          server_device_infos.front()));

  // Simulate DeviceInfo update from a new remote client.
  InjectDeviceInfoEntityToServer(/*suffix=*/1);

  // Simulate going online. This starts a new sync cycle with both GetUpdates
  // and Commit requests.
  EnableNetwork();

  // Waiting for a local DeviceInfo reupload.
  ASSERT_TRUE(ServerDeviceInfoMatchChecker(
                  GetFakeServer(),
                  UnorderedElementsAre(HasCacheGuid(GetLocalCacheGuid()),
                                       HasCacheGuid(CacheGuidForSuffix(1))))
                  .Wait());

  sync_pb::ClientToServerMessage message;
  GetFakeServer()->GetLastCommitMessage(&message);

  // Verify that all the optimization flags are omitted.
  EXPECT_FALSE(message.commit().config_params().single_client());
  EXPECT_FALSE(message.commit()
                   .config_params()
                   .single_client_with_standalone_invalidations());
  EXPECT_THAT(message.commit()
                  .config_params()
                  .fcm_registration_tokens_for_interested_clients(),
              IsEmpty());
}

IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTest,
                       ShouldReuploadLocalDeviceIfRemovedFromServer) {
  ASSERT_TRUE(SetupSync());

  const std::vector<sync_pb::SyncEntity> server_device_infos =
      GetFakeServer()->GetSyncEntitiesByDataType(syncer::DEVICE_INFO);
  ASSERT_THAT(server_device_infos, Contains(HasCacheGuid(GetLocalCacheGuid())));

  GetFakeServer()->InjectEntity(
      syncer::PersistentTombstoneEntity::CreateFromEntity(
          server_device_infos.front()));

  // On receiving the tombstone, the client should reupload its own device info.
  EXPECT_TRUE(
      ServerDeviceInfoMatchChecker(
          GetFakeServer(), ElementsAre(HasCacheGuid(GetLocalCacheGuid())))
          .Wait());
}

IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTest,
                       ShouldRetryDeviceInfoCommitOnAuthError) {
  ASSERT_TRUE(SetupSync());

  GetFakeServer()->SetHttpError(net::HTTP_UNAUTHORIZED);

  // Disable another data type to trigger a commit of a new DeviceInfo entity.
  // Create a checker to catch a commit request before disabling the data type.
  DeviceInfoCommitChecker device_info_committer_checker(GetSyncService(0),
                                                        GetFakeServer());
  ASSERT_TRUE(GetClient(0)->DisableSelectableType(
      syncer::UserSelectableType::kBookmarks));
  ASSERT_TRUE(device_info_committer_checker.Wait());

  GetFakeServer()->ClearHttpError();

  // Wait for the DeviceInfo to be committed to the fake server again.
  EXPECT_TRUE(ServerDeviceInfoMatchChecker(
                  GetFakeServer(),
                  ElementsAre(Not(HasInterestedDataType(syncer::BOOKMARKS))))
                  .Wait());
}

// PRE_* tests aren't supported on Android browser tests.
#if !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTest,
                       PRE_ShouldNotSendDeviceInfoAfterBrowserRestart) {
  ASSERT_TRUE(SetupSync());
}

IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoSyncTest,
                       ShouldNotSendDeviceInfoAfterBrowserRestart) {
  const std::vector<sync_pb::SyncEntity> entities_before =
      fake_server_->GetSyncEntitiesByDataType(syncer::DEVICE_INFO);
  ASSERT_TRUE(SetupClients());
  ASSERT_TRUE(GetClient(0)->AwaitSyncTransportActive());
  ASSERT_TRUE(GetClient(0)->AwaitInvalidationsStatus(/*expected_status=*/true));

  // Ensure any pending local changes are committed.
  ASSERT_TRUE(CommittedAllNudgedChangesChecker(GetSyncService(0)).Wait());

  // Verify that no DeviceInfo has been committed to the server.
  const std::vector<sync_pb::SyncEntity> entities_after =
      fake_server_->GetSyncEntitiesByDataType(syncer::DEVICE_INFO);
  ASSERT_EQ(1U, entities_before.size());
  ASSERT_EQ(1U, entities_after.size());
  EXPECT_EQ(entities_before.front().mtime(), entities_after.front().mtime());
}
#endif  // !BUILDFLAG(IS_ANDROID)

class SingleClientDeviceInfoWithDeviceStatisticsSyncTest
    : public SingleClientDeviceInfoSyncTest {
 public:
  explicit SingleClientDeviceInfoWithDeviceStatisticsSyncTest(
      bool metrics_consent_value = true)
      : metrics_consent_value_(metrics_consent_value) {
    syncer::DeviceStatisticsScheduler::SetStartupDelayForTesting(
        base::Seconds(0));
  }

  ~SingleClientDeviceInfoWithDeviceStatisticsSyncTest() override {
    syncer::DeviceStatisticsScheduler::ResetStartupDelayForTesting();
  }

  void SetUpInProcessBrowserTestFixture() override {
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                &SingleClientDeviceInfoWithDeviceStatisticsSyncTest::
                    OnWillCreateBrowserContextServices,
                base::Unretained(this)));
  }

 protected:
  // Note: The HistogramTester must be created before the test body, since
  // otherwise it's a race condition whether the default test profile manages to
  // record the metrics first or not.
  base::HistogramTester histograms_;

 private:
  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    // Note: On Android 10 (API level 29), setting the metrics consent override
    // causes the test setup to time out, see crbug.com/483394870. The tests
    // that rely on this are similarly short-circuited.
#if BUILDFLAG(IS_ANDROID)
    if (base::android::android_info::sdk_int() <
        base::android::android_info::SDK_VERSION_R) {
      return;
    }
#endif  // BUILDFLAG(IS_ANDROID)

    // Note: The `MetricsConsentOverride` must be set *after*
    // `g_browser_process` has been initialized, but *before* the KeyedServices
    // have been created (since SyncService creation kicks off the metrics
    // recording).
    // In PRE_ tests, do *not* set metrics consent, otherwise the following
    // proper test wouldn't record the metrics due to the once-per-day limit.
    metrics_consent_.emplace(metrics_consent_value_ && !content::IsPreTest());
  }

  const bool metrics_consent_value_;
  base::CallbackListSubscription create_services_subscription_;
  std::optional<metrics::test::MetricsConsentOverride> metrics_consent_;
};

INSTANTIATE_TEST_SUITE_P(,
                         SingleClientDeviceInfoWithDeviceStatisticsSyncTest,
                         GetSyncTestModes(),
                         testing::PrintToStringParamName());

class SingleClientDeviceInfoWithDeviceStatisticsWithoutConsentSyncTest
    : public SingleClientDeviceInfoWithDeviceStatisticsSyncTest {
 public:
  SingleClientDeviceInfoWithDeviceStatisticsWithoutConsentSyncTest()
      : SingleClientDeviceInfoWithDeviceStatisticsSyncTest(false) {}
};

INSTANTIATE_TEST_SUITE_P(
    ,
    SingleClientDeviceInfoWithDeviceStatisticsWithoutConsentSyncTest,
    GetSyncTestModes(),
    testing::PrintToStringParamName());

IN_PROC_BROWSER_TEST_P(
    SingleClientDeviceInfoWithDeviceStatisticsWithoutConsentSyncTest,
    ShouldNotRecordDeviceStatisticsMetrics) {
  // Simulate that the primary account has two other devices.
  InjectDeviceInfoEntityToServer(1);
  InjectDeviceInfoEntityToServer(2);

  ASSERT_TRUE(SetupSync());

  // Wait long enough so that the DeviceStatisticsTracker would've started, if
  // it were going to.
  const base::Time wait_start = base::Time::Now();
  const base::TimeDelta wait_time = base::Seconds(1);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return base::Time::Now() - wait_start > wait_time; }));

  histograms_.ExpectTotalCount("Sync.DeviceStatistics.RequestsStartedCount", 0,
                               FROM_HERE);
  histograms_.ExpectTotalCount("Sync.DeviceStatistics.Outcome.Overall2", 0,
                               FROM_HERE);
  histograms_.ExpectTotalCount("Sync.DeviceStatistics.Outcome.Overall3", 0,
                               FROM_HERE);
}

IN_PROC_BROWSER_TEST_P(
    SingleClientDeviceInfoWithDeviceStatisticsSyncTest,
    PRE_ShouldRecordDeviceStatisticsMetricsWithPrimaryAccount) {
  // Simulate that the primary account has two other active devices. Set
  // `last_modified_time` in the future so their activity ranges still overlap
  // the local DeviceInfo entity created during `SetupSync()` (avoiding
  // deduplication as pre-reset local entities).
  const base::Time now = base::Time::Now();
  const int64_t creation_time = syncer::TimeToProtoTime(now);
  const int64_t last_modified_time =
      syncer::TimeToProtoTime(now + base::Hours(1));
  InjectDeviceInfoEntityToServer(1, creation_time, last_modified_time);
  InjectDeviceInfoEntityToServer(2, creation_time, last_modified_time);

  // Sign in, to ensure that during startup of the following test, there is
  // already a primary account.
  ASSERT_TRUE(SetupSync());
}

IN_PROC_BROWSER_TEST_P(SingleClientDeviceInfoWithDeviceStatisticsSyncTest,
                       ShouldRecordDeviceStatisticsMetricsWithPrimaryAccount) {
  // Note: On Android 10 (API level 29), setting the metrics consent override
  // causes the test setup to time out, see crbug.com/483394870, so this test
  // cannot run.
#if BUILDFLAG(IS_ANDROID)
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_R) {
    return;
  }
#endif  // BUILDFLAG(IS_ANDROID)

  ASSERT_TRUE(SetupClients());

  // Wait for the test profile's statistics request to complete. Only check
  // the specific bucket rather than total sample count, since the default
  // profile may also record a sample but with unreliable timing.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histograms_.GetBucketCount(
               "Sync.DeviceStatistics.Outcome.Overall2",
               syncer::DeviceStatisticsTracker::
                   AccountsHaveOtherDevicesSummary::kPrimaryYesNonPrimaryNA) >=
           1;
  }));

  // Note: Since the default profile doesn't have any signed-in accounts, it
  // shouldn't have started any requests, so there should be only one request.
  // On Android, where the default profile is used, this histogram may get
  // recorded before the test body, and thus before the HistogramTester is
  // instantiated.
#if !BUILDFLAG(IS_ANDROID)
  histograms_.ExpectUniqueSample("Sync.DeviceStatistics.RequestsStartedCount",
                                 /*sample=*/1, /*expected_bucket_count=*/1,
                                 FROM_HERE);
#endif  // !BUILDFLAG(IS_ANDROID)

  histograms_.ExpectUniqueSample(
      "Sync.DeviceStatistics.RequestsCompletedSuccess",
      syncer::DeviceStatisticsTracker::RequestsCompletedSuccess::kAllSucceeded,
      /*expected_bucket_count=*/1, FROM_HERE);

  histograms_.ExpectBucketCount(
      "Sync.DeviceStatistics.Outcome.Overall2",
      syncer::DeviceStatisticsTracker::AccountsHaveOtherDevicesSummary::
          kPrimaryYesNonPrimaryNA,
      /*expected_count=*/1, FROM_HERE);
  histograms_.ExpectBucketCount(
      "Sync.DeviceStatistics.Outcome.Overall3",
      syncer::DeviceStatisticsTracker::AccountsHaveOtherDevicesSummary::
          kPrimaryYesNonPrimaryNA,
      /*expected_count=*/1, FROM_HERE);

  histograms_.ExpectUniqueSample(
      "Sync.DeviceStatistics.Outcome.PrimaryAccount.NumberOfAdditionalClients2",
      /*sample=*/2,
      /*expected_bucket_count=*/1, FROM_HERE);
  histograms_.ExpectUniqueSample(
      "Sync.DeviceStatistics.Outcome.PrimaryAccount.NumberOfAdditionalClients3",
      /*sample=*/2,
      /*expected_bucket_count=*/1, FROM_HERE);
}

// On ChromeOS, there is always a primary account, so this test doesn't apply.
#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_P(
    SingleClientDeviceInfoWithDeviceStatisticsSyncTest,
    PRE_ShouldRecordDeviceStatisticsMetricsWithoutPrimaryAccount) {
  // Simulate that the account has two other devices. (Note that the FakeServer
  // doesn't actually know anything about accounts, so it'll return those
  // devices also for the non-primary account that's set up below.)
  InjectDeviceInfoEntityToServer(1);
  InjectDeviceInfoEntityToServer(2);

  // Sign in, to ensure that during startup of the following test, there is
  // already a signed-in (but non-primary) account.
  ASSERT_TRUE(SetupClients());

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(GetProfile(0));
  signin::AccountAvailabilityOptionsBuilder options =
      signin::AccountAvailabilityOptionsBuilder().WithGaiaId(
          GetClient(0)->GetGaiaIdForAccount(SyncTestAccount::kDefaultAccount));
  signin::MakeAccountAvailable(identity_manager,
                               options.Build(GetClient(0)->GetEmailForAccount(
                                   SyncTestAccount::kDefaultAccount)));
  // Signing in on the web sets Gaia cookies. It must outlive the PRE_ test.
  ASSERT_TRUE(content::SetCookie(
      GetProfile(0), GaiaUrls::GetInstance()->secure_google_url(),
      "SAPISID=fake; Secure; Domain=.google.com; Max-Age=86400"));
}

// TODO(crbug.com/483936092): signin::MakeAccountAvailable() (needed by the PRE_
// test) doesn't work on Android.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_ShouldRecordDeviceStatisticsMetricsWithoutPrimaryAccount \
  DISABLED_ShouldRecordDeviceStatisticsMetricsWithoutPrimaryAccount
#else
#define MAYBE_ShouldRecordDeviceStatisticsMetricsWithoutPrimaryAccount \
  ShouldRecordDeviceStatisticsMetricsWithoutPrimaryAccount
#endif
IN_PROC_BROWSER_TEST_P(
    SingleClientDeviceInfoWithDeviceStatisticsSyncTest,
    MAYBE_ShouldRecordDeviceStatisticsMetricsWithoutPrimaryAccount) {
  // Note: On Android 10 (API level 29), setting the metrics consent override
  // causes the test setup to time out, see crbug.com/483394870, so this test
  // cannot run.
#if BUILDFLAG(IS_ANDROID)
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_R) {
    return;
  }
#endif  // BUILDFLAG(IS_ANDROID)

  ASSERT_TRUE(SetupClients());

  // Wait for the test profile's statistics request to complete. Only check
  // the specific bucket rather than total sample count, since the default
  // profile may also record a sample but with unreliable timing.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histograms_.GetBucketCount(
               "Sync.DeviceStatistics.Outcome.Overall2",
               syncer::DeviceStatisticsTracker::
                   AccountsHaveOtherDevicesSummary::kPrimaryNANonPrimaryYes) >=
           1;
  }));

  // Note: Since the default profile doesn't have any signed-in accounts, it
  // shouldn't have started any requests, so there should be only one request.
  // On Android, where the default profile is used, this histogram may get
  // recorded before the test body, and thus before the HistogramTester is
  // instantiated.
#if !BUILDFLAG(IS_ANDROID)
  histograms_.ExpectUniqueSample("Sync.DeviceStatistics.RequestsStartedCount",
                                 /*sample=*/1, /*expected_bucket_count=*/1,
                                 FROM_HERE);
#endif  // !BUILDFLAG(IS_ANDROID)

  histograms_.ExpectUniqueSample(
      "Sync.DeviceStatistics.RequestsCompletedSuccess",
      syncer::DeviceStatisticsTracker::RequestsCompletedSuccess::kAllSucceeded,
      /*expected_bucket_count=*/1, FROM_HERE);

  histograms_.ExpectBucketCount(
      "Sync.DeviceStatistics.Outcome.Overall2",
      syncer::DeviceStatisticsTracker::AccountsHaveOtherDevicesSummary::
          kPrimaryNANonPrimaryYes,
      /*expected_count=*/1, FROM_HERE);
  histograms_.ExpectBucketCount(
      "Sync.DeviceStatistics.Outcome.Overall3",
      syncer::DeviceStatisticsTracker::AccountsHaveOtherDevicesSummary::
          kPrimaryNANonPrimaryYes,
      /*expected_count=*/1, FROM_HERE);

  histograms_.ExpectUniqueSample(
      "Sync.DeviceStatistics.Outcome.NonPrimaryAccount."
      "NumberOfAdditionalClients2",
      /*sample=*/2,
      /*expected_bucket_count=*/1, FROM_HERE);
  histograms_.ExpectUniqueSample(
      "Sync.DeviceStatistics.Outcome.NonPrimaryAccount."
      "NumberOfAdditionalClients3",
      /*sample=*/2,
      /*expected_bucket_count=*/1, FROM_HERE);
}

#endif  // !BUILDFLAG(IS_CHROMEOS)

}  // namespace
