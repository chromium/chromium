// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/webdata/addresses/contact_info_data_type_controller.h"

#include <memory>

#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "components/signin/public/identity_manager/account_managed_status_finder_outcome.h"
#include "components/sync/base/features.h"
#include "components/sync/service/data_type_controller.h"
#include "components/sync/test/mock_data_type_controller_delegate.h"
#include "components/sync/test/test_sync_service.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_CHROMEOS)
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace autofill {
namespace {

using PreconditionContext = syncer::DataTypeController::PreconditionContext;
using PreconditionState = syncer::DataTypeController::PreconditionState;
using signin::AccountManagedStatusFinderOutcome;
using testing::Test;

#if BUILDFLAG(IS_CHROMEOS)
using testing::Values;
using testing::WithParamInterface;

constexpr std::string_view kDasherPreconditionOutcomeHistogram =
    "Autofill.ContactInfo.DasherPreconditionOutcome";

ContactInfoChromeOsDeviceInfoGetter MakeConstantDeviceInfoGetter(
    ContactInfoChromeOsDeviceInfo device_info) {
  return base::BindRepeating(
      [](ContactInfoChromeOsDeviceInfo info)
          -> std::optional<ContactInfoChromeOsDeviceInfo> { return info; },
      std::move(device_info));
}
#endif  // BUILDFLAG(IS_CHROMEOS)

class ContactInfoDataTypeControllerTest : public Test {
 public:
  ContactInfoDataTypeControllerTest() {
    CreateController(
#if BUILDFLAG(IS_CHROMEOS)
        MakeConstantDeviceInfoGetter({.is_enterprise_managed = false})
#endif  // BUILDFLAG(IS_CHROMEOS)
    );
  }

  void CreateController(
#if BUILDFLAG(IS_CHROMEOS)
      ContactInfoChromeOsDeviceInfoGetter chromeos_device_info_getter
#endif  // BUILDFLAG(IS_CHROMEOS)
  ) {
    controller_ = std::make_unique<ContactInfoDataTypeController>(
        std::make_unique<syncer::MockDataTypeControllerDelegate>(),
        std::make_unique<syncer::MockDataTypeControllerDelegate>(),
        &sync_service_,
        /*batch_uploader=*/nullptr
#if BUILDFLAG(IS_CHROMEOS)
        ,
        std::move(chromeos_device_info_getter)
#endif  // BUILDFLAG(IS_CHROMEOS)
    );
  }

  PreconditionState GetPreconditionState(
      AccountManagedStatusFinderOutcome account_managed_status) const {
    return controller_->GetPreconditionState(
        PreconditionContext(account_managed_status));
  }

  syncer::TestSyncService sync_service_;
  std::unique_ptr<syncer::DataTypeController> controller_;
};

// Tests that consumer and @google.com accounts remain eligible when the Dasher
// feature flag is disabled.
TEST_F(ContactInfoDataTypeControllerTest,
       DasherFlagDisabledAllowsConsumerAndGoogleAccounts) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      syncer::kSyncEnableContactInfoDataTypeForDasherUsers);

  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kConsumerGmail),
      PreconditionState::kPreconditionsMet);
  EXPECT_EQ(GetPreconditionState(
                AccountManagedStatusFinderOutcome::kConsumerWellKnown),
            PreconditionState::kPreconditionsMet);
  EXPECT_EQ(GetPreconditionState(
                AccountManagedStatusFinderOutcome::kConsumerNotWellKnown),
            PreconditionState::kPreconditionsMet);
  EXPECT_EQ(GetPreconditionState(
                AccountManagedStatusFinderOutcome::kEnterpriseGoogleDotCom),
            PreconditionState::kPreconditionsMet);
}

// Tests that enterprise accounts stop and clear data when the Dasher flag is
// disabled without emitting Dasher precondition UMA samples on ChromeOS.
TEST_F(ContactInfoDataTypeControllerTest,
       DasherFlagDisabledStopsAndClearsDataForEnterpriseAccount) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      syncer::kSyncEnableContactInfoDataTypeForDasherUsers);
