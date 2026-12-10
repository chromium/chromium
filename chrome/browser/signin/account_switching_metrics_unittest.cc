// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/account_switching_metrics.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/json/values_util.h"
#include "base/strings/strcat.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/test/base/testing_profile.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/gaia_id_hash.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "content/public/test/browser_task_environment.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace signin {
namespace {

constexpr char kDaysBeforeSwitchBack[] =
    "Signin.AccountSwitching.DaysBeforeSwitchBack";
constexpr char kDaysSinceSwitch[] = "Signin.AccountSwitching.DaysSinceSwitch";
constexpr char kSessionDuration[] = "Profile.SessionDuration.AccountSwitching";

class AccountSwitchingMetricsTest : public testing::Test {
 protected:
  // Makes `email` the primary account (signing out any existing primary account
  // first) and returns its Gaia ID. Notifies the tags like
  // `GAIAInfoUpdateService`, which is not created in this test.
  GaiaId SignIn(
      std::string_view email,
      std::optional<signin_metrics::AccessPoint> access_point = std::nullopt) {
    SignOut();
    const GaiaId gaia_id =
        adaptor_.identity_test_env()
            ->MakePrimaryAccountAvailable(email, ConsentLevel::kSignin)
            .GetGaiaId();
    OnAccountSwitchingPrimaryAccountSet(*profile_->GetPrefs(), gaia_id,
                                        access_point);
    return gaia_id;
  }

  void SignOut() { adaptor_.identity_test_env()->ClearPrimaryAccount(); }

  void SetTag(const GaiaId& gaia_id,
              SigninPrefs::AccountSwitchingTag tag,
              base::Time switch_time = base::Time::Now()) {
    SigninPrefs(*profile_->GetPrefs())
        .SetAccountSwitchingTag(gaia_id, tag, switch_time);
  }

  // Records an activation on `profile` and expects one `DaysSinceSwitch` sample
  // with `suffix`, or no sample if `suffix` is `std::nullopt`.
  void ExpectActiveSuffix(Profile* profile,
                          std::optional<std::string_view> suffix) {
    base::HistogramTester histogram_tester;
    MaybeRecordAccountSwitchingProfileActive(profile);
    base::HistogramTester::CountsMap expected;
    if (suffix) {
      expected[base::StrCat({kDaysSinceSwitch, *suffix})] = 1;
    }
    EXPECT_EQ(histogram_tester.GetTotalCountsForPrefix(
                  base::StrCat({kDaysSinceSwitch, "."})),
              expected);
  }

  void ExpectActiveSuffix(std::optional<std::string_view> suffix) {
    ExpectActiveSuffix(profile_.get(), suffix);
  }

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  std::unique_ptr<TestingProfile> profile_ =
      IdentityTestEnvironmentProfileAdaptor::
          CreateProfileForIdentityTestEnvironment();
  IdentityTestEnvironmentProfileAdaptor adaptor_{profile_.get()};
};

TEST_F(AccountSwitchingMetricsTest, UntaggedProfileRecordsNothing) {
  base::HistogramTester histogram_tester;
  ExpectActiveSuffix(std::nullopt);
  SignIn("original@gmail.com");
  ExpectActiveSuffix(std::nullopt);
  MaybeRecordAccountSwitchingSessionDuration(profile_.get(), base::Minutes(3));
  EXPECT_TRUE(
      histogram_tester.GetTotalCountsForPrefix(kSessionDuration).empty());
}

TEST_F(AccountSwitchingMetricsTest, RecordsDaysSinceSwitchAndSessionDuration) {
  SetTag(SignIn("target@gmail.com"),
         SigninPrefs::AccountSwitchingTag::kSwitchedTo);
  task_environment_.AdvanceClock(base::Days(7));

  base::HistogramTester histogram_tester;
  MaybeRecordAccountSwitchingProfileActive(profile_.get());
  MaybeRecordAccountSwitchingSessionDuration(profile_.get(), base::Minutes(3));
  histogram_tester.ExpectUniqueSample(
      base::StrCat({kDaysSinceSwitch, ".SwitchedTo"}), 7, 1);
  histogram_tester.ExpectUniqueTimeSample(
      base::StrCat({kSessionDuration, ".SwitchedTo"}), base::Minutes(3), 1);

  // Off-the-record profiles are not recorded directly.
  MaybeRecordAccountSwitchingProfileActive(
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true));
  histogram_tester.ExpectTotalCount(
      base::StrCat({kDaysSinceSwitch, ".SwitchedTo"}), 1);
}

