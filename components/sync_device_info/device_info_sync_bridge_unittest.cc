// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_device_info/device_info_sync_bridge.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/notimplemented.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/system/sys_info.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/protobuf_matchers.h"
#include "base/test/simple_test_clock.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/prefs/testing_pref_service.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/time.h"
#include "components/sync/model/data_batch.h"
#include "components/sync/model/data_type_activation_request.h"
#include "components/sync/model/entity_change.h"
#include "components/sync/model/metadata_batch.h"
#include "components/sync/protocol/data_type_state.pb.h"
#include "components/sync/protocol/device_info_specifics.pb.h"
#include "components/sync/protocol/entity_data.h"
#include "components/sync/protocol/entity_metadata.pb.h"
#include "components/sync/protocol/entity_specifics.pb.h"
#include "components/sync/protocol/sync_enums.pb.h"
#include "components/sync/test/data_type_store_test_util.h"
#include "components/sync/test/mock_data_type_local_change_processor.h"
#include "components/sync/test/test_matchers.h"
#include "components/sync_device_info/device_info_prefs.h"
#include "components/sync_device_info/device_info_proto_enum_util.h"
#include "components/sync_device_info/device_info_util.h"
#include "components/sync_device_info/local_device_info_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/ash/components/system/fake_statistics_provider.h"
#endif

