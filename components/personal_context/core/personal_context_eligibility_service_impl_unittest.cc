// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/personal_context/core/personal_context_eligibility_service_impl.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/i18n/language_tag.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "base/strings/string_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "components/account_settings/account_settings.h"
#include "components/account_settings/account_settings_features.h"
#include "components/account_settings/mock_account_setting_service.h"
#include "components/optimization_guide/core/feature_registry/enterprise_policy_registry.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/personal_context/core/gemini_consent_provider.h"
#include "components/personal_context/core/personal_context_debug_features.h"
#include "components/personal_context/core/personal_context_eligibility_service_impl_test_api.h"
#include "components/personal_context/core/personal_context_features.h"
#include "components/personal_context/core/personal_context_prefs.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service_factory.h"
#include "components/prefs/testing_pref_service.h"
#include "components/prefs/testing_pref_store.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace personal_context {
namespace {

using testing::NiceMock;
using testing::Return;

class MockGeminiConsentProvider : public GeminiConsentProvider {
 public:
  MOCK_METHOD(void, AddObserver, (Observer*), (override));
  MOCK_METHOD(void, RemoveObserver, (Observer*), (override));
  MOCK_METHOD(bool, HasGeminiConsent, (), (const, override));
};

MATCHER_P(AccountSettingWithName, name, "") {
  return std::string(arg.name) == name;
}

class MockPersonalContextEligibilityServiceObserver
    : public PersonalContextEligibilityService::Observer {
 public:
  MOCK_METHOD(void,
              OnEligibilityStateChanged,
              (PersonalContextEligibilityState),
              (override));
  MOCK_METHOD(void, OnEncryptionEligibilityChanged, (bool), (override));
  MOCK_METHOD(void, OnContextSourceDisabled, (), (override));
};

class PersonalContextEligibilityServiceImplTest : public testing::Test {
 public:
  PersonalContextEligibilityServiceImplTest() {
    SetPrefs();
    CreateService("us");
    SignIn("test@gmail.com");
  }
  ~PersonalContextEligibilityServiceImplTest() override = default;

 protected:
  void SignIn(const std::string& email,
              bool is_underaged = false,
              bool is_managed = false) {
    AccountInfo account_info = identity_test_env_.MakeAccountAvailable(email);
    UpdateAccountInfo(account_info, is_underaged, is_managed);
    identity_test_env_.SetPrimaryAccount(email, signin::ConsentLevel::kSignin);
  }

  void UpdatePrimaryAccount(bool is_underaged = false,
                            bool is_managed = false) {
    AccountInfo account_info =
        identity_test_env_.identity_manager()->FindExtendedAccountInfo(
            identity_test_env_.identity_manager()->GetPrimaryAccountInfo(
                signin::ConsentLevel::kSignin));
    UpdateAccountInfo(account_info, is_underaged, is_managed);
  }

  void UpdateAccountInfo(const AccountInfo& account_info,
                         bool is_underaged,
                         bool is_managed) {
    AccountInfo::Builder builder(account_info);
    if (is_managed) {
      builder.SetHostedDomain("example.com");
    } else {
      builder.SetHostedDomain("");
    }
    AccountCapabilities capabilities = account_info.GetAccountCapabilities();
    AccountCapabilitiesTestMutator mutator(&capabilities);
    mutator.set_can_use_model_execution_features(!is_underaged);
    builder.UpdateAccountCapabilitiesWith(capabilities);
    identity_test_env_.UpdateAccountInfoForAccount(builder.Build());
  }

  void CreateService(const std::string& country_code,
                     const base::i18n::LanguageTag& locale =
                         base::i18n::GetKnownLanguageTag("en-US"),
                     bool is_supported_glic_provider = true,
                     std::optional<bool> has_gemini_consent = true) {
    std::unique_ptr<NiceMock<MockGeminiConsentProvider>>
        gemini_consent_provider;
    if (has_gemini_consent.has_value()) {
      gemini_consent_provider =
          std::make_unique<NiceMock<MockGeminiConsentProvider>>();
      ON_CALL(*gemini_consent_provider, HasGeminiConsent)
          .WillByDefault(Return(*has_gemini_consent));
    }
    mock_gemini_consent_provider_ = gemini_consent_provider.get();
    service_ = std::make_unique<PersonalContextEligibilityServiceImpl>(
        &mock_account_settings_service_, identity_test_env_.identity_manager(),
        &pref_service_, GeoIpCountryCode(base::ToUpperASCII(country_code)),
        locale, std::move(gemini_consent_provider), is_supported_glic_provider);
  }

