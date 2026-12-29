// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/browser/account_preview_data_service_impl.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/json/values_util.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/clock.h"
#include "base/time/time.h"
#include "base/version_info/channel.h"
#include "build/build_config.h"
#include "components/metrics/profile_metrics_service.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/base/test_signin_client.h"
#include "components/signin/public/browser/account_metrics_id_allocator.h"
#include "components/signin/public/browser/account_preview_data.h"
#include "components/signin/public/browser/account_preview_data_fetcher.h"
#include "components/signin/public/browser/account_preview_data_service.h"
#include "components/signin/public/browser/account_preview_data_test_util.h"
#include "components/signin/public/browser/account_preview_metrics_recorder.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "components/signin/public/identity_manager/signin_constants.h"
#include "components/signin/public/identity_manager/tribool.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/time.h"
#include "components/sync/protocol/sync_enums.pb.h"
#include "components/sync/test/test_sync_service.h"
#include "net/base/net_errors.h"
#include "net/base/network_anonymization_key.h"
#include "net/base/schemeful_site.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_network_context.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace signin {

using AccountPreviewPreference =
    AccountPreviewDataService::AccountPreviewPreference;

#if BUILDFLAG(IS_IOS)
namespace {
// Values matching `BrowserSigninMode` in
// //ios/chrome/browser/policy/model/policy_util.h.
constexpr int kBrowserSigninModeDisabled = 0;
constexpr int kBrowserSigninModeEnabled = 1;
constexpr int kBrowserSigninModeForced = 2;
}  // namespace
#endif

class AllDataAvailableWaiter {
 public:
  explicit AllDataAvailableWaiter(AccountPreviewDataServiceImpl* service)
      : service_(service) {
    service_->SetAllDataAvailableCallbackForTesting(base::BindOnce(
        &AllDataAvailableWaiter::OnAllDataAvailable, base::Unretained(this)));
  }

  ~AllDataAvailableWaiter() {
    // Clears the callback to avoid any unexpected callback after the waiter is
    // destroyed.
    service_->SetAllDataAvailableCallbackForTesting(base::OnceClosure());
  }

  bool is_all_data_available() const { return is_all_data_available_; }

  void Wait() {
    if (is_all_data_available_) {
      return;
    }
    run_loop_.Run();
  }

 private:
  void OnAllDataAvailable() {
    is_all_data_available_ = true;
    run_loop_.Quit();
  }

  raw_ptr<AccountPreviewDataServiceImpl> service_;
  bool is_all_data_available_ = false;
  base::RunLoop run_loop_;
};

class MockNetworkContext : public network::TestNetworkContext {
 public:
  MOCK_METHOD(
      void,
      PreconnectSockets,
      (uint32_t num_streams,
       const GURL& url,
       network::mojom::CredentialsMode credentials_mode,
       const net::NetworkAnonymizationKey& network_anonymization_key,
       const base::UnguessableToken& network_restrictions_id,
       const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
       const std::optional<net::ConnectionKeepAliveConfig>& keepalive_config,
       mojo::PendingRemote<network::mojom::ConnectionChangeObserverClient>
           observer_client),
      (override));
};

class AccountPreviewDataServiceTest : public testing::Test {
 public:
  // On Android, the username pattern is applied only when
  // `switches::kSupportRestrictSigninToPatternPolicy` is enabled.
  // `enable_restrict_signin_to_pattern` has no effect on other platforms.
  explicit AccountPreviewDataServiceTest(
      bool enable_restrict_signin_to_pattern = true)
      : identity_test_env_(&test_url_loader_factory_) {
    std::vector<base::test::FeatureRef> enabled_features = {
        switches::kEnableAccountPreviewData,
        switches::kEnableAccountPreviewDataFetchOptimizations,
        switches::kEnableAccountPreviewEntityPreviews,
        switches::kEnableAccountPreviewPreferredAccount,
        switches::kEnableAccountPreviewSwitchingAccount};
    std::vector<base::test::FeatureRef> disabled_features;
#if BUILDFLAG(IS_ANDROID)
    enabled_features.push_back(switches::kEnableAccountPreviewUseAppAccount);
    if (enable_restrict_signin_to_pattern) {
      enabled_features.push_back(
          switches::kSupportRestrictSigninToPatternPolicy);
    } else {
      disabled_features.push_back(
          switches::kSupportRestrictSigninToPatternPolicy);
    }
#endif
    feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  void SetUp() override {
    AccountPreviewDataService::RegisterProfilePrefs(prefs_.registry());
    SigninPrefs::RegisterProfilePrefs(prefs_.registry());
    local_state_.registry()->RegisterStringPref(
        prefs::kGoogleServicesUsernamePattern, std::string());
#if BUILDFLAG(IS_IOS)
    local_state_.registry()->RegisterIntegerPref(prefs::kBrowserSigninPolicy,
                                                 kBrowserSigninModeEnabled);
#endif
    prefs_.registry()->RegisterBooleanPref(prefs::kSigninAllowed, true);
    prefs_.SetBoolean(prefs::kSigninAllowed, true);
    identity_test_env_.SetAutomaticIssueOfAccessTokens(true);
    auto mock_network_context =
        std::make_unique<testing::NiceMock<MockNetworkContext>>();
    mock_network_context_ = mock_network_context.get();
    static_cast<TestSigninClient*>(identity_test_env_.signin_client())
        ->set_network_context(std::move(mock_network_context));
    auto helper = std::make_unique<TestWaitForNetworkCallbackHelper>();
    network_delay_helper_ = helper.get();
    service_ = std::make_unique<AccountPreviewDataServiceImpl>(
        identity_test_env_.signin_client(),
        identity_test_env_.identity_manager(), &sync_service_, &local_state_,
        &prefs_, test_url_loader_factory_.GetSafeWeakWrapper(),
        std::move(helper), version_info::Channel::UNKNOWN,
        &profile_metrics_service_);
  }

  void TearDown() override {
    mock_network_context_ = nullptr;
    network_delay_helper_ = nullptr;
    service_.reset();
  }

  // Marks `account` as a confirmed regular consumer account (not managed and
  // not a child account) and returns the updated `AccountInfo`.
  AccountInfo ConfirmAccountIsRegular(const AccountInfo& account) {
    AccountInfo updated_account =
        AccountInfo::Builder(account)
            .SetHostedDomain(signin::constants::kNoHostedDomainFound)
            .SetIsChildAccount(signin::Tribool::kFalse)
            .Build();
    identity_test_env_.UpdateAccountInfoForAccount(updated_account);
    return updated_account;
  }

  // Makes a confirmed regular account available for `email` with a refresh
  // token.
  AccountInfo MakeRegularAccountAvailable(std::string_view email) {
    AccountInfo account = identity_test_env_.MakeAccountAvailable(
        identity_test_env_.CreateAccountAvailabilityOptionsBuilder()
            .WithoutRefreshToken()
            .Build(email));
    ConfirmAccountIsRegular(account);
    return identity_test_env_.MakeAccountAvailable(
        identity_test_env_.CreateAccountAvailabilityOptionsBuilder().Build(
            email));
  }

  // Makes a confirmed regular primary account available for `email` at
  // `consent_level`.
  AccountInfo MakeRegularPrimaryAccountAvailable(std::string_view email,
                                                 ConsentLevel consent_level) {
    AccountInfo account = identity_test_env_.MakeAccountAvailable(
        identity_test_env_.CreateAccountAvailabilityOptionsBuilder()
            .WithoutRefreshToken()
            .Build(email));
    ConfirmAccountIsRegular(account);
    return identity_test_env_.MakeAccountAvailable(
        identity_test_env_.CreateAccountAvailabilityOptionsBuilder()
            .AsPrimary(consent_level)
            .Build(email));
  }

  void MaybeSetCookieAccounts(const std::vector<AccountInfo>& accounts) {
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
    std::vector<signin::CookieParamsForTest> cookie_accounts;
    for (const AccountInfo& account : accounts) {
      cookie_accounts.push_back(
          {std::string(account.GetEmail()), account.GetGaiaId()});
    }
    identity_test_env_.SetCookieAccounts(cookie_accounts);
#endif
  }

  void SetPreferredAccount(const GaiaId& gaia_id) {
    base::DictValue dict;
    dict.Set("gaia_id", gaia_id.ToString());
    prefs_.SetDict(prefs::kAccountPreviewPreference, std::move(dict));
  }

  std::pair<AccountInfo, AccountInfo> MakeTwoRegularCookieAccounts() {
    signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());
    AccountInfo account1 = MakeRegularAccountAvailable("account1@gmail.com");
    AccountInfo account2 = MakeRegularAccountAvailable("account2@gmail.com");
    MaybeSetCookieAccounts({account1, account2});
    return {account1, account2};
  }

  void SetPrimaryAccountWithAccessPoint(
      const AccountInfo& account,
      signin_metrics::AccessPoint access_point) {
    EXPECT_EQ(identity_test_env_.identity_manager()
                  ->GetPrimaryAccountMutator()
                  ->SetPrimaryAccount(account.GetAccountId(),
                                      ConsentLevel::kSignin, access_point),
              PrimaryAccountMutator::PrimaryAccountError::kNoError);
  }

  static void ExpectBlessedAccountStatus(
      const base::HistogramTester& histogram_tester,
      std::string_view expected_status,
      signin_metrics::AccessPoint access_point) {
    const std::string status_name =
        base::StrCat({"Signin.BlessedAccount.SigninStatus.", expected_status});
    EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                    "Signin.BlessedAccount.SigninStatus."),
                testing::ElementsAre(testing::Pair(status_name, 1)));
    histogram_tester.ExpectUniqueSample(status_name, access_point, 1);
  }

  // Recreates `service_` while preserving `prefs_` and marking the periodic
  // refresh as recently completed to simulate a restart with cold in-memory
  // caches.
  void RecreateService() {
    prefs_.SetTime(prefs::kAccountPreviewDataLastUpdatePref, base::Time::Now());
    network_delay_helper_ = nullptr;
    service_.reset();

    auto helper = std::make_unique<TestWaitForNetworkCallbackHelper>();
    network_delay_helper_ = helper.get();
    service_ = std::make_unique<AccountPreviewDataServiceImpl>(
        identity_test_env_.signin_client(),
        identity_test_env_.identity_manager(), &sync_service_, &local_state_,
        &prefs_, test_url_loader_factory_.GetSafeWeakWrapper(),
        std::move(helper), version_info::Channel::UNKNOWN,
        &profile_metrics_service_);
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  network::TestURLLoaderFactory test_url_loader_factory_;
  TestingPrefServiceSimple local_state_;
  TestingPrefServiceSimple prefs_;
  IdentityTestEnvironment identity_test_env_;
  syncer::TestSyncService sync_service_;
  metrics::ProfileMetricsService profile_metrics_service_;
  raw_ptr<testing::NiceMock<MockNetworkContext>> mock_network_context_ =
      nullptr;
  raw_ptr<TestWaitForNetworkCallbackHelper> network_delay_helper_ = nullptr;
  std::unique_ptr<AccountPreviewDataServiceImpl> service_;
};

TEST_F(AccountPreviewDataServiceTest, EmptyInitially) {
  GaiaId id("some-gaia-id");
  std::optional<AccountPreviewData> data = service_->GetAccountPreviewData(id);
  EXPECT_FALSE(data.has_value());
}

TEST_F(AccountPreviewDataServiceTest, SigninDisallowed) {
  prefs_.SetBoolean(prefs::kSigninAllowed, false);
  AccountInfo account_info =
      identity_test_env_.MakeAccountAvailable("primary@gmail.com");

  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account_info.GetGaiaId()));
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account_info.GetGaiaId()).has_value());
  EXPECT_FALSE(service_->GetPreferredAccountForSignin().has_value());
}

TEST_F(AccountPreviewDataServiceTest, FetchesForPrimaryAccount) {
  AccountInfo primary_info = identity_test_env_.MakePrimaryAccountAvailable(
      "primary@gmail.com", ConsentLevel::kSignin);

  MockSuccessfulFetch(
      &test_url_loader_factory_,
      {.bookmark_count = 10, .password_count = 20, .history_count = 30},
      {{.cache_guid = "device_1",
        .last_updated = syncer::ProtoTimeToTime(123456789),
        .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_WINDOWS,
        .form_factor =
            sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP},
       {.cache_guid = "device_2",
        .last_updated = syncer::ProtoTimeToTime(987654321),
        .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_LINUX,
        .form_factor =
            sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP}});

  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  // Simulating OnRefreshTokenUpdatedForAccount for primary account
  service_->OnRefreshTokenUpdatedForAccount(primary_info.GetCoreAccountInfo());
  run_loop.Run();

  // It should trigger fetcher and save to memory cache with correct data
  std::optional<AccountPreviewData> data =
      service_->GetAccountPreviewData(primary_info.GetGaiaId());
  ASSERT_TRUE(data.has_value());
  EXPECT_EQ(10U, data->counts[syncer::BOOKMARKS]);
  EXPECT_EQ(20U, data->counts[syncer::PASSWORDS]);
  EXPECT_EQ(30U, data->counts[syncer::HISTORY]);
  ASSERT_EQ(2U, data->devices.size());
  EXPECT_EQ("device_1", data->devices[0].cache_guid);
  EXPECT_EQ(syncer::ProtoTimeToTime(123456789), data->devices[0].last_updated);
  EXPECT_EQ(sync_pb::SyncEnums_OsType_OS_TYPE_WINDOWS,
            data->devices[0].os_type);
  EXPECT_EQ(sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP,
            data->devices[0].form_factor);
  EXPECT_EQ("device_2", data->devices[1].cache_guid);
  EXPECT_EQ(syncer::ProtoTimeToTime(987654321), data->devices[1].last_updated);
  EXPECT_EQ(sync_pb::SyncEnums_OsType_OS_TYPE_LINUX, data->devices[1].os_type);
  EXPECT_EQ(sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP,
            data->devices[1].form_factor);
}

TEST_F(AccountPreviewDataServiceTest, RemovesCachedData) {
  AccountInfo account_info =
      identity_test_env_.MakeAccountAvailable("secondary@gmail.com");

  MockSuccessfulFetch(&test_url_loader_factory_);

  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  service_->OnRefreshTokenUpdatedForAccount(account_info.GetCoreAccountInfo());
  run_loop.Run();
  ASSERT_TRUE(
      service_->GetAccountPreviewData(account_info.GetGaiaId()).has_value());

  service_->OnRefreshTokenRemovedForAccount(account_info.GetAccountId());

  EXPECT_FALSE(
      service_->GetAccountPreviewData(account_info.GetGaiaId()).has_value());
}

TEST_F(AccountPreviewDataServiceTest,
       RemovesCachedDataAfterRefreshTokenRemoved) {
  MockSuccessfulFetch(&test_url_loader_factory_);

  AccountInfo account_info =
      identity_test_env_.MakeAccountAvailable("secondary@gmail.com");

  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  run_loop.Run();
  ASSERT_TRUE(
      service_->GetAccountPreviewData(account_info.GetGaiaId()).has_value());

  // Simulate IdentityManager completely forgetting about the account.
  // We can do this by removing it from IdentityTestEnv (which normally triggers
  // OnRefreshTokenRemovedForAccount automatically, but we can also check that
  // when the callback runs, the cache gets cleared).
  identity_test_env_.RemoveRefreshTokenForAccount(account_info.GetAccountId());

  // Since RemoveRefreshTokenForAccount triggers the callback automatically,
  // the cache should have been cleared.
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account_info.GetGaiaId()).has_value());
}

TEST_F(AccountPreviewDataServiceTest,
       AddingAccountDoesNotTriggerRefreshForCachedAccount) {
  // Mock response and set callback for account1 fetch.
  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());

  // Make account1 available. This starts fetch for account1.
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");
  run_loop.Run();

  EXPECT_TRUE(
      service_->GetAccountPreviewData(account1.GetGaiaId()).has_value());

  // Make account2 available.
  // We do NOT mock any response for account1 (and it should not fetch it
  // anyway). We mock success for account2.
  MockSuccessfulFetch(&test_url_loader_factory_);

  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("account2@gmail.com");

  // Fetch should only be triggered for the new account2, not the cached
  // account1.
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account1.GetGaiaId()));
  EXPECT_TRUE(service_->HasActiveFetcherForTesting(account2.GetGaiaId()));
}

TEST_F(AccountPreviewDataServiceTest,
       AddingAccountTriggersRefreshForUncachedAccount) {
  // 1. Mock fetch failure and set callback.
  MockFailedStatsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  MockFailedPreviewsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());

  // Make account1 available so it starts fetch and fails.
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");
  run_loop.Run();

  EXPECT_FALSE(
      service_->GetAccountPreviewData(account1.GetGaiaId()).has_value());
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account1.GetGaiaId()));

  // 2. Make account2 available (triggers EnsureAllAccountsFetched()).
  // This should trigger fetch for both account1 and account2.
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("account2@gmail.com");

  EXPECT_TRUE(service_->HasActiveFetcherForTesting(account1.GetGaiaId()));
  EXPECT_TRUE(service_->HasActiveFetcherForTesting(account2.GetGaiaId()));
}

TEST_F(AccountPreviewDataServiceTest,
       RemovingAccountDoesNotTriggerRefreshForCachedAccount) {
  // Mock successful response and set callback for first fetch.
  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop1;
  service_->SetFetchCompleteCallbackForTesting(run_loop1.QuitClosure());

  // Make account1 available (starts fetch for account1).
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");
  run_loop1.Run();

  // Mock successful response and set callback for second fetch.
  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop2;
  service_->SetFetchCompleteCallbackForTesting(run_loop2.QuitClosure());

  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("account2@gmail.com");
  run_loop2.Run();

  EXPECT_TRUE(
      service_->GetAccountPreviewData(account1.GetGaiaId()).has_value());
  EXPECT_TRUE(
      service_->GetAccountPreviewData(account2.GetGaiaId()).has_value());

  // Remove account1. This triggers EnsureAllAccountsFetched().
  identity_test_env_.RemoveRefreshTokenForAccount(account1.GetAccountId());

  // account1 is cleared. No fetches should start for the remaining cached
  // account2.
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account1.GetGaiaId()).has_value());
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account1.GetGaiaId()));
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account2.GetGaiaId()));
}

TEST_F(AccountPreviewDataServiceTest,
       RemovingAccountTriggersRefreshForUncachedAccount) {
  // 1. Make account1 available, fetch and cache it successfully.
  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop1;
  service_->SetFetchCompleteCallbackForTesting(run_loop1.QuitClosure());

  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");
  run_loop1.Run();
  EXPECT_TRUE(
      service_->GetAccountPreviewData(account1.GetGaiaId()).has_value());

  // 2. Mock failure responses, set callback, and make account2 available.
  MockFailedStatsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  MockFailedPreviewsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  base::RunLoop run_loop2;
  service_->SetFetchCompleteCallbackForTesting(run_loop2.QuitClosure());

  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("account2@gmail.com");
  run_loop2.Run();

  EXPECT_FALSE(
      service_->GetAccountPreviewData(account2.GetGaiaId()).has_value());
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account2.GetGaiaId()));

  // Manually set account1 as the preferred account in prefs.
  base::DictValue dict;
  dict.Set("gaia_id", account1.GetGaiaId().ToString());
  prefs_.SetDict(prefs::kAccountPreviewPreference, std::move(dict));

  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account1.GetGaiaId())));

  // 3. Remove account1. This triggers EnsureAllAccountsFetched() and clears the
  // preferred account preference.
  identity_test_env_.RemoveRefreshTokenForAccount(account1.GetAccountId());

  // Preferred account pref should be cleared now since account1 was preferred.
  EXPECT_EQ(service_->GetPreferredAccountForSignin(), std::nullopt);

  // account1 is cleared. Fetch should start for the remaining uncached
  // account2.
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account1.GetGaiaId()).has_value());
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account1.GetGaiaId()));
  EXPECT_TRUE(service_->HasActiveFetcherForTesting(account2.GetGaiaId()));
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(AccountPreviewDataServiceTest, OnAllFetchesCompleted) {
  AllDataAvailableWaiter waiter(service_.get());

  // 1. Make both accounts available. This starts stats fetch for both.
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("account2@gmail.com");

  // We should have 4 pending requests (2 for stats, 2 for previews).
  ASSERT_EQ(4, test_url_loader_factory_.NumPending());

  // 2. Resolve account1's fetch.
  base::RunLoop account1_completed_loop;
  service_->SetFetchCompleteCallbackForTesting(
      account1_completed_loop.QuitClosure());
  SimulateSuccessfulFetch(&test_url_loader_factory_);
  account1_completed_loop.Run();

  // account1 is cached, but account2 is still fetching (its stats fetch is
  // pending). The callback should NOT have been triggered.
  EXPECT_FALSE(waiter.is_all_data_available());
  EXPECT_TRUE(
      service_->GetAccountPreviewData(account1.GetGaiaId()).has_value());
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account2.GetGaiaId()).has_value());

  // 3. Resolve account2's fetch.
  SimulateSuccessfulFetch(&test_url_loader_factory_);

  // Run the loop. Now that both fetches are completed, the callback should
  // trigger and quit the loop.
  waiter.Wait();
  EXPECT_TRUE(waiter.is_all_data_available());
  EXPECT_TRUE(
      service_->GetAccountPreviewData(account1.GetGaiaId()).has_value());
  EXPECT_TRUE(
      service_->GetAccountPreviewData(account2.GetGaiaId()).has_value());
}

TEST_F(AccountPreviewDataServiceTest, GetPreferredAccountForSignin) {
  // 1. Initially empty.
  EXPECT_EQ(service_->GetPreferredAccountForSignin(), std::nullopt);

  // Mock successful fetches.
  MockSuccessfulFetch(&test_url_loader_factory_);
  MockSuccessfulFetch(&test_url_loader_factory_);

  base::RunLoop all_data_available_loop;
  service_->SetAllDataAvailableCallbackForTesting(
      all_data_available_loop.QuitClosure());

  // 2. Make accounts available.
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("account2@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(account1.GetEmail()), account1.GetGaiaId()},
       {std::string(account2.GetEmail()), account2.GetGaiaId()}});
#endif

  all_data_available_loop.Run();

  // 3. Verify preferred account is computed.
  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account1.GetGaiaId())));
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSigninRespectsUsernamePatternPolicy) {
  local_state_.SetString(prefs::kGoogleServicesUsernamePattern, "*@gmail.com");

  MockSuccessfulFetch(&test_url_loader_factory_);
  MockSuccessfulFetch(&test_url_loader_factory_);

  base::RunLoop all_data_available_loop;
  service_->SetAllDataAvailableCallbackForTesting(
      all_data_available_loop.QuitClosure());

  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@example.com");
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("account2@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(account1.GetEmail()), account1.GetGaiaId()},
       {std::string(account2.GetEmail()), account2.GetGaiaId()}});
#endif

  all_data_available_loop.Run();

  // account1@example.com is disallowed by pattern *@gmail.com, so account2
  // should be preferred even though account1 was added first.
  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account2.GetGaiaId())));
}

#if BUILDFLAG(IS_ANDROID)
class AccountPreviewDataServiceRestrictSigninToPatternDisabledTest
    : public AccountPreviewDataServiceTest {
 public:
  AccountPreviewDataServiceRestrictSigninToPatternDisabledTest()
      : AccountPreviewDataServiceTest(
            /*enable_restrict_signin_to_pattern=*/false) {}
};

// Verifies that username-pattern filtering is skipped on Android when
// `switches::kSupportRestrictSigninToPatternPolicy` is disabled.
TEST_F(AccountPreviewDataServiceRestrictSigninToPatternDisabledTest,
       GetPreferredAccountForSigninIgnoresUsernamePattern) {
  local_state_.SetString(prefs::kGoogleServicesUsernamePattern, "*@gmail.com");

  MockSuccessfulFetch(&test_url_loader_factory_);
  MockSuccessfulFetch(&test_url_loader_factory_);

  AllDataAvailableWaiter waiter(service_.get());

  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@example.com");
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("account2@gmail.com");

  waiter.Wait();

  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account1.GetGaiaId())));
}
#endif  // BUILDFLAG(IS_ANDROID)
#endif

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSigninRespectsDefaultAccountOrderCookieJar) {
  AllDataAvailableWaiter waiter(service_.get());

  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("account2@gmail.com");

  // On Desktop, specify account2 first in the cookie jar.
  identity_test_env_.SetCookieAccounts(
      {{std::string(account2.GetEmail()), account2.GetGaiaId()},
       {std::string(account1.GetEmail()), account1.GetGaiaId()}});

  // Resolve pending fetches for both accounts.
  SimulateSuccessfulFetch(&test_url_loader_factory_);
  SimulateSuccessfulFetch(&test_url_loader_factory_);

  waiter.Wait();

  // With both accounts having identical preview data, the tie is broken in
  // favor of the default promo account from cookie jar (account2).
  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account2.GetGaiaId())));
}
#endif

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSigninRespectsDefaultAccountOrderDeviceOrder) {
  AllDataAvailableWaiter waiter(service_.get());

  // On Mobile, make account2 available first so it becomes the default device
  // account.
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("account2@gmail.com");
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");

  // Resolve pending fetches for both accounts.
  SimulateSuccessfulFetch(&test_url_loader_factory_);
  SimulateSuccessfulFetch(&test_url_loader_factory_);

  waiter.Wait();

  // With both accounts having identical preview data, the tie is broken in
  // favor of the first signed-in/default device account (account2).
  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account2.GetGaiaId())));
}
#endif

TEST_F(AccountPreviewDataServiceTest, PeriodicRefreshDefersUntilTokensLoaded) {
  // Destroy the service created in SetUp to prevent it from fetching when we
  // make the account available.
  network_delay_helper_ = nullptr;
  service_.reset();

  // Make an account available.
  AccountInfo account_info =
      identity_test_env_.MakeAccountAvailable("secondary@gmail.com");

  // Simulate tokens not loaded yet.
  identity_test_env_.ResetToAccountsNotYetLoadedFromDiskState();

  // Clear the timer last update pref so that the recreated service's timer
  // fires immediately on startup.
  prefs_.ClearPref(prefs::kAccountPreviewDataLastUpdatePref);

  // Re-create the service. It will try to refresh on startup, but it should
  // defer because tokens are not loaded.
  auto helper = std::make_unique<TestWaitForNetworkCallbackHelper>();
  network_delay_helper_ = helper.get();
  service_ = std::make_unique<AccountPreviewDataServiceImpl>(
      identity_test_env_.signin_client(), identity_test_env_.identity_manager(),
      &sync_service_, &local_state_, &prefs_,
      test_url_loader_factory_.GetSafeWeakWrapper(), std::move(helper),
      version_info::Channel::UNKNOWN, &profile_metrics_service_);

  // Verify that it did NOT fetch yet.
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account_info.GetGaiaId()).has_value());

  MockSuccessfulFetch(&test_url_loader_factory_);

  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  // Simulate tokens loaded. This should trigger the deferred refresh.
  identity_test_env_.ReloadAccountsFromDisk();
  run_loop.Run();

  // Verify that it HAS fetched now.
  EXPECT_TRUE(
      service_->GetAccountPreviewData(account_info.GetGaiaId()).has_value());
}

