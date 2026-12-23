// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/render_frame_host_impl.h"

#include <memory>
#include <tuple>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/buildflag.h"
#include "components/input/timeout_monitor.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/browser/bad_message.h"
#include "content/browser/loader/keep_alive_url_loader_service.h"
#include "content/browser/renderer_host/ipc_utils.h"
#include "content/browser/renderer_host/navigation_controller_impl.h"
#include "content/browser/renderer_host/navigation_request.h"
#include "content/browser/renderer_host/render_frame_host_manager.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"
#include "content/browser/site_instance_impl.h"
#include "content/common/content_navigation_policy.h"
#include "content/common/features.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/cors_origin_pattern_setter.h"
#include "content/public/browser/shared_cors_origin_access_list.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/webui_config.h"
#include "content/public/browser/webui_config_map.h"
#include "content/public/common/content_features.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/fake_local_frame.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_navigation_throttle.h"
#include "content/public/test/test_utils.h"
#include "content/test/navigation_simulator_impl.h"
#include "content/test/storage_partition_test_helpers.h"
#include "content/test/test_render_frame_host.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_web_contents.h"
#include "media/mojo/mojom/media_metrics_provider.mojom.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/fake_message_dispatch_context.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/base/features.h"
#include "net/base/isolation_info.h"
#include "net/base/network_isolation_partition.h"
#include "net/cookies/canonical_cookie.h"
#include "net/cookies/cookie_access_result.h"
#include "net/cookies/cookie_change_dispatcher.h"
#include "net/cookies/cookie_constants.h"
#include "net/cookies/cookie_setting_override.h"
#include "net/cookies/site_for_cookies.h"
#include "net/storage_access_api/status.h"
#include "services/network/public/cpp/connection_allowlist.h"
#include "services/network/public/cpp/cors/origin_access_list.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/mojom/client_security_state.mojom.h"
#include "services/network/public/mojom/cors.mojom.h"
#include "services/network/public/mojom/cors_origin_pattern.mojom.h"
#include "services/network/public/mojom/source_location.mojom.h"
#include "services/network/public/mojom/trust_tokens.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/loader/url_loader_factory_bundle.h"
#include "third_party/blink/public/common/runtime_feature_state/runtime_feature_state_context.h"
#include "third_party/blink/public/common/runtime_feature_state/runtime_feature_state_read_context.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/commit_result/commit_result.mojom-shared.h"
#include "third_party/blink/public/mojom/favicon/favicon_url.mojom.h"
#include "third_party/blink/public/mojom/frame/frame.mojom.h"
#include "third_party/blink/public/mojom/frame/remote_frame.mojom.h"
#include "third_party/blink/public/mojom/frame/triggering_event_info.mojom-shared.h"
#include "third_party/blink/public/mojom/loader/referrer.mojom.h"
#include "third_party/blink/public/mojom/navigation/initiator_navigation_state.mojom.h"
#include "third_party/blink/public/mojom/notifications/notification_service.mojom.h"
#include "third_party/blink/public/mojom/webauthn/authenticator.mojom.h"
#include "third_party/blink/public/mojom/webid/digital_identity_request.mojom.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "third_party/blink/public/mojom/worker/dedicated_worker_host_factory.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/scoped_time.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/vector2d.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"
#include "url/url_util.h"

namespace content {

namespace {

void AddHostPermissions(const std::string& host, RenderFrameHost* rfh) {
  std::vector<network::mojom::CorsOriginPatternPtr> patterns;
  base::RunLoop run_loop;
  patterns.push_back(network::mojom::CorsOriginPattern::New(
      "https", host, 0, network::mojom::CorsDomainMatchMode::kAllowSubdomains,
      network::mojom::CorsPortMatchMode::kAllowAnyPort,
      network::mojom::CorsOriginAccessMatchPriority::kDefaultPriority));
  CorsOriginPatternSetter::Set(rfh->GetBrowserContext(),
                               rfh->GetLastCommittedOrigin(),
                               std::move(patterns), {}, run_loop.QuitClosure());
  run_loop.Run();
}
}  // namespace

class RenderFrameHostImplTest : public RenderViewHostImplTestHarness {
 public:
  void SetUp() override {
    RenderViewHostImplTestHarness::SetUp();
    contents()->GetPrimaryMainFrame()->InitializeRenderFrameIfNeeded();
  }
};

// TODO(crbug.com/40260854): This set-up is temporary. Eventually, all
// tests that reference extensions will be moved to chrome/browser/ and this
// class can be deleted.
class FirstPartyOverrideContentBrowserClient : public ContentBrowserClient {
 public:
  FirstPartyOverrideContentBrowserClient() = default;
  ~FirstPartyOverrideContentBrowserClient() override = default;

 private:
  bool ShouldUseFirstPartyStorageKey(const url::Origin& origin) override {
    return origin.scheme() == "chrome-extension";
  }
};

// Extends `FirstPartyOverrideContentBrowserClient` with a configurable
// MIME handler effective top frame for StorageKey truncation tests.
class MimeHandlerOverrideContentBrowserClient
    : public FirstPartyOverrideContentBrowserClient {
 public:
  void SetEffectiveTopFrame(RenderFrameHost* rfh) { effective_top_ = rfh; }
  void SetSecureContextRootUrl(std::optional<GURL> url) {
    secure_context_root_url_ = std::move(url);
  }

  RenderFrameHost* GetEffectiveTopFrameForPartitioning(
      RenderFrameHost* render_frame_host) override {
    return effective_top_;
  }

  // Mirrors the production scheme guard so the override fires only for the
  // chrome-extension frame's own commit, not the embedder or descendants.
  bool IsSecureContextRoot(RenderFrameHost* parent_frame,
                           FrameTreeNodeId frame_tree_node_id,
                           const GURL& url) override {
    if (secure_context_root_url_) {
      return url == *secure_context_root_url_;
    }
    return url.SchemeIs("chrome-extension");
  }

 private:
  raw_ptr<RenderFrameHost> effective_top_ = nullptr;
  std::optional<GURL> secure_context_root_url_;
};

// A test class that forces kOriginKeyedProcessesByDefault off for tests that
// require that same-site cross-origin navigations don't trigger a RFH swap.
class RenderFrameHostImplTest_NoOriginKeyedProcessesByDefault
    : public RenderFrameHostImplTest {
 public:
  RenderFrameHostImplTest_NoOriginKeyedProcessesByDefault() {
    feature_list_.InitAndDisableFeature(
        features::kOriginKeyedProcessesByDefault);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Note: Since this test is predicate on not having a RFH swap for a
// cross-origin, same-site navigation, it only makes sense to run it with
// kOriginKeyedProcessesByDefault disabled.
TEST_F(RenderFrameHostImplTest_NoOriginKeyedProcessesByDefault,
       ExpectedMainWorldOrigin) {
  GURL initial_url = GURL("https://initial.example.test/");
  GURL final_url = GURL("https://final.example.test/");

  auto get_expected_main_world_origin = [](RenderFrameHost* rfh) {
    NavigationRequest* in_flight_request =
        static_cast<RenderFrameHostImpl*>(rfh)
            ->FindLatestNavigationRequestThatIsStillCommitting();

    return in_flight_request ? in_flight_request->GetOriginToCommit()
                             : rfh->GetLastCommittedOrigin();
  };

  // Start the test with a simple navigation.
  {
    std::unique_ptr<NavigationSimulator> simulator =
        NavigationSimulator::CreateRendererInitiated(initial_url, main_rfh());
    simulator->Start();
    simulator->Commit();
  }
  RenderFrameHostImpl* initial_rfh = main_test_rfh();
  // This test is for a bug that only happens when there is no RFH swap on
  // same-site navigations, so we should disable same-site proactive
  // BrowsingInstance for |initial_rfh| before continuing.
  DisableProactiveBrowsingInstanceSwapFor(initial_rfh);
  if (ShouldCreateNewHostForAllFrames()) {
    GTEST_SKIP();
  }
  // Verify expected main world origin in a steady state - after a commit it
  // should be the same as the last committed origin.
  EXPECT_EQ(url::Origin::Create(initial_url),
            get_expected_main_world_origin(main_rfh()));
  EXPECT_EQ(url::Origin::Create(initial_url),
            main_rfh()->GetLastCommittedOrigin());
  EXPECT_EQ(
      blink::StorageKey::CreateFirstParty(url::Origin::Create(initial_url)),
      main_test_rfh()->GetStorageKey());

  // Verify expected main world origin when a pending navigation was started but
  // hasn't yet reached the ready-to-commit state.
  std::unique_ptr<NavigationSimulator> simulator2 =
      NavigationSimulator::CreateRendererInitiated(final_url, main_rfh());
  simulator2->Start();
  EXPECT_EQ(url::Origin::Create(initial_url),
            get_expected_main_world_origin(main_rfh()));

  // Verify expected main world origin when a pending navigation has reached the
  // ready-to-commit state.  Note that the last committed origin shouldn't
  // change yet at this point.
  simulator2->ReadyToCommit();
  simulator2->Wait();
  EXPECT_EQ(url::Origin::Create(final_url),
            get_expected_main_world_origin(main_rfh()));
  EXPECT_EQ(url::Origin::Create(initial_url),
            main_rfh()->GetLastCommittedOrigin());
  EXPECT_EQ(
      blink::StorageKey::CreateFirstParty(url::Origin::Create(initial_url)),
      main_test_rfh()->GetStorageKey());

  // Verify expected main world origin once we are again in a steady state -
  // after a commit.
  simulator2->Commit();
  EXPECT_EQ(url::Origin::Create(final_url),
            get_expected_main_world_origin(main_rfh()));
  EXPECT_EQ(url::Origin::Create(final_url),
            main_rfh()->GetLastCommittedOrigin());
  EXPECT_EQ(blink::StorageKey::CreateFirstParty(url::Origin::Create(final_url)),
            main_test_rfh()->GetStorageKey());

  // As a test correctness check, verify that there was no RFH swap (the bug
  // this test protects against would only happen if there is no swap).  In
  // fact, FindLatestNavigationRequestThatIsStillCommitting might possibly be
  // removed entirely once we swap on all document changes.
  EXPECT_EQ(initial_rfh, main_rfh());
}

// Test that navigating to an invalid URL (which creates an empty GURL) causes
// about:blank to commit.
TEST_F(RenderFrameHostImplTest, InvalidURL) {
  // Start from a valid commit.
  NavigateAndCommit(GURL("https://test.example.com"));

  // Attempt to navigate to a non-empty invalid URL, which GURL treats as an
  // empty invalid URL. Blink treats navigations to an empty URL as navigations
  // to about:blank.
  GURL invalid_url("invalidurl");
  EXPECT_TRUE(invalid_url.is_empty());
  EXPECT_FALSE(invalid_url.is_valid());
  NavigateAndCommit(invalid_url);
  EXPECT_EQ(GURL(url::kAboutBlankURL), main_rfh()->GetLastCommittedURL());
}

TEST_F(RenderFrameHostImplTest, DefaultToMainFrameWhenNoSubframeFocused) {
  NavigateAndCommit(GURL("https://test.example.com"));

  // Ensure top-level widget has OS focus.
  RenderWidgetHostImpl* widget =
      static_cast<RenderWidgetHostImpl*>(main_rfh()->GetRenderWidgetHost());
  widget->Focus();
  EXPECT_TRUE(widget->is_focused());

  // In a unit test, FrameTree::GetFocusedFrame() starts as nullptr before any
  // subframe focus IPC has been received.
  EXPECT_EQ(nullptr, contents()->GetPrimaryFrameTree().GetFocusedFrame());

  // By default (with killswitch kDefaultToMainFrameFocusWhenNoSubframeFocused
  // enabled), the main frame is treated as focused when GetFocusedFrame() is
  // null.
  EXPECT_TRUE(main_test_rfh()->IsFocused());

  // Disabling the killswitch falls back to returning false when
  // GetFocusedFrame() is null.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kDefaultToMainFrameFocusWhenNoSubframeFocused);
  EXPECT_FALSE(main_test_rfh()->IsFocused());
}

TEST_F(RenderFrameHostImplTest, ExitFullscreenDestruction) {
  class DestructionDelegate : public WebContentsDelegate {
   public:
    explicit DestructionDelegate(base::OnceClosure destruction_closure)
        : destruction_closure_(std::move(destruction_closure)) {}
    void ExitFullscreenModeForTab(WebContents* web_contents) override {
      std::move(destruction_closure_).Run();
    }

   private:
    base::OnceClosure destruction_closure_;
  };

  DestructionDelegate delegate(base::BindOnce(
      &RenderFrameHostImplTest::DeleteContents, base::Unretained(this)));
  contents()->SetDelegate(&delegate);

  // This should not crash.
  main_test_rfh()->ExitFullscreen();
}

// Ensures that IsolationInfo's SiteForCookies is empty and
// that it correctly generates a StorageKey with a kCrossSite
// AncestorChainBit when frames are nested in an A->B->A
// configuration.
TEST_F(RenderFrameHostImplTest, CrossSiteAncestorInFrameTree) {
  // Enable 3p partitioning to accurately test AncestorChainBit.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      net::features::kThirdPartyStoragePartitioning);

  // Load site A into the main frame.
  GURL parent_url = GURL("https://parent.example.test/");
  NavigationSimulator::CreateRendererInitiated(parent_url, main_rfh())
      ->Commit();

  // Create a child RenderFrameHost and navigate it to site B to establish A->B.
  auto* child_rfh_1 = static_cast<TestRenderFrameHost*>(
      content::RenderFrameHostTester::For(main_test_rfh())
          ->AppendChild("child:a->b"));
  GURL child_url_1 = GURL("https://child.example.com");
  child_rfh_1 = static_cast<TestRenderFrameHost*>(
      NavigationSimulator::NavigateAndCommitFromDocument(child_url_1,
                                                         child_rfh_1));

  // Create a child RenderFrameHost in the existing child RenderFrameHost and
  // navigate it to site A to establish A->B->A.
  auto* child_rfh_2 = static_cast<TestRenderFrameHost*>(
      content::RenderFrameHostTester::For(child_rfh_1)
          ->AppendChild("child:a->b->a"));
  child_rfh_2 = static_cast<TestRenderFrameHost*>(
      NavigationSimulator::NavigateAndCommitFromDocument(parent_url,
                                                         child_rfh_2));

  // Constructing expected values.
  url::Origin expected_final_origin = url::Origin::Create(parent_url);
  blink::StorageKey expected_final_storage_key = blink::StorageKey::Create(
      expected_final_origin, net::SchemefulSite(expected_final_origin),
      blink::mojom::AncestorChainBit::kCrossSite);
  net::IsolationInfo expected_final_isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther, expected_final_origin,
      expected_final_origin, net::SiteForCookies(), /*nonce=*/std::nullopt,
      net::NetworkIsolationPartition::kGeneral,
      net::IsolationInfo::FrameAncestorRelation::kCrossSite);

  EXPECT_EQ(expected_final_origin, child_rfh_2->GetLastCommittedOrigin());
  EXPECT_EQ(expected_final_storage_key, child_rfh_2->GetStorageKey());
  EXPECT_TRUE(expected_final_isolation_info.IsEqualForTesting(
      child_rfh_2->GetIsolationInfoForSubresources()));
  EXPECT_EQ(expected_final_isolation_info.network_isolation_key(),
            child_rfh_2->GetNetworkIsolationKey());
  EXPECT_TRUE(expected_final_isolation_info.site_for_cookies().IsEquivalent(
      child_rfh_2->ComputeSiteForCookies()));
  EXPECT_TRUE(expected_final_isolation_info.IsEqualForTesting(
      child_rfh_2->GetPendingIsolationInfoForSubresources()));
}

// Test the IsolationInfo and related fields of a request during the various
// phases of a commit, when a RenderFrameHost is reused. Once RenderDocument
// ships, this test may no longer be needed.
// Note: Since this test is predicate on not having a RFH swap for a
// cross-origin, same-site navigation, it only makes sense to run it with
// kOriginKeyedProcessesByDefault disabled.
TEST_F(RenderFrameHostImplTest_NoOriginKeyedProcessesByDefault,
       IsolationInfoDuringCommit) {
  GURL initial_url = GURL("https://initial.example.test/");
  url::Origin expected_initial_origin = url::Origin::Create(initial_url);
  const blink::StorageKey expected_initial_storage_key =
      blink::StorageKey::CreateFirstParty(expected_initial_origin);
  net::IsolationInfo expected_initial_isolation_info =
      net::IsolationInfo::Create(
          net::IsolationInfo::RequestType::kOther, expected_initial_origin,
          expected_initial_origin,
          net::SiteForCookies::FromOrigin(expected_initial_origin),
          /*nonce=*/std::nullopt, net::NetworkIsolationPartition::kGeneral,
          net::IsolationInfo::FrameAncestorRelation::kSameOrigin);

  GURL final_url = GURL("https://final.example.test/");
  url::Origin expected_final_origin = url::Origin::Create(final_url);
  const blink::StorageKey expected_final_storage_key =
      blink::StorageKey::CreateFirstParty(expected_final_origin);
  net::IsolationInfo expected_final_isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther, expected_final_origin,
      expected_final_origin,
      net::SiteForCookies::FromOrigin(expected_final_origin),
      /*nonce=*/std::nullopt, net::NetworkIsolationPartition::kGeneral,
      net::IsolationInfo::FrameAncestorRelation::kSameOrigin);
  // Start the test with a simple navigation.
  {
    std::unique_ptr<NavigationSimulator> simulator =
        NavigationSimulator::CreateRendererInitiated(initial_url, main_rfh());
    simulator->Start();
    simulator->Commit();
  }

  // This test is targeted at the case an RFH is reused between navigations.
  RenderFrameHost* initial_rfh = main_rfh();
  DisableProactiveBrowsingInstanceSwapFor(main_rfh());
  if (ShouldCreateNewHostForAllFrames()) {
    GTEST_SKIP();
  }

  // Check values for the initial commit.
  EXPECT_EQ(expected_initial_origin, main_rfh()->GetLastCommittedOrigin());
  EXPECT_EQ(expected_initial_storage_key, main_test_rfh()->GetStorageKey());
  EXPECT_TRUE(expected_initial_isolation_info.IsEqualForTesting(
      main_rfh()->GetIsolationInfoForSubresources()));
  EXPECT_EQ(expected_initial_isolation_info.network_isolation_key(),
            main_rfh()->GetNetworkIsolationKey());
  EXPECT_TRUE(expected_initial_isolation_info.site_for_cookies().IsEquivalent(
      static_cast<RenderFrameHostImpl*>(main_rfh())->ComputeSiteForCookies()));
  EXPECT_TRUE(expected_initial_isolation_info.IsEqualForTesting(
      main_rfh()->GetPendingIsolationInfoForSubresources()));

  // Values should be the same when a pending navigation was started but
  // hasn't yet reached the ready-to-commit state.
  std::unique_ptr<NavigationSimulator> simulator2 =
      NavigationSimulator::CreateRendererInitiated(final_url, main_rfh());
  simulator2->Start();
  EXPECT_EQ(expected_initial_origin, main_rfh()->GetLastCommittedOrigin());
  EXPECT_EQ(expected_initial_storage_key, main_test_rfh()->GetStorageKey());
  EXPECT_TRUE(expected_initial_isolation_info.IsEqualForTesting(
      main_rfh()->GetIsolationInfoForSubresources()));
  EXPECT_EQ(expected_initial_isolation_info.network_isolation_key(),
            main_rfh()->GetNetworkIsolationKey());
  EXPECT_TRUE(expected_initial_isolation_info.site_for_cookies().IsEquivalent(
      static_cast<RenderFrameHostImpl*>(main_rfh())->ComputeSiteForCookies()));
  EXPECT_TRUE(expected_initial_isolation_info.IsEqualForTesting(
      main_rfh()->GetPendingIsolationInfoForSubresources()));

  // Only the GetPendingIsolationInfoForSubresources() should change when a
  // pending navigation has reached the ready-to-commit state.
  simulator2->ReadyToCommit();
  simulator2->Wait();
  EXPECT_EQ(expected_initial_origin, main_rfh()->GetLastCommittedOrigin());
  EXPECT_EQ(expected_initial_storage_key, main_test_rfh()->GetStorageKey());
  EXPECT_TRUE(expected_initial_isolation_info.IsEqualForTesting(
      main_rfh()->GetIsolationInfoForSubresources()));
  EXPECT_EQ(expected_initial_isolation_info.network_isolation_key(),
            main_rfh()->GetNetworkIsolationKey());
  EXPECT_TRUE(expected_initial_isolation_info.site_for_cookies().IsEquivalent(
      static_cast<RenderFrameHostImpl*>(main_rfh())->ComputeSiteForCookies()));
  EXPECT_TRUE(expected_final_isolation_info.IsEqualForTesting(
      main_rfh()->GetPendingIsolationInfoForSubresources()));

  // Verify expected main world origin once we are again in a steady state -
  // after a commit.
  simulator2->Commit();
  EXPECT_EQ(expected_final_origin, main_rfh()->GetLastCommittedOrigin());
  EXPECT_EQ(expected_final_storage_key, main_test_rfh()->GetStorageKey());
  EXPECT_TRUE(expected_final_isolation_info.IsEqualForTesting(
      main_rfh()->GetIsolationInfoForSubresources()));
  EXPECT_EQ(expected_final_isolation_info.network_isolation_key(),
            main_rfh()->GetNetworkIsolationKey());
  EXPECT_TRUE(expected_final_isolation_info.site_for_cookies().IsEquivalent(
      static_cast<RenderFrameHostImpl*>(main_rfh())->ComputeSiteForCookies()));
  EXPECT_TRUE(expected_final_isolation_info.IsEqualForTesting(
      main_rfh()->GetPendingIsolationInfoForSubresources()));

  // As a test correctness check, verify that there was no RFH swap. When
  // there's always an RFH swap, this test will likely no longer be useful.
  EXPECT_EQ(initial_rfh, main_rfh());
}

TEST_F(RenderFrameHostImplTest, PolicyContainerLifecycle) {
  TestRenderFrameHost* main_rfh = contents()->GetPrimaryMainFrame();
  ASSERT_NE(main_rfh->policy_container_host(), nullptr);
  EXPECT_EQ(main_rfh->policy_container_host()->referrer_policy(),
            network::mojom::ReferrerPolicy::kDefault);

  blink::InitiatorStateToken initiator_state_token;
  static_cast<blink::mojom::PolicyContainerHost*>(
      main_rfh->policy_container_host())
      ->SetReferrerPolicy(network::mojom::ReferrerPolicy::kAlways,
                          initiator_state_token);
  EXPECT_EQ(main_rfh->policy_container_host()->referrer_policy(),
            network::mojom::ReferrerPolicy::kAlways);
  EXPECT_EQ(main_rfh->current_initiator_state_token(), initiator_state_token);

  // Create a child frame and check that it inherits the PolicyContainerHost
  // from the parent frame.
  auto* child_frame = static_cast<TestRenderFrameHost*>(
      content::RenderFrameHostTester::For(main_test_rfh())
          ->AppendChild("child"));

  ASSERT_NE(child_frame->policy_container_host(), nullptr);
  EXPECT_EQ(child_frame->policy_container_host()->referrer_policy(),
            network::mojom::ReferrerPolicy::kAlways);

  // The child frame's `initiator_state_token` should be different.
  EXPECT_NE(child_frame->current_initiator_state_token(),
            initiator_state_token);

  // Create a new WebContents with opener and test that the new main frame
  // inherits the PolicyContainerHost from the opener.
  blink::InitiatorStateToken child_initiator_state_token;
  static_cast<blink::mojom::PolicyContainerHost*>(
      child_frame->policy_container_host())
      ->SetReferrerPolicy(network::mojom::ReferrerPolicy::kNever,
                          child_initiator_state_token);
  WebContents::CreateParams params(browser_context());
  std::unique_ptr<WebContentsImpl> new_contents(
      WebContentsImpl::CreateWithOpener(params, child_frame));
  RenderFrameHostImpl* new_frame =
      new_contents->GetPrimaryFrameTree().root()->current_frame_host();

  ASSERT_NE(new_frame->policy_container_host(), nullptr);
  EXPECT_EQ(new_frame->policy_container_host()->referrer_policy(),
            network::mojom::ReferrerPolicy::kNever);

  // The new frame's `initiator_state_token` should be different.
  EXPECT_NE(new_frame->current_initiator_state_token(), initiator_state_token);
  EXPECT_NE(new_frame->current_initiator_state_token(),
            child_initiator_state_token);
}

TEST_F(RenderFrameHostImplTest, FaviconURLsSet) {
  TestRenderFrameHost* main_rfh = contents()->GetPrimaryMainFrame();
  const auto kFavicon = blink::mojom::FaviconURL(
      GURL("https://example.com/favicon.ico"),
      blink::mojom::FaviconIconType::kFavicon, {}, /*is_default_icon=*/false);
  std::unique_ptr<NavigationSimulator> navigation =
      NavigationSimulator::CreateBrowserInitiated(GURL("https://example.com"),
                                                  contents());
  ui::PageTransition transition = ui::PAGE_TRANSITION_LINK;
  navigation->SetTransition(transition);
  navigation->Commit();
  EXPECT_EQ(0u, contents()->GetFaviconURLs().size());

  std::vector<blink::mojom::FaviconURLPtr> one_favicon_url;
  one_favicon_url.push_back(blink::mojom::FaviconURL::New(kFavicon));
  main_rfh->UpdateFaviconURL(std::move(one_favicon_url),
                             blink::mojom::FaviconUpdateReason::kPageLoad);
  EXPECT_EQ(1u, contents()->GetFaviconURLs().size());

  std::vector<blink::mojom::FaviconURLPtr> two_favicon_urls;
  two_favicon_urls.push_back(blink::mojom::FaviconURL::New(kFavicon));
  two_favicon_urls.push_back(blink::mojom::FaviconURL::New(kFavicon));
  main_rfh->UpdateFaviconURL(std::move(two_favicon_urls),
                             blink::mojom::FaviconUpdateReason::kPageLoad);
  EXPECT_EQ(2u, contents()->GetFaviconURLs().size());

  std::vector<blink::mojom::FaviconURLPtr> another_one_favicon_url;
  another_one_favicon_url.push_back(blink::mojom::FaviconURL::New(kFavicon));
  main_rfh->UpdateFaviconURL(std::move(another_one_favicon_url),
                             blink::mojom::FaviconUpdateReason::kPageLoad);
  EXPECT_EQ(1u, contents()->GetFaviconURLs().size());
}

TEST_F(RenderFrameHostImplTest, FaviconURLsResetWithNavigation) {
  TestRenderFrameHost* main_rfh = contents()->GetPrimaryMainFrame();
  std::vector<blink::mojom::FaviconURLPtr> favicon_urls;
  favicon_urls.push_back(blink::mojom::FaviconURL::New(
      GURL("https://example.com/favicon.ico"),
      blink::mojom::FaviconIconType::kFavicon, std::vector<gfx::Size>(),
      /*is_default_icon=*/false));

  std::unique_ptr<NavigationSimulator> navigation =
      NavigationSimulator::CreateBrowserInitiated(GURL("https://example.com"),
                                                  contents());
  ui::PageTransition transition = ui::PAGE_TRANSITION_LINK;
  navigation->SetTransition(transition);
  navigation->Commit();

  EXPECT_EQ(0u, contents()->GetFaviconURLs().size());
  main_rfh->UpdateFaviconURL(std::move(favicon_urls),
                             blink::mojom::FaviconUpdateReason::kPageLoad);
  EXPECT_EQ(1u, contents()->GetFaviconURLs().size());

  navigation = NavigationSimulator::CreateBrowserInitiated(
      GURL("https://example.com/navigation.html"), contents());
  navigation->SetTransition(transition);
  navigation->Commit();
  EXPECT_EQ(0u, contents()->GetFaviconURLs().size());
}

TEST_F(RenderFrameHostImplTest, ChildOfCredentiallessIsCredentialless) {
  EXPECT_FALSE(main_test_rfh()->IsCredentialless());

  auto* child_frame = static_cast<TestRenderFrameHost*>(
      content::RenderFrameHostTester::For(main_test_rfh())
          ->AppendChild("child"));
  EXPECT_FALSE(child_frame->IsCredentialless());
  EXPECT_FALSE(child_frame->GetStorageKey().nonce().has_value());

  auto attributes = blink::mojom::IframeAttributes::New();
  attributes->parsed_csp_attribute = std::move(
      child_frame->frame_tree_node()->attributes_->parsed_csp_attribute);
  attributes->id = child_frame->frame_tree_node()->html_id();
  attributes->name = child_frame->frame_tree_node()->html_name();
  attributes->src = child_frame->frame_tree_node()->html_src();
  attributes->credentialless = true;
  child_frame->frame_tree_node()->SetAttributes(std::move(attributes));

  EXPECT_FALSE(child_frame->IsCredentialless());
  EXPECT_FALSE(child_frame->GetStorageKey().nonce().has_value());

  // A navigation in the credentialless iframe commits a credentialless RFH.
  std::unique_ptr<NavigationSimulator> navigation =
      NavigationSimulator::CreateRendererInitiated(
          GURL("https://example.com/navigation.html"), child_frame);
  navigation->Commit();
  child_frame =
      static_cast<TestRenderFrameHost*>(navigation->GetFinalRenderFrameHost());
  EXPECT_TRUE(child_frame->IsCredentialless());
  EXPECT_TRUE(child_frame->GetStorageKey().nonce().has_value());

  // A credentialless document sets a nonce on its network isolation key.
  EXPECT_TRUE(child_frame->GetNetworkIsolationKey().GetNonce().has_value());
  EXPECT_EQ(main_test_rfh()->GetPage().credentialless_iframes_nonce(),
            child_frame->GetNetworkIsolationKey().GetNonce().value());

  // A child of a credentialless RFH is credentialless.
  auto* grandchild_frame = static_cast<TestRenderFrameHost*>(
      content::RenderFrameHostTester::For(child_frame)
          ->AppendChild("grandchild"));
  EXPECT_TRUE(grandchild_frame->IsCredentialless());
  EXPECT_TRUE(grandchild_frame->GetStorageKey().nonce().has_value());

  // The two credentialless RFH's storage keys should have the same nonce.
  EXPECT_EQ(child_frame->GetStorageKey().nonce().value(),
            grandchild_frame->GetStorageKey().nonce().value());

  // Also the credentialless initial empty document sets a nonce on its network
  // isolation key.
  EXPECT_TRUE(
      grandchild_frame->GetNetworkIsolationKey().GetNonce().has_value());
  EXPECT_EQ(main_test_rfh()->GetPage().credentialless_iframes_nonce(),
            grandchild_frame->GetNetworkIsolationKey().GetNonce().value());
}

// A compromised renderer that delivers a `connectionallowlist` iframe attribute
// whose serialized value is not a valid HTTP header value (e.g. it contains
// CR/LF) must be terminated. Otherwise the value would flow to
// NavigationRequest::SetupConnectionAllowlistEmbeddedEnforcement() and crash
// the browser process at net::HttpRequestHeaders::SetHeader().
TEST_F(RenderFrameHostImplTest,
       InvalidConnectionAllowlistAttributeIsBadMessage) {
  auto* child_frame = static_cast<TestRenderFrameHost*>(
      content::RenderFrameHostTester::For(main_test_rfh())
          ->AppendChild("child"));

  auto attributes = blink::mojom::IframeAttributes::New();
  network::ConnectionAllowlist required_connection_allowlist;
  required_connection_allowlist.serialized_value =
      "(response-origin)\r\nX-Injected: evil";
  attributes->required_connection_allowlist =
      std::move(required_connection_allowlist);

  base::HistogramTester histograms;
  main_test_rfh()->DidChangeIframeAttributes(child_frame->GetFrameToken(),
                                             std::move(attributes));

  // The renderer is terminated with the dedicated bad-message reason, and the
  // malicious attribute is never stored on the child.
  histograms.ExpectUniqueSample(
      "Stability.BadMessageTerminated.Content",
      bad_message::RFH_INVALID_CONNECTION_ALLOWLIST_ATTRIBUTE, 1);
  EXPECT_FALSE(child_frame->frame_tree_node()
                   ->connection_allowlist_attribute()
                   .has_value());
}

TEST_F(RenderFrameHostImplTest, SpeculativeFrameHostIsCredentialless) {
  // Start with a committed page.
  GURL url1("https://a.com");
  NavigationSimulator::NavigateAndCommitFromDocument(url1, main_test_rfh());

  // Start a cross-site navigation to create a speculative RFH.
  GURL url2("https://b.com");
  std::unique_ptr<NavigationSimulator> simulator =
      NavigationSimulator::CreateBrowserInitiated(url2, contents());
  simulator->Start();

  RenderFrameHostManager* manager =
      main_test_rfh()->frame_tree_node()->render_manager();
  RenderFrameHostImpl* speculative_rfh = manager->speculative_frame_host();

  if (AreStrictSiteInstancesEnabled()) {
    ASSERT_NE(speculative_rfh, nullptr);
    // Verify that calling IsCredentialless() on the speculative RFH
    // does not crash and returns false (since it has no policy container yet).
    EXPECT_FALSE(speculative_rfh->IsCredentialless());
  }
}

// FakeLocalFrame implementation that records calls to BeforeUnload().
class FakeLocalFrameWithBeforeUnload : public content::FakeLocalFrame {
 public:
  explicit FakeLocalFrameWithBeforeUnload(TestRenderFrameHost* test_host) {
    Init(test_host->GetRemoteAssociatedInterfaces());
  }

