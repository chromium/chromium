// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/permissions/autofill_ai/autofill_ai_permission_util.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/feature_list.h"
#include "base/i18n/language_tag.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/test_utils/autofill_testing_pref_service.h"
#include "components/autofill/core/browser/test_utils/entity_data_test_util.h"
#include "components/autofill/core/browser/webdata/autofill_ai/entity_table.h"
#include "components/autofill/core/browser/webdata/autofill_webdata_service_test_helper.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/optimization_guide/core/feature_registry/enterprise_policy_registry.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/personal_context/core/personal_context_features.h"
#include "components/personal_context/core/personal_context_prefs.h"
#include "components/personal_context/core/personal_context_types.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/test/test_sync_service.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill {

namespace {

using ::base::Bucket;
using ::base::BucketsAre;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::Values;
using enum EntityTypeName;

constexpr auto kAutofillPredictionSettingsDisable =
    std::to_underlying(optimization_guide::EnterprisePolicyValue::kDisable);

std::string GetTestSuffix(
    ::testing::TestParamInfo<AutofillAiAction> param_info) {
  switch (param_info.param) {
    case AutofillAiAction::kAddLocalEntityInstanceInSettings:
      return "kAddLocalEntityInstanceInSettings";
    case AutofillAiAction::kCrowdsourcingVote:
      return "kCrowdsourcingVote";
    case AutofillAiAction::kEditAndDeleteEntityInstanceInSettings:
      return "kEditAndDeleteEntityInstanceInSettings";
    case AutofillAiAction::kFilling:
      return "kFilling";
    case AutofillAiAction::kImport:
      return "kImport";
    case AutofillAiAction::kListEntityInstancesInSettings:
      return "kListEntityInstancesInSettings";
    case AutofillAiAction::kLogToMqls:
      return "kLogToMqls";
    case AutofillAiAction::kOptIn:
      return "kOptIn";
    case AutofillAiAction::kEnableOrDisable:
      return "kEnableOrDisable";
    case AutofillAiAction::kServerClassificationModel:
      return "kServerClassificationModel";
    case AutofillAiAction::kUseCachedServerClassificationModelResults:
      return "kUseCachedServerClassificationModelResults";
    case AutofillAiAction::kImportToWallet:
      return "kImportToWallet";
    case AutofillAiAction::kWalletDataSharingPromotion:
      return "kWalletDataSharingPromotion";
    case AutofillAiAction::kAmbientAutofill:
      return "kAmbientAutofill";
    case AutofillAiAction::kShowAmbientAutofillInSettings:
      return "kShowAmbientAutofillInSettings";
    case AutofillAiAction::kTypeSupportsAmbientAutofillData:
      return "kTypeSupportsAmbientAutofillData";
  }
  NOTREACHED();
}

DenseSet<EntityType> GetPrivatePasses() {
  DenseSet<EntityType> private_passes;
  for (const EntityType type : DenseSet<EntityType>::all()) {
    if (GetWalletPassType(type, EntityInstance::RecordType::kServerWallet) ==
        EntityInstance::WalletPassType::kPrivate) {
      private_passes.insert(type);
    }
  }
  return private_passes;
}

class MockSyncService : public syncer::TestSyncService {
 public:
  MOCK_METHOD(syncer::DataTypeSet, GetActiveDataTypes, (), (const, override));
};

// A test fixture that sets up default state so that all AutofillAI-related
// actions are permitted.
class AutofillAiPermissionUtilsTest : public ::testing::Test {
 public:
  AutofillAiPermissionUtilsTest() {
    // Features.
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kAutofillAiWithDataSchema, {}},
         {features::kAutofillAiWalletVehicleRegistration, {}},
         {features::kAutofillAiWalletFlightReservation, {}},
         {features::kAutofillAmbientAutofill,
          {{"ambient_autofill_supported_entity_types",
            "Vehicle,National Id Card,Flight Reservation,Order,Shipment"}}},
         {personal_context::features::kAutofillAmbientAutofillDriversLicense,
          {}},
         {personal_context::features::kAutofillAmbientAutofillPassport, {}},
         {features::kAutofillAiServerModel,
          {{"autofill_ai_model_use_cache_results", "true"}}}},
        // TODO(crbug.com/477163013): Once this feature launches, kLogToMqls can
        // be deprecated as the behavior will be disabled for everyone.
        {features::kAutofillAiUsePrivateAi});

    client().set_entity_data_manager(std::make_unique<EntityDataManager>(
        client().GetPrefs(), client().GetIdentityManager(),
        client().GetSyncService(), webdata_helper_.autofill_webdata_service(),
        /*history_service=*/nullptr,
        /*pcontext_manager=*/nullptr,
        /*strike_database=*/nullptr,
        /*variation_country_code=*/GeoIpCountryCode("US")));
    client().SetUpPrefsAndIdentityForAutofillAi();
    client().set_sync_service(&sync_service_);
    // Re-auth availability depends on platform and device configuration. For
    // simplicity, assume it is supported.
    edm().SetReauthAvailability(true);
  }

  void AddEntity() {
    edm().AddOrUpdateEntityInstance(test::GetPassportEntityInstance());
    webdata_helper_.WaitUntilIdle();
  }

  TestAutofillClient& client() { return client_; }
  EntityDataManager& edm() { return *client().GetEntityDataManager(); }
  MockSyncService& sync_service() { return sync_service_; }

 private:
  base::test::ScopedFeatureList feature_list_;
  base::test::TaskEnvironment task_environment_;
  AutofillWebDataServiceTestHelper webdata_helper_{
      std::make_unique<EntityTable>()};
  NiceMock<MockSyncService> sync_service_;
  TestAutofillClient client_;
};

// Tests that IsAutofillAiEntityTypeBlockedByPolicy correctly maps entity
// schemas to enterprise policy categories.
TEST_F(AutofillAiPermissionUtilsTest, IsAutofillAiEntityTypeBlockedByPolicy) {
  const GURL kUrl("https://example.com");

  EXPECT_FALSE(IsAutofillAiEntityTypeBlockedByPolicy(
      client(), kUrl, EntityType(EntityTypeName::kPassport)));

  client().SetAutofillTypeBlockedByPolicy(
      AutofillClient::AutofillPolicyDataCategory::kIdentityDocs, true);
  EXPECT_TRUE(IsAutofillAiEntityTypeBlockedByPolicy(
      client(), kUrl, EntityType(EntityTypeName::kPassport)));
  EXPECT_FALSE(IsAutofillAiEntityTypeBlockedByPolicy(
      client(), kUrl, EntityType(EntityTypeName::kVehicle)));

  client().SetAutofillTypeBlockedByPolicy(
      AutofillClient::AutofillPolicyDataCategory::kTravel, true);
  EXPECT_TRUE(IsAutofillAiEntityTypeBlockedByPolicy(
      client(), kUrl, EntityType(EntityTypeName::kVehicle)));
}

