// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/page_load_metrics/observers/omnibox_suggestion_used_page_load_metrics_observer.h"

#include <optional>
#include <utility>

#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/search/search.h"
#include "components/google/core/common/google_util.h"
#include "components/page_load_metrics/browser/page_load_metrics_util.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_capability_type.h"
#include "content/public/common/url_constants.h"
#include "content/public/common/url_utils.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace {

const char kSearchInputToNavigationStart[] =
    "Omnibox.SuggestionUsed.Search.InputToNavigationStart2";
const char kURLInputToNavigationStart[] =
    "Omnibox.SuggestionUsed.URL.InputToNavigationStart2";

const char kSearchFirstContentfulPaint[] =
    "Omnibox.SuggestionUsed.Search.NavigationToFirstContentfulPaint";
const char kURLFirstContentfulPaint[] =
    "Omnibox.SuggestionUsed.URL.NavigationToFirstContentfulPaint";

const char kSearchFirstMeaningfulPaint[] =
    "Omnibox.SuggestionUsed.Search.Experimental."
    "NavigationToFirstMeaningfulPaint";
const char kURLFirstMeaningfulPaint[] =
    "Omnibox.SuggestionUsed.URL.Experimental.NavigationToFirstMeaningfulPaint";

const char kSearchLargestContentfulPaint2[] =
    "Omnibox.SuggestionUsed.Search.NavigationToLargestContentfulPaint2.1";
const char kURLLargestContentfulPaint2[] =
    "Omnibox.SuggestionUsed.URL.NavigationToLargestContentfulPaint2.1";

const char kSearchLargestContentfulPaint2Above2s[] =
    "Omnibox.SuggestionUsed.Search.NavigationToLargestContentfulPaint"
    "2.1Above2s";

// Returns whether `web_contents` currently has active WebContents or media
// stream capture. `web_contents` is not retained.
bool IsCapturingMedia(content::WebContents& web_contents) {
  if (web_contents.IsBeingCaptured()) {
    return true;
  }
  if (scoped_refptr<MediaStreamCaptureIndicator> indicator =
          MediaCaptureDevicesDispatcher::GetInstance()
              ->GetMediaStreamCaptureIndicator()) {
    return indicator->IsCapturingUserMedia(&web_contents) ||
           indicator->IsCapturingTab(&web_contents) ||
           indicator->IsCapturingWindow(&web_contents) ||
           indicator->IsCapturingDisplay(&web_contents) ||
           indicator->IsBeingMirrored(&web_contents);
  }
  return false;
}

// Returns whether `web_contents` currently holds an active hardware capability
// (USB, Bluetooth, HID, or Serial). `web_contents` is not retained.
bool HasActiveHardwareCapability(content::WebContents& web_contents) {
  return web_contents.IsCapabilityActive(
             content::WebContentsCapabilityType::kUSB) ||
         web_contents.IsCapabilityActive(
             content::WebContentsCapabilityType::kBluetoothConnected) ||
         web_contents.IsCapabilityActive(
             content::WebContentsCapabilityType::kBluetoothScanning) ||
         web_contents.IsCapabilityActive(
             content::WebContentsCapabilityType::kHID) ||
         web_contents.IsCapabilityActive(
             content::WebContentsCapabilityType::kSerial);
}

}  // namespace

OmniboxSuggestionUsedMetricsObserver::OmniboxSuggestionUsedMetricsObserver() =
    default;

OmniboxSuggestionUsedMetricsObserver::~OmniboxSuggestionUsedMetricsObserver() =
    default;

