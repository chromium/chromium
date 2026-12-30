// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/customize_chrome/side_panel_controller_android.h"

#include <android/input.h>
#include <android/keycodes.h>

#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/process/kill.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_timeouts.h"
#include "base/test/values_test_util.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/android/chrome_window_color_provider_delegate.h"
#include "chrome/browser/android/thin_webview/tab_thin_web_view_host.h"
#include "chrome/browser/new_tab_page/modules/modules_constants.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/customize_chrome/side_panel_controller.h"
#include "chrome/browser/ui/side_panel/android/side_panel_native_view_android.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_native_view.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/side_panel/test/android/side_panel_android_browser_test_base.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "components/browser_ui/accessibility/android/font_size_prefs_android.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/prefs/pref_service.h"
#include "components/search/ntp_features.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/keyboard_event_processing_result.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/result_codes.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/android/window_android.h"
#include "ui/base/base_window.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_provider_key.h"
#include "ui/events/android/key_event_android.h"
#include "url/gurl.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/ui/side_panel/test/android/browser_test_support_jni/SidePanelCoordinatorAndroidBrowserTestSupport_jni.h"

namespace {

using ::thin_webview::android::TabThinWebViewHost;

constexpr char kTestUrl[] = "about:blank";

// Clicks the close button in the header of the Customize Chrome WebUI.
constexpr char kClickCloseButtonJs[] = R"(
    (async () => {
      const app = document.querySelector('customize-chrome-app');
      await app.updateComplete;
      app.shadowRoot.querySelector('#closeButton').click();
    })())";

// Waits until the browser has handled the calls that the Customize Chrome
// WebUI has made so far, e.g. for a close button click.
constexpr char kWaitForBrowserToHandleCallsJs[] = R"(
    (async () => {
      const {browserProxyFactory} =
          await import('./customize_chrome.mojom-webui.js');
      await browserProxyFactory.getInstance().handler.$.flushForTesting();
    })())";

SidePanelEntryKey CustomizeChromeKey() {
  return SidePanelEntryKey(SidePanelEntryId::kCustomizeChrome);
}

SidePanelEntry* GetCustomizeChromeEntry(tabs::TabInterface* tab) {
  SidePanelRegistry* registry = SidePanelRegistry::From(tab);
  return registry ? registry->GetEntryForKey(CustomizeChromeKey()) : nullptr;
}

customize_chrome::SidePanelControllerAndroid* GetCustomizeChromeController(
    tabs::TabInterface* tab) {
  return static_cast<customize_chrome::SidePanelControllerAndroid*>(
      customize_chrome::SidePanelController::Get(
          tab->GetUnownedUserDataHost()));
}

// Returns the `ui::WindowAndroid` backing `browser`.
ui::WindowAndroid* GetWindowAndroid(BrowserWindowInterface* browser) {
  return browser->GetWindow()->GetNativeWindow();
}

// Makes the side panel open and swap content without animations or delays, so
// that tests only need to wait on the side panel's own state.
void DisableSidePanelTimingEffects(SidePanelUI* side_panel_ui) {
  side_panel_ui->DisableAnimationsForTesting();
  side_panel_ui->SetNoDelaysForTesting(true);
}

// Waits until the side panel reports that Customize Chrome is being shown.
void WaitUntilCustomizeChromeShowing(SidePanelUI* side_panel_ui) {
  ASSERT_TRUE(base::test::RunUntil([side_panel_ui]() {
    return side_panel_ui->IsSidePanelEntryShowing(CustomizeChromeKey());
  })) << "Customize Chrome never became the showing side panel entry.";
}

// Waits until the side panel reports that it is no longer showing.
void WaitUntilCustomizeChromeClosed(const SidePanelUI* side_panel_ui) {
  ASSERT_TRUE(base::test::RunUntil([side_panel_ui]() {
    return !side_panel_ui->IsSidePanelShowing();
  })) << "Customize Chrome side panel never finished closing.";
}

void WaitUntilCustomizeChromeLoaded(content::WebContents* panel_wc) {
  ASSERT_NE(nullptr, panel_wc);
  ASSERT_TRUE(content::WaitForLoadStop(panel_wc));
  EXPECT_EQ(GURL(chrome::kChromeUICustomizeChromeSidePanelURL),
            panel_wc->GetLastCommittedURL());
  ASSERT_NE(nullptr, panel_wc->GetRenderWidgetHostView());
  EXPECT_TRUE(panel_wc->GetRenderWidgetHostView()->IsShowing());
  EXPECT_EQ(true, content::EvalJs(panel_wc,
                                  "Boolean(document.querySelector('customize-"
                                  "chrome-app')?.shadowRoot)"));
}

void KillProcessForHost(content::RenderProcessHost* rph) {
  ASSERT_NE(nullptr, rph);
  content::RenderProcessHostWatcher watcher(
      rph, content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  ASSERT_TRUE(rph->Shutdown(content::RESULT_CODE_KILLED));
  ASSERT_TRUE(watcher.Wait());
}

void KillRendererProcess(content::WebContents* wc) {
  ASSERT_NE(nullptr, wc);
  ASSERT_NO_FATAL_FAILURE(
      KillProcessForHost(wc->GetPrimaryMainFrame()->GetProcess()));
}

// Android reports hidden/backgrounded renderer deaths as
// TERMINATION_STATUS_NORMAL_TERMINATION (where IsCrashed() is false).
// FastShutdownIfPossible() synchronously exercises that status.
void FastShutdownRenderer(content::WebContents* wc) {
  ASSERT_NE(nullptr, wc);
  content::RenderProcessHost* rph = wc->GetPrimaryMainFrame()->GetProcess();
  ASSERT_NE(nullptr, rph);
  ASSERT_TRUE(rph->FastShutdownIfPossible(
      /*page_count=*/0, /*skip_unload_handlers=*/true,
      /*ignore_workers=*/true, /*ignore_keep_alive=*/true,
      /*ignore_pending_reuse=*/true));
  EXPECT_FALSE(wc->IsCrashed());
  EXPECT_EQ(base::TERMINATION_STATUS_NORMAL_TERMINATION,
            wc->GetCrashedStatus());
}

// Clicks the close button in the WebUI header. The close destroys `wc` right
// after the click is handled, so this waits for that instead of the script.
void ClickCloseButtonAndWaitUntilDestroyed(content::WebContents* wc) {
  content::WebContentsDestroyedWatcher destroyed(wc);
  content::ExecuteScriptAsync(wc, kClickCloseButtonJs);
  destroyed.Wait();
}

// Registers a test entry that shows a plain Android View in `tab`'s side panel,
// and returns its key.
SidePanelEntryKey RegisterTestEntry(tabs::TabInterface* tab,
                                    BrowserWindowInterface* browser) {
  const SidePanelEntryKey key(SidePanelEntryId::kTestTabScopedEntry);
  auto entry = std::make_unique<SidePanelEntry>(
      key,
      base::BindRepeating(
          [](BrowserWindowInterface* browser,
             SidePanelEntryScope& /*scope*/) -> SidePanelNativeView {
            return std::make_unique<SidePanelNativeViewAndroid>(
                SidePanelCoordinatorAndroidBrowserTestSupportJni::
                    createTestView(jni_zero::AttachCurrentThread(),
                                   GetWindowAndroid(browser)));
          },
          base::Unretained(browser)),
      /*default_content_width_callback=*/base::NullCallback());
  entry->SetProperty(kSidePanelTitleKey, std::u16string(u"Test"));
  CHECK(SidePanelRegistry::From(tab)->Register(std::move(entry)));
  return key;
}

input::NativeWebKeyboardEvent CreateKeyDownEvent(int key_code,
                                                 int android_meta_state,
                                                 int blink_modifiers) {
  ui::KeyEventAndroid key_event(AKEY_EVENT_ACTION_DOWN, key_code,
                                android_meta_state);
  return input::NativeWebKeyboardEvent(
      jni_zero::AttachCurrentThread(), key_event.GetJavaObject(),
      blink::WebInputEvent::Type::kRawKeyDown, blink_modifiers,
      base::TimeTicks::Now(), key_code, /*scancode=*/0,
      /*unicode_character=*/0, /*is_system_key=*/false);
}

}  // namespace

