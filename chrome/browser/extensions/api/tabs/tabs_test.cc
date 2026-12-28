// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <limits.h>
#include <stddef.h>
#include <stdint.h>

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/files/scoped_temp_dir.h"
#include "base/format_macros.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/run_loop.h"
#include "base/strings/pattern.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/to_string.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "build/build_config.h"
#include "build/chromeos_buildflags.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/devtools/devtools_window_testing.h"
#include "chrome/browser/extensions/api/tabs/tabs_api.h"
#include "chrome/browser/extensions/api/tabs/tabs_constants.h"
#include "chrome/browser/extensions/api/tabs/tabs_windows_api.h"
#include "chrome/browser/extensions/api/tabs/windows_api.h"
#include "chrome/browser/extensions/browser_extension_window_controller.h"
#include "chrome/browser/extensions/extension_apitest.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/extensions/profile_util.h"
#include "chrome/browser/extensions/test_standalone_window_controller.h"
#include "chrome/browser/extensions/window_controller.h"
#include "chrome/browser/gcm/gcm_profile_service_factory.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager.h"
#include "chrome/browser/prefs/incognito_mode_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_external.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/recently_audible_helper.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_utils.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/zoom/chrome_zoom_level_prefs.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/testing_profile.h"
#include "components/enterprise/isolated_mode/scoped_isolated_mode_override_for_testing.h"
#include "components/gcm_driver/fake_gcm_profile_service.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/tab_groups/tab_group_id.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "extensions/browser/api/constants.h"
#include "extensions/browser/api_test_utils.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/extension_function_dispatcher.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/test_event_router_observer.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/constants.h"
#include "extensions/common/error_utils.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/manifest_constants.h"
#include "extensions/common/mojom/context_type.mojom.h"
#include "extensions/common/permissions/permissions_data.h"
#include "extensions/test/extension_test_message_listener.h"
#include "extensions/test/result_catcher.h"
#include "extensions/test/test_extension_dir.h"
#include "net/base/net_errors.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "pdf/buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "third_party/blink/public/mojom/picture_in_picture_window_options/picture_in_picture_window_options.mojom.h"
#include "ui/base/base_window.h"
#include "ui/base/device_form_factor.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/ozone_buildflags.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/test/mock_base_window.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/test/views_test_utils.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/external_protocol/external_protocol_handler.h"
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_source.h"
#include "chrome/browser/resource_coordinator/tab_manager.h"
#include "chrome/browser/resource_coordinator/time.h"
#include "chrome/browser/resource_coordinator/utils.h"
#include "chrome/browser/shell_integration.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/tab_group_sync_service_initialized_observer.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/web_applications/test/isolated_web_app_test_utils.h"
#include "chrome/browser/web_applications/isolated_web_apps/commands/install_isolated_web_app_command.h"
#include "chrome/browser/web_applications/isolated_web_apps/install/isolated_web_app_install_source.h"
#include "chrome/browser/web_applications/isolated_web_apps/isolated_web_app_trust_checker.h"
#include "chrome/browser/web_applications/isolated_web_apps/isolated_web_app_url_info.h"
#include "chrome/browser/web_applications/isolated_web_apps/test/isolated_web_app_builder.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_provider_factory.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/webapps/isolated_web_apps/test_support/signing_keys.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "ui/base/test/scoped_fake_nswindow_fullscreen.h"
#endif

#if BUILDFLAG(ENABLE_PDF)
#include "chrome/browser/pdf/pdf_extension_test_base.h"
#endif

#if BUILDFLAG(ENABLE_PLATFORM_APPS)
#include "chrome/browser/apps/platform_apps/app_browsertest_util.h"
#include "extensions/browser/app_window/app_window.h"
#include "extensions/browser/app_window/app_window_registry.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/wm/window_pin_util.h"
#include "chrome/browser/ash/policy/dlp/test/mock_dlp_content_manager.h"
#endif

namespace extensions {

namespace keys = tabs_constants;
namespace utils = api_test_utils;

namespace {

// Creates a WebContents, attaches it to the tab list, and navigates so we
// have `urls` as history.
tabs::TabInterface* OpenTabWithHistory(TabListInterface* tab_list,
                                       const std::vector<GURL>& urls) {
  tabs::TabInterface* tab = tab_list->OpenTab(urls[0], -1);
  content::WebContents* web_contents = tab->GetContents();
  content::WaitForLoadStop(web_contents);
  for (size_t i = 1; i < urls.size(); ++i) {
    content::TestNavigationObserver observer(web_contents);
    content::NavigationController::LoadURLParams params(urls[i]);
    web_contents->GetController().LoadURLWithParams(params);
    observer.Wait();
  }
  return tab;
}

struct TabListData {
  std::vector<int> tab_ids;
  std::vector<raw_ptr<content::WebContents>> web_contentses;
};

// Opens tabs in `tab_list` until there are `count` tabs, then returns the tab
// list's data (tab IDs and WebContentses).
TabListData CreateAndGetTabData(TabListInterface* tab_list, int count) {
  // Account for the initial tab.
  for (int i = tab_list->GetTabCount(); i < count; ++i) {
    tab_list->OpenTab(GURL(url::kAboutBlankURL), -1);
  }
  TabListData data;
  for (int i = 0; i < count; ++i) {
    content::WebContents* contents = tab_list->GetTab(i)->GetContents();
    data.tab_ids.push_back(ExtensionTabUtil::GetTabId(contents));
    data.web_contentses.push_back(contents);
  }
  return data;
}

#if BUILDFLAG(ENABLE_EXTENSIONS)

// Returns true if |val| contains any privacy information, e.g. url,
// pendingUrl, title or faviconUrl.
bool HasAnyPrivacySensitiveFields(const base::DictValue& dict) {
  constexpr std::array privacySensitiveKeys{
      tabs_constants::kUrlKey, tabs_constants::kTitleKey,
      tabs_constants::kFaviconUrlKey, tabs_constants::kPendingUrlKey};
  for (auto* key : privacySensitiveKeys) {
    if (dict.contains(key)) {
      return true;
    }
  }
  return false;
}

#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

class TestFunctionDispatcherDelegate
    : public extensions::ExtensionFunctionDispatcher::Delegate {
 public:
  explicit TestFunctionDispatcherDelegate(WindowController* window_controller)
      : window_controller_(window_controller) {}
  ~TestFunctionDispatcherDelegate() override = default;

 private:
  extensions::WindowController* GetExtensionWindowController() override {
    return window_controller_;
  }

  raw_ptr<WindowController> window_controller_;
};

class ExtensionTabsTest : public ExtensionApiTest {
 public:
  ExtensionTabsTest() = default;

  ExtensionTabsTest(const ExtensionTabsTest&) = delete;
  ExtensionTabsTest& operator=(const ExtensionTabsTest&) = delete;

  // ExtensionApiTest overrides:
  void SetUpOnMainThread() override {
    ExtensionApiTest::SetUpOnMainThread();
    // Map all hosts to localhost.
    host_resolver()->AddRule("*", "127.0.0.1");
  }

 protected:
  std::optional<base::Value> RunFunctionWithDispatcherDelegateAndReturnValue(
      scoped_refptr<ExtensionFunction> function,
      const std::string& args,
      WindowController* window_controller) {
    auto dispatcher = std::make_unique<extensions::ExtensionFunctionDispatcher>(
        window_controller->profile());
    TestFunctionDispatcherDelegate dispatcher_delegate(window_controller);
    dispatcher->set_delegate(&dispatcher_delegate);
    return utils::RunFunctionWithDelegateAndReturnSingleResult(
        std::move(function), args, std::move(dispatcher),
        utils::FunctionMode::kNone);
  }

  std::optional<base::Value> RunFunctionWithDispatcherDelegateAndReturnValue(
      scoped_refptr<ExtensionFunction> function,
      const std::string& args,
      BrowserWindowInterface* browser) {
    return RunFunctionWithDispatcherDelegateAndReturnValue(
        std::move(function), args,
        BrowserExtensionWindowController::From(browser));
  }

  content::WebContents* OpenUrlAndWaitForLoad(const GURL& url) {
    NavigateToURLInNewTab(url);
    return GetActiveWebContents();
  }

  // Loads a target extension, creates a `blob:` URL in its origin, and then has
  // a different extension open that URL with `chrome.tabs.create()`. Sets
  // `blob_url` to the created URL and `created_tab` to the new tab once it
  // stops loading.
  void OpenOtherExtensionBlobUrlWithTabsCreate(
      GURL* blob_url,
      content::WebContents** created_tab) {
    TestExtensionDir target_dir;
    target_dir.WriteManifest(R"({
      "name": "Target Extension",
      "version": "1.0",
      "manifest_version": 3
    })");
    target_dir.WriteFile(FILE_PATH_LITERAL("page.html"),
                         "<html><body>Page</body></html>");
    const Extension* target_extension =
        LoadExtension(target_dir.UnpackedPath());
    ASSERT_TRUE(target_extension);

    ASSERT_TRUE(content::NavigateToURL(
        GetActiveWebContents(), target_extension->GetResourceURL("page.html")));
    *blob_url = GURL(content::EvalJs(GetActiveWebContents(),
                                     "URL.createObjectURL(new Blob(["
                                     "'<body>blob</body>'], {type: "
                                     "'text/html'}))")
                         .ExtractString());
    ASSERT_TRUE(blob_url->SchemeIsBlob());

    scoped_refptr<const Extension> caller_extension =
        ExtensionBuilder("CallerExtension").Build();
    auto function = base::MakeRefCounted<TabsCreateFunction>();
    function->set_extension(caller_extension.get());
    const std::string args =
        base::StringPrintf(R"([{"url": "%s"}])", blob_url->spec().c_str());
    base::DictValue result =
        utils::ToDict(utils::RunFunctionAndReturnSingleResult(function.get(),
                                                              args, profile()));

    std::optional<int> tab_id = result.FindInt(extension_misc::kId);
    ASSERT_TRUE(tab_id.has_value());
    ASSERT_TRUE(ExtensionTabUtil::GetTabById(
        *tab_id, profile(), /*include_incognito=*/false, created_tab));
    ASSERT_TRUE(*created_tab);
    content::WaitForLoadStop(*created_tab);
  }

  base::ListValue RunQueryFunction(const Extension* extension,
                                   const char* query_info) {
    auto function = base::MakeRefCounted<TabsQueryFunction>();
    function->set_extension(extension);
    return utils::ToList(utils::RunFunctionAndReturnSingleResult(
        function.get(), query_info, profile()));
  }

  base::DictValue RunUpdateFunction(const Extension* extension,
                                    const std::string& update_info) {
    auto function = base::MakeRefCounted<TabsUpdateFunction>();
    function->set_extension(extension);
    return utils::ToDict(utils::RunFunctionAndReturnSingleResult(
        function.get(), update_info, profile()));
  }

  // Moves the tab `tab_id` with `move_properties` and returns the moved tab.
  // If `caller` is set, the call comes from that window.
  base::DictValue RunMoveFunction(const Extension* extension,
                                  int tab_id,
                                  const std::string& move_properties,
                                  BrowserWindowInterface* caller = nullptr) {
    auto function = base::MakeRefCounted<TabsMoveFunction>();
    function->set_extension(extension);
    const std::string args =
        base::StringPrintf("[%d, %s]", tab_id, move_properties.c_str());
    if (caller) {
      return utils::ToDict(RunFunctionWithDispatcherDelegateAndReturnValue(
          function, args, caller));
    }
    return utils::ToDict(utils::RunFunctionAndReturnSingleResult(
        function.get(), args, profile()));
  }
};

#if BUILDFLAG(ENABLE_PLATFORM_APPS)

class ExtensionTabsTestWithApps : public PlatformAppBrowserTest {
 protected:
  // Creates a test Chrome App window, verifies its WindowController is
  // reachable by ID with no BrowserWindowInterface, substitutes its window ID
  // for "$1" in `args_template`, runs `function`, and closes the app window.
  std::string RunFunctionTargetingAppWindow(
      scoped_refptr<ExtensionFunction> function,
      std::string_view args_template) {
    AppWindow* app_window = CreateTestAppWindow("{}");
    const int app_window_id = app_window->session_id().id();

    WindowController* app_window_controller =
        ExtensionTabUtil::GetControllerInProfileWithId(
            profile(), app_window_id, /*also_match_incognito_profile=*/false,
            /*error_message=*/nullptr);
    EXPECT_TRUE(app_window_controller);
    EXPECT_FALSE(app_window_controller->GetBrowserWindowInterface());

    scoped_refptr<const Extension> extension =
        ExtensionBuilder("AppWindowTargetTest").Build();
    function->set_extension(extension.get());
    std::string args = base::ReplaceStringPlaceholders(
        args_template, {base::ToString(app_window_id)}, /*offsets=*/nullptr);
    std::string error =
        utils::RunFunctionAndReturnError(function.get(), args, profile());

    CloseAppWindow(app_window);
    return error;
  }
};

#endif

#if BUILDFLAG(ENABLE_EXTENSIONS)
const int kUndefinedId = INT_MIN;

const ExtensionTabUtil::ScrubTabBehavior kDontScrubBehavior = {
    ExtensionTabUtil::kDontScrubTab, ExtensionTabUtil::kDontScrubTab};

int GetTabId(const base::DictValue& tab) {
  return tab.FindInt(extension_misc::kId).value_or(kUndefinedId);
}

int GetTabWindowId(const base::DictValue& tab) {
  return tab.FindInt(keys::kWindowIdKey).value_or(kUndefinedId);
}

int GetWindowId(const base::DictValue& window) {
  return window.FindInt(extension_misc::kId).value_or(kUndefinedId);
}
#endif

}  // namespace

#if BUILDFLAG(ENABLE_EXTENSIONS)

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, UpdateNoPermissions) {
  // The test empty extension has no permissions, therefore it should not get
  // tab data in the function result.
  auto update_tab_function = base::MakeRefCounted<TabsUpdateFunction>();
  scoped_refptr<const Extension> empty_extension(
      ExtensionBuilder("Test").Build());
  update_tab_function->set_extension(empty_extension.get());
  // Without a callback the function will not generate a result.
  update_tab_function->set_has_callback(true);

  const base::DictValue result =
      utils::ToDict(utils::RunFunctionAndReturnSingleResult(
          update_tab_function.get(),
          "[null, {\"url\": \"about:blank\", \"pinned\": true}]", profile()));
  // The url is stripped since the extension does not have tab permissions.
  EXPECT_FALSE(result.contains("url"));
  EXPECT_TRUE(api_test_utils::GetBoolean(result, "pinned"));
}

class ExtensionTabsIncognitoOrIsolatedModeTest
    : public ExtensionTabsTest,
      public testing::WithParamInterface<bool> {
 private:
  enterprise_isolated_mode::ScopedIsolatedModeOverrideForTesting
      scoped_isolated_mode_{GetParam()};
};

IN_PROC_BROWSER_TEST_P(ExtensionTabsIncognitoOrIsolatedModeTest,
                       DisallowNonIncognitoUrlInIncognitoWindow) {
  BrowserWindowInterface* incognito = CreateIncognitoBrowser();
  EXPECT_TRUE(GetParam()
                  ? incognito->GetProfile()->IsEnterpriseIsolatedModeProfile()
                  : incognito->GetProfile()->IsIncognitoProfile());

  auto update_tab_function = base::MakeRefCounted<TabsUpdateFunction>();
  scoped_refptr<const Extension> extension(ExtensionBuilder("Test").Build());
  update_tab_function->set_extension(extension.get());
  update_tab_function->set_include_incognito_information(true);

  std::string error = api_test_utils::RunFunctionAndReturnError(
      update_tab_function.get(),
      std::string("[null, {\"url\": \"") + chrome::kChromeUIExtensionsURL +
          chrome::kExtensionConfigureCommandsSubPage + "\"}]",
      incognito->GetProfile(),  // incognito doesn't have any tabs.
      api_test_utils::FunctionMode::kNone);
  EXPECT_EQ(ErrorUtils::FormatErrorMessage(
                tabs_constants::kURLsNotAllowedInIncognitoError,
                std::string(chrome::kChromeUIExtensionsURL) +
                    chrome::kExtensionConfigureCommandsSubPage),
            error);

  // Ensure the tab was not updated. It should stay as the new tab page.
  TabListInterface* tab_list = TabListInterface::From(incognito);
  EXPECT_EQ(1, tab_list->GetTabCount());
  EXPECT_EQ(GURL(url::kAboutBlankURL),
            tab_list->GetActiveTab()->GetContents()->GetLastCommittedURL());
}

INSTANTIATE_TEST_SUITE_P(All,
                         ExtensionTabsIncognitoOrIsolatedModeTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "IsolatedMode" : "Incognito";
                         });

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, DefaultToIncognitoWhenItIsForced) {
  static const char kArgsWithoutExplicitIncognitoParam[] =
      "[{\"url\": \"about:blank\"}]";
  // Force Incognito mode.
  IncognitoModePrefs::SetAvailability(
      profile()->GetPrefs(), policy::IncognitoModeAvailability::kForced);
  // Run without an explicit "incognito" param.
  auto function = base::MakeRefCounted<WindowsCreateFunction>();
  function->SetRenderFrameHost(GetTabListInterface()
                                   ->GetActiveTab()
                                   ->GetContents()
                                   ->GetPrimaryMainFrame());
  scoped_refptr<const Extension> extension(ExtensionBuilder("Test").Build());
  function->set_extension(extension.get());
  base::DictValue result =
      utils::ToDict(utils::RunFunctionAndReturnSingleResult(
          function.get(), kArgsWithoutExplicitIncognitoParam, profile(),
          api_test_utils::FunctionMode::kIncognito));

  // Make sure it is a new(different) window.
  EXPECT_NE(ExtensionTabUtil::GetWindowId(browser_window_interface()),
            GetWindowId(result));
  // ... and it is incognito.
  EXPECT_TRUE(api_test_utils::GetBoolean(result, "incognito"));

  // Now try creating a window from incognito window.
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  // Run without an explicit "incognito" param.
  function = base::MakeRefCounted<WindowsCreateFunction>();
  function->SetRenderFrameHost(GetTabListInterface()
                                   ->GetActiveTab()
                                   ->GetContents()
                                   ->GetPrimaryMainFrame());
  function->set_extension(extension.get());
  result = utils::ToDict(utils::RunFunctionAndReturnSingleResult(
      function.get(), kArgsWithoutExplicitIncognitoParam,
      incognito_browser->GetProfile(),
      api_test_utils::FunctionMode::kIncognito));
  // Make sure it is a new(different) window.
  EXPECT_NE(ExtensionTabUtil::GetWindowId(incognito_browser),
            GetWindowId(result));
  // ... and it is incognito.
  EXPECT_TRUE(api_test_utils::GetBoolean(result, "incognito"));
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, CreateFunctionOptionalArguments) {
  scoped_refptr<const Extension> extension = ExtensionBuilder("Test").Build();
  // This test does not test tabs.create(undefined) since JSON can not express
  // undefined. This case is covered in `ExtensionApiNewTabTest.Tabs` which runs
  // chrome/test/data/extensions/api_test/tabs/basics/crud/crud.js with
  // createNoProps test.
  for (const char* argument : {
           "[]",
           "[null]",
           "[{}]",
       }) {
    SCOPED_TRACE(testing::Message() << "Create argument: " << argument);
    int tab_id = 0;

    // Call tabs.create() with a variant of omitted argument.
    {
      auto function = base::MakeRefCounted<TabsCreateFunction>();
      function->set_extension(extension);
      base::DictValue result =
          utils::ToDict(utils::RunFunctionAndReturnSingleResult(
              function.get(), argument, profile()));

      std::optional<int> result_tab_id = result.FindInt(extension_misc::kId);
      ASSERT_TRUE(result_tab_id.has_value());
      tab_id = *result_tab_id;
    }

    // Check the tab URL.
    {
      content::WebContents* tab = nullptr;
      ASSERT_TRUE(ExtensionTabUtil::GetTabById(
          tab_id, profile(), /*include_incognito=*/false, &tab));
      ASSERT_TRUE(tab);
      EXPECT_TRUE(content::WaitForLoadStop(tab));
      GURL chrome_newtab_url =
          (ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_DESKTOP)
              ? GURL("chrome://new-tab-page/")
              : GURL("chrome-native://newtab/");
      EXPECT_EQ(chrome_newtab_url,
                tab->GetPrimaryMainFrame()->GetLastCommittedURL());
    }

    // Call tabs.get(tabId) and ensure the tab has correct defaults.
    {
      std::string args = base::StringPrintf("[%d]", tab_id);
      auto function = base::MakeRefCounted<TabsGetFunction>();
      function->set_extension(extension);
      base::DictValue result =
          utils::ToDict(utils::RunFunctionAndReturnSingleResult(
              function.get(), args, profile()));

      // Check the defaults of all attributes that can be passed to
      // tabs.create(). `url` is checked above on the WebContents, since it is
      // not exposed to an extension without the "tabs" permission.

      // `windowId` defaults to the current window.
      EXPECT_EQ(result.FindInt("windowId"),
                ExtensionTabUtil::GetWindowId(browser_window_interface()));
      // `index` defaults to the end of the tab strip.
      EXPECT_EQ(result.FindInt("index"),
                GetTabListInterface()->GetTabCount() - 1);
      // `active` and the deprecated `selected` default to true.
      EXPECT_EQ(result.FindBool("active"), true);
      EXPECT_EQ(result.FindBool("selected"), true);
      EXPECT_EQ(result.FindBool("highlighted"), true);
      // `pinned` defaults to false.
      EXPECT_EQ(result.FindBool("pinned"), false);
      // `openerTabId` is absent, as the tab has no opener.
      EXPECT_FALSE(result.contains("openerTabId"));
      // Without `splitWithTabId` the tab is not in a split view
      // (SPLIT_VIEW_ID_NONE).
      EXPECT_EQ(result.FindInt("splitViewId"), -1);
    }

    // Remove the tab via tabs.remove(tabId).
    {
      auto function = base::MakeRefCounted<TabsRemoveFunction>();
      function->set_extension(extension);
      const std::string args = base::StringPrintf("[%d]", tab_id);

      EXPECT_TRUE(utils::RunFunction(function.get(), args, profile(),
                                     utils::FunctionMode::kNone));
    }
  }
}

// Regression test for crbug.com/427147470. Verifies that opening
// chrome-extension:// URLs using chrome.tabs.create() from non-extension
// contexts (e.g. WebUI pages) works as expected.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       CreateExtensionTabFromNonExtensionContext) {
  auto function = base::MakeRefCounted<TabsCreateFunction>();
  function->SetRenderFrameHost(GetTabListInterface()
                                   ->GetActiveTab()
                                   ->GetContents()
                                   ->GetPrimaryMainFrame());
  function->set_extension(nullptr);

  const Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII("../options_page"));
  ASSERT_TRUE(extension);
  GURL extension_url = extension->ResolveExtensionURL("options.html");

  const std::string args_with_extension_url =
      base::StringPrintf(R"([{ "url": "%s" }])", extension_url.spec());
  base::DictValue result =
      utils::ToDict(utils::RunFunctionAndReturnSingleResult(
          function.get(), args_with_extension_url, profile()));

  int tab_id = GetTabId(result);
  content::WebContents* created_tab = nullptr;
  ExtensionTabUtil::GetTabById(tab_id, profile(), /*include_incognito=*/false,
                               &created_tab);
  ASSERT_TRUE(created_tab);
  content::WaitForLoadStop(created_tab);
  EXPECT_EQ(created_tab->GetPrimaryMainFrame()->GetLastCommittedURL(),
            extension_url);
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       DefaultToIncognitoWhenItIsForcedAndNoArgs) {
  static const char kEmptyArgs[] = "[]";
  // Force Incognito mode.
  IncognitoModePrefs::SetAvailability(
      profile()->GetPrefs(), policy::IncognitoModeAvailability::kForced);
  // Run without an explicit "incognito" param.
  auto function = base::MakeRefCounted<WindowsCreateFunction>();
  scoped_refptr<const Extension> extension(ExtensionBuilder("Test").Build());
  function->set_extension(extension.get());
  base::DictValue result =
      utils::ToDict(utils::RunFunctionAndReturnSingleResult(
          function.get(), kEmptyArgs, profile(),
          api_test_utils::FunctionMode::kIncognito));

  // Make sure it is a new(different) window.
  EXPECT_NE(ExtensionTabUtil::GetWindowId(browser_window_interface()),
            GetWindowId(result));
  // ... and it is incognito.
  EXPECT_TRUE(api_test_utils::GetBoolean(result, "incognito"));

  // Now try creating a window from incognito window.
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  // Run without an explicit "incognito" param.
  function = base::MakeRefCounted<WindowsCreateFunction>();
  function->set_extension(extension.get());
  result = utils::ToDict(utils::RunFunctionAndReturnSingleResult(
      function.get(), kEmptyArgs, incognito_browser->GetProfile(),
      api_test_utils::FunctionMode::kIncognito));
  // Make sure it is a new(different) window.
  EXPECT_NE(ExtensionTabUtil::GetWindowId(incognito_browser),
            GetWindowId(result));
  // ... and it is incognito.
  EXPECT_TRUE(api_test_utils::GetBoolean(result, "incognito"));
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, QueryCurrentWindowTabs) {
  const size_t kExtraWindows = 3;
  for (size_t i = 0; i < kExtraWindows; ++i) {
    CreateBrowser(profile());
  }

  GURL url(url::kAboutBlankURL);
  ASSERT_TRUE(AddTabAtIndex(0, url, ui::PAGE_TRANSITION_LINK));
  int window_id = ExtensionTabUtil::GetWindowId(browser_window_interface());

  // Get tabs in the 'current' window called from non-focused browser.
  auto function = base::MakeRefCounted<TabsQueryFunction>();
  function->set_extension(ExtensionBuilder("Test").Build().get());

  base::ListValue result_tabs =
      utils::ToList(RunFunctionWithDispatcherDelegateAndReturnValue(
          function.get(), "[{\"currentWindow\":true}]",
          browser_window_interface()));

  // We should have one initial tab and one added tab.
  EXPECT_EQ(2u, result_tabs.size());
  for (const base::Value& result_tab : result_tabs) {
    EXPECT_EQ(window_id, GetTabWindowId(utils::ToDict(result_tab)));
  }

  // Get tabs NOT in the 'current' window called from non-focused browser.
  function = base::MakeRefCounted<TabsQueryFunction>();
  function->set_extension(ExtensionBuilder("Test").Build().get());
  result_tabs = utils::ToList(RunFunctionWithDispatcherDelegateAndReturnValue(
      function.get(), "[{\"currentWindow\":false}]",
      browser_window_interface()));

  // We should have one tab for each extra window.
  EXPECT_EQ(kExtraWindows, result_tabs.size());
  for (const base::Value& result_tab : result_tabs) {
    EXPECT_NE(window_id, GetTabWindowId(utils::ToDict(result_tab)));
  }
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, QueryAllTabsWithDevTools) {
  const size_t kNumWindows = 3;
  std::set<int> window_ids;
  window_ids.insert(ExtensionTabUtil::GetWindowId(browser_window_interface()));
  for (size_t i = 0; i < kNumWindows - 1; ++i) {
    BrowserWindowInterface* new_browser = CreateBrowser(profile());
    window_ids.insert(ExtensionTabUtil::GetWindowId(new_browser));
  }

  // Undocked DevTools window should not be accessible.
  DevToolsWindow* devtools = DevToolsWindowTesting::OpenDevToolsWindowSync(
      GetTabListInterface()->GetTab(0)->GetContents(), false /* is_docked */);

  // Get tabs in the 'current' window called from non-focused browser.
  auto function = base::MakeRefCounted<TabsQueryFunction>();
  function->set_extension(ExtensionBuilder("Test").Build().get());
  base::ListValue result_tabs(
      utils::ToList(utils::RunFunctionAndReturnSingleResult(
          function.get(), "[{}]", profile())));

  std::set<int> result_ids;
  // We should have one tab per browser except for DevTools.
  EXPECT_EQ(kNumWindows, result_tabs.size());
  for (const base::Value& result_tab : result_tabs) {
    result_ids.insert(GetTabWindowId(utils::ToDict(result_tab)));
  }
  EXPECT_EQ(window_ids, result_ids);

  DevToolsWindowTesting::CloseDevToolsWindowSync(devtools);
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, QueryTabGroups) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  GURL url(url::kAboutBlankURL);
  ASSERT_TRUE(AddTabAtIndex(0, url, ui::PAGE_TRANSITION_LINK));
  ASSERT_TRUE(AddTabAtIndex(0, url, ui::PAGE_TRANSITION_LINK));
  ASSERT_TRUE(AddTabAtIndex(0, url, ui::PAGE_TRANSITION_LINK));
  tab_groups::TabGroupId group_id =
      browser()->tab_strip_model()->AddToNewGroup({0, 1});

  auto function = base::MakeRefCounted<TabsQueryFunction>();
  function->set_extension(ExtensionBuilder("Test").Build().get());
  constexpr char kFormatQueryArgs[] = R"([{"groupId":%d}])";
  const std::string args = base::StringPrintf(
      kFormatQueryArgs, ExtensionTabUtil::GetGroupId(group_id));
  base::ListValue result(utils::ToList(utils::RunFunctionAndReturnSingleResult(
      function.get(), args, profile())));

  EXPECT_EQ(2u, result.size());
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, DontCreateTabInClosingPopupWindow) {
  // Test creates new popup window, closes it right away and then tries to open
  // a new tab in it. Tab should not be opened in the popup window, but in a
  // tabbed browser window.
  BrowserWindowInterface* popup_browser = CreateBrowserWindow(
      BrowserWindowCreateParams(BrowserWindowInterface::TYPE_POPUP, profile(),
                                /*from_user_gesture=*/true));
  int window_id = ExtensionTabUtil::GetWindowId(popup_browser);
  chrome::CloseWindow(popup_browser);

  auto create_tab_function = base::MakeRefCounted<TabsCreateFunction>();
  create_tab_function->set_extension(ExtensionBuilder("Test").Build().get());
  // Without a callback the function will not generate a result.
  create_tab_function->set_has_callback(true);

  static const char kNewBlankTabArgs[] =
      "[{\"url\": \"about:blank\", \"windowId\": %u}]";

  const base::DictValue result =
      utils::ToDict(utils::RunFunctionAndReturnSingleResult(
          create_tab_function.get(),
          base::StringPrintf(kNewBlankTabArgs, window_id), profile()));

  EXPECT_NE(window_id, GetTabWindowId(result));
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, UpdateDevToolsWindow) {
  DevToolsWindow* devtools = DevToolsWindowTesting::OpenDevToolsWindowSync(
      GetTabListInterface()->GetTab(0)->GetContents(), false /* is_docked */);

  auto get_function = base::MakeRefCounted<WindowsGetFunction>();
  scoped_refptr<const Extension> extension(
      ExtensionBuilder("Test").Build().get());
  get_function->set_extension(extension.get());
  base::DictValue result =
      utils::ToDict(utils::RunFunctionAndReturnSingleResult(
          get_function.get(),
          base::StringPrintf(
              "[%u, {\"windowTypes\": [\"devtools\"]}]",
              ExtensionTabUtil::GetWindowId(
                  DevToolsWindowTesting::Get(devtools)->browser())),
          profile()));

  // Verify the updating width/height works.
  int32_t new_width = api_test_utils::GetInteger(result, "width") - 50;
  int32_t new_height = api_test_utils::GetInteger(result, "height") - 50;

  auto update_function = base::MakeRefCounted<WindowsUpdateFunction>();
  result = utils::ToDict(utils::RunFunctionAndReturnSingleResult(
      update_function.get(),
      base::StringPrintf("[%u, {\"width\": %d, \"height\": %d}]",
                         ExtensionTabUtil::GetWindowId(
                             DevToolsWindowTesting::Get(devtools)->browser()),
                         new_width, new_height),
      profile()));

  EXPECT_EQ(new_width, api_test_utils::GetInteger(result, "width"));
  EXPECT_EQ(new_height, api_test_utils::GetInteger(result, "height"));

  DevToolsWindowTesting::CloseDevToolsWindowSync(devtools);
}

struct ExtensionWindowCreateIwaParam {
  std::string test_name;
  bool want_success;
  std::string args;
};

class ExtensionIwaTestBase : public InProcessBrowserTest {
 public:
  ExtensionIwaTestBase() {
    scoped_feature_list_.InitAndEnableFeature(features::kIsolatedWebApps);
    set_open_about_blank_on_browser_launch(false);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();

    web_app::test::WaitUntilReady(
        web_app::WebAppProvider::GetForTest(profile()));
    ASSERT_TRUE(scoped_temp_dir_.CreateUniqueTempDir());
  }

  void SetUpDefaultCommandLine(base::CommandLine* command_line) override {
    InProcessBrowserTest::SetUpDefaultCommandLine(command_line);
    // Suppress "Welcome to Google Chrome" window
    command_line->AppendSwitch(switches::kNoFirstRun);
    command_line->AppendSwitch(switches::kNoStartupWindow);
    command_line->AppendSwitch(switches::kKeepAliveForTest);
  }

  void TearDownOnMainThread() override {
    if (GlobalBrowserCollection::GetInstance()->IsEmpty()) {
      // Tests crash during teardown if no browser has opened combined with the
      // command line switches above. Open a browser to avoid the crash.
      CreateBrowser(profile());
    }
    InProcessBrowserTest::TearDownOnMainThread();
  }

  Profile* profile() {
    // We cannot use `profile()` here, because `browser()` is
    // `nullptr` due to the command line switches above.
    return profile_util::GetLastUsedProfile();
  }

 protected:
  web_app::IsolatedWebAppUrlInfo InstallAndTrustBundle() {
    auto bundle = web_app::IsolatedWebAppBuilder(web_app::ManifestBuilder())
                      .AddHtml("/", "Hello extensions!")
                      .BuildBundle(web_app::test::GetDefaultEd25519KeyPair());
    return bundle->InstallChecked(profile());
  }

  BrowserWindowInterface* OpenIwa(
      const web_app::IsolatedWebAppUrlInfo& url_info) {
    scoped_refptr<const Extension> extension =
        ExtensionBuilder("IwaOpenerExtension").Build();
    auto function = base::MakeRefCounted<WindowsCreateFunction>();
    function->set_extension(extension);

    std::string args = base::StringPrintf(
        R"([{"url": "%s"}])", url_info.origin().GetURL().spec().c_str());

    bool result = api_test_utils::RunFunction(
        function.get(), args, profile(), api_test_utils::FunctionMode::kNone);
    EXPECT_TRUE(result) << function->GetError();

    BrowserWindowInterface* iwa_browser =
        GetLastActiveBrowserWindowInterfaceWithAnyProfile();
    EXPECT_TRUE(iwa_browser);
    return iwa_browser;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  web_app::OsIntegrationManager::ScopedSuppressForTesting os_hooks_suppress_;
  base::ScopedTempDir scoped_temp_dir_;
};

// Test that `windows.create` functions correctly for Isolated Web Apps.
class ExtensionWindowCreateIwaTest
    : public ExtensionIwaTestBase,
      public testing::WithParamInterface<ExtensionWindowCreateIwaParam> {
 public:
  ExtensionWindowCreateIwaTest() = default;
};

IN_PROC_BROWSER_TEST_P(ExtensionWindowCreateIwaTest, CreateWindowForIwa) {
  auto url_info = InstallAndTrustBundle();

  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 0ul);

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("ExtensionWindowCreateIwaTest").Build();
  auto function = base::MakeRefCounted<WindowsCreateFunction>();
  function->set_extension(extension);
  bool result =
      api_test_utils::RunFunction(function.get(), GetParam().args, profile(),
                                  api_test_utils::FunctionMode::kNone);
  if (GetParam().want_success) {
    EXPECT_TRUE(result) << function->GetError();

    // A single browser for the IWA should now be open.
    ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1ul);
    BrowserWindowInterface* iwa_browser =
        GetLastActiveBrowserWindowInterfaceWithAnyProfile();
    ASSERT_TRUE(iwa_browser);
    TabListInterface* tab_list = TabListInterface::From(iwa_browser);
    ASSERT_EQ(tab_list->GetTabCount(), 1);

    auto* web_contents = tab_list->GetActiveTab()->GetContents();
    content::WaitForLoadStop(web_contents);
    EXPECT_EQ(web_contents->GetURL(), url_info.origin().GetURL());

