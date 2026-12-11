// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/page_load_metrics/page_load_metrics_initialize.h"

#include <memory>
#include <vector>

#include "android_webview/browser/aw_navigation_ui_data.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "components/page_load_metrics/browser/navigation_initiator.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_client_initializer.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace android_webview {
namespace {

constexpr page_load_metrics::NavigationInitiator kTestInitiator{
    255, "TestInitiator"};

// Records `page_load_metrics::GetNavigationInitiator()` at each
// `DidStartNavigation()`.
class DidStartInitiatorRecorder : public content::WebContentsObserver {
 public:
  explicit DidStartInitiatorRecorder(content::WebContents* web_contents)
      : content::WebContentsObserver(web_contents) {}

  void DidStartNavigation(
      content::NavigationHandle* navigation_handle) override {
    initiators_.push_back(
        page_load_metrics::GetNavigationInitiator(*navigation_handle));
  }

  const std::vector<page_load_metrics::NavigationInitiator>& initiators()
      const {
    return initiators_;
  }

 private:
  std::vector<page_load_metrics::NavigationInitiator> initiators_;
};

class PageLoadMetricsInitializeTest : public testing::Test {
 public:
  PageLoadMetricsInitializeTest() = default;
  ~PageLoadMetricsInitializeTest() override = default;

  void SetUp() override {
    test_content_client_initializer_ =
        std::make_unique<content::TestContentClientInitializer>();
    rvh_test_enabler_ = std::make_unique<content::RenderViewHostTestEnabler>();
    browser_context_ = std::make_unique<content::TestBrowserContext>();
    // Keep storage partitions in memory so `NetworkContext` uses
    // `SharedDictionaryManagerInMemory` instead of posting `BLOCK_SHUTDOWN`
    // SQLite cleanup tasks from the persistent `NetworkService` thread.
    browser_context_->set_is_off_the_record(true);
    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        browser_context_.get(), /*instance=*/nullptr);
    ASSERT_NE(nullptr, web_contents_);
    InitializePageLoadMetricsForWebContents(web_contents_.get());
  }

  void TearDown() override {
    web_contents_.reset();
    // Destroy test RenderProcessHost instances before `browser_context_`.
    rvh_test_enabler_.reset();
    if (browser_context_) {
      // Drain deferred WebContents / ThreadPool tasks before flushing the
      // persistent `NetworkService` thread and destroying `browser_context_`.
      task_environment_.RunUntilIdle();
      browser_context_->ForEachLoadedStoragePartition(
          [](content::StoragePartition* partition) {
            if (partition->IsNetworkContextInitialized()) {
              partition->FlushNetworkInterfaceForTesting();
            }
          });
      browser_context_.reset();
      // First barrier covers any in-flight `Connector::ArmOrNotify()` running
      // concurrently with pipe closure; second barrier guarantees the queued
      // `OnConnectionError()` -> `~NetworkContext()` completes before
      // `BrowserTaskEnvironment` shuts down `ThreadPool`.
      FlushNetworkTaskRunner();
      FlushNetworkTaskRunner();
      task_environment_.RunUntilIdle();
    }
    test_content_client_initializer_.reset();
  }

  content::WebContents* web_contents() { return web_contents_.get(); }

 private:
  static void FlushNetworkTaskRunner() {
    if (content::GetNetworkTaskRunner()) {
      base::RunLoop run_loop;
      content::GetNetworkTaskRunner()->PostTaskAndReply(
          FROM_HERE, base::DoNothing(), run_loop.QuitClosure());
      run_loop.Run();
    }
  }
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<content::TestContentClientInitializer>
      test_content_client_initializer_;
  std::unique_ptr<content::TestBrowserContext> browser_context_;
  std::unique_ptr<content::RenderViewHostTestEnabler> rvh_test_enabler_;
  std::unique_ptr<content::WebContents> web_contents_;
};

// A navigation started with a `NavigationInitiator` on its upfront
// `AwNavigationUIData` reports that initiator at `DidStartNavigation()`.
TEST_F(PageLoadMetricsInitializeTest,
       NavigationWithInitiatorReportsItAtDidStartNavigation) {
  DidStartInitiatorRecorder recorder(web_contents());

  content::NavigationController::LoadURLParams load_params(
      GURL("https://example.com/"));
  load_params.transition_type = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_FROM_API);
  load_params.navigation_ui_data =
      std::make_unique<AwNavigationUIData>(kTestInitiator);

  web_contents()->GetController().LoadURLWithParams(load_params);
  auto nav = content::NavigationSimulator::CreateFromPending(
      web_contents()->GetController());
  ASSERT_NE(nullptr, nav->GetNavigationHandle());
  EXPECT_EQ(
      recorder.initiators(),
      std::vector<page_load_metrics::NavigationInitiator>({kTestInitiator}));
}

// A navigation re-dispatched via `OpenURLParams::FromNavigationHandle()`
// reports the original navigation's `NavigationInitiator`.
TEST_F(PageLoadMetricsInitializeTest, RedispatchedNavigationKeepsInitiator) {
  DidStartInitiatorRecorder recorder(web_contents());

  content::NavigationController::LoadURLParams load_params_1(
      GURL("https://example.com/"));
  load_params_1.transition_type = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_FROM_API);
  load_params_1.navigation_ui_data =
      std::make_unique<AwNavigationUIData>(kTestInitiator);

  web_contents()->GetController().LoadURLWithParams(load_params_1);
  auto nav_1 = content::NavigationSimulator::CreateFromPending(
      web_contents()->GetController());
  ASSERT_NE(nullptr, nav_1->GetNavigationHandle());

  const GURL kRedispatchedUrl("http://example.com/");
  content::OpenURLParams redispatched_open_params =
      content::OpenURLParams::FromNavigationHandle(
          nav_1->GetNavigationHandle());
  redispatched_open_params.url = kRedispatchedUrl;
  ASSERT_EQ(web_contents()->GetPrimaryMainFrame()->GetFrameTreeNodeId(),
            redispatched_open_params.frame_tree_node_id);

  content::NavigationController::LoadURLParams load_params_2(
      redispatched_open_params);
  web_contents()->GetController().LoadURLWithParams(load_params_2);
  auto nav_2 = content::NavigationSimulator::CreateFromPending(
      web_contents()->GetController());
  ASSERT_NE(nullptr, nav_2->GetNavigationHandle());
  EXPECT_EQ(kRedispatchedUrl, nav_2->GetNavigationHandle()->GetURL());
  EXPECT_EQ(recorder.initiators(),
            std::vector<page_load_metrics::NavigationInitiator>(
                {kTestInitiator, kTestInitiator}));
}

}  // namespace
}  // namespace android_webview
