// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/browser/account_preview_metrics_recorder.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/metrics/profile_metrics_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/browser/account_metrics_id_allocator.h"
#include "components/signin/public/browser/account_preview_data.h"
#include "components/signin/public/browser/account_preview_data_service.h"
#include "components/signin/public/browser/account_preview_heuristic.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/signin_constants.h"
#include "components/sync/base/data_type.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace signin {

class AccountPreviewMetricsRecorderTest : public testing::Test {
 public:
  AccountPreviewMetricsRecorderTest() {
    scoped_feature_list_.InitWithFeatures(
        {switches::kEnableAccountPreviewPreferredAccount,
         switches::kEnableAccountPreviewDataFetchOptimizations},
        {});
    SigninPrefs::RegisterProfilePrefs(pref_service_.registry());
    AccountPreviewDataService::RegisterProfilePrefs(pref_service_.registry());
  }

  PrefService* pref_service() { return &pref_service_; }
  IdentityManager* identity_manager() {
    return identity_test_env_.identity_manager();
  }
  IdentityTestEnvironment* identity_test_env() { return &identity_test_env_; }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingPrefServiceSimple pref_service_;
  IdentityTestEnvironment identity_test_env_;
  metrics::ProfileMetricsService profile_metrics_service_{1};
};

TEST_F(AccountPreviewMetricsRecorderTest, RecordMetrics) {
  base::HistogramTester histogram_tester;

  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("user@example.com");
  GaiaId gaia_id = account_info.GetGaiaId();

  account_info = AccountInfo::Builder(account_info)
                     .SetHostedDomain(signin::constants::kNoHostedDomainFound)
                     .SetIsChildAccount(signin::Tribool::kFalse)
                     .Build();
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  SigninPrefs signin_prefs(*pref_service());
  signin::GetOrAllocateAccountMetricsId(signin_prefs, gaia_id);

  AccountPreviewMetricsRecorder recorder(*pref_service(), *identity_manager(),
                                         profile_metrics_service_);

  AccountPreviewData data;
  data.counts[syncer::APPS] = 1;
  data.counts[syncer::DEVICE_INFO] = 12;
  data.counts[syncer::AUTOFILL] = 2;
  data.counts[syncer::AUTOFILL_WALLET_CREDENTIAL] = 3;
  data.counts[syncer::BOOKMARKS] = 4;
  data.counts[syncer::EXTENSIONS] = 5;
  data.counts[syncer::PASSWORDS] = 6;
  data.counts[syncer::PREFERENCES] = 7;
  data.counts[syncer::READING_LIST] = 8;
  data.counts[syncer::SESSIONS] = 9;
  data.counts[syncer::THEMES] = 10;
  data.counts[syncer::AUTOFILL_WALLET_METADATA] = 11;

  recorder.RecordMetrics(gaia_id, data);

  std::string_view prefix =
      "Signin.SmartAccountSelection.OnSyncPreviewFetched.";
  std::string_view account_suffix = ".Account0";

  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "IsManaged", account_suffix}), false, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "IsSupervised", account_suffix}), false, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "IsPrimary", account_suffix}), false, 1);

  // Requested data types are recorded.
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "AUTOFILL", account_suffix}), 2, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "AUTOFILL", account_suffix}) + ".Profile1", 2, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "BOOKMARK", account_suffix}), 4, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "PASSWORD", account_suffix}), 6, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "READING_LIST", account_suffix}), 8, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "WALLET_METADATA", account_suffix}), 11, 1);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "EXTENSION", account_suffix}), 5, 1);
#else
  histogram_tester.ExpectTotalCount(
      base::StrCat({prefix, "EXTENSION", account_suffix}), 0);
#endif

  // Non-requested data types are not recorded.
  histogram_tester.ExpectTotalCount(
      base::StrCat({prefix, "APP", account_suffix}), 0);
  histogram_tester.ExpectTotalCount(
      base::StrCat({prefix, "DEVICE_INFO", account_suffix}), 0);
  histogram_tester.ExpectTotalCount(
      base::StrCat({prefix, "AUTOFILL_WALLET_CREDENTIAL", account_suffix}), 0);
  histogram_tester.ExpectTotalCount(
      base::StrCat({prefix, "PREFERENCE", account_suffix}), 0);
  histogram_tester.ExpectTotalCount(
      base::StrCat({prefix, "SESSION", account_suffix}), 0);
  histogram_tester.ExpectTotalCount(
      base::StrCat({prefix, "THEME", account_suffix}), 0);
}

TEST_F(AccountPreviewMetricsRecorderTest, RecordMetricsLegacyDataTypes) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      switches::kEnableAccountPreviewDataFetchOptimizations,
      {{switches::kAccountPreviewDataReducedTypes.name, "false"}});
  base::HistogramTester histogram_tester;

  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("user@example.com");
  GaiaId gaia_id = account_info.GetGaiaId();

  account_info = AccountInfo::Builder(account_info)
                     .SetHostedDomain(signin::constants::kNoHostedDomainFound)
                     .SetIsChildAccount(signin::Tribool::kFalse)
                     .Build();
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  SigninPrefs signin_prefs(*pref_service());
  signin::GetOrAllocateAccountMetricsId(signin_prefs, gaia_id);

  AccountPreviewMetricsRecorder recorder(*pref_service(), *identity_manager(),
                                         profile_metrics_service_);

  AccountPreviewData data;
  data.counts[syncer::APPS] = 1;
  data.counts[syncer::DEVICE_INFO] = 12;
  data.counts[syncer::AUTOFILL] = 2;
  data.counts[syncer::AUTOFILL_WALLET_CREDENTIAL] = 3;
  data.counts[syncer::BOOKMARKS] = 4;
  data.counts[syncer::EXTENSIONS] = 5;
  data.counts[syncer::PASSWORDS] = 6;
  data.counts[syncer::PREFERENCES] = 7;
  data.counts[syncer::READING_LIST] = 8;
  data.counts[syncer::SESSIONS] = 9;
  data.counts[syncer::THEMES] = 10;
  data.counts[syncer::AUTOFILL_WALLET_METADATA] = 11;

  recorder.RecordMetrics(gaia_id, data);

  std::string_view prefix =
      "Signin.SmartAccountSelection.OnSyncPreviewFetched.";
  std::string_view account_suffix = ".Account0";

  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "IsManaged", account_suffix}), false, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "IsSupervised", account_suffix}), false, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "IsPrimary", account_suffix}), false, 1);

  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "APP", account_suffix}), 1, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "DEVICE_INFO", account_suffix}), 12, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "APP", account_suffix}) + ".Profile1", 1, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "AUTOFILL", account_suffix}), 2, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "AUTOFILL_WALLET_CREDENTIAL", account_suffix}), 3,
      1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "BOOKMARK", account_suffix}), 4, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "EXTENSION", account_suffix}), 5, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "PASSWORD", account_suffix}), 6, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "PREFERENCE", account_suffix}), 7, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "READING_LIST", account_suffix}), 8, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "SESSION", account_suffix}), 9, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "THEME", account_suffix}), 10, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "WALLET_METADATA", account_suffix}), 11, 1);
}

