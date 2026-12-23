// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/performance_manager/priority/extension_messaging_priority_voter.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/process/process.h"
#include "chrome/browser/performance_manager/public/extension_messaging_priority_policy.h"
#include "chrome/common/chrome_features.h"
#include "components/performance_manager/public/graph/graph.h"
#include "components/performance_manager/public/performance_manager.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/render_frame_host.h"
#include "extensions/common/constants.h"
#include "url/origin.h"

namespace performance_manager::priority {

namespace {

bool IsExtensionServiceWorker(const WorkerNode* worker_node) {
  return worker_node->GetWorkerType() == WorkerNode::WorkerType::kService &&
         worker_node->GetOrigin().scheme() == extensions::kExtensionScheme;
}

}  // namespace

void OnFrameMessagedExtensionServiceWorker(
    const content::GlobalRenderFrameHostToken& source_frame_token,
    const base::UnguessableToken& target_browser_context_id,
    const extensions::ExtensionId& target_extension_id) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!base::FeatureList::IsEnabled(
          ::features::kExtensionMessagingPriorityVoter)) {
    return;
  }
  auto* voter = ExtensionMessagingPriorityVoter::GetFromGraph();
  // Not registered in unit tests that don't initialize browser
  // `PerformanceManager` voters.
  if (!voter) {
    return;
  }
  content::RenderFrameHost* source_frame =
      content::RenderFrameHost::FromFrameToken(source_frame_token);
  if (!source_frame || !source_frame->IsRenderFrameLive()) {
    return;
  }
  if (base::WeakPtr<FrameNode> frame_node =
          PerformanceManager::GetFrameNodeForRenderFrameHost(source_frame)) {
    voter->OnFrameMessagedExtension(frame_node.get(), target_browser_context_id,
                                    target_extension_id);
  }
}

// static
const char ExtensionMessagingPriorityVoter::kPriorityReason[] =
    "Priority inherited from messaging frame(s).";

ExtensionMessagingPriorityVoter::ExtensionMessagingPriorityVoter() = default;
ExtensionMessagingPriorityVoter::~ExtensionMessagingPriorityVoter() = default;

void ExtensionMessagingPriorityVoter::OnFrameMessagedExtension(
    const FrameNode* frame_node,
    const base::UnguessableToken& target_browser_context_id,
    const extensions::ExtensionId& target_extension_id) {
  CHECK(frame_node);
  const base::TimeDelta duration =
      ::features::kExtensionMessagingPriorityBoostDuration.Get();
  if (!duration.is_positive()) {
    return;
  }

  const base::TimeTicks deadline = base::TimeTicks::Now() + duration;
  const TargetKey key(target_browser_context_id, target_extension_id);
  FrameLeases& frame_leases = leases_[key];
  if (frame_leases.insert_or_assign(frame_node, deadline).second) {
    UpdateVotes(key, ComputeVote(frame_leases));
  }

  // Leave an earlier timer running to avoid churn during message bursts.
  if (!expiration_timer_.IsRunning() ||
      deadline < expiration_timer_.desired_run_time()) {
    expiration_timer_.Start(FROM_HERE, duration, this,
                            &ExtensionMessagingPriorityVoter::ExpireLeases);
  }
}

void ExtensionMessagingPriorityVoter::InitializeOnGraph(
    Graph* graph,
    VotingChannel voting_channel) {
  CHECK(graph->HasOnlySystemNode());
  voting_channel_ = std::move(voting_channel);
  graph->RegisterObject(this);
  graph->AddFrameNodeObserver(this);
  graph->AddWorkerNodeObserver(this);
}

void ExtensionMessagingPriorityVoter::TearDownOnGraph(Graph* graph) {
  CHECK(workers_.empty());
  CHECK(leases_.empty());
  expiration_timer_.Stop();
  graph->RemoveWorkerNodeObserver(this);
  graph->RemoveFrameNodeObserver(this);
  graph->UnregisterObject(this);
  voting_channel_.Reset();
}

