// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/preloading/prerenderer_impl.h"

#include <array>
#include <memory>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/to_string.h"
#include "base/test/scoped_feature_list.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "content/browser/preloading/preloading.h"
#include "content/browser/preloading/preloading_confidence.h"
#include "content/browser/preloading/prerender/prerender_features.h"
#include "content/browser/preloading/prerender/prerender_host_registry.h"
#include "content/public/browser/guest_page_holder.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_browser_client.h"
#include "content/public/test/test_renderer_host.h"
#include "content/test/test_web_contents.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"

namespace content {
namespace {

class PrerendererTest : public RenderViewHostTestHarness {
 public:
  PrerendererTest()
      : scoped_variations_ids_provider_(
            variations::test::ScopedVariationsIdsProvider(
                variations::VariationsIdsProvider::Mode::kUseSignedInState)) {}

  void SetUp() override {
    RenderViewHostTestHarness::SetUp();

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

    browser_context_ = std::make_unique<TestBrowserContext>();
    web_contents_ = TestWebContents::Create(
        browser_context_.get(),
        SiteInstanceImpl::Create(browser_context_.get()));
    web_contents_delegate_ =
        std::make_unique<test::ScopedPrerenderWebContentsDelegate>(
            *web_contents_);
    web_contents_->NavigateAndCommit(GURL("https://example.com"));
  }

  void TearDown() override {
    web_contents_.reset();
    browser_context_.reset();
    RenderViewHostTestHarness::TearDown();
  }

  RenderFrameHostImpl* GetRenderFrameHost() {
    return web_contents_->GetPrimaryMainFrame();
  }

  GURL GetSameOriginUrl(const std::string& path) {
    return GURL("https://example.com" + path);
  }

  GURL GetCrossSiteUrl(const std::string& path) {
    return GURL("https://example2.com" + path);
  }

  PrerenderHostRegistry* GetPrerenderHostRegistry() const {
    return web_contents_->GetPrerenderHostRegistry();
  }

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

  blink::mojom::SpeculationCandidatePtr CreatePrerenderCandidateWithEagerness(
      const GURL& url,
      blink::mojom::SpeculationEagerness eagerness) {
    blink::mojom::SpeculationCandidatePtr candidate =
        CreatePrerenderCandidate(url);
    candidate->eagerness = eagerness;
    return candidate;
  }

 private:
  test::ScopedPrerenderFeatureList prerender_feature_list_;
  base::test::ScopedFeatureList scoped_feature_list_prerender2_fallback_;
  std::unique_ptr<TestBrowserContext> browser_context_;
  std::unique_ptr<TestWebContents> web_contents_;
  std::unique_ptr<test::ScopedPrerenderWebContentsDelegate>
      web_contents_delegate_;
  // Prevent `DCHECK(g_instance)` failure in
  // `VariationsIdsProvider::GetInstance()` via
  // `PrefetchContainer::MakeInitialResourceRequest()`.
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_;
};

// Tests that Prerenderer starts prerendering when it receives prerender
// speculation candidates.
TEST_F(PrerendererTest, StartPrerender) {
  PrerenderHostRegistry* registry = GetPrerenderHostRegistry();
  PrerendererImpl prerenderer(*GetRenderFrameHost());

  const GURL kPrerenderingUrl = GetSameOriginUrl("/empty.html");
  std::vector<blink::mojom::SpeculationCandidatePtr> candidates;
  candidates.push_back(CreatePrerenderCandidate(kPrerenderingUrl));

  prerenderer.ProcessCandidatesForPrerender(std::move(candidates));
  EXPECT_TRUE(registry->FindHostByUrlForTesting(kPrerenderingUrl));
}

// Tests that Prerenderer should not start prerendering when
// kLCPTimingPredictorPrerender2 is enabled and until OnLCPPredicted is called.
TEST_F(PrerendererTest, LCPTimingPredictorPrerender2) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      blink::features::kLCPTimingPredictorPrerender2);

  PrerenderHostRegistry* registry = GetPrerenderHostRegistry();
  PrerendererImpl prerenderer(*GetRenderFrameHost());

  const GURL kPrerenderingUrl = GetSameOriginUrl("/empty.html");
  std::vector<blink::mojom::SpeculationCandidatePtr> candidates;
  candidates.push_back(CreatePrerenderCandidate(kPrerenderingUrl));