TEST_F(AccountPreviewDataServiceTest, NoFetchOnStartupIfTimerNotExpired) {
  // Destroy the service created in SetUp.
  network_delay_helper_ = nullptr;
  service_.reset();

  // Make an account available.
  AccountInfo account_info =
      identity_test_env_.MakeAccountAvailable("secondary@gmail.com");

  // Simulate tokens not loaded yet.
  identity_test_env_.ResetToAccountsNotYetLoadedFromDiskState();

  // Set the timer last update pref to now, so the timer does NOT fire.
  prefs_.SetTime(prefs::kAccountPreviewDataLastUpdatePref, base::Time::Now());

  // Re-create the service.
  auto helper = std::make_unique<TestWaitForNetworkCallbackHelper>();
  network_delay_helper_ = helper.get();
  service_ = std::make_unique<AccountPreviewDataServiceImpl>(
      identity_test_env_.signin_client(), identity_test_env_.identity_manager(),
      &sync_service_, &local_state_, &prefs_,
      test_url_loader_factory_.GetSafeWeakWrapper(), std::move(helper),
      version_info::Channel::UNKNOWN, &profile_metrics_service_);

  // Verify that it did NOT fetch yet.
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account_info.GetGaiaId()).has_value());
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account_info.GetGaiaId()));

  // Mock successful fetch in case a fetch is incorrectly started.
  MockSuccessfulFetch(&test_url_loader_factory_);

  // Simulate tokens loaded.
  identity_test_env_.ReloadAccountsFromDisk();
  EXPECT_TRUE(identity_test_env_.identity_manager()->AreRefreshTokensLoaded());
  EXPECT_TRUE(identity_test_env_.identity_manager()->HasAccountWithRefreshToken(
      account_info.GetAccountId()));

  // Verify that it still did NOT fetch because the timer didn't fire and we
  // shouldn't fetch on startup token loading.
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account_info.GetGaiaId()).has_value());
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account_info.GetGaiaId()));
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(AccountPreviewDataServiceTest,
       ClearsInvalidDataOnPrimaryAccountCleared) {
  // 1. Setup: Make a primary account available.
  AccountInfo primary_info = identity_test_env_.MakePrimaryAccountAvailable(
      "primary@gmail.com", ConsentLevel::kSignin);

  // Mock successful fetch.
  MockSuccessfulFetch(&test_url_loader_factory_);

  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  // Trigger fetch and wait for completion.
  service_->OnRefreshTokenUpdatedForAccount(primary_info.GetCoreAccountInfo());
  run_loop.Run();

  ASSERT_TRUE(
      service_->GetAccountPreviewData(primary_info.GetGaiaId()).has_value());

  // 2. Trigger: Clear the primary account.
  identity_test_env_.ClearPrimaryAccount();

  // 3. Assert: Its data should be removed.
  EXPECT_FALSE(
      service_->GetAccountPreviewData(primary_info.GetGaiaId()).has_value());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(AccountPreviewDataServiceTest, QueuesFetchWhenOffline) {
  // 1. Start offline (network calls delayed).
  network_delay_helper_->SetNetworkCallsDelayed(true);

  AccountInfo account_info =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");

  // Trigger fetch while offline.
  service_->OnRefreshTokenUpdatedForAccount(account_info.GetCoreAccountInfo());

  // Assert: No active fetcher was started.
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account_info.GetGaiaId()));

  MockSuccessfulFetch(
      &test_url_loader_factory_,
      {.bookmark_count = 5, .password_count = 10, .history_count = 15},
      {{.cache_guid = "device_1",
        .last_updated = syncer::ProtoTimeToTime(123456789),
        .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_WINDOWS,
        .form_factor =
            sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_DESKTOP}});

  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  // 2. Go online. This should trigger the queued fetch.
  network_delay_helper_->SetNetworkCallsDelayed(false);
  run_loop.Run();

  // Assert: The queued fetch completed successfully and data was stored.
  std::optional<AccountPreviewData> data =
      service_->GetAccountPreviewData(account_info.GetGaiaId());
  ASSERT_TRUE(data.has_value());
  EXPECT_EQ(5U, data->counts[syncer::BOOKMARKS]);
  EXPECT_EQ(10U, data->counts[syncer::PASSWORDS]);
  EXPECT_EQ(15U, data->counts[syncer::HISTORY]);
}

TEST_F(AccountPreviewDataServiceTest,
       DoesNotStartFetchIfAccountRemovedWhileWaitingForNetwork) {
  // 1. Start with network calls delayed so that StartFetch() is queued.
  network_delay_helper_->SetNetworkCallsDelayed(true);

  AccountInfo account_info =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");
  service_->OnRefreshTokenUpdatedForAccount(account_info.GetCoreAccountInfo());

  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account_info.GetGaiaId()));

  // 2. Remove the account while network calls are still delayed.
  identity_test_env_.RemoveRefreshTokenForAccount(account_info.GetAccountId());

  // 3. Unblock network calls. The queued StartFetch() callback will run,
  // but should return early without starting a fetcher since the account was
  // removed.
  network_delay_helper_->SetNetworkCallsDelayed(false);

  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account_info.GetGaiaId()));
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account_info.GetGaiaId()).has_value());
}

TEST_F(AccountPreviewDataServiceTest,
       RemovingAccountDuringActiveFetchCompletesBarrier) {
  // Make account1 and account2 available. This starts active fetches for both,
  // but we do NOT provide mock network responses yet, so they remain active.
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("account2@gmail.com");

  ASSERT_TRUE(service_->HasActiveFetcherForTesting(account1.GetGaiaId()));
  ASSERT_TRUE(service_->HasActiveFetcherForTesting(account2.GetGaiaId()));

  // Set up a waiter for all fetches completed.
  base::RunLoop all_fetches_run_loop;
  service_->SetAllDataAvailableCallbackForTesting(
      all_fetches_run_loop.QuitClosure());

  // Remove account1 while its fetch is still active.
  // This should run the barrier once, and erase the fetcher for account1.
  identity_test_env_.RemoveRefreshTokenForAccount(account1.GetAccountId());

  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account1.GetGaiaId()));

  // Since account1 was removed, mocking a successful fetch would trigger the
  // fetch for account2.
  MockSuccessfulFetch(&test_url_loader_factory_);

  // Wait for all data available (which triggers when the barrier runs to
  // completion).
  all_fetches_run_loop.Run();

  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account2.GetGaiaId()));
}

TEST_F(AccountPreviewDataServiceTest,
       RemovingPreferredAccountDuringActiveFetchKeepsBarrierSynchronized) {
  // Make account1 and account2 available.
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("account2@gmail.com");

  ASSERT_TRUE(service_->HasActiveFetcherForTesting(account1.GetGaiaId()));
  ASSERT_TRUE(service_->HasActiveFetcherForTesting(account2.GetGaiaId()));

  // Manually set account1 as preferred account in prefs.
  base::DictValue dict;
  dict.Set("gaia_id", account1.GetGaiaId().ToString());
  prefs_.SetDict(prefs::kAccountPreviewPreference, std::move(dict));

  // Remove account1 while both fetches are active. Removing preferred account
  // triggers EnsureAllAccountsFetched() internally.
  identity_test_env_.RemoveRefreshTokenForAccount(account1.GetAccountId());
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account1.GetGaiaId()));

  // Remove account2 while its fetch is still active. The barrier should remain
  // valid and synchronized, so CHECK(all_accounts_fetched_barrier_) succeeds.
  identity_test_env_.RemoveRefreshTokenForAccount(account2.GetAccountId());
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account2.GetGaiaId()));
}

TEST_F(AccountPreviewDataServiceTest, BatchAccountRemovalWithPreferredAccount) {
  // Make account1 and account2 available.
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("account2@gmail.com");

  ASSERT_TRUE(service_->HasActiveFetcherForTesting(account1.GetGaiaId()));
  ASSERT_TRUE(service_->HasActiveFetcherForTesting(account2.GetGaiaId()));

  // Manually set account1 as preferred account in prefs.
  base::DictValue dict;
  dict.Set("gaia_id", account1.GetGaiaId().ToString());
  prefs_.SetDict(prefs::kAccountPreviewPreference, std::move(dict));

  // Simulate Android batch removal: remove refresh tokens from IdentityManager
  // first before processing individual OnRefreshTokenRemoved notifications.
  identity_test_env_.ResetToAccountsNotYetLoadedFromDiskState();

  // Process removal for account1 (preferred account).
  service_->OnRefreshTokenRemovedForAccount(account1.GetAccountId());
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account1.GetGaiaId()));

  // Process removal for account2.
  service_->OnRefreshTokenRemovedForAccount(account2.GetAccountId());
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account2.GetGaiaId()));
}

TEST_F(AccountPreviewDataServiceTest,
       ThreeAccountsPartialBatchRemovalWithPreferredAccount) {
  // Make account1, account2, and account3 available (all 3 active).
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("account2@gmail.com");
  AccountInfo account3 =
      identity_test_env_.MakeAccountAvailable("account3@gmail.com");

  ASSERT_TRUE(service_->HasActiveFetcherForTesting(account1.GetGaiaId()));
  ASSERT_TRUE(service_->HasActiveFetcherForTesting(account2.GetGaiaId()));
  ASSERT_TRUE(service_->HasActiveFetcherForTesting(account3.GetGaiaId()));

  // Manually set account1 as preferred account in prefs.
  base::DictValue dict;
  dict.Set("gaia_id", account1.GetGaiaId().ToString());
  prefs_.SetDict(prefs::kAccountPreviewPreference, std::move(dict));

  // Remove refresh tokens for account1 and account2 from IdentityManager,
  // leaving account3 signed in.
  identity_test_env_.RemoveRefreshTokenForAccount(account1.GetAccountId());
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account1.GetGaiaId()));

  identity_test_env_.RemoveRefreshTokenForAccount(account2.GetAccountId());
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account2.GetGaiaId()));

  // account3 fetch is still active. Resolving its mock network response should
  // succeed cleanly and find a valid barrier.
  ASSERT_TRUE(service_->HasActiveFetcherForTesting(account3.GetGaiaId()));
  MockSuccessfulFetch(&test_url_loader_factory_);

  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_TRUE(
      service_->GetAccountPreviewData(account3.GetGaiaId()).has_value());
}

TEST_F(AccountPreviewDataServiceTest,
       AccountRemovedDuringInFlightFetchWithSurvivingAccountUpdate) {
  // 1. Account 1 is signed in and its preview data is fetched and persisted.
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");
  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  service_->OnRefreshTokenUpdatedForAccount(account1.GetCoreAccountInfo());
  run_loop.Run();
  ASSERT_TRUE(
      service_->GetAccountPreviewData(account1.GetGaiaId()).has_value());
  EXPECT_EQ(1u,
            prefs_.GetList(prefs::kAccountPreviewDataLastFetchAccounts).size());

  // 2. Account 2 is added, triggering an in-flight fetch.
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("account2@gmail.com");
  ASSERT_TRUE(service_->HasActiveFetcherForTesting(account2.GetGaiaId()));

  base::RunLoop all_data_run_loop;
  service_->SetAllDataAvailableCallbackForTesting(
      all_data_run_loop.QuitClosure());

  // 3. Simulate Android batch removal sequence when account2 is removed:
  // On Android, IdentityManager updates its token list to [account1] first,
  // then fires OnRefreshTokenUpdatedForAccount for surviving accounts
  // (account1), and only afterwards fires OnRefreshTokenRemovedForAccount for
  // account2.
  identity_test_env_.identity_manager()->RemoveObserver(service_.get());
  identity_test_env_.RemoveRefreshTokenForAccount(account2.GetAccountId());
  identity_test_env_.identity_manager()->AddObserver(service_.get());

  // Step 3a: Surviving account notification arrives first. Current accounts
  // [account1] matches prefs [account1], hitting the unchanged accounts check.
  service_->OnRefreshTokenUpdatedForAccount(account1.GetCoreAccountInfo());

  // Step 3b: Removed account notification arrives.
  service_->OnRefreshTokenRemovedForAccount(account2.GetAccountId());

  // The barrier completion should trigger all_data_available_callback.
  all_data_run_loop.Run();

  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account2.GetGaiaId()));
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account2.GetGaiaId()).has_value());
  EXPECT_EQ(1u,
            prefs_.GetList(prefs::kAccountPreviewDataLastFetchAccounts).size());
}

TEST_F(AccountPreviewDataServiceTest, RegularFetchOfAllAccountsResetsTimer) {
  // Pre-set the timer last update pref to a past time (e.g. 5 hours ago).
  base::Time past_time = base::Time::Now() - base::Hours(5);
  prefs_.SetTime(prefs::kAccountPreviewDataLastUpdatePref, past_time);

  // Trigger a fetch for the only available account.
  AccountInfo account_info =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");
  MockSuccessfulFetch(&test_url_loader_factory_);

  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  service_->OnRefreshTokenUpdatedForAccount(account_info.GetCoreAccountInfo());
  run_loop.Run();

  // Verify that the last update pref has been updated to the current time
  // because we fetched 1/1 accounts (all accounts).
  base::Time current_time =
      prefs_.GetTime(prefs::kAccountPreviewDataLastUpdatePref);
  EXPECT_GT(current_time, past_time);
  EXPECT_EQ(current_time, base::Time::Now());
}

TEST_F(AccountPreviewDataServiceTest,
       RegularFetchOfSubsetOfAccountsDoesNotResetTimer) {
  // Make account1 available and cached first, so it won't be refetched.
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");
  MockSuccessfulFetch(&test_url_loader_factory_);

  {
    base::RunLoop run_loop;
    service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
    service_->OnRefreshTokenUpdatedForAccount(account1.GetCoreAccountInfo());
    run_loop.Run();
  }

  // Pre-set the timer last update pref to a past time (e.g. 5 hours ago).
  base::Time past_time = base::Time::Now() - base::Hours(5);
  prefs_.SetTime(prefs::kAccountPreviewDataLastUpdatePref, past_time);

  // Trigger a fetch for account2.
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("account2@gmail.com");
  MockSuccessfulFetch(&test_url_loader_factory_);

  {
    base::RunLoop run_loop;
    service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
    service_->OnRefreshTokenUpdatedForAccount(account2.GetCoreAccountInfo());
    run_loop.Run();
  }

  // Verify that the last update pref was NOT updated because we only fetched
  // 1/2 accounts (subset of accounts).
  base::Time current_time =
      prefs_.GetTime(prefs::kAccountPreviewDataLastUpdatePref);
  EXPECT_EQ(current_time, past_time);
}

TEST_F(AccountPreviewDataServiceTest,
       RemovingNonPreferredAccountDoesNotTriggerRefresh) {
  // 1. Make account2 available and cache it successfully.
  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop2;
  service_->SetFetchCompleteCallbackForTesting(run_loop2.QuitClosure());
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("account2@gmail.com");
  run_loop2.Run();

  ASSERT_TRUE(
      service_->GetAccountPreviewData(account2.GetGaiaId()).has_value());

  // 2. Make account1 available, and fail its fetch (so it remains uncached).
  MockFailedStatsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  MockFailedPreviewsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  base::RunLoop run_loop1;
  service_->SetFetchCompleteCallbackForTesting(run_loop1.QuitClosure());
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");
  run_loop1.Run();

  ASSERT_FALSE(
      service_->GetAccountPreviewData(account1.GetGaiaId()).has_value());

  // Manually set account1 as the preferred account in prefs.
  base::DictValue dict;
  dict.Set("gaia_id", account1.GetGaiaId().ToString());
  prefs_.SetDict(prefs::kAccountPreviewPreference, std::move(dict));

  // Verify that account1 is indeed preferred.
  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account1.GetGaiaId())));

  // Now remove account2 (which is NOT the preferred account).
  // Because it is not the preferred account, OnRefreshTokenRemovedForAccount
  // should NOT trigger a new fetch cycle (i.e. it should NOT call
  // EnsureAllAccountsFetched()) and should NOT clear the preferred account
  // pref. We verify this by asserting that no active fetcher is started for the
  // uncached account1 and the preferred account pref remains intact.
  identity_test_env_.RemoveRefreshTokenForAccount(account2.GetAccountId());

  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account1.GetGaiaId())));

  EXPECT_FALSE(
      service_->GetAccountPreviewData(account2.GetGaiaId()).has_value());
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account1.GetGaiaId()));
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account1.GetGaiaId()).has_value());
}

TEST_F(AccountPreviewDataServiceTest,
       InvalidatingNonPreferredAccountDoesNotTriggerRefresh) {
  // 1. Make account2 available and cache it successfully.
  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop2;
  service_->SetFetchCompleteCallbackForTesting(run_loop2.QuitClosure());
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("account2@gmail.com");
  run_loop2.Run();

  ASSERT_TRUE(
      service_->GetAccountPreviewData(account2.GetGaiaId()).has_value());

  // 2. Make account1 available, and fail its fetch (so it remains uncached).
  MockFailedStatsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  MockFailedPreviewsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  base::RunLoop run_loop1;
  service_->SetFetchCompleteCallbackForTesting(run_loop1.QuitClosure());
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");
  run_loop1.Run();

  ASSERT_FALSE(
      service_->GetAccountPreviewData(account1.GetGaiaId()).has_value());

  // Manually set account1 as the preferred account in prefs.
  base::DictValue dict;
  dict.Set("gaia_id", account1.GetGaiaId().ToString());
  prefs_.SetDict(prefs::kAccountPreviewPreference, std::move(dict));

  // Verify that account1 is indeed preferred.
  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account1.GetGaiaId())));

  // Now invalidate account2 (which is NOT the preferred account) with a
  // persistent error.
  // Because it is not the preferred account, OnRefreshTokenUpdatedForAccount
  // should NOT trigger a new fetch cycle (i.e. it should NOT call
  // EnsureAllAccountsFetched()) and should NOT clear the preferred account
  // pref. We verify this by asserting that no active fetcher is started for the
  // uncached account1 and the preferred account pref remains intact.
  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      account2.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  service_->OnRefreshTokenUpdatedForAccount(account2.GetCoreAccountInfo());

  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account1.GetGaiaId())));

  EXPECT_FALSE(
      service_->GetAccountPreviewData(account2.GetGaiaId()).has_value());
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account1.GetGaiaId()));
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account1.GetGaiaId()).has_value());
}

TEST_F(AccountPreviewDataServiceTest,
       DoesNotStorePreferredAccountWhenFeatureDisabledButRecordsMetrics) {
  base::HistogramTester histogram_tester;

  // Disable preferred account feature flags.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{
          switches::kEnableAccountPreviewPreferredAccount,
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
          switches::kEnableAccountPreviewPreferredAccountFRE,
#endif
      });

  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  // Force write a fake GAIA ID in prefs that is not present in signed-in
  // accounts.
  const GaiaId kFakeGaiaId("fake_preferred_gaia_id");
  base::DictValue dict;
  dict.Set("gaia_id", kFakeGaiaId.ToString());
  prefs_.SetDict(prefs::kAccountPreviewPreference, std::move(dict));

  MockSuccessfulFetch(&test_url_loader_factory_);

  // Sign in and trigger fetch with a different account.
  base::RunLoop run_loop;
  service_->SetAllDataAvailableCallbackForTesting(run_loop.QuitClosure());
  AccountInfo account = MakeRegularPrimaryAccountAvailable(
      "user@gmail.com", ConsentLevel::kSignin);
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(account.GetEmail()), account.GetGaiaId()}});
#endif
  run_loop.Run();

  // Verify that the preferred account in prefs was NOT overwritten by
  // OnAllFetchesCompleted() because the feature flags are disabled, while
  // selection heuristic metrics were still recorded.
  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, kFakeGaiaId)));
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristic.Reason",
      AccountPreviewSelectionReason::kSyncDataScore, 1);
}

TEST_F(AccountPreviewDataServiceTest,
       RecordsDailyBlessedAccountStateWhenFeaturesDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{
          switches::kEnableAccountPreviewPreferredAccount,
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
          switches::kEnableAccountPreviewPreferredAccountFRE,
#endif
          switches::kEnableAccountPreviewSwitchingAccount,
      });
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  base::HistogramTester histogram_tester;
  AllDataAvailableWaiter waiter(service_.get());
  AccountInfo primary = MakeRegularPrimaryAccountAvailable(
      "primary@gmail.com", ConsentLevel::kSignin);
  AccountInfo secondary = MakeRegularAccountAvailable("secondary@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(primary.GetEmail()), primary.GetGaiaId()},
       {std::string(secondary.GetEmail()), secondary.GetGaiaId()}});
#endif
  SimulateSuccessfulFetch(&test_url_loader_factory_);
  SimulateSuccessfulFetch(
      &test_url_loader_factory_, {.password_count = 50},
      {DevicePreview{
          .cache_guid = "other_device",
          .last_updated = base::Time::Now(),
          .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
          .form_factor =
              sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE}});
  waiter.Wait();

  EXPECT_EQ(service_->GetPreferredAccountForSignin(), std::nullopt);
  EXPECT_EQ(service_->GetPreferredAccountForSwitching(), std::nullopt);
  histogram_tester.ExpectUniqueSample(
      "Signin.BlessedAccount.DailyState.SignedIn",
      AccountPreviewMetricsRecorder::BlessedAccountDailyState::
          kOtherAccountWithSwitchingEligible,
      1);
}

#if !BUILDFLAG(IS_CHROMEOS)
// On ChromeOS the primary account is the device account set once at login, so
// there is no sign-in account choice to measure.
TEST_F(AccountPreviewDataServiceTest,
       RecordsBlessedAccountStatusWhenSigningInWithBlessedAccount) {
  auto [account1, account2] = MakeTwoRegularCookieAccounts();
  SetPreferredAccount(account1.GetGaiaId());

  base::HistogramTester histogram_tester;
  SetPrimaryAccountWithAccessPoint(
      account1, signin_metrics::AccessPoint::kBookmarkBubble);

  ExpectBlessedAccountStatus(histogram_tester, "BlessedAccount",
                             signin_metrics::AccessPoint::kBookmarkBubble);
}

TEST_F(AccountPreviewDataServiceTest,
       RecordsBlessedAccountStatusWhenSigningInWithOtherAccount) {
  auto [account1, account2] = MakeTwoRegularCookieAccounts();
  SetPreferredAccount(account1.GetGaiaId());

  base::HistogramTester histogram_tester;
  SetPrimaryAccountWithAccessPoint(account2,
                                   signin_metrics::AccessPoint::kSettings);

  ExpectBlessedAccountStatus(histogram_tester,
                             "OtherAccountWithBlessedAvailable",
                             signin_metrics::AccessPoint::kSettings);
}

TEST_F(AccountPreviewDataServiceTest,
       DoesNotRecordBlessedAccountStatusWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{
          switches::kEnableAccountPreviewPreferredAccount,
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
          switches::kEnableAccountPreviewPreferredAccountFRE,
#endif
      });
  auto [account1, account2] = MakeTwoRegularCookieAccounts();
  SetPreferredAccount(account1.GetGaiaId());

  base::HistogramTester histogram_tester;
  SetPrimaryAccountWithAccessPoint(
      account1, signin_metrics::AccessPoint::kBookmarkBubble);

  EXPECT_THAT(histogram_tester.GetTotalCountsForPrefix(
                  "Signin.BlessedAccount.SigninStatus."),
              testing::IsEmpty());
}

TEST_F(AccountPreviewDataServiceTest, RecordsNoBlessedAccountWhenUnset) {
  auto [account1, account2] = MakeTwoRegularCookieAccounts();

  base::HistogramTester histogram_tester;
  SetPrimaryAccountWithAccessPoint(
      account1, signin_metrics::AccessPoint::kBookmarkBubble);

  ExpectBlessedAccountStatus(histogram_tester, "NoBlessedAccount",
                             signin_metrics::AccessPoint::kBookmarkBubble);
}

TEST_F(AccountPreviewDataServiceTest,
       RecordsNoBlessedAccountWhenPreferredAccountIsNonRegular) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());
  AllDataAvailableWaiter waiter(service_.get());
  AccountInfo managed =
      identity_test_env_.MakeAccountAvailable("user@managed.com");
  identity_test_env_.UpdateAccountInfoForAccount(
      AccountInfo::Builder(managed).SetHostedDomain("managed.com").Build());
  AccountInfo regular = MakeRegularAccountAvailable("regular@gmail.com");
  MaybeSetCookieAccounts({managed, regular});
  SimulateSuccessfulFetch(&test_url_loader_factory_);
  SimulateSuccessfulFetch(&test_url_loader_factory_);
  waiter.Wait();
  // `kNonRegularDefault` persists the managed default in prefs for UI.
  ASSERT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, managed.GetGaiaId())));

  base::HistogramTester histogram_tester;
  SetPrimaryAccountWithAccessPoint(
      managed, signin_metrics::AccessPoint::kBookmarkBubble);

  ExpectBlessedAccountStatus(histogram_tester, "NoBlessedAccount",
                             signin_metrics::AccessPoint::kBookmarkBubble);
}

TEST_F(AccountPreviewDataServiceTest,
       RecordsNoBlessedAccountWhenDefaultAccountTypeIsUnknown) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());
  AllDataAvailableWaiter waiter(service_.get());
  // Leave the default account's management and child status as `kUnknown`.
  AccountInfo unknown_default =
      identity_test_env_.MakeAccountAvailable("unknown@gmail.com");
  ASSERT_EQ(unknown_default.IsManaged(), signin::Tribool::kUnknown);
  ASSERT_EQ(unknown_default.IsChildAccount(), signin::Tribool::kUnknown);
  AccountInfo regular = MakeRegularAccountAvailable("regular@gmail.com");
  MaybeSetCookieAccounts({unknown_default, regular});
  SimulateSuccessfulFetch(&test_url_loader_factory_);
  SimulateSuccessfulFetch(&test_url_loader_factory_);
  waiter.Wait();
  // `kNonRegularDefault` persists the unknown-type default in prefs for UI.
  ASSERT_THAT(
      service_->GetPreferredAccountForSignin(),
      testing::Optional(testing::Field(&AccountPreviewPreference::gaia_id,
                                       unknown_default.GetGaiaId())));

  base::HistogramTester histogram_tester;
  SetPrimaryAccountWithAccessPoint(
      regular, signin_metrics::AccessPoint::kBookmarkBubble);

  ExpectBlessedAccountStatus(histogram_tester, "NoBlessedAccount",
                             signin_metrics::AccessPoint::kBookmarkBubble);
}

TEST_F(AccountPreviewDataServiceTest,
       RecordsNoBlessedAccountWhenPreferredAccountIsNotAvailable) {
  auto [account1, account2] = MakeTwoRegularCookieAccounts();
  SetPreferredAccount(GaiaId("removed_gaia_id"));

  base::HistogramTester histogram_tester;
  SetPrimaryAccountWithAccessPoint(
      account1, signin_metrics::AccessPoint::kBookmarkBubble);

  ExpectBlessedAccountStatus(histogram_tester, "NoBlessedAccount",
                             signin_metrics::AccessPoint::kBookmarkBubble);
}

