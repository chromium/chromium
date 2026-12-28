// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_ACTOR_TASK_SIDE_PANEL_ACTOR_TASK_SIDE_PANEL_UI_H_
#define CHROME_BROWSER_UI_WEBUI_ACTOR_TASK_SIDE_PANEL_ACTOR_TASK_SIDE_PANEL_UI_H_

#include <memory>
#include <string_view>

#include "chrome/browser/ui/webui/actor_task/shared/actor_task.mojom.h"
#include "chrome/browser/ui/webui/actor_task/side_panel/actor_task_side_panel.mojom.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_web_ui_controller.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_config.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"

namespace actor {
class ActorTaskUiModel;
}  // namespace actor

namespace actor_task {
class ActorTaskListHandler;
}  // namespace actor_task

class ActorTaskSidePanelPageHandler;
class ActorTaskSidePanelUI;

class ActorTaskSidePanelUIConfig
    : public DefaultTopChromeWebUIConfig<ActorTaskSidePanelUI> {
 public:
  ActorTaskSidePanelUIConfig();

  // DefaultTopChromeWebUIConfig:
  bool IsWebUIEnabled(content::BrowserContext* browser_context) override;
};

// WebUI controller for chrome://actor-task-side-panel, the actor
// task side panel.
class ActorTaskSidePanelUI
    : public TopChromeWebUIController,
      public actor_task_side_panel::mojom::PageHandlerFactory,
      public actor_task::mojom::TaskListHandlerFactory {
 public:
  explicit ActorTaskSidePanelUI(content::WebUI* web_ui);
  ActorTaskSidePanelUI(const ActorTaskSidePanelUI&) = delete;
  ActorTaskSidePanelUI& operator=(const ActorTaskSidePanelUI&) = delete;
  ~ActorTaskSidePanelUI() override;

  void BindInterface(
      mojo::PendingReceiver<actor_task_side_panel::mojom::PageHandlerFactory>
          receiver);
  void BindInterface(
      mojo::PendingReceiver<actor_task::mojom::TaskListHandlerFactory>
          receiver);

  static constexpr std::string_view GetWebUIName() {
    return "ActorTaskSidePanel";
  }

 private:
  actor::ActorTaskUiModel* GetActorTaskUiModel();

  // actor_task_side_panel::mojom::PageHandlerFactory:
  void CreatePageHandler(
      mojo::PendingRemote<actor_task_side_panel::mojom::Page> page,
      mojo::PendingReceiver<actor_task_side_panel::mojom::PageHandler> receiver)
      override;

  // actor_task::mojom::TaskListHandlerFactory:
  void CreateTaskListHandler(
      mojo::PendingRemote<actor_task::mojom::TaskListClient> client,
      mojo::PendingReceiver<actor_task::mojom::TaskListHandler> handler)
      override;

  std::unique_ptr<ActorTaskSidePanelPageHandler> page_handler_;
  mojo::Receiver<actor_task_side_panel::mojom::PageHandlerFactory>
      page_factory_receiver_{this};

  std::unique_ptr<actor_task::ActorTaskListHandler> task_list_handler_;
  mojo::Receiver<actor_task::mojom::TaskListHandlerFactory>
      task_list_factory_receiver_{this};

  WEB_UI_CONTROLLER_TYPE_DECL();
};

#endif  // CHROME_BROWSER_UI_WEBUI_ACTOR_TASK_SIDE_PANEL_ACTOR_TASK_SIDE_PANEL_UI_H_
