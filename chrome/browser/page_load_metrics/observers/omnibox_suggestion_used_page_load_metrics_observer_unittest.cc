// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/page_load_metrics/observers/omnibox_suggestion_used_page_load_metrics_observer.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/page_load_metrics/browser/observers/page_load_metrics_observer_tester.h"
#include "components/page_load_metrics/browser/page_load_tracker.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/webui_config.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/scoped_web_ui_controller_factory_registration.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "net/base/net_errors.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#else
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/common/url_constants.h"
#include "chrome/test/base/search_test_utils.h"
#include "chrome/test/base/testing_profile.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/browser/security_principal.h"
#endif

namespace {

class OmniboxSuggestionUsedMetricsObserverTest
    : public ChromeRenderViewHostTestHarness {
 public:
  OmniboxSuggestionUsedMetricsObserverTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        content::GetDefaultEnabledBackForwardCacheFeaturesForTesting();
#if BUILDFLAG(IS_ANDROID)
    enabled_features.push_back({chrome::android::kUseWebUiNtpAndroid, {}});
#endif
    scoped_feature_list_.InitWithFeaturesAndParameters(
        enabled_features,
        content::GetDefaultDisabledBackForwardCacheFeaturesForTesting());
  }

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    InitializeObserverTester();
  }

  page_load_metrics::PageLoadMetricsObserverTester* tester() {
    return tester_.get();
  }

 protected:
  void RegisterObservers(page_load_metrics::PageLoadTracker* tracker) {
    tracker->AddObserver(
        std::make_unique<OmniboxSuggestionUsedMetricsObserver>());
  }

  std::unique_ptr<content::NavigationSimulator> CreateOmniboxNavigation(
      const GURL& url,
      ui::PageTransition core_transition) {
    auto sim = content::NavigationSimulator::CreateBrowserInitiated(
        url, web_contents());
    sim->SetTransition(ui::PageTransitionFromInt(
        core_transition | ui::PAGE_TRANSITION_FROM_ADDRESS_BAR));
    return sim;
  }

  std::unique_ptr<content::NavigationSimulator> StartOmniboxNavigation(
      const GURL& url,
      ui::PageTransition core_transition) {
    auto sim = CreateOmniboxNavigation(url, core_transition);
    sim->Start();
    return sim;
  }

  void SimulateOmniboxNavigationAndCommit(const GURL& url,
                                          ui::PageTransition core_transition) {
    CreateOmniboxNavigation(url, core_transition)->Commit();
  }

  // Replaces the harness `WebContents` using `context` and `site_instance`,
  // destroying the previous `WebContents` before `tester_` so
  // `MetricsWebContentsObserver`'s embedder interface never holds a dangling
  // pointer to `tester_`.
  void ResetWebContents(content::BrowserContext& context,
                        scoped_refptr<content::SiteInstance> site_instance) {
    DeleteContents();
    tester_.reset();
    SetContents(content::WebContentsTester::CreateTestWebContents(
        &context, std::move(site_instance)));
    InitializeObserverTester();
  }

 private:
  void InitializeObserverTester() {
    tester_ =
        std::make_unique<page_load_metrics::PageLoadMetricsObserverTester>(
            web_contents(), this,
            base::BindRepeating(
                &OmniboxSuggestionUsedMetricsObserverTest::RegisterObservers,
                base::Unretained(this)));
    web_contents()->WasShown();
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<page_load_metrics::PageLoadMetricsObserverTester> tester_;
};

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       OutgoingPageDisposal_InitialEmptyDocument) {
  SimulateOmniboxNavigationAndCommit(
      GURL("https://www.google.com/search?q=test"),
      ui::PAGE_TRANSITION_GENERATED);

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::kSearchOutgoingPageDisposal,
      OmniboxSuggestionUsedMetricsObserver::OutgoingPageDisposal::
          kPreviousDocumentWasInitialOrEmpty,
      1);
  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::kSearchGoogleOutgoingPageDisposal,
      OmniboxSuggestionUsedMetricsObserver::OutgoingPageDisposal::
          kPreviousDocumentWasInitialOrEmpty,
      1);
  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::kURLOutgoingPageDisposal, 0);
  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchCrossProcessUnloadEligibility,
      0);
  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      0);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       OutgoingPageDisposal_AboutBlankDocument) {
  NavigateAndCommit(GURL("about:blank"));

  SimulateOmniboxNavigationAndCommit(
      GURL("https://www.google.com/search?q=test"),
      ui::PAGE_TRANSITION_GENERATED);

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::kSearchOutgoingPageDisposal,
      OmniboxSuggestionUsedMetricsObserver::OutgoingPageDisposal::
          kPreviousDocumentWasInitialOrEmpty,
      1);
  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::kSearchGoogleOutgoingPageDisposal,
      OmniboxSuggestionUsedMetricsObserver::OutgoingPageDisposal::
          kPreviousDocumentWasInitialOrEmpty,
      1);
  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::kURLOutgoingPageDisposal, 0);
  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchCrossProcessUnloadEligibility,
      0);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       OutgoingPageDisposal_StoredInBackForwardCache) {
  NavigateAndCommit(GURL("https://example.com"));

  SimulateOmniboxNavigationAndCommit(
      GURL("https://www.google.com/search?q=test"),
      ui::PAGE_TRANSITION_GENERATED);

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::kSearchOutgoingPageDisposal,
      OmniboxSuggestionUsedMetricsObserver::OutgoingPageDisposal::
          kStoredInBackForwardCache,
      1);
  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::kSearchGoogleOutgoingPageDisposal,
      OmniboxSuggestionUsedMetricsObserver::OutgoingPageDisposal::
          kStoredInBackForwardCache,
      1);
  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::kURLOutgoingPageDisposal, 0);
  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchCrossProcessUnloadEligibility,
      0);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       OutgoingPageDisposal_SearchFromExistingPage) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  NavigateAndCommit(GURL("https://example.com"));

  SimulateOmniboxNavigationAndCommit(
      GURL("https://www.google.com/search?q=test"),
      ui::PAGE_TRANSITION_GENERATED);

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::kSearchOutgoingPageDisposal,
      OmniboxSuggestionUsedMetricsObserver::OutgoingPageDisposal::
          kUnloadedCrossProcess,
      1);
  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::kSearchGoogleOutgoingPageDisposal,
      OmniboxSuggestionUsedMetricsObserver::OutgoingPageDisposal::
          kUnloadedCrossProcess,
      1);
  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::kURLOutgoingPageDisposal, 0);
  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kEligibleWebPage,
      1);
  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kEligibleWebPage,
      1);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       OutgoingPageDisposal_NonGoogleSearch) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  NavigateAndCommit(GURL("https://example.com"));

  SimulateOmniboxNavigationAndCommit(
      GURL("https://example.org/search?q=test"),
      ui::PAGE_TRANSITION_GENERATED);

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::kSearchOutgoingPageDisposal,
      OmniboxSuggestionUsedMetricsObserver::OutgoingPageDisposal::
          kUnloadedCrossProcess,
      1);
  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::kSearchGoogleOutgoingPageDisposal,
      0);
  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::kURLOutgoingPageDisposal, 0);
  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kEligibleWebPage,
      1);
  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      0);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       OutgoingPageDisposal_URLFromExistingPage) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  NavigateAndCommit(GURL("https://example.com"));

  SimulateOmniboxNavigationAndCommit(GURL("https://other-domain.com"),
                                     ui::PAGE_TRANSITION_TYPED);

  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::kSearchOutgoingPageDisposal, 0);
  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::kSearchGoogleOutgoingPageDisposal,
      0);
  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::kURLOutgoingPageDisposal,
      OmniboxSuggestionUsedMetricsObserver::OutgoingPageDisposal::
          kUnloadedCrossProcess,
      1);
  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::kURLCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kEligibleWebPage,
      1);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       OutgoingPageDisposal_SameProcessNav) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  NavigateAndCommit(GURL("https://example.com/page1"));

  SimulateOmniboxNavigationAndCommit(GURL("https://example.com/page2"),
                                     ui::PAGE_TRANSITION_TYPED);

  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::kSearchOutgoingPageDisposal, 0);
  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::kSearchGoogleOutgoingPageDisposal,
      0);
  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::kURLOutgoingPageDisposal,
      OmniboxSuggestionUsedMetricsObserver::OutgoingPageDisposal::
          kUnloadedSameProcess,
      1);
  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::kURLCrossProcessUnloadEligibility,
      0);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       OutgoingPageDisposal_IgnoredForLinkNavigations) {
  NavigateAndCommit(GURL("https://example.com"));

  // Normal link navigation without PAGE_TRANSITION_FROM_ADDRESS_BAR.
  NavigateAndCommit(GURL("https://example.com/page2"),
                    ui::PAGE_TRANSITION_LINK);

  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::kSearchOutgoingPageDisposal, 0);
  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::kSearchGoogleOutgoingPageDisposal,
      0);
  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::kURLOutgoingPageDisposal, 0);
  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchCrossProcessUnloadEligibility,
      0);
  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      0);
  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::kURLCrossProcessUnloadEligibility,
      0);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       OutgoingPageDisposal_IgnoredForHistoryNavigation) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  SimulateOmniboxNavigationAndCommit(GURL("https://example.com/page1"),
                                     ui::PAGE_TRANSITION_TYPED);
  SimulateOmniboxNavigationAndCommit(GURL("https://example.com/page2"),
                                     ui::PAGE_TRANSITION_TYPED);

  base::HistogramTester history_tester;
  content::NavigationSimulator::GoBack(web_contents());

  history_tester.ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::kSearchOutgoingPageDisposal, 0);
  history_tester.ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::kSearchGoogleOutgoingPageDisposal,
      0);
  history_tester.ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::kURLOutgoingPageDisposal, 0);
  history_tester.ExpectTotalCount(OmniboxSuggestionUsedMetricsObserver::
                                      kSearchCrossProcessUnloadEligibility,
                                  0);
  history_tester.ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::kURLCrossProcessUnloadEligibility,
      0);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       CrossProcessUnloadEligibility_EligibleNewTabPage) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);
  // Register a lightweight WebUI controller for chrome://new-tab-page/ to
  // avoid instantiating the full `NewTabPageUI` (which requires extra platform
  // services such as `ash::NetworkHandler` on ChromeOS).
  content::ScopedWebUIConfigRegistration ntp_config_registration(
      std::make_unique<content::DefaultWebUIConfig<content::WebUIController>>(
          content::kChromeUIScheme, chrome::kChromeUINewTabPageHost));
