// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/device_bound_sessions/registration_fetcher.h"

#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/base64url.h"
#include "base/check_deref.h"
#include "base/containers/map_util.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/values_test_util.h"
#include "components/unexportable_keys/background_task_origin.h"
#include "components/unexportable_keys/background_task_priority.h"
#include "components/unexportable_keys/mock_unexportable_key_service.h"
#include "components/unexportable_keys/service_error.h"
#include "components/unexportable_keys/unexportable_key_id.h"
#include "components/unexportable_keys/unexportable_key_service.h"
#include "components/unexportable_keys/unexportable_key_service_impl.h"
#include "components/unexportable_keys/unexportable_key_task_manager.h"
#include "crypto/scoped_fake_unexportable_key_provider.h"
#include "crypto/sign.h"
#include "net/base/auth.h"
#include "net/base/features.h"
#include "net/base/host_port_pair.h"
#include "net/base/network_anonymization_key.h"
#include "net/base/schemeful_site.h"
#include "net/cookies/cookie_access_result.h"
#include "net/cookies/cookie_store.h"
#include "net/cookies/cookie_store_test_callbacks.h"
#include "net/cookies/parsed_cookie.h"
#include "net/device_bound_sessions/mock_session_service.h"
#include "net/device_bound_sessions/proto/storage.pb.h"
#include "net/device_bound_sessions/registration_request_param.h"
#include "net/device_bound_sessions/registration_result.h"
#include "net/device_bound_sessions/session_error.h"
#include "net/device_bound_sessions/session_key.h"
#include "net/device_bound_sessions/session_params.h"
#include "net/device_bound_sessions/session_service.h"
#include "net/device_bound_sessions/test_support.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_auth.h"
#include "net/http/http_auth_cache.h"
#include "net/http/http_network_session.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "net/http/http_transaction_factory.h"
#include "net/log/test_net_log.h"
#include "net/socket/socket_test_util.h"
#include "net/test/embedded_test_server/default_handlers.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "net/test/embedded_test_server/register_basic_auth_handler.h"
#include "net/test/test_with_task_environment.h"
#include "net/test/url_request/url_request_failed_job.h"
#include "net/url_request/url_request_context.h"
#include "net/url_request/url_request_context_builder.h"
#include "net/url_request/url_request_filter.h"
#include "net/url_request/url_request_interceptor.h"
#include "net/url_request/url_request_job.h"
#include "net/url_request/url_request_test_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"

namespace net::device_bound_sessions {

namespace {

using ::base::Bucket;
using ::base::BucketsAre;
using ::base::test::DictionaryHasValue;
using ::base::test::DictionaryHasValues;
using ::base::test::RunOnceCallback;
using ::base::test::ValueIs;
using ::testing::_;
using ::testing::AllOf;
using ::testing::Contains;
using ::testing::DoDefault;
using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Invoke;
using ::testing::IsEmpty;
using ::testing::Not;
using ::testing::Optional;
using ::testing::Pair;
using ::testing::Pointee;
using ::testing::Property;
using ::testing::Return;
using ::testing::SaveArg;
using ::testing::WithArg;
using ::unexportable_keys::UnexportableSigningKeyId;

constexpr char kSiteScopedValidJson[] =
    R"({
  "session_identifier": "session_id",
  "refresh_url": "/refresh",
  "scope": {
    "origin": "https://a.test",
    "include_site": true,
    "scope_specification" : [
      {
        "type": "include",
        "domain": "trusted.a.test",
        "path": "/only_trusted_path"
      }
    ]
  },
  "credentials": [{
    "type": "cookie",
    "name": "auth_cookie",
    "attributes": "Domain=a.test; Path=/; Secure; SameSite=None"
  }]
})";

constexpr char kOriginScopedValidJson[] =
    R"({
  "session_identifier": "session_id",
  "refresh_url": "/refresh",
  "scope": {
    "include_site": false
  },
  "credentials": [{
    "type": "cookie",
    "name": "auth_cookie",
    "attributes": "Domain=a.test; Path=/; Secure; SameSite=None"
  }]
})";

std::string GetSubdomainValidJsonWithCustomPort(int port) {
  constexpr char kSubdomainValidJson[] =
      R"({
  "session_identifier": "session_id",
  "refresh_url": "/refresh",
  "scope": {
    "origin": "https://a.test:%v",
    "include_site": true,
    "scope_specification" : [
      {
        "type": "include",
        "domain": "trusted.a.test",
        "path": "/only_trusted_path"
      }
    ]
  },
  "credentials": [{
    "type": "cookie",
    "name": "auth_cookie",
    "attributes": "Domain=a.test; Path=/; Secure; SameSite=None"
  }]
})";

  return absl::StrFormat(kSubdomainValidJson, port);
}

constexpr char kSubdomainValidJsonIncludeSiteFalse[] =
    R"({
  "session_identifier": "session_id",
  "refresh_url": "/refresh",
  "scope": {
    "origin": "https://a.test",
    "include_site": false,
    "scope_specification" : [
      {
        "type": "include",
        "path": "/only_trusted_path"
      }
    ]
  },
  "credentials": [{
    "type": "cookie",
    "name": "auth_cookie",
    "attributes": "Domain=a.test; Path=/; Secure; SameSite=None"
  }]
})";

constexpr char kSessionIdentifier[] = "session_id";
constexpr char kRedirectPath[] = "/redirect";
constexpr char kChallenge[] = "test_challenge";
constexpr unexportable_keys::BackgroundTaskPriority kTaskPriority =
    unexportable_keys::BackgroundTaskPriority::kBestEffort;
constexpr char kSessionChallengeHeaderName[] = "Secure-Session-Challenge";
constexpr char kSessionResponseHeaderName[] = "Secure-Session-Response";
constexpr char kSessionIdHeaderName[] = "Sec-Secure-Session-Id";

constexpr unexportable_keys::BackgroundTaskOrigin kTaskOrigin =
    unexportable_keys::BackgroundTaskOrigin::kDeviceBoundSessionCredentials;

std::vector<crypto::sign::SignatureKind> CreateAlgArray() {
  return {crypto::sign::ECDSA_SHA256, crypto::sign::RSA_PKCS1_SHA256};
}

GURL WithCredentials(const GURL& url,
                     std::string_view username,
                     std::string_view password) {
  GURL::Replacements replacements;
  replacements.SetUsernameStr(username);
  replacements.SetPasswordStr(password);
  return url.ReplaceComponents(replacements);
}

struct InvokeCallbackArgumentAction {};

class TestRegistrationCallback {
 public:
  TestRegistrationCallback() = default;

  RegistrationFetcher::RegistrationCompleteCallback callback() {
    return base::BindOnce(&TestRegistrationCallback::OnRegistrationComplete,
                          base::Unretained(this));
  }

  void WaitForCall() {
    if (outcome_.has_value()) {
      return;
    }

    base::RunLoop run_loop;

    waiting_ = true;
    closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  bool has_called() const { return outcome_.has_value(); }

  const RegistrationResult& outcome() {
    EXPECT_TRUE(outcome_.has_value());
    return *outcome_;
  }

 private:
  void OnRegistrationComplete(RegistrationFetcher* fetcher,
                              RegistrationResult params) {
    EXPECT_FALSE(outcome_.has_value());

    outcome_ = std::move(params);

    if (waiting_) {
      waiting_ = false;
      std::move(closure_).Run();
    }
  }

  std::optional<RegistrationResult> outcome_ = std::nullopt;

  bool waiting_ = false;
  base::OnceClosure closure_;
};

class RegistrationTest : public TestWithTaskEnvironment {
 protected:
  RegistrationTest()
      : server_(test_server::EmbeddedTestServer::TYPE_HTTPS),
        host_resolver_(
            base::MakeRefCounted<net::RuleBasedHostResolverProc>(nullptr)) {
    host_resolver_->AddRule("*", "127.0.0.1");
    server_.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);

    auto context_builder = CreateTestURLRequestContextBuilder();
    auto network_delegate = std::make_unique<TestNetworkDelegate>();
    network_delegate_ = network_delegate.get();
    context_builder->set_network_delegate(std::move(network_delegate));

    auto session_service = std::make_unique<SessionServiceMock>();
    session_service_ = session_service.get();
    context_builder->set_device_bound_session_service(
        std::move(session_service));

    context_ = context_builder->Build();
  }

  unexportable_keys::UnexportableKeyService& unexportable_key_service() {
    return unexportable_key_service_;
  }

  SessionServiceMock& session_service() { return *session_service_; }

  TestNetworkDelegate* network_delegate() { return network_delegate_; }

  // In order to get HTTPS with a registered domain, use one of the sites
  // under [test_names] in net/data/ssl/scripts/ee.cnf. We arbitrarily
  // choose *.a.test.
  GURL GetBaseURL() { return server_.GetURL("a.test", "/"); }

  RegistrationRequestParam GetBasicParam(
      std::optional<GURL> url = std::nullopt) {
    if (!url) {
      url = GetBaseURL();
    }

    return RegistrationRequestParam::CreateForTesting(
        *url, /*session_identifier=*/std::nullopt, std::string(kChallenge),
        /*authorization=*/std::nullopt);
  }

  UnexportableSigningKeyId CreateSigningKey() {
    base::test::TestFuture<
        unexportable_keys::ServiceErrorOr<UnexportableSigningKeyId>>
        future;
    unexportable_key_service_.GenerateSigningKeySlowlyAsync(
        CreateAlgArray(), kTaskPriority, future.GetCallback());
    return *future.Take();
  }

  RegistrationResult FetchWithFederatedKey(RegistrationRequestParam param,
                                           UnexportableSigningKeyId key,
                                           const GURL& provider_url) {
    base::test::TestFuture<RegistrationFetcher*, RegistrationResult> future;
    std::unique_ptr<RegistrationFetcher> fetcher =
        RegistrationFetcher::CreateFetcher(
            param, session_service(), unexportable_key_service(),
            context_.get(),
            IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
            SiteForCookies(),
            /*net_log_source=*/std::nullopt,
            /*original_request_initiator=*/std::nullopt,
            unexportable_keys::BackgroundTaskPriority::kBestEffort);
    fetcher->StartFetchWithFederatedKey(param, key, provider_url,
                                        future.GetCallback());
    return std::get<1>(future.Take());
  }

  RegistrationResult FetchWithExistingKey(
      RegistrationRequestParam param,
      UnexportableSigningKeyId key,
      unexportable_keys::UnexportableKeyService* custom_key_service = nullptr) {
    base::test::TestFuture<RegistrationFetcher*, RegistrationResult> future;
    std::unique_ptr<RegistrationFetcher> fetcher =
        RegistrationFetcher::CreateFetcher(
            param, session_service(),
            custom_key_service ? *custom_key_service
                               : unexportable_key_service(),
            context_.get(),
            IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
            SiteForCookies(),
            /*net_log_source=*/std::nullopt,
            /*original_request_initiator=*/std::nullopt,
            unexportable_keys::BackgroundTaskPriority::kBestEffort);
    fetcher->StartFetchWithExistingKey(param, key, future.GetCallback());
    return std::get<1>(future.Take());
  }

  RegistrationResult RunRegistration(RegistrationRequestParam param) {
    base::test::TestFuture<RegistrationFetcher*, RegistrationResult> future;
    std::unique_ptr<RegistrationFetcher> fetcher =
        RegistrationFetcher::CreateFetcher(
            param, session_service(), unexportable_key_service(),
            context_.get(),
            IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
            SiteForCookies(),
            /*net_log_source=*/std::nullopt,
            /*original_request_initiator=*/std::nullopt,
            unexportable_keys::BackgroundTaskPriority::kBestEffort);
    fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                      future.GetCallback());
    return std::get<1>(future.Take());
  }

  // Creates a session with `refresh_url` as the refresh endpoint and the origin
  // of `scope_url` as the scope origin. Both default to `GetBaseURL()`.
  std::unique_ptr<Session> CreateTestSession(
      std::string session_identifier,
      std::optional<GURL> refresh_url = std::nullopt,
      std::optional<GURL> scope_url = std::nullopt,
      bool include_site = false) {
    GURL scope = scope_url.value_or(GetBaseURL());
    return std::move(*Session::CreateIfValid(SessionParams{
        .session_id = std::move(session_identifier),
        .fetcher_url = scope,
        .refresh_url = refresh_url.value_or(GetBaseURL()).spec(),
        .scope = {.include_site = include_site,
                  .origin = url::Origin::Create(scope).Serialize()},
    }));
  }

  void VerifyRegistrationSigningQuotaExceeded(
      AttestationMode attestation_mode,
      SigningQuotaOperation expected_operation) {
    server_.RegisterRequestHandler(
        base::BindRepeating([](const test_server::HttpRequest& request)
                                -> std::unique_ptr<test_server::HttpResponse> {
          ADD_FAILURE() << "Refused registration reached the server: "
                        << request.relative_url;
          return nullptr;
        }));
    ASSERT_TRUE(server_.Start());

    EXPECT_CALL(
        session_service(),
        TryConsumeSigningQuota(SchemefulSite(GetBaseURL()), expected_operation))
        .WillOnce(Return(false));

    TestRegistrationCallback callback;
    auto param = RegistrationRequestParam::CreateForTesting(
        GetBaseURL(), /*session_identifier=*/std::nullopt,
        std::string(kChallenge), /*authorization=*/std::nullopt,
        attestation_mode);
    std::unique_ptr<RegistrationFetcher> fetcher =
        RegistrationFetcher::CreateFetcher(
            param, session_service(), unexportable_key_service(),
            context_.get(),
            IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
            SiteForCookies(),
            /*net_log_source=*/std::nullopt,
            /*original_request_initiator=*/std::nullopt,
            unexportable_keys::BackgroundTaskPriority::kBestEffort);
    fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                      callback.callback());
    callback.WaitForCall();

    ASSERT_NE(callback.outcome().SessionErrorForTesting(), nullptr);
    EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
              SessionError::kSigningQuotaExceeded);
  }

  test_server::EmbeddedTestServer server_;
  std::unique_ptr<URLRequestContext> context_;
  // `session_service_` and `network_delegate_` are owned by `context_` so they
  // should be defined after it.
  raw_ptr<SessionServiceMock> session_service_;
  raw_ptr<TestNetworkDelegate> network_delegate_;

  const url::Origin kOrigin = url::Origin::Create(GURL("https://origin/"));
  crypto::ScopedFakeUnexportableKeyProvider scoped_fake_key_provider_;
  unexportable_keys::UnexportableKeyTaskManager task_manager_;
  unexportable_keys::UnexportableKeyServiceImpl unexportable_key_service_{
      task_manager_, kTaskOrigin, crypto::UnexportableKeyProvider::Config()};
  scoped_refptr<net::RuleBasedHostResolverProc> host_resolver_;
};

std::unique_ptr<test_server::HttpResponse> ReturnResponse(
    HttpStatusCode code,
    std::string_view response_text,
    const test_server::HttpRequest& request) {
  auto response = std::make_unique<test_server::BasicHttpResponse>();
  response->set_code(code);
  response->set_content_type("application/json");
  response->set_content(response_text);
  return response;
}

std::unique_ptr<test_server::HttpResponse> ReturnSubdomainResponse(
    const test_server::EmbeddedTestServer* server,
    const test_server::HttpRequest& request) {
  return ReturnResponse(
      HTTP_OK, GetSubdomainValidJsonWithCustomPort(server->port()), request);
}

std::unique_ptr<test_server::HttpResponse> ReturnChallengeResponse(
    HttpStatusCode code,
    std::string_view challenge) {
  auto response = std::make_unique<test_server::BasicHttpResponse>();
  response->set_code(code);
  response->AddCustomHeader(kSessionChallengeHeaderName,
                            base::StrCat({"\"", challenge, "\""}));
  return response;
}

std::unique_ptr<test_server::HttpResponse> ReturnUnauthorized(
    const test_server::HttpRequest& request) {
  return ReturnChallengeResponse(HTTP_UNAUTHORIZED, "challenge");
}

std::unique_ptr<test_server::HttpResponse> ReturnForbidden(
    const test_server::HttpRequest& request) {
  return ReturnChallengeResponse(HTTP_FORBIDDEN, "challenge");
}

std::unique_ptr<test_server::HttpResponse> ReturnTextResponse(
    const test_server::HttpRequest& request) {
  auto response = std::make_unique<test_server::BasicHttpResponse>();
  response->set_code(HTTP_OK);
  response->set_content_type("text/plain");
  response->set_content("some content");
  return response;
}

std::unique_ptr<test_server::HttpResponse> ReturnInvalidResponse(
    const test_server::HttpRequest& request) {
  return std::make_unique<test_server::RawHttpResponse>(
      "", "Not a valid HTTP response.");
}

std::unique_ptr<test_server::HttpResponse> ReturnForHostAndPath(
    std::string_view host,
    std::string_view path,
    test_server::EmbeddedTestServer::HandleRequestCallback callback,
    const test_server::HttpRequest& request) {
  // `base_url` resolved to 127.0.0.1, so get the host and port
  // from the Host header.
  auto it = request.headers.find("host");
  if (it == request.headers.end()) {
    return nullptr;
  }
  if (HostPortPair::FromString(it->second).host() != host) {
    return nullptr;
  }
  if (request.relative_url != path) {
    return nullptr;
  }

  return callback.Run(request);
}

// The .well-known will usually need to contain a port assigned
// dynamically by `EmbeddedTestServer`. We work around that by getting
// the port from `request.base_url` and replacing "$1" with the required
// port in the .well-known contents.
std::unique_ptr<test_server::HttpResponse> ReturnWellKnown(
    const std::string& contents,
    const test_server::HttpRequest& request) {
  auto response = std::make_unique<test_server::BasicHttpResponse>();
  response->set_content_type("application/json");
  response->set_code(HTTP_OK);
  response->set_content(base::ReplaceStringPlaceholders(
      contents, {request.base_url.GetPort()}, /*offsets=*/nullptr));
  return response;
}

class UnauthorizedThenSuccessResponseContainer {
 public:
  explicit UnauthorizedThenSuccessResponseContainer(
      int unauthorize_response_times)
      : error_response_times(unauthorize_response_times) {}

  std::unique_ptr<test_server::HttpResponse> Return(
      const test_server::HttpRequest& request) {
    if (run_times++ < error_response_times) {
      return ReturnUnauthorized(request);
    }
    return ReturnResponse(HTTP_OK, kSiteScopedValidJson, request);
  }

 private:
  int run_times = 0;
  int error_response_times = 0;
};

class ForbiddenThenSuccessResponseContainer {
 public:
  explicit ForbiddenThenSuccessResponseContainer(int forbidden_response_times)
      : error_response_times(forbidden_response_times) {}

  std::unique_ptr<test_server::HttpResponse> Return(
      const test_server::HttpRequest& request) {
    if (run_times++ < error_response_times) {
      return ReturnForbidden(request);
    }
    return ReturnResponse(HTTP_OK, kSiteScopedValidJson, request);
  }

 private:
  int run_times = 0;
  int error_response_times = 0;
};

MATCHER_P3(EqualsInclusionRule, rule_type, rule_host, rule_path, "") {
  return testing::ExplainMatchResult(
      AllOf(
          Property("rule_type", &proto::UrlRule::rule_type, Eq(rule_type)),
          Property("host_pattern", &proto::UrlRule::host_pattern,
                   Eq(rule_host)),
          Property("path_prefix", &proto::UrlRule::path_prefix, Eq(rule_path))),
      arg, result_listener);
}

MATCHER_P2(EqualsCredential, name, attributes, "") {
  ParsedCookie cookie(std::string(name) + "=value;" + attributes);
  EXPECT_TRUE(cookie.IsValid());

  proto::CookieSameSite expected_same_site;
  switch (cookie.SameSite().first) {
    case CookieSameSite::UNSPECIFIED:
      expected_same_site = proto::CookieSameSite::COOKIE_SAME_SITE_UNSPECIFIED;
      break;
    case CookieSameSite::NO_RESTRICTION:
      expected_same_site = proto::CookieSameSite::NO_RESTRICTION;
      break;
    case CookieSameSite::LAX_MODE:
      expected_same_site = proto::CookieSameSite::LAX_MODE;
      break;
    case CookieSameSite::STRICT_MODE:
      expected_same_site = proto::CookieSameSite::STRICT_MODE;
      break;
  }

  return testing::ExplainMatchResult(
      AllOf(Property("name", &proto::CookieCraving::name, Eq(name)),
            Property("domain", &proto::CookieCraving::domain,
                     Eq(cookie.Domain())),
            Property("path", &proto::CookieCraving::path, Eq(cookie.Path())),
            Property("secure", &proto::CookieCraving::secure,
                     Eq(cookie.IsSecure())),
            Property("httponly", &proto::CookieCraving::httponly,
                     Eq(cookie.IsHttpOnly())),
            Property("same_site", &proto::CookieCraving::same_site,
                     Eq(expected_same_site))),
      arg, result_listener);
}

MATCHER(IsErrorRegistrationResult, "") {
  return arg.Visit(absl::Overload{
      [result_listener](const SessionError& error) {
        *result_listener << "is a SessionError of type "
                         << static_cast<int>(error.type);
        return true;
      },
      [result_listener](const std::unique_ptr<Session>& session) {
        *result_listener << "is a valid Session"
                         << (session ? " with ID " + session->id().value()
                                     : "");
        return false;
      },
      [result_listener](RegistrationResult::NoSessionConfigChange) {
        *result_listener << "is NoSessionConfigChange";
        return false;
      }});
}

std::optional<std::string> GetJwtClaimFromRequest(
    const test_server::HttpRequest& request,
    std::string_view claim_name) {
  auto resp_iter = request.headers.find(kSessionResponseHeaderName);
  if (resp_iter == request.headers.end()) {
    return std::nullopt;
  }
  return GetJwtClaim(resp_iter->second, claim_name);
}

std::optional<base::DictValue> Base64UrlEncodedJsonToDict(
    std::string_view input) {
  return base::Base64UrlDecode(input,
                               base::Base64UrlDecodePolicy::DISALLOW_PADDING)
      .and_then([](base::span<const uint8_t> json) {
        return base::JSONReader::ReadDict(base::as_string_view(json),
                                          base::JSON_PARSE_CHROMIUM_EXTENSIONS);
      });
}

TEST_F(RegistrationTest, BasicSuccess) {
  base::HistogramTester histogram_tester;
  server_.RegisterRequestHandler(base::BindLambdaForTesting(
      [](const test_server::HttpRequest& request)
          -> std::unique_ptr<test_server::HttpResponse> {
        auto resp_iter = request.headers.find(kSessionResponseHeaderName);
        EXPECT_TRUE(resp_iter != request.headers.end());
        if (resp_iter != request.headers.end()) {
          EXPECT_TRUE(VerifyEs256Jwt(resp_iter->second));
        }
        EXPECT_FALSE(GetJwtClaimFromRequest(request, "aud").has_value());
        return ReturnResponse(HTTP_OK, kSiteScopedValidJson, request);
      }));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  const Session& session = callback.outcome().SessionForTesting();
  proto::Session session_proto = session.ToProto();
  EXPECT_TRUE(session_proto.session_inclusion_rules().do_include_site());
  EXPECT_THAT(
      session_proto.session_inclusion_rules().url_rules(),
      ElementsAre(
          EqualsInclusionRule(proto::RuleType::INCLUDE, "trusted.a.test",
                              "/only_trusted_path"),
          EqualsInclusionRule(proto::RuleType::EXCLUDE, "a.test", "/refresh")));
  EXPECT_THAT(
      session_proto.cookie_cravings(),
      ElementsAre(EqualsCredential(
          "auth_cookie", "Domain=.a.test; Path=/; Secure; SameSite=None")));
  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.Registration.Network.Result", HTTP_OK, 1);
}

TEST_F(RegistrationTest, BasicSuccess_Es384) {
  server_.RegisterRequestHandler(
      base::BindRepeating([](const test_server::HttpRequest& request) {
        EXPECT_TRUE(VerifyEs384Jwt(CHECK_DEREF(
            base::FindOrNull(request.headers, kSessionResponseHeaderName))));
        return ReturnResponse(HTTP_OK, kSiteScopedValidJson, request);
      }));
  ASSERT_TRUE(server_.Start());

  TestRegistrationCallback callback;

  RegistrationRequestParam param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(
      param, {crypto::sign::ECDSA_SHA384, crypto::sign::ECDSA_SHA256},
      callback.callback());
  callback.WaitForCall();
  EXPECT_FALSE(callback.outcome().SessionErrorForTesting());
}