TEST_F(AccountPreviewMetricsRecorderTest, RecordMetricsSupervised) {
  base::HistogramTester histogram_tester;

  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("supervised@example.com");
  GaiaId gaia_id = account_info.GetGaiaId();

  account_info = AccountInfo::Builder(account_info)
                     .SetHostedDomain(signin::constants::kNoHostedDomainFound)
                     .SetIsChildAccount(signin::Tribool::kTrue)
                     .Build();
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  SigninPrefs signin_prefs(*pref_service());
  signin::GetOrAllocateAccountMetricsId(signin_prefs, gaia_id);

  AccountPreviewMetricsRecorder recorder(*pref_service(), *identity_manager(),
                                         profile_metrics_service_);

  AccountPreviewData data;
  recorder.RecordMetrics(gaia_id, data);

  std::string_view prefix =
      "Signin.SmartAccountSelection.OnSyncPreviewFetched.";
  std::string_view account_suffix = ".Account0";

  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "IsSupervised", account_suffix}), true, 1);
}

TEST_F(AccountPreviewMetricsRecorderTest, DropAccountsAboveFive) {
  base::HistogramTester histogram_tester;

  SigninPrefs signin_prefs(*pref_service());
  for (int i = 0; i < 5; ++i) {
    signin::GetOrAllocateAccountMetricsId(
        signin_prefs, GaiaId("gaia_id_" + base::NumberToString(i)));
  }

  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("user5@example.com");
  GaiaId gaia_id = account_info.GetGaiaId();

  account_info = AccountInfo::Builder(account_info)
                     .SetHostedDomain(signin::constants::kNoHostedDomainFound)
                     .Build();
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  AccountPreviewMetricsRecorder recorder(*pref_service(), *identity_manager(),
                                         profile_metrics_service_);

  AccountPreviewData data;
  recorder.RecordMetrics(gaia_id, data);

  std::string_view prefix =
      "Signin.SmartAccountSelection.OnSyncPreviewFetched.";
  EXPECT_TRUE(histogram_tester.GetTotalCountsForPrefix(prefix).empty());
}

TEST_F(AccountPreviewMetricsRecorderTest, RecordMetricsProfileOverflow) {
  base::HistogramTester histogram_tester;

  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable("user@example.com");
  GaiaId gaia_id = account_info.GetGaiaId();

  account_info = AccountInfo::Builder(account_info)
                     .SetHostedDomain(signin::constants::kNoHostedDomainFound)
                     .SetIsChildAccount(signin::Tribool::kFalse)
                     .Build();
  identity_test_env()->UpdateAccountInfoForAccount(account_info);

  SigninPrefs signin_prefs(*pref_service());
  signin::GetOrAllocateAccountMetricsId(signin_prefs, gaia_id);

  metrics::ProfileMetricsService overflow_service(25);
  AccountPreviewMetricsRecorder recorder(*pref_service(), *identity_manager(),
                                         overflow_service);

  AccountPreviewData data;
  data.counts[syncer::BOOKMARKS] = 1;
  data.counts[syncer::PASSWORDS] = 12;

  recorder.RecordMetrics(gaia_id, data);

  std::string_view prefix =
      "Signin.SmartAccountSelection.OnSyncPreviewFetched.";
  std::string_view account_suffix = ".Account0";

  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "BOOKMARK", account_suffix}), 1, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "PASSWORD", account_suffix}), 12, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({prefix, "BOOKMARK", account_suffix, ".Profile20Plus"}), 1,
      1);
}

TEST_F(AccountPreviewMetricsRecorderTest,
       RecordSelectionHeuristicScores_SignedOutProfile_SingleAccount) {
  base::HistogramTester histogram_tester;
  AccountPreviewMetricsRecorder recorder(*pref_service(), *identity_manager(),
                                         profile_metrics_service_);

  AccountPreviewData data;
  data.counts[syncer::PASSWORDS] = switches::kPasswordsQ3Threshold.Get();
  data.counts[syncer::BOOKMARKS] = switches::kBookmarksMedianThreshold.Get();
  // Passwords (Q3 -> score 8) + Bookmarks (Median -> score 4) = 12.

  AccountPreviewHeuristicContext ctx{
      .gaia_id = GaiaId("user0"),
      .preview_data = &data,
  };

  std::vector<AccountPreviewHeuristicContext> accounts = {ctx};
  recorder.RecordSelectionHeuristicResult(
      accounts, ComputePreferredAccountForSignin(accounts));

  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristic.Reason",
      AccountPreviewSelectionReason::kSyncDataScore, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristic.Reason.Profile1",
      AccountPreviewSelectionReason::kSyncDataScore, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.PreferredAccount.SingleAccount", 12, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.PreferredAccount.SingleAccount.Profile1",
      12, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.PreferredAccount.MultipleAccounts", 0);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.PrimaryAccount.SingleAccount", 0);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.PrimaryAccount.MultipleAccounts", 0);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.IsPrimaryDifferentFromPreferred"
      ".SingleAccount",
      0);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.IsPrimaryDifferentFromPreferred"
      ".MultipleAccounts",
      0);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.OtherAccount", 0);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.OtherAccount.Profile1", 0);

  EXPECT_EQ(pref_service()->GetTime(
                prefs::kAccountPreviewSelectionHeuristicScoresLastRecordedPref),
            base::Time::Now());
}

