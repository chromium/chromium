// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_test_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "components/contextual_tasks/public/features.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "content/public/test/browser_test.h"
#include "extensions/buildflags/buildflags.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/test/base/chrome_test_utils.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test_utils.h"
#include "third_party/blink/public/common/web_preferences/web_preferences.h"
#include "third_party/blink/public/mojom/css/preferred_color_scheme.mojom.h"
#endif

#if !BUILDFLAG(IS_ANDROID) && BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/i18n/rtl.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/synchronization/lock.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/branding_buildflags.h"
#include "chrome/browser/extensions/component_loader.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/test/url_loader_interceptor.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension_features.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/ui_base_switches.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/native_theme/mock_os_settings_provider.h"
#include "ui/native_theme/native_theme.h"
#include "url/gurl.h"
#endif

class ContextualTasksBrowserTest : public WebUIMochaBrowserTest {
 protected:
  ContextualTasksBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        {contextual_tasks::kContextualTasks,
         contextual_tasks::kContextualTasksForceEntryPointEligibility},
        {contextual_tasks::kContextualTasksRearchitecture,
         contextual_tasks::kContextualTasksSidePanelRearchitecture});
    set_test_loader_host(chrome::kChromeUIContextualTasksHost);
  }

  void SetUp() override {
    SKIP_IF_CONTEXTUAL_TASKS_UNSUPPORTED();
    WebUIMochaBrowserTest::SetUp();
  }

  void SetUpInProcessBrowserTestFixture() override {
    WebUIMochaBrowserTest::SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                &ContextualTasksBrowserTest::OnWillCreateBrowserContextServices,
                base::Unretained(this)));
  }

  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
        context,
        base::BindRepeating(
            &ContextualTasksBrowserTest::BuildMockAimEligibilityService));
  }

  static std::unique_ptr<KeyedService> BuildMockAimEligibilityService(
      content::BrowserContext* context) {
    Profile* profile = Profile::FromBrowserContext(context);
    auto aim_eligibility_service =
        std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
            *profile->GetPrefs(), /*template_url_service=*/nullptr,
            /*url_loader_factory=*/nullptr, /*identity_manager=*/nullptr);

    ON_CALL(*aim_eligibility_service, IsAimEligible())
        .WillByDefault(testing::Return(true));
    ON_CALL(*aim_eligibility_service, IsCobrowseEligible())
        .WillByDefault(testing::Return(true));
    return aim_eligibility_service;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  base::CallbackListSubscription create_services_subscription_;
};

