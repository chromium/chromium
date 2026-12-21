// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>

#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "content/browser/process_lock.h"
#include "content/browser/process_reuse_policy.h"
#include "content/browser/renderer_host/render_process_host_impl.h"
#include "content/browser/renderer_host/spare_render_process_host_manager_impl.h"
#include "content/browser/security/cpsp/child_process_security_policy_impl.h"
#include "content/browser/site_instance_impl.h"
#include "content/browser/site_shard.h"
#include "content/common/content_navigation_policy.h"
#include "content/common/features.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/site_isolation_policy.h"
#include "content/public/common/child_process_id.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_constants.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/scoped_web_ui_controller_factory_registration.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_ui_browsertest_util.h"
#include "content/test/storage_partition_test_helpers.h"
#include "content/test/test_render_frame_host.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_web_contents.h"
#include "net/base/schemeful_site.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/frame/frame_policy.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/frame/frame_owner_properties.mojom.h"
#include "ui/webui/untrusted_web_ui_browsertest_util.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/child_process_binding_types.h"
#include "content/browser/storage_partition_impl.h"
#include "content/public/browser/child_process_termination_info.h"
#endif

#if BUILDFLAG(IS_LINUX)
#include <sys/resource.h>
#endif

namespace content {

#if BUILDFLAG(IS_LINUX)
namespace {

class ScopedNProcLimitForTest {
 public:
  explicit ScopedNProcLimitForTest(rlim_t max_process_count) {
    if (getrlimit(RLIMIT_NPROC, &previous_limit_) != 0) {
      return;
    }

    struct rlimit new_limit = previous_limit_;
    if (new_limit.rlim_cur != RLIM_INFINITY &&
        new_limit.rlim_cur <= max_process_count) {
      return;
    }
    new_limit.rlim_cur = max_process_count;

    if (setrlimit(RLIMIT_NPROC, &new_limit) == 0) {
      should_restore_ = true;
    }
  }

  ScopedNProcLimitForTest(const ScopedNProcLimitForTest&) = delete;
  ScopedNProcLimitForTest& operator=(const ScopedNProcLimitForTest&) = delete;

  ~ScopedNProcLimitForTest() {
    if (should_restore_) {
      setrlimit(RLIMIT_NPROC, &previous_limit_);
    }
  }

 private:
  bool should_restore_ = false;
  struct rlimit previous_limit_ = {};
};

}  // namespace
#endif  // BUILDFLAG(IS_LINUX)

class RenderProcessHostUnitTest : public RenderViewHostImplTestHarness {
 public:
  scoped_refptr<SiteInstanceImpl> CreateForUrl(const GURL& url) {
    return SiteInstanceImpl::CreateForTesting(browser_context(), url);
  }

  scoped_refptr<SiteInstanceImpl> CreateForServiceWorker(
      const GURL& url,
      bool can_reuse_process = false) {
    return SiteInstanceImpl::CreateForServiceWorker(
        browser_context(),
        UrlInfo::CreateForTesting(url,
                                  CreateStoragePartitionConfigForTesting()),
        can_reuse_process);
  }
};

// Tests that guest RenderProcessHosts are not considered suitable hosts when
// searching for RenderProcessHost.
TEST_F(RenderProcessHostUnitTest, GuestsAreNotSuitableHosts) {
  GURL test_url("http://foo.com");

  MockRenderProcessHost guest_host(browser_context(),
                                   /*is_for_guest_only=*/true);

  scoped_refptr<SiteInstanceImpl> site_instance = CreateForUrl(test_url);
  EXPECT_FALSE(RenderProcessHostImpl::IsSuitableHost(
      &guest_host, site_instance->GetIsolationContext(),
      site_instance->GetSiteInfo()));
  EXPECT_TRUE(RenderProcessHostImpl::IsSuitableHost(
      process(), site_instance->GetIsolationContext(),
      site_instance->GetSiteInfo()));
  EXPECT_EQ(process(),
            RenderProcessHostImpl::GetExistingProcessHost(site_instance.get()));
}

// Test that an overridden process limit takes effect on all platforms.
TEST_F(RenderProcessHostUnitTest, RendererProcessLimitOverride) {
  const size_t overridden_limit = 50;
  RenderProcessHost::SetMaxRendererProcessCount(overridden_limit);

  // Add dummy process hosts to saturate the limit.
  std::vector<std::unique_ptr<MockRenderProcessHost>> hosts;
  for (size_t i = 0; i < overridden_limit; ++i) {
    hosts.push_back(std::make_unique<MockRenderProcessHost>(browser_context()));
  }

  // Verify that the renderer sharing will happen.
  EXPECT_TRUE(RenderProcessHostImpl::IsProcessLimitReached());

  // Reset the override to avoid interfering with other tests.
  RenderProcessHost::SetMaxRendererProcessCount(0);
}

// Tests for process selection with shards (see
// BrowserContext::SetSitesForEmbedderShard()). These are currently only
// supported when site isolation is disabled and default SiteInstances (rather
// than default SiteInstanceGroups) are used, which is the case for Android
// WebView. These tests put the isolated.com site in the embedder shard. All
// other sites are in the default shard.
class RenderProcessHostShardTest : public RenderProcessHostUnitTest {
 public:
  RenderProcessHostShardTest() {
    SiteIsolationPolicy::DisableFlagCachingForTesting();
    feature_list_.InitAndDisableFeature(features::kDefaultSiteInstanceGroups);
    scoped_command_line_.GetProcessCommandLine()->AppendSwitch(
        switches::kDisableSiteIsolation);
    scoped_command_line_.GetProcessCommandLine()->RemoveSwitch(
        switches::kSitePerProcess);
  }

  void SetUp() override {
    RenderProcessHostUnitTest::SetUp();
    browser_context()->SetSitesForEmbedderShard({
        net::SchemefulSite(GURL("http://isolated.com")),
        net::SchemefulSite(GURL("https://isolated.com")),
    });
    ASSERT_FALSE(ShouldUseDefaultSiteInstanceGroup());
    ASSERT_FALSE(SiteIsolationPolicy::UseDedicatedProcessesForAllSites());
  }

  bool IsSuitableHost(RenderProcessHost* host, SiteInstanceImpl* instance) {
    return RenderProcessHostImpl::IsSuitableHost(
        host, instance->GetIsolationContext(), instance->GetSiteInfo());
  }

  // Returns the shard recorded on `host`'s ProcessLock (see
  // ProcessLock::shard()).
  SiteShard GetProcessShard(RenderProcessHost* host) {
    return host->GetProcessLock().shard();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  base::test::ScopedCommandLine scoped_command_line_;
};

// Tests that RenderProcessHostImpl::IsSuitableHost() only allows a used
// process to be reused for content in the same shard.
TEST_F(RenderProcessHostShardTest, IsSuitableHost) {
  scoped_refptr<SiteInstanceImpl> unisolated_instance =
      CreateForUrl(GURL("http://unisolated.com"));
  scoped_refptr<SiteInstanceImpl> isolated_instance =
      CreateForUrl(GURL("http://isolated.com"));
  ASSERT_EQ(SiteShard::kDefault, unisolated_instance->GetSiteInfo().shard());
  ASSERT_EQ(SiteShard::kEmbedderSites,
            isolated_instance->GetSiteInfo().shard());

  // A process that has not been used yet is not assigned to a shard (so its
  // ProcessLock is in the default shard), and can be used for any of them.
  MockRenderProcessHost unused_host(browser_context());
  EXPECT_TRUE(unused_host.IsUnused());
  EXPECT_EQ(SiteShard::kDefault, GetProcessShard(&unused_host));
  EXPECT_TRUE(IsSuitableHost(&unused_host, unisolated_instance.get()));
  EXPECT_TRUE(IsSuitableHost(&unused_host, isolated_instance.get()));

  // Since these SiteInstances already have a site, assigning a process to them
  // marks the process as used and assigns its ProcessLock to their shard.
  RenderProcessHost* unisolated_host =
      unisolated_instance->GetOrCreateProcessForTesting();
  RenderProcessHost* isolated_host =
      isolated_instance->GetOrCreateProcessForTesting();
  EXPECT_NE(unisolated_host, isolated_host);
  EXPECT_FALSE(unisolated_host->IsUnused());
  EXPECT_FALSE(isolated_host->IsUnused());
  EXPECT_TRUE(unisolated_host->GetProcessLock().AllowsAnySite());
  EXPECT_TRUE(isolated_host->GetProcessLock().AllowsAnySite());
  EXPECT_EQ(SiteShard::kDefault, GetProcessShard(unisolated_host));
  EXPECT_EQ(SiteShard::kEmbedderSites, GetProcessShard(isolated_host));
  EXPECT_NE(unisolated_host->GetProcessLock(), isolated_host->GetProcessLock());

  // Used processes can only be reused within their shard.
  EXPECT_TRUE(IsSuitableHost(unisolated_host, unisolated_instance.get()));
  EXPECT_FALSE(IsSuitableHost(unisolated_host, isolated_instance.get()));
  EXPECT_TRUE(IsSuitableHost(isolated_host, isolated_instance.get()));
  EXPECT_FALSE(IsSuitableHost(isolated_host, unisolated_instance.get()));

  // A process that was marked as used without specifying a shard (e.g., for
  // a renderer debug URL) is in the default shard.
  MockRenderProcessHost used_host(browser_context());
  used_host.SetIsUsed();
  EXPECT_EQ(SiteShard::kDefault, GetProcessShard(&used_host));
  EXPECT_TRUE(IsSuitableHost(&used_host, unisolated_instance.get()));
  EXPECT_FALSE(IsSuitableHost(&used_host, isolated_instance.get()));
}

// Service workers always use non-default SiteInstances. Tests that their
// process is assigned to the shard of the worker's site, and so can only be
// shared with other content from that shard.
TEST_F(RenderProcessHostShardTest, ServiceWorker) {
  const GURL kWorkerUrl("https://sub.isolated.com/sw.js");
  scoped_refptr<SiteInstanceImpl> worker_instance =
      CreateForServiceWorker(kWorkerUrl);
  EXPECT_FALSE(worker_instance->IsDefaultSiteInstance());
  EXPECT_EQ(SiteShard::kEmbedderSites, worker_instance->GetSiteInfo().shard());

  RenderProcessHost* worker_host =
      worker_instance->GetOrCreateProcessForTesting();
  EXPECT_EQ(SiteShard::kEmbedderSites, GetProcessShard(worker_host));

  // The worker's process can be used for other content from the same
  // shard, but not for other content.
  scoped_refptr<SiteInstanceImpl> isolated_instance =
      CreateForUrl(GURL("https://isolated.com"));
  EXPECT_TRUE(IsSuitableHost(worker_host, isolated_instance.get()));
  scoped_refptr<SiteInstanceImpl> unisolated_instance =
      CreateForUrl(GURL("https://unisolated.com"));
  EXPECT_FALSE(IsSuitableHost(worker_host, unisolated_instance.get()));

  // Committing the worker's origin in its process is allowed.
  ChildProcessSecurityPolicyImpl::GetInstance()->AddCommittedOrigin(
      worker_host->GetDeprecatedID(), url::Origin::Create(kWorkerUrl));
}

// Tests for process selection with shards once the renderer process limit has
// been reached. Android WebView limits itself to one renderer process.
class RenderProcessHostShardAtLimitTest : public RenderProcessHostShardTest {
 public:
  void SetUp() override {
    RenderProcessHostShardTest::SetUp();
    // Start without any process.
    DeleteContents();
    RenderProcessHost::SetMaxRendererProcessCount(1);
  }

  void TearDown() override {
    RenderProcessHost::SetMaxRendererProcessCount(0);
    RenderProcessHostShardTest::TearDown();
  }

  static RenderProcessHost* GetMainFrameProcess(WebContents* contents) {
    return contents->GetPrimaryMainFrame()->GetProcess();
  }

