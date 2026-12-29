// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>

#include <algorithm>
#include <array>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/cancelable_callback.h"
#include "base/cfi_buildflags.h"
#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/browser_features.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/devtools/device/tcp_device_provider.h"
#include "chrome/browser/devtools/devtools_availability_checker.h"
#include "chrome/browser/devtools/devtools_ui_bindings.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/devtools/devtools_window_testing.h"
#include "chrome/browser/devtools/features.h"
#include "chrome/browser/devtools/protocol/browser_handler.h"
#include "chrome/browser/devtools/remote_debugging_server.h"
#include "chrome/browser/infobars/infobar_features.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/policy/chrome_browser_policy_connector.h"
#include "chrome/browser/policy/developer_tools_policy_checker.h"
#include "chrome/browser/policy/developer_tools_policy_checker_factory.h"
#include "chrome/browser/policy/developer_tools_policy_handler.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/preloading/scoped_prewarm_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/renderer_context_menu/render_view_context_menu.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/test/integration/sync_service_impl_harness.h"
#include "chrome/browser/sync/test/integration/sync_test.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/autofill/autofill_suggestion_controller.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_profile.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_user_profile.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/chrome_paths_internal.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/url_constants.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/platform_browser_test.h"
#include "chrome/test/base/search_test_utils.h"
#include "chrome/test/base/test_chrome_web_ui_controller_factory.h"
#include "components/autofill/content/browser/content_autofill_driver.h"
#include "components/autofill/core/browser/foundations/browser_autofill_manager.h"
#include "components/autofill/core/browser/foundations/browser_autofill_manager_test_delegate.h"
#include "components/autofill/core/browser/studies/autofill_experiments.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/infobars/content/content_infobar_manager.h"
#include "components/infobars/core/infobar.h"
#include "components/infobars/core/infobar_delegate.h"
#include "components/javascript_dialogs/app_modal_dialog_controller.h"
#include "components/javascript_dialogs/app_modal_dialog_view.h"
#include "components/keep_alive_registry/keep_alive_registry.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/language/core/browser/pref_names.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url_service.h"
#include "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/ukm/test_ukm_recorder.h"
#include "components/variations/service/variations_service.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/child_process_data.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/devtools_agent_host_client.h"
#include "content/public/browser/global_request_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/url_data_source.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/hit_test_region_observer.h"
#include "content/public/test/scoped_web_ui_controller_factory_registration.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/url_loader_interceptor.h"
#include "extensions/buildflags/buildflags.h"
#include "mojo/public/cpp/bindings/sync_call_restrictions.h"
#include "net/base/filename_util.h"
#include "net/base/mock_network_change_notifier.h"
#include "net/base/net_errors.h"
#include "net/base/network_change_notifier.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/expectation_handler.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "net/test/embedded_test_server/install_default_websocket_handlers.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/mojom/loader/resource_load_info.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/ui_base_switches.h"
#include "ui/compositor/compositor_switches.h"
#include "ui/gl/gl_switches.h"
#include "ui/native_theme/mock_os_settings_provider.h"
#include "ui/native_theme/native_theme.h"
#include "ui/native_theme/os_settings_provider.h"
#include "url/gurl.h"
#include "url/origin.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/devtools/devtools_targets_ui.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/ui/autofill/autofill_popup_controller_impl.h"
#include "chrome/browser/ui/autofill/autofill_popup_controller_impl_test_api.h"
#include "chrome/browser/ui/autofill/chrome_autofill_client.h"
#include "chrome/browser/ui/autofill/chrome_autofill_client_test_api.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"  // nogncheck
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_container_view.h"
#include "chrome/test/base/ui_test_utils.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/extensions/api/debugger/debugger_api.h"
#include "chrome/browser/extensions/api/developer_private/developer_private_functions.h"
#include "chrome/browser/extensions/chrome_extension_test_notification_observer.h"
#include "chrome/browser/extensions/component_loader.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/extensions/extension_management_constants.h"
#include "chrome/browser/extensions/scoped_test_mv2_enabler.h"
#include "extensions/browser/api_test_utils.h"
#include "extensions/browser/extension_host_test_helper.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/offscreen_document_host.h"
#include "extensions/browser/service_worker/service_worker_test_utils.h"
#include "extensions/browser/test_extension_registry_observer.h"
#include "extensions/browser/unpacked_installer.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_set.h"
#include "extensions/common/switches.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/test_extension_dir.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "chrome/browser/extensions/extension_apitest.h"
#include "chrome/browser/extensions/extension_util.h"
#include "chrome/browser/ui/extensions/extension_side_panel_coordinator.h"
#include "chrome/browser/ui/extensions/extension_side_panel_manager.h"
#include "extensions/browser/extension_registry_observer.h"
#include "extensions/browser/extension_system.h"
#include "extensions/common/manifest.h"
#include "extensions/common/mojom/view_type.mojom.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_switches.h"
#endif

using content::DevToolsAgentHost;
using content::DevToolsAgentHostObserver;
using content::NavigationController;
using content::RenderFrameHost;
using content::WebContents;
using extensions::Extension;
using javascript_dialogs::AppModalDialogView;

namespace {

const char kDebuggerTestPage[] = "/devtools/debugger_test_page.html";
const char kPauseWhenLoadingDevTools[] =
    "/devtools/pause_when_loading_devtools.html";
const char kChunkedTestPage[] = "/chunked";
const char kPushTestPage[] = "/devtools/push_test_page.html";
// The resource is not really pushed, but mock url request job pretends it is.
const char kPushTestResource[] = "/devtools/image.png";
const char kPushUseNullEndTime[] = "pushUseNullEndTime";
const char kSlowTestPage[] =
    "/chunked?waitBeforeHeaders=100&waitBetweenChunks=100&chunksNumber=2";
const char kEmptyTestPage[] = "/devtools/empty.html";
// Arbitrary page that returns a 200 response, for tests that don't care about
// more than that.
const char kNavigateBackTestPage[] = "/devtools/navigate_back.html";
const char kArbitraryPage[] = "/title1.html";
const char kEmulateNetworkConditionsPage[] =
    "/devtools/emulate_network_conditions.html";
const char kReloadSharedWorkerTestPage[] =
    "/workers/debug_shared_worker_initialization.html";
const char kReloadSharedWorkerTestWorker[] =
    "/workers/debug_shared_worker_initialization.js";
const char kSharedWorkerTestPage[] = "/workers/workers_ui_shared_worker.html";
const char kSharedWorkerTestWorker[] = "/workers/workers_ui_shared_worker.js";
const char kWindowOpenTestPage[] = "/devtools/window_open.html";

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
const char kPageWithContentScript[] = "/devtools/page_with_content_script.html";
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

#if !BUILDFLAG(IS_ANDROID)
const char kDispatchKeyEventShowsAutoFill[] =
    "/devtools/dispatch_key_event_shows_auto_fill.html";
#endif  // !BUILDFLAG(IS_ANDROID)

// Returns a factor by which the front-end test guard timer (see
// `TestSuite.takeControl()` in front_end/Tests.js) should be scaled. Slow
// build configurations (sanitizers, debug, etc.) scale the test action timeouts
// via TestTimeouts; derive the same multiplier from the default 10 sec action
// timeout so that the fixed 20 sec front-end timeout is scaled consistently.
int GetFrontendTimeoutMultiplier() {
  constexpr base::TimeDelta kDefaultActionTimeout = base::Seconds(10);
  return std::max(1, static_cast<int>(TestTimeouts::action_timeout() /
                                      kDefaultActionTimeout));
}

template <typename... T>
void DispatchOnTestSuiteSkipCheck(DevToolsWindow* window,
                                  const char* method,
                                  T... args) {
  WebContents* wc = DevToolsWindowTesting::Get(window)->main_web_contents();
  std::array args_array = {method, args...};
  std::ostringstream script;
  // On slow build configurations the front-end's fixed guard timer fires
  // before the test completes (crbug.com/572578222). Scale it with the
  // same multiplier as the C++ test timeouts. The override is installed only
  // once per front-end instance.
  if (int multiplier = GetFrontendTimeoutMultiplier(); multiplier > 1) {
    script << "if (!uiTests.timeoutMultiplierInstalled_) {"
           << "  uiTests.timeoutMultiplierInstalled_ = true;"
           << "  const originalTakeControl = uiTests.takeControl;"
           << "  uiTests.takeControl = function(options) {"
           << "    const slownessFactor = (options?.slownessFactor ?? 1) * "
           << multiplier << ";"
           << "    return originalTakeControl.call("
           << "        this, {...options, slownessFactor});"
           << "  };"
           << "}";
  }
  script << "uiTests.dispatchOnTestSuite([";
  for (size_t i = 0; i < std::size(args_array); ++i) {
    script << (i ? "," : "") << '\"' << args_array[i] << '\"';
  }
  script << "])";

  content::DOMMessageQueue message_queue;
  EXPECT_TRUE(content::ExecJs(wc, script.str()));

  std::string result;
  EXPECT_TRUE(message_queue.WaitForMessage(&result));

  EXPECT_EQ("\"[OK]\"", result);
}

void LoadLegacyFilesInFrontend(DevToolsWindow* window) {
  WebContents* wc = DevToolsWindowTesting::Get(window)->main_web_contents();
  EXPECT_TRUE(content::ExecJs(wc, "uiTests.setupLegacyFilesForTest();"));
}

template <typename... T>
void DispatchOnTestSuite(DevToolsWindow* window,
                         const char* method,
                         T... args) {
  WebContents* wc = DevToolsWindowTesting::Get(window)->main_web_contents();
  // At first check that JavaScript part of the front-end is loaded by
  // checking that global variable uiTests exists(it's created after all js
  // files have been loaded) and has runTest method.
  ASSERT_EQ(
      "function",
      content::EvalJs(
          wc, "'' + (window.uiTests && (typeof uiTests.dispatchOnTestSuite))"))
      << "DevTools front-end is broken.";
  LoadLegacyFilesInFrontend(window);
  DispatchOnTestSuiteSkipCheck(window, method, args...);
}

void RunTestFunction(DevToolsWindow* window, const char* test_name) {
  DispatchOnTestSuite(window, test_name);
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
void SwitchToPanel(DevToolsWindow* window, const char* panel) {
  DispatchOnTestSuite(window, "switchToPanel", panel);
}

void SwitchToExtensionSidebarPane(DevToolsWindow* window,
                                  const char* sidebar_title) {
  DispatchOnTestSuite(window, "switchToExtensionSidebarPane", sidebar_title);
}

// Version of SwitchToPanel that works with extension-created panels.
void SwitchToExtensionPanel(DevToolsWindow* window,
                            const Extension* devtools_extension,
                            const char* panel_name) {
  // The full name is the concatenation of the extension URL (stripped of its
  // trailing '/') and the |panel_name| that was passed to panels.create().
  std::string prefix(base::TrimString(devtools_extension->url().spec(), "/",
                                      base::TRIM_TRAILING));
  SwitchToPanel(window, (prefix + panel_name).c_str());
}

void DisallowDevToolsForForceInstalledExtensions(
    BrowserWindowInterface* browser) {
  browser->GetProfile()->GetPrefs()->SetInteger(
      prefs::kDevToolsAvailability,
      static_cast<int>(policy::DeveloperToolsAvailability::
                           kDisallowedForForceInstalledExtensions));
}

void AllowDevTools(BrowserWindowInterface* browser) {
  browser->GetProfile()->GetPrefs()->SetInteger(
      prefs::kDevToolsAvailability,
      static_cast<int>(policy::DeveloperToolsAvailability::kAllowed));
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

void DisallowDevTools(BrowserWindowInterface* browser) {
  browser->GetProfile()->GetPrefs()->SetInteger(
      prefs::kDevToolsAvailability,
      static_cast<int>(policy::DeveloperToolsAvailability::kDisallowed));
}

scoped_refptr<DevToolsAgentHost> GetOrCreateDevToolsHostForWebContents(
    WebContents* wc) {
  return content::DevToolsAgentHost::GetOrCreateForTab(wc);
}

class TestDevToolsAgentHostClient : public content::DevToolsAgentHostClient {
 public:
  ~TestDevToolsAgentHostClient() override {
    if (agent_host_) {
      agent_host_->DetachClient(this);
    }
  }

  bool Attach(scoped_refptr<content::DevToolsAgentHost> agent_host) {
    agent_host_ = std::move(agent_host);
    return agent_host_->AttachClient(this);
  }

  void DispatchProtocolMessage(content::DevToolsAgentHost* host,
                               base::span<const uint8_t> message) override {}
  void AgentHostClosed(content::DevToolsAgentHost* host) override {
    closed_ = true;
  }
  bool closed() const { return closed_; }

 private:
  scoped_refptr<content::DevToolsAgentHost> agent_host_;
  bool closed_ = false;
};

}  // namespace

class DevToolsTest : public PlatformBrowserTest {
 public:
  DevToolsTest() : window_(nullptr) {}

  void SetUpCommandLine(base::CommandLine* command_line) override {
    PlatformBrowserTest::SetUpCommandLine(command_line);
#if BUILDFLAG(IS_ANDROID)
    // Disable the first-run experience (FRE) to prevent FirstRunActivity from
    // being launched when launching a new activity.
    command_line->AppendSwitch("disable-fre");
#endif
  }

  void SetUpOnMainThread() override {
    // On test environments without an active default network (e.g. Android
    // emulators), NetworkChangeNotifier may report CONNECTION_NONE
    // (IsOffline() == true, navigator.onLine == false). On Android, this
    // causes OfflinePageRequestHandler to intercept reloads of tabs hidden
    // behind an undocked DevTools tab and serve MHTML snapshots instead of
    // live pages. It also prevents emulating offline conditions in DevTools
    // from triggering an 'offline' transition event on existing renderer
    // processes. Mock the connection as online (CONNECTION_WIFI) and notify
    // BrowserOnlineStateObserver to update existing renderer processes.
    scoped_mock_network_change_notifier_ =
        std::make_unique<net::test::ScopedMockNetworkChangeNotifier>();
    scoped_mock_network_change_notifier_->mock_network_change_notifier()
        ->SetConnectionType(net::NetworkChangeNotifier::CONNECTION_WIFI);
    net::NetworkChangeNotifier::NotifyObserversOfMaxBandwidthChangeForTests(
        net::NetworkChangeNotifier::GetMaxBandwidthMbpsForConnectionSubtype(
            net::NetworkChangeNotifier::SUBTYPE_UNKNOWN),
        net::NetworkChangeNotifier::CONNECTION_WIFI);

    // A number of tests expect favicon requests to succeed - otherwise, they'll
    // generate console errors.
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&DevToolsTest::HandleFaviconRequest));
    // LoadNetworkResourceForFrontend depends on "hello.html" from content's
    // test directory.
    embedded_test_server()->ServeFilesFromSourceDirectory("content/test/data");
    ASSERT_TRUE(embedded_test_server()->Start());
    host_resolver()->AddRule("*", "127.0.0.1");
  }

  void TearDownOnMainThread() override {
    if (window_) {
      CloseDevToolsWindow();
    }
    scoped_mock_network_change_notifier_.reset();
  }

 protected:
  static std::unique_ptr<net::test_server::HttpResponse> HandleFaviconRequest(
      const net::test_server::HttpRequest& request) {
    if (request.relative_url != "/favicon.ico") {
      return nullptr;
    }
    // The response doesn't have to be a valid favicon to avoid logging a
    // console error. Any 200 response will do.
    return std::make_unique<net::test_server::BasicHttpResponse>();
  }

  void RunTest(const std::string& test_name, const std::string& test_page) {
    OpenDevToolsWindow(test_page, false);
    RunTestFunction(window_, test_name.c_str());
    CloseDevToolsWindow();
  }

  template <typename... T>
  void RunTestMethod(const char* method, T... args) {
    DispatchOnTestSuiteSkipCheck(window_, method, args...);
  }

  template <typename... T>
  void DispatchAndWait(const char* method, T... args) {
    DispatchOnTestSuiteSkipCheck(window_, "waitForAsync", method, args...);
  }

  void LoadTestPage(const std::string& test_page) {
    GURL url;
    if (base::StartsWith(test_page, "/")) {
      url = embedded_test_server()->GetURL(test_page);
    } else {
      url = GURL(test_page);
    }
    ASSERT_TRUE(content::NavigateToURL(GetInspectedTab(), url));
  }

  void OpenDevToolsWindow(content::WebContents* web_contents,
                          bool is_docked,
                          bool is_under_test = true) {
    window_ = DevToolsWindowTesting::OpenDevToolsWindowSync(
        web_contents, is_docked, is_under_test);
    DevToolsWindowTesting::Get(window_.get())
        ->SetCloseCallback(
            base::BindLambdaForTesting([this]() { window_ = nullptr; }));
  }

  void OpenDevToolsWindow(const std::string& test_page,
                          bool is_docked,
                          bool is_under_test = true) {
    LoadTestPage(test_page);
    OpenDevToolsWindow(GetInspectedTab(), is_docked, is_under_test);
  }

  WebContents* GetInspectedTab() { return GetWebContentsAt(0); }

  WebContents* GetWebContentsAt(int index) {
    tabs::TabInterface* tab =
        TabListInterface::From(browser_window_interface())->GetTab(index);
    return tab ? tab->GetContents() : nullptr;
  }

  void CloseDevToolsWindow() {
    DevToolsWindowTesting::CloseDevToolsWindowSync(window_.ExtractAsDangling());
  }

  WebContents* main_web_contents() {
    return DevToolsWindowTesting::Get(window_)->main_web_contents();
  }

  WebContents* toolbox_web_contents() {
    return DevToolsWindowTesting::Get(window_)->toolbox_web_contents();
  }

  BrowserWindowInterface* browser_window_interface() {
#if BUILDFLAG(IS_ANDROID)
    std::vector<BrowserWindowInterface*> all_browsers =
        GetAllBrowserWindowInterfaces();
    return all_browsers.empty() ? nullptr : all_browsers.front();
#else
    return browser();
#endif
  }

  bool NavigateToURL(content::WebContents* web_contents, const GURL& url) {
    return chrome_test_utils::NavigateToURL(web_contents, url);
  }

  content::WebContents* GetActiveWebContents() {
    if (!browser_window_interface()) {
      return nullptr;
    }
    tabs::TabInterface* active_tab =
        TabListInterface::From(browser_window_interface())->GetActiveTab();
    return active_tab ? active_tab->GetContents() : nullptr;
  }

  raw_ptr<DevToolsWindow> window_;

 private:
  // TODO(https://crbug.com/423465927): Explore a better approach to make the
  // existing tests run with the prewarm feature enabled.
  test::ScopedPrewarmFeatureList scoped_prewarm_feature_list_{
      test::ScopedPrewarmFeatureList::PrewarmState::kDisabled};
  std::unique_ptr<net::test::ScopedMockNetworkChangeNotifier>
      scoped_mock_network_change_notifier_;
};

class SitePerProcessDevToolsTest : public DevToolsTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    DevToolsTest::SetUpCommandLine(command_line);
    content::IsolateAllSitesForTesting(command_line);
  }

  void SetUpOnMainThread() override {
    content::SetupCrossSiteRedirector(embedded_test_server());
    DevToolsTest::SetUpOnMainThread();
  }
};

#if !BUILDFLAG(IS_ANDROID)
// Used to block until a dev tools window gets beforeunload event.
class DevToolsWindowBeforeUnloadObserver : public content::WebContentsObserver {
 public:
  explicit DevToolsWindowBeforeUnloadObserver(DevToolsWindow*);

  DevToolsWindowBeforeUnloadObserver(
      const DevToolsWindowBeforeUnloadObserver&) = delete;
  DevToolsWindowBeforeUnloadObserver& operator=(
      const DevToolsWindowBeforeUnloadObserver&) = delete;

  void Wait();

 private:
  // Invoked when the beforeunload handler fires.
  void BeforeUnloadFired(bool proceed) override;

  bool m_fired;
  scoped_refptr<content::MessageLoopRunner> message_loop_runner_;
};

DevToolsWindowBeforeUnloadObserver::DevToolsWindowBeforeUnloadObserver(
    DevToolsWindow* devtools_window)
    : WebContentsObserver(
          DevToolsWindowTesting::Get(devtools_window)->main_web_contents()),
      m_fired(false) {}

void DevToolsWindowBeforeUnloadObserver::Wait() {
  if (m_fired) {
    return;
  }
  message_loop_runner_ = base::MakeRefCounted<content::MessageLoopRunner>();
  message_loop_runner_->Run();
}

void DevToolsWindowBeforeUnloadObserver::BeforeUnloadFired(bool proceed) {
  m_fired = true;
  if (message_loop_runner_.get()) {
    message_loop_runner_->Quit();
  }
}

class DevToolsBeforeUnloadTest : public DevToolsTest {
 public:
  void CloseInspectedTab() {
    browser()->tab_strip_model()->CloseWebContentsAt(0,
                                                     TabCloseTypes::CLOSE_NONE);
  }

  void CloseDevToolsWindowAsync() {
    DevToolsWindowTesting::CloseDevToolsWindow(window_);
  }

  void CloseInspectedBrowser() { chrome::CloseWindow(browser()); }

 protected:
  void InjectBeforeUnloadListener(content::WebContents* web_contents) {
    ASSERT_TRUE(
        content::ExecJs(web_contents,
                        "window.addEventListener('beforeunload',"
                        "function(event) { event.returnValue = 'Foo'; });"));
    content::PrepContentsForBeforeUnloadTest(web_contents);
  }

  void RunBeforeUnloadTest(bool is_docked,
                           base::RepeatingClosure close_method,
                           bool wait_for_browser_close = true) {
    OpenDevToolsWindow(kDebuggerTestPage, is_docked);
    auto runner = base::MakeRefCounted<content::MessageLoopRunner>();
    DevToolsWindowTesting::Get(window_)->SetCloseCallback(
        base::BindLambdaForTesting([this, runner]() {
          window_ = nullptr;
          runner->Quit();
        }));
    InjectBeforeUnloadListener(main_web_contents());
    {
      DevToolsWindowBeforeUnloadObserver before_unload_observer(window_);
      close_method.Run();
      CancelModalDialog();
      before_unload_observer.Wait();
    }
    {
      std::optional<ui_test_utils::BrowserDestroyedObserver> observer;
      if (wait_for_browser_close) {
        observer.emplace(browser());
      }
      close_method.Run();
      AcceptModalDialog();
      if (observer) {
        observer->Wait();
      }
    }
    runner->Run();
  }

  DevToolsWindow* OpenDevToolWindowOnWebContents(content::WebContents* contents,
                                                 bool is_docked) {
    DevToolsWindow* window =
        DevToolsWindowTesting::OpenDevToolsWindowSync(contents, is_docked);
    return window;
  }

  void OpenDevToolsPopupWindow(DevToolsWindow* devtools_window) {
    ASSERT_TRUE(content::ExecJs(
        DevToolsWindowTesting::Get(devtools_window)->main_web_contents(),
        "window.open(\"\", \"\", \"location=0\");"));
    WebContents* const popup_contents =
        GetLastActiveBrowserWindowInterfaceWithAnyProfile()
            ->GetTabStripModel()
            ->GetActiveWebContents();
    content::WaitForLoadStop(popup_contents);
  }

  void CloseDevToolsPopupWindow(DevToolsWindow* devtools_window) {
    DevToolsWindowTesting::CloseDevToolsWindowSync(devtools_window);
  }

  void AcceptModalDialog() {
    AppModalDialogView* view = GetDialog();
    view->AcceptAppModalDialog();
  }

  void CancelModalDialog() {
    AppModalDialogView* view = GetDialog();
    view->CancelAppModalDialog();
  }

  AppModalDialogView* GetDialog() {
    javascript_dialogs::AppModalDialogController* dialog =
        ui_test_utils::WaitForAppModalDialog();
    AppModalDialogView* view = dialog->view();
    EXPECT_TRUE(view);
    return view;
  }
};
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)

constexpr char kPublicKey[] =
    "MIGfMA0GCSqGSIb3DQEBAQUAA4GNADCBiQKBgQC8c4fBSPZ6utYoZ8NiWF/"
    "DSaimBhihjwgOsskyleFGaurhi3TDClTVSGPxNkgCzrz0wACML7M4aNjpd05qupdbR2d294j"
    "kDuI7caxEGUucpP7GJRRHnm8Sx+"
    "y0ury28n8jbN0PnInKKWcxpIXXmNQyC19HBuO3QIeUq9Dqc+7YFQIDAQAB";

// Base class for DevTools tests that test devtools functionality for
// extensions and content scripts.
class DevToolsExtensionTest : public DevToolsTest {
 public:
  DevToolsExtensionTest()
      : test_extensions_dir_(
            base::PathService::CheckedGet(chrome::DIR_TEST_DATA)
                .AppendASCII("devtools")
                .AppendASCII("extensions")) {}

 protected:
  // Load an extension from test\data\devtools\extensions\<extension_name>
  void LoadExtension(const char* extension_name) {
    base::FilePath path = test_extensions_dir_.AppendASCII(extension_name);
    ASSERT_TRUE(LoadExtensionFromPath(path)) << "Failed to load extension.";
  }

  const Extension* LoadExtensionFromPath(const base::FilePath& path,
                                         bool allow_file_access = false) {
    extensions::ExtensionRegistry* registry =
        extensions::ExtensionRegistry::Get(GetProfile());
    extensions::TestExtensionRegistryObserver observer(registry);
    auto installer = extensions::UnpackedInstaller::Create(GetProfile());
    installer->set_allow_file_access(allow_file_access);
    installer->Load(path);
    observer.WaitForExtensionLoaded();

    // Wait for any additional extension views to load.
    extensions::ChromeExtensionTestNotificationObserver(GetProfile())
        .WaitForExtensionViewsToLoad();

    return GetExtensionByPath(registry->enabled_extensions(), path);
  }

  base::DictValue BuildExtensionManifest(const std::string& name,
                                         const std::string& devtools_page = "",
                                         const std::string& key = "") {
    auto manifest = base::DictValue()
                        .Set("name", name)
                        .Set("version", "1")
                        .Set("manifest_version", 2)
                        // simple_test_page.html is currently the only page
                        // referenced outside of its own extension in the tests
                        .Set("web_accessible_resources",
                             base::ListValue()
                                 .Append("simple_test_page.html")
                                 .Append("source.map"));

    // If |devtools_page| isn't empty, make it a devtools extension in the
    // manifest.
    if (!devtools_page.empty()) {
      manifest.Set("devtools_page", devtools_page);
    }
    if (!key.empty()) {
      manifest.Set("key", key);
    }
    return manifest;
  }

  // Builds an extension populated with a bunch of test
  // pages. |name| is the extension name to use in the manifest.
  // |devtools_page|, if non-empty, indicates which test page should be be
  // listed as a devtools_page in the manifest.  If |devtools_page| is empty, a
  // non-devtools extension is created instead. |panel_iframe_src| controls the
  // src= attribute of the <iframe> element in the 'panel.html' test page.
  extensions::TestExtensionDir& BuildExtensionForTest(
      const std::string& name,
      const std::string& devtools_page,
      const std::string& panel_iframe_src) {
    test_extension_dirs_.emplace_back();
    extensions::TestExtensionDir& dir = test_extension_dirs_.back();

    dir.WriteManifest(BuildExtensionManifest(name, devtools_page));

    GURL http_frame_url =
        embedded_test_server()->GetURL("a.com", "/popup_iframe.html");

    // If this is a devtools extension, |devtools_page| will indicate which of
    // these devtools_pages will end up being used.  Different tests use
    // different devtools_pages.
    dir.WriteFile(FILE_PATH_LITERAL("web_devtools_page.html"),
                  "<html><body><iframe src='" + http_frame_url.spec() +
                      "'></iframe></body></html>");

    dir.WriteFile(FILE_PATH_LITERAL("simple_devtools_page.html"),
                  "<html><body></body></html>");

    dir.WriteFile(
        FILE_PATH_LITERAL("panel_devtools_page.html"),
        "<html><head><script "
        "src='panel_devtools_page.js'></script></head><body></body></html>");

    dir.WriteFile(FILE_PATH_LITERAL("panel_devtools_page.js"),
                  "chrome.devtools.panels.create('iframe-panel',\n"
                  "    null,\n"
                  "    'panel.html',\n"
                  "    function(panel) {\n"
                  "      chrome.devtools.inspectedWindow.eval(\n"
                  "        'console.log(\"PASS\")');\n"
                  "    }\n"
                  ");\n");

    dir.WriteFile(FILE_PATH_LITERAL("source.map"),
                  R"({"version":3,"sources":["foo.js"],"mappings":"AAyCAA"})");

    dir.WriteFile(FILE_PATH_LITERAL("sidebarpane_devtools_page.html"),
                  "<html><head><script src='sidebarpane_devtools_page.js'>"
                  "</script></head><body></body></html>");

    dir.WriteFile(
        FILE_PATH_LITERAL("sidebarpane_devtools_page.js"),
        "chrome.devtools.panels.elements.createSidebarPane('iframe-pane',\n"
        "    function(sidebar) {\n"
        "      chrome.devtools.inspectedWindow.eval(\n"
        "        'console.log(\"PASS\")');\n"
        "      sidebar.setPage('panel.html');\n"
        "    }\n"
        ");\n");

    dir.WriteFile(FILE_PATH_LITERAL("panel.html"),
                  "<html><body><iframe src='" + panel_iframe_src +
                      "'></iframe></body></html>");

    dir.WriteFile(FILE_PATH_LITERAL("simple_test_page.html"),
                  "<html><body>This is a test</body></html>");

    GURL web_url = embedded_test_server()->GetURL("a.com", "/title3.html");

    dir.WriteFile(FILE_PATH_LITERAL("multi_frame_page.html"),
                  "<html><body><iframe src='about:blank'>"
                  "</iframe><iframe src='data:text/html,foo'>"
                  "</iframe><iframe src='" +
                      web_url.spec() + "'></iframe></body></html>");
    return dir;
  }

  // Loads a dynamically generated extension populated with a bunch of test
  // pages.
  const Extension* LoadExtensionForTest(const std::string& name,
                                        const std::string& devtools_page,
                                        const std::string& panel_iframe_src) {
    extensions::TestExtensionDir& dir =
        BuildExtensionForTest(name, devtools_page, panel_iframe_src);
    return LoadExtensionFromPath(dir.UnpackedPath());
  }

  std::string BuildComponentExtension() {
    extensions::ComponentLoader* component_loader =
        extensions::ComponentLoader::Get(GetProfile());
    extensions::ExtensionRegistry* extension_registry =
        extensions::ExtensionRegistry::Get(GetProfile());

    extensions::TestExtensionDir& extension_dir =
        BuildExtensionForTest("Component extension", "" /* devtools_page */,
                              "" /* panel_iframe_src */);
    auto manifest = BuildExtensionManifest("Component extension",
                                           "" /* devtools_page */, kPublicKey);
    component_loader->set_ignore_allowlist_for_testing(true);
    std::string extension_id = component_loader->Add(
        std::move(manifest), extension_dir.UnpackedPath());
    EXPECT_TRUE(extension_registry->enabled_extensions().GetByID(extension_id));
    return extension_id;
  }

  const base::FilePath test_extensions_dir_;

 private:
  const Extension* GetExtensionByPath(
      const extensions::ExtensionSet& extensions,
      const base::FilePath& path) {
    base::ScopedAllowBlockingForTesting allow_blocking;
    base::FilePath extension_path = base::MakeAbsoluteFilePath(path);
    EXPECT_TRUE(!extension_path.empty());
    for (const scoped_refptr<const Extension>& extension : extensions) {
      if (extension->path() == extension_path) {
        return extension.get();
      }
    }
    return nullptr;
  }

  // Use std::deque to avoid dangling references to existing elements.
  std::deque<extensions::TestExtensionDir> test_extension_dirs_;

  // TODO(https://crbug.com/40804030): Remove this when updated to use MV3.
  extensions::ScopedTestMV2Enabler mv2_enabler_;
};

#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

#if BUILDFLAG(ENABLE_EXTENSIONS)

class DevToolsExperimentalExtensionTest : public DevToolsExtensionTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(
        extensions::switches::kEnableExperimentalExtensionApis);
  }
};

#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)

class DevToolsServiceWorkerExtensionTest : public PlatformBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    PlatformBrowserTest::SetUpOnMainThread();
    Profile* profile = GetProfile();
    extension_registrar_ = extensions::ExtensionRegistrar::Get(profile);
    extension_registry_ = extensions::ExtensionRegistry::Get(profile);
  }

  void TearDownOnMainThread() override {
    extension_registry_ = nullptr;
    extension_registrar_ = nullptr;
    PlatformBrowserTest::TearDownOnMainThread();
  }

  const extensions::Extension* LoadExtension(base::FilePath extension_path) {
    extensions::TestExtensionRegistryObserver observer(extension_registry_);
    ExtensionTestMessageListener activated_listener("WORKER_ACTIVATED");
    extensions::UnpackedInstaller::Create(GetProfile())->Load(extension_path);
    observer.WaitForExtensionLoaded();
    const extensions::Extension* extension = nullptr;
    for (const auto& enabled_extension :
         extension_registry_->enabled_extensions()) {
      if (enabled_extension->path() == extension_path) {
        extension = enabled_extension.get();
        break;
      }
    }
    CHECK(extension) << "Failed to find loaded extension " << extension_path;
    EXPECT_TRUE(activated_listener.WaitUntilSatisfied());
    return extension;
  }

  scoped_refptr<DevToolsAgentHost> FindExtensionHost(const std::string& id) {
    for (auto& host : DevToolsAgentHost::GetOrCreateAll()) {
      if (host->GetType() == DevToolsAgentHost::kTypeServiceWorker &&
          host->GetURL().GetHost() == id) {
        return host;
      }
    }
    return nullptr;
  }

  void OpenDevToolsWindow(scoped_refptr<DevToolsAgentHost> host) {
    window_ = DevToolsWindowTesting::OpenDevToolsWindowSync(GetProfile(), host);
  }

  void CloseDevToolsWindow() {
    DevToolsWindowTesting::CloseDevToolsWindowSync(window_.ExtractAsDangling());
  }

  raw_ptr<DevToolsWindow> window_ = nullptr;
  raw_ptr<extensions::ExtensionRegistrar, DanglingUntriaged>
      extension_registrar_ = nullptr;
  raw_ptr<extensions::ExtensionRegistry, DanglingUntriaged>
      extension_registry_ = nullptr;
};

// TODO(crbug.com/40943436): Fix the memory leak and enable the test.
#if defined(LEAK_SANITIZER) && BUILDFLAG(IS_LINUX)
#define MAYBE_AttachOnReload DISABLED_AttachOnReload
#else
#define MAYBE_AttachOnReload AttachOnReload
#endif
IN_PROC_BROWSER_TEST_F(DevToolsServiceWorkerExtensionTest,
                       MAYBE_AttachOnReload) {
  base::FilePath extension_path =
      base::PathService::CheckedGet(chrome::DIR_TEST_DATA)
          .AppendASCII("devtools")
          .AppendASCII("extensions")
          .AppendASCII("service_worker");
  std::string extension_id;
  {
    const extensions::Extension* extension = LoadExtension(extension_path);
    extension_id = extension->id();
  }
  scoped_refptr<DevToolsAgentHost> host = FindExtensionHost(extension_id);
  ASSERT_TRUE(host);
  OpenDevToolsWindow(host);
  extension_registrar_->ReloadExtension(extension_id);
  RunTestFunction(window_, "waitForTestResultsInConsole");
  CloseDevToolsWindow();
}

#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

class WorkerDevToolsTest : public PlatformBrowserTest {
 public:
  WorkerDevToolsTest() : window_(nullptr) {}

  void SetUpOnMainThread() override {
    ASSERT_TRUE(embedded_test_server()->Start());
  }

 protected:
  class WorkerCreationObserver : public DevToolsAgentHostObserver {
   public:
    WorkerCreationObserver(const std::string& path,
                           scoped_refptr<DevToolsAgentHost>* out_host,
                           base::OnceClosure quit)
        : path_(path), out_host_(out_host), quit_(std::move(quit)) {
      DevToolsAgentHost::AddObserver(this);
    }

   private:
    ~WorkerCreationObserver() override {
      DevToolsAgentHost::RemoveObserver(this);
    }

    void DevToolsAgentHostCreated(DevToolsAgentHost* host) override {
      if (host->GetType() == DevToolsAgentHost::kTypeSharedWorker &&
          host->GetURL().GetPath().rfind(path_) != std::string::npos) {
        *out_host_ = host;
        content::GetUIThreadTaskRunner({})->PostTask(FROM_HERE,
                                                     std::move(quit_));
        delete this;
      }
    }

    std::string path_;
    raw_ptr<scoped_refptr<DevToolsAgentHost>> out_host_;
    base::OnceClosure quit_;
  };

  static scoped_refptr<DevToolsAgentHost> WaitForFirstSharedWorker(
      const char* path) {
    for (auto& host : DevToolsAgentHost::GetOrCreateAll()) {
      if (host->GetType() == DevToolsAgentHost::kTypeSharedWorker &&
          host->GetURL().GetPath().rfind(path) != std::string::npos) {
        return host;
      }
    }
    scoped_refptr<DevToolsAgentHost> host;
    base::RunLoop run_loop;
    new WorkerCreationObserver(path, &host, run_loop.QuitWhenIdleClosure());
    run_loop.Run();
    return host;
  }

  void OpenDevToolsWindow(scoped_refptr<DevToolsAgentHost> agent_host) {
    Profile* profile = chrome_test_utils::GetProfile(this);
    window_ =
        DevToolsWindowTesting::OpenDevToolsWindowSync(profile, agent_host);
  }

