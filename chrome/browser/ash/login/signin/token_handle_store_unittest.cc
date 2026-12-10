// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/login/signin/token_handle_store.h"

#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/byte_size.h"
#include "base/containers/span.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/json/values_util.h"
#include "base/location.h"
#include "base/strings/stringprintf.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_mock_clock_override.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/ui/webui/signin/ash/signin_helper.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chromeos/ash/components/settings/cros_settings.h"
#include "components/account_id/account_id.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/user_manager/fake_user_manager_delegate.h"
#include "components/user_manager/known_user.h"
#include "components/user_manager/test_helper.h"
#include "components/user_manager/user_manager.h"
#include "components/user_manager/user_manager_impl.h"
#include "crypto/obsolete/sha1.h"
#include "google_apis/gaia/gaia_urls.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {

namespace {

constexpr char kFakeToken[] = "fake-token";
constexpr char kFakeOtherToken[] = "fake-other-token";
constexpr char kFakeEmail[] = "fake-email@example.com";
constexpr char kFakeOtherEmail[] = "fake-other-email@example.com";
constexpr GaiaId::Literal kFakeGaiaId("fake-gaia-id");
constexpr GaiaId::Literal kFakeOtherGaiaId("fake-other-gaia-id");
constexpr char kFakeAccessToken[] = "fake-access-token";
constexpr char kFakeRefreshTokenHash[] = "fake-refresh-token-hash";

constexpr char kTokenHandlePref[] = "PasswordTokenHandle";
constexpr char kTokenHandleStatusPref[] = "TokenHandleStatus";
constexpr char kTokenHandleLastCheckedPref[] = "TokenHandleLastChecked";
constexpr char kTokenHandleStatusInvalid[] = "invalid";
constexpr char kTokenHandleStatusValid[] = "valid";
constexpr char kTokenHandleStatusStale[] = "stale";

constexpr char kKnownUsersPref[] = "KnownUsers";

constexpr char kValidTokenInfoResponse[] =
    R"(
      { "email": "%s",
        "user_id": "1234567890",
        "expires_in": %d
      }
   )";
constexpr char kTokenFetchResponse[] =
    R"(
      { "email": "%s",
        "user_id": "1234567890",
        "token_handle": "%s"
      }
   )";

constexpr char kTokenHandleMap[] = "ash.token_handle_map_post_refactoring";

constexpr base::TimeDelta kCacheStatusTime = base::Hours(1);

std::string GetValidTokenInfoResponse(const std::string& email,
                                      int expires_in) {
  return base::StringPrintf(kValidTokenInfoResponse, email, expires_in);
}

std::string GetTokenInfoFetchResponse(const std::string& email,
                                      const std::string& token) {
  return base::StringPrintf(kTokenFetchResponse, email, token);
}

void AssertLastCheckedTimestampWithinTolerance(
    std::unique_ptr<user_manager::KnownUser> known_user,
    const AccountId& account_id,
    base::Time expected_last_checked_timestamp,
    base::TimeDelta tolerance) {
  base::Time actual_last_checked_time =
      base::ValueToTime(
          *known_user->FindPath(account_id, kTokenHandleLastCheckedPref))
          .value();

  EXPECT_NEAR(expected_last_checked_timestamp.InMillisecondsSinceUnixEpoch(),
              actual_last_checked_time.InMillisecondsSinceUnixEpoch(),
              tolerance.InMilliseconds());
}

TestingPrefServiceSimple* local_state() {
  return TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
}

// Enqueues an HTTP response on `request.client` without spinning `RunUntilIdle`
// (unlike `TestURLLoaderFactory::SimulateResponseForPendingRequest`), allowing
// tests to queue multiple Mojo `URLLoaderClient` completions in the same turn.
void EnqueuePendingResponse(
    network::TestURLLoaderFactory::PendingRequest& request,
    std::string_view content,
    net::HttpStatusCode http_status = net::HTTP_OK) {
  mojo::ScopedDataPipeProducerHandle producer_handle;
  mojo::ScopedDataPipeConsumerHandle body;
  ASSERT_EQ(mojo::CreateDataPipe(content.size(), producer_handle, body),
            MOJO_RESULT_OK);
  ASSERT_EQ(producer_handle->WriteAllData(base::as_byte_span(content)),
            MOJO_RESULT_OK);

  network::mojom::URLResponseHeadPtr head =
      network::CreateURLResponseHead(http_status);
  head->mime_type = "text/html";
  request.client->OnReceiveResponse(std::move(head), std::move(body),
                                    std::nullopt);

  network::URLLoaderCompletionStatus status(net::OK);
  status.decoded_body_length = base::ByteSize(content.size());
  request.client->OnComplete(status);
}

}  // namespace

class TokenHandleStoreTest : public ::testing::Test {
 public:
  using TokenValidationFuture =
      base::test::TestFuture<const AccountId&, const std::string&, bool>;

  TokenHandleStoreTest() = default;
  ~TokenHandleStoreTest() override = default;

  std::unique_ptr<TokenHandleStore> CreateTokenHandleStore(
      std::unique_ptr<user_manager::KnownUser> known_user,
      bool user_has_gaia_password = true) {
    auto does_user_have_gaia_password =
        [user_has_gaia_password](
            const AccountId& account_id,
            base::OnceCallback<void(std::optional<bool>)> continuation) {
          std::move(continuation).Run(user_has_gaia_password);
        };
    return std::make_unique<TokenHandleStore>(
        std::move(known_user),
        base::BindLambdaForTesting(std::move(does_user_have_gaia_password)));
  }

  std::unique_ptr<TokenHandleStore> CreateTokenHandleStoreWithAsyncGaiaPassword(
      std::unique_ptr<user_manager::KnownUser> known_user) {
    auto does_user_have_gaia_password =
        [](const AccountId& account_id,
           base::OnceCallback<void(std::optional<bool>)> continuation) {
          base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
              FROM_HERE, base::BindOnce(std::move(continuation), true));
        };
    return std::make_unique<TokenHandleStore>(
        std::move(known_user),
        base::BindLambdaForTesting(std::move(does_user_have_gaia_password)));
  }
};

TEST_F(TokenHandleStoreTest, HasTokenReturnsTrueWhenTokenIsOnDisk) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);
  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  known_user->SetStringPref(account_id, kTokenHandlePref, kFakeToken);
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(known_user));

  bool has_token = token_handle_store->HasToken(account_id);

  EXPECT_EQ(has_token, true);
}

