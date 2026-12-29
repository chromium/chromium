// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/signin/account_switching_manager.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/json/values_util.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/cookie_settings_factory.h"
#include "chrome/browser/metrics/profile_metrics_service_factory.h"
#include "chrome/browser/prefs/browser_prefs.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/signin/account_preview_data_service_factory.h"
#include "chrome/browser/signin/account_reconcilor_factory.h"
#include "chrome/browser/signin/account_switching_manager_factory.h"
#include "chrome/browser/signin/account_switching_metrics.h"
#include "chrome/browser/signin/account_switching_profile_creator.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_pref_names.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/signin/signin_util.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/browser_manager_service.h"
#include "chrome/browser/ui/browser_manager_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/signin/account_switching_bubble.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "chrome/test/user_education/mock_browser_user_education_interface.h"
#include "components/content_settings/core/browser/cookie_settings.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/policy/core/common/features.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/gaia_id_hash.h"
#include "components/signin/public/base/signin_client.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/browser/account_preview_data.h"
#include "components/signin/public/browser/account_preview_data_service.h"
#include "components/signin/public/browser/test_account_preview_data_service.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/accounts_mutator.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/primary_account_change_event.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "components/signin/public/identity_manager/signin_constants.h"
#include "components/signin/public/identity_manager/tribool.h"
#include "components/sync/base/data_type.h"
#include "components/sync/protocol/sync_enums.pb.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/test/browser_task_environment.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace signin {

namespace {

class ScopedTestBrowser {
 public:
  explicit ScopedTestBrowser(Profile* profile)
      : ScopedTestBrowser(profile,
                          BrowserWindowInterface::Type::TYPE_NORMAL,
                          /*delete_scheduled=*/false) {}

  ScopedTestBrowser(Profile* profile,
                    BrowserWindowInterface::Type type,
                    bool delete_scheduled)
      : profile_(profile), delete_scheduled_(delete_scheduled) {
    ON_CALL(browser_, GetProfile()).WillByDefault(testing::Return(profile_));
    ON_CALL(browser_, GetType()).WillByDefault(testing::Return(type));
    ON_CALL(browser_, IsDeleteScheduled()).WillByDefault([this]() {
      return delete_scheduled_;
    });
    ON_CALL(browser_, GetWeakPtr()).WillByDefault([this]() {
      return weak_ptr_factory_.GetWeakPtr();
    });
    ON_CALL(browser_, RegisterDidBecomeActive(testing::_))
        .WillByDefault(
            [this](BrowserWindowInterface::DidBecomeActiveCallback cb) {
              return active_callbacks_.Add(std::move(cb));
            });
    ON_CALL(browser_, RegisterDidBecomeInactive(testing::_)).WillByDefault([] {
      return base::CallbackListSubscription();
    });
    ON_CALL(browser_, RegisterBrowserDidClose(testing::_))
        .WillByDefault(
            [this](BrowserWindowInterface::BrowserDidCloseCallback cb) {
              return close_callbacks_.Add(std::move(cb));
            });
    BrowserManagerServiceFactory::GetForProfile(profile_)->AddBrowserForTesting(
        &browser_);
  }

  ~ScopedTestBrowser() { Close(); }

  void Close() {
    if (closed_) {
      return;
    }
    closed_ = true;
    delete_scheduled_ = true;
    weak_ptr_factory_.InvalidateWeakPtrs();
    close_callbacks_.Notify(&browser_);
  }

  BrowserWindowInterface* browser() { return &browser_; }

 private:
  raw_ptr<Profile> profile_;
  bool delete_scheduled_ = false;
  bool closed_ = false;
  testing::NiceMock<MockBrowserWindowInterface> browser_;
  base::RepeatingCallbackList<void(BrowserWindowInterface*)> active_callbacks_;
  base::RepeatingCallbackList<void(BrowserWindowInterface*)> close_callbacks_;
  base::WeakPtrFactory<BrowserWindowInterface> weak_ptr_factory_{&browser_};
};

void FlushPostedTasks() {
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

class AccountSwitchingManagerTest : public testing::Test {
 public:
  AccountSwitchingManagerTest() = default;

  void SetUp() override {
    ASSERT_TRUE(profile_manager_.SetUp());

    TestingProfile::TestingFactories factories =
        IdentityTestEnvironmentProfileAdaptor::
            GetIdentityTestEnvironmentFactories();
    factories.emplace_back(
        AccountPreviewDataServiceFactory::GetInstance(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<TestAccountPreviewDataService>();
            }));
    factories.emplace_back(
        SyncServiceFactory::GetInstance(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<syncer::TestSyncService>();
            }));

    profile_ = profile_manager_.CreateTestingProfile("Profile 1",
                                                     std::move(factories));
    other_profile_ = profile_manager_.CreateTestingProfile("Profile 2");

    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_);
    preview_service_ = static_cast<TestAccountPreviewDataService*>(
        AccountPreviewDataServiceFactory::GetForProfile(profile_));
    sync_service_ = static_cast<syncer::TestSyncService*>(
        SyncServiceFactory::GetForProfile(profile_));
    manager_ = AccountSwitchingManagerFactory::GetForProfile(profile_);
    ASSERT_NE(preview_service_, nullptr);
    ASSERT_NE(sync_service_, nullptr);
    ASSERT_NE(manager_, nullptr);

    primary_account_ = identity_test_env()->MakePrimaryAccountAvailable(
        "primary@gmail.com", ConsentLevel::kSignin);
    secondary_account_ =
        identity_test_env()->MakeAccountAvailable("secondary@gmail.com");
    third_account_ =
        identity_test_env()->MakeAccountAvailable("third@gmail.com");
    fourth_account_ =
        identity_test_env()->MakeAccountAvailable("fourth@gmail.com");

    // Stamp accounts A, B, and C as signed in 28+ days ago so tests start in an
    // eligible baseline state; leave `fourth_account_` unstamped for grace
    // period tests.
    const base::Time past_grace_period =
        base::Time::Now() -
        AccountSwitchingManager::kPrimaryAccountSigninGracePeriod;
    SigninPrefs signin_prefs(*profile_->GetPrefs());
    signin_prefs.SetChromeLastSigninTime(primary_account_.GetGaiaId(),
                                         past_grace_period);
    signin_prefs.SetChromeLastSigninTime(secondary_account_.GetGaiaId(),
                                         past_grace_period);
    signin_prefs.SetChromeLastSigninTime(third_account_.GetGaiaId(),
                                         past_grace_period);

    // Record `primary_account_` on Profile 1's own attributes entry to mirror
    // real multi-profile state.
    ProfileAttributesEntry* profile_entry = GetProfileEntry(profile_);
    ASSERT_NE(profile_entry, nullptr);
    profile_entry->SetAuthInfo(primary_account_.GetGaiaId(),
                               u"primary@gmail.com",
                               /*is_consented_primary_account=*/false);

    SetUpMockPromoBubble();
    SetCandidate(secondary_account_.GetGaiaId());
    SetDefaultPreviewData();
  }

  void TearDown() override {
    default_test_browser_.reset();
    last_promo_result_callback_.Reset();
    show_bubble_callback_override_.reset();
    manager_ = nullptr;
    sync_service_ = nullptr;
    preview_service_ = nullptr;
    identity_test_env_adaptor_.reset();
    profile_ = nullptr;
    other_profile_ = nullptr;
  }

 protected:
  IdentityTestEnvironment* identity_test_env() {
    return identity_test_env_adaptor_->identity_test_env();
  }

  ProfileAttributesEntry* GetProfileEntry(Profile* profile) {
    return profile_manager_.profile_manager()
        ->GetProfileAttributesStorage()
        .GetProfileAttributesWithPath(profile->GetPath());
  }

  AccountPreviewDataService::AccountPreviewPreference MakePreference(
      const GaiaId& gaia_id) const {
    AccountPreviewDataService::AccountPreviewPreference pref;
    pref.gaia_id = gaia_id;
    pref.preferred_data_types.push_back(
        {syncer::PASSWORDS, SyncDataQuartile::kAboveQ3});
    pref.other_device_info.form_factor =
        sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE;
    pref.other_device_info.enabled_data_types = {syncer::PASSWORDS};
    return pref;
  }

  AccountPreviewData MakePreviewData(
      size_t passwords,
      size_t bookmarks,
      size_t autofill,
      sync_pb::SyncEnums_DeviceFormFactor form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_UNSPECIFIED)
      const {
    AccountPreviewData data;
    data.counts[syncer::PASSWORDS] = passwords;
    data.counts[syncer::BOOKMARKS] = bookmarks;
    data.counts[syncer::AUTOFILL] = autofill;
    if (form_factor !=
        sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_UNSPECIFIED) {
      DevicePreview device;
      device.cache_guid = "remote-device";
      device.last_updated = base::Time::Now();
      device.form_factor = form_factor;
      device.interested_data_types = {syncer::PASSWORDS, syncer::BOOKMARKS,
                                      syncer::AUTOFILL};
      data.devices.push_back(std::move(device));
    }
    return data;
  }

  void SetDefaultPreviewData() {
    preview_service_->SetPreviewDataForAccount(primary_account_.GetGaiaId(),
                                               MakePreviewData(1, 5, 2));
    preview_service_->SetPreviewDataForAccount(
        secondary_account_.GetGaiaId(),
        MakePreviewData(
            36, 124, 15,
            sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE));
    preview_service_->SetPreviewDataForAccount(
        third_account_.GetGaiaId(),
        MakePreviewData(
            20, 40, 10,
            sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_TABLET));
    preview_service_->SetPreviewDataForAccount(
        fourth_account_.GetGaiaId(),
        MakePreviewData(
            12, 30, 8,
            sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP));
  }

  void SetCandidate(const GaiaId& gaia_id) {
    preview_service_->SetPreferredAccountForSwitching(MakePreference(gaia_id));
  }

  void ClearCandidate() {
    preview_service_->SetPreferredAccountForSwitching(std::nullopt);
  }

  void SwitchPrimaryAccountInProfile(
      const AccountInfo& new_primary,
      bool stamp_past_grace_period = true,
      signin_metrics::AccessPoint access_point =
          signin_metrics::AccessPoint::kStartPage) {
    PrimaryAccountMutator* mutator =
        identity_test_env()->identity_manager()->GetPrimaryAccountMutator();
    ASSERT_NE(mutator, nullptr);
    ASSERT_TRUE(mutator->RemovePrimaryAccountButKeepTokens(
        signin_metrics::ProfileSignout::kSignoutForAccountSwitching));
    ASSERT_EQ(mutator->SetPrimaryAccount(new_primary.GetAccountId(),
                                         ConsentLevel::kSignin, access_point),
              PrimaryAccountMutator::PrimaryAccountError::kNoError);
    ProfileAttributesEntry* profile_entry = GetProfileEntry(profile_);
    ASSERT_NE(profile_entry, nullptr);
    profile_entry->SetAuthInfo(new_primary.GetGaiaId(),
                               base::UTF8ToUTF16(new_primary.GetEmail()),
                               /*is_consented_primary_account=*/false);
    if (stamp_past_grace_period) {
      SigninPrefs(*profile_->GetPrefs())
          .SetChromeLastSigninTime(
              new_primary.GetGaiaId(),
              base::Time::Now() -
                  AccountSwitchingManager::kPrimaryAccountSigninGracePeriod);
    }
  }

  void SetUpMockPromoBubble() {
    ON_CALL(mock_show_bubble_callback_, Run)
        .WillByDefault(
            [this](BrowserWindowInterface*,
                   const AccountSwitchingBubbleData& bubble_data,
                   base::OnceCallback<void(AccountSwitchingPromoResult)>
                       callback) {
              ++promo_show_count_;
              last_promo_bubble_data_ = bubble_data;
              last_promo_primary_account_ = bubble_data.primary_account;
              last_promo_target_account_ = bubble_data.target_account;
              last_promo_result_callback_ = std::move(callback);
              return base::ScopedClosureRunner(base::BindLambdaForTesting(
                  [this]() { ++promo_close_handle_count_; }));
            });
    show_bubble_callback_ = mock_show_bubble_callback_.Get();
    show_bubble_callback_override_.emplace(
        AccountSwitchingManager::SetShowBubbleCallbackForTesting(
            &show_bubble_callback_));
  }

  BrowserWindowInterface* EnsureTestBrowser() {
    if (!default_test_browser_) {
      default_test_browser_ = std::make_unique<ScopedTestBrowser>(profile_);
    }
    return default_test_browser_->browser();
  }

  bool TriggerPromo(AccountSwitchingManager* manager = nullptr) {
    if (!manager) {
      manager = manager_;
    }
    EnsureTestBrowser();
    const bool was_active = manager->IsPromoActiveForTesting();
    const int initial_show_count = promo_show_count_;
    manager->TriggerStartupEvaluationForTesting();
    if (was_active) {
      return promo_show_count_ > initial_show_count;
    }
    return manager->IsPromoActiveForTesting();
  }

  void ResolvePendingPromo(AccountSwitchingPromoResult result) {
    ASSERT_TRUE(last_promo_result_callback_);
    if (result == AccountSwitchingPromoResult::kAccepted ||
        result == AccountSwitchingPromoResult::kDeclined ||
        result == AccountSwitchingPromoResult::kDismissed ||
        result == AccountSwitchingPromoResult::kIgnored) {
      // `mock_show_bubble_callback_` bypasses `SigninViewController`, which
      // records the impression when showing the bubble widget.
      AccountSwitchingManager::RecordPromoShown(
          *profile_->GetPrefs(), last_promo_primary_account_.GetGaiaId(),
          last_promo_target_account_.GetGaiaId());
    }
    std::move(last_promo_result_callback_).Run(result);
  }

  void ShowAndResolvePromo(AccountSwitchingPromoResult result) {
    ASSERT_TRUE(TriggerPromo());
    ASSERT_TRUE(manager_->IsPromoActiveForTesting());
    ResolvePendingPromo(result);
    ASSERT_FALSE(manager_->IsPromoActiveForTesting());
  }

  void InitNewProfileArm(base::test::ScopedFeatureList& feature_list,
                         bool skip_cooldown = false) {
    base::FieldTrialParams params = {
        {switches::kAccountPreviewSwitchingAccountDesktopArm.name,
         "new_profile"}};
    if (skip_cooldown) {
      params[switches::kEnableAccountPreviewSwitchingAccountSkipCooldown.name] =
          "true";
    }
    feature_list.InitAndEnableFeatureWithParameters(
        switches::kEnableAccountPreviewSwitchingAccount, params);
    manager_->SetNewProfileCreationCallbackForTesting(base::DoNothing());
  }

  std::unique_ptr<AccountSwitchingManager> CreateStandaloneManager(
      Profile* profile = nullptr) {
    return std::make_unique<AccountSwitchingManager>(
        profile_->GetPrefs(), TestingBrowserProcess::GetGlobal()->local_state(),
        ChromeSigninClientFactory::GetForProfile(profile_),
        IdentityManagerFactory::GetForProfile(profile_),
        AccountPreviewDataServiceFactory::GetForProfile(profile_),
        SyncServiceFactory::GetForProfile(profile_),
        AccountReconcilorFactory::GetForProfile(profile_),
        ProfileMetricsServiceFactory::GetForProfile(profile_),
        ProfileBrowserCollection::GetForProfile(profile_), profile);
  }

  void ShowAcceptAndCompleteSwitch(bool success) {
    ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
    ASSERT_TRUE(manager_->IsSwitchInProgressForTesting());
    manager_->CompleteSwitchForTesting(success);
    ASSERT_FALSE(manager_->IsSwitchInProgressForTesting());
  }

  void EnsureStartupEvaluationFlushed() {
    task_environment_.FastForwardBy(
        switches::kAccountPreviewSwitchingAccountStartupDelay.Get());
    FlushPostedTasks();
  }

  void ExpectStartupShouldShowResult(
      AccountSwitchingPromoShouldShowResult expected) {
    SCOPED_TRACE(static_cast<int>(expected));
    base::HistogramTester histogram_tester;
    auto standalone_manager = CreateStandaloneManager(profile_);
    FlushPostedTasks();
    histogram_tester.ExpectUniqueSample(
        "Signin.AccountSwitchingPromo.ShouldShowResult", expected, 1);
    standalone_manager->Shutdown();
  }

  void ExpectIneligibleWhenSigninCookiesOrUsernamePatternDisallowed() {
    EXPECT_TRUE(manager_->CanShowPromoForTesting());

    // Disallowed sign-in cookies block eligibility.
    CookieSettingsFactory::GetForProfile(profile_)->SetDefaultCookieSetting(
        CONTENT_SETTING_BLOCK);
    EXPECT_FALSE(manager_->CanShowPromoForTesting());
    ExpectStartupShouldShowResult(
        AccountSwitchingPromoShouldShowResult::kSigninCookiesDisallowed);
    CookieSettingsFactory::GetForProfile(profile_)->SetDefaultCookieSetting(
        CONTENT_SETTING_ALLOW);
    EXPECT_TRUE(manager_->CanShowPromoForTesting());

    // Username pattern excluding the candidate account blocks eligibility.
    PrefService* local_state =
        TestingBrowserProcess::GetGlobal()->local_state();
    ASSERT_NE(local_state, nullptr);
    base::ScopedClosureRunner clear_pattern(
        base::BindLambdaForTesting([local_state]() {
          local_state->ClearPref(prefs::kGoogleServicesUsernamePattern);
        }));
    local_state->SetString(prefs::kGoogleServicesUsernamePattern,
                           primary_account_.GetEmail());
    EXPECT_FALSE(manager_->CanShowPromoForTesting());
  }

  struct FeatureInitializer {
    FeatureInitializer() {
      feature_list.InitWithFeatures(
          {switches::kEnableAccountPreviewData,
           switches::kEnableAccountPreviewSwitchingAccount},
          {});
    }
    base::test::ScopedFeatureList feature_list;
  } feature_initializer_;
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingProfileManager profile_manager_{TestingBrowserProcess::GetGlobal()};
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
  raw_ptr<TestingProfile> profile_ = nullptr;
  raw_ptr<TestingProfile> other_profile_ = nullptr;
  raw_ptr<TestAccountPreviewDataService> preview_service_ = nullptr;
  raw_ptr<syncer::TestSyncService> sync_service_ = nullptr;
  raw_ptr<AccountSwitchingManager> manager_ = nullptr;
  std::unique_ptr<ScopedTestBrowser> default_test_browser_;

  AccountInfo primary_account_;
  AccountInfo secondary_account_;
  AccountInfo third_account_;
  AccountInfo fourth_account_;

  testing::NiceMock<
      base::MockCallback<AccountSwitchingManager::ShowBubbleCallback>>
      mock_show_bubble_callback_;
  AccountSwitchingManager::ShowBubbleCallback show_bubble_callback_;
  std::optional<base::AutoReset<AccountSwitchingManager::ShowBubbleCallback*>>
      show_bubble_callback_override_;
  int promo_show_count_ = 0;
  int promo_close_handle_count_ = 0;
  AccountSwitchingBubbleData last_promo_bubble_data_;
  AccountInfo last_promo_primary_account_;
  AccountInfo last_promo_target_account_;
  base::OnceCallback<void(AccountSwitchingPromoResult)>
      last_promo_result_callback_;
};

TEST_F(AccountSwitchingManagerTest, InitiallyEligibleAndShowPromo) {
  EXPECT_TRUE(manager_->CanShowPromoForTesting());

  // Without an open browser window, startup evaluation waits without
  // activating the promo.
  manager_->TriggerStartupEvaluationForTesting();
  EXPECT_FALSE(manager_->IsPromoActiveForTesting());
  EXPECT_TRUE(manager_->CanShowPromoForTesting());

  EXPECT_TRUE(TriggerPromo());
  EXPECT_TRUE(manager_->IsPromoActiveForTesting());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  EXPECT_EQ(promo_show_count_, 1);
  EXPECT_EQ(last_promo_primary_account_.GetEmail(),
            primary_account_.GetEmail());
  EXPECT_EQ(last_promo_target_account_.GetEmail(),
            secondary_account_.GetEmail());
}

TEST_F(AccountSwitchingManagerTest, PromoNotDisplayedDoesNotThrottle) {
  base::HistogramTester histogram_tester;
  ShowAndResolvePromo(AccountSwitchingPromoResult::kNotDisplayedOther);
  EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());
  EXPECT_TRUE(manager_->CanShowPromoForTesting());

  // Synchronous `kNotDisplayedOther` / `kNotDisplayedNoAvatarButton` results
  // return false from `ShowPromo()` and leave the promo eligible.
  for (AccountSwitchingPromoResult result :
       {AccountSwitchingPromoResult::kNotDisplayedOther,
        AccountSwitchingPromoResult::kNotDisplayedNoAvatarButton}) {
    EXPECT_CALL(mock_show_bubble_callback_, Run)
        .WillOnce([result](BrowserWindowInterface*,
                           const AccountSwitchingBubbleData&,
                           base::OnceCallback<void(AccountSwitchingPromoResult)>
                               callback) {
          std::move(callback).Run(result);
          return base::ScopedClosureRunner();
        });
    EXPECT_FALSE(TriggerPromo());
    EXPECT_FALSE(manager_->IsPromoActiveForTesting());
    EXPECT_TRUE(manager_->CanShowPromoForTesting());
  }

  histogram_tester.ExpectBucketCount(
      "Signin.AccountSwitchingPromo.Result",
      AccountSwitchingPromoResult::kNotDisplayedOther, 2);
  histogram_tester.ExpectBucketCount(
      "Signin.AccountSwitchingPromo.Result",
      AccountSwitchingPromoResult::kNotDisplayedNoAvatarButton, 1);
  histogram_tester.ExpectTotalCount("Signin.AccountSwitchingPromo.Result", 3);
  histogram_tester.ExpectTotalCount("Signin.AccountSwitchingPromo.ShownCount",
                                    0);
  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetDict(prefs::kAccountSwitchingPromoState)
                  .empty());
  const SigninPrefs signin_prefs(*profile_->GetPrefs());
  EXPECT_EQ(signin_prefs.GetAccountSwitchingPromoShownCount(
                primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
            0);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingPromoIgnoreCount(
                primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
            0);
}

TEST_F(AccountSwitchingManagerTest, PrimaryAccountSigninGracePeriod) {
  // Missing sign-in timestamp blocks eligibility (fail closed).
  SwitchPrimaryAccountInProfile(fourth_account_,
                                /*stamp_past_grace_period=*/false);
  SigninPrefs(*profile_->GetPrefs()).ClearAllChromeLastSigninTime();
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  EXPECT_FALSE(TriggerPromo());

  // Stamping sign-in now starts a 28-day grace period.
  SigninPrefs(*profile_->GetPrefs())
      .SetChromeLastSigninTime(fourth_account_.GetGaiaId(), base::Time::Now());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());

  // Just before 28 days: still blocked.
  task_environment_.AdvanceClock(
      AccountSwitchingManager::kPrimaryAccountSigninGracePeriod -
      base::Seconds(1));
  EXPECT_FALSE(manager_->CanShowPromoForTesting());

  // Exactly 28 days: eligible.
  task_environment_.AdvanceClock(base::Seconds(1));
  EXPECT_TRUE(manager_->CanShowPromoForTesting());

  // Null timestamp (`"0"`) fails closed rather than treating epoch delta as
  // elapsed.
  SigninPrefs(*profile_->GetPrefs())
      .SetChromeLastSigninTime(fourth_account_.GetGaiaId(), base::Time());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());

  // Future timestamp (clock skew) also fails closed within grace period.
  SigninPrefs(*profile_->GetPrefs())
      .SetChromeLastSigninTime(fourth_account_.GetGaiaId(),
                               base::Time::Now() + base::Days(1));
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
}

