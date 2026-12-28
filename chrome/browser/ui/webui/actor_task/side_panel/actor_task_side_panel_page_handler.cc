// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/actor_task/side_panel/actor_task_side_panel_page_handler.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/browser/ui/webui/actor_task/side_panel/actor_task_side_panel_task_selector.h"
#include "chrome/browser/ui/webui/actor_task/side_panel/actor_task_side_panel_ui.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_web_ui_controller.h"
#include "content/public/browser/web_ui.h"

ActorTaskSidePanelPageHandler::ActorTaskSidePanelPageHandler(
    mojo::PendingRemote<actor_task_side_panel::mojom::Page> page,
    mojo::PendingReceiver<actor_task_side_panel::mojom::PageHandler> receiver,
    ActorTaskSidePanelUI* actor_task_ui,
    actor::ActorTaskUiModel* model)
    : page_(std::move(page)),
      receiver_(this, std::move(receiver)),
      actor_task_ui_(CHECK_DEREF(actor_task_ui)) {
  task_selector_ = std::make_unique<ActorTaskSidePanelTaskSelector>(
      actor_task_ui_->web_ui()->GetWebContents(), model,
      base::BindRepeating(
          &ActorTaskSidePanelPageHandler::OnSelectedTaskChanged,
          base::Unretained(this)));
}

ActorTaskSidePanelPageHandler::~ActorTaskSidePanelPageHandler() = default;

void ActorTaskSidePanelPageHandler::ShowUI() {
  base::WeakPtr<TopChromeWebUIController::Embedder> embedder =
      actor_task_ui_->embedder();
  if (embedder) {
    embedder->ShowUI();
  }
}

void ActorTaskSidePanelPageHandler::CloseUI() {
  base::WeakPtr<TopChromeWebUIController::Embedder> embedder =
      actor_task_ui_->embedder();
  if (embedder) {
    embedder->CloseUI();
  }
}

void ActorTaskSidePanelPageHandler::OnSelectedTaskChanged(
    std::optional<actor::ActorTaskUiModel::TaskUiId> task_id) {
  page_->OnSelectedTaskChanged(
      task_id ? std::optional<int32_t>(task_id->value()) : std::nullopt);
}
