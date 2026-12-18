// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/internal/identity_manager/account_capabilities_fetcher.h"

#include <optional>
#include <string_view>

#include "base/containers/span.h"
#include "base/notreached.h"
#include "base/strings/stringprintf.h"
#include "base/strings/to_string.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/task_environment.h"
#include "components/signin/internal/identity_manager/account_capabilities_constants.h"
#include "components/signin/public/identity_manager/account_capabilities.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "google_apis/gaia/core_account_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include <jni.h>

#include "components/signin/internal/identity_manager/account_capabilities_fetcher_android.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "components/signin/public/android/test_support_jni_headers/AccountCapabilitiesFetcherTestUtil_jni.h"
#else

#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/internal/identity_manager/account_capabilities_fetcher_gaia.h"
#include "components/signin/internal/identity_manager/fake_profile_oauth2_token_service.h"
#include "google_apis/gaia/gaia_urls.h"
#include "google_apis/gaia/oauth2_access_token_consumer.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace {

using ::testing::_;
using ::testing::Eq;

CoreAccountInfo GetTestAccountInfoByEmail(const std::string& email) {
  CoreAccountInfo result;
  result.email = email;
  result.gaia = signin::GetTestGaiaIdForEmail(email);
  result.account_id = CoreAccountId::FromGaiaId(result.gaia);
  return result;
}

#if BUILDFLAG(IS_ANDROID)
class TestSupportAndroid {
 public:
  TestSupportAndroid() {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    jni_zero::ScopedJavaLocalRef<jobject> java_ref =
        signin::Java_AccountCapabilitiesFetcherTestUtil_Constructor(env);
    java_test_util_ref_.Reset(env, java_ref);
  }

  ~TestSupportAndroid() {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    signin::Java_AccountCapabilitiesFetcherTestUtil_destroy(
        env, java_test_util_ref_);
  }

  void AddAccount(const CoreAccountInfo& account_info) {
    signin::Java_AccountCapabilitiesFetcherTestUtil_expectAccount(
        jni_zero::AttachCurrentThread(), java_test_util_ref_, account_info);
  }

  std::unique_ptr<AccountCapabilitiesFetcher> CreateFetcher(
      const CoreAccountInfo& account_info,
      AccountCapabilitiesFetcher::FetchPriority fetch_priority,
      AccountCapabilitiesFetcher::OnSomeCapabilitiesFetchedCallback
          on_some_capabilities_fetched_callback,
      AccountCapabilitiesFetcher::OnAllFetchesCompleteCallback
          on_all_fetches_complete_callback) {
    return std::make_unique<AccountCapabilitiesFetcherAndroid>(
        account_info, fetch_priority,
        std::move(on_some_capabilities_fetched_callback),
        std::move(on_all_fetches_complete_callback));
  }

  void ReturnAccountCapabilitiesFetchSuccess(
      const CoreAccountInfo& account_info,
      bool capability_value) {
    AccountCapabilities capabilities;
    AccountCapabilitiesTestMutator mutator(&capabilities);
    mutator.SetAllSupportedCapabilities(capability_value);
    ReturnFetchResults(account_info, capabilities);
  }

  void ReturnAccountCapabilitiesFetchPartialSuccess(
      const CoreAccountInfo& account_info,
      base::span<const std::string_view> capability_names,
      bool capability_value) {
    AccountCapabilities capabilities;
    AccountCapabilitiesTestMutator mutator(&capabilities);
    for (std::string_view name : capability_names) {
      mutator.SetCapability(std::string(name), capability_value);
    }
    ReturnFetchResults(account_info, capabilities);
  }

  void ReturnAccountCapabilitiesFetchFailure(
      const CoreAccountInfo& account_info) {
    // Return an empty `AccountCapabilities` object.
    ReturnFetchResults(account_info, AccountCapabilities());
  }

  void SimulateIssueAccessTokenPersistentError(
      const CoreAccountInfo& account_info) {
    NOTREACHED();
  }

 private:
  void ReturnFetchResults(const CoreAccountInfo& account_info,
                          const AccountCapabilities& capabilities) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    signin::Java_AccountCapabilitiesFetcherTestUtil_returnCapabilities(
        env, java_test_util_ref_, account_info,
        capabilities.ConvertToJavaAccountCapabilities(env));
  }

  jni_zero::ScopedJavaGlobalRef<jobject> java_test_util_ref_;
};

