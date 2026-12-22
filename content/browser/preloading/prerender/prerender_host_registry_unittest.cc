// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/preloading/prerender/prerender_host_registry.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/memory_coordinator/memory_coordinator_features.h"
#include "base/memory_coordinator/memory_limit.h"
#include "base/memory_coordinator/test_memory_consumer_registry.h"
#include "base/process/kill.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_mock_time_task_runner.h"
#include "build/build_config.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "content/browser/preloading/preload_pipeline_info_impl.h"
#include "content/browser/preloading/preloading.h"
#include "content/browser/preloading/preloading_confidence.h"
#include "content/browser/preloading/preloading_config.h"
#include "content/browser/preloading/preloading_decider.h"
#include "content/browser/preloading/prerender/prerender_features.h"
#include "content/browser/preloading/prerender/prerender_final_status.h"
#include "content/browser/preloading/prerender/prerender_host.h"
#include "content/browser/preloading/prerender/prerender_metrics.h"
#include "content/browser/preloading/prerender/prerender_no_vary_search_hint_commit_deferring_condition.h"
#include "content/browser/preloading/speculation_rules/speculation_host_impl.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/navigation_request.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/site_instance_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/common/content_navigation_policy.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/javascript_dialog_manager.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/preload_pipeline_info.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/preloading_test_util.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_browser_context.h"
#include "content/test/mock_commit_deferring_condition.h"
#include "content/test/navigation_simulator_impl.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_web_contents.h"
#include "net/http/http_response_headers.h"
#include "services/network/public/mojom/no_vary_search.mojom.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/scheduler/web_scheduler_tracked_feature.h"
#include "third_party/blink/public/mojom/frame/sudden_termination_disabler_type.mojom-shared.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom.h"
#include "third_party/blink/public/mojom/loader/mixed_content.mojom.h"
#include "third_party/blink/public/mojom/navigation/navigation_params.mojom.h"
#include "third_party/blink/public/mojom/speculation_rules/speculation_rules.mojom.h"

namespace content {
namespace {

blink::mojom::SpeculationCandidatePtr CreatePrerenderCandidate(
    const GURL& url) {
  auto candidate = blink::mojom::SpeculationCandidate::New();
  candidate->action = blink::mojom::SpeculationAction::kPrerender;
  candidate->url = url;
  candidate->referrer = blink::mojom::Referrer::New();
  candidate->eagerness = blink::mojom::SpeculationEagerness::kImmediate;
  candidate->tags = {std::nullopt};
  return candidate;
}

void SendCandidates(const std::vector<GURL>& urls,
                    mojo::Remote<blink::mojom::SpeculationHost>& remote) {
  std::vector<blink::mojom::SpeculationCandidatePtr> candidates;
  candidates.resize(urls.size());
  std::ranges::transform(urls, candidates.begin(), &CreatePrerenderCandidate);
  remote->UpdateSpeculationCandidates(std::move(candidates), false);
  remote.FlushForTesting();
}

void SendCandidate(const GURL& url,
                   mojo::Remote<blink::mojom::SpeculationHost>& remote) {
  SendCandidates({url}, remote);
}

std::unique_ptr<NavigationSimulatorImpl> CreateActivation(
    const GURL& prerendering_url,
    WebContentsImpl& web_contents) {
  std::unique_ptr<NavigationSimulatorImpl> navigation =
      NavigationSimulatorImpl::CreateRendererInitiated(
          prerendering_url, web_contents.GetPrimaryMainFrame());
  navigation->SetReferrer(blink::mojom::Referrer::New(
      web_contents.GetPrimaryMainFrame()->GetLastCommittedURL(),
      network::mojom::ReferrerPolicy::kStrictOriginWhenCrossOrigin));
  return navigation;
}

// Finish a prerendering navigation that was already started with
// CreateAndStartHost().
void CommitPrerenderNavigation(PrerenderHost& host) {
  // Normally we could use EmbeddedTestServer to provide a response, but these
  // tests use RenderViewHostImplTestHarness so the load goes through a
  // TestNavigationURLLoader which we don't have access to in order to
  // complete. Use NavigationSimulator to finish the navigation.
  FrameTreeNode* ftn = FrameTreeNode::From(host.GetPrerenderedMainFrameHost());
  std::unique_ptr<NavigationSimulator> sim =
      NavigationSimulatorImpl::CreateFromPendingInFrame(ftn);
  sim->Commit();
  EXPECT_TRUE(host.is_ready_for_activation());
}

class PrerenderHostRegistryTest : public RenderViewHostImplTestHarness {
 public:
  PrerenderHostRegistryTest()
      : scoped_variations_ids_provider_(
            variations::test::ScopedVariationsIdsProvider(
                variations::VariationsIdsProvider::Mode::kUseSignedInState)) {
    scoped_feature_list_prerender2_fallback_.InitWithFeaturesAndParameters(
        {
            {
                features::kPrerender2FallbackPrefetchSpecRules,
                {
                    {
                        features::
                            kPrerender2FallbackPrefetchUseBlockUntilHeadTimetout
                                .name,
                        "false",
                    },
                    {
                        features::kPrerender2FallbackPrefetchSchedulerPolicy
                            .name,
                        "NotUse",
                    },
                },
            },
        },
        {});
  }
  ~PrerenderHostRegistryTest() override = default;

  void SetUp() override {
    RenderViewHostImplTestHarness::SetUp();

    web_contents_delegate_ =
        std::make_unique<test::ScopedPrerenderWebContentsDelegate>(*contents());
    contents()->NavigateAndCommit(GURL("https://example.com/"));
  }

  RenderFrameHostImpl* NavigatePrimaryPage(TestWebContents* web_contents,
                                           const GURL& dest_url) {
    std::unique_ptr<NavigationSimulatorImpl> navigation =
        NavigationSimulatorImpl::CreateRendererInitiated(
            dest_url, web_contents->GetPrimaryMainFrame());
    navigation->SetTransition(ui::PAGE_TRANSITION_LINK);
    navigation->Start();
    navigation->Commit();
    RenderFrameHostImpl* render_frame_host =
        web_contents->GetPrimaryMainFrame();
    EXPECT_EQ(render_frame_host->GetLastCommittedURL(), dest_url);
    return render_frame_host;
  }

  // Helper method to test the navigation param matching logic which allows a
  // prerender host to be used in a potential activation navigation only if its
  // params match the potential activation navigation params. Use setup_callback
  // to set the parameters. Returns true if the host was selected as a
  // potential candidate for activation, and false otherwise.
  [[nodiscard]] bool CheckIsActivatedForParams(
      base::OnceCallback<void(NavigationSimulatorImpl*)> setup_callback) {
    RenderFrameHostImpl* render_frame_host = contents()->GetPrimaryMainFrame();

    const GURL kPrerenderingUrl("https://example.com/next");
    registry().CreateAndStartHost(GeneratePrerenderAttributes(
        kPrerenderingUrl, PreloadingTriggerType::kSpeculationRule, "",
        blink::mojom::SpeculationEagerness::kImmediate, render_frame_host));
    PrerenderHost* prerender_host =
        registry().FindHostByUrlForTesting(kPrerenderingUrl);
    CommitPrerenderNavigation(*prerender_host);

    std::unique_ptr<NavigationSimulatorImpl> navigation =
        NavigationSimulatorImpl::CreateRendererInitiated(kPrerenderingUrl,
                                                         render_frame_host);
    // Set a default referrer policy that matches the initial prerender
    // navigation.
    // TODO(falken): Fix NavigationSimulatorImpl to do this itself.
    navigation->SetReferrer(blink::mojom::Referrer::New(
        contents()->GetPrimaryMainFrame()->GetLastCommittedURL(),
        network::mojom::ReferrerPolicy::kStrictOriginWhenCrossOrigin));

    // Change a parameter to differentiate the activation request from the
    // prerendering request.
    std::move(setup_callback).Run(navigation.get());
    navigation->Start();
    NavigationRequest* navigation_request = navigation->GetNavigationHandle();
    // Use is_running_potential_prerender_activation_checks() instead of
    // IsPrerenderedPageActivation() because the NavigationSimulator does not
    // proceed past CommitDeferringConditions on potential activations,
    // so IsPrerenderedPageActivation() will fail with a CHECK because
    // prerender_frame_tree_node_id_ is not populated.
    // TODO(crbug.com/40784651): Fix NavigationSimulator to wait for
    // commit deferring conditions as it does throttles.
    return navigation_request
        ->is_running_potential_prerender_activation_checks();
  }

  // Helper method to perform a prerender activation that includes specialized
  // handling or setup on the initial prerender navigation via the
  // setup_callback parameter.
  void SetupPrerenderAndCommit(
      base::OnceCallback<void(NavigationSimulatorImpl*)> setup_callback) {
    const GURL kPrerenderingUrl("https://example.com/next");
    const PrerenderHostId prerender_host_id =
        registry().CreateAndStartHost(GeneratePrerenderAttributes(
            kPrerenderingUrl, PreloadingTriggerType::kSpeculationRule, "",
            blink::mojom::SpeculationEagerness::kImmediate,
            contents()->GetPrimaryMainFrame()));
    ASSERT_TRUE(prerender_host_id);
    PrerenderHost* prerender_host =
        registry().FindNonReservedHostById(prerender_host_id);

    // Complete the initial prerender navigation.
    FrameTreeNode* ftn =
        FrameTreeNode::From(prerender_host->GetPrerenderedMainFrameHost());
    std::unique_ptr<NavigationSimulatorImpl> sim =
        NavigationSimulatorImpl::CreateFromPendingInFrame(ftn);
    std::move(setup_callback).Run(sim.get());
    sim->Commit();
    EXPECT_TRUE(prerender_host->is_ready_for_activation());

    // Activate the prerendered page.
    contents()->ActivatePrerenderedPage(kPrerenderingUrl);
  }

  PrerenderAttributes GeneratePrerenderAttributes(
      const GURL& url,
      PreloadingTriggerType trigger_type,
      const std::string& histogram_suffix,
      std::optional<blink::mojom::SpeculationEagerness> eagerness,
      RenderFrameHostImpl* rfh) {
    switch (trigger_type) {
      case PreloadingTriggerType::kSpeculationRule:
      case PreloadingTriggerType::kSpeculationRuleFromIsolatedWorld:
      case PreloadingTriggerType::kSpeculationRuleFromAutoSpeculationRules:
        return PrerenderAttributes(
            url, trigger_type, histogram_suffix,
            std::make_optional(SpeculationRulesParams(
                blink::mojom::SpeculationTargetHint::kNoHint,
                eagerness.value_or(
                    blink::mojom::SpeculationEagerness::kImmediate),
                SpeculationRulesTags())),
            Referrer(),
            /*no_vary_search_hint=*/std::nullopt, rfh, contents()->GetWeakPtr(),
            ui::PAGE_TRANSITION_LINK,
            /*should_warm_up_compositor=*/false,
            /*should_prepare_paint_tree=*/false,
            blink::mojom::SpeculationAction::kPrerender,
            /*url_match_predicate=*/{},
            /*prerender_navigation_handle_callback=*/{},
            PreloadPipelineInfoImpl::Create(
                /*planned_max_preloading_type=*/PreloadingType::kPrerender),
            /*allow_reuse=*/false,
            /*form_submission=*/false);
      case PreloadingTriggerType::kEmbedder:
        return PrerenderAttributes(
            url, trigger_type, histogram_suffix,
            /*speculation_rules_params=*/std::nullopt, Referrer(),
            /*no_vary_search_hint=*/std::nullopt,
            /*initiator_render_frame_host=*/nullptr, contents()->GetWeakPtr(),
            ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                      ui::PAGE_TRANSITION_FROM_ADDRESS_BAR),
            /*should_warm_up_compositor=*/false,
            /*should_prepare_paint_tree=*/false,
            blink::mojom::SpeculationAction::kPrerender,
            /*url_match_predicate=*/{},
            /*prerender_navigation_handle_callback=*/{},
            PreloadPipelineInfoImpl::Create(
                /*planned_max_preloading_type=*/PreloadingType::kPrerender),
            /*allow_reuse=*/false,
            /*form_submission=*/false);
    }
  }

  void ExpectUniqueSampleOfSpeculationRuleFinalStatus(
      PrerenderFinalStatus status,
      base::HistogramBase::Count32 count = 1) {
    histogram_tester_.ExpectUniqueSample(
        "Prerender.Experimental.PrerenderHostFinalStatus.SpeculationRule",
        status, count);
  }

  void ExpectBucketCountOfSpeculationRuleFinalStatus(
      PrerenderFinalStatus status,
      base::HistogramBase::Count32 count = 1) {
    histogram_tester_.ExpectBucketCount(
        "Prerender.Experimental.PrerenderHostFinalStatus.SpeculationRule",
        status, count);
  }

  void ExpectUniqueSampleOfEmbedderFinalStatus(
      PrerenderFinalStatus status,
      const std::string& histogram_suffix,
      base::HistogramBase::Count32 count = 1) {
    histogram_tester_.ExpectUniqueSample(
        "Prerender.Experimental.PrerenderHostFinalStatus.Embedder_" +
            histogram_suffix,
        status, count);
  }

  void ExpectBucketCountOfEmbedderFinalStatus(
      PrerenderFinalStatus status,
      const std::string& histogram_suffix,
      base::HistogramBase::Count32 count = 1) {
    histogram_tester_.ExpectBucketCount(
        "Prerender.Experimental.PrerenderHostFinalStatus.Embedder_" +
            histogram_suffix,
        status, count);
  }

  void ExpectUniqueSampleOfActivationNavigationParamsMatch(
      PrerenderHost::ActivationNavigationParamsMatch result,
      base::HistogramBase::Count32 count = 1) {
    histogram_tester_.ExpectUniqueSample(
        "Prerender.Experimental.ActivationNavigationParamsMatch."
        "SpeculationRule",
        result, count);
  }

  void ExpectBucketCountOfActivationNavigationParamsMatch(
      PrerenderHost::ActivationNavigationParamsMatch result,
      base::HistogramBase::Count32 count = 1) {
    histogram_tester_.ExpectBucketCount(
        "Prerender.Experimental.ActivationNavigationParamsMatch."
        "SpeculationRule",
        result, count);
  }

  PrerenderHostRegistry& registry() {
    return *contents()->GetPrerenderHostRegistry();
  }

  base::HistogramTester& histogram_tester() { return histogram_tester_; }

 private:
  test::ScopedPrerenderFeatureList scoped_feature_list_;
  base::test::ScopedFeatureList scoped_feature_list_prerender2_fallback_;
  base::HistogramTester histogram_tester_;

 protected:
  base::TestMemoryConsumerRegistry test_registry_;
  std::unique_ptr<test::ScopedPrerenderWebContentsDelegate>
      web_contents_delegate_;
  // Prevent `DCHECK(g_instance)` failure in
  // `VariationsIdsProvider::GetInstance()` via
  // `PrefetchContainer::MakeInitialResourceRequest()`.
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_;
};

TEST_F(PrerenderHostRegistryTest, CreateAndStartHost_SpeculationRule) {
  const GURL kPrerenderingUrl("https://example.com/next");
  const PrerenderHostId prerender_host_id =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          kPrerenderingUrl, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()));
  ASSERT_TRUE(prerender_host_id);
  PrerenderHost* prerender_host =
      registry().FindNonReservedHostById(prerender_host_id);
  CommitPrerenderNavigation(*prerender_host);

  contents()->ActivatePrerenderedPage(kPrerenderingUrl);

  // "Navigation.TimeToActivatePrerender.SpeculationRule" histogram should be
  // recorded on every prerender activation.
  histogram_tester().ExpectTotalCount(
      "Navigation.TimeToActivatePrerender.SpeculationRule", 1u);
}

// Helper observer to trigger a prerender request and cancel the current
// prerender while `is_starting_prerendering_` is true.
class PrerenderStarterObserver : public WebContentsObserver {
 public:
  explicit PrerenderStarterObserver(WebContents* web_contents,
                                    PrerenderHostRegistry* registry,
                                    PrerenderAttributes attributes)
      : WebContentsObserver(web_contents),
        registry_(registry),
        attributes_(std::move(attributes)) {}

  void DidStartNavigation(NavigationHandle* navigation_handle) override {
    if (triggered_) {
      return;
    }
    triggered_ = true;
    // 1. Trigger a new prerender (host1) while `is_starting_prerendering_` is
    // true.
    created_host_id_ = registry_->CreateAndStartHost(attributes_);

    // 2. Cancel the starting prerender (host0) while
    // `is_starting_prerendering_` is true. Because `CancelHosts()` starts the
    // next pending prerender asynchronously in a posted task, host1 remains in
    // `pending_prerenders_` with `running_prerender_host_id_` null until that
    // task runs.
    PrerenderHostId host_id0 = registry_->GetPrerenderHostIdForNavigation(
        static_cast<NavigationRequest*>(navigation_handle));
    if (host_id0) {
      registry_->CancelHost(host_id0, PrerenderFinalStatus::kDestroyed);
    }
  }

  PrerenderHostId created_host_id() const { return created_host_id_; }

 private:
  raw_ptr<PrerenderHostRegistry> registry_;
  PrerenderAttributes attributes_;
  bool triggered_ = false;
  PrerenderHostId created_host_id_;
};

// Regression test for crbug.com/553069087.
//
// Tests that creating a new prerender host when another prerender is already
// queued in `pending_prerenders_` doesn't crash, and the new host is kept
// pending. The test param indicates whether the initiator is in background.
class PrerenderHostRegistryPendingPrerendersTest
    : public PrerenderHostRegistryTest,
      public testing::WithParamInterface<bool> {
 public:
  bool IsInitiatorInBackground() const { return GetParam(); }
};

INSTANTIATE_TEST_SUITE_P(All,
                         PrerenderHostRegistryPendingPrerendersTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "Background" : "Foreground";
                         });

TEST_P(PrerenderHostRegistryPendingPrerendersTest,
       CreateAndStartHost_WhenPendingPrerendersExist) {
  const GURL kUrl0("https://example.com/page0");
  const GURL kUrl1("https://example.com/page1");
  const GURL kUrl2("https://example.com/page2");

  // 1. Put tab in background if needed.
  if (IsInitiatorInBackground()) {
    contents()->WasHidden();
  }

  PrerenderStarterObserver observer(
      contents(), &registry(),
      GeneratePrerenderAttributes(
          kUrl1, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()));

  // 2. Create host0. While host0 is starting, DidStartNavigation creates host1
  // and cancels host0. This leaves host1 in `pending_prerenders_` while
  // `running_prerender_host_id_` is null (and, in the background case,
  // `PrerenderCanBeStartedWhenInitiatorIsInBackground()` is true).
  const PrerenderHostId host_id0 =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          kUrl0, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()));
  EXPECT_FALSE(host_id0);
  EXPECT_EQ(registry().GetPendingPrerendersCountForTesting(), 1u);

  // The nested `CreateAndStartHost()` should return the id of host1 that is
  // kept pending.
  const PrerenderHostId host_id1 = observer.created_host_id();
  ASSERT_TRUE(host_id1);
  EXPECT_EQ(registry().GetPendingPrerenderFrontForTesting(), host_id1);

  // 3. Create host2.
  // Because `running_prerender_host_id_` is null (and background starting is
  // allowed), `CreateAndStartHost()` calls
  // `StartPrerendering(PrerenderHostId())`, which dequeues and starts host1
  // from the front of `pending_prerenders_`.
  const PrerenderHostId host_id2 =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          kUrl2, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()));
  ASSERT_TRUE(host_id2);

  // host1 should be started, and host2 should be kept pending.
  EXPECT_TRUE(registry().FindNonReservedHostById(host_id1));
  EXPECT_TRUE(registry().FindNonReservedHostById(host_id2));
  EXPECT_EQ(registry().GetPendingPrerendersCountForTesting(), 1u);
  EXPECT_EQ(registry().GetPendingPrerenderFrontForTesting(), host_id2);
}

// Helper observer to cancel a prerender for `url` when its initial prerendering
// navigation starts. This makes `PrerenderHost::StartPrerendering()` fail.
class PrerenderCancelOnStartObserver : public WebContentsObserver {
 public:
  PrerenderCancelOnStartObserver(WebContents* web_contents,
                                 PrerenderHostRegistry* registry,
                                 const GURL& url)
      : WebContentsObserver(web_contents), registry_(registry), url_(url) {}

  void DidStartNavigation(NavigationHandle* navigation_handle) override {
    if (navigation_handle->GetURL() != url_) {
      return;
    }
    PrerenderHostId host_id = registry_->GetPrerenderHostIdForNavigation(
        static_cast<NavigationRequest*>(navigation_handle));
    if (host_id) {
      registry_->CancelHost(host_id, PrerenderFinalStatus::kDestroyed);
    }
  }

 private:
  raw_ptr<PrerenderHostRegistry> registry_;
  const GURL url_;
};

// Regression test for crbug.com/553069087.
//
// Tests that creating a new prerender host doesn't crash after the pending
// prerender at the head of the queue fails to start in the foreground.
TEST_F(PrerenderHostRegistryTest,
       CreateAndStartHost_AfterPendingPrerenderFailedToStart) {
  const GURL kUrl0("https://example.com/page0");
  const GURL kUrl1("https://example.com/page1");
  const GURL kUrl2("https://example.com/page2");
  const GURL kUrl3("https://example.com/page3");

  auto create_and_start_host = [&](const GURL& url) {
    return registry().CreateAndStartHost(GeneratePrerenderAttributes(
        url, PreloadingTriggerType::kSpeculationRule, "",
        blink::mojom::SpeculationEagerness::kImmediate,
        contents()->GetPrimaryMainFrame()));
  };

  // 1. Start host0, and queue host1 and host2 while host0 is running.
  const PrerenderHostId host_id0 = create_and_start_host(kUrl0);
  ASSERT_TRUE(host_id0);
  const PrerenderHostId host_id1 = create_and_start_host(kUrl1);
  ASSERT_TRUE(host_id1);
  const PrerenderHostId host_id2 = create_and_start_host(kUrl2);
  ASSERT_TRUE(host_id2);
  EXPECT_EQ(registry().GetPendingPrerendersCountForTesting(), 2u);

  // 2. Finish the prerender initial navigation of host0. This starts host1, but
  // host1 fails to start and is cancelled. Because `CancelHosts()` starts the
  // next pending prerender asynchronously in a posted task, host2 remains in
  // `pending_prerenders_` with `running_prerender_host_id_` null until that
  // task runs.
  PrerenderCancelOnStartObserver observer(contents(), &registry(), kUrl1);
  CommitPrerenderNavigation(*registry().FindNonReservedHostById(host_id0));
  EXPECT_FALSE(registry().FindNonReservedHostById(host_id1));
  EXPECT_EQ(registry().GetPendingPrerendersCountForTesting(), 1u);
  EXPECT_EQ(registry().GetPendingPrerenderFrontForTesting(), host_id2);

  // 3. Create host3. This starts host2 at the head of the queue, and host3
  // should be kept pending.
  const PrerenderHostId host_id3 = create_and_start_host(kUrl3);
  ASSERT_TRUE(host_id3);
  EXPECT_TRUE(registry().FindNonReservedHostById(host_id2));
  EXPECT_TRUE(registry().FindNonReservedHostById(host_id3));
  EXPECT_EQ(registry().GetPendingPrerendersCountForTesting(), 1u);
  EXPECT_EQ(registry().GetPendingPrerenderFrontForTesting(), host_id3);
}

// Base fixture for tests verifying that pending prerenders are started in a
// posted non-nestable task rather than synchronously.
class PrerenderHostRegistryAsyncStartTest : public PrerenderHostRegistryTest {
 protected:
  PrerenderHostId CreateAndStartHostForUrl(const GURL& url) {
    return registry().CreateAndStartHost(GeneratePrerenderAttributes(
        url, PreloadingTriggerType::kSpeculationRule, "",
        blink::mojom::SpeculationEagerness::kImmediate,
        contents()->GetPrimaryMainFrame()));
  }