class AutofillAiMayPerformActionTest
    : public AutofillAiPermissionUtilsTest,
      public ::testing::WithParamInterface<AutofillAiAction> {
 public:
  AutofillAiMayPerformActionTest() {
    client().GetSyncService()->GetUserSettings()->SetSelectedType(
        syncer::UserSelectableType::kPayments, true);
    ON_CALL(sync_service(), GetActiveDataTypes())
        .WillByDefault(Return(syncer::DataTypeSet{syncer::AUTOFILL_VALUABLE}));
  }
};

// Verifies that the test fixture sets up the client so that everything but
// Wallet data sharing promotion is permitted.
TEST_P(AutofillAiMayPerformActionTest, ActionsWhenEnabled) {
  constexpr auto kForbiddenActions =
      DenseSet({AutofillAiAction::kWalletDataSharingPromotion});
  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)),
      !kForbiddenActions.contains(GetParam()));
}

// Tests that `kAutofillAiWithDataSchema` is a requirement for all actions.
TEST_P(AutofillAiMayPerformActionTest, ReturnsFalseWhenMainFeatureIsOff) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAutofillAiWithDataSchema);

  EXPECT_FALSE(MayPerformAutofillAiAction(client(), GetParam()));
}

// Tests that transparency actions are allowed even when the main feature is off
// if data is saved.
TEST_P(AutofillAiMayPerformActionTest,
       TransparencyActionsAllowedWhenMainFeatureIsOff) {
  AddEntity();
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAutofillAiWithDataSchema);

  const bool is_transparency_action =
      GetParam() == AutofillAiAction::kEditAndDeleteEntityInstanceInSettings ||
      GetParam() == AutofillAiAction::kListEntityInstancesInSettings;
  EXPECT_EQ(MayPerformAutofillAiAction(client(), GetParam()),
            is_transparency_action);
}

// Tests that the server model cannot be run and its cache cannot be used if
// `kAutofillAiServerModel` is disabled.
TEST_P(AutofillAiMayPerformActionTest, ModelFeatureOff) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAutofillAiServerModel);

  constexpr auto kForbiddenActions =
      DenseSet({AutofillAiAction::kServerClassificationModel,
                AutofillAiAction::kUseCachedServerClassificationModelResults,
                AutofillAiAction::kWalletDataSharingPromotion});
  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)),
      !kForbiddenActions.contains(GetParam()));
}

// Tests that the server model cache cannot be used if the feature parameter
// governing it is false.
TEST_P(AutofillAiMayPerformActionTest, FeatureParamForModelCacheUseOff) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kAutofillAiServerModel,
        {{"autofill_ai_model_use_cache_results", "false"}}}},
      {});

  // The opt-in IPH cannot be run either since we simulate a state in which the
  // user has opted into the feature.
  constexpr auto kForbiddenActions =
      DenseSet({AutofillAiAction::kUseCachedServerClassificationModelResults,
                AutofillAiAction::kWalletDataSharingPromotion});
  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)),
      !kForbiddenActions.contains(GetParam()));
}

// Tests that the AutofillAI enterprise policy only contains MQLS logging and
// online model calls. Note that opt-ins are not allowed either, since opting in
// would enable the aforementioned operations, which are not allowed per
// enterprise policy.
TEST_P(AutofillAiMayPerformActionTest,
       ActionsWhenAutofillAiEnterprisePolicyDisabled) {
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  base::test::ScopedFeatureList feature_list{
      features::kAutofillAiAvailableByDefault};
#endif
  client().GetPrefs()->SetInteger(
      optimization_guide::prefs::
          kAutofillPredictionImprovementsEnterprisePolicyAllowed,
      kAutofillPredictionSettingsDisable);
  constexpr auto kAllowedActions =
      DenseSet({AutofillAiAction::kAddLocalEntityInstanceInSettings,
                AutofillAiAction::kCrowdsourcingVote,
                AutofillAiAction::kEditAndDeleteEntityInstanceInSettings,
                AutofillAiAction::kFilling, AutofillAiAction::kImport,
                AutofillAiAction::kListEntityInstancesInSettings,
                AutofillAiAction::kUseCachedServerClassificationModelResults,
                AutofillAiAction::kAmbientAutofill,
                AutofillAiAction::kTypeSupportsAmbientAutofillData});
  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)),
      kAllowedActions.contains(GetParam()));
}

// Tests that no action is permitted if address Autofill is disabled and no data
// is saved in the EntityDataManager.
TEST_P(AutofillAiMayPerformActionTest, ActionsWhenAddressAutofillDisabled) {
  client().SetAutofillProfileEnabled(false);
  EXPECT_FALSE(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)));
}

// Tests that listing, editing and removing entities is permitted if address
// Autofill is disabled and there is data is saved in the EntityDataManager.
TEST_P(AutofillAiMayPerformActionTest,
       ActionsWhenAddressAutofillDisabledWithDataSaved) {
  AddEntity();
  client().SetAutofillProfileEnabled(false);
  const bool is_allowed =
      GetParam() == AutofillAiAction::kEditAndDeleteEntityInstanceInSettings ||
      GetParam() == AutofillAiAction::kListEntityInstancesInSettings;
  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)),
      is_allowed);
}

// Verifies that only MQLS logging and online model calls require an opt-in.
TEST_P(AutofillAiMayPerformActionTest, ActionsWhenNotOptedIntoAutofillAi) {
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  base::test::ScopedFeatureList feature_list{
      features::kAutofillAiAvailableByDefault};
#endif
  SetAutofillAiOptInStatus(client(), AutofillAiOptInStatus::kOptedOut);
  constexpr auto kAllowedActions =
      DenseSet({AutofillAiAction::kAddLocalEntityInstanceInSettings,
                AutofillAiAction::kCrowdsourcingVote,
                AutofillAiAction::kEditAndDeleteEntityInstanceInSettings,
                AutofillAiAction::kFilling, AutofillAiAction::kImport,
                AutofillAiAction::kListEntityInstancesInSettings,
                AutofillAiAction::kOptIn,
                AutofillAiAction::kUseCachedServerClassificationModelResults,
                AutofillAiAction::kAmbientAutofill,
                AutofillAiAction::kTypeSupportsAmbientAutofillData});
  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)),
      kAllowedActions.contains(GetParam()));
}

#if !BUILDFLAG(IS_CHROMEOS)  // Signing out does not work on ChromeOS.
// Tests that every action other than listing and editing data requires the user
// to be signed in.
TEST_P(AutofillAiMayPerformActionTest, SignedOut) {
  AddEntity();
  client().identity_test_environment().ClearPrimaryAccount();
  std::string debug_message;
  const bool is_allowed =
      GetParam() == AutofillAiAction::kEditAndDeleteEntityInstanceInSettings ||
      GetParam() == AutofillAiAction::kListEntityInstancesInSettings;

  EXPECT_EQ(MayPerformAutofillAiAction(client(), GetParam(), std::nullopt,
                                       &debug_message),
            is_allowed);

  if (!is_allowed) {
    EXPECT_EQ(debug_message, "User not signed into Chrome.");
  }
}