TEST_F(AccountSwitchingManagerTest, GlobalIgnoreCooldownAndPairIgnoreCap) {
  base::HistogramTester histogram_tester;
  // Dismissals and ignores 1 through 4 on `(A, B)` enforce a 7-day global
  // cooldown across all candidates and then recover.
  for (int i = 0; i < AccountSwitchingManager::kMaxPairIgnores - 1; ++i) {
    ASSERT_TRUE(manager_->CanShowPromoForTesting());
    ShowAndResolvePromo(i % 2 == 0 ? AccountSwitchingPromoResult::kDismissed
                                   : AccountSwitchingPromoResult::kIgnored);

    // Immediately blocked globally across all candidates.
    EXPECT_FALSE(manager_->CanShowPromoForTesting());
    if (i == 0) {
      ExpectStartupShouldShowResult(
          AccountSwitchingPromoShouldShowResult::kGlobalIgnoreCooldown);
    }
    SetCandidate(third_account_.GetGaiaId());
    EXPECT_FALSE(manager_->CanShowPromoForTesting());

    // Still blocked 1 second before the 7-day cooldown expires.
    task_environment_.AdvanceClock(
        AccountSwitchingManager::kGlobalIgnoreCooldown - base::Seconds(1));
    EXPECT_FALSE(manager_->CanShowPromoForTesting());

    // Eligible again once the 7-day cooldown expires.
    task_environment_.AdvanceClock(base::Seconds(1));
    EXPECT_TRUE(manager_->CanShowPromoForTesting());
    SetCandidate(secondary_account_.GetGaiaId());
    EXPECT_TRUE(manager_->CanShowPromoForTesting());
  }

  // 5th ignore in the opposite direction `(B, A)` hits the shared per-pair cap
  // of 5 for `{A, B}` and starts the 7-day global ignore cooldown.
  SwitchPrimaryAccountInProfile(secondary_account_);
  SetCandidate(primary_account_.GetGaiaId());
  ASSERT_TRUE(manager_->CanShowPromoForTesting());
  ShowAndResolvePromo(AccountSwitchingPromoResult::kDismissed);
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  ExpectStartupShouldShowResult(
      AccountSwitchingPromoShouldShowResult::kGlobalIgnoreCooldown);
  SetCandidate(third_account_.GetGaiaId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());

  task_environment_.AdvanceClock(
      AccountSwitchingManager::kGlobalIgnoreCooldown - base::Seconds(1));
  EXPECT_FALSE(manager_->CanShowPromoForTesting());

  // Once the 7-day global cooldown expires, `{A, B}` stays blocked in both
  // directions even after 365 days.
  task_environment_.AdvanceClock(base::Seconds(1));
  SetCandidate(primary_account_.GetGaiaId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  ExpectStartupShouldShowResult(
      AccountSwitchingPromoShouldShowResult::kPairIgnoreCapReached);
  SwitchPrimaryAccountInProfile(primary_account_);
  SetCandidate(secondary_account_.GetGaiaId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  ExpectStartupShouldShowResult(
      AccountSwitchingPromoShouldShowResult::kPairIgnoreCapReached);

  task_environment_.AdvanceClock(base::Days(365));
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  SwitchPrimaryAccountInProfile(secondary_account_);
  SetCandidate(primary_account_.GetGaiaId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());

  // Other pairs (both overlapping `{A, C}` and disjoint `{C, D}`) remain
  // eligible.
  SwitchPrimaryAccountInProfile(primary_account_);
  SetCandidate(third_account_.GetGaiaId());
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
  SwitchPrimaryAccountInProfile(third_account_);
  SetCandidate(fourth_account_.GetGaiaId());
  EXPECT_TRUE(manager_->CanShowPromoForTesting());

  // Counts live in `SigninPrefs` per pair rather than in the profile pref dict.
  const base::DictValue& state_dict =
      profile_->GetPrefs()->GetDict(prefs::kAccountSwitchingPromoState);
  EXPECT_FALSE(state_dict.contains("ignore_count"));
  EXPECT_FALSE(state_dict.contains("shown_count"));
  SigninPrefs signin_prefs(*profile_->GetPrefs());
  EXPECT_EQ(signin_prefs.GetAccountSwitchingPromoIgnoreCount(
                primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
            AccountSwitchingManager::kMaxPairIgnores);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingPromoShownCount(
                primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
            AccountSwitchingManager::kMaxPairIgnores);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingPromoIgnoreCount(
                primary_account_.GetGaiaId(), third_account_.GetGaiaId()),
            0);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingPromoIgnoreCount(
                third_account_.GetGaiaId(), fourth_account_.GetGaiaId()),
            0);

  // `ShownCount` increments for every shown promo of `{A, B}`, while `kIgnored`
  // (impressions 2 and 4) does not emit `DismissedAtShownCount`.
  EXPECT_THAT(
      histogram_tester.GetAllSamples("Signin.AccountSwitchingPromo.ShownCount"),
      testing::ElementsAre(base::Bucket(1, 1), base::Bucket(2, 1),
                           base::Bucket(3, 1), base::Bucket(4, 1),
                           base::Bucket(5, 1)));
  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "Signin.AccountSwitchingPromo.DismissedAtShownCount"),
              testing::ElementsAre(base::Bucket(1, 1), base::Bucket(3, 1),
                                   base::Bucket(5, 1)));
  histogram_tester.ExpectBucketCount("Signin.AccountSwitchingPromo.Result",
                                     AccountSwitchingPromoResult::kDismissed,
                                     3);
  histogram_tester.ExpectBucketCount("Signin.AccountSwitchingPromo.Result",
                                     AccountSwitchingPromoResult::kIgnored, 2);
  histogram_tester.ExpectTotalCount("Signin.AccountSwitchingPromo.Result", 5);

  // Pruning either account from `SigninPrefs` clears `{A, B}`'s counts and
  // restores eligibility if the account is present again.
  signin_prefs.RemoveAllAccountPrefsExcept({primary_account_.GetGaiaId(),
                                            third_account_.GetGaiaId(),
                                            fourth_account_.GetGaiaId()});
  EXPECT_EQ(signin_prefs.GetAccountSwitchingPromoIgnoreCount(
                primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
            0);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingPromoShownCount(
                primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
            0);
  SwitchPrimaryAccountInProfile(primary_account_);
  SetCandidate(secondary_account_.GetGaiaId());
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
}

TEST_F(AccountSwitchingManagerTest, ShownCountTrackedPerUnorderedAccountPair) {
  base::HistogramTester histogram_tester;

  // First impression for `{A, B}` (dismissed).
  ShowAndResolvePromo(AccountSwitchingPromoResult::kDismissed);
  task_environment_.AdvanceClock(
      AccountSwitchingManager::kGlobalIgnoreCooldown);

  // First impression for `{A, C}` (declined) starts at 1, independent of
  // `{A, B}`.
  SetCandidate(third_account_.GetGaiaId());
  ShowAndResolvePromo(AccountSwitchingPromoResult::kDeclined);
  task_environment_.AdvanceClock(
      AccountSwitchingManager::kGlobalExplicitDismissalCooldown);

  // Second impression for `{A, B}` in the reverse direction `(B, A)`
  // (accepted) continues `{A, B}`'s count at 2.
  SwitchPrimaryAccountInProfile(secondary_account_);
  SetCandidate(primary_account_.GetGaiaId());
  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);

  // First impression for disjoint pair `{C, D}` (dismissed) also starts at 1.
  SwitchPrimaryAccountInProfile(third_account_);
  task_environment_.AdvanceClock(AccountSwitchingManager::kPostSwitchCooldown);
  SetCandidate(fourth_account_.GetGaiaId());
  ShowAndResolvePromo(AccountSwitchingPromoResult::kDismissed);

  SigninPrefs signin_prefs(*profile_->GetPrefs());
  EXPECT_EQ(signin_prefs.GetAccountSwitchingPromoShownCount(
                primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
            2);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingPromoIgnoreCount(
                primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
            1);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingPromoShownCount(
                primary_account_.GetGaiaId(), third_account_.GetGaiaId()),
            1);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingPromoIgnoreCount(
                primary_account_.GetGaiaId(), third_account_.GetGaiaId()),
            0);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingPromoExplicitDismissalCount(
                primary_account_.GetGaiaId(), third_account_.GetGaiaId()),
            1);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingPromoShownCount(
                third_account_.GetGaiaId(), fourth_account_.GetGaiaId()),
            1);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingPromoIgnoreCount(
                third_account_.GetGaiaId(), fourth_account_.GetGaiaId()),
            1);

  EXPECT_THAT(
      histogram_tester.GetAllSamples("Signin.AccountSwitchingPromo.ShownCount"),
      testing::ElementsAre(base::Bucket(1, 3), base::Bucket(2, 1)));
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.DismissedAtShownCount", 1, 2);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.DeclinedAtShownCount", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.AcceptedAtShownCount", 2, 1);

  // Removing `B` resets `{A, B}` while keeping `{A, C}` and `{C, D}`.
  signin_prefs.RemoveAllAccountPrefsExcept({primary_account_.GetGaiaId(),
                                            third_account_.GetGaiaId(),
                                            fourth_account_.GetGaiaId()});
  EXPECT_EQ(signin_prefs.GetAccountSwitchingPromoShownCount(
                primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
            0);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingPromoShownCount(
                primary_account_.GetGaiaId(), third_account_.GetGaiaId()),
            1);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingPromoShownCount(
                third_account_.GetGaiaId(), fourth_account_.GetGaiaId()),
            1);
}

TEST_F(AccountSwitchingManagerTest, GlobalExplicitDismissalCooldown) {
  ShowAndResolvePromo(AccountSwitchingPromoResult::kDeclined);

  // Blocked globally for 28 days across all candidates.
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  ExpectStartupShouldShowResult(
      AccountSwitchingPromoShouldShowResult::kGlobalExplicitDismissalCooldown);
  SetCandidate(third_account_.GetGaiaId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());

  // Just before 28 days: still blocked.
  task_environment_.AdvanceClock(
      AccountSwitchingManager::kGlobalExplicitDismissalCooldown -
      base::Seconds(1));
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  SetCandidate(secondary_account_.GetGaiaId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());

  // At 28 days: eligible again (pair dismissal count is only 1 < 2).
  task_environment_.AdvanceClock(base::Seconds(1));
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
  SetCandidate(third_account_.GetGaiaId());
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
}

TEST_F(AccountSwitchingManagerTest, PairExplicitDismissalCapOfTwo) {
  base::HistogramTester histogram_tester;
  // First dismissal of `(A, B)`.
  ShowAndResolvePromo(AccountSwitchingPromoResult::kDeclined);
  task_environment_.AdvanceClock(
      AccountSwitchingManager::kGlobalExplicitDismissalCooldown);
  EXPECT_TRUE(manager_->CanShowPromoForTesting());

  // Second dismissal in the opposite direction `(B, A)` hits the shared
  // per-pair cap of 2 for `{A, B}`.
  SwitchPrimaryAccountInProfile(secondary_account_);
  SetCandidate(primary_account_.GetGaiaId());
  ASSERT_TRUE(manager_->CanShowPromoForTesting());
  ShowAndResolvePromo(AccountSwitchingPromoResult::kDeclined);
  task_environment_.AdvanceClock(
      AccountSwitchingManager::kGlobalExplicitDismissalCooldown);

  // `{A, B}` stays permanently blocked in both directions even after 365 days.
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  ExpectStartupShouldShowResult(
      AccountSwitchingPromoShouldShowResult::kPairExplicitDismissalCapReached);
  SwitchPrimaryAccountInProfile(primary_account_);
  SetCandidate(secondary_account_.GetGaiaId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());

  task_environment_.AdvanceClock(base::Days(365));
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  SwitchPrimaryAccountInProfile(secondary_account_);
  SetCandidate(primary_account_.GetGaiaId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());

  // Unrelated pairs remain eligible.
  SetCandidate(third_account_.GetGaiaId());
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
  SwitchPrimaryAccountInProfile(primary_account_);
  EXPECT_TRUE(manager_->CanShowPromoForTesting());

  histogram_tester.ExpectUniqueSample("Signin.AccountSwitchingPromo.Result",
                                      AccountSwitchingPromoResult::kDeclined,
                                      2);
  EXPECT_THAT(histogram_tester.GetAllSamples(
                  "Signin.AccountSwitchingPromo.DeclinedAtShownCount"),
              testing::ElementsAre(base::Bucket(1, 1), base::Bucket(2, 1)));
}

TEST_F(AccountSwitchingManagerTest, SymmetricPairSuppression) {
  // Suppressing `{A, B}` blocks switching prompts in both directions while
  // both accounts remain in the profile.
  SigninPrefs(*profile_->GetPrefs())
      .SetAccountSwitchingPromoSuppressedBySwitch(
          secondary_account_.GetGaiaId(), primary_account_.GetGaiaId());

  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  ExpectStartupShouldShowResult(
      AccountSwitchingPromoShouldShowResult::kPairSuppressedBySwitch);
  SwitchPrimaryAccountInProfile(secondary_account_);
  SetCandidate(primary_account_.GetGaiaId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());

  // Other pairs remain eligible.
  SetCandidate(third_account_.GetGaiaId());
  EXPECT_TRUE(manager_->CanShowPromoForTesting());

  // Suppression persists indefinitely while both accounts remain.
  task_environment_.AdvanceClock(base::Days(365));
  SetCandidate(primary_account_.GetGaiaId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  SwitchPrimaryAccountInProfile(primary_account_);
  SetCandidate(secondary_account_.GetGaiaId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
}

TEST_F(AccountSwitchingManagerTest,
       ActivePromoAndSwitchBlockOverlapAndSuppressOnCompletion) {
  base::test::ScopedFeatureList arm_features;
  InitNewProfileArm(arm_features);

  ASSERT_TRUE(manager_->CanShowPromoForTesting());
  ASSERT_TRUE(TriggerPromo());
  EXPECT_TRUE(manager_->IsPromoActiveForTesting());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  EXPECT_FALSE(TriggerPromo());

  ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
  EXPECT_FALSE(manager_->IsPromoActiveForTesting());
  EXPECT_TRUE(manager_->IsSwitchInProgressForTesting());

  // While switching is in progress, promos are blocked across all candidates.
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  EXPECT_FALSE(TriggerPromo());
  SetCandidate(third_account_.GetGaiaId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  EXPECT_FALSE(TriggerPromo());

  manager_->CompleteSwitchForTesting(/*success=*/true);
  EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());

  // Once finished, `{A, B}` is suppressed in both directions and other pairs
  // wait out the 7-day post-switch cooldown.
  SetCandidate(secondary_account_.GetGaiaId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  SwitchPrimaryAccountInProfile(secondary_account_);
  SetCandidate(primary_account_.GetGaiaId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());

  SwitchPrimaryAccountInProfile(primary_account_);
  SetCandidate(third_account_.GetGaiaId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  task_environment_.AdvanceClock(AccountSwitchingManager::kPostSwitchCooldown);
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
  ShowAcceptAndCompleteSwitch(/*success=*/true);
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
}

TEST_F(AccountSwitchingManagerTest,
       SuccessfulSwitchSuppressesPairBidirectionally) {
  base::test::ScopedFeatureList arm_features;
  InitNewProfileArm(arm_features);

  const SigninPrefs signin_prefs(*profile_->GetPrefs());
  ASSERT_FALSE(signin_prefs.IsAccountSwitchingPromoSuppressedBySwitch(
      primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));

  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(manager_->IsSwitchInProgressForTesting());

  // Suppression is not recorded until the switch actually finishes
  // successfully.
  EXPECT_FALSE(signin_prefs.IsAccountSwitchingPromoSuppressedBySwitch(
      primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));

  manager_->CompleteSwitchForTesting(/*success=*/true);
  EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());

  EXPECT_TRUE(signin_prefs.IsAccountSwitchingPromoSuppressedBySwitch(
      primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));
  EXPECT_TRUE(signin_prefs.IsAccountSwitchingPromoSuppressedBySwitch(
      secondary_account_.GetGaiaId(), primary_account_.GetGaiaId()));
  EXPECT_FALSE(signin_prefs.IsAccountSwitchingPromoSuppressedBySwitch(
      primary_account_.GetGaiaId(), third_account_.GetGaiaId()));

  // Suppression persists indefinitely across the 28-day window and beyond.
  task_environment_.AdvanceClock(base::Days(365));
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  SwitchPrimaryAccountInProfile(secondary_account_);
  SetCandidate(primary_account_.GetGaiaId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
}

TEST_F(AccountSwitchingManagerTest, AbortedSwitchDoesNotSuppressPair) {
  base::test::ScopedFeatureList arm_features;
  InitNewProfileArm(arm_features);

  const SigninPrefs signin_prefs(*profile_->GetPrefs());

  ShowAcceptAndCompleteSwitch(/*success=*/false);

  EXPECT_FALSE(signin_prefs.IsAccountSwitchingPromoSuppressedBySwitch(
      primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
  SetCandidate(third_account_.GetGaiaId());
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
}

TEST_F(AccountSwitchingManagerTest,
       PrefObserverStartingNextSwitchOnCompletionIsSafe) {
  base::test::ScopedFeatureList skip_cooldown_features;
  InitNewProfileArm(skip_cooldown_features, /*skip_cooldown=*/true);

  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(manager_->IsSwitchInProgressForTesting());

  // Register after showing the first promo so recording its per-pair shown
  // count in `SigninPrefs` does not trigger the completion observer early.
  bool started_second_switch = false;
  PrefChangeRegistrar registrar;
  registrar.Init(profile_->GetPrefs());
  SigninPrefs::ObserveSigninPrefsChanges(
      registrar, base::BindLambdaForTesting([&]() {
        if (!started_second_switch) {
          started_second_switch = true;
          SetCandidate(third_account_.GetGaiaId());
          ASSERT_TRUE(TriggerPromo());
          ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
        }
      }));

  // Completing the first switch notifies the pref observer synchronously when
  // recording pair suppression. Starting a follow-up promo/switch in that
  // observer must not be cleared or corrupted by the first completion.
  manager_->CompleteSwitchForTesting(/*success=*/true);
  EXPECT_TRUE(started_second_switch);
  EXPECT_TRUE(manager_->IsSwitchInProgressForTesting());

  manager_->CompleteSwitchForTesting(/*success=*/true);
  EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());
  EXPECT_TRUE(
      SigninPrefs(*profile_->GetPrefs())
          .IsAccountSwitchingPromoSuppressedBySwitch(
              primary_account_.GetGaiaId(), third_account_.GetGaiaId()));
}

TEST_F(AccountSwitchingManagerTest,
       ShutdownAndDestructionSafeAcrossActivePromoOrSwitch) {
  base::test::ScopedFeatureList arm_features;
  InitNewProfileArm(arm_features);

  // Verify `Shutdown()` closes an active promo bubble and drops any late
  // callback without recording ignores, dismissals, or suppression.
  EnsureTestBrowser();
  {
    base::HistogramTester histogram_tester;
    const int initial_close_count = promo_close_handle_count_;
    auto standalone_manager = CreateStandaloneManager();
    ASSERT_TRUE(TriggerPromo(standalone_manager.get()));
    ASSERT_TRUE(standalone_manager->IsPromoActiveForTesting());
    auto late_callback = std::move(last_promo_result_callback_);
    ASSERT_TRUE(late_callback);
    standalone_manager->Shutdown();
    EXPECT_EQ(promo_close_handle_count_, initial_close_count + 1);
    EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());
    std::move(late_callback).Run(AccountSwitchingPromoResult::kDeclined);
    EXPECT_TRUE(manager_->CanShowPromoForTesting());
    histogram_tester.ExpectUniqueSample("Signin.AccountSwitchingPromo.Result",
                                        AccountSwitchingPromoResult::kIgnored,
                                        1);
    EXPECT_EQ(
        SigninPrefs(*profile_->GetPrefs())
            .GetAccountSwitchingPromoIgnoreCount(
                primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
        0);
    EXPECT_EQ(profile_->GetPrefs()
                  ->GetDict(prefs::kAccountSwitchingPromoState)
                  .Find("last_ignored_time"),
              nullptr);
  }

  // Verify `Shutdown()` cancels an in-progress switch without suppressing the
  // pair.
  {
    auto standalone_manager = CreateStandaloneManager();
    standalone_manager->SetNewProfileCreationCallbackForTesting(
        base::DoNothing());
    ASSERT_TRUE(TriggerPromo(standalone_manager.get()));
    ASSERT_TRUE(standalone_manager->IsPromoActiveForTesting());
    ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
    ASSERT_TRUE(standalone_manager->IsSwitchInProgressForTesting());
    standalone_manager->Shutdown();
    EXPECT_FALSE(standalone_manager->IsSwitchInProgressForTesting());
    EXPECT_FALSE(
        SigninPrefs(*profile_->GetPrefs())
            .IsAccountSwitchingPromoSuppressedBySwitch(
                primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));
  }

  // Verify destroying the manager directly while a switch is active also leaves
  // the pair unsuppressed.
  {
    auto standalone_manager = CreateStandaloneManager();
    standalone_manager->SetNewProfileCreationCallbackForTesting(
        base::DoNothing());
    ASSERT_TRUE(TriggerPromo(standalone_manager.get()));
    ASSERT_TRUE(standalone_manager->IsPromoActiveForTesting());
    ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
    ASSERT_TRUE(standalone_manager->IsSwitchInProgressForTesting());
    standalone_manager.reset();
    EXPECT_FALSE(
        SigninPrefs(*profile_->GetPrefs())
            .IsAccountSwitchingPromoSuppressedBySwitch(
                primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));
  }

  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(manager_->IsSwitchInProgressForTesting());

  default_test_browser_.reset();
  manager_ = nullptr;
  sync_service_ = nullptr;
  preview_service_ = nullptr;
  identity_test_env_adaptor_.reset();
  profile_ = nullptr;
  profile_manager_.DeleteTestingProfile("Profile 1");
}

TEST_F(AccountSwitchingManagerTest,
       AcceptingOpenPromoRevalidatesEligibilityForShownPair) {
  // Open promo for `(primary_account_, secondary_account_)` in default Arm 1.
  ASSERT_TRUE(TriggerPromo());

  // Promo throttling/cooldown updates while the promo is open do not block
  // `kAccepted` for the valid pair.
  {
    ScopedDictPrefUpdate update(profile_->GetPrefs(),
                                prefs::kAccountSwitchingPromoState);
    update->Set("last_ignored_time", base::TimeToValue(base::Time::Now()));
  }
  ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
  EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());
  EXPECT_EQ(identity_test_env()->identity_manager()->GetPrimaryAccountId(
                ConsentLevel::kSignin),
            secondary_account_.GetAccountId());

  const SigninPrefs signin_prefs(*profile_->GetPrefs());
  EXPECT_TRUE(signin_prefs.IsAccountSwitchingPromoSuppressedBySwitch(
      primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));

  // Restore `primary_account_` and advance past cooldowns, then verify changing
  // `AccountPreviewDataService` to a different candidate while
  // `(primary_account_, third_account_)` is open rejects `kAccepted` without
  // executing a switch.
  SwitchPrimaryAccountInProfile(primary_account_);
  task_environment_.AdvanceClock(AccountSwitchingManager::kPostSwitchCooldown);
  SetCandidate(third_account_.GetGaiaId());
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(TriggerPromo());
  SetCandidate(fourth_account_.GetGaiaId());
  ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
  EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());
  EXPECT_FALSE(signin_prefs.IsAccountSwitchingPromoSuppressedBySwitch(
      primary_account_.GetGaiaId(), third_account_.GetGaiaId()));
  histogram_tester.ExpectUniqueSample("Signin.AccountSwitchingPromo.Result",
                                      AccountSwitchingPromoResult::kAccepted,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.AcceptedAtShownCount", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.SwitchSucceeded", false, 1);
  SetCandidate(third_account_.GetGaiaId());

  // Target account signed in on another profile while promo is open.
  ASSERT_TRUE(TriggerPromo());
  ProfileAttributesEntry* other_entry = GetProfileEntry(other_profile_);
  ASSERT_NE(other_entry, nullptr);
  other_entry->SetAuthInfo(third_account_.GetGaiaId(), u"third@gmail.com",
                           /*is_consented_primary_account=*/false);
  ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
  EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());
  other_entry->SetAuthInfo(GaiaId(), std::u16string(),
                           /*is_consented_primary_account=*/false);

  // Target persistent refresh token error while promo is open.
  ASSERT_TRUE(TriggerPromo());
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      third_account_.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
  EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      third_account_.GetAccountId(), GoogleServiceAuthError::AuthErrorNone());

  // Target account becoming child while promo is open.
  ASSERT_TRUE(TriggerPromo());
  identity_test_env()->UpdateAccountInfoForAccount(
      AccountInfo::Builder(third_account_)
          .SetIsChildAccount(Tribool::kTrue)
          .Build());
  ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
  EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());
  identity_test_env()->UpdateAccountInfoForAccount(
      AccountInfo::Builder(third_account_)
          .SetIsChildAccount(Tribool::kFalse)
          .Build());

  // Target refresh token removed while promo is open.
  ASSERT_TRUE(TriggerPromo());
  identity_test_env()->RemoveRefreshTokenForAccount(
      third_account_.GetAccountId());
  ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
  EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());
  third_account_ = identity_test_env()->MakeAccountAvailable("third@gmail.com");

  // Target account becoming managed while promo is open.
  ASSERT_TRUE(TriggerPromo());
  identity_test_env()->UpdateAccountInfoForAccount(
      AccountInfo::Builder(third_account_)
          .SetHostedDomain("example.com")
          .Build());
  ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
  EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());

  // Switch candidate to `fourth_account_` for primary-account and pref guards.
  SetCandidate(fourth_account_.GetGaiaId());

  // Primary-account persistent error while promo is open.
  ASSERT_TRUE(TriggerPromo());
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      primary_account_.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
  EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      primary_account_.GetAccountId(), GoogleServiceAuthError::AuthErrorNone());

  // Primary account changed while promo is open.
  ASSERT_TRUE(TriggerPromo());
  SwitchPrimaryAccountInProfile(fourth_account_);
  ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
  EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());
  SwitchPrimaryAccountInProfile(primary_account_);

  // Primary account cleared (signed out) while promo is open.
  ASSERT_TRUE(TriggerPromo());
  identity_test_env()->ClearPrimaryAccount();
  ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
  EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());

  // Restore signed-in state and verify `prefs::kSigninAllowed = false` blocks
  // `kAccepted` while open.
  primary_account_ = identity_test_env()->MakePrimaryAccountAvailable(
      "primary@gmail.com", ConsentLevel::kSignin);
  fourth_account_ =
      identity_test_env()->MakeAccountAvailable("fourth@gmail.com");
  task_environment_.AdvanceClock(
      AccountSwitchingManager::kPrimaryAccountSigninGracePeriod);
  ASSERT_TRUE(TriggerPromo());
  profile_->GetPrefs()->SetBoolean(prefs::kSigninAllowed, false);
  ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
  EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());
}

