// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/glic_private/glic_extension_tab_picker_browsertest_base.h"

#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/run_until.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_tab_sharing_event_router.h"
#include "chrome/browser/extensions/component_loader.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/service/glic_instance_coordinator.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/extensions/extension_constants.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/base/command_line_switches.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/extension_api_frame_id_map.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension_features.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/network/public/cpp/network_switches.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_keyboard_event.h"
#include "third_party/blink/public/mojom/input/input_event_result.mojom-shared.h"
#include "ui/events/keycodes/keyboard_codes.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/constants/chromeos_features.h"
#endif

namespace extensions {

namespace {

constexpr char kGeminiPickerHostHtml[] = R"html(
<!DOCTYPE html>
<html>
<head><title>Gemini Picker Host</title></head>
<body>
<div id="picker-container" style="width: 224px;"></div>
<script>
  window.__pinnedTabIds = [];
  window.__portEvents = [];

  window.connectTabSharingPort = (extId) => {
    if (window.__tabSharingPort) {
      window.__tabSharingPort.disconnect();
    }
    window.__tabSharingPort = chrome.runtime.connect(
        extId, {name: 'glicPrivate.tabSharing'});
    window.__tabSharingPort.onMessage.addListener((msg) => {
      window.__portEvents.push(msg);
      if (msg && msg.type === 'pinnedTabsChanged' && Array.isArray(msg.tabs)) {
        window.__pinnedTabIds = msg.tabs.map((t) => t.tabId);
      }
    });
  };

  window.mountPickerIframe = (id, src) => {
    const container = document.getElementById('picker-container');
    container.replaceChildren();
    const iframe = document.createElement('iframe');
    iframe.id = id;
    iframe.setAttribute('allow', 'unbounded-element');
    iframe.style.cssText =
        'border: 0; display: block; width: 100%; height: 36px;';
    iframe.src = src;
    container.appendChild(iframe);
  };

  window.unmountPickerIframe = () => {
    document.getElementById('picker-container').replaceChildren();
  };
</script>
</body>
</html>
)html";

constexpr char kAlphaHtml[] =
    "<!DOCTYPE html><html><head>"
    "<link rel=\"icon\" href=\"data:image/png;base64,"
    "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGA"
    "hKmMIQAAAABJRU5ErkJggg==\">"
    "<title>Alpha Spec</title></head>"
    "<body>Alpha Spec Content</body></html>";

constexpr char kBetaHtml[] = R"html(
<!DOCTYPE html><html><head><title>Beta Notes</title></head>
<body>Beta Notes Content</body></html>
)html";

constexpr char kGammaHtml[] = R"html(
<!DOCTYPE html><html><head><title>Gamma Dashboard</title></head>
<body>Gamma Dashboard Content</body></html>
)html";

}  // namespace

GlicExtensionTabPickerBaseFixture::GlicExtensionTabPickerBaseFixture(
    std::optional<std::string> picker_mode,
    bool enable_bfcache) {
  ComponentLoader::EnableBackgroundExtensionsForTesting();

  base::FieldTrialParams tab_sharing_params{
      {"disable_context_sharing_list",
       "blocked-denylist.example.com, /forbidden-context/"}};
  if (picker_mode.has_value()) {
    tab_sharing_params["tab_picker_mode"] = *picker_mode;
  }

  std::vector<base::test::FeatureRefAndParams> enabled = {
      {extensions_features::kApiGlicPrivate, {}},
      {extensions_features::kApiGlicPrivateTabSharing, tab_sharing_params},
      {features::kGlicMultiInstance, {}},
      {blink::features::kUnboundedElement, {}},
#if BUILDFLAG(IS_CHROMEOS)
      {chromeos::features::kFeatureManagementGlic, {}},
#endif
  };
  std::vector<base::test::FeatureRef> disabled = {
      features::kGlicCountryFiltering,
      features::kGlicLocaleFiltering,
  };
  if (enable_bfcache) {
    feature_list_.InitWithFeaturesAndParameters(
        content::GetDefaultEnabledBackForwardCacheFeaturesForTesting(enabled),
        content::GetDefaultDisabledBackForwardCacheFeaturesForTesting(
            disabled));
  } else {
    feature_list_.InitWithFeaturesAndParameters(enabled, disabled);
  }

  https_server_.SetCertHostnames(
      {"gemini.google.com", "gemini-autopush.corp.google.com", "www.google.com",
       "example.com", "alpha.example.com", "beta.example.com",
       "gamma.example.com", "docs.google.com", "ineligible.example.com",
       "blocked-denylist.example.com"});
  https_server_.RegisterRequestHandler(base::BindRepeating(
      &GlicExtensionTabPickerBaseFixture::HandleHttpsRequest,
      base::Unretained(this)));
  https_server_.ServeFilesFromSourceDirectory("chrome/test/data");
  EXPECT_TRUE(https_server_.Start());
}