  void CloseDevToolsWindow() {
    DevToolsWindowTesting::CloseDevToolsWindowSync(window_.ExtractAsDangling());
  }

  raw_ptr<DevToolsWindow> window_;
};

#if !BUILDFLAG(IS_ANDROID)
// Tests that BeforeUnload event gets called on docked devtools if
// we try to close them.
IN_PROC_BROWSER_TEST_F(DevToolsBeforeUnloadTest, TestDockedDevToolsClose) {
  RunBeforeUnloadTest(
      true,
      base::BindRepeating(&DevToolsBeforeUnloadTest::CloseDevToolsWindowAsync,
                          base::Unretained(this)),
      false);
}

// Tests that BeforeUnload event gets called on docked devtools if
// we try to close the inspected page.
//
// TODO(crbug.com/40679397): Flaky on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_TestDockedDevToolsInspectedTabClose \
  DISABLED_TestDockedDevToolsInspectedTabClose
#else
#define MAYBE_TestDockedDevToolsInspectedTabClose \
  TestDockedDevToolsInspectedTabClose
#endif
IN_PROC_BROWSER_TEST_F(DevToolsBeforeUnloadTest,
                       MAYBE_TestDockedDevToolsInspectedTabClose) {
  RunBeforeUnloadTest(
      true, base::BindRepeating(&DevToolsBeforeUnloadTest::CloseInspectedTab,
                                base::Unretained(this)));
}

// Tests that BeforeUnload event gets called on docked devtools if
// we try to close the inspected browser.
IN_PROC_BROWSER_TEST_F(DevToolsBeforeUnloadTest,
                       TestDockedDevToolsInspectedBrowserClose) {
  RunBeforeUnloadTest(
      true,
      base::BindRepeating(&DevToolsBeforeUnloadTest::CloseInspectedBrowser,
                          base::Unretained(this)));
}

// Tests that BeforeUnload event gets called on undocked devtools if
// we try to close them.
// TODO(crbug.com/589945986): Flaky on Linux and Windows.
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
#define MAYBE_TestUndockedDevToolsClose DISABLED_TestUndockedDevToolsClose
#else
#define MAYBE_TestUndockedDevToolsClose TestUndockedDevToolsClose
#endif
IN_PROC_BROWSER_TEST_F(DevToolsBeforeUnloadTest,
                       MAYBE_TestUndockedDevToolsClose) {
  RunBeforeUnloadTest(
      false,
      base::BindRepeating(&DevToolsBeforeUnloadTest::CloseDevToolsWindowAsync,
                          base::Unretained(this)),
      false);
}

// Tests that BeforeUnload event gets called on undocked devtools if
// we try to close the inspected page.
IN_PROC_BROWSER_TEST_F(DevToolsBeforeUnloadTest,
                       TestUndockedDevToolsInspectedTabClose) {
  RunBeforeUnloadTest(
      false, base::BindRepeating(&DevToolsBeforeUnloadTest::CloseInspectedTab,
                                 base::Unretained(this)));
}

// Tests that BeforeUnload event gets called on undocked devtools if
// we try to close the inspected browser.
IN_PROC_BROWSER_TEST_F(DevToolsBeforeUnloadTest,
                       TestUndockedDevToolsInspectedBrowserClose) {
  RunBeforeUnloadTest(
      false,
      base::BindRepeating(&DevToolsBeforeUnloadTest::CloseInspectedBrowser,
                          base::Unretained(this)));
}

// Tests that BeforeUnload event gets called on undocked devtools if
// we try to exit application.
IN_PROC_BROWSER_TEST_F(DevToolsBeforeUnloadTest,
                       TestUndockedDevToolsApplicationClose) {
  RunBeforeUnloadTest(false, base::BindRepeating(&chrome::CloseAllBrowsers));
}

// Tests that inspected tab gets closed if devtools renderer
// becomes unresponsive during beforeunload event interception.
// @see http://crbug.com/40342467
// Disabled because of http://crbug.com/40382556
IN_PROC_BROWSER_TEST_F(DevToolsBeforeUnloadTest,
                       DISABLED_TestUndockedDevToolsUnresponsive) {
  LoadTestPage(kDebuggerTestPage);
  DevToolsWindow* devtools_window =
      OpenDevToolWindowOnWebContents(GetInspectedTab(), false);

  auto runner = base::MakeRefCounted<content::MessageLoopRunner>();
  DevToolsWindowTesting::Get(devtools_window)
      ->SetCloseCallback(runner->QuitClosure());

  ASSERT_TRUE(content::ExecJs(
      DevToolsWindowTesting::Get(devtools_window)->main_web_contents(),
      "window.addEventListener('beforeunload',"
      "function(event) { while (true); });"));
  CloseInspectedTab();
  runner->Run();
}

// Tests that closing worker inspector window does not cause browser crash
// @see http://crbug.com/41076636
// TODO(crbug.com/40703256): Disabled due to flakiness.
IN_PROC_BROWSER_TEST_F(DevToolsBeforeUnloadTest,
                       DISABLED_TestWorkerWindowClosing) {
  LoadTestPage(kDebuggerTestPage);
  DevToolsWindow* devtools_window =
      OpenDevToolWindowOnWebContents(GetInspectedTab(), false);

  OpenDevToolsPopupWindow(devtools_window);
  CloseDevToolsPopupWindow(devtools_window);
}

// Tests that BeforeUnload event gets called on devtools that are opened
// on another devtools.
// TODO(crbug.com/40645764): Re-enable this test.
IN_PROC_BROWSER_TEST_F(DevToolsBeforeUnloadTest,
                       DISABLED_TestDevToolsOnDevTools) {
  LoadTestPage(kDebuggerTestPage);

  std::vector<DevToolsWindow*> windows;
  std::vector<std::unique_ptr<content::WebContentsDestroyedWatcher>>
      close_observers;
  content::WebContents* inspected_web_contents = GetInspectedTab();
  for (int i = 0; i < 3; ++i) {
    DevToolsWindow* devtools_window =
        OpenDevToolWindowOnWebContents(inspected_web_contents, i == 0);
    windows.push_back(devtools_window);
    close_observers.push_back(
        std::make_unique<content::WebContentsDestroyedWatcher>(
            DevToolsWindowTesting::Get(devtools_window)->main_web_contents()));
    inspected_web_contents =
        DevToolsWindowTesting::Get(devtools_window)->main_web_contents();
  }

  InjectBeforeUnloadListener(
      DevToolsWindowTesting::Get(windows[0])->main_web_contents());
  InjectBeforeUnloadListener(
      DevToolsWindowTesting::Get(windows[2])->main_web_contents());
  // Try to close second devtools.
  {
    chrome::CloseWindow(DevToolsWindowTesting::Get(windows[1])->browser());
    CancelModalDialog();
    base::RunLoop().RunUntilIdle();
    // The second devtools hasn't closed.
    EXPECT_EQ(windows[1],
              DevToolsWindow::GetInstanceForInspectedWebContents(
                  DevToolsWindowTesting::Get(windows[0])->main_web_contents()));
  }
  // Try to close browser window.
  {
    EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
    chrome::CloseWindow(browser());
    AcceptModalDialog();
    CancelModalDialog();
    base::RunLoop().RunUntilIdle();
    EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  }
  // Try to exit application.
  {
    ui_test_utils::BrowserDestroyedObserver observer(browser());
    chrome::CloseAllBrowsers();
    AcceptModalDialog();
    AcceptModalDialog();
    observer.Wait();
  }
  for (auto& close_observer : close_observers) {
    close_observer->Wait();
  }
}

// Runs `on_browser_created` the first time a browser is created and records the
// new browser.
class CloseDevToolsOnBrowserCreated : public BrowserCollectionObserver {
 public:
  explicit CloseDevToolsOnBrowserCreated(
      base::OnceCallback<void(BrowserWindowInterface*)> on_browser_created)
      : on_browser_created_(std::move(on_browser_created)) {
    observation_.Observe(GlobalBrowserCollection::GetInstance());
  }

  // BrowserCollectionObserver:
  void OnBrowserCreated(BrowserWindowInterface* browser) override {
    observation_.Reset();
    created_browser_ = browser->GetWeakPtr();
    std::move(on_browser_created_).Run(browser);
    handled_ = true;
  }

  bool handled() const { return handled_; }
  base::WeakPtr<BrowserWindowInterface> created_browser() {
    return created_browser_;
  }

 private:
  base::OnceCallback<void(BrowserWindowInterface*)> on_browser_created_;
  bool handled_ = false;
  base::WeakPtr<BrowserWindowInterface> created_browser_;
  base::ScopedObservation<GlobalBrowserCollection, BrowserCollectionObserver>
      observation_{this};
};

IN_PROC_BROWSER_TEST_F(DevToolsTest, DevToolsClosedDuringBrowserCreation) {
  // DevTools can't be docked to app windows, so its browser is created
  // synchronously.
  BrowserWindowInterface* const app_browser =
      CreateBrowserForApp("app", GetProfile());
  WebContents* const contents =
      app_browser->GetTabStripModel()->GetActiveWebContents();

  CloseDevToolsOnBrowserCreated closer(
      base::BindLambdaForTesting([contents](BrowserWindowInterface*) {
        DevToolsWindow* window =
            DevToolsWindow::GetInstanceForInspectedWebContents(contents);
        ASSERT_TRUE(window);
        DevToolsWindowTesting::Get(window)->main_web_contents()->Close();
      }));
  DevToolsWindow::OpenDevToolsWindow(contents,
                                     DevToolsOpenedByAction::kUnknown);
  EXPECT_TRUE(closer.handled());
  EXPECT_FALSE(DevToolsWindow::GetInstanceForInspectedWebContents(contents));

  // The new browser has no tabs, so it should be closed.
  EXPECT_TRUE(base::test::RunUntil([&] { return !closer.created_browser(); }));
}

IN_PROC_BROWSER_TEST_F(DevToolsTest,
                       DevToolsClosedDuringBrowserCreationOnLoadCompleted) {
  base::DictValue prefs;
  prefs.Set("currentDockState", "\"undocked\"");
  GetProfile()->GetPrefs()->SetDict(prefs::kDevToolsPreferences,
                                    std::move(prefs));

  WebContents* const contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  CloseDevToolsOnBrowserCreated closer(
      base::BindLambdaForTesting([contents](BrowserWindowInterface*) {
        DevToolsWindow* window =
            DevToolsWindow::GetInstanceForInspectedWebContents(contents);
        ASSERT_TRUE(window);
        DevToolsWindowTesting::Get(window)->main_web_contents()->Close();
      }));

  // Dockable windows defer browser creation until LoadCompleted().
  DevToolsWindow::OpenDevToolsWindow(contents,
                                     DevToolsOpenedByAction::kUnknown);
  DevToolsWindow* window =
      DevToolsWindow::GetInstanceForInspectedWebContents(contents);
  ASSERT_TRUE(window);
  bool load_completed_ran = false;
  window->SetLoadCompletedCallback(
      base::BindLambdaForTesting([&] { load_completed_ran = true; }));

  EXPECT_TRUE(base::test::RunUntil([&] { return closer.handled(); }));
  EXPECT_FALSE(load_completed_ran);
  EXPECT_FALSE(DevToolsWindow::GetInstanceForInspectedWebContents(contents));
  EXPECT_TRUE(base::test::RunUntil([&] { return !closer.created_browser(); }));
}

IN_PROC_BROWSER_TEST_F(DevToolsTest, DevToolsClosingDuringBrowserCreation) {
  base::DictValue prefs;
  prefs.Set("currentDockState", "\"undocked\"");
  GetProfile()->GetPrefs()->SetDict(prefs::kDevToolsPreferences,
                                    std::move(prefs));

  // Open a second tab so closing it doesn't close the test browser.
  ASSERT_TRUE(AddTabAtIndexToBrowser(browser(), 1, GURL("about:blank"),
                                     ui::PAGE_TRANSITION_TYPED, true));
  WebContents* const contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  base::WeakPtr<WebContents> devtools_contents;
  base::RunLoop run_loop;
  CloseDevToolsOnBrowserCreated closer(
      base::BindLambdaForTesting([&](BrowserWindowInterface*) {
        DevToolsWindow* window =
            DevToolsWindow::GetInstanceForInspectedWebContents(contents);
        ASSERT_TRUE(window);
        devtools_contents = DevToolsWindowTesting::Get(window)
                                ->main_web_contents()
                                ->GetWeakPtr();
        // Destroying the inspected tab transitions DevToolsWindow to kClosing
        // while its frontend WebContents closes asynchronously.
        browser()->GetTabStripModel()->DetachAndDeleteWebContentsAt(1);
        EXPECT_TRUE(devtools_contents);
        run_loop.Quit();
      }));

  DevToolsWindow::OpenDevToolsWindow(contents,
                                     DevToolsOpenedByAction::kUnknown);
  run_loop.Run();
  EXPECT_TRUE(closer.handled());
  if (closer.created_browser()) {
    EXPECT_TRUE(closer.created_browser()->GetTabStripModel()->empty());
  }
  EXPECT_TRUE(base::test::RunUntil([&] { return !closer.created_browser(); }));
  EXPECT_TRUE(base::test::RunUntil([&] { return !devtools_contents; }));
}

IN_PROC_BROWSER_TEST_F(DevToolsTest, DevToolsDockedDuringBrowserCreation) {
  WebContents* const contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  CloseDevToolsOnBrowserCreated closer(
      base::BindLambdaForTesting([contents](BrowserWindowInterface*) {
        DevToolsUIBindings::Delegate* window =
            DevToolsWindow::GetInstanceForInspectedWebContents(contents);
        ASSERT_TRUE(window);
        window->SetIsDocked(true);
      }));

  DevToolsWindow* window = DevToolsWindowTesting::OpenDevToolsWindowSync(
      contents, /*is_docked=*/false);
  EXPECT_TRUE(closer.handled());
  EXPECT_TRUE(window->IsDocked());
  EXPECT_FALSE(DevToolsWindowTesting::Get(window)->browser());
  EXPECT_TRUE(base::test::RunUntil([&] { return !closer.created_browser(); }));
  DevToolsWindowTesting::CloseDevToolsWindowSync(window);
}

IN_PROC_BROWSER_TEST_F(DevToolsTest,
                       DockedDevToolsDoesNotTransientlyHideContents) {
  class VisibilityObserver : public content::WebContentsObserver {
   public:
    explicit VisibilityObserver(WebContents* contents)
        : content::WebContentsObserver(contents),
          initial_visibility_(contents->GetVisibility()) {}

    void OnVisibilityChanged(content::Visibility visibility) override {
      events_.push_back(visibility);
    }

    content::Visibility initial_visibility() const {
      return initial_visibility_;
    }
    const std::vector<content::Visibility>& events() const { return events_; }

   private:
    const content::Visibility initial_visibility_;
    std::vector<content::Visibility> events_;
  };

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));
  RunScheduledLayouts();

  auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view->IsDrawn());
  views::WebView* devtools_view =
      browser_view->GetActiveContentsContainerView()->devtools_web_view();
  ASSERT_FALSE(devtools_view->web_contents());
  ASSERT_FALSE(devtools_view->IsDrawn());

  // Observe from creation, before attaching DevTools to the hidden WebView can
  // synchronously emit a transient show/hide pair.
  std::map<WebContents*, std::unique_ptr<VisibilityObserver>> observers;
  auto creation_subscription = content::RegisterWebContentsCreationCallback(
      base::BindLambdaForTesting([&](WebContents* contents) {
        observers.emplace(contents,
                          std::make_unique<VisibilityObserver>(contents));
      }));
  int attachment_count = 0;
  auto attachment_subscription = devtools_view->AddWebContentsAttachedCallback(
      base::BindLambdaForTesting([&](views::WebView* web_view) {
        ++attachment_count;
        EXPECT_FALSE(web_view->IsDrawn());
      }));

  OpenDevToolsWindow(GetInspectedTab(), /*is_docked=*/true);
  ASSERT_TRUE(window_);
  RunScheduledLayouts();

  WebContents* const devtools_contents = main_web_contents();
  ASSERT_EQ(devtools_view->web_contents(), devtools_contents);
  ASSERT_EQ(attachment_count, 1);
  ASSERT_TRUE(devtools_view->IsDrawn());
  const auto observer = observers.find(devtools_contents);
  ASSERT_NE(observer, observers.end());
  // Require initially visible contents to keep coverage of the macOS
  // attachment regression, which initially hidden contents would mask.
  ASSERT_EQ(observer->second->initial_visibility(),
            content::Visibility::VISIBLE);
  EXPECT_EQ(devtools_contents->GetVisibility(), content::Visibility::VISIBLE);
  EXPECT_THAT(observer->second->events(),
              testing::ElementsAre(content::Visibility::VISIBLE));
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Tests scripts panel showing.
IN_PROC_BROWSER_TEST_F(DevToolsTest, TestShowScriptsTab) {
  RunTest("testShowScriptsTab", kDebuggerTestPage);
}

// Tests recorder panel showing.
IN_PROC_BROWSER_TEST_F(DevToolsTest, TestShowRecorderTab) {
  RunTest("testShowRecorderTab", kDebuggerTestPage);
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)

// Tests that chrome.devtools extension is correctly exposed.
IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest, TestDevToolsExtensionAPI) {
  LoadExtension("devtools_extension");
  RunTest("waitForTestResultsInConsole", kArbitraryPage);
}

class DevtoolsPanelForceUpdateTest : public DevToolsExtensionTest,
                                     public testing::WithParamInterface<bool> {
 public:
  DevtoolsPanelForceUpdateTest() = default;
};

// Tests that, for a extension using the devtools api to create a custom
// devtools panel, we can navigate to the panel successfully (whether devtools
// force update is enabled or not). Also confirms that we can manually browse to
// an extension resource file before and after loading devtools. Regression test
// for crbug.com/333670353.
//
// TODO(crbug.com/425990330): Flaky on multiple platforms.
IN_PROC_BROWSER_TEST_P(DevtoolsPanelForceUpdateTest,
                       DISABLED_NavigateToDevtoolsPanel) {
  // Install devtools panel extension.
  const Extension* extension = LoadExtensionFromPath(
      test_extensions_dir_.AppendASCII("devtools_extension_force_update"));
  ASSERT_TRUE(extension) << "Failed to load extension.";

  // Manually navigate to an extension resource page to confirm the extension
  // resource can be loaded.
  GURL extension_resource_url =
      GURL(base::StringPrintf("chrome-extension://%s/extension_resource.html",
                              extension->id().c_str()));
  ExtensionTestMessageListener extension_resource_loaded_listener(
      "extension_resource.html loaded");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), extension_resource_url));
  {
    SCOPED_TRACE("waiting for extension resource to load");
    ASSERT_TRUE(extension_resource_loaded_listener.WaitUntilSatisfied());
  }

  // Set whether the devtools panel has the "Update on reload" checkbox checked.
  bool force_update_service_workers = GetParam();
  content::ServiceWorkerContext* service_worker_context =
      extensions::service_worker_test_utils::GetServiceWorkerContext(
          browser_window_interface()->GetProfile());
  ASSERT_TRUE(service_worker_context);
  service_worker_context->SetForceUpdateOnPageLoadForTesting(
      force_update_service_workers);

  // Open the devtools panel/window on an arbitrary page.
  OpenDevToolsWindow(kDebuggerTestPage, /*is_docked=*/true);

  // Navigate to the extension's custom devtools panel.
  ExtensionTestMessageListener extension_test_panel_loaded_listener(
      "extension devtools panel loaded");
  SwitchToExtensionPanel(window_, extension, "TestPanel");
  {
    SCOPED_TRACE(
        "Waiting for the panel extension to finish loading, it should output "
        "\"PASS\" to the console");
    RunTestFunction(window_, "waitForTestResultsInConsole");
  }
  // Verify the panel loaded successfully by checking that the extension
  // service worker received a message from the panel.
  {
    SCOPED_TRACE("waiting for extension devtools panel to load");
    EXPECT_TRUE(extension_test_panel_loaded_listener.WaitUntilSatisfied());
  }

  // Manually navigate to the extension resource page again to confirm the
  // extension resource can be still be loaded.
  ExtensionTestMessageListener
      extension_resource_loaded_after_devtools_listener(
          "extension_resource.html loaded");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), extension_resource_url));
  {
    SCOPED_TRACE(
        "waiting for extension resource to load after loading devtools");
    EXPECT_TRUE(
        extension_resource_loaded_after_devtools_listener.WaitUntilSatisfied());
  }
}

INSTANTIATE_TEST_SUITE_P(ForceUpdateOff,
                         DevtoolsPanelForceUpdateTest,
                         testing::Values(false));
INSTANTIATE_TEST_SUITE_P(ForceUpdateOn,
                         DevtoolsPanelForceUpdateTest,
                         testing::Values(true));

// Tests that http Iframes within the visible devtools panel for the devtools
// extension are rendered in their own processes and not in the devtools process
// or the extension's process.  This is tested because this is one of the
// extension pages with devtools access
// (https://developer.chrome.com/extensions/devtools).  Also tests that frames
// with data URLs and about:blank URLs are rendered in the devtools process,
// unless a web OOPIF navigates itself to about:blank, in which case it does not
// end up back in the devtools process.  Also tests that when a web IFrame is
// navigated back to a devtools extension page, it gets put back in the devtools
// process.
// http://crbug.com/41229189
IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest,
                       HttpIframeInDevToolsExtensionPanel) {
  // Install the dynamically-generated extension.
  const Extension* extension =
      LoadExtensionForTest("Devtools Extension", "panel_devtools_page.html",
                           "/multi_frame_page.html");
  ASSERT_TRUE(extension);

  OpenDevToolsWindow(kDebuggerTestPage, false);

  // Wait for the extension's panel to finish loading -- it'll output 'PASS'
  // when it's installed. waitForTestResultsInConsole waits until that 'PASS'.
  RunTestFunction(window_, "waitForTestResultsInConsole");

  // Now that we know the panel is loaded, switch to it.
  SwitchToExtensionPanel(window_, extension, "iframe-panel");
  EXPECT_TRUE(content::WaitForLoadStop(main_web_contents()));

  std::vector<RenderFrameHost*> rfhs =
      CollectAllRenderFrameHosts(main_web_contents());
  EXPECT_EQ(7U, rfhs.size());

  // This test creates a page with the following frame tree:
  // - DevTools
  //   - devtools_page from DevTools extension
  //   - Panel (DevTools extension)
  //     - iframe (DevTools extension)
  //       - about:blank
  //       - data:
  //       - web URL

  RenderFrameHost* main_devtools_rfh =
      main_web_contents()->GetPrimaryMainFrame();
  RenderFrameHost* devtools_extension_devtools_page_rfh =
      ChildFrameAt(main_devtools_rfh, 0);
  RenderFrameHost* devtools_extension_panel_rfh =
      ChildFrameAt(main_devtools_rfh, 1);
  RenderFrameHost* panel_frame_rfh =
      ChildFrameAt(devtools_extension_panel_rfh, 0);
  RenderFrameHost* about_blank_frame_rfh = ChildFrameAt(panel_frame_rfh, 0);
  RenderFrameHost* data_frame_rfh = ChildFrameAt(panel_frame_rfh, 1);
  RenderFrameHost* web_frame_rfh = ChildFrameAt(panel_frame_rfh, 2);

  GURL web_url = embedded_test_server()->GetURL("a.com", "/title3.html");
  GURL about_blank_url = GURL(url::kAboutBlankURL);
  GURL data_url = GURL("data:text/html,foo");

  EXPECT_TRUE(main_devtools_rfh->GetLastCommittedURL().SchemeIs(
      content::kChromeDevToolsScheme));
  EXPECT_EQ(extension->GetResourceURL("panel_devtools_page.html"),
            devtools_extension_devtools_page_rfh->GetLastCommittedURL());
  EXPECT_EQ(extension->GetResourceURL("panel.html"),
            devtools_extension_panel_rfh->GetLastCommittedURL());
  EXPECT_EQ(extension->GetResourceURL("multi_frame_page.html"),
            panel_frame_rfh->GetLastCommittedURL());
  EXPECT_EQ(about_blank_url, about_blank_frame_rfh->GetLastCommittedURL());
  EXPECT_EQ(data_url, data_frame_rfh->GetLastCommittedURL());
  EXPECT_EQ(web_url, web_frame_rfh->GetLastCommittedURL());

  content::SiteInstance* devtools_instance =
      main_devtools_rfh->GetSiteInstance();
  content::SiteInstance* extensions_instance =
      devtools_extension_devtools_page_rfh->GetSiteInstance();

  EXPECT_TRUE(devtools_instance->GetSecurityPrincipal().SchemeIs(
      content::kChromeDevToolsScheme));
  EXPECT_TRUE(extensions_instance->GetSecurityPrincipal().SchemeIs(
      extensions::kExtensionScheme));

  EXPECT_NE(devtools_instance, extensions_instance);
  EXPECT_EQ(extensions_instance,
            devtools_extension_panel_rfh->GetSiteInstance());
  EXPECT_EQ(extensions_instance, panel_frame_rfh->GetSiteInstance());
  EXPECT_EQ(extensions_instance, about_blank_frame_rfh->GetSiteInstance());

  // Expect the data frame to have its own SiteInstance with SiteInstanceGroups
  // enabled. Expect the data frame and its parent to share a process whether or
  // not the feature is enabled.
  if (base::FeatureList::IsEnabled(features::kSiteInstanceGroupsForDataUrls)) {
    EXPECT_NE(extensions_instance, data_frame_rfh->GetSiteInstance());
  } else {
    EXPECT_EQ(extensions_instance, data_frame_rfh->GetSiteInstance());
  }
  EXPECT_EQ(extensions_instance->GetProcess(),
            data_frame_rfh->GetSiteInstance()->GetProcess());

  EXPECT_EQ(web_url.GetHost(),
            web_frame_rfh->GetSiteInstance()->GetSecurityPrincipal().GetHost());
  EXPECT_NE(devtools_instance, web_frame_rfh->GetSiteInstance());
  EXPECT_NE(extensions_instance, web_frame_rfh->GetSiteInstance());

  // Check that if the web iframe navigates itself to about:blank, it stays in
  // the web SiteInstance.
  std::string about_blank_javascript = "location.href='about:blank';";

  content::TestNavigationManager web_about_blank_manager(main_web_contents(),
                                                         about_blank_url);

  ASSERT_TRUE(content::ExecJs(web_frame_rfh, about_blank_javascript));

  ASSERT_TRUE(web_about_blank_manager.WaitForNavigationFinished());
  // After navigation, the frame may change.
  web_frame_rfh = ChildFrameAt(panel_frame_rfh, 2);

  EXPECT_EQ(about_blank_url, web_frame_rfh->GetLastCommittedURL());
  EXPECT_EQ(web_url.GetHost(),
            web_frame_rfh->GetSiteInstance()->GetSecurityPrincipal().GetHost());
  EXPECT_NE(devtools_instance, web_frame_rfh->GetSiteInstance());
  EXPECT_NE(extensions_instance, web_frame_rfh->GetSiteInstance());

  // Check that if the web IFrame is navigated back to a devtools extension
  // page, it gets put back in the devtools process.
  GURL extension_simple_url =
      extension->GetResourceURL("simple_test_page.html");
  std::string renavigation_javascript =
      "location.href='" + extension_simple_url.spec() + "';";

  content::TestNavigationManager renavigation_manager(main_web_contents(),
                                                      extension_simple_url);

  ASSERT_TRUE(content::ExecJs(web_frame_rfh, renavigation_javascript));

  ASSERT_TRUE(renavigation_manager.WaitForNavigationFinished());

  // The old RFH is no longer valid after the renavigation, so we must get the
  // new one.
  RenderFrameHost* extension_simple_frame_rfh =
      ChildFrameAt(panel_frame_rfh, 2);

  EXPECT_EQ(extension_simple_url,
            extension_simple_frame_rfh->GetLastCommittedURL());
  EXPECT_EQ(extensions_instance, extension_simple_frame_rfh->GetSiteInstance());
}

// Tests that http Iframes within the sidebar pane page for the devtools
// extension that is visible in the elements panel are rendered in their own
// processes and not in the devtools process or the extension's process.  This
// is tested because this is one of the extension pages with devtools access
// (https://developer.chrome.com/extensions/devtools). http://crbug.com/41229189
// TODO(crbug.com/40944663): Enable once the test is fixed.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_HttpIframeInDevToolsExtensionSideBarPane \
  DISABLED_HttpIframeInDevToolsExtensionSideBarPane
#else
#define MAYBE_HttpIframeInDevToolsExtensionSideBarPane \
  HttpIframeInDevToolsExtensionSideBarPane
#endif
IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest,
                       MAYBE_HttpIframeInDevToolsExtensionSideBarPane) {
  GURL web_url = embedded_test_server()->GetURL("a.com", "/title3.html");

  // Install the dynamically-generated extension.
  const Extension* extension = LoadExtensionForTest(
      "Devtools Extension", "sidebarpane_devtools_page.html", web_url.spec());
  ASSERT_TRUE(extension);

  OpenDevToolsWindow(kDebuggerTestPage, false);

  // Wait for the extension's sidebarpane to finish loading -- it'll output
  // 'PASS' when it's installed. waitForTestResultsInConsole waits until that
  // 'PASS'.
  RunTestFunction(window_, "waitForTestResultsInConsole");

  // Now that we know the sidebarpane is loaded, switch to it.
  content::TestNavigationManager web_manager(main_web_contents(), web_url);
  SwitchToPanel(window_, "elements");
  SwitchToExtensionSidebarPane(window_, "iframe-pane");
  ASSERT_TRUE(web_manager.WaitForNavigationFinished());

  std::vector<RenderFrameHost*> rfhs =
      CollectAllRenderFrameHosts(main_web_contents());
  EXPECT_EQ(4U, rfhs.size());

  RenderFrameHost* main_devtools_rfh =
      main_web_contents()->GetPrimaryMainFrame();
  RenderFrameHost* devtools_extension_devtools_page_rfh =
      ChildFrameAt(main_devtools_rfh, 0);
  RenderFrameHost* devtools_sidebar_pane_extension_rfh =
      ChildFrameAt(main_devtools_rfh, 1);
  RenderFrameHost* http_iframe_rfh =
      ChildFrameAt(devtools_sidebar_pane_extension_rfh, 0);

  EXPECT_TRUE(main_devtools_rfh->GetLastCommittedURL().SchemeIs(
      content::kChromeDevToolsScheme));
  EXPECT_EQ(extension->GetResourceURL("sidebarpane_devtools_page.html"),
            devtools_extension_devtools_page_rfh->GetLastCommittedURL());
  EXPECT_EQ(extension->GetResourceURL("panel.html"),
            devtools_sidebar_pane_extension_rfh->GetLastCommittedURL());
  EXPECT_EQ(web_url, http_iframe_rfh->GetLastCommittedURL());

  content::SiteInstance* devtools_instance =
      main_devtools_rfh->GetSiteInstance();
  content::SiteInstance* extensions_instance =
      devtools_extension_devtools_page_rfh->GetSiteInstance();
  EXPECT_TRUE(devtools_instance->GetSecurityPrincipal().SchemeIs(
      content::kChromeDevToolsScheme));
  EXPECT_NE(devtools_instance, extensions_instance);
  EXPECT_EQ(extensions_instance,
            devtools_extension_devtools_page_rfh->GetSiteInstance());
  EXPECT_EQ(extensions_instance,
            devtools_sidebar_pane_extension_rfh->GetSiteInstance());
  EXPECT_EQ(
      web_url.GetHost(),
      http_iframe_rfh->GetSiteInstance()->GetSecurityPrincipal().GetHost());
  EXPECT_NE(devtools_instance, http_iframe_rfh->GetSiteInstance());
  EXPECT_NE(extensions_instance, http_iframe_rfh->GetSiteInstance());
}

// Tests that http Iframes within the devtools background page, which is
// different from the extension's background page, are rendered in their own
// processes and not in the devtools process or the extension's process.
IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest,
                       HttpIframeInDevToolsExtensionDevtools) {
  // Install the dynamically-generated extension.
  const Extension* extension =
      LoadExtensionForTest("Devtools Extension", "web_devtools_page.html",
                           "" /* panel_iframe_src */);
  ASSERT_TRUE(extension);

  // Wait for a 'DONE' message sent from popup_iframe.html, indicating that it
  // loaded successfully.
  std::unique_ptr<content::DOMMessageQueue> message_queue;
  std::string message;

  // OpenDevToolsWindow() internally creates and initializes a WebContents,
  // which we need to listen to messages from; to ensure that we don't miss
  // the message, listen for that WebContents being created and set up a
  // DOMMessageQueue for it.
  {
    auto subscription = content::RegisterWebContentsCreationCallback(
        // Note that we only care about the first WebContents; for all
        // subsequent WebContents, message_queue will already be non-null.
        base::BindLambdaForTesting([&](content::WebContents* contents) {
          if (!message_queue) {
            message_queue =
                std::make_unique<content::DOMMessageQueue>(contents);
          }
        }));
    OpenDevToolsWindow(kDebuggerTestPage, false);
  }

  ASSERT_TRUE(message_queue)
      << "OpenDevToolsWindow must create at least one WebContents";
  while (true) {
    ASSERT_TRUE(message_queue->WaitForMessage(&message));
    if (message == "\"DONE\"") {
      break;
    }
  }

  std::vector<RenderFrameHost*> rfhs =
      CollectAllRenderFrameHosts(main_web_contents());
  EXPECT_EQ(3U, rfhs.size());

  RenderFrameHost* main_devtools_rfh =
      main_web_contents()->GetPrimaryMainFrame();
  RenderFrameHost* devtools_extension_devtools_page_rfh =
      ChildFrameAt(main_devtools_rfh, 0);
  RenderFrameHost* http_iframe_rfh =
      ChildFrameAt(devtools_extension_devtools_page_rfh, 0);

  GURL web_url = embedded_test_server()->GetURL("a.com", "/popup_iframe.html");

  EXPECT_TRUE(main_devtools_rfh->GetLastCommittedURL().SchemeIs(
      content::kChromeDevToolsScheme));
  EXPECT_EQ(extension->GetResourceURL("web_devtools_page.html"),
            devtools_extension_devtools_page_rfh->GetLastCommittedURL());
  EXPECT_EQ(web_url, http_iframe_rfh->GetLastCommittedURL());

  content::SiteInstance* devtools_instance =
      main_devtools_rfh->GetSiteInstance();
  content::SiteInstance* extensions_instance =
      devtools_extension_devtools_page_rfh->GetSiteInstance();

  EXPECT_TRUE(devtools_instance->GetSecurityPrincipal().SchemeIs(
      content::kChromeDevToolsScheme));
  EXPECT_NE(devtools_instance, extensions_instance);
  EXPECT_EQ(
      web_url.GetHost(),
      http_iframe_rfh->GetSiteInstance()->GetSecurityPrincipal().GetHost());
  EXPECT_NE(devtools_instance, http_iframe_rfh->GetSiteInstance());
  EXPECT_NE(extensions_instance, http_iframe_rfh->GetSiteInstance());
}

// Tests that iframes to a non-devtools extension embedded in a devtools
// extension will be isolated from devtools and the devtools extension.
// http://crbug.com/41229189
// Disabled due to flakiness https://crbug.com/40680342
IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest,
                       DISABLED_NonDevToolsExtensionInDevToolsExtension) {
  // Install the dynamically-generated non-devtools extension.
  const Extension* non_devtools_extension =
      LoadExtensionForTest("Non-DevTools Extension", "" /* devtools_page */,
                           "" /* panel_iframe_src */);
  ASSERT_TRUE(non_devtools_extension);

  GURL non_dt_extension_test_url =
      non_devtools_extension->GetResourceURL("simple_test_page.html");

  // Install the dynamically-generated devtools extension.
  const Extension* devtools_extension =
      LoadExtensionForTest("Devtools Extension", "panel_devtools_page.html",
                           non_dt_extension_test_url.spec());
  ASSERT_TRUE(devtools_extension);

  OpenDevToolsWindow(kDebuggerTestPage, false);

  // Wait for the extension's panel to finish loading -- it'll output 'PASS'
  // when it's installed. waitForTestResultsInConsole waits until that 'PASS'.
  RunTestFunction(window_, "waitForTestResultsInConsole");

  // Now that we know the panel is loaded, switch to it.
  content::TestNavigationManager non_devtools_manager(
      main_web_contents(), non_dt_extension_test_url);
  SwitchToExtensionPanel(window_, devtools_extension, "iframe-panel");
  ASSERT_TRUE(non_devtools_manager.WaitForNavigationFinished());

  std::vector<RenderFrameHost*> rfhs =
      CollectAllRenderFrameHosts(main_web_contents());
  EXPECT_EQ(4U, rfhs.size());

  RenderFrameHost* main_devtools_rfh =
      main_web_contents()->GetPrimaryMainFrame();
  RenderFrameHost* devtools_extension_devtools_page_rfh =
      ChildFrameAt(main_devtools_rfh, 0);
  RenderFrameHost* devtools_extension_panel_rfh =
      ChildFrameAt(main_devtools_rfh, 1);
  RenderFrameHost* non_devtools_extension_rfh =
      ChildFrameAt(devtools_extension_panel_rfh, 0);

  EXPECT_TRUE(main_devtools_rfh->GetLastCommittedURL().SchemeIs(
      content::kChromeDevToolsScheme));
  EXPECT_EQ(devtools_extension->GetResourceURL("panel_devtools_page.html"),
            devtools_extension_devtools_page_rfh->GetLastCommittedURL());
  EXPECT_EQ(devtools_extension->GetResourceURL("panel.html"),
            devtools_extension_panel_rfh->GetLastCommittedURL());
  EXPECT_EQ(non_dt_extension_test_url,
            non_devtools_extension_rfh->GetLastCommittedURL());

  // simple_test_page.html's frame should be in |non_devtools_extension|'s
  // process, not in devtools or |devtools_extension|'s process.
  content::SiteInstance* devtools_instance =
      main_devtools_rfh->GetSiteInstance();
  content::SiteInstance* extensions_instance =
      devtools_extension_devtools_page_rfh->GetSiteInstance();
  EXPECT_TRUE(devtools_instance->GetSecurityPrincipal().SchemeIs(
      content::kChromeDevToolsScheme));
  EXPECT_NE(devtools_instance, extensions_instance);
  EXPECT_EQ(extensions_instance,
            devtools_extension_panel_rfh->GetSiteInstance());
  EXPECT_EQ(non_dt_extension_test_url.DeprecatedGetOriginAsURL(),
            non_devtools_extension_rfh->GetSiteInstance()
                ->GetSecurityPrincipal()
                .GetDeprecatedSiteURL());
  EXPECT_NE(devtools_instance, non_devtools_extension_rfh->GetSiteInstance());
  EXPECT_NE(extensions_instance, non_devtools_extension_rfh->GetSiteInstance());
}

