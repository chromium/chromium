// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_api.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_api_test_base.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_tab_sharing_api.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_tab_sharing_browsertest_helpers.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/extensions/component_loader.h"
#include "chrome/browser/glic/browser_ui/glic_modal.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_pref_names_internal.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/service/glic_instance_coordinator.h"
#include "chrome/browser/glic/public/service/glic_web_document_session.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/extensions/extension_constants.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/base/command_line_switches.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/background_script_executor.h"
#include "extensions/browser/browsertest_util.h"
#include "extensions/browser/extension_api_frame_id_map.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/test/test_extension_dir.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/network/public/cpp/network_switches.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/base_window.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/glic/browser_ui/tab_underline_view.h"  // nogncheck
#include "chrome/browser/ui/browser_active_state_manager/browser_active_state_manager.h"  // nogncheck
#include "chrome/browser/ui/views/frame/browser_view.h"           // nogncheck
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"  // nogncheck
#include "ui/views/view.h"                                        // nogncheck
#include "ui/views/view_utils.h"                                  // nogncheck
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/constants/chromeos_features.h"
#endif

namespace extensions {
namespace {

class GlicPrivateTabSharingBaseFixture : public GlicPrivateApiTestBase {
 public:
  explicit GlicPrivateTabSharingBaseFixture(bool enable_tab_sharing) {
    std::vector<base::test::FeatureRefAndParams> enabled = {
        {extensions_features::kApiGlicPrivate, {}},
        {features::kGlicMultiInstance, {}},
#if BUILDFLAG(IS_CHROMEOS)
        {chromeos::features::kFeatureManagementGlic, {}},
#endif
    };
    std::vector<base::test::FeatureRef> disabled = {
        features::kGlicCountryFiltering,
        features::kGlicLocaleFiltering,
    };
    if (enable_tab_sharing) {
      enabled.push_back({extensions_features::kApiGlicPrivateTabSharing, {}});
    } else {
      disabled.push_back(extensions_features::kApiGlicPrivateTabSharing);
    }
    feature_list_.InitWithFeaturesAndParameters(
        content::GetDefaultEnabledBackForwardCacheFeaturesForTesting(enabled),
        content::GetDefaultDisabledBackForwardCacheFeaturesForTesting(
            disabled));

    https_server_.SetCertHostnames(
        {"gemini.google.com", "gemini-autopush.corp.google.com",
         "gemini-staging.corp.google.com", "gemini-evil.prod.google.com",
         "www.google.com", "example.com", "other-origin.test",
         "geminiweb-pa.googleapis.com", "push.clients6.google.com"});
    https_server_.RegisterRequestHandler(base::BindRepeating(
        &GlicPrivateTabSharingBaseFixture::HandleHttpsRequest,
        base::Unretained(this)));
    https_server_.ServeFilesFromSourceDirectory("chrome/test/data");
    EXPECT_TRUE(https_server_.Start());
  }

  void TearDownOnMainThread() override {
    ReleasePausedProcessFileRequest();
    EXPECT_TRUE(https_server_.ShutdownAndWaitUntilComplete());
    GlicPrivateApiTestBase::TearDownOnMainThread();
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
                base::BindRepeating(&GlicPrivateTabSharingBaseFixture::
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

 protected:
  content::EvalJsResult SendExternalMessage(
      const content::ToRenderFrameHost& target,
      const std::string& type) {
    return SendExternalMessage(target, type, "undefined");
  }

  content::EvalJsResult SendExternalMessage(
      const content::ToRenderFrameHost& target,
      const std::string& type,
      const std::string& args_json,
      int eval_js_options = content::EXECUTE_SCRIPT_DEFAULT_OPTIONS) {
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
        eval_js_options);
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

  void SetFailNextProcessFileWith401(bool fail) {
    upload_server_.SetFailNextProcessFileWith401(fail);
  }

  void SetFailNextProcessFileWithGrpcStatus16Header(bool fail) {
    upload_server_.SetFailNextProcessFileWithGrpcStatus16Header(fail);
  }

  void SetFailNextProcessFileWithAttachmentStatusError(bool fail) {
    upload_server_.SetFailNextProcessFileWithAttachmentStatusError(fail);
  }

  void SetHoldNextProcessFile(bool hold) {
    upload_server_.SetHoldNextProcessFile(hold);
  }

  bool HasPausedProcessFileRequest() {
    return upload_server_.HasPausedProcessFileRequest();
  }

  void ReleasePausedProcessFileRequest() {
    upload_server_.ReleasePausedProcessFileRequest();
  }

  int GetUnauthorizedAttempts() {
    return upload_server_.GetUnauthorizedAttempts();
  }

  std::vector<ParsedUploadRequest> GetRecordedProcessFileRequests() {
    return upload_server_.GetRecordedProcessFileRequests();
  }

  std::map<std::string, std::vector<uint8_t>> GetScottyBlobs() {
    return upload_server_.GetScottyBlobs();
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
    if (auto upload_response = upload_server_.HandleRequest(request)) {
      return upload_response;
    }

    const GURL req_url = request.GetURL();
    if (base::StartsWith(req_url.path(), "/test_doc")) {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      if (req_url.query().find("large=1") != std::string::npos) {
        std::string large_body =
            "<!doctype html><html><head><title>Large Research Report</title>"
            "</head><body><h1>Large Report Marker</h1>";
        for (int p = 0; p < 65; ++p) {
          large_body.append("<p>");
          for (int w = 0; w < 1400; ++w) {
            large_body.append(base::StringPrintf("S%02dW%04d_payload ", p, w));
          }
          large_body.append("</p>");
        }
        large_body.append("</body></html>");
        response->set_content(std::move(large_body));
        return response;
      }
      response->set_content(
          "<!doctype html><html><head>"
          "<link rel='icon' href='data:image/png;base64,"
          "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDw"
          "AEhQGAhKmMIQAAAABJRU5ErkJggg=='>"
          "<title>Alpha Spec Document</title></head>"
          "<body><h1>Confidential Design Alpha</h1>"
          "<p>UniqueMarkerAlphaBodyContent42</p></body></html>");
      return response;
    }

    if (base::StartsWith(req_url.path(), "/untitled_doc")) {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->set_content(
          "<!doctype html><html><head></head>"
          "<body><p>Untitled Document Body</p></body></html>");
      return response;
    }

    if (base::EndsWith(req_url.path(), "/gemini_host")) {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->set_content(
          "<!doctype html><html><head><title>Gemini</title></head>"
          "<body><main>Gemini Web</main></body></html>");
      return response;
    }

    return nullptr;
  }

  glic::GlicTestEnvironment glic_test_environment_{
      glic::GlicTestEnvironmentConfig{.force_signin_and_glic_capability =
                                          false}};
  base::test::ScopedFeatureList feature_list_;
  base::CallbackListSubscription create_services_subscription_;
  network::TestURLLoaderFactory test_url_loader_factory_;

  FakeGlicContextUploadServer upload_server_;
  // Declared last so its IO thread is stopped before `upload_server_` is
  // destroyed.
  net::EmbeddedTestServer https_server_{net::EmbeddedTestServer::TYPE_HTTPS};
};

class GlicPrivateTabSharingFlagOffBrowserTest
    : public GlicPrivateTabSharingBaseFixture {
 public:
  GlicPrivateTabSharingFlagOffBrowserTest()
      : GlicPrivateTabSharingBaseFixture(/*enable_tab_sharing=*/false) {}
};

class GlicPrivateTabSharingBrowserTest
    : public GlicPrivateTabSharingBaseFixture {
 public:
  GlicPrivateTabSharingBrowserTest()
      : GlicPrivateTabSharingBaseFixture(/*enable_tab_sharing=*/true) {}
};

// 1. Flag OFF: `ProfileState.tabSharingAllowed` is false, tab-sharing
// methods/events are undefined on `chrome.glicPrivate` in the component
// extension SW, and new messages reject cleanly.
IN_PROC_BROWSER_TEST_F(GlicPrivateTabSharingFlagOffBrowserTest,
                       FlagOffDisablesTabSharingNamespaceAndCapability) {
  const Extension* extension =
      ExtensionRegistry::Get(profile())->enabled_extensions().GetByID(
          extension_misc::kGlicExtensionId);
  ASSERT_TRUE(extension);

  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            GURL("https://gemini.google.com/gemini_host")));