TEST_F(RegistrationTest, BasicSuccess_AudienceClaimEnabled) {
  AddScopedFeatureList().InitAndEnableFeature(
      features::kDeviceBoundSessionsIncludeAudienceClaim);
  base::HistogramTester histogram_tester;
  server_.RegisterRequestHandler(base::BindLambdaForTesting(
      [&](const test_server::HttpRequest& request)
          -> std::unique_ptr<test_server::HttpResponse> {
        auto resp_iter = request.headers.find(kSessionResponseHeaderName);
        EXPECT_TRUE(resp_iter != request.headers.end());
        if (resp_iter != request.headers.end()) {
          EXPECT_TRUE(VerifyEs256Jwt(resp_iter->second));
        }
        EXPECT_EQ(GetJwtClaimFromRequest(request, "aud"), GetBaseURL().spec());
        return ReturnResponse(HTTP_OK, kSiteScopedValidJson, request);
      }));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  const Session& session = callback.outcome().SessionForTesting();
  proto::Session session_proto = session.ToProto();
  EXPECT_TRUE(session_proto.session_inclusion_rules().do_include_site());
  EXPECT_THAT(
      session_proto.session_inclusion_rules().url_rules(),
      ElementsAre(
          EqualsInclusionRule(proto::RuleType::INCLUDE, "trusted.a.test",
                              "/only_trusted_path"),
          EqualsInclusionRule(proto::RuleType::EXCLUDE, "a.test", "/refresh")));
  EXPECT_THAT(
      session_proto.cookie_cravings(),
      ElementsAre(EqualsCredential(
          "auth_cookie", "Domain=.a.test; Path=/; Secure; SameSite=None")));
  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.Registration.Network.Result", HTTP_OK, 1);
}

TEST_F(RegistrationTest, SiteForCookiesUsedForStrictCookies) {
  server_.RegisterRequestHandler(
      base::BindRepeating([](const test_server::HttpRequest& request)
                              -> std::unique_ptr<test_server::HttpResponse> {
        auto response = std::make_unique<test_server::BasicHttpResponse>();
        response->set_code(HTTP_OK);
        response->AddCustomHeader(
            "Set-Cookie",
            "auth_cookie=test_value; SameSite=Strict; Secure; Path=/");
        response->set_content(kSiteScopedValidJson);
        return response;
      }));
  ASSERT_TRUE(server_.Start());

  TestRegistrationCallback callback;
  auto param = GetBasicParam();

  // Create an IsolationInfo with empty site_for_cookies, but provide an
  // explicit valid site_for_cookies.
  url::Origin origin = url::Origin::Create(GetBaseURL());
  IsolationInfo isolation_info = IsolationInfo::Create(
      IsolationInfo::RequestType::kOther, origin, origin, SiteForCookies());
  SiteForCookies site_for_cookies = SiteForCookies::FromOrigin(origin);

  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          isolation_info, site_for_cookies,
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  const Session& session = callback.outcome().SessionForTesting();
  EXPECT_EQ(session.id().value(), "session_id");

  base::test::TestFuture<const CookieList&> cookie_future;
  context_->cookie_store()->GetAllCookiesAsync(cookie_future.GetCallback());
  const CookieList& cookies = cookie_future.Get();
  ASSERT_EQ(cookies.size(), 1u);
  EXPECT_EQ(cookies[0].Name(), "auth_cookie");
}

TEST_F(RegistrationTest, VerifyTaskPriority) {
  unexportable_keys::MockUnexportableKeyService mock_service;
  mock_service.DelegateToService(unexportable_key_service());

  EXPECT_CALL(
      mock_service,
      SignSlowlyAsync(
          _, _, unexportable_keys::BackgroundTaskPriority::kUserVisible, _));

  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  auto request_param = RegistrationRequestParam::CreateForTesting(
      GURL("https://a.test"), kSessionIdentifier, kChallenge,
      /*authorization=*/std::nullopt);

  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          request_param, session_service(), mock_service, context_.get(),
          isolation_info, isolation_info.site_for_cookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kUserVisible);

  TestRegistrationCallback callback;
  fetcher->StartFetchWithExistingKey(request_param, CreateSigningKey(),
                                     callback.callback());
  callback.WaitForCall();
}

TEST_F(RegistrationTest, SigningKeyGenerationFailure) {
  unexportable_keys::MockUnexportableKeyService mock_service;

  EXPECT_CALL(mock_service, GenerateSigningKeySlowlyAsync)
      .WillOnce(RunOnceCallback<2>(
          base::unexpected(unexportable_keys::ServiceError::kCryptoApiFailed)));

  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  auto request_param = RegistrationRequestParam::CreateForTesting(
      GURL("https://a.test"), kSessionIdentifier, kChallenge,
      /*authorization=*/std::nullopt);

  auto fetcher = RegistrationFetcher::CreateFetcher(
      request_param, session_service(), mock_service, context_.get(),
      isolation_info, isolation_info.site_for_cookies(),
      /*net_log_source=*/std::nullopt,
      /*original_request_initiator=*/std::nullopt,
      unexportable_keys::BackgroundTaskPriority::kBestEffort);

  TestRegistrationCallback callback;
  fetcher->StartCreateTokenAndFetch(request_param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kSigningKeyGenerationError);
}

TEST_F(RegistrationTest, AttestationKeyGenerationFailure) {
  unexportable_keys::MockUnexportableKeyService mock_service;

  // The attestation key fails synchronously, so the fetch has already failed
  // and the fetcher must not start generating a signing key.
  EXPECT_CALL(mock_service, GenerateSigningKeySlowlyAsync).Times(0);

  // Mock attestation key generation to fail
  EXPECT_CALL(mock_service, GenerateAttestationKeySlowlyAsync)
      .WillOnce(RunOnceCallback<2>(
          base::unexpected(unexportable_keys::ServiceError::kCryptoApiFailed)));

  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  auto request_param = RegistrationRequestParam::CreateForTesting(
      GURL("https://a.test"), kSessionIdentifier, kChallenge,
      /*authorization=*/std::nullopt, AttestationMode::kRequired);

  auto fetcher = RegistrationFetcher::CreateFetcher(
      request_param, session_service(), mock_service, context_.get(),
      isolation_info, isolation_info.site_for_cookies(),
      /*net_log_source=*/std::nullopt,
      /*original_request_initiator=*/std::nullopt,
      unexportable_keys::BackgroundTaskPriority::kBestEffort);

  TestRegistrationCallback callback;
  fetcher->StartCreateTokenAndFetch(request_param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kAttestationKeyGenerationError);
}

// `UnexportableKeyServiceProxied` fails requests synchronously once its Mojo
// pipe is disconnected, and `SessionServiceImpl` deletes the fetcher from the
// completion callback. The fetcher must not be used after that.
TEST_F(RegistrationTest, AttestationKeyGenerationFailureDeletesFetcher) {
  unexportable_keys::MockUnexportableKeyService mock_service;
  EXPECT_CALL(mock_service, GenerateAttestationKeySlowlyAsync)
      .WillOnce(RunOnceCallback<2>(base::unexpected(
          unexportable_keys::ServiceError::kOperationCancelled)));
  EXPECT_CALL(mock_service, GenerateSigningKeySlowlyAsync).Times(0);

  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  auto request_param = RegistrationRequestParam::CreateForTesting(
      GURL("https://a.test"), /*session_identifier=*/std::nullopt, kChallenge,
      /*authorization=*/std::nullopt, AttestationMode::kRequired);

  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          request_param, session_service(), mock_service, context_.get(),
          isolation_info, isolation_info.site_for_cookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);

  std::optional<RegistrationResult> result;
  fetcher->StartCreateTokenAndFetch(
      request_param, CreateAlgArray(),
      base::BindLambdaForTesting(
          [&](RegistrationFetcher*, RegistrationResult registration_result) {
            fetcher.reset();
            result = std::move(registration_result);
          }));

  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->SessionErrorForTesting()->type,
            SessionError::kAttestationKeyGenerationError);
}

TEST_F(RegistrationTest, AttestationSigningKeyGenerationFailure) {
  unexportable_keys::MockUnexportableKeyService mock_service;

  // Mock signing key generation to fail
  EXPECT_CALL(mock_service, GenerateSigningKeySlowlyAsync)
      .WillOnce(RunOnceCallback<2>(
          base::unexpected(unexportable_keys::ServiceError::kCryptoApiFailed)));

  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  auto request_param = RegistrationRequestParam::CreateForTesting(
      GURL("https://a.test"), /*session_identifier=*/std::nullopt, kChallenge,
      /*authorization=*/std::nullopt, AttestationMode::kRequired);

  auto fetcher = RegistrationFetcher::CreateFetcher(
      request_param, session_service(), mock_service, context_.get(),
      isolation_info, isolation_info.site_for_cookies(),
      /*net_log_source=*/std::nullopt,
      /*original_request_initiator=*/std::nullopt,
      unexportable_keys::BackgroundTaskPriority::kBestEffort);

  TestRegistrationCallback callback;
  fetcher->StartCreateTokenAndFetch(request_param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kSigningKeyGenerationError);
}

TEST_F(RegistrationTest, AttestationKeyGenerationSuccess) {
  base::HistogramTester histogram_tester;
  server_.RegisterRequestHandler(
      base::BindRepeating([](const test_server::HttpRequest& request) {
        EXPECT_TRUE(VerifyEs256Jwt(CHECK_DEREF(
            base::FindOrNull(request.headers, kSessionResponseHeaderName))));
        return ReturnResponse(HTTP_OK, kSiteScopedValidJson, request);
      }));
  ASSERT_TRUE(server_.Start());

  EXPECT_CALL(
      session_service(),
      TryConsumeSigningQuota(SchemefulSite(GetBaseURL()),
                             SigningQuotaOperation::kAttestedRegistration))
      .WillOnce(Return(true));

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = RegistrationRequestParam::CreateForTesting(
      GetBaseURL(), /*session_identifier=*/std::nullopt,
      std::string(kChallenge),
      /*authorization=*/std::nullopt, AttestationMode::kRequired);
  auto fetcher = RegistrationFetcher::CreateFetcher(
      param, session_service(), unexportable_key_service(), context_.get(),
      IsolationInfo::CreateTransient(/*nonce=*/std::nullopt), SiteForCookies(),
      /*net_log_source=*/std::nullopt,
      /*original_request_initiator=*/std::nullopt,
      unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  const Session& session = callback.outcome().SessionForTesting();
  EXPECT_THAT(session.maybe_unexportable_attestation_key_id(),
              ValueIs(Optional(_)));

  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.Registration.Network.Result", HTTP_OK, 1);
}

TEST_F(RegistrationTest, AttestationSuccessWithChallenge) {
  AddScopedFeatureList().InitAndEnableFeature(
      features::kDeviceBoundSessionsIncludeAudienceClaim);
  base::HistogramTester histogram_tester;
  std::string outer_jwt;
  server_.RegisterRequestHandler(
      base::BindLambdaForTesting([&](const test_server::HttpRequest& request) {
        outer_jwt = CHECK_DEREF(
            base::FindOrNull(request.headers, kSessionResponseHeaderName));
        return ReturnResponse(HTTP_OK, kSiteScopedValidJson, request);
      }));
  ASSERT_TRUE(server_.Start());

  TestRegistrationCallback callback;
  GURL endpoint_with_query_and_fragment =
      GURL(base::StrCat({GetBaseURL().spec(), "?query=param#fragment"}));
  auto param = RegistrationRequestParam::CreateForTesting(
      endpoint_with_query_and_fragment, /*session_identifier=*/std::nullopt,
      std::string(kChallenge),
      /*authorization=*/std::nullopt, AttestationMode::kRequired);
  auto fetcher = RegistrationFetcher::CreateFetcher(
      param, session_service(), unexportable_key_service(), context_.get(),
      IsolationInfo::CreateTransient(/*nonce=*/std::nullopt), SiteForCookies(),
      /*net_log_source=*/std::nullopt,
      /*original_request_initiator=*/std::nullopt,
      unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();

  const Session& session = callback.outcome().SessionForTesting();
  EXPECT_THAT(session.maybe_unexportable_attestation_key_id(),
              ValueIs(Optional(_)));
  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.Registration.Network.Result", HTTP_OK, 1);

  EXPECT_TRUE(VerifyEs256Jwt(outer_jwt));

  std::vector<std::string> outer_sections = base::SplitString(
      outer_jwt, ".", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  ASSERT_EQ(outer_sections.size(), 3u);

  ASSERT_OK_AND_ASSIGN(base::DictValue outer_header,
                       Base64UrlEncodedJsonToDict(outer_sections[0]));
  EXPECT_THAT(outer_header, DictionaryHasValues(base::DictValue()
                                                    .Set("alg", "ES256")
                                                    .Set("typ", "dbsc+aik")
                                                    .Set("cty", "jwt")));
  EXPECT_TRUE(outer_header.FindDict("jwk"));

  ASSERT_OK_AND_ASSIGN(base::DictValue outer_payload,
                       Base64UrlEncodedJsonToDict(outer_sections[1]));
  EXPECT_THAT(outer_payload,
              DictionaryHasValue("aud", base::Value(GetBaseURL().spec())));

  const base::DictValue& att = CHECK_DEREF(outer_payload.FindDict("att"));
  EXPECT_THAT(att, DictionaryHasValue("fmt", base::Value("TPM")));
  EXPECT_THAT(att.FindString("stmt"), Pointee(Not(IsEmpty())));
  EXPECT_THAT(att.FindString("sig"), Pointee(Not(IsEmpty())));
  EXPECT_THAT(att.FindString("sub_key"), Pointee(Not(IsEmpty())));

  const std::string& inner_jwt = CHECK_DEREF(outer_payload.FindString("jti"));
  EXPECT_TRUE(VerifyEs256Jwt(inner_jwt));

  std::vector<std::string> inner_sections = base::SplitString(
      inner_jwt, ".", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  ASSERT_EQ(inner_sections.size(), 3u);

  ASSERT_OK_AND_ASSIGN(base::DictValue inner_header,
                       Base64UrlEncodedJsonToDict(inner_sections[0]));
  EXPECT_THAT(
      inner_header,
      DictionaryHasValues(
          base::DictValue().Set("alg", "ES256").Set("typ", "dbsc+jwt")));
  EXPECT_TRUE(inner_header.FindDict("jwk"));

  ASSERT_OK_AND_ASSIGN(base::DictValue inner_payload,
                       Base64UrlEncodedJsonToDict(inner_sections[1]));
  EXPECT_THAT(inner_payload,
              DictionaryHasValue("aud", base::Value(GetBaseURL().spec())));
  EXPECT_THAT(inner_payload,
              DictionaryHasValue("jti", base::Value(kChallenge)));
  EXPECT_EQ(*outer_payload.FindString("aud"), *inner_payload.FindString("aud"));
}

TEST_F(RegistrationTest, AttestationCertificationFailure) {
  unexportable_keys::MockUnexportableKeyService mock_service;
  mock_service.DelegateToService(unexportable_key_service());

  EXPECT_CALL(mock_service, CertifySlowlyAsync)
      .WillOnce(RunOnceCallback<4>(
          base::unexpected(unexportable_keys::ServiceError::kCryptoApiFailed)));

  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  auto request_param = RegistrationRequestParam::CreateForTesting(
      GURL("https://a.test"), /*session_identifier=*/std::nullopt,
      std::string(kChallenge),
      /*authorization=*/std::nullopt, AttestationMode::kRequired);

  auto fetcher = RegistrationFetcher::CreateFetcher(
      request_param, session_service(), mock_service, context_.get(),
      isolation_info, isolation_info.site_for_cookies(),
      /*net_log_source=*/std::nullopt,
      /*original_request_initiator=*/std::nullopt,
      unexportable_keys::BackgroundTaskPriority::kBestEffort);

  TestRegistrationCallback callback;
  fetcher->StartCreateTokenAndFetch(request_param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kAttestationCertificationError);
}

TEST_F(RegistrationTest, AttestationInnerSigningFailure) {
  unexportable_keys::MockUnexportableKeyService mock_service;
  mock_service.DelegateToService(unexportable_key_service());

  EXPECT_CALL(mock_service, SignSlowlyAsync)
      .WillOnce(RunOnceCallback<3>(
          base::unexpected(unexportable_keys::ServiceError::kCryptoApiFailed)));

  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  auto request_param = RegistrationRequestParam::CreateForTesting(
      GURL("https://a.test"), /*session_identifier=*/std::nullopt,
      std::string(kChallenge),
      /*authorization=*/std::nullopt, AttestationMode::kRequired);

  auto fetcher = RegistrationFetcher::CreateFetcher(
      request_param, session_service(), mock_service, context_.get(),
      isolation_info, isolation_info.site_for_cookies(),
      /*net_log_source=*/std::nullopt,
      /*original_request_initiator=*/std::nullopt,
      unexportable_keys::BackgroundTaskPriority::kBestEffort);

  TestRegistrationCallback callback;
  fetcher->StartCreateTokenAndFetch(request_param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kSigningError);
}

TEST_F(RegistrationTest, AttestationOuterSigningFailure) {
  unexportable_keys::MockUnexportableKeyService mock_service;
  mock_service.DelegateToService(unexportable_key_service());

  EXPECT_CALL(mock_service, SignSlowlyAsync)
      .WillOnce(DoDefault())
      .WillOnce(RunOnceCallback<3>(
          base::unexpected(unexportable_keys::ServiceError::kCryptoApiFailed)));

  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  auto request_param = RegistrationRequestParam::CreateForTesting(
      GURL("https://a.test"), /*session_identifier=*/std::nullopt,
      std::string(kChallenge),
      /*authorization=*/std::nullopt, AttestationMode::kRequired);

  auto fetcher = RegistrationFetcher::CreateFetcher(
      request_param, session_service(), mock_service, context_.get(),
      isolation_info, isolation_info.site_for_cookies(),
      /*net_log_source=*/std::nullopt,
      /*original_request_initiator=*/std::nullopt,
      unexportable_keys::BackgroundTaskPriority::kBestEffort);

  TestRegistrationCallback callback;
  fetcher->StartCreateTokenAndFetch(request_param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kAttestationSigningError);
}

TEST_F(RegistrationTest, NoScopeJson) {
  constexpr char kTestingJson[] =
      R"({
  "session_identifier": "session_id",
  "credentials": [{
    "type": "cookie",
    "name": "auth_cookie",
    "attributes": "Domain=example.com; Path=/; Secure; SameSite=None"
  }]
})";
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kTestingJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kMissingScope);
}

TEST_F(RegistrationTest, NoSessionIdJson) {
  constexpr char kTestingJson[] =
      R"({
  "scope": {
    "include_site": true
  },
  "credentials": [{
    "type": "cookie",
    "name": "auth_cookie",
    "attributes": "Domain=example.com; Path=/; Secure; SameSite=None"
  }]
})";
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kTestingJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kInvalidSessionId);
}

TEST_F(RegistrationTest, EmptySessionIdJson) {
  constexpr char kTestingJson[] =
      R"({
  "session_identifier": "",
  "scope": {
    "include_site": true
  },
  "credentials": [{
    "type": "cookie",
    "name": "auth_cookie",
    "attributes": "Domain=example.com; Path=/; Secure; SameSite=None"
  }]
})";
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kTestingJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kInvalidSessionId);
}

TEST_F(RegistrationTest, SpecificationNotDictJson) {
  constexpr char kTestingJson[] =
      R"({
  "session_identifier": "session_id",
  "scope": {
    "include_site": true,
    "scope_specification" : [
      "type", "domain", "path"
    ]
  },
  "credentials": [{
    "type": "cookie",
    "name": "auth_cookie",
    "attributes": "Domain=example.com; Path=/; Secure; SameSite=None"
  }]
})";

  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kTestingJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kInvalidScopeSpecification);
}

TEST_F(RegistrationTest, MissingPathDefaults) {
  constexpr char kTestingJson[] =
      R"({
  "session_identifier": "session_id",
  "refresh_url": "/refresh",
  "scope": {
    "include_site": true,
    "scope_specification" : [
      {
        "type": "include",
        "domain": "trusted.a.test"
      },
      {
        "type": "exclude",
        "domain": "new.a.test",
        "path": "/only_trusted_path"
      }
    ]
  },
  "credentials": [{
    "type": "cookie",
    "name": "other_cookie",
    "attributes": "Domain=a.test; Path=/; Secure; SameSite=None"
  }]
})";

  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kTestingJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  const auto& session = callback.outcome().SessionForTesting();
  proto::Session session_proto = session.ToProto();
  EXPECT_THAT(
      session_proto.session_inclusion_rules().url_rules(),
      ElementsAre(
          EqualsInclusionRule(proto::RuleType::INCLUDE, "trusted.a.test", "/"),
          EqualsInclusionRule(proto::RuleType::EXCLUDE, "new.a.test",
                              "/only_trusted_path"),
          EqualsInclusionRule(proto::RuleType::EXCLUDE, "a.test", "/refresh")));
}

TEST_F(RegistrationTest, MissingDomainDefaults) {
  constexpr char kTestingJson[] =
      R"({
  "session_identifier": "session_id",
  "refresh_url": "/refresh",
  "scope": {
    "include_site": true,
    "scope_specification" : [
      {
        "type": "include",
        "path": "/included"
      },
      {
        "type": "exclude",
        "domain": "new.a.test",
        "path": "/only_trusted_path"
      }
    ]
  },
  "credentials": [{
    "type": "cookie",
    "name": "other_cookie",
    "attributes": "Domain=a.test; Path=/; Secure; SameSite=None"
  }]
})";

  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kTestingJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  const auto& session = callback.outcome().SessionForTesting();
  proto::Session session_proto = session.ToProto();
  EXPECT_THAT(
      session_proto.session_inclusion_rules().url_rules(),
      ElementsAre(
          EqualsInclusionRule(proto::RuleType::INCLUDE, "*", "/included"),
          EqualsInclusionRule(proto::RuleType::EXCLUDE, "new.a.test",
                              "/only_trusted_path"),
          EqualsInclusionRule(proto::RuleType::EXCLUDE, "a.test", "/refresh")));
}

TEST_F(RegistrationTest, MissingRefreshUrlDefault) {
  constexpr char kTestingJson[] =
      R"({
  "session_identifier": "session_id",
  "scope": {
    "include_site": true,
    "scope_specification" : [
      {
        "type": "include",
        "domain": "trusted.a.test"
      },
      {
        "type": "exclude",
        "domain": "new.a.test",
        "path": "/only_trusted_path"
      }
    ]
  },
  "credentials": [{
    "type": "cookie",
    "name": "other_cookie",
    "attributes": "Domain=a.test; Path=/; Secure; SameSite=None"
  }]
})";

  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kTestingJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  const auto& session = callback.outcome().SessionForTesting();
  EXPECT_EQ(session.refresh_url(), GetBaseURL());
}

TEST_F(RegistrationTest, OneSpecTypeInvalid) {
  constexpr char kTestingJson[] =
      R"({
  "session_identifier": "session_id",
  "scope": {
    "include_site": true,
    "scope_specification" : [
      {
        "type": "invalid",
        "domain": "trusted.example.com",
        "path": "/only_trusted_path"
      },
      {
        "type": "exclude",
        "domain": "new.example.com",
        "path": "/only_trusted_path"
      }
    ]
  },
  "credentials": [{
    "type": "cookie",
    "name": "auth_cookie",
    "attributes": "Domain=example.com; Path=/; Secure; SameSite=None"
  }]
})";

  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kTestingJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kInvalidScopeSpecificationType);
}

TEST_F(RegistrationTest, InvalidTypeSpecList) {
  constexpr char kTestingJson[] =
      R"({
  "session_identifier": "session_id",
  "refresh_url": "/refresh",
  "scope": {
    "include_site": true,
    "scope_specification" : "missing"
  },
  "credentials": [{
    "type": "cookie",
    "name": "auth_cookie",
    "attributes": "Domain=a.test; Path=/; Secure; SameSite=None"
  }]
})";

  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kTestingJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  const auto& session = callback.outcome().SessionForTesting();
  proto::Session session_proto = session.ToProto();
  EXPECT_TRUE(session_proto.session_inclusion_rules().do_include_site());
  EXPECT_THAT(session_proto.session_inclusion_rules().url_rules(),
              ElementsAre(EqualsInclusionRule(proto::RuleType::EXCLUDE,
                                              "a.test", "/refresh")));
}