using TestSupport = TestSupportAndroid;
#else
using TokenResponseBuilder = OAuth2AccessTokenConsumer::TokenResponse::Builder;

const char kAccountCapabilitiesResponseFormat[] =
    R"({"accountCapabilities": [%s]})";

const char kSingleCapabilityResponseFormat[] =
    R"({"name": "%.*s", "booleanValue": %s})";

const char kCapabilityParamName[] = "names=";

std::string GenerateValidAccountCapabilitiesResponse(
    base::span<const std::string_view> capability_names,
    bool capability_value) {
  std::vector<std::string> dict_array;
  for (std::string_view name : capability_names) {
    dict_array.push_back(base::StringPrintf(kSingleCapabilityResponseFormat,
                                            name.size(), name.data(),
                                            base::ToString(capability_value)));
  }
  return base::StringPrintf(kAccountCapabilitiesResponseFormat,
                            base::JoinString(dict_array, ",").c_str());
}

void VerifyAccountCapabilitiesRequest(const network::ResourceRequest& request) {
  EXPECT_EQ(request.url,
            GaiaUrls::GetInstance()->account_capabilities_batch_get_url());
  EXPECT_EQ(request.method, "POST");
  EXPECT_EQ(request.headers.GetHeader("X-HTTP-Method-Override"), "GET");

  std::string request_body = network::GetUploadData(request);
  // The request body should look like:
  // "names=Name1&names=Name2&names=Name3"
  std::vector<std::string_view> requested_capabilities = base::SplitStringPiece(
      request_body, "&", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  for (auto& name : requested_capabilities) {
    EXPECT_TRUE(base::StartsWith(name, kCapabilityParamName));
    name = name.substr(std::strlen(kCapabilityParamName));
  }
  EXPECT_THAT(requested_capabilities,
              ::testing::ContainerEq(AccountCapabilitiesTestMutator::
                                         GetSupportedAccountCapabilityNames()));
}

class TestSupportGaia {
 public:
  TestSupportGaia() : fake_oauth2_token_service_(&pref_service_) {
    ProfileOAuth2TokenService::RegisterProfilePrefs(pref_service_.registry());
  }

  void AddAccount(const CoreAccountInfo& account_info) {
    const CoreAccountId& account_id = account_info.account_id;
    fake_oauth2_token_service_.UpdateCredentials(
        account_id, base::StringPrintf("fake-refresh-token-%s",
                                       account_id.ToString().c_str()));
  }

  std::unique_ptr<AccountCapabilitiesFetcher> CreateFetcher(
      const CoreAccountInfo& account_info,
      AccountCapabilitiesFetcher::FetchPriority fetch_priority,
      AccountCapabilitiesFetcher::OnSomeCapabilitiesFetchedCallback
          on_some_capabilities_fetched_callback,
      AccountCapabilitiesFetcher::OnAllFetchesCompleteCallback
          on_all_fetches_complete_callback) {
    return std::make_unique<AccountCapabilitiesFetcherGaia>(
        &fake_oauth2_token_service_,
        test_url_loader_factory_.GetSafeWeakWrapper(), account_info,
        fetch_priority, std::move(on_some_capabilities_fetched_callback),
        std::move(on_all_fetches_complete_callback));
  }

  void ReturnAccountCapabilitiesFetchSuccess(
      const CoreAccountInfo& account_info,
      bool capability_value) {
    IssueAccessToken(account_info.account_id);
    ReturnFetchResults(
        GetAccountCapabilitiesUrl(), net::HTTP_OK,
        GenerateValidAccountCapabilitiesResponse(
            AccountCapabilitiesTestMutator::
                GetSupportedAccountCapabilityNames(),
            capability_value));
  }

  void ReturnAccountCapabilitiesFetchPartialSuccess(
      const CoreAccountInfo& account_info,
      base::span<const std::string_view> capability_names,
      bool capability_value) {
    IssueAccessToken(account_info.account_id);
    ReturnFetchResults(
        GetAccountCapabilitiesUrl(), net::HTTP_OK,
        GenerateValidAccountCapabilitiesResponse(capability_names,
                                                 capability_value));
  }

  void ReturnAccountCapabilitiesFetchFailure(
      const CoreAccountInfo& account_info) {
    IssueAccessToken(account_info.account_id);
    ReturnFetchResults(GetAccountCapabilitiesUrl(), net::HTTP_BAD_REQUEST,
                       std::string());
  }

  void SimulateIssueAccessTokenPersistentError(
      const CoreAccountInfo& account_info) {
    fake_oauth2_token_service_.IssueErrorForAllPendingRequestsForAccount(
        account_info.account_id,
        GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
            GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN));
  }

 private:
  GURL GetAccountCapabilitiesUrl() {
    return GaiaUrls::GetInstance()->account_capabilities_batch_get_url();
  }

  void ReturnFetchResults(const GURL& url,
                          net::HttpStatusCode response_code,
                          const std::string& response_string) {
    EXPECT_TRUE(test_url_loader_factory_.IsPending(url.spec()));

    // It's possible for multiple requests to be pending. Respond to all of
    // them.
    while (test_url_loader_factory_.IsPending(url.spec())) {
      VerifyAccountCapabilitiesRequest(
          test_url_loader_factory_.GetPendingRequest(/*index=*/0)->request);
      test_url_loader_factory_.SimulateResponseForPendingRequest(
          url, network::URLLoaderCompletionStatus(net::OK),
          network::CreateURLResponseHead(response_code), response_string,
          network::TestURLLoaderFactory::kMostRecentMatch);
    }
  }

  void IssueAccessToken(const CoreAccountId& account_id) {
    fake_oauth2_token_service_.IssueAllTokensForAccount(
        account_id, TokenResponseBuilder()
                        .WithAccessToken(base::StringPrintf(
                            "access_token-%s", account_id.ToString().c_str()))
                        .WithExpirationTime(base::Time::Max())
                        .build());
  }

  TestingPrefServiceSimple pref_service_;
  FakeProfileOAuth2TokenService fake_oauth2_token_service_;
  network::TestURLLoaderFactory test_url_loader_factory_;
};