#if BUILDFLAG(IS_CHROMEOS)
  base::HistogramTester histogram_tester;
#endif  // BUILDFLAG(IS_CHROMEOS)

  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kEnterprise),
      PreconditionState::kMustStopAndClearData);
  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kEnterprise),
      PreconditionState::kMustStopAndClearData);
#if BUILDFLAG(IS_CHROMEOS)
  histogram_tester.ExpectTotalCount(kDasherPreconditionOutcomeHistogram, 0);
#endif  // BUILDFLAG(IS_CHROMEOS)
}

// Tests that undetermined account statuses stop and keep data when the Dasher
// flag is disabled.
TEST_F(ContactInfoDataTypeControllerTest,
       DasherFlagDisabledKeepsDataForUndeterminedAccounts) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      syncer::kSyncEnableContactInfoDataTypeForDasherUsers);

  EXPECT_EQ(GetPreconditionState(AccountManagedStatusFinderOutcome::kPending),
            PreconditionState::kMustStopAndKeepData);
  EXPECT_EQ(GetPreconditionState(AccountManagedStatusFinderOutcome::kError),
            PreconditionState::kMustStopAndKeepData);
  EXPECT_EQ(GetPreconditionState(AccountManagedStatusFinderOutcome::kTimeout),
            PreconditionState::kMustStopAndKeepData);
}

// Tests that enabling the Dasher flag allows all account statuses when not
// blocked by ChromeOS DPM restrictions, and logs kAllowed once for enterprise
// accounts on ChromeOS.
TEST_F(ContactInfoDataTypeControllerTest,
       DasherFlagEnabledAllowsEnterpriseAndUndetermined) {
  base::test::ScopedFeatureList feature_list{
      syncer::kSyncEnableContactInfoDataTypeForDasherUsers};
#if BUILDFLAG(IS_CHROMEOS)
  base::HistogramTester histogram_tester;
#endif  // BUILDFLAG(IS_CHROMEOS)

  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kConsumerGmail),
      PreconditionState::kPreconditionsMet);
  EXPECT_EQ(GetPreconditionState(
                AccountManagedStatusFinderOutcome::kConsumerWellKnown),
            PreconditionState::kPreconditionsMet);
  EXPECT_EQ(GetPreconditionState(
                AccountManagedStatusFinderOutcome::kConsumerNotWellKnown),
            PreconditionState::kPreconditionsMet);
  EXPECT_EQ(GetPreconditionState(
                AccountManagedStatusFinderOutcome::kEnterpriseGoogleDotCom),
            PreconditionState::kPreconditionsMet);
  EXPECT_EQ(GetPreconditionState(AccountManagedStatusFinderOutcome::kPending),
            PreconditionState::kPreconditionsMet);
  EXPECT_EQ(GetPreconditionState(AccountManagedStatusFinderOutcome::kError),
            PreconditionState::kPreconditionsMet);
  EXPECT_EQ(GetPreconditionState(AccountManagedStatusFinderOutcome::kTimeout),
            PreconditionState::kPreconditionsMet);
#if BUILDFLAG(IS_CHROMEOS)
  histogram_tester.ExpectTotalCount(kDasherPreconditionOutcomeHistogram, 0);
#endif  // BUILDFLAG(IS_CHROMEOS)

  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kEnterprise),
      PreconditionState::kPreconditionsMet);
  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kEnterprise),
      PreconditionState::kPreconditionsMet);
#if BUILDFLAG(IS_CHROMEOS)
  histogram_tester.ExpectUniqueSample(
      kDasherPreconditionOutcomeHistogram,
      ContactInfoDasherPreconditionOutcome::kAllowed, 1);
#endif  // BUILDFLAG(IS_CHROMEOS)
}

