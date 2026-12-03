// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_ACTOR_TASK_ACTOR_TASK_PAGE_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_ACTOR_TASK_ACTOR_TASK_PAGE_HANDLER_H_

#include "base/memory/raw_ref.h"
#include "chrome/browser/ui/webui/side_panel/actor_task/actor_task.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"

class ActorTaskSidePanelUI;

// Handles requests from the chrome://actor-task-side-panel.top-chrome page.
class ActorTaskPageHandler : public actor_task::mojom::PageHandler {
 public:
  // `actor_task_ui` must be non-null and must outlive this object. It owns
  // this object.
  ActorTaskPageHandler(
      mojo::PendingReceiver<actor_task::mojom::PageHandler> receiver,
      ActorTaskSidePanelUI* actor_task_ui);
  ActorTaskPageHandler(const ActorTaskPageHandler&) = delete;
  ActorTaskPageHandler& operator=(const ActorTaskPageHandler&) = delete;
  ~ActorTaskPageHandler() override;

  // actor_task::mojom::PageHandler:
  void ShowUI() override;

 private:
  mojo::Receiver<actor_task::mojom::PageHandler> receiver_;
  const raw_ref<ActorTaskSidePanelUI> actor_task_ui_;
};

#endif  // CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_ACTOR_TASK_ACTOR_TASK_PAGE_HANDLER_H_
