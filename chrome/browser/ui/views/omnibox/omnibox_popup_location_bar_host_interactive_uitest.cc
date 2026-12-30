// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/omnibox_popup_location_bar_host.h"

#include <memory>
#include <ostream>
#include <string>
#include <vector>

#include "base/base64.h"
#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/numerics/safe_conversions.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_timeouts.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/omnibox/omnibox_tab_helper.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/browser/ui/views/interaction/browser_elements_views.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_full_popup_webui_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_aim_presenter.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_host.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_view_full_webui.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_base_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_view_views.h"
#include "chrome/browser/ui/views/tabs/dragging/tab_drag_controller.h"
#include "chrome/browser/ui/views/toolbar/reload_button.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_handler.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "components/omnibox/common/omnibox_features.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/omnibox_proto/aim_eligibility_response.pb.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/test/ui_controls.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/gfx/range/range.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/test/views_test_utils.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

#if BUILDFLAG(IS_LINUX)
#include "ui/views/widget/desktop_aura/desktop_window_tree_host_platform.h"
#endif

#if defined(USE_AURA)
#include "ui/aura/window.h"
#include "ui/aura/window_targeter.h"
#include "ui/wm/core/window_util.h"
#endif

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "base/memory/raw_ref.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/immersive/immersive_mode_controller.h"
#include "chrome/browser/ui/status_bubble.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_location_bar_host_interactive_uitest_mac.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"
#include "ui/base/mojom/menu_source_type.mojom-shared.h"
#endif

namespace {

// Defines `sb` (<omnibox-popup-searchbox>), `wrapper` (the unbounded
// #inputWrapper),
// `crInput` and `input` (the native <input>) for scripts run in the popup
// WebContents. Scripts passed through `content::JsReplace` must not use
// `${...}` template literals (JsReplace strips `$` + next char).
constexpr char kPrelude[] = R"(
  const sb = document.querySelector('omnibox-full-app').shadowRoot
                 .querySelector('omnibox-popup-searchbox');
  const wrapper = sb.shadowRoot.querySelector('#inputWrapper');
  const crInput = sb.shadowRoot.querySelector('#input');
  const input = crInput.inputElement;
)";

constexpr char kDropdownOpen[] =
    "sb.dropdownIsVisible && wrapper.matches(':unbounded')";
constexpr char kDropdownClosed[] =
    "!sb.dropdownIsVisible && !wrapper.matches(':unbounded')";
// The native <input> is the focused element of a focused document.
constexpr char kInputFocused[] =
    "document.hasFocus() && sb.shadowRoot.activeElement === crInput && "
    "crInput.shadowRoot.activeElement === input";

// Whether `views::Widget::Deactivate()` can deactivate the browser window.
// `NativeWidgetMac::Deactivate()` is not implemented, and Wayland doesn't let
// a client deactivate its own window.
bool CanDeactivateWidget() {
#if BUILDFLAG(IS_MAC)
  return false;
#elif BUILDFLAG(IS_OZONE)
  return !ui::OzonePlatform::RunningOnWaylandForTest();
#else
  return true;
#endif
}

// Counts the autocomplete queries started while alive.
class AutocompleteStartCounter : public AutocompleteController::Observer {
 public:
  explicit AutocompleteStartCounter(AutocompleteController* controller) {
    observation_.Observe(controller);
  }

  int count() const { return count_; }

  // AutocompleteController::Observer:
  void OnStart(AutocompleteController* controller,
               const AutocompleteInput& input) override {
    ++count_;
  }

 private:
  int count_ = 0;
  base::ScopedObservation<AutocompleteController,
                          AutocompleteController::Observer>
      observation_{this};
};

// Records omnibox focus state and popup state changes while alive.
class OmniboxStateRecorder : public OmniboxTabHelper::Observer {
 public:
  OmniboxStateRecorder(content::WebContents* tab,
                       OmniboxPopupStateManager* popup_state_manager) {
    observation_.Observe(OmniboxTabHelper::FromWebContents(tab));
    subscription_ = popup_state_manager->AddPopupStateChangedCallback(
        base::BindLambdaForTesting(
            [this](OmniboxPopupState old_state, OmniboxPopupState new_state) {
              popup_states_.push_back(new_state);
            }));
  }

  const std::vector<OmniboxFocusState>& focus_states() const {
    return focus_states_;
  }
  const std::vector<OmniboxPopupState>& popup_states() const {
    return popup_states_;
  }

  // OmniboxTabHelper::Observer:
  void OnOmniboxInputStateChanged() override {}
  void OnOmniboxInputInProgress(bool in_progress) override {}
  void OnOmniboxFocusChanged(OmniboxFocusState state,
                             OmniboxFocusChangeReason reason) override {
    focus_states_.push_back(state);
  }
  void OnOmniboxPopupVisibilityChanged(bool popup_is_open) override {}

 private:
  std::vector<OmniboxFocusState> focus_states_;
  std::vector<OmniboxPopupState> popup_states_;
  base::ScopedObservation<OmniboxTabHelper, OmniboxTabHelper::Observer>
      observation_{this};
  base::CallbackListSubscription subscription_;
};

#if BUILDFLAG(IS_MAC)
// Records Views focus transitions while alive.
class FocusChangeRecorder : public views::FocusChangeListener {
 public:
  struct Change {
    std::string before_class;
    std::string now_class;
    views::FocusManager::FocusChangeReason reason;
  };

  explicit FocusChangeRecorder(views::FocusManager& focus_manager)
      : focus_manager_(focus_manager) {
    observation_.Observe(&focus_manager);
  }

  const std::vector<Change>& changes() const { return changes_; }

  // views::FocusChangeListener:
  void OnWillChangeFocus(views::View* focused_before,
                         views::View* focused_now) override {}
  void OnDidChangeFocus(views::View* focused_before,
                        views::View* focused_now) override {
    changes_.push_back(
        {std::string(focused_before ? focused_before->GetClassName() : "null"),
         std::string(focused_now ? focused_now->GetClassName() : "null"),
         focus_manager_->focus_change_reason()});
  }

 private:
  const raw_ref<views::FocusManager> focus_manager_;
  std::vector<Change> changes_;
  base::ScopedObservation<views::FocusManager, views::FocusChangeListener>
      observation_{this};
};

void PrintTo(const FocusChangeRecorder::Change& change, std::ostream* os) {
  *os << change.before_class << " -> " << change.now_class
      << " (reason=" << static_cast<int>(change.reason) << ")";
}
#endif  // BUILDFLAG(IS_MAC)

}  // namespace

class OmniboxPopupLocationBarHostTest : public InProcessBrowserTest {
 public:
  OmniboxPopupLocationBarHostTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{omnibox::internal::kWebUIOmniboxFullPopup,
          {{"Omnibox_HostUnboundedInLocationBar", "true"}}},
         {omnibox::internal::kWebUIOmniboxPopup, {}},
         {omnibox::internal::kWebUIOmniboxAimPopup, {}},
         {omnibox::kOmniboxFullWebUIEvictOnHide, {}},
         {omnibox::kOmniboxFullWebUIDetachWebContentsOnHide, {}}},
        {omnibox::kOmniboxAimPopupRequireEligibility,
         // Avoid macOS menu bar NSStatusItem setup stalling
         // PreRunTestOnMainThread.
         omnibox::kOmniboxEverywhere,
         // These tests exercise the popup hosted in the Views
         // LocationBarView, which the WebUI toolbar and WebUI
         // location bar replace.
         features::kWebUILocationBar, features::kWebUIToolbar});
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  void TearDownOnMainThread() override {
    // Widgets must close before the browser process tears down.
    other_widget_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

 protected:
  BrowserView* browser_view() {
    return BrowserView::GetBrowserViewForBrowser(browser());
  }
  LocationBarView* location_bar() {
    return browser_view()->toolbar()->location_bar_view();
  }
  OmniboxViewViews* omnibox_view() { return location_bar()->omnibox_view(); }
  OmniboxController* controller() {
    return location_bar()->GetOmniboxController();
  }
  OmniboxEditModel* edit_model() { return controller()->edit_model(); }
  OmniboxPopupState popup_state() {
    return controller()->popup_state_manager()->popup_state();
  }
  OmniboxPopupViewFullWebUI* popup_view() {
    return static_cast<OmniboxPopupViewFullWebUI*>(
        location_bar()->GetOmniboxPopupView());
  }
  // The fixture's features make the popup host an
  // `OmniboxPopupLocationBarHost`.
  OmniboxPopupLocationBarHost* host() {
    return static_cast<OmniboxPopupLocationBarHost*>(
        popup_view()->popup_host());
  }
  OmniboxFullPopupWebUIContent* web_view() {
    return static_cast<OmniboxFullPopupWebUIContent*>(
        popup_view()->popup_host()->GetWebUIContent());
  }
  // The popup's WebContents, even while it is detached from `web_view()`.
  content::WebContents* popup_contents() {
    return web_view() ? web_view()->GetWrappedWebContents() : nullptr;
  }
  content::WebContents* active_tab() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  void NavigateTo(const std::string& path) {
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), embedded_test_server()->GetURL(path)));
  }

  // Runs `body` (with `kPrelude` in scope) as an async function in the popup.
  content::EvalJsResult Eval(const std::string& body) {
    return content::EvalJs(
        popup_contents(),
        "(async () => {" + std::string(kPrelude) + body + "})()");
  }

  // Waits up to `TestTimeouts::action_timeout()` for the JS `condition` to
  // hold.
  [[nodiscard]] bool WaitForJs(const std::string& condition) {
    const std::string timeout_ms =
        base::NumberToString(TestTimeouts::action_timeout().InMilliseconds());
    const content::EvalJsResult result =
        Eval("const deadline = Date.now() + " + timeout_ms + "; while (!(" +
             condition +
             ")) {"
             "  if (Date.now() > deadline) { return false; }"
             "  await new Promise(r => setTimeout(r, 10));"
             "} return true;");
    if (result != true) {
      ADD_FAILURE() << "Failed waiting for: " << condition << ": " << result;
      return false;
    }
    return true;
  }

  [[nodiscard]] bool WaitForInputValue(const std::string& value) {
    return WaitForJs(content::JsReplace("input.value === $1", value));
  }

  // Waits until `contents` finishes loading, binds its popup handler, and
  // renders the searchbox input.
  void WaitForPopupPageReady(content::WebContents* contents) {
    EXPECT_TRUE(content::WaitForLoadStop(contents));
    EXPECT_TRUE(base::test::RunUntil([&] {
      return static_cast<OmniboxPopupView*>(popup_view())
          ->IsPopupHandlerReady();
    }));
    EXPECT_EQ(true, content::EvalJs(contents, R"((async () => {
      await customElements.whenDefined('omnibox-full-app');
      await customElements.whenDefined('omnibox-popup-searchbox');
      const ready = () => {
        const app = document.querySelector('omnibox-full-app');
        const sb = app && app.shadowRoot &&
            app.shadowRoot.querySelector('omnibox-popup-searchbox');
        return sb && sb.shadowRoot && sb.shadowRoot.querySelector('#input');
      };
      while (!ready()) {
        await new Promise(r => setTimeout(r, 10));
      }
      return true;
    })())"));
  }

  // Focuses the omnibox and waits until the embedded WebUI is bound, its input
  // is focused and it shows the native omnibox text.
  content::WebContents* FocusAndWaitForPopup() {
    chrome::FocusLocationBar(browser());
    EXPECT_TRUE(base::test::RunUntil(
        [&] { return popup_view()->IsOpen() && popup_contents(); }));
    content::WebContents* contents = popup_contents();
    if (!contents) {
      ADD_FAILURE() << "No popup WebContents";
      return nullptr;
    }
    WaitForPopupPageReady(contents);
    EXPECT_TRUE(WaitForJs(content::JsReplace(
        "sb.shadowRoot.activeElement === crInput && input.value === $1",
        base::UTF16ToUTF8(omnibox_view()->GetText()))));
    return contents;
  }

  // Types `text` into the WebUI input and waits for the dropdown and for the
  // edit model to receive the text.
  void TypeAndWaitForDropdown(const std::string& text) {
    // Window deactivation (see `ActivateBrowserWindow()`) can dismiss the
    // dropdown, so this types again until the dropdown opens.
    const std::string script = std::string(R"(
      input.focus();
      input.value = $1;
      input.setSelectionRange(input.value.length, input.value.length);
      input.dispatchEvent(new InputEvent('input', {
        data: $1, inputType: 'insertText', bubbles: true, composed: true}));
      const start = Date.now();
      while (!()") + kDropdownOpen +
                               R"()) {
        if (Date.now() - start > 3000) {
          return false;
        }
        await new Promise(r => setTimeout(r, 10));
      }
      return true;)";
    bool open = false;
    for (int i = 0; i < 3 && !open; ++i) {
      ASSERT_TRUE(ActivateBrowserWindow());
      open = Eval(content::JsReplace(script, text)) == true;
    }
    ASSERT_TRUE(open) << "The dropdown didn't open for: " << text;
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return edit_model()->user_text() == base::UTF8ToUTF16(text); }));
    // Wait for async autocomplete providers to finish so a late result cannot
    // reopen the dropdown or reset selection while the test acts.
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return controller()->autocomplete_controller()->done(); }));
    ASSERT_EQ(true, Eval("return true;"));
  }

  // Presses Escape as a user does, and counts the dismissal requests of the
  // unbounded window in `window.escapeDismissals`.
  void PressEscape() {
    ASSERT_EQ(true, Eval(R"(
      if (window.escapeDismissals === undefined) {
        window.escapeDismissals = 0;
        wrapper.addEventListener('beforetoggle', e => {
          if (e.cancelable) {
            ++window.escapeDismissals;
          }
        });
      }
      return true;)"));
    PressKey(ui::DomKey::ESCAPE, ui::DomCode::ESCAPE, ui::VKEY_ESCAPE);
  }

  // Sends a trusted key press to the popup WebContents.
  void PressKey(ui::DomKey key,
                ui::DomCode code,
                ui::KeyboardCode key_code,
                bool shift = false) {
    content::SimulateKeyPress(popup_contents(), key, code, key_code,
                              /*control=*/false, shift, /*alt=*/false,
                              /*command=*/false);
  }

  [[nodiscard]] bool WaitForPopupClosed() {
    return base::test::RunUntil([&] { return !popup_view()->IsOpen(); });
  }

  // Opens `path` from the omnibox, which closes the popup, then waits for the
  // hidden content to detach its WebContents.
  void NavigateFromOmniboxAndWaitForDetach(const std::string& path) {
    const GURL target = embedded_test_server()->GetURL(path);
    TypeAndWaitForDropdown(target.spec());
    content::TestNavigationObserver observer(active_tab());
    PressKey(ui::DomKey::ENTER, ui::DomCode::ENTER, ui::VKEY_RETURN);
    observer.Wait();
    ASSERT_EQ(target, active_tab()->GetLastCommittedURL());
    ASSERT_TRUE(WaitForPopupClosed());
    ASSERT_TRUE(
        base::test::RunUntil([&] { return !web_view()->web_contents(); }));
  }

  // Waits until the browser window is active. These tests need an active
  // window, which is why they're interactive_ui_tests (run one at a time), but
  // the window can still lose activation, e.g. after `Widget::Deactivate()`.
  // While the browser widget is inactive,
  // `views::FocusManager::SetFocusedView()` only stores the view and activates
  // the widget, so a views focus change the test makes (such as focusing the
  // omnibox WebView) doesn't happen until the window is active again. Call this
  // right before a views focus change, with no message loop pump in between: a
  // deactivation can then only be observed after the focus change ran.
  [[nodiscard]] bool ActivateBrowserWindow() {
    views::Widget* widget = browser_view()->GetWidget();
    // `BringBrowserWindowToFront()` returns on the activation, after which the
    // same batch of X events may already have deactivated the window again.
    for (int i = 0; i < 5 && !widget->IsActive(); ++i) {
      if (!ui_test_utils::BringBrowserWindowToFront(browser())) {
        return false;
      }
    }
    return widget->IsActive();
  }

  // Takes activation from the browser window by showing and activating an
  // in-process top-level widget at `bounds` (kept in `other_widget_`).
  [[nodiscard]] bool DeactivateBrowserWindowWithWidget(
      const gfx::Rect& bounds) {
    views::Widget* widget = browser_view()->GetWidget();
    other_widget_ = std::make_unique<views::Widget>();
    views::Widget::InitParams params(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET,
        views::Widget::InitParams::TYPE_WINDOW);
    params.bounds = bounds;
    other_widget_->Init(std::move(params));
    other_widget_->Show();
    other_widget_->Activate();
    return base::test::RunUntil([&] { return !widget->IsActive(); });
  }

  // Takes activation from the browser window, with `Widget::Deactivate()` or,
  // where that can't work, another top-level widget kept in `other_widget_`.
  [[nodiscard]] bool DeactivateBrowserWindow() {
    if (!CanDeactivateWidget()) {
      return DeactivateBrowserWindowWithWidget(gfx::Rect(0, 0, 200, 200));
    }
    views::Widget* widget = browser_view()->GetWidget();
    widget->Deactivate();
    return base::test::RunUntil([&] { return !widget->IsActive(); });
  }

  // Lets the tasks the host posts on an activation change run.
  void RunPostedActivationTasks() {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), TestTimeouts::tiny_timeout());
    run_loop.Run();
  }