TEST_F(RegistrationTest, TypeIsNotCookie) {
  constexpr char kTestingJson[] =
      R"({
  "session_identifier": "session_id",
  "scope": {
    "include_site": true
  },
  "credentials": [{
    "type": "sync auth",
    "name": "auth_cookie",
    "attributes": "Domain=example.com; Path=/; Secure; SameSite=None"
  }]
})";

  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kTestingJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kInvalidCredentialsType);
}

TEST_F(RegistrationTest, TwoTypesCookie_NotCookie) {
  constexpr char kTestingJson[] =
      R"({
  "session_identifier": "session_id",
  "scope": {
    "include_site": true
  },
  "credentials": [
    {
      "type": "cookie",
      "name": "auth_cookie",
      "attributes": "Domain=example.com; Path=/; Secure; SameSite=None"
    },
    {
      "type": "sync auth",
      "name": "auth_cookie",
      "attributes": "Domain=example.com; Path=/; Secure; SameSite=None"
    }
  ]
})";

  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kTestingJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kInvalidCredentialsType);
}

TEST_F(RegistrationTest, TwoTypesNotCookie_Cookie) {
  constexpr char kTestingJson[] =
      R"({
  "session_identifier": "session_id",
  "scope": {
    "include_site": true
  },
  "credentials": [
    {
      "type": "sync auth",
      "name": "auth_cookie",
      "attributes": "Domain=example.com; Path=/; Secure; SameSite=None"
    },
    {
      "type": "cookie",
      "name": "auth_cookie",
      "attributes": "Domain=example.com; Path=/; Secure; SameSite=None"
    }
  ]
})";

  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kTestingJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kInvalidCredentialsType);
}

TEST_F(RegistrationTest, CredEntryWithoutDict) {
  constexpr char kTestingJson[] =
      R"({
  "session_identifier": "session_id",
  "scope": {
    "include_site": true
  },
  "credentials": [{
    "type": "cookie",
    "name": "auth_cookie",
    "attributes": "Domain=example.com; Path=/; Secure; SameSite=None"
  },
  "test"]
})";

  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kTestingJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kInvalidCredentialsConfig);
}

TEST_F(RegistrationTest, CredEntryWithoutAttributes) {
  constexpr char kTestingJson[] =
      R"({
  "session_identifier": "session_id",
  "scope": {
    "include_site": true
  },
  "credentials": [{
    "type": "cookie",
    "name": "auth_cookie"
  }]
})";

  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kTestingJson));
  ASSERT_TRUE(server_.Start());

  // Since the cookie has no attributes, it's SameSite Lax. We set
  // a same-origin initiator to avoid registration being rejected,
  auto origin = url::Origin::Create(GetBaseURL());
  auto isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther, origin, origin,
      net::SiteForCookies::FromOrigin(origin));

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          isolation_info, isolation_info.site_for_cookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/origin,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  callback.outcome().SessionForTesting();
}

TEST_F(RegistrationTest, CredEntryWithEmptyName) {
  constexpr char kTestingJson[] =
      R"({
  "session_identifier": "session_id",
  "scope": {
    "include_site": true
  },
  "credentials": [{
    "type": "cookie",
    "name": "",
    "attributes": "Domain=example.com; Path=/; Secure; SameSite=None"
  }]
})";

  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kTestingJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kInvalidCredentialsEmptyName);
}

TEST_F(RegistrationTest, ReturnTextFile) {
  server_.RegisterRequestHandler(base::BindRepeating(&ReturnTextResponse));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  RegistrationRequestParam params = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          params, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(params, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kInvalidConfigJson);
}

TEST_F(RegistrationTest, ReturnInvalidJson) {
  std::string invalid_json = "*{}";
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, invalid_json));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  RegistrationRequestParam param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kInvalidConfigJson);
}

TEST_F(RegistrationTest, ReturnEmptyJson) {
  std::string empty_json = "{}";
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, empty_json));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  RegistrationRequestParam param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kInvalidSessionId);
}

TEST_F(RegistrationTest, NetworkErrorServerShutdown) {
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(server_.Start());
  GURL url = server_.GetURL("/");
  ASSERT_TRUE(server_.ShutdownAndWaitUntilComplete());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  RegistrationRequestParam param = GetBasicParam(url);
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kNetError);

  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.Registration.Network.Result",
      net::ERR_CONNECTION_REFUSED, 1);
}

TEST_F(RegistrationTest, NetworkErrorInvalidResponse) {
  server_.RegisterRequestHandler(base::BindRepeating(&ReturnInvalidResponse));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  RegistrationRequestParam param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kNetError);
}

TEST_F(RegistrationTest, ResponseErrorCaptured) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_NOT_FOUND, "Not Found Body"));
  ASSERT_TRUE(server_.Start());

  TestRegistrationCallback callback;

  RegistrationRequestParam param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();

  SessionError::ErrorType error =
      callback.outcome().SessionErrorForTesting()->type;
  EXPECT_EQ(error, SessionError::kPersistentHttpError);
  std::optional<FailedRequest> failed_request =
      callback.outcome().SessionErrorForTesting()->failed_request;
  EXPECT_EQ(failed_request->request_url, GetBaseURL());
  EXPECT_EQ(failed_request->net_error, std::nullopt);
  EXPECT_EQ(failed_request->response_error, 404);
  EXPECT_EQ(failed_request->response_error_body, "Not Found Body");
}

TEST_F(RegistrationTest, NetErrorCaptured) {
  ASSERT_TRUE(server_.Start());
  GURL url = server_.GetURL("/");
  ASSERT_TRUE(server_.ShutdownAndWaitUntilComplete());

  TestRegistrationCallback callback;

  RegistrationRequestParam param = GetBasicParam(url);
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();

  SessionError::ErrorType error =
      callback.outcome().SessionErrorForTesting()->type;
  EXPECT_EQ(error, SessionError::kNetError);
  std::optional<FailedRequest> failed_request =
      callback.outcome().SessionErrorForTesting()->failed_request;
  EXPECT_EQ(failed_request->request_url, url);
  EXPECT_EQ(failed_request->net_error, net::ERR_CONNECTION_REFUSED);
  EXPECT_EQ(failed_request->response_error, std::nullopt);
  EXPECT_EQ(failed_request->response_error_body, std::nullopt);
}

TEST_F(RegistrationTest, ServerError407) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_PROXY_AUTHENTICATION_REQUIRED,
                          kSiteScopedValidJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  RegistrationRequestParam param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kNetError);
}

TEST_F(RegistrationTest, ServerError400) {
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnResponse, HTTP_BAD_REQUEST, kSiteScopedValidJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  RegistrationRequestParam param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kPersistentHttpError);
}

TEST_F(RegistrationTest, ServerError500) {
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnResponse, HTTP_INTERNAL_SERVER_ERROR, kSiteScopedValidJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  RegistrationRequestParam param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kTransientHttpError);
}

TEST_F(RegistrationTest, ServerError429) {
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnResponse, HTTP_TOO_MANY_REQUESTS, kSiteScopedValidJson));
  ASSERT_TRUE(server_.Start());

  TestRegistrationCallback callback;

  RegistrationRequestParam param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kTransientHttpError);
}

// A 429 on refresh is a transient error that does not terminate the session
// and is not retried immediately.
TEST_F(RegistrationTest, ServerError429OnRefresh) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kDeviceBoundSessionsRetryTransientRefreshErrors);

  int request_count = 0;
  server_.RegisterRequestHandler(base::BindLambdaForTesting(
      [&request_count](const test_server::HttpRequest& request) {
        request_count++;
        return ReturnResponse(HTTP_TOO_MANY_REQUESTS, "", request);
      }));
  ASSERT_TRUE(server_.Start());

  TestRegistrationCallback callback;
  auto param = RegistrationRequestParam::CreateForTesting(
      GetBaseURL(), kSessionIdentifier, kChallenge,
      /*authorization=*/std::nullopt);
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartFetchWithExistingKey(param, CreateSigningKey(),
                                     callback.callback());
  callback.WaitForCall();

  const SessionError* error = callback.outcome().SessionErrorForTesting();
  ASSERT_TRUE(error);
  EXPECT_EQ(error->type, SessionError::kTransientHttpError);
  EXPECT_FALSE(error->GetDeletionReason().has_value());
  EXPECT_EQ(request_count, 1);
}

TEST_F(RegistrationTest, ServerErrorReturnOne403ThenSuccess) {
  auto* container = new ForbiddenThenSuccessResponseContainer(1);
  server_.RegisterRequestHandler(base::BindRepeating(
      &ForbiddenThenSuccessResponseContainer::Return, base::Owned(container)));
  ASSERT_TRUE(server_.Start());

  std::unique_ptr<Session> session = CreateTestSession(kSessionIdentifier);
  session->set_cached_challenge("challenge");
  EXPECT_CALL(
      session_service(),
      GetSession(SessionKey{SchemefulSite(GetBaseURL()), session->id()}))
      .WillRepeatedly(Return(session.get()));

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = RegistrationRequestParam::CreateForTesting(
      GetBaseURL(), kSessionIdentifier, std::string(kChallenge),
      /*authorization=*/std::nullopt);
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  const auto& result_session = callback.outcome().SessionForTesting();
  proto::Session session_proto = result_session.ToProto();
  EXPECT_TRUE(session_proto.session_inclusion_rules().do_include_site());
  EXPECT_THAT(
      session_proto.session_inclusion_rules().url_rules(),
      ElementsAre(
          EqualsInclusionRule(proto::RuleType::INCLUDE, "trusted.a.test",
                              "/only_trusted_path"),
          EqualsInclusionRule(proto::RuleType::EXCLUDE, "a.test", "/refresh")));
  EXPECT_THAT(
      session_proto.cookie_cravings(),
      ElementsAre(EqualsCredential(
          "auth_cookie", "Domain=.a.test; Path=/; Secure; SameSite=None")));
}

// Redirects to `path` on `host`. The port comes from `request.base_url`,
// because `EmbeddedTestServer` assigns it dynamically.
std::unique_ptr<test_server::HttpResponse> ReturnRedirect(
    std::string_view host,
    std::string_view path,
    const test_server::HttpRequest& request) {
  GURL::Replacements replacements;
  replacements.SetHostStr(host);
  replacements.SetPathStr(path);
  auto response = std::make_unique<test_server::BasicHttpResponse>();
  response->set_code(HTTP_FOUND);
  response->AddCustomHeader(
      "Location", request.base_url.ReplaceComponents(replacements).spec());
  return response;
}

// Counts requests in `hits` before running `callback`. `hits` is atomic
// because `EmbeddedTestServer` runs handlers on its own thread.
std::unique_ptr<test_server::HttpResponse> CountRequest(
    std::atomic<int>* hits,
    const test_server::EmbeddedTestServer::HandleRequestCallback& callback,
    const test_server::HttpRequest& request) {
  ++*hits;
  return callback.Run(request);
}

std::unique_ptr<test_server::HttpResponse> CheckRedirect(
    bool* redirect_followed_out,
    const test_server::HttpRequest& request) {
  if (request.relative_url != kRedirectPath) {
    return nullptr;
  }

  *redirect_followed_out = true;
  return ReturnResponse(HTTP_OK, kSiteScopedValidJson, request);
}

// Should be allowed: https://a.test -> https://a.test/redirect.
TEST_F(RegistrationTest, FollowHttpsToHttpsRedirect) {
  bool followed = false;
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "a.test", "/",
      base::BindRepeating(&ReturnRedirect, "a.test", kRedirectPath)));
  server_.RegisterRequestHandler(
      base::BindRepeating(&CheckRedirect, &followed));
  // Required to add a certificate for a.test, which is used below.
  server_.SetSSLConfig(EmbeddedTestServer::CERT_TEST_NAMES);
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  RegistrationRequestParam param = GetBasicParam(server_.GetURL("a.test", "/"));
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();

  EXPECT_TRUE(followed);
  callback.outcome().SessionForTesting();
}

TEST_F(RegistrationTest, Registration_RedirectToCrossOrigin_Fails) {
  bool followed = false;
  server_.RegisterRequestHandler(base::BindLambdaForTesting(
      [&](const test_server::HttpRequest& request)
          -> std::unique_ptr<test_server::HttpResponse> {
        if (request.relative_url == "/") {
          auto response = std::make_unique<test_server::BasicHttpResponse>();
          response->set_code(HTTP_FOUND);
          response->AddCustomHeader(
              "Location",
              server_.GetURL("subdomain.a.test", "/redirect_dest").spec());
          response->set_content("Redirected");
          response->set_content_type("text/plain");
          return response;
        }
        if (request.relative_url == "/redirect_dest") {
          followed = true;
          return ReturnResponse(HTTP_OK, R"json(
            {
              "session_identifier": "session_id",
              "credentials": [
                {
                  "type": "cookie",
                  "name": "auth_cookie",
                  "attributes": "Domain=.a.test; Path=/; Secure; SameSite=None"
                }
              ],
              "scope": {
                "origin": "https://a.test",
                "include_site": false
              }
            }
          )json",
                                request);
        }
        return nullptr;
      }));

  server_.SetSSLConfig(EmbeddedTestServer::CERT_TEST_NAMES);
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  RegistrationRequestParam param = GetBasicParam(server_.GetURL("a.test", "/"));
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());

  callback.WaitForCall();

  EXPECT_TRUE(followed);
  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kCrossOriginRegistrationSiteNotIncluded);
}

// A valid config that any host on b.test can serve. The session is for the
// serving origin only (no scope origin, `include_site: false`), so no
// .well-known check runs.
constexpr char kCrossSiteOriginScopedJson[] = R"json({
  "session_identifier": "session_id",
  "scope": {"include_site": false},
  "credentials": [{
    "type": "cookie",
    "name": "auth_cookie",
    "attributes": "Domain=b.test; Path=/; Secure; SameSite=None"
  }]
})json";

// Registers a session at https://a.test/redirect, where each test decides
// where the redirect leads. b.test is a different site from a.test.
class RegistrationRedirectTest : public RegistrationTest {
 protected:
  // A valid config for a session that includes all of b.test. Served by
  // b.test itself, it skips the .well-known check because the serving host is
  // the scope origin's host.
  static constexpr char kCrossSiteSiteScopedJson[] = R"json({
    "session_identifier": "session_id",
    "refresh_url": "/refresh",
    "scope": {"origin": "https://b.test", "include_site": true},
    "credentials": [{
      "type": "cookie",
      "name": "auth_cookie",
      "attributes": "Domain=b.test; Path=/; Secure; SameSite=None"
    }]
  })json";

  GURL RegistrationUrl() { return server_.GetURL("a.test", "/redirect"); }

  void AddRedirect(std::string_view from_host,
                   std::string_view from_path,
                   std::string_view to_host,
                   std::string_view to_path) {
    server_.RegisterRequestHandler(base::BindRepeating(
        &ReturnForHostAndPath, from_host, from_path,
        base::BindRepeating(&ReturnRedirect, to_host, to_path)));
  }

  // Serves `body` at `host` + `path` and counts requests in `hits`.
  void AddTarget(std::string_view host,
                 std::string_view path,
                 std::string body,
                 std::atomic<int>* hits) {
    server_.RegisterRequestHandler(base::BindRepeating(
        &ReturnForHostAndPath, host, path,
        base::BindRepeating(
            &CountRequest, hits,
            base::BindRepeating(&ReturnResponse, HTTP_OK, std::move(body)))));
  }

  RegistrationResult Fetch() {
    base::test::TestFuture<RegistrationFetcher*, RegistrationResult> future;
    RegistrationRequestParam param = GetBasicParam(RegistrationUrl());
    std::unique_ptr<RegistrationFetcher> fetcher =
        RegistrationFetcher::CreateFetcher(
            param, session_service(), unexportable_key_service(),
            context_.get(),
            IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
            SiteForCookies(),
            /*net_log_source=*/std::nullopt,
            /*original_request_initiator=*/std::nullopt,
            unexportable_keys::BackgroundTaskPriority::kBestEffort);
    fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                      future.GetCallback());
    return std::get<1>(future.Take());
  }

  // Expects `result` to reject the session config that another site served.
  void ExpectCrossSiteConfigRejected(const RegistrationResult& result) {
    const SessionError* error = result.SessionErrorForTesting();
    ASSERT_NE(error, nullptr);
    EXPECT_EQ(error->type, SessionError::kCrossSiteRegistrationSessionConfig);
  }

  base::HistogramTester histogram_tester_;
};

// A registration may not create a session for another site, so a session
// config that another site serves after a redirect is rejected.
TEST_F(RegistrationRedirectTest, CrossSiteConfigRejected) {
  std::atomic<int> target_hits = 0;
  AddRedirect("a.test", "/redirect", "b.test", "/reg");
  AddTarget("b.test", "/reg", kCrossSiteSiteScopedJson, &target_hits);
  ASSERT_TRUE(server_.Start());

  ExpectCrossSiteConfigRejected(Fetch());
  EXPECT_EQ(target_hits.load(), 1);
}

// The same holds for a session scoped to the origin that serves its config.
TEST_F(RegistrationRedirectTest, CrossSiteOriginScopedConfigRejected) {
  std::atomic<int> target_hits = 0;
  AddRedirect("a.test", "/redirect", "b.test", "/reg");
  AddTarget("b.test", "/reg", kCrossSiteOriginScopedJson, &target_hits);
  ASSERT_TRUE(server_.Start());

  ExpectCrossSiteConfigRejected(Fetch());
  EXPECT_EQ(target_hits.load(), 1);
}

// Like a refresh, a registration may bounce through another site as long as
// the registering site serves the session config.
TEST_F(RegistrationRedirectTest, CrossSiteBounceBackAllowed) {
  std::atomic<int> bounce_hits = 0;
  std::atomic<int> target_hits = 0;
  AddRedirect("a.test", "/redirect", "b.test", "/bounce");
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "b.test", "/bounce",
      base::BindRepeating(
          &CountRequest, &bounce_hits,
          base::BindRepeating(&ReturnRedirect, "a.test", "/reg"))));
  AddTarget("a.test", "/reg", kSiteScopedValidJson, &target_hits);
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = Fetch();
  ASSERT_EQ(result.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(SchemefulSite(result.SessionForTesting().origin()),
            SchemefulSite(RegistrationUrl()));
  EXPECT_EQ(bounce_hits.load(), 1);
  EXPECT_EQ(target_hits.load(), 1);
}

// Redirects to another origin on the same site are still followed, and the
// session config is validated against the URL that served it.
TEST_F(RegistrationRedirectTest, SameSiteCrossOriginFollowed) {
  std::atomic<int> target_hits = 0;
  AddRedirect("a.test", "/redirect", "sub.a.test", "/reg");
  AddTarget("sub.a.test", "/reg", kOriginScopedValidJson, &target_hits);
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = Fetch();
  ASSERT_EQ(result.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(result.SessionForTesting().origin(),
            url::Origin::Create(server_.GetURL("sub.a.test", "/")));
  EXPECT_EQ(target_hits.load(), 1);
  histogram_tester_.ExpectUniqueSample(
      "Net.DeviceBoundSessions.Registration.Network.Result", HTTP_OK, 1);
}

// The kill switch restores accepting session configs that other sites serve.
TEST_F(RegistrationRedirectTest, CrossSiteAllowedWhenKillSwitchDisabled) {
  AddScopedFeatureList().InitAndDisableFeature(
      kDeviceBoundSessionsRequireSameSiteRegistration);
  std::atomic<int> target_hits = 0;
  AddRedirect("a.test", "/redirect", "b.test", "/reg");
  AddTarget("b.test", "/reg", kCrossSiteOriginScopedJson, &target_hits);
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = Fetch();
  ASSERT_EQ(result.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(result.SessionForTesting().origin(),
            url::Origin::Create(server_.GetURL("b.test", "/")));
  EXPECT_EQ(target_hits.load(), 1);
}

TEST_F(RegistrationTest, ServerAuthFromCacheUsedDespiteUrlCredentials) {
  test_server::RegisterBasicAuthHandler(server_, "cached_user", "secret");
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kSiteScopedValidJson));
  ASSERT_TRUE(server_.Start());

  // `SelectPreemptiveAuth()` skips URLs with a username, so the initial POST
  // hits the 401 challenge. Without `LOAD_DO_NOT_USE_EMBEDDED_IDENTITY`, the
  // URL identity would overwrite and evict the cached entry and fail with 401.
  const GURL reg_url =
      WithCredentials(server_.GetURL("a.test", "/reg"), "url_user", "wrong");
  const url::SchemeHostPort scheme_host_port(reg_url);
  HttpAuthCache* auth_cache =
      context_->http_transaction_factory()->GetSession()->http_auth_cache();
  ASSERT_NE(auth_cache, nullptr);
  auth_cache->Add(scheme_host_port, HttpAuth::AUTH_SERVER, "TestServer",
                  HttpAuth::AUTH_SCHEME_BASIC, NetworkAnonymizationKey(),
                  "Basic realm=\"TestServer\"",
                  AuthCredentials(u"cached_user", u"secret"), "/");

  RegistrationResult result = RunRegistration(GetBasicParam(reg_url));

  EXPECT_EQ(result.SessionForTesting().id(), Session::Id(kSessionIdentifier));
  HttpAuthCache::Entry* entry =
      auth_cache->LookupByPath(scheme_host_port, HttpAuth::AUTH_SERVER,
                               NetworkAnonymizationKey(), "/reg");
  ASSERT_NE(entry, nullptr);
  EXPECT_EQ(entry->credentials().username(), u"cached_user");
  EXPECT_EQ(entry->credentials().password(), u"secret");
}

TEST_F(RegistrationTest,
       RedirectToUrlWithCredentialsDoesNotUseEmbeddedIdentity) {
  test_server::RegisterDefaultHandlers(&server_);
  ASSERT_TRUE(server_.Start());

  const GURL b_target = WithCredentials(server_.GetURL("b.test", "/auth-basic"),
                                        "sample_user", "secret");
  const GURL redirect_url = server_.GetURL(
      "a.test", base::StrCat({"/server-redirect-307?", b_target.spec()}));

  RegistrationResult result = RunRegistration(GetBasicParam(redirect_url));

  const SessionError* error = result.SessionErrorForTesting();
  ASSERT_NE(error, nullptr);
  EXPECT_EQ(error->type, SessionError::kPersistentHttpError);
  ASSERT_TRUE(error->failed_request.has_value());
  EXPECT_EQ(error->failed_request->response_error, HTTP_UNAUTHORIZED);
  EXPECT_EQ(context_->http_transaction_factory()
                ->GetSession()
                ->http_auth_cache()
                ->GetEntriesSizeForTesting(),
            0u);
}

TEST_F(RegistrationTest, DirectUrlWithCredentialsDoesNotUseEmbeddedIdentity) {
  test_server::RegisterBasicAuthHandler(server_, "sample_user", "secret");
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kSiteScopedValidJson));
  ASSERT_TRUE(server_.Start());

  const GURL a_target = WithCredentials(server_.GetURL("a.test", "/reg"),
                                        "sample_user", "secret");

  RegistrationResult result = RunRegistration(GetBasicParam(a_target));

  const SessionError* error = result.SessionErrorForTesting();
  ASSERT_NE(error, nullptr);
  EXPECT_EQ(error->type, SessionError::kPersistentHttpError);
  ASSERT_TRUE(error->failed_request.has_value());
  EXPECT_EQ(error->failed_request->response_error, HTTP_UNAUTHORIZED);
  EXPECT_EQ(context_->http_transaction_factory()
                ->GetSession()
                ->http_auth_cache()
                ->GetEntriesSizeForTesting(),
            0u);
}

TEST_F(RegistrationTest,
       DirectUrlWithCredentialsUsesEmbeddedIdentityWhenDisabled) {
  AddScopedFeatureList().InitAndDisableFeature(
      kDeviceBoundSessionsIgnoreUrlCredentials);

  test_server::RegisterBasicAuthHandler(server_, "sample_user", "secret");
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kSiteScopedValidJson));
  ASSERT_TRUE(server_.Start());

  const GURL a_target = WithCredentials(server_.GetURL("a.test", "/reg"),
                                        "sample_user", "secret");

  RegistrationResult result = RunRegistration(GetBasicParam(a_target));

  EXPECT_EQ(result.SessionForTesting().id(), Session::Id(kSessionIdentifier));
}

