// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_cookie_synchronizer.h"

#include <string>

#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/test/base/testing_profile.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/test_signin_client.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/signin/public/identity_manager/set_accounts_in_cookie_result.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/storage_partition_config.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_storage_partition.h"
#include "google_apis/gaia/gaia_constants.h"
#include "google_apis/gaia/gaia_urls.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "services/network/test/test_cookie_manager.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "url/gurl.h"

namespace contextual_tasks {

namespace {

constexpr char kTestAccountEmail[] = "user@test.com";

constexpr char kCookieResponseSuccess[] = R"(
    { "status": "OK",
      "cookies":[
        {
          "name":"CookieName",
          "value":"CookieValue",
          "domain":".google.com",
          "path":"/"
        }
      ]
    })";
constexpr char kCookieResponseRetry[] = R"(
    { "status": "RETRY",
      "cookies":[]
    })";
constexpr char kCookieResponseError[] = R"(
    { "status": "ERROR",
      "cookies":[]
    })";

// Returns HTTP request response that will lead to the given `result`.
std::string GetResponseFromResult(signin::SetAccountsInCookieResult result) {
  switch (result) {
    case signin::SetAccountsInCookieResult::kSuccess:
      return kCookieResponseSuccess;
    case signin::SetAccountsInCookieResult::kTransientError:
      return kCookieResponseRetry;
    case signin::SetAccountsInCookieResult::kPersistentError:
      return kCookieResponseError;
  }
}

class ContextualTasksCookieSynchronizerForTest
    : public ContextualTasksCookieSynchronizer {
 public:
  ContextualTasksCookieSynchronizerForTest(
      content::BrowserContext* context,
      signin::IdentityManager* identity_manager,
      content::TestStoragePartition* test_storage_partition)
      : ContextualTasksCookieSynchronizer(context, identity_manager),
        test_storage_partition_(test_storage_partition) {}

  content::StoragePartition* GetStoragePartition() override {
    return test_storage_partition_;
  }

 private:
  raw_ptr<content::TestStoragePartition> test_storage_partition_;
};

// Records `ClearData()` calls, which `content::TestStoragePartition` ignores.
class ClearDataRecordingStoragePartition
    : public content::TestStoragePartition {
 public:
  void ClearData(uint32_t remove_mask,
                 const blink::StorageKey& storage_key,
                 const base::Time begin,
                 const base::Time end,
                 base::OnceClosure callback) override {
    ++clear_data_count_;
    last_remove_mask_ = remove_mask;
    std::move(callback).Run();
  }

  int clear_data_count() const { return clear_data_count_; }
  uint32_t last_remove_mask() const { return last_remove_mask_; }

 private:
  int clear_data_count_ = 0;
  uint32_t last_remove_mask_ = 0;
};

}  // namespace

class ContextualTasksCookieSynchronizerTest : public testing::Test {
 public:
  ContextualTasksCookieSynchronizerTest() = default;
  ~ContextualTasksCookieSynchronizerTest() override = default;

 protected:
  ContextualTasksCookieSynchronizerForTest& cookie_synchronizer() {
    return cookie_synchronizer_;
  }

  // Sets the network response to the given result. Applies to all subsequent
  // network requests.
  void SetResponseForResult(signin::SetAccountsInCookieResult result) {
    test_signin_client_.GetTestURLLoaderFactory()->AddResponse(
        RequestURL().spec(), GetResponseFromResult(result));
  }

  GURL RequestURL() const {
    return GaiaUrls::GetInstance()->oauth_multilogin_url().Resolve(
        base::StringPrintf("?source=%s&reuseCookies=0",
                           "ChromiumBrowsercontextual-tasks"));
  }

  void SetUp() override {
    testing::Test::SetUp();

    test_storage_partition_.set_cookie_manager_for_browser_process(
        &test_cookie_manager_);
    test_storage_partition_.set_url_loader_factory_for_browser_process(
        test_signin_client_.GetTestURLLoaderFactory());

    identity_test_env_.MakePrimaryAccountAvailable(
        kTestAccountEmail, signin::ConsentLevel::kSignin);
    identity_test_env_.SetAutomaticIssueOfAccessTokens(true);

    test_signin_client_.GetTestURLLoaderFactory()->SetInterceptor(
        base::BindLambdaForTesting(
            [&](const network::ResourceRequest& request) {
              LOG(ERROR) << "Requested URL: " << request.url.spec();
              if (request.url == RequestURL()) {
                ++multilogin_request_count_;
              }
            }));
  }

