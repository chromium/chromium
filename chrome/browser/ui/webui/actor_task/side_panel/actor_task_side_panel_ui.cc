// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/actor_task/side_panel/actor_task_side_panel_ui.h"

#include <memory>
#include <utility>

#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/views/side_panel/actor_task/actor_task_side_panel_coordinator.h"
#include "chrome/browser/ui/webui/actor_task/shared/actor_task_list_handler.h"
#include "chrome/browser/ui/webui/actor_task/side_panel/actor_task_side_panel_page_handler.h"
#include "chrome/browser/ui/webui/theme_source.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/actor_task_side_panel_resources.h"
#include "chrome/grit/actor_task_side_panel_resources_map.h"
#include "chrome/grit/generated_resources.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/url_data_source.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/url_constants.h"
#include "ui/webui/webui_util.h"

ActorTaskSidePanelUIConfig::ActorTaskSidePanelUIConfig()
    : DefaultTopChromeWebUIConfig(content::kChromeUIScheme,
                                  chrome::kChromeUIActorTaskSidePanelHost) {}

bool ActorTaskSidePanelUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  return ActorTaskSidePanelCoordinator::IsSupported(
      Profile::FromBrowserContext(browser_context));
}

ActorTaskSidePanelUI::ActorTaskSidePanelUI(content::WebUI* web_ui)
    : TopChromeWebUIController(web_ui) {
  Profile* profile = Profile::FromWebUI(web_ui);
  content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
      profile, chrome::kChromeUIActorTaskSidePanelHost);

  static constexpr webui::LocalizedString kStrings[] = {
      {"close", IDS_CLOSE},
      {"controlPause", IDS_SIDE_PANEL_ACTOR_TASK_CONTROL_PAUSE},
      {"controlResume", IDS_SIDE_PANEL_ACTOR_TASK_CONTROL_RESUME},
      {"controlStop", IDS_SIDE_PANEL_ACTOR_TASK_CONTROL_STOP},
      {"controlTakeOver", IDS_SIDE_PANEL_ACTOR_TASK_CONTROL_TAKE_OVER},
      {"emptyState", IDS_SIDE_PANEL_ACTOR_TASK_EMPTY_STATE},
      {"footerHint", IDS_SIDE_PANEL_ACTOR_TASK_FOOTER_HINT},
      {"promptConfirmApprove",
       IDS_SIDE_PANEL_ACTOR_TASK_PROMPT_CONFIRM_APPROVE},
      {"promptConfirmDecline",
       IDS_SIDE_PANEL_ACTOR_TASK_PROMPT_CONFIRM_DECLINE},
      {"promptConfirmTitle", IDS_SIDE_PANEL_ACTOR_TASK_PROMPT_CONFIRM_TITLE},
      {"promptReplyDismiss", IDS_SIDE_PANEL_ACTOR_TASK_PROMPT_REPLY_DISMISS},
      {"promptReplyPlaceholder",
       IDS_SIDE_PANEL_ACTOR_TASK_PROMPT_REPLY_PLACEHOLDER},
      {"promptReplySend", IDS_SIDE_PANEL_ACTOR_TASK_PROMPT_REPLY_SEND},
      {"promptReplyTitle", IDS_SIDE_PANEL_ACTOR_TASK_PROMPT_REPLY_TITLE},
      {"promptReplyTooLong", IDS_SIDE_PANEL_ACTOR_TASK_PROMPT_REPLY_TOO_LONG},
      {"promptSignInApprove", IDS_SIDE_PANEL_ACTOR_TASK_PROMPT_SIGN_IN_APPROVE},
      {"promptSignInTitle", IDS_SIDE_PANEL_ACTOR_TASK_PROMPT_SIGN_IN_TITLE},
      {"statusCancelled", IDS_SIDE_PANEL_ACTOR_TASK_STATUS_CANCELLED},
      {"statusFailed", IDS_SIDE_PANEL_ACTOR_TASK_STATUS_FAILED},
      {"statusNeedsUser", IDS_SIDE_PANEL_ACTOR_TASK_STATUS_NEEDS_USER},
      {"statusPaused", IDS_SIDE_PANEL_ACTOR_TASK_STATUS_PAUSED},
      {"statusRunning", IDS_SIDE_PANEL_ACTOR_TASK_STATUS_RUNNING},
      {"statusStarting", IDS_SIDE_PANEL_ACTOR_TASK_STATUS_STARTING},
      {"statusSucceeded", IDS_SIDE_PANEL_ACTOR_TASK_STATUS_SUCCEEDED},
      {"statusUserInControl", IDS_SIDE_PANEL_ACTOR_TASK_STATUS_USER_IN_CONTROL},
      {"title", IDS_SIDE_PANEL_ACTOR_TASK_TITLE},
  };
  source->AddLocalizedStrings(kStrings);

  webui::SetupWebUIDataSource(source, kActorTaskSidePanelResources,
                              IDR_ACTOR_TASK_SIDE_PANEL_ACTOR_TASK_HTML);

  content::URLDataSource::Add(profile, std::make_unique<ThemeSource>(profile));
}

ActorTaskSidePanelUI::~ActorTaskSidePanelUI() = default;

WEB_UI_CONTROLLER_TYPE_IMPL(ActorTaskSidePanelUI)

void ActorTaskSidePanelUI::BindInterface(
    mojo::PendingReceiver<actor_task_side_panel::mojom::PageHandlerFactory>
        receiver) {
  page_factory_receiver_.reset();
  page_factory_receiver_.Bind(std::move(receiver));
}

void ActorTaskSidePanelUI::BindInterface(
    mojo::PendingReceiver<actor_task::mojom::TaskListHandlerFactory> receiver) {
  task_list_factory_receiver_.reset();
  task_list_factory_receiver_.Bind(std::move(receiver));
}

actor::ActorTaskUiModel* ActorTaskSidePanelUI::GetActorTaskUiModel() {
  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(Profile::FromWebUI(web_ui()));
  return actor_service ? actor_service->GetActorTaskUiModel() : nullptr;
}

void ActorTaskSidePanelUI::CreatePageHandler(
    mojo::PendingRemote<actor_task_side_panel::mojom::Page> page,
    mojo::PendingReceiver<actor_task_side_panel::mojom::PageHandler> receiver) {
  page_handler_ = std::make_unique<ActorTaskSidePanelPageHandler>(
      std::move(page), std::move(receiver), this, GetActorTaskUiModel());
}

void ActorTaskSidePanelUI::CreateTaskListHandler(
    mojo::PendingRemote<actor_task::mojom::TaskListClient> client,
    mojo::PendingReceiver<actor_task::mojom::TaskListHandler> handler) {
  actor::ActorTaskUiModel* model = GetActorTaskUiModel();
  if (!model) {
    task_list_handler_.reset();
    return;
  }
  task_list_handler_ = std::make_unique<actor_task::ActorTaskListHandler>(
      *model, std::move(client), std::move(handler));
}