page_load_metrics::PageLoadMetricsObserver::ObservePolicy
OmniboxSuggestionUsedMetricsObserver::OnStart(
    content::NavigationHandle* navigation_handle,
    const GURL& currently_committed_url,
    bool started_in_foreground) {
  const ui::PageTransition start_transition =
      navigation_handle->GetPageTransition();
  if (!ui::PageTransitionIsNewNavigation(start_transition) ||
      (start_transition & ui::PAGE_TRANSITION_FROM_ADDRESS_BAR) == 0) {
    return STOP_OBSERVING;
  }

  content::WebContents* web_contents = navigation_handle->GetWebContents();
  content::RenderFrameHost* primary_main_frame =
      web_contents->GetPrimaryMainFrame();
  // Query the primary main frame's last committed URL directly because
  // `currently_committed_url` is empty for pages not tracked by PLMO
  // (such as WebUIs like chrome://new-tab-page or error pages).
  const GURL& primary_main_frame_url =
      primary_main_frame->GetLastCommittedURL();
  content::NavigationEntry* last_committed_entry =
      web_contents->GetController().GetLastCommittedEntry();
  OnStartOutgoingPageState state;
  state.rfh_id = primary_main_frame->GetGlobalId();
  state.weak_document = primary_main_frame->GetWeakDocumentPtr();
  state.start_entry_url =
      last_committed_entry ? last_committed_entry->GetURL() : GURL();

  // Must be captured during `OnStart()` because commit processing resets the
  // initial empty document state before `OnCommit()` is reached. Leaving
  // `eligibility` unset marks the outgoing document as initial or empty.
  const bool was_initial_or_empty =
      navigation_handle->IsNavigatingFromInitialEmptyDocument() ||
      primary_main_frame_url.is_empty() ||
      primary_main_frame_url.IsAboutBlank();
  if (!was_initial_or_empty) {
    // Snapshot outgoing-page eligibility signals before commit tears down the
    // previous `RenderFrameHost` (e.g.
    // `AudioStreamMonitor::RenderFrameDeleted()` clears audible state before
    // `OnCommit()` runs).
    state.eligibility =
        SnapshotOutgoingPageEligibility(*web_contents, *primary_main_frame);
  }
  on_start_outgoing_page_state_ = std::move(state);
  return CONTINUE_OBSERVING;
}

page_load_metrics::PageLoadMetricsObserver::ObservePolicy
OmniboxSuggestionUsedMetricsObserver::OnPrerenderStart(
    content::NavigationHandle* navigation_handle,
    const GURL& currently_committed_url) {
  // We don't record metrics for prerendering in this class. Instead, we record
  // variant metrics in PrerenderPageLoadMetricsObserver. For example,
  // PageLoad.Clients.Prerender.PaintTiming.ActivationToFirstContentfulPaint.Embedder_DirectURLInput
  // instead of
  // Omnibox.SuggestionUsed.URL.NavigationToFirstContentfulPaint.
  //
  // For more details, see
  // https://docs.google.com/document/d/10FNXtDdWdEA79VTI45VbmHjkFm0OYujZ8wT-etbah4I/edit?resourcekey=0-_w_JjHBzSLWWaniuNxXqFQ
  return STOP_OBSERVING;
}