TEST_F(RegistrationTest, FailOnSslErrorExpired) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kSiteScopedValidJson));
  server_.SetSSLConfig(net::EmbeddedTestServer::CERT_EXPIRED);
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  RegistrationRequestParam param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());

  callback.WaitForCall();
  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kNetError);
}

std::unique_ptr<test_server::HttpResponse> ReturnResponseForRefreshRequest(
    const test_server::HttpRequest& request) {
  auto response = std::make_unique<test_server::BasicHttpResponse>();

  auto resp_iter = request.headers.find(kSessionResponseHeaderName);
  std::string session_response =
      resp_iter != request.headers.end() ? resp_iter->second : "";
  if (session_response.empty()) {
    const auto session_iter = request.headers.find(kSessionIdHeaderName);
    EXPECT_TRUE(session_iter != request.headers.end() &&
                !session_iter->second.empty());

    response->set_code(HTTP_FORBIDDEN);
    response->AddCustomHeader(kSessionChallengeHeaderName,
                              R"("test_challenge";id="session_id")");
    return response;
  }

  response->set_code(HTTP_OK);
  response->set_content_type("application/json");
  response->set_content(kSiteScopedValidJson);
  return response;
}

TEST_F(RegistrationTest, BasicSuccessForExistingKey) {
  base::HistogramTester histogram_tester;
  server_.RegisterRequestHandler(base::BindLambdaForTesting(
      [](const test_server::HttpRequest& request)
          -> std::unique_ptr<test_server::HttpResponse> {
        EXPECT_TRUE(request.headers.find(kSessionResponseHeaderName) !=
                    request.headers.end());
        EXPECT_FALSE(GetJwtClaimFromRequest(request, "aud").has_value());
        return ReturnResponse(HTTP_OK, kSiteScopedValidJson, request);
      }));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  auto request_param = RegistrationRequestParam::CreateForTesting(
      GetBaseURL(), kSessionIdentifier, kChallenge,
      /*authorization=*/std::nullopt);
  UnexportableSigningKeyId key = CreateSigningKey();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          request_param, session_service(), unexportable_key_service(),
          context_.get(), isolation_info, isolation_info.site_for_cookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartFetchWithExistingKey(request_param, std::move(key),
                                     callback.callback());
  callback.WaitForCall();
  const auto& session = callback.outcome().SessionForTesting();
  proto::Session session_proto = session.ToProto();
  EXPECT_TRUE(session_proto.session_inclusion_rules().do_include_site());
  EXPECT_THAT(
      session_proto.session_inclusion_rules().url_rules(),
      ElementsAre(
          EqualsInclusionRule(proto::RuleType::INCLUDE, "trusted.a.test",
                              "/only_trusted_path"),
          EqualsInclusionRule(proto::RuleType::EXCLUDE, "a.test", "/refresh")));
  EXPECT_THAT(
      session_proto.cookie_cravings(),
      ElementsAre(EqualsCredential(
          "auth_cookie", "Domain=.a.test; Path=/; Secure; SameSite=None")));

  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.Refresh.Network.Result", HTTP_OK, 1);
}

TEST_F(RegistrationTest, BasicSuccessForExistingKey_AudienceClaimEnabled) {
  AddScopedFeatureList().InitAndEnableFeature(
      features::kDeviceBoundSessionsIncludeAudienceClaim);
  base::HistogramTester histogram_tester;
  server_.RegisterRequestHandler(base::BindLambdaForTesting(
      [&](const test_server::HttpRequest& request)
          -> std::unique_ptr<test_server::HttpResponse> {
        EXPECT_TRUE(request.headers.find(kSessionResponseHeaderName) !=
                    request.headers.end());
        EXPECT_EQ(GetJwtClaimFromRequest(request, "aud"), GetBaseURL().spec());
        return ReturnResponse(HTTP_OK, kSiteScopedValidJson, request);
      }));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  auto request_param = RegistrationRequestParam::CreateForTesting(
      GetBaseURL(), kSessionIdentifier, kChallenge,
      /*authorization=*/std::nullopt);
  UnexportableSigningKeyId key = CreateSigningKey();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          request_param, session_service(), unexportable_key_service(),
          context_.get(), isolation_info, isolation_info.site_for_cookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartFetchWithExistingKey(request_param, std::move(key),
                                     callback.callback());
  callback.WaitForCall();
  const auto& session = callback.outcome().SessionForTesting();
  proto::Session session_proto = session.ToProto();
  EXPECT_TRUE(session_proto.session_inclusion_rules().do_include_site());
  EXPECT_THAT(
      session_proto.session_inclusion_rules().url_rules(),
      ElementsAre(
          EqualsInclusionRule(proto::RuleType::INCLUDE, "trusted.a.test",
                              "/only_trusted_path"),
          EqualsInclusionRule(proto::RuleType::EXCLUDE, "a.test", "/refresh")));
  EXPECT_THAT(
      session_proto.cookie_cravings(),
      ElementsAre(EqualsCredential(
          "auth_cookie", "Domain=.a.test; Path=/; Secure; SameSite=None")));

  histogram_tester.ExpectBucketCount(
      "Net.DeviceBoundSessions.Refresh.Network.Result", HTTP_OK, 1);
}

TEST_F(RegistrationTest, FetchRegistrationWithCachedChallenge) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponseForRefreshRequest));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto request_param = RegistrationRequestParam::CreateForTesting(
      GetBaseURL(), kSessionIdentifier, kChallenge,
      /*authorization=*/std::nullopt);
  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  UnexportableSigningKeyId key = CreateSigningKey();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          request_param, session_service(), unexportable_key_service(),
          context_.get(), isolation_info, isolation_info.site_for_cookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartFetchWithExistingKey(request_param, std::move(key),
                                     callback.callback());
  callback.WaitForCall();
  const auto& session = callback.outcome().SessionForTesting();
  proto::Session session_proto = session.ToProto();
  EXPECT_TRUE(session_proto.session_inclusion_rules().do_include_site());
  EXPECT_THAT(
      session_proto.session_inclusion_rules().url_rules(),
      ElementsAre(
          EqualsInclusionRule(proto::RuleType::INCLUDE, "trusted.a.test",
                              "/only_trusted_path"),
          EqualsInclusionRule(proto::RuleType::EXCLUDE, "a.test", "/refresh")));
  EXPECT_THAT(
      session_proto.cookie_cravings(),
      ElementsAre(EqualsCredential(
          "auth_cookie", "Domain=.a.test; Path=/; Secure; SameSite=None")));
}

std::unique_ptr<test_server::HttpResponse> CaptureFetchMetadataHeaders(
    test_server::HttpRequest::HeaderMap* out_headers,
    const test_server::HttpRequest& request) {
  for (const char* name :
       {"Origin", "Sec-Fetch-Site", "Sec-Fetch-Mode", "Sec-Fetch-Dest"}) {
    auto it = request.headers.find(name);
    if (it != request.headers.end()) {
      (*out_headers)[name] = it->second;
    }
  }
  return ReturnResponse(HTTP_OK, kSiteScopedValidJson, request);
}

TEST_F(RegistrationTest, RefreshSendsOriginAndFetchMetadata) {
  test_server::HttpRequest::HeaderMap received_headers;
  server_.RegisterRequestHandler(base::BindRepeating(
      &CaptureFetchMetadataHeaders, base::Unretained(&received_headers)));
  ASSERT_TRUE(server_.Start());

  TestRegistrationCallback callback;
  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  auto request_param = RegistrationRequestParam::CreateForTesting(
      GetBaseURL(), kSessionIdentifier, kChallenge,
      /*authorization=*/std::nullopt);
  UnexportableSigningKeyId key = CreateSigningKey();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          request_param, session_service(),
          std::ref(unexportable_key_service()), context_.get(),
          std::ref(isolation_info), net::SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartFetchWithExistingKey(request_param, std::move(key),
                                     callback.callback());
  callback.WaitForCall();
  callback.outcome().SessionForTesting();

  EXPECT_THAT(
      received_headers,
      Contains(Pair("Origin", url::Origin::Create(GetBaseURL()).Serialize())));
  EXPECT_THAT(received_headers,
              Contains(Pair("Sec-Fetch-Site", "same-origin")));
  EXPECT_THAT(received_headers, Contains(Pair("Sec-Fetch-Mode", "no-cors")));
  EXPECT_THAT(received_headers, Contains(Pair("Sec-Fetch-Dest", "empty")));
}

TEST_F(RegistrationTest, RefreshSendsSameSiteFetchMetadataForCrossOrigin) {
  test_server::HttpRequest::HeaderMap received_headers;
  server_.RegisterRequestHandler(base::BindRepeating(
      &CaptureFetchMetadataHeaders, base::Unretained(&received_headers)));
  ASSERT_TRUE(server_.Start());

  // The session is scoped to a sibling origin within the same site as the
  // refresh endpoint.
  url::Origin scope_origin =
      url::Origin::Create(server_.GetURL("other.a.test", "/"));

  TestRegistrationCallback callback;
  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  auto request_param = RegistrationRequestParam::CreateForTesting(
      GetBaseURL(), kSessionIdentifier, kChallenge,
      /*authorization=*/std::nullopt, AttestationMode::kNone, scope_origin);
  UnexportableSigningKeyId key = CreateSigningKey();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          request_param, session_service(),
          std::ref(unexportable_key_service()), context_.get(),
          std::ref(isolation_info), net::SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartFetchWithExistingKey(request_param, std::move(key),
                                     callback.callback());
  callback.WaitForCall();
  callback.outcome().SessionForTesting();

  EXPECT_THAT(received_headers,
              Contains(Pair("Origin", scope_origin.Serialize())));
  EXPECT_THAT(received_headers, Contains(Pair("Sec-Fetch-Site", "same-site")));
  EXPECT_THAT(received_headers, Contains(Pair("Sec-Fetch-Mode", "no-cors")));
  EXPECT_THAT(received_headers, Contains(Pair("Sec-Fetch-Dest", "empty")));
}

TEST_F(RegistrationTest, RegistrationSendsOriginAndFetchMetadata) {
  test_server::HttpRequest::HeaderMap received_headers;
  server_.RegisterRequestHandler(base::BindRepeating(
      &CaptureFetchMetadataHeaders, base::Unretained(&received_headers)));
  ASSERT_TRUE(server_.Start());

  TestRegistrationCallback callback;
  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          net::SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  callback.outcome().SessionForTesting();

  EXPECT_THAT(
      received_headers,
      Contains(Pair("Origin", url::Origin::Create(GetBaseURL()).Serialize())));
  EXPECT_THAT(received_headers,
              Contains(Pair("Sec-Fetch-Site", "same-origin")));
  EXPECT_THAT(received_headers, Contains(Pair("Sec-Fetch-Mode", "no-cors")));
  EXPECT_THAT(received_headers, Contains(Pair("Sec-Fetch-Dest", "empty")));
}

TEST_F(RegistrationTest, FetchRegistrationAndChallengeRequired) {
  server_.RegisterRequestHandler(base::BindRepeating(&ReturnForbidden));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto request_param = RegistrationRequestParam::CreateForTesting(
      GetBaseURL(), /*session_identifier=*/std::nullopt, kChallenge,
      /*authorization=*/std::nullopt);
  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  UnexportableSigningKeyId key = CreateSigningKey();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          request_param, session_service(), unexportable_key_service(),
          context_.get(), isolation_info, isolation_info.site_for_cookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartFetchWithExistingKey(request_param, std::move(key),
                                     callback.callback());
  callback.WaitForCall();
  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kRegistrationAttemptedChallenge);
}

TEST_F(RegistrationTest, FetchRefreshAndChallengeRequired_NoChallenge) {
  server_.RegisterRequestHandler(base::BindRepeating(&ReturnForbidden));
  ASSERT_TRUE(server_.Start());

  std::unique_ptr<Session> session = CreateTestSession("session_identifier");
  EXPECT_CALL(
      session_service(),
      GetSession(SessionKey{SchemefulSite(GetBaseURL()), session->id()}))
      .WillRepeatedly(Return(session.get()));

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto request_param = RegistrationRequestParam::CreateForTesting(
      GetBaseURL(), "session_identifier", kChallenge,
      /*authorization=*/std::nullopt);
  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  UnexportableSigningKeyId key = CreateSigningKey();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          request_param, session_service(), unexportable_key_service(),
          context_.get(), isolation_info, isolation_info.site_for_cookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartFetchWithExistingKey(request_param, std::move(key),
                                     callback.callback());
  callback.WaitForCall();
  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kInvalidChallenge);
}

TEST_F(RegistrationTest,
       FetchRefreshAndChallengeRequired_NoChallengeToNewChallenge) {
  ASSERT_TRUE(server_.InitializeAndListen());
  std::unique_ptr<Session> session = CreateTestSession(kSessionIdentifier);
  EXPECT_CALL(
      session_service(),
      GetSession(SessionKey{SchemefulSite(GetBaseURL()), session->id()}))
      .WillOnce(Return(session.get()));
  server_.RegisterRequestHandler(base::BindRepeating(
      [](Session* session, const test_server::HttpRequest& request)
          -> std::unique_ptr<test_server::HttpResponse> {
        auto response = std::make_unique<test_server::BasicHttpResponse>();
        const std::optional<std::string> challenge =
            GetJwtClaimFromRequest(request, "jti");
        if (!challenge.has_value()) {
          response->set_code(HTTP_FORBIDDEN);
          session->set_cached_challenge("updated_challenge");
          return response;
        }

        if (*challenge == "updated_challenge") {
          response->set_code(HTTP_OK);
          response->set_content_type("application/json");
          response->set_content(kSiteScopedValidJson);
          return response;
        }

        response->set_code(HTTP_FORBIDDEN);
        return response;
      },
      session.get()));
  server_.StartAcceptingConnections();

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto request_param = RegistrationRequestParam::CreateForRefresh(*session);
  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  UnexportableSigningKeyId key = CreateSigningKey();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          request_param, session_service(), unexportable_key_service(),
          context_.get(), isolation_info, isolation_info.site_for_cookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartFetchWithExistingKey(request_param, std::move(key),
                                     callback.callback());
  callback.WaitForCall();
  callback.outcome().SessionForTesting();
}

TEST_F(RegistrationTest,
       FetchRefreshAndChallengeRequired_ExistingChallengeToNewChallenge) {
  ASSERT_TRUE(server_.InitializeAndListen());
  std::unique_ptr<Session> session = CreateTestSession(kSessionIdentifier);
  EXPECT_CALL(
      session_service(),
      GetSession(SessionKey{SchemefulSite(GetBaseURL()), session->id()}))
      .WillOnce(Return(session.get()));
  server_.RegisterRequestHandler(base::BindRepeating(
      [](Session* session, const test_server::HttpRequest& request)
          -> std::unique_ptr<test_server::HttpResponse> {
        auto response = std::make_unique<test_server::BasicHttpResponse>();
        const std::optional<std::string> challenge =
            GetJwtClaimFromRequest(request, "jti");
        if (*challenge == kChallenge) {
          response->set_code(HTTP_FORBIDDEN);
          session->set_cached_challenge("updated_challenge");
          return response;
        }

        if (*challenge == "updated_challenge") {
          response->set_code(HTTP_OK);
          response->set_content_type("application/json");
          response->set_content(kSiteScopedValidJson);
          return response;
        }

        response->set_code(HTTP_FORBIDDEN);
        return response;
      },
      session.get()));
  server_.StartAcceptingConnections();

  session->set_cached_challenge(kChallenge);

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto request_param = RegistrationRequestParam::CreateForRefresh(*session);
  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  UnexportableSigningKeyId key = CreateSigningKey();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          request_param, session_service(), unexportable_key_service(),
          context_.get(), isolation_info, isolation_info.site_for_cookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartFetchWithExistingKey(request_param, std::move(key),
                                     callback.callback());
  callback.WaitForCall();
  callback.outcome().SessionForTesting();
}

class PendingKeyRefreshTest : public RegistrationTest {
 protected:
  std::unique_ptr<RegistrationFetcher> StartRefreshWithPendingKey(
      const Session& session,
      RegistrationFetcher::RegistrationCompleteCallback callback) {
    auto request_param = RegistrationRequestParam::CreateForRefresh(session);
    auto isolation_info =
        IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
    std::unique_ptr<RegistrationFetcher> fetcher =
        RegistrationFetcher::CreateFetcher(
            request_param, session_service(), unexportable_key_service(),
            context_.get(), isolation_info, isolation_info.site_for_cookies(),
            /*net_log_source=*/std::nullopt,
            /*original_request_initiator=*/std::nullopt,
            unexportable_keys::BackgroundTaskPriority::kBestEffort);
    fetcher->StartFetchWithPendingKey(request_param, std::move(callback));
    return fetcher;
  }

  // Starts a server that answers a refresh request with a 403, unless the
  // request is signed with the challenge that the returned session gets once
  // the fetcher has received the 403. `on_challenge_needed` is run at that
  // point.
  std::unique_ptr<Session> StartChallengeRefreshServer(
      base::OnceClosure on_challenge_needed = base::DoNothing()) {
    EXPECT_TRUE(server_.InitializeAndListen());
    std::unique_ptr<Session> session = CreateTestSession(kSessionIdentifier);
    Session* session_ptr = session.get();
    EXPECT_CALL(
        session_service(),
        GetSession(SessionKey{SchemefulSite(GetBaseURL()), session->id()}))
        .WillOnce(
            [session_ptr, on_challenge_needed = std::move(on_challenge_needed)](
                const SessionKey&) mutable {
              session_ptr->set_cached_challenge("new_challenge");
              std::move(on_challenge_needed).Run();
              return session_ptr;
            });
    server_.RegisterRequestHandler(
        base::BindRepeating([](const test_server::HttpRequest& request)
                                -> std::unique_ptr<test_server::HttpResponse> {
          if (GetJwtClaimFromRequest(request, "jti") == "new_challenge") {
            return ReturnResponse(HTTP_OK, kSiteScopedValidJson, request);
          }
          return ReturnResponse(HTTP_FORBIDDEN, "", request);
        }));
    server_.StartAcceptingConnections();
    return session;
  }

  RegistrationResult RunRefreshWithPendingKey(HttpStatusCode code,
                                              std::string_view content) {
    server_.RegisterRequestHandler(
        base::BindRepeating(&ReturnResponse, code, std::string(content)));
    EXPECT_TRUE(server_.Start());
    std::unique_ptr<Session> session = CreateTestSession(kSessionIdentifier);
    base::test::TestFuture<RegistrationFetcher*, RegistrationResult> future;
    std::unique_ptr<RegistrationFetcher> fetcher =
        StartRefreshWithPendingKey(*session, future.GetCallback());
    return std::get<1>(future.Take());
  }
};

// A refresh started before its key is available sends the unsigned request
// right away, and signs the challenge from the 403 once the key arrives.
TEST_F(PendingKeyRefreshTest, SignsChallengeWhenKeyArrives) {
  base::test::TestFuture<void> challenge_needed;
  std::unique_ptr<Session> session =
      StartChallengeRefreshServer(challenge_needed.GetCallback());

  UnexportableSigningKeyId key = CreateSigningKey();
  TestRegistrationCallback callback;
  std::unique_ptr<RegistrationFetcher> fetcher =
      StartRefreshWithPendingKey(*session, callback.callback());

  // The unsigned request gets a 403, and the fetcher waits for the key.
  ASSERT_TRUE(challenge_needed.Wait());
  EXPECT_FALSE(callback.has_called());

  fetcher->ProvideSessionKey(key);
  callback.WaitForCall();
  EXPECT_EQ(callback.outcome().SessionForTesting().unexportable_key_id(), key);
}

// If the key arrives before the 403 response, the challenge is signed right
// away.
TEST_F(PendingKeyRefreshTest, KeyArrivesBeforeResponse) {
  std::unique_ptr<Session> session = StartChallengeRefreshServer();

  UnexportableSigningKeyId key = CreateSigningKey();
  TestRegistrationCallback callback;
  std::unique_ptr<RegistrationFetcher> fetcher =
      StartRefreshWithPendingKey(*session, callback.callback());
  fetcher->ProvideSessionKey(key);
  EXPECT_FALSE(callback.has_called());

  callback.WaitForCall();
  EXPECT_EQ(callback.outcome().SessionForTesting().unexportable_key_id(), key);
}

TEST_F(PendingKeyRefreshTest, UnsignedSuccessDoesNotWaitForKey) {
  RegistrationResult result =
      RunRefreshWithPendingKey(HTTP_OK, kSiteScopedValidJson);
  EXPECT_THAT(
      result.SessionForTesting().unexportable_key_id(),
      base::test::ErrorIs(unexportable_keys::ServiceError::kKeyNotReady));
}

TEST_F(PendingKeyRefreshTest, NoConfigChangeDoesNotWaitForKey) {
  RegistrationResult result = RunRefreshWithPendingKey(HTTP_OK, "");
  result.NoSessionConfigChangeForTesting();
}

TEST_F(PendingKeyRefreshTest, ErrorDoesNotWaitForKey) {
  RegistrationResult result =
      RunRefreshWithPendingKey(HTTP_INTERNAL_SERVER_ERROR, "");
  ASSERT_NE(result.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(result.SessionErrorForTesting()->type,
            SessionError::kTransientHttpError);
}

TEST_F(PendingKeyRefreshTest, ContinueFalseDoesNotWaitForKey) {
  static constexpr char kTestingJson[] =
      R"({"session_identifier": "session_id", "continue": false})";
  RegistrationResult result = RunRefreshWithPendingKey(HTTP_OK, kTestingJson);
  ASSERT_NE(result.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(result.SessionErrorForTesting()->type,
            SessionError::kServerRequestedTermination);
}

TEST_F(PendingKeyRefreshTest, InvalidJsonDoesNotWaitForKey) {
  RegistrationResult result = RunRefreshWithPendingKey(HTTP_OK, "not json");
  ASSERT_NE(result.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(result.SessionErrorForTesting()->type,
            SessionError::kInvalidConfigJson);
}

TEST_F(RegistrationTest, ContinueFalse) {
  constexpr char kTestingJson[] =
      R"({
  "session_identifier": "session_id",
  "continue": false
})";
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kTestingJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kServerRequestedTermination);
}

TEST_F(RegistrationTest, TerminateSessionOnRepeatedFailure_Refresh) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kSiteScopedValidJson));
  ASSERT_TRUE(server_.Start());

  unexportable_keys::MockUnexportableKeyService mock_service;
  mock_service.DelegateToService(unexportable_key_service());
  EXPECT_CALL(mock_service, SignSlowlyAsync)
      .WillRepeatedly(base::test::RunOnceCallbackRepeatedly<3>(
          base::unexpected(unexportable_keys::ServiceError::kCryptoApiFailed)));

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  auto request_param = RegistrationRequestParam::CreateForTesting(
      GetBaseURL(), kSessionIdentifier, kChallenge,
      /*authorization=*/std::nullopt);
  UnexportableSigningKeyId key = CreateSigningKey();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          request_param, session_service(), mock_service, context_.get(),
          isolation_info, isolation_info.site_for_cookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartFetchWithExistingKey(request_param, std::move(key),
                                     callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kSigningError);
}

TEST_F(RegistrationTest, TerminateSessionOnRepeatedFailure_Registration) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kSiteScopedValidJson));
  ASSERT_TRUE(server_.Start());

  unexportable_keys::MockUnexportableKeyService mock_service;
  mock_service.DelegateToService(unexportable_key_service());
  EXPECT_CALL(mock_service, SignSlowlyAsync)
      .WillRepeatedly(base::test::RunOnceCallbackRepeatedly<3>(
          base::unexpected(unexportable_keys::ServiceError::kCryptoApiFailed)));

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  auto request_param = RegistrationRequestParam::CreateForTesting(
      GetBaseURL(), /*session_identifier=*/std::nullopt, kChallenge,
      /*authorization=*/std::nullopt);
  UnexportableSigningKeyId key = CreateSigningKey();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          request_param, session_service(), mock_service, context_.get(),
          isolation_info, isolation_info.site_for_cookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartFetchWithExistingKey(request_param, std::move(key),
                                     callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kSigningError);
}

TEST_F(RegistrationTest, NetLogRegistrationResultLogged) {
  base::HistogramTester histogram_tester;
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kSiteScopedValidJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;
  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(net_log_observer
                .GetEntriesWithType(NetLogEventType::DBSC_REGISTRATION_RESULT)
                .size(),
            1u);
  histogram_tester.ExpectTotalCount(
      "Net.DeviceBoundSessions.RefreshRequestCount.InitialCachedChallenge", 0);
  histogram_tester.ExpectTotalCount(
      "Net.DeviceBoundSessions.RefreshRequestCount.NoInitialCachedChallenge",
      0);
}