TEST_F(AccountPreviewDataServiceTest,
       RecordsBlessedAccountStatusWithSingleAccount) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());
  AccountInfo account = MakeRegularAccountAvailable("account@gmail.com");
  MaybeSetCookieAccounts({account});
  SetPreferredAccount(account.GetGaiaId());

  base::HistogramTester histogram_tester;
  SetPrimaryAccountWithAccessPoint(
      account, signin_metrics::AccessPoint::kBookmarkBubble);

  ExpectBlessedAccountStatus(histogram_tester, "SingleAccount",
                             signin_metrics::AccessPoint::kBookmarkBubble);
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
// On Desktop, an account with a refresh token that is not in the Gaia cookie
// jar is not a promo candidate.
TEST_F(AccountPreviewDataServiceTest,
       RecordsSingleAccountWhenOtherAccountIsNotInCookieJar) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());
  AccountInfo account1 = MakeRegularAccountAvailable("account1@gmail.com");
  AccountInfo account2 = MakeRegularAccountAvailable("account2@gmail.com");
  MaybeSetCookieAccounts({account2});
  SetPreferredAccount(account2.GetGaiaId());

  base::HistogramTester histogram_tester;
  SetPrimaryAccountWithAccessPoint(
      account2, signin_metrics::AccessPoint::kBookmarkBubble);

  ExpectBlessedAccountStatus(histogram_tester, "SingleAccount",
                             signin_metrics::AccessPoint::kBookmarkBubble);
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
constexpr base::TimeDelta kDefaultAsyncFetchTimeout = base::Seconds(10);

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSigninAsyncRunsImmediatelyIfAlreadyComputed) {
  base::test::ScopedFeatureList feature_list{
      switches::kEnableAccountPreviewPreferredAccountFRE};
  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop;
  service_->SetAllDataAvailableCallbackForTesting(run_loop.QuitClosure());
  AccountInfo account = MakeRegularPrimaryAccountAvailable(
      "user@gmail.com", ConsentLevel::kSignin);
  run_loop.Run();

  // Preferred account is already stored locally, so the callback is posted
  // without triggering a new fetch.
  base::HistogramTester histograms;
  base::test::TestFuture<std::optional<AccountPreviewPreference>> future;
  base::TimeDelta timeout = kDefaultAsyncFetchTimeout;
  service_->GetPreferredAccountForSigninAsync(future.GetCallback(), timeout);
  EXPECT_FALSE(future.IsReady());
  EXPECT_THAT(future.Get(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account.GetGaiaId())));
  histograms.ExpectTotalCount("Signin.AccountPreview.AllFetchTriggerCause", 0);
  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.AsyncPreferredAccountResult",
      AccountPreviewDataServiceImpl::AsyncPreferredAccountResult::kCached, 1);
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSigninAsyncWaitsForOngoingComputation) {
  base::test::ScopedFeatureList feature_list{
      switches::kEnableAccountPreviewPreferredAccountFRE};

  // Hold the fetch started for the new account until network calls are
  // allowed.
  network_delay_helper_->SetNetworkCallsDelayed(true);
  AccountInfo account = identity_test_env_.MakePrimaryAccountAvailable(
      "user@gmail.com", ConsentLevel::kSignin);

  base::HistogramTester histograms;
  base::test::TestFuture<std::optional<AccountPreviewPreference>> future;
  base::TimeDelta timeout = kDefaultAsyncFetchTimeout;
  service_->GetPreferredAccountForSigninAsync(future.GetCallback(), timeout);
  EXPECT_FALSE(future.IsReady());

  MockSuccessfulFetch(&test_url_loader_factory_);
  network_delay_helper_->SetNetworkCallsDelayed(false);
  EXPECT_THAT(future.Get(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account.GetGaiaId())));
  histograms.ExpectBucketCount(
      "Signin.AccountPreview.AllFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::
          kPreferredAccountMissingForAsyncFetch,
      1);
  histograms.ExpectBucketCount(
      "Signin.AccountPreview.SuccessfulFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::
          kPreferredAccountMissingForAsyncFetch,
      1);
  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.AsyncPreferredAccountResult",
      AccountPreviewDataServiceImpl::AsyncPreferredAccountResult::
          kFetchedWithResult,
      1);
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSigninAsyncForcesFetchWhenNotComputed) {
  base::test::ScopedFeatureList feature_list{
      switches::kEnableAccountPreviewPreferredAccountFRE};

  // Initial fetch fails so no preferred account is stored locally.
  MockFailedStatsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  MockFailedPreviewsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  base::RunLoop run_loop_fail;
  service_->SetAllDataAvailableCallbackForTesting(run_loop_fail.QuitClosure());
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");
  run_loop_fail.Run();
  ASSERT_EQ(std::nullopt, service_->GetPreferredAccountForSignin());

  // Requesting the preferred account forces a new fetch even though accounts
  // have not mutated since the last fetch.
  base::HistogramTester histograms;
  MockSuccessfulFetch(&test_url_loader_factory_);
  base::test::TestFuture<std::optional<AccountPreviewPreference>> future;
  service_->GetPreferredAccountForSigninAsync(future.GetCallback(),
                                              kDefaultAsyncFetchTimeout);
  EXPECT_THAT(future.Get(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account.GetGaiaId())));
  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.AllFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::
          kPreferredAccountMissingForAsyncFetch,
      1);
  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.SuccessfulFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::
          kPreferredAccountMissingForAsyncFetch,
      1);
  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.AsyncPreferredAccountResult",
      AccountPreviewDataServiceImpl::AsyncPreferredAccountResult::
          kFetchedWithResult,
      1);
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSigninAsyncFetchedWithoutResult) {
  base::test::ScopedFeatureList feature_list{
      switches::kEnableAccountPreviewPreferredAccountFRE};

  MockFailedStatsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  MockFailedPreviewsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  base::RunLoop run_loop_fail;
  service_->SetAllDataAvailableCallbackForTesting(run_loop_fail.QuitClosure());
  identity_test_env_.MakeAccountAvailable("user@gmail.com");
  run_loop_fail.Run();
  ASSERT_EQ(std::nullopt, service_->GetPreferredAccountForSignin());

  base::HistogramTester histograms;
  base::test::TestFuture<std::optional<AccountPreviewPreference>> future;
  service_->GetPreferredAccountForSigninAsync(future.GetCallback(),
                                              kDefaultAsyncFetchTimeout);
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(std::nullopt, future.Get());
  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.AllFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::
          kPreferredAccountMissingForAsyncFetch,
      1);
  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.AsyncPreferredAccountResult",
      AccountPreviewDataServiceImpl::AsyncPreferredAccountResult::
          kFetchedWithoutResult,
      1);
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSigninAsyncRunsWithNulloptIfSigninDisallowed) {
  base::test::ScopedFeatureList feature_list{
      switches::kEnableAccountPreviewPreferredAccountFRE};
  network_delay_helper_->SetNetworkCallsDelayed(true);
  identity_test_env_.MakePrimaryAccountAvailable("user@gmail.com",
                                                 ConsentLevel::kSignin);
  base::HistogramTester histograms;
  base::test::TestFuture<std::optional<AccountPreviewPreference>>
      reentrant_future;
  bool callback_ran = false;
  service_->GetPreferredAccountForSigninAsync(
      base::BindLambdaForTesting(
          [&](std::optional<AccountPreviewPreference> pref) {
            callback_ran = true;
            EXPECT_EQ(std::nullopt, pref);
            // Re-entrant call must not be stranded on a stale barrier and must
            // run its callback asynchronously.
            service_->GetPreferredAccountForSigninAsync(
                reentrant_future.GetCallback(), kDefaultAsyncFetchTimeout);
            EXPECT_FALSE(reentrant_future.IsReady());
          }),
      kDefaultAsyncFetchTimeout);
  EXPECT_FALSE(callback_ran);

  prefs_.SetBoolean(prefs::kSigninAllowed, false);
  EXPECT_FALSE(callback_ran);
  EXPECT_EQ(std::nullopt, reentrant_future.Get());
  EXPECT_TRUE(callback_ran);
  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.AsyncPreferredAccountResult",
      AccountPreviewDataServiceImpl::AsyncPreferredAccountResult::kCancelled,
      1);
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSigninAsyncRunsWithNulloptOnShutdown) {
  base::test::ScopedFeatureList feature_list{
      switches::kEnableAccountPreviewPreferredAccountFRE};
  network_delay_helper_->SetNetworkCallsDelayed(true);
  identity_test_env_.MakePrimaryAccountAvailable("user@gmail.com",
                                                 ConsentLevel::kSignin);
  base::HistogramTester histograms;
  base::test::TestFuture<std::optional<AccountPreviewPreference>> future;
  service_->GetPreferredAccountForSigninAsync(future.GetCallback(),
                                              kDefaultAsyncFetchTimeout);
  EXPECT_FALSE(future.IsReady());

  service_->OnIdentityManagerShutdown(identity_test_env_.identity_manager());
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(std::nullopt, future.Get());
  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.AsyncPreferredAccountResult",
      AccountPreviewDataServiceImpl::AsyncPreferredAccountResult::kCancelled,
      1);
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSigninAsyncRunsWithNulloptIfFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{switches::kEnableAccountPreviewPreferredAccount},
      /*disabled_features=*/{
          switches::kEnableAccountPreviewPreferredAccountFRE});
  base::DictValue dict;
  dict.Set("gaia_id", "gaia_id");
  prefs_.SetDict(prefs::kAccountPreviewPreference, std::move(dict));

  base::HistogramTester histograms;
  base::test::TestFuture<std::optional<AccountPreviewPreference>> future;
  service_->GetPreferredAccountForSigninAsync(future.GetCallback(),
                                              kDefaultAsyncFetchTimeout);
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(std::nullopt, future.Get());
  histograms.ExpectTotalCount(
      "Signin.AccountPreview.AsyncPreferredAccountResult", 0);
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSigninAsyncWaitsForTokensLoadedOnStartup) {
  base::test::ScopedFeatureList feature_list{
      switches::kEnableAccountPreviewPreferredAccountFRE};

  // Destroy the service created in SetUp.
  network_delay_helper_ = nullptr;
  service_.reset();

  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");
  identity_test_env_.ResetToAccountsNotYetLoadedFromDiskState();
  // Set last update pref to now so the periodic timer does not fire on startup,
  // verifying that `GetPreferredAccountForSigninAsync()` defers its own fetch.
  prefs_.SetTime(prefs::kAccountPreviewDataLastUpdatePref, base::Time::Now());

  auto helper = std::make_unique<TestWaitForNetworkCallbackHelper>();
  network_delay_helper_ = helper.get();
  service_ = std::make_unique<AccountPreviewDataServiceImpl>(
      identity_test_env_.signin_client(), identity_test_env_.identity_manager(),
      &sync_service_, &local_state_, &prefs_,
      test_url_loader_factory_.GetSafeWeakWrapper(), std::move(helper),
      version_info::Channel::UNKNOWN, &profile_metrics_service_);

  ASSERT_FALSE(identity_test_env_.identity_manager()->AreRefreshTokensLoaded());

  base::HistogramTester histograms;
  base::test::TestFuture<std::optional<AccountPreviewPreference>> future;
  service_->GetPreferredAccountForSigninAsync(future.GetCallback(),
                                              kDefaultAsyncFetchTimeout);
  EXPECT_FALSE(future.IsReady());

  MockSuccessfulFetch(&test_url_loader_factory_);
  identity_test_env_.ReloadAccountsFromDisk();

  EXPECT_THAT(future.Get(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account.GetGaiaId())));
  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.AllFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::
          kPreferredAccountMissingForAsyncFetch,
      1);
  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.AsyncPreferredAccountResult",
      AccountPreviewDataServiceImpl::AsyncPreferredAccountResult::
          kFetchedWithResult,
      1);
}

TEST_F(
    AccountPreviewDataServiceTest,
    GetPreferredAccountForSigninAsyncResolvesWithNulloptWhenNoAccountsLoaded) {
  base::test::ScopedFeatureList feature_list{
      switches::kEnableAccountPreviewPreferredAccountFRE};

  network_delay_helper_ = nullptr;
  service_.reset();

  identity_test_env_.ResetToAccountsNotYetLoadedFromDiskState();
  prefs_.ClearPref(prefs::kAccountPreviewDataLastUpdatePref);

  auto helper = std::make_unique<TestWaitForNetworkCallbackHelper>();
  network_delay_helper_ = helper.get();
  service_ = std::make_unique<AccountPreviewDataServiceImpl>(
      identity_test_env_.signin_client(), identity_test_env_.identity_manager(),
      &sync_service_, &local_state_, &prefs_,
      test_url_loader_factory_.GetSafeWeakWrapper(), std::move(helper),
      version_info::Channel::UNKNOWN, &profile_metrics_service_);

  base::HistogramTester histograms;
  base::test::TestFuture<std::optional<AccountPreviewPreference>> future;
  service_->GetPreferredAccountForSigninAsync(future.GetCallback(),
                                              kDefaultAsyncFetchTimeout);
  EXPECT_FALSE(future.IsReady());

  identity_test_env_.ReloadAccountsFromDisk();
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(std::nullopt, future.Get());
  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.AsyncPreferredAccountResult",
      AccountPreviewDataServiceImpl::AsyncPreferredAccountResult::kCancelled,
      1);

  // Subsequent requests when tokens are already loaded and no accounts exist
  // also resolve asynchronously with `std::nullopt`.
  base::test::TestFuture<std::optional<AccountPreviewPreference>> second_future;
  service_->GetPreferredAccountForSigninAsync(second_future.GetCallback(),
                                              kDefaultAsyncFetchTimeout);
  EXPECT_FALSE(second_future.IsReady());
  EXPECT_EQ(std::nullopt, second_future.Get());
  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.AsyncPreferredAccountResult",
      AccountPreviewDataServiceImpl::AsyncPreferredAccountResult::kCancelled,
      2);
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSigninAsyncCancelledWhenRateLimited) {
  base::test::ScopedFeatureList feature_list{
      switches::kEnableAccountPreviewPreferredAccountFRE};

  Mock429Fetch(&test_url_loader_factory_);
  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  identity_test_env_.MakeAccountAvailable("user@gmail.com");
  run_loop.Run();

  test_url_loader_factory_.ClearResponses();
  ASSERT_TRUE(service_->IsRateLimitedForTesting());
  ASSERT_EQ(std::nullopt, service_->GetPreferredAccountForSignin());

  base::HistogramTester histograms;
  base::test::TestFuture<std::optional<AccountPreviewPreference>> future;
  service_->GetPreferredAccountForSigninAsync(future.GetCallback(),
                                              kDefaultAsyncFetchTimeout);
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(std::nullopt, future.Get());
  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.AsyncPreferredAccountResult",
      AccountPreviewDataServiceImpl::AsyncPreferredAccountResult::kCancelled,
      1);
}

TEST_F(AccountPreviewDataServiceTest,
       StoresPreferredAccountWhenFREFeatureEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{switches::kEnableAccountPreviewPreferredAccountFRE},
      /*disabled_features=*/{switches::kEnableAccountPreviewPreferredAccount});

  network_delay_helper_->SetNetworkCallsDelayed(true);
  AccountInfo account = identity_test_env_.MakePrimaryAccountAvailable(
      "user@gmail.com", ConsentLevel::kSignin);
  base::test::TestFuture<std::optional<AccountPreviewPreference>> future;
  service_->GetPreferredAccountForSigninAsync(future.GetCallback(),
                                              kDefaultAsyncFetchTimeout);
  EXPECT_FALSE(future.IsReady());

  MockSuccessfulFetch(&test_url_loader_factory_);
  network_delay_helper_->SetNetworkCallsDelayed(false);
  EXPECT_THAT(future.Get(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account.GetGaiaId())));
  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account.GetGaiaId())));

  base::test::TestFuture<std::optional<AccountPreviewPreference>>
      account_future;
  service_->GetPreviewPreferenceForAccount(account.GetGaiaId(),
                                           account_future.GetCallback());
  EXPECT_THAT(account_future.Get(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account.GetGaiaId())));
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSigninAsyncReturnsNulloptOnTimeout) {
  base::test::ScopedFeatureList feature_list{
      switches::kEnableAccountPreviewPreferredAccountFRE};

  // Hold the fetch started to let the timer expire.
  network_delay_helper_->SetNetworkCallsDelayed(true);
  AccountInfo account = identity_test_env_.MakePrimaryAccountAvailable(
      "user@gmail.com", ConsentLevel::kSignin);

  base::HistogramTester histograms;
  base::test::TestFuture<std::optional<AccountPreviewPreference>> future;
  base::TimeDelta timeout = base::Seconds(5);
  service_->GetPreferredAccountForSigninAsync(future.GetCallback(), timeout);
  EXPECT_FALSE(future.IsReady());
  task_environment_.FastForwardBy(timeout);
  // Timeout should cause the future to resolve with nullopt.
  EXPECT_TRUE(future.IsReady());
  EXPECT_THAT(future.Get(), std::nullopt);
  // Complete the fetch to check that result is not lost after timeout.
  AllDataAvailableWaiter waiter(service_.get());
  MockSuccessfulFetch(&test_url_loader_factory_);
  network_delay_helper_->SetNetworkCallsDelayed(false);
  waiter.Wait();
  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account.GetGaiaId())));
  histograms.ExpectBucketCount(
      "Signin.AccountPreview.AllFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::
          kPreferredAccountMissingForAsyncFetch,
      1);
  histograms.ExpectBucketCount(
      "Signin.AccountPreview.SuccessfulFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::
          kPreferredAccountMissingForAsyncFetch,
      1);
  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.AsyncPreferredAccountResult",
      AccountPreviewDataServiceImpl::AsyncPreferredAccountResult::kTimeout, 1);
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSigninAsyncMultipleRequests) {
  base::test::ScopedFeatureList feature_list{
      switches::kEnableAccountPreviewPreferredAccountFRE};

  network_delay_helper_->SetNetworkCallsDelayed(true);
  AccountInfo account = identity_test_env_.MakePrimaryAccountAvailable(
      "user@gmail.com", ConsentLevel::kSignin);

  base::HistogramTester histograms;
  base::test::TestFuture<std::optional<AccountPreviewPreference>> short_future;
  base::test::TestFuture<std::optional<AccountPreviewPreference>> long_future;
  service_->GetPreferredAccountForSigninAsync(short_future.GetCallback(),
                                              base::Seconds(2));
  service_->GetPreferredAccountForSigninAsync(long_future.GetCallback(),
                                              base::Seconds(10));
  EXPECT_FALSE(short_future.IsReady());
  EXPECT_FALSE(long_future.IsReady());

  // Advance past the shorter timeout: only the first request times out.
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_TRUE(short_future.IsReady());
  EXPECT_EQ(std::nullopt, short_future.Get());
  EXPECT_FALSE(long_future.IsReady());
  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.AsyncPreferredAccountResult",
      AccountPreviewDataServiceImpl::AsyncPreferredAccountResult::kTimeout, 1);

  // Complete the fetch before the longer timeout expires.
  MockSuccessfulFetch(&test_url_loader_factory_);
  network_delay_helper_->SetNetworkCallsDelayed(false);
  EXPECT_THAT(long_future.Get(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account.GetGaiaId())));
  histograms.ExpectBucketCount(
      "Signin.AccountPreview.AsyncPreferredAccountResult",
      AccountPreviewDataServiceImpl::AsyncPreferredAccountResult::kTimeout, 1);
  histograms.ExpectBucketCount(
      "Signin.AccountPreview.AsyncPreferredAccountResult",
      AccountPreviewDataServiceImpl::AsyncPreferredAccountResult::
          kFetchedWithResult,
      1);
  histograms.ExpectTotalCount(
      "Signin.AccountPreview.AsyncPreferredAccountResult", 2);
}

#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

TEST_F(AccountPreviewDataServiceTest,
       RecordsSelectionHeuristicScoreMetricsOnPreferredAccountComputed) {
  base::HistogramTester histogram_tester;

  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  MockSuccessfulFetch(&test_url_loader_factory_);

  base::RunLoop run_loop;
  service_->SetAllDataAvailableCallbackForTesting(run_loop.QuitClosure());
  AccountInfo account = MakeRegularPrimaryAccountAvailable(
      "user@gmail.com", ConsentLevel::kSignin);
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(account.GetEmail()), account.GetGaiaId()}});
#endif
  run_loop.Run();

  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristic.Reason",
      AccountPreviewSelectionReason::kSyncDataScore, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.PrimaryAccount.SingleAccount", 1);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.PreferredAccount.SingleAccount", 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristicScore.IsPrimaryDifferentFromPreferred"
      ".SingleAccount",
      false, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.OtherAccount", 0);
  EXPECT_FALSE(
      prefs_
          .GetTime(
              prefs::kAccountPreviewSelectionHeuristicScoresLastRecordedPref)
          .is_null());
}

TEST_F(AccountPreviewDataServiceTest,
       RecordsSelectionHeuristicReasonMetricsOnNonSyncReason) {
  base::HistogramTester histogram_tester;

  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  MockSuccessfulFetch(&test_url_loader_factory_);

  base::RunLoop run_loop;
  service_->SetAllDataAvailableCallbackForTesting(run_loop.QuitClosure());
  AccountInfo account = identity_test_env_.MakePrimaryAccountAvailable(
      "user@managed.com", ConsentLevel::kSignin);
  identity_test_env_.UpdateAccountInfoForAccount(
      AccountInfo::Builder(account).SetHostedDomain("managed.com").Build());
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(account.GetEmail()), account.GetGaiaId()}});
#endif
  run_loop.Run();

  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristic.Reason",
      AccountPreviewSelectionReason::kNonRegularDefault, 1);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.PrimaryAccount.SingleAccount", 0);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.PreferredAccount.SingleAccount", 0);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.IsPrimaryDifferentFromPreferred"
      ".SingleAccount",
      0);
  histogram_tester.ExpectTotalCount(
      "Signin.SelectionHeuristicScore.OtherAccount", 0);
  EXPECT_FALSE(
      prefs_
          .GetTime(
              prefs::kAccountPreviewSelectionHeuristicScoresLastRecordedPref)
          .is_null());
}

TEST_F(AccountPreviewDataServiceTest,
       RecordsSwitchingHeuristicMetricsWhenSignedInWithMultipleAccounts) {
  base::HistogramTester histogram_tester;

  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  MockSuccessfulFetch(&test_url_loader_factory_);

  base::RunLoop run_loop;
  service_->SetAllDataAvailableCallbackForTesting(run_loop.QuitClosure());
  AccountInfo primary = MakeRegularPrimaryAccountAvailable(
      "primary@gmail.com", ConsentLevel::kSignin);
  AccountInfo secondary = MakeRegularAccountAvailable("secondary@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(primary.GetEmail()), primary.GetGaiaId()},
       {std::string(secondary.GetEmail()), secondary.GetGaiaId()}});
#endif
  run_loop.Run();

  histogram_tester.ExpectUniqueSample(
      "Signin.SwitchingHeuristic.WouldShowPromo2",
      AccountSwitchingSelectionOutcome::
          kWouldNotShowNoSecondaryWithOtherDevices,
      1);
  EXPECT_FALSE(
      prefs_.GetTime(prefs::kAccountPreviewSwitchingHeuristicLastRecordedPref)
          .is_null());
}

TEST_F(AccountPreviewDataServiceTest,
       RecordsSwitchingHeuristicNoPrimaryWhenSignedOut) {
  base::HistogramTester histogram_tester;

  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  MockSuccessfulFetch(&test_url_loader_factory_);

  base::RunLoop run_loop;
  service_->SetAllDataAvailableCallbackForTesting(run_loop.QuitClosure());
  AccountInfo acc1 = identity_test_env_.MakeAccountAvailable("acc1@gmail.com");
  AccountInfo acc2 = identity_test_env_.MakeAccountAvailable("acc2@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(acc1.GetEmail()), acc1.GetGaiaId()},
       {std::string(acc2.GetEmail()), acc2.GetGaiaId()}});
#endif
  run_loop.Run();

  histogram_tester.ExpectUniqueSample(
      "Signin.SwitchingHeuristic.WouldShowPromo2",
      AccountSwitchingSelectionOutcome::kWouldNotShowNoPrimaryAccount, 1);
}

TEST_F(AccountPreviewDataServiceTest,
       RecordsSwitchingHeuristicMissingPreviewDataOnFetchFailure) {
  base::HistogramTester histogram_tester;

  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  MockFailedStatsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  MockFailedPreviewsFetch(&test_url_loader_factory_, net::ERR_FAILED);

  base::RunLoop run_loop;
  service_->SetAllDataAvailableCallbackForTesting(run_loop.QuitClosure());
  AccountInfo primary = MakeRegularPrimaryAccountAvailable(
      "primary@gmail.com", ConsentLevel::kSignin);
  AccountInfo secondary = MakeRegularAccountAvailable("secondary@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(primary.GetEmail()), primary.GetGaiaId()},
       {std::string(secondary.GetEmail()), secondary.GetGaiaId()}});
#endif
  run_loop.Run();

  histogram_tester.ExpectUniqueSample(
      "Signin.SwitchingHeuristic.WouldShowPromo2",
      AccountSwitchingSelectionOutcome::kWouldNotShowPrimaryMissingPreviewData,
      1);
}

TEST_F(AccountPreviewDataServiceTest, GetPreferredAccountForSwitching) {
  EXPECT_EQ(service_->GetPreferredAccountForSwitching(), std::nullopt);

  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  AllDataAvailableWaiter waiter(service_.get());
  AccountInfo primary = MakeRegularPrimaryAccountAvailable(
      "primary@gmail.com", ConsentLevel::kSignin);
  AccountInfo secondary = MakeRegularAccountAvailable("secondary@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(primary.GetEmail()), primary.GetGaiaId()},
       {std::string(secondary.GetEmail()), secondary.GetGaiaId()}});
#endif

  // Resolve primary with 0 data, and secondary with passwords above median and
  // another device.
  SimulateSuccessfulFetch(&test_url_loader_factory_);
  SimulateSuccessfulFetch(
      &test_url_loader_factory_, {.password_count = 50},
      {DevicePreview{
          .cache_guid = "other_device",
          .last_updated = base::Time::Now(),
          .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
          .form_factor =
              sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE}});
  waiter.Wait();

  std::optional<AccountPreviewPreference> switching_pref =
      service_->GetPreferredAccountForSwitching();
  ASSERT_TRUE(switching_pref.has_value());
  EXPECT_EQ(switching_pref->gaia_id, secondary.GetGaiaId());
  EXPECT_EQ(switching_pref->other_device_info.form_factor,
            sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE);
  EXPECT_THAT(switching_pref->preferred_data_types,
              testing::ElementsAre(PreferredDataTypeInfo{
                  .data_type = syncer::PASSWORDS,
                  .quartile = SyncDataQuartile::kMedianToQ3,
              }));
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSwitchingNotOfferedWhenPrimaryHasOtherDevices) {
  base::HistogramTester histogram_tester;

  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  AllDataAvailableWaiter waiter(service_.get());
  AccountInfo primary = MakeRegularPrimaryAccountAvailable(
      "primary@gmail.com", ConsentLevel::kSignin);
  AccountInfo secondary = MakeRegularAccountAvailable("secondary@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(primary.GetEmail()), primary.GetGaiaId()},
       {std::string(secondary.GetEmail()), secondary.GetGaiaId()}});
#endif

  const std::vector<DevicePreview> other_devices = {DevicePreview{
      .cache_guid = "other_device",
      .last_updated = base::Time::Now(),
      .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE}};

  // Resolve primary with 0 data but signed in to another device, and secondary
  // with passwords above median and another device.
  SimulateSuccessfulFetch(&test_url_loader_factory_, {}, other_devices);
  SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 50},
                          other_devices);
  waiter.Wait();

  EXPECT_EQ(service_->GetPreferredAccountForSwitching(), std::nullopt);
  histogram_tester.ExpectUniqueSample(
      "Signin.SwitchingHeuristic.WouldShowPromo2",
      AccountSwitchingSelectionOutcome::kWouldNotShowPrimaryHasOtherDevices, 1);
}

TEST_F(AccountPreviewDataServiceTest,
       DoesNotStoreSwitchingAccountWhenFeatureDisabledButRecordsMetrics) {
  base::HistogramTester histogram_tester;

  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{switches::kEnableAccountPreviewSwitchingAccount});

  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  AllDataAvailableWaiter waiter(service_.get());
  AccountInfo primary = MakeRegularPrimaryAccountAvailable(
      "primary@gmail.com", ConsentLevel::kSignin);
  AccountInfo secondary = MakeRegularAccountAvailable("secondary@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(primary.GetEmail()), primary.GetGaiaId()},
       {std::string(secondary.GetEmail()), secondary.GetGaiaId()}});
#endif

  SimulateSuccessfulFetch(&test_url_loader_factory_);
  SimulateSuccessfulFetch(
      &test_url_loader_factory_, {.password_count = 50},
      {DevicePreview{
          .cache_guid = "other_device",
          .last_updated = base::Time::Now(),
          .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
          .form_factor =
              sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE}});
  waiter.Wait();

  EXPECT_EQ(service_->GetPreferredAccountForSwitching(), std::nullopt);
  histogram_tester.ExpectUniqueSample(
      "Signin.SwitchingHeuristic.WouldShowPromo2",
      AccountSwitchingSelectionOutcome::kWouldShowLowPrimaryScore, 1);
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSwitchingUpdatedOnPrimaryAccountChanged) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  AllDataAvailableWaiter waiter(service_.get());
  AccountInfo acc1 = MakeRegularAccountAvailable("acc1@gmail.com");
  AccountInfo acc2 = MakeRegularAccountAvailable("acc2@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(acc1.GetEmail()), acc1.GetGaiaId()},
       {std::string(acc2.GetEmail()), acc2.GetGaiaId()}});