  void SetPrefs() {
    personal_context::prefs::RegisterProfilePrefs(pref_service_.registry());
    pref_service_.registry()->RegisterIntegerPref(
        optimization_guide::prefs::kFindAndFillWithGeminiSettings,
        std::to_underlying(optimization_guide::EnterprisePolicyValue::kAllow));
    pref_service_.SetBoolean(
        personal_context::prefs::
            kPersonalContextAmbientAutofillNoticeShouldBeShown,
        false);
    pref_service_.SetBoolean(
        personal_context::prefs::kPersonalContextInAutofillSettingsToggleStatus,
        true);
    // Enable all by default to satisfy requirements.
    ON_CALL(mock_account_settings_service_, GetBoolean(testing::_))
        .WillByDefault(Return(true));
  }

  PersonalContextEligibilityServiceImpl& service() { return *service_; }
  base::HistogramTester& histogram_tester() { return histogram_tester_; }

  base::test::TaskEnvironment task_environment_;
  signin::IdentityTestEnvironment identity_test_env_;
  base::test::ScopedFeatureList scoped_feature_list_{
      features::kPersonalContextLogNonEligibilityUma};
  sync_preferences::TestingPrefServiceSyncable pref_service_;
  NiceMock<account_settings::MockAccountSettingService>
      mock_account_settings_service_;
  base::HistogramTester histogram_tester_;
  std::unique_ptr<PersonalContextEligibilityServiceImpl> service_;
  raw_ptr<MockGeminiConsentProvider> mock_gemini_consent_provider_ = nullptr;
};

// Verifies that the debug override feature correctly forces the enablement
// state regardless of other requirements.
TEST_F(PersonalContextEligibilityServiceImplTest, ForcedEnablementState) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        features::debug::kPersonalContextForceEnablementState,
        {{"state", "0"}});
    test_api(service()).UpdateEligibilityState();
    EXPECT_EQ(service().GetEligibilityState(),
              PersonalContextEligibilityState::kDisabledNotEligible);
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        features::debug::kPersonalContextForceEnablementState,
        {{"state", "2"}});
    test_api(service()).UpdateEligibilityState();
    EXPECT_EQ(service().GetEligibilityState(),
              PersonalContextEligibilityState::kEligible);
  }
}

// Verifies that the service is enabled when all feature flags and other
// requirements (set up in the test fixture) are met.
TEST_F(PersonalContextEligibilityServiceImplTest, EnabledWhenAllFeaturesAreOn) {
  EXPECT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kEligible);
  histogram_tester().ExpectBucketCount(
      "Autofill.PersonalContext.NonEligibilityReason",
      PersonalContextNonEligibilityReason::kEligible, 1);
}

#if !BUILDFLAG(IS_CHROMEOS)  // Signing out does not work on ChromeOS.
TEST_F(PersonalContextEligibilityServiceImplTest,
       ForcedEnablementState_SignOut) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        features::debug::kPersonalContextForceEnablementState,
        {{"state", "2"}});

    // The force enablement feature should not override the account
    // requirements.
    identity_test_env_.ClearPrimaryAccount();
    test_api(service()).UpdateEligibilityState();
    EXPECT_EQ(service().GetEligibilityState(),
              PersonalContextEligibilityState::kDisabledNotEligible);
  }
}

// Verifies that the service is disabled when the user is not signed in.
TEST_F(PersonalContextEligibilityServiceImplTest, DisabledWhenSignedOut) {
  identity_test_env_.ClearPrimaryAccount();
  EXPECT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kDisabledNotEligible);

  histogram_tester().ExpectBucketCount(
      "Autofill.PersonalContext.NonEligibilityReason",
      PersonalContextNonEligibilityReason::kNotSignedIn, 2);
}

#endif  // !BUILDFLAG(IS_CHROMEOS)

// Verifies that the service is disabled for underaged users.
TEST_F(PersonalContextEligibilityServiceImplTest, DisabledWhenUnderaged) {
  UpdatePrimaryAccount(/*is_underaged=*/true);

  EXPECT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kDisabledNotEligible);

  histogram_tester().ExpectBucketCount(
      "Autofill.PersonalContext.NonEligibilityReason",
      PersonalContextNonEligibilityReason::kNotAgeEligible, 1);
}

