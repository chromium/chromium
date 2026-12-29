// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// End-to-end browser tests for Desktop FedCM.
//
// Existing FedCM browser tests either pass `--use-fake-ui-for-fedcm`, mock
// `content::webid::DialogController` at the `content/` boundary, or instantiate
// Desktop Views directly with fake delegates (`FedCmAccountSelectionView`,
// `ChromeDialogController`, `FakeDelegate`, `MockAccountSelectionView`). As a
// result, regressions crossing Blink, `RequestHandler`,
// `ChromeDialogController`, and Desktop Views are not caught by a single test.
//
// Every test in this file exercises the full production stack end to end using
// only public boundaries (no FedCM mocks and no internal FedCM UI or protocol
// headers — enforced by the `e2e_browser_tests` target in BUILD.gn and DEPS):
//
//   Blink JS `navigator.credentials.get({identity: ...})`
//     -> Mojo -> `RequestService` / `RequestHandler`
//     -> real HTTPS `EmbeddedTestServer` (well-known, config, accounts,
//        client_metadata, id_assertion, login popup, continue_on popup)
//     -> Chrome `ChromeDialogController` (`content::webid::DialogController`)
//     -> real Desktop Views (`Bubble`, `Modal`, `Chip`, `AmbientBubble`, popup)
//     -> real user button clicks & DevTools / Actor / tab lifecycle
//     -> resolved JS Promise / `DOMException` + HTTP assertions + UMA.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/function_ref.h"
#include "base/json/json_writer.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_metadata.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/page_action/page_action_controller.h"
#include "chrome/browser/ui/page_action/page_action_observer.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/page_action/test_support/page_action_test_accessor.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/permissions/permission_request_manager.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/webid/autofill_source.h"
#include "content/public/browser/webid/identity_request_account.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_devtools_protocol_client.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/events/event.h"
#include "ui/gfx/geometry/point.h"
#include "ui/strings/grit/ui_strings.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"
#include "ui/views/views_switches.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

constexpr char kRpHost[] = "rp.example";
constexpr char kIdp1Host[] = "idp1.example";
constexpr char kIdp2Host[] = "idp2.example";

constexpr char kToken1[] = "e2e-token-from-idp1";

// Histogram bucket constants (matching tools/metrics/histograms/metadata/blink/
// enums.xml) so the E2E suite never includes internal FedCM metrics headers.
constexpr int kRequestIdTokenSuccessHttpResponse = 0;
constexpr int kRequestIdTokenUnhandledRequest = 3;
constexpr int kRequestIdTokenNotSelectAccount = 5;
constexpr int kRequestIdTokenSuccessResolve = 46;
constexpr int kCancelReasonOther = 0;
constexpr int kCancelReasonCloseButton = 1;
constexpr int kCancelReasonMoreDetailsButton = 5;
constexpr int kErrorDialogResultGotItWithMoreDetails = 2;
constexpr int kAmbientImpressionSignInChip = 0;
constexpr int kAmbientImpressionSignUpChip = 1;
constexpr int kAmbientClickSignInChip = 0;
constexpr int kAmbientClickSignUpChip = 1;
constexpr int kButtonAccountChooserAccountRow = 0;
constexpr int kButtonDisclosureContinue = 0;