#if BUILDFLAG(IS_LINUX)
  // Returns the browser window's host, whose `OnActivationChanged()` simulates
  // the platform (de)activating the window, synchronously and without the
  // window manager.
  views::DesktopWindowTreeHostPlatform* GetBrowserWindowTreeHost() {
    return static_cast<views::DesktopWindowTreeHostPlatform*>(
        browser_view()->GetWidget()->GetNativeWindow()->GetHost());
  }
#endif  // BUILDFLAG(IS_LINUX)

  std::unique_ptr<views::Widget> other_widget_;

  // Waits until the omnibox is focused everywhere: the edit model, views focus
  // (in the content), and the WebUI input in the DOM.
  [[nodiscard]] bool WaitForOmniboxRefocused() {
    views::FocusManager* focus_manager = browser_view()->GetFocusManager();
    if (!base::test::RunUntil([&] {
          return edit_model()->has_focus() &&
                 web_view()->Contains(focus_manager->GetFocusedView());
        })) {
      ADD_FAILURE() << "Omnibox not refocused: has_focus="
                    << edit_model()->has_focus() << ", focused view="
                    << (focus_manager->GetFocusedView()
                            ? focus_manager->GetFocusedView()->GetClassName()
                            : "null");
      return false;
    }
    return WaitForJs(kInputFocused);
  }

  // Moves focus to the active tab's contents, as clicking the page does.
  void BlurToWebContents() {
    ASSERT_TRUE(ActivateBrowserWindow());
    browser_view()->GetActiveContentsWebView()->RequestFocus();
    active_tab()->Focus();
  }

  [[nodiscard]] testing::AssertionResult ClickView(views::View* view) {
    gfx::NativeWindow window =
        view->GetWidget() ? view->GetWidget()->GetNativeWindow()
                          : browser_view()->GetWidget()->GetNativeWindow();
    const gfx::Point center = ui_test_utils::GetCenterInScreenCoordinates(view);
    if (!ui_test_utils::SendMouseMoveSync(center, window) ||
        !ui_test_utils::SendMouseEventsSync(ui_controls::LEFT,
                                            ui_controls::DOWN, window) ||
        !ui_test_utils::SendMouseEventsSync(ui_controls::LEFT, ui_controls::UP,
                                            window)) {
      return testing::AssertionFailure()
             << "Failed to click " << view->GetClassName();
    }
    return testing::AssertionSuccess();
  }

  // Starts dragging `active_index` onto `other_index` past the drag threshold
  // and waits for `TabDragController::IsActive()`.
  [[nodiscard]] testing::AssertionResult StartActiveTabDragLeft(
      int active_index,
      int other_index,
      gfx::Point* return_point,
      gfx::NativeWindow* drag_window) {
    TabStripModel* tab_strip_model = browser()->GetTabStripModel();
    views::View* other_tab_view =
        browser_view()->tab_strip_view()->GetTabAnchorView(
            tab_strip_model->GetTabAtIndex(other_index)->GetHandle());
    views::View* active_tab_view =
        browser_view()->tab_strip_view()->GetTabAnchorView(
            tab_strip_model->GetTabAtIndex(active_index)->GetHandle());
    if (!other_tab_view || !active_tab_view) {
      return testing::AssertionFailure() << "Missing tab anchor view";
    }
    *drag_window = active_tab_view->GetWidget()->GetNativeWindow();
    *return_point =
        ui_test_utils::GetCenterInScreenCoordinates(active_tab_view);
    const gfx::Point mid =
        ui_test_utils::GetCenterInScreenCoordinates(other_tab_view);

    if (!ui_test_utils::SendMouseMoveSync(*return_point, *drag_window) ||
        !ui_test_utils::SendMouseEventsSync(ui_controls::LEFT,
                                            ui_controls::DOWN, *drag_window) ||
        !ui_test_utils::SendMouseMoveSync(
            gfx::Point(return_point->x() - 30, return_point->y()),
            *drag_window) ||
        !ui_test_utils::SendMouseMoveSync(mid, *drag_window)) {
      return testing::AssertionFailure()
             << "Failed sending tab drag mouse events";
    }
    if (!base::test::RunUntil([] { return TabDragController::IsActive(); })) {
      return testing::AssertionFailure()
             << "TabDragController did not become active";
    }
    return testing::AssertionSuccess();
  }

  // Drops the dragged tab back at `return_point` and waits for drag teardown.
  [[nodiscard]] testing::AssertionResult FinishActiveTabDrag(
      const gfx::Point& return_point,
      gfx::NativeWindow drag_window) {
    if (!ui_test_utils::SendMouseMoveSync(return_point, drag_window) ||
        !ui_test_utils::SendMouseEventsSync(ui_controls::LEFT, ui_controls::UP,
                                            drag_window)) {
      return testing::AssertionFailure()
             << "Failed finishing tab drag mouse events";
    }
    if (!base::test::RunUntil([] { return !TabDragController::IsActive(); })) {
      return testing::AssertionFailure()
             << "TabDragController stayed active after release";
    }
    return testing::AssertionSuccess();
  }

  [[nodiscard]] testing::AssertionResult EnableAimEligibility() {
    auto* aim_service =
        AimEligibilityServiceFactory::GetForProfile(browser()->GetProfile());
    if (!aim_service) {
      return testing::AssertionFailure() << "Missing AimEligibilityService";
    }
    omnibox::AimEligibilityResponse response;
    response.set_is_eligible(true);
    aim_service->SetEligibilityResponseForDebugging(
        base::Base64Encode(response.SerializeAsString()));
    return testing::AssertionSuccess();
  }

#if BUILDFLAG(IS_MAC)
  void EnterImmersiveFullscreen() {
    ui_test_utils::ToggleFullscreenModeAndWait(browser());
    ASSERT_TRUE(base::test::RunUntil([&] {
      return browser_view()->IsFullscreen() &&
             ImmersiveModeController::From(browser())->IsEnabled() &&
             location_bar()->GetWidget() == browser_view()->overlay_widget();
    }));
    ASSERT_TRUE(ActivateBrowserWindow());
    ASSERT_TRUE(browser_view()->GetWidget()->IsActive());
    ASSERT_FALSE(location_bar()->GetWidget()->IsActive());
  }

  void ExitImmersiveFullscreen() {
    ui_test_utils::ToggleFullscreenModeAndWait(browser());
    ASSERT_TRUE(base::test::RunUntil([&] {
      return !browser_view()->IsFullscreen() &&
             location_bar()->GetWidget() == browser_view()->GetWidget();
    }));
  }

  // Shows two `ZOrderLevel::kNormal` direct child widgets of `BrowserWidget`
  // (`StatusBubble` and a non-activating page-anchored bubble) so
  // `SublevelManager` reorders siblings on `BrowserNativeWidgetWindow`.
  testing::AssertionResult TriggerNormalChildWindowOrdering() {
    for (StatusBubble* status_bubble : browser_view()->GetStatusBubbles()) {
      status_bubble->SetURL(GURL("https://example.com/status-bubble"));
    }
    auto bubble_delegate = std::make_unique<views::BubbleDialogDelegate>(
        browser_view()->GetActiveContentsWebView(),
        views::BubbleBorder::TOP_CENTER);
    bubble_delegate->SetCanActivate(false);
    auto bubble_widget = views::BubbleDialogDelegate::CreateScopedBubble(
        std::move(bubble_delegate));
    bubble_widget->Show();
    if (!base::test::RunUntil([&] { return bubble_widget->IsVisible(); })) {
      return testing::AssertionFailure()
             << "waiting for page-anchored bubble widget to become visible";
    }
    return testing::AssertionSuccess();
  }

  // Verifies plain typing reaches the hosted omnibox input and main-menu Edit
  // shortcuts (Cmd+A/C/X/Z/V) act on it rather than silently failing on the
  // browser window responder.
  testing::AssertionResult VerifyOmniboxTypingAndEditShortcutsWork() {
    if (Eval("input.focus(); input.select(); return true;") != true) {
      return testing::AssertionFailure() << "focusing omnibox input failed";
    }
    if (!ui_test_utils::SendKeyPressSync(browser(), ui::VKEY_A,
                                         /*control=*/false, /*shift=*/false,
                                         /*alt=*/false, /*command=*/false) ||
        !ui_test_utils::SendKeyPressSync(browser(), ui::VKEY_B,
                                         /*control=*/false, /*shift=*/false,
                                         /*alt=*/false, /*command=*/false)) {
      return testing::AssertionFailure() << "sending plain \"ab\" failed";
    }
    if (!WaitForInputValue("ab")) {
      return testing::AssertionFailure() << "plain typing \"ab\" failed";
    }

    if (Eval(R"(
      input.setSelectionRange(input.value.length, input.value.length);
      return true;)") != true) {
      return testing::AssertionFailure() << "clearing selection failed";
    }
    if (!ui_test_utils::SendKeyPressSync(browser(), ui::VKEY_A,
                                         /*control=*/false, /*shift=*/false,
                                         /*alt=*/false, /*command=*/true) ||
        !WaitForJs("input.selectionStart === 0 && "
                   "input.selectionEnd === input.value.length")) {
      return testing::AssertionFailure() << "Cmd+A failed";
    }

    ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
    clipboard->Clear(ui::ClipboardBuffer::kCopyPaste);
    if (!ui_test_utils::SendKeyPressSync(browser(), ui::VKEY_C,
                                         /*control=*/false, /*shift=*/false,
                                         /*alt=*/false, /*command=*/true) ||
        !base::test::RunUntil([&] {
          return ui::clipboard_test_util::ReadAsciiText(
                     clipboard, ui::ClipboardBuffer::kCopyPaste,
                     /*data_dst=*/nullptr) == "ab";
        })) {
      return testing::AssertionFailure() << "Cmd+C failed";
    }

    clipboard->Clear(ui::ClipboardBuffer::kCopyPaste);
    if (!ui_test_utils::SendKeyPressSync(browser(), ui::VKEY_X,
                                         /*control=*/false, /*shift=*/false,
                                         /*alt=*/false, /*command=*/true) ||
        !WaitForInputValue("")) {
      return testing::AssertionFailure() << "Cmd+X failed";
    }
    if (!base::test::RunUntil([&] {
          return ui::clipboard_test_util::ReadAsciiText(
                     clipboard, ui::ClipboardBuffer::kCopyPaste,
                     /*data_dst=*/nullptr) == "ab";
        })) {
      return testing::AssertionFailure() << "Cmd+X clipboard write failed";
    }

    if (!ui_test_utils::SendKeyPressSync(browser(), ui::VKEY_Z,
                                         /*control=*/false, /*shift=*/false,
                                         /*alt=*/false, /*command=*/true) ||
        !WaitForInputValue("ab")) {
      return testing::AssertionFailure() << "Cmd+Z failed";
    }

    if (Eval(R"(
      input.setSelectionRange(0, input.value.length);
      return true;)") != true ||
        !ui_test_utils::SendKeyPressSync(browser(), ui::VKEY_X,
                                         /*control=*/false, /*shift=*/false,
                                         /*alt=*/false, /*command=*/false) ||
        !WaitForInputValue("x")) {
      return testing::AssertionFailure() << "replacing input with \"x\" failed";
    }
    if (!ui_test_utils::SendKeyPressSync(browser(), ui::VKEY_V,
                                         /*control=*/false, /*shift=*/false,
                                         /*alt=*/false, /*command=*/true) ||
        !WaitForInputValue("xab")) {
      return testing::AssertionFailure() << "Cmd+V failed";
    }

    return testing::AssertionSuccess();
  }
#endif  // BUILDFLAG(IS_MAC)

 private:
  base::test::ScopedFeatureList feature_list_;
};

