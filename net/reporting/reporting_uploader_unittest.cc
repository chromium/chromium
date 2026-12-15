// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/reporting/reporting_uploader.h"

#include <atomic>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/test/scoped_feature_list.h"
#include "net/base/auth.h"
#include "net/base/features.h"
#include "net/base/isolation_info.h"
#include "net/base/load_flags.h"
#include "net/base/net_errors.h"
#include "net/base/network_anonymization_key.h"
#include "net/base/network_isolation_partition.h"
#include "net/base/schemeful_site.h"
#include "net/base/url_util.h"
#include "net/cookies/cookie_access_result.h"
#include "net/cookies/cookie_store.h"
#include "net/cookies/cookie_store_test_callbacks.h"
#include "net/http/http_auth.h"
#include "net/http/http_auth_cache.h"
#include "net/http/http_network_session.h"
#include "net/http/http_status_code.h"
#include "net/http/http_transaction_factory.h"
#include "net/socket/socket_test_util.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "net/test/test_with_task_environment.h"
#include "net/url_request/url_request_context.h"
#include "net/url_request/url_request_context_builder.h"
#include "net/url_request/url_request_filter.h"
#include "net/url_request/url_request_interceptor.h"
#include "net/url_request/url_request_job.h"
#include "net/url_request/url_request_test_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"

namespace net {
namespace {

class ReportingUploaderTest : public TestWithTaskEnvironment {
 protected:
  ReportingUploaderTest()
      : server_(test_server::EmbeddedTestServer::TYPE_HTTPS),
        context_(CreateTestURLRequestContextBuilder()->Build()),
        uploader_(ReportingUploader::Create(context_.get())) {}

  test_server::EmbeddedTestServer server_;
  std::unique_ptr<URLRequestContext> context_;
  std::unique_ptr<ReportingUploader> uploader_;

  const url::Origin kOrigin = url::Origin::Create(GURL("https://origin/"));
};

const char kUploadBody[] = "{}";

void CheckUpload(const test_server::HttpRequest& request) {
  if (request.method_string != "POST") {
    return;
  }
  auto it = request.headers.find("Content-Type");
  EXPECT_TRUE(it != request.headers.end());
  EXPECT_EQ("application/reports+json", it->second);
  EXPECT_TRUE(request.has_content);
  EXPECT_EQ(kUploadBody, request.content);
}

std::unique_ptr<test_server::HttpResponse> AllowPreflight(
    const test_server::HttpRequest& request) {
  if (request.method_string != "OPTIONS") {
    return nullptr;
  }
  auto it = request.headers.find("Origin");
  EXPECT_TRUE(it != request.headers.end());
  auto response = std::make_unique<test_server::BasicHttpResponse>();
  response->AddCustomHeader("Access-Control-Allow-Origin", it->second);
  response->AddCustomHeader("Access-Control-Allow-Methods", "POST");
  response->AddCustomHeader("Access-Control-Allow-Headers", "Content-Type");
  response->set_code(HTTP_OK);
  response->set_content("");
  response->set_content_type("text/plain");
  return std::move(response);
}

std::unique_ptr<test_server::HttpResponse> ReturnResponse(
    HttpStatusCode code,
    const test_server::HttpRequest& request) {
  auto response = std::make_unique<test_server::BasicHttpResponse>();
  response->set_code(code);
  response->set_content("");
  response->set_content_type("text/plain");
  return std::move(response);
}

std::unique_ptr<test_server::HttpResponse> ReturnInvalidResponse(
    const test_server::HttpRequest& request) {
  return std::make_unique<test_server::RawHttpResponse>(
      "", "Not a valid HTTP response.");
}

void PrepareUploadRequest(int* count,
                          const GURL& target_url,
                          URLRequest* request) {
  ++(*count);
  request->SetExtraRequestHeaderByName("Foo", "Bar", true);
}

void CheckExtraHeader(const test_server::HttpRequest& request) {
  auto it = request.headers.find("Foo");
  if (request.method == test_server::METHOD_OPTIONS) {
    EXPECT_TRUE(it == request.headers.end());
  } else {
    EXPECT_TRUE(it != request.headers.end());
    EXPECT_EQ("Bar", it->second);
  }
}

class TestUploadCallback {
 public:
  TestUploadCallback() = default;

  ReportingUploader::UploadCallback callback() {
    return base::BindOnce(&TestUploadCallback::OnUploadComplete,
                          base::Unretained(this));
  }

