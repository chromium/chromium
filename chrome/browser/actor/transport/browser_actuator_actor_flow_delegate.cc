// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/browser_actuator_actor_flow_delegate.h"

#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_flow_delegate.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_side_panel_coordinator.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/common/glic_enums.mojom.h"
#include "components/actor/core/task_id.h"
#include "components/actor/core/task_source_info.h"
#include "components/tabs/public/tab_interface.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/feature_list.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/views/side_panel/actor_task/actor_task_side_panel_coordinator.h"
#include "chrome/common/chrome_features.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace actor {
namespace {

// TODO(crbug.com/594377734): Consolidate with glic::GetGeminiConversationId
// once TaskSourceInfo::id is removed.
std::optional<std::string> GetGeminiConversationId(const ActorTask& task) {
  const std::optional<TaskSourceInfo::Conversation>& conversation =
      task.source_info().conversation;
  if (!conversation.has_value()) {
    return std::nullopt;
  }
  CHECK(!conversation->id.empty());
  switch (conversation->provider) {
    case TaskSourceInfo::Conversation::Provider::kGemini:
      return conversation->id;
  }
  NOTREACHED();
}

}  // namespace

BrowserActuatorActorFlowDelegate::BrowserActuatorActorFlowDelegate(
    ActorKeyedService& actor_service)
    : actor_service_(actor_service) {}

BrowserActuatorActorFlowDelegate::~BrowserActuatorActorFlowDelegate() = default;

void BrowserActuatorActorFlowDelegate::OnTabAddedToTask(
    TaskId task_id,
    tabs::TabHandle tab_handle) {
  ActorTask* task = actor_service_->GetTask(task_id);
  if (!task || task->IsCompleted()) {
    return;
  }

  tabs::TabInterface* tab = tab_handle.Get();
  if (!tab) {
    return;
  }

  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  if (!browser ||
      browser->GetType() != BrowserWindowInterface::Type::TYPE_NORMAL) {
    return;
  }

#if !BUILDFLAG(IS_ANDROID)
  if (base::FeatureList::IsEnabled(features::kActorTaskUi)) {
    // `ActorTaskSidePanelCoordinator` is window-scoped, so calling `Show()` for
    // a background tab would pop the panel open over the user's active tab, and
    // calling it while another side panel is open would replace that panel.
    // Guard automated opens here for now while still returning without invoking
    // Glic.
    // TODO(crbug.com/587917726): Explore selective tab-scoped arming so a
    // background tab opens the actor task side panel when the user activates
    // that tab without interrupting the active tab.
    ActorTaskSidePanelCoordinator* coordinator =
        ActorTaskSidePanelCoordinator::From(browser);
    SidePanelUI* side_panel_ui = SidePanelUI::From(browser);
    if (coordinator && tab->IsActivated() && side_panel_ui &&
        !side_panel_ui->IsSidePanelShowing()) {
      // TODO(crbug.com/594733383): `SidePanelCoordinator::PopulateSidePanel()`
      // focuses the side panel on open. Plumb a non-focusing auto-open option
      // through `SidePanelUI::Show()` before enabling `features::kActorTaskUi`.
      coordinator->Show();
    }
    return;
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  // TODO(crbug.com/587917726): Remove this temporary Glic fallback once the
  // dedicated actor task side panel replaces it.
  std::optional<std::string> gemini_conversation_id =
      GetGeminiConversationId(*task);
  if (!gemini_conversation_id.has_value()) {
    return;
  }

  Profile* profile = actor_service_->GetProfile();
  if (!profile || !glic::GlicEnabling::IsEnabledAndConsentForProfile(profile)) {
    return;
  }

  glic::GlicKeyedService* glic_service = glic::GlicKeyedService::Get(profile);
  if (!glic_service) {
    return;
  }

  // Skip invoking Glic if this tab is already bound to the task's conversation
  // with either an active side panel or a detached floating panel, avoiding
  // redundant invocations and duplicate metrics.
  glic::GlicInstance* tab_instance = glic_service->GetInstanceForTab(tab);
  if (tab_instance &&
      tab_instance->conversation_id() == *gemini_conversation_id &&
      (glic::GlicSidePanelCoordinator::IsGlicSidePanelActive(tab) ||
       tab_instance->GetPanelState()->kind ==
           glic::mojom::PanelStateKind::kDetached)) {
    return;
  }

  glic::GlicInvokeOptions invoke_options(
      glic::Target(*tab, glic::ConversationId(*gemini_conversation_id)),
      glic::mojom::InvocationSource::kActorTaskTabAdded);
  invoke_options.prefer_peek = true;
  invoke_options.focus_on_show = false;
  invoke_options.preserve_active_surface = true;
  glic_service->Invoke(std::move(invoke_options));
}

base::WeakPtr<ActorFlowDelegate>
BrowserActuatorActorFlowDelegate::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

}  // namespace actor
