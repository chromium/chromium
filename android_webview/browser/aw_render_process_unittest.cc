// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/aw_render_process.h"

#include <memory>
#include <utility>

#include "android_webview/browser/aw_render_process_keep_alive.h"
#include "android_webview/common/aw_features.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/process/kill.h"
#include "base/run_loop.h"
#include "base/test/scoped_feature_list.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/test_browser_context.h"
#include "ipc/ipc_channel.h"
#include "ipc/ipc_channel_proxy.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace android_webview {
namespace {

class ChannelBackedRenderProcessHost : public content::MockRenderProcessHost {
 public:
  ChannelBackedRenderProcessHost(content::BrowserContext* browser_context,
                                 IPC::ChannelProxy* channel)
      : content::MockRenderProcessHost(browser_context), channel_(channel) {}

  IPC::ChannelProxy* GetChannel() override { return channel_; }

 private:
  raw_ptr<IPC::ChannelProxy> channel_;
};

// TODO(crbug.com/588343902): Remove or update once Java AwRenderProcess handle
// lifetime is decoupled from RenderProcessHost UserData ownership.
class AwRenderProcessTest : public testing::Test {
 protected:
  void SetUp() override {
    server_channel_ = IPC::ChannelProxy::Create(
        std::move(pipe_.handle0), IPC::Channel::MODE_SERVER,
        /*listener=*/nullptr, content::GetIOThreadTaskRunner({}),
        content::GetUIThreadTaskRunner({}));
    render_process_host_ = std::make_unique<ChannelBackedRenderProcessHost>(
        &browser_context_, server_channel_.get());
    ASSERT_TRUE(render_process_host_->Init());
  }

  void TearDown() override {
    render_process_host_.reset();
    server_channel_->Close();
    base::RunLoop run_loop;
    content::GetIOThreadTaskRunner({})->PostTaskAndReply(
        FROM_HERE, base::DoNothing(), run_loop.QuitClosure());
    run_loop.Run();
  }

  content::BrowserTaskEnvironment task_environment_;
  content::TestBrowserContext browser_context_;
  mojo::MessagePipe pipe_;
  std::unique_ptr<IPC::ChannelProxy> server_channel_;
  std::unique_ptr<ChannelBackedRenderProcessHost> render_process_host_;
};

TEST_F(AwRenderProcessTest,
       UnusedProcessSurvivesProcessExitAndCleansUpOnHostDestroyed) {
  ASSERT_TRUE(AwRenderProcess::IsUnused(render_process_host_.get()));

  AwRenderProcess* aw_render_process =
      AwRenderProcess::GetInstanceForRenderProcessHost(
          render_process_host_.get());
  ASSERT_NE(aw_render_process, nullptr);
  render_process_host_->SimulateReady();

  render_process_host_->SimulateRenderProcessExit(
      base::TERMINATION_STATUS_NORMAL_TERMINATION, 0);

  // Destroying the RenderProcessHost after an unused process exit must
  // unregister the observer cleanly without tripping
  // DCHECK(!IsInObserverList()) in ~RenderProcessHostObserver().
  render_process_host_->Cleanup();
  render_process_host_.reset();
}

TEST_F(AwRenderProcessTest, HostDestroyedWithoutProcessExitCleansUpObserver) {
  AwRenderProcess* aw_render_process =
      AwRenderProcess::GetInstanceForRenderProcessHost(
          render_process_host_.get());
  ASSERT_NE(aw_render_process, nullptr);
  render_process_host_->SimulateReady();

  // Directly destroying the RenderProcessHost (e.g. --single-process shutdown
  // or MockRenderProcessHost teardown without RenderProcessExited) must remove
  // the observer cleanly before ClearAllUserData() runs.
  render_process_host_.reset();
}

class AwRenderProcessKeepAliveTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
  content::TestBrowserContext browser_context_;
};

TEST_F(AwRenderProcessKeepAliveTest, ReleasesUnusedHostWhenNeverStarted) {
  content::MockRenderProcessHost unused_host(&browser_context_);
  ASSERT_TRUE(unused_host.IsUnused());
  ASSERT_FALSE(unused_host.IsInitializedAndNotDead());

  auto* keep_alive =
      AwRenderProcessKeepAlive::GetInstanceForRenderProcessHost(&unused_host);
  keep_alive->AddAwContents(/*has_shards=*/false);
  EXPECT_TRUE(unused_host.IsUnused());
  EXPECT_TRUE(keep_alive->kept_alive());
  EXPECT_EQ(1, unused_host.GetPendingReuseRefCountForTesting());

  // Removing one of two AwContents keeps the host alive until the last leaves.
  keep_alive->AddAwContents(/*has_shards=*/false);
  keep_alive->RemoveAwContents();
  EXPECT_TRUE(keep_alive->kept_alive());
  EXPECT_EQ(1, unused_host.GetPendingReuseRefCountForTesting());

  keep_alive->RemoveAwContents();
  EXPECT_FALSE(keep_alive->kept_alive());
  EXPECT_EQ(0, unused_host.GetPendingReuseRefCountForTesting());
}

