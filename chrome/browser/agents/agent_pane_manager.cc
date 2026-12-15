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

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/map_util.h"
#include "base/unguessable_token.h"
#include "chrome/browser/profiles/profile.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/view_type_utils.h"
#include "extensions/common/constants.h"
#include "extensions/common/mojom/view_type.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/origin.h"

namespace agents {

namespace {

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

  // Owned `WebContents` for this pane.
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
  if (options.mode != AgentPaneMode::kHidden) {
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

  const std::string pane_id = entry->pane_id;
  content::WebContents* raw_web_contents = entry->web_contents;
  AgentPaneInfo info = BuildPaneInfo(*entry);
  web_contents_to_pane_id_.emplace(raw_web_contents, pane_id);
  panes_.emplace(pane_id, std::move(entry));

  observers_.Notify(&Observer::OnPaneCreated, info);
  return info;
}

base::expected<void, std::string> AgentPaneManager::ClosePane(
    const extensions::ExtensionId& agent_id,
    std::string_view pane_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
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
  profile_observation_.Reset();
  if (is_shutdown_) {
    return;
  }
  is_shutdown_ = true;
  web_contents_to_pane_id_.clear();

  base::flat_map<std::string, std::unique_ptr<PaneEntry>, std::less<>>
      local_panes = std::move(panes_);
  panes_.clear();

  for (auto& [pane_id, entry] : local_panes) {
    entry->web_contents = nullptr;
    entry->owned_web_contents.reset();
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

AgentPaneInfo AgentPaneManager::BuildPaneInfo(const PaneEntry& entry) const {
  AgentPaneInfo info;
  info.pane_id = entry.pane_id;
  info.agent_id = entry.agent_id;
  info.conversation_id = entry.conversation_id;
  info.url = ResolveLiveUrl(entry.web_contents, entry.initial_url);
  info.mode = entry.mode;
  return info;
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

  if (entry->web_contents) {
    web_contents_to_pane_id_.erase(entry->web_contents);
  }

  entry->web_contents = nullptr;
  entry->owned_web_contents.reset();

  if (is_shutdown_) {
    return true;
  }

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
