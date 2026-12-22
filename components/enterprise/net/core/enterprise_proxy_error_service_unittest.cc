// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/net/core/enterprise_proxy_error_service.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/stringprintf.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "components/enterprise/browser/identifiers/profile_id_service.h"
#include "components/enterprise/net/core/auth_scope_metadata.h"
#include "components/enterprise/net/core/enterprise_network_auth_service.h"
#include "components/enterprise/net/core/enterprise_proxy_error_data.h"
#include "components/enterprise/net/core/enterprise_proxy_service.h"
#include "components/enterprise/net/core/features.h"
#include "components/enterprise/net/core/prefs.h"
#include "components/enterprise/net/core/scoped_extra_allowed_domains_for_testing.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/strings/grit/components_strings.h"
#include "components/version_info/channel.h"
#include "net/base/auth.h"
#include "net/http/http_status_code.h"
#include "net/log/net_log.h"
#include "net/log/test_net_log.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

namespace enterprise_net {

namespace {

constexpr int64_t kTestNavigationId = 12345;

constexpr char kAuthBlockJson[] = R"(,
          "google_chrome": {
            "auth": {
              "type": "PROFILE_BEARER_TOKEN",
              "scope": "CLOUD_SECURE_GATEWAY"
            }
          })";

constexpr char kPvdConfigJsonTemplate[] = R"({
      "proxies": [
        {
          "protocol": "https-connect",
          "identity": "proxy1",
          "proxy": "https://%s:443"%s
        }
      ],
      "proxy-match": [
        {
          "proxies": ["proxy1"],
          "domains": ["*.example.com"]
        }
      ]
    })";

base::DictValue CreateDomainPolicyEntry(const std::string& pvd_id,
                                        bool use_oauth) {
  base::DictValue entry;
  entry.Set("pvd_id", pvd_id);
  base::DictValue auth;
  auth.Set("type", use_oauth ? "profile_bearer_token" : "none");
  if (use_oauth) {
    auth.Set("scope", "cloud_secure_gateway");
  }
  entry.Set("auth_config", std::move(auth));
  return entry;
}

}  // namespace

class EnterpriseProxyErrorServiceTest : public testing::Test {
 public:
  EnterpriseProxyErrorServiceTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    feature_list_.InitWithFeatures(
        {kEnableDynamicRouteFetching, kEnterpriseProxyErrorHandling}, {});
  }

  void SetUp() override {
    RegisterProfilePrefs(pref_service_.registry());

    AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
        "user@managed.com", signin::ConsentLevel::kSignin);
    identity_test_env_.SimulateSuccessfulFetchOfAccountInfo(
        account_info.GetAccountId(), account_info.GetEmail(),
        account_info.GetGaiaId(), "managed.com", "Full Name", "Given Name",
        "en-US", "picture_url");
    identity_test_env_.SetAutomaticIssueOfAccessTokens(true);

    test_url_loader_factory_ =
        std::make_unique<network::TestURLLoaderFactory>();

    auth_service_ = std::make_unique<EnterpriseNetworkAuthService>(
        identity_test_env_.identity_manager(), &pref_service_,
        &profile_id_service_, version_info::Channel::UNKNOWN);

    auto callback = base::BindRepeating(
        [](network::TestURLLoaderFactory* factory)
            -> scoped_refptr<network::SharedURLLoaderFactory> {
          return factory->GetSafeWeakWrapper();
        },
        base::Unretained(test_url_loader_factory_.get()));

    proxy_service_ = std::make_unique<EnterpriseProxyService>(
        &pref_service_, auth_service_.get(), std::move(callback),
        net::NetLog::Get());

    scoped_allowed_domains_ =
        std::make_unique<ScopedExtraAllowedDomainsForTesting>(
            std::vector<std::string>{"example.com"});

    error_service_ =
        std::make_unique<EnterpriseProxyErrorService>(proxy_service_.get());
  }

  void TearDown() override {
    scoped_allowed_domains_.reset();
    error_service_.reset();
    proxy_service_.reset();
    auth_service_.reset();
    test_url_loader_factory_.reset();
  }

  void SetupManagedDomainWithProxy(std::string_view proxy_host,
                                   bool with_auth = true) {
    base::ListValue policy_domains;
    policy_domains.Append(CreateDomainPolicyEntry("pvd.example.com", true));
    pref_service_.SetList(kProxyProvisioningDomains, std::move(policy_domains));

    std::string auth_block = with_auth ? kAuthBlockJson : "";
    std::string pvd_config_json =
        base::StringPrintf(kPvdConfigJsonTemplate,
                           std::string(proxy_host).c_str(), auth_block.c_str());

    test_url_loader_factory_->SimulateResponseForPendingRequest(
        "https://pvd.example.com/.well-known/pvd", pvd_config_json);
  }

  net::AuthChallengeInfo CreateProxyAuthChallengeInfo(
      std::string_view host,
      std::string_view realm = "",
      std::string_view challenge = "",
      std::string_view scheme = "https") {
    net::AuthChallengeInfo auth_info;
    auth_info.is_proxy = true;
    auth_info.challenger =
        url::SchemeHostPort(std::string(scheme), std::string(host), 443);
    auth_info.scheme = "basic";
    if (!realm.empty()) {
      auth_info.realm = std::string(realm);
    }
    if (!challenge.empty()) {
      auth_info.challenge = std::string(challenge);
    }
    return auth_info;
  }

  std::optional<EnterpriseProxyErrorService::PendingInterception>
  EvaluateChallenge(
      std::string_view host = "proxy.example.com",
      std::string_view realm = "",
      std::string_view scheme = "https",
      int64_t navigation_id = kTestNavigationId,
      const GURL& destination_url = GURL("https://target.example.com/test"),
      std::string_view challenge = "",
      scoped_refptr<net::HttpResponseHeaders> response_headers = nullptr) {
    return error_service_->EvaluateProxyAuthChallenge(
        CreateProxyAuthChallengeInfo(host, realm, challenge, scheme),
        destination_url, response_headers, navigation_id,
        /*first_auth_attempt=*/true);
  }

  // Intercepts a proxy auth challenge and returns the resulting credentials.
  std::optional<net::AuthCredentials> InterceptChallenge(
      std::string_view realm = "",
      int64_t navigation_id = kTestNavigationId,
      const GURL& destination_url = GURL("https://target.example.com/test"),
      std::string_view challenge = "",
      scoped_refptr<net::HttpResponseHeaders> response_headers = nullptr) {
    std::optional<EnterpriseProxyErrorService::PendingInterception>
        interception = EvaluateChallenge(
            "proxy.example.com", realm, "https", navigation_id, destination_url,
            challenge, std::move(response_headers));
    EXPECT_TRUE(interception.has_value());
    if (!interception) {
      return std::nullopt;
    }
    base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
    error_service_->ResolveProxyAuthChallenge(*std::move(interception),
                                              future.GetCallback());
    return future.Get();
  }

  void TriggerInvalidGaiaCredentials() {
    identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
        GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
            GoogleServiceAuthError::InvalidGaiaCredentialsReason::
                CREDENTIALS_REJECTED_BY_SERVER));
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  base::test::ScopedFeatureList feature_list_;
  TestingPrefServiceSimple pref_service_;
  signin::IdentityTestEnvironment identity_test_env_;
  enterprise::ProfileIdService profile_id_service_{"test_profile_id"};
  std::unique_ptr<network::TestURLLoaderFactory> test_url_loader_factory_;
  std::unique_ptr<EnterpriseNetworkAuthService> auth_service_;
  std::unique_ptr<EnterpriseProxyService> proxy_service_;
  std::unique_ptr<EnterpriseProxyErrorService> error_service_;
  std::unique_ptr<ScopedExtraAllowedDomainsForTesting> scoped_allowed_domains_;
};

