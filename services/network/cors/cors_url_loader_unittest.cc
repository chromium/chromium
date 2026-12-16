// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/network/cors/cors_url_loader.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "mojo/public/cpp/bindings/message.h"
#include "mojo/public/cpp/system/functions.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/base/features.h"
#include "net/base/load_flags.h"
#include "net/base/net_errors.h"
#include "net/cookies/cookie_util.h"
#include "net/cookies/site_for_cookies.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/log/test_net_log_util.h"
#include "net/storage_access_api/status.h"
#include "net/test/gtest_util.h"
#include "net/url_request/referrer_policy.h"
#include "services/network/cookie_manager.h"
#include "services/network/cors/cors_url_loader_test_util.h"
#include "services/network/cors/preflight_cache.h"
#include "services/network/network_context.h"
#include "services/network/public/cpp/cors/cors_error_status.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/http_request_headers_update_params.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/cors.mojom.h"
#include "services/network/public/mojom/device_bound_sessions.mojom-shared.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/url_request.mojom-forward.h"
#include "services/network/test/mock_devtools_observer.h"
#include "services/network/test/test_url_loader_client.h"
#include "services/network/url_loader.h"
#include "services/network/url_loader_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_util.h"

namespace network::cors {
namespace {

using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Field;
using ::testing::IsEmpty;
using ::testing::IsNull;
using ::testing::Optional;
using ::testing::Pointee;

class CorsURLLoaderTest : public CorsURLLoaderTestBase {};

class ParameterizedCorsURLLoaderTest
    : public CorsURLLoaderTestBase,
      public testing::WithParamInterface<bool> {
 public:
  void SetUp() override {
    CorsURLLoaderTestBase::SetUp();
    if (IsAvoidCorsURLLoaderRestartOnRedirectEnabled()) {
      scoped_feature_list_.InitAndEnableFeature(
          features::kAvoidCorsURLLoaderRestartOnRedirect);
    } else {
      scoped_feature_list_.InitAndDisableFeature(
          features::kAvoidCorsURLLoaderRestartOnRedirect);
    }
  }

  bool IsAvoidCorsURLLoaderRestartOnRedirectEnabled() const {
    return GetParam();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All, ParameterizedCorsURLLoaderTest, testing::Bool());

// Like ParameterizedCorsURLLoaderTest, with the AllowUserAgentHeaderFromScript
// feature enabled, without which CorsURLLoaderFactory rejects requests that set
// `content_user_agent`.
class ParameterizedCorsURLLoaderUserAgentTest
    : public CorsURLLoaderTestBase,
      public testing::WithParamInterface<bool> {
 public:
  ParameterizedCorsURLLoaderUserAgentTest()
      : ParameterizedCorsURLLoaderUserAgentTest(
            /*extra_cors_exempt_headers=*/std::vector<std::string>()) {}

  explicit ParameterizedCorsURLLoaderUserAgentTest(
      std::vector<std::string> extra_cors_exempt_headers)
      : CorsURLLoaderTestBase(/*shared_dictionary_enabled=*/false,
                              std::move(extra_cors_exempt_headers)) {
    scoped_feature_list_.InitWithFeatureStates(
        {{features::kAvoidCorsURLLoaderRestartOnRedirect, GetParam()},
         {net::features::kAllowUserAgentHeaderFromScript, true}});
  }

  bool IsAvoidCorsURLLoaderRestartOnRedirectEnabled() const {
    return GetParam();
  }

  // Returns a CORS GET request from https://example.com to
  // https://example.com/foo.png, with `content_user_agent` set.
  static ResourceRequest CreateContentUserAgentRequest() {
    ResourceRequest request;
    request.mode = mojom::RequestMode::kCors;
    request.redirect_mode = mojom::RedirectMode::kFollow;
    request.credentials_mode = mojom::CredentialsMode::kOmit;
    request.method = net::HttpRequestHeaders::kGetMethod;
    request.url = GURL("https://example.com/foo.png");
    request.request_initiator =
        url::Origin::Create(GURL("https://example.com"));
    request.content_user_agent = "ContentAgent/1.0";
    return request;
  }

  // Completes the current request with a response that passes the CORS check.
  void CompleteWithCorsResponse() {
    NotifyLoaderClientOnReceiveResponse(
        {{"Access-Control-Allow-Origin", "https://example.com"}});
    NotifyLoaderClientOnComplete(net::OK);
    RunUntilComplete();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         ParameterizedCorsURLLoaderUserAgentTest,
                         testing::Bool());

// With User-Agent in the CORS-exempt list, so that a redirect can set it in
// `modified_cors_exempt_headers`. The allowlist match in
// `IsValidCorsExemptHeaders` is exact-case, hence the lowercase name.
class ParameterizedCorsURLLoaderUserAgentCorsExemptTest
    : public ParameterizedCorsURLLoaderUserAgentTest {
 public:
  ParameterizedCorsURLLoaderUserAgentCorsExemptTest()
      : ParameterizedCorsURLLoaderUserAgentTest(
            /*extra_cors_exempt_headers=*/{"user-agent"}) {}
};

INSTANTIATE_TEST_SUITE_P(All,
                         ParameterizedCorsURLLoaderUserAgentCorsExemptTest,
                         testing::Bool());

// A User-Agent that a redirect both removes and sets in
// `modified_cors_exempt_headers` keeps `content_user_agent`: the CORS-exempt
// value wins for the request, and later requests can still fall back to the
// browser-supplied User-Agent.
TEST_P(ParameterizedCorsURLLoaderUserAgentCorsExemptTest,
       RemoveAndModifyCorsExemptUserAgentOnRedirect) {
  const GURL new_url("https://other.example.com/bar.png");
  CreateLoaderAndStart(CreateContentUserAgentRequest());
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.removed_headers = {"user-agent"};
  headers_update_params.modified_cors_exempt_headers.SetHeader(
      "user-agent", "ExemptAgent/1.0");
  FollowRedirect(std::move(headers_update_params));

  if (IsAvoidCorsURLLoaderRestartOnRedirectEnabled()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return current_loader()->follow_redirect_called(); }));
    EXPECT_EQ(1, num_created_loaders());
    EXPECT_EQ("ExemptAgent/1.0", current_loader()
                                     ->last_headers_update_params()
                                     .modified_cors_exempt_headers.GetHeader(
                                         net::HttpRequestHeaders::kUserAgent));
  } else {
    RunUntilCreateLoaderAndStartCalled();
    EXPECT_EQ(2, num_created_loaders());
    EXPECT_EQ(new_url, GetRequest().url);
    EXPECT_EQ("ExemptAgent/1.0", GetRequest().cors_exempt_headers.GetHeader(
                                     net::HttpRequestHeaders::kUserAgent));
    // Kept, so later requests can still fall back to the browser-supplied
    // User-Agent.
    EXPECT_EQ("ContentAgent/1.0", GetRequest().content_user_agent);
  }

  CompleteWithCorsResponse();
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

// A User-Agent in `cors_exempt_headers` and `content_user_agent` that a
// redirect removes is gone from the restarted request.
TEST_P(ParameterizedCorsURLLoaderUserAgentCorsExemptTest,
       RemoveCorsExemptUserAgentOnRedirect) {
  const GURL new_url("https://other.example.com/bar.png");
  ResourceRequest request = CreateContentUserAgentRequest();
  // Lowercase, to match the exact-case entry in the cors-exempt allowlist.
  request.cors_exempt_headers.SetHeader("user-agent", "ExemptAgent/1.0");
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.removed_headers = {"user-agent"};
  FollowRedirect(std::move(headers_update_params));

  if (IsAvoidCorsURLLoaderRestartOnRedirectEnabled()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return current_loader()->follow_redirect_called(); }));
    EXPECT_EQ(1, num_created_loaders());
    EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
                ElementsAre("user-agent"));
  } else {
    RunUntilCreateLoaderAndStartCalled();
    EXPECT_EQ(2, num_created_loaders());
    EXPECT_EQ(std::nullopt, GetRequest().cors_exempt_headers.GetHeader(
                                net::HttpRequestHeaders::kUserAgent));
    EXPECT_EQ(std::nullopt, GetRequest().content_user_agent);
  }

  CompleteWithCorsResponse();
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

class BadMessageTestHelper {
 public:
  BadMessageTestHelper()
      : dummy_message_(0, 0, 0, 0, nullptr), context_(&dummy_message_) {}

  BadMessageTestHelper(const BadMessageTestHelper&) = delete;
  BadMessageTestHelper& operator=(const BadMessageTestHelper&) = delete;

  ~BadMessageTestHelper() = default;

  const std::vector<std::string>& bad_message_reports() const {
    return bad_message_reports_;
  }

 private:
  void OnBadMessage(const std::string& reason) {
    bad_message_reports_.push_back(reason);
  }

  std::vector<std::string> bad_message_reports_;

  mojo::Message dummy_message_;
  mojo::internal::MessageDispatchContext context_;
  mojo::ScopedDefaultProcessErrorHandlerForTesting error_handler_{
      base::BindRepeating(&BadMessageTestHelper::OnBadMessage,
                          base::Unretained(this))};
};

TEST_F(CorsURLLoaderTest, NoCorsWithInvalidMethod) {
  ResourceRequest request;
  request.mode = mojom::RequestMode::kNoCors;
  request.credentials_mode = mojom::CredentialsMode::kInclude;
  request.url = GURL("https://example.com/");
  request.request_initiator = url::Origin::Create(request.url);
  request.method = "GET\r\nHost: other.example.com";

  BadMessageTestHelper bad_message_helper;
  CreateLoaderAndStart(request);
  RunUntilComplete();

  EXPECT_FALSE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
  EXPECT_THAT(
      bad_message_helper.bad_message_reports(),
      ElementsAre("CorsURLLoaderFactory: invalid characters in method"));
}

TEST_F(CorsURLLoaderTest, ForbiddenMethods) {
  const struct {
    std::string forbidden_method;
    bool expect_allowed_for_no_cors;
  } kTestCases[] = {
      // CONNECT, TRACE and TRACK are not allowed for any mode.
      {"CONNECT", false},
      {"TRACE", false},
      {"TRACK", false},
  };
  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.forbidden_method);
    for (const mojom::RequestMode mode :
         {mojom::RequestMode::kSameOrigin, mojom::RequestMode::kNoCors,
          mojom::RequestMode::kCors,
          mojom::RequestMode::kCorsWithForcedPreflight,
          mojom::RequestMode::kNavigate}) {
      SCOPED_TRACE(mode);

      const url::Origin default_initiator_origin =
          url::Origin::Create(GURL("https://example.com"));
      ResetFactory(
          url::Origin::Create(GURL("https://example.com")) /* initiator */,
          OriginatingProcessId::browser());

      bool expect_allowed = (mode == mojom::RequestMode::kNoCors &&
                             test_case.expect_allowed_for_no_cors);

      ResourceRequest request;
      request.mode = mode;
      request.credentials_mode = mojom::CredentialsMode::kInclude;
      request.url = GURL("https://example.com/");
      request.request_initiator = url::Origin::Create(request.url);
      request.method = test_case.forbidden_method;

      BadMessageTestHelper bad_message_helper;
      CreateLoaderAndStart(request);
      if (expect_allowed) {
        RunUntilCreateLoaderAndStartCalled();
        NotifyLoaderClientOnReceiveResponse();
        NotifyLoaderClientOnComplete(net::OK);
      }
      RunUntilComplete();

      EXPECT_EQ(expect_allowed, IsNetworkLoaderStarted());
      EXPECT_FALSE(client().has_received_redirect());
      EXPECT_EQ(expect_allowed, client().has_received_response());
      EXPECT_TRUE(client().has_received_completion());
      if (expect_allowed) {
        EXPECT_THAT(client().completion_status().error_code, net::test::IsOk());
        EXPECT_THAT(bad_message_helper.bad_message_reports(), IsEmpty());
      } else {
        EXPECT_THAT(client().completion_status().error_code,
                    net::test::IsError(net::ERR_INVALID_ARGUMENT));
        EXPECT_THAT(bad_message_helper.bad_message_reports(),
                    ElementsAre("CorsURLLoaderFactory: Forbidden method"));
      }
    }
  }
}

TEST_F(CorsURLLoaderTest, ForbiddenMethodOverride) {
  const struct {
    std::string header_name;
    std::string header_value;
  } kTestCases[] = {
      {"X-HTTP-Method-Override", "TRACE"},
      {"X-HTTP-Method-Override", "TRACK"},
      {"X-HTTP-Method-Override", "CONNECT"},
      {"X-HTTP-Method", "TRACE"},
      {"X-Method-Override", "TRACE"},
  };
  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.header_name);
    SCOPED_TRACE(test_case.header_value);
    for (const mojom::RequestMode mode :
         {mojom::RequestMode::kSameOrigin, mojom::RequestMode::kNoCors,
          mojom::RequestMode::kCors,
          mojom::RequestMode::kCorsWithForcedPreflight,
          mojom::RequestMode::kNavigate}) {
      SCOPED_TRACE(mode);

      ResetFactory(
          url::Origin::Create(GURL("https://example.com")) /* initiator */,
          OriginatingProcessId::browser());

      ResourceRequest request;
      request.mode = mode;
      request.credentials_mode = mojom::CredentialsMode::kInclude;
      request.url = GURL("https://example.com/");
      request.request_initiator = url::Origin::Create(request.url);
      request.method = "POST";
      request.headers.SetHeader(test_case.header_name, test_case.header_value);

      BadMessageTestHelper bad_message_helper;
      CreateLoaderAndStart(request);
      if (IsNetworkLoaderStarted()) {
        RunUntilCreateLoaderAndStartCalled();
        NotifyLoaderClientOnReceiveResponse();
        NotifyLoaderClientOnComplete(net::OK);
      }
      RunUntilComplete();

      EXPECT_FALSE(IsNetworkLoaderStarted());
      EXPECT_FALSE(client().has_received_redirect());
      EXPECT_FALSE(client().has_received_response());
      EXPECT_TRUE(client().has_received_completion());
      EXPECT_THAT(client().completion_status().error_code,
                  net::test::IsError(net::ERR_INVALID_ARGUMENT));
    }
  }
}

TEST_F(CorsURLLoaderTest, SameOriginWithoutInitiator) {
  ResourceRequest request;
  request.mode = mojom::RequestMode::kSameOrigin;
  request.credentials_mode = mojom::CredentialsMode::kInclude;
  request.url = GURL("https://example.com/");
  request.request_initiator = std::nullopt;

  BadMessageTestHelper bad_message_helper;
  CreateLoaderAndStart(request);
  RunUntilComplete();

  EXPECT_FALSE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
  EXPECT_THAT(
      bad_message_helper.bad_message_reports(),
      ::testing::ElementsAre("CorsURLLoaderFactory: cors without initiator"));
}

TEST_F(CorsURLLoaderTest, NoCorsWithoutInitiator) {
  // This test needs to simulate a factory used from the browser process,
  // because only the browser process may start requests with no
  // `request_initiator`.  A renderer process would have run into NOTREACHED and
  // mojo::ReportBadMessage via InitiatorLockCompatibility::kNoInitiator case in
  // CorsURLLoaderFactory::IsValidRequest.
  ResetFactory(std::nullopt /* initiator */, OriginatingProcessId::browser());

  ResourceRequest request;
  request.mode = mojom::RequestMode::kNoCors;
  request.credentials_mode = mojom::CredentialsMode::kInclude;
  request.url = GURL("https://example.com/");
  request.request_initiator = std::nullopt;

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();
  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, CorsWithoutInitiator) {
  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kInclude;
  request.url = GURL("https://example.com/");
  request.request_initiator = std::nullopt;

  BadMessageTestHelper bad_message_helper;
  CreateLoaderAndStart(request);
  RunUntilComplete();

  EXPECT_FALSE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
  EXPECT_THAT(bad_message_helper.bad_message_reports(),
              ElementsAre("CorsURLLoaderFactory: cors without initiator"));
}

TEST_F(CorsURLLoaderTest, NavigateWithoutInitiator) {
  ResetFactory(std::nullopt /* initiator */, OriginatingProcessId::browser());

  ResourceRequest request;
  request.mode = mojom::RequestMode::kNavigate;
  request.credentials_mode = mojom::CredentialsMode::kInclude;
  request.url = GURL("https://example.com/");
  request.request_initiator = std::nullopt;

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();
  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, NavigateWithEarlyHints) {
  ResetFactory(std::nullopt /* initiator */, OriginatingProcessId::browser());

  ResourceRequest request;
  request.mode = mojom::RequestMode::kNavigate;
  request.credentials_mode = mojom::CredentialsMode::kInclude;
  request.url = GURL("https://example.com/");
  request.request_initiator = std::nullopt;

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();
  NotifyLoaderClientOnReceiveEarlyHints();
  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_TRUE(client().has_received_early_hints());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, NavigationFromRenderer) {
  ResetFactory(url::Origin::Create(GURL("https://example.com/")),
               kRendererProcessId);

  ResourceRequest request;
  request.mode = mojom::RequestMode::kNavigate;
  request.redirect_mode = mojom::RedirectMode::kManual;
  request.url = GURL("https://some.other.example.com/");
  request.navigation_redirect_chain.push_back(request.url);
  request.request_initiator = std::nullopt;

  BadMessageTestHelper bad_message_helper;
  CreateLoaderAndStart(request);
  RunUntilComplete();

  EXPECT_FALSE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
  EXPECT_THAT(bad_message_helper.bad_message_reports(),
              ElementsAre("CorsURLLoaderFactory: lock VS initiator mismatch"));
}

TEST_F(CorsURLLoaderTest, SameOriginRequest) {
  const GURL url("https://example.com/foo.png");
  CreateLoaderAndStart(url.DeprecatedGetOriginAsURL(), url,
                       mojom::RequestMode::kSameOrigin);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, SameOriginRequestWithEarlyHints) {
  const GURL url("https://example.com/foo.png");
  CreateLoaderAndStart(url.DeprecatedGetOriginAsURL(), url,
                       mojom::RequestMode::kSameOrigin);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveEarlyHints();
  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  // client() should not receive Early Hints since the request is not
  // navigation.
  EXPECT_FALSE(client().has_received_early_hints());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, CrossOriginRequestWithNoCorsMode) {
  const GURL origin("https://example.com");
  const GURL url("http://other.example.com/foo.png");
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kNoCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
  EXPECT_FALSE(
      GetRequest().headers.HasHeader(net::HttpRequestHeaders::kOrigin));
}

TEST_F(CorsURLLoaderTest,
       CrossOriginRequestWithNoCorsModeAndForgedOriginHeader) {
  const GURL origin("https://example.com");
  const GURL url("http://other.example.com/foo.png");
  ResourceRequest request;
  request.mode = mojom::RequestMode::kNoCors;
  request.credentials_mode = mojom::CredentialsMode::kInclude;
  request.method = "GET";
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.headers.SetHeader(net::HttpRequestHeaders::kOrigin,
                            "https://forged.example.com");

  BadMessageTestHelper bad_message_helper;
  CreateLoaderAndStart(request);

  RunUntilComplete();

  EXPECT_FALSE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
  EXPECT_THAT(
      bad_message_helper.bad_message_reports(),
      ElementsAre(
          "CorsURLLoader: Invalid Origin header is not permitted for this "
          "request"));
}

TEST_F(
    CorsURLLoaderTest,
    CrossOriginRequestWithNoCorsModeAndForgedOriginHeaderFromBrowserProcess) {
  const GURL origin("https://example.com");
  const GURL url("http://other.example.com/foo.png");
  ResetFactory(url::Origin::Create(origin), OriginatingProcessId::browser());

  ResourceRequest request;
  request.mode = mojom::RequestMode::kNoCors;
  request.credentials_mode = mojom::CredentialsMode::kInclude;
  request.method = "GET";
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.headers.SetHeader(net::HttpRequestHeaders::kOrigin,
                            "https://forged.example.com");
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
  EXPECT_EQ(GetRequest().headers.GetHeader(net::HttpRequestHeaders::kOrigin),
            "https://forged.example.com");
}

TEST_F(
    CorsURLLoaderTest,
    CrossOriginRequestWithNoCorsModeAndForgedOriginHeaderFromExtensionWithPermission) {
  url::ScopedSchemeRegistryForTests scoped_registry;
  url::AddStandardScheme("chrome-extension", url::SCHEME_WITH_HOST);

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kBypassRequestForbiddenHeadersCheck);

  const GURL origin("https://example.com");
  const GURL url("http://other.example.com/foo.png");
  const url::Origin extension_origin =
      url::Origin::Create(GURL("chrome-extension://abcdefghijklmnop"));

  ResetFactoryParams factory_params;
  factory_params.ignore_isolated_world_origin = false;
  factory_params.isolated_world_origin_lock = extension_origin;
  ResetFactory(url::Origin::Create(origin), kRendererProcessId, factory_params);

  AddAllowListEntryForOrigin(extension_origin, std::string(url.scheme()),
                             std::string(url.host()),
                             mojom::CorsDomainMatchMode::kDisallowSubdomains);

  ResourceRequest request;
  request.mode = mojom::RequestMode::kNoCors;
  request.credentials_mode = mojom::CredentialsMode::kInclude;
  request.method = "GET";
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.isolated_world_origin = extension_origin;
  request.headers.SetHeader(net::HttpRequestHeaders::kOrigin,
                            "chrome-extension://abcdefghijklmnop");
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
  EXPECT_EQ(GetRequest().headers.GetHeader(net::HttpRequestHeaders::kOrigin),
            "chrome-extension://abcdefghijklmnop");
}

TEST_F(CorsURLLoaderTest,
       CrossOriginRequestWithNoCorsModeAndForgedOriginHeaderOnRedirect) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  ResourceRequest request;
  request.mode = mojom::RequestMode::kNoCors;
  request.credentials_mode = mojom::CredentialsMode::kInclude;
  request.method = "GET";
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();
  EXPECT_EQ(1, num_created_loaders());

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "GET", GURL("https://example.com/bar.png")));
  RunUntilRedirectReceived();

  ASSERT_TRUE(IsNetworkLoaderStarted());
  EXPECT_TRUE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_FALSE(client().has_received_completion());

  BadMessageTestHelper bad_message_helper;
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.modified_headers.SetHeader(
      net::HttpRequestHeaders::kOrigin, "https://forged.example.com");
  FollowRedirect(std::move(headers_update_params));
  RunUntilComplete();

  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
  EXPECT_THAT(
      bad_message_helper.bad_message_reports(),
      ElementsAre("CorsURLLoader: Invalid Origin header modification on "
                  "redirect is not permitted"));
}

TEST_F(CorsURLLoaderTest, CrossOriginRequestWithNoCorsModeAndPatchMethod) {
  const GURL origin("https://example.com");
  const GURL url("http://other.example.com/foo.png");
  ResourceRequest request;
  request.mode = mojom::RequestMode::kNoCors;
  request.credentials_mode = mojom::CredentialsMode::kInclude;
  request.method = "PATCH";
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
  EXPECT_EQ(GetRequest().headers.GetHeader(net::HttpRequestHeaders::kOrigin),
            "https://example.com");
}

