// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_api_test_base.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_tab_sharing_event_router.h"
#include "chrome/browser/extensions/component_loader.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/service/glic_instance_coordinator.h"
#include "chrome/browser/glic/public/service/glic_web_document_session.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/glic/test_support/scoped_page_context_eligibility.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/extensions/extension_constants.h"
#include "chrome/common/webui_url_constants.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/base/command_line_switches.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_client.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/hit_test_region_observer.h"
#include "extensions/browser/background_script_executor.h"
#include "extensions/browser/extension_api_frame_id_map.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension_features.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/network/public/cpp/network_switches.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/glic/browser_ui/tab_underline_view.h"
#include "chrome/browser/ui/browser_active_state_manager/browser_active_state_manager.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "ui/base/base_window.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#endif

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

class GlicExtensionTabPickerBaseFixture : public GlicPrivateApiTestBase {
 public:
  explicit GlicExtensionTabPickerBaseFixture(
      std::optional<std::string> picker_mode) {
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
    feature_list_.InitWithFeaturesAndParameters(enabled, disabled);

    https_server_.SetCertHostnames(
        {"gemini.google.com", "gemini-autopush.corp.google.com", "example.com",
         "alpha.example.com", "beta.example.com", "gamma.example.com",
         "docs.google.com", "ineligible.example.com",
         "blocked-denylist.example.com"});
    https_server_.RegisterRequestHandler(base::BindRepeating(
        &GlicExtensionTabPickerBaseFixture::HandleHttpsRequest,
        base::Unretained(this)));
    https_server_.ServeFilesFromSourceDirectory("chrome/test/data");
    EXPECT_TRUE(https_server_.Start());
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    GlicPrivateApiTestBase::SetUpCommandLine(command_line);
    command_line->AppendSwitch(syncer::kDisableSync);
    command_line->RemoveSwitch(network::switches::kHostResolverRules);
    command_line->AppendSwitchASCII(
        network::switches::kHostResolverRules,
        base::StringPrintf("MAP * 127.0.0.1:%d", https_server_.port()));
  }

  void SetUpInProcessBrowserTestFixture() override {
    GlicPrivateApiTestBase::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating(&GlicExtensionTabPickerBaseFixture::
                                        OnWillCreateBrowserContextServices,
                                    base::Unretained(this)));
  }

  void SetUpOnMainThread() override {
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

  void TearDownOnMainThread() override {
    ASSERT_TRUE(https_server_.ShutdownAndWaitUntilComplete());
    GlicPrivateApiTestBase::TearDownOnMainThread();
  }

 protected:
  GURL GeminiHostUrl() const {
    return GURL("https://gemini.google.com/gemini_picker_host.html");
  }
  GURL AlphaUrl() const { return GURL("https://alpha.example.com/alpha.html"); }
  GURL BetaUrl() const { return GURL("https://beta.example.com/beta.html"); }
  GURL GammaUrl() const { return GURL("https://gamma.example.com/gamma.html"); }

  content::EvalJsResult SendExternalMessage(
      const content::ToRenderFrameHost& target,
      const std::string& type,
      const std::string& args_json = "undefined") {
    return content::EvalJs(
        target, content::JsReplace(base::StrCat({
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
                                   extension_misc::kGlicExtensionId, type));
  }

  tabs::TabInterface* GetActiveTab() {
    TabListInterface* tab_list =
        TabListInterface::From(browser_window_interface());
    return tab_list ? tab_list->GetActiveTab() : nullptr;
  }

  void ActivateTabHandle(tabs::TabHandle handle) {
    if (TabListInterface* tab_list =
            TabListInterface::From(browser_window_interface())) {
      tab_list->ActivateTab(handle);
    }
  }

  tabs::TabInterface* OpenNewTab(const GURL& url) {
    content::RenderFrameHost* rfh = NavigateToURLInNewTab(url);
    if (!rfh) {
      return nullptr;
    }
    return tabs::TabInterface::MaybeGetFromContents(
        content::WebContents::FromRenderFrameHost(rfh));
  }

  glic::GlicInstanceCoordinator* coordinator() {
    auto* service =
        glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile(), true);
    return service ? &service->instance_coordinator() : nullptr;
  }

  content::RenderFrameHost* FindPickerSubframe(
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

  content::RenderFrameHost* WaitForConnectedPickerSubframe(
      content::WebContents* web_contents,
      std::string_view expected_query,
      bool bypass_settling_window = true) {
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
                                 content::EXECUTE_SCRIPT_NO_USER_GESTURE) ==
                 true;
        })) {
      ADD_FAILURE() << "Timed out waiting for connected visible picker";
      return nullptr;
    }
    if (bypass_settling_window) {
      EXPECT_TRUE(
          content::ExecJs(picker_rfh,
                          "document.querySelector('glic-tab-picker-app')"
                          ".setMinVisibilityDurationForTesting(0);",
                          content::EXECUTE_SCRIPT_NO_USER_GESTURE));
    }
    return picker_rfh;
  }

  void FocusPickerElement(content::RenderFrameHost* picker_rfh,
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

  void SendTrustedKeyToPicker(content::RenderFrameHost* picker_rfh,
                              ui::DomKey key,
                              ui::DomCode code,
                              ui::KeyboardCode key_code,
                              bool shift = false) {
    content::WebContents* contents =
        content::WebContents::FromRenderFrameHost(picker_rfh);
    ASSERT_TRUE(contents);
    ASSERT_EQ(contents->GetFocusedFrame(), picker_rfh);
    if (key.IsCharacter() || key == ui::DomKey::ENTER) {
      content::SimulateKeyPress(contents, key, code, key_code,
                                /*control=*/false, shift,
                                /*alt=*/false, /*command=*/false);
    } else {
      content::SimulateKeyPressWithoutChar(contents, key, code, key_code,
                                           /*control=*/false, shift,
                                           /*alt=*/false, /*command=*/false);
    }
    if (content::RenderWidgetHost* rwh = picker_rfh->GetRenderWidgetHost()) {
      content::RunUntilInputProcessed(rwh);
    }
  }

  void OpenPickerMenuWithTrustedKey(content::RenderFrameHost* picker_rfh) {
    FocusPickerElement(picker_rfh,
                       "document.querySelector('glic-tab-picker-app')"
                       ".shadowRoot.querySelector('#shareTabsTrigger')"
                       ".focus();");
    SendTrustedKeyToPicker(picker_rfh, ui::DomKey::ENTER, ui::DomCode::ENTER,
                           ui::VKEY_RETURN);
  }

  void ClickTabRowWithTrustedKey(content::RenderFrameHost* picker_rfh,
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

  void SetupGeminiHostTab(content::WebContents* contents,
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

 private:
  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    IdentityTestEnvironmentProfileAdaptor::
        SetIdentityTestEnvironmentFactoriesOnBrowserContext(context);
    ChromeSigninClientFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                                     &test_url_loader_factory_));
  }

  std::unique_ptr<net::test_server::HttpResponse> HandleHttpsRequest(
      const net::test_server::HttpRequest& request) {
    const GURL req_url = request.GetURL();
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->set_content_type("text/html");

    if (req_url.path() == "/gemini_picker_host.html") {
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
    if (req_url.path().find("/test_doc") != std::string::npos) {
      response->set_content(
          "<!DOCTYPE html><html><head><title>Blocked Test Doc</title></head>"
          "<body>Blocked Body</body></html>");
      return response;
    }
    return nullptr;
  }

  glic::ScopedPageContextEligibilityForTesting scoped_eligibility_;
  glic::GlicTestEnvironment glic_test_environment_{
      glic::GlicTestEnvironmentConfig{.force_signin_and_glic_capability =
                                          false}};
  base::test::ScopedFeatureList feature_list_;
  base::CallbackListSubscription create_services_subscription_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  net::EmbeddedTestServer https_server_{net::EmbeddedTestServer::TYPE_HTTPS};
};

class GlicExtensionTabPickerDefaultModalBrowserTest
    : public GlicExtensionTabPickerBaseFixture {
 public:
  GlicExtensionTabPickerDefaultModalBrowserTest()
      : GlicExtensionTabPickerBaseFixture(/*picker_mode=*/std::nullopt) {}
};

class GlicExtensionTabPickerIframeModeBrowserTest
    : public GlicExtensionTabPickerBaseFixture {
 public:
  GlicExtensionTabPickerIframeModeBrowserTest()
      : GlicExtensionTabPickerBaseFixture("iframe") {}

#if BUILDFLAG(IS_ANDROID)
  void SetUp() override {
    // TODO(crbug.com/544212552): UnboundedElement is flaky/crashing on Android
    // (`UnboundedSurfaceWindowAndroid` uses `AndroidSurfaceControlCompositor`,
    // which hits a `SkiaOutputDeviceVulkan::Initialize` CHECK on Android
    // emulators where `IsAndroidSurfaceControlEnabled()` is false).
    GTEST_SKIP() << "UnboundedElement is not stable on Android "
                    "(crbug.com/544212552).";
  }
#endif
};