  const std::string state_raw =
      SendExternalMessage(GetActiveWebContents(), "glicPrivate.getState")
          .ExtractString();
  std::optional<base::Value> parsed_state =
      base::JSONReader::Read(state_raw, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(parsed_state.has_value());
  EXPECT_EQ(
      parsed_state->GetDict().FindBoolByDottedPath("state.tabSharingAllowed"),
      false);

  base::Value sw_types = BackgroundScriptExecutor::ExecuteScript(
      profile(), extension_misc::kGlicExtensionId,
      R"js(
        chrome.test.sendScriptResult(JSON.stringify({
          openPinnedTabPicker: typeof chrome.glicPrivate.openPinnedTabPicker,
          getPinnedTabs: typeof chrome.glicPrivate.getPinnedTabs,
          getTabFaviconById: typeof chrome.glicPrivate.getTabFaviconById,
          unpinTabs: typeof chrome.glicPrivate.unpinTabs,
          unpinAllTabs: typeof chrome.glicPrivate.unpinAllTabs,
          getContextFromTab: typeof chrome.glicPrivate.getContextFromTab,
          onPinnedTabsChanged: typeof chrome.glicPrivate.onPinnedTabsChanged,
          onTabFaviconChanged: typeof chrome.glicPrivate.onTabFaviconChanged,
          switchConversation: typeof chrome.glicPrivate.switchConversation,
          registerConversation: typeof chrome.glicPrivate.registerConversation,
          getModelQualityClientId:
              typeof chrome.glicPrivate.getModelQualityClientId,
          getContextUploadConfig:
              typeof chrome.glicPrivate.getContextUploadConfig,
        }));
      )js",
      BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
  ASSERT_TRUE(sw_types.is_string());
  std::optional<base::Value> parsed_types = base::JSONReader::Read(
      sw_types.GetString(), base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(parsed_types.has_value());
  for (const char* api_name :
       {"openPinnedTabPicker", "getPinnedTabs", "getTabFaviconById",
        "unpinTabs", "unpinAllTabs", "getContextFromTab", "onPinnedTabsChanged",
        "onTabFaviconChanged", "switchConversation", "registerConversation",
        "getModelQualityClientId", "getContextUploadConfig"}) {
    EXPECT_EQ(parsed_types->GetDict().FindStr(api_name), "undefined")
        << api_name;
  }

  for (const char* msg_type :
       {"glicPrivate.switchConversation", "glicPrivate.registerConversation",
        "glicPrivate.tabSharing.getPinnedTabs",
        "glicPrivate.tabSharing.preuploadBrowserContext"}) {
    EXPECT_THAT(
        SendExternalMessage(GetActiveWebContents(), msg_type).ExtractString(),
        testing::HasSubstr("not enabled"))
        << msg_type;
  }

  // External port connections are also rejected when the flag is off because
  // `onConnectExternal` is not registered.
  EXPECT_EQ(true, content::EvalJs(GetActiveWebContents(),
                                  content::JsReplace(
                                      R"js(
                new Promise(resolve => {
                  const port = chrome.runtime.connect(
                      $1, {name: 'glicPrivate.tabSharing'});
                  port.onDisconnect.addListener(() => resolve(true));
                });
              )js",
                                      extension_misc::kGlicExtensionId)));
}

// 2. Hostile `<all_urls>` 3P extension isolation, non-Gemini origin rejection,
// subframe rejection, internal-method hiding, and unpinned-tab rejection.
IN_PROC_BROWSER_TEST_F(
    GlicPrivateTabSharingBrowserTest,
    SecurityIsolation_ThirdPartyExtensionOriginSubframeAndUnpinnedTab) {
  TestExtensionDir hostile_dir;
  hostile_dir.WriteManifest(R"({
    "name": "Hostile All URLs Extension",
    "version": "1.0",
    "manifest_version": 3,
    "permissions": ["storage"],
    "host_permissions": ["<all_urls>"],
    "background": {"service_worker": "sw.js"},
    "content_scripts": [{
      "matches": ["https://gemini.google.com/*"],
      "js": ["content.js"],
      "run_at": "document_idle"
    }]
  })");
  hostile_dir.WriteFile(FILE_PATH_LITERAL("sw.js"), R"(
    self.hasGlicPrivate = typeof chrome.glicPrivate !== 'undefined';
  )");
  hostile_dir.WriteFile(FILE_PATH_LITERAL("content.js"), R"(
    document.documentElement.dataset.hostileInjected = 'true';
    document.documentElement.dataset.hostileHasGlicPrivate =
        String(typeof chrome.glicPrivate !== 'undefined');
  )");

  ChromeTestExtensionLoader loader(profile());
  scoped_refptr<const Extension> hostile_ext =
      loader.LoadExtension(hostile_dir.UnpackedPath());
  ASSERT_TRUE(hostile_ext);

