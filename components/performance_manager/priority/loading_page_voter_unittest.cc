// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/performance_manager/priority/loading_page_voter.h"

#include "build/build_config.h"
#include "components/performance_manager/public/decorators/page_live_state_decorator.h"
#include "components/performance_manager/public/graph/graph.h"
#include "components/performance_manager/test_support/graph_test_harness.h"
#include "components/performance_manager/test_support/mock_graphs.h"
#include "components/performance_manager/test_support/voting.h"

namespace performance_manager::priority {

using DummyVoteObserver = voting::test::DummyVoteObserver<Vote>;

namespace {

class LoadingPageVoterTestBase : public GraphTestHarness {
 public:
  using Super = GraphTestHarness;

  explicit LoadingPageVoterTestBase(bool restrict_background_votes)
      : loading_page_voter_(restrict_background_votes) {}
  ~LoadingPageVoterTestBase() override = default;

  LoadingPageVoterTestBase(const LoadingPageVoterTestBase&) = delete;
  LoadingPageVoterTestBase& operator=(const LoadingPageVoterTestBase&) = delete;

  void SetUp() override {
    Super::SetUp();
    graph()->PassToGraph(std::make_unique<PageLiveStateDecorator>());
    loading_page_voter_.InitializeOnGraph(graph(),
                                          observer_.BuildVotingChannel());
  }

  void TearDown() override {
    loading_page_voter_.TearDownOnGraph(graph());
    Super::TearDown();
  }

  // Exposes the DummyVoteObserver to validate expectations.
  const DummyVoteObserver& observer() const { return observer_; }

  VoterId voter_id() const { return loading_page_voter_.voter_id(); }

  static void SetIsActiveTab(const PageNode* page_node, bool is_active_tab) {
    PageLiveStateDecorator::Data::GetOrCreateForPageNode(page_node)
        ->SetIsActiveTabForTesting(is_active_tab);
  }

 private:
  DummyVoteObserver observer_;
  LoadingPageVoter loading_page_voter_;
};

class LoadingPageVoterTest : public LoadingPageVoterTestBase {
 public:
  LoadingPageVoterTest()
      : LoadingPageVoterTestBase(/*restrict_background_votes=*/true) {}
};

// Fixture for tests of the original behavior (features::kPMLoadingPageVoter),
// where background loads are boosted during active tab loads.
class LoadingPageVoterV1Test : public LoadingPageVoterTestBase {
 public:
  LoadingPageVoterV1Test()
      : LoadingPageVoterTestBase(/*restrict_background_votes=*/false) {}
};

}  // namespace

// Tests that the LoadingPageVoter correctly casts a vote for the page when it
// is loading.
TEST_F(LoadingPageVoterTest, VoteIfLoading) {
  MockSinglePageWithMultipleProcessesGraph mock_graph(graph());
  auto* page_node = mock_graph.page.get();

  EXPECT_EQ(observer().GetVoteCount(), 0u);
  EXPECT_FALSE(observer().HasVote(voter_id(), page_node));

  mock_graph.page->SetLoadingState(PageNode::LoadingState::kLoading);

  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), page_node,
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  // Still voting when the navigation hasn't committed after the timeout.
  mock_graph.page->SetLoadingState(PageNode::LoadingState::kLoadingTimedOut);

  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), page_node,
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  mock_graph.page->SetLoadingState(PageNode::LoadingState::kLoading);

  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), page_node,
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  // Not voting when the page is busy after the load event.
  mock_graph.page->SetLoadingState(PageNode::LoadingState::kLoadedBusy);

  EXPECT_EQ(observer().GetVoteCount(), 0u);
  EXPECT_FALSE(observer().HasVote(voter_id(), page_node));

  // Finish loading.
  mock_graph.page->SetLoadingState(PageNode::LoadingState::kLoadedIdle);

  EXPECT_EQ(observer().GetVoteCount(), 0u);
  EXPECT_FALSE(observer().HasVote(voter_id(), page_node));
}

