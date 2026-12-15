// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_ORGANIZER_ORGANIZER_PANEL_CONTROLLER_H_
#define CHROME_BROWSER_UI_TABS_ORGANIZER_ORGANIZER_PANEL_CONTROLLER_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "chrome/browser/ui/animation/browser_animation_types.h"
#include "chrome/browser/ui/views/tabs/organizer/organizer_panel_host.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_web_ui_controller.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_warmup_level.h"
#include "components/site_engagement/content/site_engagement_service.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class BrowserView;
class BrowserWindowInterface;
class OrganizerPanelHostDelegate;
class OrganizerPanelView;

namespace content {
class WebContents;
}

namespace actions {
class ActionItem;
}  // namespace actions

namespace views {
class View;
}

// LINT.IfChange(OrganizerPanelCloseAction)
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// See tools/metrics/histograms/metadata/tab/enums.xml.
enum class OrganizerPanelCloseAction {
  kNoAction = 0,
  kClosedTab = 1,
  kOpenRecentlyClosed = 2,
  kSwitchToTab = 3,
  kOpenCrossDeviceTab = 4,
  kCreateTabGroup = 5,
  kOpenTabGroup = 6,
  kOpenTabGroupMenu = 7,
  kOpenCrossDevicePromo = 8,
  kMaxValue = kOpenCrossDevicePromo,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/tab/enums.xml:OrganizerPanelCloseAction)

// Manages the Organizer Panel, its animations, its placement in the browser,
// etc.
class OrganizerPanelController : public TopChromeWebUIController::Embedder,
                                 public content::WebContentsObserver {
 public:
  DECLARE_USER_DATA(OrganizerPanelController);

  explicit OrganizerPanelController(BrowserWindowInterface& browser_window,
                                    actions::ActionItem* root_action_item);
  OrganizerPanelController(const OrganizerPanelController&) = delete;
  OrganizerPanelController& operator=(const OrganizerPanelController&) = delete;
  ~OrganizerPanelController() override;

  static OrganizerPanelController* From(BrowserWindowInterface* browser_window);

  bool IsOrganizerPanelVisible() const;

  // Returns whether the organizer panel is currently visible and embedded
  // within the vertical tab strip.
  bool IsOrganizerPanelEmbeddedInVerticalTabStrip() const;

  void SetOrganizerVisible(bool visible, bool immediate = false);

  void SetCloseAction(OrganizerPanelCloseAction action);
  void IncrementNumTabsClosed(uint32_t count = 1);
  // Returns the elapsed time since the panel was opened, or `std::nullopt` if
  // the panel is not currently visible.
  std::optional<base::TimeDelta> GetDisplayedDuration() const;

  OrganizerPanelLocation GetCurrentOrganizerPanelLocation() const;

  using StateChangedCallback =
      base::RepeatingCallback<void(OrganizerPanelController*)>;
  base::CallbackListSubscription RegisterOnStateChanged(
      StateChangedCallback callback);

  // Returns the current WebContents for the organizer panel, if created.
  content::WebContents* web_contents() const { return web_contents_.get(); }

  site_engagement::SiteEngagementService::Helper* site_engagement_helper()
      const {
    return site_engagement_helper_.get();
  }

  // Installs a custom host delegate (for example, in non-Views browser windows
  // such as `WebUIBrowserWindow` that embed the panel WebContents without
  // `BrowserElementsViews`). Passing nullptr restores the default Views
  // `PanelViewManager`. The caller retains ownership of `host_delegate` and
  // must clear it before destruction.
  void SetHostDelegate(OrganizerPanelHostDelegate* host_delegate);

  bool has_pending_show_metric_for_testing() const {
    return pending_show_metric_.has_value();
  }

  // Sets the panel view and returns the old one, if any.
  std::unique_ptr<views::View> SetPanelView(
      base::PassKey<BrowserView>,
      std::unique_ptr<views::View> panel_view);
  std::unique_ptr<views::View> SetPanelViewForTesting(
      std::unique_ptr<views::View> panel_view);

  // Registers / unregisters the active panel view with the controller.
  void RegisterPanelView(OrganizerPanelView* panel_view);
  void UnregisterPanelView(OrganizerPanelView* panel_view);

  // TopChromeWebUIController::Embedder:
  void ShowUI() override;
  void CloseUI() override;
  void ShowContextMenu(gfx::Point point,
                       std::unique_ptr<ui::MenuModel> menu_model) override;
  void HideContextMenu() override;

  // content::WebContentsObserver:
  void PrimaryPageChanged(content::Page& page) override;

 private:
  struct PendingShowMetric {
    base::TimeTicks trigger_time;
    WebUIContentsWarmupLevel warmup_level;
  };

  void AttachEmbedder();
  void RecordTimeToShow(PendingShowMetric pending_show,
                        bool visual_state_updated);

  // Notifies subscribers when the is_visible_ or location state of the
  // Organizer Panel changes.
  void NotifyStateChanged();

  // Update the Organizer Button's Action Item (kActionToggleOrganizerPanel)
  // based on the Organizer Panel's is_visible_ state.
  void UpdateOrganizerActionItem();

  // Records close metrics for the current panel session and resets them.
  void RecordCloseMetrics();

  // Returns the motion required to get into the current target state.
  BrowserAnimationMotion GetTargetMotion() const;

  // Handles vertical tab strip state changes that move or hide the panel.
  void OnVerticalTabStripModeChanged();

  // Returns the active host delegate, falling back to `panel_view_manager_`.
  OrganizerPanelHostDelegate& GetHostDelegate();
  const OrganizerPanelHostDelegate& GetHostDelegate() const;

  // Lazily creates the panel WebContents if needed and attaches it for display.
  content::WebContents* EnsureWebContentsCreated();
  std::optional<WebUIContentsWarmupLevel> UpdatePanelWebContents();
  void UpdatePanelWebContentsAndShowMetric();

  // Controls whether the Organizer Panel is visible.
  bool is_visible_ = false;
  OrganizerPanelCloseAction close_action_ =
      OrganizerPanelCloseAction::kNoAction;
  int num_tabs_closed_ = 0;
  std::optional<base::ElapsedTimer> displayed_timer_;
  std::optional<PendingShowMetric> pending_show_metric_;

  const raw_ref<BrowserWindowInterface> browser_window_;
  const raw_ptr<actions::ActionItem> root_action_item_;

  class PanelViewManager;
  const std::unique_ptr<PanelViewManager> panel_view_manager_;
  raw_ptr<OrganizerPanelHostDelegate> host_delegate_ = nullptr;
  std::vector<base::CallbackListSubscription> tab_strip_subscriptions_;
  base::CallbackListSubscription vertical_tab_strip_animation_subscription_;

  // Callback list for state changes to visibility or location.
  base::RepeatingCallbackList<void(OrganizerPanelController*)>
      on_state_changed_callback_list_;
  ui::ScopedUnownedUserData<OrganizerPanelController> scoped_unowned_user_data_;

  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<site_engagement::SiteEngagementService::Helper>
      site_engagement_helper_;

  base::WeakPtrFactory<OrganizerPanelController> embedder_weak_factory_{this};
  base::WeakPtrFactory<OrganizerPanelController> visual_state_weak_factory_{
      this};
};

#endif  // CHROME_BROWSER_UI_TABS_ORGANIZER_ORGANIZER_PANEL_CONTROLLER_H_