// Tests that if a devtools extension's devtools panel page has a subframe to a
// page for another devtools extension, the subframe is rendered in the devtools
// process as well.  http://crbug.com/41229189
IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest,
                       DevToolsExtensionInDevToolsExtension) {
  // Install the dynamically-generated extension.
  const Extension* devtools_b_extension =
      LoadExtensionForTest("Devtools Extension B", "simple_devtools_page.html",
                           "" /* panel_iframe_src */);
  ASSERT_TRUE(devtools_b_extension);

  GURL extension_b_page_url =
      devtools_b_extension->GetResourceURL("simple_test_page.html");

  // Install another dynamically-generated extension.  This extension's
  // panel.html's iframe will point to an extension b URL.
  const Extension* devtools_a_extension =
      LoadExtensionForTest("Devtools Extension A", "panel_devtools_page.html",
                           extension_b_page_url.spec());
  ASSERT_TRUE(devtools_a_extension);

  OpenDevToolsWindow(kDebuggerTestPage, false);

  // Wait for the extension's panel to finish loading -- it'll output 'PASS'
  // when it's installed. waitForTestResultsInConsole waits until that 'PASS'.
  RunTestFunction(window_, "waitForTestResultsInConsole");

  // Now that we know the panel is loaded, switch to it.
  content::TestNavigationManager extension_b_manager(main_web_contents(),
                                                     extension_b_page_url);
  SwitchToExtensionPanel(window_, devtools_a_extension, "iframe-panel");
  ASSERT_TRUE(extension_b_manager.WaitForNavigationFinished());

  std::vector<RenderFrameHost*> rfhs =
      CollectAllRenderFrameHosts(main_web_contents());
  EXPECT_EQ(5U, rfhs.size());

  RenderFrameHost* main_devtools_rfh =
      main_web_contents()->GetPrimaryMainFrame();

  RenderFrameHost* devtools_extension_a_devtools_rfh =
      content::FrameMatchingPredicate(
          main_web_contents()->GetPrimaryPage(),
          base::BindRepeating(&content::FrameHasSourceUrl,
                              devtools_a_extension->GetResourceURL(
                                  "panel_devtools_page.html")));
  EXPECT_TRUE(devtools_extension_a_devtools_rfh);
  RenderFrameHost* devtools_extension_b_devtools_rfh =
      content::FrameMatchingPredicate(
          main_web_contents()->GetPrimaryPage(),
          base::BindRepeating(&content::FrameHasSourceUrl,
                              devtools_b_extension->GetResourceURL(
                                  "simple_devtools_page.html")));
  EXPECT_TRUE(devtools_extension_b_devtools_rfh);

  RenderFrameHost* devtools_extension_a_panel_rfh =
      ChildFrameAt(main_devtools_rfh, 2);
  RenderFrameHost* devtools_extension_b_frame_rfh =
      ChildFrameAt(devtools_extension_a_panel_rfh, 0);

  EXPECT_TRUE(main_devtools_rfh->GetLastCommittedURL().SchemeIs(
      content::kChromeDevToolsScheme));
  EXPECT_EQ(devtools_a_extension->GetResourceURL("panel_devtools_page.html"),
            devtools_extension_a_devtools_rfh->GetLastCommittedURL());
  EXPECT_EQ(devtools_b_extension->GetResourceURL("simple_devtools_page.html"),
            devtools_extension_b_devtools_rfh->GetLastCommittedURL());
  EXPECT_EQ(devtools_a_extension->GetResourceURL("panel.html"),
            devtools_extension_a_panel_rfh->GetLastCommittedURL());
  EXPECT_EQ(extension_b_page_url,
            devtools_extension_b_frame_rfh->GetLastCommittedURL());

  // Main extension frame should be loaded in the extensions process. Nested
  // iframes should be loaded consistently with any other extensions iframes
  // (in or out of process).
  content::SiteInstance* devtools_instance =
      main_devtools_rfh->GetSiteInstance();
  content::SiteInstance* extension_a_instance =
      devtools_extension_a_devtools_rfh->GetSiteInstance();
  content::SiteInstance* extension_b_instance =
      devtools_extension_b_devtools_rfh->GetSiteInstance();
  EXPECT_TRUE(devtools_instance->GetSecurityPrincipal().SchemeIs(
      content::kChromeDevToolsScheme));
  EXPECT_NE(devtools_instance, extension_a_instance);
  EXPECT_NE(devtools_instance, extension_b_instance);
  EXPECT_NE(extension_a_instance, extension_b_instance);
  EXPECT_EQ(extension_a_instance,
            devtools_extension_a_panel_rfh->GetSiteInstance());
  EXPECT_EQ(extension_b_instance,
            devtools_extension_b_frame_rfh->GetSiteInstance());
}

// Tests that a devtools extension can still have subframes to itself in a
// "devtools page" and that they will be rendered within the extension process
// as well, not in some other process.
IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest, DevToolsExtensionInItself) {
  // Install the dynamically-generated extension.
  const Extension* extension =
      LoadExtensionForTest("Devtools Extension", "panel_devtools_page.html",
                           "/simple_test_page.html");
  ASSERT_TRUE(extension);

  OpenDevToolsWindow(kDebuggerTestPage, false);

  // Wait for the extension's panel to finish loading -- it'll output 'PASS'
  // when it's installed. waitForTestResultsInConsole waits until that 'PASS'.
  RunTestFunction(window_, "waitForTestResultsInConsole");

  // Now that we know the panel is loaded, switch to it.
  GURL extension_test_url = extension->GetResourceURL("simple_test_page.html");
  content::TestNavigationManager test_page_manager(main_web_contents(),
                                                   extension_test_url);
  SwitchToExtensionPanel(window_, extension, "iframe-panel");
  ASSERT_TRUE(test_page_manager.WaitForNavigationFinished());

  std::vector<RenderFrameHost*> rfhs =
      CollectAllRenderFrameHosts(main_web_contents());
  EXPECT_EQ(4U, rfhs.size());

  RenderFrameHost* main_devtools_rfh =
      main_web_contents()->GetPrimaryMainFrame();
  RenderFrameHost* devtools_extension_devtools_page_rfh =
      ChildFrameAt(main_devtools_rfh, 0);
  RenderFrameHost* devtools_extension_panel_rfh =
      ChildFrameAt(main_devtools_rfh, 1);
  RenderFrameHost* devtools_extension_panel_frame_rfh =
      ChildFrameAt(devtools_extension_panel_rfh, 0);

  // Extension frames should be in the extensions process, including
  // simple_test_page.html
  EXPECT_TRUE(main_devtools_rfh->GetLastCommittedURL().SchemeIs(
      content::kChromeDevToolsScheme));
  EXPECT_EQ(extension->GetResourceURL("panel_devtools_page.html"),
            devtools_extension_devtools_page_rfh->GetLastCommittedURL());
  EXPECT_EQ(extension->GetResourceURL("panel.html"),
            devtools_extension_panel_rfh->GetLastCommittedURL());
  EXPECT_EQ(extension_test_url,
            devtools_extension_panel_frame_rfh->GetLastCommittedURL());

  content::SiteInstance* devtools_instance =
      main_devtools_rfh->GetSiteInstance();
  content::SiteInstance* extensions_instance =
      devtools_extension_devtools_page_rfh->GetSiteInstance();
  EXPECT_TRUE(devtools_instance->GetSecurityPrincipal().SchemeIs(
      content::kChromeDevToolsScheme));
  EXPECT_EQ(extensions_instance,
            devtools_extension_panel_rfh->GetSiteInstance());
  EXPECT_EQ(extensions_instance,
            devtools_extension_panel_frame_rfh->GetSiteInstance());
}

#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

// Tests that a devtools (not a devtools extension) Iframe can be injected into
// devtools.  http://crbug.com/41229189
// crbug.com/40717554: flaky on win
#if BUILDFLAG(IS_WIN)
#define MAYBE_DevtoolsInDevTools DISABLED_DevtoolsInDevTools
#else
#define MAYBE_DevtoolsInDevTools DevtoolsInDevTools
#endif
IN_PROC_BROWSER_TEST_F(DevToolsTest, MAYBE_DevtoolsInDevTools) {
  GURL devtools_url = GURL(chrome::kChromeUIDevToolsURL);

  OpenDevToolsWindow(kDebuggerTestPage, false);

  std::string javascript =
      "var devtoolsFrame = document.createElement('iframe');"
      "document.body.appendChild(devtoolsFrame);"
      "devtoolsFrame.src = '" +
      devtools_url.spec() + "';";

  RenderFrameHost* main_devtools_rfh =
      main_web_contents()->GetPrimaryMainFrame();

  content::TestNavigationManager manager(main_web_contents(), devtools_url);
  ASSERT_TRUE(content::ExecJs(main_devtools_rfh, javascript));
  ASSERT_TRUE(manager.WaitForNavigationFinished());

  std::vector<RenderFrameHost*> rfhs =
      CollectAllRenderFrameHosts(main_web_contents());
  EXPECT_EQ(2U, rfhs.size());
  RenderFrameHost* devtools_iframe_rfh = ChildFrameAt(main_devtools_rfh, 0);
  EXPECT_TRUE(main_devtools_rfh->GetLastCommittedURL().SchemeIs(
      content::kChromeDevToolsScheme));
  EXPECT_EQ(devtools_url, devtools_iframe_rfh->GetLastCommittedURL());
  content::SiteInstance* devtools_instance =
      main_devtools_rfh->GetSiteInstance();
  EXPECT_TRUE(devtools_instance->GetSecurityPrincipal().SchemeIs(
      content::kChromeDevToolsScheme));
  EXPECT_EQ(devtools_instance, devtools_iframe_rfh->GetSiteInstance());

  std::string message =
      content::EvalJs(devtools_iframe_rfh, "self.origin").ExtractString();
  EXPECT_EQ(devtools_url.DeprecatedGetOriginAsURL().spec(), message + "/");
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
// Some web features, when used from an extension, are subject to browser-side
// security policy enforcement. Make sure they work properly from inside a
// devtools extension.
// ToDo(993982): The test is flaky (timeout, crash, and fail) on several builds:
// Debug, Windows, Mac, MSan, and ASan.
// TODO(crbug.com/405219356): Flaky. Enable the test on Android.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_DevToolsExtensionSecurityPolicyGrants \
  DISABLED_DevToolsExtensionSecurityPolicyGrants
#else
#define MAYBE_DevToolsExtensionSecurityPolicyGrants \
  DevToolsExtensionSecurityPolicyGrants
#endif
IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest,
                       MAYBE_DevToolsExtensionSecurityPolicyGrants) {
  auto dir = std::make_unique<extensions::TestExtensionDir>();

  dir->WriteManifest(base::DictValue()
                         .Set("name", "Devtools Panel")
                         .Set("version", "1")
                         // Allow the script we stuff into the 'blob:' URL:
                         .Set("content_security_policy",
                              "script-src 'self' "
                              "'sha256-uv9gxBEOFchPzak3TK6O39RdKxJeZvfha9zOHGam"
                              "TB4='; "
                              "object-src 'none'")
                         .Set("manifest_version", 2)
                         .Set("devtools_page", "devtools.html"));

  dir->WriteFile(
      FILE_PATH_LITERAL("devtools.html"),
      "<html><head><script src='devtools.js'></script></head></html>");

  dir->WriteFile(
      FILE_PATH_LITERAL("devtools.js"),
      "chrome.devtools.panels.create('the_panel_name',\n"
      "    null,\n"
      "    'panel.html',\n"
      "    function(panel) {\n"
      "      chrome.devtools.inspectedWindow.eval('console.log(\"PASS\")');\n"
      "    }\n"
      ");\n");

  dir->WriteFile(FILE_PATH_LITERAL("panel.html"),
                 "<html><body>A panel."
                 "<script src='blob_xhr.js'></script>"
                 "<script src='blob_iframe.js'></script>"
                 "</body></html>");
  // Creating blobs from chrome-extension:// origins is only permitted if the
  // process has been granted permission to commit 'chrome-extension' schemes.
  dir->WriteFile(
      FILE_PATH_LITERAL("blob_xhr.js"),
      "var blob_url = URL.createObjectURL(new Blob(['xhr blob contents']));\n"
      "var xhr = new XMLHttpRequest();\n"
      "xhr.open('GET', blob_url, true);\n"
      "xhr.onload = function (e) {\n"
      "    domAutomationController.send(xhr.response);\n"
      "};\n"
      "xhr.send(null);\n");
  dir->WriteFile(
      FILE_PATH_LITERAL("blob_iframe.js"),
      "var payload = `"
      "<html><body>iframe blob contents"
      "<script>"
      "    domAutomationController.send(document.body.innerText);\n"
      "</script></body></html>"
      "`;"
      "document.body.appendChild(document.createElement('iframe')).src ="
      "    URL.createObjectURL(new Blob([payload], {type: 'text/html'}));");
  // Install the extension.
  const Extension* extension = LoadExtensionFromPath(dir->UnpackedPath());
  ASSERT_TRUE(extension);

  // Open a devtools window.
  OpenDevToolsWindow(kDebuggerTestPage, false);

  // Wait for the panel extension to finish loading -- it'll output 'PASS'
  // when it's installed. waitForTestResultsInConsole waits until that 'PASS'.
  RunTestFunction(window_, "waitForTestResultsInConsole");

  // Now that we know the panel is loaded, switch to it. We'll wait until we
  // see a 'DONE' message sent from popup_iframe.html, indicating that it
  // loaded successfully.
  content::DOMMessageQueue message_queue(main_web_contents());
  SwitchToExtensionPanel(window_, extension, "the_panel_name");
  std::string message;
  while (true) {
    ASSERT_TRUE(message_queue.WaitForMessage(&message));
    if (message == "\"xhr blob contents\"") {
      break;
    }
  }
  while (true) {
    ASSERT_TRUE(message_queue.WaitForMessage(&message));
    if (message == "\"iframe blob contents\"") {
      break;
    }
  }
}

// Disabled on Windows due to flakiness. http://crbug.com/40967938
// TODO(crbug.com/425268770): Flaky on Linux.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
#define MAYBE_TestDevToolsExtensionMessaging \
  DISABLED_TestDevToolsExtensionMessaging
#else
#define MAYBE_TestDevToolsExtensionMessaging TestDevToolsExtensionMessaging
#endif

// Tests that chrome.devtools extension can communicate with background page
// using extension messaging.
IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest,
                       MAYBE_TestDevToolsExtensionMessaging) {
  LoadExtension("devtools_messaging");
  RunTest("waitForTestResultsInConsole", kArbitraryPage);
}

#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

#if BUILDFLAG(ENABLE_EXTENSIONS)

// Tests that chrome.experimental.devtools extension is correctly exposed
// when the extension has experimental permission.
IN_PROC_BROWSER_TEST_F(DevToolsExperimentalExtensionTest,
                       TestDevToolsExperimentalExtensionAPI) {
  LoadExtension("devtools_experimental");
  RunTest("waitForTestResultsInConsole", kArbitraryPage);
}

#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)

// Tests that a content script is in the scripts list.
//
// TODO(crbug.com/40933538): Flaky on "Linux Tests (dbg)(1)".
#if BUILDFLAG(IS_LINUX)
#define MAYBE_TestContentScriptIsPresent DISABLED_TestContentScriptIsPresent
#else
#define MAYBE_TestContentScriptIsPresent TestContentScriptIsPresent
#endif
IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest,
                       MAYBE_TestContentScriptIsPresent) {
  LoadExtension("simple_content_script");
  RunTest("testContentScriptIsPresent", kPageWithContentScript);
}

// Tests that console selector shows correct context names.
// TODO(crbug.com/328131890): Test is flaky on multiple platforms. Tends to time
// out when trying to open the devtools window.
IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest,
                       DISABLED_TestConsoleContextNames) {
  LoadExtension("simple_content_script");
  RunTest("testConsoleContextNames", kPageWithContentScript);
}

// TODO(crbug.com/40930033): Flaky on Linux, ChromeOS, and macOS Tests.
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_MAC)
#define MAYBE_CantInspectNewTabPage DISABLED_CantInspectNewTabPage
#else
#define MAYBE_CantInspectNewTabPage CantInspectNewTabPage
#endif
IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest, MAYBE_CantInspectNewTabPage) {
  LoadExtension("can_inspect_url");
  RunTest("waitForTestResultsAsMessage",
          base::StrCat({kArbitraryPage, "#chrome://newtab/"}));
}

// TODO(crbug.com/40943634): Re-enable the test once it is fixed.
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#define MAYBE_CantInspectChromeScheme DISABLED_CantInspectChromeScheme
#else
#define MAYBE_CantInspectChromeScheme CantInspectChromeScheme
#endif
IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest, MAYBE_CantInspectChromeScheme) {
  LoadExtension("can_inspect_url");
  RunTest("waitForTestResultsAsMessage",
          base::StrCat({kArbitraryPage, "#chrome://version/"}));
}

// TODO(crbug.com/369074885): Flaky on Linux and slow builders like MSAN/debug.
#if BUILDFLAG(IS_LINUX) || defined(MEMORY_SANITIZER) || !defined(NDEBUG)
#define MAYBE_CantInspectViewSourceDevtoolsScheme \
  DISABLED_CantInspectViewSourceDevtoolsScheme
#else
#define MAYBE_CantInspectViewSourceDevtoolsScheme \
  CantInspectViewSourceDevtoolsScheme
#endif
IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest,
                       MAYBE_CantInspectViewSourceDevtoolsScheme) {
  LoadExtension("can_inspect_url");
  RunTest("waitForTestResultsAsMessage",
          base::StrCat({kArbitraryPage,
                        "#view-source:devtools://devtools/bundled/"
                        "devtools_compatibility.js"}));
}

// TODO(crbug.com/380336226): Re-enable this test
#if BUILDFLAG(IS_LINUX)
#define MAYBE_CantInspectComponentExtension \
  DISABLED_CantInspectComponentExtension
#else
#define MAYBE_CantInspectComponentExtension CantInspectComponentExtension
#endif
IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest,
                       MAYBE_CantInspectComponentExtension) {
  std::string extension_id = BuildComponentExtension();
  LoadExtension("can_inspect_url");
  RunTest("waitForTestResultsAsMessage",
          base::StrCat({kArbitraryPage, "#chrome-extension://", extension_id,
                        "/simple_test_page.html"}));
}

// TODO(b/565566308): Re-enable once failure on Android is resolved.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_CantInspectRemoteNewTabPage DISABLED_CantInspectRemoteNewTabPage
#else
#define MAYBE_CantInspectRemoteNewTabPage CantInspectRemoteNewTabPage
#endif
IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest,
                       MAYBE_CantInspectRemoteNewTabPage) {
  net::EmbeddedTestServer https_test_server(
      net::EmbeddedTestServer::TYPE_HTTPS);
  https_test_server.SetSSLConfig(
      net::EmbeddedTestServer::CERT_COMMON_NAME_IS_DOMAIN);
  https_test_server.ServeFilesFromSourceDirectory(GetChromeTestDataDir());
  ASSERT_TRUE(https_test_server.Start());

  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(GetProfile());
  search_test_utils::WaitForTemplateURLServiceToLoad(template_url_service);
  TemplateURLData data;
  data.SetShortName(u"example.com");
  data.SetURL("https://example.com/url?bar={searchTerms}");
  data.new_tab_url =
      https_test_server.GetURL("localhost", "/devtools/empty.html").spec();

  TemplateURL* template_url =
      template_url_service->Add(std::make_unique<TemplateURL>(data));
  template_url_service->SetUserSelectedDefaultSearchProvider(template_url);

  LoadExtension("can_inspect_url");
  RunTest("waitForTestResultsAsMessage",
          base::StrCat({kArbitraryPage, "#", data.new_tab_url}));
}

// TODO(b/565566308): Re-enable once failure on Android is resolved.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_CantInspectRemoteNewTabPageAfterSearchEngineChange \
  DISABLED_CantInspectRemoteNewTabPageAfterSearchEngineChange
#else
#define MAYBE_CantInspectRemoteNewTabPageAfterSearchEngineChange \
  CantInspectRemoteNewTabPageAfterSearchEngineChange
#endif
IN_PROC_BROWSER_TEST_F(
    DevToolsExtensionTest,
    MAYBE_CantInspectRemoteNewTabPageAfterSearchEngineChange) {
  net::EmbeddedTestServer https_test_server(
      net::EmbeddedTestServer::TYPE_HTTPS);
  https_test_server.SetSSLConfig(
      net::EmbeddedTestServer::CERT_COMMON_NAME_IS_DOMAIN);
  https_test_server.ServeFilesFromSourceDirectory(GetChromeTestDataDir());
  ASSERT_TRUE(https_test_server.Start());

  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(GetProfile());
  search_test_utils::WaitForTemplateURLServiceToLoad(template_url_service);

  LoadExtension("can_inspect_url");
  OpenDevToolsWindow(kArbitraryPage, false);

  TemplateURLData data;
  data.SetShortName(u"example.com");
  data.SetURL("https://example.com/url?bar={searchTerms}");
  data.new_tab_url =
      https_test_server.GetURL("localhost", "/devtools/empty.html").spec();

  TemplateURL* template_url =
      template_url_service->Add(std::make_unique<TemplateURL>(data));
  template_url_service->SetUserSelectedDefaultSearchProvider(template_url);

  ASSERT_TRUE(content::ExecJs(
      GetInspectedTab(),
      content::JsReplace("location.hash = $1;", data.new_tab_url)));
  RunTestFunction(window_, "waitForTestResultsAsMessage");
  CloseDevToolsWindow();
}

IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest,
                       CantInspectViewSourceComponentExtension) {
  std::string extension_id = BuildComponentExtension();
  LoadExtension("can_inspect_url");
  RunTest("waitForTestResultsAsMessage",
          base::StrCat({kArbitraryPage, "#view-source:chrome-extension://",
                        extension_id, "/simple_test_page.html"}));
}

// Flaky on several platforms: https://crbug.com/40933955
IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest,
                       DISABLED_CantInspectFileUrlWithoutFileAccess) {
  LoadExtension("can_inspect_url");
  std::string file_url =
      net::FilePathToFileURL(
          base::PathService::CheckedGet(base::DIR_SRC_TEST_DATA_ROOT)
              .AppendASCII("content/test/data/devtools/navigation.html"))
          .spec();
  RunTest("waitForTestResultsAsMessage",
          base::StrCat({kArbitraryPage, "#", file_url}));
}

// TODO(crbug.com/405219356): Enable the test on Android.
#if BUILDFLAG(ENABLE_EXTENSIONS)

// Test that an extension's side panel view is inspectable whether or not the
// `kDevToolsTabTarget` flag is enabled.
IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest,
                       CanInspectExtensionSidePanelView) {
  base::FilePath side_panel_extension_dir =
      base::PathService::CheckedGet(chrome::DIR_TEST_DATA)
          .AppendASCII("extensions/api_test/side_panel");

  // Load an extension and wait for its side panel view to be shown.
  scoped_refptr<const extensions::Extension> extension = LoadExtensionFromPath(
      side_panel_extension_dir.AppendASCII("simple_default"));
  ASSERT_TRUE(extension);

  ExtensionTestMessageListener default_path_listener("default_path");
  SidePanelUI::From(browser_window_interface())
      ->Show(SidePanelEntryKey(SidePanelEntryId::kExtension, extension->id()));
  ASSERT_TRUE(default_path_listener.WaitUntilSatisfied());

  content::WebContents* side_panel_contents =
      extensions::ExtensionSidePanelManager::From(browser_window_interface())
          ->GetExtensionCoordinatorForTesting(extension->id())
          ->GetHostWebContentsForTesting();
  ASSERT_TRUE(side_panel_contents);
  EXPECT_TRUE(content::WaitForLoadStop(side_panel_contents));

  std::vector<RenderFrameHost*> frames =
      CollectAllRenderFrameHosts(side_panel_contents);
  ASSERT_EQ(1u, frames.size());
  RenderFrameHost* side_panel_host = frames[0];

  // Inspect the extension's side panel view and check that the top level html
  // tag is inspected.
  DevToolsWindowCreationObserver observer;
  DevToolsWindow::InspectElement(side_panel_host, 0, 0);
  observer.WaitForLoad();
  DevToolsWindow* window = observer.devtools_window();

  DispatchOnTestSuite(window, "testInspectedElementIs", "HTML");
  DevToolsWindowTesting::CloseDevToolsWindowSync(window);
}

#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

// TODO(crbug.com/41495883): Re-enable on linux.
// TODO(crbug.com/405219356, crbug.com/406406862): Enable the test on Android.
// This requires the support of DevTools in a web app window.
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_ANDROID)
#define MAYBE_CanInspectExtensionOffscreenDoc \
  DISABLED_CanInspectExtensionOffscreenDoc
#else
#define MAYBE_CanInspectExtensionOffscreenDoc CanInspectExtensionOffscreenDoc
#endif
IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest,
                       MAYBE_CanInspectExtensionOffscreenDoc) {
  static constexpr char kManifest[] =
      R"({
           "name": "Offscreen Document Test",
           "manifest_version": 3,
           "version": "0.1"
         })";
  extensions::TestExtensionDir test_dir;
  test_dir.WriteManifest(kManifest);
  test_dir.WriteFile(FILE_PATH_LITERAL("offscreen.html"),
                     "<html>offscreen</html>");

  const extensions::Extension* extension =
      LoadExtensionFromPath(test_dir.UnpackedPath());

  // Create an offscreen document and wait for it to load.
  GURL offscreen_url = extension->GetResourceURL("offscreen.html");
  std::unique_ptr<extensions::OffscreenDocumentHost> offscreen_document =
      std::make_unique<extensions::OffscreenDocumentHost>(
          *extension, GetProfile(), offscreen_url);
  {
    extensions::ExtensionHostTestHelper offscreen_waiter(GetProfile(),
                                                         extension->id());
    offscreen_waiter.RestrictToType(
        extensions::mojom::ViewType::kOffscreenDocument);
    offscreen_document->CreateRendererSoon();
    offscreen_waiter.WaitForHostCompletedFirstLoad();
  }

  // Get the list of inspectable views for the extension.
  auto get_info_function = base::MakeRefCounted<
      extensions::api::DeveloperPrivateGetExtensionInfoFunction>();
  std::optional<base::Value> result =
      extensions::api_test_utils::RunFunctionAndReturnSingleResult(
          get_info_function.get(),
          content::JsReplace(R"([$1])", extension->id()), GetProfile());
  ASSERT_TRUE(result);
  auto info =
      extensions::api::developer_private::ExtensionInfo::FromValue(*result);
  ASSERT_TRUE(info);

  // The only inspectable view should be the offscreen document. Validate the
  // metadata.
  ASSERT_EQ(1u, info->views.size());
  const extensions::api::developer_private::ExtensionView& view =
      info->views[0];
  EXPECT_EQ(extensions::api::developer_private::ViewType::kOffscreenDocument,
            view.type);
  content::WebContents* offscreen_contents =
      offscreen_document->host_contents();
  EXPECT_EQ(offscreen_url.spec(), view.url);
  EXPECT_EQ(offscreen_document->render_process_host()->GetDeprecatedID(),
            view.render_process_id);
  EXPECT_EQ(offscreen_contents->GetPrimaryMainFrame()->GetRoutingID(),
            view.render_view_id);
  EXPECT_FALSE(view.incognito);
  EXPECT_FALSE(view.is_iframe);

  // The document shouldn't currently be under inspection.
  EXPECT_FALSE(
      DevToolsWindow::GetInstanceForInspectedWebContents(offscreen_contents));
  DevToolsWindowCreationObserver observer;

  // Call the API function to inspect the offscreen document.
  auto dev_tools_function = base::MakeRefCounted<
      extensions::api::DeveloperPrivateOpenDevToolsFunction>();
  extensions::api_test_utils::RunFunction(
      dev_tools_function.get(),
      content::JsReplace(
          R"([{"renderViewId": $1,
               "renderProcessId": $2,
               "extensionId": $3
            }])",
          view.render_view_id, view.render_process_id, extension->id()),
      GetProfile());

  // Validate that the devtools window is now shown.
  observer.WaitForLoad();
  content::RenderFrameHost* rfh = content::RenderFrameHost::FromID(
      view.render_process_id, view.render_view_id);
  ASSERT_TRUE(rfh);
  DevToolsWindow::InspectElement(rfh, 0, 0);
  DispatchOnTestSuite(observer.devtools_window(), "testInspectedElementIs",
                      "HTML");
}

class DevToolsExtensionFileAccessTest : public DevToolsExtensionTest {
 protected:
  void Run(bool allow_file_access, const std::string& url_scheme) {
    extensions::TestExtensionDir dir;

    dir.WriteManifest(BuildExtensionManifest("File Access", "devtools.html"));
    dir.WriteFile(
        FILE_PATH_LITERAL("devtools.html"),
        "<html><head><script src='devtools.js'></script></head></html>");
    dir.WriteFile(FILE_PATH_LITERAL("devtools.js"),
                  base::StringPrintf(R"(
        Object.defineProperty(URL.prototype, "protocol", {
          get: function() { return "http:"; }
        });

        const testDone = (result) => {
          if (window.testDone) {
            return;
          }
          window.testDone = true;
          clearTimeout(window.timeout);
          chrome.devtools.inspectedWindow.onResourceAdded.removeListener(
              onResourceAdded);
          top.postMessage({testOutput: result}, '*');
        };

        const allowFileAccess = !!%d;

        function onResourceAdded(resource) {
          if (resource.url.startsWith('file:')) {
            testDone(allowFileAccess ? 'PASS' : 'FAIL');
          }
        }

        chrome.devtools.inspectedWindow.onResourceAdded.addListener(
            onResourceAdded);

        chrome.devtools.inspectedWindow.getResources(resources => {
          for (const resource of resources) {
            onResourceAdded(resource);
          }
        });

        if (allowFileAccess) {
          window.timeout = setTimeout(() => testDone('FAIL'), 8000);
        } else {
          window.timeout = setTimeout(() => testDone('PASS'), 5000);
        }
)",
                                     allow_file_access));

    std::string file_url =
        net::FilePathToFileURL(
            base::PathService::CheckedGet(base::DIR_SRC_TEST_DATA_ROOT)
                .AppendASCII("content/test/data/devtools/navigation.html"))
            .spec();
    constexpr std::string_view kFileSchemeAndSep = "file:///";
    ASSERT_TRUE(base::StartsWith(file_url, kFileSchemeAndSep));

    const Extension* extension =
        LoadExtensionFromPath(dir.UnpackedPath(), allow_file_access);
    ASSERT_TRUE(extension);

    std::string url = absl::StrFormat(
        R"(data:text/html,<script>//%%23%%20sourceMappingURL=data:application/json,{"version":3,"sources":["%s:%s"]}</script>)",
        url_scheme,
        std::string_view(file_url).substr(kFileSchemeAndSep.length()));
    OpenDevToolsWindow(url, false);
    RunTestFunction(window_, "waitForTestResultsAsMessage");
  }
};

// This test is flaky on Linux MSAN.
// TODO(https://crbug.com/463490299): Enable the test.
#if defined(MEMORY_SANITIZER) || defined(ADDRESS_SANITIZER) ||         \
    BUILDFLAG(CFI_CAST_CHECK) || BUILDFLAG(CFI_ICALL_CHECK) ||         \
    BUILDFLAG(CFI_ENFORCEMENT_TRAP) ||                                 \
    BUILDFLAG(CFI_ENFORCEMENT_DIAGNOSTIC) || BUILDFLAG(IS_CHROMEOS) || \
    BUILDFLAG(IS_LINUX)
#define MAYBE_CanGetFileResourceWithFileAccess \
  DISABLED_CanGetFileResourceWithFileAccess
#else
#define MAYBE_CanGetFileResourceWithFileAccess CanGetFileResourceWithFileAccess
#endif
IN_PROC_BROWSER_TEST_F(DevToolsExtensionFileAccessTest,
                       MAYBE_CanGetFileResourceWithFileAccess) {
  Run(true, "file:///");
}

// TODO(crbug.com/463490299): Tests time out on sanitizer bots.
#if defined(MEMORY_SANITIZER) || defined(ADDRESS_SANITIZER) || \
    BUILDFLAG(CFI_CAST_CHECK) || BUILDFLAG(CFI_ICALL_CHECK) || \
    BUILDFLAG(CFI_ENFORCEMENT_TRAP) || BUILDFLAG(CFI_ENFORCEMENT_DIAGNOSTIC)
#define MAYBE_CantGetFileResourceWithoutFileAccess \
  DISABLED_CantGetFileResourceWithoutFileAccess
#else
#define MAYBE_CantGetFileResourceWithoutFileAccess \
  CantGetFileResourceWithoutFileAccess
#endif
IN_PROC_BROWSER_TEST_F(DevToolsExtensionFileAccessTest,
                       MAYBE_CantGetFileResourceWithoutFileAccess) {
  Run(false, "file:///");
}

// TODO(crbug.com/463490299): Tests time out on sanitizer bots.
#if defined(MEMORY_SANITIZER) || defined(ADDRESS_SANITIZER) || \
    BUILDFLAG(CFI_CAST_CHECK) || BUILDFLAG(CFI_ICALL_CHECK) || \
    BUILDFLAG(CFI_ENFORCEMENT_TRAP) || BUILDFLAG(CFI_ENFORCEMENT_DIAGNOSTIC)
#define MAYBE_CantGetFileResourceWithoutFileAccessNoSlashes \
  DISABLED_CantGetFileResourceWithoutFileAccessNoSlashes
#else
#define MAYBE_CantGetFileResourceWithoutFileAccessNoSlashes \
  CantGetFileResourceWithoutFileAccessNoSlashes
#endif
IN_PROC_BROWSER_TEST_F(DevToolsExtensionFileAccessTest,
                       MAYBE_CantGetFileResourceWithoutFileAccessNoSlashes) {
  Run(false, "file:");
}

// TODO(crbug.com/463490299): Tests time out on sanitizer bots.
#if defined(MEMORY_SANITIZER) || defined(ADDRESS_SANITIZER) || \
    BUILDFLAG(CFI_CAST_CHECK) || BUILDFLAG(CFI_ICALL_CHECK) || \
    BUILDFLAG(CFI_ENFORCEMENT_TRAP) || BUILDFLAG(CFI_ENFORCEMENT_DIAGNOSTIC)
#define MAYBE_CantGetFileResourceWithoutFileAccessMixedCase \
  DISABLED_CantGetFileResourceWithoutFileAccessMixedCase
#else
#define MAYBE_CantGetFileResourceWithoutFileAccessMixedCase \
  CantGetFileResourceWithoutFileAccessMixedCase
#endif
IN_PROC_BROWSER_TEST_F(DevToolsExtensionFileAccessTest,
                       MAYBE_CantGetFileResourceWithoutFileAccessMixedCase) {
  Run(false, "fILe:");
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

// This test is flaky on Mac and Linux.
// TODO(crbug.com/40787389): Enable the test.
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)
#define MAYBE_TestNoScriptDuplicatesOnPanelSwitch \
  DISABLED_TestNoScriptDuplicatesOnPanelSwitch
#else
#define MAYBE_TestNoScriptDuplicatesOnPanelSwitch \
  TestNoScriptDuplicatesOnPanelSwitch
#endif
// Tests that scripts are not duplicated after Scripts Panel switch.
IN_PROC_BROWSER_TEST_F(DevToolsTest,
                       MAYBE_TestNoScriptDuplicatesOnPanelSwitch) {
  RunTest("testNoScriptDuplicatesOnPanelSwitch", kDebuggerTestPage);
}

// Tests that debugger works correctly if pause event occurs when DevTools
// frontend is being loaded.
// Flaky on win and linux: crbug.com/40134806.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#define MAYBE_TestPauseWhenLoadingDevTools DISABLED_TestPauseWhenLoadingDevTools
#else
#define MAYBE_TestPauseWhenLoadingDevTools TestPauseWhenLoadingDevTools
#endif
IN_PROC_BROWSER_TEST_F(DevToolsTest, MAYBE_TestPauseWhenLoadingDevTools) {
  RunTest("testPauseWhenLoadingDevTools", kPauseWhenLoadingDevTools);
}

// Tests network timing.
IN_PROC_BROWSER_TEST_F(DevToolsTest, TestNetworkTiming) {
  RunTest("testNetworkTiming", kSlowTestPage);
}

// Tests network size.
// TODO(crbug.com/40218872): Enable this flaky test. This is flaky on Linux
// debug build. See also: https://crrev.com/c/2772698
#if BUILDFLAG(IS_LINUX) && !defined(NDEBUG)
#define MAYBE_TestNetworkSize DISABLED_TestNetworkSize
#else
#define MAYBE_TestNetworkSize TestNetworkSize
#endif
IN_PROC_BROWSER_TEST_F(DevToolsTest, MAYBE_TestNetworkSize) {
  RunTest("testNetworkSize", kChunkedTestPage);
}