TEST_F(LoadingPageVoterTest, IdenticalPriorityNoCrash) {
  MockSinglePageWithMultipleProcessesGraph mock_graph(graph());
  auto& embedder_frame_node = mock_graph.frame;
  auto& embedder_child_frame = mock_graph.child_frame;

  PageLiveStateDecorator::Data::GetOrCreateForPageNode(mock_graph.page.get())
      ->SetIsActiveTabForTesting(true);

  auto embedded_page_node = CreateNode<PageNodeImpl>();
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(
      embedded_page_node.get());
  embedded_page_node->SetEmbedderFrameNode(embedder_frame_node.get());
  auto embedded_frame_node =
      CreateFrameNodeAutoId(mock_graph.process.get(), embedded_page_node.get());

  embedded_page_node->SetLoadingState(PageNode::LoadingState::kLoading);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), embedded_page_node.get(),
                                 base::Process::Priority::kUserBlocking,
                                 LoadingPageVoter::kPageIsLoadingReason));

  // Moving the embedded page to another frame in the same active tab page
  // should not crash due to identical ChangeVote calls.
  embedded_page_node->SetEmbedderFrameNode(embedder_child_frame.get());
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), embedded_page_node.get(),
                                 base::Process::Priority::kUserBlocking,
                                 LoadingPageVoter::kPageIsLoadingReason));
}

TEST_F(LoadingPageVoterTest, VoteWhenActiveTabAndLoading) {
  MockSinglePageWithMultipleProcessesGraph mock_graph(graph());
  auto* page_node = mock_graph.page.get();

  EXPECT_EQ(observer().GetVoteCount(), 0u);

  // Start loading while not the active tab -> votes kUserVisible.
  mock_graph.page->SetLoadingState(PageNode::LoadingState::kLoading);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), page_node,
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  // Become active tab -> priority upgrades to kUserBlocking.
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(page_node)
      ->SetIsActiveTabForTesting(true);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), page_node,
                                 base::Process::Priority::kUserBlocking,
                                 LoadingPageVoter::kPageIsLoadingReason));

  // Become inactive tab -> priority downgrades to kUserVisible.
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(page_node)
      ->SetIsActiveTabForTesting(false);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), page_node,
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  // Finish loading -> vote invalidated.
  mock_graph.page->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  EXPECT_EQ(observer().GetVoteCount(), 0u);
}

TEST_F(LoadingPageVoterTest, EmbeddedPageBoosted) {
  MockSinglePageWithMultipleProcessesGraph mock_graph(graph());
  auto& embedder_frame_node = mock_graph.frame;

  PageLiveStateDecorator::Data::GetOrCreateForPageNode(mock_graph.page.get())
      ->SetIsActiveTabForTesting(true);

  // Outer page is NOT loading.
  mock_graph.page->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  EXPECT_EQ(observer().GetVoteCount(), 0u);

  // Create an embedded page.
  auto embedded_page_node = CreateNode<PageNodeImpl>();
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(
      embedded_page_node.get());
  embedded_page_node->SetEmbedderFrameNode(embedder_frame_node.get());

  auto embedded_frame_node =
      CreateFrameNodeAutoId(mock_graph.process.get(), embedded_page_node.get());

  // Embedded page starts loading -> inherits active-tab status from
  // embedder root page, so it receives kUserBlocking vote.
  embedded_page_node->SetLoadingState(PageNode::LoadingState::kLoading);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), embedded_page_node.get(),
                                 base::Process::Priority::kUserBlocking,
                                 LoadingPageVoter::kPageIsLoadingReason));

  // Outer page becomes inactive -> embedded page priority downgrades to
  // kUserVisible.
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(mock_graph.page.get())
      ->SetIsActiveTabForTesting(false);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), embedded_page_node.get(),
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  // Outer page becomes active again -> embedded page priority upgrades to
  // kUserBlocking.
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(mock_graph.page.get())
      ->SetIsActiveTabForTesting(true);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), embedded_page_node.get(),
                                 base::Process::Priority::kUserBlocking,
                                 LoadingPageVoter::kPageIsLoadingReason));

  embedded_page_node->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  EXPECT_EQ(observer().GetVoteCount(), 0u);
}

