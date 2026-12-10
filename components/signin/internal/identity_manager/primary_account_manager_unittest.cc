// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/internal/identity_manager/primary_account_manager.h"

#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/not_fatal_until.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/image_fetcher/core/fake_image_decoder.h"
#include "components/metrics/profile_metrics_service.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/internal/identity_manager/account_tracker_service.h"
#include "components/signin/internal/identity_manager/fake_profile_oauth2_token_service_delegate.h"
#include "components/signin/internal/identity_manager/profile_oauth2_token_service.h"
#include "components/signin/public/base/gaia_id_hash.h"
#include "components/signin/public/base/signin_client.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/base/test_signin_client.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/base/features.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using base::Bucket;
using signin::ConsentLevel;
using signin_metrics::AccessPoint;
using signin_metrics::ProfileSignout;
using testing::ElementsAreArray;

namespace {
struct ExpectedAccessPoints {
  std::optional<AccessPoint> sign_in = std::nullopt;
  std::optional<AccessPoint> sync_opt_in = std::nullopt;
  std::optional<ProfileSignout> sign_out = std::nullopt;
  std::optional<ProfileSignout> turn_off_sync = std::nullopt;
  std::optional<AccessPoint> account_switch_sign_in = std::nullopt;
  std::optional<ProfileSignout> account_switch_sign_out = std::nullopt;
};

// Returns the expected histogram buckets for `samples`, each recorded once.
// Missing samples are ignored, and duplicate samples are merged into a single
// bucket.
template <typename T>
std::vector<Bucket> ToBuckets(std::initializer_list<std::optional<T>> samples) {
  std::map<T, int> counts;
  for (const std::optional<T>& sample : samples) {
    if (sample.has_value()) {
      ++counts[*sample];
    }
  }
  return base::ToVector(
      counts, [](const auto& p) { return Bucket(p.first, p.second); });
}
}  // namespace

class PrimaryAccountManagerTest : public testing::Test,
                                  public PrimaryAccountManager::Observer {
 public:
  PrimaryAccountManagerTest() : test_signin_client_(&user_prefs_) {
#if BUILDFLAG(IS_ANDROID)
    // Mock AccountManagerFacade in java code for tests that require its
    // initialization.
    signin::SetUpFakeAccountManagerFacade();
#endif
    AccountTrackerService::RegisterPrefs(user_prefs_.registry());
    ProfileOAuth2TokenService::RegisterProfilePrefs(user_prefs_.registry());
    PrimaryAccountManager::RegisterProfilePrefs(user_prefs_.registry());
    SigninPrefs::RegisterProfilePrefs(user_prefs_.registry());
    account_tracker_ =
        std::make_unique<AccountTrackerService>(&user_prefs_, base::FilePath());
    token_service_ = std::make_unique<ProfileOAuth2TokenService>(
        &user_prefs_,
        std::make_unique<FakeProfileOAuth2TokenServiceDelegate>());
  }

  ~PrimaryAccountManagerTest() override {
    if (manager_) {
      ShutDownManager();
    }
    test_signin_client_.Shutdown();
  }

  TestSigninClient* signin_client() { return &test_signin_client_; }

  AccountTrackerService* account_tracker() { return account_tracker_.get(); }
  PrefService* prefs() { return &user_prefs_; }

  // Seed the account tracker with information from logged in user.  Normally
  // this is done by UI code before calling PrimaryAccountManager.
  // Returns the string to use as the account_id.
  CoreAccountId AddToAccountTracker(const GaiaId& gaia_id,
                                    const std::string& email) {
    account_tracker_->SeedAccountInfo(gaia_id, email);
    return account_tracker_->PickAccountIdForAccount(gaia_id, email);
  }

  void CheckSigninMetrics(ExpectedAccessPoints access_points) {
    EXPECT_THAT(
        histogram_tester_.GetAllSamples("Signin.SignIn.Completed"),
        ElementsAreArray(ToBuckets<AccessPoint>(
            {access_points.sign_in, access_points.account_switch_sign_in})));
    EXPECT_THAT(
        histogram_tester_.GetAllSamples("Signin.SignIn.Completed2"),
        ElementsAreArray(ToBuckets<AccessPoint>({access_points.sign_in})));
    EXPECT_THAT(histogram_tester_.GetAllSamples("Signin.SignIn.AccountSwitch"),
                ElementsAreArray(ToBuckets<AccessPoint>(
                    {access_points.account_switch_sign_in})));

    EXPECT_THAT(
        histogram_tester_.GetAllSamples("Signin.SyncOptIn.Completed"),
        ElementsAreArray(ToBuckets<AccessPoint>({access_points.sync_opt_in})));

    EXPECT_THAT(
        histogram_tester_.GetAllSamples("Signin.SignOut.Completed"),
        ElementsAreArray(ToBuckets<ProfileSignout>(
            {access_points.sign_out, access_points.account_switch_sign_out})));
    EXPECT_THAT(
        histogram_tester_.GetAllSamples("Signin.SignOut.Completed2"),
        ElementsAreArray(ToBuckets<ProfileSignout>({access_points.sign_out})));
    EXPECT_THAT(histogram_tester_.GetAllSamples("Signin.SignOut.AccountSwitch"),
                ElementsAreArray(ToBuckets<ProfileSignout>(
                    {access_points.account_switch_sign_out})));

    EXPECT_THAT(histogram_tester_.GetAllSamples("Signin.SyncTurnOff.Completed"),
                ElementsAreArray(
                    ToBuckets<ProfileSignout>({access_points.turn_off_sync})));
  }

  void CheckInitializeAccountInfoStateHistogram(
      PrimaryAccountManager::InitializeAccountInfoState expected_sample) {
    histogram_tester_.ExpectUniqueSample(
        "Signin.PAMInitialize.PrimaryAccountInfoState",
        /*sample=*/expected_sample, /*expected_bucket_count=*/1);
  }

  void CreatePrimaryAccountManager(metrics::ProfileMetricsContext context =
                                       metrics::ProfileMetricsContext()) {
    CHECK(!manager_);
    CHECK(!profile_metrics_service_);
    profile_metrics_service_ =
        std::make_unique<metrics::ProfileMetricsService>(context);
    manager_ = std::make_unique<PrimaryAccountManager>(
        &test_signin_client_, token_service_.get(), account_tracker_.get(),
        profile_metrics_service_.get());
    manager_->AddObserver(this);
  }

  // Shuts down |manager_|.
  void ShutDownManager() {
    CHECK(manager_);
    CHECK(profile_metrics_service_);
    manager_->RemoveObserver(this);
    manager_.reset();
    profile_metrics_service_.reset();
  }

  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override {
    DCHECK(event_details.GetEventTypeFor(signin::ConsentLevel::kSync) !=
               signin::PrimaryAccountChangeEvent::Type::kNone ||
           event_details.GetEventTypeFor(signin::ConsentLevel::kSignin) !=
               signin::PrimaryAccountChangeEvent::Type::kNone)
        << "PrimaryAccountChangeEvent with no change: " << event_details;

    switch (event_details.GetEventTypeFor(ConsentLevel::kSync)) {
      case signin::PrimaryAccountChangeEvent::Type::kSet:
        num_successful_signins_++;
        break;
      case signin::PrimaryAccountChangeEvent::Type::kCleared:
        num_successful_signouts_++;
        break;
      case signin::PrimaryAccountChangeEvent::Type::kNone:
        break;
    }
    switch (event_details.GetEventTypeFor(ConsentLevel::kSignin)) {
      case signin::PrimaryAccountChangeEvent::Type::kSet:
      case signin::PrimaryAccountChangeEvent::Type::kCleared:
        num_unconsented_account_changed_++;
        break;
      case signin::PrimaryAccountChangeEvent::Type::kNone:
        break;
    }
  }

#if BUILDFLAG(IS_IOS)
  void OnEndBatchOfPrimaryAccountChanges() override {
    num_end_batch_of_primary_account_changes_++;
  }
#endif  // BUILDFLAG(IS_IOS)

  base::test::TaskEnvironment task_environment_;
  sync_preferences::TestingPrefServiceSyncable user_prefs_;
  TestSigninClient test_signin_client_;
  std::unique_ptr<metrics::ProfileMetricsService> profile_metrics_service_;
  std::unique_ptr<AccountTrackerService> account_tracker_;
  std::unique_ptr<ProfileOAuth2TokenService> token_service_;
  std::unique_ptr<PrimaryAccountManager> manager_;
  std::vector<std::string> oauth_tokens_fetched_;
  std::vector<std::string> cookies_;
  base::HistogramTester histogram_tester_;
  int num_successful_signins_{0};
  int num_successful_signouts_{0};
  int num_unconsented_account_changed_{0};
#if BUILDFLAG(IS_IOS)
  int num_end_batch_of_primary_account_changes_{0};
#endif  // BUILDFLAG(IS_IOS)
};

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(PrimaryAccountManagerTest, SignOut) {
  CreatePrimaryAccountManager();
  CoreAccountId main_account_id =
      AddToAccountTracker(GaiaId("account_id"), "user@gmail.com");
  AccountInfo account_info = account_tracker()->GetAccountInfo(main_account_id);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  {
    SigninPrefs signin_prefs(*prefs());
    std::optional<base::Time> last_signout_time =
        signin_prefs.GetChromeLastSignoutTime(account_info.GetGaiaId());
    EXPECT_FALSE(last_signout_time.has_value());
  }
#endif
  manager_->SetPrimaryAccountInfo(account_info.GetCoreAccountInfo(),
                                  ConsentLevel::kSync, AccessPoint::kStartPage);
  CheckSigninMetrics({.sign_in = AccessPoint::kStartPage,
                      .sync_opt_in = AccessPoint::kStartPage});

  manager_->ClearPrimaryAccount(signin_metrics::ProfileSignout::kTest);
  EXPECT_EQ(1, num_successful_signouts_);
  EXPECT_FALSE(manager_->HasPrimaryAccount(ConsentLevel::kSync));
  EXPECT_TRUE(
      manager_->GetPrimaryAccountInfo(ConsentLevel::kSync).email.empty());
  EXPECT_TRUE(manager_->GetPrimaryAccountId(ConsentLevel::kSync).empty());
  EXPECT_TRUE(manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin).IsEmpty());
  CheckSigninMetrics({.sign_in = AccessPoint::kStartPage,
                      .sync_opt_in = AccessPoint::kStartPage,
                      .sign_out = signin_metrics::ProfileSignout::kTest,
                      .turn_off_sync = signin_metrics::ProfileSignout::kTest});
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  {
    SigninPrefs signin_prefs(*prefs());
    std::optional<base::Time> last_signout_time =
        signin_prefs.GetChromeLastSignoutTime(account_info.GetGaiaId());
    ASSERT_TRUE(last_signout_time.has_value());
    EXPECT_LE(base::Time::Now() - last_signout_time.value(), base::Seconds(10));
  }