TEST_F(AccountPreviewMetricsRecorderTest,
       RecordSelectionHeuristicScores_SignedInProfile_SingleAccount) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_info = identity_test_env()->MakePrimaryAccountAvailable(
      "user0@gmail.com", ConsentLevel::kSignin);

  AccountPreviewMetricsRecorder recorder(*pref_service(), *identity_manager(),
                                         profile_metrics_service_);

  AccountPreviewData data;
  data.counts[syncer::PASSWORDS] = switches::kPasswordsQ3Threshold.Get();
  data.counts[syncer::BOOKMARKS] = switches::kBookmarksMedianThreshold.Get();
  // Score = 12

  AccountPreviewHeuristicContext ctx{
      .gaia_id = primary_info.GetGaiaId(),
      .preview_data = &data,
  };

  std::vector<AccountPreviewHeuristicContext> accounts = {ctx};
  recorder.RecordSelectionHeuristicResult(
      accounts, ComputePreferredAccountForSignin(accounts));

  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristic.Reason",
      AccountPreviewSelectionReason::kSyncDataScore, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristic.Reason.Profile1",
      AccountPreviewSelectionReason::kSyncDataScore, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.PrimaryAccount.SingleAccount", 12, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.PrimaryAccount.SingleAccount.Profile1",
      12, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.PreferredAccount.SingleAccount", 12, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.PreferredAccount.SingleAccount.Profile1",
      12, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.IsPrimaryDifferentFromPreferred"
      ".SingleAccount",
      false, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.IsPrimaryDifferentFromPreferred"
      ".SingleAccount.Profile1",
      false, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.OtherAccount", 0);
}

TEST_F(AccountPreviewMetricsRecorderTest,
       RecordSelectionHeuristicScores_SignedInProfile_PrimaryEqualsPreferred) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_info = identity_test_env()->MakePrimaryAccountAvailable(
      "user0@gmail.com", ConsentLevel::kSignin);

  AccountPreviewMetricsRecorder recorder(*pref_service(), *identity_manager(),
                                         profile_metrics_service_);

  AccountPreviewData data0;
  data0.counts[syncer::PASSWORDS] = switches::kPasswordsQ3Threshold.Get();
  data0.counts[syncer::BOOKMARKS] = switches::kBookmarksMedianThreshold.Get();
  // Score = 8 + 4 = 12

  AccountPreviewData data1;
  data1.counts[syncer::PASSWORDS] = switches::kPasswordsMedianThreshold.Get();
  // Score = 4

  AccountPreviewData data2;
  data2.counts[syncer::PASSWORDS] = switches::kPasswordsMedianThreshold.Get();
  data2.counts[syncer::AUTOFILL] = switches::kAutofillQ1Threshold.Get();
  // Score = 4 + 2 = 6

  AccountPreviewHeuristicContext ctx0{
      .gaia_id = primary_info.GetGaiaId(),
      .preview_data = &data0,
  };
  AccountPreviewHeuristicContext ctx1{
      .gaia_id = GaiaId("user1"),
      .preview_data = &data1,
  };
  AccountPreviewHeuristicContext ctx2{
      .gaia_id = GaiaId("user2"),
      .preview_data = &data2,
  };

  std::vector<AccountPreviewHeuristicContext> accounts = {ctx0, ctx1, ctx2};
  recorder.RecordSelectionHeuristicResult(
      accounts, ComputePreferredAccountForSignin(accounts));

  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristic.Reason",
      AccountPreviewSelectionReason::kSyncDataScore, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristic.Reason.Profile1",
      AccountPreviewSelectionReason::kSyncDataScore, 1);

  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.PrimaryAccount.MultipleAccounts", 12, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.PrimaryAccount.MultipleAccounts.Profile1",
      12, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.PreferredAccount.MultipleAccounts", 12,
      1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.PreferredAccount.MultipleAccounts."
      "Profile1",
      12, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.IsPrimaryDifferentFromPreferred"
      ".MultipleAccounts",
      false, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.IsPrimaryDifferentFromPreferred"
      ".MultipleAccounts.Profile1",
      false, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.OtherAccount", 6, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.OtherAccount.Profile1", 6, 1);
}

TEST_F(
    AccountPreviewMetricsRecorderTest,
    RecordSelectionHeuristicScores_SignedInProfile_PrimaryDifferentFromPreferred_NoOther) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_info = identity_test_env()->MakePrimaryAccountAvailable(
      "user0@gmail.com", ConsentLevel::kSignin);

  AccountPreviewMetricsRecorder recorder(*pref_service(), *identity_manager(),
                                         profile_metrics_service_);

  AccountPreviewData data0;
  data0.counts[syncer::PASSWORDS] = switches::kPasswordsQ1Threshold.Get();
  // Score = 2, single device

  AccountPreviewData data1;
  data1.counts[syncer::PASSWORDS] = switches::kPasswordsQ3Threshold.Get();
  data1.counts[syncer::BOOKMARKS] = switches::kBookmarksMedianThreshold.Get();
  DevicePreview device;
  device.form_factor =
      sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE;
  data1.devices.push_back(device);
  // Score = 12, cross device

  AccountPreviewHeuristicContext ctx0{
      .gaia_id = primary_info.GetGaiaId(),
      .preview_data = &data0,
  };
  AccountPreviewHeuristicContext ctx1{
      .gaia_id = GaiaId("user1"),
      .preview_data = &data1,
  };

  std::vector<AccountPreviewHeuristicContext> accounts = {ctx0, ctx1};
  recorder.RecordSelectionHeuristicResult(
      accounts, ComputePreferredAccountForSignin(accounts));

  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristic.Reason",
      AccountPreviewSelectionReason::kSyncDataScore, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristic.Reason.Profile1",
      AccountPreviewSelectionReason::kSyncDataScore, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.PrimaryAccount.MultipleAccounts", 2, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.PreferredAccount.MultipleAccounts", 12,
      1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.IsPrimaryDifferentFromPreferred"
      ".MultipleAccounts",
      true, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.IsPrimaryDifferentFromPreferred"
      ".MultipleAccounts.Profile1",
      true, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.OtherAccount", 0);
}