  bool was_before_unload_sent_to_renderer() const {
    return was_before_unload_sent_to_renderer_;
  }

  // FakeLocalFrame:
  void BeforeUnload(bool is_reload,
                    bool force_to_proceed,
                    BeforeUnloadCallback callback) override {
    was_before_unload_sent_to_renderer_ = true;
  }

 private:
  bool was_before_unload_sent_to_renderer_ = false;
};

// Verifies BeforeUnload() is not sent to renderer if there is no before
// unload handler present.
TEST_F(RenderFrameHostImplTest, BeforeUnloadNotSentToRenderer) {
  TestRenderFrameHost* rfh = contents()->GetPrimaryMainFrame();
  base::RunLoop run_loop;
  bool before_unload_completed = false;
  rfh->set_on_process_before_unload_completed_for_testing(
      base::BindLambdaForTesting([&]() {
        before_unload_completed = true;
        EXPECT_TRUE(rfh->is_waiting_for_beforeunload_completion());
        run_loop.Quit();
      }));
  FakeLocalFrameWithBeforeUnload local_frame(rfh);
  auto simulator = NavigationSimulatorImpl::CreateBrowserInitiated(
      GURL("https://example.com/simple.html"), contents());
  simulator->set_block_invoking_before_unload_completed_callback(true);
  simulator->Start();
  run_loop.Run();
  EXPECT_TRUE(before_unload_completed);
  EXPECT_FALSE(local_frame.was_before_unload_sent_to_renderer());
  // This is necessary to trigger FakeLocalFrameWithBeforeUnload to be bound.
  rfh->FlushLocalFrameMessages();
  // This runs a MessageLoop, which also results in the PostTask() scheduled
  // completing.
  local_frame.FlushMessages();
  EXPECT_FALSE(local_frame.was_before_unload_sent_to_renderer());
  // Because of the nested message loops run by the previous calls, the task
  // that RenderFrameHostImpl will have also completed.
  EXPECT_FALSE(rfh->is_waiting_for_beforeunload_completion());
}

class LoadingStateChangedDelegate : public WebContentsDelegate {
 public:
  void LoadingStateChanged(WebContents* source,
                           bool should_show_loading_ui) final {
    should_show_loading_ui_ = should_show_loading_ui;
  }

  bool should_show_loading_ui() { return should_show_loading_ui_; }

