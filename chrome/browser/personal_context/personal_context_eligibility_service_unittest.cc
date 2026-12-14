// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/personal_context/core/personal_context_eligibility_service.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/i18n/language_tag.h"
#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/account_settings/account_setting_service_factory.h"
#include "chrome/browser/personal_context/chrome_gemini_consent_provider.h"
#include "chrome/browser/personal_context/personal_context_eligibility_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/test/base/testing_profile.h"
#include "components/account_settings/account_settings.h"
#include "components/account_settings/mock_account_setting_service.h"
#include "components/glic/glic_pref_names.h"
#include "components/personal_context/core/country_type.h"
#include "components/personal_context/core/personal_context_debug_features.h"
#include "components/personal_context/core/personal_context_eligibility_service_impl.h"
#include "components/personal_context/core/personal_context_prefs.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/signin_constants.h"
#include "components/sync/test/fake_data_type_controller_delegate.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace personal_context {
namespace {
using testing::Return;

constexpr char kAdultUserEmail[] = "adult_user@gmail.com";
constexpr char kUnderagedUserEmail[] = "underaged_user@gmail.com";
constexpr char kCorpUserEmail[] = "corp_user@example.com";

class MockPersonalContextEligibilityServiceObserver
    : public PersonalContextEligibilityService::Observer {
 public:
  MOCK_METHOD(void,
              OnEligibilityStateChanged,
              (PersonalContextEligibilityState),
              (override));
};

std::unique_ptr<KeyedService> BuildMockAccountSettingService(
    content::BrowserContext* /*context*/) {
  auto service = std::make_unique<
      testing::NiceMock<account_settings::MockAccountSettingService>>();
  ON_CALL(*service, GetSyncControllerDelegate()).WillByDefault([]() {
    return std::make_unique<syncer::FakeDataTypeControllerDelegate>(
        syncer::ACCOUNT_SETTING);
  });
  ON_CALL(*service, GetBoolean(testing::_)).WillByDefault(Return(true));
  return service;
}

std::unique_ptr<KeyedService> BuildEligibilityService(
    content::BrowserContext* context) {
  Profile* profile = Profile::FromBrowserContext(context);
  return std::make_unique<PersonalContextEligibilityServiceImpl>(
      AccountSettingServiceFactory::GetForProfile(profile),
      IdentityManagerFactory::GetForProfile(profile), profile->GetPrefs(),
      GeoIpCountryCode("US"), base::i18n::GetKnownLanguageTag("en-US"),
      std::make_unique<ChromeGeminiConsentProvider>(profile->GetPrefs()));
}

class PersonalContextEligibilityServiceImplTest : public testing::Test {
 public:
  PersonalContextEligibilityServiceImplTest() = default;
  ~PersonalContextEligibilityServiceImplTest() override = default;

  void SetUp() override {
    TestingProfile::Builder builder;
    builder.AddTestingFactories(IdentityTestEnvironmentProfileAdaptor::
                                    GetIdentityTestEnvironmentFactories());
    builder.AddTestingFactory(
        AccountSettingServiceFactory::GetInstance(),
        base::BindRepeating(&BuildMockAccountSettingService));
    builder.AddTestingFactory(
        PersonalContextEligibilityServiceFactory::GetInstance(),
        base::BindRepeating(&BuildEligibilityService));
    profile_ = builder.Build();

    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile());

    mock_account_settings_service_ =
        static_cast<account_settings::MockAccountSettingService*>(
            AccountSettingServiceFactory::GetForProfile(profile()));

    pref_service_ = profile()->GetPrefs();
    pref_service_->SetBoolean(
        prefs::kPersonalContextAmbientAutofillNoticeShouldBeShown, false);
    pref_service_->SetBoolean(
        prefs::kPersonalContextInAutofillSettingsToggleStatus, true);
    pref_service_->SetInteger(
        ::glic::prefs::kGlicCompletedFre,
        std::to_underlying(::glic::prefs::FreStatus::kCompleted));

    // Instantiate service locally via factory
    eligibility_service_ = static_cast<PersonalContextEligibilityServiceImpl*>(
        PersonalContextEligibilityServiceFactory::GetForProfile(profile()));
  }

  void TearDown() override {
    eligibility_service_ = nullptr;
    mock_account_settings_service_ = nullptr;
    pref_service_ = nullptr;
    identity_test_env_adaptor_.reset();
    profile_.reset();
  }

 protected:
  Profile* profile() { return profile_.get(); }