// app_test.js is split into small suites, each run as a separate test so that
// every group has its own per-test time budget.
// TODO(crbug.com/487147580): On debug builds each Mocha case takes several
// seconds, so even these suites exceed the timeout there.
#if defined(NDEBUG)
#define MAYBE_App App
#define MAYBE_App_History App_History
#define MAYBE_App_PageState App_PageState
#define MAYBE_App_Toolbar App_Toolbar
#define MAYBE_App_ComposeboxBounds App_ComposeboxBounds
#define MAYBE_App_ComposeboxHidden App_ComposeboxHidden
#define MAYBE_App_Navigation App_Navigation
#define MAYBE_App_LoadAbort App_LoadAbort
#define MAYBE_App_ComposeboxHeader App_ComposeboxHeader
#define MAYBE_App_ZeroState App_ZeroState
#define MAYBE_App_Tooltip App_Tooltip
#else
#define MAYBE_App DISABLED_App
#define MAYBE_App_History DISABLED_App_History
#define MAYBE_App_PageState DISABLED_App_PageState
#define MAYBE_App_Toolbar DISABLED_App_Toolbar
#define MAYBE_App_ComposeboxBounds DISABLED_App_ComposeboxBounds
#define MAYBE_App_ComposeboxHidden DISABLED_App_ComposeboxHidden
#define MAYBE_App_Navigation DISABLED_App_Navigation
#define MAYBE_App_LoadAbort DISABLED_App_LoadAbort
#define MAYBE_App_ComposeboxHeader DISABLED_App_ComposeboxHeader
#define MAYBE_App_ZeroState DISABLED_App_ZeroState
#define MAYBE_App_Tooltip DISABLED_App_Tooltip
#endif
IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, MAYBE_App) {
  RunTest("contextual_tasks/app_test.js",
          "runMochaSuite('ContextualTasksAppTest')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, MAYBE_App_History) {
  RunTest("contextual_tasks/app_test.js",
          "runMochaSuite('ContextualTasksAppHistoryTest')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       App_CsParamUpdatesDarkModeOnlyOnCommit) {
  RunTest("contextual_tasks/app_test.js",
          "runMochaTest('ContextualTasksAppPageStateTest', "
          "'cs param updates dark mode only on commit')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       App_TracksFinishedTopLevelNavigation) {
  RunTest("contextual_tasks/app_test.js",
          "runMochaTest('ContextualTasksAppNavigationTest', "
          "'tracks finished top level navigation')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       App_TracksFinishedTopLevelNavigationRace) {
  RunTest(
      "contextual_tasks/app_test.js",
      "runMochaTest('ContextualTasksAppNavigationTest', "
      "'tracks finished top level navigation when content load wins race')");
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       App_SidePanelZeroStateVisibleBeforeDomContentLoads) {
  RunTest("contextual_tasks/app_test.js",
          "runMochaTest('ContextualTasksAppZeroStateTest', "
          "'side panel zero state is visible before DOM content loads')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       App_ComposeboxHiddenUntilZeroStateKnown) {
  RunTest("contextual_tasks/app_test.js",
          "runMochaTest('ContextualTasksAppZeroStateTest', "
          "'composebox stays hidden until zero state is known')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       App_ComposeboxShownOnLoadWhenZeroStateKnown) {
  RunTest("contextual_tasks/app_test.js",
          "runMochaTest('ContextualTasksAppZeroStateTest', "
          "'composebox is shown on load when zero state is known')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       App_NewThreadClickWhenThreadFrameSrcIsEmpty) {
  RunTest("contextual_tasks/app_test.js",
          "runMochaTest('ContextualTasksAppToolbarTest', "
          "'new thread click when threadFrame src is empty does not throw')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       App_NewThreadClickWhenBrowserMovesTabToNewThread) {
  RunTest("contextual_tasks/app_test.js",
          "runMochaTest('ContextualTasksAppToolbarTest', "
          "'new thread click keeps thread when browser moves tab to new "
          "thread')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       App_DarkModeUpdatesToolbarButtonIconColor) {
  RunTest("contextual_tasks/app_test.js",
          "runMochaTest('ContextualTasksAppToolbarTest', "
          "'dark mode updates toolbar button icon color token')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, MAYBE_App_PageState) {
  RunTest("contextual_tasks/app_test.js",
          "runMochaSuite('ContextualTasksAppPageStateTest')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, MAYBE_App_Toolbar) {
  RunTest("contextual_tasks/app_test.js",
          "runMochaSuite('ContextualTasksAppToolbarTest')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, MAYBE_App_ComposeboxBounds) {
  RunTest("contextual_tasks/app_test.js",
          "runMochaSuite('ContextualTasksAppComposeboxBoundsTest')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, MAYBE_App_ComposeboxHidden) {
  RunTest("contextual_tasks/app_test.js",
          "runMochaSuite('ContextualTasksAppComposeboxHiddenTest')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, MAYBE_App_Navigation) {
  RunTest("contextual_tasks/app_test.js",
          "runMochaSuite('ContextualTasksAppNavigationTest')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, MAYBE_App_LoadAbort) {
  RunTest("contextual_tasks/app_test.js",
          "runMochaSuite('ContextualTasksAppLoadAbortTest')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, MAYBE_App_ComposeboxHeader) {
  RunTest("contextual_tasks/app_test.js",
          "runMochaSuite('ContextualTasksAppComposeboxHeaderTest')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, MAYBE_App_ZeroState) {
  RunTest("contextual_tasks/app_test.js",
          "runMochaSuite('ContextualTasksAppZeroStateTest')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, MAYBE_App_Tooltip) {
  RunTest("contextual_tasks/app_test.js",
          "runMochaSuite('ContextualTasksAppTooltipTest')");
}

// Run each BasicMode nested suite as a separate test so each group has its own
// per-test time budget.
IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       App_Composebox_BasicMode_ZOrderAndHistory) {
  RunTest("contextual_tasks/app_composebox_basic_mode_test.js",
          "runMochaSuite('ContextualTasksAppComposeboxBasicModeTest "
          "ZOrderAndHistory')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       App_Composebox_BasicMode_NavigationFromAiPage) {
  RunTest("contextual_tasks/app_composebox_basic_mode_test.js",
          "runMochaSuite('ContextualTasksAppComposeboxBasicModeTest "
          "NavigationFromAiPage')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       App_Composebox_BasicMode_PendingBasicMode) {
  RunTest("contextual_tasks/app_composebox_basic_mode_test.js",
          "runMochaSuite('ContextualTasksAppComposeboxBasicModeTest "
          "PendingBasicMode')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       App_Composebox_BasicMode_NlmAndOnboardingTooltip) {
  RunTest("contextual_tasks/app_composebox_basic_mode_test.js",
          "runMochaSuite('ContextualTasksAppComposeboxBasicModeTest "
          "NlmAndOnboardingTooltip')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_LayoutTooltipsAndNavigation) {
  RunTest("contextual_tasks/composebox_test.js",
          "runMochaSuite('ContextualTasksComposeboxTest "
          "LayoutTooltipsAndNavigation')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_AutocompleteFocusAndOffline) {
  RunTest("contextual_tasks/composebox_test.js",
          "runMochaSuite('ContextualTasksComposeboxTest "
          "AutocompleteFocusAndOffline')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_CanvasAndAutoSuggestedTabs) {
  RunTest("contextual_tasks/composebox_test.js",
          "runMochaSuite('ContextualTasksComposeboxTest "
          "CanvasAndAutoSuggestedTabs')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_AutoSuggestedTabContextUploadMode) {
  RunTest("contextual_tasks/composebox_test.js",
          "runMochaSuite('ContextualTasksComposeboxTest "
          "AutoSuggestedTabContextUploadMode')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, Composebox_Smoke) {
  RunTest("contextual_tasks/composebox_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkSmokeTest')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, Composebox_BasicInput) {
  RunTest("contextual_tasks/composebox_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkBasicInputTest')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, Composebox_Dropdown) {
  RunTest("contextual_tasks/composebox_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkDropdownTest')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, Composebox_ContextMenu) {
  RunTest("contextual_tasks/composebox_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkContextMenuTest')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, Composebox_Files) {
  RunTest("contextual_tasks/composebox_files_test.js",
          "runMochaSuite('ContextualTasksComposeboxFilesTest')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_Files_LensBehavior) {
  RunTest("contextual_tasks/composebox_files_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkFilesTest "
          "LensBehavior')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_Files_FileInputsAndUploads) {
  RunTest("contextual_tasks/composebox_files_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkFilesTest "
          "FileInputsAndUploads')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_Files_PlaceholderHints) {
  RunTest("contextual_tasks/composebox_files_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkFilesTest "
          "PlaceholderHints')");
}

// Run each AutoTab nested suite as a separate test so each group has its own
// per-test time budget.
IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_AutoTab_ChipCreationAndMismatch) {
  RunTest("contextual_tasks/composebox_files_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkAutoTabTest "
          "ChipCreationAndMismatch')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_AutoTab_DeletionSemantics) {
  RunTest("contextual_tasks/composebox_files_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkAutoTabTest "
          "DeletionSemantics')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_AutoTab_AskGDeletionSemantics) {
  RunTest("contextual_tasks/composebox_files_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkAutoTabTest "
          "AskGDeletionSemantics')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_AutoTab_SourcesAndUploadTiming) {
  RunTest("contextual_tasks/composebox_files_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkAutoTabTest "
          "SourcesAndUploadTiming')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_AutoTab_UserActionsAndLifecycle) {
  RunTest("contextual_tasks/composebox_files_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkAutoTabTest "
          "UserActionsAndLifecycle')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_AutoTab_SmartTabSharing) {
  RunTest("contextual_tasks/composebox_files_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkAutoTabTest "
          "SmartTabSharing')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, Composebox_Resize) {
  RunTest("contextual_tasks/composebox_test.js",
          "runMochaSuite('ContextualTasksComposeboxResizeTest')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, Composebox_Glow) {
  RunTest("contextual_tasks/composebox_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkGlowTest')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, Composebox_ErrorScrim) {
  RunTest("contextual_tasks/composebox_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkErrorScrimTest')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, InternalsApp) {
  RunTest("contextual_tasks/internals_app_test.js", "mocha.run();");
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
class ContextualTasksExtensionBrowserTestBase
    : public ContextualTasksBrowserTest {
 protected:
  ContextualTasksExtensionBrowserTestBase() {
    EnablePixelOutput();
    extensions::ComponentLoader::EnableBackgroundExtensionsForTesting();
    extension_feature_list_.InitWithFeatures(
        {contextual_tasks::kContextualTasksRearchitecture,
         contextual_tasks::kContextualTasksSidePanelRearchitecture,
         extensions_features::kApiContextualTasksPrivate,
         features::kWebUIRoundedIcons},
        {});
  }

  void VerifyEmbeddedExtensionIframesStayTransparentForHostPage(
      const std::string& host_page_url,
      bool expected_browser_dark_mode,
      bool search_dark_mode) {
    // Google Search omits `<meta name="color-scheme">` in light mode (`cs=0`),
    // and emits `<meta content="dark light" name="color-scheme">` in dark mode
    // (`cs=1`). Use non-white / non-#121212 host container colors so composited
    // pixel readback catches both white (#FFFFFF) and dark (#121212)
    // color-adjust canvas backgrounds.
    const SkColor expected_surface_color = search_dark_mode
                                               ? SkColorSetRGB(44, 46, 54)
                                               : SkColorSetRGB(240, 244, 249);
    const std::string surface_css_color =
        search_dark_mode ? "rgb(44, 46, 54)" : "rgb(240, 244, 249)";
    const std::string meta_tag =
        search_dark_mode ? "<meta content='dark light' name='color-scheme'>"
                         : "";
    const std::string cs_param = search_dark_mode ? "1" : "0";
    // Use distinct sentinel colors per `search_dark_mode` pass so sequential
    // same-tab navigations never match a stale held compositor frame.
    const SkColor ready_sentinel_color = search_dark_mode
                                             ? SkColorSetRGB(0, 176, 255)
                                             : SkColorSetRGB(0, 200, 83);
    const char* ready_sentinel_css =
        search_dark_mode ? "rgb(0, 176, 255)" : "rgb(0, 200, 83)";

    std::string host_page_html = base::ReplaceStringPlaceholders(
        "<!DOCTYPE html>"
        "<html><head>$1<style>"
        "html, body { margin: 0; padding: 0; background: $2; }"
        ".surface {"
        "  position: fixed; top: 40px; width: 80px; height: 80px;"
        "  background: $2;"
        "}"
        "iframe { border: 0; display: block; pointer-events: none; }"
        "</style></head><body>"
        "<div class='surface' style='left: 40px;'>"
        "  <iframe width='80' height='80' "
        "src='chrome-extension://$3/tab_picker.html?cs=$4'></iframe>"
        "</div>"
        "<div class='surface' style='left: 130px;'>"
        "  <iframe width='80' height='80' "
        "src='chrome-extension://$3/context_library.html?cs=$4'></iframe>"
        "</div>"
        "<div class='surface' style='left: 220px;'>"
        "  <iframe width='80' height='80' "
        "src='chrome-extension://$3/lens_button.html?cs=$4'></iframe>"
        "</div>"
        "<div class='surface' style='left: 310px;'>"
        "  <iframe width='80' height='80' "
        "src='chrome-extension://$3/lens_chip.html?cs=$4'></iframe>"
        "</div>"
        "</body></html>",
        {meta_tag, surface_css_color,
         extension_misc::kContextualTasksExtensionId, cs_param},
        nullptr);

    content::URLLoaderInterceptor interceptor(base::BindRepeating(
        [](const std::string& expected_url, const std::string& html,
           content::URLLoaderInterceptor::RequestParams* params) {
          if (params->url_request.url.spec() != expected_url) {
            return false;
          }
          content::URLLoaderInterceptor::WriteResponse(
              "HTTP/1.1 200 OK\nContent-Type: text/html; charset=utf-8\n\n",
              html, params->client.get());
          return true;
        },
        host_page_url, std::move(host_page_html)));

    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL(host_page_url)));
    content::WebContents* web_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    content::RenderFrameHost* main_rfh = web_contents->GetPrimaryMainFrame();

    struct FrameExpectation {
      size_t child_index;
      const char* tag_name;
      int left_dip;
    };
    constexpr FrameExpectation kExpectations[] = {
        {0, "tab-picker-app", 40},
        {1, "context-library", 130},
        {2, "lens-button-app", 220},
        {3, "lens-chip-app", 310},
    };

    for (const auto& expectation : kExpectations) {
      content::RenderFrameHost* child_rfh =
          content::ChildFrameAt(main_rfh, expectation.child_index);
      ASSERT_NE(child_rfh, nullptr);
      ASSERT_TRUE(content::WaitForRenderFrameReady(child_rfh));

      EXPECT_EQ(
          expected_browser_dark_mode,
          content::EvalJs(
              child_rfh,
              "window.matchMedia('(prefers-color-scheme: dark)').matches"));
      EXPECT_EQ(
          search_dark_mode,
          content::EvalJs(
              child_rfh, "document.documentElement.hasAttribute('dark-mode')"));
      EXPECT_EQ(search_dark_mode ? "light dark" : "light",
                content::EvalJs(
                    child_rfh,
                    "getComputedStyle(document.documentElement).colorScheme"));
      EXPECT_EQ(base::i18n::IsRTL() ? "rtl" : "ltr",
                content::EvalJs(
                    child_rfh, "document.documentElement.getAttribute('dir')"));
      std::string lang =
          content::EvalJs(child_rfh,
                          "document.documentElement.getAttribute('lang')")
              .ExtractString();
      EXPECT_FALSE(lang.empty()) << expectation.tag_name;
      EXPECT_FALSE(lang.starts_with("$i18n")) << expectation.tag_name;

      // Verify the custom element's resolved scheme, suppress hover/focus
      // backgrounds, and paint a per-pass bottom sentinel strip so readback
      // waits until Viz aggregates every new cross-process extension surface.
      const std::string prepare_frame_js = content::JsReplace(
          R"js(
            (async () => {
              await customElements.whenDefined($1);
              const el = document.querySelector($1);
              if ('updateComplete' in el) {
                await el.updateComplete;
              }
              document.activeElement?.blur?.();
              el.shadowRoot?.activeElement?.blur?.();
              el.style.pointerEvents = 'none';
              el.style.setProperty('--cr-focus-outline-color', 'transparent');
              el.style.setProperty(
                  '--tab-picker-hover-background-color', 'transparent');
              const marker = document.createElement('div');
              marker.style.cssText =
                  'position:fixed;left:0;bottom:0;width:100%;height:20px;' +
                  'pointer-events:none;background:' + $2 + ';';
              document.body.appendChild(marker);
              return {
                hasDarkAttr: el.hasAttribute('dark-mode'),
                colorScheme: getComputedStyle(el).colorScheme,
              };
            })()
          )js",
          expectation.tag_name, ready_sentinel_css);
      content::EvalJsResult eval_result =
          content::EvalJs(child_rfh, prepare_frame_js);
      const base::DictValue& result = eval_result.ExtractDict();
      EXPECT_EQ(search_dark_mode, result.FindBool("hasDarkAttr"))
          << expectation.tag_name;
      EXPECT_EQ(search_dark_mode ? "dark" : "light",
                *result.FindString("colorScheme"))
          << expectation.tag_name;
    }

    content::RenderWidgetHostView* view = main_rfh->GetView();
    ASSERT_NE(view, nullptr);
    const float scale = view->GetDeviceScaleFactor();
    const int host_sample_x = base::ClampRound(10 * scale);
    const int host_sample_y = base::ClampRound(10 * scale);
    const int transparent_y = base::ClampRound((40 + 4) * scale);
    const int sentinel_y = base::ClampRound((40 + 70) * scale);

    SkBitmap snapshot;
    ASSERT_TRUE(base::test::RunUntil([&]() {
      base::test::TestFuture<const content::CopyFromSurfaceResult&> copy_future;
      view->CopyFromSurface(gfx::Rect(), gfx::Size(), base::TimeDelta(),
                            copy_future.GetCallback());
      const auto& copy_result = copy_future.Get();
      if (!copy_result.has_value()) {
        return false;
      }
      snapshot = copy_result->bitmap;
      if (snapshot.drawsNothing() || host_sample_x >= snapshot.width() ||
          sentinel_y >= snapshot.height() ||
          snapshot.getColor(host_sample_x, host_sample_y) !=
              expected_surface_color) {
        return false;
      }
      for (const auto& expectation : kExpectations) {
        const int sentinel_x =
            base::ClampRound((expectation.left_dip + 40) * scale);
        if (sentinel_x >= snapshot.width() ||
            snapshot.getColor(sentinel_x, sentinel_y) != ready_sentinel_color) {
          return false;
        }
      }
      return true;
    }));

    for (const auto& expectation : kExpectations) {
      const int sample_x = base::ClampRound((expectation.left_dip + 4) * scale);
      EXPECT_EQ(expected_surface_color,
                snapshot.getColor(sample_x, transparent_y))
          << "Opaque canvas painted behind " << expectation.tag_name
          << " (expected_browser_dark_mode=" << expected_browser_dark_mode
          << ", search_dark_mode=" << search_dark_mode << ")";
    }
  }

  ui::MockOsSettingsProvider os_settings_provider_;

 private:
  base::test::ScopedFeatureList extension_feature_list_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksExtensionBrowserTestBase, LensButton) {
  RunTest("contextual_tasks/lens_button_test.js", "mocha.run();");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksExtensionBrowserTestBase, LensChip) {
  RunTest("contextual_tasks/lens_chip_test.js", "mocha.run();");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksExtensionBrowserTestBase, TabPicker) {
  RunTest("contextual_tasks/tab_picker_test.js", "mocha.run();");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksExtensionBrowserTestBase,
                       ContextLibrary) {
  RunTest("contextual_tasks/context_library_test.js", "mocha.run();");
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksExtensionBrowserTestBase,
    EmbeddedExtensionIframesStayTransparentAcrossColorSchemes) {
  VerifyEmbeddedExtensionIframesStayTransparentForHostPage(
      "https://www.google.com/search?udm=50&cs=0",
      /*expected_browser_dark_mode=*/false, /*search_dark_mode=*/false);
  VerifyEmbeddedExtensionIframesStayTransparentForHostPage(
      "https://www.google.com/search?udm=50&cs=1",
      /*expected_browser_dark_mode=*/false, /*search_dark_mode=*/true);
}

IN_PROC_BROWSER_TEST_F(ContextualTasksExtensionBrowserTestBase,
                       TabPickerFontSyncAndContextLibraryTypography) {
  const std::string host_page_url = "https://www.google.com/search?udm=50&cs=0";
  const std::string host_page_html = base::ReplaceStringPlaceholders(
      "<!DOCTYPE html><html><body>"
      "<iframe "
      "src='chrome-extension://$1/tab_picker.html?cs=0&font=google_sans'></"
      "iframe>"
      "<iframe "
      "src='chrome-extension://$1/"
      "tab_picker.html?cs=0&font=google_sans_flex'></iframe>"
      "<iframe "
      "src='chrome-extension://$1/tab_picker.html?cs=0&font=arial'></iframe>"
      "<iframe "
      "src='chrome-extension://$1/tab_picker.html?cs=0&font=roboto'></iframe>"
      "<iframe src='chrome-extension://$1/tab_picker.html?cs=0'></iframe>"
      "<iframe "
      "src='chrome-extension://$1/tab_picker.html?cs=0&font=evil'></iframe>"
      "<iframe src='chrome-extension://$1/context_library.html?cs=0'></iframe>"
      "</body></html>",
      {extension_misc::kContextualTasksExtensionId}, nullptr);

  base::Lock intercepted_urls_lock;
  std::vector<std::string> intercepted_font_urls;
  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        const GURL& url = params->url_request.url;
        if (url.spec() == host_page_url) {
          content::URLLoaderInterceptor::WriteResponse(
              "HTTP/1.1 200 OK\nContent-Type: text/html; charset=utf-8\n\n",
              host_page_html, params->client.get());
          return true;
        }
        if (url.SchemeIs(url::kHttpsScheme) &&
            url.host() == "fonts.googleapis.com") {
          {
            base::AutoLock auto_lock(intercepted_urls_lock);
            intercepted_font_urls.push_back(url.spec());
          }
          content::URLLoaderInterceptor::WriteResponse(
              "HTTP/1.1 200 OK\nContent-Type: text/css; charset=utf-8\n\n",
              "/* empty */", params->client.get());
          return true;
        }
        if (url.SchemeIs(url::kHttpsScheme) &&
            url.host() == "fonts.gstatic.com") {
          content::URLLoaderInterceptor::WriteResponse(
              "HTTP/1.1 200 OK\nContent-Type: text/css; charset=utf-8\n\n", "",
              params->client.get());
          return true;
        }
        return false;
      }));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL(host_page_url)));
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::RenderFrameHost* main_rfh = web_contents->GetPrimaryMainFrame();

  struct TabPickerFontCase {
    size_t child_index;
    const char* expected_font;
    bool expects_webfont_links;
    const char* expected_stylesheet_href;
  };
  constexpr TabPickerFontCase kCases[] = {
      {0, "google_sans", true,
       "https://fonts.googleapis.com/"
       "css2?family=Google+Sans:opsz,wght@17..18,400;17..18,500&display=swap"},
      {1, "google_sans_flex", true,
       "https://fonts.googleapis.com/"
       "css2?family=Google+Sans+Flex:opsz,wght@6..144,400;6..144,500&display="
       "swap"},
      {2, "arial", false, ""},
      {3, "roboto", false, ""},
      {4, "", false, ""},
      {5, "", false, ""},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.child_index);
    content::RenderFrameHost* child_rfh =
        content::ChildFrameAt(main_rfh, test_case.child_index);
    ASSERT_NE(child_rfh, nullptr);
    ASSERT_TRUE(content::WaitForRenderFrameReady(child_rfh));

    content::EvalJsResult eval_result = content::EvalJs(child_rfh, R"js(
      (async () => {
        await customElements.whenDefined('tab-picker-app');
        const el = document.querySelector('tab-picker-app');
        await el.updateComplete;
        const fontLinks = Array.from(document.head.querySelectorAll(
            'link[href*="fonts.googleapis.com"], ' +
            'link[href*="fonts.gstatic.com"], ' +
            'link[data-tab-picker-font]'));
        const stylesheet = document.head.querySelector(
            'link[rel="stylesheet"][data-tab-picker-font]');
        const preconnectApi = document.head.querySelector(
            'link[rel="preconnect"][href="https://fonts.googleapis.com"]');
        const preconnectStatic = document.head.querySelector(
            'link[rel="preconnect"][href="https://fonts.gstatic.com"]' +
            '[crossorigin]');
        return {
          linkCount: fontLinks.length,
          hasPreconnectApi: Boolean(preconnectApi),
          hasPreconnectStatic: Boolean(preconnectStatic),
          stylesheetAttr:
              stylesheet?.getAttribute('data-tab-picker-font') ?? '',
          stylesheetHref: stylesheet?.getAttribute('href') ?? '',
          stylesheetLoaded: Boolean(stylesheet?.sheet),
          fontAttr: el.getAttribute('font') ?? '',
          fontProp: el.font,
        };
      })()
    )js");
    const base::DictValue& result = eval_result.ExtractDict();

    if (test_case.expects_webfont_links) {
      EXPECT_EQ(3, result.FindInt("linkCount"));
      EXPECT_EQ(true, result.FindBool("hasPreconnectApi"));
      EXPECT_EQ(true, result.FindBool("hasPreconnectStatic"));
      EXPECT_EQ(test_case.expected_font, *result.FindString("stylesheetAttr"));
      EXPECT_EQ(test_case.expected_stylesheet_href,
                *result.FindString("stylesheetHref"));
      EXPECT_EQ(true, result.FindBool("stylesheetLoaded"));
    } else {
      EXPECT_EQ(0, result.FindInt("linkCount"));
      EXPECT_EQ(false, result.FindBool("hasPreconnectApi"));
      EXPECT_EQ(false, result.FindBool("hasPreconnectStatic"));
    }

    EXPECT_EQ(test_case.expected_font, *result.FindString("fontAttr"));
    EXPECT_EQ(test_case.expected_font, *result.FindString("fontProp"));
  }

  {
    base::AutoLock auto_lock(intercepted_urls_lock);
    EXPECT_THAT(
        intercepted_font_urls,
        testing::UnorderedElementsAre(
            "https://fonts.googleapis.com/"
            "css2?family=Google+Sans:opsz,wght@17..18,400;17..18,500&display="
            "swap",
            "https://fonts.googleapis.com/"
            "css2?family=Google+Sans+Flex:opsz,wght@6..144,400;6..144,500&"
            "display=swap"));
  }

  content::RenderFrameHost* context_library_rfh =
      content::ChildFrameAt(main_rfh, 6);
  ASSERT_NE(context_library_rfh, nullptr);
  ASSERT_TRUE(content::WaitForRenderFrameReady(context_library_rfh));

  content::EvalJsResult library_eval =
      content::EvalJs(context_library_rfh, R"js(
        (async () => {
          await customElements.whenDefined('context-library');
          const el = document.querySelector('context-library');
          await el.updateComplete;
          return {
            bodyFontFamily: getComputedStyle(document.body).fontFamily,
            elementFontFamily: getComputedStyle(el).fontFamily,
          };
        })()
      )js");
  const base::DictValue& library_result = library_eval.ExtractDict();
  const std::string body_font = *library_result.FindString("bodyFontFamily");
  const std::string element_font =
      *library_result.FindString("elementFontFamily");
  EXPECT_FALSE(body_font.empty());
  EXPECT_EQ(element_font, body_font);
  const std::string lower_body_font = base::ToLowerASCII(body_font);
  EXPECT_NE(lower_body_font, "serif");
  EXPECT_EQ(lower_body_font.find("times"), std::string::npos);
}

IN_PROC_BROWSER_TEST_F(ContextualTasksExtensionBrowserTestBase,
                       AllExtensionIconsAndStylesheetsLoad) {
  const std::string host_page_url = "https://www.google.com/search?udm=50&cs=0";
  const std::string host_page_html = base::ReplaceStringPlaceholders(
      "<!DOCTYPE html><html><body>"
      "<iframe src='chrome-extension://$1/tab_picker.html?cs=0'></iframe>"
      "<iframe src='chrome-extension://$1/context_library.html?cs=0'></iframe>"
      "<iframe src='chrome-extension://$1/lens_button.html?cs=0'></iframe>"
      "<iframe src='chrome-extension://$1/lens_chip.html?cs=0'></iframe>"
      "</body></html>",
      {extension_misc::kContextualTasksExtensionId}, nullptr);

  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url.spec() != host_page_url) {
          return false;
        }
        content::URLLoaderInterceptor::WriteResponse(
            "HTTP/1.1 200 OK\nContent-Type: text/html; charset=utf-8\n\n",
            host_page_html, params->client.get());
        return true;
      }));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::WebContentsConsoleObserver console_observer(web_contents);
  console_observer.SetFilter(base::BindRepeating(
      [](const content::WebContentsConsoleObserver::Message& message) {
        return message.log_level == blink::mojom::ConsoleMessageLevel::kError;
      }));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL(host_page_url)));
  content::RenderFrameHost* main_rfh = web_contents->GetPrimaryMainFrame();

  ASSERT_TRUE(features::IsWebUIRoundedIconsEnabled());

  content::RenderFrameHost* tab_picker_rfh = content::ChildFrameAt(main_rfh, 0);
  content::RenderFrameHost* context_library_rfh =
      content::ChildFrameAt(main_rfh, 1);
  content::RenderFrameHost* lens_button_rfh =
      content::ChildFrameAt(main_rfh, 2);
  content::RenderFrameHost* lens_chip_rfh = content::ChildFrameAt(main_rfh, 3);
  ASSERT_NE(tab_picker_rfh, nullptr);
  ASSERT_NE(context_library_rfh, nullptr);
  ASSERT_NE(lens_button_rfh, nullptr);
  ASSERT_NE(lens_chip_rfh, nullptr);
  ASSERT_TRUE(content::WaitForRenderFrameReady(tab_picker_rfh));
  ASSERT_TRUE(content::WaitForRenderFrameReady(context_library_rfh));
  ASSERT_TRUE(content::WaitForRenderFrameReady(lens_button_rfh));
  ASSERT_TRUE(content::WaitForRenderFrameReady(lens_chip_rfh));

  // Shared helpers for image loads, inline SVG iconsets, CSS URL extraction,
  // i18n attribute checks, and double-rAF settling inside chrome-extension://.
  constexpr std::string_view kIconHelperJs = R"js(
    const loadImage = (url, crossOrigin = null) => new Promise(resolve => {
      if (!url) {
        resolve(false);
        return;
      }
      const img = new Image();
      if (crossOrigin) {
        img.crossOrigin = crossOrigin;
      }
      img.onload = () => resolve(img.naturalWidth > 0 && img.naturalHeight > 0);
      img.onerror = () => resolve(false);
      img.src = url;
    });
    const hasInlineSvg = (crIcon) => {
      const svg = crIcon?.shadowRoot?.querySelector('svg');
      return Boolean(svg && svg.querySelector('g'));
    };
    const hasUnreplacedI18nAttr = () =>
        Array.from(document.documentElement.attributes).some(
            attr => attr.name.startsWith('$i18n') ||
                attr.value.startsWith('$i18n'));
    const extractFirstCssUrl = (cssValue) => {
      const match = cssValue.match(
          /url\(\s*(?:"([^"]*)"|'([^']*)'|([^)\s]+))\s*\)/);
      const raw = match ? (match[1] ?? match[2] ?? match[3] ?? '') : '';
      return raw.replace(/\\(.)/g, '$1');
    };
    const settleFrame = () => new Promise(
        resolve => requestAnimationFrame(
            () => requestAnimationFrame(resolve)));
  )js";
  auto eval_icon_check = [&](content::RenderFrameHost* rfh,
                             std::string_view body) {
    return content::EvalJs(
        rfh, base::StrCat({"(async () => {", kIconHelperJs, body, "})()"}));
  };

  // Tab picker frame.
  {
    content::EvalJsResult eval_result = eval_icon_check(tab_picker_rfh, R"js(
      await customElements.whenDefined('tab-picker-app');
      const el = document.querySelector('tab-picker-app');
      await el.updateComplete;
      await settleFrame();
      el.dogfoodFeedbackEnabled = true;
      el.smartTabSharingVisible = true;
      el.smartTabSharingActive = false;
      el.selectedTabs = [{
        tabId: 1, title: 'Example', url: 'https://example.com/',
        showInCurrentTabChip: false, showInPreviousTabChip: false,
        isLoading: false, recentTab: false, lastActive: {internalValue: 0n},
      }];
      el.submittedTabIds = new Set([1]);
      el.tabSuggestions = el.selectedTabs;
      await el.updateComplete;

      const textDefaultsLink = document.head.querySelector(
          'link[rel="stylesheet"][href*="text_defaults_md.css"]');
      const dogfoodBtn = el.shadowRoot.querySelector('#dogfoodFeedbackButton');
      const faviconGroup = el.shadowRoot.querySelector(
          '#shareTabsTrigger composebox-favicon-group');
      const tabIcon = el.shadowRoot.querySelector(
          '#shareTabsTrigger cr-icon[icon="composebox:tab"]');
      const arrowIcon = el.shadowRoot.querySelector(
          '#shareTabsTrigger cr-icon[icon="cr:chevron-right"]');
      const stsFlyoutIcon = el.shadowRoot.querySelector(
          '#smartTabSharingItemFlyout ' +
          'cr-icon[icon="composebox:screensaverAuto"]');
      const checkFlyoutIcon = el.shadowRoot.querySelector(
          '#tabMenu cr-icon[icon="cr:check"]');
      await Promise.all([
        dogfoodBtn?.updateComplete,
        faviconGroup?.updateComplete,
        tabIcon?.updateComplete,
        arrowIcon?.updateComplete,
        stsFlyoutIcon?.updateComplete,
        checkFlyoutIcon?.updateComplete,
      ]);

      const dogfoodMask = getComputedStyle(
          dogfoodBtn.shadowRoot.querySelector('#maskedImage')).webkitMaskImage;
      const dogfoodUrl =
          'chrome://resources/cr_components/searchbox/icons/dogfood.svg';
      const faviconItem =
          faviconGroup?.shadowRoot?.querySelector('.favicon-item');
      const faviconCss =
          faviconItem?.style.getPropertyValue('--favicon-image') ?? '';
      const extractedFaviconUrl = extractFirstCssUrl(faviconCss);

      return {
        hasRoundedAttr:
            document.documentElement.hasAttribute('webui-rounded-icons'),
        hasUnreplacedI18n: hasUnreplacedI18nAttr(),
        textDefaultsHref: textDefaultsLink?.getAttribute('href') ?? '',
        textDefaultsLoaded: Boolean(textDefaultsLink?.sheet),
        tabIconLoaded: hasInlineSvg(tabIcon),
        arrowIconLoaded: hasInlineSvg(arrowIcon),
        stsFlyoutIconLoaded: hasInlineSvg(stsFlyoutIcon),
        checkFlyoutIconLoaded: hasInlineSvg(checkFlyoutIcon),
        dogfoodMaskHasUrl: dogfoodMask.includes(dogfoodUrl),
        dogfoodSvgLoaded: await loadImage(dogfoodUrl, 'anonymous'),
        faviconCss,
        faviconLoaded: await loadImage(extractedFaviconUrl),
      };
    )js");
    const base::DictValue& result = eval_result.ExtractDict();
    EXPECT_EQ(true, result.FindBool("hasRoundedAttr"));
    EXPECT_EQ(false, result.FindBool("hasUnreplacedI18n"));
    EXPECT_EQ("chrome://resources/css/text_defaults_md.css",
              result.FindStr("textDefaultsHref").value_or(""));
    EXPECT_EQ(true, result.FindBool("textDefaultsLoaded"));
    EXPECT_EQ(true, result.FindBool("tabIconLoaded"));
    EXPECT_EQ(true, result.FindBool("arrowIconLoaded"));
    EXPECT_EQ(true, result.FindBool("stsFlyoutIconLoaded"));
    EXPECT_EQ(true, result.FindBool("checkFlyoutIconLoaded"));
    EXPECT_EQ(true, result.FindBool("dogfoodMaskHasUrl"));
    EXPECT_EQ(true, result.FindBool("dogfoodSvgLoaded"));
    const std::string_view favicon_css =
        result.FindStr("faviconCss").value_or("");
    EXPECT_NE(favicon_css.find("/_favicon/"), std::string_view::npos)
        << favicon_css;
    EXPECT_EQ(favicon_css.find("chrome://favicon2/"), std::string_view::npos)
        << favicon_css;
    EXPECT_EQ(true, result.FindBool("faviconLoaded"));
  }

  // Context library frame.
  {
    content::EvalJsResult eval_result =
        eval_icon_check(context_library_rfh, R"js(
      await customElements.whenDefined('context-library');
      const el = document.querySelector('context-library');
      await el.updateComplete;
      await settleFrame();
      el.tabs = [{
        tabId: 1, title: 'Example', url: 'https://example.com/',
        showInCurrentTabChip: false, showInPreviousTabChip: false,
        isLoading: false, recentTab: false, lastActive: {internalValue: 0n},
      }];
      el.submittedTabIds = new Set([1]);
      el.smartTabSharingActive = true;
      await el.updateComplete;
      const stsCoin = el.shadowRoot.querySelector('#stsCoin');
      const faviconGroup = el.shadowRoot.querySelector('#faviconGroup');
      await Promise.all([
        stsCoin?.updateComplete,
        faviconGroup?.updateComplete,
      ]);
      const textDefaultsLink = document.head.querySelector(
          'link[rel="stylesheet"][href*="text_defaults_md.css"]');
      const faviconItem =
          faviconGroup?.shadowRoot?.querySelector('.favicon-item');
      const faviconCss =
          faviconItem?.style.getPropertyValue('--favicon-image') ?? '';
      return {
        hasRoundedAttr:
            document.documentElement.hasAttribute('webui-rounded-icons'),
        hasUnreplacedI18n: hasUnreplacedI18nAttr(),
        textDefaultsHref: textDefaultsLink?.getAttribute('href') ?? '',
        textDefaultsLoaded: Boolean(textDefaultsLink?.sheet),
        stsCoinLoaded: hasInlineSvg(stsCoin),
        faviconCss,
      };
    )js");
    const base::DictValue& result = eval_result.ExtractDict();
    EXPECT_EQ(true, result.FindBool("hasRoundedAttr"));
    EXPECT_EQ(false, result.FindBool("hasUnreplacedI18n"));
    EXPECT_EQ("chrome://resources/css/text_defaults_md.css",
              result.FindStr("textDefaultsHref").value_or(""));
    EXPECT_EQ(true, result.FindBool("textDefaultsLoaded"));
    EXPECT_EQ(true, result.FindBool("stsCoinLoaded"));
    const std::string_view favicon_css =
        result.FindStr("faviconCss").value_or("");
    EXPECT_NE(favicon_css.find("/_favicon/"), std::string_view::npos)
        << favicon_css;
    EXPECT_EQ(favicon_css.find("chrome://favicon2/"), std::string_view::npos)
        << favicon_css;
  }

  // Lens button frame.
  {
    content::EvalJsResult eval_result = eval_icon_check(lens_button_rfh, R"js(
      await customElements.whenDefined('lens-button-app');
      const el = document.querySelector('lens-button-app');
      await el.updateComplete;
      await settleFrame();
      const btn = el.shadowRoot.querySelector('#lensButton');
      await btn.updateComplete;
      const cameraMask = getComputedStyle(
          btn.shadowRoot.querySelector('#maskedImage')).webkitMaskImage;
      const cameraUrl =
          'chrome://resources/cr_components/searchbox/icons/camera.svg';
      return {
        hasRoundedAttr:
            document.documentElement.hasAttribute('webui-rounded-icons'),
        hasUnreplacedI18n: hasUnreplacedI18nAttr(),
        cameraMaskHasUrl: cameraMask.includes(cameraUrl),
        cameraSvgLoaded: await loadImage(cameraUrl, 'anonymous'),
      };
    )js");
    const base::DictValue& result = eval_result.ExtractDict();
    EXPECT_EQ(true, result.FindBool("hasRoundedAttr"));
    EXPECT_EQ(false, result.FindBool("hasUnreplacedI18n"));
    EXPECT_EQ(true, result.FindBool("cameraMaskHasUrl"));
    EXPECT_EQ(true, result.FindBool("cameraSvgLoaded"));
  }

  // Lens chip frame.
  {
    content::EvalJsResult eval_result = eval_icon_check(lens_chip_rfh, R"js(
      await customElements.whenDefined('lens-chip-app');
      const el = document.querySelector('lens-chip-app');
      await el.updateComplete;
      await settleFrame();
      const dataUri =
          'data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfF' +
          'cSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==';
      el.setDataUriForTesting(dataUri);
      await el.updateComplete;
      const closeBtn = el.shadowRoot.querySelector('#closeButton');
      await closeBtn?.updateComplete;
      const closeIcon = closeBtn?.shadowRoot?.querySelector('cr-icon');
      await closeIcon?.updateComplete;
      const cropImg = el.shadowRoot.querySelector('#cropImage');
      if (cropImg && !cropImg.complete) {
        await new Promise(resolve => {
          cropImg.addEventListener('load', resolve, {once: true});
          cropImg.addEventListener('error', resolve, {once: true});
        });
      }
      return {
        hasRoundedAttr:
            document.documentElement.hasAttribute('webui-rounded-icons'),
        hasUnreplacedI18n: hasUnreplacedI18nAttr(),
        cropImageLoaded:
            Boolean(cropImg && cropImg.naturalWidth > 0),
        closeIconLoaded: hasInlineSvg(closeIcon),
      };
    )js");
    const base::DictValue& result = eval_result.ExtractDict();
    EXPECT_EQ(true, result.FindBool("hasRoundedAttr"));
    EXPECT_EQ(false, result.FindBool("hasUnreplacedI18n"));
    EXPECT_EQ(true, result.FindBool("cropImageLoaded"));
    EXPECT_EQ(true, result.FindBool("closeIconLoaded"));
  }

  // Shared searchbox_config iconset executed inside a real chrome-extension://
  // origin. Reuses lens_button_rfh, which does not bundle cr-iconset so the
  // unbundled module import cannot collide on customElements.define().
  {
    content::EvalJsResult eval_result = eval_icon_check(lens_button_rfh, R"js(
      await import(
          'chrome://resources/cr_components/composebox/' +
          'searchbox_config_icons.html.js');
      const iconset = document.head.querySelector(
          'cr-iconset[name="searchbox_config"]');
      const lightHref = iconset?.querySelector(
          'g[id="109"] .ptm-tool-light')?.getAttribute('href') ?? '';
      const darkHref = iconset?.querySelector(
          'g[id="109"] .ptm-tool-dark')?.getAttribute('href') ?? '';
      return {
        hasIconset: Boolean(iconset),
        lightHref,
        darkHref,
        ptmLightLoaded: lightHref ? await loadImage(lightHref) : false,
        ptmDarkLoaded: darkHref ? await loadImage(darkHref) : false,
      };
    )js");
    const base::DictValue& result = eval_result.ExtractDict();
    EXPECT_EQ(true, result.FindBool("hasIconset"));
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
    EXPECT_EQ(
        "chrome://resources/cr_components/searchbox/icons/ptm_tool_light.svg",
        result.FindStr("lightHref").value_or(""));
    EXPECT_EQ(
        "chrome://resources/cr_components/searchbox/icons/ptm_tool_dark.svg",
        result.FindStr("darkHref").value_or(""));
    EXPECT_EQ(true, result.FindBool("ptmLightLoaded"));
    EXPECT_EQ(true, result.FindBool("ptmDarkLoaded"));
#endif
  }

  EXPECT_TRUE(console_observer.messages().empty())
      << "Unexpected error console message: "
      << console_observer.GetMessageAt(0);
}

// Verifies that `?aspect_ratio=bucketed` and `responsive-embedded-sizing` allow
// an embedding host page using `frame-sizing: content-inline-size` to resize
// `lens_chip.html` OOPIFs dynamically across portrait, square, and landscape
// crops in both default and corner-close styles (including LTR and RTL).
IN_PROC_BROWSER_TEST_F(ContextualTasksExtensionBrowserTestBase,
                       LensChipResponsiveAspectRatioSizing) {
  const std::string host_page_url = "https://www.google.com/search?udm=50&cs=0";
  const std::string host_page_html = base::ReplaceStringPlaceholders(
      "<!DOCTYPE html><html><head><style>"
      "html, body { margin: 0; padding: 0; }"
      "iframe { border: 0; display: block; frame-sizing: content-inline-size;"
      "  inline-size: auto; }"
      "#corner-chip { block-size: 96px; }"
      "#default-chip { block-size: 80px; }"
      "</style></head><body>"
      "<iframe id='corner-chip' src='chrome-extension://$1/"
      "lens_chip.html?cs=0&close_style=corner&aspect_ratio=bucketed'></iframe>"
      "<iframe id='default-chip' src='chrome-extension://$1/"
      "lens_chip.html?cs=0&aspect_ratio=bucketed'></iframe>"
      "</body></html>",
      {extension_misc::kContextualTasksExtensionId}, nullptr);

  content::URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](content::URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url.spec() != host_page_url) {
          return false;
        }
        content::URLLoaderInterceptor::WriteResponse(
            "HTTP/1.1 200 OK\nContent-Type: text/html; charset=utf-8\n\n",
            host_page_html, params->client.get());
        return true;
      }));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL(host_page_url)));
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::RenderFrameHost* main_rfh = web_contents->GetPrimaryMainFrame();

  struct IframeSpec {
    size_t child_index;
    const char* iframe_id;
    int portrait_width;
    int square_width;
    int landscape_width;
    int expected_height;
  };
  constexpr IframeSpec kSpecs[] = {
      {0, "corner-chip", 70, 90, 130, 96},
      {1, "default-chip", 60, 80, 120, 80},
  };

  auto wait_for_iframe_size = [&](const char* iframe_id, int expected_width,
                                  int expected_height) {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      const content::EvalJsResult result = content::EvalJs(
          main_rfh, content::JsReplace(
                        R"js(
                (() => {
                  const rect =
                      document.getElementById($1).getBoundingClientRect();
                  return Math.abs(rect.width - $2) < 1 &&
                         Math.abs(rect.height - $3) < 1;
                })()
              )js",
                        iframe_id, expected_width, expected_height));
      return result.is_bool() && result.ExtractBool();
    })) << "Timed out waiting for #"
        << iframe_id << " to resize to " << expected_width << "x"
        << expected_height;
  };

  for (const auto& spec : kSpecs) {
    SCOPED_TRACE(spec.iframe_id);
    content::RenderFrameHost* child_rfh =
        content::ChildFrameAt(main_rfh, spec.child_index);
    ASSERT_NE(child_rfh, nullptr);
    ASSERT_TRUE(content::WaitForRenderFrameReady(child_rfh));

    EXPECT_EQ("allow-origins=*",
              content::EvalJs(child_rfh,
                              "document.querySelector('meta[name=\"responsive-"
                              "embedded-sizing\"]')"
                              "?.getAttribute('content') ?? ''"));
    EXPECT_EQ(
        "bucketed",
        content::EvalJs(
            child_rfh,
            "document.documentElement.getAttribute('aspect-ratio') ?? ''"));

    // Initial square placeholder before any crop loads.
    wait_for_iframe_size(spec.iframe_id, spec.square_width,
                         spec.expected_height);

    // 1x2 portrait, 1x1 square, and 2x1 landscape PNG crops to exercise each
    // aspect-ratio bucket.
    constexpr char kPortraitDataUri[] =
        "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAACCAYAAACZgbYnAAAA"
        "EElEQVR4nGNwaDjwnwFEAAAWgwT/uQpxbAAAAABJRU5ErkJggg==";
    constexpr char kSquareDataUri[] =
        "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAA"
        "DUlEQVR4nGNwaDjwHwAFBAKAPJ4DgAAAAABJRU5ErkJggg==";
    constexpr char kLandscapeDataUri[] =
        "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAIAAAABCAYAAAD0In+KAAAA"
        "DklEQVR4nGNwaDjwH4QBFAME/2wRjcoAAAAASUVORK5CYII=";

    // Portrait crop shrinks the responsive iframe to portrait width.
    ASSERT_TRUE(content::ExecJs(
        child_rfh,
        content::JsReplace(
            "document.querySelector('lens-chip-app').setDataUriForTesting($1);",
            kPortraitDataUri)));
    wait_for_iframe_size(spec.iframe_id, spec.portrait_width,
                         spec.expected_height);

    // Landscape crop expands the responsive iframe to landscape width.
    ASSERT_TRUE(content::ExecJs(
        child_rfh,
        content::JsReplace(
            "document.querySelector('lens-chip-app').setDataUriForTesting($1);",
            kLandscapeDataUri)));
    wait_for_iframe_size(spec.iframe_id, spec.landscape_width,
                         spec.expected_height);

    // Square crop shrinks the responsive iframe back to square width.
    ASSERT_TRUE(content::ExecJs(
        child_rfh,
        content::JsReplace(
            "document.querySelector('lens-chip-app').setDataUriForTesting($1);",
            kSquareDataUri)));
    wait_for_iframe_size(spec.iframe_id, spec.square_width,
                         spec.expected_height);

    // RTL direction keeps the same responsive iframe widths across buckets.
    ASSERT_TRUE(content::ExecJs(
        child_rfh,
        content::JsReplace(
            "document.documentElement.setAttribute('dir', 'rtl');"
            "document.querySelector('lens-chip-app').setDataUriForTesting($1);",
            kPortraitDataUri)));
    wait_for_iframe_size(spec.iframe_id, spec.portrait_width,
                         spec.expected_height);

    ASSERT_TRUE(content::ExecJs(
        child_rfh,
        content::JsReplace(
            "document.querySelector('lens-chip-app').setDataUriForTesting($1);",
            kLandscapeDataUri)));
    wait_for_iframe_size(spec.iframe_id, spec.landscape_width,
                         spec.expected_height);
  }
}

class ContextualTasksForcedDarkModeBrowserTest
    : public ContextualTasksExtensionBrowserTestBase {
 protected:
  ContextualTasksForcedDarkModeBrowserTest() {
    os_settings_provider_.SetPreferredColorScheme(
        ui::NativeTheme::PreferredColorScheme::kDark);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ContextualTasksExtensionBrowserTestBase::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kForceDarkMode);
  }
};

IN_PROC_BROWSER_TEST_F(ContextualTasksForcedDarkModeBrowserTest, LensButton) {
  RunTest("contextual_tasks/lens_button_test.js", "mocha.run();");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksForcedDarkModeBrowserTest, LensChip) {
  RunTest("contextual_tasks/lens_chip_test.js", "mocha.run();");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksForcedDarkModeBrowserTest, TabPicker) {
  RunTest("contextual_tasks/tab_picker_test.js", "mocha.run();");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksForcedDarkModeBrowserTest,
                       ContextLibrary) {
  RunTest("contextual_tasks/context_library_test.js", "mocha.run();");
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksForcedDarkModeBrowserTest,
    EmbeddedExtensionIframesStayTransparentAcrossColorSchemes) {
  VerifyEmbeddedExtensionIframesStayTransparentForHostPage(
      "https://www.google.com/search?udm=50&cs=0",
      /*expected_browser_dark_mode=*/true, /*search_dark_mode=*/false);
  VerifyEmbeddedExtensionIframesStayTransparentForHostPage(
      "https://www.google.com/search?udm=50&cs=1",
      /*expected_browser_dark_mode=*/true, /*search_dark_mode=*/true);
}
#endif

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_MiscInputs_DragAndExpand) {
  RunTest("contextual_tasks/composebox_misc_inputs_test.js",
          "runMochaSuite('ContextualTasksComposeboxMiscInputsTest "
          "DragAndExpand');");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_MiscInputs_ToolModeToggleAndSubmit) {
  RunTest("contextual_tasks/composebox_misc_inputs_test.js",
          "runMochaSuite('ContextualTasksComposeboxMiscInputsTest "
          "ToolModeToggleAndSubmit');");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_MiscInputs_ToolModeCancelAndEscape) {
  RunTest("contextual_tasks/composebox_misc_inputs_test.js",
          "runMochaSuite('ContextualTasksComposeboxMiscInputsTest "
          "ToolModeCancelAndEscape');");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_MiscInputs_TabUploadSpinner) {
  RunTest("contextual_tasks/composebox_misc_inputs_test.js",
          "runMochaSuite('ContextualTasksComposeboxMiscInputsTest "
          "TabUploadSpinner');");
}

// Run each Composebox_Submit suite as a separate test so each group has its own
// per-test time budget.
IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_Submit_BasicModeAndUploads) {
  RunTest("contextual_tasks/composebox_submit_test.js",
          "runMochaSuite('ContextualTasksComposeboxSubmitTest "
          "BasicModeAndUploads')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_Submit_KeyboardAndAnimations) {
  RunTest("contextual_tasks/composebox_submit_test.js",
          "runMochaSuite('ContextualTasksComposeboxSubmitTest "
          "KeyboardAndAnimations')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_Submit_DelayedTabsAndStatuses) {
  RunTest("contextual_tasks/composebox_submit_test.js",
          "runMochaSuite('ContextualTasksComposeboxSubmitTest "
          "DelayedTabsAndStatuses')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_Submit_ForkSubmit) {
  RunTest("contextual_tasks/composebox_submit_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkSubmitTest')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_Submit_InjectInput_SubmitAndFields) {
  RunTest("contextual_tasks/composebox_submit_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkInjectInputTest "
          "SubmitAndFields')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_Submit_InjectInput_DeferredAndLate) {
  RunTest("contextual_tasks/composebox_submit_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkInjectInputTest "
          "DeferredAndLate')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_Submit_InjectInput_UnimodalAndDelete) {
  RunTest("contextual_tasks/composebox_submit_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkInjectInputTest "
          "UnimodalAndDelete')");
}

// Run each Composebox_ZeroState suite as a separate test so each group has its
// own per-test time budget.
IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_ZeroState_SuggestionsAndAnimations) {
  RunTest("contextual_tasks/composebox_zero_state_test.js",
          "runMochaSuite('ContextualTasksComposeboxZeroStateTest "
          "SuggestionsAndAnimations')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_ZeroState_DropdownTooltipAndFocus) {
  RunTest("contextual_tasks/composebox_zero_state_test.js",
          "runMochaSuite('ContextualTasksComposeboxZeroStateTest "
          "DropdownTooltipAndFocus')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_ZeroState_AimLayoutAndUploads) {
  RunTest("contextual_tasks/composebox_zero_state_test.js",
          "runMochaSuite('ContextualTasksComposeboxZeroStateTest "
          "AimLayoutAndUploads')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_ZeroState_PlaceholderHints) {
  RunTest("contextual_tasks/composebox_zero_state_test.js",
          "runMochaSuite('ContextualTasksComposeboxZeroStateTest "
          "PlaceholderHints')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_ZeroState_KeyboardAndLoading) {
  RunTest("contextual_tasks/composebox_zero_state_test.js",
          "runMochaSuite('ContextualTasksComposeboxZeroStateTest "
          "KeyboardAndLoading')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_ZeroState_NextboxAnimationLimiting) {
  RunTest("contextual_tasks/composebox_zero_state_test.js",
          "runMochaSuite('ContextualTasksComposeboxZeroStateTest "
          "NextboxAnimationLimiting')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, UnboundedMenu) {
  RunTest("contextual_tasks/unbounded_menu_test.js", "mocha.run();");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_Voice_SurfaceAndStartup_CoherenceTrue) {
  RunTest("contextual_tasks/composebox_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkVoiceTest "
          "\\\\(coherence = true\\\\) SurfaceAndStartup')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_Voice_SurfaceAndStartup_CoherenceFalse) {
  RunTest("contextual_tasks/composebox_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkVoiceTest "
          "\\\\(coherence = false\\\\) SurfaceAndStartup')");
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksBrowserTest,
    Composebox_Voice_RecognitionAndSubmission_CoherenceTrue) {
  RunTest("contextual_tasks/composebox_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkVoiceTest "
          "\\\\(coherence = true\\\\) RecognitionAndSubmission')");
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksBrowserTest,
    Composebox_Voice_RecognitionAndSubmission_CoherenceFalse) {
  RunTest("contextual_tasks/composebox_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkVoiceTest "
          "\\\\(coherence = false\\\\) RecognitionAndSubmission')");
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksBrowserTest,
    Composebox_Voice_ErrorPermissionAndLayout_CoherenceTrue) {
  RunTest("contextual_tasks/composebox_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkVoiceTest "
          "\\\\(coherence = true\\\\) ErrorPermissionAndLayout')");
}

IN_PROC_BROWSER_TEST_F(
    ContextualTasksBrowserTest,
    Composebox_Voice_ErrorPermissionAndLayout_CoherenceFalse) {
  RunTest("contextual_tasks/composebox_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkVoiceTest "
          "\\\\(coherence = false\\\\) ErrorPermissionAndLayout')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_Voice_NonCoherenceTranscriptAndCancel) {
  RunTest("contextual_tasks/composebox_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkVoiceTest "
          "\\\\(coherence = false\\\\) NonCoherenceTranscriptAndCancel')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_Voice_CoherenceControlsFilesAndLifecycle) {
  RunTest("contextual_tasks/composebox_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkVoiceTest "
          "\\\\(coherence = true\\\\) CoherenceControlsFilesAndLifecycle')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       Composebox_Voice_CoherenceCarouselAndToolChips) {
  RunTest("contextual_tasks/composebox_test.js",
          "runMochaSuite('ContextualTasksComposeboxForkVoiceTest "
          "\\\\(coherence = true\\\\) CoherenceCarouselAndToolChips')");
}
#endif  // !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, PostMessageHandler) {
  RunTest("contextual_tasks/post_message_handler_test.js", "mocha.run();");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, TopToolbarTest) {
  RunTest("contextual_tasks/top_toolbar_test.js", "mocha.run();");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, ProfileTooltip) {
  RunTest("contextual_tasks/profile_tooltip_test.js", "mocha.run();");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, OverflowMenu) {
  RunTest("contextual_tasks/overflow_menu_test.js", "mocha.run();");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, Toolbar) {
  RunTest("contextual_tasks/toolbar_test.js", "mocha.run();");
}
IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, OnboardingTooltip) {
  RunTest("contextual_tasks/onboarding_tooltip_test.js", "mocha.run();");
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, InfoTooltip) {
  RunTest("contextual_tasks/info_tooltip_test.js", "mocha.run();");
}

// Run each WebView suite as a separate test so each group of <webview>
// guest-process tests has its own per-test time budget.
IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, WebView_UrlParams) {
  RunTest("contextual_tasks/contextual_tasks_webview_browsertest.js",
          "runMochaSuite('ContextualTasksWebviewTest UrlParams')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest,
                       WebView_HeadersHostAndViewport) {
  RunTest("contextual_tasks/contextual_tasks_webview_browsertest.js",
          "runMochaSuite('ContextualTasksWebviewTest HeadersHostAndViewport')");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, WebView_PermissionRequest) {
  RunTest("contextual_tasks/contextual_tasks_webview_browsertest.js",
          "runMochaSuite('ContextualTasksWebviewTest PermissionRequest')");
}

class ContextualTasksToolbarThemeBrowserTest
    : public ContextualTasksBrowserTest {
 protected:
  ContextualTasksToolbarThemeBrowserTest() {
    rearch_feature_list_.InitAndEnableFeature(
        contextual_tasks::kContextualTasksSidePanelRearchitecture);
  }

  void SetPreferredColorScheme(blink::mojom::PreferredColorScheme scheme) {
    content::WebContents* wc = chrome_test_utils::GetActiveWebContents(this);
    blink::web_pref::WebPreferences prefs = wc->GetOrCreateWebPreferences();
    prefs.preferred_color_scheme = scheme;
    wc->SetWebPreferences(prefs);
  }

 private:
  base::test::ScopedFeatureList rearch_feature_list_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksToolbarThemeBrowserTest,
                       FollowsPreferredColorSchemeViaCss) {
  content::WebContents* wc = chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(content::NavigateToURL(
      wc, GURL(chrome::kChromeUIContextualTasksToolbarURL)));

  SetPreferredColorScheme(blink::mojom::PreferredColorScheme::kLight);
  EXPECT_EQ("light", content::EvalJs(wc, R"(
    (async () => {
      const app = document.querySelector('contextual-tasks-toolbar-app');
      await app.updateComplete;
      const toolbar = app.shadowRoot.querySelector('top-toolbar');
      await toolbar.updateComplete;
      const lightLogo = toolbar.shadowRoot.querySelector('.chrome-logo-light');
      const darkLogo = toolbar.shadowRoot.querySelector('.chrome-logo-dark');
      if (getComputedStyle(app).backgroundColor !== 'rgb(255, 255, 255)') {
        return 'bad bg: ' + getComputedStyle(app).backgroundColor;
      }
      const iconColor = getComputedStyle(app)
          .getPropertyValue('--toolbar-button-icon-color').replace(/\s+/g, '');
      if (iconColor !== 'rgb(71,71,71)') {
        return 'bad icon: ' + iconColor;
      }
      if (lightLogo && darkLogo) {
        if (getComputedStyle(lightLogo).display !== 'block' ||
            getComputedStyle(darkLogo).display !== 'none') {
          return 'bad logo display';
        }
      }
      return 'light';
    })();
  )"));

  SetPreferredColorScheme(blink::mojom::PreferredColorScheme::kDark);
  EXPECT_EQ("dark", content::EvalJs(wc, R"(
    (async () => {
      const app = document.querySelector('contextual-tasks-toolbar-app');
      await app.updateComplete;
      const toolbar = app.shadowRoot.querySelector('top-toolbar');
      await toolbar.updateComplete;
      const lightLogo = toolbar.shadowRoot.querySelector('.chrome-logo-light');
      const darkLogo = toolbar.shadowRoot.querySelector('.chrome-logo-dark');
      if (getComputedStyle(app).backgroundColor !== 'rgb(34, 36, 43)') {
        return 'bad bg: ' + getComputedStyle(app).backgroundColor;
      }
      const iconColor = getComputedStyle(app)
          .getPropertyValue('--toolbar-button-icon-color').replace(/\s+/g, '');
      if (iconColor !== 'rgb(199,199,199)') {
        return 'bad icon: ' + iconColor;
      }
      if (lightLogo && darkLogo) {
        if (getComputedStyle(lightLogo).display !== 'none' ||
            getComputedStyle(darkLogo).display !== 'block') {
          return 'bad logo display';
        }
      }
      return 'dark';
    })();
  )"));

  SetPreferredColorScheme(blink::mojom::PreferredColorScheme::kLight);
  EXPECT_EQ("light", content::EvalJs(wc, R"(
    getComputedStyle(document.querySelector('contextual-tasks-toolbar-app'))
        .backgroundColor === 'rgb(255, 255, 255)' ? 'light' : 'mismatch'
  )"));
}
#endif

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, ClipPath) {
  RunTest("contextual_tasks/utils/clip_path_test.js", "mocha.run();");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, WindowManager) {
  RunTest("contextual_tasks/window_manager_test.js", "mocha.run();");
}

IN_PROC_BROWSER_TEST_F(ContextualTasksBrowserTest, Utils) {
  RunTest("contextual_tasks/utils_test.js", "mocha.run();");
}
