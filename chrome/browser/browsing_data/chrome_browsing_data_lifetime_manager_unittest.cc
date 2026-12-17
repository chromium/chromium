// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browsing_data/chrome_browsing_data_lifetime_manager.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/browsing_data/chrome_browsing_data_lifetime_manager_factory.h"
#include "chrome/browser/browsing_data/chrome_browsing_data_remover_constants.h"
#include "chrome/browser/signin/signin_util.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/trusted_vault/trusted_vault_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/browsing_data/core/pref_names.h"
#include "components/keep_alive_registry/keep_alive_registry.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/sync/base/pref_names.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync/test/test_sync_user_settings.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/browser/browsing_data_filter_builder.h"
#include "content/public/browser/browsing_data_remover.h"
#include "content/public/browser/browsing_data_remover_delegate.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_browsing_data_remover_delegate.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "base/feature_list.h"
#include "base/metrics/field_trial.h"
#include "base/test/metrics/histogram_tester.h"
#include "chrome/browser/browsing_data/chrome_browsing_data_lifetime_manager_delegate.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chromeos/ash/components/dbus/session_manager/session_manager_client.h"
#include "chromeos/ash/components/login/session/session_termination_manager.h"
#include "third_party/cros_system_api/dbus/login_manager/dbus-constants.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace {

class FailingBrowsingDataRemoverDelegate
    : public content::MockBrowsingDataRemoverDelegate {
 public:
  explicit FailingBrowsingDataRemoverDelegate(uint64_t failed_data_types)
      : failed_data_types_(failed_data_types) {}

  void RemoveEmbedderData(
      const base::Time& delete_begin,
      const base::Time& delete_end,
      uint64_t remove_mask,
      content::BrowsingDataFilterBuilder* filter_builder,
      uint64_t origin_type_mask,
      base::OnceCallback<void(uint64_t)> callback) override {
    content::MockBrowsingDataRemoverDelegate::RemoveEmbedderData(
        delete_begin, delete_end, remove_mask, filter_builder, origin_type_mask,
        base::DoNothing());
    std::move(callback).Run(failed_data_types_);
  }

 private:
  const uint64_t failed_data_types_;
};

std::unique_ptr<KeyedService> CreateTestSyncService(
    content::BrowserContext* context) {
  return std::make_unique<syncer::TestSyncService>();
}

#if BUILDFLAG(IS_CHROMEOS)
std::optional<base::test::ScopedFeatureList> MaybeEnableChromeOSDeferral(
    bool enable) {
  std::optional<base::test::ScopedFeatureList> feature_list;
  if (enable) {
    feature_list.emplace(
        browsing_data::kDeferClearBrowsingDataOnExitDuringChromeOSShutdown);
  }
  return feature_list;
}
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace

TEST(ChromeBrowsingDataLifetimeManager, ScheduledRemovalWithSyncDisabled) {
  content::BrowserTaskEnvironment browser_task_environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingProfile::Builder builder;
  builder.SetIsNewProfile(true);
  auto testing_profile = builder.Build();
  testing_profile->GetPrefs()->Set(syncer::prefs::internal::kSyncManaged,
                                   base::Value(true));

  content::MockBrowsingDataRemoverDelegate delegate;
  auto* remover = testing_profile->GetBrowsingDataRemover();
  remover->SetEmbedderDelegate(&delegate);
  static constexpr char kPref[] =
      R"([{"time_to_live_in_hours": 1, "data_types":["cached_images_and_files",
      "site_settings"]}, {"time_to_live_in_hours": 2, "data_types":
      ["cookies_and_other_site_data", "hosted_app_data"]},
      {"time_to_live_in_hours": 3, "data_types":["browsing_history",
      "download_history", "password_signin", "autofill"]}])";
  uint64_t remove_mask_1_filterable =
      content::BrowsingDataRemover::DATA_TYPE_CACHE;
  uint64_t remove_mask_1_unfilterable =
      chrome_browsing_data_remover::DATA_TYPE_CONTENT_SETTINGS;
  uint64_t remove_mask_2 = chrome_browsing_data_remover::DATA_TYPE_SITE_DATA;
  uint64_t origin_mask_2 =
      content::BrowsingDataRemover::ORIGIN_TYPE_UNPROTECTED_WEB |
      content::BrowsingDataRemover::ORIGIN_TYPE_PROTECTED_WEB;
  uint64_t remove_mask_3_filterable =
      content::BrowsingDataRemover::DATA_TYPE_DOWNLOADS;
  uint64_t remove_mask_3_unfilterable =
      chrome_browsing_data_remover::DATA_TYPE_HISTORY |
      chrome_browsing_data_remover::DATA_TYPE_PASSWORDS |
      chrome_browsing_data_remover::DATA_TYPE_FORM_DATA;

  base::Time current_time = base::Time::Now();
  base::Time delete_start_time = base::Time::Min();

  // delete data up until the `time_to_live_in_hours` for every type.
  base::Time delete_end_time_1 = current_time - base::Hours(1);
  base::Time delete_end_time_2 = current_time - base::Hours(2);
  base::Time delete_end_time_3 = current_time - base::Hours(3);

  // Each scheduled removal is called once the prefs are set.
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_1, remove_mask_1_filterable, 0);
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_1, remove_mask_1_unfilterable, 0);
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_2, remove_mask_2, origin_mask_2);
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_3, remove_mask_3_filterable, 0);
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_3, remove_mask_3_unfilterable, 0);

  testing_profile->GetPrefs()->Set(
      browsing_data::prefs::kBrowsingDataLifetime,
      *base::JSONReader::Read(kPref, base::JSON_PARSE_CHROMIUM_EXTENSIONS));
  browser_task_environment.RunUntilIdle();
  delegate.VerifyAndClearExpectations();

  // Data will be cleared after another 30 minutes.
  delete_end_time_1 += base::Minutes(30);
  delete_end_time_2 += base::Minutes(30);
  delete_end_time_3 += base::Minutes(30);

  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_1, remove_mask_1_filterable, 0);
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_1, remove_mask_1_unfilterable, 0);
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_2, remove_mask_2, origin_mask_2);
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_3, remove_mask_3_filterable, 0);
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_3, remove_mask_3_unfilterable, 0);

  // Data will be cleared after another 30 minutes.
  delete_end_time_1 += base::Minutes(30);
  delete_end_time_2 += base::Minutes(30);
  delete_end_time_3 += base::Minutes(30);

  // Each scheduled removal is called once every 30 minutes.
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_1, remove_mask_1_filterable, 0);
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_1, remove_mask_1_unfilterable, 0);
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_2, remove_mask_2, origin_mask_2);
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_3, remove_mask_3_filterable, 0);
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_3, remove_mask_3_unfilterable, 0);

  browser_task_environment.FastForwardBy(base::Hours(1));
  delegate.VerifyAndClearExpectations();
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST(ChromeBrowsingDataLifetimeManager,
     ScheduledRemovalWithBrowserSigninDisabled) {
  signin_util::ResetForceSigninForTesting();
  content::BrowserTaskEnvironment browser_task_environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingProfile::Builder builder;
  builder.SetIsNewProfile(true);
  auto testing_profile = builder.Build();

  content::MockBrowsingDataRemoverDelegate delegate;
  auto* remover = testing_profile->GetBrowsingDataRemover();
  remover->SetEmbedderDelegate(&delegate);
  static constexpr char kPref[] =
      R"([{"time_to_live_in_hours": 1, "data_types":["cached_images_and_files",
      "site_settings"]}, {"time_to_live_in_hours": 2, "data_types":
      ["cookies_and_other_site_data", "hosted_app_data"]}])";

  uint64_t remove_mask_1_filterable =
      content::BrowsingDataRemover::DATA_TYPE_CACHE;
  uint64_t remove_mask_1_unfilterable =
      chrome_browsing_data_remover::DATA_TYPE_CONTENT_SETTINGS;
  uint64_t remove_mask_2 = chrome_browsing_data_remover::DATA_TYPE_SITE_DATA;
  uint64_t origin_mask_2 =
      content::BrowsingDataRemover::ORIGIN_TYPE_UNPROTECTED_WEB |
      content::BrowsingDataRemover::ORIGIN_TYPE_PROTECTED_WEB;

  base::Time current_time = base::Time::Now();
  base::Time delete_start_time = base::Time::Min();

  // delete data up until the `time_to_live_in_hours` for every type.
  base::Time delete_end_time_1 = current_time - base::Hours(1);
  base::Time delete_end_time_2 = current_time - base::Hours(2);

  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_1, remove_mask_1_filterable, 0);
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_1, remove_mask_1_unfilterable, 0);
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_2, remove_mask_2, origin_mask_2);

  // If browser sign in is disabled, the scheduled deletions should proceed as
  // usual.
  testing_profile->GetPrefs()->Set(prefs::kSigninAllowed, base::Value(false));

  testing_profile->GetPrefs()->Set(
      browsing_data::prefs::kBrowsingDataLifetime,
      *base::JSONReader::Read(kPref, base::JSON_PARSE_CHROMIUM_EXTENSIONS));

  // Delete until 30 minutes from current delete end time because a task is
  // scheduled for 30 minutes from now.
  // Doing `delete_start_time` - 1 hour + 30 minutes is written in an expanded
  // form for better understanding.
  delete_end_time_1 += base::Minutes(30);
  delete_end_time_2 += base::Minutes(30);

  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_1, remove_mask_1_filterable, 0);
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_1, remove_mask_1_unfilterable, 0);
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_2, remove_mask_2, origin_mask_2);

  // Data will be cleared after another 30 minutes.
  delete_end_time_1 += base::Minutes(30);
  delete_end_time_2 += base::Minutes(30);

  // Each scheduled removal is called once every 30 minutes.
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_1, remove_mask_1_filterable, 0);
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_1, remove_mask_1_unfilterable, 0);
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_2, remove_mask_2, origin_mask_2);

  browser_task_environment.FastForwardBy(base::Hours(1));
  delegate.VerifyAndClearExpectations();
}
#endif