// Verifies that the service is disabled for managed (enterprise) accounts.
TEST_F(PersonalContextEligibilityServiceImplTest, DisabledWhenManaged) {
  UpdatePrimaryAccount(/*is_underaged=*/false, /*is_managed=*/true);

  EXPECT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kDisabledNotEligible);

  histogram_tester().ExpectBucketCount(
      "Autofill.PersonalContext.NonEligibilityReason",
      PersonalContextNonEligibilityReason::kNotConsumerAccount, 1);
}

// Verifies that the service fails safe (disabled) if the required
// `AccountSettingService` is missing.
TEST_F(PersonalContextEligibilityServiceImplTest,
       DisabledWhenAccountSettingsServiceNotAvailable) {
  PersonalContextEligibilityServiceImpl service_without_account_settings(
      nullptr, identity_test_env_.identity_manager(), &pref_service_,
      GeoIpCountryCode("US"), base::i18n::GetKnownLanguageTag("en-US"),
      std::make_unique<NiceMock<MockGeminiConsentProvider>>());

  EXPECT_EQ(service_without_account_settings.GetEligibilityState(),
            PersonalContextEligibilityState::kDisabledNotEligible);
}

// Verifies that the service fails safe (disabled and uninitialized) if the
// `GeminiConsentProvider` is missing.
TEST_F(PersonalContextEligibilityServiceImplTest,
       DisabledWhenGeminiConsentProviderNotAvailable) {
  CreateService("us", base::i18n::GetKnownLanguageTag("en-US"),
                /*is_supported_glic_provider=*/true,
                /*has_gemini_consent=*/std::nullopt);

  EXPECT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kDisabledNotEligible);
  EXPECT_FALSE(service().IsInitialized());
  EXPECT_FALSE(service().IsEligibleForEncryption());
}

// Verifies that the service is disabled if no specific context sources
// (e.g. Photos, Workspace) are enabled.
TEST_F(PersonalContextEligibilityServiceImplTest,
       DisabledWhenNoContextSourcesEnabled) {
  EXPECT_CALL(mock_account_settings_service_,
              GetBoolean(AccountSettingWithName(
                  account_settings::kAccountSettingContextWorkspace.name)))
      .WillOnce(Return(false));
  EXPECT_CALL(mock_account_settings_service_,
              GetBoolean(AccountSettingWithName(
                  account_settings::kAccountSettingContextPhotos.name)))
      .WillOnce(Return(false));

  service().OnAccountSettingDataUpdated(
      account_settings::kAccountSettingContextWorkspace.name);
  service().OnAccountSettingDataUpdated(
      account_settings::kAccountSettingContextPhotos.name);
  EXPECT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kDisabledNotEligible);

  histogram_tester().ExpectBucketCount(
      "Autofill.PersonalContext.NonEligibilityReason",
      PersonalContextNonEligibilityReason::kNotPhotosAndWorkspaceAvailable, 1);
}

// Verifies that the service is enabled if at least one context source
// is enabled.
TEST_F(PersonalContextEligibilityServiceImplTest,
       EnabledWhenAtLeastOneContextSourceEnabled) {
  {
    // Only Workspace enabled.
    EXPECT_CALL(mock_account_settings_service_,
                GetBoolean(AccountSettingWithName(
                    account_settings::kAccountSettingContextWorkspace.name)))
        .WillOnce(Return(true));
    EXPECT_CALL(mock_account_settings_service_,
                GetBoolean(AccountSettingWithName(
                    account_settings::kAccountSettingContextPhotos.name)))
        .WillOnce(Return(false));

    service().OnAccountSettingDataUpdated(
        account_settings::kAccountSettingContextWorkspace.name);
    service().OnAccountSettingDataUpdated(
        account_settings::kAccountSettingContextPhotos.name);
    EXPECT_EQ(service().GetEligibilityState(),
              PersonalContextEligibilityState::kEligible);
    EXPECT_TRUE(service().IsEligibleForEncryption());
  }
  {
    // Only Photos enabled.
    EXPECT_CALL(mock_account_settings_service_,
                GetBoolean(AccountSettingWithName(
                    account_settings::kAccountSettingContextWorkspace.name)))
        .WillOnce(Return(false));
    EXPECT_CALL(mock_account_settings_service_,
                GetBoolean(AccountSettingWithName(
                    account_settings::kAccountSettingContextPhotos.name)))
        .WillOnce(Return(true));

    service().OnAccountSettingDataUpdated(
        account_settings::kAccountSettingContextWorkspace.name);
    service().OnAccountSettingDataUpdated(
        account_settings::kAccountSettingContextPhotos.name);
    EXPECT_EQ(service().GetEligibilityState(),
              PersonalContextEligibilityState::kEligible);
    EXPECT_TRUE(service().IsEligibleForEncryption());
  }
}