GlicExtensionTabPickerBaseFixture::~GlicExtensionTabPickerBaseFixture() =
    default;

void GlicExtensionTabPickerBaseFixture::SetUpCommandLine(
    base::CommandLine* command_line) {
  GlicPrivateApiTestBase::SetUpCommandLine(command_line);
  command_line->AppendSwitch(syncer::kDisableSync);
  command_line->RemoveSwitch(network::switches::kHostResolverRules);
  command_line->AppendSwitchASCII(
      network::switches::kHostResolverRules,
      base::StringPrintf("MAP * 127.0.0.1:%d", https_server_.port()));
}

void GlicExtensionTabPickerBaseFixture::SetUpInProcessBrowserTestFixture() {
  GlicPrivateApiTestBase::SetUpInProcessBrowserTestFixture();
  create_services_subscription_ =
      BrowserContextDependencyManager::GetInstance()
          ->RegisterCreateServicesCallbackForTesting(
              base::BindRepeating(&GlicExtensionTabPickerBaseFixture::
                                      OnWillCreateBrowserContextServices,
                                  base::Unretained(this)));
}

void GlicExtensionTabPickerBaseFixture::SetUpOnMainThread() {
  GlicPrivateApiTestBase::SetUpOnMainThread();
  SetupIdentityAndCapabilities();
  IdentityTestEnvironmentProfileAdaptor adaptor(profile());
  adaptor.identity_test_env()->SetTestURLLoaderFactory(
      &test_url_loader_factory_);
  adaptor.identity_test_env()->SetCookieAccounts(
      {{.email = "test@example.com",
        .gaia_id = signin::GetTestGaiaIdForEmail("test@example.com")},
       {.email = "secondary@example.com",
        .gaia_id = signin::GetTestGaiaIdForEmail("secondary@example.com")}});
  adaptor.identity_test_env()->SetAutomaticIssueOfAccessTokens(true);
  profile()->GetPrefs()->SetInteger(
      ::glic::prefs::kGlicCompletedFre,
      static_cast<int>(::glic::prefs::FreStatus::kCompleted));
}

void GlicExtensionTabPickerBaseFixture::TearDownOnMainThread() {
  ASSERT_TRUE(https_server_.ShutdownAndWaitUntilComplete());
  GlicPrivateApiTestBase::TearDownOnMainThread();
}

GURL GlicExtensionTabPickerBaseFixture::GeminiHostUrl() const {
  return GURL("https://gemini.google.com/gemini_picker_host.html");
}

GURL GlicExtensionTabPickerBaseFixture::AlphaUrl() const {
  return GURL("https://alpha.example.com/alpha.html");
}

GURL GlicExtensionTabPickerBaseFixture::BetaUrl() const {
  return GURL("https://beta.example.com/beta.html");
}

GURL GlicExtensionTabPickerBaseFixture::GammaUrl() const {
  return GURL("https://gamma.example.com/gamma.html");
}

GURL GlicExtensionTabPickerBaseFixture::MakeTitledUrl(
    std::string_view host,
    std::string_view title) const {
  return GURL(
      base::StrCat({"https://", host, "/titled.html?t=",
                    base::EscapeQueryParamValue(title, /*use_plus=*/false)}));
}