TEST_P(AutofillAiMayPerformActionTest, SignInPending) {
  AddEntity();
  client().identity_test_environment().ClearPrimaryAccount();
  AccountInfo account =
      client().identity_test_environment().MakePrimaryAccountAvailable(
          "test@example.com", signin::ConsentLevel::kSignin);

  client()
      .identity_test_environment()
      .UpdatePersistentErrorOfRefreshTokenForAccount(
          account.GetAccountId(),
          GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
              GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN));

  std::string debug_message;
  const bool is_allowed =
      GetParam() == AutofillAiAction::kEditAndDeleteEntityInstanceInSettings ||
      GetParam() == AutofillAiAction::kListEntityInstancesInSettings;

  EXPECT_EQ(MayPerformAutofillAiAction(client(), GetParam(), std::nullopt,
                                       &debug_message),
            is_allowed);

  if (!is_allowed) {
    EXPECT_EQ(debug_message, "User's sign-in is in a persistent error state.");
  }
}

#endif  // !BUILDFLAG(IS_CHROMEOS)

// Tests that the check whether a client can use model execution features is
// ignored.
TEST_P(AutofillAiMayPerformActionTest, CapabilityCheckIgnored) {
  AddEntity();
  client().SetCanUseModelExecutionFeatures(false);
  constexpr auto kForbiddenActions =
      DenseSet({AutofillAiAction::kWalletDataSharingPromotion});
  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)),
      !kForbiddenActions.contains(GetParam()));
}

// Tests that only filling and cache use are allowed off-the-record.
TEST_P(AutofillAiMayPerformActionTest, OffTheRecord) {
  client().set_is_off_the_record(true);
  const bool is_allowed =
      GetParam() == AutofillAiAction::kFilling ||
      GetParam() ==
          AutofillAiAction::kUseCachedServerClassificationModelResults;
  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)),
      is_allowed);
}

TEST_P(AutofillAiMayPerformActionTest, CountryCode) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAutofillAiIgnoreGeoIp);
  client().SetVariationConfigCountryCode(GeoIpCountryCode("DE"));
  EXPECT_FALSE(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)));
}

// Tests that if `kAutofillAiIgnoreGeoIp` and an allowlist is set, the feature
// is enabled in countries on the allowlist.
TEST_P(AutofillAiMayPerformActionTest, CountryCodeWithAllowlist) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kAutofillAiIgnoreGeoIp,
      {{"autofill_ai_geo_ip_allowlist", "BR,MX"}});

  client().SetVariationConfigCountryCode(GeoIpCountryCode("DE"));
  EXPECT_FALSE(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)));

  constexpr auto kForbiddenActions =
      DenseSet({AutofillAiAction::kWalletDataSharingPromotion});
  client().SetVariationConfigCountryCode(GeoIpCountryCode("BR"));
  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)),
      !kForbiddenActions.contains(GetParam()));

  client().SetVariationConfigCountryCode(GeoIpCountryCode("MX"));
  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)),
      !kForbiddenActions.contains(GetParam()));
}

// Tests that if `kAutofillAiIgnoreGeoIp` and a blocklist is set, the feature
// is disabled only in the countries on the allowlist.
TEST_P(AutofillAiMayPerformActionTest, CountryCodeWithBlocklist) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kAutofillAiIgnoreGeoIp,
      {{"autofill_ai_geo_ip_blocklist", "FR,MX,CA"}});

  client().SetVariationConfigCountryCode(GeoIpCountryCode("FR"));
  EXPECT_FALSE(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)));

  client().SetVariationConfigCountryCode(GeoIpCountryCode("MX"));
  EXPECT_FALSE(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)));

  client().SetVariationConfigCountryCode(GeoIpCountryCode("CA"));
  EXPECT_FALSE(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)));

  constexpr auto kForbiddenActions =
      DenseSet({AutofillAiAction::kWalletDataSharingPromotion});
  client().SetVariationConfigCountryCode(GeoIpCountryCode("DE"));
  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)),
      !kForbiddenActions.contains(GetParam()));

  client().SetVariationConfigCountryCode(GeoIpCountryCode("US"));
  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)),
      !kForbiddenActions.contains(GetParam()));
}

// Tests that users can edit stored data even if their GeoIP is on the
// blocklist.
TEST_P(AutofillAiMayPerformActionTest, CountryCodeWithBlocklistAndSavedData) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kAutofillAiIgnoreGeoIp,
      {{"autofill_ai_geo_ip_blocklist", "IN"}});

  AddEntity();
  client().SetVariationConfigCountryCode(GeoIpCountryCode("IN"));
  const bool is_allowed =
      GetParam() == AutofillAiAction::kEditAndDeleteEntityInstanceInSettings ||
      GetParam() == AutofillAiAction::kListEntityInstancesInSettings;
  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)),
      is_allowed);
}

// Tests that every GeoIP is permitted if `kAutofillAiIgnoreGeoIp` is enabled
// and no blocklist or allowlist is set.
TEST_P(AutofillAiMayPerformActionTest, IgnoreGeoIp) {
  base::test::ScopedFeatureList feature_list{features::kAutofillAiIgnoreGeoIp};

  constexpr auto kForbiddenActions =
      DenseSet({AutofillAiAction::kWalletDataSharingPromotion});
  client().SetVariationConfigCountryCode(GeoIpCountryCode("DE"));
  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)),
      !kForbiddenActions.contains(GetParam()));

  client().SetVariationConfigCountryCode(GeoIpCountryCode("IT"));
  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)),
      !kForbiddenActions.contains(GetParam()));

  client().SetVariationConfigCountryCode(GeoIpCountryCode("US"));
  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)),
      !kForbiddenActions.contains(GetParam()));
}

// Tests that the blocklist has priority over the allowlist.
TEST_P(AutofillAiMayPerformActionTest, IgnoreGeoIpBlocklistAndAllowlist) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kAutofillAiIgnoreGeoIp,
      {{"autofill_ai_geo_ip_blocklist", "IN"},
       {"autofill_ai_geo_ip_allowlist", "IN"}});

  client().SetVariationConfigCountryCode(GeoIpCountryCode("IN"));
  EXPECT_FALSE(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)));
}

TEST_P(AutofillAiMayPerformActionTest, AppLocale) {
  client().set_app_locale(base::i18n::GetKnownLanguageTag("de-DE"));

  constexpr auto kForbiddenActions =
      DenseSet({AutofillAiAction::kWalletDataSharingPromotion});
  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)),
      !kForbiddenActions.contains(GetParam()));
}

// Tests that Wallet-related actions are not available on non-supported
// countries.
TEST_P(AutofillAiMayPerformActionTest, kWalletSupportedCountries) {
  base::test::ScopedFeatureList feature_list{features::kAutofillAiIgnoreGeoIp};
  // Wallet is not supported in India.
  client().SetVariationConfigCountryCode(GeoIpCountryCode("IN"));
  constexpr auto kForbiddenActions =
      DenseSet({AutofillAiAction::kImportToWallet,
                AutofillAiAction::kWalletDataSharingPromotion});
  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)),
      !kForbiddenActions.contains(GetParam()));
}

// Tests that if the Wallet public pass data sharing setting is turned off, the
// Wallet data sharing promotion can be shown.
TEST_P(AutofillAiMayPerformActionTest, WalletPublicPassDataSharingOff) {
  client().SetWalletPublicPassStorageEnabled(false);

  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)),
      true);
}