// Verifies that the internal state cache and observers are updated when
// account settings change.
TEST_F(PersonalContextEligibilityServiceImplTest,
       CacheUpdatedOnAccountSettingChanged) {
  // Initial state is kEligible.
  ASSERT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kEligible);

  // Opt out of context sources in account settings.
  EXPECT_CALL(mock_account_settings_service_,
              GetBoolean(AccountSettingWithName(
                  account_settings::kAccountSettingContextWorkspace.name)))
      .WillRepeatedly(Return(false));
  EXPECT_CALL(mock_account_settings_service_,
              GetBoolean(AccountSettingWithName(
                  account_settings::kAccountSettingContextPhotos.name)))
      .WillRepeatedly(Return(false));

  // Notify the service that account settings have changed.
  service().OnAccountSettingDataUpdated(
      account_settings::kAccountSettingContextWorkspace.name);
  service().OnAccountSettingDataUpdated(
      account_settings::kAccountSettingContextPhotos.name);

  // The cache should be updated to kDisabledNotEligible.
  EXPECT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kDisabledNotEligible);

  // Opt back in.
  EXPECT_CALL(mock_account_settings_service_,
              GetBoolean(AccountSettingWithName(
                  account_settings::kAccountSettingContextWorkspace.name)))
      .WillRepeatedly(Return(true));

  // Notify again.
  service().OnAccountSettingDataUpdated(
      account_settings::kAccountSettingContextWorkspace.name);

  // The cache should be updated back to kEligible.
  EXPECT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kEligible);
}

class PersonalContextEligibilityServiceImplGeolocationTest
    : public PersonalContextEligibilityServiceImplTest,
      public testing::WithParamInterface<
          std::tuple<std::string, PersonalContextEligibilityState>> {};

INSTANTIATE_TEST_SUITE_P(
    All,
    PersonalContextEligibilityServiceImplGeolocationTest,
    testing::Values(
        std::make_tuple(/*country_code=*/"au",
                        PersonalContextEligibilityState::kDisabledNotEligible),
        std::make_tuple(/*country_code=*/"fr",
                        PersonalContextEligibilityState::kDisabledNotEligible),
        std::make_tuple(/*country_code=*/"us",
                        PersonalContextEligibilityState::kEligible)));

// Verifies that the service is only enabled in supported geographical regions
// (e.g. "US" only).
TEST_P(PersonalContextEligibilityServiceImplGeolocationTest,
       CheckCountryEnablement) {
  CreateService(std::get<0>(GetParam()));
  EXPECT_EQ(service().GetEligibilityState(), std::get<1>(GetParam()));

  if (std::get<1>(GetParam()) == PersonalContextEligibilityState::kEligible) {
    histogram_tester().ExpectBucketCount(
        "Autofill.PersonalContext.NonEligibilityReason",
        PersonalContextNonEligibilityReason::kEligible, 2);
  } else {
    histogram_tester().ExpectBucketCount(
        "Autofill.PersonalContext.NonEligibilityReason",
        PersonalContextNonEligibilityReason::kNotGeoIpUS, 1);
  }
}

class PersonalContextEligibilityServiceImplLocaleTest
    : public PersonalContextEligibilityServiceImplTest,
      public testing::WithParamInterface<
          std::tuple<base::i18n::LanguageTag,
                     PersonalContextEligibilityState>> {};