TEST(ChromeBrowsingDataLifetimeManager,
     ScheduledRemovalWithBrowserSyncTypeDisabled) {
  signin_util::ResetForceSigninForTesting();
  content::BrowserTaskEnvironment browser_task_environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingProfile::Builder builder;
  builder.SetIsNewProfile(true);
  builder.AddTestingFactory(TrustedVaultServiceFactory::GetInstance(),
                            TrustedVaultServiceFactory::GetDefaultFactory());
  builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                            base::BindRepeating(&CreateTestSyncService));

  auto testing_profile = builder.Build();
  syncer::TestSyncService* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(testing_profile.get()));

  content::MockBrowsingDataRemoverDelegate delegate;
  auto* remover = testing_profile->GetBrowsingDataRemover();
  remover->SetEmbedderDelegate(&delegate);
  static constexpr char kPref[] =
      R"([{"time_to_live_in_hours": 1, "data_types":["cached_images_and_files",
      "site_settings"]}, {"time_to_live_in_hours": 2, "data_types":
      ["cookies_and_other_site_data", "hosted_app_data"]}])";

  uint64_t remove_mask_1_filterable =
      content::BrowsingDataRemover::DATA_TYPE_CACHE;
  uint64_t remove_mask_1_unfilterable =
      chrome_browsing_data_remover::DATA_TYPE_CONTENT_SETTINGS;
  uint64_t remove_mask_2 = chrome_browsing_data_remover::DATA_TYPE_SITE_DATA;
  uint64_t origin_mask_2 =
      content::BrowsingDataRemover::ORIGIN_TYPE_UNPROTECTED_WEB |
      content::BrowsingDataRemover::ORIGIN_TYPE_PROTECTED_WEB;

  // Sync is enabled, so no deletion should be made.
  testing_profile->GetPrefs()->Set(
      browsing_data::prefs::kBrowsingDataLifetime,
      *base::JSONReader::Read(kPref, base::JSON_PARSE_CHROMIUM_EXTENSIONS));
  browser_task_environment.RunUntilIdle();
  delegate.VerifyAndClearExpectations();

  // If required sync types get disabled by policy, the scheduled deletions
  // should proceed as usual.
  auto* settings = sync_service->GetUserSettings();
  settings->SetSelectedType(syncer::UserSelectableType::kPreferences,
                            /*is_type_on=*/false);
  settings->SetSelectedType(syncer::UserSelectableType::kCookies,
                            /*is_type_on=*/false);
  settings->SetTypeIsManagedByPolicy(syncer::UserSelectableType::kPreferences,
                                     /*is_managed=*/true);
  settings->SetTypeIsManagedByPolicy(syncer::UserSelectableType::kCookies,
                                     /*is_managed=*/true);

  base::Time current_time = base::Time::Now();
  base::Time delete_start_time = base::Time::Min();

  // Delete until 30 minutes from current delete end time because a task is
  // scheduled for 30 minutes from now.
  // Doing `delete_start_time` - 1 hour + 30 minutes is written in an expanded
  // form for better understanding.
  base::Time delete_end_time_1 =
      current_time - base::Hours(1) + base::Minutes(30);
  base::Time delete_end_time_2 =
      current_time - base::Hours(2) + base::Minutes(30);

  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_1, remove_mask_1_filterable, 0);
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_1, remove_mask_1_unfilterable, 0);
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_2, remove_mask_2, origin_mask_2);

  // Data will be cleared after another 30 minutes.
  delete_end_time_1 += base::Minutes(30);
  delete_end_time_2 += base::Minutes(30);

  // Each scheduled removal is called once every 30 minutes.
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_1, remove_mask_1_filterable, 0);
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_1, remove_mask_1_unfilterable, 0);
  delegate.ExpectCallDontCareAboutFilterBuilder(
      delete_start_time, delete_end_time_2, remove_mask_2, origin_mask_2);

  browser_task_environment.FastForwardBy(base::Hours(1));
  delegate.VerifyAndClearExpectations();
}

