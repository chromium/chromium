// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/discards/tab_discards_dump_android.h"

#include <memory>
#include <optional>
#include <string>

#include "base/process/process.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/performance_manager/test_support/page_discarding_utils.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/performance_manager/public/decorators/page_live_state_decorator.h"
#include "components/performance_manager/public/graph/page_node.h"
#include "components/performance_manager/public/graph/worker_node.h"
#include "components/performance_manager/public/performance_manager.h"
#include "components/performance_manager/public/render_process_host_id.h"
#include "components/performance_manager/public/render_process_host_proxy.h"
#include "components/performance_manager/test_support/graph_impl.h"
#include "components/performance_manager/test_support/graph_test_harness.h"
#include "components/performance_manager/test_support/mock_graphs.h"
#include "components/performance_manager/test_support/test_harness_helper.h"
#include "content/public/browser/browsing_instance_id.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/spare_render_process_host_manager.h"
#include "content/public/browser/web_contents.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace discards {

namespace {

using ::performance_manager::FrameNode;
using ::performance_manager::FrameNodeImpl;
using ::performance_manager::GraphImpl;
using ::performance_manager::PageLiveStateDecorator;
using ::performance_manager::PageNode;
using ::performance_manager::PageNodeImpl;
using ::performance_manager::PageType;
using ::performance_manager::PerformanceManager;
using ::performance_manager::PerformanceManagerTestHarnessHelper;
using ::performance_manager::RenderProcessHostId;
using ::performance_manager::RenderProcessHostProxy;
using ::performance_manager::TestNodeWrapper;
using ::performance_manager::TestProcessNodeImpl;
using ::performance_manager::WorkerNode;
using ::performance_manager::WorkerNodeImpl;
using ::performance_manager::policies::DiscardEligibilityPolicy;
using ::testing::HasSubstr;
using ::testing::Not;

struct MockPageGraph {
  TestNodeWrapper<TestProcessNodeImpl> process;
  TestNodeWrapper<PageNodeImpl> page;
  TestNodeWrapper<FrameNodeImpl> frame;
};

}  // namespace

class TabDiscardsDumpAndroidTest : public ChromeRenderViewHostTestHarness {
 public:
  TabDiscardsDumpAndroidTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
  ~TabDiscardsDumpAndroidTest() override = default;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {
            {chrome::android::kProtectRecentlyVisibleTab,
             {{"duration_in_seconds", "0"}}},
        },
        /*disabled_features=*/{});
    pm_harness_.SetGraphImplCallback(
        base::BindLambdaForTesting([this](GraphImpl* graph) {
          graph_ = graph;
          graph_->PassToGraph(std::make_unique<DiscardEligibilityPolicy>());
          DiscardEligibilityPolicy::GetFromGraph(graph_)
              ->SetNoDiscardPatternsForProfile(
                  GetBrowserContext()->UniqueToken(), {});
        }));
    pm_harness_.SetUp();
  }

  void TearDown() override {
    graph_ = nullptr;
    pm_harness_.TearDown();
    ChromeRenderViewHostTestHarness::TearDown();
    scoped_feature_list_.Reset();
  }

  MockPageGraph CreateDefaultPage() {
    auto process = TestNodeWrapper<TestProcessNodeImpl>::Create(graph_);
    process->SetProcessWithPid(100);
    auto page = TestNodeWrapper<PageNodeImpl>::Create(
        graph_, web_contents()->GetWeakPtr(),
        GetBrowserContext()->UniqueToken());
    page->SetType(PageType::kTab);
    auto frame = TestNodeWrapper<FrameNodeImpl>::Create(
        graph_, process.get(), page.get(),
        /*parent_frame_node=*/nullptr,
        /*outer_document_for_inner_frame_root=*/nullptr,
        /*render_frame_id=*/1, blink::LocalFrameToken(),
        content::FrameTreeNodeId(1),
        content::BrowsingInstanceId::FromUnsafeValue(1));
    return {std::move(process), std::move(page), std::move(frame)};
  }

  void DefaultNavigation(PageNodeImpl* page) {
    page->OnMainFrameNavigationCommitted(
        false, base::TimeTicks::Now(), 123, kDefaultUrl, "text/html",
        /*notification_permission_status=*/std::nullopt);
    page->SetLoadingState(PageNode::LoadingState::kLoadedIdle);
  }

  const GURL kDefaultUrl{"https://secret.example.test/private"};
  PerformanceManagerTestHarnessHelper pm_harness_;
  raw_ptr<GraphImpl> graph_ = nullptr;
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(TabDiscardsDumpAndroidTest, NullAndEmptyGraph) {
  EXPECT_EQ("PerformanceManager graph not available.\n",
            DumpTabDiscardsInfo(nullptr));
  EXPECT_EQ("Tab Discards Info (0 tabs):\n", DumpTabDiscardsInfo(graph_));
}