    static constexpr std::string_view kLaunchQueueScript = R"(
      new Promise(async (resolve) => {
        window.launchQueue.setConsumer(launchParams => {
          resolve(launchParams.targetURL);
        });
      });
    )";

    EXPECT_EQ(content::EvalJs(web_contents, kLaunchQueueScript),
              url_info.origin().GetURL().Resolve("/index.html"));
  } else {
    EXPECT_FALSE(result);
    // No browser should have opened.
    EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 0ul);
  }
}

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    ExtensionWindowCreateIwaTest,
    testing::Values(
        ExtensionWindowCreateIwaParam{.test_name = "iwa_and_https",
                                      .want_success = false,
                                      .args = R"([{
            "url": [
              "isolated-app://4tkrnsmftl4ggvvdkfth3piainqragus2qbhf7rlz2a3wo3rh4wqaaic/index.html",
              "https://example.com"
            ]
          }])"},
        ExtensionWindowCreateIwaParam{.test_name = "https_and_iwa_and_https",
                                      .want_success = false,
                                      .args = R"([{
            "url": [
              "https://example.com",
              "isolated-app://4tkrnsmftl4ggvvdkfth3piainqragus2qbhf7rlz2a3wo3rh4wqaaic/index.html",
              "https://example.com"
            ]
          }])"},
        // If we ever support tabbed IWAs, then this test must be updated to
        // `.want_success true`.
        ExtensionWindowCreateIwaParam{.test_name = "iwa_and_iwa",
                                      .want_success = false,
                                      .args = R"([{
            "url": [
              "isolated-app://4tkrnsmftl4ggvvdkfth3piainqragus2qbhf7rlz2a3wo3rh4wqaaic/index.html",
              "isolated-app://4tkrnsmftl4ggvvdkfth3piainqragus2qbhf7rlz2a3wo3rh4wqaaic/index.html"
            ]
          }])"},
        ExtensionWindowCreateIwaParam{.test_name = "iwa_and_different_iwa",
                                      .want_success = false,
                                      .args = R"([{
            "url": [
              "isolated-app://4tkrnsmftl4ggvvdkfth3piainqragus2qbhf7rlz2a3wo3rh4wqaaic/index.html",
              "isolated-app://5dp4lo5h6tpc4vuokowxmlqs5gpbainu2nqvuddccx5mqsnje7fqaaic/index.html"
            ]
          }])"},
        ExtensionWindowCreateIwaParam{.test_name = "invalid_iwa_url",
                                      .want_success = false,
                                      .args = R"([{
            "url": [
              "isolated-app://invalid-iwa-url"
            ]
          }])"},
        // If we ever support tabbed IWAs, this test must be updated: If `tabId`
        // refers to the tab of the same IWA origin that is specified in `url`,
        // it should be allowed.
        ExtensionWindowCreateIwaParam{.test_name = "iwa_and_tab_id",
                                      .want_success = false,
                                      .args = R"([{
            "url":
            "isolated-app://4tkrnsmftl4ggvvdkfth3piainqragus2qbhf7rlz2a3wo3rh4wqaaic/index.html",
            "tabId": 1
          }])"},
        ExtensionWindowCreateIwaParam{.test_name = "iwa",
                                      .want_success = true,
                                      .args = R"([{
            "url": "isolated-app://4tkrnsmftl4ggvvdkfth3piainqragus2qbhf7rlz2a3wo3rh4wqaaic/index.html",
          }])"}),
    [](const testing::TestParamInfo<ExtensionWindowCreateIwaTest::ParamType>&
           info) { return info.param.test_name; });

using ExtensionApiTabsIwaMoveTest = ExtensionIwaTestBase;

using ExtensionApiTabsIwaNavigateTest = ExtensionIwaTestBase;
using ExtensionApiTabsIwaDuplicateTest = ExtensionIwaTestBase;

// `tabs.create` does not support `isolated-app:` URLs, even when targeting an
// existing IWA window. `windows.create` is the supported entry point and
// always opens IWAs at their `start_url`.
IN_PROC_BROWSER_TEST_F(ExtensionApiTabsIwaNavigateTest,
                       TabsCreateRejectsIwaUrl) {
  auto url_info = InstallAndTrustBundle();
  BrowserWindowInterface* iwa_browser = OpenIwa(url_info);
  int iwa_window_id = ExtensionTabUtil::GetWindowId(iwa_browser);

  TabListInterface* iwa_tab_list = TabListInterface::From(iwa_browser);
  ASSERT_EQ(iwa_tab_list->GetTabCount(), 1);
  auto* iwa_web_contents = iwa_tab_list->GetActiveTab()->GetContents();
  content::WaitForLoadStop(iwa_web_contents);

  GURL deep_url = url_info.origin().GetURL().Resolve("/deep/page.html");
  std::string args = base::StringPrintf(R"([{"url": "%s", "windowId": %d}])",
                                        deep_url.spec().c_str(), iwa_window_id);

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("ExtensionApiTabsIwaNavigateTest").Build();
  auto function = base::MakeRefCounted<TabsCreateFunction>();
  function->set_extension(extension);

  std::string error = api_test_utils::RunFunctionAndReturnError(
      function.get(), args, profile());
  EXPECT_EQ(error,
            "URLs with the 'isolated-app:' scheme cannot be opened with "
            "tabs.create. Use windows.create instead.");

  // Only the original IWA window remains, still showing the start URL.
  ASSERT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1ul);
  ASSERT_EQ(iwa_tab_list->GetTabCount(), 1);
  EXPECT_EQ(iwa_web_contents->GetLastCommittedURL(),
            url_info.origin().GetURL());
}

// `tabs.update` cannot be used to navigate any tab (IWA or otherwise) to an
// `isolated-app:` URL; IWA navigations are only supported via the launch entry
// point used by `windows.create`.
IN_PROC_BROWSER_TEST_F(ExtensionApiTabsIwaNavigateTest,
                       TabsUpdateRejectsIwaUrl) {
  auto url_info = InstallAndTrustBundle();
  BrowserWindowInterface* iwa_browser = OpenIwa(url_info);

  TabListInterface* iwa_tab_list = TabListInterface::From(iwa_browser);
  ASSERT_EQ(iwa_tab_list->GetTabCount(), 1);
  auto* iwa_web_contents = iwa_tab_list->GetActiveTab()->GetContents();
  content::WaitForLoadStop(iwa_web_contents);
  int iwa_tab_id = ExtensionTabUtil::GetTabId(iwa_web_contents);

  GURL deep_url = url_info.origin().GetURL().Resolve("/deep/page.html");
  std::string args = base::StringPrintf(R"([%d, {"url": "%s"}])", iwa_tab_id,
                                        deep_url.spec().c_str());

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("ExtensionApiTabsIwaNavigateTest").Build();
  auto function = base::MakeRefCounted<TabsUpdateFunction>();
  function->set_extension(extension);

  std::string error = api_test_utils::RunFunctionAndReturnError(
      function.get(), args, profile());
  EXPECT_EQ(error,
            "Cannot navigate to a URL with the 'isolated-app:' scheme via "
            "tabs.update. Use windows.create instead.");

  // The IWA tab is still at its start URL.
  EXPECT_EQ(iwa_web_contents->GetLastCommittedURL(),
            url_info.origin().GetURL());
}

IN_PROC_BROWSER_TEST_F(ExtensionApiTabsIwaMoveTest, CannotMoveIwaTab) {
  auto url_info = InstallAndTrustBundle();
  BrowserWindowInterface* iwa_browser = OpenIwa(url_info);

  TabListInterface* iwa_tab_list = TabListInterface::From(iwa_browser);
  ASSERT_EQ(iwa_tab_list->GetTabCount(), 1);
  int iwa_tab_id =
      ExtensionTabUtil::GetTabId(iwa_tab_list->GetTab(0)->GetContents());

  BrowserWindowInterface* normal_browser = CreateBrowser(profile());
  int target_window_id = ExtensionTabUtil::GetWindowId(normal_browser);

  auto function = base::MakeRefCounted<TabsMoveFunction>();

  std::string args = base::StringPrintf(
      R"([%d, {"windowId": %d, "index": -1}])", iwa_tab_id, target_window_id);

  std::string error = api_test_utils::RunFunctionAndReturnError(
      function.get(), args, profile());

  EXPECT_EQ(error, "The tab of an Isolated Web App cannot be moved.");
}

IN_PROC_BROWSER_TEST_F(ExtensionApiTabsIwaMoveTest,
                       CannotGroupIwaTabToOtherWindow) {
  auto url_info = InstallAndTrustBundle();
  BrowserWindowInterface* iwa_browser = OpenIwa(url_info);

  TabListInterface* iwa_tab_list = TabListInterface::From(iwa_browser);
  ASSERT_EQ(iwa_tab_list->GetTabCount(), 1);
  int iwa_tab_id =
      ExtensionTabUtil::GetTabId(iwa_tab_list->GetTab(0)->GetContents());

  BrowserWindowInterface* normal_browser = CreateBrowser(profile());
  int target_window_id = ExtensionTabUtil::GetWindowId(normal_browser);

  auto function = base::MakeRefCounted<TabsGroupFunction>();

  std::string args = base::StringPrintf(
      R"([{"tabIds": [%d], "createProperties": {"windowId": %d}}])", iwa_tab_id,
      target_window_id);

  std::string error = api_test_utils::RunFunctionAndReturnError(
      function.get(), args, profile());

  EXPECT_EQ(error, "The tab of an Isolated Web App cannot be moved.");
}

// Tests that duplicating an IWA tab via the chrome.tabs.duplicate Extension API
// is disallowed.
IN_PROC_BROWSER_TEST_F(ExtensionApiTabsIwaDuplicateTest,
                       DuplicateTabDisallowed) {
  web_app::IsolatedWebAppUrlInfo url_info = InstallAndTrustBundle();
  BrowserWindowInterface* iwa_browser = OpenIwa(url_info);
  ASSERT_TRUE(iwa_browser);

  TabListInterface* iwa_tab_list = TabListInterface::From(iwa_browser);
  ASSERT_EQ(iwa_tab_list->GetTabCount(), 1);
  auto* iwa_web_contents = iwa_tab_list->GetActiveTab()->GetContents();
  content::WaitForLoadStop(iwa_web_contents);
  int iwa_tab_id = ExtensionTabUtil::GetTabId(iwa_web_contents);

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("ExtensionApiTabsIwaDuplicateTest")
          .AddAPIPermission("tabs")
          .Build();

  auto function = base::MakeRefCounted<TabsDuplicateFunction>();
  function->set_extension(extension);

  std::string args = base::StringPrintf("[%d]", iwa_tab_id);
  std::string error = api_test_utils::RunFunctionAndReturnError(
      function.get(), args, profile());

  EXPECT_EQ(error, "The tab of an Isolated Web App cannot be duplicated.");
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, DuplicateTab) {
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          GURL(url::kAboutBlankURL),
          ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui::PAGE_TRANSITION_LINK);
  content::WebContents* web_contents =
      browser()->OpenURL(params, /*navigation_handle_callback=*/{});
  int tab_id = ExtensionTabUtil::GetTabId(web_contents);
  int window_id = ExtensionTabUtil::GetWindowIdOfTab(web_contents);
  int tab_index = -1;
  TabStripModel* tab_strip;
  ExtensionTabUtil::GetTabStripModel(web_contents, &tab_strip, &tab_index);

  auto duplicate_tab_function = base::MakeRefCounted<TabsDuplicateFunction>();
  scoped_refptr<const Extension> empty_tab_extension =
      ExtensionBuilder("Test").AddAPIPermission("tabs").Build();
  duplicate_tab_function->set_extension(empty_tab_extension.get());
  duplicate_tab_function->set_has_callback(true);

  const base::DictValue duplicate_result =
      utils::ToDict(utils::RunFunctionAndReturnSingleResult(
          duplicate_tab_function.get(), base::StringPrintf("[%u]", tab_id),
          profile()));

  int duplicate_tab_id = GetTabId(duplicate_result);
  int duplicate_tab_window_id = GetTabWindowId(duplicate_result);
  int duplicate_tab_index =
      api_test_utils::GetInteger(duplicate_result, "index");
  // Duplicate tab id should be different from the original tab id.
  EXPECT_NE(tab_id, duplicate_tab_id);
  EXPECT_EQ(window_id, duplicate_tab_window_id);
  EXPECT_EQ(tab_index + 1, duplicate_tab_index);
  // The test empty tab extension has tabs permissions, therefore
  // |duplicate_result| should contain url, pendingUrl, title or faviconUrl
  // in the function result.
  EXPECT_TRUE(HasAnyPrivacySensitiveFields(duplicate_result));
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, DuplicateTabNoPermission) {
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          GURL(url::kAboutBlankURL),
          ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui::PAGE_TRANSITION_LINK);
  content::WebContents* web_contents =
      browser()->OpenURL(params, /*navigation_handle_callback=*/{});
  int tab_id = ExtensionTabUtil::GetTabId(web_contents);
  int window_id = ExtensionTabUtil::GetWindowIdOfTab(web_contents);
  int tab_index = -1;
  TabStripModel* tab_strip;
  ExtensionTabUtil::GetTabStripModel(web_contents, &tab_strip, &tab_index);

  auto duplicate_tab_function = base::MakeRefCounted<TabsDuplicateFunction>();
  scoped_refptr<const Extension> empty_extension(
      ExtensionBuilder("Test").Build());
  duplicate_tab_function->set_extension(empty_extension.get());
  duplicate_tab_function->set_has_callback(true);

  const base::DictValue duplicate_result =
      utils::ToDict(utils::RunFunctionAndReturnSingleResult(
          duplicate_tab_function.get(), base::StringPrintf("[%u]", tab_id),
          profile()));

  int duplicate_tab_id = GetTabId(duplicate_result);
  int duplicate_tab_window_id = GetTabWindowId(duplicate_result);
  int duplicate_tab_index =
      api_test_utils::GetInteger(duplicate_result, "index");
  // Duplicate tab id should be different from the original tab id.
  EXPECT_NE(tab_id, duplicate_tab_id);
  EXPECT_EQ(window_id, duplicate_tab_window_id);
  EXPECT_EQ(tab_index + 1, duplicate_tab_index);
  // The test empty extension has no permissions, therefore |duplicate_result|
  // should not contain url, pendingUrl, title and faviconUrl in the function
  // result.
  EXPECT_FALSE(HasAnyPrivacySensitiveFields(duplicate_result));
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, NoTabsEventOnDevTools) {
  extensions::ResultCatcher catcher;
  ExtensionTestMessageListener listener("ready", ReplyBehavior::kWillReply);
  ASSERT_TRUE(LoadExtension(test_data_dir_.AppendASCII("tabs/no_events")));
  ASSERT_TRUE(listener.WaitUntilSatisfied());

  DevToolsWindow* devtools = DevToolsWindowTesting::OpenDevToolsWindowSync(
      GetTabListInterface()->GetTab(0)->GetContents(), false /* is_docked */);

  listener.Reply("stop");

  ASSERT_TRUE(catcher.GetNextResult());

  DevToolsWindowTesting::CloseDevToolsWindowSync(devtools);
}

#if BUILDFLAG(ENABLE_PLATFORM_APPS)

IN_PROC_BROWSER_TEST_F(ExtensionTabsTestWithApps, NoTabsAppWindow) {
  extensions::ResultCatcher catcher;
  ExtensionTestMessageListener listener("ready", ReplyBehavior::kWillReply);
  ASSERT_TRUE(
      LoadExtension(test_data_dir_.AppendASCII("api_test/tabs/no_events")));
  ASSERT_TRUE(listener.WaitUntilSatisfied());

  AppWindow* app_window = CreateTestAppWindow(
      "{\"outerBounds\": "
      "{\"width\": 300, \"height\": 300,"
      " \"minWidth\": 200, \"minHeight\": 200,"
      " \"maxWidth\": 400, \"maxHeight\": 400}}");

  listener.Reply("stop");

  ASSERT_TRUE(catcher.GetNextResult());

  CloseAppWindow(app_window);
}

// Verifies that tabs.move() into a Chrome App window, whose WindowController
// has no BrowserWindowInterface, fails gracefully instead of crashing.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTestWithApps, CannotMoveTabToAppWindow) {
  content::WebContents* web_contents =
      GetTabListInterface()->GetTab(0)->GetContents();
  int tab_id = ExtensionTabUtil::GetTabId(web_contents);

  std::string error = RunFunctionTargetingAppWindow(
      base::MakeRefCounted<TabsMoveFunction>(),
      base::StringPrintf(R"([%d, {"windowId": $1, "index": 0}])", tab_id));
  EXPECT_EQ(ExtensionTabUtil::kCanOnlyMoveTabsWithinNormalWindowsError, error);

  // The tab should not have moved.
  EXPECT_EQ(web_contents, GetTabListInterface()->GetTab(0)->GetContents());
}

// Verifies that tabs.create() targeting a Chrome App window, whose
// WindowController has no BrowserWindowInterface, returns
// kTabStripNotEditableError instead of an empty error string.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTestWithApps, CannotCreateTabInAppWindow) {
  std::string error = RunFunctionTargetingAppWindow(
      base::MakeRefCounted<TabsCreateFunction>(), R"([{"windowId": $1}])");
  EXPECT_EQ(ExtensionTabUtil::kTabStripNotEditableError, error);
}

// Verifies that tabs.highlight() targeting a Chrome App window, whose
// WindowController has no BrowserWindowInterface, returns
// kTabStripNotEditableError instead of crashing on a null dereference.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTestWithApps,
                       CannotHighlightTabsInAppWindow) {
  std::string error = RunFunctionTargetingAppWindow(
      base::MakeRefCounted<TabsHighlightFunction>(),
      R"([{"windowId": $1, "tabs": 0}])");
  EXPECT_EQ(ExtensionTabUtil::kTabStripNotEditableError, error);
}

// Verifies that tabs.query() excludes Chrome App windows even when queried by
// an owning extension (e.g. an allowlisted IME extension).
IN_PROC_BROWSER_TEST_F(ExtensionTabsTestWithApps,
                       TabsQueryExcludesAppWindowForOwningExtension) {
  AppWindow* app_window = CreateTestAppWindow("{}");
  const Extension* app = app_window->GetExtension();
  ASSERT_TRUE(app);
  const int app_window_id = app_window->session_id().id();

  // Build a regular extension sharing the app's ID (modeling an allowlisted
  // extension that owns an AppWindow, unlike a platform app for which browser
  // windows are also hidden).
  scoped_refptr<const Extension> owning_extension =
      ExtensionBuilder("OwningExtension").SetID(app->id()).Build();
  ASSERT_FALSE(owning_extension->is_platform_app());

  WindowController* app_window_controller =
      ExtensionTabUtil::GetControllerInProfileWithId(
          profile(), app_window_id, /*also_match_incognito_profile=*/false,
          /*error_message=*/nullptr);
  ASSERT_TRUE(app_window_controller);
  EXPECT_FALSE(app_window_controller->IsVisibleToTabsAPIForExtension(
      owning_extension.get(), /*include_dev_tools_windows=*/false));

  for (const Extension* caller : {owning_extension.get(), app}) {
    auto targeted_query = base::MakeRefCounted<TabsQueryFunction>();
    targeted_query->set_extension(caller);
    base::ListValue targeted_tabs =
        utils::ToList(utils::RunFunctionAndReturnSingleResult(
            targeted_query.get(),
            base::StringPrintf(R"([{"windowId": %d}])", app_window_id),
            profile()));
    EXPECT_TRUE(targeted_tabs.empty());
  }

  auto all_tabs_query = base::MakeRefCounted<TabsQueryFunction>();
  all_tabs_query->set_extension(owning_extension.get());
  base::ListValue all_tabs =
      utils::ToList(utils::RunFunctionAndReturnSingleResult(
          all_tabs_query.get(), R"([{}])", profile()));
  EXPECT_EQ(static_cast<size_t>(GetTabListInterface()->GetTabCount()),
            all_tabs.size());
  for (const base::Value& tab_val : all_tabs) {
    EXPECT_NE(api::tabs::TAB_ID_NONE, GetTabId(tab_val.GetDict()));
    EXPECT_NE(app_window_id, GetTabWindowId(tab_val.GetDict()));
  }

  CloseAppWindow(app_window);
}

// Verifies that tabs.captureVisibleTab() targeting a Chrome App window, whose
// WindowController exposes no active tab, returns an active-web-contents error.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTestWithApps,
                       CannotCaptureVisibleTabInAppWindow) {
  std::string error = RunFunctionTargetingAppWindow(
      base::MakeRefCounted<TabsCaptureVisibleTabFunction>(), R"([$1])");
  EXPECT_EQ("No active web contents to capture", error);
}

// Verifies that tabs.getSelected() targeting a Chrome App window, whose
// WindowController exposes no active tab, returns kNoSelectedTabError.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTestWithApps,
                       CannotGetSelectedTabInAppWindow) {
  std::string error = RunFunctionTargetingAppWindow(
      base::MakeRefCounted<TabsGetSelectedFunction>(), R"([$1])");
  EXPECT_EQ(tabs_constants::kNoSelectedTabError, error);
}

// Crashes on Mac/Win only.  http://crbug.com/40514319
#if BUILDFLAG(IS_MAC)
#define MAYBE_FilteredEvents DISABLED_FilteredEvents
#else
#define MAYBE_FilteredEvents FilteredEvents
#endif

IN_PROC_BROWSER_TEST_F(ExtensionTabsTestWithApps, MAYBE_FilteredEvents) {
  extensions::ResultCatcher catcher;
  ExtensionTestMessageListener listener("ready", ReplyBehavior::kWillReply);
  ASSERT_TRUE(
      LoadExtension(test_data_dir_.AppendASCII("api_test/windows/events")));
  ASSERT_TRUE(listener.WaitUntilSatisfied());

  AppWindow* app_window = CreateTestAppWindow(
      "{\"outerBounds\": "
      "{\"width\": 300, \"height\": 300,"
      " \"minWidth\": 200, \"minHeight\": 200,"
      " \"maxWidth\": 400, \"maxHeight\": 400}}");

  BrowserWindowInterface* browser_window = CreateBrowserWindowForTesting(
      BrowserWindowCreateParams(profile(), /*from_user_gesture=*/true));
  AddBlankTabAndShow(browser_window);

  DevToolsWindow* devtools_window =
      DevToolsWindowTesting::OpenDevToolsWindowSync(
          TabListInterface::From(browser_window_interface())
              ->GetTab(0)
              ->GetContents(),
          false /* is_docked */);

  chrome::CloseWindow(browser_window);
  DevToolsWindowTesting::CloseDevToolsWindowSync(devtools_window);
  CloseAppWindow(app_window);

  // TODO(llandwerlin): It seems creating an app window on MacOSX
  // won't create an activation event whereas it does on all other
  // platform. Disable focus event tests for now.
#if BUILDFLAG(IS_MAC)
  listener.Reply("");
#else
  listener.Reply("focus");
#endif

  ASSERT_TRUE(catcher.GetNextResult());
}

#endif  // BUILDFLAG(ENABLE_PLATFORM_APPS)

#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

// Tests that non-validation failure in tabs.executeScript results in error, and
// not bad_message.
// Regression test for https://crbug.com/40482984.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, ExecuteScriptNoTabIsNonFatalError) {
  scoped_refptr<const Extension> extension_with_tabs_permission =
      ExtensionBuilder("Test")
          .AddAPIPermission("tabs")
          .AddHostPermission("*://*/*")
          .Build();
  auto function = base::MakeRefCounted<TabsExecuteScriptFunction>();
  function->set_extension(extension_with_tabs_permission.get());
  const char* kArgs = R"(["", {"code": ""}])";

  // Use another profile: `profile()` already has a browser window set up as
  // part of a browser test so executing the "script" would succeed instead of
  // failing as the test intends.
  auto* second_profile = profile()->GetOffTheRecordProfile(
      Profile::OTRProfileID::CreateUniqueForTesting(),
      /*create_if_needed=*/true);

  std::string error = utils::RunFunctionAndReturnError(
      function.get(), kArgs, second_profile, utils::FunctionMode::kNone);
  EXPECT_EQ(ExtensionTabUtil::kNoCurrentWindowError, error);
}

#if BUILDFLAG(ENABLE_EXTENSIONS)

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, ExecuteScriptOnDevTools) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("Test").AddAPIPermission("tabs").Build();

  DevToolsWindow* devtools = DevToolsWindowTesting::OpenDevToolsWindowSync(
      GetTabListInterface()->GetTab(0)->GetContents(), false /* is_docked */);

  auto function = base::MakeRefCounted<TabsExecuteScriptFunction>();
  function->set_extension(extension.get());

  EXPECT_TRUE(base::MatchPattern(
      utils::RunFunctionAndReturnError(
          function.get(),
          base::StringPrintf("[%u, {\"code\": \"true\"}]",
                             api::windows::WINDOW_ID_CURRENT),
          DevToolsWindowTesting::Get(devtools)->browser()->GetProfile()),
      manifest_errors::kCannotAccessPageWithUrl));

  DevToolsWindowTesting::CloseDevToolsWindowSync(devtools);
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, DiscardedProperty) {
  ASSERT_TRUE(g_browser_process && g_browser_process->GetTabManager());
  resource_coordinator::TabManager* tab_manager =
      g_browser_process->GetTabManager();

  // To avoid flakes when focus changes, set the active tab strip model
  // explicitly.
  auto focused_tab_strip_model_override =
      resource_coordinator::GetTabLifecycleUnitSource()
          ->SetFocusedTabStripModelForTesting(browser()->tab_strip_model());

  // Create two additional tabs and wait for them to finish loading.
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          GURL(url::kAboutBlankURL),
          ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
          ui::PAGE_TRANSITION_LINK);
  content::WebContents* web_contents_a =
      browser()->OpenURL(params, /*navigation_handle_callback=*/{});
  ASSERT_TRUE(web_contents_a);
  content::WaitForLoadStop(web_contents_a);

  content::WebContents* web_contents_b =
      browser()->OpenURL(params, /*navigation_handle_callback=*/{});
  ASSERT_TRUE(web_contents_b);
  content::WaitForLoadStop(web_contents_b);

  // Set up query function with an extension.
  scoped_refptr<const Extension> extension = ExtensionBuilder("Test").Build();

  // Get non-discarded tabs.
  {
    base::ListValue result(
        RunQueryFunction(extension.get(), "[{\"discarded\": false}]"));

    // The two created plus the default tab.
    EXPECT_EQ(3u, result.size());
  }

  // Get discarded tabs.
  {
    base::ListValue result(
        RunQueryFunction(extension.get(), "[{\"discarded\": true}]"));
    EXPECT_EQ(0u, result.size());
  }

  TabListInterface* tab_list =
      TabListInterface::From(browser_window_interface());

  // Creates Tab object to ensure the property is correct for the extension.
  api::tabs::Tab tab_object_a = ExtensionTabUtil::CreateTabObject(
      web_contents_a, kDontScrubBehavior, nullptr, tab_list, 0);
  EXPECT_FALSE(tab_object_a.discarded);

  // Discards one tab.
  EXPECT_TRUE(tab_manager->DiscardTabByExtension(web_contents_a));
  web_contents_a = GetTabListInterface()->GetTab(1)->GetContents();

  // Make sure the property is changed accordingly after discarding the tab.
  tab_object_a = ExtensionTabUtil::CreateTabObject(
      web_contents_a, kDontScrubBehavior, nullptr, tab_list, 0);
  EXPECT_TRUE(tab_object_a.discarded);

  // Get non-discarded tabs after discarding one tab.
  {
    base::ListValue result(
        RunQueryFunction(extension.get(), "[{\"discarded\": false}]"));
    EXPECT_EQ(2u, result.size());
  }

  // Get discarded tabs after discarding one tab.
  {
    base::ListValue result(
        RunQueryFunction(extension.get(), "[{\"discarded\": true}]"));
    EXPECT_EQ(1u, result.size());

    // Make sure the returned tab is the correct one.
    int tab_id_a = ExtensionTabUtil::GetTabId(web_contents_a);

    ASSERT_TRUE(result[0].is_dict());
    std::optional<int> id = result[0].GetDict().FindInt(extension_misc::kId);
    ASSERT_TRUE(id);

    EXPECT_EQ(tab_id_a, *id);
  }

  // Discards another created tab.
  EXPECT_TRUE(tab_manager->DiscardTabByExtension(web_contents_b));

  // Get non-discarded tabs after discarding two created tabs.
  {
    base::ListValue result(
        RunQueryFunction(extension.get(), "[{\"discarded\": false}]"));
    ASSERT_EQ(1u, result.size());

    // Make sure the returned tab is the correct one.
    int tab_id_c = ExtensionTabUtil::GetTabId(
        GetTabListInterface()->GetTab(0)->GetContents());

    ASSERT_TRUE(result[0].is_dict());
    std::optional<int> id = result[0].GetDict().FindInt(extension_misc::kId);
    ASSERT_TRUE(id);

    EXPECT_EQ(tab_id_c, *id);
  }

  // Get discarded tabs after discarding two created tabs.
  {
    base::ListValue result(
        RunQueryFunction(extension.get(), "[{\"discarded\": true}]"));
    EXPECT_EQ(2u, result.size());
  }

  // Activate the first created tab and wait for its reload to complete so its
  // discarded state deterministically updates to false.
  browser()->tab_strip_model()->ActivateTabAt(1);
  content::WaitForLoadStop(
      browser()->tab_strip_model()->GetActiveWebContents());

  // Get non-discarded tabs after activating a discarded tab.
  {
    base::ListValue result(
        RunQueryFunction(extension.get(), "[{\"discarded\": false}]"));
    EXPECT_EQ(2u, result.size());
  }

  // Get discarded tabs after activating a discarded tab.
  {
    base::ListValue result(
        RunQueryFunction(extension.get(), "[{\"discarded\": true}]"));
    EXPECT_EQ(1u, result.size());
  }
}

#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

// Tests chrome.tabs.discard(tabId).
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, DiscardWithId) {
  // Create an additional tab and navigate to `url::kAboutBlankURL`.
  GetTabListInterface()->OpenTab(GURL(url::kAboutBlankURL), -1);
  content::WebContents* web_contents =
      GetTabListInterface()->GetTab(1)->GetContents();
  content::WaitForLoadStop(web_contents);
  EXPECT_FALSE(web_contents->WasDiscarded());

  // Activate the first tab since the second one will be discarded and active
  // tabs cannot be discarded on Android.
  GetTabListInterface()->ActivateTab(
      GetTabListInterface()->GetTab(0)->GetHandle());

  // Set up the function with an extension.
  scoped_refptr<const Extension> extension = ExtensionBuilder("Test").Build();
  auto discard = base::MakeRefCounted<TabsDiscardFunction>();
  discard->set_extension(extension.get());

  // Run function passing the tab id as argument.
  int tab_id = ExtensionTabUtil::GetTabId(web_contents);
  const base::DictValue result =
      utils::ToDict(utils::RunFunctionAndReturnSingleResult(
          discard.get(), base::StringPrintf("[%u]", tab_id), profile()));

  // Confirm that the tab was discarded.
  web_contents = GetTabListInterface()->GetTab(1)->GetContents();
  EXPECT_TRUE(web_contents->WasDiscarded());

  // Make sure the returned tab is the one discarded and its discarded state is
  // correct.
  tab_id = ExtensionTabUtil::GetTabId(web_contents);
  EXPECT_EQ(tab_id, api_test_utils::GetInteger(result, "id"));
  EXPECT_TRUE(api_test_utils::GetBoolean(result, "discarded"));
  // The result should be scrubbed.
  EXPECT_FALSE(result.contains("url"));

  // Tests chrome.tabs.discard(tabId) with an already discarded tab. It has to
  // return the error stating that the tab couldn't be discarded.
  auto discarded = base::MakeRefCounted<TabsDiscardFunction>();
  discarded->set_extension(extension.get());
  std::string error = utils::RunFunctionAndReturnError(
      discarded.get(), base::StringPrintf("[%u]", tab_id), profile());
  EXPECT_TRUE(base::MatchPattern(error, keys::kCannotDiscardTab));
}

// Tests chrome.tabs.discard(invalidId).
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, DiscardWithInvalidId) {
  // Create an additional tab.
  GetTabListInterface()->OpenTab(GURL(url::kAboutBlankURL), -1);
  content::WebContents* web_contents =
      GetTabListInterface()->GetTab(1)->GetContents();
  content::WaitForLoadStop(web_contents);
  EXPECT_FALSE(web_contents->WasDiscarded());

  // Set up the function with an extension.
  scoped_refptr<const Extension> extension = ExtensionBuilder("Test").Build();
  auto discard = base::MakeRefCounted<TabsDiscardFunction>();
  discard->set_extension(extension.get());

  // Run function passing an invalid id as argument.
  int tab_invalid_id = ExtensionTabUtil::GetTabId(
      GetTabListInterface()->GetTab(0)->GetContents());
  tab_invalid_id = std::max(
      tab_invalid_id, ExtensionTabUtil::GetTabId(
                          GetTabListInterface()->GetTab(1)->GetContents()));
  tab_invalid_id += 999999;

  std::string error = utils::RunFunctionAndReturnError(
      discard.get(), base::StringPrintf("[%u]", tab_invalid_id), profile());

  // The tab should not be discarded.
  EXPECT_FALSE(GetTabListInterface()->GetTab(1)->GetContents()->WasDiscarded());

  // Check error message.
  EXPECT_TRUE(base::MatchPattern(error, kTabNotFoundError));
}

