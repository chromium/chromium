// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_TAB_MANAGEMENT_TOOL_H_
#define CHROME_BROWSER_ACTOR_TOOLS_TAB_MANAGEMENT_TOOL_H_

#include "base/callback_list.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/actor/tools/tool.h"
#include "chrome/browser/actor/tools/tool_callbacks.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/tab_list/tab_list_interface_observer.h"
#include "components/actor/core/actor_surface_handle.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"

class BrowserWindowInterface;
class TabListInterface;

namespace actor {

class ObservationDelayController;

// A tool to manage the tabs in a browser window, e.g. create, close,
// activate, etc.
class TabManagementTool : public Tool, public TabListInterfaceObserver {
 public:
  enum Action { kCreate, kActivate, kClose };

  // Create constructor
  TabManagementTool(TaskId task_id,
                    ToolDelegate& tool_delegate,
                    int32_t window,
                    ::ui::mojom::WindowOpenDisposition create_disposition);
  // Activate|Close constructor.
  TabManagementTool(TaskId task_id,
                    ToolDelegate& tool_delegate,
                    Action action,
                    tabs::TabHandle target_tab);

  ~TabManagementTool() override;

  // actor::Tool:
  void Validate(DeprecatedToolCallback callback) override;
  mojom::ActionResultPtr TimeOfUseValidation(
      const optimization_guide::proto::AnnotatedPageContent* last_observation)
      override;
  void Invoke(ToolResultCallback callback) override;
  std::string DebugString() const override;
  std::string JournalEvent() const override;
  std::unique_ptr<ObservationDelayController> GetObservationDelayer(
      ObservationDelayController::PageStabilityConfig page_stability_config)
      override;
  void UpdateTaskBeforeInvoke(ActorTask& task,
                              DeprecatedToolCallback callback) const override;
  void UpdateTaskAfterInvoke(ActorTask& task,
                             ToolResult result,
                             ToolResultCallback callback) const override;
  ActorSurfaceHandle GetTargetActorSurface() const override;

  // TabListInterfaceObserver:
  void OnTabAdded(TabListInterface& tab_list,
                  tabs::TabInterface* tab,
                  int index) final;
  void OnActiveTabChanged(TabListInterface& tab_list,
                          tabs::TabInterface* tab) final;
  void OnTabRemoved(TabListInterface& tab_list,
                    tabs::TabInterface* tab,
                    TabRemovedReason removed_reason) final;
  void OnTabCloseCancelled(TabListInterface& tab_list,
                           tabs::TabInterface* tab) final;
  void OnTabListDestroyed(TabListInterface& tab_list) final;

 private:
  bool ShouldCreateOffscreenTab();
  mojom::ActionResultPtr ValidateWindowForCreateTab();

  void CreateTab(TabListInterface* tab_list);
  void ActivateTab(TabListInterface* tab_list);
  void CloseTab(TabListInterface* tab_list);

  void CreateOffscreenTab();
  void OnOffscreenTabCreated(tabs::TabInterface* tab);

  // Called when the browser with `window_id_` has closed.
  void OnBrowserDidClose(BrowserWindowInterface* browser);

  Action action_;

  ToolResultCallback callback_;

  // Used for activate or close action. For the create action, this will be
  // updated to the newly created tab after `Invoke()` is called.
  std::optional<tabs::TabHandle> target_tab_;

  // Tracks an offscreen tab created by `CreateOffscreenTab()` until
  // `UpdateTaskAfterInvoke()` takes ownership of attaching it to the task.
  // If the tool is destroyed before then, the destructor discards the tab.
  mutable std::optional<tabs::TabHandle> unattached_offscreen_tab_;

  // If creating a tab, whether to create in the foreground.
  std::optional<::ui::mojom::WindowOpenDisposition> create_disposition_;

  // If creating a tab, the window in which to create the tab.
  std::optional<int32_t> window_id_;

  // Subscription to the close event for the BrowserWindowInterface
  // corresponding to `window_id_`.
  base::CallbackListSubscription browser_did_close_subscription_;

  base::ScopedObservation<TabListInterface, TabListInterfaceObserver>
      tab_list_observation_{this};

  base::WeakPtrFactory<TabManagementTool> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_TAB_MANAGEMENT_TOOL_H_