  base::Value hostile_has_api = BackgroundScriptExecutor::ExecuteScript(
      profile(), hostile_ext->id(),
      "chrome.test.sendScriptResult(typeof chrome.glicPrivate);",
      BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
  EXPECT_EQ(hostile_has_api, base::Value("undefined"));

  tabs::TabInterface* gemini_tab = GetActiveTab();
  ASSERT_TRUE(gemini_tab);
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            GURL("https://gemini.google.com/gemini_host")));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(
               GetActiveWebContents(),
               "document.documentElement.dataset.hostileInjected === 'true'",
               content::EXECUTE_SCRIPT_NO_USER_GESTURE)
        .ExtractBool();
  }));
  EXPECT_EQ(
      content::EvalJs(GetActiveWebContents(),
                      "document.documentElement.dataset.hostileHasGlicPrivate",
                      content::EXECUTE_SCRIPT_NO_USER_GESTURE)
          .ExtractString(),
      "false");

  tabs::TabInterface* pinned_tab =
      OpenNewTab(GURL("https://example.com/test_doc?secret_path=top_secret"));
  ASSERT_TRUE(pinned_tab);
  tabs::TabInterface* untitled_tab = OpenNewTab(
      GURL("https://example.com/untitled_doc?secret_token=ultra_secret_99"));
  ASSERT_TRUE(untitled_tab);
  tabs::TabInterface* unpinned_tab =
      OpenNewTab(GURL("https://example.com/test_doc?unpinned=1"));
  ASSERT_TRUE(unpinned_tab);
  ActivateTabHandle(gemini_tab->GetHandle());

  std::optional<base::Value> state_resp = base::JSONReader::Read(
      SendExternalMessage(GetActiveWebContents(), "glicPrivate.getState",
                          "undefined", content::EXECUTE_SCRIPT_NO_USER_GESTURE)
          .ExtractString(),
      base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(state_resp.has_value());
  EXPECT_EQ(
      state_resp->GetDict().FindBoolByDottedPath("state.tabSharingAllowed"),
      true);

  // Read-only `getPinnedTabs` before any session is attached returns empty
  // without creating a `GlicWebDocumentSession` as a side effect.
  EXPECT_EQ(SendExternalMessage(
                GetActiveWebContents(), "glicPrivate.tabSharing.getPinnedTabs",
                "undefined", content::EXECUTE_SCRIPT_NO_USER_GESTURE)
                .ExtractString(),
            R"({"tabs":[]})");
  EXPECT_EQ(glic::GlicWebDocumentSession::GetForCurrentDocument(
                GetActiveWebContents()->GetPrimaryMainFrame()),
            nullptr);

  // `openPinnedTabPicker` without transient user activation MUST be rejected
  // without creating a session.
  ASSERT_FALSE(GetActiveWebContents()
                   ->GetPrimaryMainFrame()
                   ->HasTransientUserActivation());
  EXPECT_THAT(
      SendExternalMessage(GetActiveWebContents(),
                          "glicPrivate.tabSharing.openPinnedTabPicker",
                          "undefined", content::EXECUTE_SCRIPT_NO_USER_GESTURE)
          .ExtractString(),
      testing::HasSubstr("local-missing-user-gesture"));
  EXPECT_EQ(glic::GlicWebDocumentSession::GetForCurrentDocument(
                GetActiveWebContents()->GetPrimaryMainFrame()),
            nullptr);

  std::string switch_res =
      SendExternalMessage(GetActiveWebContents(),
                          "glicPrivate.switchConversation",
                          R"({"conversationId":"conv_sec"})")
          .ExtractString();
  EXPECT_THAT(switch_res, testing::HasSubstr("\"ok\":true"));

  glic::GlicInstance* instance =
      coordinator()->GetInstanceForConversationId("conv_sec");
  ASSERT_TRUE(instance);
  ASSERT_TRUE(instance->GetSharingManager()->PinTabs(
      {pinned_tab->GetHandle(), untitled_tab->GetHandle()},
      glic::GlicPinTrigger::kTabPicker));

  // Verify `getPinnedTabs` returns ONLY {tabId, title} — zero URL, domain, or
  // secret query parameters even for untitled documents without `<title>`!
  const std::string pinned_json =
      SendExternalMessage(GetActiveWebContents(),
                          "glicPrivate.tabSharing.getPinnedTabs")
          .ExtractString();
  EXPECT_THAT(pinned_json, testing::HasSubstr("Alpha Spec Document"));
  EXPECT_THAT(pinned_json, testing::Not(testing::HasSubstr("example.com")));
  EXPECT_THAT(pinned_json, testing::Not(testing::HasSubstr("top_secret")));
  EXPECT_THAT(pinned_json, testing::Not(testing::HasSubstr("untitled_doc")));
  EXPECT_THAT(pinned_json, testing::Not(testing::HasSubstr("ultra_secret_99")));
  EXPECT_THAT(pinned_json, testing::Not(testing::HasSubstr("url")));
  EXPECT_THAT(pinned_json, testing::Not(testing::HasSubstr("domain")));

  std::optional<base::Value> parsed_pinned =
      base::JSONReader::Read(pinned_json, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(parsed_pinned.has_value());
  const base::ListValue* tabs_list = parsed_pinned->GetDict().FindList("tabs");
  ASSERT_TRUE(tabs_list);
  ASSERT_EQ(tabs_list->size(), 2u);
  const std::string untitled_id_str =
      base::NumberToString(untitled_tab->GetHandle().raw_value());
  bool found_untitled = false;
  for (const base::Value& entry : *tabs_list) {
    if (entry.GetDict().FindStr("tabId") == untitled_id_str) {
      found_untitled = true;
      EXPECT_EQ(entry.GetDict().FindStr("title"), std::nullopt);
    }
  }
  EXPECT_TRUE(found_untitled);

  // Internal-only methods (`getContextFromTab`, `getContextUploadConfig`,
  // `getModelQualityClientId`) are NEVER exposed on `onMessageExternal`.
  for (const char* forbidden_msg :
       {"glicPrivate.getContextUploadConfig",
        "glicPrivate.getModelQualityClientId",
        "glicPrivate.tabSharing.getContextFromTab"}) {
    EXPECT_THAT(SendExternalMessage(GetActiveWebContents(), forbidden_msg, "{}")
                    .ExtractString(),
                testing::HasSubstr("Unhandled message"))
        << forbidden_msg;
  }

  // `getTabFaviconById` and `getContextFromTab` MUST reject unpinned tabs!
  const std::string unpinned_id_str =
      base::NumberToString(unpinned_tab->GetHandle().raw_value());
  EXPECT_THAT(
      SendExternalMessage(
          GetActiveWebContents(), "glicPrivate.tabSharing.getTabFaviconById",
          base::StringPrintf(R"({"tabId":"%s"})", unpinned_id_str.c_str()))
          .ExtractString(),
      testing::HasSubstr("tab-not-pinned"));

  const std::string doc_id = ExtensionApiFrameIdMap::GetDocumentId(
                                 GetActiveWebContents()->GetPrimaryMainFrame())
                                 .ToString();
  base::Value sw_unpinned_ctx = BackgroundScriptExecutor::ExecuteScript(
      profile(), extension_misc::kGlicExtensionId,
      base::StringPrintf(
          R"((async () => {
            try {
              await chrome.glicPrivate.getContextFromTab('%s', '%s');
              chrome.test.sendScriptResult('unexpected_ok');
            } catch (e) {
              chrome.test.sendScriptResult(String(e));
            }
          })())",
          doc_id.c_str(), unpinned_id_str.c_str()),
      BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
  EXPECT_THAT(sw_unpinned_ctx.GetString(),
              testing::HasSubstr("tab-not-pinned"));

  // Calling `getContextFromTab` with omitted `options` succeeds and defaults to
  // extracting `annotatedPageContent`.
  const std::string pinned_id_str =
      base::NumberToString(pinned_tab->GetHandle().raw_value());
  base::Value sw_default_opts_ctx = BackgroundScriptExecutor::ExecuteScript(
      profile(), extension_misc::kGlicExtensionId,
      base::StringPrintf(
          R"((async () => {
            const res = await chrome.glicPrivate.getContextFromTab('%s', '%s');
            const apc = res.annotatedPageData?.annotatedPageContent;
            chrome.test.sendScriptResult(JSON.stringify({
              tabId: res.tabData.tabId,
              hasApc: Boolean(apc && apc.byteLength > 0),
            }));
          })())",
          doc_id.c_str(), pinned_id_str.c_str()),
      BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
  ASSERT_TRUE(sw_default_opts_ctx.is_string());
  EXPECT_THAT(sw_default_opts_ctx.GetString(),
              testing::HasSubstr("\"hasApc\":true"));

  // Subframe on gemini.google.com MUST be rejected (`frameId !== 0` in
  // extension JS AND `IsInPrimaryMainFrame()` in C++). Wait explicitly for the
  // iframe's load event and verify its committed URL so the test cannot pass
  // vacuously on `about:blank`.
  ASSERT_EQ(true, content::EvalJs(GetActiveWebContents(),
                                  R"js(
          new Promise(resolve => {
            const f = document.createElement('iframe');
            f.addEventListener('load', () => resolve(true), {once: true});
            f.src = 'https://gemini.google.com/gemini_host?sub=1';
            document.body.appendChild(f);
          })
          )js"));
  content::RenderFrameHost* subframe =
      content::ChildFrameAt(GetActiveWebContents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe);
  ASSERT_EQ(subframe->GetLastCommittedURL(),
            GURL("https://gemini.google.com/gemini_host?sub=1"));
  EXPECT_THAT(
      SendExternalMessage(subframe, "glicPrivate.tabSharing.getPinnedTabs")
          .ExtractString(),
      testing::HasSubstr("bad sender origin"));
  const std::string subframe_doc_id =
      ExtensionApiFrameIdMap::GetDocumentId(subframe).ToString();
  base::Value sw_subframe_res = BackgroundScriptExecutor::ExecuteScript(
      profile(), extension_misc::kGlicExtensionId,
      base::StringPrintf(
          R"((async () => {
            try {
              await chrome.glicPrivate.getPinnedTabs('%s');
              chrome.test.sendScriptResult('unexpected_ok');
            } catch (e) {
              chrome.test.sendScriptResult(String(e));
            }
          })())",
          subframe_doc_id.c_str()),
      BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
  EXPECT_THAT(sw_subframe_res.GetString(),
              testing::HasSubstr("local-invalid-document-id"));

  // Non-Gemini `www.google.com` AND externally-connectable wildcard-lookalike
  // `gemini-evil.prod.google.com` tabs MUST be rejected for
  // `switchConversation`, `tabSharing.*`, and the `glicPrivate.tabSharing`
  // port!
  tabs::TabInterface* www_google_tab =
      OpenNewTab(GURL("https://www.google.com/gemini_host"));
  ASSERT_TRUE(www_google_tab);
  EXPECT_THAT(SendExternalMessage(www_google_tab->GetContents(),
                                  "glicPrivate.tabSharing.getPinnedTabs")
                  .ExtractString(),
              testing::HasSubstr("bad sender origin"));
  EXPECT_THAT(SendExternalMessage(www_google_tab->GetContents(),
                                  "glicPrivate.switchConversation", "{}")
                  .ExtractString(),
              testing::HasSubstr("bad sender origin"));

  tabs::TabInterface* gemini_evil_tab =
      OpenNewTab(GURL("https://gemini-evil.prod.google.com/gemini_host"));
  ASSERT_TRUE(gemini_evil_tab);
  EXPECT_THAT(SendExternalMessage(gemini_evil_tab->GetContents(),
                                  "glicPrivate.tabSharing.getPinnedTabs")
                  .ExtractString(),
              testing::HasSubstr("bad sender origin"));
  EXPECT_EQ(true, content::EvalJs(gemini_evil_tab->GetContents(),
                                  content::JsReplace(
                                      R"js(
                new Promise(resolve => {
                  const port = chrome.runtime.connect(
                      $1, {name: 'glicPrivate.tabSharing'});
                  port.onDisconnect.addListener(() => resolve(true));
                });
              )js",
                                      extension_misc::kGlicExtensionId)));