TEST_F(EnterpriseProxyErrorServiceTest, NotApplicableWhenNoManagedProxy) {
  // Declining involves no callback at all, so there is nothing the caller
  // could fail to reclaim.
  EXPECT_FALSE(EvaluateChallenge("unmanaged.example.com").has_value());

  // Even when a managed HTTPS proxy exists for the same host:port, plain-HTTP
  // challenges (including disguised-error realms with a static `url=`) are not
  // applicable and must be declined without fetching tokens, recording
  // disguised errors, or extracting `redirect_url`.
  SetupManagedDomainWithProxy("proxy.example.com");
  EXPECT_FALSE(EvaluateChallenge("proxy.example.com", "", "http").has_value());
  auto plain_http_headers = net::HttpResponseHeaders::TryToCreate(
      "HTTP/1.1 407 Proxy Authentication Required\r\n"
      "Proxy-Authenticate: Basic realm=\"403\","
      "url=\"https://error.example.com/blocked.html\"\r\n\r\n");
  ASSERT_TRUE(plain_http_headers);
  EXPECT_FALSE(
      EvaluateChallenge("proxy.example.com", "403", "http", kTestNavigationId,
                        GURL("https://target.example.com/test"),
                        "Basic realm=\"403\","
                        "url=\"https://error.example.com/blocked.html\"",
                        plain_http_headers)
          .has_value());
  EXPECT_FALSE(identity_test_env_.IsAccessTokenRequestPending());
  EXPECT_FALSE(
      error_service_->TakeDisguisedError(kTestNavigationId).has_value());
}

TEST_F(EnterpriseProxyErrorServiceTest, NoCredentialsNeeded_ReturnsNullopt) {
  SetupManagedDomainWithProxy("proxy.example.com", /*with_auth=*/false);
  std::optional<net::AuthCredentials> credentials = InterceptChallenge();
  EXPECT_FALSE(credentials.has_value());
}

// A route that matched but cannot authenticate is an error, not a silent
// cancellation. Without the recorded error data the navigation would commit the
// proxy's raw 407 body, leaving the user with nothing actionable.
TEST_F(EnterpriseProxyErrorServiceTest,
       NoCredentialsNeeded_RecordsGenericError) {
  SetupManagedDomainWithProxy("proxy.example.com", /*with_auth=*/false);

  EXPECT_FALSE(InterceptChallenge().has_value());

  std::optional<EnterpriseProxyErrorData> error_data =
      error_service_->TakeDisguisedError(kTestNavigationId);
  ASSERT_TRUE(error_data.has_value());
  EXPECT_EQ(EnterpriseProxyErrorData::ErrorCategory::kOther,
            error_data->error_category());
  // There is no disguised error code to report, so the challenge's own status
  // is used rather than the unparsed realm (which would be 0).
  EXPECT_EQ(net::HTTP_PROXY_AUTHENTICATION_REQUIRED, error_data->error_code());
  EXPECT_EQ(GURL("https://target.example.com/test"),
            error_data->destination_url());
}

