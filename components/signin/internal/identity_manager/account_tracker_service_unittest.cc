// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/internal/identity_manager/account_tracker_service.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/stringprintf.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/values_test_util.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/image_fetcher/core/fake_image_decoder.h"
#include "components/image_fetcher/core/image_data_fetcher.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/internal/identity_manager/account_capabilities_constants.h"
#include "components/signin/internal/identity_manager/account_capabilities_fetcher.h"
#include "components/signin/internal/identity_manager/account_capabilities_fetcher_gaia.h"
#include "components/signin/internal/identity_manager/account_fetcher_service.h"
#include "components/signin/internal/identity_manager/account_info_util.h"
#include "components/signin/internal/identity_manager/fake_account_fetcher_factory.h"
#include "components/signin/internal/identity_manager/fake_profile_oauth2_token_service.h"
#include "components/signin/public/base/avatar_icon_util.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/base/test_signin_client.h"
#include "components/signin/public/identity_manager/account_capabilities.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/signin_constants.h"
#include "components/signin/public/identity_manager/tribool.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/gaia_oauth_client.h"
#include "google_apis/gaia/gaia_urls.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/http/http_status_code.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "components/signin/public/identity_manager/identity_test_utils.h"
#endif

#if BUILDFLAG(IS_IOS)
#include "components/signin/internal/identity_manager/fake_profile_oauth2_token_service_delegate.h"
#endif

using signin::constants::kNoHostedDomainFound;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

namespace {

using TokenResponseBuilder = OAuth2AccessTokenConsumer::TokenResponse::Builder;

// Simple wrapper around a static string; used to avoid implicit conversion
// of the account key to an std::string (which is the type used for account
// identifier). This is a POD type so it can be used for static storage const
// variables. It must not implicitly convert to std::string.
struct AccountKey {
  const char* value;
};

const AccountKey kAccountKeyAlpha = {"alpha"};
const AccountKey kAccountKeyBeta = {"beta"};
const AccountKey kAccountKeyGamma = {"gamma"};
const AccountKey kAccountKeyChild = {"child"};
const AccountKey kAccountKeyEdu = {"EDU"};
const AccountKey kAccountKeyIncomplete = {"incomplete"};
const AccountKey kAccountKeyFooBar = {"foobar"};
const AccountKey kAccountKeyFooDotBar = {"foo.bar"};

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_IOS)
const AccountKey kAccountKeyAdvancedProtection = {"advanced_protection"};
#endif

const char kTokenInfoResponseFormat[] =
    "{                        \
      \"id\": \"%s\",         \
      \"email\": \"%s\",      \
      \"hd\": \"\",           \
      \"name\": \"%s\",       \
      \"given_name\": \"%s\", \
      \"locale\": \"%s\",     \
      \"picture\": \"%s\"     \
    }";

const char kTokenInfoIncompleteResponseFormat[] =
    "{                        \
      \"id\": \"%s\",         \
      \"email\": \"%s\",      \
      \"hd\": \"\",           \
    }";

enum TrackingEventType {
  UPDATED,
  REMOVED,
};

std::string AccountKeyToEmail(AccountKey account_key) {
  return base::StringPrintf("%s@gmail.com", account_key.value);
}

GaiaId AccountKeyToGaiaId(AccountKey account_key) {
  return GaiaId(base::StringPrintf("gaia-%s", account_key.value));
}

std::string AccountKeyToFullName(AccountKey account_key) {
  return base::StringPrintf("full-name-%s", account_key.value);
}

std::string AccountKeyToGivenName(AccountKey account_key) {
  return base::StringPrintf("given-name-%s", account_key.value);
}

std::string AccountKeyToLocale(AccountKey account_key) {
  return base::StringPrintf("locale-%s", account_key.value);
}

std::string AccountKeyToPictureURL(AccountKey account_key) {
  return base::StringPrintf(
      "https://example.com/-%s"
      "/AAAAAAAAAAI/AAAAAAAAACQ/Efg/photo.jpg",
      account_key.value);
}

GURL AccountKeyToPictureURLWithSize(AccountKey account_key) {
  return signin::GetAvatarImageURLWithOptions(
      GURL(AccountKeyToPictureURL(account_key)), signin::kAccountInfoImageSize,
      true /* no_silhouette */);
}

bool AccountKeyToAccountCapability(AccountKey account_key) {
  // Returns true for kAccountKeyAlpha, and false for all other keys.
  return account_key.value == kAccountKeyAlpha.value;
}

class TrackingEvent {
 public:
  TrackingEvent(TrackingEventType type,
                const CoreAccountId& account_id,
                const GaiaId& gaia_id,
                const std::string& email)
      : type_(type),
        account_id_(account_id),
        gaia_id_(gaia_id),
        email_(email) {}

  bool operator==(const TrackingEvent& event) const = default;

  std::string ToString() const {
    const char* typestr = "INVALID";
    switch (type_) {
      case UPDATED:
        typestr = "UPD";
        break;
      case REMOVED:
        typestr = "REM";
        break;
    }
    return base::StringPrintf(
        "{ type: %s, account_id: %s, gaia: %s, email: %s }", typestr,
        account_id_.ToString().c_str(), gaia_id_.ToString().c_str(),
        email_.c_str());
  }

  TrackingEventType type_;
  CoreAccountId account_id_;
  GaiaId gaia_id_;
  std::string email_;
};

std::string Str(const std::vector<TrackingEvent>& events) {
  std::string str = "[";
  bool needs_comma = false;
  for (const TrackingEvent& event : events) {
    if (needs_comma) {
      str += ",\n ";
    }
    needs_comma = true;
    str += event.ToString();
  }
  str += "]";
  return str;
}

bool HasAccountInPrefs(const PrefService& prefs,
                       const CoreAccountId& account_id) {
  for (const base::Value& value : prefs.GetList(prefs::kAccountInfo)) {
    const base::DictValue* dict = value.GetIfDict();
    if (!dict) {
      continue;
    }
    const std::string* account_key = dict->FindString(signin::kAccountIdKey);
    if (account_key && *account_key == account_id.ToString()) {
      return true;
    }
  }
  return false;
}

}  // namespace

class AccountTrackerServiceTest : public testing::Test {
 public:
  AccountTrackerServiceTest()
      : signin_client_(&pref_service_),
        fake_oauth2_token_service_(&pref_service_) {
#if BUILDFLAG(IS_ANDROID)
    // Mock AccountManagerFacade in java code for tests that require its
    // initialization.
    signin::SetUpFakeAccountManagerFacade();
#endif

    AccountTrackerService::RegisterPrefs(pref_service_.registry());
    AccountFetcherService::RegisterPrefs(pref_service_.registry());
    ProfileOAuth2TokenService::RegisterProfilePrefs(pref_service_.registry());
  }

  ~AccountTrackerServiceTest() override = default;

  void SetUp() override {
    testing::Test::SetUp();
    CreateAccountTracker(base::FilePath(), /*network_enabled=*/true);
    fake_oauth2_token_service_.LoadCredentials(CoreAccountId());
  }

  void TearDown() override {
    DeleteAccountTracker();
    testing::Test::TearDown();
  }

  void ResetAccountTracker() {
    DeleteAccountTracker();
    CreateAccountTracker(base::FilePath(), /*network_enabled=*/true);
  }

  void ResetAccountTrackerNetworkDisabled() {
    DeleteAccountTracker();
    CreateAccountTracker(base::FilePath(), /*network_enabled=*/false);
  }

  void ResetAccountTrackerWithPersistence(base::FilePath path) {
    DeleteAccountTracker();
    CreateAccountTracker(std::move(path), /*network_enabled=*/true);
  }

  void SimulateTokenAvailable(AccountKey account_key) {
    fake_oauth2_token_service_.UpdateCredentials(
        AccountKeyToAccountId(account_key),
        base::StringPrintf("fake-refresh-token-%s", account_key.value));
  }

  void SimulateTokenRevoked(AccountKey account_key) {
    fake_oauth2_token_service_.RevokeCredentials(
        AccountKeyToAccountId(account_key));
  }

  // Helpers to fake access token and user info fetching
  CoreAccountId AccountKeyToAccountId(AccountKey account_key) {
    return CoreAccountId::FromGaiaId(AccountKeyToGaiaId(account_key));
  }

  void CheckAccountDetails(AccountKey account_key, const AccountInfo& info) {
    EXPECT_EQ(info.GetAccountId(), AccountKeyToAccountId(account_key));
    EXPECT_EQ(info.GetGaiaId(), AccountKeyToGaiaId(account_key));
    EXPECT_EQ(info.GetEmail(), AccountKeyToEmail(account_key));
    EXPECT_EQ(info.GetHostedDomain(), std::string());
    EXPECT_EQ(info.GetFullName(), AccountKeyToFullName(account_key));
    EXPECT_EQ(info.GetGivenName(), AccountKeyToGivenName(account_key));
    EXPECT_EQ(info.GetLocale(), AccountKeyToLocale(account_key));
  }

  void CheckAccountCapabilities(AccountKey account_key,
                                const AccountInfo& info) {
    AccountCapabilities expected_capabilities;
    AccountCapabilitiesTestMutator mutator(&expected_capabilities);
    mutator.SetAllSupportedCapabilities(
        AccountKeyToAccountCapability(account_key));
    EXPECT_EQ(info.GetAccountCapabilities(), expected_capabilities);
  }

  testing::AssertionResult CheckAccountTrackerEvents(
      const std::vector<TrackingEvent>& events) {
    std::string maybe_newline;
    if ((events.size() + account_tracker_events_.size()) > 2) {
      maybe_newline = "\n";
    }

    testing::AssertionResult result(
        (account_tracker_events_ == events)
            ? testing::AssertionSuccess()
            : (testing::AssertionFailure()
               << "Expected " << maybe_newline << Str(events) << ", "
               << maybe_newline << "Got " << maybe_newline
               << Str(account_tracker_events_)));

    account_tracker_events_.clear();
    return result;
  }

  void ClearAccountTrackerEvents() {
    account_tracker_events_.clear();
    last_updated_account_.reset();
  }

  const std::optional<AccountInfo>& last_updated_account() const {
    return last_updated_account_;
  }

  void SeedAccountWithAvatarImage(AccountKey account_key) {
    account_tracker()->SeedAccountInfo(
        AccountInfo::Builder(AccountKeyToGaiaId(account_key),
                             AccountKeyToEmail(account_key))
            .SetAccountId(AccountKeyToAccountId(account_key))
            .SetLastDownloadedAvatarUrlWithSize(
                AccountKeyToPictureURLWithSize(account_key).spec())
            .SetAvatarImage(gfx::test::CreateImage(/*size=*/24))
            .Build());
  }

  void TestRemoveAccountDuringUpdate(AccountKey account_key,
                                     base::OnceClosure update_account) {
    const CoreAccountId account_id = AccountKeyToAccountId(account_key);
    ClearAccountTrackerEvents();
    on_account_updated_action_ =
        base::BindRepeating(&AccountTrackerServiceTest::VerifyAndRemoveAccount,
                            base::Unretained(this), account_id);

    std::move(update_account).Run();
    on_account_updated_action_.Reset();

    EXPECT_THAT(account_tracker()->GetAccounts(), IsEmpty());
    EXPECT_THAT(prefs()->GetList(prefs::kAccountInfo), IsEmpty());
    EXPECT_TRUE(CheckAccountTrackerEvents({
        TrackingEvent(UPDATED, account_id, AccountKeyToGaiaId(account_key),
                      AccountKeyToEmail(account_key)),
        TrackingEvent(REMOVED, account_id, AccountKeyToGaiaId(account_key),
                      AccountKeyToEmail(account_key)),
    }));
  }

  void OnAccountUpdated(const AccountInfo& ids) {
    last_updated_account_ = ids;
    account_tracker_events_.emplace_back(UPDATED, ids.GetAccountId(),
                                         ids.GetGaiaId(),
                                         std::string(ids.GetEmail()));
    if (on_account_updated_action_) {
      on_account_updated_action_.Run(ids);
    }
  }

  void OnAccountRemoved(const AccountInfo& ids) {
    account_tracker_events_.emplace_back(REMOVED, ids.GetAccountId(),
                                         ids.GetGaiaId(),
                                         std::string(ids.GetEmail()));
  }

  // Helpers to fake access token and user info fetching
  void IssueAccessToken(AccountKey account_key) {
    fake_oauth2_token_service_.IssueAllTokensForAccount(
        AccountKeyToAccountId(account_key),
        TokenResponseBuilder()
            .WithAccessToken(
                base::StringPrintf("access_token-%s", account_key.value))
            .WithExpirationTime(base::Time::Max())
            .build());
  }
  void SimulateIssueAccessTokenPersistentError(AccountKey account_key) {
    fake_oauth2_token_service_.IssueErrorForAllPendingRequestsForAccount(
        AccountKeyToAccountId(account_key),
        GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
            GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN));
  }

  std::string GenerateValidTokenInfoResponse(AccountKey account_key) {
    return GenerateValidTokenInfoResponse(account_key,
                                          AccountKeyToPictureURL(account_key));
  }

  std::string GenerateValidTokenInfoResponse(AccountKey account_key,
                                             const std::string& picture_url) {
    return base::StringPrintf(
        kTokenInfoResponseFormat,
        AccountKeyToGaiaId(account_key).ToString().c_str(),
        AccountKeyToEmail(account_key).c_str(),
        AccountKeyToFullName(account_key).c_str(),
        AccountKeyToGivenName(account_key).c_str(),
        AccountKeyToLocale(account_key).c_str(), picture_url.c_str());
  }

  std::string GenerateIncompleteTokenInfoResponse(AccountKey account_key) {
    return base::StringPrintf(
        kTokenInfoIncompleteResponseFormat,
        AccountKeyToGaiaId(account_key).ToString().c_str(),
        AccountKeyToEmail(account_key).c_str());
  }

  void ReturnAccountInfoFetchSuccess(AccountKey account_key);
  void ReturnAccountInfoFetchSuccessIncomplete(AccountKey account_key);
  void ReturnAccountInfoFetchFailure(AccountKey account_key);
  void ReturnAccountImageFetchSuccess(AccountKey account_key);
  void ReturnAccountImageFetchFailure(AccountKey account_key);
  void ReturnAccountCapabilitiesFetchSuccess(AccountKey account_key);
  void UpdateAccountCapabilities(AccountKey account_key,
                                 const AccountCapabilities& capabilities);
  void CompleteAccountCapabilitiesFetchWithoutCapabilities(
      AccountKey account_key);
  void SimulateParentalSupervisionCheckComplete(
      AccountKey account_key,
      bool is_subject_to_parental_controls);