  void WaitForCall() {
    if (called_)
      return;

    base::RunLoop run_loop;

    waiting_ = true;
    closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  bool called() const { return called_; }
  ReportingUploader::Outcome outcome() const { return outcome_; }

 private:
  void OnUploadComplete(ReportingUploader::Outcome outcome) {
    EXPECT_FALSE(called_);

    called_ = true;
    outcome_ = outcome;

    if (waiting_) {
      waiting_ = false;
      std::move(closure_).Run();
    }
  }

  bool called_ = false;
  ReportingUploader::Outcome outcome_;

  bool waiting_ = false;
  base::OnceClosure closure_;
};

TEST_F(ReportingUploaderTest, Upload) {
  server_.RegisterRequestMonitor(base::BindRepeating(&CheckUpload));
  server_.RegisterRequestHandler(base::BindRepeating(&AllowPreflight));
  server_.RegisterRequestHandler(base::BindRepeating(&ReturnResponse, HTTP_OK));
  ASSERT_TRUE(server_.Start());

  TestUploadCallback callback;
  uploader_->StartUpload(kOrigin, server_.GetURL("/"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, callback.callback());
  callback.WaitForCall();
}

TEST_F(ReportingUploaderTest, Success) {
  server_.RegisterRequestHandler(base::BindRepeating(&AllowPreflight));
  server_.RegisterRequestHandler(base::BindRepeating(&ReturnResponse, HTTP_OK));
  ASSERT_TRUE(server_.Start());

  TestUploadCallback callback;
  uploader_->StartUpload(kOrigin, server_.GetURL("/"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(ReportingUploader::Outcome::SUCCESS, callback.outcome());
}

TEST_F(ReportingUploaderTest, NetworkError1) {
  ASSERT_TRUE(server_.Start());
  GURL url = server_.GetURL("/");
  ASSERT_TRUE(server_.ShutdownAndWaitUntilComplete());

  TestUploadCallback callback;
  uploader_->StartUpload(kOrigin, url,
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(ReportingUploader::Outcome::FAILURE, callback.outcome());
}

TEST_F(ReportingUploaderTest, NetworkError2) {
  server_.RegisterRequestHandler(base::BindRepeating(&AllowPreflight));
  server_.RegisterRequestHandler(base::BindRepeating(&ReturnInvalidResponse));
  ASSERT_TRUE(server_.Start());

  TestUploadCallback callback;
  uploader_->StartUpload(kOrigin, server_.GetURL("/"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(ReportingUploader::Outcome::FAILURE, callback.outcome());
}

TEST_F(ReportingUploaderTest, ServerError) {
  server_.RegisterRequestHandler(base::BindRepeating(&AllowPreflight));
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_INTERNAL_SERVER_ERROR));
  ASSERT_TRUE(server_.Start());

  TestUploadCallback callback;
  uploader_->StartUpload(kOrigin, server_.GetURL("/"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(ReportingUploader::Outcome::FAILURE, callback.outcome());
}

std::unique_ptr<test_server::HttpResponse> VerifyPreflight(
    bool* preflight_received_out,
    const test_server::HttpRequest& request) {
  if (request.method_string != "OPTIONS") {
    return nullptr;
  }
  *preflight_received_out = true;
  return AllowPreflight(request);
}

TEST_F(ReportingUploaderTest, VerifyPreflight) {
  bool preflight_received = false;
  server_.RegisterRequestHandler(
      base::BindRepeating(&VerifyPreflight, &preflight_received));
  server_.RegisterRequestHandler(base::BindRepeating(&ReturnResponse, HTTP_OK));
  ASSERT_TRUE(server_.Start());

  TestUploadCallback callback;
  uploader_->StartUpload(kOrigin, server_.GetURL("/"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, callback.callback());
  callback.WaitForCall();

  EXPECT_TRUE(preflight_received);
  EXPECT_EQ(ReportingUploader::Outcome::SUCCESS, callback.outcome());
}

TEST_F(ReportingUploaderTest, SkipPreflightForSameOrigin) {
  bool preflight_received = false;
  server_.RegisterRequestHandler(
      base::BindRepeating(&VerifyPreflight, &preflight_received));
  server_.RegisterRequestHandler(base::BindRepeating(&ReturnResponse, HTTP_OK));
  ASSERT_TRUE(server_.Start());

  TestUploadCallback callback;
  auto server_origin = url::Origin::Create(server_.base_url());
  uploader_->StartUpload(server_origin, server_.GetURL("/"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, callback.callback());
  callback.WaitForCall();

  EXPECT_FALSE(preflight_received);
  EXPECT_EQ(ReportingUploader::Outcome::SUCCESS, callback.outcome());
}

std::unique_ptr<test_server::HttpResponse> ReturnPreflightError(
    const test_server::HttpRequest& request) {
  if (request.method_string != "OPTIONS") {
    return nullptr;
  }
  auto response = std::make_unique<test_server::BasicHttpResponse>();
  response->set_code(HTTP_FORBIDDEN);
  response->set_content("");
  response->set_content_type("text/plain");
  return std::move(response);
}

TEST_F(ReportingUploaderTest, FailedCorsPreflight) {
  server_.RegisterRequestHandler(base::BindRepeating(&ReturnPreflightError));
  server_.RegisterRequestHandler(base::BindRepeating(&ReturnResponse, HTTP_OK));
  ASSERT_TRUE(server_.Start());

  TestUploadCallback callback;
  uploader_->StartUpload(kOrigin, server_.GetURL("/"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(ReportingUploader::Outcome::FAILURE, callback.outcome());
}

std::unique_ptr<test_server::HttpResponse> ReturnPreflightWithoutOrigin(
    const test_server::HttpRequest& request) {
  if (request.method_string != "OPTIONS") {
    return nullptr;
  }
  auto it = request.headers.find("Origin");
  EXPECT_TRUE(it != request.headers.end());
  auto response = std::make_unique<test_server::BasicHttpResponse>();
  response->AddCustomHeader("Access-Control-Allow-Methods", "POST");
  response->AddCustomHeader("Access-Control-Allow-Headers", "Content-Type");
  response->set_code(HTTP_OK);
  response->set_content("");
  response->set_content_type("text/plain");
  return std::move(response);
}

TEST_F(ReportingUploaderTest, CorsPreflightWithoutOrigin) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnPreflightWithoutOrigin));
  server_.RegisterRequestHandler(base::BindRepeating(&ReturnResponse, HTTP_OK));
  ASSERT_TRUE(server_.Start());

  TestUploadCallback callback;
  uploader_->StartUpload(kOrigin, server_.GetURL("/"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(ReportingUploader::Outcome::FAILURE, callback.outcome());
}

std::unique_ptr<test_server::HttpResponse> ReturnPreflightWithoutMethods(
    const test_server::HttpRequest& request) {
  if (request.method_string != "OPTIONS") {
    return nullptr;
  }
  auto it = request.headers.find("Origin");
  EXPECT_TRUE(it != request.headers.end());
  auto response = std::make_unique<test_server::BasicHttpResponse>();
  response->AddCustomHeader("Access-Control-Allow-Origin", it->second);
  response->AddCustomHeader("Access-Control-Allow-Headers", "Content-Type");
  response->set_code(HTTP_OK);
  response->set_content("");
  response->set_content_type("text/plain");
  return std::move(response);
}

TEST_F(ReportingUploaderTest, CorsPreflightWithoutMethods) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnPreflightWithoutMethods));
  server_.RegisterRequestHandler(base::BindRepeating(&ReturnResponse, HTTP_OK));
  ASSERT_TRUE(server_.Start());

  TestUploadCallback callback;
  uploader_->StartUpload(kOrigin, server_.GetURL("/"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(ReportingUploader::Outcome::SUCCESS, callback.outcome());
}

std::unique_ptr<test_server::HttpResponse> ReturnPreflightWithWildcardMethods(
    const test_server::HttpRequest& request) {
  if (request.method_string != "OPTIONS") {
    return nullptr;
  }
  auto it = request.headers.find("Origin");
  EXPECT_TRUE(it != request.headers.end());
  auto response = std::make_unique<test_server::BasicHttpResponse>();
  response->AddCustomHeader("Access-Control-Allow-Origin", it->second);
  response->AddCustomHeader("Access-Control-Allow-Headers", "Content-Type");
  response->AddCustomHeader("Access-Control-Allow-Methods", "*");
  response->set_code(HTTP_OK);
  response->set_content("");
  response->set_content_type("text/plain");
  return std::move(response);
}

TEST_F(ReportingUploaderTest, CorsPreflightWildcardMethods) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnPreflightWithWildcardMethods));
  server_.RegisterRequestHandler(base::BindRepeating(&ReturnResponse, HTTP_OK));
  ASSERT_TRUE(server_.Start());

  TestUploadCallback callback;
  uploader_->StartUpload(kOrigin, server_.GetURL("/"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(ReportingUploader::Outcome::SUCCESS, callback.outcome());
}

std::unique_ptr<test_server::HttpResponse> ReturnPreflightWithoutHeaders(
    const test_server::HttpRequest& request) {
  if (request.method_string != "OPTIONS") {
    return nullptr;
  }
  auto it = request.headers.find("Origin");
  EXPECT_TRUE(it != request.headers.end());
  auto response = std::make_unique<test_server::BasicHttpResponse>();
  response->AddCustomHeader("Access-Control-Allow-Origin", it->second);
  response->AddCustomHeader("Access-Control-Allow-Methods", "POST");
  response->set_code(HTTP_OK);
  response->set_content("");
  response->set_content_type("text/plain");
  return std::move(response);
}

TEST_F(ReportingUploaderTest, CorsPreflightWithoutHeaders) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnPreflightWithoutHeaders));
  server_.RegisterRequestHandler(base::BindRepeating(&ReturnResponse, HTTP_OK));
  ASSERT_TRUE(server_.Start());

  TestUploadCallback callback;
  uploader_->StartUpload(kOrigin, server_.GetURL("/"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(ReportingUploader::Outcome::FAILURE, callback.outcome());
}

std::unique_ptr<test_server::HttpResponse> ReturnPreflightWithWildcardHeaders(
    const test_server::HttpRequest& request) {
  if (request.method_string != "OPTIONS") {
    return nullptr;
  }
  auto it = request.headers.find("Origin");
  EXPECT_TRUE(it != request.headers.end());
  auto response = std::make_unique<test_server::BasicHttpResponse>();
  response->AddCustomHeader("Access-Control-Allow-Origin", it->second);
  response->AddCustomHeader("Access-Control-Allow-Headers", "*");
  response->AddCustomHeader("Access-Control-Allow-Methods", "POST");
  response->set_code(HTTP_OK);
  response->set_content("");
  response->set_content_type("text/plain");
  return std::move(response);
}

TEST_F(ReportingUploaderTest, CorsPreflightWildcardHeaders) {
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnPreflightWithWildcardHeaders));
  server_.RegisterRequestHandler(base::BindRepeating(&ReturnResponse, HTTP_OK));
  ASSERT_TRUE(server_.Start());

  TestUploadCallback callback;
  uploader_->StartUpload(kOrigin, server_.GetURL("/"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(ReportingUploader::Outcome::SUCCESS, callback.outcome());
}

TEST_F(ReportingUploaderTest, RemoveEndpoint) {
  server_.RegisterRequestHandler(base::BindRepeating(&AllowPreflight));
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnResponse, HTTP_GONE));
  ASSERT_TRUE(server_.Start());

  TestUploadCallback callback;
  uploader_->StartUpload(kOrigin, server_.GetURL("/"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(ReportingUploader::Outcome::REMOVE_ENDPOINT, callback.outcome());
}

const char kRedirectPath[] = "/redirect";

std::unique_ptr<test_server::HttpResponse> ReturnRedirect(
    const std::string& location,
    const test_server::HttpRequest& request) {
  if (request.relative_url != "/")
    return nullptr;

  auto response = std::make_unique<test_server::BasicHttpResponse>();
  response->set_code(HTTP_FOUND);
  response->AddCustomHeader("Location", location);
  response->set_content(
      "Thank you, Mario! But our Princess is in another castle.");
  response->set_content_type("text/plain");
  return std::move(response);
}

std::unique_ptr<test_server::HttpResponse> CheckRedirect(
    bool* redirect_followed_out,
    const test_server::HttpRequest& request) {
  if (request.relative_url != kRedirectPath)
    return nullptr;

  *redirect_followed_out = true;
  return ReturnResponse(HTTP_OK, request);
}

TEST_F(ReportingUploaderTest, FollowHttpsRedirect) {
  bool followed = false;
  server_.RegisterRequestHandler(base::BindRepeating(&AllowPreflight));
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnRedirect, kRedirectPath));
  server_.RegisterRequestHandler(
      base::BindRepeating(&CheckRedirect, &followed));
  ASSERT_TRUE(server_.Start());

  TestUploadCallback callback;
  uploader_->StartUpload(kOrigin, server_.GetURL("/"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, callback.callback());
  callback.WaitForCall();

  EXPECT_TRUE(followed);
  EXPECT_EQ(ReportingUploader::Outcome::SUCCESS, callback.outcome());
}

TEST_F(ReportingUploaderTest, DontFollowHttpRedirect) {
  bool followed = false;

  test_server::EmbeddedTestServer http_server_;
  http_server_.RegisterRequestHandler(
      base::BindRepeating(&CheckRedirect, &followed));
  ASSERT_TRUE(http_server_.Start());

  const GURL target = http_server_.GetURL(kRedirectPath);
  server_.RegisterRequestHandler(base::BindRepeating(&AllowPreflight));
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnRedirect, target.spec()));
  ASSERT_TRUE(server_.Start());

  TestUploadCallback callback;
  uploader_->StartUpload(kOrigin, server_.GetURL("/"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, callback.callback());
  callback.WaitForCall();

  EXPECT_FALSE(followed);
  EXPECT_EQ(ReportingUploader::Outcome::FAILURE, callback.outcome());
}

// Returns `url` with its username and password replaced. Empty strings clear
// the corresponding component.
GURL ReplaceUrlCredentials(const GURL& url,
                           std::string_view username,
                           std::string_view password) {
  GURL::Replacements replacements;
  if (username.empty()) {
    replacements.ClearUsername();
  } else {
    replacements.SetUsernameStr(username);
  }
  if (password.empty()) {
    replacements.ClearPassword();
  } else {
    replacements.SetPasswordStr(password);
  }
  return url.ReplaceComponents(replacements);
}

std::unique_ptr<test_server::HttpResponse> MakeRedirectResponse(
    HttpStatusCode code,
    std::string_view location) {
  auto response = std::make_unique<test_server::BasicHttpResponse>();
  response->set_code(code);
  response->AddCustomHeader("Location", location);
  response->set_content_type("text/plain");
  return response;
}

// Responds to requests that have an `Authorization` header with a 200, and to
// all other requests with a Basic auth challenge. Counts all requests, and (if
// `authorized_request_count_out` is non-null) those with `Authorization`.
std::unique_ptr<test_server::HttpResponse> ReturnAuthChallenge(
    std::atomic<int>* request_count_out,
    std::atomic<int>* authorized_request_count_out,
    const test_server::HttpRequest& request) {
  request_count_out->fetch_add(1, std::memory_order_relaxed);
  auto response = std::make_unique<test_server::BasicHttpResponse>();
  if (request.headers.contains("Authorization")) {
    if (authorized_request_count_out) {
      authorized_request_count_out->fetch_add(1, std::memory_order_relaxed);
    }
    response->set_code(HTTP_OK);
  } else {
    response->set_code(HTTP_UNAUTHORIZED);
    response->AddCustomHeader("WWW-Authenticate", "Basic realm=\"test\"");
  }
  response->set_content("");
  response->set_content_type("text/plain");
  return response;
}

// Per Fetch HTTP-redirect fetch steps 9 and 10, cross-origin and CORS-tainted
// redirects to URLs with embedded credentials must fail without contacting the
// redirect target or modifying `HttpAuthCache`.
TEST_F(ReportingUploaderTest, DontFollowRedirectToUrlWithCredentials) {
  std::atomic<int> target_request_count = 0;
  std::atomic<int> target_bounce_count = 0;
  test_server::EmbeddedTestServer target_server(
      test_server::EmbeddedTestServer::TYPE_HTTPS);
  // Bounces a cross-origin hop back to a non-credentialed path on the
  // collector's origin (`/bounce_final`), which then redirects to a
  // credentialed same-origin URL. This ensures the final redirect has both
  // `request->url()` and `new_url` same-origin with `report_origin`, isolating
  // interior `url_chain()` tainting (Fetch step 10).
  target_server.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<int>* bounce_count,
         const test_server::HttpRequest& request)
          -> std::unique_ptr<test_server::HttpResponse> {
        if (request.GetURL().GetPath() != "/bounce_back") {
          return nullptr;
        }
        std::string collector_port;
        if (!GetValueForKeyInQuery(request.GetURL(), "port", &collector_port)) {
          return nullptr;
        }
        bounce_count->fetch_add(1, std::memory_order_relaxed);
        GURL::Replacements replacements;
        replacements.SetPortStr(collector_port);
        replacements.SetPathStr("/bounce_final");
        replacements.ClearQuery();
        const GURL target = request.base_url.ReplaceComponents(replacements);
        return MakeRedirectResponse(HTTP_TEMPORARY_REDIRECT, target.spec());
      },
      &target_bounce_count));
  target_server.RegisterRequestHandler(base::BindRepeating(
      &ReturnAuthChallenge, &target_request_count, nullptr));
  ASSERT_TRUE(target_server.Start());

  const GURL target_url = target_server.GetURL(kRedirectPath);
  struct RedirectCase {
    std::string path;
    HttpStatusCode status_code;
    std::string location;
  };
  const std::vector<RedirectCase> cross_origin_redirect_cases = {
      {"/307_user_pass", HTTP_TEMPORARY_REDIRECT,
       ReplaceUrlCredentials(target_url, "user", "pass").spec()},
      {"/302_user_pass", HTTP_FOUND,
       ReplaceUrlCredentials(target_url, "user", "pass").spec()},
      {"/307_user_only", HTTP_TEMPORARY_REDIRECT,
       ReplaceUrlCredentials(target_url, "user", "").spec()},
      {"/307_pass_only", HTTP_TEMPORARY_REDIRECT,
       ReplaceUrlCredentials(target_url, "", "pass").spec()},
      {"/307_scheme_relative", HTTP_TEMPORARY_REDIRECT,
       "//user:pass@" + target_server.host_port_pair().ToString() +
           kRedirectPath},
  };

  std::atomic<int> redirect_response_count = 0;
  std::atomic<int> bounce_final_count = 0;

  // Registered before `AllowPreflight` so the OPTIONS preflight itself gets
  // redirected.
  server_.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<int>* redirect_count, const std::string& location,
         const test_server::HttpRequest& request)
          -> std::unique_ptr<test_server::HttpResponse> {
        if (request.relative_url != "/preflight_redirect") {
          return nullptr;
        }
        redirect_count->fetch_add(1, std::memory_order_relaxed);
        return MakeRedirectResponse(HTTP_TEMPORARY_REDIRECT, location);
      },
      &redirect_response_count, cross_origin_redirect_cases[0].location));
  server_.RegisterRequestHandler(base::BindRepeating(&AllowPreflight));
  server_.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<int>* redirect_count, std::atomic<int>* bounce_final,
         const std::vector<RedirectCase>& cases,
         const GURL& target_bounce_base_url,
         const test_server::HttpRequest& request)
          -> std::unique_ptr<test_server::HttpResponse> {
        for (const auto& test_case : cases) {
          if (request.relative_url == test_case.path) {
            redirect_count->fetch_add(1, std::memory_order_relaxed);
            return MakeRedirectResponse(test_case.status_code,
                                        test_case.location);
          }
        }
        if (request.relative_url == "/307_collector_origin" ||
            request.relative_url == "/bounce_final") {
          if (request.relative_url == "/bounce_final") {
            bounce_final->fetch_add(1, std::memory_order_relaxed);
          }
          redirect_count->fetch_add(1, std::memory_order_relaxed);
          return MakeRedirectResponse(
              HTTP_TEMPORARY_REDIRECT,
              ReplaceUrlCredentials(request.base_url.Resolve(kRedirectPath),
                                    "user", "pass")
                  .spec());
        }
        if (request.relative_url == "/bounce") {
          redirect_count->fetch_add(1, std::memory_order_relaxed);
          const std::string query = "port=" + request.base_url.GetPort();
          GURL::Replacements replacements;
          replacements.SetQueryStr(query);
          const GURL bounce_url =
              target_bounce_base_url.ReplaceComponents(replacements);
          return MakeRedirectResponse(HTTP_TEMPORARY_REDIRECT,
                                      bounce_url.spec());
        }
        return nullptr;
      },
      &redirect_response_count, &bounce_final_count,
      cross_origin_redirect_cases, target_server.GetURL("/bounce_back")));

  std::atomic<int> same_origin_target_count = 0;
  server_.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<int>* count, const test_server::HttpRequest& request)
          -> std::unique_ptr<test_server::HttpResponse> {
        if (request.relative_url != kRedirectPath) {
          return nullptr;
        }
        return ReturnAuthChallenge(count, nullptr, request);
      },
      &same_origin_target_count));
  ASSERT_TRUE(server_.Start());

  const url::Origin collector_origin = url::Origin::Create(server_.base_url());
  const IsolationInfo same_origin_isolation = IsolationInfo::Create(
      IsolationInfo::RequestType::kOther, collector_origin, collector_origin,
      SiteForCookies::FromOrigin(collector_origin));

  // Seed an existing entry in `HttpAuthCache` in the upload's partition to
  // verify it remains unchanged.
  HttpAuthCache* auth_cache =
      context_->http_transaction_factory()->GetSession()->http_auth_cache();
  const url::SchemeHostPort target_scheme_host_port(target_server.base_url());
  auth_cache->Add(target_scheme_host_port, HttpAuth::AUTH_SERVER, "test",
                  HttpAuth::AUTH_SCHEME_BASIC,
                  same_origin_isolation.network_anonymization_key(),
                  "Basic realm=\"test\"",
                  AuthCredentials(u"existing_user", u"existing_pass"), "/");

  for (const auto& test_case : cross_origin_redirect_cases) {
    SCOPED_TRACE(test_case.path);
    const GURL collector_url = server_.GetURL(test_case.path);

    // Same-origin credentialed upload (skips preflight) redirecting
    // cross-origin to a credentialed URL (Fetch step 9).
    TestUploadCallback same_origin_callback;
    uploader_->StartUpload(
        collector_origin, collector_url, same_origin_isolation, kUploadBody, 0,
        /*eligible_for_credentials=*/true, same_origin_callback.callback());
    same_origin_callback.WaitForCall();
    EXPECT_EQ(ReportingUploader::Outcome::FAILURE,
              same_origin_callback.outcome());

    // Cross-origin upload (POST redirected after 200 OK preflight).
    TestUploadCallback cross_origin_callback;
    uploader_->StartUpload(
        kOrigin, collector_url,
        IsolationInfo::CreateTransient(/*nonce=*/std::nullopt), kUploadBody, 0,
        /*eligible_for_credentials=*/false, cross_origin_callback.callback());
    cross_origin_callback.WaitForCall();
    EXPECT_EQ(ReportingUploader::Outcome::FAILURE,
              cross_origin_callback.outcome());
  }

  // Cross-origin upload redirecting to the collector's own origin with
  // embedded credentials (Fetch step 10: response tainting is already "cors").
  {
    TestUploadCallback callback;
    uploader_->StartUpload(
        kOrigin, server_.GetURL("/307_collector_origin"),
        IsolationInfo::CreateTransient(/*nonce=*/std::nullopt), kUploadBody, 0,
        /*eligible_for_credentials=*/false, callback.callback());
    callback.WaitForCall();
    EXPECT_EQ(ReportingUploader::Outcome::FAILURE, callback.outcome());
  }

  // Same-origin upload redirected through a cross-origin URL and back to a
  // same-origin non-credentialed URL, then to a credentialed same-origin URL
  // (Fetch step 10: interior hop in `url_chain()` tainted the response).
  {
    TestUploadCallback bounce_callback;
    uploader_->StartUpload(collector_origin, server_.GetURL("/bounce"),
                           same_origin_isolation, kUploadBody, 0,
                           /*eligible_for_credentials=*/true,
                           bounce_callback.callback());
    bounce_callback.WaitForCall();
    EXPECT_EQ(ReportingUploader::Outcome::FAILURE, bounce_callback.outcome());
  }

  // Cross-origin upload where the OPTIONS preflight itself redirects to a URL
  // containing embedded credentials.
  {
    TestUploadCallback preflight_callback;
    uploader_->StartUpload(
        kOrigin, server_.GetURL("/preflight_redirect"),
        IsolationInfo::CreateTransient(/*nonce=*/std::nullopt), kUploadBody, 0,
        /*eligible_for_credentials=*/false, preflight_callback.callback());
    preflight_callback.WaitForCall();
    EXPECT_EQ(ReportingUploader::Outcome::FAILURE,
              preflight_callback.outcome());
  }

  ASSERT_TRUE(server_.ShutdownAndWaitUntilComplete());
  ASSERT_TRUE(target_server.ShutdownAndWaitUntilComplete());

  EXPECT_EQ(static_cast<int>(2 * cross_origin_redirect_cases.size()) + 4,
            redirect_response_count.load(std::memory_order_relaxed));
  EXPECT_EQ(0, target_request_count.load(std::memory_order_relaxed));
  EXPECT_EQ(1, target_bounce_count.load(std::memory_order_relaxed));
  EXPECT_EQ(1, bounce_final_count.load(std::memory_order_relaxed));
  EXPECT_EQ(0, same_origin_target_count.load(std::memory_order_relaxed));

  // Verify only the pre-seeded cache entry exists and its credentials are
  // intact.
  EXPECT_EQ(1u, auth_cache->GetEntriesSizeForTesting());
  HttpAuthCache::Entry* entry =
      auth_cache->Lookup(target_scheme_host_port, HttpAuth::AUTH_SERVER, "test",
                         HttpAuth::AUTH_SCHEME_BASIC,
                         same_origin_isolation.network_anonymization_key());
  ASSERT_TRUE(entry);
  EXPECT_EQ(u"existing_user", entry->credentials().username());
  EXPECT_EQ(u"existing_pass", entry->credentials().password());
}