// Browser tests for the Android implementation of the "Customize Chrome" side
// panel, which hosts its WebContents in a ThinWebView.
class CustomizeChromeSidePanelAndroidBrowserTest
    : public SidePanelAndroidBrowserTestBase {
 protected:
  CustomizeChromeSidePanelAndroidBrowserTest() {
    // With the refresh, the WebUI draws the side panel header with the close
    // button that most tests below use.
    ntp_feature_list_.InitWithFeatures(
        /*enabled_features=*/{ntp_features::kNtpCustomizeWebUiAndroid,
                              ntp_features::kCustomizeChromeRefresh},
        /*disabled_features=*/{});
  }

  void SetUpOnMainThread() override {
    SidePanelAndroidBrowserTestBase::SetUpOnMainThread();
    browser_ = GetLastActiveBrowser();
    tab_list_ = TabListInterface::From(browser_);
    side_panel_ui_ = SidePanelUI::From(browser_);
    DisableSidePanelTimingEffects(side_panel_ui_);
  }

  void TearDownOnMainThread() override {
    std::vector<BrowserWindowInterface*> windows =
        GetAllBrowserWindowInterfaces();
    for (BrowserWindowInterface* window : windows) {
      if (window == browser_) {
        continue;
      }
      if (ui::BaseWindow* base_window = window->GetWindow()) {
        base_window->Close();
      }
    }
    SidePanelAndroidBrowserTestBase::TearDownOnMainThread();
  }

  // Opens a tab and waits until its navigation has registered the Customize
  // Chrome side panel entry.
  tabs::TabInterface* OpenTabWithCustomizeChromeEntry() {
    tabs::TabInterface* tab =
        tab_list_->OpenTab(GURL(kTestUrl), tab_list_->GetTabCount());
    EXPECT_TRUE(base::test::RunUntil([tab]() {
      SidePanelRegistry* registry = SidePanelRegistry::From(tab);
      return registry && registry->GetEntryForKey(CustomizeChromeKey());
    }));
    return tab;
  }

  // Activates `tab` and shows its Customize Chrome side panel entry.
  void ShowCustomizeChrome(tabs::TabInterface* tab) {
    tab_list_->ActivateTab(tab->GetHandle());
    side_panel_ui_->Show(CustomizeChromeKey(),
                         SidePanelOpenTrigger::kToolbarButton,
                         /*suppress_animations=*/true);
    ASSERT_NO_FATAL_FAILURE(WaitUntilCustomizeChromeShowing(side_panel_ui_));
  }

  void ExpectClosedForRendererExit(
      const customize_chrome::SidePanelControllerAndroid* controller,
      const PrefService* prefs) {
    ASSERT_NO_FATAL_FAILURE(WaitUntilCustomizeChromeClosed(side_panel_ui_));
    EXPECT_EQ(nullptr, controller->GetWebContentsForTesting());
    EXPECT_FALSE(
        controller->GetWebContentsHostForTesting()->HasViewForTesting());
    EXPECT_FALSE(prefs->GetBoolean(prefs::kNtpCustomizeChromeExplicitlyClosed));
  }

  // Shows Customize Chrome in `tab`, and returns its `WebContents` once its
  // WebUI has loaded.
  content::WebContents* ShowCustomizeChromeAndWaitForWebUI(
      tabs::TabInterface* tab) {
    ShowCustomizeChrome(tab);
    content::WebContents* side_panel_contents =
        GetCustomizeChromeController(tab)->GetWebContentsForTesting();
    CHECK(side_panel_contents);
    WaitUntilCustomizeChromeLoaded(side_panel_contents);
    return side_panel_contents;
  }

  // Whether the side panel has started to close Customize Chrome on request
  // of the user. Unlike the side panel no longer showing it, this is known as
  // soon as the close starts.
  bool HasStartedClosingCustomizeChrome() const {
    return browser_->GetProfile()->GetPrefs()->GetBoolean(
        prefs::kNtpCustomizeChromeExplicitlyClosed);
  }

  raw_ptr<BrowserWindowInterface> browser_ = nullptr;
  raw_ptr<TabListInterface> tab_list_ = nullptr;
  raw_ptr<SidePanelUI> side_panel_ui_ = nullptr;

 private:
  base::test::ScopedFeatureList ntp_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    CustomizeChromeSidePanelAndroidBrowserTest,
    Show_CreatesThinWebViewHostAndKeepsItAsTheWebContentsDelegate) {
  tabs::TabInterface* tab = OpenTabWithCustomizeChromeEntry();
  auto* controller = GetCustomizeChromeController(tab);
  ASSERT_NE(nullptr, controller);

  ShowCustomizeChrome(tab);

  TabThinWebViewHost* host = controller->GetWebContentsHostForTesting();
  ASSERT_NE(nullptr, host);
  EXPECT_TRUE(host->HasViewForTesting());

  // The WebContents is attached to the ThinWebView's own WindowAndroid, which
  // in turn is scoped to the Activity hosting the tab.
  content::WebContents* side_panel_contents =
      controller->GetWebContentsForTesting();
  ASSERT_NE(nullptr, side_panel_contents);
  EXPECT_NE(nullptr, side_panel_contents->GetTopLevelNativeWindow());

  // Attaching to the ThinWebView must not replace the host as the delegate,
  // otherwise link clicks in the side panel would bypass OpenURLFromTab().
  EXPECT_EQ(static_cast<content::WebContentsDelegate*>(host),
            side_panel_contents->GetDelegate());
}

// The ThinWebView and its WindowAndroid are scoped to the Activity hosting the
// tab, so they must be destroyed before the tab leaves that Activity, and
// recreated in the Activity the tab moves to. The WebContents is tab-scoped, so
// it must survive the move.
IN_PROC_BROWSER_TEST_F(CustomizeChromeSidePanelAndroidBrowserTest,
                       ReparentTab_RecreatesThinWebViewHostInTheNewWindow) {
  // Arrange: A source window with 2 tabs, so that it stays alive after the
  // reparenting, showing Customize Chrome in the second tab.
  OpenTabWithCustomizeChromeEntry();
  tabs::TabInterface* tab = OpenTabWithCustomizeChromeEntry();
  auto* controller = GetCustomizeChromeController(tab);
  ASSERT_NE(nullptr, controller);
  TabThinWebViewHost* host = controller->GetWebContentsHostForTesting();
  ASSERT_NE(nullptr, host);

  ShowCustomizeChrome(tab);
  ASSERT_TRUE(host->HasViewForTesting());
  content::WebContents* side_panel_contents =
      controller->GetWebContentsForTesting();
  ASSERT_NE(nullptr, side_panel_contents);
  ASSERT_NE(nullptr, side_panel_contents->GetTopLevelNativeWindow());
  // Hold the Java WindowAndroid rather than the native pointer: the native
  // WindowAndroid is destroyed on detach and its heap slot can be reused by
  // the destination WindowAndroid allocation.
  jni_zero::ScopedJavaLocalRef<JWindowAndroid> src_side_panel_window =
      side_panel_contents->GetTopLevelNativeWindow()->GetJavaObject();

  BrowserWindowInterface* dst_window =
      CreateBrowserWindowAsync(browser_->GetProfile());
  SidePanelUI* dst_side_panel_ui = SidePanelUI::From(dst_window);
  DisableSidePanelTimingEffects(dst_side_panel_ui);

  // Arrange: Observe the point at which the tab leaves the source Activity.
  // Callbacks run in registration order and `TabThinWebViewHost` registers at
  // tab creation time, so this runs after the host has reacted.
  std::optional<bool> had_view_when_detached;
  std::optional<bool> had_window_when_detached;
  base::CallbackListSubscription subscription =
      tab->RegisterWillDetach(base::BindLambdaForTesting(
          [&](tabs::TabInterface*, tabs::TabInterface::DetachReason) {
            had_view_when_detached = host->HasViewForTesting();
            had_window_when_detached =
                side_panel_contents->GetTopLevelNativeWindow() != nullptr;
          }));

  // Act:
  tab_list_->MoveTabToWindow(tab->GetHandle(), dst_window->GetSessionID(),
                             /*destination_index=*/0);
  WaitUntilCustomizeChromeShowing(dst_side_panel_ui);

  // Assert: The Activity-scoped View, and the WebContents' reference to the
  // Activity-scoped window, were both dropped before the tab left the source
  // Activity...
  ASSERT_TRUE(had_view_when_detached.has_value());
  ASSERT_TRUE(had_window_when_detached.has_value());
  EXPECT_FALSE(had_view_when_detached.value());
  EXPECT_FALSE(had_window_when_detached.value());

  // ...and the View was recreated in the destination window, hosting the same,
  // tab-scoped WebContents in a new, destination-Activity-scoped window.
  EXPECT_TRUE(host->HasViewForTesting());
  EXPECT_EQ(side_panel_contents, controller->GetWebContentsForTesting());
  EXPECT_EQ(GetWindowAndroid(dst_window),
            tab->GetContents()->GetTopLevelNativeWindow());
  ui::WindowAndroid* dst_side_panel_window =
      side_panel_contents->GetTopLevelNativeWindow();
  ASSERT_NE(nullptr, dst_side_panel_window);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  EXPECT_FALSE(src_side_panel_window.IsSameObject(
      env, dst_side_panel_window->GetJavaObject()));
  EXPECT_TRUE(dst_side_panel_window->GetContext().IsSameObject(
      env, GetWindowAndroid(dst_window)->GetContext()));
}