#if BUILDFLAG(IS_ANDROID)
  // On mobile Android, the native NTP (chrome-native://newtab/) uses an
  // empty-document scheme whose `SiteInstance` stays unassigned, so navigating
  // away stays same-process and does not perform a cross-process unload.
  // Enable the desktop-Android WebUI NTP form-factor gate to exercise the
  // WebUI NTP cross-process unload path on Android as well.
  base::android::device_info::set_is_desktop_for_testing(true);
  base::ScopedClosureRunner reset_is_desktop(base::BindOnce(
      &base::android::device_info::reset_is_desktop_for_testing));
#endif

  NavigateAndCommit(GURL(chrome::kChromeUINewTabPageURL));

  SimulateOmniboxNavigationAndCommit(
      GURL("https://www.google.com/search?q=test"),
      ui::PAGE_TRANSITION_GENERATED);

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kEligibleNewTabPage,
      1);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       CrossProcessUnloadEligibility_EligibleOtherWebUI) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  NavigateAndCommit(GURL(chrome::kChromeUIVersionURL));

  SimulateOmniboxNavigationAndCommit(
      GURL("https://www.google.com/search?q=test"),
      ui::PAGE_TRANSITION_GENERATED);

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kEligibleOtherWebUI,
      1);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       CrossProcessUnloadEligibility_IneligibleAudioPlaying) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  NavigateAndCommit(GURL("https://example.com"));
  content::WebContentsTester::For(web_contents())->SetIsCurrentlyAudible(true);

  SimulateOmniboxNavigationAndCommit(
      GURL("https://www.google.com/search?q=test"),
      ui::PAGE_TRANSITION_GENERATED);

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kIneligibleAudioPlaying,
      1);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       CrossProcessUnloadEligibility_IneligibleUserMediaCapture) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  NavigateAndCommit(GURL("https://example.com"));
  scoped_refptr<MediaStreamCaptureIndicator> indicator =
      MediaCaptureDevicesDispatcher::GetInstance()
          ->GetMediaStreamCaptureIndicator();
  blink::mojom::StreamDevices devices;
  devices.audio_device = blink::MediaStreamDevice(
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE, "fake_mic",
      "fake_mic");
  std::unique_ptr<content::MediaStreamUI> ui =
      indicator->RegisterMediaStream(web_contents(), devices);
  ui->OnStarted(base::RepeatingClosure(),
                content::MediaStreamUI::SourceCallback(),
                /*label=*/std::string(), /*screen_capture_ids=*/{},
                content::MediaStreamUI::StateChangeCallback());

  SimulateOmniboxNavigationAndCommit(
      GURL("https://www.google.com/search?q=test"),
      ui::PAGE_TRANSITION_GENERATED);
  ui.reset();

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kIneligibleMediaCapture,
      1);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       CrossProcessUnloadEligibility_IneligibleWebContentsBeingCaptured) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  NavigateAndCommit(GURL("https://example.com"));
  base::ScopedClosureRunner capture_handle =
      web_contents()->IncrementCapturerCount(gfx::Size(), /*stay_hidden=*/false,
                                             /*stay_awake=*/false,
                                             /*is_activity=*/true);

  SimulateOmniboxNavigationAndCommit(
      GURL("https://www.google.com/search?q=test"),
      ui::PAGE_TRANSITION_GENERATED);
  capture_handle.RunAndReset();

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kIneligibleMediaCapture,
      1);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       CrossProcessUnloadEligibility_IneligiblePictureInPicture) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  NavigateAndCommit(GURL("https://example.com"));
  content::WebContentsTester::For(web_contents())
      ->SetHasPictureInPictureDocument(true);

  SimulateOmniboxNavigationAndCommit(
      GURL("https://www.google.com/search?q=test"),
      ui::PAGE_TRANSITION_GENERATED);

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kIneligiblePictureInPicture,
      1);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       CrossProcessUnloadEligibility_IneligibleNotVisible) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  NavigateAndCommit(GURL("https://example.com"));
  web_contents()->WasHidden();

  SimulateOmniboxNavigationAndCommit(
      GURL("https://www.google.com/search?q=test"),
      ui::PAGE_TRANSITION_GENERATED);

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kIneligibleNotVisible,
      1);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       CrossProcessUnloadEligibility_IneligibleHardwareCapability) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  NavigateAndCommit(GURL("https://example.com"));
  content::WebContentsTester::For(web_contents())
      ->TestIncrementUsbActiveFrameCount();

  SimulateOmniboxNavigationAndCommit(
      GURL("https://www.google.com/search?q=test"),
      ui::PAGE_TRANSITION_GENERATED);

  content::WebContentsTester::For(web_contents())
      ->TestDecrementUsbActiveFrameCount();

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kIneligibleHardwareCapability,
      1);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       CrossProcessUnloadEligibility_PriorityOrderWithMultipleBlockers) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  NavigateAndCommit(GURL("https://example.com"));
  content::WebContentsTester::For(web_contents())->SetIsCurrentlyAudible(true);
  content::WebContentsTester::For(web_contents())
      ->SetHasPictureInPictureDocument(true);
  web_contents()->WasHidden();
  content::WebContentsTester::For(web_contents())
      ->TestIncrementUsbActiveFrameCount();

  SimulateOmniboxNavigationAndCommit(
      GURL("https://www.google.com/search?q=test"),
      ui::PAGE_TRANSITION_GENERATED);

  content::WebContentsTester::For(web_contents())
      ->TestDecrementUsbActiveFrameCount();

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kIneligibleAudioPlaying,
      1);
}