class ChromeBrowsingDataLifetimeManagerOnExitTest : public testing::Test {
 public:
#if BUILDFLAG(IS_CHROMEOS)
  explicit ChromeBrowsingDataLifetimeManagerOnExitTest(
      bool enable_cros_deferral = false)
      : feature_list_(MaybeEnableChromeOSDeferral(enable_cros_deferral)) {}
#else
  ChromeBrowsingDataLifetimeManagerOnExitTest() = default;
#endif  // BUILDFLAG(IS_CHROMEOS)

  void SetUp() override {
    SetDelegate(std::make_unique<content::MockBrowsingDataRemoverDelegate>());
  }

  void TearDown() override { ResetProfile(); }

 protected:
  void SetDelegate(
      std::unique_ptr<content::MockBrowsingDataRemoverDelegate> delegate) {
    ResetProfile();
    delegate_ = std::move(delegate);
    TestingProfile::Builder builder;
    builder.SetIsNewProfile(true);
    profile_ = builder.Build();
    profile_->GetPrefs()->Set(
        browsing_data::prefs::kClearBrowsingDataOnExitList,
        *base::JSONReader::Read(R"(["browsing_history"])",
                                base::JSON_PARSE_CHROMIUM_EXTENSIONS));
    profile_->GetBrowsingDataRemover()->SetEmbedderDelegate(delegate_.get());
    manager_ =
        ChromeBrowsingDataLifetimeManagerFactory::GetForProfile(profile_.get());
    ASSERT_TRUE(manager_);
  }

  void ExpectHistoryDeletion() {
    delegate_->ExpectCallDontCareAboutFilterBuilder(
        base::Time(), base::Time::Max(),
        chrome_browsing_data_remover::DATA_TYPE_HISTORY, 0);
  }

  base::OnceClosure StartAndPauseOnExitDeletion(bool keep_browser_alive) {
    auto* remover = profile_->GetBrowsingDataRemover();
    base::OnceClosure continue_to_completion;
    base::RunLoop run_loop;
    remover->SetWouldCompleteCallbackForTesting(base::BindLambdaForTesting(
        [&continue_to_completion, &run_loop](base::OnceClosure callback) {
          continue_to_completion = std::move(callback);
          run_loop.Quit();
        }));
    base::ScopedClosureRunner clear_callback(base::BindOnce(
        &content::BrowsingDataRemover::SetWouldCompleteCallbackForTesting,
        base::Unretained(remover), base::NullCallback()));
    manager_->ClearBrowsingDataForOnExitPolicy(keep_browser_alive);
    run_loop.Run();
    return continue_to_completion;
  }

  void RunOnExitDeletionToCompletion(bool keep_browser_alive) {
    base::OnceClosure continue_to_completion =
        StartAndPauseOnExitDeletion(keep_browser_alive);
    ASSERT_TRUE(continue_to_completion);
    std::move(continue_to_completion).Run();
  }

  bool IsDeletionPending() const {
    return profile_->GetPrefs()->GetBoolean(
        browsing_data::prefs::kClearBrowsingDataOnExitDeletionPending);
  }

  void ResetProfile() {
    manager_ = nullptr;
    if (profile_) {
      profile_->GetBrowsingDataRemover()->SetWouldCompleteCallbackForTesting(
          base::NullCallback());
      profile_.reset();
    }
  }

#if BUILDFLAG(IS_CHROMEOS)
  // Initialized before `browser_task_environment_` so worker threads observe
  // the feature state from startup.
  std::optional<base::test::ScopedFeatureList> feature_list_;
#endif  // BUILDFLAG(IS_CHROMEOS)
  content::BrowserTaskEnvironment browser_task_environment_;
  // Declared before `profile_` so `delegate_` outlives `BrowsingDataRemover`.
  std::unique_ptr<content::MockBrowsingDataRemoverDelegate> delegate_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<ChromeBrowsingDataLifetimeManager> manager_ = nullptr;
};

TEST_F(ChromeBrowsingDataLifetimeManagerOnExitTest,
       StartupClearsPendingPrefOnSuccess) {
  ExpectHistoryDeletion();
  base::OnceClosure continue_to_completion =
      StartAndPauseOnExitDeletion(/*keep_browser_alive=*/false);
  ASSERT_TRUE(continue_to_completion);
  EXPECT_FALSE(KeepAliveRegistry::GetInstance()->IsOriginRegistered(
      KeepAliveOrigin::BROWSING_DATA_LIFETIME_MANAGER));
  EXPECT_TRUE(IsDeletionPending());

  std::move(continue_to_completion).Run();
  delegate_->VerifyAndClearExpectations();
  EXPECT_FALSE(IsDeletionPending());
}