// Subresources and background requests have no navigation to attach an error
// page to, so they must still fail closed but record nothing.
TEST_F(EnterpriseProxyErrorServiceTest,
       NoCredentialsNeeded_NoErrorPageWithoutNavigation) {
  SetupManagedDomainWithProxy("proxy.example.com", /*with_auth=*/false);

  EXPECT_FALSE(
      InterceptChallenge(/*realm=*/"", /*navigation_id=*/0).has_value());

  EXPECT_FALSE(error_service_->TakeDisguisedError(0).has_value());
  EXPECT_FALSE(
      error_service_->TakeDisguisedError(kTestNavigationId).has_value());
}

TEST_F(EnterpriseProxyErrorServiceTest, ValidAuthChallenge_FetchesCredentials) {
  SetupManagedDomainWithProxy("proxy.example.com");
  std::optional<net::AuthCredentials> credentials =
      InterceptChallenge("Enterprise Realm");
  ASSERT_TRUE(credentials.has_value());
  EXPECT_EQ(u"access_token", credentials->password());
}

TEST_F(EnterpriseProxyErrorServiceTest,
       InvalidOrUnsupportedRealm_ProceedsAsStandardAuth) {
  SetupManagedDomainWithProxy("proxy.example.com");
  std::optional<net::AuthCredentials> credentials = InterceptChallenge("404");
  ASSERT_TRUE(credentials.has_value());
  EXPECT_EQ(u"access_token", credentials->password());
  EXPECT_FALSE(
      error_service_->TakeDisguisedError(kTestNavigationId).has_value());
}

TEST_F(EnterpriseProxyErrorServiceTest, CredentialFetchFailure_ReturnsNullopt) {
  SetupManagedDomainWithProxy("proxy.example.com");
  identity_test_env_.SetAutomaticIssueOfAccessTokens(false);

  auto interception = error_service_->EvaluateProxyAuthChallenge(
      CreateProxyAuthChallengeInfo("proxy.example.com", "Enterprise Realm"),
      GURL("https://target.example.com/test"), nullptr, kTestNavigationId,
      /*first_auth_attempt=*/true);
  ASSERT_TRUE(interception.has_value());

  base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
  error_service_->ResolveProxyAuthChallenge(*std::move(interception),
                                            future.GetCallback());

  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromServiceUnavailable("error"));

  EXPECT_FALSE(future.Get().has_value());

  std::optional<EnterpriseProxyErrorData> error_data =
      error_service_->TakeDisguisedError(kTestNavigationId);
  ASSERT_TRUE(error_data.has_value());
  EXPECT_EQ(error_data->error_category(),
            EnterpriseProxyErrorData::ErrorCategory::kOther);
}

TEST_F(EnterpriseProxyErrorServiceTest,
       ForcedDisguisedErrorCodeParam_ForcesError) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kEnterpriseProxyErrorHandling, {{"forced_disguised_error_code", "503"}});

  SetupManagedDomainWithProxy("proxy.example.com");
  std::optional<net::AuthCredentials> credentials =
      InterceptChallenge("Enterprise Realm");
  EXPECT_FALSE(credentials.has_value());

  std::optional<EnterpriseProxyErrorData> error_data =
      error_service_->TakeDisguisedError(kTestNavigationId);
  ASSERT_TRUE(error_data.has_value());
  EXPECT_EQ(error_data->error_code(), 503);
  EXPECT_EQ(error_data->error_category(),
            EnterpriseProxyErrorData::ErrorCategory::kOther);
}

TEST_F(EnterpriseProxyErrorServiceTest,
       ForceSignInRequiredParam_ForcesSignInRequired) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kEnterpriseProxyErrorHandling, {{kForceSignInRequiredParamName, "true"}});

  SetupManagedDomainWithProxy("proxy.example.com");
  std::optional<net::AuthCredentials> credentials =
      InterceptChallenge("Enterprise Realm");
  EXPECT_FALSE(credentials.has_value());

  std::optional<EnterpriseProxyErrorData> error_data =
      error_service_->TakeDisguisedError(kTestNavigationId);
  ASSERT_TRUE(error_data.has_value());
  EXPECT_EQ(error_data->error_code(), 0);
  EXPECT_EQ(error_data->error_category(),
            EnterpriseProxyErrorData::ErrorCategory::kAuthentication);
}

TEST_F(EnterpriseProxyErrorServiceTest,
       DisguisedError_ZeroNavigationId_DoesNotRecord) {
  SetupManagedDomainWithProxy("proxy.example.com");
  std::optional<net::AuthCredentials> credentials =
      InterceptChallenge("502", /*navigation_id=*/0);
  EXPECT_FALSE(credentials.has_value());
  EXPECT_FALSE(error_service_->TakeDisguisedError(0).has_value());
}