TEST_F(RegistrationTest, NetLogRefreshResultLogged) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kSiteScopedValidJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;
  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  auto request_param = RegistrationRequestParam::CreateForTesting(
      GetBaseURL(), kSessionIdentifier, kChallenge,
      /*authorization=*/std::nullopt);
  UnexportableSigningKeyId key = CreateSigningKey();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          request_param, session_service(), unexportable_key_service(),
          context_.get(), isolation_info, isolation_info.site_for_cookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartFetchWithExistingKey(request_param, std::move(key),
                                     callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(
      net_log_observer.GetEntriesWithType(NetLogEventType::DBSC_REFRESH_RESULT)
          .size(),
      1u);
}

TEST_F(RegistrationTest, TerminateSessionOnRepeatedChallenge) {
  auto* container = new ForbiddenThenSuccessResponseContainer(100);
  server_.RegisterRequestHandler(base::BindRepeating(
      &ForbiddenThenSuccessResponseContainer::Return, base::Owned(container)));
  ASSERT_TRUE(server_.Start());

  std::unique_ptr<Session> session = CreateTestSession(kSessionIdentifier);
  session->set_cached_challenge("challenge");
  EXPECT_CALL(
      session_service(),
      GetSession(SessionKey{SchemefulSite(GetBaseURL()), session->id()}))
      .WillRepeatedly(Return(session.get()));

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  auto request_param = RegistrationRequestParam::CreateForTesting(
      GetBaseURL(), kSessionIdentifier, kChallenge,
      /*authorization=*/std::nullopt);
  UnexportableSigningKeyId key = CreateSigningKey();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          request_param, session_service(), unexportable_key_service(),
          context_.get(), isolation_info, isolation_info.site_for_cookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartFetchWithExistingKey(request_param, std::move(key),
                                     callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kTooManyChallenges);
}

TEST_F(RegistrationTest, RefreshCachesSignedChallenge) {
  base::HistogramTester histogram_tester;
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kSiteScopedValidJson));
  ASSERT_TRUE(server_.Start());

  // No cached challenge initially.
  EXPECT_CALL(session_service(), GetLatestSignedRefreshChallenge(_))
      .WillOnce(Return(nullptr));
  // Expect quota to be consumed and the new signed challenge to be cached.
  EXPECT_CALL(session_service(),
              TryConsumeSigningQuota(SchemefulSite(GetBaseURL()),
                                     SigningQuotaOperation::kRefresh))
      .WillOnce(Return(true));
  EXPECT_CALL(session_service(), SetLatestSignedRefreshChallenge(_, _))
      .Times(1);

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  auto request_param = RegistrationRequestParam::CreateForTesting(
      GetBaseURL(), kSessionIdentifier, kChallenge,
      /*authorization=*/std::nullopt);
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          request_param, session_service(), unexportable_key_service(),
          context_.get(), isolation_info, isolation_info.site_for_cookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartFetchWithExistingKey(request_param, CreateSigningKey(),
                                     callback.callback());
  callback.WaitForCall();

  callback.outcome().SessionForTesting();
  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.RefreshRequestCount.InitialCachedChallenge", 1,
      1);
  histogram_tester.ExpectTotalCount(
      "Net.DeviceBoundSessions.RefreshRequestCount.NoInitialCachedChallenge",
      0);
}

TEST_F(RegistrationTest, RefreshCachedSignedChallengeUsed) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kSiteScopedValidJson));
  ASSERT_TRUE(server_.Start());

  // No calls to actual signing.
  unexportable_keys::MockUnexportableKeyService mock_key_service;
  EXPECT_CALL(mock_key_service, GetAlgorithm).Times(0);
  EXPECT_CALL(mock_key_service, GetSubjectPublicKeyInfo).Times(0);
  EXPECT_CALL(mock_key_service, SignSlowlyAsync).Times(0);

  // Create a matching cached challenge.
  SessionService::SignedRefreshChallenge cached_challenge;
  cached_challenge.challenge = kChallenge;
  cached_challenge.signed_challenge = "mock_signed_challenge";
  cached_challenge.audience_url = GetBaseURL();

  EXPECT_CALL(session_service(), GetLatestSignedRefreshChallenge(_))
      .WillOnce(Return(&cached_challenge));
  // There should be no signing or quota checking since that's skipped.
  EXPECT_CALL(session_service(), TryConsumeSigningQuota).Times(0);

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  auto request_param = RegistrationRequestParam::CreateForTesting(
      GetBaseURL(), kSessionIdentifier, kChallenge,
      /*authorization=*/std::nullopt);
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          request_param, session_service(), mock_key_service, context_.get(),
          isolation_info, isolation_info.site_for_cookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartFetchWithExistingKey(request_param, cached_challenge.key_id,
                                     callback.callback());
  callback.WaitForCall();

  callback.outcome().SessionForTesting();
}

TEST_F(RegistrationTest, RefreshCachedSignedChallengeDoesNotMatch) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kSiteScopedValidJson));
  ASSERT_TRUE(server_.Start());

  // Add cached signed challenge that doesn't match (the challenge used is
  // different).
  SessionService::SignedRefreshChallenge cached_challenge;
  cached_challenge.challenge = "different_challenge";
  cached_challenge.signed_challenge = "mock_signed_challenge";
  cached_challenge.audience_url = GetBaseURL();
  EXPECT_CALL(session_service(), GetLatestSignedRefreshChallenge(_))
      .WillOnce(Return(&cached_challenge));
  EXPECT_CALL(session_service(),
              TryConsumeSigningQuota(SchemefulSite(GetBaseURL()),
                                     SigningQuotaOperation::kRefresh))
      .WillOnce(Return(true));
  EXPECT_CALL(session_service(), SetLatestSignedRefreshChallenge(_, _))
      .Times(1);

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  auto request_param = RegistrationRequestParam::CreateForTesting(
      GetBaseURL(), kSessionIdentifier, kChallenge,
      /*authorization=*/std::nullopt);
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          request_param, session_service(), unexportable_key_service(),
          context_.get(), isolation_info, isolation_info.site_for_cookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartFetchWithExistingKey(request_param, CreateSigningKey(),
                                     callback.callback());
  callback.WaitForCall();

  callback.outcome().SessionForTesting();
}

TEST_F(RegistrationTest,
       RefreshCachedSignedChallengeNotUsedOnAudienceUrlMismatch) {
  AddScopedFeatureList().InitAndEnableFeature(
      features::kDeviceBoundSessionsIncludeAudienceClaim);
  server_.RegisterRequestHandler(base::BindLambdaForTesting(
      [&](const test_server::HttpRequest& request)
          -> std::unique_ptr<test_server::HttpResponse> {
        // The refresh is sent a JWT freshly signed for this endpoint.
        EXPECT_EQ(GetJwtClaimFromRequest(request, "aud"), GetBaseURL().spec());
        EXPECT_EQ(GetJwtClaimFromRequest(request, "jti"), kChallenge);
        return ReturnResponse(HTTP_OK, kSiteScopedValidJson, request);
      }));
  ASSERT_TRUE(server_.Start());

  UnexportableSigningKeyId key = CreateSigningKey();

  // The cached challenge matches the challenge and the key, but was signed for
  // another refresh URL on the same origin.
  const SessionService::SignedRefreshChallenge cached_challenge = {
      .signed_challenge = "mock_signed_challenge",
      .challenge = kChallenge,
      .key_id = key,
      .audience_url = GetBaseURL().Resolve("/old-refresh"),
  };
  EXPECT_CALL(session_service(), GetLatestSignedRefreshChallenge)
      .WillOnce(Return(&cached_challenge));
  EXPECT_CALL(session_service(),
              TryConsumeSigningQuota(SchemefulSite(GetBaseURL()),
                                     SigningQuotaOperation::kRefresh))
      .WillOnce(Return(true));
  SessionService::SignedRefreshChallenge newly_cached_challenge;
  EXPECT_CALL(session_service(), SetLatestSignedRefreshChallenge)
      .WillOnce(SaveArg<1>(&newly_cached_challenge));

  RegistrationResult result =
      FetchWithExistingKey(RegistrationRequestParam::CreateForTesting(
                               GetBaseURL(), kSessionIdentifier, kChallenge,
                               /*authorization=*/std::nullopt),
                           key);

  EXPECT_THAT(result, Not(IsErrorRegistrationResult()));
  EXPECT_EQ(newly_cached_challenge.audience_url, GetBaseURL());
  EXPECT_NE(newly_cached_challenge.signed_challenge,
            cached_challenge.signed_challenge);
}

// The `aud` claim leaves out the query and fragment, so a JWT signed for an
// endpoint is reused when the endpoint changes only in those.
TEST_F(RegistrationTest,
       RefreshCachedSignedChallengeUsedWhenOnlyQueryOrFragmentDiffers) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kSiteScopedValidJson));
  ASSERT_TRUE(server_.Start());

  // No calls to actual signing.
  unexportable_keys::MockUnexportableKeyService mock_key_service;
  EXPECT_CALL(mock_key_service, GetAlgorithm).Times(0);
  EXPECT_CALL(mock_key_service, GetSubjectPublicKeyInfo).Times(0);
  EXPECT_CALL(mock_key_service, SignSlowlyAsync).Times(0);

  const SessionService::SignedRefreshChallenge cached_challenge = {
      .signed_challenge = "mock_signed_challenge",
      .challenge = kChallenge,
      .audience_url = GetBaseURL(),
  };
  EXPECT_CALL(session_service(), GetLatestSignedRefreshChallenge)
      .WillOnce(Return(&cached_challenge));
  EXPECT_CALL(session_service(), TryConsumeSigningQuota).Times(0);
  SessionService::SignedRefreshChallenge newly_cached_challenge;
  EXPECT_CALL(session_service(), SetLatestSignedRefreshChallenge)
      .WillOnce(SaveArg<1>(&newly_cached_challenge));

  RegistrationResult result = FetchWithExistingKey(
      RegistrationRequestParam::CreateForTesting(
          GetBaseURL().Resolve("/?v=2#fragment"), kSessionIdentifier,
          kChallenge, /*authorization=*/std::nullopt),
      cached_challenge.key_id, &mock_key_service);

  EXPECT_THAT(result, Not(IsErrorRegistrationResult()));
  // The cache stores the endpoint's audience URL, without query and fragment.
  EXPECT_EQ(newly_cached_challenge.audience_url, GetBaseURL());
}

class RegistrationInitialCachedChallengeRetryTest
    : public RegistrationTest,
      public testing::WithParamInterface<int> {};

TEST_P(RegistrationInitialCachedChallengeRetryTest, RetriesUpToMaxRoundTrips) {
  base::HistogramTester histogram_tester;
  const int num_retries = GetParam();

  auto* container = new ForbiddenThenSuccessResponseContainer(num_retries);
  server_.RegisterRequestHandler(base::BindRepeating(
      &ForbiddenThenSuccessResponseContainer::Return, base::Owned(container)));
  ASSERT_TRUE(server_.Start());

  std::unique_ptr<Session> session = CreateTestSession(kSessionIdentifier);
  session->set_cached_challenge("challenge");
  EXPECT_CALL(
      session_service(),
      GetSession(SessionKey{SchemefulSite(GetBaseURL()), session->id()}))
      .WillRepeatedly(Return(session.get()));

  RegistrationResult result = FetchWithExistingKey(
      RegistrationRequestParam::CreateForRefresh(*session), CreateSigningKey());

  EXPECT_THAT(result, Not(IsErrorRegistrationResult()));
  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.RefreshRequestCount.InitialCachedChallenge",
      num_retries + 1, 1);
  histogram_tester.ExpectTotalCount(
      "Net.DeviceBoundSessions.RefreshRequestCount.NoInitialCachedChallenge",
      0);
}

INSTANTIATE_TEST_SUITE_P(,
                         RegistrationInitialCachedChallengeRetryTest,
                         testing::Values(1, 4));

TEST_F(RegistrationTest, RefreshWithoutCachedChallengeTwoRoundTrips) {
  base::HistogramTester histogram_tester;

  auto* container = new ForbiddenThenSuccessResponseContainer(1);
  server_.RegisterRequestHandler(base::BindRepeating(
      &ForbiddenThenSuccessResponseContainer::Return, base::Owned(container)));
  ASSERT_TRUE(server_.Start());

  std::unique_ptr<Session> session = CreateTestSession(kSessionIdentifier);
  auto request_param = RegistrationRequestParam::CreateForRefresh(*session);
  session->set_cached_challenge("challenge");
  EXPECT_CALL(
      session_service(),
      GetSession(SessionKey{SchemefulSite(GetBaseURL()), session->id()}))
      .WillRepeatedly(Return(session.get()));

  RegistrationResult result =
      FetchWithExistingKey(std::move(request_param), CreateSigningKey());

  EXPECT_THAT(result, Not(IsErrorRegistrationResult()));
  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.RefreshRequestCount.NoInitialCachedChallenge", 2,
      1);
  histogram_tester.ExpectTotalCount(
      "Net.DeviceBoundSessions.RefreshRequestCount.InitialCachedChallenge", 0);
}

TEST_F(RegistrationTest, TerminateSessionOnRepeatedCachedSignedChallenge) {
  base::HistogramTester histogram_tester;

  auto* container = new ForbiddenThenSuccessResponseContainer(100);
  server_.RegisterRequestHandler(base::BindRepeating(
      &ForbiddenThenSuccessResponseContainer::Return, base::Owned(container)));
  ASSERT_TRUE(server_.Start());

  std::unique_ptr<Session> session = CreateTestSession(kSessionIdentifier);
  session->set_cached_challenge(kChallenge);
  EXPECT_CALL(
      session_service(),
      GetSession(SessionKey{SchemefulSite(GetBaseURL()), session->id()}))
      .WillRepeatedly(Return(session.get()));

  unexportable_keys::MockUnexportableKeyService mock_key_service;
  EXPECT_CALL(mock_key_service, SignSlowlyAsync).Times(0);

  SessionService::SignedRefreshChallenge cached_challenge;
  cached_challenge.challenge = kChallenge;
  cached_challenge.signed_challenge = "mock_signed_challenge";
  cached_challenge.audience_url = session->refresh_url();
  EXPECT_CALL(session_service(), GetLatestSignedRefreshChallenge(_))
      .WillRepeatedly(Return(&cached_challenge));
  EXPECT_CALL(session_service(), TryConsumeSigningQuota).Times(0);

  RegistrationResult result =
      FetchWithExistingKey(RegistrationRequestParam::CreateForRefresh(*session),
                           cached_challenge.key_id, &mock_key_service);

  ASSERT_TRUE(result.SessionErrorForTesting());
  EXPECT_EQ(result.SessionErrorForTesting()->type,
            SessionError::kTooManyChallenges);
  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.RefreshRequestCount.InitialCachedChallenge", 5,
      1);
  histogram_tester.ExpectTotalCount(
      "Net.DeviceBoundSessions.RefreshRequestCount.NoInitialCachedChallenge",
      0);
}

TEST_F(RegistrationTest, RefreshSigningQuotaExceededBeforeRequestLogsZero) {
  base::HistogramTester histogram_tester;

  EXPECT_CALL(session_service(), GetLatestSignedRefreshChallenge(_))
      .WillOnce(Return(nullptr));
  EXPECT_CALL(session_service(),
              TryConsumeSigningQuota(SchemefulSite(GURL("https://a.test")),
                                     SigningQuotaOperation::kRefresh))
      .WillOnce(Return(false));

  RegistrationResult result = FetchWithExistingKey(
      RegistrationRequestParam::CreateForTesting(
          GURL("https://a.test/refresh"), kSessionIdentifier, kChallenge,
          /*authorization=*/std::nullopt),
      CreateSigningKey());

  ASSERT_TRUE(result.SessionErrorForTesting());
  EXPECT_EQ(result.SessionErrorForTesting()->type,
            SessionError::kSigningQuotaExceeded);
  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.RefreshRequestCount.InitialCachedChallenge", 0,
      1);
  histogram_tester.ExpectTotalCount(
      "Net.DeviceBoundSessions.RefreshRequestCount.NoInitialCachedChallenge",
      0);
}

TEST_F(RegistrationTest, RegistrationConsumesSigningQuota) {
  EXPECT_CALL(session_service(),
              TryConsumeSigningQuota(_, SigningQuotaOperation::kRegistration))
      .WillOnce(Return(true));

  server_.RegisterRequestHandler(
      base::BindRepeating([](const test_server::HttpRequest& request) {
        auto resp_iter = request.headers.find(kSessionResponseHeaderName);
        EXPECT_TRUE(resp_iter != request.headers.end());
        if (resp_iter != request.headers.end()) {
          EXPECT_TRUE(VerifyEs256Jwt(resp_iter->second));
        }
        return ReturnResponse(HTTP_OK, kSiteScopedValidJson, request);
      }));
  ASSERT_TRUE(server_.Start());
  TestRegistrationCallback callback;
  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
}

TEST_F(RegistrationTest, RegistrationSigningQuotaExceeded) {
  VerifyRegistrationSigningQuotaExceeded(AttestationMode::kNone,
                                         SigningQuotaOperation::kRegistration);
}

TEST_F(RegistrationTest, AttestedRegistrationSigningQuotaExceeded) {
  VerifyRegistrationSigningQuotaExceeded(
      AttestationMode::kRequired, SigningQuotaOperation::kAttestedRegistration);
}

TEST_F(RegistrationTest, RefreshWithNewSessionIdFails) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kSiteScopedValidJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  auto request_param = RegistrationRequestParam::CreateForTesting(
      GetBaseURL(), "old_session_id", kChallenge,
      /*authorization=*/std::nullopt);
  UnexportableSigningKeyId key = CreateSigningKey();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          request_param, session_service(), unexportable_key_service(),
          context_.get(), isolation_info, isolation_info.site_for_cookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartFetchWithExistingKey(request_param, std::move(key),
                                     callback.callback());
  callback.WaitForCall();

  const RegistrationResult& out_session = callback.outcome();
  SessionError::ErrorType session_error =
      out_session.SessionErrorForTesting()->type;
  EXPECT_EQ(session_error, SessionError::kMismatchedSessionId);
}

TEST_F(RegistrationTest, RegistrationWithNonStringRefreshInitiatorsFails) {
  constexpr char kNonStringInitiator[] =
      R"({
  "session_identifier": "session_id",
  "scope": {
    "include_site": true,
    "scope_specification" : [
      {
        "type": "include",
        "domain": "trusted.example.com",
        "path": "/only_trusted_path"
      }
    ]
  },
  "credentials": [{
    "type": "cookie",
    "name": "auth_cookie",
    "attributes": "Domain=example.com; Path=/; Secure; SameSite=None"
  }],
  "allowed_refresh_initiators": [ 12345 ]
})";
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kNonStringInitiator));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto isolation_info = IsolationInfo::CreateTransient(/*nonce=*/std::nullopt);
  auto request_param = RegistrationRequestParam::CreateForTesting(
      GetBaseURL(), kSessionIdentifier, kChallenge,
      /*authorization=*/std::nullopt);
  UnexportableSigningKeyId key = CreateSigningKey();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          request_param, session_service(), unexportable_key_service(),
          context_.get(), isolation_info, isolation_info.site_for_cookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartFetchWithExistingKey(request_param, std::move(key),
                                     callback.callback());
  callback.WaitForCall();

  const RegistrationResult& out_session = callback.outcome();
  SessionError::ErrorType session_error =
      out_session.SessionErrorForTesting()->type;
  EXPECT_EQ(session_error, SessionError::kRefreshInitiatorNotString);
}

TEST_F(RegistrationTest, MissingIncludeSiteFails) {
  constexpr char kTestingJson[] =
      R"({
  "session_identifier": "session_id",
  "refresh_url": "/refresh",
  "scope": {
    "scope_specification" : [
      {
        "type": "include",
        "domain": "trusted.a.test"
      },
      {
        "type": "exclude",
        "domain": "new.a.test",
        "path": "/only_trusted_path"
      }
    ]
  },
  "credentials": [{
    "type": "cookie",
    "name": "other_cookie",
    "attributes": "Domain=a.test; Path=/; Secure; SameSite=None"
  }]
})";

  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kTestingJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  const RegistrationResult& out_session = callback.outcome();
  EXPECT_EQ(out_session.SessionErrorForTesting()->type,
            SessionError::kMissingScopeIncludeSite);
}

TEST_F(RegistrationTest, ShutdownDuringRequest) {
  base::RunLoop run_loop;
  server_.RegisterRequestHandler(base::BindRepeating(
      [](base::RunLoop* run_loop, const test_server::HttpRequest& request)
          -> std::unique_ptr<test_server::HttpResponse> {
        run_loop->Quit();
        return std::make_unique<test_server::HungResponse>();
      },
      &run_loop));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());

  run_loop.Run();

  EXPECT_EQ(context_->url_requests()->size(), 1u);

  fetcher.reset();

  EXPECT_EQ(context_->url_requests()->size(), 0u);
}

TEST_F(RegistrationTest, EmptyResponseOnRegistration) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, ""));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  const RegistrationResult& out_session = callback.outcome();
  EXPECT_EQ(out_session.SessionErrorForTesting()->type,
            SessionError::kEmptySessionConfig);
}

TEST_F(RegistrationTest, EmptyResponseOnRefresh) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, ""));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto request_param = RegistrationRequestParam::CreateForTesting(
      GetBaseURL(), kSessionIdentifier, kChallenge,
      /*authorization=*/std::nullopt);
  UnexportableSigningKeyId key = CreateSigningKey();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          request_param, session_service(), unexportable_key_service(),
          context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartFetchWithExistingKey(request_param, std::move(key),
                                     callback.callback());
  callback.WaitForCall();
  const RegistrationResult& out_session = callback.outcome();
  out_session.NoSessionConfigChangeForTesting();
}

TEST_F(RegistrationTest, SetChallengeOnRegistration) {
  server_.RegisterRequestHandler(
      base::BindRepeating([](const test_server::HttpRequest& request)
                              -> std::unique_ptr<test_server::HttpResponse> {
        auto response = std::make_unique<test_server::BasicHttpResponse>();
        response->set_code(HTTP_OK);
        response->AddCustomHeader(kSessionChallengeHeaderName,
                                  R"("test_challenge";id="session_id")");
        response->set_content_type("application/json");
        response->set_content(kSiteScopedValidJson);
        return response;
      }));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam();
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  const RegistrationResult& out_session = callback.outcome();
  EXPECT_EQ(out_session.SessionForTesting().cached_challenge(),
            "test_challenge");
}

TEST_F(RegistrationTest, RegistrationBySubdomain_Success) {
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "a.test", "/.well-known/device-bound-sessions",
      base::BindRepeating(&ReturnWellKnown,
                          R"json({
                            "registering_origins": [ "https://subdomain.a.test:$1" ]
                          })json")));
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnSubdomainResponse, base::Unretained(&server_)));
  ASSERT_TRUE(server_.Start());

  GURL registration_url = server_.GetURL("subdomain.a.test", "/");

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam(registration_url);
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  callback.outcome().SessionForTesting();
}

TEST_F(RegistrationTest, RegistrationBySubdomain_WellKnownUnavailable) {
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "a.test", "/.well-known/device-bound-sessions",
      base::BindRepeating(&ReturnResponse, HTTP_BAD_REQUEST, "")));
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnSubdomainResponse, base::Unretained(&server_)));
  ASSERT_TRUE(server_.Start());

  GURL registration_url = server_.GetURL("subdomain.a.test", "/");

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam(registration_url);
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  const RegistrationResult& out_session = callback.outcome();
  EXPECT_EQ(out_session.SessionErrorForTesting()->type,
            SessionError::kSubdomainRegistrationWellKnownUnavailable);
}

TEST_F(RegistrationTest, RegistrationBySubdomain_WellKnownMalformed) {
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "a.test", "/.well-known/device-bound-sessions",
      base::BindRepeating(&ReturnResponse, HTTP_OK, "invalid JSON")));
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnSubdomainResponse, base::Unretained(&server_)));
  ASSERT_TRUE(server_.Start());

  GURL registration_url = server_.GetURL("subdomain.a.test", "/");

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam(registration_url);
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  const RegistrationResult& out_session = callback.outcome();
  EXPECT_EQ(out_session.SessionErrorForTesting()->type,
            SessionError::kSubdomainRegistrationWellKnownMalformed);
}