// Per Fetch HTTP-redirect fetch steps 9-10, a same-origin redirect to a URL
// with embedded credentials is allowed if the request has never left
// `report_origin`, but the embedded credentials must still never be used to
// authenticate or written to `HttpAuthCache`.
TEST_F(ReportingUploaderTest,
       FollowSameOriginRedirectToUrlWithCredentialsWithoutUsingThem) {
  std::atomic<int> ok_request_count = 0;
  std::atomic<int> ok_authorized_count = 0;
  std::atomic<int> auth_request_count = 0;
  std::atomic<int> auth_authorized_count = 0;

  server_.RegisterRequestHandler(
      base::BindRepeating([](const test_server::HttpRequest& request)
                              -> std::unique_ptr<test_server::HttpResponse> {
        std::string target_path;
        if (request.relative_url == "/redirect_to_ok") {
          target_path = "/ok";
        } else if (request.relative_url == "/redirect_to_auth") {
          target_path = "/auth";
        } else {
          return nullptr;
        }
        return MakeRedirectResponse(
            HTTP_TEMPORARY_REDIRECT,
            ReplaceUrlCredentials(request.base_url.Resolve(target_path), "user",
                                  "pass")
                .spec());
      }));
  server_.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<int>* ok_count, std::atomic<int>* ok_auth_count,
         std::atomic<int>* auth_count, std::atomic<int>* auth_auth_count,
         const test_server::HttpRequest& request)
          -> std::unique_ptr<test_server::HttpResponse> {
        if (request.relative_url == "/ok") {
          ok_count->fetch_add(1, std::memory_order_relaxed);
          if (request.headers.contains("Authorization")) {
            ok_auth_count->fetch_add(1, std::memory_order_relaxed);
          }
          return ReturnResponse(HTTP_OK, request);
        }
        if (request.relative_url == "/auth") {
          return ReturnAuthChallenge(auth_count, auth_auth_count, request);
        }
        return nullptr;
      },
      &ok_request_count, &ok_authorized_count, &auth_request_count,
      &auth_authorized_count));
  ASSERT_TRUE(server_.Start());

  const url::Origin server_origin = url::Origin::Create(server_.base_url());
  const IsolationInfo same_origin_isolation = IsolationInfo::Create(
      IsolationInfo::RequestType::kOther, server_origin, server_origin,
      SiteForCookies::FromOrigin(server_origin));

  // Redirect to a 200 OK target succeeds without sending `Authorization`.
  {
    TestUploadCallback callback;
    uploader_->StartUpload(
        server_origin, server_.GetURL("/redirect_to_ok"), same_origin_isolation,
        kUploadBody, 0, /*eligible_for_credentials=*/true, callback.callback());
    callback.WaitForCall();
    EXPECT_EQ(ReportingUploader::Outcome::SUCCESS, callback.outcome());
  }

  // Redirect to a 401 target is followed, but
  // `LOAD_DO_NOT_USE_EMBEDDED_IDENTITY` persists across the redirect so the
  // embedded credentials are not used or cached.
  {
    TestUploadCallback callback;
    uploader_->StartUpload(server_origin, server_.GetURL("/redirect_to_auth"),
                           same_origin_isolation, kUploadBody, 0,
                           /*eligible_for_credentials=*/true,
                           callback.callback());
    callback.WaitForCall();
    EXPECT_EQ(ReportingUploader::Outcome::FAILURE, callback.outcome());
  }

  ASSERT_TRUE(server_.ShutdownAndWaitUntilComplete());

  EXPECT_EQ(1, ok_request_count.load(std::memory_order_relaxed));
  EXPECT_EQ(0, ok_authorized_count.load(std::memory_order_relaxed));
  EXPECT_EQ(1, auth_request_count.load(std::memory_order_relaxed));
  EXPECT_EQ(0, auth_authorized_count.load(std::memory_order_relaxed));
  EXPECT_EQ(0u, context_->http_transaction_factory()
                    ->GetSession()
                    ->http_auth_cache()
                    ->GetEntriesSizeForTesting());
}