#if !BUILDFLAG(IS_CHROMEOS)
  void TestAccountCapabilitiesSubjectToParentalSupervision(
      bool capability_value,
      signin::Tribool expected_is_child_account);
#endif
  void ReturnAccountCapabilitiesFetchFailure(AccountKey account_key);

  AccountFetcherService* account_fetcher() { return account_fetcher_.get(); }
  AccountTrackerService* account_tracker() { return account_tracker_.get(); }
  FakeProfileOAuth2TokenService* token_service() {
    return &fake_oauth2_token_service_;
  }
  SigninClient* signin_client() { return &signin_client_; }
  PrefService* prefs() { return &pref_service_; }

  network::TestURLLoaderFactory* GetTestURLLoaderFactory() {
    return signin_client_.GetTestURLLoaderFactory();
  }

  void SaveToPrefs(const AccountInfo& account) {
    account_tracker()->SaveToPrefs(account);
  }

  base::FilePath GetImagePathFor(const CoreAccountId& account_id) {
    return account_tracker()->GetImagePathFor(account_id.ToString());
  }

 protected:
  void ReturnFetchResults(const GURL& url,
                          net::HttpStatusCode response_code,
                          const std::string& response_string);

  base::test::TaskEnvironment task_environment_;

 private:
  void CreateAccountTracker(base::FilePath path, bool network_enabled) {
    DCHECK(!account_tracker_);
    DCHECK(!account_fetcher_);

#if BUILDFLAG(IS_CHROMEOS)
    pref_service_.SetInteger(prefs::kAccountIdMigrationState,
                             AccountTrackerService::MIGRATION_NOT_STARTED);
#endif

    account_tracker_ = std::make_unique<AccountTrackerService>(&pref_service_,
                                                               std::move(path));
    account_tracker_->SetOnAccountUpdatedCallback(base::BindRepeating(
        &AccountTrackerServiceTest::OnAccountUpdated, base::Unretained(this)));
    account_tracker_->SetOnAccountRemovedCallback(base::BindRepeating(
        &AccountTrackerServiceTest::OnAccountRemoved, base::Unretained(this)));
    account_fetcher_ = std::make_unique<AccountFetcherService>();
    auto account_fetcher_factory = std::make_unique<FakeAccountFetcherFactory>(
        *token_service(), *signin_client());
    fake_account_fetcher_factory_ = account_fetcher_factory.get();
    account_fetcher_->Initialize(
        signin_client(), token_service(), account_tracker_.get(),
        std::make_unique<image_fetcher::FakeImageDecoder>(),
        std::move(account_fetcher_factory));
    if (network_enabled) {
      account_fetcher_->EnableNetworkFetchesForTest();
    }
  }

  void DeleteAccountTracker() {
    fake_account_fetcher_factory_ = nullptr;
    account_fetcher_.reset();
    account_tracker_.reset();
    // Allow residual |account_tracker_| posted tasks to run.
    task_environment_.RunUntilIdle();
  }

  void VerifyAndRemoveAccount(const CoreAccountId& expected_account_id,
                              const AccountInfo& info) {
    EXPECT_EQ(info.GetAccountId(), expected_account_id);
    // Updated account state must be persisted to prefs before observers are
    // notified.
    EXPECT_TRUE(HasAccountInPrefs(*prefs(), expected_account_id));

    if (token_service()->RefreshTokenIsAvailable(info.GetAccountId())) {
      token_service()->RevokeCredentials(info.GetAccountId());
    } else {
      account_tracker()->RemoveAccount(info.GetAccountId());
    }

    // `info` must remain valid after removing the entry from
    // `AccountTrackerService`.
    EXPECT_EQ(info.GetAccountId(), expected_account_id);
    EXPECT_FALSE(info.GetGaiaId().empty());
  }

  TestingPrefServiceSimple pref_service_;
  TestSigninClient signin_client_;
  FakeProfileOAuth2TokenService fake_oauth2_token_service_;
  std::unique_ptr<AccountFetcherService> account_fetcher_;
  std::unique_ptr<AccountTrackerService> account_tracker_;
  raw_ptr<FakeAccountFetcherFactory> fake_account_fetcher_factory_;
  std::vector<TrackingEvent> account_tracker_events_;
  std::optional<AccountInfo> last_updated_account_;
  base::RepeatingCallback<void(const AccountInfo&)> on_account_updated_action_;
};

void AccountTrackerServiceTest::ReturnFetchResults(
    const GURL& url,
    net::HttpStatusCode response_code,
    const std::string& response_string) {
  EXPECT_TRUE(GetTestURLLoaderFactory()->IsPending(url.spec()));

  // It's possible for multiple requests to be pending. Respond to all of them.
  while (GetTestURLLoaderFactory()->IsPending(url.spec())) {
    GetTestURLLoaderFactory()->SimulateResponseForPendingRequest(
        url, network::URLLoaderCompletionStatus(net::OK),
        network::CreateURLResponseHead(response_code), response_string,
        network::TestURLLoaderFactory::kMostRecentMatch);
  }
}

void AccountTrackerServiceTest::ReturnAccountInfoFetchSuccess(
    AccountKey account_key) {
  IssueAccessToken(account_key);
  ReturnFetchResults(GaiaUrls::GetInstance()->oauth_user_info_url(),
                     net::HTTP_OK, GenerateValidTokenInfoResponse(account_key));
}

void AccountTrackerServiceTest::ReturnAccountInfoFetchSuccessIncomplete(
    AccountKey account_key) {
  IssueAccessToken(account_key);
  ReturnFetchResults(GaiaUrls::GetInstance()->oauth_user_info_url(),
                     net::HTTP_OK,
                     GenerateIncompleteTokenInfoResponse(account_key));
}

void AccountTrackerServiceTest::ReturnAccountInfoFetchFailure(
    AccountKey account_key) {
  IssueAccessToken(account_key);
  ReturnFetchResults(GaiaUrls::GetInstance()->oauth_user_info_url(),
                     net::HTTP_BAD_REQUEST, std::string());
}

void AccountTrackerServiceTest::ReturnAccountImageFetchSuccess(
    AccountKey account_key) {
  ReturnFetchResults(AccountKeyToPictureURLWithSize(account_key), net::HTTP_OK,
                     "image data");
}

void AccountTrackerServiceTest::ReturnAccountImageFetchFailure(
    AccountKey account_key) {
  ReturnFetchResults(AccountKeyToPictureURLWithSize(account_key),
                     net::HTTP_BAD_REQUEST, "image data");
}

void AccountTrackerServiceTest::ReturnAccountCapabilitiesFetchSuccess(
    AccountKey account_key) {
  IssueAccessToken(account_key);
  AccountCapabilities capabilities;
  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.SetAllSupportedCapabilities(
      AccountKeyToAccountCapability(account_key));
  fake_account_fetcher_factory_->CompleteAccountCapabilitiesFetch(
      AccountKeyToAccountId(account_key), capabilities);
}

void AccountTrackerServiceTest::UpdateAccountCapabilities(
    AccountKey account_key,
    const AccountCapabilities& capabilities) {
  IssueAccessToken(account_key);
  fake_account_fetcher_factory_->UpdateAccountCapabilities(
      AccountKeyToAccountId(account_key), capabilities);
}

void AccountTrackerServiceTest::
    CompleteAccountCapabilitiesFetchWithoutCapabilities(
        AccountKey account_key) {
  IssueAccessToken(account_key);
  fake_account_fetcher_factory_
      ->CompleteAccountCapabilitiesFetchWithoutCapabilities(
          AccountKeyToAccountId(account_key));
}

void AccountTrackerServiceTest::SimulateParentalSupervisionCheckComplete(
    AccountKey account_key,
    bool is_subject_to_parental_controls) {
  IssueAccessToken(account_key);
#if BUILDFLAG(IS_CHROMEOS)
  // ChromeOS does not use account capabilities to set child supervision state,
  // use the existing API to set the state directly for the test.
  account_tracker()->SetIsChildAccount(AccountKeyToAccountId(account_key),
                                       is_subject_to_parental_controls);
#else
  AccountCapabilities capabilities;
  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_is_subject_to_parental_controls(is_subject_to_parental_controls);
  fake_account_fetcher_factory_->CompleteAccountCapabilitiesFetch(
      AccountKeyToAccountId(account_key), capabilities);
#endif
}

#if !BUILDFLAG(IS_CHROMEOS)
void AccountTrackerServiceTest::
    TestAccountCapabilitiesSubjectToParentalSupervision(
        bool capability_value,
        signin::Tribool expected_is_child_account) {
  SimulateTokenAvailable(kAccountKeyChild);
  AccountInfo account_info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyChild));
  EXPECT_EQ(account_info.IsChildAccount(), signin::Tribool::kUnknown);

  // AccountUpdated notification requires account's gaia to be known.
  // Set account's user info first to receive an UPDATED event when capabilities
  // are fetched.
  ReturnAccountInfoFetchSuccess(kAccountKeyChild);
  ClearAccountTrackerEvents();

  SimulateParentalSupervisionCheckComplete(kAccountKeyChild, capability_value);

  account_info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyChild));

  EXPECT_EQ(account_info.IsChildAccount(), expected_is_child_account);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

void AccountTrackerServiceTest::ReturnAccountCapabilitiesFetchFailure(
    AccountKey account_key) {
  IssueAccessToken(account_key);
  fake_account_fetcher_factory_->CompleteAccountCapabilitiesFetch(
      AccountKeyToAccountId(account_key), std::nullopt);
}

TEST_F(AccountTrackerServiceTest, Basic) {}

TEST_F(AccountTrackerServiceTest, TokenAvailable) {
  SimulateTokenAvailable(kAccountKeyAlpha);
  EXPECT_FALSE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_FALSE(account_fetcher()->AreAllAccountCapabilitiesFetched());
  EXPECT_TRUE(CheckAccountTrackerEvents({}));
}

TEST_F(AccountTrackerServiceTest, TokenAvailable_Revoked) {
  SimulateTokenAvailable(kAccountKeyAlpha);
  SimulateTokenRevoked(kAccountKeyAlpha);
  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_TRUE(account_fetcher()->AreAllAccountCapabilitiesFetched());
  EXPECT_TRUE(CheckAccountTrackerEvents({}));
}

TEST_F(AccountTrackerServiceTest, TokenAvailable_UserInfo_ImageSuccess) {
  base::HistogramTester histogram_tester;
  SimulateTokenAvailable(kAccountKeyAlpha);
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, AccountKeyToAccountId(kAccountKeyAlpha),
                    AccountKeyToGaiaId(kAccountKeyAlpha),
                    AccountKeyToEmail(kAccountKeyAlpha)),
  }));

  AccountInfo account_info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  EXPECT_FALSE(account_info.GetAvatarImage().has_value());
  EXPECT_FALSE(account_info.GetLastDownloadedAvatarUrlWithSize().has_value());
  ReturnAccountImageFetchSuccess(kAccountKeyAlpha);
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, AccountKeyToAccountId(kAccountKeyAlpha),
                    AccountKeyToGaiaId(kAccountKeyAlpha),
                    AccountKeyToEmail(kAccountKeyAlpha)),
  }));
  account_info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  EXPECT_TRUE(account_info.GetAvatarImage().has_value());
  EXPECT_EQ(account_info.GetLastDownloadedAvatarUrlWithSize(),
            AccountKeyToPictureURLWithSize(kAccountKeyAlpha));
  histogram_tester.ExpectTotalCount(
      "Signin.AccountFetcher.AccountUserInfoFetchTime", 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountFetcher.AccountInfoFetchSuccess", true, 1);
}

TEST_F(AccountTrackerServiceTest, ForceRefreshUserInfo_FetchesFreshInfo) {
  SimulateTokenAvailable(kAccountKeyAlpha);
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  ReturnAccountImageFetchSuccess(kAccountKeyAlpha);
  ReturnAccountCapabilitiesFetchSuccess(kAccountKeyAlpha);
  ASSERT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  ASSERT_TRUE(account_fetcher()->AreAllAccountCapabilitiesFetched());
  ASSERT_EQ(0, GetTestURLLoaderFactory()->NumPending());
  ClearAccountTrackerEvents();

  // The info is fresh, and is fetched again anyway. Capabilities are not
  // refetched.
  account_fetcher()->ForceRefreshUserInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  EXPECT_FALSE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_TRUE(account_fetcher()->AreAllAccountCapabilitiesFetched());
  // A second call while the fetch is in flight doesn't start another one.
  account_fetcher()->ForceRefreshUserInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  IssueAccessToken(kAccountKeyAlpha);
  EXPECT_EQ(1, GetTestURLLoaderFactory()->NumPending());

  // Nothing changed in the response, so no observer notification is sent and
  // the image isn't downloaded again.
  ReturnFetchResults(GaiaUrls::GetInstance()->oauth_user_info_url(),
                     net::HTTP_OK,
                     GenerateValidTokenInfoResponse(kAccountKeyAlpha));
  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_TRUE(account_fetcher()->AreAllAccountCapabilitiesFetched());
  EXPECT_EQ(0, GetTestURLLoaderFactory()->NumPending());
  EXPECT_TRUE(CheckAccountTrackerEvents({}));
  AccountInfo account_info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  EXPECT_TRUE(account_info.GetAvatarImage().has_value());
  EXPECT_EQ(account_info.GetLastDownloadedAvatarUrlWithSize(),
            AccountKeyToPictureURLWithSize(kAccountKeyAlpha));
}

