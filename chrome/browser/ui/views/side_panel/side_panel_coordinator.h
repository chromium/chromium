// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_SIDE_PANEL_SIDE_PANEL_COORDINATOR_H_
#define CHROME_BROWSER_UI_VIEWS_SIDE_PANEL_SIDE_PANEL_COORDINATOR_H_

#include <memory>
#include <optional>

#include "base/callback_list.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_ui_base.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/views/side_panel/side_panel_toolbar_pinning_controller.h"
#include "chrome/browser/ui/views/side_panel/side_panel_zoom_helper.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/views/view_observer.h"

class BrowserWindowInterface;
class SidePanel;

namespace views {
class View;
}  // namespace views

// Class used to manage the state of side-panel content. Clients should manage
// side-panel visibility using this class rather than explicitly showing/hiding
// the side-panel View.
// This class is also responsible for consolidating multiple SidePanelEntry
// classes across multiple SidePanelRegistry instances, potentially merging them
// into a single unified side panel.
// Existence and value of registries' active_entry() determines which entry is
// visible for a given tab where the order of precedence is contextual
// registry's active_entry() then global registry's.
class SidePanelCoordinator final : public SidePanelUIBase,
                                   public views::ViewObserver {
 public:
  explicit SidePanelCoordinator(BrowserWindowInterface* browser);
  SidePanelCoordinator(const SidePanelCoordinator&) = delete;
  SidePanelCoordinator& operator=(const SidePanelCoordinator&) = delete;
  ~SidePanelCoordinator() override;

  void TearDownPreBrowserWindowDestruction() override;

  // SidePanelUI:
  using SidePanelUI::Close;
  void Close(SidePanelEntryHideReason reason,
             bool suppress_animations) override;
  void Toggle(SidePanelEntryKey key,
              SidePanelOpenTrigger open_trigger) override;
  void ShowFrom(SidePanelEntryKey entry_key,
                gfx::Rect starting_bounds_in_browser_coordinates) override;
  void OverrideContentsWidth(int width) override;
  void ResetContentsWidthOverride() override;

  // SidePanelUIBase:
  using SidePanelUIBase::Show;
  void Show(UniqueKey entry,
            std::optional<SidePanelOpenTrigger> open_trigger,
            const DisplayOptions& options) override;

  void SetNoDelaysForTesting(bool no_delays_for_testing) override;

  content::WebContents* GetFocusedZoomableContents() override;

  content::WebContents* GetWebContentsForTest(SidePanelEntryId id) override;
  void DisableAnimationsForTesting() override;

 private:
  // Returns the corresponding entry for `entry_key` or a nullptr if this key is
  // not registered in the currently observed registries. This looks through the
  // active contextual registry first, then the global registry.
  SidePanelEntry* GetEntryForKey(const SidePanelEntry::Key& entry_key) const;

  // Returns the currently showing entry, or nullptr if the side panel is not
  // showing or the entry is no longer registered.
  base::WeakPtr<SidePanelEntry> GetCurrentEntry() const;

  // SidePanelUIBase:
  void PopulateSidePanel(
      const DisplayOptions& options,
      const UniqueKey& unique_key,
      std::optional<SidePanelOpenTrigger> open_trigger,
      SidePanelEntry* entry,
      std::optional<SidePanelNativeView> content_view) override;
  void MaybeShowEntryOnTabStripModelChanged(
      SidePanelRegistry* old_contextual_registry,
      SidePanelRegistry* new_contextual_registry) override;

  // Clear cached views for registry entries for global and contextual
  // registries.
  void ClearCachedEntryViews();

  // views::ViewObserver:
  void OnViewVisibilityChanged(views::View* observed_view,
                               views::View* starting_from,
                               bool visible) override;
  void OnViewIsDeleting(views::View* observed_view) override;

  // Closes `promo_feature` if showing and if actual_id == promo_id, also
  // notifies the User Education system that the feature was used.
  void ClosePromoAndMaybeNotifyUsed(const base::Feature& promo_feature,
                                    SidePanelEntryId promo_id,
                                    SidePanelEntryId actual_id);

  SidePanel* GetSidePanel();

  // When `restore_focus_to_contents` is `std::nullopt`, computes whether focus
  // is inside the active side panel after resetting any in-flight animation
  // wrapper and before `NotifyEntryWillHide()` clears focus.
  void CloseInternal(SidePanelEntryHideReason reason,
                     bool suppress_animations,
                     bool notify_will_hide,
                     std::optional<bool> restore_focus_to_contents);

  bool NotifyEntryWillHide(SidePanel* side_panel,
                           SidePanelEntry* entry,
                           SidePanelEntryHideReason reason);

  std::unique_ptr<views::View> DetachContentView(views::View* content_wrapper);

  const raw_ref<BrowserWindowInterface> browser_;

  std::unique_ptr<SidePanelToolbarPinningController>
      side_panel_toolbar_pinning_controller_;

  // Makes the browser's zoom commands follow the `WebContents` of the showing
  // entry's zoomable `views::WebView`, if it has one.
  SidePanelZoomHelper zoom_helper_;

  base::ScopedObservation<views::View, views::ViewObserver>
      side_panel_observation_{this};

  std::optional<SidePanelEntryHideReason> pending_hide_reason_;
};

#endif  // CHROME_BROWSER_UI_VIEWS_SIDE_PANEL_SIDE_PANEL_COORDINATOR_H_