// Minimal valid 1x1 red PNG so avatar/icon image fetches succeed cleanly.
constexpr uint8_t kOneByOnePng[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D,
    0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
    0x08, 0x02, 0x00, 0x00, 0x00, 0x90, 0x77, 0x53, 0xDE, 0x00, 0x00, 0x00,
    0x0C, 0x49, 0x44, 0x41, 0x54, 0x08, 0xD7, 0x63, 0xF8, 0xCF, 0xC0, 0x00,
    0x00, 0x03, 0x01, 0x01, 0x00, 0x18, 0xDD, 0x8D, 0xB0, 0x00, 0x00, 0x00,
    0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

struct TestAccount {
  std::string id;
  std::string name;
  std::string given_name;
  std::string email;
  bool returning = false;
};

TestAccount MakeAliceAccount(bool returning) {
  return {.id = "acct_1",
          .name = "Alice Example",
          .given_name = "Alice",
          .email = "alice@idp1.example",
          .returning = returning};
}

struct IdpExpectation {
  std::vector<TestAccount> accounts;
  bool accounts_http_unauthorized = false;
  bool supports_add_account = false;
  bool include_idp_links = false;
  std::string token_response = kToken1;
  // When non-empty, id_assertion_endpoint returns {"continue_on": ...} and
  // /continue.html calls IdentityProvider.resolve(continue_on_token).
  std::string continue_on_path;
  std::string continue_on_token;
  // When non-empty, id_assertion_endpoint returns HTTP 400 with
  // {"error": {"code": ..., "url": ...}}.
  std::string token_error_code;
  std::string token_error_url;
  // When true, /login.html sets Set-Login: logged-in and calls
  // IdentityProvider.close() on load, and switches accounts_http_unauthorized
  // to false.
  bool login_page_auto_signs_in = true;
};

std::unique_ptr<net::test_server::BasicHttpResponse> MakeResponse(
    net::HttpStatusCode code,
    std::string_view content_type,
    std::string_view content) {
  auto resp = std::make_unique<net::test_server::BasicHttpResponse>();
  resp->set_code(code);
  resp->set_content_type(content_type);
  resp->set_content(content);
  return resp;
}

void SendTokenResponse(net::test_server::ControllableHttpResponse& resp,
                       std::string_view token) {
  std::vector<std::string> extra_headers;
  if (auto it = resp.http_request()->headers.find("Origin");
      it != resp.http_request()->headers.end()) {
    extra_headers.push_back("Access-Control-Allow-Origin: " + it->second);
    extra_headers.push_back("Access-Control-Allow-Credentials: true");
  }
  base::DictValue body;
  body.Set("token", token);
  resp.Send(net::HTTP_OK, "application/json", base::WriteJson(body).value(),
            /*cookies=*/{}, extra_headers);
  resp.Done();
}

std::string SerializeAccountsJson(const std::string& origin,
                                  const std::vector<TestAccount>& accounts) {
  base::ListValue accounts_json;
  for (const auto& acct : accounts) {
    base::DictValue entry;
    entry.Set("id", acct.id);
    entry.Set("name", acct.name);
    entry.Set("given_name", acct.given_name);
    entry.Set("email", acct.email);
    entry.Set("picture", origin + "/avatar.png");
    base::ListValue approved_clients;
    if (acct.returning) {
      approved_clients.Append("client_id_1");
    }
    entry.Set("approved_clients", std::move(approved_clients));
    accounts_json.Append(std::move(entry));
  }
  base::DictValue body;
  body.Set("accounts", std::move(accounts_json));
  return base::WriteJson(body).value();
}

MATCHER_P(ResolvedWithToken, expected_token, "") {
  if (arg.FindBool("ok") != std::optional<bool>(true)) {
    *result_listener << "promise rejected: " << arg.DebugString();
    return false;
  }
  std::optional<std::string_view> token = arg.FindStr("token");
  if (token != std::string_view(expected_token)) {
    *result_listener << "resolved with token="
                     << (token ? std::string(*token) : "<missing>")
                     << " (full result: " << arg.DebugString() << ")";
    return false;
  }
  return true;
}

MATCHER_P(RejectedWithErrorName, expected_name, "") {
  if (arg.FindBool("ok") != std::optional<bool>(false)) {
    *result_listener << "promise did not reject: " << arg.DebugString();
    return false;
  }
  std::optional<std::string_view> name = arg.FindStr("name");
  if (name != std::string_view(expected_name)) {
    *result_listener << "rejected with name="
                     << (name ? std::string(*name) : "<missing>")
                     << " (full result: " << arg.DebugString() << ")";
    return false;
  }
  return true;
}

// Configurable HTTPS request handler serving the RP and one or more IdPs.
//
// Threading: `HandleRequest()` runs on the `EmbeddedTestServer` IO thread; all
// other public methods are called on the test's main thread. `idps_` and
// `assertion_bodies_` are shared between the two and guarded by `lock_`.
// `port_` is not guarded: `SetPort()` must be called once, after the server
// starts and before `ConfigureIdp()` (so `lock_` orders the write before
// `HandleRequest()` reads `port_`) and before any request is triggered.
class TestServer {
 public:
  TestServer() = default;
  ~TestServer() = default;

  void ConfigureIdp(const std::string& host, IdpExpectation expectation) {
    base::AutoLock lock(lock_);
    idps_[host] = std::move(expectation);
  }

  void SetPort(uint16_t port) { port_ = port; }

  size_t GetAssertionRequestCount(const std::string& host) const {
    base::AutoLock lock(lock_);
    auto it = assertion_bodies_.find(host);
    return it == assertion_bodies_.end() ? 0u : it->second.size();
  }

  std::vector<std::string> GetAssertionBodies(const std::string& host) const {
    base::AutoLock lock(lock_);
    auto it = assertion_bodies_.find(host);
    return it == assertion_bodies_.end() ? std::vector<std::string>{}
                                         : it->second;
  }

  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) {
    std::string host = ExtractHost(request);

    if (request.relative_url == "/rp.html") {
      return MakeResponse(net::HTTP_OK, "text/html",
                          "<!doctype html><html><body>RP</body></html>");
    }

    if (request.relative_url == "/header/signin") {
      auto resp =
          MakeResponse(net::HTTP_OK, "text/html",
                       "<!doctype html><html><body>Signed in</body></html>");
      resp->AddCustomHeader("Set-Login", "logged-in");
      resp->AddCustomHeader("Set-Cookie",
                            "idp_session=1; Path=/; Secure; SameSite=None");
      return resp;
    }

    if (request.relative_url == "/avatar.png" ||
        request.relative_url == "/idp_icon.png") {
      return MakeResponse(
          net::HTTP_OK, "image/png",
          std::string(reinterpret_cast<const char*>(kOneByOnePng),
                      sizeof(kOneByOnePng)));
    }

    if (request.relative_url == "/error_details.html" ||
        request.relative_url == "/privacy.html" ||
        request.relative_url == "/terms.html" ||
        request.relative_url == "/account_management.html") {
      return MakeResponse(net::HTTP_OK, "text/html",
                          "<!doctype html><html><body>Info Page</body></html>");
    }

    IdpExpectation expectation;
    {
      base::AutoLock lock(lock_);
      auto it = idps_.find(host);
      if (it == idps_.end()) {
        return nullptr;
      }
      expectation = it->second;
    }

    const std::string origin =
        base::StringPrintf("https://%s:%u", host.c_str(), port_);

    if (request.relative_url == "/.well-known/web-identity") {
      base::DictValue well_known;
      base::ListValue provider_urls;
      provider_urls.Append("/fedcm.json");
      well_known.Set("provider_urls", std::move(provider_urls));
      well_known.Set("accounts_endpoint", "/accounts.json");
      well_known.Set("login_url", "/login.html");
      if (expectation.include_idp_links) {
        well_known.Set("account_management_url",
                       origin + "/account_management.html");
        well_known.Set("privacy_policy_url", origin + "/privacy.html");
        well_known.Set("terms_of_service_url", origin + "/terms.html");
      }
      return MakeResponse(net::HTTP_OK, "application/json",
                          base::WriteJson(well_known).value());
    }

    if (request.relative_url == "/continue.html") {
      return MakeResponse(
          net::HTTP_OK, "text/html",
          "<!doctype html><html><body><script>" +
              content::JsReplace("IdentityProvider.resolve($1);",
                                 expectation.continue_on_token) +
              "</script></body></html>");
    }

    if (request.relative_url == "/fedcm.json") {
      base::DictValue config;
      config.Set("accounts_endpoint", "/accounts.json");
      config.Set("client_metadata_endpoint", "/client_metadata.json");
      config.Set("id_assertion_endpoint", "/id_assertion.json");
      config.Set("login_url", "/login.html");

      base::DictValue branding;
      branding.Set("background_color", "#1a73e8");
      branding.Set("color", "#ffffff");
      base::ListValue icons;
      base::DictValue icon;
      icon.Set("url", origin + "/idp_icon.png");
      icon.Set("size", 32);
      icons.Append(std::move(icon));
      branding.Set("icons", std::move(icons));
      config.Set("branding", std::move(branding));

      if (expectation.supports_add_account) {
        config.Set("supports_use_other_account", true);
      }

      return MakeResponse(net::HTTP_OK, "application/json",
                          base::WriteJson(config).value());
    }

    if (request.relative_url.starts_with("/client_metadata.json")) {
      base::DictValue meta;
      meta.Set("privacy_policy_url", origin + "/privacy.html");
      meta.Set("terms_of_service_url", origin + "/terms.html");
      return MakeResponse(net::HTTP_OK, "application/json",
                          base::WriteJson(meta).value());
    }

    if (request.relative_url == "/accounts.json") {
      if (expectation.accounts_http_unauthorized) {
        return MakeResponse(net::HTTP_UNAUTHORIZED, "application/json",
                            R"({"error": "not_signed_in"})");
      }

      return MakeResponse(net::HTTP_OK, "application/json",
                          SerializeAccountsJson(origin, expectation.accounts));
    }

    if (request.relative_url == "/id_assertion.json") {
      {
        base::AutoLock lock(lock_);
        assertion_bodies_[host].push_back(request.content);
      }
      auto resp = std::make_unique<net::test_server::BasicHttpResponse>();
      resp->set_content_type("application/json");
      if (auto origin_it = request.headers.find("Origin");
          origin_it != request.headers.end()) {
        resp->AddCustomHeader("Access-Control-Allow-Origin", origin_it->second);
        resp->AddCustomHeader("Access-Control-Allow-Credentials", "true");
      }

      if (!expectation.token_error_code.empty()) {
        resp->set_code(net::HTTP_BAD_REQUEST);
        base::DictValue err;
        err.Set("code", expectation.token_error_code);
        if (!expectation.token_error_url.empty()) {
          err.Set("url", expectation.token_error_url);
        }
        base::DictValue body;
        body.Set("error", std::move(err));
        resp->set_content(base::WriteJson(body).value());
        return resp;
      }

      resp->set_code(net::HTTP_OK);
      base::DictValue body;
      if (!expectation.continue_on_path.empty()) {
        body.Set("continue_on", expectation.continue_on_path);
      } else {
        body.Set("token", expectation.token_response);
      }
      resp->set_content(base::WriteJson(body).value());
      return resp;
    }

    if (request.relative_url == "/login.html") {
      if (expectation.login_page_auto_signs_in) {
        {
          base::AutoLock lock(lock_);
          idps_[host].accounts_http_unauthorized = false;
        }
        auto resp = MakeResponse(net::HTTP_OK, "text/html",
                                 "<!doctype html><html><body><script>"
                                 "IdentityProvider.close();"
                                 "</script></body></html>");
        resp->AddCustomHeader("Set-Login", "logged-in");
        resp->AddCustomHeader("Set-Cookie",
                              "idp_session=1; Path=/; Secure; SameSite=None");
        return resp;
      }
      return MakeResponse(
          net::HTTP_OK, "text/html",
          "<!doctype html><html><body>Manual Login Page</body></html>");
    }

    return nullptr;
  }

 private:
  static std::string ExtractHost(const net::test_server::HttpRequest& request) {
    auto it = request.headers.find("Host");
    if (it == request.headers.end()) {
      return {};
    }
    std::string host = it->second;
    if (size_t colon = host.find(':'); colon != std::string::npos) {
      host.resize(colon);
    }
    return host;
  }

  mutable base::Lock lock_;
  std::map<std::string, IdpExpectation> idps_ GUARDED_BY(lock_);
  std::map<std::string, std::vector<std::string>> assertion_bodies_
      GUARDED_BY(lock_);
  uint16_t port_ = 0;
};

// Recursively collects text from `view` and its descendants (labels, button
// text, and accessible names).
void CollectViewText(const views::View* view, std::u16string& out) {
  if (!view || !view->GetVisible()) {
    return;
  }
  if (const auto* label = views::AsViewClass<views::Label>(view)) {
    out.append(label->GetText());
    out.push_back(u' ');
  } else if (const auto* lb = views::AsViewClass<views::LabelButton>(view)) {
    out.append(lb->GetText());
    out.push_back(u' ');
  }
  if (std::u16string name = view->GetViewAccessibility().GetCachedName();
      !name.empty()) {
    out.append(name);
    out.push_back(u' ');
  }
  for (const views::View* child : view->children()) {
    CollectViewText(child, out);
  }
}

void FindMatchingButtons(views::View* root,
                         base::FunctionRef<bool(views::Button*)> predicate,
                         std::vector<views::Button*>& matches) {
  if (!root || !root->GetVisible()) {
    return;
  }
  if (auto* button = views::AsViewClass<views::Button>(root)) {
    if (predicate(button)) {
      matches.push_back(button);
    }
  }
  for (views::View* child : root->children()) {
    FindMatchingButtons(child, predicate, matches);
  }
}