// When focus is inside the Customize Chrome ThinWebView, its WebContents is
// attached to the ThinWebView's internal WindowAndroid rather than the
// Activity's WindowAndroid. `TabThinWebViewHost` must forward
// `PreHandleKeyboardEvent()` and `HandleKeyboardEvent()` to the tab's
// `WebContentsDelegate` (using the tab's `WebContents`) so that browser
// shortcuts like Ctrl+T still reach the host Activity.
IN_PROC_BROWSER_TEST_F(CustomizeChromeSidePanelAndroidBrowserTest,
                       KeyboardShortcuts_ForwardedToHostActivity) {
  tabs::TabInterface* tab = OpenTabWithCustomizeChromeEntry();
  auto* controller = GetCustomizeChromeController(tab);
  ASSERT_NE(nullptr, controller);

  ShowCustomizeChrome(tab);

  content::WebContents* side_panel_contents =
      controller->GetWebContentsForTesting();
  ASSERT_NE(nullptr, side_panel_contents);
  content::WebContentsDelegate* delegate = side_panel_contents->GetDelegate();
  ASSERT_NE(nullptr, delegate);

  // Page-deferring shortcuts (e.g. F6 and Ctrl+T) pass through
  // PreHandleKeyboardEvent so web content gets first priority, and execute in
  // HandleKeyboardEvent once not consumed by the renderer.
  input::NativeWebKeyboardEvent f6_event =
      CreateKeyDownEvent(AKEYCODE_F6, /*android_meta_state=*/0,
                         blink::WebInputEvent::kNoModifiers);
  EXPECT_NE(content::KeyboardEventProcessingResult::HANDLED,
            delegate->PreHandleKeyboardEvent(side_panel_contents, f6_event));
  EXPECT_TRUE(delegate->HandleKeyboardEvent(side_panel_contents, f6_event));

  const int initial_tab_count = tab_list_->GetTabCount();
  input::NativeWebKeyboardEvent ctrl_t_event = CreateKeyDownEvent(
      AKEYCODE_T, AMETA_CTRL_ON, blink::WebInputEvent::kControlKey);
  EXPECT_EQ(
      content::KeyboardEventProcessingResult::NOT_HANDLED,
      delegate->PreHandleKeyboardEvent(side_panel_contents, ctrl_t_event));
  EXPECT_TRUE(delegate->HandleKeyboardEvent(side_panel_contents, ctrl_t_event));
  EXPECT_EQ(initial_tab_count + 1, tab_list_->GetTabCount());

  // Browser-priority shortcuts (e.g. Ctrl+Tab) are handled in
  // PreHandleKeyboardEvent before reaching the renderer.
  ASSERT_NE(nullptr, tab_list_->GetActiveTab());
  const tabs::TabHandle active_tab_before_switch =
      tab_list_->GetActiveTab()->GetHandle();
  input::NativeWebKeyboardEvent ctrl_tab_event = CreateKeyDownEvent(
      AKEYCODE_TAB, AMETA_CTRL_ON, blink::WebInputEvent::kControlKey);
  EXPECT_EQ(
      content::KeyboardEventProcessingResult::HANDLED,
      delegate->PreHandleKeyboardEvent(side_panel_contents, ctrl_tab_event));
  ASSERT_NE(nullptr, tab_list_->GetActiveTab());
  EXPECT_NE(active_tab_before_switch, tab_list_->GetActiveTab()->GetHandle());
}