TEST_F(ReportingUploaderTest, FollowHttpsRedirectWithAtSignInPathAndQuery) {
  static constexpr char kTargetPath[] = "/path@segment?param=a@b";
  std::atomic<bool> followed = false;
  server_.RegisterRequestHandler(base::BindRepeating(&AllowPreflight));
  server_.RegisterRequestHandler(base::BindRepeating(
      [](const std::string& location, const test_server::HttpRequest& request)
          -> std::unique_ptr<test_server::HttpResponse> {
        if (request.relative_url != "/") {
          return nullptr;
        }
        return MakeRedirectResponse(HTTP_TEMPORARY_REDIRECT, location);
      },
      std::string(kTargetPath)));
  server_.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<bool>* followed_out, const std::string& expected_path,
         const test_server::HttpRequest& request)
          -> std::unique_ptr<test_server::HttpResponse> {
        if (request.relative_url != expected_path) {
          return nullptr;
        }
        followed_out->store(true, std::memory_order_relaxed);
        return ReturnResponse(HTTP_OK, request);
      },
      &followed, std::string(kTargetPath)));
  ASSERT_TRUE(server_.Start());

  // Use a cross-origin upload (where credentialed redirects would be rejected)
  // to verify `@` in the path and query is not treated as embedded credentials.
  TestUploadCallback callback;
  uploader_->StartUpload(kOrigin, server_.GetURL("/"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, /*eligible_for_credentials=*/false,
                         callback.callback());
  callback.WaitForCall();

  ASSERT_TRUE(server_.ShutdownAndWaitUntilComplete());

  EXPECT_TRUE(followed.load(std::memory_order_relaxed));
  EXPECT_EQ(ReportingUploader::Outcome::SUCCESS, callback.outcome());
}

