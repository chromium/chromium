// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_OMNIBOX_POPUP_OMNIBOX_POPUP_WEB_CONTENTS_HELPER_H_
#define CHROME_BROWSER_UI_WEBUI_OMNIBOX_POPUP_OMNIBOX_POPUP_WEB_CONTENTS_HELPER_H_

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_handler.h"
#include "content/public/browser/web_contents_user_data.h"

class OmniboxController;
struct OmniboxPopupWindowContext;

namespace content {
class WebContents;
}

// Records the window that embeds a WebUI omnibox popup, and makes its
// `OmniboxController` and searchbox delegate available to the `OmniboxPopupUI`.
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
  // replaces it. Use `OmniboxPopupUI::AttachToWindow()`, which also rebinds
  // the handlers of a loaded page.
  void AttachToWindow(const OmniboxPopupWindowContext& context);
  // Forgets the window, which may close before the popup is attached to
  // another one.
  void DetachFromWindow();
  // Returns the attached window's searchbox delegate, or null if detached or
  // unset.
  SearchboxHandler::Delegate* searchbox_delegate() {
    return searchbox_delegate_;
  }

  // For tests and popups hosted in a tab. Popups in a window use
  // `AttachToWindow()`.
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

 private:
  friend class content::WebContentsUserData<OmniboxPopupWebContentsHelper>;

  raw_ptr<OmniboxController> omnibox_controller_ = nullptr;
  raw_ptr<SearchboxHandler::Delegate> searchbox_delegate_ = nullptr;
  AdvanceFocusCallback advance_focus_callback_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

#endif  // CHROME_BROWSER_UI_WEBUI_OMNIBOX_POPUP_OMNIBOX_POPUP_WEB_CONTENTS_HELPER_H_