TEST_F(TokenHandleStoreTest, HasTokenReturnsFalseWhenTokenIsEmpty) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);
  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  known_user->SetStringPref(account_id, kTokenHandlePref, std::string());
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(known_user));

  bool has_token = token_handle_store->HasToken(account_id);

  EXPECT_EQ(has_token, false);
}

TEST_F(TokenHandleStoreTest, HasTokenReturnsFalseWhenNoTokenOnDisk) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);
  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(known_user));

  bool has_token = token_handle_store->HasToken(account_id);

  EXPECT_EQ(has_token, false);
}

TEST_F(TokenHandleStoreTest,
       ShouldObtainHandleReturnsTrueIfTokenExsitsAndIsInvalid) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);
  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  known_user->SetStringPref(account_id, kTokenHandlePref, kFakeToken);
  known_user->SetStringPref(account_id, kTokenHandleStatusPref,
                            kTokenHandleStatusInvalid);
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(known_user));

  bool should_obtain_handle =
      token_handle_store->ShouldObtainHandle(account_id);

  EXPECT_EQ(should_obtain_handle, true);
}

TEST_F(TokenHandleStoreTest,
       ShouldObtainHandleReturnsTrueIfTokenExistsAndIsStale) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);
  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  known_user->SetStringPref(account_id, kTokenHandlePref, kFakeToken);
  known_user->SetStringPref(account_id, kTokenHandleStatusPref,
                            kTokenHandleStatusStale);
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(known_user));

  bool should_obtain_handle =
      token_handle_store->ShouldObtainHandle(account_id);

  EXPECT_EQ(should_obtain_handle, true);
}

TEST_F(TokenHandleStoreTest, ShouldObtainHandleReturnsTrueIfTokenDoesNotExist) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);
  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(known_user));

  bool should_obtain_handle =
      token_handle_store->ShouldObtainHandle(account_id);

  EXPECT_EQ(should_obtain_handle, true);
}

TEST_F(TokenHandleStoreTest,
       ShouldObtainHandleReturnsFalseIfTokenExistsAndIsValid) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);
  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  known_user->SetStringPref(account_id, kTokenHandlePref, kFakeToken);
  known_user->SetStringPref(account_id, kTokenHandleStatusPref,
                            kTokenHandleStatusValid);
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(known_user));

  bool should_obtain_handle =
      token_handle_store->ShouldObtainHandle(account_id);

  EXPECT_EQ(should_obtain_handle, false);
}

TEST_F(TokenHandleStoreTest, IsRecentlyCheckedReturnsFalseIfNeverChecked) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);
  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(known_user));

  bool is_recently_checked = token_handle_store->IsRecentlyChecked(account_id);

  EXPECT_EQ(is_recently_checked, false);
}

TEST_F(TokenHandleStoreTest,
       IsRecentlyCheckedReturnsTrueIfWithinCacheStatusTime) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);
  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  base::ScopedMockClockOverride mock_clock;
  known_user->SetPath(account_id, kTokenHandleLastCheckedPref,
                      base::TimeToValue(base::Time::Now()));
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(known_user));
  mock_clock.Advance(kCacheStatusTime - base::Minutes(1));

  bool is_recently_checked = token_handle_store->IsRecentlyChecked(account_id);

  EXPECT_EQ(is_recently_checked, true);
}

TEST_F(TokenHandleStoreTest,
       IsRecentlyCheckedReturnsFalseIfNotWithinCacheStatusTime) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);
  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  base::ScopedMockClockOverride mock_clock;
  known_user->SetPath(account_id, kTokenHandleLastCheckedPref,
                      base::TimeToValue(base::Time::Now()));
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(known_user));
  mock_clock.Advance(kCacheStatusTime * 2);

  bool is_recently_checked = token_handle_store->IsRecentlyChecked(account_id);

  EXPECT_EQ(is_recently_checked, false);
}

TEST_F(TokenHandleStoreTest,
       TokenHandleIsStoredWithCorrectStatusAndLastCheckedTime) {
  AccountId account_id = AccountId::FromUserEmail(kFakeEmail);
  auto injected_known_user =
      std::make_unique<user_manager::KnownUser>(local_state());
  base::ScopedMockClockOverride mock_clock;
  base::Time previous_last_checked = base::Time::Now();
  injected_known_user->SetPath(account_id, kTokenHandleLastCheckedPref,
                               base::TimeToValue(previous_last_checked));
  base::TimeDelta delta = base::Seconds(1);
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(injected_known_user));
  mock_clock.Advance(delta);

  token_handle_store->StoreTokenHandle(account_id, kFakeToken);

  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  EXPECT_EQ(kFakeToken,
            *known_user->FindStringPath(account_id, kTokenHandlePref));
  EXPECT_EQ(kTokenHandleStatusValid,
            *known_user->FindStringPath(account_id, kTokenHandleStatusPref));
  AssertLastCheckedTimestampWithinTolerance(
      std::move(known_user), account_id,
      /*expected_last_checked_timestamp*/ previous_last_checked + delta,
      /*tolerance=*/delta / 2);
}

class TokenHandleStoreIsReauthRequiredTest : public TokenHandleStoreTest {
 public:
  TokenHandleStoreIsReauthRequiredTest() = default;
  ~TokenHandleStoreIsReauthRequiredTest() override = default;

  void SetUp() override {
    account_id_ = AccountId::FromUserEmailGaiaId(kFakeEmail, kFakeGaiaId);
    other_account_id_ =
        AccountId::FromUserEmailGaiaId(kFakeOtherEmail, kFakeOtherGaiaId);
    user_manager::TestHelper::RegisterPersistedUser(*local_state(),
                                                    account_id_);
    user_manager::TestHelper::RegisterPersistedUser(*local_state(),
                                                    other_account_id_);

    cros_settings_ = std::make_unique<ash::CrosSettings>();
    user_manager_ = std::make_unique<user_manager::UserManagerImpl>(
        std::make_unique<user_manager::FakeUserManagerDelegate>(),
        local_state(), cros_settings_.get());

    user_manager_->Initialize();
  }

  void TearDown() override {
    user_manager_->Destroy();
    user_manager_.reset();
    cros_settings_.reset();
  }

  scoped_refptr<network::SharedURLLoaderFactory> GetSharedURLLoaderFactory() {
    return url_loader_factory_.GetSafeWeakWrapper();
  }