  bool HasStarted(PrerenderHostId host_id) {
    PrerenderHost* host = registry().FindNonReservedHostById(host_id);
    return host && host->GetInitialNavigationId().has_value();
  }

  // Starts `running_host_id_` and queues `pending_host_id_` behind it in
  // `pending_prerenders_` while the initiator is visible.
  void QueuePendingPrerenderBehindRunningPrerender() {
    running_host_id_ =
        CreateAndStartHostForUrl(GURL("https://example.com/running"));
    ASSERT_TRUE(running_host_id_);
    ASSERT_TRUE(HasStarted(running_host_id_));
    pending_host_id_ =
        CreateAndStartHostForUrl(GURL("https://example.com/pending"));
    ASSERT_TRUE(pending_host_id_);
    ASSERT_FALSE(HasStarted(pending_host_id_));
    ASSERT_EQ(registry().GetPendingPrerenderFrontForTesting(),
              pending_host_id_);
  }

  // Runs `trigger` and expects `pending_host_id_` to start in a posted task:
  // not synchronously in `trigger`, and not in a nested run loop that the
  // caller of `trigger` may run.
  //
  // To check the latter, `trigger` is called from a posted task (the outer
  // task), and the outer task then runs a nested run loop. This needs the outer
  // task because a run loop started directly by the test body is not nested and
  // would run the start task. The task posted to the nested loop makes sure
  // that the loop actually runs tasks, while the pending prerender still
  // doesn't start in it. The pending prerender should start after the outer
  // task returns.
  void ExpectPendingPrerenderStartsAsynchronously(base::OnceClosure trigger) {
    // The outer task.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindLambdaForTesting([&]() {
          // The pending prerender should not start synchronously.
          std::move(trigger).Run();
          EXPECT_FALSE(HasStarted(pending_host_id_));
          EXPECT_EQ(registry().GetPendingPrerendersCountForTesting(), 1u);
          EXPECT_EQ(registry().GetPendingPrerenderFrontForTesting(),
                    pending_host_id_);

          // Nor in the nested run loop, even though it runs other tasks.
          bool nested_task_ran = false;
          base::RunLoop nested_loop(base::RunLoop::Type::kNestableTasksAllowed);
          base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
              FROM_HERE, base::BindLambdaForTesting([&]() {
                nested_task_ran = true;
                nested_loop.Quit();
              }));
          nested_loop.Run();
          EXPECT_TRUE(nested_task_ran);
          EXPECT_FALSE(HasStarted(pending_host_id_));
        }));

    // The pending prerender should start in the posted task after the outer
    // task returns.
    base::RunLoop().RunUntilIdle();
    EXPECT_TRUE(HasStarted(pending_host_id_));
    EXPECT_EQ(registry().GetPendingPrerendersCountForTesting(), 0u);
  }

  PrerenderHostId running_host_id_;
  PrerenderHostId pending_host_id_;
};

// Cancelling the running prerender while another prerender is pending should
// start the pending prerender in a posted task: not synchronously in
// `CancelHost()`, and not in a nested run loop.
TEST_F(PrerenderHostRegistryAsyncStartTest,
       CancelRunningHostStartsPendingPrerenderAsynchronously) {
  ASSERT_NO_FATAL_FAILURE(QueuePendingPrerenderBehindRunningPrerender());

  ExpectPendingPrerenderStartsAsynchronously(base::BindLambdaForTesting([&]() {
    registry().CancelHost(running_host_id_, PrerenderFinalStatus::kDestroyed);
  }));
  EXPECT_FALSE(registry().FindNonReservedHostById(running_host_id_));
}

// Cancelling the running host and then cancelling the first pending host before
// the posted task runs should skip the cancelled host and start the remaining
// pending host in the posted task.
TEST_F(PrerenderHostRegistryAsyncStartTest, CancelPendingHostBeforeTaskRuns) {
  running_host_id_ =
      CreateAndStartHostForUrl(GURL("https://example.com/running"));
  ASSERT_TRUE(running_host_id_);
  ASSERT_TRUE(HasStarted(running_host_id_));
  const PrerenderHostId cancelled_pending_id =
      CreateAndStartHostForUrl(GURL("https://example.com/cancelled"));
  ASSERT_TRUE(cancelled_pending_id);
  pending_host_id_ =
      CreateAndStartHostForUrl(GURL("https://example.com/pending"));
  ASSERT_TRUE(pending_host_id_);
  ASSERT_EQ(registry().GetPendingPrerendersCountForTesting(), 2u);

  registry().CancelHost(running_host_id_, PrerenderFinalStatus::kDestroyed);
  ASSERT_FALSE(HasStarted(cancelled_pending_id));
  ASSERT_FALSE(HasStarted(pending_host_id_));

  registry().CancelHost(cancelled_pending_id, PrerenderFinalStatus::kDestroyed);
  EXPECT_FALSE(registry().FindNonReservedHostById(cancelled_pending_id));
  EXPECT_FALSE(HasStarted(pending_host_id_));
  EXPECT_EQ(registry().GetPendingPrerendersCountForTesting(), 1u);
  EXPECT_EQ(registry().GetPendingPrerenderFrontForTesting(), pending_host_id_);

  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(HasStarted(pending_host_id_));
  EXPECT_EQ(registry().GetPendingPrerendersCountForTesting(), 0u);
}

// Calling `CancelAllHosts()` while the task posted by `CancelHost()` is pending
// should clear the queue and make the posted task a no-op.
TEST_F(PrerenderHostRegistryAsyncStartTest, CancelAllHostsBeforeTaskRuns) {
  ASSERT_NO_FATAL_FAILURE(QueuePendingPrerenderBehindRunningPrerender());

  registry().CancelHost(running_host_id_, PrerenderFinalStatus::kDestroyed);
  ASSERT_FALSE(HasStarted(pending_host_id_));
  registry().CancelAllHosts(PrerenderFinalStatus::kStop);
  EXPECT_FALSE(registry().FindNonReservedHostById(pending_host_id_));
  EXPECT_EQ(registry().GetPendingPrerendersCountForTesting(), 0u);

  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(registry().GetPendingPrerendersCountForTesting(), 0u);
}

// `CreateAndStartHost()` can be called while the task posted by `CancelHost()`
// is pending. It should start the pending prerender at the head of the queue,
// keep the new one pending, and return the id of the new one. The posted task
// should then do nothing.
TEST_F(PrerenderHostRegistryAsyncStartTest, CreateAndStartHostBeforeTaskRuns) {
  ASSERT_NO_FATAL_FAILURE(QueuePendingPrerenderBehindRunningPrerender());

  registry().CancelHost(running_host_id_, PrerenderFinalStatus::kDestroyed);
  ASSERT_FALSE(HasStarted(pending_host_id_));
  const PrerenderHostId new_host_id =
      CreateAndStartHostForUrl(GURL("https://example.com/new"));
  ASSERT_TRUE(new_host_id);
  EXPECT_TRUE(HasStarted(pending_host_id_));
  EXPECT_FALSE(HasStarted(new_host_id));
  EXPECT_EQ(registry().GetPendingPrerenderFrontForTesting(), new_host_id);

  // The posted task should do nothing because a prerender is running.
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(HasStarted(pending_host_id_));
  ASSERT_TRUE(registry().FindNonReservedHostById(new_host_id));
  EXPECT_FALSE(HasStarted(new_host_id));
  EXPECT_EQ(registry().GetPendingPrerenderFrontForTesting(), new_host_id);
}

// Destroying `WebContents`, and thus the registry, while the task posted by
// `CancelHost()` is pending should be safe.
TEST_F(PrerenderHostRegistryAsyncStartTest, DestroyRegistryBeforeTaskRuns) {
  ASSERT_NO_FATAL_FAILURE(QueuePendingPrerenderBehindRunningPrerender());

  registry().CancelHost(running_host_id_, PrerenderFinalStatus::kDestroyed);
  ASSERT_FALSE(HasStarted(pending_host_id_));
  DeleteContents();
  base::RunLoop().RunUntilIdle();
}

// When a pending prerender is cancelled while starting in
// `StartPrerendering()`, `CancelHosts()` posts an asynchronous task so the next
// pending prerender starts instead of stalling the queue.
TEST_F(PrerenderHostRegistryAsyncStartTest,
       StartNextPendingPrerenderAfterStartFailed) {
  const GURL kUrl0("https://example.com/page0");
  const GURL kUrl1("https://example.com/page1");
  const GURL kUrl2("https://example.com/page2");

  const PrerenderHostId host_id0 = CreateAndStartHostForUrl(kUrl0);
  ASSERT_TRUE(host_id0);
  const PrerenderHostId host_id1 = CreateAndStartHostForUrl(kUrl1);
  ASSERT_TRUE(host_id1);
  const PrerenderHostId host_id2 = CreateAndStartHostForUrl(kUrl2);
  ASSERT_TRUE(host_id2);
  ASSERT_EQ(registry().GetPendingPrerendersCountForTesting(), 2u);

  PrerenderCancelOnStartObserver observer(contents(), &registry(), kUrl1);
  CommitPrerenderNavigation(*registry().FindNonReservedHostById(host_id0));
  EXPECT_FALSE(registry().FindNonReservedHostById(host_id1));
  EXPECT_FALSE(HasStarted(host_id2));
  EXPECT_EQ(registry().GetPendingPrerendersCountForTesting(), 1u);
  EXPECT_EQ(registry().GetPendingPrerenderFrontForTesting(), host_id2);

  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(HasStarted(host_id2));
  EXPECT_EQ(registry().GetPendingPrerendersCountForTesting(), 0u);
}

// Regression tests for crbug.com/590484053.
//
// Tests that a pending prerender is started in a separate task, not
// synchronously in `OnVisibilityChanged()`, when the initiator becomes visible.
class PrerenderHostRegistryStartOnVisibleTest
    : public PrerenderHostRegistryAsyncStartTest {
 protected:
  // Leaves `pending_host_id_` in `pending_prerenders_` while the initiator is
  // hidden. `ready_host_id_` finishes its prerender initial navigation in the
  // background, so `pending_host_id_` can't start until the initiator becomes
  // visible.
  void QueuePendingPrerenderInBackground() {
    ready_host_id_ =
        CreateAndStartHostForUrl(GURL("https://example.com/ready"));
    ASSERT_TRUE(ready_host_id_);
    pending_host_id_ =
        CreateAndStartHostForUrl(GURL("https://example.com/pending"));
    ASSERT_TRUE(pending_host_id_);

    contents()->WasHidden();
    CommitPrerenderNavigation(
        *registry().FindNonReservedHostById(ready_host_id_));
    ASSERT_FALSE(HasStarted(pending_host_id_));
    ASSERT_EQ(registry().GetPendingPrerenderFrontForTesting(),
              pending_host_id_);
  }

  // Leaves `pending_host_id_` in `pending_prerenders_` while the initiator is
  // hidden. `running_host_id_` hasn't finished its prerender initial
  // navigation, so `pending_host_id_` can't start until it finishes or is
  // cancelled.
  void QueuePendingPrerenderBehindRunningPrerenderInBackground() {
    ASSERT_NO_FATAL_FAILURE(QueuePendingPrerenderBehindRunningPrerender());
    contents()->WasHidden();
    ASSERT_FALSE(HasStarted(pending_host_id_));
    ASSERT_EQ(registry().GetPendingPrerenderFrontForTesting(),
              pending_host_id_);
  }

  void ExpectPendingPrerenderStartsAsynchronouslyOnVisible() {
    ExpectPendingPrerenderStartsAsynchronously(
        base::BindLambdaForTesting([&]() { contents()->WasShown(); }));
  }

  PrerenderHostId ready_host_id_;
};

// The pending prerender should start in a task posted when the initiator
// becomes visible, not synchronously in `WasShown()` or in a nested run loop.
TEST_F(PrerenderHostRegistryStartOnVisibleTest,
       StartPendingPrerenderAsynchronously) {
  ASSERT_NO_FATAL_FAILURE(QueuePendingPrerenderInBackground());
  ExpectPendingPrerenderStartsAsynchronouslyOnVisible();
}

// The posted task should check the visibility of the initiator again when it
// runs. If the initiator is hidden before the task runs, the pending prerender
// should not start until the initiator becomes visible again.
TEST_F(PrerenderHostRegistryStartOnVisibleTest,
       DontStartPendingPrerenderIfHiddenBeforeTaskRuns) {
  ASSERT_NO_FATAL_FAILURE(QueuePendingPrerenderInBackground());

  // The initiator gets hidden again before the posted task runs. The pending
  // prerender should not start.
  contents()->WasShown();
  contents()->WasHidden();
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(HasStarted(pending_host_id_));
  EXPECT_EQ(registry().GetPendingPrerendersCountForTesting(), 1u);

  // The pending prerender should start when the initiator becomes visible
  // again.
  contents()->WasShown();
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(HasStarted(pending_host_id_));
}

// `CreateAndStartHost()` can be called while the posted task is pending. It
// should start the pending prerender at the head of the queue, keep the new one
// pending, and return the id of the new one. The posted task should then do
// nothing.
TEST_F(PrerenderHostRegistryStartOnVisibleTest,
       CreateAndStartHostBeforeTaskRuns) {
  ASSERT_NO_FATAL_FAILURE(QueuePendingPrerenderInBackground());

  // A new prerender is triggered before the posted task runs.
  contents()->WasShown();
  ASSERT_FALSE(HasStarted(pending_host_id_));
  const PrerenderHostId new_host_id =
      CreateAndStartHostForUrl(GURL("https://example.com/new"));
  ASSERT_TRUE(new_host_id);
  EXPECT_TRUE(HasStarted(pending_host_id_));
  EXPECT_FALSE(HasStarted(new_host_id));
  EXPECT_EQ(registry().GetPendingPrerenderFrontForTesting(), new_host_id);

  // The posted task should do nothing because a prerender is running.
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(HasStarted(pending_host_id_));
  ASSERT_TRUE(registry().FindNonReservedHostById(new_host_id));
  EXPECT_FALSE(HasStarted(new_host_id));
  EXPECT_EQ(registry().GetPendingPrerenderFrontForTesting(), new_host_id);
}

class CancelHostOnVisibleObserver : public WebContentsObserver {
 public:
  CancelHostOnVisibleObserver(WebContents* web_contents,
                              PrerenderHostRegistry* registry,
                              PrerenderHostId host_id)
      : WebContentsObserver(web_contents),
        registry_(registry),
        host_id_(host_id) {}

  void OnVisibilityChanged(Visibility visibility) override {
    if (visibility == Visibility::VISIBLE) {
      registry_->CancelHost(host_id_, PrerenderFinalStatus::kTriggerDestroyed);
    }
  }

 private:
  raw_ptr<PrerenderHostRegistry> registry_;
  const PrerenderHostId host_id_;
};

TEST_F(PrerenderHostRegistryStartOnVisibleTest,
       CancelHostInSameVisibilityNotification) {
  ASSERT_NO_FATAL_FAILURE(QueuePendingPrerenderInBackground());

  CancelHostOnVisibleObserver observer(contents(), &registry(), ready_host_id_);
  ExpectPendingPrerenderStartsAsynchronouslyOnVisible();
  EXPECT_FALSE(registry().FindNonReservedHostById(ready_host_id_));
}

TEST_F(PrerenderHostRegistryStartOnVisibleTest,
       CancelRunningHostInSameVisibilityNotification) {
  ASSERT_NO_FATAL_FAILURE(
      QueuePendingPrerenderBehindRunningPrerenderInBackground());

  CancelHostOnVisibleObserver observer(contents(), &registry(),
                                       running_host_id_);
  ExpectPendingPrerenderStartsAsynchronouslyOnVisible();
  EXPECT_FALSE(registry().FindNonReservedHostById(running_host_id_));
}

TEST_F(PrerenderHostRegistryStartOnVisibleTest, CancelHostBeforeTaskRuns) {
  ASSERT_NO_FATAL_FAILURE(QueuePendingPrerenderInBackground());

  contents()->WasShown();
  ASSERT_FALSE(HasStarted(pending_host_id_));
  registry().CancelHost(ready_host_id_,
                        PrerenderFinalStatus::kTriggerDestroyed);
  EXPECT_FALSE(registry().FindNonReservedHostById(ready_host_id_));
  EXPECT_FALSE(HasStarted(pending_host_id_));
  EXPECT_EQ(registry().GetPendingPrerendersCountForTesting(), 1u);
  EXPECT_EQ(registry().GetPendingPrerenderFrontForTesting(), pending_host_id_);

  // The pending prerender should start in the posted task.
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(HasStarted(pending_host_id_));
  EXPECT_EQ(registry().GetPendingPrerendersCountForTesting(), 0u);
}

// Destroying `WebContents`, and thus the registry, while the posted task is
// pending should be safe.
TEST_F(PrerenderHostRegistryStartOnVisibleTest, DestroyRegistryBeforeTaskRuns) {
  ASSERT_NO_FATAL_FAILURE(QueuePendingPrerenderInBackground());

  contents()->WasShown();
  ASSERT_FALSE(HasStarted(pending_host_id_));
  DeleteContents();
  base::RunLoop().RunUntilIdle();
}

TEST_F(PrerenderHostRegistryTest, CreateAndStartHost_Embedder_DirectURLInput) {
  const GURL kPrerenderingUrl("https://example.com/next");
  const PrerenderHostId prerender_host_id =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          kPrerenderingUrl, PreloadingTriggerType::kEmbedder, "DirectURLInput",
          std::nullopt, contents()->GetPrimaryMainFrame()));
  ASSERT_TRUE(prerender_host_id);
  PrerenderHost* prerender_host =
      registry().FindNonReservedHostById(prerender_host_id);
  CommitPrerenderNavigation(*prerender_host);

  contents()->ActivatePrerenderedPageFromAddressBar(kPrerenderingUrl);

  // "Navigation.TimeToActivatePrerender.Embedder_DirectURLInput" histogram
  // should be recorded on every prerender activation.
  histogram_tester().ExpectTotalCount(
      "Navigation.TimeToActivatePrerender.Embedder_DirectURLInput", 1u);
}

TEST_F(PrerenderHostRegistryTest, CreateAndStartHost_PreloadingConfigHoldback) {
  content::test::PreloadingConfigOverride preloading_config_override;
  preloading_config_override.SetHoldback(
      PreloadingType::kPrerender,
      content_preloading_predictor::kSpeculationRules, true);
  const GURL kPrerenderingUrl("https://example.com/next");
  auto* preloading_data = PreloadingData::GetOrCreateForWebContents(contents());
  PreloadingURLMatchCallback same_url_matcher =
      PreloadingData::GetSameURLMatcher(kPrerenderingUrl);
  PreloadingAttempt* preloading_attempt = preloading_data->AddPreloadingAttempt(
      content_preloading_predictor::kSpeculationRules,
      PreloadingType::kPrerender, std::move(same_url_matcher),
      contents()->GetPrimaryMainFrame()->GetPageUkmSourceId());
  const PrerenderHostId prerender_host_id = registry().CreateAndStartHost(
      GeneratePrerenderAttributes(
          kPrerenderingUrl, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()),
      preloading_attempt);
  EXPECT_FALSE(prerender_host_id);
}

TEST_F(PrerenderHostRegistryTest,
       CreateAndStartHost_HoldbackOverride_Holdback) {
  const GURL kPrerenderingUrl("https://example.com/next");
  auto* preloading_data = PreloadingData::GetOrCreateForWebContents(contents());
  PreloadingURLMatchCallback same_url_matcher =
      PreloadingData::GetSameURLMatcher(kPrerenderingUrl);
  PreloadingAttempt* preloading_attempt = preloading_data->AddPreloadingAttempt(
      content_preloading_predictor::kSpeculationRules,
      PreloadingType::kPrerender, std::move(same_url_matcher),
      contents()->GetPrimaryMainFrame()->GetPageUkmSourceId());

  auto attributes = GeneratePrerenderAttributes(
      kPrerenderingUrl, PreloadingTriggerType::kSpeculationRule, "",
      blink::mojom::SpeculationEagerness::kImmediate,
      contents()->GetPrimaryMainFrame());
  attributes.holdback_status_override = PreloadingHoldbackStatus::kHoldback;

  const PrerenderHostId prerender_host_id =
      registry().CreateAndStartHost(attributes, preloading_attempt);

  EXPECT_FALSE(prerender_host_id);
}

TEST_F(PrerenderHostRegistryTest, CreateAndStartHost_HoldbackOverride_Allowed) {
  content::test::PreloadingConfigOverride preloading_config_override;
  preloading_config_override.SetHoldback(
      PreloadingType::kPrerender,
      content_preloading_predictor::kSpeculationRules, true);
  const GURL kPrerenderingUrl("https://example.com/next");
  auto* preloading_data = PreloadingData::GetOrCreateForWebContents(contents());
  PreloadingURLMatchCallback same_url_matcher =
      PreloadingData::GetSameURLMatcher(kPrerenderingUrl);
  PreloadingAttempt* preloading_attempt = preloading_data->AddPreloadingAttempt(
      content_preloading_predictor::kSpeculationRules,
      PreloadingType::kPrerender, std::move(same_url_matcher),
      contents()->GetPrimaryMainFrame()->GetPageUkmSourceId());

  auto attributes = GeneratePrerenderAttributes(
      kPrerenderingUrl, PreloadingTriggerType::kSpeculationRule, "",
      blink::mojom::SpeculationEagerness::kImmediate,
      contents()->GetPrimaryMainFrame());
  attributes.holdback_status_override = PreloadingHoldbackStatus::kAllowed;

  const PrerenderHostId prerender_host_id =
      registry().CreateAndStartHost(attributes, preloading_attempt);
  ASSERT_TRUE(prerender_host_id);

  PrerenderHost* prerender_host =
      registry().FindNonReservedHostById(prerender_host_id);
  CommitPrerenderNavigation(*prerender_host);

  contents()->ActivatePrerenderedPage(kPrerenderingUrl);

  // "Navigation.TimeToActivatePrerender.SpeculationRule" histogram should be
  // recorded on every prerender activation.
  histogram_tester().ExpectTotalCount(
      "Navigation.TimeToActivatePrerender.SpeculationRule", 1u);
}

TEST_F(PrerenderHostRegistryTest, CreateAndStartHostForSameURL) {
  const GURL kPrerenderingUrl("https://example.com/next");

  const PrerenderHostId prerender_host_id1 =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          kPrerenderingUrl, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()));
  EXPECT_TRUE(prerender_host_id1);
  PrerenderHost* prerender_host1 =
      registry().FindNonReservedHostById(prerender_host_id1);

  // Start the prerender host for the same URL. This second host should be
  // ignored, and the first host should still be findable.
  const PrerenderHostId prerender_host_id2 =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          kPrerenderingUrl, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()));
  EXPECT_FALSE(prerender_host_id2);
  EXPECT_EQ(registry().FindHostByUrlForTesting(kPrerenderingUrl),
            prerender_host1);
  CommitPrerenderNavigation(*prerender_host1);

  contents()->ActivatePrerenderedPage(kPrerenderingUrl);
}