INSTANTIATE_TEST_SUITE_P(
    All,
    PersonalContextEligibilityServiceImplLocaleTest,
    testing::Values(
        std::make_tuple(/*locale=*/base::i18n::GetKnownLanguageTag("fr-FR"),
                        PersonalContextEligibilityState::kDisabledNotEligible),
        std::make_tuple(/*locale=*/base::i18n::GetKnownLanguageTag("de-DE"),
                        PersonalContextEligibilityState::kDisabledNotEligible),
        std::make_tuple(/*locale=*/base::i18n::GetKnownLanguageTag("en-ZA"),
                        PersonalContextEligibilityState::kDisabledNotEligible),
        std::make_tuple(/*locale=*/base::i18n::GetKnownLanguageTag("en"),
                        PersonalContextEligibilityState::kEligible),
        std::make_tuple(/*locale=*/base::i18n::GetKnownLanguageTag("en-AU"),
                        PersonalContextEligibilityState::kEligible),
        std::make_tuple(/*locale=*/base::i18n::GetKnownLanguageTag("en-CA"),
                        PersonalContextEligibilityState::kEligible),
        std::make_tuple(/*locale=*/base::i18n::GetKnownLanguageTag("en-GB"),
                        PersonalContextEligibilityState::kEligible),
        std::make_tuple(/*locale=*/base::i18n::GetKnownLanguageTag("en-IN"),
                        PersonalContextEligibilityState::kEligible),
        std::make_tuple(/*locale=*/base::i18n::GetKnownLanguageTag("en-US"),
                        PersonalContextEligibilityState::kEligible)));

// Verifies that the service is only enabled for supported English locales.
TEST_P(PersonalContextEligibilityServiceImplLocaleTest, CheckLocaleEnablement) {
  CreateService("us", std::get<0>(GetParam()));
  EXPECT_EQ(service().GetEligibilityState(), std::get<1>(GetParam()));

  if (std::get<1>(GetParam()) == PersonalContextEligibilityState::kEligible) {
    histogram_tester().ExpectBucketCount(
        "Autofill.PersonalContext.NonEligibilityReason",
        PersonalContextNonEligibilityReason::kEligible, 2);
  } else {
    histogram_tester().ExpectBucketCount(
        "Autofill.PersonalContext.NonEligibilityReason",
        PersonalContextNonEligibilityReason::kNotLocaleEnUS, 1);
  }
}

TEST_F(PersonalContextEligibilityServiceImplTest,
       NotifiedWhenGlicFreStatusChanges) {
  MockPersonalContextEligibilityServiceObserver observer;
  service().AddObserver(&observer);

  EXPECT_CALL(observer,
              OnEligibilityStateChanged(
                  PersonalContextEligibilityState::kDisabledNotEligible));

  ON_CALL(*mock_gemini_consent_provider_, HasGeminiConsent)
      .WillByDefault(Return(false));
  service().OnGeminiConsentChanged();

  service().RemoveObserver(&observer);
}

// Verifies that `GeminiConsentProvider` gates eligibility and encryption on
// Gemini consent, logs `kNotGlicFirstRun` when unconsented, and notifies
// observers dynamically when consent changes.
TEST_F(PersonalContextEligibilityServiceImplTest,
       GeminiConsentProviderTransitions) {
  base::HistogramTester custom_histogram_tester;

  CreateService("us", base::i18n::GetKnownLanguageTag("en-US"),
                /*is_supported_glic_provider=*/true,
                /*has_gemini_consent=*/false);

  EXPECT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kDisabledNotEligible);
  EXPECT_EQ(service().GetNonEligibilityReason(),
            PersonalContextNonEligibilityReason::kNotGlicFirstRun);
  EXPECT_FALSE(service().IsEligibleForEncryption());
  custom_histogram_tester.ExpectUniqueSample(
      "Autofill.PersonalContext.NonEligibilityReason",
      PersonalContextNonEligibilityReason::kNotGlicFirstRun, 1);

  testing::StrictMock<MockPersonalContextEligibilityServiceObserver> observer;
  base::ScopedObservation<PersonalContextEligibilityService,
                          PersonalContextEligibilityService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(&service());

  // Granting Gemini consent transitions the service to eligible and notifies
  // observers.
  EXPECT_CALL(observer, OnEligibilityStateChanged(
                            PersonalContextEligibilityState::kEligible));
  EXPECT_CALL(observer, OnEncryptionEligibilityChanged(true));
  ON_CALL(*mock_gemini_consent_provider_, HasGeminiConsent)
      .WillByDefault(Return(true));
  service().OnGeminiConsentChanged();

  EXPECT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kEligible);
  EXPECT_EQ(service().GetNonEligibilityReason(),
            PersonalContextNonEligibilityReason::kEligible);
  EXPECT_TRUE(service().IsEligibleForEncryption());
  custom_histogram_tester.ExpectBucketCount(
      "Autofill.PersonalContext.NonEligibilityReason",
      PersonalContextNonEligibilityReason::kEligible, 1);

  // Revoking Gemini consent transitions the service back to ineligible with
  // `kNotGlicFirstRun` and notifies observers.
  EXPECT_CALL(observer,
              OnEligibilityStateChanged(
                  PersonalContextEligibilityState::kDisabledNotEligible));
  EXPECT_CALL(observer, OnEncryptionEligibilityChanged(false));
  ON_CALL(*mock_gemini_consent_provider_, HasGeminiConsent)
      .WillByDefault(Return(false));
  service().OnGeminiConsentChanged();

  EXPECT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kDisabledNotEligible);
  EXPECT_EQ(service().GetNonEligibilityReason(),
            PersonalContextNonEligibilityReason::kNotGlicFirstRun);
  EXPECT_FALSE(service().IsEligibleForEncryption());
  custom_histogram_tester.ExpectBucketCount(
      "Autofill.PersonalContext.NonEligibilityReason",
      PersonalContextNonEligibilityReason::kNotGlicFirstRun, 2);
}