using TestSupport = TestSupportGaia;
#endif

}  // namespace

class AccountCapabilitiesFetcherTest : public ::testing::Test {
 public:
  AccountCapabilitiesFetcherTest() = default;

  void SetUp() override { test_support_.AddAccount(account_info()); }

  std::unique_ptr<AccountCapabilitiesFetcher> CreateFetcher(
      AccountCapabilitiesFetcher::OnSomeCapabilitiesFetchedCallback
          on_some_capabilities_fetched_callback,
      AccountCapabilitiesFetcher::OnAllFetchesCompleteCallback
          on_all_fetches_complete_callback,
      AccountCapabilitiesFetcher::FetchPriority priority =
          AccountCapabilitiesFetcher::FetchPriority::kForeground) {
    return test_support_.CreateFetcher(
        account_info(), priority,
        std::move(on_some_capabilities_fetched_callback),
        std::move(on_all_fetches_complete_callback));
  }

  void ReturnAccountCapabilitiesFetchSuccess(bool capability_value) {
    test_support_.ReturnAccountCapabilitiesFetchSuccess(account_info(),
                                                        capability_value);
  }

  void ReturnAccountCapabilitiesFetchPartialSuccess(
      base::span<const std::string_view> capability_names,
      bool capability_value) {
    test_support_.ReturnAccountCapabilitiesFetchPartialSuccess(
        account_info(), capability_names, capability_value);
  }

  void ReturnAccountCapabilitiesFetchFailure() {
    test_support_.ReturnAccountCapabilitiesFetchFailure(account_info());
  }

  void SimulateIssueAccessTokenPersistentError() {
    test_support_.SimulateIssueAccessTokenPersistentError(account_info());
  }

  const CoreAccountInfo& account_info() { return account_info_; }
  const CoreAccountId& account_id() { return account_info_.account_id; }

 private:
  base::test::TaskEnvironment task_environment_;
  CoreAccountInfo account_info_ = GetTestAccountInfoByEmail("test@gmail.com");
  TestSupport test_support_;
};