// Verifies default ("modal") mode reports `tabPickerMode: "modal"`, blocks
// `UnboundedElement` in `tab_picker.html`, and rejects `getEmbedderDocumentId`,
// `getPinCandidates`, and `pinTabs`.
IN_PROC_BROWSER_TEST_F(GlicExtensionTabPickerDefaultModalBrowserTest,
                       DefaultModalModeBlocksUnboundedSubframeAndIframeApis) {
  tabs::TabInterface* tab_a = GetActiveTab();
  ASSERT_TRUE(tab_a);
  ASSERT_TRUE(NavigateToURL(tab_a->GetContents(), AlphaUrl()));

  tabs::TabInterface* gemini_tab = OpenNewTab(GeminiHostUrl());
  ASSERT_TRUE(gemini_tab);
  SetupGeminiHostTab(gemini_tab->GetContents(), "conv-modal-default");

  EXPECT_THAT(
      SendExternalMessage(gemini_tab->GetContents(), "glicPrivate.getState")
          .ExtractString(),
      testing::HasSubstr("\"tabPickerMode\":\"modal\""));

  const GURL picker_url(
      base::StringPrintf("chrome-extension://%s/tab_picker.html?cs=1",
                         extension_misc::kGlicExtensionId));
  ASSERT_TRUE(content::ExecJs(
      gemini_tab->GetContents(),
      content::JsReplace("window.mountPickerIframe('picker-modal', $1);",
                         picker_url.spec())));

  content::RenderFrameHost* picker_rfh =
      FindPickerSubframe(gemini_tab->GetContents(), "cs=1");
  ASSERT_NE(picker_rfh, nullptr);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      !!document.querySelector('glic-tab-picker-app')
          ?.shadowRoot?.querySelector('#shareTabsTrigger')
    )") == true;
  }));

  const std::string doc_id =
      ExtensionApiFrameIdMap::GetDocumentId(
          gemini_tab->GetContents()->GetPrimaryMainFrame())
          .ToString();
  const std::string tab_a_id =
      base::NumberToString(tab_a->GetHandle().raw_value());

  content::EvalJsResult modal_check =
      content::EvalJs(picker_rfh, content::JsReplace(
                                      R"(
    (async () => {
      const app = document.querySelector('glic-tab-picker-app');
      app.shadowRoot.querySelector('#shareTabsTrigger').click();
      await app.updateComplete;
      const menu = app.shadowRoot.querySelector('#tabMenu');
      const rejectReason = async (fn) => {
        try {
          await fn();
          return 'unexpected_ok';
        } catch (e) {
          return String(e);
        }
      };
      return {
        unboundedInstalled: 'showUnboundedElement' in HTMLElement.prototype,
        connected: app.isConnectedForTesting(),
        menuOpen: menu.open,
        hasUnboundedAttr: menu.getDialog().hasAttribute('unbounded'),
        embedderErr: await rejectReason(
            () => chrome.glicPrivate.getEmbedderDocumentId()),
        candidatesErr: await rejectReason(
            () => chrome.glicPrivate.getPinCandidates($1)),
        pinErr: await rejectReason(
            () => chrome.glicPrivate.pinTabs($1, [$2])),
      };
    })()
  )",
                                      doc_id, tab_a_id));
  ASSERT_TRUE(modal_check.is_ok()) << modal_check.ExtractError();
  const base::DictValue& res = modal_check.ExtractDict();
  EXPECT_EQ(res.FindBool("unboundedInstalled"), std::optional<bool>(false));
  EXPECT_EQ(res.FindBool("connected"), std::optional<bool>(false));
  EXPECT_EQ(res.FindBool("menuOpen"), std::optional<bool>(false));
  EXPECT_EQ(res.FindBool("hasUnboundedAttr"), std::optional<bool>(false));
  EXPECT_THAT(res.FindStr("embedderErr"),
              testing::Optional(
                  testing::HasSubstr("local-tab-picker-iframe-disabled")));
  EXPECT_THAT(res.FindStr("candidatesErr"),
              testing::Optional(
                  testing::HasSubstr("local-tab-picker-iframe-disabled")));
  EXPECT_THAT(res.FindStr("pinErr"), testing::Optional(testing::HasSubstr(
                                         "local-tab-picker-iframe-disabled")));
}

// Verifies `"iframe"` mode reports `tabPickerMode: "iframe"`, rejects
// `openPinnedTabPicker` (modal-only), and allows the unbounded
// `<cr-action-menu>` to escape outside the `36px` `<iframe>`.
IN_PROC_BROWSER_TEST_F(GlicExtensionTabPickerIframeModeBrowserTest,
                       IframeModeAllowsUnboundedSubmenuAndBlocksModal) {
  tabs::TabInterface* tab_a = GetActiveTab();
  ASSERT_TRUE(tab_a);
  ASSERT_TRUE(NavigateToURL(tab_a->GetContents(), AlphaUrl()));

  tabs::TabInterface* gemini_tab = OpenNewTab(GeminiHostUrl());
  ASSERT_TRUE(gemini_tab);
  SetupGeminiHostTab(gemini_tab->GetContents(), "conv-iframe-unbounded");

  EXPECT_THAT(
      SendExternalMessage(gemini_tab->GetContents(), "glicPrivate.getState")
          .ExtractString(),
      testing::HasSubstr("\"tabPickerMode\":\"iframe\""));

  // Modal picker is disabled in `"iframe"` mode (single-mode enforcement).
  EXPECT_THAT(
      SendExternalMessage(gemini_tab->GetContents(),
                          "glicPrivate.tabSharing.openPinnedTabPicker", "{}")
          .ExtractString(),
      testing::HasSubstr("local-tab-picker-modal-disabled"));

  const GURL picker_url(
      base::StringPrintf("chrome-extension://%s/tab_picker.html?cs=0",
                         extension_misc::kGlicExtensionId));
  ASSERT_TRUE(content::ExecJs(
      gemini_tab->GetContents(),
      content::JsReplace("window.mountPickerIframe('picker-iframe', $1);",
                         picker_url.spec())));

  content::RenderFrameHost* picker_rfh =
      WaitForConnectedPickerSubframe(gemini_tab->GetContents(), "cs=0");
  ASSERT_NE(picker_rfh, nullptr);

  ASSERT_EQ(true, content::EvalJs(picker_rfh, R"(
    (() => {
      const app = document.querySelector('glic-tab-picker-app');
      const dlg = app.shadowRoot.querySelector('#tabMenu').getDialog();
      return getComputedStyle(dlg).display === 'none';
    })()
  )"));
  OpenPickerMenuWithTrustedKey(picker_rfh);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        const trig = app?.shadowRoot?.querySelector('#shareTabsTrigger');
        const menu = app?.shadowRoot?.querySelector('#tabMenu');
        const dlg = menu?.getDialog();
        const rect = dlg?.getBoundingClientRect();
        const trigRect = trig?.getBoundingClientRect();
        return !!menu?.open && !!dlg?.hasAttribute('unbounded') &&
            getComputedStyle(dlg).position === 'fixed' &&
            rect.width > trigRect.width && rect.height > trigRect.height;
      })()
    )") == true;
  }));
}

// Verifies multi-window grouping, URL exclusions (`chrome://newtab/`,
// `chrome://glic-tab-picker/`, host tab), search filtering with zero drift,
// pinning/unpinning sync with `onPinnedTabsChanged` and `TabUnderlineView`,
// live `onPinCandidatesChanged`, and conversation rotation in `"iframe"` mode.
IN_PROC_BROWSER_TEST_F(
    GlicExtensionTabPickerIframeModeBrowserTest,
    MultiWindowUnboundedPickerSearchPinUnderlineAndRotation) {
  // Window 1: Tab A ("Alpha Spec"), Tab B ("Beta Notes"), plus excluded
  // chrome://newtab/ tab.
  tabs::TabInterface* tab_a = GetActiveTab();
  ASSERT_TRUE(tab_a);
  ASSERT_TRUE(NavigateToURL(tab_a->GetContents(), AlphaUrl()));
  tabs::TabInterface* tab_b = OpenNewTab(BetaUrl());
  ASSERT_TRUE(tab_b);
  tabs::TabInterface* ntp_tab = OpenNewTab(GURL(chrome::kChromeUINewTabURL));
  ASSERT_TRUE(ntp_tab);

  // Window 2: Tab C ("Gamma Dashboard").
#if !BUILDFLAG(IS_ANDROID)
  BrowserWindowInterface* browser2 = CreateBrowser(profile());
  ASSERT_TRUE(browser2);
  TabListInterface* window2_tabs = TabListInterface::From(browser2);
  ASSERT_TRUE(window2_tabs);
  tabs::TabInterface* tab_c = window2_tabs->GetActiveTab();
  ASSERT_TRUE(tab_c);
  ASSERT_TRUE(NavigateToURL(tab_c->GetContents(), GammaUrl()));
  browser()->GetWindow()->Activate();
#else
  tabs::TabInterface* tab_c = OpenNewTab(GammaUrl());
  ASSERT_TRUE(tab_c);
#endif

  // Open Gemini web tab in Window 1.
  ActivateTabHandle(tab_a->GetHandle());
  tabs::TabInterface* gemini_tab = OpenNewTab(GeminiHostUrl());
  ASSERT_TRUE(gemini_tab);

  EXPECT_THAT(
      SendExternalMessage(gemini_tab->GetContents(), "glicPrivate.getState")
          .ExtractString(),
      testing::HasSubstr("\"tabPickerMode\":\"iframe\""));

  const std::string tab_a_id =
      base::NumberToString(tab_a->GetHandle().raw_value());
  const std::string tab_b_id =
      base::NumberToString(tab_b->GetHandle().raw_value());
  const std::string tab_c_id =
      base::NumberToString(tab_c->GetHandle().raw_value());
  const std::string gemini_tab_id =
      base::NumberToString(gemini_tab->GetHandle().raw_value());
  const std::string ntp_tab_id =
      base::NumberToString(ntp_tab->GetHandle().raw_value());

  // Pre-populate "conv-other" with Tab B pinned so conversation rotation later
  // verifies isolated per-conversation state.
  SetupGeminiHostTab(gemini_tab->GetContents(), "conv-other");
  glic::GlicInstance* other_instance =
      coordinator()->GetInstanceForConversationId("conv-other");
  ASSERT_TRUE(other_instance);
  ASSERT_TRUE(other_instance->GetSharingManager()->PinTabs(
      {tab_b->GetHandle()}, glic::GlicPinTrigger::kTabPicker));

  // Switch Gemini web tab to "conv-picker" (zero initial pins).
  EXPECT_THAT(SendExternalMessage(gemini_tab->GetContents(),
                                  "glicPrivate.switchConversation",
                                  R"({"conversationId":"conv-picker"})")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(gemini_tab->GetContents(),
                           "window.__pinnedTabIds.length === 0") == true;
  }));

  // Mount GPCE tab_picker.html in dark mode (?cs=1).
  const GURL picker_dark_url(
      base::StringPrintf("chrome-extension://%s/tab_picker.html?cs=1",
                         extension_misc::kGlicExtensionId));
  ASSERT_TRUE(content::ExecJs(
      gemini_tab->GetContents(),
      content::JsReplace("window.mountPickerIframe('picker-1', $1);",
                         picker_dark_url.spec())));

  content::RenderFrameHost* picker_rfh =
      WaitForConnectedPickerSubframe(gemini_tab->GetContents(), "cs=1");
  ASSERT_NE(picker_rfh, nullptr);

  // Verify MV3 strict 'script-src self' blocks inline script injection,
  // zero MojoJS globals are exposed, and $i18n templates rendered cleanly.
  content::EvalJsResult surface_result = content::EvalJs(picker_rfh, R"(
    (async () => {
      const violationPromise = new Promise((resolve) => {
        document.addEventListener('securitypolicyviolation', () => {
          resolve(true);
        }, { once: true });
      });
      const inlineScript = document.createElement('script');
      inlineScript.textContent = 'window.__shouldRemainUndefined = true;';
      document.head.appendChild(inlineScript);
      const cspViolationBlockedInlineScript = await violationPromise;

      const app = document.querySelector('glic-tab-picker-app');
      const triggerLabel =
          app.shadowRoot.querySelector('.trigger-label')?.textContent?.trim();
      const searchPlaceholder =
          app.shadowRoot.querySelector('#searchInput')?.placeholder;
      return {
        cspViolationBlockedInlineScript,
        inlineExecuted: !!window.__shouldRemainUndefined,
        mojoExposed: typeof window.Mojo,
        darkMode: app.darkMode,
        hasAttributeDarkMode:
            document.documentElement.hasAttribute('dark-mode'),
        htmlDir: document.documentElement.getAttribute('dir'),
        triggerLabel,
        searchPlaceholder,
      };
    })()
  )");
  ASSERT_TRUE(surface_result.is_ok()) << surface_result.ExtractError();
  const base::DictValue& surface = surface_result.ExtractDict();
  EXPECT_EQ(surface.FindBool("cspViolationBlockedInlineScript"),
            std::optional<bool>(true));
  EXPECT_EQ(surface.FindBool("inlineExecuted"), std::optional<bool>(false));