// Tests chrome.tabs.discard for an incognito tab when the extension doesn't
// have incognito access.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, DiscardIncognitoWithoutPermission) {
  // Create an extra normal tab so we have more to discard.
  GetTabListInterface()->OpenTab(GURL(url::kAboutBlankURL), -1);

  // Create an incognito browser with several tabs.
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowserWindow();
  TabListInterface* incognito_tab_list =
      TabListInterface::From(incognito_browser);
  incognito_tab_list->OpenTab(GURL(url::kAboutBlankURL), -1);
  incognito_tab_list->OpenTab(GURL(url::kAboutBlankURL), -1);
  incognito_tab_list->OpenTab(GURL(url::kAboutBlankURL), -1);
  content::WebContents* incognito_web_contents =
      incognito_tab_list->GetTab(1)->GetContents();
  content::WaitForLoadStop(incognito_web_contents);
  EXPECT_FALSE(incognito_web_contents->WasDiscarded());

  // Set up the function with an extension that does not have incognito access,
  // but does have the "tabs" permission.
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("Test").AddAPIPermission("tabs").Build();
  auto discard = base::MakeRefCounted<TabsDiscardFunction>();
  discard->set_extension(extension.get());

  int tab_id = ExtensionTabUtil::GetTabId(incognito_web_contents);

  // First try discarding the incognito tab based on the tab ID. The tab should
  // not be discarded and we should get an error.
  std::string error = utils::RunFunctionAndReturnError(
      discard.get(), base::StringPrintf("[%u]", tab_id), profile());
  EXPECT_FALSE(incognito_web_contents->WasDiscarded());
  EXPECT_TRUE(base::MatchPattern(error, kTabNotFoundError));

  // Now run without passing an id. The extension only has access to the normal
  // tabs, so only the normal tabs should be discardable.
  int normal_tab_count = GetTabListInterface()->GetTabCount();
  // Note: To avoid having to deal with any platform differences between default
  // tabs when creating a browser changing the total count, we just validate we
  // have more than 0 tabs, so we know the loop below actually does something.
  EXPECT_GT(normal_tab_count, 0);

  std::vector<base::DictValue> results;
  for (int i = 0; i < normal_tab_count; ++i) {
    auto discard_no_id = base::MakeRefCounted<TabsDiscardFunction>();
    discard_no_id->set_extension(extension.get());
    std::optional<base::Value> result_value =
        utils::RunFunctionAndReturnSingleResult(discard_no_id.get(), "[]",
                                                profile());
    if (result_value) {
      results.push_back(utils::ToDict(std::move(*result_value)));
    }
  }

  // We should have discarded all normal tabs.
  EXPECT_EQ(static_cast<size_t>(normal_tab_count), results.size());
  for (const auto& result : results) {
    // Check that the returned tab does not have sensitive incognito
    // information. It must be a normal tab. Since the extension has "tabs"
    // permission, it should include url and title for the normal tab.
    EXPECT_FALSE(api_test_utils::GetBoolean(result, "incognito"));
    EXPECT_TRUE(result.contains("url"));
    EXPECT_TRUE(result.contains("title"));
  }

  // The next attempt to discard without an ID should fail.
  auto discard_fail = base::MakeRefCounted<TabsDiscardFunction>();
  discard_fail->set_extension(extension.get());
  std::string fail_error =
      utils::RunFunctionAndReturnError(discard_fail.get(), "[]", profile());
  EXPECT_EQ("Cannot find a tab to discard.", fail_error);
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, DiscardIncognitoSplitMode) {
  // Create an extra normal tab so we have more to discard.
  GetTabListInterface()->OpenTab(GURL(url::kAboutBlankURL), -1);

  // Create an incognito browser with several tabs.
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowserWindow();
  TabListInterface* incognito_tab_list =
      TabListInterface::From(incognito_browser);
  incognito_tab_list->OpenTab(GURL(url::kAboutBlankURL), -1);
  incognito_tab_list->OpenTab(GURL(url::kAboutBlankURL), -1);
  incognito_tab_list->OpenTab(GURL(url::kAboutBlankURL), -1);

  // Set up the extension with incognito: split and tabs permission.
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("Test")
          .SetManifestKey("incognito", "split")
          .AddAPIPermission("tabs")
          .Build();
  // Grant incognito access.
  ExtensionPrefs::Get(profile())->SetIsIncognitoEnabled(extension->id(), true);

  // 1. Test Regular Profile Context
  // The regular profile context only sees normal tabs, all of which should be
  // discardable.
  int normal_tab_count = GetTabListInterface()->GetTabCount();
  // Note: To avoid having to deal with any platform differences between default
  // tabs when creating a browser changing the total count, we just validate we
  // have more than 0 tabs, so we know the loop below actually does something.
  EXPECT_GT(normal_tab_count, 0);

  std::vector<base::DictValue> regular_results;
  for (int i = 0; i < normal_tab_count; ++i) {
    auto discard = base::MakeRefCounted<TabsDiscardFunction>();
    discard->set_extension(extension.get());
    std::optional<base::Value> result_value =
        utils::RunFunctionAndReturnSingleResult(discard.get(), "[]", profile());
    if (result_value) {
      regular_results.push_back(utils::ToDict(std::move(*result_value)));
    }
  }

  EXPECT_EQ(static_cast<size_t>(normal_tab_count), regular_results.size());
  for (const auto& result : regular_results) {
    // Regular context should only see normal tabs.
    EXPECT_FALSE(api_test_utils::GetBoolean(result, "incognito"));
    EXPECT_TRUE(result.contains("url"));
  }

  // The next attempt from the regular context should fail.
  auto discard_regular_fail = base::MakeRefCounted<TabsDiscardFunction>();
  discard_regular_fail->set_extension(extension.get());
  std::string regular_fail_error = utils::RunFunctionAndReturnError(
      discard_regular_fail.get(), "[]", profile());
  EXPECT_EQ("Cannot find a tab to discard.", regular_fail_error);

  // 2. Test Incognito Profile Context
  // The incognito context only sees incognito tabs. We created several tabs in
  // the incognito browser, all of which should be discardable.
  int incognito_tab_count = incognito_tab_list->GetTabCount();
  // Note: To avoid having to deal with any platform differences between default
  // tabs when creating a browser changing the total count, we just validate we
  // have more than 0 tabs, so we know the loop below actually does something.
  EXPECT_GT(incognito_tab_count, 0);

  // Add a few more regular tabs, as all the previous ones are already
  // discarded.
  GetTabListInterface()->OpenTab(GURL(url::kAboutBlankURL), -1);
  GetTabListInterface()->OpenTab(GURL(url::kAboutBlankURL), -1);

  Profile* incognito_profile = incognito_browser->GetProfile();
  std::vector<base::DictValue> incognito_results;
  for (int i = 0; i < incognito_tab_count; ++i) {
    auto discard_incognito = base::MakeRefCounted<TabsDiscardFunction>();
    discard_incognito->set_extension(extension.get());
    std::optional<base::Value> incognito_result_value =
        utils::RunFunctionAndReturnSingleResult(
            discard_incognito.get(), "[]", incognito_profile,
            api_test_utils::FunctionMode::kIncognito);
    if (incognito_result_value) {
      incognito_results.push_back(
          utils::ToDict(std::move(*incognito_result_value)));
    }
  }

  EXPECT_EQ(static_cast<size_t>(incognito_tab_count), incognito_results.size());
  for (const auto& result : incognito_results) {
    // Incognito split context should only see incognito tabs.
    EXPECT_TRUE(api_test_utils::GetBoolean(result, "incognito"));
    EXPECT_TRUE(result.contains("url"));
  }

  // The next attempt from the incognito context should fail.
  auto discard_incognito_fail = base::MakeRefCounted<TabsDiscardFunction>();
  discard_incognito_fail->set_extension(extension.get());
  std::string incognito_fail_error = utils::RunFunctionAndReturnError(
      discard_incognito_fail.get(), "[]", incognito_profile,
      api_test_utils::FunctionMode::kIncognito);
  EXPECT_EQ("Cannot find a tab to discard.", incognito_fail_error);
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, DiscardIncognitoSpanningMode) {
  // Create an extra normal tab so we have more to discard.
  GetTabListInterface()->OpenTab(GURL(url::kAboutBlankURL), -1);

  // Create an incognito browser with several tabs.
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowserWindow();
  TabListInterface* incognito_tab_list =
      TabListInterface::From(incognito_browser);
  incognito_tab_list->OpenTab(GURL(url::kAboutBlankURL), -1);
  incognito_tab_list->OpenTab(GURL(url::kAboutBlankURL), -1);

  // Set up the extension with incognito: spanning and tabs permission.
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("Test")
          .SetManifestKey("incognito", "spanning")
          .AddAPIPermission("tabs")
          .Build();
  // Grant incognito access.
  ExtensionPrefs::Get(profile())->SetIsIncognitoEnabled(extension->id(), true);

  // Test Regular Profile Context
  // In spanning mode, the extension shares a single process for both normal and
  // incognito contexts. All tabs across both windows are discardable.
  // We determine the number of tabs dynamically rather than using a hardcoded
  // value because some platforms (like Android) may create an extra initial
  // tab in some window creation scenarios.
  int total_tab_count =
      GetTabListInterface()->GetTabCount() + incognito_tab_list->GetTabCount();
  // Note: To avoid having to deal with any platform differences between default
  // tabs when creating a browser changing the total count, we just validate we
  // have more than 0 tabs, so we know the loop below actually does something.
  EXPECT_GT(total_tab_count, 0);

  std::vector<base::DictValue> results;
  bool saw_incognito = false;
  bool saw_normal = false;
  for (int i = 0; i < total_tab_count; ++i) {
    auto discard = base::MakeRefCounted<TabsDiscardFunction>();
    discard->set_extension(extension.get());
    std::optional<base::Value> result_value =
        utils::RunFunctionAndReturnSingleResult(
            discard.get(), "[]", profile(),
            api_test_utils::FunctionMode::kIncognito);
    if (result_value) {
      base::DictValue dict = utils::ToDict(std::move(*result_value));
      if (api_test_utils::GetBoolean(dict, "incognito")) {
        saw_incognito = true;
      } else {
        saw_normal = true;
      }
      results.push_back(std::move(dict));
    }
  }

  EXPECT_EQ(static_cast<size_t>(total_tab_count), results.size());
  // A spanning extension should receive info about both normal and incognito
  // tabs and they should contain URL info since it has tabs permission.
  EXPECT_TRUE(saw_incognito);
  EXPECT_TRUE(saw_normal);
  for (const auto& result : results) {
    EXPECT_TRUE(result.contains("url"));
  }

  // The next attempt should fail.
  auto discard_fail = base::MakeRefCounted<TabsDiscardFunction>();
  discard_fail->set_extension(extension.get());
  std::string fail_error = utils::RunFunctionAndReturnError(
      discard_fail.get(), "[]", profile(),
      api_test_utils::FunctionMode::kIncognito);
  EXPECT_EQ("Cannot find a tab to discard.", fail_error);
}

// TODO(crbug.com/487907630): Flaky on macos
#if BUILDFLAG(IS_MAC)
#define MAYBE_DiscardWithoutId DISABLED_DiscardWithoutId
#else
#define MAYBE_DiscardWithoutId DiscardWithoutId
#endif
// Tests chrome.tabs.discard().
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, MAYBE_DiscardWithoutId) {
  // Create an additional tab.
  GetTabListInterface()->OpenTab(GURL(url::kAboutBlankURL), -1);
  content::WebContents* web_contents =
      GetTabListInterface()->GetTab(1)->GetContents();
  content::WaitForLoadStop(web_contents);
  EXPECT_FALSE(web_contents->WasDiscarded());

  // Activate the first created tab to make the second one the least recently
  // used and therefore the one that should be discarded.
  GetTabListInterface()->ActivateTab(
      GetTabListInterface()->GetTab(0)->GetHandle());

  // Set up the function with an extension.
  scoped_refptr<const Extension> extension = ExtensionBuilder("Test").Build();
  auto discard = base::MakeRefCounted<TabsDiscardFunction>();
  discard->set_extension(extension.get());

  // Run without passing an id.
  const base::DictValue result = utils::ToDict(
      utils::RunFunctionAndReturnSingleResult(discard.get(), "[]", profile()));

  // Confirm that the tab was discarded.
  web_contents = GetTabListInterface()->GetTab(1)->GetContents();
  EXPECT_TRUE(web_contents->WasDiscarded());

  // Make sure the returned tab is the one discarded and its discarded state is
  // correct.
  EXPECT_EQ(ExtensionTabUtil::GetTabId(web_contents),
            api_test_utils::GetInteger(result, "id"));
  EXPECT_TRUE(api_test_utils::GetBoolean(result, "discarded"));
  // The result should be scrubbed.
  EXPECT_FALSE(result.contains("url"));
}

// Tests that calling chrome.tabs.discard on a saved tab does discard.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, DiscardSavedTabGroupTabAllowed) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("DiscardTest").Build();
  const GURL kExampleCom("http://example.com");

  TabListInterface* tab_list = GetTabListInterface();
  tabs::TabInterface* tab = tab_list->OpenTab(kExampleCom, -1);
  content::WebContents* web_contents = tab->GetContents();

  int index = tab_list->GetIndexOfTab(tab->GetHandle());
  int tab_id = ExtensionTabUtil::GetTabId(web_contents);

  tab_groups::TabGroupSyncService* saved_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(saved_service);

#if !BUILDFLAG(IS_ANDROID)
  tab_groups::TabGroupSyncServiceInitializedObserver sync_observer(
      saved_service);
  ASSERT_TRUE(sync_observer.Wait());
#endif

  // Activate the first tab since the second one will be discarded and active
  // tabs cannot be discarded on Android.
  GetTabListInterface()->ActivateTab(
      GetTabListInterface()->GetTab(0)->GetHandle());

  // Group the tab and save it.
  std::optional<tab_groups::TabGroupId> group =
      tab_list->CreateTabGroup({tab->GetHandle()});
  ASSERT_TRUE(group.has_value());
  tab_groups::TabGroupVisualData visual_data(
      u"Initial title", tab_groups::TabGroupColorId::kBlue);
  tab_list->SetTabGroupVisualData(*group, visual_data);

  auto function = base::MakeRefCounted<TabsDiscardFunction>();
  function->set_extension(extension);
  EXPECT_TRUE(utils::RunFunction(function.get(),
                                 base::StringPrintf("[%d]", tab_id), profile(),
                                 utils::FunctionMode::kNone));

  // Check that the tab was discarded
  EXPECT_TRUE(tab_list->GetTab(index)->GetContents()->WasDiscarded());
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TestGroupDetachedAndReInserted) {
  // Create the `TabsEventRouter`, which is required to get a tab update event.
  TabsWindowsAPI::Get(profile())->InitTabsEventRouter();

  GURL about_blank("about:blank");
  ASSERT_TRUE(NavigateToURLInNewTab(about_blank));
  ASSERT_TRUE(NavigateToURLInNewTab(about_blank));
  ASSERT_TRUE(NavigateToURLInNewTab(about_blank));

  TabListInterface* tab_list =
      TabListInterface::From(browser_window_interface());
  std::optional<tab_groups::TabGroupId> group = tab_list->CreateTabGroup({
      tab_list->GetTab(0)->GetHandle(),
      tab_list->GetTab(1)->GetHandle(),
  });
  ASSERT_TRUE(group);

  BrowserWindowInterface* second_browser =
      CreateBrowserWindowWithType(BrowserWindowInterface::TYPE_NORMAL);
  ASSERT_TRUE(second_browser);
  TabListInterface* destination_tab_list =
      TabListInterface::From(second_browser);
  ASSERT_TRUE(destination_tab_list);
  destination_tab_list->OpenTab(about_blank, -1);

  int initial_source_count = tab_list->GetTabCount();
  int initial_dest_count = destination_tab_list->GetTabCount();

  TestEventRouterObserver event_observer(EventRouter::Get(profile()));

  tab_list->MoveTabGroupToWindow(*group, second_browser->GetSessionID(), 0);

  // Verify a tabs.onUpdated event was sent. In practice, more than one is
  // dispatched (multiple tabs and they are added / removed from a group).
  // The exact events are tested more thoroughly in a similar test in the
  // API test `ExtensionApiTabTest.MovingAGroupToANewWindow`.
  event_observer.WaitForEventWithName(api::tabs::OnUpdated::kEventName);
  EXPECT_TRUE(
      event_observer.events().contains(api::tabs::OnUpdated::kEventName));

  ASSERT_TRUE(base::test::RunUntil([&] {
    return tab_list->GetTabCount() == initial_source_count - 2 &&
           destination_tab_list->GetTabCount() == initial_dest_count + 2;
  })) << "Timed out waiting for tab group to transfer to destination window.";
}

#if BUILDFLAG(ENABLE_EXTENSIONS)

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, Freezing) {
  // Create a background tab.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  content::WebContents* web_contents =
      GetTabListInterface()->GetTab(1)->GetContents();

  // Create an extension.
  scoped_refptr<const Extension> extension = ExtensionBuilder("Test").Build();

  // Query all tabs. Their "frozen" property should be false.
  {
    auto query_function = base::MakeRefCounted<TabsQueryFunction>();
    query_function->set_extension(extension.get());
    base::ListValue result(
        utils::ToList(utils::RunFunctionAndReturnSingleResult(
            query_function.get(), "[{}]", profile())));
    ASSERT_EQ(2u, result.size());

    for (auto& element : result) {
      base::DictValue dict = utils::ToDict(element);
      std::optional<bool> frozen = dict.FindBool("frozen");
      ASSERT_TRUE(frozen.has_value());
      EXPECT_FALSE(frozen.value());
    }
  }

  // Create the `TabsEventRouter`, which is required to get a tab update event.
  TabsWindowsAPI::Get(profile())->InitTabsEventRouter();

  // Freeze the background tab and wait for a tab update event.
  TestEventRouterObserver event_router_observer(EventRouter::Get(profile()));
  web_contents->SetPageFrozen(true);
  event_router_observer.WaitForEventWithName(api::tabs::OnUpdated::kEventName);

  // Check arguments for the tab update event.
  //
  // Note: Must simulate dispatching to an actual extension to get arguments,
  // because the tab details exposed vary by extension. The arguments for the
  // event received by `WillDispatchEvent()` are empty.
  {
    auto event_it =
        event_router_observer.events().find(api::tabs::OnUpdated::kEventName);
    ASSERT_NE(event_it, event_router_observer.events().end());
    std::optional<base::ListValue> args_out;
    mojom::EventFilteringInfoPtr event_filtering_info_out;
    EXPECT_TRUE(event_it->second->will_dispatch_callback.Run(
        profile(), mojom::ContextType::kUnprivilegedExtension, extension.get(),
        /*listener_filter=*/nullptr, args_out, event_filtering_info_out,
        /*dispatch_separate_event_out=*/nullptr));
    ASSERT_TRUE(args_out.has_value());
    ASSERT_EQ(args_out->size(), 3U);
    EXPECT_EQ(ExtensionTabUtil::GetTabId(web_contents),
              args_out.value()[0].GetInt());
    auto changed_properties = utils::ToDict(args_out.value()[1]);
    auto frozen_changed_property = changed_properties.FindBool("frozen");
    ASSERT_TRUE(frozen_changed_property.has_value());
    EXPECT_TRUE(frozen_changed_property.value());
  }

  // Query frozen tabs. There should be 1 and its "frozen" property should be
  // true.
  {
    auto query_function = base::MakeRefCounted<TabsQueryFunction>();
    query_function->set_extension(extension.get());
    base::ListValue result(
        utils::ToList(utils::RunFunctionAndReturnSingleResult(
            query_function.get(), "[{\"frozen\": true}]", profile())));
    ASSERT_EQ(1u, result.size());
    base::DictValue tab = utils::ToDict(result.front());
    std::optional<bool> frozen = tab.FindBool("frozen");
    ASSERT_TRUE(frozen.has_value());
    EXPECT_TRUE(frozen.value());
    EXPECT_EQ(ExtensionTabUtil::GetTabId(web_contents),
              api_test_utils::GetInteger(tab, "id"));
  }

  // Query non-frozen tabs. There should be 1 and its "frozen" property should
  // be false.
  {
    auto query_function = base::MakeRefCounted<TabsQueryFunction>();
    query_function->set_extension(extension.get());
    base::ListValue result(
        utils::ToList(utils::RunFunctionAndReturnSingleResult(
            query_function.get(), "[{\"frozen\": false}]", profile())));
    ASSERT_EQ(1u, result.size());
    std::optional<bool> frozen =
        utils::ToDict(result.front()).FindBool("frozen");
    ASSERT_TRUE(frozen.has_value());
    EXPECT_FALSE(frozen.value());
  }
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, AutoDiscardableProperty) {
  // Create two additional tabs.
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          GURL(url::kAboutBlankURL),
          ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
          ui::PAGE_TRANSITION_LINK);
  content::WebContents* web_contents_a =
      browser()->OpenURL(params, /*navigation_handle_callback=*/{});
  content::WebContents* web_contents_b =
      browser()->OpenURL(params, /*navigation_handle_callback=*/{});

  // Creates Tab object to ensure the property is correct for the extension.
  TabListInterface* tab_list =
      TabListInterface::From(browser_window_interface());
  api::tabs::Tab tab_object_a = ExtensionTabUtil::CreateTabObject(
      web_contents_a, kDontScrubBehavior, nullptr, tab_list, 0);
  EXPECT_TRUE(tab_object_a.auto_discardable);

  // Set up query and update functions with the extension.
  scoped_refptr<const Extension> extension = ExtensionBuilder("Test").Build();

  // Queries and results used.
  const char* kAutoDiscardableQueryInfo = "[{\"autoDiscardable\": true}]";
  const char* kNonAutoDiscardableQueryInfo = "[{\"autoDiscardable\": false}]";

  // Get auto-discardable tabs. Returns all since tabs are auto-discardable
  // by default.
  base::ListValue query_result =
      RunQueryFunction(extension.get(), kAutoDiscardableQueryInfo);
  EXPECT_EQ(3u, query_result.size());

  // Get non auto-discardable tabs.
  query_result =
      RunQueryFunction(extension.get(), kNonAutoDiscardableQueryInfo);
  EXPECT_EQ(0u, query_result.size());

  // Update the auto-discardable state of web contents A.
  int tab_id_a = ExtensionTabUtil::GetTabId(web_contents_a);
  base::DictValue update_result = RunUpdateFunction(
      extension.get(),
      base::StringPrintf("[%u, {\"autoDiscardable\": false}]", tab_id_a));
  EXPECT_EQ(tab_id_a, api_test_utils::GetInteger(update_result, "id"));
  EXPECT_FALSE(api_test_utils::GetBoolean(update_result, "autoDiscardable"));

  // Make sure the property is changed accordingly after updating the tab.
  tab_object_a = ExtensionTabUtil::CreateTabObject(
      web_contents_a, kDontScrubBehavior, nullptr, tab_list, 0);
  EXPECT_FALSE(tab_object_a.auto_discardable);

  // Get auto-discardable tabs after changing the status of web contents A.
  query_result = RunQueryFunction(extension.get(), kAutoDiscardableQueryInfo);
  EXPECT_EQ(2u, query_result.size());

  // Get non auto-discardable tabs after changing the status of web contents A.
  query_result =
      RunQueryFunction(extension.get(), kNonAutoDiscardableQueryInfo);
  ASSERT_EQ(1u, query_result.size());

  // Make sure the returned tab is the correct one.
  ASSERT_TRUE(query_result[0].is_dict());
  std::optional<int> tab_id =
      query_result[0].GetDict().FindInt(extension_misc::kId);
  ASSERT_TRUE(tab_id);
  EXPECT_EQ(tab_id_a, *tab_id);

  // Update the auto-discardable state of web contents B.
  int tab_id_b = ExtensionTabUtil::GetTabId(web_contents_b);
  update_result = RunUpdateFunction(
      extension.get(),
      base::StringPrintf("[%u, {\"autoDiscardable\": false}]", tab_id_b));
  EXPECT_EQ(tab_id_b, api_test_utils::GetInteger(update_result, "id"));
  EXPECT_FALSE(api_test_utils::GetBoolean(update_result, "autoDiscardable"));

  // Get auto-discardable tabs after changing the status of both created tabs.
  query_result = RunQueryFunction(extension.get(), kAutoDiscardableQueryInfo);
  EXPECT_EQ(1u, query_result.size());

  // Make sure the returned tab is the correct one.
  ASSERT_TRUE(query_result[0].is_dict());
  std::optional<int> id_value =
      query_result[0].GetDict().FindInt(extension_misc::kId);
  ASSERT_TRUE(id_value);
  EXPECT_EQ(ExtensionTabUtil::GetTabId(
                GetTabListInterface()->GetTab(0)->GetContents()),
            *id_value);

  // Get auto-discardable tabs after changing the status of both created tabs.
  query_result =
      RunQueryFunction(extension.get(), kNonAutoDiscardableQueryInfo);
  EXPECT_EQ(2u, query_result.size());

  // Resets the first tab back to auto-discardable.
  update_result = RunUpdateFunction(
      extension.get(),
      base::StringPrintf("[%u, {\"autoDiscardable\": true}]", tab_id_a));
  EXPECT_EQ(tab_id_a, api_test_utils::GetInteger(update_result, "id"));
  EXPECT_TRUE(api_test_utils::GetBoolean(update_result, "autoDiscardable"));

  // Get auto-discardable tabs after resetting the status of web contents A.
  query_result = RunQueryFunction(extension.get(), kAutoDiscardableQueryInfo);
  EXPECT_EQ(2u, query_result.size());

  // Get non auto-discardable tabs after resetting the status of web contents A.
  query_result =
      RunQueryFunction(extension.get(), kNonAutoDiscardableQueryInfo);
  EXPECT_EQ(1u, query_result.size());
}

#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

// Tester class for the tabs.zoom* api functions.
class ExtensionTabsZoomTest : public ExtensionTabsTest {
 public:
  void SetUpOnMainThread() override;

  // Runs chrome.tabs.setZoom().
  bool RunSetZoom(int tab_id, double zoom_factor);

  // Runs chrome.tabs.getZoom().
  testing::AssertionResult RunGetZoom(int tab_id, double* zoom_factor);

  // Runs chrome.tabs.setZoomSettings().
  bool RunSetZoomSettings(int tab_id, const char* mode, const char* scope);

  // Runs chrome.tabs.getZoomSettings().
  testing::AssertionResult RunGetZoomSettings(int tab_id,
                                              std::string* mode,
                                              std::string* scope);

  // Runs chrome.tabs.getZoomSettings() and returns default zoom.
  testing::AssertionResult RunGetDefaultZoom(int tab_id,
                                             double* default_zoom_factor);

  // Runs chrome.tabs.setZoom(), expecting an error.
  std::string RunSetZoomExpectError(int tab_id, double zoom_factor);

  // Runs chrome.tabs.setZoomSettings(), expecting an error.
  std::string RunSetZoomSettingsExpectError(int tab_id,
                                            const char* mode,
                                            const char* scope);

 private:
  scoped_refptr<const Extension> extension_;
};

void ExtensionTabsZoomTest::SetUpOnMainThread() {
  ExtensionTabsTest::SetUpOnMainThread();
  extension_ = ExtensionBuilder("Test").Build();
}

bool ExtensionTabsZoomTest::RunSetZoom(int tab_id, double zoom_factor) {
  auto set_zoom_function = base::MakeRefCounted<TabsSetZoomFunction>();
  set_zoom_function->set_extension(extension_.get());
  set_zoom_function->set_has_callback(true);

  return utils::RunFunction(
      set_zoom_function.get(),
      base::StringPrintf("[%u, %lf]", tab_id, zoom_factor), profile(),
      api_test_utils::FunctionMode::kNone);
}

testing::AssertionResult ExtensionTabsZoomTest::RunGetZoom(
    int tab_id,
    double* zoom_factor) {
  auto get_zoom_function = base::MakeRefCounted<TabsGetZoomFunction>();
  get_zoom_function->set_extension(extension_.get());
  get_zoom_function->set_has_callback(true);

  std::optional<base::Value> get_zoom_result =
      utils::RunFunctionAndReturnSingleResult(
          get_zoom_function.get(), base::StringPrintf("[%u]", tab_id),
          profile());

  if (!get_zoom_result) {
    return testing::AssertionFailure() << "no result";
  }

  std::optional<double> maybe_value = get_zoom_result->GetIfDouble();
  if (!maybe_value.has_value()) {
    return testing::AssertionFailure() << "result was not a double";
  }

  *zoom_factor = maybe_value.value();
  return testing::AssertionSuccess();
}

bool ExtensionTabsZoomTest::RunSetZoomSettings(int tab_id,
                                               const char* mode,
                                               const char* scope) {
  auto set_zoom_settings_function =
      base::MakeRefCounted<TabsSetZoomSettingsFunction>();
  set_zoom_settings_function->set_extension(extension_.get());

  std::string args;
  if (scope) {
    args = base::StringPrintf("[%u, {\"mode\": \"%s\", \"scope\": \"%s\"}]",
                              tab_id, mode, scope);
  } else {
    args = base::StringPrintf("[%u, {\"mode\": \"%s\"}]", tab_id, mode);
  }

  return utils::RunFunction(set_zoom_settings_function.get(), args, profile(),
                            api_test_utils::FunctionMode::kNone);
}

testing::AssertionResult ExtensionTabsZoomTest::RunGetZoomSettings(
    int tab_id,
    std::string* mode,
    std::string* scope) {
  DCHECK(mode);
  DCHECK(scope);
  auto get_zoom_settings_function =
      base::MakeRefCounted<TabsGetZoomSettingsFunction>();
  get_zoom_settings_function->set_extension(extension_.get());
  get_zoom_settings_function->set_has_callback(true);

  std::optional<base::Value> get_zoom_settings_result =
      utils::RunFunctionAndReturnSingleResult(
          get_zoom_settings_function.get(), base::StringPrintf("[%u]", tab_id),
          profile());

  if (!get_zoom_settings_result) {
    return testing::AssertionFailure() << "no result";
  }

  base::DictValue get_zoom_settings_dict =
      utils::ToDict(std::move(get_zoom_settings_result));
  *mode = api_test_utils::GetString(get_zoom_settings_dict, "mode");
  *scope = api_test_utils::GetString(get_zoom_settings_dict, "scope");

  return testing::AssertionSuccess();
}

testing::AssertionResult ExtensionTabsZoomTest::RunGetDefaultZoom(
    int tab_id,
    double* default_zoom_factor) {
  DCHECK(default_zoom_factor);
  auto get_zoom_settings_function =
      base::MakeRefCounted<TabsGetZoomSettingsFunction>();
  get_zoom_settings_function->set_extension(extension_.get());
  get_zoom_settings_function->set_has_callback(true);

  std::optional<base::Value> get_zoom_settings_result =
      utils::RunFunctionAndReturnSingleResult(
          get_zoom_settings_function.get(), base::StringPrintf("[%u]", tab_id),
          profile());

  if (!get_zoom_settings_result && get_zoom_settings_result->is_dict()) {
    return testing::AssertionFailure()
           << "no result or result is not a dictionary";
  }

  std::optional<double> default_zoom_factor_setting =
      get_zoom_settings_result->GetDict().FindDouble("defaultZoomFactor");
  if (!default_zoom_factor_setting) {
    return testing::AssertionFailure()
           << "default zoom factor not found in result";
  }
  *default_zoom_factor = *default_zoom_factor_setting;

  return testing::AssertionSuccess();
}

std::string ExtensionTabsZoomTest::RunSetZoomExpectError(int tab_id,
                                                         double zoom_factor) {
  auto set_zoom_function = base::MakeRefCounted<TabsSetZoomFunction>();
  set_zoom_function->set_extension(extension_.get());
  set_zoom_function->set_has_callback(true);

  return utils::RunFunctionAndReturnError(
      set_zoom_function.get(),
      base::StringPrintf("[%u, %lf]", tab_id, zoom_factor), profile());
}

std::string ExtensionTabsZoomTest::RunSetZoomSettingsExpectError(
    int tab_id,
    const char* mode,
    const char* scope) {
  auto set_zoom_settings_function =
      base::MakeRefCounted<TabsSetZoomSettingsFunction>();
  set_zoom_settings_function->set_extension(extension_.get());

  return utils::RunFunctionAndReturnError(
      set_zoom_settings_function.get(),
      base::StringPrintf("[%u, {\"mode\": \"%s\", "
                         "\"scope\": \"%s\"}]",
                         tab_id, mode, scope),
      profile());
}

namespace {

double GetZoomLevel(const content::WebContents* web_contents) {
  return zoom::ZoomController::FromWebContents(web_contents)->GetZoomLevel();
}

double GetZoomFactor(const content::WebContents* web_contents) {
  return blink::ZoomLevelToZoomFactor(GetZoomLevel(web_contents));
}

content::OpenURLParams GetOpenParams(const char* url) {
  return content::OpenURLParams::CreateBrowserInitiated(
      GURL(url), ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK);
}

}  // namespace

IN_PROC_BROWSER_TEST_F(ExtensionTabsZoomTest, SetAndGetZoom) {
  content::OpenURLParams params(GetOpenParams(url::kAboutBlankURL));
  content::WebContents* web_contents = OpenUrlAndWaitForLoad(params.url);
  int tab_id = ExtensionTabUtil::GetTabId(web_contents);

  const double default_zoom_factor = GetZoomFactor(web_contents);

  // Test default values before we set anything.
  double zoom_factor = -1;
  EXPECT_TRUE(RunGetZoom(tab_id, &zoom_factor));
  EXPECT_FLOAT_EQ(default_zoom_factor, zoom_factor);

  // Test chrome.tabs.setZoom().
  const double kZoomLevel = 0.8;
  EXPECT_TRUE(RunSetZoom(tab_id, kZoomLevel));
  EXPECT_FLOAT_EQ(kZoomLevel * default_zoom_factor,
                  GetZoomFactor(web_contents));

  // Test chrome.tabs.getZoom().
  zoom_factor = -1;
  EXPECT_TRUE(RunGetZoom(tab_id, &zoom_factor));
  EXPECT_FLOAT_EQ(kZoomLevel * default_zoom_factor, zoom_factor);
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsZoomTest, GetDefaultZoom) {
  content::OpenURLParams params(GetOpenParams(url::kAboutBlankURL));
  content::WebContents* web_contents = OpenUrlAndWaitForLoad(params.url);
  int tab_id = ExtensionTabUtil::GetTabId(web_contents);

  zoom::ZoomController* zoom_controller =
      zoom::ZoomController::FromWebContents(web_contents);
  double default_zoom_factor = -1.0;
  EXPECT_TRUE(RunGetDefaultZoom(tab_id, &default_zoom_factor));
  EXPECT_TRUE(blink::ZoomValuesEqual(
      zoom_controller->GetDefaultZoomLevel(),
      blink::ZoomFactorToZoomLevel(default_zoom_factor)));

  // Change the default zoom level and verify GetDefaultZoom returns the
  // correct value.
  content::StoragePartition* partition =
      web_contents->GetBrowserContext()->GetStoragePartition(
          web_contents->GetSiteInstance());
  ChromeZoomLevelPrefs* zoom_prefs =
      static_cast<ChromeZoomLevelPrefs*>(partition->GetZoomLevelDelegate());

  double default_zoom_level = zoom_controller->GetDefaultZoomLevel();
  zoom_prefs->SetDefaultZoomLevelPref(default_zoom_level + 0.5);
  default_zoom_factor = -1.0;
  EXPECT_TRUE(RunGetDefaultZoom(tab_id, &default_zoom_factor));
  EXPECT_TRUE(blink::ZoomValuesEqual(
      default_zoom_level + 0.5,
      blink::ZoomFactorToZoomLevel(default_zoom_factor)));
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsZoomTest, SetToDefaultZoom) {
  content::OpenURLParams params(GetOpenParams(url::kAboutBlankURL));
  content::WebContents* web_contents = OpenUrlAndWaitForLoad(params.url);
  int tab_id = ExtensionTabUtil::GetTabId(web_contents);

  zoom::ZoomController* zoom_controller =
      zoom::ZoomController::FromWebContents(web_contents);
  double default_zoom_level = zoom_controller->GetDefaultZoomLevel();
  double new_default_zoom_level = default_zoom_level + 0.42;

  content::StoragePartition* partition =
      web_contents->GetBrowserContext()->GetStoragePartition(
          web_contents->GetSiteInstance());
  ChromeZoomLevelPrefs* zoom_prefs =
      static_cast<ChromeZoomLevelPrefs*>(partition->GetZoomLevelDelegate());

  zoom_prefs->SetDefaultZoomLevelPref(new_default_zoom_level);

  double observed_zoom_factor = -1.0;
  EXPECT_TRUE(RunSetZoom(tab_id, 0.0));
  EXPECT_TRUE(RunGetZoom(tab_id, &observed_zoom_factor));
  EXPECT_TRUE(blink::ZoomValuesEqual(
      GetZoomLevel(web_contents),
      blink::ZoomFactorToZoomLevel(observed_zoom_factor)));
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsZoomTest, ZoomSettings) {
  // In this test we need two URLs that (1) represent real pages (i.e. they
  // load without causing an error page load), (2) have different domains, and
  // (3) are zoomable by the extension API (this last condition rules out
  // chrome:// urls). We achieve this by noting that about:blank meets these
  // requirements, allowing us to spin up an embedded http server on localhost
  // to get the other domain.
  net::EmbeddedTestServer http_server;
  http_server.ServeFilesFromSourceDirectory("chrome/test/data");
  ASSERT_TRUE(http_server.Start());

  GURL url_A = http_server.GetURL("/simple.html");
  GURL url_B("about:blank");

  // Tabs A1 and A2 are navigated to the same origin, while B is navigated
  // to a different one.
  content::WebContents* web_contents_A1 = OpenUrlAndWaitForLoad(url_A);
  content::WebContents* web_contents_A2 = OpenUrlAndWaitForLoad(url_A);
  content::WebContents* web_contents_B = OpenUrlAndWaitForLoad(url_B);

  int tab_id_A1 = ExtensionTabUtil::GetTabId(web_contents_A1);
  int tab_id_A2 = ExtensionTabUtil::GetTabId(web_contents_A2);
  int tab_id_B = ExtensionTabUtil::GetTabId(web_contents_B);

  const double default_zoom_factor = GetZoomFactor(web_contents_A1);

  ASSERT_FLOAT_EQ(default_zoom_factor, GetZoomFactor(web_contents_A1));
  ASSERT_FLOAT_EQ(default_zoom_factor, GetZoomFactor(web_contents_A2));
  ASSERT_FLOAT_EQ(default_zoom_factor, GetZoomFactor(web_contents_B));

  // Test per-origin automatic zoom settings.
  EXPECT_TRUE(RunSetZoom(tab_id_B, 1.f));
  EXPECT_TRUE(RunSetZoom(tab_id_A2, 1.1f));
  EXPECT_FLOAT_EQ(1.1f * default_zoom_factor, GetZoomFactor(web_contents_A1));
  EXPECT_FLOAT_EQ(1.1f * default_zoom_factor, GetZoomFactor(web_contents_A2));
  EXPECT_FLOAT_EQ(1.f * default_zoom_factor, GetZoomFactor(web_contents_B));

  // Test per-tab automatic zoom settings.
  // Per-tab zoom uses temporary zoom levels in HostZoomMap, which are stored
  // and retrieved as exact zoom levels without applying Android's OS-level
  // per-origin font scale adjustments.
  EXPECT_TRUE(RunSetZoomSettings(tab_id_A1, "automatic", "per-tab"));
  EXPECT_TRUE(RunSetZoom(tab_id_A1, 1.2f));
  EXPECT_FLOAT_EQ(1.2f, GetZoomFactor(web_contents_A1));
  EXPECT_FLOAT_EQ(1.1f * default_zoom_factor, GetZoomFactor(web_contents_A2));

  // Test 'manual' mode.
  // Manual mode stores zoom levels directly on the ZoomController without
  // routing through HostZoomMap, so no OS-level font scale adjustments apply.
  EXPECT_TRUE(RunSetZoomSettings(tab_id_A1, "manual", nullptr));
  EXPECT_TRUE(RunSetZoom(tab_id_A1, 1.3f));
  EXPECT_FLOAT_EQ(1.3f, GetZoomFactor(web_contents_A1));
  EXPECT_FLOAT_EQ(1.1f * default_zoom_factor, GetZoomFactor(web_contents_A2));

  // Test 'disabled' mode, which will reset A1's zoom to 1.f (unscaled).
  EXPECT_TRUE(RunSetZoomSettings(tab_id_A1, "disabled", nullptr));
  std::string error = RunSetZoomExpectError(tab_id_A1, 1.4f);
  EXPECT_TRUE(base::MatchPattern(error, keys::kCannotZoomDisabledTabError));
  EXPECT_FLOAT_EQ(1.f, GetZoomFactor(web_contents_A1));
  // We should still be able to zoom A2 though.
  EXPECT_TRUE(RunSetZoom(tab_id_A2, 1.4f));
  EXPECT_FLOAT_EQ(1.4f * default_zoom_factor, GetZoomFactor(web_contents_A2));
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsZoomTest, PerTabResetsOnNavigation) {
  net::EmbeddedTestServer http_server;
  http_server.ServeFilesFromSourceDirectory("chrome/test/data");
  ASSERT_TRUE(http_server.Start());

  GURL url_A = http_server.GetURL("/simple.html");
  GURL url_B("about:blank");

  content::WebContents* web_contents = OpenUrlAndWaitForLoad(url_A);
  int tab_id = ExtensionTabUtil::GetTabId(web_contents);
  EXPECT_TRUE(RunSetZoomSettings(tab_id, "automatic", "per-tab"));

  std::string mode;
  std::string scope;
  EXPECT_TRUE(RunGetZoomSettings(tab_id, &mode, &scope));
  EXPECT_EQ("automatic", mode);
  EXPECT_EQ("per-tab", scope);

  // Navigation of tab should reset mode to per-origin.
  ASSERT_TRUE(NavigateToURL(web_contents, url_B));
  EXPECT_TRUE(RunGetZoomSettings(tab_id, &mode, &scope));
  EXPECT_EQ("automatic", mode);
  EXPECT_EQ("per-origin", scope);
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsZoomTest, GetZoomSettings) {
  content::OpenURLParams params(GetOpenParams(url::kAboutBlankURL));
  content::WebContents* web_contents = OpenUrlAndWaitForLoad(params.url);
  int tab_id = ExtensionTabUtil::GetTabId(web_contents);

  std::string mode;
  std::string scope;

  EXPECT_TRUE(RunGetZoomSettings(tab_id, &mode, &scope));
  EXPECT_EQ("automatic", mode);
  EXPECT_EQ("per-origin", scope);

  EXPECT_TRUE(RunSetZoomSettings(tab_id, "automatic", "per-tab"));
  EXPECT_TRUE(RunGetZoomSettings(tab_id, &mode, &scope));

  EXPECT_EQ("automatic", mode);
  EXPECT_EQ("per-tab", scope);

  std::string error =
      RunSetZoomSettingsExpectError(tab_id, "manual", "per-origin");
  EXPECT_TRUE(base::MatchPattern(error, keys::kPerOriginOnlyInAutomaticError));
  error = RunSetZoomSettingsExpectError(tab_id, "disabled", "per-origin");
  EXPECT_TRUE(base::MatchPattern(error, keys::kPerOriginOnlyInAutomaticError));
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsZoomTest, CannotZoomInvalidTab) {
  content::OpenURLParams params(GetOpenParams(url::kAboutBlankURL));
  content::WebContents* web_contents = OpenUrlAndWaitForLoad(params.url);
  int tab_id = ExtensionTabUtil::GetTabId(web_contents);

  int bogus_id = tab_id + 100;
  std::string error = RunSetZoomExpectError(bogus_id, 3.14159);
  EXPECT_TRUE(base::MatchPattern(error, kTabNotFoundError));

  error = RunSetZoomSettingsExpectError(bogus_id, "manual", "per-tab");
  EXPECT_TRUE(base::MatchPattern(error, kTabNotFoundError));

  const char kNewTestTabArgs[] = "chrome://version/";
  web_contents = OpenUrlAndWaitForLoad(GURL(kNewTestTabArgs));
  tab_id = ExtensionTabUtil::GetTabId(web_contents);

  // Test chrome.tabs.setZoom().
  error = RunSetZoomExpectError(tab_id, 3.14159);
  EXPECT_TRUE(
      base::MatchPattern(error, manifest_errors::kCannotAccessChromeUrl));

  // chrome.tabs.setZoomSettings().
  error = RunSetZoomSettingsExpectError(tab_id, "manual", "per-tab");
  EXPECT_TRUE(
      base::MatchPattern(error, manifest_errors::kCannotAccessChromeUrl));
}