TEST_F(LoadingPageVoterTest, EmbeddedPageInSubframeBoosted) {
  MockSinglePageWithMultipleProcessesGraph mock_graph(graph());
  auto& embedder_child_frame = mock_graph.child_frame;

  PageLiveStateDecorator::Data::GetOrCreateForPageNode(mock_graph.page.get())
      ->SetIsActiveTabForTesting(true);

  // Outer page is NOT loading.
  mock_graph.page->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  EXPECT_EQ(observer().GetVoteCount(), 0u);

  // Create an embedded page attached to a child frame (subframe).
  auto embedded_page_node = CreateNode<PageNodeImpl>();
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(
      embedded_page_node.get());
  embedded_page_node->SetEmbedderFrameNode(embedder_child_frame.get());

  auto embedded_frame_node =
      CreateFrameNodeAutoId(mock_graph.process.get(), embedded_page_node.get());

  // Embedded page starts loading -> inherits active-tab status from
  // embedder root page, so it receives kUserBlocking vote.
  embedded_page_node->SetLoadingState(PageNode::LoadingState::kLoading);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), embedded_page_node.get(),
                                 base::Process::Priority::kUserBlocking,
                                 LoadingPageVoter::kPageIsLoadingReason));

  // Outer page becomes inactive -> embedded page priority downgrades to
  // kUserVisible.
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(mock_graph.page.get())
      ->SetIsActiveTabForTesting(false);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), embedded_page_node.get(),
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  // Outer page becomes active again -> embedded page priority upgrades to
  // kUserBlocking.
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(mock_graph.page.get())
      ->SetIsActiveTabForTesting(true);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), embedded_page_node.get(),
                                 base::Process::Priority::kUserBlocking,
                                 LoadingPageVoter::kPageIsLoadingReason));

  embedded_page_node->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  EXPECT_EQ(observer().GetVoteCount(), 0u);
}

TEST_F(LoadingPageVoterTest, EmbeddedPageAttachedWhileLoading) {
  MockSinglePageWithMultipleProcessesGraph mock_graph(graph());
  auto& embedder_frame_node = mock_graph.frame;

  PageLiveStateDecorator::Data::GetOrCreateForPageNode(mock_graph.page.get())
      ->SetIsActiveTabForTesting(true);

  // Create an embedded page, initially unattached to the embedder frame.
  auto embedded_page_node = CreateNode<PageNodeImpl>();
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(
      embedded_page_node.get());

  auto embedded_frame_node =
      CreateFrameNodeAutoId(mock_graph.process.get(), embedded_page_node.get());

  // Embedded page starts loading before being attached to an embedder. Since
  // it is not yet an active tab, it receives kUserVisible.
  embedded_page_node->SetLoadingState(PageNode::LoadingState::kLoading);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), embedded_page_node.get(),
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  // Attach to embedder -> OnEmbedderFrameNodeChanged is called, re-evaluating
  // votes and assigning kUserBlocking from the active tab embedder root page.
  embedded_page_node->SetEmbedderFrameNode(embedder_frame_node.get());
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), embedded_page_node.get(),
                                 base::Process::Priority::kUserBlocking,
                                 LoadingPageVoter::kPageIsLoadingReason));

  embedded_page_node->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  EXPECT_EQ(observer().GetVoteCount(), 0u);
}

