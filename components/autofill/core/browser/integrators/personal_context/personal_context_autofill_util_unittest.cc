// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/integrators/personal_context/personal_context_autofill_util.h"

#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "components/autofill/core/browser/data_manager/autofill_ai/entity_data_manager.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/webdata/autofill_ai/entity_table.h"
#include "components/autofill/core/browser/webdata/autofill_webdata_service_test_helper.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/optimization_guide/core/feature_registry/enterprise_policy_registry.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/personal_context/core/personal_context_eligibility_service.h"
#include "components/personal_context/core/personal_context_prefs.h"
#include "components/personal_context/core/personal_context_types.h"
#include "components/prefs/pref_service.h"
#include "components/subscription_eligibility/subscription_eligibility_prefs.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill {

namespace {

using personal_context::PersonalContextEligibilityService;
using personal_context::PersonalContextEligibilityState;
using ::testing::NiceMock;
using ::testing::Return;

class MockPersonalContextEligibilityService
    : public PersonalContextEligibilityService {
 public:
  MOCK_METHOD(void, AddObserver, (Observer*), (override));
  MOCK_METHOD(void, RemoveObserver, (Observer*), (override));
  MOCK_METHOD(bool, IsInitialized, (), (const, override));
  MOCK_METHOD(PersonalContextEligibilityState,
              GetEligibilityState,
              (),
              (override));
  MOCK_METHOD(bool, IsEligibleForEncryption, (), (const, override));
  MOCK_METHOD(
      std::optional<personal_context::PersonalContextNonEligibilityReason>,
      GetNonEligibilityReason,
      (),
      (const, override));
};

class PersonalContextAutofillUtilTest : public testing::Test {
 public:
  PersonalContextAutofillUtilTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {features::kAutofillAiWithDataSchema, {}},
        {features::kAutofillAiServerModel, {}},
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
        {features::kAutofillAiAvailableByDefault, {}},
#endif
        {features::kAutofillAmbientAutofill, {}},
    };
    scoped_feature_list_.InitWithFeaturesAndParameters(
        enabled_features,
        /*disabled_features=*/{});
    client_.GetPrefs()->registry()->RegisterIntegerPref(
        optimization_guide::prefs::kFindAndFillWithGeminiSettings,
        std::to_underlying(optimization_guide::EnterprisePolicyValue::kAllow));
    client_.GetPrefs()->SetInteger(
        subscription_eligibility::prefs::kAiSubscriptionTier, 1);
    client_.SetUpPrefsAndIdentityForAutofillAi();
    client_.set_entity_data_manager(std::make_unique<EntityDataManager>(
        client_.GetPrefs(), client_.GetIdentityManager(),
        /*sync_service=*/nullptr, webdata_helper_.autofill_webdata_service(),
        /*history_service=*/nullptr,
        /*personal_context_access_manager=*/nullptr,
        /*strike_database=*/nullptr,
        /*variation_country_code=*/GeoIpCountryCode("US")));
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  AutofillWebDataServiceTestHelper webdata_helper_{
      std::make_unique<EntityTable>()};
  NiceMock<MockPersonalContextEligibilityService> eligibility_service_;
  TestAutofillClient client_;
};

}  // namespace

TEST_F(PersonalContextAutofillUtilTest,
       ShouldShowPersonalContextAutofillSetting) {
  using enum PersonalContextEligibilityState;
  NiceMock<MockPersonalContextEligibilityService> service;

  auto check_state = [&](PersonalContextEligibilityState state) {
    ON_CALL(service, GetEligibilityState()).WillByDefault(Return(state));
    return ShouldShowPersonalContextAutofillSetting(client_, &service);
  };

  EXPECT_FALSE(check_state(kDisabledNotEligible));
  EXPECT_TRUE(check_state(kEligible));

  EXPECT_FALSE(ShouldShowPersonalContextAutofillSetting(
      client_, /*eligibility_service=*/nullptr));
}

TEST_F(PersonalContextAutofillUtilTest,
       ShouldShowPersonalContextAutofillSetting_AmbientAutofillDisabled) {
  NiceMock<MockPersonalContextEligibilityService> service;
  ON_CALL(service, GetEligibilityState())
      .WillByDefault(Return(PersonalContextEligibilityState::kEligible));

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAutofillAmbientAutofill);
  EXPECT_FALSE(ShouldShowPersonalContextAutofillSetting(client_, &service));
}