// Tests that PrerenderHostRegistry limits the number of started prerenders
// to a specific number, and after once the prerender page was activated,
// PrerenderHostRegistry can start prerendering a new one.
TEST_F(PrerenderHostRegistryTest, NumberLimit_Activation) {
  std::vector<PrerenderHostId> prerender_host_ids;
  std::vector<GURL> prerendering_urls;
  for (int i = 0;
       i <
       PrerenderHostRegistry::kMaxRunningSpeculationRulesImmediatePrerenders +
           1;
       i++) {
    const GURL prerendering_url("https://example.com/next" +
                                base::NumberToString(i));
    PrerenderHostId prerender_host_id =
        registry().CreateAndStartHost(GeneratePrerenderAttributes(
            prerendering_url, PreloadingTriggerType::kSpeculationRule, "",
            blink::mojom::SpeculationEagerness::kImmediate,
            contents()->GetPrimaryMainFrame()));

    prerender_host_ids.push_back(prerender_host_id);
    prerendering_urls.push_back(prerendering_url);
  }

  // PrerenderHostRegistry should only start prerendering within the limit.
  for (int i = 0;
       i <
       PrerenderHostRegistry::kMaxRunningSpeculationRulesImmediatePrerenders;
       i++) {
    EXPECT_TRUE(prerender_host_ids[i]);
  }
  EXPECT_FALSE(
      prerender_host_ids[PrerenderHostRegistry::
                             kMaxRunningSpeculationRulesImmediatePrerenders]);
  ExpectUniqueSampleOfSpeculationRuleFinalStatus(
      PrerenderFinalStatus::kMaxNumOfRunningImmediatePrerendersExceeded);

  // Activate the first prerender.
  PrerenderHost* prerender_host =
      registry().FindHostByUrlForTesting(prerendering_urls[0]);
  CommitPrerenderNavigation(*prerender_host);
  contents()->ActivatePrerenderedPage(prerendering_urls[0]);

  // After the first prerender page was activated, PrerenderHostRegistry can
  // start prerendering a new one.
  PrerenderHostId prerender_host_id =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          prerendering_urls[PrerenderHostRegistry::
                                kMaxRunningSpeculationRulesImmediatePrerenders],
          PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()));
  EXPECT_TRUE(prerender_host_id);
  ExpectBucketCountOfSpeculationRuleFinalStatus(
      PrerenderFinalStatus::kMaxNumOfRunningImmediatePrerendersExceeded);
}

// Tests that PrerenderHostRegistry limits the number of started prerenders
// to a specific number, and new candidates can be processed after the initiator
// page navigates to a new same-origin page.
TEST_F(PrerenderHostRegistryTest, NumberLimit_SameOriginNavigateAway) {
  RenderFrameHostImpl* render_frame_host = contents()->GetPrimaryMainFrame();
  ASSERT_TRUE(render_frame_host);

  mojo::Remote<blink::mojom::SpeculationHost> remote1;
  SpeculationHostImpl::Bind(render_frame_host,
                            remote1.BindNewPipeAndPassReceiver());
  ASSERT_TRUE(remote1.is_connected());

  std::vector<GURL> prerendering_urls;
  for (int i = 0;
       i <
       PrerenderHostRegistry::kMaxRunningSpeculationRulesImmediatePrerenders +
           1;
       i++) {
    prerendering_urls.emplace_back("https://example.com/next" +
                                   base::NumberToString(i));
  }
  SendCandidates(prerendering_urls, remote1);

  // PrerenderHostRegistry should only start prerenderings within the limit.
  for (int i = 0;
       i <
       PrerenderHostRegistry::kMaxRunningSpeculationRulesImmediatePrerenders;
       i++) {
    ASSERT_NE(registry().FindHostByUrlForTesting(prerendering_urls[i]),
              nullptr);
  }
  ASSERT_EQ(registry().FindHostByUrlForTesting(
                prerendering_urls
                    [PrerenderHostRegistry::
                         kMaxRunningSpeculationRulesImmediatePrerenders]),
            nullptr);
  ExpectUniqueSampleOfSpeculationRuleFinalStatus(
      PrerenderFinalStatus::kMaxNumOfRunningImmediatePrerendersExceeded);

  // The initiator document navigates away.
  render_frame_host =
      NavigatePrimaryPage(contents(), GURL("https://example.com/elsewhere"));

  // After the initiator page navigates away, the started prerendering should be
  // cancelled, and PrerenderHostRegistry can start prerendering a new one.
  for (int i = 0;
       i <
       PrerenderHostRegistry::kMaxRunningSpeculationRulesImmediatePrerenders +
           1;
       i++) {
    EXPECT_EQ(registry().FindHostByUrlForTesting(prerendering_urls[i]),
              nullptr);
  }
  mojo::Remote<blink::mojom::SpeculationHost> remote2;
  SpeculationHostImpl::Bind(render_frame_host,
                            remote2.BindNewPipeAndPassReceiver());
  SendCandidate(
      prerendering_urls[PrerenderHostRegistry::
                            kMaxRunningSpeculationRulesImmediatePrerenders],
      remote2);

  EXPECT_NE(registry().FindHostByUrlForTesting(
                prerendering_urls
                    [PrerenderHostRegistry::
                         kMaxRunningSpeculationRulesImmediatePrerenders]),
            nullptr);
  ExpectBucketCountOfSpeculationRuleFinalStatus(
      PrerenderFinalStatus::kMaxNumOfRunningImmediatePrerendersExceeded);
}

// Tests that PrerenderHostRegistry limits the number of started prerenders
// to a specific number, and new candidates can be processed after the initiator
// page navigates to a new cross-origin page.
TEST_F(PrerenderHostRegistryTest, NumberLimit_CrossOriginNavigateAway) {
  RenderFrameHostImpl* render_frame_host = contents()->GetPrimaryMainFrame();
  ASSERT_TRUE(render_frame_host);

  mojo::Remote<blink::mojom::SpeculationHost> remote1;
  SpeculationHostImpl::Bind(render_frame_host,
                            remote1.BindNewPipeAndPassReceiver());
  ASSERT_TRUE(remote1.is_connected());

  std::vector<GURL> prerendering_urls;
  for (int i = 0;
       i <
       PrerenderHostRegistry::kMaxRunningSpeculationRulesImmediatePrerenders +
           1;
       i++) {
    prerendering_urls.emplace_back("https://example.com/next" +
                                   base::NumberToString(i));
  }
  SendCandidates(prerendering_urls, remote1);

  // PrerenderHostRegistry should only start prerenderings within the limit.
  for (int i = 0;
       i <
       PrerenderHostRegistry::kMaxRunningSpeculationRulesImmediatePrerenders;
       i++) {
    ASSERT_NE(registry().FindHostByUrlForTesting(prerendering_urls[i]),
              nullptr);
  }
  ASSERT_EQ(registry().FindHostByUrlForTesting(
                prerendering_urls
                    [PrerenderHostRegistry::
                         kMaxRunningSpeculationRulesImmediatePrerenders]),
            nullptr);
  ExpectUniqueSampleOfSpeculationRuleFinalStatus(
      PrerenderFinalStatus::kMaxNumOfRunningImmediatePrerendersExceeded);

  // The initiator document navigates away to a cross-origin page.
  render_frame_host =
      NavigatePrimaryPage(contents(), GURL("https://example.org/"));

  // After the initiator page navigates away, the started prerendering should be
  // cancelled, and PrerenderHostRegistry can start prerendering a new one.
  for (int i = 0;
       i <
       PrerenderHostRegistry::kMaxRunningSpeculationRulesImmediatePrerenders +
           1;
       i++) {
    EXPECT_EQ(registry().FindHostByUrlForTesting(prerendering_urls[i]),
              nullptr);
  }
  mojo::Remote<blink::mojom::SpeculationHost> remote2;
  SpeculationHostImpl::Bind(render_frame_host,
                            remote2.BindNewPipeAndPassReceiver());
  const GURL prerendering_url("https://example.org/next");
  SendCandidate(prerendering_url, remote2);
  EXPECT_NE(registry().FindHostByUrlForTesting(prerendering_url), nullptr);
  ExpectBucketCountOfSpeculationRuleFinalStatus(
      PrerenderFinalStatus::kMaxNumOfRunningImmediatePrerendersExceeded);
}

class PrerenderHostRegistryLimitGroupTest
    : public PrerenderHostRegistryTest,
      public testing::WithParamInterface<bool> {
 public:
  using PrerenderLimitGroup = PrerenderHostRegistry::PrerenderLimitGroup;

  void SetUp() override {
    feature_list_.InitWithFeatures({base::kStatefulMemoryPressure,
                                    blink::features::kPrerender2MemoryControls},
                                   {});
    PrerenderHostRegistryTest::SetUp();
  }

  const std::string histogram_suffix = "EmbedderSuffixForTest";

  bool IsNewTabTrigger(PrerenderLimitGroup limit_group) {
    return GetParam() && limit_group != PrerenderLimitGroup::kEmbedder;
  }

  PrerenderHostId CreateAndStartHostByLimitGroup(
      PrerenderLimitGroup limit_group) {
    static int unique_id = 0;
    const GURL prerendering_url("https://example.com/next_" +
                                base::NumberToString(unique_id));
    unique_id++;
    auto prerender_attributes = [&] {
      switch (limit_group) {
        case PrerenderLimitGroup::kSpeculationRulesImmediate:
          return GeneratePrerenderAttributes(
              prerendering_url, PreloadingTriggerType::kSpeculationRule, "",
              blink::mojom::SpeculationEagerness::kImmediate,
              contents()->GetPrimaryMainFrame());
        case PrerenderLimitGroup::kSpeculationRulesNonImmediate:
          return GeneratePrerenderAttributes(
              prerendering_url, PreloadingTriggerType::kSpeculationRule, "",
              blink::mojom::SpeculationEagerness::kModerate,
              contents()->GetPrimaryMainFrame());
        case PrerenderLimitGroup::kEmbedder:
          return GeneratePrerenderAttributes(
              prerendering_url, PreloadingTriggerType::kEmbedder,
              histogram_suffix, std::nullopt, nullptr);
      }
    }();

    PreloadingPredictor embedder_predictor(100, "Embedder");

    PreloadingPredictor creating_predictor = [&] {
      switch (limit_group) {
        case PrerenderLimitGroup::kSpeculationRulesImmediate:
        case PrerenderLimitGroup::kSpeculationRulesNonImmediate:
          return content_preloading_predictor::kSpeculationRules;
        case PrerenderLimitGroup::kEmbedder:
          return embedder_predictor;
      }
    }();
    PreloadingPredictor enacting_predictor = [&] {
      switch (limit_group) {
        case PrerenderLimitGroup::kSpeculationRulesImmediate:
          return content_preloading_predictor::kSpeculationRules;
        case PrerenderLimitGroup::kSpeculationRulesNonImmediate:
          // Arbitrarily chosen non-immediate predictor.
          return preloading_predictor::kUrlPointerDownOnAnchor;
        case PrerenderLimitGroup::kEmbedder:
          return embedder_predictor;
      }
    }();

    return IsNewTabTrigger(limit_group)
               ? registry().CreateAndStartHostForNewTab(
                     prerender_attributes, creating_predictor,
                     enacting_predictor, PreloadingConfidence{100})
               : registry().CreateAndStartHost(prerender_attributes);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         PrerenderHostRegistryLimitGroupTest,
                         testing::Bool());

TEST_P(PrerenderHostRegistryLimitGroupTest, Immediate) {
  // Starts the immediate prerenders as many times as the specific limit.
  for (int i = 0;
       i <
       PrerenderHostRegistry::kMaxRunningSpeculationRulesImmediatePrerenders;
       i++) {
    PrerenderHostId prerender_host_id = CreateAndStartHostByLimitGroup(
        PrerenderLimitGroup::kSpeculationRulesImmediate);
    EXPECT_TRUE(prerender_host_id);
  }

  // If we try to start immediate prerenders after reaching the limit, that
  // should be canceled with kMaxNumOfRunningImmediatePrerendersExceeded.
  PrerenderHostId prerender_host_id_immediate_exceeded =
      CreateAndStartHostByLimitGroup(
          PrerenderLimitGroup::kSpeculationRulesImmediate);
  EXPECT_FALSE(prerender_host_id_immediate_exceeded);
  ExpectUniqueSampleOfSpeculationRuleFinalStatus(
      PrerenderFinalStatus::kMaxNumOfRunningImmediatePrerendersExceeded, 1);

  // On the other hand, prerenders belonging to different limit
  // group(non-immediate, embedder) can still be started.
  PrerenderHostId prerender_host_id_non_immediate =
      CreateAndStartHostByLimitGroup(
          PrerenderLimitGroup::kSpeculationRulesNonImmediate);
  PrerenderHostId prerender_host_id_embedder =
      CreateAndStartHostByLimitGroup(PrerenderLimitGroup::kEmbedder);
  EXPECT_TRUE(prerender_host_id_non_immediate);
  EXPECT_TRUE(prerender_host_id_embedder);
  ExpectUniqueSampleOfSpeculationRuleFinalStatus(
      PrerenderFinalStatus::kMaxNumOfRunningImmediatePrerendersExceeded, 1);
  ExpectUniqueSampleOfEmbedderFinalStatus(
      PrerenderFinalStatus::kMaxNumOfRunningEmbedderPrerendersExceeded,
      histogram_suffix, 0);
}

TEST_P(PrerenderHostRegistryLimitGroupTest, NonImmediate) {
  std::vector<PrerenderHostId> started_prerender_ids;

  // Starts the non-immediate prerenders as many times as the specific limit.
  for (int i = 0;
       i <
       PrerenderHostRegistry::kMaxRunningSpeculationRulesNonImmediatePrerenders;
       i++) {
    PrerenderHostId prerender_host_id = CreateAndStartHostByLimitGroup(
        PrerenderLimitGroup::kSpeculationRulesNonImmediate);
    started_prerender_ids.push_back(prerender_host_id);
    EXPECT_TRUE(prerender_host_id);
  }

  // Even after the limit of non-immediate speculation rules is reached, it is
  // permissible to start a new prerender. Instead, the oldest prerender will be
  // canceled with kMaxNumOfRunningNonImmediatePrerendersExceeded to make room
  // for a new one.
  PrerenderHostId prerender_host_id_non_immediate_exceeded =
      CreateAndStartHostByLimitGroup(
          PrerenderLimitGroup::kSpeculationRulesNonImmediate);
  ASSERT_TRUE(prerender_host_id_non_immediate_exceeded);
  ExpectUniqueSampleOfSpeculationRuleFinalStatus(
      PrerenderFinalStatus::kMaxNumOfRunningNonImmediatePrerendersExceeded, 1);

  for (auto id : started_prerender_ids) {
    FrameTreeNodeId prerender_frame_tree_node_id =
        PrerenderHost::GetFrameTreeNodeIdForId(id);
    auto* web_contents_impl = static_cast<WebContentsImpl*>(
        WebContents::FromFrameTreeNodeId(prerender_frame_tree_node_id));
    PrerenderHost* prerender_host = nullptr;
    if (web_contents_impl) {
      prerender_host = web_contents_impl->GetPrerenderHostRegistry()
                           ->FindNonReservedHostById(id);
    }
    if (id == started_prerender_ids[0]) {
      // The oldest prerender has been canceled.
      EXPECT_EQ(prerender_host, nullptr);
    } else {
      EXPECT_NE(prerender_host, nullptr);
    }
  }

  // On the other hand, prerenders belonging to different limit group(immediate,
  // embedder) can still be started and not invoke cancellation, as these limits
  // are separated.
  PrerenderHostId prerender_host_id_immediate = CreateAndStartHostByLimitGroup(
      PrerenderLimitGroup::kSpeculationRulesImmediate);
  PrerenderHostId prerender_host_id_embedder =
      CreateAndStartHostByLimitGroup(PrerenderLimitGroup::kEmbedder);
  EXPECT_TRUE(prerender_host_id_immediate);
  EXPECT_TRUE(prerender_host_id_embedder);
  ExpectUniqueSampleOfSpeculationRuleFinalStatus(
      PrerenderFinalStatus::kMaxNumOfRunningNonImmediatePrerendersExceeded, 1);
  ExpectUniqueSampleOfEmbedderFinalStatus(
      PrerenderFinalStatus::kMaxNumOfRunningEmbedderPrerendersExceeded,
      histogram_suffix, 0);
}

TEST_P(PrerenderHostRegistryLimitGroupTest, Embedder) {
  // Starts the embedder prerenders as many times as the specific limit.
  const int max_embedder_prerenders =
      web_contents()->GetDelegate()->AllowedPrerenderingCount(*web_contents());
  for (int i = 0; i < max_embedder_prerenders; i++) {
    PrerenderHostId prerender_host_id =
        CreateAndStartHostByLimitGroup(PrerenderLimitGroup::kEmbedder);
    EXPECT_TRUE(prerender_host_id);
  }

  // If we try to start embedder prerenders after reaching the limit, that
  // should be canceled with kMaxNumOfRunningEmbedderPrerendersExceeded.
  PrerenderHostId prerender_host_id_embedder_exceeded =
      CreateAndStartHostByLimitGroup(PrerenderLimitGroup::kEmbedder);
  EXPECT_FALSE(prerender_host_id_embedder_exceeded);
  ExpectUniqueSampleOfEmbedderFinalStatus(
      PrerenderFinalStatus::kMaxNumOfRunningEmbedderPrerendersExceeded,
      histogram_suffix, 1);

  // On the other hand, prerenders belonging to different limit group(immediate,
  // non-egaer) can still be started.
  PrerenderHostId prerender_host_id_immediate = CreateAndStartHostByLimitGroup(
      PrerenderLimitGroup::kSpeculationRulesImmediate);
  PrerenderHostId prerender_host_id_non_immediate =
      CreateAndStartHostByLimitGroup(
          PrerenderLimitGroup::kSpeculationRulesNonImmediate);
  EXPECT_TRUE(prerender_host_id_immediate);
  EXPECT_TRUE(prerender_host_id_non_immediate);
  ExpectBucketCountOfSpeculationRuleFinalStatus(
      PrerenderFinalStatus::kMaxNumOfRunningImmediatePrerendersExceeded, 0);
  ExpectBucketCountOfSpeculationRuleFinalStatus(
      PrerenderFinalStatus::kMaxNumOfRunningNonImmediatePrerendersExceeded, 0);
  ExpectUniqueSampleOfEmbedderFinalStatus(
      PrerenderFinalStatus::kMaxNumOfRunningEmbedderPrerendersExceeded,
      histogram_suffix, 1);
}

#if !BUILDFLAG(IS_ANDROID)
TEST_P(PrerenderHostRegistryLimitGroupTest, StatefulNumberLimit) {
  // Set memory limit to 50%.
  {
    base::RunLoop run_loop;
    test_registry_.NotifyUpdateMemoryLimitAsync(
        base::MemoryLimit::FromPercent(50), run_loop.QuitClosure());
    run_loop.Run();
  }

  const int default_limit =
      PrerenderHostRegistry::kMaxRunningSpeculationRulesImmediatePrerenders;
  const int expected_limit = default_limit / 2;

  std::vector<PrerenderHostId> prerender_host_ids;

  for (int i = 0; i < expected_limit + 1; i++) {
    PrerenderHostId prerender_host_id = CreateAndStartHostByLimitGroup(
        PrerenderLimitGroup::kSpeculationRulesImmediate);
    prerender_host_ids.push_back(prerender_host_id);
  }

  for (int i = 0; i < expected_limit; i++) {
    EXPECT_TRUE(prerender_host_ids[i]);
    if (IsNewTabTrigger(PrerenderLimitGroup::kSpeculationRulesImmediate)) {
      EXPECT_TRUE(
          registry().HasNewTabHandleByIdForTesting(prerender_host_ids[i]));
    } else {
      EXPECT_TRUE(registry().FindNonReservedHostById(prerender_host_ids[i]) !=
                  nullptr);
    }
  }
  EXPECT_FALSE(prerender_host_ids[expected_limit]);
  EXPECT_EQ(expected_limit,
            registry().GetHostCountByLimitGroupForTesting(
                PrerenderLimitGroup::kSpeculationRulesImmediate));
}
#endif  // !BUILDFLAG(IS_ANDROID)

class PrerenderHostRegistryLegacyMemoryControlsTest
    : public PrerenderHostRegistryTest {
 public:
  void SetUp() override {
    feature_list_.InitWithFeatures({blink::features::kPrerender2MemoryControls},
                                   {base::kStatefulMemoryPressure});
    PrerenderHostRegistryTest::SetUp();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(PrerenderHostRegistryLegacyMemoryControlsTest,
       StatefulNumberLimit_Disabled_NonCritical) {
  const GURL prerendering_url("https://example.com/next");
  PrerenderHostId prerender_host_id =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          prerendering_url, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()));
  EXPECT_TRUE(prerender_host_id);

  {
    base::RunLoop run_loop;
    test_registry_.NotifyUpdateMemoryLimitAndReleaseAsync(
        base::MemoryLimit::FromPercent(80), run_loop.QuitClosure());
    run_loop.Run();
  }

  EXPECT_TRUE(registry().FindNonReservedHostById(prerender_host_id));
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(PrerenderHostRegistryLegacyMemoryControlsTest,
       StatefulNumberLimit_Disabled_Critical) {
  const GURL prerendering_url("https://example.com/next");
  PrerenderHostId prerender_host_id =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          prerendering_url, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()));
  EXPECT_TRUE(prerender_host_id);

  // Under the legacy memory pressure system (when kStatefulMemoryPressure is
  // disabled), critical memory pressure notifications are dispatched with a
  // simulated memory limit of 0% (<= CriticalPressureThreshold()).
  {
    base::RunLoop run_loop;
    test_registry_.NotifyUpdateMemoryLimitAndReleaseAsync(
        base::MemoryLimit::CriticalPressureThreshold(), run_loop.QuitClosure());
    run_loop.Run();
  }

  EXPECT_FALSE(registry().FindNonReservedHostById(prerender_host_id));

  // Reset memory limit back to normal (100%).
  {
    base::RunLoop run_loop;
    test_registry_.NotifyUpdateMemoryLimitAsync(base::MemoryLimit::Default(),
                                                base::DoNothing());
    test_registry_.NotifyReleaseMemoryAsync(run_loop.QuitClosure());
    run_loop.Run();
  }

  // Verify that after critical memory pressure cancellation in legacy mode,
  // future prerenders are not prevented from being created.
  const GURL prerendering_url2("https://example.com/next2");
  PrerenderHostId new_host_id =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          prerendering_url2, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()));
  EXPECT_TRUE(new_host_id);
}

TEST_P(PrerenderHostRegistryLimitGroupTest, StatefulNumberLimit_Critical) {
  const int initial_count = 3;
  std::vector<PrerenderHostId> prerender_host_ids;
  for (int i = 0; i < initial_count; i++) {
    PrerenderHostId prerender_host_id = CreateAndStartHostByLimitGroup(
        PrerenderLimitGroup::kSpeculationRulesImmediate);
    prerender_host_ids.push_back(prerender_host_id);
  }
  EXPECT_EQ(initial_count,
            registry().GetHostCountByLimitGroupForTesting(
                PrerenderLimitGroup::kSpeculationRulesImmediate));

  // Under stateful memory pressure (when kStatefulMemoryPressure is enabled),
  // a critical memory pressure notification (0%) actively evicts all running
  // hosts AND statefully updates the current memory limit to 0%, preventing
  // any new prerenders from starting.
  {
    base::RunLoop run_loop;
    test_registry_.NotifyUpdateMemoryLimitAndReleaseAsync(
        base::MemoryLimit::FromPercent(0), run_loop.QuitClosure());
    run_loop.Run();
  }

  EXPECT_EQ(0, registry().GetHostCountByLimitGroupForTesting(
                   PrerenderLimitGroup::kSpeculationRulesImmediate));

  // Verify that under stateful memory controls, future prerenders are indeed
  // prevented from starting while critical memory pressure persists.
  PrerenderHostId new_host_id = CreateAndStartHostByLimitGroup(
      PrerenderLimitGroup::kSpeculationRulesImmediate);
  EXPECT_EQ(PrerenderHostId(), new_host_id);
  EXPECT_EQ(0, registry().GetHostCountByLimitGroupForTesting(
                   PrerenderLimitGroup::kSpeculationRulesImmediate));

  // Reset memory limit back to 100% for subsequent tests.
  {
    base::RunLoop run_loop;
    test_registry_.NotifyUpdateMemoryLimitAndReleaseAsync(
        base::MemoryLimit::Default(), run_loop.QuitClosure());
    run_loop.Run();
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(PrerenderHostRegistryTest, MemoryControlsDisabled_NoOp) {
  const GURL prerendering_url("https://example.com/next");
  PrerenderHostId prerender_host_id =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          prerendering_url, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()));
  EXPECT_TRUE(prerender_host_id);

  // When kPrerender2MemoryControls is disabled, memory pressure notifications
  // must be completely ignored as a no-op, avoiding CancelAllHosts.
  {
    base::RunLoop run_loop;
    test_registry_.NotifyUpdateMemoryLimitAndReleaseAsync(
        base::MemoryLimit::FromPercent(0), run_loop.QuitClosure());
    run_loop.Run();
  }

  EXPECT_TRUE(registry().FindNonReservedHostById(prerender_host_id));
}