TEST_F(AccountTrackerServiceTest, ForceRefreshUserInfo_DownloadsNewImage) {
  SimulateTokenAvailable(kAccountKeyAlpha);
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  ReturnAccountImageFetchSuccess(kAccountKeyAlpha);
  ReturnAccountCapabilitiesFetchSuccess(kAccountKeyAlpha);
  ASSERT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  ASSERT_TRUE(account_fetcher()->AreAllAccountCapabilitiesFetched());
  ClearAccountTrackerEvents();

  account_fetcher()->ForceRefreshUserInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  IssueAccessToken(kAccountKeyAlpha);
  // The user changed their picture: the user info has a new picture URL.
  static constexpr char kNewPictureUrl[] =
      "https://example.com/-alpha/new/photo.jpg";
  ReturnFetchResults(
      GaiaUrls::GetInstance()->oauth_user_info_url(), net::HTTP_OK,
      GenerateValidTokenInfoResponse(kAccountKeyAlpha, kNewPictureUrl));
  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_TRUE(account_fetcher()->AreAllAccountCapabilitiesFetched());
  ASSERT_EQ(1, GetTestURLLoaderFactory()->NumPending());

  // Another fetch returning the same URL while the image is still downloading
  // does not start a duplicate image fetch callback or observer notification
  // (checked by the two `UPDATED` events below: one for UserInfo, one for the
  // downloaded image).
  account_fetcher()->ForceRefreshUserInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  IssueAccessToken(kAccountKeyAlpha);
  ReturnFetchResults(
      GaiaUrls::GetInstance()->oauth_user_info_url(), net::HTTP_OK,
      GenerateValidTokenInfoResponse(kAccountKeyAlpha, kNewPictureUrl));
  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_EQ(1, GetTestURLLoaderFactory()->NumPending());

  // The new image is downloaded and replaces the old one.
  GURL new_picture_url_with_size = signin::GetAvatarImageURLWithOptions(
      GURL(kNewPictureUrl), signin::kAccountInfoImageSize,
      /*no_silhouette=*/true);
  ReturnFetchResults(new_picture_url_with_size, net::HTTP_OK, "new image data");
  AccountInfo account_info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  EXPECT_TRUE(account_info.GetAvatarImage().has_value());
  EXPECT_EQ(account_info.GetLastDownloadedAvatarUrlWithSize(),
            new_picture_url_with_size);
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, AccountKeyToAccountId(kAccountKeyAlpha),
                    AccountKeyToGaiaId(kAccountKeyAlpha),
                    AccountKeyToEmail(kAccountKeyAlpha)),
      TrackingEvent(UPDATED, AccountKeyToAccountId(kAccountKeyAlpha),
                    AccountKeyToGaiaId(kAccountKeyAlpha),
                    AccountKeyToEmail(kAccountKeyAlpha)),
  }));
}

TEST_F(AccountTrackerServiceTest,
       ForceRefreshUserInfo_IgnoresSupersededImageFetch) {
  SimulateTokenAvailable(kAccountKeyAlpha);
  // Complete the initial UserInfo fetch, leaving the initial image download
  // pending.
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  ASSERT_EQ(1, GetTestURLLoaderFactory()->NumPending());
  ClearAccountTrackerEvents();

  // A forced refresh returns a newer picture URL, superseding the in-flight
  // initial image download.
  static constexpr char kNewPictureUrl[] =
      "https://example.com/-alpha/superseded-by/photo.jpg";
  account_fetcher()->ForceRefreshUserInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  IssueAccessToken(kAccountKeyAlpha);
  ReturnFetchResults(
      GaiaUrls::GetInstance()->oauth_user_info_url(), net::HTTP_OK,
      GenerateValidTokenInfoResponse(kAccountKeyAlpha, kNewPictureUrl));
  ASSERT_EQ(2, GetTestURLLoaderFactory()->NumPending());

  // The newer image completes first, then the stale initial image arrives late
  // and must be ignored without overwriting the avatar or notifying observers.
  GURL new_url_with_size = signin::GetAvatarImageURLWithOptions(
      GURL(kNewPictureUrl), signin::kAccountInfoImageSize,
      /*no_silhouette=*/true);
  ReturnFetchResults(new_url_with_size, net::HTTP_OK, "new image");
  ClearAccountTrackerEvents();

  ReturnAccountImageFetchSuccess(kAccountKeyAlpha);
  EXPECT_EQ(account_tracker()
                ->GetAccountInfo(AccountKeyToAccountId(kAccountKeyAlpha))
                .GetLastDownloadedAvatarUrlWithSize(),
            new_url_with_size);
  EXPECT_TRUE(CheckAccountTrackerEvents({}));
}

TEST_F(AccountTrackerServiceTest,
       ForceRefreshUserInfo_NoOpBeforeNetworkEnabled) {
  ResetAccountTracker();
  SimulateTokenAvailable(kAccountKeyAlpha);
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  ReturnAccountImageFetchSuccess(kAccountKeyAlpha);
  ReturnAccountCapabilitiesFetchSuccess(kAccountKeyAlpha);

  ResetAccountTrackerNetworkDisabled();
  ASSERT_TRUE(account_fetcher()->IsAllUserInfoFetched());

  account_fetcher()->ForceRefreshUserInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_EQ(0, GetTestURLLoaderFactory()->NumPending());

  // Enabling network fetches does not replay forced refreshes requested before
  // initialization.
  account_fetcher()->EnableNetworkFetchesForTest();
  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_EQ(0, GetTestURLLoaderFactory()->NumPending());
}

TEST_F(AccountTrackerServiceTest, ForceRefreshUserInfo_NoOpWhenUntracked) {
  SimulateTokenAvailable(kAccountKeyAlpha);
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  ReturnAccountImageFetchSuccess(kAccountKeyAlpha);
  const CoreAccountId account_id = AccountKeyToAccountId(kAccountKeyAlpha);

  account_fetcher()->ForceRefreshUserInfo(CoreAccountId());
  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());

  // Stop tracking the account while its refresh token still exists (reproducing
  // crbug.com/40283608).
  account_tracker()->RemoveAccount(account_id);
  ASSERT_TRUE(account_tracker()->GetAccountInfo(account_id).IsEmpty());

  account_fetcher()->ForceRefreshUserInfo(account_id);
  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_EQ(0, GetTestURLLoaderFactory()->NumPending());
  EXPECT_TRUE(account_tracker()->GetAccountInfo(account_id).IsEmpty());
}

TEST_F(AccountTrackerServiceTest, TokenAvailable_UserInfo_ImageFailure) {
  base::HistogramTester histogram_tester;
  SimulateTokenAvailable(kAccountKeyAlpha);
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, AccountKeyToAccountId(kAccountKeyAlpha),
                    AccountKeyToGaiaId(kAccountKeyAlpha),
                    AccountKeyToEmail(kAccountKeyAlpha)),
  }));

  AccountInfo account_info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  EXPECT_FALSE(account_info.GetAvatarImage().has_value());
  EXPECT_FALSE(account_info.GetLastDownloadedAvatarUrlWithSize().has_value());
  ReturnAccountImageFetchFailure(kAccountKeyAlpha);
  account_info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  EXPECT_FALSE(account_info.GetAvatarImage().has_value());
  EXPECT_FALSE(account_info.GetLastDownloadedAvatarUrlWithSize().has_value());
  histogram_tester.ExpectTotalCount(
      "Signin.AccountFetcher.AccountUserInfoFetchTime", 1);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountFetcher.AccountInfoFetchSuccess", true, 1);
}

TEST_F(AccountTrackerServiceTest, TokenAvailable_UserInfo_Revoked) {
  SimulateTokenAvailable(kAccountKeyAlpha);
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, AccountKeyToAccountId(kAccountKeyAlpha),
                    AccountKeyToGaiaId(kAccountKeyAlpha),
                    AccountKeyToEmail(kAccountKeyAlpha)),
  }));
  SimulateTokenRevoked(kAccountKeyAlpha);
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(REMOVED, AccountKeyToAccountId(kAccountKeyAlpha),
                    AccountKeyToGaiaId(kAccountKeyAlpha),
                    AccountKeyToEmail(kAccountKeyAlpha)),
  }));
}

TEST_F(AccountTrackerServiceTest, TokenAvailable_UserInfoFailed) {
  base::HistogramTester histogram_tester;
  SimulateTokenAvailable(kAccountKeyAlpha);
  ReturnAccountInfoFetchFailure(kAccountKeyAlpha);
  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_TRUE(CheckAccountTrackerEvents({}));
  histogram_tester.ExpectTotalCount(
      "Signin.AccountFetcher.AccountUserInfoFetchTime", 0);
  histogram_tester.ExpectUniqueSample(
      "Signin.AccountFetcher.AccountInfoFetchSuccess", false, 1);
}

TEST_F(AccountTrackerServiceTest, TokenAvailable_AccountCapabilitiesSuccess) {
  SimulateTokenAvailable(kAccountKeyAlpha);
  EXPECT_FALSE(account_fetcher()->AreAllAccountCapabilitiesFetched());

  // AccountUpdated notification requires account's gaia to be known.
  // Set account's user info first to receive an UPDATED event when capabilities
  // are fetched.
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  ClearAccountTrackerEvents();

  ReturnAccountCapabilitiesFetchSuccess(kAccountKeyAlpha);
  EXPECT_TRUE(account_fetcher()->AreAllAccountCapabilitiesFetched());
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, AccountKeyToAccountId(kAccountKeyAlpha),
                    AccountKeyToGaiaId(kAccountKeyAlpha),
                    AccountKeyToEmail(kAccountKeyAlpha)),
  }));
  AccountInfo account_info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  CheckAccountCapabilities(kAccountKeyAlpha, account_info);
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(AccountTrackerServiceTest,
       TokenAvailable_AccountCapabilitiesSubjectToParentalSupervision) {
  TestAccountCapabilitiesSubjectToParentalSupervision(true,
                                                      signin::Tribool::kTrue);
}

TEST_F(AccountTrackerServiceTest,
       TokenAvailable_AccountCapabilitiesNotSubjectToParentalSupervision) {
  TestAccountCapabilitiesSubjectToParentalSupervision(false,
                                                      signin::Tribool::kFalse);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(AccountTrackerServiceTest, TokenAvailable_AccountCapabilitiesFailed) {
  SimulateTokenAvailable(kAccountKeyAlpha);
  EXPECT_FALSE(account_fetcher()->AreAllAccountCapabilitiesFetched());

  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  ClearAccountTrackerEvents();

  ReturnAccountCapabilitiesFetchFailure(kAccountKeyAlpha);
  EXPECT_TRUE(account_fetcher()->AreAllAccountCapabilitiesFetched());
  EXPECT_TRUE(CheckAccountTrackerEvents({}));
  AccountInfo account_info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  EXPECT_FALSE(account_info.GetAccountCapabilities().AreAllCapabilitiesKnown());
}

TEST_F(AccountTrackerServiceTest, TokenAvailable_AccountCapabilitiesCancelled) {
  SimulateTokenAvailable(kAccountKeyAlpha);
  EXPECT_FALSE(account_fetcher()->AreAllAccountCapabilitiesFetched());

  // Issue an access token first to not get the `kGetTokenFailure` error.
  IssueAccessToken(kAccountKeyAlpha);
  // Revoking a token will cancel an ongoing request.
  SimulateTokenRevoked(kAccountKeyAlpha);
  EXPECT_TRUE(account_fetcher()->AreAllAccountCapabilitiesFetched());
  EXPECT_TRUE(CheckAccountTrackerEvents({}));
  AccountInfo account_info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  EXPECT_FALSE(account_info.GetAccountCapabilities().AreAllCapabilitiesKnown());
}

TEST_F(AccountTrackerServiceTest,
       TokenAvailable_AccountCapabilitiesBeforeUserInfo) {
  SimulateTokenAvailable(kAccountKeyAlpha);
  EXPECT_FALSE(account_fetcher()->AreAllAccountCapabilitiesFetched());
  ReturnAccountCapabilitiesFetchSuccess(kAccountKeyAlpha);
  EXPECT_TRUE(account_fetcher()->AreAllAccountCapabilitiesFetched());
  AccountInfo account_info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  CheckAccountCapabilities(kAccountKeyAlpha, account_info);
}

TEST_F(AccountTrackerServiceTest,
       TokenAvailable_AccountCapabilitiesFetcherEnabled) {
  SimulateTokenAvailable(kAccountKeyAlpha);
  EXPECT_FALSE(account_fetcher()->AreAllAccountCapabilitiesFetched());

  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  ClearAccountTrackerEvents();

  ReturnAccountCapabilitiesFetchSuccess(kAccountKeyAlpha);
  EXPECT_TRUE(account_fetcher()->AreAllAccountCapabilitiesFetched());
}

TEST_F(AccountTrackerServiceTest,
       TokenAvailable_AccountCapabilitiesMultiPhase) {
  SimulateTokenAvailable(kAccountKeyAlpha);
  EXPECT_FALSE(account_fetcher()->AreAllAccountCapabilitiesFetched());

  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  ClearAccountTrackerEvents();

  // Phase 1: update capabilities but do not complete fetch.
  AccountCapabilities capabilities;
  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.set_can_fetch_family_member_info(true);

  UpdateAccountCapabilities(kAccountKeyAlpha, capabilities);

  // The capabilities should be updated in AccountTrackerService, but
  // AreAllAccountCapabilitiesFetched() should still be false because the
  // fetcher is not complete/destroyed.
  EXPECT_FALSE(account_fetcher()->AreAllAccountCapabilitiesFetched());
  AccountInfo account_info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  EXPECT_EQ(
      account_info.GetAccountCapabilities().can_fetch_family_member_info(),
      signin::Tribool::kTrue);

  // Phase 2: complete the fetch.
  CompleteAccountCapabilitiesFetchWithoutCapabilities(kAccountKeyAlpha);
  EXPECT_TRUE(account_fetcher()->AreAllAccountCapabilitiesFetched());
}

TEST_F(AccountTrackerServiceTest, TokenAvailableTwice_UserInfoOnce) {
  SimulateTokenAvailable(kAccountKeyAlpha);
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, AccountKeyToAccountId(kAccountKeyAlpha),
                    AccountKeyToGaiaId(kAccountKeyAlpha),
                    AccountKeyToEmail(kAccountKeyAlpha)),
  }));

  SimulateTokenAvailable(kAccountKeyAlpha);
  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_TRUE(CheckAccountTrackerEvents({}));
}

TEST_F(AccountTrackerServiceTest, TokenAlreadyExists) {
  SimulateTokenAvailable(kAccountKeyAlpha);

  EXPECT_FALSE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_TRUE(CheckAccountTrackerEvents({}));
}