// With the refresh, Customize Chrome asks the side panel not to show its common
// header, and the WebUI draws its own header above the scrolling content with a
// close button that continues to work across reopens.
IN_PROC_BROWSER_TEST_F(CustomizeChromeSidePanelAndroidBrowserTest,
                       WebUIHeader_ShowsAndClosesSidePanel) {
  tabs::TabInterface* tab = OpenTabWithCustomizeChromeEntry();
  SidePanelEntry* entry = GetCustomizeChromeEntry(tab);
  ASSERT_NE(nullptr, entry);

  content::WebContents* side_panel_contents =
      ShowCustomizeChromeAndWaitForWebUI(tab);

  EXPECT_FALSE(entry->should_show_header());
  // The WebUI header shows the title that is announced for the side panel.
  const std::u16string* title = entry->GetProperty(kSidePanelTitleKey);
  ASSERT_NE(nullptr, title);
  EXPECT_EQ(base::UTF16ToUTF8(*title), content::EvalJs(side_panel_contents, R"(
      (async () => {
        const app = document.querySelector('customize-chrome-app');
        await app.updateComplete;
        return app.shadowRoot.querySelector('#header h1').textContent.trim();
      })())"));
  // The header spans the top of the page, and the scrolling container fills
  // the rest of it, so the header never scrolls out of view.
  EXPECT_EQ("", content::EvalJs(side_panel_contents, R"(
      (async () => {
        // The side panel reports that it shows the entry before its view is
        // laid out, which is when the page gets its size.
        while (!window.innerHeight) {
          await new Promise(
              resolve => addEventListener('resize', resolve, {once: true}));
        }
        const root = document.querySelector('customize-chrome-app').shadowRoot;
        const header = root.querySelector('#header').getBoundingClientRect();
        const container =
            root.querySelector('#container').getBoundingClientRect();
        const near = (a, b) => Math.abs(a - b) < 1;
        const laidOut = near(header.top, 0) && header.height >= 44 &&
            near(header.width, window.innerWidth) &&
            near(container.top, header.bottom) &&
            near(container.bottom, window.innerHeight);
        return laidOut ? '' : JSON.stringify({
          header,
          container,
          innerWidth: window.innerWidth,
          innerHeight: window.innerHeight,
        });
      })())"));

  // Clicking the WebUI close button closes the side panel as an explicit close.
  ASSERT_FALSE(HasStartedClosingCustomizeChrome());
  ClickCloseButtonAndWaitUntilDestroyed(side_panel_contents);
  EXPECT_FALSE(side_panel_ui_->IsSidePanelEntryShowing(CustomizeChromeKey()));
  EXPECT_TRUE(HasStartedClosingCustomizeChrome());

  // Showing Customize Chrome again creates a new `WebContents`, whose close
  // button must work too.
  ClickCloseButtonAndWaitUntilDestroyed(
      ShowCustomizeChromeAndWaitForWebUI(tab));
  EXPECT_FALSE(side_panel_ui_->IsSidePanelEntryShowing(CustomizeChromeKey()));
}

class CustomizeChromeSidePanelAndroidRefreshDisabledBrowserTest
    : public CustomizeChromeSidePanelAndroidBrowserTest {
 protected:
  CustomizeChromeSidePanelAndroidRefreshDisabledBrowserTest() {
    refresh_feature_list_.InitAndDisableFeature(
        ntp_features::kCustomizeChromeRefresh);
  }

 private:
  base::test::ScopedFeatureList refresh_feature_list_;
};

// Without the refresh, the side panel shows its common header and the WebUI
// doesn't draw a second one, but the page can still close the side panel.
IN_PROC_BROWSER_TEST_F(
    CustomizeChromeSidePanelAndroidRefreshDisabledBrowserTest,
    SidePanelDrawsHeaderAndPageCanClose) {
  tabs::TabInterface* tab = OpenTabWithCustomizeChromeEntry();
  SidePanelEntry* entry = GetCustomizeChromeEntry(tab);
  ASSERT_NE(nullptr, entry);

  content::WebContents* side_panel_contents =
      ShowCustomizeChromeAndWaitForWebUI(tab);

  EXPECT_TRUE(entry->should_show_header());
  EXPECT_EQ(false, content::EvalJs(side_panel_contents, R"(
      (async () => {
        const app = document.querySelector('customize-chrome-app');
        await app.updateComplete;
        return !!app.shadowRoot.querySelector('#header');
      })())"));

  // The close destroys `side_panel_contents`, so this doesn't wait for the
  // script.
  content::WebContentsDestroyedWatcher destroyed(side_panel_contents);
  content::ExecuteScriptAsync(side_panel_contents, R"(
      (async () => {
        const {browserProxyFactory} =
            await import('./customize_chrome.mojom-webui.js');
        browserProxyFactory.getInstance().handler.closeSidePanel();
      })())");
  ASSERT_NO_FATAL_FAILURE(WaitUntilCustomizeChromeClosed(side_panel_ui_));
  EXPECT_TRUE(HasStartedClosingCustomizeChrome());
  destroyed.Wait();
}

// A tab keeps its side panel `WebContents` when it moves to another window. The
// close button must then close the side panel of that window.
IN_PROC_BROWSER_TEST_F(CustomizeChromeSidePanelAndroidBrowserTest,
                       WebUICloseButton_ClosesSidePanelAfterReparenting) {
  // A source window with 2 tabs, so that it stays alive after the reparenting.
  OpenTabWithCustomizeChromeEntry();
  tabs::TabInterface* tab = OpenTabWithCustomizeChromeEntry();
  content::WebContents* side_panel_contents =
      ShowCustomizeChromeAndWaitForWebUI(tab);
  BrowserWindowInterface* dst_window =
      CreateBrowserWindowAsync(browser_->GetProfile());
  SidePanelUI* dst_side_panel_ui = SidePanelUI::From(dst_window);
  DisableSidePanelTimingEffects(dst_side_panel_ui);
  tab_list_->MoveTabToWindow(tab->GetHandle(), dst_window->GetSessionID(),
                             /*destination_index=*/0);
  WaitUntilCustomizeChromeShowing(dst_side_panel_ui);
  ASSERT_EQ(side_panel_contents,
            GetCustomizeChromeController(tab)->GetWebContentsForTesting());
  ASSERT_FALSE(HasStartedClosingCustomizeChrome());

  ClickCloseButtonAndWaitUntilDestroyed(side_panel_contents);
  EXPECT_FALSE(
      dst_side_panel_ui->IsSidePanelEntryShowing(CustomizeChromeKey()));
  EXPECT_TRUE(HasStartedClosingCustomizeChrome());
}

// The Customize Chrome WebUI loaded as a tab page, or belonging to a background
// tab's side panel, must not be able to close the active tab's side panel.
IN_PROC_BROWSER_TEST_F(
    CustomizeChromeSidePanelAndroidBrowserTest,
    WebUICloseButton_DoesNotCloseFromTabPageOrBackgroundTab) {
  tabs::TabInterface* tab = OpenTabWithCustomizeChromeEntry();
  content::WebContents* side_panel_contents =
      ShowCustomizeChromeAndWaitForWebUI(tab);

  // Loading the WebUI as the tab's own page must not close its side panel.
  ASSERT_TRUE(content::NavigateToURL(
      tab->GetContents(), side_panel_contents->GetLastCommittedURL()));
  ASSERT_TRUE(side_panel_ui_->IsSidePanelEntryShowing(CustomizeChromeKey()));
  ASSERT_TRUE(content::ExecJs(tab->GetContents(), kClickCloseButtonJs));
  ASSERT_TRUE(
      content::ExecJs(tab->GetContents(), kWaitForBrowserToHandleCallsJs));
  EXPECT_FALSE(HasStartedClosingCustomizeChrome());
  EXPECT_TRUE(side_panel_ui_->IsSidePanelEntryShowing(CustomizeChromeKey()));

  // The previous tab's side panel `WebContents` stays loaded in the background
  // and must not close the side panel showing for the new active tab.
  tabs::TabInterface* active_tab = OpenTabWithCustomizeChromeEntry();
  ShowCustomizeChromeAndWaitForWebUI(active_tab);
  ASSERT_FALSE(tab->IsActivated());
  ASSERT_TRUE(content::ExecJs(side_panel_contents, kClickCloseButtonJs));
  ASSERT_TRUE(
      content::ExecJs(side_panel_contents, kWaitForBrowserToHandleCallsJs));
  EXPECT_FALSE(HasStartedClosingCustomizeChrome());
  EXPECT_TRUE(side_panel_ui_->IsSidePanelEntryShowing(CustomizeChromeKey()));
}

// If the panel renderer exits or its initial load fails while the panel is
// visible, the panel closes without counting as an explicit close. If that
// happens while the panel is hidden, a fresh WebContents replaces the dead one
// in the same view once the panel is visible again.
IN_PROC_BROWSER_TEST_F(CustomizeChromeSidePanelAndroidBrowserTest,
                       RendererExitAndExplicitClose_ClosesOrRecreatesPanel) {
  tabs::TabInterface* tab = OpenTabWithCustomizeChromeEntry();
  auto* controller = GetCustomizeChromeController(tab);
  ASSERT_NE(nullptr, controller);
  TabThinWebViewHost* host = controller->GetWebContentsHostForTesting();
  PrefService* prefs = browser_->GetProfile()->GetPrefs();
  const GURL panel_url(chrome::kChromeUICustomizeChromeSidePanelURL);
  JNIEnv* env = jni_zero::AttachCurrentThread();

  {
    SCOPED_TRACE("aborted_live_navigation_and_foreground_exits");
    content::WebContents* panel_wc = ShowCustomizeChromeAndWaitForWebUI(tab);
    ASSERT_FALSE(prefs->GetBoolean(prefs::kNtpCustomizeChromeExplicitlyClosed));

    // An uncommitted navigation while the renderer stays live must not close
    // the panel.
    panel_wc->GetController().LoadURLWithParams(
        content::NavigationController::LoadURLParams(panel_url));
    panel_wc->Stop();
    content::RunAllPendingInMessageLoop();
    EXPECT_TRUE(side_panel_ui_->IsSidePanelShowing());
    EXPECT_EQ(panel_wc, controller->GetWebContentsForTesting());

    ASSERT_NO_FATAL_FAILURE(KillRendererProcess(panel_wc));
    ASSERT_NO_FATAL_FAILURE(ExpectClosedForRendererExit(controller, prefs));

    panel_wc = ShowCustomizeChromeAndWaitForWebUI(tab);
    ASSERT_NO_FATAL_FAILURE(FastShutdownRenderer(panel_wc));
    ASSERT_NO_FATAL_FAILURE(ExpectClosedForRendererExit(controller, prefs));
  }

  {
    SCOPED_TRACE("aborted_initial_load_and_pre_commit_crash");
    content::WebContents* intercepted_wc = nullptr;
    std::unique_ptr<content::TestNavigationManager> nav_manager;
    base::CallbackListSubscription creation_sub =
        content::RegisterWebContentsCreationCallback(
            base::BindLambdaForTesting([&](content::WebContents* created_wc) {
              if (!intercepted_wc) {
                intercepted_wc = created_wc;
                nav_manager = std::make_unique<content::TestNavigationManager>(
                    created_wc, panel_url);
              }
            }));

    // Aborting the initial load with a live renderer still closes the panel
    // via the IsInitialNavigation() check.
    ASSERT_NO_FATAL_FAILURE(ShowCustomizeChrome(tab));
    ASSERT_EQ(intercepted_wc, controller->GetWebContentsForTesting());
    ASSERT_TRUE(nav_manager->WaitForRequestStart());
    intercepted_wc->Stop();
    EXPECT_EQ(base::TERMINATION_STATUS_STILL_RUNNING,
              intercepted_wc->GetCrashedStatus());
    EXPECT_TRUE(intercepted_wc->GetPrimaryMainFrame()->IsRenderFrameLive());
    ASSERT_NO_FATAL_FAILURE(ExpectClosedForRendererExit(controller, prefs));

    // Pre-commit renderer exit during initial load also closes cleanly.
    intercepted_wc = nullptr;
    nav_manager.reset();
    ASSERT_NO_FATAL_FAILURE(ShowCustomizeChrome(tab));
    ASSERT_EQ(intercepted_wc, controller->GetWebContentsForTesting());
    ASSERT_TRUE(nav_manager->WaitForResponse());
    ASSERT_TRUE(intercepted_wc->GetController().IsInitialNavigation());
    content::RenderProcessHost* rph =
        nav_manager->GetNavigationHandle()->GetRenderFrameHost()->GetProcess();
    ASSERT_TRUE(base::test::RunUntil([rph]() { return rph->IsReady(); }));

    ASSERT_NO_FATAL_FAILURE(KillProcessForHost(rph));
    ASSERT_TRUE(nav_manager->WaitForNavigationFinished());
    EXPECT_FALSE(nav_manager->was_committed());
    ASSERT_NO_FATAL_FAILURE(ExpectClosedForRendererExit(controller, prefs));
  }

  {
    SCOPED_TRACE("exit_in_background_tab_recreates_panel_on_switch_back");
    content::WebContents* old_wc = ShowCustomizeChromeAndWaitForWebUI(tab);
    auto view = host->GetView();
    content::WebContentsDestroyedWatcher old_destroyed(old_wc);

    // The other tab has no panel, so the panel closes while it is active.
    tabs::TabInterface* other_tab = OpenTabWithCustomizeChromeEntry();
    tab_list_->ActivateTab(other_tab->GetHandle());
    ASSERT_NO_FATAL_FAILURE(WaitUntilCustomizeChromeClosed(side_panel_ui_));
    ASSERT_FALSE(tab->IsActivated());

    ASSERT_NO_FATAL_FAILURE(KillRendererProcess(old_wc));
    content::RunAllPendingInMessageLoop();
    EXPECT_EQ(old_wc, controller->GetWebContentsForTesting());

    tab_list_->ActivateTab(tab->GetHandle());
    ASSERT_NO_FATAL_FAILURE(WaitUntilCustomizeChromeShowing(side_panel_ui_));
    content::WebContents* new_wc = controller->GetWebContentsForTesting();
    ASSERT_NE(old_wc, new_wc);
    old_destroyed.Wait();
    ASSERT_NO_FATAL_FAILURE(WaitUntilCustomizeChromeLoaded(new_wc));
    EXPECT_TRUE(view.IsSameObject(env, host->GetView()));
    EXPECT_FALSE(prefs->GetBoolean(prefs::kNtpCustomizeChromeExplicitlyClosed));

    // The new WebContents is observed like the first one.
    ASSERT_NO_FATAL_FAILURE(KillRendererProcess(new_wc));
    ASSERT_NO_FATAL_FAILURE(ExpectClosedForRendererExit(controller, prefs));
  }

  {
    SCOPED_TRACE("explicit_close_destroys_web_contents");
    content::WebContents* panel_wc = ShowCustomizeChromeAndWaitForWebUI(tab);
    content::WebContentsDestroyedWatcher destroyed(panel_wc);
    side_panel_ui_->Close(SidePanelEntryHideReason::kSidePanelClosed,
                          /*suppress_animations=*/true);
    ASSERT_EQ(nullptr, controller->GetWebContentsForTesting());
    EXPECT_FALSE(destroyed.IsDestroyed());
    destroyed.Wait();
    ASSERT_NO_FATAL_FAILURE(WaitUntilCustomizeChromeClosed(side_panel_ui_));
    EXPECT_FALSE(host->HasViewForTesting());
    EXPECT_TRUE(prefs->GetBoolean(prefs::kNtpCustomizeChromeExplicitlyClosed));
  }

  {
    // Runs after the explicit close, so it can't check that the pref stays
    // unset.
    SCOPED_TRACE("exit_in_background_app_recreates_panel_in_place");
    content::WebContents* old_wc = ShowCustomizeChromeAndWaitForWebUI(tab);
    auto view = host->GetView();
    content::WebContentsDestroyedWatcher old_destroyed(old_wc);

    // Hides and shows the tab like Chrome going to the background and back. In
    // between, only runs the tasks posted so far, i.e. the close check for the
    // exit, so that TabImpl doesn't show the tab again.
    tab->GetContents()->UpdateWebContentsVisibility(
        content::Visibility::HIDDEN);
    ASSERT_NO_FATAL_FAILURE(FastShutdownRenderer(old_wc));
    content::RunAllPendingInMessageLoop();
    ASSERT_EQ(content::Visibility::HIDDEN, tab->GetContents()->GetVisibility());
    EXPECT_EQ(old_wc, controller->GetWebContentsForTesting());
    EXPECT_TRUE(side_panel_ui_->IsSidePanelEntryShowing(CustomizeChromeKey()));
    tab->GetContents()->UpdateWebContentsVisibility(
        content::Visibility::VISIBLE);

    content::WebContents* new_wc = controller->GetWebContentsForTesting();
    ASSERT_FALSE(old_destroyed.IsDestroyed());
    ASSERT_NE(old_wc, new_wc);
    EXPECT_EQ(nullptr, old_wc->GetDelegate());
    EXPECT_TRUE(view.IsSameObject(env, host->GetView()));
    old_destroyed.Wait();
    ASSERT_NO_FATAL_FAILURE(WaitUntilCustomizeChromeLoaded(new_wc));
    EXPECT_TRUE(side_panel_ui_->IsSidePanelEntryShowing(CustomizeChromeKey()));

    // The close button of the new page works.
    ClickCloseButtonAndWaitUntilDestroyed(new_wc);
    EXPECT_FALSE(side_panel_ui_->IsSidePanelEntryShowing(CustomizeChromeKey()));
  }
}

// Replacing the panel with another entry also destroys its WebContents, which
// would otherwise stay loaded until its tab closes.
IN_PROC_BROWSER_TEST_F(CustomizeChromeSidePanelAndroidBrowserTest,
                       ReplacedByAnotherEntry_DestroysWebContents) {
  tabs::TabInterface* tab = OpenTabWithCustomizeChromeEntry();
  auto* controller = GetCustomizeChromeController(tab);
  ASSERT_NE(nullptr, controller);
  content::WebContents* panel_wc = ShowCustomizeChromeAndWaitForWebUI(tab);
  content::WebContentsDestroyedWatcher destroyed(panel_wc);

  const SidePanelEntryKey test_key = RegisterTestEntry(tab, browser_);
  side_panel_ui_->Show(test_key, SidePanelOpenTrigger::kToolbarButton,
                       /*suppress_animations=*/true);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return side_panel_ui_->IsSidePanelEntryShowing(test_key); }));
  ASSERT_EQ(nullptr, controller->GetWebContentsForTesting());
  EXPECT_FALSE(controller->GetWebContentsHostForTesting()->HasViewForTesting());
  EXPECT_FALSE(GetCustomizeChromeEntry(tab)->CachedView());
  destroyed.Wait();
  EXPECT_FALSE(HasStartedClosingCustomizeChrome());

  // Showing Customize Chrome again loads a fresh page.
  ShowCustomizeChromeAndWaitForWebUI(tab);
}