TEST_F(EnterpriseProxyErrorServiceTest,
       SignInRequired_RecordsAuthenticationError) {
  SetupManagedDomainWithProxy("proxy.example.com");
  identity_test_env_.SetAutomaticIssueOfAccessTokens(false);

  auto interception = error_service_->EvaluateProxyAuthChallenge(
      CreateProxyAuthChallengeInfo("proxy.example.com", "Enterprise Realm"),
      GURL("https://target.example.com/test"), nullptr, kTestNavigationId,
      /*first_auth_attempt=*/true);
  ASSERT_TRUE(interception.has_value());

  base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
  error_service_->ResolveProxyAuthChallenge(*std::move(interception),
                                            future.GetCallback());
  TriggerInvalidGaiaCredentials();

  EXPECT_FALSE(future.Get().has_value());

  std::optional<EnterpriseProxyErrorData> error_data =
      error_service_->TakeDisguisedError(kTestNavigationId);
  ASSERT_TRUE(error_data.has_value());
  EXPECT_EQ(error_data->error_category(),
            EnterpriseProxyErrorData::ErrorCategory::kAuthentication);
}

// The production teardown sequence: KeyedService runs every Shutdown() before
// any destructor, so EnterpriseProxyService::Shutdown() flushes its pending
// requests while the error service is still alive and able to answer. This is
// what keeps the weakly-bound continuation from dropping `callback`.
TEST_F(EnterpriseProxyErrorServiceTest,
       ProxyServiceShutdownRunsPendingCallback) {
  SetupManagedDomainWithProxy("proxy.example.com");
  identity_test_env_.SetAutomaticIssueOfAccessTokens(false);

  auto interception = error_service_->EvaluateProxyAuthChallenge(
      CreateProxyAuthChallengeInfo("proxy.example.com", "Enterprise Realm"),
      GURL("https://target.example.com/test"), nullptr, kTestNavigationId,
      /*first_auth_attempt=*/true);
  ASSERT_TRUE(interception.has_value());

  base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
  error_service_->ResolveProxyAuthChallenge(*std::move(interception),
                                            future.GetCallback());
  ASSERT_FALSE(future.IsReady());

  // Shutdown phase: both services are shut down, neither is destroyed yet.
  error_service_->Shutdown();
  proxy_service_->Shutdown();

  ASSERT_TRUE(future.IsReady());
  EXPECT_FALSE(future.Get().has_value());
  EXPECT_FALSE(
      error_service_->TakeDisguisedError(kTestNavigationId).has_value());
}

TEST_F(EnterpriseProxyErrorServiceTest,
       ShutdownIgnoresNewChallengesAndClearsProxyService) {
  SetupManagedDomainWithProxy("proxy.example.com");
  ASSERT_TRUE(error_service_->GetWeakPtr());

  std::optional<EnterpriseProxyErrorService::PendingInterception> pending =
      EvaluateChallenge();
  ASSERT_TRUE(pending.has_value());

  // Shut down only the error service so `proxy_service_` still holds matching
  // routes; post-shutdown calls must still exit without consulting it.
  error_service_->Shutdown();
  EXPECT_FALSE(error_service_->GetWeakPtr());
  EXPECT_FALSE(EvaluateChallenge().has_value());

  base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
  error_service_->ResolveProxyAuthChallenge(*std::move(pending),
                                            future.GetCallback());
  ASSERT_TRUE(future.IsReady());
  EXPECT_FALSE(future.Get().has_value());
  EXPECT_FALSE(
      error_service_->TakeDisguisedError(kTestNavigationId).has_value());

  // Releasing `proxy_service_` before `~EnterpriseProxyErrorService()` must not
  // leave a dangling pointer behind.
  proxy_service_->Shutdown();
  proxy_service_.reset();
}

TEST_F(EnterpriseProxyErrorServiceTest, RemoveDisguisedError_CleansUpMap) {
  net::RecordingNetLogObserver observer;
  net::NetLogWithSource net_log = net::NetLogWithSource::Make(
      net::NetLog::Get(), net::NetLogSourceType::ENTERPRISE_PROXY_SERVICE);

  EnterpriseProxyErrorData data(GURL("https://target.example.com/page"),
                                GURL("https://proxy.example.com:443"), 502);
  error_service_->RecordDisguisedError(kTestNavigationId, data, net_log);

  auto saved_entries = observer.GetEntriesWithType(
      net::NetLogEventType::ENTERPRISE_PROXY_DISGUISED_ERROR_SAVED);
  ASSERT_EQ(1u, saved_entries.size());
  EXPECT_EQ(net_log.source().id, saved_entries[0].source.id);
  EXPECT_EQ(base::NumberToString(kTestNavigationId),
            saved_entries[0].params.FindStr("navigation_id"));
  EXPECT_EQ("https://target.example.com/page",
            saved_entries[0].params.FindStr("destination_url"));
  EXPECT_EQ("https://proxy.example.com/",
            saved_entries[0].params.FindStr("proxy_url"));
  EXPECT_EQ(502, saved_entries[0].params.FindInt("error_code"));

  error_service_->RemoveDisguisedError(kTestNavigationId);
  EXPECT_FALSE(
      error_service_->TakeDisguisedError(kTestNavigationId).has_value());

  // KeyedService::Shutdown() also clears any remaining cached disguised errors.
  error_service_->RecordDisguisedError(kTestNavigationId, data, net_log);
  error_service_->Shutdown();
  EXPECT_FALSE(
      error_service_->TakeDisguisedError(kTestNavigationId).has_value());
}