TEST_F(CorsURLLoaderTest, CrossOriginRequestFetchRequestModeSameOrigin) {
  const GURL origin("https://example.com");
  const GURL url("http://other.example.com/foo.png");
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kSameOrigin);

  RunUntilComplete();

  // This call never hits the network URLLoader (i.e. the TestURLLoaderFactory)
  // because it is fails right away.
  EXPECT_FALSE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_EQ(net::ERR_FAILED, client().completion_status().error_code);
  ASSERT_TRUE(client().completion_status().cors_error_status);
  EXPECT_EQ(mojom::CorsError::kDisallowedByMode,
            client().completion_status().cors_error_status->cors_error);
}

TEST_F(CorsURLLoaderTest, CrossOriginRequestWithCorsModeButMissingCorsHeader) {
  const GURL origin("https://example.com");
  const GURL url("http://other.example.com/foo.png");
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_EQ(GetRequest().headers.GetHeader(net::HttpRequestHeaders::kOrigin),
            "https://example.com");
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_EQ(net::ERR_FAILED, client().completion_status().error_code);
  ASSERT_TRUE(client().completion_status().cors_error_status);
  EXPECT_EQ(mojom::CorsError::kMissingAllowOriginHeader,
            client().completion_status().cors_error_status->cors_error);
}

TEST_F(CorsURLLoaderTest, CrossOriginRequestWithCorsMode) {
  const GURL origin("https://example.com");
  const GURL url("http://other.example.com/foo.png");
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, DeviceBoundSessionUsageSameOrigin) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kNoCors);
  RunUntilCreateLoaderAndStartCalled();

  auto response = mojom::URLResponseHead::New();
  response->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      "HTTP/1.1 200 OK\nContent-Type: image/png\n");
  response->device_bound_session_usage =
      mojom::DeviceBoundSessionUsage::kInScopeRefreshNotYetNeeded;
  NotifyLoaderClientOnReceiveResponse(std::move(response));
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  ASSERT_TRUE(client().has_received_response());
  EXPECT_EQ(mojom::FetchResponseType::kBasic,
            client().response_head()->response_type);
  EXPECT_EQ(mojom::DeviceBoundSessionUsage::kInScopeRefreshNotYetNeeded,
            client().response_head()->device_bound_session_usage);
}

TEST_F(CorsURLLoaderTest, DeviceBoundSessionUsageCrossOriginNoCors) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kNoCors);
  RunUntilCreateLoaderAndStartCalled();

  auto response = mojom::URLResponseHead::New();
  response->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      "HTTP/1.1 200 OK\nContent-Type: image/png\n");
  response->device_bound_session_usage =
      mojom::DeviceBoundSessionUsage::kInScopeRefreshNotYetNeeded;
  NotifyLoaderClientOnReceiveResponse(std::move(response));
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  ASSERT_TRUE(client().has_received_response());
  EXPECT_EQ(mojom::FetchResponseType::kOpaque,
            client().response_head()->response_type);
  EXPECT_EQ(mojom::DeviceBoundSessionUsage::kUnknown,
            client().response_head()->device_bound_session_usage);
}

TEST_F(CorsURLLoaderTest, DeviceBoundSessionUsageCrossOriginCors) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  auto response = mojom::URLResponseHead::New();
  response->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      "HTTP/1.1 200 OK\nContent-Type: image/png\n");
  response->headers->SetHeader("Access-Control-Allow-Origin",
                               "https://example.com");
  response->device_bound_session_usage =
      mojom::DeviceBoundSessionUsage::kInScopeRefreshNotYetNeeded;
  NotifyLoaderClientOnReceiveResponse(std::move(response));
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  ASSERT_TRUE(client().has_received_response());
  EXPECT_EQ(mojom::FetchResponseType::kCors,
            client().response_head()->response_type);
  EXPECT_EQ(mojom::DeviceBoundSessionUsage::kUnknown,
            client().response_head()->device_bound_session_usage);
}

TEST_F(CorsURLLoaderTest, DidUseServerHttpAuthSameOrigin) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kNoCors);
  RunUntilCreateLoaderAndStartCalled();

  auto response = mojom::URLResponseHead::New();
  response->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      "HTTP/1.1 200 OK\nContent-Type: image/png\n");
  response->did_use_server_http_auth = true;
  NotifyLoaderClientOnReceiveResponse(std::move(response));
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  ASSERT_TRUE(client().has_received_response());
  EXPECT_EQ(mojom::FetchResponseType::kBasic,
            client().response_head()->response_type);
  EXPECT_TRUE(client().response_head()->did_use_server_http_auth);
}

TEST_F(CorsURLLoaderTest, DidUseServerHttpAuthCrossOriginNoCors) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kNoCors);
  RunUntilCreateLoaderAndStartCalled();

  auto response = mojom::URLResponseHead::New();
  response->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      "HTTP/1.1 200 OK\nContent-Type: image/png\n");
  response->did_use_server_http_auth = true;
  NotifyLoaderClientOnReceiveResponse(std::move(response));
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  ASSERT_TRUE(client().has_received_response());
  EXPECT_EQ(mojom::FetchResponseType::kOpaque,
            client().response_head()->response_type);
  EXPECT_FALSE(client().response_head()->did_use_server_http_auth);
}

TEST_F(CorsURLLoaderTest, DidUseServerHttpAuthCrossOriginCors) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  auto response = mojom::URLResponseHead::New();
  response->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      "HTTP/1.1 200 OK\nContent-Type: image/png\n");
  response->headers->SetHeader("Access-Control-Allow-Origin",
                               "https://example.com");
  response->did_use_server_http_auth = true;
  NotifyLoaderClientOnReceiveResponse(std::move(response));
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  ASSERT_TRUE(client().has_received_response());
  EXPECT_EQ(mojom::FetchResponseType::kCors,
            client().response_head()->response_type);
  EXPECT_FALSE(client().response_head()->did_use_server_http_auth);
}

TEST_F(CorsURLLoaderTest, DidUseServerHttpAuthSameOriginRedirect) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  const GURL new_url("https://example.com/bar.png");
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kNoCors);
  RunUntilCreateLoaderAndStartCalled();

  auto response = mojom::URLResponseHead::New();
  response->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      "HTTP/1.1 301 Moved Permanently\n");
  response->did_use_server_http_auth = true;
  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url),
                                      std::move(response));
  RunUntilRedirectReceived();

  ASSERT_TRUE(client().has_received_redirect());
  EXPECT_EQ(mojom::FetchResponseType::kBasic,
            client().response_head()->response_type);
  EXPECT_TRUE(client().response_head()->did_use_server_http_auth);
}

TEST_F(CorsURLLoaderTest, DidUseServerHttpAuthCrossOriginNoCorsRedirect) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");
  const GURL new_url("https://other.example.com/bar.png");
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kNoCors);
  RunUntilCreateLoaderAndStartCalled();

  auto response = mojom::URLResponseHead::New();
  response->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      "HTTP/1.1 301 Moved Permanently\n");
  response->did_use_server_http_auth = true;
  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url),
                                      std::move(response));
  RunUntilRedirectReceived();

  ASSERT_TRUE(client().has_received_redirect());
  EXPECT_EQ(mojom::FetchResponseType::kOpaque,
            client().response_head()->response_type);
  EXPECT_FALSE(client().response_head()->did_use_server_http_auth);
}

TEST_F(CorsURLLoaderTest, DidUseServerHttpAuthManualRedirect) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  const GURL new_url("https://example.com/bar.png");
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kNavigate,
                       mojom::RedirectMode::kManual,
                       mojom::CredentialsMode::kInclude);
  RunUntilCreateLoaderAndStartCalled();

  auto response = mojom::URLResponseHead::New();
  response->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      "HTTP/1.1 301 Moved Permanently\n");
  response->did_use_server_http_auth = true;
  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url),
                                      std::move(response));
  RunUntilRedirectReceived();

  ASSERT_TRUE(client().has_received_redirect());
  EXPECT_EQ(mojom::FetchResponseType::kOpaqueRedirect,
            client().response_head()->response_type);
  EXPECT_FALSE(client().response_head()->did_use_server_http_auth);
}

TEST_F(CorsURLLoaderTest, WasCookieInRequestSameOrigin) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kNoCors);
  RunUntilCreateLoaderAndStartCalled();

  auto response = mojom::URLResponseHead::New();
  response->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      "HTTP/1.1 200 OK\nContent-Type: image/png\n");
  response->was_cookie_in_request = true;
  NotifyLoaderClientOnReceiveResponse(std::move(response));
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  ASSERT_TRUE(client().has_received_response());
  EXPECT_EQ(mojom::FetchResponseType::kBasic,
            client().response_head()->response_type);
  EXPECT_TRUE(client().response_head()->was_cookie_in_request);
}

TEST_F(CorsURLLoaderTest, WasCookieInRequestCrossOriginNoCors) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kNoCors);
  RunUntilCreateLoaderAndStartCalled();

  auto response = mojom::URLResponseHead::New();
  response->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      "HTTP/1.1 200 OK\nContent-Type: image/png\n");
  response->was_cookie_in_request = true;
  NotifyLoaderClientOnReceiveResponse(std::move(response));
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  ASSERT_TRUE(client().has_received_response());
  EXPECT_EQ(mojom::FetchResponseType::kOpaque,
            client().response_head()->response_type);
  EXPECT_FALSE(client().response_head()->was_cookie_in_request);
}

TEST_F(CorsURLLoaderTest, WasCookieInRequestCrossOriginCors) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  auto response = mojom::URLResponseHead::New();
  response->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      "HTTP/1.1 200 OK\nContent-Type: image/png\n");
  response->headers->SetHeader("Access-Control-Allow-Origin",
                               "https://example.com");
  response->was_cookie_in_request = true;
  NotifyLoaderClientOnReceiveResponse(std::move(response));
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  ASSERT_TRUE(client().has_received_response());
  EXPECT_EQ(mojom::FetchResponseType::kCors,
            client().response_head()->response_type);
  EXPECT_FALSE(client().response_head()->was_cookie_in_request);
}

TEST_F(CorsURLLoaderTest, WasCookieInRequestSameOriginRedirect) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  const GURL new_url("https://example.com/bar.png");
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kNoCors);
  RunUntilCreateLoaderAndStartCalled();

  auto response = mojom::URLResponseHead::New();
  response->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      "HTTP/1.1 301 Moved Permanently\n");
  response->was_cookie_in_request = true;
  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url),
                                      std::move(response));
  RunUntilRedirectReceived();

  ASSERT_TRUE(client().has_received_redirect());
  EXPECT_EQ(mojom::FetchResponseType::kBasic,
            client().response_head()->response_type);
  EXPECT_TRUE(client().response_head()->was_cookie_in_request);
}

TEST_F(CorsURLLoaderTest, WasCookieInRequestCrossOriginNoCorsRedirect) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");
  const GURL new_url("https://other.example.com/bar.png");
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kNoCors);
  RunUntilCreateLoaderAndStartCalled();

  auto response = mojom::URLResponseHead::New();
  response->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      "HTTP/1.1 301 Moved Permanently\n");
  response->was_cookie_in_request = true;
  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url),
                                      std::move(response));
  RunUntilRedirectReceived();

  ASSERT_TRUE(client().has_received_redirect());
  EXPECT_EQ(mojom::FetchResponseType::kOpaque,
            client().response_head()->response_type);
  EXPECT_FALSE(client().response_head()->was_cookie_in_request);
}

TEST_F(CorsURLLoaderTest, WasCookieInRequestManualRedirect) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  const GURL new_url("https://example.com/bar.png");
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kNavigate,
                       mojom::RedirectMode::kManual,
                       mojom::CredentialsMode::kInclude);
  RunUntilCreateLoaderAndStartCalled();

  auto response = mojom::URLResponseHead::New();
  response->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      "HTTP/1.1 301 Moved Permanently\n");
  response->was_cookie_in_request = true;
  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url),
                                      std::move(response));
  RunUntilRedirectReceived();

  ASSERT_TRUE(client().has_received_redirect());
  EXPECT_EQ(mojom::FetchResponseType::kOpaqueRedirect,
            client().response_head()->response_type);
  EXPECT_FALSE(client().response_head()->was_cookie_in_request);
}

TEST_F(CorsURLLoaderTest,
       CrossOriginRequestFetchRequestWithCorsModeButMismatchedCorsHeader) {
  const GURL origin("https://example.com");
  const GURL url("http://other.example.com/foo.png");
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "http://some-other-domain.com"}});
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_EQ(net::ERR_FAILED, client().completion_status().error_code);
  ASSERT_TRUE(client().completion_status().cors_error_status);
  EXPECT_EQ(mojom::CorsError::kAllowOriginMismatch,
            client().completion_status().cors_error_status->cors_error);
}

TEST_F(CorsURLLoaderTest, CorsEnabledSameCustomSchemeRequest) {
  // Custom scheme should not be permitted by default.
  const GURL origin("my-scheme://foo/index.html");
  const GURL url("my-scheme://bar/baz.png");
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilComplete();

  EXPECT_FALSE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_EQ(net::ERR_FAILED, client().completion_status().error_code);
  ASSERT_TRUE(client().completion_status().cors_error_status);
  EXPECT_EQ(mojom::CorsError::kCorsDisabledScheme,
            client().completion_status().cors_error_status->cors_error);

  // Scheme check can be skipped via the factory params.
  ResetFactoryParams factory_params;
  factory_params.skip_cors_enabled_scheme_check = true;
  ResetFactory(url::Origin::Create(origin), OriginatingProcessId::browser(),
               factory_params);

  // "Access-Control-Allow-Origin: *" accepts the custom scheme.
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveResponse({{"Access-Control-Allow-Origin", "*"}});
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_EQ(net::OK, client().completion_status().error_code);

  // "Access-Control-Allow-Origin: null" accepts the custom scheme as a custom
  // scheme is an opaque origin.
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "null"}});
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, StripUsernameAndPassword) {
  const GURL origin("https://example.com");
  const GURL url("http://foo:bar@other.example.com/foo.png");
  std::string stripped_url = "http://other.example.com/foo.png";
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
  EXPECT_EQ(stripped_url, GetRequestedURL().spec());
}

TEST_F(CorsURLLoaderTest, CorsCheckPassOnRedirect) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");
  const GURL new_url("https://other2.example.com/bar.png");

  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);
  EXPECT_EQ(GetRequest().method, "GET");

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "GET", new_url),
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  RunUntilRedirectReceived();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_completion());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_redirect());
}

TEST_F(CorsURLLoaderTest, CorsCheckFailOnRedirect) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");
  const GURL new_url("https://other2.example.com/bar.png");

  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);
  EXPECT_EQ(GetRequest().method, "GET");

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url));
  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  ASSERT_TRUE(client().has_received_completion());
  EXPECT_EQ(client().completion_status().error_code, net::ERR_FAILED);
  ASSERT_TRUE(client().completion_status().cors_error_status);
  EXPECT_EQ(client().completion_status().cors_error_status->cors_error,
            mojom::CorsError::kMissingAllowOriginHeader);
}

TEST_F(CorsURLLoaderTest, NetworkLoaderErrorDuringRedirect) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");
  const GURL new_url("https://other2.example.com/bar.png");

  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);
  EXPECT_EQ(GetRequest().method, "GET");

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "GET", new_url),
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  RunUntilRedirectReceived();

  // Underlying network::URLLoader may call OnComplete with an error at anytime.
  NotifyLoaderClientOnComplete(net::ERR_FAILED);
  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_redirect());
}

TEST_F(CorsURLLoaderTest, SameOriginToSameOriginRedirect) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  const GURL new_url("https://example.com/bar.png");

  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);
  EXPECT_EQ(GetRequest().method, "GET");

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url));
  RunUntilRedirectReceived();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_completion());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_redirect());

  ClearHasReceivedRedirect();
  FollowRedirect();

  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  // original_loader->FollowRedirect() is called, so no new loader is created.
  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);

  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

TEST_P(ParameterizedCorsURLLoaderTest, SameOriginToCrossOriginRedirect) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  const GURL new_url("https://other.example.com/bar.png");

  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);
  EXPECT_EQ(GetRequest().method, "GET");

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url));
  RunUntilRedirectReceived();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_completion());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_redirect());

  ClearHasReceivedRedirect();
  FollowRedirect();

  if (IsAvoidCorsURLLoaderRestartOnRedirectEnabled()) {
    EXPECT_EQ(1, num_created_loaders());
  } else {
    RunUntilCreateLoaderAndStartCalled();
    EXPECT_EQ(2, num_created_loaders());
    EXPECT_EQ(GetRequest().url, new_url);
  }

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);

  if (IsAvoidCorsURLLoaderRestartOnRedirectEnabled()) {
    ASSERT_TRUE(first_loader());
    EXPECT_TRUE(first_loader()->follow_redirect_called());
    EXPECT_EQ(
        "https://example.com",
        first_loader()->last_headers_update_params().modified_headers.GetHeader(
            net::HttpRequestHeaders::kOrigin));
  }
}

// A User-Agent that `content_user_agent` supplied and that a redirect removes
// stays removed when following the redirect restarts the request: the
// restarted request no longer has `content_user_agent`, which the network
// service would otherwise send again.
TEST_P(ParameterizedCorsURLLoaderUserAgentTest,
       SameOriginToCrossOriginRedirectRemoveUserAgent) {
  const GURL new_url("https://other.example.com/bar.png");
  CreateLoaderAndStart(CreateContentUserAgentRequest());
  RunUntilCreateLoaderAndStartCalled();
  EXPECT_EQ("ContentAgent/1.0", GetRequest().content_user_agent);

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.removed_headers = {"user-agent"};
  FollowRedirect(std::move(headers_update_params));

  if (IsAvoidCorsURLLoaderRestartOnRedirectEnabled()) {
    // The network loader handles the removal; see `URLLoaderTest`.
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return current_loader()->follow_redirect_called(); }));
    EXPECT_EQ(1, num_created_loaders());
    EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
                ElementsAre("user-agent"));
  } else {
    RunUntilCreateLoaderAndStartCalled();
    EXPECT_EQ(2, num_created_loaders());
    EXPECT_EQ(new_url, GetRequest().url);
    EXPECT_EQ(std::nullopt, GetRequest().content_user_agent);
  }

  CompleteWithCorsResponse();
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

// Removing an explicit User-Agent on a redirect removes the effective
// User-Agent: `content_user_agent`, which it was overriding, does not take its
// place on the restarted request.
TEST_P(ParameterizedCorsURLLoaderUserAgentTest,
       SameOriginToCrossOriginRedirectRemoveAuthorUserAgent) {
  const GURL new_url("https://other.example.com/bar.png");
  ResourceRequest request = CreateContentUserAgentRequest();
  request.headers.SetHeader(net::HttpRequestHeaders::kUserAgent,
                            "AuthorAgent/1.0");
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.removed_headers = {"user-agent"};
  FollowRedirect(std::move(headers_update_params));

  if (IsAvoidCorsURLLoaderRestartOnRedirectEnabled()) {
    // The network loader handles the removal; see `URLLoaderTest`.
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return current_loader()->follow_redirect_called(); }));
    EXPECT_EQ(1, num_created_loaders());
  } else {
    RunUntilCreateLoaderAndStartCalled();
    EXPECT_EQ(2, num_created_loaders());
    EXPECT_EQ(new_url, GetRequest().url);
    EXPECT_EQ(std::nullopt, GetRequest().headers.GetHeader(
                                net::HttpRequestHeaders::kUserAgent));
    EXPECT_EQ(std::nullopt, GetRequest().content_user_agent);
  }

  CompleteWithCorsResponse();
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

// A User-Agent removed on a redirect that the network loader follows stays
// removed on a later redirect that needs a CORS preflight, regardless of
// whether `features::kAvoidCorsURLLoaderRestartOnRedirect` is enabled: the
// preflight does not send `content_user_agent`.
TEST_P(ParameterizedCorsURLLoaderUserAgentTest,
       RemoveUserAgentThenPreflightOnLaterRedirect) {
  const struct {
    const char* name;
    std::optional<std::string> explicit_user_agent;
  } kCases[] = {
      {"ContentUserAgent", std::nullopt},
      {"ExplicitUserAgent", "AuthorAgent/1.0"},
  };
  const GURL same_origin_url("https://example.com/bar.png");
  const GURL cross_origin_url("https://other.example.com/baz.png");
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.name);
    ResetFactory(url::Origin::Create(GURL("https://example.com")),
                 kRendererProcessId);
    ResourceRequest request = CreateContentUserAgentRequest();
    // Not CORS-safelisted, so a cross-origin request needs a preflight.
    request.headers.SetHeader("X-Custom-Header", "1");
    if (test_case.explicit_user_agent) {
      request.headers.SetHeader(net::HttpRequestHeaders::kUserAgent,
                                *test_case.explicit_user_agent);
    }
    CreateLoaderAndStart(request);
    RunUntilCreateLoaderAndStartCalled();
    EXPECT_EQ("GET", GetRequest().method);

    // A same-origin redirect is followed without a restart or a preflight.
    NotifyLoaderClientOnReceiveRedirect(
        CreateRedirectInfo(301, "GET", same_origin_url));
    RunUntilRedirectReceived();
    ClearHasReceivedRedirect();
    network::HttpRequestHeadersUpdateParams headers_update_params;
    headers_update_params.removed_headers = {"user-agent"};
    FollowRedirect(std::move(headers_update_params));
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return current_loader()->follow_redirect_called(); }));
    EXPECT_EQ(1, num_created_loaders());

    NotifyLoaderClientOnReceiveRedirect(
        CreateRedirectInfo(301, "GET", cross_origin_url));
    RunUntilRedirectReceived();
    ClearHasReceivedRedirect();
    FollowRedirect();
    RunUntilCreateLoaderAndStartCalled();

    EXPECT_EQ(2, num_created_loaders());
    EXPECT_EQ("OPTIONS", GetRequest().method);
    EXPECT_EQ(cross_origin_url, GetRequest().url);
    EXPECT_EQ(std::nullopt, GetRequest().headers.GetHeader(
                                net::HttpRequestHeaders::kUserAgent));

    // Fail the preflight to end the load.
    NotifyLoaderClientOnComplete(net::ERR_FAILED);
    RunUntilComplete();
    EXPECT_NE(net::OK, client().completion_status().error_code);
  }
}