  void AddFakeCheckResponseForStatus(TokenHandleChecker::Status status) {
    switch (status) {
      case TokenHandleChecker::Status::kValid:
        AddFakeResponse(
            GetValidTokenInfoResponse(kFakeEmail, /*expires_in=*/1000),
            net::HTTP_OK);
        return;
      case TokenHandleChecker::Status::kInvalid:
        AddFakeResponse(
            GetValidTokenInfoResponse(kFakeEmail, /*expires_in=*/1000),
            net::HTTP_UNAUTHORIZED);
        return;
      case TokenHandleChecker::Status::kExpired:
      // Whether the user signs in with their Gaia password is not part of the
      // tokeninfo response.
      case TokenHandleChecker::Status::kExpiredWithoutGaiaPassword:
        AddFakeResponse(
            GetValidTokenInfoResponse(kFakeEmail, /*expires_in=*/-1),
            net::HTTP_OK);
        return;
      case TokenHandleChecker::Status::kUnknown:
        AddFakeResponse(std::string(), net::HTTP_OK);
        return;
    }
  }

  void AddFakeResponse(const std::string& response,
                       net::HttpStatusCode http_status) {
    url_loader_factory_.AddResponse(
        GaiaUrls::GetInstance()->oauth2_token_info_url().spec(), response,
        http_status);
  }

 protected:
  AccountId account_id_;
  AccountId other_account_id_;
  std::unique_ptr<user_manager::UserManager> user_manager_;
  std::unique_ptr<ash::CrosSettings> cros_settings_;
  network::TestURLLoaderFactory url_loader_factory_;
  base::test::TaskEnvironment task_environment_;
};

TEST_F(TokenHandleStoreIsReauthRequiredTest,
       IsReauthRequiredReturnsFalseIfTokenDoesNotExist) {
  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(known_user));
  TokenValidationFuture future;

  token_handle_store->IsReauthRequired(account_id_, GetSharedURLLoaderFactory(),
                                       future.GetCallback());

  EXPECT_EQ(account_id_, future.Get<AccountId>());
  EXPECT_EQ(std::string(), future.Get<std::string>());
  EXPECT_EQ(false, future.Get<bool>());
}

TEST_F(TokenHandleStoreIsReauthRequiredTest,
       IsReauthRequiredReturnsTrueIfTokenExistsAndInvalid) {
  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  known_user->SetStringPref(account_id_, kTokenHandlePref, kFakeToken);
  AddFakeCheckResponseForStatus(TokenHandleChecker::Status::kInvalid);
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(known_user));
  TokenValidationFuture future;

  token_handle_store->IsReauthRequired(account_id_, GetSharedURLLoaderFactory(),
                                       future.GetCallback());

  EXPECT_EQ(account_id_, future.Get<AccountId>());
  EXPECT_EQ(kFakeToken, future.Get<std::string>());
  EXPECT_EQ(true, future.Get<bool>());
}

TEST_F(TokenHandleStoreIsReauthRequiredTest,
       IsReauthRequiredReturnsFalseIfTokenExistsAndValid) {
  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  known_user->SetStringPref(account_id_, kTokenHandlePref, kFakeToken);
  known_user->SetStringPref(account_id_, kTokenHandleStatusPref,
                            kTokenHandleStatusValid);
  AddFakeCheckResponseForStatus(TokenHandleChecker::Status::kValid);
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(known_user));
  TokenValidationFuture future;

  token_handle_store->IsReauthRequired(account_id_, GetSharedURLLoaderFactory(),
                                       future.GetCallback());

  EXPECT_EQ(account_id_, future.Get<AccountId>());
  EXPECT_EQ(kFakeToken, future.Get<std::string>());
  EXPECT_EQ(false, future.Get<bool>());
}

TEST_F(TokenHandleStoreIsReauthRequiredTest,
       IsReauthRequiredReturnsFalseIfTokenExistsAndStatusUnknown) {
  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  known_user->SetStringPref(account_id_, kTokenHandlePref, kFakeToken);
  known_user->SetStringPref(account_id_, kTokenHandleStatusPref,
                            kTokenHandleStatusValid);
  AddFakeCheckResponseForStatus(TokenHandleChecker::Status::kUnknown);
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(known_user));
  TokenValidationFuture future;

  token_handle_store->IsReauthRequired(account_id_, GetSharedURLLoaderFactory(),
                                       future.GetCallback());

  EXPECT_EQ(account_id_, future.Get<AccountId>());
  EXPECT_EQ(kFakeToken, future.Get<std::string>());
  EXPECT_EQ(false, future.Get<bool>());
}

TEST_F(
    TokenHandleStoreIsReauthRequiredTest,
    IsReauthRequiredReturnsTrueIfUserHasGaiaPasswordAndTokenExistsAndExpired) {
  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  known_user->SetStringPref(account_id_, kTokenHandlePref, kFakeToken);
  known_user->SetStringPref(account_id_, kTokenHandleStatusPref,
                            kTokenHandleStatusValid);
  AddFakeCheckResponseForStatus(TokenHandleChecker::Status::kExpired);
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(known_user));
  TokenValidationFuture future;

  token_handle_store->IsReauthRequired(account_id_, GetSharedURLLoaderFactory(),
                                       future.GetCallback());

  EXPECT_EQ(account_id_, future.Get<AccountId>());
  EXPECT_EQ(kFakeToken, future.Get<std::string>());
  EXPECT_EQ(true, future.Get<bool>());
}

TEST_F(
    TokenHandleStoreIsReauthRequiredTest,
    IsReauthRequiredReturnsFalseIfUserHasNoGaiaPasswordAndTokenExistsAndExpired) {
  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  known_user->SetStringPref(account_id_, kTokenHandlePref, kFakeToken);
  known_user->SetStringPref(account_id_, kTokenHandleStatusPref,
                            kTokenHandleStatusValid);
  AddFakeCheckResponseForStatus(TokenHandleChecker::Status::kExpired);
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(known_user),
                             /*user_has_gaia_password=*/false);
  TokenValidationFuture future;

  token_handle_store->IsReauthRequired(account_id_, GetSharedURLLoaderFactory(),
                                       future.GetCallback());

  EXPECT_EQ(account_id_, future.Get<AccountId>());
  EXPECT_EQ(kFakeToken, future.Get<std::string>());
  EXPECT_EQ(false, future.Get<bool>());
}