#endif

  // Resolve acc1 with 0 data, and acc2 with passwords and another device.
  SimulateSuccessfulFetch(&test_url_loader_factory_);
  SimulateSuccessfulFetch(
      &test_url_loader_factory_, {.password_count = 50},
      {DevicePreview{
          .cache_guid = "other_device",
          .last_updated = base::Time::Now(),
          .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
          .form_factor =
              sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE}});
  waiter.Wait();

  // Signed out initially: no switching account.
  EXPECT_EQ(service_->GetPreferredAccountForSwitching(), std::nullopt);

  base::HistogramTester histograms;

  // Sign in with acc1 (which already has a valid refresh token and cached
  // preview data). OnPrimaryAccountChanged should recompute and store acc2 as
  // the switching account.
  identity_test_env_.identity_manager()
      ->GetPrimaryAccountMutator()
      ->SetPrimaryAccount(acc1.GetAccountId(), ConsentLevel::kSignin,
                          signin_metrics::AccessPoint::kSettings);
  EXPECT_THAT(service_->GetPreferredAccountForSwitching(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, acc2.GetGaiaId())));
  histograms.ExpectBucketCount(
      "Signin.AccountPreview.TriggerCauseWithAllCachesAvailable",
      AccountPreviewDataServiceImpl::FetchTriggerCause::kPrimaryAccountSet, 1);

  // Clear the primary account while keeping tokens: switching account should be
  // cleared and recomputation triggered with kPrimaryAccountCleared.
  identity_test_env_.identity_manager()
      ->GetPrimaryAccountMutator()
      ->RemovePrimaryAccountButKeepTokens(
          signin_metrics::ProfileSignout::kTest);
  EXPECT_EQ(service_->GetPreferredAccountForSwitching(), std::nullopt);
  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, acc2.GetGaiaId())));
  histograms.ExpectBucketCount(
      "Signin.AccountPreview.TriggerCauseWithAllCachesAvailable",
      AccountPreviewDataServiceImpl::FetchTriggerCause::kPrimaryAccountCleared,
      1);

  // Sign in again and clear the primary account (removing all tokens): both
  // switching and signin accounts should be cleared.
  identity_test_env_.identity_manager()
      ->GetPrimaryAccountMutator()
      ->SetPrimaryAccount(acc1.GetAccountId(), ConsentLevel::kSignin,
                          signin_metrics::AccessPoint::kSettings);
  EXPECT_THAT(service_->GetPreferredAccountForSwitching(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, acc2.GetGaiaId())));
  identity_test_env_.ClearPrimaryAccount();
  EXPECT_EQ(service_->GetPreferredAccountForSwitching(), std::nullopt);
  EXPECT_EQ(service_->GetPreferredAccountForSignin(), std::nullopt);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSwitchingRecomputedOnSwitchingAccountRemoved) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  AllDataAvailableWaiter waiter(service_.get());
  AccountInfo primary = MakeRegularPrimaryAccountAvailable(
      "primary@gmail.com", ConsentLevel::kSignin);
  AccountInfo sec1 = MakeRegularAccountAvailable("sec1@gmail.com");
  AccountInfo sec2 = MakeRegularAccountAvailable("sec2@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(primary.GetEmail()), primary.GetGaiaId()},
       {std::string(sec1.GetEmail()), sec1.GetGaiaId()},
       {std::string(sec2.GetEmail()), sec2.GetGaiaId()}});
#endif

  const std::vector<DevicePreview> other_devices = {DevicePreview{
      .cache_guid = "other_device",
      .last_updated = base::Time::Now(),
      .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE}};

  // Primary has 0 data, sec1 has high passwords (100), sec2 has medium
  // passwords (50).
  SimulateSuccessfulFetch(&test_url_loader_factory_);
  SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 100},
                          other_devices);
  SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 50},
                          other_devices);
  waiter.Wait();

  EXPECT_THAT(service_->GetPreferredAccountForSwitching(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, sec1.GetGaiaId())));

  // Remove sec1 (current switching account). Should recompute and select sec2.
  identity_test_env_.RemoveRefreshTokenForAccount(sec1.GetAccountId());
  EXPECT_THAT(service_->GetPreferredAccountForSwitching(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, sec2.GetGaiaId())));

  // Remove sec2. Should clear switching account.
  identity_test_env_.RemoveRefreshTokenForAccount(sec2.GetAccountId());
  EXPECT_EQ(service_->GetPreferredAccountForSwitching(), std::nullopt);
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSwitchingUpdatedOnPrimaryAccountReauthenticated) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  AllDataAvailableWaiter waiter(service_.get());
  AccountInfo primary = MakeRegularPrimaryAccountAvailable(
      "primary@gmail.com", ConsentLevel::kSignin);
  AccountInfo sec = MakeRegularAccountAvailable("sec@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(primary.GetEmail()), primary.GetGaiaId()},
       {std::string(sec.GetEmail()), sec.GetGaiaId()}});
#endif

  const std::vector<DevicePreview> other_devices = {DevicePreview{
      .cache_guid = "other_device",
      .last_updated = base::Time::Now(),
      .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE}};

  // Primary has 0 passwords and sec has 50 passwords, so sec is selected as
  // the switching account.
  SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 0});
  SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 50},
                          other_devices);
  waiter.Wait();

  EXPECT_THAT(service_->GetPreferredAccountForSwitching(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, sec.GetGaiaId())));

  // Invalidate primary account with a persistent error (Signin Pending). It
  // should clear the switching account and recompute.
  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      primary.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  EXPECT_EQ(service_->GetPreferredAccountForSwitching(), std::nullopt);
  EXPECT_FALSE(
      service_->GetAccountPreviewData(primary.GetGaiaId()).has_value());

  // Re-authenticate the primary account. It should re-fetch the primary
  // account and recompute sec as the switching account.
  AllDataAvailableWaiter reauth_waiter(service_.get());
  identity_test_env_.SetRefreshTokenForPrimaryAccount();
  SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 0});
  reauth_waiter.Wait();

  EXPECT_THAT(service_->GetPreferredAccountForSwitching(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, sec.GetGaiaId())));
}

TEST_F(AccountPreviewDataServiceTest, ReadPreviewPreferenceFromPrefsDataTypes) {
  base::DictValue dict;
  dict.Set("gaia_id", "test_gaia_id");
  base::ListValue data_types_list;

  base::DictValue bookmarks_dict;
  bookmarks_dict.Set("data_type",
                     syncer::DataTypeToStableIdentifier(syncer::BOOKMARKS));
  bookmarks_dict.Set("quartile",
                     static_cast<int>(SyncDataQuartile::kMedianToQ3));
  data_types_list.Append(std::move(bookmarks_dict));

  base::DictValue invalid_dict;
  invalid_dict.Set("data_type", -1);
  invalid_dict.Set("quartile", 1);
  data_types_list.Append(std::move(invalid_dict));

  base::DictValue passwords_dict;
  passwords_dict.Set("data_type",
                     syncer::DataTypeToStableIdentifier(syncer::PASSWORDS));
  passwords_dict.Set("quartile", static_cast<int>(SyncDataQuartile::kAboveQ3));
  data_types_list.Append(std::move(passwords_dict));

  dict.Set("data_types", std::move(data_types_list));

  prefs_.SetDict(prefs::kAccountPreviewPreference, std::move(dict));

  EXPECT_THAT(
      service_->GetPreferredAccountForSignin(),
      testing::Optional(testing::AllOf(
          testing::Field(&AccountPreviewPreference::gaia_id,
                         GaiaId("test_gaia_id")),
          testing::Field(&AccountPreviewPreference::preferred_data_types,
                         testing::ElementsAre(
                             PreferredDataTypeInfo{
                                 .data_type = syncer::BOOKMARKS,
                                 .quartile = SyncDataQuartile::kMedianToQ3},
                             PreferredDataTypeInfo{
                                 .data_type = syncer::PASSWORDS,
                                 .quartile = SyncDataQuartile::kAboveQ3})))));
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
TEST_F(AccountPreviewDataServiceTest, LogsFetchTriggerCause) {
  base::HistogramTester histograms;

  // 1. Trigger cause by token update (sign in / update).
  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop1;
  service_->SetFetchCompleteCallbackForTesting(run_loop1.QuitClosure());
  AccountInfo account_info =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");
  run_loop1.Run();

  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.AllFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::kRefreshTokenUpdated,
      1);
  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.SuccessfulFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::kRefreshTokenUpdated,
      1);

  // 2. Trigger cause by token removal (sign out / removal).
  // Make account2 available and fail its fetch so it remains uncached.
  MockFailedStatsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  MockFailedPreviewsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  base::RunLoop run_loop_fail;
  service_->SetFetchCompleteCallbackForTesting(run_loop_fail.QuitClosure());
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("account2@gmail.com");
  run_loop_fail.Run();

  // Manually set account_info as preferred account so removing it triggers a
  // refresh.
  base::DictValue dict;
  dict.Set("gaia_id", account_info.GetGaiaId().ToString());
  prefs_.SetDict(prefs::kAccountPreviewPreference, std::move(dict));

  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop2;
  service_->SetFetchCompleteCallbackForTesting(run_loop2.QuitClosure());
  identity_test_env_.RemoveRefreshTokenForAccount(account_info.GetAccountId());
  run_loop2.Run();

  histograms.ExpectBucketCount(
      "Signin.AccountPreview.AllFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::kRefreshTokenRemoved,
      1);
  histograms.ExpectBucketCount(
      "Signin.AccountPreview.SuccessfulFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::kRefreshTokenRemoved,
      1);

  // 3. Trigger cause by periodic refresh.
  // Fast forward the time by 24 hours.
  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop3;
  service_->SetFetchCompleteCallbackForTesting(run_loop3.QuitClosure());
  task_environment_.FastForwardBy(base::Hours(24));
  run_loop3.Run();

  histograms.ExpectBucketCount(
      "Signin.AccountPreview.AllFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::kPeriodicRefresh, 1);
  histograms.ExpectBucketCount(
      "Signin.AccountPreview.SuccessfulFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::kPeriodicRefresh, 1);

  // 4. Trigger cause by token invalidation (persistent error on preferred
  // account). Make account3 available and fail its fetch so it remains
  // uncached.
  MockFailedStatsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  MockFailedPreviewsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  base::RunLoop run_loop_fail2;
  service_->SetFetchCompleteCallbackForTesting(run_loop_fail2.QuitClosure());
  AccountInfo account3 =
      identity_test_env_.MakeAccountAvailable("account3@gmail.com");
  run_loop_fail2.Run();

  // Manually set account2 as preferred account so invalidating it triggers a
  // refresh.
  base::DictValue dict2;
  dict2.Set("gaia_id", account2.GetGaiaId().ToString());
  prefs_.SetDict(prefs::kAccountPreviewPreference, std::move(dict2));

  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop4;
  service_->SetFetchCompleteCallbackForTesting(run_loop4.QuitClosure());
  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      account2.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  run_loop4.Run();

  histograms.ExpectBucketCount("Signin.AccountPreview.AllFetchTriggerCause",
                               AccountPreviewDataServiceImpl::
                                   FetchTriggerCause::kRefreshTokenInvalidated,
                               1);
  histograms.ExpectBucketCount(
      "Signin.AccountPreview.SuccessfulFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::
          kRefreshTokenInvalidated,
      1);

  // 5. Trigger cause by setting primary account (OnPrimaryAccountChanged
  // followed by OnRefreshTokenUpdatedForAccount).
  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop5;
  service_->SetFetchCompleteCallbackForTesting(run_loop5.QuitClosure());
  identity_test_env_.MakePrimaryAccountAvailable("primary@gmail.com",
                                                 ConsentLevel::kSignin);
  run_loop5.Run();

  histograms.ExpectBucketCount(
      "Signin.AccountPreview.AllFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::kPrimaryAccountSet, 1);
  histograms.ExpectBucketCount(
      "Signin.AccountPreview.SuccessfulFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::kPrimaryAccountSet, 1);

  // 6. Trigger cause by clearing primary account while an uncached account
  // remains.
  MockFailedStatsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  MockFailedPreviewsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  base::RunLoop run_loop_fail3;
  service_->SetFetchCompleteCallbackForTesting(run_loop_fail3.QuitClosure());
  identity_test_env_.MakeAccountAvailable("account4@gmail.com");
  run_loop_fail3.Run();

  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop6;
  service_->SetFetchCompleteCallbackForTesting(run_loop6.QuitClosure());
  identity_test_env_.identity_manager()
      ->GetPrimaryAccountMutator()
      ->RemovePrimaryAccountButKeepTokens(
          signin_metrics::ProfileSignout::kTest);
  run_loop6.Run();

  histograms.ExpectBucketCount(
      "Signin.AccountPreview.AllFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::kPrimaryAccountCleared,
      1);
  histograms.ExpectBucketCount(
      "Signin.AccountPreview.SuccessfulFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::kPrimaryAccountCleared,
      1);
}

TEST_F(AccountPreviewDataServiceTest, LogsTriggerCauseWithAllCachesAvailable) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      switches::kEnableAccountPreviewData, {{"persist_accounts", "false"}});
  base::HistogramTester histograms;

  // Make account available and cache it.
  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  AccountInfo account_info =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");
  run_loop.Run();

  ASSERT_TRUE(
      service_->GetAccountPreviewData(account_info.GetGaiaId()).has_value());

  // Trigger a new update for the same account. Since it's already cached,
  // gaia_ids_to_fetch will be empty (all caches available).
  identity_test_env_.SetRefreshTokenForAccount(account_info.GetAccountId());

  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.TriggerCauseWithAllCachesAvailable",
      AccountPreviewDataServiceImpl::FetchTriggerCause::kRefreshTokenUpdated,
      1);
}
#endif

TEST_F(AccountPreviewDataServiceTest, LogsPercentAccountsToFetch) {
  base::HistogramTester histograms;

  // Make account1 available and cached first.
  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop1;
  service_->SetFetchCompleteCallbackForTesting(run_loop1.QuitClosure());
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");
  run_loop1.Run();

  // Now make account2 available.
  // This starts a fetch. There are 2 accounts total (account1 and account2).
  // Only account2 needs to be fetched (since account1 is cached).
  // So percent accounts fetched is 1/2 = 50%.
  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop2;
  service_->SetFetchCompleteCallbackForTesting(run_loop2.QuitClosure());
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("account2@gmail.com");
  run_loop2.Run();

  // The first fetch was 1/1 = 100%. The second fetch was 1/2 = 50%.
  histograms.ExpectBucketCount("Signin.AccountPreview.PercentAccountsToFetch",
                               100, 1);
  histograms.ExpectBucketCount("Signin.AccountPreview.PercentAccountsToFetch",
                               50, 1);
}

TEST_F(AccountPreviewDataServiceTest,
       LogsNonPeriodicFetchesUntilNextPeriodicRefresh) {
  base::HistogramTester histograms;

  // 1. Initial state: count pref is 0.
  EXPECT_EQ(0,
            prefs_.GetInteger(prefs::kAccountPreviewNonPeriodicFetchCountPref));

  // 2. Perform 3 non-periodic fetches (making accounts available).
  for (int i = 0; i < 3; ++i) {
    MockSuccessfulFetch(&test_url_loader_factory_);
    base::RunLoop run_loop;
    service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
    identity_test_env_.MakeAccountAvailable(
        base::StrCat({"user", base::NumberToString(i), "@gmail.com"}));
    run_loop.Run();
  }

  // Count pref should be 3 now.
  EXPECT_EQ(3,
            prefs_.GetInteger(prefs::kAccountPreviewNonPeriodicFetchCountPref));

  // 3. Fast forward time by 24 hours to trigger periodic refresh.
  // Mock fetches for the 3 accounts since periodic refresh clears cache and
  // refetches them all.
  MockSuccessfulFetch(&test_url_loader_factory_);
  MockSuccessfulFetch(&test_url_loader_factory_);
  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop_periodic;
  service_->SetAllDataAvailableCallbackForTesting(
      run_loop_periodic.QuitClosure());
  task_environment_.FastForwardBy(base::Hours(24));
  run_loop_periodic.Run();

  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.NonPeriodicFetchesUntilNextPeriodicRefresh", 3, 1);
  EXPECT_EQ(0,
            prefs_.GetInteger(prefs::kAccountPreviewNonPeriodicFetchCountPref));
}

TEST_F(AccountPreviewDataServiceTest, PeriodicRefreshWithNoAccounts) {
  // 1. When non-periodic fetch count is 0 and 0 accounts are signed in.
  {
    base::HistogramTester histograms;
    EXPECT_EQ(
        0, prefs_.GetInteger(prefs::kAccountPreviewNonPeriodicFetchCountPref));

    // Fast-forward 24 hours to trigger periodic refresh with 0 accounts signed
    // in.
    task_environment_.FastForwardBy(base::Hours(24));

    // Count is 0, so NonPeriodicFetchesUntilNextPeriodicRefresh should NOT be
    // recorded.
    histograms.ExpectTotalCount(
        "Signin.AccountPreview.NonPeriodicFetchesUntilNextPeriodicRefresh", 0);
    EXPECT_EQ(
        0, prefs_.GetInteger(prefs::kAccountPreviewNonPeriodicFetchCountPref));
  }

  // 2. When non-periodic fetch count > 0 (e.g. from previous fetches), but
  // currently 0 accounts are signed in.
  {
    base::HistogramTester histograms;
    prefs_.SetInteger(prefs::kAccountPreviewNonPeriodicFetchCountPref, 2);

    // Fast-forward 24 hours to trigger periodic refresh with 0 accounts signed
    // in.
    task_environment_.FastForwardBy(base::Hours(24));

    // Count was 2 (> 0), so NonPeriodicFetchesUntilNextPeriodicRefresh should
    // be recorded with value 2.
    histograms.ExpectUniqueSample(
        "Signin.AccountPreview.NonPeriodicFetchesUntilNextPeriodicRefresh", 2,
        1);
    // Count pref should be cleared to 0.
    EXPECT_EQ(
        0, prefs_.GetInteger(prefs::kAccountPreviewNonPeriodicFetchCountPref));
  }
}

TEST_F(AccountPreviewDataServiceTest, AccountsNotMutatedSkipsFetch) {
  base::HistogramTester histograms;
  base::test::ScopedFeatureList custom_feature_list;
  custom_feature_list.InitAndEnableFeature(switches::kEnableAccountPreviewData);

  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");

  // Set the pref so they match
  base::ListValue fetch_accounts;
  fetch_accounts.Append(account1.GetGaiaId().ToString());
  prefs_.SetList(prefs::kAccountPreviewDataLastFetchAccounts,
                 std::move(fetch_accounts));

  // Set the last update pref to just now, so the timer does NOT fire.
  prefs_.SetTime(prefs::kAccountPreviewDataLastUpdatePref, base::Time::Now());

  // We explicitly tear down and recreate the service here to emulate a browser
  // cold boot. The mitigation we are testing specifically triggers when the
  // in-memory cache is empty (which natively happens at startup) but the
  // persisted valid accounts list is fully populated. Wiping the object
  // entirely ensures we do not rely on testing-only cache-clearing methods
  // and accurately replicates real startup lifecycle state.
  network_delay_helper_ = nullptr;
  service_.reset();

  auto helper = std::make_unique<TestWaitForNetworkCallbackHelper>();
  network_delay_helper_ = helper.get();
  service_ = std::make_unique<AccountPreviewDataServiceImpl>(
      identity_test_env_.signin_client(), identity_test_env_.identity_manager(),
      &sync_service_, &local_state_, &prefs_,
      test_url_loader_factory_.GetSafeWeakWrapper(), std::move(helper),
      version_info::Channel::UNKNOWN, &profile_metrics_service_);

  base::RunLoop run_loop;
  service_->SetAllDataAvailableCallbackForTesting(run_loop.QuitClosure());

  // No timer fires, so we manually simulate an update.
  service_->OnRefreshTokenUpdatedForAccount(account1.GetCoreAccountInfo());
  run_loop.Run();

  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.TriggerCauseAccountsUnchangedSinceLastFetch",
      AccountPreviewDataServiceImpl::FetchTriggerCause::kRefreshTokenUpdated,
      1);

  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account1.GetGaiaId()));
}

TEST_F(AccountPreviewDataServiceTest,
       M1b_AccountsMutatedAdditionTriggersFetch) {
  base::HistogramTester histograms;
  base::test::ScopedFeatureList custom_feature_list;
  custom_feature_list.InitAndEnableFeature(switches::kEnableAccountPreviewData);

  network_delay_helper_ = nullptr;
  service_.reset();

  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");

  prefs_.SetList(prefs::kAccountPreviewDataLastFetchAccounts,
                 base::ListValue());
  prefs_.SetTime(prefs::kAccountPreviewDataLastUpdatePref, base::Time::Now());

  auto helper = std::make_unique<TestWaitForNetworkCallbackHelper>();
  network_delay_helper_ = helper.get();
  service_ = std::make_unique<AccountPreviewDataServiceImpl>(
      identity_test_env_.signin_client(), identity_test_env_.identity_manager(),
      &sync_service_, &local_state_, &prefs_,
      test_url_loader_factory_.GetSafeWeakWrapper(), std::move(helper),
      version_info::Channel::UNKNOWN, &profile_metrics_service_);

  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());

  service_->OnRefreshTokenUpdatedForAccount(account1.GetCoreAccountInfo());
  run_loop.Run();

  EXPECT_TRUE(
      service_->GetAccountPreviewData(account1.GetGaiaId()).has_value());
}

TEST_F(AccountPreviewDataServiceTest, AccountsMutatedRemovalTriggersFetch) {
  base::HistogramTester histograms;
  base::test::ScopedFeatureList custom_feature_list;
  custom_feature_list.InitAndEnableFeature(switches::kEnableAccountPreviewData);

  network_delay_helper_ = nullptr;
  service_.reset();

  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");

  base::ListValue last_fetch;
  last_fetch.Append("account1@gmail.com");
  last_fetch.Append("account2@gmail.com");
  prefs_.SetList(prefs::kAccountPreviewDataLastFetchAccounts,
                 std::move(last_fetch));
  prefs_.SetTime(prefs::kAccountPreviewDataLastUpdatePref, base::Time::Now());

  auto helper = std::make_unique<TestWaitForNetworkCallbackHelper>();
  network_delay_helper_ = helper.get();
  service_ = std::make_unique<AccountPreviewDataServiceImpl>(
      identity_test_env_.signin_client(), identity_test_env_.identity_manager(),
      &sync_service_, &local_state_, &prefs_,
      test_url_loader_factory_.GetSafeWeakWrapper(), std::move(helper),
      version_info::Channel::UNKNOWN, &profile_metrics_service_);

  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());

  service_->OnRefreshTokenUpdatedForAccount(account1.GetCoreAccountInfo());
  run_loop.Run();

  EXPECT_TRUE(
      service_->GetAccountPreviewData(account1.GetGaiaId()).has_value());
}

TEST_F(AccountPreviewDataServiceTest,
       ClearsPersistedLastFetchAccountsWhenNoAccounts) {
  base::test::ScopedFeatureList custom_feature_list;
  custom_feature_list.InitAndEnableFeature(switches::kEnableAccountPreviewData);

  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");

  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  service_->OnRefreshTokenUpdatedForAccount(account1.GetCoreAccountInfo());
  run_loop.Run();

  EXPECT_EQ(1u,
            prefs_.GetList(prefs::kAccountPreviewDataLastFetchAccounts).size());

  // Remove all refresh tokens.
  identity_test_env_.RemoveRefreshTokenForAccount(account1.GetAccountId());

  // Pref must be cleared when no accounts remain.
  EXPECT_TRUE(
      prefs_.GetList(prefs::kAccountPreviewDataLastFetchAccounts).empty());
}

TEST_F(AccountPreviewDataServiceTest, PeriodicRefreshTimingParam) {
  base::test::ScopedFeatureList custom_feature_list;
  custom_feature_list.InitAndEnableFeatureWithParameters(
      switches::kEnableAccountPreviewData,
      {{switches::kAccountPreviewDataPeriodicRefreshTiming.name, "18h"}});

  // Destroy existing service so it can be re-created with the custom param.
  network_delay_helper_ = nullptr;
  service_.reset();

  AccountInfo account_info =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");
  prefs_.SetTime(prefs::kAccountPreviewDataLastUpdatePref, base::Time::Now());

  auto helper = std::make_unique<TestWaitForNetworkCallbackHelper>();
  network_delay_helper_ = helper.get();
  service_ = std::make_unique<AccountPreviewDataServiceImpl>(
      identity_test_env_.signin_client(), identity_test_env_.identity_manager(),
      &sync_service_, &local_state_, &prefs_,
      test_url_loader_factory_.GetSafeWeakWrapper(), std::move(helper),
      version_info::Channel::UNKNOWN, &profile_metrics_service_);

  MockSuccessfulFetch(&test_url_loader_factory_);

  // Fast forward 17 hours: timer shouldn't fire yet.
  task_environment_.FastForwardBy(base::Hours(17));
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account_info.GetGaiaId()).has_value());

  // Fast forward 1 more hour (total 18 hours): timer fires.
  task_environment_.FastForwardBy(base::Hours(1));
  EXPECT_TRUE(
      service_->GetAccountPreviewData(account_info.GetGaiaId()).has_value());
}

TEST_F(AccountPreviewDataServiceTest,
       PeriodicRefreshTimingParamClampedToMinimum) {
  base::test::ScopedFeatureList custom_feature_list;
  // Set parameter to 10 minutes, which is less than the 12 hour minimum.
  custom_feature_list.InitAndEnableFeatureWithParameters(
      switches::kEnableAccountPreviewData,
      {{switches::kAccountPreviewDataPeriodicRefreshTiming.name, "10m"}});

  // Destroy existing service so it can be re-created with the custom param.
  network_delay_helper_ = nullptr;
  service_.reset();

  AccountInfo account_info =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");
  prefs_.SetTime(prefs::kAccountPreviewDataLastUpdatePref, base::Time::Now());

  auto helper = std::make_unique<TestWaitForNetworkCallbackHelper>();
  network_delay_helper_ = helper.get();
  service_ = std::make_unique<AccountPreviewDataServiceImpl>(
      identity_test_env_.signin_client(), identity_test_env_.identity_manager(),
      &sync_service_, &local_state_, &prefs_,
      test_url_loader_factory_.GetSafeWeakWrapper(), std::move(helper),
      version_info::Channel::UNKNOWN, &profile_metrics_service_);

  MockSuccessfulFetch(&test_url_loader_factory_);

  // Fast forward 11 hours: timer shouldn't fire (clamped to 12 hours minimum).
  task_environment_.FastForwardBy(base::Hours(11));
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account_info.GetGaiaId()).has_value());

  // Fast forward 1 more hour (total 12 hours): timer fires.
  task_environment_.FastForwardBy(base::Hours(1));
  EXPECT_TRUE(
      service_->GetAccountPreviewData(account_info.GetGaiaId()).has_value());
}

TEST_F(AccountPreviewDataServiceTest,
       OnRefreshTokenRemovedForAccountWithNullBarrier) {
  AccountInfo account_info =
      identity_test_env_.MakeAccountAvailable("secondary@gmail.com");

  base::RunLoop all_fetches_run_loop;
  service_->SetAllDataAvailableCallbackForTesting(
      all_fetches_run_loop.QuitClosure());

  // An active fetcher is created for account_info, along with a barrier that is
  // not yet hit. Removing the refresh token for this account should safely
  // erase the fetcher and hit the barrier.
  service_->OnRefreshTokenRemovedForAccount(account_info.GetAccountId());
  // Removing the account should hit the barrier which would complete the fetch.
  all_fetches_run_loop.Run();
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account_info.GetGaiaId()).has_value());
}