  static void NavigateAndCommit(WebContents* contents, const GURL& url) {
    static_cast<TestWebContents*>(contents)->NavigateAndCommit(url);
  }
};

// Tests that a new WebContents, which gets an unused process before it
// navigates, moves to the process that is already used for the destination's
// shard, and keeps its own process if the shard has none yet.
TEST_F(RenderProcessHostShardAtLimitTest, NavigationFromUnusedProcess) {
  std::unique_ptr<WebContents> contents1 = CreateTestWebContents();
  NavigateAndCommit(contents1.get(), GURL("http://isolated.com"));
  RenderProcessHost* isolated_host = GetMainFrameProcess(contents1.get());
  ASSERT_EQ(SiteShard::kEmbedderSites, GetProcessShard(isolated_host));

  // No process can host the initial SiteInstance, which has no site and so is
  // in the default shard.
  std::unique_ptr<WebContents> contents2 = CreateTestWebContents();
  ASSERT_NE(isolated_host, GetMainFrameProcess(contents2.get()));
  ASSERT_TRUE(GetMainFrameProcess(contents2.get())->IsUnused());
  NavigateAndCommit(contents2.get(), GURL("https://isolated.com"));
  EXPECT_EQ(isolated_host, GetMainFrameProcess(contents2.get()));

  std::unique_ptr<WebContents> contents3 = CreateTestWebContents();
  RenderProcessHost* default_host = GetMainFrameProcess(contents3.get());
  ASSERT_NE(isolated_host, default_host);
  ASSERT_TRUE(default_host->IsUnused());
  NavigateAndCommit(contents3.get(), GURL("http://unisolated.com"));
  EXPECT_EQ(default_host, GetMainFrameProcess(contents3.get()));
  EXPECT_FALSE(default_host->IsUnused());

  // Both shards have a process now, so a new WebContents starts in the one of
  // the default shard and moves to the other one if needed.
  std::unique_ptr<WebContents> contents4 = CreateTestWebContents();
  EXPECT_EQ(default_host, GetMainFrameProcess(contents4.get()));
  NavigateAndCommit(contents4.get(), GURL("http://isolated.com"));
  EXPECT_EQ(isolated_host, GetMainFrameProcess(contents4.get()));

  std::unique_ptr<WebContents> contents5 = CreateTestWebContents();
  NavigateAndCommit(contents5.get(), GURL("http://unisolated2.com"));
  EXPECT_EQ(default_host, GetMainFrameProcess(contents5.get()));
}

// Tests that a subframe on a page without a site moves to the process that is
// already used for its shard, instead of marking its parent's unused process
// as used for that shard.
TEST_F(RenderProcessHostShardAtLimitTest, SubframeNavigationFromUnusedProcess) {
  std::unique_ptr<WebContents> contents1 = CreateTestWebContents();
  NavigateAndCommit(contents1.get(), GURL("http://isolated.com"));
  RenderProcessHost* isolated_host = GetMainFrameProcess(contents1.get());

  std::unique_ptr<WebContents> contents2 = CreateTestWebContents();
  RenderProcessHost* unused_host = GetMainFrameProcess(contents2.get());
  ASSERT_NE(isolated_host, unused_host);
  ASSERT_TRUE(unused_host->IsUnused());

  RenderFrameHost* main_rfh = contents2->GetPrimaryMainFrame();
  RenderFrameHostTester::For(main_rfh)->InitializeRenderFrameIfNeeded();
  RenderFrameHost* subframe =
      RenderFrameHostTester::For(main_rfh)->AppendChild("subframe");
  subframe = NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://isolated.com"), subframe);
  EXPECT_EQ(isolated_host, subframe->GetProcess());
  EXPECT_EQ(unused_host, GetMainFrameProcess(contents2.get()));
  EXPECT_TRUE(unused_host->IsUnused());
}

// Tests that a cross-shard subframe uses the process that is already used for
// its shard rather than the unused process of another WebContents.
TEST_F(RenderProcessHostShardAtLimitTest,
       CrossShardSubframePrefersUsedProcess) {
  RenderProcessHost::SetMaxRendererProcessCount(3);

  std::unique_ptr<WebContents> contents1 = CreateTestWebContents();
  NavigateAndCommit(contents1.get(), GURL("http://isolated.com"));
  RenderProcessHost* isolated_host = GetMainFrameProcess(contents1.get());

  std::unique_ptr<WebContents> contents2 = CreateTestWebContents();
  NavigateAndCommit(contents2.get(), GURL("http://unisolated.com"));
  ASSERT_NE(isolated_host, GetMainFrameProcess(contents2.get()));

  // This reaches the limit.
  std::unique_ptr<WebContents> contents3 = CreateTestWebContents();
  RenderProcessHost* unused_host = GetMainFrameProcess(contents3.get());
  ASSERT_TRUE(unused_host->IsUnused());

  RenderFrameHost* subframe =
      RenderFrameHostTester::For(contents2->GetPrimaryMainFrame())
          ->AppendChild("subframe");
  subframe = NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://isolated.com"), subframe);
  EXPECT_EQ(isolated_host, subframe->GetProcess());
  EXPECT_TRUE(unused_host->IsUnused());
}

// Tests that a BrowserContext without shards isn't affected: a new WebContents
// keeps its unused process even if it could share a used one.
TEST_F(RenderProcessHostShardAtLimitTest,
       NavigationFromUnusedProcessWithoutShards) {
  RenderProcessHost::SetMaxRendererProcessCount(2);
  TestBrowserContext unsharded_context;
  auto create_contents = [&]() {
    scoped_refptr<SiteInstance> instance =
        SiteInstance::Create(&unsharded_context);
    instance->GetOrCreateProcessForTesting()->Init();
    return TestWebContents::Create(&unsharded_context, std::move(instance));
  };

  std::unique_ptr<WebContents> contents1 = create_contents();
  NavigateAndCommit(contents1.get(), GURL("http://a.com"));
  RenderProcessHost* used_host = GetMainFrameProcess(contents1.get());

  // This reaches the limit.
  std::unique_ptr<WebContents> contents2 = create_contents();
  RenderProcessHost* unused_host = GetMainFrameProcess(contents2.get());
  ASSERT_NE(used_host, unused_host);
  ASSERT_TRUE(unused_host->IsUnused());
  NavigateAndCommit(contents2.get(), GURL("http://b.com"));
  EXPECT_EQ(unused_host, GetMainFrameProcess(contents2.get()));

  // Release the processes of `unsharded_context` before it is destroyed.
  contents2.reset();
  contents1.reset();
  base::RunLoop().RunUntilIdle();
}

// Tests that with the feature disabled, a new WebContents keeps its unused
// process even when the destination's shard already has a used one.
TEST_F(RenderProcessHostShardAtLimitTest,
       NavigationFromUnusedProcessWithFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kReuseShardProcessAtLimit);

  std::unique_ptr<WebContents> contents1 = CreateTestWebContents();
  NavigateAndCommit(contents1.get(), GURL("http://isolated.com"));
  RenderProcessHost* isolated_host = GetMainFrameProcess(contents1.get());
  ASSERT_EQ(SiteShard::kEmbedderSites, GetProcessShard(isolated_host));

  std::unique_ptr<WebContents> contents2 = CreateTestWebContents();
  RenderProcessHost* unused_host = GetMainFrameProcess(contents2.get());
  ASSERT_NE(isolated_host, unused_host);
  ASSERT_TRUE(unused_host->IsUnused());
  auto* isolated_instance = static_cast<SiteInstanceImpl*>(
      contents1->GetPrimaryMainFrame()->GetSiteInstance());
  EXPECT_FALSE(RenderProcessHostImpl::HasExistingProcessHostForShardAtLimit(
      isolated_instance->GetIsolationContext(),
      isolated_instance->GetSiteInfo()));
  NavigateAndCommit(contents2.get(), GURL("https://isolated.com"));
  EXPECT_EQ(unused_host, GetMainFrameProcess(contents2.get()));
  EXPECT_EQ(SiteShard::kEmbedderSites, GetProcessShard(unused_host));
}

#if !BUILDFLAG(IS_ANDROID)
// Test that using more than half of the system's process limit will be
// considered going over Chrome's process limit, on non-Android platforms.
TEST_F(RenderProcessHostUnitTest, RendererProcessLimit) {
#if BUILDFLAG(IS_LINUX)
  // Keep this test bounded on systems where RLIMIT_NPROC is set very high.
  // The value is chosen to be big enough for
  // RenderProcessHost::GetMaxRendererProcessCount() to return smaller values on
  // systems with up to 1 TB of RAM.
  ScopedNProcLimitForTest scoped_nproc_limit(/*max_process_count=*/12400);
#endif

  // This is half of the system's process limit, or a fallback value (82) if the
  // system's limit is unknown.
  const size_t max_platform_renderer_process_count =
      RenderProcessHostImpl::GetPlatformMaxRendererProcessCount();

  // Verify that Chrome's process limit is between 1 and
  // |max_platform_renderer_process_count|.
  EXPECT_GT(RenderProcessHostImpl::GetMaxRendererProcessCount(), 0u);
  EXPECT_LE(RenderProcessHostImpl::GetMaxRendererProcessCount(),
            max_platform_renderer_process_count);

  // Add dummy process hosts to saturate the limit.
  ASSERT_NE(0u, max_platform_renderer_process_count);
  std::vector<std::unique_ptr<MockRenderProcessHost>> hosts;
  for (size_t i = 0; i < max_platform_renderer_process_count; ++i) {
    hosts.push_back(std::make_unique<MockRenderProcessHost>(browser_context()));
  }

  if (base::FeatureList::IsEnabled(features::kRemoveRendererProcessLimit)) {
    // The RemoveRendererProcessLimit feature allows the full system process
    // limit to be used, so creating half of the limit above is not enough to
    // reach the limit.
    EXPECT_FALSE(RenderProcessHostImpl::IsProcessLimitReached());

    // If there is no known limit on this platform, no limit will ever be
    // imposed, so return early.
    if (RenderProcessHostImpl::IsPlatformProcessLimitUnknownForTesting()) {
      return;
    }

    // Otherwise, create enough processes to reach the other half of the limit.
    for (size_t i = 0; i < max_platform_renderer_process_count; ++i) {
      hosts.push_back(
          std::make_unique<MockRenderProcessHost>(browser_context()));
    }
  }

  // Verify that the renderer sharing will happen.
  EXPECT_TRUE(RenderProcessHostImpl::IsProcessLimitReached());
}
#endif

#if BUILDFLAG(IS_ANDROID)
// Test that Android does not use a renderer process limit.
TEST_F(RenderProcessHostUnitTest, NoRendererProcessLimitOnAndroid) {
  // Add a few dummy process hosts.
  static constexpr size_t kMaxRendererProcessCountForTesting = 82;
  std::vector<std::unique_ptr<MockRenderProcessHost>> hosts;
  for (size_t i = 0; i < kMaxRendererProcessCountForTesting; ++i) {
    hosts.push_back(std::make_unique<MockRenderProcessHost>(browser_context()));
  }

  // Verify that the renderer sharing still won't happen.
  EXPECT_FALSE(RenderProcessHostImpl::IsProcessLimitReached());
}
#endif

// Tests that RenderProcessHost reuse considers committed sites correctly.
TEST_F(RenderProcessHostUnitTest, ReuseCommittedSite) {
  const GURL kUrl1("http://foo.com");
  const GURL kUrl2("http://bar.com");

  // BFCache is disabled for this test because the process for |kUrl1| is
  // cached and reused after the navigation to |kUrl2| with BFCache enabled. The
  // test expects that a new process (either spare or created) is used instead.
  contents()->GetController().GetBackForwardCache().DisableForTesting(
      BackForwardCache::TEST_REQUIRES_NO_CACHING);

  // At first, trying to get a RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should return a new process.
  scoped_refptr<SiteInstanceImpl> site_instance =
      SiteInstanceImpl::CreateReusableInstanceForTesting(browser_context(),
                                                         kUrl1);
  EXPECT_NE(main_test_rfh()->GetProcess(), site_instance->GetProcess());
  EXPECT_EQ(SiteInstanceProcessAssignment::CREATED_NEW_PROCESS,
            site_instance->GetLastProcessAssignmentOutcome());

  // Have the main frame navigate to the first url. Getting a RenderProcessHost
  // with the kReusePendingOrCommittedSite policy should now return the
  // process of the main RFH.
  NavigateAndCommit(kUrl1);
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl1);
  EXPECT_EQ(main_test_rfh()->GetProcess(), site_instance->GetProcess());
  EXPECT_EQ(SiteInstanceProcessAssignment::REUSED_EXISTING_PROCESS,
            site_instance->GetLastProcessAssignmentOutcome());

  // Navigate away. Getting a RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should again return a new process.
  NavigateAndCommit(kUrl2);
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl1);
  EXPECT_NE(main_test_rfh()->GetProcess(), site_instance->GetProcess());
  EXPECT_EQ(RenderProcessHostImpl::IsSpareProcessKeptAtAllTimes()
                ? SiteInstanceProcessAssignment::USED_SPARE_PROCESS
                : SiteInstanceProcessAssignment::CREATED_NEW_PROCESS,
            site_instance->GetLastProcessAssignmentOutcome());

  // Now add a subframe that navigates to kUrl1. Getting a RenderProcessHost
  // with the kReusePendingOrCommittedSite policy for kUrl1 should now
  // return the process of the subframe RFH.
  std::string unique_name("uniqueName0");
  main_test_rfh()->OnCreateChildFrame(
      process()->GetNextRoutingID(),
      TestRenderFrameHost::CreateStubFrameRemote(),
      TestRenderFrameHost::CreateStubBrowserInterfaceBrokerReceiver(),
      TestRenderFrameHost::CreateStubPolicyContainerBindParams(),
      TestRenderFrameHost::CreateStubAssociatedInterfaceProviderReceiver(),
      blink::mojom::TreeScopeType::kDocument, std::string(), unique_name, false,
      blink::LocalFrameToken(), base::UnguessableToken::Create(),
      blink::DocumentToken(), base::UnguessableToken::Create(),
      blink::InitiatorStateToken(), blink::FramePolicy(),
      blink::mojom::FrameOwnerProperties(),
      blink::FrameOwnerElementType::kIframe, ukm::kInvalidSourceId);
  TestRenderFrameHost* subframe =
      static_cast<TestRenderFrameHost*>(contents()
                                            ->GetPrimaryFrameTree()
                                            .root()
                                            ->child_at(0)
                                            ->current_frame_host());
  subframe = static_cast<TestRenderFrameHost*>(
      NavigationSimulator::NavigateAndCommitFromDocument(kUrl1, subframe));
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl1);
  EXPECT_EQ(subframe->GetProcess(), site_instance->GetProcess());
  EXPECT_EQ(SiteInstanceProcessAssignment::REUSED_EXISTING_PROCESS,
            site_instance->GetLastProcessAssignmentOutcome());
}

