// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/check.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/pattern.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/values_test_util.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "content/browser/bad_message.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/site_instance_impl.h"
#include "content/browser/webid/delegation/jwt_signer.h"
#include "content/browser/webid/delegation/sd_jwt.h"
#include "content/browser/webid/fake_dialog_controller.h"
#include "content/browser/webid/identity_registry.h"
#include "content/browser/webid/in_memory_federated_permission_context.h"
#include "content/browser/webid/request_handler.h"
#include "content/browser/webid/request_service.h"
#include "content/browser/webid/test/mock_dialog_controller.h"
#include "content/browser/webid/test/mock_digital_identity_provider.h"
#include "content/browser/webid/test/mock_modal_dialog_view_delegate.h"
#include "content/browser/webid/test/webid_test_content_browser_client.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/webid/autofill_source.h"
#include "content/public/browser/webid/dialog_controller.h"
#include "content/public/browser/webid/email_verifier.h"
#include "content/public/browser/webid/federated_embedder_login_request.h"
#include "content/public/browser/webid/identity_credential_source.h"
#include "content/public/browser/webid/identity_request_account.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/test_devtools_protocol_client.h"
#include "content/shell/browser/shell.h"
#include "content/test/content_browser_test_utils_internal.h"
#include "crypto/sha2.h"
#include "net/base/features.h"
#include "net/base/net_errors.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/http/structured_headers.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/network/public/cpp/cors/cors.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/network_switches.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/webid/login_status_account.h"
#include "third_party/blink/public/mojom/webid/email_verification_request.mojom-shared.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content {

using ::testing::_;
using ::testing::Eq;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::WithArg;
using ::testing::WithArgs;
using DigitalCredential = DigitalIdentityProvider::DigitalCredential;
using net::EmbeddedTestServer;
using net::HttpStatusCode;
using net::test_server::BasicHttpResponse;
using net::test_server::HttpMethod;
using net::test_server::HttpRequest;
using net::test_server::HttpResponse;

namespace {

constexpr char kRpHostName[] = "rp.example";

// Use localhost for IDP so that the well-known file can be fetched from the
// test server's custom port. IdpNetworkRequestManager::ComputeWellKnownUrl()
// does not enforce a specific port if the IDP is localhost.
constexpr char kIdpOrigin[] = "https://127.0.0.1";

constexpr char kOtherIdpHostname[] = "idp2.example";

constexpr char kExpectedConfigPath[] = "/fedcm.json";
constexpr char kExpectedWellKnownPath[] = "/.well-known/web-identity";
constexpr char kTestContentType[] = "application/json";
constexpr char kIdpForbiddenHeader[] = "Sec-FedCM-CSRF";

static constexpr char kSetLoginHeader[] = "Set-Login";
static constexpr char kLoggedInHeaderValue[] = "logged-in";
static constexpr char kLoggedOutHeaderValue[] = "logged-out";

// Token value in //content/test/data/id_assertion_endpoint.json
constexpr char kToken[] = "[not a real token]";

constexpr char kJsErrorPrefix[] = "a JavaScript error:";

// Extracts error from `result` removing `kJsErrorPrefix` and removing leading
// and trailing whitespace and quotes.
std::string ExtractJsError(const EvalJsResult& result) {
  if (result.is_ok()) {
    return "";
  }
  if (!base::StartsWith(result.ExtractError(), kJsErrorPrefix)) {
    return result.ExtractError();
  }

  std::string error_message =
      result.ExtractError().substr(strlen(kJsErrorPrefix));
  base::TrimString(error_message, "\n \"", &error_message);
  return error_message;
}

bool IsGetRequestWithPath(const HttpRequest& request,
                          const std::string& expected_path) {
  return request.method == HttpMethod::METHOD_GET &&
         request.relative_url == expected_path;
}

// This class implements the IdP logic, and responds to requests sent to the
// test HTTP server.
class IdpTestServer {
 public:
  struct ConfigDetails {
    HttpStatusCode status_code;
    std::string content_type;
    std::string accounts_endpoint_url;
    std::string client_metadata_endpoint_url;
    std::string id_assertion_endpoint_url;
    std::string vc_issuance_endpoint_url;
    std::string metrics_endpoint_url;
    std::string login_url;
    std::vector<std::string> federations;
    std::map<std::string,
             base::RepeatingCallback<std::unique_ptr<HttpResponse>(
                 const HttpRequest&)>>
        servlets;
    std::string disconnect_endpoint_url;
    std::string formats = "[\"vc+sd-jwt\"]";
  };

  IdpTestServer() = default;
  ~IdpTestServer() = default;

  IdpTestServer(const IdpTestServer&) = delete;
  IdpTestServer& operator=(const IdpTestServer&) = delete;

  std::unique_ptr<HttpResponse> HandleRequest(const HttpRequest& request) {
    // RP files are fetched from the /test base directory. Assume anything
    // to other paths is directed to the IdP.
    if (request.relative_url.rfind("/test", 0) == 0) {
      return nullptr;
    }

    if (request.relative_url.rfind("/header/", 0) == 0) {
      return BuildIdpHeaderResponse(request);
    }

    if (request.all_headers.find(kIdpForbiddenHeader) != std::string::npos) {
      EXPECT_EQ(request.headers.at(kIdpForbiddenHeader), "?1");
    }

    auto response = std::make_unique<BasicHttpResponse>();
    if (IsGetRequestWithPath(request, kExpectedConfigPath)) {
      ++idp_request_count_;
      BuildConfigResponseFromDetails(*response.get(), config_details_);
      return response;
    }

    if (IsGetRequestWithPath(request, kExpectedWellKnownPath)) {
      ++idp_request_count_;
      BuildWellKnownResponse(*response.get());
      return response;
    }

    if (config_details_.servlets[request.relative_url]) {
      ++idp_request_count_;
      return config_details_.servlets[request.relative_url].Run(request);
    }

    return nullptr;
  }

  int idp_request_count() const { return idp_request_count_.load(); }
  void ResetIdpRequestCount() { idp_request_count_.store(0); }

  std::unique_ptr<HttpResponse> BuildIdpHeaderResponse(
      const HttpRequest& request) {
    auto response = std::make_unique<BasicHttpResponse>();
    if (request.relative_url.find("/header/signin") != std::string::npos) {
      response->AddCustomHeader(kSetLoginHeader, kLoggedInHeaderValue);
    } else if (request.relative_url.find("/header/signout") !=
               std::string::npos) {
      response->AddCustomHeader(kSetLoginHeader, kLoggedOutHeaderValue);
    } else {
      return nullptr;
    }
    response->set_code(net::HTTP_OK);
    response->set_content_type("text/plain");
    response->set_content("Header sent.");
    return response;
  }

  void SetConfigResponseDetails(ConfigDetails details) {
    config_details_ = details;
  }

 private:
  void BuildConfigResponseFromDetails(BasicHttpResponse& response,
                                      const ConfigDetails& details) {
    std::map<std::string, std::string> map = {
        {"accounts_endpoint", "\"" + details.accounts_endpoint_url + "\""},
        {"client_metadata_endpoint",
         "\"" + details.client_metadata_endpoint_url + "\""},
        {"id_assertion_endpoint",
         "\"" + details.id_assertion_endpoint_url + "\""},
        {"vc_issuance_endpoint",
         "\"" + details.vc_issuance_endpoint_url + "\""},
        {"login_url", "\"" + details.login_url + "\""},
        {"metrics_endpoint", "\"" + details.metrics_endpoint_url + "\""},
        {"formats", details.formats},
    };
    if (!details.disconnect_endpoint_url.empty()) {
      map["disconnect_endpoint"] =
          "\"" + details.disconnect_endpoint_url + "\"";
    }
    std::string content = ConvertToJsonDictionary(map, details.federations);
    response.set_code(details.status_code);
    response.set_content(content);
    response.set_content_type(details.content_type);
  }

  void BuildWellKnownResponse(BasicHttpResponse& response) {
    std::string content = base::StringPrintf("{\"provider_urls\": [\"%s\"]}",
                                             kExpectedConfigPath);
    response.set_code(net::HTTP_OK);
    response.set_content(content);
    response.set_content_type("application/json");
  }

  std::string ConvertToJsonDictionary(
      const std::map<std::string, std::string>& data,
      const std::vector<std::string>& federations) {
    std::string out = "{";
    for (auto it : data) {
      out += "\"" + it.first + "\":" + it.second + ",";
    }
    if (!federations.empty()) {
      out += "\"federations\":[";
      for (const auto& federation : federations) {
        out += "\"" + federation + "\",";
      }
      out[out.length() - 1] = ']';
      // Adding comma which will be replaced when setting '}'.
      out += ",";
    }
    out[out.length() - 1] = '}';
    return out;
  }

  ConfigDetails config_details_;
  std::atomic<int> idp_request_count_{0};
};

class TestFederatedIdentityModalDialogViewDelegate
    : public NiceMock<webid::MockModalDialogViewDelegate> {
 public:
  base::OnceClosure closure_;
  bool closed_{false};

  void SetClosure(base::OnceClosure closure) { closure_ = std::move(closure); }

  void OnClose() override {
    DCHECK(closure_);
    std::move(closure_).Run();
    closed_ = true;
  }

  base::WeakPtr<TestFederatedIdentityModalDialogViewDelegate> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<TestFederatedIdentityModalDialogViewDelegate>
      weak_ptr_factory_{this};
};

}  // namespace

class WebIdBrowserTest : public ContentBrowserTest {
 public:
  WebIdBrowserTest() = default;
  ~WebIdBrowserTest() override = default;

  WebIdBrowserTest(const WebIdBrowserTest&) = delete;
  WebIdBrowserTest& operator=(const WebIdBrowserTest&) = delete;

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");

    idp_server_ = std::make_unique<IdpTestServer>();
    https_server().SetCertHostnames({kRpHostName, kOtherIdpHostname});
    https_server().ServeFilesFromSourceDirectory(GetTestDataFilePath());
    https_server().RegisterRequestHandler(base::BindRepeating(
        &IdpTestServer::HandleRequest, base::Unretained(idp_server_.get())));
    ASSERT_TRUE(https_server().Start());

    EXPECT_TRUE(NavigateToURL(
        shell(), https_server().GetURL(kRpHostName, "/title1.html")));

    test_browser_client_ =
        std::make_unique<webid::WebIdTestContentBrowserClient>();
    SetTestIdentityRequestDialogController("not_real_account");
    SetTestModalDialogViewDelegate();
  }

  void TearDown() override { ContentBrowserTest::TearDown(); }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    std::vector<base::test::FeatureRef> features;

    // kSplitCacheByNetworkIsolationKey feature is needed to verify
    // that the network shard for fetching the config file is different
    // from that used for other IdP transactions, to prevent data leakage.
    features.push_back(net::features::kSplitCacheByNetworkIsolationKey);
    features.push_back(features::kFedCm);
    scoped_feature_list_.InitWithFeatures(features, {});
  }

  net::EmbeddedTestServer& https_server() { return https_server_; }

  std::string IdpRootUrl() {
    return std::string(kIdpOrigin) + ":" +
           base::NumberToString(https_server().port());
  }

  std::string BaseIdpUrl() { return IdpRootUrl() + "/fedcm.json"; }

  std::string BaseRpUrl() {
    return https_server().GetOrigin(kRpHostName).Serialize();
  }

  std::string GetBasicRequestString() {
    return R"(
        (async () => {
          var x = (await navigator.credentials.get({
            identity: {
              providers: [{
                configURL: ')" +
           BaseIdpUrl() + R"(',
                clientId: 'client_id_1',
                nonce: '12345',
              }]
            }
          }));
          return x.token;
        }) ()
    )";
  }

  IdpTestServer::ConfigDetails BuildValidConfigDetails() {
    std::string accounts_endpoint_url = "/fedcm/accounts_endpoint.json";
    std::string client_metadata_endpoint_url =
        "/fedcm/client_metadata_endpoint.json";
    std::string id_assertion_endpoint_url = "/fedcm/id_assertion_endpoint.json";
    std::string login_url = "/fedcm/login.html";
    std::map<std::string, base::RepeatingCallback<std::unique_ptr<HttpResponse>(
                              const HttpRequest&)>>
        servlets;
    servlets[id_assertion_endpoint_url] = base::BindRepeating(
        [](const HttpRequest& request) -> std::unique_ptr<HttpResponse> {
          EXPECT_EQ(request.method, HttpMethod::METHOD_POST);
          EXPECT_EQ(request.has_content, true);
          auto response = std::make_unique<BasicHttpResponse>();
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/json");
          CHECK(request.headers.contains("Origin"));
          response->AddCustomHeader(
              network::cors::header_names::kAccessControlAllowOrigin,
              request.headers.at("Origin"));
          response->AddCustomHeader(
              network::cors::header_names::kAccessControlAllowCredentials,
              "true");
          // Standard scopes were used, so no extra permission needed.
          // Return a token immediately.
          response->set_content(R"({"token": ")" + std::string(kToken) +
                                R"("})");
          return response;
        });
    return {net::HTTP_OK,
            kTestContentType,
            accounts_endpoint_url,
            client_metadata_endpoint_url,
            id_assertion_endpoint_url,
            /*vc_issuance_endpoint_url=*/std::string(),
            /*metrics_endpoint_url=*/std::string(),
            login_url,
            /*federations=*/{},
            servlets};
  }

  IdpTestServer* idp_server() { return idp_server_.get(); }

  void SetTestIdentityRequestDialogController(
      std::optional<std::string> dialog_selected_account) {
    auto controller = std::make_unique<webid::FakeDialogController>(
        std::move(dialog_selected_account), /*web_contents=*/nullptr);
    test_browser_client_->SetIdentityRequestDialogController(
        std::move(controller));
  }

  void SetTestDigitalIdentityProvider() {
    auto provider = std::make_unique<MockDigitalIdentityProvider>();
    test_browser_client_->SetDigitalIdentityProvider(std::move(provider));
  }

  void SetTestModalDialogViewDelegate() {
    test_modal_dialog_view_delegate_ =
        std::make_unique<TestFederatedIdentityModalDialogViewDelegate>();
    test_browser_client_->SetIdentityRegistry(
        shell()->web_contents(), test_modal_dialog_view_delegate_->GetWeakPtr(),
        GURL(BaseIdpUrl()));
  }

  std::unique_ptr<WebContents> CreateNeverCompositedWebContents() {
    WebContents::CreateParams create_params(
        shell()->web_contents()->GetBrowserContext());
    create_params.initially_hidden = true;
    create_params.is_never_composited = true;
    std::unique_ptr<WebContents> web_contents =
        WebContents::Create(create_params);
    EXPECT_TRUE(web_contents->IsNeverComposited());
    return web_contents;
  }

  webid::InMemoryFederatedPermissionContext* permission_context() {
    BrowserContext* context = shell()->web_contents()->GetBrowserContext();
    return static_cast<webid::InMemoryFederatedPermissionContext*>(
        context->GetFederatedIdentityPermissionContext());
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<webid::WebIdTestContentBrowserClient> test_browser_client_;
  std::unique_ptr<TestFederatedIdentityModalDialogViewDelegate>
      test_modal_dialog_view_delegate_;

 private:
  EmbeddedTestServer https_server_{net::EmbeddedTestServer::TYPE_HTTPS};
  std::unique_ptr<IdpTestServer> idp_server_;
};

class WebIdIdpSigninStatusBrowserTest : public WebIdBrowserTest {
 public:
  webid::InMemoryFederatedPermissionContext* sharing_context() {
    BrowserContext* context = shell()->web_contents()->GetBrowserContext();
    return static_cast<webid::InMemoryFederatedPermissionContext*>(
        context->GetFederatedIdentityPermissionContext());
  }
};

class WebIdLightweightFedcmBrowserTest : public WebIdBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    std::vector<base::test::FeatureRef> features;
    features.push_back(features::kFedCmLightweightMode);
    scoped_feature_list_.InitWithFeatures(features, {});
  }

  webid::InMemoryFederatedPermissionContext* sharing_context() {
    BrowserContext* context = shell()->web_contents()->GetBrowserContext();
    return static_cast<webid::InMemoryFederatedPermissionContext*>(
        context->GetFederatedIdentityPermissionContext());
  }
};

class WebIdIdpSigninStatusForFetchKeepAliveBrowserTest
    : public WebIdBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    scoped_feature_list_.InitWithFeatures(
        {blink::features::kKeepAliveInBrowserMigration}, {});
  }

  webid::InMemoryFederatedPermissionContext* sharing_context() {
    BrowserContext* context = shell()->web_contents()->GetBrowserContext();
    return static_cast<webid::InMemoryFederatedPermissionContext*>(
        context->GetFederatedIdentityPermissionContext());
  }
};

class WebIdIdPRegistryBrowserTest : public WebIdBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    std::vector<base::test::FeatureRef> features;
    features.push_back(net::features::kSplitCacheByNetworkIsolationKey);
    features.push_back(features::kFedCm);
    features.push_back(features::kFedCmIdPRegistration);
    features.push_back(features::kFedCmLightweightMode);

    scoped_feature_list_.InitWithFeatures(features, {});
  }

  webid::InMemoryFederatedPermissionContext* sharing_context() {
    BrowserContext* context = shell()->web_contents()->GetBrowserContext();
    return static_cast<webid::InMemoryFederatedPermissionContext*>(
        context->GetFederatedIdentityPermissionContext());
  }

  void NavigateToIdpToRegisterAndSetLoginStatus(const GURL& configURL) {
    EXPECT_TRUE(NavigateToURL(shell(), configURL));

    std::string script = R"(
          (async () => {
            await IdentityProvider.register(')" +
                         configURL.spec() + R"(');
            // The permission was accepted if the promise resolves.
            return true;
          }) ()
      )";

    EXPECT_EQ(true, EvalJs(shell(), script));

    // Assert that the IdP was added to the Registry.
    const std::vector<GURL>& registeredIdPs =
        sharing_context()->GetRegisteredIdPs();
    EXPECT_NE(
        std::find(registeredIdPs.begin(), registeredIdPs.end(), configURL),
        registeredIdPs.end());

    // Set the login status and push accounts since we only support pushed
    // accounts for registered IDPs.
    static constexpr char set_status_script[] = R"(
      (async () => {
        await navigator.login.setStatus("logged-in", {accounts: [
          {id: "not_real_account", name: "Test Name", email: "test@idp.example"}
        ]});
        return true;
      })()
    )";
    EXPECT_EQ(true, EvalJs(shell(), set_status_script));
  }

  base::HistogramTester histogram_tester_;
};