// Verifies that a profile whose Gemini in Chrome provider doesn't support
// Personal Context (e.g. Gemini Enterprise) is ineligible, even though every
// other requirement is met, including Gemini consent.
TEST_F(PersonalContextEligibilityServiceImplTest,
       DisabledForUnsupportedGlicProvider) {
  CreateService("us", base::i18n::GetKnownLanguageTag("en-US"),
                /*is_supported_glic_provider=*/false);
  ASSERT_TRUE(mock_gemini_consent_provider_->HasGeminiConsent());

  EXPECT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kDisabledNotEligible);
  EXPECT_EQ(service().GetNonEligibilityReason(),
            PersonalContextNonEligibilityReason::kUnsupportedGlicProvider);
  EXPECT_FALSE(service().IsEligibleForEncryption());
  histogram_tester().ExpectBucketCount(
      "Autofill.PersonalContext.NonEligibilityReason",
      PersonalContextNonEligibilityReason::kUnsupportedGlicProvider, 1);
}

// Verifies that the debug overrides don't make a profile with an unsupported
// Glic provider eligible.
TEST_F(PersonalContextEligibilityServiceImplTest,
       DebugOverridesDontEnableUnsupportedGlicProvider) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::debug::kPersonalContextForceEnablementState,
        {{"state", "2"}}},
       {features::debug::kAutofillAmbientAutofillSkipEligibilityChecks, {}}},
      {});
  CreateService("us", base::i18n::GetKnownLanguageTag("en-US"),
                /*is_supported_glic_provider=*/false);

  EXPECT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kDisabledNotEligible);
  EXPECT_EQ(service().GetNonEligibilityReason(),
            PersonalContextNonEligibilityReason::kUnsupportedGlicProvider);
}

// Verifies that a profile with an unsupported Glic provider stays ineligible
// when the requirements it would otherwise depend on change.
TEST_F(PersonalContextEligibilityServiceImplTest,
       UnsupportedGlicProviderStaysIneligible) {
  CreateService("us", base::i18n::GetKnownLanguageTag("en-US"),
                /*is_supported_glic_provider=*/false);
  MockPersonalContextEligibilityServiceObserver observer;
  base::ScopedObservation<PersonalContextEligibilityService,
                          PersonalContextEligibilityService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(&service());
  EXPECT_CALL(observer, OnEligibilityStateChanged).Times(0);

#if !BUILDFLAG(IS_CHROMEOS)
  identity_test_env_.ClearPrimaryAccount();
  SignIn("other@gmail.com");
#else
  UpdatePrimaryAccount();
#endif
  service().OnAccountSettingsLoaded();
  service().OnGeminiConsentChanged();

  EXPECT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kDisabledNotEligible);
  EXPECT_EQ(service().GetNonEligibilityReason(),
            PersonalContextNonEligibilityReason::kUnsupportedGlicProvider);
}