// Check that only new processes that haven't yet hosted any web content are
// allowed to be reused to host a site requiring a dedicated process.
TEST_F(RenderProcessHostUnitTest, IsUnused) {
  const GURL kUrl1("http://foo.com");

  // A process for a SiteInstance that has no site should be able to host any
  // site that requires a dedicated process.
  EXPECT_FALSE(main_test_rfh()->GetSiteInstance()->HasSite());
  EXPECT_TRUE(main_test_rfh()->GetProcess()->IsUnused());
  {
    scoped_refptr<SiteInstanceImpl> site_instance =
        SiteInstanceImpl::Create(browser_context());
    EXPECT_FALSE(site_instance->HasSite());
    EXPECT_TRUE(site_instance->GetOrCreateProcessForTesting()->IsUnused());
  }

  // Navigation should mark the process as unable to become a dedicated process
  // for arbitrary sites.
  NavigateAndCommit(kUrl1);
  EXPECT_FALSE(main_test_rfh()->GetProcess()->IsUnused());

  // A process for a SiteInstance with a preassigned site should be considered
  // "used" from the point the process is created via GetProcess().
  {
    scoped_refptr<SiteInstanceImpl> site_instance = CreateForUrl(kUrl1);
    EXPECT_FALSE(site_instance->GetOrCreateProcessForTesting()->IsUnused());
  }
}

TEST_F(RenderProcessHostUnitTest, ReuseUnmatchedServiceWorkerProcess) {
  const GURL kUrl("https://foo.com");

  // Gets a RenderProcessHost for an unmatched service worker.
  scoped_refptr<SiteInstanceImpl> sw_site_instance1 =
      CreateForServiceWorker(kUrl);
  RenderProcessHost* sw_host1 =
      sw_site_instance1->GetOrCreateProcessForTesting();
  EXPECT_EQ(SiteInstanceProcessAssignment::CREATED_NEW_PROCESS,
            sw_site_instance1->GetLastProcessAssignmentOutcome());

  // Getting a RenderProcessHost for a service worker with DEFAULT reuse policy
  // should not reuse the existing service worker's process. We create this
  // second service worker to test the "find the newest process" logic later.
  scoped_refptr<SiteInstanceImpl> sw_site_instance2 =
      CreateForServiceWorker(kUrl);
  RenderProcessHost* sw_host2 =
      sw_site_instance2->GetOrCreateProcessForTesting();
  EXPECT_NE(sw_host1, sw_host2);
  EXPECT_EQ(SiteInstanceProcessAssignment::CREATED_NEW_PROCESS,
            sw_site_instance2->GetLastProcessAssignmentOutcome());

  // Getting a RenderProcessHost for a navigation to the same site must reuse
  // the newest unmatched service worker's process (i.e., sw_host2).
  scoped_refptr<SiteInstanceImpl> site_instance1 = CreateForUrl(kUrl);
  EXPECT_EQ(sw_host2, site_instance1->GetOrCreateProcessForTesting());
  EXPECT_EQ(SiteInstanceProcessAssignment::REUSED_EXISTING_PROCESS,
            site_instance1->GetLastProcessAssignmentOutcome());

  // Getting a RenderProcessHost for a navigation to the same site must reuse
  // the newest unmatched service worker's process (i.e., sw_host1). sw_host2
  // is no longer unmatched, so sw_host1 is now the newest (and only) process
  // with a corresponding unmatched service worker.
  scoped_refptr<SiteInstanceImpl> site_instance2 = CreateForUrl(kUrl);
  EXPECT_EQ(sw_host1, site_instance2->GetOrCreateProcessForTesting());
  EXPECT_EQ(SiteInstanceProcessAssignment::REUSED_EXISTING_PROCESS,
            site_instance2->GetLastProcessAssignmentOutcome());

  // Getting a RenderProcessHost for a navigation should return a new process
  // because there is no unmatched service worker's process.
  scoped_refptr<SiteInstanceImpl> site_instance3 = CreateForUrl(kUrl);
  EXPECT_NE(sw_host1, site_instance3->GetOrCreateProcessForTesting());
  EXPECT_NE(sw_host2, site_instance3->GetProcess());
  EXPECT_EQ(SiteInstanceProcessAssignment::CREATED_NEW_PROCESS,
            site_instance3->GetLastProcessAssignmentOutcome());
}

class UnsuitableHostContentBrowserClient : public ContentBrowserClient {
 public:
  UnsuitableHostContentBrowserClient() {}
  ~UnsuitableHostContentBrowserClient() override {}

 private:
  bool IsSuitableHost(RenderProcessHost* process_host,
                      const SecurityPrincipal& security_principal) override {
    return false;
  }
};

// Check that an unmatched ServiceWorker process is not reused when it's not a
// suitable host for the destination URL.  See https://crbug.com/782349.
TEST_F(RenderProcessHostUnitTest,
       DontReuseUnsuitableUnmatchedServiceWorkerProcess) {
  const GURL kUrl("https://foo.com");

  // Gets a RenderProcessHost for an unmatched service worker.
  scoped_refptr<SiteInstanceImpl> sw_site_instance =
      CreateForServiceWorker(kUrl);
  RenderProcessHost* sw_host = sw_site_instance->GetOrCreateProcessForTesting();
  EXPECT_EQ(SiteInstanceProcessAssignment::CREATED_NEW_PROCESS,
            sw_site_instance->GetLastProcessAssignmentOutcome());

  // Simulate a situation where |sw_host| won't be considered suitable for
  // future navigations to |kUrl|.  In https://crbug.com/782349, this happened
  // when |kUrl| corresponded to a nonexistent extension, but
  // chrome-extension:// URLs can't be tested inside content/.  Instead,
  // install a ContentBrowserClient which will return false when IsSuitableHost
  // is consulted.
  UnsuitableHostContentBrowserClient modified_client;
  ContentBrowserClient* regular_client =
      SetBrowserClientForTesting(&modified_client);

  // Discard the spare, so it cannot be considered by the GetProcess call below.
  SpareRenderProcessHostManagerImpl::Get().CleanupSparesForTesting();

  // Now, getting a RenderProcessHost for a navigation to the same site should
  // not reuse the unmatched service worker's process (i.e., |sw_host|), as
  // it's unsuitable.
  scoped_refptr<SiteInstanceImpl> site_instance = CreateForUrl(kUrl);
  EXPECT_NE(sw_host, site_instance->GetOrCreateProcessForTesting());
  EXPECT_EQ(SiteInstanceProcessAssignment::CREATED_NEW_PROCESS,
            sw_site_instance->GetLastProcessAssignmentOutcome());

  SetBrowserClientForTesting(regular_client);
}

TEST_F(RenderProcessHostUnitTest, ReuseServiceWorkerProcessForServiceWorker) {
  const GURL kUrl("https://foo.com");

  // Gets a RenderProcessHost for a service worker.
  scoped_refptr<SiteInstanceImpl> sw_site_instance1 =
      CreateForServiceWorker(kUrl,
                             /*can_reuse_process=*/true);
  RenderProcessHost* sw_host1 =
      sw_site_instance1->GetOrCreateProcessForTesting();
  EXPECT_EQ(SiteInstanceProcessAssignment::CREATED_NEW_PROCESS,
            sw_site_instance1->GetLastProcessAssignmentOutcome());

  // Getting a RenderProcessHost for a service worker with DEFAULT reuse policy
  // should not reuse the existing service worker's process. This is because
  // we use DEFAULT reuse policy for a service worker when we have failed to
  // start the service worker and want to use a new process. We create this
  // second service worker to test the "find the newest process" logic later.
  scoped_refptr<SiteInstanceImpl> sw_site_instance2 =
      CreateForServiceWorker(kUrl);
  RenderProcessHost* sw_host2 =
      sw_site_instance2->GetOrCreateProcessForTesting();
  EXPECT_NE(sw_host1, sw_host2);
  EXPECT_EQ(SiteInstanceProcessAssignment::CREATED_NEW_PROCESS,
            sw_site_instance2->GetLastProcessAssignmentOutcome());

  // Getting a RenderProcessHost for a service worker of the same site with
  // kReusePendingOrCommittedSite reuse policy should reuse the newest
  // unmatched service worker's process (i.e., sw_host2).
  scoped_refptr<SiteInstanceImpl> sw_site_instance3 =
      CreateForServiceWorker(kUrl,
                             /*can_reuse_process=*/true);
  RenderProcessHost* sw_host3 =
      sw_site_instance3->GetOrCreateProcessForTesting();
  EXPECT_EQ(sw_host2, sw_host3);
  EXPECT_EQ(SiteInstanceProcessAssignment::REUSED_EXISTING_PROCESS,
            sw_site_instance3->GetLastProcessAssignmentOutcome());

  // Getting a RenderProcessHost for a service worker of the same site with
  // kReusePendingOrCommittedSite reuse policy should reuse the newest
  // unmatched service worker's process (i.e., sw_host2). sw_host3 doesn't cause
  // sw_host2 to be considered matched, so we can keep putting more service
  // workers in that process.
  scoped_refptr<SiteInstanceImpl> sw_site_instance4 =
      CreateForServiceWorker(kUrl,
                             /*can_reuse_process=*/true);
  RenderProcessHost* sw_host4 =
      sw_site_instance4->GetOrCreateProcessForTesting();
  EXPECT_EQ(sw_host2, sw_host4);
  EXPECT_EQ(SiteInstanceProcessAssignment::REUSED_EXISTING_PROCESS,
            sw_site_instance4->GetLastProcessAssignmentOutcome());

  // Getting a RenderProcessHost for a navigation to the same site must reuse
  // the newest unmatched service worker's process (i.e., sw_host2).
  scoped_refptr<SiteInstanceImpl> site_instance1 = CreateForUrl(kUrl);
  EXPECT_EQ(sw_host2, site_instance1->GetOrCreateProcessForTesting());
  EXPECT_EQ(SiteInstanceProcessAssignment::REUSED_EXISTING_PROCESS,
            site_instance1->GetLastProcessAssignmentOutcome());

  // Getting a RenderProcessHost for a navigation to the same site must reuse
  // the newest unmatched service worker's process (i.e., sw_host1). sw_host2
  // is no longer unmatched, so sw_host1 is now the newest (and only) process
  // with a corresponding unmatched service worker.
  scoped_refptr<SiteInstanceImpl> site_instance2 = CreateForUrl(kUrl);
  EXPECT_EQ(sw_host1, site_instance2->GetOrCreateProcessForTesting());
  EXPECT_EQ(SiteInstanceProcessAssignment::REUSED_EXISTING_PROCESS,
            site_instance2->GetLastProcessAssignmentOutcome());
}

TEST_F(RenderProcessHostUnitTest,
       ReuseServiceWorkerProcessInProcessPerSitePolicy) {
  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kProcessPerSite);
  const GURL kUrl("http://foo.com");

  // Gets a RenderProcessHost for a service worker with process-per-site flag.
  scoped_refptr<SiteInstanceImpl> sw_site_instance1 =
      CreateForServiceWorker(kUrl);
  RenderProcessHost* sw_host1 =
      sw_site_instance1->GetOrCreateProcessForTesting();
  EXPECT_EQ(SiteInstanceProcessAssignment::CREATED_NEW_PROCESS,
            sw_site_instance1->GetLastProcessAssignmentOutcome());

  // Getting a RenderProcessHost for a service worker of the same site with
  // process-per-site flag should reuse the unmatched service worker's process.
  scoped_refptr<SiteInstanceImpl> sw_site_instance2 =
      CreateForServiceWorker(kUrl);
  RenderProcessHost* sw_host2 =
      sw_site_instance2->GetOrCreateProcessForTesting();
  EXPECT_EQ(sw_host1, sw_host2);
  EXPECT_EQ(SiteInstanceProcessAssignment::REUSED_EXISTING_PROCESS,
            sw_site_instance2->GetLastProcessAssignmentOutcome());

  // Getting a RenderProcessHost for a navigation to the same site with
  // process-per-site flag should reuse the unmatched service worker's process.
  scoped_refptr<SiteInstanceImpl> sw_site_instance3 = CreateForUrl(kUrl);
  RenderProcessHost* sw_host3 =
      sw_site_instance3->GetOrCreateProcessForTesting();
  EXPECT_EQ(sw_host1, sw_host3);
  EXPECT_EQ(SiteInstanceProcessAssignment::REUSED_EXISTING_PROCESS,
            sw_site_instance3->GetLastProcessAssignmentOutcome());

  // Getting a RenderProcessHost for a navigation to the same site again with
  // process-per-site flag should reuse the unmatched service worker's process.
  scoped_refptr<SiteInstanceImpl> sw_site_instance4 = CreateForUrl(kUrl);
  RenderProcessHost* sw_host4 =
      sw_site_instance4->GetOrCreateProcessForTesting();
  EXPECT_EQ(sw_host1, sw_host4);
  EXPECT_EQ(SiteInstanceProcessAssignment::REUSED_EXISTING_PROCESS,
            sw_site_instance4->GetLastProcessAssignmentOutcome());
}