TEST_F(TabDiscardsDumpAndroidTest, DiscardableBackgroundTab) {
  MockPageGraph page_graph = CreateDefaultPage();
  DefaultNavigation(page_graph.page.get());

  auto subframe_process = TestNodeWrapper<TestProcessNodeImpl>::Create(graph_);
  subframe_process->SetProcessWithPid(200);
  auto subframe = TestNodeWrapper<FrameNodeImpl>::Create(
      graph_, subframe_process.get(), page_graph.page.get(),
      /*parent_frame_node=*/page_graph.frame.get(),
      /*outer_document_for_inner_frame_root=*/nullptr,
      /*render_frame_id=*/2, blink::LocalFrameToken(),
      content::FrameTreeNodeId(2),
      content::BrowsingInstanceId::FromUnsafeValue(1));

  page_graph.page->SetIsVisible(true);
  page_graph.page->SetIsVisible(false);
  page_graph.page->SetIsFocused(false);
  task_environment()->FastForwardBy(base::Seconds(42));

  std::string dump = DumpTabDiscardsInfo(graph_);

  EXPECT_THAT(dump, HasSubstr("Tab Discards Info (1 tabs):\n"));
  EXPECT_THAT(
      dump,
      HasSubstr("visibility=hidden loading_state=loaded lifecycle_state=hidden "
                "can_discard=true cannot_discard_reasons=[] "
                "last_active=42s main_frame_pid=100 subframe_pids=[200]"));
  // Verify no URLs or hostnames are leaked in the dump.
  EXPECT_THAT(dump, Not(HasSubstr("secret.example.test")));
}

TEST_F(TabDiscardsDumpAndroidTest, ProtectedTabReasons) {
  MockPageGraph page_graph = CreateDefaultPage();
  DefaultNavigation(page_graph.page.get());

  page_graph.page->SetIsVisible(true);
  page_graph.page->SetIsFocused(true);
  page_graph.page->SetIsAudible(true);
  PageLiveStateDecorator::Data::GetOrCreateForPageNode(page_graph.page.get())
      ->SetIsActiveTabForTesting(true);

  std::string dump = DumpTabDiscardsInfo(graph_);

  EXPECT_THAT(dump, HasSubstr("visibility=visible loading_state=loaded "
                              "lifecycle_state=active can_discard=false"));
  EXPECT_THAT(dump, HasSubstr("Tab is currently visible"));
  EXPECT_THAT(dump, HasSubstr("Tab is playing audio"));
  EXPECT_THAT(dump, HasSubstr("Tab is currently active"));
  EXPECT_THAT(dump,
              HasSubstr("last_active=0s main_frame_pid=100 subframe_pids=[]"));
  EXPECT_THAT(dump, Not(HasSubstr("secret.example.test")));
}

