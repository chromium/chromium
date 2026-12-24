// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_VIEW_FULL_WEBUI_H_
#define CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_VIEW_FULL_WEBUI_H_

#include <memory>
#include <optional>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/functional/function_ref.h"
#include "build/build_config.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_host.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_view_webui.h"
#include "chrome/browser/ui/webui/omnibox_popup/mojom/omnibox_popup.mojom-forward.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/gfx/range/range.h"

namespace content {
class NavigationHandle;
}

#if BUILDFLAG(IS_LINUX)
namespace views {
class Widget;
}
#endif  // BUILDFLAG(IS_LINUX)

class LocationBar;
class OmniboxController;
class OmniboxView;
class OmniboxPopupHandler;

class OmniboxPopupViewFullWebUI : public OmniboxPopupViewWebUI,
                                  public content::WebContentsObserver {
 public:
  // `on_ready_callback` runs when the WebUI's page handler becomes ready (on
  // initial connection, or when a shared page replies to `BindWindowSession()`
  // including after moving windows). When provided, `OnTabChanged()` defers
  // opening the popup until the handler is ready so the callback can hand focus
  // off from a native omnibox; when absent, `OnTabChanged()` opens the popup
  // directly while the WebUI loads if the window is active.
  OmniboxPopupViewFullWebUI(
      OmniboxView* omnibox_view,
      OmniboxController* controller,
      LocationBar* location_bar,
      std::unique_ptr<OmniboxPopupHost> popup_host,
      base::RepeatingClosure on_ready_callback = base::RepeatingClosure());
  OmniboxPopupViewFullWebUI(const OmniboxPopupViewFullWebUI&) = delete;
  OmniboxPopupViewFullWebUI& operator=(const OmniboxPopupViewFullWebUI&) =
      delete;
  ~OmniboxPopupViewFullWebUI() override;

  // OmniboxPopupView:
  // Pushes the current permanent display text (e.g. a URL) to the WebUI on
  // focus or if the text changed.
  void UpdatePopupAppearance() override;
  // Syncs the text and selection state from the native location bar to the
  // WebUI omnibox.
  void SyncNativeStateToWebUI(bool query_zps, bool show_full_url) override;
  void SyncNativeStateToWebUIPreservingMatches() override;
  // Saves the current omnibox state (e.g. input) to the given tab's
  // user data, so it can be restored when switching back to this tab.
  void SaveStateToTab(content::WebContents* tab) override;
  // Called when the active tab changes.
  void OnTabChanged(content::WebContents* contents) override;
  void ReshowPopup() override;
  void Blur() override;
  // Called when the native omnibox gains focus. If the popup state changed,
  // synchronizes full input state (`SyncNativeStateToWebUI()`). If the popup
  // was already open, sends a dedicated `SetFocus(true)` Mojo IPC to ensure
  // DOM input focus in the WebUI is restored without resetting input state.
  // Restores the selection saved when the omnibox was blurred, e.g. by a modal
  // dialog, unless the focus requests its own selection.
  void OnFocus(bool query_zps, bool select_all, bool show_full_url) override;
  void FocusSearchWithDefaultSearchEngineKeywordMode() override;
  // Called when the native omnibox loses focus. Sends a dedicated
  // `SetFocus(false)` Mojo IPC to ensure DOM input focus in the WebUI is
  // cleared.
  void OnBlur() override;
  void ClearSavedSelectionForFocusChange() override;
  bool RequestWebUIContextMenu(const gfx::Point& screen_point,
                               ui::mojom::MenuSourceType source_type) override;
  bool HandleCutCopyPasteCommand(int command_id) override;
  // Called when the WebUI page handler is ready (its Mojo connection is
  // established, or a shared page replied to `BindWindowSession()`).
  void OnPopupHandlerReady() override;
  bool IsPopupHandlerReady() const override;
  bool IsReverting() const override;
  void SetIsReverting(bool reverting) override;
  void UpdateAimButtonVisibility() override;
  void OnFullscreenTransitionStarting() override;

  // content::WebContentsObserver:
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;

  // True if this has focus, reckoned by OnFocus/OnBlur. This may be slightly
  // out-of-sync with the model's when doing auto-focus, since the timings of
  // OnTabChanged() and LocationBar::FocusLocation(/*user_initiated=*/false) are
  // messy.
  bool is_focused() const { return focused_; }

  // Keeps the text the user sees as their draft before the omnibox is blurred
  // or closed: accepts any temporary text and inline autocompletion while user
  // input is in progress as the user text. Otherwise the WebUI and the native
  // view, which are re-synced from `OmniboxEditModel::user_text()` (e.g. when
  // the omnibox is refocused), would drop them.
  static void AcceptDraftForBlur(OmniboxEditModel& edit_model);

  // The Full popup's blur sequence: keeps the user's draft (see
  // `AcceptDraftForBlur()`), tells the WebUI it lost focus
  // (`edit_model->popup_view()->OnBlur()`, when the popup view is still
  // registered), which saves its selection, reverts unedited text (see
  // `OmniboxEditModel::RevertUneditedText()`) unless `is_window_active` is
  // false, runs `move_focus` (the host's own focus change, e.g. clearing views
  // focus or focusing the page), blurs the edit model, and closes the popup
  // unless the edit model holds a draft (user text or keyword mode) or
  // `should_keep_popup_open` is true, which leaves it open, unfocused, as for a
  // draft. `is_window_active` is false when the omnibox is blurred because the
  // browser window was deactivated, so that switching to another window and
  // back doesn't change the omnibox. Static so a host can still run the rest of
  // the sequence while the popup view is tearing down.
  static void BlurOmnibox(OmniboxController& controller,
                          bool is_window_active,
                          bool should_keep_popup_open,
                          base::FunctionRef<void()> move_focus);

#if BUILDFLAG(IS_LINUX)
  // Returns whether to keep the omnibox focused, rather than blur it, after the
  // browser window was deactivated: the full popup is open with the omnibox
  // focused, no Views menu runs, and `browser_widget` still paints as active
  // although no widget in its tree, such as a bubble, is active. On Wayland,
  // that's the case while a compositor grab, such as GNOME Shell's input source
  // switcher on Super+Space, holds keyboard focus without clearing
  // `xdg_toplevel::activated`. Some compositors, such as Niri, also keep that
  // state for windows on unfocused workspaces. Returns false if
  // `browser_widget` is null. Call only once activation has settled, as
  // `views::Widget` updates its activation state after notifying observers.
  static bool ShouldDeferBlurForBrowserPaintAsActive(
      const OmniboxController& controller,
      const views::Widget* browser_widget);
  // Runs `callback` whenever `browser_widget`'s state that
  // `ShouldDeferBlurForBrowserPaintAsActive()` checks changes, i.e. whether it
  // paints as active or any widget in its tree is active, for as long as the
  // returned subscriptions live.
  static std::vector<base::CallbackListSubscription>
  RegisterDeferredBlurCallbacks(views::Widget& browser_widget,
                                const base::RepeatingClosure& callback);
#endif  // BUILDFLAG(IS_LINUX)

  const OmniboxPopupHandler* popup_handler_for_testing() {
    return GetPopupHandler();
  }

  // True if the WebUI has been sent the current tab's state.
  bool has_sent_state_for_testing() const {
    return last_sent_text_.has_value();
  }

 protected:
  // Gets the OmniboxPopupHandler associated with this view's WebUI. Virtual so
  // unit tests can supply a handler directly without a live WebUI host.
  virtual OmniboxPopupHandler* GetPopupHandler();

 private:
  // Implements `SyncNativeStateToWebUI()` and
  // `SyncNativeStateToWebUIPreservingMatches()`. For
  // `MatchesUpdate::kPreserveMatches`, the input state is sent even if
  // unchanged, so that WebUI stops any in-flight query. When
  // `end_latency_journey` is true (only from `OnFocus()`), a focused state sent
  // while the popup is open can end the active `OmniboxLatencyTracker` journey.
  void SyncNativeStateToWebUIImpl(
      omnibox_popup::mojom::MatchesUpdate matches_update,
      bool show_full_url,
      bool end_latency_journey = false);

  // Caches the last text string sent to the WebUI to avoid redundant IPCs.
  // Null after a state reset (e.g., tab switch).
  std::optional<std::u16string> last_sent_text_;
  // Caches the last focus state sent to the WebUI to detect focus transitions.
  std::optional<bool> last_sent_focus_;
  // Caches the native `omnibox_view_` selection range that was last handed off
  // to the WebUI. A native highlight is only authoritative the first time it is
  // observed: `OmniboxView::HasSelection()` stays true long after the handoff
  // (and `WebUIReadOnlyOmnibox` always reports true, since an `<input>` always
  // has a selection), so without this the stale native range would keep
  // overriding selections the user subsequently made inside the WebUI popup.
  // Null after a state reset (e.g., tab switch, popup reopen).
  std::optional<gfx::Range> last_consumed_native_selection_;

  // The selection and unelided state saved when the omnibox is blurred, and
  // restored when it's focused again, as `OmniboxViewViews` does with its own
  // `saved_selection_for_focus_change_`. Saved per tab in `OmniboxState`.
  gfx::Range saved_selection_for_focus_change_ = gfx::Range::InvalidRange();
  bool saved_show_full_url_for_focus_change_ = false;

  bool has_completed_first_tab_changed_ = false;
  bool is_reverting_ = false;
  bool focused_ = false;
  // Zero-prefix query and unelide requests made before the WebUI page handler
  // connected. Flushed on the first sync once the handler connects (either in
  // `OnPopupHandlerReady()` or `RequestInputState()`), and cleared on blur or
  // tab change so a stale request never leaks into a later focus session.
  bool pending_query_zps_ = false;
  bool pending_show_full_url_ = false;
  // Invoked when the WebUI Mojo handler connects, or when this window adopts a
  // page whose handler is connected, to hand focus off from `OmniboxViewViews`
  // to `OmniboxPopupViewFullWebUI`.
  base::RepeatingClosure on_ready_callback_;
};

#endif  // CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_VIEW_FULL_WEBUI_H_