// Tests that precondition checks return kMustStopAndKeepData after Sync
// shutdown.
TEST_F(ContactInfoDataTypeControllerTest, AfterSyncShutdownStopsAndKeepsData) {
  sync_service_.Shutdown();

  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kConsumerGmail),
      PreconditionState::kMustStopAndKeepData);
}

#if BUILDFLAG(IS_CHROMEOS)
// Tests that the ChromeOS device info getter is not invoked when the Dasher
// flag is disabled.
TEST_F(ContactInfoDataTypeControllerTest,
       DasherFlagDisabledDoesNotInvokeDeviceInfoGetter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      syncer::kSyncEnableContactInfoDataTypeForDasherUsers);
  CreateController(
      base::BindRepeating([]() -> std::optional<ContactInfoChromeOsDeviceInfo> {
        ADD_FAILURE()
            << "Device info getter must not run when flag is disabled";
        return ContactInfoChromeOsDeviceInfo{.is_enterprise_managed = false};
      }));

  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kEnterprise),
      PreconditionState::kMustStopAndClearData);
  EXPECT_EQ(GetPreconditionState(AccountManagedStatusFinderOutcome::kPending),
            PreconditionState::kMustStopAndKeepData);
  EXPECT_EQ(GetPreconditionState(AccountManagedStatusFinderOutcome::kError),
            PreconditionState::kMustStopAndKeepData);
  EXPECT_EQ(GetPreconditionState(AccountManagedStatusFinderOutcome::kTimeout),
            PreconditionState::kMustStopAndKeepData);
}

// Tests that the ChromeOS device info getter is not invoked for consumer or
// @google.com accounts even when the Dasher flag is enabled.
TEST_F(ContactInfoDataTypeControllerTest,
       DasherFlagEnabledDoesNotInvokeGetterForConsumerOrGoogleAccounts) {
  base::test::ScopedFeatureList feature_list{
      syncer::kSyncEnableContactInfoDataTypeForDasherUsers};
  CreateController(
      base::BindRepeating([]() -> std::optional<ContactInfoChromeOsDeviceInfo> {
        ADD_FAILURE() << "Device info getter must not run for consumer or "
                         "@google.com accounts";
        return ContactInfoChromeOsDeviceInfo{.is_enterprise_managed = true,
                                             .country_code = "de"};
      }));
  base::HistogramTester histogram_tester;

  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kConsumerGmail),
      PreconditionState::kPreconditionsMet);
  EXPECT_EQ(GetPreconditionState(
                AccountManagedStatusFinderOutcome::kConsumerWellKnown),
            PreconditionState::kPreconditionsMet);
  EXPECT_EQ(GetPreconditionState(
                AccountManagedStatusFinderOutcome::kConsumerNotWellKnown),
            PreconditionState::kPreconditionsMet);
  EXPECT_EQ(GetPreconditionState(
                AccountManagedStatusFinderOutcome::kEnterpriseGoogleDotCom),
            PreconditionState::kPreconditionsMet);
  histogram_tester.ExpectTotalCount(kDasherPreconditionOutcomeHistogram, 0);
}

// Tests that enterprise and undetermined accounts on managed ChromeOS devices
// in non-DPM countries are allowed, and kAllowed is logged only for enterprise
// accounts.
TEST_F(ContactInfoDataTypeControllerTest,
       DasherFlagEnabledAllowsManagedDeviceInNonDpmCountries) {
  base::test::ScopedFeatureList feature_list{
      syncer::kSyncEnableContactInfoDataTypeForDasherUsers};

  for (std::string_view country : {"us", "US", "jp", "ca", "au", "dk", "DK"}) {
    SCOPED_TRACE(country);
    CreateController(MakeConstantDeviceInfoGetter(
        {.is_enterprise_managed = true, .country_code = std::string(country)}));
    base::HistogramTester histogram_tester;

    EXPECT_EQ(GetPreconditionState(AccountManagedStatusFinderOutcome::kPending),
              PreconditionState::kPreconditionsMet);
    EXPECT_EQ(GetPreconditionState(AccountManagedStatusFinderOutcome::kError),
              PreconditionState::kPreconditionsMet);
    EXPECT_EQ(GetPreconditionState(AccountManagedStatusFinderOutcome::kTimeout),
              PreconditionState::kPreconditionsMet);
    histogram_tester.ExpectTotalCount(kDasherPreconditionOutcomeHistogram, 0);

    EXPECT_EQ(
        GetPreconditionState(AccountManagedStatusFinderOutcome::kEnterprise),
        PreconditionState::kPreconditionsMet);
    histogram_tester.ExpectUniqueSample(
        kDasherPreconditionOutcomeHistogram,
        ContactInfoDasherPreconditionOutcome::kAllowed, 1);
  }
}

