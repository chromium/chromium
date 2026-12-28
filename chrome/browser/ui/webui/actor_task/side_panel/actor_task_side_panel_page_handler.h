// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_ACTOR_TASK_SIDE_PANEL_ACTOR_TASK_SIDE_PANEL_PAGE_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_ACTOR_TASK_SIDE_PANEL_ACTOR_TASK_SIDE_PANEL_PAGE_HANDLER_H_

#include <memory>
#include <optional>

#include "base/memory/raw_ref.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/browser/ui/webui/actor_task/side_panel/actor_task_side_panel.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"

class ActorTaskSidePanelTaskSelector;
class ActorTaskSidePanelUI;

// Handles requests from chrome://actor-task-side-panel and forwards active-tab
// task selection updates from `ActorTaskSidePanelTaskSelector` to the page.
class ActorTaskSidePanelPageHandler
    : public actor_task_side_panel::mojom::PageHandler {
 public:
  // `actor_task_ui` must be non-null and outlive this object. `model` may be
  // null when the actor service is unavailable; when non-null it must outlive
  // this object.
  ActorTaskSidePanelPageHandler(
      mojo::PendingRemote<actor_task_side_panel::mojom::Page> page,
      mojo::PendingReceiver<actor_task_side_panel::mojom::PageHandler> receiver,
      ActorTaskSidePanelUI* actor_task_ui,
      actor::ActorTaskUiModel* model);
  ActorTaskSidePanelPageHandler(const ActorTaskSidePanelPageHandler&) = delete;
  ActorTaskSidePanelPageHandler& operator=(
      const ActorTaskSidePanelPageHandler&) = delete;
  ~ActorTaskSidePanelPageHandler() override;

  // actor_task_side_panel::mojom::PageHandler:
  void ShowUI() override;
  void CloseUI() override;

 private:
  void OnSelectedTaskChanged(
      std::optional<actor::ActorTaskUiModel::TaskUiId> task_id);

  mojo::Remote<actor_task_side_panel::mojom::Page> page_;
  mojo::Receiver<actor_task_side_panel::mojom::PageHandler> receiver_;
  const raw_ref<ActorTaskSidePanelUI> actor_task_ui_;
  std::unique_ptr<ActorTaskSidePanelTaskSelector> task_selector_;
};

#endif  // CHROME_BROWSER_UI_WEBUI_ACTOR_TASK_SIDE_PANEL_ACTOR_TASK_SIDE_PANEL_PAGE_HANDLER_H_