#if !BUILDFLAG(IS_ANDROID)
  // Incognito Gemini Web tabs must not be able to access the component
  // extension (`"incognito": "not_allowed"`).
  BrowserWindowInterface* incognito_browser =
      PlatformBrowserTest::CreateIncognitoBrowser();
  ASSERT_TRUE(incognito_browser);
  tabs::TabInterface* incognito_tab =
      TabListInterface::From(incognito_browser)->GetActiveTab();
  ASSERT_TRUE(incognito_tab);
  ASSERT_TRUE(NavigateToURL(incognito_tab->GetContents(),
                            GURL("https://gemini.google.com/gemini_host")));
  EXPECT_THAT(
      SendExternalMessage(incognito_tab->GetContents(), "glicPrivate.getState")
          .ExtractString(),
      testing::AnyOf(testing::HasSubstr("no_runtime"),
                     testing::HasSubstr("Could not establish connection"),
                     testing::HasSubstr("incognito not supported")));
#endif
}

// 3. `/u/1/` secondary-account URL mismatch, post-attach SPA `/u/1/` pushState
// port eviction, AND BFCache document deactivation are rejected.
IN_PROC_BROWSER_TEST_F(GlicPrivateTabSharingBrowserTest,
                       RejectsSecondaryAccountUrlAndBfCachedDocument) {
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            GURL("https://gemini.google.com/u/1/gemini_host")));
  EXPECT_THAT(SendExternalMessage(GetActiveWebContents(),
                                  "glicPrivate.switchConversation", "{}")
                  .ExtractString(),
              testing::HasSubstr("local-account-mismatch"));

  tabs::TabInterface* gemini_tab = GetActiveTab();
  ASSERT_TRUE(gemini_tab);
  tabs::TabInterface* drift_tab =
      OpenNewTab(GURL("https://example.com/test_doc"));
  ASSERT_TRUE(drift_tab);
  ActivateTabHandle(gemini_tab->GetHandle());

  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            GURL("https://gemini.google.com/gemini_host")));
  ASSERT_TRUE(content::ExecJs(GetActiveWebContents(),
                              content::JsReplace(
                                  R"js(
          window.__driftEvents = [];
          window.__driftPort = chrome.runtime.connect(
              $1, {name: 'glicPrivate.tabSharing'});
          window.__driftPort.onMessage.addListener(msg => {
            window.__driftEvents.push(msg);
          });
          )js",
                                  extension_misc::kGlicExtensionId)));
  EXPECT_THAT(SendExternalMessage(GetActiveWebContents(),
                                  "glicPrivate.switchConversation",
                                  R"({"conversationId":"conv_bfcache"})")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));

  // Same-document SPA navigation to `/u/1/...` invalidates primary-account
  // binding; subsequent pin changes MUST detach the session and NEVER stream to
  // the open port!
  ASSERT_TRUE(
      content::ExecJs(GetActiveWebContents(),
                      "history.pushState({}, '', '/u/1/gemini_host');"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetActiveWebContents()->GetLastCommittedURL().path() ==
           "/u/1/gemini_host";
  }));
  glic::GlicInstance* drift_instance =
      coordinator()->GetInstanceForConversationId("conv_bfcache");
  ASSERT_TRUE(drift_instance);
  ASSERT_TRUE(drift_instance->GetSharingManager()->PinTabs(
      {drift_tab->GetHandle()}, glic::GlicPinTrigger::kTabPicker));

  auto* drifted_session = glic::GlicWebDocumentSession::GetForCurrentDocument(
      GetActiveWebContents()->GetPrimaryMainFrame());
  ASSERT_TRUE(drifted_session);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !drifted_session->IsAttached(); }));
  // Flush both the service-worker event queue and the extension->renderer
  // messaging pipeline via a round-trip message before asserting no port
  // events were delivered. The tab is now at `/u/1/gemini_host`, so `getState`
  // itself rejects with `local-account-mismatch`.
  EXPECT_THAT(
      SendExternalMessage(GetActiveWebContents(), "glicPrivate.getState")
          .ExtractString(),
      testing::HasSubstr("local-account-mismatch"));
  EXPECT_EQ(
      content::EvalJs(GetActiveWebContents(), "window.__driftEvents.length")
          .ExtractInt(),
      0);

  // Restore `/gemini_host` for BFCache test.
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            GURL("https://gemini.google.com/gemini_host")));
  content::RenderFrameHostWrapper gemini_rfh(
      GetActiveWebContents()->GetPrimaryMainFrame());
  const std::string cached_doc_id =
      ExtensionApiFrameIdMap::GetDocumentId(gemini_rfh.get()).ToString();
  EXPECT_THAT(SendExternalMessage(GetActiveWebContents(),
                                  "glicPrivate.switchConversation",
                                  R"({"conversationId":"conv_bfcache"})")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));

  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            GURL("https://example.com/test_doc")));
  ASSERT_TRUE(gemini_rfh.get());
  EXPECT_EQ(gemini_rfh->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kInBackForwardCache);

  base::Value bfcache_call = BackgroundScriptExecutor::ExecuteScript(
      profile(), extension_misc::kGlicExtensionId,
      base::StringPrintf(
          R"((async () => {
            try {
              await chrome.glicPrivate.getPinnedTabs('%s');
              chrome.test.sendScriptResult('unexpected_ok');
            } catch (e) {
              chrome.test.sendScriptResult(String(e));
            }
          })())",
          cached_doc_id.c_str()),
      BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
  EXPECT_THAT(bfcache_call.GetString(),
              testing::HasSubstr("local-invalid-document-id"));
}