TEST_F(
    AccountPreviewMetricsRecorderTest,
    RecordSelectionHeuristicScores_SignedInProfile_PrimaryDifferentFromPreferred_WithOther) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_info = identity_test_env()->MakePrimaryAccountAvailable(
      "user0@gmail.com", ConsentLevel::kSignin);

  AccountPreviewMetricsRecorder recorder(*pref_service(), *identity_manager(),
                                         profile_metrics_service_);

  AccountPreviewData data0;
  data0.counts[syncer::PASSWORDS] = switches::kPasswordsQ1Threshold.Get();
  // Score = 2, single device

  AccountPreviewData data1;
  data1.counts[syncer::PASSWORDS] = switches::kPasswordsQ3Threshold.Get();
  data1.counts[syncer::BOOKMARKS] = switches::kBookmarksMedianThreshold.Get();
  DevicePreview device;
  device.form_factor =
      sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE;
  data1.devices.push_back(device);
  // Score = 12, cross device

  AccountPreviewData data2;
  data2.counts[syncer::PASSWORDS] = switches::kPasswordsMedianThreshold.Get();
  // Score = 4

  AccountPreviewData data3;
  data3.counts[syncer::PASSWORDS] = switches::kPasswordsMedianThreshold.Get();
  data3.counts[syncer::AUTOFILL] = switches::kAutofillQ1Threshold.Get();
  data3.counts[syncer::AUTOFILL_WALLET_METADATA] =
      switches::kAutofillWalletMetadataQ1Threshold.Get();
  // Score = 4 + 2 + 2 = 8

  AccountPreviewHeuristicContext ctx0{
      .gaia_id = primary_info.GetGaiaId(),
      .preview_data = &data0,
  };
  AccountPreviewHeuristicContext ctx1{
      .gaia_id = GaiaId("user1"),
      .preview_data = &data1,
  };
  AccountPreviewHeuristicContext ctx2{
      .gaia_id = GaiaId("user2"),
      .preview_data = &data2,
  };
  AccountPreviewHeuristicContext ctx3{
      .gaia_id = GaiaId("user3"),
      .preview_data = &data3,
  };

  std::vector<AccountPreviewHeuristicContext> accounts = {ctx0, ctx1, ctx2,
                                                          ctx3};
  recorder.RecordSelectionHeuristicResult(
      accounts, ComputePreferredAccountForSignin(accounts));

  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristic.Reason",
      AccountPreviewSelectionReason::kSyncDataScore, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristic.Reason.Profile1",
      AccountPreviewSelectionReason::kSyncDataScore, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.PrimaryAccount.MultipleAccounts", 2, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.PreferredAccount.MultipleAccounts", 12,
      1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.IsPrimaryDifferentFromPreferred"
      ".MultipleAccounts",
      true, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.IsPrimaryDifferentFromPreferred"
      ".MultipleAccounts.Profile1",
      true, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.OtherAccount", 8, 1);
}

TEST_F(AccountPreviewMetricsRecorderTest,
       RecordSelectionHeuristicScores_Priority1_NonRegularDefault) {
  base::HistogramTester histogram_tester;
  AccountPreviewMetricsRecorder recorder(*pref_service(), *identity_manager(),
                                         profile_metrics_service_);

  AccountPreviewData data0;
  AccountPreviewData data1;
  data1.counts[syncer::PASSWORDS] = switches::kPasswordsQ3Threshold.Get();

  AccountPreviewHeuristicContext ctx0{
      .gaia_id = GaiaId("user0"),
      .preview_data = &data0,
      .is_managed = true,
  };
  AccountPreviewHeuristicContext ctx1{
      .gaia_id = GaiaId("user1"),
      .preview_data = &data1,
  };

  std::vector<AccountPreviewHeuristicContext> accounts = {ctx0, ctx1};
  recorder.RecordSelectionHeuristicResult(
      accounts, ComputePreferredAccountForSignin(accounts));

  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristic.Reason",
      AccountPreviewSelectionReason::kNonRegularDefault, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristic.Reason.Profile1",
      AccountPreviewSelectionReason::kNonRegularDefault, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.PrimaryAccount.MultipleAccounts", 0);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.PrimaryAccount.SingleAccount", 0);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.PreferredAccount.MultipleAccounts", 0);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.PreferredAccount.SingleAccount", 0);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.IsPrimaryDifferentFromPreferred"
      ".MultipleAccounts",
      0);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.IsPrimaryDifferentFromPreferred"
      ".SingleAccount",
      0);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.OtherAccount", 0);
  EXPECT_EQ(pref_service()->GetTime(
                prefs::kAccountPreviewSelectionHeuristicScoresLastRecordedPref),
            base::Time::Now());
}