  CoreAccountInfo primary_account() const {
    return identity_test_env_.identity_manager()->GetPrimaryAccountInfo(
        signin::ConsentLevel::kSignin);
  }

  // Marks the cookie jar as fresh, with the primary account signed in on the
  // web if `signed_in` and signed out otherwise.
  void SetPrimaryAccountInCookieJar(bool signed_in) {
    identity_test_env_.SetCookieAccounts(
        {{primary_account().email, primary_account().gaia,
          /*signed_out=*/!signed_in}});
  }

  int multilogin_request_count() const { return multilogin_request_count_; }

  base::TimeDelta kCookieSyncDefaultTimeout =
      ContextualTasksCookieSynchronizer::kCookieSyncDefaultTimeout;
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};

  TestingProfile test_profile_;

  sync_preferences::TestingPrefServiceSyncable prefs_;
  TestSigninClient test_signin_client_{&prefs_};
  signin::IdentityTestEnvironment identity_test_env_{
      /*test_url_loader_factory=*/nullptr, &prefs_, &test_signin_client_};

  ClearDataRecordingStoragePartition test_storage_partition_;
  network::TestCookieManager test_cookie_manager_;

  ContextualTasksCookieSynchronizerForTest cookie_synchronizer_{
      &test_profile_, identity_test_env_.identity_manager(),
      &test_storage_partition_};

 private:
  int multilogin_request_count_ = 0;
};

TEST_F(ContextualTasksCookieSynchronizerTest, AuthSuccess) {
  base::test::TestFuture<void> result;
  SetResponseForResult(signin::SetAccountsInCookieResult::kSuccess);

  cookie_synchronizer().CopyCookiesToWebviewStoragePartition(
      result.GetCallback());
  EXPECT_TRUE(result.Wait());
  EXPECT_EQ(1, multilogin_request_count());
}

TEST_F(ContextualTasksCookieSynchronizerTest,
       AuthSuccessWithPrimaryAccountInCookieJar) {
  SetPrimaryAccountInCookieJar(/*signed_in=*/true);
  base::test::TestFuture<void> result;
  SetResponseForResult(signin::SetAccountsInCookieResult::kSuccess);

  cookie_synchronizer().CopyCookiesToWebviewStoragePartition(
      result.GetCallback());
  EXPECT_TRUE(result.Wait());
  EXPECT_EQ(1, multilogin_request_count());
}

TEST_F(ContextualTasksCookieSynchronizerTest,
       DoesNotSyncWhenPrimaryAccountSignedOutOfWeb) {
  // The primary account is still signed in to the browser with a valid refresh
  // token, but no longer signed in on the web.
  SetPrimaryAccountInCookieJar(/*signed_in=*/false);
  base::test::TestFuture<void> result;
  SetResponseForResult(signin::SetAccountsInCookieResult::kSuccess);

  cookie_synchronizer().CopyCookiesToWebviewStoragePartition(
      result.GetCallback());
  EXPECT_TRUE(result.Wait());
  EXPECT_EQ(0, multilogin_request_count());
}

TEST_F(ContextualTasksCookieSynchronizerTest,
       DoesNotSyncWhenCredentialsAreInvalid) {
  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      primary_account().account_id,
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  base::test::TestFuture<void> result;
  SetResponseForResult(signin::SetAccountsInCookieResult::kSuccess);

  cookie_synchronizer().CopyCookiesToWebviewStoragePartition(
      result.GetCallback());
  EXPECT_TRUE(result.Wait());
  EXPECT_EQ(0, multilogin_request_count());
}

TEST_F(ContextualTasksCookieSynchronizerTest, AuthPersistentFailure) {
  base::test::TestFuture<void> result;
  SetResponseForResult(signin::SetAccountsInCookieResult::kPersistentError);

  cookie_synchronizer().CopyCookiesToWebviewStoragePartition(
      result.GetCallback());
  EXPECT_TRUE(result.Wait());
}