TEST_F(RenderProcessHostUnitTest, DoNotReuseOtherSiteServiceWorkerProcess) {
  const GURL kUrl1("https://foo.com");
  const GURL kUrl2("https://bar.com");

  // Gets a RenderProcessHost for a service worker.
  scoped_refptr<SiteInstanceImpl> sw_site_instance1 =
      CreateForServiceWorker(kUrl1);
  RenderProcessHost* sw_host1 =
      sw_site_instance1->GetOrCreateProcessForTesting();
  EXPECT_EQ(SiteInstanceProcessAssignment::CREATED_NEW_PROCESS,
            sw_site_instance1->GetLastProcessAssignmentOutcome());

  // Getting a RenderProcessHost for a service worker of a different site should
  // return a new process because there is no reusable process.
  scoped_refptr<SiteInstanceImpl> sw_site_instance2 = CreateForUrl(kUrl2);
  EXPECT_NE(sw_host1, sw_site_instance2->GetOrCreateProcessForTesting());
  EXPECT_EQ(SiteInstanceProcessAssignment::CREATED_NEW_PROCESS,
            sw_site_instance2->GetLastProcessAssignmentOutcome());
}

// Tests that RenderProcessHost will not consider reusing a process that has
// committed an error page.
TEST_F(RenderProcessHostUnitTest, DoNotReuseError) {
  // This test depends on a network error occurring on back navigation.
  // This cannot happen if the page is restored from the back-forward
  // cache, because no network requests would be made.
  contents()->GetController().GetBackForwardCache().DisableForTesting(
      BackForwardCache::TEST_REQUIRES_NO_CACHING);
  const GURL kUrl1("http://foo.com");
  const GURL kUrl2("http://bar.com");

  // Isolate |kUrl1| so we can't get a default SiteInstance for it.
  ChildProcessSecurityPolicyImpl::GetInstance()->AddFutureIsolatedOrigins(
      {url::Origin::Create(kUrl1)},
      ChildProcessSecurityPolicy::IsolatedOriginSource::TEST,
      browser_context());

  // At first, trying to get a RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should return a new process.
  scoped_refptr<SiteInstanceImpl> site_instance =
      SiteInstanceImpl::CreateReusableInstanceForTesting(browser_context(),
                                                         kUrl1);
  EXPECT_NE(main_test_rfh()->GetProcess(), site_instance->GetProcess());

  // Have the main frame navigate to the first url. Getting a RenderProcessHost
  // with the kReusePendingOrCommittedSite policy should now return the
  // process of the main RFH.
  NavigateAndCommit(kUrl1);
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl1);
  EXPECT_EQ(main_test_rfh()->GetProcess(), site_instance->GetProcess());

  // Navigate away. Getting a RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should again return a new process.
  NavigateAndCommit(kUrl2);
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl1);
  EXPECT_NE(main_test_rfh()->GetProcess(), site_instance->GetProcess());

  // Navigate back and simulate an error. Getting a RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should return a new process.
  NavigationSimulator::GoBackAndFail(contents(), net::ERR_TIMED_OUT);
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl1);
  EXPECT_NE(main_test_rfh()->GetProcess(), site_instance->GetProcess());
}

TEST_F(RenderProcessHostUnitTest, GetLiveCount) {
  // Make sure that there are no hosts initially, as the harness creates one.
  SetContents(nullptr);
  EXPECT_EQ(RenderProcessHostImpl::GetLiveCount(), 0U);
  EXPECT_EQ(RenderProcessHostImpl::GetCount(), 0U);

  auto host1 = std::make_unique<MockRenderProcessHost>(browser_context());
  EXPECT_EQ(RenderProcessHostImpl::GetLiveCount(), 0U);

  host1->Init();
  EXPECT_EQ(RenderProcessHostImpl::GetLiveCount(), 1U);

  auto host2 = std::make_unique<MockRenderProcessHost>(browser_context());
  host2->Init();
  EXPECT_EQ(RenderProcessHostImpl::GetLiveCount(), 2U);

  host1->SimulateRenderProcessExit(
      base::TerminationStatus::TERMINATION_STATUS_NORMAL_TERMINATION, 0);
  EXPECT_EQ(RenderProcessHostImpl::GetLiveCount(), 1U);
}

// Tests that RenderProcessHost reuse considers navigations correctly.
TEST_F(RenderProcessHostUnitTest, ReuseNavigationProcess) {
  const GURL kUrl1("http://foo.com");
  const GURL kUrl2("http://bar.com");

  // At first, trying to get a RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should return a new process.
  scoped_refptr<SiteInstanceImpl> site_instance =
      SiteInstanceImpl::CreateReusableInstanceForTesting(browser_context(),
                                                         kUrl1);
  EXPECT_NE(main_test_rfh()->GetProcess(), site_instance->GetProcess());

  // Start a navigation. Now Getting RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should return the current process.
  auto navigation =
      NavigationSimulator::CreateRendererInitiated(kUrl1, main_test_rfh());
  navigation->Start();
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl1);
  EXPECT_EQ(main_test_rfh()->GetProcess(), site_instance->GetProcess());

  // Finish the navigation and start a new cross-site one. Getting
  // RenderProcessHost with the kReusePendingOrCommittedSite policy should
  // return the process of the speculative RenderFrameHost.
  navigation->Commit();
  navigation = NavigationSimulator::CreateBrowserInitiated(kUrl2, contents());
  navigation->Start();
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl2);
  EXPECT_EQ(contents()->GetSpeculativePrimaryMainFrame()->GetProcess(),
            site_instance->GetProcess());

  // Remember the process id and cancel the navigation. Getting
  // RenderProcessHost with the kReusePendingOrCommittedSite policy should
  // no longer return the process of the speculative RenderFrameHost.
  ChildProcessId speculative_process_host_id =
      contents()->GetSpeculativePrimaryMainFrame()->GetProcess()->GetID();
  navigation->Fail(net::ERR_ABORTED);
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl2);
  EXPECT_NE(speculative_process_host_id, site_instance->GetProcess()->GetID());
}

// Tests that RenderProcessHost reuse considers navigations correctly during
// redirects in a renderer-initiated navigation.    Also ensures that with
// --site-per-process, there's no mismatch in origin locks for
// https://crbug.com/773809.
TEST_F(RenderProcessHostUnitTest,
       ReuseNavigationProcessRedirectsRendererInitiated) {
  const GURL kUrl("http://foo.com");
  const GURL kRedirectUrl1("http://foo.com/redirect");
  const GURL kRedirectUrl2("http://bar.com");

  // At first, trying to get a RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should return a new process.
  scoped_refptr<SiteInstanceImpl> site_instance =
      SiteInstanceImpl::CreateReusableInstanceForTesting(browser_context(),
                                                         kUrl);
  EXPECT_NE(main_test_rfh()->GetProcess(), site_instance->GetProcess());

  // Start a navigation. Now getting RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should return the current process.
  auto simulator =
      NavigationSimulator::CreateRendererInitiated(kUrl, main_test_rfh());
  simulator->Start();

  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl);
  // Note that with --site-per-process, the GetProcess() call on
  // |site_instance| will also lock the current process to http://foo.com.
  EXPECT_EQ(main_test_rfh()->GetProcess(), site_instance->GetProcess());

  // Simulate a same-site redirect. Getting RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should return the current process.
  simulator->Redirect(kRedirectUrl1);
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl);
  EXPECT_EQ(main_test_rfh()->GetProcess(), site_instance->GetProcess());

  // Simulate a cross-site redirect.  Getting a RenderProcessHost with the
  // kReusePendingOrCommittedSite policy for the initial foo.com site should
  // no longer return the original process.  Getting a RenderProcessHost with
  // the kReusePendingOrCommittedSite policy for the new bar.com site should
  // return the the original process, unless we're in --site-per-process mode.
  simulator->Redirect(kRedirectUrl2);
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl);
  EXPECT_NE(main_test_rfh()->GetProcess(), site_instance->GetProcess());
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kRedirectUrl2);
  if (AreAllSitesIsolatedForTesting()) {
    // In --site-per-process, we should've recognized that we will need to swap
    // to a new process; however, the new process won't be created until
    // ready-to-commit time, when the final response comes from bar.com.  Thus,
    // we should have neither foo.com nor bar.com in the original process's
    // list of pending sites, and |site_instance| should create a brand new
    // process that does not match any existing one.  In
    // https://crbug.com/773809, the site_instance->GetProcess() call tried to
    // reuse the original process (already locked to foo.com), leading to
    // origin lock mismatch.
    EXPECT_NE(main_test_rfh()->GetProcess(), site_instance->GetProcess());
  } else {
    EXPECT_EQ(main_test_rfh()->GetProcess(), site_instance->GetProcess());
  }

  // Once the navigation is ready to commit, getting RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should return the current
  // process for the final site, but not the initial one.
  simulator->ReadyToCommit();
  RenderProcessHost* post_redirect_process =
      simulator->GetFinalRenderFrameHost()->GetProcess();
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl);
  EXPECT_NE(main_test_rfh()->GetProcess(), site_instance->GetProcess());
  EXPECT_NE(post_redirect_process, site_instance->GetProcess());
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kRedirectUrl2);
  EXPECT_EQ(post_redirect_process, site_instance->GetProcess());
}

// Tests that RenderProcessHost reuse considers navigations correctly during
// redirects in a browser-initiated navigation.
TEST_F(RenderProcessHostUnitTest,
       ReuseNavigationProcessRedirectsBrowserInitiated) {
  const GURL kInitialUrl("http://google.com");
  const GURL kUrl("http://foo.com");
  const GURL kRedirectUrl1("http://foo.com/redirect");
  const GURL kRedirectUrl2("http://bar.com");

  NavigateAndCommit(kInitialUrl);

  // At first, trying to get a RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should return a new process.
  scoped_refptr<SiteInstanceImpl> site_instance =
      SiteInstanceImpl::CreateReusableInstanceForTesting(browser_context(),
                                                         kUrl);
  EXPECT_NE(main_test_rfh()->GetProcess(), site_instance->GetProcess());

  // Start a navigation. Now getting RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should return the speculative
  // process.
  contents()->GetController().LoadURL(kUrl, Referrer(),
                                      ui::PAGE_TRANSITION_TYPED, std::string());
  main_test_rfh()->SimulateBeforeUnloadCompleted(true);
  ChildProcessId speculative_process_host_id =
      contents()->GetSpeculativePrimaryMainFrame()->GetProcess()->GetID();
  bool speculative_is_default_site_instance =
      contents()
          ->GetSpeculativePrimaryMainFrame()
          ->GetSiteInstance()
          ->IsDefaultSiteInstance();
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl);
  EXPECT_EQ(speculative_process_host_id, site_instance->GetProcess()->GetID());

  // Simulate a same-site redirect. Getting RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should return the speculative
  // process.
  main_test_rfh()->SimulateRedirect(kRedirectUrl1);
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl);
  EXPECT_EQ(speculative_process_host_id, site_instance->GetProcess()->GetID());

  // Simulate a cross-site redirect. Getting a RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should no longer return the
  // speculative process: neither for the new site nor for the initial site we
  // were trying to navigate to. It shouldn't return the current process either.
  main_test_rfh()->SimulateRedirect(kRedirectUrl2);
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl);
  EXPECT_NE(main_test_rfh()->GetProcess(), site_instance->GetProcess());
  EXPECT_NE(speculative_process_host_id, site_instance->GetProcess()->GetID());
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kRedirectUrl2);
  EXPECT_NE(main_test_rfh()->GetProcess(), site_instance->GetProcess());
  if (AreStrictSiteInstancesEnabled()) {
    EXPECT_NE(speculative_process_host_id,
              site_instance->GetProcess()->GetID());
  } else {
    EXPECT_TRUE(speculative_is_default_site_instance);
    // The process ID should be the same as the default SiteInstance because
    // kRedirectUrl1 and kRedirectUrl2 do not require a dedicated process.
    EXPECT_EQ(speculative_process_host_id,
              site_instance->GetProcess()->GetID());
  }

  // Once the navigation is ready to commit, Getting RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should return the new speculative
  // process for the final site, but not the initial one. The current process
  // shouldn't be returned either.
  main_test_rfh()->PrepareForCommit();
  speculative_process_host_id =
      contents()->GetSpeculativePrimaryMainFrame()->GetProcess()->GetID();
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl);
  EXPECT_NE(main_test_rfh()->GetProcess(), site_instance->GetProcess());
  EXPECT_NE(speculative_process_host_id, site_instance->GetProcess()->GetID());
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kRedirectUrl2);
  EXPECT_EQ(speculative_process_host_id, site_instance->GetProcess()->GetID());
}