 private:
  bool should_show_loading_ui_ = false;
};

TEST_F(RenderFrameHostImplTest, NavigationApiInterceptShowLoadingUi) {
  // Initial commit.
  const GURL url1("http://foo");
  NavigationSimulator::NavigateAndCommitFromDocument(url1, main_test_rfh());

  std::unique_ptr<LoadingStateChangedDelegate> delegate =
      std::make_unique<LoadingStateChangedDelegate>();
  contents()->SetDelegate(delegate.get());
  ASSERT_FALSE(delegate->should_show_loading_ui());
  ASSERT_FALSE(contents()->IsLoading());
  ASSERT_FALSE(contents()->ShouldShowLoadingUI());

  // Emulate navigateEvent.intercept().
  const GURL url2("http://foo#a");
  auto params = mojom::DidCommitProvisionalLoadParams::New();
  params->did_create_new_entry = false;
  params->url = url2;
  params->origin = url::Origin::Create(url2);
  params->referrer = blink::mojom::Referrer::New();
  params->transition = ui::PAGE_TRANSITION_LINK;
  params->should_update_history = true;
  params->method = "GET";
  params->page_state = blink::PageState::CreateFromURL(url2);
  params->post_id = -1;
  params->document_sequence_number = 1;
  main_test_rfh()->SendDidCommitSameDocumentNavigation(
      std::move(params),
      blink::mojom::SameDocumentNavigationType::kNavigationApiIntercept,
      /*should_replace_current_entry=*/false);
  EXPECT_FALSE(delegate->should_show_loading_ui());
  EXPECT_TRUE(contents()->IsLoading());
  EXPECT_FALSE(contents()->ShouldShowLoadingUI());

  // After a delay, the NavigationApi sends a message to start the loading UI.
  // This delay is to prevent jitters due to short same-document navigations.
  main_test_rfh()->SendStartLoadingForAsyncNavigationApiCommit();

  // Once the delay has elapsed, navigateEvent.intercept() should leave
  // WebContents in the loading state and showing loading UI, unlike other
  // same-document navigations.
  EXPECT_TRUE(delegate->should_show_loading_ui());
  EXPECT_TRUE(contents()->IsLoading());
  EXPECT_TRUE(contents()->ShouldShowLoadingUI());
}

TEST_F(RenderFrameHostImplTest, NavigationApiInterceptBrowserInitiated) {
  // Initial commit.
  const GURL url1("http://foo");
  NavigationSimulator::NavigateAndCommitFromDocument(url1, main_test_rfh());

  std::unique_ptr<LoadingStateChangedDelegate> delegate =
      std::make_unique<LoadingStateChangedDelegate>();
  contents()->SetDelegate(delegate.get());
  ASSERT_FALSE(delegate->should_show_loading_ui());
  ASSERT_FALSE(contents()->IsLoading());
  ASSERT_FALSE(contents()->ShouldShowLoadingUI());

  // Emulate navigateEvent.intercept().
  const GURL url2("http://foo#a");
  std::unique_ptr<NavigationSimulator> navigation =
      NavigationSimulator::CreateBrowserInitiated(url2, contents());
  navigation->Start();
  ASSERT_TRUE(contents()->IsLoading());
  ASSERT_FALSE(contents()->ShouldShowLoadingUI());

  auto params = mojom::DidCommitProvisionalLoadParams::New();
  params->did_create_new_entry = false;
  params->url = url2;
  params->origin = url::Origin::Create(url2);
  params->referrer = blink::mojom::Referrer::New();
  params->transition = ui::PAGE_TRANSITION_LINK;
  params->should_update_history = true;
  params->method = "GET";
  params->page_state = blink::PageState::CreateFromURL(url2);
  params->post_id = -1;
  params->document_sequence_number = 1;
  main_test_rfh()->SendDidCommitSameDocumentNavigation(
      std::move(params),
      blink::mojom::SameDocumentNavigationType::kNavigationApiIntercept, true);
  EXPECT_FALSE(delegate->should_show_loading_ui());
  EXPECT_TRUE(contents()->IsLoading());
  EXPECT_FALSE(contents()->ShouldShowLoadingUI());

  // After a delay, the NavigationApi sends a message to start the loading UI.
  // This delay is to prevent jitters due to short same-document navigations.
  main_test_rfh()->SendStartLoadingForAsyncNavigationApiCommit();

  // Once the delay has elapsed, navigateEvent.intercept() should leave
  // WebContents in the loading state and showing loading UI, unlike other
  // same-document navigations.
  EXPECT_TRUE(delegate->should_show_loading_ui());
  EXPECT_TRUE(contents()->IsLoading());
  EXPECT_TRUE(contents()->ShouldShowLoadingUI());
}

// TODO(crbug.com/40260854): This test should be migrated to //chrome.
TEST_F(RenderFrameHostImplTest, CalculateStorageKey) {
  // Register extension scheme for testing.
  url::ScopedSchemeRegistryForTests scoped_registry;
  url::AddStandardScheme("chrome-extension", url::SCHEME_WITH_HOST);

  GURL initial_url_ext = GURL("chrome-extension://initial.example.test/");
  NavigationSimulator::CreateRendererInitiated(initial_url_ext, main_rfh())
      ->Commit();

  // Create a child frame and navigate to `child_url`.
  auto* child_frame = static_cast<TestRenderFrameHost*>(
      content::RenderFrameHostTester::For(main_test_rfh())
          ->AppendChild("child"));

  GURL child_url = GURL("https://childframe.com");
  child_frame = static_cast<TestRenderFrameHost*>(
      NavigationSimulator::NavigateAndCommitFromDocument(child_url,
                                                         child_frame));

  // Create a grandchild frame and navigate to `grandchild_url`.
  auto* grandchild_frame = static_cast<TestRenderFrameHost*>(
      content::RenderFrameHostTester::For(child_frame)
          ->AppendChild("grandchild"));

  GURL grandchild_url = GURL("https://grandchildframe.com/");
  grandchild_frame = static_cast<TestRenderFrameHost*>(
      NavigationSimulator::NavigateAndCommitFromDocument(grandchild_url,
                                                         grandchild_frame));

  // With no host permissions the grandchild document should have a cross-site
  // storage key with the `initial_url_ext` as its top level origin.
  blink::StorageKey expected_grandchild_no_permissions_storage_key =
      blink::StorageKey::Create(
          grandchild_frame->GetLastCommittedOrigin(),
          net::SchemefulSite(url::Origin::Create(initial_url_ext)),
          blink::mojom::AncestorChainBit::kCrossSite);

  EXPECT_EQ(expected_grandchild_no_permissions_storage_key,
            grandchild_frame->CalculateStorageKey(
                grandchild_frame->GetLastCommittedOrigin(), nullptr));

  // Give extension host permissions to `grandchild_frame`. Since
  // `grandchild_frame` is not the root non-extension frame
  // `CalculateStorageKey` should still create a storage key that has the
  // extension as the `top_level_site`.
  AddHostPermissions("grandchildframe.com", main_rfh());

  EXPECT_EQ(expected_grandchild_no_permissions_storage_key,
            grandchild_frame->CalculateStorageKey(
                grandchild_frame->GetLastCommittedOrigin(), nullptr));

  // Now give extension host permissions to `child_frame`. Since the root
  // extension rfh has host permissions to `child_frame` calling
  // `CalculateStorageKey` should create a storage key with the `child_origin`
  // as the `top_level_site`.
  AddHostPermissions("childframe.com", main_rfh());

  // Child host should now have a storage key that is same site and uses the
  // `child_origin` as the `top_level_site`.
  blink::StorageKey expected_child_with_permissions_storage_key =
      blink::StorageKey::Create(
          child_frame->GetLastCommittedOrigin(),
          net::SchemefulSite(child_frame->GetLastCommittedOrigin()),
          blink::mojom::AncestorChainBit::kSameSite);
  EXPECT_EQ(expected_child_with_permissions_storage_key,
            child_frame->CalculateStorageKey(
                child_frame->GetLastCommittedOrigin(), nullptr));

  blink::StorageKey expected_grandchild_with_permissions_storage_key =
      blink::StorageKey::Create(
          grandchild_frame->GetLastCommittedOrigin(),
          net::SchemefulSite(child_frame->GetLastCommittedOrigin()),
          blink::mojom::AncestorChainBit::kCrossSite);
  EXPECT_EQ(expected_grandchild_with_permissions_storage_key,
            grandchild_frame->CalculateStorageKey(
                grandchild_frame->GetLastCommittedOrigin(), nullptr));
}

// TODO(crbug.com/41483148): Flaky on Linux.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_CalculateStorageKeyFirstPartyOverride \
  DISABLED_CalculateStorageKeyFirstPartyOverride
#else
#define MAYBE_CalculateStorageKeyFirstPartyOverride \
  CalculateStorageKeyFirstPartyOverride
#endif

// TODO(crbug.com/40260854): Eventually, this test will be moved to
// chrome/browser/ so that we no longer need to override the
// ContentBrowserClient, and we can test using real extension URLs.
TEST_F(RenderFrameHostImplTest, MAYBE_CalculateStorageKeyFirstPartyOverride) {
  // Enable third-party storage partitioning.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      net::features::kThirdPartyStoragePartitioning);

  // Temporarily enable FirstPartyOverrideContentBrowserClient. This allows us
  // to mock ShouldUseFirstPartyStorageKey() to check the origin scheme (as done
  // in the ChromeContentBrowserClient) rather than indiscriminately return
  // false (as written in the ContentBrowserClient implementation).
  FirstPartyOverrideContentBrowserClient modified_client;
  ContentBrowserClient* regular_client =
      SetBrowserClientForTesting(&modified_client);

  // Register extension scheme for testing.
  url::ScopedSchemeRegistryForTests scoped_registry;
  url::AddStandardScheme("chrome-extension", url::SCHEME_WITH_HOST);

  // Navigate and commit to a non-extension URL.
  GURL initial_url("https://initial.example.test");
  NavigationSimulator::CreateRendererInitiated(initial_url, main_rfh())
      ->Commit();

  // Create a child extension frame and navigate to it.
  auto* child_frame = static_cast<TestRenderFrameHost*>(
      content::RenderFrameHostTester::For(main_test_rfh())
          ->AppendChild("child"));

  // TODO(crbug.com/40260854): once this test is moved to chrome/browser/
  // replace with a legitimate chrome-extension URL. But for the purposes of
  // this test, it is sufficient to check that it has a chrome-extension scheme.
  GURL child_url = GURL("chrome-extension://childframeid");
  child_frame = static_cast<TestRenderFrameHost*>(
      NavigationSimulator::NavigateAndCommitFromDocument(child_url,
                                                         child_frame));

  // Subframes that contain extension URLs should have first-party StorageKeys.
  EXPECT_EQ(child_frame->GetLastCommittedOrigin().GetURL(), child_url);
  blink::StorageKey expected_storage_key = blink::StorageKey::CreateFirstParty(
      child_frame->GetLastCommittedOrigin());

  EXPECT_EQ(expected_storage_key,
            child_frame->CalculateStorageKey(
                child_frame->GetLastCommittedOrigin(), /*nonce=*/nullptr));

  SetBrowserClientForTesting(regular_client);
}

TEST_F(RenderFrameHostImplTest,
       CalculateStorageKeyWhenPassedOriginIsNotCurrentFrame) {
  // Register extension scheme for testing.
  url::ScopedSchemeRegistryForTests scoped_registry;
  url::AddStandardScheme("chrome-extension", url::SCHEME_WITH_HOST);

  GURL initial_url_ext = GURL("chrome-extension://initial.example.test/");
  NavigationSimulator::CreateRendererInitiated(initial_url_ext, main_rfh())
      ->Commit();

  // Create a child frame and navigate to `child_url`.
  auto* child_frame = static_cast<TestRenderFrameHost*>(
      content::RenderFrameHostTester::For(main_test_rfh())
          ->AppendChild("child"));

  GURL child_url = GURL("https://childframe.com");
  child_frame = static_cast<TestRenderFrameHost*>(
      NavigationSimulator::NavigateAndCommitFromDocument(child_url,
                                                         child_frame));

  // Give extension host permissions to `child_url`.
  AddHostPermissions("childframe.com", main_rfh());

  // The top level document has host permissions to the child_url so the top
  // level document should be excluded from storage key calculations and a first
  // party, same-site storage key is expected.
  blink::StorageKey expected_child_with_permissions_storage_key =
      blink::StorageKey::Create(
          child_frame->GetLastCommittedOrigin(),
          net::SchemefulSite(child_frame->GetLastCommittedOrigin()),
          blink::mojom::AncestorChainBit::kSameSite);
  EXPECT_EQ(expected_child_with_permissions_storage_key,
            child_frame->CalculateStorageKey(
                child_frame->GetLastCommittedOrigin(), nullptr));

  // CalculateStorageKey is called with an origin that the top level document
  // does not have host permissions to. A cross-site storage key is expected and
  // the top level document's site should be used in the storage key
  // calculation.
  GURL no_host_permissions_url = GURL("https://noHostPermissions.com/");
  blink::StorageKey expected_storage_key_no_permissions =
      blink::StorageKey::Create(
          url::Origin::Create(no_host_permissions_url),
          net::SchemefulSite(url::Origin::Create(initial_url_ext)),
          blink::mojom::AncestorChainBit::kCrossSite);
  EXPECT_EQ(expected_storage_key_no_permissions,
            child_frame->CalculateStorageKey(
                url::Origin::Create(no_host_permissions_url), nullptr));
}

TEST_F(RenderFrameHostImplTest,
       NewFrameInheritsRuntimeFeatureStateReadContext) {
  GURL url = GURL("https://a.com");
  GURL child_url = GURL("https://b.com");

  // Start by giving the main frame a non-default
  // RuntimeFeatureStateReadContext.

  auto navigation =
      NavigationSimulator::CreateRendererInitiated(url, main_rfh());
  navigation->Start();

  NavigationRequest* request =
      NavigationRequest::From(navigation->GetNavigationHandle());

  request->GetMutableRuntimeFeatureStateContext().SetTestFeatureEnabled(true);

  navigation->Commit();

  EXPECT_TRUE(RuntimeFeatureStateDocumentData::GetForCurrentDocument(main_rfh())
                  ->runtime_feature_state_read_context()
                  .IsTestFeatureEnabled());

  // Now add a child and check its RFSRC.
  auto* child_frame = main_test_rfh()->AppendChild("child");
  EXPECT_TRUE(
      RuntimeFeatureStateDocumentData::GetForCurrentDocument(child_frame)
          ->runtime_feature_state_read_context()
          .IsTestFeatureEnabled());

  // Navigating the child away should change the RFSRC.
  auto child_navigation =
      NavigationSimulator::CreateRendererInitiated(child_url, child_frame);
  child_navigation->Commit();
  child_frame = static_cast<TestRenderFrameHost*>(
      child_navigation->GetFinalRenderFrameHost());
  EXPECT_FALSE(
      RuntimeFeatureStateDocumentData::GetForCurrentDocument(child_frame)
          ->runtime_feature_state_read_context()
          .IsTestFeatureEnabled());
}

#if BUILDFLAG(IS_ANDROID)
class TestWebAuthnContentBrowserClientImpl : public ContentBrowserClient {
 public:
  MOCK_METHOD(bool,
              IsSecurityLevelAcceptableForWebAuthn,
              (RenderFrameHost*, const url::Origin& origin),
              ());
};

class RenderFrameHostImplWebAuthnTest : public RenderFrameHostImplTest {
 public:
  void SetUp() override {
    RenderFrameHostImplTest::SetUp();
    old_browser_client_ = SetBrowserClientForTesting(browser_client_.get());
    contents()->GetController().LoadURLWithParams(
        NavigationController::LoadURLParams(
            GURL("https://example.com/navigation.html")));
  }

  void TearDown() override {
    RenderFrameHostImplTest::TearDown();
    SetBrowserClientForTesting(old_browser_client_);
  }

