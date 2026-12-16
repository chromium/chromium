// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PAGE_LOAD_METRICS_OBSERVERS_OMNIBOX_SUGGESTION_USED_PAGE_LOAD_METRICS_OBSERVER_H_
#define CHROME_BROWSER_PAGE_LOAD_METRICS_OBSERVERS_OMNIBOX_SUGGESTION_USED_PAGE_LOAD_METRICS_OBSERVER_H_

#include <optional>

#include "components/page_load_metrics/browser/page_load_metrics_observer.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/weak_document_ptr.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace content {
class RenderFrameHost;
class WebContents;
}  // namespace content

class OmniboxSuggestionUsedMetricsObserver
    : public page_load_metrics::PageLoadMetricsObserver {
 public:
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(OmniboxOutgoingPageDisposal)
  enum class OutgoingPageDisposal {
    kStoredInBackForwardCache = 0,
    kUnloadedCrossProcess = 1,
    kUnloadedSameProcess = 2,
    kPreviousDocumentWasInitialOrEmpty = 3,
    kMaxValue = kPreviousDocumentWasInitialOrEmpty,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:OmniboxOutgoingPageDisposal)

  // Breakdown of whether a cross-process outgoing primary main-frame document
  // is eligible for delayed frame unload. Recorded when `OutgoingPageDisposal`
  // is `kUnloadedCrossProcess` and a snapshot of the outgoing document is
  // available. Blocking conditions are checked in priority order: audio
  // playing, media capture, Picture-in-Picture, commit-time tab visibility
  // (`kIneligibleNotVisible`), and active hardware capabilities (USB,
  // Bluetooth connected/scanning, HID, Serial). When multiple blocking
  // conditions apply, only the highest-priority condition is recorded.
  //
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(OmniboxCrossProcessUnloadEligibility)
  enum class CrossProcessUnloadEligibility {
    kEligibleWebPage = 0,
    kEligibleNewTabPage = 1,
    kEligibleOtherWebUI = 2,
    kEligibleOther = 3,
    kIneligibleAudioPlaying = 4,
    kIneligibleMediaCapture = 5,
    kIneligiblePictureInPicture = 6,
    kIneligibleNotVisible = 7,
    kIneligibleHardwareCapability = 8,
    kMaxValue = kIneligibleHardwareCapability,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:OmniboxCrossProcessUnloadEligibility)

  static constexpr char kSearchOutgoingPageDisposal[] =
      "Omnibox.SuggestionUsed.Search.OutgoingPageDisposal";
  static constexpr char kSearchGoogleOutgoingPageDisposal[] =
      "Omnibox.SuggestionUsed.Search.Google.OutgoingPageDisposal";
  static constexpr char kURLOutgoingPageDisposal[] =
      "Omnibox.SuggestionUsed.URL.OutgoingPageDisposal";

  static constexpr char kSearchCrossProcessUnloadEligibility[] =
      "Omnibox.SuggestionUsed.Search.CrossProcessUnloadEligibility";
  static constexpr char kSearchGoogleCrossProcessUnloadEligibility[] =
      "Omnibox.SuggestionUsed.Search.Google.CrossProcessUnloadEligibility";
  static constexpr char kURLCrossProcessUnloadEligibility[] =
      "Omnibox.SuggestionUsed.URL.CrossProcessUnloadEligibility";

  OmniboxSuggestionUsedMetricsObserver();

  OmniboxSuggestionUsedMetricsObserver(
      const OmniboxSuggestionUsedMetricsObserver&) = delete;
  OmniboxSuggestionUsedMetricsObserver& operator=(
      const OmniboxSuggestionUsedMetricsObserver&) = delete;

  ~OmniboxSuggestionUsedMetricsObserver() override;

  // page_load_metrics::PageLoadMetricsObserver:
  ObservePolicy OnStart(content::NavigationHandle* navigation_handle,
                        const GURL& currently_committed_url,
                        bool started_in_foreground) override;
  ObservePolicy OnPrerenderStart(content::NavigationHandle* navigation_handle,
                                 const GURL& currently_committed_url) override;
  ObservePolicy OnCommit(content::NavigationHandle* navigation_handle) override;
  void OnFirstContentfulPaintInPage(
      const page_load_metrics::mojom::PageLoadTiming& timing) override;
  void OnFirstMeaningfulPaintInMainFrameDocument(
      const page_load_metrics::mojom::PageLoadTiming& timing) override;
  void OnTimingUpdate(
      content::RenderFrameHost* subframe_rfh,
      const page_load_metrics::mojom::PageLoadTiming& timing) override;

  ObservePolicy FlushMetricsOnAppEnterBackground(
      const page_load_metrics::mojom::PageLoadTiming& timing) override;
  void OnComplete(
      const page_load_metrics::mojom::PageLoadTiming& timing) override;

 private:
  // Mutually exclusive surface category assigned to an outgoing primary main
  // frame (with error documents and non-HTTP(S), non-WebUI, non-native
  // documents mapped to `kOther`) when selecting the eligible bucket of
  // `CrossProcessUnloadEligibility`.
  enum class OutgoingSurfaceType {
    kWebPage,
    kNewTabPage,
    kOtherWebUI,
    kOther,
  };

  // Eligibility signals captured for an outgoing primary main-frame document
  // (snapshotted in `OnStart()`, or in `OnCommit()` when an intervening commit
  // leaves a distinct live outgoing `RenderFrameHost`). Visibility is
  // intentionally excluded because `kIneligibleNotVisible` reflects
  // commit-time visibility in `OnCommit()`.
  struct OutgoingPageEligibilitySnapshot {
    OutgoingSurfaceType surface_type = OutgoingSurfaceType::kOther;
    bool is_currently_audible = false;
    bool is_capturing_media = false;
    bool has_picture_in_picture = false;
    bool has_hardware_capability = false;
  };

  // Outgoing primary main-frame identity and state captured in `OnStart()` for
  // new address-bar navigations.
  struct OnStartOutgoingPageState {
    // Frame identifier paired with `start_entry_url` when `weak_document`
    // cannot be used.
    content::GlobalRenderFrameHostId rfh_id;

    // Verifies exact document identity across same-RFH document replacement
    // when `previous_rfh` is a distinct live frame at `OnCommit()`.
    content::WeakDocumentPtr weak_document;

    // URL from the last committed `NavigationEntry` at `OnStart()`, matching
    // `NavigationHandle::GetPreviousPrimaryMainFrameURL()` across crashed,
    // discarded, and unloaded restored tabs. Paired with `rfh_id` when the
    // navigation commits into `previous_rfh` (invalidating `weak_document`) or
    // `previous_rfh` is already destroyed before `OnCommit()`; because
    // `NavigationHandle` exposes no stronger previous-document identity, this
    // fallback is approximate across intervening same-URL cross-document
    // commits or mid-navigation same-document URL changes.
    GURL start_entry_url;

    // Eligibility snapshot for the outgoing document, or `std::nullopt` when
    // the primary main frame was on the initial empty document or had an empty
    // or `about:blank` committed URL at `OnStart()`.
    std::optional<OutgoingPageEligibilitySnapshot> eligibility;
  };

  // Snapshots eligibility signals for the outgoing document hosted in `rfh`
  // within `web_contents`. Neither `web_contents` nor `rfh` is retained past
  // the call. Excludes tab visibility, which is queried at commit time in
  // `OnCommit()`.
  static OutgoingPageEligibilitySnapshot SnapshotOutgoingPageEligibility(
      content::WebContents& web_contents,
      content::RenderFrameHost& rfh);

  // Classifies a cross-process unload from `snapshot` and commit-time
  // `is_visible`, applying the documented blocking-condition precedence order.
  static CrossProcessUnloadEligibility ClassifyCrossProcessUnloadEligibility(
      const OutgoingPageEligibilitySnapshot& snapshot,
      bool is_visible);

  // Records the current LCP candidate if it is above 2s. Only recorded for a
  // search query suggestion selected from the omnibox. Note that this histogram
  // is most useful for use with Chrometto in order to record a high LCP trace
  // as soon as it happens (rather than only once the slow page loads gets
  // discarded).
  void RecordSearchLCP2Above2s();
  void RecordSessionEndHistograms(
      const page_load_metrics::mojom::PageLoadTiming& timing);

  ui::PageTransition transition_type_ = ui::PAGE_TRANSITION_LINK;
  bool lcp2_above_2s_recorded_ = false;
  std::optional<OnStartOutgoingPageState> on_start_outgoing_page_state_;
};

#endif  // CHROME_BROWSER_PAGE_LOAD_METRICS_OBSERVERS_OMNIBOX_SUGGESTION_USED_PAGE_LOAD_METRICS_OBSERVER_H_