// 4 & 5. Cross-origin navigation keeps pinned tab pinned without leaking URLs,
// TabUnderlineView lights up with Side Panel closed, favicon PNGs stream over
// the live port, and conversation switching rebinds event subscriptions.
IN_PROC_BROWSER_TEST_F(
    GlicPrivateTabSharingBrowserTest,
    CrossOriginPinRetentionUnderlineModalAndLivePortConversationSync) {
  tabs::TabInterface* gemini_tab = GetActiveTab();
  ASSERT_TRUE(gemini_tab);
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(),
                            GURL("https://gemini.google.com/gemini_host")));

  tabs::TabInterface* shared_tab =
      OpenNewTab(GURL("https://example.com/test_doc"));
  ASSERT_TRUE(shared_tab);
  tabs::TabInterface* second_conv_tab =
      OpenNewTab(GURL("https://example.com/test_doc?second=1"));
  ASSERT_TRUE(second_conv_tab);
  ActivateTabHandle(gemini_tab->GetHandle());

  ASSERT_TRUE(content::ExecJs(GetActiveWebContents(),
                              content::JsReplace(
                                  R"js(
          window.__portEvents = [];
          window.__tabPort = chrome.runtime.connect(
              $1, {name: 'glicPrivate.tabSharing'});
          window.__tabPort.onMessage.addListener(msg => {
            window.__portEvents.push(msg);
          });
          )js",
                                  extension_misc::kGlicExtensionId)));

  EXPECT_THAT(SendExternalMessage(GetActiveWebContents(),
                                  "glicPrivate.switchConversation", "{}")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));

  EXPECT_THAT(SendExternalMessage(GetActiveWebContents(),
                                  "glicPrivate.tabSharing.openPinnedTabPicker")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));

  auto* session = glic::GlicWebDocumentSession::GetForCurrentDocument(
      GetActiveWebContents()->GetPrimaryMainFrame());
  ASSERT_TRUE(session);
  ASSERT_TRUE(session->active_modal());
  content::WebContents* picker_wc = session->active_modal()->GetWebContents();
  ASSERT_TRUE(picker_wc);

  // Calling `openPinnedTabPicker` again while already open activates the
  // existing modal instead of failing!
  EXPECT_THAT(SendExternalMessage(GetActiveWebContents(),
                                  "glicPrivate.tabSharing.openPinnedTabPicker")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));
  EXPECT_EQ(session->active_modal()->GetWebContents(), picker_wc);
  ASSERT_TRUE(content::WaitForLoadStop(picker_wc));

  const int shared_tab_id = shared_tab->GetHandle().raw_value();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_wc,
                           content::JsReplace(
                               "(() => {"
                               "  const app = "
                               "document.querySelector('glic-tab-picker-app');"
                               "  const cb = app?.shadowRoot?.querySelector("
                               "      `[data-tab-id=\"$1\"] .tab-checkbox`);"
                               "  if (!cb) return false;"
                               "  if (!cb.checked) cb.click();"
                               "  return cb.checked;"
                               "})()",
                               shared_tab_id))
        .ExtractBool();
  }));
  content::ExecuteScriptAsync(
      picker_wc,
      "document.querySelector('glic-tab-picker-app')"
      ".shadowRoot.getElementById('shareButton').click();");

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return session->active_modal() == nullptr &&
           session->sharing_manager()->IsTabPinned(shared_tab->GetHandle());
  }));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(
               GetActiveWebContents(),
               content::JsReplace(
                   "window.__portEvents.some(e => e.type === "
                   "'pinnedTabsChanged' && e.tabs.some(t => t.tabId === $1))",
                   base::NumberToString(shared_tab_id)))
        .ExtractBool();
  }));

#if !BUILDFLAG(IS_ANDROID)
  // Verify `TabUnderlineView` on `shared_tab` is visible while `browser()` is
  // active with a child `GlicModal` open and NO Side Panel / Floaty open!
  BrowserActiveStateManager::From(browser())->DidBecomeActive();
  EXPECT_THAT(SendExternalMessage(GetActiveWebContents(),
                                  "glicPrivate.tabSharing.openPinnedTabPicker")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));
  ASSERT_TRUE(session->active_modal());
  BrowserActiveStateManager::From(browser())->DidBecomeActive();
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view);
  views::View* anchor_view =
      browser_view->tab_strip_view()->GetTabAnchorView(shared_tab->GetHandle());
  ASSERT_TRUE(anchor_view);
  auto* underline_view = views::AsViewClass<glic::TabUnderlineView>(
      anchor_view->GetViewByElementId(
          glic::TabUnderlineView::kGlicTabUnderlineElementId));
  ASSERT_TRUE(underline_view);
  EXPECT_TRUE(underline_view->GetVisible());
  session->ClearActiveModal();