#if !BUILDFLAG(IS_CHROMEOS)
  // ChromeOS auto-grants `mojoPrivate` to all component extensions.
  EXPECT_EQ(surface.FindStr("mojoExposed"), "undefined");
#endif
  EXPECT_EQ(surface.FindBool("darkMode"), std::optional<bool>(true));
  EXPECT_EQ(surface.FindBool("hasAttributeDarkMode"),
            std::optional<bool>(true));
  EXPECT_THAT(surface.FindStr("htmlDir"),
              testing::Optional(testing::AnyOf("ltr", "rtl")));
  EXPECT_EQ(surface.FindStr("triggerLabel"), "Share open tabs");
  EXPECT_EQ(surface.FindStr("searchPlaceholder"), "Search open tabs");

  auto* event_router = GlicPrivateTabSharingEventRouter::Get(profile());
  ASSERT_TRUE(event_router);
  // Mounting the collapsed trigger must NOT create any candidate observers.
  EXPECT_FALSE(event_router->HasCandidateObserverForTesting());

  // Open the flyout with trusted keyboard activation and verify <dialog
  // unbounded>, valid ARIA structure, and multi-window grouping excluding both
  // the Gemini host tab and chrome://newtab/.
  OpenPickerMenuWithTrustedKey(picker_rfh);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        const menu = app?.shadowRoot?.querySelector('#tabMenu');
        const rows = app?.shadowRoot?.querySelectorAll('.tab-row') ?? [];
        return !!menu?.open &&
            menu.getDialog().hasAttribute('unbounded') &&
            rows.length === 3;
      })()
    )") == true;
  }));
  EXPECT_TRUE(event_router->HasCandidateObserverForTesting());

  // Verify ARIA structure: trigger uses native button semantics (not
  // menuitem), `<dialog>` exposes native dialog semantics with an accessible
  // label (no `role="application"`), `#wrapper` is a neutral generic
  // container, `.menu-content` does not nest a duplicate `role="dialog"`, and
  // `.tab-list` is `role="menu"`.
  EXPECT_EQ(true, content::EvalJs(picker_rfh, R"(
    (() => {
      const app = document.querySelector('glic-tab-picker-app');
      const trig = app.shadowRoot.querySelector('#shareTabsTrigger');
      const menu = app.shadowRoot.querySelector('#tabMenu');
      const dialog = menu.getDialog();
      const wrapper = menu.shadowRoot?.querySelector('#wrapper');
      const content = app.shadowRoot.querySelector('.menu-content');
      const tabList = app.shadowRoot.querySelector('.tab-list');
      return !trig.hasAttribute('role') &&
          trig.getAttribute('aria-haspopup') === 'dialog' &&
          !menu.hasAttribute('role-description') &&
          !!dialog && !dialog.hasAttribute('role') &&
          Boolean(dialog.getAttribute('aria-label')) &&
          !!wrapper && !wrapper.hasAttribute('role') &&
          !!content && !content.hasAttribute('role') &&
          tabList?.getAttribute('role') === 'menu';
    })()
  )"));

  content::EvalJsResult list_result = content::EvalJs(picker_rfh, R"(
    (() => {
      const app = document.querySelector('glic-tab-picker-app');
      const groups =
          Array.from(app.shadowRoot.querySelectorAll('.window-group'));
      const headers = groups.map(
          (g) => g.querySelector('.window-group-header')
                     ?.textContent?.trim() ?? '');
      const rowIds =
          Array.from(app.shadowRoot.querySelectorAll('.tab-row')).map(
          (r) => r.dataset.tabId);
      return {
        groupCount: groups.length,
        headers,
        rowIds,
      };
    })()
  )");
  ASSERT_TRUE(list_result.is_ok()) << list_result.ExtractError();
  const base::DictValue& list_dict = list_result.ExtractDict();
#if !BUILDFLAG(IS_ANDROID)
  EXPECT_EQ(list_dict.FindInt("groupCount"), 2);
  const base::ListValue* headers = list_dict.FindList("headers");
  ASSERT_TRUE(headers);
  ASSERT_EQ(headers->size(), 2u);
  EXPECT_EQ((*headers)[0].GetString(), "Current window");
  EXPECT_EQ((*headers)[1].GetString(), "Other windows");
#else
  EXPECT_EQ(list_dict.FindInt("groupCount"), 1);
#endif

  const base::ListValue* row_ids = list_dict.FindList("rowIds");
  ASSERT_TRUE(row_ids);
  std::vector<std::string> rendered_ids;
  for (const auto& v : *row_ids) {
    rendered_ids.push_back(v.GetString());
  }
  EXPECT_THAT(rendered_ids,
              testing::UnorderedElementsAre(tab_a_id, tab_b_id, tab_c_id));
  EXPECT_THAT(rendered_ids, testing::Not(testing::Contains(gemini_tab_id)));
  EXPECT_THAT(rendered_ids, testing::Not(testing::Contains(ntp_tab_id)));

  // Capture baseline unbounded flyout & trigger geometry, then filter via real
  // editing commands and verify zero drift.
  ASSERT_EQ(true, content::EvalJs(picker_rfh, R"(
    (() => {
      const app = document.querySelector('glic-tab-picker-app');
      const trigger = app.shadowRoot.querySelector('#shareTabsTrigger');
      const dlg = app.shadowRoot.querySelector('#tabMenu').getDialog();
      const dlgRect = dlg.getBoundingClientRect();
      const trigRect = trigger.getBoundingClientRect();
      window.__baselineGeom = {
        dlgLeft: dlgRect.left,
        dlgTop: dlgRect.top,
        dlgWidth: dlgRect.width,
        trigLeft: trigRect.left,
        trigWidth: trigRect.width,
      };
      const anchoredToTrigger =
          Math.abs(dlgRect.left - trigRect.right) <= 2 ||
          Math.abs(dlgRect.right - trigRect.left) <= 2;
      return getComputedStyle(dlg).position === 'fixed' &&
          document.scrollingElement.scrollLeft === 0 &&
          document.scrollingElement.scrollTop === 0 &&
          Math.abs(trigRect.left) <= 2 &&
          anchoredToTrigger &&
          dlgRect.width > trigRect.width &&
          dlgRect.width >= 280 && dlgRect.width <= 420;
    })()
  )"));

  ASSERT_EQ(true, content::EvalJs(picker_rfh, R"(
    (() => {
      const app = document.querySelector('glic-tab-picker-app');
      const input = app.shadowRoot.querySelector('#searchInput');
      input.focus();
      for (const ch of 'Gamma') {
        document.execCommand('insertText', false, ch);
      }
      return true;
    })()
  )"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, content::JsReplace(R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        const rows = app.shadowRoot.querySelectorAll('.tab-row');
        const dlgRect = app.shadowRoot.querySelector('#tabMenu')
                            .getDialog()
                            .getBoundingClientRect();
        const b = window.__baselineGeom;
        return rows.length === 1 &&
            rows[0].dataset.tabId === $1 &&
            document.scrollingElement.scrollLeft === 0 &&
            Math.abs(dlgRect.left - b.dlgLeft) <= 1 &&
            Math.abs(dlgRect.top - b.dlgTop) <= 1 &&
            Math.abs(dlgRect.width - b.dlgWidth) <= 1;
      })()
    )",
                                                          tab_c_id)) == true;
  }));

  ASSERT_EQ(true, content::EvalJs(picker_rfh, R"(
    (() => {
      const app = document.querySelector('glic-tab-picker-app');
      const input = app.shadowRoot.querySelector('#searchInput');
      input.focus();
      input.setSelectionRange(0, input.value.length);
      document.execCommand('delete', false);
      for (const ch of 'NoSuchTab') {
        document.execCommand('insertText', false, ch);
      }
      return true;
    })()
  )"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        return !!app.shadowRoot.querySelector('#emptyState');
      })()
    )") == true;
  }));

  ASSERT_EQ(true, content::EvalJs(picker_rfh, R"(
    (() => {
      const app = document.querySelector('glic-tab-picker-app');
      const input = app.shadowRoot.querySelector('#searchInput');
      input.focus();
      input.setSelectionRange(0, input.value.length);
      document.execCommand('delete', false);
      return input.value === '';
    })()
  )"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      document.querySelector('glic-tab-picker-app')
          .shadowRoot.querySelectorAll('.tab-row').length === 3
    )") == true;
  }));

  // Pin Tab A (Window 1) and Tab C (Window 2) directly inside tab_picker.html
  // using trusted activation.
  ClickTabRowWithTrustedKey(picker_rfh, tab_a_id);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, content::JsReplace(R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        const rowA = app.shadowRoot.querySelector(
            '.tab-row[data-tab-id="' + $1 + '"]');
        return rowA?.getAttribute('aria-checked') === 'true';
      })()
    )",
                                                          tab_a_id)) == true;
  }));
  ClickTabRowWithTrustedKey(picker_rfh, tab_c_id);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh,
                           content::JsReplace(R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        const menu = app.shadowRoot.querySelector('#tabMenu');
        const pill = app.shadowRoot.querySelector('#pinnedCountPill');
        const srLabel = app.shadowRoot.querySelector('#pinnedCountSrLabel');
        const rowA = app.shadowRoot.querySelector(
            '.tab-row[data-tab-id="' + $1 + '"]');
        const rowC = app.shadowRoot.querySelector(
            '.tab-row[data-tab-id="' + $2 + '"]');
        return menu.open &&
            menu.getDialog().hasAttribute('unbounded') &&
            pill?.textContent?.trim() === '2' &&
            pill?.getAttribute('aria-hidden') === 'true' &&
            (srLabel?.textContent?.includes('2') ?? false) &&
            rowA?.getAttribute('aria-checked') === 'true' &&
            rowC?.getAttribute('aria-checked') === 'true';
      })()
    )",
                                              tab_a_id, tab_c_id)) == true;
  }));

  // Verify parent Gemini Web tab received `onPinnedTabsChanged` over the port!
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(gemini_tab->GetContents(),
                           content::JsReplace(R"(
      window.__pinnedTabIds.length === 2 &&
          window.__pinnedTabIds.includes($1) &&
          window.__pinnedTabIds.includes($2)
    )",
                                              tab_a_id, tab_c_id)) == true;
  }));

  // Verify `TabUnderlineView` lights up on pinned `tab_a` while Side Panel is
  // closed and `browser()` is active!
  glic::GlicWebDocumentSession* session =
      glic::GlicWebDocumentSession::GetForCurrentDocument(
          gemini_tab->GetContents()->GetPrimaryMainFrame());
  ASSERT_TRUE(session && session->IsAttached());