#if !BUILDFLAG(IS_ANDROID)
TEST_P(PrerenderHostRegistryLimitGroupTest, StatefulActiveEviction) {
  const int initial_count = 10;
  std::vector<PrerenderHostId> prerender_host_ids;
  for (int i = 0; i < initial_count; i++) {
    PrerenderHostId host_id = CreateAndStartHostByLimitGroup(
        PrerenderLimitGroup::kSpeculationRulesImmediate);
    ASSERT_TRUE(host_id);
    prerender_host_ids.push_back(host_id);
  }

  EXPECT_EQ(initial_count,
            registry().GetHostCountByLimitGroupForTesting(
                PrerenderLimitGroup::kSpeculationRulesImmediate));

  {
    base::RunLoop run_loop;
    test_registry_.NotifyUpdateMemoryLimitAndReleaseAsync(
        base::MemoryLimit::FromPercent(50), run_loop.QuitClosure());
    run_loop.Run();
  }

  const int expected_remaining = initial_count / 2;
  EXPECT_EQ(expected_remaining,
            registry().GetHostCountByLimitGroupForTesting(
                PrerenderLimitGroup::kSpeculationRulesImmediate));

  // The oldest 5 hosts should remain running.
  for (int i = 0; i < expected_remaining; i++) {
    if (IsNewTabTrigger(PrerenderLimitGroup::kSpeculationRulesImmediate)) {
      EXPECT_TRUE(
          registry().HasNewTabHandleByIdForTesting(prerender_host_ids[i]));
    } else {
      EXPECT_TRUE(registry().FindNonReservedHostById(prerender_host_ids[i]));
    }
  }

  // The newest 5 hosts should be evicted.
  for (int i = expected_remaining; i < initial_count; i++) {
    if (IsNewTabTrigger(PrerenderLimitGroup::kSpeculationRulesImmediate)) {
      EXPECT_FALSE(
          registry().HasNewTabHandleByIdForTesting(prerender_host_ids[i]));
    } else {
      EXPECT_FALSE(registry().FindNonReservedHostById(prerender_host_ids[i]));
    }
  }
}

TEST_P(PrerenderHostRegistryLimitGroupTest,
       StatefulActiveEviction_MixedTriggers) {
  if (GetParam()) {
    // Pending queue logic is tested for standard in-tab prerendering.
    return;
  }

  const int initial_count = 10;
  std::vector<PrerenderHostId> prerender_host_ids;
  for (int i = 0; i < initial_count; i++) {
    const GURL prerendering_url("https://example.com/next_mixed_" +
                                base::NumberToString(i));
    auto attributes = GeneratePrerenderAttributes(
        prerendering_url, PreloadingTriggerType::kSpeculationRule, "",
        blink::mojom::SpeculationEagerness::kImmediate,
        contents()->GetPrimaryMainFrame());

    PrerenderHostId host_id;
    if (i % 2 == 0) {
      host_id = registry().CreateAndStartHost(attributes);
    } else {
      host_id = registry().CreateAndStartHostForNewTab(
          attributes, content_preloading_predictor::kSpeculationRules,
          content_preloading_predictor::kSpeculationRules,
          PreloadingConfidence{100});
    }
    ASSERT_TRUE(host_id);
    prerender_host_ids.push_back(host_id);
  }

  EXPECT_EQ(initial_count, registry().GetHostCountByLimitGroupForTesting(
                               PrerenderHostRegistry::PrerenderLimitGroup::
                                   kSpeculationRulesImmediate));

  {
    base::RunLoop run_loop;
    test_registry_.NotifyUpdateMemoryLimitAndReleaseAsync(
        base::MemoryLimit::FromPercent(50), run_loop.QuitClosure());
    run_loop.Run();
  }

  const int expected_remaining = initial_count / 2;
  EXPECT_EQ(expected_remaining, registry().GetHostCountByLimitGroupForTesting(
                                    PrerenderHostRegistry::PrerenderLimitGroup::
                                        kSpeculationRulesImmediate));

  // The oldest 5 hosts (indices 0 to 4) should remain running.
  for (int i = 0; i < expected_remaining; i++) {
    if (i % 2 == 0) {
      EXPECT_TRUE(registry().FindNonReservedHostById(prerender_host_ids[i]));
    } else {
      EXPECT_TRUE(
          registry().HasNewTabHandleByIdForTesting(prerender_host_ids[i]));
    }
  }

  // The newest 5 hosts (indices 5 to 9) should be evicted.
  for (int i = expected_remaining; i < initial_count; i++) {
    if (i % 2 == 0) {
      EXPECT_FALSE(registry().FindNonReservedHostById(prerender_host_ids[i]));
    } else {
      EXPECT_FALSE(
          registry().HasNewTabHandleByIdForTesting(prerender_host_ids[i]));
    }
  }
}

TEST_P(PrerenderHostRegistryLimitGroupTest,
       StatefulActiveEviction_NonImmediate) {
  PrerenderHostId host1 = CreateAndStartHostByLimitGroup(
      PrerenderLimitGroup::kSpeculationRulesNonImmediate);
  ASSERT_TRUE(host1);

  PrerenderHostId host2 = CreateAndStartHostByLimitGroup(
      PrerenderLimitGroup::kSpeculationRulesNonImmediate);
  ASSERT_TRUE(host2);

  EXPECT_EQ(2, registry().GetHostCountByLimitGroupForTesting(
                   PrerenderLimitGroup::kSpeculationRulesNonImmediate));

  // Set memory limit to 50% (scaled limit becomes 2 * 50% = 1).
  {
    base::RunLoop run_loop;
    test_registry_.NotifyUpdateMemoryLimitAndReleaseAsync(
        base::MemoryLimit::FromPercent(50), run_loop.QuitClosure());
    run_loop.Run();
  }

  // Under FIFO eviction for non-immediate prerenders, host1 (oldest) should be
  // evicted and host2 (newest) should remain running.
  EXPECT_EQ(1, registry().GetHostCountByLimitGroupForTesting(
                   PrerenderLimitGroup::kSpeculationRulesNonImmediate));
  if (IsNewTabTrigger(PrerenderLimitGroup::kSpeculationRulesNonImmediate)) {
    EXPECT_FALSE(registry().HasNewTabHandleByIdForTesting(host1));
    EXPECT_TRUE(registry().HasNewTabHandleByIdForTesting(host2));
  } else {
    EXPECT_FALSE(registry().FindNonReservedHostById(host1));
    EXPECT_TRUE(registry().FindNonReservedHostById(host2));
  }
}

struct StatefulPerGroupScalingParams {
  bool scale_immediate;
  bool scale_non_immediate;
  bool scale_embedder;
};

class PrerenderHostRegistryStatefulPerGroupTest
    : public PrerenderHostRegistryTest,
      public ::testing::WithParamInterface<StatefulPerGroupScalingParams> {
 public:
  void SetUp() override {
    const auto& params = GetParam();
    feature_list_.InitWithFeaturesAndParameters(
        {{base::kStatefulMemoryPressure,
          {{"PrerenderScaleImmediate",
            params.scale_immediate ? "true" : "false"},
           {"PrerenderScaleNonImmediate",
            params.scale_non_immediate ? "true" : "false"},
           {"PrerenderScaleEmbedder",
            params.scale_embedder ? "true" : "false"}}},
         {blink::features::kPrerender2MemoryControls, {}}},
        {});
    PrerenderHostRegistryTest::SetUp();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_P(PrerenderHostRegistryStatefulPerGroupTest, ScalingBehavior_AllGroups) {
  const auto& params = GetParam();

  // Set memory limit to 50%.
  {
    base::RunLoop run_loop;
    test_registry_.NotifyUpdateMemoryLimitAsync(
        base::MemoryLimit::FromPercent(50), run_loop.QuitClosure());
    run_loop.Run();
  }

  // Immediate Group
  const int expected_immediate =
      params.scale_immediate
          ? PrerenderHostRegistry::
                    kMaxRunningSpeculationRulesImmediatePrerenders /
                2
          : PrerenderHostRegistry::
                kMaxRunningSpeculationRulesImmediatePrerenders;

  // Non-Immediate Group
  const int expected_non_immediate =
      params.scale_non_immediate
          ? PrerenderHostRegistry::
                    kMaxRunningSpeculationRulesNonImmediatePrerenders /
                2
          : PrerenderHostRegistry::
                kMaxRunningSpeculationRulesNonImmediatePrerenders;

  // Embedder Group
  const int max_embedder =
      web_contents()->GetDelegate()->AllowedPrerenderingCount(*web_contents());
  const int expected_embedder =
      params.scale_embedder ? max_embedder / 2 : max_embedder;

  EXPECT_EQ(expected_immediate, registry().GetScaledLimitForTesting(
                                    PrerenderHostRegistry::PrerenderLimitGroup::
                                        kSpeculationRulesImmediate));

  EXPECT_EQ(expected_non_immediate,
            registry().GetScaledLimitForTesting(
                PrerenderHostRegistry::PrerenderLimitGroup::
                    kSpeculationRulesNonImmediate));

  EXPECT_EQ(expected_embedder,
            registry().GetScaledLimitForTesting(
                PrerenderHostRegistry::PrerenderLimitGroup::kEmbedder));
}

TEST_P(PrerenderHostRegistryStatefulPerGroupTest,
       CriticalMemoryPressure_SafetyNet) {
  // Start 1 host of immediate group
  PrerenderHostId imm_id =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          GURL("https://example.com/imm"),
          PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()));
  ASSERT_TRUE(imm_id);

  // Trigger critical memory pressure (0%)
  {
    base::RunLoop run_loop;
    test_registry_.NotifyUpdateMemoryLimitAndReleaseAsync(
        base::MemoryLimit::FromPercent(0), run_loop.QuitClosure());
    run_loop.Run();
  }

  // Verify all hosts are cancelled under critical memory pressure safety net
  EXPECT_EQ(0, registry().GetHostCountByLimitGroupForTesting(
                   PrerenderHostRegistry::PrerenderLimitGroup::
                       kSpeculationRulesImmediate));
  EXPECT_EQ(0, registry().GetHostCountByLimitGroupForTesting(
                   PrerenderHostRegistry::PrerenderLimitGroup::
                       kSpeculationRulesNonImmediate));
}

INSTANTIATE_TEST_SUITE_P(
    AllGroupScalingCombinations,
    PrerenderHostRegistryStatefulPerGroupTest,
    ::testing::Values(StatefulPerGroupScalingParams{false, false, false},
                      StatefulPerGroupScalingParams{true, false, false},
                      StatefulPerGroupScalingParams{false, true, false},
                      StatefulPerGroupScalingParams{false, false, true},
                      StatefulPerGroupScalingParams{true, true, true}));
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(PrerenderHostRegistryTest,
       ReserveHostToActivateBeforeReadyForActivation) {
  const GURL original_url = contents()->GetLastCommittedURL();
  const GURL kPrerenderingUrl("https://example.com/next");

  const PrerenderHostId prerender_host_id =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          kPrerenderingUrl, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()));
  ASSERT_TRUE(prerender_host_id);
  PrerenderHost* prerender_host =
      registry().FindHostByUrlForTesting(kPrerenderingUrl);
  FrameTreeNode* ftn =
      FrameTreeNode::From(prerender_host->GetPrerenderedMainFrameHost());
  std::unique_ptr<NavigationSimulatorImpl> sim =
      NavigationSimulatorImpl::CreateFromPendingInFrame(ftn);
  // Ensure that navigation in prerendering frame tree does not commit and
  // PrerenderHost doesn't become ready for activation.
  sim->SetAutoAdvance(false);

  EXPECT_FALSE(prerender_host->is_ready_for_activation());

  test::PrerenderHostObserver prerender_host_observer(*contents(),
                                                      kPrerenderingUrl);

  // Start activation.
  std::unique_ptr<NavigationSimulatorImpl> navigation =
      CreateActivation(kPrerenderingUrl, *contents());
  navigation->Start();

  // Wait until PrerenderCommitDeferringCondition runs.
  // TODO(nhiroki): Avoid using base::RunUntilIdle() and instead use some
  // explicit signal of the running condition.
  base::RunLoop().RunUntilIdle();

  // The activation should be deferred by PrerenderCommitDeferringCondition
  // until the main frame navigation in the prerendering frame tree finishes.
  NavigationRequest* navigation_request = navigation->GetNavigationHandle();
  EXPECT_TRUE(
      navigation_request->IsCommitDeferringConditionDeferredForTesting());
  EXPECT_FALSE(prerender_host_observer.was_activated());
  EXPECT_EQ(contents()->GetPrimaryMainFrame()->GetLastCommittedURL(),
            original_url);

  // Finish the main frame navigation.
  sim->Commit();

  // Finish the activation.
  prerender_host_observer.WaitForDestroyed();
  EXPECT_TRUE(prerender_host_observer.was_activated());
  EXPECT_EQ(registry().FindHostByUrlForTesting(kPrerenderingUrl), nullptr);
  EXPECT_EQ(contents()->GetPrimaryMainFrame()->GetLastCommittedURL(),
            kPrerenderingUrl);
}

TEST_F(PrerenderHostRegistryTest, CancelHost) {
  const GURL kPrerenderingUrl("https://example.com/next");
  const PrerenderHostId prerender_host_id =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          kPrerenderingUrl, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()));
  ASSERT_TRUE(prerender_host_id);
  EXPECT_NE(registry().FindHostByUrlForTesting(kPrerenderingUrl), nullptr);

  registry().CancelHost(prerender_host_id, PrerenderFinalStatus::kDestroyed);
  EXPECT_EQ(registry().FindHostByUrlForTesting(kPrerenderingUrl), nullptr);
}

// Test cancelling a prerender while a CommitDeferringCondition is running.
// This activation should fall back to a regular navigation.
TEST_F(PrerenderHostRegistryTest,
       CancelHostWhileCommitDeferringConditionIsRunning) {
  const GURL original_url = contents()->GetLastCommittedURL();

  // Start prerendering.
  const GURL kPrerenderingUrl("https://example.com/next");
  const PrerenderHostId prerender_host_id =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          kPrerenderingUrl, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()));
  ASSERT_TRUE(prerender_host_id);
  PrerenderHost* prerender_host =
      registry().FindHostByUrlForTesting(kPrerenderingUrl);
  CommitPrerenderNavigation(*prerender_host);

  test::PrerenderHostObserver prerender_host_observer(*contents(),
                                                      kPrerenderingUrl);

  // Now navigate the primary page to the prerendered URL so that we activate
  // the prerender. Use a CommitDeferringCondition to pause activation
  // before it completes.
  std::unique_ptr<NavigationSimulatorImpl> navigation;

  {
    MockCommitDeferringConditionInstaller installer(
        kPrerenderingUrl, CommitDeferringCondition::Result::kDefer);
    // Start trying to activate the prerendered page.
    navigation = CreateActivation(kPrerenderingUrl, *contents());
    navigation->Start();

    // Wait for the condition to pause the activation.
    installer.WaitUntilInstalled();
    installer.condition().WaitUntilInvoked();

    // The request should be deferred by the condition.
    auto* navigation_request =
        static_cast<NavigationRequest*>(navigation->GetNavigationHandle());
    EXPECT_TRUE(
        navigation_request->IsCommitDeferringConditionDeferredForTesting());

    // The primary page should still be the original page.
    EXPECT_EQ(contents()->GetLastCommittedURL(), original_url);

    // Cancel the prerender while the CommitDeferringCondition is running.
    registry().CancelHost(prerender_host_id, PrerenderFinalStatus::kDestroyed);
    prerender_host_observer.WaitForDestroyed();
    EXPECT_FALSE(prerender_host_observer.was_activated());
    EXPECT_EQ(registry().FindHostByUrlForTesting(kPrerenderingUrl), nullptr);

    // Resume the activation. This should fall back to a regular navigation.
    installer.condition().CallResumeClosure();
  }

  navigation->Commit();
  EXPECT_EQ(contents()->GetPrimaryMainFrame()->GetLastCommittedURL(),
            kPrerenderingUrl);
}

// Test cancelling a prerender and then starting a new prerender for the same
// URL while a CommitDeferringCondition is running. This activation should not
// reserve the second prerender and should fall back to a regular navigation.
TEST_F(PrerenderHostRegistryTest,
       CancelAndStartHostWhileCommitDeferringConditionIsRunning) {
  const GURL original_url = contents()->GetLastCommittedURL();
  const GURL kPrerenderingUrl("https://example.com/next");

  const PrerenderHostId prerender_host_id =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          kPrerenderingUrl, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()));
  ASSERT_TRUE(prerender_host_id);
  PrerenderHost* prerender_host =
      registry().FindHostByUrlForTesting(kPrerenderingUrl);
  CommitPrerenderNavigation(*prerender_host);

  test::PrerenderHostObserver prerender_host_observer(*contents(),
                                                      kPrerenderingUrl);

  // Now navigate the primary page to the prerendered URL so that we activate
  // the prerender. Use a CommitDeferringCondition to pause activation
  // before it completes.
  std::unique_ptr<NavigationSimulatorImpl> navigation;
  base::OnceClosure resume_navigation;

  {
    MockCommitDeferringConditionInstaller installer(
        kPrerenderingUrl, CommitDeferringCondition::Result::kDefer);
    // Start trying to activate the prerendered page.
    navigation = CreateActivation(kPrerenderingUrl, *contents());
    navigation->Start();

    // Wait for the condition to pause the activation.
    installer.WaitUntilInstalled();
    installer.condition().WaitUntilInvoked();
    resume_navigation = installer.condition().TakeResumeClosure();

    // The request should be deferred by the condition.
    auto* navigation_request =
        static_cast<NavigationRequest*>(navigation->GetNavigationHandle());
    EXPECT_TRUE(
        navigation_request->IsCommitDeferringConditionDeferredForTesting());

    // The primary page should still be the original page.
    EXPECT_EQ(contents()->GetLastCommittedURL(), original_url);

    // Cancel the prerender while the CommitDeferringCondition is running.
    registry().CancelHost(prerender_host_id, PrerenderFinalStatus::kDestroyed);
    prerender_host_observer.WaitForDestroyed();
    EXPECT_FALSE(prerender_host_observer.was_activated());
    EXPECT_EQ(registry().FindHostByUrlForTesting(kPrerenderingUrl), nullptr);
  }

  {
    // Start the second prerender for the same URL.
    const PrerenderHostId prerender_host_id2 =
        registry().CreateAndStartHost(GeneratePrerenderAttributes(
            kPrerenderingUrl, PreloadingTriggerType::kSpeculationRule, "",
            blink::mojom::SpeculationEagerness::kImmediate,
            contents()->GetPrimaryMainFrame()));
    ASSERT_TRUE(prerender_host_id2);
    PrerenderHost* prerender_host2 =
        registry().FindHostByUrlForTesting(kPrerenderingUrl);
    CommitPrerenderNavigation(*prerender_host2);

    EXPECT_NE(prerender_host_id, prerender_host_id2);
  }

  // Resume the initial activation. This should not reserve the second
  // prerender and should fall back to a regular navigation.
  std::move(resume_navigation).Run();
  navigation->Commit();
  EXPECT_EQ(contents()->GetPrimaryMainFrame()->GetLastCommittedURL(),
            kPrerenderingUrl);

  // The second prerender should still exist.
  EXPECT_NE(registry().FindHostByUrlForTesting(kPrerenderingUrl), nullptr);
}

class ReloadOnRetriggerableObserver : public PrerenderHostRegistry::Observer {
 public:
  // `web_contents` and `registry` must be non-null and outlive `this`.
  ReloadOnRetriggerableObserver(WebContentsImpl* web_contents,
                                PrerenderHostRegistry* registry,
                                PrerenderHostId target_host_id)
      : web_contents_(raw_ref<WebContentsImpl>::from_ptr(web_contents)),
        target_host_id_(target_host_id) {
    observation_.Observe(registry);
  }

  void OnRetriggerable(PrerenderHostId host_id,
                       const PrerenderCancellationReason& reason) override {
    if (!reloaded_ && host_id == target_host_id_ &&
        reason.final_status() ==
            PrerenderFinalStatus::kOtherPrerenderedPageActivated) {
      reloaded_ = true;
      if (NavigationRequest* request = web_contents_->GetPrimaryFrameTree()
                                           .root()
                                           ->navigation_request()) {
        destroyed_navigation_request_ = request->GetWeakPtr();
        destroyed_navigation_url_ = request->GetURL();
      }
      web_contents_->GetController().Reload(ReloadType::NORMAL,
                                            /*check_for_repost=*/false);
    }
  }

  void OnRegistryDestroyed() override { observation_.Reset(); }

  bool reloaded() const { return reloaded_; }
  const base::WeakPtr<const NavigationRequest>& destroyed_navigation_request()
      const {
    return destroyed_navigation_request_;
  }
  const GURL& destroyed_navigation_url() const {
    return destroyed_navigation_url_;
  }

 private:
  const raw_ref<WebContentsImpl> web_contents_;
  const PrerenderHostId target_host_id_;
  bool reloaded_ = false;
  base::WeakPtr<const NavigationRequest> destroyed_navigation_request_;
  GURL destroyed_navigation_url_;
  base::ScopedObservation<PrerenderHostRegistry,
                          PrerenderHostRegistry::Observer>
      observation_{this};
};

// Regression test for crbug.com/591378379:
// Verifies that if an observer invoked while `CanNavigationActivateHost()`
// cancels other prerender hosts destroys the activating `NavigationRequest`
// during `FindPotentialHostToActivate()`, both `FindPotentialHostToActivate()`
// and `NavigationRequest::MaybeStartPrerenderingActivationChecks()` unwind
// cleanly without touching the freed `NavigationRequest`.
TEST_F(PrerenderHostRegistryTest,
       DestroyNavigationRequestDuringFindPotentialHostToActivate) {
  const GURL kReadyUrl("https://example.com/ready");
  const GURL kOtherUrl("https://example.com/other");

  RenderFrameHostImpl* render_frame_host = contents()->GetPrimaryMainFrame();
  const PrerenderHostId ready_host_id =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          kReadyUrl, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate, render_frame_host));
  ASSERT_TRUE(ready_host_id);
  CommitPrerenderNavigation(*registry().FindNonReservedHostById(ready_host_id));

  const PrerenderHostId other_host_id =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          kOtherUrl, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate, render_frame_host));
  ASSERT_TRUE(other_host_id);

  ReloadOnRetriggerableObserver observer(contents(), &registry(),
                                         other_host_id);

  std::unique_ptr<NavigationSimulatorImpl> navigation =
      CreateActivation(kReadyUrl, *contents());
  navigation->Start();

  EXPECT_TRUE(observer.reloaded());
  EXPECT_EQ(observer.destroyed_navigation_url(), kReadyUrl);
  EXPECT_FALSE(observer.destroyed_navigation_request());
  EXPECT_NE(registry().FindNonReservedHostById(ready_host_id), nullptr);
  EXPECT_FALSE(registry().HasReservedHost());
  ExpectUniqueSampleOfSpeculationRuleFinalStatus(
      PrerenderFinalStatus::kOtherPrerenderedPageActivated);
}