bool ButtonHasExactText(const views::Button* button,
                        std::u16string_view expected) {
  if (const auto* lb = views::AsViewClass<views::LabelButton>(button)) {
    if (lb->GetText() == expected) {
      return true;
    }
  }
  return button->GetTooltipText() == expected ||
         button->GetViewAccessibility().GetCachedName() == expected;
}

bool ButtonContainsText(const views::Button* button,
                        std::u16string_view needle) {
  std::u16string text;
  CollectViewText(button, text);
  return text.find(needle) != std::u16string::npos;
}

ui::MouseEvent MakeLeftClickEvent() {
  return ui::MouseEvent(ui::EventType::kMouseReleased, gfx::Point(),
                        gfx::Point(), base::TimeTicks::Now(),
                        ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
}

void ClickButton(views::Button* button) {
  ASSERT_NE(button, nullptr);
  views::test::ButtonTestApi(button).NotifyClick(MakeLeftClickEvent());
}

// Returns the "Continue as <given_name>" localized string used on single
// account bubble sheets.
std::u16string ContinueAsText(const std::string& given_name) {
  return l10n_util::GetStringFUTF16(IDS_ACCOUNT_SELECTION_CONTINUE,
                                    base::UTF8ToUTF16(given_name));
}

class FedCmE2EBrowserTest : public InProcessBrowserTest {
 public:
  FedCmE2EBrowserTest() {
    preserve_ports_feature_list_.InitFromCommandLine(
        "FedCmPreservePortsForTesting", "");
    InitFeatures(/*extra_enabled=*/{});
  }
  ~FedCmE2EBrowserTest() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    InProcessBrowserTest::SetUpCommandLine(command_line);
    // Avoid waiting out the 500ms input-activation protection window on every
    // dialog transition.
    command_line->AppendSwitch(
        views::switches::kDisableInputEventActivationProtectionForTesting);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_https_test_server().SetCertHostnames(
        {kRpHost, kIdp1Host, kIdp2Host});
    StartTestServerIfNotStarted();
  }

  void TearDownOnMainThread() override {
    devtools_client_.DetachProtocolClient();
    InProcessBrowserTest::TearDownOnMainThread();
  }

 protected:
  void InitFeatures(std::vector<base::test::FeatureRef> extra_enabled) {
    scoped_feature_list_.Reset();
    std::vector<base::test::FeatureRef> enabled = {features::kFedCm};
    enabled.insert(enabled.end(), extra_enabled.begin(), extra_enabled.end());

    // Disable optional UI-surface flags by default so base passive-bubble tests
    // stay stable if those flags are enabled by default or in a field trial
    // config.
    std::vector<base::test::FeatureRef> disabled;
    for (const base::test::FeatureRef& candidate :
         std::vector<base::test::FeatureRef>{features::kFedCmIdpLinks,
                                             features::kFedCmAmbientUI,
                                             features::kFedCmAmbientBubble}) {
      const bool explicitly_enabled = std::ranges::any_of(
          extra_enabled, [&](const base::test::FeatureRef& feature) {
            return &(*feature) == &(*candidate);
          });
      if (!explicitly_enabled) {
        disabled.push_back(candidate);
      }
    }
    scoped_feature_list_.InitWithFeatures(enabled, disabled);
  }

  virtual void StartTestServerIfNotStarted() {
    if (!embedded_https_test_server().Started()) {
      embedded_https_test_server().RegisterRequestHandler(base::BindRepeating(
          &TestServer::HandleRequest, base::Unretained(&idp_server_)));
      ASSERT_TRUE(embedded_https_test_server().Start());
      idp_server_.SetPort(embedded_https_test_server().port());
    }
  }

  GURL RpUrl(std::string_view path = "/rp.html") {
    return embedded_https_test_server().GetURL(kRpHost, path);
  }

  GURL IdpConfigUrl(const std::string& host = kIdp1Host) {
    return embedded_https_test_server().GetURL(host, "/fedcm.json");
  }

  GURL IdpUrl(const std::string& host, const std::string& path) {
    return embedded_https_test_server().GetURL(host, path);
  }

  content::WebContents* active_web_contents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  // Signs into each of `idp_hosts` via real `Set-Login: logged-in` header +
  // cookie, then navigates back to the RP page.
  void MarkIdpSignedInAndLoadRp(const std::vector<std::string>& idp_hosts = {
                                    kIdp1Host}) {
    for (const std::string& host : idp_hosts) {
      ASSERT_TRUE(ui_test_utils::NavigateToURL(
          browser(),
          embedded_https_test_server().GetURL(host, "/header/signin")));
    }
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), RpUrl()));
  }

  // Starts `navigator.credentials.get({identity: ...})` asynchronously on the
  // active RP page and stores the settling result on `window.__fedcmResult`.
  void StartFedCmRequest(const std::vector<std::string>& idp_hosts,
                         std::string_view mode = "passive",
                         std::string_view mediation = "optional",
                         bool with_user_gesture = false) {
    base::ListValue providers;
    for (const std::string& host : idp_hosts) {
      base::DictValue params;
      params.Set("nonce", "nonce_1");
      base::DictValue provider;
      provider.Set("configURL", IdpConfigUrl(host).spec());
      provider.Set("clientId", "client_id_1");
      provider.Set("params", std::move(params));
      providers.Append(std::move(provider));
    }

    const std::string script = content::JsReplace(
        R"(
        window.__fedcmResult = null;
        window.__fedcmPromise = navigator.credentials.get({
          mediation: $1,
          identity: {
            mode: $2,
            providers: $3,
          }
        }).then(
          cred => {
            window.__fedcmResult = {ok: true, token: cred.token};
          },
          err => {
            window.__fedcmResult = {
              ok: false,
              name: err.name || '',
              error: err.error || '',
              url: err.url || '',
              message: err.message || ''
            };
          }
        );
        true;
        )",
        mediation, mode, std::move(providers));

    const int options = with_user_gesture
                            ? content::EXECUTE_SCRIPT_DEFAULT_OPTIONS
                            : content::EXECUTE_SCRIPT_NO_USER_GESTURE;
    ASSERT_TRUE(content::ExecJs(active_web_contents(), script, options));
  }

  // Waits for the pending `navigator.credentials.get()` promise to settle and
  // returns `{ok, token}` or `{ok, name, error, url, message}`.
  base::DictValue AwaitFedCmResult() {
    content::EvalJsResult res = content::EvalJs(
        active_web_contents(),
        "window.__fedcmPromise.then(() => window.__fedcmResult);");
    EXPECT_TRUE(res.is_ok()) << res.ExtractError();
    return std::move(res).TakeValue().TakeDict();
  }

  void ClickButtonWithExactTextIfEnabled(std::u16string_view expected_text) {
    if (views::Button* button = FindChildButtonWithExactText(expected_text)) {
      ClickButton(button);
    }
  }

  // Returns all visible child/owned widgets of the current browser window.
  std::vector<views::Widget*> GetVisibleChildWidgets() {
    views::Widget* browser_widget =
        BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
    views::Widget::Widgets owned =
        views::Widget::GetAllOwnedWidgets(browser_widget->GetNativeView());
    std::vector<views::Widget*> visible;
    for (views::Widget* widget : owned) {
      if (widget && widget != browser_widget && widget->IsVisible() &&
          !widget->IsClosed() && widget->GetRootView()) {
        visible.push_back(widget);
      }
    }
    return visible;
  }

  views::Button* FindChildButton(
      base::FunctionRef<bool(views::Button*)> predicate) {
    for (views::Widget* widget : GetVisibleChildWidgets()) {
      std::vector<views::Button*> matches;
      FindMatchingButtons(widget->GetRootView(), predicate, matches);
      if (!matches.empty()) {
        return matches.front();
      }
    }
    return nullptr;
  }

  // Finds a visible, enabled button in any owned child widget whose
  // label/tooltip/a11y name exactly matches `expected_text`.
  views::Button* FindChildButtonWithExactText(
      std::u16string_view expected_text) {
    return FindChildButton([expected_text](views::Button* button) {
      return button->GetEnabled() && ButtonHasExactText(button, expected_text);
    });
  }

  // Finds a visible, enabled account row button
  // (`kFedCmAccountChooserDialogAccountElementId`) containing `text_substring`.
  views::Button* FindAccountRowButton(std::u16string_view text_substring) {
    return FindChildButton([text_substring](views::Button* button) {
      return button->GetEnabled() &&
             button->GetProperty(views::kElementIdentifierKey) ==
                 kFedCmAccountChooserDialogAccountElementId &&
             ButtonContainsText(button, text_substring);
    });
  }

  // Finds any visible child widget whose contents contain `text_substring`.
  views::Widget* FindChildWidgetContainingText(
      std::u16string_view text_substring) {
    for (views::Widget* widget : GetVisibleChildWidgets()) {
      std::u16string text;
      CollectViewText(widget->GetRootView(), text);
      if (text.find(text_substring) != std::u16string::npos) {
        return widget;
      }
    }
    return nullptr;
  }

  std::string DumpVisibleChildWidgets() {
    std::string out = "Visible child widgets:\n";
    for (views::Widget* widget : GetVisibleChildWidgets()) {
      std::u16string text;
      CollectViewText(widget->GetRootView(), text);
      out += "  - widget[" + widget->GetName() +
             "] text: " + base::UTF16ToUTF8(text) + "\n";
      std::vector<views::Button*> buttons;
      FindMatchingButtons(
          widget->GetRootView(), [](views::Button*) { return true; }, buttons);
      for (views::Button* btn : buttons) {
        std::u16string btn_text;
        CollectViewText(btn, btn_text);
        out += "      button(enabled=" +
               std::string(btn->GetEnabled() ? "1" : "0") + ", id=" +
               std::string(btn->GetProperty(views::kElementIdentifierKey) ==
                                   kFedCmAccountChooserDialogAccountElementId
                               ? "account_row"
                               : "other") +
               "): " + base::UTF16ToUTF8(btn_text) + "\n";
      }
    }
    return out;
  }

  views::Button* WaitForButton(base::FunctionRef<views::Button*()> finder,
                               std::string_view description) {
    views::Button* found = nullptr;
    EXPECT_TRUE(base::test::RunUntil([&]() {
      found = finder();
      return found != nullptr;
    })) << "Timed out waiting for "
        << description << "\n"
        << DumpVisibleChildWidgets();
    return found;
  }

  views::Button* WaitForButtonWithExactText(std::u16string_view expected_text) {
    return WaitForButton(
        [&]() { return FindChildButtonWithExactText(expected_text); },
        "button: " + base::UTF16ToUTF8(expected_text));
  }

  views::Button* WaitForAccountRowButton(std::u16string_view text_substring) {
    return WaitForButton(
        [&]() { return FindAccountRowButton(text_substring); },
        "account row containing: " + base::UTF16ToUTF8(text_substring));
  }

  // Waits for the button and clicks it. Returns false if it never appears.
  [[nodiscard]] bool WaitAndClickButtonWithExactText(
      std::u16string_view expected_text) {
    views::Button* button = WaitForButtonWithExactText(expected_text);
    if (!button) {
      return false;
    }
    ClickButton(button);
    return true;
  }

  // Waits for the account row and clicks it. Returns false if it never
  // appears.
  [[nodiscard]] bool WaitAndClickAccountRow(
      std::u16string_view text_substring) {
    views::Button* row = WaitForAccountRowButton(text_substring);
    if (!row) {
      return false;
    }
    ClickButton(row);
    return true;
  }

  void AttachDevTools() {
    devtools_client_.AttachToWebContents(active_web_contents());
  }

  base::test::ScopedFeatureList preserve_ports_feature_list_;
  base::test::ScopedFeatureList scoped_feature_list_;
  TestServer idp_server_;
  content::TestDevToolsProtocolClient devtools_client_;
};