TEST_F(ChromeBrowsingDataLifetimeManagerOnExitTest,
       KeepAliveRegisteredUntilCompletion) {
  ExpectHistoryDeletion();
  base::OnceClosure continue_to_completion =
      StartAndPauseOnExitDeletion(/*keep_browser_alive=*/true);
  ASSERT_TRUE(continue_to_completion);
  EXPECT_TRUE(KeepAliveRegistry::GetInstance()->IsOriginRegistered(
      KeepAliveOrigin::BROWSING_DATA_LIFETIME_MANAGER));
  EXPECT_TRUE(IsDeletionPending());

  std::move(continue_to_completion).Run();
  delegate_->VerifyAndClearExpectations();
  EXPECT_FALSE(KeepAliveRegistry::GetInstance()->IsOriginRegistered(
      KeepAliveOrigin::BROWSING_DATA_LIFETIME_MANAGER));
  EXPECT_FALSE(IsDeletionPending());
}

TEST_F(ChromeBrowsingDataLifetimeManagerOnExitTest,
       PreservesPendingPrefOnFailure) {
  ASSERT_NO_FATAL_FAILURE(
      SetDelegate(std::make_unique<FailingBrowsingDataRemoverDelegate>(
          chrome_browsing_data_remover::DATA_TYPE_HISTORY)));

  // Both last-window-close (`keep_browser_alive=true`) deletions and startup
  // retries preserve the pending pref when any data type fails.
  ExpectHistoryDeletion();
  RunOnExitDeletionToCompletion(/*keep_browser_alive=*/true);
  delegate_->VerifyAndClearExpectations();
  EXPECT_TRUE(IsDeletionPending());

  ExpectHistoryDeletion();
  RunOnExitDeletionToCompletion(/*keep_browser_alive=*/false);
  delegate_->VerifyAndClearExpectations();
  EXPECT_TRUE(IsDeletionPending());
}

TEST_F(ChromeBrowsingDataLifetimeManagerOnExitTest,
       SurvivesScheduledRemovalSettingsUpdate) {
  ExpectHistoryDeletion();
  base::OnceClosure continue_to_completion =
      StartAndPauseOnExitDeletion(/*keep_browser_alive=*/false);
  ASSERT_TRUE(continue_to_completion);

  // Updating `kBrowsingDataLifetime` runs `UpdateScheduledRemovalSettings()`
  // and invalidates `weak_ptr_factory_`, which must not cancel the in-flight
  // on-exit completion callback bound to `on_exit_deletion_weak_ptr_factory_`.
  static constexpr char kScheduledPref[] =
      R"([{"time_to_live_in_hours": 0,)"
      R"( "data_types": ["cached_images_and_files"]}])";
  profile_->GetPrefs()->Set(
      browsing_data::prefs::kBrowsingDataLifetime,
      *base::JSONReader::Read(kScheduledPref,
                              base::JSON_PARSE_CHROMIUM_EXTENSIONS));

  std::move(continue_to_completion).Run();
  delegate_->VerifyAndClearExpectations();
  EXPECT_FALSE(IsDeletionPending());
}

TEST_F(ChromeBrowsingDataLifetimeManagerOnExitTest,
       ProfileDestroyedWithQueuedDeletion) {
  ExpectHistoryDeletion();
  base::OnceClosure continue_to_completion =
      StartAndPauseOnExitDeletion(/*keep_browser_alive=*/false);
  ASSERT_TRUE(continue_to_completion);

  // Destroying the profile while a startup deletion is still queued causes
  // `~BrowsingDataRemoverImpl()` to notify observers from inside
  // `~BrowserContextImpl()`, after `BrowserContext::impl_` is null. This must
  // not crash when `OnBrowsingDataRemoverDone()` runs during profile
  // destruction.
  ResetProfile();
  delegate_->VerifyAndClearExpectations();
}

