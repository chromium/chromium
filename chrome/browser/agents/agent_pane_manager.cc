// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_pane_manager.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/callback_list.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/flat_set.h"
#include "base/containers/map_util.h"
#include "base/functional/bind.h"
#include "base/unguessable_token.h"
#include "chrome/browser/agents/agent_pane_host.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_delegate.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/view_type_utils.h"
#include "extensions/common/constants.h"
#include "extensions/common/mojom/view_type.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/origin.h"

namespace agents {

namespace {

std::optional<SessionID> GetValidSessionId(
    const BrowserWindowInterface* window) {
  if (!window) {
    return std::nullopt;
  }
  const SessionID& session_id = window->GetSessionID();
  if (!session_id.is_valid()) {
    return std::nullopt;
  }
  return session_id;
}

GURL ResolveLiveUrl(content::WebContents* web_contents,
                    const GURL& fallback_url) {
  if (web_contents) {
    const GURL& visible_url = web_contents->GetVisibleURL();
    if (visible_url.is_valid() && !visible_url.is_empty()) {
      return visible_url;
    }
    const GURL& committed_url = web_contents->GetLastCommittedURL();
    if (committed_url.is_valid() && !committed_url.is_empty()) {
      return committed_url;
    }
  }
  return fallback_url;
}

}  // namespace

AgentPaneInfo::AgentPaneInfo() = default;
AgentPaneInfo::AgentPaneInfo(const AgentPaneInfo&) = default;
AgentPaneInfo& AgentPaneInfo::operator=(const AgentPaneInfo&) = default;
AgentPaneInfo::AgentPaneInfo(AgentPaneInfo&&) = default;
AgentPaneInfo& AgentPaneInfo::operator=(AgentPaneInfo&&) = default;
AgentPaneInfo::~AgentPaneInfo() = default;

AgentPanePresentationChange::AgentPanePresentationChange() = default;
AgentPanePresentationChange::AgentPanePresentationChange(
    const AgentPanePresentationChange&) = default;
AgentPanePresentationChange& AgentPanePresentationChange::operator=(
    const AgentPanePresentationChange&) = default;
AgentPanePresentationChange::AgentPanePresentationChange(
    AgentPanePresentationChange&&) = default;
AgentPanePresentationChange& AgentPanePresentationChange::operator=(
    AgentPanePresentationChange&&) = default;
AgentPanePresentationChange::~AgentPanePresentationChange() = default;

CreatePaneOptions::CreatePaneOptions() = default;
CreatePaneOptions::CreatePaneOptions(const CreatePaneOptions&) = default;
CreatePaneOptions& CreatePaneOptions::operator=(const CreatePaneOptions&) =
    default;
CreatePaneOptions::CreatePaneOptions(CreatePaneOptions&&) = default;
CreatePaneOptions& CreatePaneOptions::operator=(CreatePaneOptions&&) = default;
CreatePaneOptions::~CreatePaneOptions() = default;

PaneFilter::PaneFilter() = default;
PaneFilter::PaneFilter(const PaneFilter&) = default;
PaneFilter& PaneFilter::operator=(const PaneFilter&) = default;
PaneFilter::PaneFilter(PaneFilter&&) = default;
PaneFilter& PaneFilter::operator=(PaneFilter&&) = default;
PaneFilter::~PaneFilter() = default;

struct AgentPaneManager::PaneEntry {
  PaneEntry() = default;
  PaneEntry(const PaneEntry&) = delete;
  PaneEntry& operator=(const PaneEntry&) = delete;
  ~PaneEntry() = default;

  uint64_t creation_seq = 0;
  std::string pane_id;
  extensions::ExtensionId agent_id;
  std::optional<std::string> conversation_id;
  GURL initial_url;
  AgentPaneMode mode = AgentPaneMode::kHidden;
  std::optional<SessionID> window_id;
  std::vector<tabs::TabHandle> target_tabs;

  // Set while `mode` is `kCobrowse`; cleared via `RegisterBrowserDidClose()`
  // before the window is destroyed.
  raw_ptr<BrowserWindowInterface> cobrowse_window = nullptr;
  base::CallbackListSubscription cobrowse_window_did_close_subscription;