TEST_F(AccountTrackerServiceTest, TwoTokenAvailable_TwoUserInfo) {
  SimulateTokenAvailable(kAccountKeyAlpha);
  SimulateTokenAvailable(kAccountKeyBeta);
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  ReturnAccountInfoFetchSuccess(kAccountKeyBeta);
  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, AccountKeyToAccountId(kAccountKeyAlpha),
                    AccountKeyToGaiaId(kAccountKeyAlpha),
                    AccountKeyToEmail(kAccountKeyAlpha)),
      TrackingEvent(UPDATED, AccountKeyToAccountId(kAccountKeyBeta),
                    AccountKeyToGaiaId(kAccountKeyBeta),
                    AccountKeyToEmail(kAccountKeyBeta)),
  }));
}

TEST_F(AccountTrackerServiceTest, TwoTokenAvailable_OneUserInfo) {
  SimulateTokenAvailable(kAccountKeyAlpha);
  SimulateTokenAvailable(kAccountKeyBeta);
  ReturnAccountInfoFetchSuccess(kAccountKeyBeta);
  EXPECT_FALSE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, AccountKeyToAccountId(kAccountKeyBeta),
                    AccountKeyToGaiaId(kAccountKeyBeta),
                    AccountKeyToEmail(kAccountKeyBeta)),
  }));
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, AccountKeyToAccountId(kAccountKeyAlpha),
                    AccountKeyToGaiaId(kAccountKeyAlpha),
                    AccountKeyToEmail(kAccountKeyAlpha)),
  }));
}

// Regression test for http://crbug.com/1135958
TEST_F(AccountTrackerServiceTest,
       AccountSeeded_TokenAvailable_UserInfoSuccess) {
  // Setup: Seed the account before simulating that the refresh token is
  // available.
  account_tracker()->SeedAccountInfo(AccountKeyToGaiaId(kAccountKeyAlpha),
                                     AccountKeyToEmail(kAccountKeyAlpha));

  // Account fetcher service should fetch user info for accounts that were
  // seeded.
  SimulateTokenAvailable(kAccountKeyAlpha);
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
}

// Regression test for http://crbug.com/1135958
TEST_F(AccountTrackerServiceTest, RefreshAccount_FetchImageSuccess) {
  CoreAccountId account_id = AccountKeyToAccountId(kAccountKeyAlpha);

  // Setup: User info fetched successfully, but missing the account image.
  SimulateTokenAvailable(kAccountKeyAlpha);
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  ReturnAccountImageFetchFailure(kAccountKeyAlpha);
  ASSERT_TRUE(account_tracker()->GetAccountInfo(account_id).IsValid());
  ASSERT_FALSE(account_tracker()
                   ->GetAccountInfo(account_id)
                   .GetAvatarImage()
                   .has_value());

  // Account fetcher should fetch the account image even when user info if
  // the account image was not fetched before.
  SimulateTokenAvailable(kAccountKeyAlpha);
  ReturnAccountImageFetchSuccess(kAccountKeyAlpha);
  AccountInfo account_info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  EXPECT_TRUE(account_info.GetAvatarImage().has_value());
  EXPECT_EQ(account_info.GetLastDownloadedAvatarUrlWithSize(),
            AccountKeyToPictureURLWithSize(kAccountKeyAlpha));
}

TEST_F(AccountTrackerServiceTest, GetAccounts) {
  SimulateTokenAvailable(kAccountKeyAlpha);
  SimulateTokenAvailable(kAccountKeyBeta);
  SimulateTokenAvailable(kAccountKeyGamma);
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  ReturnAccountInfoFetchSuccess(kAccountKeyBeta);
  ReturnAccountInfoFetchSuccess(kAccountKeyGamma);

  std::vector<AccountInfo> infos = account_tracker()->GetAccounts();

  ASSERT_EQ(3u, infos.size());
  CheckAccountDetails(kAccountKeyAlpha, infos[0]);
  CheckAccountDetails(kAccountKeyBeta, infos[1]);
  CheckAccountDetails(kAccountKeyGamma, infos[2]);
}

TEST_F(AccountTrackerServiceTest, GetAccountInfo_Empty) {
  AccountInfo info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  EXPECT_EQ(CoreAccountId(), info.GetAccountId());
}

TEST_F(AccountTrackerServiceTest, GetAccountInfo_TokenAvailable) {
  base::test::ScopedFeatureList scoped_feature_list(
      switches::kGaiaAccountIdEnforcement);

  SimulateTokenAvailable(kAccountKeyAlpha);
  AccountInfo info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  EXPECT_EQ(AccountKeyToAccountId(kAccountKeyAlpha), info.GetAccountId());
  EXPECT_EQ(AccountKeyToGaiaId(kAccountKeyAlpha), info.GetGaiaId());
  EXPECT_EQ(std::string(), info.GetEmail());
}

TEST_F(AccountTrackerServiceTest,
       GetAccountInfo_TokenAvailable_GaiaIdEnforcementDisabled) {
  // TODO(crbug.com/502237328): Remove this test after launching
  // kGaiaAccountIdEnforcement.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      switches::kGaiaAccountIdEnforcement);

  SimulateTokenAvailable(kAccountKeyAlpha);
  AccountInfo info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  EXPECT_EQ(AccountKeyToAccountId(kAccountKeyAlpha), info.GetAccountId());
  EXPECT_EQ(GaiaId(), info.GetGaiaId());
  EXPECT_EQ(std::string(), info.GetEmail());
}

TEST_F(AccountTrackerServiceTest, GetAccountInfo_TokenAvailable_UserInfo) {
  SimulateTokenAvailable(kAccountKeyAlpha);
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  AccountInfo info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  CheckAccountDetails(kAccountKeyAlpha, info);
}

TEST_F(AccountTrackerServiceTest, GetAccountInfo_TokenAvailable_EnableNetwork) {
  // Create an account tracker and an account fetcher service but do not
  // enable network fetches.
  ResetAccountTrackerNetworkDisabled();

  SimulateTokenAvailable(kAccountKeyAlpha);
  IssueAccessToken(kAccountKeyAlpha);
  // No fetcher has been created yet.
  EXPECT_EQ(0, GetTestURLLoaderFactory()->NumPending());

  // Enable the network to create the fetcher then issue the access token.
  account_fetcher()->EnableNetworkFetchesForTest();

  // Fetcher was created and executes properly.
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);

  AccountInfo info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  CheckAccountDetails(kAccountKeyAlpha, info);
}

TEST_F(AccountTrackerServiceTest, FindAccountInfoByGaiaId) {
  SimulateTokenAvailable(kAccountKeyAlpha);
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);

  const GaiaId gaia_id_alpha = AccountKeyToGaiaId(kAccountKeyAlpha);
  AccountInfo info = account_tracker()->FindAccountInfoByGaiaId(gaia_id_alpha);
  EXPECT_EQ(AccountKeyToAccountId(kAccountKeyAlpha), info.GetAccountId());
  EXPECT_EQ(gaia_id_alpha, info.GetGaiaId());

  const GaiaId gaia_id_beta = AccountKeyToGaiaId(kAccountKeyBeta);
  info = account_tracker()->FindAccountInfoByGaiaId(gaia_id_beta);
  EXPECT_TRUE(info.GetAccountId().empty());
}

TEST_F(AccountTrackerServiceTest, FindAccountInfoByEmail) {
  SimulateTokenAvailable(kAccountKeyAlpha);
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);

  const std::string email_alpha = AccountKeyToEmail(kAccountKeyAlpha);
  AccountInfo info = account_tracker()->FindAccountInfoByEmail(email_alpha);
  EXPECT_EQ(AccountKeyToAccountId(kAccountKeyAlpha), info.GetAccountId());
  EXPECT_EQ(email_alpha, info.GetEmail());

  // Should also work with "canonically-equal" email addresses.
  info = account_tracker()->FindAccountInfoByEmail("Alpha@Gmail.COM");
  EXPECT_EQ(AccountKeyToAccountId(kAccountKeyAlpha), info.GetAccountId());
  EXPECT_EQ(email_alpha, info.GetEmail());
  info = account_tracker()->FindAccountInfoByEmail("al.pha@gmail.com");
  EXPECT_EQ(AccountKeyToAccountId(kAccountKeyAlpha), info.GetAccountId());
  EXPECT_EQ(email_alpha, info.GetEmail());

  const std::string email_beta = AccountKeyToEmail(kAccountKeyBeta);
  info = account_tracker()->FindAccountInfoByEmail(email_beta);
  EXPECT_EQ(CoreAccountId(), info.GetAccountId());
}

TEST_F(AccountTrackerServiceTest, Persistence) {
  // Define a user data directory for the account image storage.
  base::ScopedTempDir scoped_user_data_dir;
  ASSERT_TRUE(scoped_user_data_dir.CreateUniqueTempDir());

  // Create a tracker and add two accounts. This should cause the accounts
  // to be saved to persistence.
  ResetAccountTrackerWithPersistence(scoped_user_data_dir.GetPath());
  SimulateTokenAvailable(kAccountKeyAlpha);
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  ReturnAccountImageFetchSuccess(kAccountKeyAlpha);
  ReturnAccountCapabilitiesFetchSuccess(kAccountKeyAlpha);
  SimulateTokenAvailable(kAccountKeyBeta);
  ReturnAccountInfoFetchSuccess(kAccountKeyBeta);
  ReturnAccountImageFetchSuccess(kAccountKeyBeta);
  ReturnAccountCapabilitiesFetchSuccess(kAccountKeyBeta);

  // Create a new tracker and make sure it loads the accounts (including the
  // images) correctly from persistence.
  ClearAccountTrackerEvents();
  ResetAccountTrackerWithPersistence(scoped_user_data_dir.GetPath());

  std::vector<AccountInfo> infos = account_tracker()->GetAccounts();
  ASSERT_EQ(2u, infos.size());
  CheckAccountDetails(kAccountKeyAlpha, infos[0]);
  CheckAccountDetails(kAccountKeyBeta, infos[1]);
  CheckAccountCapabilities(kAccountKeyAlpha, infos[0]);
  CheckAccountCapabilities(kAccountKeyBeta, infos[1]);

  // Wait until all account images are loaded.
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, AccountKeyToAccountId(kAccountKeyAlpha),
                    AccountKeyToGaiaId(kAccountKeyAlpha),
                    AccountKeyToEmail(kAccountKeyAlpha)),
      TrackingEvent(UPDATED, AccountKeyToAccountId(kAccountKeyBeta),
                    AccountKeyToGaiaId(kAccountKeyBeta),
                    AccountKeyToEmail(kAccountKeyBeta)),
  }));

  // Remove an account.
  // This will allow testing removal as well as child accounts which is only
  // allowed for a single account.
  SimulateTokenRevoked(kAccountKeyAlpha);
  // Simulate an update to child account state based on capabilities
  // change to trigger `SetIsChildAccount`.
  account_tracker()->SetIsChildAccount(AccountKeyToAccountId(kAccountKeyBeta),
                                       true);

#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  account_tracker()->SetIsAdvancedProtectionAccount(
      AccountKeyToAccountId(kAccountKeyBeta), true);
#endif

  // Create a new tracker and make sure it loads the single account from
  // persistence. Also verify it is a child account.
  ResetAccountTrackerWithPersistence(scoped_user_data_dir.GetPath());

  infos = account_tracker()->GetAccounts();
  ASSERT_EQ(1u, infos.size());
  CheckAccountDetails(kAccountKeyBeta, infos[0]);
  CheckAccountCapabilities(kAccountKeyBeta, infos[0]);
  EXPECT_EQ(infos[0].IsChildAccount(), signin::Tribool::kTrue);
#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  EXPECT_TRUE(infos[0].IsUnderAdvancedProtection());
#else
  EXPECT_FALSE(infos[0].IsUnderAdvancedProtection());
#endif

  // Delete the account tracker before cleaning up |scoped_user_data_dir| so
  // that all in-use files are closed.
  ResetAccountTracker();
  ASSERT_TRUE(scoped_user_data_dir.Delete());
}

TEST_F(AccountTrackerServiceTest, Persistence_DeleteEmpty) {
  // Define a user data directory for the account image storage.
  base::ScopedTempDir scoped_user_data_dir;
  ASSERT_TRUE(scoped_user_data_dir.CreateUniqueTempDir());

  // Create a tracker and save to prefs a valid account and an empty one.
  ResetAccountTrackerWithPersistence(scoped_user_data_dir.GetPath());
  AccountInfo a = AccountInfo::Builder(AccountKeyToGaiaId(kAccountKeyAlpha),
                                       AccountKeyToEmail(kAccountKeyAlpha))
                      .SetAccountId(AccountKeyToAccountId(kAccountKeyAlpha))
                      .Build();
  SaveToPrefs(a);

  AccountInfo empty_account;
  SaveToPrefs(empty_account);

  // Create a new tracker and make sure it loads the accounts.
  ClearAccountTrackerEvents();
  ResetAccountTrackerWithPersistence(scoped_user_data_dir.GetPath());

  // Verify that the account with an empty account id was removed when loading
  // the accounts from prefs.
  std::vector<AccountInfo> infos = account_tracker()->GetAccounts();
  ASSERT_EQ(1u, infos.size());
  EXPECT_EQ(a.GetAccountId(), infos[0].GetAccountId());

  // Delete the account tracker before cleaning up |scoped_user_data_dir| so
  // that all in-use files are closed.
  ResetAccountTracker();
  ASSERT_TRUE(scoped_user_data_dir.Delete());
}

TEST_F(AccountTrackerServiceTest, Persistence_LoadAccountImagesFromDiskFails) {
  // Define a user data directory for the account image storage.
  base::ScopedTempDir scoped_user_data_dir;
  ASSERT_TRUE(scoped_user_data_dir.CreateUniqueTempDir());

  // Create a tracker and save to prefs a valid account and an image.
  ResetAccountTrackerWithPersistence(scoped_user_data_dir.GetPath());
  SimulateTokenAvailable(kAccountKeyAlpha);
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  ReturnAccountImageFetchSuccess(kAccountKeyAlpha);

  AccountInfo info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  EXPECT_EQ(info.GetAccountId(), AccountKeyToAccountId(kAccountKeyAlpha));
  EXPECT_TRUE(info.GetAvatarImage().has_value());
  EXPECT_TRUE(info.GetLastDownloadedAvatarUrlWithSize().has_value());

  // Wait until the account image is saved.
  task_environment_.RunUntilIdle();

  // Delete an avatar image to simulate a read problem for the next tracker.
  ASSERT_TRUE(base::DeleteFile(
      scoped_user_data_dir.GetPath()
          .AppendASCII("Accounts")
          .AppendASCII("Avatar Images")
          .AppendASCII(AccountKeyToAccountId(kAccountKeyAlpha).ToString())));

  // Create a new tracker and make sure it loads the accounts.
  ResetAccountTrackerWithPersistence(scoped_user_data_dir.GetPath());

  // Wait until the account image is loaded.
  task_environment_.RunUntilIdle();

  // Verify that the image is empty and the URL has been cleared.
  info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyAlpha));
  EXPECT_EQ(info.GetAccountId(), AccountKeyToAccountId(kAccountKeyAlpha));
  EXPECT_FALSE(info.GetAvatarImage().has_value());
  EXPECT_FALSE(info.GetLastDownloadedAvatarUrlWithSize().has_value());
}