// Uploads must never respond to an auth challenge with credentials embedded in
// the URL, nor add those credentials to the `HttpAuthCache`.
TEST_F(ReportingUploaderTest, DontUseEmbeddedCredentials) {
  std::atomic<int> request_count = 0;
  std::atomic<int> authorized_request_count = 0;
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnAuthChallenge, &request_count, &authorized_request_count));
  ASSERT_TRUE(server_.Start());

  // Upload a report about the collector's own origin, so that the upload skips
  // the preflight and includes credentials.
  const url::Origin server_origin = url::Origin::Create(server_.base_url());
  TestUploadCallback callback;
  uploader_->StartUpload(
      server_origin, ReplaceUrlCredentials(server_.GetURL("/"), "user", "pass"),
      IsolationInfo::Create(IsolationInfo::RequestType::kOther, server_origin,
                            server_origin,
                            SiteForCookies::FromOrigin(server_origin)),
      kUploadBody, 0, /*eligible_for_credentials=*/true, callback.callback());
  callback.WaitForCall();

  ASSERT_TRUE(server_.ShutdownAndWaitUntilComplete());

  EXPECT_EQ(ReportingUploader::Outcome::FAILURE, callback.outcome());
  EXPECT_EQ(1, request_count.load(std::memory_order_relaxed));
  EXPECT_EQ(0, authorized_request_count.load(std::memory_order_relaxed));
  EXPECT_EQ(0u, context_->http_transaction_factory()
                    ->GetSession()
                    ->http_auth_cache()
                    ->GetEntriesSizeForTesting());
}

// The POST payload request must set `LOAD_DO_NOT_USE_EMBEDDED_IDENTITY` (and
// `PrepareUploadRequestCallback` is only invoked for the payload request, not
// the OPTIONS preflight).
TEST_F(ReportingUploaderTest, PayloadDisallowsEmbeddedIdentity) {
  server_.RegisterRequestHandler(base::BindRepeating(&AllowPreflight));
  server_.RegisterRequestHandler(base::BindRepeating(&ReturnResponse, HTTP_OK));
  ASSERT_TRUE(server_.Start());

  std::vector<std::string> observed_methods;
  auto uploader = ReportingUploader::Create(
      context_.get(), base::BindRepeating(
                          [](std::vector<std::string>* methods,
                             const GURL& target_url, URLRequest* request) {
                            methods->push_back(request->method());
                            EXPECT_TRUE(request->load_flags() &
                                        LOAD_DO_NOT_USE_EMBEDDED_IDENTITY);
                          },
                          &observed_methods));

  TestUploadCallback callback;
  uploader->StartUpload(kOrigin, server_.GetURL("/"),
                        IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                        kUploadBody, 0, /*eligible_for_credentials=*/false,
                        callback.callback());
  callback.WaitForCall();

  EXPECT_EQ(ReportingUploader::Outcome::SUCCESS, callback.outcome());
  EXPECT_EQ((std::vector<std::string>{"POST"}), observed_methods);
}

// Cross-origin OPTIONS preflight requests must not use credentials embedded in
// the URL, nor add those credentials to the `HttpAuthCache`.
TEST_F(ReportingUploaderTest, PreflightDontUseEmbeddedCredentials) {
  std::atomic<int> request_count = 0;
  std::atomic<int> authorized_request_count = 0;
  server_.RegisterRequestHandler(base::BindRepeating(
      &ReturnAuthChallenge, &request_count, &authorized_request_count));
  ASSERT_TRUE(server_.Start());

  TestUploadCallback callback;
  uploader_->StartUpload(
      kOrigin, ReplaceUrlCredentials(server_.GetURL("/"), "user", "pass"),
      IsolationInfo::CreateTransient(/*nonce=*/std::nullopt), kUploadBody, 0,
      /*eligible_for_credentials=*/false, callback.callback());
  callback.WaitForCall();

  ASSERT_TRUE(server_.ShutdownAndWaitUntilComplete());

  EXPECT_EQ(ReportingUploader::Outcome::FAILURE, callback.outcome());
  EXPECT_EQ(1, request_count.load(std::memory_order_relaxed));
  EXPECT_EQ(0, authorized_request_count.load(std::memory_order_relaxed));
  EXPECT_EQ(0u, context_->http_transaction_factory()
                    ->GetSession()
                    ->http_auth_cache()
                    ->GetEntriesSizeForTesting());
}

void CheckNoCookie(const test_server::HttpRequest& request) {
  auto it = request.headers.find("Cookie");
  EXPECT_TRUE(it == request.headers.end());
}