// Tests that tabs.zoom properly looks at the committed (not visible) URLs.
// Regression test for crbug.com/533021205.
IN_PROC_BROWSER_TEST_F(ExtensionTabsZoomTest,
                       ZoomingRestrictedURLsChecksCommittedURL) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // Open a restricted URL and wait for it to load.
  const char kRestrictedUrl[] = "chrome://version/";
  content::WebContents* web_contents =
      OpenUrlAndWaitForLoad(GURL(kRestrictedUrl));
  int tab_id = ExtensionTabUtil::GetTabId(web_contents);

  ASSERT_EQ(GURL(kRestrictedUrl), web_contents->GetLastCommittedURL());
  ASSERT_EQ(GURL(kRestrictedUrl), web_contents->GetVisibleURL());

  // Start a browser-initiated navigation to an unrestricted URL, but do not
  // wait for it to commit.
  GURL unrestricted_url = embedded_test_server()->GetURL("/title1.html");
  content::NavigationController::LoadURLParams load_params(unrestricted_url);
  web_contents->GetController().LoadURLWithParams(load_params);

  // The visible URL should update immediately to the pending navigation target.
  ASSERT_EQ(unrestricted_url, web_contents->GetVisibleURL());
  // The committed URL should still be the restricted one.
  ASSERT_EQ(GURL(kRestrictedUrl), web_contents->GetLastCommittedURL());

  // Attempt to set zoom. It should fail because the committed URL is
  // restricted.
  std::string error = RunSetZoomExpectError(tab_id, 3.14159);
  EXPECT_TRUE(
      base::MatchPattern(error, manifest_errors::kCannotAccessChromeUrl));

  // Attempt to set zoom settings. It should also fail.
  error = RunSetZoomSettingsExpectError(tab_id, "manual", "per-tab");
  EXPECT_TRUE(
      base::MatchPattern(error, manifest_errors::kCannotAccessChromeUrl));
}

#if BUILDFLAG(ENABLE_EXTENSIONS)

#if BUILDFLAG(ENABLE_PDF)
using ExtensionApiPdfTest = PDFExtensionTestBase;

// Regression test for crbug.com/40085816.
IN_PROC_BROWSER_TEST_F(ExtensionApiPdfTest, TemporaryAddressSpoof) {
  content::WebContents* first_web_contents = GetActiveWebContents();
  ASSERT_TRUE(first_web_contents);
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  content::WebContents* second_web_contents = GetActiveWebContents();
  ASSERT_NE(first_web_contents, second_web_contents);
  GURL url = embedded_test_server()->GetURL(
      "/extensions/api_test/tabs/pdf_extension_test.html");
  content::TestNavigationManager navigation_manager(
      second_web_contents, GURL("http://www.facebook.com:83"));
  ASSERT_TRUE(LoadPdfInFirstChild(url));

  // (400, 300) in `second_web_contents` translates to a different coordinate
  // in the PDF Viewer. The exact coordinate depends on the PDF Viewer's UI
  // layout. In the test PDF embedded in pdf_extension_test.html, the entire PDF
  // content area is a giant link to http://www.facebook.com:83. As long as this
  // click hits that link target, it triggers the navigation required for test.
  content::SimulateMouseClickAt(second_web_contents, 0,
                                blink::WebMouseEvent::Button::kLeft,
                                gfx::Point(400, 300));

  ASSERT_TRUE(navigation_manager.WaitForRequestStart());

  browser()->tab_strip_model()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  EXPECT_EQ(first_web_contents, GetActiveWebContents());
  browser()->tab_strip_model()->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  EXPECT_EQ(second_web_contents, GetActiveWebContents());

  EXPECT_EQ(url, second_web_contents->GetVisibleURL());

  // Wait for the TestNavigationManager-monitored navigation to complete to
  // avoid a race during browser teardown (see crbug.com/41412718).
  ASSERT_TRUE(navigation_manager.WaitForNavigationFinished());
}
#endif  // BUILDFLAG(ENABLE_PDF)

// Tests how chrome.windows.create behaves when setSelfAsOpener parameter is
// used. setSelfAsOpener was introduced as a fix for https://crbug.com/40516654
// and https://crbug.com/40518908. This is a (slightly morphed) regression test
// for https://crbug.com/40462301.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, WindowsCreate_WithOpener) {
  const extensions::Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII("../simple_with_file"));
  ASSERT_TRUE(extension);

  // Navigate a tab to an extension page.
  GURL extension_url = extension->GetResourceURL("file.html");
  content::WebContents* old_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(old_contents, extension_url));

  // Execute chrome.windows.create and store the new tab in |new_contents|.
  content::WebContents* new_contents = nullptr;
  {
    content::TestNavigationObserver nav_observer(extension_url);
    nav_observer.StartWatchingNewWebContents();
    std::string script = base::StringPrintf(
        R"( window.name = 'old-contents';
            new Promise(resolve => {
              chrome.windows.create(
                {url: '%s', setSelfAsOpener: true}, (win) => {
                resolve(win.tabs[0].id);
              });
            }); )",
        extension_url.spec().c_str());
    // We need to get the tabId from the callback because simply waiting for a
    // new WebContents via WebContentsAddedObserver is flaky when InitialWebUI
    // is enabled (which creates multiple WebContents). We also wait for the
    // specific extension URL to load to avoid races with initial intermediate
    // page loads.
    int tab_id = content::EvalJs(old_contents, script).ExtractInt();
    EXPECT_TRUE(
        ExtensionTabUtil::GetTabById(tab_id, profile(), true, &new_contents));
    nav_observer.Wait();
    ASSERT_TRUE(content::WaitForLoadStop(new_contents));
  }

  // Navigate the old and the new tab to a web URL.
  ASSERT_TRUE(StartEmbeddedTestServer());
  GURL web_url1 = embedded_test_server()->GetURL("/title1.html");
  GURL web_url2 = embedded_test_server()->GetURL("/title2.html");
  {
    content::TestNavigationObserver nav_observer(new_contents, 1);
    ASSERT_TRUE(content::ExecJs(
        new_contents, "window.location = '" + web_url1.spec() + "';"));
    nav_observer.Wait();
  }
  {
    content::TestNavigationObserver nav_observer(old_contents, 1);
    ASSERT_TRUE(content::ExecJs(
        old_contents, "window.location = '" + web_url2.spec() + "';"));
    nav_observer.Wait();
  }
  EXPECT_EQ(web_url1,
            new_contents->GetPrimaryMainFrame()->GetLastCommittedURL());
  EXPECT_EQ(web_url2,
            old_contents->GetPrimaryMainFrame()->GetLastCommittedURL());

  // Verify that the old and new tab are in the same process.
  EXPECT_EQ(old_contents->GetPrimaryMainFrame()->GetProcess(),
            new_contents->GetPrimaryMainFrame()->GetProcess());

  // Verify the old and new contents are in the same BrowsingInstance.
  EXPECT_TRUE(old_contents->GetPrimaryMainFrame()
                  ->GetSiteInstance()
                  ->IsRelatedSiteInstance(
                      new_contents->GetPrimaryMainFrame()->GetSiteInstance()));

  // Verify that the |new_contents| has |window.opener| set.
  EXPECT_EQ(old_contents->GetPrimaryMainFrame()->GetLastCommittedURL().spec(),
            EvalJs(new_contents, "window.opener.location.href"));

  // Verify that |new_contents| can find |old_contents| using window.open/name.
  std::string location_of_other_window =
      EvalJs(new_contents,
             "var w = window.open('', 'old-contents');\n"
             "w.location.href;")
          .ExtractString();
  EXPECT_EQ(old_contents->GetPrimaryMainFrame()->GetLastCommittedURL().spec(),
            location_of_other_window);
}

// Tests how chrome.windows.create behaves when setSelfAsOpener parameter is not
// used. setSelfAsOpener was introduced as a fix for https://crbug.com/40516654
// and https://crbug.com/40518908.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, WindowsCreate_NoOpener) {
  const Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII("../simple_with_file"));
  ASSERT_TRUE(extension);

  // Navigate a tab to an extension page.
  GURL extension_url = extension->GetResourceURL("file.html");
  content::WebContents* old_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(old_contents, extension_url));

  // Execute chrome.windows.create and store the new tab in |new_contents|.
  content::WebContents* new_contents = nullptr;
  {
    content::TestNavigationObserver nav_observer(extension_url);
    nav_observer.StartWatchingNewWebContents();
    std::string script = base::StringPrintf(
        R"( window.name = 'old-contents';
            new Promise(resolve => {
              chrome.windows.create({url: '%s'}, (win) => {
                resolve(win.tabs[0].id);
              });
            }); )",
        extension_url.spec().c_str());
    // We need to get the tabId from the callback to accept the case where
    // multiple WebContents are created.
    int tab_id = content::EvalJs(old_contents, script).ExtractInt();
    EXPECT_TRUE(
        ExtensionTabUtil::GetTabById(tab_id, profile(), true, &new_contents));
    nav_observer.Wait();
    ASSERT_TRUE(content::WaitForLoadStop(new_contents));
  }

  // Verify the old and new contents are NOT in the same BrowsingInstance.
  EXPECT_FALSE(old_contents->GetPrimaryMainFrame()
                   ->GetSiteInstance()
                   ->IsRelatedSiteInstance(
                       new_contents->GetPrimaryMainFrame()->GetSiteInstance()));

  // Verify that the |new_contents| doesn't have |window.opener| set.
  EXPECT_EQ(false, EvalJs(new_contents, "!!window.opener"));

  // TODO(lukasza): http://crbug.com/40550544: Verify that |new_contents| can
  // NOT find |old_contents| using window.open/name.  This is currently broken,
  // because browsing instance boundaries are pierced for all extension frames
  // (we hope this can be limited to background pages / contents).
}

#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

// Tests that calling chrome.tabs.update updates the URL as expected.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsUpdate) {
  ASSERT_TRUE(embedded_test_server()->Start());

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("UpdateTest").Build();

  const GURL example_url =
      embedded_test_server()->GetURL("example.com", "/title1.html");
  const GURL chromium_url =
      embedded_test_server()->GetURL("chromium.org", "/title1.html");

  // Navigate the browser to example.com
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, example_url));
  EXPECT_EQ(example_url, web_contents->GetLastCommittedURL());

  int tab_id = ExtensionTabUtil::GetTabId(web_contents);

  // Use the TabsUpdateFunction to navigate to chromium.org
  auto function = base::MakeRefCounted<TabsUpdateFunction>();
  function->set_extension(extension.get());
  static constexpr char kFormatArgs[] = R"([%d, {"url": "%s"}])";
  const std::string args =
      base::StringPrintf(kFormatArgs, tab_id, chromium_url.spec().c_str());
  ASSERT_TRUE(api_test_utils::RunFunction(function.get(), args, profile(),
                                          api_test_utils::FunctionMode::kNone));

  EXPECT_TRUE(content::WaitForLoadStop(web_contents));
  EXPECT_EQ(chromium_url, web_contents->GetLastCommittedURL());
}

// Tests that calling chrome.tabs.update does not update a saved tab.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsUpdate_SavedTabGroupTab) {
  ASSERT_TRUE(embedded_test_server()->Start());

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("UpdateTest").Build();

  const GURL example_url =
      embedded_test_server()->GetURL("example.com", "/title1.html");
  const GURL chromium_url =
      embedded_test_server()->GetURL("chromium.org", "/title1.html");

  TabListInterface* tab_list = GetTabListInterface();

  // Create 2 tabs.
  content::WebContents* tab1_contents = OpenUrlAndWaitForLoad(example_url);
  content::WebContents* tab2_contents =
      OpenUrlAndWaitForLoad(GURL(url::kAboutBlankURL));

  EXPECT_EQ(tab_list->GetActiveTab()->GetContents(), tab2_contents);
  int tab1_id = ExtensionTabUtil::GetTabId(tab1_contents);
  int non_updated_tab2_id = ExtensionTabUtil::GetTabId(tab2_contents);

  tab_groups::TabGroupSyncService* saved_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(saved_service);
  // Wait for the TabGroupSyncService to properly initialize before making any
  // changes to tab groups. This is not used on Android.
#if !BUILDFLAG(IS_ANDROID)
  tab_groups::TabGroupSyncServiceInitializedObserver observer(saved_service);
  ASSERT_TRUE(observer.Wait());
#endif

  // Group the tab and save it.
  tab_groups::TabGroupId group =
      tab_list->CreateTabGroup({tab_list->GetTab(1)->GetHandle()}).value();
  tab_groups::TabGroupVisualData visual_data(
      u"Initial title", tab_groups::TabGroupColorId::kBlue);
  tab_list->SetTabGroupVisualData(group, visual_data);

  std::optional<tab_groups::TabGroupId> tab1_group_id =
      tab_list->GetTab(1)->GetGroup();
  ASSERT_TRUE(tab1_group_id.has_value());

// TabGroupSyncService takes in different types for its methods depending on
// platform.
#if BUILDFLAG(IS_ANDROID)
  EXPECT_TRUE(saved_service->GetGroup(tab1_group_id->token()).has_value());
  auto group_id = group.token();
#else
  EXPECT_TRUE(saved_service->GetGroup(*tab1_group_id).has_value());
  tab_groups::TabGroupId group_id = group;
#endif

  {  // Test the active state change for a saved tab.
    tab_list->ActivateTab(tab_list->GetTab(2)->GetHandle());

    auto function = base::MakeRefCounted<TabsUpdateFunction>();
    function->set_extension(extension.get());
    static constexpr char kFormatArgs[] = R"([%d, {"active": true}])";
    const std::string args = base::StringPrintf(kFormatArgs, tab1_id);
    EXPECT_TRUE(api_test_utils::RunFunction(
        function.get(), args, profile(), api_test_utils::FunctionMode::kNone));
    EXPECT_EQ(tab_list->GetActiveTab()->GetContents(), tab1_contents);
  }

  ASSERT_TRUE(saved_service->GetGroup(group_id));

  {  // Reset the active states, and then test highlighted for a saved tab.
    tab_list->ActivateTab(tab_list->GetTab(2)->GetHandle());

    auto function = base::MakeRefCounted<TabsUpdateFunction>();
    function->set_extension(extension.get());
    static constexpr char kFormatArgs[] = R"([%d, {"highlighted": true}])";
    const std::string args = base::StringPrintf(kFormatArgs, tab1_id);
    EXPECT_TRUE(api_test_utils::RunFunction(
        function.get(), args, profile(), api_test_utils::FunctionMode::kNone));
    EXPECT_TRUE(tab_list->GetTab(1)->IsSelected());
  }

  ASSERT_TRUE(saved_service->GetGroup(group_id));

  {  // Reset the active states, and then test selected state for a saved tab.
    tab_list->ActivateTab(tab_list->GetTab(2)->GetHandle());

    auto function = base::MakeRefCounted<TabsUpdateFunction>();
    function->set_extension(extension.get());
    static constexpr char kFormatArgs[] = R"([%d, {"selected": true}])";
    const std::string args = base::StringPrintf(kFormatArgs, tab1_id);
    EXPECT_TRUE(api_test_utils::RunFunction(
        function.get(), args, profile(), api_test_utils::FunctionMode::kNone));
    EXPECT_TRUE(tab_list->GetTab(1)->IsSelected());
  }

  ASSERT_TRUE(saved_service->GetGroup(group_id));

  {  // Test Muted state.
    // Tab should not be muted by default.
    EXPECT_FALSE(tab1_contents->IsAudioMuted());

    auto function = base::MakeRefCounted<TabsUpdateFunction>();
    function->set_extension(extension.get());
    static constexpr char kFormatArgs[] = R"([%d, {"muted": true}])";
    const std::string args = base::StringPrintf(kFormatArgs, tab1_id);
    EXPECT_TRUE(api_test_utils::RunFunction(
        function.get(), args, profile(), api_test_utils::FunctionMode::kNone));
    EXPECT_TRUE(tab1_contents->IsAudioMuted());
  }

  ASSERT_TRUE(saved_service->GetGroup(group_id));

  {  // Test setting the opener.
    auto function = base::MakeRefCounted<TabsUpdateFunction>();
    function->set_extension(extension.get());
    static constexpr char kFormatArgs[] = R"([%d, {"openerTabId": %d}])";
    const std::string args =
        base::StringPrintf(kFormatArgs, tab1_id, non_updated_tab2_id);
    EXPECT_TRUE(api_test_utils::RunFunction(
        function.get(), args, profile(), api_test_utils::FunctionMode::kNone));

    auto* opener_tab =
        tab_list->GetOpenerForTab(tab_list->GetTab(1)->GetHandle());
    EXPECT_EQ(tab_list->GetTab(2), opener_tab);
  }

  ASSERT_TRUE(saved_service->GetGroup(group_id));

// TODO(https://crbug.com/447211263): Re-enable this subtest once there is
// support on desktop android.
#if !BUILDFLAG(IS_ANDROID)
  {  // Test setting the discard state.
    auto function = base::MakeRefCounted<TabsUpdateFunction>();
    function->set_extension(extension.get());
    static constexpr char kFormatArgs[] = R"([%d, {"autoDiscardable": false}])";
    const std::string args = base::StringPrintf(kFormatArgs, tab1_id);
    EXPECT_TRUE(api_test_utils::RunFunction(
        function.get(), args, profile(), api_test_utils::FunctionMode::kNone));

    auto* lifecycle_unit =
        resource_coordinator::TabLifecycleUnitExternal::FromWebContents(
            tab1_contents);
    ASSERT_TRUE(lifecycle_unit);
    EXPECT_FALSE(lifecycle_unit->IsAutoDiscardable());
  }

  ASSERT_TRUE(saved_service->GetGroup(group_id));
#endif

  {  // Test setting URL should pass.
    EXPECT_EQ(example_url, tab1_contents->GetLastCommittedURL());

    auto function = base::MakeRefCounted<TabsUpdateFunction>();
    function->set_extension(extension.get());
    static constexpr char kFormatArgs[] = R"([%d, {"url": "%s"}])";
    const std::string args =
        base::StringPrintf(kFormatArgs, tab1_id, chromium_url.spec().c_str());
    EXPECT_TRUE(api_test_utils::RunFunction(
        function.get(), args, profile(), api_test_utils::FunctionMode::kNone));

    content::WaitForLoadStop(tab1_contents);
    EXPECT_EQ(chromium_url, tab1_contents->GetLastCommittedURL());
  }

  ASSERT_TRUE(saved_service->GetGroup(group_id));

  // Test setting pinned state should pass. This must be done last since pinning
  // destroys the group.
  {
    EXPECT_FALSE(tab_list->GetTab(1)->IsPinned());

    auto function = base::MakeRefCounted<TabsUpdateFunction>();
    function->set_extension(extension.get());
    static constexpr char kFormatArgs[] = R"([%d, {"pinned": true}])";
    const std::string args = base::StringPrintf(kFormatArgs, tab1_id);
    EXPECT_TRUE(api_test_utils::RunFunction(
        function.get(), args, profile(), api_test_utils::FunctionMode::kNone));

    // Pinned tab moves to the front of the tab strip, so it becomes tab 0.
    EXPECT_EQ(tab1_contents, tab_list->GetTab(0)->GetContents());
    EXPECT_TRUE(tab_list->GetTab(0)->IsPinned());
  }

  ASSERT_FALSE(saved_service->GetGroup(group_id));
}

// Tests that calling chrome.tabs.update with a JavaScript URL results
// in an error.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsUpdate_JavaScriptUrlNotAllowed) {
  ASSERT_TRUE(embedded_test_server()->Start());

  // An extension with access to www.example.com.
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("Extension with a host permission")
          .AddHostPermission("http://www.example.com/*")
          .Build();
  auto function = base::MakeRefCounted<TabsUpdateFunction>();
  function->set_extension(extension.get());

  const GURL example_url =
      embedded_test_server()->GetURL("example.com", "/title1.html");

  // Navigate the browser to example.com
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(web_contents, example_url));

  int tab_id = ExtensionTabUtil::GetTabId(web_contents);

  static constexpr char kFormatArgs[] = R"([%d, {"url": "%s"}])";
  const std::string args = base::StringPrintf(
      kFormatArgs, tab_id, "javascript:void(document.title = 'Won't work')");
  std::string error = api_test_utils::RunFunctionAndReturnError(
      function.get(), args, profile(), api_test_utils::FunctionMode::kNone);
  EXPECT_EQ(ExtensionTabUtil::kJavaScriptUrlsNotAllowedInExtensionNavigations,
            error);
}

// Tests updating a URL of a web tab to an about:blank.  Verify that the new
// frame is placed in the correct process, has the correct origin and that no
// DCHECKs are hit anywhere.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsUpdate_WebToAboutBlank) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const extensions::Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII("../simple_with_file"));
  ASSERT_TRUE(extension);
  GURL extension_url = extension->GetResourceURL("file.html");
  url::Origin extension_origin = url::Origin::Create(extension_url);
  GURL web_url = embedded_test_server()->GetURL("/title1.html");
  url::Origin web_origin = url::Origin::Create(web_url);
  GURL about_blank_url = GURL(url::kAboutBlankURL);

  // Navigate a tab to an extension page.
  content::WebContents* extension_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(extension_contents, extension_url));
  EXPECT_EQ(
      extension_origin,
      extension_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin());

  // Create another tab and navigate it to a web page.
  content::WebContents* test_contents = nullptr;
  {
    content::WebContentsAddedObserver test_contents_observer;
    GetTabListInterface()->OpenTab(web_url, -1);
    test_contents = test_contents_observer.GetWebContents();
    content::WaitForLoadStop(test_contents);
  }
  EXPECT_EQ(web_origin,
            test_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin());
  EXPECT_NE(extension_contents->GetPrimaryMainFrame()->GetProcess(),
            test_contents->GetPrimaryMainFrame()->GetProcess());

  // Use |chrome.tabs.update| API to navigate |test_contents| to an about:blank
  // URL.
  {
    content::TestNavigationObserver nav_observer(test_contents, 1);
    int test_tab_id = ExtensionTabUtil::GetTabId(test_contents);
    content::ExecuteScriptAsync(
        extension_contents,
        content::JsReplace("chrome.tabs.update($1, { url: $2 })", test_tab_id,
                           about_blank_url));
    nav_observer.WaitForNavigationFinished();
    EXPECT_TRUE(nav_observer.last_navigation_succeeded());
    EXPECT_EQ(about_blank_url, nav_observer.last_navigation_url());
  }

  // Verify the origin and process of the about:blank tab.
  content::RenderFrameHost* test_frame = test_contents->GetPrimaryMainFrame();
  EXPECT_EQ(about_blank_url, test_frame->GetLastCommittedURL());
  EXPECT_EQ(extension_contents->GetPrimaryMainFrame()->GetProcess(),
            test_contents->GetPrimaryMainFrame()->GetProcess());
  // Note that committing with the extension origin wouldn't be possible when
  // targeting an incognito window (see also IncognitoApiTest.Incognito test).
  EXPECT_EQ(extension_origin, test_frame->GetLastCommittedOrigin());
}

// Tests updating a URL of a web tab to an about:newtab.  Verify that the new
// frame is placed in the correct process, has the correct origin and that no
// DCHECKs are hit anywhere.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsUpdate_WebToAboutNewTab) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const extensions::Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII("../simple_with_file"));
  ASSERT_TRUE(extension);
  GURL extension_url = extension->GetResourceURL("file.html");
  url::Origin extension_origin = url::Origin::Create(extension_url);
  GURL web_url = embedded_test_server()->GetURL("/title1.html");
  url::Origin web_origin = url::Origin::Create(web_url);

  // https://crbug.com/40155847: about:version is rewritten to chrome://version
  // when entered in the omnibox or used in a bookmark.  Such rewriting is
  // definitely undesirable for http-initiated navigations (see r818969), but
  // it is less clear what should happen in extension-initiated navigations.
  GURL about_newtab_url = GURL("about:newtab");

  // The expected URL depends on the device form factor and not on platform,
  // as Desktop Android now points to chrome://new-tab-page/.
  GURL chrome_newtab_url =
      (ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_DESKTOP)
          ? GURL("chrome://new-tab-page/")
          : GURL("chrome-native://newtab/");

  // Navigate a tab to an extension page.
  content::WebContents* extension_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(extension_contents, extension_url));
  EXPECT_EQ(
      extension_origin,
      extension_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin());

  // Create another tab and navigate it to a web page.
  content::WebContents* test_contents = nullptr;
  {
    content::WebContentsAddedObserver test_contents_observer;
    GetTabListInterface()->OpenTab(web_url, -1);
    test_contents = test_contents_observer.GetWebContents();
    content::WaitForLoadStop(test_contents);
  }

  // Use |chrome.tabs.update| API to navigate |test_contents| to an about:newtab
  // URL.
  {
    content::TestNavigationObserver nav_observer(test_contents, 1);
    int test_tab_id = ExtensionTabUtil::GetTabId(test_contents);
    content::ExecuteScriptAsync(
        extension_contents,
        content::JsReplace("chrome.tabs.update($1, { url: $2 })", test_tab_id,
                           about_newtab_url));
    nav_observer.WaitForNavigationFinished();
    EXPECT_TRUE(nav_observer.last_navigation_succeeded());
    EXPECT_EQ(chrome_newtab_url, nav_observer.last_navigation_url());
  }

  // Verify the origin and process of the about:newtab tab.
  content::RenderFrameHost* test_frame = test_contents->GetPrimaryMainFrame();
  EXPECT_EQ(chrome_newtab_url, test_frame->GetLastCommittedURL());

  if (ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_DESKTOP) {
    EXPECT_EQ(url::Origin::Create(chrome_newtab_url),
              test_frame->GetLastCommittedOrigin());
  } else {
    // "chrome-native://newtab/" has an opaque origin.
    EXPECT_TRUE(test_frame->GetLastCommittedOrigin().opaque());
  }

  EXPECT_NE(extension_contents->GetPrimaryMainFrame()->GetProcess(),
            test_contents->GetPrimaryMainFrame()->GetProcess());
}

// Tests updating a URL of a web tab to a non-web-accessible-resource of an
// extension - such navigation should be allowed.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsUpdate_WebToNonWAR) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const extensions::Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII("../simple_with_file"));
  ASSERT_TRUE(extension);
  GURL extension_url = extension->GetResourceURL("file.html");
  url::Origin extension_origin = url::Origin::Create(extension_url);
  GURL web_url = embedded_test_server()->GetURL("/title1.html");
  url::Origin web_origin = url::Origin::Create(web_url);
  GURL non_war_url = extension_url;

  // Navigate a tab to an extension page.
  content::WebContents* extension_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(extension_contents, extension_url));
  EXPECT_EQ(
      extension_origin,
      extension_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin());

  // Create another tab and navigate it to a web page.
  content::WebContents* test_contents = nullptr;
  {
    content::WebContentsAddedObserver test_contents_observer;
    GetTabListInterface()->OpenTab(web_url, -1);
    test_contents = test_contents_observer.GetWebContents();
    content::WaitForLoadStop(test_contents);
  }
  EXPECT_EQ(web_origin,
            test_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin());
  EXPECT_NE(extension_contents->GetPrimaryMainFrame()->GetProcess(),
            test_contents->GetPrimaryMainFrame()->GetProcess());

  // Use |chrome.tabs.update| API to navigate |test_contents| to a
  // non-web-accessible-resource of an extension.
  {
    content::TestNavigationObserver nav_observer(test_contents, 1);
    int test_tab_id = ExtensionTabUtil::GetTabId(test_contents);
    content::ExecuteScriptAsync(
        extension_contents,
        content::JsReplace("chrome.tabs.update($1, { url: $2 })", test_tab_id,
                           non_war_url));
    nav_observer.WaitForNavigationFinished();
    EXPECT_TRUE(nav_observer.last_navigation_succeeded());
    EXPECT_EQ(non_war_url, nav_observer.last_navigation_url());
  }

  // Verify the origin and process of the navigated tab.
  content::RenderFrameHost* test_frame = test_contents->GetPrimaryMainFrame();
  EXPECT_EQ(non_war_url, test_frame->GetLastCommittedURL());
  EXPECT_EQ(extension_origin, test_frame->GetLastCommittedOrigin());
  EXPECT_EQ(extension_contents->GetPrimaryMainFrame()->GetProcess(),
            test_contents->GetPrimaryMainFrame()->GetProcess());
}

#if BUILDFLAG(ENABLE_EXTENSIONS)

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       ExtensionAPICannotCreateWindowForDevtools) {
  DevToolsWindow* devtools = DevToolsWindowTesting::OpenDevToolsWindowSync(
      GetTabListInterface()->GetTab(0)->GetContents(), false /* is_docked */);
  auto function = base::MakeRefCounted<WindowsCreateFunction>();
  scoped_refptr<const Extension> extension(ExtensionBuilder("Test").Build());
  function->set_extension(extension.get());

  EXPECT_TRUE(base::MatchPattern(
      utils::RunFunctionAndReturnError(
          function.get(),
          base::StringPrintf(
              R"([{"tabId": %d}])",
              ExtensionTabUtil::GetTabId(
                  DevToolsWindowTesting::Get(devtools)->main_web_contents())),
          DevToolsWindowTesting::Get(devtools)->browser()->GetProfile()),
      tabs_constants::kNotAllowedForDevToolsError));

  DevToolsWindowTesting::CloseDevToolsWindowSync(devtools);
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, ExtensionAPICannotMoveDevtoolsTab) {
  DevToolsWindow* devtools = DevToolsWindowTesting::OpenDevToolsWindowSync(
      GetTabListInterface()->GetTab(0)->GetContents(), false /* is_docked */);
  auto function = base::MakeRefCounted<TabsMoveFunction>();

  EXPECT_TRUE(base::MatchPattern(
      utils::RunFunctionAndReturnError(
          function.get(),
          base::StringPrintf(
              R"([%d, {"index": -1}])",
              ExtensionTabUtil::GetTabId(
                  DevToolsWindowTesting::Get(devtools)->main_web_contents())),
          DevToolsWindowTesting::Get(devtools)->browser()->GetProfile()),
      tabs_constants::kNotAllowedForDevToolsError));

  DevToolsWindowTesting::CloseDevToolsWindowSync(devtools);
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, ExtensionAPICannotGroupDevtoolsTab) {
  ASSERT_TRUE(browser()->tab_strip_model()->SupportsTabGroups());

  DevToolsWindow* devtools = DevToolsWindowTesting::OpenDevToolsWindowSync(
      GetTabListInterface()->GetTab(0)->GetContents(), false /* is_docked */);
  auto function = base::MakeRefCounted<TabsGroupFunction>();

  EXPECT_TRUE(base::MatchPattern(
      utils::RunFunctionAndReturnError(
          function.get(),
          base::StringPrintf(
              R"([{"tabIds": %d}])",
              ExtensionTabUtil::GetTabId(
                  DevToolsWindowTesting::Get(devtools)->main_web_contents())),
          DevToolsWindowTesting::Get(devtools)->browser()->GetProfile()),
      tabs_constants::kNotAllowedForDevToolsError));

  DevToolsWindowTesting::CloseDevToolsWindowSync(devtools);
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       ExtensionAPICannotDiscardDevtoolsTab) {
  DevToolsWindow* devtools = DevToolsWindowTesting::OpenDevToolsWindowSync(
      GetTabListInterface()->GetTab(0)->GetContents(), false /* is_docked */);
  auto function = base::MakeRefCounted<TabsDiscardFunction>();

  EXPECT_TRUE(base::MatchPattern(
      utils::RunFunctionAndReturnError(
          function.get(),
          base::StringPrintf(
              "[%d]",
              ExtensionTabUtil::GetTabId(
                  DevToolsWindowTesting::Get(devtools)->main_web_contents())),
          DevToolsWindowTesting::Get(devtools)->browser()->GetProfile()),
      tabs_constants::kNotAllowedForDevToolsError));

  DevToolsWindowTesting::CloseDevToolsWindowSync(devtools);
}

#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