TEST_F(AccountPreviewDataServiceTest,
       OnIdentityManagerShutdownClearsCacheAndFetchers) {
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");

  // Fetcher is active.
  EXPECT_TRUE(service_->HasActiveFetcherForTesting(account.GetGaiaId()));

  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  run_loop.Run();

  ASSERT_TRUE(service_->GetAccountPreviewData(account.GetGaiaId()).has_value());

  // Set a preferred account preference to simulate stored results.
  base::DictValue dict;
  dict.Set("gaia_id", account.GetGaiaId().ToString());
  prefs_.SetDict(prefs::kAccountPreviewPreference, std::move(dict));
  ASSERT_TRUE(service_->GetPreferredAccountForSignin().has_value());

  // Start fetching data for a second account, but without completing it.
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("user2@gmail.com");
  // Fetcher for account2 is active.
  EXPECT_TRUE(service_->HasActiveFetcherForTesting(account2.GetGaiaId()));

  // Trigger IdentityManager shutdown.
  service_->OnIdentityManagerShutdown(identity_test_env_.identity_manager());

  // Cached data and active fetchers should be cleared.
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account.GetGaiaId()).has_value());
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account2.GetGaiaId()));

  // Stored results in prefs should remain intact.
  EXPECT_TRUE(service_->GetPreferredAccountForSignin().has_value());

  // Pref changes after shutdown should be ignored and must not clear stored
  // results or re-observe the shut-down `IdentityManager`.
  prefs_.SetBoolean(prefs::kSigninAllowed, false);
  prefs_.SetBoolean(prefs::kSigninAllowed, true);
#if BUILDFLAG(IS_IOS)
  local_state_.SetInteger(prefs::kBrowserSigninPolicy,
                          kBrowserSigninModeDisabled);
  local_state_.SetInteger(prefs::kBrowserSigninPolicy,
                          kBrowserSigninModeEnabled);
#endif
  EXPECT_TRUE(service_->GetPreferredAccountForSignin().has_value());
}

// This test verifies that there isn't a pending callback for an account
// when the refresh token is removed. And more importantly, it doesn't crash.
//
// It used to crash because the final callback used to be posted to the task
// queue outliving the fetcher (see crbug.com/533927599, crbug.com/542550030).
TEST_F(AccountPreviewDataServiceTest, NoInFlightTaskOnAccountRemoved) {
  const AccountInfo account_1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");
  const AccountInfo account_2 =
      identity_test_env_.MakeAccountAvailable("account2@gmail.com");

  ASSERT_EQ(test_url_loader_factory_.NumPending(), 4);

  base::RunLoop account_1_fetch_run_loop;
  service_->SetFetchCompleteCallbackForTesting(
      account_1_fetch_run_loop.QuitClosure());
  SimulateSuccessfulFetch(&test_url_loader_factory_);
  account_1_fetch_run_loop.Run();

  // `account_1`'s data is now cached, and no active fetcher exists for it.
  ASSERT_TRUE(
      service_->GetAccountPreviewData(account_1.GetGaiaId()).has_value());
  ASSERT_FALSE(service_->HasActiveFetcherForTesting(account_1.GetGaiaId()));

  // `account_2` still has an active fetcher.
  ASSERT_TRUE(service_->HasActiveFetcherForTesting(account_2.GetGaiaId()));

  // Schedule an account removal while the fetch for `account_2` is in flight.
  AccountPreviewDataFetcher* fetcher =
      service_->GetFetcherForTesting(account_2.GetGaiaId());
  ASSERT_NE(fetcher, nullptr);
  fetcher->SetOnFetchCompletedForTesting(base::BindLambdaForTesting([&]() {
    identity_test_env_.RemoveRefreshTokenForAccount(account_2.GetAccountId());
  }));

  base::RunLoop account_2_fetch_run_loop;
  service_->SetFetchCompleteCallbackForTesting(
      account_2_fetch_run_loop.QuitClosure());
  MockSuccessfulFetch(&test_url_loader_factory_);
  account_2_fetch_run_loop.Run();

  // `account_2` has been removed but more importantly the test did not crash
  // after the fetcher was destroyed.
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account_2.GetGaiaId()));
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account_2.GetGaiaId()).has_value());
}

TEST_F(AccountPreviewDataServiceTest, NullSyncService) {
  AccountInfo account_info =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");

  MockSuccessfulFetch(&test_url_loader_factory_,
                      {.bookmark_count = 10, .password_count = 20},
                      {{.cache_guid = "device_1"}});

  auto helper = std::make_unique<TestWaitForNetworkCallbackHelper>();
  network_delay_helper_ = helper.get();
  service_ = std::make_unique<AccountPreviewDataServiceImpl>(
      identity_test_env_.signin_client(), identity_test_env_.identity_manager(),
      /*sync_service=*/nullptr, &local_state_, &prefs_,
      test_url_loader_factory_.GetSafeWeakWrapper(), std::move(helper),
      version_info::Channel::UNKNOWN, &profile_metrics_service_);

  base::RunLoop all_fetches_run_loop;
  service_->SetAllDataAvailableCallbackForTesting(
      all_fetches_run_loop.QuitClosure());
  all_fetches_run_loop.Run();

  auto preview_data = service_->GetAccountPreviewData(account_info.GetGaiaId());
  ASSERT_TRUE(preview_data.has_value());
  EXPECT_EQ(10U, preview_data->counts[syncer::BOOKMARKS]);
  EXPECT_EQ(20U, preview_data->counts[syncer::PASSWORDS]);
  ASSERT_EQ(1U, preview_data->devices.size());
  EXPECT_EQ("device_1", preview_data->devices[0].cache_guid);
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSigninOtherDeviceFormFactorAndEnabledTypes) {
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");

  base::DictValue dict;
  dict.Set("gaia_id", account.GetGaiaId().ToString());
  dict.Set("other_device_form_factor",
           static_cast<int>(
               sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_TABLET));
  base::ListValue interested_types;
  interested_types.Append(
      syncer::DataTypeToStableIdentifier(syncer::BOOKMARKS));
  interested_types.Append(
      syncer::DataTypeToStableIdentifier(syncer::PASSWORDS));
  dict.Set("other_device_enabled_data_types", std::move(interested_types));
  prefs_.SetDict(prefs::kAccountPreviewPreference, std::move(dict));

  EXPECT_THAT(
      service_->GetPreferredAccountForSignin(),
      testing::Optional(testing::AllOf(
          testing::Field(&AccountPreviewPreference::gaia_id,
                         account.GetGaiaId()),
          testing::Field(
              &AccountPreviewPreference::other_device_info,
              PreferredDeviceInfo{
                  .form_factor = sync_pb::
                      SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_TABLET,
                  .enabled_data_types = {syncer::BOOKMARKS,
                                         syncer::PASSWORDS}}))));
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreviewPreferenceForAccountCachedData) {
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");

  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  run_loop.Run();

  ASSERT_TRUE(service_->GetAccountPreviewData(account.GetGaiaId()).has_value());

  base::RunLoop fetch_run_loop;
  std::optional<AccountPreviewPreference> fetched_preference;
  service_->GetPreviewPreferenceForAccount(
      account.GetGaiaId(),
      base::BindOnce(
          [](base::OnceClosure quit,
             std::optional<AccountPreviewPreference>* result,
             std::optional<AccountPreviewPreference> pref) {
            *result = std::move(pref);
            std::move(quit).Run();
          },
          fetch_run_loop.QuitClosure(), &fetched_preference));
  fetch_run_loop.Run();

  EXPECT_THAT(fetched_preference,
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account.GetGaiaId())));
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreviewPreferenceForAccountTriggersFetch) {
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");

  ASSERT_FALSE(
      service_->GetAccountPreviewData(account.GetGaiaId()).has_value());

  base::RunLoop fetch_run_loop;
  std::optional<AccountPreviewPreference> fetched_preference;
  service_->GetPreviewPreferenceForAccount(
      account.GetGaiaId(),
      base::BindOnce(
          [](base::OnceClosure quit,
             std::optional<AccountPreviewPreference>* result,
             std::optional<AccountPreviewPreference> pref) {
            *result = std::move(pref);
            std::move(quit).Run();
          },
          fetch_run_loop.QuitClosure(), &fetched_preference));

  MockSuccessfulFetch(&test_url_loader_factory_);
  fetch_run_loop.Run();

  EXPECT_THAT(fetched_preference,
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account.GetGaiaId())));
  EXPECT_TRUE(service_->GetAccountPreviewData(account.GetGaiaId()).has_value());
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreviewPreferenceForAccountInvalidAccount) {
  base::RunLoop fetch_run_loop;
  std::optional<AccountPreviewPreference> fetched_preference;
  service_->GetPreviewPreferenceForAccount(
      GaiaId("non_existent_gaia_id"),
      base::BindOnce(
          [](base::OnceClosure quit,
             std::optional<AccountPreviewPreference>* result,
             std::optional<AccountPreviewPreference> pref) {
            *result = std::move(pref);
            std::move(quit).Run();
          },
          fetch_run_loop.QuitClosure(), &fetched_preference));
  fetch_run_loop.Run();

  EXPECT_EQ(fetched_preference, std::nullopt);
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreviewPreferenceForAccountFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{
          switches::kEnableAccountPreviewPreferredAccount,
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
          switches::kEnableAccountPreviewPreferredAccountFRE,
#endif
      });

  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");

  base::RunLoop fetch_run_loop;
  std::optional<AccountPreviewPreference> fetched_preference;
  service_->GetPreviewPreferenceForAccount(
      account.GetGaiaId(),
      base::BindOnce(
          [](base::OnceClosure quit,
             std::optional<AccountPreviewPreference>* result,
             std::optional<AccountPreviewPreference> pref) {
            *result = std::move(pref);
            std::move(quit).Run();
          },
          fetch_run_loop.QuitClosure(), &fetched_preference));
  fetch_run_loop.Run();

  EXPECT_EQ(fetched_preference, std::nullopt);
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreviewPreferenceForAccountDoesNotInterfereWithAllAccountsBarrier) {
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");

  // An active fetcher is created for account1 during token update.
  EXPECT_TRUE(service_->HasActiveFetcherForTesting(account1.GetGaiaId()));

  // Attach a single account fetch callback to the ongoing fetch for account1.
  base::RunLoop single_fetch_run_loop;
  std::optional<AccountPreviewPreference> single_fetch_preference;
  service_->GetPreviewPreferenceForAccount(
      account1.GetGaiaId(),
      base::BindOnce(
          [](base::OnceClosure quit,
             std::optional<AccountPreviewPreference>* result,
             std::optional<AccountPreviewPreference> pref) {
            *result = std::move(pref);
            std::move(quit).Run();
          },
          single_fetch_run_loop.QuitClosure(), &single_fetch_preference));

  AllDataAvailableWaiter waiter(service_.get());

  // Complete fetch for account1.
  MockSuccessfulFetch(&test_url_loader_factory_);
  single_fetch_run_loop.Run();
  waiter.Wait();

  // Both single fetch callback and batch completion barrier should run as
  // expected.
  EXPECT_THAT(single_fetch_preference,
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account1.GetGaiaId())));
  EXPECT_TRUE(waiter.is_all_data_available());
  EXPECT_TRUE(
      service_->GetAccountPreviewData(account1.GetGaiaId()).has_value());
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreviewPreferenceForAccountUsesStoredPreferredAccountPref) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  const std::vector<DevicePreview> devices = {DevicePreview{
      .cache_guid = "device_1",
      .last_updated = base::Time::Now(),
      .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE,
      .interested_data_types = {syncer::BOOKMARKS, syncer::PASSWORDS},
  }};

  AccountInfo account;
  {
    AllDataAvailableWaiter initial_waiter(service_.get());
    account = MakeRegularAccountAvailable("user@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
    identity_test_env_.SetCookieAccounts(
        {{std::string(account.GetEmail()), account.GetGaiaId()}});
#endif
    SimulateSuccessfulFetch(&test_url_loader_factory_,
                            {.bookmark_count = 15, .password_count = 100},
                            devices);
    initial_waiter.Wait();
  }

  std::optional<AccountPreviewPreference> stored_pref =
      service_->GetPreferredAccountForSignin();
  ASSERT_THAT(stored_pref,
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account.GetGaiaId())));

  // Simulate restart so in-memory `cached_data_` is empty while prefs persist.
  RecreateService();
  test_url_loader_factory_.ClearResponses();
  EXPECT_CALL(*mock_network_context_, PreconnectSockets).Times(0);

  ASSERT_FALSE(
      service_->GetAccountPreviewData(account.GetGaiaId()).has_value());
  ASSERT_FALSE(service_->HasActiveFetcherForTesting(account.GetGaiaId()));

  base::test::TestFuture<std::optional<AccountPreviewPreference>> future;
  service_->GetPreviewPreferenceForAccount(account.GetGaiaId(),
                                           future.GetCallback());
  EXPECT_TRUE(future.IsReady());
  EXPECT_EQ(future.Take(), stored_pref);
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account.GetGaiaId()));
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 0);
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account.GetGaiaId()).has_value());
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreviewPreferenceForAccountUsesStoredSwitchingAccountPref) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  const std::vector<DevicePreview> other_devices = {DevicePreview{
      .cache_guid = "other_device",
      .last_updated = base::Time::Now(),
      .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE,
      .interested_data_types = {syncer::PASSWORDS},
  }};

  AccountInfo primary;
  AccountInfo secondary;
  {
    AllDataAvailableWaiter initial_waiter(service_.get());
    primary = MakeRegularPrimaryAccountAvailable("primary@gmail.com",
                                                 ConsentLevel::kSignin);
    secondary = MakeRegularAccountAvailable("secondary@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
    identity_test_env_.SetCookieAccounts(
        {{std::string(primary.GetEmail()), primary.GetGaiaId()},
         {std::string(secondary.GetEmail()), secondary.GetGaiaId()}});
#endif
    SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 0});
    SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 100},
                            other_devices);
    initial_waiter.Wait();
  }

  std::optional<AccountPreviewPreference> stored_switching_pref =
      service_->GetPreferredAccountForSwitching();
  ASSERT_THAT(stored_switching_pref,
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, secondary.GetGaiaId())));

  // Simulate restart and clear `kAccountPreviewPreference` to verify lookup
  // falls back to `kAccountPreviewSwitchingPreference`.
  RecreateService();
  prefs_.ClearPref(prefs::kAccountPreviewPreference);
  test_url_loader_factory_.ClearResponses();

  ASSERT_EQ(service_->GetPreferredAccountForSignin(), std::nullopt);
  ASSERT_EQ(service_->GetPreferredAccountForSwitching(), stored_switching_pref);
  ASSERT_FALSE(
      service_->GetAccountPreviewData(secondary.GetGaiaId()).has_value());

  {
    EXPECT_CALL(*mock_network_context_, PreconnectSockets).Times(0);
    base::test::TestFuture<std::optional<AccountPreviewPreference>> future;
    service_->GetPreviewPreferenceForAccount(secondary.GetGaiaId(),
                                             future.GetCallback());
    EXPECT_TRUE(future.IsReady());
    EXPECT_EQ(future.Take(), stored_switching_pref);
    EXPECT_FALSE(service_->HasActiveFetcherForTesting(secondary.GetGaiaId()));
    EXPECT_EQ(test_url_loader_factory_.NumPending(), 0);
    testing::Mock::VerifyAndClearExpectations(mock_network_context_);
  }

  // When `kEnableAccountPreviewSwitchingAccount` is disabled, stored switching
  // prefs are ignored and a network fetch is triggered instead.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{switches::kEnableAccountPreviewPreferredAccount},
      /*disabled_features=*/{switches::kEnableAccountPreviewSwitchingAccount});

  base::test::TestFuture<std::optional<AccountPreviewPreference>> fetch_future;
  service_->GetPreviewPreferenceForAccount(secondary.GetGaiaId(),
                                           fetch_future.GetCallback());
  EXPECT_FALSE(fetch_future.IsReady());
  EXPECT_TRUE(service_->HasActiveFetcherForTesting(secondary.GetGaiaId()));

  SimulateSuccessfulFetch(&test_url_loader_factory_, {.bookmark_count = 20});
  EXPECT_THAT(fetch_future.Take(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, secondary.GetGaiaId())));
  EXPECT_TRUE(
      service_->GetAccountPreviewData(secondary.GetGaiaId()).has_value());
}

TEST_F(
    AccountPreviewDataServiceTest,
    GetPreviewPreferenceForAccountInMemoryCacheTakesPrecedenceOverStoredPref) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  AccountInfo account;
  {
    AllDataAvailableWaiter initial_waiter(service_.get());
    account = MakeRegularAccountAvailable("user@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
    identity_test_env_.SetCookieAccounts(
        {{std::string(account.GetEmail()), account.GetGaiaId()}});
#endif
    SimulateSuccessfulFetch(&test_url_loader_factory_, {.bookmark_count = 100});
    initial_waiter.Wait();
  }

  std::optional<AccountPreviewPreference> stored_pref =
      service_->GetPreferredAccountForSignin();
  ASSERT_TRUE(stored_pref.has_value());
  ASSERT_THAT(stored_pref->preferred_data_types,
              testing::ElementsAre(testing::Field(
                  &PreferredDataTypeInfo::data_type, syncer::BOOKMARKS)));
  EXPECT_EQ(stored_pref->other_device_info.form_factor,
            sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_UNSPECIFIED);

  // Restart clears `cached_data_` while `stored_pref` remains in prefs.
  RecreateService();
  test_url_loader_factory_.ClearResponses();

  // Populate `cached_data_` via `GetPreviewDataForAccount()` with newer data
  // without recomputing `kAccountPreviewPreference`.
  const std::vector<DevicePreview> newer_devices = {DevicePreview{
      .cache_guid = "tablet_device",
      .last_updated = base::Time::Now(),
      .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_TABLET,
      .interested_data_types = {syncer::PASSWORDS},
  }};
  base::test::TestFuture<std::optional<AccountPreviewData>> data_future;
  service_->GetPreviewDataForAccount(account.GetGaiaId(),
                                     data_future.GetCallback());
  SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 200},
                          newer_devices);
  ASSERT_TRUE(data_future.Take().has_value());
  ASSERT_EQ(service_->GetPreferredAccountForSignin(), stored_pref);

  // `GetPreviewPreferenceForAccount()` should reflect the fresher in-memory
  // cache rather than the older stored pref.
  base::test::TestFuture<std::optional<AccountPreviewPreference>> pref_future;
  service_->GetPreviewPreferenceForAccount(account.GetGaiaId(),
                                           pref_future.GetCallback());
  EXPECT_TRUE(pref_future.IsReady());
  std::optional<AccountPreviewPreference> result = pref_future.Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_NE(result, stored_pref);
  EXPECT_THAT(result->preferred_data_types,
              testing::ElementsAre(testing::Field(
                  &PreferredDataTypeInfo::data_type, syncer::PASSWORDS)));
  EXPECT_EQ(result->other_device_info.form_factor,
            sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_TABLET);
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreviewPreferenceForAccountStoredPrefRespectsGuardsAndRateLimit) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  AccountInfo account;
  {
    AllDataAvailableWaiter initial_waiter(service_.get());
    account = MakeRegularAccountAvailable("user@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
    identity_test_env_.SetCookieAccounts(
        {{std::string(account.GetEmail()), account.GetGaiaId()}});
#endif
    SimulateSuccessfulFetch(&test_url_loader_factory_, {.bookmark_count = 50});
    initial_waiter.Wait();
  }
  std::optional<AccountPreviewPreference> stored_pref =
      service_->GetPreferredAccountForSignin();
  ASSERT_THAT(stored_pref,
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account.GetGaiaId())));

  // Add a second account whose fetch fails so it has no cached data or stored
  // pref.
  MockFailedStatsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  MockFailedPreviewsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  AccountInfo uncached_account;
  {
    AllDataAvailableWaiter waiter(service_.get());
    uncached_account = MakeRegularAccountAvailable("uncached@gmail.com");
    waiter.Wait();
  }

  // Activate 429 rate limit and restart with cold in-memory cache.
  prefs_.SetTime(prefs::kAccountPreviewDataLast429TimePref, base::Time::Now());
  RecreateService();
  test_url_loader_factory_.ClearResponses();
  ASSERT_TRUE(service_->IsRateLimitedForTesting());

  // Stored pref is still served synchronously while rate-limited without
  // recording `SingleRequestRateLimited`.
  base::HistogramTester histograms;
  {
    base::test::TestFuture<std::optional<AccountPreviewPreference>> future;
    service_->GetPreviewPreferenceForAccount(account.GetGaiaId(),
                                             future.GetCallback());
    EXPECT_TRUE(future.IsReady());
    EXPECT_EQ(future.Take(), stored_pref);
    histograms.ExpectTotalCount(
        "Signin.AccountPreview.SingleRequestRateLimited", 0);
  }

  // Account without stored pref is blocked by rate limiting.
  {
    base::test::TestFuture<std::optional<AccountPreviewPreference>> future;
    service_->GetPreviewPreferenceForAccount(uncached_account.GetGaiaId(),
                                             future.GetCallback());
    EXPECT_TRUE(future.IsReady());
    EXPECT_EQ(future.Take(), std::nullopt);
    histograms.ExpectBucketCount(
        "Signin.AccountPreview.SingleRequestRateLimited", true, 1);
  }

  // Account with a persistent refresh token error does not receive a stale
  // stored pref.
  {
    AccountInfo error_account = identity_test_env_.MakeAccountAvailable(
        identity_test_env_.CreateAccountAvailabilityOptionsBuilder()
            .WithoutRefreshToken()
            .Build("error@gmail.com"));
    identity_test_env_.SetInvalidRefreshTokenForAccount(
        error_account.GetAccountId());
    base::DictValue dict;
    dict.Set("gaia_id", error_account.GetGaiaId().ToString());
    prefs_.SetDict(prefs::kAccountPreviewPreference, std::move(dict));

    base::test::TestFuture<std::optional<AccountPreviewPreference>> future;
    service_->GetPreviewPreferenceForAccount(error_account.GetGaiaId(),
                                             future.GetCallback());
    EXPECT_TRUE(future.IsReady());
    EXPECT_EQ(future.Take(), std::nullopt);

    // Restore `account` in `kAccountPreviewPreference` for remaining checks.
    base::DictValue valid_dict;
    valid_dict.Set("gaia_id", account.GetGaiaId().ToString());
    prefs_.SetDict(prefs::kAccountPreviewPreference, std::move(valid_dict));
  }

  // When refresh tokens are not loaded, stored prefs are not served.
  {
    identity_test_env_.ResetToAccountsNotYetLoadedFromDiskState();
    base::test::TestFuture<std::optional<AccountPreviewPreference>> future;
    service_->GetPreviewPreferenceForAccount(account.GetGaiaId(),
                                             future.GetCallback());
    EXPECT_TRUE(future.IsReady());
    EXPECT_EQ(future.Take(), std::nullopt);
  }

  // When sign-in is disallowed, stored prefs are not served.
  {
    prefs_.SetBoolean(prefs::kSigninAllowed, false);
    base::test::TestFuture<std::optional<AccountPreviewPreference>> future;
    service_->GetPreviewPreferenceForAccount(account.GetGaiaId(),
                                             future.GetCallback());
    EXPECT_TRUE(future.IsReady());
    EXPECT_EQ(future.Take(), std::nullopt);
  }
}

TEST_F(AccountPreviewDataServiceTest,
       RefreshTokenUpdatedWithPersistentErrorClearsCache) {
  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop1;
  service_->SetFetchCompleteCallbackForTesting(run_loop1.QuitClosure());
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");
  run_loop1.Run();

  ASSERT_TRUE(service_->GetAccountPreviewData(account.GetGaiaId()).has_value());

  // Simulate token error update on the account.
  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      account.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));

  // Cached data and stored preferred account should be cleared.
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account.GetGaiaId()).has_value());
  EXPECT_EQ(service_->GetPreferredAccountForSignin(), std::nullopt);
}

TEST_F(AccountPreviewDataServiceTest,
       RemainingAccountsAllCachedDoesNotCrashAndRecomputes) {
  base::HistogramTester histograms;

  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("user1@gmail.com");
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("user2@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(account1.GetEmail()), account1.GetGaiaId()},
       {std::string(account2.GetEmail()), account2.GetGaiaId()}});
#endif

  MockSuccessfulFetch(&test_url_loader_factory_);
  AllDataAvailableWaiter waiter(service_.get());
  waiter.Wait();

  ASSERT_TRUE(
      service_->GetAccountPreviewData(account1.GetGaiaId()).has_value());
  ASSERT_TRUE(
      service_->GetAccountPreviewData(account2.GetGaiaId()).has_value());

  // Manually set account1 as preferred so invalidating it triggers
  // EnsureAllAccountsFetched.
  base::DictValue dict;
  dict.Set("gaia_id", account1.GetGaiaId().ToString());
  prefs_.SetDict(prefs::kAccountPreviewPreference, std::move(dict));
  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account1.GetGaiaId())));

  // Invalidate account1 with persistent error (e.g. web sign-out for primary
  // account). account2 was already cached.
  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      account1.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));

  // account1 cache is cleared, account2 remains cached, and no crash occurs.
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account1.GetGaiaId()).has_value());
  EXPECT_TRUE(
      service_->GetAccountPreviewData(account2.GetGaiaId()).has_value());

  // Preferred account for promo is recomputed and selects account2.
  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account2.GetGaiaId())));

  // `TriggerCauseWithAllCachesAvailable` is recorded because all remaining
  // accounts (account2) were already cached.
  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.TriggerCauseWithAllCachesAvailable",
      AccountPreviewDataServiceImpl::FetchTriggerCause::
          kRefreshTokenInvalidated,
      1);

  // Verify that the persisted last fetch accounts list was updated to only
  // include account2.
  const base::ListValue& last_fetch_accounts =
      prefs_.GetList(prefs::kAccountPreviewDataLastFetchAccounts);
  ASSERT_EQ(1u, last_fetch_accounts.size());
  EXPECT_EQ(account2.GetGaiaId().ToString(),
            last_fetch_accounts[0].GetString());
}

TEST_F(AccountPreviewDataServiceTest,
       PrimaryAccountInPersistentErrorAbortsRecomputation) {
  AccountInfo primary_account = identity_test_env_.MakePrimaryAccountAvailable(
      "user1@gmail.com", ConsentLevel::kSignin);
  AccountInfo secondary_account =
      identity_test_env_.MakeAccountAvailable("user2@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(primary_account.GetEmail()), primary_account.GetGaiaId()},
       {std::string(secondary_account.GetEmail()),
        secondary_account.GetGaiaId()}});
#endif

  MockSuccessfulFetch(&test_url_loader_factory_);
  AllDataAvailableWaiter waiter(service_.get());
  waiter.Wait();

  ASSERT_TRUE(
      service_->GetAccountPreviewData(primary_account.GetGaiaId()).has_value());
  ASSERT_TRUE(service_->GetAccountPreviewData(secondary_account.GetGaiaId())
                  .has_value());
  EXPECT_THAT(
      service_->GetPreferredAccountForSignin(),
      testing::Optional(testing::Field(&AccountPreviewPreference::gaia_id,
                                       primary_account.GetGaiaId())));

  // Invalidate the primary account with a persistent error.
  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      primary_account.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));

  // Primary account cache is cleared, secondary account remains cached.
  EXPECT_FALSE(
      service_->GetAccountPreviewData(primary_account.GetGaiaId()).has_value());
  EXPECT_TRUE(service_->GetAccountPreviewData(secondary_account.GetGaiaId())
                  .has_value());

  // Because the primary account is still the first/default account and has no
  // cached preview data, recomputation aborts and does not select the secondary
  // account.
  EXPECT_EQ(service_->GetPreferredAccountForSignin(), std::nullopt);
}