#if !BUILDFLAG(IS_ANDROID)
  BrowserActiveStateManager::From(browser())->DidBecomeActive();
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view);
  views::View* anchor_view =
      browser_view->tab_strip_view()->GetTabAnchorView(tab_a->GetHandle());
  ASSERT_TRUE(anchor_view);
  auto* underline_view = views::AsViewClass<glic::TabUnderlineView>(
      anchor_view->GetViewByElementId(
          glic::TabUnderlineView::kGlicTabUnderlineElementId));
  ASSERT_TRUE(underline_view);
  EXPECT_TRUE(underline_view->GetVisible());
#endif

  // Unpin Tab A via a second trusted activation in tab_picker.html and verify
  // sync with `onPinnedTabsChanged` and `TabUnderlineView`!
  ClickTabRowWithTrustedKey(picker_rfh, tab_a_id);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(
               gemini_tab->GetContents(),
               content::JsReplace("window.__pinnedTabIds.length === 1 && "
                                  "window.__pinnedTabIds[0] === $1",
                                  tab_c_id)) == true;
  }));
#if !BUILDFLAG(IS_ANDROID)
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !underline_view->GetVisible(); }));
#endif

  // Switch Gemini web tab in-place to "conv-other" and verify `tab_picker.html`
  // updates live to reflect `[Tab B]`!
  EXPECT_THAT(SendExternalMessage(gemini_tab->GetContents(),
                                  "glicPrivate.switchConversation",
                                  R"({"conversationId":"conv-other"})")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, content::JsReplace(R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        const pill = app.shadowRoot.querySelector('#pinnedCountPill');
        const rowA = app.shadowRoot.querySelector(
            '.tab-row[data-tab-id="' + $1 + '"]');
        const rowB = app.shadowRoot.querySelector(
            '.tab-row[data-tab-id="' + $2 + '"]');
        const rowC = app.shadowRoot.querySelector(
            '.tab-row[data-tab-id="' + $3 + '"]');
        return pill?.textContent?.trim() === '1' &&
            rowA?.getAttribute('aria-checked') === 'false' &&
            rowB?.getAttribute('aria-checked') === 'true' &&
            rowC?.getAttribute('aria-checked') === 'false';
      })()
    )",
                                                          tab_a_id, tab_b_id,
                                                          tab_c_id)) == true;
  }));

  // Detach the bound session while `tab_picker.html` stays mounted, then
  // re-attach via `switchConversation` ("conv-picker" has `[Tab C]`, or an
  // empty `"conv-empty-reattach"` conversation) and verify both
  // `onPinnedTabsChanged` (including empty list) and `onPinCandidatesChanged`
  // recover without remounting the iframe!
  ASSERT_TRUE(session->IsAttached());
  session->Detach();
  EXPECT_THAT(SendExternalMessage(gemini_tab->GetContents(),
                                  "glicPrivate.switchConversation",
                                  R"({"conversationId":"conv-empty-reattach"})")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        return !app.shadowRoot.querySelector('#pinnedCountPill') &&
            app.pinnedTabs.length === 0;
      })()
    )") == true;
  }));

  tabs::TabInterface* tab_d = OpenNewTab(AlphaUrl());
  ASSERT_TRUE(tab_d);
  // Opening `tab_d` activated it and hid `gemini_tab`, which dismisses the
  // menu via IOv2 and defers candidate refreshes while closed. Wait for the
  // menu to finish closing before re-activating `gemini_tab` and reopening.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh,
                           "!document.querySelector('glic-tab-picker-app')"
                           "?.shadowRoot?.querySelector('#tabMenu')?.open",
                           content::EXECUTE_SCRIPT_NO_USER_GESTURE) == true;
  }));
  ActivateTabHandle(gemini_tab->GetHandle());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh,
                           "document.querySelector('glic-tab-picker-app')"
                           ".isTriggerVisibleForTesting()",
                           content::EXECUTE_SCRIPT_NO_USER_GESTURE) == true;
  }));
  OpenPickerMenuWithTrustedKey(picker_rfh);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        return !!app.shadowRoot.querySelector('#tabMenu')?.open &&
            app.shadowRoot.querySelectorAll('.tab-row').length === 4;
      })()
    )") == true;
  }));

  // Verify keyboard navigation inside the open menu: ArrowDown from
  // `#searchInput` focuses the first `.tab-row`, ArrowUp returns to
  // `#searchInput`, and Escape closes the menu and restores trigger focus.
  FocusPickerElement(picker_rfh,
                     "document.querySelector('glic-tab-picker-app')"
                     ".shadowRoot.querySelector('#searchInput').focus();");
  SendTrustedKeyToPicker(picker_rfh, ui::DomKey::ARROW_DOWN,
                         ui::DomCode::ARROW_DOWN, ui::VKEY_DOWN);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        const firstRow = app.shadowRoot.querySelector('.tab-row');
        return !!firstRow && app.shadowRoot.activeElement === firstRow;
      })()
    )") == true;
  }));
  SendTrustedKeyToPicker(picker_rfh, ui::DomKey::ARROW_UP,
                         ui::DomCode::ARROW_UP, ui::VKEY_UP);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      document.querySelector('glic-tab-picker-app')
          .shadowRoot.activeElement?.id === 'searchInput'
    )") == true;
  }));
  SendTrustedKeyToPicker(picker_rfh, ui::DomKey::ESCAPE, ui::DomCode::ESCAPE,
                         ui::VKEY_ESCAPE);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        return !app.shadowRoot.querySelector('#tabMenu').open &&
            app.shadowRoot.activeElement?.id === 'shareTabsTrigger';
      })()
    )") == true;
  }));

  // Closing `#tabMenu` immediately removes `onPinCandidatesChanged` and tears
  // down candidate observers while the trigger stays mounted and collapsed.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !event_router->HasCandidateObserverForTesting(); }));

  // Re-open `#tabMenu`, verify observers re-attach, then unmount
  // `tab_picker.html` while open and verify teardown happens without
  // navigating the parent Gemini SPA.
  OpenPickerMenuWithTrustedKey(picker_rfh);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return event_router->HasCandidateObserverForTesting(); }));
  ASSERT_TRUE(content::ExecJs(gemini_tab->GetContents(),
                              "window.unmountPickerIframe();"));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !event_router->HasCandidateObserverForTesting(); }));
}