TEST_F(AccountPreviewMetricsRecorderTest,
       RecordSelectionHeuristicScores_Priority2_AGAAccount) {
  base::HistogramTester histogram_tester;
  AccountPreviewMetricsRecorder recorder(*pref_service(), *identity_manager(),
                                         profile_metrics_service_);

  AccountPreviewData data0;
  data0.counts[syncer::PASSWORDS] = switches::kPasswordsMedianThreshold.Get();

  AccountPreviewData data1;
  data1.counts[syncer::PASSWORDS] = switches::kPasswordsQ3Threshold.Get();

  AccountPreviewHeuristicContext ctx0{
      .gaia_id = GaiaId("user0"),
      .preview_data = &data0,
  };
  AccountPreviewHeuristicContext ctx1{
      .gaia_id = GaiaId("user1"),
      .preview_data = &data1,
      .is_external_app_primary = true,
  };

  std::vector<AccountPreviewHeuristicContext> accounts = {ctx0, ctx1};
  recorder.RecordSelectionHeuristicResult(
      accounts, ComputePreferredAccountForSignin(accounts));

  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristic.Reason",
      AccountPreviewSelectionReason::kExternalAppPrimary, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristic.Reason.Profile1",
      AccountPreviewSelectionReason::kExternalAppPrimary, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.PrimaryAccount.MultipleAccounts", 0);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.PrimaryAccount.SingleAccount", 0);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.PreferredAccount.MultipleAccounts", 0);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.PreferredAccount.SingleAccount", 0);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.IsPrimaryDifferentFromPreferred"
      ".MultipleAccounts",
      0);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.IsPrimaryDifferentFromPreferred"
      ".SingleAccount",
      0);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.OtherAccount", 0);
  EXPECT_EQ(pref_service()->GetTime(
                prefs::kAccountPreviewSelectionHeuristicScoresLastRecordedPref),
            base::Time::Now());
}

TEST_F(
    AccountPreviewMetricsRecorderTest,
    RecordSelectionHeuristicScores_Priority2_AGAAccountDifferentFromPrimary) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_info = identity_test_env()->MakePrimaryAccountAvailable(
      "user0@gmail.com", ConsentLevel::kSignin);
  AccountPreviewMetricsRecorder recorder(*pref_service(), *identity_manager(),
                                         profile_metrics_service_);

  AccountPreviewData data;
  data.counts[syncer::PASSWORDS] = switches::kPasswordsMedianThreshold.Get();
  std::vector<AccountPreviewHeuristicContext> accounts = {
      {.gaia_id = primary_info.GetGaiaId(),
       .preview_data = &data,
       .is_primary = true},
      {.gaia_id = GaiaId("user1"),
       .preview_data = &data,
       .is_external_app_primary = true},
  };
  recorder.RecordSelectionHeuristicResult(
      accounts, ComputePreferredAccountForSignin(accounts));

  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristic.Reason",
      AccountPreviewSelectionReason::kExternalAppPrimary, 1);
  constexpr char kExpectedHistogram[] =
      "Signin.SelectionHeuristicScore.IsPrimaryDifferentFromPreferred"
      ".ExternalAppPrimary.MultipleAccounts";
  EXPECT_THAT(
      histogram_tester.GetTotalCountsForPrefix(
          "Signin.SelectionHeuristicScore."),
      testing::UnorderedElementsAre(
          testing::Pair(kExpectedHistogram, 1),
          testing::Pair(base::StrCat({kExpectedHistogram, ".Profile1"}), 1)));
  histogram_tester.ExpectUniqueSample(kExpectedHistogram, true, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({kExpectedHistogram, ".Profile1"}), true, 1);
  EXPECT_EQ(pref_service()->GetTime(
                prefs::kAccountPreviewSelectionHeuristicScoresLastRecordedPref),
            base::Time::Now());
}

TEST_F(AccountPreviewMetricsRecorderTest,
       RecordSelectionHeuristicScores_Priority2_AGAAccountIsPrimary) {
  base::HistogramTester histogram_tester;
  AccountInfo primary_info = identity_test_env()->MakePrimaryAccountAvailable(
      "user0@gmail.com", ConsentLevel::kSignin);
  AccountPreviewMetricsRecorder recorder(*pref_service(), *identity_manager(),
                                         profile_metrics_service_);

  AccountPreviewData data;
  data.counts[syncer::PASSWORDS] = switches::kPasswordsMedianThreshold.Get();
  // Managed accounts are excluded from the regular account count suffix.
  std::vector<AccountPreviewHeuristicContext> accounts = {
      {.gaia_id = primary_info.GetGaiaId(),
       .preview_data = &data,
       .is_primary = true,
       .is_external_app_primary = true},
      {.gaia_id = GaiaId("user1"), .preview_data = &data, .is_managed = true},
  };
  recorder.RecordSelectionHeuristicResult(
      accounts, ComputePreferredAccountForSignin(accounts));

  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristic.Reason",
      AccountPreviewSelectionReason::kExternalAppPrimary, 1);
  constexpr char kExpectedHistogram[] =
      "Signin.SelectionHeuristicScore.IsPrimaryDifferentFromPreferred"
      ".ExternalAppPrimary.SingleAccount";
  EXPECT_THAT(
      histogram_tester.GetTotalCountsForPrefix(
          "Signin.SelectionHeuristicScore."),
      testing::UnorderedElementsAre(
          testing::Pair(kExpectedHistogram, 1),
          testing::Pair(base::StrCat({kExpectedHistogram, ".Profile1"}), 1)));
  histogram_tester.ExpectUniqueSample(kExpectedHistogram, false, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({kExpectedHistogram, ".Profile1"}), false, 1);
}

TEST_F(AccountPreviewMetricsRecorderTest,
       RecordSelectionHeuristicScores_DailyRateLimit) {
  base::HistogramTester histogram_tester;
  AccountPreviewMetricsRecorder recorder(*pref_service(), *identity_manager(),
                                         profile_metrics_service_);

  AccountPreviewData data;
  data.counts[syncer::PASSWORDS] = switches::kPasswordsQ3Threshold.Get();

  AccountPreviewHeuristicContext ctx{
      .gaia_id = GaiaId("user0"),
      .preview_data = &data,
  };

  std::vector<AccountPreviewHeuristicContext> accounts = {ctx};

  // 1st recording succeeds.
  recorder.RecordSelectionHeuristicResult(
      accounts, ComputePreferredAccountForSignin(accounts));
  histogram_tester.ExpectTotalCount("Signin.SelectionHeuristic.Reason", 1);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.PreferredAccount.SingleAccount", 1);

  // 2nd call immediately after is rate-limited.
  recorder.RecordSelectionHeuristicResult(
      accounts, ComputePreferredAccountForSignin(accounts));
  histogram_tester.ExpectTotalCount("Signin.SelectionHeuristic.Reason", 1);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.PreferredAccount.SingleAccount", 1);

  // Fast forward 23 hours -> still rate-limited.
  task_environment_.FastForwardBy(base::Hours(23));
  recorder.RecordSelectionHeuristicResult(
      accounts, ComputePreferredAccountForSignin(accounts));
  histogram_tester.ExpectTotalCount("Signin.SelectionHeuristic.Reason", 1);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.PreferredAccount.SingleAccount", 1);

  // Fast forward 2 more hours (total 25 hours) -> records again.
  task_environment_.FastForwardBy(base::Hours(2));
  recorder.RecordSelectionHeuristicResult(
      accounts, ComputePreferredAccountForSignin(accounts));
  histogram_tester.ExpectTotalCount("Signin.SelectionHeuristic.Reason", 2);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.PreferredAccount.SingleAccount", 2);
}