TEST_F(AccountSwitchingManagerTest,
       ClockRollbackAndNullTimestampsDoNotWedgeCooldowns) {
  {
    ScopedDictPrefUpdate update(profile_->GetPrefs(),
                                prefs::kAccountSwitchingPromoState);
    update->Set("last_ignored_time",
                base::TimeToValue(base::Time::Now() + base::Days(30)));
    update->Set("last_explicit_dismissal_time",
                base::TimeToValue(base::Time::Now() + base::Days(30)));
    update->Set("last_switch_time",
                base::TimeToValue(base::Time::Now() + base::Days(30)));
  }
  EXPECT_TRUE(manager_->CanShowPromoForTesting());

  {
    ScopedDictPrefUpdate update(profile_->GetPrefs(),
                                prefs::kAccountSwitchingPromoState);
    update->Set("last_ignored_time", base::TimeToValue(base::Time()));
    update->Set("last_explicit_dismissal_time",
                base::TimeToValue(base::Time()));
    update->Set("last_switch_time", base::TimeToValue(base::Time()));
  }
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
}

TEST_F(AccountSwitchingManagerTest, DisabledFeatureFlagsBlockPromo) {
  // `kEnableAccountPreviewSwitchingAccount` has no effect if
  // `kEnableAccountPreviewData` is disabled, even with `SkipCooldown`.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{switches::kEnableAccountPreviewSwitchingAccount,
          {{switches::kEnableAccountPreviewSwitchingAccountSkipCooldown.name,
            "true"}}}},
        {switches::kEnableAccountPreviewData});
    EXPECT_FALSE(AccountSwitchingManager::IsFeatureEnabled());

    auto disabled_profile = std::make_unique<TestingProfile>();
    EXPECT_EQ(
        AccountSwitchingManagerFactory::GetForProfile(disabled_profile.get()),
        nullptr);
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        switches::kEnableAccountPreviewSwitchingAccount);
    EXPECT_FALSE(AccountSwitchingManager::IsFeatureEnabled());
    auto disabled_profile = std::make_unique<TestingProfile>();
    EXPECT_EQ(
        AccountSwitchingManagerFactory::GetForProfile(disabled_profile.get()),
        nullptr);
  }
}

TEST_F(AccountSwitchingManagerTest,
       DisabledFeatureClearsPersistedAccountSwitchingTags) {
  const base::Time switch_time = base::Time::Now() - base::Days(3);
  const GaiaId original_gaia_id("original_gaia");
  const GaiaId target_gaia_id("target_gaia");

  auto check_clears_tags =
      [&](const std::vector<base::test::FeatureRef>& enabled_features,
          const std::vector<base::test::FeatureRef>& disabled_features) {
        base::test::ScopedFeatureList feature_list;
        feature_list.InitWithFeatures(enabled_features, disabled_features);

        auto prefs =
            std::make_unique<sync_preferences::TestingPrefServiceSyncable>();
        RegisterUserProfilePrefs(prefs->registry());
        MarkInProfileAccountSwitch(*prefs, original_gaia_id, target_gaia_id,
                                   switch_time);
        {
          SigninPrefs pre_build_prefs(*prefs);
          pre_build_prefs.SetAccountSwitchingPromoSuppressedBySwitch(
              original_gaia_id, target_gaia_id);
          pre_build_prefs.SetAccountSwitchingSwitchBackWindowStartTime(
              original_gaia_id, target_gaia_id, switch_time);
          pre_build_prefs.IncrementAccountSwitchingSwitchBackCount(
              original_gaia_id, target_gaia_id);
          ASSERT_EQ(pre_build_prefs.GetAccountSwitchingTag(target_gaia_id),
                    SigninPrefs::AccountSwitchingTag::kSwitchedTo);
          ASSERT_EQ(pre_build_prefs.FindAccountSwitchedFrom(
                        GaiaIdHash::FromGaiaId(original_gaia_id)),
                    target_gaia_id);
          ASSERT_EQ(
              pre_build_prefs.GetAccountSwitchingSwitchBackWindowStartTime(
                  original_gaia_id, target_gaia_id),
              switch_time);
          ASSERT_EQ(pre_build_prefs.GetAccountSwitchingSwitchBackCount(
                        original_gaia_id, target_gaia_id),
                    1);
        }

        TestingProfile::Builder builder;
        builder.SetPrefService(std::move(prefs));
        std::unique_ptr<TestingProfile> disabled_profile = builder.Build();

        EXPECT_EQ(AccountSwitchingManagerFactory::GetForProfile(
                      disabled_profile.get()),
                  nullptr);
        const SigninPrefs post_build_prefs(*disabled_profile->GetPrefs());
        EXPECT_EQ(post_build_prefs.GetAccountSwitchingTag(target_gaia_id),
                  SigninPrefs::AccountSwitchingTag::kNone);
        EXPECT_EQ(post_build_prefs.GetAccountSwitchingTime(target_gaia_id),
                  std::nullopt);
        EXPECT_EQ(post_build_prefs.FindAccountSwitchedFrom(
                      GaiaIdHash::FromGaiaId(original_gaia_id)),
                  std::nullopt);
        EXPECT_EQ(post_build_prefs.GetAccountSwitchingSwitchBackWindowStartTime(
                      original_gaia_id, target_gaia_id),
                  std::nullopt);
        EXPECT_EQ(post_build_prefs.GetAccountSwitchingSwitchBackCount(
                      original_gaia_id, target_gaia_id),
                  0);
        EXPECT_TRUE(post_build_prefs.IsAccountSwitchingPromoSuppressedBySwitch(
            original_gaia_id, target_gaia_id));
      };

  // Disabling `kEnableAccountPreviewSwitchingAccount` clears persisted tags.
  check_clears_tags({switches::kEnableAccountPreviewData},
                    {switches::kEnableAccountPreviewSwitchingAccount});

  // Disabling `kEnableAccountPreviewData` alone also disables the manager and
  // clears persisted tags.
  check_clears_tags({switches::kEnableAccountPreviewSwitchingAccount},
                    {switches::kEnableAccountPreviewData});
}

TEST_F(AccountSwitchingManagerTest, SwitchBackWindowInactiveByDefault) {
  base::HistogramTester histogram_tester;
  EXPECT_FALSE(manager_->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(manager_->GetSwitchBackTargetAccount(), std::nullopt);
  EXPECT_FALSE(manager_->SwitchBackAccount());
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitching.SwitchBack.Event",
      AccountSwitchingSwitchBackEvent::kSwitchFailed, 1);
  histogram_tester.ExpectTotalCount("Signin.AccountSwitching.SwitchBack.Count",
                                    0);
}

TEST_F(AccountSwitchingManagerTest,
       Arm1SwitchBackWindowActivatesPersistsTogglesAndExpires) {
  const base::Time switch_time = base::Time::Now();

  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);

  // Switch-back window is active and persisted in `SigninPrefs` for 7 days
  // alongside pair switch suppression.
  EXPECT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackWindowStartTime(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
      switch_time);
  EXPECT_TRUE(
      SigninPrefs(*profile_->GetPrefs())
          .IsAccountSwitchingPromoSuppressedBySwitch(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));

  std::optional<AccountInfo> target = manager_->GetSwitchBackTargetAccount();
  ASSERT_TRUE(target.has_value());
  EXPECT_EQ(target->GetGaiaId(), primary_account_.GetGaiaId());

  // Active switch-back window blocks new promos even when `SkipCooldown` is
  // enabled.
  {
    base::test::ScopedFeatureList skip_cooldown_list;
    skip_cooldown_list.InitWithFeaturesAndParameters(
        {{switches::kEnableAccountPreviewData, {}},
         {switches::kEnableAccountPreviewSwitchingAccount,
          {{"AccountPreviewSwitchingAccountDesktopArm", "in_profile_switch"},
           {"SkipCooldown", "true"}}}},
        {});
    SetCandidate(third_account_.GetGaiaId());
    EXPECT_FALSE(manager_->CanShowPromoForTesting());
    EXPECT_FALSE(TriggerPromo());
  }

  // Advance 3 days and toggle B -> A via `SwitchBackAccount()`.
  task_environment_.AdvanceClock(base::Days(3));
  {
    base::HistogramTester histogram_tester;
    base::UserActionTester user_action_tester;
    EXPECT_TRUE(manager_->SwitchBackAccount());

    EXPECT_EQ(identity_test_env()->identity_manager()->GetPrimaryAccountId(
                  ConsentLevel::kSignin),
              primary_account_.GetAccountId());
    histogram_tester.ExpectUniqueSample(
        "Signin.SignoutProfile",
        signin_metrics::ProfileSignout::kSignoutForAccountSwitching, 1);
    histogram_tester.ExpectUniqueSample(
        "Signin.SignIn.Started",
        signin_metrics::AccessPoint::kProfileMenuSwitchAccount, 1);
    histogram_tester.ExpectUniqueSample(
        "Signin.SignIn.Completed",
        signin_metrics::AccessPoint::kProfileMenuSwitchAccount, 1);
    histogram_tester.ExpectUniqueSample(
        "Signin.AccountSwitching.DaysBeforeSwitchBack.ProfileMenu", 3, 1);
    histogram_tester.ExpectUniqueSample(
        "Signin.AccountSwitching.SwitchBack.Event",
        AccountSwitchingSwitchBackEvent::kSwitchSucceeded, 1);
    histogram_tester.ExpectUniqueSample(
        "Signin.AccountSwitching.SwitchBack.Count", 1, 1);
    EXPECT_EQ(SigninPrefs(*profile_->GetPrefs())
                  .GetAccountSwitchingTag(primary_account_.GetGaiaId()),
              SigninPrefs::AccountSwitchingTag::kSwitchedBack);
    EXPECT_EQ(user_action_tester.GetActionCount(
                  "Signin_Signin_FromProfileMenuSwitchAccount"),
              1);
  }

  // Start timestamp is preserved (not reset) after toggling, and target flips
  // to B.
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackWindowStartTime(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
      switch_time);
  target = manager_->GetSwitchBackTargetAccount();
  ASSERT_TRUE(target.has_value());
  EXPECT_EQ(target->GetGaiaId(), secondary_account_.GetGaiaId());

  // Toggle A -> B within the same 7-day window (does not re-emit
  // `DaysBeforeSwitchBack`).
  task_environment_.AdvanceClock(base::Days(3));
  {
    base::HistogramTester histogram_tester;
    EXPECT_TRUE(manager_->SwitchBackAccount());
    histogram_tester.ExpectTotalCount(
        "Signin.AccountSwitching.DaysBeforeSwitchBack.ProfileMenu", 0);
    histogram_tester.ExpectUniqueSample(
        "Signin.AccountSwitching.SwitchBack.Event",
        AccountSwitchingSwitchBackEvent::kSwitchSucceeded, 1);
    histogram_tester.ExpectUniqueSample(
        "Signin.AccountSwitching.SwitchBack.Count", 2, 1);
  }
  EXPECT_EQ(identity_test_env()->identity_manager()->GetPrimaryAccountId(
                ConsentLevel::kSignin),
            secondary_account_.GetAccountId());
  target = manager_->GetSwitchBackTargetAccount();
  ASSERT_TRUE(target.has_value());
  EXPECT_EQ(target->GetGaiaId(), primary_account_.GetGaiaId());

  // Still active just before 7 days.
  task_environment_.AdvanceClock(base::Days(1) - base::Seconds(1));
  EXPECT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());
  EXPECT_TRUE(manager_->GetSwitchBackTargetAccount().has_value());

  // Expires at exactly 7 days and permanently clears the switch-back pref while
  // keeping `SuppressedBySwitch` intact.
  task_environment_.AdvanceClock(base::Seconds(1));
  EXPECT_FALSE(manager_->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(manager_->GetSwitchBackTargetAccount(), std::nullopt);
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackWindowStartTime(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
      std::nullopt);
  EXPECT_TRUE(
      SigninPrefs(*profile_->GetPrefs())
          .IsAccountSwitchingPromoSuppressedBySwitch(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));
}

TEST_F(AccountSwitchingManagerTest, SwitchBackWindowPersistsAcrossRestart) {
  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());

  // Simulate profile restart while refresh tokens are not loaded yet.
  manager_->Shutdown();
  identity_test_env()->ResetToAccountsNotYetLoadedFromDiskState();

  base::HistogramTester histogram_tester;
  auto restarted_manager = CreateStandaloneManager(profile_);
  // Pref must not be cleared prematurely before refresh tokens finish loading,
  // while `GetSwitchBackTargetAccount()` waits until tokens are loaded.
  EXPECT_TRUE(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackWindowStartTime(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId())
          .has_value());
  EXPECT_EQ(restarted_manager->GetSwitchBackTargetAccount(), std::nullopt);

  identity_test_env()->ReloadAccountsFromDisk();
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.ShouldShowResult",
      AccountSwitchingPromoShouldShowResult::kSwitchBackWindowActive, 1);
  EXPECT_TRUE(restarted_manager->IsSwitchBackWindowActiveForTesting());
  std::optional<AccountInfo> target =
      restarted_manager->GetSwitchBackTargetAccount();
  ASSERT_TRUE(target.has_value());
  EXPECT_EQ(target->GetGaiaId(), primary_account_.GetGaiaId());

  restarted_manager->Shutdown();
}

TEST_F(AccountSwitchingManagerTest,
       SwitchBackWindowClearedOnAccountRemovalFromProfile) {
  // Removing secondary (account A) clears the window permanently.
  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());

  identity_test_env()->RemoveRefreshTokenForAccount(
      primary_account_.GetAccountId());
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackWindowStartTime(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
      std::nullopt);
  EXPECT_FALSE(manager_->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(manager_->GetSwitchBackTargetAccount(), std::nullopt);

  // Re-adding account A does not revive the cleared window.
  identity_test_env()->MakeAccountAvailable("primary@gmail.com");
  EXPECT_FALSE(manager_->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(manager_->GetSwitchBackTargetAccount(), std::nullopt);
}

TEST_F(AccountSwitchingManagerTest,
       SwitchBackWindowClearedOnSignoutOrManualPrimaryChange) {
  // 1. User signs out of Chrome.
  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());

  identity_test_env()->ClearPrimaryAccount();
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackWindowStartTime(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
      std::nullopt);
  EXPECT_FALSE(manager_->IsSwitchBackWindowActiveForTesting());
  // Pair switch suppression stays intact across sign-out.
  EXPECT_TRUE(
      SigninPrefs(*profile_->GetPrefs())
          .IsAccountSwitchingPromoSuppressedBySwitch(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));

  // 2. Primary account manually switched to a third account C.
  primary_account_ = identity_test_env()->MakePrimaryAccountAvailable(
      "primary@gmail.com", ConsentLevel::kSignin);
  secondary_account_ =
      identity_test_env()->MakeAccountAvailable("secondary@gmail.com");
  third_account_ = identity_test_env()->MakeAccountAvailable("third@gmail.com");
  SetCandidate(third_account_.GetGaiaId());
  task_environment_.AdvanceClock(
      AccountSwitchingManager::kPrimaryAccountSigninGracePeriod);
  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());

  SwitchPrimaryAccountInProfile(secondary_account_);
  EXPECT_EQ(SigninPrefs(*profile_->GetPrefs())
                .GetAccountSwitchingSwitchBackWindowStartTime(
                    primary_account_.GetGaiaId(), third_account_.GetGaiaId()),
            std::nullopt);
  EXPECT_EQ(manager_->GetSwitchBackTargetAccount(), std::nullopt);
}

TEST_F(AccountSwitchingManagerTest,
       SwitchBackWindowClearedWhenAccountSignedInOnOtherProfile) {
  ProfileAttributesEntry* other_entry = GetProfileEntry(other_profile_);
  ASSERT_NE(other_entry, nullptr);

  // Test for account A (switched-from account).
  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());

  // Omitted ephemeral profiles are ignored until finalized.
  other_entry->SetIsEphemeral(true);
  other_entry->SetIsOmitted(true);
  other_entry->SetAuthInfo(primary_account_.GetGaiaId(), u"primary@gmail.com",
                           /*is_consented_primary_account=*/false);
  EXPECT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());
  EXPECT_TRUE(manager_->GetSwitchBackTargetAccount().has_value());

  other_entry->SetIsOmitted(false);
  other_entry->SetIsEphemeral(false);
  // Even before `GetSwitchBackTargetAccount()` clears the pref, the on-demand
  // check treats the window as inactive so new promos are not blocked.
  EXPECT_FALSE(manager_->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(manager_->GetSwitchBackTargetAccount(), std::nullopt);
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackWindowStartTime(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
      std::nullopt);

  // Signing the other profile out does not restore the cleared window.
  other_entry->SetAuthInfo(GaiaId(), u"",
                           /*is_consented_primary_account=*/false);
  EXPECT_FALSE(manager_->IsSwitchBackWindowActiveForTesting());

  // Test for account B (current primary account).
  SwitchPrimaryAccountInProfile(primary_account_);
  SetCandidate(third_account_.GetGaiaId());
  task_environment_.AdvanceClock(
      AccountSwitchingManager::kPrimaryAccountSigninGracePeriod);
  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());

  other_entry->SetAuthInfo(third_account_.GetGaiaId(), u"third@gmail.com",
                           /*is_consented_primary_account=*/false);
  EXPECT_FALSE(manager_->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(manager_->GetSwitchBackTargetAccount(), std::nullopt);
  EXPECT_EQ(SigninPrefs(*profile_->GetPrefs())
                .GetAccountSwitchingSwitchBackWindowStartTime(
                    primary_account_.GetGaiaId(), third_account_.GetGaiaId()),
            std::nullopt);
}

