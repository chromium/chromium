// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/actor_task/side_panel/actor_task_side_panel_page_handler.h"

#include <utility>

#include "base/check_deref.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/webui/actor_task/side_panel/actor_task_side_panel_ui.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_web_ui_controller.h"

ActorTaskSidePanelPageHandler::ActorTaskSidePanelPageHandler(
    mojo::PendingReceiver<actor_task_side_panel::mojom::PageHandler> receiver,
    ActorTaskSidePanelUI* actor_task_ui)
    : receiver_(this, std::move(receiver)),
      actor_task_ui_(CHECK_DEREF(actor_task_ui)) {}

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