// ============================================================================
// Group 1: Core Passive (Bubble) & Active (Modal) Flows
// ============================================================================

IN_PROC_BROWSER_TEST_F(FedCmE2EBrowserTest,
                       PassiveBubbleSingleNewAccountResolvesToken) {
  TestAccount alice = MakeAliceAccount(/*returning=*/false);
  alice.id = "acct_new_1";
  idp_server_.ConfigureIdp(kIdp1Host, {.accounts = {alice}});
  MarkIdpSignedInAndLoadRp();

  base::HistogramTester histograms;
  StartFedCmRequest({kIdp1Host}, /*mode=*/"passive", /*mediation=*/"optional",
                    /*with_user_gesture=*/false);

  views::Button* continue_btn =
      WaitForButtonWithExactText(ContinueAsText("Alice"));
  ASSERT_TRUE(continue_btn);
  // Passive bubble must stay inside the RP WebContents bounds (regression guard
  // for LTR bubble positioning) and keep page input enabled.
  views::Widget* bubble_widget = continue_btn->GetWidget();
  ASSERT_TRUE(bubble_widget);
  EXPECT_TRUE(active_web_contents()->GetViewBounds().Contains(
      bubble_widget->GetWindowBoundsInScreen()));
  EXPECT_FALSE(active_web_contents()->ShouldIgnoreInputEventsForTesting());

  ClickButton(continue_btn);

  EXPECT_THAT(AwaitFedCmResult(), ResolvedWithToken(kToken1));
  ASSERT_EQ(idp_server_.GetAssertionRequestCount(kIdp1Host), 1u);
  const std::string post_body = idp_server_.GetAssertionBodies(kIdp1Host)[0];
  EXPECT_THAT(post_body, testing::HasSubstr("account_id=acct_new_1"));
  EXPECT_THAT(post_body, testing::HasSubstr("disclosure_text_shown=true"));
  histograms.ExpectUniqueSample("Blink.FedCm.Status.RequestIdToken",
                                kRequestIdTokenSuccessHttpResponse, 1);
  histograms.ExpectUniqueSample("Blink.FedCm.AccountsDialogShown", true, 1);
}

IN_PROC_BROWSER_TEST_F(FedCmE2EBrowserTest,
                       PassiveBubbleMultiAccountBackAndCloseDismissesRequest) {
  idp_server_.ConfigureIdp(kIdp1Host, {.accounts = {
                                           {.id = "acct_ret",
                                            .name = "Ana Returning",
                                            .given_name = "Ana",
                                            .email = "ana@idp1.example",
                                            .returning = true},
                                           {.id = "acct_new",
                                            .name = "Bob New",
                                            .given_name = "Bob",
                                            .email = "bob@idp1.example",
                                            .returning = false},
                                       }});
  MarkIdpSignedInAndLoadRp();

  base::HistogramTester histograms;
  StartFedCmRequest({kIdp1Host}, /*mode=*/"passive", /*mediation=*/"required",
                    /*with_user_gesture=*/false);

  // Select the new account -> confirmation sheet -> Back -> Close.
  ASSERT_TRUE(WaitAndClickAccountRow(u"bob@idp1.example"));

  ASSERT_TRUE(WaitForButtonWithExactText(ContinueAsText("Bob")));

  ASSERT_TRUE(WaitAndClickButtonWithExactText(
      l10n_util::GetStringUTF16(IDS_ACCNAME_BACK)));

  ASSERT_TRUE(WaitForAccountRowButton(u"ana@idp1.example"));

  ASSERT_TRUE(WaitAndClickButtonWithExactText(
      l10n_util::GetStringUTF16(IDS_APP_CLOSE)));

  EXPECT_THAT(AwaitFedCmResult(), RejectedWithErrorName("NetworkError"));
  EXPECT_EQ(idp_server_.GetAssertionRequestCount(kIdp1Host), 0u);
  histograms.ExpectUniqueSample("Blink.FedCm.CancelReason",
                                kCancelReasonCloseButton, 1);
}

// Controllable HTTP responses must be registered before EmbeddedTestServer
// starts, so tests that deterministically pause endpoints use this subclass.
class FedCmControllableE2EBrowserTest : public FedCmE2EBrowserTest {
 protected:
  void StartTestServerIfNotStarted() override {
    // Subclass test bodies register ControllableHttpResponse before starting.
  }

  void StartServer() {
    embedded_https_test_server().RegisterRequestHandler(base::BindRepeating(
        &TestServer::HandleRequest, base::Unretained(&idp_server_)));
    ASSERT_TRUE(embedded_https_test_server().Start());
    idp_server_.SetPort(embedded_https_test_server().port());
  }

  void SendAccountsResponse(net::test_server::ControllableHttpResponse& resp,
                            const std::string& host,
                            const std::vector<TestAccount>& accounts) {
    const std::string origin =
        embedded_https_test_server().GetOrigin(host).Serialize();
    resp.Send(net::HTTP_OK, "application/json",
              SerializeAccountsJson(origin, accounts));
    resp.Done();
  }
};