page_load_metrics::PageLoadMetricsObserver::ObservePolicy
OmniboxSuggestionUsedMetricsObserver::OnCommit(
    content::NavigationHandle* navigation_handle) {
  const std::optional<OnStartOutgoingPageState> on_start_state =
      std::exchange(on_start_outgoing_page_state_, std::nullopt);

  transition_type_ = navigation_handle->GetPageTransition();
  if (!ui::PageTransitionIsNewNavigation(transition_type_)) {
    return STOP_OBSERVING;
  }
  if ((transition_type_ & ui::PAGE_TRANSITION_FROM_ADDRESS_BAR) == 0) {
    return STOP_OBSERVING;
  }

  content::WebContents* web_contents = navigation_handle->GetWebContents();
  const content::GlobalRenderFrameHostId previous_rfh_id =
      navigation_handle->GetPreviousRenderFrameHostId();
  content::RenderFrameHost* previous_rfh =
      content::RenderFrameHost::FromID(previous_rfh_id);
  const GURL& previous_url =
      navigation_handle->GetPreviousPrimaryMainFrameURL();
  const bool previous_url_is_empty_or_blank =
      previous_url.is_empty() || previous_url.IsAboutBlank();

  const bool committed_in_same_rfh =
      previous_rfh && previous_rfh == navigation_handle->GetRenderFrameHost();
  bool matches_on_start_document = false;
  if (on_start_state.has_value()) {
    if (previous_rfh && !committed_in_same_rfh) {
      matches_on_start_document =
          on_start_state->weak_document.AsRenderFrameHostIfValid() ==
          previous_rfh;
    } else {
      matches_on_start_document =
          on_start_state->rfh_id == previous_rfh_id &&
          on_start_state->start_entry_url == previous_url;
    }
  }

  const bool was_initial_or_empty =
      matches_on_start_document ? !on_start_state->eligibility.has_value()
                                : previous_url_is_empty_or_blank;

  OutgoingPageDisposal disposal;
  if (was_initial_or_empty) {
    disposal = OutgoingPageDisposal::kPreviousDocumentWasInitialOrEmpty;
  } else if (previous_rfh && previous_rfh->IsInLifecycleState(
                                 content::RenderFrameHost::LifecycleState::
                                     kInBackForwardCache)) {
    disposal = OutgoingPageDisposal::kStoredInBackForwardCache;
  } else if (navigation_handle->IsSameProcess()) {
    disposal = OutgoingPageDisposal::kUnloadedSameProcess;
  } else {
    disposal = OutgoingPageDisposal::kUnloadedCrossProcess;
  }

  std::optional<CrossProcessUnloadEligibility> cross_process_eligibility;
  if (disposal == OutgoingPageDisposal::kUnloadedCrossProcess) {
    std::optional<OutgoingPageEligibilitySnapshot> eligibility_snapshot;
    if (matches_on_start_document) {
      eligibility_snapshot = on_start_state->eligibility;
    } else if (previous_rfh && !committed_in_same_rfh) {
      // Best-effort snapshot for an intervening commit whose frame is still
      // alive. Because `PrimaryPageChanged()` has already fired, signals
      // cleared synchronously on primary-page change (such as Video and
      // Document Picture-in-Picture) may already be cleared here.
      eligibility_snapshot =
          SnapshotOutgoingPageEligibility(*web_contents, *previous_rfh);
    }

    if (eligibility_snapshot.has_value()) {
      const bool is_visible =
          web_contents->GetVisibility() == content::Visibility::VISIBLE;
      cross_process_eligibility = ClassifyCrossProcessUnloadEligibility(
          *eligibility_snapshot, is_visible);
    }
  }

  auto record_slice = [&](const char* disposal_histogram,
                          const char* eligibility_histogram) {
    base::UmaHistogramEnumeration(disposal_histogram, disposal);
    if (cross_process_eligibility.has_value()) {
      base::UmaHistogramEnumeration(eligibility_histogram,
                                    *cross_process_eligibility);
    }
  };

  if (ui::PageTransitionCoreTypeIs(transition_type_,
                                   ui::PAGE_TRANSITION_GENERATED)) {
    record_slice(kSearchOutgoingPageDisposal,
                 kSearchCrossProcessUnloadEligibility);
    if (google_util::IsGoogleSearchUrl(navigation_handle->GetURL())) {
      record_slice(kSearchGoogleOutgoingPageDisposal,
                   kSearchGoogleCrossProcessUnloadEligibility);
    }
  } else if (ui::PageTransitionCoreTypeIs(transition_type_,
                                          ui::PAGE_TRANSITION_TYPED)) {
    record_slice(kURLOutgoingPageDisposal, kURLCrossProcessUnloadEligibility);
  }

  return CONTINUE_OBSERVING;
}

void OmniboxSuggestionUsedMetricsObserver::OnFirstContentfulPaintInPage(
    const page_load_metrics::mojom::PageLoadTiming& timing) {
  CHECK(timing.paint_timing->first_contentful_paint);
  base::TimeDelta fcp = timing.paint_timing->first_contentful_paint.value();

  if (page_load_metrics::WasStartedInForegroundOptionalEventInForeground(
          timing.paint_timing->first_contentful_paint, GetDelegate())) {
    if (ui::PageTransitionCoreTypeIs(transition_type_,
                                     ui::PAGE_TRANSITION_GENERATED)) {
      if (timing.input_to_navigation_start) {
        // Use `PAGE_LOAD_SHORT_HISTOGRAM()`, and not `PAGE_LOAD_HISTOGRAM()`,
        // as this has many (30-55%) of events <10ms, and almost no events
        // >1minute.
        PAGE_LOAD_SHORT_HISTOGRAM(kSearchInputToNavigationStart,
                                  timing.input_to_navigation_start.value());
      }
      PAGE_LOAD_HISTOGRAM(kSearchFirstContentfulPaint, fcp);
    } else if (ui::PageTransitionCoreTypeIs(transition_type_,
                                            ui::PAGE_TRANSITION_TYPED)) {
      if (timing.input_to_navigation_start) {
        // Use `PAGE_LOAD_SHORT_HISTOGRAM()`, and not `PAGE_LOAD_HISTOGRAM()`,
        // as this has many (30-55%) of events <10ms, and almost no events
        // >1minute.
        PAGE_LOAD_SHORT_HISTOGRAM(kURLInputToNavigationStart,
                                  timing.input_to_navigation_start.value());
      }
      PAGE_LOAD_HISTOGRAM(kURLFirstContentfulPaint, fcp);
    }
    return;
  }
}