// The WebView is a child of (and fills) LocationBarView, paints above its
// siblings, and starts with the dropdown closed: unbounded wrapper filling the
// WebView.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       CreatesViewAndFillsLocationBar) {
  ASSERT_TRUE(omnibox::ShouldHostUnboundedOmniboxInLocationBar());
  // Stays on about:blank, which has no zero-suggest dropdown.
  content::WebContents* contents = FocusAndWaitForPopup();

  EXPECT_EQ(location_bar(), web_view()->parent());
  EXPECT_EQ(location_bar()->GetLocalBounds(), web_view()->bounds());
  EXPECT_EQ(web_view(), location_bar()->children().back());
  EXPECT_EQ(GURL(chrome::kChromeUIOmniboxPopupURL),
            contents->GetLastCommittedURL());
  EXPECT_EQ(OmniboxPopupState::kFull, popup_state());
  EXPECT_EQ(true, Eval(std::string(R"(
    const rect = wrapper.getBoundingClientRect();
    return sb.hasAttribute('unbounded-supported_') &&
           wrapper.hasAttribute('unbounded') && rect.x === 0 &&
           rect.y === 0 && rect.width === window.innerWidth &&
           rect.height === window.innerHeight && )") +
                       kDropdownClosed + ";"));
}

// The content reports itself presented once the compositor presents a frame
// after it is shown, and showing it again (as `OnFocus()` does) keeps that.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       ReportsPresentedAfterFirstFrame) {
  FocusAndWaitForPopup();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return web_view()->popup_presented_for_testing(); }));

  popup_view()->popup_host()->Show();
  EXPECT_TRUE(web_view()->popup_presented_for_testing());
}

// Typing reaches the edit model and pops the dropdown out into an unbounded
// window, while the WebView itself stays inside LocationBarView.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       TypingOpensUnboundedDropdown) {
  NavigateTo("/title1.html");
  FocusAndWaitForPopup();
  TypeAndWaitForDropdown("chrome://version");

  EXPECT_TRUE(edit_model()->user_input_in_progress());
  EXPECT_FALSE(controller()->autocomplete_controller()->result().empty());
  EXPECT_EQ(location_bar()->GetLocalBounds(), web_view()->bounds());
  EXPECT_EQ(web_view(), location_bar()->children().back());

#if defined(USE_AURA)
  aura::Window* owner =
      popup_contents()->GetRenderWidgetHostView()->GetNativeView();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !wm::GetTransientChildren(owner).empty(); }));
  aura::Window* unbounded_window = wm::GetTransientChildren(owner).back();
  EXPECT_TRUE(unbounded_window->IsVisible());
  EXPECT_GT(unbounded_window->GetBoundsInScreen().height(),
            location_bar()->GetBoundsInScreen().height());
#endif

  // Arrowing unhides the screen-reader #selectionListbox; it must not stretch
  // the unbounded wrapper (regression test for its `left: -10000px`).
  PressKey(ui::DomKey::ARROW_DOWN, ui::DomCode::ARROW_DOWN, ui::VKEY_DOWN);
  ASSERT_TRUE(WaitForJs(
      "!crInput.shadowRoot.querySelector('#selectionListbox').hidden"));
  EXPECT_EQ(true, Eval(R"(
    return wrapper.matches(':unbounded') &&
           wrapper.getBoundingClientRect().width <
               sb.getBoundingClientRect().width + 50;)"));
#if defined(USE_AURA)
  EXPECT_LT(unbounded_window->GetBoundsInScreen().width(),
            location_bar()->GetBoundsInScreen().width() + 200);
#endif
}

IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       EnterNavigatesActiveTabAndClosesPopup) {
  NavigateTo("/title1.html");
  FocusAndWaitForPopup();
  const GURL target = embedded_test_server()->GetURL("/title2.html");
  TypeAndWaitForDropdown(target.spec());

  // Opening the match closes the popup once, and nothing reopens it from
  // inside that change.
  std::vector<OmniboxPopupState> states;
  base::CallbackListSubscription subscription =
      controller()->popup_state_manager()->AddPopupStateChangedCallback(
          base::BindLambdaForTesting(
              [&](OmniboxPopupState old_state, OmniboxPopupState new_state) {
                states.push_back(new_state);
              }));
  content::TestNavigationObserver observer(active_tab());
  PressKey(ui::DomKey::ENTER, ui::DomCode::ENTER, ui::VKEY_RETURN);
  observer.Wait();
  EXPECT_EQ(target, active_tab()->GetLastCommittedURL());
  ASSERT_TRUE(WaitForPopupClosed());
  EXPECT_EQ(OmniboxPopupState::kNone, popup_state());
  EXPECT_THAT(states, testing::ElementsAre(OmniboxPopupState::kNone));

  // The hidden content holds neither views focus nor stored focus.
  ASSERT_TRUE(ActivateBrowserWindow());
  EXPECT_FALSE(web_view()->GetVisible());
  views::FocusManager* focus_manager = browser_view()->GetFocusManager();
  EXPECT_FALSE(web_view()->Contains(focus_manager->GetFocusedView()));
  EXPECT_FALSE(web_view()->Contains(focus_manager->GetStoredFocusView()));
  EXPECT_EQ(OmniboxPopupState::kNone, popup_state());
}

// Reopening after a close reattaches the same page, which shows the new URL
// and still sends typing to the edit model.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       ReopenAfterCloseReattachesPage) {
  NavigateTo("/title1.html");
  content::WebContents* contents = FocusAndWaitForPopup();
  ASSERT_TRUE(contents);
  ASSERT_NO_FATAL_FAILURE(NavigateFromOmniboxAndWaitForDetach("/title2.html"));

  // `FocusAndWaitForPopup()` also waits for the input to show the omnibox
  // text.
  EXPECT_EQ(contents, FocusAndWaitForPopup());
  EXPECT_EQ(contents, web_view()->web_contents());
  EXPECT_NE(omnibox_view()->GetText().find(u"title2.html"),
            std::u16string::npos);
  TypeAndWaitForDropdown("title");
}

// The content keeps filling LocationBarView when the location bar resizes.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       ContentFollowsLocationBarResize) {
  NavigateTo("/title1.html");
  FocusAndWaitForPopup();
  const gfx::Rect old_bounds = location_bar()->bounds();
  gfx::Rect window_bounds =
      browser_view()->GetWidget()->GetWindowBoundsInScreen();
  window_bounds.set_width(window_bounds.width() - 100);
  browser_view()->GetWidget()->SetBounds(window_bounds);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return location_bar()->bounds().width() != old_bounds.width(); }));

  EXPECT_TRUE(web_view()->GetVisible());
  EXPECT_EQ(location_bar()->GetLocalBounds(), web_view()->bounds());
  EXPECT_EQ(web_view(), location_bar()->children().back());
}

// The page gets its origin in screen coordinates, which `window.screenX` and
// `window.screenY` don't give in the location bar, on show, when an ancestor
// moves the location bar, when the browser window moves, and after reload.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       SendsScreenOriginToPage) {
  NavigateTo("/title1.html");
  content::WebContents* contents = FocusAndWaitForPopup();
  ASSERT_TRUE(contents);
  // Waits until the page has the content's current origin.
  auto wait_for_page_origin = [&] {
    const gfx::Point origin = web_view()->GetBoundsInScreen().origin();
    return WaitForJs(content::JsReplace(
        "(origin => !!origin && origin.x === $1 && origin.y === $2)("
        "sb.shadowRoot.querySelector('omnibox-popup-contextual-entrypoint')"
        "?.screenOrigin_)",
        origin.x(), origin.y()));
  };
  EXPECT_TRUE(wait_for_page_origin());
  // The page's origin is the location bar's, not the browser window's.
  EXPECT_NE(web_view()->GetBoundsInScreen().origin(),
            browser_view()->GetWidget()->GetWindowBoundsInScreen().origin());

  // Moving an ancestor shifts the location bar on screen without changing its
  // local bounds. Record updates because
  // `NativeViewHost::OnVisibleBoundsChanged()` invalidates layout, so
  // `BrowserView` moves the toolbar back before the next JS poll.
  views::test::RunScheduledLayout(browser_view());
  ASSERT_EQ(true, Eval(R"(
    const ep =
        sb.shadowRoot.querySelector('omnibox-popup-contextual-entrypoint');
    const desc = Object.getOwnPropertyDescriptor(
        Object.getPrototypeOf(ep), 'screenOrigin_');
    window.seenOrigins = [];
    Object.defineProperty(ep, 'screenOrigin_', {
      configurable: true,
      get() { return desc.get.call(this); },
      set(v) { window.seenOrigins.push(v); desc.set.call(this, v); },
    });
    return true;
  )"));
  views::View* toolbar = browser_view()->toolbar();
  const gfx::Rect old_toolbar_bounds = toolbar->bounds();
  const gfx::Rect old_local_bounds = location_bar()->bounds();
  const gfx::Point origin_before_toolbar_move =
      web_view()->GetBoundsInScreen().origin();
  toolbar->SetPosition(old_toolbar_bounds.origin() + gfx::Vector2d(0, 12));
  const gfx::Point moved_origin = web_view()->GetBoundsInScreen().origin();
  EXPECT_EQ(old_local_bounds, location_bar()->bounds());
  EXPECT_NE(origin_before_toolbar_move, moved_origin);
  EXPECT_TRUE(WaitForJs(content::JsReplace(
      "window.seenOrigins.some(o => o && o.x === $1 && o.y === $2)",
      moved_origin.x(), moved_origin.y())));
  toolbar->SetBoundsRect(old_toolbar_bounds);
  views::test::RunScheduledLayout(browser_view());
  EXPECT_TRUE(wait_for_page_origin());

  bool can_move_window = true;
#if BUILDFLAG(IS_OZONE)
  // Wayland doesn't let a client position its window.
  can_move_window = !ui::OzonePlatform::RunningOnWaylandForTest();
#endif
  if (can_move_window) {
    const gfx::Point old_origin = web_view()->GetBoundsInScreen().origin();
    gfx::Rect window_bounds =
        browser_view()->GetWidget()->GetWindowBoundsInScreen();
    window_bounds.Offset(40, 30);
    browser_view()->GetWidget()->SetBounds(window_bounds);
    ASSERT_TRUE(base::test::RunUntil([&] {
      return web_view()->GetBoundsInScreen().origin() != old_origin;
    }));
    EXPECT_TRUE(wait_for_page_origin());
  }

  // Reloading binds a new handler, which resends the origin via
  // `OnPopupHandlerReady()` without another `Show()`. Keep the popup shown
  // unfocused with a draft first: on macOS, RenderDocument swaps the main
  // frame's RenderWidgetHostView and hides the old first-responder NSView
  // before focusing the new one, so AppKit walks the key-view loop to the
  // active tab's WebView, blurring and hiding a focused, draft-free popup.
  ASSERT_NO_FATAL_FAILURE(TypeAndWaitForDropdown("draft"));
  ASSERT_TRUE(edit_model()->HasDraft());
  ASSERT_NO_FATAL_FAILURE(BlurToWebContents());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !edit_model()->has_focus() &&
           (!contents->GetRenderWidgetHostView() ||
            !contents->GetRenderWidgetHostView()->HasFocus());
  }));
  ASSERT_TRUE(web_view()->GetVisible());
  ASSERT_TRUE(WaitForJs(kDropdownClosed));
  content::TestNavigationObserver reload_observer(contents);
  contents->GetController().Reload(content::ReloadType::NORMAL,
                                   /*check_for_repost=*/false);
  reload_observer.Wait();
  ASSERT_TRUE(web_view()->GetVisible());
  WaitForPopupPageReady(contents);
  ASSERT_TRUE(web_view()->GetVisible());
  EXPECT_TRUE(wait_for_page_origin());
}

// `RequestFocus()` on a hidden host doesn't attach the page or reopen the
// popup.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       RequestFocusWhileHiddenDoesNothing) {
  NavigateTo("/title1.html");
  FocusAndWaitForPopup();
  ASSERT_NO_FATAL_FAILURE(NavigateFromOmniboxAndWaitForDetach("/title2.html"));

  popup_view()->popup_host()->RequestFocus();
  EXPECT_FALSE(web_view()->web_contents());
  EXPECT_FALSE(web_view()->GetVisible());
  EXPECT_EQ(OmniboxPopupState::kNone, popup_state());
}

// A trusted Escape reaches the searchbox's staged Escape handling, which
// consumes the keydown, so the unbounded window doesn't request a dismissal.
// The first Escape reverts the selected suggestion to the typed text, the
// second closes the dropdown.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       SearchboxEscapeIsStaged) {
  NavigateTo("/title1.html");
  FocusAndWaitForPopup();
  TypeAndWaitForDropdown("title");

  PressKey(ui::DomKey::ARROW_DOWN, ui::DomCode::ARROW_DOWN, ui::VKEY_DOWN);
  ASSERT_TRUE(WaitForJs("input.value !== 'title'"));

  PressEscape();
  EXPECT_TRUE(WaitForInputValue("title"));
  EXPECT_EQ(true, Eval(std::string("return ") + kDropdownOpen + ";"));

  PressEscape();
  EXPECT_TRUE(WaitForJs(kDropdownClosed));
  EXPECT_EQ(u"title", edit_model()->user_text());
  EXPECT_EQ(0, Eval("return window.escapeDismissals;"));
}

// Closing the unbounded element, as light dismiss (a real Escape or an outside
// click) does, closes the dropdown through its `beforetoggle` event.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       HidingUnboundedElementClosesDropdown) {
  NavigateTo("/title1.html");
  FocusAndWaitForPopup();
  TypeAndWaitForDropdown("title");

  // A programmatic hide fires `beforetoggle` like light dismiss does.
  ASSERT_EQ(true, Eval("await wrapper.hideUnboundedElement(); return true;"));
  EXPECT_TRUE(WaitForJs(kDropdownClosed));
}

// Moving views focus to the page blurs the omnibox and hides the WebView.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       FocusingWebContentsClosesPopup) {
  NavigateTo("/title1.html");
  FocusAndWaitForPopup();
  EXPECT_TRUE(edit_model()->has_focus());

  BlurToWebContents();

  ASSERT_TRUE(WaitForPopupClosed());
  EXPECT_FALSE(web_view()->GetVisible());
  EXPECT_EQ(OmniboxPopupState::kNone, popup_state());
  EXPECT_FALSE(edit_model()->has_focus());
  EXPECT_TRUE(omnibox_view()->GetVisible());
}

// Normal-window baseline: blurring the omnibox in an active window reverts
// text that still matches the page's URL rather than preserving it as a draft,
// so it passes regardless of overlay-widget activation handling in macOS
// fullscreen.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       BlurRevertsUneditedText) {
  NavigateTo("/title1.html");
  FocusAndWaitForPopup();
  const std::string permanent_text =
      base::UTF16ToUTF8(edit_model()->GetPermanentDisplayText());
  // Change the input first so replacing it back to `permanent_text` registers
  // as an edit matching the page's URL.
  TypeAndWaitForDropdown("other");
  TypeAndWaitForDropdown(permanent_text);
  ASSERT_TRUE(edit_model()->user_input_in_progress());
  ASSERT_TRUE(edit_model()->HasDraft());

  BlurToWebContents();

  ASSERT_TRUE(WaitForPopupClosed());
  EXPECT_FALSE(edit_model()->has_focus());
  EXPECT_FALSE(edit_model()->user_input_in_progress());
  EXPECT_FALSE(edit_model()->HasDraft());
  EXPECT_FALSE(web_view()->GetVisible());
  EXPECT_EQ(OmniboxPopupState::kNone, popup_state());
  EXPECT_EQ(browser_view()->GetActiveContentsWebView(),
            browser_view()->GetFocusManager()->GetStoredFocusView());
}