TEST_F(EnterpriseProxyErrorServiceTest, GetErrorPageParams_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kEnterpriseProxyErrorHandling);

  base::HistogramTester histogram_tester;
  EnterpriseProxyErrorData data(
      GURL("https://target.example.com/page"),
      GURL("https://proxy.example.com:443"), 403,
      EnterpriseProxyErrorData::ErrorCategory::kAuthorization);

  EXPECT_TRUE(error_service_->GetErrorPageParams(data).empty());
  histogram_tester.ExpectTotalCount(
      "Enterprise.Proxy.DisguisedErrorPage.ErrorCode", 0);
}

TEST_F(EnterpriseProxyErrorServiceTest, GetErrorPageParams_ValidData) {
  const struct {
    EnterpriseProxyErrorData::ErrorCategory category;
    std::string expected_category_str;
    int error_code;
  } kTestCases[] = {
      {EnterpriseProxyErrorData::ErrorCategory::kAuthentication, "0", 401},
      {EnterpriseProxyErrorData::ErrorCategory::kAuthorization, "1", 403},
      {EnterpriseProxyErrorData::ErrorCategory::kOther, "2", 502},
  };

  for (const auto& test_case : kTestCases) {
    base::HistogramTester histogram_tester;
    EnterpriseProxyErrorData data(GURL("https://target.example.com/page"),
                                  GURL("https://proxy.example.com:443"),
                                  test_case.error_code, test_case.category);

    base::DictValue params = error_service_->GetErrorPageParams(data);
    EXPECT_FALSE(params.empty());
    EXPECT_EQ(true, params.FindBool("override_error_page").value_or(false));
    EXPECT_EQ(true,
              params.FindBool("is_enterprise_proxy_error").value_or(false));
    EXPECT_EQ("https://target.example.com/page",
              params.FindStr("destination_url"));
    EXPECT_EQ("https://proxy.example.com/", params.FindStr("proxy_url"));
    EXPECT_EQ(base::NumberToString(test_case.error_code),
              params.FindStr("error_code"));
    EXPECT_EQ(test_case.expected_category_str,
              params.FindStr("error_category"));

    if (test_case.category ==
        EnterpriseProxyErrorData::ErrorCategory::kAuthentication) {
      EXPECT_EQ(
          l10n_util::GetStringUTF8(IDS_ENTERPRISE_PROXY_AUTHN_ERROR_HEADING),
          params.FindStr("title"));
      EXPECT_EQ(
          l10n_util::GetStringUTF8(IDS_ENTERPRISE_PROXY_AUTHN_ERROR_HEADING),
          params.FindStr("heading"));
      EXPECT_EQ(l10n_util::GetStringUTF8(
                    IDS_ENTERPRISE_PROXY_AUTHN_ERROR_PRIMARY_PARAGRAPH),
                params.FindStr("primary_paragraph"));
      EXPECT_EQ(l10n_util::GetStringUTF8(IDS_CONTINUE),
                params.FindStr("button_text"));
    } else if (test_case.category ==
               EnterpriseProxyErrorData::ErrorCategory::kAuthorization) {
      EXPECT_EQ(
          l10n_util::GetStringUTF8(IDS_ENTERPRISE_PROXY_AUTHZ_ERROR_HEADING),
          params.FindStr("title"));
      EXPECT_EQ(
          l10n_util::GetStringUTF8(IDS_ENTERPRISE_PROXY_AUTHZ_ERROR_HEADING),
          params.FindStr("heading"));
      EXPECT_EQ(l10n_util::GetStringFUTF8(
                    IDS_ENTERPRISE_PROXY_AUTHZ_ERROR_PRIMARY_PARAGRAPH,
                    u"https://target.example.com/page"),
                params.FindStr("primary_paragraph"));
      EXPECT_EQ(l10n_util::GetStringUTF8(IDS_ENTERPRISE_BLOCK_GO_BACK),
                params.FindStr("button_text"));
    } else {
      EXPECT_EQ(
          l10n_util::GetStringUTF8(IDS_ENTERPRISE_PROXY_OTHER_ERROR_HEADING),
          params.FindStr("title"));
      EXPECT_EQ(
          l10n_util::GetStringUTF8(IDS_ENTERPRISE_PROXY_OTHER_ERROR_HEADING),
          params.FindStr("heading"));
      EXPECT_EQ(l10n_util::GetStringUTF8(
                    IDS_ENTERPRISE_PROXY_OTHER_ERROR_PRIMARY_PARAGRAPH),
                params.FindStr("primary_paragraph"));
      EXPECT_EQ(l10n_util::GetStringUTF8(IDS_ENTERPRISE_BLOCK_GO_BACK),
                params.FindStr("button_text"));
    }

    histogram_tester.ExpectUniqueSample(
        "Enterprise.Proxy.DisguisedErrorPage.ErrorCode", test_case.error_code,
        1);
  }
}