base::DictValue GlicExtensionTabPickerBaseFixture::ParseJsonDict(
    const std::string& json) const {
  std::optional<base::Value> parsed =
      base::JSONReader::Read(json, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  EXPECT_TRUE(parsed.has_value() && parsed->is_dict()) << json;
  return parsed && parsed->is_dict() ? std::move(*parsed).TakeDict()
                                     : base::DictValue();
}

content::EvalJsResult GlicExtensionTabPickerBaseFixture::SendExternalMessage(
    const content::ToRenderFrameHost& target,
    const std::string& type,
    const std::string& args_json,
    int eval_options) {
  return content::EvalJs(
      target,
      content::JsReplace(base::StrCat({
                             R"js(
                (async () => {
                  if (!chrome.runtime?.sendMessage) {
                    return JSON.stringify({__error: 'no_runtime'});
                  }
                  return await new Promise(resolve => {
                    chrome.runtime.sendMessage(
                        $1, {type: $2, args: )js",
                             args_json,
                             R"js(}, response => {
                          if (chrome.runtime.lastError) {
                            resolve(JSON.stringify(
                                {__error: chrome.runtime.lastError.message}));
                          } else {
                            resolve(JSON.stringify(response ?? null));
                          }
                        });
                  });
                })()
                )js"}),
                         extension_misc::kGlicExtensionId, type),
      eval_options);
}

tabs::TabInterface* GlicExtensionTabPickerBaseFixture::GetActiveTab() {
  TabListInterface* tab_list =
      TabListInterface::From(browser_window_interface());
  return tab_list ? tab_list->GetActiveTab() : nullptr;
}

void GlicExtensionTabPickerBaseFixture::ActivateTabHandle(
    tabs::TabHandle handle) {
  if (TabListInterface* tab_list =
          TabListInterface::From(browser_window_interface())) {
    tab_list->ActivateTab(handle);
  }
}

tabs::TabInterface* GlicExtensionTabPickerBaseFixture::OpenNewTab(
    const GURL& url) {
  content::RenderFrameHost* rfh = NavigateToURLInNewTab(url);
  if (!rfh) {
    return nullptr;
  }
  return tabs::TabInterface::MaybeGetFromContents(
      content::WebContents::FromRenderFrameHost(rfh));
}

glic::GlicInstanceCoordinator*
GlicExtensionTabPickerBaseFixture::coordinator() {
  auto* service =
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile(), true);
  return service ? &service->instance_coordinator() : nullptr;
}

content::RenderFrameHost* GlicExtensionTabPickerBaseFixture::FindPickerSubframe(
    content::WebContents* web_contents,
    std::string_view expected_query) {
  content::RenderFrameHost* picker_rfh = nullptr;
  EXPECT_TRUE(base::test::RunUntil([&]() {
    picker_rfh = content::FrameMatchingPredicateOrNullptr(
        web_contents->GetPrimaryPage(),
        base::BindRepeating(
            [](std::string_view query, content::RenderFrameHost* rfh) {
              const GURL& url = rfh->GetLastCommittedURL();
              return url.SchemeIs(kExtensionScheme) &&
                     url.host() == extension_misc::kGlicExtensionId &&
                     url.path() == "/tab_picker.html" && url.query() == query;
            },
            expected_query));
    return picker_rfh != nullptr;
  }));
  return picker_rfh;
}

content::RenderFrameHost*
GlicExtensionTabPickerBaseFixture::WaitForConnectedPickerSubframe(
    content::WebContents* web_contents,
    std::string_view expected_query,
    bool bypass_settling_window) {
  content::RenderFrameHost* picker_rfh =
      FindPickerSubframe(web_contents, expected_query);
  if (!picker_rfh) {
    return nullptr;
  }
  if (!base::test::RunUntil([&]() {
        return content::EvalJs(picker_rfh, R"(
            (() => {
              const app = document.querySelector('glic-tab-picker-app');
              return typeof app?.isConnectedForTesting === 'function' &&
                  app.isConnectedForTesting() &&
                  app.isTriggerVisibleForTesting() &&
                  !!app.shadowRoot?.querySelector('#shareTabsTrigger');
            })()
          )",
                               content::EXECUTE_SCRIPT_NO_USER_GESTURE) == true;
      })) {
    ADD_FAILURE() << "Timed out waiting for connected visible picker";
    return nullptr;
  }
  if (bypass_settling_window) {
    EXPECT_TRUE(content::ExecJs(picker_rfh,
                                "document.querySelector('glic-tab-picker-app')"
                                ".setMinVisibilityDurationForTesting(0);",
                                content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  }
  return picker_rfh;
}

void GlicExtensionTabPickerBaseFixture::FocusPickerElement(
    content::RenderFrameHost* picker_rfh,
    const std::string& focus_js) {
  content::WebContents* contents =
      content::WebContents::FromRenderFrameHost(picker_rfh);
  ASSERT_TRUE(contents);
  if (content::RenderWidgetHost* rwh = picker_rfh->GetRenderWidgetHost()) {
    rwh->Focus();
  }
  ASSERT_TRUE(content::ExecJs(picker_rfh, "window.focus();" + focus_js,
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return contents->GetFocusedFrame() == picker_rfh; }));
  if (content::RenderWidgetHost* rwh = picker_rfh->GetRenderWidgetHost()) {
    rwh->Focus();
  }
  ASSERT_EQ(true,
            content::EvalJs(
                picker_rfh,
                "new Promise((r) => requestAnimationFrame(() => r(true)))",
                content::EXECUTE_SCRIPT_NO_USER_GESTURE));
}