// Tests raw headers text.
// TODO(crbug.com/40218872): Enable this flaky test. This is flaky on Linux
// debug build.
#if BUILDFLAG(IS_LINUX) && !defined(NDEBUG)
#define MAYBE_TestNetworkSyncSize DISABLED_TestNetworkSyncSize
#else
#define MAYBE_TestNetworkSyncSize TestNetworkSyncSize
#endif
IN_PROC_BROWSER_TEST_F(DevToolsTest, MAYBE_TestNetworkSyncSize) {
  RunTest("testNetworkSyncSize", kChunkedTestPage);
}

namespace {

bool InterceptURLLoad(content::URLLoaderInterceptor::RequestParams* params) {
  const GURL& url = params->url_request.url;
  if (!base::EndsWith(url.GetPath(), kPushTestResource,
                      base::CompareCase::SENSITIVE)) {
    return false;
  }

  auto response = network::mojom::URLResponseHead::New();

  response->headers = new net::HttpResponseHeaders("200 OK\r\n\r\n");

  auto start_time = base::TimeTicks::Now() - base::Milliseconds(10);
  response->request_start = start_time;
  response->response_start = base::TimeTicks::Now();
  response->request_time = base::Time::Now() - base::Milliseconds(10);
  response->response_time = base::Time::Now();

  auto& load_timing = response->load_timing;
  load_timing.request_start = start_time;
  load_timing.request_start_time = response->request_time;
  load_timing.send_start = start_time;
  load_timing.send_end = base::TimeTicks::Now();
  load_timing.receive_headers_end = base::TimeTicks::Now();
  load_timing.push_start = start_time - base::Milliseconds(100);
  if (url.GetQuery() != kPushUseNullEndTime) {
    load_timing.push_end = base::TimeTicks::Now();
  }

  // The response's body is empty. The pipe is not filled.
  mojo::ScopedDataPipeProducerHandle producer_handle;
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  EXPECT_EQ(mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle),
            MOJO_RESULT_OK);
  params->client->OnReceiveResponse(std::move(response),
                                    std::move(consumer_handle), std::nullopt);
  params->client->OnComplete(network::URLLoaderCompletionStatus());
  return true;
}

}  // namespace

// TODO(crbug.com/40116595) Flaky
IN_PROC_BROWSER_TEST_F(DevToolsTest, DISABLED_TestNetworkPushTime) {
  content::URLLoaderInterceptor interceptor(
      base::BindRepeating(InterceptURLLoad));

  OpenDevToolsWindow(kPushTestPage, false);
  GURL push_url = embedded_test_server()->GetURL(kPushTestResource);

  DispatchOnTestSuite(window_, "testPushTimes", push_url.spec().c_str());

  CloseDevToolsWindow();
}

// Tests that console messages are not duplicated on navigation back.
// Flaking on windows swarm try runs: crbug.com/41129305.
// Also flaking on MSan runs: crbug.com/40751691.
// Flaking on Linux: crbug.com/381077063.
IN_PROC_BROWSER_TEST_F(DevToolsTest, DISABLED_TestConsoleOnNavigateBack) {
  RunTest("testConsoleOnNavigateBack", kNavigateBackTestPage);
}

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)
// Flaking on linux runs, see crbug.com/40638917.
#define MAYBE_TestDeviceEmulation DISABLED_TestDeviceEmulation
#else
#define MAYBE_TestDeviceEmulation TestDeviceEmulation
#endif
IN_PROC_BROWSER_TEST_F(DevToolsTest, MAYBE_TestDeviceEmulation) {
  RunTest("testDeviceMetricsOverrides", "about:blank");
}

IN_PROC_BROWSER_TEST_F(DevToolsTest, TestDispatchKeyEventDoesNotCrash) {
  RunTest("testDispatchKeyEventDoesNotCrash", "about:blank");
}

#if defined(USE_AURA)
using DevToolsVisibilityTest = DevToolsTest;

IN_PROC_BROWSER_TEST_F(DevToolsVisibilityTest,
                       TestMainWebContentsVisibilityWithDockedDevTools) {
  content::WebContents* web_contents = GetInspectedTab();
  OpenDevToolsWindow("about:blank", true);

  content::WebContents* devtools_contents =
      DevToolsWindow::GetInTabWebContents(web_contents, nullptr);
  ASSERT_TRUE(devtools_contents);

  EXPECT_EQ(web_contents->GetVisibility(), content::Visibility::VISIBLE);
  EXPECT_EQ(devtools_contents->GetVisibility(), content::Visibility::VISIBLE);

  CloseDevToolsWindow();

  EXPECT_EQ(web_contents->GetVisibility(), content::Visibility::VISIBLE);
}
#endif

#if !BUILDFLAG(IS_ANDROID)
class BrowserAutofillManagerTestDelegateDevtoolsImpl
    : public autofill::BrowserAutofillManagerTestDelegate {
 public:
  explicit BrowserAutofillManagerTestDelegateDevtoolsImpl(
      WebContents* inspected_contents)
      : inspected_contents_(inspected_contents) {}

  BrowserAutofillManagerTestDelegateDevtoolsImpl(
      const BrowserAutofillManagerTestDelegateDevtoolsImpl&) = delete;
  BrowserAutofillManagerTestDelegateDevtoolsImpl& operator=(
      const BrowserAutofillManagerTestDelegateDevtoolsImpl&) = delete;

  ~BrowserAutofillManagerTestDelegateDevtoolsImpl() override = default;

  void DidPreviewFormData() override {}

  void DidFillFormData() override {}

  void DidShowSuggestions() override {
    // Set an override for the minimum 500 ms threshold before enter key strokes
    // are accepted.
    if (base::WeakPtr<autofill::AutofillSuggestionController> controller =
            test_api(*autofill::ChromeAutofillClientTestApi::FromWebContents(
                         inspected_contents_.get()))
                .suggestion_controller()) {
      test_api(static_cast<autofill::AutofillPopupControllerImpl&>(*controller))
          .DisableThreshold(true);
    }
    ASSERT_TRUE(content::ExecJs(inspected_contents_,
                                "console.log('didShowSuggestions');"));
  }

  void DidHideSuggestions() override {}

 private:
  const raw_ptr<WebContents> inspected_contents_;
};

// Disabled. Failing on MacOS MSAN. See https://crbug.com/41392522.
// Also failing on Linux. See https://crbug.com/40754441.
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#define MAYBE_TestDispatchKeyEventShowsAutoFill \
  DISABLED_TestDispatchKeyEventShowsAutoFill
#else
#define MAYBE_TestDispatchKeyEventShowsAutoFill \
  TestDispatchKeyEventShowsAutoFill
#endif
IN_PROC_BROWSER_TEST_F(DevToolsTest, MAYBE_TestDispatchKeyEventShowsAutoFill) {
  OpenDevToolsWindow(kDispatchKeyEventShowsAutoFill, false);
  GetInspectedTab()->Focus();

  autofill::ContentAutofillDriver* autofill_driver =
      autofill::ContentAutofillDriver::GetForRenderFrameHost(
          GetInspectedTab()->GetPrimaryMainFrame());
  auto& autofill_manager = static_cast<autofill::BrowserAutofillManager&>(
      autofill_driver->GetAutofillManager());
  BrowserAutofillManagerTestDelegateDevtoolsImpl autofill_test_delegate(
      GetInspectedTab());
  autofill_test_delegate.Observe(autofill_manager);

  RunTestFunction(window_, "testDispatchKeyEventShowsAutoFill");
  CloseDevToolsWindow();
}

// Tests that allowed unhandled shortcuts are forwarded from inspected page
// into devtools frontend
IN_PROC_BROWSER_TEST_F(DevToolsTest, testKeyEventUnhandled) {
  OpenDevToolsWindow("about:blank", true);
  RunTestFunction(window_, "testKeyEventUnhandled");
  CloseDevToolsWindow();
}

// Tests that the keys that are forwarded from the browser update
// when their shortcuts change
IN_PROC_BROWSER_TEST_F(DevToolsTest, testForwardedKeysChanged) {
  OpenDevToolsWindow("about:blank", true);
  RunTestFunction(window_, "testForwardedKeysChanged");
  CloseDevToolsWindow();
}
#endif  // !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_F(DevToolsTest, testCloseActionRecorded) {
  base::UserActionTester user_action_tester;
  OpenDevToolsWindow("about:blank", true);
  CloseDevToolsWindow();

  EXPECT_EQ(1, user_action_tester.GetActionCount("DevTools_Close"));
}

// Test that showing a certificate in devtools does not crash the process.
// Disabled on windows as this opens a modal in its own thread, which leads to a
// test timeout.
#if BUILDFLAG(IS_WIN)
#define MAYBE_testShowCertificate DISABLED_testShowCertificate
#else
#define MAYBE_testShowCertificate testShowCertificate
#endif
IN_PROC_BROWSER_TEST_F(DevToolsTest, MAYBE_testShowCertificate) {
  OpenDevToolsWindow("about:blank", true);
  RunTestFunction(window_, "testShowCertificate");
  CloseDevToolsWindow();
}

// Tests that settings are stored in profile correctly.
IN_PROC_BROWSER_TEST_F(DevToolsTest, TestSettings) {
  // When isUnderTest=="true", localSettings are fully reset every time,
  // making it impossible to check that storage persists.
  OpenDevToolsWindow("about:blank", /*is_docked*/ true,
                     /*is_under_test*/ false);
  RunTestFunction(window_, "testSettings");
  CloseDevToolsWindow();
}

// Tests that external navigation from inspector page is always handled by
// DevToolsWindow and results in inspected page navigation.  See also
// https://crbug.com/40077090.
IN_PROC_BROWSER_TEST_F(DevToolsTest, TestDevToolsExternalNavigation) {
  OpenDevToolsWindow(kDebuggerTestPage, true);
  GURL url = embedded_test_server()->GetURL(kNavigateBackTestPage);
  content::TestNavigationObserver observer(GetInspectedTab());
  ASSERT_TRUE(
      content::ExecJs(main_web_contents(),
                      std::string("window.location = \"") + url.spec() + "\""));
  observer.Wait();

  ASSERT_TRUE(main_web_contents()->GetLastCommittedURL().SchemeIs(
      content::kChromeDevToolsScheme));
  ASSERT_EQ(url, GetInspectedTab()->GetLastCommittedURL());
  CloseDevToolsWindow();
}

#if !BUILDFLAG(IS_ANDROID)
// Tests that toolbox window is loaded when DevTools window is undocked.
// TODO(crbug.com/40929457) - Fix this failing browser test.
IN_PROC_BROWSER_TEST_F(DevToolsTest, DISABLED_TestToolboxLoadedUndocked) {
  OpenDevToolsWindow(kDebuggerTestPage, false);
  ASSERT_TRUE(toolbox_web_contents());
  DevToolsWindow* on_self =
      DevToolsWindowTesting::OpenDevToolsWindowSync(main_web_contents(), false);
  EXPECT_FALSE(DevToolsWindowTesting::Get(on_self)->toolbox_web_contents());
  DevToolsWindowTesting::CloseDevToolsWindowSync(on_self);
  CloseDevToolsWindow();
}

// Tests that toolbox window is not loaded when DevTools window is docked.
// TODO(crbug.com/40836594): Re-enable this test
IN_PROC_BROWSER_TEST_F(DevToolsTest, DISABLED_TestToolboxNotLoadedDocked) {
  OpenDevToolsWindow(kDebuggerTestPage, true);
  EXPECT_FALSE(toolbox_web_contents());
  DevToolsWindow* on_self =
      DevToolsWindowTesting::OpenDevToolsWindowSync(main_web_contents(), false);
  EXPECT_FALSE(DevToolsWindowTesting::Get(on_self)->toolbox_web_contents());
  DevToolsWindowTesting::CloseDevToolsWindowSync(on_self);
  CloseDevToolsWindow();
}

#endif  // !BUILDFLAG(IS_ANDROID)

// Tests that inspector will reattach to inspected page when it is reloaded
// after a crash. See http://crbug.com/40105374
IN_PROC_BROWSER_TEST_F(DevToolsTest, TestReattachAfterCrash) {
  OpenDevToolsWindow(kArbitraryPage, false);

#if BUILDFLAG(IS_ANDROID)
  // On Android, renderers run as bound Android Services whose OS priority is
  // controlled by service bindings (ChildBindingState). OpenDevToolsWindow()
  // launches a separate DevToolsActivity, which backgrounds the browser
  // activity and hides the inspected tab, downgrading its renderer's service
  // binding below VISIBLE. Because Android cannot use waitpid() on service
  // processes, ChildProcessLauncherHelper::GetTerminationInfo() only treats a
  // renderer exit as a crash if it held at least a VISIBLE binding (otherwise
  // assuming the OS reclaimed a background process and reporting normal
  // termination). Boost the tab's importance to MODERATE to maintain a VISIBLE
  // service binding so CrashTab() is recognized as a crash.
  GetInspectedTab()->SetPrimaryPageImportance(
      content::ChildProcessImportance::MODERATE,
      content::ChildProcessImportance::NORMAL);
#endif
  content::CrashTab(GetInspectedTab());
  content::TestNavigationObserver navigation_observer(GetInspectedTab(), 1);
  GetInspectedTab()->GetController().Reload(content::ReloadType::NORMAL, true);
  navigation_observer.Wait();

  ASSERT_TRUE(content::ExecJs(GetInspectedTab(), "console.log('PASS');"));
  RunTestFunction(window_, "waitForTestResultsInConsole");
  CloseDevToolsWindow();
}

IN_PROC_BROWSER_TEST_F(DevToolsTest, TestPageWithNoJavaScript) {
  OpenDevToolsWindow("about:blank", false);
  ASSERT_EQ(
      "function",
      content::EvalJs(
          main_web_contents(),
          "'' + (window.uiTests && (typeof uiTests.dispatchOnTestSuite));"))
      << "DevTools front-end is broken.";
  CloseDevToolsWindow();
}

#if !BUILDFLAG(IS_ANDROID)
class DevToolsAutoOpenerTest : public DevToolsTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(switches::kAutoOpenDevToolsForTabs);
    observer_ = std::make_unique<DevToolsWindowCreationObserver>();
  }

 protected:
  std::unique_ptr<DevToolsWindowCreationObserver> observer_;
};

// TODO(crbug.com/40742539): Flaky on debug builds.
#if !defined(NDEBUG)
#define MAYBE_TestAutoOpenForTabs DISABLED_TestAutoOpenForTabs
#elif BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX)
// TODO(crbug.com/40817460): Flaky failures
#define MAYBE_TestAutoOpenForTabs DISABLED_TestAutoOpenForTabs
#else
#define MAYBE_TestAutoOpenForTabs TestAutoOpenForTabs
#endif
IN_PROC_BROWSER_TEST_F(DevToolsAutoOpenerTest, MAYBE_TestAutoOpenForTabs) {
  {
    DevToolsWindowCreationObserver observer;
    ASSERT_TRUE(AddTabAtIndexToBrowser(browser(), 0, GURL("about:blank"),
                                       ui::PAGE_TRANSITION_AUTO_TOPLEVEL,
                                       false));
    observer.WaitForLoad();
  }
  BrowserWindowInterface* new_browser = nullptr;
  {
    DevToolsWindowCreationObserver observer;
    new_browser = CreateBrowser(browser()->GetProfile());
    observer.WaitForLoad();
  }
  {
    DevToolsWindowCreationObserver observer;
    ASSERT_TRUE(AddTabAtIndexToBrowser(new_browser, 0, GURL("about:blank"),
                                       ui::PAGE_TRANSITION_AUTO_TOPLEVEL,
                                       false));
    observer.WaitForLoad();
  }
  observer_->CloseAllSync();
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Very flaky on Linux only.  http://crbug.com/40770357
#if BUILDFLAG(IS_LINUX)
#define MAYBE_AutoAttachToWindowOpen DISABLED_AutoAttachToWindowOpen
#else
#define MAYBE_AutoAttachToWindowOpen AutoAttachToWindowOpen
#endif
IN_PROC_BROWSER_TEST_F(DevToolsTest, MAYBE_AutoAttachToWindowOpen) {
  OpenDevToolsWindow(kWindowOpenTestPage, false);
  DevToolsWindowTesting::Get(window_)->SetOpenNewWindowForPopups(true);
  DevToolsWindow* devtools_window = nullptr;
  {
    DevToolsWindowCreationObserver observer;
    ASSERT_TRUE(content::ExecJs(GetInspectedTab(),
                                "window.open('window_open.html', '_blank');"));
    observer.WaitForLoad();
    devtools_window = observer.devtools_window();
  }
  DispatchOnTestSuite(devtools_window, "waitForDebuggerPaused");
  DevToolsWindowTesting::CloseDevToolsWindowSync(devtools_window);
  CloseDevToolsWindow();
}

// TODO(crbug.com/40704377) Flaky
IN_PROC_BROWSER_TEST_F(DevToolsTest, DISABLED_SecondTabAfterDevTools) {
  OpenDevToolsWindow(kDebuggerTestPage, true);

  tabs::TabInterface* second_tab =
      TabListInterface::From(browser_window_interface())
          ->OpenTab(embedded_test_server()->GetURL(kDebuggerTestPage), 1);
  ASSERT_TRUE(second_tab);
  WebContents* second = second_tab->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(second));

  scoped_refptr<content::DevToolsAgentHost> agent(
      GetOrCreateDevToolsHostForWebContents(second));
  EXPECT_EQ("page", agent->GetType());

  CloseDevToolsWindow();
}

IN_PROC_BROWSER_TEST_F(WorkerDevToolsTest, InspectSharedWorker) {
  GURL url = embedded_test_server()->GetURL(kSharedWorkerTestPage);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      chrome_test_utils::GetActiveWebContents(this), url));

  scoped_refptr<DevToolsAgentHost> host =
      WaitForFirstSharedWorker(kSharedWorkerTestWorker);
  OpenDevToolsWindow(host);
  RunTestFunction(window_, "testSharedWorker");
  CloseDevToolsWindow();
}

// Flaky on multiple platforms. See http://crbug.com/40202857
IN_PROC_BROWSER_TEST_F(WorkerDevToolsTest,
                       DISABLED_PauseInSharedWorkerInitialization) {
  GURL url = embedded_test_server()->GetURL(kReloadSharedWorkerTestPage);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      chrome_test_utils::GetActiveWebContents(this), url));

  scoped_refptr<DevToolsAgentHost> host =
      WaitForFirstSharedWorker(kReloadSharedWorkerTestWorker);
  OpenDevToolsWindow(host);

  // We should make sure that the worker inspector has loaded before
  // terminating worker.
  RunTestFunction(window_, "testPauseInSharedWorkerInitialization1");

  host->Close();

  // Reload page to restart the worker.
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      chrome_test_utils::GetActiveWebContents(this), url));

  // Wait until worker script is paused on the debugger statement.
  RunTestFunction(window_, "testPauseInSharedWorkerInitialization2");
  CloseDevToolsWindow();
}

class DevToolsAgentHostTest : public DevToolsTest {};

// Tests DevToolsAgentHost retention by its target.
IN_PROC_BROWSER_TEST_F(DevToolsAgentHostTest, TestAgentHostReleased) {
  tabs::TabInterface* second_tab =
      TabListInterface::From(browser_window_interface())
          ->OpenTab(GURL("about:blank"), 1);
  ASSERT_TRUE(second_tab);
  WebContents* web_contents = second_tab->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(web_contents));
  DevToolsAgentHost* agent_raw =
      DevToolsAgentHost::GetOrCreateFor(web_contents).get();
  const std::string agent_id = agent_raw->GetId();
  ASSERT_EQ(agent_raw, DevToolsAgentHost::GetForId(agent_id).get())
      << "DevToolsAgentHost cannot be found by id";
  TabListInterface::From(browser_window_interface())
      ->CloseTab(second_tab->GetHandle());
  EXPECT_FALSE(DevToolsAgentHost::GetForId(agent_id).get())
      << "DevToolsAgentHost is not released when the tab is closed";
}

#if BUILDFLAG(ENABLE_EXTENSIONS)

class RemoteDebuggingTest : public extensions::ExtensionApiTest {
  void SetUpCommandLine(base::CommandLine* command_line) override {
    extensions::ExtensionApiTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(switches::kRemoteDebuggingPort, "9222");
    command_line->AppendSwitchASCII(switches::kRemoteAllowOrigins, "*");

    // Override the extension root path.
    base::PathService::Get(chrome::DIR_TEST_DATA, &test_data_dir_);
    test_data_dir_ = test_data_dir_.AppendASCII("devtools");
  }
};

// Fails on CrOS. crbug.com/40392997
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_RemoteDebugger DISABLED_RemoteDebugger
#else
// TODO(crbug.com/41478279): Flaky on all platforms.
#define MAYBE_RemoteDebugger DISABLED_RemoteDebugger
#endif
IN_PROC_BROWSER_TEST_F(RemoteDebuggingTest, MAYBE_RemoteDebugger) {
  ASSERT_TRUE(RunExtensionTest("target_list")) << message_;
}

IN_PROC_BROWSER_TEST_F(RemoteDebuggingTest, DiscoveryPage) {
  ASSERT_TRUE(RunExtensionTest("discovery_page")) << message_;
}

#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

IN_PROC_BROWSER_TEST_F(DevToolsTest, PolicyDisallowed) {
  DisallowDevTools(browser_window_interface());
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), GURL("about:blank")));
  content::WebContents* web_contents = GetWebContentsAt(0);
  DevToolsWindow::OpenDevToolsWindow(web_contents,
                                     DevToolsOpenedByAction::kUnknown);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);
  EXPECT_FALSE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));
}

IN_PROC_BROWSER_TEST_F(DevToolsTest, PolicyDisallowedCloseConnection) {
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), GURL("about:blank")));
  content::WebContents* web_contents = GetWebContentsAt(0);
  DevToolsWindow::OpenDevToolsWindow(web_contents,
                                     DevToolsOpenedByAction::kUnknown);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);

  // Policy change must close the connection
  DisallowDevTools(browser_window_interface());
  EXPECT_FALSE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));
}

// Tests that when a DevToolsAgentHost has an attached client without a
// DevToolsWindow (e.g., remote debugging or automation sessions), changing
// the developer tools policy to disallowed forcefully detaches the session.
IN_PROC_BROWSER_TEST_F(DevToolsTest, PolicyDisallowedDetachesAttachedClient) {
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), GURL("about:blank")));
  content::WebContents* web_contents = GetWebContentsAt(0);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);

  TestDevToolsAgentHostClient client;
  EXPECT_TRUE(client.Attach(agent_host));
  EXPECT_TRUE(agent_host->IsAttached());

  // Policy change must forcefully detach all active sessions from the agent
  // host even without a DevToolsWindow frontend.
  DisallowDevTools(browser_window_interface());

  EXPECT_FALSE(agent_host->IsAttached());
  EXPECT_TRUE(client.closed());
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
using ManifestLocation = extensions::mojom::ManifestLocation;
class DevToolsDisallowedForForceInstalledExtensionsPolicyTest
    : public extensions::ExtensionBrowserTest {
 public:
  // Installs an extensions, using the specified manifest location.
  // Contains assertions - callers should wrap calls of this method in
  // |ASSERT_NO_FATAL_FAILURE|.
  void InstallExtensionWithLocation(ManifestLocation location,
                                    std::string* extension_id) {
    base::FilePath crx_path;
    base::PathService::Get(chrome::DIR_TEST_DATA, &crx_path);
    crx_path = crx_path.AppendASCII("devtools")
                   .AppendASCII("extensions")
                   .AppendASCII("options.crx");
    const Extension* extension = InstallExtension(crx_path, 1, location);
    ASSERT_TRUE(extension);
    *extension_id = extension->id();
  }

  // Same as above, but also fills |*out_web_contents| with a |WebContents|
  // that has been navigated to the installed extension.
  void InstallExtensionAndOpen(ManifestLocation location,
                               content::WebContents** out_web_contents) {
    std::string extension_id;
    InstallExtensionWithLocation(location, &extension_id);
    GURL url("chrome-extension://" + extension_id + "/options.html");
    ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), url));
    *out_web_contents = GetActiveWebContents();
  }

  void PolicyInstallExtensionAndOpen(content::WebContents** out_web_contents) {
    InstallExtensionAndOpen(ManifestLocation::kExternalPolicyDownload,
                            out_web_contents);
  }

  void InstallComponentExtensionAndOpen(
      content::WebContents** out_web_contents) {
    InstallExtensionAndOpen(ManifestLocation::kExternalComponent,
                            out_web_contents);
  }
};

IN_PROC_BROWSER_TEST_F(DevToolsDisallowedForForceInstalledExtensionsPolicyTest,
                       AllowedForEmbeddedPdfViewer) {
  // DevTools are disallowed for policy-installed extensions by default,
  // but embedding a component extension like PDF viewer should not block
  // DevTools for the embedding page.

  // Set profile to managed.
  profile()->GetProfilePolicyConnector()->OverrideIsManagedForTesting(true);

  ASSERT_TRUE(embedded_test_server()->Start());

  // Navigate to a page with an embedded PDF.
  GURL main_url = embedded_test_server()->GetURL("/pdf/test-iframe.html");
  ASSERT_TRUE(NavigateToURL(GetActiveWebContents(), main_url));

  content::WebContents* web_contents = GetActiveWebContents();

  // Wait until ANY child frame commits a non-empty, non-about URL.
  ASSERT_TRUE(base::test::RunUntil([&] {
    bool found_valid_child = false;
    web_contents->GetPrimaryMainFrame()->ForEachRenderFrameHostWithAction(
        [&](content::RenderFrameHost* frame) {
          if (frame != web_contents->GetPrimaryMainFrame() &&
              !frame->GetLastCommittedURL().is_empty() &&
              !frame->GetLastCommittedURL().SchemeIs(url::kAboutScheme)) {
            found_valid_child = true;
            return content::RenderFrameHost::FrameIterationAction::kStop;
          }
          return content::RenderFrameHost::FrameIterationAction::kContinue;
        });
    return found_valid_child;
  }));

  // Try to open DevTools for the main page.
  DevToolsWindow::OpenDevToolsWindow(web_contents,
                                     DevToolsOpenedByAction::kUnknown);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);

  // It should be allowed.
  EXPECT_TRUE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));
}

IN_PROC_BROWSER_TEST_F(DevToolsDisallowedForForceInstalledExtensionsPolicyTest,
                       DisallowedForExternalPolicyDownloadExtension) {
  // DevTools are disallowed for policy-installed extensions by default.
  content::WebContents* web_contents = nullptr;
  ASSERT_NO_FATAL_FAILURE(PolicyInstallExtensionAndOpen(&web_contents));

  DevToolsWindow::OpenDevToolsWindow(web_contents,
                                     DevToolsOpenedByAction::kUnknown);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);
  EXPECT_FALSE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));
}

IN_PROC_BROWSER_TEST_F(DevToolsDisallowedForForceInstalledExtensionsPolicyTest,
                       DisallowedForComponentExtensionForManagedUsers) {
  // DevTools are disallowed for component extensions by default for managed
  // profiles.
  profile()->GetProfilePolicyConnector()->OverrideIsManagedForTesting(true);
  content::WebContents* web_contents = nullptr;
  ASSERT_NO_FATAL_FAILURE(InstallComponentExtensionAndOpen(&web_contents));

  DevToolsWindow::OpenDevToolsWindow(web_contents,
                                     DevToolsOpenedByAction::kUnknown);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);
  EXPECT_FALSE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));
}

IN_PROC_BROWSER_TEST_F(DevToolsDisallowedForForceInstalledExtensionsPolicyTest,
                       AllowedForComponentExtensionForNonManagedUsers) {
  // DevTools are allowed for component extensions by default non-managed
  // profiles.
  content::WebContents* web_contents = nullptr;
  ASSERT_NO_FATAL_FAILURE(InstallComponentExtensionAndOpen(&web_contents));

  DevToolsWindow::OpenDevToolsWindow(web_contents,
                                     DevToolsOpenedByAction::kUnknown);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);
  ASSERT_TRUE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));
}

IN_PROC_BROWSER_TEST_F(DevToolsDisallowedForForceInstalledExtensionsPolicyTest,
                       ExtensionConnectionClosedOnPolicyChange) {
  AllowDevTools(browser_window_interface());
  content::WebContents* web_contents = nullptr;
  ASSERT_NO_FATAL_FAILURE(PolicyInstallExtensionAndOpen(&web_contents));

  DevToolsWindow::OpenDevToolsWindow(web_contents,
                                     DevToolsOpenedByAction::kUnknown);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);

  ASSERT_TRUE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));

  // Policy change must close the connection with the policy installed
  // extension.
  DisallowDevToolsForForceInstalledExtensions(browser_window_interface());
  EXPECT_FALSE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));
}

// TODO(crbug.com/405219356, crbug.com/406406862): Enable on Android.
// This requires the support of DevTools in a web app window.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_ClosedAfterNavigationToExtension \
  DISABLED_ClosedAfterNavigationToExtension
#else
#define MAYBE_ClosedAfterNavigationToExtension ClosedAfterNavigationToExtension
#endif
IN_PROC_BROWSER_TEST_F(DevToolsDisallowedForForceInstalledExtensionsPolicyTest,
                       MAYBE_ClosedAfterNavigationToExtension) {
  // DevTools are disallowed for policy-installed extensions by default.
  std::string extension_id;
  ASSERT_NO_FATAL_FAILURE(InstallExtensionWithLocation(
      ManifestLocation::kExternalPolicyDownload, &extension_id));
  content::WebContents* web_contents = GetActiveWebContents();

  // It's possible to open DevTools for about:blank.
  ASSERT_TRUE(NavigateToURL(web_contents, GURL("about:blank")));
  DevToolsWindow::OpenDevToolsWindow(web_contents,
                                     DevToolsOpenedByAction::kUnknown);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);
  ASSERT_TRUE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));

  // Navigating to extension page should close DevTools.
  ASSERT_TRUE(NavigateToURL(
      web_contents,
      GURL("chrome-extension://" + extension_id + "/options.html")));
  EXPECT_FALSE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));
}

IN_PROC_BROWSER_TEST_F(DevToolsDisallowedForForceInstalledExtensionsPolicyTest,
                       AboutBlankConnectionKeptOnPolicyChange) {
  AllowDevTools(browser_window_interface());

  std::string extension_id;
  ASSERT_NO_FATAL_FAILURE(InstallExtensionWithLocation(
      ManifestLocation::kExternalPolicyDownload, &extension_id));
  content::WebContents* web_contents = GetActiveWebContents();

  ASSERT_TRUE(NavigateToURL(web_contents, GURL("about:blank")));
  DevToolsWindow::OpenDevToolsWindow(web_contents,
                                     DevToolsOpenedByAction::kUnknown);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);
  ASSERT_TRUE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));

  // Policy change to must not disrupt CDP coneciton unrelated to a force
  // installed extension.
  DisallowDevToolsForForceInstalledExtensions(browser_window_interface());
  ASSERT_TRUE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));
}

IN_PROC_BROWSER_TEST_F(
    DevToolsDisallowedForForceInstalledExtensionsPolicyTest,
    ExtensionMainFrameWithBlocklistedIframeDoesNotBlockDevToolsForMainFrame) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL blocked_url(embedded_test_server()->GetURL("/title1.html"));

  base::ListValue blocklist;
  blocklist.Append(blocked_url.spec());
  profile()->GetPrefs()->SetList(prefs::kDeveloperToolsAvailabilityBlocklist,
                                 std::move(blocklist));

  content::WebContents* web_contents = nullptr;
  InstallExtensionAndOpen(ManifestLocation::kInternal, &web_contents);
  ASSERT_TRUE(web_contents);

  EXPECT_TRUE(DevToolsWindow::AllowDevToolsFor(profile(), web_contents));

  content::TestNavigationObserver nav_observer(web_contents);
  ASSERT_TRUE(content::ExecJs(web_contents->GetPrimaryMainFrame(),
                              "let iframe = document.createElement('iframe');"
                              "iframe.src = '" +
                                  blocked_url.spec() +
                                  "';"
                                  "document.body.appendChild(iframe);"));
  nav_observer.Wait();

  EXPECT_TRUE(DevToolsWindow::AllowDevToolsFor(profile(), web_contents));

  DevToolsWindow::OpenDevToolsWindow(web_contents,
                                     DevToolsOpenedByAction::kUnknown);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);
  EXPECT_TRUE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));

  content::RenderFrameHost* iframe_host =
      content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(iframe_host);
  EXPECT_FALSE(
      IsInspectionAllowed(profile(), iframe_host->GetLastCommittedURL()));
}

IN_PROC_BROWSER_TEST_F(
    DevToolsDisallowedForForceInstalledExtensionsPolicyTest,
    ForceInstalledExtensionWithAllowlistedIframeStillBlocked) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL allowed_url(embedded_test_server()->GetURL("/title1.html"));

  base::ListValue allowlist;
  allowlist.Append(allowed_url.spec());
  profile()->GetPrefs()->SetList(prefs::kDeveloperToolsAvailabilityAllowlist,
                                 std::move(allowlist));

  content::WebContents* web_contents = nullptr;
  PolicyInstallExtensionAndOpen(&web_contents);
  ASSERT_TRUE(web_contents);

  EXPECT_FALSE(DevToolsWindow::AllowDevToolsFor(profile(), web_contents));

  content::TestNavigationObserver nav_observer(web_contents);
  ASSERT_TRUE(content::ExecJs(web_contents->GetPrimaryMainFrame(),
                              "let iframe = document.createElement('iframe');"
                              "iframe.src = '" +
                                  allowed_url.spec() +
                                  "';"
                                  "document.body.appendChild(iframe);"));
  nav_observer.Wait();

  EXPECT_FALSE(DevToolsWindow::AllowDevToolsFor(profile(), web_contents));

  DevToolsWindow::OpenDevToolsWindow(web_contents,
                                     DevToolsOpenedByAction::kUnknown);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);
  EXPECT_FALSE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));
}

IN_PROC_BROWSER_TEST_F(DevToolsDisallowedForForceInstalledExtensionsPolicyTest,
                       RegularExtensionWithAllowlistedIframeAllowed) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL allowed_url(embedded_test_server()->GetURL("/title1.html"));

  base::ListValue allowlist;
  allowlist.Append("chrome-extension://*");
  allowlist.Append(allowed_url.spec());
  profile()->GetPrefs()->SetList(prefs::kDeveloperToolsAvailabilityAllowlist,
                                 std::move(allowlist));

  content::WebContents* web_contents = nullptr;
  InstallExtensionAndOpen(ManifestLocation::kInternal, &web_contents);
  ASSERT_TRUE(web_contents);

  EXPECT_TRUE(DevToolsWindow::AllowDevToolsFor(profile(), web_contents));

  content::TestNavigationObserver nav_observer(web_contents);
  ASSERT_TRUE(content::ExecJs(web_contents->GetPrimaryMainFrame(),
                              "let iframe = document.createElement('iframe');"
                              "iframe.src = '" +
                                  allowed_url.spec() +
                                  "';"
                                  "document.body.appendChild(iframe);"));
  nav_observer.Wait();

  EXPECT_TRUE(DevToolsWindow::AllowDevToolsFor(profile(), web_contents));

  DevToolsWindow::OpenDevToolsWindow(web_contents,
                                     DevToolsOpenedByAction::kUnknown);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);
  EXPECT_TRUE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));
}

IN_PROC_BROWSER_TEST_F(
    DevToolsDisallowedForForceInstalledExtensionsPolicyTest,
    AllowlistedMainFrameWithRestrictedExtensionIframeBlocked) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL allowed_url(embedded_test_server()->GetURL("/title1.html"));

  base::ListValue allowlist;
  allowlist.Append(allowed_url.spec());
  profile()->GetPrefs()->SetList(prefs::kDeveloperToolsAvailabilityAllowlist,
                                 std::move(allowlist));

  base::FilePath extension_path =
      test_data_dir_.AppendASCII("web_accessible_resources")
          .AppendASCII("subframe");
  const Extension* extension = InstallExtension(
      extension_path, 1, ManifestLocation::kExternalPolicyDownload);
  ASSERT_TRUE(extension);
  std::string extension_id = extension->id();

  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, allowed_url));

  EXPECT_TRUE(DevToolsWindow::AllowDevToolsFor(profile(), web_contents));

  GURL extension_url("chrome-extension://" + extension_id +
                     "/web_accessible_page.html");
  content::TestNavigationObserver nav_observer(extension_url);
  nav_observer.WatchExistingWebContents();
  ASSERT_TRUE(content::ExecJs(
      web_contents->GetPrimaryMainFrame(),
      content::JsReplace("let iframe = document.createElement('iframe');"
                         "iframe.src = $1;"
                         "document.body.appendChild(iframe);",
                         extension_url)));
  nav_observer.Wait();

  EXPECT_TRUE(DevToolsWindow::AllowDevToolsFor(profile(), web_contents));

  DevToolsWindow::OpenDevToolsWindow(web_contents,
                                     DevToolsOpenedByAction::kUnknown);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);
  EXPECT_TRUE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));

  scoped_refptr<content::DevToolsAgentHost> subframe_agent_host;
  for (const auto& host : content::DevToolsAgentHost::GetOrCreateAll()) {
    if (host->GetURL() == extension_url) {
      subframe_agent_host = host;
      break;
    }
  }
  ASSERT_TRUE(subframe_agent_host);
  EXPECT_FALSE(IsInspectionAllowed(profile(), subframe_agent_host.get()));
}