// A User-Agent that a redirect both removes and sets is sent with the new
// value, and `content_user_agent` is kept so that a later preflight still uses
// the browser-supplied User-Agent.
TEST_P(ParameterizedCorsURLLoaderUserAgentTest,
       RemoveAndModifyUserAgentOnRedirect) {
  const GURL new_url("https://other.example.com/bar.png");
  CreateLoaderAndStart(CreateContentUserAgentRequest());
  RunUntilCreateLoaderAndStartCalled();
  EXPECT_EQ("ContentAgent/1.0", GetRequest().content_user_agent);

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.removed_headers = {"user-agent"};
  headers_update_params.modified_headers.SetHeader(
      net::HttpRequestHeaders::kUserAgent, "ModifiedAgent/1.0");
  FollowRedirect(std::move(headers_update_params));

  if (IsAvoidCorsURLLoaderRestartOnRedirectEnabled()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return current_loader()->follow_redirect_called(); }));
    EXPECT_EQ(1, num_created_loaders());
    EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
                ElementsAre("user-agent"));
    EXPECT_EQ(
        "ModifiedAgent/1.0",
        current_loader()
            ->last_headers_update_params()
            .modified_headers.GetHeader(net::HttpRequestHeaders::kUserAgent));
  } else {
    RunUntilCreateLoaderAndStartCalled();
    EXPECT_EQ(2, num_created_loaders());
    EXPECT_EQ(new_url, GetRequest().url);
    EXPECT_EQ("ModifiedAgent/1.0", GetRequest().headers.GetHeader(
                                       net::HttpRequestHeaders::kUserAgent));
    // Kept, so that a later preflight does not lose the browser-supplied
    // User-Agent.
    EXPECT_EQ("ContentAgent/1.0", GetRequest().content_user_agent);
  }

  // A later cross-origin redirect that adds a header which is not
  // CORS-safelisted needs a preflight, which keeps using the browser-supplied
  // User-Agent.
  const GURL cross_origin_url("https://other.example.com/baz.png");
  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "GET", cross_origin_url),
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  network::HttpRequestHeadersUpdateParams preflight_params;
  preflight_params.modified_headers.SetHeader("Content-Type",
                                              "application/json");
  FollowRedirect(std::move(preflight_params));
  RunUntilCreateLoaderAndStartCalled();
  EXPECT_EQ("OPTIONS", GetRequest().method);
  EXPECT_EQ(cross_origin_url, GetRequest().url);
  EXPECT_EQ("ContentAgent/1.0", GetRequest().headers.GetHeader(
                                    net::HttpRequestHeaders::kUserAgent));

  // Fail the preflight to end the load.
  NotifyLoaderClientOnComplete(net::ERR_FAILED);
  RunUntilComplete();
  EXPECT_NE(net::OK, client().completion_status().error_code);
}

// A User-Agent removed on the first redirect to a cross-origin URL is not sent
// on the preflight that the same FollowRedirect starts.
TEST_P(ParameterizedCorsURLLoaderUserAgentTest,
       FirstRedirectToCrossOriginRemoveUserAgent) {
  const GURL cross_origin_url("https://other.example.com/bar.png");
  ResourceRequest request = CreateContentUserAgentRequest();
  // Not CORS-safelisted, so the cross-origin redirect needs a preflight.
  request.headers.SetHeader("X-Custom-Header", "1");
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "GET", cross_origin_url),
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.removed_headers = {"user-agent"};
  FollowRedirect(std::move(headers_update_params));

  RunUntilCreateLoaderAndStartCalled();
  EXPECT_EQ(2, num_created_loaders());
  EXPECT_EQ("OPTIONS", GetRequest().method);
  EXPECT_EQ(cross_origin_url, GetRequest().url);
  EXPECT_EQ(std::nullopt, GetRequest().headers.GetHeader(
                              net::HttpRequestHeaders::kUserAgent));

  // Fail the preflight to end the load.
  NotifyLoaderClientOnComplete(net::ERR_FAILED);
  RunUntilComplete();
  EXPECT_NE(net::OK, client().completion_status().error_code);
}

// A User-Agent set in `modified_headers` without a removal becomes the
// explicit User-Agent, and `content_user_agent` is kept.
TEST_P(ParameterizedCorsURLLoaderUserAgentTest, ModifyUserAgentWithoutRemoval) {
  const GURL new_url("https://other.example.com/bar.png");
  CreateLoaderAndStart(CreateContentUserAgentRequest());
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.modified_headers.SetHeader(
      net::HttpRequestHeaders::kUserAgent, "ModifiedAgent/1.0");
  FollowRedirect(std::move(headers_update_params));

  if (IsAvoidCorsURLLoaderRestartOnRedirectEnabled()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return current_loader()->follow_redirect_called(); }));
    EXPECT_EQ(1, num_created_loaders());
    EXPECT_EQ(
        "ModifiedAgent/1.0",
        current_loader()
            ->last_headers_update_params()
            .modified_headers.GetHeader(net::HttpRequestHeaders::kUserAgent));
  } else {
    RunUntilCreateLoaderAndStartCalled();
    EXPECT_EQ(2, num_created_loaders());
    EXPECT_EQ("ModifiedAgent/1.0", GetRequest().headers.GetHeader(
                                       net::HttpRequestHeaders::kUserAgent));
    // Kept: the removal path is what clears it.
    EXPECT_EQ("ContentAgent/1.0", GetRequest().content_user_agent);
  }

  CompleteWithCorsResponse();
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

// An empty `content_user_agent` is removed like any other value.
TEST_P(ParameterizedCorsURLLoaderUserAgentTest, RemoveEmptyContentUserAgent) {
  const GURL new_url("https://other.example.com/bar.png");
  ResourceRequest request = CreateContentUserAgentRequest();
  request.content_user_agent = "";
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.removed_headers = {"user-agent"};
  FollowRedirect(std::move(headers_update_params));

  if (IsAvoidCorsURLLoaderRestartOnRedirectEnabled()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return current_loader()->follow_redirect_called(); }));
    EXPECT_EQ(1, num_created_loaders());
  } else {
    RunUntilCreateLoaderAndStartCalled();
    EXPECT_EQ(2, num_created_loaders());
    EXPECT_EQ(std::nullopt, GetRequest().content_user_agent);
  }

  CompleteWithCorsResponse();
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, CrossOriginToCrossOriginRedirect) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");
  const GURL new_url("https://other.example.com/bar.png");

  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);
  EXPECT_EQ(GetRequest().method, "GET");

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "GET", new_url),
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  RunUntilRedirectReceived();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_completion());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_redirect());

  ClearHasReceivedRedirect();
  FollowRedirect();

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://example.com"}});

  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  // original_loader->FollowRedirect() is called, so no new loader is created.
  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);

  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, CrossOriginToOriginalOriginRedirect) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");
  const GURL new_url("https://example.com/bar.png");

  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);
  EXPECT_EQ(GetRequest().method, "GET");

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "GET", new_url),
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  RunUntilRedirectReceived();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_completion());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_redirect());

  ClearHasReceivedRedirect();
  FollowRedirect();

  NotifyLoaderClientOnReceiveResponse();

  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  // original_loader->FollowRedirect() is called, so no new loader is created.
  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);

  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  ASSERT_TRUE(client().has_received_completion());
  // We got redirected back to the original origin, but we need an
  // access-control-allow-origin header, and we don't have it in this test case.
  EXPECT_EQ(net::ERR_FAILED, client().completion_status().error_code);
  ASSERT_TRUE(client().completion_status().cors_error_status);
  EXPECT_EQ(client().completion_status().cors_error_status->cors_error,
            mojom::CorsError::kMissingAllowOriginHeader);
}

TEST_F(CorsURLLoaderTest, CrossOriginToAnotherCrossOriginRedirect) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");
  const GURL new_url("https://other2.example.com/bar.png");

  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);
  EXPECT_EQ(GetRequest().method, "GET");

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "GET", new_url),
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  RunUntilRedirectReceived();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_completion());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_redirect());

  ClearHasReceivedRedirect();
  FollowRedirect();

  // The request is tained, so the origin is "null".
  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "null"}});
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  // original_loader->FollowRedirect() is called, so no new loader is created.
  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);
  EXPECT_EQ(GetRequest().method, "GET");

  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

TEST_P(ParameterizedCorsURLLoaderTest,
       CrossOriginToAnotherCrossOriginRedirectWithPreflight) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");
  const GURL new_url("https://other2.example.com/bar.png");

  ResourceRequest original_request;
  original_request.mode = mojom::RequestMode::kCors;
  original_request.credentials_mode = mojom::CredentialsMode::kOmit;
  original_request.method = "PATCH";
  original_request.url = url;
  original_request.request_initiator = url::Origin::Create(origin);
  CreateLoaderAndStart(original_request);
  RunUntilCreateLoaderAndStartCalled();

  // preflight request
  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);
  EXPECT_EQ(GetRequest().method, "OPTIONS");

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://example.com"},
       {"Access-Control-Allow-Methods", "PATCH"}});
  RunUntilCreateLoaderAndStartCalled();

  // the actual request
  EXPECT_EQ(2, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);
  EXPECT_EQ(GetRequest().method, "PATCH");

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "PATCH", new_url),
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  RunUntilRedirectReceived();
  EXPECT_TRUE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_completion());
  EXPECT_FALSE(client().has_received_response());

  ClearHasReceivedRedirect();
  FollowRedirect();
  RunUntilCreateLoaderAndStartCalled();

  // the second preflight request
  EXPECT_EQ(3, num_created_loaders());
  EXPECT_EQ(GetRequest().url, new_url);
  EXPECT_EQ(GetRequest().method, "OPTIONS");
  ASSERT_TRUE(GetRequest().request_initiator);
  EXPECT_EQ(GetRequest().request_initiator->Serialize(), "https://example.com");

  // The request is tainted, so the origin is "null".
  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "null"},
       {"Access-Control-Allow-Methods", "PATCH"}});
  NotifyLoaderClientOnComplete(net::OK);

  if (IsAvoidCorsURLLoaderRestartOnRedirectEnabled()) {
    // When the second preflight completes, network_loader_->FollowRedirect() is
    // called on the existing loader, so no fourth loader is created.
    EXPECT_EQ(3, num_created_loaders());
  } else {
    RunUntilCreateLoaderAndStartCalled();
    // the second actual request is created when the feature is disabled.
    EXPECT_EQ(4, num_created_loaders());
    EXPECT_EQ(GetRequest().url, new_url);
    EXPECT_EQ(GetRequest().method, "PATCH");
    ASSERT_TRUE(GetRequest().request_initiator);
    EXPECT_EQ(GetRequest().request_initiator->Serialize(),
              "https://example.com");
  }

  // Notify response on the actual request and complete.
  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "null"}});
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  ASSERT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, CrossOriginPreflightReceiveRedirect) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");
  const GURL new_url("https://other2.example.com/bar.png");

  ResourceRequest original_request;
  original_request.mode = mojom::RequestMode::kCors;
  original_request.credentials_mode = mojom::CredentialsMode::kOmit;
  original_request.method = "GET";
  original_request.headers.SetHeader("Content-type", "application/json");
  original_request.url = url;
  original_request.request_initiator = url::Origin::Create(origin);
  CreateLoaderAndStart(original_request);
  RunUntilCreateLoaderAndStartCalled();

  // preflight request
  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);
  EXPECT_EQ(GetRequest().method, "OPTIONS");

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "OPTIONS", new_url),
      {{"Access-Control-Allow-Origin", "https://example.com"},
       {"Access-Control-Allow-Headers", "Content-type"}});

  RunUntilComplete();
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_EQ(net::ERR_FAILED, client().completion_status().error_code);

  std::vector<net::NetLogEntry> entries = GetEntries();
  std::vector<net::NetLogEventType> types = GetTypesOfNetLogEntries(entries);
  EXPECT_THAT(types,
              Contains(net::NetLogEventType::CORS_PREFLIGHT_RESULT).Times(0));
  ASSERT_THAT(types,
              Contains(net::NetLogEventType::CORS_PREFLIGHT_ERROR).Times(1));

  const net::NetLogEntry* entry =
      FindEntryByType(entries, net::NetLogEventType::CORS_PREFLIGHT_ERROR);
  EXPECT_THAT(entry->params.FindString("error"), Pointee(Eq("ERR_FAILED")));
  EXPECT_THAT(entry->params.FindInt("cors-error"),
              Optional(Eq(static_cast<int>(
                  mojom::CorsError::kPreflightDisallowedRedirect))));
  EXPECT_THAT(entry->params.FindString("failed-parameter"), IsNull());
}

TEST_P(ParameterizedCorsURLLoaderTest, RedirectInfoShouldBeUsed) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  const GURL new_url("https://other.example.com/foo.png");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = "POST";
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.referrer = url;
  request.referrer_policy =
      net::ReferrerPolicy::ORIGIN_ONLY_ON_TRANSITION_CROSS_ORIGIN;
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(url, GetRequest().url);
  EXPECT_EQ("POST", GetRequest().method);
  EXPECT_EQ(url, GetRequest().referrer);
  EXPECT_EQ(net::ReferrerPolicy::ORIGIN_ONLY_ON_TRANSITION_CROSS_ORIGIN,
            GetRequest().referrer_policy);

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(
      303, "GET", new_url, "https://other.example.com",
      net::ReferrerPolicy::ORIGIN_ONLY_ON_TRANSITION_CROSS_ORIGIN));
  RunUntilRedirectReceived();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_completion());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_redirect());

  ClearHasReceivedRedirect();
  FollowRedirect();

  if (IsAvoidCorsURLLoaderRestartOnRedirectEnabled()) {
    EXPECT_EQ(1, num_created_loaders());
  } else {
    RunUntilCreateLoaderAndStartCalled();
    EXPECT_EQ(2, num_created_loaders());
    EXPECT_EQ(new_url, GetRequest().url);
    EXPECT_EQ("GET", GetRequest().method);
    EXPECT_EQ(GURL("https://other.example.com"), GetRequest().referrer);
    EXPECT_EQ(net::ReferrerPolicy::ORIGIN_ONLY_ON_TRANSITION_CROSS_ORIGIN,
              GetRequest().referrer_policy);
  }

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

// Makes sure that if an intercepted redirect updates the IsolationInfo and the
// SiteForCookies values, the CorsURLLoader respects those changes. The former
// only happens for frames, and the latter for subframes, but should make
// assumptions about whether these need to be updated in CorsURLLoader.
TEST_P(ParameterizedCorsURLLoaderTest,
       InterceptedRedirectChangesIsolationInfoAndSiteForCookies) {
  const GURL url("https://example.com/foo.png");
  const url::Origin url_origin = url::Origin::Create(url);
  const net::SiteForCookies url_site_for_cookies =
      net::SiteForCookies::FromOrigin(url_origin);

  const GURL new_url("https://other.example.com/foo.png");
  const url::Origin new_url_origin = url::Origin::Create(new_url);
  const net::SiteForCookies new_url_site_for_cookies =
      net::SiteForCookies::FromOrigin(new_url_origin);

  ResetFactoryParams factory_params;
  factory_params.is_trusted = true;
  ResetFactory(url_origin, kRendererProcessId, factory_params);

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.url = url;
  request.request_initiator = url_origin;
  request.site_for_cookies = url_site_for_cookies;
  request.update_first_party_url_on_redirect = true;
  request.trusted_params = ResourceRequest::TrustedParams();
  request.trusted_params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kMainFrame,
      url_origin /* top_frame_origin */, url_origin /* frame_origin */,
      url_site_for_cookies);
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(url, GetRequest().url);

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(
      303, "GET", new_url, "" /* referrer */, net::ReferrerPolicy::NO_REFERRER,
      new_url_site_for_cookies));
  RunUntilRedirectReceived();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_completion());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_redirect());

  ClearHasReceivedRedirect();
  FollowRedirect();

  if (IsAvoidCorsURLLoaderRestartOnRedirectEnabled()) {
    EXPECT_EQ(1, num_created_loaders());
  } else {
    RunUntilCreateLoaderAndStartCalled();
    EXPECT_EQ(2, num_created_loaders());
    EXPECT_EQ(new_url, GetRequest().url);
    EXPECT_EQ("GET", GetRequest().method);
    EXPECT_TRUE(
        GetRequest().site_for_cookies.IsEquivalent(new_url_site_for_cookies));
    EXPECT_TRUE(GetRequest().trusted_params->isolation_info.IsEqualForTesting(
        net::IsolationInfo::Create(net::IsolationInfo::RequestType::kMainFrame,
                                   new_url_origin /* top_frame_origin */,
                                   new_url_origin /* frame_origin */,
                                   new_url_site_for_cookies)));
  }

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, TooManyRedirects) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");

  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();
  for (int i = 0; i < 20; ++i) {
    EXPECT_EQ(1, num_created_loaders());

    GURL new_url(base::StringPrintf("https://example.com/foo.png?%d", i));
    NotifyLoaderClientOnReceiveRedirect(
        CreateRedirectInfo(301, "GET", new_url));

    RunUntilRedirectReceived();
    ASSERT_TRUE(client().has_received_redirect());
    ASSERT_FALSE(client().has_received_response());
    ASSERT_FALSE(client().has_received_completion());

    ClearHasReceivedRedirect();
    FollowRedirect();
  }

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "GET", GURL("https://example.com/bar.png")));
  RunUntilComplete();
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  ASSERT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_TOO_MANY_REDIRECTS,
            client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, FollowErrorRedirect) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  const GURL new_url("https://example.com/bar.png");

  ResourceRequest original_request;
  original_request.mode = mojom::RequestMode::kCors;
  original_request.credentials_mode = mojom::CredentialsMode::kOmit;
  original_request.redirect_mode = mojom::RedirectMode::kError;
  original_request.method = "GET";
  original_request.url = url;
  original_request.request_initiator = url::Origin::Create(origin);
  CreateLoaderAndStart(original_request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url));
  RunUntilRedirectReceived();
  EXPECT_TRUE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_FALSE(client().has_received_completion());

  ClearHasReceivedRedirect();
  FollowRedirect();
  RunUntilComplete();

  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  ASSERT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_FAILED, client().completion_status().error_code);
}

TEST_P(ParameterizedCorsURLLoaderTest,
       CorsExemptHeaderRemovalOnCrossOriginRedirects) {
  ResourceRequest request;
  request.url = GURL("https://example.com/foo.png");
  request.request_initiator = url::Origin::Create(GURL("https://example.com"));
  request.mode = mojom::RequestMode::kCors;
  request.cors_exempt_headers.SetHeader(kTestCorsExemptHeader, "test-value");
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();
  EXPECT_EQ(1, num_created_loaders());

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(
      301, "GET", GURL("https://other.example.com/bar.png")));
  RunUntilRedirectReceived();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  ASSERT_TRUE(client().has_received_redirect());
  ASSERT_FALSE(client().has_received_response());
  ASSERT_FALSE(client().has_received_completion());
  EXPECT_TRUE(
      GetRequest().cors_exempt_headers.HasHeader(kTestCorsExemptHeader));

  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.removed_headers.push_back(kTestCorsExemptHeader);
  FollowRedirect(std::move(headers_update_params));

  if (IsAvoidCorsURLLoaderRestartOnRedirectEnabled()) {
    EXPECT_EQ(1, num_created_loaders());
  } else {
    RunUntilCreateLoaderAndStartCalled();
    EXPECT_EQ(2, num_created_loaders());
    EXPECT_FALSE(
        GetRequest().cors_exempt_headers.HasHeader(kTestCorsExemptHeader));
  }
}

TEST_F(CorsURLLoaderTest, CorsExemptHeaderModificationOnRedirects) {
  ResourceRequest request;
  request.url = GURL("https://example.com/foo.png");
  request.request_initiator = url::Origin::Create(request.url);
  request.cors_exempt_headers.SetHeader(kTestCorsExemptHeader, "test-value");
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();
  EXPECT_EQ(1, num_created_loaders());

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "GET", GURL("https://example.com/bar.png")));
  RunUntilRedirectReceived();

  ASSERT_TRUE(IsNetworkLoaderStarted());
  EXPECT_TRUE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_FALSE(client().has_received_completion());
  EXPECT_TRUE(
      GetRequest().cors_exempt_headers.HasHeader(kTestCorsExemptHeader));

  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.modified_headers.SetHeader(kTestCorsExemptHeader,
                                                   "test-modified");
  FollowRedirect(std::move(headers_update_params));
  RunUntilComplete();

  ASSERT_EQ(1, num_created_loaders());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  ASSERT_TRUE(
      GetRequest().cors_exempt_headers.HasHeader(kTestCorsExemptHeader));
}

// Tests if OriginAccessList is actually used to decide the cors flag.
// Details for the OriginAccessList behaviors are verified in
// OriginAccessListTest, but this test intends to verify if CorsURlLoader calls
// the list properly.
TEST_F(CorsURLLoaderTest, OriginAccessList_Allowed) {
  const GURL origin("https://example.com");
  const GURL url("http://other.example.com/foo.png");

  // Adds an entry to allow the cross origin request beyond the CORS
  // rules.
  AddAllowListEntryForOrigin(url::Origin::Create(origin), url.GetScheme(),
                             url.GetHost(),
                             mojom::CorsDomainMatchMode::kDisallowSubdomains);

  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_EQ(network::mojom::FetchResponseType::kBasic,
            client().response_head()->response_type);
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

// Tests if CorsURLLoader takes into account
// ResourceRequest::isolated_world_origin when consulting OriginAccessList.
TEST_F(CorsURLLoaderTest, OriginAccessList_IsolatedWorldOrigin) {
  const url::Origin main_world_origin =
      url::Origin::Create(GURL("http://main-world.example.com"));
  const url::Origin isolated_world_origin =
      url::Origin::Create(GURL("http://isolated-world.example.com"));
  const GURL url("http://other.example.com/foo.png");

  ResetFactoryParams factory_params;
  factory_params.ignore_isolated_world_origin = false;
  factory_params.isolated_world_origin_lock = isolated_world_origin;
  ResetFactory(main_world_origin, kRendererProcessId, factory_params);

  AddAllowListEntryForOrigin(isolated_world_origin, url.GetScheme(),
                             url.GetHost(),
                             mojom::CorsDomainMatchMode::kDisallowSubdomains);

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = net::HttpRequestHeaders::kGetMethod;
  request.url = url;
  request.request_initiator = main_world_origin;
  request.isolated_world_origin = isolated_world_origin;
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  ASSERT_TRUE(client().has_received_response());
  EXPECT_EQ(network::mojom::FetchResponseType::kBasic,
            client().response_head()->response_type);
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

// Tests if CorsURLLoader takes into account
// ResourceRequest::isolated_world_origin when consulting OriginAccessList
// after redirects.
TEST_F(CorsURLLoaderTest, OriginAccessList_IsolatedWorldOrigin_Redirect) {
  const url::Origin main_world_origin =
      url::Origin::Create(GURL("http://main-world.example.com"));
  const url::Origin isolated_world_origin =
      url::Origin::Create(GURL("http://isolated-world.example.com"));
  const GURL url("http://other.example.com/foo.png");
  // `new_url` is same-origin as `url` to avoid tainting the response
  // in CorsURLLoader::OnReceiveRedirect.
  const GURL new_url("http://other.example.com/bar.png");

  ResetFactoryParams factory_params;
  factory_params.ignore_isolated_world_origin = false;
  factory_params.isolated_world_origin_lock = isolated_world_origin;
  ResetFactory(main_world_origin, kRendererProcessId, factory_params);

  AddAllowListEntryForOrigin(isolated_world_origin, url.GetScheme(),
                             url.GetHost(),
                             mojom::CorsDomainMatchMode::kDisallowSubdomains);
  AddAllowListEntryForOrigin(isolated_world_origin, new_url.GetScheme(),
                             new_url.GetHost(),
                             mojom::CorsDomainMatchMode::kDisallowSubdomains);

  ResourceRequest request;
  // Using no-cors to force opaque response (unless the allowlist entry added
  // above is taken into account).
  request.mode = mojom::RequestMode::kNoCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = net::HttpRequestHeaders::kGetMethod;
  request.url = url;
  request.request_initiator = main_world_origin;
  request.isolated_world_origin = isolated_world_origin;
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url));
  RunUntilRedirectReceived();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_completion());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_redirect());

  FollowRedirect();
  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_TRUE(client().has_received_redirect());
  ASSERT_TRUE(client().has_received_response());
  EXPECT_EQ(network::mojom::FetchResponseType::kBasic,
            client().response_head()->response_type);
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