namespace {

// Returns how getComputedStyle() serializes the opaque `color`.
std::string ToCssColor(SkColor color) {
  return base::StringPrintf("rgb(%u, %u, %u)", SkColorGetR(color),
                            SkColorGetG(color), SkColorGetB(color));
}

// Returns what `script` evaluates to in `contents`, or none on errors.
base::Value EvalJsValue(content::WebContents* contents,
                        std::string_view script) {
  content::EvalJsResult result = content::EvalJs(contents, script);
  EXPECT_TRUE(result.is_ok()) << result;
  return result.is_ok() ? std::move(result).TakeValue() : base::Value();
}

// Asserts that the overview page shows the sections for a New Tab Page. It
// does for any tab for now: the Android side panel does not report the tab's
// URL to the page, which then assumes a New Tab Page.
void AssertShowsNewTabPageSections(content::WebContents* contents) {
  ASSERT_EQ(true, content::EvalJs(contents, R"(
      (async () => {
        const app = document.querySelector('customize-chrome-app');
        await app.updateComplete;
        return !!app.shadowRoot.querySelector('#shortcuts');
      })())"))
      << "No Shortcuts section. If the page now knows the tab's URL, show "
         "Customize Chrome for a New Tab Page instead.";
}

// Waits until the side panel has laid out `contents`. The side panel reports
// that it shows Customize Chrome before that, which is when the page gets its
// size.
void WaitUntilCustomizeChromeLaidOut(content::WebContents* contents) {
  ASSERT_TRUE(content::ExecJs(contents, R"(
      (async () => {
        while (!window.innerWidth) {
          await new Promise(
              resolve => addEventListener('resize', resolve, {once: true}));
        }
      })())"));
}

// Returns a JS expression for the element that `path` selects: each selector
// selects an element in the shadow root of the element before it, starting
// with the app.
std::string QueryJs(std::initializer_list<std::string_view> path) {
  std::string js = "document.querySelector('customize-chrome-app')";
  for (std::string_view selector : path) {
    base::StrAppend(&js, {".shadowRoot.querySelector(",
                          content::JsReplace("$1", selector), ")"});
  }
  return js;
}

// Swaps a title too long for one line, without break opportunities, into the
// title that `path` selects (see QueryJs()), and returns whether it wraps onto
// more lines and still fits inside its row, the closest ancestor that `row`
// selects, and, if the row has a toggle, whether the toggle stays vertically
// centered and how far it is from the title.
base::Value GetLongTitleLayout(content::WebContents* contents,
                               std::initializer_list<std::string_view> path,
                               std::string_view row) {
  static constexpr char kGetLongTitleLayoutJs[] = R"(
      async (title, rowSelector) => {
        const row = title.closest(rowSelector);
        // A customize-chrome-button-label renders its `label`.
        const property = 'label' in title ? 'label' : 'textContent';
        const text = title[property];
        const oneLineHeight = title.getBoundingClientRect().height;
        title[property] = 'W'.repeat(100);
        await title.updateComplete;
        const titleRect = title.getBoundingClientRect();
        const rowRect = row.getBoundingClientRect();
        const layout = {
          wraps: titleRect.height > 1.5 * oneLineHeight,
          fits: title.scrollWidth <= title.clientWidth &&
              row.scrollWidth <= row.clientWidth &&
              titleRect.top >= rowRect.top - 0.5 &&
              titleRect.bottom <= rowRect.bottom + 0.5,
        };
        const toggle = row.querySelector('cr-toggle');
        if (toggle) {
          const toggleRect = toggle.getBoundingClientRect();
          layout.toggleCentered =
              Math.abs(toggleRect.top + toggleRect.height / 2 -
                       (rowRect.top + rowRect.height / 2)) < 1;
          layout.toggleGap = Math.round(toggleRect.left - titleRect.right);
        }
        title[property] = text;
        await title.updateComplete;
        return layout;
      })";
  return EvalJsValue(
      contents, base::StrCat({"(", kGetLongTitleLayoutJs, ")(", QueryJs(path),
                              ", ", content::JsReplace("$1", row), ")"}));
}

// Returns how the shown rows that `rows` selects in the shadow root of the
// element that `host` selects (see QueryJs()) are contained: for each, its
// background, corners and vertical padding, whether its edges line up with the
// content box of the element that `reference` selects, how far its content is
// inset from its start in units of its inline margin, and the gap above it if
// it follows another row.
base::Value DescribeRows(content::WebContents* contents,
                         std::initializer_list<std::string_view> host,
                         std::string_view rows,
                         std::initializer_list<std::string_view> reference) {
  static constexpr char kDescribeRowsJs[] = R"(
      (rows, reference) => {
        const near = (a, b) => Math.abs(a - b) < 1;
        const referenceRect = reference.getBoundingClientRect();
        const referenceStyle = getComputedStyle(reference);
        const contentLeft =
            referenceRect.left + parseFloat(referenceStyle.paddingLeft);
        const contentRight =
            referenceRect.right - parseFloat(referenceStyle.paddingRight);
        let previous = null;
        return [...rows].filter((row) => !row.hidden).map((row) => {
          const style = getComputedStyle(row);
          const rect = row.getBoundingClientRect();
          const contentInset =
              row.firstElementChild.getBoundingClientRect().left - rect.left;
          const description = {
            background: style.backgroundColor,
            corners: style.borderRadius,
            paddingBlock: style.paddingTop + ' ' + style.paddingBottom,
            linedUp: near(rect.left, contentLeft) &&
                near(rect.right, contentRight),
            contentInset: Math.round(
                contentInset / parseFloat(style.marginLeft) * 10) / 10,
          };
          if (previous) {
            description.gapAbove = Math.round(rect.top - previous.bottom);
          }
          previous = rect;
          return description;
        });
      })";
  return EvalJsValue(contents,
                     base::StrCat({"(", kDescribeRowsJs, ")(", QueryJs(host),
                                   ".shadowRoot.querySelectorAll(",
                                   content::JsReplace("$1", rows), "), ",
                                   QueryJs(reference), ")"}));
}

// Returns how the card around the list `host`, an element in the app's shadow
// root, is laid out: its style, whether it lines up with the controls above it,
// the height of its divider, whether the section title, the divider and the
// content of the shown rows line up inside it, inset by its margin, and the
// block padding of those rows.
base::Value DescribeListCard(content::WebContents* contents,
                             std::string_view host) {
  static constexpr char kDescribeListCardJs[] = R"(
      (card, controls) => {
        const near = (a, b) => Math.abs(a - b) < 1;
        const style = getComputedStyle(card);
        const rect = card.getBoundingClientRect();
        const controlsRect = controls.getBoundingClientRect();
        const divider = card.shadowRoot.querySelector('.sp-hr');
        const rows = [...card.shadowRoot.querySelectorAll(
            '#showToggleContainer, .option, .card')]
                .filter((row) => !row.hidden);
        return {
          background: style.backgroundColor,
          corners: style.borderRadius,
          overflow: style.overflow,
          linedUp: near(rect.left, controlsRect.left) &&
              near(rect.right, controlsRect.right),
          dividerHeight: Math.round(divider.getBoundingClientRect().height),
          contentInset: [
            card.previousElementSibling.querySelector('[slot=heading]'),
            ...(divider.checkVisibility() ? [divider] : []),
            ...rows.map((row) => row.firstElementChild),
          ].every((element) => near(
              element.getBoundingClientRect().left - rect.left,
              parseFloat(style.marginLeft))),
          rowPaddings:
              rows.map((row) => getComputedStyle(row).paddingBlock).join(),
        };
      })";
  return EvalJsValue(
      contents,
      base::StrCat({"(", kDescribeListCardJs, ")(", QueryJs({host}), ", ",
                    QueryJs({"customize-chrome-appearance",
                             "customize-color-scheme-mode"}),
                    ")"}));
}