void ExtensionMessagingPriorityVoter::OnBeforeFrameNodeRemoved(
    const FrameNode* frame_node) {
  if (leases_.empty()) {
    return;
  }
  for (auto it = leases_.begin(); it != leases_.end();) {
    if (it->second.erase(frame_node)) {
      UpdateVotes(it->first, ComputeVote(it->second));
    }
    it = it->second.empty() ? leases_.erase(it) : std::next(it);
  }
  if (leases_.empty()) {
    expiration_timer_.Stop();
  }
}

void ExtensionMessagingPriorityVoter::OnPriorityAndReasonChanged(
    const FrameNode* frame_node,
    const PriorityAndReason& previous_value) {
  if (frame_node->GetPriorityAndReason().priority() ==
      previous_value.priority()) {
    return;
  }
  for (const auto& [key, frame_leases] : leases_) {
    if (frame_leases.contains(frame_node)) {
      UpdateVotes(key, ComputeVote(frame_leases));
    }
  }
}

void ExtensionMessagingPriorityVoter::OnBeforeWorkerNodeAdded(
    const WorkerNode* worker_node,
    const ProcessNode* pending_process_node) {
  if (!IsExtensionServiceWorker(worker_node)) {
    return;
  }
  const TargetKey key = GetTargetKey(worker_node);
  CHECK(workers_[key].insert(worker_node).second);
  if (auto it = leases_.find(key); it != leases_.end()) {
    if (std::optional<Vote> vote = ComputeVote(it->second)) {
      voting_channel_.SetVote(worker_node, *vote);
    }
  }
}

void ExtensionMessagingPriorityVoter::OnBeforeWorkerNodeRemoved(
    const WorkerNode* worker_node) {
  if (!IsExtensionServiceWorker(worker_node)) {
    return;
  }
  auto it = workers_.find(GetTargetKey(worker_node));
  CHECK(it != workers_.end());
  CHECK_EQ(it->second.erase(worker_node), 1u);
  if (it->second.empty()) {
    workers_.erase(it);
  }
  // Leave `leases_` intact so an overlapping update worker or a quick restart
  // still inherits the priority.

  voting_channel_.SetVote(worker_node, std::nullopt);
}

// static
ExtensionMessagingPriorityVoter::TargetKey
ExtensionMessagingPriorityVoter::GetTargetKey(const WorkerNode* worker_node) {
  return TargetKey(worker_node->GetBrowserContextID(),
                   worker_node->GetOrigin().host());
}

// static
std::optional<Vote> ExtensionMessagingPriorityVoter::ComputeVote(
    const FrameLeases& frame_leases) {
  base::Process::Priority max_priority = base::Process::Priority::kBestEffort;
  for (const auto& [frame_node, deadline] : frame_leases) {
    max_priority =
        std::max(max_priority, frame_node->GetPriorityAndReason().priority());
  }
  if (max_priority == base::Process::Priority::kBestEffort) {
    return std::nullopt;
  }
  return Vote(max_priority, kPriorityReason);
}

void ExtensionMessagingPriorityVoter::UpdateVotes(
    const TargetKey& key,
    const std::optional<Vote>& vote) {
  auto it = workers_.find(key);
  if (it == workers_.end()) {
    return;
  }
  for (const WorkerNode* worker_node : it->second) {
    voting_channel_.SetVote(worker_node, vote);
  }
}

void ExtensionMessagingPriorityVoter::ExpireLeases() {
  const base::TimeTicks now = base::TimeTicks::Now();
  std::optional<base::TimeTicks> next_deadline;
  for (auto it = leases_.begin(); it != leases_.end();) {
    const size_t erased = base::EraseIf(it->second, [&](const auto& entry) {
      if (entry.second <= now) {
        return true;
      }
      next_deadline =
          next_deadline ? std::min(*next_deadline, entry.second) : entry.second;
      return false;
    });
    if (erased) {
      UpdateVotes(it->first, ComputeVote(it->second));
    }
    it = it->second.empty() ? leases_.erase(it) : std::next(it);
  }
  if (next_deadline) {
    expiration_timer_.Start(FROM_HERE, *next_deadline - now, this,
                            &ExtensionMessagingPriorityVoter::ExpireLeases);
  }
}

}  // namespace performance_manager::priority
