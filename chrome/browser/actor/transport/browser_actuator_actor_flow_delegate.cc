// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/browser_actuator_actor_flow_delegate.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_flow_delegate.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/glic_conversation_util.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_side_panel_coordinator.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/common/glic_enums.mojom.h"
#include "components/actor/core/task_id.h"
#include "components/tabs/public/tab_interface.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/common/chrome_features.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace actor {
namespace {

struct ActiveTaskTab {
  const raw_ref<ActorTask> task;
  const raw_ref<tabs::TabInterface> tab;
  // Null when the tab is not in a browser window.
  const raw_ptr<BrowserWindowInterface> browser;
};

// Returns the active task, tab, and browser window for `task_id` and
// `tab_handle`, or `std::nullopt` if the task is missing or completed, or the
// tab is in a non-normal browser window. A windowless tab is returned with a
// null `browser`.
std::optional<ActiveTaskTab> GetActiveTaskTab(ActorKeyedService& actor_service,
                                              TaskId task_id,
                                              tabs::TabHandle tab_handle) {
  ActorTask* task = actor_service.GetTask(task_id);
  if (!task || task->IsCompleted()) {
    return std::nullopt;
  }

  tabs::TabInterface* tab = tab_handle.Get();
  if (!tab) {
    return std::nullopt;
  }

  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  if (browser) {
    TabListInterface* tab_list = TabListInterface::From(browser);
    if (browser->GetType() != BrowserWindowInterface::Type::TYPE_NORMAL ||
        browser->IsDeleteScheduled() || !tab_list ||
        tab_list->IsClosingAllTabs()) {
      return std::nullopt;
    }
  }
  return ActiveTaskTab{
      .task = raw_ref(*task), .tab = raw_ref(*tab), .browser = browser};
}

// Returns the profile's GlicKeyedService if `actor_service`'s profile has Glic
// enabled and consented; otherwise null.
glic::GlicKeyedService* GetConsentedGlicService(
    ActorKeyedService& actor_service) {
  Profile* profile = actor_service.GetProfile();
  if (!profile || !glic::GlicEnabling::IsEnabledAndConsentForProfile(profile)) {
    return nullptr;
  }
  return glic::GlicKeyedService::Get(profile);
}

#if !BUILDFLAG(IS_ANDROID)
enum class SidePanelOpenMode {
  // Automated open: skip background tabs, avoid replacing an open panel, and
  // preserve keyboard focus.
  kPassive,
  // User-initiated open: show even if another side panel is currently open and
  // focus the panel.
  kUserInitiated,
};

bool HasActorTaskSidePanelEntry(BrowserWindowInterface& browser) {
  SidePanelRegistry* registry = SidePanelRegistry::From(&browser);
  return registry && registry->GetEntryForKey(
                         SidePanelEntryKey(SidePanelEntryId::kActorTask));
}

// Opens the dedicated actor task side panel if it is registered on
// `active_task_tab.browser`. `active_task_tab.browser` must be non-null.
void ShowActorTaskSidePanel(const ActiveTaskTab& active_task_tab,
                            SidePanelOpenMode open_mode) {
  CHECK(active_task_tab.browser);
  SidePanelUI* side_panel_ui = SidePanelUI::From(active_task_tab.browser);
  if (!HasActorTaskSidePanelEntry(*active_task_tab.browser) || !side_panel_ui) {
    return;
  }
  if (open_mode == SidePanelOpenMode::kPassive) {
    SidePanelRegistry* tab_registry =
        SidePanelRegistry::From(&*active_task_tab.tab);
    if (!active_task_tab.tab->IsActivated() ||
        side_panel_ui->IsSidePanelShowing() ||
        (tab_registry && tab_registry->GetActiveEntry().has_value())) {
      return;
    }
  }
  SidePanelUI::ShowOptions options(SidePanelOpenTrigger::kActorTask);
  options.focus_on_show = (open_mode == SidePanelOpenMode::kUserInitiated);
  side_panel_ui->Show(SidePanelEntryId::kActorTask, options);
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace

BrowserActuatorActorFlowDelegate::BrowserActuatorActorFlowDelegate(
    ActorKeyedService& actor_service)
    : actor_service_(actor_service) {}

BrowserActuatorActorFlowDelegate::~BrowserActuatorActorFlowDelegate() = default;

ActorTaskUiOptions BrowserActuatorActorFlowDelegate::GetUiOptions() const {
#if !BUILDFLAG(IS_ANDROID)
  // The actor task side panel shows these tasks instead of Glic.
  if (base::FeatureList::IsEnabled(features::kActorTaskUi)) {
    return {};
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  // Without the actor task side panel, these tasks fall back to Glic, so Glic's
  // task activity UI, such as the Glic button, tracks them.
  return {.show_in_task_activity_ui = true};
}

void BrowserActuatorActorFlowDelegate::OnTabAddedToTask(
    TaskId task_id,
    tabs::TabHandle tab_handle) {
  std::optional<ActiveTaskTab> active_task_tab =
      GetActiveTaskTab(*actor_service_, task_id, tab_handle);
  if (!active_task_tab.has_value()) {
    return;
  }

#if !BUILDFLAG(IS_ANDROID)
  if (base::FeatureList::IsEnabled(features::kActorTaskUi)) {
    if (!active_task_tab->browser) {
      return;
    }
    // `SidePanelEntryId::kActorTask` is window-scoped. For background tabs, arm
    // the tab to open the panel on first activation instead of popping over an
    // unrelated active tab; for active tabs, show passively without replacing
    // an already-open panel.
    if (!active_task_tab->tab->IsActivated()) {
      if (HasActorTaskSidePanelEntry(*active_task_tab->browser)) {
        ArmBackgroundTab(task_id, *active_task_tab->tab);
      }
    } else {
      armed_tabs_.erase(tab_handle);
      ShowActorTaskSidePanel(*active_task_tab, SidePanelOpenMode::kPassive);
    }
    return;
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  // TODO(crbug.com/587917726): Remove this temporary Glic fallback once the
  // dedicated actor task side panel replaces it.
  std::optional<std::string_view> gemini_conversation_id =
      glic::GetGeminiConversationId(active_task_tab->task->source_info());
  if (!gemini_conversation_id.has_value()) {
    return;
  }

  glic::GlicKeyedService* glic_service =
      GetConsentedGlicService(*actor_service_);
  if (!glic_service) {
    return;
  }

  // Skip invoking Glic if this tab is already bound to the task's conversation
  // and is windowless or has either an active side panel or a detached
  // floating panel, avoiding redundant invocations and duplicate metrics.
  glic::GlicInstance* tab_instance =
      glic_service->GetInstanceForTab(&*active_task_tab->tab);
  if (tab_instance &&
      tab_instance->conversation_id() == *gemini_conversation_id &&
      (!active_task_tab->browser ||
       glic::GlicSidePanelCoordinator::IsGlicSidePanelActive(
           &*active_task_tab->tab) ||
       tab_instance->GetPanelState()->kind ==
           glic::mojom::PanelStateKind::kDetached)) {
    return;
  }

  glic::GlicInvokeOptions invoke_options(
      glic::Target(glic::ConversationId(std::string(*gemini_conversation_id))),
      glic::mojom::InvocationSource::kActorTaskTabAdded);
  invoke_options.target.surface = glic::ExistingTab{
      .tab = active_task_tab->tab->GetHandle(),
      .allow_windowless = true,
  };
  invoke_options.prefer_peek = true;
  invoke_options.focus_on_show = false;
  invoke_options.preserve_active_surface = true;
  glic_service->Invoke(std::move(invoke_options));
}

void BrowserActuatorActorFlowDelegate::OnTaskTakenOver(
    TaskId task_id,
    tabs::TabHandle tab_handle) {
  std::optional<ActiveTaskTab> active_task_tab =
      GetActiveTaskTab(*actor_service_, task_id, tab_handle);
  if (!active_task_tab.has_value() || !active_task_tab->browser) {
    return;
  }

#if !BUILDFLAG(IS_ANDROID)
  if (base::FeatureList::IsEnabled(features::kActorTaskUi)) {
    armed_tabs_.erase(tab_handle);
    // User-initiated takeover explicitly requests the task UI, so show the
    // dedicated actor task side panel even if another side panel is currently
    // open.
    ShowActorTaskSidePanel(*active_task_tab, SidePanelOpenMode::kUserInitiated);
    return;
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  // TODO(crbug.com/587917726): Remove this temporary Glic fallback once the
  // dedicated actor task side panel replaces it.
  if (!glic::GetGeminiConversationId(active_task_tab->task->source_info())
           .has_value()) {
    return;
  }

  if (glic::GlicKeyedService* glic_service =
          GetConsentedGlicService(*actor_service_)) {
    glic_service->ShowUI(active_task_tab->browser,
                         glic::mojom::InvocationSource::kHandoffButton);
  }
}

base::WeakPtr<ActorFlowDelegate>
BrowserActuatorActorFlowDelegate::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

#if !BUILDFLAG(IS_ANDROID)
BrowserActuatorActorFlowDelegate::ArmedTab::ArmedTab() = default;
BrowserActuatorActorFlowDelegate::ArmedTab::ArmedTab(ArmedTab&&) noexcept =
    default;
BrowserActuatorActorFlowDelegate::ArmedTab&
BrowserActuatorActorFlowDelegate::ArmedTab::operator=(ArmedTab&&) noexcept =
    default;
BrowserActuatorActorFlowDelegate::ArmedTab::~ArmedTab() = default;

void BrowserActuatorActorFlowDelegate::ArmBackgroundTab(
    TaskId task_id,
    tabs::TabInterface& tab) {
  const tabs::TabHandle tab_handle = tab.GetHandle();
  ArmedTab armed;
  armed.task_id = task_id;
  armed.did_activate_subscription = tab.RegisterDidActivate(base::BindRepeating(
      &BrowserActuatorActorFlowDelegate::OnArmedTabActivated,
      base::Unretained(this)));
  armed.will_detach_subscription = tab.RegisterWillDetach(base::BindRepeating(
      &BrowserActuatorActorFlowDelegate::OnArmedTabWillDetach,
      base::Unretained(this)));
  armed_tabs_.insert_or_assign(tab_handle, std::move(armed));
}

void BrowserActuatorActorFlowDelegate::OnArmedTabActivated(
    tabs::TabInterface* tab) {
  const tabs::TabHandle tab_handle = tab->GetHandle();
  auto it = armed_tabs_.find(tab_handle);
  if (it == armed_tabs_.end()) {
    return;
  }
  const TaskId task_id = it->second.task_id;
  armed_tabs_.erase(it);
  if (!base::FeatureList::IsEnabled(features::kActorTaskUi)) {
    return;
  }
  std::optional<ActiveTaskTab> active_task_tab =
      GetActiveTaskTab(*actor_service_, task_id, tab_handle);
  if (!active_task_tab.has_value() || !active_task_tab->browser ||
      !active_task_tab->tab->IsActivated()) {
    return;
  }
  ShowActorTaskSidePanel(*active_task_tab, SidePanelOpenMode::kPassive);
}

void BrowserActuatorActorFlowDelegate::OnArmedTabWillDetach(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  if (reason == tabs::TabInterface::DetachReason::kDelete) {
    armed_tabs_.erase(tab->GetHandle());
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace actor