using WebIdAuthzBrowserTest = WebIdBrowserTest;

// Verify a standard login flow with IdP sign-in page.
IN_PROC_BROWSER_TEST_F(WebIdBrowserTest, FullLoginFlow) {
  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());

  EXPECT_EQ(std::string(kToken), EvalJs(shell(), GetBasicRequestString()));
}

// Verify full login flow where the IdP uses absolute rather than relative
// URLs.
IN_PROC_BROWSER_TEST_F(WebIdBrowserTest, AbsoluteURLs) {
  IdpTestServer::ConfigDetails config_details = BuildValidConfigDetails();
  config_details.accounts_endpoint_url = "/fedcm/accounts_endpoint.json";
  config_details.client_metadata_endpoint_url =
      "/fedcm/client_metadata_endpoint.json";
  config_details.id_assertion_endpoint_url =
      "/fedcm/id_assertion_endpoint.json";

  idp_server()->SetConfigResponseDetails(config_details);

  EXPECT_EQ(std::string(kToken), EvalJs(shell(), GetBasicRequestString()));
}

// Verify an attempt to invoke FedCM with an insecure IDP path fails.
IN_PROC_BROWSER_TEST_F(WebIdBrowserTest, FailsOnHTTP) {
  WebContentsConsoleObserver console_observer(shell()->web_contents());
  console_observer.SetPattern(
      "The IdP is not potentially trustworthy \\(are you using HTTP\\?\\)");
  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());

  std::string script = R"(
        (async () => {
          var x = (await navigator.credentials.get({
            identity: {
              providers: [{
                configURL: 'http://idp.example:)" +
                       base::NumberToString(https_server().port()) +
                       R"(/fedcm.json',
                clientId: 'client_id_1',
                nonce: '12345',
              }]
            }
          }));
          return x.token;
        }) ()
    )";

  std::string expected_error = "NetworkError: Error retrieving a token.";
  EXPECT_EQ(expected_error, ExtractJsError(EvalJs(shell(), script)));
  ASSERT_TRUE(console_observer.Wait());
}

// Verify that an IdP can register itself.
IN_PROC_BROWSER_TEST_F(WebIdIdPRegistryBrowserTest, RegisterIdP) {
  GURL configURL = GURL(BaseIdpUrl());
  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());

  // We navigate to the IdP's configURL so that we can run
  // the script below with the IdP's origin as the top level
  // first party context.
  EXPECT_TRUE(NavigateToURL(shell(), configURL));

  std::string script = R"(
        (async () => {
          await IdentityProvider.register(')" +
                       configURL.spec() + R"(');
          // The permission was accepted if the promise resolves.
          return true;
        }) ()
    )";

  EXPECT_EQ(true, EvalJs(shell(), script, EXECUTE_SCRIPT_NO_USER_GESTURE));

  EXPECT_EQ(std::vector<GURL>{configURL},
            sharing_context()->GetRegisteredIdPs());

  histogram_tester_.ExpectTotalCount("Blink.FedCm.AccountsRequestSent", 0);
}

// Verify that the RP cannot register the IdP across origins.
IN_PROC_BROWSER_TEST_F(WebIdIdPRegistryBrowserTest, RpCantRegisterIdP) {
  std::string script = R"(
        (async () => {
          return await IdentityProvider.register(')" +
                       BaseIdpUrl() + R"(');
        }) ()
    )";

  std::string expected_error =
      "NotAllowedError: Attempting to register a cross-origin config.";

  EXPECT_EQ(expected_error, ExtractJsError(EvalJs(shell(), script)));
}

// Verify that an IdP can unregister itself.
IN_PROC_BROWSER_TEST_F(WebIdIdPRegistryBrowserTest, UnregisterIdP) {
  GURL configURL = GURL(BaseIdpUrl());
  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());

  // We navigate to the IdP's configURL so that we can run
  // the script below with the IdP's origin as the top level
  // first party context.
  EXPECT_TRUE(NavigateToURL(shell(), configURL));

  std::string script = R"(
        (async () => {
          await IdentityProvider.register(')" +
                       configURL.spec() + R"(');
          await IdentityProvider.unregister(')" +
                       configURL.spec() + R"(');
          return true;
        }) ()
    )";

  EXPECT_EQ(true, EvalJs(shell(), script));

  EXPECT_TRUE(sharing_context()->GetRegisteredIdPs().empty());

  histogram_tester_.ExpectTotalCount("Blink.FedCm.AccountsRequestSent", 0);
}

// Verify that an RP can request from registered IdPs.
IN_PROC_BROWSER_TEST_F(WebIdIdPRegistryBrowserTest, UseRegistry) {
  GURL configURL = GURL(BaseIdpUrl());
  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());

  NavigateToIdpToRegisterAndSetLoginStatus(configURL);

  // Navigate to the RP.
  EXPECT_TRUE(NavigateToURL(
      shell(), https_server().GetURL(kRpHostName, "/title1.html")));

  std::string get_script = R"(
        (async () => {
          var {token} = await navigator.credentials.get({
            identity: {
              providers: [{
                nonce: "1234",
                configURL: "any",
                clientId: "https://rp.example",
              }]
            }
          });
          return token;
        }) ()
    )";

  SetTestIdentityRequestDialogController("not_real_account");

  EXPECT_EQ(std::string(kToken), EvalJs(shell(), get_script));

  histogram_tester_.ExpectTotalCount("Blink.FedCm.AccountsRequestSent", 0);
}

// Verify that when a federation is requested, an IDP that doesn't list it will
// not show up.
IN_PROC_BROWSER_TEST_F(WebIdIdPRegistryBrowserTest,
                       RegistryWithFederationNoMatch) {
  GURL configURL = GURL(BaseIdpUrl());
  auto details = BuildValidConfigDetails();
  details.federations = {"https://federation.example"};
  idp_server()->SetConfigResponseDetails(details);

  // We navigate to the IdP's configURL so that we can run
  // the script below with the IdP's origin as the top level
  // first party context.
  EXPECT_TRUE(NavigateToURL(shell(), configURL));

  std::string script = R"(
        (async () => {
          await IdentityProvider.register(')" +
                       configURL.spec() + R"(');
          // The permission was accepted if the promise resolves.
          return true;
        }) ()
    )";

  EXPECT_EQ(true, EvalJs(shell(), script));

  // Navigate to the RP.
  EXPECT_TRUE(NavigateToURL(
      shell(), https_server().GetURL(kRpHostName, "/title1.html")));

  std::string get_script = R"(
        (async () => {
          var {token} = await navigator.credentials.get({
            identity: {
              providers: [{
                nonce: "1234",
                configURL: "any",
                clientId: "https://rp.example",
                federation: "https://no-match.example"
              }]
            }
          });
          return token;
        }) ()
    )";

  SetTestIdentityRequestDialogController("not_real_account");

  std::string expected_error = "NetworkError: Error retrieving a token.";

  WebContentsConsoleObserver console_observer(shell()->web_contents());
  console_observer.SetPattern(
      "The registered IdP doesn't list the requested federation.");

  // If the IdP does not list any federation, it should not show up.
  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());
  EXPECT_EQ(expected_error, ExtractJsError(EvalJs(shell(), get_script)));
  ASSERT_TRUE(console_observer.Wait());

  histogram_tester_.ExpectTotalCount("Blink.FedCm.AccountsRequestSent", 0);
}

// Verify that when the registered IdP lists the requested federation, the FedCM
// flow is successful.
IN_PROC_BROWSER_TEST_F(WebIdIdPRegistryBrowserTest,
                       RegistryWithFederationMatch) {
  GURL configURL = GURL(BaseIdpUrl());
  auto details = BuildValidConfigDetails();
  details.federations = {"https://other.example", "https://federation.example"};
  idp_server()->SetConfigResponseDetails(details);

  NavigateToIdpToRegisterAndSetLoginStatus(configURL);

  // Navigate to the RP.
  EXPECT_TRUE(NavigateToURL(
      shell(), https_server().GetURL(kRpHostName, "/title1.html")));

  std::string get_script = R"(
        (async () => {
          var {token} = await navigator.credentials.get({
            identity: {
              providers: [{
                nonce: "1234",
                configURL: "any",
                clientId: "https://rp.example",
                federation: "https://federation.example"
              }]
            }
          });
          return token;
        }) ()
    )";

  SetTestIdentityRequestDialogController("not_real_account");
  EXPECT_EQ(std::string(kToken), EvalJs(shell(), get_script));

  histogram_tester_.ExpectTotalCount("Blink.FedCm.AccountsRequestSent", 0);
}

// Verify that a federation that isn't a valid URL is rejected.
IN_PROC_BROWSER_TEST_F(WebIdIdPRegistryBrowserTest,
                       RegistryWithInvalidFederation) {
  EXPECT_TRUE(NavigateToURL(
      shell(), https_server().GetURL(kRpHostName, "/title1.html")));

  std::string get_script = R"(
        (async () => {
          var {token} = await navigator.credentials.get({
            identity: {
              providers: [{
                nonce: "1234",
                configURL: "any",
                clientId: "https://rp.example",
                federation: "not a url"
              }]
            }
          });
          return token;
        }) ()
    )";

  EXPECT_THAT(ExtractJsError(EvalJs(shell(), get_script)),
              testing::StartsWith("TypeError: Failed to execute 'get' on "
                                  "'CredentialsContainer': The federation is "
                                  "not a valid URL."));
}

// Test that multiple IdPs can be registered and that the FedCM flow is
// successful when the two registered IdPs are shown.
IN_PROC_BROWSER_TEST_F(WebIdIdPRegistryBrowserTest, MultipleRegisteredIdps) {
  GURL configURL = GURL(BaseIdpUrl());
  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());

  // Register the first IdP and push accounts.
  NavigateToIdpToRegisterAndSetLoginStatus(configURL);

  GURL otherConfigURL = https_server().GetURL(kOtherIdpHostname, "/fedcm.json");
  NavigateToIdpToRegisterAndSetLoginStatus(otherConfigURL);

  // Navigate to the RP.
  EXPECT_TRUE(NavigateToURL(
      shell(), https_server().GetURL(kRpHostName, "/title1.html")));

  std::string get_script = R"(
        (async () => {
          var {token} = await navigator.credentials.get({
            identity: {
              providers: [{
                nonce: "1234",
                configURL: "any",
                clientId: "https://rp.example",
              }]
            }
          });
          return token;
        }) ()
    )";

  SetTestIdentityRequestDialogController("not_real_account");

  EXPECT_EQ(std::string(kToken), EvalJs(shell(), get_script));

  histogram_tester_.ExpectTotalCount("Blink.FedCm.AccountsRequestSent", 0);
}

// Verify that if an IDP is registered but has no pushed accounts, the FedCM
// call fails.
IN_PROC_BROWSER_TEST_F(WebIdIdPRegistryBrowserTest, RegistryNoPushedAccounts) {
  GURL configURL = GURL(BaseIdpUrl());
  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());

  // We navigate to the IdP's configURL so that we can run
  // the script below with the IdP's origin as the top level
  // first party context.
  EXPECT_TRUE(NavigateToURL(shell(), configURL));

  std::string script = R"(
        (async () => {
          await IdentityProvider.register(')" +
                       configURL.spec() + R"(');
          // The permission was accepted if the promise resolves.
          return true;
        }) ()
    )";

  EXPECT_EQ(true, EvalJs(shell(), script));

  // Assert that the IdP was added to the Registry.
  const std::vector<GURL>& registeredIdPs =
      sharing_context()->GetRegisteredIdPs();
  EXPECT_NE(std::find(registeredIdPs.begin(), registeredIdPs.end(), configURL),
            registeredIdPs.end());

  // Do not push accounts.

  // Navigate to the RP.
  EXPECT_TRUE(NavigateToURL(
      shell(), https_server().GetURL(kRpHostName, "/title1.html")));

  std::string get_script = R"(
        (async () => {
          var {token} = await navigator.credentials.get({
            identity: {
              providers: [{
                nonce: "1234",
                configURL: "any",
                clientId: "https://rp.example",
              }]
            }
          });
          return token;
        }) ()
    )";

  SetTestIdentityRequestDialogController("not_real_account");

  std::string expected_error = "NetworkError: Error retrieving a token.";
  EXPECT_EQ(expected_error, ExtractJsError(EvalJs(shell(), get_script)));

  histogram_tester_.ExpectTotalCount("Blink.FedCm.AccountsRequestSent", 0);
}

IN_PROC_BROWSER_TEST_F(WebIdIdPRegistryBrowserTest,
                       RegistrationFailsWithInvalidLoginUrl) {
  GURL configURL = GURL(BaseIdpUrl());
  auto details = BuildValidConfigDetails();
  // Set this as empty so that the login URL is invalid.
  details.login_url = "";
  idp_server()->SetConfigResponseDetails(details);

  // We navigate to the IdP's configURL so that we can run
  // the script below with the IdP's origin as the top level
  // first party context.
  EXPECT_TRUE(NavigateToURL(shell(), configURL));

  std::string script = R"(
        (async () => {
          await IdentityProvider.register(')" +
                       configURL.spec() + R"(');
          // The permission was accepted if the promise resolves.
          return true;
        }) ()
    )";

  EXPECT_EQ("NotAllowedError: Invalid identity provider registration config.",
            ExtractJsError(EvalJs(shell(), script)));

  EXPECT_TRUE(sharing_context()->GetRegisteredIdPs().empty());

  histogram_tester_.ExpectTotalCount("Blink.FedCm.AccountsRequestSent", 0);
}

// Verify that IDP sign-in headers work.
IN_PROC_BROWSER_TEST_F(WebIdIdpSigninStatusBrowserTest, IdpSigninToplevel) {
  GURL url = https_server().GetURL(kRpHostName, "/header/signin");
  EXPECT_FALSE(sharing_context()
                   ->GetIdpSigninStatus(url::Origin::Create(url))
                   .has_value());
  EXPECT_TRUE(NavigateToURLFromRenderer(shell(), url));
  auto value = sharing_context()->GetIdpSigninStatus(url::Origin::Create(url));
  ASSERT_TRUE(value.has_value());
  EXPECT_TRUE(*value);
}

// Verify that IDP sign-out headers work.
IN_PROC_BROWSER_TEST_F(WebIdIdpSigninStatusBrowserTest, IdpSignoutToplevel) {
  GURL url = https_server().GetURL(kRpHostName, "/header/signout");
  EXPECT_FALSE(sharing_context()
                   ->GetIdpSigninStatus(url::Origin::Create(url))
                   .has_value());
  EXPECT_TRUE(NavigateToURLFromRenderer(shell(), url));
  auto value = sharing_context()->GetIdpSigninStatus(url::Origin::Create(url));
  ASSERT_TRUE(value.has_value());
  EXPECT_FALSE(*value);
}
// Verify that IDP sign-in/out headers work in subresources.
IN_PROC_BROWSER_TEST_F(WebIdIdpSigninStatusBrowserTest,
                       IdpSigninAndOutSubresource) {
  static constexpr char script[] = R"(
    (async () => {
      var resp = await fetch('/header/sign%s');
      return resp.status;
    }) ();
  )";

  GURL url_for_origin = https_server().GetURL(kRpHostName, "/header/");
  url::Origin origin = url::Origin::Create(url_for_origin);
  EXPECT_FALSE(sharing_context()->GetIdpSigninStatus(origin).has_value());
  {
    base::RunLoop run_loop;
    sharing_context()->SetIdpStatusClosureForTesting(run_loop.QuitClosure());
    EXPECT_EQ(200, EvalJs(shell(), base::StringPrintf(script, "in")));
    run_loop.Run();
  }
  auto value = sharing_context()->GetIdpSigninStatus(origin);
  ASSERT_TRUE(value.has_value());
  EXPECT_TRUE(*value);

  {
    base::RunLoop run_loop;
    sharing_context()->SetIdpStatusClosureForTesting(run_loop.QuitClosure());
    EXPECT_EQ(200, EvalJs(shell(), base::StringPrintf(script, "out")));
    run_loop.Run();
  }
  value = sharing_context()->GetIdpSigninStatus(origin);
  ASSERT_TRUE(value.has_value());
  EXPECT_FALSE(*value);
}

// Verify that IDP sign-in/out headers work in fetch keepalive subresources when
// proxied via browser.
IN_PROC_BROWSER_TEST_F(WebIdIdpSigninStatusForFetchKeepAliveBrowserTest,
                       IdpSigninAndOutSubresourceFetchKeepAliveInBrowser) {
  static constexpr char script[] = R"(
    (async () => {
      var resp = await fetch('/header/sign%s', {keepalive: true});
      return resp.status;
    }) ();
  )";

  GURL url_for_origin = https_server().GetURL(kRpHostName, "/header/");
  url::Origin origin = url::Origin::Create(url_for_origin);
  EXPECT_FALSE(sharing_context()->GetIdpSigninStatus(origin).has_value());
  {
    base::RunLoop run_loop;
    sharing_context()->SetIdpStatusClosureForTesting(run_loop.QuitClosure());
    EXPECT_EQ(200, EvalJs(shell(), base::StringPrintf(script, "in")));
    run_loop.Run();
  }
  auto value = sharing_context()->GetIdpSigninStatus(origin);
  ASSERT_TRUE(value.has_value());
  EXPECT_TRUE(*value);

  {
    base::RunLoop run_loop;
    sharing_context()->SetIdpStatusClosureForTesting(run_loop.QuitClosure());
    EXPECT_EQ(200, EvalJs(shell(), base::StringPrintf(script, "out")));
    run_loop.Run();
  }
  value = sharing_context()->GetIdpSigninStatus(origin);
  ASSERT_TRUE(value.has_value());
  EXPECT_FALSE(*value);
}