// Tests if CorsURLLoader takes ignores ResourceRequest::isolated_world_origin
// when URLLoaderFactoryParams::ignore_isolated_world_origin is set to true.
TEST_F(CorsURLLoaderTest, OriginAccessList_IsolatedWorldOriginIgnored) {
  const url::Origin main_world_origin =
      url::Origin::Create(GURL("http://main-world.example.com"));
  const url::Origin isolated_world_origin =
      url::Origin::Create(GURL("http://isolated-world.example.com"));
  const GURL url("http://other.example.com/foo.png");

  ResetFactory(main_world_origin, kRendererProcessId);

  AddAllowListEntryForOrigin(isolated_world_origin, url.GetScheme(),
                             url.GetHost(),
                             mojom::CorsDomainMatchMode::kDisallowSubdomains);

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = net::HttpRequestHeaders::kGetMethod;
  request.url = url;
  request.request_initiator = main_world_origin;
  request.isolated_world_origin = isolated_world_origin;
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_FAILED, client().completion_status().error_code);
}

// Check if higher-priority block list wins.
TEST_F(CorsURLLoaderTest, OriginAccessList_Blocked) {
  const GURL origin("https://example.com");
  const GURL url("http://other.example.com/foo.png");

  AddAllowListEntryForOrigin(url::Origin::Create(origin), url.GetScheme(),
                             url.GetHost(),
                             mojom::CorsDomainMatchMode::kDisallowSubdomains);
  AddBlockListEntryForOrigin(url::Origin::Create(origin), url.GetScheme(),
                             url.GetHost(),
                             mojom::CorsDomainMatchMode::kDisallowSubdomains);

  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveResponse();

  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_FAILED, client().completion_status().error_code);
}

// Tests if OriginAccessList is actually used to decide response tainting.
TEST_F(CorsURLLoaderTest, OriginAccessList_NoCors) {
  const GURL origin("https://example.com");
  const GURL url("http://other.example.com/foo.png");

  // Adds an entry to allow the cross origin request without using
  // CORS.
  AddAllowListEntryForOrigin(url::Origin::Create(origin), url.GetScheme(),
                             url.GetHost(),
                             mojom::CorsDomainMatchMode::kDisallowSubdomains);

  CreateLoaderAndStart(origin, url, mojom::RequestMode::kNoCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_EQ(network::mojom::FetchResponseType::kBasic,
            client().response_head()->response_type);
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, OriginAccessList_POST) {
  const GURL origin("https://example.com");
  const GURL url("http://other.example.com/foo.png");

  // Adds an entry to allow the cross origin request beyond the CORS
  // rules.
  AddAllowListEntryForOrigin(url::Origin::Create(origin), url.GetScheme(),
                             url.GetHost(),
                             mojom::CorsDomainMatchMode::kDisallowSubdomains);

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = "POST";
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);

  // preflight request
  ASSERT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);
  EXPECT_EQ(GetRequest().method, "POST");
  EXPECT_EQ(GetRequest().headers.GetHeader("origin"),
            url::Origin::Create(origin).Serialize());
}

TEST_F(CorsURLLoaderTest, 304ForSimpleRevalidation) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = "GET";
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.revalidation_etag = "y";
  request.revalidation_last_modified = "x";
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_EQ(GetRequest().headers.GetHeader("If-None-Match"), "y");
  EXPECT_EQ(GetRequest().headers.GetHeader("If-Modified-Since"), "x");

  // No preflight, no CORS response headers.
  NotifyLoaderClientOnReceiveResponse(304, {});
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, 304ForSimpleRevalidationWithLastModifiedOnly) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = "GET";
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.revalidation_last_modified = "Wed, 21 Oct 2015 07:28:00 GMT";
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(GetRequest().headers.HasHeader("If-None-Match"));
  EXPECT_EQ(GetRequest().headers.GetHeader("If-Modified-Since"),
            "Wed, 21 Oct 2015 07:28:00 GMT");

  // No preflight, no CORS response headers.
  NotifyLoaderClientOnReceiveResponse(304, {});
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, 304ForSimpleGet) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");
  const GURL new_url("https://other2.example.com/bar.png");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = "GET";
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  // No preflight, no CORS response headers.
  NotifyLoaderClientOnReceiveResponse(304, {});
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_FAILED, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, 200ForSimpleRevalidation) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = "GET";
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.revalidation_etag = "y";
  request.revalidation_last_modified = "x";
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  // No preflight, no CORS response headers.
  NotifyLoaderClientOnReceiveResponse(200, {});
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_FAILED, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, RevalidationAndPreflight) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");

  ResourceRequest original_request;
  original_request.mode = mojom::RequestMode::kCors;
  original_request.credentials_mode = mojom::CredentialsMode::kOmit;
  original_request.method = "GET";
  original_request.url = url;
  original_request.request_initiator = url::Origin::Create(origin);
  original_request.revalidation_etag = "y";
  original_request.revalidation_last_modified = "x";
  original_request.headers.SetHeader("foo", "bar");
  CreateLoaderAndStart(original_request);
  RunUntilCreateLoaderAndStartCalled();

  // preflight request
  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);
  EXPECT_EQ(GetRequest().method, "OPTIONS");
  EXPECT_EQ(GetRequest().headers.GetHeader("access-control-request-headers"),
            "foo");

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://example.com"},
       {"Access-Control-Allow-Headers", "foo"}});
  RunUntilCreateLoaderAndStartCalled();

  // the actual request
  EXPECT_EQ(2, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);
  EXPECT_EQ(GetRequest().method, "GET");
  EXPECT_EQ(GetRequest().headers.GetHeader("If-Modified-Since"), "x");
  EXPECT_EQ(GetRequest().headers.GetHeader("If-None-Match"), "y");
  EXPECT_EQ(GetRequest().headers.GetHeader("foo"), "bar");

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_TRUE(client().has_received_response());
  ASSERT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

// Keep this in sync with the CalculateResponseTainting test in
// Blink's cors_test.cc.
TEST(CorsURLLoaderTaintingTest, CalculateResponseTainting) {
  using mojom::FetchResponseType;
  using mojom::RequestMode;

  const GURL same_origin_url("https://example.com/");
  const GURL cross_origin_url("https://example2.com/");
  const url::Origin origin = url::Origin::Create(GURL("https://example.com"));
  const std::optional<url::Origin> no_origin;

  OriginAccessList origin_access_list;

  // CORS flag is false, same-origin request
  EXPECT_EQ(FetchResponseType::kBasic,
            CorsURLLoader::CalculateResponseTaintingForTesting(
                same_origin_url, RequestMode::kSameOrigin, origin, std::nullopt,
                false, false, origin_access_list));
  EXPECT_EQ(FetchResponseType::kBasic,
            CorsURLLoader::CalculateResponseTaintingForTesting(
                same_origin_url, RequestMode::kNoCors, origin, std::nullopt,
                false, false, origin_access_list));
  EXPECT_EQ(FetchResponseType::kBasic,
            CorsURLLoader::CalculateResponseTaintingForTesting(
                same_origin_url, RequestMode::kCors, origin, std::nullopt,
                false, false, origin_access_list));
  EXPECT_EQ(FetchResponseType::kBasic,
            CorsURLLoader::CalculateResponseTaintingForTesting(
                same_origin_url, RequestMode::kCorsWithForcedPreflight, origin,
                std::nullopt, false, false, origin_access_list));
  EXPECT_EQ(FetchResponseType::kBasic,
            CorsURLLoader::CalculateResponseTaintingForTesting(
                same_origin_url, RequestMode::kNavigate, origin, std::nullopt,
                false, false, origin_access_list));

  // CORS flag is false, cross-origin request
  EXPECT_EQ(FetchResponseType::kOpaque,
            CorsURLLoader::CalculateResponseTaintingForTesting(
                cross_origin_url, RequestMode::kNoCors, origin, std::nullopt,
                false, false, origin_access_list));
  EXPECT_EQ(FetchResponseType::kBasic,
            CorsURLLoader::CalculateResponseTaintingForTesting(
                cross_origin_url, RequestMode::kNavigate, origin, std::nullopt,
                false, false, origin_access_list));

  // CORS flag is true, same-origin request
  EXPECT_EQ(FetchResponseType::kCors,
            CorsURLLoader::CalculateResponseTaintingForTesting(
                same_origin_url, RequestMode::kCors, origin, std::nullopt, true,
                false, origin_access_list));
  EXPECT_EQ(FetchResponseType::kCors,
            CorsURLLoader::CalculateResponseTaintingForTesting(
                same_origin_url, RequestMode::kCorsWithForcedPreflight, origin,
                std::nullopt, true, false, origin_access_list));

  // CORS flag is true, cross-origin request
  EXPECT_EQ(FetchResponseType::kCors,
            CorsURLLoader::CalculateResponseTaintingForTesting(
                cross_origin_url, RequestMode::kCors, origin, std::nullopt,
                true, false, origin_access_list));
  EXPECT_EQ(FetchResponseType::kCors,
            CorsURLLoader::CalculateResponseTaintingForTesting(
                cross_origin_url, RequestMode::kCorsWithForcedPreflight, origin,
                std::nullopt, true, false, origin_access_list));

  // Origin is not provided.
  EXPECT_EQ(FetchResponseType::kBasic,
            CorsURLLoader::CalculateResponseTaintingForTesting(
                same_origin_url, RequestMode::kNoCors, no_origin, std::nullopt,
                false, false, origin_access_list));
  EXPECT_EQ(FetchResponseType::kBasic,
            CorsURLLoader::CalculateResponseTaintingForTesting(
                same_origin_url, RequestMode::kNavigate, no_origin,
                std::nullopt, false, false, origin_access_list));
  EXPECT_EQ(FetchResponseType::kBasic,
            CorsURLLoader::CalculateResponseTaintingForTesting(
                cross_origin_url, RequestMode::kNoCors, no_origin, std::nullopt,
                false, false, origin_access_list));
  EXPECT_EQ(FetchResponseType::kBasic,
            CorsURLLoader::CalculateResponseTaintingForTesting(
                cross_origin_url, RequestMode::kNavigate, no_origin,
                std::nullopt, false, false, origin_access_list));

  // Tainted origin.
  EXPECT_EQ(FetchResponseType::kOpaque,
            CorsURLLoader::CalculateResponseTaintingForTesting(
                same_origin_url, RequestMode::kNoCors, origin, std::nullopt,
                false, true, origin_access_list));
  EXPECT_EQ(FetchResponseType::kBasic,
            CorsURLLoader::CalculateResponseTaintingForTesting(
                same_origin_url, RequestMode::kCorsWithForcedPreflight, origin,
                std::nullopt, false, true, origin_access_list));
  EXPECT_EQ(FetchResponseType::kBasic,
            CorsURLLoader::CalculateResponseTaintingForTesting(
                same_origin_url, RequestMode::kNavigate, origin, std::nullopt,
                false, true, origin_access_list));
}

TEST_F(CorsURLLoaderTest, RequestWithHostHeaderFails) {
  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = net::HttpRequestHeaders::kGetMethod;
  request.url = GURL("https://example.com/path");
  request.request_initiator = url::Origin::Create(GURL("https://example.com"));
  request.headers.SetHeader(net::HttpRequestHeaders::kHost,
                            "other.example.com");
  CreateLoaderAndStart(request);

  RunUntilComplete();

  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, RequestWithProxyAuthorizationHeaderFails) {
  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = net::HttpRequestHeaders::kGetMethod;
  request.url = GURL("https://example.com/path");
  request.request_initiator = url::Origin::Create(GURL("https://example.com"));
  request.headers.SetHeader(net::HttpRequestHeaders::kProxyAuthorization,
                            "Basic Zm9vOmJhcg==");
  CreateLoaderAndStart(request);

  RunUntilComplete();

  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, SetHostHeaderOnRedirectFails) {
  CreateLoaderAndStart(GURL("https://example.com/"),
                       GURL("https://example.com/path"),
                       mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "GET", GURL("https://redirect.test/")));
  RunUntilRedirectReceived();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_TRUE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_FALSE(client().has_received_completion());

  ClearHasReceivedRedirect();
  // This should cause the request to fail.
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.modified_headers.SetHeader(
      net::HttpRequestHeaders::kHost, "bar.test");
  FollowRedirect(std::move(headers_update_params));

  RunUntilComplete();

  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, SetProxyAuthorizationHeaderOnRedirectFails) {
  CreateLoaderAndStart(GURL("https://example.com/"),
                       GURL("https://example.com/path"),
                       mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "GET", GURL("https://redirect.test/")));
  RunUntilRedirectReceived();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_TRUE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_FALSE(client().has_received_completion());

  ClearHasReceivedRedirect();
  // This should cause the request to fail.
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.modified_headers.SetHeader(
      net::HttpRequestHeaders::kProxyAuthorization, "Basic Zm9vOmJhcg==");
  FollowRedirect(std::move(headers_update_params));

  RunUntilComplete();

  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, ForbiddenSecHeaderOnRedirectFails) {
  CreateLoaderAndStart(GURL("https://example.com/"),
                       GURL("https://example.com/path"),
                       mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "GET", GURL("https://redirect.test/")));
  RunUntilRedirectReceived();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_TRUE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_FALSE(client().has_received_completion());

  ClearHasReceivedRedirect();
  BadMessageTestHelper bad_message_helper;
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.modified_headers.SetHeader("Sec-Invalid", "attack");
  FollowRedirect(std::move(headers_update_params));

  RunUntilComplete();

  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
  EXPECT_THAT(
      bad_message_helper.bad_message_reports(),
      ElementsAre("CorsURLLoader: Forbidden Sec- header from renderer in "
                  "FollowRedirect"));
}

TEST_F(CorsURLLoaderTest, OriginHeaderRemovalOnRedirectFails) {
  CreateLoaderAndStart(GURL("https://example.com/"),
                       GURL("https://example.com/path"),
                       mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "GET", GURL("https://redirect.test/")));
  RunUntilRedirectReceived();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_TRUE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_FALSE(client().has_received_completion());

  ClearHasReceivedRedirect();
  BadMessageTestHelper bad_message_helper;
  network::HttpRequestHeadersUpdateParams headers_update_params;
  // Test non-canonical casing to verify case-insensitive matching.
  headers_update_params.removed_headers = {"origin"};
  FollowRedirect(std::move(headers_update_params));

  RunUntilComplete();

  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
  EXPECT_EQ(1, num_created_loaders());
  EXPECT_THAT(
      bad_message_helper.bad_message_reports(),
      ElementsAre("CorsURLLoader: Forbidden header removal from renderer in "
                  "FollowRedirect"));
}

TEST_F(CorsURLLoaderTest, ForbiddenSecHeaderRemovalOnRedirectFails) {
  CreateLoaderAndStart(GURL("https://example.com/"),
                       GURL("https://example.com/path"),
                       mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "GET", GURL("https://redirect.test/")));
  RunUntilRedirectReceived();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_TRUE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_FALSE(client().has_received_completion());

  ClearHasReceivedRedirect();
  BadMessageTestHelper bad_message_helper;
  network::HttpRequestHeadersUpdateParams headers_update_params;
  // Test mixed casing to verify case-insensitive matching.
  headers_update_params.removed_headers = {"sEc-FeTcH-sItE"};
  FollowRedirect(std::move(headers_update_params));

  RunUntilComplete();

  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
  EXPECT_EQ(1, num_created_loaders());
  EXPECT_THAT(
      bad_message_helper.bad_message_reports(),
      ElementsAre("CorsURLLoader: Forbidden header removal from renderer in "
                  "FollowRedirect"));
}

TEST_F(CorsURLLoaderTest, MixedAllowedAndForbiddenHeaderRemovalFails) {
  CreateLoaderAndStart(GURL("https://example.com/"),
                       GURL("https://example.com/path"),
                       mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "GET", GURL("https://redirect.test/")));
  RunUntilRedirectReceived();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_TRUE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_FALSE(client().has_received_completion());

  ClearHasReceivedRedirect();
  BadMessageTestHelper bad_message_helper;
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.removed_headers = {"Sec-CH-UA", "Origin"};
  FollowRedirect(std::move(headers_update_params));

  RunUntilComplete();

  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
  EXPECT_EQ(1, num_created_loaders());
  EXPECT_THAT(
      bad_message_helper.bad_message_reports(),
      ElementsAre("CorsURLLoader: Forbidden header removal from renderer in "
                  "FollowRedirect"));
}

TEST_F(CorsURLLoaderTest, MixedClientHintAndForbiddenSecHeaderRemovalFails) {
  CreateLoaderAndStart(GURL("https://example.com/"),
                       GURL("https://example.com/path"),
                       mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "GET", GURL("https://redirect.test/")));
  RunUntilRedirectReceived();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_TRUE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_FALSE(client().has_received_completion());

  ClearHasReceivedRedirect();
  BadMessageTestHelper bad_message_helper;
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.removed_headers = {"Sec-CH-UA", "Sec-Fetch-Site"};
  FollowRedirect(std::move(headers_update_params));

  RunUntilComplete();

  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
  EXPECT_EQ(1, num_created_loaders());
  EXPECT_THAT(
      bad_message_helper.bad_message_reports(),
      ElementsAre("CorsURLLoader: Forbidden header removal from renderer in "
                  "FollowRedirect"));
}

TEST_F(CorsURLLoaderTest, ClientHintSecHeaderRemovalOnRedirectAllowed) {
  ResourceRequest request;
  request.url = GURL("https://example.com/path");
  request.request_initiator = url::Origin::Create(GURL("https://example.com/"));
  request.mode = mojom::RequestMode::kCors;
  request.headers.SetHeader("Sec-CH-UA", "\"Chromium\";v=\"128\"");
  request.headers.SetHeader("Sec-CH-UA-Mobile", "?0");
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "GET", GURL("https://redirect.test/")));
  RunUntilRedirectReceived();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_TRUE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_FALSE(client().has_received_completion());
  EXPECT_TRUE(GetRequest().headers.HasHeader("Sec-CH-UA"));
  EXPECT_TRUE(GetRequest().headers.HasHeader("Sec-CH-UA-Mobile"));

  ClearHasReceivedRedirect();
  BadMessageTestHelper bad_message_helper;
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.removed_headers = {"Sec-CH-UA", "Sec-CH-UA-Mobile"};
  FollowRedirect(std::move(headers_update_params));

  if (base::FeatureList::IsEnabled(
          features::kAvoidCorsURLLoaderRestartOnRedirect)) {
    ASSERT_TRUE(base::test::RunUntil([&] {
      return current_loader() && current_loader()->follow_redirect_called();
    }));
    EXPECT_TRUE(bad_message_helper.bad_message_reports().empty());
    EXPECT_EQ(1, num_created_loaders());
    EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
                testing::ElementsAre("Sec-CH-UA", "Sec-CH-UA-Mobile"));
  } else {
    RunUntilCreateLoaderAndStartCalled();
    EXPECT_TRUE(bad_message_helper.bad_message_reports().empty());
    EXPECT_EQ(2, num_created_loaders());
    EXPECT_FALSE(GetRequest().headers.HasHeader("Sec-CH-UA"));
    EXPECT_FALSE(GetRequest().headers.HasHeader("Sec-CH-UA-Mobile"));
  }
}

TEST_F(CorsURLLoaderTest, BrowserProcessHeaderRemovalOnRedirectAllowed) {
  const url::Origin origin = url::Origin::Create(GURL("https://example.com/"));
  ResetFactory(origin, OriginatingProcessId::browser());

  ResourceRequest request;
  request.url = GURL("https://example.com/path");
  request.request_initiator = origin;
  request.mode = mojom::RequestMode::kCors;
  request.headers.SetHeader("Origin", "https://example.com");
  request.headers.SetHeader("Sec-Fetch-Site", "same-origin");
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "GET", GURL("https://redirect.test/")));
  RunUntilRedirectReceived();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_TRUE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_FALSE(client().has_received_completion());
  EXPECT_TRUE(GetRequest().headers.HasHeader("Origin"));
  EXPECT_TRUE(GetRequest().headers.HasHeader("Sec-Fetch-Site"));

  ClearHasReceivedRedirect();
  BadMessageTestHelper bad_message_helper;
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.removed_headers = {"Origin", "Sec-Fetch-Site"};
  FollowRedirect(std::move(headers_update_params));

  if (base::FeatureList::IsEnabled(
          features::kAvoidCorsURLLoaderRestartOnRedirect)) {
    ASSERT_TRUE(base::test::RunUntil([&] {
      return current_loader() && current_loader()->follow_redirect_called();
    }));
    EXPECT_TRUE(bad_message_helper.bad_message_reports().empty());
    EXPECT_EQ(1, num_created_loaders());
    EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
                testing::ElementsAre("Sec-Fetch-Site"));
    // The Origin header was removed from client params without a bad message,
    // but CORS rules re-attach Origin for cross-origin CORS requests.
    EXPECT_TRUE(current_loader()
                    ->last_headers_update_params()
                    .modified_headers.HasHeader("Origin"));
  } else {
    RunUntilCreateLoaderAndStartCalled();
    EXPECT_TRUE(bad_message_helper.bad_message_reports().empty());
    EXPECT_EQ(2, num_created_loaders());
    EXPECT_FALSE(GetRequest().headers.HasHeader("Sec-Fetch-Site"));
    // The Origin header was removed from client params without a bad message,
    // but CORS rules re-attach Origin for cross-origin CORS requests.
    EXPECT_TRUE(GetRequest().headers.HasHeader("Origin"));
  }
}

TEST_F(CorsURLLoaderTest, HeaderRemovalAllowedWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kBlockSecurityHeaderRemovalOnRedirect);

  CreateLoaderAndStart(GURL("https://example.com/"),
                       GURL("https://example.com/path"),
                       mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "GET", GURL("https://redirect.test/")));
  RunUntilRedirectReceived();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_TRUE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_FALSE(client().has_received_completion());

  ClearHasReceivedRedirect();
  BadMessageTestHelper bad_message_helper;
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.removed_headers = {"Origin", "Sec-Fetch-Site"};
  FollowRedirect(std::move(headers_update_params));

  if (base::FeatureList::IsEnabled(
          features::kAvoidCorsURLLoaderRestartOnRedirect)) {
    ASSERT_TRUE(base::test::RunUntil([&] {
      return current_loader() && current_loader()->follow_redirect_called();
    }));
    EXPECT_TRUE(bad_message_helper.bad_message_reports().empty());
    EXPECT_EQ(1, num_created_loaders());
    EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
                testing::ElementsAre("Sec-Fetch-Site"));
    EXPECT_TRUE(current_loader()
                    ->last_headers_update_params()
                    .modified_headers.HasHeader("Origin"));
  } else {
    RunUntilCreateLoaderAndStartCalled();
    EXPECT_TRUE(bad_message_helper.bad_message_reports().empty());
    EXPECT_EQ(2, num_created_loaders());
  }
}