TEST_F(LoadingPageVoterTest, EmbedderFrameChangedWhenOuterPageNotLoading) {
  MockSinglePageWithMultipleProcessesGraph mock_graph(graph());
  auto& embedder_frame_node = mock_graph.frame;

  PageLiveStateDecorator::Data::GetOrCreateForPageNode(mock_graph.page.get())
      ->SetIsActiveTabForTesting(true);
  mock_graph.page->SetLoadingState(PageNode::LoadingState::kLoadedIdle);

  // Create an embedded page attached to the active tab embedder frame.
  auto embedded_page_node = CreateNode<PageNodeImpl>();
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(
      embedded_page_node.get());
  embedded_page_node->SetEmbedderFrameNode(embedder_frame_node.get());

  auto embedded_frame_node =
      CreateFrameNodeAutoId(mock_graph.process.get(), embedded_page_node.get());

  embedded_page_node->SetLoadingState(PageNode::LoadingState::kLoading);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), embedded_page_node.get(),
                                 base::Process::Priority::kUserBlocking,
                                 LoadingPageVoter::kPageIsLoadingReason));

  // Create another page node that is inactive and NOT loading.
  auto inactive_page_node = CreateNode<PageNodeImpl>();
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(
      inactive_page_node.get());
  inactive_page_node->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  auto inactive_frame_node =
      CreateFrameNodeAutoId(mock_graph.process.get(), inactive_page_node.get());

  // Attach embedded_page_node to inactive_frame_node. Even though
  // inactive_page_node is NOT loading, OnEmbedderFrameNodeChanged should update
  // embedded_page_node's vote (downgrading it to kUserVisible because the root
  // page is no longer the active tab).
  embedded_page_node->SetEmbedderFrameNode(inactive_frame_node.get());
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), embedded_page_node.get(),
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  embedded_page_node->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
}

TEST_F(LoadingPageVoterTest, SimultaneousOuterAndEmbeddedPageLoading) {
  MockSinglePageWithMultipleProcessesGraph mock_graph(graph());
  auto& outer_frame_node = mock_graph.frame;

  PageLiveStateDecorator::Data::GetOrCreateForPageNode(mock_graph.page.get())
      ->SetIsActiveTabForTesting(true);

  auto embedded_page_node = CreateNode<PageNodeImpl>();
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(
      embedded_page_node.get());
  embedded_page_node->SetEmbedderFrameNode(outer_frame_node.get());
  auto embedded_frame_node =
      CreateFrameNodeAutoId(mock_graph.process.get(), embedded_page_node.get());

  // Both outer page and embedded page start loading simultaneously.
  mock_graph.page->SetLoadingState(PageNode::LoadingState::kLoading);
  embedded_page_node->SetLoadingState(PageNode::LoadingState::kLoading);

  // Both the outer page and the embedded page get kUserBlocking.
  EXPECT_EQ(observer().GetVoteCount(), 2u);
  EXPECT_TRUE(observer().HasVote(voter_id(), mock_graph.page.get(),
                                 base::Process::Priority::kUserBlocking,
                                 LoadingPageVoter::kPageIsLoadingReason));
  EXPECT_TRUE(observer().HasVote(voter_id(), embedded_page_node.get(),
                                 base::Process::Priority::kUserBlocking,
                                 LoadingPageVoter::kPageIsLoadingReason));

  // Become inactive tab -> both the outer page and the embedded page downgrade
  // to kUserVisible.
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(mock_graph.page.get())
      ->SetIsActiveTabForTesting(false);
  EXPECT_EQ(observer().GetVoteCount(), 2u);
  EXPECT_TRUE(observer().HasVote(voter_id(), mock_graph.page.get(),
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));
  EXPECT_TRUE(observer().HasVote(voter_id(), embedded_page_node.get(),
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  mock_graph.page->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  embedded_page_node->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  EXPECT_EQ(observer().GetVoteCount(), 0u);
}

TEST_F(LoadingPageVoterTest, OnIsActiveTabChangedOnEmbeddedPageNoCrash) {
  MockSinglePageWithMultipleProcessesGraph mock_graph(graph());
  auto& outer_frame_node = mock_graph.frame;

  auto embedded_page_node = CreateNode<PageNodeImpl>();
  auto* data = PageLiveStateDecorator::Data::GetOrCreateForPageNode(
      embedded_page_node.get());
  embedded_page_node->SetEmbedderFrameNode(outer_frame_node.get());

  // Toggling IsActiveTab on an embedded page should safely return without
  // CHECK-crashing.
  data->SetIsActiveTabForTesting(true);
  data->SetIsActiveTabForTesting(false);
}

TEST_F(LoadingPageVoterTest, PageNodeRemovedWhileLoading) {
  MockSinglePageWithMultipleProcessesGraph mock_graph(graph());

  mock_graph.page->SetLoadingState(PageNode::LoadingState::kLoading);
  EXPECT_EQ(observer().GetVoteCount(), 1u);

  // In PerformanceManager, frames must leave the graph before their page node.
  mock_graph.child_frame.reset();
  mock_graph.frame.reset();
  mock_graph.page.reset();
  EXPECT_EQ(observer().GetVoteCount(), 0u);
}

TEST_F(LoadingPageVoterTest,
       NonUserOrBrowserInitiatedBackgroundLoadNotBoosted) {
  MockSinglePageWithMultipleProcessesGraph mock_graph(graph());
  auto* page_node = mock_graph.page.get();
  auto& frame_node = mock_graph.frame;

  // A background load that was not user- or browser-initiated should not
  // receive a kUserVisible boost.
  mock_graph.page->SetIsUserOrBrowserInitiatedLoad(false);
  mock_graph.page->SetLoadingState(PageNode::LoadingState::kLoading);
  EXPECT_EQ(observer().GetVoteCount(), 0u);

  // Adding a frame while loading in the background should also not vote.
  auto other_child_frame_node = graph()->CreateFrameNodeAutoId(
      mock_graph.process.get(), mock_graph.page.get(), frame_node.get());
  EXPECT_EQ(observer().GetVoteCount(), 0u);
  other_child_frame_node.reset();

  // Switching to the tab while it is still loading boosts it to kUserBlocking.
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(page_node)
      ->SetIsActiveTabForTesting(true);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), page_node,
                                 base::Process::Priority::kUserBlocking,
                                 LoadingPageVoter::kPageIsLoadingReason));

  // Switching away again removes the vote.
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(page_node)
      ->SetIsActiveTabForTesting(false);
  EXPECT_EQ(observer().GetVoteCount(), 0u);
}