// Verify that IDP sign-in/out headers work in sync XHR.
IN_PROC_BROWSER_TEST_F(WebIdIdpSigninStatusBrowserTest,
                       IdpSigninAndOutSyncXhr) {
  static constexpr char script[] = R"(
    (async () => {
      const request = new XMLHttpRequest();
      request.open('GET', '/header/sign%s', false);
      request.send(null);
      return request.status;
    }) ();
  )";

  GURL url_for_origin = https_server().GetURL(kRpHostName, "/header/");
  url::Origin origin = url::Origin::Create(url_for_origin);
  EXPECT_FALSE(sharing_context()->GetIdpSigninStatus(origin).has_value());
  {
    base::RunLoop run_loop;
    sharing_context()->SetIdpStatusClosureForTesting(run_loop.QuitClosure());
    EXPECT_EQ(200, EvalJs(shell(), base::StringPrintf(script, "in")));
    run_loop.Run();
  }
  auto value = sharing_context()->GetIdpSigninStatus(origin);
  ASSERT_TRUE(value.has_value());
  EXPECT_TRUE(*value);

  {
    base::RunLoop run_loop;
    sharing_context()->SetIdpStatusClosureForTesting(run_loop.QuitClosure());
    EXPECT_EQ(200, EvalJs(shell(), base::StringPrintf(script, "out")));
    run_loop.Run();
  }
  value = sharing_context()->GetIdpSigninStatus(origin);
  ASSERT_TRUE(value.has_value());
  EXPECT_FALSE(*value);
}

// Verify that IDP sign-in/out headers work in fetch from worker.
IN_PROC_BROWSER_TEST_F(WebIdIdpSigninStatusBrowserTest,
                       IdpSigninAndOutFetchFromWorker) {
  static constexpr char script[] = R"(
    (async () => {
      const script =
        '(async () => { return (await fetch("/header/sign%s")).status; })()'
      return new Promise(resolve => {
        const channel = new MessageChannel();
        channel.port1.addEventListener('message', (e) => {
          resolve(e.data);
        });
        channel.port1.start();
        const worker = new Worker('/fedcm/eval_worker.js');
        worker.postMessage(
          {
            nested: false,
            script: script,
          },
          [channel.port2]
        );
      });
    }) ();
  )";

  GURL url_for_origin = https_server().GetURL(kRpHostName, "/header/");
  url::Origin origin = url::Origin::Create(url_for_origin);
  EXPECT_FALSE(sharing_context()->GetIdpSigninStatus(origin).has_value());
  {
    base::RunLoop run_loop;
    sharing_context()->SetIdpStatusClosureForTesting(run_loop.QuitClosure());
    EXPECT_EQ(200, EvalJs(shell(), base::StringPrintf(script, "in")));
    run_loop.Run();
  }
  auto value = sharing_context()->GetIdpSigninStatus(origin);
  ASSERT_TRUE(value.has_value());
  EXPECT_TRUE(*value);

  {
    base::RunLoop run_loop;
    sharing_context()->SetIdpStatusClosureForTesting(run_loop.QuitClosure());
    EXPECT_EQ(200, EvalJs(shell(), base::StringPrintf(script, "out")));
    run_loop.Run();
  }
  value = sharing_context()->GetIdpSigninStatus(origin);
  ASSERT_TRUE(value.has_value());
  EXPECT_FALSE(*value);
}

// Verify that IDP sign-in/out headers work in fetch from nested worker.
IN_PROC_BROWSER_TEST_F(WebIdIdpSigninStatusBrowserTest,
                       IdpSigninAndOutFetchFromNestedWorker) {
  static constexpr char script[] = R"(
    (async () => {
      const script =
        '(async () => { return (await fetch("/header/sign%s")).status; })()'
      return new Promise(resolve => {
        const channel = new MessageChannel();
        channel.port1.addEventListener('message', (e) => {
          resolve(e.data);
        });
        channel.port1.start();
        const worker = new Worker('/fedcm/eval_worker.js');
        worker.postMessage(
          {
            nested: true,
            script: script,
          },
          [channel.port2]
        );
      });
    }) ();
  )";

  GURL url_for_origin = https_server().GetURL(kRpHostName, "/header/");
  url::Origin origin = url::Origin::Create(url_for_origin);
  EXPECT_FALSE(sharing_context()->GetIdpSigninStatus(origin).has_value());
  {
    base::RunLoop run_loop;
    sharing_context()->SetIdpStatusClosureForTesting(run_loop.QuitClosure());
    EXPECT_EQ(200, EvalJs(shell(), base::StringPrintf(script, "in")));
    run_loop.Run();
  }
  auto value = sharing_context()->GetIdpSigninStatus(origin);
  ASSERT_TRUE(value.has_value());
  EXPECT_TRUE(*value);

  {
    base::RunLoop run_loop;
    sharing_context()->SetIdpStatusClosureForTesting(run_loop.QuitClosure());
    EXPECT_EQ(200, EvalJs(shell(), base::StringPrintf(script, "out")));
    run_loop.Run();
  }
  value = sharing_context()->GetIdpSigninStatus(origin);
  ASSERT_TRUE(value.has_value());
  EXPECT_FALSE(*value);
}

// Verify that an IdP can call close to close modal dialog views.
IN_PROC_BROWSER_TEST_F(WebIdIdpSigninStatusBrowserTest, IdPClose) {
  GURL configURL = GURL(BaseIdpUrl());
  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());

  // We navigate to the IdP's configURL so that we can run
  // the script below with the IdP's origin as the top level
  // first party context.
  EXPECT_TRUE(NavigateToURL(shell(), configURL));

  std::string script = R"(
        (async () => {
          await IdentityProvider.close();
          return true;
        }) ()
    )";

  // IdentityProvider.close() should invoke NotifyClose() on the delegate set
  // on the identity registry. Check that modal dialog is not closed.
  EXPECT_FALSE(test_modal_dialog_view_delegate_->closed_);

  // Run the script.
  {
    base::RunLoop run_loop;
    test_modal_dialog_view_delegate_->SetClosure(run_loop.QuitClosure());
    EXPECT_EQ(true, EvalJs(shell(), script));
    run_loop.Run();
  }

  // Check that modal dialog is closed.
  EXPECT_TRUE(test_modal_dialog_view_delegate_->closed_);
}

class WebIdDigitalCredentialsBrowserTest : public WebIdBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    std::vector<base::test::FeatureRef> features;
    features.push_back(net::features::kSplitCacheByNetworkIsolationKey);
    features.push_back(features::kWebIdentityDigitalCredentials);
    scoped_feature_list_.InitWithFeatures(features, {});
  }

  webid::InMemoryFederatedPermissionContext* sharing_context() {
    BrowserContext* context = shell()->web_contents()->GetBrowserContext();
    return static_cast<webid::InMemoryFederatedPermissionContext*>(
        context->GetFederatedIdentityPermissionContext());
  }

  void SetUpOnMainThread() override {
    WebIdBrowserTest::SetUpOnMainThread();

    SetTestDigitalIdentityProvider();
  }
};

std::string BuildDigitalIdentityValidJsRequestDictionary() {
  return R"({
    digital: {
      requests: [{
        protocol: "openid4vp",
        data: {
          // Based on https://github.com/openid/OpenID4VP/issues/125
          client_id: "client.example.org",
          client_id_scheme: "web-origin",
          nonce: "n-0S6_WzA2Mj",
          presentation_definition: {
            // Presentation Exchange request, omitted for brevity
          }
        }
      }],
    },
  })";
}

EvalJsResult EvalJsAndReturnToken(const ToRenderFrameHost& execution_target,
                                  std::string_view script_setting_token) {
  std::string script = base::StringPrintf(R"(
      (async () => {
          %s
          return token;
      }) ()
      )",
                                          script_setting_token.data());
  return EvalJs(execution_target, script);
}

EvalJsResult RunDigitalIdentityValidRequest(
    const ToRenderFrameHost& execution_target) {
  std::string script = base::StringPrintf(
      "const {data} = await navigator.credentials.get(%s);return data;",
      BuildDigitalIdentityValidJsRequestDictionary().c_str());
  return EvalJsAndReturnToken(execution_target, script);
}

// Leniently parses the input string as JSON and compares it to already-parsed
// JSON.
MATCHER_P(JsonMatches, ref, "") {
  int json_parsing_options =
      base::JSONParserOptions::JSON_PARSE_CHROMIUM_EXTENSIONS |
      base::JSONParserOptions::JSON_ALLOW_TRAILING_COMMAS;
  auto ref_json =
      base::JSONReader::ReadAndReturnValueWithError(ref, json_parsing_options);
  return ref_json.has_value() && (ref_json.value() == arg.ToValue());
}

// Test that a Verifiable Credential can be requested via the
// navigator.credentials JS API.
IN_PROC_BROWSER_TEST_F(WebIdDigitalCredentialsBrowserTest,
                       NavigatorCredentialsApi) {
  base::Value kIdentityProviderResponse =
      base::JSONReader::Read(
          R"({"vp_token": "token data" , "presentation_submission":"bar"})",
          base::JSON_PARSE_CHROMIUM_EXTENSIONS)
          .value();

  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());
  MockDigitalIdentityProvider* digital_identity_provider =
      static_cast<MockDigitalIdentityProvider*>(
          test_browser_client_->GetDigitalIdentityProviderForTests());

  std::string_view request = R"(
  {
   "requests": [ {
      "protocol": "openid4vp",
      "data": {
        "client_id": "client.example.org",
        "client_id_scheme": "web-origin",
        "nonce": "n-0S6_WzA2Mj",
        "presentation_definition": {
        }
      },
   } ]
  }
  )";

  std::string json;
  // Invalid whitespace and newlines are added to the request string to make it
  // easier to read in this test, so we remove them before actually making the
  // JSON comparison in IsJson below.
  base::RemoveChars(request, "\n ", &json);

  EXPECT_CALL(*digital_identity_provider,
              Get(_, _, JsonMatches(json),
                  DigitalIdentityProvider::UiWarningLevel::kHintCaution, _))
      .WillOnce(WithArg<4>(
          [&kIdentityProviderResponse](
              DigitalIdentityProvider::DigitalIdentityCallback callback) {
            std::move(callback).Run(DigitalCredential(
                "openid4vp", kIdentityProviderResponse.Clone()));
          }));

  EXPECT_EQ(kIdentityProviderResponse, RunDigitalIdentityValidRequest(shell()));
}

// Test that when there's a pending mdoc request, a second `get` call should be
// rejected.
IN_PROC_BROWSER_TEST_F(WebIdDigitalCredentialsBrowserTest,
                       OnlyOneInFlightDigitalCredentialRequestIsAllowed) {
  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());
  MockDigitalIdentityProvider* digital_identity_provider =
      static_cast<MockDigitalIdentityProvider*>(
          test_browser_client_->GetDigitalIdentityProviderForTests());

  base::Value kResponse =
      base::JSONReader::Read(R"({"token":"test-mdoc"})",
                             base::JSON_PARSE_CHROMIUM_EXTENSIONS)
          .value();

  EXPECT_CALL(*digital_identity_provider, Get)
      .WillOnce(WithArg<4>(
          [&](DigitalIdentityProvider::DigitalIdentityCallback callback) {
            EXPECT_EQ(
                "NotAllowedError: Only one navigator.credentials.get/create "
                "request may be outstanding at one time.",
                ExtractJsError(RunDigitalIdentityValidRequest(shell())));
            std::move(callback).Run(
                DigitalCredential("openid4vp", kResponse.Clone()));
          }));

  EXPECT_EQ(kResponse, RunDigitalIdentityValidRequest(shell()));
}

// Test that when the user declines a digital identity request, the error
// message returned to JavaScript does not indicate that the user declined the
// request.
IN_PROC_BROWSER_TEST_F(WebIdDigitalCredentialsBrowserTest,
                       UserDeclinesRequest) {
  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());
  MockDigitalIdentityProvider* digital_identity_provider =
      static_cast<MockDigitalIdentityProvider*>(
          test_browser_client_->GetDigitalIdentityProviderForTests());

  EXPECT_CALL(*digital_identity_provider, Get)
      .WillOnce(WithArg<4>(
          [&](DigitalIdentityProvider::DigitalIdentityCallback callback) {
            std::move(callback).Run(base::unexpected(
                DigitalIdentityProvider::RequestStatusForMetrics::
                    kErrorUserDeclined));
          }));

  EXPECT_EQ("NotAllowedError: Request is cancelled.",
            ExtractJsError(RunDigitalIdentityValidRequest(shell())));
}

// Test that Blink.DigitalIdentityRequest.Status UMA metric is recorded when
// digital identity request completes.
IN_PROC_BROWSER_TEST_F(WebIdDigitalCredentialsBrowserTest,
                       RecordRequestStatusHistogramAfterRequestCompletes) {
  base::HistogramTester histogram_tester;

  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());
  MockDigitalIdentityProvider* digital_identity_provider =
      static_cast<MockDigitalIdentityProvider*>(
          test_browser_client_->GetDigitalIdentityProviderForTests());

  EXPECT_CALL(*digital_identity_provider, Get)
      .WillOnce(WithArg<4>(
          [](DigitalIdentityProvider::DigitalIdentityCallback callback) {
            std::move(callback).Run(DigitalCredential(
                "openid4vp",
                base::JSONReader::Read(R"({"token":"test-mdoc"})",
                                       base::JSON_PARSE_CHROMIUM_EXTENSIONS)
                    .value()));
          }));

  RunDigitalIdentityValidRequest(shell());

  histogram_tester.ExpectUniqueSample(
      "Blink.DigitalIdentityRequest.Status",
      DigitalIdentityProvider::RequestStatusForMetrics::kSuccess, 1);
}

class WebIdDigitalCredentialsPdfNonOpaqueOriginBrowserTest
    : public WebIdDigitalCredentialsBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    scoped_feature_list_.InitWithFeatures(
        {net::features::kSplitCacheByNetworkIsolationKey,
         features::kWebIdentityDigitalCredentials},
        {features::kPdfOpaqueOrigin});
  }
};

// Verifies that when kPdfOpaqueOrigin is disabled (so a PDF frame commits a
// non-opaque origin), requesting a digital credential from the PDF process is
// rejected before invoking DigitalIdentityProvider, while ordinary non-PDF
// requests for the same URL continue to succeed.
IN_PROC_BROWSER_TEST_F(WebIdDigitalCredentialsPdfNonOpaqueOriginBrowserTest,
                       DigitalIdentityRequestBlockedForPdfProcess) {
  const GURL url = https_server().GetURL(kRpHostName, "/title1.html");
  ASSERT_TRUE(NavigateToURLWithPdf(shell()->web_contents(), url));

  RenderFrameHostImpl* pdf_frame = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(pdf_frame->GetSiteInstance()->IsPdf());
  ASSERT_TRUE(pdf_frame->GetProcess()->IsPdf());
  ASSERT_FALSE(pdf_frame->GetLastCommittedOrigin().opaque());

  MockDigitalIdentityProvider* digital_identity_provider =
      static_cast<MockDigitalIdentityProvider*>(
          test_browser_client_->GetDigitalIdentityProviderForTests());
  EXPECT_CALL(*digital_identity_provider, Get).Times(0);

  RenderProcessHostBadIpcMessageWaiter kill_waiter(pdf_frame->GetProcess());
  ExecuteScriptAsync(
      pdf_frame, base::StringPrintf(
                     "navigator.credentials.get(%s);",
                     BuildDigitalIdentityValidJsRequestDictionary().c_str()));
  ASSERT_EQ(bad_message::RFH_DIGITAL_IDENTITY_REQUEST_PDF_PROCESS_BLOCKED,
            kill_waiter.Wait());
  testing::Mock::VerifyAndClearExpectations(digital_identity_provider);

  // Positive control: a standard non-PDF navigation to the same URL succeeds.
  ASSERT_TRUE(NavigateToURL(shell(), url));
  base::Value expected_response =
      base::JSONReader::Read(R"({"token":"normal-response"})",
                             base::JSON_PARSE_CHROMIUM_EXTENSIONS)
          .value();
  EXPECT_CALL(*digital_identity_provider, Get)
      .WillOnce(WithArg<4>(
          [&expected_response](
              DigitalIdentityProvider::DigitalIdentityCallback callback) {
            std::move(callback).Run(
                DigitalCredential("openid4vp", expected_response.Clone()));
          }));
  EXPECT_EQ(expected_response, RunDigitalIdentityValidRequest(shell()));
}

// Verify that the Authz parameters are passed to the id assertion endpoint.
IN_PROC_BROWSER_TEST_F(WebIdAuthzBrowserTest, Authz_noPopUpWindow) {
  IdpTestServer::ConfigDetails config_details = BuildValidConfigDetails();

  // Points the id assertion endpoint to a servlet.
  config_details.id_assertion_endpoint_url = "/authz/id_assertion_endpoint.php";

  // Add a servlet to serve a response for the id assertoin endpoint.
  config_details.servlets["/authz/id_assertion_endpoint.php"] =
      base::BindRepeating(
          [](const HttpRequest& request) -> std::unique_ptr<HttpResponse> {
            EXPECT_EQ(request.method, HttpMethod::METHOD_POST);
            EXPECT_EQ(request.has_content, true);

            std::string content;
            content += "client_id=client_id_1&";
            content += "nonce=12345&";
            content += "account_id=not_real_account&";
            content += "disclosure_text_shown=false&";
            content += "is_auto_selected=false&";
            content += "mode=passive&";
            // Asserts that the fields and params parameters
            // were passed correctly to the id assertion endpoint.
            content += "fields=name,email,picture&";
            content +=
                "params=%7B%22foo%22:%22bar%22,%22hello%22"
                ":%22world%22,%22%3F+gets+://%22:%22%26+escaped+!%22%7D";

            EXPECT_EQ(request.content, content);

            auto response = std::make_unique<BasicHttpResponse>();
            response->set_code(net::HTTP_OK);
            response->set_content_type("text/json");
            DCHECK(request.headers.contains("Origin"));
            response->AddCustomHeader(
                network::cors::header_names::kAccessControlAllowOrigin,
                request.headers.at("Origin"));
            response->AddCustomHeader(
                network::cors::header_names::kAccessControlAllowCredentials,
                "true");
            // Standard scopes were used, so no extra permission needed.
            // Return a token immediately.
            response->set_content(R"({"token": "[request lgtm!]"})");
            return response;
          });

  idp_server()->SetConfigResponseDetails(config_details);

  std::string script = R"(
        (async () => {
          var x = (await navigator.credentials.get({
            identity: {
              providers: [{
                configURL: ')" +
                       BaseIdpUrl() + R"(',
                clientId: 'client_id_1',
                nonce: '12345',
                fields: [
                  'name',
                  'email',
                  'picture',
                ],
                params: {
                  'foo': 'bar',
                  'hello': 'world',
                  '? gets ://': '& escaped !',
                }
              }]
            }
          }));
          return x.token;
        }) ()
    )";

  EXPECT_EQ(std::string("[request lgtm!]"), EvalJs(shell(), script));
}