TEST_F(AccountCapabilitiesFetcherTest, Success_True) {
  base::MockCallback<
      AccountCapabilitiesFetcher::OnSomeCapabilitiesFetchedCallback>
      on_some_capabilities_fetched_callback;
  base::MockCallback<AccountCapabilitiesFetcher::OnAllFetchesCompleteCallback>
      on_all_fetches_complete_callback;
  std::unique_ptr<AccountCapabilitiesFetcher> fetcher =
      CreateFetcher(on_some_capabilities_fetched_callback.Get(),
                    on_all_fetches_complete_callback.Get());
  AccountCapabilities expected_capabilities;
  AccountCapabilitiesTestMutator mutator(&expected_capabilities);
  mutator.SetAllSupportedCapabilities(true);
  base::HistogramTester tester;

  fetcher->Start();
  EXPECT_CALL(on_some_capabilities_fetched_callback,
              Run(account_id(), Eq(expected_capabilities)));
  EXPECT_CALL(on_all_fetches_complete_callback, Run(account_id()));
  ReturnAccountCapabilitiesFetchSuccess(true);

#if !BUILDFLAG(IS_ANDROID)
  tester.ExpectTotalCount(
      "Signin.AccountCapabilities.Foreground.FetchDuration.Success", 1);
  tester.ExpectTotalCount(
      "Signin.AccountCapabilities.Foreground.FetchDuration.Failure", 0);
  tester.ExpectUniqueSample(
      "Signin.AccountCapabilities.Foreground.FetchResult",
      AccountCapabilitiesFetcherGaia::FetchResult::kSuccess, 1);
#endif  // !BUILDFLAG(IS_ANDROID)
}

TEST_F(AccountCapabilitiesFetcherTest, Success_True_Background) {
  base::MockCallback<
      AccountCapabilitiesFetcher::OnSomeCapabilitiesFetchedCallback>
      on_some_capabilities_fetched_callback;
  base::MockCallback<AccountCapabilitiesFetcher::OnAllFetchesCompleteCallback>
      on_all_fetches_complete_callback;
  std::unique_ptr<AccountCapabilitiesFetcher> fetcher =
      CreateFetcher(on_some_capabilities_fetched_callback.Get(),
                    on_all_fetches_complete_callback.Get(),
                    AccountCapabilitiesFetcher::FetchPriority::kBackground);
  AccountCapabilities expected_capabilities;
  AccountCapabilitiesTestMutator mutator(&expected_capabilities);
  mutator.SetAllSupportedCapabilities(true);
  base::HistogramTester tester;

  fetcher->Start();
  EXPECT_CALL(on_some_capabilities_fetched_callback,
              Run(account_id(), Eq(expected_capabilities)));
  EXPECT_CALL(on_all_fetches_complete_callback, Run(account_id()));
  ReturnAccountCapabilitiesFetchSuccess(true);

#if !BUILDFLAG(IS_ANDROID)
  tester.ExpectTotalCount(
      "Signin.AccountCapabilities.Background.FetchDuration.Success", 1);
  tester.ExpectTotalCount(
      "Signin.AccountCapabilities.Background.FetchDuration.Failure", 0);
  tester.ExpectUniqueSample(
      "Signin.AccountCapabilities.Background.FetchResult",
      AccountCapabilitiesFetcherGaia::FetchResult::kSuccess, 1);
#endif  // !BUILDFLAG(IS_ANDROID)
}

TEST_F(AccountCapabilitiesFetcherTest, Success_False) {
  base::MockCallback<
      AccountCapabilitiesFetcher::OnSomeCapabilitiesFetchedCallback>
      on_some_capabilities_fetched_callback;
  base::MockCallback<AccountCapabilitiesFetcher::OnAllFetchesCompleteCallback>
      on_all_fetches_complete_callback;
  std::unique_ptr<AccountCapabilitiesFetcher> fetcher =
      CreateFetcher(on_some_capabilities_fetched_callback.Get(),
                    on_all_fetches_complete_callback.Get());
  AccountCapabilities expected_capabilities;
  AccountCapabilitiesTestMutator mutator(&expected_capabilities);
  mutator.SetAllSupportedCapabilities(false);

  fetcher->Start();
  EXPECT_CALL(on_some_capabilities_fetched_callback,
              Run(account_id(), Eq(expected_capabilities)));
  EXPECT_CALL(on_all_fetches_complete_callback, Run(account_id()));
  ReturnAccountCapabilitiesFetchSuccess(false);
}

