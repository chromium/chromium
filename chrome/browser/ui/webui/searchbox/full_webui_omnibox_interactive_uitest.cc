// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/base64.h"
#include "base/callback_list.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/base_i18n_switches.h"
#include "base/i18n/rtl.h"
#include "base/json/string_escape.h"
#include "base/memory/ref_counted.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/observer_list.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/thread_annotations.h"
#include "base/threading/thread_restrictions.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/bookmarks/bookmark_parent_folder.h"
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/animation/browser_animation_controller.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "chrome/browser/ui/extensions/settings_api_bubble_helpers.h"
#include "chrome/browser/ui/find_bar/find_bar.h"
#include "chrome/browser/ui/find_bar/find_bar_controller.h"
#include "chrome/browser/ui/immersive/immersive_mode_controller.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/ai_mode_page_action_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_view.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/organizer/organizer_panel_controller.h"
#include "chrome/browser/ui/tabs/organizer/organizer_panel_utils.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/animations/organizer_panel_animations.h"
#include "chrome/browser/ui/views/bookmarks/bookmark_bar_view.h"
#include "chrome/browser/ui/views/bookmarks/bookmark_bubble_view.h"
#include "chrome/browser/ui/views/find_bar_host.h"
#include "chrome/browser/ui/views/find_bar_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/frame/top_container_view.h"
#include "chrome/browser/ui/views/frame/vertical_tab_strip_region_view.h"
#include "chrome/browser/ui/views/interaction/browser_elements_views.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/location_bar/omnibox_popup_file_selector.h"
#include "chrome/browser/ui/views/omnibox/full_webui_omnibox_frame.h"
#include "chrome/browser/ui/views/omnibox/omnibox_context_menu_mixin.h"
#include "chrome/browser/ui/views/omnibox/omnibox_full_popup_webui_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_aim_presenter.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_full_presenter.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_host.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_base.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_delegate.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_view_full_webui.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_view_webui.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_base_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_view_views.h"
#include "chrome/browser/ui/views/omnibox/rounded_omnibox_results_frame.h"
#include "chrome/browser/ui/views/omnibox/webui_readonly_omnibox.h"
#include "chrome/browser/ui/views/tabs/dragging/tab_drag_controller.h"
#include "chrome/browser/ui/views/tabs/organizer/organizer_panel_host.h"
#include "chrome/browser/ui/views/tabs/organizer/organizer_panel_view.h"
#include "chrome/browser/ui/views/tabs/organizer/organizer_tray_view.h"
#include "chrome/browser/ui/views/tabs/tab_strip.h"
#include "chrome/browser/ui/views/toolbar/reload_button.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_utils.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_handler.h"
#include "chrome/browser/ui/webui/searchbox/searchbox_interactive_test_mixin.h"
#include "chrome/browser/ui/webui/test_support/webui_interactive_test_mixin.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/search_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "chrome/test/interaction/tracked_element_webcontents.h"
#include "chrome/test/interaction/webcontents_interaction_test_util.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node_data.h"
#include "components/bookmarks/browser/bookmark_utils.h"
#include "components/bookmarks/common/bookmark_bar_visibility_state.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/find_in_page/find_tab_helper.h"
#include "components/google/core/common/google_switches.h"
#include "components/google/core/common/google_util.h"
#include "components/history/core/browser/history_service.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/browser/aim_eligibility_service_features.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/omnibox_client.h"
#include "components/omnibox/browser/omnibox_popup_selection.h"
#include "components/omnibox/browser/omnibox_pref_names.h"
#include "components/omnibox/browser/omnibox_text_util.h"
#include "components/omnibox/browser/page_classification_functions.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/search_engines_switches.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/strings/grit/components_strings.h"
#include "components/unified_consent/pref_names.h"
#include "content/public/browser/favicon_status.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/common/drop_data.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/scoped_accessibility_mode_override.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/text_input_test_utils.h"
#include "content/public/test/url_loader_interceptor.h"
#include "extensions/common/extension.h"
#include "extensions/test/test_extension_dir.h"
#include "net/base/url_util.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/page/drag_operation.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "third_party/metrics_proto/omnibox_input_type.pb.h"
#include "third_party/omnibox_proto/aim_eligibility_response.pb.h"
#include "third_party/omnibox_proto/groups.pb.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_enum_util.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_event_generator.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/ax_node_id_forward.h"
#include "ui/accessibility/ax_tree_id.h"
#include "ui/accessibility/platform/browser_accessibility.h"
#include "ui/accessibility/platform/browser_accessibility_manager.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/clipboard_monitor.h"
#include "ui/base/clipboard/clipboard_observer.h"
#include "ui/base/clipboard/clipboard_sequence_number_token.h"
#include "ui/base/clipboard/clipboard_url_info.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/dragdrop/drop_target_event.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/base/emoji/emoji_panel_helper.h"
#include "ui/base/interaction/state_observer.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/base/ozone_buildflags.h"
#include "ui/base/test/ui_controls.h"
#include "ui/base/ui_base_features.h"
#include "ui/compositor/layer.h"
#include "ui/display/screen.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/event_utils.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/render_text.h"
#include "ui/gfx/text_constants.h"
#include "ui/shell_dialogs/fake_select_file_dialog.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "ui/strings/grit/ui_strings.h"
#include "ui/touch_selection/touch_editing_controller.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/button/menu_button.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/controls/menu/menu_delegate.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/menu_separator.h"
#include "ui/views/controls/menu/submenu_view.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/controls/textfield/textfield_test_api.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/layout/flex_layout_types.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/widget/widget_observer.h"
#include "url/url_constants.h"

#if defined(USE_AURA)
#include "chrome/test/base/drag_and_drop_test_utils.h"  // nogncheck
#include "ui/aura/client/drag_drop_client.h"
#include "ui/aura/client/drag_drop_client_observer.h"
#include "ui/aura/env.h"
#include "ui/aura/input_state_lookup.h"
#include "ui/aura/test/env_test_helper.h"
#include "ui/aura/window.h"
#include "ui/events/test/event_generator.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/ash_element_identifiers.h"
#include "chrome/browser/ui/views/bubble/webui_bubble_dialog_view.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/ui/views/frame/immersive_mode_controller_mac.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_native_widget_mac_test_util.h"
#endif

#if BUILDFLAG(IS_LINUX)
#include "ui/views/widget/desktop_aura/desktop_window_tree_host_platform.h"
#endif

#if BUILDFLAG(ENABLE_DICE_SUPPORT) && !BUILDFLAG(IS_MAC)
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"            // nogncheck
#include "chrome/browser/profiles/profile_manager.h"    // nogncheck
#include "chrome/browser/profiles/profile_test_util.h"  // nogncheck
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"  // nogncheck
#include "chrome/browser/ui/signin/signin_view_controller.h"  // nogncheck
#include "chrome/browser/ui/webui/signin/signin_url_utils.h"  // nogncheck
#endif

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

namespace {
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kPopupWebView);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kAimPopupWebView);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTab1);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTab2);

using DeepQuery = WebContentsInteractionTestUtil::DeepQuery;
const DeepQuery kPopupSearchbox = {"omnibox-full-app",
                                   "omnibox-popup-searchbox"};
const DeepQuery kWebUIInput = {"omnibox-full-app", "omnibox-popup-searchbox",
                               "cr-searchbox-input", "#input"};
// The `cr-searchbox-icon` at the start of the input row.
const DeepQuery kWebUIInputIcon = {"omnibox-full-app",
                                   "omnibox-popup-searchbox",
                                   "cr-searchbox-input", "#icon"};
const DeepQuery kFirstSuggestionMatch = {
    "omnibox-full-app", "omnibox-popup-searchbox", "cr-searchbox-dropdown",
    "cr-searchbox-match[match-index='1']"};
const DeepQuery kFirstSuggestionMatchPrimaryText = {
    "omnibox-full-app", "omnibox-popup-searchbox", "cr-searchbox-dropdown",
    "cr-searchbox-match[match-index='1']", "#primaryText"};
// The keyword chip on the default match, e.g. "Search kw".
const DeepQuery kDefaultMatchKeywordChip = {
    "omnibox-full-app", "omnibox-popup-searchbox", "cr-searchbox-dropdown",
    "cr-searchbox-match[match-index='0']", "#keyword"};
// The text of the default match, e.g. "query - Google Search" for the
// search-what-you-typed match.
const DeepQuery kDefaultMatchSuggestion = {
    "omnibox-full-app", "omnibox-popup-searchbox", "cr-searchbox-dropdown",
    "cr-searchbox-match[match-index='0']", "#suggestion"};
const DeepQuery kComposeButton = {"omnibox-full-app", "omnibox-popup-searchbox",
                                  "cr-searchbox-compose-button",
                                  "#composeButton"};

const DeepQuery kAimInput = {"omnibox-aim-app", "#composebox",
                             "cr-composebox-input", "#input"};
const DeepQuery kCancelIcon = {"omnibox-aim-app", "#composebox",
                               "cr-composebox-input", "#cancelIcon"};

#if !BUILDFLAG(IS_MAC)
// Observes the text on the copy-paste clipboard. The clipboard is read
// asynchronously because on Windows reads complete on a worker thread, and
// waiting for one from inside a test step never finishes.
class ContextMenuClipboardTextObserver
    : public ui::test::ObservationStateObserver<std::u16string,
                                                ui::ClipboardMonitor,
                                                ui::ClipboardObserver> {
 public:
  explicit ContextMenuClipboardTextObserver(
      ui::ClipboardMonitor* clipboard_monitor)
      : ObservationStateObserver<std::u16string,
                                 ui::ClipboardMonitor,
                                 ui::ClipboardObserver>(clipboard_monitor) {
    ReadClipboard();
  }
  ~ContextMenuClipboardTextObserver() override = default;

  // ObservationStateObserver:
  std::u16string GetStateObserverInitialState() const override {
    return initial_text_;
  }

  // ui::ClipboardObserver:
  void OnClipboardDataChanged() override { ReadClipboard(); }

 private:
  void ReadClipboard() {
    ui::Clipboard::GetForCurrentThread()->ReadText(
        ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
        base::BindOnce(&ContextMenuClipboardTextObserver::OnReadClipboard,
                       weak_ptr_factory_.GetWeakPtr()));
  }

  void OnReadClipboard(std::u16string text) {
    // If `ReadText()` completes synchronously in the constructor (e.g. on
    // ChromeOS or Wayland), `SetStateObserverStateChangedCallback()` hasn't
    // been called yet, so save the text for `GetStateObserverInitialState()`.
    initial_text_ = text;
    OnStateObserverStateChanged(std::move(text));
  }

  std::u16string initial_text_;
  base::WeakPtrFactory<ContextMenuClipboardTextObserver> weak_ptr_factory_{
      this};
};

DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ContextMenuClipboardTextObserver,
                                    kContextMenuClipboardText);
#endif  // !BUILDFLAG(IS_MAC)

// Non-nesting delay observer for Kombucha sequences. Avoids spinning a nested
// `base::RunLoop` inside a `Do()` step, which on macOS can deadlock
// `MessagePumpCFRunLoopBase::delayed_work_timer_` when the step runs inside
// `RunDelayedWorkTimer()`.
class DelayElapsedStateObserver : public ui::test::StateObserver<bool> {
 public:
  explicit DelayElapsedStateObserver(base::TimeDelta delay) {
    timer_.Start(FROM_HERE, delay,
                 base::BindOnce(&DelayElapsedStateObserver::OnTimerFired,
                                base::Unretained(this)));
  }
  ~DelayElapsedStateObserver() override = default;

  // ui::test::StateObserver<bool>:
  bool GetStateObserverInitialState() const override { return false; }

 private:
  void OnTimerFired() { OnStateObserverStateChanged(true); }

  base::OneShotTimer timer_;
};

DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(DelayElapsedStateObserver,
                                    kPopupTransitionLockoutElapsed);

#if BUILDFLAG(IS_CHROMEOS)
// Returns the first `views::Button` in the view tree rooted at `root` (searched
// depth-first, starting with `root` itself) whose tooltip is `tooltip`, or null
// if there is none. Icon-only buttons, such as the app menu's full screen
// button, have no element identifier, but their tooltip identifies them.
views::Button* FindButtonByTooltip(views::View* root,
                                   std::u16string_view tooltip) {
  if (auto* button = views::AsViewClass<views::Button>(root);
      button && button->GetTooltipText() == tooltip) {
    return button;
  }
  for (views::View* child : root->children()) {
    if (views::Button* found = FindButtonByTooltip(child, tooltip)) {
      return found;
    }
  }
  return nullptr;
}
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace

class FullWebUIOmniboxInteractiveTestBase
    : public SearchboxInteractiveTestMixin<
          WebUiInteractiveTestMixin<InteractiveBrowserTest>> {
 public:
  FullWebUIOmniboxInteractiveTestBase() {
    // Start on the NTP, like a real new window, rather than about:blank. Tests
    // that need a different first page navigate there explicitly.
    set_open_about_blank_on_browser_launch(false);
    // By default, `interactive_ui_tests` asserts `BringBrowserWindowToFront()`
    // succeeds during setup. However, this can return false when the WebUI
    // popup already holds foreground focus in its separate widget, so we
    // explicitly activate the browser and ignore the return value.
    set_global_browser_set_up_function(
        [](const BrowserWindowInterface* browser) {
          BrowserView::GetBrowserViewForBrowser(browser)->Activate();
          (void)ui_test_utils::BringBrowserWindowToFront(browser);
          return true;
        });
  }
  ~FullWebUIOmniboxInteractiveTestBase() override = default;

  void TearDownOnMainThread() override {
    // `second_browser_` is owned by the browser list and destroyed in
    // `InProcessBrowserTest::QuitBrowsers()`, which runs after this. Clear it
    // first so the `raw_ptr` does not dangle.
    second_browser_ = nullptr;
    non_browser_window_.reset();
    SearchboxInteractiveTestMixin<WebUiInteractiveTestMixin<
        InteractiveBrowserTest>>::TearDownOnMainThread();
  }

 protected:
  // Returns the URL for a test web page served over HTTPS, starting the
  // embedded HTTPS test server on first use.
  GURL GetTestPageUrl(std::string_view path = "/title1.html") {
    if (!embedded_https_test_server().Started()) {
      embedded_https_test_server().SetSSLConfig(
          net::EmbeddedTestServer::CERT_OK);
      CHECK(embedded_https_test_server().Start());
    }
    return embedded_https_test_server().GetURL(path);
  }

  auto GetActivePopupWebView() {
    return base::BindLambdaForTesting([this]() -> views::View* {
      return GetPopupWebUIContentForBrowser(browser());
    });
  }

  auto CheckWebUIInputFocus(
      bool expected_focus,
      ui::ElementIdentifier popup_web_view = kPopupWebView) {
    DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kWebUIInputFocusChanged);
    StateChange focus_changed;
    focus_changed.event = kWebUIInputFocusChanged;
    focus_changed.where = kWebUIInput;
    focus_changed.test_function = base::StringPrintf(
        R"((el) => {
              let is_focused = false;
              if (el && el.ownerDocument.hasFocus()) {
                let active = el.ownerDocument.activeElement;
                while (active?.shadowRoot?.activeElement) {
                  active = active.shadowRoot.activeElement;
                }
                is_focused = (active === el);
              }
              return is_focused === %s;
            })",
        expected_focus ? "true" : "false");
    focus_changed.continue_across_navigation = true;
    return WaitForStateChange(popup_web_view, focus_changed);
  }

  auto WaitForLocationBarFocusRingHidden() {
    return PollUntil(
        [this]() {
          auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
          if (!browser_view || !browser_view->GetLocationBarView()) {
            return false;
          }
          auto* focus_ring =
              views::FocusRing::Get(browser_view->GetLocationBarView());
          return focus_ring && !focus_ring->GetVisible();
        },
        "WaitForLocationBarFocusRingHidden");
  }

  auto CheckLocationBarFocusRing(bool should_paint) {
    return Do([this, should_paint]() {
      auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
      ASSERT_TRUE(browser_view);
      auto* location_bar_view = browser_view->GetLocationBarView();
      ASSERT_TRUE(location_bar_view);
      auto* focus_ring = views::FocusRing::Get(location_bar_view);
      ASSERT_TRUE(focus_ring);
      EXPECT_EQ(focus_ring->ShouldPaintForTesting(), should_paint);
      EXPECT_EQ(focus_ring->GetVisible(), should_paint);
      EXPECT_FALSE(location_bar_view->omnibox_view()->HasFocus());
    });
  }

  auto WaitForInputWrapperFocusRing(bool expected) {
    return InAnyContext(WaitForJsConditionAt(
        kPopupWebView, kPopupSearchbox,
        base::StringPrintf(
            "(el) => {\n"
            "  const wrapper = el.shadowRoot.querySelector('#inputWrapper');\n"
            "  const boxShadow = getComputedStyle(wrapper).boxShadow;\n"
            "  if (%s) {\n"
            "    return /0px 0px 0px 1px(,|$)/.test(boxShadow) && "
            "boxShadow.includes('0px 0px 0px 1px inset');\n"
            "  }\n"
            "  return boxShadow === 'none';\n"
            "}",
            expected ? "true" : "false")));
  }

  // Returns the `OmniboxController` for the active browser, or null. Routed
  // through `LocationBar` rather than `LocationBarView` so this also works
  // when the WebUI toolbar is enabled and `GetLocationBarView()` is null.
  OmniboxController* GetOmniboxControllerForTest() {
    auto* browser_window = BrowserWindow::FromBrowser(browser());
    auto* location_bar =
        browser_window ? browser_window->GetLocationBar() : nullptr;
    return location_bar ? location_bar->GetOmniboxController() : nullptr;
  }

  auto WaitForPopupState(OmniboxPopupState expected_state) {
    return PollUntil(
        [this, expected_state]() -> bool {
          auto* controller = GetOmniboxControllerForTest();
          return controller && controller->popup_state_manager() &&
                 controller->popup_state_manager()->popup_state() ==
                     expected_state;
        },
        "WaitForPopupState");
  }

  // One-shot counterpart to `WaitForPopupState()`. Use it to assert that the
  // state hasn't changed (e.g. the popup stays open), where polling would hide
  // a transient change and turn a failure into a timeout.
  auto CheckPopupState(OmniboxPopupState expected_state) {
    return CheckResult(
        [this]() {
          return GetOmniboxControllerForTest()
              ->popup_state_manager()
              ->popup_state();
        },
        expected_state, "CheckPopupState");
  }

  // Waits until the (preloaded) WebUI popup's handler is connected, so that
  // state pushed by `SyncNativeStateToWebUI()` reaches the WebUI directly.
  auto WaitForPopupHandlerReady() {
    return PollUntil(
        [this]() -> bool {
          auto* browser_window = BrowserWindow::FromBrowser(browser());
          auto* location_bar =
              browser_window ? browser_window->GetLocationBar() : nullptr;
          auto* popup_view =
              location_bar ? location_bar->GetOmniboxPopupView() : nullptr;
          return popup_view && popup_view->IsPopupHandlerReady();
        },
        "WaitForPopupHandlerReady");
  }

  // Waits until the newly shown popup stops forwarding mouse events over the
  // location bar to the native omnibox beneath it, so that a click there
  // reaches the WebUI input.
  auto WaitForPopupToStopForwardingMouseEvents() {
    return PollUntil(
        [this]() -> bool {
          // The unbounded location bar host has no `RoundedOmniboxResultsFrame`
          // and never forwards mouse events.
          if (IsHostUnboundedInLocationBar()) {
            return true;
          }
          for (views::View* view = GetActivePopupWebView().Run(); view;
               view = view->parent()) {
            if (auto* frame =
                    views::AsViewClass<RoundedOmniboxResultsFrame>(view)) {
              return !frame->forward_mouse_events();
            }
          }
          return false;
        },
        "WaitForPopupToStopForwardingMouseEvents");
  }

  auto CheckUserInputInProgress(bool expected) {
    return CheckResult(
        [this]() {
          return GetOmniboxControllerForTest()
              ->edit_model()
              ->user_input_in_progress();
        },
        expected, "CheckUserInputInProgress");
  }

  // Adds an active search engine with keyword `keyword`, so that typing exactly
  // `keyword` shows a tab-to-search keyword chip on the default match.
  void AddKeywordSearchEngine(const std::u16string& keyword) {
    TemplateURLService* template_url_service =
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
    search_test_utils::WaitForTemplateURLServiceToLoad(template_url_service);
    TemplateURLData data;
    data.SetShortName(keyword);
    data.SetKeyword(keyword);
    data.SetURL("https://example.com/?q={searchTerms}");
    data.is_active = TemplateURLData::ActiveStatus::kTrue;
    template_url_service->Add(std::make_unique<TemplateURL>(data));
  }

  // Waits until `OmniboxEditModel::is_keyword_selected()` matches `expected`.
  auto WaitForEditModelKeywordSelected(bool expected) {
    return PollUntil(
        [this, expected]() -> bool {
          auto* controller = GetOmniboxControllerForTest();
          return controller && controller->edit_model() &&
                 controller->edit_model()->is_keyword_selected() == expected;
        },
        "WaitForEditModelKeywordSelected");
  }

  // Waits until the WebUI searchbox's keyword mode matches `expected`.
  auto WaitForWebUIKeywordMode(bool expected) {
    return WaitForJsConditionAt(
        kPopupWebView, kPopupSearchbox,
        base::StringPrintf(
            "(el) => !!el && el.keywordModeManager.isInKeywordMode === %s",
            expected ? "true" : "false"));
  }

  // Waits until `OmniboxEditModel::has_focus()` matches `expected_focus`.
  //
  // In Full WebUI mode, user text input lives in the WebUI popup, and
  // `LocationBarView::UpdateFocusBehavior()` pins `OmniboxViewViews` to
  // `FocusBehavior::NEVER` once ready. Therefore, native Views focus on
  // `OmniboxViewViews` is permanently false and cannot reflect logical focus or
  // blur. Similarly, when the WebUI toolbar is active, `WebUIReadOnlyOmnibox`
  // sets its own focus state to false during the focus handoff to the popup.
  // The cross-widget `OmniboxEditModel` is the single source of truth for
  // logical omnibox focus across both toolbar architectures and all platforms.
  auto WaitForEditModelFocus(bool expected_focus) {
    return PollUntil(
        [this, expected_focus]() -> bool {
          auto* controller = GetOmniboxControllerForTest();
          return controller && controller->edit_model() &&
                 controller->edit_model()->has_focus() == expected_focus;
        },
        "WaitForEditModelFocus");
  }

  // One-shot counterpart to `WaitForEditModelFocus()`. Use it to assert that
  // focus hasn't changed, where polling would hide a transient change and turn
  // a failure into a timeout.
  auto CheckEditModelFocus(bool expected_focus) {
    return CheckResult(
        [this]() {
          return GetOmniboxControllerForTest()->edit_model()->has_focus();
        },
        expected_focus, "CheckEditModelFocus");
  }

  // Checks that the native Views omnibox does not have focus, since in Full
  // WebUI mode text input lives in the popup. With the WebUI toolbar there is
  // no `LocationBarView` or Views omnibox (and `kOmniboxElementId` identifies a
  // `ui::TrackedElementWebUI`), so there is nothing to check. This checks for
  // the view rather than the feature, since some platforms (e.g. ChromeOS)
  // keep the Views toolbar even when `features::kWebUIToolbar` is enabled.
  auto CheckNativeOmniboxViewUnfocused() {
    return CheckResult(
        [this]() {
          auto* location_bar_view =
              BrowserView::GetBrowserViewForBrowser(browser())
                  ->GetLocationBarView();
          if (!location_bar_view) {
            return false;
          }
          CHECK(location_bar_view->omnibox_view());
          return location_bar_view->omnibox_view()->HasFocus();
        },
        false, "CheckNativeOmniboxViewUnfocused");
  }

  // Returns the Views-side view that hosts the location bar. With the WebUI
  // toolbar there is no `LocationBarView`; the location bar lives inside the
  // toolbar's WebView, so that WebView is the closest Views equivalent. This
  // checks for the view rather than the feature, since some platforms (e.g.
  // ChromeOS) keep the Views toolbar even when `features::kWebUIToolbar` is
  // enabled.
  views::View* GetLocationBarHostView() {
    auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
    if (!browser_view) {
      return nullptr;
    }
    if (auto* webui_toolbar = browser_view->toolbar_button_provider()
                                  ->GetWebUIToolbarViewForTesting()) {
      return webui_toolbar;
    }
    return browser_view->GetLocationBarView();
  }

  // Asserts coherent omnibox focus across backend edit model, native views,
  // and WebUI DOM input.
  auto WaitForOmniboxFocus(bool expected_focus) {
    if (expected_focus) {
      return Steps(WaitForEditModelFocus(true),
                   InAnyContext(CheckWebUIInputFocus(true)),
                   CheckNativeOmniboxViewUnfocused());
    }
    return Steps(WaitForEditModelFocus(false),
                 CheckNativeOmniboxViewUnfocused());
  }

  // Asserts that an open/visible popup is unfocused (e.g. when an uncommitted
  // draft keeps the popup header visible after clicking outside):
  // 1. The C++ edit model has released logical focus.
  // 2. The WebUI searchbox DOM input has lost focus (caret no longer blinks).
  // 3. The native OmniboxViewViews textfield does not retain focus.
  auto WaitForVisibleOmniboxUnfocused() {
    return Steps(WaitForEditModelFocus(false),
                 InAnyContext(CheckWebUIInputFocus(false)),
                 CheckNativeOmniboxViewUnfocused());
  }

  // Counterparts to `WaitForOmniboxFocus()` and
  // `WaitForVisibleOmniboxUnfocused()` that check the edit model focus once
  // instead of polling. Use them to assert that focus hasn't changed. The WebUI
  // DOM focus lives in the renderer, so that part still waits.
  auto CheckOmniboxFocus(bool expected_focus) {
    if (expected_focus) {
      return Steps(CheckEditModelFocus(true),
                   InAnyContext(CheckWebUIInputFocus(true)),
                   CheckNativeOmniboxViewUnfocused());
    }
    return Steps(CheckEditModelFocus(false), CheckNativeOmniboxViewUnfocused());
  }

  auto CheckVisibleOmniboxUnfocused() {
    return Steps(CheckEditModelFocus(false),
                 InAnyContext(CheckWebUIInputFocus(false)),
                 CheckNativeOmniboxViewUnfocused());
  }

  // Waits for the popup to be shown, in its popup widget or, when
  // `IsHostUnboundedInLocationBar()`, in the location bar.
  auto WaitForPopupShown() {
    return Steps(InAnyContext(
        WaitForShow(OmniboxFullPopupWebUIContent::kContentElementId)));
  }

  // Waits for the popup to be hidden, in its popup widget or, when
  // `IsHostUnboundedInLocationBar()`, in the location bar.
  auto WaitForPopupHidden() {
    return Steps(InAnyContext(
        WaitForHide(OmniboxFullPopupWebUIContent::kContentElementId)));
  }

  // Runs `step` in the popup's context: its popup widget's or, when
  // `IsHostUnboundedInLocationBar()`, the browser window's.
  template <typename S>
  MultiStep InPopupContext(S step) {
    return InSameContextAs(OmniboxFullPopupWebUIContent::kContentElementId,
                           std::move(step));
  }

  // Sends a key press to the window that holds the focused popup: its popup
  // widget or, when `IsHostUnboundedInLocationBar()`, the browser window. The
  // popup may hide in response.
  auto SendPopupKeyPress(ui::KeyboardCode key, int flags) {
    return Steps(InAnyContext(
        SendKeyPress(OmniboxFullPopupWebUIContent::kContentElementId, key,
                     flags)
            .SetMustRemainVisible(false)));
  }

  auto WaitForPopupReady() {
    return Steps(WaitForPopupShown(),
                 InAnyContext(InstrumentNonTabWebView(kPopupWebView,
                                                      GetActivePopupWebView())),
                 InSameContext(WaitForWebContentsReady(
                     kPopupWebView, GURL(chrome::kChromeUIOmniboxPopupURL))),
                 WaitForOmniboxFocus(true));
  }

  auto WaitForWebUIInputValue(
      const std::string& expected_value,
      ui::ElementIdentifier popup_web_view = kPopupWebView) {
    DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kWebUIInputValueChanged);
    StateChange value_changed;
    value_changed.event = kWebUIInputValueChanged;
    value_changed.where = kWebUIInput;
    value_changed.test_function = base::StringPrintf(
        "(el) => el && el.value === '%s'", expected_value.c_str());
    value_changed.continue_across_navigation = true;
    return WaitForStateChange(popup_web_view, value_changed);
  }

  auto InputWebUIText(const std::string& text) {
    return Steps(InAnyContext(ExecuteJsAt(kPopupWebView, kWebUIInput,
                                          base::StringPrintf(R"(el => {
               const fullText = '%s';
               for (let i = 0; i < fullText.length; i++) {
                 el.value = fullText.substring(0, i + 1);
                 el.setSelectionRange(i + 1, i + 1);
                 el.dispatchEvent(new Event('input'));
                 document.dispatchEvent(new Event('selectionchange'));
               }
             })",
                                                             text.c_str()))),
                 InAnyContext(WaitForWebUIInputValue(text)));
  }

  // Like an IME, sets `text` as the composition at the WebUI input's caret,
  // with the caret after it.
  auto SetWebUICompositionText(const std::u16string& text) {
    return InAnyContext(
        WithElement(kPopupWebView, [text](ui::TrackedElement* el) {
          const int caret = base::checked_cast<int>(text.length());
          content::SendImeSetCompositionTextToWidget(
              GetWidgetHost(el), text, /*ime_text_spans=*/{},
              gfx::Range::InvalidRange(), /*selection_start=*/caret,
              /*selection_end=*/caret);
        }));
  }

  // Like an IME, replaces the composition in the WebUI input with `text` and
  // commits it, with the caret after it.
  auto CommitWebUIComposition(const std::u16string& text) {
    return InAnyContext(
        WithElement(kPopupWebView, [text](ui::TrackedElement* el) {
          content::SendImeCommitTextToWidget(
              GetWidgetHost(el), text, /*ime_text_spans=*/{},
              gfx::Range::InvalidRange(), /*relative_cursor_pos=*/0);
        }));
  }

  // Returns the widget host of the instrumented WebContents `el`.
  static content::RenderWidgetHost* GetWidgetHost(ui::TrackedElement* el) {
    return AsInstrumentedWebContents(el)
        ->web_contents()
        ->GetRenderWidgetHostView()
        ->GetRenderWidgetHost();
  }

  auto PasteWebUIText(const std::string& text) {
    return Steps(InAnyContext(ExecuteJsAt(kPopupWebView, kWebUIInput,
                                          base::StringPrintf(R"(el => {
                const data = new DataTransfer();
                data.setData('text/plain', '%s');
                const event = new ClipboardEvent('paste', {
                  clipboardData: data,
                  bubbles: true,
                  cancelable: true,
                  composed: true,
                });
                el.dispatchEvent(event);
              })",
                                                             text.c_str()))),
                 InAnyContext(WaitForWebUIInputValue(text)));
  }

  auto CopyWebUIText() {
    return Steps(InAnyContext(ExecuteJsAt(kPopupWebView, kWebUIInput, R"(el => {
      el.select();
      const event = new ClipboardEvent('copy', {
        bubbles: true,
        cancelable: true,
        composed: true,
      });
      el.dispatchEvent(event);
    })")));
  }

  auto CutWebUIText() {
    return Steps(InAnyContext(ExecuteJsAt(kPopupWebView, kWebUIInput, R"(el => {
      el.select();
      const event = new ClipboardEvent('cut', {
        bubbles: true,
        cancelable: true,
        composed: true,
      });
      el.dispatchEvent(event);
    })")));
  }

  // Clicks `element` inside a popup WebView (`kPopupWebView` or
  // `kAimPopupWebView`) with a real mouse click.
  //
  // Readiness is determined by the popup itself rather than by a first-paint
  // signal: the popup presenter shows the widget only once the renderer's
  // visual state is ready, and callers wait for `element` to render before
  // clicking. The mouse is moved directly to the center of `element`.
  auto ClickPopupElement(const ui::ElementIdentifier& contents_id,
                         const DeepQuery& element) {
    return InSameContextAs(
        contents_id,
        MoveMouseTo(contents_id, DeepQueryToRelativePosition(element)),
        ClickMouse());
  }

  // Waits until `element` is rendered and lies entirely inside the viewport of
  // a popup WebView (`kPopupWebView` or `kAimPopupWebView`). The popup widget
  // resizes to fit its content after the content lays out, so an element in a
  // newly added row can have a size while it is still outside the widget, where
  // `ClickPopupElement()` can't target it.
  auto WaitForPopupElementInViewport(const ui::ElementIdentifier& contents_id,
                                     const DeepQuery& element) {
    return InAnyContext(WaitForJsConditionAt(contents_id, element, R"((el) => {
      if (!el) {
        return false;
      }
      const r = el.getBoundingClientRect();
      return r.width > 0 && r.height > 0 && r.left >= 0 && r.top >= 0 &&
             r.right <= window.innerWidth && r.bottom <= window.innerHeight;
    })"));
  }

  auto ClearWebUIText() {
    return Steps(InAnyContext(ExecuteJsAt(kPopupWebView, kWebUIInput,
                                          R"(el => {
               el.value = '';
               el.dispatchEvent(new Event('input'));
             })")),
                 InAnyContext(WaitForWebUIInputValue("")));
  }

  auto SelectAllWebUIInput() {
    return InAnyContext(
        ExecuteJsAt(kPopupWebView, kWebUIInput, "el => el.select()"));
  }

  auto CheckWebUIInputSelection(int expected_start, int expected_end) {
    DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kWebUIInputSelectionChanged);
    StateChange selection_changed;
    selection_changed.event = kWebUIInputSelectionChanged;
    selection_changed.where = kWebUIInput;
    selection_changed.test_function = base::StringPrintf(
        "(el) => el && el.selectionStart === %d && el.selectionEnd === %d",
        expected_start, expected_end);
    selection_changed.continue_across_navigation = true;
    return WaitForStateChange(kPopupWebView, selection_changed);
  }

  // Waits until the WebUI input has text, all of which is selected. Unlike
  // `CheckWebUIInputSelection()`, this doesn't need the text's length, e.g. for
  // a search results page's query or an elided URL.
  auto WaitForWebUIInputAllSelected() {
    return WaitForJsConditionAt(kPopupWebView, kWebUIInput,
                                "(el) => el && el.value.length > 0 && "
                                "el.selectionStart === 0 && "
                                "el.selectionEnd === el.value.length");
  }

  // Waits until the popup's accessibility focus, which screen readers follow,
  // is on the WebUI input rather than on an `aria-activedescendant` option,
  // with all of `expected_value` selected. Needs accessibility to be enabled.
  auto WaitForWebUIInputAccessibilityFocus(const std::string& expected_value) {
    return PollUntil(
        [this, expected_value]() {
          OmniboxPopupWebUIBaseContent* popup =
              GetPopupWebUIContentForBrowser(browser());
          content::WebContents* contents =
              popup ? popup->GetWrappedWebContents() : nullptr;
          if (!contents || !contents->GetAccessibilityRootNode()) {
            return false;
          }
          const ui::AXNodeData focus =
              content::GetFocusedAccessibilityNodeInfo(contents);
          return focus.role == ax::mojom::Role::kTextFieldWithComboBox &&
                 focus.GetStringAttribute(ax::mojom::StringAttribute::kValue) ==
                     expected_value &&
                 focus.GetIntAttribute(
                     ax::mojom::IntAttribute::kTextSelStart) == 0 &&
                 focus.GetIntAttribute(ax::mojom::IntAttribute::kTextSelEnd) ==
                     base::checked_cast<int>(expected_value.length());
        },
        "WaitForWebUIInputAccessibilityFocus");
  }

  // Sends a real key press to a popup WebView (`kPopupWebView` or
  // `kAimPopupWebView`) for each character of `text`, which must be lowercase
  // ASCII letters, digits, or spaces. Unlike `InputWebUIText()`, which sets the
  // input's value from JS, this goes through the platform's key event routing
  // to the popup widget and Blink's text editing, as real typing does.
  auto TypeWebUITextWithKeyPresses(
      std::string_view text,
      const ui::ElementIdentifier& contents_id = kPopupWebView) {
    MultiStep steps;
    for (const char c : text) {
      ui::KeyboardCode key;
      if (c == ' ') {
        key = ui::VKEY_SPACE;
      } else if (base::IsAsciiLower(c)) {
        key = static_cast<ui::KeyboardCode>(ui::VKEY_A + (c - 'a'));
      } else {
        CHECK(base::IsAsciiDigit(c));
        key = static_cast<ui::KeyboardCode>(ui::VKEY_0 + (c - '0'));
      }
      AddStep(steps, InAnyContext(SendKeyPress(contents_id, key, ui::EF_NONE)));
    }
    return steps;
  }

  // Sends a real key press to the popup that moves the caret to the start
  // (`to_start`) or end of the text, like Home/End. On macOS, where Home/End
  // scroll rather than move the caret, this is Cmd+Left/Right.
  auto PressWebUIHomeOrEndKey(bool to_start) {
#if BUILDFLAG(IS_MAC)
    return InAnyContext(SendKeyPress(kPopupWebView,
                                     to_start ? ui::VKEY_LEFT : ui::VKEY_RIGHT,
                                     ui::EF_COMMAND_DOWN));
#else
    return InAnyContext(SendKeyPress(
        kPopupWebView, to_start ? ui::VKEY_HOME : ui::VKEY_END, ui::EF_NONE));
#endif
  }

  // Sends a real Ctrl+`key` (Cmd+`key` on macOS) key press to the popup, e.g.
  // Ctrl/Cmd+A to select all.
  //
  // Waits for the popup widget to hold activation first. On macOS, AppKit
  // routes key equivalents (Cmd+key) to the key window rather than to the
  // window the event targets, and the popup only redispatches a Cmd+key the
  // renderer doesn't handle (e.g. Cmd+C to the Edit menu's Copy) while its
  // window is key. Unlike plain key presses, which reach the popup either way,
  // a Cmd+key sent while the browser window holds key status is dropped (or
  // acts on the page). The omnibox focus checks don't catch this: macOS keeps
  // the popup's WebContents active, so its input still reports DOM focus, when
  // the popup window isn't key (see `OmniboxPopupFullPresenter`).
  auto PressWebUIAcceleratorKey(ui::KeyboardCode key, int extra_flags = 0) {
    return Steps(
        PollUntil([this]() { return IsPopupActive(browser()); },
                  "WaitForPopupWidgetActive"),
        InAnyContext(SendKeyPress(kPopupWebView, key,
                                  ui::EF_PLATFORM_ACCELERATOR | extra_flags)));
  }

  // Adds `url` to history as a typed URL, so that typing a prefix of it inline
  // autocompletes it. `HistoryURLProvider` only inline autocompletes URLs that
  // were typed.
  void AddTypedUrlToHistory(const GURL& url) {
    history::HistoryService* history_service =
        HistoryServiceFactory::GetForProfile(
            browser()->GetProfile(), ServiceAccessType::EXPLICIT_ACCESS);
    ASSERT_TRUE(history_service);
    ui_test_utils::WaitForHistoryToLoad(history_service);
    history_service->AddPageWithDetails(
        url, u"Example", /*visit_count=*/1, /*typed_count=*/1,
        base::Time::Now() - base::Hours(1), /*hidden=*/false,
        history::SOURCE_BROWSED);
    // Let the history backend add the page and update the in-memory database
    // that `HistoryURLProvider` inline autocompletes from.
    content::RunAllTasksUntilIdle();
  }

  // Writes `text` to the copy/paste clipboard.
  auto WriteClipboardText(const std::u16string& text) {
    return Do([text]() {
      ui::ScopedClipboardWriter(ui::ClipboardBuffer::kCopyPaste)
          .WriteText(text);
    });
  }

  // Returns the text on the copy/paste clipboard.
  static std::u16string ReadClipboardText() {
    base::test::TestFuture<std::u16string> future;
    ui::Clipboard::GetForCurrentThread()->ReadText(
        ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
        future.GetCallback());
    CHECK(future.Wait(base::RunLoop::Type::kNestableTasksAllowed));
    return future.Take();
  }

  // Waits until the copy/paste clipboard holds `expected_text`, e.g. after the
  // WebUI hands a copy or cut off to the browser.
  auto WaitForClipboardText(const std::u16string& expected_text) {
    return PollUntil(
        [expected_text]() { return ReadClipboardText() == expected_text; },
        "WaitForClipboardText");
  }

  auto WaitForOmniboxText(const std::u16string& expected_text) {
    return PollUntil(
        [this, expected_text]() {
          auto* browser_window = BrowserWindow::FromBrowser(browser());
          if (!browser_window || !browser_window->GetLocationBar() ||
              !browser_window->GetLocationBar()->GetOmniboxView()) {
            return false;
          }
          return browser_window->GetLocationBar()
                     ->GetOmniboxView()
                     ->GetText() == expected_text;
        },
        "WaitForOmniboxText");
  }

  // Waits until the omnibox edit session has ended: the popup is closed, the
  // omnibox shows `expected_text`, and no user input is in progress.
  auto WaitForOmniboxReverted(const std::u16string& expected_text) {
    return Steps(WaitForPopupState(OmniboxPopupState::kNone),
                 WaitForOmniboxText(expected_text),
                 CheckUserInputInProgress(false));
  }

  auto CheckTabCount(int expected_count) {
    return CheckResult(
        [this]() { return browser()->tab_strip_model()->count(); },
        expected_count, "CheckTabCount");
  }

  auto CheckActiveTabIndex(int expected_index) {
    return CheckResult(
        [this]() { return browser()->tab_strip_model()->active_index(); },
        expected_index, "CheckActiveTabIndex");
  }

  // Returns whether `url` is a Google search for exactly `query`.
  static bool IsGoogleSearchFor(const GURL& url, const std::string& query) {
    std::string q;
    return google_util::IsGoogleSearchUrl(url) &&
           net::GetValueForKeyInQuery(url, "q", &q) &&
           base::UnescapeURLComponent(
               q, base::UnescapeRule::REPLACE_PLUS_WITH_SPACE) == query;
  }

  // Waits until exactly one browser window other than `browser()` is open, and
  // its active tab has committed a Google search for `query`.
  auto WaitForNewWindowWithGoogleSearch(const std::string& query) {
    return PollUntil(
        [this, query]() {
          std::vector<BrowserWindowInterface*> other_browsers;
          GlobalBrowserCollection::GetInstance()->ForEach(
              [&](BrowserWindowInterface* other_browser) {
                if (other_browser != browser()) {
                  other_browsers.push_back(other_browser);
                }
                return true;
              });
          if (other_browsers.size() != 1) {
            return false;
          }
          content::WebContents* contents =
              other_browsers[0]->GetTabStripModel()->GetActiveWebContents();
          return contents &&
                 IsGoogleSearchFor(contents->GetLastCommittedURL(), query);
        },
        "WaitForNewWindowWithGoogleSearch");
  }

  // Waits for the 100ms popup transition state lock that
  // `LocationBarView::OnPopupStateChanged` uses to suppress rapid popup
  // transitions. Uses a non-nested Kombucha state observer rather than a nested
  // `base::RunLoop` so the outer `RunLoop` can unwind out of
  // `MessagePumpCFRunLoopBase::RunDelayedWorkTimer()` on macOS before the timer
  // fires.
  // TODO(crbug.com/514810983): Remove this helper once the transition lock is
  // removed from `LocationBarView`.
  auto WaitForPopupTransitionLockout(
      base::TimeDelta delay = base::Milliseconds(150)) {
    auto steps =
        Steps(ObserveState(kPopupTransitionLockoutElapsed, std::move(delay)),
              WaitForState(kPopupTransitionLockoutElapsed, true),
              StopObservingState(kPopupTransitionLockoutElapsed));
    AddDescriptionPrefix(steps, "WaitForPopupTransitionLockout()");
    return steps;
  }

  // Opens a New Tab Page, whose permanent text is empty, and waits for the
  // focused popup.
  auto OpenNtpAndWaitForPopupReady(ui::ElementIdentifier tab_id) {
    return Steps(WaitForPopupTransitionLockout(),
                 AddInstrumentedTab(tab_id, GURL(chrome::kChromeUINewTabURL)),
                 WaitForWebContentsReady(tab_id), WaitForPopupReady());
  }

  auto SwitchTab(ui::ElementIdentifier tab_strip, int tab_index) {
    return Steps(SelectTab(tab_strip, tab_index),
                 WaitForPopupTransitionLockout());
  }

  auto ClickWebPageBody(ui::ElementIdentifier tab_id) {
    return Steps(MoveMouseTo(ContentsWebView::kContentsWebViewElementId,
                             base::BindOnce([](ui::TrackedElement* el) {
                               gfx::Rect bounds = el->GetScreenBounds();
                               return gfx::Point(bounds.x() + 20,
                                                 bounds.bottom() - 20);
                             })),
                 ClickMouse());
  }

  // Clicks the middle of the unfocused omnibox with a real left click. Waits
  // for the popup's handler first, so that the click opens the ready popup
  // rather than taking the hand-off for a popup that is still loading.
  auto ClickUnfocusedOmnibox() {
    return Steps(WaitForPopupTransitionLockout(), WaitForPopupHandlerReady(),
                 MoveMouseTo(kOmniboxElementId), ClickMouse());
  }

  // Clicks the app menu button, which takes activation from the popup like a
  // user's click, and chooses `menu_item` from the submenu holding Find and
  // edit commands ("Find, edit, and more tools" when `kChroMenuSearch` is
  // enabled, otherwise "Find and edit").
  auto ChooseFindAndEditCommand(ui::ElementIdentifier menu_item) {
    const ui::ElementIdentifier submenu_item =
        base::FeatureList::IsEnabled(features::kAppMenuGlowUp) &&
                base::FeatureList::IsEnabled(features::kChroMenuSearch)
            ? AppMenuModel::kMoreToolsMenuItem
            : AppMenuModel::kFindAndEditMenuItem;
    return Steps(MoveMouseTo(kToolbarAppMenuButtonElementId), ClickMouse(),
                 InAnyContext(Steps(
                     WaitForShow(submenu_item), ScrollIntoView(submenu_item),
                     SelectMenuItem(submenu_item), SelectMenuItem(menu_item),
                     WaitForHide(submenu_item))));
  }

  // Synthesizes a double click on the WebUI toolbar WebView at the current
  // cursor position.
  auto SynthesizeDoubleClickInToolbarWebUI() {
    return Do([this]() {
      auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
      ASSERT_TRUE(browser_view);
      auto* webui_toolbar = browser_view->toolbar_button_provider()
                                ->GetWebUIToolbarViewForTesting();
      ASSERT_TRUE(webui_toolbar);
      views::WebView* web_view = webui_toolbar->GetWebViewForTesting();
      ASSERT_TRUE(web_view);
      content::RenderWidgetHost* widget =
          web_view->GetWebContents()->GetRenderViewHost()->GetWidget();
      ASSERT_TRUE(widget);

      const gfx::Point point = display::Screen::Get()->GetCursorScreenPoint();
      for (int click = 1; click <= 2; ++click) {
        blink::WebMouseEvent mouse_event(
            blink::WebInputEvent::Type::kMouseDown,
            blink::WebInputEvent::kNoModifiers,
            blink::WebInputEvent::GetStaticTimeStampForTests());
        mouse_event.button = blink::WebMouseEvent::Button::kLeft;
        mouse_event.click_count = click;
        mouse_event.SetPositionInWidget(
            point.x() - web_view->GetBoundsInScreen().x(),
            point.y() - web_view->GetBoundsInScreen().y());
        mouse_event.SetPositionInScreen(point.x(), point.y());
        widget->ForwardMouseEvent(mouse_event);
        mouse_event.SetType(blink::WebInputEvent::Type::kMouseUp);
        widget->ForwardMouseEvent(mouse_event);
      }
    });
  }

  static OmniboxController* GetOmniboxController(
      BrowserWindowInterface* target_browser) {
    auto* view = BrowserView::GetBrowserViewForBrowser(target_browser);
    auto* location_bar = view ? view->GetLocationBar() : nullptr;
    return location_bar ? location_bar->GetOmniboxController() : nullptr;
  }

  static OmniboxPopupWebUIBaseContent* GetPopupWebUIContentForBrowser(
      BrowserWindowInterface* target_browser) {
    auto* view = BrowserView::GetBrowserViewForBrowser(target_browser);
    auto* location_bar = view ? view->GetLocationBar() : nullptr;
    OmniboxPopupView* popup_view =
        location_bar ? location_bar->GetOmniboxPopupView() : nullptr;
    OmniboxPopupHost* host = popup_view ? popup_view->popup_host() : nullptr;
    return host ? host->GetWebUIContent() : nullptr;
  }

  // Returns whether the popup is hosted in the location bar (see
  // `OmniboxPopupLocationBarHost`) rather than in a popup widget.
  static bool IsHostUnboundedInLocationBar() {
    return omnibox::ShouldHostUnboundedOmniboxInLocationBar();
  }

  // If `IsHostUnboundedInLocationBar()`, marks the test skipped for `reason`
  // and returns true. Use as:
  //   if (SkipIfHostUnboundedInLocationBar("...")) {
  //     return;
  //   }
  static bool SkipIfHostUnboundedInLocationBar(std::string_view reason) {
    if (!IsHostUnboundedInLocationBar()) {
      return false;
    }
    [&]() { GTEST_SKIP() << reason; }();
    return true;
  }

  // Returns true (after marking the test skipped) if the test can't reactivate
  // a browser window. Wayland doesn't let clients activate their own windows;
  // the compositor decides.
  // TODO(crbug.com/600159213): Reactivate the window with a click on Wayland
  // instead of skipping.
  static bool SkipIfWindowReactivationUnsupported() {
#if BUILDFLAG(IS_OZONE)
    if (ui::OzonePlatform::RunningOnWaylandForTest()) {
      [&]() {
        GTEST_SKIP() << "Wayland doesn't allow reactivating a window.";
      }();
      return true;
    }
#endif
    return false;
  }

  // Returns `target_browser`'s popup widget, or null if there is none (it is
  // destroyed on hide when `kOmniboxFullWebUIDestroyWidgetOnHide` is enabled,
  // and the unbounded location bar host has none).
  static views::Widget* GetPopupWidget(BrowserWindowInterface* target_browser) {
    return IsHostUnboundedInLocationBar()
               ? nullptr
               : GetPopupActivationWidget(target_browser);
  }

  // Returns the widget that holds native activation while the popup is
  // focused: its popup widget or, when `IsHostUnboundedInLocationBar()`, the
  // browser widget. In macOS fullscreen, the location bar lives in a
  // non-activatable overlay widget, so use the content's top-level widget.
  static views::Widget* GetPopupActivationWidget(
      BrowserWindowInterface* target_browser) {
    OmniboxPopupWebUIBaseContent* content =
        GetPopupWebUIContentForBrowser(target_browser);
    views::Widget* widget = content ? content->GetWidget() : nullptr;
    if (widget && IsHostUnboundedInLocationBar()) {
      return widget->GetTopLevelWidget();
    }
    return widget;
  }

  // Returns whether `target_browser`'s popup is visible: its popup widget or,
  // when `IsHostUnboundedInLocationBar()`, its content in the location bar.
  static bool IsPopupVisible(BrowserWindowInterface* target_browser) {
    if (!IsHostUnboundedInLocationBar()) {
      views::Widget* widget = GetPopupWidget(target_browser);
      return widget && widget->IsVisible();
    }
    OmniboxPopupWebUIBaseContent* content =
        GetPopupWebUIContentForBrowser(target_browser);
    return content && content->GetVisible();
  }

  // Returns whether `target_browser`'s popup holds native activation.
  static bool IsPopupActive(BrowserWindowInterface* target_browser) {
    if (!IsHostUnboundedInLocationBar()) {
      views::Widget* widget = GetPopupWidget(target_browser);
      return widget && widget->IsActive();
    }
    // The browser widget is also active while the page has focus, e.g. with a
    // draft keeping the popup open, so also check that the popup has focus.
    OmniboxPopupWebUIBaseContent* content =
        GetPopupWebUIContentForBrowser(target_browser);
    views::Widget* widget = GetPopupActivationWidget(target_browser);
    if (!content || !content->GetVisible() || !widget || !widget->IsActive()) {
      return false;
    }
    const views::FocusManager* focus_manager = widget->GetFocusManager();
    const views::View* focused =
        focus_manager ? focus_manager->GetFocusedView() : nullptr;
    return focused && content->Contains(focused);
  }

  // Waits until the popup is hidden and the edit model has released logical
  // omnibox focus.
  auto WaitForPopupDismissed() {
    return PollUntil(
        [this]() -> bool {
          if (IsPopupVisible(browser())) {
            return false;
          }
          auto* controller = GetOmniboxControllerForTest();
          return controller && !controller->edit_model()->has_focus();
        },
        "WaitForPopupDismissed");
  }

  // Clicks the top of the web contents, just below the collapsed popup, in the
  // area the popup's bottom shadow margin would cover if it were not dropped
  // while collapsed.
  auto ClickJustBelowCollapsedPopup() {
    return Steps(
        MoveMouseTo(
            ContentsWebView::kContentsWebViewElementId,
            base::BindLambdaForTesting([this](ui::TrackedElement* el) {
              const gfx::Rect contents_bounds = el->GetScreenBounds();
              const gfx::Point point(contents_bounds.CenterPoint().x(),
                                     contents_bounds.y() + 2);
              views::Widget* widget = GetPopupWidget(browser());
              CHECK(widget);
              const gfx::Rect popup_bounds = widget->GetWindowBoundsInScreen();
              // The point is outside the collapsed popup, but inside
              // the band a full bottom shadow margin would cover.
              EXPECT_FALSE(popup_bounds.Contains(point));
              EXPECT_LT(
                  point.y(),
                  popup_bounds.bottom() +
                      RoundedOmniboxResultsFrame::GetShadowInsets().bottom());
              return point;
            })),
        ClickMouse());
  }

#if defined(USE_AURA)
  // Clicks midway into the popup's transparent bottom shadow margin, which is
  // inside the popup widget's bounds but outside its content.
  auto ClickPopupShadowMargin() {
    return Steps(
        InAnyContext(MoveMouseTo(
            OmniboxPopupPresenter::kRoundedResultsFrame,
            base::BindOnce([](ui::TrackedElement* el) {
              const gfx::Rect bounds = el->GetScreenBounds();
              const int bottom =
                  RoundedOmniboxResultsFrame::GetShadowInsets().bottom();
              CHECK_GT(bottom, 1);
              return gfx::Point(bounds.CenterPoint().x(),
                                bounds.bottom() - bottom / 2);
            }))),
        InPopupContext(ClickMouse()));
  }

  auto TapElement(ui::ElementIdentifier id) {
    return WithElement(id, [this](ui::TrackedElement* el) {
      ui::test::EventGenerator generator(
          BrowserView::GetBrowserViewForBrowser(browser())
              ->GetNativeWindow()
              ->GetRootWindow());
      generator.GestureTapAt(el->GetScreenBounds().CenterPoint());
    });
  }
#endif  // defined(USE_AURA)

  // Clicks the tab strip's empty drag region.
  auto ClickTabStrip() {
    return Steps(MoveMouseTo(kTabStripFrameGrabHandleElementId), ClickMouse());
  }

  // Returns whether `target_browser`'s window or its omnibox popup widget is
  // active.
  static bool IsBrowserOrPopupActive(BrowserWindowInterface* target_browser) {
    auto* view = BrowserView::GetBrowserViewForBrowser(target_browser);
    if (!view || !view->GetWidget()) {
      return false;
    }
    if (view->GetWidget()->IsActive()) {
      return true;
    }
    // When the full WebUI omnibox is shown and focused, native activation
    // transfers to the popup widget.
    auto* popup_widget = GetPopupWidget(target_browser);
    return popup_widget && popup_widget->IsActive();
  }

  // Brings `window` to the front. Callers activate and wait separately, so
  // failure is ignored.
  static void ShowAndFocusWindow(gfx::NativeWindow window) {
    // Allow blocking, since on Windows a failed attempt saves a desktop
    // snapshot to disk.
    base::ScopedAllowBlockingForTesting allow_blocking;
    std::ignore = ui_test_utils::ShowAndFocusNativeWindow(window);
  }

  // Opens and activates a second browser window so the original browser and its
  // popup lose activation.
  auto OpenAndActivateSecondBrowserWindow() {
    return Steps(Do([this]() {
                   second_browser_ = CreateBrowser(browser()->GetProfile());
                   ASSERT_TRUE(second_browser_);
                   auto* second_view =
                       BrowserView::GetBrowserViewForBrowser(second_browser_);
                   ASSERT_TRUE(second_view);
                   // Offset the new window so the original window's tab strip
                   // stays uncovered and clickable.
                   const gfx::Rect first_bounds =
                       BrowserView::GetBrowserViewForBrowser(browser())
                           ->GetWidget()
                           ->GetWindowBoundsInScreen();
                   second_view->GetWidget()->SetBounds(gfx::Rect(
                       first_bounds.x() + 100, first_bounds.y() + 200,
                       first_bounds.width() / 2, first_bounds.height() / 2));
                   ShowAndFocusWindow(second_view->GetNativeWindow());
                   second_view->Activate();
                 }),
                 PollUntil(
                     [this]() -> bool {
                       return IsBrowserOrPopupActive(second_browser_);
                     },
                     "WaitForSecondBrowserActive"));
  }

  // Opens and activates a top-level window that isn't a browser window, e.g. as
  // when switching to another app, so the browser and its popup lose
  // activation. Unlike `OpenAndActivateSecondBrowserWindow()`, the popup isn't
  // shared with it, and on ChromeOS showing it doesn't make the window manager
  // move the browser window, which closes the popup.
  auto OpenAndActivateNonBrowserWindow() {
    return Steps(Do([this]() {
                   non_browser_window_ = std::make_unique<views::Widget>();
                   views::Widget::InitParams params(
                       views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                       views::Widget::InitParams::TYPE_WINDOW);
                   params.bounds = gfx::Rect(600, 400, 300, 200);
                   non_browser_window_->Init(std::move(params));
                   non_browser_window_->Show();
                   ShowAndFocusWindow(non_browser_window_->GetNativeWindow());
                   non_browser_window_->Activate();
                 }),
                 PollUntil([this]() { return non_browser_window_->IsActive(); },
                           "WaitForNonBrowserWindowActive"));
  }

  // Switches to the tab at `tab_index` and waits for the popup to be restored
  // and focused by the tab-restore path itself (no explicit refocus), so that
  // focus and selection assertions reflect real restoration behavior.
  auto SwitchTabAndRestorePopup(ui::ElementIdentifier tab_strip,
                                int tab_index) {
    return Steps(SelectTab(tab_strip, tab_index),
                 WaitForPopupTransitionLockout(), WaitForPopupReady());
  }

  // Reactivates the original browser window and waits for activation to settle.
  auto ReactivateBrowserWindow() {
    return Steps(
        Do([this]() {
          auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
          ASSERT_TRUE(browser_view && browser_view->GetWidget());
          ShowAndFocusWindow(browser_view->GetNativeWindow());
          browser_view->Activate();
        }),
        PollUntil(
            [this]() -> bool { return IsBrowserOrPopupActive(browser()); },
            "WaitForBrowserActive"));
  }

  // Reactivates the original browser window, whose tab at index 1 has an
  // omnibox draft, and waits for the WebUI input to be re-synced from the edit
  // model and show `expected_text`. On macOS, reactivating restores omnibox
  // focus, which re-syncs it, and the selection
  // `[expected_start, expected_end)`. Elsewhere, switching to `other_tab` and
  // back re-syncs it instead.
  // TODO(crbug.com/567944511): Rely on reactivation on all platforms once it
  // restores omnibox focus and selection outside of macOS.
  auto ReactivateBrowserWindowAndWaitForDraft(ui::ElementIdentifier other_tab,
                                              const std::string& expected_text,
                                              int expected_start,
                                              int expected_end) {
#if BUILDFLAG(IS_MAC)
    return Steps(
        ReactivateBrowserWindow(), WaitForOmniboxFocus(true),
        InAnyContext(WaitForWebUIInputValue(expected_text)),
        InAnyContext(CheckWebUIInputSelection(expected_start, expected_end)));
#else
    return Steps(ReactivateBrowserWindow(),
                 AddInstrumentedTab(other_tab, GURL("about:blank")),
                 WaitForWebContentsReady(other_tab),
                 UninstrumentWebContents(kPopupWebView),
                 SwitchTab(kTabStripElementId, 1),
                 WaitForPopupState(OmniboxPopupState::kFull),
                 WaitForPopupShown(),
                 InAnyContext(InstrumentNonTabWebView(kPopupWebView,
                                                      GetActivePopupWebView())),
                 WaitForWebUIInputValue(expected_text));
#endif
  }

  // Reactivates the original browser window via its popup widget.
  auto ReactivatePopupWidget() {
    return Steps(
        Do([this]() {
          auto* popup_widget = GetPopupActivationWidget(browser());
          ASSERT_TRUE(popup_widget);
          ShowAndFocusWindow(popup_widget->GetNativeWindow());
          popup_widget->Activate();
        }),
        PollUntil([this]() -> bool { return IsPopupActive(browser()); },
                  "WaitForPopupWidgetActive"));
  }

  // Waits for the popup to be fully open and coherently focused: visible,
  // `kFull`, logically focused, and holding native widget activation.
  auto WaitForPopupActive() {
    return Steps(
        WaitForPopupShown(), WaitForPopupState(OmniboxPopupState::kFull),
        WaitForEditModelFocus(true),
        PollUntil([this]() -> bool { return IsPopupActive(browser()); },
                  "WaitForPopupWidgetActive"));
  }

  // On ChromeOS, waits until immersive fullscreen has hidden top chrome. A
  // no-op elsewhere.
  auto WaitForImmersiveTopChromeHidden() {
#if BUILDFLAG(IS_CHROMEOS)
    return Steps(PollUntil(
        [this]() {
          return !ImmersiveModeController::From(browser())->IsRevealed();
        },
        "WaitForImmersiveTopChromeHidden"));
#else
    return Steps();
#endif
  }

  auto WaitForBrowserActive() {
    return Do([this]() {
      browser()->GetWindow()->Activate();
      (void)ui_test_utils::BringBrowserWindowToFront(browser());
      BrowserView::GetBrowserViewForBrowser(browser())->Activate();
    });
  }

  auto FocusOmniboxAndWaitForPopupReady() {
    return Steps(WaitForPopupTransitionLockout(), Do([this]() {
                   if (auto* popup_view = BrowserWindow::FromBrowser(browser())
                                              ->GetLocationBar()
                                              ->GetOmniboxPopupView()) {
                     popup_view->OnFocus(/*query_zps=*/true,
                                         /*select_all=*/false,
                                         /*show_full_url=*/false);
                   }
                 }),
                 WaitForPopupReady());
  }

  auto OpenInitialTabAndFocusOmnibox(ui::ElementIdentifier tab_id,
                                     const GURL& url) {
    return Steps(WaitForBrowserActive(), AddInstrumentedTab(tab_id, url),
                 WaitForWebContentsReady(tab_id),
                 FocusOmniboxAndWaitForPopupReady());
  }

  // Instruments the initial tab (index 0), which starts on the NTP, and focuses
  // the omnibox.
  auto FocusOmniboxOnInitialNtp(ui::ElementIdentifier tab_id) {
    return Steps(
        WaitForBrowserActive(), InstrumentTab(tab_id, 0),
        WaitForWebContentsReady(tab_id), WaitForPopupTransitionLockout(),
        // Focus the omnibox until the popup shows with it focused.
        // TODO(crbug.com/601302933): Focus once, if focus moving into the NTP
        // right after startup turns out to be test-only, or is fixed.
        PollUntil(
            [this]() {
              auto* controller = GetOmniboxControllerForTest();
              if (IsPopupVisible(browser()) && controller &&
                  controller->edit_model()->has_focus()) {
                return true;
              }
              if (auto* popup_view = BrowserWindow::FromBrowser(browser())
                                         ->GetLocationBar()
                                         ->GetOmniboxPopupView()) {
                popup_view->OnFocus(/*query_zps=*/true, /*select_all=*/false,
                                    /*show_full_url=*/false);
              }
              return false;
            },
            "FocusOmniboxOnInitialNtp"),
        WaitForPopupReady());
  }

  // Always shows the bookmarks bar, without slide animations, and returns the
  // loaded bookmark model. The animation state is process-wide, so tests that
  // call this must call `BookmarkBarView::DisableAnimationsForTesting(false)`
  // before they return.
  bookmarks::BookmarkModel* ShowBookmarksBar() {
    BookmarkBarView::DisableAnimationsForTesting(true);
    browser()->GetProfile()->GetPrefs()->SetBoolean(
        bookmarks::prefs::kShowBookmarkBar, true);
    browser()->GetProfile()->GetPrefs()->SetInteger(
        bookmarks::prefs::kBookmarkBarVisibilityState,
        static_cast<int>(bookmarks::BookmarkBarVisibilityState::kAlwaysShow));
    auto* const model =
        BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
    bookmarks::test::WaitForBookmarkModelToLoad(model);
    return model;
  }

  // Waits until `AutocompleteController::result()` is empty (e.g. after WebUI
  // stops autocomplete over Mojo).
  auto WaitForAutocompleteResultEmpty() {
    return PollUntil(
        [this]() {
          auto* controller = GetOmniboxControllerForTest();
          return controller &&
                 controller->autocomplete_controller()->result().empty();
        },
        "WaitForAutocompleteResultEmpty");
  }

  // One-shot counterpart to `WaitForAutocompleteResultEmpty()`.
  auto CheckAutocompleteResultEmpty() {
    return CheckResult(
        [this]() {
          auto* controller = GetOmniboxControllerForTest();
          return controller &&
                 controller->autocomplete_controller()->result().empty();
        },
        true, "CheckAutocompleteResultEmpty");
  }

  // Waits until `AutocompleteController` holds non-empty zero-prefix results
  // and the popup searchbox's suggestions dropdown is visible with matches.
  auto WaitForZeroSuggestDropdown() {
    return Steps(
        PollUntil(
            [this]() {
              auto* controller = GetOmniboxControllerForTest();
              if (!controller) {
                return false;
              }
              const auto* autocomplete_controller =
                  controller->autocomplete_controller();
              return autocomplete_controller->input().IsZeroSuggest() &&
                     !autocomplete_controller->result().empty();
            },
            "WaitForZeroPrefixResult"),
        WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                             "(el) => el && el.dropdownIsVisible && "
                             "(el.result?.matches?.length ?? 0) > 0"));
  }

  // Clicks the unfocused omnibox, and waits until the popup is the Full popup,
  // with its input focused, no user input, and the dropdown visible with the
  // results of the zero-prefix query that the click started.
  auto ClickUnfocusedOmniboxAndWaitForZeroSuggestDropdown() {
    return Steps(
        // `AutocompleteController::Stop()` doesn't clear `input()`, so with
        // results left from an earlier zero-prefix query, the wait below could
        // pass before the click's query reaches the browser.
        CheckAutocompleteResultEmpty(), ClickUnfocusedOmnibox(),
        WaitForPopupReady(), WaitForPopupActive(),
        CheckUserInputInProgress(false), WaitForZeroSuggestDropdown());
  }

  // Checks that the omnibox's page classification satisfies `predicate`, e.g.
  // `omnibox::IsNTPPage`.
  auto CheckPageClassification(
      bool (*predicate)(metrics::OmniboxEventProto::PageClassification)) {
    return CheckResult(
        [this, predicate]() {
          return predicate(GetOmniboxControllerForTest()
                               ->edit_model()
                               ->GetPageClassification());
        },
        true, "CheckPageClassification");
  }

#if !BUILDFLAG(IS_MAC)
  // Returns the item for `command_id` in the shown context menu, or null if
  // the menu isn't shown or doesn't have one.
  static views::MenuItemView* FindContextMenuItem(int command_id) {
    auto* const el =
        ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
            OmniboxContextMenuMixinBase::kPasteMenuItem);
    auto* const paste_item =
        el ? views::AsViewClass<views::MenuItemView>(
                 el->AsA<views::TrackedElementViews>()->view())
           : nullptr;
    return paste_item
               ? paste_item->GetParentMenuItem()->GetMenuItemByID(command_id)
               : nullptr;
  }

  // Moves the mouse to the horizontal middle of the WebUI input's text.
  auto MoveMouseToWebUIInputTextMiddle() {
    return InAnyContext(MoveMouseTo(
        kPopupWebView, base::BindOnce([](ui::TrackedElement* el) {
          auto* const contents = el->AsA<TrackedElementWebContents>();
          CHECK(contents);
          const gfx::Rect bounds =
              contents->owner()->GetElementBoundsInScreen(kWebUIInput);
          // The horizontal offset of the middle of the text from the left
          // of the input.
          const double text_middle = contents->owner()
                                         ->EvaluateAt(kWebUIInput, R"((el) => {
                    const style = getComputedStyle(el);
                    const context =
                        document.createElement('canvas').getContext('2d');
                    context.font = style.font;
                    const width = context.measureText(el.value).width;
                    return Math.max(
                        4,
                        Math.min(
                            parseFloat(style.borderLeftWidth) +
                                parseFloat(style.paddingLeft) + width / 2,
                            el.offsetWidth / 2));
                  })")
                                         .GetIfDouble()
                                         .value();
          return gfx::Point(bounds.x() + base::ClampRound(text_middle),
                            bounds.CenterPoint().y());
        })));
  }

  // Right-clicks the middle of the WebUI input's text, which keeps a selection
  // of all of the text, and waits for the context menu to show.
  auto RightClickWebUIInputAndWaitForContextMenu() {
    return Steps(
        MoveMouseToWebUIInputTextMiddle(),
        InSameContext(ClickMouse(ui_controls::RIGHT)),
        InAnyContext(WaitForShow(OmniboxContextMenuMixinBase::kPasteMenuItem)));
  }

  // Clicks the shown context menu's item for `command_id`, which must be
  // enabled, and waits for the menu to close.
  auto ClickContextMenuItem(int command_id) {
    const std::string name =
        base::StringPrintf("ContextMenuItem%d", command_id);
    return Steps(
        InAnyContext(NameView(
            name, base::BindLambdaForTesting([command_id]() -> views::View* {
              return FindContextMenuItem(command_id);
            }))),
        InSameContext(CheckView(
            name, [](views::MenuItemView* item) { return item->GetEnabled(); },
            true)),
        InSameContext(MoveMouseTo(name)), InSameContext(ClickMouse()),
        InAnyContext(WaitForHide(OmniboxContextMenuMixinBase::kPasteMenuItem)));
  }
#endif  // !BUILDFLAG(IS_MAC)

  // The browser opened by `OpenAndActivateSecondBrowserWindow()`, if any. Owned
  // by the browser list.
  raw_ptr<BrowserWindowInterface> second_browser_ = nullptr;

  // The window opened by `OpenAndActivateNonBrowserWindow()`, if any.
  std::unique_ptr<views::Widget> non_browser_window_;
};

namespace {

struct FullWebUIOmniboxTestParams {
  bool webui_toolbar_enabled = false;
  // Whether the popup is hosted in the location bar (see
  // `OmniboxPopupLocationBarHost`) rather than in a popup widget.
  bool host_unbounded_in_location_bar = false;
};

// The popup widget with and without the WebUI toolbar.
auto PopupWidgetTestParams() {
  return testing::Values(
      FullWebUIOmniboxTestParams{.webui_toolbar_enabled = false},
      FullWebUIOmniboxTestParams{.webui_toolbar_enabled = true});
}

// The popup widget with and without the WebUI toolbar, and the location bar
// host. The unbounded location bar host needs the Views location bar, so it
// isn't combined with the WebUI toolbar.
auto AllPopupHostTestParams() {
  return testing::Values(
      FullWebUIOmniboxTestParams{.webui_toolbar_enabled = false},
      FullWebUIOmniboxTestParams{.webui_toolbar_enabled = true},
      FullWebUIOmniboxTestParams{.webui_toolbar_enabled = false,
                                 .host_unbounded_in_location_bar = true});
}

// The popup widget and the unbounded location bar host, without the WebUI
// toolbar.
auto ViewsToolbarPopupHostTestParams() {
  return testing::Values(
      FullWebUIOmniboxTestParams{.webui_toolbar_enabled = false},
      FullWebUIOmniboxTestParams{.webui_toolbar_enabled = false,
                                 .host_unbounded_in_location_bar = true});
}

std::string FullWebUIOmniboxTestParamsName(
    const testing::TestParamInfo<FullWebUIOmniboxTestParams>& info) {
  return base::StrCat(
      {info.param.webui_toolbar_enabled ? "WebUIToolbarEnabled"
                                        : "WebUIToolbarDisabled",
       info.param.host_unbounded_in_location_bar ? "_HostUnboundedInLocationBar"
                                                 : ""});
}

// Returns the field trial params of `kWebUIOmniboxFullPopup` for `params`.
base::FieldTrialParams GetFullPopupFieldTrialParams(
    const FullWebUIOmniboxTestParams& params) {
  if (!params.host_unbounded_in_location_bar) {
    return {};
  }
  return {{"Omnibox_HostUnboundedInLocationBar", "true"}};
}

}  // namespace

class FullWebUIOmniboxInteractiveTest
    : public FullWebUIOmniboxInteractiveTestBase,
      public testing::WithParamInterface<FullWebUIOmniboxTestParams> {
 public:
  explicit FullWebUIOmniboxInteractiveTest(
      std::optional<bool> enable_desktop_widget = std::nullopt) {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {omnibox::internal::kWebUIOmniboxFullPopup,
         GetFullPopupFieldTrialParams(GetParam())}};
    std::vector<base::test::FeatureRef> disabled_features = {
        omnibox::internal::kWebUIOmniboxPopup,
        // The field trial testing config enables Omnibox Everywhere on macOS
        // and Windows, which then creates a status tray icon after startup.
        // On macOS that sometimes hangs in AppKit while a test is being set
        // up, timing the test out. These tests don't need Omnibox Everywhere.
        omnibox::kOmniboxEverywhere};
    if (IsWebUIToolbarEnabled()) {
      enabled_features.push_back({features::kInitialWebUI, {}});
      enabled_features.push_back({features::kWebUIToolbar, {}});
    } else {
      disabled_features.push_back(features::kWebUIToolbar);
      disabled_features.push_back(features::kWebUILocationBar);
    }
    if (enable_desktop_widget.value_or(false)) {
      enabled_features.push_back({features::kOmniboxPopupDesktopWidget, {}});
    } else if (enable_desktop_widget.has_value()) {
      disabled_features.push_back(features::kOmniboxPopupDesktopWidget);
    }
    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
  }
  ~FullWebUIOmniboxInteractiveTest() override = default;

  void SetUpOnMainThread() override {
    FullWebUIOmniboxInteractiveTestBase::SetUpOnMainThread();
    // Other features can keep the popup out of the location bar (e.g. the
    // WebUI location bar), so check that the param got the host it names.
    ASSERT_EQ(IsHostUnboundedInLocationBar(),
              GetParam().host_unbounded_in_location_bar);
  }

  void TearDownOnMainThread() override {
    // Close any dialog a failed test left open before the browsers are closed,
    // and stop faking file dialogs.
    modal_dialog_widget_.reset();
    modal_dialog_delegate_.reset();
    file_dialog_stand_in_widget_.reset();
    file_dialog_stand_in_delegate_.reset();
    file_dialog_factory_.reset();
    FullWebUIOmniboxInteractiveTestBase::TearDownOnMainThread();
  }

  bool IsWebUIToolbarEnabled() const {
    return GetParam().webui_toolbar_enabled;
  }

 protected:
  // Waits until the active tab has downloaded the favicon of the page it shows.
  // The favicon is written to the favicon database before the tab is told about
  // it, so once this returns, chrome://favicon2 serves it for the page URL.
  auto WaitForActiveTabFavicon() {
    return PollUntil(
        [this]() {
          content::NavigationEntry* entry = browser()
                                                ->tab_strip_model()
                                                ->GetActiveWebContents()
                                                ->GetController()
                                                .GetLastCommittedEntry();
          return entry && entry->GetFavicon().valid &&
                 !entry->GetFavicon().image.IsEmpty();
        },
        "WaitForActiveTabFavicon");
  }

  // Opens `page_url` in `tab_id` and waits for its favicon to load. Navigates
  // from `chrome://version/` rather than `about:blank` (which focuses the
  // omnibox) or `page_url` directly (which caches a failed `chrome://favicon2`
  // load before the favicon is fetched).
  auto OpenTabWithFavicon(ui::ElementIdentifier tab_id, const GURL& page_url) {
    return Steps(WaitForBrowserActive(),
                 AddInstrumentedTab(tab_id, GURL("chrome://version/")),
                 WaitForWebContentsReady(tab_id),
                 NavigateWebContents(tab_id, page_url),
                 WaitForActiveTabFavicon());
  }

  // Waits for the input row icon to show the default search provider icon
  // (e.g. the Google G) rather than a page or URL favicon. If
  // `expect_search_match` is true, the selected match must be a search match;
  // otherwise no match may be selected (e.g. on focus with no input).
  auto WaitForInputIconShowsDefaultSearchProviderIcon(
      bool expect_search_match) {
    DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(
        kInputIconShowsDefaultSearchProviderIcon);
    const auto* const turl_service =
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
    const std::string expected_icon_light = base::GetQuotedJSONString(
        GetDefaultSearchProviderIcon(turl_service, /*is_dark_mode=*/false));
    const std::string expected_icon_dark = base::GetQuotedJSONString(
        GetDefaultSearchProviderIcon(turl_service, /*is_dark_mode=*/true));
    StateChange state_change;
    state_change.event = kInputIconShowsDefaultSearchProviderIcon;
    state_change.where = kWebUIInputIcon;
    // With Google as the search provider on branded builds, light mode shows
    // the rainbow Google G via #faviconImage (to preserve its colors), while
    // dark mode shows the monochrome white Google G via a CSS mask on #icon.
    // For non-Google providers or unbranded builds, the provider's favicon or
    // fallback loupe is shown.
    state_change.test_function = base::StringPrintf(
        R"((el) => {
              if (!el || el.pageUrl !== '') {
                return false;
              }
              const matchOk = %s ? !!el.match && el.match.isSearchType
                                 : !el.match;
              if (!matchOk) {
                return false;
              }
              const img = el.shadowRoot.querySelector('#faviconImage');
              const icon = el.shadowRoot.querySelector('#icon');
              const isLightMatch = el.defaultIcon === %s &&
                  img && img.getAttribute('src') === %s;
              const isDarkMatch = el.defaultIcon === %s &&
                  ((el.maskImage || '').includes(%s) ||
                   (icon && (icon.style.webkitMaskImage || '').includes(%s)));
              return isLightMatch || isDarkMatch;
            })",
        expect_search_match ? "true" : "false", expected_icon_light.c_str(),
        expected_icon_light.c_str(), expected_icon_dark.c_str(),
        expected_icon_dark.c_str(), expected_icon_dark.c_str());
    state_change.continue_across_navigation = true;
    return InAnyContext(WaitForStateChange(kPopupWebView, state_change));
  }

  // Waits for the input row icon to show the loaded favicon of `page_url`, the
  // unedited page the omnibox is focused on, instead of the generic page icon.
  auto WaitForInputIconShowsPageFavicon(const GURL& page_url) {
    DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kInputIconShowsPageFavicon);
    const std::string expected_url = base::GetQuotedJSONString(page_url.spec());
    StateChange state_change;
    state_change.event = kInputIconShowsPageFavicon;
    state_change.where = kWebUIInputIcon;
    state_change.test_function = base::StringPrintf(
        R"((el) => {
              if (!el || el.match || el.pageUrl !== %s) {
                return false;
              }
              const img = el.shadowRoot.querySelector('#faviconImage');
              const src = img.getAttribute('src');
              if (!src || !src.startsWith('chrome://favicon2/') ||
                  new URL(src).searchParams.get('pageUrl') !== %s) {
                return false;
              }
              // The favicon loaded and replaced the generic page icon.
              return img.complete && img.naturalWidth > 0 &&
                  !el.shadowRoot.querySelector('#faviconImageContainer')
                       .hidden &&
                  el.shadowRoot.querySelector('#icon').hidden;
            })",
        expected_url.c_str(), expected_url.c_str());
    state_change.continue_across_navigation = true;
    return InAnyContext(WaitForStateChange(kPopupWebView, state_change));
  }

  // Waits for the input row icon to show the favicon of the selected URL
  // (non-search) match, whose destination host must be `expected_host`.
  auto WaitForInputIconShowsUrlMatchFavicon(const std::string& expected_host) {
    DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kInputIconShowsUrlMatchFavicon);
    StateChange state_change;
    state_change.event = kInputIconShowsUrlMatchFavicon;
    state_change.where = kWebUIInputIcon;
    state_change.test_function = base::StringPrintf(
        R"((el) => {
              if (!el || el.pageUrl !== '' || !el.match ||
                  el.match.isSearchType) {
                return false;
              }
              const destination = el.match.destinationUrl;
              if (new URL(destination).hostname !== %s) {
                return false;
              }
              const src = el.shadowRoot.querySelector('#faviconImage')
                              .getAttribute('src');
              return !!src && src.startsWith('chrome://favicon2/') &&
                  new URL(src).searchParams.get('pageUrl') === destination;
            })",
        base::GetQuotedJSONString(expected_host).c_str());
    state_change.continue_across_navigation = true;
    return InAnyContext(WaitForStateChange(kPopupWebView, state_change));
  }

  FindBar* GetFindBar() {
    return FindBarController::From(browser())->find_bar();
  }

  // Shows a bubble anchored to the browser window, which takes activation.
  void ShowTestBubble(
      std::unique_ptr<views::BubbleDialogDelegate>& bubble_delegate,
      std::unique_ptr<views::Widget>& bubble_widget) {
    auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
    ASSERT_TRUE(browser_view);
    // With the WebUI toolbar there is no `LocationBarView`, so anchor to the
    // top container, which is also in the browser widget.
    views::View* anchor = browser_view->GetLocationBarView();
    if (!anchor) {
      anchor = browser_view->top_container();
    }
    ASSERT_TRUE(anchor);
    bubble_delegate = std::make_unique<views::BubbleDialogDelegate>(
        anchor, views::BubbleBorder::TOP_LEFT);
    auto label_button = std::make_unique<views::LabelButton>(
        views::Button::PressedCallback(), u"Test Bubble");
    label_button->SetPreferredSize(gfx::Size(100, 30));
    bubble_delegate->SetContentsView(std::move(label_button));
    bubble_widget =
        views::BubbleDialogDelegate::CreateBubble(bubble_delegate.get());
    bubble_widget->Show();
  }

  // Shows a test bubble (see `ShowTestBubble()`), then focuses the omnibox
  // while the bubble holds activation, as the NTP of a new window does while a
  // window-modal dialog holds activation. The popup opens focused, but can't
  // take activation from the bubble. `bubble_delegate` and `bubble_widget` must
  // outlive the test sequence.
  auto FocusOmniboxWhileBubbleActive(
      std::unique_ptr<views::BubbleDialogDelegate>& bubble_delegate,
      std::unique_ptr<views::Widget>& bubble_widget) {
    return Steps(
        WaitForPopupTransitionLockout(), WaitForPopupHandlerReady(),
        Do([&]() { ShowTestBubble(bubble_delegate, bubble_widget); }),
        PollUntil([&]() { return bubble_widget && bubble_widget->IsActive(); },
                  "WaitForBubbleActive"),
        Do([this]() {
          BrowserWindow::FromBrowser(browser())
              ->GetLocationBar()
              ->GetOmniboxPopupView()
              ->OnFocus(/*query_zps=*/false, /*select_all=*/false,
                        /*show_full_url=*/false);
        }),
        WaitForPopupState(OmniboxPopupState::kFull),
        WaitForEditModelFocus(true), WaitForPopupTransitionLockout(),
        CheckResult([&]() { return bubble_widget->IsActive(); }, true,
                    "BubbleStillActive"),
        CheckResult([this]() { return IsPopupActive(browser()); }, false,
                    "CheckPopupWidgetInactive"));
  }

  OmniboxPopupWebUIBaseContent* GetPopupWebUIContent() {
    auto* popup_view = BrowserWindow::FromBrowser(browser())
                           ->GetLocationBar()
                           ->GetOmniboxPopupView();
    auto* host = popup_view ? popup_view->popup_host() : nullptr;
    return host ? host->GetWebUIContent() : nullptr;
  }

  // Selects `[start, end)` in the WebUI input and waits for the WebUI to
  // report the selection to the browser.
  auto SelectWebUIInputRange(int start, int end) {
    return Steps(
        InAnyContext(ExecuteJsAt(kPopupWebView, kWebUIInput,
                                 base::StringPrintf(R"(el => {
               el.setSelectionRange(%d, %d);
               document.dispatchEvent(new Event('selectionchange'));
             })",
                                                    start, end))),
        PollUntil(
            [this, start, end]() {
              auto* popup_view = static_cast<OmniboxPopupViewFullWebUI*>(
                  BrowserWindow::FromBrowser(browser())
                      ->GetLocationBar()
                      ->GetOmniboxPopupView());
              const OmniboxPopupHandler* popup_handler =
                  popup_view->popup_handler_for_testing();
              return popup_handler && popup_handler->latest_selection() ==
                                          gfx::Range(start, end);
            },
            "WaitForWebUIInputSelectionReported"));
  }

  // Makes `ui::SelectFileDialog` create fake dialogs.
  void RegisterFakeFileDialogFactory() {
    file_dialog_factory_.emplace();
    file_dialog_factory_->SetOpenCallback(base::DoNothing());
  }

  // Native file dialogs are faked in tests, so they show nothing, and the
  // popup's presenter learns about them only through
  // `OmniboxPopupPresenterBase::OnFileDialogOpened()` and
  // `OnFileDialogClosed()`, as on Windows, Linux and ChromeOS. A real one
  // takes activation from the browser window, so once one opens, this shows a
  // bubble that takes activation in its place.
  auto WaitForFileDialogAndShowStandIn() {
    return Steps(PollUntil(
                     [this]() {
                       return file_dialog_factory_ &&
                              file_dialog_factory_->GetLastDialog();
                     },
                     "WaitForFileDialogOpened"),
                 Do([this]() {
                   ShowTestBubble(file_dialog_stand_in_delegate_,
                                  file_dialog_stand_in_widget_);
                 }),
                 PollUntil(
                     [this]() {
                       return file_dialog_stand_in_widget_ &&
                              file_dialog_stand_in_widget_->IsActive();
                     },
                     "WaitForFileDialogStandInActive"));
  }

  OmniboxPopupFileSelector* GetFileSelector() {
    return BrowserWindow::FromBrowser(browser())
        ->GetLocationBar()
        ->GetPresenterDelegate()
        ->GetOmniboxPopupFileSelector();
  }

  // Opens a native file dialog the way the popup's "+" menu does.
  auto OpenFileDialogFromPopupMenu() {
    return Steps(Do([this]() {
                   RegisterFakeFileDialogFactory();
                   OmniboxPopupFileSelector* file_selector = GetFileSelector();
                   ASSERT_TRUE(file_selector);
                   ASSERT_TRUE(GetPopupWebUIContent());
                   file_selector->OpenFileUploadDialog(
                       GetPopupWebUIContent()->GetWebContents(),
                       /*is_image=*/false,
                       GetOmniboxControllerForTest()->edit_model(),
                       /*image_encoding_options=*/std::nullopt,
                       /*was_ai_mode_open=*/false);
                 }),
                 WaitForFileDialogAndShowStandIn());
  }

  // The platform reactivates the browser window when a dialog over it closes,
  // which closing a stand-in for one does on some platforms (e.g. macOS) but
  // not others (e.g. Linux without a window manager), so this reactivates it
  // only if needed. Reactivating it unconditionally would take activation back
  // from the popup, after refocusing the omnibox gave the popup activation.
  auto ReactivateBrowserWindowAfterDialogCloses() {
    return Steps(
        Do([this]() {
          if (!IsBrowserOrPopupActive(browser())) {
            auto* browser_view =
                BrowserView::GetBrowserViewForBrowser(browser());
            ShowAndFocusWindow(browser_view->GetNativeWindow());
            browser_view->Activate();
          }
        }),
        PollUntil([this]() { return IsBrowserOrPopupActive(browser()); },
                  "WaitForBrowserActive"));
  }

  // Shows a window-modal dialog over the browser window, which takes
  // activation. Window-modal dialogs are reported to the popup's presenter
  // through `WidgetObserver::OnWidgetWindowModalVisibilityChanged()`. On macOS
  // this is shown as a sheet, like real native file dialogs there, whether
  // opened from the popup's "+" menu or e.g. with Ctrl/Cmd+O, so this tests how
  // the presenter handles those on macOS, which a faked native file dialog
  // can't.
  auto ShowWindowModalDialog() {
    return Steps(
        Do([this]() {
          modal_dialog_delegate_ = std::make_unique<views::WidgetDelegate>();
          modal_dialog_delegate_->SetModalType(ui::mojom::ModalType::kWindow);
          modal_dialog_widget_ = std::make_unique<views::Widget>();
          views::Widget::InitParams params(
              views::Widget::InitParams::CLIENT_OWNS_WIDGET,
              views::Widget::InitParams::TYPE_WINDOW);
          params.delegate = modal_dialog_delegate_.get();
          params.parent = BrowserView::GetBrowserViewForBrowser(browser())
                              ->GetWidget()
                              ->GetNativeView();
          params.bounds = gfx::Rect(100, 100, 300, 200);
          modal_dialog_widget_->Init(std::move(params));
          modal_dialog_widget_->Show();
        }),
        PollUntil([this]() { return modal_dialog_widget_->IsActive(); },
                  "WaitForModalDialogActive"));
  }

  auto CloseWindowModalDialog() {
    return Steps(Do([this]() {
                   modal_dialog_widget_.reset();
                   modal_dialog_delegate_.reset();
                 }),
                 ReactivateBrowserWindowAfterDialogCloses());
  }

  // When a native file dialog closes, the order in which the browser window is
  // reactivated and the dialog's listener is told varies by platform.
  enum class FileDialogCloseOrder {
    // On macOS and Windows, the window is reactivated first. On macOS, AppKit
    // reactivates the sheet's parent as the sheet closes, and the result
    // reaches the listener afterwards. On Windows, the dialog posts its result
    // back to the UI thread once it has closed.
    kReactivateThenNotify,
    // With GTK on Linux, the listener is told before the dialog is destroyed.
    kNotifyThenReactivate,
  };

  // Closes the file dialog, selecting `file` if set, or canceling otherwise. A
  // real one closing tells its listener and gives activation back to the
  // browser window, in an order that depends on the platform. The faked one
  // only tells its listener, so this also closes its stand-in, which gives
  // activation back.
  auto CloseFileDialog(std::optional<base::FilePath> file,
                       FileDialogCloseOrder order =
                           FileDialogCloseOrder::kReactivateThenNotify) {
    auto notify_listener = Do([this, file]() {
      ui::FakeSelectFileDialog* dialog = file_dialog_factory_->GetLastDialog();
      ASSERT_TRUE(dialog);
      if (file) {
        dialog->CallMultiFilesSelected({*file});
      } else {
        dialog->CallFileSelectionCanceled();
      }
    });
    auto reactivate = Steps(Do([this]() {
                              file_dialog_stand_in_widget_->CloseNow();
                              file_dialog_stand_in_widget_.reset();
                              file_dialog_stand_in_delegate_.reset();
                            }),
                            ReactivateBrowserWindowAfterDialogCloses());
    if (order == FileDialogCloseOrder::kReactivateThenNotify) {
      return Steps(std::move(reactivate), std::move(notify_listener));
    }
    return Steps(std::move(notify_listener), std::move(reactivate));
  }

  auto CancelFileDialog(FileDialogCloseOrder order =
                            FileDialogCloseOrder::kReactivateThenNotify) {
    return CloseFileDialog(std::nullopt, order);
  }

  // Opens a native file dialog from the popup's "+" menu while editing, and
  // checks that it closes the popup and that canceling it refocuses the omnibox
  // with the draft and the caret position it had.
  void TestFileDialogWithDraftClosesPopupAndRestoresDraft(
      FileDialogCloseOrder order) {
    RunTestSequence(
        OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
        WaitForPopupShown(), ClearWebUIText(), InputWebUIText("example text"),
        WaitForOmniboxFocus(true), SelectWebUIInputRange(3, 3),
        OpenFileDialogFromPopupMenu(), WaitForPopupDismissed(),
        CheckPopupState(OmniboxPopupState::kNone),
        CheckUserInputInProgress(true), CancelFileDialog(order),
        WaitForOmniboxFocus(true), WaitForWebUIInputValue("example text"),
        CheckWebUIInputSelection(3, 3));
  }

  // Opens a native file dialog from the popup's "+" menu and selects a file in
  // it, and checks that the omnibox isn't refocused, which would reopen the
  // popup before AI Mode opens with the file.
  void TestSelectingFileDoesNotReopenPopup(FileDialogCloseOrder order) {
    base::ScopedAllowBlockingForTesting allow_blocking;
    base::ScopedTempDir temp_dir;
    ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
    const base::FilePath file = temp_dir.GetPath().AppendASCII("file.txt");
    ASSERT_TRUE(base::WriteFile(file, "text"));

    // Reading the file may finish after a failed sequence returns, so the
    // callback doesn't refer to the stack.
    auto ai_mode_opened =
        base::MakeRefCounted<base::RefCountedData<bool>>(false);
    bool popup_reopened = false;
    base::CallbackListSubscription popup_state_subscription;
    RunTestSequence(
        OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
        WaitForOmniboxFocus(true), Do([&]() {
          // Record that AI Mode opens rather than opening it.
          GetFileSelector()->set_open_ai_mode_callback(base::BindRepeating(
              [](scoped_refptr<base::RefCountedData<bool>> opened) {
                opened->data = true;
              },
              ai_mode_opened));
        }),
        OpenFileDialogFromPopupMenu(), WaitForPopupDismissed(), Do([&]() {
          popup_state_subscription =
              GetOmniboxControllerForTest()
                  ->popup_state_manager()
                  ->AddPopupStateChangedCallback(base::BindLambdaForTesting(
                      [&](OmniboxPopupState, OmniboxPopupState new_state) {
                        popup_reopened |= new_state == OmniboxPopupState::kFull;
                      }));
        }),
        CloseFileDialog(file, order),
        PollUntil([&]() { return ai_mode_opened->data; },
                  "WaitForAiModeOpened"),
        // Let any refocus posted on activation run.
        WaitForPopupTransitionLockout(),
        CheckResult([&]() { return popup_reopened; }, false,
                    "CheckPopupNotReopened"),
        CheckPopupState(OmniboxPopupState::kNone), CheckEditModelFocus(false),
        Do([this]() {
          GetFileSelector()->set_open_ai_mode_callback(
              base::RepeatingClosure());
        }));
  }

  // Presses Ctrl/Cmd+F and waits for the find bar to show with focus. The key
  // press goes to the popup, which holds activation while the omnibox is
  // focused, as a real one would. On macOS, the popup only redispatches an
  // unhandled key event to the browser if the event's window is key, so a key
  // press sent to the inactive browser window would be dropped. Opening the
  // find bar closes the popup unless a draft keeps it open.
  auto OpenFindBarFromKeyboard() {
    return Steps(SendPopupKeyPress(ui::VKEY_F, ui::EF_PLATFORM_ACCELERATOR),
                 PollUntil(
                     [this]() {
                       return GetFindBar()->IsFindBarVisible() &&
                              GetFindBar()->HasFocus();
                     },
                     "WaitForFindBarFocused"));
  }

  // Waits for the browser window, rather than the popup, to hold activation,
  // so that key presses reach its focused view.
  auto WaitForBrowserWidgetActive() {
    return PollUntil(
        [this]() {
          return BrowserView::GetBrowserViewForBrowser(browser())
              ->GetWidget()
              ->IsActive();
        },
        "WaitForBrowserWidgetActive");
  }

  // Waits until `TemplateURLService` has loaded and the WebUI searchbox's
  // `KeywordModeManager` has received both the default search engine keyword
  // and its matching `InputKeywordModel` entry.
  auto WaitForDefaultSearchKeywordReady() {
    return Steps(
        Do([this]() {
          search_test_utils::WaitForTemplateURLServiceToLoad(
              TemplateURLServiceFactory::GetForProfile(
                  browser()->GetProfile()));
        }),
        WaitForJsConditionAt(
            kPopupWebView, kPopupSearchbox,
            "(el) => {"
            "  const dse = el?.keywordModeManager?.defaultSearchEngineKeyword;"
            "  return !!dse && el.keywordModeManager.availableKeywordModels"
            "      .some(m => m.keyword.toLowerCase() === dse.toLowerCase());"
            "}"));
  }

  // Asserts that the popup is in "Search Google" keyword mode with an empty
  // input, types `query` with real key presses, presses Enter, and verifies
  // navigation to the Google search results page for `query`.
  auto VerifyDefaultSearchKeywordModeAndCommitSearch(std::string_view query) {
    static const DeepQuery kInputKeywordChip = {
        "omnibox-full-app", "omnibox-popup-searchbox", "cr-searchbox-input",
        "#keyword"};
    const std::string query_str(query);
    return Steps(
        WaitForPopupActive(), WaitForWebUIKeywordMode(true),
        WaitForMatch(kPopupWebView, kInputKeywordChip, "Search Google"),
        InAnyContext(WaitForWebUIInputValue("")),
        InAnyContext(CheckWebUIInputSelection(0, 0)), WaitForOmniboxText(u""),
        CheckUserInputInProgress(true), TypeWebUITextWithKeyPresses(query),
        InAnyContext(WaitForWebUIInputValue(query_str)),
        WaitForOmniboxText(base::ASCIIToUTF16(query)),
        WaitForWebUIKeywordMode(true), WaitForEditModelKeywordSelected(true),
        CheckResult(
            [this]() {
              const auto* dse = TemplateURLServiceFactory::GetForProfile(
                                    browser()->GetProfile())
                                    ->GetDefaultSearchProvider();
              return dse &&
                     GetOmniboxControllerForTest()->edit_model()->keyword() ==
                         dse->keyword();
            },
            true, "CheckDefaultSearchProviderKeywordSelected"),
        WaitForJsConditionAt(
            kPopupWebView, kPopupSearchbox,
            base::StringPrintf("(el) => !!el && el.dropdownIsVisible && "
                               "el.result?.input === %s",
                               base::GetQuotedJSONString(query).c_str())),
        InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_RETURN, ui::EF_NONE)
                         .SetMustRemainVisible(false)),
        WaitForGoogleSearch(kTab1, {{"q", query_str}}), WaitForPopupHidden(),
        WaitForOmniboxFocus(false));
  }

  // Opens an HTTPS page, blurs the omnibox so the webpage holds focus, sends
  // `key` + `modifiers` to the browser window to enter "Search Google" keyword
  // mode, then types "cats" and commits the search with Enter.
  void RunFocusSearchShortcutFromPageThenSearch(ui::KeyboardCode key,
                                                int modifiers) {
    ASSERT_TRUE(embedded_https_test_server().Start());
    const GURL url = embedded_https_test_server().GetURL("/title1.html");
    const std::string display_url = url.spec().substr(strlen("https://"));

    RunTestSequence(
        OpenInitialTabAndFocusOmnibox(kTab1, url),
        WaitForWebUIInputValue(display_url), WaitForDefaultSearchKeywordReady(),
        ClickWebPageBody(kTab1), WaitForPopupHidden(),
        UninstrumentWebContents(kPopupWebView), WaitForOmniboxFocus(false),
        WaitForBrowserWidgetActive(), WaitForPopupTransitionLockout(),
        SendKeyPress(kBrowserViewElementId, key, modifiers),
        WaitForPopupShown(),
        InAnyContext(
            InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
        WaitForOmniboxFocus(true), WaitForPopupActive(),
        VerifyDefaultSearchKeywordModeAndCommitSearch("cats"));
  }

  // Opens an HTTPS page, clicks the unfocused omnibox so the popup opens on an
  // unedited steady-state URL, sends `key` + `modifiers` to the popup to enter
  // "Search Google" keyword mode, then types "cats" and commits the search with
  // Enter.
  void RunFocusSearchShortcutWhileFocusedThenSearch(ui::KeyboardCode key,
                                                    int modifiers) {
    ASSERT_TRUE(embedded_https_test_server().Start());
    const GURL url = embedded_https_test_server().GetURL("/title1.html");
    const std::string display_url = url.spec().substr(strlen("https://"));

    RunTestSequence(
        WaitForBrowserActive(), AddInstrumentedTab(kTab1, url),
        WaitForWebContentsReady(kTab1), ClickUnfocusedOmnibox(),
        WaitForPopupReady(), WaitForWebUIInputValue(display_url),
        InAnyContext(CheckWebUIInputSelection(0, display_url.length())),
        CheckUserInputInProgress(false), WaitForDefaultSearchKeywordReady(),
        WaitForPopupActive(),
        InAnyContext(SendKeyPress(kPopupWebView, key, modifiers)),
        VerifyDefaultSearchKeywordModeAndCommitSearch("cats"));
  }

  auto CheckFindBarFocused() {
    return CheckResult([this]() { return GetFindBar()->HasFocus(); }, true,
                       "CheckFindBarFocused");
  }

  // Verifies that switching tabs gives focus back to the find bar in one tab
  // and to the omnibox in the other, as
  // `FindBarViewsUiTest.FocusRestoreOnTabSwitch` does for the Views omnibox.
  void RunFindBarFocusRestoreOnTabSwitchTest() {
    base::AutoReset<bool> disable_animations =
        FindBarHost::SetEnableAnimationsForTesting(false);
    auto show_find_bar_and_search = [this](std::u16string text) {
      return Steps(Do([this]() { FindBarController::From(browser())->Show(); }),
                   PollUntil(
                       [this]() {
                         return GetFindBar()->IsFindBarVisible() &&
                                GetFindBar()->HasFocus();
                       },
                       "WaitForFindBarFocused"),
                   EnterText(FindBarView::kTextField, std::move(text)));
    };

    RunTestSequence(
        // Open tab A (index 1) and search for "a".
        WaitForBrowserActive(),
        AddInstrumentedTab(kTab1, GURL("chrome://version/")),
        WaitForWebContentsReady(kTab1), WaitForPopupTransitionLockout(),
        show_find_bar_and_search(u"a"),
        // Open tab B (index 2), search for "b", then focus its omnibox.
        AddInstrumentedTab(kTab2, GURL("chrome://version/")),
        WaitForWebContentsReady(kTab2), WaitForPopupTransitionLockout(),
        show_find_bar_and_search(u"b"),
        SendKeyPress(kBrowserViewElementId, ui::VKEY_L,
                     ui::EF_PLATFORM_ACCELERATOR),
        WaitForPopupActive(),
        // Select tab A. Its find bar gets focus back, and keeps it.
        SwitchTab(kTabStripElementId, 1), WaitForPopupDismissed(),
        WaitForBrowserWidgetActive(),
        PollUntil([this]() { return GetFindBar()->HasFocus(); },
                  "WaitForFindBarFocusedInTabA"),
        WaitForPopupTransitionLockout(), CheckFindBarFocused(),
        // Select tab B. Its omnibox gets focus back, and keeps it.
        SwitchTab(kTabStripElementId, 2), WaitForPopupActive(),
        WaitForPopupTransitionLockout(), WaitForPopupActive());
  }

  // Verifies that navigating from the omnibox focuses the page. On Windows,
  // hiding the `kOmniboxPopupDesktopWidget` popup doesn't reactivate the
  // browser window by itself, and an inactive window skips focusing the page.
  void RunNavigateMovesFocusToWebContentsTest() {
    ASSERT_TRUE(embedded_test_server()->Start());
    const GURL url_a = embedded_test_server()->GetURL("/title1.html");
    const GURL url_b = embedded_test_server()->GetURL("/title2.html");

    auto is_page_focused = [this]() {
      auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
      return browser_view->GetFocusManager()->GetFocusedView() ==
             browser_view->GetActiveContentsWebView();
    };

    auto navigate_from_omnibox = [&](const GURL& target_url) {
      return Steps(
          FocusOmniboxAndWaitForPopupReady(), WaitForPopupActive(),
          InputWebUIText(target_url.spec()),
          // Wait for autocomplete results for `target_url` before pressing
          // Return.
          WaitForJsConditionAt(
              kPopupWebView, kPopupSearchbox,
              base::StringPrintf(
                  "(el) => !!el && el.dropdownIsVisible && el.result?.input "
                  "=== '%s'",
                  target_url.spec().c_str())),
          InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_RETURN, ui::EF_NONE)
                           .SetMustRemainVisible(false)),
          PollUntil(
              [this, target_url]() {
                return browser()
                           ->tab_strip_model()
                           ->GetActiveWebContents()
                           ->GetLastCommittedURL() == target_url;
              },
              "WaitForNavigationCommitted"),
          WaitForPopupState(OmniboxPopupState::kNone),
          WaitForBrowserWidgetActive(), CheckEditModelFocus(false),
          CheckNativeOmniboxViewUnfocused(),
          CheckResult(is_page_focused, true, "PageFocusedAfterNavigation"));
    };

    RunTestSequence(
        WaitForBrowserActive(), InstrumentTab(kTab1, 0),
        WaitForWebContentsReady(kTab1), navigate_from_omnibox(url_a),
        UninstrumentWebContents(kPopupWebView), navigate_from_omnibox(url_b));
  }

  // Waits until the active tab's find session searches for `text` and has
  // found at least one match.
  auto WaitForFindMatch(const std::u16string& text) {
    return PollUntil(
        [this, text]() {
          auto* find_tab_helper = find_in_page::FindTabHelper::FromWebContents(
              browser()->tab_strip_model()->GetActiveWebContents());
          return find_tab_helper && find_tab_helper->find_text() == text &&
                 find_tab_helper->find_result().number_of_matches() > 0;
        },
        "WaitForFindMatch");
  }

  // Moves the mouse to the boundary before `char_offset` in the WebUI input's
  // current text.
  auto MoveMouseToWebUIInputCharOffset(size_t char_offset) {
    return InAnyContext(MoveMouseTo(
        kPopupWebView,
        base::BindLambdaForTesting([char_offset](ui::TrackedElement* el) {
          return GetWebUIInputCharScreenPoint(el, char_offset);
        })));
  }

  // Clicks the boundary before `char_offset` in the WebUI input's current text.
  auto ClickWebUIInputAtCharOffset(size_t char_offset) {
    return Steps(MoveMouseToWebUIInputCharOffset(char_offset),
                 InSameContext(ClickMouse()));
  }

  auto EnableVerticalTabs() {
    return Steps(Do([this]() {
                   tabs::VerticalTabStripStateController::From(browser())
                       ->SetVerticalTabsEnabled(true);
                   RunScheduledLayouts();
                 }),
                 WaitForShow(kVerticalTabStripCollapseButtonElementId));
  }

  // Clicks the tab at `tab_index` in the vertical tab strip with a real click.
  auto ClickVerticalTab(int tab_index) {
    return Steps(
        MoveMouseTo(
            kBrowserViewElementId,
            base::BindLambdaForTesting([this, tab_index](ui::TrackedElement*) {
              TabStripRegionView* tab_strip =
                  BrowserView::GetBrowserViewForBrowser(browser())
                      ->tab_strip_view();
              return tab_strip
                  ->GetTabAnchorView(browser()
                                         ->tab_strip_model()
                                         ->GetTabAtIndex(tab_index)
                                         ->GetHandle())
                  ->GetBoundsInScreen()
                  .CenterPoint();
            })),
        ClickMouse());
  }

  views::Widget* GetBrowserWidget() {
    return BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
  }

  // Records whether the browser widget stops painting as active, until
  // `StopRecordingBrowserPaintAsActive()`.
  auto StartRecordingBrowserPaintAsActive() {
    return Do([this]() {
      browser_painted_as_inactive_ = false;
      paint_as_active_subscription_ =
          GetBrowserWidget()->RegisterPaintAsActiveChangedCallback(
              base::BindLambdaForTesting([this]() {
                if (!GetBrowserWidget()->ShouldPaintAsActive()) {
                  browser_painted_as_inactive_ = true;
                }
              }));
    });
  }

  auto StopRecordingBrowserPaintAsActive() {
    return Steps(CheckResult([this]() { return browser_painted_as_inactive_; },
                             false, "CheckBrowserNeverPaintedAsInactive"),
                 Do([this]() { paint_as_active_subscription_ = {}; }));
  }

  auto WaitForNoWebUIFocusRing() {
    return InAnyContext(WaitForJsConditionAt(
        kPopupWebView, kPopupSearchbox,
        "(el) => {\n"
        "  if (!el || el.hasAttribute('is-logically-focused_')) {\n"
        "    return false;\n"
        "  }\n"
        "  const wrapper = el.shadowRoot.querySelector('#inputWrapper');\n"
        "  if (!wrapper || wrapper.matches(':focus-within')) {\n"
        "    return false;\n"
        "  }\n"
        "  const boxShadow = getComputedStyle(wrapper).boxShadow;\n"
        "  return !/0px 0px 0px 1px(,|$)/.test(boxShadow);\n"
        "}"));
  }

  auto CheckNoLocationBarFocusRing() {
    return If(
        [this]() {
          return BrowserView::GetBrowserViewForBrowser(browser())
                     ->GetLocationBarView() != nullptr;
        },
        Then(WaitForLocationBarFocusRingHidden(),
             CheckLocationBarFocusRing(false)));
  }

  auto ClickUnfocusedWebUIInput() {
    return InSameContextAs(
        kPopupWebView,
        MoveMouseTo(kPopupWebView, DeepQueryToRelativePosition(kWebUIInput)),
        ClickMouse(ui_controls::LEFT, /*release=*/false), ReleaseMouse());
  }

 private:
  // Returns the screen point of the boundary between the characters before and
  // after `char_offset` in the WebUI input's current value, measured with the
  // input's computed font.
  static gfx::Point GetWebUIInputCharScreenPoint(ui::TrackedElement* el,
                                                 size_t char_offset) {
    auto* const contents = el->AsA<TrackedElementWebContents>();
    CHECK(contents);
    const base::Value result = contents->owner()->EvaluateAt(
        kWebUIInput, base::StringPrintf(R"((input) => {
          const style = getComputedStyle(input);
          const context = document.createElement('canvas').getContext('2d');
          context.font = [style.fontStyle, style.fontWeight, style.fontSize,
                          style.fontFamily].join(' ');
          context.letterSpacing = style.letterSpacing;
          const rect = input.getBoundingClientRect();
          const x = rect.left + parseFloat(style.borderLeftWidth) +
              parseFloat(style.paddingLeft) - input.scrollLeft +
              context.measureText(input.value.substring(0, %zu)).width;
          return [x, rect.top + rect.height / 2];
        })",
                                        char_offset));
    const auto& point = result.GetList();
    CHECK_EQ(point.size(), 2u);
    return contents->GetScreenBounds().origin() +
           gfx::Vector2d(std::round(point[0].GetDouble()),
                         std::round(point[1].GetDouble()));
  }

  base::test::ScopedFeatureList feature_list_;
  bool browser_painted_as_inactive_ = false;
  base::CallbackListSubscription paint_as_active_subscription_;
  std::optional<ui::FakeSelectFileDialog::ScopedFactory> file_dialog_factory_;
  // The bubble standing in for a native file dialog. The delegate must outlive
  // the widget, so it's declared first.
  std::unique_ptr<views::BubbleDialogDelegate> file_dialog_stand_in_delegate_;
  std::unique_ptr<views::Widget> file_dialog_stand_in_widget_;
  // The dialog shown by `ShowWindowModalDialog()`. The delegate must outlive
  // the widget, so it's declared first.
  std::unique_ptr<views::WidgetDelegate> modal_dialog_delegate_;
  std::unique_ptr<views::Widget> modal_dialog_widget_;
};

// Verifies that clicking a vertical tab, which is outside the top container,
// doesn't blur the omnibox before the tab switch saves its focus, so switching
// back restores it. See crbug.com/580059964.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ClickVerticalTabRestoresOmniboxFocus) {
  RunTestSequence(EnableVerticalTabs(), FocusOmniboxOnInitialNtp(kTab1),
                  UninstrumentWebContents(kPopupWebView),
                  OpenNtpAndWaitForPopupReady(kTab2),
                  UninstrumentWebContents(kPopupWebView), ClickVerticalTab(0),
                  WaitForPopupTransitionLockout(), CheckActiveTabIndex(0),
                  WaitForPopupReady(), UninstrumentWebContents(kPopupWebView),
                  ClickVerticalTab(1), WaitForPopupTransitionLockout(),
                  CheckActiveTabIndex(1), WaitForPopupReady());
}

// Verifies that the browser window keeps painting as active when a vertical
// tab is clicked while the omnibox is focused, which moves activation from the
// popup to the browser window and back. Otherwise vertical tabs' expand on
// hover collapses. See crbug.com/580059964.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ClickVerticalTabKeepsBrowserPaintingAsActive) {
  RunTestSequence(EnableVerticalTabs(), FocusOmniboxOnInitialNtp(kTab1),
                  UninstrumentWebContents(kPopupWebView),
                  OpenNtpAndWaitForPopupReady(kTab2), WaitForPopupActive(),
                  StartRecordingBrowserPaintAsActive(),
                  UninstrumentWebContents(kPopupWebView), ClickVerticalTab(0),
                  WaitForPopupTransitionLockout(), CheckActiveTabIndex(0),
                  WaitForPopupReady(), WaitForPopupActive(),
                  UninstrumentWebContents(kPopupWebView), ClickVerticalTab(1),
                  WaitForPopupTransitionLockout(), CheckActiveTabIndex(1),
                  WaitForPopupReady(), WaitForPopupActive(),
                  StopRecordingBrowserPaintAsActive());
}

// Verifies that the WebUI Omnibox input element aligns with the native
// LocationBarView bounds.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       AlignmentMatchesLocationBar) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "el => !!el.shadowRoot.querySelector('#input')"),
      Do([this]() {
        auto* location_bar =
            BrowserView::GetBrowserViewForBrowser(browser())->GetLocationBar();
        const gfx::Rect location_bar_bounds = location_bar->BoundsInScreen();
        auto* popup_view = static_cast<OmniboxPopupViewWebUI*>(
            location_bar->GetOmniboxPopupView());
        auto* webui = popup_view->popup_host()->GetWebUIContent();
        content::EvalJsResult result =
            content::EvalJs(webui->GetWebContents(), R"(
              const r = document.querySelector('omnibox-full-app')
                  ?.shadowRoot?.querySelector('omnibox-popup-searchbox')
                  ?.shadowRoot?.querySelector('#input')?.getBoundingClientRect();
              [r.x, r.y, r.width, r.height];
            )");
        const auto& rect = result.ExtractList();
        ASSERT_EQ(rect.size(), 4u);
        const gfx::Point origin = webui->GetBoundsInScreen().origin();
        EXPECT_EQ(std::round(origin.x() + rect[0].GetDouble()),
                  location_bar_bounds.x());
        EXPECT_EQ(std::round(origin.y() + rect[1].GetDouble()),
                  location_bar_bounds.y());
        EXPECT_EQ(std::round(rect[2].GetDouble()), location_bar_bounds.width());
        EXPECT_EQ(std::round(rect[3].GetDouble()),
                  location_bar_bounds.height());
      }));
}

// Verifies that the popup stays over the location bar while the browser window
// keeps moving, e.g. during a window drag in any direction or a resize from the
// top edge. The first move clears the suggestions, which resizes and re-aligns
// the popup as a side effect, so it's the later moves that would leave the
// popup behind.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       PopupFollowsLocationBarWhenWindowMoves) {
  if (SkipIfHostUnboundedInLocationBar(
          "Tests the popup widget's geometry, which the "
          "unbounded location bar host doesn't have.")) {
    return;
  }
  // The popup widget's offset from the location bar.
  auto get_popup_offset = [this]() {
    views::Widget* popup_widget = GetPopupWidget(browser());
    CHECK(popup_widget);
    const gfx::Point location_bar_origin =
        BrowserView::GetBrowserViewForBrowser(browser())
            ->GetLocationBar()
            ->BoundsInScreen()
            .origin();
    return popup_widget->GetWindowBoundsInScreen().origin() -
           location_bar_origin;
  };
  gfx::Vector2d initial_offset;
  // Moves the window by `delta`, then moves its top edge down by `top_inset`,
  // and waits for the popup to be back over the location bar.
  auto move_window_and_wait = [&](gfx::Vector2d delta, int top_inset) {
    return Steps(
        Do([this, delta, top_inset]() {
          views::Widget* browser_widget =
              BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
          gfx::Rect bounds = browser_widget->GetWindowBoundsInScreen();
          bounds.Offset(delta);
          bounds.Inset(gfx::Insets::TLBR(top_inset, 0, 0, 0));
          browser_widget->SetBounds(bounds);
        }),
        PollUntil([&]() { return get_popup_offset() == initial_offset; },
                  "WaitForPopupAlignedWithLocationBar"));
  };
  RunTestSequence(FocusOmniboxOnInitialNtp(kTab1), WaitForPopupActive(),
                  Do([&]() { initial_offset = get_popup_offset(); }),
                  // Drag right, down, left and up.
                  move_window_and_wait(gfx::Vector2d(40, 0), 0),
                  move_window_and_wait(gfx::Vector2d(0, 40), 0),
                  move_window_and_wait(gfx::Vector2d(-40, 0), 0),
                  move_window_and_wait(gfx::Vector2d(0, -40), 0),
                  // Resize from the top edge, down and back up.
                  move_window_and_wait(gfx::Vector2d(), 40),
                  move_window_and_wait(gfx::Vector2d(), -40));
}

// Verifies that the popup stays over the location bar when resizing the
// vertical tab strip moves the location bar without resizing it. That happens
// in a narrow window, where the location bar is at its minimum width and other
// toolbar children, e.g. the profile chip's label, absorb the toolbar's width
// change. Which children absorb it first varies by platform, so the test fixes
// the location bar's width instead.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       PopupFollowsLocationBarWhenVerticalTabStripResizes) {
  if (SkipIfHostUnboundedInLocationBar(
          "Tests the popup widget's geometry, which the "
          "unbounded location bar host doesn't have.")) {
    return;
  }
  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());
  LocationBarView* const location_bar =
      browser_view->toolbar()->location_bar_view();
  if (!location_bar) {
    GTEST_SKIP() << "Needs the Views location bar.";
  }
  // The popup widget's offset from the location bar.
  auto get_popup_offset = [&]() {
    views::Widget* popup_widget = GetPopupWidget(browser());
    CHECK(popup_widget);
    return popup_widget->GetWindowBoundsInScreen().origin() -
           location_bar->GetBoundsInScreen().origin();
  };
  gfx::Vector2d initial_offset;
  gfx::Rect location_bar_bounds;
  // Resizes the vertical tab strip by `resize_amount`, checks that this moved
  // the location bar without resizing it, and waits for the popup to be back
  // over the location bar.
  auto resize_vertical_tab_strip_and_wait = [&](int resize_amount) {
    return Steps(
        Do([&, resize_amount]() {
          location_bar_bounds = location_bar->GetBoundsInScreen();
          VerticalTabStripRegionView* const region_view =
              browser_view->vertical_tab_strip_region_view_for_testing();
          region_view->OnResize(resize_amount, /*done_resizing=*/false);
          region_view->OnResize(resize_amount, /*done_resizing=*/true);
          RunScheduledLayouts();
        }),
        CheckResult(
            [&, resize_amount]() {
              return location_bar->GetBoundsInScreen() ==
                     location_bar_bounds + gfx::Vector2d(resize_amount, 0);
            },
            true, "CheckLocationBarMovedWithoutResizing"),
        PollUntil([&]() { return get_popup_offset() == initial_offset; },
                  "WaitForPopupAlignedWithLocationBar"));
  };
  RunTestSequence(
      EnableVerticalTabs(), FocusOmniboxOnInitialNtp(kTab1),
      WaitForPopupActive(), Do([&]() {
        // Keep the location bar at its current width as the toolbar resizes.
        location_bar->SetPreferredSize(location_bar->size());
        location_bar->SetProperty(
            views::kFlexBehaviorKey,
            views::FlexSpecification(views::MinimumFlexSizeRule::kPreferred,
                                     views::MaximumFlexSizeRule::kPreferred));
        RunScheduledLayouts();
        initial_offset = get_popup_offset();
      }),
      // Narrow the vertical tab strip, then widen it back.
      resize_vertical_tab_strip_and_wait(-20),
      resize_vertical_tab_strip_and_wait(20));
}

// Verifies that the full WebUI omnibox popup loads layout_constants_v0.css and
// applies the generated `--location-bar-height` variable on the searchbox.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       LoadsLayoutConstantsStylesheet) {
  const std::string expected_height = base::StringPrintf(
      "%dpx", GetLayoutConstant(LayoutConstant::kLocationBarHeight));
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InAnyContext(WaitForJsConditionAt(
          kPopupWebView, kPopupSearchbox,
          base::StringPrintf(
              "(el) => !!el && "
              "window.getComputedStyle(el)"
              ".getPropertyValue('--location-bar-height').trim() === '%s'",
              expected_height.c_str()))));
}

// Verifies that focusing the omnibox on the NTP, which has no page favicon to
// show, shows the default search provider icon in the input row.
// TODO(crbug.com/582497286): Failing on ChromeOS branded builds in dark mode.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_InputIconOnNtpFocusShowsDefaultSearchProviderIcon \
  DISABLED_InputIconOnNtpFocusShowsDefaultSearchProviderIcon
#else
#define MAYBE_InputIconOnNtpFocusShowsDefaultSearchProviderIcon \
  InputIconOnNtpFocusShowsDefaultSearchProviderIcon
#endif
IN_PROC_BROWSER_TEST_P(
    FullWebUIOmniboxInteractiveTest,
    MAYBE_InputIconOnNtpFocusShowsDefaultSearchProviderIcon) {
  RunTestSequence(
      // Opening an NTP focuses the omnibox.
      WaitForBrowserActive(), WaitForPopupTransitionLockout(),
      AddInstrumentedTab(kTab1, GURL(chrome::kChromeUINewTabURL)),
      WaitForWebContentsReady(kTab1), WaitForPopupReady(),
      WaitForWebUIInputValue(""),
      WaitForInputIconShowsDefaultSearchProviderIcon(
          /*expect_search_match=*/false));
}

// Verifies that clicking the omnibox on an HTTPS page that serves a favicon
// shows that favicon in the input row.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       InputIconOnPageFocusShowsPageFavicon) {
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL url =
      embedded_https_test_server().GetURL("/favicon/page_with_favicon.html");

  RunTestSequence(OpenTabWithFavicon(kTab1, url), ClickUnfocusedOmnibox(),
                  WaitForPopupReady(), WaitForInputIconShowsPageFavicon(url));
}

// Verifies that the input row icon follows what the user types: the page
// favicon gives way to the default search provider icon for a query, and to the
// URL's favicon for a URL.
// TODO(crbug.com/582497286): Failing on ChromeOS branded builds in dark mode.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_InputIconUpdatesWhileTyping DISABLED_InputIconUpdatesWhileTyping
#else
#define MAYBE_InputIconUpdatesWhileTyping InputIconUpdatesWhileTyping
#endif
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       MAYBE_InputIconUpdatesWhileTyping) {
#if BUILDFLAG(IS_LINUX) &&                                      \
    (defined(MEMORY_SANITIZER) || defined(ADDRESS_SANITIZER) || \
     defined(THREAD_SANITIZER) || !defined(NDEBUG))
  if (IsWebUIToolbarEnabled()) {
    GTEST_SKIP()
        << "TODO(crbug.com/578703415): With the WebUI toolbar, the typed "
           "character flakily never shows up in the WebUI input on "
           "Linux sanitizer and debug builds.";
  }
#endif
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL url =
      embedded_https_test_server().GetURL("/favicon/page_with_favicon.html");

  RunTestSequence(
      OpenTabWithFavicon(kTab1, url), ClickUnfocusedOmnibox(),
      WaitForPopupReady(), WaitForPopupActive(),
      WaitForInputIconShowsPageFavicon(url),
      // Clicking the omnibox selects the URL, so a single key press replaces it
      // with a search query.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_H, ui::EF_NONE)),
      InAnyContext(WaitForWebUIInputValue("h")),
      WaitForInputIconShowsDefaultSearchProviderIcon(
          /*expect_search_match=*/true),
      // Use `InputWebUIText` for the multi-character URL to avoid
      // layout-dependent punctuation keycodes.
      ClearWebUIText(), InputWebUIText("example.com"),
      WaitForInputIconShowsUrlMatchFavicon("example.com"));
}

// Verifies that the input row icon follows the selection while arrowing
// between a URL match and a search match.
// TODO(crbug.com/582497286): Failing on ChromeOS branded builds in dark mode.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_InputIconUpdatesWhileArrowing \
  DISABLED_InputIconUpdatesWhileArrowing
#else
#define MAYBE_InputIconUpdatesWhileArrowing InputIconUpdatesWhileArrowing
#endif
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       MAYBE_InputIconUpdatesWhileArrowing) {
  RunTestSequence(
      // Opening an NTP focuses the omnibox.
      WaitForBrowserActive(), WaitForPopupTransitionLockout(),
      AddInstrumentedTab(kTab1, GURL(chrome::kChromeUINewTabURL)),
      WaitForWebContentsReady(kTab1), WaitForPopupReady(), WaitForPopupActive(),
      // The default match for a URL is a URL match.
      InputWebUIText("example.com"),
      WaitForInputIconShowsUrlMatchFavicon("example.com"),
      InAnyContext(
          WaitForElementToRender(kPopupWebView, kFirstSuggestionMatch)),
      // Arrow down to a search match.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_DOWN, ui::EF_NONE)),
      WaitForInputIconShowsDefaultSearchProviderIcon(
          /*expect_search_match=*/true),
      // Arrow back up to the URL match.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_UP, ui::EF_NONE)),
      WaitForInputIconShowsUrlMatchFavicon("example.com"));
}

// Verifies the draft, selection range, and focus are restored after typing an
// uncommitted draft in one tab, switching away to another tab, and switching
// back to the original tab.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ActiveUncommittedDraft) {
  RunTestSequence(
      // Open Tab 1 and focus Omnibox to open WebUI popup.
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("hello world"),
      InAnyContext(ExecuteJsAt(kPopupWebView, kWebUIInput, R"((el) => {
        el.setSelectionRange(2, 7);
        el.ownerDocument.dispatchEvent(new Event('selectionchange'));
      })")),
      InAnyContext(CheckJsResultAt(
          kPopupWebView, kWebUIInput,
          "el => `${el.selectionStart}|${el.selectionEnd}`", "2|7")),
      // Switch to Tab 2.
      AddInstrumentedTab(kTab2, GURL("about:blank")),
      WaitForWebContentsReady(kTab2), UninstrumentWebContents(kPopupWebView),
      // Switch back to Tab 1.
      SwitchTabAndRestorePopup(kTabStripElementId, 1),
      // Verify the WebUI input text is "hello world".
      WaitForWebUIInputValue("hello world"),
      // Verify the selection range is still (2, 7).
      InAnyContext(CheckJsResultAt(
          kPopupWebView, kWebUIInput,
          "el => `${el.selectionStart}|${el.selectionEnd}`", "2|7")));
}

// Verifies that, like with the Views omnibox, an IME composition in the WebUI
// input ends before the input shows another tab's text, so that the IME doesn't
// carry on composing into that text, and that the first tab's draft keeps the
// composed text.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ImeCompositionEndsOnTabSwitch) {
  // TODO(crbug.com/592611692): Unskip once the unbounded popup in the location
  // bar restores the caret when an IME composition ends on a tab switch.
  if (SkipIfHostUnboundedInLocationBar("The unbounded popup in the location "
                                       "bar doesn't restore the caret.")) {
    return;
  }
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("abc"),
      // Record the text of each composition that ends.
      InAnyContext(ExecuteJsAt(kPopupWebView, kWebUIInput, R"(el => {
        window.endedCompositions = [];
        el.addEventListener(
            'compositionend', e => window.endedCompositions.push(e.data));
      })")),
      SetWebUICompositionText(u"def"),
      InAnyContext(WaitForWebUIInputValue("abcdef")),
      // Open a New Tab Page. Its omnibox is focused too, so the input stays
      // focused.
      AddInstrumentedTab(kTab2, GURL(chrome::kChromeUINewTabURL)),
      WaitForWebContentsReady(kTab2), InAnyContext(WaitForWebUIInputValue("")),
      // The composition ended before the input showed the New Tab Page's empty
      // text.
      InAnyContext(CheckJsResultAt(kPopupWebView, kWebUIInput,
                                   "() => window.endedCompositions.join()",
                                   "def")),
      // Switch back to Tab 1, whose draft has the composed text, with the caret
      // after it.
      UninstrumentWebContents(kPopupWebView),
      SwitchTabAndRestorePopup(kTabStripElementId, 1),
      WaitForWebUIInputValue("abcdef"), CheckWebUIInputSelection(6, 6));
}

// Verifies that, like with the Views omnibox, text committed from an IME
// composition in the WebUI input is handled like typed text: it's inline
// autocompleted, and it's undone as one edit.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ImeCompositionCommitIsHandledLikeTyping) {
  AddTypedUrlToHistory(GURL("http://example.com/"));
  RunTestSequence(OpenNtpAndWaitForPopupReady(kTab1),
                  SetWebUICompositionText(u"exa"),
                  InAnyContext(WaitForWebUIInputValue("exa")),
                  // Committing the composition inline autocompletes it.
                  CommitWebUIComposition(u"exa"),
                  InAnyContext(WaitForWebUIInputValue("example.com")),
                  InAnyContext(CheckWebUIInputSelection(3, 11)),
                  // Undo removes the committed text.
                  PressWebUIAcceleratorKey(ui::VKEY_Z),
                  InAnyContext(WaitForWebUIInputValue("")));
}

// Verifies that, like with the Views omnibox, inline autocompletion doesn't
// replace the text of an IME composition while the user composes it. Unlike the
// Views omnibox, which shows the inline autocompletion in a separate label
// after the composition (see `LocationBarView::SetImeInlineAutocompletion()`),
// the WebUI input doesn't show it until the composition is committed (see
// `ImeCompositionCommitIsHandledLikeTyping`).
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ImeCompositionIsNotInlineAutocompleted) {
  AddTypedUrlToHistory(GURL("http://example.com/"));
  RunTestSequence(
      OpenNtpAndWaitForPopupReady(kTab1), SetWebUICompositionText(u"exa"),
      // Wait for the results for the composed text, which have the URL that
      // the text would be inline autocompleted to if it were typed.
      WaitForJsConditionAt(
          kPopupWebView, kPopupSearchbox,
          "(el) => el && el.dropdownIsVisible && el.result?.input === 'exa' && "
          "el.result.matches.some("
          "m => m.destinationUrl === 'http://example.com/')"),
      // The input still has just the composed text, with the caret after it
      // and nothing selected.
      InAnyContext(
          CheckJsResultAt(kPopupWebView, kWebUIInput, "el => el.value", "exa")),
      InAnyContext(CheckWebUIInputSelection(3, 3)));
}

// Verifies that CJK text composed with an IME is shown in the WebUI input and
// queried for suggestions while it's composed and once it's committed, and that
// it's searched for unchanged.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ImeCjkTextIsShownAndSearched) {
  // Like a Japanese IME, compose "nihon" in kana, then convert it to kanji.
  const std::u16string kKana = u"にほん";
  const std::u16string kKanji = u"日本";
  RunTestSequence(
      OpenNtpAndWaitForPopupReady(kTab1), SetWebUICompositionText(kKana),
      InAnyContext(WaitForWebUIInputValue(base::UTF16ToUTF8(kKana))),
      WaitForVerbatimMatch(kPopupWebView, kDefaultMatchSuggestion,
                           base::UTF16ToUTF8(kKana)),
      WaitForOmniboxText(kKana), SetWebUICompositionText(kKanji),
      InAnyContext(WaitForWebUIInputValue(base::UTF16ToUTF8(kKanji))),
      WaitForVerbatimMatch(kPopupWebView, kDefaultMatchSuggestion,
                           base::UTF16ToUTF8(kKanji)),
      WaitForOmniboxText(kKanji), CommitWebUIComposition(kKanji),
      InAnyContext(CheckWebUIInputSelection(2, 2)),
      InAnyContext(WaitForWebUIInputValue(base::UTF16ToUTF8(kKanji))),
      WaitForVerbatimMatch(kPopupWebView, kDefaultMatchSuggestion,
                           base::UTF16ToUTF8(kKanji)),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_RETURN, ui::EF_NONE)
                       .SetMustRemainVisible(false)),
      WaitForGoogleSearch(kTab1, {{"q", base::UTF16ToUTF8(kKanji)}}));
}

// Verifies that an IME composition in the WebUI input is underlined. Blink
// paints the default composition underline (which `SetWebUICompositionText()`
// gets, since it passes no spans) in the input's text fill color, so while
// composing, the input must paint its text in an opaque color, rather than
// leave it transparent for the #mirror under it to paint.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ImeCompositionIsUnderlined) {
  // Waits until the input (`expected_input` is true) or the #mirror under it,
  // and not both, paints the input's text.
  auto wait_for_text_painter = [this](bool expected_input) {
    return InAnyContext(WaitForJsConditionAt(
        kPopupWebView, kWebUIInput,
        base::StringPrintf(R"((el) => {
          const fill =
              getComputedStyle(el).getPropertyValue('-webkit-text-fill-color');
          const mirror = el.getRootNode().getElementById('mirror');
          const inputPaints = fill !== 'rgba(0, 0, 0, 0)';
          const mirrorPaints =
              getComputedStyle(mirror).visibility === 'visible';
          return inputPaints === %s && mirrorPaints !== inputPaints;
        })",
                           expected_input ? "true" : "false")));
  };
  RunTestSequence(OpenNtpAndWaitForPopupReady(kTab1), InputWebUIText("abc"),
                  wait_for_text_painter(false),
                  SetWebUICompositionText(u"にほん"),
                  InAnyContext(WaitForWebUIInputValue("abcにほん")),
                  wait_for_text_painter(true), SetWebUICompositionText(u"日本"),
                  InAnyContext(WaitForWebUIInputValue("abc日本")),
                  wait_for_text_painter(true), CommitWebUIComposition(u"日本"),
                  wait_for_text_painter(false),
                  InAnyContext(CheckJsResultAt(kPopupWebView, kWebUIInput,
                                               "el => el.value", "abc日本")));
}

// Verifies that accented Latin and Devanagari (Hindi) text, which keyboard
// layouts enter without composing, is shown in the WebUI input and its
// suggestions, and is searched for unchanged.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       NonAsciiTextIsShownAndSearched) {
  const std::u16string kGerman = u"Grüße";
  // "Namaste", with a virama and a dependent vowel sign, which combine with
  // the letters before them.
  const std::u16string kHindi = u"नमस्ते";
  const std::u16string kText = kGerman + u" " + kHindi;
  RunTestSequence(
      OpenNtpAndWaitForPopupReady(kTab1), CommitWebUIComposition(kGerman),
      InAnyContext(WaitForWebUIInputValue(base::UTF16ToUTF8(kGerman))),
      WaitForVerbatimMatch(kPopupWebView, kDefaultMatchSuggestion,
                           base::UTF16ToUTF8(kGerman)),
      WaitForOmniboxText(kGerman), CommitWebUIComposition(u" " + kHindi),
      InAnyContext(WaitForWebUIInputValue(base::UTF16ToUTF8(kText))),
      WaitForVerbatimMatch(kPopupWebView, kDefaultMatchSuggestion,
                           base::UTF16ToUTF8(kText)),
      WaitForOmniboxText(kText), InAnyContext(CheckWebUIInputSelection(12, 12)),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_RETURN, ui::EF_NONE)
                       .SetMustRemainVisible(false)),
      WaitForGoogleSearch(kTab1, {{"q", base::UTF16ToUTF8(kText)}}));
}

// Verifies that, like the Views omnibox, the WebUI input lays out a query in
// the direction of its text, but a URL left-to-right whatever its text, and
// aligns both to the UI's leading edge. The arrow keys move the caret in the
// direction of the text's layout.
//
// TODO(crbug.com/499819853): Also move the caret within the right-to-left host
// of the URL once Blink moves the caret visually there, like the Views omnibox
// does. Until then, Blink moves it logically, in the line's direction.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       BidiTextLayoutAndCaretMovement) {
  // "Marhaba" ("hello") in Arabic.
  const std::u16string kArabic = u"\u0645\u0631\u062D\u0628\u0627";
  const std::u16string kUrl = kArabic + u".com";
  auto press_arrow_key = [this](ui::KeyboardCode key, int expected_caret) {
    return Steps(
        InAnyContext(SendKeyPress(kPopupWebView, key, ui::EF_NONE)),
        InAnyContext(CheckWebUIInputSelection(expected_caret, expected_caret)));
  };
  RunTestSequence(
      OpenNtpAndWaitForPopupReady(kTab1), CommitWebUIComposition(kArabic),
      InAnyContext(WaitForWebUIInputValue(base::UTF16ToUTF8(kArabic))),
      WaitForVerbatimMatch(kPopupWebView, kDefaultMatchSuggestion,
                           base::UTF16ToUTF8(kArabic)),
      // The query is laid out right-to-left, but aligned to the left.
      WaitForJsConditionAt(kPopupWebView, kWebUIInput,
                           "(el) => el && el.dir === 'auto' && "
                           "el.matches(':dir(rtl)') && "
                           "getComputedStyle(el).textAlign === 'left'"),
      // The caret is at the end of the text, on its left. Right moves it back
      // through the text and Left moves it forward.
      InAnyContext(CheckWebUIInputSelection(5, 5)),
      press_arrow_key(ui::VKEY_RIGHT, 4), press_arrow_key(ui::VKEY_RIGHT, 3),
      press_arrow_key(ui::VKEY_LEFT, 4),
      // Replace the query with a URL whose host is right-to-left.
      SelectAllWebUIInput(), CommitWebUIComposition(kUrl),
      InAnyContext(WaitForWebUIInputValue(base::UTF16ToUTF8(kUrl))),
      // The URL is laid out left-to-right, though its first character would
      // lay out a query right-to-left.
      WaitForJsConditionAt(kPopupWebView, kWebUIInput,
                           "(el) => el && el.dir === 'ltr' && "
                           "el.matches(':dir(ltr)') && "
                           "getComputedStyle(el).textAlign === 'left'"),
      // The end of the URL is the end of its TLD, on the right. Left moves the
      // caret back through the TLD.
      PressWebUIHomeOrEndKey(/*to_start=*/false),
      InAnyContext(CheckWebUIInputSelection(9, 9)),
      press_arrow_key(ui::VKEY_LEFT, 8), press_arrow_key(ui::VKEY_LEFT, 7));
}

// Runs the Full WebUI omnibox tests with a right-to-left UI.
class FullWebUIOmniboxRtlInteractiveTest
    : public FullWebUIOmniboxInteractiveTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    FullWebUIOmniboxInteractiveTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(switches::kForceUIDirection,
                                    switches::kForceDirectionRTL);
  }
};

// Verifies that, like the Views omnibox, the WebUI input aligns text to the
// right in a right-to-left UI, whatever the text's direction, and that the
// arrow keys move the caret through left-to-right text in its direction.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxRtlInteractiveTest,
                       TextAlignsToUiLeadingEdge) {
  const DeepQuery kWebUIInputMirror = {"omnibox-full-app",
                                       "omnibox-popup-searchbox",
                                       "cr-searchbox-input", "#mirror"};
  // "Marhaba" ("hello") in Arabic.
  const std::u16string kArabic = u"\u0645\u0631\u062D\u0628\u0627";
  RunTestSequence(
      OpenNtpAndWaitForPopupReady(kTab1),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.matches(':dir(rtl)')"),
      CommitWebUIComposition(u"example.com"),
      InAnyContext(WaitForWebUIInputValue("example.com")),
      // The URL is laid out left-to-right, but aligned to the right, both by
      // the input, which draws the caret and the selection, and by its
      // mirror, which draws the text.
      WaitForJsConditionAt(kPopupWebView, kWebUIInput,
                           "(el) => el && el.matches(':dir(ltr)') && "
                           "getComputedStyle(el).textAlign === 'right'"),
      WaitForJsConditionAt(kPopupWebView, kWebUIInputMirror,
                           "(el) => el && el.matches(':dir(ltr)') && "
                           "getComputedStyle(el).textAlign === 'right'"),
      // Left moves the caret back through the text.
      InAnyContext(CheckWebUIInputSelection(11, 11)),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_LEFT, ui::EF_NONE)),
      InAnyContext(CheckWebUIInputSelection(10, 10)),
      // A right-to-left query is aligned to the right too.
      SelectAllWebUIInput(), CommitWebUIComposition(kArabic),
      InAnyContext(WaitForWebUIInputValue(base::UTF16ToUTF8(kArabic))),
      WaitForJsConditionAt(kPopupWebView, kWebUIInput,
                           "(el) => el && el.matches(':dir(rtl)') && "
                           "getComputedStyle(el).textAlign === 'right'"),
      WaitForJsConditionAt(kPopupWebView, kWebUIInputMirror,
                           "(el) => el && el.matches(':dir(rtl)') && "
                           "getComputedStyle(el).textAlign === 'right'"));
}

INSTANTIATE_TEST_SUITE_P(All,
                         FullWebUIOmniboxRtlInteractiveTest,
                         AllPopupHostTestParams(),
                         &FullWebUIOmniboxTestParamsName);

// Verifies that the WebUI input expects URLs, like the Views omnibox.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest, WebUIInputExpectsUrls) {
  RunTestSequence(
      OpenNtpAndWaitForPopupReady(kTab1),
      InAnyContext(WaitForJsConditionAt(kPopupWebView, kWebUIInput,
                                        "(el) => el.inputMode === 'url'")));
}

// Verifies that a custom selection range on a steady-state URL is preserved
// when switching away from the tab and returning to it.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       PermanentUrlSelectionRangePreservedAcrossTabSwitch) {
  RunTestSequence(
      // Open Tab 1 at chrome://version/ and focus Omnibox.
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      // Select a sub-range of the permanent URL without typing a draft.
      InAnyContext(ExecuteJsAt(kPopupWebView, kWebUIInput, R"((el) => {
        el.setSelectionRange(9, 16);
        el.ownerDocument.dispatchEvent(new Event('selectionchange'));
      })")),
      InAnyContext(CheckJsResultAt(
          kPopupWebView, kWebUIInput,
          "el => `${el.selectionStart}|${el.selectionEnd}`", "9|16")),
      // Switch to Tab 2.
      AddInstrumentedTab(kTab2, GURL("about:blank")),
      WaitForWebContentsReady(kTab2), UninstrumentWebContents(kPopupWebView),
      // Switch back to Tab 1.
      SwitchTabAndRestorePopup(kTabStripElementId, 1),
      WaitForWebUIInputValue("chrome://version"),
      WaitForPopupTransitionLockout(),
      // Verify the sub-range on the permanent URL is still (9, 16).
      InAnyContext(CheckJsResultAt(
          kPopupWebView, kWebUIInput,
          "el => `${el.selectionStart}|${el.selectionEnd}`", "9|16")));
}

// Verifies that a selection set on the native Views omnibox while the popup is
// closed is transferred correctly to the WebUI popup input when it opens, and
// that subsequent native selections update properly rather than reusing stale
// WebUI state.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       NativeSelectionTransfersToWebUIOnPopupOpen) {
  RunTestSequence(
      // Open Tab 1 at chrome://version/ and set a WebUI selection (9, 16).
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InAnyContext(ExecuteJsAt(kPopupWebView, kWebUIInput, R"((el) => {
        el.setSelectionRange(9, 16);
        el.ownerDocument.dispatchEvent(new Event('selectionchange'));
      })")),
      InAnyContext(CheckJsResultAt(
          kPopupWebView, kWebUIInput,
          "el => `${el.selectionStart}|${el.selectionEnd}`", "9|16")),
      // Close the popup.
      ClickWebPageBody(kTab1), WaitForPopupHidden(), WaitForOmniboxFocus(false),
      UninstrumentWebContents(kPopupWebView),
      // Set a different selection (0, 6) on the native view and open popup.
      Do([this]() {
        // Go through `LocationBar` rather than `LocationBarView`: with the
        // WebUI toolbar there is no `LocationBarView`, and
        // `BrowserView::GetLocationBarView()` returns null.
        auto* location_bar =
            BrowserWindow::FromBrowser(browser())->GetLocationBar();
        location_bar->GetOmniboxView()->SetSelectionBounds(gfx::Range(0, 6));
        if (auto* popup_view = location_bar->GetOmniboxPopupView()) {
          popup_view->OnFocus(/*query_zps=*/true, /*select_all=*/false,
                              /*show_full_url=*/false);
        }
      }),
      // Verify popup opens and the WebUI input receives (0, 6) instead of (9,
      // 16).
      WaitForPopupShown(),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      WaitForWebUIInputValue("chrome://version"),
      WaitForPopupTransitionLockout(),
      InAnyContext(CheckJsResultAt(
          kPopupWebView, kWebUIInput,
          "el => `${el.selectionStart}|${el.selectionEnd}`", "0|6")));
}

// Verifies that highlighting a match, switching tabs, and switching back
// preserves the highlighted match text.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest, HighlightAndSwitchTab) {
  RunTestSequence(
      // Open Tab 1 and focus Omnibox to open WebUI popup.
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("a"),
      // Wait for the first suggestion to appear.
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      // Send ArrowDown key to highlight a match.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_DOWN, ui::EF_NONE)),
      // Verify the WebUI input text is "suggestion-1".
      WaitForWebUIInputValue("suggestion-1"),
      // Switch to Tab 2.
      AddInstrumentedTab(kTab2, GURL("about:blank")),
      WaitForWebContentsReady(kTab2), UninstrumentWebContents(kPopupWebView),
      // Switch back to Tab 1.
      SwitchTabAndRestorePopup(kTabStripElementId, 1),
      // Verify the WebUI input text is still "suggestion-1".
      WaitForWebUIInputValue("suggestion-1"));
}

// Verifies that each selection change is narrated once, by moving
// accessibility focus onto a new option that already holds its label, which
// braille and "read current item" then present. Nothing renames the focused
// node, which some screen readers, like Orca, narrate on top, and nothing is
// notified on top either. The focused option is the only selected one, so
// screen readers that follow the listbox's selection, like Orca, stay on it,
// and removing the replaced option tells them nothing. See b:597363618.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       SelectionChangeNarratedOnceByFocusedOption) {
  content::ScopedAccessibilityModeOverride ax_mode(ui::kAXModeComplete);
  // What the popup's accessibility tree tells screen readers besides focus
  // changes: the labels notified, and the name changes of the focused node.
  std::vector<std::string> notified_labels;
  int focus_name_changes = 0;
  // The listbox's state as of each event fired while an option has
  // accessibility focus.
  struct Observation {
    ui::AXEventGenerator::Event event;
    ui::AXNodeID target;
    ui::AXNodeID focus;
    ui::AXNodeID listbox;
    size_t options;
    // Whether the focused option is the one and only selected option.
    bool only_focus_selected;
  };
  std::vector<Observation> observations;
  // The nodes that had accessibility focus after each selection.
  std::vector<ui::AXNodeID> focused_options;
  auto get_popup_ax_manager = [this]() -> ui::BrowserAccessibilityManager* {
    OmniboxPopupWebUIBaseContent* const content =
        GetPopupWebUIContentForBrowser(browser());
    ui::BrowserAccessibility* const root =
        content
            ? ui::BrowserAccessibility::FromAXPlatformNodeDelegate(
                  content::GetRootAccessibilityNode(content->GetWebContents()))
            : nullptr;
    return root ? root->manager() : nullptr;
  };
  // Returns the popup's node with accessibility focus, if any.
  auto get_focus = [&get_popup_ax_manager]() -> ui::BrowserAccessibility* {
    ui::BrowserAccessibilityManager* const manager = get_popup_ax_manager();
    return manager ? manager->GetFocus() : nullptr;
  };
  // Describes the node with accessibility focus and its parent: their roles,
  // its name, whether the node with DOM focus, e.g. the combobox, controls the
  // parent, and how many children the parent has.
  auto describe_focus = [&get_popup_ax_manager]() {
    ui::BrowserAccessibilityManager* const manager = get_popup_ax_manager();
    if (!manager) {
      return std::string();
    }
    ui::BrowserAccessibility* const focus = manager->GetFocus();
    ui::BrowserAccessibility* const parent =
        focus ? focus->PlatformGetParent() : nullptr;
    ui::BrowserAccessibility* const dom_focus =
        manager->GetFromID(manager->GetTreeData().focus_id);
    if (!parent || !dom_focus) {
      return std::string();
    }
    const bool controlled =
        std::ranges::contains(dom_focus->GetIntListAttribute(
                                  ax::mojom::IntListAttribute::kControlsIds),
                              parent->GetId());
    return base::StrCat(
        {ui::ToString(focus->GetRole()), "|",
         focus->GetStringAttribute(ax::mojom::StringAttribute::kName), "|",
         ui::ToString(parent->GetRole()),
         controlled ? "|controlled|" : "|uncontrolled|",
         base::NumberToString(parent->PlatformChildCount())});
  };
  // Records the events that the popup's accessibility tree fires.
  auto on_generated_event =
      [&notified_labels, &focus_name_changes, &observations](
          ui::BrowserAccessibilityManager* manager,
          ui::AXEventGenerator::Event event, ui::AXNodeID id) {
        ui::BrowserAccessibility* const node = manager->GetFromID(id);
        if (!node) {
          return;
        }
        ui::BrowserAccessibility* const focus = manager->GetFocus();
        if (event == ui::AXEventGenerator::Event::ARIA_NOTIFICATIONS_POSTED) {
          for (const std::string& label : node->GetStringListAttribute(
                   ax::mojom::StringListAttribute::
                       kAriaNotificationAnnouncements)) {
            notified_labels.push_back(label);
          }
        } else if (event == ui::AXEventGenerator::Event::NAME_CHANGED &&
                   node == focus) {
          ++focus_name_changes;
        }
        if (!focus || focus->GetRole() != ax::mojom::Role::kListBoxOption) {
          return;
        }
        ui::BrowserAccessibility* const listbox = focus->PlatformGetParent();
        if (!listbox) {
          return;
        }
        std::vector<ui::BrowserAccessibility*> selected;
        for (size_t i = 0; i < listbox->PlatformChildCount(); ++i) {
          ui::BrowserAccessibility* const option = listbox->PlatformGetChild(i);
          if (option->GetBoolAttribute(ax::mojom::BoolAttribute::kSelected)) {
            selected.push_back(option);
          }
        }
        observations.push_back({event, id, focus->GetId(), listbox->GetId(),
                                listbox->PlatformChildCount(),
                                selected.size() == 1 && selected[0] == focus});
      };
  // The callback refers to the locals above, so it is unregistered when the
  // test ends, even if a step fails, from the manager it was registered with,
  // if that still exists.
  ui::AXTreeID observed_tree_id;
  base::ScopedClosureRunner stop_observing(
      base::BindLambdaForTesting([&observed_tree_id]() {
        if (observed_tree_id == ui::AXTreeIDUnknown()) {
          return;  // Not registered, e.g. a step before that failed.
        }
        if (ui::BrowserAccessibilityManager* const manager =
                ui::BrowserAccessibilityManager::FromID(observed_tree_id)) {
          manager->SetGeneratedEventCallbackForTesting({});
        }
      }));
  // Presses `key`, which selects `value`, and waits for accessibility focus to
  // be on an option labeled with it, an option of the listbox the combobox
  // controls, which VoiceOver accepts as keyboard focus without leaving the
  // input, and for the option it replaced to be removed.
  auto select = [&](ui::KeyboardCode key, const char* value) {
    return Steps(InAnyContext(SendKeyPress(kPopupWebView, key, ui::EF_NONE)),
                 InAnyContext(WaitForWebUIInputValue(value)),
                 PollUntil(
                     [&describe_focus, value]() {
                       const std::string focus = describe_focus();
                       return base::StartsWith(
                                  focus,
                                  base::StrCat({"listBoxOption|", value})) &&
                              base::EndsWith(focus, "|listBox|controlled|1");
                     },
                     "WaitForFocusOnLabeledOption"),
                 Do([&]() {
                   ui::BrowserAccessibility* const focus = get_focus();
                   ASSERT_TRUE(focus);
                   focused_options.push_back(focus->GetId());
                 }));
  };

  RunTestSequence(
      OpenNtpAndWaitForPopupReady(kTab1), TypeWebUITextWithKeyPresses("ffffff"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      PollUntil([&]() { return !!get_popup_ax_manager(); },
                "WaitForPopupAccessibilityTree"),
      Do([&]() {
        ui::BrowserAccessibilityManager* const manager = get_popup_ax_manager();
        ASSERT_TRUE(manager);
        observed_tree_id = manager->GetTreeID();
        manager->SetGeneratedEventCallbackForTesting(
            base::BindLambdaForTesting(on_generated_event));
      }),
      select(ui::VKEY_DOWN, "suggestion-1"),
      select(ui::VKEY_DOWN, "suggestion-2"),
      select(ui::VKEY_UP, "suggestion-1"),
      // Each selection moved focus onto a different node, and nothing else
      // narrated it.
      CheckResult(
          [&]() {
            return std::set<ui::AXNodeID>(focused_options.begin(),
                                          focused_options.end())
                .size();
          },
          3u, "CheckEachSelectionFocusesNewOption"),
      CheckResult([&]() { return focus_name_changes; }, 0,
                  "CheckNoFocusNameChanges"),
      CheckResult([&]() { return notified_labels.size(); }, 0u,
                  "CheckNoNotifications"),
      // Whenever screen readers could look, the focused option was the only
      // selected one, even while the option it replaced was still there.
      CheckResult(
          [&]() {
            return std::ranges::count_if(observations, [](const auto& o) {
              return !o.only_focus_selected;
            });
          },
          0, "CheckOnlyFocusedOptionSelected"),
      CheckResult(
          [&]() {
            return std::ranges::any_of(
                observations, [](const auto& o) { return o.options > 1; });
          },
          true, "CheckReplacedOptionsSeen"),
      // Removing a replaced option, in an update after the focus change, fires
      // nothing on the listbox or the focused option that screen readers
      // narrate.
      CheckResult(
          [&]() {
            using Event = ui::AXEventGenerator::Event;
            std::set<ui::AXNodeID> replacing;
            std::vector<std::string> narrated_removal_events;
            for (const Observation& o : observations) {
              if (o.options > 1) {
                replacing.insert(o.focus);
              } else if (replacing.contains(o.focus) &&
                         (o.target == o.listbox || o.target == o.focus) &&
                         (o.event == Event::NAME_CHANGED ||
                          o.event == Event::SELECTED_CHANGED ||
                          o.event == Event::SELECTED_CHILDREN_CHANGED ||
                          o.event == Event::ACTIVE_DESCENDANT_CHANGED ||
                          o.event == Event::FOCUS_CHANGED ||
                          o.event == Event::LIVE_REGION_CHANGED)) {
                narrated_removal_events.push_back(ui::ToString(o.event));
              }
            }
            return narrated_removal_events;
          },
          std::vector<std::string>(), "CheckRemovalNotNarrated"));
}

// Verifies that clicking outside on the webpage body while an active user draft
// exists keeps the popup open while shifting focus to the webpage.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest, ActiveUnfocusedDraft) {
  RunTestSequence(
      // Open Tab 1 and focus Omnibox to open WebUI popup.
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("ffffff"),
      // Click on the webpage body of Tab 1 to blur the Omnibox.
      ClickWebPageBody(kTab1),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      // Verify popup remains open, but focus shifts to the webpage.
      WaitForPopupShown(), WaitForVisibleOmniboxUnfocused(),
      // Switch to Tab 2.
      AddInstrumentedTab(kTab2, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab2),
      // Switch back to Tab 1.
      SwitchTab(kTabStripElementId, 1), WaitForPopupShown(),
      // Verify the WebUI input text is "ffffff".
      WaitForWebUIInputValue("ffffff"),
      // Verify the WebUI input remains unfocused.
      WaitForVisibleOmniboxUnfocused());
}

// Verifies that typing text, highlighting a suggestion match, and clicking
// outside to blur accepts the highlighted match as the unfocused draft.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       TypedQueryHighlightedMatchKeptAsDraftOnBlur) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("ffffff"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_DOWN, ui::EF_NONE)),
      WaitForWebUIInputValue("suggestion-1"), ClickWebPageBody(kTab1),
      WaitForVisibleOmniboxUnfocused(),
      CheckPopupState(OmniboxPopupState::kFull), CheckUserInputInProgress(true),
      CheckResult(
          [this]() {
            return GetOmniboxControllerForTest()->edit_model()->user_text();
          },
          u"suggestion-1"),
      WaitForOmniboxText(u"suggestion-1"),
      WaitForWebUIInputValue("suggestion-1"));
}

// Verifies that after typing a draft and clicking outside (leaving the popup
// visible but unfocused), clicking back into the WebUI input and typing again
// reopens the results dropdown, and pressing Enter navigates to a search for
// the most recently typed text. All within a single tab.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       RetypeAfterUnfocusedDraftNavigatesToLatestQuery) {
  RunTestSequence(
      // Open Tab 1 and focus Omnibox to open WebUI popup.
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      // Type a draft and verify the results dropdown shows.
      InputWebUIText("ffffff"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"),
      // Click on the webpage body to blur the Omnibox.
      ClickWebPageBody(kTab1),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      // Verify popup remains visible but unfocused.
      WaitForPopupShown(), WaitForVisibleOmniboxUnfocused(),
      // Click back into the visible-but-unfocused WebUI input to refocus it.
      ClickPopupElement(kPopupWebView, kWebUIInput), WaitForOmniboxFocus(true),
      // Type a new query and verify the results dropdown shows again.
      InputWebUIText("hello"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"),
      // Press Enter and verify navigation is a search for the latest query.
      SendKeyPress(kBrowserViewElementId, ui::VKEY_RETURN, ui::EF_NONE),
      WaitForGoogleSearch(kTab1, {{"q", "hello"}}));
}

IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest, DraftingFlowOnNtp) {
  // TODO(crbug.com/592611474): Unskip once the WebUI input shows its focus ring
  // in the location bar.
  if (SkipIfHostUnboundedInLocationBar(
          "The WebUI input has no focus ring in the location bar.")) {
    return;
  }
  RunTestSequence(
      // 1. Start on the initial NTP with the omnibox focused.
      FocusOmniboxOnInitialNtp(kTab1), WaitForPopupActive(),
      CheckPageClassification(&omnibox::IsNTPPage),
      InAnyContext(WaitForWebUIInputValue("")),

      // 2. Type "hello world" with real key presses; suggestions open.
      TypeWebUITextWithKeyPresses("hello"),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_SPACE, ui::EF_NONE)),
      TypeWebUITextWithKeyPresses("world"),
      InAnyContext(WaitForWebUIInputValue("hello world")),
      WaitForOmniboxText(u"hello world"), CheckUserInputInProgress(true),
      WaitForVerbatimMatch(kPopupWebView, kDefaultMatchSuggestion,
                           "hello world"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"),

      // 3. Click outside: dropdown closes, draft stays with no focus ring.
      ClickWebPageBody(kTab1),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      WaitForPopupShown(), CheckPopupState(OmniboxPopupState::kFull),
      WaitForVisibleOmniboxUnfocused(),
      InAnyContext(WaitForWebUIInputValue("hello world")),
      WaitForOmniboxText(u"hello world"), CheckUserInputInProgress(true),
      InAnyContext(CheckWebUIInputSelection(0, 0)), WaitForNoWebUIFocusRing(),
      CheckNoLocationBarFocusRing(),

      // 4. Click back in: full text is selected and dropdown stays closed.
      WaitForPopupToStopForwardingMouseEvents(), ClickUnfocusedWebUIInput(),
      WaitForOmniboxFocus(true), WaitForPopupActive(),
      InAnyContext(WaitForWebUIInputValue("hello world")),
      InAnyContext(CheckWebUIInputSelection(0, 11)),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      WaitForInputWrapperFocusRing(true),

      // 5. Click before "world" (offset 6): caret is placed there.
      ClickWebUIInputAtCharOffset(6), WaitForOmniboxFocus(true),
      InAnyContext(WaitForWebUIInputValue("hello world")),
      InAnyContext(CheckWebUIInputSelection(6, 6)),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),

      // 6. Type at the caret: text inserts in place and suggestions reopen.
      TypeWebUITextWithKeyPresses("big"),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_SPACE, ui::EF_NONE)),
      InAnyContext(WaitForWebUIInputValue("hello big world")),
      InAnyContext(CheckWebUIInputSelection(10, 10)),
      WaitForOmniboxText(u"hello big world"),
      WaitForVerbatimMatch(kPopupWebView, kDefaultMatchSuggestion,
                           "hello big world"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"));
}

// Verifies that entering keyword mode by clicking the keyword chip on the NTP
// and then clicking outside on the webpage body keeps keyword mode in both the
// WebUI and the edit model, and keeps the popup open. Keyword mode is an
// uncommitted draft even though the user text is empty.
//
// Clicking the page both reactivates the browser window, which restores Views
// focus to the location bar (`OmniboxViewViews::SetFocus()`), and blurs the
// omnibox (`OmniboxPopupFullPresenter::DeactivatePopupAndKillFocus()`). Neither
// may exit keyword mode.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       KeywordModeViaChipClickSurvivesBlur) {
  // TODO(crbug.com/592611538): Unskip once keyword mode entered via the chip
  // survives a blur of the unbounded popup in the location bar.
  if (SkipIfHostUnboundedInLocationBar(
          "Keyword mode entered via the chip is lost on blur "
          "in the location bar.")) {
    return;
  }
  AddKeywordSearchEngine(u"kw");
  RunTestSequence(
      // Open an NTP, whose permanent text is empty, and wait for the popup.
      OpenNtpAndWaitForPopupReady(kTab1), WaitForPopupActive(),
      // Type the keyword and wait for its chip on the default match.
      InputWebUIText("kw"),
      WaitForPopupElementInViewport(kPopupWebView, kDefaultMatchKeywordChip),
      // Click the chip to enter keyword mode.
      ClickPopupElement(kPopupWebView, kDefaultMatchKeywordChip),
      WaitForWebUIKeywordMode(true), WaitForEditModelKeywordSelected(true),
      // Click on the webpage body of Tab 1 to blur the Omnibox.
      ClickWebPageBody(kTab1), WaitForVisibleOmniboxUnfocused(),
      // Verify keyword mode is kept and the popup remains open.
      WaitForEditModelKeywordSelected(true), WaitForWebUIKeywordMode(true),
      WaitForPopupState(OmniboxPopupState::kFull), WaitForPopupShown());
}

// Verifies that entering keyword mode via Tab also enters keyword mode in the
// edit model, and that clicking outside on the webpage body then keeps keyword
// mode in both the WebUI and the edit model, and keeps the popup open.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       KeywordModeViaTabSurvivesBlur) {
  AddKeywordSearchEngine(u"kw");
  RunTestSequence(
      // Open an NTP, whose permanent text is empty, and wait for the popup.
      OpenNtpAndWaitForPopupReady(kTab1), WaitForPopupActive(),
      // Type the keyword and wait for its chip on the default match.
      InputWebUIText("kw"),
      InAnyContext(
          WaitForElementToRender(kPopupWebView, kDefaultMatchKeywordChip)),
      // Press Tab to select the chip and enter keyword mode.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_TAB, ui::EF_NONE)),
      WaitForWebUIKeywordMode(true),
      // The WebUI tells the edit model to enter keyword mode too.
      WaitForEditModelKeywordSelected(true),
      // Click on the webpage body of Tab 1 to blur the Omnibox.
      ClickWebPageBody(kTab1), WaitForVisibleOmniboxUnfocused(),
      // Verify keyword mode is kept and the popup remains open.
      WaitForEditModelKeywordSelected(true), WaitForWebUIKeywordMode(true),
      WaitForPopupState(OmniboxPopupState::kFull), WaitForPopupShown());
}

// Verifies that entering keyword mode for a custom-icon keyword (`@gemini`,
// whose icon is the spark) keeps its custom icon, chip label, and placeholder
// after switching tabs away and back (`OnTabChanged`), and after a window-modal
// dialog closes and reopens the popup over the keyword draft
// (`SyncNativeStateToWebUIImpl`). See b/595349619.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       KeywordModeIconSurvivesTabSwitchAndPopupReopen) {
  const DeepQuery kInputKeywordChip = {"omnibox-full-app",
                                       "omnibox-popup-searchbox",
                                       "cr-searchbox-input", "#keyword"};
  const std::string expected_spark_icon =
      features::IsWebUIRoundedIconsEnabled()
          ? "chrome://resources/cr_components/searchbox/icons/spark.svg"
          : "chrome://resources/cr_components/searchbox/icons/spark_old.svg";
  static constexpr char kReadVisibleMaskIconJs[] = R"((el) => {
    const icon = el.shadowRoot.querySelector('#icon');
    const favicon = el.shadowRoot.querySelector('#faviconImageContainer');
    const iconImg = el.shadowRoot.querySelector('#iconImg');
    if (!icon || icon.hidden || (favicon && !favicon.hidden) ||
        (iconImg && !iconImg.hidden)) {
      return '';
    }
    return window.getComputedStyle(icon).webkitMaskImage || '';
  })";
  auto verify_gemini_keyword_presentation = [&]() {
    return Steps(WaitForWebUIKeywordMode(true),
                 WaitForEditModelKeywordSelected(true),
                 WaitForMatch(kPopupWebView, kInputKeywordChip, "Ask Gemini"),
                 InAnyContext(CheckJsResultAt(kPopupWebView, kWebUIInput,
                                              "(el) => el.placeholder",
                                              "Enter a question")),
                 WaitForJsConditionAt(kPopupWebView, kWebUIInputIcon,
                                      "(el) => !!el && el.inKeywordMode && "
                                      "!!el.maskImage"),
                 InAnyContext(CheckJsResultAt(
                     kPopupWebView, kWebUIInputIcon, kReadVisibleMaskIconJs,
                     testing::HasSubstr(expected_spark_icon))));
  };

  RunTestSequence(
      OpenNtpAndWaitForPopupReady(kTab1), WaitForPopupActive(), Do([this]() {
        search_test_utils::WaitForTemplateURLServiceToLoad(
            TemplateURLServiceFactory::GetForProfile(browser()->GetProfile()));
      }),
      WaitForJsConditionAt(
          kPopupWebView, kPopupSearchbox,
          "(el) => !!el?.keywordModeManager?.availableKeywordModels"
          "?.some(m => m.keyword.toLowerCase() === '@gemini')"),
      // Enter `@gemini` keyword mode by typing the keyword and pressing Space.
      InputWebUIText("@gemini"),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_SPACE, ui::EF_NONE)),
      verify_gemini_keyword_presentation(),
      // Switch away to a second tab and return to Tab 1 (`OnTabChanged`).
      AddInstrumentedTab(kTab2, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab2), UninstrumentWebContents(kPopupWebView),
      SwitchTabAndRestorePopup(kTabStripElementId, 1),
      verify_gemini_keyword_presentation(),
      // TODO(crbug.com/592610688): Run the rest for the location bar host too,
      // once a window-modal dialog dismisses the unbounded popup there.
      If([]() { return !IsHostUnboundedInLocationBar(); },
         Then(
             // Type query text so closing the popup via a window-modal dialog
             // clears the WebUI input, and reopening it
             // (`SyncNativeStateToWebUIImpl`) must push a fresh
             // `SetInputState` restoring both the text and keyword icon.
             InputWebUIText("hello"), WaitForOmniboxText(u"hello"),
             ShowWindowModalDialog(), WaitForPopupDismissed(),
             CheckPopupState(OmniboxPopupState::kNone),
             CloseWindowModalDialog(), WaitForPopupShown(),
             WaitForOmniboxFocus(true), WaitForWebUIInputValue("hello"),
             verify_gemini_keyword_presentation())));
}

// Verifies that entering keyword mode on an NTP opened while the popup already
// holds activation and then blurring to the webpage keeps the omnibox unfocused
// with keyword mode intact.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       KeywordModeBlurAfterNewNtpTabSwitch) {
  if (SkipIfHostUnboundedInLocationBar(
          "Tests separate popup widget activation in "
          "OmniboxPopupFullPresenter, which the unbounded location bar host "
          "doesn't have.")) {
    return;
  }
  AddKeywordSearchEngine(u"kw");
  RunTestSequence(
      // Focus the omnibox on the initial NTP and wait for the popup widget to
      // hold activation (leaving the browser widget inactive).
      FocusOmniboxOnInitialNtp(kTab1), WaitForPopupActive(),
      UninstrumentWebContents(kPopupWebView),
      // Open a second NTP while the popup holds activation and enter keyword
      // mode.
      OpenNtpAndWaitForPopupReady(kTab2), WaitForPopupActive(),
      InputWebUIText("kw"),
      InAnyContext(
          WaitForElementToRender(kPopupWebView, kDefaultMatchKeywordChip)),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_TAB, ui::EF_NONE)),
      WaitForWebUIKeywordMode(true), WaitForEditModelKeywordSelected(true),
      // Blur to the web contents before the browser widget activates, matching
      // macOS where `EventMonitorMac` runs `DeactivatePopupAndKillFocus()` on
      // mouse-down before `[NSWindow sendEvent:]` makes the browser window key
      // and fires `BrowserView::OnWidgetActivationChanged(true)`.
      Do([this]() {
        auto* popup_view = static_cast<OmniboxPopupViewFullWebUI*>(
            BrowserWindow::FromBrowser(browser())
                ->GetLocationBar()
                ->GetOmniboxPopupView());
        ASSERT_TRUE(popup_view);
        auto* presenter =
            static_cast<OmniboxPopupFullPresenter*>(popup_view->popup_host());
        ASSERT_TRUE(presenter);
        presenter->DeactivatePopupAndKillFocus(
            OmniboxPopupFullPresenter::FocusAfterBlur::kWebContents);
        BrowserView::GetBrowserViewForBrowser(browser())
            ->GetWidget()
            ->Activate();
      }),
      WaitForBrowserWidgetActive(), WaitForVisibleOmniboxUnfocused(),
      // Let any async refocus tasks (e.g. `WebUILocationBar`'s posted focus
      // request) settle and verify the omnibox stays unfocused with keyword
      // mode kept.
      WaitForPopupTransitionLockout(), CheckVisibleOmniboxUnfocused(),
      WaitForEditModelKeywordSelected(true), WaitForWebUIKeywordMode(true),
      WaitForPopupState(OmniboxPopupState::kFull), WaitForPopupShown());
}

#if BUILDFLAG(IS_MAC)
// Verifies that `IDC_FOCUS_LOCATION` (e.g. File > Open Location on Mac) while
// the omnibox is focused in keyword mode exits keyword mode, restoring the
// keyword into the text, like pressing Ctrl+L / Cmd+L in the WebUI input.
// Mac only: File > Open Location only exists on Mac.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FocusLocationCommandExitsKeywordMode) {
  AddKeywordSearchEngine(u"kw");
  RunTestSequence(
      // Open an NTP and wait for the popup.
      WaitForPopupTransitionLockout(),
      AddInstrumentedTab(kTab1, GURL(chrome::kChromeUINewTabURL)),
      WaitForWebContentsReady(kTab1), WaitForPopupReady(),
      // Enter keyword mode via Tab and type a query.
      InputWebUIText("kw"),
      InAnyContext(
          WaitForElementToRender(kPopupWebView, kDefaultMatchKeywordChip)),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_TAB, ui::EF_NONE)),
      WaitForWebUIKeywordMode(true), WaitForEditModelKeywordSelected(true),
      InputWebUIText("flowers"),
      // Run the focus location command, as File > Open Location does.
      WaitForPopupTransitionLockout(),
      Do([this]() { chrome::ExecuteCommand(browser(), IDC_FOCUS_LOCATION); }),
      // Keyword mode is exited, with the keyword restored into the text.
      WaitForWebUIKeywordMode(false), WaitForWebUIInputValue("kw flowers"),
      WaitForEditModelKeywordSelected(false), WaitForOmniboxFocus(true));
}
#endif  // BUILDFLAG(IS_MAC)

// Verifies that typing "?" on a clean omnibox enters "Search Google" keyword
// mode, strips the "?" from the input, and then typing "cats" + Enter commits a
// Google search for "cats".
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       KeywordModeViaQuestionMarkThenSearch) {
  RunTestSequence(OpenNtpAndWaitForPopupReady(kTab1), WaitForPopupActive(),
                  WaitForDefaultSearchKeywordReady(),
                  InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_OEM_2,
                                            ui::EF_SHIFT_DOWN)),
                  VerifyDefaultSearchKeywordModeAndCommitSearch("cats"));
}

#if !BUILDFLAG(IS_MAC)
// Verifies that pressing Ctrl+K while the webpage has focus opens the popup in
// "Search Google" keyword mode (clearing the permanent URL), and then typing
// "cats" + Enter commits a Google search for "cats".
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       KeywordModeViaCtrlKFromPageThenSearch) {
  RunFocusSearchShortcutFromPageThenSearch(ui::VKEY_K, ui::EF_CONTROL_DOWN);
}

// Verifies that pressing Ctrl+K while the popup is focused on an unedited URL
// enters "Search Google" keyword mode (clearing the permanent URL), and then
// typing "cats" + Enter commits a Google search for "cats".
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       KeywordModeViaCtrlKWhileFocusedThenSearch) {
  RunFocusSearchShortcutWhileFocusedThenSearch(ui::VKEY_K, ui::EF_CONTROL_DOWN);
}

// Verifies that pressing Ctrl+E while the webpage has focus opens the popup in
// "Search Google" keyword mode (clearing the permanent URL), and then typing
// "cats" + Enter commits a Google search for "cats".
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       KeywordModeViaCtrlEFromPageThenSearch) {
  RunFocusSearchShortcutFromPageThenSearch(ui::VKEY_E, ui::EF_CONTROL_DOWN);
}

// Verifies that pressing Ctrl+E while the popup is focused on an unedited URL
// enters "Search Google" keyword mode (clearing the permanent URL), and then
// typing "cats" + Enter commits a Google search for "cats".
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       KeywordModeViaCtrlEWhileFocusedThenSearch) {
  RunFocusSearchShortcutWhileFocusedThenSearch(ui::VKEY_E, ui::EF_CONTROL_DOWN);
}
#else   // !BUILDFLAG(IS_MAC)
// Verifies that pressing Cmd+Option+F while the webpage has focus opens the
// popup in "Search Google" keyword mode (clearing the permanent URL), and then
// typing "cats" + Enter commits a Google search for "cats".
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       KeywordModeViaCmdOptionFFromPageThenSearch) {
  RunFocusSearchShortcutFromPageThenSearch(
      ui::VKEY_F, ui::EF_COMMAND_DOWN | ui::EF_ALT_DOWN);
}

// Verifies that pressing Cmd+Option+F while the popup is focused on an unedited
// URL enters "Search Google" keyword mode (clearing the permanent URL), and
// then typing "cats" + Enter commits a Google search for "cats".
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       KeywordModeViaCmdOptionFWhileFocusedThenSearch) {
  RunFocusSearchShortcutWhileFocusedThenSearch(
      ui::VKEY_F, ui::EF_COMMAND_DOWN | ui::EF_ALT_DOWN);
}
#endif  // !BUILDFLAG(IS_MAC)

// Verifies focusing the omnibox without typing a draft, selecting a portion of
// the URL text, switching away to another tab, and switching back restores
// focus to the omnibox and preserves the selection range without opening
// the suggestions dropdown.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest, FocusOnlyNtp) {
  RunTestSequence(
      // Open Tab 1 and focus Omnibox (popup opens, but no draft exists yet).
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForWebUIInputValue("chrome://version"),
      // Verify the suggestions dropdown is not visible when focused without
      // user input.
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      // Select a portion of the text in the WebUI searchbox (e.g. "chrome").
      InAnyContext(ExecuteJsAt(kPopupWebView, kWebUIInput,
                               R"(el => {
                                    el.setSelectionRange(0, 6);
                                    el.dispatchEvent(new Event('select'));
                                    document.dispatchEvent(
                                        new Event('selectionchange'));
                                  })")),
      CheckWebUIInputSelection(0, 6),
      // Switch to Tab 2.
      AddInstrumentedTab(kTab2, GURL("about:blank")),
      WaitForWebContentsReady(kTab2), UninstrumentWebContents(kPopupWebView),
      // Switch back to Tab 1.
      SwitchTabAndRestorePopup(kTabStripElementId, 1),
      // Verify the native Omnibox displays the page's permanent URL (since
      // no draft).
      WaitForOmniboxText(u"chrome://version"),
      // Verify the partial selection range [0, 6] is preserved across tab
      // switch.
      CheckWebUIInputSelection(0, 6),
      // Verify suggestions dropdown remains closed after tab restoration.
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"));
}

// Verifies switching to a tab where the webpage body is focused and has no
// omnibox draft to verify the popup remains closed.
// TODO(crbug.com/504668292): Failing on Windows, Linux, and Mac.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)
#define MAYBE_BlurredPage DISABLED_BlurredPage
#else
#define MAYBE_BlurredPage BlurredPage
#endif
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest, MAYBE_BlurredPage) {
  RunTestSequence(
      // Setup Tab 1 with open WebUI popup.
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      // Navigate to a normal webpage on Tab 2 (Omnibox is blurred, webpage
      // has focus).
      AddInstrumentedTab(kTab2, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab2), ClickWebPageBody(kTab2),
      WaitForOmniboxFocus(false), UninstrumentWebContents(kPopupWebView),
      // Switch to Tab 1 (focused).
      SwitchTabAndRestorePopup(kTabStripElementId, 1),
      // Switch back to Tab 2.
      UninstrumentWebContents(kPopupWebView), SwitchTab(kTabStripElementId, 2),
      FocusWebContents(kTab2),
      // Verify the native Omnibox displays the page's permanent URL.
      WaitForOmniboxText(u"chrome://version"),
      // Verify keyboard focus remains on the webpage body (Omnibox is
      // unfocused).
      WaitForOmniboxFocus(false),
      // Verify the WebUI popup is closed.
      WaitForPopupHidden());
}

// Verifies that clicking outside the popup on Tab 1, switching away to Tab 2,
// and switching back to Tab 1 keeps the Omnibox unfocused on Tab 1.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ClickOutsideThenSwitchTabsDoesNotRefocus) {
  RunTestSequence(
      // Open Tab 1 and focus Omnibox.
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForWebUIInputValue("chrome://version"),
      // Click outside on webpage body of Tab 1.
      ClickWebPageBody(kTab1), WaitForPopupHidden(), WaitForOmniboxFocus(false),
      // Switch to Tab 2.
      AddInstrumentedTab(kTab2, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab2),
      // Switch back to Tab 1.
      SwitchTab(kTabStripElementId, 1),
      // Verify Omnibox remains unfocused and popup remains hidden on Tab 1.
      CheckOmniboxFocus(false), WaitForPopupHidden());
}

// Verifies clearing omnibox then manual blurring.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest, ClearAndManualBlur) {
  RunTestSequence(
      // Open Tab 1 and focus Omnibox to open WebUI popup.
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      // Type "ffffff" into the WebUI.
      InputWebUIText("ffffff"),
      // Clear the input text.
      ClearWebUIText(),
      // Verify the native Omnibox text is also empty.
      WaitForOmniboxText(u""),
      // Click the webpage body (triggering blur).
      ClickWebPageBody(kTab1),
      // Verify WebUI Omnibox popup is closed, uncommitted cleared draft remains
      // empty, and Omnibox is unfocused.
      WaitForPopupHidden(), UninstrumentWebContents(kPopupWebView),
      FocusWebContents(kTab1), WaitForOmniboxText(u""),
      WaitForOmniboxFocus(false),
      // Focus the Omnibox.
      Do([this]() {
        if (auto* popup_view = BrowserWindow::FromBrowser(browser())
                                   ->GetLocationBar()
                                   ->GetOmniboxPopupView()) {
          popup_view->OnFocus(/*query_zps=*/true, /*select_all=*/false,
                              /*show_full_url=*/false);
        }
      }),
      // Verify popup is open, and WebUI input is empty.
      WaitForPopupShown(),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      WaitForJsConditionAt(kPopupWebView, kWebUIInput,
                           "(el) => el && el.value === ''"),
      WaitForOmniboxFocus(true),
      // Unfocus the Omnibox.
      ClickWebPageBody(kTab1), WaitForPopupHidden(),
      UninstrumentWebContents(kPopupWebView), FocusWebContents(kTab1),
      WaitForOmniboxFocus(false),
      // Switch to Tab 2.
      AddInstrumentedTab(kTab2, GURL("about:blank")),
      WaitForWebContentsReady(kTab2),
      // Switch back to Tab 1.
      SwitchTab(kTabStripElementId, 1), FocusWebContents(kTab1),
      // Verify the WebUI popup remains closed.
      WaitForPopupHidden(), WaitForOmniboxText(u"chrome://version"),
      WaitForOmniboxFocus(false));
}

// Verifies that after typing a draft and clearing the input in one tab,
// switching away to another tab and switching back reverts the empty draft
// to restore the page's permanent URL (`chrome://version`).
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest, ClearAndSwitchTab) {
  RunTestSequence(
      // Open Tab 1 and focus Omnibox to open WebUI popup.
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      // Type "ffffff" into the WebUI.
      InputWebUIText("ffffff"),
      // Clear the input text (triggers OnInputCleared).
      ClearWebUIText(),
      // Verify the native Omnibox text is empty.
      WaitForOmniboxText(u""),
      // Switch to Tab 2.
      AddInstrumentedTab(kTab2, GURL("about:blank")),
      WaitForWebContentsReady(kTab2), UninstrumentWebContents(kPopupWebView),
      // Switch back to Tab 1.
      SwitchTabAndRestorePopup(kTabStripElementId, 1),
      // Verify that SaveStateToTab reverted the cleared draft, restoring the
      // permanent URL of Tab 1 instead of an empty string.
      WaitForOmniboxText(u"chrome://version"));
}

// Verifies that deleting all of the permanent URL of a search results page at
// once (e.g. selecting it and pressing Backspace) keeps the suggestions
// dropdown open with the same zero-prefix suggestions, without querying them
// again, as in the Views omnibox.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ClearPermanentTextKeepsZeroSuggestDropdownOpen) {
  RunTestSequence(
      // Open a search results page, and focus the omnibox to show zero-prefix
      // suggestions. Wait for the popup handler first, so that the zero-prefix
      // query requested on focus isn't dropped.
      WaitForBrowserActive(),
      AddInstrumentedTab(kTab1, GURL("https://www.google.com/search?q=cats")),
      WaitForWebContentsReady(kTab1), WaitForPopupHandlerReady(),
      FocusOmniboxAndWaitForPopupReady(),
      CheckResult(
          [this]() {
            return GetOmniboxControllerForTest()
                ->client()
                ->GetPageClassification(
                    /*is_prefetch=*/false);
          },
          metrics::OmniboxEventProto::
              SEARCH_RESULT_PAGE_NO_SEARCH_TERM_REPLACEMENT,
          "CheckSearchResultsPage"),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"),
      CheckUserInputInProgress(false),
      InAnyContext(ExecuteJsAt(kPopupWebView, kPopupSearchbox,
                               "(el) => { el.dataset.zpsQueryId = "
                               "el.activeQueryId; }")),
      // Select and delete all of the permanent text.
      SelectAllWebUIInput(), ClearWebUIText(), WaitForOmniboxText(u""),
      // The dropdown stays open with the zero-prefix suggestions, and no new
      // query is issued.
      InAnyContext(CheckJsResultAt(
          kPopupWebView, kPopupSearchbox,
          "(el) => el.dropdownIsVisible && el.result.matches.length > 0 && "
          "el.activeQueryId === Number(el.dataset.zpsQueryId)",
          true)),
      CheckUserInputInProgress(true), WaitForOmniboxFocus(true),
      // The input stays empty.
      InAnyContext(CheckJsResultAt(kPopupWebView, kWebUIInput,
                                   "(el) => el.value === ''", true)));
}

// Verifies that deleting all of the user's own text on the New Tab Page queries
// autocomplete for the empty input, like the Views omnibox. Unlike deleting the
// permanent text (see `ClearPermanentTextKeepsZeroSuggestDropdownOpen`), this
// doesn't query zero-prefix suggestions. The AI Mode popup isn't enabled, so
// the dropdown closes without the "+" button and the input shows its focus
// ring.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ClearUserTextOnNtpQueriesEmptyInput) {
  RunTestSequence(
      FocusOmniboxOnInitialNtp(kTab1), InputWebUIText("hello world"),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"),
      // Select and delete all of the typed text.
      SelectAllWebUIInput(), ClearWebUIText(), WaitForOmniboxText(u""),
      // The result for the empty input has no matches, so the dropdown closes.
      // The omnibox keeps focus and shows its focus ring.
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible && "
                           "el.activeQueryId !== -1 && "
                           "el.result?.input === '' && "
                           "el.result.matches.length === 0"),
      WaitForOmniboxFocus(true),
      // TODO(crbug.com/592611474): Check the focus ring with the location bar
      // host too, once the WebUI input shows it there.
      If([]() { return !IsHostUnboundedInLocationBar(); },
         Then(WaitForInputWrapperFocusRing(true))));
}

// Tests that the Full WebUI omnibox restores focus and selection the same way
// the Views omnibox does: whenever Views focus is restored to the location bar
// (tab switches, tab drags), the popup opens with the selection saved when the
// omnibox was blurred.
class FullWebUIOmniboxFocusRestoreInteractiveTest
    : public FullWebUIOmniboxInteractiveTestBase,
      public testing::WithParamInterface<FullWebUIOmniboxTestParams> {
 public:
  FullWebUIOmniboxFocusRestoreInteractiveTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {omnibox::internal::kWebUIOmniboxFullPopup,
         GetFullPopupFieldTrialParams(GetParam())}};
    std::vector<base::test::FeatureRef> disabled_features = {
        omnibox::internal::kWebUIOmniboxPopup,
        // See `FullWebUIOmniboxInteractiveTest`.
        omnibox::kOmniboxEverywhere,
        // The tab drag helpers below use the horizontal `TabStrip`, as
        // `TabDragControllerTest` does.
        tabs::kTabStripUnification};
    if (IsWebUIToolbarEnabled()) {
      enabled_features.push_back({features::kInitialWebUI, {}});
      enabled_features.push_back({features::kWebUIToolbar, {}});
    } else {
      disabled_features.push_back(features::kWebUIToolbar);
      disabled_features.push_back(features::kWebUILocationBar);
    }
    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
  }

  void SetUpOnMainThread() override {
    FullWebUIOmniboxInteractiveTestBase::SetUpOnMainThread();
    // See `FullWebUIOmniboxInteractiveTest::SetUpOnMainThread()`.
    ASSERT_EQ(IsHostUnboundedInLocationBar(),
              GetParam().host_unbounded_in_location_bar);
  }

  bool IsWebUIToolbarEnabled() const {
    return GetParam().webui_toolbar_enabled;
  }

 protected:
  // Returns the selection most recently reported by the WebUI.
  std::optional<gfx::Range> GetPopupHandlerSelection() {
    auto* popup_view = static_cast<OmniboxPopupViewFullWebUI*>(
        BrowserWindow::FromBrowser(browser())
            ->GetLocationBar()
            ->GetOmniboxPopupView());
    if (!popup_view || !popup_view->popup_handler_for_testing()) {
      return std::nullopt;
    }
    return popup_view->popup_handler_for_testing()->latest_selection();
  }

  // Opens chrome://version in a focused omnibox at tab index 1, with
  // about:blank at tab index 2, and selects `[start, end)` in the WebUI input.
  auto SetUpTabsWithOmniboxSelection(int start, int end) {
    return Steps(
        OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
        UninstrumentWebContents(kPopupWebView), WaitForPopupTransitionLockout(),
        AddInstrumentedTab(kTab2, GURL("about:blank")),
        WaitForWebContentsReady(kTab2),
        SwitchTabAndRestorePopup(kTabStripElementId, 1),
        WaitForOmniboxFocus(true),
        InAnyContext(ExecuteJsAt(
            kPopupWebView, kWebUIInput,
            base::StringPrintf("(el) => { el.setSelectionRange(%d, %d); "
                               "el.dispatchEvent(new Event('selectionchange', "
                               "{bubbles: true})); }",
                               start, end))),
        PollUntil(
            [this, start, end]() {
              return GetPopupHandlerSelection() == gfx::Range(start, end);
            },
            "WaitForSelection"));
  }

  // Waits for the popup to be focused with `[start, end)` selected.
  auto WaitForRestoredSelection(int start, int end) {
    return Steps(UninstrumentWebContents(kPopupWebView), WaitForPopupShown(),
                 InAnyContext(InstrumentNonTabWebView(kPopupWebView,
                                                      GetActivePopupWebView())),
                 WaitForOmniboxFocus(true),
                 InAnyContext(CheckWebUIInputSelection(start, end)));
  }

  // Returns false (after marking the test skipped) if tab dragging with a move
  // loop can't be exercised.
  bool CanTestTabDragging() {
    if (IsWebUIToolbarEnabled()) {
      // TODO(crbug.com/586611488): Support the WebUI location bar.
      return false;
    }
#if BUILDFLAG(IS_OZONE)
    if (!ui::OzonePlatform::GetInstance()
             ->GetPlatformProperties()
             .supports_global_screen_coordinates) {
      return false;
    }
#endif
    return BrowserView::GetBrowserViewForBrowser(browser())
        ->GetWidget()
        ->IsMoveLoopSupported();
  }

  // Presses on the tab at `tab_index` and drags it past the drag threshold.
  // Returns null (after adding a failure) if the drag didn't start.
  TabDragController* StartTabDrag(int tab_index, gfx::Point* start_point) {
    TabStrip* tab_strip = BrowserView::GetBrowserViewForBrowser(browser())
                              ->horizontal_tab_strip_for_testing();
    // `TabStrip::MaybeStartDrag()` doesn't start a drag while the tab strip
    // animates, e.g. a tab that was just added. Finish any animation first,
    // as `TabDragControllerTest` does.
    tab_strip->StopAnimating();
    Tab* tab = tab_strip->tab_at(tab_index);
    *start_point = tab->GetBoundsInScreen().CenterPoint();
    ui::MouseEvent press(ui::EventType::kMousePressed, gfx::Point(),
                         *start_point, base::TimeTicks::Now(),
                         ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
    tab_strip->MaybeStartDrag(tab, press, tab_strip->GetSelectionModel());
    TabDragController* controller =
        tab_strip->GetDragContext()->GetDragController();
    if (!controller) {
      ADD_FAILURE() << "The tab drag didn't start.";
      return nullptr;
    }
    EXPECT_EQ(TabDragController::Liveness::kAlive,
              controller->Drag(*start_point + gfx::Vector2d(20, 0)));
    return controller;
  }

  // Returns the browser other than `browser()`, if any.
  BrowserWindowInterface* GetOtherBrowser() {
    BrowserWindowInterface* other = nullptr;
    GlobalBrowserCollection::GetInstance()->ForEach(
        [&](BrowserWindowInterface* candidate) {
          if (candidate != browser()) {
            other = candidate;
            return false;
          }
          return true;
        });
    return other;
  }

  // Selects [2, 7) in a focused omnibox, drags the tab out into a new window
  // and back into its tab strip, and checks that the selection is restored. If
  // `wait_for_dragged_webui`, drags back only once the new window's WebUI has
  // loaded and synced the tab's state.
  void DragTabOutAndBackAndCheckSelection(bool wait_for_dragged_webui) {
    DragTabOutAndBackAndCheck(SetUpTabsWithOmniboxSelection(2, 7),
                              WaitForRestoredSelection(2, 7),
                              wait_for_dragged_webui);
  }

  // Runs `set_up` (which leaves tab index 1 active), drags the tab out into a
  // new window and back into its tab strip, and runs `check` once the dragged
  // window has closed. If `wait_for_dragged_webui`, drags back only once the
  // new window's WebUI has loaded and synced the tab's state. If
  // `expect_focus_restored`, the omnibox was focused before the drag and its
  // focus is restored before `check` runs (see below).
  void DragTabOutAndBackAndCheck(MultiStep set_up,
                                 MultiStep check,
                                 bool wait_for_dragged_webui,
                                 bool expect_focus_restored = true) {
    RunTestSequence(std::move(set_up));

    gfx::Point start_point;
    TabDragController* controller = StartTabDrag(1, &start_point);
    ASSERT_TRUE(controller);

    // Dragging out of the tab strip runs a nested move loop for the new
    // window. Drag back into the source tab strip once the new window is ready,
    // which exits the loop and reattaches the tab. If
    // `wait_for_dragged_webui`, it's ready once its WebUI has been sent the
    // tab's state.
    auto is_ready = [&]() {
      BrowserWindowInterface* dragged_browser = GetOtherBrowser();
      if (!dragged_browser || !wait_for_dragged_webui) {
        return !!dragged_browser;
      }
      auto* popup_view = static_cast<OmniboxPopupViewFullWebUI*>(
          BrowserWindow::FromBrowser(dragged_browser)
              ->GetLocationBar()
              ->GetOmniboxPopupView());
      return popup_view && popup_view->IsPopupHandlerReady() &&
             popup_view->has_sent_state_for_testing();
    };
    bool did_reattach = false;
    auto drag_back = [&]() {
      did_reattach = true;
      ASSERT_EQ(TabDragController::Liveness::kAlive,
                controller->Drag(start_point));
    };
    bool move_loop_done = false;
    base::RepeatingClosure reattach;
    reattach = base::BindLambdaForTesting([&]() {
      if (did_reattach || move_loop_done || !TabDragController::IsActive()) {
        return;
      }
      if (!is_ready()) {
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
                                                                    reattach);
        return;
      }
      drag_back();
    });
    controller->SetDragLoopDoneCallbackForTesting(
        base::BindLambdaForTesting([&]() {
          move_loop_done = true;
          if (did_reattach || !TabDragController::IsActive()) {
            return;
          }
          // Without a real mouse press, the move loop can end right away (e.g.
          // on Windows and ChromeOS), and the drag ends once this returns. Wait
          // for the new window here instead.
          ASSERT_TRUE(base::test::RunUntil(is_ready));
          drag_back();
        }));
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
                                                                reattach);
    ASSERT_EQ(TabDragController::Liveness::kAlive,
              controller->Drag(start_point + gfx::Vector2d(20, 200)));
    EndTabDrag();

    // The source window can briefly lose activation as the dragged window
    // closes. On macOS, reactivation restores the location bar, which reopens
    // the popup. On Aura, reactivation focuses the page instead (see
    // `OmniboxPopupFullPresenter::BlurForWindowDeactivation()`), or, if it
    // comes before the deactivation blurs the omnibox, leaves the omnibox
    // focused with the popup inactive. Restore the location bar's focus the
    // same way here.
    // TODO(crbug.com/567944511): Remove once Aura restores omnibox focus on
    // reactivation.
    // The unbounded location bar host has no popup widget, and `FocusManager`
    // restores focus to `LocationBarView` on reactivation (see
    // `OmniboxPopupLocationBarHost::StoreLocationBarForReactivation()`), so
    // it's left to restore focus on its own.
    RunTestSequence(
        PollUntil(
            [this]() {
              return !GetOtherBrowser() && IsBrowserOrPopupActive(browser());
            },
            "WaitForDraggedWindowClosed"),
        Do([this, expect_focus_restored]() {
          content::RunAllTasksUntilIdle();
          if (!expect_focus_restored || IsHostUnboundedInLocationBar()) {
            return;
          }
          auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
          views::Widget* popup_widget = GetPopupWidget(browser());
          if (!GetOmniboxControllerForTest()->edit_model()->has_focus()) {
            browser_view->GetFocusManager()->SetFocusedViewWithReason(
                browser_view->GetLocationBarView(),
                views::FocusManager::FocusChangeReason::kFocusRestore);
          } else if (!popup_widget || !popup_widget->IsActive()) {
            browser_view->GetLocationBarView()->FocusLocation(
                /*is_user_initiated=*/false, /*clear_focus_if_failed=*/false);
          }
        }),
        std::move(check));
  }

  // Ends the drag in progress in the source tab strip, if any.
  void EndTabDrag() {
    TabStrip* tab_strip = BrowserView::GetBrowserViewForBrowser(browser())
                              ->horizontal_tab_strip_for_testing();
    if (TabDragController* controller =
            tab_strip->GetDragContext()->GetDragController()) {
      controller->EndDrag(EndDragReason::kComplete);
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         FullWebUIOmniboxFocusRestoreInteractiveTest,
                         AllPopupHostTestParams(),
                         &FullWebUIOmniboxTestParamsName);

// Verifies that switching away from a tab with a focused omnibox and back
// restores focus and the exact selection.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxFocusRestoreInteractiveTest,
                       TabSwitchRestoresSelection) {
  RunTestSequence(
      SetUpTabsWithOmniboxSelection(2, 7), SelectTab(kTabStripElementId, 2),
      WaitForPopupTransitionLockout(), SelectTab(kTabStripElementId, 1),
      WaitForRestoredSelection(2, 7));
}

// Verifies that restoring focus to the location bar after the omnibox was
// blurred (e.g. on window reactivation) reopens the popup with the selection
// saved on blur, as `OmniboxViewViews::OnFocus()` does.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxFocusRestoreInteractiveTest,
                       FocusRestoreAfterBlurRestoresSelection) {
  if (IsWebUIToolbarEnabled()) {
    GTEST_SKIP()
        << "TODO(crbug.com/586611488): Support the WebUI location bar.";
  }
  RunTestSequence(
      SetUpTabsWithOmniboxSelection(2, 7),
      UninstrumentWebContents(kPopupWebView), ClickWebPageBody(kTab1),
      WaitForPopupDismissed(), WaitForEditModelFocus(false), Do([this]() {
        auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
        browser_view->GetFocusManager()->SetFocusedViewWithReason(
            browser_view->GetLocationBarView(),
            views::FocusManager::FocusChangeReason::kFocusRestore);
      }),
      WaitForPopupShown(),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      WaitForOmniboxFocus(true), InAnyContext(CheckWebUIInputSelection(2, 7)));
}

// Verifies that a selection made in the native omnibox after blurring (e.g. a
// drag-select handed off by `LocationBarView::OpenOmniboxPopup()`) replaces
// the selection saved on blur, as a click does in the Views omnibox.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxFocusRestoreInteractiveTest,
                       NativeSelectionAfterBlurReplacesSavedSelection) {
  if (IsWebUIToolbarEnabled()) {
    GTEST_SKIP()
        << "TODO(crbug.com/586611488): Support the WebUI location bar.";
  }
  RunTestSequence(
      SetUpTabsWithOmniboxSelection(5, 5),
      UninstrumentWebContents(kPopupWebView), ClickWebPageBody(kTab1),
      WaitForPopupDismissed(), WaitForEditModelFocus(false),
      WaitForPopupTransitionLockout(), Do([this]() {
        auto* location_bar_view =
            BrowserView::GetBrowserViewForBrowser(browser())
                ->GetLocationBarView();
        location_bar_view->omnibox_view()->SetSelectionBounds(gfx::Range(0, 6));
        location_bar_view->OpenOmniboxPopup(/*query_zps=*/false);
      }),
      WaitForPopupShown(),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      WaitForOmniboxFocus(true), InAnyContext(CheckWebUIInputSelection(0, 6)));
}

// Verifies that navigating while the omnibox is blurred drops the selection
// saved for the previous page, so restoring focus selects all of the new URL,
// as `OmniboxViewViews::RevertAll()` does.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxFocusRestoreInteractiveTest,
                       NavigationAfterBlurDropsSavedSelection) {
  if (IsWebUIToolbarEnabled()) {
    GTEST_SKIP()
        << "TODO(crbug.com/586611488): Support the WebUI location bar.";
  }
  const std::string new_text = "chrome://credits";
  RunTestSequence(
      SetUpTabsWithOmniboxSelection(2, 7),
      UninstrumentWebContents(kPopupWebView), ClickWebPageBody(kTab1),
      WaitForPopupDismissed(), WaitForEditModelFocus(false),
      NavigateWebContents(kTab1, GURL("chrome://credits/")),
      WaitForPopupTransitionLockout(), Do([this]() {
        auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
        browser_view->GetFocusManager()->SetFocusedViewWithReason(
            browser_view->GetLocationBarView(),
            views::FocusManager::FocusChangeReason::kFocusRestore);
      }),
      WaitForPopupShown(),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      WaitForOmniboxFocus(true), WaitForWebUIInputValue(new_text),
      InAnyContext(CheckWebUIInputSelection(0, new_text.length())));
}

// Verifies that a same-document navigation while the omnibox is blurred also
// drops the selection saved for the previous URL, as `OmniboxViewViews` reverts
// whenever the URL changes.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxFocusRestoreInteractiveTest,
                       SameDocumentNavigationAfterBlurDropsSavedSelection) {
  if (IsWebUIToolbarEnabled()) {
    GTEST_SKIP()
        << "TODO(crbug.com/586611488): Support the WebUI location bar.";
  }
  auto permanent_text = [this]() {
    return GetOmniboxControllerForTest()
        ->edit_model()
        ->GetPermanentDisplayText();
  };
  RunTestSequence(
      SetUpTabsWithOmniboxSelection(2, 7),
      UninstrumentWebContents(kPopupWebView), ClickWebPageBody(kTab1),
      WaitForPopupDismissed(), WaitForEditModelFocus(false),
      ExecuteJs(kTab1, "() => { location.hash = 'same-document'; }"),
      PollUntil(
          [permanent_text]() {
            return permanent_text().find(u"same-document") !=
                   std::u16string::npos;
          },
          "WaitForSameDocumentUrl"),
      WaitForPopupTransitionLockout(), Do([this]() {
        auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
        browser_view->GetFocusManager()->SetFocusedViewWithReason(
            browser_view->GetLocationBarView(),
            views::FocusManager::FocusChangeReason::kFocusRestore);
      }),
      WaitForPopupShown(),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      WaitForOmniboxFocus(true),
      PollUntil(
          [this, permanent_text]() {
            return GetPopupHandlerSelection() ==
                   gfx::Range(0, permanent_text().length());
          },
          "WaitForSelectAll"));
}

// Verifies that a non-user-initiated `FocusLocation()` while the omnibox is
// blurred (e.g. after closing the page info bubble) selects all, as
// `OmniboxViewViews::SetFocus()` does, rather than restoring the selection
// saved on blur.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxFocusRestoreInteractiveTest,
                       NonUserInitiatedFocusLocationAfterBlurSelectsAll) {
  if (IsWebUIToolbarEnabled()) {
    GTEST_SKIP()
        << "TODO(crbug.com/586611488): Support the WebUI location bar.";
  }
  RunTestSequence(
      SetUpTabsWithOmniboxSelection(2, 6),
      UninstrumentWebContents(kPopupWebView), ClickWebPageBody(kTab1),
      WaitForPopupDismissed(), WaitForEditModelFocus(false),
      WaitForPopupTransitionLockout(), Do([this]() {
        BrowserWindow::FromBrowser(browser())->GetLocationBar()->FocusLocation(
            /*is_user_initiated=*/false, /*clear_focus_if_failed=*/false);
      }),
      WaitForPopupShown(),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      WaitForOmniboxFocus(true), WaitForWebUIInputValue("chrome://version"),
      InAnyContext(CheckWebUIInputSelection(0, strlen("chrome://version"))));
}

// Verifies that reordering a tab with a focused omnibox within the tab strip
// restores focus and the exact selection.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxFocusRestoreInteractiveTest,
                       TabReorderRestoresSelection) {
  if (!CanTestTabDragging()) {
    GTEST_SKIP() << "Tab dragging with a move loop isn't supported.";
  }
  RunTestSequence(SetUpTabsWithOmniboxSelection(2, 7));

  gfx::Point start_point;
  TabDragController* controller = StartTabDrag(1, &start_point);
  ASSERT_TRUE(controller);
  TabStrip* tab_strip = BrowserView::GetBrowserViewForBrowser(browser())
                            ->horizontal_tab_strip_for_testing();
  const gfx::Rect tab0_bounds = tab_strip->tab_at(0)->GetBoundsInScreen();
  ASSERT_EQ(TabDragController::Liveness::kAlive,
            controller->Drag(gfx::Point(tab0_bounds.x() + 10,
                                        tab0_bounds.CenterPoint().y())));
  EndTabDrag();

  RunTestSequence(CheckActiveTabIndex(0), WaitForRestoredSelection(2, 7));
}

// Verifies that canceling a tab drag with a focused omnibox restores focus and
// the exact selection. `TabDragController::RevertDrag()` ends the drag before
// it reselects the dragged tab, so the omnibox is refocused once that's done.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxFocusRestoreInteractiveTest,
                       TabDragCanceledRestoresSelection) {
  if (!CanTestTabDragging()) {
    GTEST_SKIP() << "Tab dragging with a move loop isn't supported.";
  }
  RunTestSequence(SetUpTabsWithOmniboxSelection(2, 7));

  gfx::Point start_point;
  TabDragController* controller = StartTabDrag(1, &start_point);
  ASSERT_TRUE(controller);
  TabStrip* tab_strip = BrowserView::GetBrowserViewForBrowser(browser())
                            ->horizontal_tab_strip_for_testing();
  const gfx::Rect tab0_bounds = tab_strip->tab_at(0)->GetBoundsInScreen();
  ASSERT_EQ(TabDragController::Liveness::kAlive,
            controller->Drag(gfx::Point(tab0_bounds.x() + 10,
                                        tab0_bounds.CenterPoint().y())));
  controller->EndDrag(EndDragReason::kCancel);

  RunTestSequence(CheckActiveTabIndex(1), WaitForRestoredSelection(2, 7));
}

// Verifies that dragging a tab with a focused omnibox out into a new window
// and straight back into its tab strip, before the new window's WebUI loads,
// restores focus and the exact selection.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxFocusRestoreInteractiveTest,
                       TabDragOutAndBackRestoresSelection) {
  if (!CanTestTabDragging()) {
    GTEST_SKIP() << "Tab dragging with a move loop isn't supported.";
  }
  DragTabOutAndBackAndCheckSelection(/*wait_for_dragged_webui=*/false);
}

// Verifies that dragging a tab with a focused omnibox out into a new window,
// waiting for that window's WebUI to load, and dragging it back restores focus
// and the exact selection rather than the new window's default select-all.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxFocusRestoreInteractiveTest,
                       TabDragOutAndBackAfterWebUILoadsRestoresSelection) {
  if (!CanTestTabDragging()) {
    GTEST_SKIP() << "Tab dragging with a move loop isn't supported.";
  }
  DragTabOutAndBackAndCheckSelection(/*wait_for_dragged_webui=*/true);
}

// Verifies that dragging a tab out and back, after the new window's WebUI
// loads, restores a caret placed at the end of the unelided URL rather than
// selecting all of the elided URL.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxFocusRestoreInteractiveTest,
                       TabDragOutAndBackRestoresUnelidedCaret) {
  if (!CanTestTabDragging()) {
    GTEST_SKIP() << "Tab dragging with a move loop isn't supported.";
  }
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL url = embedded_https_test_server().GetURL("/title1.html");
  const std::string full_url = url.spec();
  const int caret = static_cast<int>(full_url.length());
  DragTabOutAndBackAndCheck(
      Steps(OpenInitialTabAndFocusOmnibox(kTab1, url),
            UninstrumentWebContents(kPopupWebView),
            WaitForPopupTransitionLockout(),
            AddInstrumentedTab(kTab2, GURL("about:blank")),
            WaitForWebContentsReady(kTab2),
            SwitchTabAndRestorePopup(kTabStripElementId, 1),
            WaitForOmniboxFocus(true),
            // Collapse the selection to the end of the unelided URL.
            InAnyContext(
                SendKeyPress(kPopupWebView, ui::VKEY_RIGHT, ui::EF_NONE)),
            WaitForWebUIInputValue(full_url),
            PollUntil(
                [this, caret]() {
                  return GetPopupHandlerSelection() == gfx::Range(caret, caret);
                },
                "WaitForCaret")),
      Steps(UninstrumentWebContents(kPopupWebView), WaitForPopupShown(),
            InAnyContext(InstrumentNonTabWebView(kPopupWebView,
                                                 GetActivePopupWebView())),
            WaitForOmniboxFocus(true), WaitForWebUIInputValue(full_url),
            InAnyContext(CheckWebUIInputSelection(caret, caret))),
      /*wait_for_dragged_webui=*/true);
}

// Verifies that dragging a tab with a focused omnibox out and dropping it into
// a new window leaves the new window's omnibox unfocused, as the Views omnibox
// is blurred when a tab drag starts.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxFocusRestoreInteractiveTest,
                       TabDragIntoNewWindowLeavesOmniboxUnfocused) {
  if (!CanTestTabDragging()) {
    GTEST_SKIP() << "Tab dragging with a move loop isn't supported.";
  }
  RunTestSequence(SetUpTabsWithOmniboxSelection(2, 7));

  gfx::Point start_point;
  TabDragController* controller = StartTabDrag(1, &start_point);
  ASSERT_TRUE(controller);

  // Drop the tab once the new window is shown, which ends the move loop.
  bool did_drop = false;
  base::RepeatingClosure drop;
  drop = base::BindLambdaForTesting([&]() {
    if (did_drop || !TabDragController::IsActive()) {
      return;
    }
    if (!GetOtherBrowser()) {
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
                                                                  drop);
      return;
    }
    did_drop = true;
    controller->EndDrag(EndDragReason::kComplete);
  });
  controller->SetDragLoopDoneCallbackForTesting(
      base::BindLambdaForTesting([&]() { drop.Run(); }));
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE, drop);
  ASSERT_EQ(TabDragController::Liveness::kDeleted,
            controller->Drag(start_point + gfx::Vector2d(20, 200)));

  RunTestSequence(
      PollUntil(
          [this]() {
            BrowserWindowInterface* dragged_browser = GetOtherBrowser();
            if (!dragged_browser) {
              return false;
            }
            OmniboxPopupView* popup_view =
                BrowserWindow::FromBrowser(dragged_browser)
                    ->GetLocationBar()
                    ->GetOmniboxPopupView();
            return popup_view && popup_view->IsPopupHandlerReady();
          },
          "WaitForDraggedWindowWebUI"),
      Do([]() { content::RunAllTasksUntilIdle(); }),
      CheckResult(
          [this]() {
            LocationBar* location_bar =
                BrowserWindow::FromBrowser(GetOtherBrowser())->GetLocationBar();
            return location_bar->GetOmniboxController()
                       ->edit_model()
                       ->has_focus() ||
                   location_bar->GetOmniboxController()
                           ->popup_state_manager()
                           ->popup_state() == OmniboxPopupState::kFull;
          },
          false, "CheckDraggedWindowOmniboxUnfocused"));
}

// Verifies that dragging a tab with an unfocused omnibox out into a new window
// and back leaves the omnibox unfocused.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxFocusRestoreInteractiveTest,
                       TabDragOutAndBackKeepsUnfocusedOmniboxUnfocused) {
  if (!CanTestTabDragging()) {
    GTEST_SKIP() << "Tab dragging with a move loop isn't supported.";
  }
  DragTabOutAndBackAndCheck(
      Steps(SetUpTabsWithOmniboxSelection(2, 7),
            UninstrumentWebContents(kPopupWebView), ClickWebPageBody(kTab1),
            WaitForPopupDismissed(), WaitForEditModelFocus(false)),
      Steps(Do([]() { content::RunAllTasksUntilIdle(); }),
            WaitForEditModelFocus(false), WaitForPopupDismissed()),
      /*wait_for_dragged_webui=*/false, /*expect_focus_restored=*/false);
}

// Verifies that `OmniboxPopupView::Blur()` blurs the omnibox hosted in the
// location bar and leaves nothing focused, as `OmniboxPopupHost::
// DeactivateAndKillFocus()` documents.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxFocusRestoreInteractiveTest,
                       PopupViewBlurLeavesNothingFocused) {
  if (!IsHostUnboundedInLocationBar()) {
    GTEST_SKIP() << "Covers `OmniboxPopupLocationBarHost`.";
  }
  auto focus_manager = [this]() {
    return BrowserView::GetBrowserViewForBrowser(browser())->GetFocusManager();
  };
  RunTestSequence(
      SetUpTabsWithOmniboxSelection(2, 7),
      CheckResult(
          [this, focus_manager]() {
            return GetPopupWebUIContentForBrowser(browser())->Contains(
                focus_manager()->GetFocusedView());
          },
          true, "CheckContentFocused"),
      Do([this]() {
        BrowserWindow::FromBrowser(browser())
            ->GetLocationBar()
            ->GetOmniboxPopupView()
            ->Blur();
      }),
      CheckEditModelFocus(false),
      CheckResult(
          [focus_manager]() { return !focus_manager()->GetFocusedView(); },
          true, "CheckNothingFocused"),
      CheckResult(
          [focus_manager]() { return !focus_manager()->GetStoredFocusView(); },
          true, "CheckNoStoredFocusView"),
      WaitForPopupDismissed());
}

// Verifies that the omnibox hosted in the location bar is blurred when views
// focus is cleared while a tab is pressed, even if no drag starts, so that
// `LocationBarView` never blurs it (see
// `OmniboxPopupLocationBarHost::OnViewBlurred()`).
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxFocusRestoreInteractiveTest,
                       ClearingFocusWhileTabPressedBlursOmnibox) {
  if (!IsHostUnboundedInLocationBar()) {
    GTEST_SKIP() << "Covers `OmniboxPopupLocationBarHost`.";
  }
  RunTestSequence(SetUpTabsWithOmniboxSelection(2, 7));

  // Press on the tab without dragging it, so `TabDragController::IsActive()`
  // but the window's tab drag status doesn't change.
  TabStrip* tab_strip = BrowserView::GetBrowserViewForBrowser(browser())
                            ->horizontal_tab_strip_for_testing();
  // See `StartTabDrag()`.
  tab_strip->StopAnimating();
  Tab* tab = tab_strip->tab_at(1);
  const gfx::Point point = tab->GetBoundsInScreen().CenterPoint();
  ui::MouseEvent press(ui::EventType::kMousePressed, gfx::Point(), point,
                       base::TimeTicks::Now(), ui::EF_LEFT_MOUSE_BUTTON,
                       ui::EF_LEFT_MOUSE_BUTTON);
  tab_strip->MaybeStartDrag(tab, press, tab_strip->GetSelectionModel());
  TabDragController* controller =
      tab_strip->GetDragContext()->GetDragController();
  ASSERT_TRUE(controller);
  ASSERT_TRUE(TabDragController::IsActive());

  // The host defers the blur, expecting `LocationBarView` to blur the omnibox.
  BrowserView::GetBrowserViewForBrowser(browser())
      ->GetFocusManager()
      ->ClearFocus();
  EXPECT_TRUE(GetOmniboxControllerForTest()->edit_model()->has_focus());
  controller->EndDrag(EndDragReason::kCancel);

  RunTestSequence(WaitForEditModelFocus(false), WaitForPopupDismissed());
}

// Verifies that the omnibox hosted in the location bar doesn't leave views
// focus on its hidden content when something restores focus to it, as
// `TabDragController::RestoreFocus()` does after a drag that started once the
// omnibox had lost focus (e.g. dragging a tab group header).
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxFocusRestoreInteractiveTest,
                       RestoringFocusToHiddenContentClearsIt) {
  if (!IsHostUnboundedInLocationBar()) {
    GTEST_SKIP() << "Covers `OmniboxPopupLocationBarHost`.";
  }
  RunTestSequence(SetUpTabsWithOmniboxSelection(2, 7));
  views::FocusManager* focus_manager =
      BrowserView::GetBrowserViewForBrowser(browser())->GetFocusManager();
  views::View* content = GetPopupWebUIContentForBrowser(browser());
  ASSERT_TRUE(content->Contains(focus_manager->GetFocusedView()));

  focus_manager->ClearFocus();
  RunTestSequence(WaitForEditModelFocus(false), WaitForPopupDismissed());
  ASSERT_FALSE(content->GetVisible());

  focus_manager->SetFocusedView(content);
  ASSERT_EQ(content, focus_manager->GetFocusedView());
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return !content->Contains(focus_manager->GetFocusedView()); }));
  EXPECT_FALSE(content->GetVisible());
  EXPECT_FALSE(GetOmniboxControllerForTest()->edit_model()->has_focus());
}

// Verifies that opening multiple New Tab Pages (NTPs) consecutively focuses the
// WebUI Omnibox input right away for each new tab, and that non-NTPs do not
// have lingering focus.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       OmniboxFocusDoesNotLingerAcrossTabs) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTab3);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTab4);

  RunTestSequence(
      // Tab 1 is the initial NTP.
      FocusOmniboxOnInitialNtp(kTab1),

      // Open NTP Tab 2.
      UninstrumentWebContents(kPopupWebView), WaitForPopupTransitionLockout(),
      AddInstrumentedTab(kTab2, GURL(chrome::kChromeUINewTabURL)),
      WaitForWebContentsReady(kTab2), WaitForPopupShown(),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      // Ensure omnibox is focused.
      WaitForOmniboxFocus(true),

      // Open non-NTP, expect focus to not linger.
      UninstrumentWebContents(kPopupWebView), WaitForPopupTransitionLockout(),
      AddInstrumentedTab(kTab3, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab3), WaitForPopupHidden(),
      // Ensure omnibox is not focused.
      WaitForOmniboxFocus(false),

      // Open a third NTP.
      WaitForPopupTransitionLockout(),
      AddInstrumentedTab(kTab4, GURL(chrome::kChromeUINewTabURL)),
      WaitForWebContentsReady(kTab4), WaitForPopupShown(),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      // Ensure omnibox is focused.
      WaitForOmniboxFocus(true));
}

// Verifies that a new tab focuses the omnibox when an extension overrides the
// New Tab Page, as it does for the built-in NTP, and that another page of the
// same extension doesn't.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       NtpOverrideExtensionFocusesOmniboxOnNewTab) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTab3);
  // The "NTP overridden" dialog would take focus on platforms that show it.
  extensions::SetNtpPostInstallUiEnabledForTesting(false);
  extensions::TestExtensionDir extension_dir;
  extension_dir.WriteFile(FILE_PATH_LITERAL("ntp.html"),
                          "<body>Extension NTP</body>");
  extension_dir.WriteFile(FILE_PATH_LITERAL("page.html"),
                          "<body>Extension page</body>");
  extension_dir.WriteManifest(R"({
        "name": "NTP override",
        "manifest_version": 3,
        "version": "0.1",
        "chrome_url_overrides": {"newtab": "ntp.html"}
      })");
  scoped_refptr<const extensions::Extension> extension =
      extensions::ChromeTestExtensionLoader(browser()->GetProfile())
          .LoadExtension(extension_dir.UnpackedPath());
  ASSERT_TRUE(extension);
  const GURL extension_ntp_url = extension->ResolveExtensionURL("ntp.html");

  RunTestSequence(
      // Tab 1 is the initial NTP, which loaded before the extension.
      FocusOmniboxOnInitialNtp(kTab1),

      // Open a new tab, which shows the extension's page.
      UninstrumentWebContents(kPopupWebView), WaitForPopupTransitionLockout(),
      AddInstrumentedTab(kTab2, GURL(chrome::kChromeUINewTabURL)),
      WaitForWebContentsReady(kTab2),
      // `GetLastCommittedURL()` reports chrome://newtab/ for an override, so
      // check the committed entry's URL.
      CheckResult(
          [this]() {
            return browser()
                ->tab_strip_model()
                ->GetActiveWebContents()
                ->GetController()
                .GetLastCommittedEntry()
                ->GetURL();
          },
          extension_ntp_url, "CheckExtensionNtpCommitted"),
      WaitForPopupShown(),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      // Ensure omnibox is focused.
      WaitForOmniboxFocus(true),

      // Open another page of the extension, which isn't a New Tab Page.
      UninstrumentWebContents(kPopupWebView), WaitForPopupTransitionLockout(),
      AddInstrumentedTab(kTab3, extension->ResolveExtensionURL("page.html")),
      WaitForWebContentsReady(kTab3), WaitForPopupHidden(),
      // Ensure omnibox is not focused.
      WaitForOmniboxFocus(false));
}

// Verifies that a tab the browser opens to about:blank focuses the omnibox, and
// that an about:blank popup a page opens doesn't, matching the Views tests
// BrowserFocusTest.TabInitialFocus and AboutBlankNavigationLocationTest.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       AboutBlankNewTabFocusesOmnibox) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTab3);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTab4);
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.ServeFilesFromSourceDirectory("chrome/test/data");
  ASSERT_TRUE(https_server.Start());

  RunTestSequence(
      // Tab 1 is the initial NTP.
      FocusOmniboxOnInitialNtp(kTab1),

      // A tab the browser opens to about:blank focuses the omnibox.
      UninstrumentWebContents(kPopupWebView), WaitForPopupTransitionLockout(),
      AddInstrumentedTab(kTab2, GURL(url::kAboutBlankURL)),
      WaitForWebContentsReady(kTab2), WaitForPopupShown(),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      // Ensure omnibox is focused.
      WaitForOmniboxFocus(true),

      // A page's about:blank popup opens in a new tab without omnibox focus.
      UninstrumentWebContents(kPopupWebView), WaitForPopupTransitionLockout(),
      AddInstrumentedTab(kTab3, https_server.GetURL("/title1.html")),
      WaitForWebContentsReady(kTab3), WaitForOmniboxFocus(false),
      InstrumentNextTab(kTab4),
      ExecuteJs(kTab3, "() => { window.open('about:blank'); }"),
      WaitForWebContentsReady(kTab4), WaitForPopupHidden(),
      // Ensure omnibox is not focused.
      WaitForOmniboxFocus(false));
}

// Verifies that when a tab the browser opens to about:blank (which focuses the
// omnibox with no suggestions) navigates, the omnibox keeps focus and shows the
// new URL, all selected, rather than the stale about:blank text.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       AboutBlankNewTabNavigationShowsNewUrl) {
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL url = embedded_https_test_server().GetURL("/title2.html");
  // Steady-state display text strips the https:// scheme.
  const std::string display_url = url.spec().substr(strlen("https://"));

  RunTestSequence(
      // Tab 1 is the initial NTP.
      FocusOmniboxOnInitialNtp(kTab1),

      // A tab the browser opens to about:blank focuses the omnibox in the Full
      // popup, with no suggestions.
      UninstrumentWebContents(kPopupWebView), WaitForPopupTransitionLockout(),
      AddInstrumentedTab(kTab2, GURL(url::kAboutBlankURL)),
      WaitForWebContentsReady(kTab2), WaitForPopupShown(),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      WaitForOmniboxFocus(true), WaitForPopupState(OmniboxPopupState::kFull),
      WaitForAutocompleteResultEmpty(),

      // Navigating the tab shows the new URL in the native omnibox and the
      // WebUI input, all selected, and keeps the omnibox focused.
      NavigateWebContents(kTab2, url),
      WaitForOmniboxText(base::UTF8ToUTF16(display_url)),
      InAnyContext(WaitForWebUIInputValue(display_url)),
      InAnyContext(CheckWebUIInputSelection(0, display_url.length())),
      CheckOmniboxFocus(true), CheckPopupState(OmniboxPopupState::kFull));
}

// Verifies that when the initial NTP (which focuses the omnibox with no
// suggestions) navigates, the omnibox keeps focus and shows the new URL, all
// selected, rather than the NTP's empty text.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       InitialNtpNavigationShowsNewUrl) {
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL url = embedded_https_test_server().GetURL("/title2.html");
  // Steady-state display text strips the https:// scheme.
  const std::string display_url = url.spec().substr(strlen("https://"));

  RunTestSequence(
      // Tab 1 is the initial NTP, which auto-focuses the omnibox in the Full
      // popup with no suggestions. Unlike `FocusOmniboxOnInitialNtp()`, don't
      // focus it again, since that queries zero-prefix suggestions.
      WaitForBrowserActive(), InstrumentTab(kTab1, 0),
      WaitForWebContentsReady(kTab1), WaitForPopupReady(),
      WaitForPopupState(OmniboxPopupState::kFull),
      WaitForAutocompleteResultEmpty(),

      // Navigating the tab shows the new URL in the native omnibox and the
      // WebUI input, all selected, and keeps the omnibox focused.
      NavigateWebContents(kTab1, url),
      WaitForOmniboxText(base::UTF8ToUTF16(display_url)),
      InAnyContext(WaitForWebUIInputValue(display_url)),
      InAnyContext(CheckWebUIInputSelection(0, display_url.length())),
      CheckOmniboxFocus(true), CheckPopupState(OmniboxPopupState::kFull));
}

// Verifies that a navigation while the omnibox is focused with zero-prefix
// suggestions showing keeps the old text in the native omnibox and the WebUI
// input, and keeps the Full popup open, like the Views omnibox, which doesn't
// replace the text while suggestions show.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ZeroSuggestNavigationKeepsText) {
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL old_url = embedded_https_test_server().GetURL("/title1.html");
  const GURL new_url = embedded_https_test_server().GetURL("/title2.html");
  // Steady-state display text strips the https:// scheme.
  const std::string old_display_url = old_url.spec().substr(strlen("https://"));
  const std::u16string new_display_url =
      base::UTF8ToUTF16(new_url.spec().substr(strlen("https://")));

  RunTestSequence(
      // Open a page and click the unfocused omnibox to show zero-prefix
      // suggestions.
      WaitForBrowserActive(), AddInstrumentedTab(kTab1, old_url),
      WaitForWebContentsReady(kTab1), WaitForPopupDismissed(),
      ClickUnfocusedOmniboxAndWaitForZeroSuggestDropdown(),
      WaitForWebUIInputValue(old_display_url),

      // Navigate the tab. Once the permanent text is the new URL, the omnibox
      // has decided whether to revert, so check the text once.
      NavigateWebContents(kTab1, new_url),
      PollUntil(
          [this, new_display_url]() {
            return GetOmniboxControllerForTest()
                       ->edit_model()
                       ->GetPermanentDisplayText() == new_display_url;
          },
          "WaitForNewPermanentText"),
      CheckResult(
          [this]() {
            return base::UTF16ToUTF8(BrowserWindow::FromBrowser(browser())
                                         ->GetLocationBar()
                                         ->GetOmniboxView()
                                         ->GetText());
          },
          old_display_url, "CheckOmniboxTextKept"),
      InAnyContext(WaitForWebUIInputValue(old_display_url)),
      CheckOmniboxFocus(true), CheckPopupState(OmniboxPopupState::kFull));
}

// Verifies that reloading the page while the Full WebUI Omnibox popup is open
// hides the popup cleanly without crashing or triggering DCHECK failures.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ReloadPageWhileOmniboxIsOpen) {
  RunTestSequence(
      // Open Tab 1 and focus Omnibox to open WebUI popup.
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      // Click the reload button while the popup is active and visible.
      PressButton(kReloadButtonElementId),
      // Verify that the popup hides cleanly without crashes.
      WaitForPopupHidden());
}

// Verifies that clicking a match navigates to the suggestion.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest, ClickMatch) {
  RunTestSequence(
      // Open Tab 1 and focus Omnibox to open WebUI popup.
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("a"),
      // Wait for the first suggestion to appear.
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      InAnyContext(
          WaitForElementToRender(kPopupWebView, kFirstSuggestionMatch)),
      // Click the first suggestion. This uses a JS click because
      // `ClickElement()` first waits for the popup's first paint event, and
      // that wait flakily times out (crbug.com/567193967). The click navigates
      // and hides the popup, so don't wait for the script to finish.
      InAnyContext(ExecuteJsAt(kPopupWebView, kFirstSuggestionMatch,
                               "el => el.click()",
                               ExecuteJsMode::kFireAndForget)),
      // Verify navigation occurs.
      WaitForGoogleSearch(kTab1, {{"q", "suggestion-1"}}));
}

// Verifies ESC key staged unwinding parity across all 4 stages:
// Stage 1: Revert temporary text (kRevertTemporaryText)
// Stage 2: Close open suggestion popup (kClosePopup)
// Stage 3: Clear user input / revert to active page URL (kClearUserInput)
// Stage 4: Clear focus / blur Omnibox (kBlur)
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest, EscapeStagedUnwinding) {
  base::HistogramTester histogram_tester;

  RunTestSequence(
      // Open Tab 1 at permanent URL chrome://version/ and focus Omnibox.
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      // Replace the permanent URL with "a" and select the first suggestion.
      InputWebUIText("a"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_DOWN, ui::EF_NONE)),
      WaitForWebUIInputValue("suggestion-1"), CheckWebUIInputFocus(true),

      // Stage 1: Send ESC to revert temporary text back to "a".
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)),
      WaitForWebUIInputValue("a"),
      // Verify popup frame remains visible.
      WaitForPopupShown(), WaitForOmniboxFocus(true), Do([&]() {
        histogram_tester.ExpectBucketCount(
            "Omnibox.Escape", /*sample=*/1 /* kRevertTemporaryText */, 1);
      }),

      // Stage 2: Send ESC to close open suggestion popup while retaining typed
      // text.
      WaitForPopupTransitionLockout(),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)),
      WaitForWebUIInputValue("a"),
      // Verify dropdown suggestion list is no longer visible.
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      WaitForOmniboxFocus(true), Do([&]() {
        histogram_tester.ExpectBucketCount("Omnibox.Escape",
                                           /*sample=*/2 /* kClosePopup */, 1);
      }),

      // Stage 3: Send ESC to clear user input draft and restore permanent page
      // URL.
      WaitForPopupTransitionLockout(),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)),
      // Wait for input value to revert to permanent page URL.
      WaitForWebUIInputValue("chrome://version"), WaitForOmniboxFocus(true),
      Do([&]() {
        histogram_tester.ExpectBucketCount(
            "Omnibox.Escape", /*sample=*/3 /* kClearUserInput */, 1);
      }),

      // Stage 4: Send ESC to blur Omnibox focus.
      WaitForPopupTransitionLockout(),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)),
      // Wait for popup frame to hide and Omnibox to lose focus.
      WaitForPopupHidden(), WaitForOmniboxFocus(false), Do([&]() {
        histogram_tester.ExpectBucketCount("Omnibox.Escape",
                                           /*sample=*/5 /* kBlur */, 1);
      }));
}

// Regression test for b/597363515: verifies that after navigating suggestions
// with ArrowDown, ESC #2 (closing the dropdown) keeps the active descendant
// (avoiding a spurious combobox announcement on collapse), and ESC #3
// (restoring the page URL) returns accessibility focus to the combobox input,
// with the full restored URL selected, so that screen readers read it.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       EscapeRestoresUrlWithInputAccessibilityFocus) {
  content::ScopedAccessibilityModeOverride ax_mode(ui::kAXModeComplete);

  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("a"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      // ArrowDown moves virtual focus to a suggestion and sets
      // aria-activedescendant to the offscreen option.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_DOWN, ui::EF_NONE)),
      WaitForWebUIInputValue("suggestion-1"),
      WaitForJsConditionAt(kPopupWebView, kWebUIInput,
                           "(el) => el.ariaActiveDescendantElement !== null"),

      // ESC #1: revert temporary text back to "a".
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)),
      WaitForWebUIInputValue("a"),

      // ESC #2: close dropdown without returning focus to the combobox yet.
      WaitForPopupTransitionLockout(),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      CheckJsResultAt(kPopupWebView, kWebUIInput,
                      "(el) => el.ariaActiveDescendantElement !== null", true),

      // ESC #3: restore the permanent page URL, which returns accessibility
      // focus to the combobox input.
      WaitForPopupTransitionLockout(),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)),
      WaitForWebUIInputValue("chrome://version"),
      WaitForWebUIInputAccessibilityFocus("chrome://version"));
}

// Verifies the no-ArrowDown ESC path (type -> ESC closes dropdown -> ESC
// restores URL): accessibility focus is on the combobox input, with the full
// restored URL selected.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       EscapeRestoresUrlWithoutArrowDown) {
  content::ScopedAccessibilityModeOverride ax_mode(ui::kAXModeComplete);

  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("a"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      CheckJsResultAt(kPopupWebView, kWebUIInput,
                      "(el) => el.ariaActiveDescendantElement === null", true),

      // ESC #1: close dropdown.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),

      // ESC #2: restore the permanent page URL.
      WaitForPopupTransitionLockout(),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)),
      WaitForWebUIInputValue("chrome://version"),
      WaitForWebUIInputAccessibilityFocus("chrome://version"));
}

// Verifies ESC key Stage 3 clears user input and closes the popup UI when
// the permanent URL is empty (on NTP) and input is empty.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       EscapeStagedUnwinding_EmptyPermanentUrl) {
  base::HistogramTester histogram_tester;

  RunTestSequence(
      // Focus the Omnibox on the initial NTP tab (empty permanent URL).
      FocusOmniboxOnInitialNtp(kTab1),
      // Type "a" into the WebUI input field.
      InputWebUIText("a"),
      // Wait for suggestion-1 match to appear.
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),

      // Stage 2: Send ESC to close open suggestion popup while retaining typed
      // text "a".
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      WaitForOmniboxFocus(true), Do([&]() {
        histogram_tester.ExpectBucketCount("Omnibox.Escape",
                                           /*sample=*/2 /* kClosePopup */, 1);
      }),

      // Stage 3: Send ESC to clear typed draft "a" and restore empty URL (NTP).
      WaitForPopupTransitionLockout(),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)),
      WaitForWebUIInputValue(""), WaitForOmniboxFocus(true), Do([&]() {
        histogram_tester.ExpectBucketCount(
            "Omnibox.Escape", /*sample=*/3 /* kClearUserInput */, 1);
      }),

      // Stage 4: Send ESC on clean input to blur Omnibox and close UI.
      WaitForPopupTransitionLockout(),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)),
      // Wait for popup frame to hide and Omnibox to lose focus.
      WaitForPopupHidden(), WaitForOmniboxFocus(false), Do([&]() {
        histogram_tester.ExpectBucketCount("Omnibox.Escape",
                                           /*sample=*/5 /* kBlur */, 1);
      }));
}

// Verifies that switching away from a tab with an active draft and returning to
// it restores the draft text in the searchbox without reopening the suggestion
// dropdown.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       TabSwitchDoesNotReopenDropdown) {
  RunTestSequence(
      // 1. Open Tab 1 at chrome://version/ and focus Omnibox.
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      // 2. Type "a" into the WebUI input to open suggestions.
      InputWebUIText("a"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"),
      // 3. Open Tab 2 and switch to it (index 2 because the browser starts off
      // with a tab before we added one in the first step).
      AddInstrumentedTab(kTab2, GURL("chrome://about/")),
      SelectTab(kTabStripElementId, 2),
      // 4. Switch back to Tab 1 (index 1).
      SelectTab(kTabStripElementId, 1),
      // 5. Verify the restored draft text "a" is present in the searchbox
      // input.
      WaitForJsConditionAt(kPopupWebView, kWebUIInput,
                           "(el) => el && el.value === 'a'"),
      // 6. Verify that the suggestion dropdown remains closed on tab
      // restoration.
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"));
}

// Verifies that switching between two tabs that both show the popup keeps it on
// screen for the whole switch. Restoring the newly active tab's state reverts
// the omnibox, which used to close the popup before `OnTabChanged()` applied
// the target state; hiding tears the popup widget down, so the user saw the
// popup flicker on every tab switch.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest, TabSwitchKeepsPopup) {
  // TODO(crbug.com/592610586): Unskip once switching or opening tabs keeps the
  // unbounded popup in the location bar shown, rather than passing through
  // `kNone`.
  if (SkipIfHostUnboundedInLocationBar(
          "The unbounded popup in the location bar passes through "
          "kNone on tab switches.")) {
    return;
  }
  std::vector<OmniboxPopupState> observed_states;
  base::CallbackListSubscription subscription;
  auto* const popup_state_manager = BrowserWindow::FromBrowser(browser())
                                        ->GetLocationBar()
                                        ->GetOmniboxController()
                                        ->popup_state_manager();

  RunTestSequence(
      // Open Tab 1 at chrome://version/ and focus the Omnibox, which shows the
      // popup.
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      // Open Tab 2 and focus its Omnibox too, so the popup is shown on both
      // tabs.
      AddInstrumentedTab(kTab2, GURL("chrome://about/")),
      WaitForWebContentsReady(kTab2), WaitForPopupTransitionLockout(),
      Do([this]() {
        BrowserWindow::FromBrowser(browser())
            ->GetLocationBar()
            ->GetOmniboxPopupView()
            ->OnFocus(/*query_zps=*/true, /*select_all=*/false,
                      /*show_full_url=*/false);
      }),
      WaitForPopupTransitionLockout(),
      // Start recording popup state changes.
      Do([&]() {
        subscription = popup_state_manager->AddPopupStateChangedCallback(
            base::BindLambdaForTesting(
                [&observed_states](OmniboxPopupState /*old_state*/,
                                   OmniboxPopupState new_state) {
                  observed_states.push_back(new_state);
                }));
      }),
      // Switch back to Tab 1 (index 1, since the browser starts off with a tab
      // before the two added above).
      SwitchTab(kTabStripElementId, 1),
      // The popup is shown on both tabs, so the switch must not have moved
      // through `kNone` and hidden it.
      CheckResult([&]() { return observed_states; },
                  std::vector<OmniboxPopupState>(), "PopupStateChanges"),
      CheckPopupState(OmniboxPopupState::kFull),
      CheckResult(
          [this]() {
            auto* popup_view = BrowserWindow::FromBrowser(browser())
                                   ->GetLocationBar()
                                   ->GetOmniboxPopupView();
            return popup_view->popup_host() &&
                   popup_view->popup_host()->IsShown();
          },
          true, "PopupIsShown"));
}

// Verifies that switching to a tab in another window from a closing NTP with
// an unload listener activates and keeps active the target window rather than
// re-activating the source window when the deferred NTP close completes.
// TODO(crbug.com/588153350): Re-enable on Linux and ChromeOS once
// GetWebElementIntersection flakiness on kSwitchToTabChip is resolved.
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#define MAYBE_SwitchToTabFromClosingNtpActivatesOtherWindow \
  DISABLED_SwitchToTabFromClosingNtpActivatesOtherWindow
#else
#define MAYBE_SwitchToTabFromClosingNtpActivatesOtherWindow \
  SwitchToTabFromClosingNtpActivatesOtherWindow
#endif
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       MAYBE_SwitchToTabFromClosingNtpActivatesOtherWindow) {
  // TODO(crbug.com/584371333): Unskip once the switch-to-tab chip check handles
  // the dropdown popped out of the location bar.
  if (SkipIfHostUnboundedInLocationBar(
          "The chip check assumes the dropdown is inside the popup page.")) {
    return;
  }
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL target_url = embedded_test_server()->GetURL("/title1.html");
  const GURL fg_url = embedded_test_server()->GetURL("/simple.html");
  const GURL second_url = embedded_test_server()->GetURL("/title2.html");
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSecondPopupWebView);
  const DeepQuery kSwitchToTabChip = {
      "omnibox-full-app", "omnibox-popup-searchbox", "cr-searchbox-dropdown",
      "cr-searchbox-match[has-action]", "cr-searchbox-action#action"};

  // Open the switch target as a background tab in the first window.
  AddTypedUrlToHistory(target_url);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), target_url));

  auto is_second_popup_active = [this]() {
    auto* controller = GetOmniboxController(second_browser_);
    return IsPopupVisible(second_browser_) && IsPopupActive(second_browser_) &&
           controller && controller->edit_model()->has_focus();
  };

  RunTestSequence(
      WaitForBrowserActive(), AddInstrumentedTab(kTab1, fg_url),
      WaitForWebContentsReady(kTab1), CheckActiveTabIndex(1),
      // Open a second window with a background tab and a closing NTP that has
      // an unload listener, then focus its omnibox.
      OpenAndActivateSecondBrowserWindow(), Do([this, second_url]() {
        ASSERT_TRUE(ui_test_utils::NavigateToURL(second_browser_, second_url));
        chrome::ExecuteCommand(second_browser_, IDC_NEW_TAB);
      }),
      PollUntil(
          [this]() {
            return second_browser_->GetTabStripModel()->count() == 2 &&
                   second_browser_->GetTabStripModel()->active_index() == 1;
          },
          "WaitForSecondNtpTabCreated"),
      Do([this, is_second_popup_active]() {
        content::WebContents* ntp =
            second_browser_->GetTabStripModel()->GetActiveWebContents();
        ASSERT_TRUE(ntp);
        ASSERT_TRUE(content::WaitForLoadStop(ntp));
        ASSERT_TRUE(content::ExecJs(
            ntp, "window.addEventListener('unload', () => {});"));
        if (!is_second_popup_active()) {
          chrome::ExecuteCommand(second_browser_, IDC_FOCUS_LOCATION);
        }
      }),
      PollUntil(is_second_popup_active, "WaitForSecondPopupActive"),
      InAnyContext(InstrumentNonTabWebView(
          kSecondPopupWebView,
          base::BindLambdaForTesting([this]() -> views::View* {
            return GetPopupWebUIContentForBrowser(second_browser_);
          }))),
      InSameContextAs(
          kSecondPopupWebView,
          WaitForWebContentsReady(kSecondPopupWebView,
                                  GURL(chrome::kChromeUIOmniboxPopupURL))),
      CheckWebUIInputFocus(true, kSecondPopupWebView),
      // Type the target URL's title and click the switch-to-tab chip.
      TypeWebUITextWithKeyPresses("title1", kSecondPopupWebView),
      InAnyContext(WaitForWebUIInputValue("title1", kSecondPopupWebView)),
      WaitForPopupElementInViewport(kSecondPopupWebView, kSwitchToTabChip),
      ClickPopupElement(kSecondPopupWebView, kSwitchToTabChip),
      // The deferred NTP close finishes after the first window is shown; verify
      // the first window switches to the target tab and stays active.
      PollUntil(
          [this]() {
            return second_browser_->GetTabStripModel()->count() == 1;
          },
          "WaitForClosingNtpDetached"),
      PollUntil(
          [this, target_url]() {
            return browser()
                       ->tab_strip_model()
                       ->GetActiveWebContents()
                       ->GetLastCommittedURL() == target_url;
          },
          "WaitForTargetTabActivated"),
      PollUntil(
          [this]() {
            return BrowserView::GetBrowserViewForBrowser(browser())
                ->GetWidget()
                ->IsActive();
          },
          "WaitForTargetWindowActive"),
      CheckResult([this]() { return IsBrowserOrPopupActive(second_browser_); },
                  false, "SourceWindowInactive"));
}

// Verifies that switching tabs inside the active browser window while the Full
// WebUI popup is focused restores focus to the newly active tab's page.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       SwitchTabInActiveWindowWithPopupFocusedFocusesPage) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      AddInstrumentedTab(kTab2, GURL("chrome://credits/")),
      WaitForWebContentsReady(kTab2), ClickWebPageBody(kTab2),
      WaitForOmniboxFocus(false), UninstrumentWebContents(kPopupWebView),
      SwitchTabAndRestorePopup(kTabStripElementId, 1), WaitForPopupActive(),
      WaitForOmniboxFocus(true), SwitchTab(kTabStripElementId, 2),
      WaitForPopupDismissed(), WaitForOmniboxFocus(false),
      WaitForBrowserWidgetActive(),
      PollUntil(
          [this]() {
            auto* browser_view =
                BrowserView::GetBrowserViewForBrowser(browser());
            auto* focus_manager =
                browser_view ? browser_view->GetFocusManager() : nullptr;
            return focus_manager &&
                   focus_manager->GetFocusedView() ==
                       browser_view->GetActiveContentsWebView();
          },
          "WaitForTab2PageFocused"));
}

// Verifies that opening a new tab (which auto-focuses the omnibox) keeps the
// popup on screen without closing or recreating it. Restoring display texts
// when navigation commits used to revert the omnibox and close the popup to
// kNone, destroying the popup widget and causing a visible flicker.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest, NewTabKeepsPopup) {
  // TODO(crbug.com/592610586): Unskip once switching or opening tabs keeps the
  // unbounded popup in the location bar shown, rather than passing through
  // `kNone`.
  if (SkipIfHostUnboundedInLocationBar(
          "The unbounded popup in the location bar passes through "
          "kNone on tab switches.")) {
    return;
  }
  std::vector<OmniboxPopupState> observed_states;
  base::CallbackListSubscription subscription;
  auto* const popup_state_manager = BrowserWindow::FromBrowser(browser())
                                        ->GetLocationBar()
                                        ->GetOmniboxController()
                                        ->popup_state_manager();

  RunTestSequence(
      // Open Tab 1 at chrome://version/ and focus the Omnibox.
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      // Start recording popup state changes before opening a new tab.
      Do([&]() {
        subscription = popup_state_manager->AddPopupStateChangedCallback(
            base::BindLambdaForTesting(
                [&observed_states](OmniboxPopupState /*old_state*/,
                                   OmniboxPopupState new_state) {
                  observed_states.push_back(new_state);
                }));
      }),
      // Open a new tab (NTP), which auto-focuses the omnibox.
      AddInstrumentedTab(kTab2, GURL(chrome::kChromeUINewTabURL)),
      WaitForWebContentsReady(kTab2),
      // Ensure that throughout opening the new tab, the popup state did not
      // transition through `kNone` and hide it.
      CheckResult(
          [&]() {
            return std::ranges::find(observed_states,
                                     OmniboxPopupState::kNone) !=
                   observed_states.end();
          },
          false, "NoTransitionToNone"),
      CheckPopupState(OmniboxPopupState::kFull),
      CheckResult(
          [this]() {
            auto* popup_view = BrowserWindow::FromBrowser(browser())
                                   ->GetLocationBar()
                                   ->GetOmniboxPopupView();
            return popup_view->popup_host() &&
                   popup_view->popup_host()->IsShown();
          },
          true, "PopupIsShown"));
}

// Verifies that clicking a bookmark button in the bookmarks bar situated
// directly below the Omnibox while the Full WebUI Omnibox popup is open
// and focused dismisses the popup and navigates to the bookmarked URL.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ClickBookmarksBarWhenOmniboxFocused) {
  // Populate the always-visible bookmarks bar with a test URL.
  auto* const model = ShowBookmarksBar();
  const GURL bookmark_url("chrome://version/");
  const std::u16string bookmark_title = u"TestBookmark";
  model->AddNewURL(model->bookmark_bar_node(), 0, bookmark_title, bookmark_url);
  // Track the dynamic bookmark button and preserve the browser window context
  // (since focusing the omnibox switches Kombucha's active context to the
  // popup).
  constexpr char kBookmarkButtonName[] = "BookmarkButton";
  const ui::ElementContext browser_context =
      BrowserView::GetBrowserViewForBrowser(browser())->GetElementContext();

  RunTestSequence(
      // Open initial tab and verify Full WebUI Omnibox is open and focused.
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("about:blank")),
      // Ensure bookmarks bar is visible and name the target bookmark button.
      InContext(browser_context, WaitForShow(kBookmarkBarElementId)),
      InContext(
          browser_context,
          NameViewRelative(
              kBookmarkBarElementId, kBookmarkButtonName,
              base::BindLambdaForTesting(
                  [bookmark_title](views::View* view) -> views::View* {
                    auto* const bookmark_bar =
                        views::AsViewClass<BookmarkBarView>(view);
                    if (!bookmark_bar) {
                      return nullptr;
                    }
                    for (views::View* child : bookmark_bar->children()) {
                      if (auto* button =
                              views::AsViewClass<views::LabelButton>(child)) {
                        if (button->GetText() == bookmark_title) {
                          return button;
                        }
                      }
                    }
                    return nullptr;
                  }))),
      // Click the bookmark button situated directly beneath the Omnibox.
      InContext(browser_context, MoveMouseTo(kBookmarkButtonName)),
      InPopupContext(ClickMouse()),
      WaitForWebContentsNavigation(kTab1, bookmark_url), WaitForPopupHidden(),
      WaitForOmniboxFocus(false));
  // Reset the process-wide animation state for subsequent tests.
  BookmarkBarView::DisableAnimationsForTesting(false);
}

#if defined(USE_AURA)
// Verifies that a bookmark in a bookmarks bar folder opens on the first click
// with the omnibox focused. The folder button opens its menu when the mouse is
// released, but the press already activated the browser window, which restored
// focus to the location bar, which posted a focus request for the popup.
// Activating the popup in between took activation from the browser window, and
// on ChromeOS, the click on the menu item then reactivated the browser window,
// which cancelled the menu (crbug.com/584759637). See `IsPointerDown()` in
// omnibox_popup_full_presenter.cc for why other Aura platforms keep the menu
// open. There, the test still checks that the popup isn't activated while the
// mouse button is down.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ClickBookmarkInFolderWithFocusedOmniboxOpensBookmark) {
  if (SkipIfHostUnboundedInLocationBar(
          "Tests that the popup widget isn't activated while the mouse is "
          "down, and the unbounded location bar host has no popup widget.")) {
    return;
  }
  auto* const model = ShowBookmarksBar();
  const GURL bookmark_url("chrome://version/");
  const std::u16string bookmark_title = u"TestBookmark";
  const bookmarks::BookmarkNode* folder =
      model->AddFolder(model->bookmark_bar_node(), 0, u"TestFolder");
  model->AddNewURL(folder, 0, bookmark_title, bookmark_url);
  constexpr char kFolderButtonName[] = "FolderButton";
  // Focusing the omnibox switches Kombucha's active context to the popup.
  const ui::ElementContext browser_context =
      BrowserView::GetBrowserViewForBrowser(browser())->GetElementContext();

  // Returns the bookmark's item in the open folder menu, if any.
  auto find_menu_item = [bookmark_title]() -> views::MenuItemView* {
    auto* const controller = views::MenuController::GetActiveInstance();
    if (!controller || !controller->GetSelectedMenuItem()) {
      return nullptr;
    }
    views::MenuItemView* const root =
        controller->GetSelectedMenuItem()->GetRootMenuItem();
    if (!root->HasSubmenu() || !root->GetSubmenu()->IsShowing()) {
      return nullptr;
    }
    for (views::MenuItemView* item : root->GetSubmenu()->GetMenuItems()) {
      if (item->title() == bookmark_title) {
        return item;
      }
    }
    return nullptr;
  };

  RunTestSequence(
      FocusOmniboxOnInitialNtp(kTab1), WaitForPopupActive(),
      InContext(browser_context, WaitForShow(kBookmarkBarElementId)),
      InContext(browser_context,
                NameViewRelative(
                    kBookmarkBarElementId, kFolderButtonName,
                    base::BindLambdaForTesting(
                        [folder](views::View* view) -> views::View* {
                          auto* const bookmark_bar =
                              views::AsViewClass<BookmarkBarView>(view);
                          if (!bookmark_bar) {
                            return nullptr;
                          }
                          return bookmark_bar->GetMenuButtonForFolder(
                              BookmarkParentFolder::FromFolderNode(folder));
                        }))),
      InContext(browser_context, MoveMouseTo(kFolderButtonName)),
      InContext(browser_context,
                ClickMouse(ui_controls::LEFT, /*release=*/false)),
      Do([this]() {
        // The press activated the browser window, which restored focus to the
        // location bar, which posted a focus request for the popup. Make sure
        // the request has run. It must not have activated the popup while the
        // mouse button is down.
        base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, run_loop.QuitClosure());
        run_loop.Run();
        EXPECT_TRUE(BrowserView::GetBrowserViewForBrowser(browser())
                        ->GetWidget()
                        ->IsActive());
        views::Widget* const popup_widget = GetPopupWidget(browser());
        ASSERT_TRUE(popup_widget);
        EXPECT_FALSE(popup_widget->IsActive());
      }),
      // Releasing the mouse button opens the folder menu.
      InContext(browser_context, ReleaseMouse()),
      PollUntil([find_menu_item]() { return !!find_menu_item(); },
                "WaitForBookmarkFolderMenu"),
      InContext(browser_context,
                MoveMouseTo(AbsolutePositionCallback(
                    base::BindLambdaForTesting([find_menu_item]() {
                      views::MenuItemView* const item = find_menu_item();
                      CHECK(item);
                      return item->GetBoundsInScreen().CenterPoint();
                    })))),
      InContext(browser_context, ClickMouse()),
      InContext(browser_context,
                WaitForWebContentsNavigation(kTab1, bookmark_url)));
  // Reset the process-wide animation state for subsequent tests.
  BookmarkBarView::DisableAnimationsForTesting(false);
}
#endif  // defined(USE_AURA)

// Verifies that pasting text into the full WebUI Omnibox records the
// Omnibox.Paste metric and opens autocomplete suggestions.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest, OnPaste) {
  base::HistogramTester histogram_tester;
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      ClearWebUIText(), PasteWebUIText("example.com"),
      WaitForWebUIInputValue("example.com"), CheckWebUIInputFocus(true),
      Do([&]() { histogram_tester.ExpectBucketCount("Omnibox.Paste", 1, 1); }));
}

// Verifies that clicking on the webpage content area closes the popup.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ClickWebpageClosesPopup) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("a"), WaitForPopupShown(), ClearWebUIText(),
      ClickWebPageBody(kTab1), WaitForPopupHidden());
}

// Verifies that clicking the location bar keeps the popup open.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ClickLocationBarKeepsPopupOpen) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("a"), WaitForPopupShown(), MoveMouseTo(kOmniboxElementId),
      ClickMouse(), WaitForPopupShown());
}

// Verifies that a real click on the unfocused omnibox on an HTTPS page opens
// the Full popup with its input focused, all of the elided URL selected, and
// the zero-prefix suggestions dropdown showing.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ClickUnfocusedOmniboxOnHttpsPageOpensZeroSuggest) {
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL url = embedded_https_test_server().GetURL("/title1.html");
  // Steady-state display text strips the https:// scheme.
  const std::string display_url = url.spec().substr(strlen("https://"));

  RunTestSequence(
      WaitForBrowserActive(), AddInstrumentedTab(kTab1, url),
      WaitForWebContentsReady(kTab1), WaitForPopupDismissed(),
      CheckPageClassification(&omnibox::IsOtherWebPage),
      ClickUnfocusedOmniboxAndWaitForZeroSuggestDropdown(),
      WaitForWebUIInputValue(display_url),
      InAnyContext(CheckWebUIInputSelection(0, display_url.length())));
}

// Verifies that after a click opens the popup on an elided HTTPS URL, a second
// click in the middle of a word of the URL unelides it and places the caret at
// the clicked character, rather than keeping all of the URL selected or placing
// the caret at the click position in the unelided (shifted) text.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       SecondClickMidWordOnElidedUrlUnelidesAndPlacesCaret) {
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL url = embedded_https_test_server().GetURL("/title1.html");
  const std::string full_url = url.spec();
  // Steady-state display text strips the https:// scheme.
  const std::string display_url = full_url.substr(strlen("https://"));
  // Click 2 characters into the "title1" segment of the "/title1.html" path
  // (between "ti" and "tle1").
  const size_t word_offset = display_url.find("title1");
  ASSERT_NE(word_offset, std::string::npos);
  const size_t click_offset = word_offset + 2;
  // The caret's offset in the unelided URL.
  const size_t caret_offset = full_url.find(display_url) + click_offset;

  RunTestSequence(
      // A first click opens the popup with all of the elided URL selected.
      WaitForBrowserActive(), AddInstrumentedTab(kTab1, url),
      WaitForWebContentsReady(kTab1), WaitForPopupDismissed(),
      ClickUnfocusedOmnibox(), WaitForPopupReady(),
      WaitForWebUIInputValue(display_url),
      InAnyContext(CheckWebUIInputSelection(0, display_url.length())),
      // For 500 ms after it is shown, the popup forwards clicks over the
      // location bar to the browser window beneath it, so that a double-click
      // still reaches the native omnibox. Wait for a later click, which
      // reaches the WebUI input.
      WaitForPopupToStopForwardingMouseEvents(),
      ClickWebUIInputAtCharOffset(click_offset),
      // The URL is unelided, with the caret on the clicked character.
      WaitForWebUIInputValue(full_url),
      InAnyContext(CheckWebUIInputSelection(caret_offset, caret_offset)),
      WaitForOmniboxFocus(true));
}

// Verifies that clicking on top chrome when the omnibox has draft text keeps
// omnibox focus and preserves the cursor / selection position rather than
// selecting all text, and that typing afterwards still goes into the omnibox
// at that position.
// TODO(crbug.com/567944511): Enable on Windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_ClickTopChromeWithDraftPreservesCursorPosition \
  DISABLED_ClickTopChromeWithDraftPreservesCursorPosition
#else
#define MAYBE_ClickTopChromeWithDraftPreservesCursorPosition \
  ClickTopChromeWithDraftPreservesCursorPosition
#endif
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       MAYBE_ClickTopChromeWithDraftPreservesCursorPosition) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      ClearWebUIText(), InputWebUIText("example text"), WaitForPopupShown(),
      InAnyContext(ExecuteJsAt(
          kPopupWebView, kWebUIInput,
          "el => { el.setSelectionRange(7, 7); "
          "document.dispatchEvent(new Event('selectionchange')); }")),
      CheckWebUIInputSelection(7, 7), ClickTabStrip(), WaitForPopupShown(),
      CheckWebUIInputSelection(7, 7), WaitForOmniboxFocus(true),
      // Send a real key press to the browser window, which is where the OS
      // sends it after a click on the window.
      SendKeyPress(kBrowserViewElementId, ui::VKEY_X, ui::EF_NONE),
      WaitForWebUIInputValue("examplex text"));
}

#if defined(USE_AURA)
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       TapTopChromeWithDraftKeepsOmniboxFocus) {
  if (IsWebUIToolbarEnabled()) {
    GTEST_SKIP() << "TODO(crbug.com/564919981): Clicking top chrome doesn't "
                    "restore selection.";
  }
  RunTestSequence(
      Do([this]() {
        // Move the window off the screen origin.
        BrowserView::GetBrowserViewForBrowser(browser())
            ->GetWidget()
            ->SetBounds(gfx::Rect(0, 300, 1000, 450));
      }),
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      ClearWebUIText(), InputWebUIText("example text"), WaitForPopupShown(),
      TapElement(kTabStripFrameGrabHandleElementId), WaitForOmniboxFocus(true),
      WaitForWebUIInputValue("example text"));
}

IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       TapOmniboxOpensPopupAndTapPageDismissesIt) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      ClickWebPageBody(kTab1), WaitForPopupHidden(),
      UninstrumentWebContents(kPopupWebView), WaitForOmniboxFocus(false),
      WaitForPopupTransitionLockout(), TapElement(kOmniboxElementId),
      WaitForPopupReady(), WaitForPopupTransitionLockout(),
      TapElement(ContentsWebView::kContentsWebViewElementId),
      WaitForPopupHidden(), WaitForOmniboxFocus(false));
}
#endif  // defined(USE_AURA)

// Verifies that switching to another browser window dismisses the popup and
// reactivating the original window restores omnibox focus and selection.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ReactivatingWindowRestoresOmniboxFocus) {
#if !BUILDFLAG(IS_MAC)
  // TODO(crbug.com/567944511): Run for the popup widget once it restores
  // omnibox focus on window reactivation on Windows, Linux, and ChromeOS. See
  // `OmniboxPopupFullPresenter::BlurForWindowDeactivation()`.
  if (!IsHostUnboundedInLocationBar()) {
    GTEST_SKIP() << "The popup widget doesn't restore omnibox focus on "
                    "reactivation here.";
  }
#endif
  if (SkipIfWindowReactivationUnsupported()) {
    return;
  }
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForWebUIInputValue("chrome://version"), WaitForOmniboxFocus(true),
      CheckWebUIInputSelection(0, 16), OpenAndActivateSecondBrowserWindow(),
      WaitForPopupDismissed(),
      // Reactivate the original browser window.
      ReactivateBrowserWindow(),
      // Omnibox logical and WebUI input focus should be restored, and selection
      // range should remain preserved.
      WaitForOmniboxFocus(true), CheckWebUIInputSelection(0, 16));
}

// Verifies that switching to another browser window and back restores the
// unelided URL and a partial selection of it.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ReactivatingWindowRestoresUnelidedPartialSelection) {
#if !BUILDFLAG(IS_MAC)
  // TODO(crbug.com/567944511): Run for the popup widget once it restores
  // omnibox focus on window reactivation on Windows, Linux, and ChromeOS.
  if (!IsHostUnboundedInLocationBar()) {
    GTEST_SKIP() << "The popup widget doesn't restore omnibox focus on "
                    "reactivation here.";
  }
#endif
  if (SkipIfWindowReactivationUnsupported()) {
    return;
  }
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL url = embedded_https_test_server().GetURL("/title1.html");
  const std::string full_url = url.spec();
  const std::string display_url = full_url.substr(strlen("https://"));
  const size_t click_offset = display_url.find("title1");
  ASSERT_NE(click_offset, std::string::npos);
  const size_t word_offset = full_url.find("title1");
  ASSERT_NE(word_offset, std::string::npos);
  const size_t word_end = word_offset + strlen("title1");

  RunTestSequence(
      WaitForBrowserActive(), AddInstrumentedTab(kTab1, url),
      WaitForWebContentsReady(kTab1), WaitForPopupDismissed(),
      ClickUnfocusedOmnibox(), WaitForPopupReady(),
      WaitForWebUIInputValue(display_url),
      WaitForPopupToStopForwardingMouseEvents(),
      // Click inside the elided URL to unelide it, then select "title1".
      ClickWebUIInputAtCharOffset(click_offset),
      WaitForWebUIInputValue(full_url),
      SelectWebUIInputRange(word_offset, word_end),
      CheckWebUIInputSelection(word_offset, word_end),
      OpenAndActivateSecondBrowserWindow(), WaitForPopupDismissed(),
      // Reactivate the original browser window.
      ReactivateBrowserWindow(),
      // Omnibox logical and WebUI input focus should be restored with the
      // unelided URL and partial selection preserved.
      WaitForOmniboxFocus(true), WaitForWebUIInputValue(full_url),
      CheckWebUIInputSelection(word_offset, word_end));
}

// Verifies that switching to another browser window and back while the omnibox
// has focus and a draft restores the draft's caret position, rather than
// selecting all or moving the caret to the start.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ReactivatingWindowRestoresDraftCaret) {
#if !BUILDFLAG(IS_MAC)
  // TODO(crbug.com/567944511): Run for the popup widget once it restores
  // omnibox focus on window reactivation on Windows, Linux, and ChromeOS.
  if (!IsHostUnboundedInLocationBar()) {
    GTEST_SKIP() << "The popup widget doesn't restore omnibox focus on "
                    "reactivation here.";
  }
#endif
  if (SkipIfWindowReactivationUnsupported()) {
    return;
  }
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForPopupShown(), ClearWebUIText(), InputWebUIText("example text"),
      WaitForOmniboxFocus(true), SelectWebUIInputRange(3, 3),
      OpenAndActivateSecondBrowserWindow(), WaitForVisibleOmniboxUnfocused(),
      // Reactivate the original browser window.
      ReactivateBrowserWindow(), WaitForPopupShown(),
      WaitForWebUIInputValue("example text"), WaitForOmniboxFocus(true),
      CheckWebUIInputSelection(3, 3));
}

// Verifies that switching to another browser window dismisses the popup, and
// reactivating the original window focuses the web contents without reopening
// the popup.
// TODO(crbug.com/567944511): Replace with
// `ReactivatingWindowRestoresOmniboxFocus` once omnibox focus is restored on
// window reactivation on Windows, Linux, and ChromeOS.
#if !BUILDFLAG(IS_MAC)
// TODO(crbug.com/569788689): Re-enable this test
#if BUILDFLAG(IS_LINUX)
#define MAYBE_ReactivatingWindowFocusesWebContents \
  DISABLED_ReactivatingWindowFocusesWebContents
#else
#define MAYBE_ReactivatingWindowFocusesWebContents \
  ReactivatingWindowFocusesWebContents
#endif
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       MAYBE_ReactivatingWindowFocusesWebContents) {
  if (SkipIfHostUnboundedInLocationBar(
          "The location bar host restores omnibox focus on reactivation, as "
          "ReactivatingWindowRestoresOmniboxFocus tests.")) {
    return;
  }
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForWebUIInputValue("chrome://version"), WaitForOmniboxFocus(true),
      OpenAndActivateSecondBrowserWindow(), WaitForPopupDismissed(),
      WaitForPopupState(OmniboxPopupState::kNone),
      // Reactivate the original browser window.
      ReactivateBrowserWindow(),
      // Focus should be restored to the web contents rather than the omnibox.
      PollUntil(
          [this]() {
            auto* browser_view =
                BrowserView::GetBrowserViewForBrowser(browser());
            if (!browser_view || !browser_view->GetFocusManager()) {
              return false;
            }
            auto* focused_view =
                browser_view->GetFocusManager()->GetFocusedView();
            return focused_view &&
                   focused_view == browser_view->GetActiveContentsWebView();
          },
          "WaitForWebContentsFocused"),
      // The popup must stay closed and unfocused.
      CheckPopupState(OmniboxPopupState::kNone), CheckOmniboxFocus(false));
}
#endif  // !BUILDFLAG(IS_MAC)

// Verifies that reactivating a browser window with an unfocused draft keeps the
// draft visible without stealing focus back to the omnibox.
// TODO(crbug.com/569788689): Re-enable this test
#if BUILDFLAG(IS_LINUX)
#define MAYBE_ReactivatingWindowWithUnfocusedDraftDoesNotStealFocus \
  DISABLED_ReactivatingWindowWithUnfocusedDraftDoesNotStealFocus
#else
#define MAYBE_ReactivatingWindowWithUnfocusedDraftDoesNotStealFocus \
  ReactivatingWindowWithUnfocusedDraftDoesNotStealFocus
#endif
IN_PROC_BROWSER_TEST_P(
    FullWebUIOmniboxInteractiveTest,
    MAYBE_ReactivatingWindowWithUnfocusedDraftDoesNotStealFocus) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForPopupShown(), ClearWebUIText(), InputWebUIText("example text"),
      // Blur the omnibox by clicking the webpage body.
      ClickWebPageBody(kTab1),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      WaitForPopupShown(), WaitForVisibleOmniboxUnfocused(),
      // Deactivate the browser window by activating a second browser window.
      OpenAndActivateSecondBrowserWindow(),
      // Reactivate the original browser window.
      ReactivateBrowserWindow(),
      // Omnibox draft should remain visible, but must remain unfocused. Focus
      // must not be stolen back from the webpage.
      WaitForPopupShown(), WaitForWebUIInputValue("example text"),
      CheckVisibleOmniboxUnfocused());
}

// Verifies that reactivating the popup widget directly restores omnibox focus.
// Enabled only on macOS, the only platform that restores native activation
// directly to the popup's child window.
#if BUILDFLAG(IS_MAC)
#define MAYBE_ReactivatingPopupWidgetRestoresOmniboxFocus \
  ReactivatingPopupWidgetRestoresOmniboxFocus
#else
#define MAYBE_ReactivatingPopupWidgetRestoresOmniboxFocus \
  DISABLED_ReactivatingPopupWidgetRestoresOmniboxFocus
#endif
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       MAYBE_ReactivatingPopupWidgetRestoresOmniboxFocus) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForPopupShown(), ClearWebUIText(), InputWebUIText("example text"),
      WaitForOmniboxFocus(true), CheckWebUIInputSelection(12, 12),
      OpenAndActivateSecondBrowserWindow(), WaitForVisibleOmniboxUnfocused(),
      // Reactivate directly via the popup widget.
      ReactivatePopupWidget(), WaitForPopupShown(),
      WaitForWebUIInputValue("example text"), WaitForOmniboxFocus(true),
      CheckWebUIInputSelection(12, 12));
}

// Verifies that clicking the tab strip of an inactive browser window with an
// uncommitted draft activates the window and restores omnibox focus.
// Disabled on Linux because Xvfb has no window manager, so clicks don't
// activate windows.
// TODO(crbug.com/552482504): Fix this test on Windows.
// TODO(crbug.com/567944511): Fix this test on ChromeOS, where clicking the tab
// strip of the reactivated window doesn't restore omnibox focus.
// TODO(crbug.com/569045384): Fix this test on Mac.
IN_PROC_BROWSER_TEST_P(
    FullWebUIOmniboxInteractiveTest,
    DISABLED_ClickInactiveWindowWithDraftRestoresOmniboxFocus) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForPopupShown(), ClearWebUIText(), InputWebUIText("example text"),
      WaitForWebUIInputValue("example text"), WaitForOmniboxFocus(true),
      OpenAndActivateSecondBrowserWindow(), WaitForVisibleOmniboxUnfocused(),
      // Click the tab strip area of the inactive first window to activate it.
      // Wait on polled state first, since the popup widget can be replaced
      // while the window reactivates.
      ClickTabStrip(), WaitForOmniboxFocus(true),
      WaitForWebUIInputValue("example text"), WaitForPopupShown());
}

#if BUILDFLAG(IS_MAC)
// Verifies that a window deactivated while a tab switch restores omnibox focus
// (e.g. when a tab is dragged out of it) doesn't take activation back, and that
// reactivating it restores omnibox focus. Only macOS Views doesn't activate
// windows on focus changes.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       WindowSwitchDuringTabSwitchDoesNotStealActivation) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForOmniboxFocus(true), OpenAndActivateSecondBrowserWindow(),
      WaitForPopupDismissed(), ReactivateBrowserWindow(), WaitForPopupActive(),
      AddInstrumentedTab(kTab2, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab2), WaitForPopupDismissed(),
      PollUntil([this]() { return IsBrowserOrPopupActive(browser()); },
                "WaitForBrowserActive"),
      // Activate the second window before the popup's deferred focus request
      // for tab 1 runs.
      Do([this]() {
        browser()->tab_strip_model()->ActivateTabAt(1);
        BrowserView::GetBrowserViewForBrowser(second_browser_)->Activate();
      }),
      WaitForPopupTransitionLockout(),
      CheckResult([this]() { return IsBrowserOrPopupActive(second_browser_); },
                  true, "SecondBrowserStaysActive"),
      WaitForPopupDismissed(), ReactivateBrowserWindow(), WaitForPopupActive(),
      WaitForOmniboxFocus(true));
}

// Verifies that a single click on the web page blurs the omnibox in fullscreen
// and after leaving fullscreen with the omnibox focused. Only macOS moves the
// location bar into an overlay widget in fullscreen.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ClickWebPageInFullscreenDismissesPopup) {
  // TODO(crbug.com/597893552): Run for the location bar host once leaving
  // fullscreen keeps the omnibox focused.
  if (SkipIfHostUnboundedInLocationBar(
          "Leaving fullscreen drops omnibox focus with the location bar "
          "host.")) {
    return;
  }
  RunTestSequence(
      WaitForBrowserActive(),
      AddInstrumentedTab(kTab1, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab1),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForPopupTransitionLockout(),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_L,
                   ui::EF_PLATFORM_ACCELERATOR),
      WaitForPopupReady(), WaitForPopupActive(), ClickWebPageBody(kTab1),
      WaitForPopupDismissed(), WaitForPopupTransitionLockout(),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_L,
                   ui::EF_PLATFORM_ACCELERATOR),
      WaitForPopupActive(),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForPopupActive(), ClickWebPageBody(kTab1), WaitForPopupDismissed());
}

// Verifies that the browser window keeps painting as active while key status
// moves between it and the popup, which AppKit does in two steps, and that it
// still paints as inactive once another window is activated. See
// crbug.com/580059964.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       BrowserPaintsAsActiveAcrossPopupActivation) {
  RunTestSequence(
      FocusOmniboxOnInitialNtp(kTab1), WaitForPopupActive(),
      StartRecordingBrowserPaintAsActive(),
      // The browser window takes key status from the popup.
      ClickTabStrip(), WaitForOmniboxFocus(true),
      // The popup takes key status from the browser window.
      UninstrumentWebContents(kPopupWebView),
      OpenNtpAndWaitForPopupReady(kTab2), WaitForPopupActive(),
      // Hiding the popup hands key status back to the browser window.
      ClickWebPageBody(kTab2), WaitForPopupDismissed(),
      StopRecordingBrowserPaintAsActive(), OpenAndActivateSecondBrowserWindow(),
      PollUntil([this]() { return !GetBrowserWidget()->ShouldPaintAsActive(); },
                "WaitForBrowserPaintsAsInactive"));
}

// Verifies that the browser window paints as active while the popup is key in
// fullscreen, where the popup's parent is the toolbar overlay.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       BrowserPaintsAsActiveWithPopupFocusedInFullscreen) {
  RunTestSequence(
      WaitForBrowserActive(),
      AddInstrumentedTab(kTab1, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab1),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForPopupTransitionLockout(), StartRecordingBrowserPaintAsActive(),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_L,
                   ui::EF_PLATFORM_ACCELERATOR),
      WaitForPopupReady(), WaitForPopupActive(),
      CheckResult(
          [this]() { return GetBrowserWidget()->ShouldPaintAsActive(); }, true,
          "CheckBrowserPaintsAsActive"),
      ClickWebPageBody(kTab1), WaitForPopupDismissed(),
      StopRecordingBrowserPaintAsActive(),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }));
}

// Verifies that, with "Always Show Toolbar in Full Screen" turned off, the
// toolbar hides after the omnibox is blurred with a draft, closing the popup
// but keeping the draft, and that refocusing the omnibox reveals both again.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       BlurWithDraftInFullscreenLetsToolbarAutohide) {
  if (SkipIfHostUnboundedInLocationBar(
          "Only the popup widget closes when the fullscreen toolbar hides (see "
          "`OmniboxPopupFullPresenter::OnImmersiveRevealEnded()`). The "
          "location bar host's content hides with the toolbar.")) {
    return;
  }
  // The test profile is discarded afterwards, so the pref isn't restored.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowFullscreenToolbar,
                                                  false);
  ImmersiveModeController* immersive_controller =
      ImmersiveModeController::From(browser());
  RunTestSequence(
      WaitForBrowserActive(),
      AddInstrumentedTab(kTab1, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab1),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForPopupTransitionLockout(),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_L,
                   ui::EF_PLATFORM_ACCELERATOR),
      WaitForPopupReady(), WaitForPopupActive(), InputWebUIText("test draft"),
      WaitForWebUIInputValue("test draft"), ClickWebPageBody(kTab1),
      PollUntil(
          [immersive_controller]() {
            return !immersive_controller->IsRevealed();
          },
          "WaitForToolbarHidden"),
      WaitForPopupState(OmniboxPopupState::kNone), WaitForPopupDismissed(),
      CheckUserInputInProgress(true),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_L,
                   ui::EF_PLATFORM_ACCELERATOR),
      WaitForPopupActive(), WaitForWebUIInputValue("test draft"),
      PollUntil(
          [immersive_controller]() {
            return immersive_controller->IsRevealed();
          },
          "WaitForToolbarRevealed"));
}

// Verifies that, with "Always Show Toolbar in Full Screen" turned off, a popup
// kept open for a draft while the toolbar is revealed (e.g. by hovering the top
// of the screen) closes when the toolbar hides, keeping the draft, and that
// refocusing the omnibox reopens it.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       DraftPopupClosesWhenFullscreenToolbarHides) {
  if (SkipIfHostUnboundedInLocationBar(
          "Only the popup widget closes when the fullscreen toolbar hides (see "
          "`OmniboxPopupFullPresenter::OnImmersiveRevealEnded()`). The "
          "location bar host's content hides with the toolbar.")) {
    return;
  }
  // The test profile is discarded afterwards, so the pref isn't restored.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowFullscreenToolbar,
                                                  false);
  ImmersiveModeController* immersive_controller =
      ImmersiveModeController::From(browser());
  std::unique_ptr<ImmersiveRevealedLock> revealed_lock;
  RunTestSequence(
      WaitForBrowserActive(),
      AddInstrumentedTab(kTab1, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab1),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForPopupTransitionLockout(), Do([&]() {
        revealed_lock = immersive_controller->GetRevealedLock(
            ImmersiveModeController::ANIMATE_REVEAL_NO);
      }),
      PollUntil(
          [immersive_controller]() {
            return immersive_controller->IsRevealed();
          },
          "WaitForToolbarRevealed"),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_L,
                   ui::EF_PLATFORM_ACCELERATOR),
      WaitForPopupReady(), WaitForPopupActive(), InputWebUIText("test draft"),
      WaitForWebUIInputValue("test draft"), ClickWebPageBody(kTab1),
      WaitForVisibleOmniboxUnfocused(),
      CheckPopupState(OmniboxPopupState::kFull),
      Do([&]() { revealed_lock.reset(); }),
      PollUntil(
          [immersive_controller]() {
            return !immersive_controller->IsRevealed();
          },
          "WaitForToolbarHidden"),
      WaitForPopupState(OmniboxPopupState::kNone), WaitForPopupDismissed(),
      CheckUserInputInProgress(true), WaitForOmniboxText(u"test draft"),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_L,
                   ui::EF_PLATFORM_ACCELERATOR),
      WaitForPopupActive(), CheckPopupState(OmniboxPopupState::kFull),
      WaitForWebUIInputValue("test draft"));
}

// Verifies that, with "Always Show Toolbar in Full Screen" turned off, if the
// toolbar finishes hiding while the omnibox still has focus, blurring the
// omnibox closes the popup kept open for the draft, so the next reveal shows
// the location bar instead of the popup.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       BlurAfterFullscreenToolbarHidesClosesDraftPopup) {
  if (SkipIfHostUnboundedInLocationBar(
          "Only the popup widget closes when the fullscreen toolbar hides (see "
          "`OmniboxPopupFullPresenter::OnImmersiveRevealEnded()`). The "
          "location bar host's content hides with the toolbar.")) {
    return;
  }
  // The test profile is discarded afterwards, so the pref isn't restored.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowFullscreenToolbar,
                                                  false);
  auto* immersive_controller = static_cast<ImmersiveModeControllerMac*>(
      ImmersiveModeController::From(browser()));
  RunTestSequence(
      WaitForBrowserActive(),
      AddInstrumentedTab(kTab1, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab1),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForPopupTransitionLockout(),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_L,
                   ui::EF_PLATFORM_ACCELERATOR),
      WaitForPopupReady(), WaitForPopupActive(), InputWebUIText("test draft"),
      WaitForWebUIInputValue("test draft"),
      // The toolbar finishes hiding before the blur reaches the omnibox.
      Do([immersive_controller]() {
        immersive_controller->OnImmersiveModeToolbarRevealChanged(false);
      }),
      CheckPopupState(OmniboxPopupState::kFull), ClickWebPageBody(kTab1),
      WaitForPopupState(OmniboxPopupState::kNone), WaitForPopupDismissed(),
      CheckUserInputInProgress(true));
}

// Verifies that, in fullscreen, another browser window taking activation blurs
// the omnibox but leaves the popup open, unfocused, even without a draft, and
// that reactivating the window restores omnibox focus. Windowed, the popup
// closes: see `ReactivatingWindowRestoresOmniboxFocus`. Closing it in
// fullscreen makes AppKit make the fullscreen window key again, which takes
// two displays to show, so this checks the popup's state instead.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       WindowBlurInFullscreenKeepsPopupOpen) {
  if (SkipIfHostUnboundedInLocationBar(
          "Only the popup widget stays open on a window blur in fullscreen, "
          "since closing it makes AppKit re-key the fullscreen window. The "
          "location bar host closes as when windowed.")) {
    return;
  }
  RunTestSequence(
      WaitForBrowserActive(),
      AddInstrumentedTab(kTab1, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab1),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForPopupTransitionLockout(),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_L,
                   ui::EF_PLATFORM_ACCELERATOR),
      WaitForPopupReady(), WaitForPopupActive(),
      OpenAndActivateSecondBrowserWindow(), WaitForVisibleOmniboxUnfocused(),
      CheckPopupState(OmniboxPopupState::kFull),
      CheckUserInputInProgress(false), WaitForPopupTransitionLockout(),
      CheckResult([this]() { return IsBrowserOrPopupActive(second_browser_); },
                  true, "SecondBrowserStaysActive"),
      ReactivateBrowserWindow(), WaitForPopupActive(),
      WaitForOmniboxFocus(true));
}

// Verifies that, in fullscreen, a bubble anchored to the browser window taking
// activation still dismisses the popup, as when windowed (see
// `BubbleActivationDismissesPopup`). Only activation leaving the browser
// window keeps the popup open.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       BubbleActivationInFullscreenDismissesPopup) {
  // The bubble delegate must outlive the bubble widget, so declare it first.
  std::unique_ptr<views::BubbleDialogDelegate> bubble_delegate;
  std::unique_ptr<views::Widget> bubble_widget;

  RunTestSequence(
      WaitForBrowserActive(),
      AddInstrumentedTab(kTab1, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab1),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForPopupTransitionLockout(),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_L,
                   ui::EF_PLATFORM_ACCELERATOR),
      WaitForPopupReady(), WaitForPopupActive(),
      Do([&]() { ShowTestBubble(bubble_delegate, bubble_widget); }),
      PollUntil([&]() { return bubble_widget && bubble_widget->IsActive(); },
                "WaitForBubbleActive"),
      WaitForPopupDismissed(), CheckPopupState(OmniboxPopupState::kNone),
      CheckResult([&]() { return bubble_widget->IsActive(); }, true,
                  "BubbleStillActive"));
}

// Verifies that, with "Always Show Toolbar in Full Screen" turned off, a popup
// left open when another browser window took activation stays open while the
// toolbar is hidden, and when it hides again. In the active window, the
// toolbar hiding closes the popup: see
// `BlurAfterFullscreenToolbarHidesClosesDraftPopup` and
// `DraftPopupClosesWhenFullscreenToolbarHides`.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       WindowBlurInFullscreenKeepsPopupOpenWhenToolbarHides) {
  if (SkipIfHostUnboundedInLocationBar(
          "Only the popup widget stays open on a window blur in fullscreen, "
          "since closing it makes AppKit re-key the fullscreen window. The "
          "location bar host closes as when windowed.")) {
    return;
  }
  // The test profile is discarded afterwards, so the pref isn't restored.
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowFullscreenToolbar,
                                                  false);
  auto* immersive_controller = static_cast<ImmersiveModeControllerMac*>(
      ImmersiveModeController::From(browser()));
  RunTestSequence(
      WaitForBrowserActive(),
      AddInstrumentedTab(kTab1, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab1),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForPopupTransitionLockout(),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_L,
                   ui::EF_PLATFORM_ACCELERATOR),
      WaitForPopupReady(), WaitForPopupActive(),
      // The toolbar finishes hiding before the blur reaches the omnibox.
      Do([immersive_controller]() {
        immersive_controller->OnImmersiveModeToolbarRevealChanged(false);
      }),
      CheckPopupState(OmniboxPopupState::kFull),
      OpenAndActivateSecondBrowserWindow(), WaitForVisibleOmniboxUnfocused(),
      CheckPopupState(OmniboxPopupState::kFull),
      // The toolbar is revealed, e.g. by the pointer, and hides again.
      Do([immersive_controller]() {
        immersive_controller->OnImmersiveModeToolbarRevealChanged(true);
        immersive_controller->OnImmersiveModeToolbarRevealChanged(false);
        EXPECT_TRUE(immersive_controller->IsEnabled());
        EXPECT_FALSE(immersive_controller->IsRevealed());
      }),
      CheckPopupState(OmniboxPopupState::kFull));
}

// Verifies that leaving fullscreen closes a popup kept open for a draft typed
// in fullscreen, keeping the draft, and reopens it unfocused once the
// transition completes.
// TODO(crbug.com/585293340): Flaky on Mac.
IN_PROC_BROWSER_TEST_P(
    FullWebUIOmniboxInteractiveTest,
    DISABLED_ExitingFullscreenHidesDraftPopupTypedInFullscreen) {
  if (IsWebUIToolbarEnabled()) {
    GTEST_SKIP()
        << "TODO(crbug.com/577150359): With the WebUI toolbar, the popup "
           "isn't closed in fullscreen or reopened after.";
  }
  bool saw_close = false;
  base::CallbackListSubscription subscription;
  auto* const popup_state_manager =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->GetLocationBarView()
          ->GetOmniboxController()
          ->popup_state_manager();
  RunTestSequence(
      WaitForBrowserActive(),
      AddInstrumentedTab(kTab1, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab1),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForPopupTransitionLockout(),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_L,
                   ui::EF_PLATFORM_ACCELERATOR),
      WaitForPopupReady(), WaitForPopupActive(), InputWebUIText("test draft"),
      WaitForWebUIInputValue("test draft"), ClickWebPageBody(kTab1),
      WaitForVisibleOmniboxUnfocused(),
      CheckPopupState(OmniboxPopupState::kFull), Do([&]() {
        subscription = popup_state_manager->AddPopupStateChangedCallback(
            base::BindLambdaForTesting(
                [&](OmniboxPopupState old_state, OmniboxPopupState new_state) {
                  if (new_state == OmniboxPopupState::kNone) {
                    saw_close = true;
                  }
                }));
      }),
      UninstrumentWebContents(kPopupWebView),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      CheckResult([&]() { return saw_close; }, true,
                  "PopupClosedExitingFullscreen"),
      WaitForPopupState(OmniboxPopupState::kFull),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      WaitForWebUIInputValue("test draft"), WaitForVisibleOmniboxUnfocused());
}

// Verifies that focusing the omnibox while the browser window is off the active
// Space, as when a new window enters a fullscreen Space before macOS switches
// to it, opens a popup that is attached once the Space becomes active, and that
// it then becomes key and takes key presses. See crbug.com/584370453.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       DeferredAttachActivatesColdPopup) {
  if (SkipIfHostUnboundedInLocationBar(
          "Tests the popup widget's deferred attachment. The location bar "
          "host lives in the browser window and doesn't defer showing.")) {
    return;
  }
  std::optional<ScopedSimulateInactiveSpace> inactive_space;
  RunTestSequence(
      WaitForBrowserActive(),
      AddInstrumentedTab(kTab1, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab1), WaitForPopupTransitionLockout(),
      Do([&]() { inactive_space.emplace(GetBrowserWidget()); }),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_L,
                   ui::EF_PLATFORM_ACCELERATOR),
      WaitForEditModelFocus(true), WaitForPopupState(OmniboxPopupState::kFull),
      WaitForPopupTransitionLockout(),
      // The popup is open but waits to be attached, so it isn't visible yet.
      CheckResult(
          [this]() {
            views::Widget* popup = GetPopupWidget(browser());
            return popup && !popup->IsVisible() &&
                   !IsOmniboxPopupAttachedForTesting(popup) &&
                   !popup->IsActive();
          },
          true, "CheckPopupWaitingForAttachment"),
      Do([&]() { inactive_space.reset(); }), WaitForPopupReady(),
      WaitForPopupActive(), WaitForOmniboxFocus(true), ClearWebUIText(),
      TypeWebUITextWithKeyPresses("typed"),
      InAnyContext(WaitForWebUIInputValue("typed")));
}

// Verifies that blurring the omnibox with a draft while its popup waits to be
// attached, because the browser window is off the active Space, attaches the
// popup to show the draft once the Space becomes active, without making it key.
// See crbug.com/584370453.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       BlurWithDraftBeforeDeferredAttachKeepsPopupInactive) {
  if (SkipIfHostUnboundedInLocationBar(
          "Tests the popup widget's deferred attachment. The location bar "
          "host lives in the browser window and doesn't defer showing.")) {
    return;
  }
  std::optional<ScopedSimulateInactiveSpace> inactive_space;
  RunTestSequence(
      WaitForBrowserActive(),
      AddInstrumentedTab(kTab1, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab1), WaitForPopupTransitionLockout(),
      Do([&]() { inactive_space.emplace(GetBrowserWidget()); }),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_L,
                   ui::EF_PLATFORM_ACCELERATOR),
      WaitForEditModelFocus(true), WaitForPopupState(OmniboxPopupState::kFull),
      Do([this]() {
        GetOmniboxControllerForTest()->edit_model()->SetUserText(u"test draft");
      }),
      WaitForPopupTransitionLockout(),
      // Blur by clicking the page while the popup still waits to be attached.
      ClickWebPageBody(kTab1), WaitForEditModelFocus(false),
      CheckPopupState(OmniboxPopupState::kFull),
      Do([&]() { inactive_space.reset(); }),
      PollUntil(
          [this]() {
            views::Widget* popup = GetPopupWidget(browser());
            return popup && popup->IsVisible() &&
                   IsOmniboxPopupAttachedForTesting(popup);
          },
          "WaitForPopupAttachedAndVisible"),
      WaitForPopupTransitionLockout(),
      CheckResult(
          [this]() {
            views::Widget* popup = GetPopupWidget(browser());
            return popup && popup->IsVisible() && !popup->IsActive();
          },
          true, "CheckPopupVisibleAndInactive"),
      CheckResult([this]() { return GetBrowserWidget()->IsActive(); }, true,
                  "CheckBrowserWindowActive"),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      CheckVisibleOmniboxUnfocused(),
      CheckPopupState(OmniboxPopupState::kFull));
}

// Verifies that reopening a closed popup for an unfocused draft while the
// browser window is off the active Space waits for the Space to become active,
// then shows the popup attached to the browser window, without making it key.
// See b/586993519.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ReshowWithDraftWaitsForActiveSpace) {
  if (SkipIfHostUnboundedInLocationBar(
          "Tests the popup widget's deferred attachment. The location bar "
          "host lives in the browser window and doesn't defer showing.")) {
    return;
  }
  std::optional<ScopedSimulateInactiveSpace> inactive_space;
  auto reshow_popup = [this]() {
    BrowserView::GetBrowserViewForBrowser(browser())
        ->GetLocationBar()
        ->GetOmniboxPopupView()
        ->ReshowPopup();
  };
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("test draft"), WaitForWebUIInputValue("test draft"),
      ClickWebPageBody(kTab1), WaitForVisibleOmniboxUnfocused(),
      CheckPopupState(OmniboxPopupState::kFull),
      UninstrumentWebContents(kPopupWebView),
      // Close the popup as a fullscreen transition does, keeping the draft.
      Do([this]() {
        GetOmniboxControllerForTest()->popup_state_manager()->SetPopupState(
            OmniboxPopupState::kNone);
      }),
      WaitForPopupTransitionLockout(), CheckUserInputInProgress(true),
      Do([&]() {
        inactive_space.emplace(GetBrowserWidget());
        NotifyActiveSpaceChangedForTesting();
      }),
      CheckResult([this]() { return GetBrowserWidget()->IsVisibleOnScreen(); },
                  false, "CheckBrowserWindowOffScreen"),
      Do(reshow_popup), CheckPopupState(OmniboxPopupState::kNone),
      Do([&]() { inactive_space.reset(); }),
      WaitForPopupState(OmniboxPopupState::kFull),
      PollUntil(
          [this]() {
            views::Widget* popup = GetPopupWidget(browser());
            return popup && popup->IsVisible() &&
                   IsOmniboxPopupAttachedForTesting(popup);
          },
          "WaitForPopupAttachedAndVisible"),
      WaitForPopupTransitionLockout(),
      CheckResult(
          [this]() {
            views::Widget* popup = GetPopupWidget(browser());
            return popup && popup->IsVisible() && !popup->IsActive();
          },
          true, "CheckPopupVisibleAndInactive"),
      CheckResult([this]() { return GetBrowserWidget()->IsActive(); }, true,
                  "CheckBrowserWindowActive"),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      InAnyContext(WaitForWebUIInputValue("test draft")),
      CheckVisibleOmniboxUnfocused());
}
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_CHROMEOS)
// Verifies that Alt+Tab switches windows while the omnibox is focused. The
// popup widget then holds activation for the browser window, and Ash must
// still treat the browser window as the one Alt+Tab leaves.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       AltTabWhileFocusedSwitchesWindows) {
  RunTestSequence(
      OpenAndActivateSecondBrowserWindow(),
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForPopupActive(), Do([this]() {
        ui::test::EventGenerator generator(
            BrowserView::GetBrowserViewForBrowser(browser())
                ->GetNativeWindow()
                ->GetRootWindow());
        // Views uses VKEY_MENU for both Alt keys.
        generator.PressKey(ui::VKEY_MENU, ui::EF_NONE);
        generator.PressAndReleaseKey(ui::VKEY_TAB, ui::EF_ALT_DOWN);
        generator.ReleaseKey(ui::VKEY_MENU, ui::EF_NONE);
      }),
      PollUntil([this]() { return IsBrowserOrPopupActive(second_browser_); },
                "WaitForSecondBrowserActive"),
      WaitForPopupDismissed(),
      CheckResult([this]() { return IsBrowserOrPopupActive(second_browser_); },
                  true, "SecondBrowserStaysActive"));
}

// Verifies that the popup stays over the location bar as the immersive reveal
// slides top chrome out and back in.
// TODO(crbug.com/587117044): Flaky/failing on ChromeOS with WebUIToolbarEnabled
// due to WaitForPopupAlignedAfterHide timing out.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       DISABLED_PopupFollowsLocationBarDuringImmersiveReveal) {
  // The popup widget's offset from the location bar, if the popup is open.
  auto get_popup_offset = [this]() -> std::optional<gfx::Vector2d> {
    views::Widget* popup_widget = GetPopupWidget(browser());
    if (!popup_widget || !popup_widget->IsVisible()) {
      return std::nullopt;
    }
    const gfx::Point location_bar_origin =
        BrowserView::GetBrowserViewForBrowser(browser())
            ->GetLocationBar()
            ->BoundsInScreen()
            .origin();
    return popup_widget->GetWindowBoundsInScreen().origin() -
           location_bar_origin;
  };
  std::optional<gfx::Vector2d> initial_offset;
  auto is_aligned = [&]() { return get_popup_offset() == initial_offset; };
  auto is_revealed = [this]() {
    return ImmersiveModeController::From(browser())->IsRevealed();
  };
  // `IsRevealed()` is true as soon as the reveal starts, so also wait for top
  // chrome to finish sliding in, i.e. for the location bar to stop moving.
  std::optional<int> location_bar_y;
  auto location_bar_settled = [&]() {
    const int y = BrowserView::GetBrowserViewForBrowser(browser())
                      ->GetLocationBar()
                      ->BoundsInScreen()
                      .y();
    const bool settled = location_bar_y == y;
    location_bar_y = y;
    return settled;
  };
  auto reveal = [&]() {
    return ImmersiveModeController::From(browser())->GetRevealedLock(
        ImmersiveModeController::ANIMATE_REVEAL_YES);
  };
  std::unique_ptr<ImmersiveRevealedLock> revealed_lock;
  RunTestSequence(
      FocusOmniboxOnInitialNtp(kTab1), WaitForPopupActive(),
      Do([&]() { initial_offset = get_popup_offset(); }),
      CheckResult([&]() { return initial_offset.has_value(); }, true,
                  "HasInitialOffset"),
      ClickWebPageBody(kTab1), WaitForPopupDismissed(),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForImmersiveTopChromeHidden(), WaitForPopupTransitionLockout(),
      // Reveal top chrome and leave a popup open for an unfocused draft.
      Do([&]() { revealed_lock = reveal(); }),
      PollUntil(is_revealed, "WaitForTopChromeRevealed"),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_L,
                   ui::EF_PLATFORM_ACCELERATOR),
      WaitForPopupActive(), InputWebUIText("test draft"),
      WaitForWebUIInputValue("test draft"), ClickWebPageBody(kTab1),
      WaitForVisibleOmniboxUnfocused(),
      CheckPopupState(OmniboxPopupState::kFull),
      // Slide top chrome out, then back in, with the popup open.
      Do([&]() { revealed_lock.reset(); }), WaitForImmersiveTopChromeHidden(),
      PollUntil(is_aligned, "WaitForPopupAlignedAfterHide"),
      CheckPopupState(OmniboxPopupState::kFull), Do([&]() {
        location_bar_y.reset();
        revealed_lock = reveal();
      }),
      PollUntil(is_revealed, "WaitForTopChromeRevealedAgain"),
      PollUntil(location_bar_settled, "WaitForLocationBarSettled"),
      PollUntil(is_aligned, "WaitForPopupAlignedAfterReveal"),
      CheckPopupState(OmniboxPopupState::kFull));
}

// Verifies that in immersive fullscreen, the expanded vertical tab strip
// doesn't clip a collapsed popup. Top chrome then sits in an overlay above the
// strip, so clipping would show the location bar beneath instead of the strip.
// See crbug.com/585588827.
IN_PROC_BROWSER_TEST_P(
    FullWebUIOmniboxInteractiveTest,
    ExpandedVerticalTabsDoNotClipPopupInImmersiveFullscreen) {
  if (SkipIfHostUnboundedInLocationBar(
          "Tests the popup widget's clip, and the unbounded location bar host "
          "has no popup widget.")) {
    return;
  }
  std::unique_ptr<ImmersiveRevealedLock> revealed_lock;
  auto get_strip = [this]() {
    return BrowserElementsViews::From(browser())->RetrieveView(
        kVerticalTabStripRegionRetrievalId);
  };
  RunTestSequence(
      EnableVerticalTabs(),
      CheckResult(
          [this]() {
            return tabs::VerticalTabStripStateController::From(browser())
                ->IsCollapsed();
          },
          false, "CheckStripExpanded"),
      FocusOmniboxOnInitialNtp(kTab1), WaitForPopupActive(),
      InputWebUIText("test draft"), WaitForWebUIInputValue("test draft"),
      // Entering fullscreen blurs the omnibox and keeps a collapsed popup open
      // for the draft while top chrome moves into the immersive overlay.
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForVisibleOmniboxUnfocused(),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      WaitForImmersiveTopChromeHidden(), Do([&]() {
        revealed_lock =
            ImmersiveModeController::From(browser())->GetRevealedLock(
                ImmersiveModeController::ANIMATE_REVEAL_NO);
      }),
      PollUntil(
          [this]() {
            return ImmersiveModeController::From(browser())->IsRevealed();
          },
          "WaitForTopChromeRevealed"),
      // The strip lies under the revealed location bar and the popup.
      PollUntil(
          [this, get_strip]() {
            views::Widget* popup_widget = GetPopupWidget(browser());
            views::View* strip = get_strip();
            return popup_widget && popup_widget->IsVisible() && strip &&
                   strip->IsDrawn() &&
                   strip->GetBoundsInScreen().Intersects(
                       popup_widget->GetWindowBoundsInScreen());
          },
          "WaitForStripUnderPopup"),
      CheckPopupState(OmniboxPopupState::kFull),
      Do([this]() { RunScheduledLayouts(); }),
      CheckResult(
          [this]() {
            return GetPopupWidget(browser())->GetLayer()->clip_rect();
          },
          gfx::Rect(), "CheckPopupUnclipped"));
}

IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FullscreenBlursFocusedOmnibox) {
  RunTestSequence(
      FocusOmniboxOnInitialNtp(kTab1), WaitForPopupActive(),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForPopupDismissed(), WaitForOmniboxFocus(false),
      WaitForImmersiveTopChromeHidden());
}

IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FullscreenKeyBlursFocusedOmnibox) {
  RunTestSequence(
      FocusOmniboxOnInitialNtp(kTab1), WaitForPopupActive(), Do([this]() {
        ui::test::EventGenerator generator(
            BrowserView::GetBrowserViewForBrowser(browser())
                ->GetNativeWindow()
                ->GetRootWindow());
        generator.PressAndReleaseKey(ui::VKEY_ZOOM, ui::EF_NONE);
      }),
      PollUntil([this]() { return browser()->GetWindow()->IsFullscreen(); },
                "WaitForFullscreen"),
      WaitForPopupDismissed(), WaitForOmniboxFocus(false),
      WaitForImmersiveTopChromeHidden());
}

// Verifies that clicking the app menu's full screen button with the omnibox
// focused on the NTP blurs the omnibox, so that immersive fullscreen hides top
// chrome instead of keeping it revealed for the focused popup. See
// crbug.com/581620681.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FullscreenFromAppMenuBlursFocusedOmnibox) {
  static constexpr char kFullscreenButton[] = "FullscreenButton";
  const std::u16string fullscreen_tooltip =
      l10n_util::GetStringUTF16(IDS_ACCNAME_FULLSCREEN);
  const ui::ElementContext browser_context =
      BrowserView::GetBrowserViewForBrowser(browser())->GetElementContext();
  RunTestSequence(
      FocusOmniboxOnInitialNtp(kTab1), WaitForPopupActive(),
      InContext(browser_context, MoveMouseTo(kToolbarAppMenuButtonElementId)),
      InPopupContext(ClickMouse()),
      InAnyContext(WaitForShow(AppMenuModel::kMoreToolsMenuItem)),
      // The full screen button in the menu's zoom row has no element
      // identifier, so find it among the menu's views by its tooltip.
      InAnyContext(NameViewRelative(
          AppMenuModel::kMoreToolsMenuItem, kFullscreenButton,
          [fullscreen_tooltip](views::View* menu_item) -> views::View* {
            return FindButtonByTooltip(menu_item->GetWidget()->GetRootView(),
                                       fullscreen_tooltip);
          })),
      InAnyContext(Steps(ScrollIntoView(kFullscreenButton),
                         MoveMouseTo(kFullscreenButton), ClickMouse())),
      PollUntil([this]() { return browser()->GetWindow()->IsFullscreen(); },
                "WaitForFullscreen"),
      InAnyContext(WaitForHide(AppMenuModel::kMoreToolsMenuItem)),
      WaitForPopupDismissed(), WaitForOmniboxFocus(false),
      WaitForImmersiveTopChromeHidden());
}

IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FullscreenBlursOmniboxAndKeepsDraftPopup) {
  RunTestSequence(
      FocusOmniboxOnInitialNtp(kTab1), WaitForPopupActive(),
      InputWebUIText("test draft"), WaitForWebUIInputValue("test draft"),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForVisibleOmniboxUnfocused(),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      CheckPopupState(OmniboxPopupState::kFull), CheckUserInputInProgress(true),
      WaitForWebUIInputValue("test draft"), WaitForImmersiveTopChromeHidden());
}

IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FullscreenAfterNewTabKeepsPopupClosed) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForPopupActive(), AddInstrumentedTab(kTab2, GURL("about:blank")),
      WaitForWebContentsReady(kTab2),
      WaitForPopupState(OmniboxPopupState::kFull), WaitForOmniboxFocus(true),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForPopupState(OmniboxPopupState::kNone),
      WaitForPopupTransitionLockout(),
      CheckPopupState(OmniboxPopupState::kNone), WaitForOmniboxFocus(false));
}

// Verifies that tapping the app menu button with the omnibox focused opens the
// app menu. Aura activates the browser window when the touch begins, which
// restores focus to the location bar and requests focus for the popup, but the
// menu only opens when the touch is released. Activating the popup in between
// lost the tap (crbug.com/586343035).
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       TapAppMenuWithFocusedOmniboxOpensMenu) {
  if (IsWebUIToolbarEnabled()) {
    // A touch on the WebUI toolbar goes to its page and doesn't activate the
    // browser window, so it doesn't race with the popup's focus request.
    GTEST_SKIP() << "Needs the Views app menu button.";
  }
  RunTestSequence(
      FocusOmniboxOnInitialNtp(kTab1), WaitForPopupActive(), Do([this]() {
        BrowserView* browser_view =
            BrowserView::GetBrowserViewForBrowser(browser());
        views::View* app_menu_button =
            views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
                kToolbarAppMenuButtonElementId,
                browser_view->GetElementContext(), /*require_visible=*/true);
        ASSERT_TRUE(app_menu_button);
        ui::test::EventGenerator generator(
            browser_view->GetNativeWindow()->GetRootWindow());
        generator.set_current_screen_location(
            app_menu_button->GetBoundsInScreen().CenterPoint());
        generator.PressTouch();
        // The touch activated the browser window, which restored focus to the
        // location bar, which posted a focus request for the popup. Run the
        // request, which is queued ahead of the quit task. It must not
        // activate the popup while the touch is down.
        ASSERT_TRUE(browser_view->GetWidget()->IsActive());
        base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
        base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, run_loop.QuitClosure());
        run_loop.Run();
        // With the unbounded popup in the location bar, there's no separate
        // popup activation for the focus request to steal.
        if (!IsHostUnboundedInLocationBar()) {
          views::Widget* popup_widget = GetPopupWidget(browser());
          ASSERT_TRUE(popup_widget);
          EXPECT_FALSE(popup_widget->IsActive());
        }
        generator.ReleaseTouch();
      }),
      InAnyContext(WaitForShow(AppMenuModel::kMoreToolsMenuItem)),
      // Closing the menu hands focus back to the popup.
      InAnyContext(
          SendKeyPress(kBrowserViewElementId, ui::VKEY_ESCAPE, ui::EF_NONE)),
      InAnyContext(WaitForHide(AppMenuModel::kMoreToolsMenuItem)),
      WaitForPopupActive());
}

#endif  // BUILDFLAG(IS_CHROMEOS)

// Verifies that the app menu's "Find and edit" Cut and Paste reach the Full
// WebUI omnibox after a click selected all of its text. See b/587909718.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       AppMenuCutAndPasteReachFocusedOmnibox) {
  RunTestSequence(
      // Open chrome://version and click the omnibox, which selects all of it.
      WaitForBrowserActive(),
      AddInstrumentedTab(kTab1, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab1), ClickUnfocusedOmnibox(),
      WaitForPopupReady(), WaitForWebUIInputValue("chrome://version"),
      InAnyContext(CheckWebUIInputSelection(
          0, std::string_view("chrome://version").size())),
      // Cut empties the omnibox.
      ChooseFindAndEditCommand(AppMenuModel::kCutMenuItem),
      WaitForWebUIInputValue(""), WaitForPopupActive(),
      // Paste puts the cut URL back.
      ChooseFindAndEditCommand(AppMenuModel::kPasteMenuItem),
      WaitForWebUIInputValue("chrome://version/"));
}

// Verifies that while the popup is collapsed (no dropdown), it does not extend
// below the location bar, so clicking just beneath it reaches the browser
// window and dismisses the popup.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ClickBelowCollapsedPopupDismissesPopup) {
  if (SkipIfHostUnboundedInLocationBar(
          "Tests the popup widget's geometry, which the "
          "unbounded location bar host doesn't have.")) {
    return;
  }
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForWebUIInputValue("chrome://version"), CheckWebUIInputFocus(true),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      ClickJustBelowCollapsedPopup(), WaitForPopupDismissed());
}

#if defined(USE_AURA)
// Verifies that when the dropdown is expanded, clicking the popup's
// transparent bottom shadow margin (which the window targeter passes through
// to the browser window) dismisses the popup.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ClickExpandedPopupShadowMarginDismissesPopup) {
  if (SkipIfHostUnboundedInLocationBar(
          "Tests the popup widget's geometry, which the "
          "unbounded location bar host doesn't have.")) {
    return;
  }
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForWebUIInputValue("chrome://version"), CheckWebUIInputFocus(true),
      // Type the page's permanent URL so the dropdown expands with matches
      // while clicking outside still reverts and dismisses the popup.
      InputWebUIText("chrome://version"),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"),
      // Wait for the widget to grow and regain its bottom shadow margin.
      PollUntil(
          [this]() {
            views::Widget* widget = GetPopupWidget(browser());
            auto* location_bar =
                BrowserWindow::FromBrowser(browser())->GetLocationBar();
            if (!widget || !location_bar) {
              return false;
            }
            const int collapsed_widget_height =
                location_bar->BoundsInScreen().height() +
                FullWebUIOmniboxFrame::GetLocationBarAlignmentInsets()
                    .height() +
                RoundedOmniboxResultsFrame::GetShadowInsets().top();
            return widget->GetWindowBoundsInScreen().height() >
                   collapsed_widget_height;
          },
          "WaitForExpandedPopupWidgetBounds"),
      ClickPopupShadowMargin(), WaitForPopupDismissed());
}
#endif  // defined(USE_AURA)

// Verifies that a bubble anchored to the browser window taking activation
// dismisses the popup and blurs the omnibox, as with the Views omnibox, whose
// `FocusManager` blurs it when the browser window deactivates.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       BubbleActivationDismissesPopup) {
  // The bubble delegate must outlive the bubble widget, so declare it first.
  std::unique_ptr<views::BubbleDialogDelegate> bubble_delegate;
  std::unique_ptr<views::Widget> bubble_widget;

  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForOmniboxFocus(true),
      Do([&]() { ShowTestBubble(bubble_delegate, bubble_widget); }),
      PollUntil([&]() { return bubble_widget && bubble_widget->IsActive(); },
                "WaitForBubbleActive"),
      WaitForPopupDismissed(),
      // Blurring the omnibox must not take activation back from the bubble.
      CheckResult([&]() { return bubble_widget->IsActive(); }, true,
                  "BubbleStillActive"));
}

#if !BUILDFLAG(IS_MAC)
// Verifies that if the omnibox is focused while a bubble anchored to the
// browser window holds activation, e.g. on the NTP of a new profile's window
// that opens with the "Welcome!" dialog, the popup takes focus once the bubble
// closes, so that its caret shows and typing reaches it. Not on macOS, where a
// focus request can take activation from such a bubble (see
// `OmniboxPopupFullPresenter::CanTakeFocus()`).
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FocusWhileBubbleActiveIsRestoredWhenBubbleCloses) {
  // TODO(crbug.com/592611163): Unskip once focusing the omnibox in the location
  // bar leaves activation with an active bubble.
  if (SkipIfHostUnboundedInLocationBar(
          "Focusing the unbounded popup in the location bar takes "
          "activation from the bubble.")) {
    return;
  }
  // The bubble delegate must outlive the bubble widget, so declare it first.
  std::unique_ptr<views::BubbleDialogDelegate> bubble_delegate;
  std::unique_ptr<views::Widget> bubble_widget;

  RunTestSequence(
      WaitForBrowserActive(),
      AddInstrumentedTab(kTab1, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab1),
      FocusOmniboxWhileBubbleActive(bubble_delegate, bubble_widget),
      // Close the bubble, as clicking its button would.
      Do([&]() { bubble_widget->Close(); }),
      PollUntil([this]() { return IsBrowserOrPopupActive(browser()); },
                "WaitForBrowserOrPopupActive"),
      // The popup holds activation and its input has focus, so the caret shows
      // and key presses reach it.
      WaitForPopupReady(), WaitForPopupActive(),
      WaitForWebUIInputValue("chrome://version"),
      WaitForWebUIInputAllSelected(), TypeWebUITextWithKeyPresses("fork"),
      InAnyContext(WaitForWebUIInputValue("fork")));
}

// Verifies that if the omnibox is focused while a bubble holds activation, and
// then blurred with the popup closed before the bubble closes, closing the
// bubble doesn't refocus it or activate the popup.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       BlurWhileBubbleActiveIsNotRefocusedWhenBubbleCloses) {
  // TODO(crbug.com/592611163): Unskip once focusing the omnibox in the location
  // bar leaves activation with an active bubble.
  if (SkipIfHostUnboundedInLocationBar(
          "Focusing the unbounded popup in the location bar takes "
          "activation from the bubble.")) {
    return;
  }
  // The bubble delegate must outlive the bubble widget, so declare it first.
  std::unique_ptr<views::BubbleDialogDelegate> bubble_delegate;
  std::unique_ptr<views::Widget> bubble_widget;

  RunTestSequence(
      WaitForBrowserActive(),
      AddInstrumentedTab(kTab1, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab1),
      FocusOmniboxWhileBubbleActive(bubble_delegate, bubble_widget),
      // Blur the omnibox and close the popup, as blurring it without a draft
      // does, without changing activation (e.g. switching tabs would activate
      // the browser window and close the bubble).
      Do([this]() {
        OmniboxController* controller = GetOmniboxControllerForTest();
        controller->edit_model()->OnKillFocus();
        controller->popup_state_manager()->SetPopupState(
            OmniboxPopupState::kNone);
      }),
      WaitForPopupDismissed(), WaitForPopupTransitionLockout(),
      CheckResult([&]() { return bubble_widget->IsActive(); }, true,
                  "BubbleStillActive"),
      // Close the bubble, as clicking its button would.
      Do([&]() { bubble_widget->Close(); }),
      PollUntil([this]() { return IsBrowserOrPopupActive(browser()); },
                "WaitForBrowserOrPopupActive"),
      // Let any refocus posted on activation run.
      WaitForPopupTransitionLockout(),
      CheckPopupState(OmniboxPopupState::kNone), CheckEditModelFocus(false),
      CheckResult(
          [this]() {
            return IsPopupVisible(browser()) || IsPopupActive(browser());
          },
          false, "CheckPopupWidgetHiddenAndInactive"));
}
#endif  // !BUILDFLAG(IS_MAC)

// Verifies that a native file dialog opened from the popup's "+" menu blurs the
// omnibox and closes the popup while it's shown, and that closing it refocuses
// the omnibox with all of its text still selected, as with the Views omnibox.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FileDialogFromMenuRestoresFocusAndSelectAll) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForWebUIInputValue("chrome://version"), WaitForOmniboxFocus(true),
      CheckWebUIInputSelection(0, 16), OpenFileDialogFromPopupMenu(),
      // Without a draft, blurring the omnibox closes the popup.
      WaitForPopupDismissed(), CancelFileDialog(), WaitForOmniboxFocus(true),
      WaitForWebUIInputValue("chrome://version"),
      CheckWebUIInputSelection(0, 16));
}

// Verifies that closing a native file dialog opened from the popup's "+" menu
// refocuses the omnibox with the partial selection it had before.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FileDialogFromMenuRestoresFocusAndPartialSelection) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForWebUIInputValue("chrome://version"), WaitForOmniboxFocus(true),
      // Select "version".
      SelectWebUIInputRange(9, 16), OpenFileDialogFromPopupMenu(),
      WaitForPopupDismissed(), CancelFileDialog(), WaitForOmniboxFocus(true),
      WaitForWebUIInputValue("chrome://version"),
      CheckWebUIInputSelection(9, 16));
}

// Verifies that a native file dialog opened from the popup's "+" menu while
// editing closes the popup, even though a draft would otherwise keep it open,
// so that it can't be used while the dialog is open, as with the classic
// omnibox. The draft is kept, and closing the dialog refocuses the omnibox
// with the draft and the caret position it had.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FileDialogFromMenuWithDraftClosesPopupAndRestoresDraft) {
  // TODO(crbug.com/592610688): Unskip once a window-modal or file dialog
  // dismisses the unbounded popup in the location bar.
  if (SkipIfHostUnboundedInLocationBar(
          "Window-modal and file dialogs don't dismiss the "
          "unbounded popup in the location bar yet.")) {
    return;
  }
  TestFileDialogWithDraftClosesPopupAndRestoresDraft(
      FileDialogCloseOrder::kReactivateThenNotify);
}

// Like the above, but the dialog's listener is told before the browser window
// is reactivated, as with GTK on Linux.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FileDialogFromMenuWithDraftNotifiedFirstRestoresDraft) {
  // TODO(crbug.com/592610688): Unskip once a window-modal or file dialog
  // dismisses the unbounded popup in the location bar.
  if (SkipIfHostUnboundedInLocationBar(
          "Window-modal and file dialogs don't dismiss the "
          "unbounded popup in the location bar yet.")) {
    return;
  }
  TestFileDialogWithDraftClosesPopupAndRestoresDraft(
      FileDialogCloseOrder::kNotifyThenReactivate);
}

// Verifies that any window-modal dialog over the browser window, e.g. the
// native file dialog that Ctrl/Cmd+O opens as a sheet on macOS, closes the
// popup while it's shown, even with a draft, and that closing it refocuses the
// omnibox with the draft and the caret position it had.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       WindowModalDialogClosesPopupAndRestoresDraft) {
  // TODO(crbug.com/592610688): Unskip once a window-modal or file dialog
  // dismisses the unbounded popup in the location bar.
  if (SkipIfHostUnboundedInLocationBar(
          "Window-modal and file dialogs don't dismiss the "
          "unbounded popup in the location bar yet.")) {
    return;
  }
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForPopupShown(), ClearWebUIText(), InputWebUIText("example text"),
      WaitForOmniboxFocus(true), SelectWebUIInputRange(3, 3),
      ShowWindowModalDialog(), WaitForPopupDismissed(),
      CheckPopupState(OmniboxPopupState::kNone), CheckUserInputInProgress(true),
      CloseWindowModalDialog(), WaitForOmniboxFocus(true),
      WaitForWebUIInputValue("example text"), CheckWebUIInputSelection(3, 3));
}

// Verifies that selecting a file in a native file dialog opened from the
// popup's "+" menu doesn't refocus the omnibox once the dialog closes. That
// would reopen the popup before AI Mode opens with the file.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FileDialogFromMenuSelectingFileDoesNotReopenPopup) {
  // TODO(crbug.com/592611323): Unskip once selecting a file in a file dialog
  // opened from the popup doesn't reopen it in the location bar.
  if (SkipIfHostUnboundedInLocationBar("Selecting a file reopens the unbounded "
                                       "popup in the location bar.")) {
    return;
  }
  TestSelectingFileDoesNotReopenPopup(
      FileDialogCloseOrder::kReactivateThenNotify);
}

// Like the above, but the dialog's listener is told before the browser window
// is reactivated, as with GTK on Linux.
IN_PROC_BROWSER_TEST_P(
    FullWebUIOmniboxInteractiveTest,
    FileDialogFromMenuSelectingFileNotifiedFirstDoesNotReopenPopup) {
  // TODO(crbug.com/592611323): Unskip once selecting a file in a file dialog
  // opened from the popup doesn't reopen it in the location bar.
  if (SkipIfHostUnboundedInLocationBar("Selecting a file reopens the unbounded "
                                       "popup in the location bar.")) {
    return;
  }
  TestSelectingFileDoesNotReopenPopup(
      FileDialogCloseOrder::kNotifyThenReactivate);
}

// Verifies that a window-modal dialog shown while the page has focus leaves
// the omnibox unfocused once it closes.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       WindowModalDialogWhilePageFocusedDoesNotFocusOmnibox) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForOmniboxFocus(true), ClickWebPageBody(kTab1),
      WaitForPopupDismissed(), ShowWindowModalDialog(),
      CloseWindowModalDialog(),
      // Let any refocus posted on activation run.
      WaitForPopupTransitionLockout(), CheckEditModelFocus(false),
      CheckPopupState(OmniboxPopupState::kNone));
}

// Verifies that a window-modal dialog also closes a popup that a draft keeps
// open while the page has focus, so that it can't be used while the dialog is
// open, and that the popup reopens unfocused, with the draft, once the dialog
// closes.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       WindowModalDialogClosesUnfocusedDraftPopupAndReopensIt) {
  // TODO(crbug.com/592610688): Unskip once a window-modal or file dialog
  // dismisses the unbounded popup in the location bar.
  if (SkipIfHostUnboundedInLocationBar(
          "Window-modal and file dialogs don't dismiss the "
          "unbounded popup in the location bar yet.")) {
    return;
  }
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("ffffff"), WaitForWebUIInputValue("ffffff"),
      ClickWebPageBody(kTab1), WaitForPopupShown(),
      WaitForVisibleOmniboxUnfocused(),
      CheckPopupState(OmniboxPopupState::kFull),
      UninstrumentWebContents(kPopupWebView), ShowWindowModalDialog(),
      WaitForPopupDismissed(), CheckPopupState(OmniboxPopupState::kNone),
      CheckUserInputInProgress(true), CloseWindowModalDialog(),
      WaitForPopupState(OmniboxPopupState::kFull),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      WaitForWebUIInputValue("ffffff"), WaitForVisibleOmniboxUnfocused());
}

// Like the above, but the omnibox was blurred by a bubble, which also held
// activation when the dialog was shown. The browser window and the popup were
// then already inactive, so the dialog taking activation doesn't deactivate
// either.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       WindowModalDialogOverBubbleClosesUnfocusedDraftPopup) {
  // TODO(crbug.com/592610688): Unskip once a window-modal or file dialog
  // dismisses the unbounded popup in the location bar.
  if (SkipIfHostUnboundedInLocationBar(
          "Window-modal and file dialogs don't dismiss the "
          "unbounded popup in the location bar yet.")) {
    return;
  }
  // The bubble delegate must outlive the bubble widget, so declare it first.
  std::unique_ptr<views::BubbleDialogDelegate> bubble_delegate;
  std::unique_ptr<views::Widget> bubble_widget;

  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("ffffff"), WaitForWebUIInputValue("ffffff"),
      Do([&]() { ShowTestBubble(bubble_delegate, bubble_widget); }),
      PollUntil([&]() { return bubble_widget && bubble_widget->IsActive(); },
                "WaitForBubbleActive"),
      // The draft keeps the popup open while the bubble blurs the omnibox.
      WaitForEditModelFocus(false), CheckPopupState(OmniboxPopupState::kFull),
      UninstrumentWebContents(kPopupWebView), ShowWindowModalDialog(),
      WaitForPopupDismissed(), CheckPopupState(OmniboxPopupState::kNone),
      CheckUserInputInProgress(true), CloseWindowModalDialog(),
      WaitForPopupState(OmniboxPopupState::kFull),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      WaitForWebUIInputValue("ffffff"), WaitForVisibleOmniboxUnfocused());
}

// Verifies that if the active tab changes while a window-modal dialog is shown,
// to a tab whose page has focus, closing the dialog doesn't focus the omnibox.
IN_PROC_BROWSER_TEST_P(
    FullWebUIOmniboxInteractiveTest,
    TabSwitchWhileWindowModalDialogShownDoesNotFocusOmnibox) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      ClickWebPageBody(kTab1), WaitForPopupDismissed(),
      UninstrumentWebContents(kPopupWebView),
      AddInstrumentedTab(kTab2, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab2), FocusOmniboxAndWaitForPopupReady(),
      ShowWindowModalDialog(), WaitForPopupDismissed(),
      // Switch to the first tab, whose page has focus.
      Do([this]() { browser()->tab_strip_model()->ActivateTabAt(1); }),
      WaitForPopupTransitionLockout(), CloseWindowModalDialog(),
      // Let any refocus posted on activation run.
      WaitForPopupTransitionLockout(), CheckEditModelFocus(false),
      CheckPopupState(OmniboxPopupState::kNone));
}

// Verifies that if a click unelided the URL, without starting an edit, before
// a window-modal dialog was shown, closing the dialog refocuses the omnibox
// with the full URL and the caret where it was, rather than with the elided
// URL.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       WindowModalDialogRestoresCaretInUnelidedUrl) {
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL url = embedded_https_test_server().GetURL("/title1.html");
  const std::string full_url = url.spec();
  // Steady-state display text strips the https:// scheme.
  const std::string display_url = full_url.substr(strlen("https://"));
  const size_t word_offset = display_url.find("title1");
  ASSERT_NE(word_offset, std::string::npos);
  const size_t click_offset = word_offset + 2;
  // The caret's offset in the unelided URL.
  const size_t caret_offset = full_url.find(display_url) + click_offset;

  RunTestSequence(
      WaitForBrowserActive(), AddInstrumentedTab(kTab1, url),
      WaitForWebContentsReady(kTab1), WaitForPopupDismissed(),
      ClickUnfocusedOmnibox(), WaitForPopupReady(),
      WaitForWebUIInputValue(display_url),
      // See `SecondClickMidWordOnElidedUrlUnelidesAndPlacesCaret`.
      WaitForPopupToStopForwardingMouseEvents(),
      ClickWebUIInputAtCharOffset(click_offset),
      WaitForWebUIInputValue(full_url),
      InAnyContext(CheckWebUIInputSelection(caret_offset, caret_offset)),
      PollUntil(
          [this, caret_offset]() {
            auto* popup_view = static_cast<OmniboxPopupViewFullWebUI*>(
                BrowserWindow::FromBrowser(browser())
                    ->GetLocationBar()
                    ->GetOmniboxPopupView());
            const OmniboxPopupHandler* popup_handler =
                popup_view->popup_handler_for_testing();
            return popup_handler && popup_handler->show_full_url() &&
                   popup_handler->latest_selection() ==
                       gfx::Range(caret_offset, caret_offset);
          },
          "WaitForUnelidedCaretReported"),
      ShowWindowModalDialog(), WaitForPopupDismissed(),
      CloseWindowModalDialog(), WaitForOmniboxFocus(true),
      WaitForWebUIInputValue(full_url),
      InAnyContext(CheckWebUIInputSelection(caret_offset, caret_offset)));
}

#if BUILDFLAG(IS_MAC)
// Verifies that a bubble taking activation while a tab switch's deferred focus
// request is queued keeps activation, and that the omnibox blurs.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       BubbleDuringTabSwitchKeepsActivation) {
  // The bubble delegate must outlive the bubble widget, so declare it first.
  std::unique_ptr<views::BubbleDialogDelegate> bubble_delegate;
  std::unique_ptr<views::Widget> bubble_widget;

  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForOmniboxFocus(true),
      AddInstrumentedTab(kTab2, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab2), WaitForPopupDismissed(),
      PollUntil([this]() { return IsBrowserOrPopupActive(browser()); },
                "WaitForBrowserActive"),
      // Show the bubble before the popup's deferred focus request for tab 1
      // runs.
      Do([&]() {
        browser()->tab_strip_model()->ActivateTabAt(1);
        ShowTestBubble(bubble_delegate, bubble_widget);
      }),
      WaitForPopupTransitionLockout(),
      CheckResult([&]() { return bubble_widget->IsActive(); }, true,
                  "BubbleStillActive"),
      WaitForPopupDismissed());
}
#endif  // BUILDFLAG(IS_MAC)

// Verifies that focusing the native Omnibox with an active selection range
// (e.g. from double-clicking or dragging in Views) preserves the exact
// selection bounds when synchronizing state to the WebUI popup.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ViewsSelectionPreservedOnInitialHandoff) {
  RunTestSequence(
      WaitForBrowserActive(),
      AddInstrumentedTab(kTab1, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab1), WaitForPopupTransitionLockout(),
      Do([this]() {
        // Go through `LocationBar` rather than `LocationBarView`: with the
        // WebUI toolbar there is no `LocationBarView`, and
        // `BrowserView::GetLocationBarView()` returns null.
        auto* location_bar =
            BrowserWindow::FromBrowser(browser())->GetLocationBar();
        auto* omnibox_view = location_bar->GetOmniboxView();
        ASSERT_TRUE(omnibox_view);
        // Set word selection range [0, 6] ("chrome").
        omnibox_view->SetSelectionBounds(gfx::Range(0, 6));
        if (auto* popup_view = location_bar->GetOmniboxPopupView()) {
          popup_view->OnFocus(/*query_zps=*/false, /*select_all=*/false,
                              /*show_full_url=*/false);
        }
      }),
      WaitForPopupReady(), WaitForWebUIInputValue("chrome://version"),
      CheckWebUIInputSelection(0, 6));
}

namespace {

// Sends a synthesized left mouse button event of `type` at `x` (vertically
// centered) directly to `omnibox_view`, as if the user clicked or dragged in
// the unfocused location bar, or as if the event was forwarded from a newly
// opened WebUI popup. The event is stamped with `time_stamp`, or the current
// time if null; the stamp used is returned.
base::TimeTicks SendNativeOmniboxMouseEvent(
    OmniboxViewViews* omnibox_view,
    ui::EventType type,
    int x,
    int click_count = 1,
    base::TimeTicks time_stamp = base::TimeTicks()) {
  const gfx::Point point(x, omnibox_view->height() / 2);
  int flags = ui::EF_LEFT_MOUSE_BUTTON;
  if (click_count == 2) {
    flags |= ui::EF_IS_DOUBLE_CLICK;
  }
  if (time_stamp.is_null()) {
    time_stamp = ui::EventTimeForNow();
  }
  ui::MouseEvent event(
      type, point, point, time_stamp, flags,
      type == ui::EventType::kMouseDragged ? 0 : ui::EF_LEFT_MOUSE_BUTTON);
  switch (type) {
    case ui::EventType::kMousePressed:
      omnibox_view->OnMousePressed(event);
      break;
    case ui::EventType::kMouseDragged:
      omnibox_view->OnMouseDragged(event);
      break;
    case ui::EventType::kMouseReleased:
      omnibox_view->OnMouseReleased(event);
      break;
    default:
      NOTREACHED();
  }
  return time_stamp;
}

// A JS condition that holds when the WebUI input has a non-empty selection that
// does not span all of its text.
constexpr char kHasPartialWebUIInputSelection[] =
    "(el) => el && el.selectionStart !== el.selectionEnd && "
    "Math.abs(el.selectionEnd - el.selectionStart) < el.value.length";

// Counts the autocomplete queries started by an `AutocompleteController`.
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

}  // namespace

// Verifies that pressing Ctrl+L / Cmd+L with the page focused, while the popup
// is open with a draft in the unfocused omnibox,
// refocuses the omnibox without starting another autocomplete query.
//
// The page has to be focused first, since while the popup is focused, Ctrl+L /
// Cmd+L is consumed by the WebUI (`onInputWrapperKeydown()` in
// omnibox_popup_searchbox.ts) and never reaches
// `WebUILocationBar::HandleFocusRequestForFullPopup()`. The test types a draft
// because the draft is what keeps the popup open once the page is focused, even
// though the suggestions dropdown closes. Without a draft, focusing the page
// would close the popup, leaving no open popup for Ctrl+L / Cmd+L to act on.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FocusLocationShortcutOnUnfocusedDraftDoesNotRequery) {
  std::unique_ptr<AutocompleteStartCounter> start_counter;
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("ffffff"),
      // Focusing the page closes the suggestions dropdown, but the draft keeps
      // the popup open.
      ClickWebPageBody(kTab1), WaitForPopupShown(),
      WaitForVisibleOmniboxUnfocused(), WaitForPopupTransitionLockout(),
      Do([this, &start_counter]() {
        start_counter = std::make_unique<AutocompleteStartCounter>(
            GetOmniboxControllerForTest()->autocomplete_controller());
      }),
      // Press Ctrl+L / Cmd+L with the page focused.
      SendKeyPress(kBrowserViewElementId, ui::VKEY_L,
                   ui::EF_PLATFORM_ACCELERATOR),
      WaitForOmniboxFocus(true), WaitForWebUIInputValue("ffffff"),
      // Give any query started by the focus request time to reach the browser.
      WaitForPopupTransitionLockout(),
      CheckResult([&start_counter]() { return start_counter->count(); }, 0,
                  "CheckNoNewAutocompleteQuery"),
      Do([&start_counter]() { start_counter.reset(); }));
}

// Verifies that calling FocusLocationBar (such as from the Chrome menu or
// window reactivation) while the omnibox is already focused with zero-suggest
// open does not start another autocomplete query or dismiss suggestions.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FocusLocationBarWhileZeroSuggestOpenDoesNotRequery) {
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL url = embedded_https_test_server().GetURL("/title1.html");

  std::unique_ptr<AutocompleteStartCounter> start_counter;
  RunTestSequence(
      WaitForBrowserActive(), AddInstrumentedTab(kTab1, url),
      WaitForWebContentsReady(kTab1), WaitForPopupDismissed(),
      CheckPageClassification(&omnibox::IsOtherWebPage),
      ClickUnfocusedOmniboxAndWaitForZeroSuggestDropdown(),
      Do([this, &start_counter]() {
        start_counter = std::make_unique<AutocompleteStartCounter>(
            GetOmniboxControllerForTest()->autocomplete_controller());
      }),
      Do([this]() { chrome::FocusLocationBar(browser()); }),
      WaitForOmniboxFocus(true),
      // Give any query started by the focus request time to reach the browser.
      WaitForPopupTransitionLockout(),
      CheckResult([&start_counter]() { return start_counter->count(); }, 0,
                  "CheckNoNewAutocompleteQuery"),
      Do([&start_counter]() { start_counter.reset(); }));
}

// Verifies that drag-selecting part of the URL in the unfocused location bar
// hands focus and the selection off to the WebUI popup without querying
// zero-prefix suggestions.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ViewsDragHandoffDoesNotQueryZeroSuggest) {
  if (features::IsWebUILocationBarEnabled()) {
    GTEST_SKIP() << "Drags are handled by the WebUI location bar.";
  }
  RunTestSequence(
      WaitForBrowserActive(),
      AddInstrumentedTab(kTab1, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab1), WaitForPopupTransitionLockout(),
      WaitForPopupHandlerReady(), Do([this]() {
        auto* omnibox_view = BrowserView::GetBrowserViewForBrowser(browser())
                                 ->GetLocationBarView()
                                 ->omnibox_view();
        ASSERT_TRUE(omnibox_view);
        SendNativeOmniboxMouseEvent(omnibox_view, ui::EventType::kMousePressed,
                                    1);
        SendNativeOmniboxMouseEvent(omnibox_view, ui::EventType::kMouseDragged,
                                    30);
        SendNativeOmniboxMouseEvent(omnibox_view, ui::EventType::kMouseReleased,
                                    30);
      }),
      WaitForPopupReady(), WaitForWebUIInputValue("chrome://version"),
      WaitForJsConditionAt(kPopupWebView, kWebUIInput,
                           kHasPartialWebUIInputSelection),
      // No autocomplete query was issued, and none is pending.
      InAnyContext(CheckJsResultAt(kPopupWebView, kPopupSearchbox,
                                   "(el) => el.activeQueryId", -1)),
      InAnyContext(CheckJsResultAt(kPopupWebView, kPopupSearchbox,
                                   "(el) => el.dropdownIsVisible", false)));
}

// Verifies that double-clicking an elided URL in the unfocused location bar,
// where the second click unelides the URL and selects only part of it, keeps
// the dropdown opened by the first click.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ViewsDoubleClickOnElidedUrlKeepsDropdownOpen) {
  if (features::IsWebUILocationBarEnabled()) {
    GTEST_SKIP() << "Double-clicks are handled by the WebUI location bar.";
  }
  if (!base::FeatureList::IsEnabled(
          omnibox::kWebUIOmniboxFullPopupDoubleClick)) {
    GTEST_SKIP() << "Requires kWebUIOmniboxFullPopupDoubleClick.";
  }
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.ServeFilesFromSourceDirectory("chrome/test/data");
  ASSERT_TRUE(https_server.Start());
  const GURL url = https_server.GetURL("/title1.html");

  base::TimeTicks first_click_time;
  RunTestSequence(
      WaitForBrowserActive(), AddInstrumentedTab(kTab1, url),
      WaitForWebContentsReady(kTab1), WaitForPopupTransitionLockout(),
      WaitForPopupHandlerReady(),
      // The first click focuses the omnibox, selects all, and opens the
      // zero-prefix suggestions dropdown.
      Do([this, &first_click_time]() {
        auto* omnibox_view = BrowserView::GetBrowserViewForBrowser(browser())
                                 ->GetLocationBarView()
                                 ->omnibox_view();
        ASSERT_TRUE(omnibox_view);
        SendNativeOmniboxMouseEvent(omnibox_view, ui::EventType::kMousePressed,
                                    10);
        first_click_time = SendNativeOmniboxMouseEvent(
            omnibox_view, ui::EventType::kMouseReleased, 10);
      }),
      WaitForPopupReady(),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"),
      InAnyContext(ExecuteJsAt(kPopupWebView, kPopupSearchbox,
                               "(el) => { el.dataset.firstQueryId = "
                               "el.activeQueryId; }")),
      // The second click, forwarded from the newly opened popup, unelides the
      // URL, which shifts the text so that only a word of it is selected. It
      // is sent with a platform click count of 1, as on macOS, where the click
      // count restarts because the click lands in the popup's window. Views
      // still treats it as a double-click, based on its time and location.
      Do([this, &first_click_time]() {
        auto* omnibox_view = BrowserView::GetBrowserViewForBrowser(browser())
                                 ->GetLocationBarView()
                                 ->omnibox_view();
        const base::TimeTicks second_click_time =
            first_click_time + base::Milliseconds(100);
        SendNativeOmniboxMouseEvent(omnibox_view, ui::EventType::kMousePressed,
                                    10, /*click_count=*/1, second_click_time);
        SendNativeOmniboxMouseEvent(omnibox_view, ui::EventType::kMouseReleased,
                                    10, /*click_count=*/1, second_click_time);
      }),
      WaitForWebUIInputValue(url.spec()),
      WaitForJsConditionAt(kPopupWebView, kWebUIInput,
                           kHasPartialWebUIInputSelection),
      // The dropdown stays open with the first click's matches, and no new
      // zero-prefix query is issued.
      InAnyContext(CheckJsResultAt(
          kPopupWebView, kPopupSearchbox,
          "(el) => el.activeQueryId === Number(el.dataset.firstQueryId)",
          true)),
      InAnyContext(CheckJsResultAt(kPopupWebView, kPopupSearchbox,
                                   "(el) => el.dropdownIsVisible", true)));
}

// Verifies that double-clicking an elided URL in the unfocused WebUI location
// bar, where the second click unelides the URL and selects only part of it,
// keeps the dropdown opened by the first click and preserves its matches.
// TODO(crbug.com/590394492): Flaky on Linux and ChromeOS.
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#define MAYBE_WebUIDoubleClickOnElidedUrlKeepsDropdownOpen \
  DISABLED_WebUIDoubleClickOnElidedUrlKeepsDropdownOpen
#else
#define MAYBE_WebUIDoubleClickOnElidedUrlKeepsDropdownOpen \
  WebUIDoubleClickOnElidedUrlKeepsDropdownOpen
#endif
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       MAYBE_WebUIDoubleClickOnElidedUrlKeepsDropdownOpen) {
  if (!features::IsWebUILocationBarEnabled()) {
    GTEST_SKIP() << "Only applies to the WebUI location bar.";
  }
  if (!base::FeatureList::IsEnabled(
          omnibox::kWebUIOmniboxFullPopupDoubleClick)) {
    GTEST_SKIP() << "Requires kWebUIOmniboxFullPopupDoubleClick.";
  }
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.ServeFilesFromSourceDirectory("chrome/test/data");
  ASSERT_TRUE(https_server.Start());
  const GURL url = https_server.GetURL("/title1.html");

  RunTestSequence(
      WaitForBrowserActive(), AddInstrumentedTab(kTab1, url),
      WaitForWebContentsReady(kTab1), WaitForPopupTransitionLockout(),
      WaitForPopupHandlerReady(),
      InAnyContext(MoveMouseTo(
          kOmniboxElementId,
          base::BindOnce(
              [](ui::TrackedElement* reference_element) -> gfx::Point {
                // Return somewhere in the first word --- a bit to the
                // right of left-center.
                return reference_element->GetScreenBounds().left_center() +
                       gfx::Vector2d(10, 0);
              }))),
      // Double-click on the first word of the elided URL.
      SynthesizeDoubleClickInToolbarWebUI(), WaitForPopupReady(),
      WaitForWebUIInputValue(url.spec()),
      WaitForJsConditionAt(kPopupWebView, kWebUIInput,
                           kHasPartialWebUIInputSelection),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"),
      // Only one zero-prefix query is issued and its matches are preserved.
      InAnyContext(CheckJsResultAt(kPopupWebView, kPopupSearchbox,
                                   "(el) => el.activeQueryId", 0)),
      InAnyContext(CheckJsResultAt(kPopupWebView, kPopupSearchbox,
                                   "(el) => el.dropdownIsVisible", true)));
}

// Verifies that a double-click on an elided URL in the unfocused location bar
// keeps the second click's word selection when the zero-prefix query that the
// WebUI issues for the first click reaches the browser only after the second
// press.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ViewsDoubleClickSurvivesLateZeroSuggestQuery) {
  if (features::IsWebUILocationBarEnabled()) {
    GTEST_SKIP() << "Double-clicks are handled by the WebUI location bar.";
  }
  if (!base::FeatureList::IsEnabled(
          omnibox::kWebUIOmniboxFullPopupDoubleClick)) {
    GTEST_SKIP() << "Requires kWebUIOmniboxFullPopupDoubleClick.";
  }
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.ServeFilesFromSourceDirectory("chrome/test/data");
  ASSERT_TRUE(https_server.Start());
  const GURL url = https_server.GetURL("/title1.html");

  base::TimeTicks first_click_time;
  std::unique_ptr<AutocompleteStartCounter> start_counter;
  int starts_before_late_query = 0;
  RunTestSequence(
      WaitForBrowserActive(), AddInstrumentedTab(kTab1, url),
      WaitForWebContentsReady(kTab1), WaitForPopupTransitionLockout(),
      WaitForPopupHandlerReady(),
      // The first click focuses the omnibox, selects all, and opens the
      // zero-prefix suggestions dropdown.
      Do([this, &first_click_time]() {
        auto* omnibox_view = BrowserView::GetBrowserViewForBrowser(browser())
                                 ->GetLocationBarView()
                                 ->omnibox_view();
        ASSERT_TRUE(omnibox_view);
        SendNativeOmniboxMouseEvent(omnibox_view, ui::EventType::kMousePressed,
                                    10);
        first_click_time = SendNativeOmniboxMouseEvent(
            omnibox_view, ui::EventType::kMouseReleased, 10);
      }),
      WaitForPopupReady(),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"),
      // The second press, forwarded from the popup, unelides the URL and
      // selects a word of it.
      Do([this, &first_click_time, &start_counter,
          &starts_before_late_query]() {
        auto* location_bar = BrowserView::GetBrowserViewForBrowser(browser())
                                 ->GetLocationBarView();
        start_counter = std::make_unique<AutocompleteStartCounter>(
            location_bar->GetOmniboxController()->autocomplete_controller());
        starts_before_late_query = start_counter->count();
        SendNativeOmniboxMouseEvent(
            location_bar->omnibox_view(), ui::EventType::kMousePressed, 10,
            /*click_count=*/1, first_click_time + base::Milliseconds(100));
      }),
      // Before the second release, the browser receives the zero-prefix query
      // of the elided URL that the WebUI issues when it receives the first
      // click's state late.
      InAnyContext(ExecuteJsAt(kPopupWebView, kPopupSearchbox, R"((el) => {
        el.queryAutocomplete(
            el.getInputElement().inputElement.value,
            /*preventInlineAutocomplete=*/ false, /*isOnFocus=*/ true);
      })")),
      Do([&start_counter, &starts_before_late_query]() {
        ASSERT_TRUE(base::test::RunUntil([&]() {
          return start_counter->count() > starts_before_late_query;
        }));
        start_counter.reset();
      }),
      Do([this, &first_click_time]() {
        SendNativeOmniboxMouseEvent(
            BrowserView::GetBrowserViewForBrowser(browser())
                ->GetLocationBarView()
                ->omnibox_view(),
            ui::EventType::kMouseReleased, 10, /*click_count=*/1,
            first_click_time + base::Milliseconds(100));
      }),
      // The second click's word selection of the unelided URL is handed off,
      // and the dropdown stays open.
      WaitForWebUIInputValue(url.spec()),
      WaitForJsConditionAt(kPopupWebView, kWebUIInput,
                           kHasPartialWebUIInputSelection),
      InAnyContext(CheckJsResultAt(kPopupWebView, kPopupSearchbox,
                                   "(el) => el.dropdownIsVisible", true)));
}

// Verifies that after a drag selects all of the elided URL in the unfocused
// location bar, a click in the now focused WebUI omnibox only unelides the URL
// and places the caret, without querying zero-prefix suggestions, as in the
// classic omnibox.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ViewsSelectAllDragThenClickDoesNotQueryZeroSuggest) {
  if (features::IsWebUILocationBarEnabled()) {
    GTEST_SKIP() << "Drags are handled by the WebUI location bar.";
  }
  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.ServeFilesFromSourceDirectory("chrome/test/data");
  ASSERT_TRUE(https_server.Start());
  const GURL url = https_server.GetURL("/title1.html");

  RunTestSequence(
      WaitForBrowserActive(), AddInstrumentedTab(kTab1, url),
      WaitForWebContentsReady(kTab1), WaitForPopupTransitionLockout(),
      WaitForPopupHandlerReady(),
      // Drag from the start of the text past its end, selecting all of it.
      Do([this]() {
        auto* omnibox_view = BrowserView::GetBrowserViewForBrowser(browser())
                                 ->GetLocationBarView()
                                 ->omnibox_view();
        ASSERT_TRUE(omnibox_view);
        const int end_x = omnibox_view->width() + 50;
        SendNativeOmniboxMouseEvent(omnibox_view, ui::EventType::kMousePressed,
                                    1);
        SendNativeOmniboxMouseEvent(omnibox_view, ui::EventType::kMouseDragged,
                                    end_x);
        SendNativeOmniboxMouseEvent(omnibox_view, ui::EventType::kMouseReleased,
                                    end_x);
      }),
      WaitForPopupReady(),
      // The WebUI omnibox is focused, with all of the elided URL selected, and
      // without a dropdown.
      WaitForJsConditionAt(kPopupWebView, kWebUIInput,
                           "(el) => el && el.value.length > 0 && "
                           "el.value !== '" +
                               url.spec() +
                               "' && el.selectionStart === 0 && "
                               "el.selectionEnd === el.value.length"),
      CheckWebUIInputFocus(true),
      InAnyContext(CheckJsResultAt(kPopupWebView, kPopupSearchbox,
                                   "(el) => el.activeQueryId", -1)),
      // Click in the WebUI input, and note when the click's mouseup has been
      // handled.
      InAnyContext(ExecuteJsAt(kPopupWebView, kPopupSearchbox, R"((el) => {
        window.addEventListener('mouseup', () => {
          el.dataset.mouseUpHandled = 'true';
        }, {once: true});
      })")),
      WaitForPopupToStopForwardingMouseEvents(),
      ClickPopupElement(kPopupWebView, kWebUIInput),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el.dataset.mouseUpHandled === 'true'"),
      // The click shows the full URL and places the caret, without querying
      // zero-prefix suggestions.
      WaitForWebUIInputValue(url.spec()),
      InAnyContext(CheckJsResultAt(kPopupWebView, kWebUIInput,
                                   "(el) => el.selectionStart === "
                                   "el.selectionEnd",
                                   true)),
      InAnyContext(CheckJsResultAt(kPopupWebView, kPopupSearchbox,
                                   "(el) => el.activeQueryId", -1)),
      InAnyContext(CheckJsResultAt(kPopupWebView, kPopupSearchbox,
                                   "(el) => el.dropdownIsVisible", false)));
}

// Verifies that opening the App Menu from both empty and typed Omnibox states
// opens the menu (without ZPS collision dismissing it) and closes suggestions,
// and closing the App Menu restores keyboard focus and typing ability to the
// Full WebUI Omnibox.
// TODO(crbug.com/552482504): Fix this test.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       DISABLED_AppMenuOpenAndCloseLifecycle) {
  const ui::ElementContext browser_context =
      BrowserView::GetBrowserViewForBrowser(browser())->GetElementContext();

  RunTestSequence(
      // --- Part 1: Empty Omnibox / NTP (verifies no ZPS collision) ---
      FocusOmniboxOnInitialNtp(kTab1),

      // Open App Menu from empty state.
      InContext(browser_context, MoveMouseTo(kToolbarAppMenuButtonElementId)),
      InPopupContext(ClickMouse()),
      InAnyContext(WaitForShow(AppMenuModel::kMoreToolsMenuItem)),

      // Close App Menu via Escape and verify focus restoration.
      InAnyContext(
          SendKeyPress(kBrowserViewElementId, ui::VKEY_ESCAPE, ui::EF_NONE)),
      InAnyContext(WaitForHide(AppMenuModel::kMoreToolsMenuItem)),
      WaitForPopupShown(), WaitForOmniboxFocus(true),

      // --- Part 2: Active Draft & Suggestions (verifies dropdown hiding &
      // typing restoration) ---
      InputWebUIText("a"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"),
      WaitForPopupShown(),

      // Re-open App Menu while suggestions are showing.
      InContext(browser_context, MoveMouseTo(kToolbarAppMenuButtonElementId)),
      InPopupContext(ClickMouse()),
      InAnyContext(WaitForShow(AppMenuModel::kMoreToolsMenuItem)),

      // Suggestions should collapse while rounded results frame remains
      // visible.
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      WaitForPopupShown(),

      // Close App Menu again and verify we can continue typing.
      InAnyContext(
          SendKeyPress(kBrowserViewElementId, ui::VKEY_ESCAPE, ui::EF_NONE)),
      InAnyContext(WaitForHide(AppMenuModel::kMoreToolsMenuItem)),
      WaitForPopupShown(), WaitForOmniboxFocus(true), InputWebUIText("ab"),
      WaitForWebUIInputValue("ab"));
}

// Verifies that dragging the mouse across the WebUI Omnibox input
// produces a non-empty text selection highlight.
// TODO(crbug.com/552482504): Fix this test.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       DISABLED_MouseDragHighlightsInputText) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("dragandhighlight"),
      WaitForWebUIInputValue("dragandhighlight"),
      // Move native mouse to the start of the input text within the popup.
      InAnyContext(
          MoveMouseTo(kPopupWebView, base::BindOnce([](ui::TrackedElement* el) {
                        gfx::Rect bounds = el->GetScreenBounds();
                        return gfx::Point(bounds.x() + 65, bounds.y() + 24);
                      }))),
      // Drag mouse to the right across the input text.
      InSameContext(DragMouseTo(base::BindOnce([]() -> gfx::Point {
        return display::Screen::Get()->GetCursorScreenPoint() +
               gfx::Vector2d(100, 0);
      }))),
      // Verify that non-empty text selection was created.
      InAnyContext(WaitForJsConditionAt(
          kPopupWebView, kWebUIInput,
          "(el) => el && Math.abs(el.selectionEnd - el.selectionStart) > 0")),
      // Verify input value remains intact.
      WaitForWebUIInputValue("dragandhighlight"));
}

#if !BUILDFLAG(IS_MAC)
// Verifies that pressing Shift+Arrow keys after Select All adjusts the
// selection character-by-character on Windows and Linux rather than collapsing
// all text at once. On macOS, selections created by Select All are undirected
// by OS convention and do not adjust character-by-character.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ShiftArrowSelectionModification) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("hello"), CheckWebUIInputFocus(true),
      SelectAllWebUIInput(), CheckWebUIInputSelection(0, 5),
      // Shift+ArrowRight at the end of selection should stay at [0, 5].
      InAnyContext(
          SendKeyPress(kPopupWebView, ui::VKEY_RIGHT, ui::EF_SHIFT_DOWN)),
      CheckWebUIInputSelection(0, 5),
      // Shift+ArrowLeft should unselect the last character [0, 4].
      InAnyContext(
          SendKeyPress(kPopupWebView, ui::VKEY_LEFT, ui::EF_SHIFT_DOWN)),
      CheckWebUIInputSelection(0, 4),
      // Without Shift, ArrowLeft should collapse selection to the beginning
      // [0, 0].
      SelectAllWebUIInput(), CheckWebUIInputSelection(0, 5),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_LEFT, ui::EF_NONE)),
      CheckWebUIInputSelection(0, 0));
}
#endif  // !BUILDFLAG(IS_MAC)

// Verifies that typing with real key presses updates the WebUI input, the
// native omnibox text, and the suggestions on every keystroke. Unlike
// `InputWebUIText()`, real key presses go through the platform's key event
// routing to the popup widget and Blink's text editing.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       RealKeyTypingUpdatesSuggestionsPerKeystroke) {
  auto type_key_and_wait_for_suggestions = [this](std::string_view key,
                                                  const std::string& text) {
    return Steps(
        TypeWebUITextWithKeyPresses(key),
        InAnyContext(WaitForWebUIInputValue(text)),
        WaitForVerbatimMatch(kPopupWebView, kDefaultMatchSuggestion, text),
        WaitForOmniboxText(base::UTF8ToUTF16(text)));
  };
  RunTestSequence(OpenNtpAndWaitForPopupReady(kTab1),
                  type_key_and_wait_for_suggestions("f", "f"),
                  WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                                       "(el) => el && el.dropdownIsVisible"),
                  type_key_and_wait_for_suggestions("o", "fo"),
                  type_key_and_wait_for_suggestions("x", "fox"),
                  CheckUserInputInProgress(true),
                  InAnyContext(CheckWebUIInputSelection(3, 3)));
}

// Verifies that real Backspace and Delete (Fn+Backspace on macOS) key presses
// with the caret in the middle of the text delete the character before and
// after the caret, respectively, keep the caret in place once the updated
// suggestions arrive, and update the native omnibox text.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       RealKeyBackspaceAndDeleteAtMidTextCaret) {
  RunTestSequence(
      OpenNtpAndWaitForPopupReady(kTab1), TypeWebUITextWithKeyPresses("fork"),
      InAnyContext(WaitForWebUIInputValue("fork")),
      WaitForVerbatimMatch(kPopupWebView, kDefaultMatchSuggestion, "fork"),
      // Move the caret between "fo" and "rk".
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_LEFT, ui::EF_NONE)),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_LEFT, ui::EF_NONE)),
      InAnyContext(CheckWebUIInputSelection(2, 2)),
      // Backspace deletes the "o" before the caret.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_BACK, ui::EF_NONE)),
      InAnyContext(WaitForWebUIInputValue("frk")),
      WaitForVerbatimMatch(kPopupWebView, kDefaultMatchSuggestion, "frk"),
      WaitForOmniboxText(u"frk"), InAnyContext(CheckWebUIInputSelection(1, 1)),
      // Delete deletes the "r" after the caret.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_DELETE, ui::EF_NONE)),
      InAnyContext(WaitForWebUIInputValue("fk")),
      WaitForVerbatimMatch(kPopupWebView, kDefaultMatchSuggestion, "fk"),
      WaitForOmniboxText(u"fk"), InAnyContext(CheckWebUIInputSelection(1, 1)));
}

// Verifies that real Home and End key presses (Cmd+Left/Right on macOS) with an
// inline autocompletion accept it as typed text and move the caret to the
// start or end of it, so that typing continues there.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       RealKeyHomeEndAcceptInlineAutocompletion) {
  AddTypedUrlToHistory(GURL("http://example.com/"));
  RunTestSequence(
      OpenNtpAndWaitForPopupReady(kTab1),
      // Typing "exa" inline autocompletes "example.com", with the inline
      // autocompletion selected.
      TypeWebUITextWithKeyPresses("exa"),
      InAnyContext(WaitForWebUIInputValue("example.com")),
      InAnyContext(CheckWebUIInputSelection(3, 11)),
      // End accepts the inline autocompletion and moves the caret to its end.
      PressWebUIHomeOrEndKey(/*to_start=*/false),
      InAnyContext(CheckWebUIInputSelection(11, 11)),
      InAnyContext(WaitForWebUIInputValue("example.com")),
      TypeWebUITextWithKeyPresses("z"),
      InAnyContext(WaitForWebUIInputValue("example.comz")),
      InAnyContext(CheckWebUIInputSelection(12, 12)),
      WaitForOmniboxText(u"example.comz"),
      // Select all and type "exa" again to show the inline autocompletion
      // again.
      PressWebUIAcceleratorKey(ui::VKEY_A),
      InAnyContext(CheckWebUIInputSelection(0, 12)),
      TypeWebUITextWithKeyPresses("exa"),
      InAnyContext(WaitForWebUIInputValue("example.com")),
      InAnyContext(CheckWebUIInputSelection(3, 11)),
      // Home accepts the inline autocompletion and moves the caret to the
      // start.
      PressWebUIHomeOrEndKey(/*to_start=*/true),
      InAnyContext(CheckWebUIInputSelection(0, 0)),
      InAnyContext(WaitForWebUIInputValue("example.com")),
      TypeWebUITextWithKeyPresses("w"),
      InAnyContext(WaitForWebUIInputValue("wexample.com")),
      InAnyContext(CheckWebUIInputSelection(1, 1)),
      WaitForOmniboxText(u"wexample.com"));
}

// Verifies that deactivating the browser window keeps the inline
// autocompletion as part of the draft, like the Views omnibox, whose textfield
// keeps showing it, and that reactivating the window restores it rather than
// just the typed text.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       WindowDeactivationKeepsInlineAutocompletion) {
  AddTypedUrlToHistory(GURL("http://example.com/"));
  RunTestSequence(
      OpenNtpAndWaitForPopupReady(kTab1),
      // Typing "exa" inline autocompletes "example.com".
      TypeWebUITextWithKeyPresses("exa"),
      InAnyContext(WaitForWebUIInputValue("example.com")),
      InAnyContext(CheckWebUIInputSelection(3, 11)),
      OpenAndActivateNonBrowserWindow(), WaitForVisibleOmniboxUnfocused(),
      // The native view and the WebUI keep showing the inline autocompletion.
      WaitForOmniboxText(u"example.com"),
      InAnyContext(WaitForWebUIInputValue("example.com")),
      // After reactivating the window, the WebUI is re-synced from the
      // browser, which must still have the inline autocompletion.
      ReactivateBrowserWindowAndWaitForDraft(kTab2, "example.com", 3, 11));
}

// Verifies that moving the browser window, which closes the dropdown by
// stopping autocomplete, keeps the inline autocompletion, like the Views
// omnibox, whose text clearing the results doesn't change.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       WindowMoveKeepsInlineAutocompletion) {
  AddTypedUrlToHistory(GURL("http://example.com/"));
  RunTestSequence(
      OpenNtpAndWaitForPopupReady(kTab1),
      // Typing "exa" inline autocompletes "example.com".
      TypeWebUITextWithKeyPresses("exa"),
      InAnyContext(WaitForWebUIInputValue("example.com")),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"),
      Do([this]() {
        views::Widget* widget =
            BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
        gfx::Rect bounds = widget->GetWindowBoundsInScreen();
        bounds.Offset(20, 20);
        widget->SetBounds(bounds);
      }),
      // Moving the window stops autocomplete, which clears the results.
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      InAnyContext(WaitForWebUIInputValue("example.com")),
      InAnyContext(CheckWebUIInputSelection(3, 11)));
}

// Verifies that tabbing out of the omnibox after moving the window, which
// closes the dropdown, keeps the inline autocompletion that's still shown as
// the draft, so that switching tabs and back, which restores the omnibox from
// the draft, still shows it.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       TabAfterWindowMoveKeepsInlineAutocompletion) {
  AddTypedUrlToHistory(GURL("http://example.com/"));
  RunTestSequence(
      OpenNtpAndWaitForPopupReady(kTab1),
      // Typing "exa" inline autocompletes "example.com".
      TypeWebUITextWithKeyPresses("exa"),
      InAnyContext(WaitForWebUIInputValue("example.com")),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"),
      Do([this]() {
        views::Widget* widget =
            BrowserView::GetBrowserViewForBrowser(browser())->GetWidget();
        gfx::Rect bounds = widget->GetWindowBoundsInScreen();
        bounds.Offset(20, 20);
        widget->SetBounds(bounds);
      }),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      InAnyContext(WaitForWebUIInputValue("example.com")),
      // With the dropdown closed, Tab moves focus out of the omnibox.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_TAB, ui::EF_NONE)),
      WaitForOmniboxFocus(false), CheckUserInputInProgress(true),
      // Switch to another tab and back, which shows the popup for the draft
      // again.
      AddInstrumentedTab(kTab2, GURL("about:blank")),
      WaitForWebContentsReady(kTab2), UninstrumentWebContents(kPopupWebView),
      SwitchTab(kTabStripElementId, 1),
      WaitForPopupState(OmniboxPopupState::kFull), WaitForPopupShown(),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      WaitForWebUIInputValue("example.com"));
}

// Verifies that deactivating the window doesn't revert a draft whose inline
// autocompletion matches the current page's URL, like the Views omnibox, which
// only reverts unedited text on a blur within the window.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       WindowDeactivationKeepsDraftMatchingPageUrl) {
  AddTypedUrlToHistory(GURL("http://example.com/"));
  RunTestSequence(
      // The page doesn't need to load: the omnibox still shows its URL.
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("http://example.com/")),
      ClearWebUIText(),
      // Typing "exa" inline autocompletes the page's URL.
      TypeWebUITextWithKeyPresses("exa"),
      InAnyContext(WaitForWebUIInputValue("example.com")),
      OpenAndActivateNonBrowserWindow(), WaitForVisibleOmniboxUnfocused(),
      CheckUserInputInProgress(true), CheckPopupState(OmniboxPopupState::kFull),
      InAnyContext(WaitForWebUIInputValue("example.com")));
}

#if BUILDFLAG(IS_LINUX)
// Verifies that deactivating the browser window while it still paints as
// active, as a Wayland compositor grab such as GNOME Shell's input source
// switcher does (simulated here with a paint-as-active lock, and by
// (de)activating the window's host directly), keeps the omnibox focused, and
// that the popup takes focus back once the window is reactivated.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       DeactivationWhilePaintingAsActiveKeepsFocus) {
  std::unique_ptr<views::Widget::PaintAsActiveLock> paint_as_active_lock;
  const auto set_browser_window_active = [this](bool active) {
    static_cast<views::DesktopWindowTreeHostPlatform*>(
        BrowserView::GetBrowserViewForBrowser(browser())
            ->GetWidget()
            ->GetNativeWindow()
            ->GetHost())
        ->OnActivationChanged(active);
  };
  RunTestSequence(
      OpenNtpAndWaitForPopupReady(kTab1), WaitForOmniboxFocus(true), Do([&]() {
        paint_as_active_lock = BrowserView::GetBrowserViewForBrowser(browser())
                                   ->GetWidget()
                                   ->LockPaintAsActive();
        set_browser_window_active(false);
      }),
      // Let the presenter check whether to blur once activation settles.
      WaitForPopupTransitionLockout(), CheckEditModelFocus(true),
      CheckPopupState(OmniboxPopupState::kFull),
      Do([&]() { set_browser_window_active(true); }), WaitForOmniboxFocus(true),
      Do([&]() { paint_as_active_lock.reset(); }));
}
#endif  // BUILDFLAG(IS_LINUX)

// Verifies the real Ctrl/Cmd+A (select all), Ctrl/Cmd+C (copy), Ctrl/Cmd+X
// (cut), Ctrl/Cmd+V (paste), Ctrl/Cmd+Z (undo), and Ctrl/Cmd+Shift+Z (redo)
// key presses in the WebUI input.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       RealKeySelectAllClipboardAndUndo) {
  RunTestSequence(
      OpenNtpAndWaitForPopupReady(kTab1), TypeWebUITextWithKeyPresses("fox"),
      InAnyContext(WaitForWebUIInputValue("fox")),
      WaitForVerbatimMatch(kPopupWebView, kDefaultMatchSuggestion, "fox"),
      // Select all.
      PressWebUIAcceleratorKey(ui::VKEY_A),
      InAnyContext(CheckWebUIInputSelection(0, 3)),
      // Copy keeps the text and selection.
      WriteClipboardText(u"stale"), PressWebUIAcceleratorKey(ui::VKEY_C),
      WaitForClipboardText(u"fox"), InAnyContext(WaitForWebUIInputValue("fox")),
      InAnyContext(CheckWebUIInputSelection(0, 3)),
      // Cut removes the text.
      WriteClipboardText(u"stale"), PressWebUIAcceleratorKey(ui::VKEY_X),
      WaitForClipboardText(u"fox"), InAnyContext(WaitForWebUIInputValue("")),
      WaitForOmniboxText(u""),
      // Paste twice inserts the text at the caret each time.
      PressWebUIAcceleratorKey(ui::VKEY_V),
      InAnyContext(WaitForWebUIInputValue("fox")),
      InAnyContext(CheckWebUIInputSelection(3, 3)), WaitForOmniboxText(u"fox"),
      PressWebUIAcceleratorKey(ui::VKEY_V),
      InAnyContext(WaitForWebUIInputValue("foxfox")),
      InAnyContext(CheckWebUIInputSelection(6, 6)),
      WaitForOmniboxText(u"foxfox"),
      // Undo reverts the pastes, then the cut.
      PressWebUIAcceleratorKey(ui::VKEY_Z),
      InAnyContext(WaitForWebUIInputValue("fox")),
      PressWebUIAcceleratorKey(ui::VKEY_Z),
      InAnyContext(WaitForWebUIInputValue("")),
      PressWebUIAcceleratorKey(ui::VKEY_Z),
      InAnyContext(WaitForWebUIInputValue("fox")),
      WaitForVerbatimMatch(kPopupWebView, kDefaultMatchSuggestion, "fox"),
      // Redo redoes the cut.
      PressWebUIAcceleratorKey(ui::VKEY_Z, ui::EF_SHIFT_DOWN),
      InAnyContext(WaitForWebUIInputValue("")));
}

// Verifies that opening a suggestion in a new foreground tab via Alt+Enter
// (Option+Return on Mac) searches for it in the new tab, leaves the Omnibox on
// the new tab unfocused and the popup closed, and leaves the original tab on
// its page. Returning to the original tab shows its URL rather than the draft,
// with the omnibox unfocused and the popup closed, as with the classic omnibox.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       AltEnterOpensForegroundTabUnfocusedOmnibox) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("a"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      CheckTabCount(2), CheckActiveTabIndex(1), InstrumentNextTab(kTab2),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_RETURN, ui::EF_ALT_DOWN),
      WaitForWebContentsReady(kTab2), WaitForPopupHidden(),
      WaitForOmniboxFocus(false),
      // The default match, a search for the typed text, opened in a new tab
      // that is now active.
      WaitForGoogleSearch(kTab2, {{"q", "a"}}), CheckTabCount(3),
      CheckActiveTabIndex(2),
      // The original tab stays on its page.
      CheckResult(
          [this]() {
            return browser()
                ->tab_strip_model()
                ->GetWebContentsAt(1)
                ->GetLastCommittedURL();
          },
          GURL("chrome://version/"), "CheckOriginalTabUrl"),
      // TODO(crbug.com/568378107): With the WebUI toolbar, the omnibox keeps
      // focus after the full popup closes, so returning to the original tab
      // reopens the popup. Check the original tab with the WebUI toolbar too
      // once that is fixed.
      If([this]() { return !IsWebUIToolbarEnabled(); },
         Then(SwitchTab(kTabStripElementId, 1),
              WaitForOmniboxReverted(u"chrome://version"), WaitForPopupHidden(),
              WaitForOmniboxFocus(false))));
}

// Verifies that opening a suggestion in a background tab via Alt+Shift+Enter
// searches for it in a new background tab while the original tab stays active
// with its draft and popup, that a second Alt+Shift+Enter opens the
// then-selected match in another background tab, and that subsequently
// switching to a new tab leaves the Omnibox unfocused and the popup closed on
// it.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       AltShiftEnterOpensBackgroundTabUnfocusedOmnibox) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTab3);
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("a"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      CheckTabCount(2), CheckActiveTabIndex(1), InstrumentNextTab(kTab2),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_RETURN,
                   ui::EF_ALT_DOWN | ui::EF_SHIFT_DOWN),
      WaitForWebContentsReady(kTab2),
      // The default match, a search for the typed text, opened in a new tab.
      WaitForGoogleSearch(kTab2, {{"q", "a"}}), CheckTabCount(3),
      // Verify Tab 1 stays active, with its draft and popup still open.
      CheckActiveTabIndex(1), WaitForPopupShown(),
      CheckPopupState(OmniboxPopupState::kFull), CheckUserInputInProgress(true),
      InAnyContext(WaitForWebUIInputValue("a")), WaitForOmniboxFocus(true),
      // Since the edit session is kept, select the first search suggestion and
      // open it in another background tab.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_DOWN, ui::EF_NONE)),
      InAnyContext(WaitForWebUIInputValue("suggestion-1")),
      InstrumentNextTab(kTab3),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_RETURN,
                                ui::EF_ALT_DOWN | ui::EF_SHIFT_DOWN)),
      WaitForGoogleSearch(kTab3, {{"q", "suggestion-1"}}), CheckTabCount(4),
      // Tab 1 stays active with the popup open, and the first background tab
      // is unchanged.
      CheckActiveTabIndex(1), CheckPopupState(OmniboxPopupState::kFull),
      CheckUserInputInProgress(true), WaitForGoogleSearch(kTab2, {{"q", "a"}}),
      // Switch to the first background tab (index 2).
      SelectTab(kTabStripElementId, 2), WaitForPopupTransitionLockout(),
      WaitForPopupHidden(), WaitForOmniboxFocus(false));
}

#if BUILDFLAG(IS_MAC)
// Verifies that Cmd+Shift+Return, the other Mac shortcut for opening a match in
// a new foreground tab besides Option+Return, searches for the default match in
// a new active tab.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       CmdShiftEnterOpensForegroundTab) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("a"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      CheckTabCount(2), CheckActiveTabIndex(1), InstrumentNextTab(kTab2),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_RETURN,
                                ui::EF_COMMAND_DOWN | ui::EF_SHIFT_DOWN)
                       .SetMustRemainVisible(false)),
      WaitForGoogleSearch(kTab2, {{"q", "a"}}), CheckTabCount(3),
      CheckActiveTabIndex(2), WaitForPopupHidden());
}

// Verifies that Cmd+Return, the Mac shortcut for opening a match in a new
// background tab, searches for the default match in a background tab while the
// original tab stays active with its draft and popup.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       CmdEnterOpensBackgroundTab) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("a"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      CheckTabCount(2), CheckActiveTabIndex(1), InstrumentNextTab(kTab2),
      InAnyContext(
          SendKeyPress(kPopupWebView, ui::VKEY_RETURN, ui::EF_COMMAND_DOWN)),
      WaitForGoogleSearch(kTab2, {{"q", "a"}}), CheckTabCount(3),
      CheckActiveTabIndex(1), WaitForPopupState(OmniboxPopupState::kFull),
      CheckUserInputInProgress(true),
      InAnyContext(WaitForWebUIInputValue("a")));
}
#endif  // BUILDFLAG(IS_MAC)

// Verifies that pressing Down to select a non-default search suggestion and
// then Enter searches for that suggestion, rather than for the typed text, in
// the current tab, and ends the edit session.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       DownEnterOnSearchSuggestionSearchesInCurrentTab) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("a"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      // Select the first search suggestion, below the default match.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_DOWN, ui::EF_NONE)),
      InAnyContext(WaitForWebUIInputValue("suggestion-1")), CheckTabCount(2),
      CheckActiveTabIndex(1),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_RETURN, ui::EF_NONE)
                       .SetMustRemainVisible(false)),
      WaitForGoogleSearch(kTab1, {{"q", "suggestion-1"}}), CheckTabCount(2),
      CheckActiveTabIndex(1), WaitForPopupState(OmniboxPopupState::kNone),
      CheckUserInputInProgress(false));
}

// Verifies that typing a URL and pressing Enter navigates the current tab to
// it, without opening any tab, and ends the edit session.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       TypedUrlEnterNavigatesCurrentTab) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url_a = embedded_test_server()->GetURL("/title1.html");
  const GURL url_b = embedded_test_server()->GetURL("/title2.html");

  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, url_a), InputWebUIText(url_b.spec()),
      // Wait for the results for the typed URL, so that Enter opens their
      // default match.
      WaitForJsConditionAt(
          kPopupWebView, kPopupSearchbox,
          base::StringPrintf(
              "(el) => !!el && el.dropdownIsVisible && el.result?.input === "
              "'%s'",
              url_b.spec().c_str())),
      CheckTabCount(2), CheckActiveTabIndex(1),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_RETURN, ui::EF_NONE)
                       .SetMustRemainVisible(false)),
      PollUntil(
          [this, url_b]() {
            return browser()
                       ->tab_strip_model()
                       ->GetWebContentsAt(1)
                       ->GetLastCommittedURL() == url_b;
          },
          "WaitForTypedUrlCommitted"),
      CheckTabCount(2), CheckActiveTabIndex(1),
      WaitForPopupState(OmniboxPopupState::kNone),
      CheckUserInputInProgress(false),
      CheckResult(
          [this]() {
            return GetOmniboxControllerForTest()
                       ->edit_model()
                       ->GetPermanentDisplayText()
                       .find(u"title2.html") != std::u16string::npos;
          },
          true, "PermanentDisplayTextShowsTypedUrl"));
}

// Verifies that opening a New Tab Page focuses the WebUI Omnibox popup by
// default even when the previous tab had web contents focused.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       NewTabPageOpensWithOmniboxFocused) {
  RunTestSequence(
      // Tab 1 with web contents focused.
      AddInstrumentedTab(kTab1, GURL("chrome://version/")),
      WaitForWebContentsReady(kTab1), ClickWebPageBody(kTab1),
      WaitForOmniboxFocus(false),
      // Open a New Tab Page (Tab 2).
      AddInstrumentedTab(kTab2, GURL(chrome::kChromeUINewTabURL)),
      WaitForWebContentsReady(kTab2), WaitForPopupShown(),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      WaitForOmniboxFocus(true));
}

// Verifies that opening a new window / tab on NTP focuses the WebUI Omnibox
// popup and that focus is sustained without being stolen by subsequent layout
// passes or `views::FocusManager::AdvanceFocusIfNecessary()`.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       NewWindowOpensAndFocusesWebUIOmniboxOnNTP) {
  RunTestSequence(
      WaitForBrowserActive(),
      // Instrument the initial tab 0, which starts on the NTP.
      InstrumentTab(kTab1, 0), WaitForWebContentsReady(kTab1),
      // Verify WebUI popup opens automatically on the NTP
      WaitForPopupShown(),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      // Verify WebUI searchbox has DOM focus and focus is not stolen
      WaitForOmniboxFocus(true),
      // Wait to ensure all asynchronous tasks, timers, and animations settle.
      WaitForPopupTransitionLockout(base::Seconds(1)),
      // Force an explicit layout pass on BrowserView (which re-evaluates
      // LocationBarView::UpdateFocusBehavior() and would trigger
      // AdvanceFocusIfNecessary if OmniboxViewViews had focus).
      Do([this]() {
        auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
        browser_view->InvalidateLayout();
        browser_view->GetWidget()->LayoutRootViewIfNecessary();
      }),
      // Verify Omnibox is still showing and focused.
      WaitForPopupShown(), CheckOmniboxFocus(true));
}

// Verifies that pressing Shift+Enter on a match opens the result in a new
// window and resets the original window's omnibox popup state to steady state,
// without navigating or adding tabs to the original window.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ShiftEnterOpensNewWindowAndResetsOmnibox) {
  RunTestSequence(
      // 1. Open Tab 1 at chrome://version/ and focus Omnibox.
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      // 2. Type "a" into the WebUI input to open suggestions.
      InputWebUIText("a"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"),
      // 3. Send Shift+Enter to open the suggestion in a new window.
      CheckTabCount(2), CheckActiveTabIndex(1),
      InAnyContext(
          SendKeyPress(kPopupWebView, ui::VKEY_RETURN, ui::EF_SHIFT_DOWN)
              .SetMustRemainVisible(false)),
      // 4. Verify that the default match, a search for the typed text, opened
      // in a new window.
      WaitForNewWindowWithGoogleSearch("a"),
      // 5. Verify that in the original window, the full popup frame is hidden,
      // Omnibox focus is cleared, the draft is discarded, and the tab is still
      // on its page.
      WaitForPopupHidden(), WaitForOmniboxFocus(false),
      WaitForOmniboxReverted(u"chrome://version"), CheckTabCount(2),
      CheckActiveTabIndex(1),
      CheckResult(
          [this]() {
            return browser()
                ->tab_strip_model()
                ->GetActiveWebContents()
                ->GetLastCommittedURL();
          },
          GURL("chrome://version/"), "CheckOriginalTabUrl"));
}

// Verifies that copying text in the full WebUI Omnibox records the
// Omnibox.CutOrCopyAllText metric.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest, OnCopy) {
  base::HistogramTester histogram_tester;
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      CopyWebUIText(), CheckWebUIInputFocus(true), Do([&]() {
        histogram_tester.ExpectBucketCount(
            OmniboxEditModel::kCutOrCopyAllTextHistogram, 1, 1);
      }));
}

// Verifies that right-clicking the unfocused omnibox on a web page opens the
// WebUI omnibox with all of its text selected and without the suggestions
// dropdown, and shows the WebUI searchbox context menu, whose Paste item pastes
// into the WebUI omnibox.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       RightClickShowsContextMenu) {
  if (IsWebUIToolbarEnabled()) {
    GTEST_SKIP() << "Right-clicks on the WebUI toolbar's omnibox are handled "
                    "by the WebUI toolbar.";
  }
  ASSERT_TRUE(embedded_test_server()->Start());

  RunTestSequence(
      // Steady state: a web page is focused and the omnibox popup is closed.
      WaitForBrowserActive(),
      AddInstrumentedTab(kTab1, embedded_test_server()->GetURL("/title1.html")),
      WaitForWebContentsReady(kTab1), ClickWebPageBody(kTab1),
      WaitForPopupDismissed(), WaitForPopupTransitionLockout(),
      WaitForPopupHandlerReady(), WriteClipboardText(u"pasted text"),
      MoveMouseTo(kOmniboxElementId),
#if BUILDFLAG(IS_MAC)
      // The native context menu runs a nested run loop, and since it is shown
      // from a task no application tasks run until it closes, including this
      // test's steps and its IPCs to the WebUI. So select Paste on the same
      // call stack as the menu being shown, wait for the menu to close, and
      // only then verify the WebUI omnibox.
      InParallel(
          RunSubsequence(ClickMouse(ui_controls::RIGHT)),
          RunSubsequence(
              InAnyContext(WithoutDelay(
                  WaitForShow(OmniboxContextMenuMixinBase::kPasteMenuItem),
                  // The suggestions dropdown is closed (checked in C++, since
                  // the WebUI can't be queried while the menu is open).
                  CheckAutocompleteResultEmpty(),
                  SelectMenuItem(OmniboxContextMenuMixinBase::kPasteMenuItem))),
              InAnyContext(
                  WaitForHide(OmniboxContextMenuMixinBase::kPasteMenuItem)))),
#else
      ClickMouse(ui_controls::RIGHT),
      // The WebUI searchbox context menu is shown.
      InAnyContext(WaitForShow(OmniboxContextMenuMixinBase::kPasteMenuItem)),
#endif
      // The WebUI omnibox is open with its input focused.
      WaitForPopupReady(),
#if !BUILDFLAG(IS_MAC)
      // All of the WebUI omnibox's text is selected.
      WaitForWebUIInputAllSelected(),
      // The suggestions dropdown is closed.
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      InAnyContext(SelectMenuItem(OmniboxContextMenuMixinBase::kPasteMenuItem)),
#endif
      // Paste replaces the selection, so the value being exactly the pasted
      // text also shows that all of the WebUI omnibox's text was selected.
      WaitForWebUIInputValue("pasted text"));
}

// Same as `RightClickShowsContextMenu`, but the context menu is requested by
// the accessibility "show context menu" action, e.g. from a screen reader.
// Unlike a right-click, this reaches the omnibox view without a mouse press,
// so opening the WebUI omnibox is up to the context menu hand-off.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       AccessibilityContextMenuActionShowsContextMenu) {
  if (IsWebUIToolbarEnabled()) {
    GTEST_SKIP() << "Context menu requests on the WebUI toolbar's omnibox are "
                    "handled by the WebUI toolbar.";
  }
  ASSERT_TRUE(embedded_test_server()->Start());

  RunTestSequence(
      // Steady state: a web page is focused and the omnibox popup is closed.
      WaitForBrowserActive(),
      AddInstrumentedTab(kTab1, embedded_test_server()->GetURL("/title1.html")),
      WaitForWebContentsReady(kTab1), ClickWebPageBody(kTab1),
      WaitForPopupDismissed(), WaitForPopupTransitionLockout(),
      WaitForPopupHandlerReady(), WriteClipboardText(u"pasted text"),
      Do([this]() {
        ui::AXActionData action;
        action.action = ax::mojom::Action::kShowContextMenu;
        // Request the context menu the way a screen reader does, via the
        // accessibility action on the view.
        views::View* omnibox_view =
            BrowserView::GetBrowserViewForBrowser(browser())
                ->GetLocationBarView()
                ->omnibox_view();
        omnibox_view->HandleAccessibleAction(action);
      }),
#if BUILDFLAG(IS_MAC)
      // The native context menu runs a nested run loop, and since it is shown
      // from a task no application tasks run until it closes, including this
      // test's steps and its IPCs to the WebUI. So select Paste on the same
      // call stack as the menu being shown, wait for the menu to close, and
      // only then verify the WebUI omnibox.
      InAnyContext(WithoutDelay(
          WaitForShow(OmniboxContextMenuMixinBase::kPasteMenuItem),
          // The suggestions dropdown is closed (checked in C++, since the
          // WebUI can't be queried while the menu is open).
          CheckAutocompleteResultEmpty(),
          SelectMenuItem(OmniboxContextMenuMixinBase::kPasteMenuItem))),
      InAnyContext(WaitForHide(OmniboxContextMenuMixinBase::kPasteMenuItem)),
#else
      // The WebUI searchbox context menu is shown.
      InAnyContext(WaitForShow(OmniboxContextMenuMixinBase::kPasteMenuItem)),
#endif
      // The WebUI omnibox is open with its input focused.
      WaitForPopupReady(),
#if !BUILDFLAG(IS_MAC)
      // All of the WebUI omnibox's text is selected.
      WaitForWebUIInputAllSelected(),
      // The suggestions dropdown is closed.
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      InAnyContext(SelectMenuItem(OmniboxContextMenuMixinBase::kPasteMenuItem)),
#endif
      // Paste replaces the selection, so the value being exactly the pasted
      // text also shows that all of the WebUI omnibox's text was selected.
      WaitForWebUIInputValue("pasted text"));
}

// Verifies that pressing Enter on an open page (without modifying the URL)
// submits the verbatim URL (reloads/navigates) and closes the popup.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       EnterSubmitsVerbatimUrlOnOpenPage) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForWebUIInputValue("chrome://version"),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_RETURN, ui::EF_NONE),
      WaitForWebContentsNavigation(kTab1, GURL("chrome://version/")),
      WaitForPopupHidden(), WaitForOmniboxFocus(false));
}

// Verifies that pressing Alt+Enter on an open page (without modifying the URL)
// opens the verbatim URL in a new foreground tab.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       AltEnterOpensInNewForegroundTab) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForWebUIInputValue("chrome://version"), CheckTabCount(2),
      CheckActiveTabIndex(1), InstrumentNextTab(kTab2),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_RETURN, ui::EF_ALT_DOWN),
      WaitForWebContentsReady(kTab2, GURL("chrome://version/")),
      CheckTabCount(3), CheckActiveTabIndex(2), WaitForPopupHidden(),
      WaitForOmniboxFocus(false));
}

// Verifies that pressing Ctrl+N / Cmd+N while the WebUI Omnibox is focused
// opens a new browser window.
// TODO(crbug.com/552482504): Fix this test.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       DISABLED_NewWindowShortcutWithWebUIOmniboxFocused) {
  ui_test_utils::BrowserCreatedObserver observer;
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForWebUIInputValue("chrome://version"),
      InAnyContext(
          SendKeyPress(kPopupWebView, ui::VKEY_N, ui::EF_PLATFORM_ACCELERATOR)),
      Do([&observer]() { observer.Wait(); }), Check([]() {
        return GlobalBrowserCollection::GetInstance()->GetSize() == 2;
      }));
}

// Verifies that pressing Ctrl+D / Cmd+D while the WebUI Omnibox is focused
// bookmarks the page, shows the bookmark bubble, and blurs the omnibox, as with
// the Views omnibox. The popup holds activation, so the bubble only shows
// because `BookmarkCurrentTab()` checks `BrowserWindowInterface::IsActive()`,
// which counts the popup as part of the browser window.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       BookmarkShortcutShowsBubbleAndDismissesPopup) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForWebUIInputValue("chrome://version"),
      // The bookmark bubble takes activation, which closes the popup. On Mac
      // that happens before the synchronous key press returns, so the popup
      // can't be required to stay visible for the whole step (it would fail
      // with `kElementHiddenDuringStep`).
      InAnyContext(
          SendKeyPress(kPopupWebView, ui::VKEY_D, ui::EF_PLATFORM_ACCELERATOR)
              .SetMustRemainVisible(false)),
      PollUntil(
          [this]() {
            return bookmarks::IsBookmarkedByUser(
                BookmarkModelFactory::GetForBrowserContext(
                    browser()->GetProfile()),
                GURL("chrome://version/"));
          },
          "Bookmarked"),
      InAnyContext(WaitForShow(kBookmarkBubbleOkButtonId)),
      WaitForPopupDismissed());
}

#if BUILDFLAG(IS_MAC)
// Verifies that focusing the location bar while the bookmark bubble is active
// focuses the WebUI Omnibox and gives the popup activation. Mac only: Windows
// and ChromeOS ignore `BrowserView::SetFocusToLocationBar()` while the browser
// window is inactive, and only Mac lets a focus request through while a bubble
// holds activation (see `OmniboxPopupFullPresenter::CanTakeFocus()`).
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FocusLocationWhileBookmarkBubbleActiveFocusesPopup) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForWebUIInputValue("chrome://version"),
      InAnyContext(
          SendKeyPress(kPopupWebView, ui::VKEY_D, ui::EF_PLATFORM_ACCELERATOR)
              .SetMustRemainVisible(false)),
      InAnyContext(WaitForShow(kBookmarkBubbleOkButtonId)),
      WaitForPopupDismissed(),
      // The end of the Cmd+L path, where `CommandDispatcher` passes the key
      // equivalent from the bubble up to the browser window.
      Do([this]() { chrome::FocusLocationBar(browser()); }),
      WaitForPopupActive());
}
#endif  // BUILDFLAG(IS_MAC)

// Verifies that pressing Ctrl+L / Cmd+L while typing a query selects the typed
// text and keeps the suggestions dropdown open without interruption.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       RefocusWhileTypingPreservesDropdownAndSelectsText) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForWebUIInputValue("chrome://version"),

      // Type "a" and wait for suggestions dropdown.
      InputWebUIText("a"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"),

      // Press Ctrl+L / Cmd+L from keyboard.
      WaitForPopupTransitionLockout(),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_L,
                   ui::EF_PLATFORM_ACCELERATOR),

#if !BUILDFLAG(IS_MAC)
      // Verify typed text "a" is fully selected. Text selection
      // modification/inspection on macOS inputs follows different platform
      // conventions.
      InAnyContext(CheckWebUIInputSelection(0, 1)),
#endif
      WaitForOmniboxFocus(true),
      // Verify suggestions dropdown remains open.
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"));
}

// Verifies that navigating to the Omnibox via Tab traversal opens and focuses
// the full WebUI popup instead of retaining focus in the native textfield,
// and that suggestions dropdown is not opened.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       TabTraversalOpensAndFocusesWebUIPopup) {
  if (features::IsWebUILocationBarEnabled()) {
    GTEST_SKIP() << "TODO(crbug.com/567196600): Ensure this test works "
                    "properly when WebUI toolbar is enabled.";
  }
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForWebUIInputValue("chrome://version"),

      // Blur and close the Omnibox popup by clicking the webpage body.
      ClickWebPageBody(kTab1), WaitForPopupHidden(),
      UninstrumentWebContents(kPopupWebView), WaitForOmniboxFocus(false),
      WaitForPopupTransitionLockout(),

      // Advance focus forward into the LocationBarView using focus traversal.
      Do([this]() {
        auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
        auto* location_bar_view = browser_view->GetLocationBarView();
        auto* focus_manager = browser_view->GetFocusManager();
        auto* prev_view = focus_manager->GetNextFocusableView(
            location_bar_view, nullptr, /*reverse=*/true,
            /*dont_loop=*/false);
        CHECK(prev_view);
        prev_view->RequestFocus();
        focus_manager->AdvanceFocus(/*reverse=*/false);
        // The unbounded location bar host's content is a child of
        // `location_bar_view`, which passes focus on to it.
        if (IsHostUnboundedInLocationBar()) {
          CHECK(location_bar_view->Contains(focus_manager->GetFocusedView()));
        } else {
          CHECK_EQ(focus_manager->GetFocusedView(), location_bar_view);
        }
      }),

      // Verify the WebUI popup opens and gains focus.
      WaitForPopupShown(),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      InSameContext(WaitForWebContentsReady(
          kPopupWebView, GURL(chrome::kChromeUIOmniboxPopupURL))),
      // Verify suggestions dropdown is not visible.
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      // Verify omnibox is coherently focused across edit model, WebUI input,
      // and native textfield.
      WaitForOmniboxFocus(true));
}

// Verifies that clicking outside on the webpage body when text is selected
// in the WebUI Omnibox closes the popup on the first click and shifts focus
// to the webpage.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ClickOutsideDismissesPopupWithSelectedText) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForWebUIInputValue("chrome://version"),
      // Select a portion of the text in the WebUI searchbox.
      InAnyContext(ExecuteJsAt(kPopupWebView, kWebUIInput,
                               R"(el => {
                                    el.setSelectionRange(0, 6);
                                    el.dispatchEvent(new Event('select'));
                                    document.dispatchEvent(
                                        new Event('selectionchange'));
                                  })")),
      CheckWebUIInputSelection(0, 6),
      // Click on the webpage body to blur and dismiss.
      ClickWebPageBody(kTab1), WaitForPopupHidden(),
      WaitForOmniboxFocus(false));
}

// Verifies that navigating to the Omnibox via Shift+Tab reverse traversal opens
// and focuses the full WebUI popup instead of retaining focus in the native
// textfield.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ShiftTabTraversalOpensAndFocusesWebUIPopup) {
  if (features::IsWebUILocationBarEnabled()) {
    GTEST_SKIP()
        << "TODO(crbug.com/567196736): Ensure this test works properly when "
           "WebUI toolbar is enabled.";
  }
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForWebUIInputValue("chrome://version"),

      // Blur and close the Omnibox popup by clicking the webpage body.
      ClickWebPageBody(kTab1), WaitForPopupHidden(),
      UninstrumentWebContents(kPopupWebView), WaitForOmniboxFocus(false),
      WaitForPopupTransitionLockout(),

      // Advance focus in reverse into the LocationBarView using focus
      // traversal.
      Do([this]() {
        auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
        auto* location_bar_view = browser_view->GetLocationBarView();
        auto* focus_manager = browser_view->GetFocusManager();
        auto* next_view = focus_manager->GetNextFocusableView(
            location_bar_view, nullptr, /*reverse=*/false,
            /*dont_loop=*/false);
        CHECK(next_view);
        next_view->RequestFocus();
        focus_manager->AdvanceFocus(/*reverse=*/true);
        // The unbounded location bar host's content is a child of
        // `location_bar_view`, which passes focus on to it.
        if (IsHostUnboundedInLocationBar()) {
          CHECK(location_bar_view->Contains(focus_manager->GetFocusedView()));
        } else {
          CHECK_EQ(focus_manager->GetFocusedView(), location_bar_view);
        }
      }),

      // Verify the WebUI popup opens and gains focus.
      WaitForPopupShown(),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      InSameContext(WaitForWebContentsReady(
          kPopupWebView, GURL(chrome::kChromeUIOmniboxPopupURL))),
      // Verify suggestions dropdown is not visible.
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      // Ensure omnibox is focused.
      WaitForOmniboxFocus(true));
}

// Verifies that tabbing past the Omnibox closes the full WebUI popup.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       TabPastOmniboxClosesWebUIPopup) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForWebUIInputValue("chrome://version"),

      // Traverse focus past the Omnibox popup.
      Do([this]() {
        auto* popup_view = static_cast<OmniboxPopupViewWebUI*>(
            BrowserWindow::FromBrowser(browser())
                ->GetLocationBar()
                ->GetOmniboxPopupView());
        CHECK(popup_view && popup_view->popup_host());
        auto* base_content = popup_view->popup_host()->GetWebUIContent();
        CHECK(base_content);
        base_content->AdvanceFocus(/*reverse=*/false);
      }),

      // Verify the WebUI popup closes and loses focus.
      WaitForPopupHidden(), UninstrumentWebContents(kPopupWebView),
      WaitForOmniboxFocus(false),

      // Verify that focus moved outside the view hosting the location bar.
      PollUntil(
          [this]() {
            auto* browser_view =
                BrowserView::GetBrowserViewForBrowser(browser());
            if (!browser_view || !browser_view->GetFocusManager()) {
              return false;
            }
            auto* focused_view =
                browser_view->GetFocusManager()->GetFocusedView();
            auto* location_bar_host = GetLocationBarHostView();
            return focused_view && location_bar_host &&
                   !location_bar_host->Contains(focused_view);
          },
          "WaitForFocusOutsideLocationBar"));
}

// Verifies that the native `LocationBarView` focus ring hides once the full
// WebUI popup paints, and remains hidden when the dropdown expands and after
// a blur. Also verifies that the native `OmniboxViewViews` stays unfocused.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       LocationBarFocusRingInFullWebUIMode) {
  // TODO(crbug.com/592611474): Unskip once the WebUI input shows its focus ring
  // in the location bar.
  if (SkipIfHostUnboundedInLocationBar(
          "The WebUI input has no focus ring in the location bar.")) {
    return;
  }
  if (IsWebUIToolbarEnabled()) {
    // This test covers the focus ring on the Views `LocationBarView`. The
    // WebUI toolbar has no `LocationBarView`, so there is nothing to check.
    GTEST_SKIP() << "Not applicable: the WebUI toolbar has no LocationBarView.";
  }

  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForWebUIInputValue("chrome://version"),
      WaitForLocationBarFocusRingHidden(), CheckLocationBarFocusRing(false),
      WaitForInputWrapperFocusRing(true), TypeWebUITextWithKeyPresses("fork"),
      InAnyContext(WaitForWebUIInputValue("fork")),
      WaitForVerbatimMatch(kPopupWebView, kDefaultMatchSuggestion, "fork"),
      CheckLocationBarFocusRing(false), ClickWebPageBody(kTab1),
      WaitForVisibleOmniboxUnfocused(), CheckLocationBarFocusRing(false));
}

// Verifies that once the full WebUI popup has painted, the native ring stays
// hidden on later shows, since the popup keeps its painted page.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       LocationBarFocusRingStaysHiddenOnReshow) {
  // TODO(crbug.com/592611474): Unskip once the WebUI input shows its focus ring
  // in the location bar.
  if (SkipIfHostUnboundedInLocationBar(
          "The WebUI input has no focus ring in the location bar.")) {
    return;
  }
  if (IsWebUIToolbarEnabled()) {
    // This test covers the focus ring on the Views `LocationBarView`. The
    // WebUI toolbar has no `LocationBarView`, so there is nothing to check.
    GTEST_SKIP() << "Not applicable: the WebUI toolbar has no LocationBarView.";
  }

  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForLocationBarFocusRingHidden(), ClickWebPageBody(kTab1),
      WaitForPopupDismissed(), Do([this]() {
        auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
        auto* popup_view =
            browser_view->GetLocationBarView()->GetOmniboxPopupView();
        popup_view->OnFocus(/*query_zps=*/true, /*select_all=*/false,
                            /*show_full_url=*/false);
        auto* state_manager = browser_view->GetLocationBarView()
                                  ->GetOmniboxController()
                                  ->popup_state_manager();
        EXPECT_EQ(state_manager->popup_state(), OmniboxPopupState::kFull);
        EXPECT_FALSE(views::FocusRing::Get(browser_view->GetLocationBarView())
                         ->ShouldPaintForTesting());
      }),
      CheckLocationBarFocusRing(false), WaitForInputWrapperFocusRing(true));
}

// Verifies that Shift+Tabbing past the Omnibox closes the full WebUI popup
// and advances focus to the preceding view (e.g. reload button).
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ShiftTabPastOmniboxClosesWebUIPopup) {
  if (IsWebUIToolbarEnabled()) {
    GTEST_SKIP()
        << "TODO(crbug.com/567215920): Ensure this test works properly when "
           "WebUI toolbar is enabled.";
  }
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForWebUIInputValue("chrome://version"),
      // Reverse traverse focus past the Omnibox popup.
      Do([this]() {
        auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
        auto* popup_view = static_cast<OmniboxPopupViewWebUI*>(
            browser_view->GetLocationBar()->GetOmniboxPopupView());
        CHECK(popup_view && popup_view->popup_host());
        auto* base_content = popup_view->popup_host()->GetWebUIContent();
        CHECK(base_content);
        base_content->AdvanceFocus(/*reverse=*/true);
      }),

      // Verify the WebUI popup closes and loses focus.
      WaitForPopupHidden(), WaitForOmniboxFocus(false),

      // Verify that focus landed on a view outside LocationBarView preceding
      // it.
      Check([this]() {
        auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
        auto* focused_view = browser_view->GetFocusManager()->GetFocusedView();
        return focused_view &&
               !browser_view->GetLocationBarView()->Contains(focused_view);
      }));
}

// Verifies that typing into the WebUI Omnibox, clicking outside on the webpage
// body to blur, and then refocusing the location bar (via Ctrl+L / Cmd+L)
// selects all text in the Omnibox without reopening the suggestions dropdown.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FocusLocationBarAfterBlurSelectsAll) {
  RunTestSequence(
      // 1. Open the WebUI omnibox.
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForPopupActive(), WaitForWebUIInputValue("chrome://version"),
      WaitForWebUIInputAllSelected(),
      // 2. Type into it and wait for the suggestions dropdown to open.
      TypeWebUITextWithKeyPresses("hello"),
      InAnyContext(WaitForWebUIInputValue("hello")),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"),
      // 3. Click outside of it to blur and collapse the dropdown.
      ClickWebPageBody(kTab1),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      WaitForVisibleOmniboxUnfocused(),
      // 4. Focus the location bar to reopen/refocus it (via Ctrl+L / Cmd+L).
      WaitForPopupTransitionLockout(),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_L,
                   ui::EF_PLATFORM_ACCELERATOR),
      WaitForOmniboxFocus(true),
      // 5. Verify that everything is selected and the suggestions dropdown
      // remains closed, with no autocomplete query started.
      InAnyContext(CheckJsResultAt(
          kPopupWebView, kWebUIInput,
          "el => `${el.selectionStart},${el.selectionEnd}`", "0,5")),
      InAnyContext(CheckWebUIInputSelection(0, 5)),
      CheckPopupState(OmniboxPopupState::kFull), CheckUserInputInProgress(true),
      InAnyContext(CheckJsResultAt(
          kPopupWebView, kPopupSearchbox,
          "(el) => !el.dropdownIsVisible && el.activeQueryId === -1", true)),
      CheckAutocompleteResultEmpty());
}

// Verifies that pressing Ctrl+L / Cmd+L when the omnibox is focused on an
// elided steady-state URL unelides it to the full URL (including scheme) and
// selects it.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FocusLocationShortcutUnelidesAndSelectsFullUrl) {
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL url = embedded_https_test_server().GetURL("/title1.html");
  const std::string full_url = url.spec();
  // Steady-state display text strips the https:// scheme.
  const std::string display_url = full_url.substr(strlen("https://"));

  RunTestSequence(
      // 1. Open tab at an HTTPS URL and click on the omnibox: the URL should
      // remain elided (`display_url`).
      WaitForBrowserActive(), AddInstrumentedTab(kTab1, url),
      WaitForWebContentsReady(kTab1), ClickUnfocusedOmnibox(),
      WaitForPopupReady(), WaitForWebUIInputValue(display_url),
      InAnyContext(CheckWebUIInputSelection(0, display_url.length())),

      // 2. Press Ctrl+L / Cmd+L while the omnibox is focused: should unelide
      // to `full_url` and select all of `full_url`.
      WaitForPopupTransitionLockout(),
      InAnyContext(
          SendKeyPress(kPopupWebView, ui::VKEY_L, ui::EF_PLATFORM_ACCELERATOR)),
      WaitForWebUIInputValue(full_url),
      InAnyContext(CheckWebUIInputSelection(0, full_url.length())),
      WaitForOmniboxFocus(true));
}

// Verifies that Tab traversal to `LocationBarView` selects all of an unfocused
// draft.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FocusTraversalToUnfocusedDraftSelectsAll) {
  if (IsWebUIToolbarEnabled()) {
    GTEST_SKIP()
        << "TODO(crbug.com/575892351): Ensure this test works properly when "
           "WebUI toolbar is enabled.";
  }
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("ffffff"), ClickWebPageBody(kTab1), WaitForPopupShown(),
      WaitForVisibleOmniboxUnfocused(), CheckWebUIInputSelection(0, 0),
      // What Tab traversal does once it reaches the location bar.
      Do([this]() {
        auto* location_bar = BrowserView::GetBrowserViewForBrowser(browser())
                                 ->GetLocationBarView();
        location_bar->GetFocusManager()->SetFocusedViewWithReason(
            location_bar,
            views::FocusManager::FocusChangeReason::kFocusTraversal);
      }),
      WaitForOmniboxFocus(true), CheckWebUIInputSelection(0, 6));
}

// Verifies that pressing Ctrl+L / Cmd+L while the web page has focus (the
// omnibox popup is closed) focuses the omnibox, unelides the steady-state URL
// to the full URL (including scheme) and selects it. Unlike
// `FocusLocationShortcutUnelidesAndSelectsFullUrl`, the key is handled by the
// browser (`LocationBarView::FocusLocation()`), not by the WebUI page.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FocusLocationShortcutFromPageUnelidesAndSelectsFullUrl) {
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL url = embedded_https_test_server().GetURL("/title1.html");
  const std::string full_url = url.spec();
  // Steady-state display text strips the https:// scheme.
  const std::string display_url = full_url.substr(strlen("https://"));

  RunTestSequence(
      // 1. Open the omnibox on an HTTPS URL, then click the page to close
      // omnibox.
      OpenInitialTabAndFocusOmnibox(kTab1, url),
      WaitForWebUIInputValue(display_url), ClickWebPageBody(kTab1),
      WaitForPopupHidden(), UninstrumentWebContents(kPopupWebView),
      WaitForOmniboxFocus(false), WaitForPopupTransitionLockout(),

      // 2. Press Ctrl+L / Cmd+L with the page focused: the popup reopens with
      // `full_url` fully selected.
      SendKeyPress(kBrowserViewElementId, ui::VKEY_L,
                   ui::EF_PLATFORM_ACCELERATOR),
      WaitForPopupShown(),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      WaitForOmniboxFocus(true), WaitForWebUIInputValue(full_url),
      InAnyContext(CheckWebUIInputSelection(0, full_url.length())));
}

// Verifies that pressing Ctrl+L / Cmd+L on an unfocused New Tab Page opens and
// focuses the Full WebUI popup with an empty input and shows the zero-prefix
// suggestions dropdown.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FocusLocationShortcutFromUnfocusedNtpOpensZeroSuggest) {
  RunTestSequence(
      // 1. The initial tab starts on the NTP with the omnibox focused. Click
      // the page body to unfocus it and dismiss the popup.
      WaitForBrowserActive(), InstrumentTab(kTab1, 0),
      WaitForWebContentsReady(kTab1), WaitForPopupReady(), WaitForPopupActive(),
      ClickWebPageBody(kTab1), WaitForPopupDismissed(),
      WaitForPopupState(OmniboxPopupState::kNone),
      UninstrumentWebContents(kPopupWebView), WaitForOmniboxFocus(false),
      CheckPageClassification(&omnibox::IsNTPPage),
      WaitForPopupTransitionLockout(), WaitForPopupHandlerReady(),
      CheckAutocompleteResultEmpty(),

      // 2. Press Ctrl+L / Cmd+L on the unfocused NTP: the popup opens focused
      // with an empty input and zero-prefix suggestions showing. Send to the
      // browser window rather than via `PressWebUIAcceleratorKey()` because the
      // popup is closed here and the browser handles the shortcut.
      WaitForBrowserWidgetActive(),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_L,
                   ui::EF_PLATFORM_ACCELERATOR),
      WaitForPopupReady(), WaitForPopupActive(),
      CheckUserInputInProgress(false), WaitForWebUIInputValue(""),
      InAnyContext(CheckWebUIInputSelection(0, 0)),
      WaitForZeroSuggestDropdown());
}

// Verifies that on the New Tab Page, after Escape closes the zero-prefix
// suggestions dropdown (leaving the omnibox focused with an empty input),
// pressing Ctrl+L / Cmd+L keeps the omnibox focused and reopens the
// zero-prefix suggestions dropdown.
IN_PROC_BROWSER_TEST_P(
    FullWebUIOmniboxInteractiveTest,
    FocusLocationShortcutAfterEscapeOnNtpReopensZeroSuggest) {
  RunTestSequence(
      // 1. Focus the omnibox on the NTP so zero-prefix suggestions open. The
      // initial NTP auto-focuses without opening the dropdown, so focus once
      // more after the popup is ready to query ZPS.
      FocusOmniboxOnInitialNtp(kTab1), UninstrumentWebContents(kPopupWebView),
      FocusOmniboxAndWaitForPopupReady(), WaitForPopupActive(),
      CheckPageClassification(&omnibox::IsNTPPage),
      WaitForZeroSuggestDropdown(), WaitForWebUIInputValue(""),

      // 2. Press Escape once to close the suggestions dropdown while keeping
      // the omnibox focused with an empty input.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      WaitForAutocompleteResultEmpty(), WaitForWebUIInputValue(""),
      InAnyContext(CheckWebUIInputSelection(0, 0)), WaitForOmniboxFocus(true),
      CheckPopupState(OmniboxPopupState::kFull),

      // 3. Press Ctrl+L / Cmd+L: the zero-prefix suggestions dropdown reopens
      // while the input stays empty and focused.
      PressWebUIAcceleratorKey(ui::VKEY_L), WaitForOmniboxFocus(true),
      CheckUserInputInProgress(false), WaitForWebUIInputValue(""),
      InAnyContext(CheckWebUIInputSelection(0, 0)),
      WaitForZeroSuggestDropdown());
}

// Verifies that on an HTTPS web page, after Escape closes the zero-prefix
// suggestions dropdown while keeping the omnibox focused on the elided URL,
// pressing Ctrl+L / Cmd+L unelides and selects the full URL and reopens the
// zero-prefix suggestions dropdown.
IN_PROC_BROWSER_TEST_P(
    FullWebUIOmniboxInteractiveTest,
    FocusLocationShortcutAfterEscapeOnPageUnelidesAndReopensZeroSuggest) {
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL url = embedded_https_test_server().GetURL("/title1.html");
  const std::string full_url = url.spec();
  // Steady-state display text strips the https:// scheme.
  const std::string display_url = full_url.substr(strlen("https://"));

  RunTestSequence(
      // 1. Open an HTTPS page and click the unfocused omnibox to open the
      // zero-prefix suggestions dropdown with the elided URL selected.
      WaitForBrowserActive(), AddInstrumentedTab(kTab1, url),
      WaitForWebContentsReady(kTab1), WaitForPopupDismissed(),
      CheckPageClassification(&omnibox::IsOtherWebPage),
      ClickUnfocusedOmniboxAndWaitForZeroSuggestDropdown(),
      WaitForWebUIInputValue(display_url),
      InAnyContext(CheckWebUIInputSelection(0, display_url.length())),

      // 2. Press Escape once to close the suggestions dropdown while keeping
      // the omnibox focused on the elided URL.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      WaitForAutocompleteResultEmpty(), WaitForWebUIInputValue(display_url),
      InAnyContext(CheckWebUIInputSelection(0, display_url.length())),
      WaitForOmniboxFocus(true),

      // 3. Press Ctrl+L / Cmd+L: the URL unelides to `full_url`, all of it is
      // selected, and the zero-prefix suggestions dropdown reopens.
      PressWebUIAcceleratorKey(ui::VKEY_L), WaitForWebUIInputValue(full_url),
      InAnyContext(CheckWebUIInputSelection(0, full_url.length())),
      CheckUserInputInProgress(false), WaitForOmniboxFocus(true),
      WaitForPopupActive(), WaitForZeroSuggestDropdown());
}

// Verifies that on an HTTPS web page, after two Escapes close the zero-prefix
// suggestions dropdown and then blur the omnibox and dismiss the popup,
// pressing Ctrl+L / Cmd+L from the page reopens and focuses the popup with the
// full URL selected and the zero-prefix suggestions dropdown showing.
IN_PROC_BROWSER_TEST_P(
    FullWebUIOmniboxInteractiveTest,
    FocusLocationShortcutAfterEscapeBlursOnPageReopensZeroSuggest) {
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL url = embedded_https_test_server().GetURL("/title1.html");
  const std::string full_url = url.spec();
  // Steady-state display text strips the https:// scheme.
  const std::string display_url = full_url.substr(strlen("https://"));

  RunTestSequence(
      // 1. Open an HTTPS page and click the unfocused omnibox to open the
      // zero-prefix suggestions dropdown with the elided URL selected.
      WaitForBrowserActive(), AddInstrumentedTab(kTab1, url),
      WaitForWebContentsReady(kTab1), WaitForPopupDismissed(),
      CheckPageClassification(&omnibox::IsOtherWebPage),
      ClickUnfocusedOmniboxAndWaitForZeroSuggestDropdown(),
      WaitForWebUIInputValue(display_url),
      InAnyContext(CheckWebUIInputSelection(0, display_url.length())),

      // 2. Press Escape twice to first close the dropdown and then blur the
      // omnibox and dismiss the popup. Wait for the popup to hold activation
      // and send the second Escape via `SendPopupKeyPress()`, which doesn't
      // need the popup to remain visible, so the OS event queue drains
      // cleanly even as the popup hides.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      WaitForAutocompleteResultEmpty(), WaitForPopupActive(),
      WaitForPopupTransitionLockout(),
      SendPopupKeyPress(ui::VKEY_ESCAPE, ui::EF_NONE), WaitForPopupDismissed(),
      WaitForPopupState(OmniboxPopupState::kNone),
      UninstrumentWebContents(kPopupWebView), WaitForOmniboxFocus(false),
      WaitForPopupTransitionLockout(), WaitForPopupHandlerReady(),
      CheckAutocompleteResultEmpty(),

      // 3. Press Ctrl+L / Cmd+L from the page after Escape blur: the popup
      // reopens focused with `full_url` selected and zero-prefix suggestions
      // showing.
      WaitForBrowserWidgetActive(),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_L,
                   ui::EF_PLATFORM_ACCELERATOR),
      WaitForPopupReady(), WaitForPopupActive(),
      CheckUserInputInProgress(false), WaitForWebUIInputValue(full_url),
      InAnyContext(CheckWebUIInputSelection(0, full_url.length())),
      WaitForZeroSuggestDropdown());
}

#if defined(USE_AURA)
// Verifies that holding Ctrl from the page through Ctrl+L and then Enter
// searches for the draft, like the native omnibox, instead of adding 'www.' and
// '.com' like Ctrl+Enter. The omnibox doesn't see the Ctrl press, which the
// page had focus for. Sends the keys with `ui::test::EventGenerator`, since
// `SendKeyPress()` presses and releases Ctrl around each key, so it can't hold
// Ctrl while focus moves to the omnibox. Aura only, since the keys go to Aura
// root windows, and on Mac, Cmd+L focuses the omnibox instead.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       CtrlLFromPageThenEnterWithCtrlHeldSearches) {
  RunTestSequence(
      // Type a query, then click the page, keeping it as an unfocused draft.
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("a"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      ClickWebPageBody(kTab1),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      WaitForPopupShown(), WaitForVisibleOmniboxUnfocused(),
      WaitForPopupTransitionLockout(),
      // Press Ctrl with the page focused, then L, which focuses the omnibox and
      // selects the draft.
      Do([this]() {
        ui::test::EventGenerator generator(
            BrowserView::GetBrowserViewForBrowser(browser())
                ->GetNativeWindow()
                ->GetRootWindow());
        generator.PressKey(ui::VKEY_CONTROL, ui::EF_NONE);
        generator.PressAndReleaseKey(ui::VKEY_L, ui::EF_CONTROL_DOWN);
      }),
      WaitForPopupActive(), WaitForOmniboxFocus(true),
      InAnyContext(WaitForWebUIInputValue("a")),
      InAnyContext(WaitForWebUIInputAllSelected()),
      // Still holding Ctrl, press Enter in the omnibox, then release Ctrl.
      Do([this]() {
        views::Widget* popup_widget = GetPopupActivationWidget(browser());
        ASSERT_TRUE(popup_widget);
        ui::test::EventGenerator generator(
            popup_widget->GetNativeWindow()->GetRootWindow());
        generator.PressAndReleaseKey(ui::VKEY_RETURN, ui::EF_CONTROL_DOWN);
        generator.ReleaseKey(ui::VKEY_CONTROL, ui::EF_NONE);
      }),
      WaitForGoogleSearch(kTab1, {{"q", "a"}}));
}
#endif  // defined(USE_AURA)

// Verifies that text typed into the omnibox at startup reaches WebUI, whether
// or not the popup is ready yet. On the Views toolbar,
// `NativeFocusHandoffKeepsDraftAndSelection` forces the not-ready case.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ColdStartTypingHandoffToWebUI) {
  RunTestSequence(
      WaitForBrowserActive(), InstrumentTab(kTab1), Do([this]() {
        // Go through `LocationBar` rather than `LocationBarView`: with the
        // WebUI toolbar there is no `LocationBarView`, and
        // `BrowserView::GetLocationBarView()` returns null.
        auto* location_bar =
            BrowserWindow::FromBrowser(browser())->GetLocationBar();
        location_bar->FocusLocation(/*is_user_initiated=*/false,
                                    /*clear_focus_if_failed=*/false);
        location_bar->GetOmniboxView()->SetUserText(u"chromium");
        if (auto* popup_view = location_bar->GetOmniboxPopupView()) {
          popup_view->SyncNativeStateToWebUI(/*query_zps=*/false,
                                             /*show_full_url=*/false);
        }
      }),
      WaitForPopupShown(),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      InAnyContext(WaitForWebUIInputValue("chromium")),
      InAnyContext(CheckJsResultAt(
          kPopupWebView, kWebUIInput,
          "el => `${el.value}|${el.selectionStart}|${el.selectionEnd}`",
          "chromium|8|8")));
}

// Verifies that a selection made in the omnibox at startup reaches WebUI,
// whether or not the popup is ready yet. On the Views toolbar,
// `NativeFocusHandoffKeepsDraftAndSelection` forces the not-ready case.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ColdStartSelectionHandoffToWebUI) {
  RunTestSequence(
      WaitForBrowserActive(), InstrumentTab(kTab1), Do([this]() {
        // Go through `LocationBar` rather than `LocationBarView`: with the
        // WebUI toolbar there is no `LocationBarView`, and
        // `BrowserView::GetLocationBarView()` returns null.
        auto* location_bar =
            BrowserWindow::FromBrowser(browser())->GetLocationBar();
        location_bar->FocusLocation(/*is_user_initiated=*/false,
                                    /*clear_focus_if_failed=*/false);
        auto* omnibox_view = location_bar->GetOmniboxView();
        omnibox_view->SetUserText(u"chromium");
        omnibox_view->SetSelectionBounds(gfx::Range(0, 4));
        if (auto* popup_view = location_bar->GetOmniboxPopupView()) {
          popup_view->SyncNativeStateToWebUI(/*query_zps=*/false,
                                             /*show_full_url=*/false);
        }
      }),
      WaitForPopupShown(),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      InAnyContext(WaitForWebUIInputValue("chromium")),
      InAnyContext(CheckJsResultAt(
          kPopupWebView, kWebUIInput,
          "el => `${el.value}|${el.selectionStart}|${el.selectionEnd}`",
          "chromium|0|4")));
}

// Verifies that handing off focus from the native omnibox textfield to the
// WebUI omnibox keeps the draft, selection, and autocomplete results, rather
// than blurring the omnibox. `LocationBarView::OnFullWebUiOmniboxReady()` does
// this when the user types in a new window before the popup is ready. The popup
// is already ready here, so this restores the native textfield's pre-ready
// focus state and then calls it again.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       NativeFocusHandoffKeepsDraftAndSelection) {
  if (!BrowserView::GetBrowserViewForBrowser(browser())->GetLocationBarView()) {
    GTEST_SKIP() << "Only the Views toolbar has a native omnibox textfield.";
  }
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url = embedded_test_server()->GetURL("/title1.html");

  RunTestSequence(
      WaitForBrowserActive(), AddInstrumentedTab(kTab1, url),
      WaitForWebContentsReady(kTab1), WaitForBrowserWidgetActive(),
      PollUntil(
          [this]() {
            return BrowserView::GetBrowserViewForBrowser(browser())
                ->GetLocationBarView()
                ->IsFullWebUiOmniboxReady();
          },
          "WaitForFullWebUiOmniboxReady"),
      CheckPopupState(OmniboxPopupState::kNone), Do([this]() {
        LocationBarView* location_bar_view =
            BrowserView::GetBrowserViewForBrowser(browser())
                ->GetLocationBarView();
        OmniboxViewViews* omnibox_view = location_bar_view->omnibox_view();
        // Focus the native textfield and type a draft into it, as happens
        // while WebUI is loading.
        location_bar_view->SetFocusBehavior(views::View::FocusBehavior::NEVER);
        omnibox_view->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
        omnibox_view->RequestFocus();
        ASSERT_TRUE(omnibox_view->HasFocus());
        omnibox_view->SetUserText(u"chromium");
        omnibox_view->SetSelectionBounds(gfx::Range(0, 4));
        const AutocompleteController* autocomplete_controller =
            GetOmniboxControllerForTest()->autocomplete_controller();
        ASSERT_FALSE(autocomplete_controller->result().empty());

        // Run the handoff itself. The popup is already ready, so this takes
        // the same path as when it first becomes ready.
        location_bar_view->OnFullWebUiOmniboxReady();

        // Blurring the omnibox would have stopped autocomplete and cleared
        // its results.
        EXPECT_FALSE(autocomplete_controller->result().empty());
        EXPECT_TRUE(GetOmniboxControllerForTest()
                        ->edit_model()
                        ->user_input_in_progress());
        // The native textfield tail-elides again, as it does while unfocused.
        EXPECT_EQ(gfx::ELIDE_TAIL, views::TextfieldTestApi(omnibox_view)
                                       .GetRenderText()
                                       ->elide_behavior());
      }),
      WaitForPopupReady(), CheckPopupState(OmniboxPopupState::kFull),
      InAnyContext(WaitForWebUIInputValue("chromium")),
      InAnyContext(CheckWebUIInputSelection(0, 4)));
}

// Verifies that clicking the page while the native omnibox textfield has focus
// still blurs the omnibox, so the handoff early return in
// `OmniboxViewViews::OnBlur()` only covers focus moving to `LocationBarView`.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       PageClickStillBlursNativeOmnibox) {
  if (!BrowserView::GetBrowserViewForBrowser(browser())->GetLocationBarView()) {
    GTEST_SKIP() << "Only the Views toolbar has a native omnibox textfield.";
  }
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url = embedded_test_server()->GetURL("/title1.html");

  RunTestSequence(
      WaitForBrowserActive(), AddInstrumentedTab(kTab1, url),
      WaitForWebContentsReady(kTab1), WaitForBrowserWidgetActive(),
      PollUntil(
          [this]() {
            return BrowserView::GetBrowserViewForBrowser(browser())
                ->GetLocationBarView()
                ->IsFullWebUiOmniboxReady();
          },
          "WaitForFullWebUiOmniboxReady"),
      CheckPopupState(OmniboxPopupState::kNone), Do([this]() {
        LocationBarView* location_bar_view =
            BrowserView::GetBrowserViewForBrowser(browser())
                ->GetLocationBarView();
        OmniboxViewViews* omnibox_view = location_bar_view->omnibox_view();
        // Focus the native textfield and type a draft into it, as happens
        // while WebUI is loading.
        location_bar_view->SetFocusBehavior(views::View::FocusBehavior::NEVER);
        omnibox_view->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
        omnibox_view->RequestFocus();
        ASSERT_TRUE(omnibox_view->HasFocus());
        omnibox_view->SetUserText(u"chromium");
        omnibox_view->SetSelectionBounds(gfx::Range(0, 4));
        ASSERT_TRUE(GetOmniboxControllerForTest()->edit_model()->has_focus());
      }),
      // Leave the omnibox the way a user does, by clicking the page.
      ClickWebPageBody(kTab1), WaitForEditModelFocus(false),
      CheckNativeOmniboxViewUnfocused(), Do([this]() {
        LocationBarView* location_bar_view =
            BrowserView::GetBrowserViewForBrowser(browser())
                ->GetLocationBarView();
        // A real blur collapses the selection.
        EXPECT_TRUE(
            location_bar_view->omnibox_view()->GetSelectedRange().is_empty());
        location_bar_view->UpdateFocusBehavior(
            location_bar_view->is_toolbar_visible());
      }));
}

// Verifies that when a user types a draft in the omnibox and then navigates the
// active page (e.g. by clicking a link), the popup is dismissed, user input in
// progress is cleared, and the omnibox displays the new page's URL.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       PageNavigationWithDraftDismissesPopup) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url_a = embedded_test_server()->GetURL("/title1.html");
  const GURL url_b = embedded_test_server()->GetURL("/title2.html");

  RunTestSequence(
      // Open Tab 1 at page A and focus Omnibox to open WebUI popup.
      OpenInitialTabAndFocusOmnibox(kTab1, url_a),
      // Type a draft into the WebUI input.
      InputWebUIText("foo"),
      // Verify popup is open and user input is in progress.
      WaitForPopupState(OmniboxPopupState::kFull),
      CheckUserInputInProgress(true),
      // Click into the page body to unfocus the Omnibox.
      ClickWebPageBody(kTab1), WaitForVisibleOmniboxUnfocused(),
      // Trigger a renderer-initiated navigation to page B.
      InAnyContext(ExecuteJs(
          kTab1, base::StringPrintf("() => { window.location.href = '%s'; }",
                                    url_b.spec().c_str()))),
      WaitForWebContentsNavigation(kTab1, url_b),
      // Verify browser-side state: popup is dismissed, draft is discarded,
      // and Omnibox text reflects page B.
      WaitForPopupDismissed(), WaitForPopupState(OmniboxPopupState::kNone),
      CheckUserInputInProgress(false),
      CheckResult(
          [this]() {
            return GetOmniboxControllerForTest()
                       ->edit_model()
                       ->GetPermanentDisplayText()
                       .find(u"title2.html") != std::u16string::npos;
          },
          true, "PermanentDisplayTextShowsPageB"),
      CheckResult(
          [this]() {
            auto* location_bar =
                BrowserWindow::FromBrowser(browser())->GetLocationBar();
            return location_bar->GetOmniboxView()->GetText().find(
                       u"title2.html") != std::u16string::npos;
          },
          true, "OmniboxShowsPageB"));
}

// Verifies that when a navigation occurs while the omnibox is focused (the user
// is actively typing), the draft is NOT dismissed, popup remains kFull, and
// user_input_in_progress remains true (crbug.com/527512550).
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       PageNavigationWhileOmniboxFocusedKeepsDraft) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url_a = embedded_test_server()->GetURL("/title1.html");
  const GURL url_b = embedded_test_server()->GetURL("/title2.html");

  RunTestSequence(
      // Open Tab 1 at page A and focus Omnibox to open WebUI popup.
      OpenInitialTabAndFocusOmnibox(kTab1, url_a),
      // Type a draft into the WebUI input without unfocusing.
      InputWebUIText("foo"),
      // Verify popup is open, draft is in progress, and omnibox is focused.
      WaitForPopupState(OmniboxPopupState::kFull),
      CheckUserInputInProgress(true), WaitForOmniboxFocus(true),
      // Trigger a page navigation from script while omnibox keeps focus.
      InAnyContext(ExecuteJs(
          kTab1, base::StringPrintf("() => { window.location.href = '%s'; }",
                                    url_b.spec().c_str()))),
      WaitForWebContentsNavigation(kTab1, url_b),
      // Verify popup state remains kFull, draft is still in progress, and focus
      // is retained.
      CheckPopupState(OmniboxPopupState::kFull), CheckUserInputInProgress(true),
      CheckOmniboxFocus(true));
}

// Verifies that a same-document navigation to a new URL (e.g. clicking a link
// in a single-page app, which calls history.pushState) after clicking into the
// page dismisses the popup, discards the draft, and shows the new URL.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       SameDocumentNavigationWithDraftDismissesPopup) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url_a = embedded_test_server()->GetURL("/title1.html");

  RunTestSequence(
      // Open Tab 1 at page A and focus Omnibox to open WebUI popup.
      OpenInitialTabAndFocusOmnibox(kTab1, url_a),
      // Type a draft into the WebUI input.
      InputWebUIText("foo"),
      // Verify popup is open and user input is in progress.
      WaitForPopupState(OmniboxPopupState::kFull),
      CheckUserInputInProgress(true),
      // Click into the page body to unfocus the Omnibox.
      ClickWebPageBody(kTab1), WaitForVisibleOmniboxUnfocused(),
      // Trigger a same-document navigation to a new URL (history.pushState).
      InAnyContext(ExecuteJs(
          kTab1, "() => { window.history.pushState({}, '', '#fragment'); }")),
      // Wait for the browser to commit the navigation, so the checks below
      // run after it has been processed.
      PollUntil(
          [this, url_a]() {
            return browser()
                       ->tab_strip_model()
                       ->GetActiveWebContents()
                       ->GetLastCommittedURL() == url_a.Resolve("#fragment");
          },
          "WaitForSameDocumentNavigationCommitted"),
      // Verify the popup is dismissed, the draft is discarded, and the omnibox
      // shows the new URL.
      WaitForPopupDismissed(), WaitForPopupState(OmniboxPopupState::kNone),
      CheckUserInputInProgress(false),
      CheckResult(
          [this]() {
            auto* location_bar =
                BrowserWindow::FromBrowser(browser())->GetLocationBar();
            return location_bar->GetOmniboxView()->GetText().find(
                       u"#fragment") != std::u16string::npos;
          },
          true, "OmniboxShowsNewUrl"));
}

// Verifies that a same-document navigation that keeps the URL (e.g.
// history.replaceState with the current URL) after clicking into the page does
// NOT dismiss the popup or discard the draft.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       SameUrlSameDocumentNavigationWithDraftKeepsPopup) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url_a = embedded_test_server()->GetURL("/title1.html");
  std::unique_ptr<content::TestNavigationObserver> navigation_observer;

  RunTestSequence(
      // Open Tab 1 at page A and focus Omnibox to open WebUI popup.
      OpenInitialTabAndFocusOmnibox(kTab1, url_a),
      // Type a draft into the WebUI input.
      InputWebUIText("foo"),
      // Verify popup is open and user input is in progress.
      WaitForPopupState(OmniboxPopupState::kFull),
      // Click into the page body to unfocus the Omnibox.
      ClickWebPageBody(kTab1), WaitForVisibleOmniboxUnfocused(),
      Do([this, &navigation_observer]() {
        navigation_observer = std::make_unique<content::TestNavigationObserver>(
            browser()->tab_strip_model()->GetActiveWebContents());
      }),
      // Trigger a same-document navigation that keeps the URL.
      InAnyContext(ExecuteJs(
          kTab1,
          "() => { window.history.replaceState({}, '', location.href); }")),
      // Wait for the browser to commit the navigation, so the checks below
      // run after it has been processed.
      Do([&navigation_observer]() {
        navigation_observer->Wait();
        EXPECT_TRUE(navigation_observer->last_navigation_succeeded());
      }),
      // Verify popup state remains kFull and user input remains in progress.
      CheckPopupState(OmniboxPopupState::kFull), CheckUserInputInProgress(true),
      CheckVisibleOmniboxUnfocused());
}

// macOS and ChromeOS keep the location bar drawn in fullscreen (immersive
// mode), so the popup isn't closed there.
#if !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_CHROMEOS)
// Verifies that entering fullscreen closes the popup and blurs the omnibox,
// keeping the draft, and that leaving fullscreen reopens the popup with it.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FullscreenClosesPopupAndReopensForDraft) {
  if (IsWebUIToolbarEnabled()) {
    GTEST_SKIP()
        << "TODO(crbug.com/577150359): With the WebUI toolbar, the popup "
           "isn't closed in fullscreen or reopened after.";
  }
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("test draft"), WaitForWebUIInputValue("test draft"),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForPopupHidden(), WaitForPopupState(OmniboxPopupState::kNone),
      CheckUserInputInProgress(true), WaitForOmniboxFocus(false),
      UninstrumentWebContents(kPopupWebView),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForPopupShown(), WaitForPopupState(OmniboxPopupState::kFull),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      WaitForWebUIInputValue("test draft"), WaitForVisibleOmniboxUnfocused());
}

// Verifies that entering fullscreen keeps the inline autocompletion as part of
// the draft, so that leaving fullscreen reopens the popup with it.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FullscreenKeepsInlineAutocompletionInDraft) {
  if (IsWebUIToolbarEnabled()) {
    GTEST_SKIP()
        << "TODO(crbug.com/577150359): With the WebUI toolbar, the popup "
           "isn't closed in fullscreen or reopened after.";
  }
  AddTypedUrlToHistory(GURL("http://example.com/"));
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      ClearWebUIText(),
      // Typing "exa" inline autocompletes "example.com".
      TypeWebUITextWithKeyPresses("exa"),
      InAnyContext(WaitForWebUIInputValue("example.com")),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForPopupState(OmniboxPopupState::kNone),
      CheckUserInputInProgress(true), WaitForOmniboxFocus(false),
      UninstrumentWebContents(kPopupWebView),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForPopupState(OmniboxPopupState::kFull),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      WaitForWebUIInputValue("example.com"));
}

// Verifies that switching to a tab with a draft in fullscreen doesn't show the
// popup, and that leaving fullscreen does.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FullscreenTabSwitchKeepsPopupClosedUntilExit) {
  if (IsWebUIToolbarEnabled()) {
    GTEST_SKIP()
        << "TODO(crbug.com/577150359): With the WebUI toolbar, the popup "
           "isn't closed in fullscreen or reopened after.";
  }
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("test draft"), WaitForWebUIInputValue("test draft"),
      AddInstrumentedTab(kTab2, GURL("about:blank")),
      WaitForWebContentsReady(kTab2), UninstrumentWebContents(kPopupWebView),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForPopupState(OmniboxPopupState::kNone),
      // `kTab1` is at index 1, after the browser's initial tab.
      Do([this]() { browser()->tab_strip_model()->ActivateTabAt(1); }),
      WaitForPopupTransitionLockout(),
      CheckPopupState(OmniboxPopupState::kNone), CheckUserInputInProgress(true),
      CheckResult([this]() { return IsPopupVisible(browser()); }, false,
                  "PopupWidgetHidden"),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForPopupShown(), WaitForPopupState(OmniboxPopupState::kFull),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      WaitForWebUIInputValue("test draft"));
}

// Verifies that a page navigation in fullscreen ends the edit session of a
// draft kept while the popup was closed, so it doesn't reopen after fullscreen.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FullscreenNavigationDiscardsDraft) {
  if (IsWebUIToolbarEnabled()) {
    GTEST_SKIP()
        << "TODO(crbug.com/577150359): With the WebUI toolbar, the popup "
           "isn't closed in fullscreen or reopened after.";
  }
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url_a = embedded_test_server()->GetURL("/title1.html");
  const GURL url_b = embedded_test_server()->GetURL("/title2.html");

  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, url_a), InputWebUIText("foo"),
      WaitForPopupState(OmniboxPopupState::kFull),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForPopupState(OmniboxPopupState::kNone),
      CheckUserInputInProgress(true),
      InAnyContext(ExecuteJs(
          kTab1, base::StringPrintf("() => { window.location.href = '%s'; }",
                                    url_b.spec().c_str()))),
      WaitForWebContentsNavigation(kTab1, url_b),
      CheckUserInputInProgress(false),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForPopupTransitionLockout(),
      CheckPopupState(OmniboxPopupState::kNone),
      CheckResult(
          [this]() {
            auto* location_bar =
                BrowserWindow::FromBrowser(browser())->GetLocationBar();
            return location_bar->GetOmniboxView()->GetText().find(
                       u"title2.html") != std::u16string::npos;
          },
          true, "OmniboxShowsPageB"));
}
#endif  // !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_CHROMEOS)

// ChromeOS keeps a draft popup open in fullscreen.
#if !BUILDFLAG(IS_CHROMEOS)
// Verifies that a fullscreen transition closes a popup kept open for an
// unfocused draft, keeping the draft, and that the popup reopens unfocused once
// it can show again: after the transition on macOS, where the location bar
// stays drawn, and after leaving fullscreen elsewhere.
// TODO(crbug.com/567689883): Consistently fails on Mac13 Tests.
#if BUILDFLAG(IS_MAC)
#define MAYBE_FullscreenClosesUnfocusedDraftPopupAndReopensIt \
  DISABLED_FullscreenClosesUnfocusedDraftPopupAndReopensIt
#else
#define MAYBE_FullscreenClosesUnfocusedDraftPopupAndReopensIt \
  FullscreenClosesUnfocusedDraftPopupAndReopensIt
#endif
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       MAYBE_FullscreenClosesUnfocusedDraftPopupAndReopensIt) {
  if (IsWebUIToolbarEnabled()) {
    GTEST_SKIP()
        << "TODO(crbug.com/577150359): With the WebUI toolbar, the popup "
           "isn't closed in fullscreen or reopened after.";
  }
  [[maybe_unused]] bool is_mac = BUILDFLAG(IS_MAC);
  bool saw_close = false;
  base::CallbackListSubscription subscription;
  auto* const popup_state_manager =
      BrowserView::GetBrowserViewForBrowser(browser())
          ->GetLocationBarView()
          ->GetOmniboxController()
          ->popup_state_manager();
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("test draft"), WaitForWebUIInputValue("test draft"),
      ClickWebPageBody(kTab1), WaitForVisibleOmniboxUnfocused(),
      CheckPopupState(OmniboxPopupState::kFull), Do([&]() {
        subscription = popup_state_manager->AddPopupStateChangedCallback(
            base::BindLambdaForTesting(
                [&](OmniboxPopupState old_state, OmniboxPopupState new_state) {
                  if (new_state == OmniboxPopupState::kNone) {
                    saw_close = true;
                  }
                }));
      }),
      UninstrumentWebContents(kPopupWebView),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      CheckResult([&]() { return saw_close; }, true,
                  "PopupClosedEnteringFullscreen"),
      CheckUserInputInProgress(true),
      WaitForPopupState(is_mac ? OmniboxPopupState::kFull
                               : OmniboxPopupState::kNone),
      Do([&]() { saw_close = false; }),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForPopupState(OmniboxPopupState::kFull),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      WaitForWebUIInputValue("test draft"), WaitForVisibleOmniboxUnfocused(),
      CheckResult([&]() { return saw_close; }, BUILDFLAG(IS_MAC),
                  "PopupClosedExitingFullscreenOnMac"));
}

// Verifies that leaving fullscreen doesn't reopen a popup closed without a
// draft.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FullscreenKeepsPopupClosedWithoutDraft) {
  if (IsWebUIToolbarEnabled()) {
    GTEST_SKIP()
        << "TODO(crbug.com/577150359): With the WebUI toolbar, the popup "
           "isn't closed in fullscreen or reopened after.";
  }
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      ClickWebPageBody(kTab1), WaitForPopupHidden(),
      UninstrumentWebContents(kPopupWebView), WaitForOmniboxFocus(false),
      CheckUserInputInProgress(false),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      Do([this]() { ui_test_utils::ToggleFullscreenModeAndWait(browser()); }),
      WaitForPopupTransitionLockout(),
      CheckPopupState(OmniboxPopupState::kNone),
      CheckResult([this]() { return IsPopupVisible(browser()); }, false,
                  "PopupWidgetHidden"));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_MAC)
// Verifies that tab fullscreen, which hides the toolbar, keeps a popup closed
// for an unfocused draft, keeping the draft, and that the popup reopens
// unfocused once tab fullscreen exits.
// TODO(crbug.com/585294336): Flaky on Mac.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       DISABLED_TabFullscreenKeepsDraftPopupClosedUntilExit) {
  if (IsWebUIToolbarEnabled()) {
    GTEST_SKIP()
        << "TODO(crbug.com/577150359): With the WebUI toolbar, the popup "
           "isn't closed in fullscreen or reopened after.";
  }
  auto set_tab_fullscreen = [this](bool fullscreen) {
    content::WebContents* const web_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    FullscreenController* const fullscreen_controller =
        ExclusiveAccessManager::From(browser())->fullscreen_controller();
    ui_test_utils::FullscreenWaiter waiter(browser(),
                                           {.tab_fullscreen = fullscreen});
    if (fullscreen) {
      fullscreen_controller->EnterFullscreenModeForTab(
          web_contents->GetPrimaryMainFrame());
    } else {
      fullscreen_controller->ExitFullscreenModeForTab(web_contents);
    }
    waiter.Wait();
    // The waiter can return as soon as tab fullscreen is requested. Wait for
    // the window transition too, which is when `BrowserView` calls
    // `ReshowPopup()`.
    base::RunLoop run_loop(base::RunLoop::Type::kNestableTasksAllowed);
    fullscreen_controller->RunOrDeferUntilTransitionIsComplete(
        run_loop.QuitClosure());
    run_loop.Run();
  };
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("test draft"), WaitForWebUIInputValue("test draft"),
      ClickWebPageBody(kTab1), WaitForVisibleOmniboxUnfocused(),
      CheckPopupState(OmniboxPopupState::kFull),
      UninstrumentWebContents(kPopupWebView),
      Do([&]() { set_tab_fullscreen(true); }), WaitForPopupTransitionLockout(),
      CheckPopupState(OmniboxPopupState::kNone), CheckUserInputInProgress(true),
      Do([&]() { set_tab_fullscreen(false); }),
      WaitForPopupState(OmniboxPopupState::kFull),
      InAnyContext(
          InstrumentNonTabWebView(kPopupWebView, GetActivePopupWebView())),
      WaitForWebUIInputValue("test draft"), WaitForVisibleOmniboxUnfocused());
}
#endif  // BUILDFLAG(IS_MAC)

// Verifies that opening the find bar (Ctrl/Cmd+F) while the omnibox is focused
// blurs the omnibox, closes the popup, and sends key presses to the find bar,
// as with the Views omnibox. See crbug.com/566211508.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FindBarTakesFocusAndKeyPresses) {
  base::AutoReset<bool> disable_animations =
      FindBarHost::SetEnableAnimationsForTesting(false);

  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      OpenFindBarFromKeyboard(),
      // The omnibox is blurred and the popup closes.
      WaitForPopupDismissed(), WaitForPopupState(OmniboxPopupState::kNone),
      // The browser window, not the popup, holds activation, so key presses
      // reach the find bar.
      WaitForBrowserWidgetActive(), CheckFindBarFocused(),
      // Type into the find bar. chrome://version/ contains an "a".
      SendKeyPress(kBrowserViewElementId, ui::VKEY_A, ui::EF_NONE),
      WaitForFindMatch(u"a"));
}

// Verifies that the find bar keeps focus when opened right after a new tab
// focused the omnibox. On Aura, switching tabs while the popup holds activation
// makes the browser window restore the tab's stored focus when it's next
// activated, which focusing the find bar does.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FindBarAfterNewTabKeepsFocus) {
  base::AutoReset<bool> disable_animations =
      FindBarHost::SetEnableAnimationsForTesting(false);

  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      // Open a new tab, which focuses its omnibox, while the popup is active.
      AddInstrumentedTab(kTab2, GURL(chrome::kChromeUINewTabURL)),
      WaitForWebContentsReady(kTab2), WaitForPopupTransitionLockout(),
      WaitForPopupActive(), OpenFindBarFromKeyboard(), WaitForPopupDismissed(),
      WaitForBrowserWidgetActive(),
      // The find bar still has focus once the activation has settled.
      WaitForPopupTransitionLockout(), CheckFindBarFocused());
}

// Verifies that a draft keeps the popup open, unfocused, while the find bar has
// focus, and that the draft is kept.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FindBarWithDraftTakesFocusAndKeepsDraft) {
  base::AutoReset<bool> disable_animations =
      FindBarHost::SetEnableAnimationsForTesting(false);

  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("draft"), CheckUserInputInProgress(true),
      OpenFindBarFromKeyboard(),
      // The omnibox is blurred, but the draft keeps the popup open.
      WaitForVisibleOmniboxUnfocused(),
      WaitForPopupState(OmniboxPopupState::kFull), WaitForBrowserWidgetActive(),
      CheckFindBarFocused(), CheckUserInputInProgress(true),
      CheckResult(
          [this]() {
            return GetOmniboxControllerForTest()->edit_model()->user_text();
          },
          std::u16string(u"draft"), "CheckDraftKept"));
}

// Verifies that choosing Find from the app menu while a draft keeps the popup
// open leaves focus on the find bar after the menu closes.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       FindBarFromAppMenuWithDraftKeepsFocus) {
  base::AutoReset<bool> disable_animations =
      FindBarHost::SetEnableAnimationsForTesting(false);
  const ui::ElementContext browser_context =
      BrowserView::GetBrowserViewForBrowser(browser())->GetElementContext();

  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("draft"), CheckUserInputInProgress(true),
      InContext(browser_context, MoveMouseTo(kToolbarAppMenuButtonElementId)),
      InPopupContext(ClickMouse()),
      InAnyContext(WaitForShow(AppMenuModel::kMoreToolsMenuItem)),
      // A menu command runs before `AppMenuClosed()`, so show the find bar,
      // then close the menu.
      Do([this]() { FindBarController::From(browser())->Show(); }),
      Check(
          []() {
            views::MenuController* menu =
                views::MenuController::GetActiveInstance();
            if (!menu) {
              return false;
            }
            menu->Cancel(views::MenuController::ExitType::kAll);
            return true;
          },
          "CloseAppMenu"),
      InAnyContext(WaitForHide(AppMenuModel::kMoreToolsMenuItem)),
      // The draft keeps the popup open, but the find bar keeps focus.
      WaitForVisibleOmniboxUnfocused(),
      WaitForPopupState(OmniboxPopupState::kFull), WaitForBrowserWidgetActive(),
      CheckFindBarFocused(), CheckUserInputInProgress(true));
}

class FullWebUIOmniboxDesktopWidgetEnabledInteractiveTest
    : public FullWebUIOmniboxInteractiveTest {
 public:
  FullWebUIOmniboxDesktopWidgetEnabledInteractiveTest()
      : FullWebUIOmniboxInteractiveTest(/*enable_desktop_widget=*/true) {}
};

class FullWebUIOmniboxDesktopWidgetDisabledInteractiveTest
    : public FullWebUIOmniboxInteractiveTest {
 public:
  FullWebUIOmniboxDesktopWidgetDisabledInteractiveTest()
      : FullWebUIOmniboxInteractiveTest(/*enable_desktop_widget=*/false) {}
};

IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxDesktopWidgetEnabledInteractiveTest,
                       FindBarFocusRestoreOnTabSwitch) {
  RunFindBarFocusRestoreOnTabSwitchTest();
}

IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxDesktopWidgetDisabledInteractiveTest,
                       FindBarFocusRestoreOnTabSwitch) {
  RunFindBarFocusRestoreOnTabSwitchTest();
}

IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxDesktopWidgetEnabledInteractiveTest,
                       NavigateMovesFocusToWebContents) {
  RunNavigateMovesFocusToWebContentsTest();
}

IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxDesktopWidgetDisabledInteractiveTest,
                       NavigateMovesFocusToWebContents) {
  RunNavigateMovesFocusToWebContentsTest();
}

INSTANTIATE_TEST_SUITE_P(All,
                         FullWebUIOmniboxDesktopWidgetEnabledInteractiveTest,
                         PopupWidgetTestParams(),
                         &FullWebUIOmniboxTestParamsName);

INSTANTIATE_TEST_SUITE_P(All,
                         FullWebUIOmniboxDesktopWidgetDisabledInteractiveTest,
                         PopupWidgetTestParams(),
                         &FullWebUIOmniboxTestParamsName);

#if defined(USE_AURA)
// Verifies that right-clicking the page while the omnibox is focused on the New
// Tab Page blurs the omnibox and focuses the page, as with the Views omnibox on
// Aura, and that the browser window keeps activation while the page's context
// menu is shown. If the popup took activation back before the menu was shown, a
// click on a menu item (e.g. "Inspect") would reactivate the browser window and
// cancel the menu before its command ran. See crbug.com/580819291.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       RightClickPageOnNtpBlursOmniboxAndKeepsContextMenu) {
  auto is_browser_widget_active = [this]() {
    return BrowserView::GetBrowserViewForBrowser(browser())
        ->GetWidget()
        ->IsActive();
  };
  auto is_page_focused = [this]() {
    auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
    return browser_view->GetFocusManager()->GetFocusedView() ==
           browser_view->GetActiveContentsWebView();
  };
  RunTestSequence(
      FocusOmniboxOnInitialNtp(kTab1), WaitForPopupActive(),
      MoveMouseTo(ContentsWebView::kContentsWebViewElementId,
                  base::BindOnce([](ui::TrackedElement* el) {
                    const gfx::Rect bounds = el->GetScreenBounds();
                    return gfx::Point(bounds.x() + 20, bounds.bottom() - 20);
                  })),
      ClickMouse(ui_controls::RIGHT),
      PollUntil([]() { return !!views::MenuController::GetActiveInstance(); },
                "WaitForPageContextMenuShown"),
      // The omnibox is blurred, and with no draft the popup closes.
      WaitForPopupDismissed(), WaitForPopupState(OmniboxPopupState::kNone),
      // Let any queued focus request for the popup run.
      WaitForPopupTransitionLockout(),
      CheckResult([]() { return !!views::MenuController::GetActiveInstance(); },
                  true, "PageContextMenuStillShown"),
      CheckResult(is_browser_widget_active, true, "BrowserWidgetActive"),
      CheckEditModelFocus(false), CheckNativeOmniboxViewUnfocused(),
      CheckResult(is_page_focused, true, "PageFocused"), Do([]() {
        views::MenuController::GetActiveInstance()->Cancel(
            views::MenuController::ExitType::kAll);
      }),
      PollUntil([]() { return !views::MenuController::GetActiveInstance(); },
                "WaitForPageContextMenuClosed"),
      // Closing the menu leaves the page focused, with the omnibox blurred.
      WaitForPopupTransitionLockout(),
      CheckResult(is_browser_widget_active, true,
                  "BrowserWidgetActiveAfterMenu"),
      CheckEditModelFocus(false), CheckPopupState(OmniboxPopupState::kNone),
      CheckResult(is_page_focused, true, "PageFocusedAfterMenu"));
}

// Verifies that right-clicking the page with an omnibox draft blurs the
// omnibox, while the draft keeps the popup open, as a left-click does.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       RightClickPageWithDraftBlursOmniboxAndKeepsDraft) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("draft"), CheckUserInputInProgress(true),
      MoveMouseTo(ContentsWebView::kContentsWebViewElementId,
                  base::BindOnce([](ui::TrackedElement* el) {
                    const gfx::Rect bounds = el->GetScreenBounds();
                    return gfx::Point(bounds.x() + 20, bounds.bottom() - 20);
                  })),
      ClickMouse(ui_controls::RIGHT),
      PollUntil([]() { return !!views::MenuController::GetActiveInstance(); },
                "WaitForPageContextMenuShown"),
      WaitForVisibleOmniboxUnfocused(),
      WaitForPopupState(OmniboxPopupState::kFull),
      CheckUserInputInProgress(true), Do([]() {
        views::MenuController::GetActiveInstance()->Cancel(
            views::MenuController::ExitType::kAll);
      }),
      PollUntil([]() { return !views::MenuController::GetActiveInstance(); },
                "WaitForPageContextMenuClosed"),
      WaitForWebUIInputValue("draft"));
}
#endif  // defined(USE_AURA)

// Fixture for walking the elements of the Full WebUI omnibox popup with Tab and
// Shift+Tab. With the history seeded in `SetUpOnMainThread()`, typing "title2"
// produces these matches, in this order:
//   [0] `kTypedText`: the search-what-you-typed default match. The AIM button
//       is shown next to it, since it is a search match.
//   [1] `kPastSearch`: a past search. It can be deleted, so it has a Remove
//       Suggestion button.
//   [2] `kSuggestion1`: a search suggestion from the test's fake suggest
//       server, without any buttons.
//   [3] `kSuggestion2`: a search suggestion from the test's fake suggest
//       server, without any buttons.
//   [4] `/title2.html`: a history URL. It can be deleted, so it has a Remove
//       Suggestion button, and since it's open in a tab it also has a
//       Switch-to-Tab action chip. It's not a search match, so the AIM button
//       is hidden while it's selected.
class FullWebUIOmniboxTabTraversalInteractiveTest
    : public FullWebUIOmniboxInteractiveTest {
 protected:
  using LineState = OmniboxPopupSelection::LineState;

  // The text typed into the omnibox, and the texts of matches [1] to [3].
  static constexpr char kTypedText[] = "title2";
  static constexpr char kPastSearch[] = "title2 history";
  static constexpr char kSuggestion1[] = "suggestion-1";
  static constexpr char kSuggestion2[] = "suggestion-2";

  // A stop in a Tab / Shift+Tab walk: the element a key press selects.
  struct Stop {
    // The selected match, and the element on it.
    size_t line;
    LineState state;
    // Whether the AIM button is visible.
    bool aim_visible;
    // The text in the input: the selected match's text, which stays in the
    // input while one of the match's buttons or the AIM button is focused.
    std::string input;
  };

  void SetUpOnMainThread() override {
    FullWebUIOmniboxInteractiveTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    page_url_ = embedded_test_server()->GetURL("/title2.html");

    // Make the profile eligible for AI Mode, so the AIM button is shown and
    // is part of the Tab order.
    auto* aim_service =
        AimEligibilityServiceFactory::GetForProfile(browser()->GetProfile());
    omnibox::AimEligibilityResponse aim_response;
    aim_response.set_is_eligible(true);
    std::string serialized_aim_response;
    aim_response.SerializeToString(&serialized_aim_response);
    aim_service->SetEligibilityResponseForDebugging(
        base::Base64Encode(serialized_aim_response));
    ASSERT_TRUE(
        base::test::RunUntil([&]() { return aim_service->IsAimEligible(); }));

    // Build the default search engine's results URL for `kPastSearch`, to
    // record it as a past search below.
    TemplateURLService* template_url_service =
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
    search_test_utils::WaitForTemplateURLServiceToLoad(template_url_service);
    const TemplateURL* default_provider =
        template_url_service->GetDefaultSearchProvider();
    ASSERT_TRUE(default_provider);
    const GURL search_url(default_provider->url_ref().ReplaceSearchTerms(
        TemplateURLRef::SearchTermsArgs(
            base::ASCIIToUTF16(std::string_view(kPastSearch))),
        template_url_service->search_terms_data()));

    // Seed history with a visit to `page_url_` (match [4]) and with
    // `kPastSearch` as a past search (match [1]), then wait for history to
    // finish writing so autocomplete sees both.
    history::HistoryService* history_service =
        HistoryServiceFactory::GetForProfile(
            browser()->GetProfile(), ServiceAccessType::EXPLICIT_ACCESS);
    ui_test_utils::WaitForHistoryToLoad(history_service);
    history_service->AddPage(page_url_, base::Time::Now(),
                             history::SOURCE_BROWSED);
    history_service->AddPage(search_url, base::Time::Now(),
                             history::SOURCE_BROWSED);
    history_service->SetKeywordSearchTermsForURL(
        search_url, default_provider->id(),
        base::ASCIIToUTF16(std::string_view(kPastSearch)));
    base::RunLoop flush_loop;
    history_service->FlushForTest(flush_loop.QuitClosure());
    flush_loop.Run();
  }

  // The text match [4] fills into the input: its URL without the scheme.
  std::string PageUrlFill() const {
    return base::StrCat(
        {page_url_.host(), ":", page_url_.port(), page_url_.path()});
  }

  // Opens `page_url_` in a tab, so match [4] gets a Switch-to-Tab action chip,
  // then focuses the omnibox on another tab, types `kTypedText`, and waits for
  // the five matches listed above with match [0] selected.
  auto OpenPopupWithMatches() {
    return Steps(
        WaitForBrowserActive(), AddInstrumentedTab(kTab1, page_url_),
        WaitForWebContentsReady(kTab1), WaitForPopupTransitionLockout(),
        AddInstrumentedTab(kTab2, GetTestPageUrl()),
        WaitForWebContentsReady(kTab2), FocusOmniboxAndWaitForPopupReady(),
        InAnyContext(WaitForElementToRender(kPopupWebView, kComposeButton)),
        InputWebUIText(kTypedText),
        // Wait for all five matches, including the buttons on match [1]
        // (Remove) and on match [4] (Switch to Tab and Remove), and for
        // autocomplete to finish so the matches don't change during the walk.
        WaitForJsConditionAt(
            kPopupWebView, kPopupSearchbox,
            "(el) => el && el.dropdownIsVisible && el.isAimButtonVisible && "
            "el.result?.matches?.length === 5 && "
            "el.result.matches[1].supportsDeletion && "
            "el.result.matches[4].actions?.length === 1 && "
            "el.result.matches[4].supportsDeletion"),
        PollUntil(
            [this]() {
              return GetOmniboxControllerForTest()
                  ->autocomplete_controller()
                  ->done();
            },
            "WaitForAutocompleteDone"),
        WaitForSelection({.line = 0,
                          .state = LineState::kNormal,
                          .aim_visible = true,
                          .input = kTypedText}));
  }

  // Waits until the WebUI and the browser select `stop`.
  MultiStep WaitForSelection(const Stop& stop) {
    MultiStep steps;
    AddStep(steps,
            WaitForJsConditionAt(
                kPopupWebView, kPopupSearchbox,
                base::StringPrintf(
                    "(el) => el && el.selection && el.selection.line === %zu "
                    "&& el.selection.state === %d && "
                    "!!el.isAimButtonVisible === %s",
                    stop.line, ToWebUISelectionState(stop.state),
                    stop.aim_visible ? "true" : "false")));
    if (stop.state == LineState::kFocusedButtonAim) {
      // `SearchboxHandler::SetPopupSelection()` only forwards selections the
      // edit model tracks (match-bound states, or the AIM button outside the
      // matches, i.e. on `kNoMatch`). The AIM button focused alongside a
      // match isn't one of those, so verify it on the WebUI side only.
      AddStep(steps, InAnyContext(CheckJsResultAt(
                         kPopupWebView, kPopupSearchbox,
                         "(el) => el.isAiModeVirtualFocused()", true)));
    } else {
      AddStep(steps, PollUntil(
                         [this, stop]() {
                           const auto selection = GetOmniboxControllerForTest()
                                                      ->edit_model()
                                                      ->GetPopupSelection();
                           return selection.line == stop.line &&
                                  selection.state == stop.state;
                         },
                         "WaitForEditModelPopupSelection"));
    }
    AddStep(steps, WaitForWebUIInputValue(stop.input));
    return steps;
  }

  // Presses Tab (or Shift+Tab if `reverse`) once for each of `stops`, and
  // waits for each to be selected in turn.
  auto PressTabThrough(bool reverse, const std::vector<Stop>& stops) {
    MultiStep steps;
    for (const Stop& stop : stops) {
      AddStep(steps, InAnyContext(SendKeyPress(
                         kPopupWebView, ui::VKEY_TAB,
                         reverse ? ui::EF_SHIFT_DOWN : ui::EF_NONE)));
      AddStep(steps, WaitForSelection(stop));
    }
    return steps;
  }

 private:
  // Returns the WebUI's `SelectionLineState` (searchbox.mojom) for `state`,
  // which numbers its states differently from `LineState`.
  static int ToWebUISelectionState(LineState state) {
    switch (state) {
      case LineState::kNormal:
        return 1;
      case LineState::kFocusedButtonAction:
        return 3;
      case LineState::kFocusedButtonRemoveSuggestion:
        return 4;
      case LineState::kFocusedButtonAim:
        return 5;
      default:
        NOTREACHED();
    }
  }

  GURL page_url_;
};

// Verifies that Tab walks forward through every element of the popup listed
// above (match rows, the AIM button, remove-suggestion buttons, and the
// Switch-to-Tab action chip), mirrors each selected match's text in the input,
// and wraps around from the last element to the first match.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxTabTraversalInteractiveTest,
                       TabTraversesAllPopupElementsForward) {
  RunTestSequence(OpenPopupWithMatches(),
                  PressTabThrough(
                      /*reverse=*/false,
                      {
                          {.line = 0,
                           .state = LineState::kFocusedButtonAim,
                           .aim_visible = true,
                           .input = kTypedText},
                          {.line = 1,
                           .state = LineState::kNormal,
                           .aim_visible = true,
                           .input = kPastSearch},
                          {.line = 1,
                           .state = LineState::kFocusedButtonRemoveSuggestion,
                           .aim_visible = true,
                           .input = kPastSearch},
                          {.line = 2,
                           .state = LineState::kNormal,
                           .aim_visible = true,
                           .input = kSuggestion1},
                          {.line = 3,
                           .state = LineState::kNormal,
                           .aim_visible = true,
                           .input = kSuggestion2},
                          {.line = 4,
                           .state = LineState::kNormal,
                           .aim_visible = false,
                           .input = PageUrlFill()},
                          {.line = 4,
                           .state = LineState::kFocusedButtonAction,
                           .aim_visible = false,
                           .input = PageUrlFill()},
                          {.line = 4,
                           .state = LineState::kFocusedButtonRemoveSuggestion,
                           .aim_visible = false,
                           .input = PageUrlFill()},
                          // Wraps around to the first match.
                          {.line = 0,
                           .state = LineState::kNormal,
                           .aim_visible = true,
                           .input = kTypedText},
                      }));
}

// Verifies that Shift+Tab walks backward through every element of the popup
// listed above, mirrors each selected match's text in the input, and wraps
// around from the first match to the last element.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxTabTraversalInteractiveTest,
                       ShiftTabTraversesAllPopupElementsBackward) {
  RunTestSequence(OpenPopupWithMatches(),
                  PressTabThrough(
                      /*reverse=*/true,
                      {
                          // Wraps around to the last element.
                          {.line = 4,
                           .state = LineState::kFocusedButtonRemoveSuggestion,
                           .aim_visible = false,
                           .input = PageUrlFill()},
                          {.line = 4,
                           .state = LineState::kFocusedButtonAction,
                           .aim_visible = false,
                           .input = PageUrlFill()},
                          {.line = 4,
                           .state = LineState::kNormal,
                           .aim_visible = false,
                           .input = PageUrlFill()},
                          {.line = 3,
                           .state = LineState::kNormal,
                           .aim_visible = true,
                           .input = kSuggestion2},
                          {.line = 2,
                           .state = LineState::kNormal,
                           .aim_visible = true,
                           .input = kSuggestion1},
                          {.line = 1,
                           .state = LineState::kFocusedButtonRemoveSuggestion,
                           .aim_visible = true,
                           .input = kPastSearch},
                          {.line = 1,
                           .state = LineState::kNormal,
                           .aim_visible = true,
                           .input = kPastSearch},
                          {.line = 0,
                           .state = LineState::kFocusedButtonAim,
                           .aim_visible = true,
                           .input = kTypedText},
                          {.line = 0,
                           .state = LineState::kNormal,
                           .aim_visible = true,
                           .input = kTypedText},
                      }));
}

INSTANTIATE_TEST_SUITE_P(All,
                         FullWebUIOmniboxTabTraversalInteractiveTest,
                         AllPopupHostTestParams(),
                         &FullWebUIOmniboxTestParamsName);

// Verifies that Shift+Tab leaves keyword mode entered with Tab on the default
// match's keyword chip, and restores the default match and the typed text.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ShiftTabExitsKeywordModeEnteredViaTab) {
  static constexpr char kKeyword[] = "kw";
  AddKeywordSearchEngine(base::ASCIIToUTF16(std::string_view(kKeyword)));
  RunTestSequence(
      // Open an NTP, whose permanent text is empty, type the keyword, and wait
      // for its chip on the default match.
      OpenNtpAndWaitForPopupReady(kTab1), TypeWebUITextWithKeyPresses(kKeyword),
      InAnyContext(WaitForWebUIInputValue(kKeyword)),
      InAnyContext(
          WaitForElementToRender(kPopupWebView, kDefaultMatchKeywordChip)),
      // Tab enters keyword mode on the chip.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_TAB, ui::EF_NONE)),
      WaitForWebUIKeywordMode(true), WaitForEditModelKeywordSelected(true),
      // Keyword mode moves the keyword into the chip, leaving the input empty.
      InAnyContext(WaitForWebUIInputValue("")),
      // Shift+Tab leaves keyword mode and selects the default match again with
      // the typed text.
      InAnyContext(
          SendKeyPress(kPopupWebView, ui::VKEY_TAB, ui::EF_SHIFT_DOWN)),
      WaitForWebUIKeywordMode(false),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.selection?.line === 0 && "
                           "el.selection.state === 1"),
      InAnyContext(WaitForWebUIInputValue(kKeyword)));
}

// Verifies that ArrowDown and ArrowUp step through match lines (skipping
// auxiliary buttons), wrap around from the last match to the first and from
// the first match to the last, and mirror each selected match's text in the
// WebUI input while keeping focus in the input and the caret at the end of the
// text.
//
// Typing `kTypedText` produces these matches, in this order:
//   [0] `kTypedText`: the search-what-you-typed default match.
//   [1] `kSuggestion1`: a search suggestion from the test's fake suggest
//       server.
//   [2] `kSuggestion2`: a search suggestion from the test's fake suggest
//       server.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ArrowUpAndDownWrapAroundAndMirrorInput) {
  static constexpr char kTypedText[] = "ffffff";
  static constexpr char kSuggestion1[] = "suggestion-1";
  static constexpr char kSuggestion2[] = "suggestion-2";

  // Waits until match `expected_line` is selected (in the WebUI and the
  // browser) and its text, `expected_input`, fills the WebUI input with focus
  // remaining in the input and the caret collapsed at the end of the text.
  auto wait_for_line_selected = [this](size_t expected_line,
                                       const std::string& expected_input) {
    return Steps(
        WaitForWebUIInputValue(expected_input), CheckOmniboxFocus(true),
        InAnyContext(CheckWebUIInputSelection(expected_input.length(),
                                              expected_input.length())),
        WaitForJsConditionAt(
            kPopupWebView, kPopupSearchbox,
            base::StringPrintf(
                "(el) => el && el.selection && el.selection.line === %zu && "
                "el.selection.state === 1",
                expected_line)),
        PollUntil(
            [this, expected_line]() {
              const auto sel = GetOmniboxControllerForTest()
                                   ->edit_model()
                                   ->GetPopupSelection();
              return sel.line == expected_line &&
                     sel.state == OmniboxPopupSelection::LineState::kNormal;
            },
            "WaitForEditModelLineSelection"));
  };

  RunTestSequence(
      OpenNtpAndWaitForPopupReady(kTab1),
      TypeWebUITextWithKeyPresses(kTypedText),
      InAnyContext(WaitForWebUIInputValue(kTypedText)),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   kSuggestion1),
      // Wait for all three matches listed at the top of this test.
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible && "
                           "el.result?.matches?.length === 3"),
      // Initial selection: Match 0 (`kTypedText`).
      wait_for_line_selected(0, kTypedText),

      // ArrowDown steps forward through Match 1, Match 2, and wraps to Match 0.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_DOWN, ui::EF_NONE)),
      wait_for_line_selected(1, kSuggestion1),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_DOWN, ui::EF_NONE)),
      wait_for_line_selected(2, kSuggestion2),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_DOWN, ui::EF_NONE)),
      wait_for_line_selected(0, kTypedText),

      // ArrowUp wraps backward from Match 0 to Match 2, then steps to Match 1
      // and back to Match 0.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_UP, ui::EF_NONE)),
      wait_for_line_selected(2, kSuggestion2),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_UP, ui::EF_NONE)),
      wait_for_line_selected(1, kSuggestion1),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_UP, ui::EF_NONE)),
      wait_for_line_selected(0, kTypedText));
}

// Verifies that after arrowing through suggestions, focus remains in the WebUI
// input with the caret at the end of each selected suggestion's text, and
// typing immediately with real key presses appends to the selected suggestion
// and updates the suggestions.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       TypingAfterArrowingAppendsToSelectedSuggestion) {
  static constexpr char kTypedText[] = "ffffff";
  static constexpr char kSuggestion1[] = "suggestion-1";
  static constexpr char kSuggestion2[] = "suggestion-2";
  static constexpr char kAppended[] = "example";
  const std::string expected_appended = base::StrCat({kSuggestion1, kAppended});

  auto check_caret_at_end = [this](const std::string& text) {
    return Steps(
        InAnyContext(WaitForWebUIInputValue(text)), CheckOmniboxFocus(true),
        InAnyContext(CheckWebUIInputSelection(text.length(), text.length())));
  };

  RunTestSequence(
      OpenNtpAndWaitForPopupReady(kTab1),
      TypeWebUITextWithKeyPresses(kTypedText), check_caret_at_end(kTypedText),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   kSuggestion1),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible && "
                           "el.result?.matches?.length === 3"),

      // Arrow down through the suggestions and back up onto `kSuggestion1`,
      // verifying focus and caret-at-end after each step.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_DOWN, ui::EF_NONE)),
      check_caret_at_end(kSuggestion1),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_DOWN, ui::EF_NONE)),
      check_caret_at_end(kSuggestion2),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_UP, ui::EF_NONE)),
      check_caret_at_end(kSuggestion1),

      // Without taking any other action, type "example" with real key presses;
      // it appends to `kSuggestion1` and updates the suggestions.
      TypeWebUITextWithKeyPresses(kAppended),
      check_caret_at_end(expected_appended),
      WaitForVerbatimMatch(kPopupWebView, kDefaultMatchSuggestion,
                           expected_appended),
      WaitForJsConditionAt(
          kPopupWebView, kPopupSearchbox,
          base::StringPrintf(
              "(el) => el && el.dropdownIsVisible && "
              "el.result?.input === '%s' && el.selection?.line === 0 && "
              "el.selection.state === 1",
              expected_appended.c_str())),
      WaitForOmniboxText(base::ASCIIToUTF16(expected_appended)),
      CheckUserInputInProgress(true));
}

// Verifies character-by-character cursor movement with ArrowLeft / ArrowRight,
// selection collapse on ArrowLeft / ArrowRight without Shift, and word-by-word
// cursor movement with Option+Left/Right (macOS) / Ctrl+Left/Right
// (Windows/Linux/ChromeOS).
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ArrowLeftAndRightCharacterAndWordMovement) {
  static constexpr char kText[] = "one two three";
  static constexpr int kTextEnd = std::char_traits<char>::length(kText);
#if BUILDFLAG(IS_MAC)
  constexpr int kWordMoveModifier = ui::EF_ALT_DOWN;
#else
  constexpr int kWordMoveModifier = ui::EF_CONTROL_DOWN;
#endif
  // Where moving one word right lands, starting from the start of `kText`.
  // Windows moves to the start of the next word (after the space), while other
  // platforms move to the end of the current word.
#if BUILDFLAG(IS_WIN)
  constexpr int kFirstWordRightPos = 4;
  constexpr int kSecondWordRightPos = 8;
#else
  constexpr int kFirstWordRightPos = 3;
  constexpr int kSecondWordRightPos = 7;
#endif

  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText(kText), CheckWebUIInputFocus(true),
      CheckWebUIInputSelection(kTextEnd, kTextEnd),

      // Character movement with ArrowLeft and ArrowRight.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_LEFT, ui::EF_NONE)),
      CheckWebUIInputSelection(kTextEnd - 1, kTextEnd - 1),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_RIGHT, ui::EF_NONE)),
      CheckWebUIInputSelection(kTextEnd, kTextEnd),

      // Word-by-word backward movement ("one two three|" -> "one two |three" ->
      // "one |two three" -> "|one two three").
      InAnyContext(
          SendKeyPress(kPopupWebView, ui::VKEY_LEFT, kWordMoveModifier)),
      CheckWebUIInputSelection(8, 8),
      InAnyContext(
          SendKeyPress(kPopupWebView, ui::VKEY_LEFT, kWordMoveModifier)),
      CheckWebUIInputSelection(4, 4),
      InAnyContext(
          SendKeyPress(kPopupWebView, ui::VKEY_LEFT, kWordMoveModifier)),
      CheckWebUIInputSelection(0, 0),

      // Word-by-word forward movement back to the end of the input.
      // On Windows: "|one two three" -> "one |two three" -> "one two |three"
      // -> "one two three|".
      // Elsewhere: "|one two three" -> "one| two three" -> "one two| three"
      // -> "one two three|".
      InAnyContext(
          SendKeyPress(kPopupWebView, ui::VKEY_RIGHT, kWordMoveModifier)),
      CheckWebUIInputSelection(kFirstWordRightPos, kFirstWordRightPos),
      InAnyContext(
          SendKeyPress(kPopupWebView, ui::VKEY_RIGHT, kWordMoveModifier)),
      CheckWebUIInputSelection(kSecondWordRightPos, kSecondWordRightPos),
      InAnyContext(
          SendKeyPress(kPopupWebView, ui::VKEY_RIGHT, kWordMoveModifier)),
      CheckWebUIInputSelection(kTextEnd, kTextEnd),

      // Plain ArrowLeft and ArrowRight collapse a full selection to the start
      // and end of the input, respectively.
      PressWebUIAcceleratorKey(ui::VKEY_A),
      CheckWebUIInputSelection(0, kTextEnd),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_LEFT, ui::EF_NONE)),
      CheckWebUIInputSelection(0, 0), PressWebUIAcceleratorKey(ui::VKEY_A),
      CheckWebUIInputSelection(0, kTextEnd),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_RIGHT, ui::EF_NONE)),
      CheckWebUIInputSelection(kTextEnd, kTextEnd));
}

// Fixture for zero-prefix suggestions (ZPS) on the NTP. With the history
// seeded in `SetUpOnMainThread()`, ZPS shows the two past searches, most recent
// first:
//   [0] `kZpsMatch0`
//   [1] `kZpsMatch1`
class FullWebUIOmniboxZpsInteractiveTest
    : public FullWebUIOmniboxInteractiveTest {
 protected:
  static constexpr char kZpsMatch0[] = "zero suggest query";
  static constexpr char kZpsMatch1[] = "older zero suggest query";

  void SetUpOnMainThread() override {
    FullWebUIOmniboxInteractiveTest::SetUpOnMainThread();

    // Get the default search engine, whose results URLs are recorded as the
    // past searches below.
    TemplateURLService* template_url_service =
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
    search_test_utils::WaitForTemplateURLServiceToLoad(template_url_service);
    const TemplateURL* default_provider =
        template_url_service->GetDefaultSearchProvider();
    ASSERT_TRUE(default_provider);

    // Set up the history service to record the past searches in, and wait for
    // it to load.
    history::HistoryService* history_service =
        HistoryServiceFactory::GetForProfile(
            browser()->GetProfile(), ServiceAccessType::EXPLICIT_ACCESS);
    ui_test_utils::WaitForHistoryToLoad(history_service);

    // Records `query` as a search with the default search engine at `time`, so
    // it is suggested as a past search in ZPS on the NTP.
    auto add_past_search = [&](std::string_view query, base::Time time) {
      const std::u16string query16 = base::ASCIIToUTF16(query);
      const GURL search_url(default_provider->url_ref().ReplaceSearchTerms(
          TemplateURLRef::SearchTermsArgs(query16),
          template_url_service->search_terms_data()));
      history_service->AddPage(search_url, time, history::SOURCE_BROWSED);
      history_service->SetKeywordSearchTermsForURL(
          search_url, default_provider->id(), query16);
    };

    add_past_search(kZpsMatch1, base::Time::Now() - base::Days(1));
    add_past_search(kZpsMatch0, base::Time::Now());

    // Wait for history to finish writing, so ZPS sees both searches.
    base::RunLoop flush_loop;
    history_service->FlushForTest(flush_loop.QuitClosure());
    flush_loop.Run();
  }

  // Waits until the dropdown shows ZPS, with `kZpsMatch0` first.
  auto WaitForZpsShown() {
    return Steps(WaitForMatch(kPopupWebView, kZpsMatch0PrimaryText, kZpsMatch0),
                 WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                                      "(el) => el && el.dropdownIsVisible && "
                                      "el.result?.matches?.length >= 2"));
  }

  // Waits until the dropdown is closed, and the input is empty and focused.
  auto WaitForDropdownClosedWithEmptyInput() {
    return Steps(WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                                      "(el) => el && !el.dropdownIsVisible"),
                 WaitForWebUIInputValue(""), WaitForOmniboxFocus(true));
  }

  // Focuses the omnibox on the initial NTP and waits for ZPS, with an empty
  // input and nothing selected.
  //
  // The initial NTP focuses the omnibox on its own, and its input state can
  // reach WebUI after the test's focus request and drop the ZPS query. So
  // once the popup is open and focused, focus the omnibox again: with the
  // popup already open, this asks WebUI to query ZPS if the dropdown isn't
  // showing.
  auto FocusOmniboxOnNtpAndWaitForZps() {
    return Steps(FocusOmniboxOnInitialNtp(kTab1),
                 UninstrumentWebContents(kPopupWebView),
                 FocusOmniboxAndWaitForPopupReady(), WaitForZpsShown(),
                 WaitForWebUIInputValue(""));
  }

  auto PressKey(ui::KeyboardCode key) {
    return InAnyContext(SendKeyPress(kPopupWebView, key, ui::EF_NONE));
  }

 private:
  const DeepQuery kZpsMatch0PrimaryText = {
      "omnibox-full-app", "omnibox-popup-searchbox", "cr-searchbox-dropdown",
      "cr-searchbox-match[match-index='0']", "#primaryText"};
};

// Verifies that focusing the omnibox on the NTP shows ZPS, with an empty input.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxZpsInteractiveTest, ZpsShownOnFocus) {
  RunTestSequence(FocusOmniboxOnNtpAndWaitForZps());
}

// Verifies that from a highlighted ZPS match, Escape #1 reverts the input to
// the typed text (""), keeping the dropdown open with nothing highlighted;
// Escape #2 closes the dropdown, keeping the omnibox focused; and ArrowDown
// then reopens ZPS.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxZpsInteractiveTest,
                       DoubleEscapeFromZpsMatchThenArrowDownReopensZps) {
  RunTestSequence(
      FocusOmniboxOnNtpAndWaitForZps(),
      // Highlight the second match, which fills its text into the input.
      PressKey(ui::VKEY_DOWN), WaitForWebUIInputValue(kZpsMatch0),
      PressKey(ui::VKEY_DOWN), WaitForWebUIInputValue(kZpsMatch1),
      // Escape #1 reverts the input, keeping the dropdown open. ZPS has no
      // default match, so nothing is highlighted.
      PressKey(ui::VKEY_ESCAPE), WaitForWebUIInputValue(""),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible && "
                           "el.selection?.line === -1"),
      // Escape #2 closes the dropdown.
      PressKey(ui::VKEY_ESCAPE), WaitForDropdownClosedWithEmptyInput(),
      // ArrowDown reopens ZPS.
      PressKey(ui::VKEY_DOWN), WaitForZpsShown());
}

// Verifies that Escape from the *first* ZPS match reverts the temporary text
// in the WebUI and in the native omnibox alike, keeping the dropdown open with
// nothing highlighted, and that a second Escape then closes the dropdown. ZPS
// has no default match, so the first match is temporary text like any other.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxZpsInteractiveTest,
                       EscapeFromFirstZpsMatchRevertsTemporaryText) {
  RunTestSequence(
      FocusOmniboxOnNtpAndWaitForZps(),
      // Highlight the first match, which fills its text into the input and
      // into the native omnibox.
      PressKey(ui::VKEY_DOWN), WaitForWebUIInputValue(kZpsMatch0),
      WaitForOmniboxText(base::ASCIIToUTF16(std::string_view(kZpsMatch0))),
      // Escape #1 reverts both, keeping the dropdown open with no selection.
      PressKey(ui::VKEY_ESCAPE), WaitForWebUIInputValue(""),
      WaitForOmniboxText(u""),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible && "
                           "el.selection?.line === -1"),
      // Escape #2 closes the dropdown.
      PressKey(ui::VKEY_ESCAPE), WaitForDropdownClosedWithEmptyInput());
}

// Verifies that on a regular web page (non-NTP), Escape from a highlighted ZPS
// match reverts both the WebUI input and the native omnibox back to the page's
// permanent URL, keeping the dropdown open with nothing highlighted, and that
// a second Escape closes the dropdown while preserving the permanent URL.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxZpsInteractiveTest,
                       EscapeFromZpsMatchOnWebPageRevertsToPermanentUrl) {
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL url = embedded_https_test_server().GetURL("/title1.html");
  // Steady-state display text strips the https:// scheme.
  const std::string display_url = url.spec().substr(strlen("https://"));
  const std::u16string display_url16 = base::ASCIIToUTF16(display_url);
  const std::string zps_text =
      l10n_util::GetStringUTF8(IDS_CONTEXTUAL_SEARCH_OPEN_LENS_ACTION_LABEL);
  const std::u16string zps_text16 =
      l10n_util::GetStringUTF16(IDS_CONTEXTUAL_SEARCH_OPEN_LENS_ACTION_LABEL);

  RunTestSequence(
      WaitForBrowserActive(), AddInstrumentedTab(kTab1, url),
      WaitForWebContentsReady(kTab1), WaitForPopupDismissed(),
      CheckPageClassification(&omnibox::IsOtherWebPage),
      ClickUnfocusedOmniboxAndWaitForZeroSuggestDropdown(),
      WaitForWebUIInputValue(display_url), WaitForOmniboxText(display_url16),
      // Highlight the ZPS match, which previews its text in both the WebUI
      // input and the native omnibox.
      PressKey(ui::VKEY_DOWN), WaitForWebUIInputValue(zps_text),
      WaitForOmniboxText(zps_text16),
      // Escape #1 reverts both back to the permanent URL, keeping the dropdown
      // open with no selection.
      PressKey(ui::VKEY_ESCAPE), WaitForWebUIInputValue(display_url),
      WaitForOmniboxText(display_url16),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible && "
                           "el.selection?.line === -1"),
      // Escape #2 closes the dropdown, keeping the permanent URL and focus.
      PressKey(ui::VKEY_ESCAPE),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      WaitForWebUIInputValue(display_url), WaitForOmniboxText(display_url16),
      WaitForOmniboxFocus(true));
}

// Verifies that after typing a query, Escape #1 closes the dropdown, keeping
// the typed text; Escape #2 clears the input, keeping the omnibox focused; and
// ArrowDown then reopens ZPS.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxZpsInteractiveTest,
                       DoubleEscapeFromTypedQueryThenArrowDownReopensZps) {
  static constexpr char kTypedText[] = "ffffff";
  RunTestSequence(
      FocusOmniboxOnNtpAndWaitForZps(), TypeWebUITextWithKeyPresses(kTypedText),
      InAnyContext(WaitForWebUIInputValue(kTypedText)),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      // Escape #1 closes the dropdown, keeping the typed text.
      PressKey(ui::VKEY_ESCAPE),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      WaitForWebUIInputValue(kTypedText),
      // Escape #2 clears the typed text.
      PressKey(ui::VKEY_ESCAPE), WaitForDropdownClosedWithEmptyInput(),
      // ArrowDown reopens ZPS.
      PressKey(ui::VKEY_DOWN), WaitForZpsShown());
}

// Verifies that from a highlighted ZPS match, clicking outside on the webpage
// body to blur the omnibox reverts the temporary suggestion text in the
// location bar.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxZpsInteractiveTest,
                       ZpsSelectionRevertsOnBlur) {
  RunTestSequence(
      FocusOmniboxOnNtpAndWaitForZps(), PressKey(ui::VKEY_DOWN),
      WaitForWebUIInputValue(kZpsMatch0),
      WaitForOmniboxText(base::ASCIIToUTF16(std::string_view(kZpsMatch0))),
      ClickWebPageBody(kTab1), WaitForPopupDismissed(),
      WaitForOmniboxText(u""));
}

// Verifies that with the dropdown closed on the NTP, opening ZPS with
// ArrowDown, highlighting a match and then clicking outside keeps the match's
// text as an unfocused draft instead of reverting it, unlike
// `ZpsSelectionRevertsOnBlur` above, where ZPS was opened on focus.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxZpsInteractiveTest,
                       ZpsOpenedViaArrowDownKeepsSelectionOnBlur) {
  RunTestSequence(
      FocusOmniboxOnNtpAndWaitForZps(),
      // Escape with nothing highlighted closes the dropdown, keeping the empty
      // input focused.
      PressKey(ui::VKEY_ESCAPE), WaitForDropdownClosedWithEmptyInput(),
      // ArrowDown reopens ZPS, starting user input, and highlights a match.
      PressKey(ui::VKEY_DOWN), WaitForZpsShown(), PressKey(ui::VKEY_DOWN),
      WaitForWebUIInputValue(kZpsMatch0),
      WaitForOmniboxText(base::ASCIIToUTF16(std::string_view(kZpsMatch0))),
      ClickWebPageBody(kTab1), WaitForVisibleOmniboxUnfocused(),
      CheckPopupState(OmniboxPopupState::kFull), CheckUserInputInProgress(true),
      WaitForOmniboxText(base::ASCIIToUTF16(std::string_view(kZpsMatch0))),
      WaitForWebUIInputValue(kZpsMatch0));
}

// Verifies that with the dropdown closed on the NTP, opening ZPS with
// ArrowDown without highlighting any match and then clicking outside reverts
// user input and closes the popup.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxZpsInteractiveTest,
                       ZpsOpenedViaArrowDownWithoutSelectionRevertsOnBlur) {
  RunTestSequence(FocusOmniboxOnNtpAndWaitForZps(), PressKey(ui::VKEY_ESCAPE),
                  WaitForDropdownClosedWithEmptyInput(),
                  PressKey(ui::VKEY_DOWN), WaitForZpsShown(),
                  CheckUserInputInProgress(true), ClickWebPageBody(kTab1),
                  WaitForPopupDismissed(),
                  CheckPopupState(OmniboxPopupState::kNone),
                  CheckUserInputInProgress(false), WaitForOmniboxText(u""));
}

// Verifies that while arrowing down and up through zero-prefix suggestions of
// different lengths on the NTP, focus stays in the WebUI input with the caret
// at the end of each suggestion's text, and typing "example" right after
// selecting a suggestion appends to its text and updates the suggestions.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxZpsInteractiveTest,
                       ArrowThroughZpsKeepsCaretAtEndAndTypingAppends) {
  static constexpr char kAppended[] = "example";
  const std::string expected_appended = base::StrCat({kZpsMatch0, kAppended});

  auto check_caret_at_end = [this](const std::string& text) {
    return Steps(
        InAnyContext(WaitForWebUIInputValue(text)), CheckOmniboxFocus(true),
        InAnyContext(CheckWebUIInputSelection(text.length(), text.length())));
  };

  RunTestSequence(
      FocusOmniboxOnNtpAndWaitForZps(), check_caret_at_end(""),

      // Arrow down through both ZPS matches and back up to the first; focus
      // stays in the input and the caret tracks each match's end.
      PressKey(ui::VKEY_DOWN), check_caret_at_end(kZpsMatch0),
      PressKey(ui::VKEY_DOWN), check_caret_at_end(kZpsMatch1),
      PressKey(ui::VKEY_UP), check_caret_at_end(kZpsMatch0),

      // Without taking any other action, type "example"; it appends to
      // `kZpsMatch0` and replaces the ZPS dropdown with suggestions for the
      // appended query.
      TypeWebUITextWithKeyPresses(kAppended),
      check_caret_at_end(expected_appended),
      WaitForVerbatimMatch(kPopupWebView, kDefaultMatchSuggestion,
                           expected_appended),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      WaitForOmniboxText(base::ASCIIToUTF16(expected_appended)),
      CheckUserInputInProgress(true));
}

INSTANTIATE_TEST_SUITE_P(All,
                         FullWebUIOmniboxZpsInteractiveTest,
                         AllPopupHostTestParams(),
                         &FullWebUIOmniboxTestParamsName);

// Verifies that single and double clicking the LHS omnibox icon keeps an
// all-selected elided URL elided and selected, and that `<cr-searchbox-icon>`
// has `user-select: none` so it can't be highlighted.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ClickingIconKeepsUrlSelectedAndIconUnselectable) {
  embedded_https_test_server().SetSSLConfig(net::EmbeddedTestServer::CERT_OK);
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL url = embedded_https_test_server().GetURL("/title1.html");
  const std::string full_url = url.spec();
  const std::string display_url = full_url.substr(strlen("https://"));

  RunTestSequence(
      WaitForBrowserActive(), AddInstrumentedTab(kTab1, url),
      WaitForWebContentsReady(kTab1), WaitForPopupTransitionLockout(),
      MoveMouseTo(kOmniboxElementId), ClickMouse(), WaitForPopupReady(),
      WaitForWebUIInputValue(display_url),
      InAnyContext(CheckWebUIInputSelection(0, display_url.length())),
      // Single click, then double click, on the LHS icon with the native
      // mouse. The icon has `pointer-events: none`, so the clicks land on the
      // surrounding `#inputInnerContainer`, just like real user clicks.
      ClickPopupElement(kPopupWebView, kWebUIInputIcon),
      InSameContextAs(kPopupWebView, ClickMouse()),
      WaitForWebUIInputValue(display_url),
      InAnyContext(CheckWebUIInputSelection(0, display_url.length())),
      InAnyContext(CheckJsResultAt(
          kPopupWebView, kWebUIInputIcon,
          "el => window.getComputedStyle(el).userSelect", "none")));
}

INSTANTIATE_TEST_SUITE_P(All,
                         FullWebUIOmniboxInteractiveTest,
                         AllPopupHostTestParams(),
                         &FullWebUIOmniboxTestParamsName);

// Verifies that a real click on the unfocused omnibox on the New Tab Page opens
// the Full popup with its (empty) input focused and the zero-prefix suggestions
// dropdown showing.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxInteractiveTest,
                       ClickUnfocusedOmniboxOnNtpOpensZeroSuggest) {
  RunTestSequence(
      // The initial NTP focuses the omnibox without opening the dropdown.
      // Press Escape to blur it before clicking. Use `ui_controls` directly
      // rather than `SendKeyPress(kPopupWebView, ...)`, which fails if the
      // popup closes before `SendKeyPressToWindowSync()` returns.
      WaitForBrowserActive(), InstrumentTab(kTab1, 0),
      WaitForWebContentsReady(kTab1), WaitForPopupReady(), WaitForPopupActive(),
      Do([this]() {
        ASSERT_TRUE(ui_controls::SendKeyPress(
            GetPopupActivationWidget(browser())->GetNativeWindow(),
            ui::VKEY_ESCAPE,
            /*control=*/false, /*shift=*/false, /*alt=*/false,
            /*command=*/false));
      }),
      WaitForPopupDismissed(), UninstrumentWebContents(kPopupWebView),
      CheckPageClassification(&omnibox::IsNTPPage),
      // Click the omnibox.
      ClickUnfocusedOmniboxAndWaitForZeroSuggestDropdown(),
      WaitForWebUIInputValue(""));
}

// Tests dropping text, a link or a bookmark on the unfocused native omnibox
// (`OmniboxViewViews`). Runs only with the Views toolbar: with the WebUI
// toolbar, drops are handled by `WebUIReadOnlyOmnibox::OnDropText()` and
// friends instead.
class FullWebUIOmniboxDropInteractiveTest
    : public FullWebUIOmniboxInteractiveTest {
 protected:
  // Opens a tab with the omnibox unfocused, and waits for the WebUI popup to
  // be ready, so that a drop takes the steady-state path where the native
  // textfield can't take focus, rather than the startup handoff in
  // `LocationBarView::OnFullWebUiOmniboxReady()`.
  auto OpenTabWithUnfocusedOmnibox() {
    return Steps(WaitForBrowserActive(),
                 AddInstrumentedTab(kTab1, GURL("chrome://version/")),
                 WaitForWebContentsReady(kTab1), WaitForPopupHandlerReady(),
                 WaitForPopupTransitionLockout(),
                 WaitForPopupState(OmniboxPopupState::kNone),
                 CheckEditModelFocus(false));
  }

  // Drops `data` on the native omnibox through the `views::View` drag and drop
  // entry points, like `views::DropHelper` does.
  void DropOnNativeOmnibox(const ui::OSExchangeData& data) {
    views::View* omnibox_view = BrowserView::GetBrowserViewForBrowser(browser())
                                    ->GetLocationBarView()
                                    ->omnibox_view();
    ASSERT_TRUE(omnibox_view->CanDrop(data));
    const ui::DropTargetEvent event(
        data, gfx::PointF(), gfx::PointF(),
        ui::DragDropTypes::DRAG_COPY | ui::DragDropTypes::DRAG_LINK);
    omnibox_view->OnDragEntered(event);
    EXPECT_NE(ui::DragDropTypes::DRAG_NONE, omnibox_view->OnDragUpdated(event));
    views::View::DropCallback drop_callback =
        omnibox_view->GetDropCallback(event);
    ASSERT_TRUE(drop_callback);
    ui::mojom::DragOperation output_drag_op = ui::mojom::DragOperation::kNone;
    std::move(drop_callback)
        .Run(event, output_drag_op, /*drag_image_layer_owner=*/nullptr);
    EXPECT_EQ(ui::mojom::DragOperation::kCopy, output_drag_op);
  }

  // Waits for the drop to have opened and focused the popup, with `text` as
  // the user's input, all selected. Like the classic omnibox, a drop on the
  // unfocused omnibox doesn't query autocomplete or navigate.
  auto WaitForDroppedTextInFocusedPopup(const std::string& text) {
    return Steps(
        WaitForPopupState(OmniboxPopupState::kFull), WaitForPopupReady(),
        WaitForWebUIInputValue(text),
        InAnyContext(CheckWebUIInputSelection(0, text.length())),
        CheckUserInputInProgress(true),
        InAnyContext(CheckJsResultAt(kPopupWebView, kPopupSearchbox,
                                     "(el) => el.dropdownIsVisible", false)),
        CheckResult(
            [this]() {
              return browser()
                  ->tab_strip_model()
                  ->GetActiveWebContents()
                  ->IsLoading();
            },
            false, "CheckActiveTabNotLoading"));
  }
};

// Verifies that dropping selected text (e.g. from a page) on the unfocused
// omnibox opens and focuses the popup with the dropped text.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxDropInteractiveTest,
                       DropTextOnUnfocusedOmniboxOpensPopup) {
  RunTestSequence(OpenTabWithUnfocusedOmnibox(), Do([this]() {
                    ui::OSExchangeData data;
                    data.SetString(u"reddit.com");
                    DropOnNativeOmnibox(data);
                  }),
                  WaitForDroppedTextInFocusedPopup("reddit.com"));
}

// Verifies that dropping a link on the unfocused omnibox opens and focuses the
// popup with the link's URL.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxDropInteractiveTest,
                       DropLinkOnUnfocusedOmniboxOpensPopup) {
  const GURL url("https://link.example/");
  RunTestSequence(OpenTabWithUnfocusedOmnibox(), Do([this, url]() {
                    ui::OSExchangeData data;
                    data.SetURL(url, u"Link");
                    DropOnNativeOmnibox(data);
                  }),
                  WaitForDroppedTextInFocusedPopup(url.spec()));
}

// Verifies that dropping a bookmark (e.g. from the bookmarks bar) on the
// unfocused omnibox opens and focuses the popup with the bookmark's URL.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxDropInteractiveTest,
                       DropBookmarkOnUnfocusedOmniboxOpensPopup) {
  auto* const model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(model);
  const GURL url("https://bookmark.example/");
  const bookmarks::BookmarkNode* node =
      model->AddNewURL(model->bookmark_bar_node(), 0, u"Bookmark", url);
  RunTestSequence(OpenTabWithUnfocusedOmnibox(), Do([this, node]() {
                    // Write the data like
                    // `BookmarkBarView::WriteDragDataForView()`.
                    ui::OSExchangeData data;
                    bookmarks::BookmarkNodeData(node).Write(
                        browser()->GetProfile()->GetPath(), &data);
                    DropOnNativeOmnibox(data);
                  }),
                  WaitForDroppedTextInFocusedPopup(url.spec()));
}

INSTANTIATE_TEST_SUITE_P(All,
                         FullWebUIOmniboxDropInteractiveTest,
                         ViewsToolbarPopupHostTestParams(),
                         &FullWebUIOmniboxTestParamsName);

#if BUILDFLAG(ENABLE_DICE_SUPPORT) && !BUILDFLAG(IS_MAC)
// Covers the window that "Add profile" > "Stay signed out" opens for the new
// profile: a new browser window on the New Tab Page with the window-modal
// "Welcome!" profile customization dialog over it.
class FullWebUIOmniboxWelcomeDialogInteractiveTest
    : public FullWebUIOmniboxInteractiveTest {
 protected:
  // Opens a browser window for a new profile on the New Tab Page, which
  // focuses the omnibox, and shows the "Welcome!" dialog over it, as
  // `ShowLocalProfileCustomization()` does. The dialog is shown in the same
  // task as the window, before the platform activates the window, so that the
  // dialog takes the window's first activation. In the real flow the dialog is
  // shown from a task posted when the browser is created, which can also run
  // before the platform activates the window. Makes the new window the test's
  // `browser()`.
  void OpenNewProfileWindowWithWelcomeDialog() {
    ProfileManager* const profile_manager =
        g_browser_process->profile_manager();
    Profile& profile = profiles::testing::CreateProfileSync(
        profile_manager, profile_manager->GenerateNextProfileDirectoryPath());
    BrowserWindowInterface* const new_browser = CreateBrowserWindowForTesting(
        BrowserWindowCreateParams(profile, /*from_user_gesture=*/true));
    chrome::AddTabAt(new_browser, GURL(chrome::kChromeUINewTabURL),
                     /*index=*/-1, /*foreground=*/true);
    new_browser->GetWindow()->Show();
    SigninViewController::From(new_browser)
        ->ShowModalProfileCustomizationDialog(
            ProfileCustomizationStyle::kSignedOutProfileCreation);
    SetBrowser(new_browser);
  }

  bool IsWelcomeDialogShowing() {
    return SigninViewController::From(browser())->ShowsModalDialog();
  }

  // Enters a profile name in the "Welcome!" dialog and clicks "Done", as the
  // user does.
  void CompleteWelcomeDialog() {
    content::WebContents* const dialog_contents =
        SigninViewController::From(browser())
            ->GetModalDialogWebContentsForTesting();
    ASSERT_TRUE(dialog_contents);
    ASSERT_TRUE(content::WaitForLoadStop(dialog_contents));
    constexpr char kApp[] =
        "document.querySelector('profile-customization-app')";
    ASSERT_EQ(true, content::EvalJs(dialog_contents,
                                    base::StringPrintf(R"((async () => {
          let app;
          while (!(app = %s)?.shadowRoot?.querySelector('#nameInput')) {
            await new Promise(r => setTimeout(r, 50));
          }
          const input = app.shadowRoot.querySelector('#nameInput');
          input.value = 'foo';
          input.dispatchEvent(
              new CustomEvent('value-changed', {detail: {value: 'foo'}}));
          const done = app.shadowRoot.querySelector('#doneButton');
          while (done.disabled) {
            await new Promise(r => setTimeout(r, 50));
          }
          return true;
        })())",
                                                       kApp)));
    // Clicking "Done" closes the dialog, so don't wait for the script.
    content::ExecuteScriptAsync(dialog_contents,
                                base::StrCat({kApp,
                                              ".shadowRoot.querySelector("
                                              "'#doneButton').click();"}));
  }
};

// Verifies that when the "Welcome!" dialog takes the first activation of a new
// profile's window, the omnibox, which the New Tab Page focused behind the
// dialog, takes key presses once the dialog is closed with "Done".
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxWelcomeDialogInteractiveTest,
                       OmniboxTakesKeyPressesAfterDone) {
  ASSERT_NO_FATAL_FAILURE(OpenNewProfileWindowWithWelcomeDialog());
  ASSERT_TRUE(IsWelcomeDialogShowing());

  RunTestSequence(WaitForPopupHandlerReady(), Do([this]() {
                    ASSERT_NO_FATAL_FAILURE(CompleteWelcomeDialog());
                  }),
                  PollUntil([this]() { return !IsWelcomeDialogShowing(); },
                            "WaitForWelcomeDialogClosed"),
                  // The popup holds activation and its input has focus, so the
                  // caret shows and key presses reach it.
                  WaitForPopupReady(), WaitForPopupActive(),
                  TypeWebUITextWithKeyPresses("foo"),
                  InAnyContext(WaitForWebUIInputValue("foo")));
}

INSTANTIATE_TEST_SUITE_P(All,
                         FullWebUIOmniboxWelcomeDialogInteractiveTest,
                         ViewsToolbarPopupHostTestParams(),
                         &FullWebUIOmniboxTestParamsName);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT) && !BUILDFLAG(IS_MAC)

#if defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)
namespace {

// Stands in for the platform's drag and drop client of a root window: records
// the drag that a web contents starts, rather than running a platform drag,
// and ends it as if a drop target picked an operation. Like the platform, it
// can also deliver the drag to a drop target before it ends.
class TestDragDropClient : public aura::client::DragDropClient {
 public:
  explicit TestDragDropClient(aura::Window* root_window)
      : root_window_(root_window),
        original_client_(aura::client::GetDragDropClient(root_window)) {
    aura::client::SetDragDropClient(root_window_, this);
  }
  TestDragDropClient(const TestDragDropClient&) = delete;
  TestDragDropClient& operator=(const TestDragDropClient&) = delete;
  ~TestDragDropClient() override {
    for (auto& observer : observers_) {
      observer.OnDragDropClientDestroying();
    }
    aura::client::SetDragDropClient(root_window_, original_client_);
  }

  // Sets the operation that the drop target picks, and `drop_callback`, which
  // is run with the drag data while the drag is in progress, e.g. to deliver
  // it to a drop target.
  void SetDrop(ui::mojom::DragOperation drop_result,
               base::OnceCallback<void(const ui::OSExchangeData&)>
                   drop_callback = base::NullCallback()) {
    drop_result_ = drop_result;
    drop_callback_ = std::move(drop_callback);
  }

  bool drag_started() const { return drag_started_; }
  const std::u16string& dragged_text() const { return dragged_text_; }
  // The URL that the drag carries, or an empty URL if it carries none.
  const GURL& dragged_url() const { return dragged_url_; }
  // Whether the drag carries anything other than text, e.g. a URL.
  bool dragged_more_than_text() const { return dragged_more_than_text_; }
  int allowed_operations() const { return allowed_operations_; }

  // aura::client::DragDropClient:
  ui::mojom::DragOperation StartDragAndDrop(
      std::unique_ptr<ui::OSExchangeData> data,
      aura::Window* root_window,
      aura::Window* source_window,
      const gfx::Point& screen_location,
      int allowed_operations,
      ui::mojom::DragEventSource source) override {
    drag_started_ = true;
    dragged_text_ = data->GetString().value_or(std::u16string());
    if (const std::vector<ui::ClipboardUrlInfo> url_infos =
            data->GetURLs(ui::FilenameToURLPolicy::DO_NOT_CONVERT_FILENAMES);
        !url_infos.empty()) {
      dragged_url_ = url_infos.front().url;
    }
    dragged_more_than_text_ =
        data->HasURL(ui::FilenameToURLPolicy::DO_NOT_CONVERT_FILENAMES) ||
        data->HasFile() || data->HasHtml();
    allowed_operations_ = allowed_operations;
    for (auto& observer : observers_) {
      observer.OnDragStarted();
    }
    if (drop_callback_) {
      std::move(drop_callback_).Run(*data);
    }
    // A drop target can only pick an operation that the source allows.
    // `ui::mojom::DragOperation` values match the `ui::DragDropTypes` bits.
    return (static_cast<int>(drop_result_) & allowed_operations)
               ? drop_result_
               : ui::mojom::DragOperation::kNone;
  }
  void DragCancel() override {}
  bool IsDragDropInProgress() override { return false; }
  void AddObserver(aura::client::DragDropClientObserver* observer) override {
    observers_.AddObserver(observer);
  }
  void RemoveObserver(aura::client::DragDropClientObserver* observer) override {
    observers_.RemoveObserver(observer);
  }
#if BUILDFLAG(IS_LINUX)
  void UpdateDragImage(const gfx::ImageSkia& image,
                       const gfx::Vector2d& offset) override {}
#endif  // BUILDFLAG(IS_LINUX)

 private:
  const raw_ptr<aura::Window> root_window_;
  const raw_ptr<aura::client::DragDropClient> original_client_;
  base::ObserverList<aura::client::DragDropClientObserver>::Unchecked
      observers_;
  ui::mojom::DragOperation drop_result_ = ui::mojom::DragOperation::kNone;
  base::OnceCallback<void(const ui::OSExchangeData&)> drop_callback_;
  bool drag_started_ = false;
  std::u16string dragged_text_;
  GURL dragged_url_;
  bool dragged_more_than_text_ = false;
  int allowed_operations_ = ui::DragDropTypes::DRAG_NONE;
};

}  // namespace

// Tests dragging the selected text of the WebUI input, and dropping on the
// input, like in the native omnibox. `TestDragDropClient` stands in for the
// platform's drag and drop, so that the tests can check what is dragged, and
// deliver the drag back to the popup.
class FullWebUIOmniboxDragInteractiveTest
    : public FullWebUIOmniboxInteractiveTest {
 public:
  void TearDownOnMainThread() override {
    drop_simulator_.reset();
    // Restore the platform's drag and drop client while the browser window is
    // alive, in case a failed step skipped `ResetDragDropClient()`.
    ResetDragDropClientNow();
    FullWebUIOmniboxInteractiveTest::TearDownOnMainThread();
  }

 protected:
  // Selects the characters from `start` to `end` of the WebUI input's text.
  auto SelectWebUIText(size_t start, size_t end) {
    return Steps(
        InAnyContext(ExecuteJsAt(kPopupWebView, kWebUIInput,
                                 base::StringPrintf(R"((el) => {
              el.setSelectionRange(%zu, %zu);
              document.dispatchEvent(new Event('selectionchange'));
            })",
                                                    start, end))),
        InAnyContext(CheckWebUIInputSelection(base::checked_cast<int>(start),
                                              base::checked_cast<int>(end))));
  }

  // Focuses the omnibox on a page, types `text` and selects the characters from
  // `start` to `end`.
  auto TypeAndSelectWebUIText(const std::string& text,
                              size_t start,
                              size_t end) {
    return Steps(
        OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
        InputWebUIText(text), WaitForWebUIInputValue(text),
        SelectWebUIText(start, end),
        // Make sure that the mouse events below reach the WebUI input rather
        // than the native omnibox.
        WaitForPopupToStopForwardingMouseEvents());
  }

  // Opens `url` in a tab and focuses the omnibox, which shows `display_text`
  // for the page, all of it selected.
  auto OpenTabAndFocusOmniboxOnUrl(const GURL& url,
                                   const std::string& display_text) {
    return Steps(OpenInitialTabAndFocusOmnibox(kTab1, url),
                 WaitForWebUIInputValue(display_text),
                 InAnyContext(CheckWebUIInputSelection(
                     0, base::checked_cast<int>(display_text.length()))),
                 // Make sure that the mouse events below reach the WebUI input
                 // rather than the native omnibox.
                 WaitForPopupToStopForwardingMouseEvents());
  }

  auto SetUpDragDropClient() {
    return Do([this]() {
      // The popup's web contents start drags through the drag and drop client
      // of the popup's root window. That's the browser window's root, unless
      // the popup is a desktop widget with its own root.
      views::Widget* const popup_widget = GetPopupActivationWidget(browser());
      ASSERT_TRUE(popup_widget);
      aura::Window* const root_window =
          popup_widget->GetNativeWindow()->GetRootWindow();
      drag_drop_client_ = std::make_unique<TestDragDropClient>(root_window);
      event_generator_ =
          std::make_unique<ui::test::EventGenerator>(root_window);
      // Have aura report the mouse buttons as pressed by the events it
      // received, which the drag start checks.
      aura::test::EnvTestHelper(aura::Env::GetInstance())
          .SetInputStateLookup(nullptr);
    });
  }

  auto ResetDragDropClient() {
    return Do([this]() { ResetDragDropClientNow(); });
  }

  // Presses the mouse at `char_offset` of the WebUI input's text, and moves it
  // a little, which starts a drag of the selected text that the press is on.
  // The mouse stays over the popup, since the drag start checks that it is
  // over the web contents that starts the drag.
  //
  // `TestDragDropClient` delivers the drop while the button is still pressed,
  // unlike the platform, which drops when it's released. So the button is
  // pressed through aura rather than the platform, since a mouse move that the
  // platform sends with its button pressed after the drop, e.g. as windows
  // change under the cursor on Windows, would select text in the input. The
  // platform's cursor is still moved to the press, as aura also takes the
  // mouse location from the platform's events, which the drag start checks.
  auto StartDraggingFromWebUIInput(size_t char_offset) {
    return Steps(
        MoveMouseToWebUIInputCharOffset(char_offset), Do([this]() {
          const gfx::Point press_point =
              display::Screen::Get()->GetCursorScreenPoint();
          event_generator_->MoveMouseTo(press_point);
          event_generator_->PressLeftButton();
          event_generator_->MoveMouseTo(press_point + gfx::Vector2d(10, 0));
        }),
        PollUntil([this]() { return drag_drop_client_->drag_started(); },
                  "WaitForDragStarted"));
  }

  // Releases the mouse button that `StartDraggingFromWebUIInput()` pressed.
  auto ReleaseDraggingMouse() {
    return Do([this]() { event_generator_->ReleaseLeftButton(); });
  }

  // Checks that the drag that `StartDraggingFromWebUIInput()` started carries
  // only `text`, which a drop target can copy or move.
  auto CheckDraggedText(const std::u16string& text) {
    return Do([this, text]() {
      EXPECT_EQ(text, drag_drop_client_->dragged_text());
      EXPECT_FALSE(drag_drop_client_->dragged_more_than_text());
      EXPECT_EQ(ui::DragDropTypes::DRAG_COPY | ui::DragDropTypes::DRAG_MOVE,
                drag_drop_client_->allowed_operations());
    });
  }

  // Checks that the drag that `StartDraggingFromWebUIInput()` started carries
  // `url`, both as a URL and as its text, which a drop target can copy, move
  // or link to.
  auto CheckDraggedUrl(const GURL& url) {
    return Do([this, url]() {
      EXPECT_EQ(base::UTF8ToUTF16(url.spec()),
                drag_drop_client_->dragged_text());
      EXPECT_EQ(url, drag_drop_client_->dragged_url());
      EXPECT_EQ(ui::DragDropTypes::DRAG_COPY | ui::DragDropTypes::DRAG_MOVE |
                    ui::DragDropTypes::DRAG_LINK,
                drag_drop_client_->allowed_operations());
    });
  }

  // Checks that the drag that `StartDraggingFromWebUIInput()` started carries
  // what the native omnibox drags for `selected_text`: a selection that starts
  // at the start of the omnibox's text and isn't all of the page's unedited
  // text. The native omnibox gets the URL to drag for it, if any, from the
  // autocomplete classifier. The WebUI omnibox can't use the classifier while
  // a drag starts, and parses the text instead.
  auto CheckDragMatchesNativeOmnibox(const std::string& selected_text) {
    return Do([this, selected_text]() {
      OmniboxClient* const client = GetOmniboxControllerForTest()->client();
      std::u16string text = base::UTF8ToUTF16(selected_text);
      GURL url;
      bool write_url = false;
      // What `OmniboxViewViews::OnWriteDragData()` gets from
      // `OmniboxEditModel::AdjustTextForCopy()` once
      // `OmniboxViewViews::OnMouseDragged()` has closed the popup.
      omnibox::AdjustTextForCopy(
          /*sel_min=*/0, &text, /*has_user_modified_text=*/true,
          /*is_keyword_selected=*/false, /*current_popup_match=*/std::nullopt,
          client->GetNavigationEntryURL(), client->GetAutocompleteClassifier(),
          client->GetPageClassification(/*is_prefetch=*/false), &url,
          &write_url);
      EXPECT_EQ(text, drag_drop_client_->dragged_text());
      EXPECT_EQ(write_url ? url : GURL(), drag_drop_client_->dragged_url());
    });
  }

  // Has the drag deliver a drop of its text to the WebUI input, past the end
  // of its text, where any small layout shift still lands, unlike a character
  // boundary. The drag then ends with `drop_result`. `key_modifiers` are the
  // `blink::WebInputEvent` modifiers held during the drop.
  auto DropOnWebUIInputPastEnd(ui::mojom::DragOperation drop_result,
                               int key_modifiers = 0) {
    return Do([this, drop_result, key_modifiers]() {
      content::WebContents* const contents = GetPopupWebContents();
      const gfx::PointF client_point = GetWebUIInputPointPastEnd(contents);
      drag_drop_client_->SetDrop(
          drop_result,
          base::BindLambdaForTesting([contents, client_point, key_modifiers](
                                         const ui::OSExchangeData& data) {
            DeliverDrop(contents, client_point, data, key_modifiers);
          }));
    });
  }

  // Drags what `write_data` writes over the WebUI input, as if from another
  // window or application, and drops it past the end of the input's text. The
  // drag goes through the popup's `content::WebContentsView`, like one that
  // the platform delivers, so the browser filters the data and focuses the
  // popup's web contents as it does for a real drop.
  auto DropOnWebUIInputFromOutside(
      base::RepeatingCallback<void(ui::OSExchangeData&)> write_data) {
    return Steps(
        Do([this, write_data]() {
          content::WebContents* const contents = GetPopupWebContents();
          // Lets the drop wait until the drag has reached the input.
          ASSERT_TRUE(content::ExecJs(contents, R"(
                window.webUIInputDraggedOver = false;
                document.querySelector('omnibox-full-app')
                    .shadowRoot.querySelector('omnibox-popup-searchbox')
                    .shadowRoot.querySelector('cr-searchbox-input')
                    .shadowRoot.querySelector('#input')
                    .addEventListener('dragover', () => {
                      window.webUIInputDraggedOver = true;
                    }, {once: true});)"));
          drop_point_ =
              gfx::ToRoundedPoint(GetWebUIInputPointPastEnd(contents));
          auto data = std::make_unique<ui::OSExchangeData>();
          write_data.Run(*data);
          drop_simulator_ =
              std::make_unique<drag_and_drop_test_utils::DragAndDropSimulator>(
                  contents);
          ASSERT_TRUE(
              drop_simulator_->SimulateDragEnter(drop_point_, std::move(data)));
        }),
        WaitForJsConditionAt(kPopupWebView, kWebUIInput,
                             "() => window.webUIInputDraggedOver"),
        Do([this]() {
          ASSERT_TRUE(drop_simulator_->SimulateDrop(drop_point_));
          drop_simulator_.reset();
        }));
  }

  // Checks that the active tab still shows the page that the tests open.
  auto CheckNotNavigated() {
    return CheckResult(
        [this]() {
          return browser()
              ->tab_strip_model()
              ->GetActiveWebContents()
              ->GetLastCommittedURL();
        },
        GURL("chrome://version/"), "CheckNotNavigated");
  }

  std::unique_ptr<TestDragDropClient> drag_drop_client_;

 private:
  content::WebContents* GetPopupWebContents() {
    return views::AsViewClass<views::WebView>(GetActivePopupWebView().Run())
        ->GetWebContents();
  }

  // Returns a point of `contents`, the popup's web contents, that is a little
  // past the end of the WebUI input's text, inside the input's text area,
  // which takes drops, unlike its padding.
  static gfx::PointF GetWebUIInputPointPastEnd(content::WebContents* contents) {
    const content::EvalJsResult result = content::EvalJs(contents, R"(
          (() => {
            const input = document.querySelector('omnibox-full-app')
                .shadowRoot.querySelector('omnibox-popup-searchbox')
                .shadowRoot.querySelector('cr-searchbox-input')
                .shadowRoot.querySelector('#input');
            const style = getComputedStyle(input);
            const context = document.createElement('canvas').getContext('2d');
            context.font = [style.fontStyle, style.fontWeight, style.fontSize,
                            style.fontFamily].join(' ');
            const rect = input.getBoundingClientRect();
            const textLeft = rect.left + parseFloat(style.borderLeftWidth) +
                parseFloat(style.paddingLeft) - input.scrollLeft;
            const textAreaRight = rect.right -
                parseFloat(style.borderRightWidth) -
                parseFloat(style.paddingRight);
            return [
              Math.min(textLeft + context.measureText(input.value).width + 20,
                       textAreaRight - 1),
              rect.top + rect.height / 2,
            ];
          })())");
    const base::ListValue& point = result.ExtractList();
    return gfx::PointF(point[0].GetDouble(), point[1].GetDouble());
  }

  // Delivers a drop of the text of `data` at `client_point` to `contents`,
  // through the same calls as `WebContentsViewAura` for a drag over it.
  static void DeliverDrop(content::WebContents* contents,
                          const gfx::PointF& client_point,
                          const ui::OSExchangeData& data,
                          int key_modifiers) {
    content::DropData drop_data;
    drop_data.did_originate_from_renderer = true;
    drop_data.text = data.GetString();
    const gfx::PointF screen_point =
        client_point + contents->GetContainerBounds().OffsetFromOrigin();
    const auto operations = static_cast<blink::DragOperationsMask>(
        blink::kDragOperationCopy | blink::kDragOperationMove);
    content::RenderWidgetHost* const rwh =
        contents->GetPrimaryMainFrame()->GetRenderWidgetHost();
    rwh->FilterDropData(&drop_data);
    rwh->DragTargetDragEnter(drop_data, client_point, screen_point, operations,
                             key_modifiers, base::DoNothing());
    rwh->DragTargetDragOver(client_point, screen_point, operations,
                            key_modifiers, base::DoNothing());
    // `WebContentsViewAura` sets this from the reply to the drag over, which
    // the editable input handles.
    drop_data.document_is_handling_drag = true;
    rwh->DragTargetDrop(drop_data, client_point, screen_point, key_modifiers,
                        base::DoNothing());
  }

  void ResetDragDropClientNow() {
    if (!drag_drop_client_) {
      return;
    }
    event_generator_.reset();
    aura::test::EnvTestHelper(aura::Env::GetInstance())
        .SetInputStateLookup(aura::InputStateLookup::Create());
    drag_drop_client_.reset();
  }

  // Presses and releases the mouse button for drags. See
  // `StartDraggingFromWebUIInput()`.
  std::unique_ptr<ui::test::EventGenerator> event_generator_;
  // Delivers a drag from outside the browser to the popup, and where in the
  // popup's web contents it drops. See `DropOnWebUIInputFromOutside()`.
  std::unique_ptr<drag_and_drop_test_utils::DragAndDropSimulator>
      drop_simulator_;
  gfx::Point drop_point_;
};

// Verifies that, like in the native omnibox, dragging the selected text out of
// the omnibox drags the text, which can be copied or moved, and closes the
// suggestions dropdown, so that it doesn't cover drop targets. The omnibox
// keeps its text and focus after the drop, with the dropdown still closed.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxDragInteractiveTest,
                       DragSelectedTextOut) {
  // TODO(crbug.com/592611322): Unskip once dragging text out of the WebUI input
  // in the location bar starts a drag.
  if (SkipIfHostUnboundedInLocationBar(
          "Dragging text out of the popup in the location "
          "bar doesn't start a drag.")) {
    return;
  }
  RunTestSequence(
      TypeAndSelectWebUIText("hello world", 0, 11),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"),
      SetUpDragDropClient(), Do([this]() {
        drag_drop_client_->SetDrop(ui::mojom::DragOperation::kCopy);
      }),
      StartDraggingFromWebUIInput(2), CheckDraggedText(u"hello world"),
      ReleaseDraggingMouse(), ResetDragDropClient(),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      InAnyContext(CheckJsResultAt(kPopupWebView, kWebUIInput,
                                   "(el) => el.value", "hello world")),
      CheckOmniboxFocus(true), CheckUserInputInProgress(true));
}

// Verifies that, like in the native omnibox, dragging all of the page's URL
// out of the omnibox drags the URL itself, which a drop target can also link
// to, rather than the text that the omnibox shows for it, e.g. without
// "http://". The omnibox keeps showing the URL as it did.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxDragInteractiveTest, DragWholeUrlOut) {
  // TODO(crbug.com/592611322): Unskip once dragging text out of the WebUI input
  // in the location bar starts a drag.
  if (SkipIfHostUnboundedInLocationBar(
          "Dragging text out of the popup in the location "
          "bar doesn't start a drag.")) {
    return;
  }
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  // The omnibox shows the URL without its scheme, elided or not.
  const std::string display_url = url.spec().substr(strlen("http://"));

  RunTestSequence(
      OpenTabAndFocusOmniboxOnUrl(url, display_url), SetUpDragDropClient(),
      Do([this]() {
        drag_drop_client_->SetDrop(ui::mojom::DragOperation::kCopy);
      }),
      StartDraggingFromWebUIInput(2), CheckDraggedUrl(url),
      ReleaseDraggingMouse(), ResetDragDropClient(),
      InAnyContext(CheckJsResultAt(kPopupWebView, kWebUIInput,
                                   "(el) => el.value", display_url)),
      CheckOmniboxFocus(true), CheckUserInputInProgress(false));
}

// Verifies that dragging all of the page's URL out of the omnibox also drags
// the URL itself once the omnibox shows the unelided URL, here after the focus
// location shortcut.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxDragInteractiveTest,
                       DragWholeUnelidedUrlOut) {
  // TODO(crbug.com/592611322): Unskip once dragging text out of the WebUI input
  // in the location bar starts a drag.
  if (SkipIfHostUnboundedInLocationBar(
          "Dragging text out of the popup in the location "
          "bar doesn't start a drag.")) {
    return;
  }
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL url = embedded_https_test_server().GetURL("/title1.html");
  const std::string full_url = url.spec();
  // Steady-state display text strips the https:// scheme.
  const std::string display_url = full_url.substr(strlen("https://"));

  RunTestSequence(OpenTabAndFocusOmniboxOnUrl(url, display_url),
                  WaitForPopupTransitionLockout(),
                  InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_L,
                                            ui::EF_PLATFORM_ACCELERATOR)),
                  WaitForWebUIInputValue(full_url),
                  InAnyContext(CheckWebUIInputSelection(0, full_url.length())),
                  SetUpDragDropClient(), Do([this]() {
                    drag_drop_client_->SetDrop(ui::mojom::DragOperation::kCopy);
                  }),
                  StartDraggingFromWebUIInput(2), CheckDraggedUrl(url),
                  ReleaseDraggingMouse(), ResetDragDropClient(),
                  InAnyContext(CheckJsResultAt(kPopupWebView, kWebUIInput,
                                               "(el) => el.value", full_url)),
                  CheckOmniboxFocus(true), CheckUserInputInProgress(false));
}

// Verifies that dragging all of the URL of a WebUI page out of the omnibox
// drags the URL too. The browser only lets the popup drag a URL that its
// process may request, which includes the URLs of WebUI pages.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxDragInteractiveTest,
                       DragWholeWebUIUrlOut) {
  const GURL url("chrome://version/");
  RunTestSequence(OpenTabAndFocusOmniboxOnUrl(url, "chrome://version"),
                  SetUpDragDropClient(), Do([this]() {
                    drag_drop_client_->SetDrop(ui::mojom::DragOperation::kCopy);
                  }),
                  StartDraggingFromWebUIInput(2), CheckDraggedUrl(url),
                  ReleaseDraggingMouse(), ResetDragDropClient());
}

// Verifies that dragging all of a URL that the browser doesn't let the popup
// drag as a URL, here a view-source: URL, drags the text that the omnibox
// shows for it, rather than the URL that the browser would replace it with.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxDragInteractiveTest,
                       DragWholeBlockedUrlOutDragsText) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL page_url = embedded_test_server()->GetURL("/title1.html");
  const GURL url("view-source:" + page_url.spec());
  // The omnibox shows the URL without the scheme of the page.
  const std::string display_url =
      "view-source:" + page_url.spec().substr(strlen("http://"));

  RunTestSequence(OpenTabAndFocusOmniboxOnUrl(url, display_url),
                  SetUpDragDropClient(), Do([this]() {
                    drag_drop_client_->SetDrop(ui::mojom::DragOperation::kCopy);
                  }),
                  StartDraggingFromWebUIInput(2),
                  CheckDraggedText(base::UTF8ToUTF16(display_url)),
                  ReleaseDraggingMouse(), ResetDragDropClient());
}

// Verifies that, like in the native omnibox, dragging part of the page's URL
// that doesn't start at its start out of the omnibox drags that text rather
// than a URL.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxDragInteractiveTest, DragPartOfUrlOut) {
  // TODO(crbug.com/592611322): Unskip once dragging text out of the WebUI input
  // in the location bar starts a drag.
  if (SkipIfHostUnboundedInLocationBar(
          "Dragging text out of the popup in the location "
          "bar doesn't start a drag.")) {
    return;
  }
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL url = embedded_https_test_server().GetURL("/title1.html");
  // Steady-state display text strips the https:// scheme.
  const std::string display_url = url.spec().substr(strlen("https://"));
  // The "title1" of the "/title1.html" path.
  const size_t start = display_url.find("title1");
  ASSERT_NE(start, std::string::npos);
  const size_t end = start + strlen("title1");

  RunTestSequence(
      OpenTabAndFocusOmniboxOnUrl(url, display_url),
      SelectWebUIText(start, end), SetUpDragDropClient(), Do([this]() {
        drag_drop_client_->SetDrop(ui::mojom::DragOperation::kCopy);
      }),
      StartDraggingFromWebUIInput(start + 2), CheckDraggedText(u"title1"),
      ReleaseDraggingMouse(), ResetDragDropClient());
}

// Verifies that, like in the native omnibox, dragging part of the page's URL
// that starts at its start and has all of its host out of the omnibox drags
// the URL that this text stands for, which a drop target can also link to.
// The URL has the scheme of the page, which the omnibox doesn't show.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxDragInteractiveTest, DragStartOfUrlOut) {
  // TODO(crbug.com/592611322): Unskip once dragging text out of the WebUI input
  // in the location bar starts a drag.
  if (SkipIfHostUnboundedInLocationBar(
          "Dragging text out of the popup in the location "
          "bar doesn't start a drag.")) {
    return;
  }
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL url = embedded_https_test_server().GetURL("/title1.html");
  // Steady-state display text strips the https:// scheme.
  const std::string display_url = url.spec().substr(strlen("https://"));
  // The host and the port of the URL.
  const std::string host_port = display_url.substr(0, display_url.find('/'));

  RunTestSequence(OpenTabAndFocusOmniboxOnUrl(url, display_url),
                  SelectWebUIText(0, host_port.length()), SetUpDragDropClient(),
                  Do([this]() {
                    drag_drop_client_->SetDrop(ui::mojom::DragOperation::kCopy);
                  }),
                  StartDraggingFromWebUIInput(2),
                  CheckDraggedUrl(url.GetWithEmptyPath()),
                  CheckDragMatchesNativeOmnibox(host_port),
                  ReleaseDraggingMouse(), ResetDragDropClient());
}

// Verifies that, like in the native omnibox, dragging the user's text out of
// the omnibox drags a URL if the text stands for one on the host of the page,
// here the URL of another page of its site, with the scheme of the page.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxDragInteractiveTest,
                       DragTypedUrlOnPageHostOut) {
  // TODO(crbug.com/592611322): Unskip once dragging text out of the WebUI input
  // in the location bar starts a drag.
  if (SkipIfHostUnboundedInLocationBar(
          "Dragging text out of the popup in the location "
          "bar doesn't start a drag.")) {
    return;
  }
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL url = embedded_https_test_server().GetURL("/title1.html");
  // Steady-state display text strips the https:// scheme.
  const std::string display_url = url.spec().substr(strlen("https://"));
  const GURL typed_url = embedded_https_test_server().GetURL("/title2.html");
  const std::string text = typed_url.spec().substr(strlen("https://"));

  RunTestSequence(OpenTabAndFocusOmniboxOnUrl(url, display_url),
                  InputWebUIText(text), SelectWebUIText(0, text.length()),
                  SetUpDragDropClient(), Do([this]() {
                    drag_drop_client_->SetDrop(ui::mojom::DragOperation::kCopy);
                  }),
                  StartDraggingFromWebUIInput(2), CheckDraggedUrl(typed_url),
                  CheckDragMatchesNativeOmnibox(text), ReleaseDraggingMouse(),
                  ResetDragDropClient(),
                  // The omnibox keeps the user's text.
                  InAnyContext(CheckJsResultAt(kPopupWebView, kWebUIInput,
                                               "(el) => el.value", text)),
                  CheckUserInputInProgress(true));
}

// Verifies that, like in the native omnibox, dragging the user's text out of
// the omnibox drags the text itself if it stands for a URL on another host
// than the page's, here on "localhost" rather than "127.0.0.1".
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxDragInteractiveTest,
                       DragTypedUrlOnOtherHostOutDragsText) {
  // TODO(crbug.com/592611322): Unskip once dragging text out of the WebUI input
  // in the location bar starts a drag.
  if (SkipIfHostUnboundedInLocationBar(
          "Dragging text out of the popup in the location "
          "bar doesn't start a drag.")) {
    return;
  }
  ASSERT_TRUE(embedded_https_test_server().Start());
  const GURL url = embedded_https_test_server().GetURL("/title1.html");
  // Steady-state display text strips the https:// scheme.
  const std::string display_url = url.spec().substr(strlen("https://"));
  const std::string text =
      base::StrCat({"localhost:", url.port(), "/title1.html"});

  RunTestSequence(
      OpenTabAndFocusOmniboxOnUrl(url, display_url), InputWebUIText(text),
      SelectWebUIText(0, text.length()), SetUpDragDropClient(), Do([this]() {
        drag_drop_client_->SetDrop(ui::mojom::DragOperation::kCopy);
      }),
      StartDraggingFromWebUIInput(2), CheckDraggedText(base::UTF8ToUTF16(text)),
      CheckDragMatchesNativeOmnibox(text), ReleaseDraggingMouse(),
      ResetDragDropClient());
}

// Verifies that, like in the native omnibox, dropping text dragged out of the
// omnibox back into it moves the text there as user input, without navigating,
// with the caret after the moved text, and that a single undo moves it back.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxDragInteractiveTest,
                       DropDraggedTextOnSelfMovesText) {
  // TODO(crbug.com/592611322): Unskip once dragging text out of the WebUI input
  // in the location bar starts a drag.
  if (SkipIfHostUnboundedInLocationBar(
          "Dragging text out of the popup in the location "
          "bar doesn't start a drag.")) {
    return;
  }
  RunTestSequence(
      TypeAndSelectWebUIText("helloworld", 0, 5), SetUpDragDropClient(),
      DropOnWebUIInputPastEnd(ui::mojom::DragOperation::kMove),
      // Press on "hello".
      StartDraggingFromWebUIInput(2), WaitForWebUIInputValue("worldhello"),
      InAnyContext(CheckWebUIInputSelection(10, 10)), ReleaseDraggingMouse(),
      ResetDragDropClient(), WaitForOmniboxText(u"worldhello"),
      CheckUserInputInProgress(true), CheckNotNavigated(),
      PressWebUIAcceleratorKey(ui::VKEY_Z),
      WaitForWebUIInputValue("helloworld"),
      InAnyContext(CheckWebUIInputSelection(0, 5)));
}

// Verifies that, like in the native omnibox, dropping text dragged out of the
// omnibox back into it with the copy modifier held copies the text there.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxDragInteractiveTest,
                       DropDraggedTextOnSelfWithCopyModifierCopiesText) {
  // TODO(crbug.com/592611322): Unskip once dragging text out of the WebUI input
  // in the location bar starts a drag.
  if (SkipIfHostUnboundedInLocationBar(
          "Dragging text out of the popup in the location "
          "bar doesn't start a drag.")) {
    return;
  }
  RunTestSequence(
      TypeAndSelectWebUIText("helloworld", 0, 5), SetUpDragDropClient(),
      DropOnWebUIInputPastEnd(ui::mojom::DragOperation::kCopy,
#if BUILDFLAG(IS_MAC)
                              blink::WebInputEvent::kAltKey
#else
                              blink::WebInputEvent::kControlKey
#endif
                              ),
      StartDraggingFromWebUIInput(2), WaitForWebUIInputValue("helloworldhello"),
      InAnyContext(CheckWebUIInputSelection(15, 15)), ReleaseDraggingMouse(),
      ResetDragDropClient(), WaitForOmniboxText(u"helloworldhello"));
}

// Verifies that, like in the native omnibox, dropping a link dragged from
// elsewhere on the focused omnibox replaces all of its text with the link's
// URL, selects it and shows suggestions for it, without navigating, and that
// Enter then opens the URL.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxDragInteractiveTest,
                       DropLinkFromOutsideReplacesText) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url = embedded_test_server()->GetURL("/title2.html");
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("hello"),
      DropOnWebUIInputFromOutside(base::BindLambdaForTesting(
          [url](ui::OSExchangeData& data) { data.SetURL(url, u"Link"); })),
      WaitForWebUIInputValue(url.spec()),
      WaitForOmniboxText(base::UTF8ToUTF16(url.spec())),
      CheckUserInputInProgress(true), WaitForOmniboxFocus(true),
      WaitForJsConditionAt(
          kPopupWebView, kPopupSearchbox,
          base::StringPrintf("(el) => !!el && el.dropdownIsVisible && "
                             "el.result?.input === '%s'",
                             url.spec().c_str())),
      // The suggestions leave the URL as it is, all of it selected.
      InAnyContext(CheckJsResultAt(kPopupWebView, kWebUIInput,
                                   "(el) => el.value", url.spec())),
      InAnyContext(CheckWebUIInputSelection(0, url.spec().length())),
      CheckNotNavigated(),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_RETURN, ui::EF_NONE)
                       .SetMustRemainVisible(false)),
      PollUntil(
          [this, url]() {
            return browser()
                       ->tab_strip_model()
                       ->GetActiveWebContents()
                       ->GetLastCommittedURL() == url;
          },
          "WaitForDroppedUrlCommitted"));
}

// Verifies that, like in the native omnibox, text dropped on the omnibox has
// its whitespace collapsed and its "javascript:" scheme stripped, here one
// that only forms once a line break is removed.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxDragInteractiveTest,
                       DropTextFromOutsideStripsJavascriptScheme) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("hello"),
      DropOnWebUIInputFromOutside(
          base::BindLambdaForTesting([](ui::OSExchangeData& data) {
            data.SetString(u" java\nscript:alert(1) ");
          })),
      WaitForWebUIInputValue("alert(1)"),
      InAnyContext(CheckWebUIInputSelection(0, 8)),
      WaitForOmniboxText(u"alert(1)"), CheckNotNavigated());
}

// Verifies that dropping a link with a "javascript:" URL on the omnibox, e.g.
// a bookmarklet link dragged from a page, also strips the scheme. The browser
// doesn't pass such a URL to the popup, only the text of the drag.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxDragInteractiveTest,
                       DropJavascriptLinkFromOutsideStripsScheme) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("hello"),
      DropOnWebUIInputFromOutside(
          base::BindLambdaForTesting([](ui::OSExchangeData& data) {
            data.SetURL(GURL("javascript:alert(1)"), u"Link");
          })),
      WaitForWebUIInputValue("alert(1)"),
      InAnyContext(CheckWebUIInputSelection(0, 8)),
      WaitForOmniboxText(u"alert(1)"), CheckNotNavigated());
}

// Verifies that, like in the native omnibox, dropping text on the omnibox
// while it isn't focused, e.g. text dragged from the page while a draft keeps
// the popup open, replaces the draft with the text, selects it and focuses the
// omnibox.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxDragInteractiveTest,
                       DropTextFromOutsideOnUnfocusedDraftFocusesOmnibox) {
  RunTestSequence(
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InputWebUIText("hello"), ClickWebPageBody(kTab1),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      WaitForVisibleOmniboxUnfocused(),
      DropOnWebUIInputFromOutside(base::BindLambdaForTesting(
          [](ui::OSExchangeData& data) { data.SetString(u"dropped text"); })),
      WaitForWebUIInputValue("dropped text"), WaitForOmniboxFocus(true),
      WaitForOmniboxText(u"dropped text"), CheckUserInputInProgress(true),
      // Unlike a drop on the unfocused native omnibox, the drop queries
      // autocomplete, which is how the dropped text reaches the browser.
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => !!el && el.dropdownIsVisible && "
                           "el.result?.input === 'dropped text'"),
      // Focusing the omnibox and the suggestions leave the dropped text as it
      // is, all of it selected.
      InAnyContext(CheckJsResultAt(kPopupWebView, kWebUIInput,
                                   "(el) => el.value", "dropped text")),
      InAnyContext(CheckWebUIInputSelection(0, 12)), CheckNotNavigated());
}

INSTANTIATE_TEST_SUITE_P(All,
                         FullWebUIOmniboxDragInteractiveTest,
                         AllPopupHostTestParams(),
                         &FullWebUIOmniboxTestParamsName);
#endif  // defined(USE_AURA) && !BUILDFLAG(IS_CHROMEOS)

// Fakes a Google search results page by pointing the Google base URL at an
// HTTPS test server. The default (Google) search engine's search and suggest
// URLs are then on that server, which serves a page for its search URL.
class FullWebUIOmniboxFakeGoogleSrpInteractiveTest
    : public FullWebUIOmniboxInteractiveTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    FullWebUIOmniboxInteractiveTest::SetUpCommandLine(command_line);
    embedded_https_test_server().RegisterRequestHandler(
        base::BindRepeating(&ServeSearchResultsPage));
    ASSERT_TRUE(embedded_https_test_server().InitializeAndListen());
    command_line->AppendSwitchASCII(
        switches::kGoogleBaseURL,
        embedded_https_test_server().base_url().spec());
  }

 protected:
  void PreRunTestOnMainThread() override {
    // Serve before the base class waits for the initial tab to stop loading,
    // since the initial New Tab Page can wait on requests to the Google base
    // URL (e.g. for the One Google Bar). Serving only from
    // `SetUpOnMainThread()`, which runs after that wait, can deadlock.
    embedded_https_test_server().StartAcceptingConnections();
    FullWebUIOmniboxInteractiveTest::PreRunTestOnMainThread();
  }

 private:
  static std::unique_ptr<net::test_server::HttpResponse> ServeSearchResultsPage(
      const net::test_server::HttpRequest& request) {
    if (request.GetURL().path() != "/search") {
      return nullptr;
    }
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_content_type("text/html");
    response->set_content("<title>Search results</title>Search results");
    return response;
  }
};

// Verifies that a real click on the unfocused omnibox on a Google search
// results page opens the Full popup with its input focused, all of its text
// selected, and the zero-prefix suggestions dropdown showing.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxFakeGoogleSrpInteractiveTest,
                       ClickUnfocusedOmniboxOnSrpOpensZeroSuggest) {
  const GURL url = embedded_https_test_server().GetURL("/search?q=foo");

  RunTestSequence(WaitForBrowserActive(), AddInstrumentedTab(kTab1, url),
                  WaitForWebContentsReady(kTab1), WaitForPopupDismissed(),
                  CheckPageClassification(&omnibox::IsSearchResultsPage),
                  ClickUnfocusedOmniboxAndWaitForZeroSuggestDropdown(),
                  WaitForWebUIInputAllSelected());
}

INSTANTIATE_TEST_SUITE_P(All,
                         FullWebUIOmniboxFakeGoogleSrpInteractiveTest,
                         AllPopupHostTestParams(),
                         &FullWebUIOmniboxTestParamsName);

class FullWebUIOmniboxSrpDraftingInteractiveTest
    : public FullWebUIOmniboxInteractiveTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    FullWebUIOmniboxInteractiveTest::SetUpCommandLine(command_line);
    embedded_https_test_server().RegisterRequestHandler(
        base::BindRepeating(&ServeSearchResultsPage));
    ASSERT_TRUE(embedded_https_test_server().InitializeAndListen());
    command_line->AppendSwitchASCII(
        switches::kGoogleBaseURL,
        embedded_https_test_server().base_url().spec());
  }

 protected:
  void PreRunTestOnMainThread() override {
    embedded_https_test_server().StartAcceptingConnections();
    FullWebUIOmniboxInteractiveTest::PreRunTestOnMainThread();
  }

  auto WaitForTestServerSearchCommitted(const std::string& expected_query) {
    return PollUntil(
        [this, expected_query]() {
          content::WebContents* contents =
              browser()->tab_strip_model()->GetActiveWebContents();
          if (!contents || contents->IsLoading()) {
            return false;
          }
          const GURL& url = contents->GetLastCommittedURL();
          std::string query;
          return url.host() == embedded_https_test_server().base_url().host() &&
                 url.path() == "/search" &&
                 net::GetValueForKeyInQuery(url, "q", &query) &&
                 query == expected_query;
        },
        "WaitForTestServerSearchCommitted");
  }

 private:
  static std::unique_ptr<net::test_server::HttpResponse> ServeSearchResultsPage(
      const net::test_server::HttpRequest& request) {
    if (request.GetURL().path() != "/search") {
      return nullptr;
    }
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_content_type("text/html");
    response->set_content("<title>Search results</title>Search results");
    return response;
  }
};

IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxSrpDraftingInteractiveTest,
                       DraftingFlowOnSrp) {
  // TODO(crbug.com/592611474): Unskip once the WebUI input shows its focus ring
  // in the location bar.
  if (SkipIfHostUnboundedInLocationBar(
          "The WebUI input has no focus ring in the location bar.")) {
    return;
  }
  RunTestSequence(
      // 1. Search for "cats" from the initial NTP to land on a Google SRP.
      FocusOmniboxOnInitialNtp(kTab1), WaitForPopupActive(),
      TypeWebUITextWithKeyPresses("cats"),
      InAnyContext(WaitForWebUIInputValue("cats")),
      WaitForVerbatimMatch(kPopupWebView, kDefaultMatchSuggestion, "cats"),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_RETURN, ui::EF_NONE)
                       .SetMustRemainVisible(false)),
      WaitForTestServerSearchCommitted("cats"), WaitForWebContentsReady(kTab1),
      WaitForPopupDismissed(), WaitForPopupState(OmniboxPopupState::kNone),
      CheckUserInputInProgress(false), UninstrumentWebContents(kPopupWebView),
      CheckPageClassification(&omnibox::IsSearchResultsPage),

      // 2. Click the unfocused omnibox on the "cats" SRP and type "dogs" with
      // real key presses; suggestions open.
      ClickUnfocusedOmnibox(), WaitForPopupReady(), WaitForPopupActive(),
      WaitForWebUIInputAllSelected(), WaitForPopupToStopForwardingMouseEvents(),
      TypeWebUITextWithKeyPresses("dogs"),
      InAnyContext(WaitForWebUIInputValue("dogs")), WaitForOmniboxText(u"dogs"),
      CheckUserInputInProgress(true),
      WaitForVerbatimMatch(kPopupWebView, kDefaultMatchSuggestion, "dogs"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"),

      // 3. Click outside: dropdown closes, "dogs" draft stays with no focus
      // ring.
      ClickWebPageBody(kTab1),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      WaitForPopupShown(), CheckPopupState(OmniboxPopupState::kFull),
      WaitForVisibleOmniboxUnfocused(),
      InAnyContext(WaitForWebUIInputValue("dogs")), WaitForOmniboxText(u"dogs"),
      CheckUserInputInProgress(true),
      InAnyContext(CheckWebUIInputSelection(0, 0)), WaitForNoWebUIFocusRing(),
      CheckNoLocationBarFocusRing(),

      // 4. Click back in: full text "dogs" is selected and dropdown stays
      // closed.
      ClickUnfocusedWebUIInput(), WaitForOmniboxFocus(true),
      WaitForPopupActive(), InAnyContext(WaitForWebUIInputValue("dogs")),
      InAnyContext(CheckWebUIInputSelection(0, 4)),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      WaitForInputWrapperFocusRing(true),

      // 5. Click mid-word (offset 2): caret is placed there.
      ClickWebUIInputAtCharOffset(2), WaitForOmniboxFocus(true),
      InAnyContext(WaitForWebUIInputValue("dogs")),
      InAnyContext(CheckWebUIInputSelection(2, 2)),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),

      // 6. Type at the caret: text inserts in place and suggestions reopen.
      TypeWebUITextWithKeyPresses("x"),
      InAnyContext(WaitForWebUIInputValue("doxgs")),
      InAnyContext(CheckWebUIInputSelection(3, 3)),
      WaitForOmniboxText(u"doxgs"),
      WaitForVerbatimMatch(kPopupWebView, kDefaultMatchSuggestion, "doxgs"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"));
}

INSTANTIATE_TEST_SUITE_P(All,
                         FullWebUIOmniboxSrpDraftingInteractiveTest,
                         AllPopupHostTestParams(),
                         &FullWebUIOmniboxTestParamsName);

// Not on Mac, where the context menu is a native NSMenu that runs a nested run
// loop and only exposes its Copy, Paste and "Always show full URLs" items to
// tests (see `RightClickShowsContextMenu` for how Paste is selected there). The
// tests below need to inspect and click any item of the menu.
#if !BUILDFLAG(IS_MAC)
// Covers each item of the context menu that `OmniboxFullPopupWebUIContent`
// shows for a right-click in the full WebUI popup's input, with both toolbars,
// and with chrome://flags/#menu-simplification disabled and enabled. The menu
// is opened, and its items are clicked, with real mouse input.
//
// Not covered: Emoji, which shows an OS panel the test can't observe (and
// isn't offered on Linux), and Look Up, which is Mac-only.
class FullWebUIOmniboxContextMenuInteractiveTest
    : public FullWebUIOmniboxInteractiveTestBase,
      public testing::WithParamInterface<std::tuple<bool, bool>> {
 public:
  FullWebUIOmniboxContextMenuInteractiveTest() {
    std::vector<base::test::FeatureRef> enabled_features = {
        omnibox::internal::kWebUIOmniboxFullPopup};
    std::vector<base::test::FeatureRef> disabled_features = {
        omnibox::internal::kWebUIOmniboxPopup};
    if (IsWebUIToolbarEnabled()) {
      // `features::IsWebUIToolbarEnabled()` and
      // `features::IsWebUILocationBarEnabled()` are gated on `kInitialWebUI`,
      // which is disabled by default on ChromeOS.
      enabled_features.push_back(features::kInitialWebUI);
      enabled_features.push_back(features::kWebUIToolbar);
    } else {
      disabled_features.push_back(features::kWebUIToolbar);
    }
    if (IsMenuSimplificationEnabled()) {
      enabled_features.push_back(features::kMenuSimplification);
    } else {
      disabled_features.push_back(features::kMenuSimplification);
    }
    feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }
  ~FullWebUIOmniboxContextMenuInteractiveTest() override = default;

  void SetUpOnMainThread() override {
    FullWebUIOmniboxInteractiveTestBase::SetUpOnMainThread();
    // Mark the profile as AIM-eligible so the context menu includes "Always
    // Show AI Mode" (`IDC_SHOW_AI_MODE_OMNIBOX_BUTTON`).
    omnibox::AimEligibilityResponse response;
    response.set_is_eligible(true);
    AimEligibilityServiceFactory::GetForProfile(browser()->GetProfile())
        ->SetEligibilityResponseForDebugging(
            base::Base64Encode(response.SerializeAsString()));
  }

  bool IsWebUIToolbarEnabled() const { return std::get<0>(GetParam()); }
  bool IsMenuSimplificationEnabled() const { return std::get<1>(GetParam()); }

 protected:
  static constexpr std::string_view kPageUrl = "chrome://version/";
  // `kPageUrl` as shown in the WebUI input.
  static constexpr char kPageText[] = "chrome://version";
  static constexpr int kPageTextLength = sizeof(kPageText) - 1;
  static constexpr char16_t kClipboardSentinel[] = u"clipboard sentinel";

  static void WriteClipboardText(const std::u16string& text) {
    ui::ScopedClipboardWriter(ui::ClipboardBuffer::kCopyPaste).WriteText(text);
  }

  // Returns the copy-paste clipboard's sequence number, which changes whenever
  // the clipboard is written. Unlike reading the clipboard's contents, this
  // doesn't block on a worker thread on Windows.
  static ui::ClipboardSequenceNumberToken GetClipboardSequenceNumber() {
    return ui::Clipboard::GetForCurrentThread()->GetSequenceNumber(
        ui::ClipboardBuffer::kCopyPaste);
  }

  // Starts observing the clipboard's text as `kContextMenuClipboardText`, and
  // waits until `initial_text` has shown up on the clipboard.
  auto ObserveClipboardText(const std::u16string& initial_text) {
    return Steps(
        ObserveState(kContextMenuClipboardText,
                     []() { return ui::ClipboardMonitor::GetInstance(); }),
        WaitForState(kContextMenuClipboardText, initial_text));
  }

  // Opens the WebUI popup on `kPageUrl`, verifies `kPageText` is selected, and
  // waits until the popup no longer forwards mouse events over the location
  // bar, so mouse clicks in its input reach it.
  auto OpenPopupForContextMenu() {
    return Steps(OpenInitialTabAndFocusOmnibox(kTab1, GURL(kPageUrl)),
                 WaitForWebUIInputValue(kPageText),
                 InAnyContext(CheckWebUIInputSelection(0, kPageTextLength)),
                 WaitForPopupToStopForwardingMouseEvents());
  }

  // Checks whether the shown context menu has an item for `command_id`.
  auto CheckContextMenuHasItem(int command_id, bool expected) {
    return CheckResult(
        [command_id]() { return !!FindContextMenuItem(command_id); }, expected,
        base::StringPrintf("CheckContextMenuHasItem(%d)", command_id));
  }

  // Checks the label of the shown context menu's item for `command_id`, as
  // UTF-8.
  template <typename M>
  auto CheckContextMenuItemLabel(int command_id, M&& matcher) {
    return CheckResult(
        [command_id]() {
          views::MenuItemView* item = FindContextMenuItem(command_id);
          return item ? base::UTF16ToUTF8(item->title()) : std::string();
        },
        std::forward<M>(matcher),
        base::StringPrintf("CheckContextMenuItemLabel(%d)", command_id));
  }


 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verifies the context menu has the items of the Views omnibox's context menu,
// and that menu simplification drops Emoji (where it's offered at all) and
// separates "Always show full URLs" from "Manage search engines", as it does
// in the Views omnibox. Closing the menu with Escape leaves the WebUI input
// focused.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxContextMenuInteractiveTest,
                       ItemsMatchMenuSimplification) {
  RunTestSequence(
      OpenPopupForContextMenu(), RightClickWebUIInputAndWaitForContextMenu(),
      CheckContextMenuHasItem(views::Textfield::kUndo, true),
      CheckContextMenuHasItem(
          std::to_underlying(ui::TouchEditable::MenuCommands::kCut), true),
      CheckContextMenuHasItem(
          std::to_underlying(ui::TouchEditable::MenuCommands::kCopy), true),
      CheckContextMenuHasItem(IDC_PASTE_AND_GO, true),
      CheckContextMenuHasItem(views::Textfield::kDelete, true),
      CheckContextMenuHasItem(
          std::to_underlying(ui::TouchEditable::MenuCommands::kSelectAll),
          true),
      CheckContextMenuHasItem(IDC_EDIT_SEARCH_ENGINES, true),
      CheckContextMenuHasItem(IDC_SHOW_FULL_URLS, true),
      CheckContextMenuHasItem(IDC_SHOW_AI_MODE_OMNIBOX_BUTTON, true),
      CheckContextMenuHasItem(
          IDS_CONTENT_CONTEXT_EMOJI,
          !IsMenuSimplificationEnabled() && ui::IsEmojiPanelSupported()),
      // When menu simplification is enabled, a separator precedes "Always show
      // full URLs" (separating it from "Manage search engines" above it).
      InAnyContext(CheckView(
          OmniboxContextMenuMixinBase::kShowFullUrlsMenuItem,
          [](views::MenuItemView* item) {
            const std::optional<size_t> index =
                item->parent()->GetIndexOf(item);
            return index.value_or(0) > 0 &&
                   views::IsViewClass<views::MenuSeparator>(
                       item->parent()->children()[index.value() - 1]);
          },
          IsMenuSimplificationEnabled())),
#if BUILDFLAG(IS_WIN)
      // On Windows, key presses can only be sent to the foreground window,
      // which the menu's window never becomes. Press Escape in the browser
      // window instead; the menu intercepts key events while it's shown.
      InAnyContext(
          SendKeyPress(kBrowserViewElementId, ui::VKEY_ESCAPE, ui::EF_NONE)),
#else
      InAnyContext(SendKeyPress(OmniboxContextMenuMixinBase::kPasteMenuItem,
                                ui::VKEY_ESCAPE, ui::EF_NONE)),
#endif
      InAnyContext(WaitForHide(OmniboxContextMenuMixinBase::kPasteMenuItem)),
      CheckWebUIInputFocus(true), WaitForWebUIInputValue(kPageText));
}

// Verifies Undo reverts an edit made in the WebUI input.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxContextMenuInteractiveTest, Undo) {
  RunTestSequence(
      OpenPopupForContextMenu(), RightClickWebUIInputAndWaitForContextMenu(),
      WaitForWebUIInputValue(kPageText),
      ClickContextMenuItem(views::Textfield::kDelete),
      WaitForWebUIInputValue(""), RightClickWebUIInputAndWaitForContextMenu(),
      ClickContextMenuItem(views::Textfield::kUndo),
      WaitForWebUIInputValue(kPageText), CheckWebUIInputFocus(true));
}

// Verifies Cut puts the selected URL (`kPageUrl`, i.e. the full URL rather than
// the `kPageText` shown in the input) on the clipboard and removes it from the
// WebUI input.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxContextMenuInteractiveTest, Cut) {
  WriteClipboardText(kClipboardSentinel);
  RunTestSequence(
      ObserveClipboardText(kClipboardSentinel), OpenPopupForContextMenu(),
      RightClickWebUIInputAndWaitForContextMenu(),
      WaitForWebUIInputValue(kPageText),
      ClickContextMenuItem(
          std::to_underlying(ui::TouchEditable::MenuCommands::kCut)),
      WaitForWebUIInputValue(""),
      WaitForState(kContextMenuClipboardText, base::UTF8ToUTF16(kPageUrl)),
      CheckWebUIInputFocus(true));
}

// Verifies Copy puts the selected URL (`kPageUrl`, i.e. the full URL rather
// than the `kPageText` shown in the input) on the clipboard and leaves the
// WebUI input unchanged.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxContextMenuInteractiveTest, Copy) {
  WriteClipboardText(kClipboardSentinel);
  RunTestSequence(
      ObserveClipboardText(kClipboardSentinel), OpenPopupForContextMenu(),
      RightClickWebUIInputAndWaitForContextMenu(),
      WaitForWebUIInputValue(kPageText),
      ClickContextMenuItem(
          std::to_underlying(ui::TouchEditable::MenuCommands::kCopy)),
      WaitForState(kContextMenuClipboardText, base::UTF8ToUTF16(kPageUrl)),
      WaitForWebUIInputValue(kPageText), CheckWebUIInputFocus(true));
}

// Verifies Paste replaces the selection in the WebUI input with the clipboard
// text and updates autocomplete matches.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxContextMenuInteractiveTest, Paste) {
  WriteClipboardText(u"pasted text");
  RunTestSequence(
      OpenPopupForContextMenu(), RightClickWebUIInputAndWaitForContextMenu(),
      WaitForWebUIInputValue(kPageText),
      ClickContextMenuItem(
          std::to_underlying(ui::TouchEditable::MenuCommands::kPaste)),
      WaitForWebUIInputValue("pasted text"),
      WaitForVerbatimMatch(kPopupWebView, kDefaultMatchSuggestion,
                           "pasted text"),
      CheckWebUIInputFocus(true));
}

// Verifies that with a URL on the clipboard, the paste-and-go item offers to go
// to it, and navigates to it.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxContextMenuInteractiveTest, PasteAndGo) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url = embedded_test_server()->GetURL("/title2.html");
  WriteClipboardText(base::UTF8ToUTF16(url.spec()));
  RunTestSequence(
      OpenPopupForContextMenu(), RightClickWebUIInputAndWaitForContextMenu(),
      CheckContextMenuItemLabel(
          IDC_PASTE_AND_GO, testing::AllOf(testing::HasSubstr("title2.html"),
                                           testing::Ne(l10n_util::GetStringUTF8(
                                               IDS_PASTE_AND_GO_EMPTY)))),
      ClickContextMenuItem(IDC_PASTE_AND_GO),
      WaitForWebContentsNavigation(kTab1, url));
}

// Verifies that with search terms on the clipboard, the paste-and-go item
// offers to search for them, and searches for them with the default search
// engine.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxContextMenuInteractiveTest,
                       PasteAndSearch) {
  ASSERT_TRUE(embedded_test_server()->Start());
  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  search_test_utils::WaitForTemplateURLServiceToLoad(template_url_service);
  TemplateURLData data;
  data.SetShortName(u"test");
  data.SetKeyword(u"test");
  data.SetURL(
      embedded_test_server()->GetURL("/title2.html?q={searchTerms}").spec());
  TemplateURL* search_engine =
      template_url_service->Add(std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(search_engine);
  template_url_service->SetUserSelectedDefaultSearchProvider(search_engine);

  const std::u16string kSearchTerms = u"context menu search";
  const GURL search_url(search_engine->url_ref().ReplaceSearchTerms(
      TemplateURLRef::SearchTermsArgs(kSearchTerms),
      template_url_service->search_terms_data()));
  WriteClipboardText(kSearchTerms);
  RunTestSequence(
      OpenPopupForContextMenu(), RightClickWebUIInputAndWaitForContextMenu(),
      CheckContextMenuItemLabel(IDC_PASTE_AND_GO,
                                base::UTF16ToUTF8(l10n_util::GetStringFUTF16(
                                    IDS_PASTE_AND_SEARCH, kSearchTerms))),
      ClickContextMenuItem(IDC_PASTE_AND_GO),
      WaitForWebContentsNavigation(kTab1, search_url));
}

// Verifies Delete removes the selection from the WebUI input without touching
// the clipboard.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxContextMenuInteractiveTest, Delete) {
  WriteClipboardText(kClipboardSentinel);
  const ui::ClipboardSequenceNumberToken clipboard_sequence_number =
      GetClipboardSequenceNumber();
  RunTestSequence(
      OpenPopupForContextMenu(), RightClickWebUIInputAndWaitForContextMenu(),
      WaitForWebUIInputValue(kPageText),
      ClickContextMenuItem(views::Textfield::kDelete),
      WaitForWebUIInputValue(""), CheckWebUIInputFocus(true),
      CheckResult(
          [clipboard_sequence_number]() {
            return GetClipboardSequenceNumber() == clipboard_sequence_number;
          },
          true, "CheckClipboardUnchanged"));
}

// Verifies Select All selects all of the WebUI input's text.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxContextMenuInteractiveTest, SelectAll) {
  RunTestSequence(OpenPopupForContextMenu(), MoveMouseToWebUIInputTextMiddle(),
                  InSameContext(ClickMouse()),
                  WaitForJsConditionAt(
                      kPopupWebView, kWebUIInput,
                      "(el) => el && el.selectionStart === el.selectionEnd"),
                  RightClickWebUIInputAndWaitForContextMenu(),
                  WaitForWebUIInputValue(kPageText),
                  ClickContextMenuItem(std::to_underlying(
                      ui::TouchEditable::MenuCommands::kSelectAll)),
                  InAnyContext(CheckWebUIInputSelection(0, kPageTextLength)),
                  CheckWebUIInputFocus(true));
}

// Verifies "Always show full URLs" turns on showing full URLs.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxContextMenuInteractiveTest,
                       AlwaysShowFullUrls) {
  auto show_full_urls = [this]() {
    return browser()->GetProfile()->GetPrefs()->GetBoolean(
        omnibox::kPreventUrlElisionsInOmnibox);
  };
  RunTestSequence(CheckResult(show_full_urls, false, "CheckNotShowingFullUrls"),
                  OpenPopupForContextMenu(),
                  RightClickWebUIInputAndWaitForContextMenu(),
                  ClickContextMenuItem(IDC_SHOW_FULL_URLS),
                  PollUntil(show_full_urls, "WaitForShowingFullUrls"));
}

// Verifies "Always Show AI Mode" toggles showing the AI Mode button.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxContextMenuInteractiveTest,
                       AlwaysShowAiMode) {
  auto show_ai_mode = [this]() {
    return browser()->GetProfile()->GetPrefs()->GetBoolean(
        omnibox::kShowAiModeOmniboxButton);
  };
  RunTestSequence(CheckResult(show_ai_mode, true, "CheckShowingAiMode"),
                  OpenPopupForContextMenu(),
                  RightClickWebUIInputAndWaitForContextMenu(),
                  ClickContextMenuItem(IDC_SHOW_AI_MODE_OMNIBOX_BUTTON),
                  PollUntil([show_ai_mode]() { return !show_ai_mode(); },
                            "WaitForNotShowingAiMode"));
}

// Verifies "Manage search engines" opens the search engine settings in a new
// tab.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxContextMenuInteractiveTest,
                       ManageSearchEngines) {
  const GURL settings_url = chrome::GetSettingsUrl(
      base::FeatureList::IsEnabled(switches::kSearchSettingsUpdate)
          ? chrome::kSearchSubPage
          : chrome::kSearchEnginesSubPage);
  RunTestSequence(
      OpenPopupForContextMenu(), RightClickWebUIInputAndWaitForContextMenu(),
      InstrumentNextTab(kTab2), ClickContextMenuItem(IDC_EDIT_SEARCH_ENGINES),
      WaitForWebContentsReady(kTab2, settings_url));
}

#if BUILDFLAG(IS_CHROMEOS)
// Verifies that an emoji picked in the system emoji picker opened from the
// context menu's Emoji item is inserted into the WebUI input. The picker is
// a separate window that takes activation from the popup while it's open, and
// inserts the emoji into whichever text input is focused once it closes.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxContextMenuInteractiveTest,
                       EmojiPickerInsertsEmojiIntoWebUIInput) {
  if (IsMenuSimplificationEnabled()) {
    GTEST_SKIP() << "Menu simplification drops the Emoji item.";
  }
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kEmojiPickerWebView);
  // U+1F600 GRINNING FACE, as a JS string literal escape.
  static constexpr char kEmoji[] = "\\u{1F600}";
  RunTestSequence(
      OpenPopupForContextMenu(), RightClickWebUIInputAndWaitForContextMenu(),
      ClickContextMenuItem(IDS_CONTENT_CONTEXT_EMOJI),
      InAnyContext(WaitForShow(ash::kEmojiPickerElementId)),
      InAnyContext(InstrumentNonTabWebView(
          kEmojiPickerWebView, base::BindLambdaForTesting([]() -> views::View* {
            auto* const el =
                ui::ElementTracker::GetElementTracker()->GetElementInAnyContext(
                    ash::kEmojiPickerElementId);
            auto* const picker =
                el ? views::AsViewClass<WebUIBubbleDialogView>(
                         el->AsA<views::TrackedElementViews>()->view())
                   : nullptr;
            return picker ? picker->web_view() : nullptr;
          }))),
      // Pick the emoji the way clicking it in the picker does.
      InSameContext(ExecuteJs(
          kEmojiPickerWebView,
          base::StringPrintf(R"(() => document.querySelector('emoji-picker-app')
                                    .apiProxy.insertEmoji('%s', false, 0))",
                             kEmoji))),
      InAnyContext(WaitForHide(ash::kEmojiPickerElementId)),
      WaitForWebUIInputValue(kEmoji), CheckWebUIInputFocus(true),
      CheckPopupState(OmniboxPopupState::kFull));
}
#endif  // BUILDFLAG(IS_CHROMEOS)

INSTANTIATE_TEST_SUITE_P(
    All,
    FullWebUIOmniboxContextMenuInteractiveTest,
    testing::Combine(testing::Bool(), testing::Bool()),
    [](const testing::TestParamInfo<std::tuple<bool, bool>>& info) {
      return base::StrCat({std::get<0>(info.param) ? "WebUIToolbarEnabled"
                                                   : "WebUIToolbarDisabled",
                           "_",
                           std::get<1>(info.param)
                               ? "MenuSimplificationEnabled"
                               : "MenuSimplificationDisabled"});
    });
#endif  // !BUILDFLAG(IS_MAC)

class FullWebUIOmniboxShowFullUrlsInteractiveTest
    : public FullWebUIOmniboxInteractiveTestBase,
      public testing::WithParamInterface<std::tuple<bool, bool>> {
 public:
  FullWebUIOmniboxShowFullUrlsInteractiveTest() {
    std::vector<base::test::FeatureRef> enabled_features = {
        omnibox::internal::kWebUIOmniboxFullPopup};
    std::vector<base::test::FeatureRef> disabled_features = {
        omnibox::internal::kWebUIOmniboxPopup, omnibox::kOmniboxEverywhere};
    if (IsWebUIToolbarEnabled()) {
      enabled_features.push_back(features::kInitialWebUI);
      enabled_features.push_back(features::kWebUIToolbar);
    } else {
      disabled_features.push_back(features::kWebUIToolbar);
      disabled_features.push_back(features::kWebUILocationBar);
    }
    feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  void SetUpOnMainThread() override {
    // Serve `www.a.test` from the HTTPS test server. Add the rule first, since
    // the host resolver stops accepting rules once the initial tab navigates,
    // which can happen while the base class sets up.
    host_resolver()->AddRule("*", "127.0.0.1");
    FullWebUIOmniboxInteractiveTestBase::SetUpOnMainThread();
  }

  bool IsWebUIToolbarEnabled() const { return std::get<0>(GetParam()); }
  bool IsHttps() const { return std::get<1>(GetParam()); }

 protected:
  // A page, and how the omnibox shows its URL by default and with "Always show
  // full URLs".
  struct TestPage {
    GURL url;
    std::string elided_text;
    std::string full_text;
  };

  // Returns an HTTPS page on `www.a.test`, whose scheme and "www." the omnibox
  // elides by default, or an HTTP page, whose scheme it elides by default.
  TestPage GetTestPage() {
    if (IsHttps()) {
      embedded_https_test_server().SetSSLConfig(
          net::EmbeddedTestServer::CERT_TEST_NAMES);
      CHECK(embedded_https_test_server().Start());
      const GURL url =
          embedded_https_test_server().GetURL("www.a.test", "/title1.html");
      const std::string host_port_path =
          base::StrCat({"a.test:", base::NumberToString(url.EffectiveIntPort()),
                        url.path()});
      return {url, host_port_path,
              base::StrCat({"https://www.", host_port_path})};
    }
    CHECK(embedded_test_server()->Start());
    const GURL url = embedded_test_server()->GetURL("/title1.html");
    const std::string host_port_path = base::StrCat(
        {url.host(), ":", base::NumberToString(url.EffectiveIntPort()),
         url.path()});
    return {url, host_port_path, base::StrCat({"http://", host_port_path})};
  }

  bool IsShowingFullUrls() const {
    return browser()->GetProfile()->GetPrefs()->GetBoolean(
        omnibox::kPreventUrlElisionsInOmnibox);
  }

  auto WaitForShowingFullUrls(bool expected) {
    return PollUntil(
        [this, expected]() { return IsShowingFullUrls() == expected; },
        "WaitForShowingFullUrls");
  }

  // Opens `url` in a new tab, and waits for the unfocused omnibox to show
  // `expected_text`.
  auto OpenTabAndWaitForOmniboxText(ui::ElementIdentifier tab_id,
                                    const GURL& url,
                                    const std::string& expected_text) {
    return Steps(AddInstrumentedTab(tab_id, url),
                 WaitForWebContentsReady(tab_id),
                 WaitForOmniboxText(base::UTF8ToUTF16(expected_text)));
  }

  // Clicks the unfocused omnibox, and waits for the WebUI input to show
  // `expected_text`.
  auto ClickOmniboxAndWaitForWebUIInputValue(const std::string& expected_text) {
    return Steps(ClickUnfocusedOmnibox(), WaitForPopupReady(),
                 WaitForWebUIInputValue(expected_text));
  }

  // Unfocuses the omnibox by clicking the page in `tab_id`, and waits for the
  // popup to close and the omnibox to show `expected_text`.
  auto BlurOmniboxAndWaitForOmniboxText(ui::ElementIdentifier tab_id,
                                        const std::string& expected_text) {
    return Steps(ClickWebPageBody(tab_id), WaitForPopupHidden(),
                 UninstrumentWebContents(kPopupWebView),
                 WaitForPopupDismissed(),
                 WaitForOmniboxText(base::UTF8ToUTF16(expected_text)));
  }

  // Toggles "Always show full URLs" from the context menu of the focused WebUI
  // input with real mouse input, checking first that the item's check mark
  // shows `expected_enabled`. On Mac, where the context menu is a native NSMenu
  // that runs a nested run loop (see
  // `FullWebUIOmniboxContextMenuInteractiveTest`), this instead runs
  // `IDC_SHOW_FULL_URLS`, the command that the menu item (and the View menu's
  // "Always Show Full URLs" item) runs.
  auto ToggleShowFullUrls(bool expected_enabled) {
#if BUILDFLAG(IS_MAC)
    return Steps(
        CheckResult([this]() { return IsShowingFullUrls(); }, expected_enabled,
                    "CheckShowingFullUrls"),
        Do([this]() { chrome::ExecuteCommand(browser(), IDC_SHOW_FULL_URLS); }),
        WaitForShowingFullUrls(!expected_enabled));
#else
    return Steps(
        // Let a right-click over the location bar reach the WebUI input.
        WaitForPopupToStopForwardingMouseEvents(),
        RightClickWebUIInputAndWaitForContextMenu(),
        CheckResult(
            []() {
              views::MenuItemView* item =
                  FindContextMenuItem(IDC_SHOW_FULL_URLS);
              return item &&
                     item->GetDelegate()->IsItemChecked(IDC_SHOW_FULL_URLS);
            },
            expected_enabled, "CheckShowFullUrlsMenuItemChecked"),
        ClickContextMenuItem(IDC_SHOW_FULL_URLS),
        WaitForShowingFullUrls(!expected_enabled));
#endif
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    FullWebUIOmniboxShowFullUrlsInteractiveTest,
    testing::Combine(testing::Bool(), testing::Bool()),
    [](const testing::TestParamInfo<std::tuple<bool, bool>>& info) {
      return base::StrCat({std::get<0>(info.param) ? "WebUIToolbarEnabled"
                                                   : "WebUIToolbarDisabled",
                           "_", std::get<1>(info.param) ? "Https" : "Http"});
    });

// Verifies that turning "Always show full URLs" on from the WebUI input's
// context menu shows the full URL in the unfocused omnibox and the WebUI input.
// `OmniboxViewViewsTest.AlwaysShowFullURLsAppliesToProfile` covers other tabs
// and windows.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxShowFullUrlsInteractiveTest, TurnOn) {
  const TestPage page = GetTestPage();
  RunTestSequence(
      WaitForBrowserActive(),
      OpenTabAndWaitForOmniboxText(kTab1, page.url, page.elided_text),
      ClickOmniboxAndWaitForWebUIInputValue(page.elided_text),
      ToggleShowFullUrls(/*expected_enabled=*/false),
      // While the WebUI input shows suggestions, it keeps its text, like the
      // Views omnibox (see `OmniboxEditModel::ResetDisplayTexts()`), so check
      // it after blurring and refocusing the omnibox.
      BlurOmniboxAndWaitForOmniboxText(kTab1, page.full_text),
      ClickOmniboxAndWaitForWebUIInputValue(page.full_text));
}

// Verifies that turning "Always show full URLs" off from the WebUI input's
// context menu elides the URL again in the unfocused omnibox and the WebUI
// input.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxShowFullUrlsInteractiveTest, TurnOff) {
  const TestPage page = GetTestPage();
  // TODO(crbug.com/594432685): With the WebUI toolbar, clicking the omnibox can
  // hand the WebUI input a stale selection of the full URL, which it then
  // unelides to. Check the WebUI input on HTTPS pages there too once fixed.
  const bool check_refocused_webui_input =
      !(IsWebUIToolbarEnabled() && IsHttps());
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      omnibox::kPreventUrlElisionsInOmnibox, true);
  RunTestSequence(WaitForBrowserActive(),
                  OpenTabAndWaitForOmniboxText(kTab1, page.url, page.full_text),
                  ClickOmniboxAndWaitForWebUIInputValue(page.full_text),
                  ToggleShowFullUrls(/*expected_enabled=*/true),
                  BlurOmniboxAndWaitForOmniboxText(kTab1, page.elided_text),
                  check_refocused_webui_input
                      ? ClickOmniboxAndWaitForWebUIInputValue(page.elided_text)
                      : Steps());
}

class FullWebUIOmniboxAimInteractiveTestBase
    : public FullWebUIOmniboxInteractiveTestBase {
 public:
  FullWebUIOmniboxAimInteractiveTestBase() = default;
  ~FullWebUIOmniboxAimInteractiveTestBase() override = default;

 protected:
  // Checks the browser-side AIM button visibility, which is what drives the
  // `aimButtonVisible_` property of the Full WebUI popup.
  auto CheckShouldShowAimButton(bool expected) {
    return CheckResult(
        [this]() {
          LocationBar* location_bar =
              BrowserWindow::FromBrowser(browser())->GetLocationBar();
          return omnibox::AiModePageActionController::ShouldShowPageAction(
              browser()->GetProfile(), *location_bar);
        },
        expected, "CheckShouldShowAimButton");
  }

  static std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures(
      bool force_enable_aim) {
    std::vector<base::test::FeatureRefAndParams> features = {
        {omnibox::internal::kWebUIOmniboxFullPopup, {}},
        {omnibox::kOmniboxWebUIDeferShowUntilVisualStateReady, {}}};
    if (force_enable_aim) {
      features.emplace_back(omnibox::internal::kWebUIOmniboxAimPopup,
                            base::FieldTrialParams());
      features.emplace_back(omnibox::kAimEnabled, base::FieldTrialParams());
    }
    return features;
  }

  auto SetAimEligibleResponse() {
    return Do([this]() {
      auto* profile = browser()->GetProfile();
      auto* service = AimEligibilityServiceFactory::GetForProfile(profile);
      omnibox::AimEligibilityResponse response;
      response.set_is_eligible(true);
      response.set_is_fusebox_eligible(true);
      response.set_is_cobrowse_eligible(true);
      auto* config = response.mutable_searchbox_config();
      config->mutable_rule_set();
      auto* tool_config = config->add_tool_configs();
      tool_config->set_tool(omnibox::TOOL_MODE_DEEP_SEARCH);
      tool_config->mutable_rule()->set_allow_all_input_types(true);

      auto* input_config = config->add_input_type_configs();
      input_config->set_input_type(omnibox::INPUT_TYPE_LENS_IMAGE);

      auto* input_config2 = config->add_input_type_configs();
      input_config2->set_input_type(omnibox::INPUT_TYPE_LENS_FILE);

      auto* input_config3 = config->add_input_type_configs();
      input_config3->set_input_type(omnibox::INPUT_TYPE_BROWSER_TAB);

      std::string serialized;
      response.SerializeToString(&serialized);
      service->SetEligibilityResponseForDebugging(
          base::Base64Encode(serialized));
      ASSERT_TRUE(
          base::test::RunUntil([&]() { return service->IsAimEligible(); }));
    });
  }

  auto WaitForOmniboxAimStateReady(
      const ui::ElementIdentifier& omnibox_context_entrypoint_contents_id) {
    return SearchboxInteractiveTestMixin::WaitForOmniboxAimStateReady(
        omnibox_context_entrypoint_contents_id, kPopupSearchbox);
  }

  // Returns the active `LocationBar`. Works for both `LocationBarView` and
  // `WebUILocationBar` (when WebUIToolbar is enabled,
  // `BrowserView::GetLocationBarView()` returns null).
  LocationBar* GetActiveLocationBar() {
    auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
    return browser_view ? browser_view->GetLocationBar() : nullptr;
  }

  // Returns the `OmniboxController` owned by the active `LocationBar`, or null
  // if there is no active location bar.
  OmniboxController* GetActiveOmniboxController() {
    auto* location_bar = GetActiveLocationBar();
    return location_bar ? location_bar->GetOmniboxController() : nullptr;
  }

  // Returns the AIM popup presenter of the active `LocationBar`, obtained via
  // its `OmniboxPopupPresenterDelegate`, or null if unavailable.
  OmniboxPopupAimPresenter* GetActiveAimPresenter() {
    auto* location_bar = GetActiveLocationBar();
    auto* presenter_delegate =
        location_bar ? location_bar->GetPresenterDelegate() : nullptr;
    return presenter_delegate
               ? presenter_delegate->GetOmniboxPopupAimPresenter()
               : nullptr;
  }

  auto GetActiveAimPopupWebView() {
    return base::BindLambdaForTesting([this]() -> views::View* {
      auto* aim_presenter = GetActiveAimPresenter();
      if (!aim_presenter) {
        return nullptr;
      }
      return aim_presenter->GetWebUIContent();
    });
  }

  auto WaitForAimPopupReady() {
    return Steps(
        WaitForPopupState(OmniboxPopupState::kAim),
        WaitForPopupTransitionLockout(),
        PollUntil(
            [this]() -> bool {
              auto* location_bar = GetActiveLocationBar();
              auto* aim_presenter = GetActiveAimPresenter();
              auto* widget =
                  aim_presenter ? aim_presenter->GetWidget() : nullptr;
              auto* content =
                  aim_presenter ? aim_presenter->GetWebUIContent() : nullptr;
              return location_bar &&
                     !location_bar->in_popup_state_transition() &&
                     aim_presenter && aim_presenter->IsShown() && widget &&
                     widget->IsVisible() && widget->IsActive() && content &&
                     content->GetVisible() && content->IsDrawn();
            },
            "WaitForAimPopupViewDrawn"),
        InAnyContext(InstrumentNonTabWebView(kAimPopupWebView,
                                             GetActiveAimPopupWebView())),
        InSameContext(WaitForWebContentsReady(
            kAimPopupWebView, GURL(chrome::kChromeUIOmniboxPopupAimURL))));
  }

  auto WaitForAimPopupHidden() {
    return Steps(
        PollUntil(
            [this]() -> bool {
              auto* controller = GetActiveOmniboxController();
              if (!controller) {
                return false;
              }
              return controller->popup_state_manager()->popup_state() !=
                     OmniboxPopupState::kAim;
            },
            "WaitForAimPopupHidden"),
        UninstrumentWebContents(kAimPopupWebView));
  }

  auto WaitForAimInputValue(const ui::ElementIdentifier& contents_id,
                            const DeepQuery& element,
                            const std::string& expected_value) {
    DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kAimInputValueChanged);
    StateChange value_changed;
    value_changed.event = kAimInputValueChanged;
    value_changed.where = element;
    value_changed.test_function =
        base::StringPrintf("(el) => el.value === '%s'", expected_value.c_str());
    value_changed.continue_across_navigation = true;
    return WaitForStateChange(contents_id, value_changed);
  }

  // Waits until the AIM composebox accepts a submission, which is all that
  // pressing Enter in it requires (see `handleEnter_()` in
  // composebox_mixin.ts). This deliberately does not wait for the submit button
  // to render: the composebox only shows it in its tall layout, which depends
  // on the allowed inputs of its input state. Tests here submit with Enter and
  // never click the button.
  auto WaitForAimSubmitEnabled(const ui::ElementIdentifier& contents_id) {
    DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kAimSubmitEnabled);
    StateChange submit_enabled;
    submit_enabled.event = kAimSubmitEnabled;
    submit_enabled.where = DeepQuery{"omnibox-aim-app", "#composebox"};
    submit_enabled.test_function = "(el) => el && el.canSubmitFilesAndInput";
    submit_enabled.continue_across_navigation = true;
    return WaitForStateChange(contents_id, submit_enabled);
  }

  auto InputAimPopupText(const std::string& text) {
    return Steps(
        InSameContext(ExecuteJsAt(kAimPopupWebView, kAimInput,
                                  base::StringPrintf(R"(el => {
              const fullText = '%s';
              for (let i = 0; i < fullText.length; i++) {
                el.value = fullText.substring(0, i + 1);
                el.dispatchEvent(
                    new Event('input', {bubbles: true, composed: true}));
              }
            })",
                                                     text.c_str()))),
        InAnyContext(WaitForAimInputValue(kAimPopupWebView, kAimInput, text)),
        InAnyContext(WaitForAimSubmitEnabled(kAimPopupWebView)));
  }

  auto OpenAimPopup() {
    return Steps(
        SetAimEligibleResponse(),
        OpenInitialTabAndFocusOmnibox(kTab1, GetTestPageUrl()),
        InAnyContext(WaitForOmniboxAimStateReady(kPopupWebView)),
        InAnyContext(WaitForElementToRender(kPopupWebView, kComposeButton)),
        // Click the compose button with a DOM click rather than a real mouse
        // click. A real click first waits for the popup's first paint event,
        // which flakily never arrives (crbug.com/567193967). It can also be
        // swallowed: for 500 ms after it is shown, the popup forwards mouse
        // events over the location bar, where the compose button sits, to the
        // browser window beneath it (see `OmniboxPopupFullPresenter::Show()`).
        // `detail: 1` marks the click as a mouse click, as a real one would.
        // The click hides the popup, so don't wait for the script to finish.
        InSameContext(
            ExecuteJsAt(kPopupWebView, kComposeButton,
                        "el => el.dispatchEvent(new MouseEvent('click', "
                        "{bubbles: true, composed: true, detail: 1}))",
                        ExecuteJsMode::kFireAndForget)),
        WaitForAimPopupReady(),
        InAnyContext(WaitForElementToRender(kAimPopupWebView, kAimInput)));
  }

  // Submits the AIM popup's query by pressing Enter with `modifiers`, then
  // waits for `OmniboxAimPopupWebUIContent::OnClearCallback()`, which decides
  // whether to hand focus back to the omnibox once the popup is hidden.
  auto SubmitAimQueryAndWaitForPopupCleared(int modifiers) {
    return Steps(
        // `OnClearCallback()` detaches the popup's WebContents right before
        // making that decision. Observe the detach to know when it has run.
        Do([this]() {
          aim_popup_cleared_ = false;
          auto* aim_presenter = GetActiveAimPresenter();
          ASSERT_TRUE(aim_presenter);
          auto* content = aim_presenter->GetWebUIContent();
          ASSERT_TRUE(content);
          aim_popup_detached_subscription_ =
              content->AddWebContentsDetachedCallback(
                  base::BindLambdaForTesting(
                      [this](views::WebView*) { aim_popup_cleared_ = true; }));
        }),
        InAnyContext(
            SendKeyPress(kBrowserViewElementId, ui::VKEY_RETURN, modifiers)),
        WaitForAimPopupHidden(),
        PollUntil([this]() { return aim_popup_cleared_; },
                  "WaitForAimPopupCleared"));
  }

 private:
  bool aim_popup_cleared_ = false;
  base::CallbackListSubscription aim_popup_detached_subscription_;
};

class FullWebUIOmniboxAimInteractiveTest
    : public FullWebUIOmniboxAimInteractiveTestBase {
 public:
  FullWebUIOmniboxAimInteractiveTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        GetEnabledFeatures(/*force_enable_aim=*/true);
    feature_list_.InitWithFeaturesAndParameters(
        enabled_features, {omnibox::internal::kWebUIOmniboxPopup,
                           omnibox::kAimServerEligibilityEnabled,
                           omnibox::kAimFuseboxEligibilityCheckEnabled,
                           omnibox::kComposeboxPersistentAimButtonOmnibox,
                           omnibox::kComposeboxPersistentAimButtonWithX,
                           features::kWebUILocationBar});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verifies that with the dropdown collapsed, Tab to the AI mode button removes
// the popup's ring without the native ring showing around it
// (crbug.com/578919558).
IN_PROC_BROWSER_TEST_F(FullWebUIOmniboxAimInteractiveTest,
                       NoLocationBarFocusRingWithAimButtonFocused) {
  if (!BrowserView::GetBrowserViewForBrowser(browser())->GetLocationBarView()) {
    GTEST_SKIP() << "Not applicable: the WebUI toolbar has no LocationBarView.";
  }
  RunTestSequence(
      SetAimEligibleResponse(),
      OpenInitialTabAndFocusOmnibox(kTab1, GetTestPageUrl()),
      InAnyContext(WaitForOmniboxAimStateReady(kPopupWebView)),
      InAnyContext(WaitForElementToRender(kPopupWebView, kComposeButton)),
      // Type and press Escape to revert to the page URL with the dropdown
      // collapsed while keeping the omnibox focused.
      InputWebUIText("a"),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el.dropdownIsVisible === true"),
      WaitForPopupTransitionLockout(),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)),
      InAnyContext(
          WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                               "(el) => el.dropdownIsVisible === false")),
      WaitForLocationBarFocusRingHidden(),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_TAB, ui::EF_NONE)),
      InAnyContext(WaitForJsConditionAt(
          kPopupWebView, kPopupSearchbox,
          "(el) => el.shadowRoot.activeElement === el.$.composeButton")),
      WaitForInputWrapperFocusRing(false), CheckLocationBarFocusRing(false));
}

// Dismissing the AIM popup with Escape should hand the composebox draft back
// to the omnibox along with focus.
IN_PROC_BROWSER_TEST_F(FullWebUIOmniboxAimInteractiveTest,
                       ExitAimRestoresFocusAndInput_Escape) {
  const std::string kQuery = "my test query";
  RunTestSequence(OpenAimPopup(), InputAimPopupText(kQuery),
                  InAnyContext(SendKeyPress(kBrowserViewElementId,
                                            ui::VKEY_ESCAPE, ui::EF_NONE)),
                  WaitForAimPopupHidden(), WaitForWebUIInputValue(kQuery),
                  WaitForOmniboxFocus(true),
                  CheckWebUIInputSelection(kQuery.length(), kQuery.length()));
}

// Dismissing the AIM popup with the "X" button when there is no input in the
// composebox should return to the omnibox to its original state.
IN_PROC_BROWSER_TEST_F(FullWebUIOmniboxAimInteractiveTest,
                       ExitAimRestoresFocusAndInput_CancelIcon) {
  const std::string original_url =
      GetTestPageUrl().spec().substr(strlen("https://"));
  RunTestSequence(
      OpenAimPopup(),
      InAnyContext(WaitForElementToRender(kAimPopupWebView, kCancelIcon)),
      ClickPopupElement(kAimPopupWebView, kCancelIcon), WaitForAimPopupHidden(),
      WaitForWebUIInputValue(original_url), WaitForOmniboxFocus(true),
      // TODO(crbug.com/564894332): When a URL is restored to the Omnibox, the
      // cursor should be at the end of the text (kQuery.length(),
      // kQuery.length()), not the beginning.
      CheckWebUIInputSelection(0, original_url.length()));
}

// Dismissing the AIM popup by clicking outside should hand the composebox
// draft back to the omnibox along with focus.
IN_PROC_BROWSER_TEST_F(FullWebUIOmniboxAimInteractiveTest,
                       ExitAimRestoresFocusAndInput_ClickOutside) {
  const std::string kQuery = "my test query";
  RunTestSequence(
      OpenAimPopup(), InputAimPopupText(kQuery),
      // Dismiss the popup by clicking outside of it, on the webpage body.
      ClickWebPageBody(kTab1), WaitForAimPopupHidden(),
      // The draft must land in the omnibox rather than being dropped, and
      // focus must come back with it.
      WaitForOmniboxText(base::UTF8ToUTF16(kQuery)),
      WaitForPopupState(OmniboxPopupState::kFull),
      WaitForWebUIInputValue(kQuery), WaitForOmniboxFocus(true),
      CheckWebUIInputSelection(kQuery.length(), kQuery.length()));
}

// Submitting a query from the AIM popup should leave focus on the page that
// shows the results instead of handing it back to the omnibox.
IN_PROC_BROWSER_TEST_F(FullWebUIOmniboxAimInteractiveTest,
                       SubmitAimQueryDoesNotRestoreOmniboxFocus) {
  RunTestSequence(
      OpenAimPopup(), InputAimPopupText("my test query"),
      SubmitAimQueryAndWaitForPopupCleared(ui::EF_NONE),
      // The omnibox must not reclaim focus, and its popup must stay closed.
      CheckPopupState(OmniboxPopupState::kNone), CheckOmniboxFocus(false));
}

// Same as above, but with a modifier that opens the results in a background
// tab. The composebox also closes itself right after such a submit, and that
// close must not hand focus back to the omnibox either.
IN_PROC_BROWSER_TEST_F(FullWebUIOmniboxAimInteractiveTest,
                       ModifierSubmitAimQueryDoesNotRestoreOmniboxFocus) {
#if BUILDFLAG(IS_MAC)
  constexpr int kBackgroundTabModifier = ui::EF_COMMAND_DOWN;
#else
  constexpr int kBackgroundTabModifier = ui::EF_CONTROL_DOWN;
#endif
  int tab_count = 0;
  RunTestSequence(
      OpenAimPopup(), InputAimPopupText("my test query"),
      Do([&]() { tab_count = browser()->tab_strip_model()->count(); }),
      SubmitAimQueryAndWaitForPopupCleared(kBackgroundTabModifier),
      Check(
          [&]() {
            return browser()->tab_strip_model()->count() == tab_count + 1;
          },
          "CheckBackgroundTabOpened"),
      CheckPopupState(OmniboxPopupState::kNone), CheckOmniboxFocus(false));
}

// Opening multiple New Tab Pages rapidly while the Full WebUI omnibox popup is
// already open and focused should keep the AIM entrypoint button visible on
// every new tab (regression test for crbug.com/563421197).
IN_PROC_BROWSER_TEST_F(FullWebUIOmniboxAimInteractiveTest,
                       AimButtonRemainsVisibleAcrossRapidNewTabs) {
  RunTestSequence(
      SetAimEligibleResponse(), FocusOmniboxOnInitialNtp(kTab1),
      InAnyContext(WaitForOmniboxAimStateReady(kPopupWebView)),
      InAnyContext(WaitForElementToRender(kPopupWebView, kComposeButton)),
      Do([this]() {
        for (int i = 0; i < 5; ++i) {
          chrome::AddTabAt(browser(), GURL(chrome::kChromeUINewTabURL), -1,
                           true);
        }
      }),
      WaitForPopupTransitionLockout(),
      WaitForPopupState(OmniboxPopupState::kFull), WaitForOmniboxFocus(true),
      InAnyContext(WaitForElementToRender(kPopupWebView, kComposeButton)),
      InAnyContext(CheckJsResultAt(kPopupWebView, kPopupSearchbox,
                                   "el => el.aimButtonVisible_", true)));
}

// Switching back and forth between tabs where the omnibox is focused should
// keep the AIM entrypoint button visible in the Full WebUI popup (regression
// test for crbug.com/563421197 after keeping the popup on screen across tab
// switches).
IN_PROC_BROWSER_TEST_F(FullWebUIOmniboxAimInteractiveTest,
                       AimButtonRemainsVisibleAcrossTabSwitch) {
  RunTestSequence(
      SetAimEligibleResponse(), FocusOmniboxOnInitialNtp(kTab1),
      InAnyContext(WaitForOmniboxAimStateReady(kPopupWebView)),
      InAnyContext(WaitForElementToRender(kPopupWebView, kComposeButton)),
      AddInstrumentedTab(kTab2, GURL(chrome::kChromeUINewTabURL)),
      WaitForWebContentsReady(kTab2), WaitForPopupTransitionLockout(),
      WaitForPopupState(OmniboxPopupState::kFull),
      InAnyContext(WaitForElementToRender(kPopupWebView, kComposeButton)),
      InAnyContext(CheckJsResultAt(kPopupWebView, kPopupSearchbox,
                                   "el => el.aimButtonVisible_", true)),
      // Switch back to Tab 1 (the initial tab, at index 0).
      SwitchTab(kTabStripElementId, 0),
      CheckPopupState(OmniboxPopupState::kFull),
      InAnyContext(WaitForElementToRender(kPopupWebView, kComposeButton)),
      InAnyContext(CheckJsResultAt(kPopupWebView, kPopupSearchbox,
                                   "el => el.aimButtonVisible_", true)),
      // Switch forward to Tab 2 (index 1) and verify the AIM button remains
      // visible.
      SwitchTab(kTabStripElementId, 1),
      CheckPopupState(OmniboxPopupState::kFull),
      InAnyContext(WaitForElementToRender(kPopupWebView, kComposeButton)),
      InAnyContext(CheckJsResultAt(kPopupWebView, kPopupSearchbox,
                                   "el => el.aimButtonVisible_", true)));
}

// Opening a New Tab Page while the Full WebUI omnibox popup is open and
// focused with the AIM button showing must never tell the page to hide the AIM
// button, even transiently. A transient hide shows up as the button flickering
// on new tab creation (regression test for crbug.com/563370558).
IN_PROC_BROWSER_TEST_F(FullWebUIOmniboxAimInteractiveTest,
                       AimButtonNotHiddenTransientlyOnNewTab) {
  RunTestSequence(
      SetAimEligibleResponse(),
      OpenInitialTabAndFocusOmnibox(kTab1, GURL(chrome::kChromeUINewTabURL)),
      InAnyContext(WaitForOmniboxAimStateReady(kPopupWebView)),
      InAnyContext(WaitForElementToRender(kPopupWebView, kComposeButton)),
      InAnyContext(CheckJsResultAt(kPopupWebView, kPopupSearchbox,
                                   "el => el.aimButtonVisible_", true)),
      // Record every visibility value the browser sends from here on.
      InAnyContext(ExecuteJsAt(kPopupWebView, kPopupSearchbox, R"(el => {
        window.aimVisibilityHistory = [];
        el.searchboxCallbackRouter_.setAimButtonVisible.addListener(
            visible => window.aimVisibilityHistory.push(visible));
      })")),
      AddInstrumentedTab(kTab2, GURL(chrome::kChromeUINewTabURL)),
      WaitForWebContentsReady(kTab2), WaitForPopupTransitionLockout(),
      WaitForPopupState(OmniboxPopupState::kFull),
      InAnyContext(WaitForElementToRender(kPopupWebView, kComposeButton)),
      InAnyContext(CheckJsResultAt(kPopupWebView, kPopupSearchbox,
                                   "el => el.aimButtonVisible_", true)),
      InAnyContext(CheckJsResultAt(
          kPopupWebView, kPopupSearchbox,
          "() => window.aimVisibilityHistory.length > 0 && "
          "window.aimVisibilityHistory.every(visible => visible)",
          true)));
}

// Disabling "Show AI mode" preference should immediately hide the AIM
// entrypoint button in the Full WebUI omnibox popup without needing to
// defocus/refocus.
IN_PROC_BROWSER_TEST_F(FullWebUIOmniboxAimInteractiveTest,
                       AimButtonVisibilityUpdatesImmediatelyOnPrefChange) {
  RunTestSequence(
      SetAimEligibleResponse(), FocusOmniboxOnInitialNtp(kTab1),
      InAnyContext(WaitForOmniboxAimStateReady(kPopupWebView)),
      InAnyContext(WaitForElementToRender(kPopupWebView, kComposeButton)),
      InAnyContext(CheckJsResultAt(kPopupWebView, kPopupSearchbox,
                                   "el => el.aimButtonVisible_", true)),
      // Disable the preference (as happens when unchecking "Show AI mode" in
      // the omnibox context menu).
      Do([this]() {
        browser()->GetProfile()->GetPrefs()->SetBoolean(
            omnibox::kShowAiModeOmniboxButton, false);
      }),
      // Verify AIM button in WebUI popup is immediately hidden without
      // refocusing.
      InAnyContext(WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                                        "el => !el.aimButtonVisible_")),
      // Re-enable the preference.
      Do([this]() {
        browser()->GetProfile()->GetPrefs()->SetBoolean(
            omnibox::kShowAiModeOmniboxButton, true);
      }),
      // Verify AIM button is immediately shown again.
      InAnyContext(WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                                        "el => el.aimButtonVisible_")));
}

// Clicking where the AIM button sits while an unfocused draft hides it should
// focus the omnibox and select the draft rather than activating AI Mode or
// navigating away from the NTP.
IN_PROC_BROWSER_TEST_F(FullWebUIOmniboxAimInteractiveTest,
                       ClickHiddenAimButtonAreaInUnfocusedDraftFocusesOmnibox) {
  const std::string kDraft = "example text";
  gfx::Point compose_button_point;
  RunTestSequence(
      SetAimEligibleResponse(), FocusOmniboxOnInitialNtp(kTab1),
      InAnyContext(WaitForOmniboxAimStateReady(kPopupWebView)),
      InputWebUIText(kDraft),
      InAnyContext(WaitForElementToRender(kPopupWebView, kComposeButton)),
      WaitForPopupToStopForwardingMouseEvents(),
      InAnyContext(WithElement(kPopupWebView,
                               [&compose_button_point](ui::TrackedElement* el) {
                                 compose_button_point =
                                     el->AsA<TrackedElementWebContents>()
                                         ->owner()
                                         ->GetElementBoundsInScreen(
                                             kComposeButton)
                                         .CenterPoint();
                               })),
      ClickWebPageBody(kTab1), WaitForVisibleOmniboxUnfocused(),
      InAnyContext(WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                                        "el => !el.aimButtonVisible_")),
      InSameContextAs(
          kPopupWebView, MoveMouseTo(std::ref(compose_button_point)),
          ClickMouse(ui_controls::LEFT, /*release=*/false), ReleaseMouse()),
      WaitForOmniboxFocus(true),
      InAnyContext(CheckWebUIInputSelection(0, kDraft.length())),
      CheckPopupState(OmniboxPopupState::kFull),
      CheckResult(
          [this]() {
            auto* contents =
                browser()->tab_strip_model()->GetActiveWebContents();
            return contents->GetVisibleURL() ==
                       GURL(chrome::kChromeUINewTabURL) &&
                   !contents->GetController().GetPendingEntry();
          },
          true, "StaysOnNtp"));
}

// Starts on about:blank, so the omnibox is empty only once a test clears it.
class FullWebUIOmniboxAimHintInteractiveTest
    : public FullWebUIOmniboxAimInteractiveTest {
 public:
  FullWebUIOmniboxAimHintInteractiveTest() {
    set_open_about_blank_on_browser_launch(true);
  }

 protected:
  auto WaitForAimHint() {
    return InAnyContext(WaitForJsConditionAt(
        kPopupWebView, kWebUIInput,
        "(el) => el.matches(':placeholder-shown') && el.placeholder === "
        "'\\u21E5 Press tab then enter to ask AI Mode'"));
  }

  auto CheckAimHintImpressions(int expected_impressions) {
    return CheckResult(
        [this]() {
          return browser()->GetProfile()->GetPrefs()->GetInteger(
              omnibox::kAimHintTotalImpressions);
        },
        expected_impressions);
  }

  // Paints the Views omnibox that the popup covers, like a frame does.
  auto PaintViewsOmnibox() {
    return Do([this]() {
      gfx::Canvas canvas(gfx::Size(200, 200), 1.0f, true);
      BrowserView::GetBrowserViewForBrowser(browser())
          ->GetLocationBarView()
          ->omnibox_view()
          ->OnPaint(&canvas);
    });
  }

  // Blurs and refocuses the empty omnibox, which starts another focus session.
  auto RefocusEmptyOmnibox() {
    return Steps(ClickWebPageBody(kTab1), WaitForPopupHidden(),
                 UninstrumentWebContents(kPopupWebView),
                 FocusOmniboxAndWaitForPopupReady(),
                 WaitForWebUIInputValue(""));
  }
};

// The focused, empty input shows the AIM hint, counting one impression per
// focus session, until its impression limits are reached.
IN_PROC_BROWSER_TEST_F(FullWebUIOmniboxAimHintInteractiveTest,
                       ShowsHintOncePerFocusSessionWithinLimits) {
  RunTestSequence(
      SetAimEligibleResponse(),
      OpenInitialTabAndFocusOmnibox(kTab1, GetTestPageUrl()),
      CheckAimHintImpressions(0),
      // Clearing the input shows the hint. Only the popup counts the
      // impression, not the Views omnibox that it covers.
      ClearWebUIText(), WaitForAimHint(), PaintViewsOmnibox(),
      CheckAimHintImpressions(1),
      // Showing the hint again in the same focus session doesn't count.
      InputWebUIText("a"), ClearWebUIText(), WaitForAimHint(),
      CheckAimHintImpressions(1),
      // The next focus session counts another impression.
      RefocusEmptyOmnibox(), WaitForAimHint(), CheckAimHintImpressions(2),
      // At the total impression limit, the browser no longer returns the hint.
      Do([this]() {
        browser()->GetProfile()->GetPrefs()->SetInteger(
            omnibox::kAimHintTotalImpressions, 15);
      }),
      RefocusEmptyOmnibox(),
      InAnyContext(WaitForElementToRender(kPopupWebView, kComposeButton)),
      InAnyContext(CheckJsResultAt(
          kPopupWebView, kPopupSearchbox,
          "async (el) => {"
          "  const {hint} = await el.popupPageHandler_.requestAimHint();"
          "  return hint + el.$.input.inputElement.placeholder;"
          "}",
          "")),
      CheckAimHintImpressions(15));
}

class FullWebUIOmniboxAimPopupFlowsInteractiveTest
    : public FullWebUIOmniboxAimInteractiveTestBase,
      public testing::WithParamInterface<bool> {
 public:
  FullWebUIOmniboxAimPopupFlowsInteractiveTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        GetEnabledFeatures(/*force_enable_aim=*/true);
    std::vector<base::test::FeatureRef> disabled_features = {
        omnibox::internal::kWebUIOmniboxPopup,
        omnibox::kAimServerEligibilityEnabled,
        omnibox::kAimFuseboxEligibilityCheckEnabled,
        omnibox::kComposeboxPersistentAimButtonOmnibox,
        omnibox::kComposeboxPersistentAimButtonWithX,
        // Avoids macOS status bar item creation hangs during flakiness checks.
        omnibox::kOmniboxEverywhere};
    if (IsWebUIToolbarEnabled()) {
      enabled_features.emplace_back(features::kInitialWebUI,
                                    base::FieldTrialParams());
      enabled_features.emplace_back(features::kWebUIToolbar,
                                    base::FieldTrialParams());
    } else {
      disabled_features.push_back(features::kWebUIToolbar);
      disabled_features.push_back(features::kWebUILocationBar);
    }
    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
  }
  ~FullWebUIOmniboxAimPopupFlowsInteractiveTest() override = default;

  bool IsWebUIToolbarEnabled() const { return GetParam(); }

  void SetUpOnMainThread() override {
    FullWebUIOmniboxAimInteractiveTestBase::SetUpOnMainThread();
    // Replace `SearchboxInteractiveTestMixin`'s default suggest interceptor so
    // zero-prefix requests return `GROUP_MIA_RECOMMENDATIONS` (45000) matches
    // that `DesktopComposeboxZpsSection` retains for AI Mode ZPS, distinct from
    // typed query suggestions.
    TearDownUrlLoaderInterceptor();
    omnibox::GroupsInfo groups_info;
    (*groups_info.mutable_group_configs())[omnibox::GROUP_MIA_RECOMMENDATIONS];
    const std::string encoded_groups_info =
        base::Base64Encode(groups_info.SerializeAsString());
    aim_url_loader_interceptor_ =
        std::make_unique<content::URLLoaderInterceptor>(base::BindRepeating(
            [](const std::string& encoded_groups_info,
               content::URLLoaderInterceptor::RequestParams* params) {
              if (params->url_request.url.path() != "/complete/s" &&
                  params->url_request.url.path() != "/complete/search") {
                return false;
              }
              std::string query;
              std::string q_param;
              if (net::GetValueForKeyInQuery(params->url_request.url, "q",
                                             &q_param)) {
                query = base::UnescapeURLComponent(
                    q_param, base::UnescapeRule::REPLACE_PLUS_WITH_SPACE);
              }
              const std::string response_json =
                  query.empty()
                      ? base::StringPrintf(
                            R"()]}'
["", ["%s", "%s"], ["", ""], [], {
  "google:groupsinfo": "%s",
  "google:suggestdetail": [{"zl": %d}, {"zl": %d}],
  "google:suggestrelevance": [601, 600],
  "google:suggesttype": ["QUERY", "QUERY"]
}])",
                            kAimZps1, kAimZps2, encoded_groups_info.c_str(),
                            omnibox::GROUP_MIA_RECOMMENDATIONS,
                            omnibox::GROUP_MIA_RECOMMENDATIONS)
                      : base::StringPrintf(
                            R"()]}'\n["%s", ["suggestion-1", "suggestion-2"]])",
                            query.c_str());
              constexpr std::string_view kHeaders =
                  "HTTP/1.1 200 OK\nContent-Type: application/json\n\n";
              content::URLLoaderInterceptor::WriteResponse(
                  kHeaders, response_json, params->client.get());
              return true;
            },
            encoded_groups_info));
  }

  void TearDownOnMainThread() override {
    aim_url_loader_interceptor_.reset();
    FullWebUIOmniboxAimInteractiveTestBase::TearDownOnMainThread();
  }

 protected:
  static constexpr char kAimZps1[] = "aim-zps-1";
  static constexpr char kAimZps2[] = "aim-zps-2";

  const DeepQuery kAimComposebox = {"omnibox-aim-app", "#composebox"};
  const DeepQuery kAimFirstZpsMatchPrimaryText = {
      "omnibox-aim-app", "#composebox", "#matches", "#match0", "#primaryText"};
  const DeepQuery kAimSecondZpsMatchPrimaryText = {
      "omnibox-aim-app", "#composebox", "#matches", "#match1", "#primaryText"};

  auto WaitForAutocompleteDone() {
    return PollUntil(
        [this]() {
          auto* controller = GetOmniboxControllerForTest();
          return controller && controller->autocomplete_controller()->done();
        },
        "WaitForAutocompleteDone");
  }

  auto CheckAimInputFocus(bool expected_focus) {
    DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kAimInputFocusChanged);
    StateChange focus_changed;
    focus_changed.event = kAimInputFocusChanged;
    focus_changed.where = kAimInput;
    focus_changed.test_function = base::StringPrintf(
        R"((el) => {
              let is_focused = false;
              if (el && el.ownerDocument.hasFocus()) {
                let active = el.ownerDocument.activeElement;
                while (active?.shadowRoot?.activeElement) {
                  active = active.shadowRoot.activeElement;
                }
                is_focused = (active === el);
              }
              return is_focused === %s;
            })",
        expected_focus ? "true" : "false");
    focus_changed.continue_across_navigation = true;
    return InAnyContext(WaitForStateChange(kAimPopupWebView, focus_changed));
  }

  // Waits until the AI Mode composebox dropdown is visible and renders the AI
  // Mode zero-prefix suggestions (`GROUP_MIA_RECOMMENDATIONS`).
  auto WaitForAimZpsShown() {
    return Steps(
        WaitForMatch(kAimPopupWebView, kAimFirstZpsMatchPrimaryText, kAimZps1),
        WaitForMatch(kAimPopupWebView, kAimSecondZpsMatchPrimaryText, kAimZps2),
        WaitForJsConditionAt(
            kAimPopupWebView, kAimComposebox,
            "(el) => !!el && el.showDropdown && !el.shouldHideDropdown() && "
            "el.result?.matches?.length >= 2"));
  }

  // Opens the AI Mode popup from the focused Full WebUI popup by clicking
  // `#composeButton` with a real mouse click once the initial mouse-forwarding
  // window ends.
  auto ClickComposeButtonToOpenAimPopup() {
    return Steps(
        InAnyContext(WaitForOmniboxAimStateReady(kPopupWebView)),
        InAnyContext(WaitForElementToRender(kPopupWebView, kComposeButton)),
        WaitForPopupToStopForwardingMouseEvents(),
        ClickPopupElement(kPopupWebView, kComposeButton),
        UninstrumentWebContents(kPopupWebView), WaitForAimPopupReady(),
        InAnyContext(WaitForElementToRender(kAimPopupWebView, kAimInput)),
        CheckAimInputFocus(true));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<content::URLLoaderInterceptor> aim_url_loader_interceptor_;
};

// Clicking the AI Mode button with empty input opens the AI Mode popup with an
// empty focused composebox input and AI Mode zero-prefix suggestions.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxAimPopupFlowsInteractiveTest,
                       ClickAimButtonWithEmptyInputOpensAimPopupWithZps) {
  RunTestSequence(
      SetAimEligibleResponse(), FocusOmniboxOnInitialNtp(kTab1),
      ClickComposeButtonToOpenAimPopup(),
      InAnyContext(WaitForAimInputValue(kAimPopupWebView, kAimInput, "")),
      WaitForAimZpsShown());
}

// Focusing the AI Mode button with Tab and pressing Enter with empty input
// opens the AI Mode popup with AI Mode zero-prefix suggestions.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxAimPopupFlowsInteractiveTest,
                       TabEnterAimButtonWithEmptyInputOpensAimPopupWithZps) {
  RunTestSequence(
      SetAimEligibleResponse(), FocusOmniboxOnInitialNtp(kTab1),
      InAnyContext(WaitForOmniboxAimStateReady(kPopupWebView)),
      InAnyContext(WaitForElementToRender(kPopupWebView, kComposeButton)),
      WaitForAutocompleteDone(),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_TAB, ui::EF_NONE)),
      WaitForJsConditionAt(
          kPopupWebView, kPopupSearchbox,
          "(el) => !!el && (el.isAiModeVirtualFocused() || "
          "el.shadowRoot?.activeElement === el.$.composeButton)"),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_RETURN, ui::EF_NONE)
                       .SetMustRemainVisible(false)),
      UninstrumentWebContents(kPopupWebView), WaitForAimPopupReady(),
      InAnyContext(WaitForElementToRender(kAimPopupWebView, kAimInput)),
      CheckAimInputFocus(true),
      InAnyContext(WaitForAimInputValue(kAimPopupWebView, kAimInput, "")),
      WaitForAimZpsShown());
}

// Typing a query and clicking the AI Mode button with a real mouse click
// navigates directly to the AI Mode results page (`udm=50`).
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxAimPopupFlowsInteractiveTest,
                       ClickAimButtonWithInputNavigatesToAiMode) {
  static constexpr char kQuery[] = "aimquery";
  RunTestSequence(
      SetAimEligibleResponse(), FocusOmniboxOnInitialNtp(kTab1),
      InAnyContext(WaitForOmniboxAimStateReady(kPopupWebView)),
      TypeWebUITextWithKeyPresses(kQuery),
      InAnyContext(WaitForWebUIInputValue(kQuery)),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      InAnyContext(WaitForElementToRender(kPopupWebView, kComposeButton)),
      WaitForPopupToStopForwardingMouseEvents(),
      ClickPopupElement(kPopupWebView, kComposeButton),
      WaitForGoogleSearch(kTab1, {{"q", kQuery}, {"udm", "50"}}),
      WaitForPopupState(OmniboxPopupState::kNone));
}

// Typing a query, pressing Tab to focus the AI Mode button, and pressing Enter
// navigates directly to the AI Mode results page (`udm=50`) rather than opening
// the AI Mode popup or performing a standard web search.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxAimPopupFlowsInteractiveTest,
                       TabEnterAimButtonWithInputNavigatesToAiMode) {
  static constexpr char kQuery[] = "aimquery";
  RunTestSequence(
      SetAimEligibleResponse(), FocusOmniboxOnInitialNtp(kTab1),
      InAnyContext(WaitForOmniboxAimStateReady(kPopupWebView)),
      TypeWebUITextWithKeyPresses(kQuery),
      InAnyContext(WaitForWebUIInputValue(kQuery)),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      WaitForAutocompleteDone(),
      InAnyContext(WaitForElementToRender(kPopupWebView, kComposeButton)),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_TAB, ui::EF_NONE)),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => !!el && el.isAiModeVirtualFocused()"),
      InAnyContext(WaitForWebUIInputValue(kQuery)),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_RETURN, ui::EF_NONE)
                       .SetMustRemainVisible(false)),
      WaitForGoogleSearch(kTab1, {{"q", kQuery}, {"udm", "50"}}),
      WaitForPopupState(OmniboxPopupState::kNone));
}

// Pressing Escape repeatedly from the AI Mode popup with typed text on a web
// page unwinds step by step:
//   1. Closes the AI Mode popup and hands the draft back to the focused Full
//      WebUI omnibox input (dropdown collapsed).
//   2. Clears the draft and restores the page's permanent URL (selected) while
//      keeping the omnibox focused.
//   3. Closes the Full WebUI popup and blurs the omnibox back to steady state.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxAimPopupFlowsInteractiveTest,
                       EscapeFromAimPopupUnwindsInThreeStages) {
  const GURL page_url = GetTestPageUrl();
  const std::string display_url = page_url.spec().substr(strlen("https://"));
  static constexpr char kDraft[] = "aim draft";
  static constexpr int kDraftLength = std::char_traits<char>::length(kDraft);

  RunTestSequence(
      SetAimEligibleResponse(), OpenInitialTabAndFocusOmnibox(kTab1, page_url),
      ClickComposeButtonToOpenAimPopup(),
      TypeWebUITextWithKeyPresses(kDraft, kAimPopupWebView),
      InAnyContext(WaitForAimInputValue(kAimPopupWebView, kAimInput, kDraft)),
      InAnyContext(WaitForAimSubmitEnabled(kAimPopupWebView)),

      // Stage 1: Escape closes the AIM popup and transfers the draft to the
      // focused Full WebUI omnibox with the dropdown hidden.
      InAnyContext(SendKeyPress(kAimPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)
                       .SetMustRemainVisible(false)),
      WaitForAimPopupHidden(), WaitForPopupReady(),
      WaitForPopupState(OmniboxPopupState::kFull),
      WaitForWebUIInputValue(kDraft),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => !!el && !el.dropdownIsVisible"),
      WaitForOmniboxFocus(true),
      InAnyContext(CheckWebUIInputSelection(kDraftLength, kDraftLength)),
      CheckUserInputInProgress(true),

      // Stage 2: Escape clears the transferred draft and restores the permanent
      // page URL while keeping the omnibox focused.
      WaitForPopupTransitionLockout(),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)),
      WaitForWebUIInputValue(display_url),
      InAnyContext(CheckWebUIInputSelection(0, display_url.length())),
      WaitForOmniboxFocus(true), CheckUserInputInProgress(false),

      // Stage 3: Escape blurs the omnibox and closes the Full WebUI popup back
      // to steady state.
      WaitForPopupTransitionLockout(),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)
                       .SetMustRemainVisible(false)),
      WaitForPopupHidden(),
      WaitForOmniboxReverted(base::UTF8ToUTF16(display_url)),
      WaitForOmniboxFocus(false));
}

// Clicking the classic `#cancelIcon` ("X") in the AI Mode popup with text
// clears the text and shows AI Mode ZPS while keeping the AI Mode popup open
// and focused; clicking "X" again with empty input closes the AI Mode popup and
// returns focus to the cleared Full WebUI omnibox input row.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxAimPopupFlowsInteractiveTest,
                       CancelIconClearsTextToAimZpsThenClosesToOmnibox) {
  static constexpr char kDraft[] = "aim draft";

  RunTestSequence(
      SetAimEligibleResponse(), FocusOmniboxOnInitialNtp(kTab1),
      ClickComposeButtonToOpenAimPopup(), WaitForAimZpsShown(),
      TypeWebUITextWithKeyPresses(kDraft, kAimPopupWebView),
      InAnyContext(WaitForAimInputValue(kAimPopupWebView, kAimInput, kDraft)),
      InAnyContext(WaitForAimSubmitEnabled(kAimPopupWebView)),
      InAnyContext(WaitForElementToRender(kAimPopupWebView, kCancelIcon)),

      // First "X" click (with text): clears the composebox text, keeps the AIM
      // popup open and focused, and displays AI Mode ZPS.
      ClickPopupElement(kAimPopupWebView, kCancelIcon),
      CheckPopupState(OmniboxPopupState::kAim),
      InAnyContext(WaitForAimInputValue(kAimPopupWebView, kAimInput, "")),
      CheckAimInputFocus(true), WaitForAimZpsShown(),

      // Second "X" click (empty input): closes the AIM popup and returns to the
      // focused, cleared Full WebUI omnibox input row.
      InAnyContext(WaitForElementToRender(kAimPopupWebView, kCancelIcon)),
      ClickPopupElement(kAimPopupWebView, kCancelIcon), WaitForAimPopupHidden(),
      WaitForPopupReady(), WaitForPopupState(OmniboxPopupState::kFull),
      WaitForWebUIInputValue(""),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => !!el && !el.dropdownIsVisible"),
      WaitForOmniboxFocus(true), InAnyContext(CheckWebUIInputSelection(0, 0)),
      CheckUserInputInProgress(false));
}

INSTANTIATE_TEST_SUITE_P(All,
                         FullWebUIOmniboxAimPopupFlowsInteractiveTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "WebUIToolbarEnabled"
                                             : "WebUIToolbarDisabled";
                         });

// Focusing the omnibox on a web page shows zero-prefix suggestions, so the AIM
// entrypoint button should be visible in the Full WebUI popup, like it is in
// the Views omnibox.
IN_PROC_BROWSER_TEST_F(FullWebUIOmniboxAimInteractiveTest,
                       AimButtonVisibleOnWebPages) {
  RunTestSequence(
      SetAimEligibleResponse(),
      OpenInitialTabAndFocusOmnibox(kTab1, GetTestPageUrl()),
      WaitForPopupTransitionLockout(),
      WaitForPopupState(OmniboxPopupState::kFull),
      InAnyContext(WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                                        "el => el.aimButtonVisible_")),
      CheckShouldShowAimButton(true));
}

// Focusing the omnibox on an internal chrome:// page shows no zero-prefix
// suggestions. The Full WebUI popup stays open to host the input row, but like
// the Views omnibox (whose popup stays closed), the AIM entrypoint button
// should be hidden.
IN_PROC_BROWSER_TEST_F(FullWebUIOmniboxAimInteractiveTest,
                       AimButtonHiddenOnInternalChromePages) {
  RunTestSequence(
      SetAimEligibleResponse(),
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      WaitForPopupTransitionLockout(),
      WaitForPopupState(OmniboxPopupState::kFull), WaitForOmniboxFocus(true),
      InAnyContext(WaitForElementToRender(kPopupWebView, kPopupSearchbox)),
      CheckShouldShowAimButton(false),
      InAnyContext(CheckJsResultAt(kPopupWebView, kPopupSearchbox,
                                   "el => el.aimButtonVisible_", false)));
}

// Same as above, but for a view-source: page, which no zero-prefix provider
// supports either. Checking for visible suggestions rather than for specific
// schemes covers this case too.
IN_PROC_BROWSER_TEST_F(FullWebUIOmniboxAimInteractiveTest,
                       AimButtonHiddenOnViewSourcePages) {
  const GURL view_source_url("view-source:" + GetTestPageUrl().spec());
  RunTestSequence(
      SetAimEligibleResponse(),
      OpenInitialTabAndFocusOmnibox(kTab1, view_source_url),
      WaitForPopupTransitionLockout(),
      WaitForPopupState(OmniboxPopupState::kFull), WaitForOmniboxFocus(true),
      InAnyContext(WaitForElementToRender(kPopupWebView, kPopupSearchbox)),
      // Let any zero-prefix query finish, so the check below isn't racing it.
      PollUntil(
          [this]() {
            return GetActiveOmniboxController()
                ->autocomplete_controller()
                ->done();
          },
          "WaitForAutocompleteDone"),
      CheckShouldShowAimButton(false),
      InAnyContext(CheckJsResultAt(kPopupWebView, kPopupSearchbox,
                                   "el => el.aimButtonVisible_", false)));
}

// Focusing the omnibox on a web page shows zero-prefix suggestions and the AIM
// button. Clearing the input keeps the button visible while user input is in
// progress, and so does the first Escape, which only closes the dropdown. The
// second Escape restores the selected page URL and ends user input without
// changing the (already empty) autocomplete result. With no user input and no
// suggestions, the AIM button should then be hidden.
IN_PROC_BROWSER_TEST_F(FullWebUIOmniboxAimInteractiveTest,
                       AimButtonHiddenAfterClearingAndReverting) {
  const std::string display_url =
      GetTestPageUrl().spec().substr(strlen("https://"));
  RunTestSequence(
      SetAimEligibleResponse(),
      OpenInitialTabAndFocusOmnibox(kTab1, GetTestPageUrl()),
      WaitForPopupTransitionLockout(),
      WaitForPopupState(OmniboxPopupState::kFull),
      // Zero-prefix suggestions are shown, so the AIM button is visible.
      InAnyContext(WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                                        "el => el.dropdownIsVisible")),
      InAnyContext(WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                                        "el => el.aimButtonVisible_")),
      // Backspace deletes the selected URL. User input is now in progress, so
      // the AIM button stays visible.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_BACK, ui::EF_NONE)),
      InAnyContext(WaitForWebUIInputValue("")), CheckUserInputInProgress(true),
      InAnyContext(WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                                        "el => el.aimButtonVisible_")),
      // The first Escape closes the dropdown but keeps the (empty) user input,
      // so the AIM button stays visible.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)),
      InAnyContext(WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                                        "el => !el.dropdownIsVisible")),
      CheckUserInputInProgress(true),
      InAnyContext(CheckJsResultAt(kPopupWebView, kPopupSearchbox,
                                   "el => el.aimButtonVisible_", true)),
      // The second Escape restores the page URL and ends user input. With no
      // user input and no suggestions, the AIM button should be hidden.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)),
      InAnyContext(WaitForWebUIInputValue(display_url)),
      CheckUserInputInProgress(false),
      InAnyContext(WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                                        "el => !el.aimButtonVisible_")),
      CheckShouldShowAimButton(false));
}

// Deleting a typed URL shows the AIM button again. The dropdown is closed
// first, so that only clearing the text itself can update the button.
IN_PROC_BROWSER_TEST_F(FullWebUIOmniboxAimInteractiveTest,
                       AimButtonShownAfterClosingDropdownAndClearingTypedUrl) {
  RunTestSequence(
      SetAimEligibleResponse(),
      OpenInitialTabAndFocusOmnibox(kTab1, GetTestPageUrl()),
      WaitForPopupTransitionLockout(),
      WaitForPopupState(OmniboxPopupState::kFull),
      InputWebUIText("example.com"),
      InAnyContext(WaitForJsConditionAt(
          kPopupWebView, kPopupSearchbox,
          "(el) => el && el.result?.input === 'example.com' && "
          "!el.aimButtonVisible_")),
      // Close the dropdown. The URL stays, so the button stays hidden.
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)),
      InAnyContext(WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                                        "el => !el.dropdownIsVisible")),
      WaitForAutocompleteResultEmpty(), CheckUserInputInProgress(true),
      CheckShouldShowAimButton(false),
      InAnyContext(CheckJsResultAt(kPopupWebView, kPopupSearchbox,
                                   "el => el.aimButtonVisible_", false)),
      // Delete all of the text. The button should show again.
      SelectAllWebUIInput(),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_BACK, ui::EF_NONE)),
      InAnyContext(WaitForWebUIInputValue("")), CheckUserInputInProgress(true),
      InAnyContext(WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                                        "el => el.aimButtonVisible_")),
      CheckShouldShowAimButton(true));
}

IN_PROC_BROWSER_TEST_F(FullWebUIOmniboxAimInteractiveTest,
                       ContextButtonHasBackgroundApplied) {
  const DeepQuery kContextButton = {
      "omnibox-full-app",
      "omnibox-popup-searchbox",
      "omnibox-popup-contextual-entrypoint",
      "#context",
      "cr-composebox-contextual-entrypoint-button",
      "#entrypoint"};
  RunTestSequence(
      SetAimEligibleResponse(),
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InAnyContext(WaitForOmniboxAimStateReady(kPopupWebView)),
      InputWebUIText("a"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"),
      InAnyContext(WaitForElementToRender(kPopupWebView, kContextButton)),
      InSameContext(CheckJsResultAt(
          kPopupWebView, kContextButton,
          "el => window.getComputedStyle(el).backgroundColor !== 'transparent'",
          true)));
}

IN_PROC_BROWSER_TEST_F(FullWebUIOmniboxAimInteractiveTest,
                       ContextButtonOblongShapeApplied) {
  const DeepQuery kContextButton = {
      "omnibox-full-app",
      "omnibox-popup-searchbox",
      "omnibox-popup-contextual-entrypoint",
      "#context",
      "cr-composebox-contextual-entrypoint-button",
      "#entrypoint"};
  DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kOblongStyleApplied);
  StateChange style_applied;
  style_applied.event = kOblongStyleApplied;
  style_applied.where = kContextButton;
  style_applied.test_function =
      "(el) => el && window.getComputedStyle(el).borderRadius === \"100px\"";
  RunTestSequence(
      SetAimEligibleResponse(),
      OpenInitialTabAndFocusOmnibox(kTab1, GURL("chrome://version/")),
      InAnyContext(WaitForOmniboxAimStateReady(kPopupWebView)),
      InputWebUIText("a"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"),
      InAnyContext(WaitForElementToRender(kPopupWebView, kContextButton)),
      InAnyContext(WaitForStateChange(kPopupWebView, style_applied)));
}

class FullWebUIOmniboxOrganizerTrayInteractiveTest
    : public FullWebUIOmniboxInteractiveTestBase,
      public testing::WithParamInterface<bool> {
 public:
  FullWebUIOmniboxOrganizerTrayInteractiveTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{organizer_panel::kOrganizerPanel,
                              omnibox::internal::kWebUIOmniboxPopup,
                              omnibox::internal::kWebUIOmniboxFullPopup},
        /*disabled_features=*/{});
  }
  ~FullWebUIOmniboxOrganizerTrayInteractiveTest() override = default;

  bool IsRtl() const { return GetParam(); }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    FullWebUIOmniboxInteractiveTestBase::SetUpCommandLine(command_line);
    if (IsRtl()) {
      command_line->AppendSwitchASCII(switches::kForceUIDirection,
                                      switches::kForceDirectionRTL);
    }
  }

  void SetUpOnMainThread() override {
    FullWebUIOmniboxInteractiveTestBase::SetUpOnMainThread();
    tabs::VerticalTabStripStateController::From(browser())
        ->SetVerticalTabsEnabled(false);
    browser()->GetWindow()->SetBounds(gfx::Rect(0, 0, 1200, 800));
  }

 protected:
  views::View* GetOrganizerTrayView() {
    return BrowserElementsViews::From(browser())->GetView(
        OrganizerTrayView::kTrayElementId);
  }

  // Returns the part of the popup widget that `OrganizerTrayView` covers.
  gfx::Rect GetTrayPopupOverlapInScreen() {
    views::Widget* popup_widget = GetPopupWidget(browser());
    views::View* tray = GetOrganizerTrayView();
    CHECK(popup_widget);
    CHECK(tray);
    return gfx::IntersectRects(tray->GetBoundsInScreen(),
                               popup_widget->GetWindowBoundsInScreen());
  }

  bool IsOrganizerTrayOpen() {
    views::View* tray = GetOrganizerTrayView();
    return OrganizerPanelController::From(browser())
               ->IsOrganizerPanelVisible() &&
           tray && tray->GetVisible();
  }

  // Opens the Organizer Tray and waits for its WebUI to load.
  auto OpenOrganizerTray(ui::ElementIdentifier organizer_web_view) {
    return Steps(
        Do([this]() { chrome::ShowTabSearch(browser()); }),
        WaitForShow(OrganizerTrayView::kTrayElementId),
        WaitForShow(OrganizerPanelView::kWebViewElementId),
        InstrumentNonTabWebView(organizer_web_view,
                                OrganizerPanelView::kWebViewElementId),
        WaitForWebContentsReady(organizer_web_view,
                                GURL(chrome::kChromeUIOrganizerPanelURL)));
  }

  // Waits until the tray has finished animating open over the collapsed popup
  // and the popup widget has a clip.
  auto WaitForCollapsedPopupClippedByTray() {
    return PollUntil(
        [this]() {
          auto* popup_widget = GetPopupWidget(browser());
          auto* tray = GetOrganizerTrayView();
          if (!popup_widget || !popup_widget->GetLayer() || !tray ||
              !IsOrganizerTrayOpen() ||
              BrowserAnimationController::From(browser())->IsAnimating(
                  OrganizerPanelAnimations::kOrganizerPanel)) {
            return false;
          }
          return !GetTrayPopupOverlapInScreen().IsEmpty() &&
                 !popup_widget->GetLayer()->clip_rect().IsEmpty();
        },
        "WaitForCollapsedPopupClippedByTray");
  }

  // Checks that the popup clip keeps only the part the tray does not cover,
  // on the trailing side.
  auto CheckPopupClipExcludesTray() {
    return CheckResult(
        [this]() {
          views::Widget* popup_widget = GetPopupWidget(browser());
          const gfx::Rect popup_bounds =
              popup_widget->GetWindowBoundsInScreen();
          const int covered_width = GetTrayPopupOverlapInScreen().width();
          const int visible_width = popup_bounds.width() - covered_width;
          const gfx::Rect expected_clip(IsRtl() ? 0 : covered_width, 0,
                                        visible_width, popup_bounds.height());
          return popup_widget->GetLayer()->clip_rect() == expected_clip;
        },
        true, "CheckPopupClipExcludesTray");
  }

  // Counts `mousedown` events that reach `organizer_web_view`.
  auto StartCountingMousedowns(ui::ElementIdentifier organizer_web_view) {
    return ExecuteJsAt(organizer_web_view, {"body"}, R"((el) => {
      window.__mousedownCount = 0;
      window.addEventListener('mousedown', () => {
        window.__mousedownCount++;
      }, true);
    })");
  }

  auto WaitForMousedownCount(ui::ElementIdentifier organizer_web_view,
                             int count) {
    return WaitForJsConditionAt(
        organizer_web_view, {"body"},
        base::StringPrintf("(el) => window.__mousedownCount === %d", count));
  }

  // Clicks the center of the region where the tray overlaps the popup widget.
  auto ClickTrayOverPopup() {
    return Steps(
        MoveMouseTo(OrganizerTrayView::kTrayElementId,
                    base::BindLambdaForTesting([this](ui::TrackedElement*) {
                      const gfx::Rect overlap = GetTrayPopupOverlapInScreen();
                      CHECK(!overlap.IsEmpty());
                      return overlap.CenterPoint();
                    })),
        ClickMouse());
  }

  // Clicks the tray body 40 DIPs below `top_container`.
  auto ClickTrayBelowTopContainer() {
    return Steps(
        MoveMouseTo(OrganizerTrayView::kTrayElementId,
                    base::BindLambdaForTesting([this](ui::TrackedElement* el) {
                      const gfx::Rect tray_bounds = el->GetScreenBounds();
                      const int top_container_bottom =
                          BrowserView::GetBrowserViewForBrowser(browser())
                              ->top_container()
                              ->GetBoundsInScreen()
                              .bottom();
                      const gfx::Point point(tray_bounds.CenterPoint().x(),
                                             top_container_bottom + 40);
                      CHECK(tray_bounds.Contains(point));
                      return point;
                    })),
        ClickMouse());
  }

  // Checks that a click left the tray open and the omnibox unfocused, with the
  // popup still collapsed rather than closed.
  auto CheckTrayOpenAndOmniboxUnfocused() {
    return Steps(CheckResult([this]() { return IsOrganizerTrayOpen(); }, true,
                             "CheckTrayOpen"),
                 CheckPopupState(OmniboxPopupState::kFull),
                 CheckVisibleOmniboxUnfocused());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verifies that when an uncommitted draft keeps the collapsed Full WebUI
// omnibox popup open and `OrganizerTrayView` opens over the leading side of
// `top_container`, the popup widget clips out the region covered by
// `OrganizerTrayView` and clicks in both the overlapping top region and the
// tray body below `top_container` reach `OrganizerTrayView` without closing it.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxOrganizerTrayInteractiveTest,
                       OrganizerTrayClipsCollapsedDraftPopupAndReceivesClicks) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOrganizerWebView);

  RunTestSequence(
      // Leave an uncommitted draft in the omnibox with the dropdown open.
      FocusOmniboxOnInitialNtp(kTab1), InputWebUIText("draft query"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      CheckResult(
          [this]() {
            return GetOmniboxControllerForTest()->edit_model()->HasDraft();
          },
          true, "CheckHasDraft"),

      // Opening the tray blurs the omnibox and collapses the popup to one row.
      OpenOrganizerTray(kOrganizerWebView), WaitForVisibleOmniboxUnfocused(),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      WaitForCollapsedPopupClippedByTray(),
      CheckPopupState(OmniboxPopupState::kFull), CheckPopupClipExcludesTray(),

      // Clicks over the clipped popup and below `top_container` both reach the
      // tray without closing it.
      StartCountingMousedowns(kOrganizerWebView), ClickTrayOverPopup(),
      WaitForMousedownCount(kOrganizerWebView, 1),
      CheckTrayOpenAndOmniboxUnfocused(), ClickTrayBelowTopContainer(),
      WaitForMousedownCount(kOrganizerWebView, 2),
      CheckTrayOpenAndOmniboxUnfocused());
}

IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxOrganizerTrayInteractiveTest,
                       ClickingCollapsedPopupClosesOrganizerTray) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOrganizerWebView);
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kOrganizerTrayClosedState);

  RunTestSequence(
      // Leave an uncommitted draft in the omnibox with the dropdown open.
      FocusOmniboxOnInitialNtp(kTab1), InputWebUIText("draft query"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      CheckResult(
          [this]() {
            return GetOmniboxControllerForTest()->edit_model()->HasDraft();
          },
          true, "CheckHasDraft"),

      // Opening the tray blurs the omnibox and collapses the popup to one row.
      OpenOrganizerTray(kOrganizerWebView), WaitForVisibleOmniboxUnfocused(),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      WaitForCollapsedPopupClippedByTray(),

      // Refocus the omnibox by clicking the visible part of the collapsed
      // popup.
      InAnyContext(MoveMouseTo(
          kPopupWebView,
          base::BindLambdaForTesting([this](ui::TrackedElement*) {
            views::Widget* popup_widget = GetPopupWidget(browser());
            const gfx::Rect popup_bounds =
                popup_widget->GetWindowBoundsInScreen();
            const gfx::Rect overlap = GetTrayPopupOverlapInScreen();
            CHECK(!overlap.IsEmpty());
            if (overlap.x() == popup_bounds.x()) {
              int click_x = overlap.right() +
                            (popup_bounds.right() - overlap.right()) / 2;
              return gfx::Point(click_x, popup_bounds.CenterPoint().y());
            } else {
              int click_x =
                  popup_bounds.x() + (overlap.x() - popup_bounds.x()) / 2;
              return gfx::Point(click_x, popup_bounds.CenterPoint().y());
            }
          }))),
      InAnyContext(ClickMouse()), WaitForOmniboxFocus(true),
      PollState(kOrganizerTrayClosedState,
                [this]() { return !IsOrganizerTrayOpen(); }),
      WaitForState(kOrganizerTrayClosedState, true));
}

IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxOrganizerTrayInteractiveTest,
                       FocusLocationAcceleratorClosesOrganizerTray) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOrganizerWebView);
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kOrganizerTrayClosedState);

  RunTestSequence(
      // Leave an uncommitted draft in the omnibox with the dropdown open.
      FocusOmniboxOnInitialNtp(kTab1), InputWebUIText("draft query"),
      WaitForMatch(kPopupWebView, kFirstSuggestionMatchPrimaryText,
                   "suggestion-1"),
      CheckResult(
          [this]() {
            return GetOmniboxControllerForTest()->edit_model()->HasDraft();
          },
          true, "CheckHasDraft"),

      // Opening the tray blurs the omnibox and collapses the popup to one row.
      OpenOrganizerTray(kOrganizerWebView), WaitForVisibleOmniboxUnfocused(),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible"),
      WaitForCollapsedPopupClippedByTray(),

      // Refocus the omnibox using the focus-location accelerator.
      Do([this]() { chrome::ExecuteCommand(browser(), IDC_FOCUS_LOCATION); }),
      WaitForOmniboxFocus(true),
      PollState(kOrganizerTrayClosedState,
                [this]() { return !IsOrganizerTrayOpen(); }),
      WaitForState(kOrganizerTrayClosedState, true));
}

IN_PROC_BROWSER_TEST_P(
    FullWebUIOmniboxOrganizerTrayInteractiveTest,
    FocusLocationAcceleratorClosesTrayOpenedBeforePopupShown) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOrganizerWebView);
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kOrganizerTrayClosedState);

  RunTestSequence(
      // Open the Organizer Tray before the omnibox popup has ever shown.
      InstrumentTab(kTab1), OpenOrganizerTray(kOrganizerWebView),

      // Refocus the omnibox using the focus-location accelerator.
      Do([this]() { chrome::ExecuteCommand(browser(), IDC_FOCUS_LOCATION); }),
      WaitForPopupReady(),
      PollState(kOrganizerTrayClosedState,
                [this]() { return !IsOrganizerTrayOpen(); }),
      WaitForState(kOrganizerTrayClosedState, true));
}

IN_PROC_BROWSER_TEST_P(
    FullWebUIOmniboxOrganizerTrayInteractiveTest,
    FocusLocationAcceleratorDoesNotCloseVerticalTabsOrganizerPanel) {
  RunTestSequence(
      Do([this]() {
        tabs::VerticalTabStripStateController::From(browser())
            ->SetVerticalTabsEnabled(true);
        RunScheduledLayouts();
      }),
      WaitForShow(kVerticalTabStripCollapseButtonElementId),
      Do([this]() { chrome::ShowTabSearch(browser()); }),
      WaitForShow(kOrganizerPanelElementId),
      CheckResult(
          [this]() {
            return OrganizerPanelController::From(browser())
                ->GetCurrentOrganizerPanelLocation();
          },
          OrganizerPanelLocation::kVerticalTabStrip,
          "CheckPanelInVerticalTabStrip"),
      Do([this]() { chrome::ExecuteCommand(browser(), IDC_FOCUS_LOCATION); }),
      WaitForPopupReady(),
      CheckResult(
          [this]() {
            return OrganizerPanelController::From(browser())
                ->IsOrganizerPanelVisible();
          },
          true, "CheckOrganizerPanelVisible"),
      EnsurePresent(kOrganizerPanelElementId));
}

INSTANTIATE_TEST_SUITE_P(All,
                         FullWebUIOmniboxOrganizerTrayInteractiveTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "RTL" : "LTR";
                         });

// Like `ClearUserTextOnNtpQueriesEmptyInput`, but with real key presses to
// type, select and delete the text. Also verifies that the dropdown stays open
// for the "+" (add context) button without matches, like the classic popup,
// and that the AI Mode button is shown.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxAimPopupFlowsInteractiveTest,
                       RealBackspaceOnNtpTypedTextShowsAimButton) {
  static constexpr char kTypedText[] = "hello world";
  const DeepQuery kContextButton = {
      "omnibox-full-app", "omnibox-popup-searchbox",
      "omnibox-popup-contextual-entrypoint", "#context"};
  RunTestSequence(
      SetAimEligibleResponse(), FocusOmniboxOnInitialNtp(kTab1),
      InAnyContext(WaitForOmniboxAimStateReady(kPopupWebView)),
      TypeWebUITextWithKeyPresses(kTypedText),
      InAnyContext(WaitForWebUIInputValue(kTypedText)),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible"),
      // Select and delete all of the typed text.
      PressWebUIAcceleratorKey(ui::VKEY_A),
      InAnyContext(CheckWebUIInputSelection(0, strlen(kTypedText))),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_BACK, ui::EF_NONE)),
      InAnyContext(WaitForWebUIInputValue("")), WaitForOmniboxText(u""),
      // Autocomplete runs for the empty input. Its result has no matches, but
      // the dropdown stays open for the "+" button, and the omnibox keeps
      // focus.
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && el.dropdownIsVisible && "
                           "el.activeQueryId !== -1 && "
                           "el.result?.input === '' && "
                           "el.result.matches.length === 0"),
      InAnyContext(WaitForElementToRender(kPopupWebView, kContextButton)),
      WaitForOmniboxFocus(true),
      // The AI Mode button is shown.
      InAnyContext(WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                                        "(el) => el.aimButtonVisible_")),
      InAnyContext(WaitForElementToRender(kPopupWebView, kComposeButton)),
      CheckShouldShowAimButton(true));
}

class FullWebUIOmniboxOnClobberZpsInteractiveTest
    : public FullWebUIOmniboxInteractiveTest {
 public:
  void SetUpOnMainThread() override {
    FullWebUIOmniboxInteractiveTest::SetUpOnMainThread();
    // Zero-prefix suggestions on web pages send the page URL to the suggest
    // server, which requires URL-keyed anonymized data collection.
    browser()->GetProfile()->GetPrefs()->SetBoolean(
        unified_consent::prefs::kUrlKeyedAnonymizedDataCollectionEnabled, true);

    // Replace `SearchboxInteractiveTestMixin`'s suggest server. Its
    // zero-prefix suggestions for a page are in `GROUP_CONTEXTUAL_SEARCH`, as
    // the suggestions related to the page from the real server are. The
    // dropdown shows only those when it shows the contextual search action
    // ("Ask Google about this page").
    omnibox::GroupsInfo groups_info;
    (*groups_info.mutable_group_configs())[omnibox::GROUP_CONTEXTUAL_SEARCH];
    encoded_groups_info_ = base::Base64Encode(groups_info.SerializeAsString());
    TearDownUrlLoaderInterceptor();
    url_loader_interceptor_ =
        std::make_unique<content::URLLoaderInterceptor>(base::BindRepeating(
            &FullWebUIOmniboxOnClobberZpsInteractiveTest::HandleSuggestRequest,
            base::Unretained(this)));
  }

  void TearDownOnMainThread() override {
    url_loader_interceptor_.reset();
    FullWebUIOmniboxInteractiveTest::TearDownOnMainThread();
  }

 protected:
  // The fake suggest server answers zero-prefix requests for a page with
  // `kOnFocusMatch` until `ServeOnClobberSuggestions()` is called, and with
  // `kOnClobberMatch0` and `kOnClobberMatch1` after that, since on-focus and
  // on-clobber requests are otherwise the same.
  static constexpr char kOnFocusMatch[] = "on focus suggestion";
  static constexpr char kOnClobberMatch0[] = "related to this page";
  static constexpr char kOnClobberMatch1[] = "also related to this page";

  auto ServeOnClobberSuggestions() {
    return Do([this]() {
      base::AutoLock lock(lock_);
      serve_on_clobber_suggestions_ = true;
    });
  }

  // Returns the page URLs of the zero-prefix requests answered with on-clobber
  // suggestions.
  std::vector<GURL> GetOnClobberRequestPageUrls() const {
    base::AutoLock lock(lock_);
    return on_clobber_request_page_urls_;
  }

  // Waits until the dropdown shows the on-clobber suggestions, and nothing
  // else from the suggest server.
  auto WaitForOnClobberSuggestionsShown() {
    return WaitForJsConditionAt(
        kPopupWebView, kPopupSearchbox,
        base::StringPrintf(
            R"((el) => {
              if (!el || !el.dropdownIsVisible || !el.result) {
                return false;
              }
              const texts = el.result.matches.map((m) => m.fillIntoEdit);
              const shownTexts = [
                ...el.$.matches.shadowRoot.querySelectorAll(
                    'cr-searchbox-match'),
              ].map((m) => m.shadowRoot.querySelector('#primaryText')
                               ?.textContent.replace(/\s+/g, ' ').trim());
              return ['%s', '%s'].every(
                         (t) => texts.includes(t) && shownTexts.includes(t)) &&
                  !texts.includes('%s');
            })",
            kOnClobberMatch0, kOnClobberMatch1, kOnFocusMatch));
  }

 private:
  // Called by `url_loader_interceptor_` on the IO thread.
  bool HandleSuggestRequest(
      content::URLLoaderInterceptor::RequestParams* params) {
    const GURL& url = params->url_request.url;
    if (url.path() != "/complete/s" && url.path() != "/complete/search") {
      return false;
    }
    std::string query;
    if (std::string q_param; net::GetValueForKeyInQuery(url, "q", &q_param)) {
      query = base::UnescapeURLComponent(
          q_param, base::UnescapeRule::REPLACE_PLUS_WITH_SPACE);
    }
    std::string page_url;
    net::GetValueForKeyInQuery(url, "url", &page_url);

    std::string response_json;
    if (query.empty() && !page_url.empty()) {
      base::AutoLock lock(lock_);
      if (serve_on_clobber_suggestions_) {
        on_clobber_request_page_urls_.emplace_back(page_url);
        response_json = base::StringPrintf(
            R"()]}'
["", ["%s", "%s"], ["", ""], [], {
  "google:groupsinfo": "%s",
  "google:suggestdetail": [{"zl": %d}, {"zl": %d}],
  "google:suggestrelevance": [601, 600],
  "google:suggesttype": ["QUERY", "QUERY"]
}])",
            kOnClobberMatch0, kOnClobberMatch1, encoded_groups_info_.c_str(),
            omnibox::GROUP_CONTEXTUAL_SEARCH, omnibox::GROUP_CONTEXTUAL_SEARCH);
      } else {
        response_json = base::StringPrintf(
            R"()]}'
["", ["%s"], [""], [], {
  "google:groupsinfo": "%s",
  "google:suggestdetail": [{"zl": %d}],
  "google:suggestrelevance": [601],
  "google:suggesttype": ["QUERY"]
}])",
            kOnFocusMatch, encoded_groups_info_.c_str(),
            omnibox::GROUP_CONTEXTUAL_SEARCH);
      }
    } else {
      response_json = base::StringPrintf(
          R"()]}'
[%s, ["suggestion-1", "suggestion-2"]])",
          base::GetQuotedJSONString(query).c_str());
    }
    content::URLLoaderInterceptor::WriteResponse(
        "HTTP/1.1 200 OK\nContent-Type: application/json\n\n", response_json,
        params->client.get());
    return true;
  }

  // Set before `url_loader_interceptor_` is created, and only read after.
  std::string encoded_groups_info_;
  std::unique_ptr<content::URLLoaderInterceptor> url_loader_interceptor_;
  // Guards the state shared by `HandleSuggestRequest()` on the IO thread and
  // the test body on the UI thread.
  mutable base::Lock lock_;
  bool serve_on_clobber_suggestions_ GUARDED_BY(lock_) = false;
  std::vector<GURL> on_clobber_request_page_urls_ GUARDED_BY(lock_);
};

// Verifies that on a web page, with the on-focus suggestions dismissed,
// selecting all of the URL and deleting it with real key presses asks the
// suggest server for on-clobber suggestions related to the page, sending it the
// page URL, and shows them in the dropdown with the input empty. Deleting the
// URL with the dropdown open would keep the on-focus suggestions instead.
IN_PROC_BROWSER_TEST_P(FullWebUIOmniboxOnClobberZpsInteractiveTest,
                       RealBackspaceOnWebPageUrlShowsOnClobberZps) {
  const GURL url = GetTestPageUrl();
  // Steady-state display text strips the https:// scheme.
  const std::string display_url = url.spec().substr(strlen("https://"));

  RunTestSequence(
      WaitForBrowserActive(), AddInstrumentedTab(kTab1, url),
      WaitForWebContentsReady(kTab1), WaitForPopupDismissed(),
      CheckPageClassification(&omnibox::IsOtherWebPage),
      // Click the omnibox, which shows the on-focus suggestions.
      ClickUnfocusedOmniboxAndWaitForZeroSuggestDropdown(),
      InAnyContext(WaitForWebUIInputValue(display_url)),
      // Dismiss them with Escape, keeping the URL and focus. Deleting the URL
      // with the dropdown open would keep showing them instead, like the Views
      // omnibox (see `ClearPermanentTextKeepsZeroSuggestDropdownOpen`).
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_ESCAPE, ui::EF_NONE)),
      WaitForJsConditionAt(kPopupWebView, kPopupSearchbox,
                           "(el) => el && !el.dropdownIsVisible && "
                           "el.activeQueryId === -1"),
      InAnyContext(WaitForWebUIInputValue(display_url)),
      CheckUserInputInProgress(false), WaitForOmniboxFocus(true),
      // Select all of the URL and delete it.
      ServeOnClobberSuggestions(), PressWebUIAcceleratorKey(ui::VKEY_A),
      InAnyContext(WaitForWebUIInputAllSelected()),
      InAnyContext(SendKeyPress(kPopupWebView, ui::VKEY_BACK, ui::EF_NONE)),
      InAnyContext(WaitForWebUIInputValue("")), WaitForOmniboxText(u""),
      // The on-clobber suggestions for the page are requested and shown, with
      // the input still empty.
      WaitForOnClobberSuggestionsShown(),
      CheckResult([this]() { return GetOnClobberRequestPageUrls(); },
                  testing::ElementsAre(url), "CheckOnClobberRequests"),
      InAnyContext(
          CheckJsResultAt(kPopupWebView, kWebUIInput, "(el) => el.value", "")),
      CheckResult(
          [this]() {
            const AutocompleteInput& input = GetOmniboxControllerForTest()
                                                 ->autocomplete_controller()
                                                 ->input();
            return input.IsZeroSuggest() && input.text().empty() &&
                   input.type() == metrics::OmniboxInputType::EMPTY &&
                   input.current_url() == GetTestPageUrl();
          },
          true, "CheckOnClobberInput"),
      CheckUserInputInProgress(true), WaitForOmniboxFocus(true));
}

INSTANTIATE_TEST_SUITE_P(All,
                         FullWebUIOmniboxOnClobberZpsInteractiveTest,
                         AllPopupHostTestParams(),
                         &FullWebUIOmniboxTestParamsName);