TEST_F(CorsURLLoaderTest, SameOriginCredentialsModeWithoutInitiator) {
  // This test needs to simulate a factory used from the browser process,
  // because only the browser process may start requests with no
  // `request_initiator`.  A renderer process would have run into NOTREACHED and
  // mojo::ReportBadMessage via InitiatorLockCompatibility::kNoInitiator case in
  // CorsURLLoaderFactory::IsValidRequest.
  ResetFactory(std::nullopt /* initiator */, OriginatingProcessId::browser());

  ResourceRequest request;
  request.mode = mojom::RequestMode::kNoCors;
  request.credentials_mode = mojom::CredentialsMode::kSameOrigin;
  request.url = GURL("https://example.com/");
  request.request_initiator = std::nullopt;

  BadMessageTestHelper bad_message_helper;
  CreateLoaderAndStart(request);
  RunUntilComplete();

  EXPECT_FALSE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
  EXPECT_THAT(bad_message_helper.bad_message_reports(),
              ElementsAre("CorsURLLoaderFactory: same-origin "
                          "credentials mode without initiator"));
}

TEST_F(CorsURLLoaderTest, SameOriginCredentialsModeOnNavigation) {
  ResetFactory(std::nullopt /* initiator */, OriginatingProcessId::browser());

  ResourceRequest request;
  request.mode = mojom::RequestMode::kNavigate;
  request.credentials_mode = mojom::CredentialsMode::kSameOrigin;
  request.url = GURL("https://example.com/");
  request.request_initiator = url::Origin::Create(request.url);

  BadMessageTestHelper bad_message_helper;
  CreateLoaderAndStart(request);
  RunUntilComplete();

  EXPECT_FALSE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
  EXPECT_THAT(
      bad_message_helper.bad_message_reports(),
      ElementsAre(
          "CorsURLLoaderFactory: unsupported credentials mode on navigation"));
}

TEST_F(CorsURLLoaderTest, OmitCredentialsModeOnNavigation) {
  ResetFactory(std::nullopt /* initiator */, OriginatingProcessId::browser());

  ResourceRequest request;
  request.mode = mojom::RequestMode::kNavigate;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.url = GURL("https://example.com/");
  request.request_initiator = url::Origin::Create(request.url);

  BadMessageTestHelper bad_message_helper;
  CreateLoaderAndStart(request);
  RunUntilComplete();

  EXPECT_FALSE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
  EXPECT_THAT(
      bad_message_helper.bad_message_reports(),
      ElementsAre(
          "CorsURLLoaderFactory: unsupported credentials mode on navigation"));
}

// Make sure than when a request is failed due to having `trusted_params` set
// and being sent to an untrusted URLLoaderFactory, no CORS request is made.
TEST_F(CorsURLLoaderTest, TrustedParamsWithUntrustedFactoryFailsBeforeCORS) {
  url::Origin initiator = url::Origin::Create(GURL("https://example.com"));

  // Run the test with a trusted URLLoaderFactory as well, to make sure a CORS
  // request is in fact made when using a trusted factory.
  for (bool is_trusted : {false, true}) {
    ResetFactoryParams factory_params;
    factory_params.is_trusted = is_trusted;
    ResetFactory(initiator, kRendererProcessId, factory_params);

    BadMessageTestHelper bad_message_helper;

    ResourceRequest request;
    request.mode = mojom::RequestMode::kCors;
    request.credentials_mode = mojom::CredentialsMode::kOmit;
    request.method = net::HttpRequestHeaders::kGetMethod;
    request.url = GURL("http://other.example.com/foo.png");
    request.request_initiator = initiator;
    request.trusted_params = ResourceRequest::TrustedParams();
    CreateLoaderAndStart(request);

    if (!is_trusted) {
      RunUntilComplete();
      EXPECT_FALSE(IsNetworkLoaderStarted());
      EXPECT_FALSE(client().has_received_redirect());
      EXPECT_FALSE(client().has_received_response());
      EXPECT_TRUE(client().has_received_completion());
      EXPECT_EQ(net::ERR_INVALID_ARGUMENT,
                client().completion_status().error_code);
      EXPECT_THAT(
          bad_message_helper.bad_message_reports(),
          ElementsAre(
              "CorsURLLoaderFactory: Untrusted caller making trusted request"));
    } else {
      RunUntilCreateLoaderAndStartCalled();
      NotifyLoaderClientOnReceiveResponse(
          {{"Access-Control-Allow-Origin", "https://example.com"}});
      NotifyLoaderClientOnComplete(net::OK);

      RunUntilComplete();

      EXPECT_TRUE(IsNetworkLoaderStarted());
      EXPECT_TRUE(client().has_received_response());
      EXPECT_TRUE(client().has_received_completion());
      EXPECT_EQ(net::OK, client().completion_status().error_code);
      EXPECT_TRUE(
          GetRequest().headers.HasHeader(net::HttpRequestHeaders::kOrigin));
    }
  }
}

// Test that when a request has LOAD_RESTRICTED_PREFETCH_FOR_MAIN_FRAME and a
// NetworkAnonymizationKey, CorsURLLoaderFactory does not reject the request.
TEST_F(CorsURLLoaderTest, RestrictedPrefetchSucceedsWithNIK) {
  url::Origin initiator = url::Origin::Create(GURL("https://example.com"));

  ResetFactoryParams factory_params;
  factory_params.is_trusted = true;
  ResetFactory(initiator, kRendererProcessId, factory_params);

  BadMessageTestHelper bad_message_helper;

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = net::HttpRequestHeaders::kGetMethod;
  request.url = GURL("http://other.example.com/foo.png");
  request.request_initiator = initiator;
  request.load_flags |= net::LOAD_RESTRICTED_PREFETCH_FOR_MAIN_FRAME;
  request.trusted_params = ResourceRequest::TrustedParams();

  // Fill up the `trusted_params` NetworkAnonymizationKey member.
  url::Origin request_origin = url::Origin::Create(request.url);
  request.trusted_params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther, request_origin, request_origin,
      net::SiteForCookies());

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
  EXPECT_TRUE(GetRequest().headers.HasHeader(net::HttpRequestHeaders::kOrigin));
}

TEST_P(ParameterizedCorsURLLoaderTest,
       RestrictedPrefetchRedirectUpdatesIsolationInfo) {
  url::Origin initiator = url::Origin::Create(GURL("https://example.com"));
  const GURL url("https://other.example.com/foo.png");
  const GURL new_url("https://other.example.org/bar.png");

  ResetFactoryParams factory_params;
  factory_params.is_trusted = true;
  ResetFactory(initiator, kRendererProcessId, factory_params);

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = "GET";
  request.url = url;
  request.request_initiator = initiator;
  request.load_flags |= net::LOAD_RESTRICTED_PREFETCH_FOR_MAIN_FRAME;
  request.headers.SetHeader("x-custom", "value");
  request.trusted_params = ResourceRequest::TrustedParams();

  // Fill up the `trusted_params` NetworkAnonymizationKey member as kMainFrame.
  url::Origin request_origin = url::Origin::Create(request.url);
  request.trusted_params->isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kMainFrame, request_origin,
      request_origin, net::SiteForCookies());

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  // First preflight request (OPTIONS) to `url`
  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);
  EXPECT_EQ(GetRequest().method, "OPTIONS");

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://example.com"},
       {"Access-Control-Allow-Headers", "x-custom"}});
  RunUntilCreateLoaderAndStartCalled();

  // The actual prefetch request (GET) to `url`
  EXPECT_EQ(2, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);
  EXPECT_EQ(GetRequest().method, "GET");

  // Redirect actual request to `new_url`
  net::RedirectInfo redirect_info = CreateRedirectInfo(301, "GET", new_url);
  NotifyLoaderClientOnReceiveRedirect(
      redirect_info, {{"Access-Control-Allow-Origin", "https://example.com"}});
  RunUntilRedirectReceived();
  EXPECT_TRUE(client().has_received_redirect());

  ClearHasReceivedRedirect();
  FollowRedirect();
  RunUntilCreateLoaderAndStartCalled();

  // The second preflight request (OPTIONS) to `new_url` because of the redirect
  // cross-origin carrying the custom header.
  EXPECT_EQ(3, num_created_loaders());
  EXPECT_EQ(GetRequest().url, new_url);
  EXPECT_EQ(GetRequest().method, "OPTIONS");

  // The preflight check should have used the updated, correct
  // NetworkIsolationKey: net::NetworkIsolationKey(other.example.org,
  // other.example.org) instead of the stale:
  // net::NetworkIsolationKey(other.example.com, other.example.com).
  net::SchemefulSite expected_site(new_url);
  net::NetworkIsolationKey expected_nik(expected_site, expected_site);
  net::SchemefulSite stale_site(url);
  net::NetworkIsolationKey stale_nik(stale_site, stale_site);

  ASSERT_TRUE(GetRequest().trusted_params.has_value());
  EXPECT_EQ(GetRequest().trusted_params->isolation_info.network_isolation_key(),
            expected_nik);

  // The browser nulls out the Origin header after a cross-origin redirect, so
  // Access-Control-Allow-Origin: null is required here and below.
  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "null"},
       {"Access-Control-Allow-Headers", "x-custom"}});
  if (IsAvoidCorsURLLoaderRestartOnRedirectEnabled()) {
    NotifyLoaderClientOnComplete(net::OK);
    // Wait for the second preflight to complete and trigger FollowRedirect() on
    // the existing network loader.
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return loader(1) && loader(1)->follow_redirect_called(); }));
    EXPECT_EQ(3, num_created_loaders());
  } else {
    RunUntilCreateLoaderAndStartCalled();
    // The actual redirected request (GET) to `new_url`.
    EXPECT_EQ(4, num_created_loaders());
    EXPECT_EQ(GetRequest().url, new_url);
    EXPECT_EQ(GetRequest().method, "GET");
    ASSERT_TRUE(GetRequest().trusted_params.has_value());
    EXPECT_EQ(
        GetRequest().trusted_params->isolation_info.network_isolation_key(),
        expected_nik);
    EXPECT_TRUE(GetRequest().site_for_cookies.IsNull());
    EXPECT_TRUE(GetRequest()
                    .trusted_params->isolation_info.site_for_cookies()
                    .IsNull());
  }

  // Tainted preflights are not cached, so no entry is added for new_url.
  const PreflightCache& cache = network_context()
                                    ->cors_preflight_controller()
                                    ->GetPreflightCacheForTesting();
  EXPECT_FALSE(
      cache.DoesEntryExistForTesting(initiator, new_url.spec(), expected_nik));
  EXPECT_FALSE(
      cache.DoesEntryExistForTesting(initiator, new_url.spec(), stale_nik));
  EXPECT_EQ(1u, cache.CountEntriesForTesting());

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "null"}});
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

// Test that when a request has LOAD_RESTRICTED_PREFETCH_FOR_MAIN_FRAME but no
// NetworkAnonymizationKey, CorsURLLoaderFactory rejects the request. This is
// because the LOAD_RESTRICTED_PREFETCH_FOR_MAIN_FRAME flag must only appear on
// requests that make use of their TrustedParams' `isolation_info`.
TEST_F(CorsURLLoaderTest, RestrictedPrefetchFailsWithoutNIK) {
  url::Origin initiator = url::Origin::Create(GURL("https://example.com"));

  ResetFactoryParams factory_params;
  factory_params.is_trusted = true;
  ResetFactory(initiator, kRendererProcessId, factory_params);

  BadMessageTestHelper bad_message_helper;

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = net::HttpRequestHeaders::kGetMethod;
  request.url = GURL("http://other.example.com/foo.png");
  request.request_initiator = initiator;
  request.load_flags |= net::LOAD_RESTRICTED_PREFETCH_FOR_MAIN_FRAME;
  request.trusted_params = ResourceRequest::TrustedParams();

  CreateLoaderAndStart(request);

  RunUntilComplete();
  EXPECT_FALSE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
  EXPECT_THAT(
      bad_message_helper.bad_message_reports(),
      ElementsAre(
          "CorsURLLoaderFactory: Request with "
          "LOAD_RESTRICTED_PREFETCH_FOR_MAIN_FRAME flag is not trusted"));
}

TEST_F(CorsURLLoaderTest, DevToolsObserverOnCorsErrorCallback) {
  const GURL origin("https://example.com");
  const url::Origin initiator_origin = url::Origin::Create(origin);

  ResetFactoryParams factory_params;
  factory_params.is_trusted = true;
  ResetFactory(initiator_origin, kRendererProcessId, factory_params);

  const GURL url("http://other.example.com/foo.png");
  MockDevToolsObserver devtools_observer;
  set_devtools_observer_for_next_request(&devtools_observer);
  CreateLoaderAndStart(origin, url, mojom::RequestMode::kSameOrigin);

  RunUntilComplete();

  // This call never hits the network URLLoader (i.e. the TestURLLoaderFactory)
  // because it is fails right away.
  EXPECT_FALSE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_redirect());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_EQ(net::ERR_FAILED, client().completion_status().error_code);
  ASSERT_TRUE(client().completion_status().cors_error_status);
  EXPECT_EQ(mojom::CorsError::kDisallowedByMode,
            client().completion_status().cors_error_status->cors_error);
  devtools_observer.WaitUntilCorsError();
  EXPECT_TRUE(devtools_observer.cors_error_params());
  const network::MockDevToolsObserver::OnCorsErrorParams& params =
      *devtools_observer.cors_error_params();
  EXPECT_EQ(mojom::CorsError::kDisallowedByMode, params.status->cors_error);
  EXPECT_EQ(initiator_origin, params.initiator_origin);
  EXPECT_EQ(url, params.url);
}

// Tests if CheckRedirectLocation detects kCorsDisabledScheme and
// kRedirectContainsCredentials errors correctly.
TEST_F(CorsURLLoaderTest, CheckRedirectLocation) {
  struct TestCase {
    GURL url;
    mojom::RequestMode request_mode;
    bool cors_flag;
    bool tainted;
    std::optional<CorsErrorStatus> expectation;
  };

  const auto kCors = mojom::RequestMode::kCors;
  const auto kCorsWithForcedPreflight =
      mojom::RequestMode::kCorsWithForcedPreflight;
  const auto kNoCors = mojom::RequestMode::kNoCors;

  const url::Origin origin = url::Origin::Create(GURL("http://example.com/"));
  const GURL same_origin_url("http://example.com/");
  const GURL cross_origin_url("http://example2.com/");
  const GURL data_url("data:,Hello");
  const GURL same_origin_url_with_user("http://yukari@example.com/");
  const GURL same_origin_url_with_pass("http://:tamura@example.com/");
  const GURL cross_origin_url_with_user("http://yukari@example2.com/");
  const GURL cross_origin_url_with_pass("http://:tamura@example2.com/");
  const auto ok = std::nullopt;
  const CorsErrorStatus kCorsDisabledScheme(
      mojom::CorsError::kCorsDisabledScheme);
  const CorsErrorStatus kRedirectContainsCredentials(
      mojom::CorsError::kRedirectContainsCredentials);

  TestCase cases[] = {
      // "cors", no credentials information
      {same_origin_url, kCors, false, false, ok},
      {cross_origin_url, kCors, false, false, ok},
      {data_url, kCors, false, false, ok},
      {same_origin_url, kCors, true, false, ok},
      {cross_origin_url, kCors, true, false, ok},
      {data_url, kCors, true, false, ok},
      {same_origin_url, kCors, false, true, ok},
      {cross_origin_url, kCors, false, true, ok},
      {data_url, kCors, false, true, ok},
      {same_origin_url, kCors, true, true, ok},
      {cross_origin_url, kCors, true, true, ok},
      {data_url, kCors, true, true, ok},

      // "cors" with forced preflight, no credentials information
      {same_origin_url, kCorsWithForcedPreflight, false, false, ok},
      {cross_origin_url, kCorsWithForcedPreflight, false, false, ok},
      {data_url, kCorsWithForcedPreflight, false, false, ok},
      {same_origin_url, kCorsWithForcedPreflight, true, false, ok},
      {cross_origin_url, kCorsWithForcedPreflight, true, false, ok},
      {data_url, kCorsWithForcedPreflight, true, false, ok},
      {same_origin_url, kCorsWithForcedPreflight, false, true, ok},
      {cross_origin_url, kCorsWithForcedPreflight, false, true, ok},
      {data_url, kCorsWithForcedPreflight, false, true, ok},
      {same_origin_url, kCorsWithForcedPreflight, true, true, ok},
      {cross_origin_url, kCorsWithForcedPreflight, true, true, ok},
      {data_url, kCorsWithForcedPreflight, true, true, ok},

      // "no-cors", no credentials information
      {same_origin_url, kNoCors, false, false, ok},
      {cross_origin_url, kNoCors, false, false, ok},
      {data_url, kNoCors, false, false, ok},
      {same_origin_url, kNoCors, false, true, ok},
      {cross_origin_url, kNoCors, false, true, ok},
      {data_url, kNoCors, false, true, ok},

      // with credentials information (same origin)
      {same_origin_url_with_user, kCors, false, false, ok},
      {same_origin_url_with_user, kCors, true, false,
       kRedirectContainsCredentials},
      {same_origin_url_with_user, kCors, true, true,
       kRedirectContainsCredentials},
      {same_origin_url_with_user, kNoCors, false, false, ok},
      {same_origin_url_with_user, kNoCors, false, true, ok},
      {same_origin_url_with_pass, kCors, false, false, ok},
      {same_origin_url_with_pass, kCors, true, false,
       kRedirectContainsCredentials},
      {same_origin_url_with_pass, kCors, true, true,
       kRedirectContainsCredentials},
      {same_origin_url_with_pass, kNoCors, false, false, ok},
      {same_origin_url_with_pass, kNoCors, false, true, ok},

      // with credentials information (cross origin)
      {cross_origin_url_with_user, kCors, false, false,
       kRedirectContainsCredentials},
      {cross_origin_url_with_user, kCors, true, false,
       kRedirectContainsCredentials},
      {cross_origin_url_with_user, kCors, true, true,
       kRedirectContainsCredentials},
      {cross_origin_url_with_user, kNoCors, false, true, ok},
      {cross_origin_url_with_user, kNoCors, false, false, ok},
      {cross_origin_url_with_pass, kCors, false, false,
       kRedirectContainsCredentials},
      {cross_origin_url_with_pass, kCors, true, false,
       kRedirectContainsCredentials},
      {cross_origin_url_with_pass, kCors, true, true,
       kRedirectContainsCredentials},
      {cross_origin_url_with_pass, kNoCors, false, true, ok},
      {cross_origin_url_with_pass, kNoCors, false, false, ok},
  };

  for (const auto& test : cases) {
    SCOPED_TRACE(testing::Message()
                 << "url: " << test.url
                 << ", request mode: " << test.request_mode
                 << ", origin: " << origin << ", cors_flag: " << test.cors_flag
                 << ", tainted: " << test.tainted);

    EXPECT_EQ(test.expectation, CorsURLLoader::CheckRedirectLocationForTesting(
                                    test.url, test.request_mode, origin,
                                    test.cors_flag, test.tainted));
  }
}

TEST_F(CorsURLLoaderTest, NetLogBasic) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = "GET";
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  // Set customized header to make preflight required request instead of simple
  // request.
  request.headers.SetHeader("Apple", "red");
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  // Prepare a preflight response.
  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://example.com"},
       {"Access-Control-Allow-Headers", "Apple"},
       {"Access-Control-Allow-Methods", "GET"}});

  // Continue the actual request.
  RunUntilCreateLoaderAndStartCalled();

  // Prepare an actual response.
  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  std::vector<net::NetLogEntry> entries = GetEntries();
  EXPECT_EQ(5UL, entries.size());
  EXPECT_TRUE(net::LogContainsBeginEvent(entries, 0,
                                         net::NetLogEventType::CORS_REQUEST));
  EXPECT_FALSE(net::GetBooleanValueFromParams(entries[0], "is_revalidating"));
  EXPECT_TRUE(net::LogContainsEvent(
      entries, 1, net::NetLogEventType::CHECK_CORS_PREFLIGHT_REQUIRED,
      net::NetLogEventPhase::NONE));
  EXPECT_TRUE(net::GetBooleanValueFromParams(entries[1], "preflight_required"));
  EXPECT_EQ(
      net::GetStringValueFromParams(entries[1], "preflight_required_reason"),
      "disallowed_header");
  EXPECT_TRUE(net::LogContainsEvent(
      entries, 2, net::NetLogEventType::CHECK_CORS_PREFLIGHT_CACHE,
      net::NetLogEventPhase::NONE));
  EXPECT_EQ(net::GetStringValueFromParams(entries[2], "status"), "miss");
  EXPECT_TRUE(net::LogContainsEvent(entries, 3,
                                    net::NetLogEventType::CORS_PREFLIGHT_RESULT,
                                    net::NetLogEventPhase::NONE));
  EXPECT_EQ(
      net::GetStringValueFromParams(entries[3], "access-control-allow-methods"),
      "GET");
  EXPECT_EQ(
      net::GetStringValueFromParams(entries[3], "access-control-allow-headers"),
      "apple");
  EXPECT_TRUE(
      net::LogContainsEndEvent(entries, 4, net::NetLogEventType::CORS_REQUEST));
}

TEST_F(CorsURLLoaderTest, NetLogRevalidationRequest) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = "GET";
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.revalidation_etag = "\"my-etag\"";

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveResponse(304, {});
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  std::vector<net::NetLogEntry> entries = GetEntries();
  ASSERT_GE(entries.size(), 1UL);
  EXPECT_TRUE(net::LogContainsBeginEvent(entries, 0,
                                         net::NetLogEventType::CORS_REQUEST));
  EXPECT_TRUE(net::GetBooleanValueFromParams(entries[0], "is_revalidating"));
}

TEST_F(CorsURLLoaderTest, NetLogSameOriginRequest) {
  const GURL url("https://example.com/foo.png");
  CreateLoaderAndStart(url.DeprecatedGetOriginAsURL(), url,
                       mojom::RequestMode::kSameOrigin);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();
  std::vector<net::NetLogEntry> entries = GetEntries();
  EXPECT_EQ(3UL, entries.size());
  for (const auto& net_log_entry : entries) {
    if (net_log_entry.type !=
        net::NetLogEventType::CHECK_CORS_PREFLIGHT_REQUIRED) {
      continue;
    }
    EXPECT_FALSE(
        net::GetBooleanValueFromParams(net_log_entry, "preflight_required"));
    return;
  }
  ADD_FAILURE() << "Log entry not found.";
}