IN_PROC_BROWSER_TEST_F(FedCmControllableE2EBrowserTest,
                       ActiveModalVerifyingPreventsDuplicateTokenFetch) {
  auto paused_accounts =
      std::make_unique<net::test_server::ControllableHttpResponse>(
          &embedded_https_test_server(), "/accounts.json");
  auto paused_assertion =
      std::make_unique<net::test_server::ControllableHttpResponse>(
          &embedded_https_test_server(), "/id_assertion.json");
  StartServer();

  idp_server_.ConfigureIdp(kIdp1Host, {});
  MarkIdpSignedInAndLoadRp();

  base::HistogramTester histograms;
  StartFedCmRequest({kIdp1Host}, /*mode=*/"active", /*mediation=*/"required",
                    /*with_user_gesture=*/true);

  // While accounts are in flight, active mode must show the Loading modal and
  // disable page input.
  paused_accounts->WaitForRequest();
  ASSERT_TRUE(
      WaitForButtonWithExactText(l10n_util::GetStringUTF16(IDS_CANCEL)));
  EXPECT_TRUE(active_web_contents()->ShouldIgnoreInputEventsForTesting());

  SendAccountsResponse(*paused_accounts, kIdp1Host,
                       {
                           {.id = "acct_ret",
                            .name = "Ana Returning",
                            .given_name = "Ana",
                            .email = "ana@idp1.example",
                            .returning = true},
                           {.id = "acct_new",
                            .name = "Bob New",
                            .given_name = "Bob",
                            .email = "bob@idp1.example",
                            .returning = false},
                       });

  // Select the new account in the modal chooser -> disclosure sheet ->
  // Continue.
  ASSERT_TRUE(WaitAndClickAccountRow(u"bob@idp1.example"));

  ASSERT_TRUE(WaitAndClickButtonWithExactText(
      l10n_util::GetStringUTF16(IDS_SIGNIN_CONTINUE)));

  // Pause at Verifying: Back must be disabled and clicking Continue a second
  // time must NOT invoke `RequestHandler::OnAccountSelected()` again.
  // `Blink.FedCm.IsSignInUser` is recorded synchronously inside
  // `OnAccountSelected()`, so asserting its count stays at 1 immediately after
  // the second click verifies no duplicate token request was initiated.
  paused_assertion->WaitForRequest();
  EXPECT_THAT(paused_assertion->http_request()->content,
              testing::HasSubstr("account_id=acct_new"));
  EXPECT_EQ(FindChildButtonWithExactText(
                l10n_util::GetStringUTF16(IDS_ACCOUNT_SELECTION_BACK)),
            nullptr);
  ClickButtonWithExactTextIfEnabled(
      l10n_util::GetStringUTF16(IDS_SIGNIN_CONTINUE));
  histograms.ExpectUniqueSample("Blink.FedCm.IsSignInUser", false, 1);

  SendTokenResponse(*paused_assertion, kToken1);

  EXPECT_THAT(AwaitFedCmResult(), ResolvedWithToken(kToken1));
  // Only the single paused_assertion POST may have occurred (zero fallthrough
  // requests to idp_server_).
  EXPECT_EQ(idp_server_.GetAssertionRequestCount(kIdp1Host), 0u);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !active_web_contents()->ShouldIgnoreInputEventsForTesting();
  }));
  histograms.ExpectUniqueSample("Blink.FedCm.Status.RequestIdToken",
                                kRequestIdTokenSuccessHttpResponse, 1);
  histograms.ExpectUniqueSample("Blink.FedCm.Button.AccountChooserResult",
                                kButtonAccountChooserAccountRow, 1);
  histograms.ExpectUniqueSample("Blink.FedCm.Button.DisclosureDialogResult",
                                kButtonDisclosureContinue, 1);
}

IN_PROC_BROWSER_TEST_F(FedCmControllableE2EBrowserTest,
                       AutoReauthnReturningAccountResolvesWithoutUserClick) {
  auto first_assertion =
      std::make_unique<net::test_server::ControllableHttpResponse>(
          &embedded_https_test_server(), "/id_assertion.json");
  auto auto_reauthn_assertion =
      std::make_unique<net::test_server::ControllableHttpResponse>(
          &embedded_https_test_server(), "/id_assertion.json");
  StartServer();

  idp_server_.ConfigureIdp(
      kIdp1Host, {.accounts = {MakeAliceAccount(/*returning=*/true)}});
  MarkIdpSignedInAndLoadRp();

  // Given a prior sign-in (mediation: required) that grants real sharing
  // permission in Chrome's FederatedIdentityPermissionContext.
  StartFedCmRequest({kIdp1Host}, /*mode=*/"passive", /*mediation=*/"required",
                    /*with_user_gesture=*/false);
  ASSERT_TRUE(WaitAndClickButtonWithExactText(ContinueAsText("Alice")));
  first_assertion->WaitForRequest();
  SendTokenResponse(*first_assertion, kToken1);
  ASSERT_THAT(AwaitFedCmResult(), ResolvedWithToken(kToken1));

  // When a second request runs with mediation: optional.
  base::HistogramTester histograms;
  StartFedCmRequest({kIdp1Host}, /*mode=*/"passive", /*mediation=*/"optional",
                    /*with_user_gesture=*/false);

  // Then it auto-selects without user input, shows the auto-reauthn verifying
  // bubble while the token fetch is in flight, and sends is_auto_selected=true.
  auto_reauthn_assertion->WaitForRequest();
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return FindChildWidgetContainingText(l10n_util::GetStringUTF16(
               IDS_VERIFY_SHEET_TITLE_AUTO_REAUTHN)) != nullptr;
  }));
  EXPECT_THAT(auto_reauthn_assertion->http_request()->content,
              testing::HasSubstr("is_auto_selected=true"));

  SendTokenResponse(*auto_reauthn_assertion, kToken1);

  EXPECT_THAT(AwaitFedCmResult(), ResolvedWithToken(kToken1));
  EXPECT_EQ(idp_server_.GetAssertionRequestCount(kIdp1Host), 0u);
  histograms.ExpectUniqueSample("Blink.FedCm.AccountsDialogShown", true, 1);
}

// ============================================================================
// Group 2: Error Dialog, Login Status Mismatch, Use Other Account, continue_on
// ============================================================================

IN_PROC_BROWSER_TEST_F(FedCmE2EBrowserTest,
                       ErrorDialogMoreDetailsOpensUrlAndRejects) {
  const GURL error_url = IdpUrl(kIdp1Host, "/error_details.html");
  idp_server_.ConfigureIdp(kIdp1Host,
                           {.accounts = {MakeAliceAccount(/*returning=*/true)},
                            .token_error_code = "invalid_request",
                            .token_error_url = error_url.spec()});
  MarkIdpSignedInAndLoadRp();

  base::HistogramTester histograms;
  StartFedCmRequest({kIdp1Host}, /*mode=*/"passive", /*mediation=*/"required",
                    /*with_user_gesture=*/false);

  ASSERT_TRUE(WaitAndClickButtonWithExactText(ContinueAsText("Alice")));

  views::Button* more_details_btn = WaitForButtonWithExactText(
      l10n_util::GetStringUTF16(IDS_SIGNIN_ERROR_DIALOG_MORE_DETAILS_BUTTON));
  ASSERT_TRUE(more_details_btn);

  content::WebContentsAddedObserver new_tab_observer;
  content::TestNavigationObserver nav_observer(error_url);
  nav_observer.StartWatchingNewWebContents();

  ClickButton(more_details_btn);

  content::WebContents* details_tab = new_tab_observer.GetWebContents();
  ASSERT_TRUE(details_tab);
  nav_observer.Wait();
  EXPECT_EQ(details_tab->GetLastCommittedURL(), error_url);

  // Switch back to RP tab to await the promise rejection.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  base::DictValue result = AwaitFedCmResult();
  EXPECT_THAT(result, RejectedWithErrorName("IdentityCredentialError"));
  EXPECT_EQ(result.FindStr("error"), "invalid_request");
  EXPECT_EQ(result.FindStr("url"), error_url.spec());

  // Note: On Desktop, clicking "More details" invokes `ShowModalDialog` for
  // `kErrorUrlPopup` before `OnDismiss(kMoreDetailsButton)`, which routes the
  // dismissal through `OnDialogDismissed` (`Blink.FedCm.CancelReason`) rather
  // than `OnDismissErrorDialog` (`Blink.FedCm.Error.ErrorDialogResult`).
  histograms.ExpectUniqueSample("Blink.FedCm.CancelReason",
                                kCancelReasonMoreDetailsButton, 1);
}