 protected:
  raw_ptr<ContentBrowserClient> old_browser_client_;
  std::unique_ptr<TestWebAuthnContentBrowserClientImpl> browser_client_ =
      std::make_unique<TestWebAuthnContentBrowserClientImpl>();
};

TEST_F(RenderFrameHostImplWebAuthnTest,
       PerformGetAssertionWebAuthSecurityChecks_TLSError) {
  GURL url("https://doofenshmirtz.evil");
  const auto origin = url::Origin::Create(url);
  EXPECT_CALL(*browser_client_,
              IsSecurityLevelAcceptableForWebAuthn(main_test_rfh(), origin))
      .WillOnce(testing::Return(false));
  std::optional<blink::mojom::AuthenticatorStatus> status;
  main_test_rfh()->PerformGetAssertionWebAuthSecurityChecks(
      "doofenshmirtz.evil", url::Origin::Create(url),
      /*is_payment_credential_get_assertion=*/false,
      /*remote_desktop_client_override_origin=*/std::nullopt,
      /*app_id=*/std::nullopt,
      base::BindLambdaForTesting(
          [&status](blink::mojom::AuthenticatorStatus s, bool is_cross_origin) {
            status = s;
          }));
  EXPECT_EQ(status.value(),
            blink::mojom::AuthenticatorStatus::CERTIFICATE_ERROR);
}

TEST_F(RenderFrameHostImplWebAuthnTest,
       PerformMakeCredentialWebAuthSecurityChecks_TLSError) {
  GURL url("https://doofenshmirtz.evil");
  const auto origin = url::Origin::Create(url);
  EXPECT_CALL(*browser_client_,
              IsSecurityLevelAcceptableForWebAuthn(main_test_rfh(), origin))
      .WillOnce(testing::Return(false));
  std::optional<blink::mojom::AuthenticatorStatus> status;
  main_test_rfh()->PerformMakeCredentialWebAuthSecurityChecks(
      "doofenshmirtz.evil", url::Origin::Create(url),
      /*is_payment_credential_creation=*/false,
      /*remote_desktop_client_override_origin=*/std::nullopt,
      /*app_id=*/std::nullopt,
      base::BindLambdaForTesting(
          [&status](blink::mojom::AuthenticatorStatus s, bool is_cross_origin) {
            status = s;
          }));
  EXPECT_EQ(status.value(),
            blink::mojom::AuthenticatorStatus::CERTIFICATE_ERROR);
}

TEST_F(RenderFrameHostImplWebAuthnTest,
       PerformGetAssertionWebAuthSecurityChecks_Success) {
  GURL url("https://owca.org");
  const auto origin = url::Origin::Create(url);
  EXPECT_CALL(*browser_client_,
              IsSecurityLevelAcceptableForWebAuthn(main_test_rfh(), origin))
      .WillOnce(testing::Return(true));
  std::optional<blink::mojom::AuthenticatorStatus> status;
  main_test_rfh()->PerformGetAssertionWebAuthSecurityChecks(
      "owca.org", url::Origin::Create(url),
      /*is_payment_credential_get_assertion=*/false,
      /*remote_desktop_client_override_origin=*/std::nullopt,
      /*app_id=*/std::nullopt,
      base::BindLambdaForTesting(
          [&status](blink::mojom::AuthenticatorStatus s, bool is_cross_origin) {
            status = s;
          }));
  EXPECT_EQ(status.value(), blink::mojom::AuthenticatorStatus::SUCCESS);
}

TEST_F(RenderFrameHostImplWebAuthnTest,
       PerformGetAssertionWebAuthSecurityChecks_AppId_Success) {
  GURL url("https://owca.org");
  const auto origin = url::Origin::Create(url);
  EXPECT_CALL(*browser_client_,
              IsSecurityLevelAcceptableForWebAuthn(main_test_rfh(), origin))
      .WillOnce(testing::Return(true));
  std::optional<blink::mojom::AuthenticatorStatus> status;
  main_test_rfh()->PerformGetAssertionWebAuthSecurityChecks(
      "owca.org", url::Origin::Create(url),
      /*is_payment_credential_get_assertion=*/false,
      /*remote_desktop_client_override_origin=*/std::nullopt,
      /*app_id=*/"https://owca.org/appid.json",
      base::BindLambdaForTesting(
          [&status](blink::mojom::AuthenticatorStatus s, bool is_cross_origin) {
            status = s;
          }));
  EXPECT_EQ(status.value(), blink::mojom::AuthenticatorStatus::SUCCESS);
}

TEST_F(RenderFrameHostImplWebAuthnTest,
       PerformGetAssertionWebAuthSecurityChecks_AppId_Invalid) {
  GURL url("https://owca.org");
  const auto origin = url::Origin::Create(url);
  // AppId validation happens before IsSecurityLevelAcceptableForWebAuthn check.
  std::optional<blink::mojom::AuthenticatorStatus> status;
  main_test_rfh()->PerformGetAssertionWebAuthSecurityChecks(
      "owca.org", url::Origin::Create(url),
      /*is_payment_credential_get_assertion=*/false,
      /*remote_desktop_client_override_origin=*/std::nullopt,
      /*app_id=*/"https://evil.com/appid.json",
      base::BindLambdaForTesting(
          [&status](blink::mojom::AuthenticatorStatus s, bool is_cross_origin) {
            status = s;
          }));
  EXPECT_EQ(status.value(), blink::mojom::AuthenticatorStatus::INVALID_DOMAIN);
}

TEST_F(
    RenderFrameHostImplWebAuthnTest,
    PerformGetAssertionWebAuthSecurityChecks_RemoteDesktopOrigin_AppIdMismatch) {
  GURL url("https://owca.org");
  const auto origin = url::Origin::Create(url);
  // AppId validation happens before IsSecurityLevelAcceptableForWebAuthn check.
  std::optional<blink::mojom::AuthenticatorStatus> status;
  main_test_rfh()->PerformGetAssertionWebAuthSecurityChecks(
      "owca.org", origin,
      /*is_payment_credential_get_assertion=*/false,
      /*remote_desktop_client_override_origin=*/
      url::Origin::Create(GURL("https://evil.com")),
      /*app_id=*/"https://owca.org/appid.json",
      base::BindLambdaForTesting(
          [&status](blink::mojom::AuthenticatorStatus s, bool is_cross_origin) {
            status = s;
          }));
  EXPECT_EQ(status.value(), blink::mojom::AuthenticatorStatus::
                                REMOTE_DESKTOP_CLIENT_OVERRIDE_NOT_AUTHORIZED);
}

TEST_F(RenderFrameHostImplWebAuthnTest,
       PerformGetAssertionWebAuthSecurityChecks_InvalidRemoteDesktopOrigin) {
  GURL url("https://owca.org");
  const auto origin = url::Origin::Create(url);
  EXPECT_CALL(*browser_client_,
              IsSecurityLevelAcceptableForWebAuthn(main_test_rfh(), origin))
      .WillOnce(testing::Return(true));
  // Security checks happen before IsSecurityLevelAcceptableForWebAuthn check.
  std::optional<blink::mojom::AuthenticatorStatus> status;
  main_test_rfh()->PerformGetAssertionWebAuthSecurityChecks(
      "owca.org", origin,
      /*is_payment_credential_get_assertion=*/false,
      /*remote_desktop_client_override_origin=*/
      url::Origin::Create(GURL("https://evil.com")),
      /*app_id=*/std::nullopt,
      base::BindLambdaForTesting(
          [&status](blink::mojom::AuthenticatorStatus s, bool is_cross_origin) {
            status = s;
          }));
  EXPECT_EQ(status.value(), blink::mojom::AuthenticatorStatus::
                                REMOTE_DESKTOP_CLIENT_OVERRIDE_NOT_AUTHORIZED);
}

TEST_F(RenderFrameHostImplWebAuthnTest,
       PerformMakeCredentialWebAuthSecurityChecks_AppId_Success) {
  GURL url("https://owca.org");
  const auto origin = url::Origin::Create(url);
  EXPECT_CALL(*browser_client_,
              IsSecurityLevelAcceptableForWebAuthn(main_test_rfh(), origin))
      .WillOnce(testing::Return(true));
  std::optional<blink::mojom::AuthenticatorStatus> status;
  main_test_rfh()->PerformMakeCredentialWebAuthSecurityChecks(
      "owca.org", url::Origin::Create(url),
      /*is_payment_credential_creation=*/false,
      /*remote_desktop_client_override_origin=*/std::nullopt,
      /*app_id=*/"https://owca.org/appid.json",
      base::BindLambdaForTesting(
          [&status](blink::mojom::AuthenticatorStatus s, bool is_cross_origin) {
            status = s;
          }));
  EXPECT_EQ(status.value(), blink::mojom::AuthenticatorStatus::SUCCESS);
}

TEST_F(RenderFrameHostImplWebAuthnTest,
       PerformMakeCredentialWebAuthSecurityChecks_AppId_Invalid) {
  GURL url("https://owca.org");
  const auto origin = url::Origin::Create(url);
  std::optional<blink::mojom::AuthenticatorStatus> status;
  main_test_rfh()->PerformMakeCredentialWebAuthSecurityChecks(
      "owca.org", url::Origin::Create(url),
      /*is_payment_credential_creation=*/false,
      /*remote_desktop_client_override_origin=*/std::nullopt,
      /*app_id=*/"https://evil.com/appid.json",
      base::BindLambdaForTesting(
          [&status](blink::mojom::AuthenticatorStatus s, bool is_cross_origin) {
            status = s;
          }));
  EXPECT_EQ(status.value(), blink::mojom::AuthenticatorStatus::INVALID_DOMAIN);
}

TEST_F(RenderFrameHostImplWebAuthnTest,
       PerformMakeCredentialWebAuthSecurityChecks_Success) {
  GURL url("https://owca.org");
  const auto origin = url::Origin::Create(url);
  EXPECT_CALL(*browser_client_,
              IsSecurityLevelAcceptableForWebAuthn(main_test_rfh(), origin))
      .WillOnce(testing::Return(true));
  std::optional<blink::mojom::AuthenticatorStatus> status;
  main_test_rfh()->PerformMakeCredentialWebAuthSecurityChecks(
      "owca.org", url::Origin::Create(url),
      /*is_payment_credential_creation=*/false,
      /*remote_desktop_client_override_origin=*/std::nullopt,
      /*app_id=*/std::nullopt,
      base::BindLambdaForTesting(
          [&status](blink::mojom::AuthenticatorStatus s, bool is_cross_origin) {
            status = s;
          }));
  EXPECT_EQ(status.value(), blink::mojom::AuthenticatorStatus::SUCCESS);
}

#endif  // BUILDFLAG(IS_ANDROID)

class SkipBeforeUnloadDialogAndNavigateContentBrowserClient
    : public ContentBrowserClient {
 public:
  bool ShouldSkipBeforeUnloadDialog(content::RenderFrameHost* rfh) override {
    called_ = true;
    return true;
  }

  bool called() const { return called_; }

 private:
  bool called_ = false;
};

TEST_F(RenderFrameHostImplTest, RunBeforeUnloadConfirm_SkipDialogAndNavigate) {
  SkipBeforeUnloadDialogAndNavigateContentBrowserClient skip_client;
  ContentBrowserClient* old_browser_client =
      SetBrowserClientForTesting(&skip_client);

  TestRenderFrameHost* rfh = contents()->GetPrimaryMainFrame();

  bool callback_ran = false;
  rfh->RunBeforeUnloadConfirm(
      /*is_reload=*/false, base::BindLambdaForTesting([&](bool success) {
        EXPECT_TRUE(success);
        callback_ran = true;
      }));

  EXPECT_TRUE(callback_ran);
  EXPECT_TRUE(skip_client.called());

  SetBrowserClientForTesting(old_browser_client);
}

class RenderFrameHostImplThirdPartyStorageTest
    : public RenderViewHostImplTestHarness,
      public testing::WithParamInterface<bool> {
 public:
  void SetUp() override {
    RenderViewHostImplTestHarness::SetUp();
    contents()->GetPrimaryMainFrame()->InitializeRenderFrameIfNeeded();
    if (ThirdPartyStoragePartitioningEnabled()) {
      scoped_feature_list_.InitAndEnableFeature(
          net::features::kThirdPartyStoragePartitioning);
    } else {
      scoped_feature_list_.InitAndDisableFeature(
          net::features::kThirdPartyStoragePartitioning);
    }
  }
  bool ThirdPartyStoragePartitioningEnabled() { return GetParam(); }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class RenderFrameHostImplLazyBrowserInterfaceBrokerTest
    : public RenderFrameHostImplTest,
      public testing::WithParamInterface<bool> {
 public:
  RenderFrameHostImplLazyBrowserInterfaceBrokerTest() {
    if (GetParam()) {
      feature_list_.InitAndEnableFeature(features::kLazyBrowserInterfaceBroker);
    } else {
      feature_list_.InitAndDisableFeature(
          features::kLazyBrowserInterfaceBroker);
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Tests that kLazyBrowserInterfaceBroker controls whether the
// RenderFrameHostImpl is constructed with a BrokerHolder. When the flag is
// enabled the test also confirms that lazy initialization works correctly.
TEST_P(RenderFrameHostImplLazyBrowserInterfaceBrokerTest,
       LazyBrowserInterfaceBroker) {
  scoped_refptr<SiteInstance> instance =
      SiteInstance::Create(GetBrowserContext());
  std::unique_ptr<TestWebContents> web_contents =
      TestWebContents::Create(GetBrowserContext(), std::move(instance));
  RenderFrameHostImpl* rfh = web_contents->GetPrimaryMainFrame();
  if (GetParam()) {
    EXPECT_FALSE(rfh->has_broker_holder_for_testing());
    mojo::Remote<blink::mojom::BrowserInterfaceBroker> broker_remote;
    mojo::PendingReceiver<blink::mojom::BrowserInterfaceBroker>
        broker_receiver = broker_remote.BindNewPipeAndPassReceiver();
    rfh->BindBrowserInterfaceBrokerReceiver(std::move(broker_receiver));
    EXPECT_TRUE(rfh->has_broker_holder_for_testing());
  } else {
    EXPECT_TRUE(rfh->has_broker_holder_for_testing());
  }
}

INSTANTIATE_TEST_SUITE_P(All,
                         RenderFrameHostImplLazyBrowserInterfaceBrokerTest,
                         testing::Bool());

INSTANTIATE_TEST_SUITE_P(
    All,
    RenderFrameHostImplThirdPartyStorageTest,
    /*third_party_storage_partitioning_enabled*/ testing::Bool());

TEST_P(RenderFrameHostImplThirdPartyStorageTest,
       ChildFramePartitionedByThirdPartyStorageKey) {
  GURL initial_url = GURL("https://initial.example.test/");

  NavigationSimulator::CreateRendererInitiated(initial_url, main_rfh())
      ->Commit();

  // Create a child frame and check that it has the correct storage key.
  auto* child_frame = static_cast<TestRenderFrameHost*>(
      content::RenderFrameHostTester::For(main_test_rfh())
          ->AppendChild("child"));

  GURL child_url = GURL("https://exampleChildSite.com");
  child_frame = static_cast<TestRenderFrameHost*>(
      NavigationSimulator::NavigateAndCommitFromDocument(child_url,
                                                         child_frame));

  // Top level storage key should not change if third party partitioning is on
  // or off
  EXPECT_EQ(
      blink::StorageKey::CreateFirstParty(url::Origin::Create(initial_url)),
      main_test_rfh()->GetStorageKey());

  if (ThirdPartyStoragePartitioningEnabled()) {
    // child frame storage key should contain child_origin + top_level_origin if
    // third party partitioning is on.
    EXPECT_EQ(blink::StorageKey::Create(
                  url::Origin::Create(child_url),
                  net::SchemefulSite(url::Origin::Create(initial_url)),
                  blink::mojom::AncestorChainBit::kCrossSite),
              child_frame->GetStorageKey());
  } else {
    // child frame storage key should only be partitioned by child origin if
    // third party partitioning is off.
    EXPECT_EQ(
        blink::StorageKey::CreateFirstParty(url::Origin::Create(child_url)),
        child_frame->GetStorageKey());
  }
}

namespace {

class MockWebContentsDelegate : public WebContentsDelegate {
 public:
  MOCK_METHOD(void, CloseContents, (WebContents*));
  MOCK_METHOD(void,
              OnTextCopiedToClipboard,
              (RenderFrameHost*, std::u16string));
  MOCK_METHOD(WebContents*,
              OpenURLFromTab,
              (WebContents*,
               const OpenURLParams&,
               base::OnceCallback<void(NavigationHandle&)>),
              (override));
#if BUILDFLAG(IS_ANDROID)
  MOCK_METHOD(void, UpdateUserGestureCarryoverInfo, (WebContents*), (override));
#endif
};

}  // namespace

// Ensure that a close request from the renderer process is ignored if a
// navigation causes a different RenderFrameHost to commit first. See
// https://crbug.com/1406023.
TEST_F(RenderFrameHostImplTest,
       RendererInitiatedCloseIsCancelledIfPageIsntPrimary) {
  MockWebContentsDelegate delegate;
  contents()->SetDelegate(&delegate);

  RenderFrameHostImpl* rfh = main_test_rfh();
  EXPECT_CALL(delegate, CloseContents(contents())).Times(0);

  // Have the renderer request to close the page.
  rfh->ClosePage(RenderFrameHostImpl::ClosePageSource::kRenderer);

  // The close timeout should be running.
  EXPECT_TRUE(rfh->close_timeout_ && rfh->close_timeout_->IsRunning());

  // Simulate the rfh going into the back-forward cache before the close timeout
  // fires.
  rfh->lifecycle_state_ =
      RenderFrameHostImpl::LifecycleStateImpl::kInBackForwardCache;

  // Simulate the close timer firing.
  rfh->ClosePageTimeout(RenderFrameHostImpl::ClosePageSource::kRenderer);

  // The page should not close since it's no longer the primary page.
  testing::Mock::VerifyAndClearExpectations(&delegate);
}

// Ensure that a close request from the browser process cannot be ignored even
// if a navigation causes a different RenderFrameHost to commit first. See
// https://crbug.com/1406023.
TEST_F(RenderFrameHostImplTest,
       BrowserInitiatedCloseIsNotCancelledIfPageIsntPrimary) {
  MockWebContentsDelegate delegate;
  contents()->SetDelegate(&delegate);

  RenderFrameHostImpl* rfh = main_test_rfh();
  EXPECT_CALL(delegate, CloseContents(contents()));

  // Have the browser request to close the page.
  rfh->ClosePage(RenderFrameHostImpl::ClosePageSource::kBrowser);

  // The close timeout should be running.
  EXPECT_TRUE(rfh->close_timeout_ && rfh->close_timeout_->IsRunning());

  // Simulate the rfh going into the back-forward cache before the close timeout
  // fires.
  rfh->lifecycle_state_ =
      RenderFrameHostImpl::LifecycleStateImpl::kInBackForwardCache;

  // Simulate the close timer firing.
  rfh->ClosePageTimeout(RenderFrameHostImpl::ClosePageSource::kBrowser);

  // The page should close regardless of it not being primary since the browser
  // requested it.
  testing::Mock::VerifyAndClearExpectations(&delegate);
}

// A mock WebContentsObserver for listening to text copy events.
class TextCopiedEventObserver : public WebContentsObserver {
 public:
  explicit TextCopiedEventObserver(WebContents* web_contents)
      : WebContentsObserver(web_contents) {}

  MOCK_METHOD(void,
              OnTextCopiedToClipboard,
              (RenderFrameHost*, const std::u16string&),
              (override));
};

// Test that the WebContentObserver is notified when text is copied to the
// clipboard for a RenderFrameHost.
TEST_F(RenderFrameHostImplTest, OnTextCopiedToClipboard) {
  testing::StrictMock<TextCopiedEventObserver> observer(contents());
  std::u16string copied_text = u"copied_text";

  RenderFrameHostImpl* rfh = main_test_rfh();
  EXPECT_CALL(observer, OnTextCopiedToClipboard(rfh, copied_text));

  rfh->OnTextCopiedToClipboard(copied_text);
}

// Test if `LoadedWithCacheControlNoStoreHeader()` behaves
// as expected.
TEST_F(RenderFrameHostImplTest, LoadedWithCacheControlNoStoreHeader) {
  TestRenderFrameHost* rfh = main_test_rfh();
  // In the default state, `LoadedWithCacheControlNoStoreHeader()`
  // will return false.
  ASSERT_FALSE(rfh->LoadedWithCacheControlNoStoreHeader());
  // Register the `kMainResourceHasCacheControlNoStore` feature and
  // `LoadedWithCacheControlNoStoreHeader()` will return true.
  rfh->OnBackForwardCacheDisablingStickyFeatureUsed(
      blink::scheduler::WebSchedulerTrackedFeature::
          kMainResourceHasCacheControlNoStore);
  ASSERT_TRUE(rfh->LoadedWithCacheControlNoStoreHeader());
  // Simulate a same RFH navigation and the
  // `LoadedWithCacheControlNoStoreHeader()` should return false because the
  // registered feature is reset.
  NavigationSimulator::NavigateAndCommitFromDocument(GURL("http://foo"), rfh);
  ASSERT_EQ(main_test_rfh(), rfh);
  ASSERT_FALSE(main_test_rfh()->LoadedWithCacheControlNoStoreHeader());
}

class MediaStreamCaptureObserver : public WebContentsObserver {
 public:
  explicit MediaStreamCaptureObserver(WebContents* web_contents)
      : WebContentsObserver(web_contents) {}

  MOCK_METHOD(void,
              OnFrameIsCapturingMediaStreamChanged,
              (RenderFrameHost*, bool),
              (override));
};

TEST_F(RenderFrameHostImplTest, CapturedMediaStreamAddedRemoved) {
  testing::StrictMock<MediaStreamCaptureObserver> observer(contents());

  TestRenderFrameHost* main_rfh = contents()->GetPrimaryMainFrame();

  // Calling OnMediaStreamAdded for the first time will cause a notification.
  EXPECT_CALL(observer, OnFrameIsCapturingMediaStreamChanged(main_rfh, true));
  main_rfh->OnMediaStreamAdded(
      RenderFrameHostImpl::MediaStreamType::kCapturingMediaStream);

  // Calling it again will not result in a notification (verified by the
  // StrictMock).
  main_rfh->OnMediaStreamAdded(
      RenderFrameHostImpl::MediaStreamType::kCapturingMediaStream);

  // Calling OnMediaStreamRemoved to cancel out one of the OnMediaStreamAdded
  // calls. Overall, the frame is still capturing at least one media stream so
  // there is no notifications.
  main_rfh->OnMediaStreamRemoved(
      RenderFrameHostImpl::MediaStreamType::kCapturingMediaStream);

  // Cancelling the first OnMediaStreamAdded call. This changes the state of the
  // frame and thus cause a notification.
  EXPECT_CALL(observer, OnFrameIsCapturingMediaStreamChanged(main_rfh, false));
  main_rfh->OnMediaStreamRemoved(
      RenderFrameHostImpl::MediaStreamType::kCapturingMediaStream);
}

// Ensure that an invalid `ui::mojom::WindowOpenDisposition` in CreateNewWindow
// causes a bad message.
TEST_F(RenderFrameHostImplTest, CreateNewWindowInvalidDisposition) {
  mojom::CreateNewWindowParamsPtr params = mojom::CreateNewWindowParams::New();
  params->disposition = ui::mojom::WindowOpenDisposition::kUnknown;
  params->features = blink::mojom::WindowFeatures::New();

  // The bad message is reported to the process.
  EXPECT_EQ(0, process()->bad_msg_count());

  static_cast<RenderFrameHostImpl*>(main_rfh())
      ->CreateNewWindow(std::move(params), base::DoNothing());

  EXPECT_EQ(1, process()->bad_msg_count());
}

namespace {

// Exhaustive switch so adding a disposition requires updating the tests.
bool IsExpectedCreateNewWindowDisposition(
    ui::mojom::WindowOpenDisposition disposition) {
  switch (disposition) {
    case ui::mojom::WindowOpenDisposition::kNewForegroundTab:
    case ui::mojom::WindowOpenDisposition::kNewBackgroundTab:
    case ui::mojom::WindowOpenDisposition::kNewPopup:
    case ui::mojom::WindowOpenDisposition::kNewWindow:
    case ui::mojom::WindowOpenDisposition::kNewPictureInPicture:
    case ui::mojom::WindowOpenDisposition::kNewSplitView:
      return true;
    case ui::mojom::WindowOpenDisposition::kUnknown:
    case ui::mojom::WindowOpenDisposition::kCurrentTab:
    case ui::mojom::WindowOpenDisposition::kSingletonTab:
    case ui::mojom::WindowOpenDisposition::kSaveToDisk:
    case ui::mojom::WindowOpenDisposition::kOffTheRecord:
    case ui::mojom::WindowOpenDisposition::kIgnoreAction:
    case ui::mojom::WindowOpenDisposition::kSwitchToTab:
      return false;
  }
  NOTREACHED();
}

bool IsExpectedOpenURLDisposition(
    ui::mojom::WindowOpenDisposition disposition) {
  if (disposition == ui::mojom::WindowOpenDisposition::kCurrentTab ||
      disposition == ui::mojom::WindowOpenDisposition::kSaveToDisk) {
    return true;
  }
  return IsExpectedCreateNewWindowDisposition(disposition);
}

}  // namespace

TEST_F(RenderFrameHostImplTest, CreateNewWindowDispositionAllowlist) {
  for (int i = static_cast<int>(ui::mojom::WindowOpenDisposition::kMinValue);
       i <= static_cast<int>(ui::mojom::WindowOpenDisposition::kMaxValue);
       ++i) {
    const auto disposition = static_cast<ui::mojom::WindowOpenDisposition>(i);
    SCOPED_TRACE(disposition);
    mojom::CreateNewWindowParamsPtr params =
        mojom::CreateNewWindowParams::New();
    params->disposition = disposition;
    params->features = blink::mojom::WindowFeatures::New();

    base::HistogramTester histograms;
    const int initial_bad_msg_count = process()->bad_msg_count();
    const bool expected = IsExpectedCreateNewWindowDisposition(disposition);
    EXPECT_EQ(expected,
              VerifyCreateNewWindowParams(
                  *static_cast<RenderFrameHostImpl*>(main_rfh()), *params));
    EXPECT_EQ(initial_bad_msg_count + (expected ? 0 : 1),
              process()->bad_msg_count());
    histograms.ExpectBucketCount(
        "Stability.BadMessageTerminated.Content",
        bad_message::RFH_CREATE_NEW_WINDOW_INVALID_DISPOSITION,
        expected ? 0 : 1);
  }
}

TEST_F(RenderFrameHostImplTest, OpenURLDispositionAllowlist) {
  NavigateAndCommit(GURL("https://example.com/"));
  auto* rfh = static_cast<RenderFrameHostImpl*>(main_rfh());

  for (int i = static_cast<int>(ui::mojom::WindowOpenDisposition::kMinValue);
       i <= static_cast<int>(ui::mojom::WindowOpenDisposition::kMaxValue);
       ++i) {
    const auto disposition = static_cast<ui::mojom::WindowOpenDisposition>(i);
    SCOPED_TRACE(disposition);
    auto params = blink::mojom::OpenURLParams::New();
    params->url = GURL("https://example.com/next");
    params->initiator_origin = rfh->GetLastCommittedOrigin();
    params->initiator_frame_token = rfh->GetFrameToken();
    params->disposition = disposition;

    GURL validated_url;
    scoped_refptr<network::SharedURLLoaderFactory> blob_url_loader_factory;
    base::HistogramTester histograms;
    const int initial_bad_msg_count = process()->bad_msg_count();
    const bool expected = IsExpectedOpenURLDisposition(disposition);
    EXPECT_EQ(expected,
              VerifyOpenURLParams(rfh, rfh->GetProcess(), params,
                                  &validated_url, &blob_url_loader_factory));
    EXPECT_EQ(initial_bad_msg_count + (expected ? 0 : 1),
              process()->bad_msg_count());
    histograms.ExpectBucketCount("Stability.BadMessageTerminated.Content",
                                 bad_message::RFH_OPEN_URL_INVALID_DISPOSITION,
                                 expected ? 0 : 1);
  }
}

class RenderFrameHostImplWindowOpenSplitTabTest
    : public RenderFrameHostImplTest,
      public testing::WithParamInterface<bool> {
 public:
  RenderFrameHostImplWindowOpenSplitTabTest() {
    feature_list_.InitWithFeatureState(blink::features::kWindowOpenSplitTab,
                                       IsSplitTabEnabled());
  }

  bool IsSplitTabEnabled() const { return GetParam(); }

  // Returns the result of VerifyCreateNewWindowParams() for a window.open()
  // request with `features`, and expects a bad message if the result is false.
  bool VerifyFeatures(blink::mojom::WindowFeaturesPtr features) {
    mojom::CreateNewWindowParamsPtr params =
        mojom::CreateNewWindowParams::New();
    params->disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    params->features = std::move(features);

    base::HistogramTester histograms;
    const int initial_bad_msg_count = process()->bad_msg_count();
    const bool result = VerifyCreateNewWindowParams(
        *static_cast<RenderFrameHostImpl*>(main_rfh()), *params);
    EXPECT_EQ(initial_bad_msg_count + (result ? 0 : 1),
              process()->bad_msg_count());
    histograms.ExpectBucketCount(
        "Stability.BadMessageTerminated.Content",
        bad_message::RFH_CREATE_NEW_WINDOW_INVALID_SPLIT_TAB_FEATURES,
        result ? 0 : 1);
    return result;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         RenderFrameHostImplWindowOpenSplitTabTest,
                         testing::Bool());

TEST_P(RenderFrameHostImplWindowOpenSplitTabTest, NoSplit) {
  EXPECT_TRUE(VerifyFeatures(blink::mojom::WindowFeatures::New()));
}

TEST_P(RenderFrameHostImplWindowOpenSplitTabTest, Split) {
  auto features = blink::mojom::WindowFeatures::New();
  features->is_split = true;
  features->split_position = blink::mojom::SplitTabPosition::kLeft;
  features->split_size = 30;
  // Split features are only allowed when the feature is enabled.
  EXPECT_EQ(IsSplitTabEnabled(), VerifyFeatures(std::move(features)));
}

TEST_P(RenderFrameHostImplWindowOpenSplitTabTest, PositionWithoutSplit) {
  auto features = blink::mojom::WindowFeatures::New();
  features->split_position = blink::mojom::SplitTabPosition::kLeft;
  EXPECT_FALSE(VerifyFeatures(std::move(features)));
}

TEST_P(RenderFrameHostImplWindowOpenSplitTabTest, SizeWithoutSplit) {
  auto features = blink::mojom::WindowFeatures::New();
  features->split_size = 30;
  EXPECT_FALSE(VerifyFeatures(std::move(features)));
}

TEST_P(RenderFrameHostImplWindowOpenSplitTabTest, SizeTooSmall) {
  auto features = blink::mojom::WindowFeatures::New();
  features->is_split = true;
  features->split_size = 0;
  EXPECT_FALSE(VerifyFeatures(std::move(features)));
}

TEST_P(RenderFrameHostImplWindowOpenSplitTabTest, SizeTooLarge) {
  auto features = blink::mojom::WindowFeatures::New();
  features->is_split = true;
  features->split_size = 100;
  EXPECT_FALSE(VerifyFeatures(std::move(features)));
}

class RenderFrameHostImplWindowOpenAlwaysOnTopTest
    : public RenderFrameHostImplTest,
      public testing::WithParamInterface<bool> {
 public:
  RenderFrameHostImplWindowOpenAlwaysOnTopTest() {
    feature_list_.InitWithFeatureState(blink::features::kWindowOpenAlwaysOnTop,
                                       IsAlwaysOnTopEnabled());
  }

  bool IsAlwaysOnTopEnabled() const { return GetParam(); }

  bool VerifyFeatures(blink::mojom::WindowFeaturesPtr features) {
    mojom::CreateNewWindowParamsPtr params =
        mojom::CreateNewWindowParams::New();
    params->disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
    params->features = std::move(features);

    base::HistogramTester histograms;
    const int initial_bad_msg_count = process()->bad_msg_count();
    const bool result = VerifyCreateNewWindowParams(
        *static_cast<RenderFrameHostImpl*>(main_rfh()), *params);
    EXPECT_EQ(initial_bad_msg_count + (result ? 0 : 1),
              process()->bad_msg_count());
    histograms.ExpectBucketCount(
        "Stability.BadMessageTerminated.Content",
        bad_message::RFH_CREATE_NEW_WINDOW_INVALID_ALWAYS_ON_TOP,
        result ? 0 : 1);
    return result;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         RenderFrameHostImplWindowOpenAlwaysOnTopTest,
                         testing::Bool());

TEST_P(RenderFrameHostImplWindowOpenAlwaysOnTopTest, DefaultFeatures) {
  EXPECT_TRUE(VerifyFeatures(blink::mojom::WindowFeatures::New()));
}

TEST_P(RenderFrameHostImplWindowOpenAlwaysOnTopTest, AlwaysOnTop) {
  auto features = blink::mojom::WindowFeatures::New();
  features->always_on_top = true;
  EXPECT_EQ(IsAlwaysOnTopEnabled(), VerifyFeatures(std::move(features)));
}

// Ensure that attempting to create a DedicatedWorkerHostFactory from a PDF
// process causes a bad message.
TEST_F(RenderFrameHostImplTest, DedicatedWorkerBlockedForPdfProcess) {
  UrlInfo url_info(
      UrlInfoInit(GURL("https://foo.com/document.pdf"))
          .WithEmbedderIsolationInfo(EmbedderIsolationInfo::CreateForPdf()));
  scoped_refptr<SiteInstanceImpl> pdf_instance =
      SiteInstanceImpl::CreateForUrlInfo(GetBrowserContext(), url_info,
                                         /*is_guest=*/false,
                                         /*is_fenced=*/false,
                                         /*is_fixed_storage_partition=*/false);
  std::unique_ptr<TestWebContents> pdf_web_contents =
      TestWebContents::Create(GetBrowserContext(), pdf_instance);
  TestRenderFrameHost* pdf_rfh = pdf_web_contents->GetPrimaryMainFrame();

  EXPECT_EQ(0, pdf_rfh->GetProcess()->bad_msg_count());

  base::HistogramTester histograms;
  mojo::Remote<blink::mojom::DedicatedWorkerHostFactory> factory;
  pdf_rfh->CreateDedicatedWorkerHostFactory(
      factory.BindNewPipeAndPassReceiver());

  EXPECT_EQ(1, pdf_rfh->GetProcess()->bad_msg_count());
  histograms.ExpectUniqueSample(
      "Stability.BadMessageTerminated.Content",
      bad_message::RFH_DEDICATED_WORKER_HOST_FACTORY_PDF_PROCESS_BLOCKED, 1);
}

// Verifies that binding DigitalIdentityRequest is allowed for standard non-PDF
// frames and blocked for both PDF SiteInstances and PDF renderer processes.
TEST_F(RenderFrameHostImplTest, DigitalIdentityRequestBlockedForPdf) {
  auto expect_blocked = [](TestRenderFrameHost* rfh,
                           bad_message::BadMessageReason expected_reason) {
    const int initial_bad_msg_count = rfh->GetProcess()->bad_msg_count();
    base::HistogramTester histograms;
    mojo::Remote<blink::mojom::DigitalIdentityRequest> blocked_request;
    rfh->BindDigitalIdentityRequestReceiver(
        blocked_request.BindNewPipeAndPassReceiver());
    blocked_request.FlushForTesting();
    EXPECT_FALSE(blocked_request.is_connected());
    EXPECT_EQ(initial_bad_msg_count + 1, rfh->GetProcess()->bad_msg_count());
    histograms.ExpectUniqueSample("Stability.BadMessageTerminated.Content",
                                  expected_reason, 1);
  };

  // Positive control: a standard non-PDF HTTPS frame can bind.
  NavigationSimulator::NavigateAndCommitFromBrowser(
      contents(), GURL("https://foo.com/page.html"));
  {
    mojo::Remote<blink::mojom::DigitalIdentityRequest> allowed_request;
    main_test_rfh()->BindDigitalIdentityRequestReceiver(
        allowed_request.BindNewPipeAndPassReceiver());
    allowed_request.FlushForTesting();
    EXPECT_EQ(0, main_test_rfh()->GetProcess()->bad_msg_count());
    EXPECT_TRUE(allowed_request.is_connected());
  }

  // Case 1: a frame in a PDF SiteInstance is rejected.
  UrlInfo pdf_url_info(
      UrlInfoInit(GURL("https://foo.com/document.pdf"))
          .WithEmbedderIsolationInfo(EmbedderIsolationInfo::CreateForPdf()));
  scoped_refptr<SiteInstanceImpl> pdf_instance =
      SiteInstanceImpl::CreateForUrlInfo(GetBrowserContext(), pdf_url_info,
                                         /*is_guest=*/false,
                                         /*is_fenced=*/false,
                                         /*is_fixed_storage_partition=*/false);
  std::unique_ptr<TestWebContents> pdf_web_contents =
      TestWebContents::Create(GetBrowserContext(), pdf_instance);
  expect_blocked(pdf_web_contents->GetPrimaryMainFrame(),
                 bad_message::RFH_DIGITAL_IDENTITY_REQUEST_PDF_PROCESS_BLOCKED);

  // Case 2: a non-PDF SiteInstance frame sharing a PDF renderer process is
  // rejected.
  main_test_rfh()->GetProcess()->SetIsPdf(true);
  expect_blocked(main_test_rfh(),
                 bad_message::RFH_DIGITAL_IDENTITY_REQUEST_PDF_PROCESS_BLOCKED);
}

class RenderFrameHostImplCookieChangeListenerTest
    : public RenderFrameHostImplTest,
      public testing::WithParamInterface<bool> {
 public:
  RenderFrameHostImplCookieChangeListenerTest() {
    if (GetParam()) {
      feature_list_.InitAndEnableFeature(
          features::kBackForwardCacheCCNSIgnoreUnchangedCookies);
    } else {
      feature_list_.InitAndDisableFeature(
          features::kBackForwardCacheCCNSIgnoreUnchangedCookies);
    }
  }

 protected:
  bool IsBackForwardCacheCCNSIgnoreUnchangedCookiesEnabled() {
    return GetParam();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         RenderFrameHostImplCookieChangeListenerTest,
                         testing::Bool());

// Tests the behavior of the `RenderFrameHostImpl::CookieChangeListener`.
TEST_P(RenderFrameHostImplCookieChangeListenerTest, CookieChangeListener) {
  StoragePartition* partition = main_rfh()->GetStoragePartition();
  GURL url("https://example.com");
  std::unique_ptr<RenderFrameHostImpl::CookieChangeListener> listener =
      std::make_unique<RenderFrameHostImpl::CookieChangeListener>(partition,
                                                                  url);
  std::unique_ptr<net::CanonicalCookie> cookie_ignored =
      net::CanonicalCookie::CreateForTesting(url, "a=1", base::Time::Now(),
                                             net::CookieSourceType::kHTTP);
  ASSERT_TRUE(cookie_ignored);
  std::unique_ptr<net::CanonicalCookie> cookie_overwrite =
      net::CanonicalCookie::CreateForTesting(url, "a=2", base::Time::Now(),
                                             net::CookieSourceType::kHTTP);
  ASSERT_TRUE(cookie_overwrite);
  std::unique_ptr<net::CanonicalCookie> cookie_overwrite_no_change =
      net::CanonicalCookie::CreateForTesting(url, "a=2", base::Time::Now(),
                                             net::CookieSourceType::kHTTP);
  ASSERT_TRUE(cookie_overwrite_no_change);

  // Initially the count is 0.
  listener->AddNavigationCookieToIgnoreForTesting(*cookie_ignored);
  EXPECT_EQ(0, listener->cookie_change_info().cookie_modification_count);

  // The counter doesn't change if the cookie change is ignored.
  {
    listener->OnCookieChangeForTesting(
        net::CookieChangeInfo(*cookie_ignored, net::CookieAccessResult(),
                              net::CookieChangeCause::INSERTED));
    EXPECT_EQ(0, listener->cookie_change_info().cookie_modification_count);
  }

  // The counter increments if the ignored cookie gets changed for another time.
  {
    listener->OnCookieChangeForTesting(
        net::CookieChangeInfo(*cookie_ignored, net::CookieAccessResult(),
                              net::CookieChangeCause::INSERTED));
    EXPECT_EQ(1, listener->cookie_change_info().cookie_modification_count);
  }

  // The counter increments if there is a new cookie value set.
  {
    listener->OnCookieChangeForTesting(
        net::CookieChangeInfo(*cookie_overwrite, net::CookieAccessResult(),
                              net::CookieChangeCause::INSERTED));
    EXPECT_EQ(2, listener->cookie_change_info().cookie_modification_count);
  }

  // The counter increments if there is a cookie modification without value
  // change and the `kBackForwardCacheCCNSIgnoreUnchangedCookies` is enabled.
  {
    net::CookieChangeInfo change_info(
        *cookie_overwrite_no_change, net::CookieAccessResult(),
        net::CookieChangeCause::INSERTED_NO_CHANGE_OVERWRITE);
    listener->OnCookieChangeForTesting(change_info);
    EXPECT_EQ(IsBackForwardCacheCCNSIgnoreUnchangedCookiesEnabled() ? 2 : 3,
              listener->cookie_change_info().cookie_modification_count);
  }

  {
    net::CookieChangeInfo change_info(
        *cookie_overwrite_no_change, net::CookieAccessResult(),
        net::CookieChangeCause::INSERTED_NO_VALUE_CHANGE_OVERWRITE);
    listener->OnCookieChangeForTesting(change_info);
    EXPECT_EQ(IsBackForwardCacheCCNSIgnoreUnchangedCookiesEnabled() ? 2 : 4,
              listener->cookie_change_info().cookie_modification_count);
  }
}

// Fixture for tests over the MIME-handler frame topology (embedder ->
// extension OOPIF -> grandchild) through
// `MimeHandlerOverrideContentBrowserClient`. Centralizes the scheme
// registration, the ContentBrowserClient swap, and the canonical
// embedder/extension/grandchild frame-tree helpers.
class RenderFrameHostImplMimeHandlerTest : public RenderFrameHostImplTest {
 public:
  RenderFrameHostImplMimeHandlerTest() {
    feature_list_.InitAndEnableFeature(
        net::features::kThirdPartyStoragePartitioning);
    url::AddStandardScheme("chrome-extension", url::SCHEME_WITH_HOST);
    url::AddSecureScheme("chrome-extension");
    previous_client_ = SetBrowserClientForTesting(&modified_client_);
  }

  ~RenderFrameHostImplMimeHandlerTest() override {
    SetBrowserClientForTesting(previous_client_);
  }

  void TearDown() override {
    // Drop the raw_ptr to the extension frame before
    // `RenderFrameHostImplTest::TearDown` destroys the WebContents and its
    // RFHs, otherwise the dangling-pointer detector trips.
    modified_client_.SetEffectiveTopFrame(nullptr);
    RenderFrameHostImplTest::TearDown();
  }

 protected:
  // Commits the main frame at the embedder URL and returns it.
  TestRenderFrameHost* CommitEmbedder(const GURL& embedder_url) {
    NavigationSimulator::CreateRendererInitiated(embedder_url, main_rfh())
        ->Commit();
    return main_test_rfh();
  }

  // Appends a child of `parent` and (optionally) commits a navigation to
  // `url`. When `url` is empty, returns the still-uncommitted child.
  TestRenderFrameHost* AppendAndMaybeCommit(TestRenderFrameHost* parent,
                                            std::string_view name,
                                            const GURL& url) {
    auto* child = static_cast<TestRenderFrameHost*>(
        content::RenderFrameHostTester::For(parent)->AppendChild(
            std::string(name)));
    if (url.is_empty()) {
      return child;
    }
    return static_cast<TestRenderFrameHost*>(
        NavigationSimulator::NavigateAndCommitFromDocument(url, child));
  }

  // main(embedder) → extension(extension_url) → grandchild(grandchild_url).
  struct Subtree {
    raw_ptr<TestRenderFrameHost> main_frame;
    raw_ptr<TestRenderFrameHost> extension_frame;
    raw_ptr<TestRenderFrameHost> grandchild_frame;
  };
  Subtree BuildEmbedderExtensionGrandchild(const GURL& embedder_url,
                                           const GURL& extension_url,
                                           const GURL& grandchild_url) {
    Subtree tree;
    tree.main_frame = CommitEmbedder(embedder_url);
    tree.extension_frame =
        AppendAndMaybeCommit(tree.main_frame, "extension", extension_url);
    tree.grandchild_frame = AppendAndMaybeCommit(tree.extension_frame,
                                                 "grandchild", grandchild_url);
    return tree;
  }

  MimeHandlerOverrideContentBrowserClient modified_client_;

 private:
  base::test::ScopedFeatureList feature_list_;
  url::ScopedSchemeRegistryForTests scoped_registry_;
  raw_ptr<ContentBrowserClient> previous_client_ = nullptr;
};

namespace {
constexpr char kEmbedderUrl[] = "https://embedder.com/doc.pdf";
constexpr char kExtensionUrl[] = "chrome-extension://abc123/viewer.html";
constexpr char kGrandchildUrl[] = "https://child-content.com/page.html";
}  // namespace

// Override active: the descendant's StorageKey uses the extension as
// top_level_site, not the embedder. The extension frame itself stays
// first-party (handled by `ShouldUseFirstPartyStorageKey`), and the
// main frame is unaffected.
TEST_F(RenderFrameHostImplMimeHandlerTest, StorageKeyMimeHandlerTruncation) {
  Subtree tree = BuildEmbedderExtensionGrandchild(
      GURL(kEmbedderUrl), GURL(kExtensionUrl), GURL(kGrandchildUrl));
  modified_client_.SetEffectiveTopFrame(tree.extension_frame);

  const net::SchemefulSite embedder_site(
      url::Origin::Create(GURL(kEmbedderUrl)));
  const net::SchemefulSite extension_site(
      url::Origin::Create(GURL(kExtensionUrl)));

  blink::StorageKey main_key = tree.main_frame->CalculateStorageKey(
      tree.main_frame->GetLastCommittedOrigin(), /*nonce=*/nullptr);
  EXPECT_EQ(embedder_site, main_key.top_level_site());
  EXPECT_EQ(blink::mojom::AncestorChainBit::kSameSite,
            main_key.ancestor_chain_bit());

  blink::StorageKey extension_key = tree.extension_frame->CalculateStorageKey(
      tree.extension_frame->GetLastCommittedOrigin(), /*nonce=*/nullptr);
  EXPECT_EQ(extension_site, extension_key.top_level_site());
  EXPECT_EQ(blink::mojom::AncestorChainBit::kSameSite,
            extension_key.ancestor_chain_bit());

  blink::StorageKey grandchild_key = tree.grandchild_frame->CalculateStorageKey(
      tree.grandchild_frame->GetLastCommittedOrigin(), /*nonce=*/nullptr);
  EXPECT_EQ(extension_site, grandchild_key.top_level_site());
  EXPECT_EQ(blink::mojom::AncestorChainBit::kCrossSite,
            grandchild_key.ancestor_chain_bit());
}

// No override: descendant's StorageKey falls through to the embedder.
TEST_F(RenderFrameHostImplMimeHandlerTest, StorageKeyNoMimeHandlerTruncation) {
  Subtree tree = BuildEmbedderExtensionGrandchild(
      GURL(kEmbedderUrl), GURL(kExtensionUrl), GURL(kGrandchildUrl));

  blink::StorageKey storage_key = tree.grandchild_frame->CalculateStorageKey(
      tree.grandchild_frame->GetLastCommittedOrigin(), /*nonce=*/nullptr);

  EXPECT_EQ(net::SchemefulSite(url::Origin::Create(GURL(kEmbedderUrl))),
            storage_key.top_level_site());
  EXPECT_EQ(blink::mojom::AncestorChainBit::kCrossSite,
            storage_key.ancestor_chain_bit());
}

// Override active: descendant's IsolationInfo uses the extension as
// top_frame_origin.
TEST_F(RenderFrameHostImplMimeHandlerTest,
       IsolationInfoMimeHandlerChildFrameOverride) {
  Subtree tree = BuildEmbedderExtensionGrandchild(GURL(kEmbedderUrl),
                                                  GURL(kExtensionUrl), GURL());
  // Set the override before the grandchild navigates so its commit-time
  // IsolationInfo sees the extension as effective top.
  modified_client_.SetEffectiveTopFrame(tree.extension_frame);
  tree.grandchild_frame = AppendAndMaybeCommit(
      tree.extension_frame, "grandchild", GURL(kGrandchildUrl));

  EXPECT_EQ(url::Origin::Create(GURL(kExtensionUrl)),
            tree.grandchild_frame->GetIsolationInfoForSubresources()
                .top_frame_origin());
}

// No override: descendant's IsolationInfo falls through to the embedder.
TEST_F(RenderFrameHostImplMimeHandlerTest,
       IsolationInfoNoMimeHandlerChildFrameOverride) {
  Subtree tree = BuildEmbedderExtensionGrandchild(
      GURL(kEmbedderUrl), GURL(kExtensionUrl), GURL(kGrandchildUrl));

  EXPECT_EQ(url::Origin::Create(GURL(kEmbedderUrl)),
            tree.grandchild_frame->GetIsolationInfoForSubresources()
                .top_frame_origin());
}

// During the extension frame's own navigation,
// `GetEffectiveTopFrameForPartitioning()` matches by frame tree node id (set
// before the navigation commits), so the override fires with
// `effective_top == this` while `GetLastCommittedOrigin()` still returns the
// initial about:blank inherited from the embedder. The override must use the
// pending `frame_origin` instead.
TEST_F(RenderFrameHostImplMimeHandlerTest,
       IsolationInfoMimeHandlerSelfFramePendingCommit) {
  TestRenderFrameHost* embedder = CommitEmbedder(GURL(kEmbedderUrl));
  TestRenderFrameHost* extension_frame =
      AppendAndMaybeCommit(embedder, "extension", GURL());
  modified_client_.SetEffectiveTopFrame(extension_frame);

  url::Origin extension_origin = url::Origin::Create(GURL(kExtensionUrl));
  net::IsolationInfo info =
      extension_frame->ComputeIsolationInfoForSubresourcesForPendingCommit(
          extension_origin, /*is_credentialless=*/false);

  EXPECT_EQ(extension_origin, info.top_frame_origin());
}

// `DidNavigate` replicates the secure-context-root bit from the committing
// NavigationRequest's commit_params. The extension frame commits at a
// chrome-extension URL, so its `IsSecureContextRoot()` override fires and
// the replicated bit is true; the embedder (non-extension URL) stays false.
TEST_F(RenderFrameHostImplMimeHandlerTest,
       DidNavigateReplicatesSecureContextRootFromCommitParams) {
  TestRenderFrameHost* embedder = CommitEmbedder(GURL(kEmbedderUrl));
  TestRenderFrameHost* extension_frame =
      AppendAndMaybeCommit(embedder, "extension", GURL(kExtensionUrl));

  EXPECT_TRUE(extension_frame->frame_tree_node()
                  ->current_replication_state()
                  .is_secure_context_root);
  EXPECT_FALSE(embedder->frame_tree_node()
                   ->current_replication_state()
                   .is_secure_context_root);
}

// A freshly-appended child that has not committed any navigation is not a
// secure-context root: the bit defaults to false and the dropped
// new-frame-origin path leaves it untouched.
TEST_F(RenderFrameHostImplMimeHandlerTest, NewFrameIsNotSecureContextRoot) {
  TestRenderFrameHost* embedder = CommitEmbedder(GURL(kEmbedderUrl));
  TestRenderFrameHost* child = AppendAndMaybeCommit(embedder, "child", GURL());

  EXPECT_FALSE(child->frame_tree_node()
                   ->current_replication_state()
                   .is_secure_context_root);
}

// A same-document navigation (e.g. a fragment change) reuses the committed
// document, so the frame's secure-context-root status cannot change. The
// synchronous-commit NavigationRequest carries the default
// `is_secure_context_root=false`, so `DidNavigate` must not clobber the bit
// the cross-document commit established for the extension frame.
TEST_F(RenderFrameHostImplMimeHandlerTest,
       SameDocumentNavigationPreservesSecureContextRoot) {
  TestRenderFrameHost* embedder = CommitEmbedder(GURL(kEmbedderUrl));
  TestRenderFrameHost* extension_frame =
      AppendAndMaybeCommit(embedder, "extension", GURL(kExtensionUrl));
  ASSERT_TRUE(extension_frame->frame_tree_node()
                  ->current_replication_state()
                  .is_secure_context_root);

  // Fragment navigation within the extension document.
  NavigationSimulator::CreateRendererInitiated(
      GURL(std::string(kExtensionUrl) + "#frag"), extension_frame)
      ->CommitSameDocument();

  EXPECT_TRUE(extension_frame->frame_tree_node()
                  ->current_replication_state()
                  .is_secure_context_root);
}

// A throttle can block the response after the commit-time policies were
// computed, and the frame then commits an error page instead. The error page is
// not the chrome-extension document the secure-context-root answer was
// computed for, so it is expected not to become a secure-context root.
TEST_F(RenderFrameHostImplMimeHandlerTest,
       BlockedResponseErrorPageIsNotSecureContextRoot) {
  TestRenderFrameHost* embedder = CommitEmbedder(GURL(kEmbedderUrl));
  TestRenderFrameHost* child = AppendAndMaybeCommit(embedder, "child", GURL());

  auto navigation =
      NavigationSimulator::CreateRendererInitiated(GURL(kExtensionUrl), child);
  navigation->Start();
  auto& registry = navigation->GetNavigationThrottleRegistry();
  auto throttle = std::make_unique<TestNavigationThrottle>(registry);
  throttle->SetResponse(TestNavigationThrottle::WILL_PROCESS_RESPONSE,
                        TestNavigationThrottle::SYNCHRONOUS,
                        NavigationThrottle::BLOCK_RESPONSE);
  registry.AddThrottle(std::move(throttle));
  navigation->ReadyToCommit();
  ASSERT_EQ(NavigationThrottle::BLOCK_RESPONSE,
            navigation->GetLastThrottleCheckResult());
  navigation->CommitErrorPage();

  EXPECT_FALSE(
      static_cast<RenderFrameHostImpl*>(navigation->GetFinalRenderFrameHost())
          ->frame_tree_node()
          ->current_replication_state()
          .is_secure_context_root);
}

// `FrameTreeNode::AreAncestorsSecure()` must consult the commit-time replicated
// `is_secure_context_root` bit rather than re-querying
// `ContentBrowserClient::IsSecureContextRoot()` with the current URL, so that
// same-document navigations cannot cause browser/renderer divergence.
TEST_F(RenderFrameHostImplMimeHandlerTest,
       AreAncestorsSecureUsesCommitTimeSecureContextRoot) {
  constexpr char kHttpEmbedderUrl[] = "http://embedder.com/doc.pdf";
  modified_client_.SetSecureContextRootUrl(GURL(kExtensionUrl));
  Subtree tree = BuildEmbedderExtensionGrandchild(
      GURL(kHttpEmbedderUrl), GURL(kExtensionUrl), GURL(kGrandchildUrl));
  ASSERT_TRUE(tree.extension_frame->frame_tree_node()
                  ->current_replication_state()
                  .is_secure_context_root);
  EXPECT_TRUE(tree.grandchild_frame->frame_tree_node()->AreAncestorsSecure());

  // Same-document navigation changes `GetLastCommittedURL()` so a live
  // `IsSecureContextRoot()` query returns false, while the commit-time
  // replicated bit stays true.
  NavigationSimulator::CreateRendererInitiated(
      GURL(std::string(kExtensionUrl) + "#frag"), tree.extension_frame)
      ->CommitSameDocument();
  ASSERT_TRUE(tree.extension_frame->frame_tree_node()
                  ->current_replication_state()
                  .is_secure_context_root);
  EXPECT_TRUE(tree.grandchild_frame->frame_tree_node()->AreAncestorsSecure());
}

// A secure-context root with an untrustworthy origin must still make
// `AreAncestorsSecure()` return false for its descendants.
TEST_F(RenderFrameHostImplMimeHandlerTest,
       UntrustworthySecureContextRootAncestorsNotSecure) {
  constexpr char kHttpRootUrl[] = "http://root.example/page.html";
  modified_client_.SetSecureContextRootUrl(GURL(kHttpRootUrl));
  TestRenderFrameHost* root = CommitEmbedder(GURL(kHttpRootUrl));
  TestRenderFrameHost* child =
      AppendAndMaybeCommit(root, "child", GURL(kGrandchildUrl));
  ASSERT_TRUE(root->frame_tree_node()
                  ->current_replication_state()
                  .is_secure_context_root);
  EXPECT_FALSE(child->frame_tree_node()->AreAncestorsSecure());
}

// Turns on the DBSC JS API, so that each commit computes
// `can_use_device_bound_session_js_api`.
class RenderFrameHostImplDeviceBoundSessionJsApiTest
    : public RenderFrameHostImplTest {
 protected:
  // Commits `navigation` and returns the new document's value. Checks that
  // the renderer got the same value in the commit params.
  bool CommitAndCheck(std::unique_ptr<NavigationSimulator> navigation) {
    navigation->ReadyToCommit();
    const bool sent = NavigationRequest::From(navigation->GetNavigationHandle())
                          ->commit_params()
                          .can_use_device_bound_session_js_api;
    navigation->Commit();
    auto* rfh = static_cast<RenderFrameHostImpl*>(
        navigation->GetFinalRenderFrameHost());
    EXPECT_EQ(sent, rfh->CanUseDeviceBoundSessionJsApi());
    return sent;
  }

  // Commits https://a.test/ in the main frame and returns a new child of it.
  TestRenderFrameHost* AddChildToHttpsPage(bool credentialless) {
    NavigationSimulator::NavigateAndCommitFromBrowser(contents(),
                                                      GURL("https://a.test/"));
    return credentialless ? main_test_rfh()->AppendCredentiallessChild("child")
                          : main_test_rfh()->AppendChild("child");
  }

 private:
  base::test::ScopedFeatureList feature_list_{
      features::kDeviceBoundSessionJsApi};
};

TEST_F(RenderFrameHostImplDeviceBoundSessionJsApiTest,
       TopLevelHttpsDocumentCanUse) {
  EXPECT_TRUE(CommitAndCheck(NavigationSimulator::CreateBrowserInitiated(
      GURL("https://a.test/"), contents())));
}

TEST_F(RenderFrameHostImplDeviceBoundSessionJsApiTest, SameSiteIframeCanUse) {
  TestRenderFrameHost* child = AddChildToHttpsPage(/*credentialless=*/false);
  EXPECT_TRUE(CommitAndCheck(NavigationSimulator::CreateRendererInitiated(
      GURL("https://sub.a.test/"), child)));
}

TEST_F(RenderFrameHostImplDeviceBoundSessionJsApiTest,
       CrossSiteIframeCannotUse) {
  TestRenderFrameHost* child = AddChildToHttpsPage(/*credentialless=*/false);
  EXPECT_FALSE(CommitAndCheck(NavigationSimulator::CreateRendererInitiated(
      GURL("https://b.test/"), child)));
}

TEST_F(RenderFrameHostImplDeviceBoundSessionJsApiTest,
       CredentiallessIframeCannotUse) {
  TestRenderFrameHost* child = AddChildToHttpsPage(/*credentialless=*/true);
  EXPECT_FALSE(CommitAndCheck(NavigationSimulator::CreateRendererInitiated(
      GURL("https://a.test/"), child)));
}

TEST_F(RenderFrameHostImplDeviceBoundSessionJsApiTest, OpaqueOriginCannotUse) {
  EXPECT_FALSE(CommitAndCheck(NavigationSimulator::CreateBrowserInitiated(
      GURL("data:text/html,opaque"), contents())));
}

TEST_F(RenderFrameHostImplDeviceBoundSessionJsApiTest, HttpDocumentCannotUse) {
  EXPECT_FALSE(CommitAndCheck(NavigationSimulator::CreateBrowserInitiated(
      GURL("http://a.test/"), contents())));
}

// A same-document navigation keeps the document, so it keeps the value.
TEST_F(RenderFrameHostImplDeviceBoundSessionJsApiTest,
       SameDocumentNavigationKeepsValue) {
  ASSERT_TRUE(CommitAndCheck(NavigationSimulator::CreateBrowserInitiated(
      GURL("https://a.test/"), contents())));
  NavigationSimulator::CreateRendererInitiated(GURL("https://a.test/#frag"),
                                               main_test_rfh())
      ->CommitSameDocument();
  EXPECT_TRUE(main_test_rfh()->CanUseDeviceBoundSessionJsApi());
}

TEST_F(RenderFrameHostImplTest,
       CannotUseDeviceBoundSessionJsApiWhenFeatureOff) {
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(),
                                                    GURL("https://a.test/"));
  EXPECT_FALSE(main_test_rfh()->CanUseDeviceBoundSessionJsApi());
}

TEST_F(RenderFrameHostImplTest, NotificationServiceBlockedForPdf) {
  UrlInfo url_info(
      UrlInfoInit(GURL("https://foo.com/document.pdf"))
          .WithEmbedderIsolationInfo(EmbedderIsolationInfo::CreateForPdf()));
  scoped_refptr<SiteInstanceImpl> pdf_instance =
      SiteInstanceImpl::CreateForUrlInfo(GetBrowserContext(), url_info,
                                         /*is_guest=*/false,
                                         /*is_fenced=*/false,
                                         /*is_fixed_storage_partition=*/false);
  std::unique_ptr<TestWebContents> pdf_web_contents =
      TestWebContents::Create(GetBrowserContext(), pdf_instance);
  TestRenderFrameHost* pdf_rfh = pdf_web_contents->GetPrimaryMainFrame();

  mojo::FakeMessageDispatchContext fake_dispatch_context;
  mojo::test::BadMessageObserver bad_message_observer;
  mojo::Remote<blink::mojom::NotificationService> service;
  pdf_rfh->CreateNotificationService(service.BindNewPipeAndPassReceiver());

  EXPECT_EQ("PDF renderers may not bind blink.mojom.NotificationService",
            bad_message_observer.WaitForBadMessage());
}

TEST_F(RenderFrameHostImplTest, TrustTokenQueryAnswererBlockedForPdf) {
  const GURL kUrl("https://foo.com/document.pdf");
  mojo::FakeMessageDispatchContext fake_dispatch_context;
  mojo::test::BadMessageObserver bad_message_observer;

  // Verify that a standard non-PDF frame with a potentially trustworthy HTTPS
  // origin can bind TrustTokenQueryAnswerer without reporting a bad message.
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), kUrl);
  ASSERT_FALSE(main_test_rfh()->GetSiteInstance()->IsPdf());
  mojo::Remote<network::mojom::TrustTokenQueryAnswerer> allowed_answerer;
  main_test_rfh()->BindTrustTokenQueryAnswerer(
      allowed_answerer.BindNewPipeAndPassReceiver());
  EXPECT_FALSE(bad_message_observer.got_bad_message());

  // Verify that a frame in a PDF SiteInstance is blocked from binding
  // TrustTokenQueryAnswerer. Construct the PDF SiteInstance directly rather
  // than navigating with LoadURLParams::is_pdf + CreateFromPendingInFrame,
  // because on Android NavigationRequest::NeedsUrlLoader() returns false for
  // PDF navigations, moving the request immediately to the speculative RFH.
  UrlInfo url_info(UrlInfoInit(kUrl).WithEmbedderIsolationInfo(
      EmbedderIsolationInfo::CreateForPdf()));
  scoped_refptr<SiteInstanceImpl> pdf_instance =
      SiteInstanceImpl::CreateForUrlInfo(GetBrowserContext(), url_info,
                                         /*is_guest=*/false,
                                         /*is_fenced=*/false,
                                         /*is_fixed_storage_partition=*/false);
  std::unique_ptr<TestWebContents> pdf_web_contents =
      TestWebContents::Create(GetBrowserContext(), pdf_instance);
  TestRenderFrameHost* pdf_rfh = pdf_web_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(pdf_rfh->GetSiteInstance()->IsPdf());

  mojo::Remote<network::mojom::TrustTokenQueryAnswerer> blocked_answerer;
  pdf_rfh->BindTrustTokenQueryAnswerer(
      blocked_answerer.BindNewPipeAndPassReceiver());

  EXPECT_EQ("PDF renderers may not bind network.mojom.TrustTokenQueryAnswerer.",
            bad_message_observer.WaitForBadMessage());
}

// Ensure that initiator policies are not inherited when the initiator is in a
// different StoragePartition from the navigation.
TEST_F(RenderFrameHostImplTest,
       NoInitiatorPolicyInheritanceWithDifferentStoragePartitions) {
  const GURL kRegularSite("https://default.com");
  const GURL kCustomSite("https://custom.com");

  // 1. Set up the custom storage partition client.
  CustomStoragePartitionForSomeSites client(kCustomSite);
  ScopedContentBrowserClientSetting setting(&client);

  auto* default_partition =
      static_cast<StoragePartitionImpl*>(main_rfh()->GetStoragePartition());

  auto* browser_context = main_rfh()->GetBrowserContext();
  StoragePartitionConfig config =
      client.GetStoragePartitionConfigForSite(browser_context, kCustomSite);
  auto* custom_partition = static_cast<StoragePartitionImpl*>(
      browser_context->GetStoragePartition(config));

  ASSERT_NE(default_partition, custom_partition);

  // 2. Simulate a navigation to a page with the default StoragePartition.
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), kRegularSite);
  EXPECT_EQ(default_partition, main_rfh()->GetStoragePartition());
  PolicyContainerPolicies kDefaultPolicies =
      main_test_rfh()->policy_container_host()->policies().Clone();

  // 3. Set some CSP on the page, so that we have non-default
  // PolicyContainerPolicies.
  auto csp = network::ParseContentSecurityPolicies(
      "script-src https://default.com",
      network::mojom::ContentSecurityPolicyType::kEnforce,
      network::mojom::ContentSecurityPolicySource::kHTTP, kRegularSite);
  main_test_rfh()
      ->policy_container_host()
      ->AddContentSecurityPoliciesForTesting(std::move(csp));

  PolicyContainerPolicies initiator_policies =
      main_test_rfh()->policy_container_host()->policies().Clone();
  EXPECT_NE(kDefaultPolicies, initiator_policies);

  // 4. Start a renderer-initiated navigation to the site that uses a
  // non-default StoragePartition.
  std::unique_ptr<NavigationSimulator> renderer_navigation =
      NavigationSimulator::CreateRendererInitiated(kCustomSite,
                                                   main_test_rfh());
  renderer_navigation->ReadyToCommit();

  // 5. The initiator policies should be recorded, but they should not be
  // inheritable.
  NavigationRequest* navigation_request = static_cast<NavigationRequest*>(
      renderer_navigation->GetNavigationHandle());
  EXPECT_NE(nullptr, navigation_request->GetInitiatorPolicyContainerPolicies());
  EXPECT_EQ(initiator_policies,
            *(navigation_request->GetInitiatorPolicyContainerPolicies()));
  EXPECT_EQ(
      nullptr,
      navigation_request->GetInitiatorPolicyContainerPoliciesForInheritance());

  // 6. Simulate the navigation commit. The RenderFrameHost committing the
  // navigation should use a custom StoragePartition and it should not have
  // inherited its policies from its initiator.
  renderer_navigation->Commit();
  EXPECT_EQ(custom_partition, main_test_rfh()->GetStoragePartition());

  PolicyContainerPolicies policies =
      main_test_rfh()->policy_container_host()->policies().Clone();
  EXPECT_NE(initiator_policies, policies);
  EXPECT_EQ(kDefaultPolicies, policies);
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(RenderFrameHostImplTest,
       UpdateUserGestureCarryoverInfoWithoutActivation) {
  MockWebContentsDelegate delegate;
  contents()->SetDelegate(&delegate);

  TestRenderFrameHost* rfh = contents()->GetPrimaryMainFrame();
  EXPECT_FALSE(rfh->HasTransientUserActivation());
  EXPECT_CALL(delegate, UpdateUserGestureCarryoverInfo(contents())).Times(0);

  static_cast<mojom::FrameHost*>(rfh)->UpdateUserGestureCarryoverInfo();

  EXPECT_EQ(0, rfh->GetProcess()->bad_msg_count());
  testing::Mock::VerifyAndClearExpectations(&delegate);
  contents()->SetDelegate(nullptr);
}

TEST_F(RenderFrameHostImplTest, UpdateUserGestureCarryoverInfoWithActivation) {
  MockWebContentsDelegate delegate;
  contents()->SetDelegate(&delegate);

  TestRenderFrameHost* rfh = contents()->GetPrimaryMainFrame();
  rfh->SimulateUserActivation();
  EXPECT_TRUE(rfh->HasTransientUserActivation());
  EXPECT_CALL(delegate, UpdateUserGestureCarryoverInfo(contents())).Times(1);

  static_cast<mojom::FrameHost*>(rfh)->UpdateUserGestureCarryoverInfo();

  EXPECT_EQ(0, rfh->GetProcess()->bad_msg_count());
  testing::Mock::VerifyAndClearExpectations(&delegate);
  contents()->SetDelegate(nullptr);
}
#endif

namespace {

// Returns an off-the-record BrowserContext as the user BrowserContext of all
// WebContents.
class OffTheRecordUserContentBrowserClient : public ContentBrowserClient {
 public:
  OffTheRecordUserContentBrowserClient() {
    browser_context_.set_is_off_the_record(true);
  }

  // ContentBrowserClient:
  BrowserContext* GetUserBrowserContext(WebContents& web_contents) override {
    return &browser_context_;
  }

 private:
  TestBrowserContext browser_context_;
};

// Reports an encrypted playback in `rfh`, and waits until it is recorded
// whether it was in an off-the-record context.
void ReportEncryptedPlayback(RenderFrameHostImpl* rfh,
                             const base::HistogramTester& histograms) {
  mojo::Remote<media::mojom::MediaMetricsProvider> provider;
  rfh->BindMediaMetricsProviderReceiver(provider.BindNewPipeAndPassReceiver());
  provider->Initialize(/*is_mse=*/false, media::mojom::MediaURLScheme::kHttp,
                       media::mojom::MediaStreamType::kNone);
  provider->SetIsEME();
  provider->SetHasPlayed();
  provider.reset();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !histograms.GetAllSamples("Media.EME.IsIncognito").empty();
  }));
}

}  // namespace

// Tests that media metrics use the off-the-record state of the user
// BrowserContext, instead of that of the frame.
TEST_F(RenderFrameHostImplTest, MediaMetricsUseUserBrowserContext) {
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  {
    base::HistogramTester histograms;
    ReportEncryptedPlayback(main_test_rfh(), histograms);
    histograms.ExpectUniqueSample("Media.EME.IsIncognito", false, 1);
  }

  OffTheRecordUserContentBrowserClient browser_client;
  ScopedContentBrowserClientSetting browser_client_setting(&browser_client);
  {
    base::HistogramTester histograms;
    ReportEncryptedPlayback(main_test_rfh(), histograms);
    histograms.ExpectUniqueSample("Media.EME.IsIncognito", true, 1);
  }
}

namespace {

class BypassRedirectChecksContentBrowserClient : public ContentBrowserClient {
 public:
  void WillCreateURLLoaderFactory(
      BrowserContext* browser_context,
      RenderFrameHost* frame,
      int render_process_id,
      URLLoaderFactoryType type,
      const url::Origin& request_initiator,
      const net::IsolationInfo& isolation_info,
      std::optional<int64_t> navigation_id,
      ukm::SourceIdObj ukm_source_id,
      network::URLLoaderFactoryBuilder& factory_builder,
      mojo::PendingRemote<network::mojom::TrustedURLLoaderHeaderClient>*
          header_client,
      bool* bypass_redirect_checks,
      bool* disable_secure_dns,
      network::mojom::URLLoaderFactoryOverridePtr* factory_override,
      scoped_refptr<base::SequencedTaskRunner> navigation_response_task_runner,
      bool is_for_network_service) override {
    if (type == URLLoaderFactoryType::kDocumentSubResource &&
        bypass_redirect_checks) {
      *bypass_redirect_checks = true;
    }
  }
};

class ScopedBoundsTrackingDelegate : public WebContentsDelegate {
 public:
  explicit ScopedBoundsTrackingDelegate(WebContents* web_contents,
                                        bool is_always_on_top_popup = false)
      : web_contents_(web_contents),
        is_always_on_top_popup_(is_always_on_top_popup) {
    web_contents_->SetDelegate(this);
  }
  ~ScopedBoundsTrackingDelegate() override {
    web_contents_->SetDelegate(nullptr);
  }