// Verifies Glic tab shareability and PageContextEligibility parity in
// `getPinCandidates`, `pinTabs`, and live `onPinCandidatesChanged`:
// `disable_context_sharing_list` and `PageContextEligibilityHelper`
// (`ineligible.example.com`) are excluded from candidates and rejected by
// `pinTabs`, and navigating a live tab between eligible and ineligible URLs
// updates the open `tab_picker.html` menu automatically via
// `onPinCandidatesChanged`.
IN_PROC_BROWSER_TEST_F(
    GlicExtensionTabPickerIframeModeBrowserTest,
    CandidateEligibilityParityAndLiveOnPinCandidatesChanged) {
  tabs::TabInterface* dynamic_tab = GetActiveTab();
  ASSERT_TRUE(dynamic_tab);
  ASSERT_TRUE(NavigateToURL(dynamic_tab->GetContents(), AlphaUrl()));

  tabs::TabInterface* denylist_host_tab =
      OpenNewTab(GURL("https://blocked-denylist.example.com/test_doc"));
  tabs::TabInterface* denylist_path_tab =
      OpenNewTab(GURL("https://example.com/forbidden-context/test_doc"));
  tabs::TabInterface* pce_ineligible_tab =
      OpenNewTab(GURL("https://ineligible.example.com/test_doc"));
  tabs::TabInterface* unicode_tab =
      OpenNewTab(GURL("https://alpha.example.com/unicode.html"));
  ASSERT_TRUE(denylist_host_tab && denylist_path_tab && pce_ineligible_tab &&
              unicode_tab);

  tabs::TabInterface* sibling_gemini_tab = OpenNewTab(GeminiHostUrl());
  ASSERT_TRUE(sibling_gemini_tab);
  SetupGeminiHostTab(sibling_gemini_tab->GetContents(), "conv-elig-picker");

  tabs::TabInterface* gemini_tab = OpenNewTab(GeminiHostUrl());
  ASSERT_TRUE(gemini_tab);
  SetupGeminiHostTab(gemini_tab->GetContents(), "conv-elig-picker");

  const GURL picker_url(
      base::StringPrintf("chrome-extension://%s/tab_picker.html?cs=1",
                         extension_misc::kGlicExtensionId));
  ASSERT_TRUE(content::ExecJs(
      gemini_tab->GetContents(),
      content::JsReplace("window.mountPickerIframe('picker-elig', $1);",
                         picker_url.spec())));

  content::RenderFrameHost* picker_rfh =
      WaitForConnectedPickerSubframe(gemini_tab->GetContents(), "cs=1");
  ASSERT_NE(picker_rfh, nullptr);

  OpenPickerMenuWithTrustedKey(picker_rfh);

  const std::string dynamic_tab_id =
      base::NumberToString(dynamic_tab->GetHandle().raw_value());
  const std::string unicode_tab_id =
      base::NumberToString(unicode_tab->GetHandle().raw_value());
  const std::string denylist_id =
      base::NumberToString(denylist_host_tab->GetHandle().raw_value());
  const std::string denylist_path_id =
      base::NumberToString(denylist_path_tab->GetHandle().raw_value());
  const std::string pce_ineligible_id =
      base::NumberToString(pce_ineligible_tab->GetHandle().raw_value());
  const std::string sibling_gemini_id =
      base::NumberToString(sibling_gemini_tab->GetHandle().raw_value());
  const std::string gemini_tab_id =
      base::NumberToString(gemini_tab->GetHandle().raw_value());

  // Only `dynamic_tab` ("Alpha Spec") and `unicode_tab` ("Übersicht Report")
  // are eligible! All blocked tabs (denylist host/path,
  // `PageContextEligibilityHelper::kNotEligible`, `sibling_gemini_tab` bound to
  // the same conversation) + host tab are excluded.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, content::JsReplace(R"(
      (() => {
        const ids = Array.from(
            document.querySelector('glic-tab-picker-app')
                .shadowRoot.querySelectorAll('.tab-row'))
            .map((r) => r.dataset.tabId);
        return ids.length === 2 && ids.includes($1) && ids.includes($2);
      })()
    )",
                                                          dynamic_tab_id,
                                                          unicode_tab_id)) ==
           true;
  }));

  // Direct `pinTabs` calls from `tab_picker.html` for ineligible, denylisted,
  // sibling-Gemini, or host tabs return `false` and leave
  // `GetPinnedTabs().empty()`.
  const std::string doc_id =
      ExtensionApiFrameIdMap::GetDocumentId(
          gemini_tab->GetContents()->GetPrimaryMainFrame())
          .ToString();
  EXPECT_EQ(false, content::EvalJs(
                       picker_rfh,
                       base::StringPrintf(
                           "chrome.glicPrivate.pinTabs('%s', "
                           "['%s','%s','%s','%s','%s'])",
                           doc_id.c_str(), denylist_id.c_str(),
                           denylist_path_id.c_str(), pce_ineligible_id.c_str(),
                           sibling_gemini_id.c_str(), gemini_tab_id.c_str())));
  glic::GlicInstance* instance =
      coordinator()->GetInstanceForConversationId("conv-elig-picker");
  ASSERT_TRUE(instance);
  EXPECT_TRUE(instance->GetSharingManager()->GetPinnedTabs().empty());

  // Verify non-ASCII Unicode case-insensitive search ("übersicht" matches
  // "Übersicht Report") in `getPinCandidates`!
  EXPECT_EQ(unicode_tab_id,
            content::EvalJs(picker_rfh, content::JsReplace(R"(
        (async () => {
          const snap = await chrome.glicPrivate.getPinCandidates(
              $1, {query: '\u00fcbersicht'});
          const ids = snap.windows.flatMap((w) => w.tabs.map((t) => t.tabId));
          return ids.join(',');
        })()
      )",
                                                           doc_id)));

  // Verify `maxSelectableTabs` does NOT double-count a pinned
  // `chrome://newtab/` tab (excluded from candidate rows, yet included in
  // `getPinnedTabs`), and properly disables unpinned rows only once
  // `pinnedTabs.length` reaches `maxSelectableTabs`!
  tabs::TabInterface* ntp_tab = OpenNewTab(GURL(chrome::kChromeUINewTabURL));
  ASSERT_TRUE(ntp_tab);
  ActivateTabHandle(gemini_tab->GetHandle());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh,
                           "document.querySelector('glic-tab-picker-app')"
                           ".isTriggerVisibleForTesting()",
                           content::EXECUTE_SCRIPT_NO_USER_GESTURE) == true;
  }));
  OpenPickerMenuWithTrustedKey(picker_rfh);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh,
                           "!!document.querySelector('glic-tab-picker-app')"
                           "?.shadowRoot?.querySelector('#tabMenu')?.open",
                           content::EXECUTE_SCRIPT_NO_USER_GESTURE) == true;
  }));
  glic::GlicWebDocumentSession* elig_session =
      glic::GlicWebDocumentSession::GetForCurrentDocument(
          gemini_tab->GetContents()->GetPrimaryMainFrame());
  ASSERT_TRUE(elig_session && elig_session->sharing_manager());
  static_cast<glic::GlicSharingManagerInternal*>(
      elig_session->sharing_manager())
      ->SetMaxPinnedTabs(2);
  ASSERT_TRUE(elig_session->sharing_manager()->PinTabs(
      {ntp_tab->GetHandle()}, glic::GlicPinTrigger::kTabPicker));

  // With 1/2 tabs pinned (`ntp_tab`), `maxSelectableTabs` must stay `2` and
  // both `dynamic_tab` and `unicode_tab` rows must remain enabled!
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, content::JsReplace(R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        const rowDyn = app.shadowRoot.querySelector(
            '.tab-row[data-tab-id="' + $1 + '"]');
        const rowUni = app.shadowRoot.querySelector(
            '.tab-row[data-tab-id="' + $2 + '"]');
        return app.pinnedTabs.length === 1 &&
            app.maxSelectableTabs_ === 2 &&
            !!rowDyn && !rowDyn.disabled &&
            rowDyn.getAttribute('aria-disabled') === 'false' &&
            !!rowUni && !rowUni.disabled &&
            rowUni.getAttribute('aria-disabled') === 'false';
      })()
    )",
                                                          dynamic_tab_id,
                                                          unicode_tab_id)) ==
           true;
  }));

  // Pinning `unicode_tab` brings total pins to 2/2, marking unpinned
  // `dynamic_tab` `aria-disabled="true"` (still keyboard-focusable, with
  // `aria-describedby="maxTabsLimitHint"`) while leaving pinned `unicode_tab`
  // enabled so it can be unpinned!
  ASSERT_TRUE(elig_session->sharing_manager()->PinTabs(
      {unicode_tab->GetHandle()}, glic::GlicPinTrigger::kTabPicker));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, content::JsReplace(R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        const rowDyn = app.shadowRoot.querySelector(
            '.tab-row[data-tab-id="' + $1 + '"]');
        const rowUni = app.shadowRoot.querySelector(
            '.tab-row[data-tab-id="' + $2 + '"]');
        return app.pinnedTabs.length === 2 &&
            !!rowDyn && !rowDyn.disabled &&
            rowDyn.getAttribute('aria-disabled') === 'true' &&
            rowDyn.getAttribute('aria-describedby') === 'maxTabsLimitHint' &&
            !!rowUni && !rowUni.disabled &&
            rowUni.getAttribute('aria-disabled') === 'false';
      })()
    )",
                                                          dynamic_tab_id,
                                                          unicode_tab_id)) ==
           true;
  }));
  // Activating an `aria-disabled="true"` row must NOT pin it. Wait for the
  // trusted click to be delivered and round-trip `getPinnedTabs` before
  // asserting no pin occurred.
  ASSERT_TRUE(content::ExecJs(picker_rfh, content::JsReplace(
                                              R"(
            (() => {
              const app = document.querySelector('glic-tab-picker-app');
              const row = app.shadowRoot.querySelector(
                  '.tab-row[data-tab-id="' + $1 + '"]');
              window.__disabledRowClicked = new Promise((resolve) => {
                row.addEventListener('click', () => resolve(true),
                    {once: true});
              });
            })()
          )",
                                              dynamic_tab_id)));
  ClickTabRowWithTrustedKey(picker_rfh, dynamic_tab_id);
  ASSERT_EQ(true, content::EvalJs(picker_rfh, R"(
    (async () => {
      await window.__disabledRowClicked;
      const app = document.querySelector('glic-tab-picker-app');
      const docId = app.getEmbedderDocumentIdForTesting();
      await chrome.glicPrivate.getPinnedTabs(docId);
      return true;
    })()
  )"));
  EXPECT_FALSE(
      elig_session->sharing_manager()->IsTabPinned(dynamic_tab->GetHandle()));
  elig_session->UnpinAllTabs(glic::GlicUnpinTrigger::kWebClientUnknown);
  static_cast<glic::GlicSharingManagerInternal*>(
      elig_session->sharing_manager())
      ->SetMaxPinnedTabs(5);

  // Navigate `dynamic_tab` to an ineligible URL -> `onPinCandidatesChanged`
  // removes it live so only `unicode_tab` remains!
  ASSERT_TRUE(
      NavigateToURL(dynamic_tab->GetContents(),
                    GURL("https://ineligible.example.com/test_doc?nav=1")));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, content::JsReplace(R"(
      (() => {
        const rows = document.querySelector('glic-tab-picker-app')
            .shadowRoot.querySelectorAll('.tab-row');
        return rows.length === 1 && rows[0].dataset.tabId === $1;
      })()
    )",
                                                          unicode_tab_id)) ==
           true;
  }));

  // Navigate `dynamic_tab` back to `BetaUrl()` -> `onPinCandidatesChanged`
  // brings it right back!
  ASSERT_TRUE(NavigateToURL(dynamic_tab->GetContents(), BetaUrl()));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, content::JsReplace(R"(
      (() => {
        const row = document.querySelector('glic-tab-picker-app')
            .shadowRoot.querySelector('.tab-row[data-tab-id="' + $1 + '"]');
        return !!row &&
            row.querySelector('.tab-title')?.textContent?.trim() ===
                'Beta Notes';
      })()
    )",
                                                          dynamic_tab_id)) ==
           true;
  }));

  // Switching conversations while the iframe picker is open must rebind the
  // session's `GlicPinCandidateProvider` subscription so live candidate
  // updates continue flowing.
  ASSERT_THAT(SendExternalMessage(gemini_tab->GetContents(),
                                  "glicPrivate.switchConversation",
                                  R"({"conversationId":"conv-elig-rebound"})")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));
  ASSERT_TRUE(NavigateToURL(dynamic_tab->GetContents(), GammaUrl()));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, content::JsReplace(R"(
      (() => {
        const row = document.querySelector('glic-tab-picker-app')
            .shadowRoot.querySelector('.tab-row[data-tab-id="' + $1 + '"]');
        return !!row &&
            row.querySelector('.tab-title')?.textContent?.trim() ===
                'Gamma Dashboard';
      })()
    )",
                                                          dynamic_tab_id)) ==
           true;
  }));
}