  // Non-null while `AgentPaneManager` owns the `WebContents` (`kCobrowse` or
  // `kHidden`).
  std::unique_ptr<content::WebContents> owned_web_contents;
  // Raw pointer to the pane's live `WebContents`.
  raw_ptr<content::WebContents> web_contents = nullptr;
};

AgentPaneManager::AgentPaneManager(Profile* profile, AgentLookup agent_lookup)
    : profile_(profile), agent_lookup_(std::move(agent_lookup)) {
  CHECK(profile_);
  CHECK(agent_lookup_);
  profile_observation_.Observe(profile_);
}

AgentPaneManager::~AgentPaneManager() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Shutdown();
}

void AgentPaneManager::SetWebContentsCreatedHook(WebContentsHook hook) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  web_contents_created_hook_ = std::move(hook);
}

base::expected<AgentPaneInfo, std::string> AgentPaneManager::CreatePane(
    const extensions::ExtensionId& agent_id,
    CreatePaneOptions options) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!in_host_call_);
  if (is_shutdown_) {
    return base::unexpected("AgentPaneManager is shut down.");
  }
  const Agent* agent = agent_lookup_.Run(agent_id);
  if (!agent) {
    return base::unexpected("Unknown agent.");
  }
  if (!IsUrlAllowedForAgent(*agent, options.url)) {
    return base::unexpected(
        "URL must belong to the agent's extension or declared origin.");
  }

  BrowserWindowInterface* target_window = nullptr;
  std::vector<tabs::TabHandle> validated_target_tabs;
  switch (options.mode) {
    case AgentPaneMode::kCobrowse: {
      if (options.target_tabs.empty()) {
        return base::unexpected(
            "Creating a cobrowse pane requires at least one target tab.");
      }
      auto validated = ValidateTargetTabs(options.target_tabs);
      if (!validated.has_value()) {
        return base::unexpected(std::move(validated.error()));
      }
      target_window = validated->first;
      validated_target_tabs = std::move(validated->second);
      break;
    }
    case AgentPaneMode::kHidden: {
      if (!options.target_tabs.empty()) {
        return base::unexpected(
            "targetTabs cannot be specified when creating a hidden pane.");
      }
      break;
    }
    case AgentPaneMode::kClosed:
      return base::unexpected("Cannot create a closed pane.");
  }

  content::WebContents::CreateParams create_params(profile_);
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(create_params);
  extensions::SetViewType(web_contents.get(),
                          extensions::mojom::ViewType::kTabContents);
  if (web_contents_created_hook_) {
    web_contents_created_hook_.Run(web_contents.get());
    if (is_shutdown_) {
      return base::unexpected("AgentPaneManager is shut down.");
    }
  }

  content::NavigationController::LoadURLParams load_params(options.url);
  load_params.transition_type = ui::PAGE_TRANSITION_AUTO_TOPLEVEL;
  web_contents->GetController().LoadURLWithParams(load_params);

  auto entry = std::make_unique<PaneEntry>();
  entry->creation_seq = next_creation_seq_++;
  entry->pane_id = base::UnguessableToken::Create().ToString();
  entry->agent_id = agent_id;
  entry->conversation_id = std::move(options.conversation_id);
  entry->initial_url = options.url;
  entry->mode = options.mode;
  entry->web_contents = web_contents.get();
  entry->owned_web_contents = std::move(web_contents);

  std::vector<AgentPanePresentationChange> displaced_changes;
  base::flat_set<BrowserWindowInterface*> affected_windows;
  const std::string pane_id = entry->pane_id;
  content::WebContents* raw_web_contents = entry->web_contents;

  if (options.mode == AgentPaneMode::kCobrowse) {
    DisplaceExistingBindings(validated_target_tabs, pane_id, displaced_changes,
                             affected_windows);
    entry->window_id = GetValidSessionId(target_window);
    SetCobrowseWindow(*entry, target_window);
    InstallBoundTabs(*entry, validated_target_tabs);
    affected_windows.insert(target_window);
  }

  AgentPaneInfo info = BuildPaneInfo(*entry);
  web_contents_to_pane_id_.emplace(raw_web_contents, pane_id);
  panes_.emplace(pane_id, std::move(entry));

  for (BrowserWindowInterface* window : affected_windows) {
    SyncHost(window);
  }

  for (const AgentPanePresentationChange& change : displaced_changes) {
    observers_.Notify(&Observer::OnPanePresentationChanged, change);
  }
  observers_.Notify(&Observer::OnPaneCreated, info);
  return info;
}