TEST_F(AccountCapabilitiesFetcherTest, PartialSuccess) {
  base::MockCallback<
      AccountCapabilitiesFetcher::OnSomeCapabilitiesFetchedCallback>
      on_some_capabilities_fetched_callback;
  base::MockCallback<AccountCapabilitiesFetcher::OnAllFetchesCompleteCallback>
      on_all_fetches_complete_callback;
  std::unique_ptr<AccountCapabilitiesFetcher> fetcher =
      CreateFetcher(on_some_capabilities_fetched_callback.Get(),
                    on_all_fetches_complete_callback.Get());
  AccountCapabilities expected_capabilities;
  AccountCapabilitiesTestMutator mutator(&expected_capabilities);
  mutator.set_can_fetch_family_member_info(true);
  base::HistogramTester tester;

  fetcher->Start();
  EXPECT_CALL(on_some_capabilities_fetched_callback,
              Run(account_id(), Eq(expected_capabilities)));
  EXPECT_CALL(on_all_fetches_complete_callback, Run(account_id()));
  ReturnAccountCapabilitiesFetchPartialSuccess(
      {kCanFetchFamilyMemberInfoCapabilityName}, true);

#if !BUILDFLAG(IS_ANDROID)
  tester.ExpectTotalCount(
      "Signin.AccountCapabilities.Foreground.FetchDuration.Success", 1);
  tester.ExpectTotalCount(
      "Signin.AccountCapabilities.Foreground.FetchDuration.Failure", 0);
  tester.ExpectUniqueSample(
      "Signin.AccountCapabilities.Foreground.FetchResult",
      AccountCapabilitiesFetcherGaia::FetchResult::kPartialSuccess, 1);
#endif  // !BUILDFLAG(IS_ANDROID)
}

TEST_F(AccountCapabilitiesFetcherTest, FetchFailure) {
  base::MockCallback<
      AccountCapabilitiesFetcher::OnSomeCapabilitiesFetchedCallback>
      on_some_capabilities_fetched_callback;
  base::MockCallback<AccountCapabilitiesFetcher::OnAllFetchesCompleteCallback>
      on_all_fetches_complete_callback;
  std::unique_ptr<AccountCapabilitiesFetcher> fetcher =
      CreateFetcher(on_some_capabilities_fetched_callback.Get(),
                    on_all_fetches_complete_callback.Get());
  base::HistogramTester tester;

  fetcher->Start();
#if BUILDFLAG(IS_ANDROID)
  // Android never returns std::nullopt even if the fetcher has failed to get
  // all capabilities.
  AccountCapabilities expected_capabilities;
  EXPECT_CALL(on_some_capabilities_fetched_callback,
              Run(account_id(), Eq(expected_capabilities)));
#else
  EXPECT_CALL(on_some_capabilities_fetched_callback, Run(_, _)).Times(0);
#endif
  EXPECT_CALL(on_all_fetches_complete_callback, Run(account_id()));
  ReturnAccountCapabilitiesFetchFailure();

#if !BUILDFLAG(IS_ANDROID)
  tester.ExpectTotalCount(
      "Signin.AccountCapabilities.Foreground.FetchDuration.Success", 0);
  tester.ExpectTotalCount(
      "Signin.AccountCapabilities.Foreground.FetchDuration.Failure", 1);
  tester.ExpectUniqueSample(
      "Signin.AccountCapabilities.Foreground.FetchResult",
      AccountCapabilitiesFetcherGaia::FetchResult::kOAuthError, 1);
#endif  // !BUILDFLAG(IS_ANDROID)
}