// Tests that if the Wallet public pass data sharing setting is turned off and
// the country is not supported by Wallet, the data sharing promotion is not
// allowed.
TEST_P(AutofillAiMayPerformActionTest,
       WalletPublicPassDataSharingOffUnsupportedCountry) {
  client().SetWalletPublicPassStorageEnabled(false);
  client().SetVariationConfigCountryCode(GeoIpCountryCode("IN"));

  constexpr auto kForbiddenActions =
      DenseSet({AutofillAiAction::kWalletDataSharingPromotion});
  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), GetParam(), EntityType(kPassport)),
      !kForbiddenActions.contains(GetParam()));
}
TEST_F(AutofillAiPermissionUtilsTest, kTypeSupportsAmbientAutofillData) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::debug::kAutofillAiForceOptIn);

  client().set_personal_context_eligibility_state(
      personal_context::PersonalContextEligibilityState::kEligible);
  for (const EntityTypeName type :
       {kPassport, kDriversLicense, kNationalIdCard, kFlightReservation,
        kShipment, kOrder, kVehicle}) {
    EXPECT_TRUE(MayPerformAutofillAiAction(
        client(), AutofillAiAction::kTypeSupportsAmbientAutofillData,
        EntityType(type)));
  }
  for (const EntityTypeName type : {kRedressNumber, kKnownTravelerNumber}) {
    std::string debug_message;
    EXPECT_FALSE(MayPerformAutofillAiAction(
        client(), AutofillAiAction::kTypeSupportsAmbientAutofillData,
        EntityType(type), &debug_message));
    EXPECT_EQ(
        debug_message,
        "Entity type is not supported by Ambient Autofill feature param.");
  }

  // Without device re-auth, SPII types (Passport, Driver's license, National ID
  // card) are not supported, but non-SPII types (Flight reservation, Shipment,
  // Order, Vehicle) are.
  edm().SetReauthAvailability(false);
  for (const EntityTypeName type :
       {kFlightReservation, kShipment, kOrder, kVehicle}) {
    EXPECT_TRUE(MayPerformAutofillAiAction(
        client(), AutofillAiAction::kTypeSupportsAmbientAutofillData,
        EntityType(type)));
  }
  for (const EntityTypeName type :
       {kPassport, kDriversLicense, kNationalIdCard}) {
    std::string debug_message;
    EXPECT_FALSE(MayPerformAutofillAiAction(
        client(), AutofillAiAction::kTypeSupportsAmbientAutofillData,
        EntityType(type), &debug_message));
    EXPECT_EQ(debug_message, "Reauth is not available for SPII entity type.");
  }
}

TEST_F(AutofillAiPermissionUtilsTest,
       kTypeSupportsAmbientAutofillData_ParamOverrides) {
  client().set_personal_context_eligibility_state(
      personal_context::PersonalContextEligibilityState::kEligible);

  // Overriding supported types using string names and dedicated feature flags.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{features::kAutofillAmbientAutofill,
          {{"ambient_autofill_supported_entity_types", "Flight Reservation"}}},
         {personal_context::features::kAutofillAmbientAutofillPassport, {}},
         {personal_context::features::kAutofillAmbientAutofillDriversLicense,
          {}}},
        {});

    EXPECT_TRUE(MayPerformAutofillAiAction(
        client(), AutofillAiAction::kTypeSupportsAmbientAutofillData,
        EntityType(kPassport)));
    EXPECT_TRUE(MayPerformAutofillAiAction(
        client(), AutofillAiAction::kTypeSupportsAmbientAutofillData,
        EntityType(kFlightReservation)));
    EXPECT_TRUE(MayPerformAutofillAiAction(
        client(), AutofillAiAction::kTypeSupportsAmbientAutofillData,
        EntityType(kDriversLicense)));

    EXPECT_FALSE(MayPerformAutofillAiAction(
        client(), AutofillAiAction::kTypeSupportsAmbientAutofillData,
        EntityType(kKnownTravelerNumber)));
    EXPECT_FALSE(MayPerformAutofillAiAction(
        client(), AutofillAiAction::kTypeSupportsAmbientAutofillData,
        EntityType(kNationalIdCard)));
    EXPECT_FALSE(MayPerformAutofillAiAction(
        client(), AutofillAiAction::kTypeSupportsAmbientAutofillData,
        EntityType(kVehicle)));
    EXPECT_FALSE(MayPerformAutofillAiAction(
        client(), AutofillAiAction::kTypeSupportsAmbientAutofillData,
        EntityType(kShipment)));
    EXPECT_FALSE(MayPerformAutofillAiAction(
        client(), AutofillAiAction::kTypeSupportsAmbientAutofillData,
        EntityType(kOrder)));
    EXPECT_FALSE(MayPerformAutofillAiAction(
        client(), AutofillAiAction::kTypeSupportsAmbientAutofillData,
        EntityType(kRedressNumber)));
  }
}

TEST_F(AutofillAiPermissionUtilsTest,
       GetAutofillAmbientAutofillSupportedEntityTypes) {
  // Test fixture default configuration.
  EXPECT_EQ(
      GetAutofillAmbientAutofillSupportedEntityTypes(),
      (DenseSet<EntityType>{EntityType(kPassport), EntityType(kDriversLicense),
                            EntityType(kVehicle), EntityType(kNationalIdCard),
                            EntityType(kFlightReservation), EntityType(kOrder),
                            EntityType(kShipment)}));

  // Empty configuration with dedicated flags disabled returns an empty set.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{features::kAutofillAmbientAutofill,
          {{features::kAutofillAmbientAutofillSupportedEntityTypes.name, ""}}}},
        {personal_context::features::kAutofillAmbientAutofillPassport,
         personal_context::features::kAutofillAmbientAutofillDriversLicense});
    EXPECT_TRUE(GetAutofillAmbientAutofillSupportedEntityTypes().empty());
  }

  // Parses valid types, trims whitespace, and ignores unknown types or empty
  // tokens.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{features::kAutofillAmbientAutofill,
          {{features::kAutofillAmbientAutofillSupportedEntityTypes.name,
            " Passport , UnknownType,  Driver's license ,, Vehicle "}}}},
        {personal_context::features::kAutofillAmbientAutofillPassport,
         personal_context::features::kAutofillAmbientAutofillDriversLicense});
    EXPECT_EQ(GetAutofillAmbientAutofillSupportedEntityTypes(),
              (DenseSet<EntityType>{EntityType(kPassport),
                                    EntityType(kDriversLicense),
                                    EntityType(kVehicle)}));
  }

  // Dedicated flags separately control support for Passport and Driver's
  // license.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{features::kAutofillAmbientAutofill,
          {{features::kAutofillAmbientAutofillSupportedEntityTypes.name, ""}}},
         {personal_context::features::kAutofillAmbientAutofillPassport, {}}},
        {personal_context::features::kAutofillAmbientAutofillDriversLicense});
    EXPECT_EQ(GetAutofillAmbientAutofillSupportedEntityTypes(),
              DenseSet<EntityType>{EntityType(kPassport)});
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{features::kAutofillAmbientAutofill,
          {{features::kAutofillAmbientAutofillSupportedEntityTypes.name, ""}}},
         {personal_context::features::kAutofillAmbientAutofillDriversLicense,
          {}}},
        {personal_context::features::kAutofillAmbientAutofillPassport});
    EXPECT_EQ(GetAutofillAmbientAutofillSupportedEntityTypes(),
              DenseSet<EntityType>{EntityType(kDriversLicense)});
  }
}