// Tests that `PersonalContextEligibilityService` returns `kDisabledNotEligible`
// when the `FindAndFillWithGeminiSettings` policy is disabled.
TEST_F(PersonalContextEligibilityServiceImplTest, EnterprisePolicyDisabled) {
  pref_service_.SetInteger(
      optimization_guide::prefs::kFindAndFillWithGeminiSettings,
      std::to_underlying(optimization_guide::EnterprisePolicyValue::kDisable));

  EXPECT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kDisabledNotEligible);

  histogram_tester().ExpectBucketCount(
      "Autofill.PersonalContext.NonEligibilityReason",
      PersonalContextNonEligibilityReason::
          kFindAndFillWithGeminiSettingsDisabled,
      1);
}

// Tests that observers are notified when the `FindAndFillWithGeminiSettings`
// policy changes.
TEST_F(PersonalContextEligibilityServiceImplTest,
       NotifiedWhenEnterprisePolicyChanges) {
  MockPersonalContextEligibilityServiceObserver observer;
  service().AddObserver(&observer);

  EXPECT_CALL(observer,
              OnEligibilityStateChanged(
                  PersonalContextEligibilityState::kDisabledNotEligible));

  pref_service_.SetInteger(
      optimization_guide::prefs::kFindAndFillWithGeminiSettings,
      std::to_underlying(optimization_guide::EnterprisePolicyValue::kDisable));

  EXPECT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kDisabledNotEligible);

  service().RemoveObserver(&observer);
}

// Verifies that the internal state cache is updated when data is loaded
// from disk in account settings.
TEST_F(PersonalContextEligibilityServiceImplTest,
       CacheUpdatedOnAccountSettingsLoaded) {
  // Initial state is kEligible.
  ASSERT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kEligible);

  // Opt out of context sources in account settings.
  ON_CALL(mock_account_settings_service_,
          GetBoolean(AccountSettingWithName(
              account_settings::kAccountSettingContextWorkspace.name)))
      .WillByDefault(Return(false));
  ON_CALL(mock_account_settings_service_,
          GetBoolean(AccountSettingWithName(
              account_settings::kAccountSettingContextPhotos.name)))
      .WillByDefault(Return(false));

  // Notify the service that data has been loaded from disk.
  service().OnAccountSettingsLoaded();

  // The eligibility state should be updated to kDisabledNotEligible.
  EXPECT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kDisabledNotEligible);
}

// Verifies that observers are notified when data is loaded from disk
// in account settings and causes an eligibility state change.
TEST_F(PersonalContextEligibilityServiceImplTest,
       NotifiedOnAccountSettingsLoaded) {
  MockPersonalContextEligibilityServiceObserver observer;
  base::ScopedObservation<PersonalContextEligibilityService,
                          PersonalContextEligibilityService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(&service());

  ON_CALL(mock_account_settings_service_,
          GetBoolean(AccountSettingWithName(
              account_settings::kAccountSettingContextWorkspace.name)))
      .WillByDefault(Return(false));
  ON_CALL(mock_account_settings_service_,
          GetBoolean(AccountSettingWithName(
              account_settings::kAccountSettingContextPhotos.name)))
      .WillByDefault(Return(false));

  EXPECT_CALL(observer,
              OnEligibilityStateChanged(
                  PersonalContextEligibilityState::kDisabledNotEligible));
  EXPECT_CALL(observer, OnEncryptionEligibilityChanged(false));

  service().OnAccountSettingsLoaded();

  EXPECT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kDisabledNotEligible);
  EXPECT_FALSE(service().IsEligibleForEncryption());
}

TEST_F(PersonalContextEligibilityServiceImplTest,
       IsInitialized_AccountSettingsLoading) {
  ON_CALL(mock_account_settings_service_, IsLoaded())
      .WillByDefault(Return(false));
  CreateService("us");

  MockPersonalContextEligibilityServiceObserver observer;
  base::ScopedObservation<PersonalContextEligibilityService,
                          PersonalContextEligibilityService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(&service());

  EXPECT_FALSE(service().IsInitialized());
  EXPECT_FALSE(service().IsEligibleForEncryption());

  EXPECT_CALL(observer, OnEncryptionEligibilityChanged(true));
  ON_CALL(mock_account_settings_service_, IsLoaded())
      .WillByDefault(Return(true));
  service().OnAccountSettingsLoaded();

  EXPECT_TRUE(service().IsInitialized());
  EXPECT_TRUE(service().IsEligibleForEncryption());
}