  void SetContentsBounds(WebContents* source,
                         const gfx::Rect& bounds) override {
    recorded_bounds_.push_back(bounds);
  }
  bool GetIsAlwaysOnTopPopup() override { return is_always_on_top_popup_; }
  const std::vector<gfx::Rect>& recorded_bounds() const {
    return recorded_bounds_;
  }
  void Clear() { recorded_bounds_.clear(); }

 private:
  raw_ptr<WebContents> web_contents_;
  const bool is_always_on_top_popup_;
  std::vector<gfx::Rect> recorded_bounds_;
};

}  // namespace

TEST_F(RenderFrameHostImplTest,
       CommitNavigationReusesSubresourceBundlePreservesBypassRedirectChecks) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{features::kReduceMojoURLLoaderFactoryCloning,
        {{"UseLazyURLLoaderFactoryForSubresourceProxying", "true"}}},
       {blink::features::kKeepAliveInBrowserMigration, {}}},
      {});

  BypassRedirectChecksContentBrowserClient browser_client;
  ScopedContentBrowserClientSetting browser_client_setting(&browser_client);

  auto navigation = NavigationSimulator::CreateBrowserInitiated(
      GURL("https://example.com/"), contents());
  navigation->ReadyToCommit();

  auto* navigation_request =
      static_cast<NavigationRequest*>(navigation->GetNavigationHandle());
  base::WeakPtr<KeepAliveURLLoaderService::FactoryContext> factory_context =
      navigation_request->keep_alive_url_loader_factory_context();
  ASSERT_TRUE(factory_context);
  ASSERT_TRUE(factory_context->factory);
  EXPECT_TRUE(factory_context->factory->BypassRedirectChecks());

  navigation->Commit();
}