IN_PROC_BROWSER_TEST_F(
    DevToolsDisallowedForForceInstalledExtensionsPolicyTest,
    AllowlistedMainFrameWithRestrictedExtensionIframeAllowedWhenPolicyAllowed) {
  AllowDevTools(browser_window_interface());

  ASSERT_TRUE(embedded_test_server()->Start());
  GURL allowed_url(embedded_test_server()->GetURL("/title1.html"));

  base::ListValue allowlist;
  allowlist.Append("chrome-extension://*");
  allowlist.Append(allowed_url.spec());
  profile()->GetPrefs()->SetList(prefs::kDeveloperToolsAvailabilityAllowlist,
                                 std::move(allowlist));

  base::FilePath extension_path =
      test_data_dir_.AppendASCII("web_accessible_resources")
          .AppendASCII("subframe");
  const Extension* extension = InstallExtension(
      extension_path, 1, ManifestLocation::kExternalPolicyDownload);
  ASSERT_TRUE(extension);
  std::string extension_id = extension->id();

  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, allowed_url));

  EXPECT_TRUE(DevToolsWindow::AllowDevToolsFor(profile(), web_contents));

  GURL extension_url("chrome-extension://" + extension_id +
                     "/web_accessible_page.html");
  content::TestNavigationObserver nav_observer(extension_url);
  nav_observer.WatchExistingWebContents();
  ASSERT_TRUE(content::ExecJs(
      web_contents->GetPrimaryMainFrame(),
      content::JsReplace("let iframe = document.createElement('iframe');"
                         "iframe.src = $1;"
                         "document.body.appendChild(iframe);",
                         extension_url)));
  nav_observer.Wait();

  EXPECT_TRUE(DevToolsWindow::AllowDevToolsFor(profile(), web_contents));

  DevToolsWindow::OpenDevToolsWindow(web_contents,
                                     DevToolsOpenedByAction::kUnknown);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);
  EXPECT_TRUE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));

  scoped_refptr<content::DevToolsAgentHost> subframe_agent_host;
  for (const auto& host : content::DevToolsAgentHost::GetOrCreateAll()) {
    if (host->GetURL() == extension_url) {
      subframe_agent_host = host;
      break;
    }
  }
  ASSERT_TRUE(subframe_agent_host);
  EXPECT_TRUE(IsInspectionAllowed(profile(), subframe_agent_host.get()));
}

class DevToolsAllowedByCommandLineSwitch
    : public DevToolsDisallowedForForceInstalledExtensionsPolicyTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    extensions::ExtensionBrowserTest::SetUpCommandLine(command_line);
    // Same as `ash::switches::kForceDevToolsAvailable`, but used as a
    // literal here so it's possible to verify that the switch does not apply on
    // non-ChromeOS platforms.
    const std::string kForceDevToolsAvailableBase = "force-devtools-available";
#if BUILDFLAG(IS_CHROMEOS)
    ASSERT_EQ(kForceDevToolsAvailableBase,
              ash::switches::kForceDevToolsAvailable);
#endif
    command_line->AppendSwitch("--" + kForceDevToolsAvailableBase);
  }
};

IN_PROC_BROWSER_TEST_F(DevToolsAllowedByCommandLineSwitch,
                       SwitchOverridesPolicyOnChromeOS) {
  // DevTools are disallowed for policy-installed extensions by default.
  content::WebContents* web_contents = nullptr;
  ASSERT_NO_FATAL_FAILURE(PolicyInstallExtensionAndOpen(&web_contents));

  DevToolsWindow::OpenDevToolsWindow(web_contents,
                                     DevToolsOpenedByAction::kUnknown);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);
#if BUILDFLAG(IS_CHROMEOS)
  EXPECT_TRUE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));
#else
  EXPECT_FALSE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));
#endif
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

class DevToolsNetInfoTest : public DevToolsTest {
 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    DevToolsTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kEnableNetworkInformationDownlinkMax);
    command_line->AppendSwitch(
        switches::kEnableExperimentalWebPlatformFeatures);
  }
};

IN_PROC_BROWSER_TEST_F(DevToolsNetInfoTest, EmulateNetworkConditions) {
  RunTest("testEmulateNetworkConditions", kEmulateNetworkConditionsPage);
}

IN_PROC_BROWSER_TEST_F(DevToolsNetInfoTest, OfflineNetworkConditions) {
  RunTest("testOfflineNetworkConditions", kEmulateNetworkConditionsPage);
}

#if !BUILDFLAG(IS_ANDROID)
class StaticURLDataSource : public content::URLDataSource {
 public:
  StaticURLDataSource(const std::string& source, const std::string& content)
      : source_(source), content_(content) {}

  StaticURLDataSource(const StaticURLDataSource&) = delete;
  StaticURLDataSource& operator=(const StaticURLDataSource&) = delete;

  ~StaticURLDataSource() override = default;

  // content::URLDataSource:
  std::string GetSource() override { return source_; }
  void StartDataRequest(const GURL& url,
                        const content::WebContents::Getter& wc_getter,
                        GotDataCallback callback) override {
    std::move(callback).Run(
        base::MakeRefCounted<base::RefCountedString>(std::string(content_)));
  }
  std::string GetMimeType(const GURL& url) override { return "text/html"; }
  bool ShouldAddContentSecurityPolicy() override { return false; }

 private:
  const std::string source_;
  const std::string content_;
};

class MockWebUIProvider
    : public TestChromeWebUIControllerFactory::WebUIProvider {
 public:
  MockWebUIProvider(const std::string& source, const std::string& content)
      : source_(source), content_(content) {}

  MockWebUIProvider(const MockWebUIProvider&) = delete;
  MockWebUIProvider& operator=(const MockWebUIProvider&) = delete;

  ~MockWebUIProvider() override = default;

  std::unique_ptr<content::WebUIController> NewWebUI(content::WebUI* web_ui,
                                                     const GURL& url) override {
    auto* profile = Profile::FromWebUI(web_ui);
    // Use the initial value of |source_| as a flag to ensure the data source is
    // only added once.
    if (source_ == "dummyurl") {
      content::URLDataSource::Add(profile,
                                  std::make_unique<StaticURLDataSource>(
                                      std::string(url.host()), content_));
      source_ = "added";  // Update state to prevent re-addition.
    }
    return std::make_unique<content::WebUIController>(web_ui);
  }

 private:
  std::string source_;
  std::string content_;
};

// This tests checks that window is correctly initialized when DevTools is
// opened while navigation through history with forward and back actions.
// (crbug.com/40476162)
IN_PROC_BROWSER_TEST_F(DevToolsTest, TestWindowInitializedOnNavigateBack) {
  TestChromeWebUIControllerFactory test_factory;
  content::ScopedWebUIControllerFactoryRegistration factory_registration(
      &test_factory);
  MockWebUIProvider mock_provider("dummyurl",
                                  "<script>\n"
                                  "  window.abc = 239;\n"
                                  "  console.log(abc);\n"
                                  "</script>");
  test_factory.AddFactoryOverride(GURL("chrome://foo/dummyurl").GetHost(),
                                  &mock_provider);

  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("chrome://foo/dummyurl")));
  DevToolsWindow* window =
      DevToolsWindowTesting::OpenDevToolsWindowSync(GetInspectedTab(), true);
  chrome::DuplicateTab(browser());
  chrome::SelectPreviousTab(browser());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("about:blank")));
  content::TestNavigationObserver back_navigation_observer(GetInspectedTab());
  chrome::GoBack(browser(), ui::mojom::WindowOpenDisposition::kCurrentTab);
  back_navigation_observer.Wait();
  RunTestFunction(window, "testWindowInitializedOnNavigateBack");

  DevToolsWindowTesting::CloseDevToolsWindowSync(window);
}
#endif  // !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_F(DevToolsTest, TestRawHeadersWithRedirectAndHSTS) {
  net::EmbeddedTestServer https_test_server(
      net::EmbeddedTestServer::TYPE_HTTPS);
  https_test_server.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
  https_test_server.ServeFilesFromSourceDirectory(GetChromeTestDataDir());
  ASSERT_TRUE(https_test_server.Start());
  // Localhost does not support HSTS, so we must serve from "a.test" instead.
  GURL https_url = https_test_server.GetURL("a.test", "/devtools/image.png");
  base::Time expiry = base::Time::Now() + base::Days(1000);
  bool include_subdomains = false;
  mojo::ScopedAllowSyncCallForTesting allow_sync_call;
  content::StoragePartition* partition =
      chrome_test_utils::GetProfile(this)->GetDefaultStoragePartition();
  base::RunLoop run_loop;
  partition->GetNetworkContext()->AddHSTS(
      https_url.GetHost(), expiry, include_subdomains, run_loop.QuitClosure());
  run_loop.Run();

  OpenDevToolsWindow(kArbitraryPage, false);

  net::EmbeddedTestServer test_server2;
  test_server2.AddDefaultHandlers();
  ASSERT_TRUE(test_server2.Start());
  GURL::Replacements replace_scheme;
  replace_scheme.SetSchemeStr("http");
  GURL http_url = https_url.ReplaceComponents(replace_scheme);
  GURL redirect_url =
      test_server2.GetURL("/server-redirect?" + http_url.spec());

  DispatchOnTestSuite(window_, "testRawHeadersWithHSTS",
                      redirect_url.spec().c_str());
  CloseDevToolsWindow();
}

// Tests that OpenInNewTab filters URLs.
// TODO(crbug.com/40847130): Flaky on Windows and Linux.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
#define MAYBE_TestOpenInNewTabFilter DISABLED_TestOpenInNewTabFilter
#else
#define MAYBE_TestOpenInNewTabFilter TestOpenInNewTabFilter
#endif
IN_PROC_BROWSER_TEST_F(DevToolsTest, MAYBE_TestOpenInNewTabFilter) {
  OpenDevToolsWindow(kDebuggerTestPage, false);
  DevToolsUIBindings::Delegate* bindings_delegate_ =
      static_cast<DevToolsUIBindings::Delegate*>(window_);
  std::string test_url =
      embedded_test_server()->GetURL(kDebuggerTestPage).spec();
  const std::string self_blob_url =
      base::StringPrintf("blob:%s", test_url.c_str());
  const std::string self_filesystem_url =
      base::StringPrintf("filesystem:%s", test_url.c_str());

  // Pairs include a URL string and expected URL string after filtering.
  std::vector<std::pair<std::string, std::string>> tests = {
      {test_url, test_url},
      {"data:,foo", "data:,foo"},
      {"about://inspect", "about:blank"},
      {"chrome://inspect", "about:blank"},
      {"chrome://inspect/#devices", "about:blank"},
      {self_blob_url, self_blob_url},
      {"blob:chrome://inspect", "about:blank"},
      {self_filesystem_url, self_filesystem_url},
      {"filesystem:chrome://inspect", "about:blank"},
      {"view-source:http://chromium.org", "about:blank"},
      {"file:///", "about:blank"},
      {"about://gpu", "about:blank"},
      {"chrome://gpu", "about:blank"},
      {"chrome://crash", "about:blank"},
      {"", "about:blank"},
  };

  for (const auto& pair : tests) {
    content::WebContentsAddedObserver observer;
    bindings_delegate_->OpenInNewTab(pair.first, /*initiator_id=*/std::nullopt);
    content::WebContents* new_wc = observer.GetWebContents();
    std::string opened_url = new_wc->GetVisibleURL().spec();
    EXPECT_EQ(opened_url, pair.second) << " while testing URL: " << pair.first;
  }

  CloseDevToolsWindow();
}

IN_PROC_BROWSER_TEST_F(DevToolsTest, TestOpenInNewTabFilterHardening) {
  OpenDevToolsWindow(kDebuggerTestPage, false);

  content::WebContents* main_web_contents =
      DevToolsWindowTesting::Get(window_)->main_web_contents();
  DevToolsUIBindings* bindings =
      DevToolsUIBindings::ForWebContents(main_web_contents);
  ASSERT_TRUE(bindings);

  // Cast to the Embedder Message Dispatcher Delegate to access OpenInNewTab
  auto* embedder_delegate =
      static_cast<DevToolsEmbedderMessageDispatcher::Delegate*>(bindings);

  std::string test_url =
      embedded_test_server()->GetURL(kDebuggerTestPage).spec();

  // Pairs include a URL string and expected URL string after filtering.
  std::vector<std::pair<std::string, std::string>> tests = {
      {test_url, test_url},
      {"chrome://settings", "about:blank"},
      {"chrome://inspect", "about:blank"},
      {"file:///", "about:blank"},
      {"unregistered:user", "about:blank"},
  };

  for (const auto& pair : tests) {
    content::WebContentsAddedObserver observer;
    embedder_delegate->OpenInNewTab(pair.first, /*initiator_id=*/std::nullopt);
    content::WebContents* new_wc = observer.GetWebContents();
    std::string opened_url = new_wc->GetVisibleURL().spec();
    EXPECT_EQ(opened_url, pair.second) << " while testing URL: " << pair.first;
  }

  CloseDevToolsWindow();
}

namespace {

// Has `open_in_new_tab` open a page served from a dedicated server on
// 127.0.0.1 and returns the headers of the resulting request. The destination
// site has a SameSite=Strict and a SameSite=Lax cookie set beforehand.
net::test_server::HttpRequest::HeaderMap OpenInNewTabAndGetRequestHeaders(
    Profile* profile,
    base::FunctionRef<void(const GURL& url)> open_in_new_tab) {
  // Serve the destination from a separate server so that the request can be
  // inspected. 127.0.0.1 is potentially trustworthy, so `Sec-Fetch-*` headers
  // are attached to requests to it.
  net::EmbeddedTestServer target_server;
  net::test_server::ExpectationHandler handler(&target_server);
  base::test::TestFuture<net::test_server::HttpRequest> request_future;
  handler.OnRequest("/target")
      .RespondWith(net::HTTP_OK)
      .SetValue(request_future);
  EXPECT_TRUE(target_server.Start());
  const GURL target_url = target_server.GetURL("/target");

  EXPECT_TRUE(
      content::SetCookie(profile, target_url, "strict=1; SameSite=Strict"));
  EXPECT_TRUE(content::SetCookie(profile, target_url, "lax=1; SameSite=Lax"));

  content::WebContentsAddedObserver observer;
  open_in_new_tab(target_url);
  content::WebContents* new_wc = observer.GetWebContents();

  EXPECT_TRUE(content::WaitForLoadStop(new_wc));
  return request_future.Get().headers;
}

// Same, via `window`'s OpenInNewTab attributed to `initiator_id`.
net::test_server::HttpRequest::HeaderMap OpenInNewTabAndGetRequestHeaders(
    Profile* profile,
    DevToolsWindow* window,
    const std::optional<std::string>& initiator_id) {
  return OpenInNewTabAndGetRequestHeaders(profile, [&](const GURL& url) {
    static_cast<DevToolsUIBindings::Delegate*>(window)->OpenInNewTab(
        url.spec(), initiator_id);
  });
}

// The DevTools frame id of `frame`, which is what the frontend passes as the
// initiator of a navigation.
std::string DevToolsFrameId(content::RenderFrameHost* frame) {
  return frame->GetDevToolsFrameToken().ToString();
}

// Matchers for the request headers that reveal how a navigation to 127.0.0.1
// was attributed: a same-site initiator makes the request carry the
// SameSite=Strict cookie, anything else (including an opaque origin) does not.
auto AttributedToSameSiteInitiator() {
  return testing::AllOf(testing::Contains(testing::Pair(
                            testing::StrCaseEq("Sec-Fetch-Site"), "same-site")),
                        testing::Contains(testing::Pair(
                            testing::StrCaseEq("Cookie"), "strict=1; lax=1")));
}

auto AttributedToCrossSiteInitiator() {
  return testing::AllOf(
      testing::Contains(
          testing::Pair(testing::StrCaseEq("Sec-Fetch-Site"), "cross-site")),
      testing::Contains(testing::Pair(testing::StrCaseEq("Cookie"), "lax=1")));
}

}  // namespace

// Tests that navigations started via OpenInNewTab are attributed to the frame
// or worker that the frontend names as the initiator, i.e. that
// `Sec-Fetch-Site` and the SameSite cookie context of the request are computed
// relative to that frame's origin, as if the link had been opened from there.
// Without an initiator, the request would be indistinguishable from a
// navigation typed into the omnibox (`Sec-Fetch-Site: none` and
// SameSite=Strict cookies attached), which would allow the inspected target to
// bypass the CSRF defenses of the destination; attributed to the main frame
// regardless of where the URL came from, an embedded cross-site frame could
// have the user issue a same-site request to its embedder. See
// https://crbug.com/554558674 and https://crbug.com/576204004.
//
// The destination is served from 127.0.0.1 (on a different port, so it is
// same-site but cross-origin with pages on 127.0.0.1) and the inspected page
// embeds a cross-site frame, either `127.0.0.1(a.test)` or `a.test(127.0.0.1)`.
class DevToolsOpenInNewTabAttributionTest : public DevToolsTest {
 protected:
  void OpenDevToolsOnPageWithFrame(const std::string& main_frame_host,
                                   const std::string& child_frame_host) {
    OpenDevToolsWindow(
        embedded_test_server()
            ->GetURL(
                main_frame_host,
                base::StrCat({"/cross_site_iframe_factory.html?",
                              main_frame_host, "(", child_frame_host, ")"}))
            .spec(),
        false);
  }

  content::RenderFrameHost* InspectedMainFrame() {
    return GetInspectedTab()->GetPrimaryMainFrame();
  }

  content::RenderFrameHost* InspectedChildFrame() {
    return content::ChildFrameAt(InspectedMainFrame(), 0);
  }

  net::test_server::HttpRequest::HeaderMap GetRequestHeaders(
      const std::optional<std::string>& initiator_id) {
    return OpenInNewTabAndGetRequestHeaders(chrome_test_utils::GetProfile(this),
                                            window_, initiator_id);
  }
};

IN_PROC_BROWSER_TEST_F(DevToolsOpenInNewTabAttributionTest, MainFrame) {
  OpenDevToolsOnPageWithFrame("127.0.0.1", "a.test");
  EXPECT_THAT(GetRequestHeaders(DevToolsFrameId(InspectedMainFrame())),
              AttributedToSameSiteInitiator());
}

IN_PROC_BROWSER_TEST_F(DevToolsOpenInNewTabAttributionTest, CrossSiteFrame) {
  // The destination is same-site with the inspected page, but the URL came
  // from the cross-site frame, so the request must not look same-site.
  OpenDevToolsOnPageWithFrame("127.0.0.1", "a.test");
  EXPECT_THAT(GetRequestHeaders(DevToolsFrameId(InspectedChildFrame())),
              AttributedToCrossSiteInitiator());
}

IN_PROC_BROWSER_TEST_F(DevToolsOpenInNewTabAttributionTest, SameSiteFrame) {
  // The destination is cross-site with the inspected page, but the URL came
  // from a frame that is same-site with it, so it is a same-site request.
  OpenDevToolsOnPageWithFrame("a.test", "127.0.0.1");
  EXPECT_THAT(GetRequestHeaders(DevToolsFrameId(InspectedChildFrame())),
              AttributedToSameSiteInitiator());
}

IN_PROC_BROWSER_TEST_F(DevToolsOpenInNewTabAttributionTest, NoInitiator) {
  // Without an initiator (e.g. for a URL that DevTools itself chose, or from
  // a frontend that does not pass one), the navigation gets an opaque
  // initiator origin: it is neither same-site with the inspected page nor
  // user-initiated.
  OpenDevToolsOnPageWithFrame("127.0.0.1", "a.test");
  EXPECT_THAT(GetRequestHeaders(std::nullopt),
              AttributedToCrossSiteInitiator());
  EXPECT_THAT(GetRequestHeaders(""), AttributedToCrossSiteInitiator());
}

IN_PROC_BROWSER_TEST_F(DevToolsOpenInNewTabAttributionTest, UnknownInitiator) {
  // An initiator that cannot be resolved (e.g. a frame that has been
  // navigated away since the URL was logged) is treated like no initiator.
  OpenDevToolsOnPageWithFrame("127.0.0.1", "a.test");
  EXPECT_THAT(GetRequestHeaders(base::UnguessableToken::Create().ToString()),
              AttributedToCrossSiteInitiator());
}

IN_PROC_BROWSER_TEST_F(DevToolsOpenInNewTabAttributionTest, FrameOfAnotherTab) {
  // Only frames of the inspected page can be named as the initiator; a frame
  // of another tab, even one that is same-site with the destination, is
  // treated like an unknown initiator.
  OpenDevToolsOnPageWithFrame("a.test", "a.test");
  content::WebContents* other_tab = nullptr;
  {
    content::WebContentsAddedObserver observer;
    static_cast<DevToolsUIBindings::Delegate*>(window_)->OpenInNewTab(
        embedded_test_server()->GetURL("127.0.0.1", kArbitraryPage).spec(),
        /*initiator_id=*/std::nullopt);
    other_tab = observer.GetWebContents();
    ASSERT_TRUE(content::WaitForLoadStop(other_tab));
  }
  EXPECT_THAT(
      GetRequestHeaders(DevToolsFrameId(other_tab->GetPrimaryMainFrame())),
      AttributedToCrossSiteInitiator());
}

// Tests the `openInNewTab` embedder message itself, i.e. that the initiator
// arrives when the frontend sends it as the second argument, and that the
// message still works when the frontend omits the argument or sends null (as
// frontends from before the argument existed do, and as JSON.stringify() turns
// an undefined argument into, respectively).
IN_PROC_BROWSER_TEST_F(DevToolsOpenInNewTabAttributionTest, EmbedderMessage) {
  OpenDevToolsOnPageWithFrame("127.0.0.1", "a.test");
  const std::string main_frame_id = DevToolsFrameId(InspectedMainFrame());
  const std::string child_frame_id = DevToolsFrameId(InspectedChildFrame());
  int next_message_id = 1;
  auto open_via_embedder_message = [&](const GURL& url,
                                       std::string_view params_js) {
    EXPECT_TRUE(content::ExecJs(
        main_web_contents(),
        content::JsReplace(
            base::StrCat({"DevToolsHost.sendMessageToEmbedder(JSON.stringify({"
                          "id: $1, method: 'openInNewTab', params: ",
                          params_js, "}));"}),
            next_message_id++, url.spec(), main_frame_id, child_frame_id)));
  };
  Profile* profile = chrome_test_utils::GetProfile(this);

  EXPECT_THAT(
      OpenInNewTabAndGetRequestHeaders(
          profile,
          [&](const GURL& url) { open_via_embedder_message(url, "[$2, $3]"); }),
      AttributedToSameSiteInitiator());
  EXPECT_THAT(
      OpenInNewTabAndGetRequestHeaders(
          profile,
          [&](const GURL& url) { open_via_embedder_message(url, "[$2, $4]"); }),
      AttributedToCrossSiteInitiator());
  EXPECT_THAT(
      OpenInNewTabAndGetRequestHeaders(
          profile,
          [&](const GURL& url) { open_via_embedder_message(url, "[$2]"); }),
      AttributedToCrossSiteInitiator());
  EXPECT_THAT(OpenInNewTabAndGetRequestHeaders(profile,
                                               [&](const GURL& url) {
                                                 open_via_embedder_message(
                                                     url, "[$2, null]");
                                               }),
              AttributedToCrossSiteInitiator());
}

// Same as above, for a DevTools window that inspects a worker. Such windows
// have no inspected WebContents, so there is no frame to attribute the
// navigation to -- the worker, which controls what is logged to its console
// just like a page does, has an origin but no frame -- and the navigation also
// has to be started without the help of the inspected WebContents' delegate.
//
// Not on Android, where DevToolsWindow::OpenInNewTab() cannot open a tab
// without an inspected WebContents (see the NOTIMPLEMENTED() there).
#if !BUILDFLAG(IS_ANDROID)
class DevToolsWorkerOpenInNewTabAttributionTest : public WorkerDevToolsTest {
 public:
  void SetUpOnMainThread() override {
    WorkerDevToolsTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
  }

 protected:
  // Opens DevTools on a shared worker of a page on 127.0.0.1, i.e. a worker
  // that is same-site with the destination.
  scoped_refptr<DevToolsAgentHost> OpenDevToolsOnSharedWorker() {
    EXPECT_TRUE(chrome_test_utils::NavigateToURL(
        chrome_test_utils::GetActiveWebContents(this),
        embedded_test_server()->GetURL("127.0.0.1", kSharedWorkerTestPage)));
    scoped_refptr<DevToolsAgentHost> worker =
        WaitForFirstSharedWorker(kSharedWorkerTestWorker);
    OpenDevToolsWindow(worker);
    return worker;
  }

  net::test_server::HttpRequest::HeaderMap GetRequestHeaders(
      const std::optional<std::string>& initiator_id) {
    return OpenInNewTabAndGetRequestHeaders(chrome_test_utils::GetProfile(this),
                                            window_, initiator_id);
  }
};

IN_PROC_BROWSER_TEST_F(DevToolsWorkerOpenInNewTabAttributionTest, Worker) {
  scoped_refptr<DevToolsAgentHost> worker = OpenDevToolsOnSharedWorker();
  EXPECT_THAT(GetRequestHeaders(worker->GetId()),
              AttributedToSameSiteInitiator());
  CloseDevToolsWindow();
}

IN_PROC_BROWSER_TEST_F(DevToolsWorkerOpenInNewTabAttributionTest, NoInitiator) {
  OpenDevToolsOnSharedWorker();
  EXPECT_THAT(GetRequestHeaders(std::nullopt),
              AttributedToCrossSiteInitiator());
  CloseDevToolsWindow();
}
#endif  // !BUILDFLAG(IS_ANDROID)

// TODO(crbug.com/578174226): Consistently failing on Android with DCHECK
// failed: !web_contents_ in WebContentsAddedObserver::WebContentsCreated.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_TestOpenSearchResultsInNewTab \
  DISABLED_TestOpenSearchResultsInNewTab
#else
#define MAYBE_TestOpenSearchResultsInNewTab TestOpenSearchResultsInNewTab
#endif
IN_PROC_BROWSER_TEST_F(DevToolsTest, MAYBE_TestOpenSearchResultsInNewTab) {
  OpenDevToolsWindow(kDebuggerTestPage, false);
  DevToolsUIBindings::Delegate* bindings_delegate_ =
      static_cast<DevToolsUIBindings::Delegate*>(window_);

  content::WebContentsAddedObserver observer;
  bindings_delegate_->OpenSearchResultsInNewTab("test query");
  content::WebContents* new_wc = observer.GetWebContents();

#if BUILDFLAG(IS_ANDROID)
  constexpr char kExpectedSearchPath[] =
      "/search?q=test+query&sourceid=chrome-mobile&ie=UTF-8";
#else
  constexpr char kExpectedSearchPath[] =
      "/search?q=test+query&sourceid=chrome&ie=UTF-8";
#endif
  const GURL expected_url =
      TemplateURLServiceFactory::GetForProfile(GetProfile())
          ->GetDefaultSearchProviderOrigin()
          .GetURL()
          .Resolve(kExpectedSearchPath);
  EXPECT_EQ(new_wc->GetVisibleURL(), expected_url);
  CloseDevToolsWindow();
}

IN_PROC_BROWSER_TEST_F(DevToolsTest, LoadNetworkResourceForFrontend) {
  std::string file_url =
      "file://" + base::PathService::CheckedGet(base::DIR_SRC_TEST_DATA_ROOT)
                      .AppendASCII("content/test/data/devtools/navigation.html")
                      .NormalizePathSeparatorsTo('/')
                      .AsUTF8Unsafe();

  GURL url(embedded_test_server()->GetURL("/"));
  ASSERT_TRUE(NavigateToURL(GetInspectedTab(),
                            embedded_test_server()->GetURL("/hello.html")));
  window_ =
      DevToolsWindowTesting::OpenDevToolsWindowSync(GetInspectedTab(), false);
  LoadLegacyFilesInFrontend(window_);
  RunTestMethod("testLoadResourceForFrontend", url.spec().c_str(),
                file_url.c_str());
  CloseDevToolsWindow();
}

// TODO(crbug.com/41435439) Disabled for flakiness.
IN_PROC_BROWSER_TEST_F(DevToolsTest, DISABLED_CreateBrowserContext) {
  GURL url(embedded_test_server()->GetURL("/devtools/empty.html"));
  window_ = DevToolsWindowTesting::OpenDiscoveryDevToolsWindowSync(
      browser_window_interface()->GetProfile());
  RunTestMethod("testCreateBrowserContext", url.spec().c_str());
  CloseDevToolsWindow();
}

// TODO(crbug.com/40708597): Flaky.
IN_PROC_BROWSER_TEST_F(DevToolsTest, DISABLED_DisposeEmptyBrowserContext) {
  window_ = DevToolsWindowTesting::OpenDiscoveryDevToolsWindowSync(
      browser_window_interface()->GetProfile());
  RunTestMethod("testDisposeEmptyBrowserContext");
  CloseDevToolsWindow();
}

IN_PROC_BROWSER_TEST_F(SitePerProcessDevToolsTest, InspectElement) {
  GURL url(embedded_test_server()->GetURL("a.com", "/devtools/oopif.html"));
  GURL iframe_url(
      embedded_test_server()->GetURL("b.com", "/devtools/oopif_frame.html"));

  WebContents* tab = GetInspectedTab();

  content::TestNavigationManager navigation_manager(tab, url);
  content::TestNavigationManager navigation_manager_iframe(tab, iframe_url);

  tab->GetController().LoadURL(url, content::Referrer(),
                               ui::PAGE_TRANSITION_LINK, std::string());

  ASSERT_TRUE(navigation_manager.WaitForNavigationFinished());
  ASSERT_TRUE(navigation_manager_iframe.WaitForNavigationFinished());
  EXPECT_TRUE(content::WaitForLoadStop(tab));

  std::vector<RenderFrameHost*> frames =
      CollectAllRenderFrameHosts(GetInspectedTab());
  ASSERT_EQ(2u, frames.size());
  ASSERT_NE(frames[0]->GetProcess(), frames[1]->GetProcess());
  RenderFrameHost* frame_host = frames[0]->GetParent() ? frames[0] : frames[1];

  DevToolsWindowCreationObserver observer;
  DevToolsWindow::InspectElement(frame_host, 100, 100);
  observer.WaitForLoad();
  DevToolsWindow* window = observer.devtools_window();

  DispatchOnTestSuite(window, "testInspectedElementIs", "INSPECTED-DIV");
  DevToolsWindowTesting::CloseDevToolsWindowSync(window);
}

IN_PROC_BROWSER_TEST_F(DevToolsTest, InspectElement) {
  GURL url(
      embedded_test_server()->GetURL("a.com", "/devtools/oopif_frame.html"));

  WebContents* tab = GetInspectedTab();

  content::TestNavigationManager navigation_manager(tab, url);

  tab->GetController().LoadURL(url, content::Referrer(),
                               ui::PAGE_TRANSITION_LINK, std::string());

  ASSERT_TRUE(navigation_manager.WaitForNavigationFinished());
  EXPECT_TRUE(content::WaitForLoadStop(tab));

  std::vector<RenderFrameHost*> frames =
      CollectAllRenderFrameHosts(GetInspectedTab());
  ASSERT_EQ(1u, frames.size());
  RenderFrameHost* frame_host = frames[0];

  DevToolsWindowCreationObserver observer;
  DevToolsWindow::InspectElement(frame_host, 100, 100);
  observer.WaitForLoad();
  DevToolsWindow* window = observer.devtools_window();

  DispatchOnTestSuite(window, "testInspectedElementIs", "INSPECTED-DIV");
  DevToolsWindowTesting::CloseDevToolsWindowSync(window);
}

IN_PROC_BROWSER_TEST_F(DevToolsTest, UKMTest) {
  ukm::TestAutoSetUkmRecorder test_ukm_recorder;
  GURL url(
      embedded_test_server()->GetURL("a.com", "/devtools/oopif_frame.html"));

  WebContents* tab = GetInspectedTab();
  tab->GetController().LoadURL(url, content::Referrer(),
                               ui::PAGE_TRANSITION_LINK, std::string());
  EXPECT_TRUE(content::WaitForLoadStop(tab));

  std::vector<RenderFrameHost*> frames =
      CollectAllRenderFrameHosts(GetInspectedTab());
  RenderFrameHost* frame_host = frames[0];
  DevToolsWindow::InspectElement(frame_host, 100, 100);

  // Make sure we are recording the UKM when DevTools are opened.
  auto ukm_entries = test_ukm_recorder.GetEntriesByName("DevTools.Opened");
  EXPECT_EQ(1u, ukm_entries.size());
  test_ukm_recorder.ExpectEntrySourceHasUrl(ukm_entries[0], url);
}

IN_PROC_BROWSER_TEST_F(DevToolsTest, ExistsForWebContentsAfterClosing) {
  EXPECT_FALSE(content::DevToolsAgentHost::HasFor(GetInspectedTab()));

  // Simulate opening devtools for the current tab.
  OpenDevToolsWindow(kDebuggerTestPage, true);
  ASSERT_TRUE(content::DevToolsAgentHost::HasFor(GetInspectedTab()));

  // Closes devtools window for the current tab i.e. exit the devtools
  // inspector.
  CloseDevToolsWindow();

  // The devtools window instance still exists for the current tab even though
  // it is now closed.
  ASSERT_TRUE(content::DevToolsAgentHost::HasFor(GetInspectedTab()));
}

#if !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_F(InProcessBrowserTest, BrowserCloseWithBeforeUnload) {
  EXPECT_FALSE(KeepAliveRegistry::GetInstance()->IsOriginRegistered(
      KeepAliveOrigin::REMOTE_DEBUGGING));
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
  WebContents* tab = browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(
      content::ExecJs(tab,
                      "window.addEventListener('beforeunload',"
                      "function(event) { event.returnValue = 'Foo'; });"));
  content::PrepContentsForBeforeUnloadTest(tab);
  BrowserHandler handler(nullptr, std::string());
  ui_test_utils::BrowserDestroyedObserver observer(browser());
  handler.Close();
  observer.Wait();
}

// Flaky.
// TODO(crbug.com/40721876): Re-enable.
IN_PROC_BROWSER_TEST_F(InProcessBrowserTest,
                       DISABLED_BrowserCloseWithContextMenuOpened) {
  EXPECT_FALSE(KeepAliveRegistry::GetInstance()->IsOriginRegistered(
      KeepAliveOrigin::REMOTE_DEBUGGING));
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
  auto callback = [](RenderViewContextMenu* context_menu) {
    BrowserHandler handler(nullptr, std::string());
    handler.Close();
  };
  WebContents* tab = browser()->tab_strip_model()->GetActiveWebContents();
  RenderViewContextMenu::RegisterMenuShownCallbackForTesting(
      base::BindOnce(callback));
  ui_test_utils::BrowserDestroyedObserver observer(browser());
  content::SimulateMouseClickAt(tab, 0, blink::WebMouseEvent::Button::kRight,
                                gfx::Point(15, 15));
  observer.Wait();
}

#if !BUILDFLAG(IS_CHROMEOS)
// Skip for ChromeOS because the keep alive is not created for ChromeOS.
// See https://crbug.com/40167603.
class KeepAliveDevToolsTest : public InProcessBrowserTest {
 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitchASCII(switches::kRemoteDebuggingPort, "0");
    command_line->AppendSwitch(switches::kNoStartupWindow);
  }
};

IN_PROC_BROWSER_TEST_F(KeepAliveDevToolsTest, KeepsAliveUntilBrowserClose) {
  EXPECT_FALSE(browser_shutdown::IsTryingToQuit());
  const auto* global_colection = GlobalBrowserCollection::GetInstance();
  EXPECT_TRUE(global_colection->IsEmpty());
  EXPECT_TRUE(KeepAliveRegistry::GetInstance()->IsKeepingAlive());
  EXPECT_TRUE(KeepAliveRegistry::GetInstance()->IsOriginRegistered(
      KeepAliveOrigin::REMOTE_DEBUGGING));
  chrome::NewEmptyWindow(ProfileManager::GetLastUsedProfile());
  EXPECT_FALSE(global_colection->IsEmpty());
  BrowserHandler handler(nullptr, std::string());
  ui_test_utils::BrowserDestroyedObserver observer;
  handler.Close();
  observer.Wait();
  EXPECT_FALSE(KeepAliveRegistry::GetInstance()->IsKeepingAlive());
  EXPECT_FALSE(KeepAliveRegistry::GetInstance()->IsOriginRegistered(
      KeepAliveOrigin::REMOTE_DEBUGGING));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)
#endif  // !BUILDFLAG(IS_ANDROID)

class DevToolsPolicyTest : public DevToolsTest {
 protected:
  DevToolsPolicyTest() {
    provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
  }

  void SetUpInProcessBrowserTestFixture() override {
    DevToolsTest::SetUpInProcessBrowserTestFixture();
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(&provider_);
  }
  testing::NiceMock<policy::MockConfigurationPolicyProvider> provider_;
};

IN_PROC_BROWSER_TEST_F(DevToolsPolicyTest, OpenBlockedDevTools) {
  base::ListValue blocklist;
  blocklist.Append("devtools://*");
  policy::PolicyMap policies;
  policies.Set(policy::key::kURLBlocklist, policy::POLICY_LEVEL_MANDATORY,
               policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
               base::Value(std::move(blocklist)), nullptr);
  provider_.UpdateChromePolicy(policies);
  WebContents* wc = chrome_test_utils::GetActiveWebContents(this);
  Profile* profile = Profile::FromBrowserContext(wc->GetBrowserContext());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !DevToolsWindow::AllowDevToolsFor(profile, wc); }));

  scoped_refptr<content::DevToolsAgentHost> agent(
      GetOrCreateDevToolsHostForWebContents(wc));
  DevToolsWindow* window = DevToolsWindow::FindDevToolsWindow(agent.get());
  ASSERT_EQ(nullptr, window);
  DevToolsWindow::OpenDevToolsWindow(wc, DevToolsOpenedByAction::kUnknown);
  window = DevToolsWindow::FindDevToolsWindow(agent.get());
  ASSERT_EQ(nullptr, window);
}