// Bug fix for crbug.com/40055468. Ensure that an extension can't update the tab
// strip while a tab drag is in progress.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, IsTabStripEditable) {
  // Add a couple of web contents to the browser and get their tab IDs.
  NavigateToURLInNewTab(GURL(url::kAboutBlankURL));

  constexpr int kNumTabs = 2;
  ASSERT_EQ(kNumTabs, GetTabListInterface()->GetTabCount());

  std::vector<int> tab_ids;
  std::vector<content::WebContents*> web_contentses;
  for (int i = 0; i < kNumTabs; ++i) {
    content::WebContents* contents =
        GetTabListInterface()->GetTab(i)->GetContents();
    tab_ids.push_back(ExtensionTabUtil::GetTabId(contents));
    web_contentses.push_back(contents);
  }

  ASSERT_TRUE(ExtensionTabUtil::IsTabStripEditable(*profile()));
  scoped_refptr<const Extension> extension(
      ExtensionBuilder("Test").AddAPIPermission("tabs").Build());

  // Succeed while tab drag not in progress.
  {
    std::string args = base::StringPrintf("[{\"tabs\": [%d]}]", 0);
    scoped_refptr<TabsHighlightFunction> function =
        base::MakeRefCounted<TabsHighlightFunction>();
    function->set_extension(extension.get());
    ASSERT_TRUE(utils::RunFunction(function.get(), args, profile(),
                                   utils::FunctionMode::kNone));
  }

  // Disable tab list editing. This simulates a tab drag without actually
  // performing a drag.
  base::AutoReset<bool> disable_tab_list_editing =
      ExtensionTabUtil::DisableTabListEditingForTesting();

  ASSERT_FALSE(ExtensionTabUtil::IsTabStripEditable(*profile()));

  // Succeed with updates that don't interact with the tab strip model.
  {
    const char* url = "https://example.com/";
    std::string args =
        base::StringPrintf("[%d, {\"url\": \"%s\"}]", tab_ids[0], url);
    scoped_refptr<TabsUpdateFunction> function =
        base::MakeRefCounted<TabsUpdateFunction>();
    function->set_extension(extension.get());
    std::optional<base::Value> value = utils::RunFunctionAndReturnSingleResult(
        function.get(), args, profile(), utils::FunctionMode::kNone);
    ASSERT_TRUE(value && value->is_dict());
    EXPECT_EQ(*value->GetDict().FindString(tabs_constants::kPendingUrlKey),
              url);
  }

  // Succeed while edit in progress and calling chrome.tabs.query.
  {
    const char* args = "[{}]";
    scoped_refptr<TabsQueryFunction> function =
        base::MakeRefCounted<TabsQueryFunction>();
    function->set_extension(extension.get());
    ASSERT_TRUE(utils::RunFunction(function.get(), args, profile(),
                                   utils::FunctionMode::kNone));
  }

  // Succeed while edit in progress and calling chrome.tabs.get.
  {
    std::string args = base::StringPrintf("[%d]", tab_ids[0]);
    scoped_refptr<TabsGetFunction> function =
        base::MakeRefCounted<TabsGetFunction>();
    function->set_extension(extension.get());
    ASSERT_TRUE(utils::RunFunction(function.get(), args, profile(),
                                   utils::FunctionMode::kNone));
  }

  // Bug fix for crbug.com/40055542. Error updating tabs while drag in progress.
  {
    std::string args =
        base::StringPrintf("[%d, {\"highlighted\": true}]", tab_ids[1]);
    auto function = base::MakeRefCounted<TabsUpdateFunction>();
    function->set_extension(extension.get());
    std::string error =
        utils::RunFunctionAndReturnError(function.get(), args, profile());
    EXPECT_EQ(ExtensionTabUtil::kTabStripNotEditableError, error);
  }

  // Error highlighting tab while drag in progress.
  {
    std::string args = base::StringPrintf("[{\"tabs\": [%d]}]", tab_ids[0]);
    auto function = base::MakeRefCounted<TabsHighlightFunction>();
    function->set_extension(extension.get());
    std::string error = utils::RunFunctionAndReturnError(
        function.get(), args, profile(), utils::FunctionMode::kNone);
    EXPECT_EQ(ExtensionTabUtil::kTabStripNotEditableError, error);
  }

  // Bug fix for crbug.com/40055487. Tab group modification during drag.
  {
    std::string args = base::StringPrintf("[{\"tabIds\": [%d]}]", tab_ids[0]);
    scoped_refptr<TabsGroupFunction> function =
        base::MakeRefCounted<TabsGroupFunction>();
    function->set_extension(extension.get());
    std::string error =
        utils::RunFunctionAndReturnError(function.get(), args, profile());
    EXPECT_EQ(ExtensionTabUtil::kTabStripNotEditableError, error);
  }

  // TODO(crbug.com/493957479): Consider adding tests for drag cancellation.
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, QueryWithoutTabsPermission) {
  ASSERT_TRUE(embedded_test_server()->Start());
  auto tab_urls = std::to_array<GURL>({
      embedded_test_server()->GetURL("www.google.com", "/empty.html"),
      embedded_test_server()->GetURL("www.example.com", "/empty.html"),
      embedded_test_server()->GetURL("www.google.com", "/empty.html"),
  });
  auto tab_titles =
      std::to_array<std::string>({"", "Sample title", "Sample title"});

  // Add 3 web contentses to the browser.
  std::array<content::WebContents*, std::size(tab_urls)> web_contentses;
  for (size_t i = 0; i < std::size(tab_urls); ++i) {
    tabs::TabInterface* tab = GetTabListInterface()->OpenTab(tab_urls[i], -1);
    content::WebContents* raw_web_contents = tab->GetContents();
    web_contentses[i] = raw_web_contents;
    content::WaitForLoadStop(raw_web_contents);
    raw_web_contents->GetController().GetVisibleEntry()->SetTitle(
        base::ASCIIToUTF16(tab_titles[i]));
  }

  const char* kTitleAndURLQueryInfo =
      "[{\"title\": \"Sample title\", \"url\": \"*://www.google.com/*\"}]";

  // An extension without "tabs" permission will see none of the 3 tabs.
  scoped_refptr<const Extension> extension = ExtensionBuilder("Test").Build();
  base::ListValue tabs_list_without_permission =
      RunQueryFunction(extension.get(), kTitleAndURLQueryInfo);
  EXPECT_EQ(0u, tabs_list_without_permission.size());

  // An extension with "tabs" permission however will see the third tab.
  scoped_refptr<const Extension> extension_with_permission =
      ExtensionBuilder()
          .SetManifest(
              base::DictValue()
                  .Set("name", "Extension with tabs permission")
                  .Set("version", "1.0")
                  .Set("manifest_version", 3)
                  .Set("permissions", base::ListValue().Append("tabs")))
          .Build();
  base::ListValue tabs_list_with_permission =
      RunQueryFunction(extension_with_permission.get(), kTitleAndURLQueryInfo);
  ASSERT_EQ(1u, tabs_list_with_permission.size());

  const base::Value& third_tab_info = tabs_list_with_permission[0];
  ASSERT_TRUE(third_tab_info.is_dict());
  std::optional<int> third_tab_id = third_tab_info.GetDict().FindInt("id");
  EXPECT_EQ(ExtensionTabUtil::GetTabId(web_contentses[2]), third_tab_id);
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, QueryWithHostPermission) {
  ASSERT_TRUE(embedded_test_server()->Start());
  auto tab_urls = std::to_array<GURL>({
      embedded_test_server()->GetURL("www.google.com", "/empty.html"),
      embedded_test_server()->GetURL("www.example.com", "/empty.html"),
      embedded_test_server()->GetURL("www.google.com", "/test.html"),
  });
  auto tab_titles =
      std::to_array<std::string>({"", "Sample title", "Sample title"});

  // Add 3 web contentses to the browser.
  std::array<content::WebContents*, std::size(tab_urls)> web_contentses;
  for (size_t i = 0; i < std::size(tab_urls); ++i) {
    tabs::TabInterface* tab = GetTabListInterface()->OpenTab(tab_urls[i], -1);
    content::WebContents* raw_web_contents = tab->GetContents();
    web_contentses[i] = raw_web_contents;
    content::WaitForLoadStop(raw_web_contents);
    raw_web_contents->GetController().GetVisibleEntry()->SetTitle(
        base::ASCIIToUTF16(tab_titles[i]));
  }

  const char* kTitleAndURLQueryInfo =
      "[{\"title\": \"Sample title\", \"url\": \"*://www.google.com/*\"}]";

  // An extension with "host" permission will only see the third tab.
  scoped_refptr<const Extension> extension_with_permission =
      ExtensionBuilder()
          .SetManifest(
              base::DictValue()
                  .Set("name", "Extension with tabs permission")
                  .Set("version", "1.0")
                  .Set("manifest_version", 3)
                  .Set("host_permissions",
                       base::ListValue().Append("*://www.google.com/*")))
          .Build();

  {
    base::ListValue tabs_list_with_permission = RunQueryFunction(
        extension_with_permission.get(), kTitleAndURLQueryInfo);
    ASSERT_EQ(1u, tabs_list_with_permission.size());

    const base::Value& third_tab_info = tabs_list_with_permission[0];
    ASSERT_TRUE(third_tab_info.is_dict());
    std::optional<int> third_tab_id = third_tab_info.GetDict().FindInt("id");
    EXPECT_EQ(ExtensionTabUtil::GetTabId(web_contentses[2]), third_tab_id);
  }

  // Try the same without title, first and third tabs will match.
  const char* kURLQueryInfo = "[{\"url\": \"*://www.google.com/*\"}]";
  {
    base::ListValue tabs_list_with_permission =
        RunQueryFunction(extension_with_permission.get(), kURLQueryInfo);
    ASSERT_EQ(2u, tabs_list_with_permission.size());

    const base::Value& first_tab_info = tabs_list_with_permission[0];
    ASSERT_TRUE(first_tab_info.is_dict());
    const base::Value& third_tab_info = tabs_list_with_permission[1];
    ASSERT_TRUE(third_tab_info.is_dict());

    std::vector<int> expected_tabs_ids;
    expected_tabs_ids.push_back(ExtensionTabUtil::GetTabId(web_contentses[0]));
    expected_tabs_ids.push_back(ExtensionTabUtil::GetTabId(web_contentses[2]));

    std::optional<int> first_tab_id = first_tab_info.GetDict().FindInt("id");
    ASSERT_TRUE(first_tab_id);
    EXPECT_TRUE(std::ranges::contains(expected_tabs_ids, *first_tab_id));

    std::optional<int> third_tab_id = third_tab_info.GetDict().FindInt("id");
    ASSERT_TRUE(third_tab_id);
    EXPECT_TRUE(std::ranges::contains(expected_tabs_ids, *third_tab_id));
  }
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       QueryPermissionsWithPendingNavigation) {
  net::test_server::ControllableHttpResponse response(embedded_test_server(),
                                                      "/slow");
  ASSERT_TRUE(embedded_test_server()->Start());

  // Constants for testing.
  static constexpr char kHostA[] = "a.example";
  static constexpr char kHostB[] = "b.example";
  static constexpr char kTitleA[] = "Site A Title";
  static constexpr char kTitleB[] = "Site B Title";
  // Query templates.
  constexpr char kTitleQuery[] = R"([{"title": "%s"}])";
  constexpr char kUrlQuery[] = R"([{"url": "*://%s/*"}])";
  constexpr char kCombinedQuery[] = R"([{"title": "%s", "url": "*://%s/*"}])";

  auto count_matches = [&](const Extension* ext,
                           const std::string& query_json) {
    return RunQueryFunction(ext, query_json.c_str()).size();
  };

  const GURL url_a = embedded_test_server()->GetURL(kHostA, "/empty.html");
  const GURL url_b = embedded_test_server()->GetURL(kHostB, "/slow");

  // Set up the initial tab.
  tabs::TabInterface* tab = GetTabListInterface()->OpenTab(url_a, -1);
  ASSERT_TRUE(tab);
  content::WebContents* web_contents = tab->GetContents();
  content::WaitForLoadStop(web_contents);
  web_contents->GetController().GetVisibleEntry()->SetTitle(
      base::ASCIIToUTF16(std::string(kTitleA)));
  EXPECT_EQ(url_a, web_contents->GetLastCommittedURL());
  EXPECT_EQ(kTitleA, base::UTF16ToUTF8(web_contents->GetTitle()));

  // Build test extensions with distinct permission scopes.
  auto extension_a =
      ExtensionBuilder("ExtensionA")
          .AddHostPermission(base::StringPrintf("*://%s/*", kHostA))
          .Build();
  auto extension_b =
      ExtensionBuilder("ExtensionB")
          .AddHostPermission(base::StringPrintf("*://%s/*", kHostB))
          .Build();
  auto extension_tabs =
      ExtensionBuilder("TabsPermission").AddAPIPermission("tabs").Build();

  // Start in-flight browser-initiated navigation to url_b.
  content::NavigationController::LoadURLParams params(url_b);
  params.transition_type = ui::PAGE_TRANSITION_TYPED;
  web_contents->GetController().LoadURLWithParams(params);
  response.WaitForRequest();

  // Verify that the committed URL and title have not yet been updated to url_b.
  EXPECT_EQ(url_a, web_contents->GetLastCommittedURL());
  EXPECT_EQ(url_b, web_contents->GetVisibleURL());
  EXPECT_EQ(kTitleA, base::UTF16ToUTF8(web_contents->GetTitle()));

  {
    SCOPED_TRACE("Before navigation (A committed, B pending)");

    // Extension A: matches committed A info, but cannot see pending URL for B.
    EXPECT_EQ(1u, count_matches(extension_a.get(),
                                base::StringPrintf(kTitleQuery, kTitleA)));
    EXPECT_EQ(1u, count_matches(extension_a.get(),
                                base::StringPrintf(kUrlQuery, kHostA)));
    EXPECT_EQ(0u, count_matches(extension_a.get(),
                                base::StringPrintf(kUrlQuery, kHostB)));

    // Extension B: can match its pending URL, but cannot see committed title or
    // URL from A.
    EXPECT_EQ(0u, count_matches(extension_b.get(),
                                base::StringPrintf(kUrlQuery, kHostA)));
    EXPECT_EQ(1u, count_matches(extension_b.get(),
                                base::StringPrintf(kUrlQuery, kHostB)));
    // Bug fix for crbug.com/513741326: Cross-origin check (B cannot see A's
    // committed info).
    EXPECT_EQ(0u, count_matches(extension_b.get(),
                                base::StringPrintf(kTitleQuery, kTitleA)));
    EXPECT_EQ(
        0u, count_matches(extension_b.get(),
                          base::StringPrintf(kCombinedQuery, kTitleA, kHostB)));

    // Tabs extension: has global access to all titles and URLs.
    EXPECT_EQ(1u, count_matches(extension_tabs.get(),
                                base::StringPrintf(kTitleQuery, kTitleA)));
    EXPECT_EQ(1u, count_matches(extension_tabs.get(),
                                base::StringPrintf(kUrlQuery, kHostA)));
    EXPECT_EQ(1u, count_matches(extension_tabs.get(),
                                base::StringPrintf(kUrlQuery, kHostB)));
  }

  // Complete the navigation.
  response.Send(
      base::StringPrintf("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n\r\n"
                         "<html><head><title>%s</title></head></html>",
                         kTitleB));
  response.Done();
  content::WaitForLoadStop(web_contents);

  // Verify that the committed URL and title have been updated to url_b.
  EXPECT_EQ(url_b, web_contents->GetLastCommittedURL());
  EXPECT_EQ(url_b, web_contents->GetVisibleURL());
  EXPECT_EQ(kTitleB, base::UTF16ToUTF8(web_contents->GetTitle()));

  {
    SCOPED_TRACE("After navigation (B committed)");

    // Extension A no longer matches anything on this tab.
    EXPECT_EQ(0u, count_matches(extension_a.get(),
                                base::StringPrintf(kTitleQuery, kTitleB)));
    EXPECT_EQ(0u, count_matches(extension_a.get(),
                                base::StringPrintf(kUrlQuery, kHostB)));

    // Extension B now matches committed B title and URL.
    EXPECT_EQ(1u, count_matches(extension_b.get(),
                                base::StringPrintf(kTitleQuery, kTitleB)));
    EXPECT_EQ(1u, count_matches(extension_b.get(),
                                base::StringPrintf(kUrlQuery, kHostB)));
  }
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, QueryWithPolicyBlockedHost) {
  ASSERT_TRUE(embedded_test_server()->Start());
  auto tab_urls = std::to_array<GURL>({
      embedded_test_server()->GetURL("www.google.com", "/empty.html"),
      embedded_test_server()->GetURL("www.example.com", "/empty.html"),
  });
  auto tab_titles =
      std::to_array<std::string>({"Sample title", "Sample title"});

  std::array<content::WebContents*, std::size(tab_urls)> web_contentses;
  for (size_t i = 0; i < std::size(tab_urls); ++i) {
    tabs::TabInterface* tab = GetTabListInterface()->OpenTab(tab_urls[i], -1);
    content::WebContents* raw_web_contents = tab->GetContents();
    web_contentses[i] = raw_web_contents;
    content::WaitForLoadStop(raw_web_contents);
    raw_web_contents->GetController().GetVisibleEntry()->SetTitle(
        base::ASCIIToUTF16(tab_titles[i]));
  }

  scoped_refptr<const Extension> extension =
      ExtensionBuilder()
          .SetManifest(base::DictValue()
                           .Set("name", "Extension with host permissions")
                           .Set("version", "1.0")
                           .Set("manifest_version", 3)
                           .Set("host_permissions",
                                base::ListValue()
                                    .Append("*://www.google.com/*")
                                    .Append("*://www.example.com/*")))
          .Build();

  URLPatternSet policy_blocked_hosts;
  policy_blocked_hosts.AddOrigin(Extension::kValidHostPermissionSchemes,
                                 GURL("http://www.google.com"));
  extension->permissions_data()->SetPolicyHostRestrictions(policy_blocked_hosts,
                                                           URLPatternSet());

  // Query for www.google.com tabs should return 0 tabs due to policy
  // restriction.
  const char* kBlockedURLQueryInfo = "[{\"url\": \"*://www.google.com/*\"}]";
  base::ListValue blocked_tabs =
      RunQueryFunction(extension.get(), kBlockedURLQueryInfo);
  EXPECT_EQ(0u, blocked_tabs.size());

  // Query with title on blocked host should not match.
  const char* kBlockedTitleQueryInfo =
      "[{\"title\": \"Sample title\", \"url\": \"*://www.google.com/*\"}]";
  base::ListValue blocked_title_tabs =
      RunQueryFunction(extension.get(), kBlockedTitleQueryInfo);
  EXPECT_EQ(0u, blocked_title_tabs.size());

  // Query for unblocked www.example.com should match.
  const char* kAllowedURLQueryInfo = "[{\"url\": \"*://www.example.com/*\"}]";
  base::ListValue allowed_tabs =
      RunQueryFunction(extension.get(), kAllowedURLQueryInfo);
  EXPECT_EQ(1u, allowed_tabs.size());
  if (!allowed_tabs.empty()) {
    EXPECT_TRUE(allowed_tabs[0].is_dict());
    EXPECT_EQ(ExtensionTabUtil::GetTabId(web_contentses[1]),
              allowed_tabs[0].GetDict().FindInt("id"));
  }
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       QueryExtensionOwnOriginWithoutTabsPermission) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("Extension own origin").Build();

  GURL options_url = extension->GetResourceURL("options.html");
  tabs::TabInterface* tab = GetTabListInterface()->OpenTab(options_url, -1);
  content::WebContents* raw_web_contents = tab->GetContents();
  content::WaitForLoadStop(raw_web_contents);

  std::string query_info = base::StringPrintf(
      "[{\"url\": \"chrome-extension://%s/*\"}]", extension->id().c_str());
  base::ListValue tabs_list =
      RunQueryFunction(extension.get(), query_info.c_str());
  EXPECT_EQ(1u, tabs_list.size());
  if (!tabs_list.empty()) {
    EXPECT_TRUE(tabs_list[0].is_dict());
    EXPECT_EQ(ExtensionTabUtil::GetTabId(raw_web_contents),
              tabs_list[0].GetDict().FindInt("id"));
  }
}

#if BUILDFLAG(ENABLE_PDF)
// Test that using the PDF extension for tab updates is treated as a
// renderer-initiated navigation. crbug.com/40085816
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, PDFExtensionNavigation) {
  auto manifest = base::DictValue()
                      .Set("name", "pdfext")
                      .Set("description", "desc")
                      .Set("version", "0.1")
                      .Set("manifest_version", 3)
                      .Set("permissions", base::ListValue().Append("tabs"));
  scoped_refptr<const Extension> extension =
      ExtensionBuilder()
          .SetManifest(std::move(manifest))
          .SetID(extension_misc::kPdfExtensionId)
          .Build();
  ASSERT_TRUE(extension);

  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL kGoogle =
      embedded_test_server()->GetURL("www.google.com", "/empty.html");
  tabs::TabInterface* tab = GetTabListInterface()->OpenTab(kGoogle, -1);
  content::WebContents* raw_web_contents = tab->GetContents();
  content::WaitForLoadStop(raw_web_contents);

  EXPECT_EQ(kGoogle, raw_web_contents->GetLastCommittedURL());
  EXPECT_EQ(kGoogle, raw_web_contents->GetVisibleURL());

  int tab_id = ExtensionTabUtil::GetTabId(raw_web_contents);
  std::string args =
      base::StringPrintf(R"([%d, {"url":"http://example.com"}])", tab_id);
  std::ignore = RunUpdateFunction(extension.get(), args);

  EXPECT_EQ(kGoogle, raw_web_contents->GetLastCommittedURL());
  EXPECT_EQ(kGoogle, raw_web_contents->GetVisibleURL());
}
#endif  // BUILDFLAG(ENABLE_PDF)

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsMoveNonExistentTab) {
  constexpr int kNonExistentTabId = 999999;
  auto function = base::MakeRefCounted<TabsMoveFunction>();
  EXPECT_EQ(utils::RunFunctionAndReturnError(
                function.get(),
                base::StringPrintf(R"([%d, {"index": 0}])", kNonExistentTabId),
                profile()),
            ErrorUtils::FormatErrorMessage(
                kTabNotFoundError, base::NumberToString(kNonExistentTabId)));
}

// Test that the tabs.move() function correctly rearranges sets of tabs within a
// single window.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsMoveWithinWindow) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("MoveWithinWindowTest").Build();

  // Continue adding tabs until there are `kNumTabs` tabs.
  constexpr int kNumTabs = 5;
  auto [tab_ids, web_contentses] =
      CreateAndGetTabData(GetTabListInterface(), kNumTabs);

  ASSERT_EQ(kNumTabs, GetTabListInterface()->GetTabCount());

  // Use the TabsMoveFunction to move tabs 0, 2, and 4 to index 1.
  auto function = base::MakeRefCounted<TabsMoveFunction>();
  function->set_extension(extension.get());
  constexpr char kFormatArgs[] = R"([[%d, %d, %d], {"index": 1}])";
  const std::string args =
      base::StringPrintf(kFormatArgs, tab_ids[0], tab_ids[2], tab_ids[4]);
  ASSERT_TRUE(utils::RunFunction(function.get(), args, profile(),
                                 utils::FunctionMode::kNone));

  TabListInterface* tab_list = GetTabListInterface();
  EXPECT_EQ(tab_list->GetTab(0)->GetContents(), web_contentses[1]);
  EXPECT_EQ(tab_list->GetTab(1)->GetContents(), web_contentses[0]);
  EXPECT_EQ(tab_list->GetTab(2)->GetContents(), web_contentses[2]);
  EXPECT_EQ(tab_list->GetTab(3)->GetContents(), web_contentses[4]);
  EXPECT_EQ(tab_list->GetTab(4)->GetContents(), web_contentses[3]);
}

// Test that the tabs.move() function correctly rearranges sets of tabs across
// windows.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsMoveAcrossWindows) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("MoveAcrossWindowTest").Build();

  TabListInterface* tab_list1 = GetTabListInterface();

  // Continue adding tabs until there are `kNumTabs` tabs.
  constexpr int kNumTabs = 5;
  auto [tab_ids, web_contentses] = CreateAndGetTabData(tab_list1, kNumTabs);

  ASSERT_EQ(kNumTabs, tab_list1->GetTabCount());

  // Create a new window with three tabs.
  BrowserWindowInterface* window_2 =
      CreateBrowserWindowWithType(BrowserWindowInterface::Type::TYPE_NORMAL);
  auto window_2_id = ExtensionTabUtil::GetWindowId(window_2);
  TabListInterface* tab_list2 = TabListInterface::From(window_2);

  constexpr int kNumTabs2 = 3;
  auto [tab_ids2, web_contentses2] = CreateAndGetTabData(tab_list2, kNumTabs2);
  ASSERT_EQ(kNumTabs2, tab_list2->GetTabCount());

  constexpr int kNumTabsMovedAcrossWindows = 3;
  auto function = base::MakeRefCounted<TabsMoveFunction>();
  function->set_extension(extension.get());
  constexpr char kFormatArgs[] =
      R"([[%d, %d, %d, %d], {"windowId": %d, "index": 1}])";
  const std::array<int, 4> moved_tab_ids = {tab_ids2[2], tab_ids[0], tab_ids[2],
                                            tab_ids[4]};
  const std::string args =
      base::StringPrintf(kFormatArgs, moved_tab_ids[0], moved_tab_ids[1],
                         moved_tab_ids[2], moved_tab_ids[3], window_2_id);
  base::ListValue moved_tabs = utils::ToList(
      utils::RunFunctionAndReturnSingleResult(function.get(), args, profile()));

  ASSERT_EQ(moved_tab_ids.size(), moved_tabs.size());
  for (size_t i = 0; i < moved_tab_ids.size(); ++i) {
    const base::DictValue& tab = moved_tabs[i].GetDict();
    EXPECT_EQ(moved_tab_ids[i], utils::GetInteger(tab, "id"));
    EXPECT_EQ(window_2_id, utils::GetInteger(tab, "windowId"));
    EXPECT_EQ(static_cast<int>(i) + 1, utils::GetInteger(tab, "index"));
  }

  ASSERT_EQ(kNumTabs2 + kNumTabsMovedAcrossWindows, tab_list2->GetTabCount());
  EXPECT_EQ(tab_list2->GetTab(1)->GetContents(), web_contentses2[2]);
  EXPECT_EQ(tab_list2->GetTab(2)->GetContents(), web_contentses[0]);
  EXPECT_EQ(tab_list2->GetTab(3)->GetContents(), web_contentses[2]);
  EXPECT_EQ(tab_list2->GetTab(4)->GetContents(), web_contentses[4]);
}

// Tests that moving the only tab of the caller's window to WINDOW_ID_CURRENT
// leaves it in that window.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsMoveOnlyTabToCurrentWindow) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("MoveOnlyTabToCurrentWindowTest").Build();
  BrowserWindowInterface* window = browser_window_interface();
  TabListInterface* tab_list = TabListInterface::From(window);
  ASSERT_EQ(1, tab_list->GetTabCount());
  content::WebContents* contents = tab_list->GetTab(0)->GetContents();

  base::DictValue tab =
      RunMoveFunction(extension.get(), ExtensionTabUtil::GetTabId(contents),
                      base::StringPrintf(R"({"windowId": %d, "index": 0})",
                                         api::windows::WINDOW_ID_CURRENT),
                      window);

  EXPECT_EQ(ExtensionTabUtil::GetWindowId(window),
            utils::GetInteger(tab, "windowId"));
  EXPECT_EQ(0, utils::GetInteger(tab, "index"));
  EXPECT_EQ(contents, tab_list->GetTab(0)->GetContents());
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       TabsMoveAcrossWindowsShouldRespectGroupContiguity) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("MoveAcrossWindowWithInvalidIndexTest").Build();

  TabListInterface* tab_list1 = GetTabListInterface();
  // original browser has 1 tab, add 4 to make 5.
  std::vector<int> tab_ids1 = CreateAndGetTabData(tab_list1, 5).tab_ids;

  constexpr int kNumTabs = 5;
  ASSERT_EQ(kNumTabs, tab_list1->GetTabCount());

  // Create a new window with three tabs.
  BrowserWindowInterface* window_2 =
      CreateBrowserWindowWithType(BrowserWindowInterface::Type::TYPE_NORMAL);
  auto window_2_id = ExtensionTabUtil::GetWindowId(window_2);
  TabListInterface* tab_list2 = TabListInterface::From(window_2);

  constexpr int kNumTabs2 = 3;
  CreateAndGetTabData(tab_list2, kNumTabs2);
  ASSERT_EQ(kNumTabs2, tab_list2->GetTabCount());

  tab_list2->CreateTabGroup(
      {tab_list2->GetTab(0)->GetHandle(), tab_list2->GetTab(1)->GetHandle()});

  int tab_extension_id = tab_ids1[2];

  // Attempt to move the tab at index 2 from `tab_list1` to the middle of a
  // group in `tab_list2`. This should return an error.
  auto function = base::MakeRefCounted<TabsMoveFunction>();
  function->set_extension(extension.get());
  constexpr char kFormatArgs[] = R"([[%d], {"windowId": %d, "index": 1}])";
  const std::string args =
      base::StringPrintf(kFormatArgs, tab_extension_id, window_2_id);

  std::string error = utils::RunFunctionAndReturnError(
      function.get(), args, profile(), utils::FunctionMode::kNone);
  EXPECT_EQ(tabs_constants::kInvalidTabIndexBreaksGroupContiguity, error);
}

// Tests that an index past the end of the window moves the tab to the end.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsMoveIndexPastEndMovesToEnd) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("MoveIndexPastEndTest").Build();
  TabListInterface* tab_list = GetTabListInterface();
  auto [tab_ids, web_contentses] = CreateAndGetTabData(tab_list, 3);

  base::DictValue tab =
      RunMoveFunction(extension.get(), tab_ids[0], R"({"index": 10000})");

  EXPECT_EQ(2, utils::GetInteger(tab, "index"));
  EXPECT_EQ(web_contentses[0], tab_list->GetTab(2)->GetContents());
}

// Tests that an index of -1 moves the tab to the end of the target window.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       TabsMoveNegativeIndexAcrossWindowsMovesToEnd) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("MoveNegativeIndexTest").Build();
  auto [tab_ids, web_contentses] =
      CreateAndGetTabData(GetTabListInterface(), 2);
  BrowserWindowInterface* window_2 =
      CreateBrowserWindowWithType(BrowserWindowInterface::Type::TYPE_NORMAL);
  TabListInterface* tab_list2 = TabListInterface::From(window_2);
  CreateAndGetTabData(tab_list2, 2);

  base::DictValue tab = RunMoveFunction(
      extension.get(), tab_ids[0],
      base::StringPrintf(R"({"windowId": %d, "index": -1})",
                         ExtensionTabUtil::GetWindowId(window_2)));

  EXPECT_EQ(2, utils::GetInteger(tab, "index"));
  ASSERT_EQ(3, tab_list2->GetTabCount());
  EXPECT_EQ(web_contentses[0], tab_list2->GetTab(2)->GetContents());
}

// Tests that moving an empty list of tabs fails.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsMoveEmptyTabListFails) {
  auto function = base::MakeRefCounted<TabsMoveFunction>();
  EXPECT_EQ("No tabs given.",
            utils::RunFunctionAndReturnError(
                function.get(), R"([[], {"index": 0}])", profile()));
}

// Tests that moving a tab within a window cannot cross the boundary between
// pinned and unpinned tabs; the index is clamped to that boundary instead.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsMovePinnedBoundaryWithinWindow) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("MovePinnedBoundaryTest").Build();
  TabListInterface* tab_list = GetTabListInterface();
  std::vector<int> tab_ids = CreateAndGetTabData(tab_list, 4).tab_ids;
  tab_list->PinTab(tab_list->GetTab(0)->GetHandle());
  tab_list->PinTab(tab_list->GetTab(1)->GetHandle());

  // [0p, 1p, 2, 3]: a pinned tab moved past the unpinned tabs stops at the end
  // of the pinned tabs.
  base::DictValue tab =
      RunMoveFunction(extension.get(), tab_ids[0], R"({"index": 3})");
  EXPECT_EQ(tab_ids[0], utils::GetInteger(tab, "id"));
  EXPECT_EQ(1, utils::GetInteger(tab, "index"));
  EXPECT_TRUE(utils::GetBoolean(tab, "pinned"));

  // [1p, 0p, 2, 3]: an unpinned tab moved before the pinned tabs stops at the
  // start of the unpinned tabs.
  tab = RunMoveFunction(extension.get(), tab_ids[3], R"({"index": 0})");
  EXPECT_EQ(tab_ids[3], utils::GetInteger(tab, "id"));
  EXPECT_EQ(2, utils::GetInteger(tab, "index"));
  EXPECT_FALSE(utils::GetBoolean(tab, "pinned"));

  // [1p, 0p, 3, 2]: -1 moves a pinned tab to the end of the pinned tabs.
  tab = RunMoveFunction(extension.get(), tab_ids[1], R"({"index": -1})");
  EXPECT_EQ(tab_ids[1], utils::GetInteger(tab, "id"));
  EXPECT_EQ(1, utils::GetInteger(tab, "index"));
  EXPECT_TRUE(utils::GetBoolean(tab, "pinned"));
}

// Android keeps a moved tab's pinned state.
#if !BUILDFLAG(IS_ANDROID)
// Tests that a pinned tab moved to another window is unpinned, and that a tab
// moved to another window is placed after that window's pinned tabs.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsMovePinnedBoundaryAcrossWindows) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("MovePinnedAcrossWindowsTest").Build();
  TabListInterface* tab_list1 = GetTabListInterface();
  const int window_1_id =
      ExtensionTabUtil::GetWindowId(browser_window_interface());
  std::vector<int> tab_ids1 = CreateAndGetTabData(tab_list1, 4).tab_ids;
  tab_list1->PinTab(tab_list1->GetTab(0)->GetHandle());
  tab_list1->PinTab(tab_list1->GetTab(1)->GetHandle());
  BrowserWindowInterface* window_2 =
      CreateBrowserWindowWithType(BrowserWindowInterface::Type::TYPE_NORMAL);
  const int window_2_id = ExtensionTabUtil::GetWindowId(window_2);
  TabListInterface* tab_list2 = TabListInterface::From(window_2);
  std::vector<int> tab_ids2 = CreateAndGetTabData(tab_list2, 3).tab_ids;
  tab_list2->PinTab(tab_list2->GetTab(0)->GetHandle());
  tab_list2->PinTab(tab_list2->GetTab(1)->GetHandle());

  // A pinned tab moved into the pinned region of another window is unpinned and
  // placed at the start of the unpinned tabs.
  base::DictValue tab = RunMoveFunction(
      extension.get(), tab_ids1[0],
      base::StringPrintf(R"({"windowId": %d, "index": 0})", window_2_id));
  EXPECT_EQ(tab_ids1[0], utils::GetInteger(tab, "id"));
  EXPECT_EQ(window_2_id, utils::GetInteger(tab, "windowId"));
  EXPECT_EQ(2, utils::GetInteger(tab, "index"));
  EXPECT_FALSE(utils::GetBoolean(tab, "pinned"));

  // A pinned tab moved past the pinned region of another window is unpinned and
  // keeps the requested index.
  tab = RunMoveFunction(
      extension.get(), tab_ids1[1],
      base::StringPrintf(R"({"windowId": %d, "index": 3})", window_2_id));
  EXPECT_EQ(tab_ids1[1], utils::GetInteger(tab, "id"));
  EXPECT_EQ(window_2_id, utils::GetInteger(tab, "windowId"));
  EXPECT_EQ(3, utils::GetInteger(tab, "index"));
  EXPECT_FALSE(utils::GetBoolean(tab, "pinned"));

  // An unpinned tab moved into the pinned region of another window is placed at
  // the start of the unpinned tabs.
  tab = RunMoveFunction(
      extension.get(), tab_ids1[2],
      base::StringPrintf(R"({"windowId": %d, "index": 0})", window_2_id));
  EXPECT_EQ(tab_ids1[2], utils::GetInteger(tab, "id"));
  EXPECT_EQ(window_2_id, utils::GetInteger(tab, "windowId"));
  EXPECT_EQ(2, utils::GetInteger(tab, "index"));
  EXPECT_FALSE(utils::GetBoolean(tab, "pinned"));

  // A pinned tab moved to another window at -1 is unpinned and appended.
  tab = RunMoveFunction(
      extension.get(), tab_ids2[0],
      base::StringPrintf(R"({"windowId": %d, "index": -1})", window_1_id));
  EXPECT_EQ(tab_ids2[0], utils::GetInteger(tab, "id"));
  EXPECT_EQ(window_1_id, utils::GetInteger(tab, "windowId"));
  ASSERT_EQ(2, tab_list1->GetTabCount());
  EXPECT_EQ(1, utils::GetInteger(tab, "index"));
  EXPECT_FALSE(utils::GetBoolean(tab, "pinned"));
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Tests that WINDOW_ID_CURRENT resolves to the calling extension's window, not
// to whichever window the OS last activated.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsMoveToCurrentWindow) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("MoveToCurrentWindowTest").Build();
  BrowserWindowInterface* window_1 = browser_window_interface();
  BrowserWindowInterface* window_2 =
      CreateBrowserWindowWithType(BrowserWindowInterface::Type::TYPE_NORMAL);
  CreateAndGetTabData(TabListInterface::From(window_1), 2);
  CreateAndGetTabData(TabListInterface::From(window_2), 2);

  // Call from each window in turn, so that one of the calls fails if
  // WINDOW_ID_CURRENT resolves to the last active window instead.
  for (auto [current, other] :
       {std::pair(window_1, window_2), std::pair(window_2, window_1)}) {
    content::WebContents* contents =
        TabListInterface::From(other)->GetTab(0)->GetContents();
    base::DictValue tab =
        RunMoveFunction(extension.get(), ExtensionTabUtil::GetTabId(contents),
                        base::StringPrintf(R"({"windowId": %d, "index": 0})",
                                           api::windows::WINDOW_ID_CURRENT),
                        current);

    EXPECT_EQ(ExtensionTabUtil::GetWindowId(current),
              utils::GetInteger(tab, "windowId"));
    EXPECT_EQ(contents,
              TabListInterface::From(current)->GetTab(0)->GetContents());
  }
}

// Tests that saved tabs in a group can be moved.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsMoveSavedTabGroupTabAllowed) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("MoveWithinWindowTest").Build();

  TabListInterface* tab_list = GetTabListInterface();
  // Continue adding tabs until there are `kNumTabs` tabs.
  constexpr int kNumTabs = 5;
  auto [tab_ids, web_contentses] = CreateAndGetTabData(tab_list, kNumTabs);

  ASSERT_EQ(kNumTabs, tab_list->GetTabCount());

  tab_groups::TabGroupSyncService* saved_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(saved_service);
  // Wait for the TabGroupSyncService to properly initialize before making any
  // changes to tab groups. This is not used on Android.
#if !BUILDFLAG(IS_ANDROID)
  tab_groups::TabGroupSyncServiceInitializedObserver observer(saved_service);
  ASSERT_TRUE(observer.Wait());
#endif

  // Group the tab and save it.
  std::optional<tab_groups::TabGroupId> group = tab_list->CreateTabGroup(
      {tab_list->GetTab(0)->GetHandle(), tab_list->GetTab(1)->GetHandle(),
       tab_list->GetTab(2)->GetHandle()});
  ASSERT_TRUE(group.has_value());

  tab_groups::TabGroupVisualData visual_data(
      u"Initial title", tab_groups::TabGroupColorId::kBlue);
  tab_list->SetTabGroupVisualData(*group, visual_data);

  // Verify that the first tab can be moved to index 1.
  auto function = base::MakeRefCounted<TabsMoveFunction>();
  function->set_extension(extension.get());
  constexpr char kFormatArgs[] = R"([[%d], {"index": 1}])";
  const std::string args = base::StringPrintf(kFormatArgs, tab_ids[0]);

  EXPECT_TRUE(utils::RunFunction(function.get(), args, profile(),
                                 utils::FunctionMode::kNone));

  EXPECT_EQ(tab_list->GetTab(0)->GetContents(), web_contentses[1]);
  EXPECT_EQ(tab_list->GetTab(1)->GetContents(), web_contentses[0]);
}