TEST_F(AccountTrackerServiceTest, SeedAccountInfo) {
  EXPECT_TRUE(account_tracker()->GetAccounts().empty());

  const GaiaId gaia_id = AccountKeyToGaiaId(kAccountKeyFooBar);
  const std::string email = AccountKeyToEmail(kAccountKeyFooBar);
  const std::string email_dotted = AccountKeyToEmail(kAccountKeyFooDotBar);
  const CoreAccountId account_id =
      account_tracker()->PickAccountIdForAccount(gaia_id, email);

  account_tracker()->SeedAccountInfo(gaia_id, email);
  auto infos = account_tracker()->GetAccounts();
  ASSERT_EQ(1u, infos.size());
  EXPECT_EQ(account_id, infos[0].GetAccountId());
  EXPECT_EQ(gaia_id, infos[0].GetGaiaId());
  EXPECT_EQ(email, infos[0].GetEmail());
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  EXPECT_FALSE(infos[0].GetLastAuthenticationAccessPoint().has_value());
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, account_id, gaia_id, email),
  }));

  account_tracker()->SeedAccountInfo(gaia_id, email_dotted);
  infos = account_tracker()->GetAccounts();
  ASSERT_EQ(1u, infos.size()) << "Seeding information to an existing account "
                                 "should not add a new account";
  EXPECT_EQ(account_id, infos[0].GetAccountId())
      << "Account id is either the canonicalized email or gaia, it should "
         "remain the same";
  EXPECT_EQ(gaia_id, infos[0].GetGaiaId());
  EXPECT_EQ(email_dotted, infos[0].GetEmail()) << "Email should be changed";
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, account_id, gaia_id, email_dotted),
  }));
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(AccountTrackerServiceTest, SeedAccountInfoEmptyEmail) {
  const GaiaId gaia_id = AccountKeyToGaiaId(kAccountKeyFooBar);
  const CoreAccountId account_id =
      account_tracker()->SeedAccountInfo(gaia_id, "");
  EXPECT_FALSE(account_id.empty());
  auto infos = account_tracker()->GetAccounts();
  ASSERT_EQ(1u, infos.size());
  EXPECT_EQ(account_id, infos[0].GetAccountId());
  EXPECT_EQ(gaia_id, infos[0].GetGaiaId());
  EXPECT_TRUE(infos[0].GetEmail().empty());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(AccountTrackerServiceTest, SeedAccountInfoFull) {
  AccountInfo info = AccountInfo::Builder(AccountKeyToGaiaId(kAccountKeyAlpha),
                                          AccountKeyToEmail(kAccountKeyAlpha))
                         .SetFullName(AccountKeyToFullName(kAccountKeyAlpha))
                         .Build();
  CoreAccountId account_id = account_tracker()->SeedAccountInfo(info);
  info = AccountInfo::Builder(info).SetAccountId(account_id).Build();

  // Validate that seeding an unexisting account works and sends a
  // notification.
  AccountInfo stored_info =
      account_tracker()->GetAccountInfo(info.GetAccountId());
  EXPECT_EQ(info.GetGaiaId(), stored_info.GetGaiaId());
  EXPECT_EQ(info.GetEmail(), stored_info.GetEmail());
  EXPECT_EQ(info.GetFullName(), stored_info.GetFullName());
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, info.GetAccountId(), info.GetGaiaId(),
                    std::string(info.GetEmail())),
  }));

  // Validate that seeding new full informations to an existing account works
  // and sends a notification.
  info = AccountInfo::Builder(info)
             .SetGivenName(AccountKeyToGivenName(kAccountKeyAlpha))
             .SetHostedDomain(kNoHostedDomainFound)
             .SetLocale(AccountKeyToLocale(kAccountKeyAlpha))
             .SetAvatarUrl(AccountKeyToPictureURL(kAccountKeyAlpha))
             .Build();
  account_tracker()->SeedAccountInfo(info);
  stored_info = account_tracker()->GetAccountInfo(info.GetAccountId());
  EXPECT_EQ(info.GetGaiaId(), stored_info.GetGaiaId());
  EXPECT_EQ(info.GetEmail(), stored_info.GetEmail());
  EXPECT_EQ(info.GetGivenName(), stored_info.GetGivenName());
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, info.GetAccountId(), info.GetGaiaId(),
                    std::string(info.GetEmail())),
  }));

  // Validate that seeding invalid information to an existing account doesn't
  // work and doesn't send a notification.
  AccountInfo invalid_info =
      AccountInfo::Builder(info.GetGaiaId(), info.GetEmail()).Build();
  account_tracker()->SeedAccountInfo(invalid_info);
  stored_info = account_tracker()->GetAccountInfo(info.GetAccountId());
  EXPECT_EQ(info.GetGaiaId(), stored_info.GetGaiaId());
  EXPECT_NE(invalid_info.GetGivenName(), stored_info.GetGivenName());
  EXPECT_TRUE(CheckAccountTrackerEvents({}));
}

TEST_F(AccountTrackerServiceTest, SeedAccountInfoWithAvatarImage) {
  base::ScopedTempDir scoped_user_data_dir;
  ASSERT_TRUE(scoped_user_data_dir.CreateUniqueTempDir());
  ResetAccountTrackerWithPersistence(scoped_user_data_dir.GetPath());

  const std::string image_url =
      AccountKeyToPictureURLWithSize(kAccountKeyAlpha).spec();
  const AccountInfo alpha_info =
      AccountInfo::Builder(AccountKeyToGaiaId(kAccountKeyAlpha),
                           AccountKeyToEmail(kAccountKeyAlpha))
          .SetFullName(AccountKeyToFullName(kAccountKeyAlpha))
          .SetAvatarUrl(AccountKeyToPictureURL(kAccountKeyAlpha))
          .SetLastDownloadedAvatarUrlWithSize(image_url)
          .SetAvatarImage(gfx::test::CreateImage(/*size=*/24))
          .Build();

  const CoreAccountId alpha_id = account_tracker()->SeedAccountInfo(alpha_info);

  // Seeding a new account with an avatar image should fire only a single
  // update notification that already includes the avatar image and URL.
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, alpha_id, alpha_info.GetGaiaId(),
                    std::string(alpha_info.GetEmail())),
  }));
  ASSERT_TRUE(last_updated_account().has_value());
  EXPECT_EQ(alpha_info.GetFullName(), last_updated_account()->GetFullName());
  ASSERT_TRUE(last_updated_account()->GetAvatarImage().has_value());
  EXPECT_EQ(24, last_updated_account()->GetAvatarImage()->Width());
  EXPECT_EQ(image_url,
            last_updated_account()->GetLastDownloadedAvatarUrlWithSize());

  // The avatar URL must not be persisted in prefs until the image write
  // succeeds on disk.
  const base::ListValue& account_prefs = prefs()->GetList(prefs::kAccountInfo);
  ASSERT_EQ(1u, account_prefs.size());
  EXPECT_THAT(account_prefs[0],
              base::test::DictionaryHasValue(
                  std::string(signin::kLastDownloadedImageURLWithSizeKey),
                  base::Value("")));

  // Wait for the avatar image to be saved to disk and verify the URL is now
  // persisted to prefs.
  task_environment_.RunUntilIdle();
  EXPECT_THAT(prefs()->GetList(prefs::kAccountInfo)[0],
              base::test::DictionaryHasValue(
                  std::string(signin::kLastDownloadedImageURLWithSizeKey),
                  base::Value(image_url)));
  EXPECT_TRUE(base::PathExists(GetImagePathFor(alpha_id)));

  // Seed a second account with an avatar image but no URL (mirroring Android).
  const AccountInfo beta_info =
      AccountInfo::Builder(AccountKeyToGaiaId(kAccountKeyBeta),
                           AccountKeyToEmail(kAccountKeyBeta))
          .SetFullName(AccountKeyToFullName(kAccountKeyBeta))
          .SetAvatarImage(gfx::test::CreateImage(/*size=*/24))
          .Build();
  const CoreAccountId beta_id = account_tracker()->SeedAccountInfo(beta_info);

  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, beta_id, beta_info.GetGaiaId(),
                    std::string(beta_info.GetEmail())),
  }));
  ASSERT_TRUE(last_updated_account().has_value());
  ASSERT_TRUE(last_updated_account()->GetAvatarImage().has_value());
  EXPECT_EQ(24, last_updated_account()->GetAvatarImage()->Width());
  EXPECT_FALSE(
      last_updated_account()->GetLastDownloadedAvatarUrlWithSize().has_value());

  task_environment_.RunUntilIdle();
  ASSERT_EQ(2u, prefs()->GetList(prefs::kAccountInfo).size());
  EXPECT_THAT(prefs()->GetList(prefs::kAccountInfo)[1],
              base::test::DictionaryHasValue(
                  std::string(signin::kLastDownloadedImageURLWithSizeKey),
                  base::Value("")));
  EXPECT_TRUE(base::PathExists(GetImagePathFor(beta_id)));

  ResetAccountTracker();
  ASSERT_TRUE(scoped_user_data_dir.Delete());
}

TEST_F(AccountTrackerServiceTest,
       SeedAccountInfoDoesNotOverwriteExistingAvatar) {
  const std::string image_url =
      AccountKeyToPictureURLWithSize(kAccountKeyAlpha).spec();
  const CoreAccountId account_id = account_tracker()->SeedAccountInfo(
      AccountInfo::Builder(AccountKeyToGaiaId(kAccountKeyAlpha),
                           AccountKeyToEmail(kAccountKeyAlpha))
          .SetFullName(AccountKeyToFullName(kAccountKeyAlpha))
          .SetLastDownloadedAvatarUrlWithSize(image_url)
          .SetAvatarImage(gfx::test::CreateImage(/*size=*/24))
          .Build());
  ClearAccountTrackerEvents();

  // Re-seeding an existing account with a different avatar image and no other
  // changes should not overwrite the avatar or notify observers.
  account_tracker()->SeedAccountInfo(
      AccountInfo::Builder(AccountKeyToGaiaId(kAccountKeyAlpha),
                           AccountKeyToEmail(kAccountKeyAlpha))
          .SetLastDownloadedAvatarUrlWithSize("https://example.com/other.png")
          .SetAvatarImage(gfx::test::CreateImage(/*size=*/32))
          .Build());
  EXPECT_TRUE(CheckAccountTrackerEvents({}));
  AccountInfo stored_info = account_tracker()->GetAccountInfo(account_id);
  ASSERT_TRUE(stored_info.GetAvatarImage().has_value());
  EXPECT_EQ(24, stored_info.GetAvatarImage()->Width());
  EXPECT_EQ(image_url, stored_info.GetLastDownloadedAvatarUrlWithSize());

  // Re-seeding with a non-avatar field change and a different avatar image
  // should notify once with the new field while preserving the original avatar
  // and URL.
  account_tracker()->SeedAccountInfo(
      AccountInfo::Builder(AccountKeyToGaiaId(kAccountKeyAlpha),
                           AccountKeyToEmail(kAccountKeyAlpha))
          .SetGivenName(AccountKeyToGivenName(kAccountKeyAlpha))
          .SetLastDownloadedAvatarUrlWithSize("https://example.com/other.png")
          .SetAvatarImage(gfx::test::CreateImage(/*size=*/32))
          .Build());
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, account_id, AccountKeyToGaiaId(kAccountKeyAlpha),
                    AccountKeyToEmail(kAccountKeyAlpha)),
  }));
  ASSERT_TRUE(last_updated_account().has_value());
  EXPECT_EQ(AccountKeyToGivenName(kAccountKeyAlpha),
            last_updated_account()->GetGivenName());
  ASSERT_TRUE(last_updated_account()->GetAvatarImage().has_value());
  EXPECT_EQ(24, last_updated_account()->GetAvatarImage()->Width());
  EXPECT_EQ(image_url,
            last_updated_account()->GetLastDownloadedAvatarUrlWithSize());
}

TEST_F(AccountTrackerServiceTest, UpgradeToFullAccountInfo) {
  // Start by simulating an incomplete account info and let it be saved to
  // prefs.
  ResetAccountTracker();
  SimulateTokenAvailable(kAccountKeyIncomplete);
  ReturnAccountInfoFetchSuccessIncomplete(kAccountKeyIncomplete);

  ResetAccountTracker();

  // Validate that the loaded AccountInfo from prefs is considered invalid.
  std::vector<AccountInfo> infos = account_tracker()->GetAccounts();
  ASSERT_EQ(1u, infos.size());
  EXPECT_FALSE(infos[0].IsValid());

  // Simulate the same account getting a refresh token with all the info.
  SimulateTokenAvailable(kAccountKeyIncomplete);
  ReturnAccountInfoFetchSuccess(kAccountKeyIncomplete);

  // Validate that the account is now considered valid.
  infos = account_tracker()->GetAccounts();
  ASSERT_EQ(1u, infos.size());
  EXPECT_TRUE(infos[0].IsValid());

  // Reinstantiate a tracker to validate that the AccountInfo saved to prefs
  // is now the upgraded one, considered valid.
  ClearAccountTrackerEvents();
  ResetAccountTrackerNetworkDisabled();


  // Enabling network fetches shouldn't cause any actual fetch since the
  // AccountInfos loaded from prefs should be valid.
  account_fetcher()->EnableNetworkFetchesForTest();

  infos = account_tracker()->GetAccounts();
  ASSERT_EQ(1u, infos.size());
  EXPECT_TRUE(infos[0].IsValid());
  // Check that no network fetches were made.
  EXPECT_TRUE(CheckAccountTrackerEvents({}));
}

