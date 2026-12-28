// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_SIDE_PANEL_SIDE_PANEL_UI_H_
#define CHROME_BROWSER_UI_SIDE_PANEL_SIDE_PANEL_UI_H_

#include "base/callback_list.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/gfx/geometry/rect.h"

class BrowserWindowInterface;
class SidePanelEntry;

namespace content {
class WebContents;
}  // namespace content

// An abstract class of the side panel API. Get an instance of this class by
// calling SidePanelUI::From(browser).
class SidePanelUI {
 public:
  DECLARE_USER_DATA(SidePanelUI);

  SidePanelUI() = default;
  virtual ~SidePanelUI() = default;

  static SidePanelUI* From(BrowserWindowInterface* browser);
  static const SidePanelUI* From(const BrowserWindowInterface* browser);

  virtual void TearDownPreBrowserWindowDestruction() {}

  // Options controlling how `Show()` opens a side panel entry.
  struct ShowOptions {
    explicit ShowOptions(SidePanelOpenTrigger open_trigger);

    SidePanelOpenTrigger open_trigger;
    bool suppress_animations = false;
    // Whether to move keyboard focus into the side panel view on a
    // non-tab-change open (when opening from a closed state, replacing another
    // entry, or cancelling an in-progress close). Set to false for automated
    // opens that must not steal focus from the active tab or omnibox. Currently
    // honored only by the Views `SidePanelCoordinator` (ignored on Android and
    // WebUI browser).
    bool focus_on_show = true;
  };

  // Open side panel with entry_id.
  // TODO(crbug.com/503719405): Migrate legacy callers to ShowOptions and remove
  // the 3-arg Show() overloads once open_trigger is non-optional everywhere.
  virtual void Show(SidePanelEntryId entry_id,
                    std::optional<SidePanelOpenTrigger> open_trigger,
                    bool suppress_animations) = 0;
  virtual void Show(SidePanelEntryId entry_id, const ShowOptions& options) = 0;
  void Show(SidePanelEntryId entry_id,
            std::optional<SidePanelOpenTrigger> open_trigger) {
    Show(entry_id, open_trigger, /*suppress_animations=*/false);
  }
  void Show(SidePanelEntryId entry_id) {
    Show(entry_id, std::nullopt, /*suppress_animations=*/false);
  }

  // Open side panel with entry key.
  virtual void Show(SidePanelEntryKey entry_key,
                    std::optional<SidePanelOpenTrigger> open_trigger,
                    bool suppress_animations) = 0;
  virtual void Show(SidePanelEntryKey entry_key,
                    const ShowOptions& options) = 0;
  void Show(SidePanelEntryKey entry_key,
            std::optional<SidePanelOpenTrigger> open_trigger) {
    Show(entry_key, open_trigger, /*suppress_animations=*/false);
  }
  void Show(SidePanelEntryKey entry_key) {
    Show(entry_key, std::nullopt, /*suppress_animations=*/false);
  }

  // Open side panel with entry key, animating from
  // starting_bounds_in_browser_coordinates to its final open position.
  virtual void ShowFrom(SidePanelEntryKey entry_key,
                        gfx::Rect starting_bounds_in_browser_coordinates) = 0;

  // Close the side panel.
  virtual void Close(SidePanelEntryHideReason hide_reason,
                     bool suppress_animations) = 0;
  void Close() { Close(SidePanelEntryHideReason::kSidePanelClosed, false); }

  // Cancels a pending Show() of the entry with `key` (tab- or window-scoped) if
  // it is still loading. The entry keeps its cached view, so a later Show() may
  // complete immediately. Does nothing if that entry is not loading, and never
  // affects the entry currently showing.
  virtual void ResetLoadingEntry(const SidePanelEntryKey& key) = 0;

  // Open the side panel for a key. If side panel for the key is already opened
  // then close the side panel.
  virtual void Toggle(SidePanelEntryKey key,
                      SidePanelOpenTrigger open_trigger) = 0;

  // Get the current entry id if the side panel is open.
  virtual std::optional<SidePanelEntryId> GetCurrentEntryId() const = 0;

  // Returns the current entry key if the side panel is open.
  virtual std::optional<SidePanelEntryKey> GetCurrentEntryKey() const = 0;

  // Returns the current entries default width. Returns nullopt if this value is
  // not set or if the side panel is closed.
  virtual int GetCurrentEntryDefaultContentWidth() const = 0;

  // Temporarily overrides the open side panel's content width to `width`
  // without updating the manual width preference. `width` is the content width
  // excluding the border area and does not reflect the entire side panel's
  // width.
  virtual void OverrideContentsWidth(int width) = 0;

  // Resets the open side panel's content width override, restoring its stored
  // manual width preference or the current entry's default width.
  virtual void ResetContentsWidthOverride() = 0;

  // DEPRECATED: Do not add new callers. Returns whether the browser window
  // currently has sufficient space to display the side panel (false on Desktop
  // Android when the window is too narrow and side panel entries are
  // deferred).
  // TODO(b/485906031): Remove once narrow Android windows transition side
  // panels to bottom sheets instead of deferring them.
  virtual bool CanShow() const = 0;

  // Return whether any entry is being shown in the side panel.
  // Note: this returns false if `entry` is current loading but not actually
  // shown.
  virtual bool IsSidePanelShowing() const = 0;

  // Returns whether any entry is currently loading to be shown in the side
  // panel.
  virtual bool IsSidePanelLoading() const = 0;

  // Returns whether `entry_key` is currently being shown in the side panel.
  // Note: this returns false if `entry` is current loading but not actually
  // shown.
  virtual bool IsSidePanelEntryShowing(
      const SidePanelEntryKey& entry_key) const = 0;

  // Similar to IsSidePanelEntryShowing, but restricts to either the tab-scoped
  // or window-scoped registry.
  virtual bool IsSidePanelEntryShowing(const SidePanelEntryKey& entry_key,
                                       bool for_tab) const = 0;

  // Returns the `WebContents` that the browser's zoom commands act on instead
  // of the active tab, or `nullptr` if there are none. These are the
  // `WebContents` of the showing entry's zoomable `views::WebView` while they
  // have focus. See `kSidePanelZoomableWebViewKey`.
  virtual content::WebContents* GetFocusedZoomableContents();

  // Register for this callback to detect when the side panel opens or changes.
  // If the open is animated, this will be called at the beginning of the
  // animation.
  using ShownCallback = base::RepeatingCallback<void()>;
  virtual base::CallbackListSubscription RegisterSidePanelShown(
      ShownCallback callback) = 0;

  // This function is intended to only be called by browser on active tab
  // change.
  virtual void OnActiveTabChanged(content::WebContents* old_contents,
                                  content::WebContents* new_contents,
                                  bool tab_removed_for_deletion) = 0;

  // Returns the content view for the given entry. Returns nullptr if the entry
  // does not exist.
  virtual content::WebContents* GetWebContentsForTest(SidePanelEntryId id) = 0;

  virtual void DisableAnimationsForTesting() = 0;

  // Prevent content swapping delays from happening for testing.
  // This should be called before the side panel is first shown.
  virtual void SetNoDelaysForTesting(bool no_delays_for_testing) = 0;

  virtual SidePanelEntry* GetLoadingEntryForTesting() const;
};

#endif  // CHROME_BROWSER_UI_SIDE_PANEL_SIDE_PANEL_UI_H_