TEST_F(RegistrationTest, RegistrationBySubdomain_WellKnownMalformedEntry) {
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "a.test", "/.well-known/device-bound-sessions",
      base::BindRepeating(&ReturnResponse, HTTP_OK,
                          "{\"registering_origins\": [ 12345 ]}")));
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnSubdomainResponse, base::Unretained(&server_)));
  ASSERT_TRUE(server_.Start());

  GURL registration_url = server_.GetURL("subdomain.a.test", "/");

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam(registration_url);
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  const RegistrationResult& out_session = callback.outcome();
  EXPECT_EQ(out_session.SessionErrorForTesting()->type,
            SessionError::kSubdomainRegistrationWellKnownMalformed);
}

TEST_F(RegistrationTest, RegistrationBySubdomain_Unauthorized) {
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "a.test", "/.well-known/device-bound-sessions",
      base::BindRepeating(&ReturnWellKnown,
                          R"json({
                            "registering_origins": [ "https://subdomain.a.test:$1" ]
                          })json")));
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnSubdomainResponse, base::Unretained(&server_)));
  ASSERT_TRUE(server_.Start());

  GURL registration_url = server_.GetURL("not-allowed-subdomain.a.test", "/");

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam(registration_url);
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  const RegistrationResult& out_session = callback.outcome();
  EXPECT_EQ(out_session.SessionErrorForTesting()->type,
            SessionError::kSubdomainRegistrationUnauthorized);
}

TEST_F(RegistrationTest, RegistrationBySubdomain_IncludeSiteFalse_Fails) {
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnResponse, HTTP_OK, kSubdomainValidJsonIncludeSiteFalse));
  ASSERT_TRUE(server_.Start());

  GURL registration_url = server_.GetURL("subdomain.a.test", "/");

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam(registration_url);
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  const RegistrationResult& out_session = callback.outcome();
  ASSERT_NE(out_session.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(out_session.SessionErrorForTesting()->type,
            SessionError::kCrossOriginRegistrationSiteNotIncluded);
}

TEST_F(RegistrationTest, RegistrationBySubdomain_MultipleAllowed) {
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "a.test", "/.well-known/device-bound-sessions",
      base::BindRepeating(&ReturnWellKnown,
                          R"json({
                            "registering_origins": [
                              "https://subdomain.a.test:$1",
                              "https://other-subdomain.a.test:$1"
                            ]
                          })json")));
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnSubdomainResponse, base::Unretained(&server_)));
  ASSERT_TRUE(server_.Start());

  GURL registration_url = server_.GetURL("subdomain.a.test", "/");
  auto param = GetBasicParam(registration_url);

  {
    TestRegistrationCallback callback;
    std::unique_ptr<RegistrationFetcher> fetcher =
        RegistrationFetcher::CreateFetcher(
            param, session_service(), unexportable_key_service(),
            context_.get(),
            IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
            SiteForCookies(),
            /*net_log_source=*/std::nullopt,
            /*original_request_initiator=*/std::nullopt,
            unexportable_keys::BackgroundTaskPriority::kBestEffort);
    fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                      callback.callback());

    callback.WaitForCall();
    const RegistrationResult& out_session = callback.outcome();
    out_session.SessionForTesting();
  }

  {
    TestRegistrationCallback callback;
    registration_url = server_.GetURL("other-subdomain.a.test", "/");

    param = GetBasicParam(registration_url);

    std::unique_ptr<RegistrationFetcher> fetcher =
        RegistrationFetcher::CreateFetcher(
            param, session_service(), unexportable_key_service(),
            context_.get(),
            IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
            SiteForCookies(),
            /*net_log_source=*/std::nullopt,
            /*original_request_initiator=*/std::nullopt,
            unexportable_keys::BackgroundTaskPriority::kBestEffort);
    fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                      callback.callback());
    callback.WaitForCall();
    callback.outcome().SessionForTesting();
  }
}

TEST_F(RegistrationTest,
       RegistrationBySubdomain_DoesNotInheritSubdomainQueryOrFragment) {
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "a.test", "/.well-known/device-bound-sessions",
      base::BindRepeating(&ReturnWellKnown,
                          R"json({
                            "registering_origins": [ "https://subdomain.a.test:$1" ]
                          })json")));
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnSubdomainResponse, base::Unretained(&server_)));
  ASSERT_TRUE(server_.Start());

  // Registration URL includes query parameters and fragment.
  GURL registration_url = server_.GetURL(
      "subdomain.a.test", "/reg?evil=ATTACKER_CONTROLLED#fragment");

  TestRegistrationCallback callback;
  auto param = GetBasicParam(registration_url);
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  callback.outcome().SessionForTesting();
}

TEST_F(RegistrationTest, RegistrationRedirectToSubdomain) {
  bool well_known_fetched = false;

  // 1. Redirect request
  server_.RegisterRequestHandler(base::BindLambdaForTesting(
      [&](const test_server::HttpRequest& request)
          -> std::unique_ptr<test_server::HttpResponse> {
        if (request.relative_url != "/") {
          return nullptr;
        }
        auto response = std::make_unique<test_server::BasicHttpResponse>();
        response->set_code(HTTP_FOUND);
        response->AddCustomHeader(
            "Location", server_.GetURL("subdomain.a.test", "/dbsc").spec());
        return response;
      }));

  // 2. Return config
  server_.RegisterRequestHandler(base::BindLambdaForTesting(
      [&](const test_server::HttpRequest& request)
          -> std::unique_ptr<test_server::HttpResponse> {
        if (request.relative_url != "/dbsc") {
          return nullptr;
        }
        return ReturnResponse(
            HTTP_OK, GetSubdomainValidJsonWithCustomPort(server_.port()),
            request);
      }));

  // 3. Monitor well-known requests
  server_.RegisterRequestHandler(base::BindLambdaForTesting(
      [&](const test_server::HttpRequest& request)
          -> std::unique_ptr<test_server::HttpResponse> {
        if (request.relative_url != "/.well-known/device-bound-sessions") {
          return nullptr;
        }
        well_known_fetched = true;
        return ReturnResponse(HTTP_NOT_FOUND, "", request);
      }));

  ASSERT_TRUE(server_.Start());

  GURL registration_url = server_.GetURL("a.test", "/");
  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam(registration_url);
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();

  // Verify well-known check is triggered and registration fails.
  EXPECT_TRUE(well_known_fetched);
  EXPECT_EQ(callback.outcome().SessionErrorForTesting()->type,
            SessionError::kSubdomainRegistrationWellKnownUnavailable);
}

TEST_F(RegistrationTest, FederatedWellKnownDiscoverySendsFetchMetadata) {
  test_server::HttpRequest::HeaderMap captured_headers;
  bool well_known_fetched = false;

  // 1. Initial Endpoint Response: Instruct the Fetcher to redirect onto a
  // Subdomain scope, implicitly triggering the DBSC cross-origin .well-known
  // verification pipeline.
  server_.RegisterRequestHandler(base::BindLambdaForTesting(
      [&](const test_server::HttpRequest& request)
          -> std::unique_ptr<test_server::HttpResponse> {
        if (request.relative_url != "/") {
          return nullptr;
        }
        auto response = std::make_unique<test_server::BasicHttpResponse>();
        response->set_code(HTTP_FOUND);
        response->AddCustomHeader(
            "Location", server_.GetURL("subdomain.a.test", "/dbsc").spec());
        return response;
      }));

  // 2. Mock Config Delivery for the Subdomain path.
  server_.RegisterRequestHandler(base::BindLambdaForTesting(
      [&](const test_server::HttpRequest& request)
          -> std::unique_ptr<test_server::HttpResponse> {
        if (request.relative_url != "/dbsc") {
          return nullptr;
        }
        return ReturnResponse(
            HTTP_OK, GetSubdomainValidJsonWithCustomPort(server_.port()),
            request);
      }));

  // 3. .well-known Interceptor: Capture the outbound GET metadata for the
  // cross-origin validation check.
  server_.RegisterRequestHandler(base::BindLambdaForTesting(
      [&](const test_server::HttpRequest& request)
          -> std::unique_ptr<test_server::HttpResponse> {
        if (request.relative_url != "/.well-known/device-bound-sessions") {
          return nullptr;
        }

        for (const char* name :
             {"Sec-Fetch-Site", "Sec-Fetch-Mode", "Sec-Fetch-Dest"}) {
          auto it = request.headers.find(name);
          if (it != request.headers.end()) {
            captured_headers[name] = it->second;
          }
        }

        well_known_fetched = true;
        // Yield a 404 to cleanly isolate the test strictly to the pre-flight
        // discovery dispatch.
        return ReturnResponse(HTTP_NOT_FOUND, "", request);
      }));

  ASSERT_TRUE(server_.Start());

  GURL registration_url = server_.GetURL("a.test", "/");
  TestRegistrationCallback callback;

  // Trigger Subdomain Cross-Origin Registration, implicitly firing the
  // .well-known discovery step on the server-bound origin.
  auto param = GetBasicParam(registration_url);
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          net::SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();

  // 1. Assert the .well-known validator was indeed engaged by the DBSC
  // state-machine.
  EXPECT_TRUE(well_known_fetched);

  // 2. Validate that our ConfigureWellKnownRequest pipeline successfully
  // computed and appended W3C 'no-cors', 'empty', and Origin-relative Metadata.
  EXPECT_THAT(captured_headers, Contains(Pair("Sec-Fetch-Mode", "no-cors")));
  EXPECT_THAT(captured_headers, Contains(Pair("Sec-Fetch-Dest", "empty")));
  EXPECT_THAT(captured_headers,
              Contains(Pair("Sec-Fetch-Site", "same-origin")));
}

TEST_F(RegistrationTest, FederatedSuccess) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnForHostAndPath, "provider.a.test",
                          "/.well-known/device-bound-sessions",
                          base::BindRepeating(&ReturnWellKnown,
                                              R"json({
                                                "relying_origins": [ "https://rp.a.test:$1" ]
                                              })json")));
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "rp.a.test", "/.well-known/device-bound-sessions",
      base::BindRepeating(&ReturnWellKnown,
                          R"json({
                            "provider_origin": "https://provider.a.test:$1"
                          })json")));
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kOriginScopedValidJson));
  ASSERT_TRUE(server_.Start());

  UnexportableSigningKeyId key = CreateSigningKey();
  auto param = GetBasicParam(server_.GetURL("rp.a.test", "/"));
  auto session_or_error =
      FetchWithFederatedKey(param, key, server_.GetURL("provider.a.test", "/"));
  EXPECT_EQ(session_or_error.SessionForTesting().unexportable_key_id(), key);
}

TEST_F(RegistrationTest, Federated_DoesNotInheritQueryOrFragment) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnForHostAndPath, "provider.a.test",
                          "/.well-known/device-bound-sessions",
                          base::BindRepeating(&ReturnWellKnown,
                                              R"json({
                                                "relying_origins": [ "https://rp.a.test:$1" ]
                                              })json")));
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "rp.a.test", "/.well-known/device-bound-sessions",
      base::BindRepeating(&ReturnWellKnown,
                          R"json({
                            "provider_origin": "https://provider.a.test:$1"
                          })json")));
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kOriginScopedValidJson));
  ASSERT_TRUE(server_.Start());

  UnexportableSigningKeyId key = CreateSigningKey();
  auto param =
      GetBasicParam(server_.GetURL("rp.a.test", "/reg?rp_query=1#rp_frag"));
  GURL provider_url =
      server_.GetURL("provider.a.test", "/path?provider_query=1#provider_frag");
  auto session_or_error = FetchWithFederatedKey(param, key, provider_url);
  EXPECT_EQ(session_or_error.SessionForTesting().unexportable_key_id(), key);
}

TEST_F(RegistrationTest, FederatedProviderHasProvider) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnForHostAndPath, "provider.a.test",
                          "/.well-known/device-bound-sessions",
                          base::BindRepeating(&ReturnWellKnown,
                                              R"json({
                                                "provider_origin": "https://provider-provider.a.test:$1",
                                                "relying_origins": [ "https://rp.a.test:$1" ]
                                              })json")));
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "rp.a.test", "/.well-known/device-bound-sessions",
      base::BindRepeating(&ReturnWellKnown,
                          R"json({
                            "provider_origin": "https://provider.a.test:$1",
                          })json")));
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kOriginScopedValidJson));
  ASSERT_TRUE(server_.Start());

  UnexportableSigningKeyId key = CreateSigningKey();
  auto param = GetBasicParam(server_.GetURL("rp.a.test", "/"));
  auto session_or_error =
      FetchWithFederatedKey(param, key, server_.GetURL("provider.a.test", "/"));

  EXPECT_EQ(session_or_error.SessionErrorForTesting()->type,
            SessionError::kSessionProviderWellKnownHasProviderOrigin);
}

TEST_F(RegistrationTest, FederatedProviderUnvailable) {
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "provider.a.test",
      "/.well-known/device-bound-sessions",
      base::BindRepeating(&ReturnResponse, HTTP_BAD_REQUEST, "")));
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "rp.a.test", "/.well-known/device-bound-sessions",
      base::BindRepeating(&ReturnWellKnown,
                          R"json({
                            "provider_origin": "https://provider.a.test:$1",
                          })json")));
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kOriginScopedValidJson));
  ASSERT_TRUE(server_.Start());

  UnexportableSigningKeyId key = CreateSigningKey();
  auto param = GetBasicParam(server_.GetURL("rp.a.test", "/"));
  auto session_or_error =
      FetchWithFederatedKey(param, key, server_.GetURL("provider.a.test", "/"));

  EXPECT_EQ(session_or_error.SessionErrorForTesting()->type,
            SessionError::kSessionProviderWellKnownUnavailable);
}

TEST_F(RegistrationTest, FederatedProviderUnauthorized) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnForHostAndPath, "provider.a.test",
                          "/.well-known/device-bound-sessions",
                          base::BindRepeating(&ReturnWellKnown,
                                              R"json({
                                                "relying_origins": [ "https://other-rp.a.test:$1" ]
                                              })json")));
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "rp.a.test", "/.well-known/device-bound-sessions",
      base::BindRepeating(&ReturnWellKnown,
                          R"json({
                            "provider_origin": "https://provider.a.test:$1"
                          })json")));
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kOriginScopedValidJson));
  ASSERT_TRUE(server_.Start());

  UnexportableSigningKeyId key = CreateSigningKey();
  auto param = GetBasicParam(server_.GetURL("rp.a.test", "/"));
  auto session_or_error =
      FetchWithFederatedKey(param, key, server_.GetURL("provider.a.test", "/"));

  EXPECT_EQ(session_or_error.SessionErrorForTesting()->type,
            SessionError::kFederatedNotAuthorizedByProvider);
}

TEST_F(RegistrationTest, FederatedRelyingUnavailable) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnForHostAndPath, "provider.a.test",
                          "/.well-known/device-bound-sessions",
                          base::BindRepeating(&ReturnWellKnown,
                                              R"json({
                                                "relying_origins": [ "https://rp.a.test:$1" ]
                                              })json")));
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "rp.a.test", "/.well-known/device-bound-sessions",
      base::BindRepeating(&ReturnResponse, HTTP_BAD_REQUEST, "")));
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kOriginScopedValidJson));
  ASSERT_TRUE(server_.Start());

  UnexportableSigningKeyId key = CreateSigningKey();
  auto param = GetBasicParam(server_.GetURL("rp.a.test", "/"));
  auto session_or_error =
      FetchWithFederatedKey(param, key, server_.GetURL("provider.a.test", "/"));

  EXPECT_EQ(session_or_error.SessionErrorForTesting()->type,
            SessionError::kRelyingPartyWellKnownUnavailable);
}

TEST_F(RegistrationTest, FederatedRelyingHasRelying) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnForHostAndPath, "provider.a.test",
                          "/.well-known/device-bound-sessions",
                          base::BindRepeating(&ReturnWellKnown,
                                              R"json({
                                                "relying_origins": [ "https://rp.a.test:$1" ]
                                              })json")));
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "rp.a.test", "/.well-known/device-bound-sessions",
      base::BindRepeating(&ReturnWellKnown,
                          R"json({
                            "provider_origin": "https://provider.a.test:$1",
                            "relying_origins": [ "https://rp-rp.a.test:$1" ]
                          })json")));
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kOriginScopedValidJson));
  ASSERT_TRUE(server_.Start());

  UnexportableSigningKeyId key = CreateSigningKey();
  auto param = GetBasicParam(server_.GetURL("rp.a.test", "/"));
  auto session_or_error =
      FetchWithFederatedKey(param, key, server_.GetURL("provider.a.test", "/"));

  EXPECT_EQ(session_or_error.SessionErrorForTesting()->type,
            SessionError::kRelyingPartyWellKnownHasRelyingOrigins);
}

TEST_F(RegistrationTest, FederatedRelyingNotAuthorized) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnForHostAndPath, "provider.a.test",
                          "/.well-known/device-bound-sessions",
                          base::BindRepeating(&ReturnWellKnown,
                                              R"json({
                                                "relying_origins": [ "https://rp.a.test:$1" ]
                                              })json")));
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "rp.a.test", "/.well-known/device-bound-sessions",
      base::BindRepeating(&ReturnWellKnown,
                          R"json({
                            "provider_origin": "https://other-provider.a.test:$1"
                          })json")));
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kOriginScopedValidJson));
  ASSERT_TRUE(server_.Start());

  UnexportableSigningKeyId key = CreateSigningKey();
  auto param = GetBasicParam(server_.GetURL("rp.a.test", "/"));
  auto session_or_error =
      FetchWithFederatedKey(param, key, server_.GetURL("provider.a.test", "/"));

  EXPECT_EQ(session_or_error.SessionErrorForTesting()->type,
            SessionError::kFederatedNotAuthorizedByRelyingParty);
}

TEST_F(RegistrationTest, FederatedTooManyRelying) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnForHostAndPath, "provider.a.test",
                          "/.well-known/device-bound-sessions",
                          base::BindRepeating(&ReturnWellKnown,
                                              R"json({
                                                "relying_origins": [
                                                  "https://rp.b1.test:$1",
                                                  "https://rp.b2.test:$1",
                                                  "https://rp.b3.test:$1",
                                                  "https://rp.b4.test:$1",
                                                  "https://rp.b5.test:$1",
                                                  "https://rp.a.test:$1"
                                                ]
                                              })json")));
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "rp.a.test", "/.well-known/device-bound-sessions",
      base::BindRepeating(&ReturnWellKnown,
                          R"json({
                            "provider_origin": "https://provider.a.test:$1"
                          })json")));
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kOriginScopedValidJson));
  ASSERT_TRUE(server_.Start());

  UnexportableSigningKeyId key = CreateSigningKey();
  auto param = GetBasicParam(server_.GetURL("rp.a.test", "/"));
  auto session_or_error =
      FetchWithFederatedKey(param, key, server_.GetURL("provider.a.test", "/"));
  ASSERT_NE(session_or_error.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(session_or_error.SessionErrorForTesting()->type,
            SessionError::kTooManyRelyingOriginLabels);
}

TEST_F(RegistrationTest, FederatedTooManyRelyingFirstLabelAllowed) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnForHostAndPath, "provider.a.test",
                          "/.well-known/device-bound-sessions",
                          base::BindRepeating(&ReturnWellKnown,
                                              R"json({
                                                "relying_origins": [
                                                  "https://a-is-allowed-because-its-first.a.test:$1",
                                                  "https://rp.b1.test:$1",
                                                  "https://rp.b2.test:$1",
                                                  "https://rp.b3.test:$1",
                                                  "https://rp.b4.test:$1",
                                                  "https://rp.b5.test:$1",
                                                  "https://rp.a.test:$1"
                                                ]
                                              })json")));
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "rp.a.test", "/.well-known/device-bound-sessions",
      base::BindRepeating(&ReturnWellKnown,
                          R"json({
                            "provider_origin": "https://provider.a.test:$1"
                          })json")));
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kOriginScopedValidJson));
  ASSERT_TRUE(server_.Start());

  UnexportableSigningKeyId key = CreateSigningKey();
  auto param = GetBasicParam(server_.GetURL("rp.a.test", "/"));
  auto session_or_error =
      FetchWithFederatedKey(param, key, server_.GetURL("provider.a.test", "/"));
  EXPECT_EQ(session_or_error.SessionForTesting().unexportable_key_id(), key);
}

TEST_F(RegistrationTest, FederatedNotRegistrableDoesNotCount) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnForHostAndPath, "provider.a.test",
                          "/.well-known/device-bound-sessions",
                          base::BindRepeating(&ReturnWellKnown,
                                              R"json({
                                                "relying_origins": [
                                                  "https://tld",
                                                  "http://?not-a=url",
                                                  "http:///path",
                                                  "http:///path2",
                                                  "http:///path3",
                                                  "https://rp.a.test:$1"
                                                ]
                                              })json")));
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "rp.a.test", "/.well-known/device-bound-sessions",
      base::BindRepeating(&ReturnWellKnown,
                          R"json({
                            "provider_origin": "https://provider.a.test:$1"
                          })json")));
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kOriginScopedValidJson));
  ASSERT_TRUE(server_.Start());

  UnexportableSigningKeyId key = CreateSigningKey();
  auto param = GetBasicParam(server_.GetURL("rp.a.test", "/"));
  auto session_or_error =
      FetchWithFederatedKey(param, key, server_.GetURL("provider.a.test", "/"));
  EXPECT_EQ(session_or_error.SessionForTesting().unexportable_key_id(), key);
}

TEST_F(RegistrationTest, FederatedInvalidRelyingOriginDoesNotBypassLabelLimit) {
  // "https://sneaky.a.test:99999" is not a valid URL (port out of range), but
  // `GURL` still exposes "sneaky.a.test" as its host, so it must not be able to
  // spend -- or bypass -- the relying origin label budget.
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnForHostAndPath, "provider.a.test",
                          "/.well-known/device-bound-sessions",
                          base::BindRepeating(&ReturnWellKnown,
                                              R"json({
                                                "relying_origins": [
                                                  "https://sneaky.a.test:99999",
                                                  "https://rp.b1.test:$1",
                                                  "https://rp.b2.test:$1",
                                                  "https://rp.b3.test:$1",
                                                  "https://rp.b4.test:$1",
                                                  "https://rp.b5.test:$1",
                                                  "https://rp.a.test:$1"
                                                ]
                                              })json")));
  ASSERT_TRUE(server_.Start());

  UnexportableSigningKeyId key = CreateSigningKey();
  auto param = GetBasicParam(server_.GetURL("rp.a.test", "/"));
  auto session_or_error =
      FetchWithFederatedKey(param, key, server_.GetURL("provider.a.test", "/"));
  EXPECT_EQ(session_or_error.SessionErrorForTesting()->type,
            SessionError::kTooManyRelyingOriginLabels);
}

TEST_F(RegistrationTest, FederatedFifthLabelAllowed) {
  // Verifies that when the target origin's label ("a") is the 5th distinct
  // label (`kMaxLabels`), CheckRelyingOrigin matches on the label and allows
  // registration even when another origin with the same label appears earlier
  // and additional distinct labels follow.
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnForHostAndPath, "provider.a.test",
                          "/.well-known/device-bound-sessions",
                          base::BindRepeating(&ReturnWellKnown,
                                              R"json({
                                                "relying_origins": [
                                                  "https://rp.b1.test:$1",
                                                  "https://rp.b2.test:$1",
                                                  "https://rp.b3.test:$1",
                                                  "https://rp.b4.test:$1",
                                                  "https://other.a.test:$1",
                                                  "https://rp.b5.test:$1",
                                                  "https://rp.a.test:$1"
                                                ]
                                              })json")));
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "rp.a.test", "/.well-known/device-bound-sessions",
      base::BindRepeating(&ReturnWellKnown,
                          R"json({
                            "provider_origin": "https://provider.a.test:$1"
                          })json")));
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kOriginScopedValidJson));
  ASSERT_TRUE(server_.Start());

  UnexportableSigningKeyId key = CreateSigningKey();
  auto param = GetBasicParam(server_.GetURL("rp.a.test", "/"));
  auto session_or_error =
      FetchWithFederatedKey(param, key, server_.GetURL("provider.a.test", "/"));
  EXPECT_EQ(session_or_error.SessionForTesting().unexportable_key_id(), key);
}