// Tab / Shift+Tab in the WebUI move focus out of LocationBarView (not trapped
// in it) and close the popup.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       AdvanceFocusTabAndShiftTab) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL(chrome::kChromeUIVersionURL)));
  views::FocusManager* focus_manager = browser_view()->GetFocusManager();

  for (bool reverse : {false, true}) {
    SCOPED_TRACE(reverse ? "Shift+Tab" : "Tab");
    FocusAndWaitForPopup();
    // Restores the focus stored while the window was inactive.
    ASSERT_TRUE(ActivateBrowserWindow());
    EXPECT_EQ(web_view(), focus_manager->GetFocusedView());
    // A forward Tab from the input stops on the AIM button when it is shown
    // (`OmniboxPopupSearchboxElement.handleKeyNavigation()`); the next Tab, or
    // a Shift+Tab from the input, asks the browser to advance focus. Neither
    // step depends on the WebUI seeing a `blur`, which window deactivation
    // also sends.
    if (!reverse && Eval("return sb.aimButtonVisible_ === true;") == true) {
      PressKey(ui::DomKey::TAB, ui::DomCode::TAB, ui::VKEY_TAB);
      ASSERT_TRUE(
          WaitForJs("sb.shadowRoot.activeElement === sb.$.composeButton"));
    }
    PressKey(ui::DomKey::TAB, ui::DomCode::TAB, ui::VKEY_TAB, reverse);
    // `OmniboxPopupWebUIBaseContent::AdvanceFocus()` moves focus past
    // LocationBarView and closes the popup in the same task.
    ASSERT_TRUE(WaitForPopupClosed());
    EXPECT_EQ(OmniboxPopupState::kNone, popup_state());
    EXPECT_FALSE(edit_model()->has_focus());
    ASSERT_TRUE(ActivateBrowserWindow());
    ASSERT_TRUE(focus_manager->GetFocusedView());
    EXPECT_FALSE(location_bar()->Contains(focus_manager->GetFocusedView()));
  }
}

// Focus moving from the content to another child of LocationBarView, as
// Shift+Tab onto the location icon does, is a blur: the omnibox loses focus,
// the content closes and focus leaves it. Uses an accessibility-focusable test
// view, since the location icon isn't focusable on macOS without Full Keyboard
// Access.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       FocusingLocationBarChildClosesContent) {
  NavigateTo("/title1.html");
  FocusAndWaitForPopup();
  ASSERT_TRUE(ActivateBrowserWindow());
  views::FocusManager* focus_manager = browser_view()->GetFocusManager();
  ASSERT_EQ(web_view(), focus_manager->GetFocusedView());

  views::View* child =
      location_bar()->AddChildView(std::make_unique<views::View>());
  child->SetBounds(0, 0, 10, 10);
  child->GetViewAccessibility().SetRole(ax::mojom::Role::kButton);
  child->GetViewAccessibility().SetName(u"Test child");
  child->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
  ASSERT_TRUE(child->GetViewAccessibility().IsAccessibilityFocusable());
  focus_manager->SetFocusedView(child);
  ASSERT_TRUE(WaitForPopupClosed());
  EXPECT_FALSE(edit_model()->has_focus());
  EXPECT_FALSE(web_view()->GetVisible());
  EXPECT_EQ(OmniboxPopupState::kNone, popup_state());
  EXPECT_FALSE(web_view()->Contains(focus_manager->GetFocusedView()));
  location_bar()->RemoveChildViewT(child);
}

// LocationBarView::FocusLocation() moves views focus from the content to
// LocationBarView before forwarding it back to the WebUI. That hop stays
// within the omnibox, so it doesn't blur it or close the popup.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       FocusLocationWhileFocusedDoesNotBlur) {
  NavigateTo("/title1.html");
  FocusAndWaitForPopup();
  views::FocusManager* focus_manager = browser_view()->GetFocusManager();

  for (const bool with_typed_text : {false, true}) {
    SCOPED_TRACE(with_typed_text ? "with typed text" : "no typed text");
    if (with_typed_text) {
      TypeAndWaitForDropdown("abc");
    }
    ASSERT_TRUE(ActivateBrowserWindow());
    ASSERT_EQ(web_view(), focus_manager->GetFocusedView());
    const std::u16string expected_text = omnibox_view()->GetText();
    const std::u16string expected_user_text = edit_model()->user_text();

    OmniboxStateRecorder recorder(active_tab(),
                                  controller()->popup_state_manager());
    chrome::FocusLocationBar(browser());
    RunPostedActivationTasks();
    ASSERT_EQ(true, Eval("return true;"));

    EXPECT_THAT(recorder.popup_states(), testing::IsEmpty());
    EXPECT_THAT(recorder.focus_states(), testing::IsEmpty());
    EXPECT_TRUE(edit_model()->has_focus());
    EXPECT_EQ(OmniboxPopupState::kFull, popup_state());
    EXPECT_EQ(expected_text, omnibox_view()->GetText());
    EXPECT_EQ(expected_user_text, edit_model()->user_text());
    EXPECT_TRUE(WaitForInputValue(base::UTF16ToUTF8(expected_text)));
  }
}

// Deactivating the window blurs the omnibox, as for the Views omnibox: the
// WebUI is told, and without a draft the content hides. Reactivating it
// refocuses the omnibox without a zero-prefix query.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       WindowDeactivationBlursAndReactivationRefocuses) {
  NavigateTo("/title1.html");
  FocusAndWaitForPopup();
  ASSERT_TRUE(ActivateBrowserWindow());

  ASSERT_TRUE(DeactivateBrowserWindow()) << "The browser window stayed active.";
  ASSERT_TRUE(base::test::RunUntil([&] { return !edit_model()->has_focus(); }));
  EXPECT_FALSE(popup_view()->is_focused());
  ASSERT_TRUE(WaitForPopupClosed());
  EXPECT_FALSE(web_view()->GetVisible());

  AutocompleteStartCounter starts(controller()->autocomplete_controller());
  other_widget_.reset();
  ASSERT_TRUE(ActivateBrowserWindow());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return edit_model()->has_focus() && web_view()->GetVisible() &&
           browser_view()->GetFocusManager()->GetFocusedView() == web_view();
  }));
  EXPECT_TRUE(popup_view()->is_focused());
  EXPECT_EQ(OmniboxPopupState::kFull, popup_state());
  EXPECT_TRUE(WaitForJs("sb.shadowRoot.activeElement === crInput"));
  EXPECT_EQ(0, starts.count());
}

// The task posted after a deactivation blurs the omnibox runs once the window
// is active again, e.g. as the window a tab was dragged out into closes. If
// `FocusManager` couldn't restore focus to the hidden content, the task
// restores it to `LocationBarView`, which refocuses the omnibox without a
// zero-prefix query. Real deactivations only reach this by timing, so set up
// the state the task sees and run it directly.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       ReactivationTaskRestoresFocusToLocationBar) {
  NavigateTo("/title1.html");
  FocusAndWaitForPopup();
  ASSERT_TRUE(ActivateBrowserWindow());
  views::FocusManager* focus_manager = browser_view()->GetFocusManager();
  ASSERT_EQ(web_view(), focus_manager->GetFocusedView());

  // Blur the omnibox, then leave nothing focused with the hidden content
  // stored, as after a failed restore on reactivation.
  focus_manager->ClearFocus();
  ASSERT_TRUE(WaitForPopupClosed());
  ASSERT_FALSE(edit_model()->has_focus());
  focus_manager->SetStoredFocusView(web_view());
  ASSERT_FALSE(focus_manager->GetFocusedView());

  AutocompleteStartCounter starts(controller()->autocomplete_controller());
  ASSERT_TRUE(ActivateBrowserWindow());
  static_cast<OmniboxPopupLocationBarHost*>(popup_view()->popup_host())
      ->StoreLocationBarForReactivationForTesting();
  EXPECT_EQ(location_bar(), focus_manager->GetFocusedView());
  ASSERT_TRUE(WaitForOmniboxRefocused());
  EXPECT_EQ(OmniboxPopupState::kFull, popup_state());
  EXPECT_EQ(0, starts.count());
}

// The task posted after a deactivation blurs the omnibox does nothing once the
// content is no longer the stored focus view, e.g. because focus was stored or
// restored elsewhere before it ran.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       ReactivationTaskSkipsWhenContentIsNotStored) {
  NavigateTo("/title1.html");
  FocusAndWaitForPopup();
  ASSERT_TRUE(ActivateBrowserWindow());
  views::FocusManager* focus_manager = browser_view()->GetFocusManager();
  ASSERT_EQ(web_view(), focus_manager->GetFocusedView());

  focus_manager->ClearFocus();
  ASSERT_TRUE(WaitForPopupClosed());
  ASSERT_FALSE(edit_model()->has_focus());
  views::View* reload_button = browser_view()->toolbar()->reload_button();
  focus_manager->SetStoredFocusView(reload_button);
  ASSERT_FALSE(focus_manager->GetFocusedView());

  ASSERT_TRUE(ActivateBrowserWindow());
  static_cast<OmniboxPopupLocationBarHost*>(popup_view()->popup_host())
      ->StoreLocationBarForReactivationForTesting();
  EXPECT_FALSE(focus_manager->GetFocusedView());
  EXPECT_EQ(reload_button, focus_manager->GetStoredFocusView());
  EXPECT_FALSE(edit_model()->has_focus());
  EXPECT_FALSE(web_view()->GetVisible());
}

#if !BUILDFLAG(IS_MAC)
// Clicking the page to reactivate the window focuses the page and leaves the
// omnibox unfocused, without showing the content in between.
// On Mac, RenderWidgetHostViewCocoa does not accept first mouse, so clicking an
// inactive window's page only activates the window and restores focus to the
// omnibox (as for OmniboxViewViews); closing `other_widget_` also already
// reactivates the browser window there.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       ClickingPageToReactivateDoesNotRefocus) {
#if BUILDFLAG(IS_OZONE)
  // TODO(crbug.com/584371333): Closing `other_widget_` reactivates the browser
  // window before the click on Wayland, which refocuses the omnibox.
  if (ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP() << "The compositor reactivates the window before the click.";
  }
#endif
  NavigateTo("/title1.html");
  FocusAndWaitForPopup();
  ASSERT_TRUE(ActivateBrowserWindow());
  views::View* contents_view = browser_view()->GetActiveContentsWebView();
#if BUILDFLAG(IS_WIN)
  // `Widget::Deactivate()` calls `::SetForegroundWindow(next_hwnd)`, which on
  // CI bots can activate an unrelated window occluding `contents_view`.
  // Deactivate via an in-process widget disjoint from the click point and
  // leave it open until the click reactivates the browser.
  const gfx::Point click_pt = contents_view->GetBoundsInScreen().CenterPoint();
  const int other_x = click_pt.x() >= 200 ? 0 : click_pt.x() + 100;
  ASSERT_TRUE(
      DeactivateBrowserWindowWithWidget(gfx::Rect(other_x, 0, 100, 100)))
      << "The browser window stayed active.";
#else
  ASSERT_TRUE(DeactivateBrowserWindow()) << "The browser window stayed active.";
#endif
  ASSERT_TRUE(WaitForPopupClosed());
  RunPostedActivationTasks();

  std::vector<OmniboxPopupState> states;
  base::CallbackListSubscription subscription =
      controller()->popup_state_manager()->AddPopupStateChangedCallback(
          base::BindLambdaForTesting(
              [&](OmniboxPopupState old_state, OmniboxPopupState new_state) {
                states.push_back(new_state);
              }));
#if !BUILDFLAG(IS_WIN)
  other_widget_.reset();
#endif
  ui_test_utils::ClickOnView(contents_view);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return browser_view()->GetWidget()->IsActive(); }));
  RunPostedActivationTasks();

  EXPECT_FALSE(edit_model()->has_focus());
  EXPECT_FALSE(web_view()->GetVisible());
  EXPECT_EQ(contents_view, browser_view()->GetFocusManager()->GetFocusedView());
  EXPECT_TRUE(active_tab()->GetRenderWidgetHostView()->HasFocus());
  EXPECT_THAT(states, testing::IsEmpty());
}
#endif  // !BUILDFLAG(IS_MAC)

// Reactivating the window after a deactivation that kept a draft refocuses the
// omnibox, keeping the draft, without a zero-prefix query.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       ReactivationRefocusesKeepingDraft) {
  NavigateTo("/title1.html");
  FocusAndWaitForPopup();
  TypeAndWaitForDropdown("draft");
  ASSERT_TRUE(ActivateBrowserWindow());

  ASSERT_TRUE(DeactivateBrowserWindow()) << "The browser window stayed active.";
  ASSERT_TRUE(base::test::RunUntil([&] { return !edit_model()->has_focus(); }));
  ASSERT_TRUE(web_view()->GetVisible());
  EXPECT_TRUE(WaitForJs(kDropdownClosed));

  AutocompleteStartCounter starts(controller()->autocomplete_controller());
  other_widget_.reset();
  ASSERT_TRUE(ActivateBrowserWindow());
  ASSERT_TRUE(WaitForOmniboxRefocused());
  EXPECT_EQ(u"draft", edit_model()->user_text());
  EXPECT_EQ(OmniboxPopupState::kFull, popup_state());
  EXPECT_TRUE(WaitForInputValue("draft"));
  EXPECT_EQ(0, starts.count());
}

#if BUILDFLAG(IS_LINUX)
// A reactivation that comes before the tasks posted for the deactivation run,
// as `wl_keyboard::enter` does right after a short Wayland compositor grab such
// as GNOME Shell's input source switcher, keeps the omnibox focused rather than
// restoring focus to the hidden (or, with a draft, blurred) content.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       ImmediateReactivationKeepsFocus) {
  NavigateTo("/title1.html");
  for (const bool with_draft : {false, true}) {
    SCOPED_TRACE(with_draft ? "with draft" : "without draft");
    FocusAndWaitForPopup();
    if (with_draft) {
      TypeAndWaitForDropdown("draft");
    }
    ASSERT_TRUE(ActivateBrowserWindow());
    ASSERT_EQ(web_view(), browser_view()->GetFocusManager()->GetFocusedView());

    GetBrowserWindowTreeHost()->OnActivationChanged(false);
    GetBrowserWindowTreeHost()->OnActivationChanged(true);
    RunPostedActivationTasks();

    EXPECT_TRUE(web_view()->GetVisible());
    EXPECT_EQ(OmniboxPopupState::kFull, popup_state());
    EXPECT_TRUE(WaitForOmniboxRefocused());
    if (with_draft) {
      EXPECT_EQ(u"draft", edit_model()->user_text());
      EXPECT_TRUE(WaitForInputValue("draft"));
    }
  }
}

