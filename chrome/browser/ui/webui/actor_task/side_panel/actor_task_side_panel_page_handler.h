// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_ACTOR_TASK_SIDE_PANEL_ACTOR_TASK_SIDE_PANEL_PAGE_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_ACTOR_TASK_SIDE_PANEL_ACTOR_TASK_SIDE_PANEL_PAGE_HANDLER_H_

#include "base/memory/raw_ref.h"
#include "chrome/browser/ui/webui/actor_task/side_panel/actor_task_side_panel.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"

class ActorTaskSidePanelUI;

// Handles requests from the chrome://actor-task-side-panel page.
class ActorTaskSidePanelPageHandler
    : public actor_task_side_panel::mojom::PageHandler {
 public:
  // `actor_task_ui` must be non-null and must outlive this object. It owns
  // this object.
  ActorTaskSidePanelPageHandler(
      mojo::PendingReceiver<actor_task_side_panel::mojom::PageHandler> receiver,
      ActorTaskSidePanelUI* actor_task_ui);
  ActorTaskSidePanelPageHandler(const ActorTaskSidePanelPageHandler&) = delete;
  ActorTaskSidePanelPageHandler& operator=(
      const ActorTaskSidePanelPageHandler&) = delete;
  ~ActorTaskSidePanelPageHandler() override;

  // actor_task_side_panel::mojom::PageHandler:
  void ShowUI() override;
  void CloseUI() override;

 private:
  mojo::Receiver<actor_task_side_panel::mojom::PageHandler> receiver_;
  const raw_ref<ActorTaskSidePanelUI> actor_task_ui_;
};

#endif  // CHROME_BROWSER_UI_WEBUI_ACTOR_TASK_SIDE_PANEL_ACTOR_TASK_SIDE_PANEL_PAGE_HANDLER_H_