// Tests that enterprise and undetermined accounts on unmanaged ChromeOS devices
// in DPM countries remain allowed and log kAllowed once for enterprise
// accounts.
TEST_F(ContactInfoDataTypeControllerTest,
       DasherFlagEnabledAllowsUnmanagedDeviceInDpmCountry) {
  base::test::ScopedFeatureList feature_list{
      syncer::kSyncEnableContactInfoDataTypeForDasherUsers};
  CreateController(MakeConstantDeviceInfoGetter(
      {.is_enterprise_managed = false, .country_code = "de"}));
  base::HistogramTester histogram_tester;

  EXPECT_EQ(GetPreconditionState(AccountManagedStatusFinderOutcome::kPending),
            PreconditionState::kPreconditionsMet);
  EXPECT_EQ(GetPreconditionState(AccountManagedStatusFinderOutcome::kError),
            PreconditionState::kPreconditionsMet);
  EXPECT_EQ(GetPreconditionState(AccountManagedStatusFinderOutcome::kTimeout),
            PreconditionState::kPreconditionsMet);
  histogram_tester.ExpectTotalCount(kDasherPreconditionOutcomeHistogram, 0);

  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kEnterprise),
      PreconditionState::kPreconditionsMet);
  histogram_tester.ExpectUniqueSample(
      kDasherPreconditionOutcomeHistogram,
      ContactInfoDasherPreconditionOutcome::kAllowed, 1);
}

struct BlockedChromeOsCase {
  std::optional<bool> is_enterprise_managed;
  std::string_view country_code;
  ContactInfoDasherPreconditionOutcome expected_outcome;
};

class ContactInfoDataTypeControllerBlockedChromeOsTest
    : public ContactInfoDataTypeControllerTest,
      public WithParamInterface<BlockedChromeOsCase> {};