  prerenderer.ProcessCandidatesForPrerender(std::move(candidates));
  EXPECT_FALSE(registry->FindHostByUrlForTesting(kPrerenderingUrl));

  prerenderer.OnLCPPredicted();
  EXPECT_TRUE(registry->FindHostByUrlForTesting(kPrerenderingUrl));
}

// Tests that Prerenderer will skip a cross-site candidate even if it is the
// first prerender candidate in the candidate list.
TEST_F(PrerendererTest, ProcessFirstSameOriginPrerenderCandidate) {
  PrerenderHostRegistry* registry = GetPrerenderHostRegistry();
  PrerendererImpl prerenderer(*GetRenderFrameHost());

  const GURL kFirstPrerenderingUrlCrossSite = GetCrossSiteUrl("/title.html");
  const GURL kSecondPrerenderingUrlSameOrigin =
      GetSameOriginUrl("/title1.html");
  std::vector<blink::mojom::SpeculationCandidatePtr> candidates;
  candidates.push_back(
      CreatePrerenderCandidate(kFirstPrerenderingUrlCrossSite));
  candidates.push_back(
      CreatePrerenderCandidate(kSecondPrerenderingUrlSameOrigin));

  prerenderer.ProcessCandidatesForPrerender(std::move(candidates));

  // The first prerender candidate is a cross-site one, so Prerenderer should
  // not prerender it.
  EXPECT_FALSE(
      registry->FindHostByUrlForTesting(kFirstPrerenderingUrlCrossSite));
  // The second element in this list is the first same-origin prerender
  // candidate, so Prerenderer should prerender this candidate.
  EXPECT_TRUE(
      registry->FindHostByUrlForTesting(kSecondPrerenderingUrlSameOrigin));
}

class PrerenderHostRegistryObserver : public PrerenderHostRegistry::Observer {
 public:
  explicit PrerenderHostRegistryObserver(
      PrerenderHostRegistry* prerender_host_registry) {
    observation_.Observe(prerender_host_registry);
  }

  void OnTrigger(const GURL& url) override { trigger_sequence_.push_back(url); }

  void OnRegistryDestroyed() override { observation_.Reset(); }

  const std::vector<GURL>& GetTriggerSequence() { return trigger_sequence_; }

 private:
  base::ScopedObservation<PrerenderHostRegistry,
                          PrerenderHostRegistry::Observer>
      observation_{this};

  std::vector<GURL> trigger_sequence_;
};

// Test that ProcessCandidatesForPrerender will trigger candidates in the same
// order as the input of the candidate list (crbug.com/1505301).
TEST_F(PrerendererTest, TriggerPrerenderWithInsertionOrder) {
  PrerenderHostRegistry* registry = GetPrerenderHostRegistry();
  PrerenderHostRegistryObserver observer{registry};
  PrerendererImpl prerenderer(*GetRenderFrameHost());

  std::vector<GURL> urls = {
      GetSameOriginUrl("/empty.html?a"),
      GetSameOriginUrl("/empty.html?c"),
      GetSameOriginUrl("/empty.html?b"),
  };

  std::vector<blink::mojom::SpeculationCandidatePtr> candidates;
  for (const auto& url : urls) {
    candidates.push_back(CreatePrerenderCandidate(url));
  }

  prerenderer.ProcessCandidatesForPrerender(std::move(candidates));

  for (const auto& url : urls) {
    ASSERT_TRUE(registry->FindHostByUrlForTesting(url));
  }
  EXPECT_EQ(observer.GetTriggerSequence(), urls);
}

// Tests that Prerenderer will remove the rendered host, if the url is removed
// from candidates list.
TEST_F(PrerendererTest, RemoveRendererHostAfterCandidateRemoved) {
  PrerenderHostRegistry* registry = GetPrerenderHostRegistry();
  PrerendererImpl prerenderer(*GetRenderFrameHost());

  const auto urls = std::to_array<GURL>(
      {GetSameOriginUrl("/title1.html"), GetSameOriginUrl("/title2.html")});
  std::vector<blink::mojom::SpeculationCandidatePtr> candidates;
  for (const auto& url : urls) {
    candidates.push_back(CreatePrerenderCandidate(url));
  }
  prerenderer.ProcessCandidatesForPrerender(std::move(candidates));
  EXPECT_TRUE(registry->FindHostByUrlForTesting(urls[0]));
  EXPECT_TRUE(registry->FindHostByUrlForTesting(urls[1]));

  std::vector<blink::mojom::SpeculationCandidatePtr> new_candidates;
  new_candidates.push_back(CreatePrerenderCandidate(urls[1]));
  prerenderer.ProcessCandidatesForPrerender(std::move(new_candidates));
  EXPECT_FALSE(registry->FindHostByUrlForTesting(urls[0]));
  EXPECT_TRUE(registry->FindHostByUrlForTesting(urls[1]));

  prerenderer.ProcessCandidatesForPrerender(
      std::vector<blink::mojom::SpeculationCandidatePtr>{});
  EXPECT_FALSE(registry->FindHostByUrlForTesting(urls[0]));
  EXPECT_FALSE(registry->FindHostByUrlForTesting(urls[1]));
}