TEST_F(TokenHandleStoreIsReauthRequiredTest,
       IsReauthRequiredSetsStatusPrefToInvalidWhenTokenInvalid) {
  auto injected_known_user =
      std::make_unique<user_manager::KnownUser>(local_state());
  injected_known_user->SetStringPref(account_id_, kTokenHandlePref, kFakeToken);
  injected_known_user->SetStringPref(account_id_, kTokenHandleStatusPref,
                                     kTokenHandleStatusValid);
  AddFakeCheckResponseForStatus(TokenHandleChecker::Status::kInvalid);
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(injected_known_user));
  TokenValidationFuture future;

  token_handle_store->IsReauthRequired(account_id_, GetSharedURLLoaderFactory(),
                                       future.GetCallback());

  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  EXPECT_TRUE(future.Wait());
  EXPECT_EQ(kTokenHandleStatusInvalid,
            *known_user->FindStringPath(account_id_, kTokenHandleStatusPref));
}

TEST_F(
    TokenHandleStoreIsReauthRequiredTest,
    IsReauthRequiredSetsStatusPrefToInvalidWhenTokenExpiredAndUserHasGaiaPassword) {
  auto injected_known_user =
      std::make_unique<user_manager::KnownUser>(local_state());
  injected_known_user->SetStringPref(account_id_, kTokenHandlePref, kFakeToken);
  injected_known_user->SetStringPref(account_id_, kTokenHandleStatusPref,
                                     kTokenHandleStatusValid);
  AddFakeCheckResponseForStatus(TokenHandleChecker::Status::kExpired);
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(injected_known_user));
  TokenValidationFuture future;

  token_handle_store->IsReauthRequired(account_id_, GetSharedURLLoaderFactory(),
                                       future.GetCallback());

  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  EXPECT_TRUE(future.Wait());
  EXPECT_EQ(kTokenHandleStatusInvalid,
            *known_user->FindStringPath(account_id_, kTokenHandleStatusPref));
}

TEST_F(TokenHandleStoreIsReauthRequiredTest,
       IsReauthRequiredSetsLastCheckedPrefTimestampWhenStatusIsNotUnknown) {
  base::ScopedMockClockOverride mock_clock;
  base::Time previous_last_checked = base::Time::Now();
  base::TimeDelta delta = base::Seconds(1);
  mock_clock.Advance(delta);
  auto injected_known_user =
      std::make_unique<user_manager::KnownUser>(local_state());
  injected_known_user->SetStringPref(account_id_, kTokenHandlePref, kFakeToken);
  injected_known_user->SetStringPref(account_id_, kTokenHandleStatusPref,
                                     kTokenHandleStatusValid);
  AddFakeCheckResponseForStatus(TokenHandleChecker::Status::kValid);
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(injected_known_user));
  TokenValidationFuture future;

  token_handle_store->IsReauthRequired(account_id_, GetSharedURLLoaderFactory(),
                                       future.GetCallback());

  EXPECT_TRUE(future.Wait());
  AssertLastCheckedTimestampWithinTolerance(
      std::make_unique<user_manager::KnownUser>(local_state()), account_id_,
      /*expected_last_checked_timestamp=*/previous_last_checked + delta,
      /*tolerance=*/delta / 2);
}

TEST_F(TokenHandleStoreIsReauthRequiredTest,
       IsReauthRequiredDoesNotSetLastCheckedPrefTimestampWhenStatusIsUnknown) {
  auto injected_known_user =
      std::make_unique<user_manager::KnownUser>(local_state());
  injected_known_user->SetStringPref(account_id_, kTokenHandlePref, kFakeToken);
  injected_known_user->SetStringPref(account_id_, kTokenHandleStatusPref,
                                     kTokenHandleStatusValid);
  AddFakeCheckResponseForStatus(TokenHandleChecker::Status::kUnknown);
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(injected_known_user));
  TokenValidationFuture future;

  token_handle_store->IsReauthRequired(account_id_, GetSharedURLLoaderFactory(),
                                       future.GetCallback());

  EXPECT_TRUE(future.Wait());
  EXPECT_FALSE(future.Get<bool>());
  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  EXPECT_FALSE(known_user->FindPath(account_id_, kTokenHandleLastCheckedPref));
  EXPECT_EQ(kTokenHandleStatusValid,
            *known_user->FindStringPath(account_id_, kTokenHandleStatusPref));
}

TEST_F(TokenHandleStoreIsReauthRequiredTest,
       ConcurrentIsReauthRequiredRequestsForTheSameAccountIdGetPooled) {
  auto injected_known_user =
      std::make_unique<user_manager::KnownUser>(local_state());
  injected_known_user->SetStringPref(account_id_, kTokenHandlePref, kFakeToken);
  injected_known_user->SetStringPref(account_id_, kTokenHandleStatusPref,
                                     kTokenHandleStatusValid);
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(injected_known_user));
  TokenValidationFuture future1;
  TokenValidationFuture future2;
  const GURL& url = GaiaUrls::GetInstance()->oauth2_token_info_url();

  token_handle_store->IsReauthRequired(account_id_, GetSharedURLLoaderFactory(),
                                       future1.GetCallback());
  url_loader_factory_.WaitForRequest(url);
  token_handle_store->IsReauthRequired(account_id_, GetSharedURLLoaderFactory(),
                                       future2.GetCallback());

  // Reply to the second request, which should reply to both pending concurrent
  // requests.
  url_loader_factory_.SimulateResponseForPendingRequest(
      url.spec(), GetValidTokenInfoResponse(kFakeEmail, /*expires_in=*/1000),
      net::HTTP_OK);

  EXPECT_TRUE(future1.Wait());
  EXPECT_TRUE(future2.Wait());
  EXPECT_EQ(account_id_, future1.Get<AccountId>());
  EXPECT_EQ(kFakeToken, future1.Get<std::string>());
  EXPECT_EQ(false, future1.Get<bool>());
  EXPECT_EQ(account_id_, future2.Get<AccountId>());
  EXPECT_EQ(kFakeToken, future2.Get<std::string>());
  EXPECT_EQ(false, future2.Get<bool>());
}