TEST_F(AccountPreviewDataServiceTest,
       AccountRemovedOnStartupWithoutFetchTriggersRefreshIfPreferred) {
  // Simulate previous session with account1 and account2.
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("user1@gmail.com");
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("user2@gmail.com");

  // Set account1 as the preferred account in prefs from previous session.
  base::DictValue dict;
  dict.Set("gaia_id", account1.GetGaiaId().ToString());
  prefs_.SetDict(prefs::kAccountPreviewPreference, std::move(dict));

  // Set last update time to Now so periodic timer does NOT fire on startup.
  prefs_.SetTime(prefs::kAccountPreviewDataLastUpdatePref, base::Time::Now());

  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  // Re-create service (simulating Chrome restart with existing accounts).
  auto helper = std::make_unique<TestWaitForNetworkCallbackHelper>();
  network_delay_helper_ = helper.get();
  service_ = std::make_unique<AccountPreviewDataServiceImpl>(
      identity_test_env_.signin_client(), identity_test_env_.identity_manager(),
      &sync_service_, &local_state_, &prefs_,
      test_url_loader_factory_.GetSafeWeakWrapper(), std::move(helper),
      version_info::Channel::UNKNOWN, &profile_metrics_service_);

  // Tokens are loaded, so RefreshAccountIdToGaiaIdMapping() ran.
  // Now remove account1 (preferred account).
  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  identity_test_env_.RemoveRefreshTokenForAccount(account1.GetAccountId());
  run_loop.Run();

  // Preferred account pref should be cleared for account1, and account2
  // fetched.
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account1.GetGaiaId()).has_value());
  EXPECT_TRUE(
      service_->GetAccountPreviewData(account2.GetGaiaId()).has_value());
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(AccountPreviewDataServiceTest, UpdateExternalAppAccountValidAccount) {
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");

  service_->UpdateExternalAppAccount("user@gmail.com");

  std::optional<GaiaId> gaia_id = service_->GetExternalAppAccountForTesting();
  ASSERT_TRUE(gaia_id.has_value());
  EXPECT_EQ(*gaia_id, account.GetGaiaId());

  const base::DictValue& dict =
      prefs_.GetDict(prefs::kAccountPreviewExternalAppAccount);
  const std::string* gaia_id_str = dict.FindString("gaia_id");
  ASSERT_TRUE(gaia_id_str);
  EXPECT_EQ(*gaia_id_str, account.GetGaiaId().ToString());
  EXPECT_TRUE(dict.Find("timestamp"));
}

TEST_F(AccountPreviewDataServiceTest,
       UpdateExternalAppAccountNullOrEmptyClearsPref) {
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");

  service_->UpdateExternalAppAccount("user@gmail.com");
  EXPECT_TRUE(service_->GetExternalAppAccountForTesting().has_value());

  service_->UpdateExternalAppAccount(std::nullopt);
  EXPECT_FALSE(service_->GetExternalAppAccountForTesting().has_value());
  EXPECT_TRUE(prefs_.GetDict(prefs::kAccountPreviewExternalAppAccount).empty());

  service_->UpdateExternalAppAccount("user@gmail.com");
  EXPECT_TRUE(service_->GetExternalAppAccountForTesting().has_value());

  service_->UpdateExternalAppAccount("");
  EXPECT_FALSE(service_->GetExternalAppAccountForTesting().has_value());
  EXPECT_TRUE(prefs_.GetDict(prefs::kAccountPreviewExternalAppAccount).empty());
}

TEST_F(AccountPreviewDataServiceTest,
       UpdateExternalAppAccountUnknownAccountClearsPref) {
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");

  service_->UpdateExternalAppAccount("user@gmail.com");
  EXPECT_TRUE(service_->GetExternalAppAccountForTesting().has_value());

  service_->UpdateExternalAppAccount("unknown@gmail.com");
  EXPECT_FALSE(service_->GetExternalAppAccountForTesting().has_value());
  EXPECT_TRUE(prefs_.GetDict(prefs::kAccountPreviewExternalAppAccount).empty());
}

TEST_F(AccountPreviewDataServiceTest,
       UpdateExternalAppAccountExpirationCleansUpPref) {
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");

  service_->UpdateExternalAppAccount("user@gmail.com");
  EXPECT_TRUE(service_->GetExternalAppAccountForTesting().has_value());

  // 179 days: still valid.
  task_environment_.FastForwardBy(base::Days(179));
  EXPECT_TRUE(service_->GetExternalAppAccountForTesting().has_value());

  // 2 more days (181 total): expired.
  task_environment_.FastForwardBy(base::Days(2));
  EXPECT_FALSE(service_->GetExternalAppAccountForTesting().has_value());

  // Triggering periodic refresh should clear expired pref.
  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  task_environment_.FastForwardBy(base::Hours(24));
  run_loop.Run();

  EXPECT_TRUE(prefs_.GetDict(prefs::kAccountPreviewExternalAppAccount).empty());
}

TEST_F(AccountPreviewDataServiceTest,
       UpdateExternalAppAccountAccountRemovalCleansUpPref) {
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("user1@gmail.com");
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("user2@gmail.com");

  service_->UpdateExternalAppAccount("user1@gmail.com");
  EXPECT_TRUE(service_->GetExternalAppAccountForTesting().has_value());

  // Removing a different account shouldn't clear external app account pref.
  identity_test_env_.RemoveRefreshTokenForAccount(account2.GetAccountId());
  EXPECT_TRUE(service_->GetExternalAppAccountForTesting().has_value());

  // Removing the external app account cleans up the pref.
  identity_test_env_.RemoveRefreshTokenForAccount(account1.GetAccountId());
  EXPECT_FALSE(service_->GetExternalAppAccountForTesting().has_value());
  EXPECT_TRUE(prefs_.GetDict(prefs::kAccountPreviewExternalAppAccount).empty());
}

TEST_F(AccountPreviewDataServiceTest,
       UpdateExternalAppAccountTokenLoadCleansUpNonExistentAccount) {
  // Set external app account pref for an account that does not exist in
  // identity manager.
  base::DictValue dict;
  dict.Set("gaia_id", "non_existent_gaia");
  dict.Set("timestamp", base::TimeToValue(base::Time::Now()));
  prefs_.SetDict(prefs::kAccountPreviewExternalAppAccount, std::move(dict));

  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  // Re-create service (simulating Chrome restart).
  auto helper = std::make_unique<TestWaitForNetworkCallbackHelper>();
  network_delay_helper_ = helper.get();
  service_ = std::make_unique<AccountPreviewDataServiceImpl>(
      identity_test_env_.signin_client(), identity_test_env_.identity_manager(),
      &sync_service_, &local_state_, &prefs_,
      test_url_loader_factory_.GetSafeWeakWrapper(), std::move(helper),
      version_info::Channel::UNKNOWN, &profile_metrics_service_);

  // Stored external app account is not in IdentityManager, so it should be
  // cleared.
  EXPECT_FALSE(service_->GetExternalAppAccountForTesting().has_value());
  EXPECT_TRUE(prefs_.GetDict(prefs::kAccountPreviewExternalAppAccount).empty());
}

TEST_F(AccountPreviewDataServiceTest,
       UpdateExternalAppAccountSigninDisallowedClearsPref) {
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");

  service_->UpdateExternalAppAccount("user@gmail.com");
  EXPECT_TRUE(service_->GetExternalAppAccountForTesting().has_value());

  prefs_.SetBoolean(prefs::kSigninAllowed, false);
  EXPECT_FALSE(service_->GetExternalAppAccountForTesting().has_value());
  EXPECT_TRUE(prefs_.GetDict(prefs::kAccountPreviewExternalAppAccount).empty());
}

TEST_F(AccountPreviewDataServiceTest,
       UpdateExternalAppAccountFeatureDisabledClearsPref) {
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");

  // Store pref while feature is enabled.
  service_->UpdateExternalAppAccount("user@gmail.com");
  EXPECT_TRUE(service_->GetExternalAppAccountForTesting().has_value());
  EXPECT_FALSE(
      prefs_.GetDict(prefs::kAccountPreviewExternalAppAccount).empty());

  // Disable feature and call UpdateExternalAppAccount.
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndDisableFeature(
      switches::kEnableAccountPreviewUseAppAccount);

  service_->UpdateExternalAppAccount("user@gmail.com");
  EXPECT_FALSE(service_->GetExternalAppAccountForTesting().has_value());
  EXPECT_TRUE(prefs_.GetDict(prefs::kAccountPreviewExternalAppAccount).empty());
}

TEST_F(AccountPreviewDataServiceTest,
       UpdateExternalAppAccountTriggersComputationAndUpdatesPreferredAccount) {
  EXPECT_EQ(service_->GetPreferredAccountForSignin(), std::nullopt);

  // Mock successful fetches for account1 and account2.
  MockSuccessfulFetch(&test_url_loader_factory_);
  MockSuccessfulFetch(&test_url_loader_factory_);

  base::RunLoop all_data_available_loop;
  service_->SetAllDataAvailableCallbackForTesting(
      all_data_available_loop.QuitClosure());

  AccountInfo account1 = MakeRegularAccountAvailable("account1@gmail.com");
  AccountInfo account2 = MakeRegularAccountAvailable("account2@gmail.com");

  all_data_available_loop.Run();

  // account1 is default account (first in list).
  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account1.GetGaiaId())));

  // Update external app account to account2.
  // Because all accounts are already cached, preferred account is recomputed
  // immediately.
  base::HistogramTester histograms;
  service_->UpdateExternalAppAccount("account2@gmail.com");

  // account2 becomes preferred because is_external_app_primary is true for
  // account2.
  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account2.GetGaiaId())));
  histograms.ExpectBucketCount(
      "Signin.AccountPreview.AllFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::
          kExternalAppAccountUpdated,
      1);

  // Calling UpdateExternalAppAccount with the same account does not re-trigger
  // computation.
  service_->UpdateExternalAppAccount("account2@gmail.com");
  histograms.ExpectBucketCount(
      "Signin.AccountPreview.AllFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::
          kExternalAppAccountUpdated,
      1);

  // Clearing external app account recomputes preferred account back to
  // account1.
  service_->UpdateExternalAppAccount(std::nullopt);
  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account1.GetGaiaId())));
  histograms.ExpectBucketCount(
      "Signin.AccountPreview.AllFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::
          kExternalAppAccountUpdated,
      2);
}

TEST_F(AccountPreviewDataServiceTest,
       UpdateExternalAppAccountFetchesUncachedAccounts) {
  // Make account1 available and cached.
  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  AccountInfo account1 = MakeRegularAccountAvailable("account1@gmail.com");
  run_loop.Run();

  // Make account2 available without caching (mock fails fetch).
  MockFailedStatsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  MockFailedPreviewsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  base::RunLoop run_loop_fail;
  service_->SetFetchCompleteCallbackForTesting(run_loop_fail.QuitClosure());
  AccountInfo account2 = MakeRegularAccountAvailable("account2@gmail.com");
  run_loop_fail.Run();

  EXPECT_FALSE(
      service_->GetAccountPreviewData(account2.GetGaiaId()).has_value());

  // Now update external app account to account2. This should trigger a fetch
  // for the uncached account2.
  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop_fetch;
  service_->SetFetchCompleteCallbackForTesting(run_loop_fetch.QuitClosure());
  service_->UpdateExternalAppAccount("account2@gmail.com");
  run_loop_fetch.Run();

  EXPECT_TRUE(
      service_->GetAccountPreviewData(account2.GetGaiaId()).has_value());
  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account2.GetGaiaId())));
}

TEST_F(AccountPreviewDataServiceTest,
       UpdateExternalAppAccountDefersUntilTokensLoaded) {
  network_delay_helper_ = nullptr;
  service_.reset();

  AccountInfo account1 = MakeRegularAccountAvailable("account1@gmail.com");
  AccountInfo account2 = MakeRegularAccountAvailable("account2@gmail.com");

  // Simulate tokens not loaded yet.
  identity_test_env_.ResetToAccountsNotYetLoadedFromDiskState();

  // Set the timer last update pref to now, so the periodic timer does NOT fire
  // on startup.
  prefs_.SetTime(prefs::kAccountPreviewDataLastUpdatePref, base::Time::Now());

  // Re-create the service.
  auto helper = std::make_unique<TestWaitForNetworkCallbackHelper>();
  network_delay_helper_ = helper.get();
  service_ = std::make_unique<AccountPreviewDataServiceImpl>(
      identity_test_env_.signin_client(), identity_test_env_.identity_manager(),
      &sync_service_, &local_state_, &prefs_,
      test_url_loader_factory_.GetSafeWeakWrapper(), std::move(helper),
      version_info::Channel::UNKNOWN, &profile_metrics_service_);

  // Call UpdateExternalAppAccount before tokens are loaded.
  service_->UpdateExternalAppAccount("account2@gmail.com");

  // Verify that the external app account was not stored yet and no fetch
  // started.
  EXPECT_FALSE(service_->GetExternalAppAccountForTesting().has_value());
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account1.GetGaiaId()));
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account2.GetGaiaId()));

  MockSuccessfulFetch(&test_url_loader_factory_);
  MockSuccessfulFetch(&test_url_loader_factory_);

  base::HistogramTester histograms;
  base::RunLoop all_data_available_loop;
  service_->SetAllDataAvailableCallbackForTesting(
      all_data_available_loop.QuitClosure());

  // Simulate tokens loaded. This should trigger the deferred external app
  // account update and subsequent fetch.
  identity_test_env_.ReloadAccountsFromDisk();
  all_data_available_loop.Run();

  EXPECT_EQ(service_->GetExternalAppAccountForTesting(), account2.GetGaiaId());
  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account2.GetGaiaId())));
  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.AllFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::
          kExternalAppAccountUpdated,
      1);
}

TEST_F(
    AccountPreviewDataServiceTest,
    UpdateExternalAppAccountDefersUntilTokensLoadedWithPendingPeriodicRefresh) {
  network_delay_helper_ = nullptr;
  service_.reset();

  AccountInfo account1 = MakeRegularAccountAvailable("account1@gmail.com");
  AccountInfo account2 = MakeRegularAccountAvailable("account2@gmail.com");

  // Simulate tokens not loaded yet.
  identity_test_env_.ResetToAccountsNotYetLoadedFromDiskState();

  // Clear the timer last update pref so that the recreated service's timer
  // fires immediately on startup and defers a periodic refresh.
  prefs_.ClearPref(prefs::kAccountPreviewDataLastUpdatePref);

  // Re-create the service.
  auto helper = std::make_unique<TestWaitForNetworkCallbackHelper>();
  network_delay_helper_ = helper.get();
  service_ = std::make_unique<AccountPreviewDataServiceImpl>(
      identity_test_env_.signin_client(), identity_test_env_.identity_manager(),
      &sync_service_, &local_state_, &prefs_,
      test_url_loader_factory_.GetSafeWeakWrapper(), std::move(helper),
      version_info::Channel::UNKNOWN, &profile_metrics_service_);

  // Call UpdateExternalAppAccount before tokens are loaded.
  service_->UpdateExternalAppAccount("account2@gmail.com");

  EXPECT_FALSE(service_->GetExternalAppAccountForTesting().has_value());

  MockSuccessfulFetch(&test_url_loader_factory_);
  MockSuccessfulFetch(&test_url_loader_factory_);

  base::HistogramTester histograms;
  base::RunLoop all_data_available_loop;
  service_->SetAllDataAvailableCallbackForTesting(
      all_data_available_loop.QuitClosure());

  // Simulate tokens loaded.
  identity_test_env_.ReloadAccountsFromDisk();
  all_data_available_loop.Run();

  EXPECT_EQ(service_->GetExternalAppAccountForTesting(), account2.GetGaiaId());
  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account2.GetGaiaId())));
  histograms.ExpectTotalCount("Signin.AccountPreview.AllFetchTriggerCause", 2);
  histograms.ExpectBucketCount(
      "Signin.AccountPreview.AllFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::kPeriodicRefresh, 1);
  histograms.ExpectBucketCount(
      "Signin.AccountPreview.AllFetchTriggerCause",
      AccountPreviewDataServiceImpl::FetchTriggerCause::
          kExternalAppAccountUpdated,
      1);
}
#endif

TEST_F(AccountPreviewDataServiceTest, RateLimitOn429SingleFetch) {
  base::HistogramTester histograms;
  base::Time start_time = base::Time::Now();
  Mock429Fetch(&test_url_loader_factory_);
  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("account@gmail.com");
  run_loop.Run();

  histograms.ExpectBucketCount("Signin.AccountPreviewData.FetchHit429", true,
                               1);

  // Clear mocked 429 responses so future requests are not automatically
  // answered with 429.
  test_url_loader_factory_.ClearResponses();

  // Rate limit is now active.
  EXPECT_TRUE(service_->IsRateLimitedForTesting());
  EXPECT_EQ(prefs_.GetTime(prefs::kAccountPreviewDataLast429TimePref),
            start_time);

  // Subsequent single request immediately returns nullopt without initiating
  // network fetch.
  base::test::TestFuture<std::optional<AccountPreviewPreference>> future;
  service_->GetPreviewPreferenceForAccount(account.GetGaiaId(),
                                           future.GetCallback());
  EXPECT_EQ(std::nullopt, future.Get());
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account.GetGaiaId()));
  histograms.ExpectBucketCount("Signin.AccountPreview.SingleRequestRateLimited",
                               true, 1);

  // Advance clock by 23 hours - still rate limited.
  task_environment_.FastForwardBy(base::Hours(23));
  EXPECT_TRUE(service_->IsRateLimitedForTesting());

  // Advance clock past 24 hours - rate limit expires.
  MockSuccessfulFetch(&test_url_loader_factory_, {.bookmark_count = 10});
  task_environment_.FastForwardBy(base::Hours(2));
  EXPECT_FALSE(service_->IsRateLimitedForTesting());

  // Now a new fetch can proceed.
  base::test::TestFuture<std::optional<AccountPreviewPreference>> future2;
  service_->GetPreviewPreferenceForAccount(account.GetGaiaId(),
                                           future2.GetCallback());
  auto pref = future2.Get();
  ASSERT_TRUE(pref.has_value());
  EXPECT_EQ(account.GetGaiaId(), pref->gaia_id);
  histograms.ExpectBucketCount("Signin.AccountPreviewData.FetchHit429", false,
                               1);
}

TEST_F(AccountPreviewDataServiceTest, RateLimitOn429BatchFetch) {
  base::HistogramTester histograms;
  Mock429Fetch(&test_url_loader_factory_);
  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");
  run_loop.Run();

  test_url_loader_factory_.ClearResponses();
  EXPECT_TRUE(service_->IsRateLimitedForTesting());

  // Adding another account while rate limited should not trigger new active
  // fetchers and records TriggerCauseRateLimited histogram.
  AccountInfo account2 =
      identity_test_env_.MakeAccountAvailable("account2@gmail.com");
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account2.GetGaiaId()));
  histograms.ExpectBucketCount(
      "Signin.AccountPreview.TriggerCauseRateLimited",
      AccountPreviewDataServiceImpl::FetchTriggerCause::kRefreshTokenUpdated,
      1);

  // Fast forward by 24 hours.
  task_environment_.FastForwardBy(base::Hours(24));
  EXPECT_FALSE(service_->IsRateLimitedForTesting());
}

TEST_F(AccountPreviewDataServiceTest,
       RateLimitPersistedAcrossServiceRecreation) {
  Mock429Fetch(&test_url_loader_factory_);
  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("account@gmail.com");
  run_loop.Run();

  test_url_loader_factory_.ClearResponses();
  EXPECT_TRUE(service_->IsRateLimitedForTesting());

  // Re-create the service.
  auto helper = std::make_unique<TestWaitForNetworkCallbackHelper>();
  network_delay_helper_ = helper.get();
  service_ = std::make_unique<AccountPreviewDataServiceImpl>(
      identity_test_env_.signin_client(), identity_test_env_.identity_manager(),
      &sync_service_, &local_state_, &prefs_,
      test_url_loader_factory_.GetSafeWeakWrapper(), std::move(helper),
      version_info::Channel::UNKNOWN, &profile_metrics_service_);

  EXPECT_TRUE(service_->IsRateLimitedForTesting());

  // After 24 hours, rate limit expires in the recreated service as well.
  task_environment_.FastForwardBy(base::Hours(24));
  EXPECT_FALSE(service_->IsRateLimitedForTesting());
}

TEST_F(AccountPreviewDataServiceTest, RateLimitDisabledByFeatureParam) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      switches::kEnableAccountPreviewData,
      {{switches::kAccountPreviewData429RateLimitDuration.name, "0s"}});

  Mock429Fetch(&test_url_loader_factory_);
  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("account@gmail.com");
  run_loop.Run();

  // With duration set to 0, rate limiting is disabled.
  EXPECT_FALSE(service_->IsRateLimitedForTesting());
}

TEST_F(AccountPreviewDataServiceTest, RateLimitOn429PeriodicRefresh) {
  base::HistogramTester histograms;

  // Have 1 account with successfully cached preview data.
  MockSuccessfulFetch(&test_url_loader_factory_, {.bookmark_count = 5});
  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("account@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(account.GetEmail()), account.GetGaiaId()}});
#endif
  run_loop.Run();

  ASSERT_TRUE(service_->GetAccountPreviewData(account.GetGaiaId()).has_value());
  auto preferred_account = service_->GetPreferredAccountForSignin();
  ASSERT_TRUE(preferred_account.has_value());
  EXPECT_EQ(account.GetGaiaId(), preferred_account->gaia_id);

  // Fast forward by 12 hours.
  task_environment_.FastForwardBy(base::Hours(12));

  // Simulate hitting 429 at the 12-hour mark.
  prefs_.SetTime(prefs::kAccountPreviewDataLast429TimePref, base::Time::Now());
  EXPECT_TRUE(service_->IsRateLimitedForTesting());

  // Advance by another 12 hours to trigger the 24-hour periodic refresh.
  // The service is still within the 429 rate-limit window (12h elapsed < 24h).
  task_environment_.FastForwardBy(base::Hours(12));

  // The periodic refresh should have been denied due to rate limit, recording
  // the histogram.
  histograms.ExpectBucketCount(
      "Signin.AccountPreview.TriggerCauseRateLimited",
      AccountPreviewDataServiceImpl::FetchTriggerCause::kPeriodicRefresh, 1);

  // Cached data is cleared on periodic refresh.
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account.GetGaiaId()).has_value());
  EXPECT_FALSE(service_->GetPreferredAccountForSignin().has_value());
}

TEST_F(AccountPreviewDataServiceTest, PreconnectsSocketsOnFetch) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  const GURL expected_base_url =
      AccountPreviewDataFetcher::GetBaseUrlForChannel(
          version_info::Channel::UNKNOWN);
  // Preconnect should be called only once even when multiple accounts are
  // fetched concurrently in the same batch.
  EXPECT_CALL(*mock_network_context_,
              PreconnectSockets(
                  /*num_streams=*/1, expected_base_url,
                  AccountPreviewDataFetcher::kCredentialsMode,
                  net::NetworkAnonymizationKey::CreateSameSite(
                      net::SchemefulSite(expected_base_url)),
                  testing::_,
                  net::MutableNetworkTrafficAnnotationTag(
                      AccountPreviewDataFetcher::GetTrafficAnnotation()),
                  testing::Eq(std::nullopt), testing::_))
      .Times(1);

  {
    AllDataAvailableWaiter waiter(service_.get());
    identity_test_env_.MakeAccountAvailable("account1@gmail.com");
    identity_test_env_.MakeAccountAvailable("account2@gmail.com");
    // Mock responses only after both accounts are added so that on platforms
    // where MakeAccountAvailable runs a nested RunLoop (e.g. ChromeOS), the
    // first fetch remains in-flight when the second account is added.
    MockSuccessfulFetch(&test_url_loader_factory_);
    waiter.Wait();
    testing::Mock::VerifyAndClearExpectations(mock_network_context_);
  }

  // Once the batch has completed and no fetchers are active, a new fetch
  // triggers preconnect again.
  EXPECT_CALL(*mock_network_context_,
              PreconnectSockets(
                  /*num_streams=*/1, expected_base_url,
                  AccountPreviewDataFetcher::kCredentialsMode,
                  net::NetworkAnonymizationKey::CreateSameSite(
                      net::SchemefulSite(expected_base_url)),
                  testing::_,
                  net::MutableNetworkTrafficAnnotationTag(
                      AccountPreviewDataFetcher::GetTrafficAnnotation()),
                  testing::Eq(std::nullopt), testing::_))
      .Times(1);

  {
    AllDataAvailableWaiter waiter(service_.get());
    identity_test_env_.MakeAccountAvailable("account3@gmail.com");
    waiter.Wait();
  }
}

TEST_F(AccountPreviewDataServiceTest,
       DoesNotPreconnectWhenFetchOptimizationsDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      switches::kEnableAccountPreviewDataFetchOptimizations);

  EXPECT_CALL(*mock_network_context_, PreconnectSockets).Times(0);

  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  identity_test_env_.MakeAccountAvailable("account@gmail.com");
  run_loop.Run();
}

TEST_F(AccountPreviewDataServiceTest,
       DoesNotPreconnectWhenPreconnectParamDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      switches::kEnableAccountPreviewDataFetchOptimizations,
      {{switches::kAccountPreviewDataPreconnect.name, "false"}});

  EXPECT_CALL(*mock_network_context_, PreconnectSockets).Times(0);

  MockSuccessfulFetch(&test_url_loader_factory_);
  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  identity_test_env_.MakeAccountAvailable("account@gmail.com");
  run_loop.Run();
}

TEST_F(
    AccountPreviewDataServiceTest,
    GetPreferredAccountForSigninDisregardsPreferredAccountSignedInOnOtherProfile) {
  base::HistogramTester histogram_tester;
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  AllDataAvailableWaiter waiter(service_.get());
  AccountInfo account1 = MakeRegularAccountAvailable("account1@gmail.com");
  AccountInfo account2 = MakeRegularAccountAvailable("account2@gmail.com");
  static_cast<TestSigninClient*>(identity_test_env_.signin_client())
      ->set_accounts_signed_in_on_other_profiles({account1.GetGaiaId()});
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(account1.GetEmail()), account1.GetGaiaId()},
       {std::string(account2.GetEmail()), account2.GetGaiaId()}});
#endif

  SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 50});
  SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 10});
  waiter.Wait();

  // account1 is the preferred candidate (more passwords), but because it is
  // signed in on another profile, it is disregarded and no account is selected.
  EXPECT_EQ(service_->GetPreferredAccountForSignin(), std::nullopt);
  histogram_tester.ExpectUniqueSample(
      "Signin.SelectionHeuristic.Reason",
      AccountPreviewSelectionReason::kNoSelectionSignedInOnOtherProfile, 1);
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSwitchingDisregardsAccountSignedInOnOtherProfile) {
  base::HistogramTester histogram_tester;
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  AllDataAvailableWaiter waiter(service_.get());
  AccountInfo primary = MakeRegularPrimaryAccountAvailable(
      "primary@gmail.com", ConsentLevel::kSignin);
  AccountInfo secondary = MakeRegularAccountAvailable("secondary@gmail.com");
  static_cast<TestSigninClient*>(identity_test_env_.signin_client())
      ->set_accounts_signed_in_on_other_profiles({secondary.GetGaiaId()});
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(primary.GetEmail()), primary.GetGaiaId()},
       {std::string(secondary.GetEmail()), secondary.GetGaiaId()}});
