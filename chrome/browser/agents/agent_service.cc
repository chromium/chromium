// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_service.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/containers/map_util.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_permissions_manager.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/origin_gating/origin_gating_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/extensions/api/agent/agent_info.h"
#include "components/origin_gating/core/decision.h"
#include "components/origin_gating/core/decision_attribution.h"
#include "components/origin_gating/core/decision_source.h"
#include "components/origin_gating/core/gateable_event.h"
#include "components/origin_gating/core/gating_decision.h"
#include "components/origin_gating/core/origin_gating_configuration.h"
#include "components/origin_gating/core/origin_gating_registration.h"
#include "components/origin_gating/core/origin_gating_service.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "extensions/browser/image_loader.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_set.h"
#include "extensions/common/manifest_handlers/manifest_url_handlers.h"
#include "extensions/common/manifest_handlers/options_page_info.h"
#include "ui/base/models/image_model.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/agents/agent_pane_host.h"
#include "chrome/browser/agents/agent_pane_manager.h"
#include "chrome/browser/agents/agent_tab_group_coordinator.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace {

enum class AgentCustomPredicate {
  kProfileAlwaysDisallowedOrigins,
  kProfileAlwaysAllowedOrigins,
  kTaskAllowedOrigins,
};

struct TabGatingContext : public origin_gating::GatingDecisionContext {
  explicit TabGatingContext(tabs::TabHandle tab) : tab(tab) {}
  tabs::TabHandle tab;
};

}  // namespace

template <>
const origin_gating::CustomPredicateDomain
    origin_gating::CustomPredicateDomain::kInstance<AgentCustomPredicate>{};