TEST_F(TokenHandleStoreIsReauthRequiredTest,
       ConcurrentIsReauthRequiredRequestsForDifferentAccountIdsDoNotGetPooled) {
  auto injected_known_user =
      std::make_unique<user_manager::KnownUser>(local_state());
  injected_known_user->SetStringPref(account_id_, kTokenHandlePref, kFakeToken);
  injected_known_user->SetStringPref(account_id_, kTokenHandleStatusPref,
                                     kTokenHandleStatusValid);
  injected_known_user->SetStringPref(other_account_id_, kTokenHandlePref,
                                     kFakeOtherToken);
  injected_known_user->SetStringPref(other_account_id_, kTokenHandlePref,
                                     kFakeOtherToken);
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(injected_known_user));
  TokenValidationFuture future1;
  TokenValidationFuture future2;
  const GURL& url = GaiaUrls::GetInstance()->oauth2_token_info_url();

  token_handle_store->IsReauthRequired(
      other_account_id_, GetSharedURLLoaderFactory(), future1.GetCallback());
  url_loader_factory_.WaitForRequest(url);
  token_handle_store->IsReauthRequired(account_id_, GetSharedURLLoaderFactory(),
                                       future2.GetCallback());

  // Reply to only second request, leaving the first one pending.
  url_loader_factory_.SimulateResponseForPendingRequest(
      url.spec(), GetValidTokenInfoResponse(kFakeEmail, /*expires_in=*/1000),
      net::HTTP_OK, network::TestURLLoaderFactory::kMostRecentMatch);

  EXPECT_TRUE(future2.Wait());
  // As we only replied to the check for `account_id_`, the check for
  // `other_account_id_` should still be pending.
  EXPECT_FALSE(future1.IsReady());
}

TEST_F(TokenHandleStoreIsReauthRequiredTest,
       ReentrantIsReauthRequiredDoesNotDropTheNewlyQueuedCallback) {
  auto injected_known_user =
      std::make_unique<user_manager::KnownUser>(local_state());
  injected_known_user->SetStringPref(account_id_, kTokenHandlePref, kFakeToken);
  injected_known_user->SetStringPref(account_id_, kTokenHandleStatusPref,
                                     kTokenHandleStatusValid);
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStoreWithAsyncGaiaPassword(
          std::move(injected_known_user));
  const GURL& url = GaiaUrls::GetInstance()->oauth2_token_info_url();

  int outer_reply_count = 0;
  TokenValidationFuture reentrant_future;

  token_handle_store->IsReauthRequired(
      account_id_, GetSharedURLLoaderFactory(),
      base::BindLambdaForTesting([&](const AccountId& account_id,
                                     const std::string& token,
                                     bool reauth_required) {
        ++outer_reply_count;
        token_handle_store->IsReauthRequired(account_id_,
                                             GetSharedURLLoaderFactory(),
                                             reentrant_future.GetCallback());
      }));

  url_loader_factory_.WaitForRequest(url);
  url_loader_factory_.SimulateResponseForPendingRequest(
      url.spec(), GetValidTokenInfoResponse(kFakeEmail, /*expires_in=*/1000),
      net::HTTP_OK, network::TestURLLoaderFactory::kMostRecentMatch);
  ASSERT_TRUE(base::test::RunUntil([&]() { return outer_reply_count == 1; }));
  EXPECT_FALSE(reentrant_future.IsReady());

  // Simulate the network response for the re-entrant check. Its checker should
  // remain alive and pending rather than being deleted by the first check.
  url_loader_factory_.WaitForRequest(url);
  url_loader_factory_.SimulateResponseForPendingRequest(
      url.spec(), GetValidTokenInfoResponse(kFakeEmail, /*expires_in=*/1000),
      net::HTTP_OK, network::TestURLLoaderFactory::kMostRecentMatch);

  EXPECT_TRUE(reentrant_future.Wait());
  EXPECT_EQ(account_id_, reentrant_future.Get<AccountId>());
  EXPECT_EQ(kFakeToken, reentrant_future.Get<std::string>());
  EXPECT_FALSE(reentrant_future.Get<bool>());
  EXPECT_EQ(1, outer_reply_count);
}

TEST_F(TokenHandleStoreIsReauthRequiredTest,
       SupersededCheckGaiaPasswordCallbackDoesNotCrash) {
  auto injected_known_user =
      std::make_unique<user_manager::KnownUser>(local_state());
  injected_known_user->SetStringPref(account_id_, kTokenHandlePref, kFakeToken);
  injected_known_user->SetStringPref(account_id_, kTokenHandleStatusPref,
                                     kTokenHandleStatusValid);
  std::deque<base::OnceCallback<void(std::optional<bool>)>>
      gaia_password_callbacks;
  auto token_handle_store = std::make_unique<TokenHandleStore>(
      std::move(injected_known_user),
      base::BindLambdaForTesting(
          [&](const AccountId& account_id,
              base::OnceCallback<void(std::optional<bool>)> continuation) {
            gaia_password_callbacks.push_back(std::move(continuation));
          }));
  const GURL& url = GaiaUrls::GetInstance()->oauth2_token_info_url();
  TokenValidationFuture future1;
  TokenValidationFuture future2;

  // Start the first check and complete its HTTP request as expired so it waits
  // on `does_user_have_gaia_password`.
  token_handle_store->IsReauthRequired(account_id_, GetSharedURLLoaderFactory(),
                                       future1.GetCallback());
  url_loader_factory_.WaitForRequest(url);
  url_loader_factory_.SimulateResponseForPendingRequest(
      url.spec(), GetValidTokenInfoResponse(kFakeEmail, /*expires_in=*/-1));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return gaia_password_callbacks.size() == 1u; }));

  // Start a second check before the first check's Gaia password callback runs,
  // and let it receive its HTTP response. Its completion is still queued once
  // `response_received` resolves.
  token_handle_store->IsReauthRequired(account_id_, GetSharedURLLoaderFactory(),
                                       future2.GetCallback());
  url_loader_factory_.WaitForRequest(url);
  ASSERT_EQ(1u, url_loader_factory_.pending_requests()->size());
  EnqueuePendingResponse(
      (*url_loader_factory_.pending_requests())[0],
      GetValidTokenInfoResponse(kFakeEmail, /*expires_in=*/1000));
  base::test::TestFuture<void> response_received;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, response_received.GetCallback());
  ASSERT_TRUE(response_received.Wait());

  // Complete the superseded first check's Gaia password callback while the
  // second check's completion is queued, then drain the queue. The second
  // check's completion must not crash.
  std::move(gaia_password_callbacks.front()).Run(true);
  gaia_password_callbacks.pop_front();
  base::test::TestFuture<void> pending_tasks_drained;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, pending_tasks_drained.GetCallback());
  EXPECT_TRUE(pending_tasks_drained.Wait());
}

