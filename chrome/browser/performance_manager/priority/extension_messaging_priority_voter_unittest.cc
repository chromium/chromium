// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/performance_manager/priority/extension_messaging_priority_voter.h"

#include "base/process/process.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "chrome/common/chrome_features.h"
#include "components/performance_manager/graph/frame_node_impl.h"
#include "components/performance_manager/graph/process_node_impl.h"
#include "components/performance_manager/graph/worker_node_impl.h"
#include "components/performance_manager/test_support/graph_test_harness.h"
#include "components/performance_manager/test_support/mock_graphs.h"
#include "components/performance_manager/test_support/voting.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace performance_manager::priority {

namespace {

using DummyVoteObserver = voting::test::DummyVoteObserver<Vote>;
using Priority = base::Process::Priority;

constexpr char kExtensionIdA[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char kExtensionUrlA[] =
    "chrome-extension://aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/sw.js";
constexpr char kExtensionUrlB[] =
    "chrome-extension://bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb/sw.js";
constexpr char kReason[] = "test reason";

class ExtensionMessagingPriorityVoterTest : public GraphTestHarness {
 public:
  ExtensionMessagingPriorityVoterTest() {
    // The clock advances in these tests assume a 5 second boost.
    feature_list_.InitAndEnableFeatureWithParameters(
        ::features::kExtensionMessagingPriorityVoter,
        {{::features::kExtensionMessagingPriorityBoostDuration.name, "5s"}});
  }

  void SetUp() override {
    GraphTestHarness::SetUp();
    voter_.InitializeOnGraph(graph(), observer_.BuildVotingChannel());
  }

  void TearDown() override {
    voter_.TearDownOnGraph(graph());
    GraphTestHarness::TearDown();
  }

 protected:
  TestNodeWrapper<WorkerNodeImpl> CreateWorker(
      ProcessNodeImpl* process,
      const base::UnguessableToken& context_id,
      const char* url = kExtensionUrlA,
      WorkerNode::WorkerType type = WorkerNode::WorkerType::kService) {
    blink::WorkerToken token =
        type == WorkerNode::WorkerType::kService
            ? blink::WorkerToken(blink::ServiceWorkerToken())
            : blink::WorkerToken(blink::SharedWorkerToken());
    return CreateNode<WorkerNodeImpl>(type, process, context_id, token,
                                      url::Origin::Create(GURL(url)));
  }

  void NotifyMessage(const FrameNode* frame) {
    voter_.OnFrameMessagedExtension(frame, context_a_, kExtensionIdA);
  }

  bool HasVote(const WorkerNode* worker, Priority priority) const {
    return observer_.HasVote(voter_.voter_id(), worker, priority,
                             ExtensionMessagingPriorityVoter::kPriorityReason);
  }

  const base::UnguessableToken context_a_ = base::UnguessableToken::Create();
  const base::UnguessableToken context_b_ = base::UnguessableToken::Create();
  DummyVoteObserver observer_;
  ExtensionMessagingPriorityVoter voter_;

 private:
  base::test::ScopedFeatureList feature_list_;
};

}  // namespace

// The worker's vote follows the priority of the frame that messaged it.
TEST_F(ExtensionMessagingPriorityVoterTest, InheritsFramePriority) {
  MockSinglePageInSingleProcessGraph mock_graph(graph());
  auto worker = CreateWorker(mock_graph.process.get(), context_a_);

  // Default kBestEffort frame casts no vote, but keeps a lease.
  NotifyMessage(mock_graph.frame.get());
  EXPECT_EQ(observer_.GetVoteCount(), 0u);

  mock_graph.frame->SetPriorityAndReason({Priority::kUserVisible, kReason});
  EXPECT_TRUE(HasVote(worker.get(), Priority::kUserVisible));

  mock_graph.frame->SetPriorityAndReason({Priority::kUserBlocking, kReason});
  EXPECT_TRUE(HasVote(worker.get(), Priority::kUserBlocking));

  mock_graph.frame->SetPriorityAndReason({Priority::kUserBlocking, "other"});
  EXPECT_TRUE(HasVote(worker.get(), Priority::kUserBlocking));

  mock_graph.frame->SetPriorityAndReason({Priority::kBestEffort, kReason});
  EXPECT_EQ(observer_.GetVoteCount(), 0u);
}

// A message sent before the worker exists boosts it once it is added, but only
// until the lease expires.
TEST_F(ExtensionMessagingPriorityVoterTest, ColdStart) {
  MockSinglePageInSingleProcessGraph mock_graph(graph());
  mock_graph.frame->SetPriorityAndReason({Priority::kUserBlocking, kReason});

  NotifyMessage(mock_graph.frame.get());
  EXPECT_EQ(observer_.GetVoteCount(), 0u);

  AdvanceClock(base::Seconds(2));
  auto worker = CreateWorker(mock_graph.process.get(), context_a_);
  EXPECT_TRUE(HasVote(worker.get(), Priority::kUserBlocking));

  AdvanceClock(base::Seconds(3));
  EXPECT_EQ(observer_.GetVoteCount(), 0u);

  auto late_worker = CreateWorker(mock_graph.process.get(), context_a_);
  EXPECT_EQ(observer_.GetVoteCount(), 0u);
}

// `MessageService` notifies again once a cold-started worker is running. That
// restarts the window, so startup latency does not use it up.
TEST_F(ExtensionMessagingPriorityVoterTest, ColdStartRefreshRestartsWindow) {
  MockSinglePageInSingleProcessGraph mock_graph(graph());
  mock_graph.frame->SetPriorityAndReason({Priority::kUserBlocking, kReason});

  // t=0: frame leased until t=5s, before the worker exists.
  NotifyMessage(mock_graph.frame.get());

  // t=2s: worker starts; the second notification extends the lease to t=7s.
  AdvanceClock(base::Seconds(2));
  auto worker = CreateWorker(mock_graph.process.get(), context_a_);
  NotifyMessage(mock_graph.frame.get());
  EXPECT_TRUE(HasVote(worker.get(), Priority::kUserBlocking));

  // t=5s: the original lease would have expired.
  AdvanceClock(base::Seconds(3));
  EXPECT_TRUE(HasVote(worker.get(), Priority::kUserBlocking));

  // t=7s: the refreshed lease expires.
  AdvanceClock(base::Seconds(2) - base::Milliseconds(1));
  EXPECT_TRUE(HasVote(worker.get(), Priority::kUserBlocking));
  AdvanceClock(base::Milliseconds(1));
  EXPECT_EQ(observer_.GetVoteCount(), 0u);
}

// The worker takes the highest priority among its leased frames, and each lease
// is refreshed and expires independently.
TEST_F(ExtensionMessagingPriorityVoterTest,
       MultipleFramesRefreshAndExpiration) {
  MockSinglePageWithMultipleProcessesGraph mock_graph(graph());
  mock_graph.frame->SetPriorityAndReason({Priority::kUserVisible, kReason});
  mock_graph.child_frame->SetPriorityAndReason(
      {Priority::kUserBlocking, kReason});
  auto worker = CreateWorker(mock_graph.process.get(), context_a_);

  // t=0: frame leased until t=5s.
  NotifyMessage(mock_graph.frame.get());
  EXPECT_TRUE(HasVote(worker.get(), Priority::kUserVisible));

  // t=2s: child_frame leased until t=7s; worker takes the higher priority.
  AdvanceClock(base::Seconds(2));
  NotifyMessage(mock_graph.child_frame.get());
  EXPECT_TRUE(HasVote(worker.get(), Priority::kUserBlocking));

  // t=4s: refresh frame (the earlier deadline) to t=9s.
  AdvanceClock(base::Seconds(2));
  NotifyMessage(mock_graph.frame.get());

  // t=5s: initial timer fires, but neither lease has expired.
  AdvanceClock(base::Seconds(1));
  EXPECT_TRUE(HasVote(worker.get(), Priority::kUserBlocking));

  // t=7s: child_frame expires; falls back to frame.
  AdvanceClock(base::Seconds(2));
  EXPECT_TRUE(HasVote(worker.get(), Priority::kUserVisible));

  // t=9s: frame's refreshed lease expires.
  AdvanceClock(base::Seconds(2) - base::Milliseconds(1));
  EXPECT_TRUE(HasVote(worker.get(), Priority::kUserVisible));
  AdvanceClock(base::Milliseconds(1));
  EXPECT_EQ(observer_.GetVoteCount(), 0u);
}

// Removing a worker clears its own vote but keeps the lease, so overlapping and
// restarted workers still inherit the priority.
TEST_F(ExtensionMessagingPriorityVoterTest,
       WorkerRemovalKeepsLeaseForSiblingAndRestart) {
  MockSinglePageInSingleProcessGraph mock_graph(graph());
  mock_graph.frame->SetPriorityAndReason({Priority::kUserBlocking, kReason});

  auto worker_1 = CreateWorker(mock_graph.process.get(), context_a_);
  NotifyMessage(mock_graph.frame.get());
  auto worker_2 = CreateWorker(mock_graph.process.get(), context_a_);
  EXPECT_EQ(observer_.GetVoteCount(), 2u);

  worker_1.reset();
  EXPECT_EQ(observer_.GetVoteCount(), 1u);
  EXPECT_TRUE(HasVote(worker_2.get(), Priority::kUserBlocking));

  worker_2.reset();
  EXPECT_EQ(observer_.GetVoteCount(), 0u);

  AdvanceClock(base::Seconds(1));
  auto worker_3 = CreateWorker(mock_graph.process.get(), context_a_);
  EXPECT_TRUE(HasVote(worker_3.get(), Priority::kUserBlocking));
}

// Removing a frame drops its lease right away and leaves other frames' leases.
TEST_F(ExtensionMessagingPriorityVoterTest, FrameRemovalClearsItsLease) {
  MockSinglePageWithMultipleProcessesGraph mock_graph(graph());
  mock_graph.frame->SetPriorityAndReason({Priority::kUserVisible, kReason});
  mock_graph.child_frame->SetPriorityAndReason(
      {Priority::kUserBlocking, kReason});
  auto worker = CreateWorker(mock_graph.process.get(), context_a_);

  NotifyMessage(mock_graph.frame.get());
  NotifyMessage(mock_graph.child_frame.get());
  EXPECT_TRUE(HasVote(worker.get(), Priority::kUserBlocking));

  mock_graph.child_frame.reset();
  EXPECT_TRUE(HasVote(worker.get(), Priority::kUserVisible));

  mock_graph.frame.reset();
  EXPECT_EQ(observer_.GetVoteCount(), 0u);
}

// Only service workers of the messaged extension, in the messaged browser
// context, are boosted.
TEST_F(ExtensionMessagingPriorityVoterTest,
       IsolatesByContextExtensionAndWorkerType) {
  MockSinglePageInSingleProcessGraph mock_graph(graph());
  mock_graph.frame->SetPriorityAndReason({Priority::kUserBlocking, kReason});
  ProcessNodeImpl* process = mock_graph.process.get();

  auto matching = CreateWorker(process, context_a_);
  auto other_context = CreateWorker(process, context_b_);
  auto other_extension = CreateWorker(process, context_a_, kExtensionUrlB);
  auto shared_worker = CreateWorker(process, context_a_, kExtensionUrlA,
                                    WorkerNode::WorkerType::kShared);
  auto web_worker =
      CreateWorker(process, context_a_, "https://example.com/sw.js");

  NotifyMessage(mock_graph.frame.get());
  EXPECT_EQ(observer_.GetVoteCount(), 1u);
  EXPECT_TRUE(HasVote(matching.get(), Priority::kUserBlocking));
}

}  // namespace performance_manager::priority