IN_PROC_BROWSER_TEST_F(DevToolsPolicyTest, BlockedDevToolsCreationFails) {
  base::ListValue blocklist;
  blocklist.Append("devtools://*");
  policy::PolicyMap policies;
  policies.Set(policy::key::kURLBlocklist, policy::POLICY_LEVEL_MANDATORY,
               policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
               base::Value(std::move(blocklist)), nullptr);
  provider_.UpdateChromePolicy(policies);
  WebContents* wc = chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !DevToolsWindow::AllowDevToolsFor(
        Profile::FromBrowserContext(wc->GetBrowserContext()), wc);
  }));
}

IN_PROC_BROWSER_TEST_F(DevToolsPolicyTest, IframeBlocked) {
  GURL main_url(
      embedded_test_server()->GetURL("/devtools/page_with_iframe.html"));
  GURL iframe_url(embedded_test_server()->GetURL("/devtools/iframe.html"));

  // Block the iframe URL.
  base::ListValue blocklist;
  blocklist.Append(iframe_url.spec());
  policy::PolicyMap policies;
  policies.Set(policy::key::kDeveloperToolsAvailability,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(0), nullptr);

  policies.Set(policy::key::kDeveloperToolsAvailabilityBlocklist,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(std::move(blocklist)),
               nullptr);

  provider_.UpdateChromePolicy(policies);
  base::RunLoop().RunUntilIdle();

  WebContents* web_contents = chrome_test_utils::GetActiveWebContents(this);
  // Navigate to the main page.
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(web_contents, main_url));

  // Check that devtools are allowed for the main page.
  EXPECT_TRUE(DevToolsWindow::AllowDevToolsFor(
      chrome_test_utils::GetProfile(this), web_contents));

  // Try to open devtools and verify it's opened.
  OpenDevToolsWindow(web_contents, false);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);
  EXPECT_TRUE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));

  // Verify that attempting to attach to the specific restricted iframe target
  // fails.
  content::RenderFrameHost* iframe_host =
      content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(iframe_host);
  EXPECT_FALSE(IsInspectionAllowed(chrome_test_utils::GetProfile(this),
                                   iframe_host->GetLastCommittedURL()));
}

IN_PROC_BROWSER_TEST_F(DevToolsPolicyTest, IframeOnAllowlistAndBlocklist) {
  GURL main_url(
      embedded_test_server()->GetURL("/devtools/page_with_iframe.html"));
  GURL iframe_url(embedded_test_server()->GetURL("/devtools/iframe.html"));

  // Block the iframe URL.
  base::ListValue blocklist;
  blocklist.Append(iframe_url.spec());

  // But also allowlist it. Allowlist takes precedence.
  base::ListValue allowlist;
  allowlist.Append(main_url.spec());
  allowlist.Append(iframe_url.spec());

  policy::PolicyMap policies;
  policies.Set(policy::key::kDeveloperToolsAvailabilityBlocklist,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(std::move(blocklist)),
               nullptr);
  policies.Set(policy::key::kDeveloperToolsAvailabilityAllowlist,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(std::move(allowlist)),
               nullptr);

  provider_.UpdateChromePolicy(policies);
  base::RunLoop().RunUntilIdle();

  WebContents* web_contents = chrome_test_utils::GetActiveWebContents(this);
  // Navigate to the main page.
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(web_contents, main_url));

  // Check that devtools are allowed.
  EXPECT_TRUE(DevToolsWindow::AllowDevToolsFor(
      chrome_test_utils::GetProfile(this), web_contents));

  // Try to open devtools and verify it's opened.
  OpenDevToolsWindow(web_contents, false);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);
  EXPECT_TRUE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));
}

IN_PROC_BROWSER_TEST_F(DevToolsPolicyTest,
                       IframeNavigatedToBlocklistedUrlDoesNotCloseDevTools) {
  GURL main_url(
      embedded_test_server()->GetURL("/devtools/page_with_iframe.html"));
  GURL iframe_url(embedded_test_server()->GetURL("/devtools/iframe.html"));
  GURL blocked_url(embedded_test_server()->GetURL("/title1.html"));

  // Allowlist main page and initial iframe URL. Block the target URL.
  base::ListValue allowlist;
  allowlist.Append(main_url.spec());
  allowlist.Append(iframe_url.spec());
  base::ListValue blocklist;
  blocklist.Append(blocked_url.spec());

  policy::PolicyMap policies;
  policies.Set(policy::key::kDeveloperToolsAvailability,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(0), nullptr);

  policies.Set(policy::key::kDeveloperToolsAvailabilityBlocklist,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(std::move(blocklist)),
               nullptr);
  policies.Set(policy::key::kDeveloperToolsAvailabilityAllowlist,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(std::move(allowlist)),
               nullptr);
  provider_.UpdateChromePolicy(policies);
  base::RunLoop().RunUntilIdle();

  WebContents* web_contents = chrome_test_utils::GetActiveWebContents(this);
  // Navigate to the main page.
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(web_contents, main_url));

  // Check that devtools are allowed and open them.
  EXPECT_TRUE(DevToolsWindow::AllowDevToolsFor(
      chrome_test_utils::GetProfile(this), web_contents));
  OpenDevToolsWindow(web_contents, false);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);
  EXPECT_TRUE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));

  // Navigate iframe to a blocklisted URL.
  content::TestNavigationObserver nav_observer(web_contents);
  content::RenderFrameHost* iframe_host =
      content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(iframe_host);
  ASSERT_TRUE(content::ExecJs(iframe_host,
                              "location.href = '" + blocked_url.spec() + "'"));
  nav_observer.Wait();

  // Check that devtools window is NOT closed.
  EXPECT_TRUE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));

  // Verify that attempting to attach to the specific restricted iframe target
  // fails.
  content::RenderFrameHost* new_iframe_host =
      content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(new_iframe_host);
  EXPECT_FALSE(IsInspectionAllowed(chrome_test_utils::GetProfile(this),
                                   new_iframe_host->GetLastCommittedURL()));
}

IN_PROC_BROWSER_TEST_F(DevToolsPolicyTest, IframeBlockedBecauseNotOnAllowlist) {
  GURL main_url(
      embedded_test_server()->GetURL("/devtools/page_with_iframe.html"));
  GURL iframe_url(embedded_test_server()->GetURL("/devtools/iframe.html"));

  // Allowlist only the main URL.
  base::ListValue allowlist;
  allowlist.Append(main_url.spec());

  policy::PolicyMap policies;
  policies.Set(policy::key::kDeveloperToolsAvailabilityAllowlist,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(std::move(allowlist)),
               nullptr);

  provider_.UpdateChromePolicy(policies);
  base::RunLoop().RunUntilIdle();

  WebContents* web_contents = chrome_test_utils::GetActiveWebContents(this);
  // Navigate to the main page.
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(web_contents, main_url));

  // Check that devtools are allowed because main frame is on allowlist.
  EXPECT_TRUE(DevToolsWindow::AllowDevToolsFor(
      chrome_test_utils::GetProfile(this), web_contents));

  // Try to open devtools and verify it's opened.
  OpenDevToolsWindow(web_contents, false);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);
  EXPECT_TRUE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));

  // Verify that attempting to attach to the specific restricted iframe target
  // fails.
  content::RenderFrameHost* iframe_host =
      content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(iframe_host);
  EXPECT_FALSE(IsInspectionAllowed(chrome_test_utils::GetProfile(this),
                                   iframe_host->GetLastCommittedURL()));
}

IN_PROC_BROWSER_TEST_F(DevToolsPolicyTest,
                       AddingNonAllowlistedIframeDoesNotCloseDevTools) {
  GURL main_url(embedded_test_server()->GetURL("/title1.html"));
  GURL non_allowlisted_url(
      embedded_test_server()->GetURL("/devtools/iframe.html"));

  // Allowlist only the main URL. Since non_allowlisted_url is not on the
  // allowlist, it is disallowed in allowlist-only mode.
  base::ListValue allowlist;
  allowlist.Append(main_url.spec());

  policy::PolicyMap policies;
  policies.Set(policy::key::kDeveloperToolsAvailabilityAllowlist,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(std::move(allowlist)),
               nullptr);

  provider_.UpdateChromePolicy(policies);

  WebContents* web_contents = chrome_test_utils::GetActiveWebContents(this);
  // Navigate to the allowlisted main page.
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(web_contents, main_url));

  // Check that devtools are allowed and open them.
  EXPECT_TRUE(DevToolsWindow::AllowDevToolsFor(
      chrome_test_utils::GetProfile(this), web_contents));
  OpenDevToolsWindow(web_contents, false);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);
  DevToolsWindow* window = DevToolsWindow::FindDevToolsWindow(agent_host.get());
  ASSERT_TRUE(window);

  // Dynamically create an iframe with a non-allowlisted URL.
  content::TestNavigationObserver nav_observer(web_contents);
  ASSERT_TRUE(content::ExecJs(web_contents,
                              "var iframe = document.createElement('iframe');"
                              "iframe.src = '" +
                                  non_allowlisted_url.spec() +
                                  "';"
                                  "document.body.appendChild(iframe);"));
  nav_observer.Wait();

  // Check that the DevTools window is NOT closed.
  EXPECT_TRUE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));

  // Verify that DevTools can still be reopened (if it were closed).
  EXPECT_TRUE(DevToolsWindow::AllowDevToolsFor(
      chrome_test_utils::GetProfile(this), web_contents));

  // Verify that attaching to the non-allowlisted iframe fails.
  content::RenderFrameHost* iframe_host =
      content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(iframe_host);
  EXPECT_FALSE(IsInspectionAllowed(chrome_test_utils::GetProfile(this),
                                   iframe_host->GetLastCommittedURL()));
}

IN_PROC_BROWSER_TEST_F(
    DevToolsPolicyTest,
    PageWithBlocklistedIframeDoesNotBlockDevToolsForMainFrame) {
  GURL blocked_url(embedded_test_server()->GetURL("/title1.html"));

  base::ListValue blocklist;
  blocklist.Append(blocked_url.spec());

  policy::PolicyMap policies;
  policies.Set(policy::key::kDeveloperToolsAvailabilityBlocklist,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(std::move(blocklist)),
               nullptr);
  provider_.UpdateChromePolicy(policies);

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      web_contents, embedded_test_server()->GetURL("/devtools/empty.html")));
  EXPECT_TRUE(DevToolsWindow::AllowDevToolsFor(
      chrome_test_utils::GetProfile(this), web_contents));

  content::TestNavigationObserver nav_observer(web_contents);
  ASSERT_TRUE(content::ExecJs(web_contents->GetPrimaryMainFrame(),
                              "let iframe = document.createElement('iframe');"
                              "iframe.src = '" +
                                  blocked_url.spec() +
                                  "';"
                                  "document.body.appendChild(iframe);"));
  nav_observer.Wait();

  EXPECT_TRUE(DevToolsWindow::AllowDevToolsFor(
      chrome_test_utils::GetProfile(this), web_contents));

  content::RenderFrameHost* iframe_host =
      content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(iframe_host);
  EXPECT_FALSE(IsInspectionAllowed(chrome_test_utils::GetProfile(this),
                                   iframe_host->GetLastCommittedURL()));
}

IN_PROC_BROWSER_TEST_F(DevToolsPolicyTest, AllowlistedUrlStaysOpenOnReload) {
  GURL main_url(embedded_test_server()->GetURL("/devtools/empty.html"));

  // Allowlist allowed URL.
  base::ListValue allowlist;
  allowlist.Append(main_url.spec());

  policy::PolicyMap policies;
  policies.Set(policy::key::kDeveloperToolsAvailabilityAllowlist,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(std::move(allowlist)),
               nullptr);
  provider_.UpdateChromePolicy(policies);
  base::RunLoop().RunUntilIdle();

  WebContents* web_contents = chrome_test_utils::GetActiveWebContents(this);
  // Navigate to the main page.
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(web_contents, main_url));

  // Check that devtools are allowed and open them.
  EXPECT_TRUE(DevToolsWindow::AllowDevToolsFor(
      chrome_test_utils::GetProfile(this), web_contents));
  OpenDevToolsWindow(web_contents, false);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);
  EXPECT_TRUE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));

  // Reload the page.
  web_contents->GetController().Reload(content::ReloadType::NORMAL, false);
  EXPECT_TRUE(content::WaitForLoadStop(web_contents));

  // Check that devtools window is still open.
  EXPECT_TRUE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));
}

IN_PROC_BROWSER_TEST_F(DevToolsPolicyTest,
                       BlocklistPolicyUpdateDetachesAttachedClient) {
  GURL page_url(embedded_test_server()->GetURL("/devtools/empty.html"));

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(web_contents, page_url));

  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);

  TestDevToolsAgentHostClient client;
  EXPECT_TRUE(client.Attach(agent_host));
  EXPECT_TRUE(agent_host->IsAttached());

  // Block the page URL.
  base::ListValue blocklist;
  blocklist.Append(page_url.spec());

  policy::PolicyMap policies;
  policies.Set(policy::key::kDeveloperToolsAvailabilityBlocklist,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(std::move(blocklist)),
               nullptr);
  provider_.UpdateChromePolicy(policies);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !agent_host->IsAttached(); }));
  EXPECT_TRUE(client.closed());
}

IN_PROC_BROWSER_TEST_F(DevToolsPolicyTest,
                       AllowlistPolicyUpdateDetachesAttachedClient) {
  GURL page_url(embedded_test_server()->GetURL("/devtools/empty.html"));
  GURL other_url(embedded_test_server()->GetURL("/title1.html"));

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(web_contents, page_url));

  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);

  TestDevToolsAgentHostClient client;
  EXPECT_TRUE(client.Attach(agent_host));
  EXPECT_TRUE(agent_host->IsAttached());

  // Allowlist only a different URL. Since page_url is not on the allowlist and
  // the blocklist is empty, page_url becomes disallowed.
  base::ListValue allowlist;
  allowlist.Append(other_url.spec());

  policy::PolicyMap policies;
  policies.Set(policy::key::kDeveloperToolsAvailabilityAllowlist,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(std::move(allowlist)),
               nullptr);
  provider_.UpdateChromePolicy(policies);

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !agent_host->IsAttached(); }));
  EXPECT_TRUE(client.closed());
}

IN_PROC_BROWSER_TEST_F(DevToolsPolicyTest,
                       AllowlistPolicyUpdateKeepsAttachedClient) {
  GURL page_url(embedded_test_server()->GetURL("/devtools/empty.html"));

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(web_contents, page_url));

  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);

  TestDevToolsAgentHostClient client;
  EXPECT_TRUE(client.Attach(agent_host));
  EXPECT_TRUE(agent_host->IsAttached());

  // Allowlist the page URL.
  base::ListValue allowlist;
  allowlist.Append(page_url.spec());

  policy::PolicyMap policies;
  policies.Set(policy::key::kDeveloperToolsAvailabilityAllowlist,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(std::move(allowlist)),
               nullptr);
  provider_.UpdateChromePolicy(policies);

  auto* checker =
      policy::DeveloperToolsPolicyCheckerFactory::GetForBrowserContext(
          chrome_test_utils::GetProfile(this));
  ASSERT_TRUE(checker);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return checker->IsUrlAllowedByPolicy(page_url); }));

  EXPECT_TRUE(agent_host->IsAttached());
  EXPECT_FALSE(client.closed());
}

IN_PROC_BROWSER_TEST_F(DevToolsPolicyTest,
                       BlocklistPolicyUpdateKeepsAttachedClient) {
  GURL page_url(embedded_test_server()->GetURL("/devtools/empty.html"));
  GURL other_url(embedded_test_server()->GetURL("/title1.html"));

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(web_contents, page_url));

  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);

  TestDevToolsAgentHostClient client;
  EXPECT_TRUE(client.Attach(agent_host));
  EXPECT_TRUE(agent_host->IsAttached());

  // Blocklist a different URL.
  base::ListValue blocklist;
  blocklist.Append(other_url.spec());

  policy::PolicyMap policies;
  policies.Set(policy::key::kDeveloperToolsAvailabilityBlocklist,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(std::move(blocklist)),
               nullptr);
  provider_.UpdateChromePolicy(policies);

  auto* checker =
      policy::DeveloperToolsPolicyCheckerFactory::GetForBrowserContext(
          chrome_test_utils::GetProfile(this));
  ASSERT_TRUE(checker);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return checker->IsUrlBlockedByPolicy(other_url); }));

  EXPECT_TRUE(agent_host->IsAttached());
  EXPECT_FALSE(client.closed());
}

// Verifies that a pending navigation to an allowlisted URL cannot be used to
// bypass the policy while a non-allowlisted document is still committed. The
// visible URL updates as soon as the navigation starts, but the policy must be
// enforced against the committed document as well.
IN_PROC_BROWSER_TEST_F(DevToolsPolicyTest,
                       PendingNavigationToAllowlistedUrlDoesNotBypassPolicy) {
  GURL blocked_url(embedded_test_server()->GetURL("a.com", "/title1.html"));
  GURL allowed_url(
      embedded_test_server()->GetURL("b.com", "/devtools/empty.html"));

  // Allowlist only `allowed_url`; everything else is disallowed.
  base::ListValue allowlist;
  allowlist.Append(allowed_url.spec());

  policy::PolicyMap policies;
  policies.Set(policy::key::kDeveloperToolsAvailabilityAllowlist,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(std::move(allowlist)),
               nullptr);
  provider_.UpdateChromePolicy(policies);
  base::RunLoop().RunUntilIdle();

  WebContents* web_contents = chrome_test_utils::GetActiveWebContents(this);
  Profile* profile = chrome_test_utils::GetProfile(this);

  // Commit a non-allowlisted page. DevTools must be disallowed.
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(web_contents, blocked_url));
  EXPECT_FALSE(DevToolsWindow::AllowDevToolsFor(profile, web_contents));

  // Start a navigation to the allowlisted URL but pause it before it commits.
  content::TestNavigationManager manager(web_contents, allowed_url);
  web_contents->GetController().LoadURL(allowed_url, content::Referrer(),
                                        ui::PAGE_TRANSITION_TYPED,
                                        std::string());
  ASSERT_TRUE(manager.WaitForRequestStart());

  // The visible URL already reflects the pending allowlisted navigation, while
  // the committed document is still the non-allowlisted page.
  EXPECT_EQ(web_contents->GetURL(), allowed_url);
  EXPECT_EQ(web_contents->GetLastCommittedURL(), blocked_url);

  // DevTools must still be disallowed and must not open.
  EXPECT_FALSE(DevToolsWindow::AllowDevToolsFor(profile, web_contents));
  DevToolsWindow::OpenDevToolsWindow(web_contents,
                                     DevToolsOpenedByAction::kUnknown);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);
  EXPECT_FALSE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));

  // Once the allowlisted navigation commits, DevTools become allowed.
  ASSERT_TRUE(manager.WaitForNavigationFinished());
  EXPECT_EQ(web_contents->GetLastCommittedURL(), allowed_url);
  EXPECT_TRUE(DevToolsWindow::AllowDevToolsFor(profile, web_contents));
}

// Verifies that both the headful DevTools window (tab target) and the
// main-frame RenderFrameDevToolsAgentHost detach when a committed same-document
// navigation enters a blocklisted path, including on android_browsertests where
// HeadlessModeProtocolBrowserTest does not run.
IN_PROC_BROWSER_TEST_F(DevToolsPolicyTest,
                       SameDocumentNavigationToBlocklistedUrlClosesDevTools) {
  GURL initial_url(embedded_test_server()->GetURL("/devtools/empty.html"));
  GURL blocked_url(embedded_test_server()->GetURL("/devtools/blocked_route"));

  base::ListValue blocklist;
  blocklist.Append(blocked_url.spec());

  policy::PolicyMap policies;
  policies.Set(policy::key::kDeveloperToolsAvailabilityBlocklist,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(std::move(blocklist)),
               nullptr);
  provider_.UpdateChromePolicy(policies);
  base::RunLoop().RunUntilIdle();

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(web_contents, initial_url));

  OpenDevToolsWindow(web_contents, false);
  auto tab_agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);
  EXPECT_TRUE(DevToolsWindow::FindDevToolsWindow(tab_agent_host.get()));

  auto page_agent_host =
      content::DevToolsAgentHost::GetOrCreateFor(web_contents);
  TestDevToolsAgentHostClient page_client;
  EXPECT_TRUE(page_client.Attach(page_agent_host));
  EXPECT_TRUE(page_agent_host->IsAttached());

  content::TestNavigationObserver nav_observer(web_contents);
  ASSERT_TRUE(content::ExecJs(
      web_contents, content::JsReplace("history.pushState({}, '', $1);",
                                       blocked_url.spec())));
  nav_observer.Wait();

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !DevToolsWindow::FindDevToolsWindow(tab_agent_host.get()) &&
           !page_agent_host->IsAttached();
  }));
  EXPECT_TRUE(page_client.closed());
  EXPECT_FALSE(page_client.Attach(page_agent_host));
}

class DevToolsPolicySitePerProcessTest : public DevToolsPolicyTest {
 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    DevToolsPolicyTest::SetUpCommandLine(command_line);
    // Android doesn't isolate all sites by default; the OOPIF test needs a
    // separate frame target.
    content::IsolateAllSitesForTesting(command_line);
  }
};

IN_PROC_BROWSER_TEST_F(
    DevToolsPolicySitePerProcessTest,
    OopifSameDocumentNavigationToBlocklistedUrlDetachesFrameTarget) {
  GURL main_url(
      embedded_test_server()->GetURL("a.com", "/devtools/empty.html"));
  GURL initial_oopif_url(
      embedded_test_server()->GetURL("b.com", "/devtools/empty.html"));
  GURL blocked_oopif_url(
      embedded_test_server()->GetURL("b.com", "/devtools/blocked_route"));

  base::ListValue blocklist;
  blocklist.Append(blocked_oopif_url.spec());

  policy::PolicyMap policies;
  policies.Set(policy::key::kDeveloperToolsAvailabilityBlocklist,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(std::move(blocklist)),
               nullptr);
  provider_.UpdateChromePolicy(policies);
  base::RunLoop().RunUntilIdle();

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(web_contents, main_url));

  content::TestNavigationObserver iframe_load_observer(web_contents);
  ASSERT_TRUE(content::ExecJs(
      web_contents,
      content::JsReplace("const iframe = document.createElement('iframe');"
                         "iframe.src = $1;"
                         "document.body.appendChild(iframe);",
                         initial_oopif_url.spec())));
  iframe_load_observer.Wait();

  OpenDevToolsWindow(web_contents, false);
  auto tab_agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);
  EXPECT_TRUE(DevToolsWindow::FindDevToolsWindow(tab_agent_host.get()));

  scoped_refptr<content::DevToolsAgentHost> oopif_agent_host;
  for (const auto& host : content::DevToolsAgentHost::GetOrCreateAll()) {
    if (host->GetType() == content::DevToolsAgentHost::kTypeFrame &&
        host->GetURL() == initial_oopif_url) {
      oopif_agent_host = host;
      break;
    }
  }
  ASSERT_TRUE(oopif_agent_host);

  TestDevToolsAgentHostClient oopif_client;
  EXPECT_TRUE(oopif_client.Attach(oopif_agent_host));
  EXPECT_TRUE(oopif_agent_host->IsAttached());

  content::RenderFrameHost* oopif_rfh =
      content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(oopif_rfh);
  content::TestNavigationObserver oopif_nav_observer(web_contents);
  ASSERT_TRUE(content::ExecJs(
      oopif_rfh, content::JsReplace("history.pushState({}, '', $1);",
                                    blocked_oopif_url.spec())));
  oopif_nav_observer.Wait();

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !oopif_agent_host->IsAttached(); }));
  EXPECT_TRUE(oopif_client.closed());
  EXPECT_FALSE(oopif_client.Attach(oopif_agent_host));
  EXPECT_TRUE(DevToolsWindow::FindDevToolsWindow(tab_agent_host.get()));
}

class DevToolsPolicyBFCacheTest : public DevToolsPolicyTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        content::GetDefaultEnabledBackForwardCacheFeaturesForTesting(),
        content::GetDefaultDisabledBackForwardCacheFeaturesForTesting());
    DevToolsPolicyTest::SetUpCommandLine(command_line);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(DevToolsPolicyBFCacheTest,
                       AllowlistedUrlStaysAllowedAfterBFCache) {
  GURL main_url(
      embedded_test_server()->GetURL("a.com", "/devtools/empty.html"));
  GURL other_url(embedded_test_server()->GetURL("b.com", "/title1.html"));

  // Allowlist allowed URL.
  base::ListValue allowlist;
  allowlist.Append(main_url.spec());

  policy::PolicyMap policies;
  policies.Set(policy::key::kDeveloperToolsAvailabilityAllowlist,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(std::move(allowlist)),
               nullptr);
  provider_.UpdateChromePolicy(policies);
  base::RunLoop().RunUntilIdle();

  WebContents* web_contents = chrome_test_utils::GetActiveWebContents(this);
  // Navigate to the main page.
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(web_contents, main_url));
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();

  // Check that devtools are allowed and open them.
  EXPECT_TRUE(DevToolsWindow::AllowDevToolsFor(
      chrome_test_utils::GetProfile(this), web_contents));
  OpenDevToolsWindow(web_contents, false);
  auto agent_host = GetOrCreateDevToolsHostForWebContents(web_contents);
  EXPECT_TRUE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));

  // Navigate to other URL (not allowlisted).
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(web_contents, other_url));
  EXPECT_EQ(main_frame->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kInBackForwardCache);
  // DevTools window should be closed now because the new page is not
  // allowlisted.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !DevToolsWindow::FindDevToolsWindow(agent_host.get()); }));

  // Go back to the allowlisted URL.
  web_contents->GetController().GoBack();
  EXPECT_TRUE(content::WaitForLoadStop(web_contents));
  EXPECT_EQ(web_contents->GetPrimaryMainFrame(), main_frame);

  // Check that devtools are allowed again for the allowlisted URL and open
  // them.
  EXPECT_TRUE(DevToolsWindow::AllowDevToolsFor(
      chrome_test_utils::GetProfile(this), web_contents));
  OpenDevToolsWindow(web_contents, false);
  EXPECT_TRUE(DevToolsWindow::FindDevToolsWindow(agent_host.get()));
}

// This test relies on DeveloperToolsAvailability policies which are
// not supported on Android.
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)
class DevToolsPolicyExtensionTest : public extensions::ExtensionApiTest {
 protected:
  DevToolsPolicyExtensionTest() {
    provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(&provider_);
  }
  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    extensions::ExtensionApiTest::SetUpOnMainThread();
  }
  testing::NiceMock<policy::MockConfigurationPolicyProvider> provider_;
};

IN_PROC_BROWSER_TEST_F(DevToolsPolicyExtensionTest,
                       CannotAttachToBlocklistedIframe) {
  ASSERT_TRUE(StartEmbeddedTestServer());
  GURL main_url =
      embedded_test_server()->GetURL("/devtools/page_with_two_iframes.html");
  GURL iframe_url =
      embedded_test_server()->GetURL("a.com", "/devtools/iframe.html");
  GURL allowed_iframe_url =
      embedded_test_server()->GetURL("b.com", "/devtools/empty.html");

  base::ListValue allowlist;
  allowlist.Append(main_url.spec());
  allowlist.Append(allowed_iframe_url.spec());

  policy::PolicyMap policies;
  policies.Set(policy::key::kDeveloperToolsAvailability,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(2), nullptr);
  policies.Set(policy::key::kDeveloperToolsAvailabilityAllowlist,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(std::move(allowlist)),
               nullptr);
  provider_.UpdateChromePolicy(policies);
  base::RunLoop().RunUntilIdle();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_url));
  ASSERT_TRUE(content::ExecJs(
      browser()->tab_strip_model()->GetActiveWebContents(),
      content::JsReplace(
          "let f1 = document.createElement('iframe'); f1.src = $1; "
          "document.body.appendChild(f1);"
          "let f2 = document.createElement('iframe'); f2.src = $2; "
          "document.body.appendChild(f2);",
          iframe_url, allowed_iframe_url)));

  extensions::TestExtensionDir dir;
  dir.WriteManifest(R"({
    "name": "Debugger Test",
    "version": "1.0",
    "manifest_version": 3,
    "permissions": ["debugger", "tabs"],
    "host_permissions": ["http://*/*"],
    "background": {
      "service_worker": "background.js"
    }
  })");

  std::string background_js = base::StringPrintf(R"(
    chrome.test.runTests([
      async function testAttach() {
        let tabs = await chrome.tabs.query({url: "%s"});
        let tab = tabs[0];

        let gotIframe = false;
        let gotAllowedIframe = new Promise(resolve => {
          chrome.debugger.onEvent.addListener((source, method, params) => {
            if (method === "Target.attachedToTarget") {
              if (params.targetInfo.url.endsWith("/iframe.html")) {
                gotIframe = true;
              } else if (params.targetInfo.url.endsWith("/empty.html")) {
                resolve();
              }
            }
          });
        });

        await chrome.debugger.attach({tabId: tab.id}, "1.3");

        await chrome.debugger.sendCommand(
            {tabId: tab.id}, "Target.setAutoAttach",
            {autoAttach: true, waitForDebuggerOnStart: false});
        await gotAllowedIframe;

        chrome.test.assertFalse(
            gotIframe,
            "Should not auto-attach or directly attach to blocked iframe");
        chrome.test.succeed();
      }
    ]);
  )",
                                                 main_url.spec().c_str());

  dir.WriteFile(FILE_PATH_LITERAL("background.js"), background_js);

  ASSERT_TRUE(RunExtensionTest(dir.UnpackedPath(), {}, {}));
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE) && !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
class DevToolsExtensionHostsPolicyTest : public DevToolsExtensionTest {
 protected:
  DevToolsExtensionHostsPolicyTest() {
    provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(&provider_);
  }
  void SetUpInProcessBrowserTestFixture() override {
    DevToolsExtensionTest::SetUpInProcessBrowserTestFixture();

    base::DictValue settings;
    settings.Set("*",
                 base::DictValue()
                     .Set(extensions::schema_constants::kPolicyBlockedHosts,
                          base::ListValue().Append("*://*.example.com"))
                     .Set(extensions::schema_constants::kPolicyAllowedHosts,
                          base::ListValue().Append("*://public.example.com")));

    policy::PolicyMap policies;
    policies.Set(policy::key::kExtensionSettings,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD, base::Value(std::move(settings)),
                 nullptr);
    provider_.UpdateChromePolicy(policies);
  }