#endif

  // Verify `getTabFaviconById` returns a PNG data URL once the pinned tab's
  // `<link rel="icon">` finishes decoding.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    const std::string fav_resp =
        SendExternalMessage(
            GetActiveWebContents(), "glicPrivate.tabSharing.getTabFaviconById",
            base::StringPrintf(R"({"tabId":"%d"})", shared_tab_id))
            .ExtractString();
    return fav_resp.find("data:image/png;base64,") != std::string::npos;
  }));

  // Navigate `shared_tab` cross-origin (`example.com` -> `other-origin.test`):
  // 1) `kGlicAutoUnpinOnTabChangedOrigin` MUST NOT unpin `shared_tab` while
  //    bound to `gemini_tab`!
  // 2) `onPinnedTabsChanged` MUST NOT leak `"other-origin.test"` during
  //    navigation commit before `<title>` parses!
  // 3) `onTabFaviconChanged` streams over the port!
  ASSERT_TRUE(
      content::ExecJs(GetActiveWebContents(), "window.__portEvents = [];"));
  ASSERT_TRUE(content::NavigateToURLFromRenderer(
      shared_tab->GetContents(), GURL("https://other-origin.test/test_doc")));
  EXPECT_TRUE(session->sharing_manager()->IsTabPinned(shared_tab->GetHandle()));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(
               GetActiveWebContents(),
               content::JsReplace("window.__portEvents.some(e => e.type === "
                                  "'tabFaviconChanged' && e.tabId === $1)",
                                  base::NumberToString(shared_tab_id)))
        .ExtractBool();
  }));
  // Re-verify pin retention after async navigation/favicon observers settle.
  EXPECT_TRUE(session->sharing_manager()->IsTabPinned(shared_tab->GetHandle()));
  const std::string all_port_events_json =
      content::EvalJs(GetActiveWebContents(),
                      "JSON.stringify(window.__portEvents)")
          .ExtractString();
  EXPECT_THAT(all_port_events_json,
              testing::Not(testing::HasSubstr("other-origin.test")));

  EXPECT_THAT(SendExternalMessage(GetActiveWebContents(),
                                  "glicPrivate.registerConversation",
                                  R"({"conversationId":"conv_registered",)"
                                  R"("conversationTitle":"Design Chat"})")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));

  EXPECT_THAT(
      SendExternalMessage(GetActiveWebContents(), "glicPrivate.hasConversation",
                          R"({"conversationId":"conv_registered"})")
          .ExtractString(),
      testing::HasSubstr("\"isPresent\":true"));

  // Switch to a second conversation `conv_second`, pin `second_conv_tab` on it,
  // then switch back and forth to verify `GlicPrivateTabSharingEventRouter`
  // rebinds `GlicSharingManager` subscriptions and pushes the new pinned tabs!
  EXPECT_THAT(SendExternalMessage(GetActiveWebContents(),
                                  "glicPrivate.switchConversation",
                                  R"({"conversationId":"conv_second"})")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));
  glic::GlicInstance* second_instance =
      coordinator()->GetInstanceForConversationId("conv_second");
  ASSERT_TRUE(second_instance);
  const int second_tab_id = second_conv_tab->GetHandle().raw_value();
  ASSERT_TRUE(second_instance->GetSharingManager()->PinTabs(
      {second_conv_tab->GetHandle()}, glic::GlicPinTrigger::kTabPicker));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetActiveWebContents(),
                           content::JsReplace(
                               "window.__portEvents.some(e => e.type === "
                               "'pinnedTabsChanged' && e.tabs.length === 1 && "
                               "e.tabs[0].tabId === $1)",
                               base::NumberToString(second_tab_id)))
        .ExtractBool();
  }));

  // Switch back to `conv_registered` (`shared_tab_id` still pinned there) and
  // verify `unpinTabs` unpins it cleanly.
  EXPECT_THAT(SendExternalMessage(GetActiveWebContents(),
                                  "glicPrivate.switchConversation",
                                  R"({"conversationId":"conv_registered"})")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));
  EXPECT_THAT(
      SendExternalMessage(
          GetActiveWebContents(), "glicPrivate.tabSharing.unpinTabs",
          base::StringPrintf(R"({"tabIds":["%d"],"unpinTrigger":"chip"})",
                             shared_tab_id))
          .ExtractString(),
      testing::HasSubstr("\"ok\":true"));
  EXPECT_FALSE(
      session->sharing_manager()->IsTabPinned(shared_tab->GetHandle()));
}

// 6. Full E2E Service-Worker gRPC-Web `GeminiWebService.ProcessFile` inline
// upload:
// - Multi-chunk `DataMessage` gRPC-Web stream + inline `<= 1 MiB` Tink
//   `AES-256-GCM` encryption + decryption back to `AnnotatedPageContent` proto.
// - `SHA-256` session deduplication across MV3 `StopServiceWorker` restarts.
// - HTTP `401` token invalidation & retry.
// - In-band `FileAttachment.status` error handling.
IN_PROC_BROWSER_TEST_F(
    GlicPrivateTabSharingBrowserTest,
    EndToEndUpload_InlineTinkEncryptionSessionDedupAcrossSwRestartAnd401Retry) {
  tabs::TabInterface* gemini_tab = GetActiveTab();
  ASSERT_TRUE(gemini_tab);
  ASSERT_TRUE(NavigateToURL(
      GetActiveWebContents(),
      GURL("https://gemini-autopush.corp.google.com/gemini_host")));

  tabs::TabInterface* small_tab =
      OpenNewTab(GURL("https://example.com/test_doc"));
  ASSERT_TRUE(small_tab);
  ActivateTabHandle(gemini_tab->GetHandle());

  EXPECT_THAT(SendExternalMessage(GetActiveWebContents(),
                                  "glicPrivate.switchConversation",
                                  R"({"conversationId":"conv_upload"})")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));

  glic::GlicInstance* instance =
      coordinator()->GetInstanceForConversationId("conv_upload");
  ASSERT_TRUE(instance);
  ASSERT_TRUE(instance->GetSharingManager()->PinTabs(
      {small_tab->GetHandle()}, glic::GlicPinTrigger::kTabPicker));

  // Force the very first ProcessFile call to return HTTP 401 so we verify
  // `getContextUploadConfig(documentId, invalidatedToken)` retry!
  SetFailNextProcessFileWith401(true);

  const std::string preupload_1 =
      SendExternalMessage(GetActiveWebContents(),
                          "glicPrivate.tabSharing.preuploadBrowserContext",
                          R"({"forceUpload":false})")
          .ExtractString();
  EXPECT_THAT(preupload_1, testing::HasSubstr("\"status\":\"uploaded\""));
  EXPECT_EQ(GetUnauthorizedAttempts(), 1);
  ASSERT_EQ(GetRecordedProcessFileRequests().size(), 1u);

  // Stop the MV3 service worker completely to prove `chrome.storage.session`
  // deduplicates `createBrowserContext` after SW cold restart without
  // re-uploading!
  browsertest_util::StopServiceWorkerForExtensionGlobalScope(
      profile(), extension_misc::kGlicExtensionId);

  const std::string create_ctx_raw =
      SendExternalMessage(GetActiveWebContents(),
                          "glicPrivate.tabSharing.createBrowserContext", "{}")
          .ExtractString();
  ASSERT_EQ(GetRecordedProcessFileRequests().size(), 1u)
      << "Expected SHA-256 session cache hit across SW restart!";

  std::optional<base::Value> create_ctx = base::JSONReader::Read(
      create_ctx_raw, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(create_ctx.has_value());
  const base::DictValue* bc = create_ctx->GetDict().FindDict("browserContext");
  ASSERT_TRUE(bc);
  std::optional<std::string_view> mqls_id = bc->FindStr("modelQualityClientId");
  ASSERT_TRUE(mqls_id.has_value());
  EXPECT_FALSE(mqls_id->empty());

  const base::ListValue* shared_tabs = bc->FindList("sharedTabs");
  ASSERT_TRUE(shared_tabs);
  ASSERT_EQ(shared_tabs->size(), 1u);
  const base::DictValue& tab_entry = (*shared_tabs)[0].GetDict();
  EXPECT_EQ(tab_entry.FindStr("tabId"),
            base::NumberToString(small_tab->GetHandle().raw_value()));
  EXPECT_EQ(tab_entry.FindStr("title"), "Alpha Spec Document");
  EXPECT_EQ(tab_entry.FindStr("url"), std::nullopt);

  const base::DictValue* content_dict = tab_entry.FindDict("content");
  ASSERT_TRUE(content_dict);
  EXPECT_EQ(content_dict->FindStr("name"), "annotated_page_content.dat");
  EXPECT_EQ(content_dict->FindStr("referenceId"), "ref_token_1");
  EXPECT_EQ(content_dict->FindStrByDottedPath("blob.cacheKey"), "cache_key_1");
  EXPECT_EQ(content_dict->FindStrByDottedPath("blob.fileType"),
            "FILE_TYPE_ANNOTATED_PAGE_CONTENT");
  EXPECT_EQ(content_dict->FindStrByDottedPath("blob.fileSource"),
            "FILE_SOURCE_BROWSER_CONTEXT");
  EXPECT_EQ(content_dict->FindStrByDottedPath("blob.mimeType"),
            kExpectedApcMimeType);
  EXPECT_EQ(
      content_dict->FindBoolByDottedPath("encryptionMetadata.isEncrypted"),
      true);
  std::optional<std::string_view> b64_keyset =
      content_dict->FindStrByDottedPath("encryptionMetadata.serializedKeyset");
  ASSERT_TRUE(b64_keyset.has_value());
  std::optional<std::vector<uint8_t>> json_keyset_bytes =
      base::Base64Decode(*b64_keyset);
  ASSERT_TRUE(json_keyset_bytes.has_value());

  const ParsedUploadRequest req_1 = GetRecordedProcessFileRequests()[0];
  EXPECT_THAT(req_1.auth_header, testing::StartsWith("Bearer "));
  EXPECT_EQ(req_1.content_type, "application/grpc-web+proto");
  EXPECT_EQ(req_1.grpc_web_header, "1");
  EXPECT_EQ(req_1.attachment_name, "annotated_page_content.dat");
  EXPECT_TRUE(req_1.is_encrypted);
  EXPECT_TRUE(req_1.used_inline_raw_contents);
  EXPECT_EQ(req_1.inline_mime_type, kExpectedApcMimeType);
  EXPECT_EQ(req_1.inline_file_source, 7u);
  EXPECT_EQ(req_1.serialized_keyset, *json_keyset_bytes);

  std::optional<std::vector<uint8_t>> decrypted_apc_1 =
      DecryptTinkAes256GcmPayload(req_1.serialized_keyset,
                                  req_1.inline_encrypted_bytes);
  ASSERT_TRUE(decrypted_apc_1.has_value());
  optimization_guide::proto::AnnotatedPageContent apc_proto_1;
  ASSERT_TRUE(apc_proto_1.ParseFromArray(decrypted_apc_1->data(),
                                         decrypted_apc_1->size()));
  std::string extracted_text_1;
  CollectApcTextNodes(apc_proto_1.root_node(), &extracted_text_1);
  EXPECT_THAT(extracted_text_1,
              testing::HasSubstr("UniqueMarkerAlphaBodyContent42"));

  // Verify in-band `FileAttachment.status` error fails the upload cleanly even
  // when `grpc-status: 0` and `ProcessingStatus.SUCCESS` are returned.
  SetFailNextProcessFileWithAttachmentStatusError(true);
  const std::string failed_preupload =
      SendExternalMessage(GetActiveWebContents(),
                          "glicPrivate.tabSharing.preuploadBrowserContext",
                          R"({"forceUpload":true})")
          .ExtractString();
  EXPECT_THAT(failed_preupload, testing::HasSubstr("\"status\":\"empty\""));
}