// Verify that subsets of the default fields work.
IN_PROC_BROWSER_TEST_F(WebIdAuthzBrowserTest, Authz_invalidFields) {
  IdpTestServer::ConfigDetails config_details = BuildValidConfigDetails();

  // Points the id assertion endpoint to a servlet.
  config_details.id_assertion_endpoint_url = "/authz/id_assertion_endpoint.php";
  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());

  std::string script = R"(
        (async () => {
          var result = await navigator.credentials.get({
            identity: {
              providers: [{
                configURL: ')" +
                       BaseIdpUrl() + R"(',
                clientId: 'client_id_1',
                nonce: '12345',
                fields: [
                  'name'
                ],
              }]
            }
         });
         return result.token;
      }) ()
    )";

  EXPECT_EQ(std::string("[not a real token]"), EvalJs(shell(), script));
}

// Verify that the id assertion endpoint can request a pop-up window.
IN_PROC_BROWSER_TEST_F(WebIdAuthzBrowserTest, Authz_openPopUpWindow) {
  IdpTestServer::ConfigDetails config_details = BuildValidConfigDetails();

  // Points the id assertion endpoint to a servlet.
  config_details.id_assertion_endpoint_url = "/authz/id_assertion_endpoint.php";

  // Points to the relative url of the authorization servlet.
  std::string continue_on = "/authz.html";

  // Add a servlet to serve a response for the id assertoin endpoint.
  config_details.servlets["/authz/id_assertion_endpoint.php"] =
      base::BindRepeating(
          [](std::string url,
             const HttpRequest& request) -> std::unique_ptr<HttpResponse> {
            std::string content;
            content += "client_id=client_id_1&";
            content += "nonce=12345&";
            content += "account_id=not_real_account&";
            content += "disclosure_text_shown=false&";
            content += "is_auto_selected=false&";
            content += "mode=passive&";
            content += "fields=locale";

            EXPECT_EQ(request.content, content);

            auto response = std::make_unique<BasicHttpResponse>();
            response->set_code(net::HTTP_OK);
            response->set_content_type("text/json");
            // fields=locale was requested, so need to
            // return a continuation url instead of a token.
            auto body = R"({"continue_on": ")" + url + R"("})";
            response->set_content(body);
            DCHECK(request.headers.contains("Origin"));
            response->AddCustomHeader(
                network::cors::header_names::kAccessControlAllowOrigin,
                request.headers.at("Origin"));
            response->AddCustomHeader(
                network::cors::header_names::kAccessControlAllowCredentials,
                "true");
            return response;
          },
          continue_on);

  idp_server()->SetConfigResponseDetails(config_details);

  // Create a WebContents that represents the modal dialog, specifically
  // the structure that the Identity Registry hangs to.
  Shell* modal = CreateBrowser();
  auto config_url = GURL(BaseIdpUrl());

  modal->LoadURL(config_url);
  EXPECT_TRUE(WaitForLoadStop(modal->web_contents()));

  auto mock =
      std::make_unique<::testing::NiceMock<webid::MockDialogController>>();
  test_browser_client_->SetIdentityRequestDialogController(std::move(mock));

  webid::MockDialogController* controller =
      static_cast<webid::MockDialogController*>(
          test_browser_client_->GetIdentityRequestDialogControllerForTests());

  // Expects the account chooser to be opened. Selects the first account.
  EXPECT_CALL(*controller, ShowAccountsDialog)
      .WillOnce(::testing::WithArg<5>([&config_url](auto on_selected) {
        std::move(on_selected)
            .Run(config_url,
                 /* account_id=*/"not_real_account",
                 /* is_sign_in= */ true);
        return true;
      }));

  base::RunLoop run_loop;
  EXPECT_CALL(*controller, ShowModalDialog)
      .WillOnce(::testing::WithArg<0>(
          [&config_url, continue_on, &modal, &run_loop](const GURL& url) {
            // Expect that the relative continue_on url will be resolved
            // before opening the dialog.
            EXPECT_EQ(url.spec(), config_url.Resolve(continue_on));
            // When the pop-up window is opened, resolve it immediately by
            // returning a test web contents, which can then later be used
            // to refer to the identity registry.
            run_loop.Quit();
            return modal->web_contents();
          }));

  std::string script = R"(
          var result = navigator.credentials.get({
            identity: {
              providers: [{
                configURL: ')" +
                       BaseIdpUrl() + R"(',
                clientId: 'client_id_1',
                nonce: '12345',
                fields: [
                  'locale'
                ],
              }]
            }
         }).then(({token}) => token);
    )";

  // Kick off the identity credential request and deliberately
  // leave the promise hanging, since it requires UX permission
  // prompts to be accepted later.
  EXPECT_TRUE(content::ExecJs(shell(), script,
                              content::EXECUTE_SCRIPT_NO_RESOLVE_PROMISES));

  // Wait for the modal dialog to be resolved.
  run_loop.Run();

  std::string token = "--fake-token-from-pop-up-window--";

  base::RunLoop run_loop2;
  EXPECT_CALL(*controller, CloseModalDialog).WillOnce([&run_loop2]() {
    run_loop2.Quit();
  });

  // Resolve the hanging token request by notifying the registry.
  EXPECT_TRUE(content::ExecJs(
      modal, R"(IdentityProvider.resolve(')" + token + R"('))"));
  run_loop2.Run();

  // Finally, wait for the promise to resolve and compare its result
  // to the expected token that was provided in the modal dialog.
  EXPECT_EQ(token, EvalJs(shell(), "result"));
}

IN_PROC_BROWSER_TEST_F(WebIdAuthzBrowserTest, IdpLoginCallsResolve) {
  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());

  // Mark us as signed out from this IdP.
  GURL url{IdpRootUrl() + "/header/signout"};
  EXPECT_TRUE(NavigateToURLFromRenderer(shell(), url));

  // This will be used for the login dialog.
  Shell* modal = CreateBrowser();
  auto config_url = GURL(BaseIdpUrl());

  modal->LoadURL(config_url);
  EXPECT_TRUE(WaitForLoadStop(modal->web_contents()));

  auto mock =
      std::make_unique<::testing::NiceMock<webid::MockDialogController>>();
  test_browser_client_->SetIdentityRequestDialogController(std::move(mock));

  webid::MockDialogController* controller =
      static_cast<webid::MockDialogController*>(
          test_browser_client_->GetIdentityRequestDialogControllerForTests());

  base::RunLoop modal_dialog_loop;
  EXPECT_CALL(*controller, ShowModalDialog)
      .WillOnce(WithArgs<0, 2>(
          [&modal, &modal_dialog_loop](
              const GURL& url, webid::DialogController::DismissCallback cb) {
            modal_dialog_loop.Quit();
            return modal->web_contents();
          }));
  EXPECT_CALL(*controller, ShowLoadingDialog).WillOnce(Return(true));

  // Now run the actual test.
  std::string script = R"(
      promise = navigator.credentials.get({
        identity: {
          providers: [{
            configURL: ')" +
                       BaseIdpUrl() + R"(',
            clientId: 'client_id_1',
            nonce: '12345',
          }],
          mode: 'active'
        }
      });
    )";

  // Initiate the FedCM call
  EXPECT_TRUE(ExecJs(shell(), script, EXECUTE_SCRIPT_NO_RESOLVE_PROMISES));

  // Wait for the popup window to open.
  modal_dialog_loop.Run();

  // IdentityProvider.resolve() should be ignored and not crash.
  std::string expected_error =
      "NotAllowedError: Not allowed to provide a token.";
  EXPECT_EQ(
      expected_error,
      ExtractJsError(EvalJs(modal, R"(IdentityProvider.resolve('token'))")));
}

// Verify that an IdentityCredentialError exception is returned.
IN_PROC_BROWSER_TEST_F(WebIdBrowserTest, IdentityCredentialError) {
  IdpTestServer::ConfigDetails config_details = BuildValidConfigDetails();

  // Points the id assertion endpoint to a servlet.
  config_details.id_assertion_endpoint_url = "/error/id_assertion_endpoint.php";

  // Add a servlet to serve a response for the id assertion endpoint.
  config_details.servlets["/error/id_assertion_endpoint.php"] =
      base::BindRepeating([](const HttpRequest& request)
                              -> std::unique_ptr<HttpResponse> {
        auto response = std::make_unique<BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->set_content_type("text/json");
        response->set_content(
            R"({"error": {"code": "invalid_request", "url": "https://idp.com/error"}})");
        DCHECK(request.headers.contains("Origin"));
        response->AddCustomHeader(
            network::cors::header_names::kAccessControlAllowOrigin,
            request.headers.at("Origin"));
        response->AddCustomHeader(
            network::cors::header_names::kAccessControlAllowCredentials,
            "true");
        return response;
      });

  idp_server()->SetConfigResponseDetails(config_details);

  std::string expected_error =
      "IdentityCredentialError: Error retrieving a token.";
  EXPECT_EQ(expected_error,
            ExtractJsError(EvalJs(shell(), GetBasicRequestString())));
}

// Verify that non-HTTP(S) error URLs (such as `filesystem:` and `blob:` URLs
// wrapping the IdP origin or a same-site sibling origin) are dropped from both
// the error dialog callback and `IdentityCredentialError.url`, while valid
// HTTP(S) same-site error URLs are preserved.
IN_PROC_BROWSER_TEST_F(WebIdBrowserTest,
                       IdentityCredentialErrorRejectsNonHttpOrHttpsUrl) {
  std::string error_url_to_serve;

  IdpTestServer::ConfigDetails config_details = BuildValidConfigDetails();
  config_details.id_assertion_endpoint_url = "/error/id_assertion_endpoint.php";
  config_details.servlets["/error/id_assertion_endpoint.php"] =
      base::BindLambdaForTesting(
          [&error_url_to_serve](
              const HttpRequest& request) -> std::unique_ptr<HttpResponse> {
            auto response = std::make_unique<BasicHttpResponse>();
            response->set_code(net::HTTP_OK);
            response->set_content_type("text/json");
            response->set_content(base::StringPrintf(
                R"({"error": {"code": "invalid_request", "url": "%s"}})",
                error_url_to_serve.c_str()));
            CHECK(request.headers.contains("Origin"));
            response->AddCustomHeader(
                network::cors::header_names::kAccessControlAllowOrigin,
                request.headers.at("Origin"));
            response->AddCustomHeader(
                network::cors::header_names::kAccessControlAllowCredentials,
                "true");
            return response;
          });
  idp_server()->SetConfigResponseDetails(config_details);

  auto run_error_request = [&](const std::string& config_url,
                               const std::string& error_url,
                               bool expect_url_preserved) {
    SCOPED_TRACE(error_url);
    error_url_to_serve = error_url;

    auto mock = std::make_unique<NiceMock<webid::MockDialogController>>();
    webid::MockDialogController* controller = mock.get();
    test_browser_client_->SetIdentityRequestDialogController(std::move(mock));

    EXPECT_CALL(*controller, ShowAccountsDialog)
        .WillOnce(WithArg<5>(
            [&config_url](
                webid::DialogController::AccountSelectionCallback on_selected) {
              std::move(on_selected)
                  .Run(GURL(config_url), "not_real_account",
                       /*is_sign_in=*/true);
              return true;
            }));
    EXPECT_CALL(*controller, ShowErrorDialog)
        .WillOnce(WithArgs<5, 6, 7>(
            [&error_url, expect_url_preserved](
                const std::optional<IdentityCredentialTokenError>& error,
                webid::DialogController::DismissCallback dismiss_callback,
                webid::DialogController::MoreDetailsCallback
                    more_details_callback) {
              EXPECT_TRUE(error.has_value());
              if (error.has_value()) {
                if (expect_url_preserved) {
                  EXPECT_EQ(GURL(error_url), error->url);
                } else {
                  EXPECT_TRUE(error->url.is_empty());
                }
              }
              EXPECT_EQ(!expect_url_preserved, more_details_callback.is_null());
              std::move(dismiss_callback)
                  .Run(webid::DialogController::DismissReason::kOther);
              return true;
            }));

    const std::string script = base::StringPrintf(
        R"(
          (async () => {
            try {
              await navigator.credentials.get({
                identity: {
                  providers: [{
                    configURL: '%s',
                    clientId: 'client_id_1',
                    nonce: '12345',
                  }]
                }
              });
              return 'unexpected_success';
            } catch (e) {
              return e.name + '|' + e.error + '|' + e.url;
            }
          })()
        )",
        config_url.c_str());

    const std::string expected_url = expect_url_preserved ? error_url : "";
    EXPECT_EQ("IdentityCredentialError|invalid_request|" + expected_url,
              EvalJs(shell(), script));
  };

  const std::string same_site_idp_config_url = BaseRpUrl() + "/fedcm.json";

  // Non-HTTP(S) error URLs are dropped for both same-origin and cross-origin
  // same-site cases.
  run_error_request(BaseIdpUrl(),
                    "filesystem:" + IdpRootUrl() + "/temporary/details.html",
                    /*expect_url_preserved=*/false);
  run_error_request(BaseIdpUrl(), "blob:" + IdpRootUrl() + "/1234-5678",
                    /*expect_url_preserved=*/false);
  run_error_request(
      same_site_idp_config_url,
      "filesystem:https://victim.rp.example/temporary/details.html",
      /*expect_url_preserved=*/false);

  // Valid HTTP(S) same-origin and cross-origin same-site error URLs are
  // preserved.
  run_error_request(BaseIdpUrl(), IdpRootUrl() + "/error_details.html",
                    /*expect_url_preserved=*/true);
  run_error_request(same_site_idp_config_url,
                    "https://victim.rp.example/error_details.html",
                    /*expect_url_preserved=*/true);
}

// Verify that an CORSError is returned.
IN_PROC_BROWSER_TEST_F(WebIdBrowserTest, CorsError) {
  IdpTestServer::ConfigDetails config_details = BuildValidConfigDetails();

  // Points the id assertion endpoint to a servlet.
  config_details.id_assertion_endpoint_url = "/error/id_assertion_endpoint.php";

  // Add a servlet to serve a response for the id assertion endpoint.
  config_details.servlets["/error/id_assertion_endpoint.php"] =
      base::BindRepeating(
          [](const HttpRequest& request) -> std::unique_ptr<HttpResponse> {
            auto response = std::make_unique<BasicHttpResponse>();
            response->set_code(net::HTTP_FORBIDDEN);
            response->set_content_type("text/json");
            return response;
          });

  idp_server()->SetConfigResponseDetails(config_details);

  WebContentsConsoleObserver console_observer(shell()->web_contents());
  console_observer.SetPattern("Server did not send the correct CORS headers.");
  std::string expected_error =
      "IdentityCredentialError: Error retrieving a token.";
  EXPECT_EQ(expected_error,
            ExtractJsError(EvalJs(shell(), GetBasicRequestString())));
  ASSERT_TRUE(console_observer.Wait());
}

// Verify that auto re-authn can be triggered if the Rp is on the
// approved_clients list and the IdP has third party cookies access.
IN_PROC_BROWSER_TEST_F(WebIdBrowserTest,
                       IdpHas3PCAccessAndAddsRPInApprovedClients) {
  // Does not manually select any account. If auto re-authn is not triggered,
  // the test will time out.
  SetTestIdentityRequestDialogController(
      /*dialog_selected_account=*/std::nullopt);

  // The client id `client_id_1` is on the `approved_clients` list defined in
  // content/test/data/fedcm/accounts_endpoint.json so by exempting the IdP from
  // the check, auto re-authn can be triggered and a token can be returned.
  static_cast<webid::InMemoryFederatedPermissionContext*>(
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetFederatedIdentityPermissionContext())
      ->SetHasThirdPartyCookiesAccessForTesting(BaseIdpUrl(), BaseRpUrl());

  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());

  EXPECT_EQ(std::string(kToken), EvalJs(shell(), GetBasicRequestString()));
}

// Verify that using mediation in the wrong place adds log to console.
IN_PROC_BROWSER_TEST_F(WebIdBrowserTest,
                       MediationInIdentityCredentialRequestOptions) {
  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());

  std::string script = R"(
        (async () => {
          var x = (await navigator.credentials.get({
            identity: {
              providers: [{
                configURL: ')" +
                       BaseIdpUrl() + R"(',
                clientId: 'client_id_1',
                nonce: '12345',
              }],
              mediation: 'required'
            }
          }));
          return x.token;
        }) ()
    )";

  WebContentsConsoleObserver console_observer(shell()->web_contents());
  console_observer.SetPattern(
      "The 'mediation' parameter should be used outside of 'identity' in the "
      "FedCM API call.");
  EXPECT_EQ(std::string(kToken), EvalJs(shell(), script));
  ASSERT_TRUE(console_observer.Wait());
}

// Verify that using mediation in the right place does not add log to console.
IN_PROC_BROWSER_TEST_F(WebIdBrowserTest,
                       NoConsoleWarningWithProperMediationCall) {
  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());

  std::string script = R"(
        (async () => {
          var x = (await navigator.credentials.get({
            identity: {
              providers: [{
                configURL: ')" +
                       BaseIdpUrl() + R"(',
                clientId: 'client_id_1',
                nonce: '12345',
              }],
            },
            mediation: 'required'
          }));
          return x.token;
        }) ()
    )";

  WebContentsConsoleObserver console_observer(shell()->web_contents());
  EXPECT_EQ(std::string(kToken), EvalJs(shell(), script));
  // TODO(crbug.com/451219310): Remove when FedCM deprecation warnings removed.
  // EXPECT_TRUE(console_observer.messages().empty());
}

using WebIdModeBrowserTest = WebIdBrowserTest;

std::vector<uint8_t> TestSha256(std::string_view data) {
  std::string str = crypto::SHA256HashString(data);
  std::vector<uint8_t> result(str.begin(), str.end());
  return result;
}