// Verifies that if an observer invoked while `CanNavigationActivateHost()`
// cancels other prerender hosts destroys the activating `NavigationRequest`,
// `ReserveHostToActivate()` neither dereferences the freed `NavigationRequest`
// nor leaves `ready_host_id` leaked in `reserved_prerender_host_`.
TEST_F(PrerenderHostRegistryTest,
       DestroyNavigationRequestWhenOtherHostCancelledDuringReserve) {
  const GURL kReadyUrl("https://example.com/ready");
  const GURL kOtherUrl("https://example.com/other");

  const PrerenderHostId ready_host_id =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          kReadyUrl, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()));
  ASSERT_TRUE(ready_host_id);
  CommitPrerenderNavigation(*registry().FindNonReservedHostById(ready_host_id));

  MockCommitDeferringConditionInstaller installer(
      kReadyUrl, CommitDeferringCondition::Result::kDefer);
  std::unique_ptr<NavigationSimulatorImpl> navigation =
      CreateActivation(kReadyUrl, *contents());
  navigation->Start();
  installer.WaitUntilInstalled();
  installer.condition().WaitUntilInvoked();

  auto* navigation_request =
      static_cast<NavigationRequest*>(navigation->GetNavigationHandle());
  ASSERT_TRUE(navigation_request);
  base::WeakPtr<NavigationRequest> weak_navigation_request =
      navigation_request->GetWeakPtr();
  // Drop `navigation` before `navigation_request` is destroyed prior to
  // `DidStartNavigation`, otherwise `NavigationSimulatorImpl`'s `raw_ptr` to
  // the request dangles on destruction.
  navigation.reset();

  // Trigger a second prerender while the activation is deferred so
  // `CanNavigationActivateHost()` cancels it on the activation path.
  const PrerenderHostId other_host_id =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          kOtherUrl, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()));
  ASSERT_TRUE(other_host_id);

  ReloadOnRetriggerableObserver observer(contents(), &registry(),
                                         other_host_id);
  installer.condition().CallResumeClosure();

  EXPECT_TRUE(observer.reloaded());
  EXPECT_FALSE(weak_navigation_request);
  EXPECT_FALSE(registry().HasReservedHost());
  ExpectUniqueSampleOfSpeculationRuleFinalStatus(
      PrerenderFinalStatus::kOtherPrerenderedPageActivated);
}

// Tests that prerendering should be canceled if the trigger is in the
// background and its type is kEmbedder.
// For the case where the trigger type is speculation rules,
// browsertests `TestSequentialPrerenderingInBackground` covers it.
TEST_F(PrerenderHostRegistryTest,
       DontStartPrerenderWhenEmbedderTriggerIsAlreadyHidden) {
  // The visibility state to be HIDDEN will cause prerendering not started when
  // trigger type is kEmbedder.
  contents()->WasHidden();

  const GURL kPrerenderingUrl = GURL("https://example.com/empty.html");
  RenderFrameHostImpl* initiator_rfh = contents()->GetPrimaryMainFrame();
  PrerenderHostId prerender_host_id =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          kPrerenderingUrl, PreloadingTriggerType::kEmbedder, "DirectURLInput",
          std::nullopt, initiator_rfh));
  EXPECT_FALSE(prerender_host_id);
  PrerenderHost* prerender_host =
      registry().FindNonReservedHostById(prerender_host_id);
  EXPECT_EQ(prerender_host, nullptr);
  histogram_tester().ExpectUniqueSample(
      "Prerender.Experimental.PrerenderHostFinalStatus.Embedder_DirectURLInput",
      PrerenderFinalStatus::kTriggerBackgrounded, 1u);
}

// -------------------------------------------------
// Activation navigation parameter matching unit tests.
// These tests change a parameter to differentiate the activation request from
// the prerendering request.

// A positive test to show that if the navigation params are equal then the
// prerender host is selected for activation.
TEST_F(PrerenderHostRegistryTest, SameInitialAndActivationParams) {
  EXPECT_TRUE(CheckIsActivatedForParams(
      base::BindLambdaForTesting([](NavigationSimulatorImpl* navigation) {
        // Do not change any params, so activation happens.
      })));
  ExpectUniqueSampleOfActivationNavigationParamsMatch(
      PrerenderHost::ActivationNavigationParamsMatch::kOk);
}

TEST_F(PrerenderHostRegistryTest,
       CompareInitialAndActivationBeginParams_InitiatorFrameToken) {
  EXPECT_FALSE(CheckIsActivatedForParams(
      base::BindLambdaForTesting([](NavigationSimulatorImpl* navigation) {
        const GURL kOriginalUrl("https://example.com/");
        navigation->SetInitiatorFrame(nullptr);
        navigation->set_initiator_origin(url::Origin::Create(kOriginalUrl));
      })));
  ExpectUniqueSampleOfActivationNavigationParamsMatch(
      PrerenderHost::ActivationNavigationParamsMatch::kInitiatorFrameToken);
}

TEST_F(PrerenderHostRegistryTest,
       CompareInitialAndActivationBeginParams_Headers) {
  EXPECT_FALSE(CheckIsActivatedForParams(
      base::BindLambdaForTesting([](NavigationSimulatorImpl* navigation) {
        navigation->set_request_headers("User-Agent: Test");
      })));
  ExpectUniqueSampleOfActivationNavigationParamsMatch(
      PrerenderHost::ActivationNavigationParamsMatch::kHttpRequestHeader);
}

// Tests that the Purpose header is ignored when comparing request headers.
TEST_F(PrerenderHostRegistryTest, PurposeHeaderIsIgnoredForParamMatching) {
  EXPECT_TRUE(CheckIsActivatedForParams(
      base::BindLambdaForTesting([](NavigationSimulatorImpl* navigation) {
        navigation->set_request_headers("Sec-Purpose: Test");
      })));
  ExpectUniqueSampleOfActivationNavigationParamsMatch(
      PrerenderHost::ActivationNavigationParamsMatch::kOk);
}

TEST_F(PrerenderHostRegistryTest,
       CompareInitialAndActivationBeginParams_LoadFlags) {
  // Load flags for renderer-initiated navigations are derived by the browser
  // from the navigation type, so set that rather than the flags directly.
  //
  // If the potential activation request requires validation or bypass of the
  // browser cache, the prerendered page should not be activated.
  //
  // Note that there's no navigation type that results in
  // net::LOAD_DISABLE_CACHE, so that case can't be tested.
  //
  // Also, the only navigation types that result in load flags that differ from
  // those of the initial prerender navigation but aren't in prerender's
  // kCacheLoadFlags set (resulting in
  // ActivationNavigationParamsMatch::kLoadFlags) are history and restore
  // navigations, which are browser-initiated, so would fail the
  // kInitiatorFrameToken check first. So the kCacheLoadFlags also isn't tested.
  EXPECT_FALSE(CheckIsActivatedForParams(
      base::BindLambdaForTesting([](NavigationSimulatorImpl* navigation) {
        // Results in net::LOAD_VALIDATE_CACHE.
        navigation->set_navigation_type(blink::mojom::NavigationType::RELOAD);
      })));
  EXPECT_FALSE(CheckIsActivatedForParams(
      base::BindLambdaForTesting([](NavigationSimulatorImpl* navigation) {
        // Results in net::LOAD_BYPASS_CACHE.
        navigation->set_navigation_type(
            blink::mojom::NavigationType::RELOAD_BYPASSING_CACHE);
      })));
  ExpectUniqueSampleOfActivationNavigationParamsMatch(
      PrerenderHost::ActivationNavigationParamsMatch::kCacheLoadFlags, 2);
}

TEST_F(PrerenderHostRegistryTest,
       CompareInitialAndActivationBeginParams_SkipServiceWorker) {
  EXPECT_FALSE(CheckIsActivatedForParams(
      base::BindLambdaForTesting([](NavigationSimulatorImpl* navigation) {
        navigation->set_skip_service_worker(true);
      })));
  ExpectUniqueSampleOfActivationNavigationParamsMatch(
      PrerenderHost::ActivationNavigationParamsMatch::kSkipServiceWorker);
}

TEST_F(PrerenderHostRegistryTest,
       CompareInitialAndActivationBeginParams_MixedContentContextType) {
  EXPECT_FALSE(CheckIsActivatedForParams(
      base::BindLambdaForTesting([](NavigationSimulatorImpl* navigation) {
        navigation->set_mixed_content_context_type(
            blink::mojom::MixedContentContextType::kNotMixedContent);
      })));
  ExpectUniqueSampleOfActivationNavigationParamsMatch(
      PrerenderHost::ActivationNavigationParamsMatch::kMixedContentContextType);
}

TEST_F(PrerenderHostRegistryTest,
       CompareInitialAndActivationBeginParams_IsFormSubmission) {
  EXPECT_FALSE(CheckIsActivatedForParams(
      base::BindLambdaForTesting([](NavigationSimulatorImpl* navigation) {
        navigation->SetIsFormSubmission(true);
      })));
  ExpectUniqueSampleOfActivationNavigationParamsMatch(
      PrerenderHost::ActivationNavigationParamsMatch::kIsFormSubmission);
}

TEST_F(PrerenderHostRegistryTest,
       CompareInitialAndActivationBeginParams_SearchableFormUrl) {
  EXPECT_FALSE(CheckIsActivatedForParams(
      base::BindLambdaForTesting([](NavigationSimulatorImpl* navigation) {
        const GURL kOriginalUrl("https://example.com/");
        navigation->set_searchable_form_url(kOriginalUrl);
      })));
  ExpectUniqueSampleOfActivationNavigationParamsMatch(
      PrerenderHost::ActivationNavigationParamsMatch::kSearchableFormUrl);
}

TEST_F(PrerenderHostRegistryTest,
       CompareInitialAndActivationBeginParams_SearchableFormEncoding) {
  EXPECT_FALSE(CheckIsActivatedForParams(
      base::BindLambdaForTesting([](NavigationSimulatorImpl* navigation) {
        navigation->set_searchable_form_encoding("Test encoding");
      })));
  ExpectUniqueSampleOfActivationNavigationParamsMatch(
      PrerenderHost::ActivationNavigationParamsMatch::kSearchableFormEncoding);
}

TEST_F(PrerenderHostRegistryTest,
       CompareInitialAndActivationCommonParams_InitiatorOrigin) {
  EXPECT_FALSE(CheckIsActivatedForParams(
      base::BindLambdaForTesting([](NavigationSimulatorImpl* navigation) {
        navigation->set_initiator_origin(url::Origin());
      })));
  ExpectUniqueSampleOfActivationNavigationParamsMatch(
      PrerenderHost::ActivationNavigationParamsMatch::kInitiatorOrigin);
}

TEST_F(PrerenderHostRegistryTest,
       CompareInitialAndActivationCommonParams_ShouldNotCheckMainWorldCSP) {
  // Initial navigation blocked by the main world CSP cancels prerendering.
  // So, it's safe to match the page for CSP bypassing requests from isolated
  // worlds (e.g., extensions).
  EXPECT_TRUE(CheckIsActivatedForParams(
      base::BindLambdaForTesting([](NavigationSimulatorImpl* navigation) {
        navigation->set_should_check_main_world_csp(
            network::mojom::CSPDisposition::DO_NOT_CHECK);
      })));
  ExpectUniqueSampleOfActivationNavigationParamsMatch(
      PrerenderHost::ActivationNavigationParamsMatch::kOk);
}

TEST_F(PrerenderHostRegistryTest,
       CompareInitialAndActivationCommonParams_Method) {
  EXPECT_FALSE(CheckIsActivatedForParams(
      base::BindLambdaForTesting([](NavigationSimulatorImpl* navigation) {
        navigation->SetMethod("POST");
      })));
  // The method parameter change is detected as a HTTP request header change.
  ExpectUniqueSampleOfActivationNavigationParamsMatch(
      PrerenderHost::ActivationNavigationParamsMatch::kHttpRequestHeader);
}

TEST_F(PrerenderHostRegistryTest,
       CompareInitialAndActivationCommonParams_HrefTranslate) {
  EXPECT_FALSE(CheckIsActivatedForParams(
      base::BindLambdaForTesting([](NavigationSimulatorImpl* navigation) {
        navigation->set_href_translate("test");
      })));
  ExpectUniqueSampleOfActivationNavigationParamsMatch(
      PrerenderHost::ActivationNavigationParamsMatch::kHrefTranslate);
}

TEST_F(PrerenderHostRegistryTest,
       CompareInitialAndActivationCommonParams_Transition) {
  EXPECT_FALSE(CheckIsActivatedForParams(
      base::BindLambdaForTesting([](NavigationSimulatorImpl* navigation) {
        navigation->SetTransition(ui::PAGE_TRANSITION_FORM_SUBMIT);
      })));
  ExpectUniqueSampleOfActivationNavigationParamsMatch(
      PrerenderHost::ActivationNavigationParamsMatch::kTransition);

  histogram_tester().ExpectUniqueSample(
      "Prerender.Experimental.ActivationTransitionMismatch.SpeculationRule",
      ui::PAGE_TRANSITION_FORM_SUBMIT, 1);
}

TEST_F(PrerenderHostRegistryTest,
       CompareInitialAndActivationCommonParams_EmbedderTransitions) {
  const GURL kPrerenderingUrl("https://example.com/next");
  constexpr char kMatchHistogram[] =
      "Prerender.Experimental.ActivationNavigationParamsMatch."
      "Embedder_DirectURLInput";

  auto create_and_commit_embedder_prerender = [&]() {
    registry().CancelAllHosts(PrerenderFinalStatus::kDestroyed);
    registry().CreateAndStartHost(GeneratePrerenderAttributes(
        kPrerenderingUrl, PreloadingTriggerType::kEmbedder, "DirectURLInput",
        std::nullopt, nullptr));
    PrerenderHost* prerender_host =
        registry().FindHostByUrlForTesting(kPrerenderingUrl);
    ASSERT_NE(prerender_host, nullptr);
    CommitPrerenderNavigation(*prerender_host);
  };

  // An embedder prerender started with TYPED | FROM_ADDRESS_BAR rejects
  // disallowed core transitions and disallowed qualifiers.
  const ui::PageTransition kRejectedTransitions[] = {
      ui::PAGE_TRANSITION_FORM_SUBMIT,
      ui::PAGE_TRANSITION_RELOAD,
      ui::PAGE_TRANSITION_AUTO_BOOKMARK,
      ui::PAGE_TRANSITION_KEYWORD_GENERATED,
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                ui::PAGE_TRANSITION_FROM_API),
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                ui::PAGE_TRANSITION_FROM_ADDRESS_BAR |
                                ui::PAGE_TRANSITION_FROM_API),
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                ui::PAGE_TRANSITION_SERVER_REDIRECT),
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_LINK |
                                ui::PAGE_TRANSITION_FORWARD_BACK),
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_LINK |
                                ui::PAGE_TRANSITION_HOME_PAGE),
  };
  for (ui::PageTransition transition : kRejectedTransitions) {
    SCOPED_TRACE(static_cast<int32_t>(transition));
    create_and_commit_embedder_prerender();
    std::unique_ptr<NavigationSimulatorImpl> rejected_nav =
        NavigationSimulatorImpl::CreateBrowserInitiated(kPrerenderingUrl,
                                                        contents());
    rejected_nav->SetTransition(transition);
    rejected_nav->Start();
    EXPECT_FALSE(rejected_nav->GetNavigationHandle()
                     ->is_running_potential_prerender_activation_checks());
  }
  histogram_tester().ExpectBucketCount(
      kMatchHistogram,
      PrerenderHost::ActivationNavigationParamsMatch::kTransition,
      std::size(kRejectedTransitions));

  // Compatible user navigation transitions (with or without FROM_ADDRESS_BAR)
  // are allowed to activate an embedder prerender.
  const ui::PageTransition kAcceptedTransitions[] = {
      ui::PAGE_TRANSITION_LINK,
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_LINK |
                                ui::PAGE_TRANSITION_FROM_ADDRESS_BAR),
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_LINK |
                                ui::PAGE_TRANSITION_CLIENT_REDIRECT),
      ui::PAGE_TRANSITION_TYPED,
      ui::PAGE_TRANSITION_GENERATED,
      ui::PAGE_TRANSITION_KEYWORD,
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_GENERATED |
                                ui::PAGE_TRANSITION_FROM_ADDRESS_BAR),
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_KEYWORD |
                                ui::PAGE_TRANSITION_FROM_ADDRESS_BAR),
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                ui::PAGE_TRANSITION_FROM_ADDRESS_BAR),
  };
  for (ui::PageTransition transition : kAcceptedTransitions) {
    SCOPED_TRACE(static_cast<int32_t>(transition));
    create_and_commit_embedder_prerender();
    std::unique_ptr<NavigationSimulatorImpl> accepted_nav =
        NavigationSimulatorImpl::CreateBrowserInitiated(kPrerenderingUrl,
                                                        contents());
    accepted_nav->SetTransition(transition);
    accepted_nav->Start();
    EXPECT_TRUE(accepted_nav->GetNavigationHandle()
                    ->is_running_potential_prerender_activation_checks());
  }
  histogram_tester().ExpectBucketCount(
      kMatchHistogram, PrerenderHost::ActivationNavigationParamsMatch::kOk,
      std::size(kAcceptedTransitions));

  // A renderer-initiated LINK navigation must still fail to activate an
  // embedder prerender even though LINK is in the embedder transition
  // allowlist.
  create_and_commit_embedder_prerender();
  {
    std::unique_ptr<NavigationSimulatorImpl> renderer_nav =
        NavigationSimulatorImpl::CreateRendererInitiated(
            kPrerenderingUrl, contents()->GetPrimaryMainFrame());
    renderer_nav->SetTransition(ui::PAGE_TRANSITION_LINK);
    renderer_nav->Start();
    EXPECT_FALSE(renderer_nav->GetNavigationHandle()
                     ->is_running_potential_prerender_activation_checks());
  }
  histogram_tester().ExpectBucketCount(
      kMatchHistogram,
      PrerenderHost::ActivationNavigationParamsMatch::kInitiatorFrameToken, 1);

  // A browser-initiated TYPED | FROM_ADDRESS_BAR navigation must not activate
  // a Speculation Rules prerender.
  registry().CancelAllHosts(PrerenderFinalStatus::kDestroyed);
  {
    RenderFrameHostImpl* render_frame_host = contents()->GetPrimaryMainFrame();
    registry().CreateAndStartHost(GeneratePrerenderAttributes(
        kPrerenderingUrl, PreloadingTriggerType::kSpeculationRule, "",
        blink::mojom::SpeculationEagerness::kImmediate, render_frame_host));
    PrerenderHost* prerender_host =
        registry().FindHostByUrlForTesting(kPrerenderingUrl);
    ASSERT_NE(prerender_host, nullptr);
    CommitPrerenderNavigation(*prerender_host);

    std::unique_ptr<NavigationSimulatorImpl> browser_nav =
        NavigationSimulatorImpl::CreateBrowserInitiated(kPrerenderingUrl,
                                                        contents());
    browser_nav->SetTransition(ui::PageTransitionFromInt(
        ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_FROM_ADDRESS_BAR));
    browser_nav->Start();
    EXPECT_FALSE(browser_nav->GetNavigationHandle()
                     ->is_running_potential_prerender_activation_checks());
    ExpectBucketCountOfActivationNavigationParamsMatch(
        PrerenderHost::ActivationNavigationParamsMatch::kInitiatorFrameToken,
        1);
  }

  // Directly exercise the trigger_type() == PreloadingTriggerType::kEmbedder
  // guard in AreCommonNavigationParamsCompatibleWithNavigation(): a
  // Speculation Rules prerender with matching initiator params still rejects
  // an embedder-allowlisted transition with kTransition.
  registry().CancelAllHosts(PrerenderFinalStatus::kDestroyed);
  {
    RenderFrameHostImpl* render_frame_host = contents()->GetPrimaryMainFrame();
    registry().CreateAndStartHost(GeneratePrerenderAttributes(
        kPrerenderingUrl, PreloadingTriggerType::kSpeculationRule, "",
        blink::mojom::SpeculationEagerness::kImmediate, render_frame_host));
    PrerenderHost* prerender_host =
        registry().FindHostByUrlForTesting(kPrerenderingUrl);
    ASSERT_NE(prerender_host, nullptr);
    CommitPrerenderNavigation(*prerender_host);

    NavigationController::LoadURLParams load_url_params(kPrerenderingUrl);
    load_url_params.is_renderer_initiated = true;
    load_url_params.initiator_origin =
        render_frame_host->GetLastCommittedOrigin();
    load_url_params.initiator_frame_token = render_frame_host->GetFrameToken();
    load_url_params.initiator_process_id =
        render_frame_host->GetProcess()->GetID();
    load_url_params.initiator_navigation_state =
        render_frame_host->GetCurrentInitiatorNavigationState();
    load_url_params.transition_type = ui::PageTransitionFromInt(
        ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_FROM_ADDRESS_BAR);

    std::unique_ptr<NavigationSimulatorImpl> mismatched_transition_nav =
        NavigationSimulatorImpl::CreateBrowserInitiated(kPrerenderingUrl,
                                                        contents());
    mismatched_transition_nav->SetLoadURLParams(&load_url_params);
    mismatched_transition_nav->Start();
    EXPECT_FALSE(mismatched_transition_nav->GetNavigationHandle()
                     ->is_running_potential_prerender_activation_checks());
    ExpectBucketCountOfActivationNavigationParamsMatch(
        PrerenderHost::ActivationNavigationParamsMatch::kTransition, 1);
  }
}