TEST_F(AwRenderProcessKeepAliveTest, KeepsStartedUnusedHostAlive) {
  content::MockRenderProcessHost unused_host(&browser_context_);
  ASSERT_TRUE(unused_host.IsUnused());

  auto* keep_alive =
      AwRenderProcessKeepAlive::GetInstanceForRenderProcessHost(&unused_host);
  keep_alive->AddAwContents(/*has_shards=*/false);
  ASSERT_TRUE(unused_host.Init());
  ASSERT_TRUE(unused_host.IsInitializedAndNotDead());

  keep_alive->RemoveAwContents();
  EXPECT_TRUE(unused_host.IsUnused());
  EXPECT_TRUE(keep_alive->kept_alive());
  EXPECT_EQ(1, unused_host.GetPendingReuseRefCountForTesting());
}

TEST_F(AwRenderProcessKeepAliveTest,
       MarksUnusedHostUsedAndReleasesWhenNeverStarted) {
  content::MockRenderProcessHost used_host(&browser_context_);
  used_host.SetIsUsed();

  content::MockRenderProcessHost host(&browser_context_);
  ASSERT_TRUE(host.IsUnused());
  ASSERT_FALSE(host.IsInitializedAndNotDead());

  auto* keep_alive =
      AwRenderProcessKeepAlive::GetInstanceForRenderProcessHost(&host);
  keep_alive->AddAwContents(/*has_shards=*/true);
  EXPECT_FALSE(host.IsUnused());
  EXPECT_TRUE(keep_alive->kept_alive());
  EXPECT_EQ(1, host.GetPendingReuseRefCountForTesting());

  // Removing one of two AwContents keeps the host alive until the last leaves.
  keep_alive->AddAwContents(/*has_shards=*/true);
  keep_alive->RemoveAwContents();
  EXPECT_TRUE(keep_alive->kept_alive());
  EXPECT_EQ(1, host.GetPendingReuseRefCountForTesting());

  keep_alive->RemoveAwContents();
  EXPECT_FALSE(keep_alive->kept_alive());
  EXPECT_EQ(0, host.GetPendingReuseRefCountForTesting());
}

TEST_F(AwRenderProcessKeepAliveTest, KeepsStartedHostAlive) {
  content::MockRenderProcessHost used_host(&browser_context_);
  used_host.SetIsUsed();

  content::MockRenderProcessHost host(&browser_context_);
  ASSERT_TRUE(host.IsUnused());

  auto* keep_alive =
      AwRenderProcessKeepAlive::GetInstanceForRenderProcessHost(&host);
  keep_alive->AddAwContents(/*has_shards=*/true);
  EXPECT_FALSE(host.IsUnused());

  ASSERT_TRUE(host.Init());
  ASSERT_TRUE(host.IsInitializedAndNotDead());

  keep_alive->RemoveAwContents();
  EXPECT_TRUE(keep_alive->kept_alive());
  EXPECT_EQ(1, host.GetPendingReuseRefCountForTesting());
}

TEST_F(AwRenderProcessKeepAliveTest, KillSwitchDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kWebViewReuseIsolatedSiteRenderer);

  content::MockRenderProcessHost used_host(&browser_context_);
  used_host.SetIsUsed();

  content::MockRenderProcessHost unused_host(&browser_context_);
  ASSERT_TRUE(unused_host.IsUnused());

  auto* keep_alive =
      AwRenderProcessKeepAlive::GetInstanceForRenderProcessHost(&unused_host);
  keep_alive->AddAwContents(/*has_shards=*/true);
  EXPECT_TRUE(unused_host.IsUnused());
  EXPECT_TRUE(keep_alive->kept_alive());
  EXPECT_EQ(1, unused_host.GetPendingReuseRefCountForTesting());
}

TEST_F(AwRenderProcessKeepAliveTest, MarkUnusedHostAsDefaultShardIfNeeded) {
  content::MockRenderProcessHost first_unused(&browser_context_);
  ASSERT_TRUE(first_unused.IsUnused());
  EXPECT_FALSE(AwRenderProcessKeepAlive::MarkUnusedHostAsDefaultShardIfNeeded(
      &first_unused, /*has_shards=*/true));
  EXPECT_TRUE(first_unused.IsUnused());

  content::MockRenderProcessHost used_host(&browser_context_);
  used_host.SetIsUsed();

  content::MockRenderProcessHost prerender_host(&browser_context_);
  ASSERT_TRUE(prerender_host.IsUnused());
  EXPECT_FALSE(AwRenderProcessKeepAlive::MarkUnusedHostAsDefaultShardIfNeeded(
      &prerender_host, /*has_shards=*/false));
  EXPECT_TRUE(prerender_host.IsUnused());

  EXPECT_TRUE(AwRenderProcessKeepAlive::MarkUnusedHostAsDefaultShardIfNeeded(
      &prerender_host, /*has_shards=*/true));
  EXPECT_FALSE(prerender_host.IsUnused());
  EXPECT_EQ(0, prerender_host.GetPendingReuseRefCountForTesting());
}

}  // namespace
}  // namespace android_webview
