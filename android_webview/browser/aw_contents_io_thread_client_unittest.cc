// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/aw_contents_io_thread_client.h"

#include <memory>

#include "base/android/jni_string.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_client_initializer.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"

namespace android_webview {

namespace {

class AwContentsIoThreadClientTest : public testing::Test {
 protected:
  static void FlushNetworkTaskRunner() {
    if (content::GetNetworkTaskRunner()) {
      base::RunLoop run_loop;
      content::GetNetworkTaskRunner()->PostTaskAndReply(
          FROM_HERE, base::DoNothing(), run_loop.QuitClosure());
      run_loop.Run();
    }
  }

  void TearDown() override {
    if (browser_context_) {
      // Drain deferred `WebContents` / `ThreadPool` tasks (e.g.
      // `CalculateAndSetSharedDictionaryCacheMaxSize`) before flushing.
      task_environment_.RunUntilIdle();
      // `WebContentsTester::CreateTestWebContents()` eagerly initializes a
      // `NetworkContext` on the persistent dedicated `NetworkService` thread.
      // Wait for `CreateNetworkContext()` to bind `NetworkContext`'s receiver
      // before closing the client pipe.
      browser_context_->ForEachLoadedStoragePartition(
          [](content::StoragePartition* partition) {
            if (partition->IsNetworkContextInitialized()) {
              partition->FlushNetworkInterfaceForTesting();
            }
          });
      browser_context_.reset();
      // First barrier covers any in-flight `Connector::ArmOrNotify()` running
      // concurrently with pipe closure; second barrier guarantees the queued
      // `OnConnectionError()` -> `~NetworkContext()` runs (and posts UI cleanup
      // such as `~AsyncMemoryConsumerRegistration` and `SimpleWatcher::Notify`)
      // before `RunUntilIdle()`.
      FlushNetworkTaskRunner();
      FlushNetworkTaskRunner();
      task_environment_.RunUntilIdle();
    }
    content_client_initializer_.reset();
  }

  std::unique_ptr<content::WebContents> CreateTestWebContents() {
    if (!content_client_initializer_) {
      content_client_initializer_ =
          std::make_unique<content::TestContentClientInitializer>();
    }
    if (!browser_context_) {
      browser_context_ = std::make_unique<content::TestBrowserContext>();
      // Keep storage partitions in memory so `NetworkContext` uses
      // `SharedDictionaryManagerInMemory` instead of posting `BLOCK_SHUTDOWN`
      // SQLite cleanup tasks from the persistent `NetworkService` thread.
      browser_context_->set_is_off_the_record(true);
    }
    return content::WebContentsTester::CreateTestWebContents(
        browser_context_.get(), nullptr);
  }

  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<content::TestContentClientInitializer>
      content_client_initializer_;
  std::unique_ptr<content::TestBrowserContext> browser_context_;
};

TEST_F(AwContentsIoThreadClientTest,
       AssociateRegistersPreExistingLiveSubframeAndHandlesSpeculativeRfh) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  // This test only checks map registration and lookup and never invokes Java
  // methods on the client, so any non-null Java object suffices.
  jni_zero::ScopedJavaLocalRef<JAwContentsIoThreadClient> fake_java_client =
      base::android::ConvertUTF8ToJavaString(env, "fake_client")
          .As<JAwContentsIoThreadClient>();

  // Pre-attach live subframe plus committing a pre-attach speculative RFH.
  {
    std::unique_ptr<content::WebContents> web_contents =
        CreateTestWebContents();
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents.get(), GURL("https://example.com/"));
    content::RenderFrameHost* main_rfh = web_contents->GetPrimaryMainFrame();
    ASSERT_TRUE(main_rfh->IsRenderFrameLive());
    const content::FrameTreeNodeId main_ftn_id = main_rfh->GetFrameTreeNodeId();
    const content::GlobalRenderFrameHostToken initial_main_token =
        main_rfh->GetGlobalFrameToken();

    content::RenderFrameHost* child_rfh =
        content::RenderFrameHostTester::For(main_rfh)->AppendChild("child");
    content::RenderFrameHostTester::For(child_rfh)
        ->InitializeRenderFrameIfNeeded();
    ASSERT_TRUE(child_rfh->IsRenderFrameLive());
    const content::FrameTreeNodeId child_ftn_id =
        child_rfh->GetFrameTreeNodeId();
    const content::GlobalRenderFrameHostToken child_token =
        child_rfh->GetGlobalFrameToken();

    auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
        GURL("https://other.example/"), web_contents.get());
    navigation->Start();

    AwContentsIoThreadClient::Associate(web_contents.get(), fake_java_client);
    EXPECT_NE(nullptr, AwContentsIoThreadClient::FromID(main_ftn_id));
    EXPECT_NE(nullptr, AwContentsIoThreadClient::FromID(child_ftn_id));
    EXPECT_NE(nullptr, AwContentsIoThreadClient::FromToken(child_token));

    navigation->Commit();
    const content::GlobalRenderFrameHostToken committed_main_token =
        web_contents->GetPrimaryMainFrame()->GetGlobalFrameToken();
    ASSERT_NE(initial_main_token, committed_main_token);
    EXPECT_NE(nullptr,
              AwContentsIoThreadClient::FromToken(committed_main_token));

    web_contents.reset();
    EXPECT_EQ(nullptr, AwContentsIoThreadClient::FromID(main_ftn_id));
    EXPECT_EQ(nullptr, AwContentsIoThreadClient::FromID(child_ftn_id));
  }

  // Discarding a pre-attach speculative RFH leaves the live main frame mapped.
  {
    std::unique_ptr<content::WebContents> web_contents =
        CreateTestWebContents();
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents.get(), GURL("https://example.com/"));
    const content::FrameTreeNodeId main_ftn_id =
        web_contents->GetPrimaryMainFrame()->GetFrameTreeNodeId();

    auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
        GURL("https://other.example/"), web_contents.get());
    navigation->Start();

    AwContentsIoThreadClient::Associate(web_contents.get(), fake_java_client);
    navigation->AbortCommit();
    EXPECT_NE(nullptr, AwContentsIoThreadClient::FromID(main_ftn_id));

    web_contents.reset();
    EXPECT_EQ(nullptr, AwContentsIoThreadClient::FromID(main_ftn_id));
  }
}

}  // namespace

}  // namespace android_webview