TEST_F(PersonalContextEligibilityServiceImplTest,
       IsInitialized_RefreshTokensLoading) {
  identity_test_env_.ResetToAccountsNotYetLoadedFromDiskState();
  CreateService("us");

  MockPersonalContextEligibilityServiceObserver observer;
  base::ScopedObservation<PersonalContextEligibilityService,
                          PersonalContextEligibilityService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(&service());

  EXPECT_FALSE(service().IsInitialized());
  EXPECT_FALSE(service().IsEligibleForEncryption());

  EXPECT_CALL(observer, OnEncryptionEligibilityChanged(true));
  identity_test_env_.ReloadAccountsFromDisk();

  EXPECT_TRUE(service().IsInitialized());
  EXPECT_TRUE(service().IsEligibleForEncryption());
}

TEST_F(PersonalContextEligibilityServiceImplTest,
       EncryptionEligibilityRequiresSettingsToggle) {
  base::test::ScopedFeatureList feature_list{
      features::kPersonalContextRequireSettingsToggleForEncryption};
  CreateService("us");

  testing::StrictMock<MockPersonalContextEligibilityServiceObserver> observer;
  base::ScopedObservation<PersonalContextEligibilityService,
                          PersonalContextEligibilityService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(&service());

  ASSERT_TRUE(service().IsInitialized());
  ASSERT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kEligible);
  ASSERT_TRUE(service().IsEligibleForEncryption());

  // Turning off the Autofill settings toggle disables encryption eligibility
  // without changing general Personal Context eligibility.
  EXPECT_CALL(observer, OnEncryptionEligibilityChanged(false));

  pref_service_.SetBoolean(
      prefs::kPersonalContextInAutofillSettingsToggleStatus, false);

  EXPECT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kEligible);
  EXPECT_FALSE(service().IsEligibleForEncryption());

  // Re-enabling the Autofill settings toggle restores encryption eligibility.
  EXPECT_CALL(observer, OnEncryptionEligibilityChanged(true));

  pref_service_.SetBoolean(
      prefs::kPersonalContextInAutofillSettingsToggleStatus, true);

  EXPECT_EQ(service().GetEligibilityState(),
            PersonalContextEligibilityState::kEligible);
  EXPECT_TRUE(service().IsEligibleForEncryption());
}

TEST_F(PersonalContextEligibilityServiceImplTest,
       NotifiedWhenContextSourceDisabled) {
  service().OnAccountSettingsLoaded();

  MockPersonalContextEligibilityServiceObserver observer;
  base::ScopedObservation<PersonalContextEligibilityService,
                          PersonalContextEligibilityService::Observer>
      scoped_observation(&observer);
  scoped_observation.Observe(&service());

  // Disable Workspace while keeping Photos enabled.
  ON_CALL(mock_account_settings_service_,
          GetBoolean(AccountSettingWithName(
              account_settings::kAccountSettingContextWorkspace.name)))
      .WillByDefault(Return(false));
  ON_CALL(mock_account_settings_service_,
          GetBoolean(AccountSettingWithName(
              account_settings::kAccountSettingContextPhotos.name)))
      .WillByDefault(Return(true));

  EXPECT_CALL(observer, OnContextSourceDisabled()).Times(1);
  service().OnAccountSettingDataUpdated(
      account_settings::kAccountSettingContextWorkspace.name);

  // Another update while Workspace is already disabled should not trigger
  // OnContextSourceDisabled().
  EXPECT_CALL(observer, OnContextSourceDisabled()).Times(0);
  service().OnAccountSettingDataUpdated(
      account_settings::kAccountSettingContextWorkspace.name);

  // Re-enabling Workspace should not trigger OnContextSourceDisabled().
  ON_CALL(mock_account_settings_service_,
          GetBoolean(AccountSettingWithName(
              account_settings::kAccountSettingContextWorkspace.name)))
      .WillByDefault(Return(true));

  EXPECT_CALL(observer, OnContextSourceDisabled()).Times(0);
  service().OnAccountSettingDataUpdated(
      account_settings::kAccountSettingContextWorkspace.name);

  // Disable Photos while keeping Workspace enabled.
  ON_CALL(mock_account_settings_service_,
          GetBoolean(AccountSettingWithName(
              account_settings::kAccountSettingContextPhotos.name)))
      .WillByDefault(Return(false));

  EXPECT_CALL(observer, OnContextSourceDisabled()).Times(1);
  service().OnAccountSettingDataUpdated(
      account_settings::kAccountSettingContextPhotos.name);
}

}  // namespace
}  // namespace personal_context
