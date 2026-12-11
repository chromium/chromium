// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// This file defines the interface class OmniboxPopupView.  Each toolkit
// will implement the popup view differently, so that code is inherently
// platform specific.  However, the OmniboxPopupModel needs to do some
// communication with the view.  Since the model is shared between platforms,
// we need to define an interface that all view implementations will share.

#ifndef CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_POPUP_VIEW_H_
#define CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_POPUP_VIEW_H_

#include <stddef.h>

#include <string_view>

#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "components/omnibox/browser/omnibox_popup_selection.h"
#include "ui/base/mojom/menu_source_type.mojom-forward.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"

class OmniboxController;
class OmniboxPopupHost;
class OmniboxResultView;
class OmniboxSuggestionButtonRowView;
namespace gfx {
class Point;
}
namespace ui {
struct AXNodeData;
}

namespace content {
class WebContents;
}

class OmniboxPopupView {
 public:
  explicit OmniboxPopupView(OmniboxController* controller);
  virtual ~OmniboxPopupView();

  // Returns the OmniboxPopupHost that shows the popup's WebUI, or null if the
  // popup has none.
  virtual OmniboxPopupHost* popup_host() const;

  // Returns true if the popup is currently open.
  virtual bool IsOpen() const = 0;

  // Invalidates one line of the autocomplete popup.
  virtual void InvalidateLine(size_t line) = 0;

  // Redraws the popup window to match any changes in the result set; this may
  // mean opening or closing the window.
  virtual void UpdatePopupAppearance() = 0;

  // Called to inform result view of button focus.
  virtual void ProvideButtonFocusHint(size_t line) = 0;

  // This method is called when the view should cancel any active drag (e.g.
  // because the user pressed ESC). The view may or may not need to take any
  // action (e.g. releasing mouse capture).  Note that this can be called when
  // no drag is in progress.
  virtual void OnDragCanceled() = 0;

  // Popup equivalent of GetAccessibleNodeData, used only by a unit test.
  virtual void GetPopupAccessibleNodeData(ui::AXNodeData* node_data) const = 0;

  // Returns result view button text. This is currently only needed by a single
  // unit test and it would be better to eliminate it than to increase usage.
  virtual std::u16string_view GetAccessibleButtonTextForResult(
      size_t line) const;

  // Informs the popup of user intent to change popup selection.
  virtual void StepSelection(OmniboxPopupSelection::Direction direction,
                             OmniboxPopupSelection::Step step) {}

  // Informs the popup of user intent to open its current selection.
  virtual void OpenCurrentSelection(
      ui::mojom::WindowOpenDisposition disposition) {}

  // Saves state to the given tab.
  virtual void SaveStateToTab(content::WebContents* contents) {}

  // Syncs the text and selection state from the native location bar to the
  // WebUI omnibox.
  virtual void SyncNativeStateToWebUI(bool query_zps, bool show_full_url) {}

  // Like `SyncNativeStateToWebUI(/*query_zps=*/false)`, but the WebUI omnibox
  // keeps showing its current autocomplete matches (stopping any in-flight
  // query) instead of clearing them. Used to hand off a selection made by a
  // later click of a multi-click gesture whose first click opened the dropdown.
  virtual void SyncNativeStateToWebUIPreservingMatches() {}

  // Called when the active tab changes.
  virtual void OnTabChanged(content::WebContents* contents) {}

  // Reopens the popup if the edit model kept a draft while the popup was closed
  // for reasons other than the user dismissing it, e.g. while the location bar
  // wasn't drawn.
  virtual void ReshowPopup() {}

  // Called when the omnibox gains focus.
  virtual void OnFocus(bool query_zps, bool select_all, bool show_full_url) {}

  // Focuses the searchbox and enters keyword mode for the default search
  // provider.
  virtual void FocusSearchWithDefaultSearchEngineKeywordMode() {}

  // Called when the omnibox loses focus.
  virtual void OnBlur() {}

  // Blurs the omnibox, collapsing the dropdown and keeping the popup open only
  // for a draft, like clicking into the page, but leaves nothing focused.
  virtual void Blur() {}

  // Drops the selection saved when the omnibox was blurred, so that a newer
  // selection made directly by the user (e.g. a click or drag in the native
  // view, or a click into the WebUI input) wins on the next focus.
  virtual void ClearSavedSelectionForFocusChange() {}

  // Called when the WebUI omnibox reports a manual blur.
  virtual void OnManualBlur() {}

  // Asks the popup to show its context menu at `screen_point` once ready.
  // Returns false if the caller should fall back to its own menu.
  virtual bool RequestWebUIContextMenu(const gfx::Point& screen_point,
                                       ui::mojom::MenuSourceType source_type);

  // Handles `IDC_CUT`, `IDC_COPY` or `IDC_PASTE` for a focused WebUI omnibox
  // input. Returns false if the caller should handle the command.
  virtual bool HandleCutCopyPasteCommand(int command_id);

  // Notifies the popup view that its WebUI page handler is ready.
  virtual void OnPopupHandlerReady() {}

  // Returns true if the WebUI page handler is ready to process input.
  virtual bool IsPopupHandlerReady() const;

  // Returns true if the popup controls its own selection state.
  virtual bool IsSelectionPopupControlled() const = 0;

  // Returns true if the popup is currently processing a revert/Escape action.
  virtual bool IsReverting() const;
  virtual void SetIsReverting(bool reverting);

  // Updates the AI Mode button shown by popups that host it. Called whenever
  // the location bar refreshes its AI Mode page action.
  virtual void UpdateAimButtonVisibility();

  // Called when a browser fullscreen transition starts, in either direction.
  virtual void OnFullscreenTransitionStarting() {}

  base::TimeTicks construction_time() const { return construction_time_; }

 protected:
  friend class OmniboxResultView;
  friend class OmniboxSuggestionButtonRowView;

  virtual OmniboxController* controller();
  virtual const OmniboxController* controller() const;

 private:
  // Owned by the LocationBarView that owns this. Outlives this.
  const raw_ptr<OmniboxController> controller_;

  // Time when this instance was constructed, or null after use for histogram.
  base::TimeTicks construction_time_;
};

#endif  // CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_POPUP_VIEW_H_