// Waits until the list `host`, an element in the app's shadow root, has
// expanded and shows `count` items.
void WaitForShownListItems(content::WebContents* contents,
                           std::string_view host,
                           int count) {
  static constexpr char kWaitForShownListItemsJs[] = R"(
      async (list, count, timeoutMs) => {
        const root = list.shadowRoot;
        const deadline = performance.now() + timeoutMs;
        while (true) {
          // cr-collapse animates its height until it adds this class.
          const expanded = !!root.querySelector('.collapse-opened');
          const shownItems =
              root.querySelectorAll(':is(.option, .card):not([hidden])').length;
          if ((expanded && shownItems === count) ||
              performance.now() >= deadline) {
            return {expanded, shownItems};
          }
          await new Promise((resolve) => setTimeout(resolve, 50));
        }
      })";
  const double timeout_ms = TestTimeouts::action_timeout().InMillisecondsF();
  ASSERT_THAT(
      EvalJsValue(contents, base::StrCat({"(", kWaitForShownListItemsJs, ")(",
                                          QueryJs({host}), ", ",
                                          content::JsReplace("$1, $2)", count,
                                                             timeout_ms)})),
      base::test::DictionaryHasValues(
          base::DictValue().Set("expanded", true).Set("shownItems", count)));
}

}  // namespace

// Parameterized on whether the refresh is enabled.
class CustomizeChromeRefreshAndroidBrowserTest
    : public CustomizeChromeSidePanelAndroidBrowserTest,
      public testing::WithParamInterface<bool> {
 protected:
  CustomizeChromeRefreshAndroidBrowserTest() {
    refresh_feature_list_.InitWithFeatureStates(
        {{ntp_features::kCustomizeChromeRefresh, refresh_enabled()},
         // Shows the Cards section without a signed-in account (and not
         // replaced by widgets) so that its toggle row is covered.
         {ntp_features::kNtpTabGroupsModule, true},
         {ntp_features::kNtpModuleSignInRequirement, true},
         {ntp_features::kNtpWidgetPlatform, false}});
  }

  void SetUpOnMainThread() override {
    CustomizeChromeSidePanelAndroidBrowserTest::SetUpOnMainThread();
    // Pins the font scale instead of following the device's, so that the 1x
    // typography checks hold on every device.
    browser_->GetProfile()->GetPrefs()->SetDouble(
        browser_ui::prefs::kWebKitFontScaleFactor, 1.0);
  }

  bool refresh_enabled() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList refresh_feature_list_;
};