// Verifies strict capability & sender-frame isolation:
// 1. `background.js` service worker rejects `getEmbedderDocumentId`,
//    `getPinCandidates`, and `pinTabs`, and `onMessageExternal` does NOT proxy
//    them to `gemini.google.com`.
// 2. A top-level `chrome-extension://<id>/tab_picker.html` tab rejects all 3.
// 3. A `tab_picker.html` subframe in Gemini Tab 1 cannot query or pin on
//    Gemini Tab 2's `documentId`.
IN_PROC_BROWSER_TEST_F(
    GlicExtensionTabPickerIframeModeBrowserTest,
    RejectsBackgroundWorkerTopLevelTabAndCrossDocumentCalls) {
  tabs::TabInterface* tab_a = GetActiveTab();
  ASSERT_TRUE(tab_a);
  ASSERT_TRUE(NavigateToURL(tab_a->GetContents(), AlphaUrl()));
  const std::string tab_a_id =
      base::NumberToString(tab_a->GetHandle().raw_value());

  tabs::TabInterface* gemini_tab_1 = OpenNewTab(GeminiHostUrl());
  tabs::TabInterface* gemini_tab_2 = OpenNewTab(GeminiHostUrl());
  ASSERT_TRUE(gemini_tab_1 && gemini_tab_2);
  SetupGeminiHostTab(gemini_tab_1->GetContents(), "conv-iso-1");
  SetupGeminiHostTab(gemini_tab_2->GetContents(), "conv-iso-2");

  const std::string doc_id_1 =
      ExtensionApiFrameIdMap::GetDocumentId(
          gemini_tab_1->GetContents()->GetPrimaryMainFrame())
          .ToString();
  const std::string doc_id_2 =
      ExtensionApiFrameIdMap::GetDocumentId(
          gemini_tab_2->GetContents()->GetPrimaryMainFrame())
          .ToString();

  // 1a. `gemini.google.com` external messages for iframe-only APIs are not
  // handled by `background.ts`.
  for (const char* msg_type : {"glicPrivate.tabSharing.getEmbedderDocumentId",
                               "glicPrivate.tabSharing.getPinCandidates",
                               "glicPrivate.tabSharing.pinTabs"}) {
    EXPECT_THAT(SendExternalMessage(gemini_tab_1->GetContents(), msg_type, "{}")
                    .ExtractString(),
                testing::HasSubstr("Unhandled message"));
  }

  // 1b. Direct execution inside `background.js` service worker (`sender_rfh ==
  // nullptr`) rejects all 3 C++ functions!
  base::Value sw_res = BackgroundScriptExecutor::ExecuteScript(
      profile(), extension_misc::kGlicExtensionId,
      base::StringPrintf(
          R"((async () => {
            const capture = async (fn) => {
              try {
                await fn();
                return 'unexpected_ok';
              } catch (e) {
                return String(e);
              }
            };
            const r1 = await capture(
                () => chrome.glicPrivate.getEmbedderDocumentId());
            const r2 = await capture(
                () => chrome.glicPrivate.getPinCandidates('%s'));
            const r3 = await capture(
                () => chrome.glicPrivate.pinTabs('%s', ['%s']));
            chrome.test.sendScriptResult([r1, r2, r3].join(' | '));
          })())",
          doc_id_1.c_str(), doc_id_1.c_str(), tab_a_id.c_str()),
      BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
  EXPECT_EQ(sw_res.GetString(),
            "Error: local-invalid-tab-picker-subframe | "
            "Error: local-invalid-tab-picker-subframe | "
            "Error: local-invalid-tab-picker-subframe");

  // 2. Top-level tab navigated to `chrome-extension://<id>/tab_picker.html`
  // fails closed (`isConnectedForTesting() === false`) and rejects all 3 APIs.
  const GURL picker_url(
      base::StringPrintf("chrome-extension://%s/tab_picker.html?cs=0",
                         extension_misc::kGlicExtensionId));
  tabs::TabInterface* top_level_picker = OpenNewTab(picker_url);
  ASSERT_TRUE(top_level_picker);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(top_level_picker->GetContents(), R"(
      !!document.querySelector('glic-tab-picker-app')
          ?.shadowRoot?.querySelector('#shareTabsTrigger')
    )") == true;
  }));
  content::EvalJsResult top_res =
      content::EvalJs(top_level_picker->GetContents(), content::JsReplace(
                                                           R"(
    (async () => {
      const app = document.querySelector('glic-tab-picker-app');
      const capture = async (fn) => {
        try {
          await fn();
          return 'unexpected_ok';
        } catch (e) {
          return String(e);
        }
      };
      return {
        connected: app.isConnectedForTesting(),
        embedderErr: await capture(
            () => chrome.glicPrivate.getEmbedderDocumentId()),
        candidatesErr: await capture(
            () => chrome.glicPrivate.getPinCandidates($1)),
        pinErr: await capture(
            () => chrome.glicPrivate.pinTabs($1, [$2])),
        getPinnedErr: await capture(
            () => chrome.glicPrivate.getPinnedTabs($1)),
        unpinErr: await capture(
            () => chrome.glicPrivate.unpinTabs($1, [$2])),
      };
    })()
  )",
                                                           doc_id_1, tab_a_id));
  ASSERT_TRUE(top_res.is_ok()) << top_res.ExtractError();
  const base::DictValue& top_dict = top_res.ExtractDict();
  EXPECT_EQ(top_dict.FindBool("connected"), std::optional<bool>(false));
  EXPECT_FALSE(content::GetContentClientForTesting()
                   ->browser()
                   ->IsUnboundedElementAllowed(
                       top_level_picker->GetContents()->GetPrimaryMainFrame()));
  EXPECT_TRUE(top_level_picker->GetContents()
                  ->GetPrimaryMainFrame()
                  ->IsRenderFrameLive());
  EXPECT_THAT(top_dict.FindStr("embedderErr"),
              testing::Optional(
                  testing::HasSubstr("local-invalid-tab-picker-subframe")));
  EXPECT_THAT(top_dict.FindStr("candidatesErr"),
              testing::Optional(
                  testing::HasSubstr("local-invalid-tab-picker-subframe")));
  EXPECT_THAT(top_dict.FindStr("pinErr"),
              testing::Optional(
                  testing::HasSubstr("local-invalid-tab-picker-subframe")));
  EXPECT_THAT(top_dict.FindStr("getPinnedErr"),
              testing::Optional(
                  testing::HasSubstr("local-invalid-tab-picker-subframe")));
  EXPECT_THAT(top_dict.FindStr("unpinErr"),
              testing::Optional(
                  testing::HasSubstr("local-invalid-tab-picker-subframe")));

  // 3. Cross-document & SW-only isolation: `tab_picker.html` mounted in
  // `gemini_tab_1` cannot pass `doc_id_2` to `getPinCandidates`, `pinTabs`,
  // `getPinnedTabs`, or `unpinTabs`, and cannot invoke SW-only APIs even on its
  // own `doc_id_1`.
  ActivateTabHandle(gemini_tab_1->GetHandle());
  ASSERT_TRUE(content::ExecJs(
      gemini_tab_1->GetContents(),
      content::JsReplace("window.mountPickerIframe('picker-iso-1', $1);",
                         picker_url.spec())));
  content::RenderFrameHost* picker_1_rfh =
      WaitForConnectedPickerSubframe(gemini_tab_1->GetContents(), "cs=0");
  ASSERT_NE(picker_1_rfh, nullptr);
  EXPECT_TRUE(content::GetContentClientForTesting()
                  ->browser()
                  ->IsUnboundedElementAllowed(picker_1_rfh));

  // Verify `pinTabs` requires a user gesture before running any user-gesture
  // `EvalJs` on `picker_1_rfh`.
  EXPECT_THAT(
      content::EvalJs(
          picker_1_rfh,
          content::JsReplace(
              "(async () => { try { await chrome.glicPrivate"
              ".pinTabs($1, [$2]); return 'unexpected_ok'; } catch (e) {"
              " return String(e); } })()",
              doc_id_1, tab_a_id),
          content::EXECUTE_SCRIPT_NO_USER_GESTURE)
          .ExtractString(),
      testing::HasSubstr("local-missing-user-gesture"));

  content::EvalJsResult cross_doc =
      content::EvalJs(picker_1_rfh, content::JsReplace(
                                        R"(
    (async () => {
      const capture = async (fn) => {
        try {
          await fn();
          return 'unexpected_ok';
        } catch (e) {
          return String(e);
        }
      };
      return {
        candidatesErr: await capture(
            () => chrome.glicPrivate.getPinCandidates($2)),
        pinErr: await capture(
            () => chrome.glicPrivate.pinTabs($2, [$3])),
        getPinnedErr: await capture(
            () => chrome.glicPrivate.getPinnedTabs($2)),
        unpinErr: await capture(
            () => chrome.glicPrivate.unpinTabs($2, [$3])),
        openModalErr: await capture(
            () => chrome.glicPrivate.openPinnedTabPicker($1)),
        faviconErr: await capture(
            () => chrome.glicPrivate.getTabFaviconById($1, $3)),
        unpinAllErr: await capture(
            () => chrome.glicPrivate.unpinAllTabs($1)),
        contextErr: await capture(
            () => chrome.glicPrivate.getContextFromTab($1, $3, {})),
        switchConvErr: await capture(
            () => chrome.glicPrivate.switchConversation(
                $1, {conversationId: 'x'})),
        registerConvErr: await capture(
            () => chrome.glicPrivate.registerConversation(
                $1, {conversationId: 'x'})),
        mqClientIdErr: await capture(
            () => chrome.glicPrivate.getModelQualityClientId($1)),
        uploadCfgErr: await capture(
            () => chrome.glicPrivate.getContextUploadConfig($1)),
        getStateErr: await capture(
            () => chrome.glicPrivate.getState($1)),
        hasConvErr: await capture(
            () => chrome.glicPrivate.hasConversation('x')),
        invokeErr: await capture(
            () => chrome.glicPrivate.invoke(
                {documentId: $1, invocationSource: 'web-continuity'})),
        hasActuationErr: await capture(
            () => chrome.glicPrivate.hasActiveActuationTab('x')),
        activateTabErr: await capture(
            () => chrome.glicPrivate.activateTabWithConversation('x')),
      };
    })()
  )",
                                        doc_id_1, doc_id_2, tab_a_id));
  ASSERT_TRUE(cross_doc.is_ok()) << cross_doc.ExtractError();
  const base::DictValue& cross_dict = cross_doc.ExtractDict();
  EXPECT_THAT(
      cross_dict.FindStr("candidatesErr"),
      testing::Optional(testing::HasSubstr("local-invalid-document-id")));
  EXPECT_THAT(
      cross_dict.FindStr("pinErr"),
      testing::Optional(testing::HasSubstr("local-invalid-document-id")));
  EXPECT_THAT(
      cross_dict.FindStr("getPinnedErr"),
      testing::Optional(testing::HasSubstr("local-invalid-document-id")));
  EXPECT_THAT(
      cross_dict.FindStr("unpinErr"),
      testing::Optional(testing::HasSubstr("local-invalid-document-id")));
  for (const char* key :
       {"openModalErr", "faviconErr", "unpinAllErr", "contextErr",
        "switchConvErr", "registerConvErr", "mqClientIdErr", "uploadCfgErr",
        "getStateErr", "hasConvErr", "invokeErr", "hasActuationErr",
        "activateTabErr"}) {
    SCOPED_TRACE(key);
    EXPECT_THAT(
        cross_dict.FindStr(key),
        testing::Optional(testing::HasSubstr("local-service-worker-required")));
  }

  // 4. `pinTabs` requires an active visible host tab.
  ActivateTabHandle(gemini_tab_2->GetHandle());
  EXPECT_THAT(
      content::EvalJs(
          picker_1_rfh,
          content::JsReplace(
              "(async () => { try { await chrome.glicPrivate"
              ".pinTabs($1, [$2]); return 'unexpected_ok'; } catch (e) {"
              " return String(e); } })()",
              doc_id_1, tab_a_id))
          .ExtractString(),
      testing::HasSubstr("local-no-active-tab"));
}

