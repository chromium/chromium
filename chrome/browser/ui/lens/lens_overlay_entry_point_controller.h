// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_LENS_LENS_OVERLAY_ENTRY_POINT_CONTROLLER_H_
#define CHROME_BROWSER_UI_LENS_LENS_OVERLAY_ENTRY_POINT_CONTROLLER_H_

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_host.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/search_engines/template_url_service.h"
#include "components/search_engines/template_url_service_observer.h"
#include "ui/actions/actions.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view_observer.h"

class BrowserWindowInterface;
class CommandUpdater;

class Profile;

namespace optimization_guide {
class OptimizationGuideDecider;
}  // namespace optimization_guide

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace lens {

// Per-browser-window class responsible for keeping Lens Overlay entry points in
// their correct state. This functionality needs to be separate from
// LensOverlayController, since LensOverlayController exist per tab, while entry
// points are per browser window.
class LensOverlayEntryPointController
    : public TemplateURLServiceObserver,
      public LocationBar::Observer,
      public contextual_tasks::ContextualTasksPanelController::Observer {
 public:
  DECLARE_USER_DATA(LensOverlayEntryPointController);
  static LensOverlayEntryPointController* From(
      BrowserWindowInterface* browser_window_interface);

  // Returns true if the Lens Overlay is enabled at the profile level.
  static bool IsEnabledOnInit(Profile* profile);

  explicit LensOverlayEntryPointController(
      BrowserWindowInterface* browser_window_interface);
  ~LensOverlayEntryPointController() override;

  // This class does nothing if not initialized. IsEnabled returns false.
  void Initialize(BrowserWindowInterface* browser_window_interface,
                  CommandUpdater* command_updater,
                  LocationBar* location_bar);

  // Whether the entry points should be enabled. Enabled means the Lens Overlay
  // functionality is available.
  virtual bool IsEnabled() const;

  // Returns true if the Lens Overlay entrypoints should be hidden. This is
  // different from IsEnabled() as IsEnabled() returns true if the Lens Overlay
  // functionality is available, while AreVisible() returns true if the Lens
  // Overlay functionality is available and the entrypoints should be visible at
  // this current moment in time. Sometimes, entrypoints are hidden ephermally,
  // such as when the Lens Overlay is currently active, so entrypoints do
  // nothing.
  bool AreVisible() const;

  // Updates the enable/disable and visibility state of entry points. If
  // hide_toolbar_entrypoint is true, instead of just disabling the toolbar
  // entrypoint, we will also hide the entrypoint from the user. All other
  // entrypoints will be updated to their correct state.
  void UpdateEntryPointsState(bool hide_toolbar_entrypoint);

  // Returns true if the given URL is eligible for EDU promos present on some
  // entrypoints.
  bool IsUrlEduEligible(const GURL& url) const;

  // Asynchronously refreshes whether the toolbar entrypoint is shown for the
  // active tab's Lens overlay and Lens results. Async because callers invoke
  // this before the overlay and side panel state has settled. No-ops unless
  // `kContextualTasksPinningV2LensToolbarButton` is enabled.
  void ScheduleToolbarEntrypointSessionStateUpdate();

  // Returns true if the Lens overlay is showing on the active tab, or the
  // Contextual Tasks side panel is open on the Lens results page. The toolbar
  // entrypoint is shown ephemerally, and the unpinned Contextual Tasks toolbar
  // button is hidden, while this is the case. Always false unless
  // `kContextualTasksPinningV2LensToolbarButton` is enabled.
  bool IsLensOverlayOrResultsShowing() const;

  // Returns true if the Contextual Tasks side panel is open on the Lens
  // results page for the active tab. The Contextual Tasks toolbar button is
  // not shown as active while this is the case. Always false unless
  // `kContextualTasksPinningV2LensToolbarButton` is enabled.
  bool IsLensResultsShowing() const;

  // The values of `IsLensOverlayOrResultsShowing()` and
  // `IsLensResultsShowing()` the last time the toolbar entrypoint was updated.
  // The live values can change before the pending asynchronous update has run,
  // e.g. while a tab switch is still settling, so callers that follow the
  // toolbar entrypoint should consult these as well.
  bool WasLensOverlayOrResultsShowing() const {
    return lens_overlay_or_results_showing_;
  }
  bool WasLensResultsShowing() const { return lens_results_showing_; }

  // Registers a callback that is run every time the toolbar entrypoint has
  // been updated. Its argument is true if the Lens overlay or the Lens results
  // started or stopped showing since the previous update. Never run unless
  // `kContextualTasksPinningV2LensToolbarButton` is enabled.
  base::CallbackListSubscription RegisterToolbarEntrypointUpdatedCallback(
      base::RepeatingCallback<void(bool)> callback);

  // Invokes the entrypoint action.
  static void InvokeAction(tabs::TabInterface* active_tab,
                           const actions::ActionInvocationContext& context);

  const LocationBar* location_bar() const {
    return location_bar_observation_.GetSource();
  }

 private:
  // Called when the browser window's fullscreen state changes.
  void OnFullscreenStateChanged();

  // TemplateURLServiceObserver:
  void OnTemplateURLServiceChanged() override;
  void OnTemplateURLServiceShuttingDown() override;

  // LocationBar::Observer:
  void OnLocationBarFocusChanged() override;

  // contextual_tasks::ContextualTasksPanelController::Observer:
  // The toolbar entrypoint follows the Contextual Tasks side panel opening,
  // closing, swapping tasks and navigating its results page.
  void OnSurfaceStateChanged(
      contextual_tasks::ContextualTasksPanelHost::SurfaceState state,
      contextual_tasks::ContextualTasksPanelHost::StateChangeReason reason)
      override;
  void OnResultsPageChanged() override;
  void OnControllerDestroyed() override;

  // Called when the active tab of the browser window changes.
  void OnActiveTabChanged(BrowserWindowInterface* browser_window_interface);

  // Shows the toolbar entrypoint ephemerally while the Lens overlay is showing
  // on the active tab, or the Contextual Tasks side panel is open on the Lens
  // results page. Highlights it while the Lens overlay is showing.
  // No-ops unless `kContextualTasksPinningV2LensToolbarButton` is enabled.
  void UpdateToolbarEntrypointSessionState();

  // Returns true if the Lens overlay is covering the active tab, or is about
  // to.
  bool IsOverlayShowing() const;

  // Updates the Lens Overlay page action state.
  void UpdatePageActionState();
  bool ShouldShowPageAction(tabs::TabInterface* active_tab) const;

  // Returns the ActionItem corresponding to our pinnable toolbar entrypoint.
  actions::ActionItem* GetToolbarEntrypoint();

  // Return true if the Lens Overlay is active on the current tab.
  bool IsOverlayActive() const;

  // Observer to check for focus changes.
  base::ScopedObservation<LocationBar, LocationBar::Observer>
      location_bar_observation_{this};

  // Subscription to be notified when the browser window enters fullscreen.
  base::CallbackListSubscription fullscreen_subscription_;

  // Subscription to be notified when the active tab changes. Only set when
  // `kContextualTasksPinningV2LensToolbarButton` is enabled.
  base::CallbackListSubscription active_tab_subscription_;

  // The value of `IsLensOverlayOrResultsShowing()` the last time the toolbar
  // entrypoint was updated.
  bool lens_overlay_or_results_showing_ = false;

  // The value of `IsLensResultsShowing()` the last time the toolbar entrypoint
  // was updated.
  bool lens_results_showing_ = false;

  // Run every time the toolbar entrypoint has been updated.
  base::RepeatingCallbackList<void(bool)> toolbar_entrypoint_updated_callbacks_;

  // Observer to check for changes to the users DSE.
  base::ScopedObservation<TemplateURLService, TemplateURLServiceObserver>
      template_url_service_observation_{this};

  // Observes the Contextual Tasks side panel. Only set when
  // `kContextualTasksPinningV2LensToolbarButton` is enabled.
  base::ScopedObservation<
      contextual_tasks::ContextualTasksPanelController,
      contextual_tasks::ContextualTasksPanelController::Observer>
      panel_controller_observation_{this};

  // Used to change whether the lens entrypoint is enabled in the 3 dot menu.
  // The CommandUpdater is owned by the BrowserWindowInterface, which also owns
  // this, and thus is guaranteed to outlive this.
  raw_ptr<CommandUpdater> command_updater_;

  // Owns this.
  raw_ptr<BrowserWindowInterface> browser_window_interface_;

  PrefChangeRegistrar pref_change_registrar_;

  // Optimization guide decider used for determining EDU action chip
  // eligibility.
  raw_ptr<optimization_guide::OptimizationGuideDecider>
      optimization_guide_decider_{nullptr};

  ui::ScopedUnownedUserData<LensOverlayEntryPointController>
      scoped_unowned_user_data_;

  base::WeakPtrFactory<LensOverlayEntryPointController> weak_ptr_factory_{this};
};

}  // namespace lens

#endif  // CHROME_BROWSER_UI_LENS_LENS_OVERLAY_ENTRY_POINT_CONTROLLER_H_