#endif

  // Should not be persisted anymore
  ShutDownManager();
  CreatePrimaryAccountManager();
  EXPECT_FALSE(manager_->HasPrimaryAccount(ConsentLevel::kSync));
  EXPECT_TRUE(
      manager_->GetPrimaryAccountInfo(ConsentLevel::kSync).email.empty());
  EXPECT_TRUE(manager_->GetPrimaryAccountId(ConsentLevel::kSync).empty());
  EXPECT_TRUE(manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin).IsEmpty());
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
TEST_F(PrimaryAccountManagerTest, ChromeLastSigninTime) {
  CreatePrimaryAccountManager();
  CoreAccountId first_account_id =
      AddToAccountTracker(GaiaId("first_gaia"), "first@gmail.com");
  CoreAccountInfo first_account_info =
      account_tracker()->GetAccountInfo(first_account_id).GetCoreAccountInfo();

  // Sign in at `ConsentLevel::kSignin`: `LastSigninTime` is recorded.
  manager_->SetPrimaryAccountInfo(first_account_info, ConsentLevel::kSignin,
                                  AccessPoint::kStartPage);
  std::optional<base::Time> initial_signin_time =
      SigninPrefs(*prefs()).GetChromeLastSigninTime(first_account_info.gaia);
  ASSERT_TRUE(initial_signin_time.has_value());
  EXPECT_LE(base::Time::Now() - *initial_signin_time, base::Seconds(10));

  // Backdate the recorded timestamp to verify subsequent non-primary-change
  // operations do not overwrite it.
  const base::Time backdated_time = base::Time::Now() - base::Days(5);
  SigninPrefs(*prefs()).SetChromeLastSigninTime(first_account_info.gaia,
                                                backdated_time);

  // Restarting `PrimaryAccountManager` preserves the recorded timestamp.
  ShutDownManager();
  CreatePrimaryAccountManager();
  EXPECT_EQ(
      SigninPrefs(*prefs()).GetChromeLastSigninTime(first_account_info.gaia),
      backdated_time);

  // Re-setting the same already-signed-in primary account at
  // `ConsentLevel::kSignin` does not overwrite `LastSigninTime`.
  manager_->SetPrimaryAccountInfo(first_account_info, ConsentLevel::kSignin,
                                  AccessPoint::kStartPage);
  EXPECT_EQ(
      SigninPrefs(*prefs()).GetChromeLastSigninTime(first_account_info.gaia),
      backdated_time);

  // Switching to a second account at `ConsentLevel::kSignin` after signing out
  // records `LastSigninTime` for the second account while leaving the first
  // account timestamp intact.
  manager_->ClearPrimaryAccount(ProfileSignout::kTest);
  CoreAccountId second_account_id =
      AddToAccountTracker(GaiaId("second_gaia"), "second@gmail.com");
  CoreAccountInfo second_account_info =
      account_tracker()->GetAccountInfo(second_account_id).GetCoreAccountInfo();
  manager_->SetPrimaryAccountInfo(second_account_info, ConsentLevel::kSignin,
                                  AccessPoint::kStartPage);

  EXPECT_EQ(
      SigninPrefs(*prefs()).GetChromeLastSigninTime(first_account_info.gaia),
      backdated_time);
  std::optional<base::Time> second_signin_time =
      SigninPrefs(*prefs()).GetChromeLastSigninTime(second_account_info.gaia);
  ASSERT_TRUE(second_signin_time.has_value());
  EXPECT_LE(base::Time::Now() - *second_signin_time, base::Seconds(10));
}