base::expected<AgentPaneInfo, std::string> AgentPaneManager::BindToTabs(
    const extensions::ExtensionId& agent_id,
    std::string_view pane_id,
    std::vector<tabs::TabHandle> target_tabs) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!in_host_call_);
  if (is_shutdown_) {
    return base::unexpected("AgentPaneManager is shut down.");
  }
  const std::string owned_pane_id(pane_id);
  auto it = panes_.find(owned_pane_id);
  if (it == panes_.end() || it->second->agent_id != agent_id) {
    return base::unexpected("Pane not found.");
  }
  PaneEntry* entry = it->second.get();

  BrowserWindowInterface* target_window = nullptr;
  std::vector<tabs::TabHandle> validated_target_tabs;
  if (!target_tabs.empty()) {
    auto validated = ValidateTargetTabs(target_tabs);
    if (!validated.has_value()) {
      return base::unexpected(std::move(validated.error()));
    }
    target_window = validated->first;
    validated_target_tabs = std::move(validated->second);
  }

  const AgentPaneMode previous_mode = entry->mode;
  const AgentPaneMode new_mode = validated_target_tabs.empty()
                                     ? AgentPaneMode::kHidden
                                     : AgentPaneMode::kCobrowse;
  const std::optional<SessionID> new_window_id =
      GetValidSessionId(target_window);

  // No-op if mode, window, and bound tabs are already identical.
  if (previous_mode == new_mode &&
      entry->target_tabs == validated_target_tabs &&
      entry->window_id == new_window_id) {
    return BuildPaneInfo(*entry);
  }

  BrowserWindowInterface* old_window = entry->cobrowse_window;
  base::flat_set<BrowserWindowInterface*> affected_windows;
  if (old_window) {
    affected_windows.insert(old_window);
  }

  if (previous_mode == AgentPaneMode::kCobrowse &&
      (new_mode != AgentPaneMode::kCobrowse || old_window != target_window)) {
    ClearBoundTabs(*entry);
    ClearCobrowseWindow(*entry);
    entry->mode = AgentPaneMode::kHidden;
    entry->window_id.reset();
    DetachFromHost(old_window, entry->web_contents);
  }

  std::vector<AgentPanePresentationChange> displaced_changes;
  if (!validated_target_tabs.empty()) {
    DisplaceExistingBindings(validated_target_tabs, owned_pane_id,
                             displaced_changes, affected_windows);
  }

  ClearBoundTabs(*entry);
  if (validated_target_tabs.empty()) {
    ClearCobrowseWindow(*entry);
    entry->mode = AgentPaneMode::kHidden;
    entry->window_id.reset();
  } else {
    entry->mode = AgentPaneMode::kCobrowse;
    entry->window_id = new_window_id;
    SetCobrowseWindow(*entry, target_window);
    InstallBoundTabs(*entry, validated_target_tabs);
    affected_windows.insert(target_window);
  }

  AgentPaneInfo info = BuildPaneInfo(*entry);
  AgentPanePresentationChange change;
  change.pane_id = entry->pane_id;
  change.agent_id = entry->agent_id;
  change.previous_mode = previous_mode;
  change.new_mode = entry->mode;
  change.reason = AgentPaneChangeReason::kApi;
  change.pane = info;

  for (BrowserWindowInterface* window : affected_windows) {
    SyncHost(window);
  }

  for (const AgentPanePresentationChange& displaced : displaced_changes) {
    observers_.Notify(&Observer::OnPanePresentationChanged, displaced);
  }
  observers_.Notify(&Observer::OnPanePresentationChanged, change);
  return info;
}

base::expected<void, std::string> AgentPaneManager::ClosePane(
    const extensions::ExtensionId& agent_id,
    std::string_view pane_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!in_host_call_);
  if (is_shutdown_) {
    return base::unexpected("AgentPaneManager is shut down.");
  }
  auto it = panes_.find(pane_id);
  if (it == panes_.end() || it->second->agent_id != agent_id) {
    return base::unexpected("Pane not found.");
  }
  ClosePaneInternal(pane_id, AgentPaneChangeReason::kApi);
  return base::ok();
}

bool AgentPaneManager::ClosePaneFromUserAction(std::string_view pane_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!in_host_call_);
  if (is_shutdown_) {
    return false;
  }
  return ClosePaneInternal(pane_id, AgentPaneChangeReason::kUserAction);
}

