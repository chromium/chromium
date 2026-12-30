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
#include "base/containers/lru_cache.h"
#include "base/containers/map_util.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/one_shot_event.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_navigation_review.h"
#include "chrome/browser/agents/agent_notification_manager.h"
#include "chrome/browser/agents/agent_permissions_manager.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_task_permission_request.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/extensions/api/agent/agent_info.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/image_loader.h"
#include "extensions/browser/uninstall_reason.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_set.h"
#include "extensions/common/manifest_handlers/options_page_info.h"
#include "ui/base/models/image_model.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/agents/agent_headless_tab_manager.h"
#include "chrome/browser/agents/agent_pane_host.h"
#include "chrome/browser/agents/agent_pane_manager.h"
#include "chrome/browser/ui/browser_window/public/browser_collection.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/views/agents/agent_task_permission_dialog.h"
#include "components/constrained_window/constrained_window_views.h"
#include "ui/base/base_window.h"
#include "ui/base/models/dialog_model.h"
#include "ui/views/widget/widget.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace agents {

namespace {

// Matches the 16 dip size used by extension action icons in the toolbar.
constexpr int kAgentIconSizeDip = extension_misc::EXTENSION_ICON_BITTY;

// Safety timeout for an agent's self-critic response before failing closed.
constexpr base::TimeDelta kNavigationReviewTimeout = base::Seconds(30);

// PROTOTYPE ONLY -- SECURITY REVIEW REQUIRED BEFORE ANY FEATURE FLAG FLIP:
// Per-extension dictionary key stored in `extensions::ExtensionPrefs` holding
// an agent's own always-allowed and always-disallowed HTTP(S) origin lists
// (automatically deleted by `ExtensionPrefs` on uninstall).
constexpr char kPerAgentOriginSettingsPref[] = "agent_origin_settings";
constexpr char kPerAgentAlwaysAllowedKey[] = "always_allowed_origins";
constexpr char kPerAgentAlwaysDisallowedKey[] = "always_disallowed_origins";

std::vector<url::Origin> ReadOriginListValue(const base::ListValue& list) {
  std::vector<url::Origin> origins;
  base::flat_set<url::Origin> seen;
  for (const base::Value& value : list) {
    if (!value.is_string()) {
      continue;
    }
    url::Origin origin = url::Origin::Create(GURL(value.GetString()));
    if (prefs::IsValidHttpOrHttpsOrigin(origin) && seen.insert(origin).second) {
      origins.push_back(std::move(origin));
    }
  }
  return origins;
}

bool ValidateAndDeduplicateOrigins(const std::vector<url::Origin>& input,
                                   std::vector<url::Origin>& out) {
  out.clear();
  base::flat_set<url::Origin> seen;
  for (const url::Origin& origin : input) {
    if (!prefs::IsValidHttpOrHttpsOrigin(origin)) {
      return false;
    }
    if (seen.insert(origin).second) {
      if (out.size() >= kMaxPerAgentOriginListSize) {
        return false;
      }
      out.push_back(origin);
    }
  }
  return true;
}

base::ListValue SerializeOrigins(const std::vector<url::Origin>& origins) {
  base::ListValue list;
  for (const url::Origin& origin : origins) {
    list.Append(origin.Serialize());
  }
  return list;
}

AgentOriginSettings ReadPerAgentOriginSettings(
    const extensions::ExtensionPrefs* ext_prefs,
    const extensions::ExtensionId& extension_id) {
  AgentOriginSettings settings;
  if (!ext_prefs || extension_id.empty()) {
    return settings;
  }
  const base::DictValue* entry =
      ext_prefs->ReadPrefAsDict(extension_id, kPerAgentOriginSettingsPref);
  if (!entry) {
    return settings;
  }
  if (const base::ListValue* disallowed_list =
          entry->FindList(kPerAgentAlwaysDisallowedKey)) {
    settings.always_disallowed_origins = ReadOriginListValue(*disallowed_list);
  }
  base::flat_set<url::Origin> disallowed_set(
      settings.always_disallowed_origins.begin(),
      settings.always_disallowed_origins.end());
  if (const base::ListValue* allowed_list =
          entry->FindList(kPerAgentAlwaysAllowedKey)) {
    for (url::Origin& origin : ReadOriginListValue(*allowed_list)) {
      if (!disallowed_set.contains(origin)) {
        settings.always_allowed_origins.push_back(std::move(origin));
      }
    }
  }
  return settings;
}

bool WritePerAgentOriginSettings(
    extensions::ExtensionPrefs* ext_prefs,
    const extensions::ExtensionId& extension_id,
    const std::optional<std::vector<url::Origin>>& always_allowed,
    const std::optional<std::vector<url::Origin>>& always_disallowed) {
  if (!ext_prefs || extension_id.empty()) {
    return false;
  }
  AgentOriginSettings existing =
      ReadPerAgentOriginSettings(ext_prefs, extension_id);

  std::vector<url::Origin> next_disallowed;
  if (always_disallowed.has_value()) {
    if (!ValidateAndDeduplicateOrigins(*always_disallowed, next_disallowed)) {
      return false;
    }
  } else {
    next_disallowed = std::move(existing.always_disallowed_origins);
  }

  std::vector<url::Origin> candidate_allowed;
  if (always_allowed.has_value()) {
    if (!ValidateAndDeduplicateOrigins(*always_allowed, candidate_allowed)) {
      return false;
    }
  } else {
    candidate_allowed = std::move(existing.always_allowed_origins);
  }

  // Disallow always takes precedence over allow within the agent's settings.
  base::flat_set<url::Origin> disallowed_set(next_disallowed.begin(),
                                             next_disallowed.end());
  std::vector<url::Origin> next_allowed;
  next_allowed.reserve(candidate_allowed.size());
  for (url::Origin& origin : candidate_allowed) {
    if (!disallowed_set.contains(origin)) {
      next_allowed.push_back(std::move(origin));
    }
  }

  if (next_allowed.empty() && next_disallowed.empty()) {
    ext_prefs->UpdateExtensionPref(extension_id, kPerAgentOriginSettingsPref,
                                   std::nullopt);
    return true;
  }

  base::DictValue entry;
  if (!next_allowed.empty()) {
    entry.Set(kPerAgentAlwaysAllowedKey, SerializeOrigins(next_allowed));
  }
  if (!next_disallowed.empty()) {
    entry.Set(kPerAgentAlwaysDisallowedKey, SerializeOrigins(next_disallowed));
  }
  ext_prefs->UpdateExtensionPref(extension_id, kPerAgentOriginSettingsPref,
                                 base::Value(std::move(entry)));
  return true;
}

bool IsOriginAlwaysAllowedForAgent(const extensions::ExtensionPrefs* ext_prefs,
                                   const extensions::ExtensionId& extension_id,
                                   const url::Origin& origin) {
  if (!prefs::IsValidHttpOrHttpsOrigin(origin)) {
    return false;
  }
  return std::ranges::contains(
      ReadPerAgentOriginSettings(ext_prefs, extension_id)
          .always_allowed_origins,
      origin);
}

bool IsOriginAlwaysDisallowedForAgent(
    const extensions::ExtensionPrefs* ext_prefs,
    const extensions::ExtensionId& extension_id,
    const url::Origin& origin) {
  if (!prefs::IsValidHttpOrHttpsOrigin(origin)) {
    return false;
  }
  return std::ranges::contains(
      ReadPerAgentOriginSettings(ext_prefs, extension_id)
          .always_disallowed_origins,
      origin);
}

bool HasTrustedTaskOriginAllow(
    const Agent::Conversation::Permissions& permissions,
    const url::Origin& dest_origin) {
  if (!permissions.allowed_origins.contains(dest_origin)) {
    return false;
  }
  const OriginPermissionSource* tracked =
      base::FindOrNull(permissions.allowed_origin_sources, dest_origin);
  return !tracked || *tracked != OriginPermissionSource::kAgent;
}

// Posts a navigation review decision asynchronously on the current sequence so
// callers (e.g. `AgentNavigationThrottle`) never re-enter navigation or
// `AgentService` state machines synchronously.
void PostNavigationReviewDecision(base::OnceCallback<void(bool)> callback,
                                  bool allowed) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), allowed));
}

// PROTOTYPE ONLY -- SECURITY REVIEW REQUIRED BEFORE ANY FEATURE FLAG FLIP:
// Default Chrome navigation policy stub invoked before forwarding a
// writeable-tab navigation to the agent self-critic. While this returns
// `kAllow`, an agent with a self-critic listener can self-approve unlisted
// HTTP(S) destinations (still evaluated after this Chrome policy hook on every
// navigation).
//
// TODO(crbug.com/593046030): Permissions team stub -- evaluate Chrome's
// navigation policy here and reply with `kAllow`, `kDeny`, or `kPrompt`
// (triggering Chrome's permission banner).
void EvaluateDefaultChromeNavigationPolicy(
    const NavigationReviewRequest& request,
    base::OnceCallback<void(NavigationReviewDecision)> callback) {
  std::move(callback).Run(NavigationReviewDecision::kAllow);
}

#if !BUILDFLAG(IS_ANDROID)
BrowserWindowInterface* GetActiveBrowserForProfile(Profile* profile) {
  ProfileBrowserCollection* collection =
      ProfileBrowserCollection::GetForProfile(profile);
  if (!collection) {
    return nullptr;
  }
  BrowserWindowInterface* result = nullptr;
  collection->ForEach(
      [&](BrowserWindowInterface* browser) {
        if (browser->GetType() == BrowserWindowInterface::TYPE_NORMAL &&
            !browser->IsDeleteScheduled()) {
          result = browser;
          return false;
        }
        return true;
      },
      BrowserCollection::Order::kActivation);
  return result;
}
#endif  // !BUILDFLAG(IS_ANDROID)

constexpr char kTaskStoppedReason[] = "The task stopped.";
constexpr char kTaskPermissionsChangedReason[] = "Task permissions changed.";
constexpr char kTaskReplacedReason[] = "The task changed.";
constexpr char kConversationEndedReason[] = "The conversation ended.";
constexpr char kTabClosedReason[] = "The tab was closed.";
#if !BUILDFLAG(IS_ANDROID)
constexpr char kTabAdoptedAsHeadlessReason[] =
    "The tab moved to a background headless tab.";
#endif  // !BUILDFLAG(IS_ANDROID)

Agent::Conversation::Task::TabState ToTaskTabState(AgentTabStateRequest state) {
  switch (state) {
    case AgentTabStateRequest::kReading:
      return Agent::Conversation::Task::TabState::kReading;
    case AgentTabStateRequest::kWorking:
      return Agent::Conversation::Task::TabState::kWorking;
    case AgentTabStateRequest::kPaused:
      return Agent::Conversation::Task::TabState::kPaused;
    case AgentTabStateRequest::kNeedsAttention:
      return Agent::Conversation::Task::TabState::kNeedsHumanInput;
    case AgentTabStateRequest::kIdle:
    case AgentTabStateRequest::kDone:
      NOTREACHED();
  }
  NOTREACHED();
}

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
  // Resolve the website URL in order: agent.homepage_url, then options_page.
  // Don't use the top-level homepage_url: panes can show this website, but any
  // extension can have a homepage, and it may not even belong to its developer
  // (for example, a page on a code hosting site).
  agent.website_url = extensions::AgentInfo::GetHomepageURL(extension);
  if (!agent.website_url.is_valid()) {
    agent.website_url = extensions::OptionsPageInfo::GetOptionsPage(&extension);
  }
  agent.flyout_url = extensions::AgentInfo::GetDefaultFlyoutURL(extension);
  return agent;
}