TEST_F(AccountSwitchingManagerTest,
       SwitchBackWindowHiddenOnAuthErrorAndClearedOnClockJumpOrMalformed) {
  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(manager_->GetSwitchBackTargetAccount().has_value());

  // Persistent auth error on the target account hides the button without
  // deleting the window.
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      primary_account_.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  EXPECT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(manager_->GetSwitchBackTargetAccount(), std::nullopt);
  EXPECT_FALSE(manager_->SwitchBackAccount());

  // Recovering from the error restores the row within the 7-day window.
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      primary_account_.GetAccountId(), GoogleServiceAuthError::AuthErrorNone());
  EXPECT_TRUE(manager_->GetSwitchBackTargetAccount().has_value());

  // Sign-in pending state on the current primary account hides the button
  // without deleting the window, and resolving it restores the option.
  identity_test_env()->SetInvalidRefreshTokenForPrimaryAccount();
  ASSERT_TRUE(
      signin_util::IsSigninPending(identity_test_env()->identity_manager()));
  EXPECT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(manager_->GetSwitchBackTargetAccount(), std::nullopt);
  EXPECT_FALSE(manager_->SwitchBackAccount());

  identity_test_env()->SetRefreshTokenForPrimaryAccount();
  ASSERT_FALSE(
      signin_util::IsSigninPending(identity_test_env()->identity_manager()));
  EXPECT_TRUE(manager_->GetSwitchBackTargetAccount().has_value());

  // Arm 2 hides the Arm 1 switch-back target without clearing the pref.
  {
    base::test::ScopedFeatureList arm2_list;
    InitNewProfileArm(arm2_list);
    EXPECT_EQ(manager_->GetSwitchBackTargetAccount(), std::nullopt);
  }

  // Signing out while in sign-in pending permanently clears the window.
  identity_test_env()->SetInvalidRefreshTokenForPrimaryAccount();
  ASSERT_TRUE(
      signin_util::IsSigninPending(identity_test_env()->identity_manager()));
  EXPECT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());
  identity_test_env()->ClearPrimaryAccount();
  EXPECT_FALSE(manager_->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(manager_->GetSwitchBackTargetAccount(), std::nullopt);
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackWindowStartTime(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
      std::nullopt);

  // A start timestamp in the future (e.g. after a backward wall-clock jump) is
  // treated as invalid/inactive and cleared on validation so promos and the
  // Profile Menu row do not wedge past 7 days.
  primary_account_ =
      identity_test_env()->MakeAccountAvailable("primary@gmail.com");
  secondary_account_ = identity_test_env()->MakePrimaryAccountAvailable(
      "secondary@gmail.com", ConsentLevel::kSignin);
  third_account_ = identity_test_env()->MakeAccountAvailable("third@gmail.com");
  SigninPrefs(*profile_->GetPrefs())
      .SetAccountSwitchingSwitchBackWindowStartTime(
          primary_account_.GetGaiaId(), secondary_account_.GetGaiaId(),
          base::Time::Now() + base::Seconds(1));
  EXPECT_FALSE(manager_->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(manager_->GetSwitchBackTargetAccount(), std::nullopt);
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackWindowStartTime(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
      std::nullopt);

  // Duplicate switch-back windows on disk fail closed and are cleared on
  // validation.
  const base::Time now = base::Time::Now();
  SigninPrefs(*profile_->GetPrefs())
      .SetAccountSwitchingSwitchBackWindowStartTime(
          primary_account_.GetGaiaId(), secondary_account_.GetGaiaId(), now);
  SigninPrefs(*profile_->GetPrefs())
      .SetAccountSwitchingSwitchBackWindowStartTime(
          secondary_account_.GetGaiaId(), third_account_.GetGaiaId(), now);
  EXPECT_FALSE(manager_->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(manager_->GetSwitchBackTargetAccount(), std::nullopt);
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackWindowStartTime(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
      std::nullopt);
  EXPECT_EQ(SigninPrefs(*profile_->GetPrefs())
                .GetAccountSwitchingSwitchBackWindowStartTime(
                    secondary_account_.GetGaiaId(), third_account_.GetGaiaId()),
            std::nullopt);

  // Malformed switch-back entry in `signin.multiple_accounts_metadata_list` is
  // cleared on validation without disturbing other valid entries.
  {
    ScopedListPrefUpdate update(profile_->GetPrefs(),
                                "signin.multiple_accounts_metadata_list");
    base::DictValue malformed;
    base::ListValue ids;
    ids.Append(primary_account_.GetGaiaId().ToString());
    ids.Append(secondary_account_.GetGaiaId().ToString());
    malformed.Set("gaia_ids", std::move(ids));
    base::DictValue prefs_dict;
    prefs_dict.Set("AccountSwitchingSwitchBackWindowStartTime",
                   "not_a_timestamp");
    malformed.Set("prefs", std::move(prefs_dict));
    update->Append(std::move(malformed));
  }
  EXPECT_FALSE(manager_->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(manager_->GetSwitchBackTargetAccount(), std::nullopt);
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackWindowStartTime(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
      std::nullopt);
  EXPECT_TRUE(
      SigninPrefs(*profile_->GetPrefs())
          .IsAccountSwitchingPromoSuppressedBySwitch(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));
}

TEST_F(AccountSwitchingManagerTest,
       SwitchBackWindowNotActivatedOnFailureOrArm2) {
  {
    ASSERT_TRUE(TriggerPromo());
    signin_util::ScopedForceSigninSetterForTesting force_signin(true);
    ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
    EXPECT_FALSE(manager_->IsSwitchBackWindowActiveForTesting());
  }

  base::test::ScopedFeatureList arm2_list;
  InitNewProfileArm(arm2_list);
  manager_->SetNewProfileCreationCallbackForTesting(base::DoNothing());
  ShowAcceptAndCompleteSwitch(/*success=*/true);
  EXPECT_FALSE(manager_->IsSwitchBackWindowActiveForTesting());
}

TEST_F(AccountSwitchingManagerTest,
       SwitchBackUnlimitedByDefaultAndNegativeValuesStillCount) {
  ASSERT_EQ(switches::kAccountPreviewSwitchingAccountMaxSwitchBackCount.Get(),
            -1);

  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());

  for (int i = 1; i <= 6; ++i) {
    EXPECT_TRUE(manager_->SwitchBackAccount());
    EXPECT_EQ(
        SigninPrefs(*profile_->GetPrefs())
            .GetAccountSwitchingSwitchBackCount(primary_account_.GetGaiaId(),
                                                secondary_account_.GetGaiaId()),
        i);
    EXPECT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());
  }

  // Count persists across restarts and any negative value remains unlimited
  // while continuing to record the count in `SigninPrefs`.
  manager_->Shutdown();
  identity_test_env()->ResetToAccountsNotYetLoadedFromDiskState();
  std::unique_ptr<AccountSwitchingManager> restarted_manager =
      CreateStandaloneManager(profile_);
  identity_test_env()->ReloadAccountsFromDisk();
  ASSERT_TRUE(restarted_manager->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackCount(primary_account_.GetGaiaId(),
                                              secondary_account_.GetGaiaId()),
      6);

  {
    base::test::ScopedFeatureList negative_cap_list;
    negative_cap_list.InitWithFeaturesAndParameters(
        {{switches::kEnableAccountPreviewData, {}},
         {switches::kEnableAccountPreviewSwitchingAccount,
          {{switches::kAccountPreviewSwitchingAccountDesktopArm.name,
            "in_profile_switch"},
           {switches::kAccountPreviewSwitchingAccountMaxSwitchBackCount.name,
            "-5"}}}},
        {});
    for (int i = 7; i <= 12; ++i) {
      EXPECT_TRUE(restarted_manager->SwitchBackAccount());
      EXPECT_EQ(
          SigninPrefs(*profile_->GetPrefs())
              .GetAccountSwitchingSwitchBackCount(
                  primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
          i);
      EXPECT_TRUE(restarted_manager->IsSwitchBackWindowActiveForTesting());
      EXPECT_TRUE(restarted_manager->GetSwitchBackTargetAccount().has_value());
    }
  }

  // Setting a positive cap later respects the already-recorded count (12 >= 10)
  // and permanently clears the switch-back window.
  {
    base::test::ScopedFeatureList limited_list;
    limited_list.InitWithFeaturesAndParameters(
        {{switches::kEnableAccountPreviewData, {}},
         {switches::kEnableAccountPreviewSwitchingAccount,
          {{switches::kAccountPreviewSwitchingAccountDesktopArm.name,
            "in_profile_switch"},
           {switches::kAccountPreviewSwitchingAccountMaxSwitchBackCount.name,
            "10"}}}},
        {});
    EXPECT_FALSE(restarted_manager->IsSwitchBackWindowActiveForTesting());
    EXPECT_EQ(restarted_manager->GetSwitchBackTargetAccount(), std::nullopt);
    EXPECT_EQ(
        SigninPrefs(*profile_->GetPrefs())
            .GetAccountSwitchingSwitchBackWindowStartTime(
                primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
        std::nullopt);
    EXPECT_EQ(
        SigninPrefs(*profile_->GetPrefs())
            .GetAccountSwitchingSwitchBackCount(primary_account_.GetGaiaId(),
                                                secondary_account_.GetGaiaId()),
        0);
  }

  restarted_manager->Shutdown();
}

TEST_F(AccountSwitchingManagerTest,
       SwitchBackPositiveMaxCountEnforcedAndPersistsAcrossRestart) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{switches::kEnableAccountPreviewData, {}},
       {switches::kEnableAccountPreviewSwitchingAccount,
        {{switches::kAccountPreviewSwitchingAccountDesktopArm.name,
          "in_profile_switch"},
         {switches::kAccountPreviewSwitchingAccountMaxSwitchBackCount.name,
          "5"}}}},
      {});
  ASSERT_EQ(switches::kAccountPreviewSwitchingAccountMaxSwitchBackCount.Get(),
            5);

  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());

  // Perform the first 2 toggles before restarting the manager.
  for (int i = 1; i <= 2; ++i) {
    EXPECT_TRUE(manager_->SwitchBackAccount());
    const CoreAccountId expected_primary =
        (i % 2 == 1) ? primary_account_.GetAccountId()
                     : secondary_account_.GetAccountId();
    EXPECT_EQ(identity_test_env()->identity_manager()->GetPrimaryAccountId(
                  ConsentLevel::kSignin),
              expected_primary);
    EXPECT_EQ(
        SigninPrefs(*profile_->GetPrefs())
            .GetAccountSwitchingSwitchBackCount(primary_account_.GetGaiaId(),
                                                secondary_account_.GetGaiaId()),
        i);
    EXPECT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());
  }

  // Simulate profile restart and verify the persisted count carries over.
  manager_->Shutdown();
  identity_test_env()->ResetToAccountsNotYetLoadedFromDiskState();
  std::unique_ptr<AccountSwitchingManager> restarted_manager =
      CreateStandaloneManager(profile_);
  identity_test_env()->ReloadAccountsFromDisk();
  ASSERT_TRUE(restarted_manager->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackCount(primary_account_.GetGaiaId(),
                                              secondary_account_.GetGaiaId()),
      2);

  // Perform toggles 3..4: window stays active until the 5th switch-back.
  for (int i = 3; i <= 4; ++i) {
    EXPECT_TRUE(restarted_manager->SwitchBackAccount());
    EXPECT_EQ(
        SigninPrefs(*profile_->GetPrefs())
            .GetAccountSwitchingSwitchBackCount(primary_account_.GetGaiaId(),
                                                secondary_account_.GetGaiaId()),
        i);
    EXPECT_TRUE(restarted_manager->IsSwitchBackWindowActiveForTesting());
    EXPECT_TRUE(restarted_manager->GetSwitchBackTargetAccount().has_value());
  }

  // The 5th switch-back succeeds and permanently clears the window while
  // keeping `SuppressedBySwitch` intact.
  EXPECT_TRUE(restarted_manager->SwitchBackAccount());
  EXPECT_EQ(identity_test_env()->identity_manager()->GetPrimaryAccountId(
                ConsentLevel::kSignin),
            primary_account_.GetAccountId());
  EXPECT_FALSE(restarted_manager->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(restarted_manager->GetSwitchBackTargetAccount(), std::nullopt);
  EXPECT_FALSE(restarted_manager->SwitchBackAccount());
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackWindowStartTime(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
      std::nullopt);
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackCount(primary_account_.GetGaiaId(),
                                              secondary_account_.GetGaiaId()),
      0);
  EXPECT_TRUE(
      SigninPrefs(*profile_->GetPrefs())
          .IsAccountSwitchingPromoSuppressedBySwitch(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));

  restarted_manager->Shutdown();
}

TEST_F(AccountSwitchingManagerTest,
       SwitchBackMaxCountOneAllowsOnlySingleSwitchBack) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{switches::kEnableAccountPreviewData, {}},
       {switches::kEnableAccountPreviewSwitchingAccount,
        {{switches::kAccountPreviewSwitchingAccountDesktopArm.name,
          "in_profile_switch"},
         {switches::kAccountPreviewSwitchingAccountMaxSwitchBackCount.name,
          "1"}}}},
      {});

  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());
  std::optional<AccountInfo> target = manager_->GetSwitchBackTargetAccount();
  ASSERT_TRUE(target.has_value());
  EXPECT_EQ(target->GetGaiaId(), primary_account_.GetGaiaId());

  // The single allowed switch-back returns to the original account, records
  // switch-back metrics/tag, and permanently clears the switch-back window.
  task_environment_.AdvanceClock(base::Days(2));
  {
    base::HistogramTester histogram_tester;
    EXPECT_TRUE(manager_->SwitchBackAccount());
    histogram_tester.ExpectUniqueSample(
        "Signin.AccountSwitching.DaysBeforeSwitchBack.ProfileMenu", 2, 1);
    histogram_tester.ExpectUniqueSample(
        "Signin.AccountSwitching.SwitchBack.Event",
        AccountSwitchingSwitchBackEvent::kSwitchSucceeded, 1);
    histogram_tester.ExpectUniqueSample(
        "Signin.AccountSwitching.SwitchBack.Count", 1, 1);
  }
  EXPECT_EQ(identity_test_env()->identity_manager()->GetPrimaryAccountId(
                ConsentLevel::kSignin),
            primary_account_.GetAccountId());
  EXPECT_EQ(SigninPrefs(*profile_->GetPrefs())
                .GetAccountSwitchingTag(primary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kSwitchedBack);
  EXPECT_FALSE(manager_->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(manager_->GetSwitchBackTargetAccount(), std::nullopt);
  EXPECT_FALSE(manager_->SwitchBackAccount());
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackWindowStartTime(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
      std::nullopt);
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackCount(primary_account_.GetGaiaId(),
                                              secondary_account_.GetGaiaId()),
      0);
  EXPECT_TRUE(
      SigninPrefs(*profile_->GetPrefs())
          .IsAccountSwitchingPromoSuppressedBySwitch(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));

  // Stays cleared after a restart.
  manager_->Shutdown();
  std::unique_ptr<AccountSwitchingManager> restarted_manager =
      CreateStandaloneManager(profile_);
  EXPECT_FALSE(restarted_manager->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(restarted_manager->GetSwitchBackTargetAccount(), std::nullopt);
  restarted_manager->Shutdown();
}

TEST_F(AccountSwitchingManagerTest, SwitchBackMaxCountZeroDisablesSwitchBack) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{switches::kEnableAccountPreviewData, {}},
       {switches::kEnableAccountPreviewSwitchingAccount,
        {{switches::kAccountPreviewSwitchingAccountDesktopArm.name,
          "in_profile_switch"},
         {switches::kAccountPreviewSwitchingAccountMaxSwitchBackCount.name,
          "0"}}}},
      {});

  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);

  EXPECT_EQ(identity_test_env()->identity_manager()->GetPrimaryAccountId(
                ConsentLevel::kSignin),
            secondary_account_.GetAccountId());
  EXPECT_FALSE(manager_->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(manager_->GetSwitchBackTargetAccount(), std::nullopt);
  EXPECT_FALSE(manager_->SwitchBackAccount());
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackWindowStartTime(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
      std::nullopt);
  EXPECT_TRUE(
      SigninPrefs(*profile_->GetPrefs())
          .IsAccountSwitchingPromoSuppressedBySwitch(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));
}

TEST_F(AccountSwitchingManagerTest,
       SwitchBackWindowClearedWhenLimitLoweredBelowRecordedCount) {
  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(manager_->SwitchBackAccount());
  ASSERT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackCount(primary_account_.GetGaiaId(),
                                              secondary_account_.GetGaiaId()),
      1);

  base::test::ScopedFeatureList lowered_cap_list;
  lowered_cap_list.InitWithFeaturesAndParameters(
      {{switches::kEnableAccountPreviewData, {}},
       {switches::kEnableAccountPreviewSwitchingAccount,
        {{switches::kAccountPreviewSwitchingAccountDesktopArm.name,
          "in_profile_switch"},
         {switches::kAccountPreviewSwitchingAccountMaxSwitchBackCount.name,
          "1"}}}},
      {});
  EXPECT_FALSE(manager_->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(manager_->GetSwitchBackTargetAccount(), std::nullopt);
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackWindowStartTime(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
      std::nullopt);
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackCount(primary_account_.GetGaiaId(),
                                              secondary_account_.GetGaiaId()),
      0);
}

TEST_F(AccountSwitchingManagerTest,
       SwitchBackFailureDoesNotIncrementSwitchBackCount) {
  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());

  {
    base::HistogramTester histogram_tester;
    signin_util::ScopedForceSigninSetterForTesting force_signin(true);
    EXPECT_FALSE(manager_->SwitchBackAccount());
    histogram_tester.ExpectUniqueSample(
        "Signin.AccountSwitching.SwitchBack.Event",
        AccountSwitchingSwitchBackEvent::kSwitchFailed, 1);
    histogram_tester.ExpectTotalCount(
        "Signin.AccountSwitching.SwitchBack.Count", 0);
  }
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackCount(primary_account_.GetGaiaId(),
                                              secondary_account_.GetGaiaId()),
      0);
  EXPECT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());
}

TEST_F(AccountSwitchingManagerTest,
       SwitchBackWindowClearedWhenLimitLoweredToZero) {
  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());

  base::test::ScopedFeatureList zero_cap_list;
  zero_cap_list.InitWithFeaturesAndParameters(
      {{switches::kEnableAccountPreviewData, {}},
       {switches::kEnableAccountPreviewSwitchingAccount,
        {{switches::kAccountPreviewSwitchingAccountDesktopArm.name,
          "in_profile_switch"},
         {switches::kAccountPreviewSwitchingAccountMaxSwitchBackCount.name,
          "0"}}}},
      {});
  EXPECT_FALSE(manager_->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(manager_->GetSwitchBackTargetAccount(), std::nullopt);
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackWindowStartTime(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
      std::nullopt);
}

TEST_F(AccountSwitchingManagerTest,
       SwitchBackCorruptedNegativeCountClearsWindow) {
  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());

  {
    ScopedListPrefUpdate update(profile_->GetPrefs(),
                                "signin.multiple_accounts_metadata_list");
    for (base::Value& entry : *update) {
      base::DictValue* prefs_dict = entry.GetDict().FindDict("prefs");
      if (prefs_dict &&
          prefs_dict->contains("AccountSwitchingSwitchBackWindowStartTime")) {
        prefs_dict->Set("AccountSwitchingSwitchBackCount", -1);
      }
    }
  }
  EXPECT_FALSE(manager_->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(manager_->GetSwitchBackTargetAccount(), std::nullopt);
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackWindowStartTime(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()),
      std::nullopt);
  EXPECT_EQ(
      SigninPrefs(*profile_->GetPrefs())
          .GetAccountSwitchingSwitchBackCount(primary_account_.GetGaiaId(),
                                              secondary_account_.GetGaiaId()),
      0);
  EXPECT_TRUE(
      SigninPrefs(*profile_->GetPrefs())
          .IsAccountSwitchingPromoSuppressedBySwitch(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));
}

TEST_F(AccountSwitchingManagerTest, SwitchBackMaxCountParamIsNoOpOnArm2) {
  base::test::ScopedFeatureList arm2_list;
  arm2_list.InitWithFeaturesAndParameters(
      {{switches::kEnableAccountPreviewData, {}},
       {switches::kEnableAccountPreviewSwitchingAccount,
        {{switches::kAccountPreviewSwitchingAccountDesktopArm.name,
          "new_profile"},
         {switches::kAccountPreviewSwitchingAccountMaxSwitchBackCount.name,
          "1"}}}},
      {});
  manager_->SetNewProfileCreationCallbackForTesting(base::DoNothing());
  ShowAcceptAndCompleteSwitch(/*success=*/true);
  EXPECT_FALSE(manager_->IsSwitchBackWindowActiveForTesting());
  EXPECT_EQ(manager_->GetSwitchBackTargetAccount(), std::nullopt);
}

TEST_F(AccountSwitchingManagerTest,
       SkipCooldownBypassesThrottlingButNotStructuralGuards) {
  base::test::ScopedFeatureList feature_list;
  InitNewProfileArm(feature_list, /*skip_cooldown=*/true);

  // Trigger every throttling / cooldown / pair-suppression rule and switch to
  // an account without `ChromeLastSigninTime`.
  for (int i = 0; i < AccountSwitchingManager::kMaxPairIgnores; ++i) {
    ShowAndResolvePromo(AccountSwitchingPromoResult::kDismissed);
  }
  ShowAndResolvePromo(AccountSwitchingPromoResult::kDeclined);
  ShowAndResolvePromo(AccountSwitchingPromoResult::kDeclined);
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
  SigninPrefs(*profile_->GetPrefs())
      .SetAccountSwitchingPromoSuppressedBySwitch(
          secondary_account_.GetGaiaId(), fourth_account_.GetGaiaId());
  SwitchPrimaryAccountInProfile(fourth_account_,
                                /*stamp_past_grace_period=*/false);

  EXPECT_TRUE(manager_->CanShowPromoForTesting());

  // Ongoing switch guard is still enforced.
  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(manager_->IsSwitchInProgressForTesting());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  EXPECT_FALSE(TriggerPromo());
  manager_->CompleteSwitchForTesting(/*success=*/true);
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
  SetCandidate(third_account_.GetGaiaId());
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
}

TEST_F(AccountSwitchingManagerTest, RegularAndOffTheRecordProfiles) {
  EXPECT_EQ(AccountSwitchingManagerFactory::GetForProfile(nullptr), nullptr);

  // Regular profile gets a stable non-null instance and a registered pref.
  EXPECT_EQ(AccountSwitchingManagerFactory::GetForProfile(profile_), manager_);
  EXPECT_NE(
      profile_->GetPrefs()->FindPreference(prefs::kAccountSwitchingPromoState),
      nullptr);

  // Off-the-record (Incognito) and Guest profiles do not get an instance.
  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  EXPECT_EQ(AccountSwitchingManagerFactory::GetForProfile(otr_profile),
            nullptr);

  TestingProfile::Builder guest_builder;
  guest_builder.SetGuestSession();
  std::unique_ptr<TestingProfile> guest_profile = guest_builder.Build();
  EXPECT_EQ(AccountSwitchingManagerFactory::GetForProfile(guest_profile.get()),
            nullptr);
}

TEST_F(AccountSwitchingManagerTest,
       TargetAccountSignedInOnOtherProfileBlocksPromoAndSwitching) {
  ASSERT_TRUE(manager_->CanShowPromoForTesting());

  // Sign `secondary_account_` into `other_profile_` as primary.
  ProfileAttributesEntry* other_entry = GetProfileEntry(other_profile_);
  ASSERT_NE(other_entry, nullptr);
  other_entry->SetAuthInfo(secondary_account_.GetGaiaId(),
                           u"secondary@gmail.com",
                           /*is_consented_primary_account=*/false);

  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  EXPECT_FALSE(TriggerPromo());
  ExpectStartupShouldShowResult(
      AccountSwitchingPromoShouldShowResult::kCandidateSignedInOnOtherProfile);

  // Unrelated accounts not signed in on another profile remain eligible.
  SetCandidate(third_account_.GetGaiaId());
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
  SetCandidate(secondary_account_.GetGaiaId());

  // Even `SkipCooldown` does not bypass the multi-profile structural guard.
  {
    base::test::ScopedFeatureList skip_cooldown_features;
    skip_cooldown_features.InitAndEnableFeatureWithParameters(
        switches::kEnableAccountPreviewSwitchingAccount,
        {{switches::kEnableAccountPreviewSwitchingAccountSkipCooldown.name,
          "true"}});
    EXPECT_FALSE(manager_->CanShowPromoForTesting());
    EXPECT_FALSE(TriggerPromo());
  }

  // Omitted ephemeral profiles are ignored by
  // `IsAccountSignedInOnOtherProfile`.
  other_entry->SetIsEphemeral(true);
  other_entry->SetIsOmitted(true);
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
  other_entry->SetIsOmitted(false);
  other_entry->SetIsEphemeral(false);
  EXPECT_FALSE(manager_->CanShowPromoForTesting());

  // Signing `secondary_account_` out of `other_profile_` restores eligibility.
  other_entry->SetAuthInfo(GaiaId(), std::u16string(),
                           /*is_consented_primary_account=*/false);
  ASSERT_TRUE(manager_->CanShowPromoForTesting());

  // Signing `secondary_account_` into `other_profile_` while a promo is open
  // also blocks switching on acceptance.
  ASSERT_TRUE(TriggerPromo());
  other_entry->SetAuthInfo(secondary_account_.GetGaiaId(),
                           u"secondary@gmail.com",
                           /*is_consented_primary_account=*/false);
  ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
  EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());
}

TEST_F(AccountSwitchingManagerTest, FiltersMissingEmptyAndSelfCandidates) {
  ClearCandidate();
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  EXPECT_FALSE(TriggerPromo());
  ExpectStartupShouldShowResult(
      AccountSwitchingPromoShouldShowResult::kNoSwitchingCandidate);

  // Empty Gaia ID candidate is rejected.
  SetCandidate(GaiaId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());

  // Candidate matching the primary account is rejected, including when that
  // account is also signed in on another profile.
  SetCandidate(primary_account_.GetGaiaId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  ExpectStartupShouldShowResult(
      AccountSwitchingPromoShouldShowResult::kNoSwitchingCandidate);
  ProfileAttributesEntry* other_entry = GetProfileEntry(other_profile_);
  ASSERT_NE(other_entry, nullptr);
  other_entry->SetAuthInfo(primary_account_.GetGaiaId(), u"primary@gmail.com",
                           /*is_consented_primary_account=*/false);
  ExpectStartupShouldShowResult(
      AccountSwitchingPromoShouldShowResult::kNoSwitchingCandidate);
  other_entry->SetAuthInfo(GaiaId(), std::u16string(),
                           /*is_consented_primary_account=*/false);

  // Incomplete candidate without an email is rejected rather than crashing
  // `ShowPromo()`.
  const GaiaId incomplete_gaia_id("incomplete-gaia-id");
  const CoreAccountId incomplete_account_id =
      identity_test_env()
          ->identity_manager()
          ->GetAccountsMutator()
          ->AddOrUpdateAccount(
              incomplete_gaia_id, /*email=*/"", "refresh_token",
              /*is_under_advanced_protection=*/false, std::nullopt,
              signin_metrics::SourceForRefreshTokenOperation::kUnknown);
  ASSERT_TRUE(
      identity_test_env()->identity_manager()->HasAccountWithRefreshToken(
          incomplete_account_id));
  const AccountInfo incomplete_account =
      identity_test_env()->identity_manager()->FindExtendedAccountInfoByGaiaId(
          incomplete_gaia_id);
  ASSERT_FALSE(incomplete_account.IsEmpty());
  ASSERT_TRUE(incomplete_account.GetEmail().empty());
  SetCandidate(incomplete_gaia_id);
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  EXPECT_FALSE(TriggerPromo());

  // Valid secondary candidate restores eligibility.
  SetCandidate(secondary_account_.GetGaiaId());
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
}

TEST_F(AccountSwitchingManagerTest, FiltersManagedAndChildTargetAccounts) {
  using ShouldShowResult = AccountSwitchingPromoShouldShowResult;
  ASSERT_TRUE(manager_->CanShowPromoForTesting());

  // Definitive ineligibility (child, managed, Flex Org) takes precedence over a
  // persistent auth error, while the unverified enterprise-domain heuristic
  // stays after `kAuthError`.
  const auto expect_with_auth_error = [&](const AccountInfo& account,
                                          ShouldShowResult expected) {
    identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
        account.GetAccountId(),
        GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
            GoogleServiceAuthError::InvalidGaiaCredentialsReason::
                CREDENTIALS_REJECTED_BY_SERVER));
    ExpectStartupShouldShowResult(expected);
    identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
        account.GetAccountId(), GoogleServiceAuthError::AuthErrorNone());
  };

  // Child target account is filtered out.
  identity_test_env()->UpdateAccountInfoForAccount(
      AccountInfo::Builder(secondary_account_)
          .SetIsChildAccount(Tribool::kTrue)
          .Build());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  expect_with_auth_error(secondary_account_,
                         ShouldShowResult::kCandidateAccountIneligible);
  identity_test_env()->UpdateAccountInfoForAccount(
      AccountInfo::Builder(secondary_account_)
          .SetIsChildAccount(Tribool::kFalse)
          .Build());
  ASSERT_TRUE(manager_->CanShowPromoForTesting());

  // Managed target account is filtered out, while an unmanaged candidate
  // remains eligible.
  identity_test_env()->UpdateAccountInfoForAccount(
      AccountInfo::Builder(secondary_account_)
          .SetHostedDomain("example.com")
          .Build());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  expect_with_auth_error(secondary_account_,
                         ShouldShowResult::kCandidateAccountIneligible);
  SetCandidate(third_account_.GetGaiaId());
  EXPECT_TRUE(manager_->CanShowPromoForTesting());

  // Unknown management status on a potentially enterprise domain fails closed.
  AccountInfo custom_account =
      identity_test_env()->MakeAccountAvailable("custom@company.com");
  ASSERT_EQ(custom_account.IsManaged(), Tribool::kUnknown);
  SetCandidate(custom_account.GetGaiaId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  ExpectStartupShouldShowResult(ShouldShowResult::kCandidateAccountIneligible);
  expect_with_auth_error(custom_account,
                         ShouldShowResult::kCandidateAccountAuthError);

  // Flex Org account (`IsManaged() == Tribool::kFalse` but
  // `IsMemberOfFlexOrg() == true`) also filters out the candidate.
  custom_account = AccountInfo::Builder(custom_account)
                       .SetHostedDomain(signin::constants::kNoHostedDomainFound)
                       .Build();
  AccountCapabilitiesTestMutator(&custom_account)
      .set_is_subject_to_enterprise_features(true);
  identity_test_env()->UpdateAccountInfoForAccount(custom_account);
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  expect_with_auth_error(custom_account,
                         ShouldShowResult::kCandidateAccountIneligible);

  // Confirmed consumer non-well-known account is eligible.
  AccountCapabilitiesTestMutator(&custom_account)
      .set_is_subject_to_enterprise_features(false);
  identity_test_env()->UpdateAccountInfoForAccount(custom_account);
  EXPECT_TRUE(manager_->CanShowPromoForTesting());

  // Managed, Flex Org, child, and unknown-enterprise-domain primary accounts
  // are also filtered out.
  SetCandidate(third_account_.GetGaiaId());
  ASSERT_TRUE(manager_->CanShowPromoForTesting());

  identity_test_env()->UpdateAccountInfoForAccount(
      AccountInfo::Builder(primary_account_)
          .SetIsChildAccount(Tribool::kTrue)
          .Build());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  identity_test_env()->UpdateAccountInfoForAccount(
      AccountInfo::Builder(primary_account_)
          .SetIsChildAccount(Tribool::kFalse)
          .Build());
  ASSERT_TRUE(manager_->CanShowPromoForTesting());

  primary_account_ =
      AccountInfo::Builder(primary_account_)
          .SetHostedDomain(signin::constants::kNoHostedDomainFound)
          .Build();
  AccountCapabilitiesTestMutator(&primary_account_)
      .set_is_subject_to_enterprise_features(true);
  identity_test_env()->UpdateAccountInfoForAccount(primary_account_);
  EXPECT_FALSE(manager_->CanShowPromoForTesting());

  AccountCapabilitiesTestMutator(&primary_account_)
      .set_is_subject_to_enterprise_features(false);
  identity_test_env()->UpdateAccountInfoForAccount(primary_account_);
  ASSERT_TRUE(manager_->CanShowPromoForTesting());

  identity_test_env()->UpdateAccountInfoForAccount(
      AccountInfo::Builder(primary_account_)
          .SetHostedDomain("example.com")
          .Build());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  expect_with_auth_error(primary_account_,
                         ShouldShowResult::kPrimaryAccountIneligible);

  AccountInfo custom_primary =
      identity_test_env()->MakeAccountAvailable("primary_custom@company.com");
  ASSERT_EQ(custom_primary.IsManaged(), Tribool::kUnknown);
  SwitchPrimaryAccountInProfile(custom_primary);
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  ExpectStartupShouldShowResult(ShouldShowResult::kPrimaryAccountIneligible);
  expect_with_auth_error(custom_primary,
                         ShouldShowResult::kPrimaryAccountAuthError);
}