TEST_F(PrimaryAccountManagerTest, ChromeLastSigninTimeKillSwitchAndMigration) {
  CoreAccountId account_id =
      AddToAccountTracker(GaiaId("existing_gaia"), "existing@gmail.com");
  token_service_->UpdateCredentials(account_id, "token");
  CoreAccountInfo account_info =
      account_tracker()->GetAccountInfo(account_id).GetCoreAccountInfo();

  // Simulate signing in and restarting while `kRecordChromeLastSigninTime` is
  // disabled: no timestamp is recorded.
  {
    base::test::ScopedFeatureList disabled_feature_list;
    disabled_feature_list.InitAndDisableFeature(
        switches::kRecordChromeLastSigninTime);

    CreatePrimaryAccountManager();
    manager_->SetPrimaryAccountInfo(account_info, ConsentLevel::kSignin,
                                    AccessPoint::kStartPage);
    EXPECT_FALSE(SigninPrefs(*prefs())
                     .GetChromeLastSigninTime(account_info.gaia)
                     .has_value());

    ShutDownManager();
    CreatePrimaryAccountManager();
    ASSERT_TRUE(manager_->HasPrimaryAccount(ConsentLevel::kSignin));
    EXPECT_FALSE(SigninPrefs(*prefs())
                     .GetChromeLastSigninTime(account_info.gaia)
                     .has_value());
    ShutDownManager();
  }

  // Transition off -> on: re-initializing `PrimaryAccountManager` with
  // `kRecordChromeLastSigninTime` enabled migrates the already signed-in
  // profile by stamping `Now()` once.
  {
    base::test::ScopedFeatureList enabled_feature_list{
        switches::kRecordChromeLastSigninTime};

    const base::Time before_migration = base::Time::Now();
    CreatePrimaryAccountManager();
    ASSERT_TRUE(manager_->HasPrimaryAccount(ConsentLevel::kSignin));
    std::optional<base::Time> migrated_time =
        SigninPrefs(*prefs()).GetChromeLastSigninTime(account_info.gaia);
    ASSERT_TRUE(migrated_time.has_value());
    EXPECT_GE(*migrated_time, before_migration);
    EXPECT_LE(base::Time::Now() - *migrated_time, base::Seconds(10));

    // Subsequent restarts preserve the migrated timestamp without overwriting
    // it.
    const base::Time backdated_time = base::Time::Now() - base::Days(14);
    SigninPrefs(*prefs()).SetChromeLastSigninTime(account_info.gaia,
                                                  backdated_time);
    ShutDownManager();
    CreatePrimaryAccountManager();
    EXPECT_EQ(SigninPrefs(*prefs()).GetChromeLastSigninTime(account_info.gaia),
              backdated_time);

    // Also record a timestamp for a second account that then signs back out to
    // `account_info` (or signs out completely), leaving its timestamp in
    // `SigninPrefs` while it is no longer the primary account.
    CoreAccountId second_account_id =
        AddToAccountTracker(GaiaId("second_gaia"), "second@gmail.com");
    token_service_->UpdateCredentials(second_account_id, "token");
    CoreAccountInfo second_account_info =
        account_tracker()
            ->GetAccountInfo(second_account_id)
            .GetCoreAccountInfo();
    manager_->RemovePrimaryAccountButKeepTokens(ProfileSignout::kTest);
    manager_->SetPrimaryAccountInfo(second_account_info, ConsentLevel::kSignin,
                                    AccessPoint::kStartPage);
    ASSERT_TRUE(SigninPrefs(*prefs())
                    .GetChromeLastSigninTime(second_account_info.gaia)
                    .has_value());
    manager_->RemovePrimaryAccountButKeepTokens(ProfileSignout::kTest);
    manager_->SetPrimaryAccountInfo(account_info, ConsentLevel::kSignin,
                                    AccessPoint::kStartPage);
    ShutDownManager();
  }

  // Transition on -> off: re-initializing `PrimaryAccountManager` with
  // `kRecordChromeLastSigninTime` disabled clears existing timestamps
  // unconditionally across all accounts (both the active primary account and
  // non-primary/signed-out accounts).
  {
    base::test::ScopedFeatureList disabled_feature_list;
    disabled_feature_list.InitAndDisableFeature(
        switches::kRecordChromeLastSigninTime);

    CreatePrimaryAccountManager();
    ASSERT_TRUE(manager_->HasPrimaryAccount(ConsentLevel::kSignin));
    EXPECT_FALSE(SigninPrefs(*prefs())
                     .GetChromeLastSigninTime(account_info.gaia)
                     .has_value());
    EXPECT_FALSE(SigninPrefs(*prefs())
                     .GetChromeLastSigninTime(GaiaId("second_gaia"))
                     .has_value());
  }
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

TEST_F(PrimaryAccountManagerTest, SignOutRevoke) {
  CreatePrimaryAccountManager();
  CoreAccountId main_account_id =
      AddToAccountTracker(GaiaId("main_id"), "user@gmail.com");
  CoreAccountId other_account_id =
      AddToAccountTracker(GaiaId("other_id"), "other@gmail.com");
  token_service_->UpdateCredentials(main_account_id, "token");
  token_service_->UpdateCredentials(other_account_id, "token");
  manager_->SetPrimaryAccountInfo(
      account_tracker()->GetAccountInfo(main_account_id).GetCoreAccountInfo(),
      ConsentLevel::kSync, AccessPoint::kStartPage);
  CheckSigninMetrics({.sign_in = AccessPoint::kStartPage,
                      .sync_opt_in = AccessPoint::kStartPage});
  EXPECT_TRUE(manager_->HasPrimaryAccount(ConsentLevel::kSync));
  EXPECT_EQ(main_account_id,
            manager_->GetPrimaryAccountId(ConsentLevel::kSync));

  manager_->ClearPrimaryAccount(signin_metrics::ProfileSignout::kTest);
  CheckSigninMetrics({.sign_in = AccessPoint::kStartPage,
                      .sync_opt_in = AccessPoint::kStartPage,
                      .sign_out = signin_metrics::ProfileSignout::kTest,
                      .turn_off_sync = signin_metrics::ProfileSignout::kTest});

  // Tokens are revoked.
  EXPECT_EQ(1, num_successful_signouts_);
  EXPECT_FALSE(manager_->HasPrimaryAccount(ConsentLevel::kSync));
  EXPECT_TRUE(token_service_->GetAccounts().empty());
}

TEST_F(PrimaryAccountManagerTest, SignOutWhileProhibited) {
  CreatePrimaryAccountManager();
  EXPECT_FALSE(manager_->HasPrimaryAccount(ConsentLevel::kSync));
  EXPECT_TRUE(
      manager_->GetPrimaryAccountInfo(ConsentLevel::kSync).email.empty());
  EXPECT_TRUE(manager_->GetPrimaryAccountId(ConsentLevel::kSync).empty());

  CoreAccountId main_account_id =
      AddToAccountTracker(GaiaId("gaia_id"), "user@gmail.com");
  manager_->SetPrimaryAccountInfo(
      account_tracker()->GetAccountInfo(main_account_id).GetCoreAccountInfo(),
      ConsentLevel::kSync, AccessPoint::kStartPage);
  CheckSigninMetrics({.sign_in = AccessPoint::kStartPage,
                      .sync_opt_in = AccessPoint::kStartPage});

  signin_client()->set_is_clear_primary_account_allowed_for_testing(
      SigninClient::SignoutDecision::CLEAR_PRIMARY_ACCOUNT_DISALLOWED);
  manager_->ClearPrimaryAccount(signin_metrics::ProfileSignout::kTest);
  EXPECT_EQ(0, num_successful_signouts_);
  EXPECT_TRUE(manager_->HasPrimaryAccount(ConsentLevel::kSync));
  CheckSigninMetrics({.sign_in = AccessPoint::kStartPage,
                      .sync_opt_in = AccessPoint::kStartPage});

  signin_client()->set_is_clear_primary_account_allowed_for_testing(
      SigninClient::SignoutDecision::ALLOW);
  manager_->ClearPrimaryAccount(signin_metrics::ProfileSignout::kTest);
  EXPECT_EQ(1, num_successful_signouts_);
  EXPECT_FALSE(manager_->HasPrimaryAccount(ConsentLevel::kSync));
  CheckSigninMetrics({.sign_in = AccessPoint::kStartPage,
                      .sync_opt_in = AccessPoint::kStartPage,
                      .sign_out = signin_metrics::ProfileSignout::kTest,
                      .turn_off_sync = signin_metrics::ProfileSignout::kTest});
}

TEST_F(PrimaryAccountManagerTest, UnconsentedSignOutWhileProhibited) {
  CreatePrimaryAccountManager();
  EXPECT_FALSE(manager_->HasPrimaryAccount(ConsentLevel::kSync));
  EXPECT_TRUE(
      manager_->GetPrimaryAccountInfo(ConsentLevel::kSync).email.empty());
  EXPECT_TRUE(manager_->GetPrimaryAccountId(ConsentLevel::kSync).empty());

  CoreAccountId account_id =
      AddToAccountTracker(GaiaId("gaia_id"), "user@gmail.com");
  CoreAccountInfo account_info =
      account_tracker()->GetAccountInfo(account_id).GetCoreAccountInfo();
  manager_->SetPrimaryAccountInfo(account_info, ConsentLevel::kSignin,
                                  AccessPoint::kStartPage);
  EXPECT_TRUE(manager_->HasPrimaryAccount(ConsentLevel::kSignin));
  EXPECT_FALSE(manager_->HasPrimaryAccount(ConsentLevel::kSync));
  CheckSigninMetrics({.sign_in = AccessPoint::kStartPage});

  signin_client()->set_is_clear_primary_account_allowed_for_testing(
      SigninClient::SignoutDecision::CLEAR_PRIMARY_ACCOUNT_DISALLOWED);
  manager_->ClearPrimaryAccount(signin_metrics::ProfileSignout::kTest);
  EXPECT_TRUE(manager_->HasPrimaryAccount(ConsentLevel::kSignin));
  CheckSigninMetrics({.sign_in = AccessPoint::kStartPage});

  signin_client()->set_is_clear_primary_account_allowed_for_testing(
      SigninClient::SignoutDecision::ALLOW);
  manager_->ClearPrimaryAccount(signin_metrics::ProfileSignout::kTest);
  EXPECT_FALSE(manager_->HasPrimaryAccount(ConsentLevel::kSignin));
  CheckSigninMetrics({.sign_in = AccessPoint::kStartPage,
                      .sign_out = signin_metrics::ProfileSignout::kTest});
}

#if BUILDFLAG(IS_IOS)
// Tests `OnEndBatchOfPrimaryAccountChanges()` and account switch metrics with
// `StartBatchOfPrimaryAccountChanges()`.
TEST_F(PrimaryAccountManagerTest, BatchOfPrimaryAccountChanges) {
  CreatePrimaryAccountManager();
  CoreAccountId account_id1 =
      AddToAccountTracker(GaiaId("gaia_id1"), "user1@gmail.com");
  CoreAccountId account_id2 =
      AddToAccountTracker(GaiaId("gaia_id2"), "user2@gmail.com");

  manager_->SetPrimaryAccountInfo(
      account_tracker()->GetAccountInfo(account_id1).GetCoreAccountInfo(),
      ConsentLevel::kSignin, AccessPoint::kStartPage);
  EXPECT_EQ(1, num_unconsented_account_changed_);
  EXPECT_EQ(1, num_end_batch_of_primary_account_changes_);
  EXPECT_FALSE(manager_->IsBatchOfPrimaryAccountChangesInProgress());
  CheckSigninMetrics({.sign_in = AccessPoint::kStartPage});

  base::ScopedClosureRunner scoped_closure_runner =
      manager_->StartBatchOfPrimaryAccountChanges();
  EXPECT_TRUE(manager_->IsBatchOfPrimaryAccountChangesInProgress());

  manager_->ClearPrimaryAccount(signin_metrics::ProfileSignout::kTest);
  EXPECT_EQ(2, num_unconsented_account_changed_);
  EXPECT_EQ(1, num_end_batch_of_primary_account_changes_);
  CheckSigninMetrics(
      {.sign_in = AccessPoint::kStartPage,
       .account_switch_sign_out = signin_metrics::ProfileSignout::kTest});

  manager_->SetPrimaryAccountInfo(
      account_tracker()->GetAccountInfo(account_id2).GetCoreAccountInfo(),
      ConsentLevel::kSignin, AccessPoint::kSettings);
  EXPECT_EQ(3, num_unconsented_account_changed_);
  EXPECT_EQ(1, num_end_batch_of_primary_account_changes_);
  CheckSigninMetrics(
      {.sign_in = AccessPoint::kStartPage,
       .account_switch_sign_in = AccessPoint::kSettings,
       .account_switch_sign_out = signin_metrics::ProfileSignout::kTest});

  scoped_closure_runner.RunAndReset();
  EXPECT_FALSE(manager_->IsBatchOfPrimaryAccountChangesInProgress());
  EXPECT_EQ(3, num_unconsented_account_changed_);
  EXPECT_EQ(2, num_end_batch_of_primary_account_changes_);

  manager_->ClearPrimaryAccount(signin_metrics::ProfileSignout::kTest);
  EXPECT_EQ(4, num_unconsented_account_changed_);
  EXPECT_EQ(3, num_end_batch_of_primary_account_changes_);
  CheckSigninMetrics(
      {.sign_in = AccessPoint::kStartPage,
       .sign_out = signin_metrics::ProfileSignout::kTest,
       .account_switch_sign_in = AccessPoint::kSettings,
       .account_switch_sign_out = signin_metrics::ProfileSignout::kTest});
}
#endif  // BUILDFLAG(IS_IOS)
#endif

#if !BUILDFLAG(IS_ANDROID)
TEST_F(PrimaryAccountManagerTest, RevokeSyncConsentAllowedSignoutProhibited) {
  CreatePrimaryAccountManager();
  EXPECT_FALSE(manager_->HasPrimaryAccount(ConsentLevel::kSync));
  EXPECT_TRUE(
      manager_->GetPrimaryAccountInfo(ConsentLevel::kSync).email.empty());
  EXPECT_TRUE(manager_->GetPrimaryAccountId(ConsentLevel::kSync).empty());

  CoreAccountId main_account_id =
      AddToAccountTracker(GaiaId("gaia_id"), "user@gmail.com");
  manager_->SetPrimaryAccountInfo(
      account_tracker()->GetAccountInfo(main_account_id).GetCoreAccountInfo(),
      ConsentLevel::kSync, AccessPoint::kStartPage);
  EXPECT_TRUE(manager_->HasPrimaryAccount(ConsentLevel::kSync));
  CheckSigninMetrics({.sign_in = AccessPoint::kStartPage,
                      .sync_opt_in = AccessPoint::kStartPage});

  signin_client()->set_is_clear_primary_account_allowed_for_testing(
      SigninClient::SignoutDecision::CLEAR_PRIMARY_ACCOUNT_DISALLOWED);
  manager_->RevokeSyncConsent(signin_metrics::ProfileSignout::kTest);
  CheckSigninMetrics({.sign_in = AccessPoint::kStartPage,
                      .sync_opt_in = AccessPoint::kStartPage,
                      .turn_off_sync = signin_metrics::ProfileSignout::kTest});

  // Unconsented primary account not changed.
  EXPECT_EQ(1, num_unconsented_account_changed_);
  // Sync consent cleared
  EXPECT_EQ(1, num_successful_signouts_);
  EXPECT_FALSE(manager_->HasPrimaryAccount(ConsentLevel::kSync));
  EXPECT_TRUE(manager_->HasPrimaryAccount(ConsentLevel::kSignin));

#if !BUILDFLAG(IS_CHROMEOS)
  manager_->ClearPrimaryAccount(signin_metrics::ProfileSignout::kTest);
  EXPECT_TRUE(manager_->HasPrimaryAccount(ConsentLevel::kSignin));
  CheckSigninMetrics({.sign_in = AccessPoint::kStartPage,
                      .sync_opt_in = AccessPoint::kStartPage,
                      .turn_off_sync = signin_metrics::ProfileSignout::kTest});
#endif
}

// Regression test for https://crbug.com/1155519.
TEST_F(PrimaryAccountManagerTest, NoopSignOutDoesNotNotifyObservers) {
  CreatePrimaryAccountManager();
  EXPECT_FALSE(manager_->HasPrimaryAccount(ConsentLevel::kSync));

  CoreAccountId account_id =
      AddToAccountTracker(GaiaId("gaia_id"), "user@gmail.com");
  CoreAccountInfo account_info =
      account_tracker()->GetAccountInfo(account_id).GetCoreAccountInfo();
  manager_->SetPrimaryAccountInfo(account_info, ConsentLevel::kSignin,
                                  AccessPoint::kStartPage);
  EXPECT_EQ(1, num_unconsented_account_changed_);
  EXPECT_TRUE(manager_->HasPrimaryAccount(ConsentLevel::kSignin));
  EXPECT_FALSE(manager_->HasPrimaryAccount(ConsentLevel::kSync));

  manager_->RevokeSyncConsent(signin_metrics::ProfileSignout::kTest);

  // Since there was no sync consent, observers shouldn't be notified.
  EXPECT_EQ(0, num_successful_signouts_);
  EXPECT_EQ(1, num_unconsented_account_changed_);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(PrimaryAccountManagerTest, SignIn) {
  CreatePrimaryAccountManager();
  EXPECT_EQ("", manager_->GetPrimaryAccountInfo(ConsentLevel::kSync).email);
  EXPECT_EQ(CoreAccountId(),
            manager_->GetPrimaryAccountId(ConsentLevel::kSync));
  EXPECT_EQ(0, num_successful_signins_);
  EXPECT_EQ(0, num_unconsented_account_changed_);
  CheckSigninMetrics({});

  CoreAccountId account_id =
      AddToAccountTracker(GaiaId("gaia_id"), "user@gmail.com");
  base::RunLoop loop;
  manager_->SetPrimaryAccountInfo(
      account_tracker()->GetAccountInfo(account_id).GetCoreAccountInfo(),
      ConsentLevel::kSync, AccessPoint::kSettings, loop.QuitClosure());

  EXPECT_EQ(1, num_successful_signins_);
  EXPECT_EQ(1, num_unconsented_account_changed_);
  EXPECT_EQ("user@gmail.com",
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSync).email);
  EXPECT_EQ(account_id, manager_->GetPrimaryAccountId(ConsentLevel::kSync));
  EXPECT_EQ(manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin),
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSync));
  CheckSigninMetrics({.sign_in = AccessPoint::kSettings,
                      .sync_opt_in = AccessPoint::kSettings});

  // The primary account info and metrics should be changed synchronously, only
  // the prefs commit should happen asynchronously and be verified after the
  // `loop.Run()` here.
  loop.Run();
  EXPECT_TRUE(user_prefs_.user_prefs_store()->committed());
}