struct DisguisedErrorTestCase {
  int error_code;
  EnterpriseProxyErrorData::ErrorCategory expected_category;
};

class EnterpriseProxyErrorServiceDisguisedErrorTest
    : public EnterpriseProxyErrorServiceTest,
      public testing::WithParamInterface<DisguisedErrorTestCase> {};

TEST_P(EnterpriseProxyErrorServiceDisguisedErrorTest,
       CancelsAuthAndStoresData) {
  net::RecordingNetLogObserver observer;
  const DisguisedErrorTestCase& test_case = GetParam();
  SetupManagedDomainWithProxy("proxy.example.com");

  std::optional<net::AuthCredentials> credentials =
      InterceptChallenge(base::NumberToString(test_case.error_code));
  EXPECT_FALSE(credentials.has_value());

  std::optional<EnterpriseProxyErrorData> error_data =
      error_service_->TakeDisguisedError(kTestNavigationId);
  ASSERT_TRUE(error_data.has_value());
  EXPECT_EQ(error_data->destination_url(),
            GURL("https://target.example.com/test"));
  EXPECT_EQ(error_data->proxy_url(), GURL("https://proxy.example.com:443"));
  EXPECT_EQ(error_data->error_code(), test_case.error_code);
  EXPECT_EQ(error_data->error_category(), test_case.expected_category);

  // Subsequent Take returns nullopt (consumed).
  EXPECT_FALSE(
      error_service_->TakeDisguisedError(kTestNavigationId).has_value());

  auto received_entries = observer.GetEntriesWithType(
      net::NetLogEventType::ENTERPRISE_PROXY_AUTH_CHALLENGE_RECEIVED);
  ASSERT_EQ(1u, received_entries.size());

  auto saved_entries = observer.GetEntriesWithType(
      net::NetLogEventType::ENTERPRISE_PROXY_DISGUISED_ERROR_SAVED);
  ASSERT_EQ(1u, saved_entries.size());
  EXPECT_EQ(base::NumberToString(kTestNavigationId),
            saved_entries[0].params.FindStr("navigation_id"));
  EXPECT_EQ("https://target.example.com/test",
            saved_entries[0].params.FindStr("destination_url"));
  EXPECT_EQ("https://proxy.example.com/",
            saved_entries[0].params.FindStr("proxy_url"));
  EXPECT_EQ(test_case.error_code,
            saved_entries[0].params.FindInt("error_code"));

  auto resolved_entries = observer.GetEntriesWithType(
      net::NetLogEventType::ENTERPRISE_PROXY_AUTH_CHALLENGE_RESOLVED);
  ASSERT_EQ(1u, resolved_entries.size());
  EXPECT_EQ("disguised_error", resolved_entries[0].params.FindStr("decision"));

  // Verify that all sub-events are tied to the parent challenge event's source.
  EXPECT_EQ(received_entries[0].source.id, saved_entries[0].source.id);
  EXPECT_EQ(saved_entries[0].source.id, resolved_entries[0].source.id);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    EnterpriseProxyErrorServiceDisguisedErrorTest,
    testing::Values(
        DisguisedErrorTestCase{
            403, EnterpriseProxyErrorData::ErrorCategory::kAuthorization},
        DisguisedErrorTestCase{500,
                               EnterpriseProxyErrorData::ErrorCategory::kOther},
        DisguisedErrorTestCase{502,
                               EnterpriseProxyErrorData::ErrorCategory::kOther},
        DisguisedErrorTestCase{503,
                               EnterpriseProxyErrorData::ErrorCategory::kOther},
        DisguisedErrorTestCase{
            504, EnterpriseProxyErrorData::ErrorCategory::kOther}));