TEST_F(ChromeBrowsingDataLifetimeManagerOnExitTest,
       AfterProfileShutdownStarted) {
  // `ProfileDestroyer` fires `MaybeSendDestroyedNotification()` before
  // `~ProfileImpl()` runs `Shutdown()`. Creating an observer in that window
  // must not register on `Profile::observers_` (where
  // `OnProfileWillBeDestroyed` will never fire again).
  // `BrowsingDataRemoverImpl::RemoveImpl()` also skips `embedder_delegate_`
  // once `ShutdownStarted()` is true.
  profile_->MaybeSendDestroyedNotification();
  ASSERT_TRUE(profile_->ShutdownStarted());

  base::OnceClosure continue_to_completion =
      StartAndPauseOnExitDeletion(/*keep_browser_alive=*/false);
  ASSERT_TRUE(continue_to_completion);

  ResetProfile();
  delegate_->VerifyAndClearExpectations();
}

#if BUILDFLAG(IS_CHROMEOS)
class ChromeBrowsingDataLifetimeManagerChromeOSDeferralTest
    : public ChromeBrowsingDataLifetimeManagerOnExitTest {
 protected:
  ChromeBrowsingDataLifetimeManagerChromeOSDeferralTest()
      : ChromeBrowsingDataLifetimeManagerOnExitTest(
            /*enable_cros_deferral=*/true) {}
};

TEST_F(ChromeBrowsingDataLifetimeManagerChromeOSDeferralTest,
       DeferredDuringShutdown) {
  base::ScopedClosureRunner reset_shutdown(
      base::BindOnce(&browser_shutdown::ResetShutdownGlobalsForTesting));

  base::HistogramTester histogram_tester;
  browser_shutdown::OnShutdownStarting(
      browser_shutdown::ShutdownType::kEndSession);
  manager_->ClearBrowsingDataForOnExitPolicy(/*keep_browser_alive=*/true);
  // Startup retries landing after shutdown starts are also deferred.
  manager_->ClearBrowsingDataForOnExitPolicy(/*keep_browser_alive=*/false);

  EXPECT_FALSE(KeepAliveRegistry::GetInstance()->IsOriginRegistered(
      KeepAliveOrigin::BROWSING_DATA_LIFETIME_MANAGER));
  EXPECT_TRUE(IsDeletionPending());
  // Only `keep_browser_alive=true` on-exit deletions emit the deferral metric;
  // startup retries (`keep_browser_alive=false`) are excluded.
  histogram_tester.ExpectUniqueSample(
      "History.BrowsingDataLifetime.ChromeOSShutdownDeferral", 1, 1);
  delegate_->VerifyAndClearExpectations();

  // Next profile load runs the pending deletion without holding shutdown,
  // clears the pending pref, and does not emit `kNotDeferred`.
  browser_shutdown::ResetShutdownGlobalsForTesting();
  ExpectHistoryDeletion();
  RunOnExitDeletionToCompletion(/*keep_browser_alive=*/false);

  delegate_->VerifyAndClearExpectations();
  EXPECT_FALSE(IsDeletionPending());
  histogram_tester.ExpectUniqueSample(
      "History.BrowsingDataLifetime.ChromeOSShutdownDeferral", 1, 1);

  // An undeferred last-window-close deletion emits `kNotDeferred`.
  ExpectHistoryDeletion();
  RunOnExitDeletionToCompletion(/*keep_browser_alive=*/true);

  delegate_->VerifyAndClearExpectations();
  EXPECT_FALSE(IsDeletionPending());
  histogram_tester.ExpectBucketCount(
      "History.BrowsingDataLifetime.ChromeOSShutdownDeferral", 0, 1);
  histogram_tester.ExpectTotalCount(
      "History.BrowsingDataLifetime.ChromeOSShutdownDeferral", 2);
}