// Tests that votes are updated when the initiator of an in-flight load changes
// (e.g. a new navigation supersedes the current one).
TEST_F(LoadingPageVoterTest, InitiatorChangesWhileLoading) {
  MockSinglePageWithMultipleProcessesGraph mock_graph(graph());
  auto* page_node = mock_graph.page.get();

  // Background user/browser-initiated load -> kUserVisible.
  mock_graph.page->SetLoadingState(PageNode::LoadingState::kLoading);
  EXPECT_EQ(observer().GetVoteCount(), 1u);

  // Superseded by an unsolicited renderer-initiated navigation -> no vote.
  mock_graph.page->SetIsUserOrBrowserInitiatedLoad(false);
  EXPECT_EQ(observer().GetVoteCount(), 0u);

  // Superseded again by a user/browser-initiated navigation -> kUserVisible.
  mock_graph.page->SetIsUserOrBrowserInitiatedLoad(true);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), page_node,
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  // In the active tab, the initiator doesn't matter.
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(page_node)
      ->SetIsActiveTabForTesting(true);
  mock_graph.page->SetIsUserOrBrowserInitiatedLoad(false);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), page_node,
                                 base::Process::Priority::kUserBlocking,
                                 LoadingPageVoter::kPageIsLoadingReason));

  mock_graph.page->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  EXPECT_EQ(observer().GetVoteCount(), 0u);

  // Changing the initiator while not loading has no effect.
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(page_node)
      ->SetIsActiveTabForTesting(false);
  mock_graph.page->SetIsUserOrBrowserInitiatedLoad(true);
  EXPECT_EQ(observer().GetVoteCount(), 0u);
}