TEST_F(TabDiscardsDumpAndroidTest, InactiveAndFencedFramePids) {
  MockPageGraph page_graph = CreateDefaultPage();
  DefaultNavigation(page_graph.page.get());

  // Active <fencedframe> root (has no parent_frame_node, only outer_document).
  auto fenced_process = TestNodeWrapper<TestProcessNodeImpl>::Create(graph_);
  fenced_process->SetProcessWithPid(200);
  auto fenced_frame = TestNodeWrapper<FrameNodeImpl>::Create(
      graph_, fenced_process.get(), page_graph.page.get(),
      /*parent_frame_node=*/nullptr,
      /*outer_document_for_inner_frame_root=*/page_graph.frame.get(),
      /*render_frame_id=*/2, blink::LocalFrameToken(),
      content::FrameTreeNodeId(2),
      content::BrowsingInstanceId::FromUnsafeValue(1),
      content::SiteInstanceGroupId::FromUnsafeValue(1),
      /*is_active=*/true);

  // Inactive BFCache main frame (is_active=false, lifecycle_state=kFrozen).
  auto bfcache_process = TestNodeWrapper<TestProcessNodeImpl>::Create(graph_);
  bfcache_process->SetProcessWithPid(300);
  auto bfcache_frame = TestNodeWrapper<FrameNodeImpl>::Create(
      graph_, bfcache_process.get(), page_graph.page.get(),
      /*parent_frame_node=*/nullptr,
      /*outer_document_for_inner_frame_root=*/nullptr,
      /*render_frame_id=*/3, blink::LocalFrameToken(),
      content::FrameTreeNodeId(3),
      content::BrowsingInstanceId::FromUnsafeValue(2),
      content::SiteInstanceGroupId::FromUnsafeValue(2),
      /*is_active=*/false);
  bfcache_frame->SetLifecycleState(FrameNode::LifecycleState::kFrozen);

  // Inactive prerender main frame (is_active=false, committed navigation).
  auto prerender_process = TestNodeWrapper<TestProcessNodeImpl>::Create(graph_);
  prerender_process->SetProcessWithPid(400);
  auto prerender_frame = TestNodeWrapper<FrameNodeImpl>::Create(
      graph_, prerender_process.get(), page_graph.page.get(),
      /*parent_frame_node=*/nullptr,
      /*outer_document_for_inner_frame_root=*/nullptr,
      /*render_frame_id=*/4, blink::LocalFrameToken(),
      content::FrameTreeNodeId(4),
      content::BrowsingInstanceId::FromUnsafeValue(3),
      content::SiteInstanceGroupId::FromUnsafeValue(3),
      /*is_active=*/false);
  prerender_frame->OnNavigationCommitted(
      kDefaultUrl, url::Origin::Create(kDefaultUrl), /*same_document=*/false,
      /*is_served_from_back_forward_cache=*/false);

  // Inactive speculative / pending frame (is_active=false, no committed URL).
  auto pending_process = TestNodeWrapper<TestProcessNodeImpl>::Create(graph_);
  pending_process->SetProcessWithPid(500);
  auto pending_frame = TestNodeWrapper<FrameNodeImpl>::Create(
      graph_, pending_process.get(), page_graph.page.get(),
      /*parent_frame_node=*/nullptr,
      /*outer_document_for_inner_frame_root=*/nullptr,
      /*render_frame_id=*/5, blink::LocalFrameToken(),
      content::FrameTreeNodeId(5),
      content::BrowsingInstanceId::FromUnsafeValue(4),
      content::SiteInstanceGroupId::FromUnsafeValue(4),
      /*is_active=*/false);

  std::string dump = DumpTabDiscardsInfo(graph_);

  EXPECT_THAT(
      dump, HasSubstr("main_frame_pid=100 subframe_pids=[200] "
                      "bfcache_pids=[300] prerender_pids=[400] "
                      "pending_pids=[500]"));
  EXPECT_THAT(dump, Not(HasSubstr("Non-Tab Renderer PIDs:")));
}

TEST_F(TabDiscardsDumpAndroidTest, NonTabRendererPids) {
  MockPageGraph page_graph = CreateDefaultPage();
  DefaultNavigation(page_graph.page.get());

  // Spare renderer process.
  content::RenderProcessHost* spare_rph =
      content::SpareRenderProcessHostManager::Get().WarmupSpare(
          GetBrowserContext());
  ASSERT_TRUE(spare_rph);
  auto spare_process = TestNodeWrapper<TestProcessNodeImpl>::Create(
      graph_,
      RenderProcessHostProxy::CreateForTesting(
          RenderProcessHostId(spare_rph->GetID())),
      base::Process::Priority::kMinValue);
  spare_process->SetProcessWithPid(600);

  // Dedicated worker hosted in the tab's renderer process (PID 100) should not
  // be classified as a non-tab worker PID.
  auto tab_worker = TestNodeWrapper<WorkerNodeImpl>::Create(
      graph_, WorkerNode::WorkerType::kDedicated, page_graph.process.get(),
      GetBrowserContext()->UniqueToken());

  // Service worker renderer process.
  auto worker_process = TestNodeWrapper<TestProcessNodeImpl>::Create(graph_);
  worker_process->SetProcessWithPid(700);
  auto worker = TestNodeWrapper<WorkerNodeImpl>::Create(
      graph_, WorkerNode::WorkerType::kService, worker_process.get(),
      GetBrowserContext()->UniqueToken());

  // Unattached renderer process.
  auto other_process = TestNodeWrapper<TestProcessNodeImpl>::Create(graph_);
  other_process->SetProcessWithPid(800);

  std::string dump = DumpTabDiscardsInfo(graph_);

  EXPECT_THAT(dump,
              HasSubstr("Non-Tab Renderer PIDs: spare_pids=[600] "
                        "worker_pids=[700] other_pids=[800]\n"));

  content::SpareRenderProcessHostManager::Get().CleanupSparesForTesting();
}

}  // namespace discards