TEST_F(ChromeBrowsingDataLifetimeManagerChromeOSDeferralTest,
       DeferredDuringSessionTermination) {
  base::ScopedClosureRunner reset_stop_request(base::BindOnce(
      &ash::SessionTerminationManager::SetSendStopRequestToSessionManager,
      false));

  base::HistogramTester histogram_tester;
  ASSERT_FALSE(browser_shutdown::HasShutdownStarted());
  ASSERT_FALSE(browser_shutdown::IsTryingToQuit());

  // `chrome::AttemptUserExit()` sets the stop-session flag before
  // `session_manager` sends SIGTERM.
  ash::SessionTerminationManager::SetSendStopRequestToSessionManager(true);
  manager_->ClearBrowsingDataForOnExitPolicy(/*keep_browser_alive=*/true);
  EXPECT_FALSE(KeepAliveRegistry::GetInstance()->IsOriginRegistered(
      KeepAliveOrigin::BROWSING_DATA_LIFETIME_MANAGER));
  EXPECT_TRUE(IsDeletionPending());

  // `AttemptRestartInternal()` with an update pending leaves the stop-session
  // flag false and signals `SessionTerminationManager::IsAppTerminating()`.
  ash::SessionTerminationManager::SetSendStopRequestToSessionManager(false);
  profile_->GetPrefs()->ClearPref(
      browsing_data::prefs::kClearBrowsingDataOnExitDeletionPending);
  ASSERT_FALSE(ash::SessionTerminationManager::Get());
  {
    ash::SessionTerminationManager session_termination_manager;
    session_termination_manager.GetClosureNotifyingAppTerminating().Run();
    manager_->ClearBrowsingDataForOnExitPolicy(/*keep_browser_alive=*/true);
    EXPECT_FALSE(KeepAliveRegistry::GetInstance()->IsOriginRegistered(
        KeepAliveOrigin::BROWSING_DATA_LIFETIME_MANAGER));
    EXPECT_TRUE(IsDeletionPending());
  }

  // Direct `SessionTerminationManager::StopSession()` / `Reboot()` callers set
  // `IsSessionStopping()` before `session_manager` delivers SIGTERM.
  profile_->GetPrefs()->ClearPref(
      browsing_data::prefs::kClearBrowsingDataOnExitDeletionPending);
  ASSERT_FALSE(ash::SessionManagerClient::Get());
  ash::SessionManagerClient::InitializeFake();
  base::ScopedClosureRunner shutdown_session_manager(
      base::BindOnce(&ash::SessionManagerClient::Shutdown));
  {
    ash::SessionTerminationManager session_termination_manager;
    session_termination_manager.StopSession(
        login_manager::SessionStopReason::USER_REQUESTS_SIGNOUT);
    ASSERT_FALSE(session_termination_manager.IsAppTerminating());
    ASSERT_TRUE(session_termination_manager.IsSessionStopping());
    manager_->ClearBrowsingDataForOnExitPolicy(/*keep_browser_alive=*/true);
    EXPECT_FALSE(KeepAliveRegistry::GetInstance()->IsOriginRegistered(
        KeepAliveOrigin::BROWSING_DATA_LIFETIME_MANAGER));
    EXPECT_TRUE(IsDeletionPending());
  }

  histogram_tester.ExpectUniqueSample(
      "History.BrowsingDataLifetime.ChromeOSShutdownDeferral", 1, 3);
  delegate_->VerifyAndClearExpectations();
}

TEST_F(ChromeBrowsingDataLifetimeManagerChromeOSDeferralTest,
       ReleasesKeepAliveWhenShutdownStarts) {
  ExpectHistoryDeletion();
  base::OnceClosure continue_to_completion =
      StartAndPauseOnExitDeletion(/*keep_browser_alive=*/true);
  ASSERT_TRUE(continue_to_completion);
  EXPECT_TRUE(KeepAliveRegistry::GetInstance()->IsOriginRegistered(
      KeepAliveOrigin::BROWSING_DATA_LIFETIME_MANAGER));

  base::HistogramTester histogram_tester;
  // Starting browser shutdown releases the keep-alive and preserves the
  // pending pref so the next profile load retries deletion.
  chrome::OnClosingAllBrowsers(/*closing=*/true);
  EXPECT_FALSE(KeepAliveRegistry::GetInstance()->IsOriginRegistered(
      KeepAliveOrigin::BROWSING_DATA_LIFETIME_MANAGER));
  histogram_tester.ExpectUniqueSample(
      "History.BrowsingDataLifetime.ChromeOSShutdownDeferral", 2, 1);

  std::move(continue_to_completion).Run();
  delegate_->VerifyAndClearExpectations();
  EXPECT_TRUE(IsDeletionPending());
  // Completing after releasing the keep-alive must not also emit
  // `kNotDeferred`.
  histogram_tester.ExpectUniqueSample(
      "History.BrowsingDataLifetime.ChromeOSShutdownDeferral", 2, 1);
  histogram_tester.ExpectTotalCount(
      "History.BrowsingDataLifetime.Duration.BrowserShutdownDeletion", 1);
  histogram_tester.ExpectTotalCount(
      "History.BrowsingDataLifetime.Duration.ScheduledFilterableDeletion", 0);
}

TEST_F(ChromeBrowsingDataLifetimeManagerChromeOSDeferralTest,
       OlderDeletionDoesNotClearNewerPendingRequest) {
  base::ScopedClosureRunner reset_shutdown(
      base::BindOnce(&browser_shutdown::ResetShutdownGlobalsForTesting));

  ExpectHistoryDeletion();
  base::OnceClosure continue_to_completion =
      StartAndPauseOnExitDeletion(/*keep_browser_alive=*/false);
  ASSERT_TRUE(continue_to_completion);

  // A newer on-exit request is deferred during shutdown while the earlier
  // startup deletion is still in flight.
  browser_shutdown::OnShutdownStarting(
      browser_shutdown::ShutdownType::kEndSession);
  manager_->ClearBrowsingDataForOnExitPolicy(/*keep_browser_alive=*/true);

  // Finishing the older startup deletion must not clear the pending flag for
  // the newer deferred request.
  std::move(continue_to_completion).Run();
  delegate_->VerifyAndClearExpectations();
  EXPECT_TRUE(IsDeletionPending());
}