TEST_F(PrimaryAccountManagerTest,
       ExternalSignIn_ReauthShouldNotSendNotification) {
  CreatePrimaryAccountManager();
  EXPECT_EQ("", manager_->GetPrimaryAccountInfo(ConsentLevel::kSync).email);
  EXPECT_EQ(CoreAccountId(),
            manager_->GetPrimaryAccountId(ConsentLevel::kSync));
  EXPECT_EQ(0, num_successful_signins_);
  EXPECT_EQ(0, num_unconsented_account_changed_);

  CoreAccountId account_id =
      AddToAccountTracker(GaiaId("gaia_id"), "user@gmail.com");
  manager_->SetPrimaryAccountInfo(
      account_tracker()->GetAccountInfo(account_id).GetCoreAccountInfo(),
      ConsentLevel::kSync, AccessPoint::kSettings);
  EXPECT_EQ(1, num_successful_signins_);
  EXPECT_EQ(1, num_unconsented_account_changed_);
  EXPECT_EQ("user@gmail.com",
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSync).email);
  EXPECT_EQ(account_id, manager_->GetPrimaryAccountId(ConsentLevel::kSync));
  CheckSigninMetrics({.sign_in = AccessPoint::kSettings,
                      .sync_opt_in = AccessPoint::kSettings});

  manager_->SetPrimaryAccountInfo(
      account_tracker()->GetAccountInfo(account_id).GetCoreAccountInfo(),
      ConsentLevel::kSync, AccessPoint::kWebSignin);
  EXPECT_EQ(1, num_successful_signins_);
  EXPECT_EQ(1, num_unconsented_account_changed_);
  EXPECT_EQ("user@gmail.com",
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSync).email);
  EXPECT_EQ(account_id, manager_->GetPrimaryAccountId(ConsentLevel::kSync));
  CheckSigninMetrics({.sign_in = AccessPoint::kSettings,
                      .sync_opt_in = AccessPoint::kSettings});
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(PrimaryAccountManagerTest, GaiaIdMigration) {
  ASSERT_EQ(AccountTrackerService::MIGRATION_DONE,
            account_tracker()->GetMigrationState());
  std::string email = "user@gmail.com";
  GaiaId gaia_id("account_gaia_id");

  PrefService* client_prefs = signin_client()->GetPrefs();
  client_prefs->SetInteger(prefs::kAccountIdMigrationState,
                           AccountTrackerService::MIGRATION_NOT_STARTED);
  ScopedListPrefUpdate update(client_prefs, prefs::kAccountInfo);
  update->clear();
  base::DictValue dict;
  dict.Set("account_id", email);
  dict.Set("email", email);
  dict.Set("gaia", gaia_id.ToString());
  update->Append(std::move(dict));

  // Re-create account tracker to trigger migration.
  account_tracker_ =
      std::make_unique<AccountTrackerService>(&user_prefs_, base::FilePath());

  client_prefs->SetString(prefs::kGoogleServicesAccountId, email);
  client_prefs->SetBoolean(prefs::kGoogleServicesConsentedToSync, true);

  CreatePrimaryAccountManager();

  EXPECT_EQ(CoreAccountId::FromGaiaId(gaia_id),
            manager_->GetPrimaryAccountId(ConsentLevel::kSync));
  EXPECT_EQ(gaia_id.ToString(),
            user_prefs_.GetString(prefs::kGoogleServicesAccountId));
}

TEST_F(PrimaryAccountManagerTest, GaiaIdMigrationCrashInTheMiddle) {
  ASSERT_EQ(AccountTrackerService::MIGRATION_DONE,
            account_tracker()->GetMigrationState());
  std::string email = "user@gmail.com";
  GaiaId gaia_id("account_gaia_id");

  PrefService* client_prefs = signin_client()->GetPrefs();
  client_prefs->SetInteger(prefs::kAccountIdMigrationState,
                           AccountTrackerService::MIGRATION_NOT_STARTED);
  ScopedListPrefUpdate update(client_prefs, prefs::kAccountInfo);
  update->clear();
  base::DictValue dict;
  dict.Set("account_id", email);
  dict.Set("email", email);
  dict.Set("gaia", gaia_id.ToString());
  update->Append(std::move(dict));

  // Re-create account tracker to trigger migration.
  account_tracker_ =
      std::make_unique<AccountTrackerService>(&user_prefs_, base::FilePath());

  client_prefs->SetString(prefs::kGoogleServicesAccountId, gaia_id.ToString());
  client_prefs->SetBoolean(prefs::kGoogleServicesConsentedToSync, true);

  CreatePrimaryAccountManager();
  EXPECT_EQ(CoreAccountId::FromGaiaId(gaia_id),
            manager_->GetPrimaryAccountId(ConsentLevel::kSync));
  EXPECT_EQ(gaia_id.ToString(),
            user_prefs_.GetString(prefs::kGoogleServicesAccountId));

  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(AccountTrackerService::MIGRATION_DONE,
            account_tracker()->GetMigrationState());
}
#endif

TEST_F(PrimaryAccountManagerTest, RestoreFromPrefsConsented) {
  CoreAccountId account_id =
      AddToAccountTracker(GaiaId("gaia_id"), "user@gmail.com");
  user_prefs_.SetString(prefs::kGoogleServicesAccountId, account_id.ToString());
  user_prefs_.SetBoolean(prefs::kGoogleServicesConsentedToSync, true);
  CreatePrimaryAccountManager();
  EXPECT_EQ("user@gmail.com",
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSync).email);
  EXPECT_EQ(account_id, manager_->GetPrimaryAccountId(ConsentLevel::kSync));
  EXPECT_EQ(manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin),
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSync));

  // Not a logged event.
  CheckSigninMetrics({});
}

TEST_F(PrimaryAccountManagerTest, RestoreFromPrefsUnconsented) {
  CoreAccountId account_id =
      AddToAccountTracker(GaiaId("gaia_id"), "user@gmail.com");
  user_prefs_.SetString(prefs::kGoogleServicesAccountId, account_id.ToString());
  user_prefs_.SetBoolean(prefs::kGoogleServicesConsentedToSync, false);
  CreatePrimaryAccountManager();
  EXPECT_EQ("user@gmail.com",
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin).email);
  EXPECT_EQ(account_id,
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin).account_id);
  EXPECT_TRUE(manager_->GetPrimaryAccountInfo(ConsentLevel::kSync).IsEmpty());

  // Not a logged event.
  CheckSigninMetrics({});
}

TEST_F(PrimaryAccountManagerTest, SetPrimaryAccountInfoWithSigninConsent) {
  CreatePrimaryAccountManager();
  EXPECT_EQ(CoreAccountInfo(),
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin));
  EXPECT_EQ(CoreAccountInfo(),
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSync));
  EXPECT_EQ(0, num_unconsented_account_changed_);
  EXPECT_EQ(0, num_successful_signins_);
  CheckSigninMetrics({});

  // Set the primary account with sign-in consent.
  CoreAccountId account_id =
      AddToAccountTracker(GaiaId("gaia_id"), "user@gmail.com");
  CoreAccountInfo account_info =
      account_tracker()->GetAccountInfo(account_id).GetCoreAccountInfo();

  base::RunLoop loop;
  manager_->SetPrimaryAccountInfo(account_info, ConsentLevel::kSignin,
                                  AccessPoint::kSettings, loop.QuitClosure());

  EXPECT_EQ(0, num_successful_signins_);
  EXPECT_EQ(0, num_successful_signouts_);
  EXPECT_EQ(1, num_unconsented_account_changed_);
  EXPECT_EQ(account_info,
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin));
  EXPECT_EQ(CoreAccountInfo(),
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSync));
  EXPECT_EQ(user_prefs_.GetString(prefs::kGoogleServicesLastSignedInUsername),
            "user@gmail.com");
#if !BUILDFLAG(IS_IOS)
  EXPECT_EQ(user_prefs_.GetString(prefs::kGoogleServicesLastSyncingUsername),
            std::string());
#endif  // !BUILDFLAG(IS_IOS)
  CheckSigninMetrics({.sign_in = AccessPoint::kSettings});

  // The primary account info and metrics should be changed synchronously, only
  // the prefs commit should happen asynchronously and be verified after the
  // `loop.Run()` here.
  loop.Run();
  EXPECT_TRUE(user_prefs_.user_prefs_store()->committed());

  // Set the same account again.
  manager_->SetPrimaryAccountInfo(account_info, ConsentLevel::kSignin,
                                  AccessPoint::kWebSignin);
  EXPECT_EQ(0, num_successful_signins_);
  EXPECT_EQ(0, num_successful_signouts_);
  EXPECT_EQ(1, num_unconsented_account_changed_);
  EXPECT_EQ(account_info,
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin));
  EXPECT_EQ(CoreAccountInfo(),
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSync));
  CheckSigninMetrics({.sign_in = AccessPoint::kSettings});

  // Change the email to another equivalent email. The account is updated but
  // observers are not notified.
  account_info.email = "us.er@gmail.com";
  manager_->SetPrimaryAccountInfo(account_info, ConsentLevel::kSignin,
                                  AccessPoint::kFullscreenSigninPromo);
  EXPECT_EQ(0, num_successful_signins_);
  EXPECT_EQ(0, num_successful_signouts_);
  EXPECT_EQ(1, num_unconsented_account_changed_);
  EXPECT_EQ(account_info,
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin));
  EXPECT_EQ(CoreAccountInfo(),
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSync));
  CheckSigninMetrics({.sign_in = AccessPoint::kSettings});
}