// A transient Wayland compositor grab (such as GNOME Shell's input source
// switcher on Super+Space / Ctrl+Space) revokes keyboard focus while keeping
// the browser window painting as active (`xdg_toplevel::activated`). The
// omnibox must stay focused and visible across the grab, both with and without
// a draft, and restore DOM input focus on reactivation.
IN_PROC_BROWSER_TEST_F(
    OmniboxPopupLocationBarHostTest,
    KeepsFocusAcrossTransientGrabWhileBrowserPaintsAsActive) {
  NavigateTo("/title1.html");
  for (const bool with_draft : {false, true}) {
    SCOPED_TRACE(with_draft ? "with draft" : "without draft");
    FocusAndWaitForPopup();
    if (with_draft) {
      TypeAndWaitForDropdown("draft");
    }
    ASSERT_TRUE(ActivateBrowserWindow());

    auto wayland_paint_as_active_lock =
        browser_view()->GetWidget()->LockPaintAsActive();
    ASSERT_TRUE(DeactivateBrowserWindow())
        << "The browser window stayed active.";
    RunPostedActivationTasks();

    EXPECT_TRUE(edit_model()->has_focus());
    EXPECT_TRUE(popup_view()->is_focused());
    EXPECT_EQ(OmniboxPopupState::kFull, popup_state());
    EXPECT_TRUE(web_view()->GetVisible());
    EXPECT_EQ(web_view(),
              browser_view()->GetFocusManager()->GetStoredFocusView());

    AutocompleteStartCounter starts(controller()->autocomplete_controller());
    other_widget_.reset();
    ASSERT_TRUE(ActivateBrowserWindow());
    ASSERT_TRUE(WaitForOmniboxRefocused());
    EXPECT_EQ(OmniboxPopupState::kFull, popup_state());
    if (with_draft) {
      EXPECT_EQ(u"draft", edit_model()->user_text());
      EXPECT_TRUE(WaitForInputValue("draft"));
    }
    EXPECT_EQ(0, starts.count());

    wayland_paint_as_active_lock.reset();
    if (!with_draft) {
      BlurToWebContents();
      ASSERT_TRUE(WaitForPopupClosed());
    }
  }
}

// If the browser window later stops painting as active (e.g. Alt+Tab completes
// to another window), the deferred blur must run, hide the popup without a
// draft, and store `LocationBarView` so reactivation refocuses the omnibox.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       BlursWhenBrowserStopsPaintingAsActive) {
  NavigateTo("/title1.html");
  FocusAndWaitForPopup();
  ASSERT_TRUE(ActivateBrowserWindow());

  auto wayland_paint_as_active_lock =
      browser_view()->GetWidget()->LockPaintAsActive();
  ASSERT_TRUE(DeactivateBrowserWindow()) << "The browser window stayed active.";
  RunPostedActivationTasks();
  ASSERT_TRUE(edit_model()->has_focus());
  ASSERT_TRUE(web_view()->GetVisible());

  wayland_paint_as_active_lock.reset();
  ASSERT_TRUE(base::test::RunUntil([&] { return !edit_model()->has_focus(); }));
  EXPECT_FALSE(popup_view()->is_focused());
  ASSERT_TRUE(WaitForPopupClosed());
  EXPECT_FALSE(web_view()->GetVisible());
  EXPECT_EQ(location_bar(),
            browser_view()->GetFocusManager()->GetStoredFocusView());

  other_widget_.reset();
  ASSERT_TRUE(ActivateBrowserWindow());
  ASSERT_TRUE(WaitForOmniboxRefocused());
}

// An owned widget (such as a bubble) taking activation also keeps the browser
// window painting as active, and must still blur and close the popup.
IN_PROC_BROWSER_TEST_F(
    OmniboxPopupLocationBarHostTest,
    BlursWhenOwnedWidgetActivatesWhileBrowserPaintsAsActive) {
  NavigateTo("/title1.html");
  FocusAndWaitForPopup();
  ASSERT_TRUE(ActivateBrowserWindow());

  auto wayland_paint_as_active_lock =
      browser_view()->GetWidget()->LockPaintAsActive();
  auto bubble_delegate = std::make_unique<views::BubbleDialogDelegate>(
      browser_view()->GetActiveContentsWebView(),
      views::BubbleBorder::TOP_CENTER);
  auto bubble_widget = views::BubbleDialogDelegate::CreateScopedBubble(
      std::move(bubble_delegate));
  bubble_widget->Show();
  ASSERT_TRUE(base::test::RunUntil([&] { return bubble_widget->IsActive(); }));
  RunPostedActivationTasks();

  EXPECT_FALSE(edit_model()->has_focus());
  EXPECT_FALSE(popup_view()->is_focused());
  ASSERT_TRUE(WaitForPopupClosed());
  EXPECT_FALSE(web_view()->GetVisible());
  EXPECT_EQ(location_bar(),
            browser_view()->GetFocusManager()->GetStoredFocusView());

  bubble_widget->CloseNow();
  wayland_paint_as_active_lock.reset();
}

// A widget owned by the browser window, such as a bubble, taking activation
// after the blur was deferred also blurs the omnibox.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       BlursWhenOwnedWidgetActivatesAfterDeferral) {
  NavigateTo("/title1.html");
  FocusAndWaitForPopup();
  ASSERT_TRUE(ActivateBrowserWindow());

  auto wayland_paint_as_active_lock =
      browser_view()->GetWidget()->LockPaintAsActive();
  GetBrowserWindowTreeHost()->OnActivationChanged(false);
  RunPostedActivationTasks();
  ASSERT_TRUE(edit_model()->has_focus());
  ASSERT_TRUE(web_view()->GetVisible());

  auto bubble_delegate = std::make_unique<views::BubbleDialogDelegate>(
      browser_view()->GetActiveContentsWebView(),
      views::BubbleBorder::TOP_CENTER);
  auto bubble_widget = views::BubbleDialogDelegate::CreateScopedBubble(
      std::move(bubble_delegate));
  bubble_widget->Show();
  ASSERT_TRUE(base::test::RunUntil([&] { return !edit_model()->has_focus(); }));
  EXPECT_FALSE(popup_view()->is_focused());
  ASSERT_TRUE(WaitForPopupClosed());
  EXPECT_FALSE(web_view()->GetVisible());

  bubble_widget->CloseNow();
  wayland_paint_as_active_lock.reset();
}
#endif  // BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_MAC)
// In macOS fullscreen, `LocationBarView` lives in a non-activatable overlay
// widget, so `OnViewBlurred()` must check the top-level browser widget's
// activation; blurring in an active fullscreen window reverts unedited text
// and does not store `LocationBarView` for reactivation.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       FullscreenActiveBlurRevertsUneditedText) {
  NavigateTo("/title1.html");
  ASSERT_NO_FATAL_FAILURE(EnterImmersiveFullscreen());

  FocusAndWaitForPopup();
  TypeAndWaitForDropdown("other");
  TypeAndWaitForDropdown(
      base::UTF16ToUTF8(edit_model()->GetPermanentDisplayText()));
  ASSERT_TRUE(edit_model()->user_input_in_progress());
  ASSERT_TRUE(edit_model()->HasDraft());

  BlurToWebContents();
  RunPostedActivationTasks();

  ASSERT_TRUE(WaitForPopupClosed());
  EXPECT_FALSE(edit_model()->has_focus());
  EXPECT_FALSE(edit_model()->user_input_in_progress());
  EXPECT_FALSE(edit_model()->HasDraft());
  EXPECT_FALSE(web_view()->GetVisible());
  EXPECT_EQ(OmniboxPopupState::kNone, popup_state());
  views::FocusManager* focus_manager = browser_view()->GetFocusManager();
  EXPECT_EQ(browser_view()->GetActiveContentsWebView(),
            focus_manager->GetFocusedView());
  EXPECT_EQ(browser_view()->GetActiveContentsWebView(),
            focus_manager->GetStoredFocusView());
  ASSERT_TRUE(active_tab()->GetRenderWidgetHostView());
  EXPECT_TRUE(active_tab()->GetRenderWidgetHostView()->HasFocus());

  ASSERT_NO_FATAL_FAILURE(ExitImmersiveFullscreen());
}

// Switching between tabs whose omnibox is focused in an active macOS
// fullscreen window must not post `StoreLocationBarForReactivation()`, which
// would otherwise clear native focus and bounce Views focus through
// `LocationBarView` on the next message-loop turn.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       FullscreenTabSwitchDoesNotBounceFocus) {
  NavigateTo("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), embedded_test_server()->GetURL("/title2.html"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  ASSERT_EQ(2, browser()->tab_strip_model()->count());

  ASSERT_NO_FATAL_FAILURE(EnterImmersiveFullscreen());

  ASSERT_EQ(1, browser()->tab_strip_model()->active_index());
  ASSERT_TRUE(FocusAndWaitForPopup());
  browser()->GetTabStripModel()->ActivateTabAt(0);
  ASSERT_TRUE(FocusAndWaitForPopup());
  RunPostedActivationTasks();
  ASSERT_TRUE(WaitForOmniboxRefocused());

  views::FocusManager* focus_manager = browser_view()->GetFocusManager();
  ASSERT_TRUE(ActivateBrowserWindow());
  browser()->GetTabStripModel()->ActivateTabAt(1);
  ASSERT_EQ(web_view(), focus_manager->GetFocusedView());
  ASSERT_EQ(web_view(), focus_manager->GetStoredFocusView());

  FocusChangeRecorder recorder(*focus_manager);
  RunPostedActivationTasks();

  EXPECT_THAT(recorder.changes(), testing::IsEmpty());
  EXPECT_EQ(web_view(), focus_manager->GetFocusedView());
  EXPECT_EQ(web_view(), focus_manager->GetStoredFocusView());
  EXPECT_TRUE(edit_model()->has_focus());
  ASSERT_TRUE(popup_contents());
  ASSERT_TRUE(popup_contents()->GetRenderWidgetHostView());
  EXPECT_TRUE(popup_contents()->GetRenderWidgetHostView()->HasFocus());
  EXPECT_TRUE(WaitForOmniboxRefocused());

  BlurToWebContents();
  ASSERT_TRUE(WaitForPopupClosed());
  EXPECT_FALSE(edit_model()->has_focus());

  ASSERT_NO_FATAL_FAILURE(ExitImmersiveFullscreen());
}

// Genuine-deactivation control for macOS fullscreen: when the top-level
// browser window really loses activation, both the overlay widget and the
// browser window are inactive, so blurring keeps unedited text, stores
// `LocationBarView` for reactivation, and refocuses the omnibox once the
// browser window becomes active again.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       FullscreenDeactivationBlursAndReactivationRefocuses) {
  NavigateTo("/title1.html");
  ASSERT_NO_FATAL_FAILURE(EnterImmersiveFullscreen());

  FocusAndWaitForPopup();
  const std::u16string permanent_text = edit_model()->GetPermanentDisplayText();
  TypeAndWaitForDropdown("other");
  TypeAndWaitForDropdown(base::UTF16ToUTF8(permanent_text));
  ASSERT_TRUE(edit_model()->user_input_in_progress());

  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(second_browser);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !browser_view()->GetWidget()->IsActive(); }));
  ASSERT_TRUE(base::test::RunUntil([&] { return !edit_model()->has_focus(); }));
  RunPostedActivationTasks();

  EXPECT_FALSE(popup_view()->is_focused());
  EXPECT_TRUE(edit_model()->user_input_in_progress());
  EXPECT_EQ(permanent_text, edit_model()->user_text());
  EXPECT_TRUE(web_view()->GetVisible());
  EXPECT_TRUE(WaitForJs(kDropdownClosed));
  EXPECT_EQ(location_bar(),
            browser_view()->GetFocusManager()->GetStoredFocusView());

  AutocompleteStartCounter starts(controller()->autocomplete_controller());
  CloseBrowserSynchronously(second_browser);
  ASSERT_TRUE(ActivateBrowserWindow());
  ASSERT_TRUE(WaitForOmniboxRefocused());
  EXPECT_EQ(permanent_text, edit_model()->user_text());
  EXPECT_EQ(OmniboxPopupState::kFull, popup_state());
  EXPECT_TRUE(WaitForInputValue(base::UTF16ToUTF8(permanent_text)));
  EXPECT_EQ(0, starts.count());

  ASSERT_NO_FATAL_FAILURE(ExitImmersiveFullscreen());
}

// Right-clicking an unfocused omnibox in macOS fullscreen hands the deferred
// context menu request to the Full WebUI host, which must check top-level
// activation rather than the non-activatable overlay widget.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       FullscreenRightClickContextMenu) {
  NavigateTo("/title1.html");
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return location_bar()->IsFullWebUiOmniboxReady(); }));
  ASSERT_NO_FATAL_FAILURE(EnterImmersiveFullscreen());
  ASSERT_NO_FATAL_FAILURE(BlurToWebContents());
  ASSERT_FALSE(edit_model()->has_focus());

  omnibox_test_mac::ScopedNativeMenuObserver menu_observer;
  omnibox_view()->ShowContextMenu(
      omnibox_view()->GetBoundsInScreen().CenterPoint(),
      ui::mojom::MenuSourceType::kMouse);

  ASSERT_TRUE(base::test::RunUntil(
      [&] { return menu_observer.menu_show_count() > 0; }));
  EXPECT_GT(menu_observer.last_item_count(), 0);
  EXPECT_EQ(OmniboxPopupState::kFull, popup_state());
  EXPECT_TRUE(edit_model()->has_focus());
  ASSERT_TRUE(web_view());
  EXPECT_TRUE(web_view()->popup_presented_for_testing());

  ASSERT_NO_FATAL_FAILURE(ExitImmersiveFullscreen());
}

// Detaching AppKit's `NSToolbarFullScreenWindow` clears responder sharing,
// so typing reaches the hosted omnibox while Edit shortcuts (Cmd+A/C/X/Z/V)
// silently fail. Reordering `ZOrderLevel::kNormal` direct children of
// `BrowserWidget` while active in macOS fullscreen must keep it attached and
// preserve Edit shortcuts.
IN_PROC_BROWSER_TEST_F(
    OmniboxPopupLocationBarHostTest,
    FullscreenChildWindowOrderingPreservesOmniboxEditShortcuts) {
  NavigateTo("/title1.html");
  ASSERT_TRUE(base::test::RunUntil([&] {
    return location_bar()->IsFullWebUiOmniboxReady();
  })) << "waiting for Full WebUI omnibox to become ready";

  ASSERT_NO_FATAL_FAILURE(EnterImmersiveFullscreen());
  ASSERT_TRUE(TriggerNormalChildWindowOrdering());

  ASSERT_TRUE(FocusAndWaitForPopup())
      << "focusing omnibox and waiting for Full WebUI popup";
  ASSERT_TRUE(VerifyOmniboxTypingAndEditShortcutsWork());

  ASSERT_NO_FATAL_FAILURE(ExitImmersiveFullscreen());
}

