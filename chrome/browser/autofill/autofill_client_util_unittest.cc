// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/autofill/autofill_client_util.h"

#include <memory>
#include <optional>
#include <string>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/account_settings/account_setting_service_factory.h"
#include "chrome/browser/autofill/autofill_entity_data_manager_factory.h"
#include "chrome/browser/personal_context/personal_context_eligibility_service_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "components/account_settings/account_settings.h"
#include "components/account_settings/mock_account_setting_service.h"
#include "components/autofill/core/browser/country_type.h"
#include "components/autofill/core/browser/data_manager/autofill_ai/entity_data_manager.h"
#include "components/autofill/core/browser/webdata/autofill_ai/entity_table.h"
#include "components/autofill/core/browser/webdata/autofill_webdata_service_test_helper.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/metrics/metrics_state_manager.h"
#include "components/metrics/startup_visibility.h"
#include "components/metrics/test/test_enabled_state_provider.h"
#include "components/personal_context/core/mock_personal_context_eligibility_service.h"
#include "components/personal_context/core/personal_context_types.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/variations/service/test_variations_service.h"
#include "components/variations/variations_switches.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill {

namespace {

using ::testing::NiceMock;
using ::testing::Ref;
using ::testing::Return;

class ScopedTestVariationsService {
 public:
  ScopedTestVariationsService()
      : enabled_state_provider_(/*consent=*/false, /*enabled=*/false),
        metrics_state_manager_(metrics::MetricsStateManager::Create(
            TestingBrowserProcess::GetGlobal()->local_state(),
            &enabled_state_provider_,
            /*backup_registry_key=*/std::wstring(),
            /*user_data_dir=*/base::FilePath(),
            metrics::StartupVisibility::kUnknown)),
        variations_service_(TestingBrowserProcess::GetGlobal()->local_state(),
                            metrics_state_manager_.get()) {
    TestingBrowserProcess::GetGlobal()->SetVariationsService(
        &variations_service_);
  }

  ScopedTestVariationsService(const ScopedTestVariationsService&) = delete;
  ScopedTestVariationsService& operator=(const ScopedTestVariationsService&) =
      delete;

  ~ScopedTestVariationsService() {
    TestingBrowserProcess::GetGlobal()->SetVariationsService(nullptr);
  }

 private:
  metrics::TestEnabledStateProvider enabled_state_provider_;
  std::unique_ptr<metrics::MetricsStateManager> metrics_state_manager_;
  variations::TestVariationsService variations_service_;
};

class PersonalContextTestProfile {
 public:
  PersonalContextTestProfile() {
    TestingProfile::Builder builder;
    builder.AddTestingFactory(
        AutofillEntityDataManagerFactory::GetInstance(),
        base::BindRepeating(
            [](AutofillWebDataServiceTestHelper* helper,
               content::BrowserContext* context)
                -> std::unique_ptr<KeyedService> {
              return std::make_unique<EntityDataManager>(
                  Profile::FromBrowserContext(context)->GetPrefs(), nullptr,
                  nullptr, helper->autofill_webdata_service(), nullptr, nullptr,
                  nullptr, GeoIpCountryCode("US"));
            },
            base::Unretained(&webdata_helper_)));
    builder.AddTestingFactory(
        PersonalContextEligibilityServiceFactory::GetInstance(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<NiceMock<
                  personal_context::MockPersonalContextEligibilityService>>();
            }));
    profile_ = IdentityTestEnvironmentProfileAdaptor::
        CreateProfileForIdentityTestEnvironment(builder);
    identity_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_.get());
    identity_adaptor_->identity_test_env()->MakePrimaryAccountAvailable(
        "user@gmail.com", signin::ConsentLevel::kSignin);
    mock_eligibility_service_ =
        static_cast<personal_context::MockPersonalContextEligibilityService*>(
            PersonalContextEligibilityServiceFactory::GetForProfile(
                profile_.get()));
    SetEligibilityState(
        personal_context::PersonalContextEligibilityState::kEligible);
  }

  PersonalContextTestProfile(const PersonalContextTestProfile&) = delete;
  PersonalContextTestProfile& operator=(const PersonalContextTestProfile&) =
      delete;

  ~PersonalContextTestProfile() {
    mock_eligibility_service_ = nullptr;
    identity_adaptor_.reset();
    profile_.reset();
    webdata_helper_.WaitUntilIdle();
  }

  TestingProfile* profile() { return profile_.get(); }

  void SetEligibilityState(
      personal_context::PersonalContextEligibilityState state) {
    ON_CALL(*mock_eligibility_service_, GetEligibilityState)
        .WillByDefault(Return(state));
  }

 private:
  AutofillWebDataServiceTestHelper webdata_helper_{
      std::make_unique<EntityTable>()};
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor> identity_adaptor_;
  raw_ptr<personal_context::MockPersonalContextEligibilityService>
      mock_eligibility_service_ = nullptr;
};

class AutofillClientUtilTest : public ::testing::Test {
 private:
  content::BrowserTaskEnvironment task_environment_;
};