TEST_F(TokenHandleStoreIsReauthRequiredTest,
       SupersededCheckGaiaPasswordCallbackDoesNotResolveNewerCheck) {
  auto injected_known_user =
      std::make_unique<user_manager::KnownUser>(local_state());
  injected_known_user->SetStringPref(account_id_, kTokenHandlePref, kFakeToken);
  injected_known_user->SetStringPref(account_id_, kTokenHandleStatusPref,
                                     kTokenHandleStatusValid);
  std::deque<base::OnceCallback<void(std::optional<bool>)>>
      gaia_password_callbacks;
  auto token_handle_store = std::make_unique<TokenHandleStore>(
      std::move(injected_known_user),
      base::BindLambdaForTesting(
          [&](const AccountId& account_id,
              base::OnceCallback<void(std::optional<bool>)> continuation) {
            gaia_password_callbacks.push_back(std::move(continuation));
          }));
  const GURL& url = GaiaUrls::GetInstance()->oauth2_token_info_url();
  TokenValidationFuture future1;
  TokenValidationFuture future2;

  // Start the first check and complete its HTTP request as expired so it waits
  // on `does_user_have_gaia_password`.
  token_handle_store->IsReauthRequired(account_id_, GetSharedURLLoaderFactory(),
                                       future1.GetCallback());
  url_loader_factory_.WaitForRequest(url);
  url_loader_factory_.SimulateResponseForPendingRequest(
      url.spec(), GetValidTokenInfoResponse(kFakeEmail, /*expires_in=*/-1));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return gaia_password_callbacks.size() == 1u; }));

  // Start a second check before the first check's Gaia password callback runs.
  token_handle_store->IsReauthRequired(account_id_, GetSharedURLLoaderFactory(),
                                       future2.GetCallback());
  url_loader_factory_.WaitForRequest(url);

  // The superseded first check's Gaia password reply must neither resolve the
  // pending callbacks nor cancel the second check.
  std::move(gaia_password_callbacks.front()).Run(true);
  gaia_password_callbacks.pop_front();
  EXPECT_FALSE(future1.IsReady());
  EXPECT_FALSE(future2.IsReady());

  // The second check completes as valid, which does not need a Gaia password
  // lookup, and resolves both callbacks.
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      url.spec(), GetValidTokenInfoResponse(kFakeEmail, /*expires_in=*/1000)));

  EXPECT_TRUE(future1.Wait());
  EXPECT_TRUE(future2.Wait());
  EXPECT_TRUE(gaia_password_callbacks.empty());
  EXPECT_FALSE(future1.Get<bool>());
  EXPECT_FALSE(future2.Get<bool>());
  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  EXPECT_EQ(kTokenHandleStatusValid,
            *known_user->FindStringPath(account_id_, kTokenHandleStatusPref));
}

class TokenHandleStoreMaybeFetchTokenHandleTest
    : public TokenHandleStoreIsReauthRequiredTest {
 public:
  TokenHandleStoreMaybeFetchTokenHandleTest() = default;
  ~TokenHandleStoreMaybeFetchTokenHandleTest() override = default;

  void SetUp() override {
    TokenHandleStoreIsReauthRequiredTest::SetUp();
    token_handle_mapping_store_.registry()->RegisterDictionaryPref(
        /*path=*/kTokenHandleMap);
  }

 protected:
  TestingPrefServiceSimple token_handle_mapping_store_;
};

TEST_F(TokenHandleStoreMaybeFetchTokenHandleTest,
       MaybeFetchTokenHandleExecutesFetchForUserIfTokenHandleDoesNotExist) {
  auto injected_known_user =
      std::make_unique<user_manager::KnownUser>(local_state());
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(injected_known_user));
  AddFakeResponse(GetTokenInfoFetchResponse(kFakeEmail, kFakeOtherToken),
                  net::HTTP_OK);

  token_handle_store->MaybeFetchTokenHandle(
      &token_handle_mapping_store_, GetSharedURLLoaderFactory(), account_id_,
      kFakeAccessToken, kFakeRefreshTokenHash);
  local_state()->user_prefs_store()->WaitUntilValueChanges(kKnownUsersPref);

  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  EXPECT_EQ(kFakeOtherToken,
            *known_user->FindStringPath(account_id_, kTokenHandlePref));
  EXPECT_EQ(kTokenHandleStatusValid,
            *known_user->FindStringPath(account_id_, kTokenHandleStatusPref));
}

TEST_F(TokenHandleStoreMaybeFetchTokenHandleTest,
       MaybeFetchTokenHandleExecutesFetchForUserIfTokenHandleIsStale) {
  auto injected_known_user =
      std::make_unique<user_manager::KnownUser>(local_state());
  injected_known_user->SetStringPref(account_id_, kTokenHandlePref, kFakeToken);
  injected_known_user->SetStringPref(account_id_, kTokenHandleStatusPref,
                                     kTokenHandleStatusStale);
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(injected_known_user));
  AddFakeResponse(GetTokenInfoFetchResponse(kFakeEmail, kFakeOtherToken),
                  net::HTTP_OK);

  token_handle_store->MaybeFetchTokenHandle(
      &token_handle_mapping_store_, GetSharedURLLoaderFactory(), account_id_,
      kFakeAccessToken, kFakeRefreshTokenHash);
  local_state()->user_prefs_store()->WaitUntilValueChanges(kKnownUsersPref);

  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  EXPECT_EQ(kFakeOtherToken,
            *known_user->FindStringPath(account_id_, kTokenHandlePref));
  EXPECT_EQ(kTokenHandleStatusValid,
            *known_user->FindStringPath(account_id_, kTokenHandleStatusPref));
}