// Tests that a background embedded page uses its own load initiator, not its
// root page's.
TEST_F(LoadingPageVoterTest, EmbeddedPageUsesOwnInitiator) {
  MockSinglePageWithMultipleProcessesGraph mock_graph(graph());
  auto& embedder_frame_node = mock_graph.frame;

  // The root page's most recent load was not user/browser-initiated.
  mock_graph.page->SetIsUserOrBrowserInitiatedLoad(false);

  auto embedded_page_node = CreateNode<PageNodeImpl>();
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(
      embedded_page_node.get());
  embedded_page_node->SetEmbedderFrameNode(embedder_frame_node.get());
  auto embedded_frame_node =
      CreateFrameNodeAutoId(mock_graph.process.get(), embedded_page_node.get());

  // The embedded page's own load is user/browser-initiated -> kUserVisible.
  embedded_page_node->SetLoadingState(PageNode::LoadingState::kLoading);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), embedded_page_node.get(),
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  // The embedded page's load becomes unsolicited -> no vote.
  embedded_page_node->SetIsUserOrBrowserInitiatedLoad(false);
  EXPECT_EQ(observer().GetVoteCount(), 0u);

  // The root page's initiator changing doesn't affect the embedded page.
  mock_graph.page->SetIsUserOrBrowserInitiatedLoad(true);
  EXPECT_EQ(observer().GetVoteCount(), 0u);

  embedded_page_node->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  EXPECT_EQ(observer().GetVoteCount(), 0u);
}

// Tests that background loads aren't boosted while a load is in progress in
// the active tab, and are boosted again once it's done.
TEST_F(LoadingPageVoterTest, BackgroundLoadsNotBoostedDuringActiveTabLoad) {
  auto active_page = CreateNode<PageNodeImpl>();
  SetIsActiveTab(active_page.get(), true);
  auto background_page = CreateNode<PageNodeImpl>();
  auto unsolicited_background_page = CreateNode<PageNodeImpl>();
  unsolicited_background_page->SetIsUserOrBrowserInitiatedLoad(false);

  // Boosted when no active tab is loading.
  background_page->SetLoadingState(PageNode::LoadingState::kLoading);
  unsolicited_background_page->SetLoadingState(
      PageNode::LoadingState::kLoading);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), background_page.get(),
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  // Not boosted while the active tab is loading.
  active_page->SetLoadingState(PageNode::LoadingState::kLoading);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), active_page.get(),
                                 base::Process::Priority::kUserBlocking,
                                 LoadingPageVoter::kPageIsLoadingReason));

  // Boosted again once the active tab finished loading. The unsolicited load
  // stays unboosted.
  active_page->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), background_page.get(),
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  background_page->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  unsolicited_background_page->SetLoadingState(
      PageNode::LoadingState::kLoadedIdle);
  EXPECT_EQ(observer().GetVoteCount(), 0u);
}

// Tests that background loads aren't boosted until all active tabs (e.g. one
// per window) finished loading.
TEST_F(LoadingPageVoterTest,
       BackgroundLoadsNotBoostedUntilAllActiveTabsLoaded) {
  auto active_page_1 = CreateNode<PageNodeImpl>();
  SetIsActiveTab(active_page_1.get(), true);
  auto active_page_2 = CreateNode<PageNodeImpl>();
  SetIsActiveTab(active_page_2.get(), true);
  auto background_page = CreateNode<PageNodeImpl>();

  active_page_1->SetLoadingState(PageNode::LoadingState::kLoading);
  active_page_2->SetLoadingState(PageNode::LoadingState::kLoading);
  background_page->SetLoadingState(PageNode::LoadingState::kLoading);
  EXPECT_EQ(observer().GetVoteCount(), 2u);
  EXPECT_FALSE(observer().HasVote(voter_id(), background_page.get()));

  active_page_1->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_FALSE(observer().HasVote(voter_id(), background_page.get()));

  active_page_2->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), background_page.get(),
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  background_page->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
}