TEST_F(RenderFrameHostImplTest,
       CommitNavigationWebUIStripsLocalResourceLoaderConfigFromProxyingBundle) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{features::kReduceMojoURLLoaderFactoryCloning,
        {{"UseLazyURLLoaderFactoryForSubresourceProxying", "true"}}},
       {features::kWebUIInProcessResourceLoading, {}},
       {blink::features::kKeepAliveInBrowserMigration, {}}},
      // Explicitly disable the WebUI optimization flag to prove bundle-reuse
      // stripping does not depend on it.
      {features::kWebUIOptimizeLocalResourceLoaderConfig});

  const GURL kWebUIUrl("chrome://test-webui/");
  WebUIConfigMap::GetInstance().AddWebUIConfig(
      std::make_unique<DefaultWebUIConfig<WebUIController>>("chrome",
                                                            "test-webui"));
  base::ScopedClosureRunner cleanup_config(base::BindLambdaForTesting(
      [&]() { WebUIConfigMap::GetInstance().RemoveConfig(kWebUIUrl); }));

  auto navigation =
      NavigationSimulator::CreateBrowserInitiated(kWebUIUrl, contents());
  navigation->ReadyToCommit();

  auto* navigation_request =
      static_cast<NavigationRequest*>(navigation->GetNavigationHandle());
  // Positive control: confirm this WebUI commit actually populated
  // `local_resource_loader_config_` on the committing RenderFrameHostImpl.
  ASSERT_TRUE(navigation_request->GetRenderFrameHost()
                  ->local_resource_loader_config_for_testing());

  base::WeakPtr<KeepAliveURLLoaderService::FactoryContext> factory_context =
      navigation_request->keep_alive_url_loader_factory_context();
  ASSERT_TRUE(factory_context);
  ASSERT_TRUE(factory_context->factory);

  std::unique_ptr<network::PendingSharedURLLoaderFactory> pending_clone =
      factory_context->factory->Clone();
  ASSERT_TRUE(pending_clone);
  auto* pending_bundle =
      static_cast<blink::PendingURLLoaderFactoryBundle*>(pending_clone.get());
  EXPECT_FALSE(pending_bundle->local_resource_loader_config());

  navigation->Commit();
}