TEST_F(TokenHandleStoreMaybeFetchTokenHandleTest,
       FetchCompletingBeforeInFlightCheckDoesNotCrash) {
  auto injected_known_user =
      std::make_unique<user_manager::KnownUser>(local_state());
  injected_known_user->SetStringPref(account_id_, kTokenHandlePref, kFakeToken);
  injected_known_user->SetStringPref(account_id_, kTokenHandleStatusPref,
                                     kTokenHandleStatusValid);
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(injected_known_user));
  const GURL& url = GaiaUrls::GetInstance()->oauth2_token_info_url();
  TokenValidationFuture future;

  token_handle_store->IsReauthRequired(account_id_, GetSharedURLLoaderFactory(),
                                       future.GetCallback());
  url_loader_factory_.WaitForRequest(url);

  token_handle_store->SetTokenHandleStale(account_id_);
  token_handle_store->MaybeFetchTokenHandle(
      &token_handle_mapping_store_, GetSharedURLLoaderFactory(), account_id_,
      kFakeAccessToken, kFakeRefreshTokenHash);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return url_loader_factory_.pending_requests()->size() == 2u; }));

  // Queue both Mojo responses in the same turn (fetch first, then check) so the
  // check's completion task is already queued when `OnFetchToken` retires it.
  EnqueuePendingResponse(
      (*url_loader_factory_.pending_requests())[1],
      GetTokenInfoFetchResponse(kFakeEmail, kFakeOtherToken));
  EnqueuePendingResponse(
      (*url_loader_factory_.pending_requests())[0],
      GetValidTokenInfoResponse(kFakeEmail, /*expires_in=*/1000));

  EXPECT_TRUE(future.Wait());
  base::test::TestFuture<void> pending_tasks_drained;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, pending_tasks_drained.GetCallback());
  EXPECT_TRUE(pending_tasks_drained.Wait());
  EXPECT_EQ(account_id_, future.Get<AccountId>());
  EXPECT_EQ(kFakeOtherToken, future.Get<std::string>());
  EXPECT_FALSE(future.Get<bool>());
}

TEST_F(TokenHandleStoreMaybeFetchTokenHandleTest,
       FetchSupersedesCheckWaitingOnGaiaPasswordWithoutInvalidatingNewToken) {
  auto injected_known_user =
      std::make_unique<user_manager::KnownUser>(local_state());
  injected_known_user->SetStringPref(account_id_, kTokenHandlePref, kFakeToken);
  injected_known_user->SetStringPref(account_id_, kTokenHandleStatusPref,
                                     kTokenHandleStatusValid);
  std::deque<base::OnceCallback<void(std::optional<bool>)>>
      gaia_password_callbacks;
  auto token_handle_store = std::make_unique<TokenHandleStore>(
      std::move(injected_known_user),
      base::BindLambdaForTesting(
          [&](const AccountId& account_id,
              base::OnceCallback<void(std::optional<bool>)> continuation) {
            gaia_password_callbacks.push_back(std::move(continuation));
          }));
  const GURL& url = GaiaUrls::GetInstance()->oauth2_token_info_url();
  TokenValidationFuture future;

  // Start a check for the old token handle and complete its HTTP request as
  // expired while holding `does_user_have_gaia_password` in flight.
  token_handle_store->IsReauthRequired(account_id_, GetSharedURLLoaderFactory(),
                                       future.GetCallback());
  url_loader_factory_.WaitForRequest(url);
  url_loader_factory_.SimulateResponseForPendingRequest(
      url.spec(), GetValidTokenInfoResponse(kFakeEmail, /*expires_in=*/-1));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return gaia_password_callbacks.size() == 1u; }));

  // Mark the handle stale and complete a fetch for a new valid token handle
  // before the old check's Gaia password callback returns.
  token_handle_store->SetTokenHandleStale(account_id_);
  token_handle_store->MaybeFetchTokenHandle(
      &token_handle_mapping_store_, GetSharedURLLoaderFactory(), account_id_,
      kFakeAccessToken, kFakeRefreshTokenHash);
  url_loader_factory_.WaitForRequest(url);
  ASSERT_TRUE(url_loader_factory_.SimulateResponseForPendingRequest(
      url.spec(), GetTokenInfoFetchResponse(kFakeEmail, kFakeOtherToken),
      net::HTTP_OK));

  EXPECT_TRUE(future.Wait());
  std::move(gaia_password_callbacks.front()).Run(true);
  gaia_password_callbacks.pop_front();

  EXPECT_EQ(account_id_, future.Get<AccountId>());
  EXPECT_EQ(kFakeOtherToken, future.Get<std::string>());
  EXPECT_FALSE(future.Get<bool>());
  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  EXPECT_EQ(kFakeOtherToken,
            *known_user->FindStringPath(account_id_, kTokenHandlePref));
  EXPECT_EQ(kTokenHandleStatusValid,
            *known_user->FindStringPath(account_id_, kTokenHandleStatusPref));
}

TEST_F(TokenHandleStoreMaybeFetchTokenHandleTest,
       StaleTokenHandleDefersPendingCheckUntilNewHandleIsFetched) {
  auto injected_known_user =
      std::make_unique<user_manager::KnownUser>(local_state());
  injected_known_user->SetStringPref(account_id_, kTokenHandlePref, kFakeToken);
  injected_known_user->SetStringPref(account_id_, kTokenHandleStatusPref,
                                     kTokenHandleStatusStale);
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(injected_known_user));
  const GURL& url = GaiaUrls::GetInstance()->oauth2_token_info_url();

  int reply_count = 0;
  std::string replied_token;
  bool replied_reauth_required = true;
  token_handle_store->IsReauthRequired(
      account_id_, GetSharedURLLoaderFactory(),
      base::BindLambdaForTesting([&](const AccountId& account_id,
                                     const std::string& token,
                                     bool reauth_required) {
        ++reply_count;
        replied_token = token;
        replied_reauth_required = reauth_required;
      }));

  url_loader_factory_.WaitForRequest(url);
  url_loader_factory_.SimulateResponseForPendingRequest(
      url.spec(), GetValidTokenInfoResponse(kFakeEmail, /*expires_in=*/1000),
      net::HTTP_OK, network::TestURLLoaderFactory::kMostRecentMatch);

  token_handle_store->MaybeFetchTokenHandle(
      &token_handle_mapping_store_, GetSharedURLLoaderFactory(), account_id_,
      kFakeAccessToken, kFakeRefreshTokenHash);
  url_loader_factory_.WaitForRequest(url);
  url_loader_factory_.SimulateResponseForPendingRequest(
      url.spec(), GetTokenInfoFetchResponse(kFakeEmail, kFakeOtherToken),
      net::HTTP_OK, network::TestURLLoaderFactory::kMostRecentMatch);

  ASSERT_TRUE(base::test::RunUntil([&]() { return reply_count == 1; }));
  EXPECT_EQ(kFakeOtherToken, replied_token);
  EXPECT_FALSE(replied_reauth_required);
}