#endif

  SimulateSuccessfulFetch(&test_url_loader_factory_);
  SimulateSuccessfulFetch(
      &test_url_loader_factory_, {.password_count = 50},
      {DevicePreview{
          .cache_guid = "other_device",
          .last_updated = base::Time::Now(),
          .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
          .form_factor =
              sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE}});
  waiter.Wait();

  EXPECT_EQ(service_->GetPreferredAccountForSwitching(), std::nullopt);
  histogram_tester.ExpectUniqueSample(
      "Signin.SwitchingHeuristic.WouldShowPromo2",
      AccountSwitchingSelectionOutcome::
          kWouldNotShowSecondarySignedInOnOtherProfile,
      1);
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSigninTreatsUnknownManagementAsNonRegular) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  AllDataAvailableWaiter waiter(service_.get());
  AccountInfo acc1 = MakeRegularAccountAvailable("acc1@gmail.com");
  // `acc2` has known non-child status, but unknown management status.
  AccountInfo acc2 = identity_test_env_.MakeAccountAvailable(
      identity_test_env_.CreateAccountAvailabilityOptionsBuilder()
          .WithoutRefreshToken()
          .Build("acc2@gmail.com"));
  identity_test_env_.UpdateAccountInfoForAccount(
      AccountInfo::Builder(acc2)
          .SetIsChildAccount(signin::Tribool::kFalse)
          .Build());
  acc2 = identity_test_env_.MakeAccountAvailable("acc2@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(acc1.GetEmail()), acc1.GetGaiaId()},
       {std::string(acc2.GetEmail()), acc2.GetGaiaId()}});
#endif

  SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 0});
  SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 50});
  waiter.Wait();

  // Unknown management status is treated as non-regular, so `acc2` is not
  // offered over `acc1`.
  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, acc1.GetGaiaId())));
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSigninTreatsUnknownChildAsNonRegular) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  AllDataAvailableWaiter waiter(service_.get());
  AccountInfo acc1 = MakeRegularAccountAvailable("acc1@gmail.com");
  // `acc2` has known non-managed status, but unknown child status.
  AccountInfo acc2 = identity_test_env_.MakeAccountAvailable(
      identity_test_env_.CreateAccountAvailabilityOptionsBuilder()
          .WithoutRefreshToken()
          .Build("acc2@gmail.com"));
  identity_test_env_.UpdateAccountInfoForAccount(
      AccountInfo::Builder(acc2)
          .SetHostedDomain(signin::constants::kNoHostedDomainFound)
          .Build());
  acc2 = identity_test_env_.MakeAccountAvailable("acc2@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(acc1.GetEmail()), acc1.GetGaiaId()},
       {std::string(acc2.GetEmail()), acc2.GetGaiaId()}});
#endif

  SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 0});
  SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 50});
  waiter.Wait();

  // Unknown child status is treated as non-regular, so `acc2` is not offered
  // over `acc1`.
  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, acc1.GetGaiaId())));
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSwitchingTreatsUnknownStatusAsNonRegular) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  AllDataAvailableWaiter waiter(service_.get());
  // `primary` starts with unknown management/child status.
  AccountInfo primary = identity_test_env_.MakePrimaryAccountAvailable(
      "primary@gmail.com", ConsentLevel::kSignin);
  AccountInfo sec = MakeRegularAccountAvailable("sec@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(primary.GetEmail()), primary.GetGaiaId()},
       {std::string(sec.GetEmail()), sec.GetGaiaId()}});
#endif

  const std::vector<DevicePreview> other_devices = {DevicePreview{
      .cache_guid = "other_device",
      .last_updated = base::Time::Now(),
      .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE}};

  SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 0});
  SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 50},
                          other_devices);
  waiter.Wait();

  EXPECT_EQ(service_->GetPreferredAccountForSwitching(), std::nullopt);
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSwitchingSkipsSecondaryWithUnknownStatus) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  AllDataAvailableWaiter waiter(service_.get());
  AccountInfo primary = MakeRegularPrimaryAccountAvailable(
      "primary@gmail.com", ConsentLevel::kSignin);
  AccountInfo sec1 = identity_test_env_.MakeAccountAvailable("sec1@gmail.com");
  AccountInfo sec2 = MakeRegularAccountAvailable("sec2@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(primary.GetEmail()), primary.GetGaiaId()},
       {std::string(sec1.GetEmail()), sec1.GetGaiaId()},
       {std::string(sec2.GetEmail()), sec2.GetGaiaId()}});
#endif

  const std::vector<DevicePreview> other_devices = {DevicePreview{
      .cache_guid = "other_device",
      .last_updated = base::Time::Now(),
      .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE}};

  SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 0});
  SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 100},
                          other_devices);
  SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 50},
                          other_devices);
  waiter.Wait();

  // `sec1` has unknown status, so it is skipped and `sec2` is selected.
  EXPECT_THAT(service_->GetPreferredAccountForSwitching(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, sec2.GetGaiaId())));
}

TEST_F(AccountPreviewDataServiceTest, GetPreviewDataForAccountCachedData) {
  const std::vector<DevicePreview> devices = {DevicePreview{
      .cache_guid = "device_1",
      .last_updated = base::Time::Now(),
      .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE,
      .interested_data_types = {syncer::BOOKMARKS, syncer::PASSWORDS},
  }};
  MockSuccessfulFetch(
      &test_url_loader_factory_,
      {.bookmark_count = 12, .password_count = 34, .history_count = 56},
      devices);
  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");
  run_loop.Run();

  test_url_loader_factory_.ClearResponses();
  const int pending_requests_before = test_url_loader_factory_.NumPending();

  base::test::TestFuture<std::optional<AccountPreviewData>> future;
  service_->GetPreviewDataForAccount(account.GetGaiaId(), future.GetCallback());
  EXPECT_TRUE(future.IsReady());

  std::optional<AccountPreviewData> data = future.Take();
  ASSERT_TRUE(data.has_value());
  EXPECT_EQ(data->counts[syncer::BOOKMARKS], 12u);
  EXPECT_EQ(data->counts[syncer::PASSWORDS], 34u);
  EXPECT_EQ(data->counts[syncer::HISTORY], 56u);
  EXPECT_EQ(data->devices, devices);
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account.GetGaiaId()));
  EXPECT_EQ(test_url_loader_factory_.NumPending(), pending_requests_before);
  EXPECT_FALSE(test_url_loader_factory_.IsPending(GetTestStatsUrl()));
  EXPECT_FALSE(test_url_loader_factory_.IsPending(GetTestPreviewsUrl()));
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreviewDataForAccountTriggersNewFetchWithoutComputingPreferences) {
  // Verify `GetPreviewDataForAccount()` works even when preferred account
  // selection is disabled (e.g. only switching account is enabled).
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{switches::kEnableAccountPreviewSwitchingAccount},
      /*disabled_features=*/{
          switches::kEnableAccountPreviewPreferredAccount,
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
          switches::kEnableAccountPreviewPreferredAccountFRE,
#endif
      });

  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  const std::vector<DevicePreview> other_devices = {DevicePreview{
      .cache_guid = "other_device",
      .last_updated = base::Time::Now(),
      .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE,
      .interested_data_types = {syncer::PASSWORDS},
  }};

  // Perform an initial batch fetch so the switching preference and last-fetch
  // account list are persisted in prefs.
  AccountInfo primary;
  AccountInfo secondary;
  {
    AllDataAvailableWaiter initial_waiter(service_.get());
    primary = MakeRegularPrimaryAccountAvailable("primary@gmail.com",
                                                 ConsentLevel::kSignin);
    secondary = MakeRegularAccountAvailable("secondary@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
    identity_test_env_.SetCookieAccounts(
        {{std::string(primary.GetEmail()), primary.GetGaiaId()},
         {std::string(secondary.GetEmail()), secondary.GetGaiaId()}});
#endif
    SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 0});
    SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 100},
                            other_devices);
    initial_waiter.Wait();
  }

  std::optional<AccountPreviewPreference> stored_switching_pref =
      service_->GetPreferredAccountForSwitching();
  ASSERT_THAT(stored_switching_pref,
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, secondary.GetGaiaId())));
  ASSERT_EQ(service_->GetPreferredAccountForSignin(), std::nullopt);

  // Simulate a browser restart where prefs are preserved (and periodic timer
  // is not due yet), so switching preference is available but in-memory exact
  // counts are empty for both primary and secondary accounts.
  base::Time last_update_time = base::Time::Now();
  prefs_.SetTime(prefs::kAccountPreviewDataLastUpdatePref, last_update_time);
  network_delay_helper_ = nullptr;
  service_.reset();

  auto helper = std::make_unique<TestWaitForNetworkCallbackHelper>();
  network_delay_helper_ = helper.get();
  service_ = std::make_unique<AccountPreviewDataServiceImpl>(
      identity_test_env_.signin_client(), identity_test_env_.identity_manager(),
      &sync_service_, &local_state_, &prefs_,
      test_url_loader_factory_.GetSafeWeakWrapper(), std::move(helper),
      version_info::Channel::UNKNOWN, &profile_metrics_service_);

  ASSERT_EQ(service_->GetPreferredAccountForSwitching(), stored_switching_pref);
  ASSERT_FALSE(
      service_->GetAccountPreviewData(primary.GetGaiaId()).has_value());
  ASSERT_FALSE(
      service_->GetAccountPreviewData(secondary.GetGaiaId()).has_value());
  ASSERT_FALSE(service_->HasActiveFetcherForTesting(primary.GetGaiaId()));
  ASSERT_FALSE(service_->HasActiveFetcherForTesting(secondary.GetGaiaId()));

  AllDataAvailableWaiter batch_waiter(service_.get());

  // Request exact counts for both primary and secondary accounts.
  base::test::TestFuture<std::optional<AccountPreviewData>> primary_future;
  service_->GetPreviewDataForAccount(primary.GetGaiaId(),
                                     primary_future.GetCallback());
  base::test::TestFuture<std::optional<AccountPreviewData>> secondary_future;
  service_->GetPreviewDataForAccount(secondary.GetGaiaId(),
                                     secondary_future.GetCallback());

  EXPECT_FALSE(primary_future.IsReady());
  EXPECT_FALSE(secondary_future.IsReady());
  EXPECT_TRUE(service_->HasActiveFetcherForTesting(primary.GetGaiaId()));
  EXPECT_TRUE(service_->HasActiveFetcherForTesting(secondary.GetGaiaId()));

  // Return data that would disqualify switching if heuristics were recomputed
  // (primary now has more data than secondary).
  SimulateSuccessfulFetch(
      &test_url_loader_factory_,
      {.bookmark_count = 50, .password_count = 200, .history_count = 10},
      other_devices);
  SimulateSuccessfulFetch(
      &test_url_loader_factory_,
      {.bookmark_count = 3, .password_count = 7, .history_count = 1});

  std::optional<AccountPreviewData> primary_data = primary_future.Take();
  ASSERT_TRUE(primary_data.has_value());
  EXPECT_EQ(primary_data->counts[syncer::BOOKMARKS], 50u);
  EXPECT_EQ(primary_data->counts[syncer::PASSWORDS], 200u);
  EXPECT_EQ(primary_data->counts[syncer::HISTORY], 10u);
  EXPECT_EQ(primary_data->devices, other_devices);

  std::optional<AccountPreviewData> secondary_data = secondary_future.Take();
  ASSERT_TRUE(secondary_data.has_value());
  EXPECT_EQ(secondary_data->counts[syncer::BOOKMARKS], 3u);
  EXPECT_EQ(secondary_data->counts[syncer::PASSWORDS], 7u);
  EXPECT_EQ(secondary_data->counts[syncer::HISTORY], 1u);
  EXPECT_TRUE(secondary_data->devices.empty());

  // Neither preferred nor switching preference should be recomputed, and the
  // periodic timer / batch completion should not be triggered.
  EXPECT_FALSE(batch_waiter.is_all_data_available());
  EXPECT_EQ(service_->GetPreferredAccountForSignin(), std::nullopt);
  EXPECT_EQ(service_->GetPreferredAccountForSwitching(), stored_switching_pref);
  EXPECT_EQ(prefs_.GetTime(prefs::kAccountPreviewDataLastUpdatePref),
            last_update_time);

  // Subsequent calls should now be served synchronously from in-memory cache.
  base::test::TestFuture<std::optional<AccountPreviewData>> cached_future;
  service_->GetPreviewDataForAccount(secondary.GetGaiaId(),
                                     cached_future.GetCallback());
  EXPECT_TRUE(cached_future.IsReady());
  EXPECT_EQ(cached_future.Take(), secondary_data);
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreviewDataForAccountAttachesToOngoingBatchFetch) {
  AccountInfo account1 =
      identity_test_env_.MakeAccountAvailable("account1@gmail.com");

  ASSERT_TRUE(service_->HasActiveFetcherForTesting(account1.GetGaiaId()));
  AccountPreviewDataFetcher* initial_fetcher =
      service_->GetFetcherForTesting(account1.GetGaiaId());
  ASSERT_NE(initial_fetcher, nullptr);

  base::test::TestFuture<std::optional<AccountPreviewData>> future;
  service_->GetPreviewDataForAccount(account1.GetGaiaId(),
                                     future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  // Must attach to the existing fetcher rather than starting a new one.
  EXPECT_EQ(service_->GetFetcherForTesting(account1.GetGaiaId()),
            initial_fetcher);

  AllDataAvailableWaiter waiter(service_.get());
  MockSuccessfulFetch(&test_url_loader_factory_,
                      {.bookmark_count = 15, .password_count = 25});

  std::optional<AccountPreviewData> data = future.Take();
  waiter.Wait();

  ASSERT_TRUE(data.has_value());
  EXPECT_EQ(data->counts[syncer::BOOKMARKS], 15u);
  EXPECT_EQ(data->counts[syncer::PASSWORDS], 25u);
  EXPECT_TRUE(waiter.is_all_data_available());
  EXPECT_EQ(service_->GetAccountPreviewData(account1.GetGaiaId()), data);
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreviewDataForAccountMultipleConcurrentRequestsAttachToSingleFetch) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  // Make an account available with a failed initial fetch so no data is cached
  // and no batch fetcher is active.
  MockFailedStatsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  MockFailedPreviewsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  AllDataAvailableWaiter initial_waiter(service_.get());
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");
  initial_waiter.Wait();
  test_url_loader_factory_.ClearResponses();

  ASSERT_FALSE(
      service_->GetAccountPreviewData(account.GetGaiaId()).has_value());
  ASSERT_FALSE(service_->HasActiveFetcherForTesting(account.GetGaiaId()));

  // Start a single-account fetch and attach additional concurrent requests for
  // both `AccountPreviewData` and `AccountPreviewPreference`.
  base::test::TestFuture<std::optional<AccountPreviewData>> data_future_1;
  service_->GetPreviewDataForAccount(account.GetGaiaId(),
                                     data_future_1.GetCallback());
  AccountPreviewDataFetcher* fetcher =
      service_->GetFetcherForTesting(account.GetGaiaId());
  ASSERT_NE(fetcher, nullptr);

  base::test::TestFuture<std::optional<AccountPreviewData>> data_future_2;
  service_->GetPreviewDataForAccount(account.GetGaiaId(),
                                     data_future_2.GetCallback());
  base::test::TestFuture<std::optional<AccountPreviewPreference>> pref_future;
  service_->GetPreviewPreferenceForAccount(account.GetGaiaId(),
                                           pref_future.GetCallback());

  EXPECT_EQ(service_->GetFetcherForTesting(account.GetGaiaId()), fetcher);
  EXPECT_FALSE(data_future_1.IsReady());
  EXPECT_FALSE(data_future_2.IsReady());
  EXPECT_FALSE(pref_future.IsReady());

  SimulateSuccessfulFetch(&test_url_loader_factory_,
                          {.bookmark_count = 20, .password_count = 50});

  std::optional<AccountPreviewData> data_1 = data_future_1.Take();
  std::optional<AccountPreviewData> data_2 = data_future_2.Take();
  std::optional<AccountPreviewPreference> pref = pref_future.Take();

  ASSERT_TRUE(data_1.has_value());
  EXPECT_EQ(data_1->counts[syncer::BOOKMARKS], 20u);
  EXPECT_EQ(data_1->counts[syncer::PASSWORDS], 50u);
  EXPECT_EQ(data_2, data_1);
  EXPECT_THAT(
      pref, testing::Optional(testing::Field(&AccountPreviewPreference::gaia_id,
                                             account.GetGaiaId())));
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreviewDataForAccountInvalidOrUnauthenticatedAccount) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());
  EXPECT_CALL(*mock_network_context_, PreconnectSockets).Times(0);

  // Non-existent account.
  {
    base::test::TestFuture<std::optional<AccountPreviewData>> future;
    service_->GetPreviewDataForAccount(GaiaId("non_existent_gaia_id"),
                                       future.GetCallback());
    EXPECT_TRUE(future.IsReady());
    EXPECT_EQ(future.Take(), std::nullopt);
    EXPECT_FALSE(
        service_->HasActiveFetcherForTesting(GaiaId("non_existent_gaia_id")));
  }

  // Empty GaiaId.
  {
    base::test::TestFuture<std::optional<AccountPreviewData>> future;
    service_->GetPreviewDataForAccount(GaiaId(), future.GetCallback());
    EXPECT_TRUE(future.IsReady());
    EXPECT_EQ(future.Take(), std::nullopt);
  }

  // Account without refresh token.
  {
    AccountInfo no_token_account = identity_test_env_.MakeAccountAvailable(
        identity_test_env_.CreateAccountAvailabilityOptionsBuilder()
            .WithoutRefreshToken()
            .Build("notoken@gmail.com"));
    base::test::TestFuture<std::optional<AccountPreviewData>> future;
    service_->GetPreviewDataForAccount(no_token_account.GetGaiaId(),
                                       future.GetCallback());
    EXPECT_TRUE(future.IsReady());
    EXPECT_EQ(future.Take(), std::nullopt);
    EXPECT_FALSE(
        service_->HasActiveFetcherForTesting(no_token_account.GetGaiaId()));
  }

  // Account with persistent refresh token error.
  {
    AccountInfo error_account = identity_test_env_.MakeAccountAvailable(
        identity_test_env_.CreateAccountAvailabilityOptionsBuilder()
            .WithoutRefreshToken()
            .Build("error@gmail.com"));
    identity_test_env_.SetInvalidRefreshTokenForAccount(
        error_account.GetAccountId());
    base::test::TestFuture<std::optional<AccountPreviewData>> future;
    service_->GetPreviewDataForAccount(error_account.GetGaiaId(),
                                       future.GetCallback());
    EXPECT_TRUE(future.IsReady());
    EXPECT_EQ(future.Take(), std::nullopt);
    EXPECT_FALSE(
        service_->HasActiveFetcherForTesting(error_account.GetGaiaId()));
  }
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreviewDataForAccountRefreshTokensNotLoaded) {
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");
  identity_test_env_.ResetToAccountsNotYetLoadedFromDiskState();

  base::test::TestFuture<std::optional<AccountPreviewData>> future;
  service_->GetPreviewDataForAccount(account.GetGaiaId(), future.GetCallback());
  EXPECT_TRUE(future.IsReady());
  EXPECT_EQ(future.Take(), std::nullopt);
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreviewDataForAccountSigninDisallowed) {
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");
  ASSERT_TRUE(service_->HasActiveFetcherForTesting(account.GetGaiaId()));

  // Attach to ongoing fetch, then disallow sign-in. Pending callback should be
  // notified with nullopt.
  base::test::TestFuture<std::optional<AccountPreviewData>> inflight_future;
  service_->GetPreviewDataForAccount(account.GetGaiaId(),
                                     inflight_future.GetCallback());
  EXPECT_FALSE(inflight_future.IsReady());

  prefs_.SetBoolean(prefs::kSigninAllowed, false);
  EXPECT_TRUE(inflight_future.IsReady());
  EXPECT_EQ(inflight_future.Take(), std::nullopt);
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account.GetGaiaId()));

  // Subsequent calls while sign-in is disallowed return nullopt synchronously
  // without starting a fetch.
  base::test::TestFuture<std::optional<AccountPreviewData>> disallowed_future;
  service_->GetPreviewDataForAccount(account.GetGaiaId(),
                                     disallowed_future.GetCallback());
  EXPECT_TRUE(disallowed_future.IsReady());
  EXPECT_EQ(disallowed_future.Take(), std::nullopt);
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account.GetGaiaId()));
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreviewDataForAccountFetchFailureAndAccountRemoval) {
  // 1. Network failure resolves callback with nullopt.
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");
  base::test::TestFuture<std::optional<AccountPreviewData>> failure_future;
  service_->GetPreviewDataForAccount(account.GetGaiaId(),
                                     failure_future.GetCallback());
  MockFailedStatsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  MockFailedPreviewsFetch(&test_url_loader_factory_, net::ERR_FAILED);
  EXPECT_EQ(failure_future.Take(), std::nullopt);
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account.GetGaiaId()).has_value());

  // 2. Account removal while a single fetch is in flight resolves callback with
  // nullopt.
  test_url_loader_factory_.ClearResponses();
  base::test::TestFuture<std::optional<AccountPreviewData>> removal_future;
  service_->GetPreviewDataForAccount(account.GetGaiaId(),
                                     removal_future.GetCallback());
  ASSERT_TRUE(service_->HasActiveFetcherForTesting(account.GetGaiaId()));
  EXPECT_FALSE(removal_future.IsReady());

  identity_test_env_.RemoveRefreshTokenForAccount(account.GetAccountId());
  EXPECT_TRUE(removal_future.IsReady());
  EXPECT_EQ(removal_future.Take(), std::nullopt);
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account.GetGaiaId()));
}

TEST_F(AccountPreviewDataServiceTest, GetPreviewDataForAccountRateLimited) {
  base::HistogramTester histograms;
  Mock429Fetch(&test_url_loader_factory_);
  base::RunLoop run_loop;
  service_->SetFetchCompleteCallbackForTesting(run_loop.QuitClosure());
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("account@gmail.com");
  run_loop.Run();

  test_url_loader_factory_.ClearResponses();
  ASSERT_TRUE(service_->IsRateLimitedForTesting());

  // Single data request is rejected synchronously while rate-limited.
  base::test::TestFuture<std::optional<AccountPreviewData>> blocked_future;
  service_->GetPreviewDataForAccount(account.GetGaiaId(),
                                     blocked_future.GetCallback());
  EXPECT_TRUE(blocked_future.IsReady());
  EXPECT_EQ(blocked_future.Take(), std::nullopt);
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account.GetGaiaId()));
  histograms.ExpectBucketCount("Signin.AccountPreview.SingleRequestRateLimited",
                               true, 1);

  // After rate-limit expires, a new fetch succeeds and returns exact counts.
  task_environment_.FastForwardBy(base::Hours(25));
  ASSERT_FALSE(service_->IsRateLimitedForTesting());

  MockSuccessfulFetch(&test_url_loader_factory_,
                      {.bookmark_count = 11, .password_count = 22});
  base::test::TestFuture<std::optional<AccountPreviewData>> allowed_future;
  service_->GetPreviewDataForAccount(account.GetGaiaId(),
                                     allowed_future.GetCallback());
  std::optional<AccountPreviewData> data = allowed_future.Take();
  ASSERT_TRUE(data.has_value());
  EXPECT_EQ(data->counts[syncer::BOOKMARKS], 11u);
  EXPECT_EQ(data->counts[syncer::PASSWORDS], 22u);
}

#if BUILDFLAG(IS_IOS)
TEST_F(AccountPreviewDataServiceTest,
       BrowserSigninPolicyDisabledSuppressesFetchesAndClearsData) {
  local_state_.SetInteger(prefs::kBrowserSigninPolicy,
                          kBrowserSigninModeDisabled);

  AccountInfo account1 = MakeRegularAccountAvailable("account1@gmail.com");
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account1.GetGaiaId()));
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account1.GetGaiaId()).has_value());
  EXPECT_FALSE(service_->GetPreferredAccountForSignin().has_value());

  // Toggling `kSigninAllowed` while `BrowserSignin` policy is still disabled
  // must not re-enable fetches. Clear the last-update pref first so an
  // accidental re-enable would fire the periodic timer immediately.
  prefs_.ClearPref(prefs::kAccountPreviewDataLastUpdatePref);
  prefs_.SetBoolean(prefs::kSigninAllowed, false);
  prefs_.SetBoolean(prefs::kSigninAllowed, true);
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account1.GetGaiaId()));

  // Switching `BrowserSignin` policy to forced re-enables observation and
  // fires the periodic timer immediately since the last-update pref was
  // cleared above.
  MockSuccessfulFetch(&test_url_loader_factory_);
  AllDataAvailableWaiter waiter(service_.get());
  local_state_.SetInteger(prefs::kBrowserSigninPolicy,
                          kBrowserSigninModeForced);
  waiter.Wait();

  EXPECT_TRUE(
      service_->GetAccountPreviewData(account1.GetGaiaId()).has_value());
  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account1.GetGaiaId())));

  // Disabling `BrowserSignin` policy dynamically clears cached data and stored
  // results, and stops observing future account updates.
  local_state_.SetInteger(prefs::kBrowserSigninPolicy,
                          kBrowserSigninModeDisabled);
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account1.GetGaiaId()).has_value());
  EXPECT_FALSE(service_->GetPreferredAccountForSignin().has_value());

  AccountInfo account2 = MakeRegularAccountAvailable("account2@gmail.com");
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account2.GetGaiaId()));
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account2.GetGaiaId()).has_value());
}