IN_PROC_BROWSER_TEST_F(FedCmE2EBrowserTest, ErrorDialogGotItRejectsWithError) {
  const GURL error_url = IdpUrl(kIdp1Host, "/error_details.html");
  idp_server_.ConfigureIdp(kIdp1Host,
                           {.accounts = {MakeAliceAccount(/*returning=*/true)},
                            .token_error_code = "temporarily_unavailable",
                            .token_error_url = error_url.spec()});
  MarkIdpSignedInAndLoadRp();

  base::HistogramTester histograms;
  StartFedCmRequest({kIdp1Host}, /*mode=*/"passive", /*mediation=*/"required",
                    /*with_user_gesture=*/false);

  ASSERT_TRUE(WaitAndClickButtonWithExactText(ContinueAsText("Alice")));

  ASSERT_TRUE(WaitAndClickButtonWithExactText(
      l10n_util::GetStringUTF16(IDS_SIGNIN_ERROR_DIALOG_GOT_IT_BUTTON)));

  base::DictValue result = AwaitFedCmResult();
  EXPECT_THAT(result, RejectedWithErrorName("IdentityCredentialError"));
  EXPECT_EQ(result.FindStr("error"), "temporarily_unavailable");
  histograms.ExpectUniqueSample("Blink.FedCm.Error.ErrorDialogResult",
                                kErrorDialogResultGotItWithMoreDetails, 1);
}

IN_PROC_BROWSER_TEST_F(FedCmE2EBrowserTest,
                       LoginStatusMismatchPopupReFetchesAccountsAndResolves) {
  // Browser thinks IdP is signed in, but accounts_endpoint initially returns
  // 401 -> mismatch dialog -> Continue opens /login.html popup which sets
  // Set-Login: logged-in and calls IdentityProvider.close() -> accounts
  // re-fetched and shown after popup closes.
  idp_server_.ConfigureIdp(kIdp1Host,
                           {.accounts = {{.id = "acct_after_login",
                                          .name = "Clara LoggedIn",
                                          .given_name = "Clara",
                                          .email = "clara@idp1.example",
                                          .returning = false}},
                            .accounts_http_unauthorized = true,
                            .login_page_auto_signs_in = true});
  MarkIdpSignedInAndLoadRp();

  StartFedCmRequest({kIdp1Host}, /*mode=*/"passive", /*mediation=*/"optional",
                    /*with_user_gesture=*/false);

  // The mismatch dialog's "Continue" opens the login popup.
  ASSERT_TRUE(WaitAndClickButtonWithExactText(
      l10n_util::GetStringUTF16(IDS_SIGNIN_CONTINUE)));

  ASSERT_TRUE(WaitAndClickButtonWithExactText(ContinueAsText("Clara")));

  EXPECT_THAT(AwaitFedCmResult(), ResolvedWithToken(kToken1));
  ASSERT_EQ(idp_server_.GetAssertionRequestCount(kIdp1Host), 1u);
  EXPECT_THAT(idp_server_.GetAssertionBodies(kIdp1Host)[0],
              testing::HasSubstr("account_id=acct_after_login"));
}

IN_PROC_BROWSER_TEST_F(FedCmE2EBrowserTest,
                       ActiveModalUseOtherAccountCloseRestoresChooser) {
  idp_server_.ConfigureIdp(kIdp1Host,
                           {.accounts = {MakeAliceAccount(/*returning=*/true)},
                            .supports_add_account = true,
                            .login_page_auto_signs_in = false});
  MarkIdpSignedInAndLoadRp();

  StartFedCmRequest({kIdp1Host}, /*mode=*/"active", /*mediation=*/"required",
                    /*with_user_gesture=*/true);

  views::Button* use_other_btn = WaitForButtonWithExactText(
      l10n_util::GetStringUTF16(IDS_ACCOUNT_SELECTION_USE_OTHER_ACCOUNT));
  ASSERT_TRUE(use_other_btn);

  content::WebContentsAddedObserver popup_observer;
  ClickButton(use_other_btn);
  content::WebContents* popup_contents = popup_observer.GetWebContents();
  ASSERT_TRUE(popup_contents);
  EXPECT_TRUE(content::WaitForLoadStop(popup_contents));

  // User closes the login popup without signing in -> account chooser returns.
  content::WebContentsDestroyedWatcher popup_destroyed(popup_contents);
  popup_contents->Close();
  popup_destroyed.Wait();

  ASSERT_TRUE(WaitAndClickAccountRow(u"alice@idp1.example"));

  EXPECT_THAT(AwaitFedCmResult(), ResolvedWithToken(kToken1));
}

IN_PROC_BROWSER_TEST_F(FedCmE2EBrowserTest, ContinueOnPopupResolvesToken) {
  idp_server_.ConfigureIdp(
      kIdp1Host, {.accounts = {MakeAliceAccount(/*returning=*/true)},
                  .continue_on_path = "/continue.html",
                  .continue_on_token = "e2e-resolved-token-from-continue-on"});
  MarkIdpSignedInAndLoadRp();

  base::HistogramTester histograms;
  StartFedCmRequest({kIdp1Host}, /*mode=*/"passive", /*mediation=*/"required",
                    /*with_user_gesture=*/false);

  ASSERT_TRUE(WaitAndClickButtonWithExactText(ContinueAsText("Alice")));

  EXPECT_THAT(AwaitFedCmResult(),
              ResolvedWithToken("e2e-resolved-token-from-continue-on"));
  histograms.ExpectUniqueSample("Blink.FedCm.Status.RequestIdToken",
                                kRequestIdTokenSuccessResolve, 1);
}

// ============================================================================
// Group 3: Multi-IdP & Surface Switching (Chip, AmbientBubble, IdpLinks)
// ============================================================================

IN_PROC_BROWSER_TEST_F(FedCmE2EBrowserTest,
                       MultiIdpWithMismatchRendersBothAndResolvesAccount) {
  idp_server_.ConfigureIdp(
      kIdp1Host, {.accounts = {MakeAliceAccount(/*returning=*/true)}});
  idp_server_.ConfigureIdp(kIdp2Host, {.accounts_http_unauthorized = true});
  MarkIdpSignedInAndLoadRp({kIdp1Host, kIdp2Host});

  // Enable DevTools FedCm domain to ensure multi-IdP mismatch notification does
  // not crash or trigger UAF.
  AttachDevTools();
  devtools_client_.SendCommandSync("FedCm.enable");

  StartFedCmRequest({kIdp1Host, kIdp2Host}, /*mode=*/"passive",
                    /*mediation=*/"required", /*with_user_gesture=*/false);

  views::Button* alice_row = WaitForAccountRowButton(u"alice@idp1.example");
  ASSERT_TRUE(alice_row);
  // Confirm the second IdP's mismatch login row is also rendered in the bubble.
  EXPECT_NE(FindChildWidgetContainingText(u"idp2.example"), nullptr);
  ClickButton(alice_row);

  EXPECT_THAT(AwaitFedCmResult(), ResolvedWithToken(kToken1));
  EXPECT_EQ(idp_server_.GetAssertionRequestCount(kIdp1Host), 1u);
}

class FedCmAmbientChipE2EBrowserTest : public FedCmE2EBrowserTest {
 public:
  FedCmAmbientChipE2EBrowserTest() {
    InitFeatures({features::kFedCmAmbientUI});
  }
};

IN_PROC_BROWSER_TEST_F(FedCmAmbientChipE2EBrowserTest,
                       SignInChipResolvesDirectly) {
  auto* controller = page_actions::PageActionController::From(
      browser()->GetActiveTabInterface());
  page_actions::PageActionObserver observer(kActionFederation);
  observer.RegisterAsPageActionObserver(*controller);

  idp_server_.ConfigureIdp(
      kIdp1Host, {.accounts = {MakeAliceAccount(/*returning=*/true)}});
  MarkIdpSignedInAndLoadRp();

  base::HistogramTester histograms;
  StartFedCmRequest({kIdp1Host}, /*mode=*/"passive", /*mediation=*/"required",
                    /*with_user_gesture=*/false);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return observer.GetCurrentPageActionState().chip_showing; }));
  EXPECT_EQ(FindChildWidgetContainingText(u"alice@idp1.example"), nullptr);

  page_actions::PageActionTestAccessor(browser(), kActionFederation).Click();

  EXPECT_THAT(AwaitFedCmResult(), ResolvedWithToken(kToken1));
  histograms.ExpectBucketCount("Blink.FedCm.Ambient.Impression",
                               kAmbientImpressionSignInChip, 1);
  histograms.ExpectBucketCount("Blink.FedCm.Ambient.ClickSource",
                               kAmbientClickSignInChip, 1);
  histograms.ExpectUniqueSample("Blink.FedCm.Status.RequestIdToken",
                                kRequestIdTokenSuccessHttpResponse, 1);
}