TEST_F(PrerenderHostRegistryTest,
       CompareInitialAndActivationCommonParams_EmbedderWithUrlMatchPredicate) {
  const GURL kPrerenderingUrl("https://example.com/search?q=cats");
  const GURL kPredicateMatchedUrl("https://example.com/search?q=cats&tbm=isch");
  constexpr char kMatchHistogram[] =
      "Prerender.Experimental.ActivationNavigationParamsMatch."
      "Embedder_DefaultSearchEngine";

  auto create_and_commit_dse_prerender = [&]() {
    registry().CancelAllHosts(PrerenderFinalStatus::kDestroyed);
    PrerenderAttributes attributes = GeneratePrerenderAttributes(
        kPrerenderingUrl, PreloadingTriggerType::kEmbedder,
        "DefaultSearchEngine", std::nullopt, nullptr);
    attributes.transition_type = ui::PageTransitionFromInt(
        ui::PAGE_TRANSITION_GENERATED | ui::PAGE_TRANSITION_FROM_ADDRESS_BAR);
    attributes.url_match_predicate = base::BindRepeating(
        [](const GURL& url, const std::optional<UrlMatchType>&) {
          return url.path() == "/search";
        });
    registry().CreateAndStartHost(std::move(attributes));
    PrerenderHost* prerender_host =
        registry().FindHostByUrlForTesting(kPrerenderingUrl);
    ASSERT_NE(prerender_host, nullptr);
    CommitPrerenderNavigation(*prerender_host);
  };

  // Embedder prerenders using a custom url_match_predicate (such as Default
  // Search Engine prerendering) must require exact transition matching and
  // reject cross-activation by TYPED | FROM_ADDRESS_BAR, KEYWORD |
  // FROM_ADDRESS_BAR, or LINK.
  const ui::PageTransition kRejectedTransitions[] = {
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                ui::PAGE_TRANSITION_FROM_ADDRESS_BAR),
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_KEYWORD |
                                ui::PAGE_TRANSITION_FROM_ADDRESS_BAR),
      ui::PAGE_TRANSITION_LINK,
  };
  for (ui::PageTransition transition : kRejectedTransitions) {
    SCOPED_TRACE(static_cast<int32_t>(transition));
    create_and_commit_dse_prerender();
    std::unique_ptr<NavigationSimulatorImpl> rejected_nav =
        NavigationSimulatorImpl::CreateBrowserInitiated(kPredicateMatchedUrl,
                                                        contents());
    rejected_nav->SetTransition(transition);
    rejected_nav->Start();
    EXPECT_FALSE(rejected_nav->GetNavigationHandle()
                     ->is_running_potential_prerender_activation_checks());
  }
  histogram_tester().ExpectBucketCount(
      kMatchHistogram,
      PrerenderHost::ActivationNavigationParamsMatch::kTransition,
      std::size(kRejectedTransitions));

  // Exact transition match still succeeds.
  create_and_commit_dse_prerender();
  {
    std::unique_ptr<NavigationSimulatorImpl> accepted_nav =
        NavigationSimulatorImpl::CreateBrowserInitiated(kPredicateMatchedUrl,
                                                        contents());
    accepted_nav->SetTransition(ui::PageTransitionFromInt(
        ui::PAGE_TRANSITION_GENERATED | ui::PAGE_TRANSITION_FROM_ADDRESS_BAR));
    accepted_nav->Start();
    EXPECT_TRUE(accepted_nav->GetNavigationHandle()
                    ->is_running_potential_prerender_activation_checks());
  }
  histogram_tester().ExpectBucketCount(
      kMatchHistogram, PrerenderHost::ActivationNavigationParamsMatch::kOk, 1);
}

TEST_F(
    PrerenderHostRegistryTest,
    CompareInitialAndActivationCommonParams_EmbedderDisallowedInitialTransition) {
  const GURL kPrerenderingUrl("https://example.com/next");
  constexpr char kMatchHistogram[] =
      "Prerender.Experimental.ActivationNavigationParamsMatch."
      "Embedder_BookmarkBar";

  auto create_and_commit_embedder_prerender =
      [&](ui::PageTransition initial_transition) {
        registry().CancelAllHosts(PrerenderFinalStatus::kDestroyed);
        PrerenderAttributes attributes = GeneratePrerenderAttributes(
            kPrerenderingUrl, PreloadingTriggerType::kEmbedder, "BookmarkBar",
            std::nullopt, nullptr);
        attributes.transition_type = initial_transition;
        registry().CreateAndStartHost(std::move(attributes));
        PrerenderHost* prerender_host =
            registry().FindHostByUrlForTesting(kPrerenderingUrl);
        ASSERT_NE(prerender_host, nullptr);
        CommitPrerenderNavigation(*prerender_host);
      };

  // Embedder prerenders started with a disallowed core type (AUTO_BOOKMARK) or
  // disallowed qualifier (TYPED | FROM_API) are outside the embedder transition
  // allowlist and must reject cross-activation by LINK, while still accepting
  // exact transition matches.
  const ui::PageTransition kDisallowedInitialTransitions[] = {
      ui::PAGE_TRANSITION_AUTO_BOOKMARK,
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                ui::PAGE_TRANSITION_FROM_API),
  };
  for (ui::PageTransition initial_transition : kDisallowedInitialTransitions) {
    SCOPED_TRACE(static_cast<int32_t>(initial_transition));
    create_and_commit_embedder_prerender(initial_transition);
    {
      std::unique_ptr<NavigationSimulatorImpl> rejected_nav =
          NavigationSimulatorImpl::CreateBrowserInitiated(kPrerenderingUrl,
                                                          contents());
      rejected_nav->SetTransition(ui::PAGE_TRANSITION_LINK);
      rejected_nav->Start();
      EXPECT_FALSE(rejected_nav->GetNavigationHandle()
                       ->is_running_potential_prerender_activation_checks());
    }

    create_and_commit_embedder_prerender(initial_transition);
    {
      std::unique_ptr<NavigationSimulatorImpl> accepted_nav =
          NavigationSimulatorImpl::CreateBrowserInitiated(kPrerenderingUrl,
                                                          contents());
      accepted_nav->SetTransition(initial_transition);
      accepted_nav->Start();
      EXPECT_TRUE(accepted_nav->GetNavigationHandle()
                      ->is_running_potential_prerender_activation_checks());
    }
  }
  histogram_tester().ExpectBucketCount(
      kMatchHistogram,
      PrerenderHost::ActivationNavigationParamsMatch::kTransition,
      std::size(kDisallowedInitialTransitions));
  histogram_tester().ExpectBucketCount(
      kMatchHistogram, PrerenderHost::ActivationNavigationParamsMatch::kOk,
      std::size(kDisallowedInitialTransitions));
}

TEST_F(PrerenderHostRegistryTest,
       CompareInitialAndActivationCommonParams_RequestContextType) {
  EXPECT_FALSE(CheckIsActivatedForParams(
      base::BindLambdaForTesting([](NavigationSimulatorImpl* navigation) {
        navigation->set_request_context_type(
            blink::mojom::RequestContextType::AUDIO);
      })));
  ExpectUniqueSampleOfActivationNavigationParamsMatch(
      PrerenderHost::ActivationNavigationParamsMatch::kRequestContextType);
}

TEST_F(PrerenderHostRegistryTest,
       CompareInitialAndActivationCommonParams_ReferrerPolicy) {
  EXPECT_TRUE(CheckIsActivatedForParams(
      base::BindLambdaForTesting([&](NavigationSimulatorImpl* navigation) {
        navigation->SetReferrer(blink::mojom::Referrer::New(
            contents()->GetPrimaryMainFrame()->GetLastCommittedURL(),
            network::mojom::ReferrerPolicy::kAlways));
      })));
  ExpectUniqueSampleOfActivationNavigationParamsMatch(
      PrerenderHost::ActivationNavigationParamsMatch::kOk);
}

// End navigation parameter matching tests ---------

// Begin replication state matching tests ----------

TEST_F(PrerenderHostRegistryTest, InsecureRequestPolicyIsSetWhilePrerendering) {
  SetupPrerenderAndCommit(
      base::BindLambdaForTesting([](NavigationSimulatorImpl* navigation) {
        navigation->set_insecure_request_policy(
            blink::mojom::InsecureRequestPolicy::kBlockAllMixedContent);
      }));
  EXPECT_EQ(contents()
                ->GetPrimaryMainFrame()
                ->frame_tree_node()
                ->current_replication_state()
                .insecure_request_policy,
            blink::mojom::InsecureRequestPolicy::kBlockAllMixedContent);
}

TEST_F(PrerenderHostRegistryTest,
       InsecureNavigationsSetIsSetWhilePrerendering) {
  SetupPrerenderAndCommit(
      base::BindLambdaForTesting([](NavigationSimulatorImpl* navigation) {
        const std::vector<uint32_t> insecure_navigations = {1, 2};
        navigation->set_insecure_navigations_set(insecure_navigations);
      }));
  const std::vector<uint32_t> insecure_navigations = {1, 2};
  EXPECT_EQ(contents()
                ->GetPrimaryMainFrame()
                ->frame_tree_node()
                ->current_replication_state()
                .insecure_navigations_set,
            insecure_navigations);
}

// End replication state matching tests ------------

TEST_F(PrerenderHostRegistryTest, OneTaskToDeleteAllHosts) {
  std::vector<PrerenderHostId> prerender_host_ids;
  std::vector<std::unique_ptr<test::PrerenderHostObserver>>
      prerender_host_observers;

  for (int i = 0; i < 2; i++) {
    const GURL prerendering_url("https://example.com/next" +
                                base::NumberToString(i));
    PrerenderHostId prerender_host_id =
        registry().CreateAndStartHost(GeneratePrerenderAttributes(
            prerendering_url, PreloadingTriggerType::kSpeculationRule, "",
            blink::mojom::SpeculationEagerness::kImmediate,
            contents()->GetPrimaryMainFrame()));

    prerender_host_observers.emplace_back(
        std::make_unique<test::PrerenderHostObserver>(*contents(),
                                                      prerender_host_id));
    prerender_host_ids.push_back(prerender_host_id);
  }
  int pending_task_before_posting_abandon_task =
      task_environment()->GetPendingMainThreadTaskCount();
  registry().CancelHosts(
      prerender_host_ids,
      PrerenderCancellationReason(PrerenderFinalStatus::kDestroyed));
  int pending_task_after_posting_abandon_task =
      task_environment()->GetPendingMainThreadTaskCount();
  // Only one task was posted.
  EXPECT_EQ(pending_task_before_posting_abandon_task + 1,
            pending_task_after_posting_abandon_task);
  for (auto& observer : prerender_host_observers) {
    // All PrerenderHosts were deleted, so it should not timeout.
    observer->WaitForDestroyed();
  }
}

TEST_F(PrerenderHostRegistryTest, DisallowPageHavingEffectiveUrl_TriggerUrl) {
  const GURL original_url = contents()->GetLastCommittedURL();
  const GURL kModifiedSiteUrl("custom-scheme://custom");

  // Let the trigger's URL have the effective URL.
  EffectiveURLContentBrowserClient modified_client(
      original_url, kModifiedSiteUrl,
      /*requires_dedicated_process=*/false);
  ContentBrowserClient* old_client =
      SetBrowserClientForTesting(&modified_client);

  // Start prerendering. This should fail as the initiator's URL has the
  // effective URL.
  const GURL kPrerenderingUrl("https://example.com/empty.html");
  const PrerenderHostId prerender_host_id =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          kPrerenderingUrl, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()));
  EXPECT_FALSE(prerender_host_id);
  PrerenderHost* prerender_host =
      registry().FindNonReservedHostById(prerender_host_id);
  EXPECT_EQ(prerender_host, nullptr);
  ExpectUniqueSampleOfSpeculationRuleFinalStatus(
      PrerenderFinalStatus::kTriggerUrlHasEffectiveUrl);

  SetBrowserClientForTesting(old_client);
}

TEST_F(PrerenderHostRegistryTest,
       DisallowPageHavingEffectiveUrl_PrerenderingUrl) {
  const GURL original_url = contents()->GetLastCommittedURL();
  const GURL kPrerenderingUrl("https://example.com/empty.html");
  const GURL kModifiedSiteUrl("custom-scheme://custom");

  // Let the prerendering URL have the effective URL.
  EffectiveURLContentBrowserClient modified_client(
      kPrerenderingUrl, kModifiedSiteUrl,
      /*requires_dedicated_process=*/false);
  ContentBrowserClient* old_client =
      SetBrowserClientForTesting(&modified_client);

  // Start prerendering. This should fail as the prerendering URL has the
  // effective URL.
  const PrerenderHostId prerender_host_id =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          kPrerenderingUrl, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()));
  EXPECT_FALSE(prerender_host_id);
  PrerenderHost* prerender_host =
      registry().FindNonReservedHostById(prerender_host_id);
  EXPECT_EQ(prerender_host, nullptr);
  ExpectUniqueSampleOfSpeculationRuleFinalStatus(
      PrerenderFinalStatus::kPrerenderingUrlHasEffectiveUrl);

  SetBrowserClientForTesting(old_client);
}

TEST_F(PrerenderHostRegistryTest,
       DisallowPageHavingEffectiveUrl_ActivationUrl) {
  const GURL original_url = contents()->GetLastCommittedURL();
  const GURL kPrerenderingUrl("https://example.com/empty.html");
  const GURL kModifiedSiteUrl("custom-scheme://custom");

  // Start prerendering.
  const PrerenderHostId prerender_host_id =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          kPrerenderingUrl, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()));
  ASSERT_TRUE(prerender_host_id);
  PrerenderHost* prerender_host =
      registry().FindHostByUrlForTesting(kPrerenderingUrl);
  CommitPrerenderNavigation(*prerender_host);

  // Let the prerendering URL have the effective URL after prerendering.
  EffectiveURLContentBrowserClient modified_client(
      kPrerenderingUrl, kModifiedSiteUrl,
      /*requires_dedicated_process=*/false);
  ContentBrowserClient* old_client =
      SetBrowserClientForTesting(&modified_client);

  // Navigate the primary page to the prerendering URL that has the effective
  // URL. This should fail to activate the prerendered page.
  contents()->NavigateAndCommit(kPrerenderingUrl);

  ExpectUniqueSampleOfSpeculationRuleFinalStatus(
      PrerenderFinalStatus::kActivationUrlHasEffectiveUrl);

  SetBrowserClientForTesting(old_client);
}

TEST_F(PrerenderHostRegistryTest, PotentialPrerenderProcessReuseUMA) {
  const GURL kPrerenderingUrl("https://example.com/next");
  // Start prerendering.
  const PrerenderHostId prerender_host_id =
      registry().CreateAndStartHost(GeneratePrerenderAttributes(
          kPrerenderingUrl, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()));
  ASSERT_TRUE(prerender_host_id);
  PrerenderHost* prerender_host =
      registry().FindHostByUrlForTesting(kPrerenderingUrl);
  CommitPrerenderNavigation(*prerender_host);

  {
    base::HistogramTester histogram_tester;
    auto navigation = CreateActivation(kPrerenderingUrl, *contents());
    navigation->Start();
    histogram_tester.ExpectUniqueSample(
        "Prerender.Experimental.PrerenderProcessReuseAvailability",
        PrerenderHostRegistry::PrerenderProcessReuseAvailability::
            kHasMatchableHosts,
        1);
  }
  {
    base::HistogramTester histogram_tester;
    const GURL kSameSiteUrl("https://example.com/other");
    auto navigation = CreateActivation(kSameSiteUrl, *contents());
    navigation->Start();
    histogram_tester.ExpectUniqueSample(
        "Prerender.Experimental.PrerenderProcessReuseAvailability",
        PrerenderHostRegistry::PrerenderProcessReuseAvailability::
            kHasSameOriginHosts,
        1);
  }
  {
    base::HistogramTester histogram_tester;
    const GURL kSameSiteUrl("https://www.example.com:8000/other");
    auto navigation = CreateActivation(kSameSiteUrl, *contents());
    navigation->Start();
    histogram_tester.ExpectUniqueSample(
        "Prerender.Experimental.PrerenderProcessReuseAvailability",
        PrerenderHostRegistry::PrerenderProcessReuseAvailability::
            kHasSameSiteHosts,
        1);
  }
  {
    base::HistogramTester histogram_tester;
    const GURL kNotSameSiteUrl("https://another.com/other");
    auto navigation = CreateActivation(kNotSameSiteUrl, *contents());
    navigation->Start();
    histogram_tester.ExpectUniqueSample(
        "Prerender.Experimental.PrerenderProcessReuseAvailability",
        PrerenderHostRegistry::PrerenderProcessReuseAvailability::
            kNoSameOriginOrSiteHosts,
        1);
  }
}

class ScopedPendingDialogWebContentsDelegate final
    : public WebContentsDelegate,
      public JavaScriptDialogManager {
 public:
  explicit ScopedPendingDialogWebContentsDelegate(WebContents& web_contents)
      : web_contents_(web_contents.GetWeakPtr()),
        previous_delegate_(web_contents.GetDelegate()) {
    web_contents_->SetDelegate(this);
  }
  ~ScopedPendingDialogWebContentsDelegate() override {
    if (web_contents_) {
      CancelDialogs(web_contents_.get(), /*reset_state=*/true);
      web_contents_->SetDelegate(previous_delegate_);
    }
  }

  // WebContentsDelegate:
  PreloadingEligibility IsPrerender2Supported(
      WebContents& web_contents,
      PreloadingTriggerType trigger_type) override {
    return PreloadingEligibility::kEligible;
  }

  JavaScriptDialogManager* GetJavaScriptDialogManager(
      WebContents* source) override {
    return this;
  }

  // JavaScriptDialogManager:
  void RunJavaScriptDialog(WebContents* web_contents,
                           RenderFrameHost* render_frame_host,
                           JavaScriptDialogType dialog_type,
                           const std::u16string& message_text,
                           const std::u16string& default_prompt_text,
                           DialogClosedCallback callback,
                           bool* did_suppress_message) override {
    *did_suppress_message = false;
    pending_callback_ = std::move(callback);
  }

  void RunBeforeUnloadDialog(WebContents* web_contents,
                             RenderFrameHost* render_frame_host,
                             bool is_reload,
                             DialogClosedCallback callback) override {
    std::move(callback).Run(true, std::u16string());
  }

  bool HandleJavaScriptDialog(WebContents* web_contents,
                              bool accept,
                              const std::u16string* prompt_override) override {
    if (!pending_callback_) {
      return false;
    }
    std::move(pending_callback_)
        .Run(accept, prompt_override ? *prompt_override : std::u16string());
    return true;
  }

  void CancelDialogs(WebContents* web_contents, bool reset_state) override {
    if (pending_callback_) {
      std::move(pending_callback_).Run(false, std::u16string());
    }
  }

 private:
  base::WeakPtr<WebContents> web_contents_;
  raw_ptr<WebContentsDelegate> previous_delegate_;
  DialogClosedCallback pending_callback_;
};

class HostDestructionDeferralObserver final : public PrerenderHost::Observer {
 public:
  HostDestructionDeferralObserver(
      PrerenderHost& host,
      base::WeakPtr<NavigationRequest> navigation_request)
      : navigation_request_(std::move(navigation_request)) {
    observation_.Observe(&host);
  }
  ~HostDestructionDeferralObserver() override = default;

  void OnHostDestroyed(PrerenderFinalStatus status) override {
    was_destroyed_ = true;
    was_deferred_in_on_host_destroyed_ =
        navigation_request_ &&
        navigation_request_->IsCommitDeferringConditionDeferredForTesting();
    observation_.Reset();
  }

  bool was_destroyed() const { return was_destroyed_; }
  bool was_deferred_in_on_host_destroyed() const {
    return was_deferred_in_on_host_destroyed_;
  }

 private:
  base::WeakPtr<NavigationRequest> navigation_request_;
  bool was_destroyed_ = false;
  bool was_deferred_in_on_host_destroyed_ = false;
  base::ScopedObservation<PrerenderHost, PrerenderHost::Observer> observation_{
      this};
};

// Injects an un-pumped mock timer task runner into
// PrerenderNoVarySearchHintCommitDeferringCondition so its block-until-head
// timer is isolated from BrowserTaskEnvironment's MOCK_TIME auto-fast-forward
// during RunUntil() and so navigation resumption is verified to post to the
// current default sequence rather than GetTimerTaskRunner().
class ScopedNoVarySearchHintMockTimerTaskRunner final {
 public:
  ScopedNoVarySearchHintMockTimerTaskRunner()
      : task_runner_(base::MakeRefCounted<base::TestMockTimeTaskRunner>()) {
    PrerenderNoVarySearchHintCommitDeferringCondition::
        SetTimerTaskRunnerForTesting(task_runner_);
  }
  ~ScopedNoVarySearchHintMockTimerTaskRunner() {
    PrerenderNoVarySearchHintCommitDeferringCondition::
        SetTimerTaskRunnerForTesting(nullptr);
  }

  base::TestMockTimeTaskRunner& task_runner() const { return *task_runner_; }

 private:
  scoped_refptr<base::TestMockTimeTaskRunner> task_runner_;
};

void StartNoVarySearchHintPrerender(PreloadingDecider& preloading_decider,
                                    const GURL& prerendering_url) {
  auto candidate = CreatePrerenderCandidate(prerendering_url);
  candidate->no_vary_search_hint = network::mojom::NoVarySearch::New(
      network::mojom::SearchParamsVariance::NewNoVaryParams({"a"}),
      /*vary_on_key_order=*/true);
  std::vector<blink::mojom::SpeculationCandidatePtr> candidates;
  candidates.push_back(std::move(candidate));
  preloading_decider.UpdateSpeculationCandidates(
      candidates, /*enable_cross_origin_prerender_iframes=*/false);
}

void WaitForNoVarySearchHintDeferral(
    base::WeakPtr<NavigationRequest> navigation_request) {
  ASSERT_TRUE(navigation_request);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return navigation_request &&
           navigation_request->IsCommitDeferringConditionDeferredForTesting();
  }));
  ASSERT_TRUE(navigation_request);
  ASSERT_NE(navigation_request->GetCommitDeferringConditionForTesting(),
            nullptr);
  EXPECT_STREQ(navigation_request->GetCommitDeferringConditionForTesting()
                   ->TraceEventName(),
               "PrerenderNoVarySearchHintCommitDeferringCondition");
}

void ShowPendingAlertDialog(TestWebContents& web_contents,
                            RenderFrameHostImpl* rfh) {
  web_contents.RunJavaScriptDialog(rfh, u"sample_dialog", u"",
                                   JAVASCRIPT_DIALOG_TYPE_ALERT,
                                   /*disable_third_party_subframe_suppresion=*/
                                   false, base::DoNothing());
  ASSERT_TRUE(web_contents.IsJavaScriptDialogShowing());
}

void FlushCurrentSequence() {
  base::RunLoop flush_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_loop.QuitClosure());
  flush_loop.Run();
}