TEST_F(
    OmniboxSuggestionUsedMetricsObserverTest,
    CrossProcessUnloadEligibility_AudioClearedBeforeCommitStillCapturedAtStart) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  NavigateAndCommit(GURL("https://example.com"));
  content::WebContentsTester::For(web_contents())->SetIsCurrentlyAudible(true);

  auto sim =
      StartOmniboxNavigation(GURL("https://www.google.com/search?q=test"),
                             ui::PAGE_TRANSITION_GENERATED);

  // Simulate commit-time teardown clearing audible state before `OnCommit()`
  // runs.
  content::WebContentsTester::For(web_contents())->SetIsCurrentlyAudible(false);
  sim->Commit();

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kIneligibleAudioPlaying,
      1);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       CrossProcessUnloadEligibility_CrashedOutgoingRFHUsesMatchingSnapshot) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  NavigateAndCommit(GURL("https://example.com"));
  content::WebContentsTester::For(web_contents())->SetIsCurrentlyAudible(true);

  auto sim =
      StartOmniboxNavigation(GURL("https://www.google.com/search?q=test"),
                             ui::PAGE_TRANSITION_GENERATED);

  // Crash the outgoing RFH after `ReadyToCommit()` so early commit does not
  // fire, then `UnloadOldFrame()` deletes the dead RFH synchronously before
  // `OnCommit()`. `GetPreviousRenderFrameHostId()` still matches the
  // `OnStart()` snapshot.
  sim->ReadyToCommit();
  process()->SimulateCrash();
  sim->Commit();

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::kSearchGoogleOutgoingPageDisposal,
      OmniboxSuggestionUsedMetricsObserver::OutgoingPageDisposal::
          kUnloadedCrossProcess,
      1);
  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kIneligibleAudioPlaying,
      1);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       CrossProcessUnloadEligibility_InterveningCommitReplacesStaleSnapshot) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  NavigateAndCommit(GURL("https://example.com"));
  content::WebContentsTester::For(web_contents())->SetIsCurrentlyAudible(true);

  auto intervening_sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://intervening.com"), main_rfh());
  intervening_sim->ReadyToCommit();

  auto omnibox_sim =
      StartOmniboxNavigation(GURL("https://www.google.com/search?q=test"),
                             ui::PAGE_TRANSITION_GENERATED);

  intervening_sim->Commit();
  content::WebContentsTester::For(web_contents())->SetIsCurrentlyAudible(false);

  omnibox_sim->Commit();

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::kSearchGoogleOutgoingPageDisposal,
      OmniboxSuggestionUsedMetricsObserver::OutgoingPageDisposal::
          kUnloadedCrossProcess,
      1);
  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kEligibleWebPage,
      1);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       CrossProcessUnloadEligibility_InterveningCommitCrashedSkipsRecording) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  NavigateAndCommit(GURL("https://example.com"));
  content::WebContentsTester::For(web_contents())->SetIsCurrentlyAudible(true);

  auto intervening_sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://intervening.com"), main_rfh());
  intervening_sim->ReadyToCommit();

  auto omnibox_sim =
      StartOmniboxNavigation(GURL("https://www.google.com/search?q=test"),
                             ui::PAGE_TRANSITION_GENERATED);

  intervening_sim->Commit();
  content::WebContentsTester::For(web_contents())->SetIsCurrentlyAudible(false);
  omnibox_sim->ReadyToCommit();
  process()->SimulateCrash();

  omnibox_sim->Commit();

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::kSearchGoogleOutgoingPageDisposal,
      OmniboxSuggestionUsedMetricsObserver::OutgoingPageDisposal::
          kUnloadedCrossProcess,
      1);
  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      0);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       OutgoingPageDisposal_InterveningCommitClearsInitialOrEmptyState) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  NavigateAndCommit(GURL("about:blank"));

  auto intervening_sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://intervening.com"), main_rfh());
  intervening_sim->ReadyToCommit();

  auto omnibox_sim =
      StartOmniboxNavigation(GURL("https://www.google.com/search?q=test"),
                             ui::PAGE_TRANSITION_GENERATED);

  intervening_sim->Commit();
  omnibox_sim->Commit();

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::kSearchGoogleOutgoingPageDisposal,
      OmniboxSuggestionUsedMetricsObserver::OutgoingPageDisposal::
          kUnloadedCrossProcess,
      1);
  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kEligibleWebPage,
      1);
}