TEST_F(AutofillAiPermissionUtilsTest, kAmbientAutofill) {
  client().set_personal_context_eligibility_state(
      personal_context::PersonalContextEligibilityState::kEligible);
  EXPECT_TRUE(
      MayPerformAutofillAiAction(client(), AutofillAiAction::kAmbientAutofill));

  client().set_personal_context_eligibility_state(
      personal_context::PersonalContextEligibilityState::kDisabledNotEligible);
  std::string debug_message;
  EXPECT_FALSE(MayPerformAutofillAiAction(client(),
                                          AutofillAiAction::kAmbientAutofill,
                                          std::nullopt, &debug_message));
  EXPECT_EQ(debug_message,
            "PersonalContextEligibilityService state is not eligible.");
}

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
TEST_F(AutofillAiPermissionUtilsTest, AmbientAutofillFillingRequiresOptIn) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAutofillAiAvailableByDefault);

  client().set_personal_context_eligibility_state(
      personal_context::PersonalContextEligibilityState::kEligible);

  // Opted out.
  SetAutofillAiOptInStatus(client(), AutofillAiOptInStatus::kOptedOut);
  EXPECT_FALSE(
      MayPerformAutofillAiAction(client(), AutofillAiAction::kAmbientAutofill));

  // Opted in.
  SetAutofillAiOptInStatus(client(), AutofillAiOptInStatus::kOptedIn);
  EXPECT_TRUE(
      MayPerformAutofillAiAction(client(), AutofillAiAction::kAmbientAutofill));
}
#endif

TEST_F(AutofillAiPermissionUtilsTest,
       AmbientAutofillRequiresPersonalContextPref) {
  client().set_personal_context_eligibility_state(
      personal_context::PersonalContextEligibilityState::kEligible);

  // Pref enabled by default in RegisterProfilePrefs.
  EXPECT_TRUE(
      MayPerformAutofillAiAction(client(), AutofillAiAction::kAmbientAutofill));
  EXPECT_TRUE(MayPerformAutofillAiAction(
      client(), AutofillAiAction::kTypeSupportsAmbientAutofillData,
      EntityType(kPassport)));
  EXPECT_TRUE(MayPerformAutofillAiAction(
      client(), AutofillAiAction::kShowAmbientAutofillInSettings));

  // Disable pref.
  client().GetPrefs()->SetBoolean(
      personal_context::prefs::kPersonalContextInAutofillSettingsToggleStatus,
      false);
  std::string debug_message;
  EXPECT_FALSE(MayPerformAutofillAiAction(client(),
                                          AutofillAiAction::kAmbientAutofill,
                                          std::nullopt, &debug_message));
  EXPECT_EQ(debug_message,
            "Personal Context toggle in Autofill settings is disabled.");
  debug_message.clear();
  EXPECT_FALSE(MayPerformAutofillAiAction(
      client(), AutofillAiAction::kTypeSupportsAmbientAutofillData,
      EntityType(kPassport), &debug_message));
  EXPECT_EQ(debug_message,
            "Personal Context toggle in Autofill settings is disabled.");
  EXPECT_TRUE(MayPerformAutofillAiAction(
      client(), AutofillAiAction::kShowAmbientAutofillInSettings));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    AutofillAiMayPerformActionTest,
    Values(AutofillAiAction::kAddLocalEntityInstanceInSettings,
           AutofillAiAction::kCrowdsourcingVote,
           AutofillAiAction::kEditAndDeleteEntityInstanceInSettings,
           AutofillAiAction::kFilling,
           AutofillAiAction::kImport,
           AutofillAiAction::kListEntityInstancesInSettings,
           AutofillAiAction::kLogToMqls,
           AutofillAiAction::kOptIn,
           AutofillAiAction::kServerClassificationModel,
           AutofillAiAction::kUseCachedServerClassificationModelResults,
           AutofillAiAction::kWalletDataSharingPromotion,
           AutofillAiAction::kAmbientAutofill,
           AutofillAiAction::kTypeSupportsAmbientAutofillData),
    GetTestSuffix);

#if !BUILDFLAG(IS_CHROMEOS)  // Signing out does not work on ChromeOS.
// Tests that opt-in status is tied to a GAIA id.
TEST_F(AutofillAiPermissionUtilsTest, OptInStatus) {
  const std::string initial_email =
      client()
          .GetIdentityManager()
          ->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
          .email;
  const std::string other_email = "something_else@gmail.com";
  ASSERT_NE(initial_email, other_email);

  // The initially signed in account is opted in.
  EXPECT_TRUE(GetAutofillAiOptInStatus(client()));

  client().identity_test_environment().ClearPrimaryAccount();
  EXPECT_FALSE(GetAutofillAiOptInStatus(client()));

  // After signing in with a different account, the opt-in is gone.
  client().identity_test_environment().MakePrimaryAccountAvailable(
      other_email, signin::ConsentLevel::kSignin);
  client().SetCanUseModelExecutionFeatures(true);
  EXPECT_FALSE(GetAutofillAiOptInStatus(client()));
  EXPECT_TRUE(
      SetAutofillAiOptInStatus(client(), AutofillAiOptInStatus::kOptedIn));
  EXPECT_TRUE(GetAutofillAiOptInStatus(client()));

  // Switch back to the old account and the old opt-in is back.
  client().identity_test_environment().ClearPrimaryAccount();
  EXPECT_FALSE(GetAutofillAiOptInStatus(client()));
  client().identity_test_environment().MakePrimaryAccountAvailable(
      initial_email, signin::ConsentLevel::kSignin);
  client().SetCanUseModelExecutionFeatures(true);
  EXPECT_TRUE(GetAutofillAiOptInStatus(client()));

  // Setting it to `false` works as well.
  EXPECT_TRUE(
      SetAutofillAiOptInStatus(client(), AutofillAiOptInStatus::kOptedOut));
  EXPECT_FALSE(GetAutofillAiOptInStatus(client()));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(AutofillAiPermissionUtilsTest, OptInStatusWithUsePrivateAi) {
  base::test::ScopedFeatureList feature_list{features::kAutofillAiUsePrivateAi};
  base::HistogramTester histogram_tester;

  // By default, opt-in status is false.
  EXPECT_FALSE(GetAutofillAiOptInStatus(client()));

  // `SetAutofillAiOptInStatus` with `kOptedIn` sets both the opt-in pref and
  // notice shown timestamp.
  EXPECT_TRUE(
      SetAutofillAiOptInStatus(client(), AutofillAiOptInStatus::kOptedIn));
  EXPECT_TRUE(GetAutofillAiOptInStatus(client()));
  EXPECT_FALSE(
      client()
          .GetPrefs()
          ->GetTime(prefs::kAutofillAiPrivateInferenceNoticeShownTimestamp)
          .is_null());

  // `SetAutofillAiOptInStatus` with `kOptedOut` sets
  // `kAutofillAiPrivateInferenceOptInStatus` to false.
  EXPECT_TRUE(
      SetAutofillAiOptInStatus(client(), AutofillAiOptInStatus::kOptedOut));
  EXPECT_FALSE(GetAutofillAiOptInStatus(client()));

  histogram_tester.ExpectBucketCount("Autofill.Ai.OptIn.Change",
                                     AutofillAiOptInStatus::kOptedIn, 1);
  histogram_tester.ExpectBucketCount("Autofill.Ai.OptIn.Change",
                                     AutofillAiOptInStatus::kOptedOut, 1);
}

TEST_F(AutofillAiPermissionUtilsTest,
       UsersCannotOptInIfAutofillForAddressesIsDisabled) {
  EXPECT_TRUE(MayPerformAutofillAiAction(client(), AutofillAiAction::kOptIn,
                                         std::nullopt));
  client().GetPrefs()->SetBoolean(prefs::kAutofillProfileEnabled, false);
  EXPECT_FALSE(MayPerformAutofillAiAction(client(), AutofillAiAction::kOptIn,
                                          std::nullopt));
}

TEST_F(
    AutofillAiPermissionUtilsTest,
    UsersCanOptInIfAutofillForAddressesIsDisabledWhenEnterprisePolicyEnabled) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableAutofillSettingsEnterprisePolicy};
  ASSERT_TRUE(MayPerformAutofillAiAction(client(), AutofillAiAction::kOptIn,
                                         std::nullopt));
  client().GetPrefs()->SetBoolean(prefs::kAutofillProfileEnabled, false);
  EXPECT_TRUE(MayPerformAutofillAiAction(client(), AutofillAiAction::kOptIn,
                                         std::nullopt));
}

