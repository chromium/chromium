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
#include "base/json/json_reader.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/api/glic_private/glic_extension_tab_picker_browsertest_base.h"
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
#include "chrome/browser/ui/tabs/page_context_eligibility_helper.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/extensions/extension_constants.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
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
#include "content/public/test/back_forward_cache_util.h"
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
#include "ui/base/l10n/l10n_util.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/glic/browser_ui/tab_underline_view.h"
#include "chrome/browser/ui/browser_active_state_manager/browser_active_state_manager.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/test/base/ui_test_utils.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/constants/chromeos_features.h"
#endif

namespace extensions {
namespace {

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

 protected:
  // Opens `url` in a newly created active browser window and updates
  // `browser()` to point to it, leaving the previous window open in the
  // background. On Android, opens `url` in a new tab in the current window.
  // Kept on this interactive_ui_tests-only fixture since waiting for OS window
  // activation is unreliable in parallel browser_tests.
  tabs::TabInterface* OpenTabInNewActiveWindow(const GURL& url) {
#if !BUILDFLAG(IS_ANDROID)
    // Creating and switching `browser()` to a newly activated window avoids
    // calling `BaseWindow::Activate()` to return focus to an older window,
    // which is unsupported under Weston (no xdg-activation;
    // crbug.com/40863331).
    BrowserWindowInterface* new_browser = CreateBrowser(profile());
    if (!new_browser) {
      return nullptr;
    }
    ui_test_utils::WaitUntilBrowserBecomeActive(new_browser);
    SetBrowser(new_browser);
    tabs::TabInterface* tab = GetActiveTab();
    if (!tab || !NavigateToURL(tab->GetContents(), url)) {
      return nullptr;
    }
    return tab;
#else
    return OpenNewTab(url);
#endif
  }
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

  for (const char* msg_type : {"glicPrivate.tabSharing.getPinCandidates",
                               "glicPrivate.tabSharing.pinTabs"}) {
    EXPECT_THAT(SendExternalMessage(gemini_tab->GetContents(), msg_type, "{}")
                    .ExtractString(),
                testing::HasSubstr("Unhandled message"));
  }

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
      MintOpaqueTabIdForNegativeTest(gemini_tab->GetContents(), tab_a);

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

  for (const char* msg_type : {"glicPrivate.tabSharing.getPinCandidates",
                               "glicPrivate.tabSharing.pinTabs"}) {
    EXPECT_THAT(SendExternalMessage(gemini_tab->GetContents(), msg_type, "{}")
                    .ExtractString(),
                testing::HasSubstr("Unhandled message"));
  }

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

  // Opening a new tab in `"iframe"` mode updates the iframe picker via
  // `onPinCandidatesChanged` WITHOUT forwarding `{type:
  // 'pinCandidatesChanged'}` over `gemini_tab`'s external port (service worker
  // must not attach the `onPinCandidatesChanged` listener outside `"web"`
  // mode).
  ASSERT_TRUE(content::ExecJs(gemini_tab->GetContents(),
                              "window.__portEvents.length = 0;"));
  tabs::TabInterface* tab_b = OpenNewTab(BetaUrl());
  ASSERT_TRUE(tab_b);
  // Opening `tab_b` activated it and hid `gemini_tab`, which dismisses the
  // menu via IOv2 and defers candidate refreshes while closed. Re-activating
  // `gemini_tab` and reopening the menu flushes the dirty snapshot with
  // `tab_b`.
  ActivateTabHandle(gemini_tab->GetHandle());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh,
                           "document.querySelector('glic-tab-picker-app')"
                           ".isTriggerVisibleForTesting()",
                           content::EXECUTE_SCRIPT_NO_USER_GESTURE) == true;
  }));
  OpenPickerMenuWithTrustedKey(picker_rfh);
  std::optional<std::string> tab_b_id;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    tab_b_id = GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_b);
    if (!tab_b_id.has_value()) {
      return false;
    }
    return content::EvalJs(
               picker_rfh,
               content::JsReplace(
                   "!!document.querySelector('glic-tab-picker-app')"
                   "?.shadowRoot?.querySelector('button[data-tab-id=\"' + "
                   "$1 + '\"]')",
                   *tab_b_id)) == true;
  }));
  EXPECT_EQ(false,
            content::EvalJs(gemini_tab->GetContents(),
                            "window.__portEvents.some((e) => e && e.type === "
                            "'pinCandidatesChanged')"));
}