namespace agents {

namespace {

// Matches the 16 dip size used by extension action icons in the toolbar.
constexpr int kAgentIconSizeDip = extension_misc::EXTENSION_ICON_BITTY;

constexpr char kTaskStoppedReason[] = "The task stopped.";
constexpr char kTaskPermissionsChangedReason[] = "Task permissions changed.";
constexpr char kTaskReplacedReason[] = "The task changed.";
constexpr char kConversationEndedReason[] = "The conversation ended.";

// Returns true if `status` ends a conversation and can be unseen by the user.
bool CanBeUnseen(Agent::Conversation::Status status) {
  switch (status) {
    case Agent::Conversation::Status::kOngoing:
    case Agent::Conversation::Status::kNeedsHumanInput:
      return false;
    case Agent::Conversation::Status::kFinished:
    case Agent::Conversation::Status::kFailed:
      return true;
  }
}

// Returns whether `conversation` is unseen given its previous status, last
// activity time, and unseen state. A conversation stays seen only while its
// status and last activity time are unchanged.
bool ComputeUnseen(const Agent::Conversation& conversation,
                   Agent::Conversation::Status previous_status,
                   base::Time previous_activity_time,
                   bool previous_unseen) {
  if (!CanBeUnseen(conversation.status)) {
    return false;
  }
  return previous_unseen || conversation.status != previous_status ||
         conversation.last_activity_time != previous_activity_time;
}

Agent CreateAgent(const extensions::Extension& extension) {
  Agent agent(extension.id());
  agent.title = base::UTF8ToUTF16(extension.short_name());
  // Resolve the website URL in order: agent.homepage_url, then top-level
  // homepage_url, then options_page.
  agent.website_url = extensions::AgentInfo::GetHomepageURL(extension);
  if (!agent.website_url.is_valid()) {
    agent.website_url =
        extensions::ManifestURL::GetManifestHomePageURL(&extension);
  }
  if (!agent.website_url.is_valid()) {
    agent.website_url = extensions::OptionsPageInfo::GetOptionsPage(&extension);
  }
  return agent;
}

// Higher values take precedence when aggregating states across agents.
int TabActivityStatePriority(TabActivityState state) {
  switch (state) {
    case TabActivityState::kIdle:
      return 0;
    case TabActivityState::kDone:
      return 1;
    case TabActivityState::kPausedByAgent:
      return 2;
    case TabActivityState::kReading:
      return 3;
    case TabActivityState::kNeedsHumanInput:
      return 4;
    case TabActivityState::kWorking:
      return 5;
    case TabActivityState::kPausedByUser:
      return 6;
  }
}

TabActivityState ToTabActivityState(Agent::Conversation::Task::TabState state) {
  switch (state) {
    case Agent::Conversation::Task::TabState::kReading:
      return TabActivityState::kReading;
    case Agent::Conversation::Task::TabState::kWorking:
      return TabActivityState::kWorking;
    case Agent::Conversation::Task::TabState::kPaused:
      return TabActivityState::kPausedByAgent;
    case Agent::Conversation::Task::TabState::kNeedsHumanInput:
      return TabActivityState::kNeedsHumanInput;
  }
}

bool IsTabActivityPermitted(const Agent::Conversation::Permissions& permissions,
                            tabs::TabHandle tab,
                            Agent::Conversation::Task::TabState state) {
  if (tab == tabs::TabHandle::Null()) {
    return false;
  }
  switch (state) {
    case Agent::Conversation::Task::TabState::kReading:
    case Agent::Conversation::Task::TabState::kNeedsHumanInput:
      return permissions.allowed_read_tabs.contains(tab) ||
             permissions.allowed_write_tabs.contains(tab);
    case Agent::Conversation::Task::TabState::kWorking:
    case Agent::Conversation::Task::TabState::kPaused:
      return permissions.allowed_write_tabs.contains(tab);
  }
}

TabActivityState ResolveActiveTaskTabState(
    const Agent::Conversation::Task& task,
    tabs::TabHandle tab) {
  if (const Agent::Conversation::Task::TabState* state =
          base::FindOrNull(task.tab_states, tab);
      state && IsTabActivityPermitted(task.permissions, tab, *state)) {
    return ToTabActivityState(*state);
  }
  if (task.permissions.allowed_write_tabs.contains(tab)) {
    return TabActivityState::kWorking;
  }
  return TabActivityState::kIdle;
}

void PruneTaskTabStates(Agent::Conversation::Task& task) {
  base::EraseIf(task.tab_states, [&](const auto& entry) {
    return !IsTabActivityPermitted(task.permissions, entry.first, entry.second);
  });
}

void PruneAllowedOriginSources(Agent::Conversation::Permissions& permissions) {
  base::EraseIf(permissions.allowed_origin_sources, [&](const auto& entry) {
    return !permissions.allowed_origins.contains(entry.first);
  });
}

// Higher values take precedence when an origin appears in multiple sources.
int OriginPermissionSourcePriority(OriginPermissionSource source) {
  switch (source) {
    case OriginPermissionSource::kAgent:
      return 0;
    case OriginPermissionSource::kChrome:
      return 1;
    case OriginPermissionSource::kUser:
      return 2;
    case OriginPermissionSource::kEnterprisePolicy:
      return 3;
  }
}

void MergeAllowedOrigin(
    base::flat_map<url::Origin, OriginPermissionSource>& merged,
    const url::Origin& origin,
    OriginPermissionSource source) {
  if (origin.opaque() || (origin.scheme() != url::kHttpScheme &&
                          origin.scheme() != url::kHttpsScheme)) {
    return;
  }
  auto [it, inserted] = merged.try_emplace(origin, source);
  if (!inserted && OriginPermissionSourcePriority(source) >
                       OriginPermissionSourcePriority(it->second)) {
    it->second = source;
  }
}

void PruneStandaloneTabs(Agent::Conversation& conversation) {
  if (!conversation.active_task) {
    conversation.standalone_tabs.clear();
    return;
  }
  const base::flat_set<tabs::TabHandle>& allowed_write_tabs =
      conversation.active_task->permissions.allowed_write_tabs;
  base::EraseIf(conversation.standalone_tabs, [&](tabs::TabHandle tab) {
    return tab == tabs::TabHandle::Null() || !allowed_write_tabs.contains(tab);
  });
}

// Returns true if `handle` is a live tab in a normal, non-closing window with
// `extension_id`'s legacy tab-scoped `chrome.sidePanel` entry active (kept
// while agents migrate to `chrome.agent` panes). For the active tab, the panel
// must also be showing in `SidePanelUI`. An inactive tab keeps its tab-scoped
// entry active in `SidePanelRegistry` while backgrounded, so navigating the
// side-panel tab still works if the user switches away.
// TODO(crbug.com/595634851): Handle the close animation
// (`IsSidePanelEntryShowing()` and `GetActiveEntry()` stay set until it ends).
bool HasActiveTabScopedSidePanel(const extensions::ExtensionId& extension_id,
                                 tabs::TabHandle handle) {
  tabs::TabInterface* tab = handle.Get();
  if (!tab) {
    return false;
  }
  // TODO(crbug.com/597119501): Handle null browser and side panel objects on
  // Desktop Android instead of CHECKing.
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  CHECK(browser);
  if (browser->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
      browser->IsDeleteScheduled()) {
    return false;
  }
  const SidePanelEntryKey entry_key(SidePanelEntryId::kExtension, extension_id);
  if (tab->IsActivated()) {
    const SidePanelUI* side_panel_ui = SidePanelUI::From(browser);
    CHECK(side_panel_ui);
    if (!side_panel_ui->IsSidePanelEntryShowing(entry_key, /*for_tab=*/true)) {
      return false;
    }
  }
  SidePanelRegistry* registry = SidePanelRegistry::From(tab);
  CHECK(registry);
  std::optional<SidePanelEntry*> active_entry = registry->GetActiveEntry();
  return active_entry.has_value() && (*active_entry)->key() == entry_key;
}

#if !BUILDFLAG(IS_ANDROID)
// Returns true if `handle` is a live tab in a normal, non-closing window bound
// to a user-authorized `chrome.agent` co-browse pane owned by `extension_id`.
// For the active tab, the pane must also currently be displayed (and not
// hiding) in the window's `AgentPaneHost` so a shadowed or closing pane does
// not bypass origin gating. An inactive tab stays bound in `AgentPaneManager`
// while backgrounded, so navigating the co-browsed tab still works if the user
// switches away, unless the pane was shadowed by another side-panel entry
// (`kReplaced`) and has not been shown again since.
bool HasActiveCobrowsePane(const AgentPaneManager* pane_manager,
                           const extensions::ExtensionId& extension_id,
                           tabs::TabHandle handle) {
  if (!pane_manager) {
    return false;
  }
  std::optional<std::string> pane_id =
      pane_manager->GetUserAuthorizedCobrowsePaneId(extension_id, handle);
  if (!pane_id) {
    return false;
  }
  tabs::TabInterface* tab = handle.Get();
  if (!tab) {
    return false;
  }
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  CHECK(browser);
  if (browser->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
      browser->IsDeleteScheduled()) {
    return false;
  }
  const AgentPaneHost* host = AgentPaneHost::From(browser);
  if (!host) {
    return false;
  }
  if (tab->IsActivated()) {
    return host->IsDisplayingPane(*pane_id);
  }
  return !host->IsPaneShadowed(*pane_id);
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace

AgentService::ConversationUpdate::ConversationUpdate() = default;
AgentService::ConversationUpdate::ConversationUpdate(
    const ConversationUpdate&) = default;
AgentService::ConversationUpdate& AgentService::ConversationUpdate::operator=(
    const ConversationUpdate&) = default;
AgentService::ConversationUpdate::ConversationUpdate(ConversationUpdate&&) =
    default;
AgentService::ConversationUpdate& AgentService::ConversationUpdate::operator=(
    ConversationUpdate&&) = default;
AgentService::ConversationUpdate::~ConversationUpdate() = default;

class AgentService::AgentCreatedTabObserver
    : public content::WebContentsObserver {
 public:
  AgentCreatedTabObserver(AgentService* service, tabs::TabInterface* tab)
      : content::WebContentsObserver(tab->GetContents()),
        service_(service),
        tab_handle_(tab->GetHandle()),
        detach_subscription_(tab->RegisterWillDetach(
            base::BindRepeating(&AgentCreatedTabObserver::OnWillDetach,
                                base::Unretained(this)))),
        discard_subscription_(tab->RegisterWillDiscardContents(
            base::BindRepeating(&AgentCreatedTabObserver::OnWillDiscardContents,
                                base::Unretained(this)))) {}

  AgentCreatedTabObserver(const AgentCreatedTabObserver&) = delete;
  AgentCreatedTabObserver& operator=(const AgentCreatedTabObserver&) = delete;
  ~AgentCreatedTabObserver() override = default;

  // content::WebContentsObserver:
  void DidStartNavigation(
      content::NavigationHandle* navigation_handle) override {
    if (!navigation_handle->IsInPrimaryMainFrame() ||
        navigation_handle->IsSameDocument()) {
      return;
    }
    // Clear the agent-created marker on user-initiated browser navigations
    // (e.g. omnibox, bookmarks, history) so the agent cannot silently reclaim
    // write access in a later task after the user browses in the tab.
    // API-initiated navigations (such as BiDi browsingContext.navigate) set
    // PAGE_TRANSITION_FROM_API and keep the marker.
    if (!navigation_handle->IsRendererInitiated() &&
        !(navigation_handle->GetPageTransition() &
          ui::PAGE_TRANSITION_FROM_API)) {
      // Deletes `this`.
      service_->ClearAgentCreatedTab(tab_handle_);
    }
  }

 private:
  void OnWillDetach(tabs::TabInterface* tab,
                    tabs::TabInterface::DetachReason reason) {
    if (reason != tabs::TabInterface::DetachReason::kDelete) {
      return;
    }
    // Deletes `this`.
    service_->ClearAgentCreatedTab(tab_handle_);
  }

  void OnWillDiscardContents(tabs::TabInterface* tab,
                             content::WebContents* old_contents,
                             content::WebContents* new_contents) {
    Observe(new_contents);
  }

  const raw_ptr<AgentService> service_;
  const tabs::TabHandle tab_handle_;
  base::CallbackListSubscription detach_subscription_;
  base::CallbackListSubscription discard_subscription_;
};

AgentService::AgentService(content::BrowserContext* context)
    : context_(context) {
  extensions::ExtensionRegistry* registry =
      extensions::ExtensionRegistry::Get(context_);
#if !BUILDFLAG(IS_ANDROID)
  Profile* profile = Profile::FromBrowserContext(context_);
  tab_group_coordinator_ = std::make_unique<AgentTabGroupCoordinator>(profile);
  pane_manager_ = std::make_unique<AgentPaneManager>(
      profile,
      base::BindRepeating(&AgentService::GetAgent, base::Unretained(this)));
#endif  // !BUILDFLAG(IS_ANDROID)
  registry_observation_.Observe(registry);
  for (const scoped_refptr<const extensions::Extension>& extension :
       registry->enabled_extensions()) {
    if (extensions::AgentInfo::IsAgent(*extension)) {
      AddAgent(*extension);
    }
  }

  if (base::FeatureList::IsEnabled(features::kAgentsOriginGating)) {
    origin_gating::OriginGatingService* origin_gating_service =
        origin_gating::OriginGatingServiceFactory::GetForBrowserContext(
            context_);
    CHECK(origin_gating_service);
    constexpr origin_gating::GateableEventSet kNavigationRequestOnly = {
        origin_gating::GateableEvent::kNavigationRequest};
    // No cache predicates are configured, so one stateless checker is shared
    // across tasks in the profile and always evaluates live task permissions.
    // `base::Unretained(this)` is safe because `origin_gating_registration_`
    // unregisters and destroys the checker in `Shutdown()` and on destruction
    // before `agents_` is cleared or destroyed.
    origin_gating_registration_ =
        origin_gating_service->CreateAndRegisterChecker(
            weak_ptr_factory_.GetWeakPtr(),
            origin_gating::OriginGatingConfiguration(
                {
                    {origin_gating::DecisionSource::kAllowAboutBlank,
                     kNavigationRequestOnly},
                    {origin_gating::DecisionSource::kRequireHttpsOrHttp,
                     kNavigationRequestOnly},
                    {origin_gating::CustomPredicate(
                         base::BindRepeating(
                             &AgentService::
                                 EvaluateProfileAlwaysDisallowedOrigins,
                             base::Unretained(this)),
                         AgentCustomPredicate::kProfileAlwaysDisallowedOrigins),
                     kNavigationRequestOnly},
                    {origin_gating::DecisionSource::kAllowSameOrigin,
                     kNavigationRequestOnly},
                    {origin_gating::CustomPredicate(
                         base::BindRepeating(
                             &AgentService::EvaluateProfileAlwaysAllowedOrigins,
                             base::Unretained(this)),
                         AgentCustomPredicate::kProfileAlwaysAllowedOrigins),
                     kNavigationRequestOnly},
                    {origin_gating::CustomPredicate(
                         base::BindRepeating(
                             &AgentService::EvaluateTaskAllowedOrigins,
                             base::Unretained(this)),
                         AgentCustomPredicate::kTaskAllowedOrigins),
                     kNavigationRequestOnly},
                },
                origin_gating::OriginGatingConfiguration::CacheScope::kOrigin));
  }
}

AgentService::~AgentService() = default;

const Agent* AgentService::GetAgent(
    const extensions::ExtensionId& extension_id) const {
  auto it = std::ranges::find(agents_, extension_id, &Agent::extension_id);
  return it == agents_.end() ? nullptr : &*it;
}

const Agent* AgentService::GetAgentForTabGroup(
    tabs::TabCollectionHandle group_handle) const {
  if (group_handle == tabs::TabCollectionHandle::Null()) {
    return nullptr;
  }
  for (const Agent& agent : agents_) {
    for (const Agent::Conversation& conversation : agent.conversations) {
      if (conversation.tab_group_handle == group_handle) {
        return &agent;
      }
    }
  }
  return nullptr;
}

AgentPermissionsManager* AgentService::GetPermissionsManager(
    const extensions::ExtensionId& extension_id) {
  return base::FindPtrOrNull(permissions_managers_, extension_id);
}

#if !BUILDFLAG(IS_ANDROID)
AgentPaneManager* AgentService::GetPaneManager() {
  return pane_manager_.get();
}

const AgentPaneManager* AgentService::GetPaneManager() const {
  return pane_manager_.get();
}
#endif  // !BUILDFLAG(IS_ANDROID)

bool AgentService::SetConversations(
    const extensions::ExtensionId& extension_id,
    std::vector<Agent::Conversation> conversations) {
  Agent* agent = GetMutableAgent(extension_id);
  if (!agent) {
    return false;
  }
  base::flat_map<std::string_view, const Agent::Conversation*> previous;
  previous.reserve(agent->conversations.size());
  for (const Agent::Conversation& existing : agent->conversations) {
    previous.emplace(existing.id, &existing);
  }
  base::flat_set<std::string> replaced_task_ids;
  for (Agent::Conversation& conversation : conversations) {
    auto it = previous.find(conversation.id);
    const bool preserved_active_task = !conversation.active_task &&
                                       it != previous.end() &&
                                       it->second->active_task;
    if (preserved_active_task) {
      conversation.active_task = it->second->active_task;
    } else if (it != previous.end() && it->second->active_task &&
               conversation.active_task) {
      replaced_task_ids.insert(conversation.id);
    }
    if (conversation.tab_group_handle == tabs::TabCollectionHandle::Null() &&
        it != previous.end()) {
      conversation.tab_group_handle = it->second->tab_group_handle;
    }
    if (preserved_active_task && conversation.standalone_tabs.empty()) {
      conversation.standalone_tabs = it->second->standalone_tabs;
    }
    if (!conversation.active_task && conversation.done_tabs.empty() &&
        it != previous.end()) {
      conversation.done_tabs = it->second->done_tabs;
    } else if (conversation.active_task) {
      conversation.done_tabs.clear();
    }
    if (conversation.active_task) {
      PruneAllowedOriginSources(conversation.active_task->permissions);
      PruneTaskTabStates(*conversation.active_task);
    }
    PruneStandaloneTabs(conversation);
    conversation.unseen =
        it == previous.end()
            ? CanBeUnseen(conversation.status)
            : ComputeUnseen(conversation, it->second->status,
                            it->second->last_activity_time, it->second->unseen);
  }
  if (agent->conversations != conversations) {
    std::vector<Agent::Conversation> previous_conversations =
        std::exchange(agent->conversations, std::move(conversations));
    PrunePausedActuationTabs();
    SyncDoneTabSubscriptions();
#if !BUILDFLAG(IS_ANDROID)
    SyncReplacedConversationsTabGroups(extension_id, previous_conversations,
                                       replaced_task_ids);
    if (pane_manager_) {
      pane_manager_->PruneStaleConversations(extension_id);
      pane_manager_->SyncActiveTaskProtection();
    }
#endif  // !BUILDFLAG(IS_ANDROID)
    if (AgentPermissionsManager* manager =
            GetPermissionsManager(extension_id)) {
      base::flat_set<std::string_view> current_ids;
      current_ids.reserve(agent->conversations.size());
      for (const Agent::Conversation& conversation : agent->conversations) {
        current_ids.insert(conversation.id);
      }
      for (const Agent::Conversation& existing : previous_conversations) {
        if (!current_ids.contains(existing.id)) {
          manager->ReconcileSessions(existing.id, kConversationEndedReason);
        } else if (replaced_task_ids.contains(existing.id)) {
          manager->ReconcileSessions(existing.id, kTaskReplacedReason);
        }
      }
    }
    observers_.Notify(&Observer::OnAgentsChanged);
  }
  return true;
}

bool AgentService::UpdateConversation(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id,
    ConversationUpdate update) {
  Agent::Conversation* conversation =
      GetMutableConversation(extension_id, conversation_id);
  if (!conversation) {
    return false;
  }
  const Agent::Conversation::Status previous_status = conversation->status;
  const base::Time previous_activity_time = conversation->last_activity_time;
  bool changed = false;
  if (update.title && conversation->title != *update.title) {
    conversation->title = std::move(*update.title);
    changed = true;
  }
  if (update.subtitle && conversation->subtitle != *update.subtitle) {
    conversation->subtitle = std::move(*update.subtitle);
    changed = true;
  }
  if (update.status && conversation->status != *update.status) {
    conversation->status = *update.status;
    changed = true;
  }
  if (update.last_activity_time &&
      conversation->last_activity_time != *update.last_activity_time) {
    conversation->last_activity_time = *update.last_activity_time;
    changed = true;
  }
  const bool new_unseen =
      ComputeUnseen(*conversation, previous_status, previous_activity_time,
                    conversation->unseen);
  if (conversation->unseen != new_unseen) {
    conversation->unseen = new_unseen;
    changed = true;
  }
  if (changed) {
    observers_.Notify(&Observer::OnAgentsChanged);
  }
  return true;
}

bool AgentService::MarkConversationsSeen(
    const extensions::ExtensionId& extension_id) {
  Agent* agent = GetMutableAgent(extension_id);
  if (!agent) {
    return false;
  }
  bool changed = false;
  for (Agent::Conversation& conversation : agent->conversations) {
    if (conversation.unseen) {
      conversation.unseen = false;
      changed = true;
    }
  }
  if (changed) {
    observers_.Notify(&Observer::OnAgentsChanged);
  }
  return true;
}

bool AgentService::StartTask(const extensions::ExtensionId& extension_id,
                             std::string_view conversation_id,
                             Agent::Conversation::Task task) {
  Agent::Conversation* conversation =
      GetMutableConversation(extension_id, conversation_id);
  if (!conversation || conversation->active_task) {
    return false;
  }
  task.tab_states.clear();
  PruneAllowedOriginSources(task.permissions);
  conversation->done_tabs.clear();
  conversation->active_task = std::move(task);
  SyncDoneTabSubscriptions();
#if !BUILDFLAG(IS_ANDROID)
  SyncConversationTabGroup(extension_id, conversation_id);
  if (pane_manager_) {
    pane_manager_->SyncActiveTaskProtection();
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  observers_.Notify(&Observer::OnAgentsChanged);
  return true;
}

bool AgentService::UpdateTaskPermissions(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id,
    Agent::Conversation::Permissions permissions) {
  Agent::Conversation* conversation =
      GetMutableConversation(extension_id, conversation_id);
  if (!conversation || !conversation->active_task) {
    return false;
  }
  PruneAllowedOriginSources(permissions);
  if (conversation->active_task->permissions != permissions) {
    conversation->active_task->permissions = std::move(permissions);
    PruneTaskTabStates(*conversation->active_task);
    PruneStandaloneTabs(*conversation);
    PrunePausedActuationTabs();
#if !BUILDFLAG(IS_ANDROID)
    SyncConversationTabGroup(extension_id, conversation_id);
#endif  // !BUILDFLAG(IS_ANDROID)
    if (AgentPermissionsManager* manager =
            GetPermissionsManager(extension_id)) {
      manager->ReconcileSessions(conversation_id,
                                 kTaskPermissionsChangedReason);
    }
    observers_.Notify(&Observer::OnAgentsChanged);
  }
  return true;
}

bool AgentService::GrantTaskOriginPermission(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id,
    const url::Origin& origin,
    OriginPermissionSource granted_by) {
  if (origin.opaque() || (origin.scheme() != url::kHttpScheme &&
                          origin.scheme() != url::kHttpsScheme)) {
    return false;
  }
  const Profile* profile = Profile::FromBrowserContext(context_);
  const PrefService* prefs = profile ? profile->GetPrefs() : nullptr;
  if (!GetAutoApprovePermissions() &&
      prefs::IsOriginAlwaysDisallowed(prefs, origin)) {
    return false;
  }
  Agent::Conversation* conversation =
      GetMutableConversation(extension_id, conversation_id);
  if (!conversation || !conversation->active_task) {
    return false;
  }
  Agent::Conversation::Permissions& permissions =
      conversation->active_task->permissions;
  const bool inserted = permissions.allowed_origins.insert(origin).second;
  bool source_changed = false;
  auto [it, source_inserted] =
      permissions.allowed_origin_sources.try_emplace(origin, granted_by);
  if (source_inserted) {
    source_changed = true;
  } else if (OriginPermissionSourcePriority(granted_by) >
             OriginPermissionSourcePriority(it->second)) {
    it->second = granted_by;
    source_changed = true;
  }
  if (inserted || source_changed) {
    observers_.Notify(&Observer::OnAgentsChanged);
  }
  return true;
}

std::optional<std::vector<AllowedOriginEntry>>
AgentService::GetTaskAllowedOrigins(const extensions::ExtensionId& extension_id,
                                    std::string_view conversation_id) const {
  const Agent::Conversation* conversation =
      GetConversation(extension_id, conversation_id);
  if (!conversation || !conversation->active_task) {
    return std::nullopt;
  }

  const Profile* profile = Profile::FromBrowserContext(context_);
  const PrefService* prefs = profile ? profile->GetPrefs() : nullptr;

  base::flat_set<url::Origin> disallowed_set;
  if (!GetAutoApprovePermissions()) {
    std::vector<url::Origin> disallowed =
        prefs::GetAlwaysDisallowedOrigins(prefs);
    disallowed_set = base::flat_set<url::Origin>(std::move(disallowed));
  }

  base::flat_map<url::Origin, OriginPermissionSource> merged;
  for (const url::Origin& origin : enterprise_policy_allowed_origins_) {
    if (!disallowed_set.contains(origin)) {
      MergeAllowedOrigin(merged, origin,
                         OriginPermissionSource::kEnterprisePolicy);
    }
  }
  // TODO(crbug.com/593046030): Decide before launch whether to scope this list
  // to origins requested by or granted to the task instead of exposing the
  // shared profile-wide always-allowed list across agents.
  for (const url::Origin& origin : prefs::GetAlwaysAllowedOrigins(prefs)) {
    if (!disallowed_set.contains(origin)) {
      MergeAllowedOrigin(merged, origin, OriginPermissionSource::kUser);
    }
  }
  const Agent::Conversation::Permissions& permissions =
      conversation->active_task->permissions;
  for (const url::Origin& origin : permissions.allowed_origins) {
    if (disallowed_set.contains(origin)) {
      continue;
    }
    const OriginPermissionSource* tracked =
        base::FindOrNull(permissions.allowed_origin_sources, origin);
    MergeAllowedOrigin(merged, origin,
                       tracked ? *tracked : OriginPermissionSource::kUser);
  }

  std::vector<AllowedOriginEntry> result;
  result.reserve(merged.size());
  for (const auto& [origin, granted_by] : merged) {
    result.push_back(
        AllowedOriginEntry{.origin = origin, .granted_by = granted_by});
  }
  std::ranges::sort(result, {}, [](const AllowedOriginEntry& entry) {
    return entry.origin.Serialize();
  });
  return result;
}

bool AgentService::StopTask(const extensions::ExtensionId& extension_id,
                            std::string_view conversation_id,
                            base::flat_set<tabs::TabHandle> done_tabs) {
  Agent::Conversation* conversation =
      GetMutableConversation(extension_id, conversation_id);
  if (!conversation || !conversation->active_task) {
    return false;
  }
  const Agent::Conversation::Permissions& permissions =
      conversation->active_task->permissions;
  for (tabs::TabHandle tab : done_tabs) {
    if (tab == tabs::TabHandle::Null() ||
        (!permissions.allowed_read_tabs.contains(tab) &&
         !permissions.allowed_write_tabs.contains(tab))) {
      return false;
    }
  }
  base::flat_set<tabs::TabHandle> persisted_done_tabs;
  for (tabs::TabHandle tab : done_tabs) {
    // Skip tabs the user is already looking at.
    if (tabs::TabInterface* live_tab = tab.Get();
        live_tab && live_tab->IsActivated()) {
      continue;
    }
    persisted_done_tabs.insert(tab);
  }
  conversation->active_task.reset();
  conversation->done_tabs = std::move(persisted_done_tabs);
  PruneStandaloneTabs(*conversation);
  PrunePausedActuationTabs();
  SyncDoneTabSubscriptions();
#if !BUILDFLAG(IS_ANDROID)
  if (tab_group_coordinator_) {
    tab_group_coordinator_->ClearConversationState(extension_id,
                                                   conversation_id);
  }
  if (pane_manager_) {
    pane_manager_->SyncActiveTaskProtection();
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  if (AgentPermissionsManager* manager = GetPermissionsManager(extension_id)) {
    manager->ReconcileSessions(conversation_id, kTaskStoppedReason);
  }
  observers_.Notify(&Observer::OnAgentsChanged);
  return true;
}

bool AgentService::SetTabStates(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id,
    base::flat_map<tabs::TabHandle, Agent::Conversation::Task::TabState>
        tab_states) {
  Agent::Conversation* conversation =
      GetMutableConversation(extension_id, conversation_id);
  if (!conversation || !conversation->active_task) {
    return false;
  }
  for (const auto& [tab, state] : tab_states) {
    if (!IsTabActivityPermitted(conversation->active_task->permissions, tab,
                                state)) {
      return false;
    }
  }
  if (conversation->active_task->tab_states != tab_states) {
    conversation->active_task->tab_states = std::move(tab_states);
    observers_.Notify(&Observer::OnAgentsChanged);
  }
  return true;
}

TabActivityState AgentService::GetTabActivityState(tabs::TabHandle tab) const {
  return GetTabIndicatorInfo(tab).state;
}

TabIndicatorInfo AgentService::GetTabIndicatorInfo(tabs::TabHandle tab) const {
  TabIndicatorInfo info;
  if (tab == tabs::TabHandle::Null()) {
    return info;
  }
  auto populate_agent = [&info](const Agent& agent) {
    info.extension_id = agent.extension_id;
    info.agent_name = agent.title;
    info.agent_icon = agent.icon;
  };
  // User takeover is tab-scoped across all agents and remains active until the
  // user resumes or no active task retains write access to `tab`.
  if (paused_actuation_tabs_.contains(tab)) {
    info.state = TabActivityState::kPausedByUser;
    for (const Agent& agent : agents_) {
      for (const Agent::Conversation& conversation : agent.conversations) {
        if (conversation.active_task &&
            conversation.active_task->permissions.allowed_write_tabs.contains(
                tab)) {
          populate_agent(agent);
          return info;
        }
      }
    }
    return info;
  }
  const Agent* winning_agent = nullptr;
  for (const Agent& agent : agents_) {
    for (const Agent::Conversation& conversation : agent.conversations) {
      TabActivityState candidate = TabActivityState::kIdle;
      if (conversation.active_task) {
        candidate = ResolveActiveTaskTabState(*conversation.active_task, tab);
      } else if (conversation.done_tabs.contains(tab)) {
        candidate = TabActivityState::kDone;
      }
      if (TabActivityStatePriority(candidate) >
          TabActivityStatePriority(info.state)) {
        info.state = candidate;
        winning_agent = &agent;
      }
    }
  }
  if (winning_agent) {
    populate_agent(*winning_agent);
  }
  return info;
}

void AgentService::ClearTabDoneIndicator(tabs::TabHandle tab) {
  if (tab == tabs::TabHandle::Null()) {
    return;
  }
  bool changed = false;
  for (Agent& agent : agents_) {
    for (Agent::Conversation& conversation : agent.conversations) {
      if (conversation.done_tabs.erase(tab) > 0) {
        changed = true;
      }
    }
  }
  if (changed) {
    SyncDoneTabSubscriptions();
    observers_.Notify(&Observer::OnAgentsChanged);
  }
}

bool AgentService::IsTabActuationPaused(tabs::TabHandle tab) const {
  return tab != tabs::TabHandle::Null() && paused_actuation_tabs_.contains(tab);
}

bool AgentService::PauseTabActuation(tabs::TabHandle tab) {
  if (GetTabActivityState(tab) != TabActivityState::kWorking) {
    return false;
  }
  paused_actuation_tabs_.insert(tab);
  // Revoke granted write access across all agents before notifying observers.
  // Snapshot extension IDs and check `weak_this` so re-entrant listeners
  // unloading an extension or shutting down `AgentService` stay safe.
  std::vector<extensions::ExtensionId> extension_ids;
  extension_ids.reserve(permissions_managers_.size());
  for (const auto& [extension_id, manager] : permissions_managers_) {
    extension_ids.push_back(extension_id);
  }
  base::WeakPtr<AgentService> weak_this = weak_ptr_factory_.GetWeakPtr();
  for (const extensions::ExtensionId& extension_id : extension_ids) {
    if (!weak_this) {
      return true;
    }
    if (AgentPermissionsManager* manager =
            base::FindPtrOrNull(permissions_managers_, extension_id)) {
      manager->OnTabActuationPaused(tab);
    }
  }
  if (weak_this) {
    observers_.Notify(&Observer::OnAgentsChanged);
  }
  return true;
}

bool AgentService::ResumeTabActuation(tabs::TabHandle tab) {
  if (GetTabActivityState(tab) != TabActivityState::kPausedByUser) {
    return false;
  }
  paused_actuation_tabs_.erase(tab);
  observers_.Notify(&Observer::OnAgentsChanged);
  return true;
}

bool AgentService::SetShortcuts(const extensions::ExtensionId& extension_id,
                                std::vector<Agent::Shortcut> shortcuts) {
  Agent* agent = GetMutableAgent(extension_id);
  if (!agent) {
    return false;
  }
  if (agent->shortcuts != shortcuts) {
    agent->shortcuts = std::move(shortcuts);
    observers_.Notify(&Observer::OnAgentsChanged);
  }
  return true;
}

bool AgentService::NotifyFlyoutAction(
    const extensions::ExtensionId& extension_id,
    const FlyoutAction& action) {
  Agent* agent = GetMutableAgent(extension_id);
  if (!agent) {
    return false;
  }
  // Only kChatAboutTab carries a tab.
  if (action.tab_id && action.type != FlyoutAction::Type::kChatAboutTab) {
    return false;
  }
  Agent::Conversation* opened_conversation = nullptr;
  switch (action.type) {
    case FlyoutAction::Type::kNewConversation:
    case FlyoutAction::Type::kChatAboutTab:
      // These don't name a conversation or shortcut. Observers forward a
      // non-empty `id` to the agent, so don't let one through unvalidated.
      if (!action.id.empty()) {
        return false;
      }
      break;
    case FlyoutAction::Type::kOpenConversation: {
      auto it = std::ranges::find(agent->conversations, action.id,
                                  &Agent::Conversation::id);
      if (it == agent->conversations.end()) {
        return false;
      }
      opened_conversation = &*it;
      break;
    }
    case FlyoutAction::Type::kOpenShortcut:
      if (!std::ranges::contains(agent->shortcuts, action.id,
                                 &Agent::Shortcut::id)) {
        return false;
      }
      break;
  }
  if (opened_conversation && opened_conversation->unseen) {
    opened_conversation->unseen = false;
    observers_.Notify(&Observer::OnAgentsChanged);
  }
  observers_.Notify(&Observer::OnFlyoutAction, extension_id, action);
  return true;
}

bool AgentService::GetAutoApprovePermissions() const {
  const Profile* profile = Profile::FromBrowserContext(context_);
  const PrefService* pref_service = profile ? profile->GetPrefs() : nullptr;
  return pref_service &&
         pref_service->GetBoolean(prefs::kAgentsAutoApprovePermissions);
}

void AgentService::SetAutoApprovePermissions(bool auto_approve) {
  Profile* profile = Profile::FromBrowserContext(context_);
  if (PrefService* pref_service = profile ? profile->GetPrefs() : nullptr) {
    pref_service->SetBoolean(prefs::kAgentsAutoApprovePermissions,
                             auto_approve);
  }
}

void AgentService::RecordAgentCreatedTab(
    const extensions::ExtensionId& extension_id,
    tabs::TabHandle tab,
    std::string_view conversation_id) {
  if (!GetAgent(extension_id) || tab == tabs::TabHandle::Null()) {
    return;
  }
  agent_created_tabs_[extension_id].insert(tab);
  if (tabs::TabInterface* tab_interface = tab.Get();
      tab_interface && !agent_created_tab_observers_.contains(tab)) {
    agent_created_tab_observers_.emplace(
        tab, std::make_unique<AgentCreatedTabObserver>(this, tab_interface));
  }
  if (conversation_id.empty()) {
    return;
  }
  Agent::Conversation* conversation =
      GetMutableConversation(extension_id, conversation_id);
  if (!conversation || !conversation->active_task) {
    return;
  }
  // TODO(crbug.com/593046030): Restricting where an agent-created tab in
  // `allowed_write_tabs` can navigate (including renderer-initiated
  // navigations) will be covered by origin gating.
  auto& permissions = conversation->active_task->permissions;
  const bool inserted = permissions.allowed_write_tabs.insert(tab).second;
  const bool erased = permissions.allowed_read_tabs.erase(tab) > 0;
  if (inserted) {
#if !BUILDFLAG(IS_ANDROID)
    SyncConversationTabGroup(extension_id, conversation_id);
#endif  // !BUILDFLAG(IS_ANDROID)
  }
  if (inserted || erased) {
    observers_.Notify(&Observer::OnAgentsChanged);
  }
}

bool AgentService::IsTabCreatedByAgent(
    const extensions::ExtensionId& extension_id,
    tabs::TabHandle tab) const {
  if (tab == tabs::TabHandle::Null()) {
    return false;
  }
  const auto* tabs = base::FindOrNull(agent_created_tabs_, extension_id);
  return tabs && tabs->contains(tab);
}

void AgentService::ClearAgentCreatedTabForAgent(
    const extensions::ExtensionId& extension_id,
    tabs::TabHandle tab) {
  if (tab == tabs::TabHandle::Null()) {
    return;
  }
  auto it = agent_created_tabs_.find(extension_id);
  if (it == agent_created_tabs_.end() || it->second.erase(tab) == 0) {
    return;
  }
  if (it->second.empty()) {
    agent_created_tabs_.erase(it);
  }
  PruneAgentCreatedTabObservers();
}

void AgentService::ClearAgentCreatedTab(tabs::TabHandle handle) {
  for (auto& [extension_id, tabs] : agent_created_tabs_) {
    tabs.erase(handle);
  }
  agent_created_tab_observers_.erase(handle);
}

void AgentService::PruneAgentCreatedTabObservers() {
  base::EraseIf(agent_created_tab_observers_, [this](const auto& entry) {
    return std::ranges::none_of(agent_created_tabs_,
                                [&entry](const auto& ext_entry) {
                                  return ext_entry.second.contains(entry.first);
                                });
  });
}

bool AgentService::IsTabInAnyActiveTaskWriteSet(tabs::TabHandle tab) const {
  for (const Agent& agent : agents_) {
    for (const Agent::Conversation& conversation : agent.conversations) {
      if (conversation.active_task &&
          conversation.active_task->permissions.allowed_write_tabs.contains(
              tab)) {
        return true;
      }
    }
  }
  return false;
}

void AgentService::IsNavigationAllowed(
    tabs::TabHandle tab,
    const GURL& source,
    const GURL& destination,
    base::OnceCallback<void(bool)> callback) {
  if (!origin_gating_registration_ || IsTabActuationPaused(tab)) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), false));
    return;
  }
  origin_gating::OriginGatingChecker* checker =
      origin_gating_registration_->service().GetChecker(
          origin_gating_registration_->id());
  CHECK(checker);
  checker->ComputeGatingDecision(
      std::make_unique<TabGatingContext>(tab),
      origin_gating::GateableEvent(origin_gating::NavigationRequestEvent{
          .source = source, .destination = destination}),
      base::BindOnce(
          [](base::WeakPtr<AgentService> service, tabs::TabHandle tab,
             std::unique_ptr<origin_gating::GatingDecisionContext>,
             origin_gating::GatingDecision decision) {
            return decision.is_allowed && service &&
                   !service->IsTabActuationPaused(tab);
          },
          weak_ptr_factory_.GetWeakPtr(), tab)
          .Then(std::move(callback)));
}

void AgentService::SetAgentsForTesting(std::vector<Agent> agents) {
  std::ranges::sort(agents, {}, &Agent::extension_id);
  agents_ = std::move(agents);
  base::EraseIf(permissions_managers_,
                [this](const auto& entry) { return !GetAgent(entry.first); });
  base::EraseIf(agent_created_tabs_,
                [this](const auto& entry) { return !GetAgent(entry.first); });
  PruneAgentCreatedTabObservers();
  for (const Agent& agent : agents_) {
    if (!permissions_managers_.contains(agent.extension_id)) {
      permissions_managers_.emplace(
          agent.extension_id, CreatePermissionsManager(agent.extension_id));
    }
  }
  PrunePausedActuationTabs();
  SyncDoneTabSubscriptions();
#if !BUILDFLAG(IS_ANDROID)
  if (pane_manager_) {
    base::flat_set<extensions::ExtensionId> stale_agent_ids;
    for (const AgentPaneInfo& pane : pane_manager_->GetPanes(PaneFilter())) {
      if (!GetAgent(pane.agent_id)) {
        stale_agent_ids.insert(pane.agent_id);
      }
    }
    for (const extensions::ExtensionId& stale_id : stale_agent_ids) {
      pane_manager_->RemovePanesForAgent(stale_id);
    }
    for (const Agent& agent : agents_) {
      pane_manager_->PruneStaleConversations(agent.extension_id);
    }
    pane_manager_->SyncActiveTaskProtection();
  }
  if (tab_group_coordinator_) {
    tab_group_coordinator_->ClearAllState();
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  for (const auto& [extension_id, manager] : permissions_managers_) {
    manager->ReconcileSessions(std::nullopt, std::nullopt);
  }
  observers_.Notify(&Observer::OnAgentsChanged);
}

void AgentService::SetEnterprisePolicyAllowedOriginsForTesting(
    base::flat_set<url::Origin> origins) {
  enterprise_policy_allowed_origins_ = std::move(origins);
}

void AgentService::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void AgentService::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void AgentService::AddAgent(const extensions::Extension& extension) {
  agents_.insert(std::ranges::lower_bound(agents_, extension.id(), {},
                                          &Agent::extension_id),
                 CreateAgent(extension));
  auto [it, inserted] = permissions_managers_.emplace(
      extension.id(), CreatePermissionsManager(extension.id()));
  CHECK(inserted);

  extensions::ImageLoader::Get(context_)->LoadImageAtEveryScaleFactorAsync(
      &extension, gfx::Size(kAgentIconSizeDip, kAgentIconSizeDip),
      base::BindOnce(&AgentService::OnIconLoaded,
                     weak_ptr_factory_.GetWeakPtr(),
                     base::WrapRefCounted(&extension)));
}

void AgentService::OnIconLoaded(
    scoped_refptr<const extensions::Extension> extension,
    const gfx::Image& image) {
  if (image.IsEmpty()) {
    return;
  }
  if (extensions::ExtensionRegistry::Get(context_)
          ->enabled_extensions()
          .GetByID(extension->id()) != extension.get()) {
    return;
  }
  Agent* agent = GetMutableAgent(extension->id());
  if (!agent) {
    return;
  }
  agent->icon = ui::ImageModel::FromImage(image);
  observers_.Notify(&Observer::OnAgentsChanged);
}

std::unique_ptr<AgentPermissionsManager> AgentService::CreatePermissionsManager(
    const extensions::ExtensionId& extension_id) {
  // `base::Unretained(this)` is safe because `AgentService` owns the manager,
  // and the manager runs both lookups synchronously inside its own methods.
  return std::make_unique<AgentPermissionsManager>(
      base::BindRepeating(&AgentService::GetConversation,
                          base::Unretained(this), extension_id),
      base::BindRepeating(&AgentService::IsTabActuationPaused,
                          base::Unretained(this)));
}

Agent* AgentService::GetMutableAgent(
    const extensions::ExtensionId& extension_id) {
  return const_cast<Agent*>(GetAgent(extension_id));
}

const Agent::Conversation* AgentService::GetConversation(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id) const {
  const Agent* agent = GetAgent(extension_id);
  if (!agent) {
    return nullptr;
  }
  auto it = std::ranges::find(agent->conversations, conversation_id,
                              &Agent::Conversation::id);
  return it == agent->conversations.end() ? nullptr : &*it;
}

Agent::Conversation* AgentService::GetMutableConversation(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id) {
  return const_cast<Agent::Conversation*>(
      GetConversation(extension_id, conversation_id));
}

origin_gating::Decision AgentService::EvaluateProfileAlwaysDisallowedOrigins(
    origin_gating::GatingDecisionContext* context,
    const origin_gating::GateableEvent& event) const {
  // For now, auto-approve (YOLO) mode overrides always-disallowed origins.
  if (GetAutoApprovePermissions()) {
    return origin_gating::Decision::kNoDecision;
  }
  const Profile* profile = Profile::FromBrowserContext(context_);
  const PrefService* prefs = profile ? profile->GetPrefs() : nullptr;
  const url::Origin destination = url::Origin::Create(event.destination());
  if (prefs::IsOriginAlwaysDisallowed(prefs, destination)) {
    return origin_gating::Decision::kBlocked;
  }
  return origin_gating::Decision::kNoDecision;
}

origin_gating::Decision AgentService::EvaluateProfileAlwaysAllowedOrigins(
    origin_gating::GatingDecisionContext* context,
    const origin_gating::GateableEvent& event) const {
  CHECK(context);
  const tabs::TabHandle tab = static_cast<TabGatingContext*>(context)->tab;
  if (!IsTabInAnyActiveTaskWriteSet(tab)) {
    return origin_gating::Decision::kNoDecision;
  }
  const Profile* profile = Profile::FromBrowserContext(context_);
  const PrefService* prefs = profile ? profile->GetPrefs() : nullptr;
  const url::Origin destination = url::Origin::Create(event.destination());
  if (prefs::IsOriginAlwaysAllowed(prefs, destination) ||
      enterprise_policy_allowed_origins_.contains(destination)) {
    return origin_gating::Decision::kAllowed;
  }
  return origin_gating::Decision::kNoDecision;
}

origin_gating::Decision AgentService::EvaluateTaskAllowedOrigins(
    origin_gating::GatingDecisionContext* context,
    const origin_gating::GateableEvent& event) const {
  CHECK(context);
  const tabs::TabHandle tab = static_cast<TabGatingContext*>(context)->tab;
  const url::Origin destination = url::Origin::Create(event.destination());
  for (const Agent& agent : agents_) {
    for (const Agent::Conversation& conversation : agent.conversations) {
      if (!conversation.active_task) {
        continue;
      }
      const Agent::Conversation::Permissions& permissions =
          conversation.active_task->permissions;
      if (!permissions.allowed_write_tabs.contains(tab)) {
        continue;
      }
      if (permissions.allowed_origins.contains(destination) ||
          HasActiveTabScopedSidePanel(agent.extension_id, tab)) {
        return origin_gating::Decision::kAllowed;
      }
#if !BUILDFLAG(IS_ANDROID)
      if (HasActiveCobrowsePane(pane_manager_.get(), agent.extension_id, tab)) {
        return origin_gating::Decision::kAllowed;
      }
#endif  // !BUILDFLAG(IS_ANDROID)
    }
  }
  return origin_gating::Decision::kNoDecision;
}

// TODO(crbug.com/597068760): Prevent agents from clearing a user pause without
// confirmation when auto-approve is enabled (e.g., removing and re-adding the
// tab via `setTaskPermissions()`, or calling `stopTask()` + `startTask()`).
void AgentService::PrunePausedActuationTabs() {
  base::EraseIf(paused_actuation_tabs_, [this](tabs::TabHandle tab) {
    return !IsTabInAnyActiveTaskWriteSet(tab);
  });
}

void AgentService::SyncDoneTabSubscriptions() {
  base::flat_set<tabs::TabHandle> active_done_tabs;
  for (const Agent& agent : agents_) {
    for (const Agent::Conversation& conversation : agent.conversations) {
      for (tabs::TabHandle tab : conversation.done_tabs) {
        if (tab != tabs::TabHandle::Null()) {
          active_done_tabs.insert(tab);
        }
      }
    }
  }
  base::EraseIf(done_tab_subscriptions_, [&](const auto& entry) {
    return !active_done_tabs.contains(entry.first);
  });
  for (tabs::TabHandle tab : active_done_tabs) {
    if (done_tab_subscriptions_.contains(tab)) {
      continue;
    }
    tabs::TabInterface* live_tab = tab.Get();
    if (!live_tab) {
      continue;
    }
    done_tab_subscriptions_.emplace(
        tab, DoneTabSubscriptions{
                 .did_activate = live_tab->RegisterDidActivate(
                     base::BindRepeating(&AgentService::OnDoneTabActivated,
                                         base::Unretained(this), tab)),
                 .will_detach = live_tab->RegisterWillDetach(
                     base::BindRepeating(&AgentService::OnDoneTabWillDetach,
                                         base::Unretained(this), tab)),
             });
  }
}

void AgentService::OnDoneTabActivated(tabs::TabHandle tab,
                                      tabs::TabInterface* tab_ptr) {
  ClearTabDoneIndicator(tab);
}

void AgentService::OnDoneTabWillDetach(
    tabs::TabHandle tab,
    tabs::TabInterface* tab_ptr,
    tabs::TabInterface::DetachReason reason) {
  if (reason == tabs::TabInterface::DetachReason::kDelete) {
    ClearTabDoneIndicator(tab);
  }
}

#if !BUILDFLAG(IS_ANDROID)
void AgentService::SyncConversationTabGroup(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id) {
  if (!tab_group_coordinator_) {
    return;
  }
  const Agent* agent = GetAgent(extension_id);
  const Agent::Conversation* conversation =
      GetConversation(extension_id, conversation_id);
  if (!agent || !conversation || !conversation->active_task) {
    return;
  }

  std::u16string default_title = conversation->title;
  if (default_title.empty()) {
    default_title = conversation->active_task->title;
  }
  if (default_title.empty()) {
    default_title = agent->title;
  }

  base::flat_set<tabs::TabHandle> allowed_write_tabs =
      conversation->active_task->permissions.allowed_write_tabs;
  tabs::TabCollectionHandle group_handle = conversation->tab_group_handle;
  base::flat_set<tabs::TabHandle> standalone_tabs =
      conversation->standalone_tabs;

  const bool changed = tab_group_coordinator_->SyncConversation(
      extension_id, conversation_id, default_title, allowed_write_tabs,
      group_handle, standalone_tabs);
  if (!changed) {
    return;
  }

  Agent::Conversation* updated_conversation =
      GetMutableConversation(extension_id, conversation_id);
  if (!updated_conversation) {
    return;
  }
  updated_conversation->tab_group_handle = group_handle;
  updated_conversation->standalone_tabs = std::move(standalone_tabs);
  PruneStandaloneTabs(*updated_conversation);
}

void AgentService::SyncReplacedConversationsTabGroups(
    const extensions::ExtensionId& extension_id,
    const std::vector<Agent::Conversation>& previous_conversations,
    const base::flat_set<std::string>& replaced_task_ids) {
  if (!tab_group_coordinator_) {
    return;
  }
  const Agent* agent = GetAgent(extension_id);
  if (!agent) {
    return;
  }
  base::flat_set<std::string> incoming_active_ids;
  for (const Agent::Conversation& conversation : agent->conversations) {
    if (conversation.active_task) {
      incoming_active_ids.insert(conversation.id);
    }
  }
  for (const Agent::Conversation& existing : previous_conversations) {
    if (!incoming_active_ids.contains(existing.id) ||
        replaced_task_ids.contains(existing.id)) {
      tab_group_coordinator_->ClearConversationState(extension_id, existing.id);
    }
  }
  for (const std::string& active_id : incoming_active_ids) {
    SyncConversationTabGroup(extension_id, active_id);
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

void AgentService::Shutdown() {
  registry_observation_.Reset();
  weak_ptr_factory_.InvalidateWeakPtrs();
  origin_gating_registration_.reset();
#if !BUILDFLAG(IS_ANDROID)
  pane_manager_.reset();
  tab_group_coordinator_.reset();
#endif  // !BUILDFLAG(IS_ANDROID)
  // Destroying the managers drops their pending `RequestAccess()` replies. The
  // managers go first because their conversation lookup reads `agents_`.
  permissions_managers_.clear();
  agent_created_tab_observers_.clear();
  agent_created_tabs_.clear();
  done_tab_subscriptions_.clear();
  paused_actuation_tabs_.clear();
  enterprise_policy_allowed_origins_.clear();
  agents_.clear();
}

void AgentService::OnExtensionLoaded(content::BrowserContext* browser_context,
                                     const extensions::Extension* extension) {
  if (!extensions::AgentInfo::IsAgent(*extension)) {
    return;
  }
  // If the service is created lazily while ExtensionRegistry is notifying
  // observers of this load, the constructor already added `extension` from
  // `enabled_extensions()`.
  if (GetAgent(extension->id())) {
    return;
  }
  AddAgent(*extension);
  observers_.Notify(&Observer::OnAgentsChanged);
}

void AgentService::OnExtensionUnloaded(
    content::BrowserContext* browser_context,
    const extensions::Extension* extension,
    extensions::UnloadedExtensionReason reason) {
  if (std::erase_if(agents_, [extension](const Agent& agent) {
        return agent.extension_id == extension->id();
      }) > 0) {
    permissions_managers_.erase(extension->id());
    agent_created_tabs_.erase(extension->id());
    PruneAgentCreatedTabObservers();
    PrunePausedActuationTabs();
    SyncDoneTabSubscriptions();
#if !BUILDFLAG(IS_ANDROID)
    if (pane_manager_) {
      pane_manager_->RemovePanesForAgent(extension->id());
    }
    if (tab_group_coordinator_) {
      tab_group_coordinator_->ClearAgentState(extension->id());
    }
#endif  // !BUILDFLAG(IS_ANDROID)
    observers_.Notify(&Observer::OnAgentsChanged);
  }
}

void AgentService::DoesOriginRequireUserConfirmation(
    origin_gating::GatingDecisionContext* context,
    const origin_gating::GateableEvent& event,
    DoesOriginRequireUserConfirmationCallback callback) const {
  std::move(callback).Run(false);
}

void AgentService::EvaluateEnterprisePolicy(
    const GURL& destination,
    EvaluateEnterprisePolicyCallback callback) const {
  NOTREACHED();
}

void AgentService::OnNoVerdict(
    origin_gating::GatingDecisionContext* context,
    const origin_gating::GateableEvent& event,
    bool requires_user_confirmation,
    base::OnceCallback<void(NoVerdictResult)> callback) {
  std::move(callback).Run(
      {.is_allowed = GetAutoApprovePermissions(), .did_prompt_user = false});
}

}  // namespace agents