// Tests that RenderProcessHost reuse works correctly even if the site URL of a
// URL we're navigating to changes.
TEST_F(RenderProcessHostUnitTest, ReuseExpectedSiteURLChanges) {
  if (AreAllSitesIsolatedForTesting())
    return;

  const GURL kUrl("http://foo.com");
  const GURL kModifiedSiteUrl("custom-scheme://custom");

  // At first, trying to get a RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should return a new process.
  scoped_refptr<SiteInstanceImpl> site_instance =
      SiteInstanceImpl::CreateReusableInstanceForTesting(browser_context(),
                                                         kUrl);
  EXPECT_NE(main_test_rfh()->GetProcess(), site_instance->GetProcess());

  // Start a navigation. Getting a RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should now return the process of the
  // main RFH.
  auto navigation =
      NavigationSimulator::CreateRendererInitiated(kUrl, main_test_rfh());
  navigation->Start();
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl);
  EXPECT_EQ(main_test_rfh()->GetProcess(), site_instance->GetProcess());

  // Install the custom ContentBrowserClient. Site URLs are now modified.
  // Getting a RenderProcessHost with the kReusePendingOrCommittedSite policy
  // should no longer return the process of the main RFH, as the RFH is
  // registered with the normal site URL.
  EffectiveURLContentBrowserClient modified_client(
      kUrl, kModifiedSiteUrl, /* requires_dedicated_process */ false);
  ContentBrowserClient* regular_client =
      SetBrowserClientForTesting(&modified_client);
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl);
  EXPECT_NE(main_test_rfh()->GetProcess(), site_instance->GetProcess());

  // Have the navigation commit. Getting a RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should now return the process of the
  // main RFH, as it was registered with the modified site URL at commit time.
  navigation->Commit();
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl);
  EXPECT_EQ(main_test_rfh()->GetProcess(), site_instance->GetProcess());

  // Start a reload. Getting a RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should return the process of the
  // main RFH.
  contents()->GetController().Reload(ReloadType::NORMAL, false);
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl);
  EXPECT_EQ(main_test_rfh()->GetProcess(), site_instance->GetProcess());

  // Remove the custom ContentBrowserClient. Site URLs are back to normal.
  // Getting a RenderProcessHost with the kReusePendingOrCommittedSite policy
  // should no longer return the process of the main RFH, as it is registered
  // with the modified site URL.
  SetBrowserClientForTesting(regular_client);
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl);
  EXPECT_NE(main_test_rfh()->GetProcess(), site_instance->GetProcess());

  // Finish the reload. Getting a RenderProcessHost with the
  // kReusePendingOrCommittedSite policy should now return the process of the
  // main RFH, as it was registered with the regular site URL when it committed.
  main_test_rfh()->PrepareForCommit();
  main_test_rfh()->SendNavigate(0, true, kUrl);
  site_instance = SiteInstanceImpl::CreateReusableInstanceForTesting(
      browser_context(), kUrl);
  EXPECT_EQ(main_test_rfh()->GetProcess(), site_instance->GetProcess());
}

// Helper test class to modify the StoragePartition returned for a particular
// site URL.
class StoragePartitionContentBrowserClient : public ContentBrowserClient {
 public:
  StoragePartitionContentBrowserClient(const GURL& site,
                                       const std::string& partition_domain,
                                       const std::string& partition_name)
      : site_(site),
        partition_domain_(partition_domain),
        partition_name_(partition_name) {}
  ~StoragePartitionContentBrowserClient() override {}

 private:
  StoragePartitionConfig GetStoragePartitionConfigForSite(
      BrowserContext* browser_context,
      const GURL& site) override {
    if (site == site_) {
      return StoragePartitionConfig::Create(browser_context, partition_domain_,
                                            partition_name_,
                                            false /* in_memory */);
    }

    return StoragePartitionConfig::CreateDefault(browser_context);
  }

  GURL site_;
  std::string partition_domain_;
  std::string partition_name_;
};

// Check that a SiteInstance cannot reuse a RenderProcessHost in a different
// StoragePartition.
TEST_F(RenderProcessHostUnitTest,
       DoNotReuseProcessInDifferentStoragePartition) {
  const GURL kUrl("https://foo.com");
  NavigateAndCommit(kUrl);

  // Change foo.com SiteInstances to use a different StoragePartition.
  StoragePartitionContentBrowserClient modified_client(kUrl, "foo_domain",
                                                       "foo_name");
  ContentBrowserClient* regular_client =
      SetBrowserClientForTesting(&modified_client);

  // Create a foo.com SiteInstance and check that its process does not
  // reuse the foo process from the first navigation, since it's now in a
  // different StoragePartition.
  scoped_refptr<SiteInstanceImpl> site_instance =
      SiteInstanceImpl::CreateReusableInstanceForTesting(browser_context(),
                                                         kUrl);
  RenderProcessHost* process = site_instance->GetProcess();
  EXPECT_NE(main_test_rfh()->GetProcess(), process);
  EXPECT_NE(main_test_rfh()->GetProcess()->GetStoragePartition(),
            process->GetStoragePartition());

  // Commit a navigation to foo.com in a new WebContents, so that there is a
  // reusable foo.com process in the new StoragePartition.
  std::unique_ptr<WebContents> contents(CreateTestWebContents());
  static_cast<TestWebContents*>(contents.get())->NavigateAndCommit(kUrl);
  RenderProcessHost* foo_process_in_new_partition =
      contents->GetPrimaryMainFrame()->GetProcess();

  // Create another reusable foo.com SiteInstance in the new StoragePartition,
  // and ensure that this SiteInstance reuse the process just created in that
  // same StoragePartition.
  scoped_refptr<SiteInstanceImpl> site_instance2 =
      SiteInstanceImpl::CreateReusableInstanceForTesting(browser_context(),
                                                         kUrl);
  RenderProcessHost* process2 = site_instance2->GetProcess();
  EXPECT_EQ(foo_process_in_new_partition, process2);
  EXPECT_EQ(foo_process_in_new_partition->GetStoragePartition(),
            process2->GetStoragePartition());
  EXPECT_NE(main_test_rfh()->GetProcess(), process2);
  EXPECT_NE(main_test_rfh()->GetProcess()->GetStoragePartition(),
            process2->GetStoragePartition());

  SetBrowserClientForTesting(regular_client);
}

// Check that a SiteInstance cannot reuse a ServiceWorker process in a
// different StoragePartition.
TEST_F(RenderProcessHostUnitTest,
       DoNotReuseServiceWorkerProcessInDifferentStoragePartition) {
  const GURL kUrl("https://foo.com");

  // Create a RenderProcessHost for a service worker.
  scoped_refptr<SiteInstanceImpl> sw_site_instance =
      CreateForServiceWorker(kUrl);
  RenderProcessHost* sw_process =
      sw_site_instance->GetOrCreateProcessForTesting();

  // Change foo.com SiteInstances to use a different StoragePartition.
  StoragePartitionContentBrowserClient modified_client(kUrl, "foo_domain",
                                                       "foo_name");
  ContentBrowserClient* regular_client =
      SetBrowserClientForTesting(&modified_client);

  // Create a foo.com SiteInstance and check that its process does not reuse
  // the ServiceWorker foo.com process, since it's now in a different
  // StoragePartition.
  scoped_refptr<SiteInstanceImpl> site_instance =
      SiteInstanceImpl::CreateReusableInstanceForTesting(browser_context(),
                                                         kUrl);
  RenderProcessHost* process = site_instance->GetProcess();
  EXPECT_NE(sw_process, process);

  // Commit a navigation to foo.com in a new WebContents, so that there is a
  // reusable foo.com process in the new StoragePartition.
  std::unique_ptr<WebContents> contents(CreateTestWebContents());
  static_cast<TestWebContents*>(contents.get())->NavigateAndCommit(kUrl);
  RenderProcessHost* foo_process_in_new_partition =
      contents->GetPrimaryMainFrame()->GetProcess();

  // Create a second foo.com service worker, this time in the new
  // StoragePartition. Ensure that it reuses the process registered for foo.com
  // in that same StoragePartition.
  scoped_refptr<SiteInstanceImpl> sw_site_instance2 =
      SiteInstanceImpl::CreateForServiceWorker(
          browser_context(),
          UrlInfo::CreateForTesting(kUrl, site_instance->GetSecurityPrincipal()
                                              .GetStoragePartitionConfig()),
          /*can_reuse_process=*/true);
  RenderProcessHost* sw_process2 =
      sw_site_instance2->GetOrCreateProcessForTesting();
  EXPECT_EQ(sw_process2, foo_process_in_new_partition);
  EXPECT_NE(sw_process2, sw_process);
  EXPECT_EQ(SiteInstanceProcessAssignment::REUSED_EXISTING_PROCESS,
            sw_site_instance2->GetLastProcessAssignmentOutcome());

  SetBrowserClientForTesting(regular_client);
}

// Check whether we notify the renderer that it has been locked to a site or
// not. This should depend on the URL from the SiteInstance.
TEST_F(RenderProcessHostUnitTest, RendererLockedToSite) {
  struct TestData {
    GURL test_url;
    bool should_lock_renderer;
  } tests[] = {{GURL("http://"), false},
               {GURL("http://foo.com"), true},
               {GURL("http://bar.foo.com"), true},
               {GURL(""), false},
               {GURL("google.com"), false},
               {GURL("http:"), false},
               {GURL("http://user:pass@google.com:99/foo;bar?q=a#ref"), true}};
  for (const auto& test : tests) {
    scoped_refptr<SiteInstanceImpl> site_instance = CreateForUrl(test.test_url);
    auto* host = static_cast<MockRenderProcessHost*>(
        site_instance->GetOrCreateProcessForTesting());
    if (AreAllSitesIsolatedForTesting())
      EXPECT_EQ(test.should_lock_renderer, host->is_renderer_locked_to_site());
    else
      EXPECT_EQ(false, host->is_renderer_locked_to_site());
  }
}

// Checks that SiteInstanceProcessAssignment::UNKNOWN is used as the zero-value
// when no renderer process has been assigned to the SiteInstance yet.
TEST_F(RenderProcessHostUnitTest, ProcessAssignmentDefault) {
  const GURL kUrl("https://foo.com");

  scoped_refptr<SiteInstanceImpl> site_instance = CreateForUrl(kUrl);
  EXPECT_EQ(SiteInstanceProcessAssignment::UNKNOWN,
            site_instance->GetLastProcessAssignmentOutcome());
  EXPECT_FALSE(site_instance->HasProcess());
}

TEST_F(RenderProcessHostUnitTest,
       ProcessAssignmentReuseExistingProcessIfPossible) {
  const GURL kUrl1("https://foo.com");
  const GURL kUrl2("https://foo.com");

  scoped_refptr<SiteInstanceImpl> site_instance1 = CreateForUrl(kUrl1);
  RenderProcessHost* host1 = site_instance1->GetOrCreateProcessForTesting();

  scoped_refptr<SiteInstanceImpl> site_instance2 = CreateForUrl(kUrl2);
  EXPECT_EQ(SiteInstanceProcessAssignment::UNKNOWN,
            site_instance2->GetLastProcessAssignmentOutcome());
  EXPECT_FALSE(site_instance2->HasProcess());

  site_instance2->ReuseExistingProcessIfPossible(host1);
  EXPECT_TRUE(site_instance2->HasProcess());
  EXPECT_EQ(host1, site_instance2->GetProcess());
  EXPECT_EQ(SiteInstanceProcessAssignment::REUSED_EXISTING_PROCESS,
            site_instance2->GetLastProcessAssignmentOutcome());
}

// Tests the GetPendingReuseRefCount() function.
TEST_F(RenderProcessHostUnitTest, GetPendingReuseRefCount) {
  MockRenderProcessHost mock_host(browser_context());

  EXPECT_EQ(0, mock_host.GetPendingReuseRefCountForTesting());

  mock_host.IncrementPendingReuseRefCount();
  EXPECT_EQ(1, mock_host.GetPendingReuseRefCountForTesting());

  mock_host.DecrementPendingReuseRefCount();
  EXPECT_EQ(0, mock_host.GetPendingReuseRefCountForTesting());
}

namespace {

class PrerenderOnlyMockRenderProcessHost : public MockRenderProcessHost {
 public:
  explicit PrerenderOnlyMockRenderProcessHost(BrowserContext* browser_context)
      : MockRenderProcessHost(browser_context) {}

  bool IsOnlyHostingPrerenderedFramesOrEmpty() override { return true; }
  bool HasLoadingFrames() const override { return has_loading_frames_; }
  void set_has_loading_frames(bool has_loading) {
    has_loading_frames_ = has_loading;
  }

 private:
  bool has_loading_frames_ = false;
};

}  // namespace