// Verifies that Document Picture-in-Picture window resize IPCs require and
// consume transient user activation in the browser process, and that move IPCs
// (and legacy SetWindowRect calls when kMoveResizeWindowToIPCs is enabled) are
// ignored for Document-PiP windows.
TEST_F(RenderFrameHostImplTest,
       DocumentPictureInPictureWindowResizeRequiresUserActivation) {
  contents()->SetPictureInPictureOptions(
      blink::mojom::PictureInPictureWindowOptions());
  ScopedBoundsTrackingDelegate delegate(contents());

  TestRenderFrameHost* rfh = contents()->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh->IsRenderFrameLive());
  ASSERT_FALSE(rfh->HasTransientUserActivation());
  ASSERT_NE(nullptr, rfh->GetView());

  auto* main_frame_host = static_cast<blink::mojom::LocalMainFrameHost*>(rfh);

  // Without transient user activation, SetWindowRect, ResizeWindowTo, and
  // MoveWindowTo must all be dropped (while still running their ack callbacks).
  bool set_window_rect_acked = false;
  main_frame_host->SetWindowRect(
      gfx::Rect(50, 60, 200, 150),
      base::BindLambdaForTesting([&] { set_window_rect_acked = true; }));
  EXPECT_TRUE(set_window_rect_acked);

  bool resize_window_to_acked = false;
  main_frame_host->ResizeWindowTo(
      gfx::Size(200, 150),
      base::BindLambdaForTesting([&] { resize_window_to_acked = true; }));
  EXPECT_TRUE(resize_window_to_acked);

  bool move_window_to_acked = false;
  main_frame_host->MoveWindowTo(
      gfx::Point(10, 10),
      base::BindLambdaForTesting([&] { move_window_to_acked = true; }));
  EXPECT_TRUE(move_window_to_acked);
  EXPECT_THAT(delegate.recorded_bounds(), testing::IsEmpty());

  // With kMoveResizeWindowToIPCs enabled (default), SetWindowRect is dropped
  // for Document-PiP windows even with transient user activation (and does not
  // consume activation).
  rfh->SimulateUserActivation();
  ASSERT_TRUE(rfh->HasTransientUserActivation());
  main_frame_host->SetWindowRect(gfx::Rect(50, 60, 200, 150),
                                 base::DoNothing());
  EXPECT_THAT(delegate.recorded_bounds(), testing::IsEmpty());
  EXPECT_TRUE(rfh->HasTransientUserActivation());

  // ResizeWindowTo succeeds once with activation and consumes it so a
  // subsequent call without new activation is dropped. Size is kept within
  // mobile work-area bounds (e.g. 256dp wide).
  main_frame_host->ResizeWindowTo(gfx::Size(200, 150), base::DoNothing());
  EXPECT_FALSE(rfh->HasTransientUserActivation());
  ASSERT_EQ(1u, delegate.recorded_bounds().size());
  EXPECT_EQ(gfx::Size(200, 150), delegate.recorded_bounds()[0].size());

  main_frame_host->ResizeWindowTo(gfx::Size(220, 180), base::DoNothing());
  EXPECT_EQ(1u, delegate.recorded_bounds().size());
  delegate.Clear();

  // MoveWindowTo is always disallowed for Document-PiP windows, even with
  // transient user activation (and does not consume activation).
  rfh->SimulateUserActivation();
  ASSERT_TRUE(rfh->HasTransientUserActivation());
  main_frame_host->MoveWindowTo(gfx::Point(20, 20), base::DoNothing());
  EXPECT_THAT(delegate.recorded_bounds(), testing::IsEmpty());
  EXPECT_TRUE(rfh->HasTransientUserActivation());
}

// Verifies the legacy SetWindowRect fallback for Document-PiP windows when the
// kMoveResizeWindowToIPCs kill switch is disabled.
TEST_F(RenderFrameHostImplTest,
       DocumentPictureInPictureWindowResizeLegacySetWindowRect) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(blink::features::kMoveResizeWindowToIPCs);

  contents()->SetPictureInPictureOptions(
      blink::mojom::PictureInPictureWindowOptions());
  ScopedBoundsTrackingDelegate delegate(contents());

  TestRenderFrameHost* rfh = contents()->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh->IsRenderFrameLive());
  ASSERT_FALSE(rfh->HasTransientUserActivation());
  ASSERT_NE(nullptr, rfh->GetView());

  auto* main_frame_host = static_cast<blink::mojom::LocalMainFrameHost*>(rfh);

  // Dropped without activation.
  main_frame_host->SetWindowRect(gfx::Rect(50, 60, 200, 150),
                                 base::DoNothing());
  EXPECT_THAT(delegate.recorded_bounds(), testing::IsEmpty());

  // Empty-size SetWindowRect is dropped even with activation.
  rfh->SimulateUserActivation();
  ASSERT_TRUE(rfh->HasTransientUserActivation());
  main_frame_host->SetWindowRect(gfx::Rect(50, 60, 0, 0), base::DoNothing());
  EXPECT_THAT(delegate.recorded_bounds(), testing::IsEmpty());
  EXPECT_TRUE(rfh->HasTransientUserActivation());

  gfx::Rect expected_bounds(rfh->GetView()->GetBoundsInScreen().origin(),
                            gfx::Size(200, 150));
  expected_bounds.AdjustToFit(display::Screen::Get()
                                  ->GetDisplayNearestView(rfh->GetNativeView())
                                  .work_area());

  // Non-empty SetWindowRect succeeds once, ignores the requested origin, and
  // consumes activation.
  const gfx::Point requested_origin =
      expected_bounds.origin() + gfx::Vector2d(50, 60);
  main_frame_host->SetWindowRect(
      gfx::Rect(requested_origin, gfx::Size(200, 150)), base::DoNothing());
  EXPECT_FALSE(rfh->HasTransientUserActivation());
  ASSERT_EQ(1u, delegate.recorded_bounds().size());
  EXPECT_EQ(expected_bounds, delegate.recorded_bounds()[0]);

  main_frame_host->SetWindowRect(gfx::Rect(50, 60, 220, 180),
                                 base::DoNothing());
  EXPECT_EQ(1u, delegate.recorded_bounds().size());
}