TEST_F(AccountPreviewDataServiceTest,
       BrowserSigninPolicyDisabledAtStartupAndReenabled) {
  network_delay_helper_ = nullptr;
  service_.reset();

  AccountInfo account = MakeRegularAccountAvailable("user@gmail.com");
  prefs_.ClearPref(prefs::kAccountPreviewDataLastUpdatePref);
  local_state_.SetInteger(prefs::kBrowserSigninPolicy,
                          kBrowserSigninModeDisabled);

  auto helper = std::make_unique<TestWaitForNetworkCallbackHelper>();
  network_delay_helper_ = helper.get();
  service_ = std::make_unique<AccountPreviewDataServiceImpl>(
      identity_test_env_.signin_client(), identity_test_env_.identity_manager(),
      &sync_service_, &local_state_, &prefs_,
      test_url_loader_factory_.GetSafeWeakWrapper(), std::move(helper),
      version_info::Channel::UNKNOWN, &profile_metrics_service_);

  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account.GetGaiaId()));
  EXPECT_FALSE(
      service_->GetAccountPreviewData(account.GetGaiaId()).has_value());

  // Re-enabling `BrowserSignin` policy starts the periodic timer and fetches
  // preview data immediately since no update has occurred yet.
  MockSuccessfulFetch(&test_url_loader_factory_);
  AllDataAvailableWaiter waiter(service_.get());
  local_state_.SetInteger(prefs::kBrowserSigninPolicy,
                          kBrowserSigninModeEnabled);
  waiter.Wait();

  EXPECT_TRUE(service_->GetAccountPreviewData(account.GetGaiaId()).has_value());
  EXPECT_THAT(service_->GetPreferredAccountForSignin(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, account.GetGaiaId())));
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSigninAsyncRunsWithNulloptIfPolicyDisabled) {
  base::test::ScopedFeatureList feature_list{
      switches::kEnableAccountPreviewPreferredAccountFRE};
  network_delay_helper_->SetNetworkCallsDelayed(true);
  identity_test_env_.MakePrimaryAccountAvailable("user@gmail.com",
                                                 ConsentLevel::kSignin);
  base::HistogramTester histograms;
  base::test::TestFuture<std::optional<AccountPreviewPreference>>
      reentrant_future;
  bool callback_ran = false;
  service_->GetPreferredAccountForSigninAsync(
      base::BindLambdaForTesting(
          [&](std::optional<AccountPreviewPreference> pref) {
            callback_ran = true;
            EXPECT_EQ(std::nullopt, pref);
            // Re-entrant call must not be stranded on a stale barrier and must
            // run its callback asynchronously.
            service_->GetPreferredAccountForSigninAsync(
                reentrant_future.GetCallback(), kDefaultAsyncFetchTimeout);
            EXPECT_FALSE(reentrant_future.IsReady());
          }),
      kDefaultAsyncFetchTimeout);
  EXPECT_FALSE(callback_ran);

  local_state_.SetInteger(prefs::kBrowserSigninPolicy,
                          kBrowserSigninModeDisabled);
  EXPECT_FALSE(callback_ran);
  EXPECT_EQ(std::nullopt, reentrant_future.Get());
  EXPECT_TRUE(callback_ran);
  histograms.ExpectUniqueSample(
      "Signin.AccountPreview.AsyncPreferredAccountResult",
      AccountPreviewDataServiceImpl::AsyncPreferredAccountResult::kCancelled,
      1);
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreviewDataAndPreferenceForAccountBrowserSigninPolicyDisabled) {
  AccountInfo account =
      identity_test_env_.MakeAccountAvailable("user@gmail.com");
  ASSERT_TRUE(service_->HasActiveFetcherForTesting(account.GetGaiaId()));

  // Attach to ongoing fetch, then disable `BrowserSignin` policy. Both pending
  // callbacks should be notified with nullopt.
  base::test::TestFuture<std::optional<AccountPreviewData>>
      inflight_data_future;
  base::test::TestFuture<std::optional<AccountPreviewPreference>>
      inflight_pref_future;
  service_->GetPreviewDataForAccount(account.GetGaiaId(),
                                     inflight_data_future.GetCallback());
  service_->GetPreviewPreferenceForAccount(account.GetGaiaId(),
                                           inflight_pref_future.GetCallback());
  EXPECT_FALSE(inflight_data_future.IsReady());
  EXPECT_FALSE(inflight_pref_future.IsReady());

  local_state_.SetInteger(prefs::kBrowserSigninPolicy,
                          kBrowserSigninModeDisabled);
  EXPECT_TRUE(inflight_data_future.IsReady());
  EXPECT_EQ(inflight_data_future.Take(), std::nullopt);
  EXPECT_TRUE(inflight_pref_future.IsReady());
  EXPECT_EQ(inflight_pref_future.Take(), std::nullopt);
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account.GetGaiaId()));

  // Subsequent calls while `BrowserSignin` policy is disabled return nullopt
  // synchronously without starting a fetch.
  base::test::TestFuture<std::optional<AccountPreviewData>>
      disallowed_data_future;
  service_->GetPreviewDataForAccount(account.GetGaiaId(),
                                     disallowed_data_future.GetCallback());
  EXPECT_TRUE(disallowed_data_future.IsReady());
  EXPECT_EQ(disallowed_data_future.Take(), std::nullopt);

  base::test::TestFuture<std::optional<AccountPreviewPreference>>
      disallowed_pref_future;
  service_->GetPreviewPreferenceForAccount(
      account.GetGaiaId(), disallowed_pref_future.GetCallback());
  EXPECT_TRUE(disallowed_pref_future.IsReady());
  EXPECT_EQ(disallowed_pref_future.Take(), std::nullopt);
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(account.GetGaiaId()));
}
#endif

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSwitchingWhenReadyReturnsAsynchronouslyWhenIdle) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  // When no switching preference is stored and no batch fetch is in progress,
  // resolves asynchronously with nullopt without triggering a new network
  // fetch.
  base::test::TestFuture<std::optional<AccountPreviewPreference>> empty_future;
  service_->GetPreferredAccountForSwitchingWhenReady(empty_future.GetCallback(),
                                                     base::Seconds(5));
  EXPECT_FALSE(empty_future.IsReady());
  EXPECT_EQ(empty_future.Take(), std::nullopt);
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 0);

  // Populate a stored switching preference, then recreate the service with cold
  // in-memory caches and a fresh periodic timer.
  AccountInfo primary;
  AccountInfo secondary;
  {
    AllDataAvailableWaiter waiter(service_.get());
    primary = MakeRegularPrimaryAccountAvailable("primary@gmail.com",
                                                 ConsentLevel::kSignin);
    secondary = MakeRegularAccountAvailable("secondary@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
    identity_test_env_.SetCookieAccounts(
        {{std::string(primary.GetEmail()), primary.GetGaiaId()},
         {std::string(secondary.GetEmail()), secondary.GetGaiaId()}});
#endif
    SimulateSuccessfulFetch(&test_url_loader_factory_);
    SimulateSuccessfulFetch(
        &test_url_loader_factory_, {.password_count = 50},
        {DevicePreview{
            .cache_guid = "other_device",
            .last_updated = base::Time::Now(),
            .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
            .form_factor =
                sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE}});
    waiter.Wait();
  }
  const std::optional<AccountPreviewPreference> expected =
      service_->GetPreferredAccountForSwitching();
  ASSERT_TRUE(expected.has_value());

  RecreateService();
  base::test::TestFuture<std::optional<AccountPreviewPreference>> stored_future;
  service_->GetPreferredAccountForSwitchingWhenReady(
      stored_future.GetCallback(), base::Seconds(5));
  EXPECT_FALSE(stored_future.IsReady());
  EXPECT_EQ(stored_future.Take(), expected);
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(primary.GetGaiaId()));
  EXPECT_FALSE(service_->HasActiveFetcherForTesting(secondary.GetGaiaId()));

  // Even when a non-clearing batch fetch is in progress (e.g. adding another
  // secondary account), an already-stored switching preference resolves
  // asynchronously right away without waiting for the batch fetch.
  network_delay_helper_->SetNetworkCallsDelayed(true);
  MakeRegularAccountAvailable("third@gmail.com");
  ASSERT_EQ(service_->GetPreferredAccountForSwitching(), expected);

  base::test::TestFuture<std::optional<AccountPreviewPreference>>
      cached_during_fetch_future;
  service_->GetPreferredAccountForSwitchingWhenReady(
      cached_during_fetch_future.GetCallback(), base::Seconds(5));
  EXPECT_FALSE(cached_during_fetch_future.IsReady());
  EXPECT_EQ(cached_during_fetch_future.Take(), expected);
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSwitchingWhenReadyWaitsForPeriodicRefresh) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  AccountInfo primary;
  AccountInfo secondary;
  {
    AllDataAvailableWaiter initial_waiter(service_.get());
    primary = MakeRegularPrimaryAccountAvailable("primary@gmail.com",
                                                 ConsentLevel::kSignin);
    secondary = MakeRegularAccountAvailable("secondary@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
    identity_test_env_.SetCookieAccounts(
        {{std::string(primary.GetEmail()), primary.GetGaiaId()},
         {std::string(secondary.GetEmail()), secondary.GetGaiaId()}});
#endif
    SimulateSuccessfulFetch(&test_url_loader_factory_);
    SimulateSuccessfulFetch(
        &test_url_loader_factory_, {.password_count = 50},
        {DevicePreview{
            .cache_guid = "other_device",
            .last_updated = base::Time::Now(),
            .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
            .form_factor =
                sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE}});
    initial_waiter.Wait();
  }
  ASSERT_TRUE(service_->GetPreferredAccountForSwitching().has_value());

  // Simulate a cold restart after the periodic refresh interval has elapsed so
  // the repeating timer fires immediately in the constructor and clears the
  // stored switching preference while fetching fresh data.
  network_delay_helper_->SetNetworkCallsDelayed(true);
  prefs_.SetTime(prefs::kAccountPreviewDataLastUpdatePref,
                 base::Time::Now() -
                     switches::kAccountPreviewDataPeriodicRefreshTiming.Get() -
                     base::Hours(1));
  network_delay_helper_ = nullptr;
  service_.reset();
  auto helper = std::make_unique<TestWaitForNetworkCallbackHelper>();
  helper->SetNetworkCallsDelayed(true);
  network_delay_helper_ = helper.get();
  service_ = std::make_unique<AccountPreviewDataServiceImpl>(
      identity_test_env_.signin_client(), identity_test_env_.identity_manager(),
      &sync_service_, &local_state_, &prefs_,
      test_url_loader_factory_.GetSafeWeakWrapper(), std::move(helper),
      version_info::Channel::UNKNOWN, &profile_metrics_service_);

  EXPECT_EQ(service_->GetPreferredAccountForSwitching(), std::nullopt);

  base::test::TestFuture<std::optional<AccountPreviewPreference>> future;
  service_->GetPreferredAccountForSwitchingWhenReady(future.GetCallback(),
                                                     base::Seconds(5));
  EXPECT_FALSE(future.IsReady());

  // Completing the periodic refresh resolves the pending callback with the
  // newly computed switching account and populates the in-memory cache.
  network_delay_helper_->SetNetworkCallsDelayed(false);
  SimulateSuccessfulFetch(&test_url_loader_factory_);
  SimulateSuccessfulFetch(
      &test_url_loader_factory_, {.password_count = 50},
      {DevicePreview{
          .cache_guid = "other_device",
          .last_updated = base::Time::Now(),
          .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
          .form_factor =
              sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE}});
  ASSERT_TRUE(future.Wait());
  EXPECT_THAT(future.Take(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, secondary.GetGaiaId())));
  EXPECT_TRUE(service_->GetAccountPreviewData(primary.GetGaiaId()).has_value());
  EXPECT_TRUE(
      service_->GetAccountPreviewData(secondary.GetGaiaId()).has_value());
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSwitchingWhenReadyWaitsForDeferredStartupRefresh) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  // Destroy the service created in `SetUp()` before seeding accounts so it does
  // not start fetches prior to the simulated cold startup below.
  network_delay_helper_ = nullptr;
  service_.reset();

  AccountInfo primary = MakeRegularPrimaryAccountAvailable(
      "primary@gmail.com", ConsentLevel::kSignin);
  AccountInfo secondary = MakeRegularAccountAvailable("secondary@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(primary.GetEmail()), primary.GetGaiaId()},
       {std::string(secondary.GetEmail()), secondary.GetGaiaId()}});
#endif

  // Simulate cold startup with refresh tokens not yet loaded and periodic
  // refresh due immediately, so the service defers fetching until
  // `OnRefreshTokensLoaded()`.
  identity_test_env_.ResetToAccountsNotYetLoadedFromDiskState();
  prefs_.SetTime(prefs::kAccountPreviewDataLastUpdatePref,
                 base::Time::Now() -
                     switches::kAccountPreviewDataPeriodicRefreshTiming.Get() -
                     base::Hours(1));
  auto helper = std::make_unique<TestWaitForNetworkCallbackHelper>();
  network_delay_helper_ = helper.get();
  service_ = std::make_unique<AccountPreviewDataServiceImpl>(
      identity_test_env_.signin_client(), identity_test_env_.identity_manager(),
      &sync_service_, &local_state_, &prefs_,
      test_url_loader_factory_.GetSafeWeakWrapper(), std::move(helper),
      version_info::Channel::UNKNOWN, &profile_metrics_service_);

  base::test::TestFuture<std::optional<AccountPreviewPreference>> future;
  service_->GetPreferredAccountForSwitchingWhenReady(future.GetCallback(),
                                                     base::Seconds(5));
  EXPECT_FALSE(future.IsReady());

  identity_test_env_.ReloadAccountsFromDisk();
  SimulateSuccessfulFetch(&test_url_loader_factory_);
  SimulateSuccessfulFetch(
      &test_url_loader_factory_, {.password_count = 50},
      {DevicePreview{
          .cache_guid = "other_device",
          .last_updated = base::Time::Now(),
          .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
          .form_factor =
              sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE}});
  ASSERT_TRUE(future.Wait());
  EXPECT_THAT(future.Take(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, secondary.GetGaiaId())));
  EXPECT_THAT(service_->GetPreferredAccountForSwitching(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, secondary.GetGaiaId())));
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSwitchingWhenReadyTimeoutsAndMultipleRequests) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  network_delay_helper_->SetNetworkCallsDelayed(true);
  AccountInfo primary = MakeRegularPrimaryAccountAvailable(
      "primary@gmail.com", ConsentLevel::kSignin);
  AccountInfo secondary = MakeRegularAccountAvailable("secondary@gmail.com");
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  identity_test_env_.SetCookieAccounts(
      {{std::string(primary.GetEmail()), primary.GetGaiaId()},
       {std::string(secondary.GetEmail()), secondary.GetGaiaId()}});
#endif

  // Non-positive timeout resolves asynchronously with nullopt while in flight.
  base::test::TestFuture<std::optional<AccountPreviewPreference>> zero_future;
  service_->GetPreferredAccountForSwitchingWhenReady(zero_future.GetCallback(),
                                                     base::TimeDelta());
  EXPECT_FALSE(zero_future.IsReady());
  EXPECT_EQ(zero_future.Take(), std::nullopt);

  base::test::TestFuture<std::optional<AccountPreviewPreference>> short_future;
  base::test::TestFuture<std::optional<AccountPreviewPreference>> long_future;
  service_->GetPreferredAccountForSwitchingWhenReady(short_future.GetCallback(),
                                                     base::Seconds(2));
  service_->GetPreferredAccountForSwitchingWhenReady(long_future.GetCallback(),
                                                     base::Seconds(10));
  EXPECT_FALSE(short_future.IsReady());
  EXPECT_FALSE(long_future.IsReady());

  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_TRUE(short_future.IsReady());
  EXPECT_EQ(short_future.Take(), std::nullopt);
  EXPECT_FALSE(long_future.IsReady());

  // Completing the fetch resolves the remaining request and persists the
  // computed switching preference.
  network_delay_helper_->SetNetworkCallsDelayed(false);
  SimulateSuccessfulFetch(&test_url_loader_factory_);
  SimulateSuccessfulFetch(
      &test_url_loader_factory_, {.password_count = 50},
      {DevicePreview{
          .cache_guid = "other_device",
          .last_updated = base::Time::Now(),
          .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
          .form_factor =
              sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE}});
  ASSERT_TRUE(long_future.Wait());
  EXPECT_THAT(long_future.Take(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, secondary.GetGaiaId())));
  EXPECT_THAT(service_->GetPreferredAccountForSwitching(),
              testing::Optional(testing::Field(
                  &AccountPreviewPreference::gaia_id, secondary.GetGaiaId())));
}

TEST_F(AccountPreviewDataServiceTest,
       GetPreferredAccountForSwitchingWhenReadyDisabledOrDisallowed) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  network_delay_helper_->SetNetworkCallsDelayed(true);
  MakeRegularPrimaryAccountAvailable("primary@gmail.com",
                                     ConsentLevel::kSignin);
  MakeRegularAccountAvailable("secondary@gmail.com");

  // Feature disabled resolves asynchronously with nullopt even while fetching.
  {
    base::test::ScopedFeatureList disabled_feature;
    disabled_feature.InitAndDisableFeature(
        switches::kEnableAccountPreviewSwitchingAccount);
    base::test::TestFuture<std::optional<AccountPreviewPreference>> future;
    service_->GetPreferredAccountForSwitchingWhenReady(future.GetCallback(),
                                                       base::Seconds(5));
    EXPECT_FALSE(future.IsReady());
    EXPECT_EQ(future.Take(), std::nullopt);
  }

  // Disallowing sign-in cancels pending requests with nullopt.
  base::test::TestFuture<std::optional<AccountPreviewPreference>>
      pending_future;
  service_->GetPreferredAccountForSwitchingWhenReady(
      pending_future.GetCallback(), base::Seconds(5));
  EXPECT_FALSE(pending_future.IsReady());

  prefs_.SetBoolean(prefs::kSigninAllowed, false);
  EXPECT_FALSE(pending_future.IsReady());
  EXPECT_EQ(pending_future.Take(), std::nullopt);
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
TEST_F(AccountPreviewDataServiceTest,
       SwitchingAndBestCrossDeviceFlagsAreIndependent) {
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  const DevicePreview other_device{
      .cache_guid = "other_device",
      .last_updated = base::Time::Now(),
      .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
      .form_factor =
          sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE};

  // Alignment flag only: enables best cross-device account, not strict
  // switching.
  AccountInfo primary;
  AccountInfo secondary;
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        /*enabled_features=*/{switches::kMeasureGoogleWebAccountAlignment},
        /*disabled_features=*/{
            switches::kEnableAccountPreviewSwitchingAccount});

    network_delay_helper_->SetNetworkCallsDelayed(true);
    primary = MakeRegularPrimaryAccountAvailable("primary@gmail.com",
                                                 ConsentLevel::kSignin);
    secondary = MakeRegularAccountAvailable("secondary@gmail.com");
    MaybeSetCookieAccounts({primary, secondary});

    base::test::TestFuture<std::optional<AccountPreviewPreference>>
        strict_future;
    base::test::TestFuture<std::optional<GaiaId>> cross_device_future;
    service_->GetPreferredAccountForSwitchingWhenReady(
        strict_future.GetCallback(), base::Seconds(10));
    service_->GetBestCrossDeviceAccountWhenReady(
        cross_device_future.GetCallback(), base::Seconds(10));
    EXPECT_FALSE(strict_future.IsReady());
    EXPECT_EQ(strict_future.Take(), std::nullopt);
    EXPECT_FALSE(cross_device_future.IsReady());

    network_delay_helper_->SetNetworkCallsDelayed(false);
    SimulateSuccessfulFetch(&test_url_loader_factory_);
    SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 50},
                            {other_device});

    ASSERT_TRUE(cross_device_future.Wait());
    EXPECT_EQ(cross_device_future.Take(), secondary.GetGaiaId());
    EXPECT_EQ(service_->GetPreferredAccountForSwitching(), std::nullopt);
    EXPECT_TRUE(
        prefs_.GetDict(prefs::kAccountPreviewSwitchingPreference).empty());
    EXPECT_EQ(prefs_.GetString(prefs::kAccountPreviewBestCrossDeviceAccount),
              secondary.GetGaiaId().ToString());
  }

  // Clear stored prefs and cached data before testing the reverse flag state.
  prefs_.SetBoolean(prefs::kSigninAllowed, false);
  prefs_.SetBoolean(prefs::kSigninAllowed, true);

  // Strict switching flag only: enables strict switching, not best cross-device
  // account.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        /*enabled_features=*/{switches::kEnableAccountPreviewSwitchingAccount},
        /*disabled_features=*/{switches::kMeasureGoogleWebAccountAlignment});

    network_delay_helper_->SetNetworkCallsDelayed(true);
    AccountInfo third = MakeRegularAccountAvailable("third@gmail.com");
    MaybeSetCookieAccounts({primary, secondary, third});

    base::test::TestFuture<std::optional<AccountPreviewPreference>>
        strict_future;
    base::test::TestFuture<std::optional<GaiaId>> cross_device_future;
    service_->GetPreferredAccountForSwitchingWhenReady(
        strict_future.GetCallback(), base::Seconds(10));
    service_->GetBestCrossDeviceAccountWhenReady(
        cross_device_future.GetCallback(), base::Seconds(10));
    EXPECT_FALSE(cross_device_future.IsReady());
    EXPECT_EQ(cross_device_future.Take(), std::nullopt);
    EXPECT_FALSE(strict_future.IsReady());

    network_delay_helper_->SetNetworkCallsDelayed(false);
    SimulateSuccessfulFetch(&test_url_loader_factory_);
    SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 50},
                            {other_device});
    SimulateSuccessfulFetch(&test_url_loader_factory_);

    ASSERT_TRUE(strict_future.Wait());
    EXPECT_THAT(strict_future.Take(), testing::Optional(testing::Field(
                                          &AccountPreviewPreference::gaia_id,
                                          secondary.GetGaiaId())));
    EXPECT_TRUE(
        prefs_.GetString(prefs::kAccountPreviewBestCrossDeviceAccount).empty());
  }
}

TEST_F(AccountPreviewDataServiceTest,
       GetBestCrossDeviceAccountWhenReadyPersistedSeparatelyFromStrict) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      switches::kMeasureGoogleWebAccountAlignment);
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  auto get_best_cross_device = [&]() {
    base::test::TestFuture<std::optional<GaiaId>> future;
    service_->GetBestCrossDeviceAccountWhenReady(future.GetCallback(),
                                                 base::Seconds(5));
    return future.Take();
  };

  AccountInfo secondary;
  {
    network_delay_helper_->SetNetworkCallsDelayed(true);
    AccountInfo primary = MakeRegularPrimaryAccountAvailable(
        "primary@gmail.com", ConsentLevel::kSignin);
    secondary = MakeRegularAccountAvailable("secondary@gmail.com");
    MaybeSetCookieAccounts({primary, secondary});

    // Non-positive timeout resolves asynchronously with nullopt while in
    // flight.
    base::test::TestFuture<std::optional<GaiaId>> zero_future;
    service_->GetBestCrossDeviceAccountWhenReady(zero_future.GetCallback(),
                                                 base::TimeDelta());
    EXPECT_FALSE(zero_future.IsReady());
    EXPECT_EQ(zero_future.Take(), std::nullopt);

    // Queue a short-timeout waiter alongside strict and long cross-device
    // waiters so we verify timeout handling and divergent resolution.
    base::test::TestFuture<std::optional<GaiaId>> short_future;
    base::test::TestFuture<std::optional<AccountPreviewPreference>>
        strict_future;
    base::test::TestFuture<std::optional<GaiaId>> cross_device_future;
    service_->GetBestCrossDeviceAccountWhenReady(short_future.GetCallback(),
                                                 base::Seconds(2));
    service_->GetPreferredAccountForSwitchingWhenReady(
        strict_future.GetCallback(), base::Seconds(10));
    service_->GetBestCrossDeviceAccountWhenReady(
        cross_device_future.GetCallback(), base::Seconds(10));
    EXPECT_FALSE(short_future.IsReady());
    EXPECT_FALSE(strict_future.IsReady());
    EXPECT_FALSE(cross_device_future.IsReady());

    task_environment_.FastForwardBy(base::Seconds(2));
    EXPECT_TRUE(short_future.IsReady());
    EXPECT_EQ(short_future.Take(), std::nullopt);
    EXPECT_FALSE(strict_future.IsReady());
    EXPECT_FALSE(cross_device_future.IsReady());

    // Primary score >= 6 (passwords >= median, bookmarks >= Q1) disqualifies
    // strict switching, while secondary has another Chrome device.
    network_delay_helper_->SetNetworkCallsDelayed(false);
    SimulateSuccessfulFetch(
        &test_url_loader_factory_,
        {.bookmark_count =
             static_cast<int>(switches::kBookmarksQ1Threshold.Get()),
         .password_count =
             static_cast<int>(switches::kPasswordsMedianThreshold.Get())});
    SimulateSuccessfulFetch(
        &test_url_loader_factory_, {.password_count = 1},
        {DevicePreview{
            .cache_guid = "other_device",
            .last_updated = base::Time::Now(),
            .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
            .form_factor =
                sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE}});

    ASSERT_TRUE(strict_future.Wait());
    ASSERT_TRUE(cross_device_future.Wait());
    EXPECT_EQ(strict_future.Take(), std::nullopt);
    EXPECT_EQ(cross_device_future.Take(), secondary.GetGaiaId());
  }

  EXPECT_EQ(service_->GetPreferredAccountForSwitching(), std::nullopt);
  EXPECT_EQ(get_best_cross_device(), secondary.GetGaiaId());

  // Persists across restart without re-fetching, while strict pref stays empty.
  RecreateService();
  EXPECT_EQ(service_->GetPreferredAccountForSwitching(), std::nullopt);
  EXPECT_EQ(get_best_cross_device(), secondary.GetGaiaId());

  // Removing an unrelated account matching a stale strict switching pref does
  // not clear a distinct best cross-device account.
  prefs_.SetTime(prefs::kAccountPreviewDataLast429TimePref, base::Time::Now());
  AccountInfo stale_strict = MakeRegularAccountAvailable("stale@gmail.com");
  base::DictValue stale_strict_dict;
  stale_strict_dict.Set("gaia_id", stale_strict.GetGaiaId().ToString());
  prefs_.SetDict(prefs::kAccountPreviewSwitchingPreference,
                 std::move(stale_strict_dict));
  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      stale_strict.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  EXPECT_EQ(service_->GetPreferredAccountForSwitching(), std::nullopt);
  EXPECT_EQ(get_best_cross_device(), secondary.GetGaiaId());

  // Clearing the primary account while rate-limited (no tokens removed and
  // recompute canceled) clears the stored cross-device account immediately.
  identity_test_env_.identity_manager()
      ->GetPrimaryAccountMutator()
      ->RemovePrimaryAccountButKeepTokens(
          signin_metrics::ProfileSignout::kTest);
  EXPECT_EQ(get_best_cross_device(), std::nullopt);

  // Disallowing sign-in cancels pending best cross-device requests.
  prefs_.ClearPref(prefs::kAccountPreviewDataLast429TimePref);
  network_delay_helper_->SetNetworkCallsDelayed(true);
  MakeRegularAccountAvailable("another@gmail.com");
  base::test::TestFuture<std::optional<GaiaId>> canceled_future;
  service_->GetBestCrossDeviceAccountWhenReady(canceled_future.GetCallback(),
                                               base::Seconds(5));
  EXPECT_FALSE(canceled_future.IsReady());
  prefs_.SetBoolean(prefs::kSigninAllowed, false);
  EXPECT_FALSE(canceled_future.IsReady());
  EXPECT_EQ(canceled_future.Take(), std::nullopt);
}

TEST_F(AccountPreviewDataServiceTest,
       GetBestCrossDeviceAccountRecomputedAndClearedOnAccountRemoved) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      switches::kMeasureGoogleWebAccountAlignment);
  signin::WaitForRefreshTokensLoaded(identity_test_env_.identity_manager());

  auto get_best_cross_device = [&]() {
    base::test::TestFuture<std::optional<GaiaId>> future;
    service_->GetBestCrossDeviceAccountWhenReady(future.GetCallback(),
                                                 base::Seconds(5));
    return future.Take();
  };

  AccountInfo best_secondary;
  AccountInfo fallback_secondary;
  {
    AllDataAvailableWaiter waiter(service_.get());
    AccountInfo primary = MakeRegularPrimaryAccountAvailable(
        "primary@gmail.com", ConsentLevel::kSignin);
    best_secondary = MakeRegularAccountAvailable("best@gmail.com");
    fallback_secondary = MakeRegularAccountAvailable("fallback@gmail.com");
    MaybeSetCookieAccounts({primary, best_secondary, fallback_secondary});
    const DevicePreview other_device{
        .cache_guid = "other_device",
        .last_updated = base::Time::Now(),
        .os_type = sync_pb::SyncEnums_OsType_OS_TYPE_ANDROID,
        .form_factor =
            sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_PHONE};
    SimulateSuccessfulFetch(
        &test_url_loader_factory_,
        {.bookmark_count =
             static_cast<int>(switches::kBookmarksQ1Threshold.Get()),
         .password_count =
             static_cast<int>(switches::kPasswordsMedianThreshold.Get())});
    SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 50},
                            {other_device});
    SimulateSuccessfulFetch(&test_url_loader_factory_, {.password_count = 1},
                            {other_device});
    waiter.Wait();
  }

  EXPECT_EQ(service_->GetPreferredAccountForSwitching(), std::nullopt);
  EXPECT_EQ(get_best_cross_device(), best_secondary.GetGaiaId());

  // Removing the stored cross-device account recomputes from remaining caches.
  identity_test_env_.RemoveRefreshTokenForAccount(
      best_secondary.GetAccountId());
  EXPECT_EQ(get_best_cross_device(), fallback_secondary.GetGaiaId());

  // Removing the remaining cross-device account clears the stored pref.
  identity_test_env_.RemoveRefreshTokenForAccount(
      fallback_secondary.GetAccountId());
  EXPECT_EQ(get_best_cross_device(), std::nullopt);
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

}  // namespace signin