TEST_F(
    OmniboxSuggestionUsedMetricsObserverTest,
    OutgoingPageDisposal_InterveningCommitInSameRFHFromInitialEmptyDocument) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  content::RenderFrameHost* initial_rfh = main_rfh();

  auto intervening_sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://intervening.com"), initial_rfh);
  intervening_sim->ReadyToCommit();

  auto omnibox_sim =
      StartOmniboxNavigation(GURL("https://www.google.com/search?q=test"),
                             ui::PAGE_TRANSITION_GENERATED);

  intervening_sim->Commit();
  // Committing over the initial empty document reuses the same
  // `RenderFrameHost`, so `rfh_id` stays identical while document identity
  // (`WeakDocumentPtr`) changes.
  ASSERT_EQ(initial_rfh, main_rfh());

  omnibox_sim->Commit();

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::kSearchGoogleOutgoingPageDisposal,
      OmniboxSuggestionUsedMetricsObserver::OutgoingPageDisposal::
          kUnloadedCrossProcess,
      1);
  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kEligibleWebPage,
      1);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       CrossProcessUnloadEligibility_FailedNewTabPageErrorDocument) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);
  content::ScopedWebUIConfigRegistration ntp_config_registration(
      std::make_unique<content::DefaultWebUIConfig<content::WebUIController>>(
          content::kChromeUIScheme, chrome::kChromeUINewTabPageHost));