void GlicExtensionTabPickerBaseFixture::SendTrustedKeyToPicker(
    content::RenderFrameHost* picker_rfh,
    ui::DomKey key,
    ui::DomCode code,
    ui::KeyboardCode key_code,
    bool shift) {
  content::WebContents* contents =
      content::WebContents::FromRenderFrameHost(picker_rfh);
  ASSERT_TRUE(contents);
  ASSERT_EQ(contents->GetFocusedFrame(), picker_rfh);
  // Wait for the key-up ACK instead of content::RunUntilInputProcessed(), which
  // forces a compositor redraw and waits for display presentation even when the
  // iframe is unhidden (widget->is_hidden() == false) yet invisible via
  // opacity: 0 or fully occluded by an embedder overlay. When `shift` is set,
  // SimulateKeyPress() releases the modifier after the key itself, so wait for
  // ui::VKEY_SHIFT. Because this no longer waits for a compositor frame,
  // callers checking rendering-dependent state should poll or await rAF.
  content::InputEventAckWaiter key_up_ack_waiter(
      picker_rfh->GetRenderWidgetHost(),
      base::BindRepeating(
          [](ui::KeyboardCode expected_key_code,
             blink::mojom::InputEventResultSource,
             blink::mojom::InputEventResultState,
             const blink::WebInputEvent& event) {
            return event.GetType() == blink::WebInputEvent::Type::kKeyUp &&
                   static_cast<const blink::WebKeyboardEvent&>(event)
                           .windows_key_code == expected_key_code;
          },
          shift ? ui::VKEY_SHIFT : key_code));
  if (key.IsCharacter() || key == ui::DomKey::ENTER) {
    content::SimulateKeyPress(contents, key, code, key_code,
                              /*control=*/false, shift,
                              /*alt=*/false, /*command=*/false);
  } else {
    content::SimulateKeyPressWithoutChar(contents, key, code, key_code,
                                         /*control=*/false, shift,
                                         /*alt=*/false, /*command=*/false);
  }
  key_up_ack_waiter.Wait();
}

void GlicExtensionTabPickerBaseFixture::OpenPickerMenuWithTrustedKey(
    content::RenderFrameHost* picker_rfh) {
  FocusPickerElement(picker_rfh,
                     "document.querySelector('glic-tab-picker-app')"
                     ".shadowRoot.querySelector('#shareTabsTrigger')"
                     ".focus();");
  SendTrustedKeyToPicker(picker_rfh, ui::DomKey::ENTER, ui::DomCode::ENTER,
                         ui::VKEY_RETURN);
}

void GlicExtensionTabPickerBaseFixture::ClickTabRowWithTrustedKey(
    content::RenderFrameHost* picker_rfh,
    const std::string& tab_id) {
  FocusPickerElement(
      picker_rfh,
      content::JsReplace(
          "document.querySelector('glic-tab-picker-app')"
          ".shadowRoot.querySelector('.tab-row[data-tab-id=\"' + $1 + '\"]')"
          ".focus();",
          tab_id));
  SendTrustedKeyToPicker(picker_rfh, ui::DomKey::ENTER, ui::DomCode::ENTER,
                         ui::VKEY_RETURN);
}

