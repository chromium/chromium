// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/actor_internals/actor_internals_ui.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/browser/ui/webui/actor_internals/actor_internals_ui_handler.h"
#include "chrome/browser/ui/webui/actor_task/shared/actor_task_list_handler.h"
#include "chrome/grit/actor_internals_tasks_viewer_resources.h"
#include "chrome/grit/actor_internals_tasks_viewer_resources_map.h"
#include "components/actor/core/actor_features.h"
#include "components/grit/actor_internals_resources.h"
#include "components/grit/actor_internals_resources_map.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/web_ui_data_source.h"
#include "ui/webui/webui_util.h"

bool ActorInternalsUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  return browser_context && actor::ActorKeyedService::Get(browser_context);
}

ActorInternalsUI::ActorInternalsUI(content::WebUI* web_ui)
    : ui::MojoWebUIController(web_ui, true) {
  // Set up the chrome://actor-internals/ source.
  content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
      web_ui->GetWebContents()->GetBrowserContext(),
      chrome::kChromeUIActorInternalsHost);
  webui::SetupWebUIDataSource(source, kActorInternalsResources,
                              IDR_ACTOR_INTERNALS_ACTOR_INTERNALS_HTML);

  if (base::FeatureList::IsEnabled(actor::kActorTaskViewerDebugUI)) {
    source->AddResourcePaths(kActorInternalsTasksViewerResources);
    source->AddResourcePath(
        "tasks-viewer",
        IDR_ACTOR_INTERNALS_TASKS_VIEWER_ACTOR_TASK_VIEWER_HTML);
    source->AddResourcePath(
        "tasks-viewer/",
        IDR_ACTOR_INTERNALS_TASKS_VIEWER_ACTOR_TASK_VIEWER_HTML);
  }
}

WEB_UI_CONTROLLER_TYPE_IMPL(ActorInternalsUI)

ActorInternalsUI::~ActorInternalsUI() = default;

void ActorInternalsUI::BindInterface(
    mojo::PendingReceiver<actor_internals::mojom::PageHandlerFactory>
        receiver) {
  page_factory_receiver_.reset();
  page_factory_receiver_.Bind(std::move(receiver));
}

void ActorInternalsUI::BindInterface(
    mojo::PendingReceiver<actor_task::mojom::TaskListHandlerFactory> receiver) {
  CHECK(base::FeatureList::IsEnabled(actor::kActorTaskViewerDebugUI));
  task_list_factory_receiver_.reset();
  task_list_factory_receiver_.Bind(std::move(receiver));
}

void ActorInternalsUI::CreatePageHandler(
    mojo::PendingRemote<actor_internals::mojom::Page> page,
    mojo::PendingReceiver<actor_internals::mojom::PageHandler> receiver) {
  page_handler_ = std::make_unique<ActorInternalsUIHandler>(
      web_ui()->GetWebContents(), std::move(page), std::move(receiver));
}

void ActorInternalsUI::CreateTaskListHandler(
    mojo::PendingRemote<actor_task::mojom::TaskListClient> client,
    mojo::PendingReceiver<actor_task::mojom::TaskListHandler> handler) {
  actor::ActorKeyedService* service = actor::ActorKeyedService::Get(
      web_ui()->GetWebContents()->GetBrowserContext());
  actor::ActorTaskUiModel* model =
      service ? service->GetActorTaskUiModel() : nullptr;
  if (!model) {
    return;
  }
  task_list_handler_ = std::make_unique<actor_task::ActorTaskListHandler>(
      *model, std::move(client), std::move(handler));
}