// Tests that blocked ChromeOS device states (DPM countries, unknown/malformed
// countries, and unknown enrollment) stop and clear data for enterprise
// accounts, keep data for undetermined accounts, and leave consumer/@google.com
// accounts unaffected.
TEST_P(ContactInfoDataTypeControllerBlockedChromeOsTest,
       BlocksEnterpriseAndUndeterminedAccounts) {
  const BlockedChromeOsCase& test_case = GetParam();
  base::test::ScopedFeatureList feature_list{
      syncer::kSyncEnableContactInfoDataTypeForDasherUsers};
  CreateController(MakeConstantDeviceInfoGetter(
      {.is_enterprise_managed = test_case.is_enterprise_managed,
       .country_code = std::string(test_case.country_code)}));
  base::HistogramTester histogram_tester;

  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kConsumerGmail),
      PreconditionState::kPreconditionsMet);
  EXPECT_EQ(GetPreconditionState(
                AccountManagedStatusFinderOutcome::kEnterpriseGoogleDotCom),
            PreconditionState::kPreconditionsMet);
  EXPECT_EQ(GetPreconditionState(AccountManagedStatusFinderOutcome::kPending),
            PreconditionState::kMustStopAndKeepData);
  EXPECT_EQ(GetPreconditionState(AccountManagedStatusFinderOutcome::kError),
            PreconditionState::kMustStopAndKeepData);
  EXPECT_EQ(GetPreconditionState(AccountManagedStatusFinderOutcome::kTimeout),
            PreconditionState::kMustStopAndKeepData);
  histogram_tester.ExpectTotalCount(kDasherPreconditionOutcomeHistogram, 0);

  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kEnterprise),
      PreconditionState::kMustStopAndClearData);
  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kEnterprise),
      PreconditionState::kMustStopAndClearData);
  histogram_tester.ExpectUniqueSample(kDasherPreconditionOutcomeHistogram,
                                      test_case.expected_outcome, 1);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    ContactInfoDataTypeControllerBlockedChromeOsTest,
    Values(
        // DPM countries (including uppercase and overseas territories).
        BlockedChromeOsCase{
            true, "ac",
            ContactInfoDasherPreconditionOutcome::kBlockedByChromeOsDpmCountry},
        BlockedChromeOsCase{
            true, "de",
            ContactInfoDasherPreconditionOutcome::kBlockedByChromeOsDpmCountry},
        BlockedChromeOsCase{
            true, "DE",
            ContactInfoDasherPreconditionOutcome::kBlockedByChromeOsDpmCountry},
        BlockedChromeOsCase{
            true, "fr",
            ContactInfoDasherPreconditionOutcome::kBlockedByChromeOsDpmCountry},
        BlockedChromeOsCase{
            true, "gb",
            ContactInfoDasherPreconditionOutcome::kBlockedByChromeOsDpmCountry},
        BlockedChromeOsCase{
            true, "ch",
            ContactInfoDasherPreconditionOutcome::kBlockedByChromeOsDpmCountry},
        BlockedChromeOsCase{
            true, "re",
            ContactInfoDasherPreconditionOutcome::kBlockedByChromeOsDpmCountry},
        BlockedChromeOsCase{
            true, "ic",
            ContactInfoDasherPreconditionOutcome::kBlockedByChromeOsDpmCountry},
        BlockedChromeOsCase{
            true, "ea",
            ContactInfoDasherPreconditionOutcome::kBlockedByChromeOsDpmCountry},
        BlockedChromeOsCase{
            true, "gg",
            ContactInfoDasherPreconditionOutcome::kBlockedByChromeOsDpmCountry},
        BlockedChromeOsCase{
            true, "gi",
            ContactInfoDasherPreconditionOutcome::kBlockedByChromeOsDpmCountry},
        BlockedChromeOsCase{
            true, "im",
            ContactInfoDasherPreconditionOutcome::kBlockedByChromeOsDpmCountry},
        BlockedChromeOsCase{
            true, "je",
            ContactInfoDasherPreconditionOutcome::kBlockedByChromeOsDpmCountry},
        BlockedChromeOsCase{
            true, "bm",
            ContactInfoDasherPreconditionOutcome::kBlockedByChromeOsDpmCountry},
        BlockedChromeOsCase{
            true, "ta",
            ContactInfoDasherPreconditionOutcome::kBlockedByChromeOsDpmCountry},
        // Empty, unknown, or malformed country codes.
        BlockedChromeOsCase{true, "",
                            ContactInfoDasherPreconditionOutcome::
                                kBlockedByChromeOsUnknownCountry},
        BlockedChromeOsCase{true, "zz",
                            ContactInfoDasherPreconditionOutcome::
                                kBlockedByChromeOsUnknownCountry},
        BlockedChromeOsCase{true, "xx",
                            ContactInfoDasherPreconditionOutcome::
                                kBlockedByChromeOsUnknownCountry},
        BlockedChromeOsCase{true, "XX",
                            ContactInfoDasherPreconditionOutcome::
                                kBlockedByChromeOsUnknownCountry},
        BlockedChromeOsCase{true, " de ",
                            ContactInfoDasherPreconditionOutcome::
                                kBlockedByChromeOsUnknownCountry},
        BlockedChromeOsCase{true, "deu",
                            ContactInfoDasherPreconditionOutcome::
                                kBlockedByChromeOsUnknownCountry},
        BlockedChromeOsCase{true, "12",
                            ContactInfoDasherPreconditionOutcome::
                                kBlockedByChromeOsUnknownCountry},
        // Unavailable device enrollment state.
        BlockedChromeOsCase{std::nullopt, "us",
                            ContactInfoDasherPreconditionOutcome::
                                kBlockedByChromeOsUnknownEnrollment}));