std::vector<AgentPaneInfo> AgentPaneManager::GetPanes(
    const PaneFilter& filter) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<const PaneEntry*> matching;
  matching.reserve(panes_.size());
  for (const auto& [id, entry] : panes_) {
    if (filter.agent_id && entry->agent_id != *filter.agent_id) {
      continue;
    }
    if (filter.mode && entry->mode != *filter.mode) {
      continue;
    }
    if (filter.conversation_id &&
        entry->conversation_id != *filter.conversation_id) {
      continue;
    }
    if (filter.window_id && entry->window_id != *filter.window_id) {
      continue;
    }
    if (filter.target_tab != tabs::TabHandle::Null() &&
        !std::ranges::contains(entry->target_tabs, filter.target_tab)) {
      continue;
    }
    matching.push_back(entry.get());
  }
  std::ranges::sort(matching, {}, &PaneEntry::creation_seq);

  std::vector<AgentPaneInfo> result;
  result.reserve(matching.size());
  for (const PaneEntry* entry : matching) {
    result.push_back(BuildPaneInfo(*entry));
  }
  return result;
}

std::optional<AgentPaneInfo> AgentPaneManager::GetPane(
    std::string_view pane_id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = panes_.find(pane_id);
  if (it == panes_.end()) {
    return std::nullopt;
  }
  return BuildPaneInfo(*it->second);
}

std::optional<AgentPaneInfo> AgentPaneManager::GetPaneForWebContents(
    const content::WebContents* web_contents) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!web_contents) {
    return std::nullopt;
  }
  const std::string* pane_id =
      base::FindOrNull(web_contents_to_pane_id_, web_contents);
  if (!pane_id) {
    return std::nullopt;
  }
  return GetPane(*pane_id);
}

std::optional<AgentPaneInfo> AgentPaneManager::GetBoundPaneForTab(
    tabs::TabHandle tab) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (tab == tabs::TabHandle::Null()) {
    return std::nullopt;
  }
  const std::string* pane_id = base::FindOrNull(tab_to_pane_id_, tab);
  if (!pane_id) {
    return std::nullopt;
  }
  return GetPane(*pane_id);
}

content::WebContents* AgentPaneManager::GetWebContents(
    std::string_view pane_id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = panes_.find(pane_id);
  if (it == panes_.end()) {
    return nullptr;
  }
  return it->second->web_contents;
}

void AgentPaneManager::RemovePanesForAgent(
    const extensions::ExtensionId& agent_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!in_host_call_);
  if (is_shutdown_) {
    return;
  }
  std::vector<std::string> pane_ids;
  for (const auto& [id, entry] : panes_) {
    if (entry->agent_id == agent_id) {
      pane_ids.push_back(id);
    }
  }
  for (const std::string& pane_id : pane_ids) {
    if (is_shutdown_) {
      return;
    }
    ClosePaneInternal(pane_id, AgentPaneChangeReason::kApi);
  }
}

void AgentPaneManager::Shutdown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!in_host_call_);
  profile_observation_.Reset();
  if (is_shutdown_) {
    return;
  }
  is_shutdown_ = true;
  tab_to_pane_id_.clear();
  web_contents_to_pane_id_.clear();

  base::flat_map<std::string, std::unique_ptr<PaneEntry>, std::less<>>
      local_panes = std::move(panes_);
  panes_.clear();

  for (auto& [pane_id, entry] : local_panes) {
    BrowserWindowInterface* cobrowse_window = entry->cobrowse_window;
    ClearCobrowseWindow(*entry);
    if (entry->owned_web_contents) {
      DetachFromHost(cobrowse_window, entry->web_contents);
      entry->web_contents = nullptr;
      entry->owned_web_contents.reset();
    } else {
      entry->web_contents = nullptr;
    }
  }
}

void AgentPaneManager::AddObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observers_.AddObserver(observer);
}

void AgentPaneManager::RemoveObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observers_.RemoveObserver(observer);
}

void AgentPaneManager::OnProfileWillBeDestroyed(Profile* profile) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_EQ(profile, profile_);
  Shutdown();
}

// static
bool AgentPaneManager::IsUrlAllowedForAgent(const Agent& agent,
                                            const GURL& url) {
  if (!url.is_valid()) {
    return false;
  }
  if (url.SchemeIs(extensions::kExtensionScheme) &&
      url.host() == agent.extension_id) {
    return true;
  }
  if (url.SchemeIsHTTPOrHTTPS() && agent.website_url.is_valid() &&
      agent.website_url.SchemeIsHTTPOrHTTPS() &&
      url::IsSameOriginWith(url, agent.website_url)) {
    return true;
  }
  return false;
}

base::expected<std::pair<BrowserWindowInterface*, std::vector<tabs::TabHandle>>,
               std::string>