TEST_F(PrimaryAccountManagerTest,
       SetPrimaryAccountInfo_SwitchingAccountNotAllowed) {
  CreatePrimaryAccountManager();
  CoreAccountId first_account_id =
      AddToAccountTracker(GaiaId("first_gaia"), "first@gmail.com");
  CoreAccountInfo first_account_info =
      account_tracker()->GetAccountInfo(first_account_id).GetCoreAccountInfo();
  CoreAccountId second_account_id =
      AddToAccountTracker(GaiaId("second_gaia"), "second@gmail.com");
  CoreAccountInfo second_account_info =
      account_tracker()->GetAccountInfo(second_account_id).GetCoreAccountInfo();

  manager_->SetPrimaryAccountInfo(first_account_info, ConsentLevel::kSignin,
                                  AccessPoint::kSettings);
  ASSERT_EQ(first_account_info,
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin));

  EXPECT_CHECK_DEATH_WITH(
      manager_->SetPrimaryAccountInfo(
          second_account_info, ConsentLevel::kSignin, AccessPoint::kSettings),
      "Changing the primary account without signing out first is not allowed.",
      base::NotFatalUntil::M165, UNTIL_THEN({
        manager_->SetPrimaryAccountInfo(
            second_account_info, ConsentLevel::kSignin, AccessPoint::kSettings);
        EXPECT_EQ(first_account_info,
                  manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin));
        EXPECT_EQ(1, num_unconsented_account_changed_);
        EXPECT_EQ(0, num_successful_signins_);
      }));
  EXPECT_CHECK_DEATH_WITH(
      manager_->SetPrimaryAccountInfo(second_account_info, ConsentLevel::kSync,
                                      AccessPoint::kSettings),
      "Changing the primary account without signing out first is not allowed.",
      base::NotFatalUntil::M165, UNTIL_THEN({
        manager_->SetPrimaryAccountInfo(
            second_account_info, ConsentLevel::kSync, AccessPoint::kSettings);
        EXPECT_EQ(first_account_info,
                  manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin));
        EXPECT_FALSE(manager_->HasPrimaryAccount(ConsentLevel::kSync));
        EXPECT_EQ(1, num_unconsented_account_changed_);
        EXPECT_EQ(0, num_successful_signins_);
      }));
  EXPECT_EQ(1, num_unconsented_account_changed_);
  EXPECT_EQ(0, num_successful_signins_);
}

TEST_F(PrimaryAccountManagerTest, SetPrimaryAccountInfoWithSyncConsent) {
  CreatePrimaryAccountManager();
  EXPECT_EQ(CoreAccountInfo(),
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin));
  EXPECT_EQ(CoreAccountInfo(),
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSync));
  EXPECT_EQ(0, num_unconsented_account_changed_);
  EXPECT_EQ(0, num_successful_signins_);
  CheckSigninMetrics({});

  // Set the primary account with sync consent.
  CoreAccountId account_id =
      AddToAccountTracker(GaiaId("gaia_id"), "user@gmail.com");
  CoreAccountInfo account_info =
      account_tracker()->GetAccountInfo(account_id).GetCoreAccountInfo();

  base::RunLoop loop;
  manager_->SetPrimaryAccountInfo(account_info, ConsentLevel::kSync,
                                  AccessPoint::kSettings, loop.QuitClosure());

  EXPECT_EQ(1, num_successful_signins_);
  EXPECT_EQ(0, num_successful_signouts_);
  EXPECT_EQ(1, num_unconsented_account_changed_);
  EXPECT_EQ(account_info,
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin));
  EXPECT_EQ(account_info, manager_->GetPrimaryAccountInfo(ConsentLevel::kSync));
  EXPECT_EQ(user_prefs_.GetString(prefs::kGoogleServicesLastSignedInUsername),
            "user@gmail.com");
#if !BUILDFLAG(IS_IOS)
  EXPECT_EQ(user_prefs_.GetString(prefs::kGoogleServicesLastSyncingUsername),
            "user@gmail.com");