TEST_F(RenderProcessHostUnitTest, HasWarmLockedProcessAvoidPrewarmContention) {
  const GURL kUrl("https://foo.com");
  ChildProcessSecurityPolicyImpl::GetInstance()->AddFutureIsolatedOrigins(
      {url::Origin::Create(kUrl)},
      ChildProcessSecurityPolicy::IsolatedOriginSource::TEST,
      browser_context());

  scoped_refptr<SiteInstanceImpl> site_instance = CreateForUrl(kUrl);
  const IsolationContext& isolation_context =
      site_instance->GetIsolationContext();
  const SiteInfo& site_info = site_instance->GetSiteInfo();

  PrerenderOnlyMockRenderProcessHost prerender_host(browser_context());
  prerender_host.SetProcessLock(ProcessLock::FromSiteInfo(site_info));
  prerender_host.SetIsUsed();

  // 1. Pending navigation tracker: when
  // kPreferWarmRendererProcessAvoidPrewarmContention is enabled, pending
  // navigations are ignored for kReusePrerenderingProcessForMainFrame.
  RenderProcessHostImpl::AddExpectedNavigationToSite(
      browser_context(), &prerender_host, site_info);
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        features::kPreferWarmRendererProcessAvoidPrewarmContention);
    EXPECT_TRUE(RenderProcessHostImpl::HasWarmLockedProcess(
        browser_context(), isolation_context, site_info,
        ProcessReusePolicy::kReusePrerenderingProcessForMainFrame));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        features::kPreferWarmRendererProcessAvoidPrewarmContention);
    EXPECT_FALSE(RenderProcessHostImpl::HasWarmLockedProcess(
        browser_context(), isolation_context, site_info,
        ProcessReusePolicy::kReusePrerenderingProcessForMainFrame));
    // Non-prerendering reuse policies still consider pending navigations.
    EXPECT_TRUE(RenderProcessHostImpl::HasWarmLockedProcess(
        browser_context(), isolation_context, site_info,
        ProcessReusePolicy::kReusePendingOrCommittedSiteSubframe));
  }
  RenderProcessHostImpl::RemoveExpectedNavigationToSite(
      browser_context(), &prerender_host, site_info);

  // 2. Committed site tracker: when
  // kPreferWarmRendererProcessAvoidPrewarmContention is enabled, the process
  // must also be ready (IsReady() == true) and have no loading frames.
  const GlobalRenderFrameHostId kDummyFrameRoutingId(prerender_host.GetID(), 1);
  prerender_host.RegisterRenderFrameHost(kDummyFrameRoutingId,
                                         /*is_outermost_main_frame=*/true);
  RenderProcessHostImpl::AddFrameWithSite(browser_context(), &prerender_host,
                                          site_info);
  ASSERT_FALSE(prerender_host.IsReady());
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        features::kPreferWarmRendererProcessAvoidPrewarmContention);
    EXPECT_TRUE(RenderProcessHostImpl::HasWarmLockedProcess(
        browser_context(), isolation_context, site_info,
        ProcessReusePolicy::kReusePrerenderingProcessForMainFrame));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        features::kPreferWarmRendererProcessAvoidPrewarmContention);
    EXPECT_FALSE(RenderProcessHostImpl::HasWarmLockedProcess(
        browser_context(), isolation_context, site_info,
        ProcessReusePolicy::kReusePrerenderingProcessForMainFrame));

    prerender_host.SimulateReady();
    ASSERT_TRUE(prerender_host.IsReady());
    prerender_host.set_has_loading_frames(true);
    EXPECT_FALSE(RenderProcessHostImpl::HasWarmLockedProcess(
        browser_context(), isolation_context, site_info,
        ProcessReusePolicy::kReusePrerenderingProcessForMainFrame));
    EXPECT_FALSE(RenderProcessHostImpl::IsReusableWarmLockedProcess(
        &prerender_host, isolation_context, site_info,
        ProcessReusePolicy::kReusePrerenderingProcessForMainFrame));

    prerender_host.set_has_loading_frames(false);
    EXPECT_TRUE(RenderProcessHostImpl::HasWarmLockedProcess(
        browser_context(), isolation_context, site_info,
        ProcessReusePolicy::kReusePrerenderingProcessForMainFrame));
    EXPECT_TRUE(RenderProcessHostImpl::IsReusableWarmLockedProcess(
        &prerender_host, isolation_context, site_info,
        ProcessReusePolicy::kReusePrerenderingProcessForMainFrame));
  }
  RenderProcessHostImpl::RemoveFrameWithSite(browser_context(), &prerender_host,
                                             site_info);
  EXPECT_FALSE(RenderProcessHostImpl::IsReusableWarmLockedProcess(
      &prerender_host, isolation_context, site_info,
      ProcessReusePolicy::kReusePrerenderingProcessForMainFrame));
  prerender_host.UnregisterRenderFrameHost(kDummyFrameRoutingId,
                                           /*is_outermost_main_frame=*/true);
}

// Regression test for https://crbug.com/589891956: verify that if a task posted
// via `PostTaskWhenProcessIsReady()` synchronously triggers `Cleanup()` (which
// dispatches `RenderProcessHostDestroyed()`), the
// `RenderProcessHostIsReadyObserver` does not double-delete itself when
// `CallTask()` returns.
TEST_F(RenderProcessHostUnitTest, PostTaskWhenProcessIsReadyCleanupDuringTask) {
  MockRenderProcessHost host(browser_context());
  host.Init();
  EXPECT_FALSE(host.IsReady());

  bool task_ran = false;
  base::RunLoop run_loop;
  host.PostTaskWhenProcessIsReady(base::BindLambdaForTesting([&]() {
    task_ran = true;
    host.Cleanup();
    run_loop.Quit();
  }));

  host.SimulateReady();
  run_loop.Run();
  EXPECT_TRUE(task_ran);
}

class SpareRenderProcessHostUnitTest : public RenderViewHostImplTestHarness {
 public:
  SpareRenderProcessHostUnitTest() {}

  SpareRenderProcessHostUnitTest(const SpareRenderProcessHostUnitTest&) =
      delete;
  SpareRenderProcessHostUnitTest& operator=(
      const SpareRenderProcessHostUnitTest&) = delete;

  ~SpareRenderProcessHostUnitTest() override = default;

 protected:
  void SetUp() override {
    SetRenderProcessHostFactory(&rph_factory_);
    RenderViewHostImplTestHarness::SetUp();
    SetContents(nullptr);  // Start with no renderers.
    SpareRenderProcessHostManagerImpl::Get().CleanupSparesForTesting();
    while (!rph_factory_.GetProcesses()->empty()) {
      rph_factory_.Remove(rph_factory_.GetProcesses()->back().get());
    }
  }

  void TearDown() override {
    // Important: Reset the max renderer count to leave this process in a
    // pristine state.
    DeleteContents();
    rph_factory_.GetProcesses()->clear();
    RenderProcessHost::SetMaxRendererProcessCount(0);
    RenderViewHostImplTestHarness::TearDown();
  }

  void PruneDeadRenderProcessHosts() {
    std::list<MockRenderProcessHost*> to_remove;
    for (auto& host : *rph_factory_.GetProcesses()) {
      if (!host->IsInitializedAndNotDead()) {
        to_remove.push_back(host.get());
      }
    }
    for (auto* host : to_remove) {
      rph_factory_.Remove(host);
    }
  }

#if BUILDFLAG(IS_ANDROID)
  struct ProcessDiedParams {
    base::android::ChildBindingState binding_state =
        base::android::ChildBindingState::WAIVED;
    bool clean_exit = false;
    bool killed_intentionally = false;
    bool shutdown_requested = false;
    bool fast_shutdown_started = false;
  };

  void SimulateProcessDied(const ProcessDiedParams& params) {
    auto* rph = new RenderProcessHostImpl(
        browser_context(),
        static_cast<StoragePartitionImpl*>(
            browser_context()->GetDefaultStoragePartition()),
        /*flags=*/0, /*is_spare_renderer=*/false,
        /*is_for_outermost_main_frame=*/false);
    rph->shutdown_requested_ = params.shutdown_requested;
    rph->fast_shutdown_started_ = params.fast_shutdown_started;
    ChildProcessTerminationInfo info;
    info.binding_state = params.binding_state;
    info.clean_exit = params.clean_exit;
    info.was_killed_intentionally_by_browser = params.killed_intentionally;
    rph->ProcessDied(info);
    rph->Cleanup();
  }
#endif

  MockRenderProcessHostFactory rph_factory_;
};

using SpareProcessMaybeTakeAction =
    RenderProcessHostImpl::SpareProcessMaybeTakeAction;
void ExpectSpareProcessMaybeTakeActionBucket(
    const base::HistogramTester& histograms,
    SpareProcessMaybeTakeAction expected_action) {
  EXPECT_THAT(
      histograms.GetAllSamples(
          "BrowserRenderProcessHost.SpareProcessMaybeTakeAction"),
      testing::ElementsAre(base::Bucket(static_cast<int>(expected_action), 1)));
}

using SpareProcessRefusedByEmbedderReason =
    content::ContentBrowserClient::SpareProcessRefusedByEmbedderReason;
void ExpectSpareProcessRefusedByEmbedderReason(
    const base::HistogramTester& histograms,
    SpareProcessRefusedByEmbedderReason reason) {
  EXPECT_THAT(
      histograms.GetAllSamples(
          "BrowserRenderProcessHost.SpareProcessRefusedByEmbedderReason"),
      testing::ElementsAre(base::Bucket(static_cast<int>(reason), 1)));
}

TEST_F(SpareRenderProcessHostUnitTest, TestRendererTaken) {
  auto& spare_manager = SpareRenderProcessHostManagerImpl::Get();
  spare_manager.WarmupSpare(browser_context());
  ASSERT_EQ(1U, rph_factory_.GetProcesses()->size());
  ASSERT_EQ(1U, spare_manager.GetSpares().size());
  RenderProcessHost* spare_rph = spare_manager.GetSpares()[0];
  EXPECT_EQ(spare_rph, rph_factory_.GetProcesses()->at(0).get());

  const GURL kUrl1("http://foo.com");
  base::HistogramTester histograms;
  SetContents(CreateTestWebContents());
  NavigateAndCommit(kUrl1);
  EXPECT_EQ(spare_rph, main_test_rfh()->GetProcess());
  ExpectSpareProcessMaybeTakeActionBucket(
      histograms, SpareProcessMaybeTakeAction::kSpareTaken);

  if (RenderProcessHostImpl::IsSpareProcessKeptAtAllTimes()) {
    ASSERT_EQ(1U, spare_manager.GetSpares().size());
    EXPECT_NE(spare_rph, spare_manager.GetSpares()[0]);
    EXPECT_EQ(2U, rph_factory_.GetProcesses()->size());
  } else {
    EXPECT_EQ(0U, spare_manager.GetSpares().size());
    EXPECT_EQ(1U, rph_factory_.GetProcesses()->size());
  }
}

TEST_F(SpareRenderProcessHostUnitTest, TestRendererNotTaken) {
  auto& spare_manager = SpareRenderProcessHostManagerImpl::Get();
  std::unique_ptr<BrowserContext> alternate_context(new TestBrowserContext());
  spare_manager.WarmupSpare(alternate_context.get());
  ASSERT_EQ(1U, rph_factory_.GetProcesses()->size());
  ASSERT_EQ(1U, spare_manager.GetSpares().size());
  RenderProcessHost* old_spare = spare_manager.GetSpares()[0];
  EXPECT_EQ(alternate_context.get(), old_spare->GetBrowserContext());
  EXPECT_EQ(old_spare, rph_factory_.GetProcesses()->at(0).get());
  // Remember the ID of the spare, so as to not compare a pointer of a deleted
  // RenderProcessHost at the end of the test.
  ChildProcessId old_spare_id = old_spare->GetID();

  const GURL kUrl1("http://foo.com");
  base::HistogramTester histograms;
  SetContents(CreateTestWebContents());
  NavigateAndCommit(kUrl1);
  EXPECT_NE(old_spare_id, main_test_rfh()->GetProcess()->GetID());
  ExpectSpareProcessMaybeTakeActionBucket(
      histograms, SpareProcessMaybeTakeAction::kMismatchedBrowserContext);

  // Pumping the message loop here accounts for the delay between calling
  // RPH::Cleanup on the spare and the time when the posted delete actually
  // happens.  Without pumping, the spare would still be present in
  // rph_factory_.GetProcesses().
  base::RunLoop().RunUntilIdle();
  PruneDeadRenderProcessHosts();

  if (RenderProcessHostImpl::IsSpareProcessKeptAtAllTimes()) {
    EXPECT_EQ(2U, rph_factory_.GetProcesses()->size());
    ASSERT_EQ(1U, spare_manager.GetSpares().size());
    RenderProcessHost* new_spare = spare_manager.GetSpares()[0];
    ASSERT_NE(old_spare_id, new_spare->GetID());
    EXPECT_EQ(GetBrowserContext(), new_spare->GetBrowserContext());
  } else {
    EXPECT_EQ(1U, rph_factory_.GetProcesses()->size());
    EXPECT_EQ(0U, spare_manager.GetSpares().size());
  }
}

// A mock ContentBrowserClient that returns the
// SpareProcessRefusedByEmbedderReason as set by the user.
class SpareProcessRejectBrowserClient : public ContentBrowserClient {
 public:
  SpareProcessRejectBrowserClient() = default;

  SpareProcessRejectBrowserClient(const SpareProcessRejectBrowserClient&) =
      delete;
  SpareProcessRejectBrowserClient& operator=(
      const SpareProcessRejectBrowserClient&) = delete;