TEST_F(AccountTrackerServiceTest, TimerRefresh) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      switches::kFetchAccountCapabilitiesOnRestart);

  // Start by creating a tracker and adding a couple accounts to be persisted
  // to prefs.
  ResetAccountTracker();
  SimulateTokenAvailable(kAccountKeyAlpha);
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  ReturnAccountCapabilitiesFetchSuccess(kAccountKeyAlpha);
  SimulateTokenAvailable(kAccountKeyBeta);
  ReturnAccountInfoFetchSuccess(kAccountKeyBeta);
  ReturnAccountCapabilitiesFetchSuccess(kAccountKeyBeta);

  // Rewind the time by half a day, which shouldn't be enough to trigger a
  // network refresh.
  base::Time fake_update = base::Time::Now() - base::Hours(12);
  signin_client()->GetPrefs()->SetTime(AccountFetcherService::kLastUpdatePref,
                                       fake_update);

  // Instantiate a new ATS, making sure the persisted accounts are still there
  // and that no network fetches happen.
  ResetAccountTrackerNetworkDisabled();

  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  std::vector<AccountInfo> infos = account_tracker()->GetAccounts();
  ASSERT_EQ(2u, infos.size());
  EXPECT_TRUE(infos[0].IsValid());
  EXPECT_TRUE(infos[1].IsValid());

  account_fetcher()->EnableNetworkFetchesForTest();
  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_TRUE(account_fetcher()->AreAllAccountCapabilitiesFetched());

  // Rewind the last updated time enough to trigger a network refresh.
  fake_update = base::Time::Now() - base::Hours(25);
  signin_client()->GetPrefs()->SetTime(AccountFetcherService::kLastUpdatePref,
                                       fake_update);

  // Instantiate a new tracker and validate that even though the AccountInfos
  // are still valid, the network fetches are started.
  ResetAccountTrackerNetworkDisabled();

  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_TRUE(account_fetcher()->AreAllAccountCapabilitiesFetched());
  infos = account_tracker()->GetAccounts();
  ASSERT_EQ(2u, infos.size());
  EXPECT_TRUE(infos[0].IsValid());
  EXPECT_TRUE(infos[1].IsValid());

  account_fetcher()->EnableNetworkFetchesForTest();
  EXPECT_FALSE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_FALSE(account_fetcher()->AreAllAccountCapabilitiesFetched());
}

TEST_F(AccountTrackerServiceTest, FetchAccountCapabilitiesOnRestart) {
  base::test::ScopedFeatureList scoped_feature_list(
      switches::kFetchAccountCapabilitiesOnRestart);

  // Setup tracker with a valid, persisted account whose UserInfo and
  // Capabilities are known.
  ResetAccountTracker();
  SimulateTokenAvailable(kAccountKeyAlpha);
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  ReturnAccountCapabilitiesFetchSuccess(kAccountKeyAlpha);

  // Rewind time by 12 hours (not enough to trigger the 24h timer).
  base::Time fake_update = base::Time::Now() - base::Hours(12);
  signin_client()->GetPrefs()->SetTime(AccountFetcherService::kLastUpdatePref,
                                       fake_update);

  // Reinstantiate ATS with network disabled.
  ResetAccountTrackerNetworkDisabled();
  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_TRUE(account_fetcher()->AreAllAccountCapabilitiesFetched());

  // Enable network fetches (simulating startup completion).
  account_fetcher()->EnableNetworkFetchesForTest();

  // Only Capabilities MUST be fetching due to the restart feature flag.
  // UserInfo is still valid and fresh, so it MUST NOT be fetched.
  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_FALSE(account_fetcher()->AreAllAccountCapabilitiesFetched());
}

TEST_F(AccountTrackerServiceTest,
       FetchAccountCapabilitiesOnRestart_TimerStillRefreshesUserInfo) {
  base::test::ScopedFeatureList scoped_feature_list(
      switches::kFetchAccountCapabilitiesOnRestart);

  // Setup tracker with a valid, persisted account whose UserInfo and
  // Capabilities are known.
  ResetAccountTracker();
  SimulateTokenAvailable(kAccountKeyAlpha);
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  ReturnAccountCapabilitiesFetchSuccess(kAccountKeyAlpha);

  // Rewind the last updated time enough to trigger the 24h timer.
  base::Time fake_update = base::Time::Now() - base::Hours(25);
  signin_client()->GetPrefs()->SetTime(AccountFetcherService::kLastUpdatePref,
                                       fake_update);

  ResetAccountTrackerNetworkDisabled();
  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_TRUE(account_fetcher()->AreAllAccountCapabilitiesFetched());

  account_fetcher()->EnableNetworkFetchesForTest();

  // The persistent timer is due, so both UserInfo and Capabilities are
  // fetched.
  EXPECT_FALSE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_FALSE(account_fetcher()->AreAllAccountCapabilitiesFetched());
}

TEST_F(AccountTrackerServiceTest, LoadFromPrefs_RemovesAccountsWithoutGaiaId) {
  base::test::ScopedFeatureList scoped_feature_list(
      switches::kGaiaAccountIdEnforcement);

  const std::string email_alpha = AccountKeyToEmail(kAccountKeyAlpha);
  const GaiaId gaia_alpha = AccountKeyToGaiaId(kAccountKeyAlpha);
  const std::string email_beta = AccountKeyToEmail(kAccountKeyBeta);

  ScopedListPrefUpdate update(prefs(), prefs::kAccountInfo);
  update->Append(base::DictValue()
                     .Set("account_id", gaia_alpha.ToString())
                     .Set("email", email_alpha)
                     .Set("gaia", gaia_alpha.ToString()));

  // This account has no Gaia ID. It should be removed when loaded.
  update->Append(base::DictValue()
                     .Set("account_id", email_beta)
                     .Set("email", email_beta)
                     .Set("gaia", ""));

  ResetAccountTracker();

  std::vector<AccountInfo> accounts = account_tracker()->GetAccounts();
  ASSERT_EQ(1u, accounts.size());
  EXPECT_EQ(accounts[0].GetGaiaId(), gaia_alpha);
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(AccountTrackerServiceTest, LoadFromPrefs_MigratesAccountsOnEnforcement) {
  base::test::ScopedFeatureList scoped_feature_list(
      switches::kGaiaAccountIdEnforcement);

  const std::string email_alpha = AccountKeyToEmail(kAccountKeyAlpha);
  const GaiaId gaia_alpha = AccountKeyToGaiaId(kAccountKeyAlpha);

  ScopedListPrefUpdate update(prefs(), prefs::kAccountInfo);

  // This account is keyed by email in prefs (account_id is email_alpha).
  update->Append(base::DictValue()
                     .Set("account_id", email_alpha)
                     .Set("email", email_alpha)
                     .Set("gaia", gaia_alpha.ToString()));

  ResetAccountTracker();

  std::vector<AccountInfo> accounts = account_tracker()->GetAccounts();
  EXPECT_EQ(account_tracker()->GetMigrationState(),
            AccountTrackerService::MIGRATION_IN_PROGRESS);
  ASSERT_EQ(1u, accounts.size());
  EXPECT_EQ(accounts[0].GetGaiaId(), gaia_alpha);
  EXPECT_EQ(accounts[0].GetAccountId(), CoreAccountId::FromGaiaId(gaia_alpha));

  // Verify that it has been updated in prefs to be keyed by Gaia ID.
  const base::ListValue& list = prefs()->GetList(prefs::kAccountInfo);
  ASSERT_EQ(1u, list.size());
  EXPECT_THAT(list[0], base::test::DictionaryHasValue(
                           "account_id", base::Value(gaia_alpha.ToString())));
}

TEST_F(AccountTrackerServiceTest, LoadFromPrefs_PartialMigration) {
  base::test::ScopedFeatureList scoped_feature_list(
      switches::kGaiaAccountIdEnforcement);

  const std::string email_alpha = AccountKeyToEmail(kAccountKeyAlpha);
  const GaiaId gaia_alpha = AccountKeyToGaiaId(kAccountKeyAlpha);

  ScopedListPrefUpdate update(prefs(), prefs::kAccountInfo);

  // Unmigrated account with stale info.
  update->Append(base::DictValue()
                     .Set("account_id", email_alpha)
                     .Set("email", email_alpha)
                     .Set("gaia", gaia_alpha.ToString())
                     .Set("given_name", "StaleName"));

  // Migrated account with fresh info.
  update->Append(base::DictValue()
                     .Set("account_id", gaia_alpha.ToString())
                     .Set("email", email_alpha)
                     .Set("gaia", gaia_alpha.ToString())
                     .Set("given_name", "FreshName"));

  ResetAccountTracker();

  std::vector<AccountInfo> accounts = account_tracker()->GetAccounts();
  EXPECT_EQ(account_tracker()->GetMigrationState(),
            AccountTrackerService::MIGRATION_IN_PROGRESS);
  ASSERT_EQ(1u, accounts.size());
  EXPECT_EQ(accounts[0].GetGaiaId(), gaia_alpha);
  EXPECT_EQ(accounts[0].GetAccountId(), CoreAccountId::FromGaiaId(gaia_alpha));
  EXPECT_EQ(accounts[0].GetGivenName(), "FreshName");
}

TEST_F(AccountTrackerServiceTest, MigrateAccountIdToGaiaId) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      switches::kGaiaAccountIdEnforcement);
  const std::string email_alpha = AccountKeyToEmail(kAccountKeyAlpha);
  const GaiaId gaia_alpha = AccountKeyToGaiaId(kAccountKeyAlpha);
  const std::string email_beta = AccountKeyToEmail(kAccountKeyBeta);
  const GaiaId gaia_beta = AccountKeyToGaiaId(kAccountKeyBeta);

  ScopedListPrefUpdate update(prefs(), prefs::kAccountInfo);

  update->Append(base::DictValue()
                     .Set("account_id", email_alpha)
                     .Set("email", email_alpha)
                     .Set("gaia", gaia_alpha.ToString()));

  update->Append(base::DictValue()
                     .Set("account_id", email_beta)
                     .Set("email", email_beta)
                     .Set("gaia", gaia_beta.ToString()));

  base::HistogramTester tester;
  ResetAccountTracker();

  tester.ExpectBucketCount("Signin.AccountTracker.GaiaIdMigrationState",
                           AccountTrackerService::MIGRATION_IN_PROGRESS, 1);
  EXPECT_EQ(account_tracker()->GetMigrationState(),
            AccountTrackerService::MIGRATION_IN_PROGRESS);

  CoreAccountId gaia_alpha_account_id = CoreAccountId::FromGaiaId(gaia_alpha);
  AccountInfo account_info =
      account_tracker()->GetAccountInfo(gaia_alpha_account_id);
  EXPECT_EQ(account_info.GetAccountId(), gaia_alpha_account_id);
  EXPECT_EQ(account_info.GetGaiaId(), gaia_alpha);
  EXPECT_EQ(account_info.GetEmail(), email_alpha);

  account_info =
      account_tracker()->GetAccountInfo(CoreAccountId::FromGaiaId(gaia_beta));
  EXPECT_EQ(account_info.GetAccountId(), CoreAccountId::FromGaiaId(gaia_beta));
  EXPECT_EQ(account_info.GetGaiaId(), gaia_beta);
  EXPECT_EQ(account_info.GetEmail(), email_beta);

  std::vector<AccountInfo> accounts = account_tracker()->GetAccounts();
  EXPECT_EQ(2u, accounts.size());
}

TEST_F(AccountTrackerServiceTest, CanNotMigrateAccountIdToGaiaId) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      switches::kGaiaAccountIdEnforcement);
  const std::string email_alpha = AccountKeyToEmail(kAccountKeyAlpha);
  const GaiaId gaia_alpha = AccountKeyToGaiaId(kAccountKeyAlpha);
  const std::string email_beta = AccountKeyToEmail(kAccountKeyBeta);

  ScopedListPrefUpdate update(prefs(), prefs::kAccountInfo);

  update->Append(base::DictValue()
                     .Set("account_id", email_alpha)
                     .Set("email", email_alpha)
                     .Set("gaia", gaia_alpha.ToString()));

  update->Append(base::DictValue()
                     .Set("account_id", email_beta)
                     .Set("email", email_beta)
                     .Set("gaia", ""));

  base::HistogramTester tester;
  ResetAccountTracker();

  tester.ExpectBucketCount("Signin.AccountTracker.GaiaIdMigrationState",
                           AccountTrackerService::MIGRATION_NOT_STARTED, 1);
  EXPECT_EQ(account_tracker()->GetMigrationState(),
            AccountTrackerService::MIGRATION_NOT_STARTED);

  CoreAccountId email_alpha_account_id = CoreAccountId::FromEmail(email_alpha);
  AccountInfo account_info =
      account_tracker()->GetAccountInfo(email_alpha_account_id);
  EXPECT_EQ(account_info.GetAccountId(), email_alpha_account_id);
  EXPECT_EQ(account_info.GetGaiaId(), gaia_alpha);
  EXPECT_EQ(account_info.GetEmail(), email_alpha);

  CoreAccountId email_beta_account_id = CoreAccountId::FromEmail(email_beta);
  account_info = account_tracker()->GetAccountInfo(email_beta_account_id);
  EXPECT_EQ(account_info.GetAccountId(), email_beta_account_id);
  EXPECT_EQ(account_info.GetEmail(), email_beta);

  std::vector<AccountInfo> accounts = account_tracker()->GetAccounts();
  EXPECT_EQ(2u, accounts.size());
}