// Detaching AppKit's `NSToolbarFullScreenWindow` while the browser window is
// inactive clears responder sharing and leaves the toolbar window non-key
// after reactivation, so typing and Edit shortcuts in the Full WebUI omnibox
// fail both after reactivation and in a new tab. Reordering
// `ZOrderLevel::kNormal` direct children while inactive must keep it attached.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       FullscreenChildWindowOrderingPreservesOmniboxTyping) {
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowFullscreenToolbar,
                                                  true);
  NavigateTo("/title1.html");
  ASSERT_TRUE(base::test::RunUntil([&] {
    return location_bar()->IsFullWebUiOmniboxReady();
  })) << "waiting for Full WebUI omnibox to become ready";
  ASSERT_NO_FATAL_FAILURE(EnterImmersiveFullscreen());

  ASSERT_TRUE(FocusAndWaitForPopup())
      << "focusing omnibox and waiting for Full WebUI popup";
  TypeAndWaitForDropdown("z");

  // Keep the deactivation widget in the existing fullscreen Space so
  // WindowServer never switches Spaces off `browser_window_` before
  // `TriggerNormalChildWindowOrdering()`.
  other_widget_ = std::make_unique<views::Widget>();
  views::Widget::InitParams deactivate_params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW);
  deactivate_params.bounds = gfx::Rect(0, 0, 200, 200);
  other_widget_->Init(std::move(deactivate_params));
  other_widget_->SetCanAppearInExistingFullscreenSpaces(true);
  other_widget_->Show();
  other_widget_->Activate();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !browser_view()->GetWidget()->IsActive();
  })) << "deactivating browser window";
  RunPostedActivationTasks();
  ASSERT_TRUE(TriggerNormalChildWindowOrdering());

  other_widget_.reset();
  ASSERT_TRUE(ActivateBrowserWindow()) << "reactivating browser window";
  RunPostedActivationTasks();
  ASSERT_TRUE(WaitForOmniboxRefocused())
      << "waiting for omnibox refocus after reactivation";

  ASSERT_TRUE(ui_test_utils::SendKeyPressSync(
      browser(), ui::VKEY_A, /*control=*/false, /*shift=*/false,
      /*alt=*/false, /*command=*/false))
      << "sending 'a' to omnibox after reactivation";
  EXPECT_TRUE(WaitForInputValue("za"));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return edit_model()->user_text() == u"za";
  })) << "waiting for user_text \"za\" (got "
      << edit_model()->user_text() << ")";

  chrome::ExecuteCommand(browser(), IDC_NEW_TAB);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return browser()->GetTabStripModel()->count() == 2 && popup_contents();
  })) << "waiting for second tab and Full WebUI popup";
  RunPostedActivationTasks();
  ASSERT_TRUE(WaitForOmniboxRefocused())
      << "waiting for omnibox refocus in new tab";

  ASSERT_TRUE(ui_test_utils::SendKeyPressSync(
      browser(), ui::VKEY_B, /*control=*/false, /*shift=*/false,
      /*alt=*/false, /*command=*/false))
      << "sending 'b' to omnibox in new tab";
  EXPECT_TRUE(WaitForInputValue("b"));
  EXPECT_TRUE(base::test::RunUntil([&] {
    return edit_model()->user_text() == u"b";
  })) << "waiting for user_text \"b\" (got "
      << edit_model()->user_text() << ")";
  ASSERT_TRUE(VerifyOmniboxTypingAndEditShortcutsWork());

  ASSERT_NO_FATAL_FAILURE(ExitImmersiveFullscreen());
}
#endif  // BUILDFLAG(IS_MAC)

// With kOmniboxFullWebUIShadow, `ShouldDrawFullPopupShadowInWebUI()` stays
// false while every Full popup is hosted in the location bar, so
// `webui-shadow-enabled_` is omitted and `omnibox_popup_document_style.css`
// suppresses the outer shadow padding (while `#inputWrapper[unbounded]` in
// `omnibox_popup_searchbox.css` still draws `--omnibox-webui-shadow` when
// open).
class OmniboxPopupLocationBarHostShadowTest
    : public OmniboxPopupLocationBarHostTest {
 public:
  OmniboxPopupLocationBarHostShadowTest() {
    shadow_feature_list_.InitAndEnableFeature(omnibox::kOmniboxFullWebUIShadow);
  }

 private:
  base::test::ScopedFeatureList shadow_feature_list_;
};

IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostShadowTest,
                       DocumentOmitsOuterShadowPadding) {
  ASSERT_FALSE(omnibox::ShouldDrawFullPopupShadowInWebUI());
  FocusAndWaitForPopup();
  EXPECT_EQ(true, Eval(R"(
    const app = document.querySelector('omnibox-full-app');
    return !sb.hasAttribute('webui-shadow-enabled_') &&
           !app.hasAttribute('webui-shadow-enabled_');)"));
}

// Moving Views focus programmatically from the hosted omnibox to another view
// keeps focus on that view instead of letting hiding `content_` bounce native
// focus to the tab contents.
IN_PROC_BROWSER_TEST_F(
    OmniboxPopupLocationBarHostTest,
    SetFocusedViewAwayFromHostedOmniboxPreservesTargetFocus) {
  NavigateTo("/title1.html");
  FocusAndWaitForPopup();
  ASSERT_TRUE(ActivateBrowserWindow());

  ToolbarView* toolbar = browser_view()->toolbar();
  views::FocusManager* focus_manager = browser_view()->GetFocusManager();
  ASSERT_EQ(web_view(), focus_manager->GetFocusedView());

  focus_manager->SetFocusedView(toolbar->reload_button());
  EXPECT_EQ(toolbar->reload_button(), focus_manager->GetFocusedView())
      << "actual focused view: "
      << (focus_manager->GetFocusedView()
              ? focus_manager->GetFocusedView()->GetClassName()
              : "null");
  EXPECT_FALSE(edit_model()->has_focus());
  EXPECT_FALSE(web_view()->GetVisible());
  EXPECT_EQ(OmniboxPopupState::kNone, popup_state());
}

// Focusing the active tab's WebContents directly while the hosted omnibox is
// focused must not have its Cocoa first responder cleared by
// `ClearFocusFromContent()`.
IN_PROC_BROWSER_TEST_F(
    OmniboxPopupLocationBarHostTest,
    NativeWebContentsFocusFromHostedOmniboxKeepsNativeFocus) {
  NavigateTo("/title1.html");
  FocusAndWaitForPopup();
  ASSERT_TRUE(ActivateBrowserWindow());

  views::FocusManager* focus_manager = browser_view()->GetFocusManager();
  ASSERT_EQ(web_view(), focus_manager->GetFocusedView());

  active_tab()->Focus();
  views::View* contents_view = browser_view()->GetActiveContentsWebView();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return focus_manager->GetFocusedView() == contents_view &&
           active_tab()->GetRenderWidgetHostView() &&
           active_tab()->GetRenderWidgetHostView()->HasFocus();
  }));
  EXPECT_FALSE(edit_model()->has_focus());
  EXPECT_FALSE(web_view()->GetVisible());
  EXPECT_EQ(OmniboxPopupState::kNone, popup_state());
}

// Regression tests for b/587000811: dragging the active tab while the hosted
// WebUI omnibox is focused must blur/hide during the drag, refocus with the
// saved text and partial selection without a zero-prefix query when dropped
// back (matching Views), and dismiss cleanly on page blur.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       ActiveTabDragRestoresFocusAndSelectionOnDrop) {
  auto animation_mode_reset = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  NavigateTo("/title1.html");
  ASSERT_TRUE(AddTabAtIndex(0, embedded_test_server()->GetURL("/title2.html"),
                            ui::PAGE_TRANSITION_TYPED));
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(2, tab_strip_model->count());
  tab_strip_model->ActivateTabAt(1);
  ASSERT_TRUE(ActivateBrowserWindow());
  views::test::RunScheduledLayout(browser_view());

  FocusAndWaitForPopup();
  ASSERT_TRUE(ActivateBrowserWindow());
  ASSERT_EQ(web_view(), browser_view()->GetFocusManager()->GetFocusedView());
  ASSERT_TRUE(edit_model()->has_focus());
  ASSERT_TRUE(web_view()->GetVisible());
  ASSERT_TRUE(popup_contents()->GetRenderWidgetHostView()->HasFocus());
  // The renderer learns of page focus asynchronously, so wait for it.
  ASSERT_TRUE(WaitForJs(kInputFocused));

  const std::string expected_text =
      base::UTF16ToUTF8(omnibox_view()->GetText());
  ASSERT_GE(expected_text.size(), 7u);
  ASSERT_EQ(true, Eval(R"(
    input.setSelectionRange(2, 7);
    input.dispatchEvent(new Event('selectionchange', {bubbles: true}));
    return true;)"));
  ASSERT_TRUE(base::test::RunUntil([&] {
    auto* handler = popup_view()->popup_handler_for_testing();
    return handler && handler->latest_selection() == gfx::Range(2, 7);
  }));

  AutocompleteStartCounter starts(controller()->autocomplete_controller());
  gfx::Point return_point;
  gfx::NativeWindow drag_window;
  ASSERT_TRUE(StartActiveTabDragLeft(/*active_index=*/1, /*other_index=*/0,
                                     &return_point, &drag_window));

  // Mid-drag: like Views (`TabDragController::SaveFocus()`), the omnibox is
  // blurred and its popup hidden and detached.
  EXPECT_FALSE(edit_model()->has_focus());
  EXPECT_FALSE(web_view()->GetVisible());
  EXPECT_EQ(OmniboxPopupState::kNone, popup_state());
  EXPECT_TRUE(
      base::test::RunUntil([&] { return !web_view()->web_contents(); }));

  ASSERT_TRUE(FinishActiveTabDrag(return_point, drag_window));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return popup_state() == OmniboxPopupState::kFull &&
           web_view()->GetVisible();
  }));
  ASSERT_TRUE(WaitForOmniboxRefocused());

  // Matching `OmniboxViewViews`, dropping the tab back restores omnibox focus,
  // URL text, and partial selection without running a zero-prefix query.
  EXPECT_EQ(OmniboxPopupState::kFull, popup_state());
  EXPECT_TRUE(web_view()->GetVisible());
  EXPECT_TRUE(edit_model()->has_focus());
  EXPECT_EQ(web_view(), browser_view()->GetFocusManager()->GetFocusedView());
  ASSERT_TRUE(popup_contents());
  ASSERT_TRUE(popup_contents()->GetRenderWidgetHostView());
  EXPECT_TRUE(popup_contents()->GetRenderWidgetHostView()->HasFocus());
  EXPECT_TRUE(WaitForInputValue(expected_text));
  EXPECT_TRUE(
      WaitForJs("input.selectionStart === 2 && input.selectionEnd === 7"));
  EXPECT_EQ(true, Eval(std::string("return ") + kDropdownClosed + ";"));
  EXPECT_EQ(0, starts.count());
}

// After dropping the active tab back, clicking page content blurs and hides the
// hosted omnibox, and click-reopening it allows a subsequent page click to
// close it instead of leaving it stuck visible.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       ActiveTabDragReopenAndBlurClosesPopup) {
  auto animation_mode_reset = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  NavigateTo("/title1.html");
  ASSERT_TRUE(AddTabAtIndex(0, embedded_test_server()->GetURL("/title2.html"),
                            ui::PAGE_TRANSITION_TYPED));
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(2, tab_strip_model->count());
  tab_strip_model->ActivateTabAt(1);
  ASSERT_TRUE(ActivateBrowserWindow());
  views::test::RunScheduledLayout(browser_view());

  FocusAndWaitForPopup();
  ASSERT_TRUE(ActivateBrowserWindow());
  ASSERT_EQ(web_view(), browser_view()->GetFocusManager()->GetFocusedView());

  gfx::Point return_point;
  gfx::NativeWindow drag_window;
  ASSERT_TRUE(StartActiveTabDragLeft(/*active_index=*/1, /*other_index=*/0,
                                     &return_point, &drag_window));
  ASSERT_TRUE(FinishActiveTabDrag(return_point, drag_window));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return popup_state() == OmniboxPopupState::kFull &&
           web_view()->GetVisible();
  }));
  ASSERT_TRUE(WaitForOmniboxRefocused());

  // Clicking into page content blurs and hides the hosted omnibox.
  ASSERT_TRUE(ClickView(browser_view()->GetActiveContentsWebView()));
  ASSERT_TRUE(WaitForPopupClosed());
  EXPECT_FALSE(web_view()->GetVisible());
  EXPECT_EQ(OmniboxPopupState::kNone, popup_state());
  EXPECT_FALSE(edit_model()->has_focus());
  EXPECT_TRUE(active_tab()->GetRenderWidgetHostView()->HasFocus());

  // Wait for `LocationBarView`'s state-transition debounce to clear before
  // clicking the omnibox to reopen it in `kFull` with focus, then click page
  // content again to confirm it closes instead of leaving it stuck.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !location_bar()->in_popup_state_transition(); }));
  ASSERT_TRUE(ClickView(omnibox_view()));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return popup_state() == OmniboxPopupState::kFull &&
           web_view()->GetVisible();
  }));
  ASSERT_TRUE(WaitForOmniboxRefocused());

  ASSERT_TRUE(ClickView(browser_view()->GetActiveContentsWebView()));
  ASSERT_TRUE(WaitForPopupClosed());
  EXPECT_FALSE(web_view()->GetVisible());
  EXPECT_EQ(OmniboxPopupState::kNone, popup_state());
  EXPECT_FALSE(edit_model()->has_focus());
  EXPECT_TRUE(active_tab()->GetRenderWidgetHostView()->HasFocus());
}

