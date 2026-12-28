// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_ACTOR_TASK_SIDE_PANEL_ACTOR_TASK_SIDE_PANEL_TASK_SELECTOR_H_
#define CHROME_BROWSER_UI_WEBUI_ACTOR_TASK_SIDE_PANEL_ACTOR_TASK_SIDE_PANEL_TASK_SELECTOR_H_

#include <optional>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/tab_list/tab_list_interface_observer.h"

namespace content {
class WebContents;
}  // namespace content

// Tracks which `ActorTaskUiModel` task a window-scoped side panel should show
// based on the embedding browser window's active tab, falling back to the most
// recent needs-user, active, or finished task when the active tab has none.
class ActorTaskSidePanelTaskSelector
    : public TabListInterfaceObserver,
      public actor::ActorTaskUiModel::Observer {
 public:
  using OnSelectedTaskChangedCallback = base::RepeatingCallback<void(
      std::optional<actor::ActorTaskUiModel::TaskUiId>)>;

  // `web_contents` and `model` may be null; when non-null they must outlive
  // this object. `on_selected_task_changed` is called immediately with the
  // initial selection and whenever the selected task changes.
  ActorTaskSidePanelTaskSelector(
      content::WebContents* web_contents,
      actor::ActorTaskUiModel* model,
      OnSelectedTaskChangedCallback on_selected_task_changed);
  ActorTaskSidePanelTaskSelector(const ActorTaskSidePanelTaskSelector&) =
      delete;
  ActorTaskSidePanelTaskSelector& operator=(
      const ActorTaskSidePanelTaskSelector&) = delete;
  ~ActorTaskSidePanelTaskSelector() override;

  // TabListInterfaceObserver:
  void OnActiveTabChanged(TabListInterface& tab_list,
                          tabs::TabInterface* tab) override;
  void OnTabListDestroyed(TabListInterface& tab_list) override;

  // actor::ActorTaskUiModel::Observer:
  void OnTaskUpdated(const actor::ActorTaskUiModel::TaskView& task) override;
  void OnTaskRemoved(actor::ActorTaskUiModel::TaskUiId id) override;

 private:
  void UpdateTabListObservation();
  std::optional<actor::ActorTaskUiModel::TaskUiId> ComputeSelectedTaskId();
  void MaybeNotifySelectedTaskChanged();

  const raw_ptr<content::WebContents> web_contents_;
  const raw_ptr<actor::ActorTaskUiModel> model_;
  OnSelectedTaskChangedCallback on_selected_task_changed_;

  base::CallbackListSubscription browser_window_subscription_;
  base::ScopedObservation<TabListInterface, TabListInterfaceObserver>
      tab_list_observation_{this};
  base::ScopedObservation<actor::ActorTaskUiModel,
                          actor::ActorTaskUiModel::Observer>
      model_observation_{this};

  bool has_sent_selection_ = false;
  std::optional<actor::ActorTaskUiModel::TaskUiId> selected_task_id_;
};

#endif  // CHROME_BROWSER_UI_WEBUI_ACTOR_TASK_SIDE_PANEL_ACTOR_TASK_SIDE_PANEL_TASK_SELECTOR_H_