  testing::NiceMock<policy::MockConfigurationPolicyProvider> provider_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(DevToolsExtensionHostsPolicyTest,
                       CantInspectBlockedHost) {
  GURL url(embedded_test_server()->GetURL("example.com", kArbitraryPage));
  LoadExtension("can_inspect_url");
  RunTest("waitForTestResultsAsMessage",
          base::StrCat({kArbitraryPage, "#", url.spec()}));
}

// Too slow on MSAN builds
#if BUILDFLAG(IS_LINUX) && defined(MEMORY_SANITIZER)
#define MAYBE_CantInspectBlockedSubdomainHost \
  DISABLED_CantInspectBlockedSubdomainHost
#else
#define MAYBE_CantInspectBlockedSubdomainHost CantInspectBlockedSubdomainHost
#endif
IN_PROC_BROWSER_TEST_F(DevToolsExtensionHostsPolicyTest,
                       MAYBE_CantInspectBlockedSubdomainHost) {
  GURL url(embedded_test_server()->GetURL("foo.example.com", kArbitraryPage));
  LoadExtension("can_inspect_url");
  RunTest("waitForTestResultsAsMessage",
          base::StrCat({kArbitraryPage, "#", url.spec()}));
}

// TODO(crbug.com/333791064): Flaky on multiple Mac & Linux builders.
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#define MAYBE_CanInspectAllowedHttpHost DISABLED_CanInspectAllowedHttpHost
#else
#define MAYBE_CanInspectAllowedHttpHost CanInspectAllowedHttpHost
#endif
IN_PROC_BROWSER_TEST_F(DevToolsExtensionHostsPolicyTest,
                       MAYBE_CanInspectAllowedHttpHost) {
  GURL url(
      embedded_test_server()->GetURL("public.example.com", kArbitraryPage));
  extensions::TestExtensionDir dir;

  dir.WriteManifest(
      BuildExtensionManifest("Runtime Hosts Policy", "devtools.html"));
  dir.WriteFile(
      FILE_PATH_LITERAL("devtools.html"),
      "<html><head><script src='devtools.js'></script></head></html>");
  dir.WriteFile(FILE_PATH_LITERAL("devtools.js"),
                R"(
        chrome.devtools.network.getHAR((result) => {
          setInterval(() => {
            top.postMessage(
              {testOutput: ('entries' in result) ? 'PASS' : 'FAIL'},
              '*'
            );
          }, 10);
        });)");

  const Extension* extension = LoadExtensionFromPath(dir.UnpackedPath());
  ASSERT_TRUE(extension);
  RunTest("waitForTestResultsAsMessage", url.spec());
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

// Times out. See https://crbug.com/41375011.
IN_PROC_BROWSER_TEST_F(SitePerProcessDevToolsTest,
                       DISABLED_InputDispatchEventsToOOPIF) {
  GURL url(
      embedded_test_server()->GetURL("a.com", "/devtools/oopif-input.html"));
  GURL iframe_url(embedded_test_server()->GetURL(
      "b.com", "/devtools/oopif-input-frame.html"));

  WebContents* tab = GetInspectedTab();

  content::TestNavigationManager navigation_manager(tab, url);
  content::TestNavigationManager navigation_manager_iframe(tab, iframe_url);

  tab->GetController().LoadURL(url, content::Referrer(),
                               ui::PAGE_TRANSITION_LINK, std::string());

  ASSERT_TRUE(navigation_manager.WaitForNavigationFinished());
  ASSERT_TRUE(navigation_manager_iframe.WaitForNavigationFinished());
  EXPECT_TRUE(content::WaitForLoadStop(tab));

  for (auto* frame : CollectAllRenderFrameHosts(GetInspectedTab())) {
    content::WaitForHitTestData(frame);
  }
  DevToolsWindow* window =
      DevToolsWindowTesting::OpenDevToolsWindowSync(GetInspectedTab(), false);
  RunTestFunction(window, "testInputDispatchEventsToOOPIF");
  DevToolsWindowTesting::CloseDevToolsWindowSync(window);
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
// See https://crbug.com/40630787
IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest,
                       DISABLED_ExtensionWebSocketUserAgentOverride) {
  net::test_server::EmbeddedTestServer websocket_server(
      net::test_server::EmbeddedTestServer::Type::TYPE_HTTP);
  net::test_server::InstallDefaultWebSocketHandlers(&websocket_server);
  ASSERT_TRUE(websocket_server.Start());
  uint16_t websocket_port = websocket_server.port();

  LoadExtension("web_request");
  OpenDevToolsWindow(kEmptyTestPage, /* is_docked */ false);
  DispatchOnTestSuite(window_, "testExtensionWebSocketUserAgentOverride",
                      base::NumberToString(websocket_port).c_str());
  CloseDevToolsWindow();
}

IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest, SourceMapsFromExtension) {
  const Extension* extension =
      LoadExtensionForTest("Non-DevTools Extension", "" /* devtools_page */,
                           "" /* panel_iframe_src */);
  ASSERT_TRUE(extension);
  OpenDevToolsWindow(kEmptyTestPage, /* is_docked */ false);
  DispatchOnTestSuite(window_, "testSourceMapsFromExtension",
                      extension->id().c_str());
  CloseDevToolsWindow();
}

IN_PROC_BROWSER_TEST_F(DevToolsTest, SourceMapsFromDevtools) {
  OpenDevToolsWindow(kEmptyTestPage, /* is_docked */ false);
  DispatchOnTestSuite(window_, "testSourceMapsFromDevtools");
  CloseDevToolsWindow();
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

IN_PROC_BROWSER_TEST_F(DevToolsTest,
                       DoesNotCrashOnSourceMapsFromUnknownScheme) {
  OpenDevToolsWindow(kEmptyTestPage, /* is_docked */ false);
  DispatchOnTestSuite(window_, "testDoesNotCrashOnSourceMapsFromUnknownScheme");
  CloseDevToolsWindow();
}

// Tests that localStorage is isolated between remote DevTools and bundled DevTools.
IN_PROC_BROWSER_TEST_F(DevToolsTest, RemoteFrontendLocalStorageIsolation) {
  // Use a blank page under the remote DevTools host to avoid external network fetch.
  GURL remote_blank_url(base::StringPrintf("%s://%s/%s",
                                          content::kChromeDevToolsScheme,
                                          chrome::kChromeUIDevToolsRemoteHost,
                                          chrome::kChromeUIDevToolsBlankPath));

  std::unique_ptr<content::WebContents> remote_wc =
      content::WebContents::Create(content::WebContents::CreateParams(GetProfile()));
  ASSERT_TRUE(content::NavigateToURL(remote_wc.get(), remote_blank_url));

  // In that WebContents, execute JS: localStorage.setItem('canary_key', 'canary_val');
  EXPECT_TRUE(content::ExecJs(
      remote_wc.get(), "localStorage.setItem('canary_key', 'canary_val');"));
  EXPECT_EQ("canary_val",
            content::EvalJs(remote_wc.get(), "localStorage.getItem('canary_key')"));

  // Open a standard bundled DevTools window.
  OpenDevToolsWindow(kEmptyTestPage, /* is_docked */ false);
  ASSERT_TRUE(main_web_contents());

  // Execute JS in the bundled WebContents: return localStorage.getItem('canary_key');
  // Assert that the return value is null.
  EXPECT_EQ(true, content::EvalJs(main_web_contents(),
                                  "localStorage.getItem('canary_key') === null"));
  EXPECT_EQ(
      base::Value(),
      content::EvalJs(main_web_contents(), "localStorage.getItem('canary_key')"));

  CloseDevToolsWindow();
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
// TODO(crbug.com/40937316): Test is flaky on Linux.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_ExtensionWebSocketOfflineNetworkConditions \
  DISABLED_ExtensionWebSocketOfflineNetworkConditions
#else
#define MAYBE_ExtensionWebSocketOfflineNetworkConditions \
  ExtensionWebSocketOfflineNetworkConditions
#endif
IN_PROC_BROWSER_TEST_F(DevToolsExtensionTest,
                       MAYBE_ExtensionWebSocketOfflineNetworkConditions) {
  net::test_server::EmbeddedTestServer websocket_server(
      net::test_server::EmbeddedTestServer::Type::TYPE_HTTP);
  net::test_server::InstallDefaultWebSocketHandlers(&websocket_server);
  ASSERT_TRUE(websocket_server.Start());
  uint16_t websocket_port = websocket_server.port();

  LoadExtension("web_request");
  OpenDevToolsWindow(kEmptyTestPage, /* is_docked */ false);
  DispatchOnTestSuite(window_, "testExtensionWebSocketOfflineNetworkConditions",
                      base::NumberToString(websocket_port).c_str());
  CloseDevToolsWindow();
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

namespace {

class DevToolsLocalizationTest : public DevToolsTest {
 public:
  bool NavigatorLanguageMatches(const std::string& expected_locale) {
    return content::EvalJs(main_web_contents(),
                           "window.navigator.language === "
                           "'" +
                               expected_locale + "'")
        .ExtractBool();
  }
};

}  // namespace

IN_PROC_BROWSER_TEST_F(DevToolsLocalizationTest,
                       NavigatorLanguageMatchesApplicationLocaleDocked) {
  g_browser_process->SetApplicationLocale("es");

  OpenDevToolsWindow("about:blank", /* is_docked */ true);
  EXPECT_TRUE(NavigatorLanguageMatches("es"));
  CloseDevToolsWindow();
}

IN_PROC_BROWSER_TEST_F(DevToolsLocalizationTest,
                       NavigatorLanguageMatchesApplicationLocaleUndocked) {
  g_browser_process->SetApplicationLocale("es");

  OpenDevToolsWindow("about:blank", /* is_docked */ false);
  EXPECT_TRUE(NavigatorLanguageMatches("es"));
  CloseDevToolsWindow();
}

IN_PROC_BROWSER_TEST_F(DevToolsLocalizationTest,
                       AcceptedLanguageChangesWhileDevToolsIsOpen) {
  g_browser_process->SetApplicationLocale("es");

  OpenDevToolsWindow("about:blank", true);
  EXPECT_TRUE(NavigatorLanguageMatches("es"));

  PrefService* prefs = chrome_test_utils::GetProfile(this)->GetPrefs();
  prefs->SetString(language::prefs::kAcceptLanguages, "de-DE");

  EXPECT_TRUE(NavigatorLanguageMatches("es"));

  CloseDevToolsWindow();
}

namespace {

class DevToolsFetchTest : public DevToolsTest {
 protected:
  content::EvalJsResult Fetch(
      const content::ToRenderFrameHost& execution_target,
      const std::string& url) {
    return content::EvalJs(execution_target, content::JsReplace(R"(
      (async function() {
        const response = await fetch($1);
        return response.status;
      })();
    )",
                                                                url));
  }

  content::EvalJsResult FetchFromDevToolsWindow(const std::string& url) {
    WebContents* wc = DevToolsWindowTesting::Get(window_)->main_web_contents();
    return Fetch(wc, url);
  }

  void ExpectThemeColorsCssAccess(WebContents* wc) {
    // Theme colors should be accessible by devtools.
    EXPECT_EQ(true, content::EvalJs(wc, R"(
      new Promise((resolve) => {
        const link = document.createElement('link');
        link.rel = 'stylesheet';
        link.href = 'devtools://theme/colors.css?sets=ui,chrome';
        link.onload = () => resolve(true);
        link.onerror = () => resolve(false);
        document.body.appendChild(link);
      });
    )"));

    // By contrast, other resources should not be.
    EXPECT_EQ(false, content::EvalJs(wc, R"(
      new Promise((resolve) => {
        const link = document.createElement('link');
        link.rel = 'stylesheet';
        link.href = 'devtools://theme/IDR_SETTINGS_FAVICON';
        link.onload = () => resolve(true);
        link.onerror = () => resolve(false);
        document.body.appendChild(link);
      });
    )"));
  }
};

}  // namespace

IN_PROC_BROWSER_TEST_F(DevToolsFetchTest,
                       DevToolsFetchFromDevToolsSchemeUndocked) {
  OpenDevToolsWindow("about:blank", false);

  EXPECT_EQ(200, FetchFromDevToolsWindow(
                     "devtools://devtools/bundled/devtools_compatibility.js"));

  CloseDevToolsWindow();
}

IN_PROC_BROWSER_TEST_F(DevToolsFetchTest,
                       DevToolsFetchFromDevToolsSchemeDocked) {
  OpenDevToolsWindow("about:blank", true);

  EXPECT_EQ(200, FetchFromDevToolsWindow(
                     "devtools://devtools/bundled/devtools_compatibility.js"));

  CloseDevToolsWindow();
}

IN_PROC_BROWSER_TEST_F(DevToolsFetchTest, DevToolsFetchFromHttpDisallowed) {
  OpenDevToolsWindow("about:blank", true);

  const auto result = FetchFromDevToolsWindow("http://www.google.com");
  EXPECT_THAT(result,
              content::EvalJsResult::ErrorIs(::testing::StartsWith(
                  "a JavaScript error: \"TypeError: Failed to fetch\n")));

  CloseDevToolsWindow();
}

IN_PROC_BROWSER_TEST_F(DevToolsFetchTest, FetchFromDevToolsSchemeIsProhibited) {
  ASSERT_TRUE(content::NavigateToURL(GetInspectedTab(), GURL("about:blank")));

  const auto result =
      Fetch(GetInspectedTab(),
            "devtools://devtools/bundled/devtools_compatibility.js");
  EXPECT_THAT(result,
              content::EvalJsResult::ErrorIs(::testing::StartsWith(
                  "a JavaScript error: \"TypeError: Failed to fetch\n")));
}

// Tests that devtools is not allowed to fetch a host that's registered with a
// different scheme. Regression test for https://crbug.com/518138781.
IN_PROC_BROWSER_TEST_F(DevToolsFetchTest,
                       DevToolsFetchDifferentHostDisallowed) {
  OpenDevToolsWindow("about:blank", true);

  const auto prefs_result =
      FetchFromDevToolsWindow("devtools://prefs-internals/");
  EXPECT_THAT(prefs_result,
              content::EvalJsResult::ErrorIs(::testing::StartsWith(
                  "a JavaScript error: \"TypeError: Failed to fetch\n")));

  const auto extensions_result =
      FetchFromDevToolsWindow("devtools://extensions-internals/");
  EXPECT_THAT(extensions_result,
              content::EvalJsResult::ErrorIs(::testing::StartsWith(
                  "a JavaScript error: \"TypeError: Failed to fetch\n")));

  CloseDevToolsWindow();
}

// Tests that devtools *is* allowed to fetch theme colors.
IN_PROC_BROWSER_TEST_F(DevToolsFetchTest, DevToolsThemeColorsCssAllowed) {
  OpenDevToolsWindow("about:blank", true);
  ExpectThemeColorsCssAccess(
      DevToolsWindowTesting::Get(window_)->main_web_contents());
  CloseDevToolsWindow();
}

// Tests that devtools can fetch theme colors on a fresh primary OTR profile.
IN_PROC_BROWSER_TEST_F(DevToolsFetchTest,
                       DevToolsThemeColorsCssAllowedOffTheRecord) {
  Profile* otr_profile =
      chrome_test_utils::GetProfile(this)->GetPrimaryOTRProfile(
          /*create_if_needed=*/true);
  std::unique_ptr<content::WebContents> otr_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(otr_profile));
  ASSERT_TRUE(content::NavigateToURL(otr_contents.get(), GURL("about:blank")));

  DevToolsWindow::OpenDevToolsWindow(otr_contents.get(),
                                     DevToolsOpenedByAction::kUnknown);
  DevToolsWindow* window =
      DevToolsWindow::GetInstanceForInspectedWebContents(otr_contents.get());
  ASSERT_TRUE(window);
  WebContents* frontend =
      DevToolsWindowTesting::Get(window)->main_web_contents();
  EXPECT_EQ(otr_profile, frontend->GetBrowserContext());
  ASSERT_TRUE(content::WaitForLoadStop(frontend));
  ExpectThemeColorsCssAccess(frontend);
  DevToolsWindowTesting::CloseDevToolsWindowSync(window);
}

namespace {

// Observes resource loads on a WebContents and tracks any requests that fail
// with a network error.
class FailedResourceLoadObserver : public content::WebContentsObserver {
 public:
  explicit FailedResourceLoadObserver(content::WebContents* web_contents)
      : content::WebContentsObserver(web_contents) {}

  void ResourceLoadComplete(
      content::RenderFrameHost* render_frame_host,
      const content::GlobalRequestID& request_id,
      const GURL& original_url,
      const blink::mojom::ResourceLoadInfo& resource_load_info) override {
    if (resource_load_info.net_error != net::OK) {
      failed_urls_.push_back(original_url);
    }
  }

  const std::vector<GURL>& failed_urls() const { return failed_urls_; }

 private:
  std::vector<GURL> failed_urls_;
};

}  // namespace

// Tests that there are no failed resources for a newly-opened devtools window.
// This test helps catch any cases where we might have tweaked a security
// setting that would result in devtools failing to have access to all the
// resources it needed.
IN_PROC_BROWSER_TEST_F(DevToolsTest, NoFailedResourceLoadsOnStartup) {
  std::unique_ptr<FailedResourceLoadObserver> load_observer;
  DevToolsWindowCreationObserver observer(
      base::BindLambdaForTesting([&](DevToolsWindow* window) {
        load_observer = std::make_unique<FailedResourceLoadObserver>(
            DevToolsWindowTesting::Get(window)->main_web_contents());
      }));

  OpenDevToolsWindow("about:blank", /*is_docked=*/true);

  ASSERT_TRUE(load_observer);
  EXPECT_THAT(load_observer->failed_urls(), ::testing::IsEmpty());

  CloseDevToolsWindow();
}

IN_PROC_BROWSER_TEST_F(DevToolsTest, HostBindingsSyncIntegration) {
  // Smoke test to make sure that `registerPreference` works from JavaScript.
  OpenDevToolsWindow("about:blank", true);
  LoadLegacyFilesInFrontend(window_);

  WebContents* wc = DevToolsWindowTesting::Get(window_)->main_web_contents();
  ASSERT_TRUE(content::ExecJs(
      wc, content::JsReplace(
              R"(
    Host.InspectorFrontendHost.setPreference($1, 'false');  // Disable sync.
    Host.InspectorFrontendHost.registerPreference(
        'synced_setting', {synced: true});
    Host.InspectorFrontendHost.registerPreference(
        'unsynced_setting', {synced: false});
    Host.InspectorFrontendHost.setPreference('synced_setting', 'synced value');
    Host.InspectorFrontendHost.setPreference(
        'unsynced_setting', 'unsynced value');
  )",
              DevToolsSettings::kSyncDevToolsPreferencesFrontendName)));

  const base::DictValue& synced_settings =
      chrome_test_utils::GetProfile(this)->GetPrefs()->GetDict(
          prefs::kDevToolsSyncedPreferencesSyncDisabled);
  const base::DictValue& unsynced_settings =
      chrome_test_utils::GetProfile(this)->GetPrefs()->GetDict(
          prefs::kDevToolsPreferences);
  EXPECT_EQ(*synced_settings.FindString("synced_setting"), "synced value");
  EXPECT_EQ(*unsynced_settings.FindString("unsynced_setting"),
            "unsynced value");
}

IN_PROC_BROWSER_TEST_F(DevToolsTest, NoJavascriptUrlOnDevtools) {
  // As per crbug.com/40053059 one could use javascript: url as a homepage URL
  // and then trigger homepage navigation (e.g. via keyboard shortcut) to
  // execute in the context of the privileged devtools frontend.
  OpenDevToolsWindow("about:blank", true);

  WebContents* wc = DevToolsWindowTesting::Get(window_)->main_web_contents();
  wc->GetController().LoadURL(GURL("javascript:window.xss=true"),
                              content::Referrer(), ui::PAGE_TRANSITION_TYPED,
                              std::string());
  EXPECT_EQ(false, content::EvalJs(wc, "!!window.xss"));
}

// According to DevToolsTest.AutoAttachToWindowOpen, using
// `waitForDebuggerPaused()` is flaky on Linux.
// TODO(crbug.com/40770357): Enable the test on Linux.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_PauseWhenSameOriginDebuggerAlreadyPaused \
  DISABLED_PauseWhenSameOriginDebuggerAlreadyPaused
#else
#define MAYBE_PauseWhenSameOriginDebuggerAlreadyPaused \
  PauseWhenSameOriginDebuggerAlreadyPaused
#endif
IN_PROC_BROWSER_TEST_F(DevToolsTest,
                       MAYBE_PauseWhenSameOriginDebuggerAlreadyPaused) {
  base::HistogramTester histograms;

  const GURL pause_url = embedded_test_server()->GetURL(
      "a.test", "/devtools/pause_when_loading_devtools.html");

  ASSERT_TRUE(NavigateToURL(GetInspectedTab(), pause_url));
  DevToolsWindow* window =
      DevToolsWindowTesting::OpenDevToolsWindowSync(GetInspectedTab(), true);
  DispatchOnTestSuite(window, "waitForDebuggerPaused");

  tabs::TabInterface* another_tab =
      TabListInterface::From(browser_window_interface())->OpenTab(pause_url, 1);
  ASSERT_TRUE(another_tab);
  ASSERT_TRUE(content::WaitForLoadStop(another_tab->GetContents()));
  DevToolsWindow* another_window =
      DevToolsWindowTesting::OpenDevToolsWindowSync(another_tab->GetContents(),
                                                    true);
  DispatchOnTestSuite(another_window, "waitForDebuggerPaused");

  histograms.ExpectBucketCount(
      "DevTools.IsSameOriginDebuggerPausedInAnotherRenderer", true, 1);

  DevToolsWindowTesting::CloseDevToolsWindowSync(another_window);
  DevToolsWindowTesting::CloseDevToolsWindowSync(window);
}

class DevToolsSyncTest : public SyncTest {
 public:
  DevToolsSyncTest() : SyncTest(SyncTest::SINGLE_CLIENT) {}
};

IN_PROC_BROWSER_TEST_F(DevToolsSyncTest, GetSyncInformation) {
  // Smoke test to make sure that `getSyncInformation` works from JavaScript.
  ASSERT_TRUE(SetupSync());
  WebContents* tab = chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(tab, GURL("about:blank")));

  DevToolsWindow* window =
      DevToolsWindowTesting::OpenDevToolsWindowSync(tab, GetProfile(0), true);
  LoadLegacyFilesInFrontend(window);

  WebContents* wc = DevToolsWindowTesting::Get(window)->main_web_contents();
  const auto result = content::EvalJs(wc, content::JsReplace(R"(
      (async function() {
        return new Promise(resolve => {
          Host.InspectorFrontendHost.getSyncInformation(resolve);
        });
      })();
    )"))
                          .TakeValue()
                          .TakeDict();
  EXPECT_TRUE(*result.FindBool("isSyncActive"));
  EXPECT_TRUE(*result.FindBool("arePreferencesSynced"));
  EXPECT_EQ(*result.FindString("accountEmail"), "user1@gmail.com");

  DevToolsWindowTesting::CloseDevToolsWindowSync(window);
}

// Regression test for https://crbug.com/40804720.
// TODO(crbug.com/40809266): Fix flakyness. Test is disabled for now.
IN_PROC_BROWSER_TEST_F(DevToolsTest, DISABLED_NoCrashFor1270184) {
  OpenDevToolsWindow("/devtools/regress-crbug-1270184.html", true);
}

class DevToolsProcessPerSiteUpToMainFrameThresholdTest : public DevToolsTest {
 public:
  DevToolsProcessPerSiteUpToMainFrameThresholdTest() {
    scoped_feature_list_.InitAndEnableFeature(
        features::kProcessPerSiteUpToMainFrameThreshold);
  }

  ~DevToolsProcessPerSiteUpToMainFrameThresholdTest() override = default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(DevToolsProcessPerSiteUpToMainFrameThresholdTest,
                       DevToolsWasAttachedBefore) {
  const GURL url = embedded_test_server()->GetURL("foo.test", "/hello.html");

  OpenDevToolsWindow(kDebuggerTestPage, false);

  tabs::TabInterface* tab1 =
      TabListInterface::From(browser_window_interface())->OpenTab(url, 1);
  ASSERT_TRUE(tab1);
  ASSERT_TRUE(content::WaitForLoadStop(tab1->GetContents()));

  tabs::TabInterface* tab2 =
      TabListInterface::From(browser_window_interface())->OpenTab(url, 2);
  ASSERT_TRUE(tab2);
  ASSERT_TRUE(content::WaitForLoadStop(tab2->GetContents()));

  ASSERT_NE(tab1->GetContents()->GetPrimaryMainFrame()->GetProcess(),
            tab2->GetContents()->GetPrimaryMainFrame()->GetProcess());
}

// TODO(crbug.com/40924806): The test is failing on multiple builders.
IN_PROC_BROWSER_TEST_F(DevToolsProcessPerSiteUpToMainFrameThresholdTest,
                       DISABLED_DontReuseProcess) {
  OpenDevToolsWindow(kDebuggerTestPage, false);
  DevToolsWindow* window =
      DevToolsWindowTesting::OpenDevToolsWindowSync(main_web_contents(), true);
  WebContents* webcontents =
      DevToolsWindowTesting::Get(window)->main_web_contents();

  DevToolsWindow* window2 =
      DevToolsWindowTesting::OpenDevToolsWindowSync(GetInspectedTab(), false);
  WebContents* webcontents2 =
      DevToolsWindowTesting::Get(window2)->main_web_contents();

  ASSERT_NE(webcontents->GetPrimaryMainFrame()->GetProcess(),
            webcontents2->GetPrimaryMainFrame()->GetProcess());
}

#if !BUILDFLAG(IS_ANDROID)
class DevToolsConfirmInfoBarTest : public DevToolsTest,
                                   public testing::WithParamInterface<bool> {
 protected:
  DevToolsConfirmInfoBarTest() {
    if (GetParam()) {
      scoped_feature_list_.InitAndEnableFeatureWithParameters(
          infobars::kCentralizedInfoBarFramework,
          {{"MigratedDevToolsConfirm", "true"}});
    } else {
      scoped_feature_list_.InitAndDisableFeature(
          infobars::kCentralizedInfoBarFramework);
    }
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         DevToolsConfirmInfoBarTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "MigratedInfobar"
                                             : "LegacyInfobar";
                         });

IN_PROC_BROWSER_TEST_P(DevToolsConfirmInfoBarTest, AllowRunsCallbackOnce) {
  DevToolsWindow* window =
      DevToolsWindowTesting::OpenDevToolsWindowSync(GetInspectedTab(), true);
  DevToolsUIBindings* bindings = DevToolsUIBindings::ForWebContents(
      DevToolsWindowTesting::Get(window)->main_web_contents());
  ASSERT_TRUE(bindings);

  std::vector<bool> decisions;
  bindings->ShowDevToolsInfoBarForTesting(
      u"DevTools requests access",
      base::BindLambdaForTesting(
          [&](bool allowed) { decisions.push_back(allowed); }));

  // Both paths show the confirmation on the inspected tab.
  auto* infobar_manager =
      infobars::ContentInfoBarManager::FromWebContents(GetInspectedTab());
  ASSERT_EQ(1u, infobar_manager->infobars().size());
  auto* delegate =
      infobar_manager->infobars()[0]->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(delegate);
  EXPECT_EQ(infobars::InfoBarDelegate::DEV_TOOLS_INFOBAR_DELEGATE,
            delegate->GetIdentifier());
  EXPECT_EQ(u"DevTools requests access", delegate->GetMessageText());

  // Allowing answers the caller exactly once with true.
  delegate->Accept();
  EXPECT_THAT(decisions, testing::ElementsAre(true));

  DevToolsWindowTesting::CloseDevToolsWindowSync(window);
  EXPECT_EQ(1u, decisions.size());
}

IN_PROC_BROWSER_TEST_P(DevToolsConfirmInfoBarTest, DenyRunsCallbackOnce) {
  DevToolsWindow* window =
      DevToolsWindowTesting::OpenDevToolsWindowSync(GetInspectedTab(), true);
  DevToolsUIBindings* bindings = DevToolsUIBindings::ForWebContents(
      DevToolsWindowTesting::Get(window)->main_web_contents());
  ASSERT_TRUE(bindings);

  std::vector<bool> decisions;
  bindings->ShowDevToolsInfoBarForTesting(
      u"DevTools requests access",
      base::BindLambdaForTesting(
          [&](bool allowed) { decisions.push_back(allowed); }));

  auto* infobar_manager =
      infobars::ContentInfoBarManager::FromWebContents(GetInspectedTab());
  ASSERT_EQ(1u, infobar_manager->infobars().size());
  auto* delegate =
      infobar_manager->infobars()[0]->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(delegate);

  // Canceling/denying answers the caller with false.
  delegate->Cancel();
  EXPECT_THAT(decisions, testing::ElementsAre(false));

  DevToolsWindowTesting::CloseDevToolsWindowSync(window);
  EXPECT_THAT(decisions, testing::ElementsAre(false));
}

IN_PROC_BROWSER_TEST_P(DevToolsConfirmInfoBarTest,
                       DismissalRunsCallbackOnceWithFalse) {
  DevToolsWindow* window =
      DevToolsWindowTesting::OpenDevToolsWindowSync(GetInspectedTab(), true);
  DevToolsUIBindings* bindings = DevToolsUIBindings::ForWebContents(
      DevToolsWindowTesting::Get(window)->main_web_contents());
  ASSERT_TRUE(bindings);

  std::vector<bool> decisions;
  bindings->ShowDevToolsInfoBarForTesting(
      u"DevTools requests access",
      base::BindLambdaForTesting(
          [&](bool allowed) { decisions.push_back(allowed); }));

  auto* infobar_manager =
      infobars::ContentInfoBarManager::FromWebContents(GetInspectedTab());
  ASSERT_EQ(1u, infobar_manager->infobars().size());
  auto* delegate =
      infobar_manager->infobars()[0]->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(delegate);

  // Dismissing the infobar (e.g. clicking 'X') resolves with false.
  delegate->InfoBarDismissed();
  EXPECT_THAT(decisions, testing::ElementsAre(false));

  DevToolsWindowTesting::CloseDevToolsWindowSync(window);
  EXPECT_THAT(decisions, testing::ElementsAre(false));
}

IN_PROC_BROWSER_TEST_P(DevToolsConfirmInfoBarTest, ConcurrentRequestHandling) {
  DevToolsWindow* window =
      DevToolsWindowTesting::OpenDevToolsWindowSync(GetInspectedTab(), true);
  DevToolsUIBindings* bindings = DevToolsUIBindings::ForWebContents(
      DevToolsWindowTesting::Get(window)->main_web_contents());
  ASSERT_TRUE(bindings);

  std::vector<bool> decisions1;
  bindings->ShowDevToolsInfoBarForTesting(
      u"First request", base::BindLambdaForTesting([&](bool allowed) {
        decisions1.push_back(allowed);
      }));

  auto* infobar_manager =
      infobars::ContentInfoBarManager::FromWebContents(GetInspectedTab());
  ASSERT_EQ(1u, infobar_manager->infobars().size());

  std::vector<bool> decisions2;
  bindings->ShowDevToolsInfoBarForTesting(
      u"Second request", base::BindLambdaForTesting([&](bool allowed) {
        decisions2.push_back(allowed);
      }));

  if (GetParam()) {
    // Under the centralized infobar framework, a second concurrent request
    // is synchronously denied instead of stacking another infobar.
    EXPECT_THAT(decisions2, testing::ElementsAre(false));
    EXPECT_EQ(1u, infobar_manager->infobars().size());
  }

  // Resolving the first infobar should not trigger callbacks multiple times.
  auto* delegate =
      infobar_manager->infobars()[0]->delegate()->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(delegate);
  delegate->Accept();

  EXPECT_THAT(decisions1, testing::ElementsAre(true));

  DevToolsWindowTesting::CloseDevToolsWindowSync(window);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Runs against the legacy and the centralized infobar; behavior must match.
class DevToolsProcessPerSiteTest
    : public DevToolsProcessPerSiteUpToMainFrameThresholdTest,
      public testing::WithParamInterface<bool> {
 public:
  DevToolsProcessPerSiteTest() {
    if (GetParam()) {
      scoped_feature_list_.InitWithFeaturesAndParameters(
          {{::features::kDevToolsSharedProcessInfobar, {}},
           {infobars::kCentralizedInfoBarFramework,
            {{"MigratedDevToolsSharedProcess", "true"}}}},
          {});
    } else {
      scoped_feature_list_.InitWithFeatures(
          {::features::kDevToolsSharedProcessInfobar},
          {infobars::kCentralizedInfoBarFramework});
    }
  }

  ~DevToolsProcessPerSiteTest() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    DevToolsProcessPerSiteUpToMainFrameThresholdTest::SetUpCommandLine(
        command_line);
    command_line->AppendSwitch(switches::kProcessPerSite);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         DevToolsProcessPerSiteTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "MigratedInfobar"
                                             : "LegacyInfobar";
                         });

#if !BUILDFLAG(IS_ANDROID)
// TODO(https://crbug.com/328693031): Flaky on Linux dbg.
#if BUILDFLAG(IS_LINUX) && !defined(NDEBUG)
#define MAYBE_DevToolsSharedProcessInfobar DISABLED_DevToolsSharedProcessInfobar
#else
#define MAYBE_DevToolsSharedProcessInfobar DevToolsSharedProcessInfobar
#endif
IN_PROC_BROWSER_TEST_P(DevToolsProcessPerSiteTest,
                       MAYBE_DevToolsSharedProcessInfobar) {
  const GURL url = embedded_test_server()->GetURL("foo.test", "/hello.html");

  BrowserWindowInterface* browser1 = CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser1, url));

  BrowserWindowInterface* browser2 = CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser2, url));

  ASSERT_EQ(browser1->GetTabStripModel()
                ->GetActiveWebContents()
                ->GetPrimaryMainFrame()
                ->GetProcess(),
            browser2->GetTabStripModel()
                ->GetActiveWebContents()
                ->GetPrimaryMainFrame()
                ->GetProcess());

  auto* window = DevToolsWindowTesting::OpenDevToolsWindowSync(
      browser1->GetTabStripModel()->GetActiveWebContents(), true);
  auto* infobar_manager = infobars::ContentInfoBarManager::FromWebContents(
      browser1->GetTabStripModel()->GetActiveWebContents());
  ASSERT_EQ(infobar_manager->infobars().size(), 1u);
  ASSERT_EQ(infobar_manager->infobars()[0]->GetIdentifier(),
            infobars::InfoBarDelegate::DEV_TOOLS_SHARED_PROCESS_DELEGATE);
  DevToolsWindowTesting::CloseDevToolsWindowSync(window);
  ASSERT_EQ(infobar_manager->infobars().size(), 0u);

  // Now try in the undocked case.
  window = DevToolsWindowTesting::OpenDevToolsWindowSync(
      browser1->tab_strip_model()->GetActiveWebContents(), false);

  // The infobar should appear in the undocked window.
  ASSERT_EQ(infobar_manager->infobars().size(), 0u);

  // Retrieve the infobar manager from the devtools window, this is different
  // than `infobar_maanger` when undocked.
  auto* undocked_infobar_manager =
      static_cast<DevToolsUIBindings::Delegate*>(window)->GetInfoBarManager();
  ASSERT_EQ(undocked_infobar_manager->infobars().size(), 1u);
  ASSERT_EQ(undocked_infobar_manager->infobars()[0]->GetIdentifier(),
            infobars::InfoBarDelegate::DEV_TOOLS_SHARED_PROCESS_DELEGATE);

  // Accepting the infobar in the undocked DevTools window must parent the
  // restart dialog to the inspected browser window, not the DevTools window.
  views::NamedWidgetShownWaiter dialog_waiter(
      views::test::AnyWidgetTestPasskey{}, "ProcessSharingAppRestart");
  auto* confirm_delegate = undocked_infobar_manager->infobars()[0]
                               ->delegate()
                               ->AsConfirmInfoBarDelegate();
  ASSERT_TRUE(confirm_delegate);
  confirm_delegate->Accept();
  views::Widget* dialog_widget = dialog_waiter.WaitIfNeededAndGet();
  ASSERT_TRUE(dialog_widget);
  EXPECT_EQ(dialog_widget->parent(), views::Widget::GetWidgetForNativeWindow(
                                         browser1->GetTabStripModel()
                                             ->GetActiveWebContents()
                                             ->GetTopLevelNativeWindow()));
  dialog_widget->CloseWithReason(
      views::Widget::ClosedReason::kCancelButtonClicked);
  DevToolsWindowTesting::CloseDevToolsWindowSync(window);
}

IN_PROC_BROWSER_TEST_P(DevToolsProcessPerSiteTest,
                       TablessInspectedWebContentsFallback) {
  const GURL url = embedded_test_server()->GetURL("foo.test", "/hello.html");

  BrowserWindowInterface* browser1 = CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser1, url));

  // Create a tabless WebContents (no tabs::TabInterface) that shares the
  // renderer process with `browser1`'s tab.
  std::unique_ptr<content::WebContents> tabless_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));
  infobars::ContentInfoBarManager::CreateForWebContents(tabless_contents.get());
  ASSERT_TRUE(content::NavigateToURL(tabless_contents.get(), url));
  ASSERT_EQ(tabs::TabInterface::MaybeGetFromContents(tabless_contents.get()),
            nullptr);
  ASSERT_EQ(browser1->GetTabStripModel()
                ->GetActiveWebContents()
                ->GetPrimaryMainFrame()
                ->GetProcess(),
            tabless_contents->GetPrimaryMainFrame()->GetProcess());

  // Trigger PrimaryPageChanged while DevToolsWindow is still in its initial
  // docked state on the tabless WebContents (before ScheduleShow switches it to
  // undocked), exercising the legacy fallback in MaybeShowSharedProcessInfobar
  // and subsequent cleanup in RemoveSharingInfoBar.
  DevToolsWindowCreationObserver creation_observer(
      base::BindLambdaForTesting([&](DevToolsWindow* devtools_window) {
        static_cast<content::WebContentsObserver*>(devtools_window)
            ->PrimaryPageChanged(tabless_contents->GetPrimaryPage());
      }));

  DevToolsWindow::OpenDevToolsWindow(tabless_contents.get(),
                                     DevToolsOpenedByAction::kUnknown);
  DevToolsWindow* window = creation_observer.devtools_window();
  ASSERT_TRUE(window);
  auto* tabless_infobar_manager =
      infobars::ContentInfoBarManager::FromWebContents(tabless_contents.get());
  ASSERT_EQ(tabless_infobar_manager->infobars().size(), 1u);
  EXPECT_EQ(tabless_infobar_manager->infobars()[0]->GetIdentifier(),
            infobars::InfoBarDelegate::DEV_TOOLS_SHARED_PROCESS_DELEGATE);

  DevToolsWindowTesting::CloseDevToolsWindowSync(window);
  EXPECT_EQ(tabless_infobar_manager->infobars().size(), 0u);
}
#endif  // !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_P(DevToolsProcessPerSiteTest, PausedDebuggerFocus) {
  const GURL url = embedded_test_server()->GetURL("foo.test", "/hello.html");

  auto* tab_list = TabListInterface::From(browser_window_interface());
  ASSERT_TRUE(NavigateToURL(GetInspectedTab(), url));
  tabs::TabInterface* tab1 = tab_list->OpenTab(url, 1);
  ASSERT_TRUE(tab1);
  // Wait for `tab1` to submit a compositor frame before opening DevTools and
  // pausing the shared renderer process so its InputRouter becomes active and
  // does not filter out the mouse click due to paint holding.
  content::RenderFrameSubmissionObserver frame_observer(tab1->GetContents());
  ASSERT_TRUE(content::WaitForLoadStop(tab1->GetContents()));
  if (!frame_observer.render_frame_count()) {
    frame_observer.WaitForAnyFrameSubmission();
  }
  ASSERT_EQ(2, tab_list->GetTabCount());
  ASSERT_EQ(GetWebContentsAt(0)->GetPrimaryMainFrame()->GetProcess(),
            GetWebContentsAt(1)->GetPrimaryMainFrame()->GetProcess());
  ASSERT_EQ(1, tab_list->GetActiveIndex());

  auto* devtools_window =
      DevToolsWindowTesting::OpenDevToolsWindowSync(GetWebContentsAt(0), true);
  tab_list->ActivateTab(tab1->GetHandle());
  ASSERT_EQ(1, tab_list->GetActiveIndex());

  ASSERT_TRUE(content::ExecJs(GetWebContentsAt(0),
                              "setTimeout(() => {debugger;}, 0);"));
  DispatchOnTestSuite(devtools_window, "waitForDebuggerPaused");
  base::test::TestFuture<tabs::TabInterface*> active_tab_future;
  base::CallbackListSubscription subscription =
      tab_list->GetTab(0)->RegisterDidActivate(
          active_tab_future.GetRepeatingCallback());
  content::SimulateMouseClick(GetActiveWebContents(), 0,
                              blink::WebMouseEvent::Button::kLeft);
  ASSERT_TRUE(active_tab_future.Wait());
  ASSERT_EQ(0, tab_list->GetActiveIndex());

  DevToolsWindowTesting::CloseDevToolsWindowSync(devtools_window);
}

#if !BUILDFLAG(IS_ANDROID)
class DevToolsConsoleInsightsTest : public DevToolsTest {
 public:
  DevToolsConsoleInsightsTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kDevToolsConsoleInsights},
        /*disabled_features=*/{});
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
  }

  void SetupAccountCapabilities(bool is_minor = false) {
    auto* identity_manager = IdentityManagerFactory::GetForProfile(
        browser_window_interface()->GetProfile());
    auto account_info = signin::MakePrimaryAccountAvailable(
        identity_manager, "test@example.com", signin::ConsentLevel::kSignin);
    AccountCapabilitiesTestMutator mutator(&account_info);
    mutator.set_can_use_devtools_generative_ai_features(!is_minor);
    signin::UpdateAccountInfoForAccount(identity_manager, account_info);
  }

  ~DevToolsConsoleInsightsTest() override = default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;

 protected:
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
};