TEST_F(AccountSwitchingManagerTest, FiltersRemovedAndErrorRefreshTokens) {
  ASSERT_TRUE(manager_->CanShowPromoForTesting());

  // Persistent refresh token error on the candidate filters it out.
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      secondary_account_.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  ExpectStartupShouldShowResult(
      AccountSwitchingPromoShouldShowResult::kCandidateAccountAuthError);

  // Clearing the error restores eligibility.
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      secondary_account_.GetAccountId(),
      GoogleServiceAuthError::AuthErrorNone());
  ASSERT_TRUE(manager_->CanShowPromoForTesting());

  // Persistent refresh token error on the primary account also filters it out,
  // and takes precedence over the matching `SyncService` auth error.
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      primary_account_.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  EXPECT_FALSE(TriggerPromo());
  sync_service_->SetPersistentAuthError();
  ExpectStartupShouldShowResult(
      AccountSwitchingPromoShouldShowResult::kPrimaryAccountAuthError);
  sync_service_->ClearAuthError();

  // Clearing the primary account error restores eligibility.
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      primary_account_.GetAccountId(), GoogleServiceAuthError::AuthErrorNone());
  ASSERT_TRUE(manager_->CanShowPromoForTesting());

  // Removing the candidate's refresh token filters out the stale candidate.
  identity_test_env()->RemoveRefreshTokenForAccount(
      secondary_account_.GetAccountId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());

  // Re-adding the candidate restores eligibility.
  secondary_account_ =
      identity_test_env()->MakeAccountAvailable("secondary@gmail.com");
  ASSERT_TRUE(manager_->CanShowPromoForTesting());

  // Removing the primary account's refresh token filters out the candidate,
  // and restoring it recovers eligibility.
  identity_test_env()->RemoveRefreshTokenForAccount(
      primary_account_.GetAccountId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  identity_test_env()->SetRefreshTokenForPrimaryAccount();
  ASSERT_TRUE(manager_->CanShowPromoForTesting());

  // Clearing the primary account filters out the candidate.
  identity_test_env()->ClearPrimaryAccount();
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  ExpectStartupShouldShowResult(
      AccountSwitchingPromoShouldShowResult::kNoPrimaryAccount);

  // Re-signing in starts a fresh 28-day grace period; once elapsed, eligibility
  // is restored.
  primary_account_ = identity_test_env()->MakePrimaryAccountAvailable(
      "primary@gmail.com", ConsentLevel::kSignin);
  secondary_account_ =
      identity_test_env()->MakeAccountAvailable("secondary@gmail.com");
  task_environment_.AdvanceClock(
      AccountSwitchingManager::kPrimaryAccountSigninGracePeriod);
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
}

TEST_F(AccountSwitchingManagerTest, SigninDisallowedBlocksPromo) {
  ASSERT_TRUE(manager_->CanShowPromoForTesting());

  profile_->GetPrefs()->SetBoolean(prefs::kSigninAllowed, false);
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  EXPECT_FALSE(TriggerPromo());
  ExpectStartupShouldShowResult(
      AccountSwitchingPromoShouldShowResult::kSigninDisallowed);

  // `SkipCooldown` must not bypass `prefs::kSigninAllowed`.
  base::test::ScopedFeatureList skip_cooldown_features;
  skip_cooldown_features.InitAndEnableFeatureWithParameters(
      switches::kEnableAccountPreviewSwitchingAccount,
      {{switches::kEnableAccountPreviewSwitchingAccountSkipCooldown.name,
        "true"}});
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  EXPECT_FALSE(TriggerPromo());
}

TEST_F(AccountSwitchingManagerTest,
       PostSwitchCooldownBlocksOtherPairsForSevenDays) {
  base::test::ScopedFeatureList arm_features;
  InitNewProfileArm(arm_features);

  // Complete switch `{A, B}` while `A` stays primary in the profile.
  ShowAcceptAndCompleteSwitch(/*success=*/true);

  // Even if `C` immediately becomes the preferred candidate, offering another
  // promo is blocked for `kPostSwitchCooldown` (7 days).
  SetCandidate(third_account_.GetGaiaId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  EXPECT_FALSE(TriggerPromo());

  task_environment_.AdvanceClock(AccountSwitchingManager::kPostSwitchCooldown -
                                 base::Seconds(1));
  EXPECT_FALSE(manager_->CanShowPromoForTesting());

  // Cooldown persists across manager re-creation.
  {
    base::HistogramTester histogram_tester;
    auto recreated_manager = CreateStandaloneManager();
    EXPECT_FALSE(recreated_manager->CanShowPromoForTesting());
    histogram_tester.ExpectUniqueSample(
        "Signin.AccountSwitchingPromo.ShouldShowResult",
        AccountSwitchingPromoShouldShowResult::kPostSwitchCooldown, 1);
  }

  task_environment_.AdvanceClock(base::Seconds(1));
  EXPECT_TRUE(manager_->CanShowPromoForTesting());

  // An in-profile switch (changing the primary account) also enforces the
  // 7-day cooldown independently of primary-account grace periods.
  ShowAcceptAndCompleteSwitch(/*success=*/true);
  SwitchPrimaryAccountInProfile(secondary_account_);
  SetCandidate(fourth_account_.GetGaiaId());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  task_environment_.AdvanceClock(AccountSwitchingManager::kPostSwitchCooldown);
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
}

TEST_F(AccountSwitchingManagerTest,
       SuppressedPairDoesNotFallBackUntilAnotherBecomesPreferred) {
  base::test::ScopedFeatureList arm_features;
  InitNewProfileArm(arm_features);

  // Suppress `{A, B}` via two explicit dismissals while `C` (`third_account_`)
  // is already an eligible secondary account in the profile.
  ShowAndResolvePromo(AccountSwitchingPromoResult::kDeclined);
  task_environment_.AdvanceClock(
      AccountSwitchingManager::kGlobalExplicitDismissalCooldown);
  ShowAndResolvePromo(AccountSwitchingPromoResult::kDeclined);
  task_environment_.AdvanceClock(
      AccountSwitchingManager::kGlobalExplicitDismissalCooldown);

  // As long as `B` remains the preferred candidate, do not fall back to `C`.
  EXPECT_FALSE(manager_->CanShowPromoForTesting());

  // Once `C` becomes the preferred candidate, `{A, C}` is eligible.
  SetCandidate(third_account_.GetGaiaId());
  EXPECT_TRUE(manager_->CanShowPromoForTesting());

  // Suppress `{A, C}` via completed switch and verify the same rule after
  // `kPostSwitchCooldown`.
  ShowAcceptAndCompleteSwitch(/*success=*/true);
  task_environment_.AdvanceClock(AccountSwitchingManager::kPostSwitchCooldown);
  EXPECT_FALSE(manager_->CanShowPromoForTesting());

  // Make an eligible non-suppressed account (`fourth_account_`) preferred.
  SetCandidate(fourth_account_.GetGaiaId());
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
}

TEST_F(AccountSwitchingManagerTest,
       ShowPromoReturnsFalseWithoutSigninViewController) {
  base::AutoReset<AccountSwitchingManager::ShowBubbleCallback*> reset =
      AccountSwitchingManager::SetShowBubbleCallbackForTesting(nullptr);

  // `MockBrowserWindowInterface` does not attach a `SigninViewController`.
  base::HistogramTester histogram_tester;
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
  EXPECT_FALSE(TriggerPromo());
  EXPECT_FALSE(manager_->IsPromoActiveForTesting());
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.Result",
      AccountSwitchingPromoResult::kNotDisplayedNoBrowserWindow, 1);
}

TEST_F(AccountSwitchingManagerTest,
       Arm1AcceptedPromoSwitchesPrimaryAccountWithinProfile) {
  ASSERT_EQ(
      switches::kAccountPreviewSwitchingAccountDesktopArm.Get(),
      switches::AccountPreviewSwitchingAccountDesktopArm::kInProfileSwitch);

  SigninPrefs signin_prefs(*profile_->GetPrefs());
  const std::optional<base::Time> original_primary_signin_time =
      signin_prefs.GetChromeLastSigninTime(primary_account_.GetGaiaId());
  ASSERT_TRUE(original_primary_signin_time.has_value());
  signin_prefs.SetChromeSigninInterceptionUserChoice(
      primary_account_.GetGaiaId(), ChromeSigninUserChoice::kAlwaysAsk);

  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);

  // In-profile switch completes synchronously and clears `active_switch_`.
  EXPECT_FALSE(manager_->IsPromoActiveForTesting());
  EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());

  // Primary account transitioned to `secondary_account_` at `kSignin` via
  // `AccessPoint::kAccountSwitchingPromo`.
  IdentityManager* identity_manager = identity_test_env()->identity_manager();
  EXPECT_EQ(identity_manager->GetPrimaryAccountId(ConsentLevel::kSignin),
            secondary_account_.GetAccountId());
  EXPECT_TRUE(profile_->GetPrefs()->GetBoolean(prefs::kExplicitBrowserSignin));

  histogram_tester.ExpectUniqueSample(
      "Signin.SignoutProfile",
      signin_metrics::ProfileSignout::kSignoutForAccountSwitching, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SignOut.Completed",
      signin_metrics::ProfileSignout::kSignoutForAccountSwitching, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SignIn.Started",
      signin_metrics::AccessPoint::kAccountSwitchingPromo, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SignIn.Completed",
      signin_metrics::AccessPoint::kAccountSwitchingPromo, 1);
  histogram_tester.ExpectUniqueSample("Signin.AccountSwitchingPromo.Result",
                                      AccountSwitchingPromoResult::kAccepted,
                                      1);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.AcceptedAtShownCount", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.SwitchSucceeded", true, 1);
  EXPECT_EQ(user_action_tester.GetActionCount(
                "Signin_Signin_FromAccountSwitchingPromo"),
            1);

  // Previous primary account stays signed in on the web with its refresh token
  // and `SigninPrefs` preserved.
  EXPECT_TRUE(identity_manager->HasAccountWithRefreshToken(
      primary_account_.GetAccountId()));
  EXPECT_FALSE(
      identity_manager->HasAccountWithRefreshTokenInPersistentErrorState(
          primary_account_.GetAccountId()));
  EXPECT_EQ(signin_prefs.GetChromeLastSigninTime(primary_account_.GetGaiaId()),
            original_primary_signin_time);
  EXPECT_EQ(signin_prefs.GetChromeSigninInterceptionUserChoice(
                primary_account_.GetGaiaId()),
            ChromeSigninUserChoice::kAlwaysAsk);

  // `OnSwitchFinished(true)` records bi-directional pair suppression and
  // `last_switch_time`, while `SetPrimaryAccount` starts a fresh 28-day grace
  // period on `secondary_account_`.
  EXPECT_TRUE(signin_prefs.IsAccountSwitchingPromoSuppressedBySwitch(
      primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));
  EXPECT_TRUE(signin_prefs.IsAccountSwitchingPromoSuppressedBySwitch(
      secondary_account_.GetGaiaId(), primary_account_.GetGaiaId()));
  EXPECT_EQ(base::ValueToTime(profile_->GetPrefs()
                                  ->GetDict(prefs::kAccountSwitchingPromoState)
                                  .Find("last_switch_time")),
            base::Time::Now());
  EXPECT_EQ(
      signin_prefs.GetChromeLastSigninTime(secondary_account_.GetGaiaId()),
      base::Time::Now());

  // Other pairs wait out the fresh 28-day primary-account grace period on
  // `secondary_account_`, while `{B, A}` stays permanently suppressed.
  SetCandidate(third_account_.GetGaiaId());
  task_environment_.AdvanceClock(AccountSwitchingManager::kPostSwitchCooldown);
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  task_environment_.AdvanceClock(
      AccountSwitchingManager::kPrimaryAccountSigninGracePeriod -
      AccountSwitchingManager::kPostSwitchCooldown);
  EXPECT_TRUE(manager_->CanShowPromoForTesting());

  SetCandidate(primary_account_.GetGaiaId());
  task_environment_.AdvanceClock(base::Days(365));
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
}

TEST_F(AccountSwitchingManagerTest,
       IneligibleWhenSigninCookiesOrUsernamePatternDisallowed) {
  ExpectIneligibleWhenSigninCookiesOrUsernamePatternDisallowed();
}

TEST_F(AccountSwitchingManagerTest,
       Arm1RestrictionsBlockPromoAndAbortSwitchWithoutWedging) {
  const SigninPrefs signin_prefs(*profile_->GetPrefs());
  IdentityManager* identity_manager = identity_test_env()->identity_manager();

  // 1. Force sign-in enabled before promo display blocks promo eligibility in
  // Arm 1, and enabling it while the promo is open safely aborts the switch on
  // acceptance without wedging state or recording suppression/cooldowns.
  {
    signin_util::ScopedForceSigninSetterForTesting force_signin(true);
    EXPECT_FALSE(manager_->CanShowPromoForTesting());
    EXPECT_FALSE(TriggerPromo());
    ExpectStartupShouldShowResult(
        AccountSwitchingPromoShouldShowResult::kForceSigninEnabled);
  }
  {
    ASSERT_TRUE(TriggerPromo());
    signin_util::ScopedForceSigninSetterForTesting force_signin(true);

    base::HistogramTester histogram_tester;
    ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);

    EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());
    EXPECT_EQ(identity_manager->GetPrimaryAccountId(ConsentLevel::kSignin),
              primary_account_.GetAccountId());
    EXPECT_FALSE(signin_prefs.IsAccountSwitchingPromoSuppressedBySwitch(
        primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));
    EXPECT_EQ(profile_->GetPrefs()
                  ->GetDict(prefs::kAccountSwitchingPromoState)
                  .Find("last_switch_time"),
              nullptr);
    histogram_tester.ExpectTotalCount("Signin.SignIn.Completed", 0);
    histogram_tester.ExpectUniqueSample(
        "Signin.AccountSwitchingPromo.SwitchSucceeded", false, 1);
  }
  EXPECT_TRUE(manager_->CanShowPromoForTesting());

  // 2. Disallowing clear-primary-account via `ChromeSigninClient` blocks Arm 1
  // promo eligibility, and toggling it while the promo is open also aborts
  // cleanly without recording suppression or cooldowns.
  {
    SigninClient* signin_client =
        ChromeSigninClientFactory::GetForProfile(profile_);
    ASSERT_NE(signin_client, nullptr);
    base::ScopedClosureRunner reset_signout(base::BindLambdaForTesting([&]() {
      signin_client->set_is_clear_primary_account_allowed_for_testing(
          SigninClient::SignoutDecision::ALLOW);
    }));
    signin_client->set_is_clear_primary_account_allowed_for_testing(
        SigninClient::SignoutDecision::CLEAR_PRIMARY_ACCOUNT_DISALLOWED);
    EXPECT_FALSE(manager_->CanShowPromoForTesting());
    EXPECT_FALSE(TriggerPromo());
    ExpectStartupShouldShowResult(
        AccountSwitchingPromoShouldShowResult::kSignoutDisallowed);
    signin_client->set_is_clear_primary_account_allowed_for_testing(
        SigninClient::SignoutDecision::ALLOW);

    ASSERT_TRUE(TriggerPromo());
    signin_client->set_is_clear_primary_account_allowed_for_testing(
        SigninClient::SignoutDecision::CLEAR_PRIMARY_ACCOUNT_DISALLOWED);

    base::HistogramTester histogram_tester;
    ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);

    EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());
    EXPECT_EQ(identity_manager->GetPrimaryAccountId(ConsentLevel::kSignin),
              primary_account_.GetAccountId());
    EXPECT_FALSE(signin_prefs.IsAccountSwitchingPromoSuppressedBySwitch(
        primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));
    EXPECT_EQ(profile_->GetPrefs()
                  ->GetDict(prefs::kAccountSwitchingPromoState)
                  .Find("last_switch_time"),
              nullptr);
    histogram_tester.ExpectTotalCount("Signin.SignIn.Completed", 0);
    histogram_tester.ExpectUniqueSample(
        "Signin.AccountSwitchingPromo.SwitchSucceeded", false, 1);
  }
  EXPECT_TRUE(manager_->CanShowPromoForTesting());

  // 3. Profile separation required blocks Arm 1 promo eligibility. Disable
  // retroactive removal so `AccountsPolicyManager` keeps `secondary_account_`.
  {
    base::test::ScopedFeatureList disable_retroactive;
    disable_retroactive.InitAndDisableFeature(
        policy::features::kProfileSeparationDomainExceptionListRetroactive);
    profile_->GetPrefs()->SetList(prefs::kProfileSeparationDomainExceptionList,
                                  base::ListValue());
    ExpectStartupShouldShowResult(
        AccountSwitchingPromoShouldShowResult::kProfileSeparationRequired);
    profile_->GetPrefs()->ClearPref(
        prefs::kProfileSeparationDomainExceptionList);
  }
}