// Test that the `tabs.group()` function correctly groups tabs.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsGroupWithinWindow) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("GroupWithinWindowTest").Build();

  TabListInterface* tab_list = GetTabListInterface();
  // Add several web contents to the browser.
  constexpr int kNumTabs = 5;
  auto [tab_ids, web_contentses] = CreateAndGetTabData(tab_list, kNumTabs);
  ASSERT_EQ(kNumTabs, tab_list->GetTabCount());

  // Use the `TabsGroupFunction` to group tabs 0, 2, and 4.
  auto function = base::MakeRefCounted<TabsGroupFunction>();
  function->set_extension(extension.get());
  constexpr char kFormatArgs[] = R"([{"tabIds": [%d, %d, %d]}])";
  const std::string args =
      base::StringPrintf(kFormatArgs, tab_ids[0], tab_ids[2], tab_ids[4]);
  ASSERT_TRUE(utils::RunFunction(function.get(), args, profile(),
                                 utils::FunctionMode::kNone));

  EXPECT_EQ(tab_list->GetTab(0)->GetContents(), web_contentses[0]);
  EXPECT_EQ(tab_list->GetTab(1)->GetContents(), web_contentses[2]);
  EXPECT_EQ(tab_list->GetTab(2)->GetContents(), web_contentses[4]);
  EXPECT_EQ(tab_list->GetTab(3)->GetContents(), web_contentses[1]);
  EXPECT_EQ(tab_list->GetTab(4)->GetContents(), web_contentses[3]);

  std::optional<tab_groups::TabGroupId> group = tab_list->GetTab(0)->GetGroup();
  EXPECT_TRUE(group.has_value());
  EXPECT_EQ(group, tab_list->GetTab(1)->GetGroup());
  EXPECT_EQ(group, tab_list->GetTab(2)->GetGroup());
  EXPECT_FALSE(tab_list->GetTab(3)->GetGroup());
  EXPECT_FALSE(tab_list->GetTab(4)->GetGroup());
}

// Test that the `tabs.group()` function correctly groups tabs even when given
// out-of-order or duplicate tab IDs.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsGroupMixedTabIds) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("GroupMixedTabIdsTest").Build();

  TabListInterface* tab_list = GetTabListInterface();
  // Add several web contents to the browser.
  constexpr int kNumTabs = 5;
  auto [tab_ids, web_contentses] = CreateAndGetTabData(tab_list, kNumTabs);
  ASSERT_EQ(kNumTabs, tab_list->GetTabCount());

  // Use the `TabsGroupFunction` to group tab 1 twice, along with tabs 3 and 2.
  auto function = base::MakeRefCounted<TabsGroupFunction>();
  function->set_extension(extension.get());
  constexpr char kFormatArgs[] = R"([{"tabIds": [%d, %d, %d, %d]}])";
  const std::string args = base::StringPrintf(
      kFormatArgs, tab_ids[1], tab_ids[1], tab_ids[3], tab_ids[2]);
  ASSERT_TRUE(utils::RunFunction(function.get(), args, profile(),
                                 utils::FunctionMode::kNone));

  EXPECT_EQ(tab_list->GetTab(0)->GetContents(), web_contentses[0]);
  EXPECT_EQ(tab_list->GetTab(1)->GetContents(), web_contentses[1]);
  EXPECT_EQ(tab_list->GetTab(2)->GetContents(), web_contentses[2]);
  EXPECT_EQ(tab_list->GetTab(3)->GetContents(), web_contentses[3]);
  EXPECT_EQ(tab_list->GetTab(4)->GetContents(), web_contentses[4]);

  std::optional<tab_groups::TabGroupId> group = tab_list->GetTab(1)->GetGroup();
  EXPECT_TRUE(group.has_value());
  EXPECT_FALSE(tab_list->GetTab(0)->GetGroup());
  EXPECT_EQ(group, tab_list->GetTab(1)->GetGroup());
  EXPECT_EQ(group, tab_list->GetTab(2)->GetGroup());
  EXPECT_EQ(group, tab_list->GetTab(3)->GetGroup());
  EXPECT_FALSE(tab_list->GetTab(4)->GetGroup());
}

// Test that the `tabs.group()` function throws an error if both
// `createProperties` and `groupId` are specified.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsGroupParamsError) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("GroupParamsErrorTest").Build();

  TabListInterface* tab_list = GetTabListInterface();
  // Add several web contents to the browser.
  constexpr int kNumTabs = 5;
  std::vector<int> tab_ids = CreateAndGetTabData(tab_list, kNumTabs).tab_ids;
  ASSERT_EQ(kNumTabs, tab_list->GetTabCount());

  // Add a tab to a group to have an existing group ID.
  std::optional<tab_groups::TabGroupId> group =
      tab_list->CreateTabGroup({tab_list->GetTab(1)->GetHandle()});
  ASSERT_TRUE(group.has_value());
  int group_id = ExtensionTabUtil::GetGroupId(*group);

  // Attempt to specify both `createProperties` and `groupId`.
  auto function = base::MakeRefCounted<TabsGroupFunction>();
  function->set_extension(extension.get());
  constexpr char kFormatArgs[] =
      R"([{"tabIds": [%d, %d, %d],
           "groupId": %d, "createProperties": {"windowId": -1}}])";
  const std::string args = base::StringPrintf(kFormatArgs, tab_ids[0],
                                              tab_ids[2], tab_ids[4], group_id);
  std::string error = utils::RunFunctionAndReturnError(
      function.get(), args, profile(), utils::FunctionMode::kNone);
  EXPECT_EQ(tabs_constants::kGroupParamsError, error);
}

// Test that the `tabs.group()` function correctly rearranges sets of tabs
// across windows before grouping.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsGroupAcrossWindows) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("GroupAcrossWindowsTest").Build();

  TabListInterface* tab_list1 = GetTabListInterface();
  // Add several web contents to the browser.
  constexpr int kNumTabs = 5;
  auto [tab_ids, web_contentses] = CreateAndGetTabData(tab_list1, kNumTabs);
  ASSERT_EQ(kNumTabs, tab_list1->GetTabCount());

  // Create a new window and add a few tabs, adding one to a group.
  BrowserWindowInterface* bwi2 =
      CreateBrowserWindowWithType(BrowserWindowInterface::Type::TYPE_NORMAL);
  TabListInterface* tab_list2 = TabListInterface::From(bwi2);

  constexpr int kNumTabs2 = 3;
  CreateAndGetTabData(tab_list2, kNumTabs2);
  ASSERT_EQ(kNumTabs2, tab_list2->GetTabCount());

  std::optional<tab_groups::TabGroupId> group2 =
      tab_list2->CreateTabGroup({tab_list2->GetTab(1)->GetHandle()});
  ASSERT_TRUE(group2.has_value());
  int group_id2 = ExtensionTabUtil::GetGroupId(*group2);

  // Use the `TabsGroupFunction` to group tabs 0, 2, and 4 from the original
  // browser into the same group as the one in `bwi2`.
  constexpr int kNumTabsMovedAcrossWindows = 3;
  auto function = base::MakeRefCounted<TabsGroupFunction>();
  function->set_extension(extension.get());
  constexpr char kFormatArgs[] = R"([{"tabIds": [%d, %d, %d], "groupId": %d}])";
  const std::string args = base::StringPrintf(
      kFormatArgs, tab_ids[0], tab_ids[2], tab_ids[4], group_id2);
  ASSERT_TRUE(utils::RunFunction(function.get(), args, profile(),
                                 utils::FunctionMode::kNone));

  ASSERT_EQ(kNumTabs2 + kNumTabsMovedAcrossWindows, tab_list2->GetTabCount());
  EXPECT_EQ(tab_list2->GetTab(2)->GetContents(), web_contentses[0]);
  EXPECT_EQ(tab_list2->GetTab(3)->GetContents(), web_contentses[2]);
  EXPECT_EQ(tab_list2->GetTab(4)->GetContents(), web_contentses[4]);

  EXPECT_EQ(*group2, tab_list2->GetTab(1)->GetGroup().value());
  EXPECT_EQ(*group2, tab_list2->GetTab(2)->GetGroup().value());
  EXPECT_EQ(*group2, tab_list2->GetTab(3)->GetGroup().value());
  EXPECT_EQ(*group2, tab_list2->GetTab(4)->GetGroup().value());
}

// Test that grouping tabs that are in a saved group should fail.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsGroupForSavedTabGroupTab) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("GroupWithinWindowTest").Build();

  TabListInterface* tab_list = GetTabListInterface();
  // Create 2 tabs.
  constexpr int kNumTabs = 2;
  std::vector<int> tab_ids = CreateAndGetTabData(tab_list, kNumTabs).tab_ids;
  ASSERT_EQ(kNumTabs, tab_list->GetTabCount());

  tab_groups::TabGroupSyncService* saved_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(saved_service);

#if !BUILDFLAG(IS_ANDROID)
  tab_groups::TabGroupSyncServiceInitializedObserver observer(saved_service);
  ASSERT_TRUE(observer.Wait());
#endif

  // Group the first tab.
  std::optional<tab_groups::TabGroupId> old_group =
      tab_list->CreateTabGroup({tab_list->GetTab(0)->GetHandle()});
  ASSERT_TRUE(old_group.has_value());

  // Use the `TabsGroupFunction` to group the 2 tabs into a new group.
  auto function = base::MakeRefCounted<TabsGroupFunction>();
  function->set_extension(extension.get());
  constexpr char kFormatArgs[] = R"([{"tabIds": [%d, %d]}])";
  const std::string args =
      base::StringPrintf(kFormatArgs, tab_ids[0], tab_ids[1]);
  EXPECT_TRUE(utils::RunFunction(function.get(), args, profile(),
                                 utils::FunctionMode::kNone));

  // Make sure the new group exists and is different than the old group.
  EXPECT_TRUE(tab_list->GetTab(0)->GetGroup().has_value());
  EXPECT_NE(*old_group, tab_list->GetTab(0)->GetGroup().value());
  EXPECT_EQ(tab_list->GetTab(0)->GetGroup(), tab_list->GetTab(1)->GetGroup());
}

// Test that the `tabs.ungroup()` function correctly ungroups tabs from a single
// group and deletes it.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsUngroupSingleGroup) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("UngroupSingleGroupTest").Build();

  TabListInterface* tab_list = GetTabListInterface();
  // Add several web contents to the browser.
  constexpr int kNumTabs = 5;
  std::vector<int> tab_ids = CreateAndGetTabData(tab_list, kNumTabs).tab_ids;
  ASSERT_EQ(kNumTabs, tab_list->GetTabCount());

  // Add tabs 1, 2, and 3 to a group.
  std::optional<tab_groups::TabGroupId> group = tab_list->CreateTabGroup(
      {tab_list->GetTab(1)->GetHandle(), tab_list->GetTab(2)->GetHandle(),
       tab_list->GetTab(3)->GetHandle()});
  ASSERT_TRUE(group.has_value());

  // Use the `TabsUngroupFunction` to ungroup tabs 1, 2, and 3.
  auto function = base::MakeRefCounted<TabsUngroupFunction>();
  function->set_extension(extension.get());
  constexpr char kFormatArgs[] = R"([[%d, %d, %d]])";
  const std::string args =
      base::StringPrintf(kFormatArgs, tab_ids[1], tab_ids[2], tab_ids[3]);
  ASSERT_TRUE(utils::RunFunction(function.get(), args, profile(),
                                 utils::FunctionMode::kNone));

  // Expect the group to be deleted because all tabs were ungrouped from it.
  EXPECT_FALSE(tab_list->GetTab(1)->GetGroup());
  EXPECT_FALSE(tab_list->GetTab(2)->GetGroup());
  EXPECT_FALSE(tab_list->GetTab(3)->GetGroup());
  EXPECT_FALSE(tab_list->ContainsTabGroup(*group));
}

// Saved groups should be ungroupable from extensions.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       TabsUngroupSingleGroupForSavedTabGroup) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("UngroupSingleGroupTest").Build();

  TabListInterface* tab_list = GetTabListInterface();
  // Ensure we have at least one tab.
  if (tab_list->GetTabCount() == 0) {
    tab_list->OpenTab(GURL(url::kAboutBlankURL), -1);
  }
  ASSERT_GE(tab_list->GetTabCount(), 1);

  int tab_id = ExtensionTabUtil::GetTabId(tab_list->GetTab(0)->GetContents());

  tab_groups::TabGroupSyncService* saved_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(saved_service);

#if !BUILDFLAG(IS_ANDROID)
  tab_groups::TabGroupSyncServiceInitializedObserver observer(saved_service);
  ASSERT_TRUE(observer.Wait());
#endif

  // Group the tab and save it.
  std::optional<tab_groups::TabGroupId> group =
      tab_list->CreateTabGroup({tab_list->GetTab(0)->GetHandle()});
  ASSERT_TRUE(group.has_value());
  tab_groups::TabGroupVisualData visual_data(
      u"Initial title", tab_groups::TabGroupColorId::kBlue);
  tab_list->SetTabGroupVisualData(*group, visual_data);

  auto function = base::MakeRefCounted<TabsUngroupFunction>();
  function->set_extension(extension.get());
  constexpr char kFormatArgs[] = R"([[%d]])";
  const std::string args = base::StringPrintf(kFormatArgs, tab_id);
  EXPECT_TRUE(utils::RunFunction(function.get(), args, profile(),
                                 utils::FunctionMode::kNone));

  // The tab should no longer be in the group.
  EXPECT_EQ(std::nullopt, tab_list->GetTab(0)->GetGroup());
}

// Test that the `tabs.ungroup()` function correctly ungroups tabs from several
// different groups and deletes any empty ones.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsUngroupFromMultipleGroups) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("UngroupFromMultipleGroupsTest").Build();

  TabListInterface* tab_list = GetTabListInterface();
  // Add several web contents to the browser.
  constexpr int kNumTabs = 5;
  std::vector<int> tab_ids = CreateAndGetTabData(tab_list, kNumTabs).tab_ids;
  ASSERT_EQ(kNumTabs, tab_list->GetTabCount());

  // Add tabs 1, 2, and 3 to `group1`, and tab 4 to `group2`.
  std::optional<tab_groups::TabGroupId> group1 = tab_list->CreateTabGroup(
      {tab_list->GetTab(1)->GetHandle(), tab_list->GetTab(2)->GetHandle(),
       tab_list->GetTab(3)->GetHandle()});
  ASSERT_TRUE(group1.has_value());
  std::optional<tab_groups::TabGroupId> group2 =
      tab_list->CreateTabGroup({tab_list->GetTab(4)->GetHandle()});
  ASSERT_TRUE(group2.has_value());

  // Use the `TabsUngroupFunction` to ungroup tabs 2, 3, and 4.
  auto function = base::MakeRefCounted<TabsUngroupFunction>();
  function->set_extension(extension.get());
  constexpr char kFormatArgs[] = R"([[%d, %d, %d]])";
  const std::string args =
      base::StringPrintf(kFormatArgs, tab_ids[2], tab_ids[3], tab_ids[4]);
  ASSERT_TRUE(utils::RunFunction(function.get(), args, profile(),
                                 utils::FunctionMode::kNone));

  // Expect `group2` to be deleted because all tabs were ungrouped from it.
  EXPECT_EQ(group1, tab_list->GetTab(1)->GetGroup());
  EXPECT_FALSE(tab_list->GetTab(2)->GetGroup());
  EXPECT_FALSE(tab_list->GetTab(3)->GetGroup());
  EXPECT_FALSE(tab_list->GetTab(4)->GetGroup());
  EXPECT_TRUE(tab_list->ContainsTabGroup(*group1));
  EXPECT_FALSE(tab_list->ContainsTabGroup(*group2));
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsGoForwardNoSelectedTabError) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("Test").AddAPIPermission("tabs").Build();
  auto function = base::MakeRefCounted<TabsGoForwardFunction>();
  function->set_extension(extension);

  // Create a new profile without any browser windows to ensure no tab is
  // selected.
  Profile* new_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);

  // No active tab in this profile results in an error.
  // Note: On some platforms/configurations, this might return "No current
  // window" if no browser exists for the profile.
  std::string error = utils::RunFunctionAndReturnError(
      function.get(), "[]", new_profile, utils::FunctionMode::kNone);
  EXPECT_TRUE(error == keys::kNoSelectedTabError ||
              error == ExtensionTabUtil::kNoCurrentWindowError);
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsGoForwardAndBack) {
  scoped_refptr<const Extension> extension_with_tabs_permission =
      ExtensionBuilder("Test").AddAPIPermission("tabs").Build();

  TabListInterface* tab_list = GetTabListInterface();
  const std::vector<GURL> urls = {GURL("http://foo.com"),
                                  GURL("http://bar.com")};
  tabs::TabInterface* tab = OpenTabWithHistory(tab_list, urls);
  ASSERT_TRUE(tab);
  content::WebContents* web_contents = tab->GetContents();

  const int tab_id = ExtensionTabUtil::GetTabId(web_contents);

  // Go back with chrome.tabs.goBack.
  {
    auto goback_function = base::MakeRefCounted<TabsGoBackFunction>();
    goback_function->set_extension(extension_with_tabs_permission.get());
    content::TestNavigationObserver observer(web_contents);
    ASSERT_TRUE(utils::RunFunction(goback_function.get(),
                                   base::StringPrintf("[%d]", tab_id),
                                   profile(), utils::FunctionMode::kNone));
    observer.Wait();
    EXPECT_EQ(urls[0], web_contents->GetLastCommittedURL());
    EXPECT_TRUE(ui::PAGE_TRANSITION_FORWARD_BACK & web_contents->GetController()
                                                       .GetLastCommittedEntry()
                                                       ->GetTransitionType());
  }

  // Go forward with chrome.tabs.goForward.
  {
    auto goforward_function = base::MakeRefCounted<TabsGoForwardFunction>();
    goforward_function->set_extension(extension_with_tabs_permission.get());
    content::TestNavigationObserver observer(web_contents);
    ASSERT_TRUE(utils::RunFunction(goforward_function.get(),
                                   base::StringPrintf("[%d]", tab_id),
                                   profile(), utils::FunctionMode::kNone));
    observer.Wait();
    EXPECT_EQ(urls[1], web_contents->GetLastCommittedURL());
    EXPECT_TRUE(ui::PAGE_TRANSITION_FORWARD_BACK & web_contents->GetController()
                                                       .GetLastCommittedEntry()
                                                       ->GetTransitionType());
  }

  // If there's no next page, chrome.tabs.goForward should return an error.
  {
    auto goforward_function = base::MakeRefCounted<TabsGoForwardFunction>();
    goforward_function->set_extension(extension_with_tabs_permission.get());
    std::string error = utils::RunFunctionAndReturnError(
        goforward_function.get(), base::StringPrintf("[%d]", tab_id), profile(),
        utils::FunctionMode::kNone);
    EXPECT_EQ(keys::kNotFoundNextPageError, error);
    EXPECT_EQ(urls[1], web_contents->GetLastCommittedURL());
  }
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       TabsGoForwardAndBackSavedTabGroupTab) {
  scoped_refptr<const Extension> extension_with_tabs_permission =
      ExtensionBuilder("Test").AddAPIPermission("tabs").Build();

  TabListInterface* tab_list = GetTabListInterface();
  const std::vector<GURL> urls = {
      GURL("http://foo.com"), GURL("http://bar.com"), GURL("http://baz.com")};
  tabs::TabInterface* tab = OpenTabWithHistory(tab_list, urls);
  ASSERT_TRUE(tab);
  content::WebContents* web_contents = tab->GetContents();

  const int tab_id = ExtensionTabUtil::GetTabId(web_contents);

  {
    // Go back with chrome.tabs.goBack.
    auto goback_function = base::MakeRefCounted<TabsGoBackFunction>();
    goback_function->set_extension(extension_with_tabs_permission.get());
    content::TestNavigationObserver observer(web_contents);
    ASSERT_TRUE(utils::RunFunction(goback_function.get(),
                                   base::StringPrintf("[%d]", tab_id),
                                   profile(), utils::FunctionMode::kNone));
    observer.Wait();
  }

  EXPECT_EQ(urls[1], web_contents->GetLastCommittedURL());

  tab_groups::TabGroupSyncService* saved_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(saved_service);

#if !BUILDFLAG(IS_ANDROID)
  tab_groups::TabGroupSyncServiceInitializedObserver sync_observer(
      saved_service);
  ASSERT_TRUE(sync_observer.Wait());
#endif

  // Save the tab and expect that it cannot be navigated forwards or backwards.
  std::optional<tab_groups::TabGroupId> group =
      tab_list->CreateTabGroup({tab->GetHandle()});
  ASSERT_TRUE(group.has_value());
  tab_groups::TabGroupVisualData visual_data(
      u"Initial title", tab_groups::TabGroupColorId::kBlue);
  tab_list->SetTabGroupVisualData(*group, visual_data);

  {
    auto goback_function = base::MakeRefCounted<TabsGoBackFunction>();
    goback_function->set_extension(extension_with_tabs_permission.get());
    EXPECT_TRUE(utils::RunFunction(goback_function.get(),
                                   base::StringPrintf("[%d]", tab_id),
                                   profile(), utils::FunctionMode::kNone));
  }
  EXPECT_EQ(urls[1], web_contents->GetLastCommittedURL());

  {
    auto goforward_function = base::MakeRefCounted<TabsGoForwardFunction>();
    goforward_function->set_extension(extension_with_tabs_permission.get());
    EXPECT_TRUE(utils::RunFunction(goforward_function.get(),
                                   base::StringPrintf("[%d]", tab_id),
                                   profile(), utils::FunctionMode::kNone));
  }

  EXPECT_EQ(urls[1], web_contents->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsGoForwardAndBackWithoutTabId) {
  scoped_refptr<const Extension> extension_with_tabs_permission =
      ExtensionBuilder("Test").AddAPIPermission("tabs").Build();
  TabListInterface* tab_list = GetTabListInterface();

  // Create first tab with history.
  const std::vector<GURL> tab1_urls = {GURL("http://a.com"),
                                       GURL("http://b.com")};
  tabs::TabInterface* tab1 = OpenTabWithHistory(tab_list, tab1_urls);
  ASSERT_TRUE(tab1);
  content::WebContents* tab1_webcontents = tab1->GetContents();
  EXPECT_EQ(tab1_urls[1], tab1_webcontents->GetLastCommittedURL());

  // Create second tab with history.
  const std::vector<GURL> tab2_urls = {GURL("http://c.com"),
                                       GURL("http://d.com")};
  tabs::TabInterface* tab2 = OpenTabWithHistory(tab_list, tab2_urls);
  ASSERT_TRUE(tab2);
  content::WebContents* tab2_webcontents = tab2->GetContents();
  EXPECT_EQ(tab2_urls[1], tab2_webcontents->GetLastCommittedURL());

  // Activate first tab.
  tab_list->ActivateTab(tab1->GetHandle());

  // Go back without tab_id. But first tab should be navigated since it's
  // activated.
  {
    auto goback_function = base::MakeRefCounted<TabsGoBackFunction>();
    goback_function->set_extension(extension_with_tabs_permission.get());
    content::TestNavigationObserver observer(tab1_webcontents);
    ASSERT_TRUE(utils::RunFunction(goback_function.get(), "[]", profile(),
                                   utils::FunctionMode::kNone));
    observer.Wait();
    EXPECT_EQ(tab1_urls[0], tab1_webcontents->GetLastCommittedURL());
    EXPECT_TRUE(ui::PAGE_TRANSITION_FORWARD_BACK &
                tab1_webcontents->GetController()
                    .GetLastCommittedEntry()
                    ->GetTransitionType());
  }

  // Go forward without tab_id.
  {
    auto goforward_function = base::MakeRefCounted<TabsGoForwardFunction>();
    goforward_function->set_extension(extension_with_tabs_permission.get());
    content::TestNavigationObserver observer(tab1_webcontents);
    ASSERT_TRUE(utils::RunFunction(goforward_function.get(), "[]", profile(),
                                   utils::FunctionMode::kNone));
    observer.Wait();
    EXPECT_EQ(tab1_urls[1], tab1_webcontents->GetLastCommittedURL());
    EXPECT_TRUE(ui::PAGE_TRANSITION_FORWARD_BACK &
                tab1_webcontents->GetController()
                    .GetLastCommittedEntry()
                    ->GetTransitionType());
  }

  // Activate second tab.
  tab_list->ActivateTab(tab2->GetHandle());

  {
    auto goback_function2 = base::MakeRefCounted<TabsGoBackFunction>();
    goback_function2->set_extension(extension_with_tabs_permission.get());
    content::TestNavigationObserver observer(tab2_webcontents);
    ASSERT_TRUE(utils::RunFunction(goback_function2.get(), "[]", profile(),
                                   utils::FunctionMode::kNone));
    observer.Wait();
    EXPECT_EQ(tab2_urls[0], tab2_webcontents->GetLastCommittedURL());
    EXPECT_TRUE(ui::PAGE_TRANSITION_FORWARD_BACK &
                tab2_webcontents->GetController()
                    .GetLastCommittedEntry()
                    ->GetTransitionType());
  }
}

#if BUILDFLAG(IS_CHROMEOS)
// Ensure tabs.captureVisibleTab respects any Data Leak Prevention restrictions.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, ScreenshotsRestricted) {
  // Setup the function and extension.
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("Screenshot")
          .AddAPIPermission("tabs")
          .AddHostPermission("<all_urls>")
          .Build();
  auto function = base::MakeRefCounted<TabsCaptureVisibleTabFunction>();
  function->set_extension(extension.get());

  // Add a visible tab.
  TabListInterface* tab_list = GetTabListInterface();
  const GURL kGoogle("http://www.google.com");
  tabs::TabInterface* tab = tab_list->OpenTab(kGoogle, -1);
  content::WebContents* web_contents = tab->GetContents();
  content::WaitForLoadStop(web_contents);

  // Setup Data Leak Prevention restriction.
  policy::MockDlpContentManager mock_dlp_content_manager;
  policy::ScopedDlpContentObserverForTesting scoped_dlp_content_observer_(
      &mock_dlp_content_manager);
  EXPECT_CALL(mock_dlp_content_manager, IsScreenshotApiRestricted(testing::_))
      .Times(1)
      .WillOnce(testing::Return(true));

  // Run the function and check result.
  std::string error = utils::RunFunctionAndReturnError(
      function.get(), "[{}]", profile(), utils::FunctionMode::kNone);
  EXPECT_EQ(keys::kScreenshotsDisabledByDlp, error);
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       DontCreateTabsInLockedFullscreenMode) {
  scoped_refptr<const Extension> extension_with_tabs_permission =
      ExtensionBuilder("Test").AddAPIPermission("tabs").Build();

  // In locked fullscreen mode we should not be able to create any tabs.
  ash::PinWindow(browser_window_interface()->GetWindow()->GetNativeWindow(),
                 /*trusted=*/true);

  auto function = base::MakeRefCounted<TabsCreateFunction>();
  function->set_extension(extension_with_tabs_permission.get());

  EXPECT_EQ(ExtensionTabUtil::kLockedFullscreenModeNewTabError,
            utils::RunFunctionAndReturnError(function.get(), "[]", profile(),
                                             utils::FunctionMode::kNone));

  // Unpin for cleanup.
  ash::UnpinWindow(browser_window_interface()->GetWindow()->GetNativeWindow());
}

// Screenshot should return an error when disabled in user profile preferences.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       ScreenshotDisabledInProfilePreferences) {
  // Setup the function and extension.
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("Screenshot")
          .AddAPIPermission("tabs")
          .AddHostPermission("<all_urls>")
          .Build();
  auto function = base::MakeRefCounted<TabsCaptureVisibleTabFunction>();
  function->set_extension(extension.get());

  // Add a visible tab.
  TabListInterface* tab_list = GetTabListInterface();
  const GURL kGoogle("http://www.google.com");
  tabs::TabInterface* tab = tab_list->OpenTab(kGoogle, -1);
  content::WebContents* web_contents = tab->GetContents();
  content::WaitForLoadStop(web_contents);

  // Disable screenshot.
  profile()->GetPrefs()->SetBoolean(policy::policy_prefs::kDisableScreenshots,
                                    true);

  // Run the function and check result.
  std::string error = utils::RunFunctionAndReturnError(
      function.get(), "[{}]", profile(), utils::FunctionMode::kNone);
  EXPECT_EQ(keys::kScreenshotsDisabled, error);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

#if !BUILDFLAG(IS_ANDROID)
// Picture in picture is not supported for Android.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       CannotDuplicatePictureInPictureWindows) {
  // Create picture-in-picture browser.
  BrowserWindowInterface* pip_browser =
      CreateBrowserWindowWithType(BrowserWindowInterface::Type::TYPE_FLOATING);
  TabListInterface* pip_tab_list = TabListInterface::From(pip_browser);

  // Ensure we have a tab.
  if (pip_tab_list->GetTabCount() == 0) {
    pip_tab_list->OpenTab(GURL(url::kAboutBlankURL), -1);
  }
  content::WebContents* web_contents = pip_tab_list->GetTab(0)->GetContents();
  int pip_tab_id = ExtensionTabUtil::GetTabId(web_contents);

  // Attempt to duplicate the picture-in-picture tab. This should fail as
  // picture-in-picture tabs are not allowed to be duplicated.
  auto function = base::MakeRefCounted<TabsDuplicateFunction>();
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("Test").AddAPIPermission("tabs").Build();
  function->set_extension(extension);
  std::string args = base::StringPrintf("[%d]", pip_tab_id);
  std::string error = utils::RunFunctionAndReturnError(
      function.get(), args, pip_browser->GetProfile(),
      utils::FunctionMode::kNone);
  EXPECT_EQ(ErrorUtils::FormatErrorMessage(keys::kCannotDuplicateTab,
                                           base::NumberToString(pip_tab_id)),
            error);
}

// Verifies that tabs.move() into a picture-in-picture window fails.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       CannotMoveTabToPictureInPictureWindow) {
  BrowserWindowInterface* pip_browser =
      CreateBrowserWindowWithType(BrowserWindowInterface::Type::TYPE_FLOATING);
  int pip_window_id = ExtensionTabUtil::GetWindowId(pip_browser);

  content::WebContents* web_contents =
      GetTabListInterface()->GetTab(0)->GetContents();
  int tab_id = ExtensionTabUtil::GetTabId(web_contents);

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("MoveToPipWindowTest").Build();
  auto function = base::MakeRefCounted<TabsMoveFunction>();
  function->set_extension(extension.get());
  std::string args = base::StringPrintf(R"([%d, {"windowId": %d, "index": 0}])",
                                        tab_id, pip_window_id);
  std::string error =
      utils::RunFunctionAndReturnError(function.get(), args, profile());
  EXPECT_EQ(ExtensionTabUtil::kCanOnlyMoveTabsWithinNormalWindowsError, error);

  // The tab should not have moved.
  EXPECT_EQ(web_contents, GetTabListInterface()->GetTab(0)->GetContents());
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, CannotDuplicateAppPopupWindows) {
  // Create app popup browser.
  BrowserWindowInterface* app_popup_browser =
      CreateBrowserWindowWithType(BrowserWindowInterface::Type::TYPE_APP_POPUP);
  TabListInterface* app_popup_tab_list =
      TabListInterface::From(app_popup_browser);

  // Ensure we have a tab.
  if (app_popup_tab_list->GetTabCount() == 0) {
    app_popup_tab_list->OpenTab(GURL(url::kAboutBlankURL), -1);
  }
  ASSERT_GE(app_popup_tab_list->GetTabCount(), 1);
  content::WebContents* web_contents =
      app_popup_tab_list->GetTab(0)->GetContents();
  ASSERT_NE(web_contents, nullptr);
  int app_popup_tab_id = ExtensionTabUtil::GetTabId(web_contents);
  ASSERT_GT(app_popup_tab_id, 0);

  // Attempt to duplicate the app popup tab. This should fail as app popup tabs
  // are not allowed to be duplicated.
  auto function = base::MakeRefCounted<TabsDuplicateFunction>();
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("Test").AddAPIPermission("tabs").Build();
  function->set_extension(extension);
  std::string args = base::StringPrintf("[%d]", app_popup_tab_id);
  std::string error = utils::RunFunctionAndReturnError(
      function.get(), args, app_popup_browser->GetProfile(),
      utils::FunctionMode::kNone);
  EXPECT_EQ(
      ErrorUtils::FormatErrorMessage(keys::kCannotDuplicateTab,
                                     base::NumberToString(app_popup_tab_id)),
      error);
}

#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)
// Tests that calling chrome.tabs.discard on a saved tab does discard for
// extensions with locked fullscreen permission. Locked fullscreen permission
// is ChromeOS only.
IN_PROC_BROWSER_TEST_F(
    ExtensionTabsTest,
    TabsDiscardSavedTabGroupTabAllowedForLockedFullscreenPermission) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("DiscardTest")
          .SetID("pmgljoohajacndjcjlajcopidgnhphcl")
          .AddAPIPermission("lockWindowFullscreenPrivate")
          .Build();
  const GURL kExampleCom("http://example.com");

  TabListInterface* tab_list = GetTabListInterface();
  tabs::TabInterface* tab = tab_list->OpenTab(kExampleCom, -1);
  content::WebContents* web_contents = tab->GetContents();
  content::WaitForLoadStop(web_contents);

  int index = tab_list->GetIndexOfTab(tab->GetHandle());
  int tab_id = ExtensionTabUtil::GetTabId(web_contents);

  tab_groups::TabGroupSyncService* saved_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(saved_service);

#if !BUILDFLAG(IS_ANDROID)
  tab_groups::TabGroupSyncServiceInitializedObserver sync_observer(
      saved_service);
  ASSERT_TRUE(sync_observer.Wait());
#endif

  // Group the tab and save it.
  std::optional<tab_groups::TabGroupId> group =
      tab_list->CreateTabGroup({tab->GetHandle()});
  ASSERT_TRUE(group.has_value());
  tab_groups::TabGroupVisualData visual_data(
      u"Initial title", tab_groups::TabGroupColorId::kBlue);
  tab_list->SetTabGroupVisualData(*group, visual_data);

  // The tab discard function should not fail.
  auto function = base::MakeRefCounted<TabsDiscardFunction>();
  function->set_extension(extension);
  ASSERT_TRUE(utils::RunFunction(function.get(),
                                 base::StringPrintf("[%d]", tab_id), profile(),
                                 utils::FunctionMode::kNone));
  // Check that the tab was discarded.
  EXPECT_TRUE(tab_list->GetTab(index)->GetContents()->WasDiscarded());
}
#endif  // BUILDFLAG(IS_CHROMEOS)

#if !BUILDFLAG(IS_ANDROID)
// Split view is not enabled on Android.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, SplitViewAddedAndRemoved) {
  // Create the `TabsEventRouter`, which is required to get a tab update event.
  TabsWindowsAPI::Get(profile())->InitTabsEventRouter();

  CreateAndGetTabData(GetTabListInterface(), 4);

  TestEventRouterObserver event_observer(EventRouter::Get(profile()));

  browser()->tab_strip_model()->ActivateTabAt(0);
  split_tabs::SplitTabId split = browser()->tab_strip_model()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource());

  event_observer.WaitForEventWithName(api::tabs::OnUpdated::kEventName);
  EXPECT_TRUE(
      event_observer.events().contains(api::tabs::OnUpdated::kEventName));

  event_observer.ClearEvents();

  browser()->tab_strip_model()->RemoveSplit(split);

  event_observer.WaitForEventWithName(api::tabs::OnUpdated::kEventName);
  EXPECT_TRUE(
      event_observer.events().contains(api::tabs::OnUpdated::kEventName));
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, SplitTabsWithHighlightFunction) {
  // Add a couple of web contents to the browser and mark them as split.
  CreateAndGetTabData(GetTabListInterface(), 2);

  browser()->tab_strip_model()->ActivateTabAt(0);
  browser()->tab_strip_model()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kLinkContextMenu);

  // Run extension to highlight tabs
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("Test").AddAPIPermission("tabs").Build();
  std::string args = base::StringPrintf("[{\"tabs\": [%d]}]", 0);
  auto function = base::MakeRefCounted<TabsHighlightFunction>();
  function->set_extension(extension);
  ASSERT_TRUE(utils::RunFunction(function.get(), args, profile(),
                                 utils::FunctionMode::kNone));

  // Check that both sides of the split are selected.
  ASSERT_TRUE(browser()
                  ->tab_strip_model()
                  ->selection_model()
                  .GetListSelectionModel()
                  .IsSelected(0));
  ASSERT_TRUE(browser()
                  ->tab_strip_model()
                  ->selection_model()
                  .GetListSelectionModel()
                  .IsSelected(1));
}

// Tests that calling chrome.tabs.move() works when a tab is moved within a
// split view.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, MoveWithinSplitView) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("TabsMoveWithinSplitView").Build();

  // Add several web contents to the browser and get their tab IDs.
  auto [tab_ids, web_contentses] =
      CreateAndGetTabData(GetTabListInterface(), 5);

  // Create a split with tabs 3 and 4.
  browser()->tab_strip_model()->AddToNewSplit(
      {3}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kTabContextMenu);
  EXPECT_TRUE(browser()->tab_strip_model()->GetSplitForTab(3).has_value());
  EXPECT_TRUE(browser()->tab_strip_model()->GetSplitForTab(4).has_value());

  // Use the TabsMoveFunction to move tab at index 0 to the middle of the split
  // view with tabs 3 and 4.
  int tab_id = tab_ids[0];
  auto function = base::MakeRefCounted<TabsMoveFunction>();
  function->set_extension(extension);
  constexpr char kFormatArgs[] = R"([[%d], {"index": 3}])";
  const std::string args = base::StringPrintf(kFormatArgs, tab_id);

  EXPECT_TRUE(utils::RunFunction(function.get(), args, profile(),
                                 utils::FunctionMode::kNone));

  // Expect that the tab has been moved between the two tabs previously in a
  // split view and that the split view has been destroyed.
  EXPECT_EQ(browser()->tab_strip_model()->GetWebContentsAt(2),
            web_contentses[3]);
  EXPECT_EQ(browser()->tab_strip_model()->GetWebContentsAt(3),
            web_contentses[0]);
  EXPECT_EQ(browser()->tab_strip_model()->GetWebContentsAt(4),
            web_contentses[4]);
  EXPECT_FALSE(browser()->tab_strip_model()->GetSplitForTab(2).has_value());
  EXPECT_FALSE(browser()->tab_strip_model()->GetSplitForTab(4).has_value());
}