void GlicExtensionTabPickerBaseFixture::SetupGeminiHostTab(
    content::WebContents* contents,
    const std::string& conversation_id) {
  ASSERT_TRUE(content::ExecJs(
      contents, content::JsReplace("window.connectTabSharingPort($1);",
                                   extension_misc::kGlicExtensionId)));
  EXPECT_THAT(
      SendExternalMessage(contents, "glicPrivate.switchConversation",
                          base::StringPrintf(R"({"conversationId":"%s"})",
                                             conversation_id.c_str()))
          .ExtractString(),
      testing::HasSubstr("\"ok\":true"));
}

void GlicExtensionTabPickerBaseFixture::OnWillCreateBrowserContextServices(
    content::BrowserContext* context) {
  IdentityTestEnvironmentProfileAdaptor::
      SetIdentityTestEnvironmentFactoriesOnBrowserContext(context);
  ChromeSigninClientFactory::GetInstance()->SetTestingFactory(
      context, base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                                   &test_url_loader_factory_));
}

std::unique_ptr<net::test_server::HttpResponse>
GlicExtensionTabPickerBaseFixture::HandleHttpsRequest(
    const net::test_server::HttpRequest& request) {
  const GURL req_url = request.GetURL();
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content_type("text/html");

  if (req_url.path() == "/gemini_picker_host.html" ||
      req_url.path() == "/u/1/gemini_picker_host.html") {
    response->set_content(kGeminiPickerHostHtml);
    return response;
  }
  if (req_url.path() == "/alpha.html") {
    response->set_content(kAlphaHtml);
    return response;
  }
  if (req_url.path() == "/beta.html") {
    response->set_content(kBetaHtml);
    return response;
  }
  if (req_url.path() == "/gamma.html") {
    response->set_content(kGammaHtml);
    return response;
  }
  if (req_url.path() == "/unicode.html") {
    response->set_content(
        "<!DOCTYPE html><html><head><meta charset='utf-8'>"
        "<title>\xC3\x9C"
        "bersicht Report</title></head><body>Unicode Body</body></html>");
    return response;
  }
  if (req_url.path() == "/untitled.html") {
    response->set_content("<!DOCTYPE html><html><body>Untitled</body></html>");
    return response;
  }
  if (req_url.path() == "/titled.html") {
    std::string title;
    if (base::StartsWith(req_url.query(), "t=")) {
      title = base::UnescapeURLComponent(
          req_url.query().substr(2),
          base::UnescapeRule::SPACES |
              base::UnescapeRule::URL_SPECIAL_CHARS_EXCEPT_PATH_SEPARATORS);
    }
    response->set_content(
        base::StrCat({"<!DOCTYPE html><html><head><title>", title,
                      "</title></head><body>Body</body>"
                      "</html>"}));
    return response;
  }
  if (req_url.path().find("/test_doc") != std::string::npos) {
    response->set_content(
        "<!DOCTYPE html><html><head><title>Blocked Test Doc</title></head>"
        "<body>Blocked Body</body></html>");
    return response;
  }
  return nullptr;
}

std::string GlicExtensionTabPickerBaseFixture::MintOpaqueTabIdForNegativeTest(
    content::WebContents* gemini_contents,
    tabs::TabInterface* tab) {
  const std::string doc_id = ExtensionApiFrameIdMap::GetDocumentId(
                                 gemini_contents->GetPrimaryMainFrame())
                                 .ToString();
  auto* event_router = GlicPrivateTabSharingEventRouter::Get(profile());
  if (!event_router) {
    ADD_FAILURE() << "GlicPrivateTabSharingEventRouter unavailable";
    return std::string();
  }
  std::optional<std::string> opaque_id =
      event_router->GetOrCreateOpaqueTabId(doc_id, tab->GetHandle());
  EXPECT_TRUE(opaque_id.has_value());
  return opaque_id.value_or(std::string());
}

std::optional<std::string>
GlicExtensionTabPickerBaseFixture::GetExistingOpaqueTabId(
    content::WebContents* gemini_contents,
    tabs::TabInterface* tab) {
  const std::string doc_id = ExtensionApiFrameIdMap::GetDocumentId(
                                 gemini_contents->GetPrimaryMainFrame())
                                 .ToString();
  const auto* event_router = GlicPrivateTabSharingEventRouter::Get(profile());
  if (!event_router) {
    return std::nullopt;
  }
  return event_router->GetOpaqueTabIdForTesting(doc_id, tab->GetHandle());
}

}  // namespace extensions