TEST_F(AccountSwitchingManagerTest, Arm1AcceptedPromoMarksAccountSwitchingTag) {
  ASSERT_EQ(
      switches::kAccountPreviewSwitchingAccountDesktopArm.Get(),
      switches::AccountPreviewSwitchingAccountDesktopArm::kInProfileSwitch);

  const SigninPrefs signin_prefs(*profile_->GetPrefs());
  ASSERT_EQ(signin_prefs.GetAccountSwitchingTag(secondary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kNone);
  ASSERT_EQ(signin_prefs.FindAccountSwitchedFrom(
                GaiaIdHash::FromGaiaId(primary_account_.GetGaiaId())),
            std::nullopt);

  const base::Time switch_time = base::Time::Now();
  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);

  EXPECT_EQ(signin_prefs.GetAccountSwitchingTag(secondary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kSwitchedTo);
  EXPECT_EQ(
      signin_prefs.GetAccountSwitchingTime(secondary_account_.GetGaiaId()),
      switch_time);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingTag(primary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(signin_prefs.FindAccountSwitchedFrom(
                GaiaIdHash::FromGaiaId(primary_account_.GetGaiaId())),
            secondary_account_.GetGaiaId());

  // Returning to the original primary account transitions it to `kSwitchedBack`
  // while preserving the original switch time.
  task_environment_.AdvanceClock(base::Days(2));
  SwitchPrimaryAccountInProfile(primary_account_);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingTag(primary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kSwitchedBack);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingTime(primary_account_.GetGaiaId()),
            switch_time);
}

TEST_F(AccountSwitchingManagerTest,
       Arm1FailedSwitchLeavesAccountSwitchingTagsUnset) {
  ASSERT_EQ(
      switches::kAccountPreviewSwitchingAccountDesktopArm.Get(),
      switches::AccountPreviewSwitchingAccountDesktopArm::kInProfileSwitch);

  SigninClient* signin_client =
      ChromeSigninClientFactory::GetForProfile(profile_);
  ASSERT_NE(signin_client, nullptr);
  base::ScopedClosureRunner reset_signout(base::BindLambdaForTesting([&]() {
    signin_client->set_is_clear_primary_account_allowed_for_testing(
        SigninClient::SignoutDecision::ALLOW);
  }));
  ASSERT_TRUE(TriggerPromo());
  signin_client->set_is_clear_primary_account_allowed_for_testing(
      SigninClient::SignoutDecision::CLEAR_PRIMARY_ACCOUNT_DISALLOWED);

  ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);

  const SigninPrefs signin_prefs(*profile_->GetPrefs());
  EXPECT_EQ(signin_prefs.GetAccountSwitchingTag(secondary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(
      signin_prefs.GetAccountSwitchingTime(secondary_account_.GetGaiaId()),
      std::nullopt);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingTag(primary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(signin_prefs.FindAccountSwitchedFrom(
                GaiaIdHash::FromGaiaId(primary_account_.GetGaiaId())),
            std::nullopt);
}

class OnClearedPrimaryAccountObserver : public IdentityManager::Observer {
 public:
  OnClearedPrimaryAccountObserver(IdentityManager* identity_manager,
                                  base::RepeatingClosure on_cleared)
      : on_cleared_(std::move(on_cleared)) {
    observation_.Observe(identity_manager);
  }

  void OnPrimaryAccountChanged(
      const PrimaryAccountChangeEvent& event) override {
    if (event.GetEventTypeFor(ConsentLevel::kSignin) ==
        PrimaryAccountChangeEvent::Type::kCleared) {
      on_cleared_.Run();
    }
  }

 private:
  base::RepeatingClosure on_cleared_;
  base::ScopedObservation<IdentityManager, IdentityManager::Observer>
      observation_{this};
};

TEST_F(AccountSwitchingManagerTest, Arm1SwitchExecutionBlocksReentrantPromo) {
  IdentityManager* identity_manager = identity_test_env()->identity_manager();
  bool observed_during_switch = false;
  {
    OnClearedPrimaryAccountObserver observer(
        identity_manager, base::BindLambdaForTesting([&]() {
          observed_during_switch = true;
          // Re-entrant promo attempts while the switch is executing are
          // blocked.
          EXPECT_TRUE(manager_->IsSwitchInProgressForTesting());
          EXPECT_FALSE(manager_->CanShowPromoForTesting());
          EXPECT_FALSE(TriggerPromo());
        }));

    ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  }
  EXPECT_TRUE(observed_during_switch);
  EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());
  EXPECT_EQ(identity_manager->GetPrimaryAccountId(ConsentLevel::kSignin),
            secondary_account_.GetAccountId());
  EXPECT_TRUE(
      SigninPrefs(*profile_->GetPrefs())
          .IsAccountSwitchingPromoSuppressedBySwitch(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));
}

TEST(AccountSwitchingManagerStandaloneTest, ReturnsFalseWithoutPreviewService) {
  base::AutoReset<std::optional<base::TimeDelta>> delay_override =
      AccountSwitchingManager::SetStartupEvaluationDelayForTesting(
          base::TimeDelta());
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {switches::kEnableAccountPreviewData,
       switches::kEnableAccountPreviewSwitchingAccount},
      {});
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  ScopedTestBrowser test_browser(&profile);

  // Default `TestingProfile` does not instantiate `AccountPreviewDataService`.
  AccountSwitchingManager* manager =
      AccountSwitchingManagerFactory::GetForProfile(&profile);
  ASSERT_NE(manager, nullptr);
  FlushPostedTasks();
  EXPECT_TRUE(manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_FALSE(manager->CanShowPromoForTesting());
  EXPECT_FALSE(manager->IsPromoActiveForTesting());
}

TEST_F(AccountSwitchingManagerTest,
       CreatedAutomaticallyAtProfileCreationWhenEnabled) {
  AccountInfo primary;
  AccountInfo secondary;
  TestingProfile::TestingFactories factories =
      IdentityTestEnvironmentProfileAdaptor::
          GetIdentityTestEnvironmentFactories();
  factories.emplace_back(
      AccountPreviewDataServiceFactory::GetInstance(),
      base::BindLambdaForTesting([&](content::BrowserContext* context)
                                     -> std::unique_ptr<KeyedService> {
        // `AccountSwitchingManagerFactory` depends on
        // `AccountPreviewDataServiceFactory`, so populate accounts while tokens
        // are loaded and then mark them unloaded to simulate cold startup
        // before the automatically created `AccountSwitchingManager` runs.
        IdentityTestEnvironmentProfileAdaptor adaptor(
            Profile::FromBrowserContext(context));
        primary = adaptor.identity_test_env()->MakePrimaryAccountAvailable(
            "auto_primary@gmail.com", ConsentLevel::kSignin);
        secondary = adaptor.identity_test_env()->MakeAccountAvailable(
            "auto_secondary@gmail.com");
        adaptor.identity_test_env()->ResetToAccountsNotYetLoadedFromDiskState();
        return std::make_unique<TestAccountPreviewDataService>();
      }));
  TestingProfile* auto_profile = profile_manager_.CreateTestingProfile(
      "AutoCreatedProfile", std::move(factories));
  IdentityTestEnvironmentProfileAdaptor adaptor(auto_profile);
  SigninPrefs(*auto_profile->GetPrefs())
      .SetChromeLastSigninTime(
          primary.GetGaiaId(),
          base::Time::Now() -
              AccountSwitchingManager::kPrimaryAccountSigninGracePeriod);
  GetProfileEntry(auto_profile)
      ->SetAuthInfo(primary.GetGaiaId(), u"auto_primary@gmail.com",
                    /*is_consented_primary_account=*/false);
  auto* auto_preview_service = static_cast<TestAccountPreviewDataService*>(
      AccountPreviewDataServiceFactory::GetForProfile(auto_profile));
  auto_preview_service->SetPreferredAccountForSwitching(
      MakePreference(secondary.GetGaiaId()));
  auto_preview_service->SetPreviewDataForAccount(primary.GetGaiaId(),
                                                 MakePreviewData(1, 5, 2));
  auto_preview_service->SetPreviewDataForAccount(
      secondary.GetGaiaId(),
      MakePreviewData(
          36, 124, 15,
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE));

  // Without calling `AccountSwitchingManagerFactory::GetForProfile()`, loading
  // refresh tokens and opening a normal browser triggers the cold-startup promo
  // via automatic `ServiceIsCreatedWithBrowserContext()` instantiation.
  const int initial_show_count = promo_show_count_;
  ScopedTestBrowser test_browser(auto_profile);
  adaptor.identity_test_env()->ReloadAccountsFromDisk();
  EnsureStartupEvaluationFlushed();
  EXPECT_EQ(promo_show_count_, initial_show_count + 1);
  ResolvePendingPromo(AccountSwitchingPromoResult::kIgnored);
}

TEST_F(AccountSwitchingManagerTest,
       StartupTriggersPromoWhenNormalBrowserOpensAfterTokensLoaded) {
  ScopedTestBrowser test_browser(profile_);
  std::unique_ptr<AccountSwitchingManager> standalone_manager =
      CreateStandaloneManager();
  ASSERT_FALSE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  ASSERT_FALSE(standalone_manager->IsPromoActiveForTesting());

  // Triggering is delayed until the startup grace period completes.
  task_environment_.FastForwardBy(
      switches::kAccountPreviewSwitchingAccountStartupDelay.Get() -
      base::Milliseconds(1));
  FlushPostedTasks();
  EXPECT_FALSE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());

  task_environment_.FastForwardBy(base::Milliseconds(1));
  FlushPostedTasks();
  ASSERT_TRUE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_TRUE(standalone_manager->IsPromoActiveForTesting());
  standalone_manager->Shutdown();
}

TEST_F(AccountSwitchingManagerTest, StartupDelayConfigurableViaFeatureParam) {
  manager_->Shutdown();
  base::test::ScopedFeatureList custom_delay_features;
  custom_delay_features.InitAndEnableFeatureWithParameters(
      switches::kEnableAccountPreviewSwitchingAccount,
      {{switches::kAccountPreviewSwitchingAccountStartupDelay.name, "12s"}});

  ScopedTestBrowser test_browser(profile_);
  auto standalone_manager = CreateStandaloneManager();
  task_environment_.FastForwardBy(base::Seconds(11));
  FlushPostedTasks();
  EXPECT_FALSE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());

  task_environment_.FastForwardBy(base::Seconds(1));
  FlushPostedTasks();
  EXPECT_TRUE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_TRUE(standalone_manager->IsPromoActiveForTesting());
  standalone_manager->Shutdown();
}

TEST_F(AccountSwitchingManagerTest,
       StartupWaitsForRefreshTokensLoadedBeforeStartingDelay) {
  identity_test_env()->ResetToAccountsNotYetLoadedFromDiskState();
  ScopedTestBrowser test_browser(profile_);
  base::HistogramTester histogram_tester;
  std::unique_ptr<AccountSwitchingManager> standalone_manager =
      CreateStandaloneManager();

  // While refresh tokens have not yet finished loading, startup evaluation does
  // not complete or start the startup delay timer.
  EnsureStartupEvaluationFlushed();
  EXPECT_FALSE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());
  histogram_tester.ExpectTotalCount(
      "Signin.AccountSwitchingPromo.ShouldShowResult", 0);

  // Once refresh tokens load for an eligible profile, the full startup delay
  // timer starts and presents the promo when it elapses.
  identity_test_env()->ReloadAccountsFromDisk();
  task_environment_.FastForwardBy(
      switches::kAccountPreviewSwitchingAccountStartupDelay.Get() -
      base::Milliseconds(1));
  FlushPostedTasks();
  EXPECT_FALSE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.ShouldShowResult",
      AccountSwitchingPromoShouldShowResult::kEligible, 1);

  task_environment_.FastForwardBy(base::Milliseconds(1));
  FlushPostedTasks();
  EXPECT_TRUE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_TRUE(standalone_manager->IsPromoActiveForTesting());
  // Neither the delayed re-check nor a subsequent token reload records again.
  identity_test_env()->ReloadAccountsFromDisk();
  FlushPostedTasks();
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.ShouldShowResult",
      AccountSwitchingPromoShouldShowResult::kEligible, 1);
  standalone_manager->Shutdown();
}

TEST_F(AccountSwitchingManagerTest,
       StartupSkipsIfNoNormalBrowserOpenAfterDelay) {
  ScopedTestBrowser popup_browser(profile_,
                                  BrowserWindowInterface::Type::TYPE_POPUP,
                                  /*delete_scheduled=*/false);
  ScopedTestBrowser app_browser(profile_,
                                BrowserWindowInterface::Type::TYPE_APP,
                                /*delete_scheduled=*/false);
  ScopedTestBrowser devtools_browser(
      profile_, BrowserWindowInterface::Type::TYPE_DEVTOOLS,
      /*delete_scheduled=*/false);
  ScopedTestBrowser closing_browser(profile_,
                                    BrowserWindowInterface::Type::TYPE_NORMAL,
                                    /*delete_scheduled=*/true);
  {
    ScopedTestBrowser transient_browser(profile_);
    transient_browser.Close();
  }

  base::HistogramTester histogram_tester;
  std::unique_ptr<AccountSwitchingManager> standalone_manager =
      CreateStandaloneManager();
  EnsureStartupEvaluationFlushed();
  EXPECT_TRUE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.Result",
      AccountSwitchingPromoResult::kNotDisplayedNoBrowserWindow, 1);

  // Opening a normal browser after the startup delay already elapsed does not
  // trigger the promo during this session.
  ScopedTestBrowser normal_browser(profile_);
  FlushPostedTasks();
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());
  standalone_manager->Shutdown();
}

TEST_F(AccountSwitchingManagerTest,
       StartupTriggersAtMostOnceAcrossMultipleBrowsers) {
  base::test::ScopedFeatureList skip_cooldown_features;
  skip_cooldown_features.InitAndEnableFeatureWithParameters(
      switches::kEnableAccountPreviewSwitchingAccount,
      {{switches::kEnableAccountPreviewSwitchingAccountSkipCooldown.name,
        "true"}});

  ScopedTestBrowser first_browser(profile_);
  std::unique_ptr<AccountSwitchingManager> standalone_manager =
      CreateStandaloneManager();
  EnsureStartupEvaluationFlushed();
  ASSERT_TRUE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  ASSERT_TRUE(standalone_manager->IsPromoActiveForTesting());

  ResolvePendingPromo(AccountSwitchingPromoResult::kIgnored);
  ASSERT_FALSE(standalone_manager->IsPromoActiveForTesting());

  // Opening a second browser window must not re-trigger the startup promo.
  ScopedTestBrowser second_browser(profile_);
  EnsureStartupEvaluationFlushed();
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());
  standalone_manager->Shutdown();
}

TEST_F(AccountSwitchingManagerTest,
       ShowPromoBlockedWhenSigninAvatarUiIsShowing) {
  BrowserWindowInterface* browser = EnsureTestBrowser();
  testing::NiceMock<MockBrowserUserEducationInterface> user_education(browser);
  EXPECT_CALL(user_education, IsAnyFeaturePromoActive())
      .WillOnce(testing::Return(true))
      .WillRepeatedly(testing::Return(false));

  ASSERT_TRUE(manager_->CanShowPromoForTesting());
  EXPECT_FALSE(TriggerPromo());
  EXPECT_FALSE(manager_->IsPromoActiveForTesting());
  EXPECT_TRUE(manager_->CanShowPromoForTesting());

  // Once the blocking UI clears, `ShowPromo()` triggers the promo normally.
  EXPECT_TRUE(TriggerPromo());
  EXPECT_TRUE(manager_->IsPromoActiveForTesting());
}

TEST_F(AccountSwitchingManagerTest, StartupBlockedWhenSigninAvatarUiIsShowing) {
  ScopedTestBrowser first_browser(profile_);
  testing::NiceMock<MockBrowserUserEducationInterface> user_education(
      first_browser.browser());
  EXPECT_CALL(user_education, IsAnyFeaturePromoActive())
      .WillOnce(testing::Return(true));

  base::HistogramTester histogram_tester;
  std::unique_ptr<AccountSwitchingManager> standalone_manager =
      CreateStandaloneManager();
  EnsureStartupEvaluationFlushed();
  ASSERT_TRUE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.Result",
      AccountSwitchingPromoResult::kNotDisplayedCompetingUi, 1);

  // Even after the blocking UI clears and another browser opens, cold-startup
  // evaluation has completed and does not trigger later in the session.
  ScopedTestBrowser second_browser(profile_);
  EnsureStartupEvaluationFlushed();
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());
  standalone_manager->Shutdown();
}

TEST_F(AccountSwitchingManagerTest,
       StartupSkipsWithoutWaitingWhenNoCandidateAvailable) {
  ClearCandidate();
  identity_test_env()->ResetToAccountsNotYetLoadedFromDiskState();
  ScopedTestBrowser test_browser(profile_);
  std::unique_ptr<AccountSwitchingManager> standalone_manager =
      CreateStandaloneManager();
  EXPECT_FALSE(standalone_manager->HasCompletedStartupEvaluationForTesting());

  // When refresh tokens load without an eligible candidate, startup evaluation
  // completes without starting the startup delay timer.
  identity_test_env()->ReloadAccountsFromDisk();
  FlushPostedTasks();
  EXPECT_TRUE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());

  // A candidate arriving later in the session does not auto-trigger the promo;
  // it will be offered on a subsequent startup instead.
  SetCandidate(secondary_account_.GetGaiaId());
  EnsureStartupEvaluationFlushed();
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());
  standalone_manager->Shutdown();
}

TEST_F(AccountSwitchingManagerTest, StartupShutdownCancelsPendingEvaluation) {
  ScopedTestBrowser test_browser(profile_);
  base::HistogramTester histogram_tester;
  std::unique_ptr<AccountSwitchingManager> standalone_manager =
      CreateStandaloneManager();
  FlushPostedTasks();
  ASSERT_FALSE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  standalone_manager->Shutdown();
  EXPECT_TRUE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EnsureStartupEvaluationFlushed();
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.Result",
      AccountSwitchingPromoResult::kNotDisplayedShutdown, 1);
}

TEST_F(AccountSwitchingManagerTest,
       StartupSkipsWhenEligibilityLostDuringDelay) {
  ScopedTestBrowser test_browser(profile_);
  base::HistogramTester histogram_tester;
  auto standalone_manager = CreateStandaloneManager();
  FlushPostedTasks();
  ClearCandidate();
  EnsureStartupEvaluationFlushed();
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.Result",
      AccountSwitchingPromoResult::kNotDisplayedEligibilityChanged, 1);
  standalone_manager->Shutdown();
}

TEST_F(AccountSwitchingManagerTest,
       StartupWaitsForOngoingRefreshAndSchedulesRemainingDelay) {
  ClearCandidate();
  preview_service_->set_defer_switching_account_requests(true);
  identity_test_env()->ResetToAccountsNotYetLoadedFromDiskState();
  ScopedTestBrowser test_browser(profile_);
  std::unique_ptr<AccountSwitchingManager> standalone_manager =
      CreateStandaloneManager();

  // Does not query the preview service until refresh tokens finish loading.
  EXPECT_FALSE(preview_service_->HasPendingSwitchingAccountRequests());
  EXPECT_FALSE(standalone_manager->HasCompletedStartupEvaluationForTesting());

  identity_test_env()->ReloadAccountsFromDisk();
  ASSERT_TRUE(preview_service_->HasPendingSwitchingAccountRequests());
  EXPECT_EQ(preview_service_->last_switching_account_request_timeout(),
            AccountSwitchingManager::kStartupSwitchingCandidateTimeout);
  EXPECT_FALSE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());

  // Advance partway through the startup delay, then resolve the refresh.
  const base::TimeDelta startup_delay =
      switches::kAccountPreviewSwitchingAccountStartupDelay.Get();
  const base::TimeDelta refresh_elapsed = base::Milliseconds(1500);
  ASSERT_LT(refresh_elapsed, startup_delay);
  task_environment_.FastForwardBy(refresh_elapsed);
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());

  preview_service_->RunPendingSwitchingAccountRequests(
      MakePreference(secondary_account_.GetGaiaId()));
  EXPECT_FALSE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());

  // Only the remaining startup delay (`startup_delay - refresh_elapsed`) is
  // waited before presenting the promo.
  const base::TimeDelta remaining_delay = startup_delay - refresh_elapsed;
  task_environment_.FastForwardBy(remaining_delay - base::Milliseconds(1));
  FlushPostedTasks();
  EXPECT_FALSE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());

  task_environment_.FastForwardBy(base::Milliseconds(1));
  FlushPostedTasks();
  EXPECT_TRUE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_TRUE(standalone_manager->IsPromoActiveForTesting());
  standalone_manager->Shutdown();
}

TEST_F(AccountSwitchingManagerTest,
       StartupTriggersImmediatelyWhenOngoingRefreshExceedsStartupDelay) {
  ClearCandidate();
  preview_service_->set_defer_switching_account_requests(true);
  ScopedTestBrowser test_browser(profile_);
  std::unique_ptr<AccountSwitchingManager> standalone_manager =
      CreateStandaloneManager();
  ASSERT_TRUE(preview_service_->HasPendingSwitchingAccountRequests());

  // Advance past the 4s startup delay while still within the 5s refresh
  // timeout.
  const base::TimeDelta startup_delay =
      switches::kAccountPreviewSwitchingAccountStartupDelay.Get();
  const base::TimeDelta refresh_elapsed =
      startup_delay + base::Milliseconds(500);
  ASSERT_LT(refresh_elapsed,
            AccountSwitchingManager::kStartupSwitchingCandidateTimeout);
  task_environment_.FastForwardBy(refresh_elapsed);
  EXPECT_TRUE(preview_service_->HasPendingSwitchingAccountRequests());
  EXPECT_FALSE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());

  // Resolving the refresh after the startup delay already elapsed triggers the
  // promo right away without scheduling another timer.
  preview_service_->RunPendingSwitchingAccountRequests(
      MakePreference(secondary_account_.GetGaiaId()));
  EXPECT_TRUE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_TRUE(standalone_manager->IsPromoActiveForTesting());
  standalone_manager->Shutdown();
}

TEST_F(AccountSwitchingManagerTest,
       StartupSkipsPromoWhenOngoingRefreshTimesOut) {
  ClearCandidate();
  preview_service_->set_defer_switching_account_requests(true);
  ScopedTestBrowser test_browser(profile_);
  base::HistogramTester histogram_tester;
  std::unique_ptr<AccountSwitchingManager> standalone_manager =
      CreateStandaloneManager();
  ASSERT_TRUE(preview_service_->HasPendingSwitchingAccountRequests());

  task_environment_.FastForwardBy(
      AccountSwitchingManager::kStartupSwitchingCandidateTimeout -
      base::Milliseconds(1));
  EXPECT_TRUE(preview_service_->HasPendingSwitchingAccountRequests());
  EXPECT_FALSE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());

  task_environment_.FastForwardBy(base::Milliseconds(1));
  EXPECT_FALSE(preview_service_->HasPendingSwitchingAccountRequests());
  EXPECT_TRUE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());
  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetDict(prefs::kAccountSwitchingPromoState)
                  .empty());

  // Setting a candidate later in the session does not trigger the promo.
  SetCandidate(secondary_account_.GetGaiaId());
  EnsureStartupEvaluationFlushed();
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.ShouldShowResult",
      AccountSwitchingPromoShouldShowResult::kNoSwitchingCandidate, 1);
  standalone_manager->Shutdown();
}

TEST_F(AccountSwitchingManagerTest,
       StartupSkipsPromoWhenOngoingRefreshReturnsNoCandidate) {
  ClearCandidate();
  preview_service_->set_defer_switching_account_requests(true);
  ScopedTestBrowser test_browser(profile_);
  std::unique_ptr<AccountSwitchingManager> standalone_manager =
      CreateStandaloneManager();
  ASSERT_TRUE(preview_service_->HasPendingSwitchingAccountRequests());

  task_environment_.FastForwardBy(base::Seconds(1));
  preview_service_->RunPendingSwitchingAccountRequests(std::nullopt);
  EXPECT_TRUE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());
  standalone_manager->Shutdown();

  // Losing preliminary eligibility mid-wait records that blocking reason rather
  // than `kNoSwitchingCandidate` when the refresh returns `std::nullopt`.
  base::HistogramTester histogram_tester;
  auto second_manager = CreateStandaloneManager();
  ASSERT_TRUE(preview_service_->HasPendingSwitchingAccountRequests());
  identity_test_env()->ClearPrimaryAccount();
  preview_service_->RunPendingSwitchingAccountRequests(std::nullopt);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.ShouldShowResult",
      AccountSwitchingPromoShouldShowResult::kNoPrimaryAccount, 1);
  second_manager->Shutdown();
}

TEST_F(AccountSwitchingManagerTest,
       StartupSkipsWaitingWhenPrimaryAccountInGracePeriod) {
  preview_service_->set_defer_switching_account_requests(true);
  SwitchPrimaryAccountInProfile(fourth_account_,
                                /*stamp_past_grace_period=*/false);
  ScopedTestBrowser test_browser(profile_);
  base::HistogramTester histogram_tester;
  std::unique_ptr<AccountSwitchingManager> standalone_manager =
      CreateStandaloneManager();

  EXPECT_FALSE(preview_service_->HasPendingSwitchingAccountRequests());
  EXPECT_TRUE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.ShouldShowResult",
      AccountSwitchingPromoShouldShowResult::kPrimaryAccountSigninGracePeriod,
      1);
  standalone_manager->Shutdown();
}

TEST_F(AccountSwitchingManagerTest,
       StartupShutdownWhileWaitingForOngoingRefreshCancelsCleanly) {
  ClearCandidate();
  preview_service_->set_defer_switching_account_requests(true);
  ScopedTestBrowser test_browser(profile_);
  base::HistogramTester histogram_tester;
  std::unique_ptr<AccountSwitchingManager> standalone_manager =
      CreateStandaloneManager();
  ASSERT_TRUE(preview_service_->HasPendingSwitchingAccountRequests());
  ASSERT_FALSE(standalone_manager->HasCompletedStartupEvaluationForTesting());

  standalone_manager->Shutdown();
  EXPECT_TRUE(standalone_manager->HasCompletedStartupEvaluationForTesting());

  // Late refresh resolution after `Shutdown()` is ignored safely.
  preview_service_->RunPendingSwitchingAccountRequests(
      MakePreference(secondary_account_.GetGaiaId()));
  EnsureStartupEvaluationFlushed();
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());
  histogram_tester.ExpectTotalCount(
      "Signin.AccountSwitchingPromo.ShouldShowResult", 0);
}