AgentPaneManager::ValidateTargetTabs(
    const std::vector<tabs::TabHandle>& target_tabs) const {
  BrowserWindowInterface* common_window = nullptr;
  base::flat_set<tabs::TabHandle> seen;
  std::vector<tabs::TabHandle> deduplicated;
  deduplicated.reserve(target_tabs.size());

  for (tabs::TabHandle handle : target_tabs) {
    if (handle == tabs::TabHandle::Null()) {
      return base::unexpected("Invalid target tab handle.");
    }
    tabs::TabInterface* tab = handle.Get();
    if (!tab) {
      return base::unexpected("Target tab does not exist.");
    }
    BrowserWindowInterface* window = tab->GetBrowserWindowInterface();
    if (!IsEligibleWindow(window)) {
      return base::unexpected(
          "Target tab is not in an eligible browser window.");
    }
    if (!common_window) {
      common_window = window;
    } else if (common_window != window) {
      return base::unexpected(
          "All target tabs must belong to the same browser window.");
    }
    if (seen.insert(handle).second) {
      deduplicated.push_back(handle);
    }
  }

  return std::make_pair(common_window, std::move(deduplicated));
}

bool AgentPaneManager::IsEligibleWindow(
    const BrowserWindowInterface* window) const {
  if (!window || window->GetProfile() != profile_ ||
      window->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
      window->IsDeleteScheduled()) {
    return false;
  }
  const TabStripModel* tab_strip = window->GetTabStripModel();
  if (!tab_strip || tab_strip->closing_all()) {
    return false;
  }
  return tab_strip->delegate() && tab_strip->delegate()->IsTabStripEditable();
}

void AgentPaneManager::SetCobrowseWindow(PaneEntry& entry,
                                         BrowserWindowInterface* window) {
  CHECK(window);
  if (entry.cobrowse_window == window) {
    return;
  }
  entry.cobrowse_window = window;
  entry.cobrowse_window_did_close_subscription =
      window->RegisterBrowserDidClose(
          base::BindRepeating(&AgentPaneManager::OnCobrowseWindowDidClose,
                              base::Unretained(this), entry.pane_id));
}

void AgentPaneManager::ClearCobrowseWindow(PaneEntry& entry) {
  entry.cobrowse_window_did_close_subscription = {};
  entry.cobrowse_window = nullptr;
}

void AgentPaneManager::OnCobrowseWindowDidClose(
    const std::string& pane_id,
    BrowserWindowInterface* browser) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!in_host_call_);
  CHECK(!is_shutdown_);
  auto it = panes_.find(pane_id);
  CHECK(it != panes_.end());
  PaneEntry& entry = *it->second;
  CHECK_EQ(entry.cobrowse_window, browser);

  const AgentPaneMode previous_mode = entry.mode;
  ClearBoundTabs(entry);
  ClearCobrowseWindow(entry);
  entry.mode = AgentPaneMode::kHidden;
  entry.window_id.reset();
  DetachFromHost(browser, entry.web_contents);

  AgentPanePresentationChange change;
  change.pane_id = entry.pane_id;
  change.agent_id = entry.agent_id;
  change.previous_mode = previous_mode;
  change.new_mode = AgentPaneMode::kHidden;
  change.reason = AgentPaneChangeReason::kUserAction;
  change.pane = BuildPaneInfo(entry);
  observers_.Notify(&Observer::OnPanePresentationChanged, change);
}

void AgentPaneManager::DetachFromHost(BrowserWindowInterface* window,
                                      content::WebContents* web_contents) {
  CHECK(web_contents);
  if (!window) {
    return;
  }
  if (AgentPaneHost* host = AgentPaneHost::From(window)) {
    base::AutoReset<bool> guard(&in_host_call_, true);
    host->DetachPaneWebContents(web_contents);
  }
}

void AgentPaneManager::SyncHost(BrowserWindowInterface* window) {
  CHECK(!is_shutdown_);
  if (!window) {
    return;
  }
  if (AgentPaneHost* host = AgentPaneHost::From(window)) {
    base::AutoReset<bool> guard(&in_host_call_, true);
    host->SyncSidePanelToActiveTab();
  }
}

AgentPaneInfo AgentPaneManager::BuildPaneInfo(const PaneEntry& entry) const {
  AgentPaneInfo info;
  info.pane_id = entry.pane_id;
  info.agent_id = entry.agent_id;
  info.conversation_id = entry.conversation_id;
  info.url = ResolveLiveUrl(entry.web_contents, entry.initial_url);
  info.mode = entry.mode;
  info.window_id = entry.window_id;
  info.target_tabs = entry.target_tabs;
  return info;
}