void OmniboxSuggestionUsedMetricsObserver::
    OnFirstMeaningfulPaintInMainFrameDocument(
        const page_load_metrics::mojom::PageLoadTiming& timing) {
  base::TimeDelta fmp = timing.paint_timing->first_meaningful_paint.value();

  if (page_load_metrics::WasStartedInForegroundOptionalEventInForeground(
          timing.paint_timing->first_meaningful_paint, GetDelegate())) {
    if (ui::PageTransitionCoreTypeIs(transition_type_,
                                     ui::PAGE_TRANSITION_GENERATED)) {
      PAGE_LOAD_HISTOGRAM(kSearchFirstMeaningfulPaint, fmp);
    } else if (ui::PageTransitionCoreTypeIs(transition_type_,
                                            ui::PAGE_TRANSITION_TYPED)) {
      PAGE_LOAD_HISTOGRAM(kURLFirstMeaningfulPaint, fmp);
    }
  }
}

page_load_metrics::PageLoadMetricsObserver::ObservePolicy
OmniboxSuggestionUsedMetricsObserver::FlushMetricsOnAppEnterBackground(
    const page_load_metrics::mojom::PageLoadTiming& timing) {
  if (GetDelegate().DidCommit()) {
    RecordSessionEndHistograms(timing);
  }
  return STOP_OBSERVING;
}

void OmniboxSuggestionUsedMetricsObserver::OnTimingUpdate(
    content::RenderFrameHost* subframe_rfh,
    const page_load_metrics::mojom::PageLoadTiming& timing) {
  RecordSearchLCP2Above2s();
}

// static
OmniboxSuggestionUsedMetricsObserver::OutgoingPageEligibilitySnapshot
OmniboxSuggestionUsedMetricsObserver::SnapshotOutgoingPageEligibility(
    content::WebContents& web_contents,
    content::RenderFrameHost& rfh) {
  OutgoingPageEligibilitySnapshot snapshot;
  if (rfh.IsErrorDocument()) {
    snapshot.surface_type = OutgoingSurfaceType::kOther;
  } else {
    const GURL& url = rfh.GetLastCommittedURL();
    // Check NTP before `SchemeIsHTTPOrHTTPS()` so third-party remote HTTPS NTPs
    // (matched via `IsNTPSecurityPrincipal()`) stay in `kNewTabPage`. Split
    // View NTP (`chrome://tab-search.top-chrome/split_new_tab_page.html`) is
    // intentionally excluded from `kNewTabPage` because it shares the Top
    // Chrome WebUI process and falls into `kOtherWebUI`.
    if (search::IsNTPURL(url) || search::IsNewTabOrigin(url) ||
        search::IsNTPSecurityPrincipal(
            rfh.GetSiteInstance()->GetSecurityPrincipal())) {
      snapshot.surface_type = OutgoingSurfaceType::kNewTabPage;
    } else if (rfh.GetWebUI() != nullptr || content::HasWebUIScheme(url) ||
               url.SchemeIs(content::kChromeNativeScheme)) {
      snapshot.surface_type = OutgoingSurfaceType::kOtherWebUI;
    } else if (url.SchemeIsHTTPOrHTTPS()) {
      snapshot.surface_type = OutgoingSurfaceType::kWebPage;
    } else {
      snapshot.surface_type = OutgoingSurfaceType::kOther;
    }
  }

  snapshot.is_currently_audible = web_contents.IsCurrentlyAudible();
  snapshot.is_capturing_media = IsCapturingMedia(web_contents);
  snapshot.has_picture_in_picture = web_contents.HasPictureInPictureVideo() ||
                                    web_contents.HasPictureInPictureDocument();
  snapshot.has_hardware_capability = HasActiveHardwareCapability(web_contents);
  return snapshot;
}