TEST_F(AccountTrackerServiceTest, GaiaIdMigrationCrashInTheMiddle) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      switches::kGaiaAccountIdEnforcement);
  const std::string email_alpha = AccountKeyToEmail(kAccountKeyAlpha);
  const GaiaId gaia_alpha = AccountKeyToGaiaId(kAccountKeyAlpha);
  const std::string email_beta = AccountKeyToEmail(kAccountKeyBeta);
  const GaiaId gaia_beta = AccountKeyToGaiaId(kAccountKeyBeta);

  ScopedListPrefUpdate update(prefs(), prefs::kAccountInfo);

  update->Append(base::DictValue()
                     .Set("account_id", email_alpha)
                     .Set("email", email_alpha)
                     .Set("gaia", gaia_alpha.ToString()));

  update->Append(base::DictValue()
                     .Set("account_id", email_beta)
                     .Set("email", email_beta)
                     .Set("gaia", gaia_beta.ToString()));

  // Succeed miggrated account.
  update->Append(base::DictValue()
                     .Set("account_id", gaia_alpha.ToString())
                     .Set("email", email_alpha)
                     .Set("gaia", gaia_alpha.ToString()));

  base::HistogramTester tester;
  ResetAccountTracker();

  tester.ExpectBucketCount("Signin.AccountTracker.GaiaIdMigrationState",
                           AccountTrackerService::MIGRATION_IN_PROGRESS, 1);
  EXPECT_EQ(account_tracker()->GetMigrationState(),
            AccountTrackerService::MIGRATION_IN_PROGRESS);

  CoreAccountId gaia_alpha_account_id = CoreAccountId::FromGaiaId(gaia_alpha);
  AccountInfo account_info =
      account_tracker()->GetAccountInfo(gaia_alpha_account_id);
  EXPECT_EQ(account_info.GetAccountId(), gaia_alpha_account_id);
  EXPECT_EQ(account_info.GetGaiaId(), gaia_alpha);
  EXPECT_EQ(account_info.GetEmail(), email_alpha);

  CoreAccountId gaia_beta_account_id = CoreAccountId::FromGaiaId(gaia_beta);
  account_info = account_tracker()->GetAccountInfo(gaia_beta_account_id);
  EXPECT_EQ(account_info.GetAccountId(), gaia_beta_account_id);
  EXPECT_EQ(account_info.GetGaiaId(), gaia_beta);
  EXPECT_EQ(account_info.GetEmail(), email_beta);

  std::vector<AccountInfo> accounts = account_tracker()->GetAccounts();
  EXPECT_EQ(2u, accounts.size());

  ResetAccountTracker();

  tester.ExpectBucketCount("Signin.AccountTracker.GaiaIdMigrationState",
                           AccountTrackerService::MIGRATION_DONE, 1);
  EXPECT_EQ(account_tracker()->GetMigrationState(),
            AccountTrackerService::MIGRATION_DONE);

  account_info = account_tracker()->GetAccountInfo(gaia_alpha_account_id);
  EXPECT_EQ(account_info.GetAccountId(), gaia_alpha_account_id);
  EXPECT_EQ(account_info.GetGaiaId(), gaia_alpha);
  EXPECT_EQ(account_info.GetEmail(), email_alpha);

  account_info = account_tracker()->GetAccountInfo(gaia_beta_account_id);
  EXPECT_EQ(account_info.GetAccountId(), gaia_beta_account_id);
  EXPECT_EQ(account_info.GetGaiaId(), gaia_beta);
  EXPECT_EQ(account_info.GetEmail(), email_beta);

  accounts = account_tracker()->GetAccounts();
  EXPECT_EQ(2u, accounts.size());
}
#endif  // BUILDFLAG(IS_CHROMEOS)

TEST_F(AccountTrackerServiceTest, ChildAccountBasic) {
  SimulateTokenAvailable(kAccountKeyChild);
  SimulateParentalSupervisionCheckComplete(kAccountKeyChild, true);

  // Response was processed but observer is not notified as fetch results
  // haven't been returned yet.
  EXPECT_TRUE(CheckAccountTrackerEvents({}));
  AccountInfo info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyChild));
  EXPECT_EQ(info.IsChildAccount(), signin::Tribool::kTrue);
  SimulateTokenRevoked(kAccountKeyChild);
}

TEST_F(AccountTrackerServiceTest, ChildAccountWithSecondaryEdu) {
  SimulateTokenAvailable(kAccountKeyChild);
  SimulateParentalSupervisionCheckComplete(kAccountKeyChild, true);

  SimulateTokenAvailable(kAccountKeyEdu);
  SimulateParentalSupervisionCheckComplete(kAccountKeyEdu, false);

  // Response was processed but observer is not notified as fetch results
  // haven't been returned yet.
  EXPECT_TRUE(CheckAccountTrackerEvents({}));
  AccountInfo info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyChild));
  EXPECT_EQ(info.IsChildAccount(), signin::Tribool::kTrue);
  info =
      account_tracker()->GetAccountInfo(AccountKeyToAccountId(kAccountKeyEdu));
  EXPECT_NE(info.IsChildAccount(), signin::Tribool::kTrue);
  SimulateTokenRevoked(kAccountKeyChild);
  SimulateTokenRevoked(kAccountKeyEdu);
}

TEST_F(AccountTrackerServiceTest, UnsupervisedAccountUpdatedAndRevoked) {
  SimulateTokenAvailable(kAccountKeyChild);
  SimulateParentalSupervisionCheckComplete(kAccountKeyChild, false);

  ReturnFetchResults(GaiaUrls::GetInstance()->oauth_user_info_url(),
                     net::HTTP_OK,
                     GenerateValidTokenInfoResponse(kAccountKeyChild));
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, AccountKeyToAccountId(kAccountKeyChild),
                    AccountKeyToGaiaId(kAccountKeyChild),
                    AccountKeyToEmail(kAccountKeyChild)),
  }));
  AccountInfo info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyChild));
  EXPECT_EQ(info.IsChildAccount(), signin::Tribool::kFalse);
  SimulateTokenRevoked(kAccountKeyChild);
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(REMOVED, AccountKeyToAccountId(kAccountKeyChild),
                    AccountKeyToGaiaId(kAccountKeyChild),
                    AccountKeyToEmail(kAccountKeyChild)),
  }));
}

TEST_F(AccountTrackerServiceTest, ChildAccountUpdatedAndRevoked) {
  SimulateTokenAvailable(kAccountKeyChild);
  SimulateParentalSupervisionCheckComplete(kAccountKeyChild, true);

  ReturnFetchResults(GaiaUrls::GetInstance()->oauth_user_info_url(),
                     net::HTTP_OK,
                     GenerateValidTokenInfoResponse(kAccountKeyChild));
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, AccountKeyToAccountId(kAccountKeyChild),
                    AccountKeyToGaiaId(kAccountKeyChild),
                    AccountKeyToEmail(kAccountKeyChild)),
  }));
  AccountInfo info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyChild));
  EXPECT_EQ(info.IsChildAccount(), signin::Tribool::kTrue);
  SimulateTokenRevoked(kAccountKeyChild);
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(REMOVED, AccountKeyToAccountId(kAccountKeyChild),
                    AccountKeyToGaiaId(kAccountKeyChild),
                    AccountKeyToEmail(kAccountKeyChild)),
  }));
}

TEST_F(AccountTrackerServiceTest, ChildAccountUpdatedTwiceThenRevoked) {
  SimulateTokenAvailable(kAccountKeyChild);
  ReturnAccountInfoFetchSuccess(kAccountKeyChild);

  // Since the account state is already valid, this will notify the
  // observers for the second time.
  SimulateParentalSupervisionCheckComplete(kAccountKeyChild, true);

  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, AccountKeyToAccountId(kAccountKeyChild),
                    AccountKeyToGaiaId(kAccountKeyChild),
                    AccountKeyToEmail(kAccountKeyChild)),
      TrackingEvent(UPDATED, AccountKeyToAccountId(kAccountKeyChild),
                    AccountKeyToGaiaId(kAccountKeyChild),
                    AccountKeyToEmail(kAccountKeyChild)),
  }));
  SimulateTokenRevoked(kAccountKeyChild);
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(REMOVED, AccountKeyToAccountId(kAccountKeyChild),
                    AccountKeyToGaiaId(kAccountKeyChild),
                    AccountKeyToEmail(kAccountKeyChild)),
  }));
}

TEST_F(AccountTrackerServiceTest, ChildAccountGraduation) {
  SimulateTokenAvailable(kAccountKeyChild);

  // Set and verify this is a child account.
  SimulateParentalSupervisionCheckComplete(kAccountKeyChild, true);

  AccountInfo info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyChild));
  EXPECT_EQ(info.IsChildAccount(), signin::Tribool::kTrue);
  ReturnFetchResults(GaiaUrls::GetInstance()->oauth_user_info_url(),
                     net::HTTP_OK,
                     GenerateValidTokenInfoResponse(kAccountKeyChild));
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, AccountKeyToAccountId(kAccountKeyChild),
                    AccountKeyToGaiaId(kAccountKeyChild),
                    AccountKeyToEmail(kAccountKeyChild)),
  }));

  // Simulate an update to child account graduation based on capabilities
  // change to trigger `SetIsChildAccount`.
  account_tracker()->SetIsChildAccount(AccountKeyToAccountId(kAccountKeyChild),
                                       false);

  info = account_tracker()->GetAccountInfo(
      AccountKeyToAccountId(kAccountKeyChild));
  EXPECT_EQ(info.IsChildAccount(), signin::Tribool::kFalse);
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, AccountKeyToAccountId(kAccountKeyChild),
                    AccountKeyToGaiaId(kAccountKeyChild),
                    AccountKeyToEmail(kAccountKeyChild)),
  }));

  SimulateTokenRevoked(kAccountKeyChild);
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(REMOVED, AccountKeyToAccountId(kAccountKeyChild),
                    AccountKeyToGaiaId(kAccountKeyChild),
                    AccountKeyToEmail(kAccountKeyChild)),
  }));
}

TEST_F(AccountTrackerServiceTest, RemoveAccountBeforeImageFetchDone) {
  SimulateTokenAvailable(kAccountKeyAlpha);

  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(UPDATED, AccountKeyToAccountId(kAccountKeyAlpha),
                    AccountKeyToGaiaId(kAccountKeyAlpha),
                    AccountKeyToEmail(kAccountKeyAlpha)),
  }));

  SimulateTokenRevoked(kAccountKeyAlpha);
  ReturnAccountImageFetchFailure(kAccountKeyAlpha);
  EXPECT_TRUE(CheckAccountTrackerEvents({
      TrackingEvent(REMOVED, AccountKeyToAccountId(kAccountKeyAlpha),
                    AccountKeyToGaiaId(kAccountKeyAlpha),
                    AccountKeyToEmail(kAccountKeyAlpha)),
  }));
}

TEST_F(AccountTrackerServiceTest, RemoveAccountBeforeCapabilitiesFetched) {
  SimulateTokenAvailable(kAccountKeyAlpha);

  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  SimulateTokenRevoked(kAccountKeyAlpha);
  EXPECT_TRUE(account_fetcher()->AreAllAccountCapabilitiesFetched());

  // Re-add the same account and verify that capabilities can be fetched
  // successfully.
  SimulateTokenAvailable(kAccountKeyAlpha);

  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  ReturnAccountCapabilitiesFetchSuccess(kAccountKeyAlpha);
  EXPECT_TRUE(account_fetcher()->AreAllAccountCapabilitiesFetched());
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_IOS)
TEST_F(AccountTrackerServiceTest, AdvancedProtectionAccountBasic) {
  SimulateTokenAvailable(kAccountKeyAdvancedProtection);
  IssueAccessToken(kAccountKeyAdvancedProtection);

  const CoreAccountId account_id =
      AccountKeyToAccountId(kAccountKeyAdvancedProtection);
  account_tracker()->SetIsAdvancedProtectionAccount(account_id, true);
  AccountInfo info = account_tracker()->GetAccountInfo(account_id);
  EXPECT_TRUE(info.IsUnderAdvancedProtection());

  account_tracker()->SetIsAdvancedProtectionAccount(account_id, false);
  info = account_tracker()->GetAccountInfo(account_id);
  EXPECT_FALSE(info.IsUnderAdvancedProtection());

  SimulateTokenRevoked(kAccountKeyAdvancedProtection);
}
#endif

TEST_F(AccountTrackerServiceTest, CountOfLoadedAccounts_NoAccount) {
  base::HistogramTester tester;
  ResetAccountTracker();

  EXPECT_THAT(
      tester.GetAllSamples("Signin.AccountTracker.CountOfLoadedAccounts"),
      ElementsAre(base::Bucket(0, 1)));
}

TEST_F(AccountTrackerServiceTest, CountOfLoadedAccounts_TwoAccounts) {
#if BUILDFLAG(IS_CHROMEOS)
  prefs()->SetInteger(prefs::kAccountIdMigrationState,
                      AccountTrackerService::MIGRATION_DONE);
#endif

  const std::string email_alpha = AccountKeyToEmail(kAccountKeyAlpha);
  const GaiaId gaia_alpha = AccountKeyToGaiaId(kAccountKeyAlpha);
  const std::string email_beta = AccountKeyToEmail(kAccountKeyBeta);
  const GaiaId gaia_beta = AccountKeyToGaiaId(kAccountKeyBeta);

  ScopedListPrefUpdate update(prefs(), prefs::kAccountInfo);

  update->Append(base::DictValue()
                     .Set("account_id", gaia_alpha.ToString())
                     .Set("email", email_alpha)
                     .Set("gaia", gaia_alpha.ToString()));

  update->Append(base::DictValue()
                     .Set("account_id", gaia_beta.ToString())
                     .Set("email", email_beta)
                     .Set("gaia", gaia_beta.ToString()));

  base::HistogramTester tester;
  ResetAccountTracker();

  EXPECT_THAT(
      tester.GetAllSamples("Signin.AccountTracker.CountOfLoadedAccounts"),
      ElementsAre(base::Bucket(2, 1)));
}