namespace syncer {
namespace {

using base::test::EqualsProto;
using sync_pb::DataTypeState;
using sync_pb::DeviceInfoSpecifics;
using sync_pb::EntitySpecifics;
using sync_pb::FeatureSpecificFields;
using testing::_;
using testing::AllOf;
using testing::Contains;
using testing::ElementsAre;
using testing::ExplainMatchResult;
using testing::Field;
using testing::IsEmpty;
using testing::IsNull;
using testing::Matcher;
using testing::Mock;
using testing::NiceMock;
using testing::Not;
using testing::NotNull;
using testing::Pair;
using testing::Pointee;
using testing::Property;
using testing::Return;
using testing::SizeIs;
using testing::UnorderedElementsAre;

using DeviceCountMap = absl::flat_hash_map<DeviceInfo::FormFactor, int>;
using DeviceInfoList = std::vector<std::unique_ptr<DeviceInfo>>;
using StorageKeyList = DataTypeSyncBridge::StorageKeyList;
using RecordList = DataTypeStore::RecordList;
using StartCallback = DataTypeControllerDelegate::StartCallback;
using WriteBatch = DataTypeStore::WriteBatch;

const int kLocalSuffix = 0;

const DeviceInfo::DeviceType kLocalDeviceType = DeviceInfo::DeviceType::kLinux;
const DeviceInfo::OsType kLocalDeviceOS = DeviceInfo::OsType::kLinux;
const DeviceInfo::FormFactor kLocalDeviceFormFactor =
    DeviceInfo::FormFactor::kDesktop;

MobilePromoOnDesktopPromoTypeSet SpecificsToPromoTypes(
    const DeviceInfoSpecifics& specifics) {
  MobilePromoOnDesktopPromoTypeSet types;
  for (const auto& type :
       specifics.feature_fields().desktop_to_ios_promo_receiving_types()) {
    types.Put(static_cast<MobilePromoOnDesktopPromoType>(type));
  }
  return types;
}

MATCHER_P(HasDeviceInfo, expected, "") {
  return arg.device_info().SerializeAsString() == expected.SerializeAsString();
}

MATCHER_P(ModelEqualsSpecifics, expected_specifics, "") {
  if (expected_specifics.has_sharing_fields() !=
      arg.sharing_info().has_value()) {
    return false;
  }

  if (expected_specifics.has_sharing_fields()) {
    auto& expected_fields = expected_specifics.sharing_fields();
    auto& arg_info = *arg.sharing_info();
    if (expected_fields.sender_id_fcm_token_v2() !=
            arg_info.sender_id_target_info.fcm_token ||
        expected_fields.sender_id_p256dh_v2() !=
            arg_info.sender_id_target_info.p256dh ||
        expected_fields.sender_id_auth_secret_v2() !=
            arg_info.sender_id_target_info.auth_secret ||
        expected_fields.chime_representative_target_id() !=
            arg_info.chime_representative_target_id ||
        static_cast<size_t>(expected_fields.enabled_features_size()) !=
            arg_info.enabled_features.size()) {
      return false;
    }

    for (int i = 0; i < expected_fields.enabled_features_size(); ++i) {
      if (!arg_info.enabled_features.count(ToDeviceInfoSharingFeature(
              expected_fields.enabled_features(i)))) {
        return false;
      }
    }
  }

  DataTypeSet expected_data_types = GetDataTypeSetFromSpecificsFieldNumberList(
      expected_specifics.invalidation_fields().interested_data_type_ids());
  if (expected_data_types != arg.interested_data_types()) {
    return false;
  }

  // Note that we ignore the device name here to avoid having to inject the
  // local device's.
  return expected_specifics.cache_guid() == arg.guid() &&
         ToDeviceInfoDeviceType(expected_specifics.device_type()) ==
             arg.device_type() &&
         expected_specifics.sync_user_agent() == arg.sync_user_agent() &&
         expected_specifics.chrome_version() == arg.chrome_version() &&
         expected_specifics.signin_scoped_device_id() ==
             arg.signin_scoped_device_id() &&
         expected_specifics.model() == arg.model_name() &&
         expected_specifics.manufacturer() == arg.manufacturer_name() &&
         ToDeviceInfoSendTabReceivingType(
             expected_specifics.feature_fields()
                 .send_tab_to_self_receiving_type()) ==
             arg.send_tab_to_self_receiving_type() &&
         expected_specifics.feature_fields()
                 .desktop_to_ios_promo_receiving_enabled() ==
             arg.desktop_to_ios_promo_receiving_enabled() &&
         SpecificsToPromoTypes(expected_specifics) ==
             arg.desktop_to_ios_promo_receiving_types() &&
         expected_specifics.invalidation_fields().instance_id_token() ==
             arg.fcm_registration_token() &&
         expected_specifics.feature_fields()
                 .glic_experimental_triggering_state() ==
             ToGlicExperimentalTriggeringStateProto(
                 arg.glic_experimental_triggering_state()) &&
         expected_specifics.feature_fields()
                 .has_glic_experimental_triggering_version() ==
             arg.glic_experimental_triggering_version().has_value() &&
         (!arg.glic_experimental_triggering_version().has_value() ||
          expected_specifics.feature_fields()
                  .glic_experimental_triggering_version() ==
              *arg.glic_experimental_triggering_version()) &&
         base::flat_set<std::string>(
             expected_specifics.feature_fields()
                 .glic_experimental_triggering_capabilities()
                 .begin(),
             expected_specifics.feature_fields()
                 .glic_experimental_triggering_capabilities()
                 .end()) == arg.glic_experimental_triggering_capabilities() &&
         expected_specifics.has_android_os_build_fingerprint_prefix() ==
             arg.android_os_build_fingerprint_prefix().has_value() &&
         (!arg.android_os_build_fingerprint_prefix().has_value() ||
          expected_specifics.android_os_build_fingerprint_prefix() ==
              *arg.android_os_build_fingerprint_prefix()) &&
         expected_specifics.has_server_determined_model_name() ==
             arg.server_determined_model_name().has_value() &&
         (!arg.server_determined_model_name().has_value() ||
          expected_specifics.server_determined_model_name() ==
              *arg.server_determined_model_name()) &&
         expected_specifics.personal_context_fields()
                 .serialized_tink_keyset() ==
             (arg.personal_context_info().has_value()
                  ? std::string(arg.personal_context_info()
                                    ->serialized_tink_keyset.begin(),
                                arg.personal_context_info()
                                    ->serialized_tink_keyset.end())
                  : "") &&
         expected_specifics.personal_context_fields().eligible_for_spii() ==
             (arg.personal_context_info().has_value()
                  ? arg.personal_context_info()->eligible_for_spii
                  : false) &&
         expected_specifics.browser_actuator_fields()
                 .colocation_serialized_tink_keyset() ==
             (arg.browser_actuator_info().has_value()
                  ? std::string(arg.browser_actuator_info()
                                    ->colocation_serialized_tink_keyset.begin(),
                                arg.browser_actuator_info()
                                    ->colocation_serialized_tink_keyset.end())
                  : "");
}

Matcher<std::unique_ptr<EntityData>> HasSpecifics(
    const Matcher<sync_pb::EntitySpecifics>& m) {
  return Pointee(Field(&EntityData::specifics, m));
}

MATCHER_P(HasCacheGuid, cache_guid, "") {
  return arg.guid() == cache_guid;
}

MATCHER(HasLastUpdatedAboutNow, "") {
  const sync_pb::DeviceInfoSpecifics& specifics = arg.device_info();
  const base::Time now = base::Time::Now();
  const base::TimeDelta tolerance = base::Minutes(1);
  const base::Time actual_last_updated =
      ProtoTimeToTime(specifics.last_updated_timestamp());

  if (actual_last_updated < now - tolerance) {
    *result_listener << "which is too far in the past";
    return false;
  }
  if (actual_last_updated > now + tolerance) {
    *result_listener << "which is too far in the future";
    return false;
  }
  return true;
}

MATCHER(HasInstanceIdToken, "") {
  const sync_pb::DeviceInfoSpecifics& specifics = arg.device_info();
  if (specifics.invalidation_fields().instance_id_token().empty()) {
    *result_listener << "which is empty";
    return false;
  }
  return true;
}

MATCHER(HasAnyInterestedDataTypes, "") {
  const sync_pb::DeviceInfoSpecifics& specifics = arg.device_info();
  if (specifics.invalidation_fields().interested_data_type_ids().empty()) {
    *result_listener << "which is empty";
    return false;
  }
  return true;
}

MATCHER_P(HasSendTabToSelfReceivingEnabled, expected_enabled, "") {
  const FeatureSpecificFields& feature_fields =
      arg.device_info().feature_fields();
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

std::string GooglePlayServicesVersionForSuffix(int suffix) {
  return base::StringPrintf("apk version %d", suffix);
}

std::string SigninScopedDeviceIdForSuffix(int suffix) {
  return base::StringPrintf("signin scoped device id %d", suffix);
}

LocalDeviceNameInfo GetLocalDeviceNameInfoBlocking() {
  base::RunLoop run_loop;
  LocalDeviceNameInfo info;
  GetLocalDeviceNameInfo(base::BindLambdaForTesting(
      [&](LocalDeviceNameInfo local_device_name_info) {
        info = std::move(local_device_name_info);
        run_loop.Quit();
      }));
  run_loop.Run();
  return info;
}

std::string ModelForSuffix(int suffix) {
  return base::StringPrintf("model %d", suffix);
}

std::string ManufacturerForSuffix(int suffix) {
  return base::StringPrintf("manufacturer %d", suffix);
}

std::string SharingSenderIdFcmTokenForSuffix(int suffix) {
  return base::StringPrintf("sharing sender-id fcm token %d", suffix);
}

std::string SharingChimeRepresentativeTargetIdForSuffix(int suffix) {
  return base::StringPrintf("chime representative target id %d", suffix);
}

std::string SharingSenderIdP256dhForSuffix(int suffix) {
  return base::StringPrintf("sharing sender-id p256dh %d", suffix);
}

std::string SharingSenderIdAuthSecretForSuffix(int suffix) {
  return base::StringPrintf("sharing sender-id auth secret %d", suffix);
}

sync_pb::SharingSpecificFields::EnabledFeatures SharingEnabledFeaturesForSuffix(
    int suffix) {
  return suffix % 2 ? sync_pb::SharingSpecificFields::REMOTE_COPY
                    : sync_pb::SharingSpecificFields::SMS_FETCHER;
}

std::string SyncInvalidationsInstanceIdTokenForSuffix(int suffix) {
  return base::StringPrintf("instance id token %d", suffix);
}

DataTypeSet SyncInvalidationsInterestedDataTypes() {
  return {BOOKMARKS};
}

DataTypeActivationRequest TestDataTypeActivationRequest(SyncMode sync_mode) {
  DataTypeActivationRequest request;
  request.cache_guid = CacheGuidForSuffix(kLocalSuffix);
  request.sync_mode = sync_mode;
  return request;
}

DeviceInfoSpecifics CreateSpecifics(
    int suffix,
    base::Time last_updated = base::Time::Now()) {
  DeviceInfoSpecifics specifics;
  specifics.set_cache_guid(CacheGuidForSuffix(suffix));
  specifics.set_client_name(ClientNameForSuffix(suffix));
  specifics.set_device_type(ToDeviceTypeProto(kLocalDeviceType));
  specifics.set_sync_user_agent(SyncUserAgentForSuffix(suffix));
  specifics.set_chrome_version(ChromeVersionForSuffix(suffix));
  specifics.set_signin_scoped_device_id(SigninScopedDeviceIdForSuffix(suffix));
  specifics.set_model(ModelForSuffix(suffix));
  specifics.set_manufacturer(ManufacturerForSuffix(suffix));
  specifics.set_full_hardware_class("");
  specifics.set_last_updated_timestamp(TimeToProtoTime(last_updated));
  specifics.mutable_feature_fields()->set_send_tab_to_self_receiving_enabled(
      true);
  specifics.mutable_feature_fields()->set_send_tab_to_self_receiving_type(
      sync_pb::
          SyncEnums_SendTabReceivingType_SEND_TAB_RECEIVING_TYPE_CHROME_OR_UNSPECIFIED);
  specifics.mutable_feature_fields()->set_glic_experimental_triggering_state(
      sync_pb::SyncEnums::READY);
  specifics.mutable_sharing_fields()->set_sender_id_fcm_token_v2(
      SharingSenderIdFcmTokenForSuffix(suffix));
  specifics.mutable_sharing_fields()->set_chime_representative_target_id(
      SharingChimeRepresentativeTargetIdForSuffix(suffix));
  specifics.mutable_sharing_fields()->set_sender_id_p256dh_v2(
      SharingSenderIdP256dhForSuffix(suffix));
  specifics.mutable_sharing_fields()->set_sender_id_auth_secret_v2(
      SharingSenderIdAuthSecretForSuffix(suffix));
  specifics.mutable_sharing_fields()->add_enabled_features(
      SharingEnabledFeaturesForSuffix(suffix));

  specifics.mutable_invalidation_fields()->set_instance_id_token(
      SyncInvalidationsInstanceIdTokenForSuffix(suffix));
  for (const DataType type : SyncInvalidationsInterestedDataTypes()) {
    specifics.mutable_invalidation_fields()->add_interested_data_type_ids(
        GetSpecificsFieldNumberFromDataType(type));
  }

  return specifics;
}

DeviceInfoSpecifics CreateGooglePlayServicesSpecifics(int suffix) {
  DeviceInfoSpecifics specifics;
  specifics.set_cache_guid(CacheGuidForSuffix(suffix));
  specifics.set_client_name(ClientNameForSuffix(suffix));
  specifics.set_device_type(sync_pb::SyncEnums::TYPE_PHONE);
  specifics.set_os_type(sync_pb::SyncEnums::OS_TYPE_ANDROID);
  specifics.set_device_form_factor(
      sync_pb::SyncEnums::DEVICE_FORM_FACTOR_PHONE);
  specifics.mutable_google_play_services_version_info()->set_apk_version_name(
      GooglePlayServicesVersionForSuffix(suffix));
  return specifics;
}

DataTypeState StateWithEncryption(const std::string& encryption_key_name) {
  DataTypeState state;
  state.set_initial_sync_state(
      sync_pb::DataTypeState_InitialSyncState_INITIAL_SYNC_DONE);
  state.set_cache_guid(CacheGuidForSuffix(kLocalSuffix));
  state.set_encryption_key_name(encryption_key_name);
  return state;
}

// Creates an EntityData around a copy of the given specifics.
EntityData SpecificsToEntity(const DeviceInfoSpecifics& specifics) {
  EntityData data;
  *data.specifics.mutable_device_info() = specifics;
  return data;
}

std::string CacheGuidToTag(const std::string& guid) {
  return "DeviceInfo_" + guid;
}

// Helper method to reduce duplicated code between tests. Wraps the given
// specifics objects in an EntityData and EntityChange of type ACTION_ADD, and
// returns an EntityChangeList containing them all. Order is maintained.
EntityChangeList EntityAddList(
    const std::vector<DeviceInfoSpecifics>& specifics_list) {
  EntityChangeList changes;
  for (const auto& specifics : specifics_list) {
    changes.push_back(EntityChange::CreateAdd(specifics.cache_guid(),
                                              SpecificsToEntity(specifics)));
  }
  return changes;
}

std::map<std::string, sync_pb::EntitySpecifics> DataBatchToSpecificsMap(
    std::unique_ptr<DataBatch> batch) {
  std::map<std::string, sync_pb::EntitySpecifics> storage_key_to_specifics;
  while (batch && batch->HasNext()) {
    auto [key, data] = batch->Next();
    storage_key_to_specifics[key] = data->specifics;
  }
  return storage_key_to_specifics;
}

class TestLocalDeviceInfoProvider : public MutableLocalDeviceInfoProvider {
 public:
  TestLocalDeviceInfoProvider() = default;

  TestLocalDeviceInfoProvider(const TestLocalDeviceInfoProvider&) = delete;
  TestLocalDeviceInfoProvider& operator=(const TestLocalDeviceInfoProvider&) =
      delete;

  ~TestLocalDeviceInfoProvider() override = default;

  // MutableLocalDeviceInfoProvider implementation.
  void Initialize(
      const std::string& cache_guid,
      const std::string& session_name,
      const std::string& manufacturer_name,
      const std::string& model_name,
      const std::string& full_hardware_class,
      std::optional<std::string> android_os_build_fingerprint_prefix,
      const DeviceInfo* device_info_restored_from_store) override {
    std::string last_fcm_registration_token;
    DataTypeSet last_interested_data_types;
    DeviceInfo::GlicExperimentalTriggeringState
        glic_experimental_triggering_state =
            DeviceInfo::GlicExperimentalTriggeringState::kUnavailable;
    std::optional<int> glic_experimental_triggering_version = std::nullopt;
    std::optional<std::string> server_determined_model_name;
    if (device_info_restored_from_store) {
      last_fcm_registration_token =
          device_info_restored_from_store->fcm_registration_token();
      last_interested_data_types =
          device_info_restored_from_store->interested_data_types();
      glic_experimental_triggering_state =
          device_info_restored_from_store->glic_experimental_triggering_state();
      glic_experimental_triggering_version =
          device_info_restored_from_store
              ->glic_experimental_triggering_version();
      server_determined_model_name =
          device_info_restored_from_store->server_determined_model_name();
    }

    std::set<DeviceInfo::SharingFeature> sharing_enabled_features{
        ToDeviceInfoSharingFeature(
            SharingEnabledFeaturesForSuffix(kLocalSuffix))};
    local_device_info_ = std::make_unique<DeviceInfo>(
        cache_guid, session_name, ChromeVersionForSuffix(kLocalSuffix),
        sync_user_agent_, kLocalDeviceType, kLocalDeviceOS,
        kLocalDeviceFormFactor, SigninScopedDeviceIdForSuffix(kLocalSuffix),
        manufacturer_name, model_name, server_determined_model_name,
        full_hardware_class, base::Time(), DeviceInfoUtil::GetPulseInterval(),
        /*send_tab_to_self_receiving_type=*/
        DeviceInfo::SendTabReceivingType::kChromeOrUnspecified,
        DeviceInfo::SharingInfo(
            {SharingSenderIdFcmTokenForSuffix(kLocalSuffix),
             SharingSenderIdP256dhForSuffix(kLocalSuffix),
             SharingSenderIdAuthSecretForSuffix(kLocalSuffix)},
            SharingChimeRepresentativeTargetIdForSuffix(kLocalSuffix),
            sharing_enabled_features),
        /*paask_info=*/std::nullopt, last_fcm_registration_token,
        last_interested_data_types,
        /*auto_sign_out_last_signin_timestamp=*/std::nullopt,
        /*desktop_to_ios_promo_receiving_enabled=*/false,
        /*desktop_to_ios_promo_receiving_types=*/
        MobilePromoOnDesktopPromoTypeSet{},
        /*glic_experimental_triggering_state=*/
        glic_experimental_triggering_state,
        /*glic_experimental_triggering_version=*/
        glic_experimental_triggering_version,
        /*glic_experimental_triggering_capabilities=*/
        base::flat_set<std::string>(), android_os_build_fingerprint_prefix,
        personal_context_info_, browser_actuator_info_);
  }

  void Clear() override { local_device_info_.reset(); }

  void UpdateClientName(const std::string& client_name) override {
    ASSERT_TRUE(local_device_info_);
    local_device_info_->set_client_name(client_name);
  }

  void UpdateRecentSignInTime(base::Time time) override {
    ASSERT_TRUE(local_device_info_);
    local_device_info_->set_auto_sign_out_last_signin_timestamp(time);
  }

  version_info::Channel GetChannel() const override {
    return version_info::Channel::UNKNOWN;
  }

  MOCK_METHOD(bool, IsUmaEnabledOnCrOSDevice, (), (const));

  const DeviceInfo* GetLocalDeviceInfo() const override {
    if (local_device_info_) {
      if (fcm_registration_token_) {
        local_device_info_->set_fcm_registration_token(
            *fcm_registration_token_);
      }
      if (interested_data_types_) {
        local_device_info_->set_interested_data_types(*interested_data_types_);
      }
      if (paask_info_) {
        auto copy = *paask_info_;
        local_device_info_->set_paask_info(std::move(copy));
      }
      if (promo_types_) {
        local_device_info_->set_desktop_to_ios_promo_receiving_types(
            *promo_types_);
      }
      if (personal_context_info_) {
        local_device_info_->set_personal_context_info(*personal_context_info_);
      }
      local_device_info_->set_browser_actuator_info(browser_actuator_info_);
    }
    return local_device_info_.get();
  }

  base::CallbackListSubscription RegisterOnInitializedCallback(
      const base::RepeatingClosure& callback) override {
    NOTIMPLEMENTED();
    return {};
  }

  void UpdateFCMRegistrationToken(const std::string& fcm_registration_token) {
    fcm_registration_token_ = fcm_registration_token;
  }

  void UpdateInterestedDataTypes(const DataTypeSet& data_types) {
    interested_data_types_ = data_types;
  }

  void UpdatePhoneAsASecurityKeyInfo(
      const DeviceInfo::PhoneAsASecurityKeyInfo& paask_info) {
    paask_info_ = paask_info;
  }

  void UpdateDesktopToIOSPromoReceivingTypes(
      const MobilePromoOnDesktopPromoTypeSet& promo_types) {
    promo_types_ = promo_types;
  }

  void UpdatePersonalContextInfo(
      const DeviceInfo::PersonalContextInfo& personal_context_info) {
    personal_context_info_ = personal_context_info;
  }

  void UpdateBrowserActuatorInfo(
      std::optional<DeviceInfo::BrowserActuatorInfo> browser_actuator_info) {
    browser_actuator_info_ = std::move(browser_actuator_info);
  }

  void set_sync_user_agent(std::string sync_user_agent) {
    CHECK(!local_device_info_);
    sync_user_agent_ = std::move(sync_user_agent);
  }

 private:
  std::unique_ptr<DeviceInfo> local_device_info_;
  std::string sync_user_agent_ = SyncUserAgentForSuffix(kLocalSuffix);
  std::optional<std::string> fcm_registration_token_;
  std::optional<DataTypeSet> interested_data_types_;
  std::optional<DeviceInfo::PhoneAsASecurityKeyInfo> paask_info_;
  std::optional<MobilePromoOnDesktopPromoTypeSet> promo_types_;
  std::optional<DeviceInfo::PersonalContextInfo> personal_context_info_;
  std::optional<DeviceInfo::BrowserActuatorInfo> browser_actuator_info_;
};  // namespace

class DeviceInfoSyncBridgeTest : public testing::Test,
                                 public DeviceInfoTracker::Observer {
 protected:
  DeviceInfoSyncBridgeTest()
      : store_(DataTypeStoreTestUtil::CreateInMemoryStoreForTest()) {
    DeviceInfoPrefs::RegisterProfilePrefs(pref_service_.registry());

#if BUILDFLAG(IS_CHROMEOS)
    statistics_provider_ =
        std::make_unique<ash::system::ScopedFakeStatisticsProvider>();
#endif

    local_device_name_info_ = GetLocalDeviceNameInfoBlocking();
    // By default, mimic a real processor's behavior for IsTrackingMetadata().
    ON_CALL(mock_processor_, ModelReadyToSync)
        .WillByDefault([this](std::unique_ptr<MetadataBatch> batch) {
          ON_CALL(mock_processor_, IsTrackingMetadata())
              .WillByDefault(Return(
                  batch->GetDataTypeState().initial_sync_state() ==
                  sync_pb::DataTypeState_InitialSyncState_INITIAL_SYNC_DONE));
        });
  }

  ~DeviceInfoSyncBridgeTest() override {
    // Some tests may never initialize the bridge.
    if (bridge_) {
      bridge_->RemoveObserver(this);
    }

    // Force all remaining (store) tasks to execute so we don't leak memory.
    base::RunLoop().RunUntilIdle();
  }

  DeviceInfoSpecifics CreateLocalDeviceSpecifics(
      const base::Time last_updated = base::Time::Now()) {
    DeviceInfoSpecifics specifics = CreateSpecifics(kLocalSuffix, last_updated);
    specifics.set_model(local_device_name_info_.model_name);
    specifics.set_manufacturer(local_device_name_info_.manufacturer_name);
    return specifics;
  }

  void OnDeviceInfoChange() override { change_count_++; }

  // Initialized the bridge based on the current local device and store.
  void InitializeBridge() {
    auto local_device_info_provider =
        std::make_unique<TestLocalDeviceInfoProvider>();
    // Store a pointer to be able to update the local device info fields.
    local_device_info_provider_ = local_device_info_provider.get();
    bridge_ = std::make_unique<DeviceInfoSyncBridge>(
        std::move(local_device_info_provider),
        DataTypeStoreTestUtil::FactoryForForwardingStore(store_.get()),
        mock_processor_.CreateForwardingProcessor(),
        std::make_unique<DeviceInfoPrefs>(&pref_service_, &clock_),
        task_environment_.GetMainThreadTaskRunnerWithPriority(
            base::TaskPriority::BEST_EFFORT));
    bridge_->AddObserver(this);
  }

  // Creates the bridge and runs any outstanding tasks. This will typically
  // cause all initialization callbacks between the sevice and store to fire.
  void InitializeAndPump() {
    InitializeBridge();
    task_environment_.RunUntilIdle();
  }

  void WaitForReadyToSync() {
    ON_CALL(*processor(), IsTrackingMetadata).WillByDefault(Return(true));
    base::RunLoop run_loop;
    EXPECT_CALL(*processor(), ModelReadyToSync).WillOnce([&run_loop]() {
      run_loop.Quit();
    });
    run_loop.Run();
  }

  // Mimics sync being enabled by the user with no remote data. Must be called
  // when the bridge is initialized.
  void EnableSyncAndMergeInitialData(SyncMode sync_mode) {
    DCHECK(bridge_);
    bridge()->OnSyncStarting(TestDataTypeActivationRequest(sync_mode));

    std::unique_ptr<MetadataChangeList> metadata_change_list =
        bridge()->CreateMetadataChangeList();

    metadata_change_list->UpdateDataTypeState(StateWithEncryption(""));
    ON_CALL(*processor(), IsTrackingMetadata()).WillByDefault(Return(true));
    bridge()->MergeFullSyncData(std::move(metadata_change_list),
                                EntityChangeList());
  }

  // Creates the bridge with no prior data on the store, and mimics sync being
  // enabled by the user with no remote data.
  void InitializeAndMergeInitialData(SyncMode sync_mode) {
    InitializeAndPump();
    EnableSyncAndMergeInitialData(sync_mode);
  }

  // Allows access to the store before that will ultimately be used to
  // initialize the bridge.
  DataTypeStore* store() {
    EXPECT_TRUE(store_);
    return store_.get();
  }

  // Get the number of times the bridge notifies observers of changes.
  int change_count() { return change_count_; }

  TestLocalDeviceInfoProvider* local_device() {
    return local_device_info_provider_;
  }

#if BUILDFLAG(IS_CHROMEOS)
  ash::system::ScopedFakeStatisticsProvider* statistics_provider() {
    EXPECT_TRUE(statistics_provider_);
    return statistics_provider_.get();
  }
#endif

  // Allows access to the bridge after InitializeBridge() is called.
  DeviceInfoSyncBridge* bridge() {
    EXPECT_TRUE(bridge_);
    return bridge_.get();
  }

  MockDataTypeLocalChangeProcessor* processor() { return &mock_processor_; }
  // Should only be called after the bridge has been initialized. Will first
  // recover the bridge's store, so another can be initialized later, and then
  // deletes the bridge.
  void PumpAndShutdown() {
    ASSERT_TRUE(bridge_);
    base::RunLoop().RunUntilIdle();
    bridge_->RemoveObserver(this);
  }

  void RestartBridge() {
    PumpAndShutdown();
    InitializeAndPump();
  }

  void ForcePulse() { bridge()->ForcePulseForTest(); }

  void RefreshLocalDeviceInfo() { bridge()->RefreshLocalDeviceInfoIfNeeded(); }

  void CommitToStoreAndWait(std::unique_ptr<WriteBatch> batch) {
    base::RunLoop loop;
    store()->CommitWriteBatch(
        std::move(batch),
        base::BindOnce(
            [](base::RunLoop* loop, const std::optional<ModelError>& result) {
              EXPECT_FALSE(result.has_value()) << result->ToString();
              loop->Quit();
            },
            &loop));
    loop.Run();
  }

  void WriteDataToStore(
      const std::vector<DeviceInfoSpecifics>& specifics_list) {
    std::unique_ptr<WriteBatch> batch = store()->CreateWriteBatch();
    for (auto& specifics : specifics_list) {
      batch->WriteData(specifics.cache_guid(), specifics.SerializeAsString());
    }
    CommitToStoreAndWait(std::move(batch));
  }

  void WriteToStoreWithMetadata(
      const std::vector<DeviceInfoSpecifics>& specifics_list,
      DataTypeState state) {
    std::unique_ptr<WriteBatch> batch = store()->CreateWriteBatch();
    for (auto& specifics : specifics_list) {
      batch->WriteData(specifics.cache_guid(), specifics.SerializeAsString());
    }
    batch->GetMetadataChangeList()->UpdateDataTypeState(state);
    CommitToStoreAndWait(std::move(batch));
  }

  std::map<std::string, DeviceInfoSpecifics> ReadAllFromStore() {
    return DataTypeStoreTestUtil::ReadAllDataAsProtoAndWait<
        DeviceInfoSpecifics>(*store());
  }

  std::map<std::string, sync_pb::EntitySpecifics> GetAllData() {
    std::unique_ptr<DataBatch> batch = bridge_->GetAllDataForDebugging();
    EXPECT_NE(nullptr, batch);
    return DataBatchToSpecificsMap(std::move(batch));
  }

  std::map<std::string, sync_pb::EntitySpecifics> GetDataForCommit(
      const std::vector<std::string>& storage_keys) {
    std::unique_ptr<DataBatch> batch = bridge_->GetDataForCommit(storage_keys);
    EXPECT_NE(nullptr, batch);
    return DataBatchToSpecificsMap(std::move(batch));
  }

  const std::string& local_personalizable_name() const {
    return local_device_name_info_.personalizable_name;
  }

 private:
  base::SimpleTestClock clock_;

  int change_count_ = 0;

  // In memory data type store needs to be able to post tasks.
  base::test::TaskEnvironmentWithMainThreadPriorities task_environment_;

  NiceMock<MockDataTypeLocalChangeProcessor> mock_processor_;

  // Holds the store.
  const std::unique_ptr<DataTypeStore> store_;

  // Stores the local device's name information.
  LocalDeviceNameInfo local_device_name_info_;

  TestingPrefServiceSimple pref_service_;

  // Not initialized immediately (upon test's constructor). This allows each
  // test case to modify the dependencies the bridge will be constructed with.
  std::unique_ptr<DeviceInfoSyncBridge> bridge_;

  raw_ptr<TestLocalDeviceInfoProvider> local_device_info_provider_ = nullptr;

#if BUILDFLAG(IS_CHROMEOS)
  std::unique_ptr<ash::system::ScopedFakeStatisticsProvider>
      statistics_provider_;
#endif
};

TEST_F(DeviceInfoSyncBridgeTest, BeforeSyncEnabled) {
  InitializeBridge();
  EXPECT_THAT(bridge()->GetAllDeviceInfo(), IsEmpty());
  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(bridge()->GetAllDeviceInfo(), IsEmpty());
}

TEST_F(DeviceInfoSyncBridgeTest, GetClientTagNormal) {
  InitializeBridge();
  const std::string guid = "abc";
  EntitySpecifics entity_specifics;
  entity_specifics.mutable_device_info()->set_cache_guid(guid);
  EntityData entity_data;
  entity_data.specifics = entity_specifics;
  EXPECT_EQ(CacheGuidToTag(guid), bridge()->GetClientTag(entity_data));
}

TEST_F(DeviceInfoSyncBridgeTest, GetClientTagEmpty) {
  InitializeBridge();
  EntitySpecifics entity_specifics;
  entity_specifics.mutable_device_info();
  EntityData entity_data;
  entity_data.specifics = entity_specifics;
  EXPECT_EQ(CacheGuidToTag(""), bridge()->GetClientTag(entity_data));
}

TEST_F(DeviceInfoSyncBridgeTest, TestWithLocalDataWithoutMetadata) {
  const DeviceInfoSpecifics specifics = CreateSpecifics(1);
  WriteDataToStore({specifics});
  InitializeAndPump();

  // Local data without sync metadata should be thrown away.
  EXPECT_TRUE(ReadAllFromStore().empty());
  EXPECT_EQ(0u, bridge()->GetAllDeviceInfo().size());
}

TEST_F(DeviceInfoSyncBridgeTest, TestWithLocalMetadata) {
  WriteToStoreWithMetadata(std::vector<DeviceInfoSpecifics>(),
                           StateWithEncryption("ekn"));
  InitializeAndPump();

  // Local metadata without data about the local device is corrupt.
  EXPECT_TRUE(ReadAllFromStore().empty());
  EXPECT_EQ(0u, bridge()->GetAllDeviceInfo().size());
}

TEST_F(DeviceInfoSyncBridgeTest, TestWithLocalDataAndMetadata) {
  const DeviceInfoSpecifics local_specifics = CreateLocalDeviceSpecifics();
  DataTypeState state = StateWithEncryption("ekn");
  WriteToStoreWithMetadata({local_specifics}, state);

  EXPECT_CALL(*processor(), ModelReadyToSync(MetadataBatchContains(
                                HasEncryptionKeyName("ekn"),
                                /*entities=*/_)));
  InitializeAndPump();

  EXPECT_EQ(1u, bridge()->GetAllDeviceInfo().size());
  EXPECT_THAT(*bridge()->GetChromeDeviceInfo(local_specifics.cache_guid()),
              ModelEqualsSpecifics(local_specifics));
  EXPECT_TRUE(bridge()->IsPulseTimerRunningForTest());
}

TEST_F(DeviceInfoSyncBridgeTest, TestWithMultipleLocalDataAndMetadata) {
  const DeviceInfoSpecifics local_specifics = CreateLocalDeviceSpecifics();
  const DeviceInfoSpecifics remote_specifics = CreateSpecifics(1);
  DataTypeState state = StateWithEncryption("ekn");
  WriteToStoreWithMetadata({local_specifics, remote_specifics}, state);

  EXPECT_CALL(*processor(), ModelReadyToSync(MetadataBatchContains(
                                HasEncryptionKeyName("ekn"),
                                /*entities=*/_)));
  InitializeAndPump();

  EXPECT_EQ(2u, bridge()->GetAllDeviceInfo().size());
  EXPECT_THAT(*bridge()->GetChromeDeviceInfo(local_specifics.cache_guid()),
              ModelEqualsSpecifics(local_specifics));
  EXPECT_THAT(*bridge()->GetChromeDeviceInfo(remote_specifics.cache_guid()),
              ModelEqualsSpecifics(remote_specifics));
}

TEST_F(DeviceInfoSyncBridgeTest, GetData) {
  const DeviceInfoSpecifics local_specifics = CreateLocalDeviceSpecifics();
  const DeviceInfoSpecifics specifics1 = CreateSpecifics(1);
  const DeviceInfoSpecifics specifics2 = CreateSpecifics(2);
  const DeviceInfoSpecifics specifics3 = CreateSpecifics(3);
  WriteToStoreWithMetadata(
      {local_specifics, specifics1, specifics2, specifics3},
      StateWithEncryption("ekn"));
  InitializeAndPump();

  EXPECT_THAT(GetDataForCommit({specifics1.cache_guid()}),
              UnorderedElementsAre(
                  Pair(specifics1.cache_guid(), HasDeviceInfo(specifics1))));

  EXPECT_THAT(
      GetDataForCommit({specifics1.cache_guid(), specifics3.cache_guid()}),
      UnorderedElementsAre(
          Pair(specifics1.cache_guid(), HasDeviceInfo(specifics1)),
          Pair(specifics3.cache_guid(), HasDeviceInfo(specifics3))));

  EXPECT_THAT(
      GetDataForCommit({specifics1.cache_guid(), specifics2.cache_guid(),
                        specifics3.cache_guid()}),
      UnorderedElementsAre(
          Pair(specifics1.cache_guid(), HasDeviceInfo(specifics1)),
          Pair(specifics2.cache_guid(), HasDeviceInfo(specifics2)),
          Pair(specifics3.cache_guid(), HasDeviceInfo(specifics3))));
}

TEST_F(DeviceInfoSyncBridgeTest, GetDataMissing) {
  InitializeAndPump();
  EXPECT_THAT(GetDataForCommit({"does_not_exist"}), IsEmpty());
}

TEST_F(DeviceInfoSyncBridgeTest, GetAllData) {
  const DeviceInfoSpecifics local_specifics = CreateLocalDeviceSpecifics();
  const DeviceInfoSpecifics specifics1 = CreateSpecifics(1);
  const DeviceInfoSpecifics specifics2 = CreateSpecifics(2);
  WriteToStoreWithMetadata({local_specifics, specifics1, specifics2},
                           StateWithEncryption("ekn"));
  InitializeAndPump();

  EXPECT_THAT(GetAllData(),
              UnorderedElementsAre(
                  Pair(local_device()->GetLocalDeviceInfo()->guid(), _),
                  Pair(specifics1.cache_guid(), HasDeviceInfo(specifics1)),
                  Pair(specifics2.cache_guid(), HasDeviceInfo(specifics2))));
}

TEST_F(DeviceInfoSyncBridgeTest, LegacyDesktopToIOSPromoReceivingEnabled) {
  InitializeAndMergeInitialData(SyncMode::kFull);

  // If Lens is the only granular type enabled, the legacy boolean should be
  // false, because Lens is not a legacy promo.
  local_device()->UpdateDesktopToIOSPromoReceivingTypes(
      MobilePromoOnDesktopPromoTypeSet{
          MobilePromoOnDesktopPromoType::kLensPromo});
  ForcePulse();
  auto data = GetAllData();
  ASSERT_EQ(1u, data.size());
  EXPECT_FALSE(data.begin()
                   ->second.device_info()
                   .feature_fields()
                   .desktop_to_ios_promo_receiving_enabled());

  // If a legacy type (e.g. Autofill) is enabled, the legacy boolean should be
  // true.
  local_device()->UpdateDesktopToIOSPromoReceivingTypes(
      MobilePromoOnDesktopPromoTypeSet{
          MobilePromoOnDesktopPromoType::kLensPromo,
          MobilePromoOnDesktopPromoType::kAutofillPromo});
  ForcePulse();
  data = GetAllData();
  ASSERT_EQ(1u, data.size());
  EXPECT_TRUE(data.begin()
                  ->second.device_info()
                  .feature_fields()
                  .desktop_to_ios_promo_receiving_enabled());

  // If kAllPromos is enabled, the legacy boolean should be true.
  local_device()->UpdateDesktopToIOSPromoReceivingTypes(
      MobilePromoOnDesktopPromoTypeSet{
          MobilePromoOnDesktopPromoType::kAllPromos});
  ForcePulse();
  data = GetAllData();
  ASSERT_EQ(1u, data.size());
  EXPECT_TRUE(data.begin()
                  ->second.device_info()
                  .feature_fields()
                  .desktop_to_ios_promo_receiving_enabled());
}

TEST_F(DeviceInfoSyncBridgeTest, ApplyIncrementalSyncChangesEmpty) {
  InitializeAndMergeInitialData(SyncMode::kFull);
  ASSERT_EQ(1, change_count());

  auto error = bridge()->ApplyIncrementalSyncChanges(
      bridge()->CreateMetadataChangeList(), EntityChangeList());
  EXPECT_FALSE(error);
  EXPECT_EQ(1, change_count());
}

TEST_F(DeviceInfoSyncBridgeTest, ApplyIncrementalSyncChangesInMemory) {
  InitializeAndMergeInitialData(SyncMode::kFull);
  ASSERT_EQ(1, change_count());

  const DeviceInfoSpecifics specifics = CreateSpecifics(1);
  auto error_on_add = bridge()->ApplyIncrementalSyncChanges(
      bridge()->CreateMetadataChangeList(), EntityAddList({specifics}));

  EXPECT_FALSE(error_on_add);
  const DeviceInfo* info =
      bridge()->GetChromeDeviceInfo(specifics.cache_guid());
  ASSERT_TRUE(info);
  EXPECT_THAT(*info, ModelEqualsSpecifics(specifics));
  EXPECT_EQ(2, change_count());

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(
      EntityChange::CreateDelete(specifics.cache_guid(), syncer::EntityData()));
  auto error_on_delete = bridge()->ApplyIncrementalSyncChanges(
      bridge()->CreateMetadataChangeList(), std::move(entity_change_list));

  EXPECT_FALSE(error_on_delete);
  EXPECT_FALSE(bridge()->GetChromeDeviceInfo(specifics.cache_guid()));
  EXPECT_EQ(3, change_count());
}

TEST_F(DeviceInfoSyncBridgeTest, ApplyIncrementalSyncChangesStore) {
  InitializeAndMergeInitialData(SyncMode::kFull);
  ASSERT_EQ(1, change_count());

  const DeviceInfoSpecifics specifics = CreateSpecifics(1);
  DataTypeState state = StateWithEncryption("ekn");
  std::unique_ptr<MetadataChangeList> metadata_changes =
      bridge()->CreateMetadataChangeList();
  metadata_changes->UpdateDataTypeState(state);

  auto error = bridge()->ApplyIncrementalSyncChanges(
      std::move(metadata_changes), EntityAddList({specifics}));
  EXPECT_FALSE(error);
  EXPECT_EQ(2, change_count());

  EXPECT_CALL(*processor(), ModelReadyToSync(MetadataBatchContains(
                                HasEncryptionKeyName("ekn"),
                                /*entities=*/IsEmpty())));
  RestartBridge();

  const DeviceInfo* info =
      bridge()->GetChromeDeviceInfo(specifics.cache_guid());
  ASSERT_TRUE(info);
  EXPECT_THAT(*info, ModelEqualsSpecifics(specifics));
}

TEST_F(DeviceInfoSyncBridgeTest, ApplyIncrementalSyncChangesWithLocalGuid) {
  InitializeAndMergeInitialData(SyncMode::kFull);
  ASSERT_EQ(1, change_count());

  ASSERT_TRUE(bridge()->GetChromeDeviceInfo(
      local_device()->GetLocalDeviceInfo()->guid()));
  ASSERT_EQ(1, change_count());

  // The bridge should ignore updates using this specifics because its guid will
  // match the local device.
  EXPECT_CALL(*processor(), Put).Times(0);

  const DeviceInfoSpecifics specifics = CreateLocalDeviceSpecifics();
  auto error_on_add = bridge()->ApplyIncrementalSyncChanges(
      bridge()->CreateMetadataChangeList(), EntityAddList({specifics}));
  EXPECT_FALSE(error_on_add);
  EXPECT_EQ(1, change_count());
}

TEST_F(DeviceInfoSyncBridgeTest, ApplyDeleteNonexistent) {
  InitializeAndMergeInitialData(SyncMode::kFull);
  ASSERT_EQ(1, change_count());

  syncer::EntityChangeList entity_change_list;
  entity_change_list.push_back(
      EntityChange::CreateDelete("guid", syncer::EntityData()));
  EXPECT_CALL(*processor(), Delete).Times(0);
  auto error = bridge()->ApplyIncrementalSyncChanges(
      bridge()->CreateMetadataChangeList(), std::move(entity_change_list));
  EXPECT_FALSE(error);
  EXPECT_EQ(1, change_count());
}

TEST_F(DeviceInfoSyncBridgeTest, MergeEmpty) {
  const std::string kLocalGuid = CacheGuidForSuffix(kLocalSuffix);

  InitializeAndPump();

  ASSERT_FALSE(local_device()->GetLocalDeviceInfo());
  ASSERT_FALSE(bridge()->IsPulseTimerRunningForTest());

  EXPECT_CALL(*processor(), Put(kLocalGuid, _, _));
  EXPECT_CALL(*processor(), Delete).Times(0);

  bridge()->OnSyncStarting(TestDataTypeActivationRequest(SyncMode::kFull));
  ON_CALL(*processor(), IsTrackingMetadata()).WillByDefault(Return(true));
  auto error = bridge()->MergeFullSyncData(bridge()->CreateMetadataChangeList(),
                                           EntityChangeList());
  EXPECT_FALSE(error);
  EXPECT_EQ(1, change_count());

  ASSERT_TRUE(local_device()->GetLocalDeviceInfo());
  EXPECT_EQ(kLocalGuid, local_device()->GetLocalDeviceInfo()->guid());
  EXPECT_TRUE(bridge()->IsPulseTimerRunningForTest());
}

TEST_F(DeviceInfoSyncBridgeTest, MergeLocalGuid) {
  const std::string kLocalGuid = CacheGuidForSuffix(kLocalSuffix);

  InitializeAndPump();

  ASSERT_FALSE(local_device()->GetLocalDeviceInfo());

  EXPECT_CALL(*processor(), Put(kLocalGuid, _, _));
  EXPECT_CALL(*processor(), Delete).Times(0);

  bridge()->OnSyncStarting(TestDataTypeActivationRequest(SyncMode::kFull));
  ON_CALL(*processor(), IsTrackingMetadata()).WillByDefault(Return(true));
  auto error = bridge()->MergeFullSyncData(
      bridge()->CreateMetadataChangeList(),
      EntityAddList({CreateLocalDeviceSpecifics()}));

  EXPECT_FALSE(error);
  EXPECT_EQ(1, change_count());

  ASSERT_TRUE(local_device()->GetLocalDeviceInfo());
  EXPECT_EQ(kLocalGuid, local_device()->GetLocalDeviceInfo()->guid());
}

TEST_F(DeviceInfoSyncBridgeTest, CountActiveDevices) {
  InitializeAndMergeInitialData(SyncMode::kFull);
  // Local device.
  EXPECT_EQ(DeviceCountMap({{kLocalDeviceFormFactor, 1}}),
            bridge()->CountActiveDevicesByType());

  // CountActiveDevicesByType() may not behave as expected if there are multiple
  // devices with the same creation and modification time. So we need to ensure
  // different time here.
  ON_CALL(*processor(), GetEntityCreationTime)
      .WillByDefault(Return(base::Time::Now() - base::Minutes(1)));
  ON_CALL(*processor(), GetEntityModificationTime)
      .WillByDefault(Return(base::Time::Now()));

  // Regardless of the time, these following two
  // ApplyIncrementalSyncChanges(...) calls have the same guid as the local
  // device.
  bridge()->ApplyIncrementalSyncChanges(
      bridge()->CreateMetadataChangeList(),
      EntityAddList({CreateLocalDeviceSpecifics()}));
  EXPECT_EQ(DeviceCountMap({{kLocalDeviceFormFactor, 1}}),
            bridge()->CountActiveDevicesByType());

  bridge()->ApplyIncrementalSyncChanges(
      bridge()->CreateMetadataChangeList(),
      EntityAddList({CreateLocalDeviceSpecifics()}));
  EXPECT_EQ(DeviceCountMap({{kLocalDeviceFormFactor, 1}}),
            bridge()->CountActiveDevicesByType());

  // A different guid will actually contribute to the count.
  bridge()->ApplyIncrementalSyncChanges(bridge()->CreateMetadataChangeList(),
                                        EntityAddList({CreateSpecifics(1)}));
  EXPECT_EQ(DeviceCountMap({{kLocalDeviceFormFactor, 2}}),
            bridge()->CountActiveDevicesByType());

  // Now set time to long ago in the past, it should not be active anymore.
  bridge()->ApplyIncrementalSyncChanges(
      bridge()->CreateMetadataChangeList(),
      EntityAddList({CreateSpecifics(1, base::Time::Now() - base::Days(365))}));
  EXPECT_EQ(DeviceCountMap({{kLocalDeviceFormFactor, 1}}),
            bridge()->CountActiveDevicesByType());
}

TEST_F(DeviceInfoSyncBridgeTest, CountActiveDevicesWithOverlappingTime) {
  InitializeAndMergeInitialData(SyncMode::kFull);
  // Local device.
  ASSERT_EQ(DeviceCountMap({{kLocalDeviceFormFactor, 1}}),
            bridge()->CountActiveDevicesByType());

  const DeviceInfoSpecifics specifics1 = CreateSpecifics(1);
  const DeviceInfoSpecifics specifics2 = CreateSpecifics(2);
  const DeviceInfoSpecifics specifics3 = CreateSpecifics(3);

  // Time ranges are overlapping.
  ON_CALL(*processor(), GetEntityCreationTime(specifics1.cache_guid()))
      .WillByDefault(Return(base::Time::UnixEpoch() + base::Minutes(1)));
  ON_CALL(*processor(), GetEntityModificationTime(specifics1.cache_guid()))
      .WillByDefault(Return(base::Time::UnixEpoch() + base::Minutes(3)));
  ON_CALL(*processor(), GetEntityCreationTime(specifics2.cache_guid()))
      .WillByDefault(Return(base::Time::UnixEpoch() + base::Minutes(2)));
  ON_CALL(*processor(), GetEntityModificationTime(specifics2.cache_guid()))
      .WillByDefault(Return(base::Time::UnixEpoch() + base::Minutes(4)));
  ON_CALL(*processor(), GetEntityCreationTime(specifics3.cache_guid()))
      .WillByDefault(Return(base::Time::UnixEpoch() + base::Minutes(2)));
  ON_CALL(*processor(), GetEntityModificationTime(specifics3.cache_guid()))
      .WillByDefault(Return(base::Time::UnixEpoch() + base::Minutes(5)));

  // With two devices, the local device gets ignored because it doesn't overlap.
  bridge()->ApplyIncrementalSyncChanges(
      bridge()->CreateMetadataChangeList(),
      EntityAddList({specifics1, specifics2}));

  ASSERT_EQ(3u, bridge()->GetAllDeviceInfo().size());
  EXPECT_EQ(DeviceCountMap({{kLocalDeviceFormFactor, 2}}),
            bridge()->CountActiveDevicesByType());

  // The third device is also overlapping with the first two (and the local one
  // is still excluded).
  bridge()->ApplyIncrementalSyncChanges(bridge()->CreateMetadataChangeList(),
                                        EntityAddList({specifics3}));

  ASSERT_EQ(4u, bridge()->GetAllDeviceInfo().size());
  EXPECT_EQ(DeviceCountMap({{kLocalDeviceFormFactor, 3}}),
            bridge()->CountActiveDevicesByType());
}

TEST_F(DeviceInfoSyncBridgeTest, CountActiveDevicesWithNonOverlappingTime) {
  InitializeAndMergeInitialData(SyncMode::kFull);
  // Local device.
  ASSERT_EQ(DeviceCountMap({{kLocalDeviceFormFactor, 1}}),
            bridge()->CountActiveDevicesByType());

  const DeviceInfoSpecifics specifics1 = CreateSpecifics(1);
  const DeviceInfoSpecifics specifics2 = CreateSpecifics(2);
  const DeviceInfoSpecifics specifics3 = CreateSpecifics(3);

  // Time ranges are non-overlapping.
  ON_CALL(*processor(), GetEntityCreationTime(specifics1.cache_guid()))
      .WillByDefault(Return(base::Time::UnixEpoch() + base::Minutes(1)));
  ON_CALL(*processor(), GetEntityModificationTime(specifics1.cache_guid()))
      .WillByDefault(Return(base::Time::UnixEpoch() + base::Minutes(2)));
  ON_CALL(*processor(), GetEntityCreationTime(specifics2.cache_guid()))
      .WillByDefault(Return(base::Time::UnixEpoch() + base::Minutes(3)));
  ON_CALL(*processor(), GetEntityModificationTime(specifics2.cache_guid()))
      .WillByDefault(Return(base::Time::UnixEpoch() + base::Minutes(4)));
  ON_CALL(*processor(), GetEntityCreationTime(specifics3.cache_guid()))
      .WillByDefault(Return(base::Time::UnixEpoch() + base::Minutes(5)));
  ON_CALL(*processor(), GetEntityModificationTime(specifics3.cache_guid()))
      .WillByDefault(Return(base::Time::UnixEpoch() + base::Minutes(6)));

  bridge()->ApplyIncrementalSyncChanges(
      bridge()->CreateMetadataChangeList(),
      EntityAddList({specifics1, specifics2, specifics3}));

  ASSERT_EQ(4u, bridge()->GetAllDeviceInfo().size());
  EXPECT_EQ(DeviceCountMap({{kLocalDeviceFormFactor, 1}}),
            bridge()->CountActiveDevicesByType());
}

TEST_F(DeviceInfoSyncBridgeTest,
       CountActiveDevicesWithNonOverlappingTimeAndDistinctType) {
  InitializeAndMergeInitialData(SyncMode::kFull);
  // Local device.
  ASSERT_EQ(DeviceCountMap({{kLocalDeviceFormFactor, 1}}),
            bridge()->CountActiveDevicesByType());

  DeviceInfoSpecifics specifics1 = CreateSpecifics(1);
  DeviceInfoSpecifics specifics2 = CreateSpecifics(2);
  DeviceInfoSpecifics specifics3 = CreateSpecifics(3);
  // We avoid TYPE_LINUX below to prevent collisions with the local device,
  // exposed as Linux by LocalDeviceInfoProviderMock.
  specifics1.set_device_type(sync_pb::SyncEnums_DeviceType_TYPE_PHONE);
  specifics2.set_device_type(sync_pb::SyncEnums_DeviceType_TYPE_CROS);
  specifics3.set_device_type(sync_pb::SyncEnums_DeviceType_TYPE_WIN);

  // Time ranges are non-overlapping.
  ON_CALL(*processor(), GetEntityCreationTime(specifics1.cache_guid()))
      .WillByDefault(Return(base::Time::UnixEpoch() + base::Minutes(1)));
  ON_CALL(*processor(), GetEntityModificationTime(specifics1.cache_guid()))
      .WillByDefault(Return(base::Time::UnixEpoch() + base::Minutes(2)));
  ON_CALL(*processor(), GetEntityCreationTime(specifics2.cache_guid()))
      .WillByDefault(Return(base::Time::UnixEpoch() + base::Minutes(3)));
  ON_CALL(*processor(), GetEntityModificationTime(specifics2.cache_guid()))
      .WillByDefault(Return(base::Time::UnixEpoch() + base::Minutes(4)));
  ON_CALL(*processor(), GetEntityCreationTime(specifics3.cache_guid()))
      .WillByDefault(Return(base::Time::UnixEpoch() + base::Minutes(5)));
  ON_CALL(*processor(), GetEntityModificationTime(specifics3.cache_guid()))
      .WillByDefault(Return(base::Time::UnixEpoch() + base::Minutes(6)));

  bridge()->ApplyIncrementalSyncChanges(
      bridge()->CreateMetadataChangeList(),
      EntityAddList({specifics1, specifics2, specifics3}));

  ASSERT_EQ(4u, bridge()->GetAllDeviceInfo().size());
  EXPECT_EQ(DeviceCountMap({{kLocalDeviceFormFactor, 3},
                            {DeviceInfo::FormFactor::kPhone, 1}}),
            bridge()->CountActiveDevicesByType());
}

TEST_F(DeviceInfoSyncBridgeTest, CountActiveDevicesWithMalformedTimestamps) {
  InitializeAndMergeInitialData(SyncMode::kFull);
  // Local device.
  ASSERT_EQ(DeviceCountMap({{kLocalDeviceFormFactor, 1}}),
            bridge()->CountActiveDevicesByType());

  const DeviceInfoSpecifics specifics1 = CreateSpecifics(1);
  const DeviceInfoSpecifics specifics2 = CreateSpecifics(2);

  // Time ranges are overlapping.
  ON_CALL(*processor(), GetEntityCreationTime(specifics1.cache_guid()))
      .WillByDefault(Return(base::Time::UnixEpoch() + base::Minutes(1)));
  ON_CALL(*processor(), GetEntityModificationTime(specifics1.cache_guid()))
      .WillByDefault(Return(base::Time::UnixEpoch() + base::Minutes(4)));
  ON_CALL(*processor(), GetEntityCreationTime(specifics2.cache_guid()))
      .WillByDefault(Return(base::Time::UnixEpoch() + base::Minutes(3)));
  ON_CALL(*processor(), GetEntityModificationTime(specifics2.cache_guid()))
      .WillByDefault(Return(base::Time::UnixEpoch() + base::Minutes(2)));

  // With two devices, the local device gets ignored because it doesn't overlap.
  bridge()->ApplyIncrementalSyncChanges(
      bridge()->CreateMetadataChangeList(),
      EntityAddList({specifics1, specifics2}));

  ASSERT_EQ(3u, bridge()->GetAllDeviceInfo().size());
  EXPECT_EQ(DeviceCountMap({{kLocalDeviceFormFactor, 1}}),
            bridge()->CountActiveDevicesByType());
}

TEST_F(DeviceInfoSyncBridgeTest,
       ShouldFilterOutNonChromeClientsFromDeviceTracker) {
  InitializeAndMergeInitialData(SyncMode::kFull);
  // Local device.
  EXPECT_EQ(DeviceCountMap({{kLocalDeviceFormFactor, 1}}),
            bridge()->CountActiveDevicesByType());

  // CountActiveDevicesByType() may not behave as expected if there are multiple
  // devices with the same creation and modification time. So we need to ensure
  // different time here.
  ON_CALL(*processor(), GetEntityCreationTime)
      .WillByDefault(Return(base::Time::Now() - base::Minutes(1)));
  ON_CALL(*processor(), GetEntityModificationTime)
      .WillByDefault(Return(base::Time::Now()));

  // A different guid will contribute to the count.
  bridge()->ApplyIncrementalSyncChanges(bridge()->CreateMetadataChangeList(),
                                        EntityAddList({CreateSpecifics(1)}));
  ASSERT_THAT(GetAllData(), SizeIs(2));
  ASSERT_THAT(bridge()->GetAllDeviceInfo(), SizeIs(2));
  ASSERT_EQ(DeviceCountMap({{kLocalDeviceFormFactor, 2}}),
            bridge()->CountActiveDevicesByType());
  ASSERT_THAT(bridge()->GetChromeDeviceInfo(CacheGuidForSuffix(1)), NotNull());

  // If the Chrome version is not present, it should not be exposed as Chrome
  // device.
  sync_pb::DeviceInfoSpecifics specifics2 =
      CreateGooglePlayServicesSpecifics(2);
  bridge()->ApplyIncrementalSyncChanges(bridge()->CreateMetadataChangeList(),
                                        EntityAddList({specifics2}));
  ASSERT_THAT(GetAllData(), SizeIs(3));
  EXPECT_THAT(bridge()->GetAllDeviceInfo(), SizeIs(3));
  EXPECT_THAT(bridge()->GetAllChromeDeviceInfo(), SizeIs(2));
  EXPECT_THAT(bridge()->GetAllChromeDeviceInfo(),
              Not(Contains(Pointee(HasCacheGuid(CacheGuidForSuffix(2))))));
  EXPECT_EQ(DeviceCountMap({{kLocalDeviceFormFactor, 2}}),
            bridge()->CountActiveDevicesByType());
  EXPECT_THAT(bridge()->GetChromeDeviceInfo(CacheGuidForSuffix(2)), IsNull());

  // If only the non-legacy field is present, the device should still be exposed
  // in DeviceInfoTracker.
  sync_pb::DeviceInfoSpecifics specifics3 = CreateSpecifics(3);
  specifics3.clear_chrome_version();
  specifics3.mutable_chrome_version_info()->set_version_number("someversion");
  bridge()->ApplyIncrementalSyncChanges(bridge()->CreateMetadataChangeList(),
                                        EntityAddList({specifics3}));
  ASSERT_THAT(GetAllData(), SizeIs(4));
  EXPECT_THAT(bridge()->GetAllDeviceInfo(), SizeIs(4));
  EXPECT_THAT(bridge()->GetAllChromeDeviceInfo(), SizeIs(3));
  EXPECT_EQ(DeviceCountMap({{kLocalDeviceFormFactor, 3}}),
            bridge()->CountActiveDevicesByType());
  EXPECT_THAT(bridge()->GetChromeDeviceInfo(CacheGuidForSuffix(3)), NotNull());
}

// Tests that local device info is pulsed when requested in full sync mode.
TEST_F(DeviceInfoSyncBridgeTest, SendLocalData) {
  // Ensure |last_updated| is about now, plus or minus a little bit.
  EXPECT_CALL(*processor(), Put(_, HasSpecifics(HasLastUpdatedAboutNow()), _));
  InitializeAndMergeInitialData(SyncMode::kFull);
  EXPECT_EQ(1, change_count());
  Mock::VerifyAndClearExpectations(processor());

  // Ensure |last_updated| is about now, plus or minus a little bit.
  EXPECT_CALL(*processor(), Put(_, HasSpecifics(HasLastUpdatedAboutNow()), _));
  ForcePulse();
  EXPECT_EQ(2, change_count());
}

TEST_F(DeviceInfoSyncBridgeTest, ApplyDisableSyncChanges) {
  InitializeAndMergeInitialData(SyncMode::kFull);
  ASSERT_EQ(1u, bridge()->GetAllDeviceInfo().size());
  ASSERT_EQ(1, change_count());
  ASSERT_FALSE(ReadAllFromStore().empty());
  ASSERT_TRUE(bridge()->IsPulseTimerRunningForTest());

  const DeviceInfoSpecifics specifics = CreateSpecifics(1);
  auto error = bridge()->ApplyIncrementalSyncChanges(
      bridge()->CreateMetadataChangeList(), EntityAddList({specifics}));

  ASSERT_FALSE(error);
  ASSERT_EQ(2u, bridge()->GetAllDeviceInfo().size());
  ASSERT_EQ(2, change_count());

  // Should clear out all local data and notify observers.
  bridge()->ApplyDisableSyncChanges(bridge()->CreateMetadataChangeList());
  EXPECT_EQ(0u, bridge()->GetAllDeviceInfo().size());
  EXPECT_EQ(3, change_count());
  EXPECT_TRUE(ReadAllFromStore().empty());
  EXPECT_FALSE(bridge()->IsPulseTimerRunningForTest());

  // Reloading from storage shouldn't contain remote data.
  RestartBridge();
  EXPECT_EQ(0u, bridge()->GetAllDeviceInfo().size());

  // If sync is re-enabled and the remote data is now empty, we shouldn't
  // contain remote data.
  bridge()->OnSyncStarting(TestDataTypeActivationRequest(SyncMode::kFull));
  ON_CALL(*processor(), IsTrackingMetadata()).WillByDefault(Return(true));
  bridge()->MergeFullSyncData(bridge()->CreateMetadataChangeList(),
                              EntityChangeList());
  // Local device.
  EXPECT_EQ(1u, bridge()->GetAllDeviceInfo().size());
  EXPECT_TRUE(bridge()->IsPulseTimerRunningForTest());
}

TEST_F(DeviceInfoSyncBridgeTest, ExpireOldEntriesUponStartup) {
  InitializeAndMergeInitialData(SyncMode::kFull);
  ASSERT_EQ(1u, bridge()->GetAllDeviceInfo().size());
  ASSERT_EQ(1, change_count());
  ASSERT_FALSE(ReadAllFromStore().empty());

  const DeviceInfoSpecifics specifics_old =
      CreateSpecifics(1, base::Time::Now() - base::Days(57));
  const DeviceInfoSpecifics specifics_fresh =
      CreateSpecifics(1, base::Time::Now() - base::Days(55));
  auto error = bridge()->ApplyIncrementalSyncChanges(
      bridge()->CreateMetadataChangeList(),
      EntityAddList({specifics_old, specifics_fresh}));

  ASSERT_FALSE(error);
  ASSERT_EQ(2u, bridge()->GetAllDeviceInfo().size());
  ASSERT_EQ(2, change_count());

  // Reloading from storage should expire the old remote entity (but keep the
  // fresh one).
  RestartBridge();
  EXPECT_EQ(2u, bridge()->GetAllDeviceInfo().size());
  // Make sure this is well persisted to the DB store.
  EXPECT_THAT(ReadAllFromStore(),
              UnorderedElementsAre(
                  Pair(local_device()->GetLocalDeviceInfo()->guid(), _),
                  Pair(specifics_fresh.cache_guid(), _)));
}

TEST_F(DeviceInfoSyncBridgeTest, RefreshLocalDeviceInfo) {
  // Ensure |last_updated| is about now, plus or minus a little bit.
  EXPECT_CALL(*processor(), Put(_, HasSpecifics(HasLastUpdatedAboutNow()), _));
  InitializeAndMergeInitialData(SyncMode::kFull);
  EXPECT_EQ(1, change_count());
  Mock::VerifyAndClearExpectations(processor());

  // Check that the device is not updated if nothing has been changed.
  RefreshLocalDeviceInfo();
  EXPECT_EQ(1, change_count());

  // Ensure |last_updated| is about now, plus or minus a little bit.
  EXPECT_CALL(*processor(), Put(_, HasSpecifics(HasLastUpdatedAboutNow()), _));
  ASSERT_THAT(local_device()->GetLocalDeviceInfo()->fcm_registration_token(),
              IsEmpty());
  local_device()->UpdateFCMRegistrationToken(
      SyncInvalidationsInstanceIdTokenForSuffix(kLocalSuffix));
  RefreshLocalDeviceInfo();
  EXPECT_EQ(2, change_count());

  // Setting Phone-as-a-security-key fields should trigger an update.
  ASSERT_FALSE(local_device()->GetLocalDeviceInfo()->paask_info().has_value());
  DeviceInfo::PhoneAsASecurityKeyInfo paask_info;
  paask_info.tunnel_server_domain = 123;
  paask_info.contact_id = {1, 2, 3, 4};
  paask_info.secret = {5, 6, 7, 8};
  paask_info.id = 321;
  paask_info.peer_public_key_x962 = {10, 11, 12, 13};
  local_device()->UpdatePhoneAsASecurityKeyInfo(paask_info);

  EXPECT_CALL(*processor(), Put(_, HasSpecifics(HasLastUpdatedAboutNow()), _));
  RefreshLocalDeviceInfo();
  EXPECT_EQ(3, change_count());

  // Rotating the PaaSK key should not trigger an update. These fields depend
  // on the current time and are only updated when an update would be sent
  // anyway.
  paask_info.secret = {9, 10, 11, 12};
  paask_info.id = 322;
  local_device()->UpdatePhoneAsASecurityKeyInfo(paask_info);
  RefreshLocalDeviceInfo();
  EXPECT_EQ(3, change_count());

  // But updating other PaaSK fields does trigger an update.
  paask_info.tunnel_server_domain = 124;
  local_device()->UpdatePhoneAsASecurityKeyInfo(paask_info);
  EXPECT_CALL(*processor(), Put(_, HasSpecifics(HasLastUpdatedAboutNow()), _));
  RefreshLocalDeviceInfo();
  EXPECT_EQ(4, change_count());
}

TEST_F(DeviceInfoSyncBridgeTest, DeviceNameForTransportOnlySyncMode) {
  InitializeAndMergeInitialData(SyncMode::kTransportOnly);
  ASSERT_EQ(1, change_count());
  ASSERT_TRUE(local_device()->GetLocalDeviceInfo());

  EXPECT_EQ(local_personalizable_name(),
            local_device()->GetLocalDeviceInfo()->client_name());
}

TEST_F(DeviceInfoSyncBridgeTest, DeviceNameForFullSyncMode) {
  InitializeAndMergeInitialData(SyncMode::kFull);
  ASSERT_EQ(1, change_count());
  ASSERT_TRUE(local_device()->GetLocalDeviceInfo());

  EXPECT_EQ(local_personalizable_name(),
            local_device()->GetLocalDeviceInfo()->client_name());
}

// Tests local client name when device is initially synced with transport only
// sync mode, but the sync mode is not available after restart since it is not
// persisted.
TEST_F(DeviceInfoSyncBridgeTest,
       DeviceNameForTransportOnlySyncMode_RestartBridge) {
  std::string expected_device_name = local_personalizable_name();
  InitializeAndMergeInitialData(SyncMode::kTransportOnly);

  ASSERT_TRUE(local_device()->GetLocalDeviceInfo());
  ASSERT_EQ(expected_device_name,
            local_device()->GetLocalDeviceInfo()->client_name());

  EXPECT_CALL(*processor(),
              Put(local_device()->GetLocalDeviceInfo()->guid(), _, _))
      .Times(0);
  RestartBridge();
  ASSERT_TRUE(local_device()->GetLocalDeviceInfo());
  EXPECT_EQ(expected_device_name,
            local_device()->GetLocalDeviceInfo()->client_name());
}

// Tests local client name when device is initially synced with full sync mode,
// but the sync mode is not available after restart since it is not persisted.
TEST_F(DeviceInfoSyncBridgeTest, DeviceNameForFullSyncMode_RestartBridge) {
  std::string expected_device_name = local_personalizable_name();
  InitializeAndMergeInitialData(SyncMode::kFull);

  ASSERT_TRUE(local_device()->GetLocalDeviceInfo());
  ASSERT_EQ(expected_device_name,
            local_device()->GetLocalDeviceInfo()->client_name());

  EXPECT_CALL(*processor(),
              Put(local_device()->GetLocalDeviceInfo()->guid(), _, _))
      .Times(0);
  RestartBridge();
  ASSERT_TRUE(local_device()->GetLocalDeviceInfo());
  EXPECT_EQ(expected_device_name,
            local_device()->GetLocalDeviceInfo()->client_name());
}

TEST_F(DeviceInfoSyncBridgeTest, ShouldSendInvalidationFields) {
  EXPECT_CALL(*processor(),
              Put(_,
                  HasSpecifics(
                      AllOf(HasInstanceIdToken(), HasAnyInterestedDataTypes())),
                  _));
  InitializeAndPump();
  local_device()->UpdateFCMRegistrationToken(
      SyncInvalidationsInstanceIdTokenForSuffix(kLocalSuffix));
  local_device()->UpdateInterestedDataTypes(
      SyncInvalidationsInterestedDataTypes());
  EnableSyncAndMergeInitialData(SyncMode::kFull);
}

TEST_F(DeviceInfoSyncBridgeTest,
       ShouldNotifyWhenAdditionalInterestedDataTypesSynced) {
  InitializeAndPump();
  local_device()->UpdateInterestedDataTypes({syncer::BOOKMARKS});
  EnableSyncAndMergeInitialData(SyncMode::kFull);

  base::MockRepeatingCallback<void(const DataTypeSet&)> callback;
  bridge()->SetCommittedAdditionalInterestedDataTypesCallback(callback.Get());
  local_device()->UpdateInterestedDataTypes(
      {syncer::BOOKMARKS, syncer::SESSIONS});

  bridge()->RefreshLocalDeviceInfoIfNeeded();

  const std::string guid = local_device()->GetLocalDeviceInfo()->guid();
  EXPECT_CALL(*processor(), IsEntityUnsynced(guid)).WillOnce(Return(false));

  EXPECT_CALL(callback, Run(DataTypeSet({syncer::SESSIONS})));
  bridge()->ApplyIncrementalSyncChanges(bridge()->CreateMetadataChangeList(),
                                        EntityChangeList());
}

TEST_F(DeviceInfoSyncBridgeTest,
       ShouldNotNotifyWithoutAdditionalInterestedDataTypes) {
  InitializeAndPump();
  local_device()->UpdateInterestedDataTypes(
      {syncer::BOOKMARKS, syncer::SESSIONS});
  EnableSyncAndMergeInitialData(SyncMode::kFull);

  base::MockRepeatingCallback<void(const DataTypeSet&)> callback;
  bridge()->SetCommittedAdditionalInterestedDataTypesCallback(callback.Get());
  local_device()->UpdateInterestedDataTypes({syncer::BOOKMARKS});

  bridge()->RefreshLocalDeviceInfoIfNeeded();

  std::string guid = local_device()->GetLocalDeviceInfo()->guid();
  EXPECT_CALL(*processor(), IsEntityUnsynced(guid)).WillOnce(Return(false));
  EXPECT_CALL(callback, Run).Times(0);
  bridge()->ApplyIncrementalSyncChanges(bridge()->CreateMetadataChangeList(),
                                        EntityChangeList());
}

// This test mimics the case when OnSyncStarting is called before the metadata
// is loaded from the storage.
TEST_F(DeviceInfoSyncBridgeTest,
       ShouldCleanUpMetadataOnInvalidCacheGuidAfterReadMetadata) {
  const std::string kInvalidCacheGuid = "invalid_cache_guid";

  DeviceInfoSpecifics specifics = CreateLocalDeviceSpecifics();
  specifics.set_cache_guid(kInvalidCacheGuid);

  DataTypeState data_type_state = StateWithEncryption("ekn");
  data_type_state.set_cache_guid(kInvalidCacheGuid);

  WriteToStoreWithMetadata({specifics}, data_type_state);

  InitializeBridge();
  ASSERT_FALSE(
      bridge()->IsRecentLocalCacheGuid(CacheGuidForSuffix(kLocalSuffix)));
  ASSERT_FALSE(bridge()->IsRecentLocalCacheGuid(kInvalidCacheGuid));

  EXPECT_CALL(*processor(), IsTrackingMetadata).WillRepeatedly(Return(false));
  bridge()->OnSyncStarting(TestDataTypeActivationRequest(SyncMode::kFull));

  EXPECT_TRUE(
      bridge()->IsRecentLocalCacheGuid(CacheGuidForSuffix(kLocalSuffix)));
  EXPECT_FALSE(bridge()->IsRecentLocalCacheGuid(kInvalidCacheGuid));
  EXPECT_THAT(bridge()->GetLocalDeviceInfoProvider()->GetLocalDeviceInfo(),
              IsNull());

  base::RunLoop run_loop;
  EXPECT_CALL(*processor(), ModelReadyToSync)
      .WillOnce([this, &run_loop](std::unique_ptr<MetadataBatch> batch) {
        // Mimic CTBMTP behaviour on invalid cache GUID.
        std::unique_ptr<MetadataChangeList> change_list =
            bridge()->CreateMetadataChangeList();
        change_list->ClearMetadata(CacheGuidForSuffix(kLocalSuffix));
        change_list->ClearDataTypeState();
        bridge()->ApplyDisableSyncChanges(std::move(change_list));

        bridge()->OnSyncStarting(
            TestDataTypeActivationRequest(SyncMode::kFull));

        run_loop.Quit();
      });
  run_loop.Run();

  EXPECT_TRUE(
      bridge()->IsRecentLocalCacheGuid(CacheGuidForSuffix(kLocalSuffix)));
  EXPECT_FALSE(bridge()->IsRecentLocalCacheGuid(kInvalidCacheGuid));
  EXPECT_THAT(bridge()->GetLocalDeviceInfoProvider()->GetLocalDeviceInfo(),
              IsNull());
}

// This test mimics the opposite case when OnSyncStarting is called after the
// metadata is loaded from the storage.
TEST_F(DeviceInfoSyncBridgeTest,
       ShouldCleanUpMetadataOnInvalidCacheGuidAfterSyncStarting) {
  const std::string kInvalidCacheGuid = "invalid_cache_guid";

  DeviceInfoSpecifics specifics = CreateLocalDeviceSpecifics();
  specifics.set_cache_guid(kInvalidCacheGuid);

  DataTypeState data_type_state = StateWithEncryption("ekn");
  data_type_state.set_cache_guid(kInvalidCacheGuid);

  WriteToStoreWithMetadata({specifics}, data_type_state);
  InitializeBridge();
  ASSERT_FALSE(
      bridge()->IsRecentLocalCacheGuid(CacheGuidForSuffix(kLocalSuffix)));
  ASSERT_FALSE(bridge()->IsRecentLocalCacheGuid(kInvalidCacheGuid));

  // Wait until the metadata is loaded.
  base::RunLoop run_loop;
  EXPECT_CALL(*processor(), IsTrackingMetadata).WillOnce(Return(true));
  EXPECT_CALL(*processor(), ModelReadyToSync)
      .WillOnce([&run_loop](std::unique_ptr<MetadataBatch> batch) {
        run_loop.Quit();
      });
  run_loop.Run();

  EXPECT_FALSE(
      bridge()->IsRecentLocalCacheGuid(CacheGuidForSuffix(kLocalSuffix)));
  EXPECT_TRUE(bridge()->IsRecentLocalCacheGuid(kInvalidCacheGuid));
  EXPECT_THAT(bridge()->GetLocalDeviceInfoProvider()->GetLocalDeviceInfo(),
              NotNull());

  // Mimic CTBMTP behaviour on invalid cache GUID.
  EXPECT_CALL(*processor(), IsTrackingMetadata).WillRepeatedly(Return(false));
  bridge()->OnSyncStarting(TestDataTypeActivationRequest(SyncMode::kFull));

  std::unique_ptr<MetadataChangeList> change_list =
      bridge()->CreateMetadataChangeList();
  change_list->ClearMetadata(CacheGuidForSuffix(kLocalSuffix));
  change_list->ClearDataTypeState();
  bridge()->ApplyDisableSyncChanges(std::move(change_list));

  bridge()->OnSyncStarting(TestDataTypeActivationRequest(SyncMode::kFull));

  // Check that the cache GUID is in recent devices.
  EXPECT_TRUE(
      bridge()->IsRecentLocalCacheGuid(CacheGuidForSuffix(kLocalSuffix)));
  EXPECT_THAT(bridge()->GetLocalDeviceInfoProvider()->GetLocalDeviceInfo(),
              IsNull());
}

TEST_F(DeviceInfoSyncBridgeTest, ShouldInvokeCallbackOnReadAllMetadata) {
  const DeviceInfoSpecifics specifics = CreateLocalDeviceSpecifics();
  const DataTypeState data_type_state = StateWithEncryption("ekn");
  WriteToStoreWithMetadata({specifics}, data_type_state);

  InitializeBridge();
  // Wait until the metadata is loaded.
  base::RunLoop run_loop;
  EXPECT_CALL(*processor(), IsTrackingMetadata).WillOnce(Return(true));
  EXPECT_CALL(*processor(), ModelReadyToSync)
      .WillOnce([&run_loop](std::unique_ptr<MetadataBatch> batch) {
        run_loop.Quit();
      });
  run_loop.Run();

  // Check that the bridge won't call SendLocalData() during initial merge.
  EXPECT_CALL(*processor(), Put).Times(0);

  // Check that the bridge has notified observers even if the local data hasn't
  // been changed.
  EXPECT_EQ(1, change_count());
}

TEST_F(DeviceInfoSyncBridgeTest, ShouldRemoveDeviceInfoOnTombstone) {
  InitializeAndMergeInitialData(SyncMode::kFull);
  const DeviceInfoSpecifics specifics = CreateSpecifics(1);
  std::optional<ModelError> error = bridge()->ApplyIncrementalSyncChanges(
      bridge()->CreateMetadataChangeList(), EntityAddList({specifics}));
  ASSERT_FALSE(error);
  ASSERT_EQ(2u, bridge()->GetAllDeviceInfo().size());

  EntityChangeList changes;
  changes.push_back(
      EntityChange::CreateDelete(specifics.cache_guid(), syncer::EntityData()));
  error = bridge()->ApplyIncrementalSyncChanges(
      bridge()->CreateMetadataChangeList(), std::move(changes));
  ASSERT_FALSE(error);

  EXPECT_EQ(1u, bridge()->GetAllDeviceInfo().size());
  EXPECT_NE(bridge()->GetAllDeviceInfo().front()->guid(),
            specifics.cache_guid());
}

TEST_F(DeviceInfoSyncBridgeTest,
       ShouldReuploadOnceAfterLocalDeviceInfoTombstone) {
  InitializeAndMergeInitialData(SyncMode::kFull);
  ASSERT_EQ(1u, bridge()->GetAllDeviceInfo().size());

  EntityChangeList changes;
  changes.push_back(EntityChange::CreateDelete(CacheGuidForSuffix(kLocalSuffix),
                                               syncer::EntityData()));

  // An incoming deletion for the local device info should result in a reupload.
  // The reupload should only be triggered once, to prevent any possible
  // ping-pong between devices.
  EXPECT_CALL(*processor(), Put(CacheGuidForSuffix(kLocalSuffix), _, _));
  std::optional<ModelError> error = bridge()->ApplyIncrementalSyncChanges(
      bridge()->CreateMetadataChangeList(), std::move(changes));
  ASSERT_FALSE(error);

  // The local device info should still exist.
  EXPECT_EQ(1u, bridge()->GetAllDeviceInfo().size());

  changes.clear();
  changes.push_back(EntityChange::CreateDelete(CacheGuidForSuffix(kLocalSuffix),
                                               syncer::EntityData()));
  error = bridge()->ApplyIncrementalSyncChanges(
      bridge()->CreateMetadataChangeList(), std::move(changes));
  ASSERT_FALSE(error);

  EXPECT_EQ(1u, bridge()->GetAllDeviceInfo().size());
}

TEST_F(DeviceInfoSyncBridgeTest, ShouldForceLocalDeviceInfoUpload) {
  const DeviceInfoSpecifics specifics = CreateLocalDeviceSpecifics();
  const DataTypeState data_type_state = StateWithEncryption("ekn");
  WriteToStoreWithMetadata({specifics}, data_type_state);

  InitializeBridge();

  bridge()->ForcePulseForTest();

  // Check that the bridge calls SendLocalData() during initialization.
  EXPECT_CALL(*processor(), Put);

  WaitForReadyToSync();
}

TEST_F(DeviceInfoSyncBridgeTest, ShouldNotUploadRecentLocalDeviceUponStartup) {
  const DeviceInfoSpecifics specifics = CreateLocalDeviceSpecifics();
  const DataTypeState data_type_state = StateWithEncryption("ekn");
  WriteToStoreWithMetadata({specifics}, data_type_state);

  InitializeBridge();

  // Check that the bridge doesn't call SendLocalData() during initialization
  // (because the local device info has recent last update time).
  EXPECT_CALL(*processor(), Put).Times(0);

  WaitForReadyToSync();
}

TEST_F(DeviceInfoSyncBridgeTest, ShouldUploadOutdatedLocalDeviceInfo) {
  // Create an outdated local device info which should be reuploaded during
  // initialization.
  const DeviceInfoSpecifics specifics =
      CreateLocalDeviceSpecifics(base::Time::Now() - base::Days(10));
  const DataTypeState data_type_state = StateWithEncryption("ekn");
  WriteToStoreWithMetadata({specifics}, data_type_state);

  InitializeBridge();

  // Check that the bridge calls SendLocalData() during initialization.
  EXPECT_CALL(*processor(), Put);

  WaitForReadyToSync();
}

TEST_F(DeviceInfoSyncBridgeTest, ShouldDeriveOsFromDeviceType) {
  const DeviceInfoSpecifics local_specifics = CreateLocalDeviceSpecifics();
  WriteToStoreWithMetadata({local_specifics}, StateWithEncryption("ekn"));
  InitializeAndPump();

  // Test LINUX desktop device info.
  EXPECT_EQ(
      bridge()->GetChromeDeviceInfo(local_specifics.cache_guid())->os_type(),
      kLocalDeviceOS);
  EXPECT_THAT(bridge()
                  ->GetChromeDeviceInfo(local_specifics.cache_guid())
                  ->form_factor(),
              kLocalDeviceFormFactor);

  // Test Android phone device info.
  {
    DeviceInfoSpecifics remote_specifics = CreateSpecifics(1);
    remote_specifics.set_device_type(sync_pb::SyncEnums_DeviceType_TYPE_PHONE);
    bridge()->ApplyIncrementalSyncChanges(bridge()->CreateMetadataChangeList(),
                                          EntityAddList({remote_specifics}));
    EXPECT_THAT(
        bridge()->GetChromeDeviceInfo(remote_specifics.cache_guid())->os_type(),
        DeviceInfo::OsType::kAndroid);
    EXPECT_THAT(bridge()
                    ->GetChromeDeviceInfo(remote_specifics.cache_guid())
                    ->form_factor(),
                DeviceInfo::FormFactor::kPhone);
  }

  // Test IOS phone device info specifying the manufacturer.
  {
    DeviceInfoSpecifics remote_specifics = CreateSpecifics(1);
    remote_specifics.set_manufacturer("Apple Inc.");
    remote_specifics.set_device_type(sync_pb::SyncEnums_DeviceType_TYPE_PHONE);
    bridge()->ApplyIncrementalSyncChanges(bridge()->CreateMetadataChangeList(),
                                          EntityAddList({remote_specifics}));
    EXPECT_THAT(
        bridge()->GetChromeDeviceInfo(remote_specifics.cache_guid())->os_type(),
        DeviceInfo::OsType::kIOS);
    EXPECT_THAT(bridge()
                    ->GetChromeDeviceInfo(remote_specifics.cache_guid())
                    ->form_factor(),
                DeviceInfo::FormFactor::kPhone);
  }
}

// Tests that local device info is pulsed when requested in transport-only mode.
TEST_F(DeviceInfoSyncBridgeTest, SendLocalDataTransportOnly) {
  // Ensure `last_updated` is about now, plus or minus a little bit.
  EXPECT_CALL(*processor(), Put(_, HasSpecifics(HasLastUpdatedAboutNow()), _));
  InitializeAndMergeInitialData(SyncMode::kTransportOnly);
  EXPECT_EQ(1, change_count());
  Mock::VerifyAndClearExpectations(processor());

  // Ensure `last_updated` is about now, plus or minus a little bit.
  EXPECT_CALL(*processor(), Put(_, HasSpecifics(HasLastUpdatedAboutNow()), _));
  ForcePulse();
  EXPECT_EQ(2, change_count());
}

// Tests that on Android, the local device's build fingerprint prefix is derived
// and persisted to `DeviceInfoSpecifics`, whereas on other platforms it remains
// unset.
TEST_F(DeviceInfoSyncBridgeTest, ShouldDeriveAndroidBuildFingerprintPrefix) {
  InitializeAndMergeInitialData(SyncMode::kFull);

  const DeviceInfo* local_device_info =
      bridge()->GetLocalDeviceInfoProvider()->GetLocalDeviceInfo();
  ASSERT_TRUE(local_device_info);
#if BUILDFLAG(IS_ANDROID)
  std::string real_fingerprint = base::SysInfo::GetAndroidBuildFingerprint();
  std::string expected_prefix =
      DeriveAndroidBuildFingerprintPrefixForTesting(real_fingerprint);
  EXPECT_EQ(local_device_info->android_os_build_fingerprint_prefix(),
            expected_prefix);
  EXPECT_EQ(ReadAllFromStore()[local_device_info->guid()]
                .android_os_build_fingerprint_prefix(),
            expected_prefix);
#else
  EXPECT_EQ(local_device_info->android_os_build_fingerprint_prefix(),
            std::nullopt);
  EXPECT_FALSE(ReadAllFromStore()[local_device_info->guid()]
                   .has_android_os_build_fingerprint_prefix());
#endif
}

TEST(DeriveAndroidBuildFingerprintPrefixTest,
     DeriveAndroidBuildFingerprintPrefix) {
  EXPECT_EQ(DeriveAndroidBuildFingerprintPrefixForTesting(
                "google/redfin/redfin:11/RQ3A.210805.001.A1/7478541:user/"
                "release-keys"),
            "google/redfin/redfin");
  EXPECT_EQ(
      DeriveAndroidBuildFingerprintPrefixForTesting("google/redfin/redfin"),
      "google/redfin/redfin");
  EXPECT_EQ(DeriveAndroidBuildFingerprintPrefixForTesting(""), "");
}

TEST_F(DeviceInfoSyncBridgeTest,
       ApplyIncrementalSyncChangesWithServerDeterminedModelName) {
  InitializeAndMergeInitialData(SyncMode::kFull);

  const std::string kServerDeterminedModelName = "Server Determined Model Name";
  DeviceInfoSpecifics specifics = CreateSpecifics(1);
  specifics.set_server_determined_model_name(kServerDeterminedModelName);

  auto error_on_add = bridge()->ApplyIncrementalSyncChanges(
      bridge()->CreateMetadataChangeList(), EntityAddList({specifics}));

  EXPECT_FALSE(error_on_add);
  const DeviceInfo* info =
      bridge()->GetChromeDeviceInfo(specifics.cache_guid());
  ASSERT_TRUE(info);
  EXPECT_THAT(*info, ModelEqualsSpecifics(specifics));
  EXPECT_EQ(kServerDeterminedModelName,
            info->server_determined_model_name().value_or(""));
}

TEST_F(DeviceInfoSyncBridgeTest,
       ApplyIncrementalSyncChangesWithPersonalContextFields) {
  InitializeAndMergeInitialData(SyncMode::kFull);

  DeviceInfoSpecifics specifics = CreateSpecifics(1);
  const std::vector<uint8_t> kSerializedKeyset = {1, 2, 3, 4, 5};
  specifics.mutable_personal_context_fields()->set_serialized_tink_keyset(
      kSerializedKeyset.data(), kSerializedKeyset.size());
  specifics.mutable_personal_context_fields()->set_eligible_for_spii(true);

  std::optional<ModelError> error_on_add =
      bridge()->ApplyIncrementalSyncChanges(
          bridge()->CreateMetadataChangeList(), EntityAddList({specifics}));

  ASSERT_FALSE(error_on_add);
  const DeviceInfo* info =
      bridge()->GetChromeDeviceInfo(specifics.cache_guid());
  ASSERT_TRUE(info);
  EXPECT_THAT(*info, ModelEqualsSpecifics(specifics));
  ASSERT_TRUE(info->personal_context_info().has_value());
  EXPECT_EQ(info->personal_context_info()->serialized_tink_keyset,
            kSerializedKeyset);
  EXPECT_TRUE(info->personal_context_info()->eligible_for_spii);
}

TEST_F(DeviceInfoSyncBridgeTest, CommitLocalPersonalContextInfo) {
  const std::string kLocalGuid = CacheGuidForSuffix(kLocalSuffix);
  const std::vector<uint8_t> kSerializedKeyset = {1, 2, 3, 4, 5};

  InitializeAndPump();
  local_device()->UpdatePersonalContextInfo(DeviceInfo::PersonalContextInfo{
      .serialized_tink_keyset = kSerializedKeyset, .eligible_for_spii = true});

  EXPECT_CALL(
      *processor(),
      Put(kLocalGuid,
          HasSpecifics(Property(
              &sync_pb::EntitySpecifics::device_info,
              Property(&DeviceInfoSpecifics::personal_context_fields,
                       AllOf(Property(&sync_pb::PersonalContextSpecificFields::
                                          serialized_tink_keyset,
                                      std::string(kSerializedKeyset.begin(),
                                                  kSerializedKeyset.end())),
                             Property(&sync_pb::PersonalContextSpecificFields::
                                          eligible_for_spii,
                                      true))))),
          _));

  EnableSyncAndMergeInitialData(SyncMode::kFull);

  ASSERT_TRUE(local_device()->GetLocalDeviceInfo());
  EXPECT_EQ(local_device()->GetLocalDeviceInfo()->guid(), kLocalGuid);
  ASSERT_TRUE(
      local_device()->GetLocalDeviceInfo()->personal_context_info().has_value());
  EXPECT_EQ(local_device()
                ->GetLocalDeviceInfo()
                ->personal_context_info()
                ->serialized_tink_keyset,
            kSerializedKeyset);
  EXPECT_TRUE(local_device()
                  ->GetLocalDeviceInfo()
                  ->personal_context_info()
                  ->eligible_for_spii);
}

TEST_F(DeviceInfoSyncBridgeTest, GetDataForCommitWithPersonalContextFields) {
  const DeviceInfoSpecifics local_specifics = CreateLocalDeviceSpecifics();
  const std::vector<uint8_t> kSerializedKeyset = {1, 2, 3, 4, 5};
  DeviceInfoSpecifics specifics = CreateSpecifics(1);
  specifics.mutable_personal_context_fields()->set_serialized_tink_keyset(
      kSerializedKeyset.data(), kSerializedKeyset.size());

  WriteToStoreWithMetadata({local_specifics, specifics},
                           StateWithEncryption("ekn"));
  InitializeAndPump();

  EXPECT_THAT(GetDataForCommit({specifics.cache_guid()}),
              UnorderedElementsAre(
                  Pair(specifics.cache_guid(), HasDeviceInfo(specifics))));
}

TEST_F(DeviceInfoSyncBridgeTest,
       ApplyIncrementalSyncChangesWithBrowserActuatorFields) {
  InitializeAndMergeInitialData(SyncMode::kFull);

  DeviceInfoSpecifics specifics = CreateSpecifics(1);
  const std::vector<uint8_t> kPublicKey = {4, 1, 2, 3, 4, 5};
  specifics.mutable_browser_actuator_fields()
      ->set_colocation_serialized_tink_keyset(kPublicKey.data(),
                                              kPublicKey.size());

  std::optional<ModelError> error_on_add =
      bridge()->ApplyIncrementalSyncChanges(
          bridge()->CreateMetadataChangeList(), EntityAddList({specifics}));

  ASSERT_FALSE(error_on_add);
  const DeviceInfo* info =
      bridge()->GetChromeDeviceInfo(specifics.cache_guid());
  ASSERT_TRUE(info);
  EXPECT_THAT(*info, ModelEqualsSpecifics(specifics));
  ASSERT_TRUE(info->browser_actuator_info().has_value());
  EXPECT_EQ(info->browser_actuator_info()->colocation_serialized_tink_keyset,
            kPublicKey);
}

TEST_F(DeviceInfoSyncBridgeTest,
       ApplyIncrementalSyncChangesWithEmptyBrowserActuatorKeyset) {
  InitializeAndMergeInitialData(SyncMode::kFull);

  DeviceInfoSpecifics specifics = CreateSpecifics(1);
  specifics.mutable_browser_actuator_fields()
      ->set_colocation_serialized_tink_keyset("");
  ASSERT_TRUE(specifics.browser_actuator_fields()
                  .has_colocation_serialized_tink_keyset());

  std::optional<ModelError> error_on_add =
      bridge()->ApplyIncrementalSyncChanges(
          bridge()->CreateMetadataChangeList(), EntityAddList({specifics}));

  ASSERT_FALSE(error_on_add);
  const DeviceInfo* info =
      bridge()->GetChromeDeviceInfo(specifics.cache_guid());
  ASSERT_TRUE(info);
  EXPECT_FALSE(info->browser_actuator_info().has_value());
}

TEST_F(DeviceInfoSyncBridgeTest, CommitAndClearLocalBrowserActuatorInfo) {
  const std::string kLocalGuid = CacheGuidForSuffix(kLocalSuffix);
  const std::vector<uint8_t> kPublicKey = {4, 1, 2, 3, 4, 5};

  InitializeAndMergeInitialData(SyncMode::kFull);
  ASSERT_EQ(1, change_count());
  EXPECT_FALSE(ReadAllFromStore()[kLocalGuid].has_browser_actuator_fields());

  local_device()->UpdateBrowserActuatorInfo(DeviceInfo::BrowserActuatorInfo{
      .colocation_serialized_tink_keyset = kPublicKey});
  EXPECT_CALL(
      *processor(),
      Put(kLocalGuid,
          HasSpecifics(Property(
              &sync_pb::EntitySpecifics::device_info,
              Property(&DeviceInfoSpecifics::browser_actuator_fields,
                       Property(&sync_pb::BrowserActuatorSpecificFields::
                                    colocation_serialized_tink_keyset,
                                std::string(kPublicKey.begin(),
                                            kPublicKey.end()))))),
          _))
      .Times(1)
      .RetiresOnSaturation();
  RefreshLocalDeviceInfo();
  EXPECT_EQ(2, change_count());

  // Refreshing again with an identical key must not trigger another commit.
  EXPECT_CALL(*processor(), Put).Times(0);
  RefreshLocalDeviceInfo();
  EXPECT_EQ(2, change_count());
  testing::Mock::VerifyAndClearExpectations(processor());

  // Clearing the local info to `std::nullopt` clears `browser_actuator_fields`.
  local_device()->UpdateBrowserActuatorInfo(std::nullopt);
  EXPECT_CALL(
      *processor(),
      Put(kLocalGuid,
          HasSpecifics(Property(
              &sync_pb::EntitySpecifics::device_info,
              Property(&DeviceInfoSpecifics::has_browser_actuator_fields,
                       false))),
          _));
  RefreshLocalDeviceInfo();
  EXPECT_EQ(3, change_count());
  EXPECT_FALSE(ReadAllFromStore()[kLocalGuid].has_browser_actuator_fields());
}

TEST_F(DeviceInfoSyncBridgeTest, GetDataForCommitWithBrowserActuatorFields) {
  const DeviceInfoSpecifics local_specifics = CreateLocalDeviceSpecifics();
  const std::vector<uint8_t> kPublicKey = {4, 1, 2, 3, 4, 5};
  DeviceInfoSpecifics specifics = CreateSpecifics(1);
  specifics.mutable_browser_actuator_fields()
      ->set_colocation_serialized_tink_keyset(kPublicKey.data(),
                                              kPublicKey.size());

  WriteToStoreWithMetadata({local_specifics, specifics},
                           StateWithEncryption("ekn"));
  InitializeAndPump();

  EXPECT_THAT(GetDataForCommit({specifics.cache_guid()}),
              UnorderedElementsAre(
                  Pair(specifics.cache_guid(), HasDeviceInfo(specifics))));
}

// Verifies that `iGSA` (`//ios/web_view`) entities are excluded from
// `GetAllChromeDeviceInfo()`, `GetChromeDeviceInfo()`, and
// `CountActiveDevicesByType()` regardless of which `chrome_version` fields are
// populated, while remaining in `GetAllDeviceInfo()` and keeping non-prefix or
// lowercase user agents as Chrome clients.
TEST_F(DeviceInfoSyncBridgeTest, ExcludesIgsaClientsFromChromeDeviceTracker) {
  InitializeAndMergeInitialData(SyncMode::kFull);

  // Use overlapping entity timestamps so active Chrome devices are not
  // deduplicated as the same physical device in `CountActiveDevicesByType()`.
  ON_CALL(*processor(), GetEntityCreationTime)
      .WillByDefault(Return(base::Time::Now() - base::Minutes(1)));
  ON_CALL(*processor(), GetEntityModificationTime)
      .WillByDefault(Return(base::Time::Now()));

  // Case 1: `iGSA` iPhone with legacy `chrome_version` only.
  DeviceInfoSpecifics igsa_legacy_phone = CreateSpecifics(1);
  igsa_legacy_phone.clear_chrome_version_info();
  igsa_legacy_phone.set_chrome_version("158.0.8127.86");
  igsa_legacy_phone.set_os_type(sync_pb::SyncEnums::OS_TYPE_IOS);
  igsa_legacy_phone.set_device_form_factor(
      sync_pb::SyncEnums::DEVICE_FORM_FACTOR_PHONE);
  igsa_legacy_phone.set_sync_user_agent(
      "iGSA IOS-PHONE 158.0.8127.86 (0000000000000000-stable)");

  // Case 2: `iGSA` iPad with `chrome_version_info` only.
  DeviceInfoSpecifics igsa_modern_tablet = CreateSpecifics(2);
  igsa_modern_tablet.clear_chrome_version();
  igsa_modern_tablet.mutable_chrome_version_info()->set_version_number(
      "158.0.8127.86");
  igsa_modern_tablet.set_os_type(sync_pb::SyncEnums::OS_TYPE_IOS);
  igsa_modern_tablet.set_device_form_factor(
      sync_pb::SyncEnums::DEVICE_FORM_FACTOR_TABLET);
  igsa_modern_tablet.set_sync_user_agent(
      "iGSA IOS-TABLET 158.0.8127.86 (0000000000000000-stable)");

  // Case 3: `iGSA` iPhone with both `chrome_version` and `chrome_version_info`
  // populated, matching `MakeLocalDeviceSpecifics()`.
  DeviceInfoSpecifics igsa_both_versions = CreateSpecifics(3);
  igsa_both_versions.set_chrome_version("158.0.8127.86");
  igsa_both_versions.mutable_chrome_version_info()->set_version_number(
      "158.0.8127.86");
  igsa_both_versions.set_os_type(sync_pb::SyncEnums::OS_TYPE_IOS);
  igsa_both_versions.set_device_form_factor(
      sync_pb::SyncEnums::DEVICE_FORM_FACTOR_PHONE);
  igsa_both_versions.set_sync_user_agent(
      "iGSA IOS-PHONE 158.0.8127.86 (0000000000000000-stable)");

  // Case 4: Real Chrome on iOS, plus user agents where `"iGSA"` is not a
  // case-sensitive prefix, remain classified as Chrome clients.
  DeviceInfoSpecifics ios_chrome_phone = CreateSpecifics(4);
  ios_chrome_phone.set_os_type(sync_pb::SyncEnums::OS_TYPE_IOS);
  ios_chrome_phone.set_device_form_factor(
      sync_pb::SyncEnums::DEVICE_FORM_FACTOR_PHONE);
  ios_chrome_phone.set_sync_user_agent(
      "Chrome IOS-PHONE 158.0.8127.86 (0000000000000000-stable)");

  DeviceInfoSpecifics non_prefix_igsa = CreateSpecifics(5);
  non_prefix_igsa.set_sync_user_agent("Mozilla/5.0 iGSA");

  DeviceInfoSpecifics lowercase_igsa = CreateSpecifics(6);
  lowercase_igsa.set_sync_user_agent("igsa IOS-PHONE 158.0.8127.86");

  bridge()->ApplyIncrementalSyncChanges(
      bridge()->CreateMetadataChangeList(),
      EntityAddList({igsa_legacy_phone, igsa_modern_tablet, igsa_both_versions,
                     ios_chrome_phone, non_prefix_igsa, lowercase_igsa}));

  // All 7 entities (local + 6 remote) remain in `GetAllDeviceInfo()`.
  EXPECT_THAT(bridge()->GetAllDeviceInfo(), SizeIs(7));

  // Only the local device and the 3 non-`iGSA`-prefixed remote clients are
  // exposed as Chrome devices.
  EXPECT_THAT(
      bridge()->GetAllChromeDeviceInfo(),
      UnorderedElementsAre(Pointee(HasCacheGuid(CacheGuidForSuffix(0))),
                           Pointee(HasCacheGuid(CacheGuidForSuffix(4))),
                           Pointee(HasCacheGuid(CacheGuidForSuffix(5))),
                           Pointee(HasCacheGuid(CacheGuidForSuffix(6)))));
  EXPECT_THAT(bridge()->GetChromeDeviceInfo(CacheGuidForSuffix(1)), IsNull());
  EXPECT_THAT(bridge()->GetChromeDeviceInfo(CacheGuidForSuffix(2)), IsNull());
  EXPECT_THAT(bridge()->GetChromeDeviceInfo(CacheGuidForSuffix(3)), IsNull());
  EXPECT_THAT(bridge()->GetChromeDeviceInfo(CacheGuidForSuffix(4)), NotNull());
  EXPECT_THAT(bridge()->GetChromeDeviceInfo(CacheGuidForSuffix(5)), NotNull());
  EXPECT_THAT(bridge()->GetChromeDeviceInfo(CacheGuidForSuffix(6)), NotNull());

  // `CountActiveDevicesByType()` excludes the `iGSA` phone and tablet entries.
  EXPECT_EQ(DeviceCountMap({{kLocalDeviceFormFactor, 3},
                            {DeviceInfo::FormFactor::kPhone, 1}}),
            bridge()->CountActiveDevicesByType());
}

// Verifies that a local Chrome client commits
// `send_tab_to_self_receiving_enabled` as `true` in `DeviceInfoSpecifics`.
TEST_F(DeviceInfoSyncBridgeTest,
       LocalChromeDeviceCommitsSendTabToSelfReceivingEnabledTrue) {
  const std::string kLocalGuid = CacheGuidForSuffix(kLocalSuffix);

  InitializeAndPump();
  EXPECT_CALL(
      *processor(),
      Put(kLocalGuid, HasSpecifics(HasSendTabToSelfReceivingEnabled(true)), _));

  EnableSyncAndMergeInitialData(SyncMode::kFull);

  EXPECT_TRUE(ReadAllFromStore()[kLocalGuid]
                  .feature_fields()
                  .send_tab_to_self_receiving_enabled());
}

// Verifies that a local `iGSA` (`//ios/web_view`) client commits
// `send_tab_to_self_receiving_enabled` as `false` so pre-M158 Chrome clients do
// not list `iGSA` as a Send Tab to Self target, while keeping the local device
// in `GetAllDeviceInfo()`.
TEST_F(DeviceInfoSyncBridgeTest,
       LocalIgsaDeviceCommitsSendTabToSelfReceivingEnabledFalse) {
  const std::string kLocalGuid = CacheGuidForSuffix(kLocalSuffix);

  InitializeAndPump();
  local_device()->set_sync_user_agent(
      "iGSA IOS-PHONE 158.0.8127.86 (0000000000000000-stable)");

  EXPECT_CALL(*processor(),
              Put(kLocalGuid,
                  HasSpecifics(HasSendTabToSelfReceivingEnabled(false)), _));

  EnableSyncAndMergeInitialData(SyncMode::kFull);

  EXPECT_FALSE(ReadAllFromStore()[kLocalGuid]
                   .feature_fields()
                   .send_tab_to_self_receiving_enabled());
  EXPECT_THAT(bridge()->GetAllDeviceInfo(),
              ElementsAre(Pointee(HasCacheGuid(kLocalGuid))));
  EXPECT_THAT(bridge()->GetAllChromeDeviceInfo(), IsEmpty());
}

// Verifies that if `DataTypeStore` holds a recent local `iGSA` entity whose
// `send_tab_to_self_receiving_enabled` was previously persisted as `true`,
// startup reconciliation immediately re-uploads it with `false`.
TEST_F(DeviceInfoSyncBridgeTest,
       ReuploadsLocalIgsaDeviceWhenStoredSendTabToSelfReceivingEnabledIsTrue) {
  constexpr char kIgsaUserAgent[] =
      "iGSA IOS-PHONE 158.0.8127.86 (0000000000000000-stable)";
  DeviceInfoSpecifics stored_local_specifics = CreateLocalDeviceSpecifics();
  stored_local_specifics.set_sync_user_agent(kIgsaUserAgent);
  stored_local_specifics.mutable_feature_fields()
      ->set_send_tab_to_self_receiving_enabled(true);
  WriteToStoreWithMetadata({stored_local_specifics},
                           StateWithEncryption("ekn"));

  InitializeBridge();
  local_device()->set_sync_user_agent(kIgsaUserAgent);

  // Even though `last_updated_timestamp` is recent and `chrome_version` has not
  // changed, the mismatch on `send_tab_to_self_receiving_enabled` triggers an
  // immediate re-upload with `false`.
  EXPECT_CALL(*processor(),
              Put(stored_local_specifics.cache_guid(),
                  HasSpecifics(HasSendTabToSelfReceivingEnabled(false)), _));

  WaitForReadyToSync();
  EXPECT_FALSE(ReadAllFromStore()[stored_local_specifics.cache_guid()]
                   .feature_fields()
                   .send_tab_to_self_receiving_enabled());
}

// Verifies that a recent local `iGSA` entity already persisted with
// `send_tab_to_self_receiving_enabled` set to `false` does not trigger a
// redundant commit upon startup.
TEST_F(DeviceInfoSyncBridgeTest,
       DoesNotUploadRecentLocalIgsaDeviceWhenStoredReceivingFlagAlreadyFalse) {
  constexpr char kIgsaUserAgent[] =
      "iGSA IOS-PHONE 158.0.8127.86 (0000000000000000-stable)";
  DeviceInfoSpecifics stored_local_specifics = CreateLocalDeviceSpecifics();
  stored_local_specifics.set_sync_user_agent(kIgsaUserAgent);
  stored_local_specifics.mutable_feature_fields()
      ->set_send_tab_to_self_receiving_enabled(false);
  WriteToStoreWithMetadata({stored_local_specifics},
                           StateWithEncryption("ekn"));

  InitializeBridge();
  local_device()->set_sync_user_agent(kIgsaUserAgent);

  EXPECT_CALL(*processor(), Put).Times(0);

  WaitForReadyToSync();
}

TEST_F(DeviceInfoSyncBridgeTest,
       RecordsGlicExperimentalTriggeringStateOnCommit) {
  base::HistogramTester histogram_tester;
  DeviceInfoSpecifics stored_local_specifics = CreateLocalDeviceSpecifics();
  stored_local_specifics.set_chrome_version("outdated_version");
  stored_local_specifics.mutable_feature_fields()
      ->set_glic_experimental_triggering_state(sync_pb::SyncEnums::READY);
  WriteToStoreWithMetadata({stored_local_specifics},
                           StateWithEncryption("ekn"));
  InitializeBridge();

  EXPECT_CALL(*processor(), Put).Times(1);
  WaitForReadyToSync();

  histogram_tester.ExpectUniqueSample(
      "Sync.DeviceInfo.GlicExperimentalTriggeringStateOnCommit",
      DeviceInfo::GlicExperimentalTriggeringState::kReady, 1);
}

}  // namespace
}  // namespace syncer