  void SetSpareProcessRefuseReason(SpareProcessRefusedByEmbedderReason reason) {
    refuse_reason_ = reason;
  }

  bool ShouldUseSpareRenderProcessHost(
      BrowserContext* browser_context,
      const GURL& site_url,
      std::optional<SpareProcessRefusedByEmbedderReason>& refused_reason)
      override {
    refused_reason = refuse_reason_;
    return false;
  }

 private:
  SpareProcessRefusedByEmbedderReason refuse_reason_ =
      SpareProcessRefusedByEmbedderReason::DefaultDisabled;
};

TEST_F(SpareRenderProcessHostUnitTest,
       TestSpareProcessRefusedByEmbedderReason) {
  auto& spare_manager = SpareRenderProcessHostManagerImpl::Get();
  spare_manager.WarmupSpare(browser_context());
  ASSERT_EQ(1U, rph_factory_.GetProcesses()->size());
  ASSERT_EQ(1U, spare_manager.GetSpares().size());
  RenderProcessHost* spare_rph = spare_manager.GetSpares()[0];
  EXPECT_EQ(spare_rph, rph_factory_.GetProcesses()->at(0).get());
  std::vector<SpareProcessRefusedByEmbedderReason> test_reasons = {
      SpareProcessRefusedByEmbedderReason::DefaultDisabled,
      SpareProcessRefusedByEmbedderReason::NoProfile,
      SpareProcessRefusedByEmbedderReason::TopFrameChromeWebUI,
      SpareProcessRefusedByEmbedderReason::InstantRendererForNewTabPage,
      SpareProcessRefusedByEmbedderReason::ExtensionProcess,
      SpareProcessRefusedByEmbedderReason::JitDisabled,
  };
  SpareProcessRejectBrowserClient test_client;
  ContentBrowserClient* regular_client =
      SetBrowserClientForTesting(&test_client);

  for (auto reason : test_reasons) {
    base::HistogramTester histograms;
    test_client.SetSpareProcessRefuseReason(reason);
    SiteInstanceImpl::Create(GetBrowserContext())
        ->GetOrCreateProcessForTesting();
    ExpectSpareProcessRefusedByEmbedderReason(histograms, reason);
    PruneDeadRenderProcessHosts();
    spare_manager.WarmupSpare(browser_context());
  }
  SetBrowserClientForTesting(regular_client);
}

TEST_F(SpareRenderProcessHostUnitTest, SpareMissing) {
  auto& spare_manager = SpareRenderProcessHostManagerImpl::Get();
  spare_manager.CleanupSparesForTesting();
  ASSERT_EQ(0U, rph_factory_.GetProcesses()->size());
  ASSERT_EQ(0U, spare_manager.GetSpares().size());

  const GURL kUrl1("http://foo.com");
  base::HistogramTester histograms;
  SetContents(CreateTestWebContents());
  NavigateAndCommit(kUrl1);
  EXPECT_TRUE(main_test_rfh()->GetProcess());
  ExpectSpareProcessMaybeTakeActionBucket(
      histograms, SpareProcessMaybeTakeAction::kNoSparePresent);

  if (RenderProcessHostImpl::IsSpareProcessKeptAtAllTimes()) {
    EXPECT_EQ(2U, rph_factory_.GetProcesses()->size());
    EXPECT_EQ(1U, spare_manager.GetSpares().size());
  } else {
    EXPECT_EQ(1U, rph_factory_.GetProcesses()->size());
    EXPECT_EQ(0U, spare_manager.GetSpares().size());
  }
}

TEST_F(SpareRenderProcessHostUnitTest,
       SpareShouldNotLaunchInParallelWithOtherProcess) {
  auto& spare_manager = SpareRenderProcessHostManagerImpl::Get();
  std::unique_ptr<BrowserContext> alternate_context(new TestBrowserContext());
  spare_manager.WarmupSpare(alternate_context.get());
  ASSERT_EQ(1U, rph_factory_.GetProcesses()->size());
  ASSERT_EQ(1U, spare_manager.GetSpares().size());
  RenderProcessHost* old_spare = spare_manager.GetSpares()[0];
  EXPECT_EQ(alternate_context.get(), old_spare->GetBrowserContext());
  EXPECT_EQ(old_spare, rph_factory_.GetProcesses()->at(0).get());

  // When we try to get a process for foo.com, we won't be able to use the spare
  // (because it is associated with the alternate, mismatched BrowserContext)
  // and therefore we will have to spawn a new process.  This test verifies that
  // we don't at the same time try to warm-up a new spare (leading to
  // unnecessary resource contention when 2 processes try to launch at the same
  // time).
  scoped_refptr<SiteInstanceImpl> site_instance =
      SiteInstanceImpl::CreateForTesting(browser_context(),
                                         GURL("http://foo.com"));
  RenderProcessHost* site_instance_process =
      site_instance->GetOrCreateProcessForTesting();

  // The SiteInstance shouldn't get the old spare, because of BrowserContext
  // mismatch.  The SiteInstance will get a new process instead.
  EXPECT_NE(old_spare, site_instance_process);
  EXPECT_FALSE(site_instance_process->IsReady());

  // There should be no new spare at this point to avoid launching 2 processes
  // at the same time.  Note that the spare might still be created later during
  // a navigation (e.g. after cross-site redirects or when committing).
  if (!spare_manager.GetSpares().empty()) {
    EXPECT_EQ(old_spare, spare_manager.GetSpares()[0]);
  }
}

// This unit test looks at the simplified equivalent of what
// CtrlClickShouldEndUpInSameProcessTest.BlankTarget test would have
// encountered.  The test verifies that the spare RPH is not launched if 1) we
// need to create another renderer process anyway (e.g. because the spare is
// missing when MaybeTakeSpareRenderProcessHost is called) and 2) creating the
// other renderer process will put as at the process limit.  Launching the spare
// in this scenario would put us over the process limit and is therefore
// undesirable.
TEST_F(SpareRenderProcessHostUnitTest, JustBelowProcessLimit) {
  auto& spare_manager = SpareRenderProcessHostManagerImpl::Get();
  // Override a global. TearDown() will call SetMaxRendererProcessCount() again
  // to clean up.
  RenderProcessHost::SetMaxRendererProcessCount(1);

  // No spare or any other renderer process at the start of the test.
  EXPECT_EQ(0U, rph_factory_.GetProcesses()->size());
  EXPECT_TRUE(spare_manager.GetSpares().empty());

  // Navigation can't take a spare (none present) and needs to launch a new
  // renderer process.
  const GURL kUrl1("http://foo.com");
  SetContents(CreateTestWebContents());
  NavigateAndCommit(kUrl1);

  // We should still be below the process limit.
  EXPECT_EQ(1U, rph_factory_.GetProcesses()->size());

  // There should be no spare - having one would put us over the process limit.
  EXPECT_TRUE(spare_manager.GetSpares().empty());
}

// This unit test verifies that a mismatched spare RenderProcessHost is dropped
// before considering process reuse due to the process limit.
TEST_F(SpareRenderProcessHostUnitTest, AtProcessLimit) {
  auto& spare_manager = SpareRenderProcessHostManagerImpl::Get();
  // Override a global. TearDown() will call SetMaxRendererProcessCount() again
  // to clean up.
  RenderProcessHost::SetMaxRendererProcessCount(2);

  // Create and navigate the 1st WebContents.
  const GURL kUrl1("http://foo.com");
  std::unique_ptr<WebContents> contents1(CreateTestWebContents());
  static_cast<TestWebContents*>(contents1.get())->NavigateAndCommit(kUrl1);
  if (!spare_manager.GetSpares().empty()) {
    EXPECT_NE(spare_manager.GetSpares()[0],
              contents1->GetPrimaryMainFrame()->GetProcess());
  }

  // Warm up a mismatched spare.
  std::unique_ptr<BrowserContext> alternate_context(new TestBrowserContext());
  spare_manager.WarmupSpare(alternate_context.get());
  base::RunLoop().RunUntilIdle();
  PruneDeadRenderProcessHosts();
  EXPECT_EQ(2U, rph_factory_.GetProcesses()->size());

  // Create and navigate the 2nd WebContents.
  const GURL kUrl2("http://bar.com");
  std::unique_ptr<WebContents> contents2(CreateTestWebContents());
  static_cast<TestWebContents*>(contents2.get())->NavigateAndCommit(kUrl2);
  base::RunLoop().RunUntilIdle();

  PruneDeadRenderProcessHosts();
  // Creating a 2nd WebContents shouldn't share a renderer process with the 1st
  // one - instead the spare should be dropped to stay under the process limit.
  EXPECT_EQ(2U, rph_factory_.GetProcesses()->size());
  EXPECT_TRUE(spare_manager.GetSpares().empty());
  EXPECT_NE(contents1->GetPrimaryMainFrame()->GetProcess(),
            contents2->GetPrimaryMainFrame()->GetProcess());
}

class PerShardLimitBrowserClient : public ContentBrowserClient {
 public:
  size_t GetMaxRendererProcessCountPerShardOverride(
      BrowserContext* browser_context) override {
    return limit_;
  }

  void set_limit(size_t limit) { limit_ = limit; }

 private:
  size_t limit_ = 1;
};

// Tests for a per-shard renderer process limit. These tests put the
// isolated.com and isolated2.com sites in the embedder shard. All other sites
// are in the default shard.
class SpareRenderProcessHostShardUnitTest
    : public SpareRenderProcessHostUnitTest {
 public:
  SpareRenderProcessHostShardUnitTest() {
    feature_list_.InitAndDisableFeature(features::kDefaultSiteInstanceGroups);
    // Make sure that the switches below take effect even if an earlier test in
    // this process has already read them.
    SiteIsolationPolicy::DisableFlagCachingForTesting();
    scoped_command_line_.GetProcessCommandLine()->AppendSwitch(
        switches::kDisableSiteIsolation);
    scoped_command_line_.GetProcessCommandLine()->RemoveSwitch(
        switches::kSitePerProcess);
  }

  void SetUp() override {
    SpareRenderProcessHostUnitTest::SetUp();
    browser_context()->SetSitesForEmbedderShard({
        net::SchemefulSite(GURL("http://isolated.com")),
        net::SchemefulSite(GURL("http://isolated2.com")),
    });
    ASSERT_FALSE(ShouldUseDefaultSiteInstanceGroup());
    ASSERT_FALSE(SiteIsolationPolicy::UseDedicatedProcessesForAllSites());
    browser_client_setting_.emplace(&browser_client_);
  }

  void TearDown() override {
    browser_client_setting_.reset();
    SpareRenderProcessHostUnitTest::TearDown();
  }

  scoped_refptr<SiteInstanceImpl> CreateForUrl(BrowserContext* context,
                                               const GURL& url) {
    return SiteInstanceImpl::CreateForTesting(context, url);
  }

 protected:
  PerShardLimitBrowserClient browser_client_;

 private:
  std::optional<ScopedContentBrowserClientSetting> browser_client_setting_;
  base::test::ScopedFeatureList feature_list_;
  base::test::ScopedCommandLine scoped_command_line_;
};

// Tests that a spare can be created while a shard is below the limit, and that
// a shard at the limit reuses its process instead of taking that spare.
TEST_F(SpareRenderProcessHostShardUnitTest, WarmupSpareForShardBelowLimit) {
  auto& spare_manager = SpareRenderProcessHostManagerImpl::Get();

  scoped_refptr<SiteInstanceImpl> isolated_si =
      CreateForUrl(browser_context(), GURL("http://isolated.com"));
  RenderProcessHost* isolated_host =
      isolated_si->GetOrCreateProcessForTesting();
  RenderProcessHost* spare = spare_manager.WarmupSpare(browser_context());
  ASSERT_TRUE(spare);

  scoped_refptr<SiteInstanceImpl> isolated_si2 =
      CreateForUrl(browser_context(), GURL("http://isolated2.com"));
  EXPECT_EQ(isolated_host, isolated_si2->GetOrCreateProcessForTesting());
  EXPECT_THAT(spare_manager.GetSpares(), testing::ElementsAre(spare));

  scoped_refptr<SiteInstanceImpl> default_si =
      CreateForUrl(browser_context(), GURL("http://unisolated.com"));
  EXPECT_EQ(spare, default_si->GetOrCreateProcessForTesting());

  // Both shards are at the limit now.
  EXPECT_FALSE(spare_manager.WarmupSpare(browser_context()));
}

// Tests that a BrowserContext without shards is limited as a single shard, and
// that the limit applies to each BrowserContext separately.
TEST_F(SpareRenderProcessHostShardUnitTest, LimitWithoutShards) {
  auto& spare_manager = SpareRenderProcessHostManagerImpl::Get();
  TestBrowserContext unsharded_context;

  scoped_refptr<SiteInstanceImpl> si1 =
      CreateForUrl(&unsharded_context, GURL("http://a.com"));
  RenderProcessHost* host = si1->GetOrCreateProcessForTesting();
  EXPECT_FALSE(spare_manager.WarmupSpare(&unsharded_context));
  scoped_refptr<SiteInstanceImpl> si2 =
      CreateForUrl(&unsharded_context, GURL("http://b.com"));
  EXPECT_EQ(host, si2->GetOrCreateProcessForTesting());

  EXPECT_TRUE(spare_manager.WarmupSpare(browser_context()));

  // Release the process of `unsharded_context` before the context is destroyed.
  si2.reset();
  si1.reset();
  host->Cleanup();
  PruneDeadRenderProcessHosts();
}