// Tests that calling chrome.tabs.move() works when a tab within a split view is
// moved.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, MoveFromSplitView) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("TabsMoveFromSplitView").Build();

  // Add several web contents to the browser and get their tab IDs.
  auto [tab_ids, web_contentses] =
      CreateAndGetTabData(GetTabListInterface(), 5);

  // Create a split with tabs 3 and 4.
  browser()->tab_strip_model()->AddToNewSplit(
      {3}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kTabContextMenu);
  EXPECT_TRUE(browser()->tab_strip_model()->GetSplitForTab(3).has_value());
  EXPECT_TRUE(browser()->tab_strip_model()->GetSplitForTab(4).has_value());

  // Use the TabsMoveFunction to move split tab at index 3 to index 0.
  int tab_id = tab_ids[3];
  auto function = base::MakeRefCounted<TabsMoveFunction>();
  function->set_extension(extension);
  constexpr char kFormatArgs[] = R"([[%d], {"index": 0}])";
  const std::string args = base::StringPrintf(kFormatArgs, tab_id);

  EXPECT_TRUE(utils::RunFunction(function.get(), args, profile(),
                                 utils::FunctionMode::kNone));

  // Expect that the tab has been moved to index 0 and the original split view
  // is removed.
  EXPECT_EQ(browser()->tab_strip_model()->GetWebContentsAt(0),
            web_contentses[3]);
  EXPECT_EQ(browser()->tab_strip_model()->GetWebContentsAt(1),
            web_contentses[0]);
  EXPECT_FALSE(browser()->tab_strip_model()->GetSplitForTab(0).has_value());
  EXPECT_FALSE(browser()->tab_strip_model()->GetSplitForTab(4).has_value());
}

// Tests that chrome.tabs.duplicate removes split view.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, DuplicateSplitView) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("TabsDuplicateSplitView").Build();

  // Add a couple of web contents to the browser and mark them as split.
  std::vector<int> tab_ids =
      CreateAndGetTabData(GetTabListInterface(), 2).tab_ids;
  browser()->tab_strip_model()->ActivateTabAt(0);
  browser()->tab_strip_model()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kTabContextMenu);

  // Check that the two tabs are split
  EXPECT_TRUE(browser()->tab_strip_model()->GetSplitForTab(0).has_value());
  EXPECT_TRUE(browser()->tab_strip_model()->GetSplitForTab(1).has_value());

  // Use the TabsDuplicateFunction to duplicate the tab at index 0.
  int tab_id = tab_ids[0];
  auto function = base::MakeRefCounted<TabsDuplicateFunction>();
  function->set_extension(extension);
  constexpr char kFormatArgs[] = R"([%d])";
  const std::string args = base::StringPrintf(kFormatArgs, tab_id);

  EXPECT_TRUE(utils::RunFunction(function.get(), args, profile(),
                                 utils::FunctionMode::kNone));

  // Expect that there is one new tab in the tab strip the split view has been
  // removed.
  EXPECT_EQ(3, browser()->tab_strip_model()->count());
  EXPECT_FALSE(browser()->tab_strip_model()->GetSplitForTab(0).has_value());
  EXPECT_FALSE(browser()->tab_strip_model()->GetSplitForTab(1).has_value());
  EXPECT_FALSE(browser()->tab_strip_model()->GetSplitForTab(2).has_value());
}

// Tests that calling chrome.tabs.discard on an inactive tab in an active split
// will discard that tab.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, DiscardInactiveTabInActiveSplitView) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("TabsDeleteFromSplitView").Build();

  // Add a couple of web contents to the browser and mark them as split.
  std::vector<int> tab_ids =
      CreateAndGetTabData(GetTabListInterface(), 2).tab_ids;
  browser()->tab_strip_model()->ActivateTabAt(0);
  browser()->tab_strip_model()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kTabContextMenu);

  // Check that the two tabs are split and the tab at index 0 is active.
  EXPECT_TRUE(browser()->tab_strip_model()->GetSplitForTab(0).has_value());
  EXPECT_TRUE(browser()->tab_strip_model()->GetSplitForTab(1).has_value());
  EXPECT_EQ(0, browser()->tab_strip_model()->active_index());

  // The tab discard function should succeed.
  int tab_id = tab_ids[1];
  auto function = base::MakeRefCounted<TabsDiscardFunction>();
  function->set_extension(extension);
  EXPECT_TRUE(utils::RunFunction(function.get(),
                                 base::StringPrintf("[%d]", tab_id), profile(),
                                 utils::FunctionMode::kNone));

  // The tab should be discarded.
  content::WebContents* new_contents_at_index =
      browser()->tab_strip_model()->GetWebContentsAt(1);
  EXPECT_TRUE(new_contents_at_index->WasDiscarded());
}

// Tests that calling chrome.tabs.delete works when a tab within a split view
// is deleted.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, DeleteFromSplitView) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("TabsDeleteFromSplitView").Build();

  // Add a couple of web contents to the browser and mark them as split.
  std::vector<int> tab_ids =
      CreateAndGetTabData(GetTabListInterface(), 2).tab_ids;
  browser()->tab_strip_model()->ActivateTabAt(0);
  browser()->tab_strip_model()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kTabContextMenu);

  // Check that the two tabs are split
  EXPECT_TRUE(browser()->tab_strip_model()->GetSplitForTab(0).has_value());
  EXPECT_TRUE(browser()->tab_strip_model()->GetSplitForTab(1).has_value());

  // Use the TabsRemoveFunction to remove the tab at index 0.
  int tab_id = tab_ids[0];
  auto function = base::MakeRefCounted<TabsRemoveFunction>();
  function->set_extension(extension);
  constexpr char kFormatArgs[] = R"([[%d]])";
  const std::string args = base::StringPrintf(kFormatArgs, tab_id);

  EXPECT_TRUE(utils::RunFunction(function.get(), args, profile(),
                                 utils::FunctionMode::kNone));

  // Expect that the tab has been removed and the remaining tab is not in a
  // split view.
  EXPECT_EQ(1, browser()->tab_strip_model()->count());
  EXPECT_FALSE(browser()->tab_strip_model()->GetSplitForTab(0).has_value());
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, QueryWithSplitView) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("TabsDeleteFromSplitView").Build();

  // Add a couple of web contents to the browser and mark the first two as
  // split.
  CreateAndGetTabData(GetTabListInterface(), 5);
  browser()->tab_strip_model()->ActivateTabAt(0);
  browser()->tab_strip_model()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kTabContextMenu);

  // Check that the two tabs are split
  EXPECT_TRUE(browser()->tab_strip_model()->GetSplitForTab(0).has_value());
  EXPECT_TRUE(browser()->tab_strip_model()->GetSplitForTab(1).has_value());

  // Use the TabsQueryFunction to get the list of tabs without a split.
  const char* kNoSplitQueryInfo = "[{\"splitViewId\": -1}]";
  base::ListValue tabs_list_without_split =
      RunQueryFunction(extension.get(), kNoSplitQueryInfo);
  EXPECT_EQ(3u, tabs_list_without_split.size());

  int split_id = ExtensionTabUtil::GetSplitId(
      browser()->tab_strip_model()->GetSplitForTab(0).value());

  constexpr char kFormatArgs[] = R"([{"splitViewId": %d}])";
  const std::string args = base::StringPrintf(kFormatArgs, split_id);
  base::ListValue tabs_list_with_split =
      RunQueryFunction(extension.get(), args.c_str());
  EXPECT_EQ(2u, tabs_list_with_split.size());
  EXPECT_EQ(split_id, tabs_list_with_split[0].GetDict().FindInt("splitViewId"));
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, UngroupSingleTabFromSplitView) {
  TabListInterface* tab_list = GetTabListInterface();

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("TabsUngroupSingleTabFromSplitView").Build();

  // Add a couple of web contents to the browser and mark the first two as
  // split.
  std::vector<int> tab_ids =
      CreateAndGetTabData(GetTabListInterface(), 5).tab_ids;
  browser()->tab_strip_model()->ActivateTabAt(0);
  browser()->tab_strip_model()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kTabContextMenu);

  // Add tabs 0 and 1 to a group.
  std::optional<tab_groups::TabGroupId> group = tab_list->CreateTabGroup(
      {tab_list->GetTab(0)->GetHandle(), tab_list->GetTab(1)->GetHandle()});
  ASSERT_TRUE(group.has_value());

  // Use the TabsUngroupFunction to ungroup tab 1
  auto function = base::MakeRefCounted<TabsUngroupFunction>();
  function->set_extension(extension);
  constexpr char kFormatArgs[] = R"([[%d]])";
  const std::string args = base::StringPrintf(kFormatArgs, tab_ids[1]);
  ASSERT_TRUE(utils::RunFunction(function.get(), args, profile(),
                                 utils::FunctionMode::kNone));

  // Expect the group to be deleted because all tabs were ungrouped from it but
  // the split view will remain.
  EXPECT_FALSE(tab_list->GetTab(0)->GetGroup());
  EXPECT_FALSE(tab_list->GetTab(1)->GetGroup());
  EXPECT_TRUE(browser()->tab_strip_model()->GetSplitForTab(0).has_value());
  EXPECT_TRUE(browser()->tab_strip_model()->GetSplitForTab(1).has_value());
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, UngroupBothTabsFromSplitView) {
  TabListInterface* tab_list = GetTabListInterface();

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("TabsUngroupBothTabsFromSplitView").Build();

  // Add a couple of web contents to the browser and mark the first two as
  // split.
  std::vector<int> tab_ids =
      CreateAndGetTabData(GetTabListInterface(), 5).tab_ids;
  browser()->tab_strip_model()->ActivateTabAt(0);
  browser()->tab_strip_model()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kTabContextMenu);

  // Add tabs 0 and 1 to a group.
  std::optional<tab_groups::TabGroupId> group = tab_list->CreateTabGroup(
      {tab_list->GetTab(0)->GetHandle(), tab_list->GetTab(1)->GetHandle()});
  ASSERT_TRUE(group.has_value());

  // Use the TabsUngroupFunction to ungroup tabs 0 and 1
  auto function = base::MakeRefCounted<TabsUngroupFunction>();
  function->set_extension(extension);
  constexpr char kFormatArgs[] = R"([[%d, %d]])";
  const std::string args =
      base::StringPrintf(kFormatArgs, tab_ids[0], tab_ids[1]);
  ASSERT_TRUE(utils::RunFunction(function.get(), args, profile(),
                                 utils::FunctionMode::kNone));

  // Expect the group to be deleted because all tabs were ungrouped from it but
  // the split view will remain.
  EXPECT_FALSE(tab_list->GetTab(0)->GetGroup());
  EXPECT_FALSE(tab_list->GetTab(1)->GetGroup());
  EXPECT_TRUE(browser()->tab_strip_model()->GetSplitForTab(0).has_value());
  EXPECT_TRUE(browser()->tab_strip_model()->GetSplitForTab(1).has_value());
}

IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, GroupSingleTabInSplitView) {
  TabListInterface* tab_list = GetTabListInterface();

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("TabsGroupSingleTabInSplitView").Build();

  // Add a couple of web contents to the browser and mark them as split.
  std::vector<int> tab_ids =
      CreateAndGetTabData(GetTabListInterface(), 2).tab_ids;
  browser()->tab_strip_model()->ActivateTabAt(0);
  browser()->tab_strip_model()->AddToNewSplit(
      {1}, split_tabs::SplitTabVisualData(),
      split_tabs::SplitTabCreatedSource::kTabContextMenu);

  // Verify that tabs are in a split view.
  EXPECT_TRUE(browser()->tab_strip_model()->GetSplitForTab(0).has_value());
  EXPECT_TRUE(browser()->tab_strip_model()->GetSplitForTab(1).has_value());

  // Use the TabsGroupFunction to group tab 0.
  auto function = base::MakeRefCounted<TabsGroupFunction>();
  function->set_extension(extension);
  constexpr char kFormatArgs[] = R"([{"tabIds": [%d]}])";
  const std::string args = base::StringPrintf(kFormatArgs, tab_ids[0]);
  ASSERT_TRUE(utils::RunFunction(function.get(), args, profile(),
                                 utils::FunctionMode::kNone));

  // Expect both tabs to be in the same group and still in a split view.
  std::optional<tab_groups::TabGroupId> group = tab_list->GetTab(0)->GetGroup();
  EXPECT_TRUE(group.has_value());
  EXPECT_EQ(group, tab_list->GetTab(1)->GetGroup());
  EXPECT_TRUE(browser()->tab_strip_model()->GetSplitForTab(0).has_value());
  EXPECT_TRUE(browser()->tab_strip_model()->GetSplitForTab(1).has_value());
}

// Verifies that TabsCreateSplitFunction and TabsCreateFunction (with
// splitWithTabId) return an error rather than crashing on a null TabInterface
// when targeting a standalone WebContents without a TabInterface.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       TabsCreateSplit_StandaloneTabRejected) {
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(content::WebContents::CreateParams(profile()));
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  const int standalone_tab_id = ExtensionTabUtil::GetTabId(web_contents.get());
  ASSERT_NE(standalone_tab_id, api::tabs::TAB_ID_NONE);

  const SessionID standalone_window_id = SessionID::NewUnique();
  TestStandaloneWindowController standalone_controller(
      /*base_window=*/nullptr, profile(), standalone_window_id,
      web_contents.get());

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("CreateSplitStandaloneTabTest").Build();
  {
    auto function = base::MakeRefCounted<TabsCreateSplitFunction>();
    function->set_extension(extension.get());
    std::string args = base::StringPrintf(R"([[%d, %d]])", standalone_tab_id,
                                          standalone_tab_id + 1);
    std::string error =
        utils::RunFunctionAndReturnError(function.get(), args, profile());
    EXPECT_EQ(ExtensionTabUtil::kTabStripNotEditableError, error);
  }
  {
    auto function = base::MakeRefCounted<TabsCreateFunction>();
    function->set_extension(extension.get());
    const int browser_window_id =
        ExtensionTabUtil::GetWindowId(browser_window_interface());
    std::string args = base::StringPrintf(
        R"([{"windowId": %d, "splitWithTabId": %d}])", browser_window_id,
        standalone_tab_id);
    std::string error =
        utils::RunFunctionAndReturnError(function.get(), args, profile());
    EXPECT_EQ(tabs_constants::kSplitViewCreationFailedError, error);
  }
}

#endif  // !BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID)
class ExtensionTabsDiscardTest : public ExtensionTabsTest,
                                 public ::testing::WithParamInterface<bool> {
 public:
  ExtensionTabsDiscardTest() {
    scoped_feature_list_.InitWithFeatureState(features::kWebContentsDiscard,
                                              GetParam());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(WebContentsDiscard,
                         ExtensionTabsDiscardTest,
                         ::testing::Bool());

IN_PROC_BROWSER_TEST_P(ExtensionTabsDiscardTest, DiscardEvent) {
  TestExtensionDir test_dir;
  test_dir.WriteManifest(R"({
    "name": "Discard Event Test",
    "version": "1.0",
    "manifest_version": 3,
    "background": {
      "service_worker": "background.js"
    }
  })");

  std::string event_name;
  std::string event_listener;
  if (base::FeatureList::IsEnabled(features::kWebContentsDiscard)) {
    event_name = "onUpdated";
    event_listener = R"(
        function(tab_id, change_info, updated_tab) {
          if (tab_id === created_tab.id && change_info.discarded === true) {
            chrome.test.sendMessage("success");
          }
          // Ignore extra non-matching updates.
        }
                     )";
  } else {
    event_name = "onReplaced";
    event_listener = R"(
        function(new_tab_id, old_tab_id) {
          if (old_tab_id === created_tab.id && new_tab_id !== created_tab.id) {
            chrome.test.sendMessage("success");
          } else {
            chrome.test.sendMessage("failure");
          }
        }
                     )";
  }
  test_dir.WriteFile(FILE_PATH_LITERAL("background.js"),
                     base::StringPrintf(R"(
      chrome.tabs.create({"url": "about:blank"}, function(created_tab) {
        chrome.tabs.%s.addListener(%s);
        chrome.tabs.discard(created_tab.id);
      });
                                     )",
                                        event_name, event_listener));

  ExtensionTestMessageListener success_listener("success");

  const Extension* extension = LoadExtension(test_dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // Wait for the JS to discard the tab, catch the event and send "success".
  ASSERT_TRUE(success_listener.WaitUntilSatisfied());
}

#endif  // !BUILDFLAG(IS_ANDROID)

// Verifies that TabsMoveFunction::MoveTab returns kTabStripNotEditableError
// rather than crashing on a null source_tab_list when moving a tab within a
// standalone WindowController that has no BrowserWindowInterface.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       TabsMove_IntraStandaloneWindowRejected) {
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(content::WebContents::CreateParams(profile()));
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  const int tab_id = ExtensionTabUtil::GetTabId(web_contents.get());
  ASSERT_NE(tab_id, api::tabs::TAB_ID_NONE);

  const SessionID standalone_window_id = SessionID::NewUnique();
  TestStandaloneWindowController standalone_controller(
      /*base_window=*/nullptr, profile(), standalone_window_id,
      web_contents.get());

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("MoveStandaloneTabTest").Build();
  auto function = base::MakeRefCounted<TabsMoveFunction>();
  function->set_extension(extension.get());
  std::string args = base::StringPrintf(R"([%d, {"index": 0}])", tab_id);
  std::string error =
      utils::RunFunctionAndReturnError(function.get(), args, profile());
  EXPECT_EQ(ExtensionTabUtil::kTabStripNotEditableError, error);
}

// Verifies that TabsReloadFunction returns kNotAllowedForPictureInPictureError
// when targeting a Document Picture-in-Picture child WebContents.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       TabsReload_PictureInPictureWindowRejected) {
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(content::WebContents::CreateParams(profile()));
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  const int tab_id = ExtensionTabUtil::GetTabId(web_contents.get());
  ASSERT_NE(tab_id, api::tabs::TAB_ID_NONE);

  PictureInPictureWindowManager::GetInstance()->EnterDocumentPictureInPicture(
      GetActiveWebContents(), web_contents.get());
  ASSERT_TRUE(
      PictureInPictureWindowManager::IsChildWebContents(web_contents.get()));

  const SessionID standalone_window_id = SessionID::NewUnique();
  TestStandaloneWindowController standalone_controller(
      /*base_window=*/nullptr, profile(), standalone_window_id,
      web_contents.get());

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("ReloadPipTabTest").Build();
  auto function = base::MakeRefCounted<TabsReloadFunction>();
  function->set_extension(extension.get());
  std::string args = base::StringPrintf("[%d]", tab_id);
  std::string error =
      utils::RunFunctionAndReturnError(function.get(), args, profile());
  EXPECT_EQ(tabs_constants::kNotAllowedForPictureInPictureError, error);
}

// Verifies that TabsMoveFunction, WindowsCreateFunction, and TabsGroupFunction
// return kNotAllowedForPictureInPictureError when attempting to move or group a
// Document Picture-in-Picture child WebContents.
IN_PROC_BROWSER_TEST_F(
    ExtensionTabsTest,
    TabsMoveAndWindowsCreate_PictureInPictureWindowRejected) {
  BrowserWindowInterface* pip_browser =
      CreateBrowserWindowWithType(BrowserWindowInterface::Type::TYPE_NORMAL);
  TabListInterface* pip_tab_list = TabListInterface::From(pip_browser);
  if (pip_tab_list->GetTabCount() == 0) {
    pip_tab_list->OpenTab(GURL(url::kAboutBlankURL), -1);
  }
  content::WebContents* raw_pip_contents =
      pip_tab_list->GetTab(0)->GetContents();
  const int pip_tab_id = ExtensionTabUtil::GetTabId(raw_pip_contents);
  ASSERT_NE(pip_tab_id, api::tabs::TAB_ID_NONE);

  PictureInPictureWindowManager::GetInstance()->EnterDocumentPictureInPicture(
      GetActiveWebContents(), raw_pip_contents);
  ASSERT_TRUE(
      PictureInPictureWindowManager::IsChildWebContents(raw_pip_contents));

  const int normal_window_id =
      ExtensionTabUtil::GetWindowId(browser_window_interface());
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("MovePipTabTest").Build();

  // Moving within the same window should be rejected.
  {
    auto move_within_function = base::MakeRefCounted<TabsMoveFunction>();
    move_within_function->set_extension(extension.get());
    std::string args = base::StringPrintf(R"([%d, {"index": 0}])", pip_tab_id);
    std::string error = utils::RunFunctionAndReturnError(
        move_within_function.get(), args, profile());
    EXPECT_EQ(tabs_constants::kNotAllowedForPictureInPictureError, error);
  }

  // Moving the PiP tab into another browser window should be rejected.
  {
    auto move_to_window_function = base::MakeRefCounted<TabsMoveFunction>();
    move_to_window_function->set_extension(extension.get());
    std::string args = base::StringPrintf(
        R"([%d, {"windowId": %d, "index": 0}])", pip_tab_id, normal_window_id);
    std::string error = utils::RunFunctionAndReturnError(
        move_to_window_function.get(), args, profile());
    EXPECT_EQ(tabs_constants::kNotAllowedForPictureInPictureError, error);
  }

  // Creating a new window adopting the PiP tab should be rejected.
  {
    auto create_window_function = base::MakeRefCounted<WindowsCreateFunction>();
    create_window_function->set_extension(extension.get());
    std::string args = base::StringPrintf(R"([{"tabId": %d}])", pip_tab_id);
    std::string error = utils::RunFunctionAndReturnError(
        create_window_function.get(), args, profile());
    EXPECT_EQ(tabs_constants::kNotAllowedForPictureInPictureError, error);
  }

  // Grouping the PiP tab should be rejected.
  {
    auto group_function = base::MakeRefCounted<TabsGroupFunction>();
    group_function->set_extension(extension.get());
    std::string args = base::StringPrintf(
        R"([{"tabIds": %d, "createProperties": {"windowId": %d}}])", pip_tab_id,
        normal_window_id);
    std::string error =
        utils::RunFunctionAndReturnError(group_function.get(), args, profile());
    EXPECT_EQ(tabs_constants::kNotAllowedForPictureInPictureError, error);
  }

  PictureInPictureWindowManager::GetInstance()->ExitPictureInPicture();
}

// Verifies that TabsUpdateFunction returns an error rather than crashing on a
// null TabInterface when openerTabId specifies a standalone tab without a
// TabInterface.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       TabsUpdate_StandaloneOpenerTabIdRejected) {
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile()));
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  const int standalone_tab_id = ExtensionTabUtil::GetTabId(web_contents.get());
  ASSERT_NE(standalone_tab_id, api::tabs::TAB_ID_NONE);

  const SessionID standalone_window_id = SessionID::NewUnique();
  TestStandaloneWindowController standalone_controller(
      /*base_window=*/nullptr, profile(), standalone_window_id,
      web_contents.get());

  const int target_tab_id = ExtensionTabUtil::GetTabId(GetActiveWebContents());
  ASSERT_NE(target_tab_id, api::tabs::TAB_ID_NONE);

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("UpdateStandaloneOpenerTabTest").Build();
  auto function = base::MakeRefCounted<TabsUpdateFunction>();
  function->set_extension(extension.get());
  std::string args = base::StringPrintf(R"([%d, {"openerTabId": %d}])",
                                        target_tab_id, standalone_tab_id);
  std::string error =
      utils::RunFunctionAndReturnError(function.get(), args, profile());
  EXPECT_EQ("Tab opener must be in the same window as the updated tab.", error);
}

// Regression test for crbug.com/415848455: verifies that
// `chrome.tabs.create()` sets `initiator_origin` to the calling extension's
// origin so `SameSite=Strict` cookies are excluded across a 301 cross-site
// redirect.
IN_PROC_BROWSER_TEST_F(
    ExtensionTabsTest,
    TabsCreate_ExcludesSameSiteStrictCookiesOnCrossSiteRedirect) {
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL set_cookies_url = embedded_test_server()->GetURL(
      "a.com",
      "/set-cookie?strict_cookie=1;SameSite=Strict&lax_cookie=1;SameSite=Lax");
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), set_cookies_url));

  const GURL target_url =
      embedded_test_server()->GetURL("a.com", "/echoheader?Cookie");
  const GURL redirect_url = embedded_test_server()->GetURL(
      "b.com", "/server-redirect-301?" + target_url.spec());

  content::TestNavigationObserver nav_observer(target_url);
  nav_observer.StartWatchingNewWebContents();

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("TabsCreateInitiatorTest").Build();
  auto function = base::MakeRefCounted<TabsCreateFunction>();
  function->set_extension(extension.get());

  const std::string args =
      base::StringPrintf(R"([{"url": "%s"}])", redirect_url.spec().c_str());
  base::DictValue result = utils::ToDict(
      utils::RunFunctionAndReturnSingleResult(function.get(), args, profile()));

  nav_observer.Wait();
  EXPECT_EQ(nav_observer.last_initiator_origin(), extension->origin());

  std::optional<int> tab_id = result.FindInt(extension_misc::kId);
  ASSERT_TRUE(tab_id.has_value());
  content::WebContents* created_tab = nullptr;
  ASSERT_TRUE(ExtensionTabUtil::GetTabById(
      *tab_id, profile(), /*include_incognito=*/false, &created_tab));
  ASSERT_TRUE(created_tab);
  content::WaitForLoadStop(created_tab);

  EXPECT_EQ("lax_cookie=1",
            content::EvalJs(created_tab, "document.body.textContent"));
}

// Verifies that `chrome.tabs.create()` with a `view-source:` URL wrapping an
// HTTP(S) URL also sets `initiator_origin`, so `SameSite=Strict` cookies are
// excluded across a 301 cross-site redirect.
IN_PROC_BROWSER_TEST_F(
    ExtensionTabsTest,
    TabsCreate_ViewSource_ExcludesSameSiteStrictCookiesOnCrossSiteRedirect) {
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL set_cookies_url = embedded_test_server()->GetURL(
      "a.com",
      "/set-cookie?strict_cookie=1;SameSite=Strict&lax_cookie=1;SameSite=Lax");
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), set_cookies_url));

  const GURL target_url =
      embedded_test_server()->GetURL("a.com", "/echoheader?Cookie");
  const GURL redirect_url = embedded_test_server()->GetURL(
      "b.com", "/server-redirect-301?" + target_url.spec());
  const GURL view_source_url(std::string(content::kViewSourceScheme) + ":" +
                             redirect_url.spec());

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("TabsCreateViewSourceInitiatorTest").Build();
  auto function = base::MakeRefCounted<TabsCreateFunction>();
  function->set_extension(extension.get());

  const std::string args =
      base::StringPrintf(R"([{"url": "%s"}])", view_source_url.spec().c_str());
  base::DictValue result = utils::ToDict(
      utils::RunFunctionAndReturnSingleResult(function.get(), args, profile()));

  std::optional<int> tab_id = result.FindInt(extension_misc::kId);
  ASSERT_TRUE(tab_id.has_value());
  content::WebContents* created_tab = nullptr;
  ASSERT_TRUE(ExtensionTabUtil::GetTabById(
      *tab_id, profile(), /*include_incognito=*/false, &created_tab));
  ASSERT_TRUE(created_tab);
  ASSERT_TRUE(content::WaitForLoadStop(created_tab));

  ASSERT_TRUE(created_tab->GetController().GetLastCommittedEntry());
  EXPECT_TRUE(
      created_tab->GetController().GetLastCommittedEntry()->IsViewSourceMode());
  EXPECT_EQ(
      GURL(std::string(content::kViewSourceScheme) + ":" + target_url.spec()),
      created_tab->GetLastCommittedURL());
  const std::string page_text =
      content::EvalJs(created_tab, "document.body.textContent").ExtractString();
  EXPECT_THAT(page_text, testing::HasSubstr("lax_cookie=1"));
  EXPECT_THAT(page_text, testing::Not(testing::HasSubstr("strict_cookie")));
}

// Regression test for crbug.com/415848455: verifies that
// `chrome.windows.create()` (without `setSelfAsOpener`) sets `initiator_origin`
// to the calling extension's origin so `SameSite=Strict` cookies are excluded
// across a 301 cross-site redirect.
IN_PROC_BROWSER_TEST_F(
    ExtensionTabsTest,
    WindowsCreate_ExcludesSameSiteStrictCookiesOnCrossSiteRedirect) {
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL set_cookies_url = embedded_test_server()->GetURL(
      "a.com",
      "/set-cookie?strict_cookie=1;SameSite=Strict&lax_cookie=1;SameSite=Lax");
  ASSERT_TRUE(content::NavigateToURL(GetActiveWebContents(), set_cookies_url));

  const GURL target_url =
      embedded_test_server()->GetURL("a.com", "/echoheader?Cookie");
  const GURL redirect_url = embedded_test_server()->GetURL(
      "b.com", "/server-redirect-301?" + target_url.spec());

  content::TestNavigationObserver nav_observer(target_url);
  nav_observer.StartWatchingNewWebContents();

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("WindowsCreateInitiatorTest").Build();
  auto function = base::MakeRefCounted<WindowsCreateFunction>();
  function->set_extension(extension.get());

  const std::string args =
      base::StringPrintf(R"([{"url": "%s"}])", redirect_url.spec().c_str());
  base::DictValue result = utils::ToDict(
      utils::RunFunctionAndReturnSingleResult(function.get(), args, profile()));

  nav_observer.Wait();
  EXPECT_EQ(nav_observer.last_initiator_origin(), extension->origin());

  const base::ListValue* tabs = result.FindList(ExtensionTabUtil::kTabsKey);
  ASSERT_TRUE(tabs);
  ASSERT_EQ(1u, tabs->size());
  ASSERT_TRUE((*tabs)[0].is_dict());
  std::optional<int> tab_id = (*tabs)[0].GetDict().FindInt(extension_misc::kId);
  ASSERT_TRUE(tab_id.has_value());

  content::WebContents* created_tab = nullptr;
  ASSERT_TRUE(ExtensionTabUtil::GetTabById(
      *tab_id, profile(), /*include_incognito=*/false, &created_tab));
  ASSERT_TRUE(created_tab);
  content::WaitForLoadStop(created_tab);

  EXPECT_EQ("lax_cookie=1",
            content::EvalJs(created_tab, "document.body.textContent"));
}

// Verifies that when one extension overrides `chrome://newtab` without listing
// its page in `web_accessible_resources`, another extension calling
// `chrome.tabs.create()` can still open the overridden new tab page.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       TabsCreate_NewTabOverrideFromAnotherExtension) {
  TestExtensionDir ntp_dir;
  ntp_dir.WriteManifest(R"({
    "name": "Custom NTP",
    "version": "1.0",
    "manifest_version": 3,
    "chrome_url_overrides": {
      "newtab": "newtab.html"
    }
  })");
  ntp_dir.WriteFile(FILE_PATH_LITERAL("newtab.html"),
                    "<html><body>Custom NTP</body></html>");
  const Extension* ntp_extension = LoadExtension(ntp_dir.UnpackedPath());
  ASSERT_TRUE(ntp_extension);

  scoped_refptr<const Extension> caller_extension =
      ExtensionBuilder("CallerExtension").Build();
  auto function = base::MakeRefCounted<TabsCreateFunction>();
  function->set_extension(caller_extension.get());

  base::DictValue result = utils::ToDict(
      utils::RunFunctionAndReturnSingleResult(function.get(), "[]", profile()));
  std::optional<int> tab_id = result.FindInt(extension_misc::kId);
  ASSERT_TRUE(tab_id.has_value());

  content::WebContents* created_tab = nullptr;
  ASSERT_TRUE(ExtensionTabUtil::GetTabById(
      *tab_id, profile(), /*include_incognito=*/false, &created_tab));
  ASSERT_TRUE(created_tab);
  content::WaitForLoadStop(created_tab);

  ASSERT_TRUE(created_tab->GetController().GetLastCommittedEntry());
  EXPECT_EQ(ntp_extension->GetResourceURL("newtab.html"),
            created_tab->GetController().GetLastCommittedEntry()->GetURL());
  EXPECT_EQ("Custom NTP",
            content::EvalJs(created_tab, "document.body.textContent.trim()"));
}

// Parameterized on the extension API (`chrome.tabs.create()` or
// `chrome.windows.create()`) used to open the new tab.
class ExtensionTabsOpenOtherExtensionPageTest
    : public ExtensionTabsTest,
      public testing::WithParamInterface<std::string> {};

// Regression test for crbug.com/586047471: verifies that an extension can open
// another extension's page that is not listed in `web_accessible_resources`
// via `chrome.tabs.create()` or `chrome.windows.create()` from its service
// worker.
IN_PROC_BROWSER_TEST_P(ExtensionTabsOpenOtherExtensionPageTest,
                       NonWebAccessiblePageLoads) {
  TestExtensionDir target_dir;
  target_dir.WriteManifest(R"({
    "name": "Target Extension",
    "version": "1.0",
    "manifest_version": 3
  })");
  target_dir.WriteFile(FILE_PATH_LITERAL("viewer.html"),
                       "<html><body>Viewer</body></html>");
  const Extension* target_extension = LoadExtension(target_dir.UnpackedPath());
  ASSERT_TRUE(target_extension);
  const GURL target_url = target_extension->GetResourceURL("viewer.html");

  TestExtensionDir caller_dir;
  caller_dir.WriteManifest(R"({
    "name": "Caller Extension",
    "version": "1.0",
    "manifest_version": 3,
    "background": {
      "service_worker": "background.js"
    }
  })");
  caller_dir.WriteFile(
      FILE_PATH_LITERAL("background.js"),
      base::StringPrintf("%s({url: '%s'});", GetParam().c_str(),
                         target_url.spec().c_str()));

  content::TestNavigationObserver nav_observer(target_url);
  nav_observer.StartWatchingNewWebContents();
  ASSERT_TRUE(LoadExtension(caller_dir.UnpackedPath()));
  nav_observer.Wait();

  EXPECT_EQ(net::OK, nav_observer.last_net_error_code())
      << net::ErrorToString(nav_observer.last_net_error_code());
  EXPECT_TRUE(nav_observer.last_navigation_succeeded());
}

INSTANTIATE_TEST_SUITE_P(All,
                         ExtensionTabsOpenOtherExtensionPageTest,
                         testing::Values("chrome.tabs.create",
                                         "chrome.windows.create"),
                         [](const testing::TestParamInfo<std::string>& info) {
                           return info.param == "chrome.tabs.create"
                                      ? "TabsCreate"
                                      : "WindowsCreate";
                         });

// Verifies that `chrome.tabs.create()` cannot open a `blob:` URL of another
// extension's origin: with the calling extension as `initiator_origin`,
// `ExtensionNavigationThrottle` blocks the cross-origin `blob:` navigation.
// `DisabledKillswitchAllowsOtherExtensionBlobUrl` below covers the behavior
// without an initiator.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       TabsCreate_OtherExtensionBlobUrlIsBlocked) {
  GURL blob_url;
  content::WebContents* created_tab = nullptr;
  ASSERT_NO_FATAL_FAILURE(
      OpenOtherExtensionBlobUrlWithTabsCreate(&blob_url, &created_tab));

  EXPECT_NE(blob_url, created_tab->GetLastCommittedURL());
}

#if !BUILDFLAG(IS_ANDROID)
namespace {

// Reports that Chrome is not the default handler for any scheme, so that the
// external protocol flow proceeds to the confirmation dialog.
class NotDefaultSchemeClientWorker
    : public shell_integration::DefaultSchemeClientWorker {
 public:
  explicit NotDefaultSchemeClientWorker(const GURL& url)
      : shell_integration::DefaultSchemeClientWorker(url) {}

 private:
  ~NotDefaultSchemeClientWorker() override = default;

  shell_integration::DefaultWebClientState CheckIsDefaultImpl() override {
    return shell_integration::NOT_DEFAULT;
  }
  std::u16string GetDefaultClientNameImpl() override { return u"TestApp"; }
  void SetAsDefaultImpl(base::OnceClosure on_finished_callback) override {
    std::move(on_finished_callback).Run();
  }
};

// Captures the `initiating_origin` passed to the external protocol dialog.
class InitiatingOriginCapturingExternalProtocolDelegate
    : public ExternalProtocolHandler::Delegate {
 public:
  InitiatingOriginCapturingExternalProtocolDelegate() {
    ExternalProtocolHandler::SetDelegateForTesting(this);
  }
  ~InitiatingOriginCapturingExternalProtocolDelegate() override {
    ExternalProtocolHandler::SetDelegateForTesting(nullptr);
  }

  // Waits for the dialog and returns the `initiating_origin` passed to it.
  std::optional<url::Origin> WaitForDialog() {
    run_loop_.Run();
    return initiating_origin_;
  }

  // ExternalProtocolHandler::Delegate:
  scoped_refptr<shell_integration::DefaultSchemeClientWorker> CreateShellWorker(
      const GURL& url) override {
    return base::MakeRefCounted<NotDefaultSchemeClientWorker>(url);
  }
  ExternalProtocolHandler::BlockState GetBlockState(const std::string& scheme,
                                                    Profile* profile) override {
    return ExternalProtocolHandler::UNKNOWN;
  }
  void BlockRequest() override {}
  void RunExternalProtocolDialog(
      const GURL& url,
      content::WebContents* web_contents,
      ui::PageTransition page_transition,
      bool has_user_gesture,
      const std::optional<url::Origin>& initiating_origin,
      const std::u16string& program_name) override {
    initiating_origin_ = initiating_origin;
    run_loop_.Quit();
  }
  void LaunchUrlWithoutSecurityCheck(
      const GURL& url,
      content::WebContents* web_contents) override {}
  void FinishedProcessingCheck() override {}

 private:
  base::RunLoop run_loop_;
  std::optional<url::Origin> initiating_origin_;
};

}  // namespace