TEST_F(AccountPreviewMetricsRecorderTest,
       RecordSwitchingHeuristicResultAndDailyRateLimit) {
  base::HistogramTester histogram_tester;
  AccountPreviewMetricsRecorder recorder(*pref_service(), *identity_manager(),
                                         profile_metrics_service_);

  AccountPreviewData primary_data;
  AccountPreviewData secondary_data;
  secondary_data.counts[syncer::PASSWORDS] =
      switches::kPasswordsQ1Threshold.Get();
  secondary_data.devices.push_back(DevicePreview{});

  AccountPreviewHeuristicContext primary_ctx{
      .gaia_id = GaiaId("primary"),
      .preview_data = &primary_data,
      .is_primary = true,
  };
  AccountPreviewHeuristicContext secondary_ctx{
      .gaia_id = GaiaId("secondary"),
      .preview_data = &secondary_data,
  };

  std::vector<AccountPreviewHeuristicContext> accounts = {primary_ctx,
                                                          secondary_ctx};
  AccountSwitchingSelectionResult result =
      ComputeAccountSwitchingSelection(accounts);

  // 1st recording succeeds.
  recorder.RecordSwitchingHeuristicResult(result);
  histogram_tester.ExpectUniqueSample(
      "Signin.SwitchingHeuristic.WouldShowPromo2",
      AccountSwitchingSelectionOutcome::kWouldShowLowPrimaryScore, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SwitchingHeuristic.WouldShowPromo2.Profile1",
      AccountSwitchingSelectionOutcome::kWouldShowLowPrimaryScore, 1);
  EXPECT_EQ(pref_service()->GetTime(
                prefs::kAccountPreviewSwitchingHeuristicLastRecordedPref),
            base::Time::Now());

  // 2nd call immediately after is rate-limited.
  recorder.RecordSwitchingHeuristicResult(result);
  histogram_tester.ExpectTotalCount("Signin.SwitchingHeuristic.WouldShowPromo2",
                                    1);

  // Fast forward 23 hours -> still rate-limited.
  task_environment_.FastForwardBy(base::Hours(23));
  recorder.RecordSwitchingHeuristicResult(result);
  histogram_tester.ExpectTotalCount("Signin.SwitchingHeuristic.WouldShowPromo2",
                                    1);

  // Fast forward 2 more hours (total 25 hours) -> records again.
  task_environment_.FastForwardBy(base::Hours(2));
  recorder.RecordSwitchingHeuristicResult(result);
  histogram_tester.ExpectTotalCount("Signin.SwitchingHeuristic.WouldShowPromo2",
                                    2);
}

TEST_F(AccountPreviewMetricsRecorderTest,
       RecordSelectionHeuristicScores_NoSelectionSignedInOnOtherProfile) {
  base::HistogramTester histogram_tester;
  AccountPreviewMetricsRecorder recorder(*pref_service(), *identity_manager(),
                                         profile_metrics_service_);

  AccountPreviewData data0;
  data0.counts[syncer::PASSWORDS] = switches::kPasswordsQ3Threshold.Get();

  AccountPreviewHeuristicContext ctx0{
      .gaia_id = GaiaId("user0"),
      .preview_data = &data0,
      .is_signed_in_on_other_profile = true,
  };

  std::vector<AccountPreviewHeuristicContext> accounts = {ctx0};
  recorder.RecordSelectionHeuristicResult(
      accounts, ComputePreferredAccountForSignin(accounts));

  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristic.Reason",
      AccountPreviewSelectionReason::kNoSelectionSignedInOnOtherProfile, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristic.Reason.Profile1",
      AccountPreviewSelectionReason::kNoSelectionSignedInOnOtherProfile, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.PreferredAccount.SingleAccount", 0);
  EXPECT_EQ(pref_service()->GetTime(
                prefs::kAccountPreviewSelectionHeuristicScoresLastRecordedPref),
            base::Time::Now());
}

TEST_F(AccountPreviewMetricsRecorderTest, RecordBlessedAccountStatus) {
  using Status = AccountPreviewMetricsRecorder::BlessedAccountStatus;
  constexpr auto kAccessPoint = signin_metrics::AccessPoint::kBookmarkBubble;

  AccountPreviewMetricsRecorder recorder(*pref_service(), *identity_manager(),
                                         profile_metrics_service_);

  static constexpr struct {
    Status status;
    std::string_view suffix;
  } kCases[] = {
      {Status::kBlessedAccount, "BlessedAccount"},
      {Status::kOtherAccountWithBlessedAvailable,
       "OtherAccountWithBlessedAvailable"},
      {Status::kNoBlessedAccount, "NoBlessedAccount"},
      {Status::kSingleAccount, "SingleAccount"},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.suffix);
    base::HistogramTester histogram_tester;
    recorder.RecordBlessedAccountStatus(test_case.status, kAccessPoint);

    const std::string histogram_name =
        base::StrCat({"Signin.BlessedAccount.SigninStatus.", test_case.suffix});
    EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                    "Signin.BlessedAccount.SigninStatus."),
                testing::UnorderedElementsAre(
                    testing::Pair(histogram_name, 1),
                    testing::Pair(histogram_name + ".Profile1", 1)));
    histogram_tester.ExpectUniqueSample(histogram_name, kAccessPoint, 1);
    histogram_tester.ExpectUniqueSample(histogram_name + ".Profile1",
                                        kAccessPoint, 1);
  }
}