// Tests that the country code is empty without a VariationsService and
// uppercased when one is available.
TEST_F(AutofillClientUtilTest, GetCountryCodeFromVariations) {
  EXPECT_EQ(GeoIpCountryCode(""), GetCountryCodeFromVariations());

  ScopedTestVariationsService variations_service;
  {
    base::test::ScopedCommandLine command_line;
    // Lowercase exercises ToUpperASCII normalization.
    command_line.GetProcessCommandLine()->AppendSwitchASCII(
        variations::switches::kVariationsOverrideCountry, "us");
    EXPECT_EQ(GeoIpCountryCode("US"), GetCountryCodeFromVariations());
  }
  {
    base::test::ScopedCommandLine command_line;
    command_line.GetProcessCommandLine()->AppendSwitchASCII(
        variations::switches::kVariationsOverrideCountry, "fr");
    EXPECT_EQ(GeoIpCountryCode("FR"), GetCountryCodeFromVariations());
  }
}

// Tests that wallet public pass storage reflects the account setting value and
// defaults to false when unset.
TEST_F(AutofillClientUtilTest, IsWalletPublicPassStorageEnabled) {
  TestingProfile::Builder builder;
  builder.AddTestingFactory(
      AccountSettingServiceFactory::GetInstance(),
      base::BindRepeating(
          [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            return std::make_unique<
                NiceMock<account_settings::MockAccountSettingService>>();
          }));
  std::unique_ptr<TestingProfile> profile = builder.Build();
  auto* mock_service =
      static_cast<account_settings::MockAccountSettingService*>(
          AccountSettingServiceFactory::GetForProfile(profile.get()));

  ON_CALL(*mock_service,
          GetBoolean(Ref(account_settings::kWalletPrivacyContextualSurfacing)))
      .WillByDefault(Return(std::nullopt));
  EXPECT_FALSE(IsWalletPublicPassStorageEnabled(profile.get()));

  ON_CALL(*mock_service,
          GetBoolean(Ref(account_settings::kWalletPrivacyContextualSurfacing)))
      .WillByDefault(Return(false));
  EXPECT_FALSE(IsWalletPublicPassStorageEnabled(profile.get()));

  ON_CALL(*mock_service,
          GetBoolean(Ref(account_settings::kWalletPrivacyContextualSurfacing)))
      .WillByDefault(Return(true));
  EXPECT_TRUE(IsWalletPublicPassStorageEnabled(profile.get()));
}

// Tests that wallet public pass storage returns false when
// AccountSettingService is unavailable.
TEST_F(AutofillClientUtilTest, IsWalletPublicPassStorageEnabledWithoutService) {
  TestingProfile::Builder builder;
  builder.AddTestingFactory(
      AccountSettingServiceFactory::GetInstance(),
      base::BindRepeating(
          [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            return nullptr;
          }));
  std::unique_ptr<TestingProfile> profile = builder.Build();

  EXPECT_FALSE(IsWalletPublicPassStorageEnabled(profile.get()));
}

// Tests that the Personal Context setting visibility reflects profile readiness
// and eligibility state.
TEST_F(AutofillClientUtilTest, ShouldShowPersonalContextAutofillSetting) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillAmbientAutofill);

  // Bare TestingProfile has a null EntityDataManager.
  TestingProfile bare_profile;
  EXPECT_FALSE(ShouldShowPersonalContextAutofillSetting(&bare_profile));

  PersonalContextTestProfile test_profile;
  EXPECT_TRUE(ShouldShowPersonalContextAutofillSetting(test_profile.profile()));

  test_profile.SetEligibilityState(
      personal_context::PersonalContextEligibilityState::kDisabledNotEligible);
  EXPECT_FALSE(
      ShouldShowPersonalContextAutofillSetting(test_profile.profile()));
}

// Tests that the Personal Context setting is hidden when
// kAutofillAmbientAutofill is disabled.
TEST_F(AutofillClientUtilTest,
       ShouldShowPersonalContextAutofillSettingWithoutFeature) {
  base::test::ScopedFeatureList feature_list(
      {}, {features::kAutofillAmbientAutofill});
  PersonalContextTestProfile test_profile;

  EXPECT_FALSE(
      ShouldShowPersonalContextAutofillSetting(test_profile.profile()));
}

// Tests that the Personal Context setting respects the variations country code
// when kAutofillAiIgnoreGeoIp is disabled.
TEST_F(AutofillClientUtilTest,
       ShouldShowPersonalContextAutofillSettingUsesVariationCountryCode) {
  base::test::ScopedFeatureList feature_list(
      {features::kAutofillAmbientAutofill}, {features::kAutofillAiIgnoreGeoIp});
  PersonalContextTestProfile test_profile;

  // Without a VariationsService, the empty country code is not permitted.
  EXPECT_FALSE(
      ShouldShowPersonalContextAutofillSetting(test_profile.profile()));

  ScopedTestVariationsService variations_service;
  {
    base::test::ScopedCommandLine command_line;
    command_line.GetProcessCommandLine()->AppendSwitchASCII(
        variations::switches::kVariationsOverrideCountry, "us");
    EXPECT_TRUE(
        ShouldShowPersonalContextAutofillSetting(test_profile.profile()));
  }
  {
    base::test::ScopedCommandLine command_line;
    command_line.GetProcessCommandLine()->AppendSwitchASCII(
        variations::switches::kVariationsOverrideCountry, "fr");
    EXPECT_FALSE(
        ShouldShowPersonalContextAutofillSetting(test_profile.profile()));
  }
}

}  // namespace

}  // namespace autofill