TEST_F(ReportingUploaderTest, DontSendCookies) {
  server_.RegisterRequestMonitor(base::BindRepeating(&CheckNoCookie));
  server_.RegisterRequestHandler(base::BindRepeating(&AllowPreflight));
  server_.RegisterRequestHandler(base::BindRepeating(&ReturnResponse, HTTP_OK));
  ASSERT_TRUE(server_.Start());

  ResultSavingCookieCallback<CookieAccessResult> cookie_callback;
  GURL url = server_.GetURL("/");
  auto cookie = CanonicalCookie::CreateForTesting(
      url, "foo=bar; SameSite=None; Secure;", base::Time::Now(),
      CookieSourceType::kOther);
  context_->cookie_store()->SetCanonicalCookieAsync(
      std::move(cookie), url, CookieOptions::MakeAllInclusive(),
      cookie_callback.MakeCallback(), /*cookie_access_result=*/std::nullopt);
  cookie_callback.WaitUntilDone();
  ASSERT_TRUE(cookie_callback.result().status.IsInclude());

  TestUploadCallback upload_callback;
  uploader_->StartUpload(kOrigin, server_.GetURL("/"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, upload_callback.callback());
  upload_callback.WaitForCall();

  EXPECT_EQ(ReportingUploader::Outcome::SUCCESS, upload_callback.outcome());
}

TEST_F(ReportingUploaderTest, NonGeneralPartitionDontSendCookies) {
  server_.RegisterRequestMonitor(base::BindRepeating(&CheckNoCookie));
  server_.RegisterRequestHandler(base::BindRepeating(&ReturnResponse, HTTP_OK));
  ASSERT_TRUE(server_.Start());

  ResultSavingCookieCallback<CookieAccessResult> cookie_callback;
  GURL url = server_.GetURL("/");
  auto cookie = CanonicalCookie::CreateForTesting(
      url, "foo=bar; SameSite=None; Secure;", base::Time::Now(),
      CookieSourceType::kOther);
  context_->cookie_store()->SetCanonicalCookieAsync(
      std::move(cookie), url, CookieOptions::MakeAllInclusive(),
      cookie_callback.MakeCallback(), /*cookie_access_result=*/std::nullopt);
  cookie_callback.WaitUntilDone();
  ASSERT_TRUE(cookie_callback.result().status.IsInclude());

  TestUploadCallback upload_callback;
  url::Origin server_origin = url::Origin::Create(url);
  uploader_->StartUpload(
      server_origin, url,
      IsolationInfo::Create(
          IsolationInfo::RequestType::kOther, server_origin, server_origin,
          SiteForCookies(), /*nonce=*/std::nullopt,
          NetworkIsolationPartition::kFedCmUncredentialedRequests),
      kUploadBody, 0, /*eligible_for_credentials=*/true,
      upload_callback.callback());
  upload_callback.WaitForCall();

  EXPECT_EQ(ReportingUploader::Outcome::SUCCESS, upload_callback.outcome());
}

void CheckSameSiteNoneCookieOnly(const test_server::HttpRequest& request) {
  auto it = request.headers.find("Cookie");
  ASSERT_TRUE(it != request.headers.end());
  EXPECT_EQ("samesite_none=bar", it->second);
}

TEST_F(ReportingUploaderTest,
       SharedWorkerSameSiteCookiesNonePartitionSendSameSiteNoneCookiesOnly) {
  server_.RegisterRequestMonitor(
      base::BindRepeating(&CheckSameSiteNoneCookieOnly));
  server_.RegisterRequestHandler(base::BindRepeating(&ReturnResponse, HTTP_OK));
  ASSERT_TRUE(server_.Start());

  GURL url = server_.GetURL("/");
  {
    ResultSavingCookieCallback<CookieAccessResult> cookie_callback;
    auto cookie = CanonicalCookie::CreateForTesting(
        url, "samesite_none=bar; SameSite=None; Secure;", base::Time::Now(),
        CookieSourceType::kOther);
    context_->cookie_store()->SetCanonicalCookieAsync(
        std::move(cookie), url, CookieOptions::MakeAllInclusive(),
        cookie_callback.MakeCallback(), /*cookie_access_result=*/std::nullopt);
    cookie_callback.WaitUntilDone();
    ASSERT_TRUE(cookie_callback.result().status.IsInclude());
  }
  {
    ResultSavingCookieCallback<CookieAccessResult> cookie_callback;
    auto cookie = CanonicalCookie::CreateForTesting(
        url, "samesite_lax=baz; SameSite=Lax; Secure;", base::Time::Now(),
        CookieSourceType::kOther);
    context_->cookie_store()->SetCanonicalCookieAsync(
        std::move(cookie), url, CookieOptions::MakeAllInclusive(),
        cookie_callback.MakeCallback(), /*cookie_access_result=*/std::nullopt);
    cookie_callback.WaitUntilDone();
    ASSERT_TRUE(cookie_callback.result().status.IsInclude());
  }

  TestUploadCallback upload_callback;
  url::Origin server_origin = url::Origin::Create(url);
  uploader_->StartUpload(
      server_origin, url,
      IsolationInfo::Create(
          IsolationInfo::RequestType::kOther, server_origin, server_origin,
          SiteForCookies(), /*nonce=*/std::nullopt,
          NetworkIsolationPartition::kSharedWorkerSameSiteCookiesNone),
      kUploadBody, 0, /*eligible_for_credentials=*/true,
      upload_callback.callback());
  upload_callback.WaitForCall();

  EXPECT_EQ(ReportingUploader::Outcome::SUCCESS, upload_callback.outcome());
}

std::unique_ptr<test_server::HttpResponse> SendSameSiteNoneCookie(
    const test_server::HttpRequest& request) {
  auto response = std::make_unique<test_server::BasicHttpResponse>();
  response->set_code(HTTP_OK);
  response->AddCustomHeader("Set-Cookie", "foo=bar; SameSite=None; Secure;");
  response->set_content("");
  response->set_content_type("text/plain");
  return std::move(response);
}

TEST_F(ReportingUploaderTest, DontSaveCookies) {
  server_.RegisterRequestHandler(base::BindRepeating(&AllowPreflight));
  server_.RegisterRequestHandler(base::BindRepeating(&SendSameSiteNoneCookie));
  ASSERT_TRUE(server_.Start());

  TestUploadCallback upload_callback;
  uploader_->StartUpload(kOrigin, server_.GetURL("/"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, upload_callback.callback());
  upload_callback.WaitForCall();

  EXPECT_EQ(ReportingUploader::Outcome::SUCCESS, upload_callback.outcome());

  GetCookieListCallback cookie_callback;
  context_->cookie_store()->GetCookieListWithOptionsAsync(
      server_.GetURL("/"), CookieOptions::MakeAllInclusive(),
      CookiePartitionKeyCollection(),
      base::BindOnce(&GetCookieListCallback::Run,
                     base::Unretained(&cookie_callback)));
  cookie_callback.WaitUntilDone();

  EXPECT_TRUE(cookie_callback.cookies().empty());
}

TEST_F(ReportingUploaderTest, NonGeneralPartitionDontSaveCookies) {
  server_.RegisterRequestHandler(base::BindRepeating(&SendSameSiteNoneCookie));
  ASSERT_TRUE(server_.Start());

  TestUploadCallback upload_callback;
  GURL url = server_.GetURL("/");
  url::Origin server_origin = url::Origin::Create(url);
  uploader_->StartUpload(
      server_origin, url,
      IsolationInfo::Create(
          IsolationInfo::RequestType::kOther, server_origin, server_origin,
          SiteForCookies(),
          /*nonce=*/std::nullopt,
          NetworkIsolationPartition::kFedCmUncredentialedRequests),
      kUploadBody, 0, /*eligible_for_credentials=*/true,
      upload_callback.callback());
  upload_callback.WaitForCall();

  EXPECT_EQ(ReportingUploader::Outcome::SUCCESS, upload_callback.outcome());

  GetCookieListCallback cookie_callback;
  context_->cookie_store()->GetCookieListWithOptionsAsync(
      url, CookieOptions::MakeAllInclusive(), CookiePartitionKeyCollection(),
      base::BindOnce(&GetCookieListCallback::Run,
                     base::Unretained(&cookie_callback)));
  cookie_callback.WaitUntilDone();

  EXPECT_TRUE(cookie_callback.cookies().empty());
}

std::unique_ptr<test_server::HttpResponse> ReturnCacheableResponse(
    int* request_count_out,
    const test_server::HttpRequest& request) {
  ++*request_count_out;
  auto response = std::make_unique<test_server::BasicHttpResponse>();
  response->set_code(HTTP_OK);
  response->AddCustomHeader("Cache-Control", "max-age=86400");
  response->set_content("");
  response->set_content_type("text/plain");
  return std::move(response);
}

// TODO(juliatuttle): This passes even if the uploader doesn't set
// LOAD_DISABLE_CACHE. Maybe that's okay -- Chromium might not cache POST
// responses ever -- but this test should either not exist or be sure that it is
// testing actual functionality, not a default.
TEST_F(ReportingUploaderTest, DontCacheResponse) {
  int request_count = 0;
  server_.RegisterRequestHandler(base::BindRepeating(&AllowPreflight));
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnCacheableResponse, &request_count));
  ASSERT_TRUE(server_.Start());

  {
    TestUploadCallback callback;
    uploader_->StartUpload(
        kOrigin, server_.GetURL("/"),
        IsolationInfo::CreateTransient(/*nonce=*/std::nullopt), kUploadBody, 0,
        false, callback.callback());
    callback.WaitForCall();
  }
  EXPECT_EQ(1, request_count);

  {
    TestUploadCallback callback;
    uploader_->StartUpload(
        kOrigin, server_.GetURL("/"),
        IsolationInfo::CreateTransient(/*nonce=*/std::nullopt), kUploadBody, 0,
        false, callback.callback());
    callback.WaitForCall();
  }
  EXPECT_EQ(2, request_count);
}