class WebIdDelegationBrowserTest : public WebIdBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    std::vector<base::test::FeatureRef> features;
    features.push_back(features::kFedCm);
    features.push_back(features::kFedCmDelegation);
    scoped_feature_list_.InitWithFeatures(features, {});
  }

 protected:
  // Verifies that `request` is the Delegation API's issuance request for
  // `format`: it doesn't reveal the RP, has a JSON body with the format and the
  // account ID, and is signed with HTTP Message Signatures. Sets `account_id`
  // and `holder_key`, which the request carries in `Signature-Key`, if it is.
  static void VerifyAndParseIssuanceRequest(
      const HttpRequest& request,
      const std::string& format,
      std::string* account_id,
      std::optional<sdjwt::Jwk>* holder_key) {
    EXPECT_EQ(request.method, HttpMethod::METHOD_POST);

    // Assert that the Verifier's origin isn't passed to the issuer.
    ASSERT_TRUE(request.headers.contains("Origin"));
    EXPECT_EQ("null", request.headers.at("Origin"));

    ASSERT_TRUE(request.headers.contains("Content-Type"));
    EXPECT_EQ("application/json", request.headers.at("Content-Type"));
    std::optional<base::DictValue> body =
        base::JSONReader::ReadDict(request.content, base::JSON_PARSE_RFC);
    ASSERT_TRUE(body);
    EXPECT_EQ(body->FindStr("format"), format);
    EXPECT_FALSE(body->contains("holder_key"));
    std::optional<std::string_view> id = body->FindStr("account_id");
    ASSERT_TRUE(id);

    EXPECT_TRUE(request.headers.contains("Content-Digest"));
    EXPECT_TRUE(request.headers.contains("Signature-Input"));
    EXPECT_TRUE(request.headers.contains("Signature"));
    ASSERT_TRUE(request.headers.contains("Signature-Key"));
    std::optional<net::structured_headers::Dictionary> signature_key =
        net::structured_headers::ParseDictionary(
            request.headers.at("Signature-Key"));
    ASSERT_TRUE(signature_key);
    ASSERT_TRUE(signature_key->contains("sig"));
    const net::structured_headers::ParameterizedItem* sig =
        signature_key->at("sig").GetIfItem();
    ASSERT_TRUE(sig);
    ASSERT_TRUE(sig->item.is_token());
    EXPECT_EQ("hwk", sig->item.GetToken());
    base::DictValue key;
    for (const auto& [name, value] : sig->params) {
      ASSERT_TRUE(value.is_string());
      key.Set(name, value.GetString());
    }
    *account_id = std::string(*id);
    *holder_key = sdjwt::Jwk::From(std::move(key));
  }

  void SetVcIssuanceConfigDetails(base::RunLoop* run_loop) {
    IdpTestServer::ConfigDetails config_details = BuildValidConfigDetails();
    config_details.vc_issuance_endpoint_url = "/vc_issuance_endpoint.json";

    config_details.servlets["/vc_issuance_endpoint.json"] =
        base::BindLambdaForTesting([&](const HttpRequest& request)
                                       -> std::unique_ptr<HttpResponse> {
          std::string account_id;
          std::optional<sdjwt::Jwk> holder_key;
          VerifyAndParseIssuanceRequest(request, "vc+sd-jwt", &account_id,
                                        &holder_key);
          if (!holder_key) {
            ADD_FAILURE() << "Invalid issuance request";
            return nullptr;
          }

          auto response = std::make_unique<BasicHttpResponse>();
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/json");

          // Issues a real signed SD-JWT with a "sub" and "name" disclosures.
          sdjwt::Disclosure sub;
          sub.name = "sub";
          sub.value = account_id;
          sub.salt = sdjwt::Disclosure::CreateSalt();

          sdjwt::Disclosure name;
          name.name = "name";
          name.value = "Sam";
          name.salt = sdjwt::Disclosure::CreateSalt();

          sdjwt::Header header("ES256", "vc+sd-jwt");
          sdjwt::Payload payload;

          // Binds the holder's public key to the issued JWT.
          payload.cnf = sdjwt::ConfirmationKey(std::move(*holder_key));
          payload._sd = {
              *sub.Digest(base::BindRepeating(TestSha256)),
              *name.Digest(base::BindRepeating(TestSha256)),
          };
          sdjwt::Jwt jwt;
          jwt.header = *header.ToJson();
          jwt.payload = *payload.ToJson();
          jwt.Sign(sdjwt::CreateJwtSigner(private_key_));

          sdjwt::SdJwt sd_jwt;
          sd_jwt.jwt = jwt;
          sd_jwt.disclosures = {*sub.ToJson(), *name.ToJson()};

          response->set_content(R"({"token": ")" + sd_jwt.Serialize() +
                                R"("})");
          return response;
        });

    idp_server()->SetConfigResponseDetails(config_details);
  }

  // Configures the IdP to issue handle verification tokens: its config lists
  // "hvt+jwt" in its formats, and its VC issuance endpoint issues an HVT bound
  // to the holder's key.
  void SetHvtIssuanceConfigDetails() {
    IdpTestServer::ConfigDetails config_details = BuildValidConfigDetails();
    config_details.vc_issuance_endpoint_url = "/vc_issuance_endpoint.json";
    config_details.formats = "[\"hvt+jwt\"]";

    config_details.servlets["/vc_issuance_endpoint.json"] =
        base::BindLambdaForTesting(
            [&](const HttpRequest& request) -> std::unique_ptr<HttpResponse> {
              std::string account_id;
              std::optional<sdjwt::Jwk> holder_key;
              VerifyAndParseIssuanceRequest(request, "hvt+jwt", &account_id,
                                            &holder_key);
              if (!holder_key) {
                ADD_FAILURE() << "Invalid issuance request";
                return nullptr;
              }

              // Issues an HVT with no disclosures, bound to the holder's key.
              sdjwt::Header header("ES256", "hvt+jwt");
              sdjwt::Payload payload;
              payload.cnf = sdjwt::ConfirmationKey(std::move(*holder_key));
              sdjwt::Jwt jwt;
              jwt.header = *header.ToJson();
              jwt.payload = *payload.ToJson();
              jwt.Sign(sdjwt::CreateJwtSigner(private_key_));

              sdjwt::SdJwt sd_jwt;
              sd_jwt.jwt = jwt;

              auto response = std::make_unique<BasicHttpResponse>();
              response->set_code(net::HTTP_OK);
              response->set_content_type("text/json");
              response->set_content(R"({"issuance_token": ")" +
                                    sd_jwt.Serialize() + R"("})");
              return response;
            });

    idp_server()->SetConfigResponseDetails(config_details);
  }

  crypto::keypair::PrivateKey private_key_{
      crypto::keypair::PrivateKey::GenerateEcP256()};
};

IN_PROC_BROWSER_TEST_F(WebIdDelegationBrowserTest, IssueVCs) {
  base::RunLoop run_loop;
  SetVcIssuanceConfigDetails(&run_loop);

  EXPECT_TRUE(NavigateToURL(
      shell(), https_server().GetURL(kRpHostName, "/fedcm/sd_jwt.html")));

  std::string script = R"(
        (async () => {
          var x = (await navigator.credentials.get({
            identity: {
              providers: [{
                format: 'vc+sd-jwt',
                fields: ['name'],
                configURL: ')" +
                       BaseIdpUrl() + R"(',
                clientId: 'client_id_1',
                nonce: '12345',
              }],
              mode: 'active'
            },
          }));
          return x.token;
        }) ()
    )";

  auto token = EvalJs(shell(), script).ExtractString();

  auto public_key = sdjwt::ExportPublicKey(private_key_);

  EXPECT_TRUE(public_key);

  // Load the token into a string
  ASSERT_TRUE(ExecJs(shell(), "var token = '" + token + "';"));

  // Load the key into an object
  ASSERT_TRUE(ExecJs(shell(), "var key = " + *public_key->Serialize() + ";"));

  // Load the audience into a string
  ASSERT_TRUE(ExecJs(shell(), "var aud = '" + BaseRpUrl() + "';"));

  // Verify the SD-JWT+KB.
  EXPECT_THAT(
      EvalJs(shell(), "main(token, key, aud, '12345')").TakeValue().TakeList(),
      testing::UnorderedElementsAre("Sam"));
}

// Test that an IdP whose config lists "hvt+jwt" in its formats issues a token
// from its VC issuance endpoint, which the user agent binds to the RP, even
// though the RP doesn't ask for a format.
IN_PROC_BROWSER_TEST_F(WebIdDelegationBrowserTest, IssueHvt) {
  SetHvtIssuanceConfigDetails();

  EXPECT_TRUE(NavigateToURL(
      shell(), https_server().GetURL(kRpHostName, "/fedcm/sd_jwt.html")));

  std::string script = R"(
        (async () => {
          var x = (await navigator.credentials.get({
            identity: {
              providers: [{
                configURL: ')" +
                       BaseIdpUrl() + R"(',
                clientId: 'client_id_1',
                nonce: '12345',
                fields: [],
              }],
              mode: 'active'
            },
          }));
          return x.token;
        }) ()
    )";

  std::string token = EvalJs(shell(), script).ExtractString();

  std::optional<sdjwt::Jwk> public_key = sdjwt::ExportPublicKey(private_key_);
  ASSERT_TRUE(public_key);

  ASSERT_TRUE(ExecJs(shell(), "var token = '" + token + "';"));
  ASSERT_TRUE(ExecJs(shell(), "var key = " + *public_key->Serialize() + ";"));
  ASSERT_TRUE(ExecJs(shell(), "var aud = '" + BaseRpUrl() + "';"));

  // Verify the HVT+KB: the issuer's signature, the key binding to the RP and
  // its nonce. An HVT has no disclosures.
  EXPECT_THAT(
      EvalJs(shell(), "main(token, key, aud, '12345')").TakeValue().TakeList(),
      testing::IsEmpty());
}

class WebIdDelegationIdPRegistryBrowserTest
    : public WebIdDelegationBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    scoped_feature_list_.InitWithFeatures(
        {features::kFedCm, features::kFedCmDelegation,
         features::kFedCmIdPRegistration, features::kFedCmLightweightMode},
        {});
  }

 protected:
  base::HistogramTester histogram_tester_;
};

// Test that an RP can get an HVT from a registered IdP, without naming the
// IdP: the user agent requests it from the VC issuance endpoint because the
// IdP's config lists "hvt+jwt" in its formats.
IN_PROC_BROWSER_TEST_F(WebIdDelegationIdPRegistryBrowserTest, IssueHvt) {
  SetHvtIssuanceConfigDetails();

  // The IdP registers itself, and pushes its accounts, since the user agent
  // doesn't fetch the accounts of registered IdPs.
  GURL config_url(BaseIdpUrl());
  EXPECT_TRUE(NavigateToURL(shell(), config_url));
  EXPECT_TRUE(ExecJs(shell(), R"(
        (async () => {
          await IdentityProvider.register(')" +
                                  config_url.spec() + R"(');
          await navigator.login.setStatus("logged-in", {accounts: [
            {id: "not_real_account", name: "Test Name",
             email: "test@idp.example"}
          ]});
        }) ()
    )"));

  EXPECT_TRUE(NavigateToURL(
      shell(), https_server().GetURL(kRpHostName, "/fedcm/sd_jwt.html")));
  SetTestIdentityRequestDialogController("not_real_account");

  std::string script = R"(
        (async () => {
          var x = (await navigator.credentials.get({
            identity: {
              providers: [{
                configURL: 'any',
                clientId: 'client_id_1',
                nonce: '12345',
                fields: [],
              }],
            },
          }));
          return x.token;
        }) ()
    )";

  std::string token = EvalJs(shell(), script).ExtractString();

  std::optional<sdjwt::Jwk> public_key = sdjwt::ExportPublicKey(private_key_);
  ASSERT_TRUE(public_key);

  ASSERT_TRUE(ExecJs(shell(), "var token = '" + token + "';"));
  ASSERT_TRUE(ExecJs(shell(), "var key = " + *public_key->Serialize() + ";"));
  ASSERT_TRUE(ExecJs(shell(), "var aud = '" + BaseRpUrl() + "';"));

  EXPECT_THAT(
      EvalJs(shell(), "main(token, key, aud, '12345')").TakeValue().TakeList(),
      testing::IsEmpty());

  // The accounts that the IdP pushed were used, without fetching its accounts
  // endpoint.
  histogram_tester_.ExpectTotalCount("Blink.FedCm.AccountsRequestSent", 0);
}

IN_PROC_BROWSER_TEST_F(WebIdDelegationBrowserTest, ConditionalMediation) {
  auto mock =
      std::make_unique<::testing::NiceMock<webid::MockDialogController>>();
  // Keep a copy of the pointer before the std::move.
  webid::MockDialogController* controller = mock.get();
  test_browser_client_->SetIdentityRequestDialogController(std::move(mock));

  base::RunLoop modal_loop;
  auto configURL = BaseIdpUrl();
  EXPECT_CALL(*controller, ShowAccountsDialog)
      .WillOnce(
          ::testing::WithArg<5>([&modal_loop, &configURL](auto on_selected) {
            std::move(on_selected)
                .Run(GURL(configURL),
                     /*account_id=*/"not_real_account",
                     /*is_sign_in=*/true);

            modal_loop.Quit();

            return true;
          }));

  EXPECT_CALL(*controller, ShowLoadingDialog).WillOnce(Return(true));

  base::RunLoop run_loop;
  SetVcIssuanceConfigDetails(&run_loop);

  EXPECT_TRUE(NavigateToURL(
      shell(), https_server().GetURL(kRpHostName, "/fedcm/sd_jwt.html")));

  std::string script = R"(
    var token = navigator.credentials.get({
      mediation: 'conditional',
      identity: {
        providers: [{
          format: 'vc+sd-jwt',
          fields: ['name'],
          configURL: ')" +
                       configURL + R"(',
          clientId: 'client_id_1',
          nonce: '12345',
        }],
      },
    }).then(({token}) => token)
  )";

  // Await until the accounts are available for autofill.
  EXPECT_CALL(*controller, NotifyAutofillSourceReadyForTesting)
      .WillOnce([&run_loop]() { run_loop.Quit(); });

  auto promise = EvalJs(shell(), script, EXECUTE_SCRIPT_NO_RESOLVE_PROMISES);

  run_loop.Run();

  // Gets the pending conditional request.
  auto* source = webid::AutofillSource::FromPage(
      shell()->web_contents()->GetPrimaryPage());

  EXPECT_TRUE(source != nullptr);

  // Gets all the autofill suggestion and selects the first one.
  auto suggestions = source->GetAutofillSuggestions();
  EXPECT_TRUE(suggestions);
  EXPECT_EQ(suggestions->size(), 1ul);

  auto account = (*suggestions)[0];

  EXPECT_EQ(account->identity_provider->format, blink::mojom::Format::kSdJwt);

  source->NotifyAutofillSuggestionAccepted(
      account->identity_provider->idp_metadata.config_url, account->id,
      /*show_modal=*/true, base::NullCallback());

  // Wait for the user to accept the prompt.
  modal_loop.Run();

  // Verify that the token is correct.
  auto public_key = sdjwt::ExportPublicKey(private_key_);
  EXPECT_TRUE(public_key);

  // Load the key into an object
  ASSERT_TRUE(ExecJs(shell(), "var key = " + *public_key->Serialize() + ";"));

  // Load the audience into a string
  ASSERT_TRUE(ExecJs(shell(), "var aud = '" + BaseRpUrl() + "';"));

  // Verify the SD-JWT+KB.
  EXPECT_THAT(
      EvalJs(shell(), "(async () => main(await token, key, aud, '12345'))()")
          .TakeValue()
          .TakeList(),
      testing::UnorderedElementsAre("Sam"));
}

IN_PROC_BROWSER_TEST_F(WebIdDelegationBrowserTest,
                       ConditionalMediationForMediatedRequest) {
  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());

  auto mock =
      std::make_unique<::testing::NiceMock<webid::MockDialogController>>();
  // Keep a copy of the pointer before the std::move.
  webid::MockDialogController* controller = mock.get();
  test_browser_client_->SetIdentityRequestDialogController(std::move(mock));

  auto configURL = BaseIdpUrl();

  base::RunLoop run_loop;

  EXPECT_TRUE(NavigateToURL(shell(), GURL(configURL)));

  std::string script = R"(
    var token = navigator.credentials.get({
      mediation: 'conditional',
      identity: {
        providers: [{
          fields: ['name'],
          configURL: ')" +
                       configURL + R"(',
          clientId: 'client_id_1',
          nonce: '12345',
        }],
      },
    }).then(({token}) => token)
  )";

  // Await until the accounts are available for autofill.
  EXPECT_CALL(*controller, NotifyAutofillSourceReadyForTesting)
      .WillOnce([&run_loop]() { run_loop.Quit(); });

  auto promise = EvalJs(shell(), script, EXECUTE_SCRIPT_NO_RESOLVE_PROMISES);

  run_loop.Run();

  // Gets the pending conditional request.
  auto* source = webid::AutofillSource::FromPage(
      shell()->web_contents()->GetPrimaryPage());

  EXPECT_TRUE(source != nullptr);

  // Gets all the autofill suggestion and selects the first one.
  auto suggestions = source->GetAutofillSuggestions();
  EXPECT_TRUE(suggestions);
  EXPECT_EQ(suggestions->size(), 1ul);

  auto account = (*suggestions)[0];

  // Mediated FedCM has an empty format.
  EXPECT_EQ(account->identity_provider->format, std::nullopt);

  base::RunLoop callback;

  source->NotifyAutofillSuggestionAccepted(
      account->identity_provider->idp_metadata.config_url, account->id,
      /*show_modal=*/false,
      base::BindLambdaForTesting([&callback](bool accepted) {
        EXPECT_TRUE(accepted);
        callback.Quit();
      }));

  // Wait for the identity provider to return a token.
  callback.Run();

  // Assert that the conditional mediation request resolved and that
  // the right token was provided.
  EXPECT_EQ(std::string(kToken), EvalJs(shell(), "token"));
}