TEST_F(TokenHandleStoreMaybeFetchTokenHandleTest,
       MaybeFetchTokenHandleExecutesFetchForUserIfTokenHandleIsInvalid) {
  auto injected_known_user =
      std::make_unique<user_manager::KnownUser>(local_state());
  injected_known_user->SetStringPref(account_id_, kTokenHandlePref, kFakeToken);
  injected_known_user->SetStringPref(account_id_, kTokenHandleStatusPref,
                                     kTokenHandleStatusInvalid);
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(injected_known_user));
  AddFakeResponse(GetTokenInfoFetchResponse(kFakeEmail, kFakeOtherToken),
                  net::HTTP_OK);

  token_handle_store->MaybeFetchTokenHandle(
      &token_handle_mapping_store_, GetSharedURLLoaderFactory(), account_id_,
      kFakeAccessToken, kFakeRefreshTokenHash);
  local_state()->user_prefs_store()->WaitUntilValueChanges(kKnownUsersPref);

  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  EXPECT_EQ(kFakeOtherToken,
            *known_user->FindStringPath(account_id_, kTokenHandlePref));
  EXPECT_EQ(kTokenHandleStatusValid,
            *known_user->FindStringPath(account_id_, kTokenHandleStatusPref));
}

TEST_F(TokenHandleStoreMaybeFetchTokenHandleTest,
       MaybeFetchTokenHandleDoesNotExecuteFetchIfTokenHandleIsValid) {
  auto injected_known_user =
      std::make_unique<user_manager::KnownUser>(local_state());
  injected_known_user->SetStringPref(account_id_, kTokenHandlePref, kFakeToken);
  injected_known_user->SetStringPref(account_id_, kTokenHandleStatusPref,
                                     kTokenHandleStatusValid);
  std::unique_ptr<TokenHandleStore> token_handle_store =
      CreateTokenHandleStore(std::move(injected_known_user));

  token_handle_store->MaybeFetchTokenHandle(
      &token_handle_mapping_store_, GetSharedURLLoaderFactory(), account_id_,
      kFakeAccessToken, kFakeRefreshTokenHash);

  auto known_user = std::make_unique<user_manager::KnownUser>(local_state());
  EXPECT_EQ(0, url_loader_factory_.NumPending());
  EXPECT_EQ(kFakeToken,
            *known_user->FindStringPath(account_id_, kTokenHandlePref));
  EXPECT_EQ(kTokenHandleStatusValid,
            *known_user->FindStringPath(account_id_, kTokenHandleStatusPref));
}

class TokenHandleStoreHistogramTest
    : public TokenHandleStoreMaybeFetchTokenHandleTest {
 public:
  void SetUp() override {
    TokenHandleStoreMaybeFetchTokenHandleTest::SetUp();
    user_prefs_.registry()->RegisterBooleanPref(
        policy::policy_prefs::kSecondaryGoogleAccountSigninAllowed, true);
  }

  void CreateAndInitializeAccountManager() {
    account_manager_ = std::make_unique<account_manager::AccountManager>();
    EXPECT_TRUE(tmp_dir_.CreateUniqueTempDir());
    base::test::TestFuture<void> initialization_future;
    account_manager_->Initialize(
        tmp_dir_.GetPath(), GetSharedURLLoaderFactory(),
        base::BindRepeating([](base::OnceClosure closure) -> void {
          std::move(closure).Run();
        }),
        initialization_future.GetCallback());
    account_manager_->SetPrefService(&user_prefs_);
    EXPECT_TRUE(initialization_future.Wait());
    EXPECT_TRUE(account_manager_->IsInitialized());
  }

  // Returns a Base16 encoded SHA1 digest of `data`.
  std::string Sha1Digest(const std::string& data) {
    return base::HexEncode(
        crypto::obsolete::Sha1::HashForTesting(base::as_byte_span(data)));
  }

 protected:
  const ::account_manager::AccountKey kGaiaAccountKey = {
      "fake-gaia-id", ::account_manager::AccountType::kGaia};
  TestingPrefServiceSimple user_prefs_;
  std::unique_ptr<account_manager::AccountManager> account_manager_;
  base::ScopedTempDir tmp_dir_;
};

TEST_F(TokenHandleStoreHistogramTest,
       DiagnoseTokenHandleMappingRecordsTrueWhenHashesMatch) {
  base::HistogramTester histogram_tester;
  std::unique_ptr<TokenHandleStore> token_handle_store = CreateTokenHandleStore(
      std::make_unique<user_manager::KnownUser>(local_state()));

  CreateAndInitializeAccountManager();
  account_manager_->UpsertAccount(kGaiaAccountKey, kFakeEmail, kFakeToken);

  base::DictValue token_handle_map_dict;
  token_handle_map_dict.Set(kFakeToken, Sha1Digest(kFakeToken));
  token_handle_mapping_store_.SetDict(kTokenHandleMap,
                                      std::move(token_handle_map_dict));

  token_handle_store->DiagnoseTokenHandleMapping(&token_handle_mapping_store_,
                                                 account_manager_.get(),
                                                 account_id_, kFakeToken);

  histogram_tester.ExpectUniqueSample(
      "Login.IsTokenHandleInSyncWithRefreshTokenPostRefactoring", true, 1);
}

TEST_F(TokenHandleStoreHistogramTest,
       DiagnoseTokenHandleMappingRecordsFlaseWhenHashesDontMatch) {
  base::HistogramTester histogram_tester;
  std::unique_ptr<TokenHandleStore> token_handle_store = CreateTokenHandleStore(
      std::make_unique<user_manager::KnownUser>(local_state()));

  CreateAndInitializeAccountManager();
  account_manager_->UpsertAccount(kGaiaAccountKey, kFakeEmail, kFakeToken);

  base::DictValue token_handle_map_dict;
  token_handle_map_dict.Set(kFakeToken, Sha1Digest(kFakeOtherToken));
  token_handle_mapping_store_.SetDict(kTokenHandleMap,
                                      std::move(token_handle_map_dict));

  token_handle_store->DiagnoseTokenHandleMapping(&token_handle_mapping_store_,
                                                 account_manager_.get(),
                                                 account_id_, kFakeToken);

  histogram_tester.ExpectUniqueSample(
      "Login.IsTokenHandleInSyncWithRefreshTokenPostRefactoring", false, 1);
}

}  // namespace ash