// Create two requests with the same NetworkAnonymizationKey, and one request
// with a different one, and make sure only the requests with the same
// NetworkAnonymizationKey share a socket.
TEST_F(ReportingUploaderTest, RespectsNetworkAnonymizationKey) {
  // While network state partitioning is not needed for reporting code to
  // respect NetworkAnonymizationKey, this test works by ensuring that
  // Reporting's NetworkAnonymizationKey makes it to the socket pool layer and
  // is respected there, so this test needs to enable
  // network state partitioning.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kPartitionConnectionsByNetworkIsolationKey);

  const SchemefulSite kSite1 = SchemefulSite(kOrigin);
  const SchemefulSite kSite2(GURL("https://origin2/"));
  ASSERT_NE(kSite1, kSite2);
  const url::Origin kSiteOrigin1 = url::Origin::Create(kSite1.GetURL());
  const url::Origin kSiteOrigin2 = url::Origin::Create(kSite2.GetURL());
  const IsolationInfo kIsolationInfo1 =
      IsolationInfo::Create(net::IsolationInfo::RequestType::kOther,
                            kSiteOrigin1, kSiteOrigin1, net::SiteForCookies());
  const IsolationInfo kIsolationInfo2 =
      IsolationInfo::Create(net::IsolationInfo::RequestType::kOther,
                            kSiteOrigin2, kSiteOrigin2, net::SiteForCookies());

  MockClientSocketFactory socket_factory;
  auto context_builder = CreateTestURLRequestContextBuilder();
  context_builder->set_client_socket_factory_for_testing(&socket_factory);
  auto context = context_builder->Build();

  // First socket handles first and third requests.
  MockWrite writes1[] = {
      MockWrite(SYNCHRONOUS, 0,
                "POST /1 HTTP/1.1\r\n"
                "Host: origin\r\n"
                "Connection: keep-alive\r\n"
                "Content-Length: 2\r\n"
                "Content-Type: application/reports+json\r\n"
                "Origin: https://origin\r\n"
                "User-Agent: \r\n"
                "Accept-Encoding: gzip, deflate\r\n"
                "Accept-Language: en-us,fr\r\n\r\n"),
      MockWrite(SYNCHRONOUS, 1, kUploadBody),
      MockWrite(SYNCHRONOUS, 3,
                "POST /3 HTTP/1.1\r\n"
                "Host: origin\r\n"
                "Connection: keep-alive\r\n"
                "Content-Length: 2\r\n"
                "Content-Type: application/reports+json\r\n"
                "Origin: https://origin\r\n"
                "User-Agent: \r\n"
                "Accept-Encoding: gzip, deflate\r\n"
                "Accept-Language: en-us,fr\r\n\r\n"),
      MockWrite(SYNCHRONOUS, 4, kUploadBody),
  };
  MockRead reads1[] = {
      MockRead(SYNCHRONOUS, 2,
               "HTTP/1.1 200 OK\r\n"
               "Connection: Keep-Alive\r\n"
               "Content-Length: 0\r\n\r\n"),
      MockRead(SYNCHRONOUS, 5,
               "HTTP/1.1 200 OK\r\n"
               "Connection: Keep-Alive\r\n"
               "Content-Length: 0\r\n\r\n"),
  };
  SequencedSocketData data1(reads1, writes1);
  socket_factory.AddSocketDataProvider(&data1);
  SSLSocketDataProvider ssl_data1(ASYNC, OK);
  socket_factory.AddSSLSocketDataProvider(&ssl_data1);

  // Second socket handles second request.
  MockWrite writes2[] = {
      MockWrite(SYNCHRONOUS, 0,
                "POST /2 HTTP/1.1\r\n"
                "Host: origin\r\n"
                "Connection: keep-alive\r\n"
                "Content-Length: 2\r\n"
                "Content-Type: application/reports+json\r\n"
                "Origin: https://origin\r\n"
                "User-Agent: \r\n"
                "Accept-Encoding: gzip, deflate\r\n"
                "Accept-Language: en-us,fr\r\n\r\n"),
      MockWrite(SYNCHRONOUS, 1, kUploadBody),
  };
  MockRead reads2[] = {
      MockRead(SYNCHRONOUS, 2,
               "HTTP/1.1 200 OK\r\n"
               "Connection: Keep-Alive\r\n"
               "Content-Length: 0\r\n\r\n"),
  };
  SequencedSocketData data2(reads2, writes2);
  socket_factory.AddSocketDataProvider(&data2);
  SSLSocketDataProvider ssl_data2(ASYNC, OK);
  socket_factory.AddSSLSocketDataProvider(&ssl_data2);

  TestUploadCallback callback1;
  std::unique_ptr<ReportingUploader> uploader1 =
      ReportingUploader::Create(context.get());
  uploader1->StartUpload(kOrigin, GURL("https://origin/1"), kIsolationInfo1,
                         kUploadBody, 0, false, callback1.callback());
  callback1.WaitForCall();
  EXPECT_EQ(ReportingUploader::Outcome::SUCCESS, callback1.outcome());

  // Start two more requests in parallel. The first started uses a different
  // NetworkAnonymizationKey, so should create a new socket, while the second
  // one gets the other socket. Start in parallel to make sure that a new socket
  // isn't created just because the first is returned to the socket pool
  // asynchronously.
  TestUploadCallback callback2;
  std::unique_ptr<ReportingUploader> uploader2 =
      ReportingUploader::Create(context.get());
  uploader2->StartUpload(kOrigin, GURL("https://origin/2"), kIsolationInfo2,
                         kUploadBody, 0, false, callback2.callback());
  TestUploadCallback callback3;
  std::unique_ptr<ReportingUploader> uploader3 =
      ReportingUploader::Create(context.get());
  uploader3->StartUpload(kOrigin, GURL("https://origin/3"), kIsolationInfo1,
                         kUploadBody, 0, false, callback3.callback());

  callback2.WaitForCall();
  EXPECT_EQ(ReportingUploader::Outcome::SUCCESS, callback2.outcome());

  callback3.WaitForCall();
  EXPECT_EQ(ReportingUploader::Outcome::SUCCESS, callback3.outcome());
}

TEST_F(ReportingUploaderTest, PrepareUploadRequestCallback) {
  server_.RegisterRequestMonitor(base::BindRepeating(&CheckExtraHeader));
  server_.RegisterRequestHandler(base::BindRepeating(&AllowPreflight));
  server_.RegisterRequestHandler(base::BindRepeating(&ReturnResponse, HTTP_OK));
  ASSERT_TRUE(server_.Start());

  int prepare_count = 0;
  auto uploader = ReportingUploader::Create(
      context_.get(),
      base::BindRepeating(&PrepareUploadRequest, &prepare_count));

  TestUploadCallback callback;
  uploader->StartUpload(kOrigin, server_.GetURL("/"),
                        IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                        kUploadBody, 0, false, callback.callback());
  callback.WaitForCall();

  // The callback should be invoked only for the payload request, not the
  // OPTIONS preflight.
  EXPECT_EQ(1, prepare_count);
  EXPECT_EQ(ReportingUploader::Outcome::SUCCESS, callback.outcome());
}