class WebIdMetricsBrowserTest : public WebIdBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    scoped_feature_list_.InitAndEnableFeature(features::kFedCmMetricsEndpoint);
  }

 protected:
  enum TestType { kSuccess, kAccountsFailure, kLoginFailure };
  void SetMetricsConfigDetails(base::RunLoop* run_loop, TestType type) {
    IdpTestServer::ConfigDetails config_details = BuildValidConfigDetails();
    if (type == kAccountsFailure) {
      config_details.accounts_endpoint_url = "/404";
    }
    if (type == kLoginFailure) {
      // Just load a file that does not call IdentityProvider.close.
      config_details.login_url = "/blue.html";
    }
    config_details.metrics_endpoint_url = "/metrics";
    config_details.servlets["/metrics"] = base::BindRepeating(
        [](WebIdMetricsBrowserTest* test, base::RunLoop* run_loop,
           const HttpRequest& request) -> std::unique_ptr<HttpResponse> {
          EXPECT_EQ(request.method, HttpMethod::METHOD_POST);
          EXPECT_EQ(request.has_content, true);

          if (request.headers.contains("Origin")) {
            test->metrics_request_origin_ = request.headers.at("Origin");
          } else {
            test->metrics_request_origin_.reset();
          }
          auto parameters = base::SplitStringPiece(request.content, "&",
                                                   base::TRIM_WHITESPACE,
                                                   base::SPLIT_WANT_NONEMPTY);
          for (const auto& param : parameters) {
            auto pair = base::SplitStringOnce(param, '=');
            if (pair) {
              test->metrics_parameters_.emplace(*pair);
            }
          }

          auto response = std::make_unique<BasicHttpResponse>();
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/json");
          response->set_content("{}");

          run_loop->Quit();
          return response;
        },
        this, base::Unretained(run_loop));

    idp_server()->SetConfigResponseDetails(config_details);
  }

  std::map<std::string, std::string> metrics_parameters_;
  std::optional<std::string> metrics_request_origin_;
};

IN_PROC_BROWSER_TEST_F(WebIdMetricsBrowserTest, Success) {
  base::RunLoop run_loop;
  SetMetricsConfigDetails(&run_loop, kSuccess);

  std::string script = R"(
        (async () => {
          var x = (await navigator.credentials.get({
            identity: {
              providers: [{
                configURL: ')" +
                       BaseIdpUrl() + R"(',
                clientId: 'client_id_1',
                nonce: '12345'
              }]
            }
          }));
          return x.token;
        }) ()
    )";

  EXPECT_EQ(std::string("[not a real token]"), EvalJs(shell(), script));
  run_loop.Run();
  ASSERT_TRUE(metrics_request_origin_);
  EXPECT_TRUE(metrics_request_origin_->starts_with("https://rp.example:"));
  EXPECT_EQ("success", metrics_parameters_["outcome"]);
  EXPECT_EQ(1ul, metrics_parameters_.count("time_to_show_ui"));
  EXPECT_EQ(1ul, metrics_parameters_.count("time_to_continue"));
  EXPECT_EQ(1ul, metrics_parameters_.count("time_to_receive_token"));
  EXPECT_EQ(1ul, metrics_parameters_.count("turnaround_time"));
  EXPECT_EQ(0ul, metrics_parameters_.count("error_code"));
  EXPECT_EQ(0ul, metrics_parameters_.count("did_show_ui"));
}

IN_PROC_BROWSER_TEST_F(WebIdMetricsBrowserTest, IdpLoginClosed) {
  // This will be used for the login dialog.
  Shell* modal = CreateBrowser();

  // Mark us as signed out from this IdP.
  GURL url{IdpRootUrl() + "/header/signout"};
  EXPECT_TRUE(NavigateToURLFromRenderer(shell(), url));

  auto mock =
      std::make_unique<::testing::NiceMock<webid::MockDialogController>>();
  // Keep a copy of the pointer before the std::move.
  webid::MockDialogController* controller = mock.get();
  test_browser_client_->SetIdentityRequestDialogController(std::move(mock));
  base::RunLoop modal_dialog_loop;
  webid::DialogController::DismissCallback saved_cb;
  EXPECT_CALL(*controller, ShowModalDialog)
      .WillOnce(WithArgs<0, 2>(
          [&modal, &modal_dialog_loop, &saved_cb](
              const GURL& url, webid::DialogController::DismissCallback cb) {
            modal->LoadURL(url);
            saved_cb = std::move(cb);
            modal_dialog_loop.Quit();
            return modal->web_contents();
          }));
  EXPECT_CALL(*controller, ShowLoadingDialog).WillOnce(Return(true));

  // Now run the actual test.
  base::RunLoop run_loop;
  SetMetricsConfigDetails(&run_loop, kLoginFailure);

  std::string script = R"(
      promise = navigator.credentials.get({
        identity: {
          providers: [{
            configURL: ')" +
                       BaseIdpUrl() + R"(',
            clientId: 'client_id_1',
            nonce: '12345'
          }],
          mode: 'active'
        }
      });
    )";

  // Initiate the FedCM call
  EXPECT_TRUE(ExecJs(shell(), script, EXECUTE_SCRIPT_NO_RESOLVE_PROMISES));

  // Wait for the popup window to open.
  modal_dialog_loop.Run();
  // Close the dialog and notify the callback.
  modal->Close();
  std::move(saved_cb).Run(webid::DialogController::DismissReason::kOther);

  std::string expected_error = "NetworkError: Error retrieving a token.";
  EXPECT_EQ(expected_error,
            ExtractJsError(EvalJs(shell(), "(async () => await promise)()")));

  // Wait for the metrics endpoint result
  run_loop.Run();

  EXPECT_EQ("null", metrics_request_origin_);
  EXPECT_EQ("failure", metrics_parameters_["outcome"]);
  // In the failure case we should not send timing data.
  EXPECT_EQ(0ul, metrics_parameters_.count("time_to_show_ui"));
  EXPECT_EQ(0ul, metrics_parameters_.count("time_to_continue"));
  EXPECT_EQ(0ul, metrics_parameters_.count("time_to_receive_token"));
  EXPECT_EQ(0ul, metrics_parameters_.count("turnaround_time"));
  EXPECT_EQ("200", metrics_parameters_["error_code"]);
  EXPECT_EQ("true", metrics_parameters_["did_show_ui"]);
}

IN_PROC_BROWSER_TEST_F(WebIdMetricsBrowserTest, Failure) {
  base::RunLoop run_loop;
  SetMetricsConfigDetails(&run_loop, kAccountsFailure);

  std::string script = R"(
        (async () => {
          var x = (await navigator.credentials.get({
            identity: {
              providers: [{
                configURL: ')" +
                       BaseIdpUrl() + R"(',
                clientId: 'client_id_1',
                nonce: '12345'
              }]
            }
          }));
          return x.token;
        }) ()
    )";

  std::string expected_error = "NetworkError: Error retrieving a token.";
  EXPECT_EQ(expected_error, ExtractJsError(EvalJs(shell(), script)));
  run_loop.Run();
  EXPECT_EQ("null", metrics_request_origin_);
  EXPECT_EQ("failure", metrics_parameters_["outcome"]);
  // In the failure case we should not send timing data.
  EXPECT_EQ(0ul, metrics_parameters_.count("time_to_show_ui"));
  EXPECT_EQ(0ul, metrics_parameters_.count("time_to_continue"));
  EXPECT_EQ(0ul, metrics_parameters_.count("time_to_receive_token"));
  EXPECT_EQ(0ul, metrics_parameters_.count("turnaround_time"));
  EXPECT_EQ("301", metrics_parameters_["error_code"]);
  EXPECT_EQ("false", metrics_parameters_["did_show_ui"]);
}

// Verify that stored accounts via login.setStatus can be used to complete
// a signin flow with an empty accounts endpoint.
IN_PROC_BROWSER_TEST_F(WebIdLightweightFedcmBrowserTest,
                       IdpSigninTopLevelSetViaJs) {
  GURL configURL = GURL(BaseIdpUrl());
  IdpTestServer::ConfigDetails config_details = BuildValidConfigDetails();
  config_details.accounts_endpoint_url = "";
  idp_server()->SetConfigResponseDetails(config_details);

  EXPECT_TRUE(NavigateToURL(shell(), configURL));

  EXPECT_FALSE(sharing_context()
                   ->GetIdpSigninStatus(url::Origin::Create(configURL))
                   .has_value());
  EXPECT_TRUE(NavigateToURLFromRenderer(shell(), configURL));
  base::RunLoop run_loop;

  sharing_context()->SetIdpStatusClosureForTesting(run_loop.QuitClosure());

  static constexpr char script[] = R"(
    (async () => {
      await navigator.login.setStatus("logged-in", {accounts: [
        {id: "12345", name: "User", email: "user@idp.example"}
      ]});
      return true;
    })()
  )";

  EXPECT_EQ(true, EvalJs(shell(), script));
  run_loop.Run();

  std::optional<bool> value =
      sharing_context()->GetIdpSigninStatus(url::Origin::Create(configURL));
  ASSERT_TRUE(value.has_value());
  EXPECT_TRUE(*value);
  base::ListValue accounts =
      sharing_context()->GetAccounts(url::Origin::Create(configURL));
  ASSERT_EQ(1U, accounts.size());
  EXPECT_EQ("12345", *accounts[0].GetDict().FindString("id"));
  EXPECT_EQ("User", *accounts[0].GetDict().FindString("name"));
  EXPECT_EQ("user@idp.example", *accounts[0].GetDict().FindString("email"));

  EXPECT_TRUE(NavigateToURL(
      shell(), https_server().GetURL(kRpHostName, "/title1.html")));

  SetTestIdentityRequestDialogController("12345");
  EXPECT_EQ(std::string(kToken), EvalJs(shell(), GetBasicRequestString()));
}

class WebIdNavigationInterceptionTest : public WebIdBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    scoped_feature_list_.InitAndEnableFeature(
        features::kFedCmNavigationInterception);
  }

 protected:
  using Servlet = base::RepeatingCallback<std::unique_ptr<HttpResponse>(
      const HttpRequest&)>;

  // Returns a servlet whose response asks FedCM to intercept the navigation,
  // with the test IdP's config.
  Servlet InterceptNavigationServlet() {
    return base::BindRepeating(
        [](const GURL& config_url,
           const HttpRequest& request) -> std::unique_ptr<HttpResponse> {
          auto response = std::make_unique<BasicHttpResponse>();
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/html");
          response->AddCustomHeader(
              "Federation-Initiate-Request",
              base::StringPrintf(R"(config_url="%s", client_id="client_id_1")",
                                 config_url.spec().c_str()));
          return response;
        },
        GURL(BaseIdpUrl()));
  }

  // Returns a servlet for the id assertion endpoint whose response has
  // `redirect_to`, a JSON value, as its `redirect_to` field.
  Servlet RedirectToServlet(std::string redirect_to) {
    return base::BindRepeating(
        [](const std::string& redirect_to,
           const HttpRequest& request) -> std::unique_ptr<HttpResponse> {
          auto response = std::make_unique<BasicHttpResponse>();
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/json");
          response->set_content(
              base::StrCat({R"({"redirect_to": )", redirect_to, "}"}));
          response->AddCustomHeader(
              network::cors::header_names::kAccessControlAllowOrigin,
              request.headers.at("Origin"));
          response->AddCustomHeader(
              network::cors::header_names::kAccessControlAllowCredentials,
              "true");
          return response;
        },
        std::move(redirect_to));
  }

  // Sets the RP's SameSite=Strict, SameSite=Lax and SameSite=None cookies, then
  // has the RP page navigate to the IdP, which intercepts the navigation and
  // responds to the token request with a `redirect_to` to the RP that uses
  // `method`. Returns the request that the RP receives.
  HttpRequest SignInAndRedirectToRp(HttpMethod method) {
    const GURL config_url(BaseIdpUrl());
    const GURL target_url = https_server().GetURL(kRpHostName, "/rp_target");

    BrowserContext* browser_context =
        shell()->web_contents()->GetBrowserContext();
    EXPECT_TRUE(SetCookie(browser_context, target_url,
                          "strict=1; Secure; SameSite=Strict"));
    EXPECT_TRUE(
        SetCookie(browser_context, target_url, "lax=1; Secure; SameSite=Lax"));
    EXPECT_TRUE(SetCookie(browser_context, target_url,
                          "none=1; Secure; SameSite=None"));

    IdpTestServer::ConfigDetails config_details = BuildValidConfigDetails();
    config_details.servlets["/intercept"] = InterceptNavigationServlet();
    config_details.id_assertion_endpoint_url =
        "/authz/id_assertion_endpoint.php";
    config_details.servlets["/authz/id_assertion_endpoint.php"] =
        RedirectToServlet(
            method == HttpMethod::METHOD_POST
                ? base::StringPrintf(
                      R"({"url": "%s", "method": "POST", "body": "body"})",
                      target_url.spec().c_str())
                : base::StringPrintf(R"("%s")", target_url.spec().c_str()));

    // Add a servlet that records the request that the RP receives.
    base::test::TestFuture<HttpRequest> rp_request_future;
    config_details.servlets["/rp_target"] = base::BindRepeating(
        [](base::RepeatingCallback<void(HttpRequest)> on_request,
           const HttpRequest& request) -> std::unique_ptr<HttpResponse> {
          on_request.Run(request);
          auto response = std::make_unique<BasicHttpResponse>();
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/html");
          return response;
        },
        rp_request_future.GetSequenceBoundRepeatingCallback());

    idp_server()->SetConfigResponseDetails(config_details);

    // The fixture's dialog controller selects the account.
    EXPECT_TRUE(BeginNavigateToURLFromRenderer(
        shell(), config_url.Resolve("/intercept")));
    return rp_request_future.Take();
  }
};

// Verify that redirect in IdentityProvider.resolve works correctly.
IN_PROC_BROWSER_TEST_F(WebIdNavigationInterceptionTest, resolveWithRedirect) {
  // For this test, we just want to test redirects without having to also
  // trigger interception, so override the check.
  webid::RequestService::GetOrCreateForCurrentDocument(
      shell()->web_contents()->GetPrimaryMainFrame())
      ->SetForceAllowRedirectToForTesting(true);

  IdpTestServer::ConfigDetails config_details = BuildValidConfigDetails();

  // Points the id assertion endpoint to a servlet.
  config_details.id_assertion_endpoint_url = "/authz/id_assertion_endpoint.php";

  // Points to the relative url of the authorization servlet.
  std::string continue_on = "/authz.html";

  // Add a servlet to serve a response for the id assertion endpoint.
  config_details.servlets["/authz/id_assertion_endpoint.php"] =
      base::BindRepeating(
          [](std::string url,
             const HttpRequest& request) -> std::unique_ptr<HttpResponse> {
            std::string content;
            content += "client_id=client_id_1&";
            content += "account_id=not_real_account&";
            content += "disclosure_text_shown=false&";
            content += "is_auto_selected=false&";
            content += "mode=passive&";
            content += "fields=name,email,picture";

            EXPECT_EQ(request.content, content);

            auto response = std::make_unique<BasicHttpResponse>();
            response->set_code(net::HTTP_OK);
            response->set_content_type("text/json");
            auto body = R"({"continue_on": ")" + url + R"("})";
            response->set_content(body);
            DCHECK(request.headers.contains("Origin"));
            response->AddCustomHeader(
                network::cors::header_names::kAccessControlAllowOrigin,
                request.headers.at("Origin"));
            response->AddCustomHeader(
                network::cors::header_names::kAccessControlAllowCredentials,
                "true");
            return response;
          },
          continue_on);

  idp_server()->SetConfigResponseDetails(config_details);

  // Create a WebContents that represents the modal dialog, specifically
  // the structure that the Identity Registry hangs to.
  Shell* modal = CreateBrowser();
  auto config_url = GURL(BaseIdpUrl());

  modal->LoadURL(config_url);
  EXPECT_TRUE(WaitForLoadStop(modal->web_contents()));

  auto mock =
      std::make_unique<::testing::NiceMock<webid::MockDialogController>>();
  test_browser_client_->SetIdentityRequestDialogController(std::move(mock));

  webid::MockDialogController* controller =
      static_cast<webid::MockDialogController*>(
          test_browser_client_->GetIdentityRequestDialogControllerForTests());

  // Expects the account chooser to be opened. Selects the first account.
  EXPECT_CALL(*controller, ShowAccountsDialog)
      .WillOnce(::testing::WithArg<5>([&config_url](auto on_selected) {
        std::move(on_selected)
            .Run(config_url,
                 /* account_id=*/"not_real_account",
                 /* is_sign_in= */ true);
        return true;
      }));

  base::RunLoop run_loop;
  EXPECT_CALL(*controller, ShowModalDialog)
      .WillOnce(::testing::WithArg<0>(
          [&config_url, continue_on, &modal, &run_loop](const GURL& url) {
            // Expect that the relative continue_on url will be resolved
            // before opening the dialog.
            EXPECT_EQ(url.spec(), config_url.Resolve(continue_on));
            // When the pop-up window is opened, resolve it immediately by
            // returning a test web contents, which can then later be used
            // to refer to the identity registry.
            run_loop.Quit();
            return modal->web_contents();
          }));

  std::string script = R"(
          var result = navigator.credentials.get({
            identity: {
              providers: [{
                configURL: ')" +
                       BaseIdpUrl() + R"(',
                clientId: 'client_id_1',
              }]
            }
         }).then(({token}) => token);
    )";

  // Kick off the identity credential request and deliberately
  // leave the promise hanging, since it requires UX permission
  // prompts to be accepted later.
  EXPECT_TRUE(content::ExecJs(shell(), script,
                              content::EXECUTE_SCRIPT_NO_RESOLVE_PROMISES));

  // Wait for the modal dialog to be resolved.
  run_loop.Run();

  base::RunLoop run_loop2;
  EXPECT_CALL(*controller, CloseModalDialog).WillOnce([&run_loop2]() {
    run_loop2.Quit();
  });

  LoadStopObserver stop_observer(shell()->web_contents());

  // Resolve the hanging token request by notifying the registry.
  EXPECT_TRUE(content::ExecJs(
      modal, R"(IdentityProvider.resolve('/title3.html', {redirect: true}))"));
  run_loop2.Run();

  // Wait for the redirect to load.
  stop_observer.Wait();

  EXPECT_EQ("/title3.html",
            shell()->web_contents()->GetLastCommittedURL().GetPath());
}