// Tests that Prerenderer will remove the host if the host is canceled with
// non-immediate limit, and the canceled host can be reprocessed.
TEST_F(PrerendererTest, RemoveRendererHostAfterNonImmediateLimitCancel) {
  PrerenderHostRegistry* registry = GetPrerenderHostRegistry();
  PrerendererImpl prerenderer(*GetRenderFrameHost());

  std::vector<GURL> urls;

  // Prerender as many times as limit + 1. All prerenders should be started
  // once.
  for (int i = 0;
       i < PrerenderHostRegistry::
                   kMaxRunningSpeculationRulesNonImmediatePrerenders +
               1;
       i++) {
    const GURL url = GetSameOriginUrl("/empty.html?" + base::ToString(i));
    urls.push_back(url);
    blink::mojom::SpeculationCandidatePtr candidate =
        CreatePrerenderCandidateWithEagerness(
            url, blink::mojom::SpeculationEagerness::kConservative);
    prerenderer.MaybePrerender(std::move(candidate),
                               preloading_predictor::kUnspecified,
                               PreloadingConfidence{100});

    EXPECT_TRUE(registry->FindHostByUrlForTesting(url));
  }

  for (int i = 0;
       i < PrerenderHostRegistry::
                   kMaxRunningSpeculationRulesNonImmediatePrerenders +
               1;
       i++) {
    if (i == 0) {
      // The first (= oldest) prerender should be removed since the (limit +
      // 1)-th prerender was started.
      EXPECT_FALSE(registry->FindHostByUrlForTesting(urls[i]));
    } else {
      EXPECT_TRUE(registry->FindHostByUrlForTesting(urls[i]));
    }
  }

  // Retrigger canceled host. It should be started and instead the second oldest
  // prerender should be canceled.
  blink::mojom::SpeculationCandidatePtr candidate =
      CreatePrerenderCandidateWithEagerness(
          urls[0], blink::mojom::SpeculationEagerness::kConservative);
  prerenderer.MaybePrerender(std::move(candidate),
                             preloading_predictor::kUnspecified,
                             PreloadingConfidence{100});
  for (int i = 0;
       i < PrerenderHostRegistry::
                   kMaxRunningSpeculationRulesNonImmediatePrerenders +
               1;
       i++) {
    if (i == 1) {
      EXPECT_FALSE(registry->FindHostByUrlForTesting(urls[i]));
    } else {
      EXPECT_TRUE(registry->FindHostByUrlForTesting(urls[i]));
    }
  }
}

// Tests that it is possible to start a prerender using MaybePrerender and
// ShouldWaitForPrerenderResult methods.
TEST_F(PrerendererTest, MaybePrerenderAndShouldWaitForPrerenderResult) {
  PrerenderHostRegistry* registry = GetPrerenderHostRegistry();
  PrerendererImpl prerenderer(*GetRenderFrameHost());

  const GURL kUrlToCancel = GetSameOriginUrl("/to_cancel.html");
  std::vector<blink::mojom::SpeculationCandidatePtr> candidateToCancel;
  candidateToCancel.push_back(CreatePrerenderCandidate(kUrlToCancel));

  // Candidate is not processed yet. So, it should return false.
  EXPECT_FALSE(prerenderer.ShouldWaitForPrerenderResult(kUrlToCancel));
  // Process the candidate.
  prerenderer.ProcessCandidatesForPrerender(std::move(candidateToCancel));
  EXPECT_TRUE(prerenderer.ShouldWaitForPrerenderResult(kUrlToCancel));
  // Cancel the prerender
  prerenderer.ProcessCandidatesForPrerender(
      std::vector<blink::mojom::SpeculationCandidatePtr>{});
  EXPECT_FALSE(prerenderer.ShouldWaitForPrerenderResult(kUrlToCancel));

  const GURL kPrerenderingUrl = GetSameOriginUrl("/empty.html");
  const auto candidate = CreatePrerenderCandidate(kPrerenderingUrl);

  // Candidate is not processed yet. So, it should return false.
  EXPECT_FALSE(prerenderer.ShouldWaitForPrerenderResult(kPrerenderingUrl));
  // MaybePrerender the candidate and check if ShouldWaitForPrerenderResult
  // returns true.
  EXPECT_TRUE(prerenderer.MaybePrerender(
      candidate, content_preloading_predictor::kSpeculationRules,
      PreloadingConfidence{100}));
  EXPECT_TRUE(prerenderer.ShouldWaitForPrerenderResult(kPrerenderingUrl));
  EXPECT_TRUE(registry->FindHostByUrlForTesting(kPrerenderingUrl));
}