// Tests that changes to the opt-in status are recorded in metrics.
TEST_F(AutofillAiPermissionUtilsTest, OptInStatusMetrics) {
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(GetAutofillAiOptInStatus(client()));

  using enum AutofillAiOptInStatus;
  EXPECT_TRUE(SetAutofillAiOptInStatus(client(), kOptedOut));
  histogram_tester.ExpectUniqueSample("Autofill.Ai.OptIn.Change", kOptedOut, 1);

  EXPECT_TRUE(SetAutofillAiOptInStatus(client(), kOptedIn));
  EXPECT_THAT(histogram_tester.GetAllSamples("Autofill.Ai.OptIn.Change"),
              BucketsAre(Bucket(kOptedIn, 1), Bucket(kOptedOut, 1)));

  EXPECT_TRUE(SetAutofillAiOptInStatus(client(), kOptedOut));
  EXPECT_THAT(histogram_tester.GetAllSamples("Autofill.Ai.OptIn.Change"),
              BucketsAre(Bucket(kOptedIn, 1), Bucket(kOptedOut, 2)));
}

TEST_F(AutofillAiPermissionUtilsTest, IsAutofillAiDisabledByEnterprisePolicy) {
  using optimization_guide::EnterprisePolicyValue;

  // Enabled (kAllow = 0).
  client().GetPrefs()->SetInteger(
      optimization_guide::prefs::
          kAutofillPredictionImprovementsEnterprisePolicyAllowed,
      static_cast<int>(EnterprisePolicyValue::kAllow));
  EXPECT_FALSE(IsAutofillAiDisabledByEnterprisePolicy(client().GetPrefs()));

  // Enabled without logging (kAllowWithoutLogging = 1).
  client().GetPrefs()->SetInteger(
      optimization_guide::prefs::
          kAutofillPredictionImprovementsEnterprisePolicyAllowed,
      static_cast<int>(EnterprisePolicyValue::kAllowWithoutLogging));
  EXPECT_FALSE(IsAutofillAiDisabledByEnterprisePolicy(client().GetPrefs()));

  // Disabled (kDisable = 2).
  client().GetPrefs()->SetInteger(
      optimization_guide::prefs::
          kAutofillPredictionImprovementsEnterprisePolicyAllowed,
      static_cast<int>(EnterprisePolicyValue::kDisable));
  EXPECT_TRUE(IsAutofillAiDisabledByEnterprisePolicy(client().GetPrefs()));
}

TEST_F(AutofillAiPermissionUtilsTest, IsAutofillAiAllowedByEnterprisePolicy) {
  using optimization_guide::EnterprisePolicyValue;

  // Enabled (kAllow = 0).
  client().GetPrefs()->SetInteger(
      optimization_guide::prefs::
          kAutofillPredictionImprovementsEnterprisePolicyAllowed,
      static_cast<int>(EnterprisePolicyValue::kAllow));
  EXPECT_TRUE(IsAutofillAiAllowedByEnterprisePolicy(client().GetPrefs()));

  // Enabled without logging (kAllowWithoutLogging = 1).
  client().GetPrefs()->SetInteger(
      optimization_guide::prefs::
          kAutofillPredictionImprovementsEnterprisePolicyAllowed,
      static_cast<int>(EnterprisePolicyValue::kAllowWithoutLogging));
  EXPECT_FALSE(IsAutofillAiAllowedByEnterprisePolicy(client().GetPrefs()));

  // Disabled (kDisable = 2).
  client().GetPrefs()->SetInteger(
      optimization_guide::prefs::
          kAutofillPredictionImprovementsEnterprisePolicyAllowed,
      static_cast<int>(EnterprisePolicyValue::kDisable));
  EXPECT_FALSE(IsAutofillAiAllowedByEnterprisePolicy(client().GetPrefs()));
}

// Tests that the prefs affect MayPerformAutofillAiAction() for kFilling and
// kImport. The `bool` parameters are the pref values.
class AutofillAiMayPerformFillOrImportTest
    : public AutofillAiPermissionUtilsTest,
      public testing::WithParamInterface<
          std::tuple<AutofillAiAction, bool, bool, bool>> {
 public:
  AutofillAiAction action() const { return std::get<0>(GetParam()); }
  bool identity_entities_enabled() const { return std::get<1>(GetParam()); }
  bool travel_entities_enabled() const { return std::get<2>(GetParam()); }
  bool shopping_entities_enabled() const { return std::get<3>(GetParam()); }

  void SetUp() override {
    AutofillAiPermissionUtilsTest::SetUp();
    client().GetPrefs()->SetBoolean(prefs::kAutofillAiIdentityEntitiesEnabled,
                                    identity_entities_enabled());
    client().GetPrefs()->SetBoolean(prefs::kAutofillAiTravelEntitiesEnabled,
                                    travel_entities_enabled());
    client().GetPrefs()->SetBoolean(prefs::kAutofillAiShoppingEntitiesEnabled,
                                    shopping_entities_enabled());
  }
};

INSTANTIATE_TEST_SUITE_P(
    ,
    AutofillAiMayPerformFillOrImportTest,
    testing::Combine(testing::Values(AutofillAiAction::kFilling,
                                     AutofillAiAction::kImport),
                     testing::Bool(),
                     testing::Bool(),
                     testing::Bool()));