// Verify that redirect in IdentityProvider.resolve works correctly.
IN_PROC_BROWSER_TEST_F(WebIdNavigationInterceptionTest, redirectPOST) {
  // For this test, we just want to test redirects without having to also
  // trigger interception, so override the check.
  webid::RequestService::GetOrCreateForCurrentDocument(
      shell()->web_contents()->GetPrimaryMainFrame())
      ->SetForceAllowRedirectToForTesting(true);

  IdpTestServer::ConfigDetails config_details = BuildValidConfigDetails();

  // Points the id assertion endpoint to a servlet.
  config_details.id_assertion_endpoint_url = "/authz/id_assertion_endpoint.php";

  // Points to the relative url of the authorization servlet.
  std::string continue_on = "/authz.html";

  // Add a servlet to serve a response for the id assertion endpoint.
  config_details.servlets["/authz/id_assertion_endpoint.php"] =
      base::BindRepeating(
          [](std::string url,
             const HttpRequest& request) -> std::unique_ptr<HttpResponse> {
            std::string content;
            content += "client_id=client_id_1&";
            content += "account_id=not_real_account&";
            content += "disclosure_text_shown=false&";
            content += "is_auto_selected=false&";
            content += "mode=passive&";
            content += "fields=name,email,picture";

            EXPECT_EQ(request.content, content);

            auto response = std::make_unique<BasicHttpResponse>();
            response->set_code(net::HTTP_OK);
            response->set_content_type("text/json");
            static constexpr char body[] =
                R"({"redirect_to": {"url": "/title3.html",
            "method": "POST", "body": "body"}})";
            response->set_content(body);
            DCHECK(request.headers.contains("Origin"));
            response->AddCustomHeader(
                network::cors::header_names::kAccessControlAllowOrigin,
                request.headers.at("Origin"));
            response->AddCustomHeader(
                network::cors::header_names::kAccessControlAllowCredentials,
                "true");
            return response;
          },
          continue_on);

  idp_server()->SetConfigResponseDetails(config_details);

  // Create a WebContents that represents the modal dialog, specifically
  // the structure that the Identity Registry hangs to.
  Shell* modal = CreateBrowser();
  auto config_url = GURL(BaseIdpUrl());

  modal->LoadURL(config_url);
  EXPECT_TRUE(WaitForLoadStop(modal->web_contents()));

  auto mock =
      std::make_unique<::testing::NiceMock<webid::MockDialogController>>();
  test_browser_client_->SetIdentityRequestDialogController(std::move(mock));

  webid::MockDialogController* controller =
      static_cast<webid::MockDialogController*>(
          test_browser_client_->GetIdentityRequestDialogControllerForTests());

  // Expects the account chooser to be opened. Selects the first account.
  EXPECT_CALL(*controller, ShowAccountsDialog)
      .WillOnce(::testing::WithArg<5>([&config_url](auto on_selected) {
        std::move(on_selected)
            .Run(config_url,
                 /* account_id=*/"not_real_account",
                 /* is_sign_in= */ true);
        return true;
      }));

  std::string script = R"(
          var result = navigator.credentials.get({
            identity: {
              providers: [{
                configURL: ')" +
                       BaseIdpUrl() + R"(',
                clientId: 'client_id_1',
              }]
            }
         }).then(({token}) => token);
    )";

  // Kick off the identity credential request and deliberately
  // leave the promise hanging, since it requires UX permission
  // prompts to be accepted later.
  LoadStopObserver stop_observer(shell()->web_contents());
  EXPECT_TRUE(content::ExecJs(shell(), script,
                              content::EXECUTE_SCRIPT_NO_RESOLVE_PROMISES));

  // Wait for the redirect to load.
  stop_observer.Wait();

  EXPECT_EQ("/title3.html",
            shell()->web_contents()->GetLastCommittedURL().GetPath());

  content::NavigationEntry* entry = shell()
                                        ->web_contents()
                                        ->GetPrimaryMainFrame()
                                        ->GetController()
                                        .GetLastCommittedEntry();
  ASSERT_TRUE(entry);
  EXPECT_TRUE(entry->GetHasPostData());
}

// Verify that the POST that `redirect_to` sends to the RP after an intercepted
// navigation is a cross-site request from the IdP: its `Origin` header is the
// IdP's origin, `Sec-Fetch-Site` is `cross-site`, and the RP's SameSite=Strict
// and SameSite=Lax cookies are not sent. Regression test for
// crbug.com/590984668.
IN_PROC_BROWSER_TEST_F(WebIdNavigationInterceptionTest,
                       RedirectToPostIsCrossSiteRequestFromIdp) {
  HttpRequest rp_request = SignInAndRedirectToRp(HttpMethod::METHOD_POST);
  EXPECT_EQ(rp_request.method, HttpMethod::METHOD_POST);
  EXPECT_EQ(rp_request.headers["Origin"],
            url::Origin::Create(GURL(BaseIdpUrl())).Serialize());
  EXPECT_EQ(rp_request.headers["Sec-Fetch-Site"], "cross-site");
  EXPECT_EQ(rp_request.headers["Cookie"], "none=1");
}

// Same as above, but for a GET: `Sec-Fetch-Site` is `cross-site`, and the RP's
// SameSite=Lax cookies are sent but not its SameSite=Strict ones.
IN_PROC_BROWSER_TEST_F(WebIdNavigationInterceptionTest,
                       RedirectToGetIsCrossSiteRequestFromIdp) {
  HttpRequest rp_request = SignInAndRedirectToRp(HttpMethod::METHOD_GET);
  EXPECT_EQ(rp_request.method, HttpMethod::METHOD_GET);
  EXPECT_EQ(rp_request.headers["Sec-Fetch-Site"], "cross-site");
  EXPECT_EQ(rp_request.headers["Cookie"], "lax=1; none=1");
}

// Verify that `NavigationInterceptor` doesn't handle the navigation that
// `redirect_to` starts, even if its response asks for interception: its
// initiator origin isn't the RP's when the IdP is cross-origin with the RP, so
// it can't start another FedCM request on the RP's behalf.
IN_PROC_BROWSER_TEST_F(WebIdNavigationInterceptionTest,
                       RedirectToNavigationIsNotIntercepted) {
  const GURL config_url(BaseIdpUrl());
  // An IdP page that asks for interception, like the one that started the
  // sign-in.
  const GURL target_url = config_url.Resolve("/intercept_again");

  IdpTestServer::ConfigDetails config_details = BuildValidConfigDetails();
  config_details.servlets["/intercept"] = InterceptNavigationServlet();
  config_details.servlets["/intercept_again"] = InterceptNavigationServlet();
  config_details.id_assertion_endpoint_url = "/authz/id_assertion_endpoint.php";
  config_details.servlets["/authz/id_assertion_endpoint.php"] =
      RedirectToServlet(
          base::StringPrintf(R"("%s")", target_url.spec().c_str()));
  idp_server()->SetConfigResponseDetails(config_details);

  TestNavigationManager redirect_navigation(shell()->web_contents(),
                                            target_url);
  EXPECT_TRUE(BeginNavigateToURLFromRenderer(shell(),
                                             config_url.Resolve("/intercept")));
  ASSERT_TRUE(redirect_navigation.WaitForNavigationFinished());
  EXPECT_TRUE(redirect_navigation.was_committed());
}

class WebIdEmbedderInitiatedLoginTest : public WebIdBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    scoped_feature_list_.InitAndEnableFeature(
        features::kFedCmEmbedderInitiatedLogin);
  }
};

// Verify that embedder initiated login works correctly, especially in
// connection with redirects.
IN_PROC_BROWSER_TEST_F(WebIdEmbedderInitiatedLoginTest,
                       EmbedderInitiatedLogin) {
  IdpTestServer::ConfigDetails config_details = BuildValidConfigDetails();

  // Points the id assertion endpoint to a servlet.
  config_details.id_assertion_endpoint_url = "/authz/id_assertion_endpoint.php";

  const GURL config_url(BaseIdpUrl());

  // Add a servlet to serve a response for the interception.
  config_details.servlets["/intercept"] = base::BindRepeating(
      [](const GURL& config_url,
         const HttpRequest& request) -> std::unique_ptr<HttpResponse> {
        auto response = std::make_unique<BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->set_content_type("text/html");
        response->set_content("<html><body>Interception</body></html>");
        response->AddCustomHeader(
            "FedCM-Intercept-Navigation",
            base::StringPrintf("config_url=\"%s\", client_id=\"client_id_1\"",
                               config_url.spec().c_str()));
        return response;
      },
      config_url);

  // Add a servlet to serve a response for the id assertion endpoint.
  config_details.servlets["/authz/id_assertion_endpoint.php"] =
      base::BindRepeating(
          [](const HttpRequest& request) -> std::unique_ptr<HttpResponse> {
            std::string content;
            content += "client_id=client_id_1&";
            content += "account_id=not_real_account&";
            content += "disclosure_text_shown=false&";
            content += "is_auto_selected=false&";
            content += "mode=active&";
            content += "fields=name,email,picture";

            EXPECT_EQ(request.content, content);

            auto response = std::make_unique<BasicHttpResponse>();
            response->set_code(net::HTTP_OK);
            response->set_content_type("text/json");
            static constexpr char body[] =
                R"({"redirect_to": {"url": "/title3.html",
            "method": "POST", "body": "body"}})";
            response->set_content(body);
            DCHECK(request.headers.contains("Origin"));
            response->AddCustomHeader(
                network::cors::header_names::kAccessControlAllowOrigin,
                request.headers.at("Origin"));
            response->AddCustomHeader(
                network::cors::header_names::kAccessControlAllowCredentials,
                "true");
            return response;
          });

  idp_server()->SetConfigResponseDetails(config_details);

  // Create a WebContents that represents the modal dialog, specifically
  // the structure that the Identity Registry hangs to.
  Shell* modal = CreateBrowser();

  modal->LoadURL(config_url);
  EXPECT_TRUE(WaitForLoadStop(modal->web_contents()));

  auto mock = std::make_unique<NiceMock<webid::MockDialogController>>();
  test_browser_client_->SetIdentityRequestDialogController(std::move(mock));

  webid::MockDialogController* controller =
      static_cast<webid::MockDialogController*>(
          test_browser_client_->GetIdentityRequestDialogControllerForTests());

  ON_CALL(*controller, ShowLoadingDialog).WillByDefault(Return(true));

  // Expects the account chooser to be opened. Selects the first account.
  EXPECT_CALL(*controller, ShowAccountsDialog)
      .WillOnce(WithArg<5>([&config_url](auto on_selected) {
        // In the production code, the account autoselection is done in the
        // ShowAccountsDialog implementation. Because we can't use that here,
        // we still need to explicitly select the account.
        std::move(on_selected)
            .Run(config_url,
                 /* account_id=*/"not_real_account",
                 /* is_sign_in= */ true);
        return true;
      }));

  webid::FederatedEmbedderLoginRequest::Set(
      shell()->web_contents(), url::Origin::Create(config_url),
      "not_real_account", base::DoNothing());

  // Kick off the identity credential request via a navigation that the RP page
  // initiates. Navigations without an initiator are not intercepted.
  LoadStopObserver stop_observer(shell()->web_contents());
  EXPECT_TRUE(BeginNavigateToURLFromRenderer(shell(),
                                             config_url.Resolve("/intercept")));

  // Wait for the redirect to load.
  stop_observer.Wait();

  EXPECT_EQ("/title3.html",
            shell()->web_contents()->GetLastCommittedURL().GetPath());

  content::NavigationEntry* entry = shell()
                                        ->web_contents()
                                        ->GetPrimaryMainFrame()
                                        ->GetController()
                                        .GetLastCommittedEntry();
  ASSERT_TRUE(entry);
  EXPECT_TRUE(entry->GetHasPostData());
}

IN_PROC_BROWSER_TEST_F(WebIdEmbedderInitiatedLoginTest,
                       MismatchedIdPInPopupDoesNotTriggerEmbedderCallback) {
  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());

  const url::Origin expected_idp =
      url::Origin::Create(GURL("https://expected-idp.example"));
  const url::Origin actual_idp = url::Origin::Create(GURL(BaseIdpUrl()));
  EXPECT_NE(expected_idp, actual_idp);

  std::optional<webid::FederatedLoginResult> received_result;
  webid::FederatedEmbedderLoginRequest::Set(
      shell()->web_contents(), expected_idp, "expected_account",
      base::BindLambdaForTesting([&](webid::FederatedLoginResult result) {
        received_result = result;
      }));

  ShellAddedObserver popup_observer;
  GURL popup_url = https_server().GetURL(kRpHostName, "/title1.html");
  EXPECT_TRUE(
      ExecJs(shell(), JsReplace("window.open($1, '_blank');", popup_url)));
  Shell* popup = popup_observer.GetShell();
  ASSERT_TRUE(popup);
  EXPECT_TRUE(WaitForLoadStop(popup->web_contents()));

  RenderFrameHost* opener_rfh = popup->web_contents()->GetOpener();
  ASSERT_TRUE(opener_rfh);
  EXPECT_EQ(shell()->web_contents(),
            WebContents::FromRenderFrameHost(opener_rfh));
  webid::FederatedEmbedderLoginRequest* req =
      webid::FederatedEmbedderLoginRequest::Get(popup->web_contents());
  ASSERT_TRUE(req);
  EXPECT_EQ(expected_idp, req->idp_origin());

  EXPECT_EQ(std::string(kToken), EvalJs(popup, GetBasicRequestString()));

  EXPECT_FALSE(received_result.has_value());
  EXPECT_NE(nullptr,
            webid::FederatedEmbedderLoginRequest::Get(shell()->web_contents()));
}

IN_PROC_BROWSER_TEST_F(WebIdEmbedderInitiatedLoginTest,
                       MatchingIdPInPopupTriggersEmbedderCallback) {
  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());

  const url::Origin expected_idp = url::Origin::Create(GURL(BaseIdpUrl()));

  std::optional<webid::FederatedLoginResult> received_result;
  base::RunLoop run_loop;
  webid::FederatedEmbedderLoginRequest::Set(
      shell()->web_contents(), expected_idp, "expected_account",
      base::BindLambdaForTesting([&](webid::FederatedLoginResult result) {
        received_result = result;
        run_loop.Quit();
      }));

  ShellAddedObserver popup_observer;
  GURL popup_url = https_server().GetURL(kRpHostName, "/title1.html");
  EXPECT_TRUE(
      ExecJs(shell(), JsReplace("window.open($1, '_blank');", popup_url)));
  Shell* popup = popup_observer.GetShell();
  ASSERT_TRUE(popup);
  EXPECT_TRUE(WaitForLoadStop(popup->web_contents()));

  EXPECT_EQ(std::string(kToken), EvalJs(popup, GetBasicRequestString()));

  run_loop.Run();
  ASSERT_TRUE(received_result.has_value());
  EXPECT_EQ(webid::FederatedLoginResult::kSuccess, *received_result);
  EXPECT_EQ(nullptr,
            webid::FederatedEmbedderLoginRequest::Get(shell()->web_contents()));
}