TEST_F(CorsURLLoaderTest, NetLogCrossOriginSimpleRequest) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");
  CreateLoaderAndStart(origin.DeprecatedGetOriginAsURL(), url,
                       mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);

  RunUntilComplete();
  std::vector<net::NetLogEntry> entries = GetEntries();
  EXPECT_EQ(3UL, entries.size());
  for (const auto& net_log_entry : entries) {
    if (net_log_entry.type !=
        net::NetLogEventType::CHECK_CORS_PREFLIGHT_REQUIRED) {
      continue;
    }
    EXPECT_FALSE(
        net::GetBooleanValueFromParams(net_log_entry, "preflight_required"));
    return;
  }
  ADD_FAILURE() << "Log entry not found.";
}

TEST_F(CorsURLLoaderTest, NetLogPreflightMissingAllowOrigin) {
  auto initiator = url::Origin::Create(GURL("https://foo.example"));
  ResetFactory(initiator, OriginatingProcessId::browser());

  ResourceRequest request;
  request.method = "PUT";
  request.mode = mojom::RequestMode::kCors;
  request.url = GURL("https://example.com/");
  request.request_initiator = initiator;

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();
  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  std::vector<net::NetLogEntry> entries = GetEntries();
  std::vector<net::NetLogEventType> types = GetTypesOfNetLogEntries(entries);
  EXPECT_THAT(types,
              Contains(net::NetLogEventType::CORS_PREFLIGHT_RESULT).Times(0));
  ASSERT_THAT(types,
              Contains(net::NetLogEventType::CORS_PREFLIGHT_ERROR).Times(1));

  const net::NetLogEntry* entry =
      FindEntryByType(entries, net::NetLogEventType::CORS_PREFLIGHT_ERROR);
  EXPECT_THAT(entry->params.FindString("error"), Pointee(Eq("ERR_FAILED")));
  EXPECT_THAT(entry->params.FindInt("cors-error"),
              Optional(Eq(static_cast<int>(
                  mojom::CorsError::kPreflightMissingAllowOriginHeader))));
  EXPECT_THAT(entry->params.FindString("failed-parameter"), IsNull());
}

TEST_F(CorsURLLoaderTest, NetLogPreflightMethodDisallowed) {
  auto initiator = url::Origin::Create(GURL("https://foo.example"));
  ResetFactory(initiator, OriginatingProcessId::browser());

  ResourceRequest request;
  request.method = "PUT";
  request.mode = mojom::RequestMode::kCors;
  request.url = GURL("https://example.com/");
  request.request_initiator = initiator;

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();
  NotifyLoaderClientOnReceiveResponse({
      {"Access-Control-Allow-Origin", "https://foo.example"},
      {"Access-Control-Allow-Methods", "GET"},
      {"Access-Control-Allow-Credentials", "true"},
  });
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  std::vector<net::NetLogEntry> entries = GetEntries();
  std::vector<net::NetLogEventType> types = GetTypesOfNetLogEntries(entries);
  ASSERT_THAT(types,
              Contains(net::NetLogEventType::CORS_PREFLIGHT_RESULT).Times(1));
  ASSERT_THAT(types,
              Contains(net::NetLogEventType::CORS_PREFLIGHT_ERROR).Times(1));

  const net::NetLogEntry* entry =
      FindEntryByType(entries, net::NetLogEventType::CORS_PREFLIGHT_RESULT);
  EXPECT_THAT(entry->params.FindString("access-control-allow-methods"),
              Pointee(Eq("GET")));

  entry = FindEntryByType(entries, net::NetLogEventType::CORS_PREFLIGHT_ERROR);
  EXPECT_THAT(entry->params.FindString("error"), Pointee(Eq("ERR_FAILED")));
  EXPECT_THAT(entry->params.FindInt("cors-error"),
              Optional(Eq(static_cast<int>(
                  mojom::CorsError::kMethodDisallowedByPreflightResponse))));
  EXPECT_THAT(entry->params.FindString("failed-parameter"), Pointee(Eq("PUT")));
}

TEST_F(CorsURLLoaderTest, NetLogPreflightNetError) {
  auto initiator = url::Origin::Create(GURL("https://foo.example"));
  ResetFactory(initiator, OriginatingProcessId::browser());

  ResourceRequest request;
  request.method = "PUT";
  request.mode = mojom::RequestMode::kCors;
  request.url = GURL("https://example.com/");
  request.request_initiator = initiator;

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();
  NotifyLoaderClientOnComplete(net::ERR_INVALID_ARGUMENT);
  RunUntilComplete();

  std::vector<net::NetLogEntry> entries = GetEntries();
  const auto type = net::NetLogEventType::CORS_PREFLIGHT_ERROR;
  ASSERT_THAT(GetTypesOfNetLogEntries(entries), Contains(type).Times(1));

  const net::NetLogEntry* entry = FindEntryByType(entries, type);
  EXPECT_THAT(entry->params.FindString("error"),
              Pointee(Eq("ERR_INVALID_ARGUMENT")));
  EXPECT_THAT(entry->params.FindInt("cors-error"), Eq(std::nullopt));
  EXPECT_THAT(entry->params.FindString("failed-parameter"), IsNull());
}

TEST_F(CorsURLLoaderTest, PreflightMissingAllowOrigin) {
  auto initiator = url::Origin::Create(GURL("https://foo.example"));
  ResetFactory(initiator, OriginatingProcessId::browser());

  ResourceRequest request;
  request.method = "PUT";
  request.mode = mojom::RequestMode::kCors;
  request.url = GURL("https://example.com/");
  request.request_initiator = initiator;

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();
  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_EQ(client().completion_status().error_code, net::ERR_FAILED);
  EXPECT_THAT(client().completion_status().cors_error_status,
              Optional(CorsErrorStatus(
                  mojom::CorsError::kPreflightMissingAllowOriginHeader)));
}

TEST_F(CorsURLLoaderTest, PreflightInterventionHeader) {
  auto initiator = url::Origin::Create(GURL("https://foo.example"));
  ResetFactory(initiator, kRendererProcessId);

  ResourceRequest request;
  request.method = "GET";
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.url = GURL("https://example.com/");
  request.request_initiator = initiator;
  request.headers.SetHeader("Intervention",
                            "<https://example.com>; level=\"warning\"");

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, GURL("https://example.com/"));
  EXPECT_EQ(GetRequest().method, "OPTIONS");
  EXPECT_THAT(GetRequest().headers.GetHeader("access-control-request-headers"),
              Optional(std::string("intervention")));

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://foo.example"},
       {"Access-Control-Allow-Headers", "intervention"}});
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_EQ(2, num_created_loaders());
  EXPECT_EQ(GetRequest().url, GURL("https://example.com/"));
  EXPECT_EQ(GetRequest().method, "GET");
  EXPECT_THAT(
      GetRequest().headers.GetHeader("Intervention"),
      Optional(std::string("<https://example.com>; level=\"warning\"")));

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://foo.example"}});
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_THAT(client().completion_status().error_code, net::test::IsOk());
}

TEST_F(CorsURLLoaderTest, PreflightInterventionHeaderDisallowedByServer) {
  auto initiator = url::Origin::Create(GURL("https://foo.example"));
  ResetFactory(initiator, kRendererProcessId);

  ResourceRequest request;
  request.method = "GET";
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.url = GURL("https://example.com/");
  request.request_initiator = initiator;
  request.headers.SetHeader("Intervention",
                            "<https://example.com>; level=\"warning\"");

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, GURL("https://example.com/"));
  EXPECT_EQ(GetRequest().method, "OPTIONS");
  EXPECT_THAT(GetRequest().headers.GetHeader("access-control-request-headers"),
              Optional(std::string("intervention")));

  // Preflight response omits "Intervention" from Access-Control-Allow-Headers.
  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://foo.example"}});
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_FALSE(client().has_received_response());
  EXPECT_THAT(client().completion_status().error_code,
              net::test::IsError(net::ERR_FAILED));
  EXPECT_THAT(client().completion_status().cors_error_status,
              Optional(CorsErrorStatus(
                  mojom::CorsError::kHeaderDisallowedByPreflightResponse,
                  /*failed_parameter=*/"intervention")));
}

TEST_F(CorsURLLoaderTest, NoPreflightInterventionHeaderWithKillSwitch) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kDisallowInterventionInCorsSafelistedHeaders);

  auto initiator = url::Origin::Create(GURL("https://foo.example"));
  ResetFactory(initiator, kRendererProcessId);

  ResourceRequest request;
  request.method = "GET";
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.url = GURL("https://example.com/");
  request.request_initiator = initiator;
  request.headers.SetHeader("Intervention",
                            "<https://example.com>; level=\"warning\"");

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, GURL("https://example.com/"));
  EXPECT_EQ(GetRequest().method, "GET");
  EXPECT_THAT(
      GetRequest().headers.GetHeader("Intervention"),
      Optional(std::string("<https://example.com>; level=\"warning\"")));

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://foo.example"}});
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_THAT(client().completion_status().error_code, net::test::IsOk());
}

TEST_F(CorsURLLoaderTest, NonBrowserNavigationRedirect) {
  BadMessageTestHelper bad_message_helper;

  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  const GURL new_url("https://example.com/bar.png");

  CreateLoaderAndStart(origin, url, mojom::RequestMode::kNavigate,
                       mojom::RedirectMode::kManual,
                       mojom::CredentialsMode::kInclude);
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);
  EXPECT_EQ(GetRequest().method, "GET");

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url));
  RunUntilRedirectReceived();

  EXPECT_TRUE(IsNetworkLoaderStarted());
  EXPECT_FALSE(client().has_received_completion());
  EXPECT_FALSE(client().has_received_response());
  EXPECT_TRUE(client().has_received_redirect());

  FollowRedirect();

  RunUntilComplete();
  EXPECT_THAT(bad_message_helper.bad_message_reports(),
              ElementsAre("CorsURLLoader: navigate from non-browser-process "
                          "should not call FollowRedirect"));
}

// Test that in manual redirect mode with empty destination (i.e., fetch()),
// non-HTTP(S) redirect URLs are censored to "data:," for security.
TEST_F(CorsURLLoaderTest, ManualRedirectCensorsUnsafeSchemes) {
  struct TestCase {
    std::string_view redirect_url;
    std::string_view expected_url;
  };
  static constexpr TestCase kTestCases[] = {
      // HTTP(S) URLs pass through unchanged.
      {"https://other.example.com/bar.png",
       "https://other.example.com/bar.png"},
      {"http://other.example.com/bar.png", "http://other.example.com/bar.png"},
      // All non-HTTP(S) URLs are censored to "data:," for security.
      {"data:text/html,hello", "data:,"},
      {"file:///etc/passwd", "data:,"},
      {"javascript:alert(1)", "data:,"},
  };

  const GURL origin_url("https://example.com");
  const url::Origin origin = url::Origin::Create(origin_url);
  const GURL url("https://example.com/foo.png");

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.redirect_url);
    ResetFactory(origin, kRendererProcessId);

    ResourceRequest request;
    request.url = url;
    request.request_initiator = origin;
    request.mode = mojom::RequestMode::kCors;
    request.redirect_mode = mojom::RedirectMode::kManual;
    // destination defaults to kEmpty, which identifies this as a fetch() call.
    // This triggers URL censoring for non-HTTP(S) redirects.
    CreateLoaderAndStart(request);
    RunUntilCreateLoaderAndStartCalled();

    NotifyLoaderClientOnReceiveRedirect(
        CreateRedirectInfo(302, "GET", GURL(test_case.redirect_url)));
    RunUntilRedirectReceived();

    EXPECT_TRUE(client().has_received_redirect());
    EXPECT_EQ(client().redirect_info().new_url, GURL(test_case.expected_url));
    ClearHasReceivedRedirect();
  }
}

// Test that manual redirect mode with non-empty destination (i.e., navigations)
// does NOT censor URLs.
// Note: In practice, URLRequest would reject a redirect to file:// before
// reaching CorsURLLoader. This test exercises the CorsURLLoader code path
// in isolation to verify it doesn't incorrectly apply censoring.
TEST_F(CorsURLLoaderTest, ManualRedirectWithoutFlagDoesNotCensor) {
  const GURL url("https://example.com/foo.png");
  const GURL file_redirect("file:///etc/passwd");

  ResetFactory(std::nullopt, OriginatingProcessId::browser());

  ResourceRequest request;
  request.url = url;
  request.request_initiator = std::nullopt;
  request.mode = mojom::RequestMode::kNavigate;
  request.redirect_mode = mojom::RedirectMode::kManual;
  request.destination = mojom::RequestDestination::kDocument;
  request.navigation_redirect_chain.push_back(request.url);
  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(302, "GET", file_redirect));
  RunUntilRedirectReceived();

  EXPECT_TRUE(client().has_received_redirect());
  // With non-empty destination (navigation), URL should NOT be censored.
  EXPECT_EQ(client().redirect_info().new_url, file_redirect);
}

// Test that service worker pass-through navigations (renderer process with
// kNavigate mode and kManual redirect) DO censor non-HTTP(S) redirect URLs.
// This prevents a compromised renderer from observing unsafe redirect targets
// via the IPC redirect info.
TEST_F(CorsURLLoaderTest,
       ManualRedirectCensorsUnsafeSchemesForServiceWorkerNavigation) {
  const GURL url("https://example.com/page");
  const url::Origin origin = url::Origin::Create(url);

  struct TestCase {
    std::string_view redirect_url;
    std::string_view expected_url;
  };
  static constexpr TestCase kTestCases[] = {
      // HTTP(S) URLs pass through unchanged.
      {"https://other.example.com/page2", "https://other.example.com/page2"},
      {"http://other.example.com/page2", "http://other.example.com/page2"},
      // Non-HTTP(S) URLs are censored to "data:," for security.
      {"data:text/html,hello", "data:,"},
      {"file:///etc/passwd", "data:,"},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.redirect_url);
    // Use renderer process ID to simulate a service worker pass-through.
    ResetFactory(origin, kRendererProcessId);

    ResourceRequest request;
    request.url = url;
    request.request_initiator = origin;
    request.mode = mojom::RequestMode::kNavigate;
    request.redirect_mode = mojom::RedirectMode::kManual;
    request.destination = mojom::RequestDestination::kEmpty;
    request.original_destination = mojom::RequestDestination::kDocument;
    request.navigation_redirect_chain.push_back(request.url);
    CreateLoaderAndStart(request);
    RunUntilCreateLoaderAndStartCalled();

    NotifyLoaderClientOnReceiveRedirect(
        CreateRedirectInfo(302, "GET", GURL(test_case.redirect_url)));
    RunUntilRedirectReceived();

    EXPECT_TRUE(client().has_received_redirect());
    EXPECT_EQ(client().redirect_info().new_url, GURL(test_case.expected_url));
    ClearHasReceivedRedirect();
  }
}

class StorageAccessHeadersCorsURLLoaderTest : public CorsURLLoaderTest {
 public:
  StorageAccessHeadersCorsURLLoaderTest() : CorsURLLoaderTest() {
    feature_list_.InitWithFeatures(
        {// TODO(crbug.com/382291442): Remove features when launched.
         network::features::kPopulatePermissionsPolicyOnRequest,
         network::features::kStorageAccessHeadersRespectPermissionsPolicy},
        {});

    ResetFactoryParams factory_params;
    factory_params.is_trusted = true;
    ResetFactory(kInitiator, kRendererProcessId, factory_params);
  }

  std::optional<net::cookie_util::StorageAccessStatus>
  ComputeStorageAccessStatus(
      const ResourceRequest& request,
      bool factory_is_storage_access_potentially_allowed = true) {
    const bool is_storage_access_potentially_allowed =
        url_loader_util::IsStorageAccessPotentiallyAllowed(
            factory_is_storage_access_potentially_allowed, request);
    return network_context()
        ->cookie_manager()
        ->cookie_settings()
        .GetStorageAccessStatus(
            request.url, request.site_for_cookies,
            request.trusted_params->isolation_info.top_frame_origin(),
            url_loader_util::CalculateCookieSettingOverrides(
                /*factory_overrides=*/net::CookieSettingOverrides(),
                /*devtools_overrides=*/net::CookieSettingOverrides(), request,
                is_storage_access_potentially_allowed),
            /*cookie_partition_key=*/std::nullopt, request.permissions_policy,
            is_storage_access_potentially_allowed);
  }

  ResourceRequest CreateNoCorsResourceRequest(
      const GURL& url,
      const url::Origin& top_frame_origin,
      base::optional_ref<const url::Origin> initiator =
          base::optional_ref<const url::Origin>(std::nullopt)) const {
    const url::Origin url_origin = url::Origin::Create(url);

    net::SiteForCookies site_for_cookies = net::SiteForCookies::FromUrl(url);
    site_for_cookies.CompareWithFrameTreeOriginAndRevise(top_frame_origin);

    ResourceRequest request;
    request.mode = mojom::RequestMode::kNoCors;
    request.credentials_mode = mojom::CredentialsMode::kInclude;
    request.method = "GET";
    request.site_for_cookies = site_for_cookies;
    request.url = url;
    request.permissions_policy = *PermissionsPolicy::CreateFromParentPolicy(
        /*parent_policy=*/nullptr,
        /*header_policy=*/
        {{{mojom::PermissionsPolicyFeature::kStorageAccessAPI,
           /*allowed_origins=*/{},
           /*self_if_matches=*/std::nullopt,
           /*matches_all_origins=*/true,
           /*matches_opaque_src=*/false}}},
        /*container_policy=*/{}, url::Origin::Create(url));
    request.request_initiator =
        initiator.has_value() ? initiator.value() : kInitiator;
    request.trusted_params = ResourceRequest::TrustedParams();

    // From a privacy and security standpoint, there are three parties
    // represented here: the top-level origin, the request destination's origin,
    // and the initiator origin. The initiator origin may not be the same as the
    // request destination's origin (especially if the request destination is
    // under attack via CSRF or similar), so we ensure that the SUT does not
    // conflate the three parties by supplying different origins for each one.
    request.trusted_params->isolation_info = net::IsolationInfo::Create(
        net::IsolationInfo::RequestType::kOther, top_frame_origin, url_origin,
        request.site_for_cookies);
    return request;
  }

  void CreateLoaderAndRunToSuccessfulCompletion(
      const ResourceRequest& request) {
    CreateLoaderAndStart(request);
    RunUntilCreateLoaderAndStartCalled();

    NotifyLoaderClientOnReceiveResponse();
    NotifyLoaderClientOnComplete(net::OK);

    RunUntilComplete();

    ASSERT_FALSE(client().has_received_redirect());
    ASSERT_TRUE(client().has_received_response());
    ASSERT_TRUE(client().has_received_completion());
    ASSERT_EQ(net::OK, client().completion_status().error_code);
  }

 protected:
  const url::Origin kInitiator =
      url::Origin::Create(GURL("https://origin.com"));
  const GURL kUrl = GURL("https://example.com/foo.png");
  const url::Origin kTopFrameOrigin =
      url::Origin::Create(GURL("https://top.com"));

  base::test::ScopedFeatureList feature_list_;
};

TEST_F(StorageAccessHeadersCorsURLLoaderTest, OmitsOriginWhenStatusIsOmitted) {
  ResourceRequest request = CreateNoCorsResourceRequest(
      kUrl, /*top_frame_origin=*/url::Origin::Create(kUrl));

  // The status is nullopt because this isn't a cross-site context.
  network_context()->cookie_manager()->BlockThirdPartyCookies(true);
  ASSERT_EQ(ComputeStorageAccessStatus(request), std::nullopt);

  CreateLoaderAndRunToSuccessfulCompletion(request);

  EXPECT_FALSE(
      GetRequest().headers.HasHeader(net::HttpRequestHeaders::kOrigin));
}

TEST_F(StorageAccessHeadersCorsURLLoaderTest, OmitsOriginWhenStatusIsNone) {
  ResourceRequest request = CreateNoCorsResourceRequest(kUrl, kTopFrameOrigin);

  network_context()->cookie_manager()->BlockThirdPartyCookies(true);
  // The status is "none" because cross-site cookies are blocked.
  ASSERT_EQ(ComputeStorageAccessStatus(request),
            net::cookie_util::StorageAccessStatus::kNone);

  CreateLoaderAndRunToSuccessfulCompletion(request);

  EXPECT_FALSE(
      GetRequest().headers.HasHeader(net::HttpRequestHeaders::kOrigin));
}

TEST_F(StorageAccessHeadersCorsURLLoaderTest,
       IncludesOriginWhenStatusIsInactive) {
  network_context()->cookie_manager()->BlockThirdPartyCookies(true);
  base::test::TestFuture<void> future;
  network_context()->cookie_manager()->SetContentSettings(
      ContentSettingsType::STORAGE_ACCESS,
      {
          ContentSettingPatternSource(
              ContentSettingsPattern::FromURLToSchemefulSitePattern(kUrl),
              ContentSettingsPattern::FromURLToSchemefulSitePattern(
                  kTopFrameOrigin.GetURL()),
              base::Value(ContentSetting::CONTENT_SETTING_ALLOW),
              content_settings::ProviderType::kDefaultProvider,
              /*incognito=*/false),
      },
      future.GetCallback());
  ASSERT_TRUE(future.Wait());

  ResourceRequest request = CreateNoCorsResourceRequest(kUrl, kTopFrameOrigin);

  // The status is inactive because this is a cross-site context and cross-site
  // cookies are blocked, but there's a matching STORAGE_ACCESS grant that could
  // allow access.
  ASSERT_EQ(ComputeStorageAccessStatus(request),
            net::cookie_util::StorageAccessStatus::kInactive);

  CreateLoaderAndRunToSuccessfulCompletion(request);

  EXPECT_EQ(GetRequest().headers.GetHeader(net::HttpRequestHeaders::kOrigin),
            "https://origin.com");
}

// Regression test for https://crbug.com/371011222. This sends a request that
// would have "Sec-Fetch-Storage-Access: inactive", and therefore include an
// "Origin" header (to allow for safe upgrades to "active"), if the
// ResourceRequest's StorageAccessApiStatus weren't taken into account. However,
// its status of kAccessViaAPI means that the "Sec-Fetch-Storage-Access" value
// should be "active", and thus no Origin header should be sent. These tests
// mock out lower layers (including URLLoader and URLRequest) which add the
// "Sec-Fetch-Storage-Access" header, so this test only checks that there's no
// "Origin" header.
TEST_F(StorageAccessHeadersCorsURLLoaderTest,
       ResourceRequestParamsActivateAccess) {
  ResetFactoryParams factory_params;
  factory_params.is_trusted = true;
  url::Origin initiator = url::Origin::Create(kUrl);
  ResetFactory(initiator, kRendererProcessId, factory_params);
  network_context()->cookie_manager()->BlockThirdPartyCookies(true);
  base::test::TestFuture<void> future;
  network_context()->cookie_manager()->SetContentSettings(
      ContentSettingsType::STORAGE_ACCESS,
      {
          ContentSettingPatternSource(
              ContentSettingsPattern::FromURLToSchemefulSitePattern(kUrl),
              ContentSettingsPattern::FromURLToSchemefulSitePattern(
                  kTopFrameOrigin.GetURL()),
              base::Value(ContentSetting::CONTENT_SETTING_ALLOW),
              content_settings::ProviderType::kDefaultProvider,
              /*incognito=*/false),
      },
      future.GetCallback());
  ASSERT_TRUE(future.Wait());

  ResourceRequest request =
      CreateNoCorsResourceRequest(kUrl, kTopFrameOrigin, initiator);
  request.storage_access_api_status =
      net::StorageAccessApiStatus::kAccessViaAPI;

  // The status is active because this is a cross-site context, cross-site
  // cookies are blocked, there's a matching STORAGE_ACCESS grant that could
  // allow access, the caller is opting to use that permission via
  // `storage_access_api_status`, *and* the request initiator is same-origin
  // with the target URL.
  ASSERT_EQ(ComputeStorageAccessStatus(request),
            net::cookie_util::StorageAccessStatus::kActive);

  CreateLoaderAndRunToSuccessfulCompletion(request);

  EXPECT_FALSE(
      GetRequest().headers.GetHeader(net::HttpRequestHeaders::kOrigin));
}