// Verifies multi-window grouping, URL exclusions (`chrome://newtab/`,
// `chrome://glic-tab-picker/`, host tab), search filtering with zero drift,
// pinning/unpinning sync with `onPinnedTabsChanged` and `TabUnderlineView`,
// live `onPinCandidatesChanged`, and conversation rotation in `"iframe"` mode.
IN_PROC_BROWSER_TEST_F(
    GlicExtensionTabPickerIframeModeBrowserTest,
    MultiWindowUnboundedPickerSearchPinUnderlineAndRotation) {
  // Other window: Tab C ("Gamma Dashboard").
  tabs::TabInterface* tab_c = GetActiveTab();
  ASSERT_TRUE(tab_c);
  ASSERT_TRUE(NavigateToURL(tab_c->GetContents(), GammaUrl()));

  // Current (active) window: Tab A ("Alpha Spec"), Tab B ("Beta Notes"),
  // excluded chrome://newtab/ tab, and the Gemini host tab.
  tabs::TabInterface* tab_a = OpenTabInNewActiveWindow(AlphaUrl());
  ASSERT_TRUE(tab_a);
  tabs::TabInterface* tab_b = OpenNewTab(BetaUrl());
  ASSERT_TRUE(tab_b);
  tabs::TabInterface* ntp_tab = OpenNewTab(GURL(chrome::kChromeUINewTabURL));
  ASSERT_TRUE(ntp_tab);

  // Open Gemini web tab in the current window.
  ActivateTabHandle(tab_a->GetHandle());
  tabs::TabInterface* gemini_tab = OpenNewTab(GeminiHostUrl());
  ASSERT_TRUE(gemini_tab);

  EXPECT_THAT(
      SendExternalMessage(gemini_tab->GetContents(), "glicPrivate.getState")
          .ExtractString(),
      testing::HasSubstr("\"tabPickerMode\":\"iframe\""));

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
  EXPECT_EQ(surface.FindStr("triggerLabel"), "Share tabs");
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
  const std::optional<std::string> tab_a_opaque =
      GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_a);
  const std::optional<std::string> tab_b_opaque =
      GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_b);
  const std::optional<std::string> tab_c_opaque =
      GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_c);
  ASSERT_TRUE(tab_a_opaque.has_value() && tab_b_opaque.has_value() &&
              tab_c_opaque.has_value());
  const std::string tab_a_id = *tab_a_opaque;
  const std::string tab_b_id = *tab_b_opaque;
  const std::string tab_c_id = *tab_c_opaque;
  EXPECT_THAT(rendered_ids,
              testing::UnorderedElementsAre(tab_a_id, tab_b_id, tab_c_id));
  EXPECT_EQ(GetExistingOpaqueTabId(gemini_tab->GetContents(), gemini_tab),
            std::nullopt);
  EXPECT_EQ(GetExistingOpaqueTabId(gemini_tab->GetContents(), ntp_tab),
            std::nullopt);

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

  // Pin Tab A (current window) and Tab C (other window) directly inside
  // tab_picker.html using trusted activation.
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
  // updates live to reflect `[Tab B]` with freshly rotated opaque tab IDs!
  EXPECT_THAT(SendExternalMessage(gemini_tab->GetContents(),
                                  "glicPrivate.switchConversation",
                                  R"({"conversationId":"conv-other"})")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));
  std::optional<std::string> tab_a_id_other;
  std::optional<std::string> tab_b_id_other;
  std::optional<std::string> tab_c_id_other;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    tab_a_id_other = GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_a);
    tab_b_id_other = GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_b);
    tab_c_id_other = GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_c);
    if (!tab_a_id_other.has_value() || !tab_b_id_other.has_value() ||
        !tab_c_id_other.has_value() || *tab_a_id_other == tab_a_id ||
        *tab_b_id_other == tab_b_id || *tab_c_id_other == tab_c_id) {
      return false;
    }
    return content::EvalJs(picker_rfh,
                           content::JsReplace(R"(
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
                                              *tab_a_id_other, *tab_b_id_other,
                                              *tab_c_id_other)) == true;
  }));

  // Detach the bound session while `tab_picker.html` stays mounted: opaque tab
  // IDs must clear immediately on detach, and re-attaching via
  // `switchConversation` ("conv-empty-reattach") must recover both
  // `onPinnedTabsChanged` (including empty list) and `onPinCandidatesChanged`
  // with freshly rotated opaque tokens without remounting the iframe!
  ASSERT_TRUE(session->IsAttached());
  const std::string picker_doc_id =
      ExtensionApiFrameIdMap::GetDocumentId(
          gemini_tab->GetContents()->GetPrimaryMainFrame())
          .ToString();
  session->Detach();
  EXPECT_EQ(GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_a),
            std::nullopt);
  EXPECT_EQ(GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_b),
            std::nullopt);
  EXPECT_EQ(GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_c),
            std::nullopt);
  EXPECT_EQ(event_router->ResolveOpaqueTabId(picker_doc_id, *tab_b_id_other),
            std::nullopt);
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
  // menu to finish closing before re-activating `gemini_tab` and reopening to
  // flush all 4 candidate rows with freshly rotated opaque tokens.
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
  const std::optional<std::string> tab_b_id_after_detach =
      GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_b);
  ASSERT_TRUE(tab_b_id_after_detach.has_value());
  EXPECT_NE(*tab_b_id_after_detach, *tab_b_id_other);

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

  // Only `dynamic_tab` ("Alpha Spec") and `unicode_tab` ("Übersicht Report")
  // are eligible! All blocked tabs (denylist host/path,
  // `PageContextEligibilityHelper::kNotEligible`, `sibling_gemini_tab` bound to
  // the same conversation) + host tab are excluded.
  std::optional<std::string> dynamic_tab_opaque;
  std::optional<std::string> unicode_tab_opaque;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    dynamic_tab_opaque =
        GetExistingOpaqueTabId(gemini_tab->GetContents(), dynamic_tab);
    unicode_tab_opaque =
        GetExistingOpaqueTabId(gemini_tab->GetContents(), unicode_tab);
    if (!dynamic_tab_opaque.has_value() || !unicode_tab_opaque.has_value()) {
      return false;
    }
    return content::EvalJs(picker_rfh,
                           content::JsReplace(R"(
      (() => {
        const ids = Array.from(
            document.querySelector('glic-tab-picker-app')
                .shadowRoot.querySelectorAll('.tab-row'))
            .map((r) => r.dataset.tabId);
        return ids.length === 2 && ids.includes($1) && ids.includes($2);
      })()
    )",
                                              *dynamic_tab_opaque,
                                              *unicode_tab_opaque)) == true;
  }));
  const std::string dynamic_tab_id = *dynamic_tab_opaque;
  const std::string unicode_tab_id = *unicode_tab_opaque;

  // Blocked tabs should not even have had opaque tokens minted by
  // `getPinCandidates`. Mint tokens for them explicitly to test non-vacuous
  // eligibility enforcement in `pinTabs`.
  EXPECT_EQ(
      GetExistingOpaqueTabId(gemini_tab->GetContents(), denylist_host_tab),
      std::nullopt);
  EXPECT_EQ(
      GetExistingOpaqueTabId(gemini_tab->GetContents(), denylist_path_tab),
      std::nullopt);
  EXPECT_EQ(
      GetExistingOpaqueTabId(gemini_tab->GetContents(), pce_ineligible_tab),
      std::nullopt);
  EXPECT_EQ(
      GetExistingOpaqueTabId(gemini_tab->GetContents(), sibling_gemini_tab),
      std::nullopt);
  EXPECT_EQ(GetExistingOpaqueTabId(gemini_tab->GetContents(), gemini_tab),
            std::nullopt);
  const std::string denylist_id = MintOpaqueTabIdForNegativeTest(
      gemini_tab->GetContents(), denylist_host_tab);
  const std::string denylist_path_id = MintOpaqueTabIdForNegativeTest(
      gemini_tab->GetContents(), denylist_path_tab);
  const std::string pce_ineligible_id = MintOpaqueTabIdForNegativeTest(
      gemini_tab->GetContents(), pce_ineligible_tab);
  const std::string sibling_gemini_id = MintOpaqueTabIdForNegativeTest(
      gemini_tab->GetContents(), sibling_gemini_tab);
  const std::string gemini_tab_id =
      MintOpaqueTabIdForNegativeTest(gemini_tab->GetContents(), gemini_tab);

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

  // With 1/2 tabs pinned (`ntp_tab`), `maxSelectableTabs` must stay `2`,
  // both `dynamic_tab` and `unicode_tab` rows must remain enabled, and
  // `#maxTabsLimitRegion` must stay empty (no `#maxTabsLimitHint`)!
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, content::JsReplace(R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        const limitRegion =
            app.shadowRoot.querySelector('#maxTabsLimitRegion');
        const limitHint = app.shadowRoot.querySelector('#maxTabsLimitHint');
        const rowDyn = app.shadowRoot.querySelector(
            '.tab-row[data-tab-id="' + $1 + '"]');
        const rowUni = app.shadowRoot.querySelector(
            '.tab-row[data-tab-id="' + $2 + '"]');
        return app.pinnedTabs.length === 1 &&
            app.maxSelectableTabs_ === 2 &&
            limitRegion?.getAttribute('role') === 'status' &&
            !limitHint &&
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

  // Pinning `unicode_tab` brings total pins to 2/2, rendering the visible
  // `#maxTabsLimitHint` footer banner below `.tab-list` inside
  // `#maxTabsLimitRegion` and marking unpinned `dynamic_tab`
  // `aria-disabled="true"` (still keyboard-focusable, full-opacity button with
  // 0.38 child opacity, `aria-describedby="maxTabsLimitHint"`) while leaving
  // pinned `unicode_tab` enabled so it can be unpinned!
  const std::string expected_limit_hint =
      l10n_util::GetStringUTF8(IDS_GLIC_TAB_PICKER_MAX_TABS_LIMIT_HINT);
  ASSERT_TRUE(elig_session->sharing_manager()->PinTabs(
      {unicode_tab->GetHandle()}, glic::GlicPinTrigger::kTabPicker));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh,
                           content::JsReplace(R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        const limitRegion =
            app.shadowRoot.querySelector('#maxTabsLimitRegion');
        const limitHint = app.shadowRoot.querySelector('#maxTabsLimitHint');
        const tabList = app.shadowRoot.querySelector('.tab-list');
        const rowDyn = app.shadowRoot.querySelector(
            '.tab-row[data-tab-id="' + $1 + '"]');
        const rowUni = app.shadowRoot.querySelector(
            '.tab-row[data-tab-id="' + $2 + '"]');
        const dynText = rowDyn?.querySelector('.tab-text');
        return app.pinnedTabs.length === 2 &&
            limitRegion?.getAttribute('role') === 'status' &&
            !!limitHint &&
            limitHint.checkVisibility() &&
            limitHint.getBoundingClientRect().height > 1 &&
            limitHint.textContent.trim() === $3 &&
            !!tabList &&
            limitHint.getBoundingClientRect().top >=
                tabList.getBoundingClientRect().bottom - 1 &&
            !!rowDyn && !rowDyn.disabled &&
            rowDyn.getAttribute('aria-disabled') === 'true' &&
            rowDyn.getAttribute('aria-describedby') === 'maxTabsLimitHint' &&
            getComputedStyle(rowDyn).opacity === '1' &&
            !!dynText &&
            getComputedStyle(dynText).opacity === '0.38' &&
            !!rowUni && !rowUni.disabled &&
            rowUni.getAttribute('aria-disabled') === 'false';
      })()
    )",
                                              dynamic_tab_id, unicode_tab_id,
                                              expected_limit_hint)) == true;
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
  // After unpinning, `#maxTabsLimitHint` must be removed while the persistent
  // `#maxTabsLimitRegion` live region stays mounted and `rowDyn` re-enables at
  // full child opacity.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, content::JsReplace(R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        const limitRegion =
            app.shadowRoot.querySelector('#maxTabsLimitRegion');
        const limitHint = app.shadowRoot.querySelector('#maxTabsLimitHint');
        const rowDyn = app.shadowRoot.querySelector(
            '.tab-row[data-tab-id="' + $1 + '"]');
        const dynText = rowDyn?.querySelector('.tab-text');
        return app.pinnedTabs.length === 0 &&
            limitRegion?.getAttribute('role') === 'status' &&
            !limitHint &&
            !!rowDyn &&
            rowDyn.getAttribute('aria-disabled') === 'false' &&
            !!dynText &&
            getComputedStyle(dynText).opacity === '1';
      })()
    )",
                                                          dynamic_tab_id)) ==
           true;
  }));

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
  // updates continue flowing with freshly rotated opaque tab IDs.
  ASSERT_THAT(SendExternalMessage(gemini_tab->GetContents(),
                                  "glicPrivate.switchConversation",
                                  R"({"conversationId":"conv-elig-rebound"})")
                  .ExtractString(),
              testing::HasSubstr("\"ok\":true"));
  // Switching conversations clears the previous opaque tab IDs (the open
  // iframe picker may immediately re-query `getPinCandidates` and mint a fresh
  // token, which must differ from `dynamic_tab_id`).
  EXPECT_NE(GetExistingOpaqueTabId(gemini_tab->GetContents(), dynamic_tab),
            dynamic_tab_id);
  ASSERT_TRUE(NavigateToURL(dynamic_tab->GetContents(), GammaUrl()));
  std::optional<std::string> rotated_dynamic_tab_id;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    rotated_dynamic_tab_id =
        GetExistingOpaqueTabId(gemini_tab->GetContents(), dynamic_tab);
    if (!rotated_dynamic_tab_id.has_value()) {
      return false;
    }
    return content::EvalJs(picker_rfh,
                           content::JsReplace(R"(
      (() => {
        const row = document.querySelector('glic-tab-picker-app')
            .shadowRoot.querySelector('.tab-row[data-tab-id="' + $1 + '"]');
        return !!row &&
            row.querySelector('.tab-title')?.textContent?.trim() ===
                'Gamma Dashboard';
      })()
    )",
                                              *rotated_dynamic_tab_id)) == true;
  }));
  EXPECT_NE(*rotated_dynamic_tab_id, dynamic_tab_id);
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
  tabs::TabInterface* gemini_tab_1 = OpenNewTab(GeminiHostUrl());
  tabs::TabInterface* gemini_tab_2 = OpenNewTab(GeminiHostUrl());
  ASSERT_TRUE(gemini_tab_1 && gemini_tab_2);
  SetupGeminiHostTab(gemini_tab_1->GetContents(), "conv-iso-1");
  SetupGeminiHostTab(gemini_tab_2->GetContents(), "conv-iso-2");

  const std::string tab_a_id =
      MintOpaqueTabIdForNegativeTest(gemini_tab_1->GetContents(), tab_a);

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
      "cs=1&bg=%231e2430&fg=%23f0f4ff&tr=18&th=44&mr=24&fs=14&fw=500&ff=Google+"
      "Sans+Flex";
  const GURL picker_url(base::StringPrintf(
      "chrome-extension://%s/tab_picker.html?%s",
      extension_misc::kGlicExtensionId, valid_query.c_str()));
  ASSERT_TRUE(content::ExecJs(
      gemini_tab->GetContents(),
      content::JsReplace(
          "window.mountPickerIframe('picker-pepc', $1);"
          "document.getElementById('picker-pepc').style.height = '48px';",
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
      const icon = app.shadowRoot.querySelector('.trigger-icon');
      const dlg = app.shadowRoot.querySelector('#tabMenu').getDialog();
      const trigCs = getComputedStyle(trig);
      const iconCs = getComputedStyle(icon);
      const dlgCs = getComputedStyle(dlg);
      return {
        summary: app.getAppliedStyleSummaryForTesting(),
        inlineSurfaceDim: app.style.getPropertyValue('--tp-surface-dim'),
        inlineSurfaceSubtle: app.style.getPropertyValue('--tp-surface-subtle'),
        trigRadius: trigCs.borderRadius,
        trigHeight: trigCs.height,
        iconWidth: iconCs.width,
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
  EXPECT_EQ(summary->FindInt("triggerHeightPx"), 44);
  // Dark custom palette (`rgb(30, 36, 48)`) must dim `--tp-surface-dim` and
  // `--tp-surface-subtle` toward black (`rgb(23, 27, 36)`), not brighten them.
  EXPECT_EQ(v.FindStr("inlineSurfaceDim"), "rgb(23, 27, 36)");
  EXPECT_EQ(v.FindStr("inlineSurfaceSubtle"), "rgb(23, 27, 36)");
  EXPECT_GE(summary->FindDouble("contrastRatio").value_or(0.0), 4.5);
  EXPECT_EQ(v.FindStr("dlgBg"), "rgb(30, 36, 48)");
  EXPECT_EQ(v.FindStr("trigColor"), "rgb(240, 244, 255)");
  EXPECT_EQ(v.FindStr("trigRadius"), "18px");
  EXPECT_EQ(v.FindStr("trigHeight"), "44px");
  EXPECT_EQ(v.FindStr("iconWidth"), "24px");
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
        triggerHeightPx: 10,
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
      const iconCs = getComputedStyle(
          app.shadowRoot.querySelector('.trigger-icon'));
      const dlgCs = getComputedStyle(
          app.shadowRoot.querySelector('#tabMenu').getDialog());
      return {
        summary: app.getAppliedStyleSummaryForTesting(),
        trigRadius: trigCs.borderRadius,
        trigHeight: trigCs.height,
        iconWidth: iconCs.width,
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
  EXPECT_EQ(cl_sum->FindInt("triggerHeightPx"), 32);
  EXPECT_EQ(cl.FindStr("dlgBg"), "rgb(31, 31, 31)");
  EXPECT_EQ(cl.FindStr("trigRadius"), "24px");
  EXPECT_EQ(cl.FindStr("trigHeight"), "32px");
  EXPECT_EQ(cl.FindStr("iconWidth"), "20px");
  EXPECT_EQ(cl.FindStr("dlgRadius"), "8px");
  EXPECT_EQ(cl.FindStr("trigFontSize"), "12px");
  EXPECT_EQ(cl.FindStr("trigFontWeight"), "400");
  EXPECT_EQ(cl_sum->FindStr("fontFamily"), "Roboto, Arial, sans-serif");

  // Hostile postMessage #2: translucent camouflaged background (alpha < 1.0) +
  // oversized font fs=48 + excessive weight fw=900 + oversized triggerHeightPx.
  ASSERT_TRUE(content::ExecJs(gemini_tab->GetContents(), R"(
    document.getElementById('picker-pepc').contentWindow.postMessage({
      type: 'glic-tab-picker-style',
      style: {
        backgroundColor: 'rgba(255, 255, 255, 0.2)',
        color: '#000000',
        triggerHeightPx: 120,
        fontSizePx: 48,
        fontWeight: 900,
      },
    }, '*');
  )"));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      document.querySelector('glic-tab-picker-app')
          .getAppliedStyleSummaryForTesting().fontSizePx === 17
    )") == true;
  }));

  content::EvalJsResult clamped_high_res = content::EvalJs(picker_rfh, R"(
    (() => {
      const app = document.querySelector('glic-tab-picker-app');
      const trigCs = getComputedStyle(
          app.shadowRoot.querySelector('#shareTabsTrigger'));
      const iconCs = getComputedStyle(
          app.shadowRoot.querySelector('.trigger-icon'));
      const dlgCs = getComputedStyle(
          app.shadowRoot.querySelector('#tabMenu').getDialog());
      return {
        summary: app.getAppliedStyleSummaryForTesting(),
        trigHeight: trigCs.height,
        iconWidth: iconCs.width,
        trigFontSize: trigCs.fontSize,
        trigLineHeight: trigCs.lineHeight,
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
  EXPECT_EQ(ch_sum->FindInt("triggerHeightPx"), 48);
  EXPECT_EQ(ch.FindStr("dlgBg"), "rgb(31, 31, 31)");
  EXPECT_EQ(ch.FindStr("trigHeight"), "48px");
  EXPECT_EQ(ch.FindStr("iconWidth"), "24px");
  EXPECT_EQ(ch.FindStr("trigFontSize"), "17px");
  EXPECT_EQ(ch.FindStr("trigLineHeight"), "24px");
  EXPECT_EQ(ch.FindStr("trigFontWeight"), "600");

  // Responsive presets: mobile (44px height, 24px icon, 17px/24px text) and
  // compact (32px height, 20px icon, 8px radius).
  ASSERT_TRUE(content::ExecJs(gemini_tab->GetContents(), R"(
    document.getElementById('picker-pepc').contentWindow.postMessage({
      type: 'glic-tab-picker-style',
      style: {
        colorScheme: 'dark',
        triggerHeightPx: 44,
        fontSizePx: 17,
      },
    }, '*');
  )"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      document.querySelector('glic-tab-picker-app')
          .getAppliedStyleSummaryForTesting().triggerHeightPx === 44
    )") == true;
  }));
  content::EvalJsResult mobile_res = content::EvalJs(picker_rfh, R"(
    (() => {
      const app = document.querySelector('glic-tab-picker-app');
      const trigCs = getComputedStyle(
          app.shadowRoot.querySelector('#shareTabsTrigger'));
      const iconCs = getComputedStyle(
          app.shadowRoot.querySelector('.trigger-icon'));
      return {
        summary: app.getAppliedStyleSummaryForTesting(),
        trigHeight: trigCs.height,
        iconWidth: iconCs.width,
        iconHeight: iconCs.height,
        trigFontSize: trigCs.fontSize,
        trigLineHeight: trigCs.lineHeight,
      };
    })()
  )");
  ASSERT_TRUE(mobile_res.is_ok()) << mobile_res.ExtractError();
  const base::DictValue& mob = mobile_res.ExtractDict();
  const base::DictValue* mob_sum = mob.FindDict("summary");
  ASSERT_TRUE(mob_sum);
  EXPECT_EQ(mob_sum->FindInt("triggerHeightPx"), 44);
  EXPECT_EQ(mob_sum->FindInt("fontSizePx"), 17);
  EXPECT_EQ(mob.FindStr("trigHeight"), "44px");
  EXPECT_EQ(mob.FindStr("iconWidth"), "24px");
  EXPECT_EQ(mob.FindStr("iconHeight"), "24px");
  EXPECT_EQ(mob.FindStr("trigFontSize"), "17px");
  EXPECT_EQ(mob.FindStr("trigLineHeight"), "24px");

  ASSERT_TRUE(content::ExecJs(gemini_tab->GetContents(), R"(
    document.getElementById('picker-pepc').contentWindow.postMessage({
      type: 'glic-tab-picker-style',
      style: {
        colorScheme: 'dark',
        triggerHeightPx: 32,
        triggerBorderRadiusPx: 8,
      },
    }, '*');
  )"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      document.querySelector('glic-tab-picker-app')
          .getAppliedStyleSummaryForTesting().triggerHeightPx === 32
    )") == true;
  }));
  content::EvalJsResult compact_res = content::EvalJs(picker_rfh, R"(
    (() => {
      const app = document.querySelector('glic-tab-picker-app');
      const trigCs = getComputedStyle(
          app.shadowRoot.querySelector('#shareTabsTrigger'));
      const iconCs = getComputedStyle(
          app.shadowRoot.querySelector('.trigger-icon'));
      return {
        summary: app.getAppliedStyleSummaryForTesting(),
        trigHeight: trigCs.height,
        trigRadius: trigCs.borderRadius,
        iconWidth: iconCs.width,
        iconHeight: iconCs.height,
      };
    })()
  )");
  ASSERT_TRUE(compact_res.is_ok()) << compact_res.ExtractError();
  const base::DictValue& cmp = compact_res.ExtractDict();
  const base::DictValue* cmp_sum = cmp.FindDict("summary");
  ASSERT_TRUE(cmp_sum);
  EXPECT_EQ(cmp_sum->FindInt("triggerHeightPx"), 32);
  EXPECT_EQ(cmp_sum->FindInt("triggerBorderRadiusPx"), 8);
  EXPECT_EQ(cmp.FindStr("trigHeight"), "32px");
  EXPECT_EQ(cmp.FindStr("trigRadius"), "8px");
  EXPECT_EQ(cmp.FindStr("iconWidth"), "20px");
  EXPECT_EQ(cmp.FindStr("iconHeight"), "20px");

  // Transition directly from an active dark custom palette (non-empty inline
  // `--tp-surface-dim`) to default Luminous dark colors (`rgb(31, 31, 31)` /
  // `rgb(230, 230, 230)`): must remove prior inline custom CSS vars and
  // restore built-in `:host([dark-mode])` defaults (`#171717`).
  ASSERT_TRUE(content::ExecJs(gemini_tab->GetContents(), R"(
    document.getElementById('picker-pepc').contentWindow.postMessage({
      type: 'glic-tab-picker-style',
      style: {
        colorScheme: 'dark',
        backgroundColor: '#1e2430',
        color: '#f0f4ff',
      },
    }, '*');
  )"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      document.querySelector('glic-tab-picker-app')
          .style.getPropertyValue('--tp-surface-dim') !== ''
    )") == true;
  }));
  ASSERT_TRUE(content::ExecJs(gemini_tab->GetContents(), R"(
    document.getElementById('picker-pepc').contentWindow.postMessage({
      type: 'glic-tab-picker-style',
      style: {
        colorScheme: 'dark',
        backgroundColor: 'rgb(31, 31, 31)',
        color: 'rgb(230, 230, 230)',
      },
    }, '*');
  )"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      document.querySelector('glic-tab-picker-app')
          .style.getPropertyValue('--tp-surface-dim') === ''
    )") == true;
  }));
  content::EvalJsResult dark_default_res = content::EvalJs(picker_rfh, R"(
    (() => {
      const app = document.querySelector('glic-tab-picker-app');
      const dlg = app.shadowRoot.querySelector('#tabMenu').getDialog();
      return {
        summary: app.getAppliedStyleSummaryForTesting(),
        darkMode: app.darkMode,
        inlineSurfaceDim: app.style.getPropertyValue('--tp-surface-dim'),
        computedSurfaceDim:
            getComputedStyle(app).getPropertyValue('--tp-surface-dim').trim(),
        dlgBg: getComputedStyle(dlg).backgroundColor,
      };
    })()
  )");
  ASSERT_TRUE(dark_default_res.is_ok()) << dark_default_res.ExtractError();
  const base::DictValue& dd = dark_default_res.ExtractDict();
  const base::DictValue* dd_sum = dd.FindDict("summary");
  ASSERT_TRUE(dd_sum);
  EXPECT_EQ(dd_sum->FindBool("colorRejected"), std::optional<bool>(false));
  EXPECT_EQ(dd_sum->FindInt("triggerHeightPx"), 36);
  EXPECT_EQ(dd.FindBool("darkMode"), std::optional<bool>(true));
  EXPECT_EQ(dd.FindStr("inlineSurfaceDim"), "");
  EXPECT_EQ(dd.FindStr("computedSurfaceDim"), "#171717");
  EXPECT_EQ(dd.FindStr("dlgBg"), "rgb(31, 31, 31)");

  // Switch colorScheme ('dark' -> 'light'), apply a light custom palette
  // (verifying non-empty inline `--tp-surface-dim`), then transition directly
  // to default Luminous light colors (`rgb(255, 255, 255)` / `rgb(0, 0, 0)`):
  // must remove inline custom vars and restore `:host` defaults (`#f2f0f0`).
  ASSERT_TRUE(content::ExecJs(gemini_tab->GetContents(), R"(
    const ifr = document.getElementById('picker-pepc');
    ifr.style.colorScheme = 'light';
    ifr.contentWindow.postMessage({
      type: 'glic-tab-picker-style',
      style: {
        colorScheme: 'light',
        backgroundColor: '#f4f7ff',
        color: '#101828',
      },
    }, '*');
  )"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        return !app.darkMode &&
            app.style.getPropertyValue('--tp-surface-dim') !== '' &&
            app.style.getPropertyValue('--tp-card-border') ===
                'rgba(16, 24, 40, 0.12)';
      })()
    )") == true;
  }));
  // Edge cases for custom-palette `--tp-surface-dim`:
  // 1. Midtone bg + darker fg (`#767676` / `#000000`, 4.62:1 contrast with
  //    `relativeLuminance < 0.25`): must lift away from `#000` (not dim toward
  //    black) so primary text on `--tp-surface-dim` maintains >= 4.5:1.
  // 2. Pure black bg + white fg (`#000000` / `#ffffff`): must lift away from
  //    `rgb(0, 0, 0)` so `--tp-surface-dim` stays distinct from `--tp-surface`.
  ASSERT_TRUE(content::ExecJs(gemini_tab->GetContents(), R"(
    document.getElementById('picker-pepc').contentWindow.postMessage({
      type: 'glic-tab-picker-style',
      style: {
        colorScheme: 'dark',
        backgroundColor: '#767676',
        color: '#000000',
      },
    }, '*');
  )"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        const s = app.getAppliedStyleSummaryForTesting();
        return !s.colorRejected &&
            s.backgroundColor === 'rgb(118, 118, 118)' &&
            s.color === 'rgb(0, 0, 0)' &&
            app.style.getPropertyValue('--tp-surface-dim') ===
                'rgb(129, 129, 129)' &&
            app.style.getPropertyValue('--tp-text-secondary') ===
                'rgb(0, 0, 0)';
      })()
    )") == true;
  }));
  ASSERT_TRUE(content::ExecJs(gemini_tab->GetContents(), R"(
    document.getElementById('picker-pepc').contentWindow.postMessage({
      type: 'glic-tab-picker-style',
      style: {
        colorScheme: 'dark',
        backgroundColor: '#000000',
        color: '#ffffff',
      },
    }, '*');
  )"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      (() => {
        const app = document.querySelector('glic-tab-picker-app');
        const s = app.getAppliedStyleSummaryForTesting();
        return !s.colorRejected &&
            s.backgroundColor === 'rgb(0, 0, 0)' &&
            app.style.getPropertyValue('--tp-surface-dim') ===
                'rgb(20, 20, 20)' &&
            app.style.getPropertyValue('--tp-card-border') ===
                'rgba(255, 255, 255, 0.08)';
      })()
    )") == true;
  }));
  ASSERT_TRUE(content::ExecJs(gemini_tab->GetContents(), R"(
    document.getElementById('picker-pepc').contentWindow.postMessage({
      type: 'glic-tab-picker-style',
      style: {
        colorScheme: 'light',
        backgroundColor: 'rgb(255, 255, 255)',
        color: 'rgb(0, 0, 0)',
      },
    }, '*');
  )"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(picker_rfh, R"(
      document.querySelector('glic-tab-picker-app')
          .style.getPropertyValue('--tp-surface-dim') === ''
    )") == true;
  }));
  content::EvalJsResult light_default_res = content::EvalJs(picker_rfh, R"(
    (() => {
      const app = document.querySelector('glic-tab-picker-app');
      const dlg = app.shadowRoot.querySelector('#tabMenu').getDialog();
      return {
        summary: app.getAppliedStyleSummaryForTesting(),
        darkMode: app.darkMode,
        htmlDarkMode: document.documentElement.hasAttribute('dark-mode'),
        inlineSurfaceDim: app.style.getPropertyValue('--tp-surface-dim'),
        computedSurfaceDim:
            getComputedStyle(app).getPropertyValue('--tp-surface-dim').trim(),
        dlgBg: getComputedStyle(dlg).backgroundColor,
      };
    })()
  )");
  ASSERT_TRUE(light_default_res.is_ok()) << light_default_res.ExtractError();
  const base::DictValue& ld = light_default_res.ExtractDict();
  const base::DictValue* ld_sum = ld.FindDict("summary");
  ASSERT_TRUE(ld_sum);
  EXPECT_EQ(ld_sum->FindBool("colorRejected"), std::optional<bool>(false));
  EXPECT_EQ(ld.FindBool("darkMode"), std::optional<bool>(false));
  EXPECT_EQ(ld.FindBool("htmlDarkMode"), std::optional<bool>(false));
  EXPECT_EQ(ld.FindStr("inlineSurfaceDim"), "");
  EXPECT_EQ(ld.FindStr("computedSurfaceDim"), "#f2f0f0");
  EXPECT_EQ(ld.FindStr("dlgBg"), "rgb(255, 255, 255)");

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
  const std::optional<std::string> tab_a_opaque =
      GetExistingOpaqueTabId(gemini_tab->GetContents(), tab_a);
  ASSERT_TRUE(tab_a_opaque.has_value());
  const std::string tab_a_id = *tab_a_opaque;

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