// Verifies that `chrome.tabs.create()` with an external protocol URL passes the
// calling extension's origin to the external protocol handler, which uses it to
// attribute and gate the launch.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       TabsCreate_ExternalProtocolPassesExtensionOrigin) {
  InitiatingOriginCapturingExternalProtocolDelegate delegate;

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("ExternalProtocolInitiatorTest").Build();
  auto function = base::MakeRefCounted<TabsCreateFunction>();
  function->set_extension(extension.get());

  ASSERT_TRUE(utils::RunFunctionAndReturnSingleResult(
      function.get(), R"([{"url": "custom-scheme://action"}])", profile()));

  EXPECT_EQ(extension->origin(), delegate.WaitForDialog());
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Verifies that `chrome.tabs.create({url: 'about:blank'})` commits an opaque
// origin rather than inheriting the calling extension's origin.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       TabsCreate_AboutBlankCommitsOpaqueOrigin) {
  TestExtensionDir test_dir;
  test_dir.WriteManifest(R"({
    "name": "About Blank Origin Test",
    "version": "1.0",
    "manifest_version": 3,
    "background": {
      "service_worker": "background.js"
    }
  })");
  test_dir.WriteFile(FILE_PATH_LITERAL("background.js"), R"(
    chrome.tabs.create({url: 'about:blank'}, (tab) => {
      chrome.test.sendMessage(String(tab.id));
    });
  )");

  ExtensionTestMessageListener tab_id_listener;
  const Extension* extension = LoadExtension(test_dir.UnpackedPath());
  ASSERT_TRUE(extension);
  ASSERT_TRUE(tab_id_listener.WaitUntilSatisfied());

  int tab_id = -1;
  ASSERT_TRUE(base::StringToInt(tab_id_listener.message(), &tab_id));
  content::WebContents* created_tab = nullptr;
  ASSERT_TRUE(ExtensionTabUtil::GetTabById(
      tab_id, profile(), /*include_incognito=*/false, &created_tab));
  ASSERT_TRUE(created_tab);
  ASSERT_TRUE(content::WaitForLoadStop(created_tab));

  EXPECT_EQ(GURL(url::kAboutBlankURL), created_tab->GetLastCommittedURL());
  EXPECT_TRUE(
      created_tab->GetPrimaryMainFrame()->GetLastCommittedOrigin().opaque());
}

class ExtensionTabsInitiatorKillswitchTest : public ExtensionTabsTest {
 public:
  ExtensionTabsInitiatorKillswitchTest() {
    feature_list_.InitAndDisableFeature(
        extensions_features::kExtensionOpenTabSetInitiatorOrigin);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verifies that disabling `kExtensionOpenTabSetInitiatorOrigin` leaves
// `initiator_origin` unset for both `chrome.tabs.create()` and
// `chrome.windows.create()`.
IN_PROC_BROWSER_TEST_F(ExtensionTabsInitiatorKillswitchTest,
                       DisabledKillswitchLeavesInitiatorOriginUnset) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL target_url =
      embedded_test_server()->GetURL("a.com", "/empty.html");

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("KillswitchInitiatorTest").Build();

  {
    content::TestNavigationObserver nav_observer(target_url);
    nav_observer.StartWatchingNewWebContents();

    auto tabs_create = base::MakeRefCounted<TabsCreateFunction>();
    tabs_create->set_extension(extension.get());
    const std::string args =
        base::StringPrintf(R"([{"url": "%s"}])", target_url.spec().c_str());
    ASSERT_TRUE(utils::RunFunctionAndReturnSingleResult(tabs_create.get(), args,
                                                        profile()));

    nav_observer.Wait();
    EXPECT_FALSE(nav_observer.last_initiator_origin().has_value());
  }

  {
    content::TestNavigationObserver nav_observer(target_url);
    nav_observer.StartWatchingNewWebContents();

    auto windows_create = base::MakeRefCounted<WindowsCreateFunction>();
    windows_create->set_extension(extension.get());
    const std::string args =
        base::StringPrintf(R"([{"url": "%s"}])", target_url.spec().c_str());
    ASSERT_TRUE(utils::RunFunctionAndReturnSingleResult(windows_create.get(),
                                                        args, profile()));

    nav_observer.Wait();
    EXPECT_FALSE(nav_observer.last_initiator_origin().has_value());
  }
}

// Verifies that with `kExtensionOpenTabSetInitiatorOrigin` disabled (no
// `initiator_origin`), `chrome.tabs.create()` can open a `blob:` URL of another
// extension's origin. This is the control for
// `ExtensionTabsTest.TabsCreate_OtherExtensionBlobUrlIsBlocked`.
IN_PROC_BROWSER_TEST_F(ExtensionTabsInitiatorKillswitchTest,
                       DisabledKillswitchAllowsOtherExtensionBlobUrl) {
  GURL blob_url;
  content::WebContents* created_tab = nullptr;
  ASSERT_NO_FATAL_FAILURE(
      OpenOtherExtensionBlobUrlWithTabsCreate(&blob_url, &created_tab));

  EXPECT_EQ(blob_url, created_tab->GetLastCommittedURL());
  EXPECT_EQ("blob", content::EvalJs(created_tab, "document.body.textContent"));
}

// Verifies that WindowsGetAllFunction includes standalone WindowControllers
// that have no BrowserWindowInterface.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       WindowsGetAll_IncludesStandaloneWindowController) {
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile()));
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  const SessionID standalone_window_id = SessionID::NewUnique();
  sessions::SessionTabHelper::FromWebContents(web_contents.get())
      ->SetWindowID(standalone_window_id);
  const int tab_id = ExtensionTabUtil::GetTabId(web_contents.get());
  ASSERT_NE(tab_id, api::tabs::TAB_ID_NONE);

  TestStandaloneWindowController standalone_controller(
      /*base_window=*/nullptr, profile(), standalone_window_id,
      web_contents.get());

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("WindowsGetAllStandaloneTest").Build();
  auto function = base::MakeRefCounted<WindowsGetAllFunction>();
  function->set_extension(extension.get());
  base::ListValue windows =
      utils::ToList(utils::RunFunctionAndReturnSingleResult(
          function.get(), R"([{"populate": true}])", profile()));

  const base::DictValue* found_window = nullptr;
  for (const base::Value& window_val : windows) {
    const base::DictValue& dict = window_val.GetDict();
    if (dict.FindInt("id") == standalone_window_id.id()) {
      found_window = &dict;
      break;
    }
  }
  ASSERT_NE(nullptr, found_window);
  EXPECT_EQ("popup", *found_window->FindString("type"));
  EXPECT_EQ(true, found_window->FindBool("alwaysOnTop"));
  const base::ListValue* tabs =
      found_window->FindList(ExtensionTabUtil::kTabsKey);
  ASSERT_NE(nullptr, tabs);
  ASSERT_EQ(1u, tabs->size());
  EXPECT_EQ(tab_id, (*tabs)[0].GetDict().FindInt("id"));
}

// Verifies that WindowsUpdateFunction updates bounds and focus on a standalone
// WindowController's BaseWindow and rejects fullscreen/maximized/minimized
// states for Picture-in-Picture windows.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       WindowsUpdate_UpdatesStandaloneBaseWindow) {
  content::WebContents::CreateParams create_params(profile());
  create_params.picture_in_picture_options =
      blink::mojom::PictureInPictureWindowOptions();
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(create_params);
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  const SessionID standalone_window_id = SessionID::NewUnique();
  sessions::SessionTabHelper::FromWebContents(web_contents.get())
      ->SetWindowID(standalone_window_id);

  PictureInPictureWindowManager::GetInstance()->EnterDocumentPictureInPicture(
      GetActiveWebContents(), web_contents.get());
  ASSERT_TRUE(
      PictureInPictureWindowManager::IsChildWebContents(web_contents.get()));

  testing::NiceMock<ui::MockBaseWindow> base_window;
  gfx::Rect bounds(0, 0, 200, 200);
  bool is_active = false;
  ON_CALL(base_window, GetBounds)
      .WillByDefault(testing::ReturnPointee(&bounds));
  ON_CALL(base_window, SetBounds).WillByDefault(testing::SaveArg<0>(&bounds));
  ON_CALL(base_window, IsActive)
      .WillByDefault(testing::ReturnPointee(&is_active));
  ON_CALL(base_window, Activate)
      .WillByDefault(testing::Assign(&is_active, true));
#if BUILDFLAG(IS_ANDROID)
  ON_CALL(base_window, CanResize)
      .WillByDefault(testing::DoAll(
          testing::SetArgReferee<0>(ui::WindowResizePrecheckResult::kOk),
          testing::Return(true)));
#endif
  TestStandaloneWindowController standalone_controller(
      &base_window, profile(), standalone_window_id, web_contents.get());

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("WindowsUpdateStandaloneTest").Build();
  {
    auto function = base::MakeRefCounted<WindowsUpdateFunction>();
    function->set_extension(extension.get());
    std::string args = base::StringPrintf(
        R"([%d, {"left": 50, "top": 60, "width": 320, "height": 240, )"
        R"("focused": true}])",
        standalone_window_id.id());
    base::DictValue result =
        utils::ToDict(utils::RunFunctionAndReturnSingleResult(function.get(),
                                                              args, profile()));
    EXPECT_EQ(gfx::Rect(50, 60, 320, 240), base_window.GetBounds());
    EXPECT_TRUE(base_window.IsActive());
    EXPECT_EQ(standalone_window_id.id(), result.FindInt("id"));
    EXPECT_EQ(50, result.FindInt("left"));
    EXPECT_EQ(60, result.FindInt("top"));
    EXPECT_EQ(320, result.FindInt("width"));
    EXPECT_EQ(240, result.FindInt("height"));
    EXPECT_EQ(true, result.FindBool("focused"));
  }

  auto expect_disallowed_pip_states = [&]() {
    for (const char* state : {
             "fullscreen",
             "maximized",
             "minimized",
#if BUILDFLAG(IS_CHROMEOS)
             "locked-fullscreen",
#endif
         }) {
      auto function = base::MakeRefCounted<WindowsUpdateFunction>();
      function->set_extension(extension.get());
      std::string args = base::StringPrintf(R"([%d, {"state": "%s"}])",
                                            standalone_window_id.id(), state);
      std::string error =
          utils::RunFunctionAndReturnError(function.get(), args, profile());
      EXPECT_EQ(tabs_constants::kNotAllowedForPictureInPictureError, error);
    }
  };

  expect_disallowed_pip_states();

  // Simulate async page unload during Document PiP teardown, where
  // `PictureInPictureWindowManager` has already cleared its child pointer while
  // the standalone `WindowController` remains registered.
  PictureInPictureWindowManager::GetInstance()->ExitPictureInPicture();
  ASSERT_FALSE(
      PictureInPictureWindowManager::IsChildWebContents(web_contents.get()));
  expect_disallowed_pip_states();
}

// Verifies that TabsQueryFunction returns the active tab of a standalone
// WindowController across both targeted and untargeted queries.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       TabsQuery_StandaloneWindowIdReturnsTab) {
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile()));
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  RecentlyAudibleHelper::CreateForWebContents(web_contents.get());
  const SessionID standalone_window_id = SessionID::NewUnique();
  sessions::SessionTabHelper::FromWebContents(web_contents.get())
      ->SetWindowID(standalone_window_id);
  const int tab_id = ExtensionTabUtil::GetTabId(web_contents.get());
  ASSERT_NE(tab_id, api::tabs::TAB_ID_NONE);

  TestStandaloneWindowController standalone_controller(
      /*base_window=*/nullptr, profile(), standalone_window_id,
      web_contents.get());

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("TabsQueryStandaloneTest").Build();

  std::string targeted_query =
      base::StringPrintf(R"([{"windowId": %d}])", standalone_window_id.id());
  base::ListValue targeted_tabs =
      RunQueryFunction(extension.get(), targeted_query.c_str());
  ASSERT_EQ(1u, targeted_tabs.size());
  const base::DictValue& tab_dict = targeted_tabs[0].GetDict();
  EXPECT_EQ(tab_id, tab_dict.FindInt("id"));
  EXPECT_EQ(standalone_window_id.id(), tab_dict.FindInt("windowId"));
  EXPECT_EQ(true, tab_dict.FindBool("active"));
  EXPECT_EQ(true, tab_dict.FindBool("highlighted"));

  // Untargeted queries and active/highlighted queries should include the
  // standalone tab.
  auto contains_standalone_tab = [&](const base::ListValue& tabs_list) {
    for (const base::Value& val : tabs_list) {
      if (val.GetDict().FindInt("id") == tab_id) {
        return true;
      }
    }
    return false;
  };
  EXPECT_TRUE(
      contains_standalone_tab(RunQueryFunction(extension.get(), R"([{}])")));
  EXPECT_TRUE(contains_standalone_tab(
      RunQueryFunction(extension.get(), R"([{"active": true}])")));
  EXPECT_TRUE(contains_standalone_tab(
      RunQueryFunction(extension.get(), R"([{"highlighted": true}])")));

  // When called from inside the standalone window, currentWindow queries should
  // return its tab.
  auto current_window_function = base::MakeRefCounted<TabsQueryFunction>();
  current_window_function->set_extension(extension.get());
  base::ListValue current_window_tabs =
      utils::ToList(RunFunctionWithDispatcherDelegateAndReturnValue(
          current_window_function.get(), R"([{"currentWindow": true}])",
          &standalone_controller));
  ASSERT_EQ(1u, current_window_tabs.size());
  EXPECT_EQ(tab_id, current_window_tabs[0].GetDict().FindInt("id"));

  // Tab-level filters should also be evaluated for standalone windows.
  std::string inactive_query = base::StringPrintf(
      R"([{"windowId": %d, "active": false}])", standalone_window_id.id());
  EXPECT_TRUE(
      RunQueryFunction(extension.get(), inactive_query.c_str()).empty());
  std::string pinned_query = base::StringPrintf(
      R"([{"windowId": %d, "pinned": true}])", standalone_window_id.id());
  EXPECT_TRUE(RunQueryFunction(extension.get(), pinned_query.c_str()).empty());
  std::string audible_query = base::StringPrintf(
      R"([{"windowId": %d, "audible": true}])", standalone_window_id.id());
  EXPECT_TRUE(RunQueryFunction(extension.get(), audible_query.c_str()).empty());
  RecentlyAudibleHelper::FromWebContents(web_contents.get())
      ->SetRecentlyAudibleForTesting();
  EXPECT_EQ(1u,
            RunQueryFunction(extension.get(), audible_query.c_str()).size());
  RecentlyAudibleHelper::FromWebContents(web_contents.get())
      ->SetNotRecentlyAudibleForTesting();

  base::ListValue normal_tabs =
      RunQueryFunction(extension.get(), R"([{"windowType": "normal"}])");
  EXPECT_FALSE(contains_standalone_tab(normal_tabs));
}

// Verifies that TabsCaptureVisibleTabFunction::GetWebContentsForID resolves the
// active WebContents of a standalone WindowController that has no
// BrowserWindowInterface.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       TabsCaptureVisibleTab_ResolvesStandaloneActiveTab) {
  ASSERT_TRUE(embedded_test_server()->Start());
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile()));
  content::NavigationController::LoadURLParams load_params(
      embedded_test_server()->GetURL("/empty.html"));
  web_contents->GetController().LoadURLWithParams(load_params);
  EXPECT_TRUE(content::WaitForLoadStop(web_contents.get()));
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  const SessionID standalone_window_id = SessionID::NewUnique();
  sessions::SessionTabHelper::FromWebContents(web_contents.get())
      ->SetWindowID(standalone_window_id);

  TestStandaloneWindowController standalone_controller(
      /*base_window=*/nullptr, profile(), standalone_window_id,
      web_contents.get());

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("CaptureStandaloneTest")
          .AddHostPermission("<all_urls>")
          .Build();
  auto function = base::MakeRefCounted<TabsCaptureVisibleTabFunction>();
  function->set_extension(extension.get());
  function->SetBrowserContextForTesting(profile());

  std::string error;
  EXPECT_EQ(web_contents.get(),
            function->GetWebContentsForID(standalone_window_id.id(), &error));
  EXPECT_TRUE(error.empty());
}

// Verifies that WindowsEventRouter dispatches windows.onCreated,
// windows.onBoundsChanged, and windows.onRemoved events for standalone popup
// WindowControllers without a BrowserWindowInterface.
IN_PROC_BROWSER_TEST_F(
    ExtensionTabsTest,
    WindowsEventRouter_DispatchesEventsForStandalonePopupWindow) {
  ASSERT_NE(nullptr, TabsWindowsAPI::Get(profile())->windows_event_router());

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("WindowsEventsStandaloneTest").Build();
  EventRouter* event_router = EventRouter::Get(profile());
  content::RenderProcessHost* process =
      GetActiveWebContents()->GetPrimaryMainFrame()->GetProcess();
  event_router->AddEventListenerForURL(api::windows::OnCreated::kEventName,
                                       process, extension->url());
  event_router->AddEventListenerForURL(
      api::windows::OnBoundsChanged::kEventName, process, extension->url());
  event_router->AddEventListenerForURL(api::windows::OnRemoved::kEventName,
                                       process, extension->url());

  TestEventRouterObserver event_observer(event_router);

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile()));
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  const SessionID standalone_window_id = SessionID::NewUnique();
  sessions::SessionTabHelper::FromWebContents(web_contents.get())
      ->SetWindowID(standalone_window_id);

  {
    TestStandaloneWindowController standalone_controller(
        /*base_window=*/nullptr, profile(), standalone_window_id,
        web_contents.get());
    auto created_it =
        event_observer.events().find(api::windows::OnCreated::kEventName);
    ASSERT_NE(created_it, event_observer.events().end());
    ASSERT_EQ(1u, created_it->second->args().size());
    EXPECT_EQ(standalone_window_id.id(),
              created_it->second->args()[0].GetDict().FindInt("id"));

    standalone_controller.NotifyWindowBoundsChanged();
    auto bounds_it =
        event_observer.events().find(api::windows::OnBoundsChanged::kEventName);
    ASSERT_NE(bounds_it, event_observer.events().end());
    ASSERT_EQ(1u, bounds_it->second->args().size());
    EXPECT_EQ(standalone_window_id.id(),
              bounds_it->second->args()[0].GetDict().FindInt("id"));
  }

  auto removed_it =
      event_observer.events().find(api::windows::OnRemoved::kEventName);
  ASSERT_NE(removed_it, event_observer.events().end());
  ASSERT_EQ(1u, removed_it->second->args().size());
  EXPECT_EQ(standalone_window_id.id(), removed_it->second->args()[0].GetInt());
}

// Verifies that TabsDiscardFunction returns
// kNotAllowedForPictureInPictureError when targeting a Picture-in-Picture
// child WebContents hosted in a standalone WindowController.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       TabsDiscard_PictureInPictureWindowRejected) {
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile()));
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  const SessionID standalone_window_id = SessionID::NewUnique();
  sessions::SessionTabHelper::FromWebContents(web_contents.get())
      ->SetWindowID(standalone_window_id);
  const int tab_id = ExtensionTabUtil::GetTabId(web_contents.get());
  ASSERT_NE(tab_id, api::tabs::TAB_ID_NONE);

  PictureInPictureWindowManager::GetInstance()->EnterDocumentPictureInPicture(
      GetActiveWebContents(), web_contents.get());
  ASSERT_TRUE(
      PictureInPictureWindowManager::IsChildWebContents(web_contents.get()));

  TestStandaloneWindowController standalone_controller(
      /*base_window=*/nullptr, profile(), standalone_window_id,
      web_contents.get());

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("TabsDiscardPiPTest").Build();
  auto function = base::MakeRefCounted<TabsDiscardFunction>();
  function->set_extension(extension.get());
  std::string args = base::StringPrintf("[%d]", tab_id);
  std::string error =
      utils::RunFunctionAndReturnError(function.get(), args, profile());
  EXPECT_EQ(tabs_constants::kNotAllowedForPictureInPictureError, error);
}

// Verifies that TabsUpdateFunction supports muting/unmuting a
// Picture-in-Picture child WebContents hosted in a standalone WindowController,
// treats updates matching the tab's fixed state as no-ops, and rejects all
// other property updates without partially applying the request, including
// while the Picture-in-Picture window is being torn down.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsUpdate_PictureInPictureWindow) {
  content::WebContents::CreateParams create_params(profile());
  create_params.picture_in_picture_options =
      blink::mojom::PictureInPictureWindowOptions();
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(create_params);
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  const SessionID standalone_window_id = SessionID::NewUnique();
  sessions::SessionTabHelper::FromWebContents(web_contents.get())
      ->SetWindowID(standalone_window_id);
  const int tab_id = ExtensionTabUtil::GetTabId(web_contents.get());
  ASSERT_NE(tab_id, api::tabs::TAB_ID_NONE);

  PictureInPictureWindowManager::GetInstance()->EnterDocumentPictureInPicture(
      GetActiveWebContents(), web_contents.get());
  ASSERT_TRUE(
      PictureInPictureWindowManager::IsChildWebContents(web_contents.get()));

  TestStandaloneWindowController standalone_controller(
      /*base_window=*/nullptr, profile(), standalone_window_id,
      web_contents.get());

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("TabsUpdatePiPTest").Build();
  auto run_update = [&](const Extension* caller,
                        const std::string& update_properties) {
    auto function = base::MakeRefCounted<TabsUpdateFunction>();
    function->set_extension(caller);
    return utils::ToDict(utils::RunFunctionAndReturnSingleResult(
        function.get(),
        base::StringPrintf("[%d, %s]", tab_id, update_properties.c_str()),
        profile()));
  };
  auto run_update_expect_error = [&](const std::string& update_properties) {
    auto function = base::MakeRefCounted<TabsUpdateFunction>();
    function->set_extension(extension.get());
    return utils::RunFunctionAndReturnError(
        function.get(),
        base::StringPrintf("[%d, %s]", tab_id, update_properties.c_str()),
        profile());
  };

  {
    base::DictValue result = run_update(extension.get(), R"({"muted": true})");
    EXPECT_TRUE(web_contents->IsAudioMuted());
    EXPECT_EQ(tab_id, result.FindInt("id"));
    EXPECT_EQ(0, result.FindInt("index"));
    const base::DictValue* muted_info = result.FindDict("mutedInfo");
    ASSERT_TRUE(muted_info);
    EXPECT_EQ(true, muted_info->FindBool("muted"));
    ASSERT_TRUE(muted_info->FindString("reason"));
    EXPECT_EQ("extension", *muted_info->FindString("reason"));
    ASSERT_TRUE(muted_info->FindString("extensionId"));
    EXPECT_EQ(extension->id(), *muted_info->FindString("extensionId"));
  }
  {
    base::DictValue result = run_update(extension.get(), R"({"muted": false})");
    EXPECT_FALSE(web_contents->IsAudioMuted());
    const base::DictValue* muted_info = result.FindDict("mutedInfo");
    ASSERT_TRUE(muted_info);
    EXPECT_EQ(false, muted_info->FindBool("muted"));
  }
  {
    // The tabs API is also exposed to some WebUI pages, where there is no
    // extension and the change is attributed to the user.
    base::DictValue result = run_update(nullptr, R"({"muted": true})");
    EXPECT_TRUE(web_contents->IsAudioMuted());
    const base::DictValue* muted_info = result.FindDict("mutedInfo");
    ASSERT_TRUE(muted_info);
    EXPECT_EQ(true, muted_info->FindBool("muted"));
    ASSERT_TRUE(muted_info->FindString("reason"));
    EXPECT_EQ("user", *muted_info->FindString("reason"));
    EXPECT_FALSE(muted_info->contains("extensionId"));
  }
  {
    // Updates matching the tab's fixed state are no-ops.
    base::DictValue result =
        run_update(extension.get(),
                   R"({"active": true, "selected": true, "highlighted": true,
            "pinned": false, "autoDiscardable": true})");
    EXPECT_EQ(tab_id, result.FindInt("id"));
    EXPECT_TRUE(web_contents->IsAudioMuted());
  }

  // Each rejected property is combined with a mute change to verify that a
  // rejected call does not perform a partial update.
  const int opener_tab_id = ExtensionTabUtil::GetTabId(GetActiveWebContents());
  const std::vector<std::pair<std::string, const char*>> kRejectedProperties = {
      {R"("url": "https://example.com/")",
       tabs_constants::kNotAllowedForPictureInPictureError},
      {R"("pinned": true)",
       tabs_constants::kNotAllowedForPictureInPictureError},
      {base::StringPrintf(R"("openerTabId": %d)", opener_tab_id),
       tabs_constants::kNotAllowedForPictureInPictureError},
      {R"("autoDiscardable": false)",
       tabs_constants::kNotAllowedForPictureInPictureError},
      {R"("highlighted": false)",
       tabs_constants::kCannotUnhighlightPictureInPictureTabError},
  };
  for (const auto& [properties, expected_error] : kRejectedProperties) {
    SCOPED_TRACE(properties);
    EXPECT_EQ(expected_error,
              run_update_expect_error(base::StringPrintf(
                  R"({%s, "muted": false})", properties.c_str())));
    EXPECT_TRUE(web_contents->IsAudioMuted());
  }

  // Simulate async page unload during Document PiP teardown, where
  // `PictureInPictureWindowManager` has already cleared its child pointer while
  // the tab remains reachable by ID.
  PictureInPictureWindowManager::GetInstance()->ExitPictureInPicture();
  ASSERT_FALSE(
      PictureInPictureWindowManager::IsChildWebContents(web_contents.get()));
  EXPECT_EQ(tabs_constants::kNotAllowedForPictureInPictureError,
            run_update_expect_error(
                R"({"url": "https://example.com/", "muted": false})"));
  EXPECT_TRUE(web_contents->IsAudioMuted());
  run_update(extension.get(), R"({"muted": false})");
  EXPECT_FALSE(web_contents->IsAudioMuted());
}

// Verifies that muting a regular tab through TabsUpdateFunction without an
// extension (e.g. from WebUI) attributes the change to the user.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest, TabsUpdate_MuteWithoutExtension) {
  content::WebContents* web_contents = GetActiveWebContents();
  const int tab_id = ExtensionTabUtil::GetTabId(web_contents);
  ASSERT_NE(tab_id, api::tabs::TAB_ID_NONE);

  auto function = base::MakeRefCounted<TabsUpdateFunction>();
  function->set_extension(nullptr);
  base::DictValue result =
      utils::ToDict(utils::RunFunctionAndReturnSingleResult(
          function.get(),
          base::StringPrintf(R"([%d, {"muted": true}])", tab_id), profile()));
  EXPECT_TRUE(web_contents->IsAudioMuted());
  const base::DictValue* muted_info = result.FindDict("mutedInfo");
  ASSERT_TRUE(muted_info);
  EXPECT_EQ(true, muted_info->FindBool("muted"));
  ASSERT_TRUE(muted_info->FindString("reason"));
  EXPECT_EQ("user", *muted_info->FindString("reason"));
  EXPECT_FALSE(muted_info->contains("extensionId"));
}

// Verifies that TabsGetSelectedFunction resolves the active WebContents of a
// standalone WindowController that has no BrowserWindowInterface.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       TabsGetSelected_StandaloneWindowReturnsActiveTab) {
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(profile()));
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  const SessionID standalone_window_id = SessionID::NewUnique();
  sessions::SessionTabHelper::FromWebContents(web_contents.get())
      ->SetWindowID(standalone_window_id);
  const int tab_id = ExtensionTabUtil::GetTabId(web_contents.get());
  ASSERT_NE(tab_id, api::tabs::TAB_ID_NONE);

  TestStandaloneWindowController standalone_controller(
      /*base_window=*/nullptr, profile(), standalone_window_id,
      web_contents.get());

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("TabsGetSelectedStandaloneTest").Build();
  auto function = base::MakeRefCounted<TabsGetSelectedFunction>();
  function->set_extension(extension.get());
  std::string args = base::StringPrintf("[%d]", standalone_window_id.id());
  base::DictValue result = utils::ToDict(
      utils::RunFunctionAndReturnSingleResult(function.get(), args, profile()));
  EXPECT_EQ(tab_id, result.FindInt("id"));
  EXPECT_EQ(standalone_window_id.id(), result.FindInt("windowId"));
  EXPECT_EQ(0, result.FindInt("index"));
  EXPECT_EQ(true, result.FindBool("active"));
  EXPECT_EQ(true, result.FindBool("highlighted"));
}

// Verifies that tabs API functions keep rejecting operations on a Document
// Picture-in-Picture child WebContents while its window is being torn down,
// when `PictureInPictureWindowManager` has already cleared its child pointer
// but the tab remains reachable by ID.
IN_PROC_BROWSER_TEST_F(ExtensionTabsTest,
                       PictureInPictureTabRejectedDuringTeardown) {
  content::WebContents::CreateParams create_params(profile());
  create_params.picture_in_picture_options =
      blink::mojom::PictureInPictureWindowOptions();
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(create_params);
  sessions::SessionTabHelper::CreateForWebContents(web_contents.get(),
                                                   base::NullCallback());
  const SessionID standalone_window_id = SessionID::NewUnique();
  sessions::SessionTabHelper::FromWebContents(web_contents.get())
      ->SetWindowID(standalone_window_id);
  const int tab_id = ExtensionTabUtil::GetTabId(web_contents.get());
  ASSERT_NE(tab_id, api::tabs::TAB_ID_NONE);
  ASSERT_FALSE(
      PictureInPictureWindowManager::IsChildWebContents(web_contents.get()));

  TestStandaloneWindowController standalone_controller(
      /*base_window=*/nullptr, profile(), standalone_window_id,
      web_contents.get());

  scoped_refptr<const Extension> extension =
      ExtensionBuilder("PiPTeardownTest").Build();
  const int normal_window_id =
      ExtensionTabUtil::GetWindowId(browser_window_interface());
  auto run_expect_error = [&](scoped_refptr<ExtensionFunction> function,
                              const std::string& args) {
    function->set_extension(extension.get());
    return utils::RunFunctionAndReturnError(function.get(), args, profile());
  };

  EXPECT_EQ(tabs_constants::kNotAllowedForPictureInPictureError,
            run_expect_error(base::MakeRefCounted<TabsReloadFunction>(),
                             base::StringPrintf("[%d]", tab_id)));
  EXPECT_EQ(tabs_constants::kNotAllowedForPictureInPictureError,
            run_expect_error(base::MakeRefCounted<TabsDiscardFunction>(),
                             base::StringPrintf("[%d]", tab_id)));
  EXPECT_EQ(tabs_constants::kNotAllowedForPictureInPictureError,
            run_expect_error(
                base::MakeRefCounted<TabsMoveFunction>(),
                base::StringPrintf(R"([%d, {"windowId": %d, "index": 0}])",
                                   tab_id, normal_window_id)));
  EXPECT_EQ(tabs_constants::kNotAllowedForPictureInPictureError,
            run_expect_error(
                base::MakeRefCounted<TabsGroupFunction>(),
                base::StringPrintf(
                    R"([{"tabIds": %d, "createProperties": {"windowId": %d}}])",
                    tab_id, normal_window_id)));
  EXPECT_EQ(tabs_constants::kNotAllowedForPictureInPictureError,
            run_expect_error(
                base::MakeRefCounted<TabsUpdateFunction>(),
                base::StringPrintf(R"([%d, {"url": "https://example.com/"}])",
                                   tab_id)));
}

// Verifies that WindowsEventRouter::OnWindowFocusChanged() only clears the
// focused window when the unfocused WindowController is the currently focused
// window in the router's profile, preventing out-of-order or cross-profile
// focus-loss notifications from clobbering another active window.
IN_PROC_BROWSER_TEST_F(
    ExtensionTabsTest,
    WindowsEventRouter_FocusLossDoesNotClobberOtherActiveWindow) {
  ASSERT_NE(nullptr, TabsWindowsAPI::Get(profile())->windows_event_router());

  // windows.onFocusChanged is only broadcast while a listener is registered.
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("WindowsFocusStandaloneTest").Build();
  EventRouter* event_router = EventRouter::Get(profile());
  content::RenderProcessHost* process =
      GetActiveWebContents()->GetPrimaryMainFrame()->GetProcess();
  event_router->AddEventListenerForURL(api::windows::OnFocusChanged::kEventName,
                                       process, extension->url());

  TestEventRouterObserver event_observer(event_router);

  // Focus events only use the controllers' window IDs and profiles.
  const SessionID window_id_1 = SessionID::NewUnique();
  const SessionID window_id_2 = SessionID::NewUnique();
  TestStandaloneWindowController controller_1(
      /*base_window=*/nullptr, profile(), window_id_1,
      /*web_contents=*/nullptr);
  TestStandaloneWindowController controller_2(
      /*base_window=*/nullptr, profile(), window_id_2,
      /*web_contents=*/nullptr);

  // On Android, destroying `other_profile` shuts down its push messaging
  // service, which would create a second GCMDriverAndroid. That is a process
  // singleton already owned by the browser's profile, so use a fake GCM
  // service for this profile.
  std::unique_ptr<TestingProfile> other_profile =
      TestingProfile::Builder()
          .AddTestingFactory(gcm::GCMProfileServiceFactory::GetInstance(),
                             base::BindOnce(&gcm::FakeGCMProfileService::Build))
          .Build();
  const SessionID other_window_id = SessionID::NewUnique();
  TestStandaloneWindowController other_controller(
      /*base_window=*/nullptr, other_profile.get(), other_window_id,
      /*web_contents=*/nullptr);

  // Returns the window ID the last windows.onFocusChanged event would deliver
  // to `extension`. The arguments are computed per listener by the event's
  // `will_dispatch_callback`.
  auto last_focused_window_id = [&]() -> std::optional<int> {
    auto it =
        event_observer.events().find(api::windows::OnFocusChanged::kEventName);
    if (it == event_observer.events().end()) {
      return std::nullopt;
    }
    std::optional<base::ListValue> args_out;
    mojom::EventFilteringInfoPtr event_filtering_info_out;
    if (!it->second->will_dispatch_callback.Run(
            profile(), mojom::ContextType::kPrivilegedExtension,
            extension.get(), /*listener_filter=*/nullptr, args_out,
            event_filtering_info_out,
            /*dispatch_separate_event_out=*/nullptr) ||
        !args_out || args_out->empty()) {
      return std::nullopt;
    }
    return (*args_out)[0].GetIfInt();
  };
  auto has_focus_event = [&]() {
    return event_observer.events().contains(
        api::windows::OnFocusChanged::kEventName);
  };

  // Focus `controller_1`.
  event_observer.ClearEvents();
  controller_1.NotifyWindowFocusChanged(/*has_focus=*/true);
  EXPECT_EQ(window_id_1.id(), last_focused_window_id());

  // Simulate out-of-order focus delivery: `controller_2` activates before
  // `controller_1` reports focus loss. `controller_1` losing focus must not
  // overwrite `focused_window_id_` to WINDOW_ID_NONE.
  event_observer.ClearEvents();
  controller_2.NotifyWindowFocusChanged(/*has_focus=*/true);
  EXPECT_EQ(window_id_2.id(), last_focused_window_id());

  event_observer.ClearEvents();
  controller_1.NotifyWindowFocusChanged(/*has_focus=*/false);
  EXPECT_FALSE(has_focus_event());

  // Cross-profile focus loss must also not clobber `controller_2`.
  event_observer.ClearEvents();
  other_controller.NotifyWindowFocusChanged(/*has_focus=*/false);
  EXPECT_FALSE(has_focus_event());

  // Focusing the currently focused `controller_2` again is deduplicated, which
  // also confirms `focused_window_id_` remained `window_id_2`.
  event_observer.ClearEvents();
  controller_2.NotifyWindowFocusChanged(/*has_focus=*/true);
  EXPECT_FALSE(has_focus_event());

  // When the currently focused `controller_2` itself loses focus, the router
  // dispatches WINDOW_ID_NONE.
  event_observer.ClearEvents();
  controller_2.NotifyWindowFocusChanged(/*has_focus=*/false);
  EXPECT_EQ(extension_misc::kUnknownWindowId, last_focused_window_id());

  // Cross-profile focus gain transitions a focused window in `profile()` to
  // WINDOW_ID_NONE.
  controller_1.NotifyWindowFocusChanged(/*has_focus=*/true);
  event_observer.ClearEvents();
  other_controller.NotifyWindowFocusChanged(/*has_focus=*/true);
  EXPECT_EQ(extension_misc::kUnknownWindowId, last_focused_window_id());

  event_router->RemoveEventListenerForURL(
      api::windows::OnFocusChanged::kEventName, process, extension->url());
}

}  // namespace extensions