TEST_F(RegistrationTest, FederatedSameLabelOnDifferentSuffixesCountsOnce) {
  // The limit counts registrable origin labels, not sites. "rp.com" through
  // "rp.de" differ only in their public suffix (including the private suffix
  // "appspot.com"), so they share the label "rp". With "b1" through "b3" that
  // makes four labels, and the target's label ("a") is the fifth. Counting
  // sites instead (or excluding private registries) would use up the limit
  // before reaching the target.
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnForHostAndPath, "provider.a.test",
                          "/.well-known/device-bound-sessions",
                          base::BindRepeating(&ReturnWellKnown,
                                              R"json({
                                                "relying_origins": [
                                                  "https://rp.com:$1",
                                                  "https://rp.org:$1",
                                                  "https://rp.net:$1",
                                                  "https://rp.co.uk:$1",
                                                  "https://rp.appspot.com:$1",
                                                  "https://rp.de:$1",
                                                  "https://rp.b1.test:$1",
                                                  "https://rp.b2.test:$1",
                                                  "https://rp.b3.test:$1",
                                                  "https://rp.a.test:$1"
                                                ]
                                              })json")));
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "rp.a.test", "/.well-known/device-bound-sessions",
      base::BindRepeating(&ReturnWellKnown,
                          R"json({
                            "provider_origin": "https://provider.a.test:$1"
                          })json")));
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kOriginScopedValidJson));
  ASSERT_TRUE(server_.Start());

  UnexportableSigningKeyId key = CreateSigningKey();
  auto param = GetBasicParam(server_.GetURL("rp.a.test", "/"));
  auto session_or_error =
      FetchWithFederatedKey(param, key, server_.GetURL("provider.a.test", "/"));
  EXPECT_EQ(session_or_error.SessionForTesting().unexportable_key_id(), key);
}

TEST_F(RegistrationTest, FederatedTargetOriginNonRegistrableRejected) {
  // An IP address origin has no registrable domain label, so it cannot satisfy
  // the label limit check even if explicitly listed in relying_origins.
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnForHostAndPath, "provider.a.test",
                          "/.well-known/device-bound-sessions",
                          base::BindRepeating(&ReturnWellKnown,
                                              R"json({
                                                "relying_origins": [
                                                  "https://127.0.0.1:$1"
                                                ]
                                              })json")));
  ASSERT_TRUE(server_.Start());

  UnexportableSigningKeyId key = CreateSigningKey();
  auto param = GetBasicParam(server_.GetURL("127.0.0.1", "/"));
  auto session_or_error =
      FetchWithFederatedKey(param, key, server_.GetURL("provider.a.test", "/"));
  EXPECT_EQ(session_or_error.SessionErrorForTesting()->type,
            SessionError::kTooManyRelyingOriginLabels);
}

constexpr std::string_view kFederatedRedirectHistogram =
    "Net.DeviceBoundSessions.FederatedRegistration.Redirect";
// Buckets of `kFederatedRedirectHistogram`.
constexpr int kNoRedirectBucket = 0;
constexpr int kSameOriginBucket = 1;
constexpr int kCrossOriginBucket = 2;

// Federated registration of https://rp.a.test/redirect with provider.a.test
// as the provider. Both .well-known files authorize the pair, and a.test lets
// rp.a.test and other.a.test register the site-wide session in
// `ReturnSubdomainResponse()`, so only the redirect handlers registered by each
// test decide the outcome.
class RegistrationFederatedRedirectTest : public RegistrationTest {
 protected:
  RegistrationFederatedRedirectTest() {
    server_.RegisterRequestHandler(
        base::BindRepeating(&ReturnForHostAndPath, "provider.a.test",
                            "/.well-known/device-bound-sessions",
                            base::BindRepeating(&ReturnWellKnown,
                                                R"json({
                                                  "relying_origins": [ "https://rp.a.test:$1" ]
                                                })json")));
    server_.RegisterRequestHandler(
        base::BindRepeating(&ReturnForHostAndPath, "rp.a.test",
                            "/.well-known/device-bound-sessions",
                            base::BindRepeating(&ReturnWellKnown,
                                                R"json({
                              "provider_origin": "https://provider.a.test:$1"
                            })json")));
    server_.RegisterRequestHandler(base::BindRepeating(
        &ReturnForHostAndPath, "a.test", "/.well-known/device-bound-sessions",
        base::BindRepeating(&ReturnWellKnown,
                            R"json({
                              "registering_origins": [
                                "https://rp.a.test:$1",
                                "https://other.a.test:$1"
                              ]
                            })json")));
  }

  void AddRedirect(std::string_view from_host,
                   std::string_view from_path,
                   std::string_view to_host,
                   std::string_view to_path) {
    server_.RegisterRequestHandler(base::BindRepeating(
        &ReturnForHostAndPath, from_host, from_path,
        base::BindRepeating(&ReturnRedirect, to_host, to_path)));
  }

  // Serves `ReturnSubdomainResponse()` at `host` + `path` and counts requests
  // in `hits`.
  void AddTarget(std::string_view host,
                 std::string_view path,
                 std::atomic<int>* hits) {
    server_.RegisterRequestHandler(base::BindRepeating(
        &ReturnForHostAndPath, host, path,
        base::BindRepeating(
            &CountRequest, hits,
            base::BindRepeating(&ReturnSubdomainResponse, &server_))));
  }

  RegistrationResult Fetch() {
    return FetchWithFederatedKey(
        RegistrationRequestParam::CreateForTesting(
            server_.GetURL("rp.a.test", "/redirect"),
            /*session_identifier=*/std::nullopt, kChallenge,
            /*authorization=*/std::nullopt),
        CreateSigningKey(), server_.GetURL("provider.a.test", "/"));
  }

  void DisableBlockRedirects() {
    AddScopedFeatureList().InitAndDisableFeature(
        features::kDeviceBoundSessionsFederatedRegistrationBlockRedirects);
  }

  base::HistogramTester histogram_tester_;
};

TEST_F(RegistrationFederatedRedirectTest, SameOriginBlocked) {
  std::atomic<int> target_hits = 0;
  AddRedirect("rp.a.test", "/redirect", "rp.a.test", "/reg");
  AddTarget("rp.a.test", "/reg", &target_hits);
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = Fetch();
  ASSERT_NE(result.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(result.SessionErrorForTesting()->type,
            SessionError::kFederatedRegistrationRedirected);
  EXPECT_EQ(target_hits.load(), 0);
  histogram_tester_.ExpectUniqueSample(kFederatedRedirectHistogram,
                                       kSameOriginBucket, 1);
}

TEST_F(RegistrationFederatedRedirectTest, CrossOriginBlocked) {
  std::atomic<int> target_hits = 0;
  AddRedirect("rp.a.test", "/redirect", "other.a.test", "/reg");
  AddTarget("other.a.test", "/reg", &target_hits);
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = Fetch();
  ASSERT_NE(result.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(result.SessionErrorForTesting()->type,
            SessionError::kFederatedRegistrationRedirected);
  EXPECT_EQ(target_hits.load(), 0);
  histogram_tester_.ExpectUniqueSample(kFederatedRedirectHistogram,
                                       kCrossOriginBucket, 1);
}

TEST_F(RegistrationFederatedRedirectTest, RoundTripBlockedAtFirstHop) {
  std::atomic<int> bounce_hits = 0;
  AddRedirect("rp.a.test", "/redirect", "other.a.test", "/bounce");
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "other.a.test", "/bounce",
      base::BindRepeating(
          &CountRequest, &bounce_hits,
          base::BindRepeating(&ReturnRedirect, "rp.a.test", "/reg"))));
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = Fetch();
  ASSERT_NE(result.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(result.SessionErrorForTesting()->type,
            SessionError::kFederatedRegistrationRedirected);
  EXPECT_EQ(bounce_hits.load(), 0);
  histogram_tester_.ExpectUniqueSample(kFederatedRedirectHistogram,
                                       kCrossOriginBucket, 1);
}

TEST_F(RegistrationFederatedRedirectTest,
       SameOriginFollowedWithoutBlockRedirects) {
  DisableBlockRedirects();
  std::atomic<int> target_hits = 0;
  AddRedirect("rp.a.test", "/redirect", "rp.a.test", "/reg");
  AddTarget("rp.a.test", "/reg", &target_hits);
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = Fetch();
  EXPECT_EQ(result.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(target_hits.load(), 1);
  histogram_tester_.ExpectUniqueSample(kFederatedRedirectHistogram,
                                       kSameOriginBucket, 1);
}

TEST_F(RegistrationFederatedRedirectTest,
       CrossOriginFollowedWithoutBlockRedirects) {
  DisableBlockRedirects();
  std::atomic<int> target_hits = 0;
  AddRedirect("rp.a.test", "/redirect", "other.a.test", "/reg");
  AddTarget("other.a.test", "/reg", &target_hits);
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = Fetch();
  EXPECT_EQ(result.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(target_hits.load(), 1);
  histogram_tester_.ExpectUniqueSample(kFederatedRedirectHistogram,
                                       kCrossOriginBucket, 1);
}

TEST_F(RegistrationFederatedRedirectTest,
       RoundTripFollowedWithoutBlockRedirects) {
  DisableBlockRedirects();
  std::atomic<int> bounce_hits = 0;
  std::atomic<int> target_hits = 0;
  AddRedirect("rp.a.test", "/redirect", "other.a.test", "/bounce");
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "other.a.test", "/bounce",
      base::BindRepeating(
          &CountRequest, &bounce_hits,
          base::BindRepeating(&ReturnRedirect, "rp.a.test", "/reg"))));
  AddTarget("rp.a.test", "/reg", &target_hits);
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = Fetch();
  EXPECT_EQ(result.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(bounce_hits.load(), 1);
  EXPECT_EQ(target_hits.load(), 1);
  histogram_tester_.ExpectUniqueSample(kFederatedRedirectHistogram,
                                       kCrossOriginBucket, 1);
}

// Only the first redirect is recorded.
TEST_F(RegistrationFederatedRedirectTest,
       MultiHopFollowedWithoutBlockRedirects) {
  DisableBlockRedirects();
  std::atomic<int> target_hits = 0;
  AddRedirect("rp.a.test", "/redirect", "rp.a.test", "/redirect2");
  AddRedirect("rp.a.test", "/redirect2", "other.a.test", "/reg");
  AddTarget("other.a.test", "/reg", &target_hits);
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = Fetch();
  EXPECT_EQ(result.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(target_hits.load(), 1);
  histogram_tester_.ExpectUniqueSample(kFederatedRedirectHistogram,
                                       kSameOriginBucket, 1);
}

// The provider only lets rp.a.test use its key. With
// `kDeviceBoundSessionsFederatedRegistrationBlockRedirects` disabled, a
// federated registration at rp.a.test follows a redirect to rp.b.test, which
// serves a config valid for rp.b.test. The same-site registration check must
// still reject it, or rp.b.test would get a session bound to the provider's
// key.
TEST_F(RegistrationFederatedRedirectTest,
       CrossSiteConfigRejectedWithoutBlockRedirects) {
  DisableBlockRedirects();
  std::atomic<int> target_hits = 0;
  AddRedirect("rp.a.test", "/redirect", "rp.b.test", "/reg");
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnForHostAndPath, "rp.b.test", "/reg",
      base::BindRepeating(&CountRequest, &target_hits,
                          base::BindRepeating(&ReturnResponse, HTTP_OK,
                                              kCrossSiteOriginScopedJson))));
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = Fetch();
  ASSERT_NE(result.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(result.SessionErrorForTesting()->type,
            SessionError::kCrossSiteRegistrationSessionConfig);
  EXPECT_EQ(target_hits.load(), 1);
  histogram_tester_.ExpectUniqueSample(kFederatedRedirectHistogram,
                                       kCrossOriginBucket, 1);
}

// The registration endpoint answers directly, so the request is recorded as
// the baseline.
TEST_F(RegistrationFederatedRedirectTest, NoRedirectRecorded) {
  std::atomic<int> target_hits = 0;
  AddTarget("rp.a.test", "/redirect", &target_hits);
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = Fetch();
  EXPECT_EQ(result.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(target_hits.load(), 1);
  histogram_tester_.ExpectUniqueSample(kFederatedRedirectHistogram,
                                       kNoRedirectBucket, 1);
}

TEST_F(RegistrationTest, RegistrationFailsIfCantSetCookies) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kSiteScopedValidJson));
  ASSERT_TRUE(server_.Start());

  GURL registration_url = server_.GetURL("a.test", "/");

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = GetBasicParam(registration_url);
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);

  network_delegate()->set_cookie_options(TestNetworkDelegate::NO_SET_COOKIE);

  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();
  const RegistrationResult& out_session = callback.outcome();
  EXPECT_EQ(out_session.SessionErrorForTesting()->type,
            SessionError::kBoundCookieSetForbidden);
}

TEST_F(RegistrationTest, RegisterAuthorizationNoChallenge) {
  base::HistogramTester histogram_tester;
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_OK, kSiteScopedValidJson));
  ASSERT_TRUE(server_.Start());

  RecordingNetLogObserver net_log_observer;
  TestRegistrationCallback callback;

  auto param = RegistrationRequestParam::CreateForTesting(
      GetBaseURL(), /*session_identifier=*/std::nullopt,
      /*challenge=*/std::nullopt, "authorization");
  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);
  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();

  // Validate the result is a session instead of an error.
  callback.outcome().SessionForTesting();
}

TEST_F(RegistrationTest, RefreshRetryTransientError) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kDeviceBoundSessionsRetryTransientRefreshErrors);
  base::HistogramTester histogram_tester;

  int request_count = 0;
  server_.RegisterRequestHandler(base::BindLambdaForTesting(
      [&request_count](const test_server::HttpRequest& request) {
        request_count++;
        if (request_count == 1) {
          // Trigger net error on first attempt (invalid raw response)
          return ReturnInvalidResponse(request);
        }
        // Success on the second attempt (the retry)
        return ReturnResponse(HTTP_OK, kSiteScopedValidJson, request);
      }));
  ASSERT_TRUE(server_.Start());

  TestRegistrationCallback callback;
  auto param = RegistrationRequestParam::CreateForTesting(
      server_.GetURL("a.test", "/"), kSessionIdentifier, kChallenge,
      /*authorization=*/std::nullopt);

  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);

  fetcher->StartFetchWithExistingKey(param, CreateSigningKey(),
                                     callback.callback());
  callback.WaitForCall();

  EXPECT_THAT(callback.outcome(), testing::Not(IsErrorRegistrationResult()));
  EXPECT_EQ(request_count, 2);

  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.Refresh.Network.Result.FirstAttempt",
      net::ERR_INVALID_HTTP_RESPONSE, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.Refresh.Network.Result.SecondAttempt", 200, 1);
  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.RefreshRequestCount.InitialCachedChallenge", 1,
      1);
  histogram_tester.ExpectTotalCount(
      "Net.DeviceBoundSessions.RefreshRequestCount.NoInitialCachedChallenge",
      0);
}

TEST_F(RegistrationTest, RefreshRetryTransientErrorOnSecondRoundtrip) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kDeviceBoundSessionsRetryTransientRefreshErrors);
  base::HistogramTester histogram_tester;

  int request_count = 0;
  int jwt_request_count = 0;
  server_.RegisterRequestHandler(
      base::BindLambdaForTesting([&request_count, &jwt_request_count](
                                     const test_server::HttpRequest& request) {
        request_count++;
        if (!request.headers.contains(kSessionResponseHeaderName)) {
          return ReturnChallengeResponse(HTTP_FORBIDDEN, "new_challenge");
        } else {
          jwt_request_count++;
          if (jwt_request_count == 1) {
            return ReturnInvalidResponse(request);
          }
          return ReturnResponse(HTTP_OK, kSiteScopedValidJson, request);
        }
      }));
  ASSERT_TRUE(server_.Start());

  std::unique_ptr<Session> session = CreateTestSession(kSessionIdentifier);
  EXPECT_EQ(session->cached_challenge(), std::nullopt);

  EXPECT_CALL(
      session_service(),
      GetSession(SessionKey{SchemefulSite(GetBaseURL()), session->id()}))
      .WillRepeatedly(Return(session.get()));

  EXPECT_CALL(session_service(), HandleResponseHeaders)
      .WillRepeatedly(
          [&session](DbscRequest& request, HttpResponseHeaders* headers) {
            session->set_cached_challenge("new_challenge");
          });

  EXPECT_CALL(session_service(), GetLatestSignedRefreshChallenge)
      .WillRepeatedly(Return(nullptr));
  EXPECT_CALL(session_service(),
              TryConsumeSigningQuota(SchemefulSite(GetBaseURL()),
                                     SigningQuotaOperation::kRefresh))
      .WillOnce(Return(true));
  EXPECT_CALL(session_service(), SetLatestSignedRefreshChallenge).Times(1);

  TestRegistrationCallback callback;
  auto param = RegistrationRequestParam::CreateForTesting(
      server_.GetURL("a.test", "/"), kSessionIdentifier,
      /*challenge=*/std::nullopt,
      /*authorization=*/std::nullopt);

  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);

  fetcher->StartFetchWithExistingKey(param, CreateSigningKey(),
                                     callback.callback());
  callback.WaitForCall();

  EXPECT_THAT(callback.outcome(), Not(IsErrorRegistrationResult()));
  EXPECT_EQ(request_count, 3);

  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "Net.DeviceBoundSessions.Refresh.Network.Result.FirstAttempt"),
      BucketsAre(Bucket(403, 1), Bucket(net::ERR_INVALID_HTTP_RESPONSE, 1)));
  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "Net.DeviceBoundSessions.Refresh.Network.Result.SecondAttempt"),
      BucketsAre(Bucket(200, 1)));
  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.RefreshRequestCount.NoInitialCachedChallenge", 2,
      1);
  histogram_tester.ExpectTotalCount(
      "Net.DeviceBoundSessions.RefreshRequestCount.InitialCachedChallenge", 0);
}

TEST_F(RegistrationTest, RefreshRetryTransientErrorOnBothRoundtrips) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kDeviceBoundSessionsRetryTransientRefreshErrors);
  base::HistogramTester histogram_tester;

  int no_jwt_request_count = 0;
  int jwt_request_count = 0;
  server_.RegisterRequestHandler(
      base::BindLambdaForTesting([&no_jwt_request_count, &jwt_request_count](
                                     const test_server::HttpRequest& request) {
        if (!request.headers.contains(kSessionResponseHeaderName)) {
          no_jwt_request_count++;
          if (no_jwt_request_count == 1) {
            return ReturnInvalidResponse(request);
          }
          return ReturnChallengeResponse(HTTP_FORBIDDEN, "new_challenge");
        } else {
          jwt_request_count++;
          if (jwt_request_count == 1) {
            return ReturnInvalidResponse(request);
          }
          return ReturnResponse(HTTP_OK, kSiteScopedValidJson, request);
        }
      }));
  ASSERT_TRUE(server_.Start());

  std::unique_ptr<Session> session = CreateTestSession(kSessionIdentifier);
  EXPECT_EQ(session->cached_challenge(), std::nullopt);

  EXPECT_CALL(
      session_service(),
      GetSession(SessionKey{SchemefulSite(GetBaseURL()), session->id()}))
      .WillRepeatedly(Return(session.get()));

  EXPECT_CALL(session_service(), HandleResponseHeaders)
      .WillRepeatedly(
          [&session](DbscRequest& request, HttpResponseHeaders* headers) {
            session->set_cached_challenge("new_challenge");
          });

  EXPECT_CALL(session_service(), GetLatestSignedRefreshChallenge)
      .WillRepeatedly(Return(nullptr));
  EXPECT_CALL(session_service(),
              TryConsumeSigningQuota(SchemefulSite(GetBaseURL()),
                                     SigningQuotaOperation::kRefresh))
      .WillOnce(Return(true));
  EXPECT_CALL(session_service(), SetLatestSignedRefreshChallenge).Times(1);

  TestRegistrationCallback callback;
  auto param = RegistrationRequestParam::CreateForTesting(
      server_.GetURL("a.test", "/"), kSessionIdentifier,
      /*challenge=*/std::nullopt,
      /*authorization=*/std::nullopt);

  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);

  fetcher->StartFetchWithExistingKey(param, CreateSigningKey(),
                                     callback.callback());
  callback.WaitForCall();

  EXPECT_THAT(callback.outcome(), Not(IsErrorRegistrationResult()));
  EXPECT_EQ(no_jwt_request_count, 2);
  EXPECT_EQ(jwt_request_count, 2);

  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "Net.DeviceBoundSessions.Refresh.Network.Result.FirstAttempt"),
      BucketsAre(Bucket(net::ERR_INVALID_HTTP_RESPONSE, 2)));
  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "Net.DeviceBoundSessions.Refresh.Network.Result.SecondAttempt"),
      BucketsAre(Bucket(403, 1), Bucket(200, 1)));
  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.RefreshRequestCount.NoInitialCachedChallenge", 2,
      1);
  histogram_tester.ExpectTotalCount(
      "Net.DeviceBoundSessions.RefreshRequestCount.InitialCachedChallenge", 0);
}

TEST_F(RegistrationTest, RefreshRetryTransientErrorDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kDeviceBoundSessionsRetryTransientRefreshErrors);
  base::HistogramTester histogram_tester;

  int request_count = 0;
  server_.RegisterRequestHandler(base::BindLambdaForTesting(
      [&request_count](const test_server::HttpRequest& request) {
        request_count++;
        if (request_count == 1) {
          // Trigger net error on first attempt (invalid raw response)
          return ReturnInvalidResponse(request);
        }
        // Success on the second attempt (the retry)
        return ReturnResponse(HTTP_OK, kSiteScopedValidJson, request);
      }));
  ASSERT_TRUE(server_.Start());

  TestRegistrationCallback callback;
  auto param = RegistrationRequestParam::CreateForTesting(
      server_.GetURL("a.test", "/"), kSessionIdentifier, kChallenge,
      /*authorization=*/std::nullopt);

  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);

  fetcher->StartFetchWithExistingKey(param, CreateSigningKey(),
                                     callback.callback());
  callback.WaitForCall();

  EXPECT_THAT(callback.outcome(), IsErrorRegistrationResult());
  EXPECT_EQ(request_count, 1);

  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.Refresh.Network.Result.FirstAttempt",
      net::ERR_INVALID_HTTP_RESPONSE, 1);
  histogram_tester.ExpectTotalCount(
      "Net.DeviceBoundSessions.Refresh.Network.Result.SecondAttempt", 0);
}

TEST_F(RegistrationTest, RegistrationNoRetryTransientError) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kDeviceBoundSessionsRetryTransientRefreshErrors);
  base::HistogramTester histogram_tester;

  int request_count = 0;
  server_.RegisterRequestHandler(base::BindLambdaForTesting(
      [&request_count](const test_server::HttpRequest& request) {
        request_count++;
        if (request_count == 1) {
          return ReturnInvalidResponse(request);
        }
        return ReturnResponse(HTTP_OK, kSiteScopedValidJson, request);
      }));
  ASSERT_TRUE(server_.Start());

  TestRegistrationCallback callback;
  auto param = RegistrationRequestParam::CreateForTesting(
      server_.GetURL("a.test", "/"), /*session_identifier=*/std::nullopt,
      kChallenge, /*authorization=*/std::nullopt);

  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context_.get(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);

  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  callback.WaitForCall();

  EXPECT_THAT(callback.outcome(), IsErrorRegistrationResult());
  EXPECT_EQ(request_count, 1);

  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.Registration.Network.Result",
      net::ERR_INVALID_HTTP_RESPONSE, 1);
  histogram_tester.ExpectTotalCount(
      "Net.DeviceBoundSessions.Refresh.Network.Result.FirstAttempt", 0);
}