// Verifies that when updating speculation candidates synchronously destroys a
// PrerenderHost (via ClosePage while a JavaScript dialog is showing) while
// PrerenderNoVarySearchHintCommitDeferringCondition is deferring an activation
// navigation, navigation resumption is posted asynchronously to the current
// default task runner rather than running synchronously inside
// ~PrerenderHost().
TEST_F(PrerenderHostRegistryTest,
       CancelNoVarySearchHintHostSynchronouslyWhileDeferred) {
  ScopedNoVarySearchHintMockTimerTaskRunner mock_timer_task_runner;
  ScopedPendingDialogWebContentsDelegate dialog_delegate(*contents());
  const GURL original_url = contents()->GetLastCommittedURL();
  const GURL kPrerenderingUrl("https://example.com/next?a=1");
  const GURL kActivationUrl("https://example.com/next?a=2");
  const GURL kReplacementPrerenderingUrl("https://example.com/other");

  RenderFrameHostImpl* primary_rfh = contents()->GetPrimaryMainFrame();
  ASSERT_NE(primary_rfh, nullptr);
  auto* preloading_decider =
      PreloadingDecider::GetOrCreateForCurrentDocument(primary_rfh);
  ASSERT_NE(preloading_decider, nullptr);

  // Start a prerender with a No-Vary-Search hint whose response headers have
  // not yet arrived.
  StartNoVarySearchHintPrerender(*preloading_decider, kPrerenderingUrl);

  PrerenderHost* prerender_host =
      registry().FindHostByUrlForTesting(kPrerenderingUrl);
  ASSERT_NE(prerender_host, nullptr);
  ASSERT_TRUE(prerender_host->no_vary_search_hint().has_value());
  ASSERT_FALSE(prerender_host->were_headers_received());

  test::PrerenderHostObserver prerender_host_observer(*contents(),
                                                      kPrerenderingUrl);

  // Start a renderer-initiated navigation matching the No-Vary-Search hint so
  // PrerenderNoVarySearchHintCommitDeferringCondition defers waiting for
  // headers.
  std::unique_ptr<NavigationSimulatorImpl> navigation =
      CreateActivation(kActivationUrl, *contents());
  navigation->Start();

  ASSERT_NE(navigation->GetNavigationHandle(), nullptr);
  base::WeakPtr<NavigationRequest> navigation_request =
      navigation->GetNavigationHandle()->GetWeakPtr();
  ASSERT_NO_FATAL_FAILURE(WaitForNoVarySearchHintDeferral(navigation_request));
  EXPECT_EQ(contents()->GetLastCommittedURL(), original_url);

  // Register after navigation->Start() so this observer runs after
  // PrerenderNoVarySearchHintCommitDeferringCondition::OnHostDestroyed.
  HostDestructionDeferralObserver deferral_observer(*prerender_host,
                                                    navigation_request);

  // Show a JavaScript dialog so RenderFrameHostImpl::ClosePage completes
  // synchronously when the speculation candidate is removed.
  ASSERT_NO_FATAL_FAILURE(ShowPendingAlertDialog(*contents(), primary_rfh));
  ASSERT_TRUE(
      prerender_host->GetPrerenderedMainFrameHost()->IsPageReadyToBeClosed());

  // Replace the candidate synchronously on the current stack.
  std::vector<blink::mojom::SpeculationCandidatePtr> updated_candidates;
  updated_candidates.push_back(
      CreatePrerenderCandidate(kReplacementPrerenderingUrl));
  preloading_decider->UpdateSpeculationCandidates(
      updated_candidates,
      /*enable_cross_origin_prerender_iframes=*/false);

  // ~PrerenderHost() and OnHostDestroyed() ran synchronously via ClosePage,
  // recording kHostDestroyed, while navigation resumption remains pending on
  // the task queue rather than running synchronously inside ~PrerenderHost().
  EXPECT_EQ(registry().FindHostByUrlForTesting(kPrerenderingUrl), nullptr);
  EXPECT_NE(registry().FindHostByUrlForTesting(kReplacementPrerenderingUrl),
            nullptr);
  EXPECT_TRUE(deferral_observer.was_destroyed());
  EXPECT_TRUE(deferral_observer.was_deferred_in_on_host_destroyed());
  histogram_tester().ExpectUniqueSample(
      "Prerender.Experimental.WaitingForHeadersFinishedReason.SpeculationRule",
      PrerenderHost::WaitingForHeadersFinishedReason::kHostDestroyed, 1);
  EXPECT_TRUE(
      navigation_request->IsCommitDeferringConditionDeferredForTesting());

  // Running the posted resumption task falls back to regular navigation and
  // commits cleanly without pumping `mock_timer_task_runner`.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return navigation_request &&
           !navigation_request->IsCommitDeferringConditionDeferredForTesting();
  }));
  EXPECT_FALSE(prerender_host_observer.was_activated());

  ASSERT_TRUE(dialog_delegate.HandleJavaScriptDialog(contents(),
                                                     /*accept=*/true, nullptr));
  navigation->Commit();
  EXPECT_EQ(contents()->GetPrimaryMainFrame()->GetLastCommittedURL(),
            kActivationUrl);
}

// Verifies that when fallback navigation triggers an early RenderFrameHost swap
// on a non-live initiator, asynchronous resumption in OnHostDestroyed defers
// the swap until after UpdateSpeculationCandidates returns.
TEST_F(PrerenderHostRegistryTest,
       CancelNoVarySearchHintHostSynchronouslyAndDestroyInitiatorOnFallback) {
  if (ShouldSkipEarlyCommitPendingForCrashedFrame()) {
    GTEST_SKIP();
  }
  ScopedNoVarySearchHintMockTimerTaskRunner mock_timer_task_runner;
  ScopedPendingDialogWebContentsDelegate dialog_delegate(*contents());
  contents()->GetController().GetBackForwardCache().DisableForTesting(
      BackForwardCache::TEST_REQUIRES_NO_CACHING);

  // Commit an Origin-Agent-Cluster isolated initiator with a
  // Connection-Allowlist that allows the prerendered URL but blocks the
  // fallback activation URL, so fallback navigation fails synchronously and
  // triggers an early RenderFrameHost swap that destroys the non-live
  // initiator RenderFrameHostImpl.
  const GURL kInitiatorUrl("https://a.example.com/");
  const GURL kPrerenderingUrl("https://b.example.com/next?a=1");
  const GURL kActivationUrl("https://b.example.com/next?a=2");
  {
    auto initiator_nav = NavigationSimulatorImpl::CreateBrowserInitiated(
        kInitiatorUrl, contents());
    initiator_nav->Start();
    initiator_nav->SetResponseHeaders(
        net::HttpResponseHeaders::Builder({1, 1}, "200 OK")
            .AddHeader("Origin-Agent-Cluster", "?1")
            .AddHeader("Connection-Allowlist",
                       "(\"https://b.example.com/next?a=1\")")
            .Build());
    initiator_nav->Commit();
  }

  RenderFrameHostImpl* primary_rfh = contents()->GetPrimaryMainFrame();
  ASSERT_NE(primary_rfh, nullptr);
  ASSERT_EQ(primary_rfh->GetLastCommittedURL(), kInitiatorUrl);
  base::WeakPtr<RenderFrameHostImpl> primary_rfh_weak =
      primary_rfh->GetWeakPtr();

  // Pause a renderer-initiated navigation on beforeunload so its
  // NavigationRequest is created before the initiator's renderer process exits.
  main_test_rfh()->SuddenTerminationDisablerChanged(
      true, blink::mojom::SuddenTerminationDisablerType::kBeforeUnloadHandler);
  main_test_rfh()->ActivateUserActivation(
      blink::mojom::UserActivationNotificationType::kTest,
      /*sticky_only=*/true);

  NavigationController::LoadURLParams load_url_params(kActivationUrl);
  load_url_params.is_renderer_initiated = true;
  load_url_params.initiator_origin = primary_rfh->GetLastCommittedOrigin();
  load_url_params.initiator_frame_token = primary_rfh->GetFrameToken();
  load_url_params.initiator_process_id = primary_rfh->GetProcess()->GetID();
  load_url_params.initiator_navigation_state =
      primary_rfh->GetCurrentInitiatorNavigationState();
  load_url_params.transition_type = ui::PAGE_TRANSITION_LINK;
  load_url_params.referrer =
      Referrer(kInitiatorUrl,
               network::mojom::ReferrerPolicy::kStrictOriginWhenCrossOrigin);
  auto navigation = NavigationSimulatorImpl::CreateBrowserInitiated(
      kActivationUrl, contents());
  navigation->SetLoadURLParams(&load_url_params);
  navigation->BrowserInitiatedStartAndWaitBeforeUnload();

  // Simulate normal termination of the initiator's renderer process while
  // beforeunload is pending, leaving `primary_rfh` active but non-live.
  static_cast<MockRenderProcessHost*>(primary_rfh->GetProcess())
      ->SimulateRenderProcessExit(base::TERMINATION_STATUS_NORMAL_TERMINATION,
                                  0);
  ASSERT_FALSE(primary_rfh->IsRenderFrameLive());
  ASSERT_TRUE(primary_rfh->IsActive());

  auto* preloading_decider =
      PreloadingDecider::GetOrCreateForCurrentDocument(primary_rfh);
  ASSERT_NE(preloading_decider, nullptr);

  StartNoVarySearchHintPrerender(*preloading_decider, kPrerenderingUrl);
  ASSERT_NE(registry().FindHostByUrlForTesting(kPrerenderingUrl), nullptr);

  // Let beforeunload finish so the pending navigation matches the
  // No-Vary-Search hint and defers waiting for headers.
  main_test_rfh()->SimulateBeforeUnloadCompleted(/*proceed=*/true);

  NavigationRequest* raw_navigation_request =
      contents()->GetPrimaryFrameTree().root()->navigation_request();
  ASSERT_NE(raw_navigation_request, nullptr);
  ASSERT_NO_FATAL_FAILURE(
      WaitForNoVarySearchHintDeferral(raw_navigation_request->GetWeakPtr()));
  navigation.reset();

  ASSERT_NO_FATAL_FAILURE(ShowPendingAlertDialog(*contents(), primary_rfh));

  // Removing the candidate triggers ClosePage synchronously; with asynchronous
  // resumption in OnHostDestroyed, `primary_rfh` remains alive until the posted
  // task runs.
  std::vector<blink::mojom::SpeculationCandidatePtr> empty_candidates;
  preloading_decider->UpdateSpeculationCandidates(
      empty_candidates,
      /*enable_cross_origin_prerender_iframes=*/false);
  EXPECT_EQ(registry().FindHostByUrlForTesting(kPrerenderingUrl), nullptr);
  histogram_tester().ExpectUniqueSample(
      "Prerender.Experimental.WaitingForHeadersFinishedReason.SpeculationRule",
      PrerenderHost::WaitingForHeadersFinishedReason::kHostDestroyed, 1);
  EXPECT_TRUE(primary_rfh_weak);

  // Running the posted resumption task proceeds with fallback navigation and
  // swaps out the old initiator.
  ASSERT_TRUE(base::test::RunUntil([&] { return !primary_rfh_weak; }));
}

// Verifies that cancelling the deferred navigation after OnHostDestroyed posts
// the resumption task (before the posted task runs) is handled safely.
TEST_F(PrerenderHostRegistryTest,
       CancelDeferredNavigationBeforePostedHostDestroyedResumeRuns) {
  ScopedNoVarySearchHintMockTimerTaskRunner mock_timer_task_runner;
  ScopedPendingDialogWebContentsDelegate dialog_delegate(*contents());
  RenderFrameHostImpl* primary_rfh = contents()->GetPrimaryMainFrame();
  ASSERT_NE(primary_rfh, nullptr);
  auto* preloading_decider =
      PreloadingDecider::GetOrCreateForCurrentDocument(primary_rfh);
  ASSERT_NE(preloading_decider, nullptr);

  const GURL kPrerenderingUrl("https://example.com/next?a=1");
  StartNoVarySearchHintPrerender(*preloading_decider, kPrerenderingUrl);
  ASSERT_NE(registry().FindHostByUrlForTesting(kPrerenderingUrl), nullptr);

  const GURL kActivationUrl("https://example.com/next?a=2");
  std::unique_ptr<NavigationSimulatorImpl> navigation =
      CreateActivation(kActivationUrl, *contents());
  navigation->Start();

  ASSERT_NE(navigation->GetNavigationHandle(), nullptr);
  base::WeakPtr<NavigationRequest> navigation_request =
      navigation->GetNavigationHandle()->GetWeakPtr();
  ASSERT_NO_FATAL_FAILURE(WaitForNoVarySearchHintDeferral(navigation_request));

  ASSERT_NO_FATAL_FAILURE(ShowPendingAlertDialog(*contents(), primary_rfh));

  std::vector<blink::mojom::SpeculationCandidatePtr> empty_candidates;
  preloading_decider->UpdateSpeculationCandidates(
      empty_candidates,
      /*enable_cross_origin_prerender_iframes=*/false);

  EXPECT_TRUE(
      navigation_request->IsCommitDeferringConditionDeferredForTesting());

  // Abort the pending navigation before the posted resume closure executes.
  navigation.reset();
  navigation_request.reset();
  contents()->Stop();
  EXPECT_EQ(contents()->GetPrimaryFrameTree().root()->navigation_request(),
            nullptr);

  // Flush the current sequence so the posted resume closure executes as a
  // safe no-op.
  FlushCurrentSequence();
  histogram_tester().ExpectUniqueSample(
      "Prerender.Experimental.WaitingForHeadersFinishedReason.SpeculationRule",
      PrerenderHost::WaitingForHeadersFinishedReason::kHostDestroyed, 1);
}

// Verifies that cancelling the deferred navigation during PrerenderHost
// FrameTree shutdown after OnHostDestroyed has already reset observation is
// handled cleanly.
TEST_F(PrerenderHostRegistryTest,
       CancelDeferredNavigationDuringPrerenderHostShutdown) {
  ScopedNoVarySearchHintMockTimerTaskRunner mock_timer_task_runner;
  ScopedPendingDialogWebContentsDelegate dialog_delegate(*contents());
  RenderFrameHostImpl* primary_rfh = contents()->GetPrimaryMainFrame();
  ASSERT_NE(primary_rfh, nullptr);
  auto* preloading_decider =
      PreloadingDecider::GetOrCreateForCurrentDocument(primary_rfh);
  ASSERT_NE(preloading_decider, nullptr);

  const GURL kPrerenderingUrl("https://example.com/next?a=1");
  StartNoVarySearchHintPrerender(*preloading_decider, kPrerenderingUrl);

  PrerenderHost* prerender_host =
      registry().FindHostByUrlForTesting(kPrerenderingUrl);
  ASSERT_NE(prerender_host, nullptr);
  const FrameTreeNodeId prerender_ftn_id = prerender_host->frame_tree_node_id();

  const GURL kActivationUrl("https://example.com/next?a=2");
  std::unique_ptr<NavigationSimulatorImpl> navigation =
      CreateActivation(kActivationUrl, *contents());
  navigation->Start();

  ASSERT_NE(navigation->GetNavigationHandle(), nullptr);
  ASSERT_NO_FATAL_FAILURE(WaitForNoVarySearchHintDeferral(
      navigation->GetNavigationHandle()->GetWeakPtr()));
  // Release `navigation` before `Stop()` tears down the `NavigationRequest`
  // during `FrameTree::Shutdown()` so `NavigationSimulatorImpl` does not hold
  // a dangling `raw_ptr<NavigationRequest>`.
  navigation.reset();

  class StopPrimaryNavigationOnPrerenderFinishObserver final
      : public WebContentsObserver {
   public:
    StopPrimaryNavigationOnPrerenderFinishObserver(
        WebContents* web_contents,
        const GURL& prerendering_url,
        FrameTreeNodeId prerender_ftn_id)
        : WebContentsObserver(web_contents),
          prerendering_url_(prerendering_url),
          prerender_ftn_id_(prerender_ftn_id) {}

    void DidFinishNavigation(NavigationHandle* handle) override {
      if (handle->GetURL() != prerendering_url_) {
        return;
      }
      // During FrameTree::Shutdown(), the prerender root FrameTreeNode is still
      // registered globally while PrerenderHost's destructor body has already
      // exited.
      EXPECT_NE(FrameTreeNode::GloballyFindByID(prerender_ftn_id_), nullptr);
      stopped_during_shutdown_ = true;
      web_contents()->Stop();
    }

    bool stopped_during_shutdown() const { return stopped_during_shutdown_; }

   private:
    const GURL prerendering_url_;
    const FrameTreeNodeId prerender_ftn_id_;
    bool stopped_during_shutdown_ = false;
  };
  StopPrimaryNavigationOnPrerenderFinishObserver stop_observer(
      contents(), kPrerenderingUrl, prerender_ftn_id);

  ASSERT_NO_FATAL_FAILURE(ShowPendingAlertDialog(*contents(), primary_rfh));

  std::vector<blink::mojom::SpeculationCandidatePtr> empty_candidates;
  preloading_decider->UpdateSpeculationCandidates(
      empty_candidates,
      /*enable_cross_origin_prerender_iframes=*/false);

  EXPECT_TRUE(stop_observer.stopped_during_shutdown());
  EXPECT_EQ(contents()->GetPrimaryFrameTree().root()->navigation_request(),
            nullptr);

  // Flush the current sequence so the posted resume task executes as a safe
  // no-op.
  FlushCurrentSequence();
  histogram_tester().ExpectUniqueSample(
      "Prerender.Experimental.WaitingForHeadersFinishedReason.SpeculationRule",
      PrerenderHost::WaitingForHeadersFinishedReason::kHostDestroyed, 1);
}

// Verifies that when matching No-Vary-Search headers arrive,
// PrerenderNoVarySearchHintCommitDeferringCondition records the match and posts
// navigation resumption asynchronously before advancing through subsequent
// commit deferring conditions.
TEST_F(PrerenderHostRegistryTest,
       ActivateNoVarySearchHintHostWhenHeadersMatch) {
  ScopedNoVarySearchHintMockTimerTaskRunner mock_timer_task_runner;
  RenderFrameHostImpl* primary_rfh = contents()->GetPrimaryMainFrame();
  ASSERT_NE(primary_rfh, nullptr);
  auto* preloading_decider =
      PreloadingDecider::GetOrCreateForCurrentDocument(primary_rfh);
  ASSERT_NE(preloading_decider, nullptr);

  const GURL kPrerenderingUrl("https://example.com/next?a=1");
  StartNoVarySearchHintPrerender(*preloading_decider, kPrerenderingUrl);

  PrerenderHost* prerender_host =
      registry().FindHostByUrlForTesting(kPrerenderingUrl);
  ASSERT_NE(prerender_host, nullptr);
  FrameTreeNode* prerender_ftn =
      FrameTreeNode::From(prerender_host->GetPrerenderedMainFrameHost());
  std::unique_ptr<NavigationSimulatorImpl> prerender_sim =
      NavigationSimulatorImpl::CreateFromPendingInFrame(prerender_ftn);
  prerender_sim->SetAutoAdvance(false);

  const GURL kActivationUrl("https://example.com/next?a=2");
  std::unique_ptr<NavigationSimulatorImpl> activation_nav =
      CreateActivation(kActivationUrl, *contents());
  activation_nav->Start();

  ASSERT_NE(activation_nav->GetNavigationHandle(), nullptr);
  base::WeakPtr<NavigationRequest> activation_request =
      activation_nav->GetNavigationHandle()->GetWeakPtr();
  ASSERT_NO_FATAL_FAILURE(WaitForNoVarySearchHintDeferral(activation_request));

  // Deliver matching No-Vary-Search headers. The finished reason is recorded
  // immediately while resumption is posted asynchronously.
  auto headers = net::HttpResponseHeaders::Builder({1, 1}, "200 OK")
                     .AddHeader("No-Vary-Search", "params=(\"a\")")
                     .Build();
  prerender_sim->SetResponseHeaders(headers);
  prerender_sim->ReadyToCommit();
  histogram_tester().ExpectUniqueSample(
      "Prerender.Experimental.WaitingForHeadersFinishedReason.SpeculationRule",
      PrerenderHost::WaitingForHeadersFinishedReason::
          kNoVarySearchHeaderReceivedAndMatched,
      1);
  ASSERT_NE(activation_request->GetCommitDeferringConditionForTesting(),
            nullptr);
  EXPECT_STREQ(activation_request->GetCommitDeferringConditionForTesting()
                   ->TraceEventName(),
               "PrerenderNoVarySearchHintCommitDeferringCondition");

  FlushCurrentSequence();
  ASSERT_TRUE(activation_request);
  ASSERT_NE(activation_request->GetCommitDeferringConditionForTesting(),
            nullptr);
  EXPECT_STREQ(activation_request->GetCommitDeferringConditionForTesting()
                   ->TraceEventName(),
               "PrerenderCommitDeferringCondition");
  prerender_sim->Commit();
  EXPECT_TRUE(prerender_host->is_ready_for_activation());
  FlushCurrentSequence();
  ASSERT_TRUE(activation_request);
  ASSERT_NE(activation_request->GetCommitDeferringConditionForTesting(),
            nullptr);
  EXPECT_STREQ(activation_request->GetCommitDeferringConditionForTesting()
                   ->TraceEventName(),
               "PrerenderNoVarySearchCommitDeferringCondition");
}

// Verifies that when the block-until-head timer elapses,
// PrerenderNoVarySearchHintCommitDeferringCondition records kTimeoutElapsed and
// resumes navigation synchronously rather than posting a task.
TEST_F(PrerenderHostRegistryTest, TimeoutNoVarySearchHintResumesSynchronously) {
  ScopedNoVarySearchHintMockTimerTaskRunner mock_timer_task_runner;
  RenderFrameHostImpl* primary_rfh = contents()->GetPrimaryMainFrame();
  ASSERT_NE(primary_rfh, nullptr);
  auto* preloading_decider =
      PreloadingDecider::GetOrCreateForCurrentDocument(primary_rfh);
  ASSERT_NE(preloading_decider, nullptr);

  const GURL kPrerenderingUrl("https://example.com/next?a=1");
  StartNoVarySearchHintPrerender(*preloading_decider, kPrerenderingUrl);

  PrerenderHost* prerender_host =
      registry().FindHostByUrlForTesting(kPrerenderingUrl);
  ASSERT_NE(prerender_host, nullptr);
  ASSERT_TRUE(prerender_host->WaitUntilHeadTimeout().is_positive());

  const GURL kActivationUrl("https://example.com/next?a=2");
  std::unique_ptr<NavigationSimulatorImpl> navigation =
      CreateActivation(kActivationUrl, *contents());
  navigation->Start();

  ASSERT_NE(navigation->GetNavigationHandle(), nullptr);
  base::WeakPtr<NavigationRequest> navigation_request =
      navigation->GetNavigationHandle()->GetWeakPtr();
  ASSERT_NO_FATAL_FAILURE(WaitForNoVarySearchHintDeferral(navigation_request));

  // Running only the timer callback task should resume the deferred navigation
  // synchronously without posting an extra resumption task.
  mock_timer_task_runner.task_runner().ProcessNextNTasks(1);
  histogram_tester().ExpectUniqueSample(
      "Prerender.Experimental.WaitingForHeadersFinishedReason.SpeculationRule",
      PrerenderHost::WaitingForHeadersFinishedReason::kTimeoutElapsed, 1);
  ASSERT_TRUE(navigation_request);
  EXPECT_FALSE(
      navigation_request->IsCommitDeferringConditionDeferredForTesting());
  navigation->Commit();
  EXPECT_EQ(contents()->GetPrimaryMainFrame()->GetLastCommittedURL(),
            kActivationUrl);
}

// Verifies that if prerender headers arrive after
// PrerenderNoVarySearchHintCommitDeferringCondition is constructed (e.g. while
// an earlier CommitDeferringCondition is deferring) but before its
// WillCommitNavigation() runs, OnHeadersReceived() does not fire/crash and
// WillCommitNavigation() returns Result::kProceed.
TEST_F(PrerenderHostRegistryTest,
       PrerenderNoVarySearchHintHeadersReceivedBeforeWillCommitNavigation) {
  ScopedNoVarySearchHintMockTimerTaskRunner mock_timer_task_runner;
  RenderFrameHostImpl* primary_rfh = contents()->GetPrimaryMainFrame();
  ASSERT_NE(primary_rfh, nullptr);
  auto* preloading_decider =
      PreloadingDecider::GetOrCreateForCurrentDocument(primary_rfh);
  ASSERT_NE(preloading_decider, nullptr);

  const GURL kPrerenderingUrl("https://example.com/next?a=1");
  StartNoVarySearchHintPrerender(*preloading_decider, kPrerenderingUrl);

  PrerenderHost* prerender_host =
      registry().FindHostByUrlForTesting(kPrerenderingUrl);
  ASSERT_NE(prerender_host, nullptr);
  ASSERT_FALSE(prerender_host->were_headers_received());
  FrameTreeNode* prerender_ftn =
      FrameTreeNode::From(prerender_host->GetPrerenderedMainFrameHost());
  std::unique_ptr<NavigationSimulatorImpl> prerender_sim =
      NavigationSimulatorImpl::CreateFromPendingInFrame(prerender_ftn);
  prerender_sim->SetAutoAdvance(false);

  const GURL kActivationUrl("https://example.com/next?a=2");
  std::unique_ptr<NavigationSimulatorImpl> activation_nav =
      CreateActivation(kActivationUrl, *contents());
  base::OnceClosure resume_earlier_condition;
  {
    MockCommitDeferringConditionInstaller earlier_condition(
        kActivationUrl, CommitDeferringCondition::Result::kDefer,
        CommitDeferringConditionRunner::InsertOrder::kBefore);
    activation_nav->Start();

    earlier_condition.WaitUntilInstalled();
    earlier_condition.condition().WaitUntilInvoked();
    resume_earlier_condition =
        earlier_condition.condition().TakeResumeClosure();
  }

  ASSERT_NE(activation_nav->GetNavigationHandle(), nullptr);
  base::WeakPtr<NavigationRequest> activation_request =
      activation_nav->GetNavigationHandle()->GetWeakPtr();

  // Deliver matching No-Vary-Search headers before
  // PrerenderNoVarySearchHintCommitDeferringCondition::WillCommitNavigation()
  // runs. This must not fire OnHeadersReceived() or crash on CHECK(resume_).
  auto headers = net::HttpResponseHeaders::Builder({1, 1}, "200 OK")
                     .AddHeader("No-Vary-Search", "params=(\"a\")")
                     .Build();
  prerender_sim->SetResponseHeaders(headers);
  prerender_sim->ReadyToCommit();
  EXPECT_TRUE(prerender_host->were_headers_received());
  histogram_tester().ExpectTotalCount(
      "Prerender.Experimental.WaitingForHeadersFinishedReason.SpeculationRule",
      0);

  // Resuming the earlier condition lets
  // PrerenderNoVarySearchHintCommitDeferringCondition::WillCommitNavigation()
  // run; it should return Result::kProceed and advance immediately to
  // PrerenderCommitDeferringCondition.
  std::move(resume_earlier_condition).Run();
  ASSERT_TRUE(activation_request);
  ASSERT_NE(activation_request->GetCommitDeferringConditionForTesting(),
            nullptr);
  EXPECT_STREQ(activation_request->GetCommitDeferringConditionForTesting()
                   ->TraceEventName(),
               "PrerenderCommitDeferringCondition");
  histogram_tester().ExpectTotalCount(
      "Prerender.Experimental.WaitingForHeadersFinishedReason.SpeculationRule",
      0);

  prerender_sim->Commit();
  EXPECT_TRUE(prerender_host->is_ready_for_activation());
  FlushCurrentSequence();
  ASSERT_TRUE(activation_request);
  ASSERT_NE(activation_request->GetCommitDeferringConditionForTesting(),
            nullptr);
  EXPECT_STREQ(activation_request->GetCommitDeferringConditionForTesting()
                   ->TraceEventName(),
               "PrerenderNoVarySearchCommitDeferringCondition");
}

