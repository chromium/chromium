// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_device_info/local_device_info_provider_impl.h"

#include <cstdint>
#include <optional>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/memory/ptr_util.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/sync_util.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/device_info_sync_client.h"
#include "components/version_info/version_string.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace syncer {
namespace {

const char kLocalDeviceGuid[] = "foo";
const char kLocalDeviceClientName[] = "bar";
const char kLocalDeviceManufacturerName[] = "manufacturer";
const char kLocalDeviceModelName[] = "model";
const char kLocalFullHardwareClass[] = "test_full_hardware_class";

const char kSharingSenderIdFCMRegistrationToken[] = "test_sender_id_fcm_token";
const char kSharingSenderIdP256dh[] = "test_sender_id_p256_dh";
const char kSharingSenderIdAuthSecret[] = "test_sender_id_auth_secret";
const char kSharingChimeRepresentativeTargetId[] =
    "chime_representative_target_id";
const DeviceInfo::SharingFeature kSharingEnabledFeatures[] = {
    DeviceInfo::SharingFeature::kRemoteCopy};

using testing::NiceMock;
using testing::NotNull;
using testing::Return;

class MockDeviceInfoSyncClient : public DeviceInfoSyncClient {
 public:
  MockDeviceInfoSyncClient() = default;

  MockDeviceInfoSyncClient(const MockDeviceInfoSyncClient&) = delete;
  MockDeviceInfoSyncClient& operator=(const MockDeviceInfoSyncClient&) = delete;

  ~MockDeviceInfoSyncClient() override = default;

  MOCK_METHOD(std::string, GetSigninScopedDeviceId, (), (const override));
  MOCK_METHOD(DeviceInfo::SendTabReceivingType,
              GetSendTabToSelfReceivingType,
              (),
              (const override));
  MOCK_METHOD(DeviceInfo::SharingInfo::StatusOrInfo,
              GetLocalSharingInfo,
              (),
              (const override));
  MOCK_METHOD(DeviceInfo::PhoneAsASecurityKeyInfo::StatusOrInfo,
              GetPhoneAsASecurityKeyInfo,
              (),
              (const override));
  MOCK_METHOD(std::optional<std::string>,
              GetFCMRegistrationToken,
              (),
              (const override));
  MOCK_METHOD(std::optional<DataTypeSet>,
              GetInterestedDataTypes,
              (),
              (const override));
  MOCK_METHOD(bool, IsUmaEnabledOnCrOSDevice, (), (const override));
  MOCK_METHOD(bool, GetDesktopToIOSPromoReceivingEnabled, (), (const override));
  MOCK_METHOD(MobilePromoOnDesktopPromoTypeSet,
              GetDesktopToIOSPromoReceivingTypes,
              (),
              (const override));
  MOCK_METHOD(DeviceInfo::GlicExperimentalTriggeringInfo::StatusOrInfo,
              GetGlicExperimentalTriggeringInfo,
              (),
              (const override));
  MOCK_METHOD(DeviceInfo::PersonalContextInfo::StatusOrInfo,
              GetLocalPersonalContextInfo,
              (),
              (const override));
  MOCK_METHOD(std::optional<DeviceInfo::BrowserActuatorInfo>,
              GetLocalBrowserActuatorInfo,
              (),
              (const override));
};

class LocalDeviceInfoProviderImplTest : public testing::Test {
 public:
  LocalDeviceInfoProviderImplTest() = default;
  ~LocalDeviceInfoProviderImplTest() override = default;

  void SetUp() override {
    provider_ = std::make_unique<LocalDeviceInfoProviderImpl>(
        version_info::Channel::UNKNOWN,
        version_info::GetVersionStringWithModifier("UNKNOWN"),
        &device_info_sync_client_);
  }

  void TearDown() override { provider_.reset(); }

 protected:
  void InitializeProvider() { InitializeProvider(kLocalDeviceGuid); }

  void InitializeProvider(const std::string& guid) {
    provider_->Initialize(guid, kLocalDeviceClientName,
                          kLocalDeviceManufacturerName, kLocalDeviceModelName,
                          kLocalFullHardwareClass,
                          /*android_os_build_fingerprint_prefix=*/std::nullopt,
                          /*device_info_restored_from_store=*/nullptr);
  }