// Refreshes a session whose refresh endpoint is on a.test or one of its
// subdomains and checks which session configs the refresh may return, possibly
// after redirects.
class RegistrationRefreshTest : public RegistrationTest {
 protected:
  static constexpr char kCrossSiteValidJson[] = R"json({
    "session_identifier": "session_id",
    "scope": { "include_site": false },
    "credentials": [{
      "type": "cookie",
      "name": "auth_cookie",
      "attributes": "Domain=b.test; Path=/; Secure; SameSite=None"
    }]
  })json";

  static constexpr char kSubdomainWellKnownHistogram[] =
      "Net.DeviceBoundSessions.SubdomainWellKnown.Network.Result";

  void AddRedirect(std::string_view from_host,
                   std::string_view from_path,
                   std::string_view to_host,
                   std::string_view to_path) {
    server_.RegisterRequestHandler(base::BindRepeating(
        &ReturnForHostAndPath, from_host, from_path,
        base::BindRepeating(&ReturnRedirect, to_host, to_path)));
  }

  void AddResponse(std::string_view host,
                   std::string_view path,
                   std::string body) {
    server_.RegisterRequestHandler(base::BindRepeating(
        &ReturnForHostAndPath, host, path,
        base::BindRepeating(&ReturnResponse, HTTP_OK, std::move(body))));
  }

  // Serves a session config that includes the whole a.test site at `host` +
  // `path`.
  void AddSiteScopedResponse(std::string_view host, std::string_view path) {
    server_.RegisterRequestHandler(base::BindRepeating(
        &ReturnForHostAndPath, host, path,
        base::BindRepeating(&ReturnSubdomainResponse, &server_)));
  }

  // Serves `handler` at `host` + "/.well-known/device-bound-sessions".
  void AddWellKnown(
      std::string_view host,
      test_server::EmbeddedTestServer::HandleRequestCallback handler) {
    server_.RegisterRequestHandler(base::BindRepeating(
        &ReturnForHostAndPath, host, "/.well-known/device-bound-sessions",
        std::move(handler)));
  }

  // Refreshes a session with the refresh endpoint on `refresh_host` and the
  // scope origin on `scope_host` (defaults to `refresh_host`).
  RegistrationResult FetchRefresh(std::string_view refresh_host = "a.test",
                                  bool include_site = false,
                                  std::string_view scope_host = "") {
    if (scope_host.empty()) {
      scope_host = refresh_host;
    }
    std::unique_ptr<Session> session = CreateTestSession(
        kSessionIdentifier, server_.GetURL(refresh_host, "/refresh"),
        server_.GetURL(scope_host, "/"), include_site);
    session->set_cached_challenge(kChallenge);
    const SessionKey session_key{SchemefulSite(session->refresh_url()),
                                 session->id()};
    ON_CALL(session_service(), GetSession(session_key))
        .WillByDefault(Return(session.get()));
    RegistrationResult result = FetchWithExistingKey(
        RegistrationRequestParam::CreateForRefresh(*session),
        CreateSigningKey());
    // `session` is destroyed on return, so stop handing it out.
    ON_CALL(session_service(), GetSession(session_key))
        .WillByDefault(Return(nullptr));
    return result;
  }

  void ExpectRefreshNetLogStatus(std::string_view expected_status) {
    std::vector<NetLogEntry> entries = net_log_observer_.GetEntriesWithType(
        NetLogEventType::DBSC_REFRESH_RESULT);
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_THAT(entries[0].params,
                DictionaryHasValue("status", base::Value(expected_status)));
  }

  // Refreshes an origin-scoped session on subdomain.a.test that tries to widen
  // its scope to the whole site, and expects the .well-known check to fail.
  void ExpectWideningRefreshFails(
      test_server::EmbeddedTestServer::HandleRequestCallback well_known_handler,
      SessionError::ErrorType expected_error) {
    AddWellKnown("a.test", std::move(well_known_handler));
    AddSiteScopedResponse("subdomain.a.test", "/refresh");
    ASSERT_TRUE(server_.Start());

    RegistrationResult result = FetchRefresh("subdomain.a.test");
    const SessionError* error = result.SessionErrorForTesting();
    ASSERT_NE(error, nullptr);
    EXPECT_EQ(error->type, expected_error);
    ExpectRefreshNetLogStatus("session_ended");
  }

  RecordingNetLogObserver net_log_observer_;
  base::HistogramTester histogram_tester_;
};

TEST_F(RegistrationRefreshTest, CrossSiteConfigRejected) {
  AddRedirect("a.test", "/refresh", "b.test", "/planted");
  AddResponse("b.test", "/planted", kCrossSiteValidJson);
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = FetchRefresh();
  ASSERT_NE(result.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(result.SessionErrorForTesting()->type,
            SessionError::kCrossSiteRefreshSessionConfig);
}

TEST_F(RegistrationRefreshTest, CrossSiteContinueFalseTerminatesSession) {
  AddRedirect("a.test", "/refresh", "b.test", "/terminate");
  AddResponse(
      "b.test", "/terminate",
      R"json({"session_identifier": "session_id", "continue": false})json");
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = FetchRefresh();
  ASSERT_NE(result.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(result.SessionErrorForTesting()->type,
            SessionError::kServerRequestedTermination);
}

TEST_F(RegistrationRefreshTest, CrossSiteEmptyResponseAllowed) {
  AddRedirect("a.test", "/refresh", "b.test", "/empty");
  AddResponse("b.test", "/empty", "");
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = FetchRefresh();
  EXPECT_EQ(result.SessionErrorForTesting(), nullptr);
  result.NoSessionConfigChangeForTesting();
}

TEST_F(RegistrationRefreshTest, CrossSiteBounceBackAllowed) {
  AddRedirect("a.test", "/refresh", "b.test", "/bounce");
  AddRedirect("b.test", "/bounce", "a.test", "/final");
  AddSiteScopedResponse("a.test", "/final");
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = FetchRefresh();
  EXPECT_EQ(result.SessionErrorForTesting(), nullptr);
}

TEST_F(RegistrationRefreshTest, SameSiteSubdomainAllowed) {
  AddRedirect("sub1.a.test", "/refresh", "sub2.a.test", "/final");
  AddResponse("sub2.a.test", "/final", R"json({
    "session_identifier": "session_id",
    "scope": { "include_site": false },
    "credentials": [{
      "type": "cookie",
      "name": "auth_cookie",
      "attributes": "Domain=a.test; Path=/; Secure; SameSite=None"
    }]
  })json");
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = FetchRefresh("sub1.a.test");
  EXPECT_EQ(result.SessionErrorForTesting(), nullptr);
}

TEST_F(RegistrationRefreshTest, CrossSiteAllowedWhenKillSwitchDisabled) {
  AddScopedFeatureList().InitAndDisableFeature(
      kDeviceBoundSessionsRequireSameSiteRefresh);
  AddRedirect("a.test", "/refresh", "b.test", "/planted");
  AddResponse("b.test", "/planted", kCrossSiteValidJson);
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = FetchRefresh();
  EXPECT_EQ(result.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(result.SessionForTesting().origin(),
            url::Origin::Create(server_.GetURL("b.test", "/")));
}

TEST_F(RegistrationRefreshTest, WidensIncludeSiteAllowed) {
  AddWellKnown(
      "a.test",
      base::BindRepeating(
          &ReturnWellKnown,
          R"json({"registering_origins": ["https://subdomain.a.test:$1"]})json"));
  AddSiteScopedResponse("subdomain.a.test", "/refresh");
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = FetchRefresh("subdomain.a.test");
  EXPECT_TRUE(result.SessionForTesting().includes_site());
  ExpectRefreshNetLogStatus("refreshed");
  histogram_tester_.ExpectUniqueSample(kSubdomainWellKnownHistogram, HTTP_OK,
                                       1);
}

TEST_F(RegistrationRefreshTest, WidensIncludeSiteWellKnownUnavailable) {
  ExpectWideningRefreshFails(
      base::BindRepeating(&ReturnResponse, HTTP_NOT_FOUND, ""),
      SessionError::kSubdomainRegistrationWellKnownUnavailable);
}

TEST_F(RegistrationRefreshTest,
       WidensIncludeSiteWellKnownServerErrorTerminatesSession) {
  ExpectWideningRefreshFails(
      base::BindRepeating(&ReturnResponse, HTTP_INTERNAL_SERVER_ERROR, ""),
      SessionError::kSubdomainRegistrationWellKnownUnavailable);
  histogram_tester_.ExpectUniqueSample(kSubdomainWellKnownHistogram,
                                       HTTP_INTERNAL_SERVER_ERROR, 1);
}

TEST_F(RegistrationRefreshTest,
       WidensIncludeSiteWellKnownNetErrorTerminatesSession) {
  ExpectWideningRefreshFails(
      base::BindRepeating(&ReturnInvalidResponse),
      SessionError::kSubdomainRegistrationWellKnownUnavailable);
  histogram_tester_.ExpectUniqueSample(kSubdomainWellKnownHistogram,
                                       net::ERR_INVALID_HTTP_RESPONSE, 1);
}

TEST_F(RegistrationRefreshTest, WidensIncludeSiteWellKnownMalformed) {
  ExpectWideningRefreshFails(
      base::BindRepeating(&ReturnResponse, HTTP_OK, "invalid JSON"),
      SessionError::kSubdomainRegistrationWellKnownMalformed);
}

TEST_F(RegistrationRefreshTest, WidensIncludeSiteUnauthorized) {
  ExpectWideningRefreshFails(
      base::BindRepeating(
          &ReturnWellKnown,
          R"json({"registering_origins": ["https://other.a.test:$1"]})json"),
      SessionError::kSubdomainRegistrationUnauthorized);
}

TEST_F(RegistrationRefreshTest,
       WidensIncludeSiteAllowedWhenKillSwitchDisabled) {
  AddScopedFeatureList().InitAndDisableFeature(
      kDeviceBoundSessionsCheckSubdomainOnRefresh);
  AddWellKnown("a.test",
               base::BindRepeating(&ReturnResponse, HTTP_NOT_FOUND, ""));
  AddSiteScopedResponse("subdomain.a.test", "/refresh");
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = FetchRefresh("subdomain.a.test");
  EXPECT_TRUE(result.SessionForTesting().includes_site());
  histogram_tester_.ExpectTotalCount(kSubdomainWellKnownHistogram, 0);
}

TEST_F(RegistrationRefreshTest, AlreadyIncludesSiteSkipsWellKnown) {
  AddWellKnown("a.test",
               base::BindRepeating(&ReturnResponse, HTTP_NOT_FOUND, ""));
  AddSiteScopedResponse("subdomain.a.test", "/refresh");
  ASSERT_TRUE(server_.Start());

  RegistrationResult result =
      FetchRefresh("subdomain.a.test", /*include_site=*/true,
                   /*scope_host=*/"a.test");
  EXPECT_TRUE(result.SessionForTesting().includes_site());
  histogram_tester_.ExpectTotalCount(kSubdomainWellKnownHistogram, 0);
}

TEST_F(RegistrationRefreshTest, ChecksWellKnownWhenSessionNotFound) {
  AddWellKnown("a.test",
               base::BindRepeating(&ReturnResponse, HTTP_NOT_FOUND, ""));
  AddSiteScopedResponse("subdomain.a.test", "/refresh");
  ASSERT_TRUE(server_.Start());

  // Simulates the session being deleted while the refresh request is in flight
  // (`SessionService::GetSession()` returns nullptr).
  RegistrationResult result = FetchWithExistingKey(
      RegistrationRequestParam::CreateForTesting(
          server_.GetURL("subdomain.a.test", "/refresh"), kSessionIdentifier,
          kChallenge, /*authorization=*/std::nullopt),
      CreateSigningKey());
  ASSERT_NE(result.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(result.SessionErrorForTesting()->type,
            SessionError::kSubdomainRegistrationWellKnownUnavailable);
  ExpectRefreshNetLogStatus("session_ended");
  histogram_tester_.ExpectUniqueSample(kSubdomainWellKnownHistogram,
                                       HTTP_NOT_FOUND, 1);
}

TEST_F(RegistrationRefreshTest, SameSiteRedirectToSubdomainChecksWellKnown) {
  AddRedirect("a.test", "/refresh", "subdomain.a.test", "/final");
  AddSiteScopedResponse("subdomain.a.test", "/final");
  AddWellKnown("a.test",
               base::BindRepeating(&ReturnResponse, HTTP_NOT_FOUND, ""));
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = FetchRefresh();
  ASSERT_NE(result.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(result.SessionErrorForTesting()->type,
            SessionError::kSubdomainRegistrationWellKnownUnavailable);
  histogram_tester_.ExpectUniqueSample(kSubdomainWellKnownHistogram,
                                       HTTP_NOT_FOUND, 1);
}

TEST_F(RegistrationRefreshTest, SameSiteRedirectToApexSkipsWellKnown) {
  AddRedirect("subdomain.a.test", "/refresh", "a.test", "/final");
  AddSiteScopedResponse("a.test", "/final");
  AddWellKnown("a.test",
               base::BindRepeating(&ReturnResponse, HTTP_NOT_FOUND, ""));
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = FetchRefresh("subdomain.a.test");
  EXPECT_TRUE(result.SessionForTesting().includes_site());
  histogram_tester_.ExpectTotalCount(kSubdomainWellKnownHistogram, 0);
}

TEST_F(RegistrationRefreshTest, CrossOriginScopeWithoutIncludeSiteRejected) {
  AddResponse("subdomain.a.test", "/refresh",
              kSubdomainValidJsonIncludeSiteFalse);
  ASSERT_TRUE(server_.Start());

  RegistrationResult result = FetchRefresh("subdomain.a.test");
  ASSERT_NE(result.SessionErrorForTesting(), nullptr);
  EXPECT_EQ(result.SessionErrorForTesting()->type,
            SessionError::kCrossOriginRegistrationSiteNotIncluded);
  ExpectRefreshNetLogStatus("session_ended");
}

// Serves a job that never completes, reporting each intercepted request to
// `on_intercept` so tests can inspect it.
class HungRequestInterceptor : public URLRequestInterceptor {
 public:
  explicit HungRequestInterceptor(
      base::RepeatingCallback<void(URLRequest*)> on_intercept)
      : on_intercept_(std::move(on_intercept)) {}
  ~HungRequestInterceptor() override = default;

  std::unique_ptr<URLRequestJob> MaybeInterceptRequest(
      URLRequest* request) const override {
    on_intercept_.Run(request);
    return std::make_unique<URLRequestFailedJob>(
        request, URLRequestFailedJob::START, ERR_IO_PENDING);
  }

 private:
  base::RepeatingCallback<void(URLRequest*)> on_intercept_;
};

class RegistrationTimeoutTest : public TestWithTaskEnvironment {
 protected:
  static constexpr char kHungRefreshUrl[] = "https://a.test/refresh";

  RegistrationTimeoutTest()
      : TestWithTaskEnvironment(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME),
        context_(CreateTestURLRequestContextBuilder()->Build()) {
    URLRequestFailedJob::AddUrlHandler();
  }

  ~RegistrationTimeoutTest() override {
    net::URLRequestFilter::GetInstance()->ClearHandlers();
  }

  URLRequestContext* context() { return context_.get(); }
  unexportable_keys::UnexportableKeyService& unexportable_key_service() {
    return unexportable_key_service_;
  }
  SessionServiceMock& session_service() { return session_service_; }

  UnexportableSigningKeyId CreateSigningKey() {
    base::test::TestFuture<
        unexportable_keys::ServiceErrorOr<UnexportableSigningKeyId>>
        future;
    unexportable_key_service_.GenerateSigningKeySlowlyAsync(
        CreateAlgArray(), kTaskPriority, future.GetCallback());
    return *future.Take();
  }

  // Makes requests to `kHungRefreshUrl` hang forever, recording the most recent
  // one for `hung_request()`.
  void InterceptHungRefreshRequests() {
    net::URLRequestFilter::GetInstance()->AddUrlInterceptor(
        GURL(kHungRefreshUrl),
        std::make_unique<HungRequestInterceptor>(
            base::BindLambdaForTesting([this](URLRequest* request) {
              hung_request_ = request->GetWeakPtr();
            })));
  }

  // Returns the most recent request intercepted by
  // `InterceptHungRefreshRequests()`, or null if there is none or it has been
  // destroyed.
  URLRequest* hung_request() const { return hung_request_.get(); }

  // Starts a refresh fetcher whose requests hang, using a new signing key.
  std::unique_ptr<RegistrationFetcher> StartHungRefreshFetcher(
      unexportable_keys::BackgroundTaskPriority priority,
      TestRegistrationCallback& callback) {
    InterceptHungRefreshRequests();
    auto param = RegistrationRequestParam::CreateForTesting(
        GURL(kHungRefreshUrl), kSessionIdentifier, kChallenge,
        /*authorization=*/std::nullopt);
    std::unique_ptr<RegistrationFetcher> fetcher =
        RegistrationFetcher::CreateFetcher(
            param, session_service(), unexportable_key_service(), context(),
            IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
            SiteForCookies(),
            /*net_log_source=*/std::nullopt,
            /*original_request_initiator=*/std::nullopt, priority);
    fetcher->StartFetchWithExistingKey(param, CreateSigningKey(),
                                       callback.callback());
    return fetcher;
  }

  // Fast-forwards by `delta`, then expects `callback` to have timed out.
  void FastForwardAndExpectTimeout(base::TimeDelta delta,
                                   TestRegistrationCallback& callback) {
    FastForwardBy(delta);
    ASSERT_TRUE(callback.has_called());
    EXPECT_THAT(callback.outcome(), IsErrorRegistrationResult());
    const SessionError* error = callback.outcome().SessionErrorForTesting();
    ASSERT_TRUE(error);
    EXPECT_EQ(error->type, SessionError::kNetError);
    ASSERT_TRUE(error->failed_request.has_value());
    EXPECT_EQ(error->failed_request->net_error, net::ERR_TIMED_OUT);
  }

 private:
  testing::NiceMock<SessionServiceMock> session_service_;
  std::unique_ptr<URLRequestContext> context_;
  crypto::ScopedFakeUnexportableKeyProvider scoped_fake_key_provider_;
  unexportable_keys::UnexportableKeyTaskManager task_manager_;
  unexportable_keys::UnexportableKeyServiceImpl unexportable_key_service_{
      task_manager_, kTaskOrigin, crypto::UnexportableKeyProvider::Config()};
  base::WeakPtr<URLRequest> hung_request_;
};

TEST_F(RegistrationTimeoutTest, RefreshTimeout) {
  base::HistogramTester histogram_tester;
  URLRequestFailedJob::AddUrlHandlerForHostname("a.test");

  GURL url =
      URLRequestFailedJob::GetMockHttpsUrlForHostname(ERR_IO_PENDING, "a.test");
  TestRegistrationCallback callback;
  auto param = RegistrationRequestParam::CreateForTesting(
      url, kSessionIdentifier, kChallenge, /*authorization=*/std::nullopt);

  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kUserBlocking);

  fetcher->StartFetchWithExistingKey(param, CreateSigningKey(),
                                     callback.callback());
  FastForwardAndExpectTimeout(base::Seconds(20), callback);

  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.Refresh.Network.Result", net::ERR_TIMED_OUT, 1);
}

TEST_F(RegistrationTimeoutTest, RegistrationTimeout) {
  base::HistogramTester histogram_tester;
  URLRequestFailedJob::AddUrlHandlerForHostname("a.test");

  GURL url =
      URLRequestFailedJob::GetMockHttpsUrlForHostname(ERR_IO_PENDING, "a.test");
  TestRegistrationCallback callback;
  auto param = RegistrationRequestParam::CreateForTesting(
      url, /*session_identifier=*/std::nullopt, kChallenge,
      /*authorization=*/std::nullopt);

  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          param, session_service(), unexportable_key_service(), context(),
          IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
          SiteForCookies(),
          /*net_log_source=*/std::nullopt,
          /*original_request_initiator=*/std::nullopt,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);

  fetcher->StartCreateTokenAndFetch(param, CreateAlgArray(),
                                    callback.callback());
  FastForwardBy(base::Seconds(20));
  EXPECT_FALSE(callback.has_called());
  FastForwardAndExpectTimeout(base::Seconds(10), callback);

  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.Registration.Network.Result", net::ERR_TIMED_OUT,
      1);
}

TEST_F(RegistrationTimeoutTest,
       MaybeRaisePriorityRaisesPriorityAndShortensTimeout) {
  base::HistogramTester histogram_tester;
  TestRegistrationCallback callback;
  std::unique_ptr<RegistrationFetcher> fetcher = StartHungRefreshFetcher(
      unexportable_keys::BackgroundTaskPriority::kBestEffort, callback);
  FastForwardBy(base::Seconds(5));
  ASSERT_TRUE(hung_request());
  EXPECT_EQ(hung_request()->priority(), IDLE);
  EXPECT_FALSE(callback.has_called());

  fetcher->MaybeRaisePriority(
      unexportable_keys::BackgroundTaskPriority::kUserBlocking);
  EXPECT_EQ(hung_request()->priority(), HIGHEST);

  // The 20s interactive timeout is measured from the upgrade, which is earlier
  // than the original 30s background deadline.
  FastForwardBy(base::Seconds(19));
  EXPECT_FALSE(callback.has_called());
  FastForwardAndExpectTimeout(base::Seconds(1), callback);

  histogram_tester.ExpectUniqueSample(
      "Net.DeviceBoundSessions.Refresh.Network.Result", net::ERR_TIMED_OUT, 1);
}

TEST_F(RegistrationTimeoutTest, MaybeRaisePriorityBeforeRequestStarts) {
  TestRegistrationCallback callback;
  std::unique_ptr<RegistrationFetcher> fetcher = StartHungRefreshFetcher(
      unexportable_keys::BackgroundTaskPriority::kBestEffort, callback);
  // Challenge signing is still in progress, so no request has been made yet.
  EXPECT_FALSE(hung_request());

  fetcher->MaybeRaisePriority(
      unexportable_keys::BackgroundTaskPriority::kUserBlocking);

  // The request made after signing uses the upgraded priority and timeout.
  FastForwardBy(base::Seconds(19));
  ASSERT_TRUE(hung_request());
  EXPECT_EQ(hung_request()->priority(), HIGHEST);
  EXPECT_FALSE(callback.has_called());
  FastForwardAndExpectTimeout(base::Seconds(1), callback);
}

TEST_F(RegistrationTimeoutTest, MaybeRaisePriorityDoesNotLowerPriority) {
  TestRegistrationCallback callback;
  std::unique_ptr<RegistrationFetcher> fetcher = StartHungRefreshFetcher(
      unexportable_keys::BackgroundTaskPriority::kUserBlocking, callback);
  FastForwardBy(base::Seconds(5));
  ASSERT_TRUE(hung_request());
  EXPECT_EQ(hung_request()->priority(), HIGHEST);

  fetcher->MaybeRaisePriority(
      unexportable_keys::BackgroundTaskPriority::kBestEffort);
  EXPECT_EQ(hung_request()->priority(), HIGHEST);

  // The original 20s interactive timeout still applies.
  FastForwardBy(base::Seconds(14));
  EXPECT_FALSE(callback.has_called());
  FastForwardAndExpectTimeout(base::Seconds(1), callback);
}

class RegistrationTokenHelperTest : public testing::Test {
 public:
  unexportable_keys::UnexportableKeyService& unexportable_key_service() {
    return unexportable_key_service_;
  }

  void RunBackgroundTasks() { task_environment_.RunUntilIdle(); }

 private:
  base::test::TaskEnvironment task_environment_{
      // QUEUED - tasks don't run until `RunUntilIdle()` is called.
      base::test::TaskEnvironment::ThreadPoolExecutionMode::QUEUED};
  unexportable_keys::UnexportableKeyTaskManager task_manager_;
  unexportable_keys::UnexportableKeyServiceImpl unexportable_key_service_{
      task_manager_, kTaskOrigin, crypto::UnexportableKeyProvider::Config()};
};

TEST_F(RegistrationTokenHelperTest, CreateSuccess) {
  crypto::ScopedFakeUnexportableKeyProvider scoped_fake_key_provider;
  base::test::TestFuture<SessionErrorOr<RegistrationFetcher::RegistrationToken>>
      future;
  RegistrationFetcher::CreateRegistrationTokenAsyncForTesting(
      unexportable_key_service(), "test_challenge",
      /*authorization=*/std::nullopt, future.GetCallback());
  RunBackgroundTasks();
  ASSERT_TRUE(future.Get().has_value());
}

TEST_F(RegistrationTokenHelperTest, CreateFail) {
  crypto::ScopedNullUnexportableKeyProvider scoped_null_key_provider;
  base::test::TestFuture<SessionErrorOr<RegistrationFetcher::RegistrationToken>>
      future;
  RegistrationFetcher::CreateRegistrationTokenAsyncForTesting(
      unexportable_key_service(), "test_challenge",
      /*authorization=*/std::nullopt, future.GetCallback());
  RunBackgroundTasks();
  EXPECT_FALSE(future.Get().has_value());
}

}  // namespace

}  // namespace net::device_bound_sessions