// Tests that PrerendererImpl::MaybePrerender ignores preloading attempts when
// the associated frame is no longer active (e.g., in back/forward cache).
TEST_F(PrerendererTest, MaybePrerenderIgnoredWhenInactive) {
  PrerenderHostRegistry* registry = GetPrerenderHostRegistry();
  PrerendererImpl prerenderer(*GetRenderFrameHost());

  GetRenderFrameHost()->SetLifecycleState(
      RenderFrameHostLifecycleStateImpl::kInBackForwardCache);
  EXPECT_FALSE(GetRenderFrameHost()->IsActive());

  const GURL kPrerenderingUrl = GetSameOriginUrl("/empty.html");
  const auto candidate = CreatePrerenderCandidate(kPrerenderingUrl);

  EXPECT_FALSE(prerenderer.MaybePrerender(
      candidate, content_preloading_predictor::kSpeculationRules,
      PreloadingConfidence{100}));
  EXPECT_FALSE(prerenderer.ShouldWaitForPrerenderResult(kPrerenderingUrl));
  EXPECT_FALSE(registry->FindHostByUrlForTesting(kPrerenderingUrl));
}

// Tests that `PrerendererImpl::MaybePrerender()` ignores preloading attempts
// from an active subframe.
TEST_F(PrerendererTest, IgnoredForSubframe) {
  PrerenderHostRegistry* registry = GetPrerenderHostRegistry();
  auto subframe_nav = NavigationSimulator::CreateRendererInitiated(
      GetSameOriginUrl("/subframe"),
      RenderFrameHostTester::For(GetRenderFrameHost())->AppendChild("sub"));
  subframe_nav->Commit();
  RenderFrameHost* subframe_rfh = subframe_nav->GetFinalRenderFrameHost();
  ASSERT_TRUE(subframe_rfh->IsActive());
  ASSERT_FALSE(subframe_rfh->IsNestedWithinFencedFrame());
  ASSERT_FALSE(subframe_rfh->IsInPrimaryMainFrame());

  PrerendererImpl prerenderer(*subframe_rfh);
  const GURL kPrerenderingUrl = GetSameOriginUrl("/empty.html");
  const auto candidate = CreatePrerenderCandidate(kPrerenderingUrl);

  EXPECT_FALSE(prerenderer.MaybePrerender(
      candidate, content_preloading_predictor::kSpeculationRules,
      PreloadingConfidence{100}));
  EXPECT_FALSE(prerenderer.ShouldWaitForPrerenderResult(kPrerenderingUrl));
  EXPECT_FALSE(registry->FindHostByUrlForTesting(kPrerenderingUrl));
  EXPECT_EQ(RenderFrameHostTester::For(subframe_rfh)->GetConsoleMessages(),
            std::vector<std::string>{
                "The SpeculationRules API only supports prerendering from a "
                "primary main frame."});
}

class StubGuestPageHolderDelegate : public GuestPageHolder::Delegate {
 public:
  StubGuestPageHolderDelegate() = default;
  ~StubGuestPageHolderDelegate() override = default;

  base::WeakPtr<GuestPageHolder::Delegate> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