// Verifies that if the PrerenderHost is destroyed after
// PrerenderNoVarySearchHintCommitDeferringCondition is constructed (while an
// earlier CommitDeferringCondition is deferring) but before its
// WillCommitNavigation() runs, OnHostDestroyed() does not fire and
// WillCommitNavigation() returns Result::kProceed.
TEST_F(PrerenderHostRegistryTest,
       PrerenderNoVarySearchHintHostDestroyedBeforeWillCommitNavigation) {
  ScopedNoVarySearchHintMockTimerTaskRunner mock_timer_task_runner;
  RenderFrameHostImpl* primary_rfh = contents()->GetPrimaryMainFrame();
  ASSERT_NE(primary_rfh, nullptr);
  auto* preloading_decider =
      PreloadingDecider::GetOrCreateForCurrentDocument(primary_rfh);
  ASSERT_NE(preloading_decider, nullptr);

  const GURL kPrerenderingUrl("https://example.com/next?a=1");
  StartNoVarySearchHintPrerender(*preloading_decider, kPrerenderingUrl);

  PrerenderHost* prerender_host =
      registry().FindHostByUrlForTesting(kPrerenderingUrl);
  ASSERT_NE(prerender_host, nullptr);
  const PrerenderHostId prerender_host_id = prerender_host->prerender_host_id();
  test::PrerenderHostObserver prerender_host_observer(*contents(),
                                                      kPrerenderingUrl);

  const GURL kActivationUrl("https://example.com/next?a=2");
  std::unique_ptr<NavigationSimulatorImpl> activation_nav =
      CreateActivation(kActivationUrl, *contents());
  base::OnceClosure resume_earlier_condition;
  {
    MockCommitDeferringConditionInstaller earlier_condition(
        kActivationUrl, CommitDeferringCondition::Result::kDefer,
        CommitDeferringConditionRunner::InsertOrder::kBefore);
    activation_nav->Start();

    earlier_condition.WaitUntilInstalled();
    earlier_condition.condition().WaitUntilInvoked();
    resume_earlier_condition =
        earlier_condition.condition().TakeResumeClosure();
  }

  ASSERT_NE(activation_nav->GetNavigationHandle(), nullptr);
  base::WeakPtr<NavigationRequest> activation_request =
      activation_nav->GetNavigationHandle()->GetWeakPtr();

  // Destroy the PrerenderHost before
  // PrerenderNoVarySearchHintCommitDeferringCondition::WillCommitNavigation()
  // runs.
  registry().CancelHost(prerender_host_id, PrerenderFinalStatus::kDestroyed);
  prerender_host_observer.WaitForDestroyed();
  EXPECT_EQ(registry().FindHostByUrlForTesting(kPrerenderingUrl), nullptr);
  histogram_tester().ExpectTotalCount(
      "Prerender.Experimental.WaitingForHeadersFinishedReason.SpeculationRule",
      0);

  // Resuming the earlier condition lets
  // PrerenderNoVarySearchHintCommitDeferringCondition::WillCommitNavigation()
  // return Result::kProceed and fall back to a regular navigation.
  std::move(resume_earlier_condition).Run();
  ASSERT_TRUE(activation_request);
  EXPECT_FALSE(
      activation_request->IsCommitDeferringConditionDeferredForTesting());
  EXPECT_FALSE(prerender_host_observer.was_activated());
  histogram_tester().ExpectTotalCount(
      "Prerender.Experimental.WaitingForHeadersFinishedReason.SpeculationRule",
      0);

  activation_nav->Commit();
  EXPECT_EQ(contents()->GetPrimaryMainFrame()->GetLastCommittedURL(),
            kActivationUrl);
}

// Verifies that normal deferral still works when an earlier
// CommitDeferringCondition finishes before headers arrive:
// PrerenderNoVarySearchHintCommitDeferringCondition::WillCommitNavigation()
// returns Result::kDefer and OnHeadersReceived() resumes once headers arrive.
TEST_F(PrerenderHostRegistryTest,
       PrerenderNoVarySearchHintDefersAndResumesWhenHeadersReceived) {
  ScopedNoVarySearchHintMockTimerTaskRunner mock_timer_task_runner;
  RenderFrameHostImpl* primary_rfh = contents()->GetPrimaryMainFrame();
  ASSERT_NE(primary_rfh, nullptr);
  auto* preloading_decider =
      PreloadingDecider::GetOrCreateForCurrentDocument(primary_rfh);
  ASSERT_NE(preloading_decider, nullptr);

  const GURL kPrerenderingUrl("https://example.com/next?a=1");
  StartNoVarySearchHintPrerender(*preloading_decider, kPrerenderingUrl);

  PrerenderHost* prerender_host =
      registry().FindHostByUrlForTesting(kPrerenderingUrl);
  ASSERT_NE(prerender_host, nullptr);
  FrameTreeNode* prerender_ftn =
      FrameTreeNode::From(prerender_host->GetPrerenderedMainFrameHost());
  std::unique_ptr<NavigationSimulatorImpl> prerender_sim =
      NavigationSimulatorImpl::CreateFromPendingInFrame(prerender_ftn);
  prerender_sim->SetAutoAdvance(false);

  const GURL kActivationUrl("https://example.com/next?a=2");
  std::unique_ptr<NavigationSimulatorImpl> activation_nav =
      CreateActivation(kActivationUrl, *contents());
  base::OnceClosure resume_earlier_condition;
  {
    MockCommitDeferringConditionInstaller earlier_condition(
        kActivationUrl, CommitDeferringCondition::Result::kDefer,
        CommitDeferringConditionRunner::InsertOrder::kBefore);
    activation_nav->Start();

    earlier_condition.WaitUntilInstalled();
    earlier_condition.condition().WaitUntilInvoked();
    resume_earlier_condition =
        earlier_condition.condition().TakeResumeClosure();
  }

  ASSERT_NE(activation_nav->GetNavigationHandle(), nullptr);
  base::WeakPtr<NavigationRequest> activation_request =
      activation_nav->GetNavigationHandle()->GetWeakPtr();

  // Resume the earlier condition before headers arrive.
  // PrerenderNoVarySearchHintCommitDeferringCondition::WillCommitNavigation()
  // should defer and begin observing `prerender_host`.
  std::move(resume_earlier_condition).Run();
  ASSERT_NO_FATAL_FAILURE(WaitForNoVarySearchHintDeferral(activation_request));

  // Deliver matching No-Vary-Search headers afterwards. OnHeadersReceived()
  // should run, record the match, and resume navigation.
  auto headers = net::HttpResponseHeaders::Builder({1, 1}, "200 OK")
                     .AddHeader("No-Vary-Search", "params=(\"a\")")
                     .Build();
  prerender_sim->SetResponseHeaders(headers);
  prerender_sim->ReadyToCommit();
  histogram_tester().ExpectUniqueSample(
      "Prerender.Experimental.WaitingForHeadersFinishedReason.SpeculationRule",
      PrerenderHost::WaitingForHeadersFinishedReason::
          kNoVarySearchHeaderReceivedAndMatched,
      1);

  FlushCurrentSequence();
  ASSERT_TRUE(activation_request);
  ASSERT_NE(activation_request->GetCommitDeferringConditionForTesting(),
            nullptr);
  EXPECT_STREQ(activation_request->GetCommitDeferringConditionForTesting()
                   ->TraceEventName(),
               "PrerenderCommitDeferringCondition");
}

TEST_F(PrerenderHostRegistryTest,
       CreateAndStartHostForNewTabDefersTeardownOnFailure) {
  contents()->WasOccluded();

  std::vector<base::WeakPtr<WebContents>> created_web_contents;
  auto creation_subscription = RegisterWebContentsCreationCallback(
      base::BindLambdaForTesting([&](WebContents* web_contents) {
        created_web_contents.push_back(web_contents->GetWeakPtr());
      }));

  // First new-tab prerender succeeds while the initiator is occluded.
  const GURL kFirstUrl("https://example.com/first");
  const PrerenderHostId first_host_id = registry().CreateAndStartHostForNewTab(
      GeneratePrerenderAttributes(
          kFirstUrl, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()),
      content_preloading_predictor::kSpeculationRules,
      content_preloading_predictor::kSpeculationRules,
      PreloadingConfidence{100});
  ASSERT_TRUE(first_host_id);
  ASSERT_TRUE(registry().HasNewTabHandleByIdForTesting(first_host_id));
  ASSERT_EQ(created_web_contents.size(), 1u);
  EXPECT_TRUE(created_web_contents[0]);

  // Second new-tab prerender fails because the initiator is in the background
  // and already has an active new-tab prerender. Its WebContents is torn down
  // asynchronously rather than inline during CreateAndStartHostForNewTab().
  const GURL kSecondUrl("https://example.com/second");
  const PrerenderHostId second_host_id = registry().CreateAndStartHostForNewTab(
      GeneratePrerenderAttributes(
          kSecondUrl, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()),
      content_preloading_predictor::kSpeculationRules,
      content_preloading_predictor::kSpeculationRules,
      PreloadingConfidence{100});
  EXPECT_FALSE(second_host_id);
  ASSERT_EQ(created_web_contents.size(), 2u);
  EXPECT_TRUE(created_web_contents[1]);

  // Deferred cleanup destroys the unused WebContents on a subsequent task,
  // while leaving the active new-tab prerender intact.
  base::RunLoop flush_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostNonNestableTask(
      FROM_HERE, flush_loop.QuitClosure());
  flush_loop.Run();
  EXPECT_FALSE(created_web_contents[1]);
  EXPECT_TRUE(created_web_contents[0]);
  EXPECT_TRUE(registry().HasNewTabHandleByIdForTesting(first_host_id));
}

TEST_F(PrerenderHostRegistryTest,
       CreateAndStartHostForNewTabDeferredHandleDestroyedWithRegistry) {
  contents()->WasHidden();

  // First new-tab prerender succeeds; second fails and stays owned by the
  // registry until the posted cleanup runs or the registry is destroyed.
  const GURL kFirstUrl("https://example.com/first");
  ASSERT_TRUE(registry().CreateAndStartHostForNewTab(
      GeneratePrerenderAttributes(
          kFirstUrl, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()),
      content_preloading_predictor::kSpeculationRules,
      content_preloading_predictor::kSpeculationRules,
      PreloadingConfidence{100}));

  base::WeakPtr<WebContents> failed_new_tab_wc;
  auto creation_subscription = RegisterWebContentsCreationCallback(
      base::BindLambdaForTesting([&](WebContents* web_contents) {
        failed_new_tab_wc = web_contents->GetWeakPtr();
      }));

  const GURL kSecondUrl("https://example.com/second");
  EXPECT_FALSE(registry().CreateAndStartHostForNewTab(
      GeneratePrerenderAttributes(
          kSecondUrl, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()),
      content_preloading_predictor::kSpeculationRules,
      content_preloading_predictor::kSpeculationRules,
      PreloadingConfidence{100}));
  ASSERT_TRUE(failed_new_tab_wc);

  class RegistryDestroyedObserver final
      : public PrerenderHostRegistry::Observer {
   public:
    RegistryDestroyedObserver(PrerenderHostRegistry* registry,
                              base::WeakPtr<WebContents> failed_web_contents)
        : failed_web_contents_(std::move(failed_web_contents)) {
      observation_.Observe(registry);
    }

    void OnRegistryDestroyed() override {
      registry_destroyed_ = true;
      destroyed_before_notification_ = !failed_web_contents_;
      observation_.Reset();
    }

    bool registry_destroyed() const { return registry_destroyed_; }
    bool destroyed_before_notification() const {
      return destroyed_before_notification_;
    }

   private:
    base::ScopedObservation<PrerenderHostRegistry,
                            PrerenderHostRegistry::Observer>
        observation_{this};
    base::WeakPtr<WebContents> failed_web_contents_;
    bool registry_destroyed_ = false;
    bool destroyed_before_notification_ = false;
  };

  // Destroying the initiator WebContents drains deferred failed handles inside
  // ~PrerenderHostRegistry() before notifying observers or BrowserContext
  // teardown.
  RegistryDestroyedObserver observer(&registry(), failed_new_tab_wc);
  DeleteContents();
  EXPECT_TRUE(observer.registry_destroyed());
  EXPECT_TRUE(observer.destroyed_before_notification());
  EXPECT_FALSE(failed_new_tab_wc);

  // Flush the posted DeleteSoon/cleanup tasks before TearDown resets
  // BrowserContext.
  base::RunLoop flush_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostNonNestableTask(
      FROM_HERE, flush_loop.QuitClosure());
  flush_loop.Run();
}

TEST_F(PrerenderHostRegistryTest,
       CreateAndStartHostForNewTabCoalescesMultipleFailures) {
  contents()->WasOccluded();

  std::vector<base::WeakPtr<WebContents>> created_web_contents;
  auto creation_subscription = RegisterWebContentsCreationCallback(
      base::BindLambdaForTesting([&](WebContents* web_contents) {
        created_web_contents.push_back(web_contents->GetWeakPtr());
      }));

  const GURL kFirstUrl("https://example.com/first");
  const PrerenderHostId first_host_id = registry().CreateAndStartHostForNewTab(
      GeneratePrerenderAttributes(
          kFirstUrl, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()),
      content_preloading_predictor::kSpeculationRules,
      content_preloading_predictor::kSpeculationRules,
      PreloadingConfidence{100});
  ASSERT_TRUE(first_host_id);

  // Two subsequent failures queue into the same deferred cleanup task.
  for (const char* url :
       {"https://example.com/second", "https://example.com/third"}) {
    EXPECT_FALSE(registry().CreateAndStartHostForNewTab(
        GeneratePrerenderAttributes(
            GURL(url), PreloadingTriggerType::kSpeculationRule, "",
            blink::mojom::SpeculationEagerness::kImmediate,
            contents()->GetPrimaryMainFrame()),
        content_preloading_predictor::kSpeculationRules,
        content_preloading_predictor::kSpeculationRules,
        PreloadingConfidence{100}));
  }
  ASSERT_EQ(created_web_contents.size(), 3u);
  EXPECT_TRUE(created_web_contents[0]);
  EXPECT_TRUE(created_web_contents[1]);
  EXPECT_TRUE(created_web_contents[2]);

  base::RunLoop flush_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostNonNestableTask(
      FROM_HERE, flush_loop.QuitClosure());
  flush_loop.Run();
  EXPECT_TRUE(created_web_contents[0]);
  EXPECT_FALSE(created_web_contents[1]);
  EXPECT_FALSE(created_web_contents[2]);
  EXPECT_TRUE(registry().HasNewTabHandleByIdForTesting(first_host_id));
}

TEST_F(PrerenderHostRegistryTest,
       CreateAndStartHostForNewTabDeferredCleanupDestroysInitiator) {
  contents()->WasOccluded();

  std::vector<base::WeakPtr<WebContents>> created_web_contents;
  auto creation_subscription = RegisterWebContentsCreationCallback(
      base::BindLambdaForTesting([&](WebContents* web_contents) {
        created_web_contents.push_back(web_contents->GetWeakPtr());
      }));

  const GURL kFirstUrl("https://example.com/first");
  ASSERT_TRUE(registry().CreateAndStartHostForNewTab(
      GeneratePrerenderAttributes(
          kFirstUrl, PreloadingTriggerType::kSpeculationRule, "",
          blink::mojom::SpeculationEagerness::kImmediate,
          contents()->GetPrimaryMainFrame()),
      content_preloading_predictor::kSpeculationRules,
      content_preloading_predictor::kSpeculationRules,
      PreloadingConfidence{100}));

  for (const char* url :
       {"https://example.com/second", "https://example.com/third"}) {
    EXPECT_FALSE(registry().CreateAndStartHostForNewTab(
        GeneratePrerenderAttributes(
            GURL(url), PreloadingTriggerType::kSpeculationRule, "",
            blink::mojom::SpeculationEagerness::kImmediate,
            contents()->GetPrimaryMainFrame()),
        content_preloading_predictor::kSpeculationRules,
        content_preloading_predictor::kSpeculationRules,
        PreloadingConfidence{100}));
  }
  ASSERT_EQ(created_web_contents.size(), 3u);
  ASSERT_TRUE(created_web_contents[1]);
  ASSERT_TRUE(created_web_contents[2]);

  class DeleteInitiatorOnDestroy final
      : public PrerenderHostRegistry::Observer {
   public:
    DeleteInitiatorOnDestroy(PrerenderHostRegistry* registry,
                             base::RepeatingClosure on_destroyed)
        : on_destroyed_(std::move(on_destroyed)) {
      observation_.Observe(registry);
    }

    void OnRegistryDestroyed() override {
      observation_.Reset();
      on_destroyed_.Run();
    }

   private:
    base::ScopedObservation<PrerenderHostRegistry,
                            PrerenderHostRegistry::Observer>
        observation_{this};
    base::RepeatingClosure on_destroyed_;
  };

  bool initiator_deleted = false;
  auto delete_initiator = base::BindLambdaForTesting([&]() {
    if (!initiator_deleted) {
      initiator_deleted = true;
      DeleteContents();
    }
  });
  DeleteInitiatorOnDestroy observer1(
      static_cast<WebContentsImpl*>(created_web_contents[1].get())
          ->GetPrerenderHostRegistry(),
      delete_initiator);
  DeleteInitiatorOnDestroy observer2(
      static_cast<WebContentsImpl*>(created_web_contents[2].get())
          ->GetPrerenderHostRegistry(),
      delete_initiator);

  // Destroying the first deferred WebContents tears down the initiator
  // WebContents; ~PrerenderHostRegistry() cleans up the remaining deferred
  // handle while the outer cleanup loop exits safely.
  base::RunLoop cleanup_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostNonNestableTask(
      FROM_HERE, cleanup_loop.QuitClosure());
  cleanup_loop.Run();

  EXPECT_TRUE(initiator_deleted);
  EXPECT_FALSE(contents());
  EXPECT_FALSE(created_web_contents[1]);
  EXPECT_FALSE(created_web_contents[2]);

  // Flush the DeleteSoon task posted by CancelAllHosts() during
  // DeleteContents() before TearDown resets BrowserContext.
  base::RunLoop flush_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostNonNestableTask(
      FROM_HERE, flush_loop.QuitClosure());
  flush_loop.Run();
  EXPECT_FALSE(created_web_contents[0]);
}

TEST_F(PrerenderHostRegistryTest,
       BackNavigationLikelyDoesNotEvictIneligibleBfcacheEntry) {
  if (!BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP() << "Requires BackForwardCache to be enabled.";
  }

  RenderFrameHostImpl* page_a = contents()->GetPrimaryMainFrame();
  base::WeakPtr<RenderFrameHostImpl> weak_page_a = page_a->GetWeakPtr();

  // Navigate cross-site so `page_a` enters the BackForwardCache.
  NavigationSimulator::NavigateAndCommitFromBrowser(
      contents(), GURL("https://other.example/"));
  ASSERT_TRUE(weak_page_a);
  ASSERT_TRUE(weak_page_a->IsInBackForwardCache());
  ASSERT_FALSE(weak_page_a->is_evicted_from_back_forward_cache());

  // Positive case: while `page_a` is eligible for restoration,
  // BackNavigationLikely recognizes the BFCache entry without starting an HTTP
  // cache query or evicting the entry.
  {
    base::HistogramTester histogram_tester;
    registry().BackNavigationLikely(
        content_preloading_predictor::kMouseBackButton);
    histogram_tester.ExpectUniqueSample(
        "Preloading.PrerenderBackNavigationEligibility.MouseBackButton",
        PrerenderBackNavigationEligibility::kBfcacheEntryExists, 1);
    EXPECT_FALSE(registry().HasOngoingHttpCacheQueryForTesting());
    ASSERT_TRUE(weak_page_a);
    EXPECT_FALSE(weak_page_a->is_evicted_from_back_forward_cache());
  }

  // Start a back navigation restoring `page_a` from BFCache, then discard
  // non-committed controller entries so `GetIndexForGoBack()` points to
  // `page_a` again while the BFCache restore NavigationRequest remains active.
  auto back_navigation = NavigationSimulator::CreateHistoryNavigation(
      -1, contents(), /*is_renderer_initiated=*/false);
  back_navigation->Start();

  FrameTreeNode* root = contents()->GetPrimaryFrameTree().root();
  NavigationRequest* in_flight_request = root->navigation_request();
  ASSERT_TRUE(in_flight_request);
  ASSERT_EQ(in_flight_request->GetRenderFrameHostRestoredFromBackForwardCache(),
            weak_page_a.get());

  contents()->GetController().DiscardNonCommittedEntries();
  ASSERT_FALSE(contents()->GetController().GetPendingEntry());
  ASSERT_EQ(root->navigation_request(), in_flight_request);

  // Record a sticky disabling feature without triggering immediate eviction so
  // the entry is no longer eligible for restoration.
  weak_page_a->RecordBackForwardCacheDisablingReason(
      blink::scheduler::WebSchedulerTrackedFeature::kDummy);
  ASSERT_FALSE(weak_page_a->is_evicted_from_back_forward_cache());

  // Calling BackNavigationLikely must not evict `page_a` or cancel the
  // in-flight BFCache restore NavigationRequest, and must not classify the
  // ineligible entry as restorable.
  {
    base::HistogramTester histogram_tester;
    registry().BackNavigationLikely(
        content_preloading_predictor::kMouseBackButton);
    histogram_tester.ExpectBucketCount(
        "Preloading.PrerenderBackNavigationEligibility.MouseBackButton",
        PrerenderBackNavigationEligibility::kBfcacheEntryExists, 0);
    EXPECT_TRUE(registry().HasOngoingHttpCacheQueryForTesting());
  }

  ASSERT_TRUE(weak_page_a);
  EXPECT_FALSE(weak_page_a->is_evicted_from_back_forward_cache());
  EXPECT_EQ(root->navigation_request(), in_flight_request);
}

}  // namespace
}  // namespace content