// Tests that switching between two loading tabs stops boosting background
// loads again once the new tab is activated, even though the previous active
// tab is deactivated first.
TEST_F(LoadingPageVoterTest, SwitchingBetweenLoadingTabs) {
  auto page_1 = CreateNode<PageNodeImpl>();
  SetIsActiveTab(page_1.get(), true);
  auto page_2 = CreateNode<PageNodeImpl>();
  auto background_page = CreateNode<PageNodeImpl>();

  page_1->SetLoadingState(PageNode::LoadingState::kLoading);
  page_2->SetLoadingState(PageNode::LoadingState::kLoading);
  background_page->SetLoadingState(PageNode::LoadingState::kLoading);
  EXPECT_EQ(observer().GetVoteCount(), 1u);

  // Switch to the other loading tab, in the same order as the tab strip.
  // Deactivating the loading tab briefly boosts background loads, including
  // the previous active tab.
  SetIsActiveTab(page_1.get(), false);
  EXPECT_EQ(observer().GetVoteCount(), 3u);
  EXPECT_TRUE(observer().HasVote(voter_id(), page_1.get(),
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));
  // Activating the other loading tab stops boosting them again.
  SetIsActiveTab(page_2.get(), true);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), page_2.get(),
                                 base::Process::Priority::kUserBlocking,
                                 LoadingPageVoter::kPageIsLoadingReason));

  // Background loads are boosted once the new active tab finished loading.
  page_2->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  EXPECT_EQ(observer().GetVoteCount(), 2u);
  EXPECT_TRUE(observer().HasVote(voter_id(), page_1.get(),
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));
  EXPECT_TRUE(observer().HasVote(voter_id(), background_page.get(),
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  page_1->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  background_page->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
}

// Tests that closing a loading active tab boosts background loads.
TEST_F(LoadingPageVoterTest, ClosingLoadingActiveTab) {
  auto active_page = CreateNode<PageNodeImpl>();
  SetIsActiveTab(active_page.get(), true);
  auto background_page = CreateNode<PageNodeImpl>();

  active_page->SetLoadingState(PageNode::LoadingState::kLoading);
  background_page->SetLoadingState(PageNode::LoadingState::kLoading);
  EXPECT_EQ(observer().GetVoteCount(), 1u);

  active_page.reset();
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), background_page.get(),
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  background_page->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
}

// Tests that background loads aren't boosted while a page embedded in the
// active tab is loading.
TEST_F(LoadingPageVoterTest,
       BackgroundLoadsNotBoostedDuringEmbeddedPageLoadInActiveTab) {
  MockSinglePageWithMultipleProcessesGraph mock_graph(graph());
  SetIsActiveTab(mock_graph.page.get(), true);

  auto embedded_page_node = CreateNode<PageNodeImpl>();
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(
      embedded_page_node.get());
  embedded_page_node->SetEmbedderFrameNode(mock_graph.frame.get());
  auto embedded_frame_node =
      CreateFrameNodeAutoId(mock_graph.process.get(), embedded_page_node.get());

  auto background_page = CreateNode<PageNodeImpl>();
  background_page->SetLoadingState(PageNode::LoadingState::kLoading);
  EXPECT_EQ(observer().GetVoteCount(), 1u);

  embedded_page_node->SetLoadingState(PageNode::LoadingState::kLoading);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), embedded_page_node.get(),
                                 base::Process::Priority::kUserBlocking,
                                 LoadingPageVoter::kPageIsLoadingReason));
  EXPECT_FALSE(observer().HasVote(voter_id(), background_page.get()));

  embedded_page_node->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), background_page.get(),
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  background_page->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
}