#if BUILDFLAG(IS_ANDROID)
  base::android::device_info::set_is_desktop_for_testing(true);
  base::ScopedClosureRunner reset_is_desktop(base::BindOnce(
      &base::android::device_info::reset_is_desktop_for_testing));
#endif

  auto failed_ntp_sim = content::NavigationSimulator::CreateBrowserInitiated(
      GURL(chrome::kChromeUINewTabPageURL), web_contents());
  failed_ntp_sim->Fail(net::ERR_BLOCKED_BY_ADMINISTRATOR);
  failed_ntp_sim->CommitErrorPage();
  ASSERT_TRUE(main_rfh()->IsErrorDocument());
  ASSERT_EQ(GURL(chrome::kChromeUINewTabPageURL),
            main_rfh()->GetLastCommittedURL());

  SimulateOmniboxNavigationAndCommit(
      GURL("https://www.google.com/search?q=test"),
      ui::PAGE_TRANSITION_GENERATED);

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kEligibleOther,
      1);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       CrossProcessUnloadEligibility_EligibleOtherForNonHttpScheme) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  NavigateAndCommit(GURL("file:///test.html"));
  ASSERT_FALSE(main_rfh()->IsErrorDocument());

  SimulateOmniboxNavigationAndCommit(
      GURL("https://www.google.com/search?q=test"),
      ui::PAGE_TRANSITION_GENERATED);

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kEligibleOther,
      1);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       OutgoingPageDisposal_InitialEmptyDocumentAfterSameDocumentCommit) {
  ResetWebContents(*browser_context(),
                   content::SiteInstance::CreateForURL(
                       browser_context(), GURL("https://www.google.com")));
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  content::RenderFrameHost* initial_rfh = main_rfh();
  content::RenderFrameHostTester::For(initial_rfh)
      ->InitializeRenderFrameIfNeeded();
  // `CommitSameDocument()` requires a site-assigned `SiteInstance` (matching
  // an initial empty popup opened from `https://www.google.com`) and rewrites
  // the URL without clearing the initial empty document bit.
  auto same_doc_sim = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.google.com/rewritten"), initial_rfh);
  same_doc_sim->CommitSameDocument();
  ASSERT_EQ(initial_rfh, main_rfh());
  ASSERT_EQ(GURL("https://www.google.com/rewritten"),
            initial_rfh->GetLastCommittedURL());

  SimulateOmniboxNavigationAndCommit(
      GURL("https://www.google.com/search?q=test"),
      ui::PAGE_TRANSITION_GENERATED);
  ASSERT_EQ(initial_rfh, main_rfh());

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::kSearchGoogleOutgoingPageDisposal,
      OmniboxSuggestionUsedMetricsObserver::OutgoingPageDisposal::
          kPreviousDocumentWasInitialOrEmpty,
      1);
  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      0);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       OutgoingPageDisposal_AlreadyCrashedOutgoingRFH) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  NavigateAndCommit(GURL("https://example.com"));
  process()->SimulateCrash();

  SimulateOmniboxNavigationAndCommit(
      GURL("https://www.google.com/search?q=test"),
      ui::PAGE_TRANSITION_GENERATED);

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::kSearchGoogleOutgoingPageDisposal,
      OmniboxSuggestionUsedMetricsObserver::OutgoingPageDisposal::
          kPreviousDocumentWasInitialOrEmpty,
      1);
  tester()->histogram_tester().ExpectTotalCount(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      0);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       CrossProcessUnloadEligibility_HiddenBetweenStartAndCommit) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  NavigateAndCommit(GURL("https://example.com"));
  web_contents()->WasShown();

  auto sim =
      StartOmniboxNavigation(GURL("https://www.google.com/search?q=test"),
                             ui::PAGE_TRANSITION_GENERATED);
  web_contents()->WasHidden();
  sim->Commit();

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kIneligibleNotVisible,
      1);
}