// Exclude Android because `AccountCapabilitiesFetcherAndroid` doesn't request
// an access token.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(AccountCapabilitiesFetcherTest, TokenFailure) {
  base::MockCallback<
      AccountCapabilitiesFetcher::OnSomeCapabilitiesFetchedCallback>
      on_some_capabilities_fetched_callback;
  base::MockCallback<AccountCapabilitiesFetcher::OnAllFetchesCompleteCallback>
      on_all_fetches_complete_callback;
  std::unique_ptr<AccountCapabilitiesFetcher> fetcher =
      CreateFetcher(on_some_capabilities_fetched_callback.Get(),
                    on_all_fetches_complete_callback.Get());
  base::HistogramTester tester;

  fetcher->Start();
  EXPECT_CALL(on_some_capabilities_fetched_callback, Run(_, _)).Times(0);
  EXPECT_CALL(on_all_fetches_complete_callback, Run(account_id()));
  SimulateIssueAccessTokenPersistentError();

  tester.ExpectTotalCount(
      "Signin.AccountCapabilities.Foreground.FetchDuration.Success", 0);
  tester.ExpectTotalCount(
      "Signin.AccountCapabilities.Foreground.FetchDuration.Failure", 1);
  tester.ExpectUniqueSample(
      "Signin.AccountCapabilities.Foreground.FetchResult",
      AccountCapabilitiesFetcherGaia::FetchResult::kGetTokenFailure, 1);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(AccountCapabilitiesFetcherTest, Cancelled) {
  base::MockCallback<
      AccountCapabilitiesFetcher::OnSomeCapabilitiesFetchedCallback>
      on_some_capabilities_fetched_callback;
  base::MockCallback<AccountCapabilitiesFetcher::OnAllFetchesCompleteCallback>
      on_all_fetches_complete_callback;
  std::unique_ptr<AccountCapabilitiesFetcher> fetcher =
      CreateFetcher(on_some_capabilities_fetched_callback.Get(),
                    on_all_fetches_complete_callback.Get());
  base::HistogramTester tester;

  fetcher->Start();
  EXPECT_CALL(on_some_capabilities_fetched_callback, Run(_, _)).Times(0);
  EXPECT_CALL(on_all_fetches_complete_callback, Run(_)).Times(0);
  fetcher.reset();

#if !BUILDFLAG(IS_ANDROID)
  tester.ExpectTotalCount(
      "Signin.AccountCapabilities.Foreground.FetchDuration.Success", 0);
  tester.ExpectTotalCount(
      "Signin.AccountCapabilities.Foreground.FetchDuration.Failure", 1);
  tester.ExpectUniqueSample(
      "Signin.AccountCapabilities.Foreground.FetchResult",
      AccountCapabilitiesFetcherGaia::FetchResult::kCancelled, 1);
#endif  // !BUILDFLAG(IS_ANDROID)
}

TEST_F(AccountCapabilitiesFetcherTest,
       DestroyedInSomeCapabilitiesFetchedCallback) {
  base::MockCallback<
      AccountCapabilitiesFetcher::OnSomeCapabilitiesFetchedCallback>
      on_some_capabilities_fetched_callback;
  base::MockCallback<AccountCapabilitiesFetcher::OnAllFetchesCompleteCallback>
      on_all_fetches_complete_callback;
  std::unique_ptr<AccountCapabilitiesFetcher> fetcher =
      CreateFetcher(on_some_capabilities_fetched_callback.Get(),
                    on_all_fetches_complete_callback.Get());
  AccountCapabilities expected_capabilities;
  AccountCapabilitiesTestMutator mutator(&expected_capabilities);
  mutator.SetAllSupportedCapabilities(true);
  base::HistogramTester tester;

  const CoreAccountId expected_account_id = account_id();
  fetcher->Start();
  EXPECT_CALL(on_some_capabilities_fetched_callback,
              Run(expected_account_id, Eq(expected_capabilities)))
      .WillOnce([&fetcher, &expected_account_id](
                    const CoreAccountId& fetched_account_id,
                    const AccountCapabilities&) {
        fetcher.reset();
        EXPECT_EQ(fetched_account_id, expected_account_id);
      });
  EXPECT_CALL(on_all_fetches_complete_callback, Run(_)).Times(0);
  ReturnAccountCapabilitiesFetchSuccess(true);

#if !BUILDFLAG(IS_ANDROID)
  tester.ExpectTotalCount(
      "Signin.AccountCapabilities.Foreground.FetchDuration.Success", 1);
  tester.ExpectTotalCount(
      "Signin.AccountCapabilities.Foreground.FetchDuration.Failure", 0);
  tester.ExpectUniqueSample(
      "Signin.AccountCapabilities.Foreground.FetchResult",
      AccountCapabilitiesFetcherGaia::FetchResult::kSuccess, 1);
#endif  // !BUILDFLAG(IS_ANDROID)
}

#if BUILDFLAG(IS_ANDROID)
DEFINE_JNI(AccountCapabilitiesFetcherTestUtil)
#endif