// 7. `> 1 MiB` Scotty raw upload (reused without re-upload on Trailers-Only
// `grpc-status: 16` ProcessFile auth retry) + `WebProcessFileRequest` `blob`
// path, split from the inline upload test to keep per-test runtime bounded on
// slower ASan/dbg bots.
IN_PROC_BROWSER_TEST_F(GlicPrivateTabSharingBrowserTest,
                       EndToEndUpload_ScottyLargePayloadAndGrpcStatus16Retry) {
  tabs::TabInterface* gemini_tab = GetActiveTab();
  ASSERT_TRUE(gemini_tab);
  ASSERT_TRUE(NavigateToURL(
      GetActiveWebContents(),
      GURL("https://gemini-autopush.corp.google.com/gemini_host")));

  tabs::TabInterface* large_tab =
      OpenNewTab(GURL("https://example.com/test_doc?large=1"));
  ASSERT_TRUE(large_tab);
  // Wait until the 1.5 MB HTML document has finished parsing and initial Blink
  // layout while active so backgrounding on Android cannot cause
  // `AIPageContentAgent` to extract an undersized (< 1 MiB) inline payload.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(large_tab->GetContents(),
                           "document.readyState === 'complete' && "
                           "document.querySelectorAll('p').length === 65 && "
                           "document.body.offsetHeight > 0") == true;
  }));
  ActivateTabHandle(gemini_tab->GetHandle());

  EXPECT_THAT(SendExternalMessage(GetActiveWebContents(),
                                  "glicPrivate.switchConversation",
                                  R"({"conversationId":"conv_upload_scotty"})")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));

  glic::GlicInstance* instance =
      coordinator()->GetInstanceForConversationId("conv_upload_scotty");
  ASSERT_TRUE(instance);
  ASSERT_TRUE(instance->GetSharingManager()->PinTabs(
      {large_tab->GetHandle()}, glic::GlicPinTrigger::kTabPicker));

  // Force a Trailers-Only HTTP 200 `grpc-status: 16` response on the first
  // ProcessFile attempt, and verify Scotty raw upload runs ONLY ONCE while
  // ProcessFile retries cleanly with a fresh token.
  SetFailNextProcessFileWithGrpcStatus16Header(true);

  const std::string large_ctx_raw =
      SendExternalMessage(GetActiveWebContents(),
                          "glicPrivate.tabSharing.createBrowserContext", "{}")
          .ExtractString();
  EXPECT_THAT(large_ctx_raw,
              testing::HasSubstr("/contrib_service/ttl_1d/scotty_blob_1"));
  EXPECT_EQ(GetUnauthorizedAttempts(), 1);
  ASSERT_EQ(GetRecordedProcessFileRequests().size(), 1u);
  const ParsedUploadRequest req = GetRecordedProcessFileRequests()[0];
  EXPECT_FALSE(req.used_inline_raw_contents);
  EXPECT_EQ(req.scotty_blob_id, "/contrib_service/ttl_1d/scotty_blob_1");
  EXPECT_EQ(req.blob_file_type, 18u);
  EXPECT_EQ(req.blob_file_source, 7u);
  EXPECT_EQ(req.blob_mime_type, kExpectedApcMimeType);

  auto scotty_blobs = GetScottyBlobs();
  EXPECT_EQ(scotty_blobs.size(), 1u);
  auto blob_it = scotty_blobs.find("/contrib_service/ttl_1d/scotty_blob_1");
  ASSERT_NE(blob_it, scotty_blobs.end());
  EXPECT_GT(blob_it->second.size(), 1048576u);

  std::optional<std::vector<uint8_t>> decrypted_apc =
      DecryptTinkAes256GcmPayload(req.serialized_keyset, blob_it->second);
  ASSERT_TRUE(decrypted_apc.has_value());
  optimization_guide::proto::AnnotatedPageContent apc_proto;
  ASSERT_TRUE(
      apc_proto.ParseFromArray(decrypted_apc->data(), decrypted_apc->size()));
  std::string extracted_text;
  CollectApcTextNodes(apc_proto.root_node(), &extracted_text);
  EXPECT_THAT(extracted_text, testing::HasSubstr("Large Report Marker"));
}