TEST_F(AccountSwitchingManagerTest,
       OnPrimaryAccountChangedTransitionsSourceAccountToSwitchedBack) {
  const base::Time switch_time = base::Time::Now() - base::Days(3);
  SwitchPrimaryAccountInProfile(secondary_account_);
  MarkInProfileAccountSwitch(*profile_->GetPrefs(),
                             primary_account_.GetGaiaId(),
                             secondary_account_.GetGaiaId(), switch_time);

  SigninPrefs signin_prefs(*profile_->GetPrefs());
  ASSERT_EQ(signin_prefs.GetAccountSwitchingTag(secondary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kSwitchedTo);
  ASSERT_EQ(signin_prefs.GetAccountSwitchingTag(primary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kNone);

  SwitchPrimaryAccountInProfile(primary_account_);

  EXPECT_EQ(signin_prefs.GetAccountSwitchingTag(primary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kSwitchedBack);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingTime(primary_account_.GetGaiaId()),
            switch_time);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingTag(secondary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kSwitchedTo);
  EXPECT_EQ(
      signin_prefs.GetAccountSwitchingTime(secondary_account_.GetGaiaId()),
      switch_time);
}

TEST_F(AccountSwitchingManagerTest,
       OnPrimaryAccountChangedClearsTagsForUnrelatedAccount) {
  const base::Time switch_time = base::Time::Now() - base::Days(3);
  SwitchPrimaryAccountInProfile(secondary_account_);
  MarkInProfileAccountSwitch(*profile_->GetPrefs(),
                             primary_account_.GetGaiaId(),
                             secondary_account_.GetGaiaId(), switch_time);

  SigninPrefs signin_prefs(*profile_->GetPrefs());
  ASSERT_EQ(signin_prefs.FindAccountSwitchedFrom(
                GaiaIdHash::FromGaiaId(primary_account_.GetGaiaId())),
            secondary_account_.GetGaiaId());

  SwitchPrimaryAccountInProfile(third_account_);

  EXPECT_EQ(signin_prefs.GetAccountSwitchingTag(secondary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(
      signin_prefs.GetAccountSwitchingTime(secondary_account_.GetGaiaId()),
      std::nullopt);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingTag(primary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingTag(third_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(signin_prefs.FindAccountSwitchedFrom(
                GaiaIdHash::FromGaiaId(primary_account_.GetGaiaId())),
            std::nullopt);
}

TEST_F(AccountSwitchingManagerTest,
       OnPrimaryAccountClearedPreservesAccountSwitchingTags) {
  const base::Time switch_time = base::Time::Now() - base::Days(3);
  SwitchPrimaryAccountInProfile(secondary_account_);
  MarkInProfileAccountSwitch(*profile_->GetPrefs(),
                             primary_account_.GetGaiaId(),
                             secondary_account_.GetGaiaId(), switch_time);

  PrimaryAccountMutator* mutator =
      identity_test_env()->identity_manager()->GetPrimaryAccountMutator();
  ASSERT_NE(mutator, nullptr);
  ASSERT_TRUE(mutator->RemovePrimaryAccountButKeepTokens(
      signin_metrics::ProfileSignout::kTest));

  SigninPrefs signin_prefs(*profile_->GetPrefs());
  EXPECT_EQ(signin_prefs.GetAccountSwitchingTag(secondary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kSwitchedTo);
  EXPECT_EQ(
      signin_prefs.GetAccountSwitchingTime(secondary_account_.GetGaiaId()),
      switch_time);
  EXPECT_EQ(signin_prefs.FindAccountSwitchedFrom(
                GaiaIdHash::FromGaiaId(primary_account_.GetGaiaId())),
            secondary_account_.GetGaiaId());
}

TEST_F(AccountSwitchingManagerTest,
       OnPrimaryAccountChangedIgnoredAfterShutdown) {
  const base::Time switch_time = base::Time::Now() - base::Days(3);
  SwitchPrimaryAccountInProfile(secondary_account_);
  MarkInProfileAccountSwitch(*profile_->GetPrefs(),
                             primary_account_.GetGaiaId(),
                             secondary_account_.GetGaiaId(), switch_time);

  manager_->Shutdown();

  SigninPrefs signin_prefs(*profile_->GetPrefs());
  SwitchPrimaryAccountInProfile(primary_account_);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingTag(primary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingTag(secondary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kSwitchedTo);

  SwitchPrimaryAccountInProfile(third_account_);
  EXPECT_EQ(signin_prefs.GetAccountSwitchingTag(secondary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kSwitchedTo);
  EXPECT_EQ(signin_prefs.FindAccountSwitchedFrom(
                GaiaIdHash::FromGaiaId(primary_account_.GetGaiaId())),
            secondary_account_.GetGaiaId());
}

TEST_F(AccountSwitchingManagerTest,
       OnPrimaryAccountChangedForwardsSwitchBackAccessPoint) {
  base::HistogramTester histogram_tester;
  SigninPrefs signin_prefs(*profile_->GetPrefs());

  // Switch-back via the Profile Menu switch-back button records the
  // ProfileMenu histogram.
  SwitchPrimaryAccountInProfile(secondary_account_);
  MarkInProfileAccountSwitch(
      *profile_->GetPrefs(), primary_account_.GetGaiaId(),
      secondary_account_.GetGaiaId(),
      base::Time::Now() - base::Days(4) - base::Hours(1));
  SwitchPrimaryAccountInProfile(
      primary_account_, /*stamp_past_grace_period=*/true,
      signin_metrics::AccessPoint::kProfileMenuSwitchAccount);

  EXPECT_EQ(signin_prefs.GetAccountSwitchingTag(primary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kSwitchedBack);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitching.DaysBeforeSwitchBack.ProfileMenu", 4, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.AccountSwitching.DaysBeforeSwitchBack.Manual", 0);

  // Switch-back via a non-switch-back access point records the Manual
  // histogram.
  SwitchPrimaryAccountInProfile(third_account_);
  MarkInProfileAccountSwitch(
      *profile_->GetPrefs(), secondary_account_.GetGaiaId(),
      third_account_.GetGaiaId(),
      base::Time::Now() - base::Days(6) - base::Hours(2));
  SwitchPrimaryAccountInProfile(secondary_account_,
                                /*stamp_past_grace_period=*/true,
                                signin_metrics::AccessPoint::kStartPage);

  EXPECT_EQ(signin_prefs.GetAccountSwitchingTag(secondary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kSwitchedBack);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitching.DaysBeforeSwitchBack.Manual", 6, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.AccountSwitching.DaysBeforeSwitchBack.ProfileMenu", 1);
}

class AccountSwitchingManagerNewProfileArmTest
    : public AccountSwitchingManagerTest {
 public:
  AccountSwitchingManagerNewProfileArmTest() {
    new_profile_arm_features_.InitAndEnableFeatureWithParameters(
        switches::kEnableAccountPreviewSwitchingAccount,
        {{switches::kAccountPreviewSwitchingAccountDesktopArm.name,
          "new_profile"}});
  }

  void SetUp() override {
    AccountSwitchingManagerTest::SetUp();
    ON_CALL(mock_new_browser_, GetWeakPtr())
        .WillByDefault(
            testing::Return(mock_new_browser_weak_factory_.GetWeakPtr()));
  }

 protected:
  testing::NiceMock<MockBrowserWindowInterface> mock_new_browser_;

 private:
  base::test::ScopedFeatureList new_profile_arm_features_;
  base::WeakPtrFactory<BrowserWindowInterface> mock_new_browser_weak_factory_{
      &mock_new_browser_};
};

TEST_F(AccountSwitchingManagerNewProfileArmTest,
       NewProfileArmExecutesCallbackAndRecordsCompletionResult) {
  AccountSwitchingProfileCreationCallback creation_callback;
  CoreAccountId captured_account_id;
  manager_->SetNewProfileCreationCallbackForTesting(base::BindLambdaForTesting(
      [&](const CoreAccountId& target_account_id,
          AccountSwitchingProfileCreationCallback callback) {
        captured_account_id = target_account_id;
        creation_callback = std::move(callback);
      }));

  base::HistogramTester histogram_tester;
  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  EXPECT_EQ(captured_account_id, secondary_account_.GetAccountId());
  ASSERT_TRUE(creation_callback);
  EXPECT_TRUE(manager_->IsSwitchInProgressForTesting());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  histogram_tester.ExpectTotalCount(
      "Signin.AccountSwitchingPromo.SwitchSucceeded", 0);

  const SigninPrefs signin_prefs(*profile_->GetPrefs());
  EXPECT_FALSE(signin_prefs.IsAccountSwitchingPromoSuppressedBySwitch(
      primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));

  // Completing with both `new_profile` and `new_browser` records completion.
  std::move(creation_callback)
      .Run(AccountSwitchingProfileCreationResult(
          other_profile_->GetWeakPtr(), mock_new_browser_.GetWeakPtr()));
  EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.SwitchSucceeded", true, 1);
  EXPECT_TRUE(signin_prefs.IsAccountSwitchingPromoSuppressedBySwitch(
      primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));
  EXPECT_TRUE(signin_prefs.IsAccountSwitchingPromoSuppressedBySwitch(
      secondary_account_.GetGaiaId(), primary_account_.GetGaiaId()));
  EXPECT_NE(profile_->GetPrefs()
                ->GetDict(prefs::kAccountSwitchingPromoState)
                .Find("last_switch_time"),
            nullptr);
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
}

TEST_F(AccountSwitchingManagerNewProfileArmTest,
       Arm2AcceptedPromoMarksAccountSwitchingTags) {
  AccountSwitchingProfileCreationCallback creation_callback;
  manager_->SetNewProfileCreationCallbackForTesting(base::BindLambdaForTesting(
      [&](const CoreAccountId&,
          AccountSwitchingProfileCreationCallback callback) {
        creation_callback = std::move(callback);
      }));

  const SigninPrefs original_prefs(*profile_->GetPrefs());
  const SigninPrefs new_prefs(*other_profile_->GetPrefs());
  ASSERT_EQ(original_prefs.GetAccountSwitchingTag(primary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kNone);
  ASSERT_EQ(new_prefs.GetAccountSwitchingTag(secondary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kNone);

  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(creation_callback);

  const base::Time switch_time = base::Time::Now();
  std::move(creation_callback)
      .Run(AccountSwitchingProfileCreationResult(
          other_profile_->GetWeakPtr(), mock_new_browser_.GetWeakPtr()));

  EXPECT_EQ(original_prefs.GetAccountSwitchingTag(primary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kSwitchedFrom);
  EXPECT_EQ(
      original_prefs.GetAccountSwitchingTime(primary_account_.GetGaiaId()),
      switch_time);
  EXPECT_EQ(
      original_prefs.GetAccountSwitchingTag(secondary_account_.GetGaiaId()),
      SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(new_prefs.GetAccountSwitchingTag(secondary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kSwitchedTo);
  EXPECT_EQ(new_prefs.GetAccountSwitchingTime(secondary_account_.GetGaiaId()),
            switch_time);
  EXPECT_EQ(new_prefs.GetAccountSwitchingTag(primary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(new_prefs.FindAccountSwitchedFrom(
                GaiaIdHash::FromGaiaId(primary_account_.GetGaiaId())),
            secondary_account_.GetGaiaId());
}

TEST_F(AccountSwitchingManagerNewProfileArmTest,
       Arm2FailedSwitchLeavesAccountSwitchingTagsUnset) {
  AccountSwitchingProfileCreationCallback creation_callback;
  manager_->SetNewProfileCreationCallbackForTesting(base::BindLambdaForTesting(
      [&](const CoreAccountId&,
          AccountSwitchingProfileCreationCallback callback) {
        creation_callback = std::move(callback);
      }));

  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(creation_callback);

  std::move(creation_callback).Run(AccountSwitchingProfileCreationResult());

  const SigninPrefs original_prefs(*profile_->GetPrefs());
  EXPECT_EQ(original_prefs.GetAccountSwitchingTag(primary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(
      original_prefs.GetAccountSwitchingTime(primary_account_.GetGaiaId()),
      std::nullopt);
  EXPECT_EQ(
      original_prefs.GetAccountSwitchingTag(secondary_account_.GetGaiaId()),
      SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(original_prefs.FindAccountSwitchedFrom(
                GaiaIdHash::FromGaiaId(primary_account_.GetGaiaId())),
            std::nullopt);

  const SigninPrefs new_prefs(*other_profile_->GetPrefs());
  EXPECT_EQ(new_prefs.GetAccountSwitchingTag(primary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(new_prefs.GetAccountSwitchingTime(primary_account_.GetGaiaId()),
            std::nullopt);
  EXPECT_EQ(new_prefs.GetAccountSwitchingTag(secondary_account_.GetGaiaId()),
            SigninPrefs::AccountSwitchingTag::kNone);
  EXPECT_EQ(new_prefs.GetAccountSwitchingTime(secondary_account_.GetGaiaId()),
            std::nullopt);
  EXPECT_EQ(new_prefs.FindAccountSwitchedFrom(
                GaiaIdHash::FromGaiaId(primary_account_.GetGaiaId())),
            std::nullopt);
}

TEST_F(AccountSwitchingManagerNewProfileArmTest,
       AbortedCreationDoesNotSuppressPairAndNullBrowserStillSuppresses) {
  const SigninPrefs signin_prefs(*profile_->GetPrefs());
  AccountSwitchingProfileCreationCallback creation_callback;
  manager_->SetNewProfileCreationCallbackForTesting(base::BindLambdaForTesting(
      [&](const CoreAccountId&,
          AccountSwitchingProfileCreationCallback callback) {
        creation_callback = std::move(callback);
      }));

  // 1. Creation fails with null `new_profile` and null `new_browser`.
  base::HistogramTester histogram_tester;
  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(creation_callback);
  std::exchange(creation_callback, {})
      .Run(AccountSwitchingProfileCreationResult());
  EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());
  EXPECT_FALSE(signin_prefs.IsAccountSwitchingPromoSuppressedBySwitch(
      primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));
  EXPECT_EQ(profile_->GetPrefs()
                ->GetDict(prefs::kAccountSwitchingPromoState)
                .Find("last_switch_time"),
            nullptr);
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.SwitchSucceeded", false, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.AccountSwitchingPromo.ConfirmationBubble.Event", 0);

  // 2. Null `Profile*` (without testing override) fails closed without wedging
  // state.
  auto standalone_manager = CreateStandaloneManager();
  ASSERT_TRUE(TriggerPromo(standalone_manager.get()));
  ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
  EXPECT_FALSE(standalone_manager->IsSwitchInProgressForTesting());
  EXPECT_FALSE(signin_prefs.IsAccountSwitchingPromoSuppressedBySwitch(
      primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));
  EXPECT_TRUE(standalone_manager->CanShowPromoForTesting());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.SwitchSucceeded", false, 2);

  // 3. Profile created, but `new_browser` is null (e.g. window closed mid-FRE):
  // still records cooldown and pair suppression because the profile was created
  // and the target account moved.
  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(creation_callback);
  std::exchange(creation_callback, {})
      .Run(AccountSwitchingProfileCreationResult(other_profile_->GetWeakPtr(),
                                                 nullptr));
  EXPECT_FALSE(manager_->IsSwitchInProgressForTesting());
  EXPECT_TRUE(signin_prefs.IsAccountSwitchingPromoSuppressedBySwitch(
      primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));
  EXPECT_NE(profile_->GetPrefs()
                ->GetDict(prefs::kAccountSwitchingPromoState)
                .Find("last_switch_time"),
            nullptr);
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  histogram_tester.ExpectBucketCount(
      "Signin.AccountSwitchingPromo.SwitchSucceeded", true, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.AccountSwitchingPromo.SwitchSucceeded", 3);
}

TEST_F(AccountSwitchingManagerNewProfileArmTest,
       IneligibleWhenProfileCreationDisabledByPref) {
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
  TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
      prefs::kBrowserAddPersonEnabled, false);
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  ExpectStartupShouldShowResult(
      AccountSwitchingPromoShouldShowResult::kProfileCreationDisallowed);
}

TEST_F(AccountSwitchingManagerNewProfileArmTest,
       IneligibleWhenSigninCookiesOrUsernamePatternDisallowed) {
  ExpectIneligibleWhenSigninCookiesOrUsernamePatternDisallowed();
}

TEST_F(AccountSwitchingManagerNewProfileArmTest,
       ShutdownDropsInFlightNewProfileCreationCallback) {
  AccountSwitchingProfileCreationCallback late_callback;
  auto standalone_manager = CreateStandaloneManager(profile_);
  standalone_manager->SetNewProfileCreationCallbackForTesting(
      base::BindLambdaForTesting(
          [&](const CoreAccountId&,
              AccountSwitchingProfileCreationCallback callback) {
            late_callback = std::move(callback);
          }));

  base::HistogramTester histogram_tester;
  ASSERT_TRUE(TriggerPromo(standalone_manager.get()));
  ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(standalone_manager->IsSwitchInProgressForTesting());
  ASSERT_TRUE(late_callback);

  standalone_manager->Shutdown();
  EXPECT_FALSE(standalone_manager->IsSwitchInProgressForTesting());
  histogram_tester.ExpectTotalCount(
      "Signin.AccountSwitchingPromo.SwitchSucceeded", 0);

  // Late completion after `Shutdown()` must be ignored safely.
  std::move(late_callback)
      .Run(AccountSwitchingProfileCreationResult(
          other_profile_->GetWeakPtr(), mock_new_browser_.GetWeakPtr()));
  histogram_tester.ExpectTotalCount(
      "Signin.AccountSwitchingPromo.SwitchSucceeded", 0);
  EXPECT_FALSE(
      SigninPrefs(*profile_->GetPrefs())
          .IsAccountSwitchingPromoSuppressedBySwitch(
              primary_account_.GetGaiaId(), secondary_account_.GetGaiaId()));
  EXPECT_EQ(profile_->GetPrefs()
                ->GetDict(prefs::kAccountSwitchingPromoState)
                .Find("last_switch_time"),
            nullptr);

  // `Shutdown()` also cleared `browser_collection_` and `profile_`, so
  // triggering another promo after shutdown fails closed.
  standalone_manager->SetNewProfileCreationCallbackForTesting(
      base::NullCallback());
  EXPECT_FALSE(TriggerPromo(standalone_manager.get()));
  EXPECT_FALSE(standalone_manager->IsSwitchInProgressForTesting());
}

TEST_F(AccountSwitchingManagerTest,
       StartupPrefetchesPreviewDataDuringStartupDelay) {
  preview_service_->set_defer_preview_data_callbacks(true);
  identity_test_env()->ResetToAccountsNotYetLoadedFromDiskState();
  ScopedTestBrowser test_browser(profile_);
  std::unique_ptr<AccountSwitchingManager> standalone_manager =
      CreateStandaloneManager();

  // Before refresh tokens load, neither the timer nor preview prefetches start.
  EXPECT_FALSE(standalone_manager->IsPromoFetchInProgressForTesting());
  EXPECT_FALSE(preview_service_->HasPendingPreviewDataCallbacks(
      primary_account_.GetGaiaId()));
  EXPECT_FALSE(preview_service_->HasPendingPreviewDataCallbacks(
      secondary_account_.GetGaiaId()));

  // Once refresh tokens load for an eligible profile, only the target
  // account's preview data prefetch starts alongside the startup delay timer.
  identity_test_env()->ReloadAccountsFromDisk();
  FlushPostedTasks();
  EXPECT_FALSE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_FALSE(preview_service_->HasPendingPreviewDataCallbacks(
      primary_account_.GetGaiaId()));
  EXPECT_TRUE(preview_service_->HasPendingPreviewDataCallbacks(
      secondary_account_.GetGaiaId()));

  // Completing the target prefetch before the startup delay elapses warms the
  // service cache without showing the bubble prematurely.
  task_environment_.FastForwardBy(base::Seconds(1));
  const AccountPreviewData target_data = MakePreviewData(
      36, 124, 15,
      sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE);
  preview_service_->SetPreviewDataForAccount(secondary_account_.GetGaiaId(),
                                             target_data);
  preview_service_->TriggerPreviewDataCallbacks(secondary_account_.GetGaiaId(),
                                                target_data);
  preview_service_->set_defer_preview_data_callbacks(false);
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());
  EXPECT_FALSE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_EQ(promo_show_count_, 0);

  // Once the remaining startup delay elapses, the bubble shows immediately
  // using the cached preview data.
  task_environment_.FastForwardBy(
      switches::kAccountPreviewSwitchingAccountStartupDelay.Get() -
      base::Seconds(1));
  FlushPostedTasks();
  EXPECT_TRUE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_TRUE(standalone_manager->IsPromoActiveForTesting());
  EXPECT_EQ(promo_show_count_, 1);
  EXPECT_EQ(last_promo_bubble_data_.primary_account.GetGaiaId(),
            primary_account_.GetGaiaId());
  EXPECT_EQ(last_promo_bubble_data_.target_account.GetGaiaId(),
            secondary_account_.GetGaiaId());
  EXPECT_EQ(last_promo_bubble_data_.target_counts.at(syncer::PASSWORDS), 36u);
  EXPECT_EQ(last_promo_bubble_data_.target_counts.at(syncer::BOOKMARKS), 124u);
  EXPECT_EQ(last_promo_bubble_data_.target_counts.at(syncer::AUTOFILL), 15u);
  standalone_manager->Shutdown();
}

TEST_F(AccountSwitchingManagerTest,
       StartupDoesNotFetchPreviewDataWhenIneligible) {
  ClearCandidate();
  preview_service_->set_defer_preview_data_callbacks(true);
  identity_test_env()->ResetToAccountsNotYetLoadedFromDiskState();
  ScopedTestBrowser test_browser(profile_);
  std::unique_ptr<AccountSwitchingManager> standalone_manager =
      CreateStandaloneManager();

  identity_test_env()->ReloadAccountsFromDisk();
  FlushPostedTasks();
  EXPECT_TRUE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_FALSE(standalone_manager->IsPromoFetchInProgressForTesting());
  EXPECT_FALSE(preview_service_->HasPendingPreviewDataCallbacks(
      primary_account_.GetGaiaId()));
  EXPECT_FALSE(preview_service_->HasPendingPreviewDataCallbacks(
      secondary_account_.GetGaiaId()));
  standalone_manager->Shutdown();
}

TEST_F(AccountSwitchingManagerTest,
       StartupPrefetchCompletingAfterShortDelayShowsPromo) {
  base::AutoReset<std::optional<base::TimeDelta>> delay_override =
      AccountSwitchingManager::SetStartupEvaluationDelayForTesting(
          base::Seconds(2));
  preview_service_->set_defer_preview_data_callbacks(true);
  ScopedTestBrowser test_browser(profile_);
  std::unique_ptr<AccountSwitchingManager> standalone_manager =
      CreateStandaloneManager();
  FlushPostedTasks();
  EXPECT_FALSE(preview_service_->HasPendingPreviewDataCallbacks(
      primary_account_.GetGaiaId()));
  ASSERT_TRUE(preview_service_->HasPendingPreviewDataCallbacks(
      secondary_account_.GetGaiaId()));

  // After the 2s startup delay elapses while the fetch is still in flight,
  // `FetchPreviewDataForPromo()` attaches to the fetch and waits within its
  // timeout.
  task_environment_.FastForwardBy(base::Seconds(2));
  FlushPostedTasks();
  EXPECT_TRUE(standalone_manager->IsPromoFetchInProgressForTesting());
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());
  EXPECT_FALSE(standalone_manager->HasCompletedStartupEvaluationForTesting());

  task_environment_.FastForwardBy(base::Seconds(1));
  preview_service_->TriggerPreviewDataCallbacks(secondary_account_.GetGaiaId(),
                                                MakePreviewData(36, 124, 15));
  EXPECT_FALSE(standalone_manager->IsPromoFetchInProgressForTesting());
  EXPECT_TRUE(standalone_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_TRUE(standalone_manager->IsPromoActiveForTesting());
  EXPECT_EQ(promo_show_count_, 1);
  standalone_manager->Shutdown();
}

TEST_F(AccountSwitchingManagerTest,
       AsyncPreviewDataFetchPopulatesCountsAndDevicePreference) {
  preview_service_->set_defer_preview_data_callbacks(true);
  EnsureTestBrowser();

  manager_->TriggerStartupEvaluationForTesting();
  EXPECT_TRUE(manager_->IsPromoFetchInProgressForTesting());
  EXPECT_FALSE(manager_->IsPromoActiveForTesting());
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  EXPECT_EQ(promo_show_count_, 0);
  EXPECT_FALSE(preview_service_->HasPendingPreviewDataCallbacks(
      primary_account_.GetGaiaId()));
  EXPECT_TRUE(preview_service_->HasPendingPreviewDataCallbacks(
      secondary_account_.GetGaiaId()));

  // A second trigger while a fetch is already in flight is ignored.
  manager_->TriggerStartupEvaluationForTesting();
  EXPECT_EQ(promo_show_count_, 0);

  // Resolve target with zero bookmarks; `target_preference` stays populated
  // from the stored switching candidate preference rather than being
  // recomputed from `target_data`.
  AccountPreviewData target_data = MakePreviewData(42, 0, 18);
  preview_service_->TriggerPreviewDataCallbacks(secondary_account_.GetGaiaId(),
                                                target_data);

  EXPECT_FALSE(manager_->IsPromoFetchInProgressForTesting());
  EXPECT_TRUE(manager_->IsPromoActiveForTesting());
  EXPECT_EQ(promo_show_count_, 1);
  EXPECT_EQ(last_promo_bubble_data_.primary_account.GetGaiaId(),
            primary_account_.GetGaiaId());
  EXPECT_EQ(last_promo_bubble_data_.target_account.GetGaiaId(),
            secondary_account_.GetGaiaId());
  EXPECT_EQ(last_promo_bubble_data_.target_counts.at(syncer::PASSWORDS), 42u);
  EXPECT_EQ(last_promo_bubble_data_.target_counts.at(syncer::BOOKMARKS), 0u);
  EXPECT_EQ(last_promo_bubble_data_.target_counts.at(syncer::AUTOFILL), 18u);
  EXPECT_EQ(
      last_promo_bubble_data_.target_preference.other_device_info.form_factor,
      sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE);
}

TEST_F(AccountSwitchingManagerTest,
       MissingPreviewDataSkipsPromoWithoutThrottling) {
  // Missing primary preview data does not block showing the promo since only
  // the target account's preview data is fetched.
  preview_service_->SetPreviewDataForAccount(primary_account_.GetGaiaId(),
                                             std::nullopt);
  EXPECT_TRUE(TriggerPromo());
  EXPECT_TRUE(manager_->IsPromoActiveForTesting());
  EXPECT_EQ(promo_show_count_, 1);
  ResolvePendingPromo(AccountSwitchingPromoResult::kNotDisplayedOther);
  EXPECT_FALSE(manager_->IsPromoActiveForTesting());

  // Synchronous failure for target skips showing the promo without throttling.
  base::HistogramTester histogram_tester;
  SetDefaultPreviewData();
  preview_service_->SetPreviewDataForAccount(secondary_account_.GetGaiaId(),
                                             std::nullopt);
  EXPECT_FALSE(TriggerPromo());
  EXPECT_FALSE(manager_->IsPromoFetchInProgressForTesting());
  EXPECT_FALSE(manager_->IsPromoActiveForTesting());
  EXPECT_EQ(promo_show_count_, 1);
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetDict(prefs::kAccountSwitchingPromoState)
                  .empty());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.Result",
      AccountSwitchingPromoResult::kNotDisplayedPreviewDataFetchFailed, 1);

  // Asynchronous failure for target cancels the pending fetch immediately
  // without showing or throttling.
  SetDefaultPreviewData();
  preview_service_->set_defer_preview_data_callbacks(true);
  EnsureTestBrowser();
  manager_->TriggerStartupEvaluationForTesting();
  ASSERT_TRUE(manager_->IsPromoFetchInProgressForTesting());

  preview_service_->TriggerPreviewDataCallbacks(secondary_account_.GetGaiaId(),
                                                std::nullopt);
  EXPECT_FALSE(manager_->IsPromoFetchInProgressForTesting());
  EXPECT_FALSE(manager_->IsPromoActiveForTesting());
  EXPECT_EQ(promo_show_count_, 1);
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetDict(prefs::kAccountSwitchingPromoState)
                  .empty());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.Result",
      AccountSwitchingPromoResult::kNotDisplayedPreviewDataFetchFailed, 2);
  histogram_tester.ExpectTotalCount("Signin.AccountSwitchingPromo.ShownCount",
                                    0);
}

TEST_F(AccountSwitchingManagerTest,
       PreviewDataFetchTimeoutCancelsWithoutThrottling) {
  base::HistogramTester histogram_tester;
  preview_service_->set_defer_preview_data_callbacks(true);
  EnsureTestBrowser();

  manager_->TriggerStartupEvaluationForTesting();
  ASSERT_TRUE(manager_->IsPromoFetchInProgressForTesting());

  task_environment_.FastForwardBy(
      AccountSwitchingManager::kPreviewDataFetchTimeout -
      base::Milliseconds(1));
  EXPECT_TRUE(manager_->IsPromoFetchInProgressForTesting());

  task_environment_.FastForwardBy(base::Milliseconds(1));
  EXPECT_FALSE(manager_->IsPromoFetchInProgressForTesting());
  EXPECT_FALSE(manager_->IsPromoActiveForTesting());
  EXPECT_EQ(promo_show_count_, 0);
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetDict(prefs::kAccountSwitchingPromoState)
                  .empty());

  // Late callback after timeout is safely ignored.
  preview_service_->TriggerPreviewDataCallbacks(secondary_account_.GetGaiaId(),
                                                MakePreviewData(36, 124, 15));
  EXPECT_FALSE(manager_->IsPromoActiveForTesting());
  EXPECT_EQ(promo_show_count_, 0);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.Result",
      AccountSwitchingPromoResult::kNotDisplayedPreviewDataFetchTimeout, 1);
}

TEST_F(AccountSwitchingManagerTest,
       BrowserClosedDuringPendingPreviewDataFetchSkipsPromo) {
  base::HistogramTester histogram_tester;
  preview_service_->set_defer_preview_data_callbacks(true);
  ScopedTestBrowser test_browser(profile_);

  manager_->TriggerStartupEvaluationForTesting();
  ASSERT_TRUE(manager_->IsPromoFetchInProgressForTesting());

  test_browser.Close();
  // Even if another browser opens before the fetch completes, the promo does
  // not switch to a different browser window.
  ScopedTestBrowser replacement_browser(profile_);

  preview_service_->TriggerPreviewDataCallbacks(secondary_account_.GetGaiaId(),
                                                MakePreviewData(36, 124, 15));

  EXPECT_FALSE(manager_->IsPromoFetchInProgressForTesting());
  EXPECT_FALSE(manager_->IsPromoActiveForTesting());
  EXPECT_EQ(promo_show_count_, 0);
  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetDict(prefs::kAccountSwitchingPromoState)
                  .empty());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.Result",
      AccountSwitchingPromoResult::kNotDisplayedNoBrowserWindow, 1);
}

TEST_F(AccountSwitchingManagerTest,
       CandidateChangedDuringPendingPreviewDataFetchSkipsPromo) {
  base::HistogramTester histogram_tester;
  preview_service_->set_defer_preview_data_callbacks(true);
  EnsureTestBrowser();

  manager_->TriggerStartupEvaluationForTesting();
  ASSERT_TRUE(manager_->IsPromoFetchInProgressForTesting());

  SetCandidate(third_account_.GetGaiaId());

  preview_service_->TriggerPreviewDataCallbacks(secondary_account_.GetGaiaId(),
                                                MakePreviewData(36, 124, 15));

  EXPECT_FALSE(manager_->IsPromoFetchInProgressForTesting());
  EXPECT_FALSE(manager_->IsPromoActiveForTesting());
  EXPECT_EQ(promo_show_count_, 0);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.Result",
      AccountSwitchingPromoResult::kNotDisplayedEligibilityChanged, 1);
}

TEST_F(AccountSwitchingManagerTest,
       ShutdownDuringPendingPreviewDataFetchCancelsCleanly) {
  base::HistogramTester histogram_tester;
  preview_service_->set_defer_preview_data_callbacks(true);
  EnsureTestBrowser();

  std::unique_ptr<AccountSwitchingManager> standalone_manager =
      CreateStandaloneManager();
  EnsureStartupEvaluationFlushed();
  ASSERT_TRUE(standalone_manager->IsPromoFetchInProgressForTesting());

  standalone_manager->Shutdown();
  EXPECT_FALSE(standalone_manager->IsPromoFetchInProgressForTesting());
  EXPECT_TRUE(standalone_manager->HasCompletedStartupEvaluationForTesting());

  // Late callback after `Shutdown()` is ignored safely.
  preview_service_->TriggerPreviewDataCallbacks(secondary_account_.GetGaiaId(),
                                                MakePreviewData(36, 124, 15));
  EXPECT_FALSE(standalone_manager->IsPromoActiveForTesting());
  EXPECT_EQ(promo_show_count_, 0);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.Result",
      AccountSwitchingPromoResult::kNotDisplayedShutdown, 1);
}

TEST_F(AccountSwitchingManagerTest,
       CompetingUiAppearingDuringPendingPreviewDataFetchSkipsPromo) {
  base::HistogramTester histogram_tester;
  preview_service_->set_defer_preview_data_callbacks(true);
  BrowserWindowInterface* browser = EnsureTestBrowser();
  testing::NiceMock<MockBrowserUserEducationInterface> user_education(browser);
  // First check in `TryShowStartupPromo()` sees no competing UI; second check
  // in `OnTargetPreviewDataFetched()` sees competing UI active and aborts.
  EXPECT_CALL(user_education, IsAnyFeaturePromoActive())
      .WillOnce(testing::Return(false))
      .WillOnce(testing::Return(true));

  manager_->TriggerStartupEvaluationForTesting();
  ASSERT_TRUE(manager_->IsPromoFetchInProgressForTesting());

  preview_service_->TriggerPreviewDataCallbacks(secondary_account_.GetGaiaId(),
                                                MakePreviewData(36, 124, 15));

  EXPECT_FALSE(manager_->IsPromoFetchInProgressForTesting());
  EXPECT_FALSE(manager_->IsPromoActiveForTesting());
  EXPECT_EQ(promo_show_count_, 0);
  EXPECT_TRUE(profile_->GetPrefs()
                  ->GetDict(prefs::kAccountSwitchingPromoState)
                  .empty());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.Result",
      AccountSwitchingPromoResult::kNotDisplayedCompetingUi, 1);
}

TEST_F(AccountSwitchingManagerTest,
       StartupDoesNotPrefetchWhileWaitingForOngoingRefresh) {
  ClearCandidate();
  preview_service_->set_defer_switching_account_requests(true);
  preview_service_->set_defer_preview_data_callbacks(true);
  ScopedTestBrowser test_browser(profile_);

  // 1. Waiting for an in-flight refresh that returns no candidate never
  // triggers `GetPreviewDataForAccount()` prefetches.
  auto manager_no_candidate = CreateStandaloneManager();
  ASSERT_TRUE(preview_service_->HasPendingSwitchingAccountRequests());
  EXPECT_FALSE(preview_service_->HasPendingPreviewDataCallbacks(
      primary_account_.GetGaiaId()));
  EXPECT_FALSE(preview_service_->HasPendingPreviewDataCallbacks(
      secondary_account_.GetGaiaId()));

  task_environment_.FastForwardBy(base::Seconds(1));
  preview_service_->RunPendingSwitchingAccountRequests(std::nullopt);
  EXPECT_TRUE(manager_no_candidate->HasCompletedStartupEvaluationForTesting());
  EXPECT_FALSE(preview_service_->HasPendingPreviewDataCallbacks(
      primary_account_.GetGaiaId()));
  EXPECT_FALSE(preview_service_->HasPendingPreviewDataCallbacks(
      secondary_account_.GetGaiaId()));
  manager_no_candidate->Shutdown();

  // 2. Waiting for an in-flight refresh that succeeds triggers a prefetch only
  // for the target account after an eligible candidate is confirmed.
  auto manager_with_candidate = CreateStandaloneManager();
  ASSERT_TRUE(preview_service_->HasPendingSwitchingAccountRequests());
  EXPECT_FALSE(preview_service_->HasPendingPreviewDataCallbacks(
      primary_account_.GetGaiaId()));
  EXPECT_FALSE(preview_service_->HasPendingPreviewDataCallbacks(
      secondary_account_.GetGaiaId()));

  task_environment_.FastForwardBy(base::Seconds(1));
  preview_service_->RunPendingSwitchingAccountRequests(
      MakePreference(secondary_account_.GetGaiaId()));
  EXPECT_FALSE(preview_service_->HasPendingPreviewDataCallbacks(
      primary_account_.GetGaiaId()));
  EXPECT_TRUE(preview_service_->HasPendingPreviewDataCallbacks(
      secondary_account_.GetGaiaId()));
  manager_with_candidate->Shutdown();
}

TEST_F(AccountSwitchingManagerTest,
       InProfileSwitchShowsConfirmationBubbleOnPromoBrowser) {
  std::vector<BrowserWindowInterface*> confirmation_browsers;
  AccountSwitchingManager::ShowConfirmationBubbleCallback
      confirmation_callback =
          base::BindLambdaForTesting([&](BrowserWindowInterface* browser) {
            confirmation_browsers.push_back(browser);
          });
  auto confirmation_override =
      AccountSwitchingManager::SetShowConfirmationBubbleCallbackForTesting(
          &confirmation_callback);

  // 1. Failed in-profile switch does not show the confirmation bubble.
  base::HistogramTester histogram_tester;
  {
    ASSERT_TRUE(TriggerPromo());
    signin_util::ScopedForceSigninSetterForTesting force_signin(true);
    ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
    FlushPostedTasks();
    EXPECT_TRUE(confirmation_browsers.empty());
    histogram_tester.ExpectTotalCount(
        "Signin.AccountSwitchingPromo.ConfirmationBubble.Event", 0);
  }

  // 2. Successful in-profile switch posts confirmation on the promo's browser
  // window (not synchronously inside `OnPromoResult`).
  BrowserWindowInterface* promo_browser = EnsureTestBrowser();
  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  EXPECT_TRUE(confirmation_browsers.empty());
  FlushPostedTasks();
  EXPECT_THAT(confirmation_browsers, testing::ElementsAre(promo_browser));
  confirmation_browsers.clear();

  // 3. Profile Menu switch-back does not trigger the confirmation bubble.
  ASSERT_TRUE(manager_->SwitchBackAccount());
  FlushPostedTasks();
  EXPECT_TRUE(confirmation_browsers.empty());

  // 4. If the promo browser closes before the posted confirmation task runs,
  // falls back to another eligible normal browser window.
  SetCandidate(third_account_.GetGaiaId());
  task_environment_.AdvanceClock(
      AccountSwitchingManager::kPrimaryAccountSigninGracePeriod);
  ScopedTestBrowser fallback_browser(profile_);
  ASSERT_TRUE(TriggerPromo());
  ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
  default_test_browser_->Close();
  FlushPostedTasks();
  EXPECT_THAT(confirmation_browsers,
              testing::ElementsAre(fallback_browser.browser()));
  confirmation_browsers.clear();

  // 5. If the primary account changes before the posted task runs, skips
  // showing the stale confirmation bubble and records `kNotDisplayed`.
  SetCandidate(secondary_account_.GetGaiaId());
  task_environment_.AdvanceClock(
      AccountSwitchingManager::kPrimaryAccountSigninGracePeriod);
  ASSERT_TRUE(TriggerPromo());
  ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
  SwitchPrimaryAccountInProfile(primary_account_);
  FlushPostedTasks();
  EXPECT_TRUE(confirmation_browsers.empty());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.ConfirmationBubble.Event",
      AccountSwitchingConfirmationBubbleEvent::kNotDisplayed, 1);

  // 6. If no eligible browser window remains when the posted task runs, skips
  // showing the confirmation bubble and records `kNotDisplayed`.
  SetCandidate(fourth_account_.GetGaiaId());
  task_environment_.AdvanceClock(
      AccountSwitchingManager::kPrimaryAccountSigninGracePeriod);
  ASSERT_TRUE(TriggerPromo());
  ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
  fallback_browser.Close();
  FlushPostedTasks();
  EXPECT_TRUE(confirmation_browsers.empty());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.ConfirmationBubble.Event",
      AccountSwitchingConfirmationBubbleEvent::kNotDisplayed, 2);

  // 7. Shutting down before the posted confirmation task runs records
  // `kNotDisplayed` and does not show the bubble.
  ScopedTestBrowser shutdown_browser(profile_);
  SetCandidate(secondary_account_.GetGaiaId());
  task_environment_.AdvanceClock(
      AccountSwitchingManager::kPrimaryAccountSigninGracePeriod);
  auto standalone_manager = CreateStandaloneManager();
  ASSERT_TRUE(TriggerPromo(standalone_manager.get()));
  ResolvePendingPromo(AccountSwitchingPromoResult::kAccepted);
  standalone_manager->Shutdown();
  FlushPostedTasks();
  EXPECT_TRUE(confirmation_browsers.empty());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.ConfirmationBubble.Event",
      AccountSwitchingConfirmationBubbleEvent::kNotDisplayed, 3);
}

TEST_F(AccountSwitchingManagerNewProfileArmTest,
       NewProfileCreatedShowsConfirmationBubbleOnNewBrowser) {
  std::vector<BrowserWindowInterface*> confirmation_browsers;
  AccountSwitchingManager::ShowConfirmationBubbleCallback
      confirmation_callback =
          base::BindLambdaForTesting([&](BrowserWindowInterface* browser) {
            confirmation_browsers.push_back(browser);
          });
  auto confirmation_override =
      AccountSwitchingManager::SetShowConfirmationBubbleCallbackForTesting(
          &confirmation_callback);

  AccountSwitchingProfileCreationCallback creation_callback;
  manager_->SetNewProfileCreationCallbackForTesting(base::BindLambdaForTesting(
      [&](const CoreAccountId&,
          AccountSwitchingProfileCreationCallback callback) {
        creation_callback = std::move(callback);
      }));

  TestingProfile* new_profile = profile_manager_.CreateTestingProfile(
      "NewProfileForConfirmation", IdentityTestEnvironmentProfileAdaptor::
                                       GetIdentityTestEnvironmentFactories());
  IdentityTestEnvironmentProfileAdaptor new_profile_adaptor(new_profile);

  // 1. Completing with a usable new browser and matching primary account
  // triggers the confirmation bubble in `new_browser`.
  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(creation_callback);
  new_profile_adaptor.identity_test_env()->MakePrimaryAccountAvailable(
      secondary_account_.GetEmail(), ConsentLevel::kSignin);
  ScopedTestBrowser new_browser(new_profile);
  std::exchange(creation_callback, {})
      .Run(AccountSwitchingProfileCreationResult(
          new_profile->GetWeakPtr(), new_browser.browser()->GetWeakPtr()));
  EXPECT_THAT(confirmation_browsers,
              testing::ElementsAre(new_browser.browser()));
  confirmation_browsers.clear();

  // 2. Completing with a null `new_browser` (e.g. window closed mid-FRE) does
  // not trigger confirmation and records `kNotDisplayed`.
  base::HistogramTester histogram_tester;
  SetCandidate(third_account_.GetGaiaId());
  task_environment_.AdvanceClock(AccountSwitchingManager::kPostSwitchCooldown);
  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(creation_callback);
  std::exchange(creation_callback, {})
      .Run(AccountSwitchingProfileCreationResult(new_profile->GetWeakPtr(),
                                                 nullptr));
  EXPECT_TRUE(confirmation_browsers.empty());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.ConfirmationBubble.Event",
      AccountSwitchingConfirmationBubbleEvent::kNotDisplayed, 1);

  // 3. Completing when `new_profile`'s primary account no longer matches the
  // target account (e.g. signed out during FRE) does not trigger confirmation
  // and records `kNotDisplayed`.
  SetCandidate(fourth_account_.GetGaiaId());
  task_environment_.AdvanceClock(AccountSwitchingManager::kPostSwitchCooldown);
  new_profile_adaptor.identity_test_env()->ClearPrimaryAccount();
  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(creation_callback);
  std::exchange(creation_callback, {})
      .Run(AccountSwitchingProfileCreationResult(
          new_profile->GetWeakPtr(), new_browser.browser()->GetWeakPtr()));
  EXPECT_TRUE(confirmation_browsers.empty());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.ConfirmationBubble.Event",
      AccountSwitchingConfirmationBubbleEvent::kNotDisplayed, 2);
}

TEST_F(AccountSwitchingManagerTest,
       IneligibleWhenPrimaryAccountHasSyncConsent) {
  ASSERT_TRUE(manager_->CanShowPromoForTesting());

  identity_test_env()->SetPrimaryAccount(primary_account_.GetEmail(),
                                         ConsentLevel::kSync);
  ASSERT_TRUE(identity_test_env()->identity_manager()->HasPrimaryAccount(
      ConsentLevel::kSync));

  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  EXPECT_FALSE(TriggerPromo());

  // Cold startup short-circuits in `EvaluatePreliminaryPromoChecks()` without
  // waiting on `AccountPreviewDataService`.
  preview_service_->set_defer_switching_account_requests(true);
  base::HistogramTester histogram_tester;
  auto startup_manager = CreateStandaloneManager(profile_);
  EXPECT_TRUE(startup_manager->HasCompletedStartupEvaluationForTesting());
  EXPECT_FALSE(preview_service_->HasPendingSwitchingAccountRequests());
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountSwitchingPromo.ShouldShowResult",
      AccountSwitchingPromoShouldShowResult::kPrimaryAccountHasSyncConsent, 1);
  startup_manager->Shutdown();

  // `SkipCooldown` never bypasses the `ConsentLevel::kSync` exclusion.
  base::test::ScopedFeatureList skip_cooldown_list;
  skip_cooldown_list.InitWithFeaturesAndParameters(
      {{switches::kEnableAccountPreviewData, {}},
       {switches::kEnableAccountPreviewSwitchingAccount,
        {{"AccountPreviewSwitchingAccountDesktopArm", "in_profile_switch"},
         {"SkipCooldown", "true"}}}},
      {});
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  EXPECT_FALSE(TriggerPromo());
}

TEST_F(AccountSwitchingManagerNewProfileArmTest,
       IneligibleWhenPrimaryAccountHasSyncConsent) {
  ASSERT_TRUE(manager_->CanShowPromoForTesting());

  identity_test_env()->SetPrimaryAccount(primary_account_.GetEmail(),
                                         ConsentLevel::kSync);
  ASSERT_TRUE(identity_test_env()->identity_manager()->HasPrimaryAccount(
      ConsentLevel::kSync));

  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  EXPECT_FALSE(TriggerPromo());

  // `SkipCooldown` never bypasses the `ConsentLevel::kSync` exclusion in Arm 2.
  base::test::ScopedFeatureList skip_cooldown_list;
  InitNewProfileArm(skip_cooldown_list, /*skip_cooldown=*/true);
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  EXPECT_FALSE(TriggerPromo());
}

TEST_F(AccountSwitchingManagerTest,
       IneligibleWhenPrimaryAccountHasSyncErrorAndRecovers) {
  ASSERT_TRUE(manager_->CanShowPromoForTesting());

  sync_service_->SetTrustedVaultKeyRequired(true);
  ASSERT_NE(sync_service_->GetUserActionableError(),
            syncer::SyncService::UserActionableError::kNone);
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  EXPECT_FALSE(TriggerPromo());
  ExpectStartupShouldShowResult(
      AccountSwitchingPromoShouldShowResult::kPrimaryAccountSyncError);

  // Recovers once the Sync actionable error clears.
  sync_service_->SetTrustedVaultKeyRequired(false);
  ASSERT_EQ(sync_service_->GetUserActionableError(),
            syncer::SyncService::UserActionableError::kNone);
  EXPECT_TRUE(manager_->CanShowPromoForTesting());

  // After switching, a temporary Sync actionable error hides the Profile Menu
  // switch-back row without permanently clearing the switch-back window.
  ShowAndResolvePromo(AccountSwitchingPromoResult::kAccepted);
  ASSERT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());
  ASSERT_TRUE(manager_->GetSwitchBackTargetAccount().has_value());

  sync_service_->SetTrustedVaultKeyRequired(true);
  EXPECT_EQ(manager_->GetSwitchBackTargetAccount(), std::nullopt);
  EXPECT_FALSE(manager_->SwitchBackAccount());
  EXPECT_TRUE(manager_->IsSwitchBackWindowActiveForTesting());

  sync_service_->SetTrustedVaultKeyRequired(false);
  EXPECT_TRUE(manager_->GetSwitchBackTargetAccount().has_value());
}