// With the refresh, the page has the colors of the AL spec in light and dark
// mode. In dark mode, they differ from the native side panel container
// (side_panel_container_bg_color.xml). Without it, the page keeps the side
// panel's content and card colors and the separators. Toggle rows also follow
// the AL refresh typography when enabled.
IN_PROC_BROWSER_TEST_P(CustomizeChromeRefreshAndroidBrowserTest,
                       Colors_FollowRefreshSpec) {
  tabs::TabInterface* tab = OpenTabWithCustomizeChromeEntry();
  for (bool dark_mode : {false, true}) {
    SCOPED_TRACE(dark_mode ? "dark" : "light");
    // Pins the color mode instead of following the device's night mode, so
    // that the light and the dark styles are both covered on every device.
    ChromeWindowColorProviderDelegate::AttachToWindow(
        GetWindowAndroid(browser_), browser_->GetProfile(),
        /*is_incognito_window=*/false, /*is_night_mode=*/dark_mode);
    content::WebContents* contents = ShowCustomizeChromeAndWaitForWebUI(tab);
    ASSERT_EQ(dark_mode ? ui::ColorProviderKey::ColorMode::kDark
                        : ui::ColorProviderKey::ColorMode::kLight,
              contents->GetColorMode());
    // The page gets its colors from this ColorProvider, through
    // chrome://theme/colors.css.
    const ui::ColorProvider& colors = contents->GetColorProvider();

    {
      // With the refresh, the page has the background of the AL spec, and its
      // sections sit directly on it instead of in cards, on the overview page
      // and on subpages alike. Only lists sit in cards.
      SCOPED_TRACE("surfaces");
      ASSERT_NO_FATAL_FAILURE(AssertShowsNewTabPageSections(contents));
      const std::string page =
          refresh_enabled()
              ? ToCssColor(colors.GetColor(ui::kColorSysSurfaceContainerLowest))
              : ToCssColor(colors.GetColor(kColorSidePanelContentBackground));
      const std::string card =
          refresh_enabled()
              ? "rgba(0, 0, 0, 0)"
              : ToCssColor(colors.GetColor(kColorSidePanelCardBackground));
      const std::string shortcuts_list =
          refresh_enabled()
              ? ToCssColor(colors.GetColor(ui::kColorSysSurfaceContainerLow))
              : "rgba(0, 0, 0, 0)";
      EXPECT_THAT(
          EvalJsValue(contents, R"(
                  (async () => {
                    const app = document.querySelector('customize-chrome-app');
                    await app.updateComplete;
                    const root = app.shadowRoot;
                    const subpages = ['#categoriesPage', '#themesPage'].map(
                        (selector) => root.querySelector(selector));
                    await Promise.all(
                        subpages.map((subpage) => subpage.updateComplete));
                    const background = (element) =>
                        getComputedStyle(element).backgroundColor;
                    const [categoriesCard, themesCard] = subpages.map(
                        (subpage) => background(
                            subpage.shadowRoot.querySelector('.sp-card')));
                    return {
                      page: background(document.body),
                      appearanceCard:
                          background(root.querySelector('#appearance')),
                      categoriesCard,
                      themesCard,
                      shortcutsList: background(
                          root.querySelector('customize-chrome-shortcuts')),
                      shortcutsListCorners: getComputedStyle(
                          root.querySelector('customize-chrome-shortcuts'))
                              .borderRadius,
                      separator: getComputedStyle(
                          root.querySelector('.sp-cards-separator')).display,
                      prefersDark:
                          matchMedia('(prefers-color-scheme: dark)').matches,
                    };
                  })())"),
          base::test::DictionaryHasValues(
              base::DictValue()
                  .Set("page", page)
                  .Set("appearanceCard", card)
                  .Set("categoriesCard", card)
                  .Set("themesCard", card)
                  .Set("shortcutsList", shortcuts_list)
                  .Set("shortcutsListCorners",
                       refresh_enabled() ? "12px" : "0px")
                  .Set("separator", refresh_enabled() ? "none" : "block")
                  .Set("prefersDark", dark_mode)));
    }

    {
      // With the refresh, the theme card sits directly under the side panel
      // header without the "Appearance" heading, and the other section
      // headings use the text color of native Android section headers.
      SCOPED_TRACE("section_headings");
      // With the refresh, like preference_category_text_color_contained.
      const SkColor heading_color =
          refresh_enabled()
              ? colors.GetColor(ui::kColorSysOnSurfaceVariant)
              : colors.GetColor(kColorSidePanelCardPrimaryForeground);
      EXPECT_THAT(
          EvalJsValue(contents, R"(
                  (() => {
                    const root = document.querySelector('customize-chrome-app')
                                     .shadowRoot;
                    const titles = root.querySelectorAll(
                        '.section:not(#appearance) > sp-heading > ' +
                        '[slot=heading]');
                    return {
                      appearanceHeadingShown: getComputedStyle(
                          root.querySelector('#appearance > sp-heading'))
                              .display !== 'none',
                      otherHeadingColors: [...new Set([...titles].map(
                          (title) => getComputedStyle(title).color))].join(),
                    };
                  })())"),
          base::test::DictionaryHasValues(
              base::DictValue()
                  .Set("appearanceHeadingShown", !refresh_enabled())
                  .Set("otherHeadingColors", ToCssColor(heading_color))));
    }

    {
      // With the refresh, the theme snapshot caption uses
      // on-secondary-container. Without it, it uses secondary foreground.
      SCOPED_TRACE("theme_snapshot_caption");
      const SkColor caption_color =
          refresh_enabled()
              ? colors.GetColor(ui::kColorSysOnSecondaryContainer)
              : colors.GetColor(kColorSidePanelCardSecondaryForeground);
      EXPECT_EQ(ToCssColor(caption_color),
                content::EvalJs(
                    contents,
                    content::JsReplace(
                        R"(
                  (async (timeoutMs) => {
                    const deadline = performance.now() + timeoutMs;
                    let title = null;
                    while (!title && performance.now() < deadline) {
                      title = document.querySelector('customize-chrome-app')
                          ?.shadowRoot
                          ?.querySelector('customize-chrome-appearance')
                          ?.shadowRoot
                          ?.querySelector('customize-chrome-theme-snapshot')
                          ?.shadowRoot?.querySelector('.theme-title');
                      if (!title) {
                        await new Promise((resolve) => setTimeout(resolve, 50));
                      }
                    }
                    return title ? getComputedStyle(title).color : '';
                  })($1))",
                        static_cast<double>(
                            TestTimeouts::action_timeout().InMilliseconds()))));
    }

    if (!dark_mode) {
      // With the refresh, the bottom divider under the color swatches is
      // hidden while the top divider stays visible.
      SCOPED_TRACE("appearance_dividers");
      EXPECT_THAT(
          EvalJsValue(contents, R"(
                  (async () => {
                    const appearance =
                        document.querySelector('customize-chrome-app')
                            .shadowRoot.querySelector('#appearanceElement');
                    await appearance.updateComplete;
                    const [top, bottom] =
                        appearance.shadowRoot.querySelectorAll('.sp-hr');
                    // Clear [hidden] so the check reflects the CSS rule even
                    // when no control below the swatches is shown.
                    bottom.hidden = false;
                    return {
                      top: getComputedStyle(top).display,
                      bottom: getComputedStyle(bottom).display,
                    };
                  })())"),
          base::test::DictionaryHasValues(
              base::DictValue()
                  .Set("top", "block")
                  .Set("bottom", refresh_enabled() ? "none" : "block")));
    }

    if (!dark_mode) {
      // With the refresh, toggle row titles use Clank's TextLarge and the
      // Cards row's description uses TextMedium; without it, they keep default
      // styles. cards_test.ts covers the Cards item labels on desktop.
      // "Follow device colors" is also clickable as a whole only with the
      // refresh, which hides its title from screen readers. appearance_test.ts
      // covers the clicks.
      SCOPED_TRACE("toggle_rows");
      const std::string title =
          refresh_enabled() ? "16px 400 24px" : "12px 500 16px";
      const std::string themes_title =
          refresh_enabled() ? "16px 400 24px" : "12px 400 16px";
      const std::string cards_description =
          refresh_enabled() ? "14px 400 20px" : "12px 400 16px";
      EXPECT_THAT(EvalJsValue(contents, R"(
              (async () => {
                const root =
                    document.querySelector('customize-chrome-app').shadowRoot;
                const font = (el) => {
                  const s = getComputedStyle(el);
                  return `${s.fontSize} ${s.fontWeight} ${s.lineHeight}`;
                };
                const cards = root.querySelector('customize-chrome-cards');
                await cards.updateComplete;
                const cardsLabel =
                    cards.shadowRoot.querySelector('#showToggleTitle');
                await cardsLabel.updateComplete;
                const followThemeTitle =
                    root.querySelector('customize-chrome-appearance')
                        .shadowRoot.querySelector('#followThemeToggleTitle');
                return {
                  appearance: font(followThemeTitle),
                  followThemeRowClickable:
                      followThemeTitle.ariaHidden === 'true',
                  shortcuts: font(
                      root.querySelector('customize-chrome-shortcuts')
                          .shadowRoot.querySelector('#showTitle')),
                  cardsTitle: font(
                      cardsLabel.shadowRoot.querySelector('#label')),
                  cardsDescription: font(
                      cardsLabel.shadowRoot.querySelector('#labelDescription')),
                  themes: font(root.querySelector('#themesPage')
                      .shadowRoot.querySelector('#refreshDailyToggleTitle')),
                };
              })())"),
                  base::test::DictionaryHasValues(
                      base::DictValue()
                          .Set("appearance", title)
                          .Set("followThemeRowClickable", refresh_enabled())
                          .Set("shortcuts", title)
                          .Set("cardsTitle", title)
                          .Set("cardsDescription", cards_description)
                          .Set("themes", themes_title)));
    }

    // Closes Customize Chrome, so that it opens again in the next color mode.
    // An open page would only switch after refetching its colors
    // asynchronously, while a new one has them once it has loaded.
    content::WebContentsDestroyedWatcher destroyed(contents);
    side_panel_ui_->Close(SidePanelEntryHideReason::kSidePanelClosed,
                          /*suppress_animations=*/true);
    ASSERT_EQ(nullptr,
              GetCustomizeChromeController(tab)->GetWebContentsForTesting());
    destroyed.Wait();
    ASSERT_NO_FATAL_FAILURE(WaitUntilCustomizeChromeClosed(side_panel_ui_));
  }
}

INSTANTIATE_TEST_SUITE_P(All,
                         CustomizeChromeRefreshAndroidBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "Enabled" : "Disabled";
                         });

// Starts with unscaled text. Runs with the refresh only, like the base fixture:
// its CSS applies under the same attribute as the colors, whose test covers the
// page without the refresh. Shows the Cards section with the Tab Groups card.
class CustomizeChromeRefreshFontScaleAndroidBrowserTest
    : public CustomizeChromeSidePanelAndroidBrowserTest {
 protected:
  CustomizeChromeRefreshFontScaleAndroidBrowserTest() {
    cards_feature_list_.InitWithFeatureStates(
        {{ntp_features::kNtpTabGroupsModule, true},
         // Shows cards without a signed-in account.
         {ntp_features::kNtpModuleSignInRequirement, true},
         // Would replace the cards with widgets.
         {ntp_features::kNtpWidgetPlatform, false}});
  }

  void SetUpOnMainThread() override {
    CustomizeChromeSidePanelAndroidBrowserTest::SetUpOnMainThread();
    // Pins the font scale instead of following the device's, so that the
    // checks at 1x and 2x hold on every device.
    browser_->GetProfile()->GetPrefs()->SetDouble(
        browser_ui::prefs::kWebKitFontScaleFactor, 1.0);
  }

  // Scales the text of `contents` through the pref behind Android's font size
  // setting, and waits until the Shortcuts section heading has scaled.
  void SetFontScaleAndWait(content::WebContents* contents, double scale) {
    browser_->GetProfile()->GetPrefs()->SetDouble(
        browser_ui::prefs::kWebKitFontScaleFactor, scale);
    contents->NotifyPreferencesChanged();
    // The heading has a line height of 20px at 1x.
    const std::string line_height = base::StringPrintf("%gpx", 20 * scale);
    ASSERT_EQ(line_height,
              content::EvalJs(
                  contents,
                  content::JsReplace(
                      R"(
        (async () => {
          const title = document.querySelector('customize-chrome-app')
              .shadowRoot.querySelector('#shortcuts > sp-heading > h2');
          const deadline = performance.now() + $2;
          while (getComputedStyle(title).lineHeight !== $1 &&
                 performance.now() < deadline) {
            await new Promise((resolve) => setTimeout(resolve, 50));
          }
          return getComputedStyle(title).lineHeight;
        })())",
                      line_height,
                      static_cast<double>(
                          TestTimeouts::action_timeout().InMilliseconds()))))
        << "The text did not scale.";
  }

 private:
  base::test::ScopedFeatureList cards_feature_list_;
};

