// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_PERMISSION_CONTROLLER_H_
#define CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_PERMISSION_CONTROLLER_H_

#include <memory>
#include <optional>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "build/build_config.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom-forward.h"
#include "components/permissions/permission_request_manager.h"

class BrowserWindowInterface;
class WebUIPermissionChip;

namespace content {
class NavigationHandle;
class WebContents;
}  // namespace content

namespace contextual_tasks {

class ContextualTasksLocationBar;

// Types of permission chips shown in the Contextual Tasks side panel toolbar.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(ContextualTasksPermissionChipType)
enum class ContextualTasksPermissionChipType {
  kPermissionRequest = 0,
  kQuietPermissionRequest = 1,
  kInUseActivityIndicator = 2,
  kBlockedActivityIndicator = 3,
  kSystemBlockedActivityIndicator = 4,
  kMaxValue = kSystemBlockedActivityIndicator,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/contextual_tasks/enums.xml:ContextualTasksPermissionChipType)

// Implements the toolbar mojom interface to control
// the dashboard and permission chip for the contextual tasks side panel.
// Owned by `ContextualTasksSidePanelCoordinator` (one instance per side panel).
class ContextualTasksPermissionController
    : public permissions::PermissionRequestManager::Observer {
 public:
  // `browser_window` may be null in unit tests, in which case no location bar
  // is created.
  explicit ContextualTasksPermissionController(
      BrowserWindowInterface* browser_window);
  ContextualTasksPermissionController(
      const ContextualTasksPermissionController&) = delete;
  ~ContextualTasksPermissionController() override;
  ContextualTasksPermissionController& operator=(
      const ContextualTasksPermissionController&) = delete;

  // Attaches `LocationBarOverrideData` to `web_contents` pointing to this
  // controller's single `ContextualTasksLocationBar`. When `start_inactive` is
  // true, suppresses new permission prompts until `web_contents` becomes
  // active. Passing `nullptr` is a no-op.
  void RegisterWebContents(content::WebContents* web_contents,
                           bool start_inactive = false);

  // Unregisters `web_contents`, removes `LocationBarOverrideData`, and restores
  // permission prompt support when it is detached from the side panel. Passing
  // `nullptr` is a no-op.
  void UnregisterWebContents(content::WebContents* web_contents);

  // Sets the single side panel `WebContents` allowed to hold active media
  // capture, Web Speech sessions, and new permission prompts (`nullptr` when
  // the panel is closed or hidden). Deactivates the previously active
  // `WebContents`, if different, and activates `web_contents`. Calling again
  // with the same `WebContents` is a no-op.
  void SetActiveWebContents(content::WebContents* web_contents);

  // Stops active media capture, aborts Web Speech recognition sessions, resets
  // voice submit authorization, and disables new permission prompts for
  // `web_contents` while preserving any prompt already in progress. Passing
  // `nullptr` is a no-op.
  void DeactivateWebContents(content::WebContents* web_contents);

  // Returns whether `web_contents` is the single side panel `WebContents`
  // currently active and allowed to request media access. Returns false if
  // `web_contents` is `nullptr`.
  bool IsActiveWebContents(const content::WebContents* web_contents) const;

  // Returns whether `web_contents` is visible and active in the side panel
  // permission controller for `browser_window`, and therefore allowed to
  // request media capture or Web Speech microphone access. Returns false if
  // `browser_window`, `web_contents`, or the panel permission controller is
  // `nullptr`.
  static bool IsMediaAccessAllowed(BrowserWindowInterface* browser_window,
                                   content::WebContents* web_contents);

  // Updates the active task `WebContents` for the side panel's location bar,
  // refreshes content setting models, and pushes the updated state to the
  // toolbar WebUI. Passing `nullptr` clears the toolbar.
  void Update(content::WebContents* web_contents);

  // Rotates chip state tokens without detaching the location bar's active
  // `WebContents`, dropping any click IPCs still in flight when the panel
  // closes or is hidden.
  void InvalidateChipTokens();

  // Re-evaluates content setting activity indicators once the side panel
  // becomes visible, catching up on any indicator changes suppressed while the
  // panel was closed.
  void RefreshContentSettingsIcons();

  // permissions::PermissionRequestManager::Observer:
  void OnRequestsFinalized() override;
  void OnPromptRemoved() override;
  void OnNavigation(content::NavigationHandle* navigation_handle) override;
  void OnPermissionRequestManagerDestructed() override;

  virtual toolbar_ui_api::mojom::PermissionDashboardStatePtr GetState() const;

  // Schedules a push of the current dashboard state to the toolbar WebUI.
  //
  // Coalesced: a single logical update (e.g. `PermissionDashboardController`
  // setting an icon, message, theme and visibility in sequence) mutates the
  // chips many times, and each mutation funnels through here. Batching them
  // into one task collapses the burst into a single IPC carrying only the
  // final state.
  void PushStateToWebUI();

  // Chip Interactions (called from Mojo via ContextualTasksUI):
  // `state_token` is the token the WebUI rendered the chip with. The click is
  // dropped if it no longer matches the chip's current token (e.g. the active
  // task changed while the click IPC was in flight).
  virtual void OnChipClicked(
      toolbar_ui_api::mojom::LhsChipIdentifier chip_identifier,
      bool is_mouse_interaction,
      uint32_t state_token);
  virtual void OnChipMousePressed(
      toolbar_ui_api::mojom::LhsChipIdentifier chip_identifier);
  virtual void OnChipPointerEntered(
      toolbar_ui_api::mojom::LhsChipIdentifier chip_identifier);
  virtual void OnChipPointerExited(
      toolbar_ui_api::mojom::LhsChipIdentifier chip_identifier);
  virtual void OnChipExpandAnimationEnded(
      toolbar_ui_api::mojom::LhsChipIdentifier chip_identifier);
  virtual void OnChipCollapseAnimationEnded(
      toolbar_ui_api::mojom::LhsChipIdentifier chip_identifier);

  // Synchronously completes any in-progress chip collapse animations. Called
  // when a new toolbar WebUI observer binds while no observers were listening,
  // because a freshly rendered `<permission-chip>` starts collapsed and will
  // never fire `OnChipCollapseAnimationEnded()` for a collapse that already
  // began in C++.
  virtual void CompletePendingCollapseAnimations();

#if !BUILDFLAG(IS_ANDROID)
  ContextualTasksLocationBar* GetLocationBarForTesting() {
    return location_bar_.get();
  }
#endif

 protected:
  // Resolves the toolbar WebUI and hands it the current state. Does nothing if
  // the side panel is gone.
  virtual void PushStateToWebUINow();

 private:
#if !BUILDFLAG(IS_ANDROID)
  // Returns the chip `chip_identifier` refers to, or null if there is no
  // dashboard (i.e. no location bar).
  WebUIPermissionChip* GetChip(
      toolbar_ui_api::mojom::LhsChipIdentifier chip_identifier);

  // Records `ContextualTasks.PermissionChip.Impression` when a permission chip
  // transitions to visible (or changes its displayed type) in the coalesced
  // dashboard state.
  void RecordChipImpressions();

  std::unique_ptr<ContextualTasksLocationBar> location_bar_;
  std::optional<ContextualTasksPermissionChipType>
      last_visible_request_chip_type_;
  std::optional<ContextualTasksPermissionChipType>
      last_visible_indicator_chip_type_;
#endif

  class CaptureIndicatorObserver;

  // Enables new permission prompts for `web_contents`. Passing `nullptr` is a
  // no-op.
  void ActivateWebContents(content::WebContents* web_contents);

  // Returns whether `web_contents` is currently registered with this
  // controller.
  bool IsRegisteredWebContents(const content::WebContents* web_contents) const;

  // Schedules deactivation when a registered inactive panel `WebContents`
  // (including inner guests) finishes starting media capture.
  void HandleCaptureStarted(content::WebContents* web_contents);

  // Deactivates `web_contents` if it is still registered and inactive when the
  // posted capture-start check runs.
  void DeactivateIfStillInactive(
      base::WeakPtr<content::WebContents> web_contents);

  // Side panel `WebContents` registered with this controller.
  std::vector<base::WeakPtr<content::WebContents>> registered_web_contents_;

  // The single side panel `WebContents` currently allowed to hold active
  // capture and show new prompts, or null when the panel is inactive.
  base::WeakPtr<content::WebContents> active_web_contents_;

  // Whether a `PushStateToWebUINow()` task is already queued.
  bool state_push_pending_ = false;

  base::ScopedObservation<permissions::PermissionRequestManager,
                          permissions::PermissionRequestManager::Observer>
      prm_observation_{this};

  std::unique_ptr<CaptureIndicatorObserver> capture_observer_;

  base::WeakPtrFactory<ContextualTasksPermissionController> weak_factory_{this};
};

}  // namespace contextual_tasks

#endif  // CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_PERMISSION_CONTROLLER_H_