// Tests that MayPerformAutofillAiAction() depends on the given EntityType and
// the pref state.
TEST_P(AutofillAiMayPerformFillOrImportTest,
       PrefsAndEntityAffectMayPerformAutofillAiAction) {
  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), action(), EntityType(kPassport)),
      identity_entities_enabled());
  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), action(), EntityType(kVehicle)),
      travel_entities_enabled());
  EXPECT_EQ(MayPerformAutofillAiAction(client(), action(), EntityType(kOrder)),
            shopping_entities_enabled());
  EXPECT_EQ(
      MayPerformAutofillAiAction(client(), action(), EntityType(kShipment)),
      shopping_entities_enabled());
}

class AutofillAiMayPerformImportToWalletTest
    : public AutofillAiPermissionUtilsTest {
 public:
  AutofillAiMayPerformImportToWalletTest() {
    client().GetSyncService()->GetUserSettings()->SetSelectedType(
        syncer::UserSelectableType::kPayments, true);
    ON_CALL(sync_service(), GetActiveDataTypes())
        .WillByDefault(Return(syncer::DataTypeSet{syncer::AUTOFILL_VALUABLE}));
  }
};

TEST_F(AutofillAiMayPerformImportToWalletTest,
       ImportToWallet_TrueForVehicleWhenSyncingWallet) {
  client().SetWalletPublicPassStorageEnabled(true);
  EXPECT_TRUE(MayPerformAutofillAiAction(
      client(), AutofillAiAction::kImportToWallet, EntityType(kVehicle)));
}

TEST_F(AutofillAiMayPerformImportToWalletTest,
       ImportToWallet_FalseForVehicleWhenWalletPrefDisabled) {
  client().SetWalletPublicPassStorageEnabled(false);
  EXPECT_FALSE(MayPerformAutofillAiAction(
      client(), AutofillAiAction::kImportToWallet, EntityType(kVehicle)));
}

TEST_F(AutofillAiMayPerformImportToWalletTest,
       ImportToWallet_FalseForPrivatePassesIfFeatureIsOff) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAutofillAiWalletPrivatePasses);
  client().SetWalletPublicPassStorageEnabled(true);
  for (const EntityType entity_type : GetPrivatePasses()) {
    EXPECT_FALSE(MayPerformAutofillAiAction(
        client(), AutofillAiAction::kImportToWallet, entity_type))
        << entity_type;
  }
}

TEST_F(AutofillAiMayPerformImportToWalletTest,
       ImportToWallet_TrueForPrivatePassIfFeatureIsOn) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillAiWalletPrivatePasses};
  client().SetWalletPublicPassStorageEnabled(true);
  for (const EntityType entity_type : GetPrivatePasses()) {
    EXPECT_TRUE(MayPerformAutofillAiAction(
        client(), AutofillAiAction::kImportToWallet, entity_type))
        << entity_type;
  }
}

TEST_F(AutofillAiMayPerformImportToWalletTest,
       ImportToWallet_TrueForPrivatePassIfPublicPassStorageIsDisabled) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillAiWalletPrivatePasses};
  client().SetWalletPublicPassStorageEnabled(false);
  for (const EntityType entity_type : GetPrivatePasses()) {
    EXPECT_TRUE(MayPerformAutofillAiAction(
        client(), AutofillAiAction::kImportToWallet, entity_type))
        << entity_type;
  }
}

TEST_F(AutofillAiMayPerformImportToWalletTest,
       ImportToWallet_FalseForVehicleWhenFeatureIsOff) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillAiWalletVehicleRegistration);
  client().SetWalletPublicPassStorageEnabled(true);
  EXPECT_FALSE(MayPerformAutofillAiAction(
      client(), AutofillAiAction::kImportToWallet, EntityType(kVehicle)));
}

TEST_F(AutofillAiMayPerformImportToWalletTest,
       ImportToWallet_FalseWhenNotSyncingWallet) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillAiWalletPrivatePasses};
  client().GetSyncService()->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kPayments, false);
  client().SetWalletPublicPassStorageEnabled(true);
  EXPECT_FALSE(MayPerformAutofillAiAction(
      client(), AutofillAiAction::kImportToWallet, EntityType(kVehicle)));
  EXPECT_FALSE(MayPerformAutofillAiAction(
      client(), AutofillAiAction::kImportToWallet, EntityType(kPassport)));
}

TEST_F(AutofillAiMayPerformImportToWalletTest,
       ImportToWallet_FalseWhenAutofillValuableIsNotActive) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillAiWalletPrivatePasses};
  ON_CALL(sync_service(), GetActiveDataTypes())
      .WillByDefault(Return(syncer::DataTypeSet()));
  EXPECT_FALSE(MayPerformAutofillAiAction(
      client(), AutofillAiAction::kImportToWallet, EntityType(kVehicle)));
  EXPECT_FALSE(MayPerformAutofillAiAction(
      client(), AutofillAiAction::kImportToWallet, EntityType(kPassport)));
}

TEST_F(AutofillAiMayPerformImportToWalletTest,
       ImportToWallet_FalseForPrivatePassesForUnderagedUsers) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kAutofillAiWalletPrivatePasses},
      /*disabled_features=*/{
          features::kAutofillAiWalletPrivatePassesCapability});
  // Simulate that the can_use_model_execution_features() capability is false.
  client().SetCanUseModelExecutionFeatures(false);
  // Expect that Wallet imports for public passes are allowed.
  EXPECT_TRUE(MayPerformAutofillAiAction(
      client(), AutofillAiAction::kImportToWallet, EntityType(kVehicle)));
  // Expect that Wallet imports for private passes are not allowed.
  EXPECT_FALSE(MayPerformAutofillAiAction(
      client(), AutofillAiAction::kImportToWallet, EntityType(kPassport)));
}

TEST_F(AutofillAiMayPerformImportToWalletTest,
       ImportToWallet_FalseForAccountsWithoutWalletCapability) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kAutofillAiWalletPrivatePasses,
                            features::kAutofillAiWalletPrivatePassesCapability},
      /*disabled_features=*/{});
  // Simulate that the supports_wallet_private_passes_in_autofill() capability
  // is false.
  client().SetSupportsWalletPrivatePassesInAutofill(false);
  // Expect that Wallet imports for public passes are allowed.
  EXPECT_TRUE(MayPerformAutofillAiAction(
      client(), AutofillAiAction::kImportToWallet, EntityType(kVehicle)));
  // Expect that Wallet imports for private passes are not allowed.
  EXPECT_FALSE(MayPerformAutofillAiAction(
      client(), AutofillAiAction::kImportToWallet, EntityType(kPassport)));
}

TEST_F(AutofillAiMayPerformImportToWalletTest,
       ImportToWallet_FalseWithoutDeviceReauth) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillAiWalletPrivatePasses};
  edm().SetReauthAvailability(false);
  // Expect that for public passes the re-auth availability doesn't matter.
  EXPECT_TRUE(MayPerformAutofillAiAction(
      client(), AutofillAiAction::kImportToWallet, EntityType(kVehicle)));
  // Expect that imports of private passes are not allowed.
  EXPECT_FALSE(MayPerformAutofillAiAction(
      client(), AutofillAiAction::kImportToWallet, EntityType(kPassport)));
}