TEST_F(ContextualTasksCookieSynchronizerTest, AuthTransientSuccessOnRetry) {
  // This test verifies that OAuthMultiloginHelper performs retries for us.
  base::test::TestFuture<void> result;

  int request_count = 0;
  test_signin_client_.GetTestURLLoaderFactory()->SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        if (request.url != RequestURL()) {
          return;
        }
        SetResponseForResult(
            request_count++ == 0
                ? signin::SetAccountsInCookieResult::kTransientError
                : signin::SetAccountsInCookieResult::kSuccess);
      }));

  cookie_synchronizer().CopyCookiesToWebviewStoragePartition(
      result.GetCallback());
  EXPECT_TRUE(result.Wait());
}

TEST_F(ContextualTasksCookieSynchronizerTest, AuthTransientFailure_MaxRetry) {
  base::test::TestFuture<void> result;
  SetResponseForResult(signin::SetAccountsInCookieResult::kTransientError);

  cookie_synchronizer().CopyCookiesToWebviewStoragePartition(
      result.GetCallback());
  EXPECT_TRUE(result.Wait());
}

TEST_F(ContextualTasksCookieSynchronizerTest, FailsOnTimeOut) {
  base::test::TestFuture<void> result;
  cookie_synchronizer().CopyCookiesToWebviewStoragePartition(
      result.GetCallback());

  task_environment_.FastForwardBy(kCookieSyncDefaultTimeout -
                                  base::Milliseconds(10));
  EXPECT_FALSE(result.IsReady());
  task_environment_.FastForwardBy(base::Milliseconds(10));
  EXPECT_TRUE(result.Wait());
}

TEST_F(ContextualTasksCookieSynchronizerTest, WorksAfterTimeout) {
  base::test::TestFuture<void> result;
  cookie_synchronizer().CopyCookiesToWebviewStoragePartition(
      result.GetCallback());

  task_environment_.FastForwardBy(kCookieSyncDefaultTimeout);
  EXPECT_TRUE(result.Wait());

  base::test::TestFuture<void> result2;
  SetResponseForResult(signin::SetAccountsInCookieResult::kSuccess);

  cookie_synchronizer().CopyCookiesToWebviewStoragePartition(
      result2.GetCallback());

  EXPECT_TRUE(result2.Wait());
}

TEST_F(ContextualTasksCookieSynchronizerTest, NullIdentityManagerDoesNotCrash) {
  ContextualTasksCookieSynchronizerForTest synchronizer_with_null_identity(
      &test_profile_, /*identity_manager=*/nullptr, &test_storage_partition_);

  base::test::TestFuture<void> result;
  synchronizer_with_null_identity.CopyCookiesToWebviewStoragePartition(
      result.GetCallback());

  EXPECT_TRUE(result.Wait());
}

TEST_F(ContextualTasksCookieSynchronizerTest, ClearCookies) {
  base::test::TestFuture<void> result;
  cookie_synchronizer().ClearCookiesFromWebviewStoragePartition(
      result.GetCallback());
  EXPECT_TRUE(result.Wait());
  EXPECT_EQ(1, test_storage_partition_.clear_data_count());
  EXPECT_EQ(
      content::StoragePartition::REMOVE_DATA_MASK_COOKIES |
          content::StoragePartition::REMOVE_DATA_MASK_DEVICE_BOUND_SESSIONS,
      test_storage_partition_.last_remove_mask());
}

TEST_F(ContextualTasksCookieSynchronizerTest, ClearCookiesAbortsInFlightSync) {
  // Start a sync that never gets a response.
  base::test::TestFuture<void> sync_result;
  cookie_synchronizer().CopyCookiesToWebviewStoragePartition(
      sync_result.GetCallback());
  EXPECT_FALSE(sync_result.IsReady());

  // Clearing the cookies completes the pending sync without waiting for it.
  base::test::TestFuture<void> clear_result;
  cookie_synchronizer().ClearCookiesFromWebviewStoragePartition(
      clear_result.GetCallback());
  EXPECT_TRUE(clear_result.Wait());
  EXPECT_TRUE(sync_result.IsReady());
  EXPECT_EQ(1, test_storage_partition_.clear_data_count());

  // A later sync still works.
  base::test::TestFuture<void> result2;
  SetResponseForResult(signin::SetAccountsInCookieResult::kSuccess);
  cookie_synchronizer().CopyCookiesToWebviewStoragePartition(
      result2.GetCallback());
  EXPECT_TRUE(result2.Wait());
}
}  // namespace contextual_tasks