  void SignIn(std::string_view email,
              bool is_underaged = false,
              bool is_managed = false) {
    AccountInfo info = identity_test_env()->MakePrimaryAccountAvailable(
        std::string(email), signin::ConsentLevel::kSignin);
    AccountInfo::Builder builder(info);
    builder.SetHostedDomain(
        is_managed ? "example.com" : signin::constants::kNoHostedDomainFound);

    AccountCapabilities capabilities = info.GetAccountCapabilities();
    AccountCapabilitiesTestMutator mutator(&capabilities);
    mutator.set_can_use_model_execution_features(!is_underaged);
    builder.UpdateAccountCapabilitiesWith(capabilities);

    identity_test_env()->UpdateAccountInfoForAccount(builder.Build());
  }

  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_test_env_adaptor_->identity_test_env();
  }

  base::test::ScopedFeatureList scoped_feature_list_{
      /*enabled_features=*/{},
      /*disabled_features=*/{
          features::debug::kPersonalContextForceEnablementState}};
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
  raw_ptr<PrefService> pref_service_;
  raw_ptr<account_settings::MockAccountSettingService>
      mock_account_settings_service_;
  raw_ptr<PersonalContextEligibilityServiceImpl> eligibility_service_;
};

// =============================================================================
// ELIGIBILITY & CONSENT TEST CASES
// =============================================================================

// Verify underaged age capability check gates feature access
TEST_F(PersonalContextEligibilityServiceImplTest,
       ConsentAgeGateDisablesService) {
  SignIn(kUnderagedUserEmail, /*is_underaged=*/true);

  EXPECT_EQ(eligibility_service_->GetEligibilityState(),
            PersonalContextEligibilityState::kDisabledNotEligible);
}

// Ensure managed enterprise accounts disable personal context features
TEST_F(PersonalContextEligibilityServiceImplTest,
       ConsentManagedAccountDisablesService) {
  SignIn(kCorpUserEmail, /*is_underaged=*/false, /*is_managed=*/true);

  EXPECT_EQ(eligibility_service_->GetEligibilityState(),
            PersonalContextEligibilityState::kDisabledNotEligible);
}

// Verify photos and workspace opt-outs disable service status
TEST_F(PersonalContextEligibilityServiceImplTest,
       ConsentCloudPreferencesDeactivate) {
  SignIn(kAdultUserEmail);
  EXPECT_EQ(eligibility_service_->GetEligibilityState(),
            PersonalContextEligibilityState::kEligible);

  // Simulate preferences opt-out
  EXPECT_CALL(*mock_account_settings_service_, GetBoolean(testing::_))
      .WillRepeatedly(Return(false));

  // Enablement check should update after change events
  eligibility_service_->OnAccountSettingDataUpdated(
      account_settings::kAccountSettingContextWorkspace.name);
  eligibility_service_->OnAccountSettingDataUpdated(
      account_settings::kAccountSettingContextPhotos.name);

  EXPECT_EQ(eligibility_service_->GetEligibilityState(),
            PersonalContextEligibilityState::kDisabledNotEligible);
}

// =============================================================================
// OBSERVATION MECHANICS TEST CASES
// =============================================================================

// Confirm state observers trigger notifications upon settings shifts
TEST_F(PersonalContextEligibilityServiceImplTest,
       ObserverStateChangeObserverFires) {
  SignIn(kAdultUserEmail);

  testing::StrictMock<MockPersonalContextEligibilityServiceObserver> observer;
  eligibility_service_->AddObserver(&observer);

  // Toggling settings should fire state update notification to the observer
  EXPECT_CALL(observer,
              OnEligibilityStateChanged(
                  PersonalContextEligibilityState::kDisabledNotEligible))
      .Times(1);

  // We simulate preferences opt-out
  EXPECT_CALL(*mock_account_settings_service_, GetBoolean(testing::_))
      .WillRepeatedly(Return(false));

  eligibility_service_->OnAccountSettingDataUpdated(
      account_settings::kAccountSettingContextWorkspace.name);
  eligibility_service_->OnAccountSettingDataUpdated(
      account_settings::kAccountSettingContextPhotos.name);

  eligibility_service_->RemoveObserver(&observer);
}

TEST_F(PersonalContextEligibilityServiceImplTest,
       ConsentGlicFreGateDisablesService) {
  SignIn(kAdultUserEmail);

  pref_service_->SetInteger(
      ::glic::prefs::kGlicCompletedFre,
      std::to_underlying(::glic::prefs::FreStatus::kNotStarted));

  EXPECT_EQ(eligibility_service_->GetEligibilityState(),
            PersonalContextEligibilityState::kDisabledNotEligible);
}

}  // namespace
}  // namespace personal_context