// Same active-tab drag flow on the New Tab Page, where the AI Mode button is
// eligible when focused: the button remains visible after post-drag restore.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       ActiveTabDragOnNewTabPreservesAimButton) {
  auto animation_mode_reset = gfx::AnimationTestApi::SetRichAnimationRenderMode(
      gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  ASSERT_TRUE(EnableAimEligibility());
  NavigateTo("/title1.html");
  ASSERT_TRUE(AddTabAtIndex(1, GURL(chrome::kChromeUINewTabPageURL),
                            ui::PAGE_TRANSITION_TYPED));
  TabStripModel* tab_strip_model = browser()->GetTabStripModel();
  ASSERT_EQ(2, tab_strip_model->count());
  tab_strip_model->ActivateTabAt(1);
  ASSERT_TRUE(content::WaitForLoadStop(active_tab()));
  ASSERT_TRUE(ActivateBrowserWindow());
  views::test::RunScheduledLayout(browser_view());

  FocusAndWaitForPopup();
  ASSERT_TRUE(ActivateBrowserWindow());
  ASSERT_EQ(web_view(), browser_view()->GetFocusManager()->GetFocusedView());
  ASSERT_TRUE(WaitForJs("sb.aimButtonVisible_ === true"));
  ASSERT_TRUE(popup_contents()->GetRenderWidgetHostView()->HasFocus());

  gfx::Point return_point;
  gfx::NativeWindow drag_window;
  ASSERT_TRUE(StartActiveTabDragLeft(/*active_index=*/1, /*other_index=*/0,
                                     &return_point, &drag_window));
  ASSERT_TRUE(FinishActiveTabDrag(return_point, drag_window));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return popup_state() == OmniboxPopupState::kFull &&
           web_view()->GetVisible();
  }));
  ASSERT_TRUE(WaitForOmniboxRefocused());

  EXPECT_EQ(OmniboxPopupState::kFull, popup_state());
  EXPECT_TRUE(web_view()->GetVisible());
  EXPECT_TRUE(edit_model()->has_focus());
  EXPECT_TRUE(popup_contents()->GetRenderWidgetHostView()->HasFocus());
  EXPECT_TRUE(WaitForJs("sb.aimButtonVisible_ === true"));
}

#if defined(USE_AURA)
// The unbounded element's window extends beyond `#inputWrapper` to paint its
// shadow, overlapping the new tab button. Mouse events over the shadow must
// reach the button, and a click must also dismiss the dropdown.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       MouseEventsPassThroughShadowToNewTabButton) {
  NavigateTo("/title1.html");
  FocusAndWaitForPopup();
  TypeAndWaitForDropdown("a");

  aura::Window* popup_native_view =
      popup_contents()->GetRenderWidgetHostView()->GetNativeView();
  ASSERT_TRUE(popup_native_view);
  // Wait for the hit-test insets, on the surface window's top-level host window
  // on desktop Aura, or else on the surface window.
  aura::Window* unbounded_window = nullptr;
  gfx::Rect hit_test_bounds;
  ASSERT_TRUE(base::test::RunUntil([&] {
    for (aura::Window* child : wm::GetTransientChildren(popup_native_view)) {
      if (child->GetType() != aura::client::WINDOW_TYPE_MENU) {
        continue;
      }
      aura::Window* hit_test_window =
          child->parent() && child->parent()->targeter() ? child->parent()
                                                         : child;
      if (!hit_test_window->targeter()) {
        continue;
      }
      gfx::Rect hit_test_rect_in_parent;
      gfx::Rect touch_rect;
      if (hit_test_window->targeter()->GetHitTestRects(
              hit_test_window, &hit_test_rect_in_parent, &touch_rect) &&
          hit_test_rect_in_parent != hit_test_window->bounds()) {
        unbounded_window = child;
        hit_test_bounds = hit_test_rect_in_parent;
        hit_test_bounds.Offset(hit_test_window->GetBoundsInScreen().origin() -
                               hit_test_window->bounds().origin());
        return true;
      }
    }
    return false;
  }));

  const gfx::Rect unbounded_bounds = unbounded_window->GetBoundsInScreen();
  EXPECT_LT(unbounded_bounds.y(), hit_test_bounds.y());

  views::Button* new_tab_button =
      BrowserElementsViews::From(browser())->GetViewAs<views::Button>(
          kNewTabButtonElementId);
  ASSERT_TRUE(new_tab_button);
  const gfx::Rect button_bounds = new_tab_button->GetBoundsInScreen();
  const gfx::Rect shadow_overlap =
      gfx::IntersectRects(button_bounds, unbounded_bounds);
  ASSERT_FALSE(shadow_overlap.IsEmpty())
      << "Expected new tab button " << button_bounds.ToString()
      << " to overlap unbounded shadow bounds " << unbounded_bounds.ToString();

  // A point on the button, over the shadow but outside the hit-test area.
  const gfx::Point target_point(button_bounds.CenterPoint().x(),
                                shadow_overlap.CenterPoint().y());
  ASSERT_TRUE(unbounded_bounds.Contains(target_point));
  ASSERT_FALSE(hit_test_bounds.Contains(target_point));

  ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(target_point));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return new_tab_button->GetState() == views::Button::STATE_HOVERED;
  })) << "New tab button did not become hovered through unbounded shadow";

  const int initial_tab_count = browser()->GetTabStripModel()->count();
  ASSERT_TRUE(ui_test_utils::SendMouseEventsSync(
      ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP));
  EXPECT_TRUE(WaitForJs(kDropdownClosed));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return browser()->GetTabStripModel()->count() == initial_tab_count + 1;
  }));
}
#endif  // defined(USE_AURA)

// Enables the dropdown footer Lens icon so tests can exercise mouse interaction
// with controls below the location-bar viewport.
class OmniboxPopupLocationBarHostEntrypointFocusTest
    : public OmniboxPopupLocationBarHostTest {
 public:
  OmniboxPopupLocationBarHostEntrypointFocusTest() {
    entrypoint_feature_list_.InitWithFeaturesAndParameters(
        {{omnibox::kWebUIOmniboxAskGAboutThisPage,
          {{"Omnibox_AskGLensIcon", "true"}}}},
        {});
  }

 protected:
  static constexpr char kComposeButtonJs[] =
      "sb.shadowRoot.querySelector('#composeButton')";
  static constexpr char kEntrypointJs[] =
      "sb.shadowRoot.querySelector('omnibox-popup-contextual-entrypoint')";

  static std::string PlusHostJs() {
    return std::string(kEntrypointJs) +
           "?.shadowRoot?.querySelector('#context')"
           "?.shadowRoot?.querySelector("
           "'cr-composebox-contextual-entrypoint-button')";
  }

  static std::string PlusButtonJs() {
    return PlusHostJs() + "?.shadowRoot?.querySelector('#entrypoint')";
  }

  static std::string LensHostJs() {
    return std::string(kEntrypointJs) +
           "?.shadowRoot?.querySelector('#lensSearchIcon')";
  }

  static std::string LensButtonJs() {
    return LensHostJs() + "?.shadowRoot?.querySelector('#lensIcon')";
  }

  void EnableContextualEntrypointEligibility() {
    auto* aim_service =
        AimEligibilityServiceFactory::GetForProfile(browser()->GetProfile());
    ASSERT_TRUE(aim_service);
    omnibox::AimEligibilityResponse response;
    response.set_is_eligible(true);
    response.set_is_fusebox_eligible(true);
    response.set_is_cobrowse_eligible(true);
    auto* config = response.mutable_searchbox_config();
    config->mutable_rule_set();
    auto* tool_config = config->add_tool_configs();
    tool_config->set_tool(omnibox::TOOL_MODE_DEEP_SEARCH);
    tool_config->mutable_rule()->set_allow_all_input_types(true);
    config->add_input_type_configs()->set_input_type(
        omnibox::INPUT_TYPE_LENS_IMAGE);
    config->add_input_type_configs()->set_input_type(
        omnibox::INPUT_TYPE_LENS_FILE);
    config->add_input_type_configs()->set_input_type(
        omnibox::INPUT_TYPE_BROWSER_TAB);
    aim_service->SetEligibilityResponseForDebugging(
        base::Base64Encode(response.SerializeAsString()));
  }

  gfx::Point JsPointToScreen(const std::string& js_point_body) {
    const content::EvalJsResult res = Eval(js_point_body);
    const base::DictValue& dict = res.ExtractDict();
    return web_view()->GetBoundsInScreen().origin() +
           gfx::Vector2d(base::ClampRound(dict.FindDouble("x").value()),
                         base::ClampRound(dict.FindDouble("y").value()));
  }

  gfx::Point GetElementCenterInScreen(const std::string& js_element_expr) {
    return JsPointToScreen(
        "const r = (" + js_element_expr +
        ").getBoundingClientRect();"
        "return {x: r.left + r.width / 2, y: r.top + r.height / 2};");
  }

  // Returns a point on the empty footer background between `+` and `#lensIcon`.
  // That spot sits inside `#inputWrapper` (keeping the dropdown open), outside
  // `#input`, clear of the `+`-anchored menu, and off any focusable control so
  // a platform-reposted press on Windows cannot mask a focus steal.
  gfx::Point GetFooterDismissPointInScreen() {
    return JsPointToScreen(
        "const ctx = (" + PlusButtonJs() +
        ").getBoundingClientRect();"
        "const lens = (" +
        LensButtonJs() +
        ").getBoundingClientRect();"
        "return {x: ctx.right + (lens.left - ctx.right) * 0.75, "
        "y: (lens.top + lens.bottom) / 2};");
  }

  void ClickPoint(const gfx::Point& point, gfx::NativeWindow window) {
    ASSERT_TRUE(ui_test_utils::SendMouseMoveSync(point, window));
    ASSERT_TRUE(ui_test_utils::SendMouseEventsSync(ui_controls::LEFT,
                                                   ui_controls::DOWN, window));
    ASSERT_TRUE(ui_test_utils::SendMouseEventsSync(ui_controls::LEFT,
                                                   ui_controls::UP, window));
  }

  void WaitForTwoAnimationFrames() {
    ASSERT_EQ(true, Eval("await new Promise(r => requestAnimationFrame(() => "
                         "requestAnimationFrame(r))); return true;"));
  }

  gfx::NativeWindow WaitForUnboundedWindow() {
#if defined(USE_AURA)
    aura::Window* owner =
        popup_contents()->GetRenderWidgetHostView()->GetNativeView();
    if (!base::test::RunUntil(
            [&] { return !wm::GetTransientChildren(owner).empty(); })) {
      return gfx::NativeWindow();
    }
    return wm::GetTransientChildren(owner).back();
#elif BUILDFLAG(IS_MAC)
    gfx::NativeWindow browser_window =
        browser_view()->GetWidget()->GetNativeWindow();
    gfx::NativeWindow unbounded_window;
    if (!base::test::RunUntil([&] {
          unbounded_window =
              omnibox_test_mac::GetUnboundedSurfaceWindow(browser_window);
          return static_cast<bool>(unbounded_window);
        })) {
      return gfx::NativeWindow();
    }
    return unbounded_window;
#else
    return gfx::NativeWindow();
#endif
  }

  gfx::Rect GetUnboundedWindowBoundsInScreen(
      gfx::NativeWindow unbounded_window) {
#if defined(USE_AURA)
    return unbounded_window->GetBoundsInScreen();
#elif BUILDFLAG(IS_MAC)
    return omnibox_test_mac::GetWindowBoundsInScreen(unbounded_window);
#else
    return gfx::Rect();
#endif
  }

  void OpenDropdownWithEntrypointAndLens(gfx::NativeWindow& unbounded_window) {
    ASSERT_NO_FATAL_FAILURE(EnableContextualEntrypointEligibility());
    NavigateTo("/title1.html");
    ASSERT_TRUE(FocusAndWaitForPopup());
    ASSERT_TRUE(ActivateBrowserWindow());
    // Wait for zero-prefix autocomplete to finish so a late result cannot reset
    // virtual-focus selection mid-test.
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return controller()->autocomplete_controller()->done(); }));
    ASSERT_TRUE(WaitForJs(
        std::string(kDropdownOpen) +
        " && (() => {"
        "const els = [" +
        kComposeButtonJs + ", " + PlusButtonJs() + ", " + LensButtonJs() +
        "];"
        "if (els.some(el => !el)) { return false; }"
        "const rects = els.map(el => el.getBoundingClientRect());"
        "return rects.every(r => r.width > 0 && r.height > 0) && "
        "rects[2].bottom > window.innerHeight;"
        "})()"));
    unbounded_window = WaitForUnboundedWindow();
    ASSERT_TRUE(unbounded_window);
    ASSERT_NO_FATAL_FAILURE(WaitForTwoAnimationFrames());
  }

  void ClickContextEntrypointAndDismissMenu(
      gfx::NativeWindow unbounded_window) {
    ASSERT_NO_FATAL_FAILURE(
        ClickPoint(GetElementCenterInScreen(PlusButtonJs()), unbounded_window));
    ASSERT_TRUE(base::test::RunUntil(
        [] { return views::MenuController::GetActiveInstance() != nullptr; }));
    ASSERT_NO_FATAL_FAILURE(
        ClickPoint(GetFooterDismissPointInScreen(), unbounded_window));
    ASSERT_TRUE(base::test::RunUntil(
        [] { return views::MenuController::GetActiveInstance() == nullptr; }));
    ASSERT_NO_FATAL_FAILURE(WaitForTwoAnimationFrames());
  }

  bool HasVirtualFocus(const std::string& js_element_expr) {
    return Eval("return (" + js_element_expr +
                ").hasAttribute('has-virtual-focus');")
        .ExtractBool();
  }

 private:
  base::test::ScopedFeatureList entrypoint_feature_list_;
};

// Regression test for b/597761379: clicking `+`, dismissing its menu, and
// pressing Tab must keep DOM focus in `#input` so Tab steps virtual focus
// instead of running native Tab traversal and shifting the unbounded surface.
IN_PROC_BROWSER_TEST_F(
    OmniboxPopupLocationBarHostEntrypointFocusTest,
    ClickingContextEntrypointAndTabDoesNotScrollUnboundedOmnibox) {
  gfx::NativeWindow unbounded_window;
  ASSERT_NO_FATAL_FAILURE(OpenDropdownWithEntrypointAndLens(unbounded_window));
  const int initial_unbounded_y =
      GetUnboundedWindowBoundsInScreen(unbounded_window).y();
  ASSERT_FALSE(HasVirtualFocus(kComposeButtonJs));

  ASSERT_NO_FATAL_FAILURE(
      ClickContextEntrypointAndDismissMenu(unbounded_window));
  PressKey(ui::DomKey::TAB, ui::DomCode::TAB, ui::VKEY_TAB);
  ASSERT_NO_FATAL_FAILURE(WaitForTwoAnimationFrames());

  EXPECT_EQ(initial_unbounded_y,
            GetUnboundedWindowBoundsInScreen(unbounded_window).y());
  EXPECT_EQ(0, Eval("return window.scrollY;"));
  EXPECT_EQ(true, Eval(std::string("return ") + kInputFocused + ";"));
  // Pure mouse clicks on `+` leave keyboard selection unchanged, so Tab
  // continues from the unselected input onto the top-row AI Mode button.
  EXPECT_TRUE(HasVirtualFocus(kComposeButtonJs));
  EXPECT_FALSE(HasVirtualFocus(LensHostJs()));

  PressKey(ui::DomKey::FromCharacter('x'), ui::DomCode::US_X, ui::VKEY_X);
  EXPECT_TRUE(WaitForJs("input.value.includes('x')"));
}