TEST_F(PersonalContextAutofillUtilTest,
       ShouldShowPersonalContextAutofillSetting_AmbientAutofillEnabled) {
  NiceMock<MockPersonalContextEligibilityService> service;
  ON_CALL(service, GetEligibilityState())
      .WillByDefault(Return(PersonalContextEligibilityState::kEligible));

  EXPECT_TRUE(ShouldShowPersonalContextAutofillSetting(client_, &service));
}

TEST_F(PersonalContextAutofillUtilTest,
       ShouldShowPersonalContextAmbientAutofillNotice) {
  // Without an eligibility service, the notice is not shown.
  EXPECT_FALSE(ShouldShowPersonalContextAmbientAutofillNotice(client_));

  client_.set_personal_context_eligibility_service(&eligibility_service_);

  // Test kEligible (and prefs true by default)
  EXPECT_CALL(eligibility_service_, GetEligibilityState())
      .WillOnce(Return(PersonalContextEligibilityState::kEligible));
  EXPECT_TRUE(ShouldShowPersonalContextAmbientAutofillNotice(client_));

  // Test kEligible (with pref false)
  EXPECT_CALL(eligibility_service_, GetEligibilityState())
      .WillOnce(Return(PersonalContextEligibilityState::kEligible));
  client_.GetPrefs()->SetBoolean(
      personal_context::prefs::
          kPersonalContextAmbientAutofillNoticeShouldBeShown,
      false);
  EXPECT_FALSE(ShouldShowPersonalContextAmbientAutofillNotice(client_));

  // Test kEligible (with the Autofill settings toggle off)
  EXPECT_CALL(eligibility_service_, GetEligibilityState())
      .WillOnce(Return(PersonalContextEligibilityState::kEligible));
  client_.GetPrefs()->SetBoolean(
      personal_context::prefs::
          kPersonalContextAmbientAutofillNoticeShouldBeShown,
      true);
  client_.GetPrefs()->SetBoolean(
      personal_context::prefs::kPersonalContextInAutofillSettingsToggleStatus,
      false);
  EXPECT_FALSE(ShouldShowPersonalContextAmbientAutofillNotice(client_));

  // Test kDisabledNotEligible (should be false)
  client_.GetPrefs()->SetBoolean(
      personal_context::prefs::
          kPersonalContextAmbientAutofillNoticeShouldBeShown,
      true);
  client_.GetPrefs()->SetBoolean(
      personal_context::prefs::kPersonalContextInAutofillSettingsToggleStatus,
      true);
  EXPECT_CALL(eligibility_service_, GetEligibilityState())
      .WillOnce(Return(PersonalContextEligibilityState::kDisabledNotEligible));
  EXPECT_FALSE(ShouldShowPersonalContextAmbientAutofillNotice(client_));
}

TEST_F(PersonalContextAutofillUtilTest,
       MarkPersonalContextAmbientAutofillNoticeAsAcknowledgedSetsPrefs) {
  client_.GetPrefs()->SetBoolean(
      personal_context::prefs::
          kPersonalContextAmbientAutofillNoticeShouldBeShown,
      true);
  EXPECT_TRUE(client_.GetPrefs()
                  ->GetTime(personal_context::prefs::
                                kAmbientAutofillNoticeAcknowledgedTimestamp)
                  .is_null());

  MarkPersonalContextAmbientAutofillNoticeAsAcknowledged(client_.GetPrefs());

  EXPECT_FALSE(client_.GetPrefs()->GetBoolean(
      personal_context::prefs::
          kPersonalContextAmbientAutofillNoticeShouldBeShown));
  EXPECT_FALSE(client_.GetPrefs()
                   ->GetTime(personal_context::prefs::
                                 kAmbientAutofillNoticeAcknowledgedTimestamp)
                   .is_null());
}

TEST_F(PersonalContextAutofillUtilTest,
       AmbientAutofillNoticeAcknowledgementLogsAndClears) {
  client_.GetPrefs()->SetInteger(
      personal_context::prefs::
          kPersonalContextAmbientAutofillNoticeImpressionCount,
      3);

  base::HistogramTester histogram_tester;
  MarkPersonalContextAmbientAutofillNoticeAsAcknowledged(client_.GetPrefs());

  histogram_tester.ExpectUniqueSample(
      "PersonalContext.NoticeImpressionsBeforeAck.AmbientAutofill", 3, 1);
  EXPECT_EQ(client_.GetPrefs()->GetInteger(
                personal_context::prefs::
                    kPersonalContextAmbientAutofillNoticeImpressionCount),
            0);
}

}  // namespace autofill