// Higher values take precedence when aggregating states across agents.
int TabActivityStatePriority(TabActivityState state) {
  switch (state) {
    case TabActivityState::kIdle:
      return 0;
    case TabActivityState::kDone:
      return 1;
    case TabActivityState::kReading:
      return 2;
    case TabActivityState::kPausedByAgent:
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
  base::EraseIf(task.input_unlocked_tabs, [&](tabs::TabHandle tab) {
    return !task.permissions.allowed_write_tabs.contains(tab);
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

AgentOriginSettings::AgentOriginSettings() = default;
AgentOriginSettings::AgentOriginSettings(const AgentOriginSettings&) = default;
AgentOriginSettings& AgentOriginSettings::operator=(
    const AgentOriginSettings&) = default;
AgentOriginSettings::AgentOriginSettings(AgentOriginSettings&&) noexcept =
    default;
AgentOriginSettings& AgentOriginSettings::operator=(
    AgentOriginSettings&&) noexcept = default;
AgentOriginSettings::~AgentOriginSettings() = default;

TaskPermissionsSnapshot::TaskPermissionsSnapshot() = default;
TaskPermissionsSnapshot::TaskPermissionsSnapshot(
    const TaskPermissionsSnapshot&) = default;
TaskPermissionsSnapshot& TaskPermissionsSnapshot::operator=(
    const TaskPermissionsSnapshot&) = default;
TaskPermissionsSnapshot::TaskPermissionsSnapshot(
    TaskPermissionsSnapshot&&) noexcept = default;
TaskPermissionsSnapshot& TaskPermissionsSnapshot::operator=(
    TaskPermissionsSnapshot&&) noexcept = default;
TaskPermissionsSnapshot::~TaskPermissionsSnapshot() = default;

ActiveTaskInfo::ActiveTaskInfo() = default;
ActiveTaskInfo::ActiveTaskInfo(const ActiveTaskInfo&) = default;
ActiveTaskInfo& ActiveTaskInfo::operator=(const ActiveTaskInfo&) = default;
ActiveTaskInfo::ActiveTaskInfo(ActiveTaskInfo&&) noexcept = default;
ActiveTaskInfo& ActiveTaskInfo::operator=(ActiveTaskInfo&&) noexcept = default;
ActiveTaskInfo::~ActiveTaskInfo() = default;

TaskPermissionsChangeEvent::TaskPermissionsChangeEvent() = default;
TaskPermissionsChangeEvent::TaskPermissionsChangeEvent(
    const TaskPermissionsChangeEvent&) = default;
TaskPermissionsChangeEvent& TaskPermissionsChangeEvent::operator=(
    const TaskPermissionsChangeEvent&) = default;
TaskPermissionsChangeEvent::TaskPermissionsChangeEvent(
    TaskPermissionsChangeEvent&&) noexcept = default;
TaskPermissionsChangeEvent& TaskPermissionsChangeEvent::operator=(
    TaskPermissionsChangeEvent&&) noexcept = default;
TaskPermissionsChangeEvent::~TaskPermissionsChangeEvent() = default;

AgentService::OriginPolicyState::OriginPolicyState() = default;
AgentService::OriginPolicyState::OriginPolicyState(const OriginPolicyState&) =
    default;
AgentService::OriginPolicyState& AgentService::OriginPolicyState::operator=(
    const OriginPolicyState&) = default;
AgentService::OriginPolicyState::OriginPolicyState(
    OriginPolicyState&&) noexcept = default;
AgentService::OriginPolicyState& AgentService::OriginPolicyState::operator=(
    OriginPolicyState&&) noexcept = default;
AgentService::OriginPolicyState::~OriginPolicyState() = default;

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

struct AgentService::PendingNavigationReview {
  enum class Stage {
    kChromePolicy,
    kAgentSelfCritic,
    kPermissionBanner,
  };

  NavigationReviewRequest request;
  base::OnceCallback<void(bool)> callback;
  Stage stage = Stage::kChromePolicy;
  base::OneShotTimer timeout_timer;
  base::OnceClosure cancel_banner;
};

#if !BUILDFLAG(IS_ANDROID)
class AgentService::HeadlessTabObserver
    : public AgentHeadlessTabManager::Observer {
 public:
  HeadlessTabObserver(AgentService* service, AgentHeadlessTabManager* manager)
      : service_(service) {
    observation_.Observe(manager);
  }
  HeadlessTabObserver(const HeadlessTabObserver&) = delete;
  HeadlessTabObserver& operator=(const HeadlessTabObserver&) = delete;
  ~HeadlessTabObserver() override = default;

  // AgentHeadlessTabManager::Observer:
  void OnHeadlessTabRemoved(const extensions::ExtensionId& agent_id,
                            int headless_tab_id,
                            AgentHeadlessTabRemoveReason reason) override {
    service_->CancelPendingNavigationReviewsForHeadlessTab(headless_tab_id);
  }

 private:
  const raw_ptr<AgentService> service_;
  base::ScopedObservation<AgentHeadlessTabManager,
                          AgentHeadlessTabManager::Observer>
      observation_{this};
};
#endif  // !BUILDFLAG(IS_ANDROID)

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
  Profile* profile = Profile::FromBrowserContext(context_);
  if (profile && profile->GetPrefs()) {
    cached_pref_origin_policy_ = ReadPrefOriginPolicy();
    pref_change_registrar_.Init(profile->GetPrefs());
    pref_change_registrar_.Add(
        prefs::kAgentsAlwaysDisallowedOrigins,
        base::BindRepeating(&AgentService::OnAlwaysDisallowedOriginsChanged,
                            base::Unretained(this)));
    pref_change_registrar_.Add(
        prefs::kAgentsAlwaysAllowedOrigins,
        base::BindRepeating(&AgentService::OnOriginPolicyPrefsChanged,
                            base::Unretained(this)));
    pref_change_registrar_.Add(
        prefs::kAgentsAutoApprovePermissions,
        base::BindRepeating(&AgentService::OnOriginPolicyPrefsChanged,
                            base::Unretained(this)));
  }
  notification_manager_ =
      std::make_unique<AgentNotificationManager>(base::BindRepeating(
          [](const AgentService* service,
             const extensions::ExtensionId& extension_id) {
            return service->GetAgent(extension_id) != nullptr;
          },
          base::Unretained(this)));
#if !BUILDFLAG(IS_ANDROID)
  pane_manager_ = std::make_unique<AgentPaneManager>(
      profile,
      base::BindRepeating(&AgentService::GetAgent, base::Unretained(this)));
  headless_tab_manager_ = std::make_unique<AgentHeadlessTabManager>(
      profile,
      base::BindRepeating(&AgentService::HasActiveTask, base::Unretained(this)),
      base::BindRepeating(&AgentService::HasExclusiveActiveWriteAccess,
                          base::Unretained(this)),
      base::BindRepeating(&AgentService::OnWillAdoptTabAsHeadless,
                          base::Unretained(this)),
      base::BindRepeating(&AgentService::OnHeadlessTabAdoptedFromTab,
                          base::Unretained(this)),
      base::BindRepeating(&AgentService::OnHeadlessTabPromotedToTab,
                          base::Unretained(this)));
  headless_tab_observer_ =
      std::make_unique<HeadlessTabObserver>(this, headless_tab_manager_.get());
#endif  // !BUILDFLAG(IS_ANDROID)
  registry_observation_.Observe(registry);
  for (const scoped_refptr<const extensions::Extension>& extension :
       registry->enabled_extensions()) {
    if (extensions::AgentInfo::IsAgent(*extension)) {
      AddAgent(*extension);
    }
  }
  if (auto* extension_system = extensions::ExtensionSystem::Get(context_)) {
    extension_system->ready().Post(
        FROM_HERE, base::BindOnce(&AgentService::PruneUnpinnedExtensionIds,
                                  weak_ptr_factory_.GetWeakPtr()));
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
    if (agent.tab_group_handles.contains(group_handle)) {
      return &agent;
    }
  }
  return nullptr;
}

bool AgentService::RegisterTabGroup(const extensions::ExtensionId& extension_id,
                                    tabs::TabCollectionHandle group_handle) {
  if (group_handle == tabs::TabCollectionHandle::Null() ||
      group_handle.Get() == nullptr) {
    return false;
  }
  Agent* agent = GetMutableAgent(extension_id);
  if (!agent) {
    return false;
  }
  // Prune handles for groups that have already been closed so long-lived
  // sessions do not accumulate stale entries.
  base::EraseIf(agent->tab_group_handles, [](tabs::TabCollectionHandle handle) {
    return handle.Get() == nullptr;
  });
  if (agent->tab_group_handles.insert(group_handle).second) {
    observers_.Notify(&Observer::OnAgentsChanged);
  }
  return true;
}

AgentPermissionsManager* AgentService::GetPermissionsManager(
    const extensions::ExtensionId& extension_id) {
  return base::FindPtrOrNull(permissions_managers_, extension_id);
}

AgentNotificationManager* AgentService::GetNotificationManager() {
  return notification_manager_.get();
}

const AgentNotificationManager* AgentService::GetNotificationManager() const {
  return notification_manager_.get();
}

#if !BUILDFLAG(IS_ANDROID)
AgentPaneManager* AgentService::GetPaneManager() {
  return pane_manager_.get();
}

const AgentPaneManager* AgentService::GetPaneManager() const {
  return pane_manager_.get();
}

AgentHeadlessTabManager* AgentService::GetHeadlessTabManager() {
  return headless_tab_manager_.get();
}

const AgentHeadlessTabManager* AgentService::GetHeadlessTabManager() const {
  return headless_tab_manager_.get();
}

void AgentService::OnHeadlessTabAdoptedFromTab(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id,
    tabs::TabHandle tab) {
  if (tab == tabs::TabHandle::Null()) {
    return;
  }
  Agent::Conversation* conversation =
      GetMutableConversation(extension_id, conversation_id);
  if (!conversation || !conversation->active_task) {
    return;
  }
  auto& perms = conversation->active_task->permissions;
  const bool removed_write = perms.allowed_write_tabs.erase(tab) > 0;
  const bool removed_read = perms.allowed_read_tabs.erase(tab) > 0;
  if (!removed_write && !removed_read) {
    return;
  }
  PruneTaskTabStates(*conversation->active_task);
  PrunePausedActuationTabs();
  SyncActiveTaskTabSubscriptions();
  if (AgentPermissionsManager* manager = GetPermissionsManager(extension_id)) {
    manager->ReconcileSessions(conversation_id, kTabAdoptedAsHeadlessReason);
  }
  ReconcilePendingNavigationReviewsForTask(extension_id, conversation_id);
  observers_.Notify(&Observer::OnAgentsChanged);
}

void AgentService::OnHeadlessTabPromotedToTab(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id,
    tabs::TabHandle tab) {
  if (tab == tabs::TabHandle::Null()) {
    return;
  }
  Agent::Conversation* conversation =
      GetMutableConversation(extension_id, conversation_id);
  if (!conversation || !conversation->active_task) {
    return;
  }
  auto& perms = conversation->active_task->permissions;
  const bool inserted = perms.allowed_write_tabs.insert(tab).second;
  const bool erased_read = perms.allowed_read_tabs.erase(tab) > 0;
  if (inserted || erased_read) {
    SyncActiveTaskTabSubscriptions();
    observers_.Notify(&Observer::OnAgentsChanged);
  }
}

void AgentService::OnWillAdoptTabAsHeadless(tabs::TabHandle tab) {
  active_task_tab_subscriptions_.erase(tab);
}

bool AgentService::HasActiveTask(const extensions::ExtensionId& extension_id,
                                 std::string_view conversation_id) const {
  const Agent::Conversation* conversation =
      GetConversation(extension_id, conversation_id);
  return conversation && conversation->active_task.has_value();
}

bool AgentService::HasExclusiveActiveWriteAccess(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id,
    tabs::TabHandle tab) const {
  if (tab == tabs::TabHandle::Null() || IsTabActuationPaused(tab)) {
    return false;
  }
  if (!HasActiveTaskWriteAccess(extension_id, conversation_id, tab)) {
    return false;
  }
  // Reject adoption when any other active task (across any agent or sibling
  // task) also holds read or write access on `tab`.
  for (const Agent& agent : agents_) {
    for (const Agent::Conversation& conversation : agent.conversations) {
      if (!conversation.active_task) {
        continue;
      }
      if (agent.extension_id == extension_id &&
          conversation.id == conversation_id) {
        continue;
      }
      const auto& perms = conversation.active_task->permissions;
      if (perms.allowed_write_tabs.contains(tab) ||
          perms.allowed_read_tabs.contains(tab)) {
        return false;
      }
    }
  }
  return true;
}
#endif  // !BUILDFLAG(IS_ANDROID)

bool AgentService::SetConversations(
    const extensions::ExtensionId& extension_id,
    std::vector<Agent::Conversation> conversations) {
  Agent* agent = GetMutableAgent(extension_id);
  if (!agent) {
    return false;
  }
  // An agent's first call restores its existing conversations rather than
  // reporting live status changes.
  const bool reports_status_changes =
      !agents_with_initialized_conversations_.insert(extension_id).second;
  std::vector<ConversationStatusChange> status_changes;
  base::flat_map<std::string_view, const Agent::Conversation*> previous;
  previous.reserve(agent->conversations.size());
  for (const Agent::Conversation& existing : agent->conversations) {
    previous.emplace(existing.id, &existing);
  }
  base::flat_set<std::string> replaced_task_ids;
  for (Agent::Conversation& conversation : conversations) {
    auto it = previous.find(conversation.id);
    if (reports_status_changes &&
        (it == previous.end() || it->second->status != conversation.status)) {
      status_changes.push_back({conversation.id, conversation.status});
    }
    const bool preserved_active_task = !conversation.active_task &&
                                       it != previous.end() &&
                                       it->second->active_task;
    if (preserved_active_task) {
      conversation.active_task = it->second->active_task;
      if (it->second->is_standalone_task) {
        conversation.is_standalone_task = true;
      }
    } else if (it != previous.end() && it->second->active_task &&
               conversation.active_task) {
      replaced_task_ids.insert(conversation.id);
    }
    if (!conversation.active_task && conversation.done_tabs.empty() &&
        it != previous.end()) {
      conversation.done_tabs = it->second->done_tabs;
    } else if (conversation.active_task) {
      conversation.done_tabs.clear();
    }
    if (!conversation.active_task &&
        !conversation.last_task_allowed_origins.has_value() &&
        it != previous.end()) {
      conversation.last_task_allowed_origins =
          it->second->last_task_allowed_origins;
    } else if (conversation.active_task) {
      conversation.last_task_allowed_origins.reset();
    }
    if (conversation.active_task) {
      PruneAllowedOriginSources(conversation.active_task->permissions);
      PruneTaskTabStates(*conversation.active_task);
    }
    conversation.unseen =
        it == previous.end()
            ? CanBeUnseen(conversation.status)
            : ComputeUnseen(conversation, it->second->status,
                            it->second->last_activity_time, it->second->unseen);
  }
  // Preserve live standalone tasks not explicitly replaced by `conversations`
  // so legacy `SetConversations()` calls do not drop active v4 tasks.
  base::flat_set<std::string_view> incoming_ids;
  incoming_ids.reserve(conversations.size());
  for (const Agent::Conversation& conversation : conversations) {
    incoming_ids.insert(conversation.id);
  }
  std::vector<Agent::Conversation> preserved_standalone;
  for (const Agent::Conversation& existing : agent->conversations) {
    if (existing.is_standalone_task && existing.active_task &&
        !incoming_ids.contains(existing.id)) {
      preserved_standalone.push_back(existing);
    }
  }
  for (Agent::Conversation& standalone : preserved_standalone) {
    conversations.push_back(std::move(standalone));
  }
  if (agent->conversations != conversations) {
    std::vector<Agent::Conversation> previous_conversations =
        std::exchange(agent->conversations, std::move(conversations));
    PrunePausedActuationTabs();
    SyncDoneTabSubscriptions();
    SyncActiveTaskTabSubscriptions();
#if !BUILDFLAG(IS_ANDROID)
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
    base::flat_set<std::string_view> active_conversation_ids;
    for (const Agent::Conversation& conversation : agent->conversations) {
      active_conversation_ids.insert(conversation.id);
    }
    std::vector<std::string> canceled_conversation_ids;
    for (const Agent::Conversation& existing : previous_conversations) {
      if (!active_conversation_ids.contains(existing.id) ||
          replaced_task_ids.contains(existing.id)) {
        canceled_conversation_ids.push_back(existing.id);
      }
    }
    // Copied because observers may mutate `agents_`.
    const extensions::ExtensionId extension_id_copy(extension_id);
    base::WeakPtr<AgentService> weak_this = weak_ptr_factory_.GetWeakPtr();
    for (const std::string& canceled_id : canceled_conversation_ids) {
      if (!weak_this) {
        return true;
      }
#if !BUILDFLAG(IS_ANDROID)
      if (headless_tab_manager_) {
        headless_tab_manager_->CloseTabsForTask(extension_id_copy, canceled_id);
      }
#endif  // !BUILDFLAG(IS_ANDROID)
      CancelPendingNavigationReviewsForTask(extension_id_copy, canceled_id);
    }
    if (!weak_this) {
      return true;
    }
    observers_.Notify(&Observer::OnAgentsChanged);
    if (weak_this) {
      NotifyConversationStatusChanges(extension_id_copy, status_changes);
    }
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
  const bool reports_status_change =
      update.status && *update.status != previous_status;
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
    // Copied because observers may mutate `agents_`.
    extensions::ExtensionId extension_id_copy;
    std::optional<ConversationStatusChange> status_change;
    if (reports_status_change) {
      extension_id_copy = extension_id;
      status_change = ConversationStatusChange{std::string(conversation_id),
                                               conversation->status};
    }
    base::WeakPtr<AgentService> weak_this = weak_ptr_factory_.GetWeakPtr();
    observers_.Notify(&Observer::OnAgentsChanged);
    if (weak_this && status_change) {
      NotifyConversationStatusChanges(std::move(extension_id_copy),
                                      {*std::move(status_change)});
    }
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
  task.input_unlocked_tabs.clear();
  PruneAllowedOriginSources(task.permissions);
  conversation->done_tabs.clear();
  // TODO(crbug.com/593046030): Revisit clearing `agent_done_tabs_` here so
  // Chrome does not encode indicator-lifecycle semantics once extensions own
  // clearing `done` end to end.
  bool agent_done_changed = false;
  for (tabs::TabHandle tab : task.permissions.allowed_read_tabs) {
    agent_done_changed |= EraseAgentDoneTab(extension_id, tab);
  }
  for (tabs::TabHandle tab : task.permissions.allowed_write_tabs) {
    agent_done_changed |= EraseAgentDoneTab(extension_id, tab);
  }
  conversation->last_task_allowed_origins.reset();
  conversation->active_task = std::move(task);
  SyncDoneTabSubscriptions();
  if (agent_done_changed) {
    SyncAgentDoneTabSubscriptions();
  }
  SyncActiveTaskTabSubscriptions();
#if !BUILDFLAG(IS_ANDROID)
  if (pane_manager_) {
    pane_manager_->SyncActiveTaskProtection();
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  observers_.Notify(&Observer::OnAgentsChanged);
  return true;
}

bool AgentService::StartStandaloneTask(
    const extensions::ExtensionId& extension_id,
    std::string_view task_id,
    Agent::Conversation::Task task) {
  if (task_id.empty()) {
    return false;
  }
  Agent* agent = GetMutableAgent(extension_id);
  if (!agent) {
    return false;
  }
  const std::string task_id_copy(task_id);
  Agent::Conversation* conversation =
      GetMutableConversation(extension_id, task_id_copy);
  if (conversation && conversation->active_task) {
    return false;
  }
  if (!conversation) {
    const size_t standalone_count = static_cast<size_t>(std::ranges::count_if(
        agent->conversations, &Agent::Conversation::is_standalone_task));
    if (standalone_count >= kMaxStandaloneTasksPerAgent) {
      return false;
    }
    Agent::Conversation implicit;
    implicit.id = task_id_copy;
    implicit.title = task.title;
    implicit.status = Agent::Conversation::Status::kOngoing;
    implicit.last_activity_time = base::Time::Now();
    implicit.unseen = false;
    implicit.is_standalone_task = true;
    agent->conversations.push_back(std::move(implicit));
  }
  return StartTask(extension_id, task_id_copy, std::move(task));
}

std::optional<TaskPermissionsSnapshot> AgentService::GetTaskPermissionsSnapshot(
    const extensions::ExtensionId& extension_id,
    std::string_view task_id) const {
  const Agent::Conversation* conversation =
      GetConversation(extension_id, task_id);
  if (!conversation || !conversation->active_task) {
    return std::nullopt;
  }
  return BuildTaskPermissionsSnapshot(extension_id, *conversation->active_task);
}

std::vector<ActiveTaskInfo> AgentService::GetActiveTasks(
    const extensions::ExtensionId& extension_id) const {
  std::vector<ActiveTaskInfo> result;
  const Agent* agent = GetAgent(extension_id);
  if (!agent) {
    return result;
  }
  for (const Agent::Conversation& conversation : agent->conversations) {
    if (!conversation.active_task) {
      continue;
    }
    ActiveTaskInfo info;
    info.task_id = conversation.id;
    info.title = conversation.active_task->title;
    info.description = conversation.active_task->description;
    info.permissions =
        BuildTaskPermissionsSnapshot(extension_id, *conversation.active_task);
    result.push_back(std::move(info));
  }
  return result;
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
    PrunePausedActuationTabs();
    SyncActiveTaskTabSubscriptions();
    if (AgentPermissionsManager* manager =
            GetPermissionsManager(extension_id)) {
      manager->ReconcileSessions(conversation_id,
                                 kTaskPermissionsChangedReason);
    }
    base::WeakPtr<AgentService> weak_this = weak_ptr_factory_.GetWeakPtr();
    ReconcilePendingNavigationReviewsForTask(extension_id, conversation_id);
    if (weak_this) {
      observers_.Notify(&Observer::OnAgentsChanged);
    }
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
  if (IsOriginDisallowedForAgent(extension_id, origin)) {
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
  if (granted_by == OriginPermissionSource::kUser) {
    Agent::Conversation::Permissions user_origin;
    user_origin.allowed_origins.insert(origin);
    RecordGrantedPermissions(extension_id, user_origin);
  }
  if (inserted || source_changed) {
    observers_.Notify(&Observer::OnAgentsChanged);
  }
  return true;
}

AgentService::PersistedAgentPermissions::PersistedAgentPermissions()
    : tabs(kMaxPersistedTabsPerAgent), origins(kMaxPersistedOriginsPerAgent) {}
AgentService::PersistedAgentPermissions::PersistedAgentPermissions(
    PersistedAgentPermissions&&) noexcept = default;
AgentService::PersistedAgentPermissions&
AgentService::PersistedAgentPermissions::operator=(
    PersistedAgentPermissions&&) noexcept = default;
AgentService::PersistedAgentPermissions::~PersistedAgentPermissions() = default;

void AgentService::RecordGrantedPermissions(
    const extensions::ExtensionId& extension_id,
    const Agent::Conversation::Permissions& permissions) {
  if (!GetAgent(extension_id)) {
    return;
  }
  const base::Time now = base::Time::Now();
  const base::Time expires_at = now + kPersistedPermissionLifetime;

  PersistedAgentPermissions* persisted = nullptr;
  auto ensure_persisted = [&]() -> PersistedAgentPermissions& {
    if (!persisted) {
      persisted = &persisted_permissions_[extension_id];
    }
    return *persisted;
  };

  bool tabs_changed = false;
  for (tabs::TabHandle tab : permissions.allowed_write_tabs) {
    if (tab.Get()) {
      ensure_persisted().tabs.Put(
          tab,
          PersistedTabGrant{.allow_write = true, .expires_at = expires_at});
      tabs_changed = true;
    }
  }
  for (tabs::TabHandle tab : permissions.allowed_read_tabs) {
    if (!tab.Get()) {
      continue;
    }
    auto& tabs_cache = ensure_persisted().tabs;
    auto it = tabs_cache.Get(tab);
    if (it != tabs_cache.end() && it->second.expires_at > now &&
        it->second.allow_write) {
      it->second.expires_at = expires_at;
    } else {
      tabs_cache.Put(tab, PersistedTabGrant{.allow_write = false,
                                            .expires_at = expires_at});
    }
    tabs_changed = true;
  }
  if (!permissions.allowed_origins.empty()) {
    const Profile* profile = Profile::FromBrowserContext(context_);
    const PrefService* prefs = profile ? profile->GetPrefs() : nullptr;
    for (const url::Origin& origin : permissions.allowed_origins) {
      if (!origin.opaque() &&
          (origin.scheme() == url::kHttpScheme ||
           origin.scheme() == url::kHttpsScheme) &&
          !prefs::IsOriginAlwaysDisallowed(prefs, origin)) {
        ensure_persisted().origins.Put(origin, expires_at);
      }
    }
  }
  if (tabs_changed) {
    SyncPersistedTabSubscriptions();
  }
}

bool AgentService::HasPersistedTabPermission(
    const extensions::ExtensionId& extension_id,
    tabs::TabHandle tab,
    bool require_write,
    bool refresh_ttl) {
  auto agent_it = persisted_permissions_.find(extension_id);
  if (agent_it == persisted_permissions_.end()) {
    return false;
  }
  auto& cache = agent_it->second.tabs;
  auto it = cache.Peek(tab);
  if (it == cache.end()) {
    return false;
  }
  const base::Time now = base::Time::Now();
  if (tab.Get() == nullptr || it->second.expires_at <= now) {
    if (refresh_ttl) {
      cache.Erase(it);
      if (cache.empty() && agent_it->second.origins.empty()) {
        persisted_permissions_.erase(agent_it);
      }
      SyncPersistedTabSubscriptions();
    }
    return false;
  }
  if (require_write && !it->second.allow_write) {
    return false;
  }
  if (refresh_ttl) {
    // Touch LRU recency and extend the sliding lifetime on commit.
    auto touched = cache.Get(tab);
    touched->second.expires_at = now + kPersistedPermissionLifetime;
  }
  return true;
}

bool AgentService::HasPersistedOriginPermission(
    const extensions::ExtensionId& extension_id,
    const url::Origin& origin,
    bool refresh_ttl) {
  auto agent_it = persisted_permissions_.find(extension_id);
  if (agent_it == persisted_permissions_.end()) {
    return false;
  }
  auto& cache = agent_it->second.origins;
  auto it = cache.Peek(origin);
  if (it == cache.end()) {
    return false;
  }
  const Profile* profile = Profile::FromBrowserContext(context_);
  const PrefService* prefs = profile ? profile->GetPrefs() : nullptr;
  const base::Time now = base::Time::Now();
  if (it->second <= now || prefs::IsOriginAlwaysDisallowed(prefs, origin)) {
    if (refresh_ttl) {
      cache.Erase(it);
      if (cache.empty() && agent_it->second.tabs.empty()) {
        persisted_permissions_.erase(agent_it);
      }
    }
    return false;
  }
  if (refresh_ttl) {
    // Touch LRU recency and extend the sliding lifetime on commit.
    auto touched = cache.Get(origin);
    touched->second = now + kPersistedPermissionLifetime;
  }
  return true;
}

void AgentService::RevokePersistedTabPermission(
    const extensions::ExtensionId& extension_id,
    tabs::TabHandle tab) {
  auto agent_it = persisted_permissions_.find(extension_id);
  if (agent_it == persisted_permissions_.end()) {
    return;
  }
  auto it = agent_it->second.tabs.Peek(tab);
  if (it != agent_it->second.tabs.end()) {
    agent_it->second.tabs.Erase(it);
    if (agent_it->second.tabs.empty() && agent_it->second.origins.empty()) {
      persisted_permissions_.erase(agent_it);
    }
    SyncPersistedTabSubscriptions();
  }
}

std::optional<std::vector<AllowedOriginEntry>>
AgentService::GetTaskAllowedOrigins(const extensions::ExtensionId& extension_id,
                                    std::string_view conversation_id) const {
  const Agent::Conversation* conversation =
      GetConversation(extension_id, conversation_id);
  if (!conversation) {
    return std::nullopt;
  }
  if (conversation->active_task) {
    return ComputeTaskAllowedOrigins(extension_id, *conversation->active_task);
  }
  return conversation->last_task_allowed_origins;
}

AgentService::OriginPolicyState AgentService::ReadPrefOriginPolicy() const {
  const Profile* profile = Profile::FromBrowserContext(context_);
  const PrefService* prefs = profile ? profile->GetPrefs() : nullptr;
  OriginPolicyState state;
  state.auto_approve = GetAutoApprovePermissions();
  state.always_allowed =
      base::flat_set<url::Origin>(prefs::GetAlwaysAllowedOrigins(prefs));
  state.always_disallowed =
      base::flat_set<url::Origin>(prefs::GetAlwaysDisallowedOrigins(prefs));
  return state;
}

std::vector<url::Origin> AgentService::ComputeSnapshotAllowedOrigins(
    const extensions::ExtensionId& extension_id,
    const Agent::Conversation::Task& task,
    const OriginPolicyState& pref_policy) const {
  std::vector<url::Origin> origins;
  for (AllowedOriginEntry& entry :
       ComputeTaskAllowedOriginsForPolicy(extension_id, task, pref_policy)) {
    if (!task.permissions.allowed_origins.contains(entry.origin)) {
      continue;
    }
    if (!pref_policy.auto_approve &&
        entry.granted_by == OriginPermissionSource::kAgent) {
      continue;
    }
    origins.push_back(std::move(entry.origin));
  }
  return origins;
}

TaskPermissionsSnapshot AgentService::BuildTaskPermissionsSnapshot(
    const extensions::ExtensionId& extension_id,
    const Agent::Conversation::Task& task) const {
  TaskPermissionsSnapshot snapshot;
  snapshot.allowed_read_tabs = task.permissions.allowed_read_tabs;
  snapshot.allowed_write_tabs = task.permissions.allowed_write_tabs;
  snapshot.allowed_origins =
      ComputeSnapshotAllowedOrigins(extension_id, task, ReadPrefOriginPolicy());
  return snapshot;
}

std::vector<AllowedOriginEntry> AgentService::ComputeTaskAllowedOrigins(
    const extensions::ExtensionId& extension_id,
    const Agent::Conversation::Task& task) const {
  return ComputeTaskAllowedOriginsForPolicy(extension_id, task,
                                            ReadPrefOriginPolicy());
}

std::vector<AllowedOriginEntry>
AgentService::ComputeTaskAllowedOriginsForPolicy(
    const extensions::ExtensionId& extension_id,
    const Agent::Conversation::Task& task,
    const OriginPolicyState& pref_policy) const {
  const AgentOriginSettings per_agent_settings = ReadPerAgentOriginSettings(
      extensions::ExtensionPrefs::Get(context_), extension_id);

  base::flat_set<url::Origin> disallowed_set;
  if (!pref_policy.auto_approve) {
    disallowed_set.insert(enterprise_policy_disallowed_origins_.begin(),
                          enterprise_policy_disallowed_origins_.end());
    disallowed_set.insert(pref_policy.always_disallowed.begin(),
                          pref_policy.always_disallowed.end());
    disallowed_set.insert(per_agent_settings.always_disallowed_origins.begin(),
                          per_agent_settings.always_disallowed_origins.end());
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
  // shared profile-wide always-allowed list across agents or revealing global
  // user/policy always-disallowed origins when filtering out per-agent
  // `always_allowed_origins` below.
  for (const url::Origin& origin : pref_policy.always_allowed) {
    if (!disallowed_set.contains(origin)) {
      MergeAllowedOrigin(merged, origin, OriginPermissionSource::kUser);
    }
  }
  const Agent::Conversation::Permissions& permissions = task.permissions;
  for (const url::Origin& origin : permissions.allowed_origins) {
    if (disallowed_set.contains(origin)) {
      continue;
    }
    const OriginPermissionSource* tracked =
        base::FindOrNull(permissions.allowed_origin_sources, origin);
    MergeAllowedOrigin(merged, origin,
                       tracked ? *tracked : OriginPermissionSource::kUser);
  }
  // TODO(crbug.com/593046030): Filtering per-agent `always_allowed_origins`
  // against global user/policy `disallowed_set` lets an agent probe those
  // disallow lists without navigating; align with the launch decision above.
  for (const url::Origin& origin : per_agent_settings.always_allowed_origins) {
    if (!disallowed_set.contains(origin)) {
      MergeAllowedOrigin(merged, origin, OriginPermissionSource::kAgent);
    }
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
  // Copy `conversation_id` before potentially erasing the standalone entry from
  // `agent->conversations` (callers may pass a `std::string_view` pointing into
  // `conversation->id`).
  const std::string conversation_id_copy(conversation_id);
  const bool was_standalone_task = conversation->is_standalone_task;

  if (was_standalone_task) {
    Agent* agent = GetMutableAgent(extension_id);
    CHECK(agent);
    std::erase_if(agent->conversations, [&](const Agent::Conversation& entry) {
      return entry.id == conversation_id_copy;
    });
  } else {
    conversation->last_task_allowed_origins =
        ComputeTaskAllowedOrigins(extension_id, *conversation->active_task);
    conversation->active_task.reset();
    conversation->done_tabs = std::move(persisted_done_tabs);
  }
  PrunePausedActuationTabs();
  SyncDoneTabSubscriptions();
  SyncActiveTaskTabSubscriptions();
#if !BUILDFLAG(IS_ANDROID)
  if (pane_manager_) {
    if (was_standalone_task) {
      pane_manager_->PruneStaleConversations(extension_id);
    }
    pane_manager_->SyncActiveTaskProtection();
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  if (AgentPermissionsManager* manager = GetPermissionsManager(extension_id)) {
    if (was_standalone_task) {
      // Standalone v4 tasks detach their BiDi sessions on stop so reusing
      // `taskId` cannot silently re-enable a previously attached session.
      manager->DetachSessionsForConversation(conversation_id_copy,
                                             kTaskStoppedReason);
    } else {
      manager->ReconcileSessions(conversation_id_copy, kTaskStoppedReason);
    }
  }
#if !BUILDFLAG(IS_ANDROID)
  // Close headless tabs after detaching/reconciling sessions so BiDi grants are
  // revoked with `kTaskStoppedReason` (matching the spec order) rather than a
  // tab-closed reconciliation.
  if (headless_tab_manager_) {
    headless_tab_manager_->CloseTabsForTask(extension_id, conversation_id_copy);
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  base::WeakPtr<AgentService> weak_this = weak_ptr_factory_.GetWeakPtr();
  CancelPendingNavigationReviewsForTask(extension_id, conversation_id_copy);
  if (weak_this) {
    observers_.Notify(&Observer::OnAgentsChanged);
  }
  return true;
}

bool AgentService::StopTaskWithReason(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id,
    TaskStopReason reason) {
  // Copy before `StopTask()`, which may erase a standalone conversation entry
  // owning `conversation_id`.
  const extensions::ExtensionId extension_id_copy(extension_id);
  const std::string conversation_id_copy(conversation_id);
  if (!StopTask(extension_id_copy, conversation_id_copy)) {
    return false;
  }
  observers_.Notify(&Observer::OnTaskStopped, extension_id_copy,
                    conversation_id_copy, reason);
  return true;
}

bool AgentService::RevokeTabFromTask(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id,
    tabs::TabHandle tab) {
  if (tab == tabs::TabHandle::Null()) {
    return false;
  }
  const extensions::ExtensionId extension_id_copy(extension_id);
  const std::string conversation_id_copy(conversation_id);
  const Agent::Conversation* conversation =
      GetConversation(extension_id_copy, conversation_id_copy);
  if (!conversation || !conversation->active_task) {
    return false;
  }
  const auto& existing = conversation->active_task->permissions;
  if (!existing.allowed_read_tabs.contains(tab) &&
      !existing.allowed_write_tabs.contains(tab)) {
    return false;
  }
  Agent::Conversation::Permissions updated = existing;
  updated.allowed_read_tabs.erase(tab);
  updated.allowed_write_tabs.erase(tab);
  bool done_tabs_changed = false;
  Agent* agent = GetMutableAgent(extension_id_copy);
  CHECK(agent);
  for (Agent::Conversation& entry : agent->conversations) {
    if (entry.done_tabs.erase(tab) > 0) {
      done_tabs_changed = true;
    }
  }
  if (done_tabs_changed) {
    SyncDoneTabSubscriptions();
  }
  if (EraseAgentDoneTab(extension_id_copy, tab)) {
    SyncAgentDoneTabSubscriptions();
  }
  CHECK(UpdateTaskPermissions(extension_id_copy, conversation_id_copy,
                              std::move(updated)));
  NotifyTaskPermissionsChanged(extension_id_copy, conversation_id_copy,
                               TaskPermissionsChangeReason::kUserRevoked);
  return true;
}

bool AgentService::SetAgentTabStates(
    const extensions::ExtensionId& extension_id,
    const base::flat_map<tabs::TabHandle, AgentTabStateRequest>& tab_states) {
  Agent* agent = GetMutableAgent(extension_id);
  if (!agent) {
    return false;
  }
  for (const auto& [tab, state] : tab_states) {
    if (tab == tabs::TabHandle::Null()) {
      return false;
    }
    if (state == AgentTabStateRequest::kDone ||
        state == AgentTabStateRequest::kIdle) {
      continue;
    }
    const Agent::Conversation::Task::TabState mapped = ToTaskTabState(state);
    const bool permitted = std::ranges::any_of(
        agent->conversations, [&](const Agent::Conversation& conversation) {
          return conversation.active_task &&
                 IsTabActivityPermitted(conversation.active_task->permissions,
                                        tab, mapped);
        });
    if (!permitted) {
      return false;
    }
  }

  bool changed = false;
  bool legacy_done_changed = false;
  bool agent_done_changed = false;
  auto clear_done = [&](tabs::TabHandle tab) {
    for (Agent::Conversation& conversation : agent->conversations) {
      if (conversation.done_tabs.erase(tab) > 0) {
        changed = true;
        legacy_done_changed = true;
      }
    }
    if (EraseAgentDoneTab(extension_id, tab)) {
      changed = true;
      agent_done_changed = true;
    }
  };

  for (const auto& [tab, state] : tab_states) {
    if (state == AgentTabStateRequest::kIdle ||
        state == AgentTabStateRequest::kDone) {
      for (Agent::Conversation& conversation : agent->conversations) {
        if (conversation.active_task &&
            conversation.active_task->tab_states.erase(tab) > 0) {
          changed = true;
        }
      }
      if (state == AgentTabStateRequest::kIdle) {
        clear_done(tab);
      } else if (agent_done_tabs_[extension_id].insert(tab).second) {
        changed = true;
        agent_done_changed = true;
      }
      continue;
    }

    const Agent::Conversation::Task::TabState mapped = ToTaskTabState(state);
    clear_done(tab);
    for (Agent::Conversation& conversation : agent->conversations) {
      if (!conversation.active_task) {
        continue;
      }
      auto& states = conversation.active_task->tab_states;
      if (!IsTabActivityPermitted(conversation.active_task->permissions, tab,
                                  mapped)) {
        // Clear lower-permission task overrides (e.g. `kNeedsHumanInput` on a
        // read task) so they do not shadow a write-task state such as
        // `kPaused`.
        if (states.erase(tab) > 0) {
          changed = true;
        }
        continue;
      }
      auto it = states.find(tab);
      if (it == states.end() || it->second != mapped) {
        states.insert_or_assign(tab, mapped);
        changed = true;
      }
    }
  }

  if (legacy_done_changed) {
    SyncDoneTabSubscriptions();
  }
  if (agent_done_changed) {
    SyncAgentDoneTabSubscriptions();
  }
  if (changed) {
    observers_.Notify(&Observer::OnAgentsChanged);
  }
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
    if (const auto* done_set =
            base::FindOrNull(agent_done_tabs_, agent.extension_id);
        done_set && done_set->contains(tab) &&
        TabActivityStatePriority(TabActivityState::kDone) >
            TabActivityStatePriority(info.state)) {
      info.state = TabActivityState::kDone;
      winning_agent = &agent;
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
  // Clear per-task input-unlocked overrides so handing control back via
  // `ResumeTabActuation()` defaults back to locked with the scrim engaged.
  for (Agent& agent : agents_) {
    for (Agent::Conversation& conversation : agent.conversations) {
      if (conversation.active_task) {
        conversation.active_task->input_unlocked_tabs.erase(tab);
      }
    }
  }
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
    ReconcilePendingNavigationReviewsForTab(tab);
  }
  if (weak_this) {
    observers_.Notify(&Observer::OnAgentsChanged);
    NotifyWriteTabPauseChanged(tab, TaskPermissionsChangeReason::kUserPaused);
  }
  return true;
}

bool AgentService::ResumeTabActuation(tabs::TabHandle tab) {
  if (GetTabActivityState(tab) != TabActivityState::kPausedByUser) {
    return false;
  }
  paused_actuation_tabs_.erase(tab);
  observers_.Notify(&Observer::OnAgentsChanged);
  NotifyWriteTabPauseChanged(tab, TaskPermissionsChangeReason::kUserResumed);
  return true;
}

bool AgentService::IsTabInputLocked(tabs::TabHandle tab) const {
  if (tab == tabs::TabHandle::Null() || IsTabActuationPaused(tab)) {
    return false;
  }
  for (const Agent& agent : agents_) {
    for (const Agent::Conversation& conversation : agent.conversations) {
      if (!conversation.active_task) {
        continue;
      }
      if (conversation.active_task->permissions.allowed_write_tabs.contains(
              tab) &&
          !conversation.active_task->input_unlocked_tabs.contains(tab)) {
        return true;
      }
    }
  }
  return false;
}

bool AgentService::SetTabInputLocked(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id,
    tabs::TabHandle tab,
    bool locked) {
  if (tab == tabs::TabHandle::Null() || IsTabActuationPaused(tab)) {
    return false;
  }
  Agent::Conversation* conversation =
      GetMutableConversation(extension_id, conversation_id);
  if (!conversation || !conversation->active_task ||
      !conversation->active_task->permissions.allowed_write_tabs.contains(
          tab)) {
    return false;
  }
  auto& unlocked = conversation->active_task->input_unlocked_tabs;
  const bool changed =
      locked ? unlocked.erase(tab) > 0 : unlocked.insert(tab).second;
  if (changed) {
    // TODO(crbug.com/593046030): Notify `AgentPermissionsManager` to suppress
    // BiDi `input.*` writes (and any additional capabilities restricted while
    // unlocked, such as script evaluation / screenshots, once finalized) when
    // `chrome.agent.tasks.setTabInputLocked()` is wired up.
    observers_.Notify(&Observer::OnAgentsChanged);
  }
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

bool AgentService::SetFlyoutUrl(const extensions::ExtensionId& extension_id,
                                GURL flyout_url) {
  Agent* agent = GetMutableAgent(extension_id);
  if (!agent) {
    return false;
  }
  if (!flyout_url.is_empty() &&
      (!flyout_url.is_valid() ||
       !flyout_url.SchemeIs(extensions::kExtensionScheme) ||
       flyout_url.host() != extension_id)) {
    return false;
  }
  const bool disabled = flyout_url.is_empty();
  if (agent->flyout_url != flyout_url || agent->flyout_disabled != disabled) {
    agent->flyout_url = std::move(flyout_url);
    agent->flyout_disabled = disabled;
    observers_.Notify(&Observer::OnAgentsChanged);
  }
  return true;
}

bool AgentService::SetBadge(const extensions::ExtensionId& extension_id,
                            Agent::Badge badge) {
  Agent* agent = GetMutableAgent(extension_id);
  if (!agent) {
    return false;
  }
  if (badge.count && *badge.count <= 0) {
    return false;
  }
  if (badge.type == Agent::Badge::Type::kWorking) {
    badge.count.reset();
    // TODO(crbug.com/593046030): Also clear `kWorking` if the extension's
    // service worker process crashes while the extension remains loaded
    // (currently cleared only on extension unload/shutdown).
  }
  if (agent->badge != badge) {
    agent->badge = std::move(badge);
    observers_.Notify(&Observer::OnAgentsChanged);
  }
  return true;
}

bool AgentService::ClearBadge(const extensions::ExtensionId& extension_id) {
  Agent* agent = GetMutableAgent(extension_id);
  if (!agent) {
    return false;
  }
  if (agent->badge.has_value()) {
    agent->badge.reset();
    observers_.Notify(&Observer::OnAgentsChanged);
  }
  return true;
}

bool AgentService::NotifyEntryPointAction(
    const extensions::ExtensionId& extension_id,
    const EntryPointAction& action) {
  if (!GetAgent(extension_id) || action.window_id < 0) {
    return false;
  }
  if (action.tab_id && action.type != EntryPointAction::Type::kChatAboutTab) {
    return false;
  }
  observers_.Notify(&Observer::OnEntryPointAction, extension_id, action);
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
    SyncActiveTaskTabSubscriptions();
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

base::WeakPtr<AgentService> AgentService::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

std::string AgentService::ReviewWriteableTabNavigation(
    tabs::TabHandle tab,
    const GURL& source,
    const GURL& destination,
    bool is_redirect,
    bool is_api_initiated,
    base::OnceCallback<void(bool)> callback) {
  if (!base::FeatureList::IsEnabled(features::kAgentsOriginGating)) {
    PostNavigationReviewDecision(std::move(callback), false);
    return {};
  }

  // Locate owning active task(s) with write access to `tab` first so a plain
  // user tab (e.g. after `StopTask()` runs between WillStartRequest and
  // WillRedirectRequest, or after `Shutdown()`) is never blocked even on
  // non-HTTP(S) schemes or always-disallowed origins.
  const bool is_valid_http_dest = destination.SchemeIsHTTPOrHTTPS() &&
                                  !url::Origin::Create(destination).opaque();
  const url::Origin dest_origin =
      is_valid_http_dest ? url::Origin::Create(destination) : url::Origin();

  // TODO(crbug.com/593046030): If multiple agents share write access to `tab`,
  // `primary_extension_id` deterministically selects the first one in `agents_`
  // order. Move origin gating to a task/session-scoped owner (b/590118107) to
  // attribute navigations to the initiating agent.
  std::optional<extensions::ExtensionId> primary_extension_id;
  std::optional<std::string> primary_conversation_id;
  bool has_trusted_task_allow = false;
  bool has_agent_disallow = false;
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
      if (!primary_extension_id) {
        primary_extension_id = agent.extension_id;
        primary_conversation_id = conversation.id;
      }
      if (is_valid_http_dest) {
        if (IsOriginDisallowedForAgent(agent.extension_id, dest_origin)) {
          has_agent_disallow = true;
        }
        if (HasTrustedTaskOriginAllow(permissions, dest_origin)) {
          has_trusted_task_allow = true;
        }
      }
    }
  }

  if (!primary_extension_id) {
    PostNavigationReviewDecision(std::move(callback), !is_api_initiated);
    return {};
  }

  if (IsTabActuationPaused(tab)) {
    // When the user pauses actuation on a tab, block API-driven navigations
    // while allowing the user's own renderer-initiated browsing to proceed.
    PostNavigationReviewDecision(std::move(callback), !is_api_initiated);
    return {};
  }

  NavigationReviewRequest request;
  request.extension_id = std::move(*primary_extension_id);
  request.conversation_id = std::move(*primary_conversation_id);
  request.tab = tab;
  request.source_url = source;
  request.destination_url = destination;
  request.is_redirect = is_redirect;
  request.is_api_initiated = is_api_initiated;
  return ReviewResolvedTaskNavigation(std::move(request), has_agent_disallow,
                                      has_trusted_task_allow,
                                      std::move(callback));
}

#if !BUILDFLAG(IS_ANDROID)
std::string AgentService::ReviewHeadlessTabNavigation(
    int headless_tab_id,
    const GURL& source,
    const GURL& destination,
    bool is_redirect,
    bool is_api_initiated,
    base::OnceCallback<void(bool)> callback) {
  if (!base::FeatureList::IsEnabled(features::kAgentsOriginGating) ||
      !headless_tab_manager_) {
    PostNavigationReviewDecision(std::move(callback), false);
    return {};
  }
  content::WebContents* contents =
      headless_tab_manager_->GetWebContents(headless_tab_id);
  std::optional<AgentHeadlessTabInfo> htab =
      contents ? headless_tab_manager_->GetByWebContents(contents)
               : std::nullopt;
  if (!htab) {
    PostNavigationReviewDecision(std::move(callback), false);
    return {};
  }
  const Agent::Conversation* conversation =
      GetConversation(htab->agent_id, htab->task_id);
  if (!conversation || !conversation->active_task) {
    PostNavigationReviewDecision(std::move(callback), false);
    return {};
  }

  const bool is_valid_http_dest = destination.SchemeIsHTTPOrHTTPS() &&
                                  !url::Origin::Create(destination).opaque();
  const url::Origin dest_origin =
      is_valid_http_dest ? url::Origin::Create(destination) : url::Origin();
  const bool has_agent_disallow =
      is_valid_http_dest &&
      IsOriginDisallowedForAgent(htab->agent_id, dest_origin);
  const bool has_trusted_task_allow =
      is_valid_http_dest &&
      HasTrustedTaskOriginAllow(conversation->active_task->permissions,
                                dest_origin);

  NavigationReviewRequest request;
  request.extension_id = htab->agent_id;
  request.conversation_id = htab->task_id;
  request.headless_tab_id = headless_tab_id;
  request.source_url = source;
  request.destination_url = destination;
  request.is_redirect = is_redirect;
  request.is_api_initiated = is_api_initiated;
  return ReviewResolvedTaskNavigation(std::move(request), has_agent_disallow,
                                      has_trusted_task_allow,
                                      std::move(callback));
}

void AgentService::CancelPendingNavigationReviewsForHeadlessTab(
    int headless_tab_id) {
  std::vector<std::unique_ptr<PendingNavigationReview>> to_cancel;
  for (auto it = pending_navigation_reviews_.begin();
       it != pending_navigation_reviews_.end();) {
    if (it->second->request.headless_tab_id == headless_tab_id) {
      to_cancel.push_back(std::move(it->second));
      it = pending_navigation_reviews_.erase(it);
    } else {
      ++it;
    }
  }
  for (auto& entry : to_cancel) {
    entry->timeout_timer.Stop();
    if (entry->cancel_banner) {
      std::move(entry->cancel_banner).Run();
    }
    PostNavigationReviewDecision(std::move(entry->callback), false);
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

std::string AgentService::ReviewResolvedTaskNavigation(
    NavigationReviewRequest request,
    bool has_agent_disallow,
    bool has_trusted_task_allow,
    base::OnceCallback<void(bool)> callback) {
  const GURL& source = request.source_url;
  const GURL& destination = request.destination_url;
  const bool is_valid_http_dest = destination.SchemeIsHTTPOrHTTPS() &&
                                  !url::Origin::Create(destination).opaque();
  const url::Origin dest_origin =
      is_valid_http_dest ? url::Origin::Create(destination) : url::Origin();

  // Scheme checks for unpaused write tabs and headless tabs: allow
  // `about:blank` and block non-HTTP(S) schemes (including `file:`, `chrome:`,
  // `data:`, `blob:`, and external protocols; users can pause actuation to
  // browse those freely in normal tabs).
  if (destination.IsAboutBlank()) {
    PostNavigationReviewDecision(std::move(callback), true);
    return {};
  }
  if (!is_valid_http_dest) {
    PostNavigationReviewDecision(std::move(callback), false);
    return {};
  }

  // Enterprise-policy, profile-wide user, and per-agent always-disallowed
  // origins block immediately (unless overridden by auto-approve / YOLO mode).
  // `has_agent_disallow` was evaluated via `IsOriginDisallowedForAgent()` for
  // at least `request.extension_id`, so it already covers policy and user
  // disallow checks.
  if (has_agent_disallow) {
    PostNavigationReviewDecision(std::move(callback), false);
    return {};
  }

  // Fast-path allow: same-origin navigation from a non-opaque committed URL.
  if (!source.is_empty() && url::Origin::Create(source) == dest_origin) {
    PostNavigationReviewDecision(std::move(callback), true);
    return {};
  }

  // Fast-path allow: higher-trust origins (enterprise policy, profile-wide user
  // always-allowed, or non-agent task grants). Active co-browse side-panel/pane
  // tabs, self-critic (`kAgent`) grants, and per-agent always-allowed origins
  // are intentionally evaluated AFTER Chrome's navigation policy stub below so
  // agents and co-browsing cannot bypass Chrome-level policy checks or banners.
  const Profile* profile = Profile::FromBrowserContext(context_);
  const PrefService* prefs = profile ? profile->GetPrefs() : nullptr;
  if (enterprise_policy_allowed_origins_.contains(dest_origin) ||
      prefs::IsOriginAlwaysAllowed(prefs, dest_origin) ||
      has_trusted_task_allow) {
    PostNavigationReviewDecision(std::move(callback), true);
    return {};
  }
  // For now, auto-approve (YOLO) mode bypasses navigation review prompts and
  // overrides always-disallowed origins.
  if (GetAutoApprovePermissions()) {
    PostNavigationReviewDecision(std::move(callback), true);
    return {};
  }

  const std::string request_id =
      base::NumberToString(++next_navigation_review_id_);
  request.request_id = request_id;
  auto pending = std::make_unique<PendingNavigationReview>();
  pending->request = std::move(request);
  pending->callback = std::move(callback);
  pending->stage = PendingNavigationReview::Stage::kChromePolicy;

  NavigationReviewRequest request_copy = pending->request;
  pending_navigation_reviews_.emplace(request_id, std::move(pending));

  auto policy_callback =
      base::BindOnce(&AgentService::OnChromeNavigationPolicyDecision,
                     weak_ptr_factory_.GetWeakPtr(), request_id);
  if (chrome_navigation_policy_callback_) {
    chrome_navigation_policy_callback_.Run(request_copy,
                                           std::move(policy_callback));
  } else {
    EvaluateDefaultChromeNavigationPolicy(request_copy,
                                          std::move(policy_callback));
  }

  return pending_navigation_reviews_.contains(request_id) ? request_id
                                                          : std::string();
}

bool AgentService::HasActiveReviewTarget(
    const NavigationReviewRequest& request) const {
  if (request.headless_tab_id.has_value()) {
#if !BUILDFLAG(IS_ANDROID)
    if (!headless_tab_manager_) {
      return false;
    }
    std::optional<AgentHeadlessTabInfo> htab = headless_tab_manager_->Get(
        request.extension_id, *request.headless_tab_id);
    return htab && htab->task_id == request.conversation_id &&
           HasActiveTask(request.extension_id, request.conversation_id);
#else
    return false;
#endif  // !BUILDFLAG(IS_ANDROID)
  }
  return HasActiveTaskWriteAccess(request.extension_id, request.conversation_id,
                                  request.tab) &&
         !IsTabActuationPaused(request.tab);
}

std::optional<AgentOriginSettings> AgentService::GetAgentOriginSettings(
    const extensions::ExtensionId& extension_id) const {
  if (!GetAgent(extension_id)) {
    return std::nullopt;
  }
  return ReadPerAgentOriginSettings(extensions::ExtensionPrefs::Get(context_),
                                    extension_id);
}

std::optional<AgentOriginSettings> AgentService::SetAgentOriginSettings(
    const extensions::ExtensionId& extension_id,
    const std::optional<std::vector<url::Origin>>& always_allowed,
    const std::optional<std::vector<url::Origin>>& always_disallowed) {
  if (!GetAgent(extension_id)) {
    return std::nullopt;
  }
  extensions::ExtensionPrefs* ext_prefs =
      extensions::ExtensionPrefs::Get(context_);
  if (!WritePerAgentOriginSettings(ext_prefs, extension_id, always_allowed,
                                   always_disallowed)) {
    return std::nullopt;
  }
  return ReadPerAgentOriginSettings(ext_prefs, extension_id);
}

bool AgentService::RespondToNavigationReview(
    const extensions::ExtensionId& extension_id,
    std::string_view request_id,
    NavigationReviewDecision decision) {
  auto it = pending_navigation_reviews_.find(request_id);
  if (it == pending_navigation_reviews_.end() ||
      it->second->stage != PendingNavigationReview::Stage::kAgentSelfCritic ||
      it->second->request.extension_id != extension_id) {
    return false;
  }

  it->second->timeout_timer.Stop();
  const NavigationReviewRequest request = it->second->request;
  if (!HasActiveReviewTarget(request)) {
    CompleteNavigationReview(request.request_id, false);
    return true;
  }

  const url::Origin dest_origin = url::Origin::Create(request.destination_url);
  if (IsOriginDisallowedForAgent(request.extension_id, dest_origin)) {
    CompleteNavigationReview(request.request_id, false);
    return true;
  }

  switch (decision) {
    case NavigationReviewDecision::kAllow:
      GrantTaskOriginPermission(request.extension_id, request.conversation_id,
                                dest_origin, OriginPermissionSource::kAgent);
      CompleteNavigationReview(request.request_id, true);
      return true;
    case NavigationReviewDecision::kDeny:
      CompleteNavigationReview(request.request_id, false);
      return true;
    case NavigationReviewDecision::kPrompt:
      it->second->stage = PendingNavigationReview::Stage::kPermissionBanner;
      RequestNavigationPermissionBanner(request.request_id);
      return true;
  }
}

void AgentService::CancelPendingNavigationReview(std::string_view request_id) {
  auto it = pending_navigation_reviews_.find(request_id);
  if (it == pending_navigation_reviews_.end()) {
    return;
  }
  std::unique_ptr<PendingNavigationReview> entry = std::move(it->second);
  pending_navigation_reviews_.erase(it);
  entry->timeout_timer.Stop();
  if (entry->cancel_banner) {
    std::move(entry->cancel_banner).Run();
  }
}

void AgentService::SetNavigationReviewDispatchCallback(
    NavigationReviewDispatchCallback callback) {
  navigation_review_dispatch_callback_ = std::move(callback);
}

void AgentService::SetNavigationPermissionBannerCallback(
    NavigationPermissionBannerCallback callback) {
  navigation_permission_banner_callback_ = std::move(callback);
}

void AgentService::SetChromeNavigationPolicyCallbackForTesting(
    ChromeNavigationPolicyCallback callback) {
  chrome_navigation_policy_callback_ = std::move(callback);
}

void AgentService::OnChromeNavigationPolicyDecision(
    const std::string& request_id,
    NavigationReviewDecision decision) {
  auto it = pending_navigation_reviews_.find(request_id);
  if (it == pending_navigation_reviews_.end() ||
      it->second->stage != PendingNavigationReview::Stage::kChromePolicy) {
    return;
  }

  const NavigationReviewRequest request = it->second->request;
  if (!HasActiveReviewTarget(request)) {
    CompleteNavigationReview(request_id, false);
    return;
  }

  switch (decision) {
    case NavigationReviewDecision::kDeny:
      CompleteNavigationReview(request_id, false);
      return;
    case NavigationReviewDecision::kPrompt:
      it->second->stage = PendingNavigationReview::Stage::kPermissionBanner;
      RequestNavigationPermissionBanner(request_id);
      return;
    case NavigationReviewDecision::kAllow: {
      const url::Origin dest_origin =
          url::Origin::Create(request.destination_url);
      if (IsOriginDisallowedForAgent(request.extension_id, dest_origin)) {
        CompleteNavigationReview(request_id, false);
        return;
      }
      // If the active task already holds a `kAgent` grant or the owning agent
      // configured `dest_origin` in its per-agent `always_allowed_origins`,
      // allow immediately now that Chrome policy returned `kAllow` without
      // prompting the self-critic again.
      if (HasTaskOriginGrant(request.extension_id, request.conversation_id,
                             dest_origin) ||
          IsOriginAlwaysAllowedForAgent(
              extensions::ExtensionPrefs::Get(context_), request.extension_id,
              dest_origin)) {
        CompleteNavigationReview(request_id, true);
        return;
      }
      it->second->stage = PendingNavigationReview::Stage::kAgentSelfCritic;
      DispatchNavigationReviewToAgent(request_id);
      return;
    }
  }
}

void AgentService::RequestNavigationPermissionBanner(
    const std::string& request_id) {
  auto it = pending_navigation_reviews_.find(request_id);
  if (it == pending_navigation_reviews_.end()) {
    return;
  }
  if (it->second->request.headless_tab_id.has_value()) {
    // Background headless tabs have no host tab or window, so fail closed
    // rather than showing a modal banner on an unrelated active browser window.
    CompleteNavigationReview(request_id, false);
    return;
  }
  if (navigation_permission_banner_callback_) {
    NavigationReviewRequest request_copy = it->second->request;
    base::OnceClosure cancel_banner =
        navigation_permission_banner_callback_.Run(
            request_copy,
            base::BindOnce(&AgentService::OnNavigationPermissionBannerDecision,
                           weak_ptr_factory_.GetWeakPtr(), request_id));
    // Re-lookup in case the banner callback resolved synchronously.
    it = pending_navigation_reviews_.find(request_id);
    if (it != pending_navigation_reviews_.end() &&
        it->second->stage ==
            PendingNavigationReview::Stage::kPermissionBanner) {
      it->second->cancel_banner = std::move(cancel_banner);
    }
    return;
  }
  // Defer opening the default modal dialog to a posted task so it never opens
  // synchronously inside `NavigationThrottle::WillStartRequest()` /
  // `WillRedirectRequest()`.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          &AgentService::ShowDefaultNavigationPermissionBannerIfPending,
          weak_ptr_factory_.GetWeakPtr(), request_id));
}

void AgentService::ShowDefaultNavigationPermissionBannerIfPending(
    const std::string& request_id) {
  auto it = pending_navigation_reviews_.find(request_id);
  if (it == pending_navigation_reviews_.end() ||
      it->second->stage != PendingNavigationReview::Stage::kPermissionBanner) {
    return;
  }
  NavigationReviewRequest request_copy = it->second->request;
  base::OnceClosure cancel_banner = ShowDefaultNavigationPermissionBanner(
      request_copy,
      base::BindOnce(&AgentService::OnNavigationPermissionBannerDecision,
                     weak_ptr_factory_.GetWeakPtr(), request_id));
  it = pending_navigation_reviews_.find(request_id);
  if (it != pending_navigation_reviews_.end() &&
      it->second->stage == PendingNavigationReview::Stage::kPermissionBanner) {
    it->second->cancel_banner = std::move(cancel_banner);
  }
}

base::OnceClosure AgentService::ShowDefaultNavigationPermissionBanner(
    const NavigationReviewRequest& request,
    base::OnceCallback<void(bool)> callback) {
  // TODO(crbug.com/593046030): Permissions team stub -- replace this modal
  // permission dialog reuse with a dedicated per-tab navigation permission
  // banner UI that does not block or collide across tabs.
#if !BUILDFLAG(IS_ANDROID)
  if (active_permission_banner_widget_) {
    std::move(callback).Run(false);
    return base::OnceClosure();
  }
  Profile* profile = Profile::FromBrowserContext(context_);
  const Agent* agent = GetAgent(request.extension_id);
  tabs::TabInterface* tab = request.tab.Get();
  BrowserWindowInterface* browser =
      tab ? tab->GetBrowserWindowInterface()
          : (profile ? GetActiveBrowserForProfile(profile) : nullptr);
  if (!agent || !browser || browser->IsDeleteScheduled()) {
    std::move(callback).Run(false);
    return base::OnceClosure();
  }

  AgentTaskPermissionRequest perm_request;
  perm_request.agent_title = agent->title;
  perm_request.agent_icon = agent->icon;
  if (const Agent::Conversation* conversation =
          GetConversation(request.extension_id, request.conversation_id);
      conversation && conversation->active_task) {
    perm_request.task_title = conversation->active_task->title;
    perm_request.task_description = conversation->active_task->description;
  }
  perm_request.allowed_origins.push_back(
      url::Origin::Create(request.destination_url));

  views::Widget* widget = constrained_window::ShowBrowserModal(
      CreateAgentTaskPermissionDialogModel(
          std::move(perm_request),
          base::BindOnce(
              [](base::WeakPtr<AgentService> service,
                 base::OnceCallback<void(bool)> cb,
                 AgentTaskPermissionResult result) {
                if (service) {
                  service->active_permission_banner_widget_.reset();
                }
                std::move(cb).Run(result.decision ==
                                  AgentTaskPermissionDecision::kAllowed);
              },
              weak_ptr_factory_.GetWeakPtr(), std::move(callback))),
      browser->GetWindow()->GetNativeWindow());
  if (!widget) {
    return base::OnceClosure();
  }
  base::WeakPtr<views::Widget> widget_weak = widget->GetWeakPtr();
  active_permission_banner_widget_ = widget_weak;
  return base::BindOnce(
      [](base::WeakPtr<AgentService> service,
         base::WeakPtr<views::Widget> widget) {
        if (service &&
            service->active_permission_banner_widget_.get() == widget.get()) {
          service->active_permission_banner_widget_.reset();
        }
        if (widget) {
          widget->CloseWithReason(views::Widget::ClosedReason::kUnspecified);
        }
      },
      weak_ptr_factory_.GetWeakPtr(), std::move(widget_weak));
#else
  std::move(callback).Run(false);
  return base::OnceClosure();
#endif  // !BUILDFLAG(IS_ANDROID)
}

void AgentService::OnNavigationPermissionBannerDecision(
    const std::string& request_id,
    bool allowed) {
  auto it = pending_navigation_reviews_.find(request_id);
  if (it == pending_navigation_reviews_.end() ||
      it->second->stage != PendingNavigationReview::Stage::kPermissionBanner) {
    return;
  }
  it->second->cancel_banner.Reset();
  const NavigationReviewRequest request = it->second->request;
  if (!HasActiveReviewTarget(request)) {
    CompleteNavigationReview(request_id, false);
    return;
  }

  const url::Origin dest_origin = url::Origin::Create(request.destination_url);
  if (!allowed ||
      IsOriginDisallowedForAgent(request.extension_id, dest_origin)) {
    CompleteNavigationReview(request_id, false);
    return;
  }

  GrantTaskOriginPermission(request.extension_id, request.conversation_id,
                            dest_origin, OriginPermissionSource::kUser);
  CompleteNavigationReview(request_id, true);
}

void AgentService::DispatchNavigationReviewToAgent(
    const std::string& request_id) {
  auto it = pending_navigation_reviews_.find(request_id);
  if (it == pending_navigation_reviews_.end()) {
    return;
  }
  const NavigationReviewRequest request = it->second->request;
  const NavigationReviewDispatchResult dispatch_result =
      navigation_review_dispatch_callback_
          ? navigation_review_dispatch_callback_.Run(request)
          : NavigationReviewDispatchResult::kNoListener;
  switch (dispatch_result) {
    case NavigationReviewDispatchResult::kFailed:
      CompleteNavigationReview(request_id, false);
      return;
    case NavigationReviewDispatchResult::kNoListener: {
      // Background headless tabs have no co-browse UI and always fail closed
      // when no self-critic listener is registered for an unlisted origin.
      if (request.headless_tab_id.has_value()) {
        CompleteNavigationReview(request_id, false);
        return;
      }
      // PROTOTYPE ONLY -- SECURITY REVIEW REQUIRED BEFORE ANY FEATURE FLAG
      // FLIP:
      // TODO(crbug.com/593046030): No self-critic listener is registered on the
      // owning agent. Allowing renderer-initiated navigations (e.g.
      // `location.href`) and active co-browse side-panel/pane tabs here is a
      // temporary backwards-compatibility fallback while agents adopt
      // `onNavigationReviewRequested`; long term, renderer navigations should
      // not bypass gating when API navigations are blocked, and side-panel /
      // co-browse tabs should not bypass gating without review.
      bool has_active_cobrowse_ui =
          HasActiveTabScopedSidePanel(request.extension_id, request.tab);
#if !BUILDFLAG(IS_ANDROID)
      has_active_cobrowse_ui =
          has_active_cobrowse_ui ||
          HasActiveCobrowsePane(pane_manager_.get(), request.extension_id,
                                request.tab);
#endif  // !BUILDFLAG(IS_ANDROID)
      CompleteNavigationReview(
          request_id, !request.is_api_initiated || has_active_cobrowse_ui);
      return;
    }
    case NavigationReviewDispatchResult::kDispatched:
      break;
  }
  // Re-lookup in case a test dispatcher responded synchronously.
  it = pending_navigation_reviews_.find(request_id);
  if (it == pending_navigation_reviews_.end() ||
      it->second->stage != PendingNavigationReview::Stage::kAgentSelfCritic) {
    return;
  }
  it->second->timeout_timer.Start(
      FROM_HERE, kNavigationReviewTimeout,
      base::BindOnce(&AgentService::OnNavigationReviewTimedOut,
                     weak_ptr_factory_.GetWeakPtr(), request_id));
}

void AgentService::OnNavigationReviewTimedOut(const std::string& request_id) {
  CompleteNavigationReview(request_id, false);
}

void AgentService::CompleteNavigationReview(std::string_view request_id,
                                            bool allowed) {
  auto it = pending_navigation_reviews_.find(request_id);
  if (it == pending_navigation_reviews_.end()) {
    return;
  }
  std::unique_ptr<PendingNavigationReview> entry = std::move(it->second);
  pending_navigation_reviews_.erase(it);
  entry->timeout_timer.Stop();
  if (entry->cancel_banner) {
    std::move(entry->cancel_banner).Run();
  }
  PostNavigationReviewDecision(std::move(entry->callback), allowed);
}

void AgentService::ReconcilePendingNavigationReviewsForTab(
    tabs::TabHandle tab) {
  if (tab == tabs::TabHandle::Null()) {
    return;
  }
  std::vector<std::unique_ptr<PendingNavigationReview>> to_resolve;
  for (auto it = pending_navigation_reviews_.begin();
       it != pending_navigation_reviews_.end();) {
    if (it->second->request.tab == tab) {
      to_resolve.push_back(std::move(it->second));
      it = pending_navigation_reviews_.erase(it);
    } else {
      ++it;
    }
  }
  for (auto& entry : to_resolve) {
    entry->timeout_timer.Stop();
    if (entry->cancel_banner) {
      std::move(entry->cancel_banner).Run();
    }
    // Fail closed for all reviews that were already in flight when the user
    // paused actuation (they started before user takeover). New renderer
    // navigations started after pause still proceed.
    PostNavigationReviewDecision(std::move(entry->callback), false);
  }
}

void AgentService::ReconcilePendingNavigationReviewsForTask(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id) {
  std::vector<std::unique_ptr<PendingNavigationReview>> to_resolve;
  for (auto it = pending_navigation_reviews_.begin();
       it != pending_navigation_reviews_.end();) {
    if (it->second->request.extension_id == extension_id &&
        it->second->request.conversation_id == conversation_id &&
        !HasActiveReviewTarget(it->second->request)) {
      to_resolve.push_back(std::move(it->second));
      it = pending_navigation_reviews_.erase(it);
    } else {
      ++it;
    }
  }
  for (auto& entry : to_resolve) {
    entry->timeout_timer.Stop();
    if (entry->cancel_banner) {
      std::move(entry->cancel_banner).Run();
    }
    PostNavigationReviewDecision(std::move(entry->callback), false);
  }
}

void AgentService::CancelPendingNavigationReviewsForAgent(
    const extensions::ExtensionId& extension_id) {
  std::vector<std::unique_ptr<PendingNavigationReview>> to_cancel;
  for (auto it = pending_navigation_reviews_.begin();
       it != pending_navigation_reviews_.end();) {
    if (it->second->request.extension_id == extension_id) {
      to_cancel.push_back(std::move(it->second));
      it = pending_navigation_reviews_.erase(it);
    } else {
      ++it;
    }
  }
  for (auto& entry : to_cancel) {
    entry->timeout_timer.Stop();
    if (entry->cancel_banner) {
      std::move(entry->cancel_banner).Run();
    }
    PostNavigationReviewDecision(std::move(entry->callback), false);
  }
}

void AgentService::CancelPendingNavigationReviewsForTask(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id) {
  std::vector<std::unique_ptr<PendingNavigationReview>> to_cancel;
  for (auto it = pending_navigation_reviews_.begin();
       it != pending_navigation_reviews_.end();) {
    if (it->second->request.extension_id == extension_id &&
        it->second->request.conversation_id == conversation_id) {
      to_cancel.push_back(std::move(it->second));
      it = pending_navigation_reviews_.erase(it);
    } else {
      ++it;
    }
  }
  for (auto& entry : to_cancel) {
    entry->timeout_timer.Stop();
    if (entry->cancel_banner) {
      std::move(entry->cancel_banner).Run();
    }
    PostNavigationReviewDecision(std::move(entry->callback), false);
  }
}

void AgentService::SetAgentsForTesting(std::vector<Agent> agents) {
  std::vector<extensions::ExtensionId> previous_agent_ids;
  previous_agent_ids.reserve(agents_.size());
  for (const Agent& existing : agents_) {
    previous_agent_ids.push_back(existing.extension_id);
  }
  std::ranges::sort(agents, {}, &Agent::extension_id);
  agents_ = std::move(agents);
  base::EraseIf(permissions_managers_,
                [this](const auto& entry) { return !GetAgent(entry.first); });
  base::EraseIf(agent_created_tabs_,
                [this](const auto& entry) { return !GetAgent(entry.first); });
  base::EraseIf(persisted_permissions_,
                [this](const auto& entry) { return !GetAgent(entry.first); });
  absl::erase_if(
      agents_with_initialized_conversations_,
      [this](const extensions::ExtensionId& id) { return !GetAgent(id); });
  base::EraseIf(agent_done_tabs_,
                [this](const auto& entry) { return !GetAgent(entry.first); });
  PruneAgentCreatedTabObservers();
  for (const Agent& agent : agents_) {
    if (!permissions_managers_.contains(agent.extension_id)) {
      permissions_managers_.emplace(
          agent.extension_id, CreatePermissionsManager(agent.extension_id));
    }
    if (!agent.conversations.empty()) {
      agents_with_initialized_conversations_.insert(agent.extension_id);
    }
  }
  PrunePausedActuationTabs();
  SyncDoneTabSubscriptions();
  SyncAgentDoneTabSubscriptions();
  SyncActiveTaskTabSubscriptions();
  SyncPersistedTabSubscriptions();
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
  if (headless_tab_manager_) {
    for (const extensions::ExtensionId& prev_id : previous_agent_ids) {
      if (!GetAgent(prev_id)) {
        headless_tab_manager_->HandleAgentUnloaded(prev_id);
      }
    }
    for (const Agent& agent : agents_) {
      for (const AgentHeadlessTabInfo& htab :
           headless_tab_manager_->Query(agent.extension_id, std::nullopt)) {
        if (!HasActiveTask(agent.extension_id, htab.task_id)) {
          headless_tab_manager_->CloseTabsForTask(agent.extension_id,
                                                  htab.task_id);
        }
      }
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  if (notification_manager_) {
    for (const extensions::ExtensionId& prev_id : previous_agent_ids) {
      if (!GetAgent(prev_id)) {
        notification_manager_->RemoveAllDelivered(prev_id);
      }
    }
  }
  for (const auto& [extension_id, manager] : permissions_managers_) {
    manager->ReconcileSessions(std::nullopt, std::nullopt);
  }
  base::flat_set<extensions::ExtensionId> stale_review_agents;
  for (const auto& [request_id, pending] : pending_navigation_reviews_) {
    if (!GetAgent(pending->request.extension_id)) {
      stale_review_agents.insert(pending->request.extension_id);
    }
  }
  base::WeakPtr<AgentService> weak_this = weak_ptr_factory_.GetWeakPtr();
  for (const extensions::ExtensionId& stale_id : stale_review_agents) {
    if (!weak_this) {
      return;
    }
    CancelPendingNavigationReviewsForAgent(stale_id);
  }
  if (weak_this) {
    observers_.Notify(&Observer::OnAgentsChanged);
  }
}

void AgentService::SetEnterprisePolicyAllowedOriginsForTesting(
    base::flat_set<url::Origin> origins) {
  UpdateEnterprisePolicyOriginsForTesting(&enterprise_policy_allowed_origins_,
                                          std::move(origins));
}

void AgentService::SetEnterprisePolicyDisallowedOriginsForTesting(
    base::flat_set<url::Origin> origins) {
  UpdateEnterprisePolicyOriginsForTesting(
      &enterprise_policy_disallowed_origins_, std::move(origins));
}

void AgentService::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void AgentService::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void AgentService::NotifyConversationStatusChanges(
    extensions::ExtensionId extension_id,
    const std::vector<ConversationStatusChange>& status_changes) {
  base::WeakPtr<AgentService> weak_this = weak_ptr_factory_.GetWeakPtr();
  for (const ConversationStatusChange& status_change : status_changes) {
    if (!weak_this) {
      return;
    }
    observers_.Notify(&Observer::OnConversationStatusChanged, extension_id,
                      status_change.conversation_id, status_change.status);
  }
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

bool AgentService::HasActiveTaskWriteAccess(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id,
    tabs::TabHandle tab) const {
  const Agent::Conversation* conversation =
      GetConversation(extension_id, conversation_id);
  return conversation && conversation->active_task &&
         conversation->active_task->permissions.allowed_write_tabs.contains(
             tab);
}

bool AgentService::HasTaskOriginGrant(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id,
    const url::Origin& origin) const {
  const Agent::Conversation* conversation =
      GetConversation(extension_id, conversation_id);
  return conversation && conversation->active_task &&
         conversation->active_task->permissions.allowed_origins.contains(
             origin);
}

bool AgentService::IsOriginAllowedByEnterprisePolicy(
    const url::Origin& origin) const {
  return enterprise_policy_allowed_origins_.contains(origin);
}

bool AgentService::IsOriginDisallowedForAgent(
    const extensions::ExtensionId& extension_id,
    const url::Origin& origin) const {
  // For now, auto-approve (YOLO) mode overrides always-disallowed origins.
  if (GetAutoApprovePermissions()) {
    return false;
  }
  if (enterprise_policy_disallowed_origins_.contains(origin)) {
    return true;
  }
  const Profile* profile = Profile::FromBrowserContext(context_);
  const PrefService* prefs = profile ? profile->GetPrefs() : nullptr;
  if (prefs::IsOriginAlwaysDisallowed(prefs, origin)) {
    return true;
  }
  return IsOriginAlwaysDisallowedForAgent(
      extensions::ExtensionPrefs::Get(context_), extension_id, origin);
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

bool AgentService::EraseAgentDoneTab(
    const extensions::ExtensionId& extension_id,
    tabs::TabHandle tab) {
  auto done_it = agent_done_tabs_.find(extension_id);
  if (done_it == agent_done_tabs_.end() || done_it->second.erase(tab) == 0) {
    return false;
  }
  if (done_it->second.empty()) {
    agent_done_tabs_.erase(done_it);
  }
  return true;
}

void AgentService::SyncAgentDoneTabSubscriptions() {
  base::flat_set<tabs::TabHandle> live_done_tabs;
  for (const auto& [extension_id, done_set] : agent_done_tabs_) {
    for (tabs::TabHandle tab : done_set) {
      if (tab != tabs::TabHandle::Null()) {
        live_done_tabs.insert(tab);
      }
    }
  }
  base::EraseIf(agent_done_tab_subscriptions_, [&](const auto& entry) {
    return !live_done_tabs.contains(entry.first);
  });
  for (tabs::TabHandle tab : live_done_tabs) {
    if (agent_done_tab_subscriptions_.contains(tab)) {
      continue;
    }
    tabs::TabInterface* live_tab = tab.Get();
    if (!live_tab) {
      continue;
    }
    agent_done_tab_subscriptions_.emplace(
        tab, live_tab->RegisterWillDetach(
                 base::BindRepeating(&AgentService::OnAgentDoneTabWillDetach,
                                     base::Unretained(this), tab)));
  }
}

void AgentService::OnAgentDoneTabWillDetach(
    tabs::TabHandle tab,
    tabs::TabInterface* tab_ptr,
    tabs::TabInterface::DetachReason reason) {
  if (reason != tabs::TabInterface::DetachReason::kDelete) {
    return;
  }
  agent_done_tab_subscriptions_.erase(tab);
  for (auto it = agent_done_tabs_.begin(); it != agent_done_tabs_.end();) {
    it->second.erase(tab);
    if (it->second.empty()) {
      it = agent_done_tabs_.erase(it);
    } else {
      ++it;
    }
  }
}

void AgentService::SyncPersistedTabSubscriptions() {
  base::flat_set<tabs::TabHandle> live_persisted_tabs;
  for (auto agent_it = persisted_permissions_.begin();
       agent_it != persisted_permissions_.end();) {
    auto& persisted = agent_it->second;
    for (auto it = persisted.tabs.begin(); it != persisted.tabs.end();) {
      if (it->first.Get() == nullptr) {
        it = persisted.tabs.Erase(it);
      } else {
        live_persisted_tabs.insert(it->first);
        ++it;
      }
    }
    if (persisted.tabs.empty() && persisted.origins.empty()) {
      agent_it = persisted_permissions_.erase(agent_it);
    } else {
      ++agent_it;
    }
  }
  base::EraseIf(persisted_tab_subscriptions_, [&](const auto& entry) {
    return !live_persisted_tabs.contains(entry.first);
  });
  for (tabs::TabHandle tab : live_persisted_tabs) {
    if (persisted_tab_subscriptions_.contains(tab)) {
      continue;
    }
    tabs::TabInterface* live_tab = tab.Get();
    if (!live_tab) {
      continue;
    }
    persisted_tab_subscriptions_.emplace(
        tab, live_tab->RegisterWillDetach(
                 base::BindRepeating(&AgentService::OnPersistedTabWillDetach,
                                     base::Unretained(this), tab)));
  }
}

void AgentService::OnPersistedTabWillDetach(
    tabs::TabHandle tab,
    tabs::TabInterface* tab_ptr,
    tabs::TabInterface::DetachReason reason) {
  if (reason != tabs::TabInterface::DetachReason::kDelete) {
    return;
  }
  for (auto agent_it = persisted_permissions_.begin();
       agent_it != persisted_permissions_.end();) {
    auto it = agent_it->second.tabs.Peek(tab);
    if (it != agent_it->second.tabs.end()) {
      agent_it->second.tabs.Erase(it);
    }
    if (agent_it->second.tabs.empty() && agent_it->second.origins.empty()) {
      agent_it = persisted_permissions_.erase(agent_it);
    } else {
      ++agent_it;
    }
  }
  persisted_tab_subscriptions_.erase(tab);
}

void AgentService::OnAlwaysDisallowedOriginsChanged() {
  const Profile* profile = Profile::FromBrowserContext(context_);
  const PrefService* prefs = profile ? profile->GetPrefs() : nullptr;
  const std::vector<url::Origin> disallowed =
      prefs::GetAlwaysDisallowedOrigins(prefs);
  if (!disallowed.empty()) {
    for (auto agent_it = persisted_permissions_.begin();
         agent_it != persisted_permissions_.end();) {
      auto& persisted = agent_it->second;
      for (const url::Origin& origin : disallowed) {
        auto it = persisted.origins.Peek(origin);
        if (it != persisted.origins.end()) {
          persisted.origins.Erase(it);
        }
      }
      if (persisted.tabs.empty() && persisted.origins.empty()) {
        agent_it = persisted_permissions_.erase(agent_it);
      } else {
        ++agent_it;
      }
    }
  }
  OnOriginPolicyPrefsChanged();
}

void AgentService::OnOriginPolicyPrefsChanged() {
  const OriginPolicyState current = ReadPrefOriginPolicy();
  if (current == cached_pref_origin_policy_) {
    return;
  }
  const OriginPolicyState previous =
      std::exchange(cached_pref_origin_policy_, current);
  // TODO(crbug.com/593046030): Even when filtered to changed snapshots, an
  // agent can observe changes to candidate origins it places in
  // `allowedOrigins`; see the single-origin probing TODO in agent_tasks.webidl.
  for (const Agent& agent : agents_) {
    for (const Agent::Conversation& conversation : agent.conversations) {
      if (!conversation.active_task ||
          conversation.active_task->permissions.allowed_origins.empty()) {
        continue;
      }
      if (ComputeSnapshotAllowedOrigins(agent.extension_id,
                                        *conversation.active_task, previous) !=
          ComputeSnapshotAllowedOrigins(agent.extension_id,
                                        *conversation.active_task, current)) {
        NotifyTaskPermissionsChanged(
            agent.extension_id, conversation.id,
            TaskPermissionsChangeReason::kPolicyChanged);
      }
    }
  }
}

void AgentService::UpdateEnterprisePolicyOriginsForTesting(
    base::flat_set<url::Origin>* target_set,
    base::flat_set<url::Origin> origins) {
  if (*target_set == origins) {
    return;
  }
  const OriginPolicyState pref_policy = ReadPrefOriginPolicy();
  std::vector<std::pair<TaskKey, std::vector<url::Origin>>> before;
  for (const Agent& agent : agents_) {
    for (const Agent::Conversation& conversation : agent.conversations) {
      if (!conversation.active_task ||
          conversation.active_task->permissions.allowed_origins.empty()) {
        continue;
      }
      before.emplace_back(
          TaskKey(agent.extension_id, conversation.id),
          ComputeSnapshotAllowedOrigins(
              agent.extension_id, *conversation.active_task, pref_policy));
    }
  }
  *target_set = std::move(origins);
  for (const auto& [key, previous_origins] : before) {
    const Agent::Conversation* conversation =
        GetConversation(key.first, key.second);
    CHECK(conversation && conversation->active_task);
    if (ComputeSnapshotAllowedOrigins(key.first, *conversation->active_task,
                                      pref_policy) != previous_origins) {
      NotifyTaskPermissionsChanged(key.first, key.second,
                                   TaskPermissionsChangeReason::kPolicyChanged);
    }
  }
}

void AgentService::NotifyTaskPermissionsChanged(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id,
    TaskPermissionsChangeReason reason) {
  const Agent::Conversation* conversation =
      GetConversation(extension_id, conversation_id);
  CHECK(conversation && conversation->active_task);
  TaskPermissionsChangeEvent event;
  event.task_id = std::string(conversation_id);
  event.reason = reason;
  event.permissions =
      BuildTaskPermissionsSnapshot(extension_id, *conversation->active_task);
  for (tabs::TabHandle tab :
       conversation->active_task->permissions.allowed_write_tabs) {
    if (paused_actuation_tabs_.contains(tab)) {
      event.paused_write_tabs.insert(tab);
    }
  }
  observers_.Notify(&Observer::OnTaskPermissionsChanged, extension_id, event);
}

void AgentService::NotifyWriteTabPauseChanged(
    tabs::TabHandle tab,
    TaskPermissionsChangeReason reason) {
  for (const Agent& agent : agents_) {
    for (const Agent::Conversation& conversation : agent.conversations) {
      if (conversation.active_task &&
          conversation.active_task->permissions.allowed_write_tabs.contains(
              tab)) {
        NotifyTaskPermissionsChanged(agent.extension_id, conversation.id,
                                     reason);
      }
    }
  }
}

void AgentService::SyncActiveTaskTabSubscriptions() {
  base::flat_set<tabs::TabHandle> live_task_tabs;
  for (const Agent& agent : agents_) {
    for (const Agent::Conversation& conversation : agent.conversations) {
      if (!conversation.active_task) {
        continue;
      }
      for (tabs::TabHandle tab :
           conversation.active_task->permissions.allowed_read_tabs) {
        if (tab != tabs::TabHandle::Null()) {
          live_task_tabs.insert(tab);
        }
      }
      for (tabs::TabHandle tab :
           conversation.active_task->permissions.allowed_write_tabs) {
        if (tab != tabs::TabHandle::Null()) {
          live_task_tabs.insert(tab);
        }
      }
    }
  }
  base::EraseIf(active_task_tab_subscriptions_, [&](const auto& entry) {
    return !live_task_tabs.contains(entry.first);
  });
  for (tabs::TabHandle tab : live_task_tabs) {
    if (active_task_tab_subscriptions_.contains(tab)) {
      continue;
    }
    tabs::TabInterface* live_tab = tab.Get();
    if (!live_tab) {
      continue;
    }
    active_task_tab_subscriptions_.emplace(
        tab, live_tab->RegisterWillDetach(
                 base::BindRepeating(&AgentService::OnActiveTaskTabWillDetach,
                                     base::Unretained(this), tab)));
  }
}

void AgentService::OnActiveTaskTabWillDetach(
    tabs::TabHandle tab,
    tabs::TabInterface* tab_ptr,
    tabs::TabInterface::DetachReason reason) {
  if (reason != tabs::TabInterface::DetachReason::kDelete) {
    return;
  }
  active_task_tab_subscriptions_.erase(tab);

  std::vector<TaskKey> affected_tasks;
  for (Agent& agent : agents_) {
    for (Agent::Conversation& conversation : agent.conversations) {
      if (!conversation.active_task) {
        continue;
      }
      auto& perms = conversation.active_task->permissions;
      const bool removed_read = perms.allowed_read_tabs.erase(tab) > 0;
      const bool removed_write = perms.allowed_write_tabs.erase(tab) > 0;
      if (!removed_read && !removed_write) {
        continue;
      }
      PruneTaskTabStates(*conversation.active_task);
      affected_tasks.emplace_back(agent.extension_id, conversation.id);
    }
  }
  if (affected_tasks.empty()) {
    return;
  }
  PrunePausedActuationTabs();

  for (const auto& [extension_id, conversation_id] : affected_tasks) {
    if (AgentPermissionsManager* manager =
            GetPermissionsManager(extension_id)) {
      manager->ReconcileSessions(conversation_id, kTabClosedReason);
    }
    ReconcilePendingNavigationReviewsForTask(extension_id, conversation_id);
  }
  observers_.Notify(&Observer::OnAgentsChanged);
  for (const auto& [extension_id, conversation_id] : affected_tasks) {
    NotifyTaskPermissionsChanged(extension_id, conversation_id,
                                 TaskPermissionsChangeReason::kTabClosed);
  }
}

void AgentService::Shutdown() {
  pref_change_registrar_.Reset();
  cached_pref_origin_policy_ = {};
  registry_observation_.Reset();
  weak_ptr_factory_.InvalidateWeakPtrs();
  auto pending_reviews = std::move(pending_navigation_reviews_);
  pending_navigation_reviews_.clear();
  for (auto& [request_id, entry] : pending_reviews) {
    entry->timeout_timer.Stop();
    if (entry->cancel_banner) {
      std::move(entry->cancel_banner).Run();
    }
  }
  if (notification_manager_) {
    // Clear notifications and cancel pending observer tasks, but keep
    // `notification_manager_` alive until `~AgentService()`: Phase-1
    // `BrowserManagerService::Shutdown()` is unordered with
    // `AgentService::Shutdown()`, so `AgentToolbarButtonsContainer`'s
    // `ScopedObservation` may detach after this returns. Once `agents_` is
    // cleared below, `Deliver()` rejects further calls and the manager remains
    // empty.
    notification_manager_->ClearAll();
  }
#if !BUILDFLAG(IS_ANDROID)
  if (active_permission_banner_widget_) {
    active_permission_banner_widget_->CloseWithReason(
        views::Widget::ClosedReason::kUnspecified);
    active_permission_banner_widget_.reset();
  }
  headless_tab_observer_.reset();
  headless_tab_manager_.reset();
  pane_manager_.reset();
#endif  // !BUILDFLAG(IS_ANDROID)
  // Destroying the managers drops their pending `RequestAccess()` replies. The
  // managers go first because their conversation lookup reads `agents_`.
  permissions_managers_.clear();
  agent_created_tab_observers_.clear();
  agent_created_tabs_.clear();
  done_tab_subscriptions_.clear();
  agent_done_tabs_.clear();
  agent_done_tab_subscriptions_.clear();
  active_task_tab_subscriptions_.clear();
  persisted_tab_subscriptions_.clear();
  persisted_permissions_.clear();
  agents_with_initialized_conversations_.clear();
  paused_actuation_tabs_.clear();
  enterprise_policy_allowed_origins_.clear();
  enterprise_policy_disallowed_origins_.clear();
  chrome_navigation_policy_callback_.Reset();
  navigation_permission_banner_callback_.Reset();
  navigation_review_dispatch_callback_.Reset();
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
    persisted_permissions_.erase(extension->id());
    agents_with_initialized_conversations_.erase(extension->id());
    agent_done_tabs_.erase(extension->id());
    PruneAgentCreatedTabObservers();
    PrunePausedActuationTabs();
    SyncDoneTabSubscriptions();
    SyncAgentDoneTabSubscriptions();
    SyncActiveTaskTabSubscriptions();
    SyncPersistedTabSubscriptions();
    if (notification_manager_) {
      notification_manager_->RemoveAllDelivered(extension->id());
    }
#if !BUILDFLAG(IS_ANDROID)
    if (pane_manager_) {
      pane_manager_->RemovePanesForAgent(extension->id());
    }
    if (headless_tab_manager_) {
      headless_tab_manager_->HandleAgentUnloaded(extension->id());
    }
#endif  // !BUILDFLAG(IS_ANDROID)
    CancelPendingNavigationReviewsForAgent(extension->id());
    observers_.Notify(&Observer::OnAgentsChanged);
  }
}

void AgentService::PruneUnpinnedExtensionIds() {
  Profile* profile = Profile::FromBrowserContext(context_);
  PrefService* pref_service = profile ? profile->GetPrefs() : nullptr;
  auto* registry = extensions::ExtensionRegistry::Get(context_);
  auto* ext_prefs = extensions::ExtensionPrefs::Get(context_);
  if (!pref_service || !registry) {
    return;
  }
  std::vector<extensions::ExtensionId> stale_ids;
  for (const base::Value& value :
       pref_service->GetList(prefs::kAgentsUnpinnedExtensionIds)) {
    if (!value.is_string()) {
      continue;
    }
    const std::string& id = value.GetString();
    // Keep IDs for any installed extension (including disabled/terminated ones
    // in `ExtensionRegistry`, or persisted installs in `ExtensionPrefs` when
    // extensions are disabled via `--disable-extensions`) as well as synthetic
    // test agents injected via SetAgentsForTesting().
    const bool is_installed_in_prefs =
        ext_prefs &&
        ext_prefs
            ->GetInstalledExtensionInfo(id,
                                        /*include_component_extensions=*/true)
            .has_value();
    if (!registry->GetInstalledExtension(id) && !is_installed_in_prefs &&
        !GetAgent(id)) {
      stale_ids.push_back(id);
    }
  }
  for (const extensions::ExtensionId& id : stale_ids) {
    // Clearing the unpinned pref entry ensures a later reinstall starts pinned.
    prefs::SetAgentPinned(pref_service, id, /*pinned=*/true);
  }
}

void AgentService::OnExtensionUninstalled(
    content::BrowserContext* browser_context,
    const extensions::Extension* extension,
    extensions::UninstallReason reason) {
  Profile* profile = Profile::FromBrowserContext(context_);
  if (PrefService* pref_service = profile ? profile->GetPrefs() : nullptr) {
    // Remove the uninstalled extension from the unpinned list pref so a later
    // reinstall starts pinned.
    prefs::SetAgentPinned(pref_service, extension->id(), /*pinned=*/true);
  }
}
}  // namespace agents