TEST_F(AccountSwitchingManagerNewProfileArmTest,
       IneligibleWhenPrimaryAccountHasSyncErrorAndAllowsArm1OnlyRestrictions) {
  ASSERT_TRUE(manager_->CanShowPromoForTesting());

  // Sync actionable error blocks Arm 2 as well.
  sync_service_->SetTrustedVaultKeyRequired(true);
  ASSERT_NE(sync_service_->GetUserActionableError(),
            syncer::SyncService::UserActionableError::kNone);
  EXPECT_FALSE(manager_->CanShowPromoForTesting());
  EXPECT_FALSE(TriggerPromo());

  sync_service_->SetTrustedVaultKeyRequired(false);
  EXPECT_TRUE(manager_->CanShowPromoForTesting());

  // Arm-1-only in-profile restrictions (force sign-in, sign-out disallowed) do
  // not block Arm 2 new-profile switching.
  {
    signin_util::ScopedForceSigninSetterForTesting force_signin(true);
    EXPECT_TRUE(manager_->CanShowPromoForTesting());
  }
  SigninClient* signin_client =
      ChromeSigninClientFactory::GetForProfile(profile_);
  ASSERT_NE(signin_client, nullptr);
  base::ScopedClosureRunner reset_signout(base::BindLambdaForTesting([&]() {
    signin_client->set_is_clear_primary_account_allowed_for_testing(
        SigninClient::SignoutDecision::ALLOW);
  }));
  signin_client->set_is_clear_primary_account_allowed_for_testing(
      SigninClient::SignoutDecision::CLEAR_PRIMARY_ACCOUNT_DISALLOWED);
  EXPECT_TRUE(manager_->CanShowPromoForTesting());
}

}  // namespace

}  // namespace signin