TEST_F(EnterpriseProxyErrorServiceTest,
       DisguisedError_ExtractsAndValidatesRedirectUrl) {
  base::test::ScopedFeatureList enabled_redirect_feature;
  enabled_redirect_feature.InitWithFeaturesAndParameters(
      {{kEnableDynamicRouteFetching, {}},
       {kEnterpriseProxyErrorHandling,
        {{kEnableStaticErrorPageRedirectParamName, "true"}}}},
      {});

  SetupManagedDomainWithProxy("proxy.example.com");

  constexpr char kStaticBlockedUrl[] =
      "https://error.example.com/blocked.html?txid=test-txid-1";
  constexpr char kDisguisedChallengeWithUrl[] =
      "Basic realm=\"403\","
      "url=\"https://error.example.com/blocked.html?txid=test-txid-1\","
      "message=\"Your company's policy restricts access to this content.\"";

  // 1. Valid disguised-error challenge in `auth_info.challenge`
  // (Desktop/Android path), including NetLog `redirect_url` verification.
  {
    net::RecordingNetLogObserver observer;
    EXPECT_FALSE(InterceptChallenge("403", kTestNavigationId,
                                    GURL("https://target.example.com/test"),
                                    kDisguisedChallengeWithUrl)
                     .has_value());

    std::optional<EnterpriseProxyErrorData> error_data =
        error_service_->TakeDisguisedError(kTestNavigationId);
    ASSERT_TRUE(error_data.has_value());
    EXPECT_EQ(403, error_data->error_code());
    EXPECT_EQ(EnterpriseProxyErrorData::ErrorCategory::kAuthorization,
              error_data->error_category());
    ASSERT_TRUE(error_data->redirect_url().has_value());
    EXPECT_EQ(GURL(kStaticBlockedUrl), *error_data->redirect_url());

    auto saved_entries = observer.GetEntriesWithType(
        net::NetLogEventType::ENTERPRISE_PROXY_DISGUISED_ERROR_SAVED);
    ASSERT_EQ(1u, saved_entries.size());
    EXPECT_EQ(kStaticBlockedUrl,
              saved_entries[0].params.FindStr("redirect_url"));
  }

  // 2. Valid disguised-error challenge in `response_headers` when
  // `auth_info.challenge` is empty (e.g. iOS path), plus case-insensitive
  // `URL=` parameter name.
  {
    auto headers = net::HttpResponseHeaders::TryToCreate(
        "HTTP/1.1 407 Proxy Authentication Required\r\n"
        "Proxy-Authenticate: Basic realm=\"502\", "
        "URL=\"https://error.example.com/gateway.html?txid=99\"\r\n\r\n");
    ASSERT_TRUE(headers);
    EXPECT_FALSE(InterceptChallenge("502", kTestNavigationId,
                                    GURL("https://target.example.com/test"),
                                    /*challenge=*/"", headers)
                     .has_value());

    std::optional<EnterpriseProxyErrorData> error_data =
        error_service_->TakeDisguisedError(kTestNavigationId);
    ASSERT_TRUE(error_data.has_value());
    ASSERT_TRUE(error_data->redirect_url().has_value());
    EXPECT_EQ(GURL("https://error.example.com/gateway.html?txid=99"),
              *error_data->redirect_url());
  }

  // 3. Unsafe schemes, embedded credentials, and malformed auth-params must
  // reject `redirect_url` while still recording the disguised error for the
  // built-in interstitial fallback.
  const char* const kRejectedChallenges[] = {
      // Cleartext HTTP is disallowed.
      ("Basic realm=\"403\","
       "url=\"http://error.example.com/blocked.html\""),
      // Privileged / script / data / local schemes are disallowed.
      "Basic realm=\"403\",url=\"javascript:alert(1)\"",
      "Basic realm=\"403\",url=\"data:text/html,<h1>blocked</h1>\"",
      "Basic realm=\"403\",url=\"chrome://settings\"",
      ("Basic realm=\"403\","
       "url=\"chrome-extension://abcdefghijklmnop/page.html\""),
      "Basic realm=\"403\",url=\"file:///etc/passwd\"",
      // Embedded credentials in URL are disallowed.
      ("Basic realm=\"403\","
       "url=\"https://user:pass@error.example.com/blocked.html\""),
      // Unclosed quote (`STRICT_QUOTES` rejection).
      "Basic realm=\"403\",url=\"https://error.example.com/blocked.html",
      // Duplicate `url=` or `realm=` parameter smuggling rejection.
      ("Basic realm=\"403\","
       "url=\"https://a.example.com/\",url=\"https://b.example.com/\""),
      ("Basic realm=\"502\",realm=\"403\","
       "url=\"https://error.example.com/blocked.html\""),
      // Raw whitespace / control characters inside URL value.
      "Basic realm=\"403\",url=\"https://error.example.com/blocked page\"",
      // Mismatched realm in challenge text.
      R"(Basic realm="502",url="https://error.example.com/blocked.html")",
  };

  {
    base::HistogramTester histogram_tester;
    for (const char* bad_challenge : kRejectedChallenges) {
      SCOPED_TRACE(bad_challenge);
      EXPECT_FALSE(InterceptChallenge("403", kTestNavigationId,
                                      GURL("https://target.example.com/test"),
                                      bad_challenge)
                       .has_value());
      std::optional<EnterpriseProxyErrorData> error_data =
          error_service_->TakeDisguisedError(kTestNavigationId);
      ASSERT_TRUE(error_data.has_value());
      EXPECT_FALSE(error_data->redirect_url().has_value());
    }
    histogram_tester.ExpectBucketCount(
        "Enterprise.SecureGateway.StaticErrorPageRedirectOutcome",
        SecureGatewayStaticErrorPageRedirectOutcome::kRejectedInvalidUrl, 8);
    histogram_tester.ExpectBucketCount(
        "Enterprise.SecureGateway.StaticErrorPageRedirectOutcome",
        SecureGatewayStaticErrorPageRedirectOutcome::kRejectedInvalidChallenge,
        4);
    histogram_tester.ExpectTotalCount(
        "Enterprise.SecureGateway.StaticErrorPageRedirectOutcome", 12);
  }

  // 4. Non-HTTPS proxy challenger sharing `host:port` with a managed HTTPS
  // proxy is declined outright by `EvaluateProxyAuthChallenge()` without
  // recording a disguised error or populating `redirect_url`.
  {
    base::HistogramTester histogram_tester;
    net::AuthChallengeInfo http_auth_info;
    http_auth_info.is_proxy = true;
    http_auth_info.challenger =
        url::SchemeHostPort("http", "proxy.example.com", 443);
    http_auth_info.scheme = "basic";
    http_auth_info.realm = "403";
    http_auth_info.challenge = kDisguisedChallengeWithUrl;

    std::optional<EnterpriseProxyErrorService::PendingInterception>
        interception = error_service_->EvaluateProxyAuthChallenge(
            http_auth_info, GURL("https://target.example.com/test"), nullptr,
            kTestNavigationId, /*first_auth_attempt=*/true);
    EXPECT_FALSE(interception.has_value());
    EXPECT_FALSE(
        error_service_->TakeDisguisedError(kTestNavigationId).has_value());
    histogram_tester.ExpectTotalCount(
        "Enterprise.SecureGateway.StaticErrorPageRedirectOutcome", 0);
  }

  // 5. Setting `enable_static_error_page_redirect` to `false` disables `url=`
  // extraction while keeping disguised error data for the built-in
  // interstitial.
  {
    base::test::ScopedFeatureList disabled_redirect_feature;
    disabled_redirect_feature.InitWithFeaturesAndParameters(
        {{kEnableDynamicRouteFetching, {}},
         {kEnterpriseProxyErrorHandling,
          {{kEnableStaticErrorPageRedirectParamName, "false"}}}},
        {});

    base::HistogramTester histogram_tester;
    EXPECT_FALSE(InterceptChallenge("403", kTestNavigationId,
                                    GURL("https://target.example.com/test"),
                                    kDisguisedChallengeWithUrl)
                     .has_value());
    std::optional<EnterpriseProxyErrorData> error_data =
        error_service_->TakeDisguisedError(kTestNavigationId);
    ASSERT_TRUE(error_data.has_value());
    EXPECT_FALSE(error_data->redirect_url().has_value());
    histogram_tester.ExpectTotalCount(
        "Enterprise.SecureGateway.StaticErrorPageRedirectOutcome", 0);
  }
}

