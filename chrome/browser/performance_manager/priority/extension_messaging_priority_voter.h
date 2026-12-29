// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PERFORMANCE_MANAGER_PRIORITY_EXTENSION_MESSAGING_PRIORITY_VOTER_H_
#define CHROME_BROWSER_PERFORMANCE_MANAGER_PRIORITY_EXTENSION_MESSAGING_PRIORITY_VOTER_H_

#include <map>
#include <optional>
#include <utility>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/unguessable_token.h"
#include "components/performance_manager/public/graph/frame_node.h"
#include "components/performance_manager/public/graph/graph_registered.h"
#include "components/performance_manager/public/graph/worker_node.h"
#include "components/performance_manager/public/priority/priority.h"
#include "components/performance_manager/public/priority/priority_voting_system.h"
#include "extensions/common/extension_id.h"

namespace performance_manager::priority {

// Temporarily propagates the priority of frames that message an extension
// service worker to that worker for
// `features::kExtensionMessagingPriorityBoostDuration`, refreshed on each new
// channel open or opener message, but not on replies (crbug.com/597521283).
//
// Like `InheritClientPriorityVoter`, this inherits each frame's aggregated
// priority and omits `kBestEffort` votes. Senders are tracked here rather than
// in `WorkerNode::GetClientFrames()`, which only holds controllees.
//
// Created at startup if `features::kExtensionMessagingPriorityVoter` is
// enabled, and owned by `PriorityVotingSystem` until the graph is torn down.
class ExtensionMessagingPriorityVoter
    : public GraphRegisteredImpl<ExtensionMessagingPriorityVoter>,
      public PriorityVoter,
      public FrameNodeObserver,
      public WorkerNodeObserver {
 public:
  static constexpr char kPriorityReason[] =
      "Priority inherited from messaging frame(s).";

  ExtensionMessagingPriorityVoter();
  ~ExtensionMessagingPriorityVoter() override;

  ExtensionMessagingPriorityVoter(const ExtensionMessagingPriorityVoter&) =
      delete;
  ExtensionMessagingPriorityVoter& operator=(
      const ExtensionMessagingPriorityVoter&) = delete;

  // Records or refreshes a lease from `frame_node` to the service worker(s) of
  // `target_extension_id` in `target_browser_context_id`. Retained across cold
  // starts until it expires so the worker gets the vote as soon as it is added.
  // `frame_node` must be non-null and in the observed graph; it is retained
  // until the lease expires or the node is removed.
  void OnFrameMessagedExtension(
      const FrameNode* frame_node,
      const base::UnguessableToken& target_browser_context_id,
      const extensions::ExtensionId& target_extension_id);

  // PriorityVoter:
  void InitializeOnGraph(Graph* graph, VotingChannel voting_channel) override;
  void TearDownOnGraph(Graph* graph) override;

  // FrameNodeObserver:
  void OnBeforeFrameNodeRemoved(const FrameNode* frame_node) override;
  void OnPriorityAndReasonChanged(
      const FrameNode* frame_node,
      const PriorityAndReason& previous_value) override;

  // WorkerNodeObserver:
  using WorkerNodeObserver::OnPriorityAndReasonChanged;
  void OnBeforeWorkerNodeAdded(
      const WorkerNode* worker_node,
      const ProcessNode* pending_process_node) override;
  void OnBeforeWorkerNodeRemoved(const WorkerNode* worker_node) override;

  VoterId voter_id() const { return voting_channel_.voter_id(); }

 private:
  using TargetKey = std::pair<base::UnguessableToken, extensions::ExtensionId>;
  using FrameLeases = base::flat_map<raw_ptr<const FrameNode>, base::TimeTicks>;

  static TargetKey GetTargetKey(const WorkerNode* worker_node);
  static std::optional<Vote> ComputeVote(const FrameLeases& frame_leases);

  void UpdateVotes(const TargetKey& key, const std::optional<Vote>& vote);
  void ExpireLeases();

  VotingChannel voting_channel_;

  // Live extension service workers per target. Usually one, but workers can
  // briefly overlap during updates, and extension pages can register more via
  // `navigator.serviceWorker.register()`.
  std::map<TargetKey, base::flat_set<raw_ptr<const WorkerNode>>> workers_;

  // Active sender-frame lease deadlines, keyed only by targets with at least
  // one unexpired lease.
  std::map<TargetKey, FrameLeases> leases_;

  // Triggers the next check for expired `leases_`. Refreshing a lease leaves an
  // earlier timer running, so it can fire before any lease has expired.
  base::OneShotTimer expiration_timer_;
};

}  // namespace performance_manager::priority

#endif  // CHROME_BROWSER_PERFORMANCE_MANAGER_PRIORITY_EXTENSION_MESSAGING_PRIORITY_VOTER_H_