IN_PROC_BROWSER_TEST_F(FedCmAmbientChipE2EBrowserTest,
                       SignUpChipOpensModalAndResolves) {
  auto* controller = page_actions::PageActionController::From(
      browser()->GetActiveTabInterface());
  page_actions::PageActionObserver observer(kActionFederation);
  observer.RegisterAsPageActionObserver(*controller);

  idp_server_.ConfigureIdp(
      kIdp1Host, {.accounts = {MakeAliceAccount(/*returning=*/false)}});
  MarkIdpSignedInAndLoadRp();

  base::HistogramTester histograms;
  StartFedCmRequest({kIdp1Host}, /*mode=*/"passive", /*mediation=*/"required",
                    /*with_user_gesture=*/false);

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return observer.GetCurrentPageActionState().chip_showing; }));

  page_actions::PageActionTestAccessor(browser(), kActionFederation).Click();

  views::Button* alice_row = WaitForAccountRowButton(u"alice@idp1.example");
  ASSERT_TRUE(alice_row);
  EXPECT_TRUE(active_web_contents()->ShouldIgnoreInputEventsForTesting());
  ClickButton(alice_row);

  ASSERT_TRUE(WaitAndClickButtonWithExactText(
      l10n_util::GetStringUTF16(IDS_SIGNIN_CONTINUE)));

  EXPECT_THAT(AwaitFedCmResult(), ResolvedWithToken(kToken1));
  histograms.ExpectBucketCount("Blink.FedCm.Ambient.Impression",
                               kAmbientImpressionSignUpChip, 1);
  histograms.ExpectBucketCount("Blink.FedCm.Ambient.ClickSource",
                               kAmbientClickSignUpChip, 1);
  histograms.ExpectUniqueSample("Blink.FedCm.Status.RequestIdToken",
                                kRequestIdTokenSuccessHttpResponse, 1);
}

class FedCmAmbientBubbleE2EBrowserTest : public FedCmE2EBrowserTest {
 public:
  FedCmAmbientBubbleE2EBrowserTest() {
    InitFeatures({features::kFedCmAmbientBubble});
  }
};

IN_PROC_BROWSER_TEST_F(FedCmAmbientBubbleE2EBrowserTest,
                       AcceptNewAccountTransitionsToModal) {
  idp_server_.ConfigureIdp(
      kIdp1Host, {.accounts = {MakeAliceAccount(/*returning=*/false)}});
  MarkIdpSignedInAndLoadRp();
  permissions::PermissionRequestManager::FromWebContents(active_web_contents())
      ->set_auto_response_for_test(
          permissions::PermissionRequestManager::ACCEPT_ONCE);

  StartFedCmRequest({kIdp1Host}, /*mode=*/"passive", /*mediation=*/"required",
                    /*with_user_gesture=*/false);

  views::Button* continue_btn = WaitForButtonWithExactText(
      l10n_util::GetStringUTF16(IDS_SIGNIN_CONTINUE));
  ASSERT_TRUE(continue_btn);
  EXPECT_TRUE(active_web_contents()->ShouldIgnoreInputEventsForTesting());
  ClickButton(continue_btn);

  EXPECT_THAT(AwaitFedCmResult(), ResolvedWithToken(kToken1));
}

IN_PROC_BROWSER_TEST_F(FedCmAmbientBubbleE2EBrowserTest,
                       MultiIdpMismatchFallsBackToBubble) {
  // Multi-IdP with a login-status mismatch is unsupported by the ambient
  // bubble and must fall back cleanly to the regular FedCM bubble without
  // nested re-entrancy crashes.
  idp_server_.ConfigureIdp(
      kIdp1Host, {.accounts = {MakeAliceAccount(/*returning=*/true)}});
  idp_server_.ConfigureIdp(kIdp2Host, {.accounts_http_unauthorized = true});
  MarkIdpSignedInAndLoadRp({kIdp1Host, kIdp2Host});

  StartFedCmRequest({kIdp1Host, kIdp2Host}, /*mode=*/"passive",
                    /*mediation=*/"required", /*with_user_gesture=*/false);

  views::Button* alice_row = WaitForAccountRowButton(u"alice@idp1.example");
  ASSERT_TRUE(alice_row);
  EXPECT_FALSE(active_web_contents()->ShouldIgnoreInputEventsForTesting());
  ClickButton(alice_row);

  EXPECT_THAT(AwaitFedCmResult(), ResolvedWithToken(kToken1));
}

class FedCmIdpLinksE2EBrowserTest : public FedCmE2EBrowserTest {
 public:
  FedCmIdpLinksE2EBrowserTest() { InitFeatures({features::kFedCmIdpLinks}); }
};

IN_PROC_BROWSER_TEST_F(FedCmIdpLinksE2EBrowserTest,
                       PassiveSingleNewAccountSwitchesBubbleToModalDisclosure) {
  idp_server_.ConfigureIdp(kIdp1Host,
                           {.accounts = {MakeAliceAccount(/*returning=*/false)},
                            .include_idp_links = true});
  MarkIdpSignedInAndLoadRp();

  base::HistogramTester histograms;
  StartFedCmRequest({kIdp1Host}, /*mode=*/"passive", /*mediation=*/"required",
                    /*with_user_gesture=*/false);

  // Passive bubble shows "Continue as Alice" (page input enabled).
  views::Button* bubble_continue =
      WaitForButtonWithExactText(ContinueAsText("Alice"));
  ASSERT_TRUE(bubble_continue);
  EXPECT_FALSE(active_web_contents()->ShouldIgnoreInputEventsForTesting());
  ClickButton(bubble_continue);

  // Transitions directly to the modal disclosure sheet (page input disabled)
  // showing the IdP's well-known links, "Continue", no extra intermediate
  // sheet, and 0 token POSTs before confirmation.
  views::Button* modal_continue = WaitForButtonWithExactText(
      l10n_util::GetStringUTF16(IDS_SIGNIN_CONTINUE));
  ASSERT_TRUE(modal_continue);
  EXPECT_TRUE(active_web_contents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_NE(FindChildWidgetContainingText(u"idp1.example account"), nullptr);
  EXPECT_EQ(idp_server_.GetAssertionRequestCount(kIdp1Host), 0u);
  histograms.ExpectUniqueSample("Blink.FedCm.SignUp.IdpAccountManagementShown",
                                true, 1);
  histograms.ExpectUniqueSample("Blink.FedCm.SignUp.IdpPrivacyPolicyShown",
                                true, 1);
  histograms.ExpectUniqueSample("Blink.FedCm.SignUp.IdpTermsOfServiceShown",
                                true, 1);

  ClickButton(modal_continue);

  EXPECT_THAT(AwaitFedCmResult(), ResolvedWithToken(kToken1));
  EXPECT_EQ(idp_server_.GetAssertionRequestCount(kIdp1Host), 1u);
}

// ============================================================================
// Group 4: Teardown, DevTools (Passive & Conditional), and Actor Suppression
// ============================================================================

IN_PROC_BROWSER_TEST_F(FedCmE2EBrowserTest,
                       SameSiteNavigationCancelsInFlightRequest) {
  idp_server_.ConfigureIdp(
      kIdp1Host, {.accounts = {MakeAliceAccount(/*returning=*/false)}});
  MarkIdpSignedInAndLoadRp();

  base::HistogramTester histograms;
  StartFedCmRequest({kIdp1Host}, /*mode=*/"passive", /*mediation=*/"optional",
                    /*with_user_gesture=*/false);
  ASSERT_TRUE(WaitForButtonWithExactText(ContinueAsText("Alice")));

  // Navigate same-site so that `TabDialogManager`'s cross-site close is not
  // what dismisses the dialog.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), RpUrl("/privacy.html")));

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return FindChildButtonWithExactText(ContinueAsText("Alice")) == nullptr;
  }));
  EXPECT_EQ(idp_server_.GetAssertionRequestCount(kIdp1Host), 0u);
  // With the back/forward cache, the old document outlives the commit, so
  // `PrimaryPageChanged()` dismisses the dialog. Without it (e.g. in the
  // `bf_cache_browser_tests` suite), the commit can destroy the old document,
  // and the request with it, before the dialog is dismissed. The request then
  // ends as unhandled and no cancel reason is recorded.
  const bool dialog_dismissed =
      content::BackForwardCache::IsBackForwardCacheFeatureEnabled() ||
      histograms.GetBucketCount("Blink.FedCm.Status.RequestIdToken",
                                kRequestIdTokenNotSelectAccount) == 1;
  if (dialog_dismissed) {
    histograms.ExpectUniqueSample("Blink.FedCm.CancelReason",
                                  kCancelReasonOther, 1);
    histograms.ExpectUniqueSample("Blink.FedCm.Status.RequestIdToken",
                                  kRequestIdTokenNotSelectAccount, 1);
  } else {
    histograms.ExpectTotalCount("Blink.FedCm.CancelReason", 0);
    histograms.ExpectUniqueSample("Blink.FedCm.Status.RequestIdToken",
                                  kRequestIdTokenUnhandledRequest, 1);
  }
}