// Tests that when device info is temporarily absent (e.g. during browser
// shutdown), Dasher preconditions stop and keep data without logging UMA.
TEST_F(ContactInfoDataTypeControllerTest,
       StopsAndKeepsDataWithoutUmaWhenDeviceInfoAbsent) {
  base::test::ScopedFeatureList feature_list{
      syncer::kSyncEnableContactInfoDataTypeForDasherUsers};
  CreateController(
      base::BindRepeating([]() -> std::optional<ContactInfoChromeOsDeviceInfo> {
        return std::nullopt;
      }));
  base::HistogramTester histogram_tester;

  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kEnterprise),
      PreconditionState::kMustStopAndKeepData);
  EXPECT_EQ(GetPreconditionState(AccountManagedStatusFinderOutcome::kPending),
            PreconditionState::kMustStopAndKeepData);
  EXPECT_EQ(GetPreconditionState(AccountManagedStatusFinderOutcome::kError),
            PreconditionState::kMustStopAndKeepData);
  EXPECT_EQ(GetPreconditionState(AccountManagedStatusFinderOutcome::kTimeout),
            PreconditionState::kMustStopAndKeepData);
  histogram_tester.ExpectTotalCount(kDasherPreconditionOutcomeHistogram, 0);
}

// Tests that explicit passphrase users are stopped before evaluating Dasher
// preconditions or recording Dasher UMA metrics.
TEST_F(ContactInfoDataTypeControllerTest,
       ExplicitPassphraseTakesPrecedenceOverDasherEvaluationAndUma) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{syncer::
                                kSyncEnableContactInfoDataTypeForDasherUsers},
      /*disabled_features=*/{
          syncer::kSyncEnableContactInfoDataTypeForCustomPassphraseUsers});
  CreateController(
      base::BindRepeating([]() -> std::optional<ContactInfoChromeOsDeviceInfo> {
        ADD_FAILURE()
            << "Getter must not run when blocked by explicit passphrase";
        return ContactInfoChromeOsDeviceInfo{.is_enterprise_managed = false};
      }));
  sync_service_.SetIsUsingExplicitPassphrase(true);
  base::HistogramTester histogram_tester;

  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kConsumerGmail),
      PreconditionState::kMustStopAndClearData);
  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kEnterprise),
      PreconditionState::kMustStopAndClearData);
  histogram_tester.ExpectTotalCount(kDasherPreconditionOutcomeHistogram, 0);
}

// Tests that explicit passphrase users are allowed when the custom passphrase
// feature flag is enabled.
TEST_F(ContactInfoDataTypeControllerTest,
       ExplicitPassphraseAllowedWhenCustomPassphraseEnabled) {
  base::test::ScopedFeatureList feature_list{
      syncer::kSyncEnableContactInfoDataTypeForCustomPassphraseUsers};
  sync_service_.SetIsUsingExplicitPassphrase(true);

  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kConsumerGmail),
      PreconditionState::kPreconditionsMet);
}