IN_PROC_BROWSER_TEST_F(DevToolsConsoleInsightsTest, NotBeBlockedByFeatureFlag) {
  SetupAccountCapabilities();
  OpenDevToolsWindow(kDebuggerTestPage, false);
  LoadLegacyFilesInFrontend(window_);
  WebContents* wc = DevToolsWindowTesting::Get(window_)->main_web_contents();
  const auto result = content::EvalJs(wc, content::JsReplace(R"(
    (async function() {
      return new Promise(resolve => {
        Host.InspectorFrontendHost.getHostConfig(resolve);
      });
    })();
  )"))
                          .TakeValue()
                          .TakeDict();
  auto* configAidaAvailability = result.FindDict("aidaAvailability");
  auto* configConsoleInsights = result.FindDict("devToolsConsoleInsights");
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  EXPECT_TRUE(configAidaAvailability->FindBool("enabled").value());
#else
  EXPECT_FALSE(configAidaAvailability->FindBool("enabled").value());
#endif
  EXPECT_TRUE(configConsoleInsights->FindBool("enabled").value());
  CloseDevToolsWindow();
}

// TODO(https://crbug.com/379205654): Times out on Linux dbg.
#if BUILDFLAG(IS_LINUX) && !defined(NDEBUG)
#define MAYBE_EnterprisePolicyEnabledByDefault \
  DISABLED_EnterprisePolicyEnabledByDefault
#else
#define MAYBE_EnterprisePolicyEnabledByDefault EnterprisePolicyEnabledByDefault
#endif
IN_PROC_BROWSER_TEST_F(DevToolsConsoleInsightsTest,
                       MAYBE_EnterprisePolicyEnabledByDefault) {
  g_browser_process->variations_service()->OverrideStoredPermanentCountry("us");
  SetupAccountCapabilities();
  OpenDevToolsWindow(kDebuggerTestPage, false);
  LoadLegacyFilesInFrontend(window_);
  WebContents* wc = DevToolsWindowTesting::Get(window_)->main_web_contents();
  const auto result = content::EvalJs(wc, content::JsReplace(R"(
    (async function() {
      return new Promise(resolve => {
        Host.InspectorFrontendHost.getHostConfig(resolve);
      });
    })();
  )"))
                          .TakeValue()
                          .TakeDict();
  auto* configAidaAvailability = result.FindDict("aidaAvailability");
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  EXPECT_TRUE(configAidaAvailability->FindBool("enabled").value());
  EXPECT_FALSE(
      configAidaAvailability->FindBool("blockedByEnterprisePolicy").value());
  EXPECT_FALSE(configAidaAvailability->FindBool("blockedByAge").value());
  EXPECT_FALSE(configAidaAvailability->FindBool("blockedByGeo").value());
#else
  EXPECT_FALSE(configAidaAvailability->FindBool("enabled").value());
  EXPECT_TRUE(
      configAidaAvailability->FindBool("blockedByEnterprisePolicy").value());
  EXPECT_TRUE(configAidaAvailability->FindBool("blockedByAge").value());
  EXPECT_TRUE(configAidaAvailability->FindBool("blockedByGeo").value());
#endif

  CloseDevToolsWindow();
}

IN_PROC_BROWSER_TEST_F(DevToolsConsoleInsightsTest, IsBlockedByGeo) {
  g_browser_process->variations_service()->OverrideStoredPermanentCountry("cn");
  SetupAccountCapabilities();
  OpenDevToolsWindow(kDebuggerTestPage, false);
  LoadLegacyFilesInFrontend(window_);
  WebContents* wc = DevToolsWindowTesting::Get(window_)->main_web_contents();
  const auto result = content::EvalJs(wc, content::JsReplace(R"(
    (async function() {
      return new Promise(resolve => {
        Host.InspectorFrontendHost.getHostConfig(resolve);
      });
    })();
  )"))
                          .TakeValue()
                          .TakeDict();
  auto* configAidaAvailability = result.FindDict("aidaAvailability");
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  EXPECT_TRUE(configAidaAvailability->FindBool("enabled").value());
  EXPECT_FALSE(
      configAidaAvailability->FindBool("blockedByEnterprisePolicy").value());
  EXPECT_FALSE(configAidaAvailability->FindBool("blockedByAge").value());
#else
  EXPECT_FALSE(configAidaAvailability->FindBool("enabled").value());
  EXPECT_TRUE(
      configAidaAvailability->FindBool("blockedByEnterprisePolicy").value());
  EXPECT_TRUE(configAidaAvailability->FindBool("blockedByAge").value());
#endif
  EXPECT_TRUE(configAidaAvailability->FindBool("blockedByGeo").value());
  CloseDevToolsWindow();
}

IN_PROC_BROWSER_TEST_F(DevToolsConsoleInsightsTest, IsNotEnabledForMinors) {
  g_browser_process->variations_service()->OverrideStoredPermanentCountry("us");
  SetupAccountCapabilities(true);
  OpenDevToolsWindow(kDebuggerTestPage, false);
  LoadLegacyFilesInFrontend(window_);
  WebContents* wc = DevToolsWindowTesting::Get(window_)->main_web_contents();
  const auto result = content::EvalJs(wc, content::JsReplace(R"(
    (async function() {
      return new Promise(resolve => {
        Host.InspectorFrontendHost.getHostConfig(resolve);
      });
    })();
  )"))
                          .TakeValue()
                          .TakeDict();
  auto* configAidaAvailability = result.FindDict("aidaAvailability");
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  EXPECT_TRUE(configAidaAvailability->FindBool("enabled").value());
  EXPECT_FALSE(
      configAidaAvailability->FindBool("blockedByEnterprisePolicy").value());
  EXPECT_FALSE(configAidaAvailability->FindBool("blockedByGeo").value());
#else
  EXPECT_FALSE(configAidaAvailability->FindBool("enabled").value());
  EXPECT_TRUE(
      configAidaAvailability->FindBool("blockedByEnterprisePolicy").value());
  EXPECT_TRUE(configAidaAvailability->FindBool("blockedByGeo").value());
#endif
  EXPECT_TRUE(configAidaAvailability->FindBool("blockedByAge").value());

  CloseDevToolsWindow();
}

// TODO(crbug.com/381390373): Flaky on Linux.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_CanBeDisabledByEnterprisePolicy \
  DISABLED_CanBeDisabledByEnterprisePolicy
#else
#define MAYBE_CanBeDisabledByEnterprisePolicy CanBeDisabledByEnterprisePolicy
#endif
IN_PROC_BROWSER_TEST_F(DevToolsConsoleInsightsTest,
                       MAYBE_CanBeDisabledByEnterprisePolicy) {
  g_browser_process->variations_service()->OverrideStoredPermanentCountry("us");
  SetupAccountCapabilities();
  // Disable via enterprise policy.
  policy::PolicyMap policies;
  policies.Set(policy::key::kDevToolsGenAiSettings,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(/* disable */ 2),
               nullptr);
  policy_provider_.UpdateChromePolicy(policies);
  base::RunLoop().RunUntilIdle();

  OpenDevToolsWindow(kDebuggerTestPage, false);
  LoadLegacyFilesInFrontend(window_);
  WebContents* wc = DevToolsWindowTesting::Get(window_)->main_web_contents();
  const auto result = content::EvalJs(wc, content::JsReplace(R"(
    (async function() {
      return new Promise(resolve => {
        Host.InspectorFrontendHost.getHostConfig(resolve);
      });
    })();
  )"))
                          .TakeValue()
                          .TakeDict();
  auto* configAidaAvailability = result.FindDict("aidaAvailability");
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  EXPECT_TRUE(configAidaAvailability->FindBool("enabled").value());
#else
  EXPECT_FALSE(configAidaAvailability->FindBool("enabled").value());
#endif
  EXPECT_TRUE(
      configAidaAvailability->FindBool("blockedByEnterprisePolicy").value());
  CloseDevToolsWindow();
}

IN_PROC_BROWSER_TEST_F(DevToolsConsoleInsightsTest,
                       CanBeEnabledByEnterprisePolicy) {
  g_browser_process->variations_service()->OverrideStoredPermanentCountry("us");
  SetupAccountCapabilities();
  // Enable via enterprise policy.
  policy::PolicyMap policies;
  policies.Set(policy::key::kDevToolsGenAiSettings,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(/* allow */ 0),
               nullptr);
  policy_provider_.UpdateChromePolicy(policies);
  base::RunLoop().RunUntilIdle();

  OpenDevToolsWindow(kDebuggerTestPage, false);
  LoadLegacyFilesInFrontend(window_);
  WebContents* wc = DevToolsWindowTesting::Get(window_)->main_web_contents();
  const auto result = content::EvalJs(wc, content::JsReplace(R"(
    (async function() {
      return new Promise(resolve => {
        Host.InspectorFrontendHost.getHostConfig(resolve);
      });
    })();
  )"))
                          .TakeValue()
                          .TakeDict();
  auto* configAidaAvailability = result.FindDict("aidaAvailability");
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  EXPECT_TRUE(configAidaAvailability->FindBool("enabled").value());
  EXPECT_FALSE(
      configAidaAvailability->FindBool("blockedByEnterprisePolicy").value());
#else
  EXPECT_FALSE(configAidaAvailability->FindBool("enabled").value());
  EXPECT_TRUE(
      configAidaAvailability->FindBool("blockedByEnterprisePolicy").value());
#endif

  CloseDevToolsWindow();
}

IN_PROC_BROWSER_TEST_F(DevToolsConsoleInsightsTest,
                       IsDisabledWhenPolicySetToOne) {
  g_browser_process->variations_service()->OverrideStoredPermanentCountry("us");
  policy::PolicyMap policies;
  policies.Set(
      policy::key::kDevToolsGenAiSettings, policy::POLICY_LEVEL_MANDATORY,
      policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
      base::Value(/* enable and don't use data for training */ 1), nullptr);
  policy_provider_.UpdateChromePolicy(policies);
  base::RunLoop().RunUntilIdle();

  OpenDevToolsWindow(kDebuggerTestPage, false);
  LoadLegacyFilesInFrontend(window_);
  WebContents* wc = DevToolsWindowTesting::Get(window_)->main_web_contents();
  const auto result = content::EvalJs(wc, content::JsReplace(R"(
    (async function() {
      return new Promise(resolve => {
        Host.InspectorFrontendHost.getHostConfig(resolve);
      });
    })();
  )"))
                          .TakeValue()
                          .TakeDict();
  auto* configAidaAvailability = result.FindDict("aidaAvailability");
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  EXPECT_TRUE(configAidaAvailability->FindBool("enabled").value());
  EXPECT_TRUE(configAidaAvailability->FindBool("disallowLogging").value());
  EXPECT_FALSE(
      configAidaAvailability->FindBool("blockedByEnterprisePolicy").value());
#else
  EXPECT_FALSE(configAidaAvailability->FindBool("enabled").value());
  EXPECT_TRUE(
      configAidaAvailability->FindBool("blockedByEnterprisePolicy").value());
#endif

  CloseDevToolsWindow();
}

class DevToolsGdpProfilesTest : public DevToolsTest {
 public:
  DevToolsGdpProfilesTest() {
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
  }

  ~DevToolsGdpProfilesTest() override = default;

 protected:
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;

  const base::DictValue getGdpProfilesAvailability() {
    OpenDevToolsWindow(kDebuggerTestPage, false);
    LoadLegacyFilesInFrontend(window_);
    WebContents* wc = DevToolsWindowTesting::Get(window_)->main_web_contents();
    const auto result = content::EvalJs(wc, content::JsReplace(R"(
      (async function() {
        return new Promise(resolve => {
          Host.InspectorFrontendHost.getHostConfig(resolve);
        });
      })();
    )"))
                            .TakeValue()
                            .TakeDict();
    CloseDevToolsWindow();
    return result.FindDict("devToolsGdpProfilesAvailability")->Clone();
  }
};

IN_PROC_BROWSER_TEST_F(DevToolsGdpProfilesTest,
                       ReflectsEnterprisePolicyInHostConfig) {
  const base::DictValue configGdpAvailability1 =
      this->getGdpProfilesAvailability();
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  EXPECT_TRUE(configGdpAvailability1.FindBool("enabled").value());
#else
  EXPECT_FALSE(configGdpAvailability1.FindBool("enabled").value());
#endif
  EXPECT_EQ(configGdpAvailability1.FindInt("enterprisePolicyValue").value(), 0);

  // Disable via enterprise policy.
  policy::PolicyMap policies;
  policies.Set(policy::key::kDevToolsGoogleDeveloperProgramProfileAvailability,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_CLOUD, base::Value(/* disabled */ 2),
               nullptr);
  policy_provider_.UpdateChromePolicy(policies);
  base::RunLoop().RunUntilIdle();

  const base::DictValue configGdpAvailability2 =
      this->getGdpProfilesAvailability();
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  EXPECT_TRUE(configGdpAvailability2.FindBool("enabled").value());
#else
  EXPECT_FALSE(configGdpAvailability2.FindBool("enabled").value());
#endif
  EXPECT_EQ(configGdpAvailability2.FindInt("enterprisePolicyValue").value(), 2);
}
#endif  // !BUILDFLAG(IS_ANDROID)

class DevToolsSelfXssTest : public DevToolsTest {
 public:
  DevToolsSelfXssTest() = default;

  ~DevToolsSelfXssTest() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(
        switches::kUnsafelyDisableDevToolsSelfXssWarnings);
  }

 protected:
  static bool hasQueryParam(WebContents* wc, std::string query_param) {
    return std::string::npos !=
           wc->GetLastCommittedURL().GetQuery().find(query_param);
  }
};

IN_PROC_BROWSER_TEST_F(DevToolsSelfXssTest, FooFoo) {
  OpenDevToolsWindow(kDebuggerTestPage, false);

  WebContents* wc = DevToolsWindowTesting::Get(window_)->main_web_contents();
  EXPECT_TRUE(hasQueryParam(wc, "&disableSelfXssWarnings=true"));

  CloseDevToolsWindow();
}

class DevToolsRenderDocumentTest : public DevToolsTest {
 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    content::InitAndEnableRenderDocumentForAllFrames(
        &feature_list_for_render_document_);
  }

 private:
  base::test::ScopedFeatureList feature_list_for_render_document_;
};

// This test verifies that the devtools window is not accidentally destroyed
// on reload with RenderDocument enabled (https://crbug.com/337794575).
IN_PROC_BROWSER_TEST_F(DevToolsRenderDocumentTest, ReloadWithRFHSwap) {
  OpenDevToolsWindow(kDebuggerTestPage, false);
  bool called = false;
  auto* inspected_web_contents = GetInspectedTab();
  auto agent_host =
      content::DevToolsAgentHost::GetOrCreateForTab(inspected_web_contents);
  EXPECT_EQ(window_, DevToolsWindow::FindDevToolsWindow(agent_host.get()));
  DevToolsWindowTesting::Get(window_)->SetCloseCallback(
      base::BindOnce([](bool& called) { called = true; }, std::ref(called)));
  WebContents* main_web_contents =
      DevToolsWindowTesting::Get(window_)->main_web_contents();
  main_web_contents->ReloadFocusedFrame();
  EXPECT_TRUE(WaitForLoadStop(main_web_contents));
  EXPECT_FALSE(called);
  EXPECT_EQ(window_, DevToolsWindow::FindDevToolsWindow(agent_host.get()));
  CloseDevToolsWindow();
}

class DevToolsOriginTrialsApiBrowserTest
    : public PlatformBrowserTest,
      public ::testing::WithParamInterface<bool> {
 public:
  DevToolsOriginTrialsApiBrowserTest() {
    if (IsFeatureEnabled()) {
      feature_list_.InitWithFeatures(
          /*enabled_features=*/{features::kDevToolsAiOriginTrialsApis},
          /*disabled_features=*/{});
    } else {
      feature_list_.InitWithFeatures(
          /*enabled_features=*/{},
          /*disabled_features=*/{features::kDevToolsAiOriginTrialsApis});
    }
  }

 protected:
  bool IsFeatureEnabled() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(DevToolsOriginTrialsApiBrowserTest,
                       AIOriginTrialAPIInDevTools) {
  // Open DevTools on a tab
  DevToolsWindow* devtools_window =
      DevToolsWindowTesting::OpenDevToolsWindowSync(
          chrome_test_utils::GetActiveWebContents(this), false);
  ASSERT_TRUE(devtools_window);

  // Get the WebContents of the DevTools frontend
  content::WebContents* devtools_contents =
      DevToolsWindowTesting::Get(devtools_window)->main_web_contents();
  ASSERT_TRUE(devtools_contents);

  // Execute JavaScript in the DevTools frontend context to check for the APIs.
  bool expected_defined = IsFeatureEnabled();
  EXPECT_EQ(
      expected_defined,
      content::EvalJs(devtools_contents, "typeof Proofreader !== 'undefined'"));
  EXPECT_EQ(expected_defined, content::EvalJs(devtools_contents,
                                              "typeof Writer !== 'undefined'"));
  EXPECT_EQ(
      expected_defined,
      content::EvalJs(devtools_contents, "typeof Rewriter !== 'undefined'"));

  DevToolsWindowTesting::CloseDevToolsWindowSync(devtools_window);
}

INSTANTIATE_TEST_SUITE_P(,
                         DevToolsOriginTrialsApiBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "Enabled" : "Disabled";
                         });

class DevToolsPopupOpenerTest : public PlatformBrowserTest {
 public:
  void SetUpOnMainThread() override {
    PlatformBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
        switches::kCustomDevtoolsFrontend,
        embedded_test_server()->GetURL("/devtools/").spec());
  }

 protected:
  void VerifyRemoteOpenerHasRestrictedBindings(WebContents* opener) {
    ASSERT_EQ("object", content::EvalJs(opener, "typeof DevToolsHost"));
    auto* opener_bindings = DevToolsUIBindings::ForWebContents(opener);
    ASSERT_TRUE(opener_bindings);
    ASSERT_TRUE(opener_bindings->has_frontend_host_for_testing());

    // Confirm the opener is classified as a remote frontend by checking that
    // loading a file:// resource is rejected with 403.
    EXPECT_EQ(403, content::EvalJs(opener, R"(
      new Promise(resolve => {
        window.DevToolsAPI = {
          embedderMessageAck(id, res) {
            resolve(res ? res.statusCode : -1);
          },
          streamWrite() {},
        };
        DevToolsHost.sendMessageToEmbedder(JSON.stringify({
          id: 1,
          method: 'loadNetworkResource',
          params: ['file:///etc/passwd', '', 0],
        }));
      })
    )"));
  }

  WebContents* OpenPopupFrom(WebContents* opener,
                             const std::string& url,
                             bool noopener = false) {
    content::WebContentsAddedObserver popup_observer;
    std::string script =
        noopener ? content::JsReplace("window.open($1, '_blank', 'noopener');",
                                      url)
                 : content::JsReplace("window.open($1);", url);
    EXPECT_TRUE(content::ExecJs(opener, script));
    WebContents* popup = popup_observer.GetWebContents();
    EXPECT_TRUE(content::WaitForLoadStop(popup));
    return popup;
  }
};

IN_PROC_BROWSER_TEST_F(DevToolsPopupOpenerTest,
                       LocalFrontendPopupInheritsFrontendHost) {
  WebContents* opener = chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      opener, GURL("devtools://devtools/bundled/empty.html")));
  ASSERT_EQ("object", content::EvalJs(opener, "typeof DevToolsHost"));

  WebContents* popup = OpenPopupFrom(opener, "devtools://devtools/blank");
  ASSERT_TRUE(popup);
  EXPECT_EQ("object", content::EvalJs(popup, "typeof DevToolsHost"));
  auto* popup_bindings = DevToolsUIBindings::ForWebContents(popup);
  ASSERT_TRUE(popup_bindings);
  EXPECT_TRUE(popup_bindings->has_frontend_host_for_testing());
}

IN_PROC_BROWSER_TEST_F(DevToolsPopupOpenerTest,
                       RemoteFrontendPopupDoesNotGetFrontendHost) {
  WebContents* opener = chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      opener,
      GURL("devtools://devtools-remote/remote/serve_rev/@12345/empty.html")));
  VerifyRemoteOpenerHasRestrictedBindings(opener);

  WebContents* popup = OpenPopupFrom(opener, "devtools://devtools/blank");
  ASSERT_TRUE(popup);
  EXPECT_EQ("undefined", content::EvalJs(popup, "typeof DevToolsHost"));
  auto* popup_bindings = DevToolsUIBindings::ForWebContents(popup);
  ASSERT_TRUE(popup_bindings);
  EXPECT_FALSE(popup_bindings->has_frontend_host_for_testing());
}

IN_PROC_BROWSER_TEST_F(DevToolsPopupOpenerTest,
                       RemoteFrontendNoopenerPopupDoesNotGetFrontendHost) {
  WebContents* opener = chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      opener,
      GURL("devtools://devtools-remote/remote/serve_rev/@12345/empty.html")));
  VerifyRemoteOpenerHasRestrictedBindings(opener);

  WebContents* popup =
      OpenPopupFrom(opener, "devtools://devtools/blank", /*noopener=*/true);
  ASSERT_TRUE(popup);
  EXPECT_EQ("undefined", content::EvalJs(popup, "typeof DevToolsHost"));
  auto* popup_bindings = DevToolsUIBindings::ForWebContents(popup);
  ASSERT_TRUE(popup_bindings);
  EXPECT_FALSE(popup_bindings->has_frontend_host_for_testing());
}

IN_PROC_BROWSER_TEST_F(DevToolsPopupOpenerTest,
                       RemoteFrontendBundledPopupDoesNotGetFrontendHost) {
  WebContents* opener = chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      opener,
      GURL("devtools://devtools-remote/remote/serve_rev/@12345/empty.html")));
  VerifyRemoteOpenerHasRestrictedBindings(opener);

  WebContents* popup =
      OpenPopupFrom(opener, "devtools://devtools/bundled/devtools_app.html");
  ASSERT_TRUE(popup);
  EXPECT_EQ("undefined", content::EvalJs(popup, "typeof DevToolsHost"));
  auto* popup_bindings = DevToolsUIBindings::ForWebContents(popup);
  ASSERT_TRUE(popup_bindings);
  EXPECT_FALSE(popup_bindings->has_frontend_host_for_testing());
}

IN_PROC_BROWSER_TEST_F(DevToolsPopupOpenerTest,
                       RemoteFrontendSelfNavigationDoesNotGrantLocalBindings) {
  WebContents* opener = chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      opener,
      GURL("devtools://devtools-remote/remote/serve_rev/@12345/empty.html")));
  VerifyRemoteOpenerHasRestrictedBindings(opener);

  content::TestNavigationObserver nav_observer(opener);
  ASSERT_TRUE(
      content::ExecJs(opener, "location.href = 'devtools://devtools/blank';"));
  nav_observer.Wait();

  VerifyRemoteOpenerHasRestrictedBindings(opener);
}

IN_PROC_BROWSER_TEST_F(
    DevToolsPopupOpenerTest,
    RemoteFrontendPopupWithClosedOpenerDoesNotGetFrontendHost) {
  WebContents* opener = chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      opener,
      GURL("devtools://devtools-remote/remote/serve_rev/@12345/empty.html")));
  VerifyRemoteOpenerHasRestrictedBindings(opener);

  WebContents* popup = OpenPopupFrom(opener, "about:blank");
  ASSERT_TRUE(popup);

  content::WebContentsDestroyedWatcher destroyed_watcher(opener);
  opener->Close();
  destroyed_watcher.Wait();
  EXPECT_FALSE(popup->HasLiveOriginalOpenerChain());

  content::TestNavigationObserver nav_observer(popup);
  ASSERT_TRUE(
      content::ExecJs(popup, "location.href = 'devtools://devtools/blank';"));
  nav_observer.Wait();

  EXPECT_EQ("undefined", content::EvalJs(popup, "typeof DevToolsHost"));
  auto* popup_bindings = DevToolsUIBindings::ForWebContents(popup);
  ASSERT_TRUE(popup_bindings);
  EXPECT_FALSE(popup_bindings->has_frontend_host_for_testing());
}

IN_PROC_BROWSER_TEST_F(
    DevToolsPopupOpenerTest,
    RemoteFrontendDevToolsBlankPopupWithClosedOpenerDoesNotGetFrontendHost) {
  WebContents* opener = chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      opener,
      GURL("devtools://devtools-remote/remote/serve_rev/@12345/empty.html")));
  VerifyRemoteOpenerHasRestrictedBindings(opener);

  WebContents* popup = OpenPopupFrom(opener, "devtools://devtools/blank");
  ASSERT_TRUE(popup);
  EXPECT_EQ("undefined", content::EvalJs(popup, "typeof DevToolsHost"));
  auto* initial_popup_bindings = DevToolsUIBindings::ForWebContents(popup);
  ASSERT_TRUE(initial_popup_bindings);
  EXPECT_FALSE(initial_popup_bindings->has_frontend_host_for_testing());
  EXPECT_FALSE(initial_popup_bindings->IsTrustedLocalFrontend());

  content::WebContentsDestroyedWatcher destroyed_watcher(opener);
  opener->Close();
  destroyed_watcher.Wait();
  EXPECT_FALSE(popup->HasLiveOriginalOpenerChain());

  content::TestNavigationObserver nav_observer(popup);
  ASSERT_TRUE(
      content::ExecJs(popup, "location.href = 'devtools://devtools/blank';"));
  nav_observer.Wait();

  EXPECT_EQ("undefined", content::EvalJs(popup, "typeof DevToolsHost"));
  auto* popup_bindings = DevToolsUIBindings::ForWebContents(popup);
  ASSERT_TRUE(popup_bindings);
  EXPECT_FALSE(popup_bindings->has_frontend_host_for_testing());
  EXPECT_FALSE(popup_bindings->IsTrustedLocalFrontend());
}

// Regression test for https://crbug.com/574207296.
// Verifies that an untrusted remote DevTools frontend cannot obtain a local
// DevToolsFrontendHost by opening a sibling script-holder and a
// devtools://devtools/blank popup, closing itself to erase the opener chain,
// and triggering a browser-initiated reload of the blank popup.
IN_PROC_BROWSER_TEST_F(DevToolsPopupOpenerTest,
                       RemoteFrontendSiblingReloadDoesNotGrantFrontendHost) {
  WebContents* opener = chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      opener,
      GURL("devtools://devtools-remote/remote/serve_rev/@12345/empty.html")));
  VerifyRemoteOpenerHasRestrictedBindings(opener);

  // Open two siblings from the remote frontend: a remote sibling that keeps a
  // WindowProxy reference, and a devtools://devtools/blank popup.
  WebContents* sibling = nullptr;
  {
    content::WebContentsAddedObserver sibling_observer;
    ASSERT_TRUE(content::ExecJs(
        opener,
        "window.__p1 = window.open("
        "'devtools://devtools-remote/remote/serve_rev/@12345/empty.html"
        "?ws=127.0.0.1:9222/p1');"));
    sibling = sibling_observer.GetWebContents();
  }
  ASSERT_TRUE(sibling);
  ASSERT_TRUE(content::WaitForLoadStop(sibling));

  WebContents* popup = nullptr;
  {
    content::WebContentsAddedObserver popup_observer;
    ASSERT_TRUE(content::ExecJs(
        opener, "window.__p2 = window.open('devtools://devtools/blank');"));
    popup = popup_observer.GetWebContents();
  }
  ASSERT_TRUE(popup);
  ASSERT_TRUE(content::WaitForLoadStop(popup));

  ASSERT_TRUE(content::ExecJs(opener, "window.__p1.__p2 = window.__p2;"));

  // While the opener is alive, the blank popup must have no frontend host, and
  // the remote sibling must not be able to script it across origins.
  EXPECT_EQ("undefined", content::EvalJs(popup, "typeof DevToolsHost"));
  auto* initial_popup_bindings = DevToolsUIBindings::ForWebContents(popup);
  ASSERT_TRUE(initial_popup_bindings);
  EXPECT_FALSE(initial_popup_bindings->has_frontend_host_for_testing());
  EXPECT_FALSE(initial_popup_bindings->IsTrustedLocalFrontend());
  EXPECT_EQ("SecurityError", content::EvalJs(sibling, R"(
    (() => {
      try {
        void window.__p2.document;
        return 'accessible';
      } catch (e) {
        return e.name;
      }
    })()
  )"));

  // Close the remote opener so the live original-opener chain becomes empty.
  content::WebContentsDestroyedWatcher destroyed_watcher(opener);
  opener->Close();
  destroyed_watcher.Wait();
  EXPECT_FALSE(popup->HasLiveOriginalOpenerChain());

  // Trigger a browser-initiated reload (equivalent to the user pressing F5).
  popup->GetController().Reload(content::ReloadType::NORMAL, false);
  ASSERT_TRUE(content::WaitForLoadStop(popup));

  // Sticky untrusted-opener taint must still deny a DevToolsFrontendHost after
  // a browser-initiated reload, and origin isolation must keep the remote
  // sibling unable to script the blank popup.
  EXPECT_EQ("undefined", content::EvalJs(popup, "typeof DevToolsHost"));
  auto* popup_bindings = DevToolsUIBindings::ForWebContents(popup);
  ASSERT_TRUE(popup_bindings);
  EXPECT_FALSE(popup_bindings->has_frontend_host_for_testing());
  EXPECT_FALSE(popup_bindings->IsTrustedLocalFrontend());
  EXPECT_EQ("SecurityError", content::EvalJs(sibling, R"(
    (() => {
      try {
        void window.__p2.DevToolsHost;
        return 'accessible';
      } catch (e) {
        return e.name;
      }
    })()
  )"));

  // Also verify that /remote/ is no longer served under the local
  // devtools://devtools origin.
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      sibling, GURL("devtools://devtools/remote/serve_rev/@12345/empty.html")));
  EXPECT_EQ("HTTP/1.1 404 Not Found",
            content::EvalJs(sibling, "document.body.innerText.trim()"));
}

IN_PROC_BROWSER_TEST_F(DevToolsTest,
                       ScopesAutoGrantedPermissionsToLocalFrontend) {
  const GURL local_url("devtools://devtools/blank");
  const GURL remote_url(
      "devtools://devtools-remote/remote/serve_rev/@12345/empty.html");

  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      chrome_test_utils::GetActiveWebContents(this), local_url));

  const HostContentSettingsMap* const settings_map =
      HostContentSettingsMapFactory::GetForProfile(
          chrome_test_utils::GetProfile(this));

  struct PermissionExpectation {
    ContentSettingsType type;
    ContentSetting expected_default;
  };
  static constexpr std::array<PermissionExpectation, 5> kMovedPermissionTypes =
      {{
          {ContentSettingsType::POPUPS, CONTENT_SETTING_BLOCK},
          {ContentSettingsType::MEDIASTREAM_MIC, CONTENT_SETTING_ASK},
          {ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_ASK},
          {ContentSettingsType::AUTOMATIC_DOWNLOADS, CONTENT_SETTING_ASK},
          {ContentSettingsType::FILE_SYSTEM_WRITE_GUARD, CONTENT_SETTING_ASK},
      }};

  for (const PermissionExpectation& expectation : kMovedPermissionTypes) {
    SCOPED_TRACE(expectation.type);
    content_settings::SettingInfo local_info;
    EXPECT_EQ(CONTENT_SETTING_ALLOW,
              settings_map->GetContentSetting(local_url, local_url,
                                              expectation.type, &local_info));
    EXPECT_EQ(content_settings::SettingSource::kAllowList, local_info.source);

    content_settings::SettingInfo remote_info;
    EXPECT_EQ(expectation.expected_default,
              settings_map->GetContentSetting(remote_url, remote_url,
                                              expectation.type, &remote_info));
    EXPECT_NE(content_settings::SettingSource::kAllowList, remote_info.source);
  }
}

IN_PROC_BROWSER_TEST_F(DevToolsTest,
                       CaretBlinkIntervalHostConfigAndLiveUpdate) {
  ui::MockOsSettingsProvider os_settings_provider;
  base::ScopedClosureRunner reset_caret_blink(base::BindLambdaForTesting([&]() {
    os_settings_provider.SetCaretBlinkInterval(
        ui::OsSettingsProvider::kDefaultCaretBlinkInterval);
  }));
  os_settings_provider.SetCaretBlinkInterval(base::Milliseconds(750));

  OpenDevToolsWindow(kDebuggerTestPage, false);
  LoadLegacyFilesInFrontend(window_);
  WebContents* wc = main_web_contents();

  const auto initial_config = content::EvalJs(wc, R"(
    new Promise(resolve => {
      Host.InspectorFrontendHost.getHostConfig(resolve);
    });
  )")
                                  .TakeValue()
                                  .TakeDict();
  EXPECT_THAT(initial_config.FindInt("caretBlinkInterval"),
              testing::Optional(750));

  ASSERT_TRUE(content::ExecJs(wc, R"(
    window.__receivedCaretBlinkIntervals = [];
    const originalHandler = window.DevToolsAPI.caretBlinkIntervalChanged;
    window.DevToolsAPI.caretBlinkIntervalChanged = value => {
      window.__receivedCaretBlinkIntervals.push(value);
      if (typeof originalHandler === 'function') {
        originalHandler.call(window.DevToolsAPI, value);
      }
    };
  )"));

  os_settings_provider.SetCaretBlinkInterval(base::TimeDelta());
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(wc, "window.__receivedCaretBlinkIntervals.length")
               .ExtractInt() >= 1;
  }));
  EXPECT_EQ(content::EvalJs(wc, "window.__receivedCaretBlinkIntervals[0]")
                .ExtractInt(),
            0);

  os_settings_provider.SetCaretBlinkInterval(base::Milliseconds(600));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(wc, "window.__receivedCaretBlinkIntervals.length")
               .ExtractInt() >= 2;
  }));
  EXPECT_EQ(content::EvalJs(wc, "window.__receivedCaretBlinkIntervals[1]")
                .ExtractInt(),
            600);
}

IN_PROC_BROWSER_TEST_F(DevToolsTest,
                       CaretBlinkIntervalMissingFrontendApiDoesNotThrow) {
  ui::MockOsSettingsProvider os_settings_provider;
  base::ScopedClosureRunner reset_caret_blink(base::BindLambdaForTesting([&]() {
    os_settings_provider.SetCaretBlinkInterval(
        ui::OsSettingsProvider::kDefaultCaretBlinkInterval);
  }));

  OpenDevToolsWindow(kDebuggerTestPage, false);
  LoadLegacyFilesInFrontend(window_);
  WebContents* wc = main_web_contents();

  ASSERT_TRUE(content::ExecJs(wc, R"(
    window.__unhandledCaretErrors = [];
    window.addEventListener('error', e => {
      window.__unhandledCaretErrors.push(String(e.message || e.error));
    });
  )"));

  // Live updates before DevToolsAPI.caretBlinkIntervalChanged is supported by
  // the frontend must not throw or crash the renderer.
  ASSERT_TRUE(content::ExecJs(wc, R"(
    window.__savedDevToolsApiCaretBlink = null;
    if (window.DevToolsAPI) {
      const proto = Object.getPrototypeOf(window.DevToolsAPI);
      const target =
          Object.hasOwn(window.DevToolsAPI, 'caretBlinkIntervalChanged')
              ? window.DevToolsAPI
              : (proto && Object.hasOwn(proto, 'caretBlinkIntervalChanged')
                     ? proto
                     : null);
      if (target) {
        window.__savedDevToolsApiCaretBlink = {
          target,
          descriptor: Object.getOwnPropertyDescriptor(
              target, 'caretBlinkIntervalChanged'),
        };
        delete target.caretBlinkIntervalChanged;
      }
    }
  )"));
  os_settings_provider.SetCaretBlinkInterval(base::TimeDelta());
  // Fence on the same main frame so any queued ExecuteJavaScriptMethod IPC
  // settles before verifying unhandled errors and restoring the handler.
  EXPECT_EQ(true, content::EvalJs(wc, "true"));
  EXPECT_EQ(0, content::EvalJs(wc, "window.__unhandledCaretErrors.length"));
  ASSERT_TRUE(content::ExecJs(wc, R"(
    if (window.__savedDevToolsApiCaretBlink) {
      Object.defineProperty(
          window.__savedDevToolsApiCaretBlink.target,
          'caretBlinkIntervalChanged',
          window.__savedDevToolsApiCaretBlink.descriptor);
    }
    delete window.__savedDevToolsApiCaretBlink;
  )"));

  // Older remote frontends may lack
  // InspectorFrontendAPI.caretBlinkIntervalChanged; invoking
  // DevToolsAPI.caretBlinkIntervalChanged(0) must not throw.
  EXPECT_EQ(true, content::EvalJs(wc, R"(
    (() => {
      if (typeof window.DevToolsAPI?.caretBlinkIntervalChanged !== 'function') {
        return true;
      }
      const api = window.InspectorFrontendAPI;
      if (!api || typeof api.caretBlinkIntervalChanged !== 'function') {
        return false;
      }
      const saved = api.caretBlinkIntervalChanged;
      delete api.caretBlinkIntervalChanged;
      try {
        window.DevToolsAPI.caretBlinkIntervalChanged(0);
        return window.__unhandledCaretErrors.length === 0;
      } finally {
        api.caretBlinkIntervalChanged = saved;
      }
    })();
  )"));
}

class DevToolsTopChromeWebUITest : public PlatformBrowserTest {
 public:
  DevToolsTopChromeWebUITest() {
    feature_list_.InitWithFeatures({features::kTopChromeWebUISharedRenderer,
                                    features::kDebugTopChromeWebUI},
                                   {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// DevTools can be opened for a WebContents in TopChromeWebUIProfile when
// debugging it. The frontend is in the user profile of the WebContents, since
// TopChromeWebUIProfile has no services or prefs for it.
IN_PROC_BROWSER_TEST_F(DevToolsTopChromeWebUITest, OpensDevToolsInUserProfile) {
  std::unique_ptr<content::WebContents> contents = content::WebContents::Create(
      content::WebContents::CreateParams(webui::GetTopChromeWebUIProfile()));
  Profile* user_profile = chrome_test_utils::GetProfile(this);
  webui::SetUserProfile(contents.get(), user_profile);
  DevToolsWindow::OpenDevToolsWindow(contents.get(),
                                     DevToolsOpenedByAction::kUnknown);
  DevToolsWindow* window =
      DevToolsWindow::GetInstanceForInspectedWebContents(contents.get());
  ASSERT_TRUE(window);
  content::WebContents* frontend =
      DevToolsWindowTesting::Get(window)->main_web_contents();
  EXPECT_EQ(user_profile, frontend->GetBrowserContext());
  EXPECT_TRUE(content::WaitForLoadStop(frontend));
  DevToolsWindowTesting::CloseDevToolsWindowSync(window);
}

#if !BUILDFLAG(IS_ANDROID)
// When debugging Top Chrome WebUIs, chrome://inspect lists a WebContents in
// TopChromeWebUIProfile only in the user profile of the WebContents.
IN_PROC_BROWSER_TEST_F(DevToolsTopChromeWebUITest, ListsTargetInUserProfile) {
  std::unique_ptr<content::WebContents> contents = content::WebContents::Create(
      content::WebContents::CreateParams(webui::GetTopChromeWebUIProfile()));
  webui::SetUserProfile(contents.get(), browser()->GetProfile());
  const std::string target_id =
      content::DevToolsAgentHost::GetOrCreateFor(contents.get())->GetId();

  auto is_listed = [&target_id](Profile* profile) {
    std::optional<base::Value> targets;
    std::unique_ptr<DevToolsTargetsUIHandler> handler =
        DevToolsTargetsUIHandler::CreateForLocal(
            base::BindLambdaForTesting(
                [&](const std::string&, const base::Value& list) {
                  targets = list.Clone();
                }),
            profile);
    CHECK(targets);
    for (const base::Value& target : targets->GetList()) {
      const std::string* id = target.GetDict().FindString("id");
      if (id && *id == target_id) {
        return true;
      }
    }
    return false;
  };
  EXPECT_TRUE(is_listed(browser()->GetProfile()));
  EXPECT_FALSE(is_listed(CreateIncognitoBrowser()->GetProfile()));
}
#endif  // !BUILDFLAG(IS_ANDROID)