TEST_F(EnterpriseProxyErrorServiceTest,
       RejectedTokenRetry_InvalidatesAndFailsClosedOnPersistentRejection) {
  SetupManagedDomainWithProxy("proxy.example.com");
  identity_test_env_.SetAutomaticIssueOfAccessTokens(false);

  const GURL kDestination("https://target.example.com/test");

  // 1. Initial attempt (`first_auth_attempt = true`) delivers token_1.
  {
    std::optional<EnterpriseProxyErrorService::PendingInterception>
        interception = error_service_->EvaluateProxyAuthChallenge(
            CreateProxyAuthChallengeInfo("proxy.example.com",
                                         "Enterprise Realm"),
            kDestination, nullptr, kTestNavigationId,
            /*first_auth_attempt=*/true);
    ASSERT_TRUE(interception.has_value());
    base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
    error_service_->ResolveProxyAuthChallenge(*std::move(interception),
                                              future.GetCallback());
    identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
        "token_1", base::Time::Max());
    ASSERT_TRUE(future.Get().has_value());
    EXPECT_EQ(u"token_1", future.Get()->password());
  }

  // 2. First retry (`first_auth_attempt = false`) invalidates token_1 and
  // delivers fresh token_2.
  {
    std::optional<EnterpriseProxyErrorService::PendingInterception>
        interception = error_service_->EvaluateProxyAuthChallenge(
            CreateProxyAuthChallengeInfo("proxy.example.com",
                                         "Enterprise Realm"),
            kDestination, nullptr, kTestNavigationId,
            /*first_auth_attempt=*/false);
    ASSERT_TRUE(interception.has_value());
    base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
    error_service_->ResolveProxyAuthChallenge(*std::move(interception),
                                              future.GetCallback());
    identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
        "token_2", base::Time::Max());
    ASSERT_TRUE(future.Get().has_value());
    EXPECT_EQ(u"token_2", future.Get()->password());
  }

  // 3. Second retry (`first_auth_attempt = false`) within cooldown fails closed
  // and records a generic (Gateway Unavailable) error for the navigation.
  {
    std::optional<EnterpriseProxyErrorService::PendingInterception>
        interception = error_service_->EvaluateProxyAuthChallenge(
            CreateProxyAuthChallengeInfo("proxy.example.com",
                                         "Enterprise Realm"),
            kDestination, nullptr, kTestNavigationId,
            /*first_auth_attempt=*/false);
    ASSERT_TRUE(interception.has_value());
    base::test::TestFuture<const std::optional<net::AuthCredentials>&> future;
    error_service_->ResolveProxyAuthChallenge(*std::move(interception),
                                              future.GetCallback());
    ASSERT_TRUE(future.IsReady());
    EXPECT_FALSE(future.Get().has_value());

    std::optional<EnterpriseProxyErrorData> error_data =
        error_service_->TakeDisguisedError(kTestNavigationId);
    ASSERT_TRUE(error_data.has_value());
    EXPECT_EQ(EnterpriseProxyErrorData::ErrorCategory::kOther,
              error_data->error_category());
  }
}

}  // namespace enterprise_net