TEST_F(AccountSwitchingMetricsTest, DaysSinceSwitchOverflowAndClockSkew) {
  const GaiaId target_gaia_id = SignIn("target@gmail.com");
  const std::string histogram = base::StrCat({kDaysSinceSwitch, ".SwitchedTo"});
  static constexpr struct {
    int days;
    int bucket;
  } kCases[] = {{30, 30}, {31, 31}, {100, 31}};
  for (const auto& test_case : kCases) {
    base::HistogramTester histogram_tester;
    SetTag(target_gaia_id, SigninPrefs::AccountSwitchingTag::kSwitchedTo,
           base::Time::Now() - base::Days(test_case.days));
    MaybeRecordAccountSwitchingProfileActive(profile_.get());
    histogram_tester.ExpectUniqueSample(histogram, test_case.bucket, 1);
  }

  // The clock moved backwards.
  base::HistogramTester histogram_tester;
  SetTag(target_gaia_id, SigninPrefs::AccountSwitchingTag::kSwitchedTo,
         base::Time::Now() + base::Days(1));
  MaybeRecordAccountSwitchingProfileActive(profile_.get());
  histogram_tester.ExpectTotalCount(histogram, 0);
}

TEST_F(AccountSwitchingMetricsTest, TagFollowsPrimaryAccount) {
  // Arm 1: the profile switched in place from the original account to the
  // target account.
  const GaiaId original_gaia_id = SignIn("original@gmail.com");
  const GaiaId target_gaia_id = SignIn("target@gmail.com");
  const base::Time switch_time = base::Time::Now();
  SigninPrefs prefs(*profile_->GetPrefs());
  MarkInProfileAccountSwitch(*profile_->GetPrefs(), original_gaia_id,
                             target_gaia_id, switch_time);
  EXPECT_EQ(prefs.GetAccountSwitchingTag(original_gaia_id),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(prefs.GetAccountSwitchingTag(target_gaia_id),
            SigninPrefs::AccountSwitchingTag::kSwitchedTo);
  ExpectActiveSuffix(".SwitchedTo");

  task_environment_.AdvanceClock(base::Days(5));
  SignOut();
  ExpectActiveSuffix(std::nullopt);
  SignIn("target@gmail.com");
  ExpectActiveSuffix(".SwitchedTo");
  EXPECT_EQ(prefs.GetAccountSwitchingTag(original_gaia_id),
            SigninPrefs::AccountSwitchingTag::kNone);

  // Returning to the original account transitions it to `kSwitchedBack` while
  // preserving the original switch time.
  SignIn("original@gmail.com");
  EXPECT_EQ(prefs.GetAccountSwitchingTag(original_gaia_id),
            SigninPrefs::AccountSwitchingTag::kSwitchedBack);
  EXPECT_EQ(prefs.GetAccountSwitchingTime(original_gaia_id), switch_time);
  ExpectActiveSuffix(".SwitchedBack");

  SignIn("target@gmail.com");
  ExpectActiveSuffix(".SwitchedTo");

  // A third account permanently clears all tags and the source account hash.
  SignIn("other@gmail.com");
  ExpectActiveSuffix(std::nullopt);
  EXPECT_EQ(
      prefs.FindAccountSwitchedFrom(GaiaIdHash::FromGaiaId(original_gaia_id)),
      std::nullopt);
  SignIn("original@gmail.com");
  ExpectActiveSuffix(std::nullopt);
  SignIn("target@gmail.com");
  ExpectActiveSuffix(std::nullopt);

  // Arm 2: switching to a new profile tags the original account `kSwitchedFrom`
  // in the original profile and the target account `kSwitchedTo` in the new
  // profile.
  std::unique_ptr<TestingProfile> original_profile =
      IdentityTestEnvironmentProfileAdaptor::
          CreateProfileForIdentityTestEnvironment();
  IdentityTestEnvironmentProfileAdaptor original_adaptor(
      original_profile.get());
  original_adaptor.identity_test_env()->MakePrimaryAccountAvailable(
      "original@gmail.com", ConsentLevel::kSignin);
  SignOut();
  SignIn("target@gmail.com");
  MarkNewProfileAccountSwitch(*original_profile->GetPrefs(),
                              *profile_->GetPrefs(), original_gaia_id,
                              target_gaia_id, base::Time::Now());
  EXPECT_EQ(SigninPrefs(*original_profile->GetPrefs())
                .GetAccountSwitchingTag(original_gaia_id),
            SigninPrefs::AccountSwitchingTag::kSwitchedFrom);
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs()).GetAccountSwitchingTag(target_gaia_id),
      SigninPrefs::AccountSwitchingTag::kSwitchedTo);
  ExpectActiveSuffix(original_profile.get(), ".SwitchedFrom");
  ExpectActiveSuffix(".SwitchedTo");
}