  DeviceInfo::PhoneAsASecurityKeyInfo SamplePhoneAsASecurityKeyInfo() {
    DeviceInfo::PhoneAsASecurityKeyInfo paask_info;
    paask_info.tunnel_server_domain = 123;
    paask_info.contact_id = {1, 2, 3, 4};
    paask_info.secret = {5, 6, 7, 8};
    paask_info.id = 321;
    paask_info.peer_public_key_x962 = {10, 11, 12, 13};
    return paask_info;
  }

  testing::NiceMock<MockDeviceInfoSyncClient> device_info_sync_client_;
  std::unique_ptr<LocalDeviceInfoProviderImpl> provider_;
};

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(LocalDeviceInfoProviderImplTest, UmaToggleFullHardwareClass) {
  InitializeProvider(kLocalDeviceGuid);

  // Tests that |full_hardware_class| maintains correct values on toggling UMA
  // from ON -> OFF, OFF -> ON
  ON_CALL(device_info_sync_client_, IsUmaEnabledOnCrOSDevice)
      .WillByDefault(Return(true));
  EXPECT_EQ(provider_->GetLocalDeviceInfo()->full_hardware_class(),
            kLocalFullHardwareClass);

  ON_CALL(device_info_sync_client_, IsUmaEnabledOnCrOSDevice)
      .WillByDefault(Return(false));
  EXPECT_EQ(provider_->GetLocalDeviceInfo()->full_hardware_class(), "");

  ON_CALL(device_info_sync_client_, IsUmaEnabledOnCrOSDevice)
      .WillByDefault(Return(true));
  EXPECT_EQ(provider_->GetLocalDeviceInfo()->full_hardware_class(),
            kLocalFullHardwareClass);
}
#else   // NOT BUILDFLAG(IS_CHROMEOS)
TEST_F(LocalDeviceInfoProviderImplTest,
       UmaEnabledNonChromeOSHardwareClassEmpty) {
  // Tests that the |full_hardware_class| doesn't get updated when on
  // non-chromeos device. IsUmaEnabledOnCrOSDevice() returns false on non-cros.
  ON_CALL(device_info_sync_client_, IsUmaEnabledOnCrOSDevice)
      .WillByDefault(Return(false));

  InitializeProvider(kLocalDeviceGuid);

  const DeviceInfo* local_device_info = provider_->GetLocalDeviceInfo();

  // |kLocalFullHardwareClass| is reset after retrieving |local_device_info|
  EXPECT_EQ(local_device_info->full_hardware_class(), "");
}
#endif  // BUILDFLAG(IS_CHROMEOS)

TEST_F(LocalDeviceInfoProviderImplTest, GetLocalDeviceInfo) {
  ASSERT_EQ(nullptr, provider_->GetLocalDeviceInfo());

  InitializeProvider();

  const DeviceInfo* local_device_info = provider_->GetLocalDeviceInfo();
  ASSERT_NE(nullptr, local_device_info);
  EXPECT_EQ("", local_device_info->full_hardware_class());
  EXPECT_EQ(std::string(kLocalDeviceGuid), local_device_info->guid());
  EXPECT_EQ(kLocalDeviceClientName, local_device_info->client_name());
  EXPECT_EQ(kLocalDeviceManufacturerName,
            local_device_info->manufacturer_name());
  EXPECT_EQ(kLocalDeviceModelName, local_device_info->model_name());
  EXPECT_EQ(MakeUserAgentForSync(provider_->GetChannel()),
            local_device_info->sync_user_agent());

  provider_->Clear();
  ASSERT_EQ(nullptr, provider_->GetLocalDeviceInfo());
}

TEST_F(LocalDeviceInfoProviderImplTest, GetSigninScopedDeviceId) {
  const std::string kSigninScopedDeviceId = "device_id";

  EXPECT_CALL(device_info_sync_client_, GetSigninScopedDeviceId())
      .WillOnce(Return(kSigninScopedDeviceId));

  InitializeProvider();

  ASSERT_THAT(provider_->GetLocalDeviceInfo(), NotNull());
  EXPECT_EQ(kSigninScopedDeviceId,
            provider_->GetLocalDeviceInfo()->signin_scoped_device_id());
}

TEST_F(LocalDeviceInfoProviderImplTest, SendTabToSelfReceivingType) {
  ON_CALL(device_info_sync_client_, GetSendTabToSelfReceivingType())
      .WillByDefault(
          Return(DeviceInfo::SendTabReceivingType::kChromeOrUnspecified));

  InitializeProvider();

  ASSERT_THAT(provider_->GetLocalDeviceInfo(), NotNull());
  EXPECT_EQ(provider_->GetLocalDeviceInfo()->send_tab_to_self_receiving_type(),
            DeviceInfo::SendTabReceivingType::kChromeOrUnspecified);

  ON_CALL(device_info_sync_client_, GetSendTabToSelfReceivingType())
      .WillByDefault(
          Return(DeviceInfo::SendTabReceivingType::kChromeAndPushNotification));

  ASSERT_THAT(provider_->GetLocalDeviceInfo(), NotNull());
  EXPECT_EQ(provider_->GetLocalDeviceInfo()->send_tab_to_self_receiving_type(),
            DeviceInfo::SendTabReceivingType::kChromeAndPushNotification);
}

TEST_F(LocalDeviceInfoProviderImplTest, DesktopToIOSPromoReceivingEnabled) {
  ON_CALL(device_info_sync_client_, GetDesktopToIOSPromoReceivingEnabled())
      .WillByDefault(Return(true));
  ON_CALL(device_info_sync_client_, GetDesktopToIOSPromoReceivingTypes())
      .WillByDefault(Return(MobilePromoOnDesktopPromoTypeSet{
          MobilePromoOnDesktopPromoType::kAllPromos}));

  InitializeProvider();

  ASSERT_THAT(provider_->GetLocalDeviceInfo(), NotNull());
  EXPECT_TRUE(provider_->GetLocalDeviceInfo()
                  ->desktop_to_ios_promo_receiving_enabled());
  EXPECT_TRUE(provider_->GetLocalDeviceInfo()
                  ->desktop_to_ios_promo_receiving_types()
                  .Has(MobilePromoOnDesktopPromoType::kAllPromos));

  ON_CALL(device_info_sync_client_, GetDesktopToIOSPromoReceivingEnabled())
      .WillByDefault(Return(false));
  ON_CALL(device_info_sync_client_, GetDesktopToIOSPromoReceivingTypes())
      .WillByDefault(Return(MobilePromoOnDesktopPromoTypeSet{}));

  ASSERT_THAT(provider_->GetLocalDeviceInfo(), NotNull());
  EXPECT_FALSE(provider_->GetLocalDeviceInfo()
                   ->desktop_to_ios_promo_receiving_enabled());
  EXPECT_TRUE(provider_->GetLocalDeviceInfo()
                  ->desktop_to_ios_promo_receiving_types()
                  .empty());
}

TEST_F(LocalDeviceInfoProviderImplTest, ExperimentalTriggeringInfo) {
  ON_CALL(device_info_sync_client_, GetGlicExperimentalTriggeringInfo())
      .WillByDefault(Return(DeviceInfo::GlicExperimentalTriggeringInfo(
          DeviceInfo::GlicExperimentalTriggeringState::kReady, /*version=*/42,
          /*capabilities=*/{"screenshot"})));

  InitializeProvider();

  ASSERT_THAT(provider_->GetLocalDeviceInfo(), NotNull());
  EXPECT_EQ(
      provider_->GetLocalDeviceInfo()->glic_experimental_triggering_state(),
      DeviceInfo::GlicExperimentalTriggeringState::kReady);
  EXPECT_EQ(
      provider_->GetLocalDeviceInfo()->glic_experimental_triggering_version(),
      std::make_optional(42));
  EXPECT_EQ(provider_->GetLocalDeviceInfo()
                ->glic_experimental_triggering_capabilities(),
            base::flat_set<std::string>{"screenshot"});

  ON_CALL(device_info_sync_client_, GetGlicExperimentalTriggeringInfo())
      .WillByDefault(Return(DeviceInfo::GlicExperimentalTriggeringInfo(
          DeviceInfo::GlicExperimentalTriggeringState::kNeedsOptIn,
          /*version=*/1, /*capabilities=*/{})));

  ASSERT_THAT(provider_->GetLocalDeviceInfo(), NotNull());
  EXPECT_EQ(
      provider_->GetLocalDeviceInfo()->glic_experimental_triggering_state(),
      DeviceInfo::GlicExperimentalTriggeringState::kNeedsOptIn);
  EXPECT_EQ(
      provider_->GetLocalDeviceInfo()->glic_experimental_triggering_version(),
      std::make_optional(1));
  EXPECT_TRUE(provider_->GetLocalDeviceInfo()
                  ->glic_experimental_triggering_capabilities()
                  .empty());

  ON_CALL(device_info_sync_client_, GetGlicExperimentalTriggeringInfo())
      .WillByDefault(Return(DeviceInfo::GlicExperimentalTriggeringInfo()));

  ASSERT_THAT(provider_->GetLocalDeviceInfo(), NotNull());
  EXPECT_EQ(
      provider_->GetLocalDeviceInfo()->glic_experimental_triggering_state(),
      DeviceInfo::GlicExperimentalTriggeringState::kUnavailable);
  EXPECT_EQ(
      provider_->GetLocalDeviceInfo()->glic_experimental_triggering_version(),
      std::nullopt);
  EXPECT_TRUE(provider_->GetLocalDeviceInfo()
                  ->glic_experimental_triggering_capabilities()
                  .empty());
}

TEST_F(LocalDeviceInfoProviderImplTest, SharingInfo) {
  ON_CALL(device_info_sync_client_, GetLocalSharingInfo())
      .WillByDefault(Return(std::nullopt));

  InitializeProvider();

  ASSERT_THAT(provider_->GetLocalDeviceInfo(), NotNull());
  EXPECT_FALSE(provider_->GetLocalDeviceInfo()->sharing_info());

  std::set<DeviceInfo::SharingFeature> enabled_features(
      std::begin(kSharingEnabledFeatures), std::end(kSharingEnabledFeatures));
  std::optional<DeviceInfo::SharingInfo> sharing_info =
      std::make_optional<DeviceInfo::SharingInfo>(
          DeviceInfo::SharingTargetInfo{kSharingSenderIdFCMRegistrationToken,
                                        kSharingSenderIdP256dh,
                                        kSharingSenderIdAuthSecret},
          kSharingChimeRepresentativeTargetId, enabled_features);
  ON_CALL(device_info_sync_client_, GetLocalSharingInfo())
      .WillByDefault(Return(sharing_info));

  ASSERT_THAT(provider_->GetLocalDeviceInfo(), NotNull());
  const std::optional<DeviceInfo::SharingInfo>& local_sharing_info =
      provider_->GetLocalDeviceInfo()->sharing_info();
  ASSERT_TRUE(local_sharing_info);
  EXPECT_EQ(kSharingSenderIdFCMRegistrationToken,
            local_sharing_info->sender_id_target_info.fcm_token);
  EXPECT_EQ(kSharingSenderIdP256dh,
            local_sharing_info->sender_id_target_info.p256dh);
  EXPECT_EQ(kSharingChimeRepresentativeTargetId,
            local_sharing_info->chime_representative_target_id);
  EXPECT_EQ(kSharingSenderIdAuthSecret,
            local_sharing_info->sender_id_target_info.auth_secret);
  EXPECT_EQ(enabled_features, local_sharing_info->enabled_features);
}

TEST_F(LocalDeviceInfoProviderImplTest, PersonalContextInfo) {
  ON_CALL(device_info_sync_client_, GetLocalPersonalContextInfo())
      .WillByDefault(Return(DeviceInfo::PersonalContextInfo::NotEligible()));

  InitializeProvider();

  ASSERT_THAT(provider_->GetLocalDeviceInfo(), NotNull());
  EXPECT_FALSE(provider_->GetLocalDeviceInfo()->personal_context_info());

  const std::vector<uint8_t> kSerializedKeyset = {1, 2, 3, 4, 5};
  DeviceInfo::PersonalContextInfo personal_context_info{
      .serialized_tink_keyset = kSerializedKeyset, .eligible_for_spii = true};
  ON_CALL(device_info_sync_client_, GetLocalPersonalContextInfo())
      .WillByDefault(Return(personal_context_info));

  ASSERT_THAT(provider_->GetLocalDeviceInfo(), NotNull());
  const std::optional<DeviceInfo::PersonalContextInfo>& local_info =
      provider_->GetLocalDeviceInfo()->personal_context_info();
  ASSERT_TRUE(local_info);
  EXPECT_EQ(kSerializedKeyset, local_info->serialized_tink_keyset);
  EXPECT_TRUE(local_info->eligible_for_spii);
}

TEST_F(LocalDeviceInfoProviderImplTest, BrowserActuatorInfo) {
  ON_CALL(device_info_sync_client_, GetLocalBrowserActuatorInfo())
      .WillByDefault(Return(std::nullopt));

  InitializeProvider();

  ASSERT_THAT(provider_->GetLocalDeviceInfo(), NotNull());
  EXPECT_FALSE(provider_->GetLocalDeviceInfo()->browser_actuator_info());

  const std::vector<uint8_t> kPublicKey = {4, 1, 2, 3, 4, 5};
  DeviceInfo::BrowserActuatorInfo browser_actuator_info{
      .colocation_serialized_tink_keyset = kPublicKey};
  ON_CALL(device_info_sync_client_, GetLocalBrowserActuatorInfo())
      .WillByDefault(Return(browser_actuator_info));

  ASSERT_THAT(provider_->GetLocalDeviceInfo(), NotNull());
  const std::optional<DeviceInfo::BrowserActuatorInfo>& local_info =
      provider_->GetLocalDeviceInfo()->browser_actuator_info();
  ASSERT_TRUE(local_info);
  EXPECT_EQ(kPublicKey, local_info->colocation_serialized_tink_keyset);

  ON_CALL(device_info_sync_client_, GetLocalBrowserActuatorInfo())
      .WillByDefault(Return(std::nullopt));
  ASSERT_THAT(provider_->GetLocalDeviceInfo(), NotNull());
  EXPECT_FALSE(provider_->GetLocalDeviceInfo()->browser_actuator_info());
}

TEST_F(LocalDeviceInfoProviderImplTest, ShouldPopulateFCMRegistrationToken) {
  InitializeProvider();
  ASSERT_THAT(provider_->GetLocalDeviceInfo(), NotNull());
  EXPECT_TRUE(
      provider_->GetLocalDeviceInfo()->fcm_registration_token().empty());

  const std::string kFCMRegistrationToken = "token";
  EXPECT_CALL(device_info_sync_client_, GetFCMRegistrationToken())
      .WillRepeatedly(Return(kFCMRegistrationToken));

  EXPECT_EQ(provider_->GetLocalDeviceInfo()->fcm_registration_token(),
            kFCMRegistrationToken);
}

TEST_F(LocalDeviceInfoProviderImplTest, ShouldPopulateInterestedDataTypes) {
  InitializeProvider();
  ASSERT_THAT(provider_->GetLocalDeviceInfo(), NotNull());
  EXPECT_TRUE(provider_->GetLocalDeviceInfo()->interested_data_types().empty());

  const DataTypeSet kTypes = {BOOKMARKS};
  EXPECT_CALL(device_info_sync_client_, GetInterestedDataTypes())
      .WillRepeatedly(Return(kTypes));

  EXPECT_EQ(provider_->GetLocalDeviceInfo()->interested_data_types(), kTypes);
}

TEST_F(LocalDeviceInfoProviderImplTest,
       ShouldKeepStoredFieldsWhileInitializing) {
  const std::string kFCMRegistrationToken = "fcm_token";
  const DataTypeSet kInterestedDataTypes = {BOOKMARKS};

  DeviceInfo::SharingInfo sharing_info(
      DeviceInfo::SharingTargetInfo{kSharingSenderIdFCMRegistrationToken,
                                    kSharingSenderIdP256dh,
                                    kSharingSenderIdAuthSecret},
      kSharingChimeRepresentativeTargetId,
      std::set<DeviceInfo::SharingFeature>(std::begin(kSharingEnabledFeatures),
                                           std::end(kSharingEnabledFeatures)));
  DeviceInfo::PhoneAsASecurityKeyInfo paask_info =
      SamplePhoneAsASecurityKeyInfo();
  DeviceInfo::PersonalContextInfo personal_context_info{
      .serialized_tink_keyset = {1, 2, 3}};
  const DeviceInfo device_info_restored_from_store(
      kLocalDeviceGuid, "name", "chrome_version", "user_agent",
      DeviceInfo::DeviceType::kLinux, DeviceInfo::OsType::kLinux,
      DeviceInfo::FormFactor::kDesktop, "device_id", "manufacturer", "model",
      /*server_determined_model_name=*/std::nullopt, "full_hardware_class",
      base::Time(), base::Days(1),
      /*send_tab_to_self_receiving_type=*/
      DeviceInfo::SendTabReceivingType::kChromeOrUnspecified, sharing_info,
      paask_info, kFCMRegistrationToken, kInterestedDataTypes,
      /*auto_sign_out_last_signin_timestamp=*/std::nullopt,
      /*desktop_to_ios_promo_receiving_enabled=*/false,
      /*desktop_to_ios_promo_receiving_types=*/
      MobilePromoOnDesktopPromoTypeSet{},
      /*glic_experimental_triggering_state=*/
      DeviceInfo::GlicExperimentalTriggeringState::kReady,
      /*glic_experimental_triggering_version=*/
      std::make_optional(1),
      /*glic_experimental_triggering_capabilities=*/{"screenshot"},
      /*android_os_build_fingerprint_prefix=*/std::nullopt,
      personal_context_info,
      /*browser_actuator_info=*/std::nullopt);

  // `kFCMRegistrationToken`, `kInterestedDataTypes`, `sharing_info`,
  // `paask_info`, `personal_context_info`, and Glic experimental triggering
  // fields should be taken from `device_info_restored_from_store` when
  // `device_info_sync_client_` is not ready.
  provider_->Initialize(kLocalDeviceGuid, kLocalDeviceClientName,
                        kLocalDeviceManufacturerName, kLocalDeviceModelName,
                        kLocalFullHardwareClass,
                        /*android_os_build_fingerprint_prefix=*/std::nullopt,
                        &device_info_restored_from_store);

  EXPECT_CALL(device_info_sync_client_, GetFCMRegistrationToken())
      .WillRepeatedly(Return(std::nullopt));
  EXPECT_CALL(device_info_sync_client_, GetInterestedDataTypes())
      .WillRepeatedly(Return(std::nullopt));
  EXPECT_CALL(device_info_sync_client_, GetLocalSharingInfo())
      .WillOnce(Return(DeviceInfo::SharingInfo::NotReady()));
  EXPECT_CALL(device_info_sync_client_, GetPhoneAsASecurityKeyInfo())
      .WillOnce(Return(DeviceInfo::PhoneAsASecurityKeyInfo::NotReady()));
  EXPECT_CALL(device_info_sync_client_, GetLocalPersonalContextInfo())
      .WillOnce(Return(DeviceInfo::PersonalContextInfo::NotReady()));
  EXPECT_CALL(device_info_sync_client_, GetGlicExperimentalTriggeringInfo())
      .WillOnce(Return(DeviceInfo::GlicExperimentalTriggeringInfo::NotReady()));

  const DeviceInfo* local_device_info = provider_->GetLocalDeviceInfo();
  EXPECT_EQ(local_device_info->interested_data_types(), kInterestedDataTypes);
  EXPECT_EQ(local_device_info->fcm_registration_token(), kFCMRegistrationToken);
  EXPECT_EQ(local_device_info->sharing_info(), sharing_info);
  EXPECT_TRUE(
      local_device_info->paask_info()->NonRotatingFieldsEqual(paask_info));
  EXPECT_EQ(local_device_info->personal_context_info(), personal_context_info);
  EXPECT_EQ(local_device_info->glic_experimental_triggering_state(),
            DeviceInfo::GlicExperimentalTriggeringState::kReady);
  EXPECT_EQ(local_device_info->glic_experimental_triggering_version(),
            std::make_optional(1));
  EXPECT_EQ(local_device_info->glic_experimental_triggering_capabilities(),
            base::flat_set<std::string>{"screenshot"});

  // `GetLocalSharingInfo` can update the restored `sharing_info` once ready.
  DeviceInfo::SharingInfo updated_sharing_info(
      DeviceInfo::SharingTargetInfo(), "updated_chime_representative_target_id",
      std::set<DeviceInfo::SharingFeature>());
  EXPECT_CALL(device_info_sync_client_, GetLocalSharingInfo())
      .WillOnce(Return(updated_sharing_info));
  EXPECT_CALL(device_info_sync_client_, GetPhoneAsASecurityKeyInfo())
      .WillOnce(Return(DeviceInfo::PhoneAsASecurityKeyInfo::NotReady()));
  EXPECT_CALL(device_info_sync_client_, GetLocalPersonalContextInfo())
      .WillOnce(Return(DeviceInfo::PersonalContextInfo::NotReady()));
  EXPECT_CALL(device_info_sync_client_, GetGlicExperimentalTriggeringInfo())
      .WillOnce(Return(DeviceInfo::GlicExperimentalTriggeringInfo::NotReady()));

  EXPECT_EQ(provider_->GetLocalDeviceInfo()->sharing_info(),
            updated_sharing_info);

  // `GetLocalSharingInfo`, `GetPhoneAsASecurityKeyInfo`,
  // `GetLocalPersonalContextInfo`, and `GetGlicExperimentalTriggeringInfo` can
  // erase/downgrade the fields too.
  EXPECT_CALL(device_info_sync_client_, GetLocalSharingInfo())
      .WillOnce(Return(std::nullopt));
  EXPECT_CALL(device_info_sync_client_, GetPhoneAsASecurityKeyInfo())
      .WillOnce(Return(DeviceInfo::PhoneAsASecurityKeyInfo::NoSupport()));
  EXPECT_CALL(device_info_sync_client_, GetLocalPersonalContextInfo())
      .WillOnce(Return(DeviceInfo::PersonalContextInfo::NotEligible()));
  EXPECT_CALL(device_info_sync_client_, GetGlicExperimentalTriggeringInfo())
      .WillOnce(Return(DeviceInfo::GlicExperimentalTriggeringInfo()));

  const DeviceInfo* local_device_info2 = provider_->GetLocalDeviceInfo();
  EXPECT_FALSE(local_device_info2->sharing_info().has_value());
  EXPECT_FALSE(local_device_info2->paask_info().has_value());
  EXPECT_FALSE(local_device_info2->personal_context_info().has_value());
  EXPECT_EQ(local_device_info2->glic_experimental_triggering_state(),
            DeviceInfo::GlicExperimentalTriggeringState::kUnavailable);
  EXPECT_EQ(local_device_info2->glic_experimental_triggering_version(),
            std::nullopt);
  EXPECT_TRUE(
      local_device_info2->glic_experimental_triggering_capabilities().empty());
}

TEST_F(LocalDeviceInfoProviderImplTest, PhoneAsASecurityKeyInfo) {
  ON_CALL(device_info_sync_client_, GetPhoneAsASecurityKeyInfo())
      .WillByDefault(Return(DeviceInfo::PhoneAsASecurityKeyInfo::NoSupport()));

  InitializeProvider();

  ASSERT_THAT(provider_->GetLocalDeviceInfo(), NotNull());
  EXPECT_FALSE(provider_->GetLocalDeviceInfo()->paask_info());

  DeviceInfo::PhoneAsASecurityKeyInfo paask_info =
      SamplePhoneAsASecurityKeyInfo();
  ON_CALL(device_info_sync_client_, GetPhoneAsASecurityKeyInfo())
      .WillByDefault(Return(paask_info));

  ASSERT_THAT(provider_->GetLocalDeviceInfo(), NotNull());
  const std::optional<DeviceInfo::PhoneAsASecurityKeyInfo>& result_paask_info =
      provider_->GetLocalDeviceInfo()->paask_info();
  ASSERT_TRUE(result_paask_info);
  EXPECT_EQ(paask_info.tunnel_server_domain,
            result_paask_info->tunnel_server_domain);
  EXPECT_EQ(paask_info.contact_id, result_paask_info->contact_id);
  EXPECT_EQ(paask_info.secret, result_paask_info->secret);
  EXPECT_EQ(paask_info.id, result_paask_info->id);
  EXPECT_EQ(paask_info.peer_public_key_x962,
            result_paask_info->peer_public_key_x962);
}

}  // namespace
}  // namespace syncer