// Verifies that non-Document-PiP windows can still be resized and moved via
// LocalMainFrameHost IPCs without transient user activation.
TEST_F(RenderFrameHostImplTest,
       NonDocumentPictureInPictureWindowResizeWithoutUserActivation) {
  ASSERT_FALSE(static_cast<WebContents*>(contents())
                   ->GetPictureInPictureOptions()
                   .has_value());
  ScopedBoundsTrackingDelegate delegate(contents());

  TestRenderFrameHost* rfh = contents()->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh->IsRenderFrameLive());
  ASSERT_FALSE(rfh->HasTransientUserActivation());

  auto* main_frame_host = static_cast<blink::mojom::LocalMainFrameHost*>(rfh);
  main_frame_host->ResizeWindowTo(gfx::Size(400, 300), base::DoNothing());
  main_frame_host->MoveWindowTo(gfx::Point(20, 20), base::DoNothing());

  EXPECT_EQ(2u, delegate.recorded_bounds().size());
}

// Regression test for crbug.com/546631275: verifies that always-on-top popup
// window resize IPCs require and consume transient user activation in the
// browser process, and that move IPCs (and legacy SetWindowRect calls when
// kMoveResizeWindowToIPCs is enabled) are ignored.
TEST_F(RenderFrameHostImplTest,
       AlwaysOnTopPopupWindowResizeRequiresUserActivation) {
  ScopedBoundsTrackingDelegate delegate(contents(),
                                        /*is_always_on_top_popup=*/true);

  TestRenderFrameHost* rfh = contents()->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh->IsRenderFrameLive());
  ASSERT_FALSE(rfh->HasTransientUserActivation());
  ASSERT_NE(nullptr, rfh->GetView());

  auto* main_frame_host = static_cast<blink::mojom::LocalMainFrameHost*>(rfh);

  // Without transient user activation, SetWindowRect, ResizeWindowTo, and
  // MoveWindowTo must all be dropped (while still running their ack callbacks).
  bool set_window_rect_acked = false;
  main_frame_host->SetWindowRect(
      gfx::Rect(50, 60, 200, 150),
      base::BindLambdaForTesting([&] { set_window_rect_acked = true; }));
  EXPECT_TRUE(set_window_rect_acked);

  bool resize_window_to_acked = false;
  main_frame_host->ResizeWindowTo(
      gfx::Size(200, 150),
      base::BindLambdaForTesting([&] { resize_window_to_acked = true; }));
  EXPECT_TRUE(resize_window_to_acked);

  bool move_window_to_acked = false;
  main_frame_host->MoveWindowTo(
      gfx::Point(10, 10),
      base::BindLambdaForTesting([&] { move_window_to_acked = true; }));
  EXPECT_TRUE(move_window_to_acked);
  EXPECT_THAT(delegate.recorded_bounds(), testing::IsEmpty());

  // With kMoveResizeWindowToIPCs enabled (default), SetWindowRect is dropped
  // for always-on-top popups even with transient user activation (and does not
  // consume activation).
  rfh->SimulateUserActivation();
  ASSERT_TRUE(rfh->HasTransientUserActivation());
  main_frame_host->SetWindowRect(gfx::Rect(50, 60, 200, 150),
                                 base::DoNothing());
  EXPECT_THAT(delegate.recorded_bounds(), testing::IsEmpty());
  EXPECT_TRUE(rfh->HasTransientUserActivation());

  // ResizeWindowTo succeeds once with activation and consumes it so a
  // subsequent call without new activation is dropped. Size is kept within
  // mobile work-area bounds (e.g. 256dp wide).
  main_frame_host->ResizeWindowTo(gfx::Size(200, 150), base::DoNothing());
  EXPECT_FALSE(rfh->HasTransientUserActivation());
  ASSERT_EQ(1u, delegate.recorded_bounds().size());
  EXPECT_EQ(gfx::Size(200, 150), delegate.recorded_bounds()[0].size());

  main_frame_host->ResizeWindowTo(gfx::Size(220, 180), base::DoNothing());
  EXPECT_EQ(1u, delegate.recorded_bounds().size());
  delegate.Clear();

  // MoveWindowTo is always disallowed for always-on-top popups, even with
  // transient user activation (and does not consume activation).
  rfh->SimulateUserActivation();
  ASSERT_TRUE(rfh->HasTransientUserActivation());
  main_frame_host->MoveWindowTo(gfx::Point(20, 20), base::DoNothing());
  EXPECT_THAT(delegate.recorded_bounds(), testing::IsEmpty());
  EXPECT_TRUE(rfh->HasTransientUserActivation());
}

// Regression test for crbug.com/546631275: verifies the legacy SetWindowRect
// fallback for always-on-top popups when the kMoveResizeWindowToIPCs kill
// switch is disabled.
TEST_F(RenderFrameHostImplTest,
       AlwaysOnTopPopupWindowResizeLegacySetWindowRect) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(blink::features::kMoveResizeWindowToIPCs);

  ScopedBoundsTrackingDelegate delegate(contents(),
                                        /*is_always_on_top_popup=*/true);

  TestRenderFrameHost* rfh = contents()->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh->IsRenderFrameLive());
  ASSERT_FALSE(rfh->HasTransientUserActivation());
  ASSERT_NE(nullptr, rfh->GetView());

  auto* main_frame_host = static_cast<blink::mojom::LocalMainFrameHost*>(rfh);

  // Dropped without activation.
  main_frame_host->SetWindowRect(gfx::Rect(50, 60, 200, 150),
                                 base::DoNothing());
  EXPECT_THAT(delegate.recorded_bounds(), testing::IsEmpty());

  // Empty-size SetWindowRect is dropped even with activation.
  rfh->SimulateUserActivation();
  ASSERT_TRUE(rfh->HasTransientUserActivation());
  main_frame_host->SetWindowRect(gfx::Rect(50, 60, 0, 0), base::DoNothing());
  EXPECT_THAT(delegate.recorded_bounds(), testing::IsEmpty());
  EXPECT_TRUE(rfh->HasTransientUserActivation());

  gfx::Rect expected_bounds(rfh->GetView()->GetBoundsInScreen().origin(),
                            gfx::Size(200, 150));
  expected_bounds.AdjustToFit(display::Screen::Get()
                                  ->GetDisplayNearestView(rfh->GetNativeView())
                                  .work_area());

  // Non-empty SetWindowRect succeeds once, ignores the requested origin, and
  // consumes activation.
  const gfx::Point requested_origin =
      expected_bounds.origin() + gfx::Vector2d(50, 60);
  main_frame_host->SetWindowRect(
      gfx::Rect(requested_origin, gfx::Size(200, 150)), base::DoNothing());
  EXPECT_FALSE(rfh->HasTransientUserActivation());
  ASSERT_EQ(1u, delegate.recorded_bounds().size());
  EXPECT_EQ(expected_bounds, delegate.recorded_bounds()[0]);

  main_frame_host->SetWindowRect(gfx::Rect(50, 60, 220, 180),
                                 base::DoNothing());
  EXPECT_EQ(1u, delegate.recorded_bounds().size());
}

namespace {

// Makes `simulator` commit its response as an MHTML archive.
void UseMhtmlResponse(NavigationSimulatorImpl* simulator) {
  simulator->SetContentsMimeType("multipart/related");
  simulator->set_response_postprocess_hook(
      base::BindRepeating([](network::mojom::URLResponseHead& response) {
        response.mime_type = "multipart/related";
      }));
}

}  // namespace

// Documents in MHTML frame trees should only get a data: factory in their
// scheme-specific URLLoaderFactories, even though an MHTML archive loaded from
// a file: URL commits an origin with a file: precursor.
TEST_F(RenderFrameHostImplTest, MhtmlDocumentOnlyGetsDataSchemeFactory) {
  // A regular file: document gets a file: factory.
  NavigationSimulator::NavigateAndCommitFromBrowser(
      contents(), GURL("file:///tmp/page.html"));
  EXPECT_THAT(main_test_rfh()->last_commit_scheme_specific_factories(),
              testing::Contains(url::kFileScheme));

  auto simulator = NavigationSimulatorImpl::CreateBrowserInitiated(
      GURL("file:///tmp/page.mhtml"), contents());
  UseMhtmlResponse(simulator.get());
  simulator->Commit();

  ASSERT_TRUE(main_test_rfh()->is_mhtml_document());
  EXPECT_EQ(url::kFileScheme, main_test_rfh()
                                  ->GetLastCommittedOrigin()
                                  .GetTupleOrPrecursorTupleIfOpaque()
                                  .scheme());
  EXPECT_THAT(main_test_rfh()->last_commit_scheme_specific_factories(),
              testing::ElementsAre(url::kDataScheme));
}

// If an MHTML document ends up with an opaque origin whose precursor has a
// WebUI scheme, a srcdoc child that inherits this origin shouldn't get a WebUI
// factory.
TEST_F(RenderFrameHostImplTest,
       MhtmlSrcdocChildWithWebUIPrecursorGetsNoWebUIFactory) {
  auto simulator = NavigationSimulatorImpl::CreateBrowserInitiated(
      GURL("file:///tmp/page.mhtml"), contents());
  UseMhtmlResponse(simulator.get());
  simulator->Commit();
  ASSERT_TRUE(main_test_rfh()->is_mhtml_document());

  // Load a srcdoc child in the MHTML document.
  auto* child = static_cast<TestRenderFrameHost*>(
      RenderFrameHostTester::For(main_test_rfh())->AppendChild("child"));
  auto srcdoc_simulator = NavigationSimulatorImpl::CreateRendererInitiated(
      GURL(url::kAboutSrcdocURL), child);
  srcdoc_simulator->SetInitiatorFrame(main_test_rfh());
  srcdoc_simulator->Commit();
  ASSERT_FALSE(srcdoc_simulator->HasFailed());
  auto* srcdoc_frame = static_cast<TestRenderFrameHost*>(
      srcdoc_simulator->GetFinalRenderFrameHost());
  ASSERT_TRUE(srcdoc_frame->IsMhtmlSubframe());

  // Give the MHTML document an opaque origin with a chrome:// precursor.
  const url::Origin webui_precursor_origin =
      url::Origin::Create(GURL("chrome://blob-internals/"))
          .DeriveNewOpaqueOrigin();
  main_test_rfh()->SetLastCommittedOriginForTesting(webui_precursor_origin);

  // Navigate the srcdoc child to about:srcdoc again, with the child as the
  // initiator. The new document inherits the MHTML document's origin.
  auto reload_simulator = NavigationSimulatorImpl::CreateRendererInitiated(
      GURL(url::kAboutSrcdocURL), srcdoc_frame);
  reload_simulator->SetInitiatorFrame(srcdoc_frame);
  reload_simulator->Commit();
  ASSERT_FALSE(reload_simulator->HasFailed());
  srcdoc_frame = static_cast<TestRenderFrameHost*>(
      reload_simulator->GetFinalRenderFrameHost());

  EXPECT_EQ(webui_precursor_origin.GetTupleOrPrecursorTupleIfOpaque(),
            srcdoc_frame->GetLastCommittedOrigin()
                .GetTupleOrPrecursorTupleIfOpaque());
  EXPECT_THAT(srcdoc_frame->last_commit_scheme_specific_factories(),
              testing::ElementsAre(url::kDataScheme));
}

// Regression test: if a self-initiated same-document history navigation is
// restarted cross-document and then fails to commit an error page, the error
// document must not inherit `kStorageAccessGrantEligible` from the stale
// `commit_params().load_with_storage_access`.
TEST_F(RenderFrameHostImplTest,
       ErrorPageAfterCrossDocumentRestartDoesNotInheritStorageAccess) {
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(),
                                                    GURL("https://a.test/#1"));
  main_test_rfh()->SetStorageAccessApiStatus(
      net::StorageAccessApiStatus::kAccessViaAPI);
  ASSERT_TRUE(main_test_rfh()->GetCookieSettingOverrides().Has(
      net::CookieSettingOverride::kStorageAccessGrantEligible));

  NavigationSimulator::CreateRendererInitiated(GURL("https://a.test/#2"),
                                               main_rfh())
      ->CommitSameDocument();
  ASSERT_TRUE(main_test_rfh()->GetCookieSettingOverrides().Has(
      net::CookieSettingOverride::kStorageAccessGrantEligible));

  // Start a self-initiated same-document history navigation back to #1.
  DidStartNavigationObserver observer(contents());
  static_cast<NavigationControllerImpl&>(contents()->GetController())
      .GoToOffsetFromRenderer(
          -1, main_test_rfh(),
          /*soft_navigation_heuristics_task_id=*/std::nullopt,
          /*actual_navigation_start=*/base::TimeTicks::Now());
  ASSERT_NE(observer.navigation_handle(), nullptr);
  NavigationRequest* request =
      NavigationRequest::From(observer.navigation_handle());
  ASSERT_TRUE(request->IsSameDocument());

  // Restart the navigation cross-document, as happens if the renderer reports a
  // document sequence number mismatch.
  const base::UnguessableToken token =
      request->commit_params().navigation_token;
  main_test_rfh()->SimulateOnSameDocumentCommitProcessed(
      token, /*should_replace_current_entry=*/false,
      blink::mojom::CommitResult::RestartCrossDocument);

  // Fail the restarted cross-document navigation and commit an error page.
  auto restarted_simulator =
      NavigationSimulator::CreateFromPending(contents()->GetController());
  ASSERT_NE(restarted_simulator, nullptr);
  restarted_simulator->Fail(net::ERR_FAILED);
  restarted_simulator->CommitErrorPage();

  auto* error_rfh = static_cast<RenderFrameHostImpl*>(
      restarted_simulator->GetFinalRenderFrameHost());
  ASSERT_TRUE(error_rfh->IsErrorDocument());
  EXPECT_FALSE(error_rfh->GetCookieSettingOverrides().Has(
      net::CookieSettingOverride::kStorageAccessGrantEligible));
}

namespace {

// Returns `policy_override_` from
// `ShouldOverrideLocalNetworkAccessRequestPolicy()` for every origin.
class LocalNetworkAccessOverrideContentBrowserClient
    : public ContentBrowserClient {
 public:
  void set_policy_override(
      LocalNetworkAccessRequestPolicyOverride policy_override) {
    policy_override_ = policy_override;
  }

  // ContentBrowserClient:
  LocalNetworkAccessRequestPolicyOverride
  ShouldOverrideLocalNetworkAccessRequestPolicy(
      BrowserContext* browser_context,
      const url::Origin& origin) override {
    return policy_override_;
  }

 private:
  LocalNetworkAccessRequestPolicyOverride policy_override_ =
      LocalNetworkAccessRequestPolicyOverride::kDefault;
};

}  // namespace

// Navigational preloading has no surface for a permission prompt or a warning,
// so Local Network Access requests from it are blocked outright.
TEST_F(RenderFrameHostImplTest,
       BuildClientSecurityStateForNavigationalPreloadingBlocks) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      contents(), GURL("https://example.test/"));

  network::mojom::ClientSecurityStatePtr client_security_state =
      main_test_rfh()->BuildClientSecurityStateForNavigationalPreloading();
  ASSERT_TRUE(client_security_state);
  EXPECT_EQ(client_security_state->local_network_access_request_policy,
            network::mojom::LocalNetworkAccessRequestPolicy::kBlock);
}

// Embedder overrides for the initiator origin, e.g. enterprise opt-outs, still
// apply to navigational preloading.
TEST_F(RenderFrameHostImplTest,
       BuildClientSecurityStateForNavigationalPreloadingAppliesOverrides) {
  using PolicyOverride =
      ContentBrowserClient::LocalNetworkAccessRequestPolicyOverride;
  using Policy = network::mojom::LocalNetworkAccessRequestPolicy;

  LocalNetworkAccessOverrideContentBrowserClient browser_client;
  ScopedContentBrowserClientSetting browser_client_setting(&browser_client);
  NavigationSimulator::NavigateAndCommitFromBrowser(
      contents(), GURL("https://example.test/"));

  const struct {
    PolicyOverride policy_override;
    Policy expected_policy;
  } kTestCases[] = {
      {PolicyOverride::kDefault, Policy::kBlock},
      {PolicyOverride::kForceAllow, Policy::kAllow},
      {PolicyOverride::kBlockInsteadOfWarn, Policy::kBlock},
      {PolicyOverride::kWarnInsteadOfBlock, Policy::kWarn},
  };
  for (const auto& test_case : kTestCases) {
    browser_client.set_policy_override(test_case.policy_override);
    EXPECT_EQ(main_test_rfh()
                  ->BuildClientSecurityStateForNavigationalPreloading()
                  ->local_network_access_request_policy,
              test_case.expected_policy)
        << "policy_override: " << static_cast<int>(test_case.policy_override);
  }
}

TEST_F(RenderFrameHostImplTest, OpenURLValidatesInputStart) {
  using enum blink::mojom::TriggeringEventInfo;
  NavigateAndCommit(GURL("https://initial.example.test/"));

  MockWebContentsDelegate delegate;
  contents()->SetDelegate(&delegate);

  TestRenderFrameHost* rfh = main_test_rfh();
  const base::TimeTicks now = base::TimeTicks::Now();
  const base::TimeTicks valid_time = now - base::Milliseconds(25);
  const struct {
    const char* name;
    base::TimeTicks input_start;
    bool user_gesture;
    blink::mojom::TriggeringEventInfo event_info;
    bool expect_valid;
  } kCases[] = {
      {"valid", valid_time, true, kFromTrustedEvent, true},
      {"untrusted_event", valid_time, true, kFromUntrustedEvent, false},
      {"no_user_gesture", valid_time, false, kFromTrustedEvent, false},
      {"future", now + base::Seconds(10), true, kFromTrustedEvent, false},
      {"null", base::TimeTicks(), true, kFromTrustedEvent, false},
      {"negative", base::TimeTicks::Min(), true, kFromTrustedEvent, false},
  };

  for (const auto& tc : kCases) {
    SCOPED_TRACE(tc.name);
    auto params = blink::mojom::OpenURLParams::New();
    params->url = GURL("https://target.example.test/");
    params->initiator_origin = rfh->GetLastCommittedOrigin();
    params->initiator_frame_token = rfh->GetFrameToken();
    mojo::PendingRemote<blink::mojom::NavigationStateKeepAliveHandle>
        keep_alive;
    std::ignore = keep_alive.InitWithNewPipeAndPassReceiver();
    params->initiator_navigation_state_params =
        blink::mojom::InitiatorNavigationStateParams::New(
            rfh->current_initiator_state_token(), rfh->GetDocumentToken(),
            std::move(keep_alive));
    params->referrer = blink::mojom::Referrer::New();
    params->source_location = network::mojom::SourceLocation::New();
    params->disposition = ui::mojom::WindowOpenDisposition::kNewWindow;
    params->user_gesture = tc.user_gesture;
    params->triggering_event_info = tc.event_info;
    params->input_start = tc.input_start;

    base::TimeTicks captured;
    EXPECT_CALL(delegate, OpenURLFromTab(contents(), testing::_, testing::_))
        .WillOnce([&](WebContents*, const OpenURLParams&,
                      base::OnceCallback<void(NavigationHandle&)>) {
          captured = ui::ScopedTime::GetCurrent(ui::kInputEventTime);
          return nullptr;
        });
    static_cast<mojom::FrameHost*>(rfh)->OpenURL(std::move(params));
    testing::Mock::VerifyAndClearExpectations(&delegate);
    EXPECT_EQ(tc.expect_valid ? tc.input_start : base::TimeTicks(), captured);
  }

  contents()->SetDelegate(nullptr);
}
}  // namespace content
