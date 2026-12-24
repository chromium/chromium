// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_WEBUI_POOL_HOST_H_
#define CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_WEBUI_POOL_HOST_H_

#include <memory>
#include <string_view>

#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"

namespace views {
class Widget;
}  // namespace views

class OmniboxPopupUI;
class OmniboxPopupWebUIBaseContent;
template <typename T>
class WebUIContentsWrapperT;

// What `OmniboxPopupWebUIPool` and `OmniboxPopupWebUIPoolClient` need from the
// object that hosts a WebUI omnibox popup in a browser window, so that the
// windows of a profile can share the popup. Implemented by the popup
// presenters and `OmniboxPopupLocationBarHost`. A host destroys its
// `OmniboxPopupWebUIPoolClient` before it clears its content, so that the pool
// can park an idle popup or tell whether the host closed with the last popup
// of its kind.
class OmniboxPopupWebUIPoolHost {
 public:
  static constexpr char kWebUIPopupMetricPrefix[] = "Omnibox.Popup.WebUI";
  static constexpr char kAimPopupMetricPrefix[] = "Omnibox.Popup.Aim";
  static constexpr char kFullWebUIPopupMetricPrefix[] =
      "Omnibox.Popup.FullWebUI";

  virtual ~OmniboxPopupWebUIPoolHost() = default;

  // Returns the kind of popup that this host shares with the profile's other
  // browser windows, or `OmniboxPopupState::kNone` if it keeps its own.
  virtual OmniboxPopupState GetSharedPopupKind() const = 0;

  // Returns the WebUI content view, or null if the host has none.
  virtual OmniboxPopupWebUIBaseContent* GetWebUIContent() = 0;

  // Returns whether the host's popup is currently shown or mid-show.
  virtual bool IsShown() const = 0;

  // Returns whether `ReleaseWebUIContents()` or
  // `ReleaseWebUIContentsForClose()` may move the popup now.
  // `OmniboxPopupWebUIPool::RemoveHost()` may call this while the host is
  // running its base destructor (when its `OmniboxPopupWebUIPoolClient` is
  // destroyed), so implementations must not rely on derived-class overrides
  // that are already torn down.
  virtual bool CanReleaseWebUIContents() = 0;

  // Releases the popup's WebContents, so that the host in another browser
  // window of the profile can adopt it with `AdoptWebUIContents()`.
  virtual std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>>
  ReleaseWebUIContents() = 0;

  // Releases the popup's WebContents while this host is being destroyed, so the
  // pool can park it. Unlike `ReleaseWebUIContents()`, skips notifying the
  // host's delegate because the surrounding location bar may already be tearing
  // down, and avoids pure-virtual or derived-only dispatch during base-class
  // teardown.
  virtual std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>>
  ReleaseWebUIContentsForClose() = 0;

  // Creates this host's content around `contents`, which another browser
  // window's host released, instead of loading a new WebContents.
  virtual OmniboxPopupWebUIBaseContent* AdoptWebUIContents(
      std::unique_ptr<WebUIContentsWrapperT<OmniboxPopupUI>> contents) = 0;

  // Returns the browser window that hosts the popup, or null before the host
  // is in one.
  virtual views::Widget* GetBrowserWidget() const = 0;

  // Returns the prefix of the popup's histograms.
  virtual std::string_view GetPopupMetricPrefix() const = 0;
};

#endif  // CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_POPUP_WEBUI_POOL_HOST_H_