// End-to-end tests verifying DevTools `Network` protocol events emitted for
// Email Verification Protocol fetches.
class WebIdEmailVerificationDevToolsBrowserTest
    : public ContentBrowserTest,
      public TestDevToolsProtocolClient {
 public:
  WebIdEmailVerificationDevToolsBrowserTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kEmailVerificationProtocol,
                              network::features::kConnectionAllowlists},
        /*disabled_features=*/{});
  }
  ~WebIdEmailVerificationDevToolsBrowserTest() override = default;

  // ContentBrowserTest:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    ContentBrowserTest::SetUpCommandLine(command_line);

    // Email verification identifies the issuer by a bare host name, so its
    // endpoints are fetched on the default HTTPS port (`:443`). Start listening
    // before the browser launches so `kHostResolverRules` can map `:443` for
    // the issuer host onto `issuer_server_`'s ephemeral port.
    issuer_server_.SetSSLConfig(EmbeddedTestServer::CERT_TEST_NAMES);
    issuer_server_.RegisterRequestHandler(base::BindRepeating(
        &WebIdEmailVerificationDevToolsBrowserTest::HandleIssuerRequest,
        base::Unretained(this)));
    CHECK(issuer_server_.InitializeAndListen());

    command_line->AppendSwitchASCII(
        network::switches::kHostResolverRules,
        base::StringPrintf("MAP %s:443 127.0.0.1:%d", kIssuerHost,
                           issuer_server_.port()));
    command_line->AppendSwitchASCII("dns-txt-resolver-url-prefix",
                                    DnsUrlPrefix().spec());
  }

  void SetUpOnMainThread() override {
    ContentBrowserTest::SetUpOnMainThread();

    host_resolver()->AddRule("*", "127.0.0.1");
    rp_server_.SetSSLConfig(EmbeddedTestServer::CERT_TEST_NAMES);
    rp_server_.RegisterRequestHandler(base::BindRepeating(
        &WebIdEmailVerificationDevToolsBrowserTest::HandleRpRequest,
        base::Unretained(this)));
    ASSERT_TRUE(rp_server_.Start());
    issuer_server_.StartAcceptingConnections();
  }

  void TearDownOnMainThread() override {
    DetachProtocolClient();
    ContentBrowserTest::TearDownOnMainThread();
  }

 protected:
  static constexpr char kEmail[] = "jane@example.com";
  static constexpr char kEmailVerificationWellKnownPath[] =
      "/.well-known/email-verification";
  static constexpr char kAccountsPath[] = "/accounts";
  static constexpr char kTokenPath[] = "/token";
  static constexpr char kJwksPath[] = "/jwks";
  static constexpr char kEmailVerificationType[] = "EmailVerification";
  static constexpr char kFedCmType[] = "FedCM";
  static constexpr char kRequestIdKey[] = "requestId";
  static constexpr char kTypeKey[] = "type";
  static constexpr char kErrorTextKey[] = "errorText";
  static constexpr char kRequestWillBeSentEvent[] = "Network.requestWillBeSent";
  static constexpr char kResponseReceivedEvent[] = "Network.responseReceived";
  static constexpr char kLoadingFinishedEvent[] = "Network.loadingFinished";
  static constexpr char kLoadingFailedEvent[] = "Network.loadingFailed";

  // Resolves `relative_url` against the default-port HTTPS origin of
  // `kIssuerHost`.
  GURL IssuerUrl(std::string_view relative_url) const {
    return GURL(base::StrCat({"https://", kIssuerHost})).Resolve(relative_url);
  }

  // Returns the full DNS TXT query URL issued for `kEmailDomain`.
  GURL DnsUrl() const {
    return GURL(base::StrCat(
        {DnsUrlPrefix().spec(), "_email-verification.", kEmailDomain}));
  }

  GURL RpUrl() const { return rp_server_.GetURL(kRpHost, kRpPath); }

  GURL BlockedRpUrl() const {
    return rp_server_.GetURL(kRpHost, kBlockedRpPath);
  }

  int issuer_request_count() const { return issuer_request_count_.load(); }

  // Navigates the main frame to `url`, attaches the DevTools protocol client,
  // and enables the `Network` domain after navigation completes so page-load
  // requests do not mix with WebID requests.
  void NavigateAndEnableNetwork(const GURL& url) {
    ASSERT_TRUE(NavigateToURL(shell(), url));
    AttachToWebContents(shell()->web_contents());
    SendCommandSync("Network.enable");
  }

  // Waits for a `Network.requestWillBeSent` event for `url`, verifies its
  // resource and initiator types, and writes its `requestId` to
  // `out_request_id`.
  void ExpectRequestWillBeSentHasType(const GURL& url,
                                      std::string_view expected_type,
                                      std::string* out_request_id) {
    SCOPED_TRACE(url.spec());
    const base::DictValue will_be_sent = WaitForMatchingNotification(
        kRequestWillBeSentEvent,
        base::BindLambdaForTesting([&](const base::DictValue& params) {
          const std::string* request_url =
              params.FindStringByDottedPath(kRequestUrlPath);
          return request_url && *request_url == url.spec();
        }));
    const std::string* request_id = will_be_sent.FindString(kRequestIdKey);
    ASSERT_TRUE(request_id);
    *out_request_id = *request_id;
    const std::string* request_type = will_be_sent.FindString(kTypeKey);
    ASSERT_TRUE(request_type);
    EXPECT_EQ(expected_type, *request_type);
    const std::string* initiator_type =
        will_be_sent.FindStringByDottedPath(kInitiatorTypePath);
    ASSERT_TRUE(initiator_type);
    EXPECT_EQ(expected_type, *initiator_type);
  }

  // Verifies that `url` emits `Network.requestWillBeSent`,
  // `Network.responseReceived` (HTTP 200), and `Network.loadingFinished` with
  // `expected_type`.
  void ExpectCompletedRequestHasType(const GURL& url,
                                     std::string_view expected_type) {
    SCOPED_TRACE(url.spec());
    std::string request_id;
    ASSERT_NO_FATAL_FAILURE(
        ExpectRequestWillBeSentHasType(url, expected_type, &request_id));

    const base::DictValue response_received = WaitForMatchingNotification(
        kResponseReceivedEvent,
        base::BindLambdaForTesting([&](const base::DictValue& params) {
          const std::string* id = params.FindString(kRequestIdKey);
          return id && *id == request_id;
        }));
    const std::string* response_type = response_received.FindString(kTypeKey);
    ASSERT_TRUE(response_type);
    EXPECT_EQ(expected_type, *response_type);
    EXPECT_EQ(net::HTTP_OK,
              response_received.FindIntByDottedPath(kResponseStatusPath));

    WaitForMatchingNotification(
        kLoadingFinishedEvent,
        base::BindLambdaForTesting([&](const base::DictValue& params) {
          const std::string* id = params.FindString(kRequestIdKey);
          return id && *id == request_id;
        }));
  }

 private:
  static constexpr char kEmailDomain[] = "example.com";
  static constexpr char kRpHost[] = "a.test";
  static constexpr char kIssuerHost[] = "b.test";
  static constexpr char kRpPath[] = "/rp.html";
  static constexpr char kBlockedRpPath[] = "/blocked.html";
  static constexpr char kDnsPath[] = "/dns";
  static constexpr char kRequestUrlPath[] = "request.url";
  static constexpr char kInitiatorTypePath[] = "initiator.type";
  static constexpr char kResponseStatusPath[] = "response.status";

  // Returns the DNS-over-HTTPS query URL prefix used in tests.
  GURL DnsUrlPrefix() const {
    return IssuerUrl(base::StrCat({kDnsPath, "?name="}));
  }

  std::unique_ptr<HttpResponse> HandleRpRequest(const HttpRequest& request) {
    auto response = std::make_unique<BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->set_content_type("text/html");
    response->set_content("<!DOCTYPE html><title>RP</title>");
    if (request.GetURL().GetPath() == kBlockedRpPath) {
      response->AddCustomHeader("Connection-Allowlist", "(response-origin)");
    }
    return response;
  }

  std::unique_ptr<HttpResponse> HandleIssuerRequest(
      const HttpRequest& request) {
    issuer_request_count_.fetch_add(1);
    auto json_response = [](std::string_view content) {
      auto response = std::make_unique<BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type(kTestContentType);
      response->set_content(content);
      return response;
    };

    const std::string path = request.GetURL().GetPath();
    if (path == kDnsPath) {
      return json_response(base::StringPrintf(
          R"({"Status":0,"Answer":[{"type":16,"data":"iss=%s"}]})",
          kIssuerHost));
    }
    if (path == kEmailVerificationWellKnownPath) {
      return json_response(base::StringPrintf(
          R"({"issuer":"https://%s","issuance_endpoint":"%s","jwks_uri":"%s",)"
          R"("signing_alg_values_supported":["RS256"]})",
          kIssuerHost, IssuerUrl(kTokenPath).spec().c_str(),
          IssuerUrl(kJwksPath).spec().c_str()));
    }
    if (path == kExpectedWellKnownPath) {
      return json_response(base::StringPrintf(
          R"({"accounts_endpoint":"%s","login_url":"/login"})", kAccountsPath));
    }
    if (path == kAccountsPath) {
      return json_response(base::StringPrintf(
          R"({"accounts":[{"id":"1234","email":"%s"}]})", kEmail));
    }
    // Minimal JSON stubs suffice because these tests verify the DevTools
    // network events emitted through fetch completion rather than SD-JWT
    // cryptographic verification.
    if (path == kTokenPath) {
      return json_response(R"({"issuance_token":"e30.e30.sig~"})");
    }
    if (path == kJwksPath) {
      return json_response(R"({"keys":[]})");
    }
    return nullptr;
  }

  base::test::ScopedFeatureList feature_list_;
  std::atomic<int> issuer_request_count_{0};
  EmbeddedTestServer rp_server_{EmbeddedTestServer::TYPE_HTTPS};
  EmbeddedTestServer issuer_server_{EmbeddedTestServer::TYPE_HTTPS};
};

// Verifies that Email Verification Protocol network requests are reported to
// DevTools with the `EmailVerification` resource and initiator types, while the
// FedCM well-known and accounts sub-requests keep the `FedCM` type.
IN_PROC_BROWSER_TEST_F(WebIdEmailVerificationDevToolsBrowserTest,
                       ReportsNetworkRequestTypes) {
  ASSERT_NO_FATAL_FAILURE(NavigateAndEnableNetwork(RpUrl()));

  webid::EmailVerifier* verifier = webid::EmailVerifier::GetOrCreateForFrame(
      shell()->web_contents()->GetPrimaryMainFrame());

  base::test::TestFuture<std::optional<webid::EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      check_future;
  verifier->CheckIfVerifiable(kEmail,
                              /*relying_party_accepted_algs=*/std::nullopt,
                              webid::EmailVerifier::BrandIconSize{40, 20},
                              /*on_dns_resolved_callback=*/base::DoNothing(),
                              check_future.GetCallback());
  EXPECT_EQ(blink::mojom::EmailVerificationRequestResult::kSuccess,
            check_future.Get<1>());
  const std::optional<webid::EmailVerifier::Result>& check_result =
      check_future.Get<0>();
  ASSERT_TRUE(check_result.has_value());
  EXPECT_EQ(kEmail, check_result->email);
  EXPECT_EQ(url::Origin::Create(IssuerUrl("/")), check_result->issuer_origin);

  base::test::TestFuture<std::optional<std::string>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      verify_future;
  verifier->Verify(*check_result, "test_nonce", verify_future.GetCallback());
  EXPECT_FALSE(verify_future.Get<0>().has_value());
  EXPECT_EQ(blink::mojom::EmailVerificationRequestResult::kTokenMalformedSdJwt,
            verify_future.Get<1>());

  ASSERT_NO_FATAL_FAILURE(
      ExpectCompletedRequestHasType(DnsUrl(), kEmailVerificationType));
  ASSERT_NO_FATAL_FAILURE(ExpectCompletedRequestHasType(
      IssuerUrl(kEmailVerificationWellKnownPath), kEmailVerificationType));
  ASSERT_NO_FATAL_FAILURE(ExpectCompletedRequestHasType(
      IssuerUrl(kTokenPath), kEmailVerificationType));
  ASSERT_NO_FATAL_FAILURE(ExpectCompletedRequestHasType(
      IssuerUrl(kJwksPath), kEmailVerificationType));
  ASSERT_NO_FATAL_FAILURE(ExpectCompletedRequestHasType(
      IssuerUrl(kExpectedWellKnownPath), kFedCmType));
  ASSERT_NO_FATAL_FAILURE(
      ExpectCompletedRequestHasType(IssuerUrl(kAccountsPath), kFedCmType));
}

// Verifies that an Email Verification Protocol request blocked by the
// initiator frame's `Connection-Allowlist` reports `EmailVerification` on both
// `Network.requestWillBeSent` and `Network.loadingFailed` without sending any
// network request or follow-up issuer fetches.
IN_PROC_BROWSER_TEST_F(WebIdEmailVerificationDevToolsBrowserTest,
                       BlockedRequestReportsEmailVerificationType) {
  ASSERT_NO_FATAL_FAILURE(NavigateAndEnableNetwork(BlockedRpUrl()));

  base::test::TestFuture<std::optional<webid::EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      check_future;
  webid::EmailVerifier::GetOrCreateForFrame(
      shell()->web_contents()->GetPrimaryMainFrame())
      ->CheckIfVerifiable(kEmail,
                          /*relying_party_accepted_algs=*/std::nullopt,
                          webid::EmailVerifier::BrandIconSize{40, 20},
                          /*on_dns_resolved_callback=*/base::DoNothing(),
                          check_future.GetCallback());
  EXPECT_FALSE(check_future.Get<0>().has_value());
  EXPECT_EQ(blink::mojom::EmailVerificationRequestResult::kDnsFetchFailed,
            check_future.Get<1>());
  EXPECT_EQ(0, issuer_request_count());

  std::string request_id;
  ASSERT_NO_FATAL_FAILURE(ExpectRequestWillBeSentHasType(
      DnsUrl(), kEmailVerificationType, &request_id));

  const base::DictValue loading_failed = WaitForMatchingNotification(
      kLoadingFailedEvent,
      base::BindLambdaForTesting([&](const base::DictValue& params) {
        const std::string* id = params.FindString(kRequestIdKey);
        return id && *id == request_id;
      }));
  const std::string* failed_type = loading_failed.FindString(kTypeKey);
  ASSERT_TRUE(failed_type);
  EXPECT_EQ(kEmailVerificationType, *failed_type);
  const std::string* error_text = loading_failed.FindString(kErrorTextKey);
  ASSERT_TRUE(error_text);
  EXPECT_EQ(net::ErrorToString(net::ERR_NETWORK_ACCESS_REVOKED), *error_text);
  EXPECT_FALSE(HasExistingNotification(kRequestWillBeSentEvent));
  EXPECT_FALSE(HasExistingNotification(kResponseReceivedEvent));
  EXPECT_FALSE(HasExistingNotification(kLoadingFinishedEvent));
}

IN_PROC_BROWSER_TEST_F(WebIdBrowserTest, NeverCompositedInitiateTokenRequest) {
  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());

  std::unique_ptr<WebContents> web_contents =
      CreateNeverCompositedWebContents();
  ASSERT_TRUE(NavigateToURL(
      web_contents.get(), https_server().GetURL(kRpHostName, "/title1.html")));
  idp_server()->ResetIdpRequestCount();

  EXPECT_EQ(
      "NetworkError: Error retrieving a token.",
      ExtractJsError(EvalJs(web_contents.get(), GetBasicRequestString())));
  EXPECT_EQ(0, idp_server()->idp_request_count());
}

IN_PROC_BROWSER_TEST_F(WebIdIdPRegistryBrowserTest,
                       NeverCompositedRegisterIdP) {
  GURL config_url(BaseIdpUrl());
  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());

  std::unique_ptr<WebContents> web_contents =
      CreateNeverCompositedWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents.get(), config_url));
  idp_server()->ResetIdpRequestCount();

  std::string script = R"(
      (async () => {
        await IdentityProvider.register(')" +
                       config_url.spec() + R"(');
        return true;
      })()
  )";

  EXPECT_EQ(
      "NotAllowedError: There is no transient user activation for identity "
      "provider registration.",
      ExtractJsError(
          EvalJs(web_contents.get(), script, EXECUTE_SCRIPT_NO_USER_GESTURE)));
  EXPECT_TRUE(sharing_context()->GetRegisteredIdPs().empty());
  EXPECT_EQ(0, idp_server()->idp_request_count());
}

IN_PROC_BROWSER_TEST_F(WebIdIdPRegistryBrowserTest,
                       NeverCompositedUnregisterIdP) {
  GURL config_url(BaseIdpUrl());
  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());
  sharing_context()->RegisterIdP(config_url);
  ASSERT_EQ(std::vector<GURL>{config_url},
            sharing_context()->GetRegisteredIdPs());

  std::unique_ptr<WebContents> web_contents =
      CreateNeverCompositedWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents.get(), config_url));

  std::string script = R"(
      (async () => {
        await IdentityProvider.unregister(')" +
                       config_url.spec() + R"(');
        return true;
      })()
  )";

  EXPECT_EQ("NotAllowedError: Not allowed to unregister the Identity Provider.",
            ExtractJsError(EvalJs(web_contents.get(), script)));
  EXPECT_EQ(std::vector<GURL>{config_url},
            sharing_context()->GetRegisteredIdPs());
}

IN_PROC_BROWSER_TEST_F(WebIdBrowserTest, NeverCompositedPreventSilentAccess) {
  GURL rp_url = https_server().GetURL(kRpHostName, "/title1.html");
  url::Origin rp_origin = url::Origin::Create(rp_url);

  std::unique_ptr<WebContents> web_contents =
      CreateNeverCompositedWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents.get(), rp_url));
  ASSERT_FALSE(permission_context()->RequiresUserMediation(rp_origin));

  EXPECT_EQ(true, EvalJs(web_contents.get(), R"(
      (async () => {
        // `content_shell` does not bind `blink.mojom.CredentialManager`, so
        // `preventSilentAccess()` rejects on that pipe while still sending
        // `FederatedRequestService::PreventSilentAccess()`. Round-trip on
        // `FederatedRequestService` to ensure it is handled before checking.
        await navigator.credentials.preventSilentAccess().catch(() => {});
        await IdentityProvider.resolve('token').catch(() => {});
        return true;
      })()
  )"));
  EXPECT_FALSE(permission_context()->RequiresUserMediation(rp_origin));
}

IN_PROC_BROWSER_TEST_F(WebIdBrowserTest, NeverCompositedRequestUserInfo) {
  idp_server()->SetConfigResponseDetails(BuildValidConfigDetails());
  GURL rp_url = https_server().GetURL(kRpHostName, "/title1.html");
  url::Origin rp_origin = url::Origin::Create(rp_url);
  url::Origin idp_origin = url::Origin::Create(GURL(BaseIdpUrl()));

  permission_context()->SetIdpSigninStatus(idp_origin, true, std::nullopt);
  permission_context()->GrantSharingPermission(rp_origin, rp_origin, idp_origin,
                                               "carl21334213");

  std::unique_ptr<WebContents> web_contents =
      CreateNeverCompositedWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents.get(), rp_url));

  std::string add_iframe_script = R"(
      new Promise((resolve, reject) => {
        const iframe = document.createElement('iframe');
        iframe.allow = 'identity-credentials-get';
        iframe.src = ')" + IdpRootUrl() +
                                  R"(/title1.html';
        iframe.onload = () => resolve(true);
        iframe.onerror = () => reject(new Error('iframe load failed'));
        document.body.appendChild(iframe);
      })
  )";
  ASSERT_EQ(true, EvalJs(web_contents.get(), add_iframe_script));

  RenderFrameHost* iframe =
      ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_NE(nullptr, iframe);
  idp_server()->ResetIdpRequestCount();

  std::string user_info_script = R"(
      (async () => {
        return await IdentityProvider.getUserInfo({
          configURL: ')" + BaseIdpUrl() +
                                 R"(',
          clientId: 'client_id_1',
        });
      })()
  )";

  EXPECT_EQ("NetworkError: Error retrieving user info.",
            ExtractJsError(EvalJs(iframe, user_info_script)));
  EXPECT_EQ(0, idp_server()->idp_request_count());
}

IN_PROC_BROWSER_TEST_F(WebIdBrowserTest, NeverCompositedDisconnect) {
  IdpTestServer::ConfigDetails config_details = BuildValidConfigDetails();
  config_details.disconnect_endpoint_url = "/fedcm/disconnect_endpoint.json";
  config_details.servlets[config_details.disconnect_endpoint_url] =
      base::BindRepeating(
          [](const HttpRequest& request) -> std::unique_ptr<HttpResponse> {
            auto response = std::make_unique<BasicHttpResponse>();
            response->set_code(net::HTTP_OK);
            response->set_content_type("application/json");
            CHECK(request.headers.contains("Origin"));
            response->AddCustomHeader(
                network::cors::header_names::kAccessControlAllowOrigin,
                request.headers.at("Origin"));
            response->AddCustomHeader(
                network::cors::header_names::kAccessControlAllowCredentials,
                "true");
            response->set_content(R"({"account_id": "not_real_account"})");
            return response;
          });
  idp_server()->SetConfigResponseDetails(config_details);

  GURL rp_url = https_server().GetURL(kRpHostName, "/title1.html");
  url::Origin rp_origin = url::Origin::Create(rp_url);
  url::Origin idp_origin = url::Origin::Create(GURL(BaseIdpUrl()));

  permission_context()->GrantSharingPermission(rp_origin, rp_origin, idp_origin,
                                               "not_real_account");
  ASSERT_TRUE(permission_context()->HasSharingPermission(rp_origin, rp_origin,
                                                         idp_origin));

  std::unique_ptr<WebContents> web_contents =
      CreateNeverCompositedWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents.get(), rp_url));
  idp_server()->ResetIdpRequestCount();

  std::string disconnect_script = R"(
      (async () => {
        await IdentityCredential.disconnect({
          configURL: ')" + BaseIdpUrl() +
                                  R"(',
          clientId: 'client_id_1',
          accountHint: 'not_real_account',
        });
        return true;
      })()
  )";

  EXPECT_EQ("NetworkError: Error disconnecting account.",
            ExtractJsError(EvalJs(web_contents.get(), disconnect_script)));
  EXPECT_EQ(0, idp_server()->idp_request_count());
  EXPECT_TRUE(permission_context()->HasSharingPermission(rp_origin, rp_origin,
                                                         idp_origin));
}

}  // namespace content