TEST_F(ChromeBrowsingDataLifetimeManagerOnExitTest, DeferralDisabledByDefault) {
  base::ScopedClosureRunner reset_shutdown(
      base::BindOnce(&browser_shutdown::ResetShutdownGlobalsForTesting));

  base::HistogramTester histogram_tester;
  browser_shutdown::OnShutdownStarting(
      browser_shutdown::ShutdownType::kEndSession);
  ExpectHistoryDeletion();
  base::OnceClosure continue_to_completion =
      StartAndPauseOnExitDeletion(/*keep_browser_alive=*/true);
  ASSERT_TRUE(continue_to_completion);

  EXPECT_TRUE(KeepAliveRegistry::GetInstance()->IsOriginRegistered(
      KeepAliveOrigin::BROWSING_DATA_LIFETIME_MANAGER));
  chrome::OnClosingAllBrowsers(/*closing=*/true);
  EXPECT_TRUE(KeepAliveRegistry::GetInstance()->IsOriginRegistered(
      KeepAliveOrigin::BROWSING_DATA_LIFETIME_MANAGER));
  std::move(continue_to_completion).Run();
  delegate_->VerifyAndClearExpectations();
  EXPECT_FALSE(IsDeletionPending());
  histogram_tester.ExpectUniqueSample(
      "History.BrowsingDataLifetime.ChromeOSShutdownDeferral", 0, 1);
}

TEST(ChromeBrowsingDataLifetimeManagerChromeOSTrialActivationTest,
     ActivatesWhenOnExitPolicyPrefChanges) {
  // Initialized before `browser_task_environment` so worker threads observe the
  // feature state from startup.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      browsing_data::kDeferClearBrowsingDataOnExitDuringChromeOSShutdown, {});
  content::BrowserTaskEnvironment browser_task_environment;

  base::FieldTrial* trial = base::FeatureList::GetFieldTrial(
      browsing_data::kDeferClearBrowsingDataOnExitDuringChromeOSShutdown);
  ASSERT_NE(trial, nullptr);
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  // Empty `ClearBrowsingDataOnExitList` must not activate the trial.
  TestingProfile::Builder builder;
  builder.SetIsNewProfile(true);
  std::unique_ptr<TestingProfile> profile = builder.Build();
  ASSERT_TRUE(
      ChromeBrowsingDataLifetimeManagerFactory::GetForProfile(profile.get()));
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  // Configuring `ClearBrowsingDataOnExitList` activates the trial via pref
  // observation without waiting for an on-exit deletion.
  profile->GetPrefs()->Set(
      browsing_data::prefs::kClearBrowsingDataOnExitList,
      *base::JSONReader::Read(R"(["browsing_history"])",
                              base::JSON_PARSE_CHROMIUM_EXTENSIONS));
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
}

TEST(ChromeBrowsingDataLifetimeManagerChromeOSTrialActivationTest,
     ActivatesAtProfileLoadWhenOnExitPolicyConfigured) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      browsing_data::kDeferClearBrowsingDataOnExitDuringChromeOSShutdown, {});
  content::BrowserTaskEnvironment browser_task_environment;

  base::FieldTrial* trial = base::FeatureList::GetFieldTrial(
      browsing_data::kDeferClearBrowsingDataOnExitDuringChromeOSShutdown);
  ASSERT_NE(trial, nullptr);
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  // Build the profile without the manager first so
  // `ClearBrowsingDataOnExitList` is already populated when
  // `ChromeBrowsingDataLifetimeManager` constructs.
  TestingProfile::Builder builder;
  builder.SetIsNewProfile(true);
  builder.AddTestingFactory(
      ChromeBrowsingDataLifetimeManagerFactory::GetInstance(),
      base::NullCallback());
  std::unique_ptr<TestingProfile> profile = builder.Build();
  profile->GetPrefs()->Set(
      browsing_data::prefs::kClearBrowsingDataOnExitList,
      *base::JSONReader::Read(R"(["browsing_history"])",
                              base::JSON_PARSE_CHROMIUM_EXTENSIONS));
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  ChromeBrowsingDataLifetimeManager manager(profile.get());
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
  manager.Shutdown();
}
#endif  // BUILDFLAG(IS_CHROMEOS)