// When virtual focus is already on `+`, clicking `+`, dismissing its menu, and
// pressing Tab must advance virtual focus onto Lens without stealing DOM focus
// or shifting the unbounded surface.
IN_PROC_BROWSER_TEST_F(
    OmniboxPopupLocationBarHostEntrypointFocusTest,
    ClickingVirtuallyFocusedEntrypointAndTabFocusesLensWithoutScrolling) {
  gfx::NativeWindow unbounded_window;
  ASSERT_NO_FATAL_FAILURE(OpenDropdownWithEntrypointAndLens(unbounded_window));
  const int initial_unbounded_y =
      GetUnboundedWindowBoundsInScreen(unbounded_window).y();

  bool reached_plus = false;
  for (int i = 0; i < 20; ++i) {
    PressKey(ui::DomKey::TAB, ui::DomCode::TAB, ui::VKEY_TAB);
    ASSERT_NO_FATAL_FAILURE(WaitForTwoAnimationFrames());
    if (HasVirtualFocus(PlusHostJs())) {
      reached_plus = true;
      break;
    }
  }
  ASSERT_TRUE(reached_plus);

  ASSERT_NO_FATAL_FAILURE(
      ClickContextEntrypointAndDismissMenu(unbounded_window));
  PressKey(ui::DomKey::TAB, ui::DomCode::TAB, ui::VKEY_TAB);
  ASSERT_NO_FATAL_FAILURE(WaitForTwoAnimationFrames());

  EXPECT_EQ(initial_unbounded_y,
            GetUnboundedWindowBoundsInScreen(unbounded_window).y());
  EXPECT_EQ(0, Eval("return window.scrollY;"));
  EXPECT_EQ(true, Eval(std::string("return ") + kInputFocused + ";"));
  EXPECT_FALSE(HasVirtualFocus(PlusHostJs()));
  EXPECT_TRUE(HasVirtualFocus(LensHostJs()));

  PressKey(ui::DomKey::FromCharacter('x'), ui::DomCode::US_X, ui::VKEY_X);
  EXPECT_TRUE(WaitForJs("input.value.includes('x')"));
}

// Regression guard for b/597761379: in the unbounded location-bar host, the
// document must have no scrollable range so scroll-into-view, focus(), or
// programmatic scrolling on controls below the location bar's viewport height
// can never shift the unbounded surface, while painting, hit testing below the
// viewport, and inner input scrolling remain intact.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostEntrypointFocusTest,
                       DocumentCannotScrollWhenDropdownOverflowsViewport) {
  gfx::NativeWindow unbounded_window;
  ASSERT_NO_FATAL_FAILURE(OpenDropdownWithEntrypointAndLens(unbounded_window));

  const gfx::Rect initial_unbounded_bounds =
      GetUnboundedWindowBoundsInScreen(unbounded_window);
  const double initial_wrapper_top =
      Eval("return wrapper.getBoundingClientRect().top;").ExtractDouble();
  ASSERT_EQ(0, Eval("return window.scrollY;"));

  // The document itself must have no scrollable overflow even while the
  // unbounded dropdown extends below `window.innerHeight`.
  EXPECT_EQ(true, Eval(R"(
    return document.documentElement.scrollHeight === window.innerHeight &&
           document.documentElement.scrollWidth === window.innerWidth;
  )"));

  // Independent scroll triggers on `#lensIcon` (below `window.innerHeight`):
  // `scrollIntoViewIfNeeded()` (as called by `CrActionMenuElement.showAt()`),
  // `scrollIntoView()` (as called by `HelpBubbleController`), `.focus()`
  // without `preventScroll`, and `window.scrollTo()`.
  struct ScrollTrigger {
    const char* name;
    std::string script;
  };
  const ScrollTrigger triggers[] = {
      {"scrollIntoViewIfNeeded",
       "(" + LensButtonJs() + ").scrollIntoViewIfNeeded(); return true;"},
      {"scrollIntoView",
       "(" + LensButtonJs() +
           ").scrollIntoView({block: 'nearest', inline: 'nearest'}); "
           "return true;"},
      {"focus", "(" + LensButtonJs() + ").focus(); return true;"},
      {"window.scrollTo", "window.scrollTo(0, 100); return true;"},
  };
  for (const auto& trigger : triggers) {
    SCOPED_TRACE(trigger.name);
    ASSERT_EQ(true, Eval(trigger.script));
    ASSERT_NO_FATAL_FAILURE(WaitForTwoAnimationFrames());
    EXPECT_EQ(0, Eval("return window.scrollY;"));
    EXPECT_EQ(0, Eval("return document.documentElement.scrollTop;"));
    EXPECT_EQ(0, Eval("return document.body.scrollTop;"));
    EXPECT_DOUBLE_EQ(
        initial_wrapper_top,
        Eval("return wrapper.getBoundingClientRect().top;").ExtractDouble());
    EXPECT_EQ(initial_unbounded_bounds,
              GetUnboundedWindowBoundsInScreen(unbounded_window));
  }

  // Restore focus to `#input` and verify hit testing below `window.innerHeight`
  // still reaches the unbounded dropdown (`+` button) and inner `<input>`
  // horizontal scrolling still works.
  ASSERT_EQ(true, Eval("sb.focusInput(); return true;"));
  ASSERT_NO_FATAL_FAILURE(
      ClickContextEntrypointAndDismissMenu(unbounded_window));
  EXPECT_EQ(initial_unbounded_bounds,
            GetUnboundedWindowBoundsInScreen(unbounded_window));

  EXPECT_EQ(true, Eval(R"(
    input.value = 'a'.repeat(500);
    input.scrollLeft = input.scrollWidth;
    return input.scrollWidth > input.clientWidth && input.scrollLeft > 0;
  )"));
}

// Leaving the AI Mode popup with a draft returns focus and text to the
// location-bar-hosted omnibox with the caret at the end of the draft instead of
// restoring the prior URL's selection saved when hiding the host's content.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostTest,
                       LeavingAiModeRestoresDraftWithCaretAtEnd) {
  NavigateTo("/title1.html");
  FocusAndWaitForPopup();
  ASSERT_TRUE(
      WaitForJs("input.selectionStart === 0 && "
                "input.selectionEnd === input.value.length"));
  ASSERT_TRUE(ActivateBrowserWindow());

  controller()->popup_state_manager()->SetPopupState(OmniboxPopupState::kAim);
  OmniboxPopupAimPresenter* aim_presenter =
      location_bar()->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(aim_presenter);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !location_bar()->in_popup_state_transition() &&
           aim_presenter->IsShown() && aim_presenter->GetWidget() &&
           aim_presenter->GetWidget()->IsVisible() &&
           aim_presenter->GetWidget()->IsActive();
  }));
  content::WebContents* aim_contents =
      aim_presenter->GetWebUIContent()->GetWebContents();
  ASSERT_TRUE(aim_contents);
  ASSERT_TRUE(content::WaitForLoadStop(aim_contents));
  OmniboxPopupUI* popup_ui =
      (aim_contents->GetWebUI() && aim_contents->GetWebUI()->GetController())
          ? aim_contents->GetWebUI()->GetController()->GetAs<OmniboxPopupUI>()
          : nullptr;
  ASSERT_TRUE(popup_ui);
  // Wait for both AI Mode Mojo handlers to bind (which proves the browser
  // bound the handler and queued `OnPopupShown`, not that `onPopupShown_()`
  // has run in the renderer yet) and for browser-side view focus.
  // `ReadyForInputObserver` then waits for `RenderWidgetHostImpl`'s
  // `InputRouter` to exit post-navigation paint-holding so `SimulateKeyPress`
  // does not drop Escape. Renderer `onPopupShown_()` execution and cross-pipe
  // `SetPageFocus(true)` are waited for explicitly below before typing.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return popup_ui->popup_aim_handler() && popup_ui->composebox_handler() &&
           aim_contents->GetRenderWidgetHostView() &&
           aim_contents->GetRenderWidgetHostView()->HasFocus();
  }));
  content::ReadyForInputObserver(aim_contents).Wait();

  // Wait for `onPopupShown_()` (`addSearchContext()` -> `queryAutocomplete()`
  // sets `activeQueryId >= 0` from its `-1` initial state while
  // `firstUpdated()` and `connectedCallback()` leave it `-1`), native-to-Blink
  // focus, and the page's own focus on `#input`.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return content::EvalJs(aim_contents, R"((async () => {
             await customElements.whenDefined('omnibox-aim-app');
             await customElements.whenDefined('cr-omnibox-composebox');
             await customElements.whenDefined('cr-composebox-input');
             const aimApp = document.querySelector('omnibox-aim-app');
             await aimApp?.updateComplete;
             const composebox =
                 aimApp?.shadowRoot?.querySelector('#composebox');
             await composebox?.updateComplete;
             const crInput =
                 composebox?.shadowRoot?.querySelector('cr-composebox-input');
             await crInput?.updateComplete;
             const aimInput = crInput?.shadowRoot?.querySelector('#input');
             return !!aimInput && composebox.activeQueryId >= 0 &&
                 document.hasFocus() && document.activeElement === aimApp &&
                 aimApp.shadowRoot?.activeElement === composebox &&
                 composebox.shadowRoot?.activeElement === crInput &&
                 crInput.shadowRoot?.activeElement === aimInput;
           })())") == true;
  }));

  ASSERT_EQ(true, content::EvalJs(aim_contents, R"((async () => {
    const aimApp = document.querySelector('omnibox-aim-app');
    const composebox = aimApp.shadowRoot.querySelector('#composebox');
    const crInput = composebox.shadowRoot.querySelector('cr-composebox-input');
    const aimInput = crInput.shadowRoot.querySelector('#input');
    const draft = 'draft';
    for (let i = 0; i < draft.length; i++) {
      aimInput.value = draft.substring(0, i + 1);
      aimInput.dispatchEvent(
          new Event('input', {bubbles: true, composed: true}));
    }
    await composebox.updateComplete;
    await crInput.updateComplete;
    return composebox.input === draft && aimInput.value === draft;
  })())"));

  content::SimulateKeyPress(aim_contents, ui::DomKey::ESCAPE,
                            ui::DomCode::ESCAPE, ui::VKEY_ESCAPE,
                            /*control=*/false, /*shift=*/false, /*alt=*/false,
                            /*command=*/false);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return popup_state() == OmniboxPopupState::kFull; }));
  ASSERT_TRUE(WaitForOmniboxRefocused());
  ASSERT_TRUE(WaitForInputValue("draft"));
  EXPECT_EQ(true, Eval("return input.selectionStart === 5 && "
                       "input.selectionEnd === 5;"))
      << "selection=[" << Eval("return input.selectionStart;") << ","
      << Eval("return input.selectionEnd;") << "]";
}

// Tests moving the hosted page between browser windows with
// `kOmniboxWebUIPopupShareAcrossWindows` enabled so the page rebuilds its app
// over `WindowSessionClient`.
class OmniboxPopupLocationBarHostMoveInteractiveTest
    : public OmniboxPopupLocationBarHostTest {
 public:
  OmniboxPopupLocationBarHostMoveInteractiveTest() {
    share_feature_list_.InitAndEnableFeature(
        omnibox::kOmniboxWebUIPopupShareAcrossWindows);
  }

 private:
  base::test::ScopedFeatureList share_feature_list_;
};

// A page whose dropdown has been open in one window keeps working after its
// `WebContents` moves to another window's host: the omnibox there focuses it,
// typing reaches that window's edit model, and the dropdown pops out into an
// unbounded window of that browser window.
IN_PROC_BROWSER_TEST_F(OmniboxPopupLocationBarHostMoveInteractiveTest,
                       MovedPageOpensDropdownInOtherWindow) {
  BrowserWindowInterface* const first_browser = browser();
  content::WebContents* const contents = FocusAndWaitForPopup();
  ASSERT_TRUE(contents);
  TypeAndWaitForDropdown("foo");
  OmniboxEditModel* const first_edit_model = edit_model();
  OmniboxPopupLocationBarHost* const first_host = host();

  // Close the omnibox without leaving a draft, which would keep the host
  // shown.
  ASSERT_EQ(true, Eval(R"(
    input.value = '';
    input.dispatchEvent(new InputEvent('input', {
      inputType: 'deleteContentBackward', bubbles: true, composed: true}));
    return true;)"));
  ASSERT_TRUE(WaitForJs(kDropdownClosed));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return first_edit_model->user_text().empty(); }));
  BlurToWebContents();
  ASSERT_TRUE(WaitForPopupClosed());
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return first_host->CanReleaseWebUIContents(); }));

  // Open a second window without letting the pool move `first_host`'s page on
  // activation, close its omnibox, and drop any page it created.
  {
    base::ScopedClosureRunner release_blocker =
        first_host->BlockReleaseForTesting();
    BrowserWindowInterface* const second_browser = CreateBrowser(GetProfile());
    ui_test_utils::WaitUntilBrowserBecomeActive(second_browser);
    SetBrowser(second_browser);
    BlurToWebContents();
    ASSERT_TRUE(WaitForPopupClosed());
    ASSERT_TRUE(base::test::RunUntil([&] { return !host()->IsShown(); }));
    if (host()->GetWebUIContent()) {
      host()->ReleaseWebUIContents();
    }
  }
  ASSERT_FALSE(popup_contents());

  host()->AdoptWebUIContents(first_host->ReleaseWebUIContents());

  ASSERT_TRUE(ActivateBrowserWindow());
  EXPECT_EQ(contents, FocusAndWaitForPopup());
  EXPECT_EQ(location_bar(), web_view()->parent());
  EXPECT_TRUE(WaitForJs(kInputFocused));
  TypeAndWaitForDropdown("bar");
  EXPECT_EQ(u"bar", edit_model()->user_text());
  EXPECT_TRUE(first_edit_model->user_text().empty());
#if defined(USE_AURA)
  // The unbounded window is a transient child of the page's native view, which
  // is now contained in the second browser window.
  EXPECT_TRUE(
      browser_view()->GetNativeWindow()->Contains(contents->GetNativeView()));
#endif  // defined(USE_AURA)

  // The first window fell back to its native omnibox, and focusing its omnibox
  // loads a new page while the second window's page is pinned.
  base::ScopedClosureRunner second_blocker = host()->BlockReleaseForTesting();
  SetBrowser(first_browser);
  EXPECT_FALSE(location_bar()->IsFullWebUiOmniboxReady());
  EXPECT_FALSE(popup_contents());
  ASSERT_TRUE(ActivateBrowserWindow());
  content::WebContents* const new_contents = FocusAndWaitForPopup();
  ASSERT_TRUE(new_contents);
  EXPECT_NE(contents, new_contents);
}