TEST_F(StorageAccessHeadersCorsURLLoaderTest, OmitsOriginWhenStatusIsActive) {
  ResourceRequest request = CreateNoCorsResourceRequest(kUrl, kTopFrameOrigin);

  // The status is active because this is a cross-site context, but cross-site
  // cookies aren't blocked.
  ASSERT_EQ(ComputeStorageAccessStatus(request),
            net::cookie_util::StorageAccessStatus::kActive);

  CreateLoaderAndRunToSuccessfulCompletion(request);

  EXPECT_FALSE(
      GetRequest().headers.HasHeader(net::HttpRequestHeaders::kOrigin));
}

TEST_F(StorageAccessHeadersCorsURLLoaderTest,
       OmitsOriginWhenRestrictedDespiteGrant) {
  network_context()->cookie_manager()->BlockThirdPartyCookies(true);
  base::test::TestFuture<void> future;
  network_context()->cookie_manager()->SetContentSettings(
      ContentSettingsType::STORAGE_ACCESS,
      {
          ContentSettingPatternSource(
              ContentSettingsPattern::FromURLToSchemefulSitePattern(kUrl),
              ContentSettingsPattern::FromURLToSchemefulSitePattern(
                  kTopFrameOrigin.GetURL()),
              base::Value(ContentSetting::CONTENT_SETTING_ALLOW),
              content_settings::ProviderType::kDefaultProvider,
              /*incognito=*/false),
      },
      future.GetCallback());
  ASSERT_TRUE(future.Wait());

  // Restricted via per-request `trusted_params`.
  {
    ResourceRequest request =
        CreateNoCorsResourceRequest(kUrl, kTopFrameOrigin);
    request.trusted_params->is_storage_access_potentially_allowed = false;

    ASSERT_EQ(ComputeStorageAccessStatus(request),
              net::cookie_util::StorageAccessStatus::kNone);

    CreateLoaderAndRunToSuccessfulCompletion(request);

    EXPECT_FALSE(
        GetRequest().headers.HasHeader(net::HttpRequestHeaders::kOrigin));
  }

  // Restricted via `URLLoaderFactoryParams`.
  {
    ResetFactoryParams factory_params;
    factory_params.is_trusted = true;
    factory_params.is_storage_access_potentially_allowed = false;
    ResetFactory(kInitiator, kRendererProcessId, factory_params);

    ResourceRequest request =
        CreateNoCorsResourceRequest(kUrl, kTopFrameOrigin);

    ASSERT_EQ(
        ComputeStorageAccessStatus(
            request, /*factory_is_storage_access_potentially_allowed=*/false),
        net::cookie_util::StorageAccessStatus::kNone);

    CreateLoaderAndRunToSuccessfulCompletion(request);

    EXPECT_FALSE(
        GetRequest().headers.HasHeader(net::HttpRequestHeaders::kOrigin));
  }
}

class RedirectCorsURLLoaderTest : public CorsURLLoaderTest,
                                  public testing::WithParamInterface<bool> {
 public:
  void SetUp() override {
    CorsURLLoaderTest::SetUp();
    if (GetParam()) {
      scoped_feature_list_.InitAndEnableFeature(
          features::kAvoidCorsURLLoaderRestartOnRedirect);
    } else {
      scoped_feature_list_.InitAndDisableFeature(
          features::kAvoidCorsURLLoaderRestartOnRedirect);
    }
  }

 protected:
  void VerifyUpdateRequestForRedirect(int status_code,
                                      const std::string& method) {
    const GURL origin("https://example.com");
    const GURL url("https://example.com/foo.json");
    const GURL new_url("https://other.example.com/foo.json");

    ResourceRequest request;
    request.mode = mojom::RequestMode::kCors;
    request.credentials_mode = mojom::CredentialsMode::kOmit;
    request.method = method;
    request.url = url;
    request.request_initiator = url::Origin::Create(origin);
    request.referrer = url;
    request.headers.SetHeader("Content-Type", "application/json");
    request.headers.SetHeader("Content-Encoding", "gzip");
    request.headers.SetHeader("Content-Language", "en-US");
    request.headers.SetHeader("Content-Location", new_url.spec());
    request.request_body = new network::ResourceRequestBody();

    CreateLoaderAndStart(request);
    RunUntilCreateLoaderAndStartCalled();

    EXPECT_EQ(1, num_created_loaders());
    EXPECT_EQ(url, GetRequest().url);
    EXPECT_EQ(method, GetRequest().method);
    EXPECT_EQ(url, GetRequest().referrer);
    EXPECT_EQ("application/json",
              GetRequest().headers.GetHeader("Content-Type"));
    EXPECT_EQ("gzip", GetRequest().headers.GetHeader("Content-Encoding"));
    EXPECT_EQ("en-US", GetRequest().headers.GetHeader("Content-Language"));
    EXPECT_EQ(new_url.spec(),
              GetRequest().headers.GetHeader("Content-Location"));
    EXPECT_NE(nullptr, GetRequest().request_body);

    NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(
        status_code, "GET", new_url, "https://other.example.com",
        net::ReferrerPolicy::ORIGIN_ONLY_ON_TRANSITION_CROSS_ORIGIN));
    RunUntilRedirectReceived();

    EXPECT_TRUE(IsNetworkLoaderStarted());
    EXPECT_FALSE(client().has_received_completion());
    EXPECT_FALSE(client().has_received_response());
    EXPECT_TRUE(client().has_received_redirect());

    ClearHasReceivedRedirect();
    FollowRedirect();

    if (base::FeatureList::IsEnabled(
            features::kAvoidCorsURLLoaderRestartOnRedirect)) {
      ASSERT_TRUE(base::test::RunUntil([&] {
        return current_loader() && current_loader()->follow_redirect_called();
      }));
      EXPECT_EQ(1, num_created_loaders());
      ASSERT_NE(nullptr, current_loader());
      EXPECT_TRUE(current_loader()->follow_redirect_called());
      EXPECT_EQ(
          "https://example.com",
          current_loader()
              ->last_headers_update_params()
              .modified_headers.GetHeader(net::HttpRequestHeaders::kOrigin));
    } else {
      RunUntilCreateLoaderAndStartCalled();
      EXPECT_EQ(2, num_created_loaders());
      EXPECT_EQ(new_url, GetRequest().url);
      EXPECT_EQ("GET", GetRequest().method);
      EXPECT_EQ(GURL("https://other.example.com"), GetRequest().referrer);
      EXPECT_EQ(net::ReferrerPolicy::ORIGIN_ONLY_ON_TRANSITION_CROSS_ORIGIN,
                GetRequest().referrer_policy);
      EXPECT_FALSE(GetRequest().headers.HasHeader("Content-Type"));
      EXPECT_FALSE(GetRequest().headers.HasHeader("Content-Encoding"));
      EXPECT_FALSE(GetRequest().headers.HasHeader("Content-Language"));
      EXPECT_FALSE(GetRequest().headers.HasHeader("Content-Location"));
      EXPECT_EQ(nullptr, GetRequest().request_body);
    }

    NotifyLoaderClientOnReceiveResponse(
        {{"Access-Control-Allow-Origin", "https://example.com"}});
    NotifyLoaderClientOnComplete(net::OK);
    RunUntilComplete();

    EXPECT_FALSE(client().has_received_redirect());
    EXPECT_TRUE(client().has_received_response());
    EXPECT_TRUE(client().has_received_completion());
    EXPECT_EQ(net::OK, client().completion_status().error_code);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_P(RedirectCorsURLLoaderTest, UpdateRequestFor301PostRedirect) {
  VerifyUpdateRequestForRedirect(301, "POST");
}

TEST_P(RedirectCorsURLLoaderTest, UpdateRequestFor302PostRedirect) {
  VerifyUpdateRequestForRedirect(302, "POST");
}

TEST_P(RedirectCorsURLLoaderTest, UpdateRequestFor303Redirect) {
  VerifyUpdateRequestForRedirect(303, "FOO");
}

INSTANTIATE_TEST_SUITE_P(All, RedirectCorsURLLoaderTest, testing::Bool());

TEST_F(
    CorsURLLoaderTest,
    ConditionalHeaderWithoutRevalidationMetadataRequiresPreflightAndCorsCheck) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/secret");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = "GET";
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.headers.SetHeader("If-None-Match", "\"spoofed-etag\"");

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  // Raw conditional header without structured revalidation metadata is not
  // safelisted and must trigger a CORS preflight.
  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().method, "OPTIONS");
  EXPECT_EQ(GetRequest().headers.GetHeader("access-control-request-headers"),
            "if-none-match");

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://example.com"},
       {"Access-Control-Allow-Headers", "if-none-match"}});
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_EQ(2, num_created_loaders());
  EXPECT_EQ(GetRequest().method, "GET");

  // 304 response without Access-Control-Allow-Origin must still fail CORS check
  // because the request has no structured revalidation metadata.
  NotifyLoaderClientOnReceiveResponse(304, {});
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_FAILED, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, SameOriginCredentialsDroppedOnCrossOriginRedirect) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  const GURL new_url("https://other.example.com/bar.png");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kSameOrigin;
  request.method = "GET";
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(url, GetRequest().url);
  EXPECT_EQ(mojom::CredentialsMode::kSameOrigin, GetRequest().credentials_mode);

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(302, "GET", new_url));
  RunUntilRedirectReceived();

  EXPECT_TRUE(client().has_received_redirect());
  ClearHasReceivedRedirect();

  FollowRedirect();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return first_loader() && first_loader()->follow_redirect_called();
  }));

  // Handled in-place by the existing network loader without restart.
  EXPECT_EQ(1, num_created_loaders());
  ASSERT_NE(nullptr, first_loader());
  EXPECT_TRUE(first_loader()->follow_redirect_called());

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

TEST_P(ParameterizedCorsURLLoaderTest,
       SameOriginToCrossOriginRedirectWithPreflight) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  const GURL new_url("https://other.example.com/bar.png");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = "GET";
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.headers.SetHeader("X-Custom-Header", "custom-value");

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  // Same-origin request with custom header does not need initial preflight.
  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(url, GetRequest().url);
  EXPECT_EQ("GET", GetRequest().method);

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(302, "GET", new_url));
  RunUntilRedirectReceived();

  EXPECT_TRUE(client().has_received_redirect());
  ClearHasReceivedRedirect();

  FollowRedirect();
  RunUntilCreateLoaderAndStartCalled();

  // Preflight request to the cross-origin redirect destination.
  EXPECT_EQ(2, num_created_loaders());
  EXPECT_EQ(new_url, GetRequest().url);
  EXPECT_EQ("OPTIONS", GetRequest().method);

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://example.com"},
       {"Access-Control-Allow-Headers", "X-Custom-Header"}});
  NotifyLoaderClientOnComplete(net::OK);

  if (IsAvoidCorsURLLoaderRestartOnRedirectEnabled()) {
    ASSERT_TRUE(base::test::RunUntil([&] {
      return first_loader() && first_loader()->follow_redirect_count() == 1;
    }));

    // When preflight succeeds, in-place FollowRedirect is called on the existing
    // main loader, so no third loader is created.
    EXPECT_EQ(2, num_created_loaders());
    ASSERT_NE(nullptr, first_loader());
    EXPECT_EQ(1u, first_loader()->follow_redirect_count());
    EXPECT_EQ(
        "https://example.com",
        first_loader()->last_headers_update_params().modified_headers.GetHeader(
            net::HttpRequestHeaders::kOrigin));
  } else {
    RunUntilCreateLoaderAndStartCalled();
    // Legacy restart creates a third loader via StartRequest().
    EXPECT_EQ(3, num_created_loaders());
    EXPECT_EQ(new_url, GetRequest().url);
    EXPECT_EQ("GET", GetRequest().method);
    ASSERT_TRUE(GetRequest().request_initiator);
    EXPECT_EQ(GetRequest().request_initiator->Serialize(),
              "https://example.com");
  }

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest,
       CrossOriginToAnotherCrossOriginRedirect_PreflightFails) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");
  const GURL new_url("https://other2.example.com/bar.png");

  ResourceRequest original_request;
  original_request.mode = mojom::RequestMode::kCors;
  original_request.credentials_mode = mojom::CredentialsMode::kOmit;
  original_request.method = "PATCH";
  original_request.url = url;
  original_request.request_initiator = url::Origin::Create(origin);
  CreateLoaderAndStart(original_request);
  RunUntilCreateLoaderAndStartCalled();

  // Preflight for first request.
  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);
  EXPECT_EQ(GetRequest().method, "OPTIONS");

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://example.com"},
       {"Access-Control-Allow-Methods", "PATCH"}});
  RunUntilCreateLoaderAndStartCalled();

  // Actual request.
  EXPECT_EQ(2, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);
  EXPECT_EQ(GetRequest().method, "PATCH");

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "PATCH", new_url),
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  RunUntilRedirectReceived();
  EXPECT_TRUE(client().has_received_redirect());

  ClearHasReceivedRedirect();
  FollowRedirect();
  RunUntilCreateLoaderAndStartCalled();

  // Second preflight for redirected URL.
  EXPECT_EQ(3, num_created_loaders());
  EXPECT_EQ(GetRequest().url, new_url);
  EXPECT_EQ(GetRequest().method, "OPTIONS");

  // Preflight fails because Access-Control-Allow-Origin header is missing.
  NotifyLoaderClientOnReceiveResponse(403, {});
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_FALSE(client().has_received_response());
  ASSERT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_FAILED, client().completion_status().error_code);
  ASSERT_TRUE(client().completion_status().cors_error_status);
  EXPECT_EQ(mojom::CorsError::kPreflightMissingAllowOriginHeader,
            client().completion_status().cors_error_status->cors_error);
  ASSERT_NE(nullptr, loader(1));
  EXPECT_FALSE(loader(1)->follow_redirect_called());
}

TEST_F(CorsURLLoaderTest, DisconnectWhileRedirectPreflightInProgress) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  const GURL new_url("https://other.example.com/bar.png");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = "GET";
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.headers.SetHeader("X-Custom-Header", "custom-value");

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_EQ(1, num_created_loaders());

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(302, "GET", new_url));
  RunUntilRedirectReceived();

  ClearHasReceivedRedirect();
  FollowRedirect();
  RunUntilCreateLoaderAndStartCalled();

  // Redirect preflight is in flight.
  EXPECT_EQ(2, num_created_loaders());

  // Simulate network loader disconnecting while redirect preflight is in
  // progress.
  ResetLoaderClientRemoteAt(0);
  RunUntilComplete();

  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_ABORTED, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, AbortWhilePreflightInProgressCancelsPreflight) {
  const GURL origin("https://example.com");
  const GURL url("https://other.example.com/foo.png");

  ResetFactoryParams factory_params;
  factory_params.is_trusted = true;
  ResetFactory(url::Origin::Create(origin), kRendererProcessId, factory_params);

  MockDevToolsObserver devtools_observer;

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = "GET";
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.headers.SetHeader("X-Custom-Header", "custom-value");
  request.devtools_request_id = "devtools";
  request.trusted_params = ResourceRequest::TrustedParams();
  request.trusted_params->devtools_observer = devtools_observer.Bind();

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_EQ(1, num_created_loaders());
  EXPECT_EQ(GetRequest().url, url);
  EXPECT_EQ(GetRequest().method, "OPTIONS");
  EXPECT_EQ(1u,
            network_context()->GetLoaderCountForTesting(kRendererProcessId));

  ResetURLLoader();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return network_context()->GetLoaderCountForTesting(kRendererProcessId) ==
               0u &&
           devtools_observer.preflight_status().has_value();
  }));

  ASSERT_NE(nullptr, current_loader());
  EXPECT_TRUE(current_loader()->is_receiver_disconnected());

  EXPECT_THAT(devtools_observer.preflight_status(),
              Optional(Field(&network::URLLoaderCompletionStatus::error_code,
                             net::ERR_ABORTED)));
}

TEST_F(CorsURLLoaderTest, ChainedRedirectWithPreflights) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  const GURL hop1_url("https://cross1.example.com/hop1.png");
  const GURL hop2_url("https://cross2.example.com/hop2.png");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = "GET";
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.headers.SetHeader("X-Custom-Header", "val");

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  // Hop 0 (same-origin): loader 1.
  EXPECT_EQ(1, num_created_loaders());

  // Redirect to hop 1.
  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(302, "GET", hop1_url));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  FollowRedirect();
  RunUntilCreateLoaderAndStartCalled();

  // Hop 1 preflight: loader 2.
  EXPECT_EQ(2, num_created_loaders());
  EXPECT_EQ(hop1_url, GetRequest().url);
  EXPECT_EQ("OPTIONS", GetRequest().method);

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://example.com"},
       {"Access-Control-Allow-Headers", "X-Custom-Header"}});
  NotifyLoaderClientOnComplete(net::OK);

  // Preflight 1 completes, main loader follows redirect in-place.
  EXPECT_EQ(2, num_created_loaders());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return first_loader() && first_loader()->follow_redirect_count() == 1;
  }));
  EXPECT_EQ(
      "https://example.com",
      first_loader()->last_headers_update_params().modified_headers.GetHeader(
          net::HttpRequestHeaders::kOrigin));

  // Hop 1 redirects to Hop 2.
  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(302, "GET", hop2_url),
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  FollowRedirect();
  RunUntilCreateLoaderAndStartCalled();

  // Hop 2 preflight: loader 3.
  EXPECT_EQ(3, num_created_loaders());
  EXPECT_EQ(hop2_url, GetRequest().url);
  EXPECT_EQ("OPTIONS", GetRequest().method);

  // Origin is tainted after multi-hop cross-origin redirects.
  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "null"},
       {"Access-Control-Allow-Headers", "X-Custom-Header"}});
  NotifyLoaderClientOnComplete(net::OK);

  // Preflight 2 completes, main loader follows redirect in-place with tainted
  // origin.
  EXPECT_EQ(3, num_created_loaders());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return first_loader() && first_loader()->follow_redirect_count() == 2;
  }));
  EXPECT_EQ(
      "null",
      first_loader()->last_headers_update_params().modified_headers.GetHeader(
          net::HttpRequestHeaders::kOrigin));

  // Hop 2 responds with 200 OK.
  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "null"}});
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest,
       FollowRedirectWithCrossOriginNewUrlReportsBadMessage) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  const GURL new_url("https://other.example.com/bar.png");
  const GURL cross_origin_new_url("https://evil.com/bar.png");

  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url));
  RunUntilRedirectReceived();

  mojo::test::BadMessageObserver bad_message_observer;
  FollowRedirect(/*headers_update_params=*/{}, cross_origin_new_url);
  RunUntilComplete();

  EXPECT_EQ(
      "CorsURLLoader: cross-origin or cross-scheme new_url in FollowRedirect "
      "is not permitted",
      bad_message_observer.WaitForBadMessage());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest,
       FollowRedirectWithCrossSchemeNewUrlReportsBadMessage) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  const GURL new_url("https://other.example.com/bar.png");
  // A blob: URL whose inner origin is same-origin with `new_url`.
  const GURL cross_scheme_new_url("blob:https://other.example.com/uuid");

  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url));
  RunUntilRedirectReceived();

  mojo::test::BadMessageObserver bad_message_observer;
  FollowRedirect(/*headers_update_params=*/{}, cross_scheme_new_url);
  RunUntilComplete();

  EXPECT_EQ(
      "CorsURLLoader: cross-origin or cross-scheme new_url in FollowRedirect "
      "is not permitted",
      bad_message_observer.WaitForBadMessage());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest,
       FollowRedirectWithCredentialedNewUrlReportsBadMessage) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  const GURL new_url("https://other.example.com/bar.png");
  const GURL credentialed_new_url(
      "https://user:pass@other.example.com/bar.png");

  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url));
  RunUntilRedirectReceived();

  mojo::test::BadMessageObserver bad_message_observer;
  FollowRedirect(/*headers_update_params=*/{}, credentialed_new_url);
  RunUntilComplete();

  EXPECT_EQ(
      "CorsURLLoader: new_url with credentials in FollowRedirect is not "
      "permitted",
      bad_message_observer.WaitForBadMessage());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, BlockInvalidOriginHeaderModificationOnRedirect) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kBlockInvalidOriginHeaderModificationOnRedirect);

  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  const GURL new_url("https://other.example.com/bar.png");

  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url));
  RunUntilRedirectReceived();

  mojo::test::BadMessageObserver bad_message_observer;
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.modified_headers.SetHeader(
      net::HttpRequestHeaders::kOrigin, "https://evil.com");
  FollowRedirect(std::move(headers_update_params));
  RunUntilComplete();

  EXPECT_EQ(
      "CorsURLLoader: Invalid Origin header modification on redirect is not "
      "permitted",
      bad_message_observer.WaitForBadMessage());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_INVALID_ARGUMENT, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, NoCorsRedirectDoesNotModifyOriginHeader) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kAvoidCorsURLLoaderRestartOnRedirect);

  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  const GURL new_url("https://other.example.com/bar.png");

  CreateLoaderAndStart(origin, url, mojom::RequestMode::kNoCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url));
  RunUntilRedirectReceived();

  EXPECT_TRUE(client().has_received_redirect());
  ClearHasReceivedRedirect();
  FollowRedirect();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return first_loader() && first_loader()->follow_redirect_called();
  }));

  // For no-cors requests, CorsURLLoader::FollowRedirect must not add the Origin
  // header to modified_headers forwarded to network_loader_->FollowRedirect().
  ASSERT_TRUE(first_loader());
  EXPECT_TRUE(first_loader()->follow_redirect_called());
  EXPECT_FALSE(
      first_loader()->last_headers_update_params().modified_headers.HasHeader(
          net::HttpRequestHeaders::kOrigin));

  NotifyLoaderClientOnReceiveResponse();
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_TRUE(client().has_received_response());
  EXPECT_EQ(mojom::FetchResponseType::kOpaque,
            client().response_head()->response_type);
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, FollowRedirectWithValidSameOriginNewUrl) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kAvoidCorsURLLoaderRestartOnRedirect);

  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  const GURL new_url("https://other.example.com/bar.png");
  const GURL modified_new_url("https://other.example.com/bar2.png");

  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(301, "GET", new_url));
  RunUntilRedirectReceived();

  FollowRedirect(/*headers_update_params=*/{}, modified_new_url);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return first_loader() && first_loader()->follow_redirect_called();
  }));

  ASSERT_TRUE(first_loader());
  EXPECT_TRUE(first_loader()->follow_redirect_called());
  EXPECT_EQ(modified_new_url, first_loader()->last_new_url());

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  NotifyLoaderClientOnComplete(net::OK);
  RunUntilComplete();

  EXPECT_TRUE(client().has_received_response());
  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::OK, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest,
       DisconnectPreflightLoaderWhileRedirectPreflightInProgress) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kAvoidCorsURLLoaderRestartOnRedirect);

  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  const GURL new_url("https://other.example.com/bar.png");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = "GET";
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.headers.SetHeader("X-Custom-Header", "custom-value");

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_EQ(1, num_created_loaders());

  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(302, "GET", new_url));
  RunUntilRedirectReceived();

  ClearHasReceivedRedirect();
  FollowRedirect();
  RunUntilCreateLoaderAndStartCalled();

  // Redirect preflight is in flight.
  EXPECT_EQ(2, num_created_loaders());

  // Simulate preflight loader disconnecting while redirect preflight is in
  // progress.
  ResetLoaderClientRemoteAt(1);
  RunUntilComplete();

  EXPECT_TRUE(client().has_received_completion());
  EXPECT_EQ(net::ERR_FAILED, client().completion_status().error_code);
}

