// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_OMNIBOX_POPUP_OMNIBOX_POPUP_WEB_CONTENTS_HELPER_H_
#define CHROME_BROWSER_UI_WEBUI_OMNIBOX_POPUP_OMNIBOX_POPUP_WEB_CONTENTS_HELPER_H_

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "build/build_config.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_handler.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents_user_data.h"

// The omnibox popup WebUI, and its mojom, are built only for non-Android
// platforms. This header is also included on Android desktop.
#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/webui/omnibox_popup/mojom/omnibox_popup.mojom.h"
#endif

class OmniboxController;
struct OmniboxPopupWindowContext;

namespace content {
class WebContents;
}

// Records the window that embeds a WebUI omnibox popup, and makes its
// `OmniboxController` and searchbox delegate available to the `OmniboxPopupUI`.
//
// When the popup is hosted in a tab, the helper follows the tab across
// browser windows so that it never points at the `OmniboxController` of a
// window that the tab has left (and which may then be destroyed). This does
// not rely on any page handler being alive, since the WebUI can be navigated
// away and back while the tab moves. A loaded page's `OmniboxPopupUI` listens
// with `RegisterTabWindowChanged()` to update its window session.
class OmniboxPopupWebContentsHelper
    : public content::WebContentsUserData<OmniboxPopupWebContentsHelper> {
 public:
  using AdvanceFocusCallback = base::RepeatingCallback<void(bool /*reverse*/)>;

  explicit OmniboxPopupWebContentsHelper(content::WebContents* web_contents);
  OmniboxPopupWebContentsHelper(const OmniboxPopupWebContentsHelper&) = delete;
  OmniboxPopupWebContentsHelper& operator=(
      const OmniboxPopupWebContentsHelper&) = delete;
  ~OmniboxPopupWebContentsHelper() override;

  // Records `context`, the window that now embeds the popup, and points the
  // `WebContents` at its browser window. It is recorded here because the
  // `OmniboxPopupUI` only exists once the page has committed, and a reload
  // replaces it. Use `OmniboxPopupUI::AttachToWindow()`, which also updates
  // the window session of a loaded page.
  void AttachToWindow(const OmniboxPopupWindowContext& context);
  // Forgets the window, which may close before the popup is attached to
  // another one.
  void DetachFromWindow();
  // Returns the attached window's searchbox delegate, or null if detached or
  // unset.
  SearchboxHandler::Delegate* searchbox_delegate() {
    return searchbox_delegate_;
  }

  // For a popup hosted in a tab, runs `callback` with the new window's
  // `OmniboxController` when the tab leaves a window (null) or lands in one.
  // It runs while the old window still embeds the tab, so the page's handlers
  // can let go of it.
  using TabWindowChangedCallback =
      base::RepeatingCallback<void(OmniboxController*)>;
  base::CallbackListSubscription RegisterTabWindowChanged(
      TabWindowChangedCallback callback);

  // For tests. Popups in a window use `AttachToWindow()`, and popups hosted in
  // a tab follow their tab.
  void set_omnibox_controller(OmniboxController* controller) {
    omnibox_controller_ = controller;
  }
  OmniboxController* get_omnibox_controller() { return omnibox_controller_; }

  void set_advance_focus_callback(AdvanceFocusCallback callback) {
    advance_focus_callback_ = std::move(callback);
  }
  void AdvanceFocus(bool reverse) {
    if (advance_focus_callback_) {
      advance_focus_callback_.Run(reverse);
    }
  }

#if !BUILDFLAG(IS_ANDROID)
  // Runs the action for an item picked in the WebUI context menu
  // (`kWebUIOmniboxPopupWebUIContextMenu`).
  using ContextMenuActionCallback =
      base::RepeatingCallback<void(omnibox_popup::mojom::ContextMenuActionPtr)>;
  void set_context_menu_action_callback(ContextMenuActionCallback callback) {
    context_menu_action_callback_ = std::move(callback);
  }
  void ExecuteContextMenuAction(
      omnibox_popup::mojom::ContextMenuActionPtr action) {
    if (context_menu_action_callback_) {
      context_menu_action_callback_.Run(std::move(action));
    }
  }

  // Runs `callback` once the page binds its composebox handler. Used when a
  // WebUI context menu action creates the AI Mode popup on demand and needs
  // its handler before running.
  base::CallbackListSubscription RegisterComposeboxHandlerReady(
      base::OnceClosure callback);
  void NotifyComposeboxHandlerReady();
#endif  // !BUILDFLAG(IS_ANDROID)

 private:
  friend class content::WebContentsUserData<OmniboxPopupWebContentsHelper>;

  // Follows `tab`, or forgets the controller if `tab` is null.
  void ObserveTab(tabs::TabInterface* tab);
  // Follows the tab that now hosts the `WebContents`, if any.
  void OnTabInterfaceChanged();
  // Clears the controller of the window that `tab` is leaving.
  void OnTabWillDetach(tabs::TabInterface* tab,
                       tabs::TabInterface::DetachReason reason);
  // Picks up the controller of the window that `tab` was inserted into.
  void OnTabDidInsert(tabs::TabInterface* tab);
  // Records `controller` for a popup hosted in a tab, and notifies the
  // `RegisterTabWindowChanged()` callbacks if it changed.
  void SetTabWindowController(OmniboxController* controller);

  raw_ptr<OmniboxController> omnibox_controller_ = nullptr;
  raw_ptr<SearchboxHandler::Delegate> searchbox_delegate_ = nullptr;
  AdvanceFocusCallback advance_focus_callback_;
#if !BUILDFLAG(IS_ANDROID)
  ContextMenuActionCallback context_menu_action_callback_;
  base::OnceClosureList composebox_handler_ready_callbacks_;
#endif

  base::RepeatingCallbackList<void(OmniboxController*)>
      tab_window_changed_callbacks_;
  base::CallbackListSubscription tab_interface_changed_subscription_;
  base::CallbackListSubscription tab_will_detach_subscription_;
  base::CallbackListSubscription tab_did_insert_subscription_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

#endif  // CHROME_BROWSER_UI_WEBUI_OMNIBOX_POPUP_OMNIBOX_POPUP_WEB_CONTENTS_HELPER_H_