TEST_F(ReportingUploaderTest, PreflightRedirectFails) {
  bool redirect_followed = false;
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnRedirect, kRedirectPath));
  server_.RegisterRequestHandler(
      base::BindRepeating(&CheckRedirect, &redirect_followed));
  ASSERT_TRUE(server_.Start());

  TestUploadCallback callback;
  uploader_->StartUpload(kOrigin, server_.GetURL("/"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, callback.callback());
  callback.WaitForCall();

  EXPECT_FALSE(redirect_followed);
  EXPECT_EQ(ReportingUploader::Outcome::FAILURE, callback.outcome());
}

TEST_F(ReportingUploaderTest, PrepareUploadRequestCallbackOnPayloadRedirect) {
  std::atomic<bool> saw_header_on_initial_post = false;
  std::atomic<bool> saw_header_on_redirected_request = false;
  server_.RegisterRequestMonitor(base::BindRepeating(
      [](std::atomic<bool>* saw_initial,
         std::atomic<bool>* saw_redirected_header,
         const test_server::HttpRequest& request) {
        if (request.method == test_server::METHOD_OPTIONS) {
          return;
        }
        bool has_header = request.headers.contains("Foo");
        if (request.relative_url == "/") {
          saw_initial->store(has_header, std::memory_order_relaxed);
        } else if (request.relative_url == kRedirectPath) {
          saw_redirected_header->store(has_header, std::memory_order_relaxed);
        }
      },
      &saw_header_on_initial_post, &saw_header_on_redirected_request));
  server_.RegisterRequestHandler(base::BindRepeating(&AllowPreflight));
  server_.RegisterRequestHandler(
      base::BindRepeating(&ReturnRedirect, kRedirectPath));
  bool followed = false;
  server_.RegisterRequestHandler(
      base::BindRepeating(&CheckRedirect, &followed));
  ASSERT_TRUE(server_.Start());

  std::vector<GURL> prepared_urls;
  auto uploader = ReportingUploader::Create(
      context_.get(), base::BindRepeating(
                          [](std::vector<GURL>* urls, const GURL& target_url,
                             URLRequest* request) {
                            urls->push_back(target_url);
                            request->RemoveRequestHeaderByName("Foo");
                            if (target_url.path() == "/") {
                              request->SetExtraRequestHeaderByName("Foo", "Bar",
                                                                   true);
                            }
                          },
                          &prepared_urls));

  const GURL initial_url = server_.GetURL("/");
  const GURL redirect_url = server_.GetURL(kRedirectPath);

  TestUploadCallback callback;
  uploader->StartUpload(kOrigin, initial_url,
                        IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                        kUploadBody, 0, false, callback.callback());
  callback.WaitForCall();

  ASSERT_TRUE(server_.ShutdownAndWaitUntilComplete());

  EXPECT_TRUE(followed);
  EXPECT_EQ(ReportingUploader::Outcome::SUCCESS, callback.outcome());
  EXPECT_TRUE(saw_header_on_initial_post.load(std::memory_order_relaxed));
  EXPECT_FALSE(
      saw_header_on_redirected_request.load(std::memory_order_relaxed));
  EXPECT_EQ((std::vector<GURL>{initial_url, redirect_url}), prepared_urls);
}

// A `URLRequestJob` that remains pending until killed, and when killed
// synchronously fails its sibling job (if still alive) to exercise re-entrant
// `URLRequest::Delegate::OnResponseStarted()` calls during teardown.
class ReentrantKillJob : public URLRequestJob {
 public:
  ReentrantKillJob(URLRequest* request, int* synchronous_failure_count)
      : URLRequestJob(request),
        synchronous_failure_count_(synchronous_failure_count) {}
  ~ReentrantKillJob() override = default;

  void set_sibling(base::WeakPtr<ReentrantKillJob> sibling) {
    sibling_ = std::move(sibling);
  }

  base::WeakPtr<ReentrantKillJob> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

  void Start() override {}

  void Kill() override {
    URLRequestJob::Kill();
    if (sibling_) {
      sibling_->FailSynchronously();
    }
  }

 private:
  void FailSynchronously() {
    sibling_.reset();
    if (!is_done() && !has_response_started()) {
      ++(*synchronous_failure_count_);
      NotifyStartError(ERR_CONNECTION_CLOSED);
    }
  }

  raw_ptr<int> synchronous_failure_count_;
  base::WeakPtr<ReentrantKillJob> sibling_;
  base::WeakPtrFactory<ReentrantKillJob> weak_factory_{this};
};

class ReentrantKillInterceptor : public URLRequestInterceptor {
 public:
  explicit ReentrantKillInterceptor(int* synchronous_failure_count)
      : synchronous_failure_count_(synchronous_failure_count) {}
  ~ReentrantKillInterceptor() override = default;

  std::unique_ptr<URLRequestJob> MaybeInterceptRequest(
      URLRequest* request) const override {
    auto job =
        std::make_unique<ReentrantKillJob>(request, synchronous_failure_count_);
    if (!first_job_) {
      first_job_ = job->GetWeakPtr();
    } else {
      first_job_->set_sibling(job->GetWeakPtr());
      job->set_sibling(first_job_);
    }
    return job;
  }

 private:
  raw_ptr<int> synchronous_failure_count_;
  mutable base::WeakPtr<ReentrantKillJob> first_job_;
};

TEST_F(ReportingUploaderTest, OnShutdownWithReentrantCompletion) {
  int synchronous_failure_count = 0;
  base::ScopedClosureRunner clear_filter(base::BindOnce(
      []() { URLRequestFilter::GetInstance()->ClearHandlers(); }));
  URLRequestFilter::GetInstance()->AddHostnameInterceptor(
      "https", "origin",
      std::make_unique<ReentrantKillInterceptor>(&synchronous_failure_count));

  TestUploadCallback callback1;
  uploader_->StartUpload(kOrigin, GURL("https://origin/1"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, callback1.callback());
  TestUploadCallback callback2;
  uploader_->StartUpload(kOrigin, GURL("https://origin/2"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, callback2.callback());
  EXPECT_EQ(2, uploader_->GetPendingUploadCountForTesting());

  // Canceling one request during `OnShutdown()` synchronously triggers
  // `OnResponseStarted()` on the other request. This must not mutate or
  // corrupt the map while it is being cleared.
  uploader_->OnShutdown();

  EXPECT_EQ(1, synchronous_failure_count);
  EXPECT_EQ(0, uploader_->GetPendingUploadCountForTesting());
  EXPECT_FALSE(callback1.called());
  EXPECT_FALSE(callback2.called());
}

TEST_F(ReportingUploaderTest, DestructorWithReentrantCompletion) {
  int synchronous_failure_count = 0;
  base::ScopedClosureRunner clear_filter(base::BindOnce(
      []() { URLRequestFilter::GetInstance()->ClearHandlers(); }));
  URLRequestFilter::GetInstance()->AddHostnameInterceptor(
      "https", "origin",
      std::make_unique<ReentrantKillInterceptor>(&synchronous_failure_count));

  TestUploadCallback callback1;
  uploader_->StartUpload(kOrigin, GURL("https://origin/1"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, callback1.callback());
  TestUploadCallback callback2;
  uploader_->StartUpload(kOrigin, GURL("https://origin/2"),
                         IsolationInfo::CreateTransient(/*nonce=*/std::nullopt),
                         kUploadBody, 0, false, callback2.callback());
  EXPECT_EQ(2, uploader_->GetPendingUploadCountForTesting());

  // Destroying the uploader cancels pending requests and runs failure
  // callbacks. A synchronous `OnResponseStarted()` on a sibling request during
  // teardown must not mutate the map or invoke its callback a second time.
  uploader_.reset();

  EXPECT_EQ(1, synchronous_failure_count);
  EXPECT_TRUE(callback1.called());
  EXPECT_EQ(ReportingUploader::Outcome::FAILURE, callback1.outcome());
  EXPECT_TRUE(callback2.called());
  EXPECT_EQ(ReportingUploader::Outcome::FAILURE, callback2.outcome());
}

}  // namespace
}  // namespace net