TEST_F(CorsURLLoaderTest, SameOriginRedirectToCrossOriginDisallowedByMode) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  const GURL cross_origin_url("https://other.example.com/bar.png");

  CreateLoaderAndStart(origin, url, mojom::RequestMode::kSameOrigin);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "GET", cross_origin_url));
  RunUntilRedirectReceived();

  FollowRedirect();
  RunUntilComplete();

  EXPECT_FALSE(client().has_received_response());
  EXPECT_EQ(net::ERR_FAILED, client().completion_status().error_code);
  ASSERT_TRUE(client().completion_status().cors_error_status);
  EXPECT_EQ(mojom::CorsError::kDisallowedByMode,
            client().completion_status().cors_error_status->cors_error);
}

TEST_F(CorsURLLoaderTest, RedirectToCorsDisabledSchemeFails) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kAvoidCorsURLLoaderRestartOnRedirect);

  const GURL origin("https://example.com");
  const GURL url("https://example.com/foo.png");
  const GURL disabled_scheme_url("my-scheme://other.example.com/bar.png");

  CreateLoaderAndStart(origin, url, mojom::RequestMode::kCors);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(301, "GET", disabled_scheme_url));
  RunUntilRedirectReceived();

  FollowRedirect();
  RunUntilComplete();

  EXPECT_FALSE(client().has_received_response());
  EXPECT_EQ(net::ERR_FAILED, client().completion_status().error_code);
  ASSERT_TRUE(client().completion_status().cors_error_status);
  EXPECT_EQ(mojom::CorsError::kCorsDisabledScheme,
            client().completion_status().cors_error_status->cors_error);
}

TEST_P(ParameterizedCorsURLLoaderTest,
       CrossOriginRedirectStripsAuthorizationHeader) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/start");
  const GURL cross_origin_url("https://other.example.com/target");
  const GURL return_url("https://example.com/back");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.redirect_mode = mojom::RedirectMode::kFollow;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = net::HttpRequestHeaders::kGetMethod;
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.headers.SetHeader(net::HttpRequestHeaders::kAuthorization,
                            "Bearer secret");

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();
  EXPECT_EQ(1, num_created_loaders());

  // Hop 1: origin A -> origin B strips Authorization without triggering a
  // spurious CORS preflight.
  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(302, "GET", cross_origin_url));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  FollowRedirect();

  if (IsAvoidCorsURLLoaderRestartOnRedirectEnabled()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return current_loader()->follow_redirect_count() == 1u; }));
    EXPECT_EQ(1, num_created_loaders());
    EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
                ElementsAre(net::HttpRequestHeaders::kAuthorization));
  } else {
    RunUntilCreateLoaderAndStartCalled();
    EXPECT_EQ(2, num_created_loaders());
    EXPECT_EQ(net::HttpRequestHeaders::kGetMethod, GetRequest().method);
    EXPECT_EQ(cross_origin_url, GetRequest().url);
    EXPECT_FALSE(GetRequest().headers.HasHeader(
        net::HttpRequestHeaders::kAuthorization));
  }

  // Hop 2: origin B -> origin A keeps Authorization removed.
  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(302, "GET", return_url),
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  const size_t previous_follow_count =
      current_loader()->follow_redirect_count();
  FollowRedirect();

  ASSERT_TRUE(base::test::RunUntil([&] {
    return current_loader()->follow_redirect_count() ==
           previous_follow_count + 1u;
  }));
  EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
              IsEmpty());
  EXPECT_FALSE(
      current_loader()->last_headers_update_params().modified_headers.HasHeader(
          net::HttpRequestHeaders::kAuthorization));
}

TEST_F(CorsURLLoaderTest, SameOriginRedirectPreservesAuthorizationHeader) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/start");
  const GURL same_origin_url("https://example.com/target");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kNoCors;
  request.redirect_mode = mojom::RedirectMode::kFollow;
  request.method = net::HttpRequestHeaders::kGetMethod;
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.headers.SetHeader(net::HttpRequestHeaders::kAuthorization,
                            "Bearer secret");

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(302, "GET", same_origin_url));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  FollowRedirect();

  ASSERT_TRUE(base::test::RunUntil(
      [&] { return current_loader()->follow_redirect_called(); }));
  EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
              IsEmpty());
}

TEST_P(ParameterizedCorsURLLoaderTest,
       CrossOriginRedirectAllowsModifiedAuthorizationHeader) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/start");
  const GURL cross_origin_url("https://other.example.com/target");
  const GURL third_origin_url("https://third.example.com/end");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.redirect_mode = mojom::RedirectMode::kFollow;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = net::HttpRequestHeaders::kGetMethod;
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.headers.SetHeader(net::HttpRequestHeaders::kAuthorization,
                            "Bearer old");

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();
  EXPECT_EQ(1, num_created_loaders());

  // Hop 1: replace Authorization via `modified_headers` on a cross-origin CORS
  // redirect; triggers a preflight for the replacement header.
  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(302, "GET", cross_origin_url));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();

  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.modified_headers.SetHeader(
      net::HttpRequestHeaders::kAuthorization, "Bearer new");
  FollowRedirect(std::move(headers_update_params));
  RunUntilCreateLoaderAndStartCalled();

  EXPECT_EQ(2, num_created_loaders());
  EXPECT_EQ("OPTIONS", GetRequest().method);
  EXPECT_EQ(cross_origin_url, GetRequest().url);
  EXPECT_EQ("authorization",
            GetRequest().headers.GetHeader("Access-Control-Request-Headers"));

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://example.com"},
       {"Access-Control-Allow-Headers", "authorization"}});
  NotifyLoaderClientOnComplete(net::OK);

  const TestURLLoaderFactory::TestURLLoaderImpl* active_loader = nullptr;
  if (IsAvoidCorsURLLoaderRestartOnRedirectEnabled()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return first_loader()->follow_redirect_count() == 1u; }));
    EXPECT_EQ(2, num_created_loaders());
    EXPECT_THAT(first_loader()->last_headers_update_params().removed_headers,
                ElementsAre(net::HttpRequestHeaders::kAuthorization));
    EXPECT_EQ(
        "Bearer new",
        first_loader()->last_headers_update_params().modified_headers.GetHeader(
            net::HttpRequestHeaders::kAuthorization));
    active_loader = first_loader();
  } else {
    RunUntilCreateLoaderAndStartCalled();
    EXPECT_EQ(3, num_created_loaders());
    EXPECT_EQ(net::HttpRequestHeaders::kGetMethod, GetRequest().method);
    EXPECT_EQ(cross_origin_url, GetRequest().url);
    EXPECT_EQ("Bearer new", GetRequest().headers.GetHeader(
                                net::HttpRequestHeaders::kAuthorization));
    active_loader = current_loader();
  }

  // Hop 2: redirecting cross-origin again strips the replacement Authorization
  // header without triggering a spurious preflight.
  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(302, "GET", third_origin_url),
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  const size_t previous_follow_count = active_loader->follow_redirect_count();
  FollowRedirect();

  ASSERT_TRUE(base::test::RunUntil([&] {
    return active_loader->follow_redirect_count() == previous_follow_count + 1u;
  }));
  EXPECT_THAT(active_loader->last_headers_update_params().removed_headers,
              ElementsAre(net::HttpRequestHeaders::kAuthorization));
}

TEST_P(ParameterizedCorsURLLoaderTest,
       CrossOriginRedirectWithPreflightExcludesStrippedAuthorization) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/start");
  const GURL cross_origin_url("https://other.example.com/target");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.redirect_mode = mojom::RedirectMode::kFollow;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = net::HttpRequestHeaders::kGetMethod;
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.headers.SetHeader(net::HttpRequestHeaders::kAuthorization,
                            "Bearer secret");
  request.headers.SetHeader("X-Custom-Header", "val");

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(302, "GET", cross_origin_url));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  FollowRedirect();
  RunUntilCreateLoaderAndStartCalled();

  // Preflight is still needed for `X-Custom-Header`, but omits `authorization`.
  EXPECT_EQ(2, num_created_loaders());
  EXPECT_EQ("OPTIONS", GetRequest().method);
  EXPECT_EQ("x-custom-header",
            GetRequest().headers.GetHeader("Access-Control-Request-Headers"));

  NotifyLoaderClientOnReceiveResponse(
      {{"Access-Control-Allow-Origin", "https://example.com"},
       {"Access-Control-Allow-Headers", "x-custom-header"}});
  NotifyLoaderClientOnComplete(net::OK);

  if (IsAvoidCorsURLLoaderRestartOnRedirectEnabled()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return first_loader()->follow_redirect_count() == 1u; }));
    EXPECT_EQ(2, num_created_loaders());
    EXPECT_THAT(first_loader()->last_headers_update_params().removed_headers,
                ElementsAre(net::HttpRequestHeaders::kAuthorization));
  } else {
    RunUntilCreateLoaderAndStartCalled();
    EXPECT_EQ(3, num_created_loaders());
    EXPECT_EQ(net::HttpRequestHeaders::kGetMethod, GetRequest().method);
    EXPECT_FALSE(GetRequest().headers.HasHeader(
        net::HttpRequestHeaders::kAuthorization));
    EXPECT_EQ("val", GetRequest().headers.GetHeader("X-Custom-Header"));
  }
}

TEST_F(CorsURLLoaderTest, CrossOriginInitialRequestAuthorizationRedirect) {
  const GURL initiator("https://example.com");
  const GURL other_1("https://other.example.com/1");
  const GURL other_2("https://other.example.com/2");
  const GURL back_to_initiator("https://example.com/3");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kNoCors;
  request.redirect_mode = mojom::RedirectMode::kFollow;
  request.method = net::HttpRequestHeaders::kGetMethod;
  request.url = other_1;
  request.request_initiator = url::Origin::Create(initiator);
  request.headers.SetHeader(net::HttpRequestHeaders::kAuthorization,
                            "Bearer b-token");

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  // Hop 1: same origin as prior hop (`other.example.com`), cross-origin with
  // initiator (`example.com`) — preserves Authorization.
  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(302, "GET", other_2));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  FollowRedirect();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return current_loader()->follow_redirect_count() == 1u; }));
  EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
              IsEmpty());

  // Hop 2: cross-origin with prior hop (even though same origin as initiator) —
  // strips Authorization.
  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(302, "GET", back_to_initiator));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  FollowRedirect();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return current_loader()->follow_redirect_count() == 2u; }));
  EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
              ElementsAre(net::HttpRequestHeaders::kAuthorization));
}

TEST_F(CorsURLLoaderTest,
       AuthorizationAddedOnSameOriginRedirectStrippedCrossOrigin) {
  const GURL origin("https://example.com");
  const GURL url_1("https://example.com/1");
  const GURL url_2("https://example.com/2");
  const GURL cross_origin("https://other.example.com/3");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kNoCors;
  request.redirect_mode = mojom::RedirectMode::kFollow;
  request.method = net::HttpRequestHeaders::kGetMethod;
  request.url = url_1;
  request.request_initiator = url::Origin::Create(origin);

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  // Hop 1: same-origin redirect adds Authorization via `modified_headers`.
  NotifyLoaderClientOnReceiveRedirect(CreateRedirectInfo(302, "GET", url_2));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.modified_headers.SetHeader(
      net::HttpRequestHeaders::kAuthorization, "Bearer added");
  FollowRedirect(std::move(headers_update_params));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return current_loader()->follow_redirect_count() == 1u; }));
  EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
              IsEmpty());

  // Hop 2: subsequent cross-origin redirect strips it.
  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(302, "GET", cross_origin));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  FollowRedirect();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return current_loader()->follow_redirect_count() == 2u; }));
  EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
              ElementsAre(net::HttpRequestHeaders::kAuthorization));
}

TEST_F(CorsURLLoaderTest, CrossOriginRedirectDeduplicatesAuthorizationRemoval) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/start");
  const GURL cross_origin_url("https://other.example.com/target");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kNoCors;
  request.redirect_mode = mojom::RedirectMode::kFollow;
  request.method = net::HttpRequestHeaders::kGetMethod;
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.headers.SetHeader(net::HttpRequestHeaders::kAuthorization,
                            "Bearer secret");

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(302, "GET", cross_origin_url));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();

  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.removed_headers = {"authorization"};
  FollowRedirect(std::move(headers_update_params));

  ASSERT_TRUE(base::test::RunUntil(
      [&] { return current_loader()->follow_redirect_called(); }));
  EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
              ElementsAre("authorization"));
}

TEST_F(CorsURLLoaderTest, CrossOriginRedirectPreservesOtherRemovedHeaders) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/start");
  const GURL cross_origin_url("https://other.example.com/target");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kNoCors;
  request.redirect_mode = mojom::RedirectMode::kFollow;
  request.method = net::HttpRequestHeaders::kGetMethod;
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.headers.SetHeader(net::HttpRequestHeaders::kAuthorization,
                            "Bearer secret");

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(302, "GET", cross_origin_url));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();

  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.removed_headers = {"X-Other", "Proxy-Authorization"};
  FollowRedirect(std::move(headers_update_params));

  ASSERT_TRUE(base::test::RunUntil(
      [&] { return current_loader()->follow_redirect_called(); }));
  EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
              ElementsAre("X-Other", "Proxy-Authorization",
                          net::HttpRequestHeaders::kAuthorization));
}

TEST_F(CorsURLLoaderTest, ManualRedirectAuthorizationHeader) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/1");
  const GURL same_origin_1("https://example.com/2");
  const GURL same_origin_2("https://example.com/3");
  const GURL cross_origin_1("https://other.example.com/4");
  const GURL cross_origin_2("https://other.example.com/5");
  const GURL back_to_origin("https://example.com/6");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kNoCors;
  request.redirect_mode = mojom::RedirectMode::kManual;
  request.method = net::HttpRequestHeaders::kGetMethod;
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.headers.SetHeader(net::HttpRequestHeaders::kAuthorization,
                            "Bearer secret");

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  // Hop 1: same-origin preserves Authorization.
  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(302, "GET", same_origin_1));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  FollowRedirect();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return current_loader()->follow_redirect_count() == 1u; }));
  EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
              IsEmpty());

  // Hop 2: consecutive same-origin redirect in `kManual` mode still preserves
  // Authorization.
  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(302, "GET", same_origin_2));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  FollowRedirect();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return current_loader()->follow_redirect_count() == 2u; }));
  EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
              IsEmpty());

  // Hop 3: cross-origin redirect strips Authorization; caller supplies a new
  // token for `other.example.com`.
  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(302, "GET", cross_origin_1));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  network::HttpRequestHeadersUpdateParams hop3_params;
  hop3_params.modified_headers.SetHeader(
      net::HttpRequestHeaders::kAuthorization, "Bearer b-token");
  FollowRedirect(std::move(hop3_params));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return current_loader()->follow_redirect_count() == 3u; }));
  EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
              ElementsAre(net::HttpRequestHeaders::kAuthorization));

  // Hop 4: same-origin redirect on `other.example.com` preserves `b-token`.
  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(302, "GET", cross_origin_2));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  FollowRedirect();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return current_loader()->follow_redirect_count() == 4u; }));
  EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
              IsEmpty());

  // Hop 5: returning to `example.com` is cross-origin from `other.example.com`
  // and strips `b-token`.
  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(302, "GET", back_to_origin));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  FollowRedirect();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return current_loader()->follow_redirect_count() == 5u; }));
  EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
              ElementsAre(net::HttpRequestHeaders::kAuthorization));
}

class CorsURLLoaderCorsExemptAuthorizationTest
    : public CorsURLLoaderTestBase,
      public testing::WithParamInterface<bool> {
 public:
  CorsURLLoaderCorsExemptAuthorizationTest()
      : CorsURLLoaderTestBase(/*shared_dictionary_enabled=*/false,
                              {net::HttpRequestHeaders::kAuthorization}) {
    scoped_feature_list_.InitWithFeatureState(
        features::kAvoidCorsURLLoaderRestartOnRedirect, GetParam());
  }

  bool IsAvoidCorsURLLoaderRestartOnRedirectEnabled() const {
    return GetParam();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         CorsURLLoaderCorsExemptAuthorizationTest,
                         testing::Bool());

TEST_P(CorsURLLoaderCorsExemptAuthorizationTest,
       CrossOriginRedirectStripsCorsExemptAuthorizationHeader) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/start");
  const GURL cross_origin_url("https://other.example.com/target");
  const GURL third_origin_url("https://third.example.com/end");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.redirect_mode = mojom::RedirectMode::kFollow;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = net::HttpRequestHeaders::kGetMethod;
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.cors_exempt_headers.SetHeader(net::HttpRequestHeaders::kAuthorization,
                                        "Bearer secret");

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(302, "GET", cross_origin_url));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  FollowRedirect();

  if (IsAvoidCorsURLLoaderRestartOnRedirectEnabled()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return current_loader()->follow_redirect_count() == 1u; }));
    EXPECT_EQ(1, num_created_loaders());
    EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
                ElementsAre(net::HttpRequestHeaders::kAuthorization));
  } else {
    RunUntilCreateLoaderAndStartCalled();
    EXPECT_EQ(2, num_created_loaders());
    EXPECT_FALSE(GetRequest().cors_exempt_headers.HasHeader(
        net::HttpRequestHeaders::kAuthorization));
  }

  // Hop 2: `request_.cors_exempt_headers` is now empty, so no redundant
  // removal is appended.
  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(302, "GET", third_origin_url),
      {{"Access-Control-Allow-Origin", "https://example.com"}});
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  const size_t previous_follow_count =
      current_loader()->follow_redirect_count();
  FollowRedirect();

  ASSERT_TRUE(base::test::RunUntil([&] {
    return current_loader()->follow_redirect_count() ==
           previous_follow_count + 1u;
  }));
  EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
              IsEmpty());
}

TEST_P(CorsURLLoaderCorsExemptAuthorizationTest,
       CrossOriginRedirectAllowsModifiedCorsExemptAuthorizationHeader) {
  const GURL origin("https://example.com");
  const GURL url("https://example.com/start");
  const GURL cross_origin_url("https://other.example.com/target");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kCors;
  request.redirect_mode = mojom::RedirectMode::kFollow;
  request.credentials_mode = mojom::CredentialsMode::kOmit;
  request.method = net::HttpRequestHeaders::kGetMethod;
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.cors_exempt_headers.SetHeader(net::HttpRequestHeaders::kAuthorization,
                                        "Bearer old");

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(302, "GET", cross_origin_url));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();

  network::HttpRequestHeadersUpdateParams headers_update_params;
  headers_update_params.modified_cors_exempt_headers.SetHeader(
      net::HttpRequestHeaders::kAuthorization, "Bearer new");
  FollowRedirect(std::move(headers_update_params));

  if (IsAvoidCorsURLLoaderRestartOnRedirectEnabled()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return current_loader()->follow_redirect_called(); }));
    EXPECT_EQ(1, num_created_loaders());
    EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
                ElementsAre(net::HttpRequestHeaders::kAuthorization));
    EXPECT_EQ("Bearer new", current_loader()
                                ->last_headers_update_params()
                                .modified_cors_exempt_headers.GetHeader(
                                    net::HttpRequestHeaders::kAuthorization));
  } else {
    RunUntilCreateLoaderAndStartCalled();
    EXPECT_EQ(2, num_created_loaders());
    EXPECT_EQ("Bearer new", GetRequest().cors_exempt_headers.GetHeader(
                                net::HttpRequestHeaders::kAuthorization));
  }
}

TEST_F(CorsURLLoaderTest,
       CrossOriginRedirectKeepsAuthorizationWhenFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kStripAuthorizationOnCrossOriginRedirect);

  const GURL origin("https://example.com");
  const GURL url("https://example.com/start");
  const GURL cross_origin_url("https://other.example.com/target");

  ResourceRequest request;
  request.mode = mojom::RequestMode::kNoCors;
  request.redirect_mode = mojom::RedirectMode::kFollow;
  request.method = net::HttpRequestHeaders::kGetMethod;
  request.url = url;
  request.request_initiator = url::Origin::Create(origin);
  request.headers.SetHeader(net::HttpRequestHeaders::kAuthorization,
                            "Bearer secret");

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(302, "GET", cross_origin_url));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  FollowRedirect();

  ASSERT_TRUE(base::test::RunUntil(
      [&] { return current_loader()->follow_redirect_called(); }));
  EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
              IsEmpty());
}

TEST_F(CorsURLLoaderTest,
       CrossOriginNavigationRedirectPreservesAuthorizationHeader) {
  ResetFactory(/*initiator=*/std::nullopt, OriginatingProcessId::browser());

  ResourceRequest request;
  request.mode = mojom::RequestMode::kNavigate;
  request.redirect_mode = mojom::RedirectMode::kManual;
  request.credentials_mode = mojom::CredentialsMode::kInclude;
  request.method = net::HttpRequestHeaders::kGetMethod;
  request.url = GURL("https://example.com/start");
  request.headers.SetHeader(net::HttpRequestHeaders::kAuthorization,
                            "Bearer secret");

  CreateLoaderAndStart(request);
  RunUntilCreateLoaderAndStartCalled();

  NotifyLoaderClientOnReceiveRedirect(
      CreateRedirectInfo(302, "GET", GURL("https://other.example.com/target")));
  RunUntilRedirectReceived();
  ClearHasReceivedRedirect();
  FollowRedirect();

  ASSERT_TRUE(base::test::RunUntil(
      [&] { return current_loader()->follow_redirect_called(); }));
  EXPECT_THAT(current_loader()->last_headers_update_params().removed_headers,
              IsEmpty());
}

}  // namespace
}  // namespace network::cors