// static
OmniboxSuggestionUsedMetricsObserver::CrossProcessUnloadEligibility
OmniboxSuggestionUsedMetricsObserver::ClassifyCrossProcessUnloadEligibility(
    const OutgoingPageEligibilitySnapshot& snapshot,
    bool is_visible) {
  if (snapshot.is_currently_audible) {
    return CrossProcessUnloadEligibility::kIneligibleAudioPlaying;
  }
  if (snapshot.is_capturing_media) {
    return CrossProcessUnloadEligibility::kIneligibleMediaCapture;
  }
  if (snapshot.has_picture_in_picture) {
    return CrossProcessUnloadEligibility::kIneligiblePictureInPicture;
  }
  if (!is_visible) {
    return CrossProcessUnloadEligibility::kIneligibleNotVisible;
  }
  if (snapshot.has_hardware_capability) {
    return CrossProcessUnloadEligibility::kIneligibleHardwareCapability;
  }
  switch (snapshot.surface_type) {
    case OutgoingSurfaceType::kNewTabPage:
      return CrossProcessUnloadEligibility::kEligibleNewTabPage;
    case OutgoingSurfaceType::kOtherWebUI:
      return CrossProcessUnloadEligibility::kEligibleOtherWebUI;
    case OutgoingSurfaceType::kWebPage:
      return CrossProcessUnloadEligibility::kEligibleWebPage;
    case OutgoingSurfaceType::kOther:
      return CrossProcessUnloadEligibility::kEligibleOther;
  }
}

void OmniboxSuggestionUsedMetricsObserver::RecordSearchLCP2Above2s() {
  if (lcp2_above_2s_recorded_) {
    return;
  }
  const page_load_metrics::ContentfulPaintTimingInfo& paint =
      GetDelegate()
          .GetLargestContentfulPaintHandler()
          .MergeMainFrameAndSubframes();
  if (!paint.ContainsValidTime() || paint.Time()->InMilliseconds() < 2000) {
    return;
  }
  if (!ui::PageTransitionCoreTypeIs(transition_type_,
                                    ui::PAGE_TRANSITION_GENERATED)) {
    // Not a Search load.
    return;
  }

  if (!page_load_metrics::WasStartedInForegroundOptionalEventInForeground(
          paint.Time(), GetDelegate())) {
    // Page was started in background or was backgrounded before reaching this
    // LCP value.
    return;
  }
  PAGE_LOAD_HISTOGRAM(kSearchLargestContentfulPaint2Above2s,
                      paint.Time().value());
  lcp2_above_2s_recorded_ = true;
}

void OmniboxSuggestionUsedMetricsObserver::OnComplete(
    const page_load_metrics::mojom::PageLoadTiming& timing) {
  RecordSessionEndHistograms(timing);
}

void OmniboxSuggestionUsedMetricsObserver::RecordSessionEndHistograms(
    const page_load_metrics::mojom::PageLoadTiming& timing) {
  CHECK(GetDelegate().DidCommit(), base::NotFatalUntil::M161);

  RecordSearchLCP2Above2s();

  const page_load_metrics::ContentfulPaintTimingInfo& largest_contentful_paint =
      GetDelegate()
          .GetLargestContentfulPaintHandler()
          .MergeMainFrameAndSubframes();
  if (largest_contentful_paint.ContainsValidTime() &&
      page_load_metrics::WasStartedInForegroundOptionalEventInForeground(
          largest_contentful_paint.Time(), GetDelegate())) {
    if (ui::PageTransitionCoreTypeIs(transition_type_,
                                     ui::PAGE_TRANSITION_GENERATED)) {
      PAGE_LOAD_HISTOGRAM(kSearchLargestContentfulPaint2,
                          largest_contentful_paint.Time().value());
    } else if (ui::PageTransitionCoreTypeIs(transition_type_,
                                            ui::PAGE_TRANSITION_TYPED)) {
      PAGE_LOAD_HISTOGRAM(kURLLargestContentfulPaint2,
                          largest_contentful_paint.Time().value());
    }
  }
}