// Tests that no spare is created while an unused process exists.
TEST_F(SpareRenderProcessHostShardUnitTest, WarmupSpareWithUnusedProcess) {
  auto& spare_manager = SpareRenderProcessHostManagerImpl::Get();

  std::unique_ptr<WebContents> contents = CreateTestWebContents();
  ASSERT_TRUE(contents->GetPrimaryMainFrame()->GetProcess()->IsUnused());
  EXPECT_FALSE(spare_manager.WarmupSpare(browser_context()));

  static_cast<TestWebContents*>(contents.get())
      ->NavigateAndCommit(GURL("http://isolated.com"));
  EXPECT_TRUE(spare_manager.WarmupSpare(browser_context()));
}

// Tests that a new WebContents, which gets an unused process before it
// navigates, moves to the process of a shard at its limit when it navigates to
// that shard, and keeps its own process otherwise.
TEST_F(SpareRenderProcessHostShardUnitTest, NavigationFromUnusedProcess) {
  std::unique_ptr<WebContents> contents1 = CreateTestWebContents();
  static_cast<TestWebContents*>(contents1.get())
      ->NavigateAndCommit(GURL("http://isolated.com"));
  RenderProcessHost* isolated_host =
      contents1->GetPrimaryMainFrame()->GetProcess();

  std::unique_ptr<WebContents> contents2 = CreateTestWebContents();
  ASSERT_NE(isolated_host, contents2->GetPrimaryMainFrame()->GetProcess());
  ASSERT_TRUE(contents2->GetPrimaryMainFrame()->GetProcess()->IsUnused());
  static_cast<TestWebContents*>(contents2.get())
      ->NavigateAndCommit(GURL("http://isolated2.com"));
  EXPECT_EQ(isolated_host, contents2->GetPrimaryMainFrame()->GetProcess());

  std::unique_ptr<WebContents> contents3 = CreateTestWebContents();
  RenderProcessHost* unused_host =
      contents3->GetPrimaryMainFrame()->GetProcess();
  ASSERT_NE(isolated_host, unused_host);
  ASSERT_TRUE(unused_host->IsUnused());
  static_cast<TestWebContents*>(contents3.get())
      ->NavigateAndCommit(GURL("http://unisolated.com"));
  EXPECT_EQ(unused_host, contents3->GetPrimaryMainFrame()->GetProcess());

  // The default shard is at its limit now, so a new WebContents reuses its
  // process rather than starting an unused one.
  std::unique_ptr<WebContents> contents4 = CreateTestWebContents();
  EXPECT_EQ(unused_host, contents4->GetPrimaryMainFrame()->GetProcess());
  static_cast<TestWebContents*>(contents4.get())
      ->NavigateAndCommit(GURL("http://unisolated2.com"));
  EXPECT_EQ(unused_host, contents4->GetPrimaryMainFrame()->GetProcess());
}

// Tests that a subframe on a page without a site moves to the existing process
// of a shard at its limit instead of marking its parent's unused process as
// used for that shard.
TEST_F(SpareRenderProcessHostShardUnitTest,
       SubframeNavigationFromUnusedProcess) {
  std::unique_ptr<WebContents> contents1 = CreateTestWebContents();
  static_cast<TestWebContents*>(contents1.get())
      ->NavigateAndCommit(GURL("http://isolated.com"));
  RenderProcessHost* isolated_host =
      contents1->GetPrimaryMainFrame()->GetProcess();

  std::unique_ptr<WebContents> contents2 = CreateTestWebContents();
  RenderProcessHost* unused_host =
      contents2->GetPrimaryMainFrame()->GetProcess();
  ASSERT_NE(isolated_host, unused_host);
  ASSERT_TRUE(unused_host->IsUnused());

  RenderFrameHost* main_rfh = contents2->GetPrimaryMainFrame();
  RenderFrameHostTester::For(main_rfh)->InitializeRenderFrameIfNeeded();
  RenderFrameHost* subframe =
      RenderFrameHostTester::For(main_rfh)->AppendChild("subframe");
  subframe = NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("http://isolated2.com"), subframe);
  EXPECT_EQ(isolated_host, subframe->GetProcess());
  EXPECT_EQ(unused_host, contents2->GetPrimaryMainFrame()->GetProcess());
  EXPECT_TRUE(unused_host->IsUnused());
}

// Tests that a cross-shard subframe prefers a process already used for its
// shard over an unused process of another WebContents.
TEST_F(SpareRenderProcessHostShardUnitTest,
       CrossShardSubframePrefersUsedShardProcess) {
  browser_client_.set_limit(2);

  std::unique_ptr<WebContents> contents1 = CreateTestWebContents();
  static_cast<TestWebContents*>(contents1.get())
      ->NavigateAndCommit(GURL("http://isolated.com"));
  RenderProcessHost* isolated_host1 =
      contents1->GetPrimaryMainFrame()->GetProcess();

  std::unique_ptr<WebContents> contents2 = CreateTestWebContents();
  static_cast<TestWebContents*>(contents2.get())
      ->NavigateAndCommit(GURL("http://isolated.com"));
  RenderProcessHost* isolated_host2 =
      contents2->GetPrimaryMainFrame()->GetProcess();
  ASSERT_NE(isolated_host1, isolated_host2);

  std::unique_ptr<WebContents> contents3 = CreateTestWebContents();
  static_cast<TestWebContents*>(contents3.get())
      ->NavigateAndCommit(GURL("http://unisolated.com"));

  // The default shard is still below the limit, so another WebContents gets an
  // unused process.
  std::unique_ptr<WebContents> contents4 = CreateTestWebContents();
  RenderProcessHost* unused_host =
      contents4->GetPrimaryMainFrame()->GetProcess();
  ASSERT_TRUE(unused_host->IsUnused());

  RenderFrameHost* subframe =
      RenderFrameHostTester::For(contents3->GetPrimaryMainFrame())
          ->AppendChild("subframe");
  subframe = NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("http://isolated2.com"), subframe);
  EXPECT_THAT(subframe->GetProcess(),
              testing::AnyOf(isolated_host1, isolated_host2));
  EXPECT_TRUE(unused_host->IsUnused());
}

TEST_F(SpareRenderProcessHostShardUnitTest, LimitGreaterThanOne) {
  auto& spare_manager = SpareRenderProcessHostManagerImpl::Get();
  browser_client_.set_limit(2);

  scoped_refptr<SiteInstanceImpl> si1 =
      CreateForUrl(browser_context(), GURL("http://isolated.com"));
  RenderProcessHost* host1 = si1->GetOrCreateProcessForTesting();

  // The embedder shard is below the limit, so it takes the spare.
  RenderProcessHost* spare = spare_manager.WarmupSpare(browser_context());
  ASSERT_TRUE(spare);
  scoped_refptr<SiteInstanceImpl> si2 =
      CreateForUrl(browser_context(), GURL("http://isolated2.com"));
  EXPECT_EQ(spare, si2->GetOrCreateProcessForTesting());

  // The embedder shard is at the limit now, so it reuses one of its processes.
  scoped_refptr<SiteInstanceImpl> si3 =
      CreateForUrl(browser_context(), GURL("http://isolated.com"));
  EXPECT_THAT(si3->GetOrCreateProcessForTesting(),
              testing::AnyOf(host1, spare));
}

// Tests that an explicit global limit takes precedence over the per-shard
// limit.
TEST_F(SpareRenderProcessHostShardUnitTest, GlobalLimitOverride) {
  RenderProcessHost::SetMaxRendererProcessCount(2);

  scoped_refptr<SiteInstanceImpl> si1 =
      CreateForUrl(browser_context(), GURL("http://a.com"));
  scoped_refptr<SiteInstanceImpl> si2 =
      CreateForUrl(browser_context(), GURL("http://b.com"));
  EXPECT_NE(si1->GetOrCreateProcessForTesting(),
            si2->GetOrCreateProcessForTesting());
}

TEST_F(RenderProcessHostUnitTest, CreateBlockedHandleOverlapping) {
  std::vector<bool> notifications;
  MockRenderProcessHost rph(browser_context());
  base::CallbackListSubscription subscription =
      rph.RegisterBlockStateChangedCallback(base::BindRepeating(
          [](std::vector<bool>* out, bool blocked) { out->push_back(blocked); },
          &notifications));

  EXPECT_FALSE(rph.IsBlocked());

  {
    base::ScopedClosureRunner handle1 = rph.CreateBlockedHandle();
    EXPECT_TRUE(rph.IsBlocked());
    EXPECT_THAT(notifications, testing::ElementsAre(true));

    {
      base::ScopedClosureRunner handle2 = rph.CreateBlockedHandle();
      EXPECT_TRUE(rph.IsBlocked());
      EXPECT_THAT(notifications, testing::ElementsAre(true));

      handle1.RunAndReset();
      EXPECT_TRUE(rph.IsBlocked());
      EXPECT_THAT(notifications, testing::ElementsAre(true));
    }

    EXPECT_FALSE(rph.IsBlocked());
    EXPECT_THAT(notifications, testing::ElementsAre(true, false));
  }
}

TEST_F(RenderProcessHostUnitTest, CreateBlockedHandleOutlivesHost) {
  base::ScopedClosureRunner dangling_handle;
  {
    MockRenderProcessHost rph(browser_context());
    dangling_handle = rph.CreateBlockedHandle();
    EXPECT_TRUE(rph.IsBlocked());
  }
  dangling_handle.RunAndReset();
}

TEST_F(RenderProcessHostUnitTest, CreateBlockedHandleResetOnSimulatedExit) {
  std::vector<bool> notifications;
  MockRenderProcessHost rph(browser_context());
  base::CallbackListSubscription subscription =
      rph.RegisterBlockStateChangedCallback(base::BindRepeating(
          [](std::vector<bool>* out, bool blocked) { out->push_back(blocked); },
          &notifications));

  base::ScopedClosureRunner stale_handle = rph.CreateBlockedHandle();
  EXPECT_TRUE(rph.IsBlocked());
  EXPECT_THAT(notifications, testing::ElementsAre(true));

  rph.SimulateRenderProcessExit(base::TERMINATION_STATUS_PROCESS_CRASHED, 0);
  EXPECT_FALSE(rph.IsBlocked());
  EXPECT_THAT(notifications, testing::ElementsAre(true, false));

  stale_handle.RunAndReset();
  EXPECT_FALSE(rph.IsBlocked());
  EXPECT_THAT(notifications, testing::ElementsAre(true, false));

  base::ScopedClosureRunner fresh_handle = rph.CreateBlockedHandle();
  EXPECT_TRUE(rph.IsBlocked());
  EXPECT_THAT(notifications, testing::ElementsAre(true, false, true));
  fresh_handle.RunAndReset();
  EXPECT_FALSE(rph.IsBlocked());
  EXPECT_THAT(notifications, testing::ElementsAre(true, false, true, false));
}

TEST_F(RenderProcessHostUnitTest,
       CreateBlockedHandleReentrantExitDuringNotify) {
  std::vector<bool> notifications;
  MockRenderProcessHost rph(browser_context());
  base::CallbackListSubscription subscription =
      rph.RegisterBlockStateChangedCallback(
          base::BindLambdaForTesting([&](bool blocked) {
            notifications.push_back(blocked);
            if (blocked) {
              rph.SimulateRenderProcessExit(
                  base::TERMINATION_STATUS_PROCESS_CRASHED, 0);
            }
          }));

  base::ScopedClosureRunner handle = rph.CreateBlockedHandle();
  EXPECT_FALSE(rph.IsBlocked());
  EXPECT_THAT(notifications, testing::ElementsAre(true, false));

  handle.RunAndReset();
  EXPECT_FALSE(rph.IsBlocked());
  EXPECT_THAT(notifications, testing::ElementsAre(true, false));
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(SpareRenderProcessHostUnitTest, WaivedKillBurstProcessDiedFilter) {
  base::test::ScopedFeatureList enabled(
      kSuppressSpareRendererOnWaivedKillBurst);

  auto& spare_manager = SpareRenderProcessHostManagerImpl::Get();
  spare_manager.ResetWaivedKillBurstStateForTesting();

  SimulateProcessDied({.clean_exit = true});
  SimulateProcessDied({.killed_intentionally = true});
  SimulateProcessDied({.shutdown_requested = true});
  SimulateProcessDied({.fast_shutdown_started = true});
  SimulateProcessDied(
      {.binding_state = base::android::ChildBindingState::VISIBLE});
  EXPECT_EQ(0u, spare_manager.recent_waived_kills_count_for_testing());

  SimulateProcessDied({});
  EXPECT_EQ(1u, spare_manager.recent_waived_kills_count_for_testing());

  spare_manager.ResetWaivedKillBurstStateForTesting();
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace content