// Tests that background loads are boosted again after an active tab load
// timed out, but that the active tab keeps its kUserBlocking vote.
TEST_F(LoadingPageVoterTest, BackgroundLoadsBoostedAfterActiveTabLoadTimeout) {
  const base::TimeDelta timeout = LoadingPageVoter::kActiveTabLoadTimeout;
  auto active_page = CreateNode<PageNodeImpl>();
  SetIsActiveTab(active_page.get(), true);
  auto background_page = CreateNode<PageNodeImpl>();

  active_page->SetLoadingState(PageNode::LoadingState::kLoading);
  background_page->SetLoadingState(PageNode::LoadingState::kLoading);
  EXPECT_EQ(observer().GetVoteCount(), 1u);

  AdvanceClock(timeout - base::Milliseconds(1));
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_FALSE(observer().HasVote(voter_id(), background_page.get()));

  AdvanceClock(base::Milliseconds(1));
  EXPECT_EQ(observer().GetVoteCount(), 2u);
  EXPECT_TRUE(observer().HasVote(voter_id(), active_page.get(),
                                 base::Process::Priority::kUserBlocking,
                                 LoadingPageVoter::kPageIsLoadingReason));
  EXPECT_TRUE(observer().HasVote(voter_id(), background_page.get(),
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  // The active tab finishing its load doesn't affect background loads.
  active_page->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), background_page.get(),
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  background_page->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
}

// Tests that with the original behavior, background loads are boosted during
// active tab loads.
TEST_F(LoadingPageVoterV1Test, BackgroundLoadsBoostedDuringActiveTabLoad) {
  auto active_page = CreateNode<PageNodeImpl>();
  SetIsActiveTab(active_page.get(), true);
  auto background_page = CreateNode<PageNodeImpl>();

  active_page->SetLoadingState(PageNode::LoadingState::kLoading);
  background_page->SetLoadingState(PageNode::LoadingState::kLoading);
  EXPECT_EQ(observer().GetVoteCount(), 2u);
  EXPECT_TRUE(observer().HasVote(voter_id(), active_page.get(),
                                 base::Process::Priority::kUserBlocking,
                                 LoadingPageVoter::kPageIsLoadingReason));
  EXPECT_TRUE(observer().HasVote(voter_id(), background_page.get(),
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  active_page->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  background_page->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  EXPECT_EQ(observer().GetVoteCount(), 0u);
}

// Tests that with the original behavior, a page in the kLoadedBusy state is
// considered loading, but not a page in the kLoadingTimedOut state.
TEST_F(LoadingPageVoterV1Test, LoadingStates) {
  auto page = CreateNode<PageNodeImpl>();

  page->SetLoadingState(PageNode::LoadingState::kLoading);
  EXPECT_EQ(observer().GetVoteCount(), 1u);

  page->SetLoadingState(PageNode::LoadingState::kLoadingTimedOut);
  EXPECT_EQ(observer().GetVoteCount(), 0u);

  page->SetLoadingState(PageNode::LoadingState::kLoading);
  page->SetLoadingState(PageNode::LoadingState::kLoadedBusy);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), page.get(),
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  page->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  EXPECT_EQ(observer().GetVoteCount(), 0u);
}

#if BUILDFLAG(IS_ANDROID)
// Tests that native page loads (chrome-native://) are neither boosted nor
// prevent background loads from being boosted.
TEST_F(LoadingPageVoterTest, NativePageLoadNotBoosted) {
  auto active_page = CreateNode<PageNodeImpl>();
  SetIsActiveTab(active_page.get(), true);
  auto background_page = CreateNode<PageNodeImpl>();

  // Neither an active nor a background native page load is boosted.
  active_page->SetIsNativePageLoad(true);
  active_page->SetLoadingState(PageNode::LoadingState::kLoading);
  background_page->SetIsNativePageLoad(true);
  background_page->SetLoadingState(PageNode::LoadingState::kLoading);
  EXPECT_EQ(observer().GetVoteCount(), 0u);

  // A non-native background load is still boosted while the active tab is
  // loading a native page.
  background_page->SetIsNativePageLoad(false);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), background_page.get(),
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  // Switching the active tab to a non-native load mid-flight boosts it and
  // suppresses the background load; switching back reverses both.
  active_page->SetIsNativePageLoad(false);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), active_page.get(),
                                 base::Process::Priority::kUserBlocking,
                                 LoadingPageVoter::kPageIsLoadingReason));

  active_page->SetIsNativePageLoad(true);
  EXPECT_EQ(observer().GetVoteCount(), 1u);
  EXPECT_TRUE(observer().HasVote(voter_id(), background_page.get(),
                                 base::Process::Priority::kUserVisible,
                                 LoadingPageVoter::kPageIsLoadingReason));

  active_page->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  background_page->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  EXPECT_EQ(observer().GetVoteCount(), 0u);
}
#endif

}  // namespace performance_manager::priority