TEST_F(AccountTrackerServiceTest, SaveToPrefs_CapabilityOverridesOverwritten) {
  base::ScopedTempDir scoped_user_data_dir;
  ASSERT_TRUE(scoped_user_data_dir.CreateUniqueTempDir());

  ResetAccountTrackerWithPersistence(scoped_user_data_dir.GetPath());

  // Set an override.
  AccountCapabilities capabilities;
  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.SetCapabilityOverride(
      kCanShowHistorySyncOptInsWithoutMinorModeRestrictionsCapabilityName,
      signin::Tribool::kTrue);

  AccountInfo account_info =
      AccountInfo::Builder(AccountKeyToGaiaId(kAccountKeyAlpha),
                           AccountKeyToEmail(kAccountKeyAlpha))
          .SetAccountId(AccountKeyToAccountId(kAccountKeyAlpha))
          .SetAccountCapabilities(capabilities)
          .Build();

  // Save to prefs.
  SaveToPrefs(account_info);

  // Verify that it is loaded back correctly from prefs.
  ResetAccountTrackerWithPersistence(scoped_user_data_dir.GetPath());
  std::vector<AccountInfo> infos = account_tracker()->GetAccounts();
  ASSERT_EQ(1u, infos.size());
  EXPECT_EQ(
      infos[0]
          .GetAccountCapabilities()
          .can_show_history_sync_opt_ins_without_minor_mode_restrictions(),
      signin::Tribool::kTrue);

  // Clear the overrides.
  AccountCapabilities capabilities_updated;
  AccountInfo account_info_updated =
      AccountInfo::Builder(AccountKeyToGaiaId(kAccountKeyAlpha),
                           AccountKeyToEmail(kAccountKeyAlpha))
          .SetAccountId(AccountKeyToAccountId(kAccountKeyAlpha))
          .SetAccountCapabilities(capabilities_updated)
          .Build();

  // Save to prefs again.
  SaveToPrefs(account_info_updated);

  // Reload and verify that the capability override was cleared.
  ResetAccountTrackerWithPersistence(scoped_user_data_dir.GetPath());
  infos = account_tracker()->GetAccounts();
  ASSERT_EQ(1u, infos.size());
  EXPECT_EQ(
      infos[0]
          .GetAccountCapabilities()
          .can_show_history_sync_opt_ins_without_minor_mode_restrictions(),
      signin::Tribool::kUnknown);

  // Clean up.
  ResetAccountTracker();
  ASSERT_TRUE(scoped_user_data_dir.Delete());
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(AccountTrackerServiceTest, Migrate_CountOfLoadedAccounts_TwoAccounts) {
  const std::string email_alpha = AccountKeyToEmail(kAccountKeyAlpha);
  const GaiaId gaia_alpha = AccountKeyToGaiaId(kAccountKeyAlpha);
  const std::string email_beta = AccountKeyToEmail(kAccountKeyBeta);
  const GaiaId gaia_beta = AccountKeyToGaiaId(kAccountKeyBeta);

  ScopedListPrefUpdate update(prefs(), prefs::kAccountInfo);

  update->Append(base::DictValue()
                     .Set("account_id", email_alpha)
                     .Set("email", email_alpha)
                     .Set("gaia", gaia_alpha.ToString()));

  update->Append(base::DictValue()
                     .Set("account_id", email_beta)
                     .Set("email", email_beta)
                     .Set("gaia", gaia_beta.ToString()));

  base::HistogramTester tester;
  ResetAccountTracker();

  EXPECT_THAT(
      tester.GetAllSamples("Signin.AccountTracker.CountOfLoadedAccounts"),
      ElementsAre(base::Bucket(2, 1)));
}

TEST_F(AccountTrackerServiceTest,
       Migrate_CountOfLoadedAccounts_TwoAccountsOneInvalid) {
  const std::string email_alpha = AccountKeyToEmail(kAccountKeyAlpha);
  const GaiaId gaia_alpha = AccountKeyToGaiaId(kAccountKeyAlpha);
  const std::string email_foobar = AccountKeyToEmail(kAccountKeyFooDotBar);
  const GaiaId gaia_foobar = AccountKeyToGaiaId(kAccountKeyFooDotBar);

  ScopedListPrefUpdate update(prefs(), prefs::kAccountInfo);

  update->Append(base::DictValue()
                     .Set("account_id", email_alpha)
                     .Set("email", email_alpha)
                     .Set("gaia", gaia_alpha.ToString()));

  // This account is invalid because the account_id is a non-canonicalized
  // version of the email.
  update->Append(base::DictValue()
                     .Set("account_id", email_foobar)
                     .Set("email", email_foobar)
                     .Set("gaia", gaia_foobar.ToString()));

  base::HistogramTester tester;
  ResetAccountTracker();

  EXPECT_THAT(
      tester.GetAllSamples("Signin.AccountTracker.CountOfLoadedAccounts"),
      ElementsAre(base::Bucket(1, 1)));
}
#endif

// Tests that synchronously removing the account inside `OnAccountUpdated()`
// across all `AccountTrackerService` update paths does not resurrect the
// removed account in prefs.
TEST_F(AccountTrackerServiceTest, RemoveAccountDuringAccountUpdates) {
  const CoreAccountId account_id = AccountKeyToAccountId(kAccountKeyAlpha);

  // Removal during `SetAccountInfoFromUserInfo()`.
  SimulateTokenAvailable(kAccountKeyAlpha);
  TestRemoveAccountDuringUpdate(
      kAccountKeyAlpha,
      base::BindOnce(&AccountTrackerServiceTest::ReturnAccountInfoFetchSuccess,
                     base::Unretained(this), kAccountKeyAlpha));

  // Removal during `SetAccountCapabilities()`.
  SimulateTokenAvailable(kAccountKeyAlpha);
  ReturnAccountInfoFetchSuccess(kAccountKeyAlpha);
  TestRemoveAccountDuringUpdate(
      kAccountKeyAlpha,
      base::BindOnce(
          &AccountTrackerServiceTest::ReturnAccountCapabilitiesFetchSuccess,
          base::Unretained(this), kAccountKeyAlpha));

  // Removal during `SetCapabilityOverride()`.
  account_tracker()->SeedAccountInfo(AccountKeyToGaiaId(kAccountKeyAlpha),
                                     AccountKeyToEmail(kAccountKeyAlpha));
  TestRemoveAccountDuringUpdate(
      kAccountKeyAlpha,
      base::BindOnce(
          &AccountTrackerService::SetCapabilityOverride,
          base::Unretained(account_tracker()), account_id,
          kCanShowHistorySyncOptInsWithoutMinorModeRestrictionsCapabilityName,
          signin::Tribool::kTrue));

  // Removal during `SetIsChildAccount()`.
  account_tracker()->SeedAccountInfo(AccountKeyToGaiaId(kAccountKeyAlpha),
                                     AccountKeyToEmail(kAccountKeyAlpha));
  TestRemoveAccountDuringUpdate(
      kAccountKeyAlpha,
      base::BindOnce(&AccountTrackerService::SetIsChildAccount,
                     base::Unretained(account_tracker()), account_id, true));

  // Removal during `SetIsAdvancedProtectionAccount()`.
  account_tracker()->SeedAccountInfo(AccountKeyToGaiaId(kAccountKeyAlpha),
                                     AccountKeyToEmail(kAccountKeyAlpha));
  TestRemoveAccountDuringUpdate(
      kAccountKeyAlpha,
      base::BindOnce(&AccountTrackerService::SetIsAdvancedProtectionAccount,
                     base::Unretained(account_tracker()), account_id, true));

  // Removal during `SeedAccountInfo()` with a non-empty avatar image and disk
  // persistence enabled.
  base::ScopedTempDir scoped_user_data_dir;
  ASSERT_TRUE(scoped_user_data_dir.CreateUniqueTempDir());
  ResetAccountTrackerWithPersistence(scoped_user_data_dir.GetPath());
  TestRemoveAccountDuringUpdate(
      kAccountKeyAlpha,
      base::BindOnce(&AccountTrackerServiceTest::SeedAccountWithAvatarImage,
                     base::Unretained(this), kAccountKeyAlpha));
  // Flush the queued `SaveImage` -> `RemoveImage` disk tasks and the
  // `OnAccountImageUpdated()` reply while `account_tracker()` is still alive.
  task_environment_.RunUntilIdle();
  EXPECT_THAT(account_tracker()->GetAccounts(), IsEmpty());
  EXPECT_THAT(prefs()->GetList(prefs::kAccountInfo), IsEmpty());
  EXPECT_FALSE(base::PathExists(GetImagePathFor(account_id)));
  ResetAccountTracker();
  ASSERT_TRUE(scoped_user_data_dir.Delete());
}

#if BUILDFLAG(IS_IOS)
// Tests that `AccountFetcherService` starts a user info fetch and fetches
// capabilities for accounts that are on the device but not in the current
// profile.
TEST_F(AccountTrackerServiceTest,
       TrackAllDeviceAccounts_StartsInfoAndFetchesCapabilitiesForDeviceOnly) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{switches::kTrackAllDeviceAccountsIos,
                            switches::kUseAccountInfoFetcherIos},
      /*disabled_features=*/{});

  const CoreAccountId account_id = AccountKeyToAccountId(kAccountKeyAlpha);
  account_tracker()->SeedAccountInfo(AccountKeyToGaiaId(kAccountKeyAlpha),
                                     AccountKeyToEmail(kAccountKeyAlpha));
  token_service()
      ->GetDelegate()
      ->AsFakeProfileOAuth2TokenServiceDelegateForTesting()
      ->SetAccountsOnDeviceForTesting({account_id});

  EXPECT_FALSE(account_fetcher()->AreAllAccountCapabilitiesFetched());
  // `FakeAccountFetcherFactory` always creates `AccountInfoFetcherGaia`, which
  // cannot complete without a profile refresh token, so only verify that the
  // user info fetch starts here (`AccountInfoFetcherIos` is covered in
  // `account_info_fetcher_ios_unittest.mm`).
  EXPECT_FALSE(account_fetcher()->IsAllUserInfoFetched());

  AccountCapabilities capabilities;
  AccountCapabilitiesTestMutator mutator(&capabilities);
  mutator.SetAllSupportedCapabilities(
      AccountKeyToAccountCapability(kAccountKeyAlpha));
  static_cast<FakeAccountFetcherFactory*>(
      account_fetcher()->GetAccountFetcherFactoryForTest())
      ->CompleteAccountCapabilitiesFetch(account_id, capabilities);

  EXPECT_TRUE(account_fetcher()->AreAllAccountCapabilitiesFetched());
  CheckAccountCapabilities(kAccountKeyAlpha,
                           account_tracker()->GetAccountInfo(account_id));
}

// Tests that revoking a profile refresh token keeps the account tracked when it
// is still present on the device and preserves any in-flight user info and
// capabilities fetches.
TEST_F(AccountTrackerServiceTest,
       TrackAllDeviceAccounts_RevokeRefreshTokenKeepsDeviceAccountTracked) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{switches::kTrackAllDeviceAccountsIos,
                            switches::kUseAccountInfoFetcherIos},
      /*disabled_features=*/{});

  const CoreAccountId account_id = AccountKeyToAccountId(kAccountKeyAlpha);
  account_tracker()->SeedAccountInfo(AccountKeyToGaiaId(kAccountKeyAlpha),
                                     AccountKeyToEmail(kAccountKeyAlpha));
  // Add the account to the device before granting a profile refresh token,
  // matching iOS `AccountProfileMapper` ordering (and avoiding
  // `FakeAccountFetcherFactory`'s GAIA fetcher registering an access-token
  // request that `FakeOAuth2AccessTokenManager` cancels on revocation).
  token_service()
      ->GetDelegate()
      ->AsFakeProfileOAuth2TokenServiceDelegateForTesting()
      ->SetAccountsOnDeviceForTesting({account_id});
  SimulateTokenAvailable(kAccountKeyAlpha);
  ClearAccountTrackerEvents();

  ASSERT_FALSE(account_fetcher()->IsAllUserInfoFetched());
  ASSERT_FALSE(account_fetcher()->AreAllAccountCapabilitiesFetched());

  SimulateTokenRevoked(kAccountKeyAlpha);

  EXPECT_FALSE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_FALSE(account_fetcher()->AreAllAccountCapabilitiesFetched());
  EXPECT_FALSE(account_tracker()->GetAccountInfo(account_id).IsEmpty());
  EXPECT_TRUE(CheckAccountTrackerEvents({}));
}

// Tests that `OnAccountsOnDeviceChanged` refreshes newly added device accounts
// without re-fetching capabilities for accounts whose capabilities are already
// known.
TEST_F(AccountTrackerServiceTest,
       TrackAllDeviceAccounts_OnAccountsOnDeviceChangedRefreshesAccounts) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{switches::kTrackAllDeviceAccountsIos,
                            switches::kUseAccountInfoFetcherIos},
      /*disabled_features=*/{});

  const CoreAccountId alpha_id = AccountKeyToAccountId(kAccountKeyAlpha);
  const CoreAccountId beta_id = AccountKeyToAccountId(kAccountKeyBeta);
  account_tracker()->SeedAccountInfo(AccountKeyToGaiaId(kAccountKeyAlpha),
                                     AccountKeyToEmail(kAccountKeyAlpha));
  auto* fake_delegate =
      token_service()
          ->GetDelegate()
          ->AsFakeProfileOAuth2TokenServiceDelegateForTesting();
  fake_delegate->SetAccountsOnDeviceForTesting({alpha_id});

  EXPECT_FALSE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_FALSE(account_fetcher()->AreAllAccountCapabilitiesFetched());

  auto* fake_factory = static_cast<FakeAccountFetcherFactory*>(
      account_fetcher()->GetAccountFetcherFactoryForTest());
  AccountCapabilities alpha_capabilities;
  AccountCapabilitiesTestMutator(&alpha_capabilities)
      .SetAllSupportedCapabilities(
          AccountKeyToAccountCapability(kAccountKeyAlpha));
  fake_factory->CompleteAccountCapabilitiesFetch(alpha_id, alpha_capabilities);
  account_fetcher()->DestroyFetchers(alpha_id);
  EXPECT_TRUE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_TRUE(account_fetcher()->AreAllAccountCapabilitiesFetched());

  // Adding beta should start user info and capabilities fetches for beta, while
  // skipping capabilities for alpha since its capabilities are already known.
  account_tracker()->SeedAccountInfo(AccountKeyToGaiaId(kAccountKeyBeta),
                                     AccountKeyToEmail(kAccountKeyBeta));
  fake_delegate->SetAccountsOnDeviceForTesting({alpha_id, beta_id});

  EXPECT_FALSE(account_fetcher()->IsAllUserInfoFetched());
  EXPECT_FALSE(account_fetcher()->AreAllAccountCapabilitiesFetched());

  AccountCapabilities beta_capabilities;
  AccountCapabilitiesTestMutator(&beta_capabilities)
      .SetAllSupportedCapabilities(
          AccountKeyToAccountCapability(kAccountKeyBeta));
  fake_factory->CompleteAccountCapabilitiesFetch(beta_id, beta_capabilities);

  EXPECT_TRUE(account_fetcher()->AreAllAccountCapabilitiesFetched());
  CheckAccountCapabilities(kAccountKeyAlpha,
                           account_tracker()->GetAccountInfo(alpha_id));
  CheckAccountCapabilities(kAccountKeyBeta,
                           account_tracker()->GetAccountInfo(beta_id));
}
#endif  // BUILDFLAG(IS_IOS)