// Verifies PEPC constrained style token validation & hostile-input clamping
// (`alpha === 1.0`, `WCAG >= 4.5:1`, clamped radii/font sizes/weights,
// sans-serif allowlist, and dynamic `colorScheme` updates).
IN_PROC_BROWSER_TEST_F(GlicExtensionTabPickerIframeModeBrowserTest,
                       PepcConstrainedStyleTokenValidationAndClamping) {
  tabs::TabInterface* tab_a = GetActiveTab();
  ASSERT_TRUE(tab_a);
  ASSERT_TRUE(NavigateToURL(tab_a->GetContents(), AlphaUrl()));

  tabs::TabInterface* gemini_tab = OpenNewTab(GeminiHostUrl());
  ASSERT_TRUE(gemini_tab);
  SetupGeminiHostTab(gemini_tab->GetContents(), "conv-pepc");

  const std::string valid_query =
      "cs=1&bg=%231e2430&fg=%23f0f4ff&tr=18&mr=24&fs=14&fw=500&ff=Google+Sans+"
      "Flex";
  const GURL picker_url(base::StringPrintf(
      "chrome-extension://%s/tab_picker.html?%s",
      extension_misc::kGlicExtensionId, valid_query.c_str()));
  ASSERT_TRUE(content::ExecJs(
      gemini_tab->GetContents(),
      content::JsReplace("window.mountPickerIframe('picker-pepc', $1);",
                         picker_url.spec())));

  content::RenderFrameHost* picker_rfh =
      WaitForConnectedPickerSubframe(gemini_tab->GetContents(), valid_query);
  ASSERT_NE(picker_rfh, nullptr);

  OpenPickerMenuWithTrustedKey(picker_rfh);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      !!document.querySelector('glic-tab-picker-app')
          ?.shadowRoot?.querySelector('#tabMenu')?.open
    )") == true;
  }));

  content::EvalJsResult valid_res = content::EvalJs(picker_rfh, R"(
    (() => {
      const app = document.querySelector('glic-tab-picker-app');
      const trig = app.shadowRoot.querySelector('#shareTabsTrigger');
      const dlg = app.shadowRoot.querySelector('#tabMenu').getDialog();
      const trigCs = getComputedStyle(trig);
      const dlgCs = getComputedStyle(dlg);
      return {
        summary: app.getAppliedStyleSummaryForTesting(),
        trigRadius: trigCs.borderRadius,
        trigColor: trigCs.color,
        trigFontSize: trigCs.fontSize,
        trigFontWeight: trigCs.fontWeight,
        dlgBg: dlgCs.backgroundColor,
        dlgRadius: dlgCs.borderRadius,
      };
    })()
  )");
  ASSERT_TRUE(valid_res.is_ok()) << valid_res.ExtractError();
  const base::DictValue& v = valid_res.ExtractDict();
  const base::DictValue* summary = v.FindDict("summary");
  ASSERT_TRUE(summary);
  EXPECT_EQ(summary->FindBool("colorRejected"), std::optional<bool>(false));
  EXPECT_EQ(summary->FindBool("fontFamilyRejected"),
            std::optional<bool>(false));
  EXPECT_GE(summary->FindDouble("contrastRatio").value_or(0.0), 4.5);
  EXPECT_EQ(v.FindStr("dlgBg"), "rgb(30, 36, 48)");
  EXPECT_EQ(v.FindStr("trigColor"), "rgb(240, 244, 255)");
  EXPECT_EQ(v.FindStr("trigRadius"), "18px");
  EXPECT_EQ(v.FindStr("dlgRadius"), "24px");
  EXPECT_EQ(v.FindStr("trigFontSize"), "14px");
  EXPECT_EQ(v.FindStr("trigFontWeight"), "500");
  EXPECT_THAT(summary->FindStr("fontFamily"),
              testing::Optional(testing::HasSubstr("'Google Sans Flex'")));

  // Hostile postMessage #1: low-contrast colors (#ffffff on #fefefe) +
  // extreme out-of-range geometry + Wingdings.
  ASSERT_TRUE(content::ExecJs(gemini_tab->GetContents(), R"(
    document.getElementById('picker-pepc').contentWindow.postMessage({
      type: 'glic-tab-picker-style',
      style: {
        backgroundColor: '#fefefe',
        color: '#ffffff',
        triggerBorderRadiusPx: 999,
        menuBorderRadiusPx: 2,
        fontSizePx: 3,
        fontWeight: 100,
        fontFamily: 'Wingdings, Zapfino',
      },
    }, '*');
  )"));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      document.querySelector('glic-tab-picker-app')
          .getAppliedStyleSummaryForTesting().colorRejected === true
    )") == true;
  }));

  content::EvalJsResult clamped_low_res = content::EvalJs(picker_rfh, R"(
    (() => {
      const app = document.querySelector('glic-tab-picker-app');
      const trigCs = getComputedStyle(
          app.shadowRoot.querySelector('#shareTabsTrigger'));
      const dlgCs = getComputedStyle(
          app.shadowRoot.querySelector('#tabMenu').getDialog());
      return {
        summary: app.getAppliedStyleSummaryForTesting(),
        trigRadius: trigCs.borderRadius,
        trigFontSize: trigCs.fontSize,
        trigFontWeight: trigCs.fontWeight,
        dlgBg: dlgCs.backgroundColor,
        dlgRadius: dlgCs.borderRadius,
      };
    })()
  )");
  ASSERT_TRUE(clamped_low_res.is_ok()) << clamped_low_res.ExtractError();
  const base::DictValue& cl = clamped_low_res.ExtractDict();
  const base::DictValue* cl_sum = cl.FindDict("summary");
  ASSERT_TRUE(cl_sum);
  EXPECT_EQ(cl_sum->FindBool("colorRejected"), std::optional<bool>(true));
  EXPECT_EQ(cl_sum->FindBool("fontFamilyRejected"), std::optional<bool>(true));
  EXPECT_EQ(cl.FindStr("dlgBg"), "rgb(31, 31, 31)");
  EXPECT_EQ(cl.FindStr("trigRadius"), "24px");
  EXPECT_EQ(cl.FindStr("dlgRadius"), "8px");
  EXPECT_EQ(cl.FindStr("trigFontSize"), "12px");
  EXPECT_EQ(cl.FindStr("trigFontWeight"), "400");
  EXPECT_EQ(cl_sum->FindStr("fontFamily"), "Roboto, Arial, sans-serif");

  // Hostile postMessage #2: translucent camouflaged background (alpha < 1.0) +
  // oversized font fs=48 + excessive weight fw=900.
  ASSERT_TRUE(content::ExecJs(gemini_tab->GetContents(), R"(
    document.getElementById('picker-pepc').contentWindow.postMessage({
      type: 'glic-tab-picker-style',
      style: {
        backgroundColor: 'rgba(255, 255, 255, 0.2)',
        color: '#000000',
        fontSizePx: 48,
        fontWeight: 900,
      },
    }, '*');
  )"));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      document.querySelector('glic-tab-picker-app')
          .getAppliedStyleSummaryForTesting().fontSizePx === 16
    )") == true;
  }));

  content::EvalJsResult clamped_high_res = content::EvalJs(picker_rfh, R"(
    (() => {
      const app = document.querySelector('glic-tab-picker-app');
      const trigCs = getComputedStyle(
          app.shadowRoot.querySelector('#shareTabsTrigger'));
      const dlgCs = getComputedStyle(
          app.shadowRoot.querySelector('#tabMenu').getDialog());
      return {
        summary: app.getAppliedStyleSummaryForTesting(),
        trigFontSize: trigCs.fontSize,
        trigFontWeight: trigCs.fontWeight,
        dlgBg: dlgCs.backgroundColor,
      };
    })()
  )");
  ASSERT_TRUE(clamped_high_res.is_ok()) << clamped_high_res.ExtractError();
  const base::DictValue& ch = clamped_high_res.ExtractDict();
  const base::DictValue* ch_sum = ch.FindDict("summary");
  ASSERT_TRUE(ch_sum);
  EXPECT_EQ(ch_sum->FindBool("colorRejected"), std::optional<bool>(true));
  EXPECT_EQ(ch.FindStr("dlgBg"), "rgb(31, 31, 31)");
  EXPECT_EQ(ch.FindStr("trigFontSize"), "16px");
  EXPECT_EQ(ch.FindStr("trigFontWeight"), "600");

  // Switch colorScheme ('dark' -> 'light') dynamically via postMessage.
  ASSERT_TRUE(content::ExecJs(gemini_tab->GetContents(), R"(
    const ifr = document.getElementById('picker-pepc');
    ifr.style.colorScheme = 'light';
    ifr.contentWindow.postMessage({
      type: 'glic-tab-picker-style',
      style: { colorScheme: 'light' },
    }, '*');
  )"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        const dlg = app.shadowRoot.querySelector('#tabMenu').getDialog();
        return !app.darkMode &&
            !document.documentElement.hasAttribute('dark-mode') &&
            getComputedStyle(dlg).backgroundColor === 'rgb(255, 255, 255)';
      })()
    )") == true;
  }));

  // Apply a dark custom palette while host `colorScheme` is `'light'`: verify
  // `<html dark-mode>` stays `false` (preserving Blink OOPIF canvas
  // transparency against `<iframe style="color-scheme: light">`), and a
  // subsequent `postMessage` omitting `colorScheme` falls back to `'light'`
  // (`rgb(255, 255, 255)`) rather than drifting to dark mode!
  ASSERT_TRUE(content::ExecJs(gemini_tab->GetContents(), R"(
    document.getElementById('picker-pepc').contentWindow.postMessage({
      type: 'glic-tab-picker-style',
      style: {
        colorScheme: 'light',
        backgroundColor: '#1e2430',
        color: '#f0f4ff',
      },
    }, '*');
  )"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        const dlg = app.shadowRoot.querySelector('#tabMenu').getDialog();
        return app.darkMode &&
            !document.documentElement.hasAttribute('dark-mode') &&
            getComputedStyle(dlg).backgroundColor === 'rgb(30, 36, 48)';
      })()
    )") == true;
  }));

  ASSERT_TRUE(content::ExecJs(gemini_tab->GetContents(), R"(
    document.getElementById('picker-pepc').contentWindow.postMessage({
      type: 'glic-tab-picker-style',
      style: { backgroundColor: 'transparent' },
    }, '*');
  )"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        const dlg = app.shadowRoot.querySelector('#tabMenu').getDialog();
        return !app.darkMode &&
            !document.documentElement.hasAttribute('dark-mode') &&
            app.getAppliedStyleSummaryForTesting().colorRejected &&
            getComputedStyle(dlg).backgroundColor === 'rgb(255, 255, 255)';
      })()
    )") == true;
  }));

  // Negative postMessage checks: messages from non-top sources (self or a
  // sibling non-Gemini iframe) must be ignored without mutating applied styles.
  ASSERT_EQ(true, content::EvalJs(picker_rfh, R"(
    (() => {
      window.postMessage({
        type: 'glic-tab-picker-style',
        style: {
          colorScheme: 'dark',
          backgroundColor: '#1e2430',
          color: '#f0f4ff',
          fontSizePx: 15,
        },
      }, '*');
      return true;
    })()
  )"));
  ASSERT_EQ(true, content::EvalJs(gemini_tab->GetContents(), R"(
    (async () => {
      const sibling = document.createElement('iframe');
      sibling.src = 'https://example.com/test_doc';
      const loaded = new Promise((r) => { sibling.onload = r; });
      document.body.appendChild(sibling);
      await loaded;
      return true;
    })()
  )"));
  content::RenderFrameHost* sibling_rfh =
      content::FrameMatchingPredicateOrNullptr(
          gemini_tab->GetContents()->GetPrimaryPage(),
          base::BindRepeating([](content::RenderFrameHost* rfh) {
            return rfh->GetLastCommittedURL().host() == "example.com";
          }));
  ASSERT_NE(sibling_rfh, nullptr);
  // Install a one-shot message listener in `picker_rfh` BEFORE `sibling_rfh`
  // posts so we deterministically wait for cross-process message receipt.
  ASSERT_TRUE(content::ExecJs(picker_rfh, R"(
    (() => {
      window.__nonGeminiMsgReceived = new Promise((resolve) => {
        const onMsg = (e) => {
          if (e.data && e.data.type === 'glic-tab-picker-style') {
            window.removeEventListener('message', onMsg);
            resolve(e.origin);
          }
        };
        window.addEventListener('message', onMsg);
      });
    })();
  )"));
  ASSERT_EQ(true, content::EvalJs(sibling_rfh, R"(
    (() => {
      for (let i = 0; i < window.parent.frames.length; ++i) {
        const f = window.parent.frames[i];
        if (f !== window) {
          f.postMessage({
            type: 'glic-tab-picker-style',
            style: {
              colorScheme: 'dark',
              backgroundColor: '#1e2430',
              color: '#f0f4ff',
              fontSizePx: 15,
            },
          }, '*');
        }
      }
      return true;
    })()
  )"));
  // Wait for cross-process `postMessage` delivery and verify styles are still
  // unchanged (`fontSizePx === 13`, `!darkMode`, light surface).
  EXPECT_EQ(true, content::EvalJs(picker_rfh, R"(
    (async () => {
      const origin = await window.__nonGeminiMsgReceived;
      const app = document.querySelector('glic-tab-picker-app');
      await app.updateComplete;
      const s = app.getAppliedStyleSummaryForTesting();
      return origin.includes('example.com') &&
          !app.darkMode && s.fontSizePx === 13 &&
          s.backgroundColor === 'rgb(255, 255, 255)';
    })()
  )"));
}

// Verifies IOv2 clickjacking defenses in `tab_picker.html`:
// 1. Untrusted synthetic `.click()` cannot open `#tabMenu` or pin tabs.
// 2. Trusted activations during the default 500ms PEPC settling window are
//    dropped.
// 3. Setting `opacity: 0` or covering the iframe with a decoy overlay marks
//    the trigger non-visible via IOv2 and prevents opening `#tabMenu` or
//    pinning tabs (and dismisses an already-open menu).
IN_PROC_BROWSER_TEST_F(
    GlicExtensionTabPickerIframeModeBrowserTest,
    ClickjackingOcclusionOpacityAndSettlingWindowPreventPinning) {
  tabs::TabInterface* tab_a = GetActiveTab();
  ASSERT_TRUE(tab_a);
  ASSERT_TRUE(NavigateToURL(tab_a->GetContents(), AlphaUrl()));
  const std::string tab_a_id =
      base::NumberToString(tab_a->GetHandle().raw_value());

  tabs::TabInterface* gemini_tab = OpenNewTab(GeminiHostUrl());
  ASSERT_TRUE(gemini_tab);
  SetupGeminiHostTab(gemini_tab->GetContents(), "conv-clickjack");
  glic::GlicInstance* instance =
      coordinator()->GetInstanceForConversationId("conv-clickjack");
  ASSERT_TRUE(instance);

  const GURL picker_url(
      base::StringPrintf("chrome-extension://%s/tab_picker.html?cs=0",
                         extension_misc::kGlicExtensionId));
  ASSERT_TRUE(content::ExecJs(
      gemini_tab->GetContents(),
      content::JsReplace("window.mountPickerIframe('picker-cj', $1);",
                         picker_url.spec())));

  // Keep the real 500ms settling window active initially.
  content::RenderFrameHost* picker_rfh = WaitForConnectedPickerSubframe(
      gemini_tab->GetContents(), "cs=0", /*bypass_settling_window=*/false);
  ASSERT_NE(picker_rfh, nullptr);

  // 1. Untrusted synthetic `.click()` is ignored even if settling completes.
  ASSERT_EQ(true, content::EvalJs(picker_rfh, R"(
    (async () => {
      const app = document.querySelector('glic-tab-picker-app');
      app.shadowRoot.querySelector('#shareTabsTrigger').click();
      await app.updateComplete;
      return !app.shadowRoot.querySelector('#tabMenu').open;
    })()
  )"));

  auto arm_trigger_keydown_wait = [&]() {
    ASSERT_TRUE(content::ExecJs(picker_rfh, R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        const trig = app.shadowRoot.querySelector('#shareTabsTrigger');
        window.__triggerKeydownHandled = new Promise((resolve) => {
          trig.addEventListener('keydown', () => resolve(true), {once: true});
        });
      })()
    )"));
  };
  auto assert_menu_stayed_closed_after_keydown = [&]() {
    EXPECT_EQ(false, content::EvalJs(picker_rfh, R"(
      (async () => {
        await window.__triggerKeydownHandled;
        await new Promise((r) => requestAnimationFrame(() =>
            requestAnimationFrame(r)));
        const app = document.querySelector('glic-tab-picker-app');
        await app.updateComplete;
        return app.shadowRoot.querySelector('#tabMenu').open;
      })()
    )"));
  };

  // 2. Raise settling window to 60s so we deterministically verify clicks
  //    inside the PEPC settling window are dropped even with trusted input.
  ASSERT_TRUE(content::ExecJs(picker_rfh,
                              "document.querySelector('glic-tab-picker-app')"
                              ".setMinVisibilityDurationForTesting(60000);"));
  arm_trigger_keydown_wait();
  OpenPickerMenuWithTrustedKey(picker_rfh);
  assert_menu_stayed_closed_after_keydown();

  // Lower settling window to 0 now that we've tested settling enforcement, and
  // confirm trusted activation opens the menu when unobscured.
  ASSERT_TRUE(content::ExecJs(picker_rfh,
                              "document.querySelector('glic-tab-picker-app')"
                              ".setMinVisibilityDurationForTesting(0);"));
  content::WaitForHitTestData(picker_rfh);
  OpenPickerMenuWithTrustedKey(picker_rfh);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        return !!app.shadowRoot.querySelector('#tabMenu')?.open &&
            app.shadowRoot.querySelectorAll('.tab-row').length === 1;
      })()
    )") == true;
  }));

  // 2b. Verify `.tab-row` rejects both untrusted synthetic `.click()` and
  //     trusted clicks inside the menu settling window.
  ASSERT_EQ(true, content::EvalJs(picker_rfh, R"(
    (async () => {
      const app = document.querySelector('glic-tab-picker-app');
      app.shadowRoot.querySelector('.tab-row').click();
      const docId = app.getEmbedderDocumentIdForTesting();
      const pinned = await chrome.glicPrivate.getPinnedTabs(docId);
      return pinned.length === 0;
    })()
  )"));
  EXPECT_TRUE(instance->GetSharingManager()->GetPinnedTabs().empty());

  ASSERT_TRUE(content::ExecJs(picker_rfh, content::JsReplace(
                                              R"(
            (() => {
              const app = document.querySelector('glic-tab-picker-app');
              app.setMinVisibilityDurationForTesting(60000);
              const row = app.shadowRoot.querySelector(
                  '.tab-row[data-tab-id="' + $1 + '"]');
              window.__rowClickHandled = new Promise((resolve) => {
                row.addEventListener('click', () => resolve(true),
                    {once: true});
              });
            })()
          )",
                                              tab_a_id)));
  ClickTabRowWithTrustedKey(picker_rfh, tab_a_id);
  ASSERT_EQ(true, content::EvalJs(picker_rfh, R"(
    (async () => {
      await window.__rowClickHandled;
      const app = document.querySelector('glic-tab-picker-app');
      const docId = app.getEmbedderDocumentIdForTesting();
      const pinned = await chrome.glicPrivate.getPinnedTabs(docId);
      app.setMinVisibilityDurationForTesting(0);
      return pinned.length === 0;
    })()
  )"));
  EXPECT_TRUE(instance->GetSharingManager()->GetPinnedTabs().empty());

  // 3. Setting `opacity: 0` on the host iframe triggers IOv2 `isVisible=false`,
  //    closes the open menu, and prevents reopening or pinning.
  ASSERT_TRUE(content::ExecJs(
      gemini_tab->GetContents(),
      "document.getElementById('picker-cj').style.opacity = '0';"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        return !app.isTriggerVisibleForTesting() &&
            !app.shadowRoot.querySelector('#tabMenu').open;
      })()
    )") == true;
  }));
  arm_trigger_keydown_wait();
  OpenPickerMenuWithTrustedKey(picker_rfh);
  assert_menu_stayed_closed_after_keydown();
  EXPECT_TRUE(instance->GetSharingManager()->GetPinnedTabs().empty());

  // Restore opacity and wait for IOv2 to report visible again.
  ASSERT_TRUE(content::ExecJs(
      gemini_tab->GetContents(),
      "document.getElementById('picker-cj').style.opacity = '1';"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      document.querySelector('glic-tab-picker-app').isTriggerVisibleForTesting()
    )") == true;
  }));

  // 4. Covering the iframe with an opaque decoy overlay triggers IOv2
  //    `isVisible=false` and blocks opening or pinning.
  ASSERT_TRUE(content::ExecJs(gemini_tab->GetContents(), R"(
    (() => {
      const decoy = document.createElement('div');
      decoy.id = 'decoy-overlay';
      decoy.style.cssText =
          'position:fixed;inset:0;background:#ffffff;z-index:9999;';
      document.body.appendChild(decoy);
    })()
  )"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      !document.querySelector('glic-tab-picker-app')
          .isTriggerVisibleForTesting()
    )") == true;
  }));
  arm_trigger_keydown_wait();
  OpenPickerMenuWithTrustedKey(picker_rfh);
  assert_menu_stayed_closed_after_keydown();
  EXPECT_TRUE(instance->GetSharingManager()->GetPinnedTabs().empty());

  // Removing the decoy overlay restores visibility and lets a real trusted
  // interaction pin `tab_a`.
  ASSERT_TRUE(
      content::ExecJs(gemini_tab->GetContents(),
                      "document.getElementById('decoy-overlay').remove();"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      document.querySelector('glic-tab-picker-app').isTriggerVisibleForTesting()
    )") == true;
  }));
  OpenPickerMenuWithTrustedKey(picker_rfh);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        return !!app.shadowRoot.querySelector('#tabMenu')?.open &&
            app.shadowRoot.querySelectorAll('.tab-row').length === 1;
      })()
    )") == true;
  }));
  ClickTabRowWithTrustedKey(picker_rfh, tab_a_id);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return instance->GetSharingManager()->IsTabPinned(tab_a->GetHandle());
  }));
}

}  // namespace
}  // namespace extensions