IN_PROC_BROWSER_TEST_F(FedCmE2EBrowserTest,
                       DevToolsSelectAccountResolvesToken) {
  idp_server_.ConfigureIdp(
      kIdp1Host, {.accounts = {MakeAliceAccount(/*returning=*/true)}});
  MarkIdpSignedInAndLoadRp();
  AttachDevTools();
  devtools_client_.SendCommandSync("FedCm.enable");

  StartFedCmRequest({kIdp1Host}, /*mode=*/"passive", /*mediation=*/"required",
                    /*with_user_gesture=*/false);

  base::DictValue shown =
      devtools_client_.WaitForNotification("FedCm.dialogShown", true);
  std::optional<std::string_view> dialog_id = shown.FindStr("dialogId");
  ASSERT_TRUE(dialog_id);
  const base::ListValue* accounts = shown.FindList("accounts");
  ASSERT_TRUE(accounts);
  ASSERT_EQ(accounts->size(), 1u);

  base::DictValue params;
  params.Set("dialogId", *dialog_id);
  params.Set("accountIndex", 0);
  devtools_client_.SendCommandSync("FedCm.selectAccount", std::move(params));

  EXPECT_THAT(AwaitFedCmResult(), ResolvedWithToken(kToken1));
  EXPECT_EQ(idp_server_.GetAssertionRequestCount(kIdp1Host), 1u);
}

class FedCmConditionalMediationE2EBrowserTest : public FedCmE2EBrowserTest {
 public:
  FedCmConditionalMediationE2EBrowserTest() {
    InitFeatures({features::kFedCmAutofill});
  }

 protected:
  content::webid::AutofillSource* StartConditionalRequestAndWaitForSource(
      const std::string& account_id,
      bool returning) {
    TestAccount alice = MakeAliceAccount(returning);
    alice.id = account_id;
    idp_server_.ConfigureIdp(kIdp1Host, {.accounts = {alice}});
    MarkIdpSignedInAndLoadRp();

    StartFedCmRequest({kIdp1Host}, /*mode=*/"passive",
                      /*mediation=*/"conditional", /*with_user_gesture=*/false);

    content::webid::AutofillSource* source = nullptr;
    EXPECT_TRUE(base::test::RunUntil([&]() {
      source = content::webid::AutofillSource::FromPage(
          active_web_contents()->GetPrimaryPage());
      return source && source->GetAutofillSuggestions().has_value() &&
             !source->GetAutofillSuggestions()->empty();
    }));
    return source;
  }
};

IN_PROC_BROWSER_TEST_F(FedCmConditionalMediationE2EBrowserTest,
                       PopulatesAutofillSourceWithoutShowingDialog) {
  base::HistogramTester histograms;
  content::webid::AutofillSource* source =
      StartConditionalRequestAndWaitForSource("acct_autofill",
                                              /*returning=*/true);
  ASSERT_TRUE(source);
  // Round-trip to the renderer so that a dialog the browser was about to show
  // has had a chance to appear before checking that none did.
  ASSERT_EQ(true, content::EvalJs(active_web_contents(), "true"));
  EXPECT_EQ(FindChildWidgetContainingText(u"alice@idp1.example"), nullptr);
  EXPECT_EQ(FindChildButtonWithExactText(ContinueAsText("Alice")), nullptr);
  histograms.ExpectTotalCount("Blink.FedCm.AccountsDialogShown", 0);

  std::optional<std::vector<IdentityRequestAccountPtr>> suggestions =
      source->GetAutofillSuggestions();
  ASSERT_TRUE(suggestions.has_value());
  ASSERT_EQ(suggestions->size(), 1u);
  EXPECT_EQ((*suggestions)[0]->id, "acct_autofill");

  base::test::TestFuture<bool> token_received;
  source->NotifyAutofillSuggestionAccepted(
      IdpConfigUrl(kIdp1Host), "acct_autofill",
      /*show_modal=*/false, token_received.GetCallback());

  EXPECT_TRUE(token_received.Get());
  EXPECT_THAT(AwaitFedCmResult(), ResolvedWithToken(kToken1));
  EXPECT_EQ(idp_server_.GetAssertionRequestCount(kIdp1Host), 1u);
}

IN_PROC_BROWSER_TEST_F(FedCmConditionalMediationE2EBrowserTest,
                       AcceptWithShowModalOpensDisclosureModalAndResolves) {
  content::webid::AutofillSource* source =
      StartConditionalRequestAndWaitForSource("acct_autofill_modal",
                                              /*returning=*/false);
  ASSERT_TRUE(source);
  EXPECT_EQ(FindChildWidgetContainingText(u"alice@idp1.example"), nullptr);

  base::test::TestFuture<bool> token_received;
  source->NotifyAutofillSuggestionAccepted(
      IdpConfigUrl(kIdp1Host), "acct_autofill_modal",
      /*show_modal=*/true, token_received.GetCallback());

  views::Button* continue_btn = WaitForButtonWithExactText(
      l10n_util::GetStringUTF16(IDS_SIGNIN_CONTINUE));
  ASSERT_TRUE(continue_btn);
  EXPECT_TRUE(active_web_contents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_EQ(idp_server_.GetAssertionRequestCount(kIdp1Host), 0u);
  ClickButton(continue_btn);

  EXPECT_TRUE(token_received.Get());
  EXPECT_THAT(AwaitFedCmResult(), ResolvedWithToken(kToken1));
  EXPECT_EQ(idp_server_.GetAssertionRequestCount(kIdp1Host), 1u);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !active_web_contents()->ShouldIgnoreInputEventsForTesting();
  }));
}

IN_PROC_BROWSER_TEST_F(FedCmE2EBrowserTest,
                       ActorTaskSuppressesDialogUntilCompleted) {
  idp_server_.ConfigureIdp(
      kIdp1Host, {.accounts = {MakeAliceAccount(/*returning=*/false)}});
  MarkIdpSignedInAndLoadRp();

  // Given an active Actor task attached to the RP tab.
  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(GetProfile());
  ASSERT_TRUE(actor_service);
  actor::TaskId task_id = actor_service->CreateTask(
      actor::TestTaskSourceInfo(), actor::NoEnterprisePolicyChecker());
  tabs::TabInterface* tab = browser()->GetActiveTabInterface();
  auto click = actor::MakeClickRequest(*tab, gfx::Point(1, 1));
  actor::PerformActionsFuture future;
  actor_service->PerformActions(task_id, ToRequestList(std::move(click)),
                                actor::ActorTaskMetadata(),
                                future.GetCallback());
  ASSERT_TRUE(future.Wait());

  // When FedCM triggers while the Actor task is active, wait until
  // `ShowAccountsDialog` has run and confirm the bubble stays hidden.
  base::HistogramTester histograms;
  StartFedCmRequest({kIdp1Host}, /*mode=*/"passive", /*mediation=*/"optional",
                    /*with_user_gesture=*/false);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histograms.GetBucketCount("Blink.FedCm.AccountsDialogShown", true) ==
           1;
  }));
  EXPECT_EQ(FindChildButtonWithExactText(ContinueAsText("Alice")), nullptr);

  // Then stopping the Actor task reveals the bubble and allows sign-in.
  actor_service->StopTask(task_id,
                          actor::ActorTask::StoppedReason::kTaskComplete);
  ASSERT_TRUE(WaitAndClickButtonWithExactText(ContinueAsText("Alice")));

  EXPECT_THAT(AwaitFedCmResult(), ResolvedWithToken(kToken1));
}

}  // namespace
