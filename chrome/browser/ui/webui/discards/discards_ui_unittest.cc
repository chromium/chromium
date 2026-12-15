// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/discards/discards_ui.h"

#include <algorithm>
#include <memory>
#include <vector>

#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/performance_manager/policies/discard_eligibility_policy.h"
#include "chrome/browser/ui/webui/discards/discards.mojom.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_profile.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/performance_manager/public/graph/graph.h"
#include "components/performance_manager/public/performance_manager.h"
#include "components/performance_manager/test_support/graph_impl.h"
#include "components/performance_manager/test_support/test_harness_helper.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_web_ui.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "components/performance_manager/freezing/freezing_policy.h"
#endif

namespace {

class DiscardsUITest : public ChromeRenderViewHostTestHarness {
 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    pm_harness_.SetUp();
    SetContents(CreateTestWebContents());
    web_ui_.set_web_contents(web_contents());
  }

  void TearDown() override {
    DeleteContents();
    pm_harness_.TearDown();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  size_t GraphOwnedCount() {
    return performance_manager::GraphImpl::FromGraph(
               performance_manager::PerformanceManager::GetGraph())
        ->GraphOwnedCountForTesting();
  }

  content::TestWebUI web_ui_;

 private:
  performance_manager::PerformanceManagerTestHarnessHelper pm_harness_;
};

// The DetailsProvider implementation is owned by the graph. It must be removed
// from the graph when the WebUI disconnects, rather than living until the graph
// is torn down.
TEST_F(DiscardsUITest, DetailsProviderDeletedOnDisconnect) {
  DiscardsUI discards_ui(&web_ui_);
  const size_t initial_count = GraphOwnedCount();

  mojo::Remote<discards::mojom::DetailsProvider> remote;
  discards_ui.BindInterface(remote.BindNewPipeAndPassReceiver());
  EXPECT_EQ(GraphOwnedCount(), initial_count + 1);

  remote.reset();
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return GraphOwnedCount() == initial_count; }));
}

// GetTabDiscardsInfo() must not crash when a chrome:// WebUI PageNode belongs
// to a profile without a SiteEngagementService (such as the Top Chrome WebUI
// profile).
TEST_F(DiscardsUITest, GetTabDiscardsInfoHandlesTopChromeWebUIProfile) {
  auto* graph = performance_manager::PerformanceManager::GetGraph();
  graph->PassToGraph(
      std::make_unique<
          performance_manager::policies::DiscardEligibilityPolicy>());
#if !BUILDFLAG(IS_ANDROID)
  graph->PassToGraph(std::make_unique<performance_manager::FreezingPolicy>(
      /*discarder=*/nullptr));
#endif

  webui::ScopedTopChromeWebUIProfileForTesting scoped_top_chrome_profile;
  std::unique_ptr<content::WebContents> top_chrome_contents =
      content::WebContentsTester::CreateTestWebContents(
          webui::GetTopChromeWebUIProfile(), nullptr);
  const GURL kWebUIUrl(chrome::kChromeUIWebUIToolbarURL);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      top_chrome_contents.get(), kWebUIUrl);

  DiscardsUI discards_ui(&web_ui_);
  mojo::Remote<discards::mojom::DetailsProvider> remote;
  discards_ui.BindInterface(remote.BindNewPipeAndPassReceiver());

  base::test::TestFuture<std::vector<discards::mojom::TabDiscardsInfoPtr>>
      future;
  remote->GetTabDiscardsInfo(future.GetCallback());
  const auto& infos = future.Get();

  auto it = std::ranges::find(infos, kWebUIUrl.spec(),
                              &discards::mojom::TabDiscardsInfo::tab_url);
  ASSERT_NE(it, infos.end());
  EXPECT_EQ((*it)->site_engagement_score, 0.0);
}

}  // namespace