// With the refresh, the page lays out like native Android settings, also with
// scaled text.
IN_PROC_BROWSER_TEST_F(CustomizeChromeRefreshFontScaleAndroidBrowserTest,
                       Layout_MatchesNativeSettings) {
  content::WebContents* contents =
      ShowCustomizeChromeAndWaitForWebUI(OpenTabWithCustomizeChromeEntry());
  ASSERT_NO_FATAL_FAILURE(WaitUntilCustomizeChromeLaidOut(contents));
  ASSERT_NO_FATAL_FAILURE(AssertShowsNewTabPageSections(contents));
  // A title too long for one line wraps, also with scaled text.
  const base::DictValue wraps =
      base::DictValue().Set("wraps", true).Set("fits", true);

  // Returns, for each overview section heading, how far its title is inset
  // from its padding, the space below it, its height, and whether its title
  // fits inside it.
  static constexpr char kGetSectionHeadingsJs[] = R"(
      [...document.querySelector('customize-chrome-app').shadowRoot
           .querySelectorAll('.section:not(#appearance) > sp-heading')]
          .map((heading) => {
            const rect = heading.getBoundingClientRect();
            const title =
                heading.querySelector('[slot=heading]').getBoundingClientRect();
            return {
              titleInset: Math.round(title.left - rect.left -
                                     parseFloat(getComputedStyle(heading)
                                                    .paddingLeft)),
              spaceBelow: Math.round(
                  heading.nextElementSibling.getBoundingClientRect().top -
                  rect.bottom),
              height: Math.round(rect.height),
              titleFits: title.top >= rect.top && title.bottom <= rect.bottom,
            };
          }))";

  {
    // Section headings are separated from the list below them, and long titles
    // wrap instead of being cut off.
    SCOPED_TRACE("section_headings_1x");
    const base::Value headings = EvalJsValue(contents, kGetSectionHeadingsJs);
    ASSERT_TRUE(headings.is_list() && !headings.GetList().empty()) << headings;
    EXPECT_THAT(headings.GetList(),
                testing::Each(base::test::DictionaryHasValues(
                    base::DictValue()
                        .Set("titleInset", 0)
                        .Set("spaceBelow", 8)
                        .Set("height", 36)
                        .Set("titleFits", true))));
    EXPECT_THAT(GetLongTitleLayout(contents, {"#shortcuts > sp-heading > h2"},
                                   "sp-heading"),
                base::test::DictionaryHasValues(wraps.Clone()));
  }

  {
    // Switches and radio buttons are as large as Clank's, and the switches
    // don't make their rows higher.
    SCOPED_TRACE("control_sizes");
    ASSERT_NO_FATAL_FAILURE(
        WaitForShownListItems(contents, "customize-chrome-shortcuts", 2));
    static constexpr char kGetControlSizesJs[] = R"(
        (list) => {
          const size = (element) => {
            const {width, height} = element.getBoundingClientRect();
            return `${width.toFixed(1)}x${height.toFixed(1)}`;
          };
          const root = list.shadowRoot;
          return {
            toggle: size(root.querySelector('#showToggle')),
            radio: size(root.querySelector('cr-radio-button')
                            .shadowRoot.querySelector('.disc-wrapper')),
            rowHeight: Math.round(root.querySelector('#showToggleContainer')
                                      .getBoundingClientRect().height),
          };
        })";
    EXPECT_THAT(
        EvalJsValue(
            contents,
            base::StrCat({"(", kGetControlSizesJs, ")(",
                          QueryJs({"customize-chrome-shortcuts"}), ")"})),
        base::test::DictionaryHasValues(base::DictValue()
                                            .Set("toggle", "41.6x25.6")
                                            .Set("radio", "20.0x20.0")
                                            .Set("rowHeight", 56)));
  }

  ASSERT_NO_FATAL_FAILURE(SetFontScaleAndWait(contents, 2.0));

  {
    // Section headings grow with scaled text instead of cutting it off.
    SCOPED_TRACE("section_headings_2x");
    const base::Value headings = EvalJsValue(contents, kGetSectionHeadingsJs);
    ASSERT_TRUE(headings.is_list() && !headings.GetList().empty()) << headings;
    EXPECT_THAT(headings.GetList(),
                testing::Each(base::test::DictionaryHasValues(
                    base::DictValue()
                        .Set("spaceBelow", 8)
                        .Set("height", 40)
                        .Set("titleFits", true))));
    EXPECT_THAT(GetLongTitleLayout(contents, {"#shortcuts > sp-heading > h2"},
                                   "sp-heading"),
                base::test::DictionaryHasValues(wraps.Clone()));
  }

  // With the refresh, toggle rows are Clank list items: surface-container-low
  // containers with rounded corners that line up with the controls around
  // them, where a long title wraps 16px away from the centered toggle.
  const std::string container = ToCssColor(
      contents->GetColorProvider().GetColor(ui::kColorSysSurfaceContainerLow));
  const base::DictValue wraps_next_to_toggle =
      wraps.Clone().Set("toggleCentered", true).Set("toggleGap", 16);

  {
    SCOPED_TRACE("follow_device_colors_row");
    // Shows the row, which needs an OS accent color that test devices may lack.
    ASSERT_TRUE(content::ExecJs(
        contents,
        QueryJs({"customize-chrome-appearance", "#followThemeToggle"}) +
            ".hidden = false"));
    const base::Value rows = DescribeRows(
        contents, {"customize-chrome-appearance"}, "#followThemeToggle",
        {"customize-chrome-appearance", "customize-color-scheme-mode"});
    ASSERT_TRUE(rows.is_list()) << rows;
    EXPECT_THAT(rows.GetList(),
                testing::ElementsAre(base::test::DictionaryHasValues(
                    base::DictValue()
                        .Set("background", container)
                        .Set("corners", "16px")
                        .Set("paddingBlock", "16px 16px")
                        .Set("linedUp", true))));
    EXPECT_THAT(GetLongTitleLayout(
                    contents,
                    {"customize-chrome-appearance", "#followThemeToggleTitle"},
                    "#followThemeToggle"),
                base::test::DictionaryHasValues(wraps_next_to_toggle.Clone()));
  }

  {
    SCOPED_TRACE("shortcuts_toggle_2x");
    EXPECT_THAT(GetLongTitleLayout(contents,
                                   {"customize-chrome-shortcuts", "#showTitle"},
                                   "#showToggleContainer"),
                base::test::DictionaryHasValues(wraps_next_to_toggle.Clone()));
  }

  // A list sits in one card that lines up with the controls above it, with an
  // inset divider below its toggle row.
  const base::DictValue list_card = base::DictValue()
                                        .Set("background", container)
                                        .Set("corners", "12px")
                                        .Set("overflow", "clip")
                                        .Set("linedUp", true)
                                        .Set("dividerHeight", 1)
                                        .Set("contentInset", true);

  {
    SCOPED_TRACE("shortcuts_list");
    // The options show once the page has the settings from the browser.
    ASSERT_NO_FATAL_FAILURE(
        WaitForShownListItems(contents, "customize-chrome-shortcuts", 2));
    EXPECT_THAT(DescribeListCard(contents, "customize-chrome-shortcuts"),
                base::test::DictionaryHasValues(
                    list_card.Clone().Set("rowPaddings", "16px,12px,12px")));
  }

  {
    SCOPED_TRACE("cards_list");
    ASSERT_NO_FATAL_FAILURE(
        WaitForShownListItems(contents, "customize-chrome-cards", 1));
    EXPECT_THAT(DescribeListCard(contents, "customize-chrome-cards"),
                base::test::DictionaryHasValues(
                    list_card.Clone().Set("rowPaddings", "16px,16px")));
    EXPECT_THAT(GetLongTitleLayout(
                    contents, {"customize-chrome-cards", "#showToggleTitle"},
                    "#showToggleContainer"),
                base::test::DictionaryHasValues(wraps_next_to_toggle.Clone()));
    EXPECT_THAT(
        GetLongTitleLayout(
            contents, {"customize-chrome-cards", ".card .card-label"}, ".card"),
        base::test::DictionaryHasValues(wraps.Clone()));

    // Rows with a description. cards_test.ts covers which rows these are.
    EXPECT_EQ("12px,12px",
              content::EvalJs(
                  contents,
                  base::StrCat({"[...", QueryJs({"customize-chrome-cards"}), R"(
                .shadowRoot.querySelectorAll('#showToggleContainer, .card')]
                    .map((row) => {
                      row.toggleAttribute('has-description', true);
                      const padding = getComputedStyle(row).paddingBlock;
                      row.toggleAttribute('has-description', false);
                      return padding;
                    }).join())"})));

    // Without cards to show, the divider hides too.
    browser_->GetProfile()->GetPrefs()->SetList(
        prefs::kNtpHiddenModules,
        base::ListValue().Append(ntp_modules::kTabGroupsModuleId));
    ASSERT_NO_FATAL_FAILURE(
        WaitForShownListItems(contents, "customize-chrome-cards", 0));
    EXPECT_THAT(
        DescribeListCard(contents, "customize-chrome-cards"),
        base::test::DictionaryHasValues(list_card.Clone()
                                            .Set("dividerHeight", 0)
                                            .Set("rowPaddings", "16px")));
  }

  {
    // Runs last, since it leaves the overview page.
    SCOPED_TRACE("refresh_daily_row");
    // Opens the themes subpage as selecting a collection does.
    ASSERT_TRUE(content::ExecJs(contents, R"(
        (async () => {
          const app = document.querySelector('customize-chrome-app');
          app.shadowRoot.querySelector('#categoriesPage')
              .dispatchEvent(new CustomEvent('collection-select', {
                detail: {
                  id: 'test',
                  label: 'Test',
                  previewImageUrl: 'https://test.jpg',
                  imageVerified: false,
                },
              }));
          await app.updateComplete;
          await app.shadowRoot.querySelector('#themesPage').updateComplete;
        })())"));
    const base::Value rows =
        DescribeRows(contents, {"#themesPage"}, "#refreshDailyToggleContainer",
                     {"#themesPage", "cr-grid"});
    ASSERT_TRUE(rows.is_list()) << rows;
    EXPECT_THAT(rows.GetList(),
                testing::ElementsAre(base::test::DictionaryHasValues(
                    base::DictValue()
                        .Set("background", container)
                        .Set("corners", "12px")
                        .Set("paddingBlock", "16px 16px")
                        .Set("linedUp", true))));
    EXPECT_THAT(GetLongTitleLayout(contents,
                                   {"#themesPage", "#refreshDailyToggleTitle"},
                                   "#refreshDailyToggleContainer"),
                base::test::DictionaryHasValues(wraps_next_to_toggle.Clone()));
  }
}