TEST_F(AccountPreviewMetricsRecorderTest,
       RecordDailyBlessedAccountState_SignedIn) {
  using State = AccountPreviewMetricsRecorder::BlessedAccountDailyState;
  AccountInfo primary_info = identity_test_env()->MakePrimaryAccountAvailable(
      "primary@gmail.com", ConsentLevel::kSignin);
  AccountPreviewMetricsRecorder recorder(*pref_service(), *identity_manager(),
                                         profile_metrics_service_);

  AccountPreviewData low_data;
  low_data.counts[syncer::PASSWORDS] = switches::kPasswordsQ1Threshold.Get();
  AccountPreviewData low_cross_device_data = low_data;
  low_cross_device_data.devices.push_back(DevicePreview{});
  AccountPreviewData high_cross_device_data;
  high_cross_device_data.counts[syncer::PASSWORDS] =
      switches::kPasswordsQ3Threshold.Get();
  high_cross_device_data.devices.push_back(DevicePreview{});

  auto record_and_expect =
      [&](std::vector<AccountPreviewHeuristicContext> accounts,
          State expected_state) {
        pref_service()->ClearPref(
            prefs::kAccountPreviewDailyStateLastRecordedPref);
        base::HistogramTester histogram_tester;
        recorder.RecordDailyBlessedAccountState(
            accounts, ComputePreferredAccountForSignin(accounts),
            ComputeAccountSwitchingSelection(accounts));
        EXPECT_THAT(
            histogram_tester.GetTotalCountsForPrefix(
                "Signin.BlessedAccount.DailyState."),
            testing::UnorderedElementsAre(
                testing::Pair("Signin.BlessedAccount.DailyState.SignedIn", 1),
                testing::Pair("Signin.BlessedAccount.DailyState.SignedIn."
                              "Profile1",
                              1)));
        histogram_tester.ExpectUniqueSample(
            "Signin.BlessedAccount.DailyState.SignedIn", expected_state, 1);
        histogram_tester.ExpectUniqueSample(
            "Signin.BlessedAccount.DailyState.SignedIn.Profile1",
            expected_state, 1);
      };

  // Single account (even without preview data).
  record_and_expect({{.gaia_id = primary_info.GetGaiaId(),
                      .preview_data = &low_data,
                      .is_primary = true}},
                    State::kSingleAccount);
  record_and_expect({{.gaia_id = primary_info.GetGaiaId(),
                      .preview_data = nullptr,
                      .is_primary = true}},
                    State::kSingleAccount);

  // Primary is blessed (sync data score).
  record_and_expect(
      {{.gaia_id = primary_info.GetGaiaId(),
        .preview_data = &high_cross_device_data,
        .is_primary = true},
       {.gaia_id = GaiaId("secondary"), .preview_data = &low_data}},
      State::kBlessedAccount);

  // Primary is blessed (AGA external app primary).
  record_and_expect({{.gaia_id = primary_info.GetGaiaId(),
                      .preview_data = &low_data,
                      .is_primary = true,
                      .is_external_app_primary = true},
                     {.gaia_id = GaiaId("secondary"),
                      .preview_data = &high_cross_device_data}},
                    State::kBlessedAccount);

  // Primary is not blessed, but not switching-eligible (primary already has
  // other devices).
  record_and_expect({{.gaia_id = primary_info.GetGaiaId(),
                      .preview_data = &low_cross_device_data,
                      .is_primary = true},
                     {.gaia_id = GaiaId("secondary"),
                      .preview_data = &high_cross_device_data}},
                    State::kOtherAccountWithBlessedAvailable);

  // Primary is not blessed and switching heuristic would show promo.
  record_and_expect({{.gaia_id = primary_info.GetGaiaId(),
                      .preview_data = &low_data,
                      .is_primary = true},
                     {.gaia_id = GaiaId("secondary"),
                      .preview_data = &high_cross_device_data}},
                    State::kOtherAccountWithSwitchingEligible);

  // No blessed account: managed primary.
  record_and_expect({{.gaia_id = primary_info.GetGaiaId(),
                      .preview_data = &low_data,
                      .is_primary = true,
                      .is_managed = true},
                     {.gaia_id = GaiaId("secondary"),
                      .preview_data = &high_cross_device_data}},
                    State::kNoBlessedAccount);

  // Incomplete data: regular secondary missing preview data.
  record_and_expect({{.gaia_id = primary_info.GetGaiaId(),
                      .preview_data = &low_data,
                      .is_primary = true},
                     {.gaia_id = GaiaId("secondary"), .preview_data = nullptr}},
                    State::kIncompleteData);

  // Incomplete data: regular secondary missing preview data even when primary
  // is AGA external app primary.
  record_and_expect({{.gaia_id = primary_info.GetGaiaId(),
                      .preview_data = &low_data,
                      .is_primary = true,
                      .is_external_app_primary = true},
                     {.gaia_id = GaiaId("secondary"), .preview_data = nullptr}},
                    State::kIncompleteData);

  // Non-regular secondary missing preview data does not block a blessed
  // account.
  record_and_expect({{.gaia_id = primary_info.GetGaiaId(),
                      .preview_data = &high_cross_device_data,
                      .is_primary = true},
                     {.gaia_id = GaiaId("secondary"),
                      .preview_data = nullptr,
                      .is_managed = true}},
                    State::kBlessedAccount);

  // No blessed account: preferred secondary already signed in on another
  // profile (e.g. after switching into a new profile).
  record_and_expect({{.gaia_id = primary_info.GetGaiaId(),
                      .preview_data = &low_data,
                      .is_primary = true},
                     {.gaia_id = GaiaId("secondary"),
                      .preview_data = &high_cross_device_data,
                      .is_signed_in_on_other_profile = true}},
                    State::kNoBlessedAccount);

  // Daily rate limit: records once, suppresses calls within 23 hours, and
  // records again after 24 hours.
  std::vector<AccountPreviewHeuristicContext> rate_limit_accounts = {
      {.gaia_id = primary_info.GetGaiaId(),
       .preview_data = &high_cross_device_data,
       .is_primary = true},
      {.gaia_id = GaiaId("secondary"), .preview_data = &low_data},
  };
  const AccountPreviewSelectionResult selection =
      ComputePreferredAccountForSignin(rate_limit_accounts);
  const AccountSwitchingSelectionResult switching =
      ComputeAccountSwitchingSelection(rate_limit_accounts);
  {
    pref_service()->ClearPref(prefs::kAccountPreviewDailyStateLastRecordedPref);
    base::HistogramTester histogram_tester;
    recorder.RecordDailyBlessedAccountState(rate_limit_accounts, selection,
                                            switching);
    histogram_tester.ExpectUniqueSample(
        "Signin.BlessedAccount.DailyState.SignedIn", State::kBlessedAccount, 1);

    task_environment_.FastForwardBy(base::Hours(22));
    recorder.RecordDailyBlessedAccountState(rate_limit_accounts, selection,
                                            switching);
    histogram_tester.ExpectUniqueSample(
        "Signin.BlessedAccount.DailyState.SignedIn", State::kBlessedAccount, 1);

    task_environment_.FastForwardBy(base::Hours(2));
    recorder.RecordDailyBlessedAccountState(rate_limit_accounts, selection,
                                            switching);
    histogram_tester.ExpectUniqueSample(
        "Signin.BlessedAccount.DailyState.SignedIn", State::kBlessedAccount, 2);
  }

  // Primary account in persistent auth error.
  identity_test_env()->SetInvalidRefreshTokenForPrimaryAccount();
  record_and_expect({{.gaia_id = primary_info.GetGaiaId(),
                      .preview_data = nullptr,
                      .is_primary = true},
                     {.gaia_id = GaiaId("secondary"),
                      .preview_data = &high_cross_device_data}},
                    State::kPrimaryAccountInAuthError);
}