#endif  // !BUILDFLAG(IS_IOS)
  CheckSigninMetrics({.sign_in = AccessPoint::kSettings,
                      .sync_opt_in = AccessPoint::kSettings});

  // The primary account info and metrics should be changed synchronously, only
  // the prefs commit should happen asynchronously and be verified after the
  // `loop.Run()` here.
  loop.Run();
  EXPECT_TRUE(user_prefs_.user_prefs_store()->committed());

  // Set the same account again.
  manager_->SetPrimaryAccountInfo(account_info, ConsentLevel::kSync,
                                  AccessPoint::kWebSignin);
  EXPECT_EQ(1, num_successful_signins_);
  EXPECT_EQ(0, num_successful_signouts_);
  EXPECT_EQ(1, num_unconsented_account_changed_);
  EXPECT_EQ(account_info,
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin));
  EXPECT_EQ(account_info, manager_->GetPrimaryAccountInfo(ConsentLevel::kSync));
  CheckSigninMetrics({.sign_in = AccessPoint::kSettings,
                      .sync_opt_in = AccessPoint::kSettings});

  // Change the email to another equivalent email. The account is updated but
  // observers are not notified.
  account_info.email = "us.er@gmail.com";
  manager_->SetPrimaryAccountInfo(account_info, ConsentLevel::kSync,
                                  AccessPoint::kFullscreenSigninPromo);
  EXPECT_EQ(1, num_successful_signins_);
  EXPECT_EQ(0, num_successful_signouts_);
  EXPECT_EQ(1, num_unconsented_account_changed_);
  EXPECT_EQ(account_info,
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin));
  EXPECT_EQ(account_info, manager_->GetPrimaryAccountInfo(ConsentLevel::kSync));
  CheckSigninMetrics({.sign_in = AccessPoint::kSettings,
                      .sync_opt_in = AccessPoint::kSettings});
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(PrimaryAccountManagerTest, RevokeSyncConsent) {
  CreatePrimaryAccountManager();
  CoreAccountId account_id =
      AddToAccountTracker(GaiaId("gaia_id"), "user@gmail.com");
  manager_->SetPrimaryAccountInfo(
      account_tracker()->GetAccountInfo(account_id).GetCoreAccountInfo(),
      ConsentLevel::kSync, AccessPoint::kStartPage);
  EXPECT_TRUE(manager_->HasPrimaryAccount(ConsentLevel::kSync));

  manager_->RevokeSyncConsent(signin_metrics::ProfileSignout::kTest);
  EXPECT_EQ(1, num_successful_signouts_);
  EXPECT_FALSE(manager_->HasPrimaryAccount(ConsentLevel::kSync));
  EXPECT_TRUE(manager_->HasPrimaryAccount(ConsentLevel::kSignin));
  EXPECT_EQ(account_id,
            manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin).account_id);
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(PrimaryAccountManagerTest, ClearPrimaryAccount) {
  CreatePrimaryAccountManager();
  CoreAccountId account_id =
      AddToAccountTracker(GaiaId("gaia_id"), "user@gmail.com");
  manager_->SetPrimaryAccountInfo(
      account_tracker()->GetAccountInfo(account_id).GetCoreAccountInfo(),
      ConsentLevel::kSync, AccessPoint::kStartPage);
  EXPECT_TRUE(manager_->HasPrimaryAccount(ConsentLevel::kSync));

  manager_->ClearPrimaryAccount(signin_metrics::ProfileSignout::kTest);
  EXPECT_EQ(1, num_successful_signouts_);
  EXPECT_FALSE(manager_->HasPrimaryAccount(ConsentLevel::kSync));
  EXPECT_FALSE(manager_->HasPrimaryAccount(ConsentLevel::kSignin));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if !BUILDFLAG(IS_IOS)
TEST_F(PrimaryAccountManagerTest, RestoreSyncAccountInfo) {
  user_prefs_.SetString(prefs::kGoogleServicesLastSyncingUsername,
                        "user@gmail.com");
  user_prefs_.SetString(prefs::kGoogleServicesLastSyncingGaiaId, "gaia_id");
  CoreAccountId account_id = account_tracker()->PickAccountIdForAccount(
      GaiaId("gaia_id"), "user@gmail.com");
  ASSERT_FALSE(account_id.empty());
  ASSERT_TRUE(account_tracker()->GetAccountInfo(account_id).IsEmpty());
  user_prefs_.SetString(prefs::kGoogleServicesAccountId, account_id.ToString());
  user_prefs_.SetBoolean(prefs::kGoogleServicesConsentedToSync, true);
  CreatePrimaryAccountManager();

  EXPECT_TRUE(manager_->HasPrimaryAccount(ConsentLevel::kSync));
  CoreAccountInfo account_info =
      account_tracker()->GetAccountInfo(account_id).GetCoreAccountInfo();
  ASSERT_FALSE(account_info.IsEmpty());
  EXPECT_EQ(account_id, account_info.account_id);
  EXPECT_EQ(GaiaId("gaia_id"), account_info.gaia);
  EXPECT_EQ("user@gmail.com", account_info.email);
  CheckInitializeAccountInfoStateHistogram(
      PrimaryAccountManager::InitializeAccountInfoState::
          kEmptyAccountInfo_RestoreSuccessFromLastSyncInfo);
}

TEST_F(PrimaryAccountManagerTest, RestoreFailedLastSyncGaiaIDMissing) {
  user_prefs_.SetString(prefs::kGoogleServicesLastSyncingUsername,
                        "user@gmail.com");
  CoreAccountId account_id = account_tracker()->PickAccountIdForAccount(
      GaiaId("gaia_id"), "user@gmail.com");
  ASSERT_FALSE(account_id.empty());
  ASSERT_TRUE(account_tracker()->GetAccountInfo(account_id).IsEmpty());
  user_prefs_.SetString(prefs::kGoogleServicesAccountId, account_id.ToString());
  user_prefs_.SetBoolean(prefs::kGoogleServicesConsentedToSync, true);
  CreatePrimaryAccountManager();

  EXPECT_FALSE(manager_->HasPrimaryAccount(ConsentLevel::kSignin));
  EXPECT_TRUE(account_tracker()->GetAccountInfo(account_id).IsEmpty());
  CheckInitializeAccountInfoStateHistogram(
      PrimaryAccountManager::InitializeAccountInfoState::
          kEmptyAccountInfo_RestoreFailedNoLastSyncGaiaId);
}

TEST_F(PrimaryAccountManagerTest, RestoreFailedLastSyncEmailMissing) {
  user_prefs_.SetString(prefs::kGoogleServicesLastSyncingGaiaId, "gaia_id");
  CoreAccountId account_id = account_tracker()->PickAccountIdForAccount(
      GaiaId("gaia_id"), "user@gmail.com");
  ASSERT_FALSE(account_id.empty());
  ASSERT_TRUE(account_tracker()->GetAccountInfo(account_id).IsEmpty());
  user_prefs_.SetString(prefs::kGoogleServicesAccountId, account_id.ToString());
  user_prefs_.SetBoolean(prefs::kGoogleServicesConsentedToSync, true);
  CreatePrimaryAccountManager();

  EXPECT_FALSE(manager_->HasPrimaryAccount(ConsentLevel::kSignin));
  EXPECT_TRUE(account_tracker()->GetAccountInfo(account_id).IsEmpty());
  CheckInitializeAccountInfoStateHistogram(
      PrimaryAccountManager::InitializeAccountInfoState::
          kEmptyAccountInfo_RestoreFailedNoLastSyncEmail);
}
#endif  // !BUILDFLAG(IS_IOS)

TEST_F(PrimaryAccountManagerTest, RestoreFailedNotSyncing) {
  CoreAccountId account_id = account_tracker()->PickAccountIdForAccount(
      GaiaId("gaia_id"), "user@gmail.com");
  ASSERT_FALSE(account_id.empty());
  ASSERT_TRUE(account_tracker()->GetAccountInfo(account_id).IsEmpty());
  user_prefs_.SetString(prefs::kGoogleServicesAccountId, account_id.ToString());
  user_prefs_.SetBoolean(prefs::kGoogleServicesConsentedToSync, false);
  CreatePrimaryAccountManager();

  EXPECT_FALSE(manager_->HasPrimaryAccount(ConsentLevel::kSignin));
  EXPECT_TRUE(account_tracker()->GetAccountInfo(account_id).IsEmpty());
  CheckInitializeAccountInfoStateHistogram(
      PrimaryAccountManager::InitializeAccountInfoState::
          kEmptyAccountInfo_RestoreFailedNotSyncConsented);
}

TEST_F(PrimaryAccountManagerTest, ExplicitSigninPref) {
  CreatePrimaryAccountManager();
  CoreAccountId account_id =
      AddToAccountTracker(GaiaId("account_id"), "user@gmail.com");

  ASSERT_FALSE(prefs()->GetBoolean(prefs::kExplicitBrowserSignin));

  // Simulate an explicit signin through the Chrome Signin Intercept bubble.
  manager_->SetPrimaryAccountInfo(
      account_tracker()->GetAccountInfo(account_id).GetCoreAccountInfo(),
      signin::ConsentLevel::kSignin,
      signin_metrics::AccessPoint::kChromeSigninInterceptBubble);

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  EXPECT_TRUE(prefs()->GetBoolean(prefs::kExplicitBrowserSignin));
#else
  EXPECT_FALSE(prefs()->GetBoolean(prefs::kExplicitBrowserSignin));
#endif

#if !BUILDFLAG(IS_CHROMEOS)
  // Clearing signin.
  manager_->ClearPrimaryAccount(signin_metrics::ProfileSignout::kTest);

  EXPECT_FALSE(prefs()->GetBoolean(prefs::kExplicitBrowserSignin));
#endif
}

TEST_F(PrimaryAccountManagerTest, ImplicitSigninDoesNotSetExplicitSigninPref) {
  CreatePrimaryAccountManager();
  CoreAccountId account_id =
      AddToAccountTracker(GaiaId("account_id"), "user@gmail.com");

  ASSERT_FALSE(prefs()->GetBoolean(prefs::kExplicitBrowserSignin));

  // Simulate an implicit signin through a web signin event.
  manager_->SetPrimaryAccountInfo(
      account_tracker()->GetAccountInfo(account_id).GetCoreAccountInfo(),
      signin::ConsentLevel::kSignin, signin_metrics::AccessPoint::kWebSignin);

  EXPECT_FALSE(prefs()->GetBoolean(prefs::kExplicitBrowserSignin));
}

// Explicit sign-in prefs for bookmarks and extensions are only used on Dice
// platforms.
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Test that the bookmarks explicit signin pref is preserved across restarts if
// the feature flag is still enabled, but is reset to its default value (false)
// if rhe feature flag is disabled.
TEST_F(PrimaryAccountManagerTest,
       RollingBackUsersOfBookmarksExplicitSigninPrefCheck) {
  GaiaId gaia_id("account_id");
  ASSERT_FALSE(
      SigninPrefs(*prefs()).GetBookmarksExplicitBrowserSignin(gaia_id));

  // Explicit sign in through `signin_metrics::AccessPoint::kBookmarkBubble`.
  {
    CreatePrimaryAccountManager();
    CoreAccountId account_id = AddToAccountTracker(gaia_id, "user@gmail.com");

    // Simulate an explicit signin through the bookmark bubble.
    manager_->SetPrimaryAccountInfo(
        account_tracker()->GetAccountInfo(account_id).GetCoreAccountInfo(),
        signin::ConsentLevel::kSignin,
        signin_metrics::AccessPoint::kBookmarkBubble);

    // The explicit sign in pref should now be true.
    EXPECT_TRUE(
        SigninPrefs(*prefs()).GetBookmarksExplicitBrowserSignin(gaia_id));
  }

  // Simulate a restart by shutting down the manager.
  ShutDownManager();
  {
    ASSERT_TRUE(
        SigninPrefs(*prefs()).GetBookmarksExplicitBrowserSignin(gaia_id));

    CreatePrimaryAccountManager();

    // The explicit signin pref should still be true.
    EXPECT_TRUE(
        SigninPrefs(*prefs()).GetBookmarksExplicitBrowserSignin(gaia_id));
  }
}

// TODO(crbug.com/475822503): Delete this test once Dice migration is complete.
TEST_F(PrimaryAccountManagerTest,
       ExplicitSigninPrefsClearedWhenImplicitlySigningIn) {
  GaiaId gaia_id("account_id");
  // Set prefs set during an explicit signin.
  prefs()->SetBoolean(prefs::kExplicitBrowserSignin, true);
  SigninPrefs(*prefs()).SetExtensionsExplicitBrowserSignin(gaia_id, true);
  SigninPrefs(*prefs()).SetBookmarksExplicitBrowserSignin(gaia_id, true);

  CreatePrimaryAccountManager();
  CoreAccountId account_id = AddToAccountTracker(gaia_id, "user@gmail.com");

  // Simulate an implicit signin.
  manager_->SetPrimaryAccountInfo(
      account_tracker()->GetAccountInfo(account_id).GetCoreAccountInfo(),
      signin::ConsentLevel::kSignin, signin_metrics::AccessPoint::kWebSignin);

  // The explicit signin pref should be cleared.
  EXPECT_FALSE(prefs()->GetBoolean(prefs::kExplicitBrowserSignin));

  // Bookmarks and extensions explicit signin prefs should be cleared.
  EXPECT_FALSE(
      SigninPrefs(*prefs()).GetExtensionsExplicitBrowserSignin(gaia_id));
  EXPECT_FALSE(
      SigninPrefs(*prefs()).GetBookmarksExplicitBrowserSignin(gaia_id));
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(PrimaryAccountManagerTest, PerProfileMetrics) {
  // First PrimaryAccountManager with `context1`, records metric for both
  // `Profile1` and non-profile specific.
  metrics::ProfileMetricsContext context1(1);
  CreatePrimaryAccountManager(context1);

  CoreAccountInfo account_info = account_tracker()
                                     ->GetAccountInfo(AddToAccountTracker(
                                         GaiaId("gaia_id"), "user@gmail.com"))
                                     .GetCoreAccountInfo();
  manager_->SetPrimaryAccountInfo(account_info, ConsentLevel::kSignin,
                                  AccessPoint::kStartPage);

  histogram_tester_.ExpectUniqueSample("Signin.SignIn.Completed",
                                       AccessPoint::kStartPage, 1);
  histogram_tester_.ExpectUniqueSample("Signin.SignIn.Completed.Profile1",
                                       AccessPoint::kStartPage, 1);

  manager_->ClearPrimaryAccount(ProfileSignout::kTest);

  histogram_tester_.ExpectUniqueSample("Signin.SignOut.Completed",
                                       ProfileSignout::kTest, 1);
  histogram_tester_.ExpectUniqueSample("Signin.SignOut.Completed.Profile1",
                                       ProfileSignout::kTest, 1);

  ShutDownManager();

  // Second PrimaryAccountManager with `context2`, records metric for both
  // `Profile2` and non-profile specific.
  metrics::ProfileMetricsContext context2(2);
  CreatePrimaryAccountManager(context2);

  CoreAccountInfo account_info2 =
      account_tracker()
          ->GetAccountInfo(
              AddToAccountTracker(GaiaId("gaia_id2"), "user2@gmail.com"))
          .GetCoreAccountInfo();
  manager_->SetPrimaryAccountInfo(account_info2, ConsentLevel::kSignin,
                                  AccessPoint::kStartPage);

  // Does not impact already recorded `Profie1` metric. Non profile specific
  // metric accumulates.
  histogram_tester_.ExpectUniqueSample("Signin.SignIn.Completed",
                                       AccessPoint::kStartPage, 2);
  histogram_tester_.ExpectUniqueSample("Signin.SignIn.Completed.Profile1",
                                       AccessPoint::kStartPage, 1);
  histogram_tester_.ExpectUniqueSample("Signin.SignIn.Completed.Profile2",
                                       AccessPoint::kStartPage, 1);

  manager_->ClearPrimaryAccount(ProfileSignout::kTest);

  // Does not impact already recorded `Profie1` metric. Non profile specific
  // metric accumulates.
  histogram_tester_.ExpectUniqueSample("Signin.SignOut.Completed",
                                       ProfileSignout::kTest, 2);
  histogram_tester_.ExpectUniqueSample("Signin.SignOut.Completed.Profile1",
                                       ProfileSignout::kTest, 1);
  histogram_tester_.ExpectUniqueSample("Signin.SignOut.Completed.Profile2",
                                       ProfileSignout::kTest, 1);
}

TEST_F(PrimaryAccountManagerTest, PerProfileMetricsSync) {
  // First PrimaryAccountManager with `context1`, records metric for both
  // `Profile1` and non-profile specific.
  metrics::ProfileMetricsContext context1(1);
  CreatePrimaryAccountManager(context1);

  CoreAccountInfo account_info = account_tracker()
                                     ->GetAccountInfo(AddToAccountTracker(
                                         GaiaId("gaia_id"), "user@gmail.com"))
                                     .GetCoreAccountInfo();
  manager_->SetPrimaryAccountInfo(account_info, ConsentLevel::kSync,
                                  AccessPoint::kStartPage);

  histogram_tester_.ExpectUniqueSample("Signin.SyncOptIn.Completed",
                                       AccessPoint::kStartPage, 1);
  histogram_tester_.ExpectUniqueSample("Signin.SyncOptIn.Completed.Profile1",
                                       AccessPoint::kStartPage, 1);

  manager_->ClearPrimaryAccount(ProfileSignout::kTest);

  histogram_tester_.ExpectUniqueSample("Signin.SyncTurnOff.Completed",
                                       ProfileSignout::kTest, 1);
  histogram_tester_.ExpectUniqueSample("Signin.SyncTurnOff.Completed.Profile1",
                                       ProfileSignout::kTest, 1);

  ShutDownManager();

  // Second PrimaryAccountManager with `context2`, records metric for both
  // `Profile2` and non-profile specific.
  metrics::ProfileMetricsContext context2(2);
  CreatePrimaryAccountManager(context2);

  CoreAccountInfo account_info2 =
      account_tracker()
          ->GetAccountInfo(
              AddToAccountTracker(GaiaId("gaia_id2"), "user2@gmail.com"))
          .GetCoreAccountInfo();
  manager_->SetPrimaryAccountInfo(account_info2, ConsentLevel::kSync,
                                  AccessPoint::kStartPage);

  // Does not impact already recorded `Profie1` metric. Non profile specific
  // metric accumulates.
  histogram_tester_.ExpectUniqueSample("Signin.SyncOptIn.Completed",
                                       AccessPoint::kStartPage, 2);
  histogram_tester_.ExpectUniqueSample("Signin.SyncOptIn.Completed.Profile1",
                                       AccessPoint::kStartPage, 1);
  histogram_tester_.ExpectUniqueSample("Signin.SyncOptIn.Completed.Profile2",
                                       AccessPoint::kStartPage, 1);

  manager_->ClearPrimaryAccount(ProfileSignout::kTest);

  // Does not impact already recorded `Profie1` metric. Non profile specific
  // metric accumulates.
  histogram_tester_.ExpectUniqueSample("Signin.SyncTurnOff.Completed",
                                       ProfileSignout::kTest, 2);
  histogram_tester_.ExpectUniqueSample("Signin.SyncTurnOff.Completed.Profile1",
                                       ProfileSignout::kTest, 1);
  histogram_tester_.ExpectUniqueSample("Signin.SyncTurnOff.Completed.Profile2",
                                       ProfileSignout::kTest, 1);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Test that the extensions explicit signin pref is set if the user signs in
// through the extension install bubble.
TEST_F(PrimaryAccountManagerTest, ExplicitSigninExtensionPref) {
  CreatePrimaryAccountManager();
  GaiaId gaia_id("account_id");
  CoreAccountId account_id = AddToAccountTracker(gaia_id, "user@gmail.com");

  ASSERT_FALSE(
      SigninPrefs(*prefs()).GetExtensionsExplicitBrowserSignin(gaia_id));

  // Simulate an explicit signin through the extension install bubble.
  // This should count as an extension explicit sign in.
  manager_->SetPrimaryAccountInfo(
      account_tracker()->GetAccountInfo(account_id).GetCoreAccountInfo(),
      signin::ConsentLevel::kSignin,
      signin_metrics::AccessPoint::kExtensionInstallBubble);

  EXPECT_TRUE(
      SigninPrefs(*prefs()).GetExtensionsExplicitBrowserSignin(gaia_id));

  // Verify that we have logged a new opt in, both from the extension bubble and
  // any access point.
  histogram_tester_.ExpectUniqueSample(
      "Signin.Extensions.ExplicitSigninFromExtensionInstallBubble",
      /*sample=*/true, /*expected_bucket_count=*/1);
  histogram_tester_.ExpectUniqueSample(
      "Signin.Extensions.ExplicitSigninFromAnyAccessPoint",
      /*sample=*/true, /*expected_bucket_count=*/1);

  // Clearing signin.
  manager_->ClearPrimaryAccount(signin_metrics::ProfileSignout::kTest);

  // Now sign in with a different user through a non-extension access point.
  // The pref should also record an extension explicit sign in for them.
  GaiaId other_gaia_id("other_account_id");
  CoreAccountId other_account_id =
      AddToAccountTracker(other_gaia_id, "user2@gmail.com");

  manager_->SetPrimaryAccountInfo(
      account_tracker()->GetAccountInfo(other_account_id).GetCoreAccountInfo(),
      signin::ConsentLevel::kSignin,
      signin_metrics::AccessPoint::kChromeSigninInterceptBubble);

  EXPECT_TRUE(
      SigninPrefs(*prefs()).GetExtensionsExplicitBrowserSignin(other_gaia_id));

  // Verify histograms as well that this was for a new opt-in.
  histogram_tester_.ExpectUniqueSample(
      "Signin.Extensions.ExplicitSigninFromExtensionInstallBubble",
      /*sample=*/true, /*expected_bucket_count=*/1);
  histogram_tester_.ExpectUniqueSample(
      "Signin.Extensions.ExplicitSigninFromAnyAccessPoint",
      /*sample=*/true,
      /*expected_bucket_count=*/2);

  // Sign out, then sign in again through the extensions install bubble.
  manager_->ClearPrimaryAccount(signin_metrics::ProfileSignout::kTest);
  manager_->SetPrimaryAccountInfo(
      account_tracker()->GetAccountInfo(account_id).GetCoreAccountInfo(),
      signin::ConsentLevel::kSignin,
      signin_metrics::AccessPoint::kExtensionInstallBubble);

  // Verify that entries are recorded for existing opt-in.
  histogram_tester_.ExpectBucketCount(
      "Signin.Extensions.ExplicitSigninFromExtensionInstallBubble",
      /*sample=*/true, /*expected_count=*/1);
  histogram_tester_.ExpectBucketCount(
      "Signin.Extensions.ExplicitSigninFromExtensionInstallBubble",
      /*sample=*/false, /*expected_count=*/1);
  histogram_tester_.ExpectBucketCount(
      "Signin.Extensions.ExplicitSigninFromAnyAccessPoint",
      /*sample=*/true, /*expected_count=*/2);
  histogram_tester_.ExpectBucketCount(
      "Signin.Extensions.ExplicitSigninFromAnyAccessPoint",
      /*sample=*/false, /*expected_count=*/1);
}

// Test that the bookmarks explicit signin pref is set for all new sign-ins.
TEST_F(PrimaryAccountManagerTest, ExplicitSigninBookmarksPref) {
  CreatePrimaryAccountManager();
  GaiaId gaia_id("account_id");
  CoreAccountId account_id = AddToAccountTracker(gaia_id, "user@gmail.com");

  ASSERT_FALSE(
      SigninPrefs(*prefs()).GetBookmarksExplicitBrowserSignin(gaia_id));

  // Simulate an explicit signin through the bookmark bubble.
  manager_->SetPrimaryAccountInfo(
      account_tracker()->GetAccountInfo(account_id).GetCoreAccountInfo(),
      signin::ConsentLevel::kSignin,
      signin_metrics::AccessPoint::kBookmarkBubble);

  EXPECT_TRUE(SigninPrefs(*prefs()).GetBookmarksExplicitBrowserSignin(gaia_id));

  // Clearing signin.
  manager_->ClearPrimaryAccount(signin_metrics::ProfileSignout::kTest);

  // Now sign in with a different user through a non-bookmarks access point.
  GaiaId other_gaia_id("other_account_id");
  CoreAccountId other_account_id =
      AddToAccountTracker(other_gaia_id, "user2@gmail.com");

  manager_->SetPrimaryAccountInfo(
      account_tracker()->GetAccountInfo(other_account_id).GetCoreAccountInfo(),
      signin::ConsentLevel::kSignin,
      signin_metrics::AccessPoint::kChromeSigninInterceptBubble);

  EXPECT_TRUE(
      SigninPrefs(*prefs()).GetBookmarksExplicitBrowserSignin(other_gaia_id));

  // Quickly verify that the pref is still true for `gaia_id`.
  EXPECT_TRUE(SigninPrefs(*prefs()).GetBookmarksExplicitBrowserSignin(gaia_id));
}

TEST_F(PrimaryAccountManagerTest,
       ExplicitSigninBookmarksPref_ResetWhenSyncTurnedOn) {
  CreatePrimaryAccountManager();
  GaiaId gaia_id("account_id");
  CoreAccountId account_id = AddToAccountTracker(gaia_id, "user@gmail.com");

  ASSERT_FALSE(
      SigninPrefs(*prefs()).GetBookmarksExplicitBrowserSignin(gaia_id));

  manager_->SetPrimaryAccountInfo(
      account_tracker()->GetAccountInfo(account_id).GetCoreAccountInfo(),
      signin::ConsentLevel::kSignin,
      signin_metrics::AccessPoint::kBookmarkBubble);

  ASSERT_TRUE(SigninPrefs(*prefs()).GetBookmarksExplicitBrowserSignin(gaia_id));

  // Turn on sync. This should disable account storage for
  // bookmarks again.
  manager_->SetPrimaryAccountInfo(
      account_tracker()->GetAccountInfo(account_id).GetCoreAccountInfo(),
      signin::ConsentLevel::kSync,
      signin_metrics::AccessPoint::kChromeSigninInterceptBubble);

  EXPECT_FALSE(
      SigninPrefs(*prefs()).GetBookmarksExplicitBrowserSignin(gaia_id));
  histogram_tester_.ExpectUniqueSample(
      "Signin.Bookmarks.SyncTurnedOnWithAccountStorageEnabled",
      /*sample=*/true, /*expected_bucket_count=*/1);
}

// Tests that for users already signed in `ExplicitSigninExtensionsPref` is not
// set.
TEST_F(PrimaryAccountManagerTest,
       ExplicitSigninExtensionsPref_AlreadySignedIn) {
  GaiaId gaia_id("gaia_id");
  CoreAccountId account_id = AddToAccountTracker(gaia_id, "user@gmail.com");
  user_prefs_.SetString(prefs::kGoogleServicesAccountId, account_id.ToString());
  user_prefs_.SetBoolean(prefs::kGoogleServicesConsentedToSync, false);

  ASSERT_FALSE(
      SigninPrefs(*prefs()).GetExtensionsExplicitBrowserSignin(gaia_id));

  CreatePrimaryAccountManager();

  EXPECT_FALSE(
      SigninPrefs(*prefs()).GetExtensionsExplicitBrowserSignin(gaia_id));
}

// Tests that for users already signed in `ExplicitSigninBookmarksPref` is not
// set.
TEST_F(PrimaryAccountManagerTest, ExplicitSigninBookmarksPref_AlreadySignedIn) {
  GaiaId gaia_id("gaia_id");
  CoreAccountId account_id = AddToAccountTracker(gaia_id, "user@gmail.com");
  user_prefs_.SetString(prefs::kGoogleServicesAccountId, account_id.ToString());
  user_prefs_.SetBoolean(prefs::kGoogleServicesConsentedToSync, false);

  ASSERT_FALSE(
      SigninPrefs(*prefs()).GetBookmarksExplicitBrowserSignin(gaia_id));

  CreatePrimaryAccountManager();

  EXPECT_FALSE(
      SigninPrefs(*prefs()).GetBookmarksExplicitBrowserSignin(gaia_id));

  histogram_tester_.ExpectBucketCount(
      "Signin.ExplicitSigninDatatypeMigration",
      PrimaryAccountManager::ExplicitSigninDatatypeMigrationState::kSignedIn,
      1);
  histogram_tester_.ExpectBucketCount(
      "Signin.ExplicitSigninDatatypeMigration",
      PrimaryAccountManager::ExplicitSigninDatatypeMigrationState::
          kSignedInWithExplicitBookmarks,
      0);
  histogram_tester_.ExpectBucketCount(
      "Signin.ExplicitSigninDatatypeMigration",
      PrimaryAccountManager::ExplicitSigninDatatypeMigrationState::
          kSignedInWithExplicitExtensions,
      0);
}

TEST_F(PrimaryAccountManagerTest, ExplicitSigninExtensionsPref_AlreadySyncing) {
  GaiaId gaia_id("gaia_id");
  CoreAccountId account_id = AddToAccountTracker(gaia_id, "user@gmail.com");
  user_prefs_.SetString(prefs::kGoogleServicesAccountId, account_id.ToString());
  user_prefs_.SetBoolean(prefs::kGoogleServicesConsentedToSync, true);

  ASSERT_FALSE(
      SigninPrefs(*prefs()).GetBookmarksExplicitBrowserSignin(gaia_id));

  CreatePrimaryAccountManager();

  EXPECT_FALSE(
      SigninPrefs(*prefs()).GetExtensionsExplicitBrowserSignin(gaia_id));
}

TEST_F(PrimaryAccountManagerTest, ExplicitSigninBookmarksPref_AlreadySyncing) {
  GaiaId gaia_id("gaia_id");
  CoreAccountId account_id = AddToAccountTracker(gaia_id, "user@gmail.com");
  user_prefs_.SetString(prefs::kGoogleServicesAccountId, account_id.ToString());
  user_prefs_.SetBoolean(prefs::kGoogleServicesConsentedToSync, true);

  ASSERT_FALSE(
      SigninPrefs(*prefs()).GetBookmarksExplicitBrowserSignin(gaia_id));

  CreatePrimaryAccountManager();

  EXPECT_FALSE(
      SigninPrefs(*prefs()).GetBookmarksExplicitBrowserSignin(gaia_id));
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

namespace {
constexpr char kClearOnSignoutPref[] = "test.clear_on_signout";
constexpr char kKeptOnSignoutPref[] = "test.kept_on_signout";
constexpr char kTestPrefValue[] = "value";
}  // namespace

class PrimaryAccountManagerClearPrefsOnSignoutTest
    : public PrimaryAccountManagerTest {
 public:
  PrimaryAccountManagerClearPrefsOnSignoutTest() {
    user_prefs_.registry()->RegisterStringPref(
        kClearOnSignoutPref, std::string(),
        user_prefs::PrefRegistrySyncable::CLEAR_ON_SIGNOUT);
    user_prefs_.registry()->RegisterStringPref(kKeptOnSignoutPref,
                                               std::string());
  }

  // Gives both test prefs a user-set value.
  void SetTestPrefs() {
    user_prefs_.SetString(kClearOnSignoutPref, kTestPrefValue);
    user_prefs_.SetString(kKeptOnSignoutPref, kTestPrefValue);
  }

  void SignIn(const GaiaId& gaia_id,
              const std::string& email,
              ConsentLevel consent_level) {
    CoreAccountId account_id = AddToAccountTracker(gaia_id, email);
    manager_->SetPrimaryAccountInfo(
        account_tracker()->GetAccountInfo(account_id).GetCoreAccountInfo(),
        consent_level, AccessPoint::kSettings);
  }

  // PrimaryAccountManagerTest:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override {
    pref_value_in_last_notification_ =
        user_prefs_.GetString(kClearOnSignoutPref);
    PrimaryAccountManagerTest::OnPrimaryAccountChanged(event_details);
  }

 protected:
  // The value of `kClearOnSignoutPref` when observers were last notified of a
  // primary account change.
  std::optional<std::string> pref_value_in_last_notification_;
};

TEST_F(PrimaryAccountManagerClearPrefsOnSignoutTest,
       ClearsPrefsWhenStoredAccountCannotBeRestored) {
  CoreAccountId account_id = account_tracker()->PickAccountIdForAccount(
      GaiaId("gaia_id"), "user@gmail.com");
  ASSERT_TRUE(account_tracker()->GetAccountInfo(account_id).IsEmpty());
  user_prefs_.SetString(prefs::kGoogleServicesAccountId, account_id.ToString());
  user_prefs_.SetBoolean(prefs::kGoogleServicesConsentedToSync, false);
  SetTestPrefs();

  CreatePrimaryAccountManager();

  ASSERT_FALSE(manager_->HasPrimaryAccount(ConsentLevel::kSignin));
  EXPECT_FALSE(user_prefs_.HasPrefPath(kClearOnSignoutPref));
  EXPECT_EQ(user_prefs_.GetString(kKeptOnSignoutPref), kTestPrefValue);
}

TEST_F(PrimaryAccountManagerClearPrefsOnSignoutTest,
       ClearsPrefsWhenTokenServiceIsClearedAtStartup) {
  CreatePrimaryAccountManager();
  SignIn(GaiaId("gaia_id"), "user@gmail.com", ConsentLevel::kSignin);
  SetTestPrefs();
  ShutDownManager();
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kClearTokenService);

  CreatePrimaryAccountManager();

  ASSERT_FALSE(manager_->HasPrimaryAccount(ConsentLevel::kSignin));
  EXPECT_FALSE(user_prefs_.HasPrefPath(kClearOnSignoutPref));
  EXPECT_EQ(user_prefs_.GetString(kKeptOnSignoutPref), kTestPrefValue);
}

TEST_F(PrimaryAccountManagerClearPrefsOnSignoutTest,
       KeepsPrefsOnStartupWhileSignedOut) {
  SetTestPrefs();

  CreatePrimaryAccountManager();

  ASSERT_FALSE(manager_->HasPrimaryAccount(ConsentLevel::kSignin));
  EXPECT_EQ(user_prefs_.GetString(kClearOnSignoutPref), kTestPrefValue);
}

TEST_F(PrimaryAccountManagerClearPrefsOnSignoutTest,
       KeepsPrefsOnStartupWhileSignedIn) {
  CreatePrimaryAccountManager();
  SignIn(GaiaId("gaia_id"), "user@gmail.com", ConsentLevel::kSignin);
  SetTestPrefs();

  ShutDownManager();
  CreatePrimaryAccountManager();

  ASSERT_TRUE(manager_->HasPrimaryAccount(ConsentLevel::kSignin));
  EXPECT_EQ(user_prefs_.GetString(kClearOnSignoutPref), kTestPrefValue);
}

TEST_F(PrimaryAccountManagerClearPrefsOnSignoutTest, KeepsPrefsOnSignin) {
  CreatePrimaryAccountManager();
  SetTestPrefs();

  SignIn(GaiaId("gaia_id"), "user@gmail.com", ConsentLevel::kSignin);

  EXPECT_EQ(user_prefs_.GetString(kClearOnSignoutPref), kTestPrefValue);
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(PrimaryAccountManagerClearPrefsOnSignoutTest,
       KeepsPrefsOnRevokeSyncConsent) {
  CreatePrimaryAccountManager();
  SignIn(GaiaId("gaia_id"), "user@gmail.com", ConsentLevel::kSync);
  SetTestPrefs();

  manager_->RevokeSyncConsent(ProfileSignout::kTest);

  ASSERT_TRUE(manager_->HasPrimaryAccount(ConsentLevel::kSignin));
  EXPECT_EQ(user_prefs_.GetString(kClearOnSignoutPref), kTestPrefValue);
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(PrimaryAccountManagerClearPrefsOnSignoutTest,
       KeepsPrefsWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(switches::kClearPrefsOnSignout);
  CreatePrimaryAccountManager();
  SignIn(GaiaId("gaia_id"), "user@gmail.com", ConsentLevel::kSignin);
  SetTestPrefs();

  manager_->ClearPrimaryAccount(ProfileSignout::kTest);

  EXPECT_EQ(user_prefs_.GetString(kClearOnSignoutPref), kTestPrefValue);
}

TEST_F(PrimaryAccountManagerClearPrefsOnSignoutTest, ClearsPrefsOnSignout) {
  CreatePrimaryAccountManager();
  SignIn(GaiaId("gaia_id"), "user@gmail.com", ConsentLevel::kSignin);
  SetTestPrefs();
  pref_value_in_last_notification_.reset();

  manager_->ClearPrimaryAccount(ProfileSignout::kTest);

  EXPECT_FALSE(user_prefs_.HasPrefPath(kClearOnSignoutPref));
  EXPECT_EQ(user_prefs_.GetString(kKeptOnSignoutPref), kTestPrefValue);
  // Observers of the sign-out already see the cleared value.
  EXPECT_THAT(pref_value_in_last_notification_,
              testing::Optional(std::string()));
}

TEST_F(PrimaryAccountManagerClearPrefsOnSignoutTest,
       PrefObserversSeeCompletedSignout) {
  CreatePrimaryAccountManager();
  CoreAccountId account_id =
      AddToAccountTracker(GaiaId("gaia_id"), "user@gmail.com");
  manager_->SetPrimaryAccountInfo(
      account_tracker()->GetAccountInfo(account_id).GetCoreAccountInfo(),
      ConsentLevel::kSignin, AccessPoint::kSettings);
  token_service_->UpdateCredentials(account_id, "refresh_token");
  SetTestPrefs();
  std::optional<bool> signed_in_when_cleared;
  std::optional<bool> had_refresh_token_when_cleared;
  std::optional<bool> notifying_observers_when_cleared;
  PrefChangeRegistrar registrar;
  registrar.Init(&user_prefs_);
  registrar.Add(kClearOnSignoutPref, base::BindLambdaForTesting([&] {
                  signed_in_when_cleared =
                      manager_->HasPrimaryAccount(ConsentLevel::kSignin);
                  had_refresh_token_when_cleared =
                      token_service_->RefreshTokenIsAvailable(account_id);
                  notifying_observers_when_cleared =
                      manager_->IsCallingPrimaryAccountObservers();
                }));

  manager_->ClearPrimaryAccount(ProfileSignout::kTest);

  EXPECT_THAT(signed_in_when_cleared, testing::Optional(false));
  EXPECT_THAT(had_refresh_token_when_cleared, testing::Optional(false));
  // Pref observers can't change the primary account while it's being changed.
  EXPECT_THAT(notifying_observers_when_cleared, testing::Optional(true));
}

TEST_F(PrimaryAccountManagerClearPrefsOnSignoutTest,
       KeepsManagedValueOnSignout) {
  CreatePrimaryAccountManager();
  SignIn(GaiaId("gaia_id"), "user@gmail.com", ConsentLevel::kSignin);
  SetTestPrefs();
  user_prefs_.SetManagedPref(kClearOnSignoutPref, base::Value("managed"));

  manager_->ClearPrimaryAccount(ProfileSignout::kTest);

  EXPECT_FALSE(user_prefs_.GetUserPref(kClearOnSignoutPref));
  EXPECT_EQ(user_prefs_.GetString(kClearOnSignoutPref), "managed");
}
#endif  // !BUILDFLAG(IS_CHROMEOS)