TEST_F(AccountSwitchingMetricsTest, SwitchWritersValidateInputsAndClearPrior) {
  const GaiaId original_gaia_id = GetTestGaiaIdForEmail("original@gmail.com");
  const GaiaId target_gaia_id = GetTestGaiaIdForEmail("target@gmail.com");
  const GaiaId other_gaia_id = GetTestGaiaIdForEmail("other@gmail.com");
  const GaiaId prior_gaia_id = GetTestGaiaIdForEmail("prior@gmail.com");
  const base::Time now = base::Time::Now();
  TestingProfile other_profile;
  SigninPrefs prefs(*profile_->GetPrefs());
  SigninPrefs other_prefs(*other_profile.GetPrefs());

  // Seed an existing tag to verify invalid calls are no-ops and do not clear
  // prior tags.
  prefs.SetAccountSwitchingTag(
      other_gaia_id, SigninPrefs::AccountSwitchingTag::kSwitchedTo, now);
  other_prefs.SetAccountSwitchingTag(
      prior_gaia_id, SigninPrefs::AccountSwitchingTag::kSwitchedFrom, now);

  // Invalid inputs for `MarkInProfileAccountSwitch()` are ignored.
  MarkInProfileAccountSwitch(*profile_->GetPrefs(), GaiaId(), target_gaia_id,
                             now);
  MarkInProfileAccountSwitch(*profile_->GetPrefs(), original_gaia_id, GaiaId(),
                             now);
  MarkInProfileAccountSwitch(*profile_->GetPrefs(), original_gaia_id,
                             original_gaia_id, now);
  MarkInProfileAccountSwitch(*profile_->GetPrefs(), original_gaia_id,
                             target_gaia_id, base::Time());
  EXPECT_EQ(prefs.GetAccountSwitchingTag(original_gaia_id),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(prefs.GetAccountSwitchingTag(target_gaia_id),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(prefs.GetAccountSwitchingTag(other_gaia_id),
            SigninPrefs::AccountSwitchingTag::kSwitchedTo);

  // Invalid inputs (including identical PrefServices) for
  // `MarkNewProfileAccountSwitch()` are ignored.
  MarkNewProfileAccountSwitch(*other_profile.GetPrefs(), *profile_->GetPrefs(),
                              GaiaId(), target_gaia_id, now);
  MarkNewProfileAccountSwitch(*other_profile.GetPrefs(), *profile_->GetPrefs(),
                              original_gaia_id, GaiaId(), now);
  MarkNewProfileAccountSwitch(*other_profile.GetPrefs(), *profile_->GetPrefs(),
                              original_gaia_id, original_gaia_id, now);
  MarkNewProfileAccountSwitch(*other_profile.GetPrefs(), *profile_->GetPrefs(),
                              original_gaia_id, target_gaia_id, base::Time());
  MarkNewProfileAccountSwitch(*profile_->GetPrefs(), *profile_->GetPrefs(),
                              original_gaia_id, target_gaia_id, now);
  EXPECT_EQ(other_prefs.GetAccountSwitchingTag(original_gaia_id),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(other_prefs.GetAccountSwitchingTag(prior_gaia_id),
            SigninPrefs::AccountSwitchingTag::kSwitchedFrom);
  EXPECT_EQ(prefs.GetAccountSwitchingTag(target_gaia_id),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(prefs.GetAccountSwitchingTag(other_gaia_id),
            SigninPrefs::AccountSwitchingTag::kSwitchedTo);

  // A subsequent switch clears prior unrelated account tags.
  MarkInProfileAccountSwitch(*profile_->GetPrefs(), original_gaia_id,
                             target_gaia_id, now);
  EXPECT_EQ(prefs.GetAccountSwitchingTag(other_gaia_id),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(prefs.GetAccountSwitchingTag(original_gaia_id),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(prefs.GetAccountSwitchingTag(target_gaia_id),
            SigninPrefs::AccountSwitchingTag::kSwitchedTo);

  MarkInProfileAccountSwitch(*profile_->GetPrefs(), target_gaia_id,
                             other_gaia_id, now);
  EXPECT_EQ(prefs.GetAccountSwitchingTag(original_gaia_id),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(prefs.GetAccountSwitchingTag(target_gaia_id),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(prefs.GetAccountSwitchingTag(other_gaia_id),
            SigninPrefs::AccountSwitchingTag::kSwitchedTo);

  MarkNewProfileAccountSwitch(*other_profile.GetPrefs(), *profile_->GetPrefs(),
                              original_gaia_id, target_gaia_id, now);
  EXPECT_EQ(other_prefs.GetAccountSwitchingTag(prior_gaia_id),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(other_prefs.GetAccountSwitchingTag(original_gaia_id),
            SigninPrefs::AccountSwitchingTag::kSwitchedFrom);
  EXPECT_EQ(prefs.GetAccountSwitchingTag(other_gaia_id),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(prefs.GetAccountSwitchingTag(target_gaia_id),
            SigninPrefs::AccountSwitchingTag::kSwitchedTo);
}

// Arm 2: in the new profile, the original account is tagged `kSwitchedBack`
// preserving the original switch time, and a third account permanently clears
// the tags and source account hash without affecting the original profile.
TEST_F(AccountSwitchingMetricsTest, SignInToSourceAccountInNewProfile) {
  TestingProfile original_profile;
  SigninPrefs original_prefs(*original_profile.GetPrefs());
  SigninPrefs new_prefs(*profile_->GetPrefs());
  const base::Time switch_time = base::Time::Now();
  const GaiaId original_gaia_id = GetTestGaiaIdForEmail("original@gmail.com");
  const GaiaId target_gaia_id = SignIn("target@gmail.com");
  MarkNewProfileAccountSwitch(*original_profile.GetPrefs(),
                              *profile_->GetPrefs(), original_gaia_id,
                              target_gaia_id, switch_time);
  EXPECT_EQ(original_prefs.GetAccountSwitchingTag(original_gaia_id),
            SigninPrefs::AccountSwitchingTag::kSwitchedFrom);
  ExpectActiveSuffix(".SwitchedTo");
  task_environment_.AdvanceClock(base::Days(5));

  // An empty Gaia ID is a no-op and does not clear tags.
  OnAccountSwitchingPrimaryAccountSet(*profile_->GetPrefs(), GaiaId(),
                                      std::nullopt);
  EXPECT_EQ(new_prefs.GetAccountSwitchingTag(target_gaia_id),
            SigninPrefs::AccountSwitchingTag::kSwitchedTo);

  SignOut();
  SignIn("original@gmail.com");
  ExpectActiveSuffix(".SwitchedBack");
  EXPECT_EQ(new_prefs.GetAccountSwitchingTime(original_gaia_id), switch_time);
  SignIn("target@gmail.com");
  ExpectActiveSuffix(".SwitchedTo");

  SignIn("other@gmail.com");
  ExpectActiveSuffix(std::nullopt);
  EXPECT_EQ(new_prefs.FindAccountSwitchedFrom(
                GaiaIdHash::FromGaiaId(original_gaia_id)),
            std::nullopt);
  SignIn("original@gmail.com");
  ExpectActiveSuffix(std::nullopt);
  SignIn("target@gmail.com");
  ExpectActiveSuffix(std::nullopt);
  EXPECT_EQ(original_prefs.GetAccountSwitchingTag(original_gaia_id),
            SigninPrefs::AccountSwitchingTag::kSwitchedFrom);
}

TEST_F(AccountSwitchingMetricsTest,
       SwitchBackSkipsTaggingWhenSwitchTimeIsMissingOrNull) {
  const GaiaId original_gaia_id = GetTestGaiaIdForEmail("original@gmail.com");
  const GaiaId target_gaia_id = SignIn("target@gmail.com");
  SigninPrefs prefs(*profile_->GetPrefs());
  MarkInProfileAccountSwitch(*profile_->GetPrefs(), original_gaia_id,
                             target_gaia_id, base::Time::Now());

  // Missing switch time on the switched-to account skips tagging.
  {
    ScopedDictPrefUpdate update(profile_->GetPrefs(),
                                "signin.accounts_metadata_dict");
    base::DictValue* target_dict = update->FindDict(target_gaia_id.ToString());
    ASSERT_NE(target_dict, nullptr);
    target_dict->Remove("AccountSwitchingTime");
  }
  OnAccountSwitchingPrimaryAccountSet(*profile_->GetPrefs(), original_gaia_id,
                                      std::nullopt);
  EXPECT_EQ(prefs.GetAccountSwitchingTag(original_gaia_id),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(prefs.GetAccountSwitchingTag(target_gaia_id),
            SigninPrefs::AccountSwitchingTag::kSwitchedTo);

  // Null switch time on the switched-to account also skips tagging.
  {
    ScopedDictPrefUpdate update(profile_->GetPrefs(),
                                "signin.accounts_metadata_dict");
    base::DictValue* target_dict = update->FindDict(target_gaia_id.ToString());
    ASSERT_NE(target_dict, nullptr);
    target_dict->Set("AccountSwitchingTime", base::TimeToValue(base::Time()));
  }
  OnAccountSwitchingPrimaryAccountSet(*profile_->GetPrefs(), original_gaia_id,
                                      std::nullopt);
  EXPECT_EQ(prefs.GetAccountSwitchingTag(original_gaia_id),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(prefs.GetAccountSwitchingTag(target_gaia_id),
            SigninPrefs::AccountSwitchingTag::kSwitchedTo);
}

TEST_F(AccountSwitchingMetricsTest, RecordsPickedAndDeletedWithTagBucket) {
  base::HistogramTester histogram_tester;
  const GaiaId original_gaia_id = SignIn("original@gmail.com");
  MaybeRecordAccountSwitchingProfilePicked(profile_.get());
  MaybeRecordAccountSwitchingProfileDeleted(profile_.get());
  histogram_tester.ExpectTotalCount(
      "Signin.AccountSwitching.ProfilePickerSelection", 0);
  histogram_tester.ExpectTotalCount("Signin.AccountSwitching.ProfileDeleted",
                                    0);

  for (const SigninPrefs::AccountSwitchingTag tag :
       {SigninPrefs::AccountSwitchingTag::kSwitchedFrom,
        SigninPrefs::AccountSwitchingTag::kSwitchedTo,
        SigninPrefs::AccountSwitchingTag::kSwitchedBack}) {
    SetTag(original_gaia_id, tag);
    MaybeRecordAccountSwitchingProfilePicked(profile_.get());
    MaybeRecordAccountSwitchingProfileDeleted(profile_.get());
    histogram_tester.ExpectBucketCount(
        "Signin.AccountSwitching.ProfilePickerSelection", tag, 1);
    histogram_tester.ExpectBucketCount("Signin.AccountSwitching.ProfileDeleted",
                                       tag, 1);
  }
  histogram_tester.ExpectTotalCount(
      "Signin.AccountSwitching.ProfilePickerSelection", 3);
  histogram_tester.ExpectTotalCount("Signin.AccountSwitching.ProfileDeleted",
                                    3);
}

TEST_F(AccountSwitchingMetricsTest, DaysBeforeSwitchBackPerSourceAndOverflow) {
  static constexpr struct {
    std::optional<signin_metrics::AccessPoint> access_point;
    std::string_view suffix;
    std::string_view other_suffix;
    int days;
    int expected_bucket;
  } kCases[] = {
      {signin_metrics::AccessPoint::kProfileMenuSwitchAccount, ".ProfileMenu",
       ".Manual", 0, 0},
      {signin_metrics::AccessPoint::kProfileMenuSwitchAccount, ".ProfileMenu",
       ".Manual", 8, 8},
      {signin_metrics::AccessPoint::kProfileMenuSwitchAccount, ".ProfileMenu",
       ".Manual", 9, 9},
      {signin_metrics::AccessPoint::kProfileMenuSwitchAccount, ".ProfileMenu",
       ".Manual", 20, 9},
      {signin_metrics::AccessPoint::kSettings, ".Manual", ".ProfileMenu", 0, 0},
      {signin_metrics::AccessPoint::kSettings, ".Manual", ".ProfileMenu", 28,
       28},
      {signin_metrics::AccessPoint::kSettings, ".Manual", ".ProfileMenu", 29,
       29},
      {signin_metrics::AccessPoint::kSettings, ".Manual", ".ProfileMenu", 100,
       29},
      {std::nullopt, ".Manual", ".ProfileMenu", 5, 5},
  };

  for (const auto& test_case : kCases) {
    SignOut();
    const GaiaId original_gaia_id = SignIn("original@gmail.com");
    const GaiaId target_gaia_id = SignIn("target@gmail.com");
    MarkInProfileAccountSwitch(*profile_->GetPrefs(), original_gaia_id,
                               target_gaia_id, base::Time::Now());
    task_environment_.AdvanceClock(base::Days(test_case.days));

    base::HistogramTester histogram_tester;
    SignIn("original@gmail.com", test_case.access_point);
    histogram_tester.ExpectUniqueSample(
        base::StrCat({kDaysBeforeSwitchBack, test_case.suffix}),
        test_case.expected_bucket, 1);
    histogram_tester.ExpectTotalCount(
        base::StrCat({kDaysBeforeSwitchBack, test_case.other_suffix}), 0);
  }
}

TEST_F(AccountSwitchingMetricsTest, SwitchBackNegativeClockSkewIgnored) {
  static constexpr signin_metrics::AccessPoint kAccessPoints[] = {
      signin_metrics::AccessPoint::kProfileMenuSwitchAccount,
      signin_metrics::AccessPoint::kSettings,
  };

  for (signin_metrics::AccessPoint access_point : kAccessPoints) {
    SignOut();
    const GaiaId original_gaia_id = SignIn("original@gmail.com");
    const GaiaId target_gaia_id = SignIn("target@gmail.com");
    SigninPrefs prefs(*profile_->GetPrefs());
    // Clock moved backwards before switch-back: `switch_time` is in the future.
    MarkInProfileAccountSwitch(*profile_->GetPrefs(), original_gaia_id,
                               target_gaia_id,
                               base::Time::Now() + base::Days(1));
    base::HistogramTester histogram_tester;
    SignIn("original@gmail.com", access_point);
    EXPECT_EQ(prefs.GetAccountSwitchingTag(original_gaia_id),
              SigninPrefs::AccountSwitchingTag::kSwitchedBack);
    EXPECT_TRUE(histogram_tester.GetTotalCountsForPrefix(kDaysBeforeSwitchBack)
                    .empty());
  }
}

TEST_F(AccountSwitchingMetricsTest,
       SwitchBackRecordedOnceOnFirstSwitchBackOnly) {
  const GaiaId original_gaia_id = SignIn("original@gmail.com");
  const GaiaId target_gaia_id = SignIn("target@gmail.com");
  MarkInProfileAccountSwitch(*profile_->GetPrefs(), original_gaia_id,
                             target_gaia_id, base::Time::Now());

  // First switch-back via Profile Menu on day 2 emits ProfileMenu only.
  task_environment_.AdvanceClock(base::Days(2));
  {
    base::HistogramTester histogram_tester;
    SignIn("original@gmail.com",
           signin_metrics::AccessPoint::kProfileMenuSwitchAccount);
    histogram_tester.ExpectUniqueSample(
        base::StrCat({kDaysBeforeSwitchBack, ".ProfileMenu"}), 2, 1);
    histogram_tester.ExpectTotalCount(
        base::StrCat({kDaysBeforeSwitchBack, ".Manual"}), 0);
  }

  // Signing out of the original account and manually signing back into it on
  // day 10 does not emit a spurious Manual sample because it is already tagged
  // `kSwitchedBack`.
  task_environment_.AdvanceClock(base::Days(8));
  SignOut();
  {
    base::HistogramTester histogram_tester;
    SignIn("original@gmail.com", signin_metrics::AccessPoint::kSettings);
    EXPECT_TRUE(histogram_tester.GetTotalCountsForPrefix(kDaysBeforeSwitchBack)
                    .empty());
  }

  // Switching back to the target account and returning to the original account
  // again (via Profile Menu or manual) also emits nothing.
  SignIn("target@gmail.com");
  {
    base::HistogramTester histogram_tester;
    SignIn("original@gmail.com",
           signin_metrics::AccessPoint::kProfileMenuSwitchAccount);
    EXPECT_TRUE(histogram_tester.GetTotalCountsForPrefix(kDaysBeforeSwitchBack)
                    .empty());
  }
  SignIn("target@gmail.com");
  {
    base::HistogramTester histogram_tester;
    SignIn("original@gmail.com", std::nullopt);
    EXPECT_TRUE(histogram_tester.GetTotalCountsForPrefix(kDaysBeforeSwitchBack)
                    .empty());
  }

  // A third account clears tags and source account hash so subsequent sign-in
  // to the original account emits nothing.
  SignIn("other@gmail.com");
  {
    base::HistogramTester histogram_tester;
    SignIn("original@gmail.com",
           signin_metrics::AccessPoint::kProfileMenuSwitchAccount);
    EXPECT_TRUE(histogram_tester.GetTotalCountsForPrefix(kDaysBeforeSwitchBack)
                    .empty());
  }
}

}  // namespace
}  // namespace signin