TEST_F(AccountPreviewMetricsRecorderTest,
       RecordDailyBlessedAccountState_SignedOut) {
  using State = AccountPreviewMetricsRecorder::BlessedAccountDailyState;
  AccountPreviewMetricsRecorder recorder(*pref_service(), *identity_manager(),
                                         profile_metrics_service_);

  AccountPreviewData low_data;
  low_data.counts[syncer::PASSWORDS] = switches::kPasswordsQ1Threshold.Get();
  AccountPreviewData high_data;
  high_data.counts[syncer::PASSWORDS] = switches::kPasswordsQ3Threshold.Get();
  high_data.devices.push_back(DevicePreview{});

  // Empty contexts do not record or update the rate-limit timestamp.
  {
    base::HistogramTester histogram_tester;
    recorder.RecordDailyBlessedAccountState(
        {}, ComputePreferredAccountForSignin({}),
        ComputeAccountSwitchingSelection({}));
    EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                    "Signin.BlessedAccount.DailyState."),
                testing::IsEmpty());
    EXPECT_TRUE(pref_service()
                    ->GetTime(prefs::kAccountPreviewDailyStateLastRecordedPref)
                    .is_null());
  }

  auto record_and_expect =
      [&](std::vector<AccountPreviewHeuristicContext> accounts,
          State expected_state) {
        pref_service()->ClearPref(
            prefs::kAccountPreviewDailyStateLastRecordedPref);
        base::HistogramTester histogram_tester;
        recorder.RecordDailyBlessedAccountState(
            accounts, ComputePreferredAccountForSignin(accounts),
            ComputeAccountSwitchingSelection(accounts));
        EXPECT_THAT(
            histogram_tester.GetTotalCountsForPrefix(
                "Signin.BlessedAccount.DailyState."),
            testing::UnorderedElementsAre(
                testing::Pair("Signin.BlessedAccount.DailyState.SignedOut", 1),
                testing::Pair("Signin.BlessedAccount.DailyState.SignedOut."
                              "Profile1",
                              1)));
        histogram_tester.ExpectUniqueSample(
            "Signin.BlessedAccount.DailyState.SignedOut", expected_state, 1);
        histogram_tester.ExpectUniqueSample(
            "Signin.BlessedAccount.DailyState.SignedOut.Profile1",
            expected_state, 1);
      };

  // Single account.
  record_and_expect({{.gaia_id = GaiaId("user0"), .preview_data = &low_data}},
                    State::kSingleAccount);

  // Default account is blessed.
  record_and_expect({{.gaia_id = GaiaId("user0"), .preview_data = &high_data},
                     {.gaia_id = GaiaId("user1"), .preview_data = &low_data}},
                    State::kBlessedAccount);

  // Non-default account is blessed (sync data score).
  record_and_expect({{.gaia_id = GaiaId("user0"), .preview_data = &low_data},
                     {.gaia_id = GaiaId("user1"), .preview_data = &high_data}},
                    State::kOtherAccountWithBlessedAvailable);

  // Non-default account is blessed (AGA external app primary).
  record_and_expect({{.gaia_id = GaiaId("user0"), .preview_data = &high_data},
                     {.gaia_id = GaiaId("user1"),
                      .preview_data = &low_data,
                      .is_external_app_primary = true}},
                    State::kOtherAccountWithBlessedAvailable);

  // No blessed account: managed default.
  record_and_expect({{.gaia_id = GaiaId("user0"),
                      .preview_data = &low_data,
                      .is_managed = true},
                     {.gaia_id = GaiaId("user1"), .preview_data = &high_data}},
                    State::kNoBlessedAccount);

  // Incomplete data: regular candidate missing preview data.
  record_and_expect({{.gaia_id = GaiaId("user0"), .preview_data = &low_data},
                     {.gaia_id = GaiaId("user1"), .preview_data = nullptr}},
                    State::kIncompleteData);

  // No blessed account: preferred account already signed in on another profile.
  record_and_expect({{.gaia_id = GaiaId("user0"), .preview_data = &low_data},
                     {.gaia_id = GaiaId("user1"),
                      .preview_data = &high_data,
                      .is_signed_in_on_other_profile = true}},
                    State::kNoBlessedAccount);
}

}  // namespace signin