  void GuestDidStopLoading() override {}
  bool GuestHandleContextMenu(RenderFrameHost& render_frame_host,
                              const ContextMenuParams& params) override {
    return false;
  }
  JavaScriptDialogManager* GuestGetJavascriptDialogManager() override {
    return nullptr;
  }
  void GuestOverrideRendererPreferences(
      blink::RendererPreferences& preferences) override {}
  void GuestDocumentOnLoadCompleted() override {}
  void GuestDidChangeLoadProgress(double progress) override {}
  void GuestMainFrameProcessGone(base::TerminationStatus status) override {}
  void GuestResizeDueToAutoResize(const gfx::Size& new_size) override {}
  void GuestUpdateWindowPreferredSize(const gfx::Size& pref_size) override {}
  RenderFrameHost* GetProspectiveOuterDocument() override { return nullptr; }
  GuestPageHolder* GuestCreateNewWindow(
      ui::mojom::WindowOpenDisposition disposition,
      const GURL& url,
      const std::string& main_frame_name,
      RenderFrameHost* opener,
      scoped_refptr<SiteInstance> site_instance) override {
    return nullptr;
  }
  void GuestOpenURL(const OpenURLParams& params,
                    base::OnceCallback<void(NavigationHandle&)>
                        navigation_handle_callback) override {}
  void GuestClose() override {}
  void GuestRequestMediaAccessPermission(
      const MediaStreamRequest& request,
      MediaResponseCallback callback) override {}
  bool GuestCheckMediaAccessPermission(
      RenderFrameHost* render_frame_host,
      const url::Origin& security_origin,
      blink::mojom::MediaStreamType type) override {
    return false;
  }
  bool GuestShouldAllowRendererInitiatedCrossProcessNavigation(
      bool is_outermost_main_frame_navigation) override {
    return true;
  }

 private:
  base::WeakPtrFactory<StubGuestPageHolderDelegate> weak_factory_{this};
};

// Tests that `PrerendererImpl::MaybePrerender()` ignores preloading attempts
// from an active non-primary main frame (an MPArch guest view main frame).
TEST_F(PrerendererTest, IgnoredForGuestMainFrame) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kGuestViewMPArch);

  PrerenderHostRegistry* registry = GetPrerenderHostRegistry();
  WebContents* wc = WebContents::FromRenderFrameHost(GetRenderFrameHost());
  StubGuestPageHolderDelegate guest_delegate;
  std::unique_ptr<GuestPageHolder> guest_page = GuestPageHolder::Create(
      wc,
      SiteInstance::CreateForURL(wc->GetBrowserContext(),
                                 GetSameOriginUrl("/guest")),
      guest_delegate.GetWeakPtr());
  // Hide the owning `WebContents` while committing the guest navigation so
  // `UpdateViewVisibilityAfterCommit()` does not hit its ChildFrame view CHECK.
  // `TestRenderViewHost` constructs `TestRenderWidgetHostView` rather than
  // `TestRenderWidgetHostViewChildFrame` for guest `FrameTree`s.
  wc->WasHidden();
  auto guest_nav = NavigationSimulator::CreateRendererInitiated(
      GetSameOriginUrl("/guest"), guest_page->GetGuestMainFrame());
  guest_nav->Commit();
  wc->WasShown();

  RenderFrameHost* guest_rfh = guest_page->GetGuestMainFrame();
  ASSERT_NE(guest_rfh, nullptr);
  ASSERT_TRUE(guest_rfh->IsActive());
  ASSERT_EQ(guest_rfh->GetParent(), nullptr);
  ASSERT_FALSE(guest_rfh->IsNestedWithinFencedFrame());
  ASSERT_FALSE(guest_rfh->IsInPrimaryMainFrame());

  PrerendererImpl prerenderer(*guest_rfh);
  const GURL kPrerenderingUrl = GetSameOriginUrl("/empty.html");
  const auto candidate = CreatePrerenderCandidate(kPrerenderingUrl);

  EXPECT_FALSE(prerenderer.MaybePrerender(
      candidate, content_preloading_predictor::kSpeculationRules,
      PreloadingConfidence{100}));
  EXPECT_FALSE(prerenderer.ShouldWaitForPrerenderResult(kPrerenderingUrl));
  EXPECT_FALSE(registry->FindHostByUrlForTesting(kPrerenderingUrl));
  EXPECT_EQ(RenderFrameHostTester::For(guest_rfh)->GetConsoleMessages(),
            std::vector<std::string>{
                "The SpeculationRules API only supports prerendering from a "
                "primary main frame."});
}

}  // namespace
}  // namespace content