void AgentPaneManager::DisplaceExistingBindings(
    const std::vector<tabs::TabHandle>& target_tabs,
    std::string_view skip_pane_id,
    std::vector<AgentPanePresentationChange>& out_changes,
    base::flat_set<BrowserWindowInterface*>& out_affected_windows) {
  base::flat_map<std::string, std::vector<tabs::TabHandle>> affected_panes;
  for (tabs::TabHandle tab : target_tabs) {
    auto it = tab_to_pane_id_.find(tab);
    if (it != tab_to_pane_id_.end() && it->second != skip_pane_id) {
      affected_panes[it->second].push_back(tab);
    }
  }

  for (const auto& [displaced_pane_id, displaced_tabs] : affected_panes) {
    auto pane_it = panes_.find(displaced_pane_id);
    CHECK(pane_it != panes_.end());
    PaneEntry& displaced = *pane_it->second;
    CHECK_EQ(displaced.mode, AgentPaneMode::kCobrowse);
    CHECK(displaced.cobrowse_window);
    const AgentPaneMode previous_mode = displaced.mode;
    BrowserWindowInterface* displaced_window = displaced.cobrowse_window;
    out_affected_windows.insert(displaced_window);

    for (tabs::TabHandle tab : displaced_tabs) {
      std::erase(displaced.target_tabs, tab);
      auto reverse_it = tab_to_pane_id_.find(tab);
      if (reverse_it != tab_to_pane_id_.end() &&
          reverse_it->second == displaced_pane_id) {
        tab_to_pane_id_.erase(reverse_it);
      }
    }

    if (displaced.target_tabs.empty()) {
      ClearCobrowseWindow(displaced);
      displaced.mode = AgentPaneMode::kHidden;
      displaced.window_id.reset();
      DetachFromHost(displaced_window, displaced.web_contents);
    }

    AgentPanePresentationChange change;
    change.pane_id = displaced.pane_id;
    change.agent_id = displaced.agent_id;
    change.previous_mode = previous_mode;
    change.new_mode = displaced.mode;
    change.reason = AgentPaneChangeReason::kBindingReplaced;
    change.pane = BuildPaneInfo(displaced);
    out_changes.push_back(std::move(change));
  }
}

void AgentPaneManager::ClearBoundTabs(PaneEntry& entry) {
  for (tabs::TabHandle tab : entry.target_tabs) {
    auto it = tab_to_pane_id_.find(tab);
    if (it != tab_to_pane_id_.end() && it->second == entry.pane_id) {
      tab_to_pane_id_.erase(it);
    }
  }
  entry.target_tabs.clear();
}

void AgentPaneManager::InstallBoundTabs(
    PaneEntry& entry,
    const std::vector<tabs::TabHandle>& target_tabs) {
  entry.target_tabs = target_tabs;
  for (tabs::TabHandle handle : target_tabs) {
    tab_to_pane_id_[handle] = entry.pane_id;
  }
}

bool AgentPaneManager::ClosePaneInternal(std::string_view pane_id,
                                         AgentPaneChangeReason reason) {
  auto it = panes_.find(pane_id);
  if (it == panes_.end()) {
    return false;
  }

  std::unique_ptr<PaneEntry> entry = std::move(it->second);
  panes_.erase(it);

  const AgentPaneMode previous_mode = entry->mode;
  const GURL last_url = ResolveLiveUrl(entry->web_contents, entry->initial_url);
  BrowserWindowInterface* old_window = entry->cobrowse_window;

  ClearBoundTabs(*entry);
  ClearCobrowseWindow(*entry);
  web_contents_to_pane_id_.erase(entry->web_contents);

  DetachFromHost(old_window, entry->web_contents);
  entry->web_contents = nullptr;
  entry->owned_web_contents.reset();
  SyncHost(old_window);

  AgentPanePresentationChange change;
  change.pane_id = entry->pane_id;
  change.agent_id = entry->agent_id;
  change.previous_mode = previous_mode;
  change.new_mode = AgentPaneMode::kClosed;
  change.reason = reason;
  change.pane.pane_id = entry->pane_id;
  change.pane.agent_id = entry->agent_id;
  change.pane.conversation_id = entry->conversation_id;
  change.pane.url = last_url;
  change.pane.mode = AgentPaneMode::kClosed;
  observers_.Notify(&Observer::OnPanePresentationChanged, change);
  return true;
}

}  // namespace agents