// Tests that `MayPerformAutofillAiAction()` returns `false` for `kImport` and
// `kImportToWallet` on private passes when
// `kAutofillRegionalizedPrivatePassesUxRefine` is enabled and the
// `must_show_equally_weighted_buttons_for_private_passes_in_autofill()`
// capability is `kUnknown`.
TEST_F(
    AutofillAiMayPerformImportToWalletTest,
    ImportAndImportToWallet_FalseForPrivatePassesIfButtonsCapabilityUnknown) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kAutofillAiWalletPrivatePasses,
       features::kAutofillRegionalizedPrivatePassesUxRefine},
      /*disabled_features=*/{});
  client().SetWalletPublicPassStorageEnabled(true);
  client().ResetAccountCapabilities();
  client().SetCanUseModelExecutionFeatures(true);
  client().SetSupportsWalletPrivatePassesInAutofill(true);

  // Expect that public pass import is allowed.
  EXPECT_TRUE(MayPerformAutofillAiAction(client(), AutofillAiAction::kImport,
                                         EntityType(kOrder)));
  EXPECT_TRUE(MayPerformAutofillAiAction(
      client(), AutofillAiAction::kImportToWallet, EntityType(kVehicle)));

  // Expect that all private pass imports are disallowed with the unknown
  // account capability.
  EXPECT_FALSE(MayPerformAutofillAiAction(client(), AutofillAiAction::kImport,
                                          EntityType(kPassport)));
  EXPECT_FALSE(MayPerformAutofillAiAction(
      client(), AutofillAiAction::kImportToWallet, EntityType(kPassport)));
  EXPECT_FALSE(MayPerformAutofillAiAction(client(),
                                          AutofillAiAction::kImportToWallet,
                                          EntityType(kDriversLicense)));
  EXPECT_FALSE(MayPerformAutofillAiAction(client(), AutofillAiAction::kImport,
                                          EntityType(kRedressNumber)));
}

// Tests that `Autofill.Ai.Import.CapabilityUnknown.EquallyWeightedButtons` is
// emitted only for `AutofillAiAction::kImport` on private passes when all
// non-capability import requirements are met.
TEST_F(AutofillAiMayPerformImportToWalletTest,
       Import_LogsButtonsCapabilityUnknownForPrivatePassesOnly) {
  constexpr std::string_view kHistogram =
      "Autofill.Ai.Import.CapabilityUnknown.EquallyWeightedButtons";
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kAutofillAiWalletPrivatePasses,
       features::kAutofillRegionalizedPrivatePassesUxRefine},
      /*disabled_features=*/{});
  client().SetWalletPublicPassStorageEnabled(true);

  {
    // Known capability (`false` by default in fixture) logs `false` on
    // `kImport`, and does not log on `kImportToWallet` or public passes.
    base::HistogramTester histogram_tester;
    EXPECT_TRUE(MayPerformAutofillAiAction(client(), AutofillAiAction::kImport,
                                           EntityType(kPassport)));
    EXPECT_TRUE(MayPerformAutofillAiAction(
        client(), AutofillAiAction::kImportToWallet, EntityType(kPassport)));
    EXPECT_TRUE(MayPerformAutofillAiAction(client(), AutofillAiAction::kImport,
                                           EntityType(kVehicle)));
    histogram_tester.ExpectUniqueSample(kHistogram, false, 1);
  }

  {
    // Off-the-record and disabled-pref checks short-circuit before capability
    // logging.
    base::HistogramTester histogram_tester;
    client().set_is_off_the_record(true);
    EXPECT_FALSE(MayPerformAutofillAiAction(client(), AutofillAiAction::kImport,
                                            EntityType(kPassport)));
    client().set_is_off_the_record(false);

    client().SetAutofillProfileEnabled(false);
    EXPECT_FALSE(MayPerformAutofillAiAction(client(), AutofillAiAction::kImport,
                                            EntityType(kPassport)));
    client().SetAutofillProfileEnabled(true);
    histogram_tester.ExpectTotalCount(kHistogram, 0);
  }

  {
    // Unknown capability logs `true` even though `kImport` returns `false`.
    client().ResetAccountCapabilities();
    client().SetCanUseModelExecutionFeatures(true);
    client().SetSupportsWalletPrivatePassesInAutofill(true);
    base::HistogramTester histogram_tester;
    EXPECT_FALSE(MayPerformAutofillAiAction(client(), AutofillAiAction::kImport,
                                            EntityType(kPassport)));
    histogram_tester.ExpectUniqueSample(kHistogram, true, 1);
  }
}

// Tests that equally weighted buttons are not shown when
// `kAutofillRegionalizedPrivatePassesUxRefine` is disabled.
TEST_F(AutofillAiPermissionUtilsTest,
       MustShowEquallyWeightedButtonsForPrivatePasses_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillRegionalizedPrivatePassesUxRefine);
  client().SetMustShowEquallyWeightedButtonsForPrivatePassesInAutofill(true);
  EXPECT_FALSE(MustShowEquallyWeightedButtonsForPrivatePasses(
      client().GetIdentityManager()));
}

// Tests that equally weighted buttons are shown when the account capability is
// true or unknown, and not shown when it is false or when `IdentityManager` is
// `nullptr`.
TEST_F(AutofillAiPermissionUtilsTest,
       MustShowEquallyWeightedButtonsForPrivatePasses_CapabilityValues) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillRegionalizedPrivatePassesUxRefine};
  EXPECT_FALSE(MustShowEquallyWeightedButtonsForPrivatePasses(nullptr));

  client().SetMustShowEquallyWeightedButtonsForPrivatePassesInAutofill(false);
  EXPECT_FALSE(MustShowEquallyWeightedButtonsForPrivatePasses(
      client().GetIdentityManager()));

  client().SetMustShowEquallyWeightedButtonsForPrivatePassesInAutofill(true);
  EXPECT_TRUE(MustShowEquallyWeightedButtonsForPrivatePasses(
      client().GetIdentityManager()));

  client().ResetAccountCapabilities();
  EXPECT_TRUE(MustShowEquallyWeightedButtonsForPrivatePasses(
      client().GetIdentityManager()));
}

// Tests that `MustShowEquallyWeightedButtons()` returns true only for
// private passes when `MustShowEquallyWeightedButtonsForPrivatePasses()` is
// true.
TEST_F(AutofillAiPermissionUtilsTest,
       MustShowEquallyWeightedButtons_EntityTypes) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillRegionalizedPrivatePassesUxRefine};

  client().SetMustShowEquallyWeightedButtonsForPrivatePassesInAutofill(true);
  EXPECT_TRUE(MustShowEquallyWeightedButtons(client().GetIdentityManager(),
                                             EntityType(kPassport)));
  EXPECT_FALSE(MustShowEquallyWeightedButtons(client().GetIdentityManager(),
                                              EntityType(kVehicle)));

  client().SetMustShowEquallyWeightedButtonsForPrivatePassesInAutofill(false);
  EXPECT_FALSE(MustShowEquallyWeightedButtons(client().GetIdentityManager(),
                                              EntityType(kPassport)));
  EXPECT_FALSE(MustShowEquallyWeightedButtons(client().GetIdentityManager(),
                                              EntityType(kVehicle)));
}

}  // namespace

}  // namespace autofill