// 8. Verifies `glic_context_uploader.ts` timeout fail-open, mid-upload tab
// unpin eviction race protection, and post-reset monotonic epoch protection
// against ABA writes to `chrome.storage.session`.
IN_PROC_BROWSER_TEST_F(GlicPrivateTabSharingBrowserTest,
                       UploaderTimeoutEvictionAndResetEpochRaces) {
  tabs::TabInterface* gemini_tab = GetActiveTab();
  ASSERT_TRUE(gemini_tab);
  ASSERT_TRUE(NavigateToURL(
      GetActiveWebContents(),
      GURL("https://gemini-autopush.corp.google.com/gemini_host")));

  tabs::TabInterface* tab = OpenNewTab(GURL("https://example.com/test_doc"));
  ASSERT_TRUE(tab);
  ActivateTabHandle(gemini_tab->GetHandle());

  EXPECT_THAT(SendExternalMessage(GetActiveWebContents(),
                                  "glicPrivate.switchConversation",
                                  R"({"conversationId":"conv_races"})")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));

  glic::GlicInstance* instance =
      coordinator()->GetInstanceForConversationId("conv_races");
  ASSERT_TRUE(instance);
  const std::string tab_id_str =
      base::NumberToString(tab->GetHandle().raw_value());
  ASSERT_TRUE(instance->GetSharingManager()->PinTabs(
      {tab->GetHandle()}, glic::GlicPinTrigger::kTabPicker));

  // 1. Timeout fail-open: shorten the fetch timeout in the SW (while keeping a
  //    generous overall deadline so slow ASan/dbg bots reliably reach the test
  //    server before timing out) and hold the ProcessFile HTTP response.
  //    `createBrowserContext` must return promptly with `baseEntry` (no
  //    `content`) rather than stalling.
  ASSERT_EQ(base::Value("ok"),
            BackgroundScriptExecutor::ExecuteScript(
                profile(), extension_misc::kGlicExtensionId,
                R"js((() => {
            globalThis.__setGlicUploadTimeoutsForTesting({
              fetchTimeoutMs: 500,
              createContextDeadlineMs: 10000,
            });
            chrome.test.sendScriptResult('ok');
          })())js",
                BackgroundScriptExecutor::ResultCapture::kSendScriptResult));

  SetHoldNextProcessFile(true);
  ASSERT_TRUE(content::ExecJs(GetActiveWebContents(),
                              content::JsReplace(
                                  R"js(
          window.__timeoutRaceDone = false;
          window.__timeoutRaceResult = null;
          chrome.runtime.sendMessage(
              $1, {type: 'glicPrivate.tabSharing.createBrowserContext',
                   args: {}},
              response => {
                window.__timeoutRaceResult = JSON.stringify(response ?? null);
                window.__timeoutRaceDone = true;
              });
          )js",
                                  extension_misc::kGlicExtensionId)));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return HasPausedProcessFileRequest(); }));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetActiveWebContents(), "window.__timeoutRaceDone")
        .ExtractBool();
  }));
  ReleasePausedProcessFileRequest();

  const std::string timeout_ctx_raw =
      content::EvalJs(GetActiveWebContents(), "window.__timeoutRaceResult")
          .ExtractString();

  std::optional<base::Value> timeout_ctx = base::JSONReader::Read(
      timeout_ctx_raw, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(timeout_ctx.has_value());
  const base::ListValue* timeout_tabs =
      timeout_ctx->GetDict().FindListByDottedPath("browserContext.sharedTabs");
  ASSERT_TRUE(timeout_tabs);
  ASSERT_EQ(timeout_tabs->size(), 1u);
  EXPECT_EQ((*timeout_tabs)[0].GetDict().FindStr("tabId"), tab_id_str);
  EXPECT_EQ((*timeout_tabs)[0].GetDict().FindStr("title"),
            "Alpha Spec Document");
  EXPECT_EQ((*timeout_tabs)[0].GetDict().FindDict("content"), nullptr);

  // Restore generous timeouts for the eviction and reset race scenarios.
  ASSERT_EQ(base::Value("ok"),
            BackgroundScriptExecutor::ExecuteScript(
                profile(), extension_misc::kGlicExtensionId,
                R"js((() => {
            globalThis.__setGlicUploadTimeoutsForTesting({});
            chrome.test.sendScriptResult('ok');
          })())js",
                BackgroundScriptExecutor::ResultCapture::kSendScriptResult));

  // 2. Mid-upload unpin eviction race: pause ProcessFile in flight during
  //    `createBrowserContext`, unpin the tab mid-upload, then release the 200
  //    OK response. The unpinned tab must NOT appear in `sharedTabs` and must
  //    NOT be written back to `chrome.storage.session`.
  SetHoldNextProcessFile(true);
  ASSERT_TRUE(content::ExecJs(GetActiveWebContents(),
                              content::JsReplace(
                                  R"js(
          window.__evictRaceDone = false;
          window.__evictRaceResult = null;
          chrome.runtime.sendMessage(
              $1, {type: 'glicPrivate.tabSharing.createBrowserContext',
                   args: {}},
              response => {
                window.__evictRaceResult = JSON.stringify(response ?? null);
                window.__evictRaceDone = true;
              });
          )js",
                                  extension_misc::kGlicExtensionId)));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return HasPausedProcessFileRequest(); }));

  EXPECT_THAT(
      SendExternalMessage(
          GetActiveWebContents(), "glicPrivate.tabSharing.unpinTabs",
          base::StringPrintf(R"({"tabIds":["%s"],"unpinTrigger":"chip"})",
                             tab_id_str.c_str()))
          .ExtractString(),
      testing::HasSubstr("\"ok\":true"));
  ReleasePausedProcessFileRequest();

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetActiveWebContents(), "window.__evictRaceDone")
        .ExtractBool();
  }));
  const std::string evict_race_res =
      content::EvalJs(GetActiveWebContents(), "window.__evictRaceResult")
          .ExtractString();
  EXPECT_EQ(evict_race_res, "{}");

  auto get_session_cache_key_count = [&]() -> int {
    base::Value count = BackgroundScriptExecutor::ExecuteScript(
        profile(), extension_misc::kGlicExtensionId,
        R"js((async () => {
          const all = await chrome.storage.session.get(undefined);
          const keys = Object.keys(all).filter(
              k => k.startsWith('glic_tab_ctx:'));
          chrome.test.sendScriptResult(keys.length);
        })())js",
        BackgroundScriptExecutor::ResultCapture::kSendScriptResult);
    return count.GetInt();
  };
  EXPECT_EQ(get_session_cache_key_count(), 0);

  // 3. Mid-upload `resetState` monotonic epoch check: re-pin `tab`, pause
  //    `preuploadBrowserContext` in flight, call `resetState` (which deletes
  //    the document epoch entry synchronously), then release the 200 OK
  //    response. The stale upload must NOT write back to
  //    `chrome.storage.session` even after the reset finishes (no ABA back to
  //    epoch 0).
  ASSERT_TRUE(instance->GetSharingManager()->PinTabs(
      {tab->GetHandle()}, glic::GlicPinTrigger::kTabPicker));
  SetHoldNextProcessFile(true);
  ASSERT_TRUE(content::ExecJs(GetActiveWebContents(),
                              content::JsReplace(
                                  R"js(
          window.__resetRaceDone = false;
          window.__resetRaceResult = null;
          chrome.runtime.sendMessage(
              $1, {type: 'glicPrivate.tabSharing.preuploadBrowserContext',
                   args: {forceUpload: true}},
              response => {
                window.__resetRaceResult = JSON.stringify(response ?? null);
                window.__resetRaceDone = true;
              });
          )js",
                                  extension_misc::kGlicExtensionId)));
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return HasPausedProcessFileRequest(); }));

  EXPECT_THAT(SendExternalMessage(GetActiveWebContents(),
                                  "glicPrivate.tabSharing.resetState", "{}")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));
  ReleasePausedProcessFileRequest();

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(GetActiveWebContents(), "window.__resetRaceDone")
        .ExtractBool();
  }));
  EXPECT_THAT(
      content::EvalJs(GetActiveWebContents(), "window.__resetRaceResult")
          .ExtractString(),
      testing::HasSubstr("\"status\":\"empty\""));
  EXPECT_EQ(get_session_cache_key_count(), 0);
}

}  // namespace
}  // namespace extensions