// Tests that Dasher precondition UMA is recorded only when the outcome
// transitions to a new value, deduplicating repeated evaluations.
TEST_F(ContactInfoDataTypeControllerTest,
       RecordsDasherPreconditionOutcomeOnTransitionsOnly) {
  base::test::ScopedFeatureList feature_list{
      syncer::kSyncEnableContactInfoDataTypeForDasherUsers};
  ContactInfoChromeOsDeviceInfo device_info{.is_enterprise_managed = true,
                                            .country_code = ""};
  CreateController(base::BindLambdaForTesting(
      [&]() -> std::optional<ContactInfoChromeOsDeviceInfo> {
        return device_info;
      }));
  base::HistogramTester histogram_tester;

  // Non-enterprise and pending evaluations do not emit Dasher outcomes.
  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kConsumerGmail),
      PreconditionState::kPreconditionsMet);
  EXPECT_EQ(GetPreconditionState(AccountManagedStatusFinderOutcome::kPending),
            PreconditionState::kMustStopAndKeepData);
  histogram_tester.ExpectTotalCount(kDasherPreconditionOutcomeHistogram, 0);

  // First evaluation emits once; repeated identical calls are deduplicated.
  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kEnterprise),
      PreconditionState::kMustStopAndClearData);
  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kEnterprise),
      PreconditionState::kMustStopAndClearData);
  EXPECT_THAT(
      histogram_tester.GetAllSamples(kDasherPreconditionOutcomeHistogram),
      base::BucketsAre(base::Bucket(ContactInfoDasherPreconditionOutcome::
                                        kBlockedByChromeOsUnknownCountry,
                                    1)));

  // Transition to kAllowed emits a new sample, deduplicated even across an
  // interleaved non-enterprise check.
  device_info.country_code = "us";
  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kEnterprise),
      PreconditionState::kPreconditionsMet);
  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kConsumerGmail),
      PreconditionState::kPreconditionsMet);
  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kEnterprise),
      PreconditionState::kPreconditionsMet);
  EXPECT_THAT(
      histogram_tester.GetAllSamples(kDasherPreconditionOutcomeHistogram),
      base::BucketsAre(
          base::Bucket(ContactInfoDasherPreconditionOutcome::kAllowed, 1),
          base::Bucket(ContactInfoDasherPreconditionOutcome::
                           kBlockedByChromeOsUnknownCountry,
                       1)));

  // Transition to kBlockedByChromeOsDpmCountry emits a new sample.
  device_info.country_code = "de";
  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kEnterprise),
      PreconditionState::kMustStopAndClearData);
  EXPECT_THAT(
      histogram_tester.GetAllSamples(kDasherPreconditionOutcomeHistogram),
      base::BucketsAre(
          base::Bucket(ContactInfoDasherPreconditionOutcome::kAllowed, 1),
          base::Bucket(ContactInfoDasherPreconditionOutcome::
                           kBlockedByChromeOsDpmCountry,
                       1),
          base::Bucket(ContactInfoDasherPreconditionOutcome::
                           kBlockedByChromeOsUnknownCountry,
                       1)));

  // Transitioning back to kAllowed emits a second sample, confirming only the
  // most recent outcome is tracked for deduplication.
  device_info.country_code = "us";
  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kEnterprise),
      PreconditionState::kPreconditionsMet);
  EXPECT_THAT(
      histogram_tester.GetAllSamples(kDasherPreconditionOutcomeHistogram),
      base::BucketsAre(
          base::Bucket(ContactInfoDasherPreconditionOutcome::kAllowed, 2),
          base::Bucket(ContactInfoDasherPreconditionOutcome::
                           kBlockedByChromeOsDpmCountry,
                       1),
          base::Bucket(ContactInfoDasherPreconditionOutcome::
                           kBlockedByChromeOsUnknownCountry,
                       1)));

  // Destroy `controller_` before `device_info` goes out of scope since the
  // callback captures `device_info` by reference.
  controller_.reset();
}
#else   // !BUILDFLAG(IS_CHROMEOS)
// Tests that explicit passphrase users are allowed on non-ChromeOS platforms
// where custom passphrase support is enabled by default.
TEST_F(ContactInfoDataTypeControllerTest,
       ExplicitPassphraseAllowedOnNonChromeOs) {
  sync_service_.SetIsUsingExplicitPassphrase(true);

  EXPECT_EQ(
      GetPreconditionState(AccountManagedStatusFinderOutcome::kConsumerGmail),
      PreconditionState::kPreconditionsMet);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace
}  // namespace autofill