#if !BUILDFLAG(IS_ANDROID)
// On Android, `chrome://newtab/` is rewritten to `chrome-native://newtab/`
// even in off-the-record profiles (staying same-process), remote HTTPS NTPs
// are gated behind Android-specific flags, and Split View NTP is desktop-only.
TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       CrossProcessUnloadEligibility_EligibleNewTabOrigin) {
  // Use an off-the-record profile so `search::HandleNewTabURLRewrite()` does
  // not rewrite `chrome://newtab/` to `chrome://new-tab-page/`.
  ResetWebContents(*profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true),
                   /*site_instance=*/nullptr);
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);
  content::ScopedWebUIConfigRegistration newtab_config_registration(
      std::make_unique<content::DefaultWebUIConfig<content::WebUIController>>(
          content::kChromeUIScheme, chrome::kChromeUINewTabHost));

  NavigateAndCommit(GURL(chrome::kChromeUINewTabURL));
  ASSERT_FALSE(main_rfh()->IsErrorDocument());
  ASSERT_EQ(GURL(chrome::kChromeUINewTabURL),
            main_rfh()->GetLastCommittedURL());

  SimulateOmniboxNavigationAndCommit(
      GURL("https://www.google.com/search?q=test"),
      ui::PAGE_TRANSITION_GENERATED);

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kEligibleNewTabPage,
      1);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       CrossProcessUnloadEligibility_EligibleRemoteHttpsNewTabPage) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  TemplateURLServiceFactory::GetInstance()->SetTestingFactoryAndUse(
      profile(),
      base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor));
  TemplateURLService* model =
      TemplateURLServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(model);
  search_test_utils::WaitForTemplateURLServiceToLoad(model);

  constexpr char kRemoteNtpUrl[] = "https://dse.example/newtab";
  TemplateURLData data;
  data.SetShortName(u"dse");
  data.SetKeyword(u"dse");
  data.SetURL("https://dse.example/search?q={searchTerms}");
  data.new_tab_url = kRemoteNtpUrl;
  TemplateURL* template_url = model->Add(std::make_unique<TemplateURL>(data));
  ASSERT_TRUE(template_url);
  model->SetUserSelectedDefaultSearchProvider(template_url);

  NavigateAndCommit(GURL(kRemoteNtpUrl));
  ASSERT_FALSE(main_rfh()->IsErrorDocument());
  ASSERT_EQ(GURL(kRemoteNtpUrl), main_rfh()->GetLastCommittedURL());
  const content::SecurityPrincipal& principal =
      main_rfh()->GetSiteInstance()->GetSecurityPrincipal();
  ASSERT_TRUE(principal.SchemeIs(chrome::kChromeSearchScheme));
  ASSERT_EQ(chrome::kChromeSearchRemoteNtpHost, principal.GetHost());

  SimulateOmniboxNavigationAndCommit(
      GURL("https://www.google.com/search?q=test"),
      ui::PAGE_TRANSITION_GENERATED);

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kEligibleNewTabPage,
      1);
}

TEST_F(OmniboxSuggestionUsedMetricsObserverTest,
       CrossProcessUnloadEligibility_SplitViewNewTabPageIsOtherWebUI) {
  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);
  content::ScopedWebUIConfigRegistration tab_search_config_registration(
      std::make_unique<content::DefaultWebUIConfig<content::WebUIController>>(
          content::kChromeUIScheme, chrome::kChromeUITabSearchHost));

  NavigateAndCommit(GURL(chrome::kChromeUISplitViewNewTabPageURL));
  ASSERT_FALSE(main_rfh()->IsErrorDocument());
  ASSERT_EQ(GURL(chrome::kChromeUISplitViewNewTabPageURL),
            main_rfh()->GetLastCommittedURL());

  SimulateOmniboxNavigationAndCommit(
      GURL("https://www.google.com/search?q=test"),
      ui::PAGE_TRANSITION_GENERATED);

  tester()->histogram_tester().ExpectUniqueSample(
      OmniboxSuggestionUsedMetricsObserver::
          kSearchGoogleCrossProcessUnloadEligibility,
      OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility::
          kEligibleOtherWebUI,
      1);
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace
