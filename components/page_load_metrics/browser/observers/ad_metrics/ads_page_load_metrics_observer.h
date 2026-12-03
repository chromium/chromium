// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAGE_LOAD_METRICS_BROWSER_OBSERVERS_AD_METRICS_ADS_PAGE_LOAD_METRICS_OBSERVER_H_
#define COMPONENTS_PAGE_LOAD_METRICS_BROWSER_OBSERVERS_AD_METRICS_ADS_PAGE_LOAD_METRICS_OBSERVER_H_

#include <bitset>
#include <map>
#include <memory>
#include <vector>

#include "base/byte_size.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/tick_clock.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "components/blocklist/opt_out_blocklist/opt_out_blocklist_data.h"
#include "components/history/core/browser/history_service.h"
#include "components/page_load_metrics/browser/observers/ad_metrics/aggregate_frame_data.h"
#include "components/page_load_metrics/browser/observers/ad_metrics/frame_data_utils.h"
#include "components/page_load_metrics/browser/observers/ad_metrics/frame_tree_data.h"
#include "components/page_load_metrics/browser/observers/ad_metrics/page_ad_density_tracker.h"
#include "components/page_load_metrics/browser/page_load_metrics_observer.h"
#include "components/page_load_metrics/common/page_load_metrics.mojom-forward.h"
#include "components/subresource_filter/content/browser/subresource_filter_observer.h"
#include "components/subresource_filter/content/browser/subresource_filter_observer_manager.h"
#include "components/subresource_filter/core/common/load_policy.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/global_routing_id.h"
#include "net/http/http_response_info.h"
#include "services/metrics/public/cpp/ukm_source.h"

namespace heavy_ad_intervention {
class HeavyAdBlocklist;
class HeavyAdService;
}  // namespace heavy_ad_intervention

namespace page_load_metrics {

// This observer labels each sub-frame as an ad or not, and keeps track of
// relevant per-frame and whole-page byte statistics.
class AdsPageLoadMetricsObserver
    : public PageLoadMetricsObserver,
      public subresource_filter::SubresourceFilterObserver {
 public:
  static const char kObserverName[];

  using AggregateFrameData = page_load_metrics::AggregateFrameData;
  using FrameTreeData = page_load_metrics::FrameTreeData;
  using ResourceMimeType = page_load_metrics::ResourceMimeType;
  using ApplicationLocaleGetter = base::RepeatingCallback<std::string()>;

  // A snapshot of the current ad frame statistics, to be serialized and
  // reported by the DevTools Ads domain.
  struct AdFrameLiveStats {
    // The initial origin of the frame.
    url::Origin initial_origin;

    // The network bytes used by the frame.
    int64_t network_bytes;

    // The CPU time used by the frame.
    base::TimeDelta cpu_time;
  };

  // Helper class that generates a random amount of noise to apply to thresholds
  // for heavy ads. A different noise should be generated for each frame.
  class HeavyAdThresholdNoiseProvider {
   public:
    // |use_noise| indicates whether this provider should give values of noise
    // or just 0. If the heavy ad blocklist mitigation is disabled, |use_noise|
    // should be set to false to provide a deterministic debugging path.
    explicit HeavyAdThresholdNoiseProvider(bool use_noise);
    virtual ~HeavyAdThresholdNoiseProvider() = default;

    // Gets a random amount of noise to add to a threshold. The generated noise
    // is uniform random over the range 0 to kMaxThresholdNoiseBytes. Virtual
    // for testing.
    virtual base::ByteSize GetNetworkThresholdNoiseForFrame() const;

    // Maximum amount of additive noise to add to the network threshold to
    // obscure cross origin resource sizes: 1303 KB.
    static constexpr base::ByteSize kMaxNetworkThresholdNoiseBytes =
        base::KiB(1303);

   private:
    // Whether to use noise.
    const bool use_noise_;
  };

  // Returns a new AdsPageLoadMetricsObserver. If the feature is disabled it
  // returns nullptr.
  static std::unique_ptr<AdsPageLoadMetricsObserver> CreateIfNeeded(
      content::WebContents* web_contents,
      heavy_ad_intervention::HeavyAdService* heavy_ad_service,
      history::HistoryService* history_service,
      const ApplicationLocaleGetter& application_local_getter,
      bool is_in_foreground);

  // For a given frame, returns whether or not the frame's url would be
  // considered same origin to the outermost main frame's url.
  static bool IsFrameSameOriginToOutermostMainFrame(
      content::RenderFrameHost* sub_host);

  // |clock| and |blocklist| should be set only by tests. In particular,
  // |blocklist| should be set only if |heavy_ad_service| is null.
  explicit AdsPageLoadMetricsObserver(
      heavy_ad_intervention::HeavyAdService* heavy_ad_service,
      history::HistoryService* history_service,
      const ApplicationLocaleGetter& application_local_getter,
      bool is_in_foreground,
      base::TickClock* clock = nullptr,
      heavy_ad_intervention::HeavyAdBlocklist* blocklist = nullptr);

  AdsPageLoadMetricsObserver(const AdsPageLoadMetricsObserver&) = delete;
  AdsPageLoadMetricsObserver& operator=(const AdsPageLoadMetricsObserver&) =
      delete;

  ~AdsPageLoadMetricsObserver() override;

  // PageLoadMetricsObserver
  const char* GetObserverName() const override;
  ObservePolicy OnStart(content::NavigationHandle* navigation_handle,
                        const GURL& currently_committed_url,
                        bool started_in_foreground) override;
  ObservePolicy OnPrerenderStart(content::NavigationHandle* navigation_handle,
                                 const GURL& currently_committed_url) override;
  ObservePolicy OnCommit(content::NavigationHandle* navigation_handle) override;
  void OnTimingUpdate(content::RenderFrameHost* subframe_rfh,
                      const mojom::PageLoadTiming& timing) override;
  void OnCpuTimingUpdate(content::RenderFrameHost* subframe_rfh,
                         const mojom::CpuTiming& timing) override;
  void ReadyToCommitNextNavigation(
      content::NavigationHandle* navigation_handle) override;
  void OnDidFinishSubFrameNavigation(
      content::NavigationHandle* navigation_handle) override;
  ObservePolicy OnHidden(const mojom::PageLoadTiming& timing) override;
  ObservePolicy OnShown() override;
  ObservePolicy FlushMetricsOnAppEnterBackground(
      const mojom::PageLoadTiming& timing) override;
  void OnComplete(const mojom::PageLoadTiming& timing) override;
  void OnResourceDataUseObserved(
      content::RenderFrameHost* rfh,
      const std::vector<mojom::ResourceDataUpdatePtr>& resources) override;
  void FrameReceivedUserActivation(content::RenderFrameHost* rfh) override;
  void FrameDisplayStateChanged(content::RenderFrameHost* render_frame_host,
                                bool is_display_none) override;
  void FrameSizeChanged(content::RenderFrameHost* render_frame_host,
                        const gfx::Size& frame_size) override;
  void MediaStartedPlaying(
      const content::WebContentsObserver::MediaPlayerInfo& video_type,
      content::RenderFrameHost* render_frame_host) override;
  void OnMainFrameRectChanged(const gfx::Rect& main_frame_rect) override;
  void OnMainFrameViewportRectChanged(
      const gfx::Rect& main_frame_viewport_rect) override;
  void OnMainFrameAdRectsChanged(
      const base::flat_map<int, gfx::Rect>& main_frame_ad_rects) override;
  void OnSubFrameDeleted(content::FrameTreeNodeId frame_tree_node_id) override;
  void DidActivatePrerenderedPage(
      content::NavigationHandle* navigation_handle) override;
  base::TimeDelta GetTotalAdCpuTime() const;
  int64_t GetTotalAdNetworkBytes() const;

  // Returns a snapshot of the current ad frame statistics, keyed by the
  // DevTools frame token.
  [[nodiscard]] base::flat_map<base::UnguessableToken, AdFrameLiveStats>
  GetAdFrameLiveStats() const;

  PageAdDensityTracker::LiveStats GetAdDensityLiveStats() {
    return page_ad_density_tracker_.GetLiveStats();
  }

  base::WeakPtr<AdsPageLoadMetricsObserver> GetWeakPtr() {
    return ads_weak_factory_.GetWeakPtr();
  }

  void SetHeavyAdThresholdNoiseProviderForTesting(
      std::unique_ptr<HeavyAdThresholdNoiseProvider> noise_provider) {
    heavy_ad_threshold_noise_provider_ = std::move(noise_provider);
  }

  void CleanupDeletedFrame(content::FrameTreeNodeId id,
                           FrameTreeData* frame_data,
                           bool update_density_tracker,
                           bool record_metrics);

  // Query `history_service` for `ad_url` and log a UMA metric for the frequency
  // at which `ad_url` appears in history.
  static void QueryAdUrlFrequencyInHistory(
      history::HistoryService* history_service,
      const GURL& ad_url,
      base::CancelableTaskTracker* query_ad_url_cancelable_task_tracker,
      base::CancelableTaskTracker*
          query_ad_url_etld_plus_one_cancelable_task_tracker);

 private:
  // Object which maps to a FrameTreeData object. This can either own the
  // FrameTreeData object, or hold a reference to a FrameTreeData owned by a
  // different FrameInstance.
  class FrameInstance {
   public:
    // Default constructor to indicate no frame is referenced.
    FrameInstance();
    explicit FrameInstance(std::unique_ptr<FrameTreeData> frame_data);
    explicit FrameInstance(base::WeakPtr<FrameTreeData> frame_data);
    FrameInstance& operator=(FrameInstance&& other) = default;

    FrameInstance(const FrameInstance& other) = delete;
    FrameInstance& operator=(const FrameInstance& other) = delete;

    ~FrameInstance();

    // Returns underlying pointer from |owned_frame_data_|,
    // |unowned_frame_data_| or nullptr.
    FrameTreeData* Get();

    // Returns underlying pointer from |owned_frame_data_| if it exists.
    FrameTreeData* GetOwnedFrame();
    const FrameTreeData* GetOwnedFrame() const;

    // Transfers ownership of `owned_frame_data_`, if any, to the caller.
    std::unique_ptr<FrameTreeData> TakeOwnedFrame();

    base::TimeTicks navigation_start() const { return navigation_start_; }
    void set_navigation_start(base::TimeTicks navigation_start) {
      navigation_start_ = navigation_start;
    }

   private:
    // Only |owned_frame_data_| or |unowned_frame_data_| can be set at one time.
    // Both can be nullptr.
    std::unique_ptr<FrameTreeData> owned_frame_data_;
    base::WeakPtr<FrameTreeData> unowned_frame_data_;
    base::TimeTicks navigation_start_;
  };

  // Sets up the state needed to observe the page load that
  // `navigation_handle` starts.
  void StartObservingPageLoad(content::NavigationHandle* navigation_handle);

  // Whether the page is prerendering and hasn't been activated. Nothing is
  // recorded, and no intervention is triggered, for a page in this state.
  bool IsInPrerenderingBeforeActivation() const;

  // Records how the user got to the page. `navigation_handle` is the
  // navigation that committed the page, or the one that activated it if the
  // page was prerendered.
  void RecordPageLoadInitiator(content::NavigationHandle* navigation_handle);

  // Whether ad paint timings are recorded for this page load.
  bool ShouldRecordAdPaintTiming() const;

  // Checks the current page ad density by height for an better ads standard
  // violation. The better ads standard defines ad density violations as any
  // site with more than 30 percent ad density by height.
  void CheckForAdDensityViolation();

  // subresource_filter::SubresourceFilterObserver:
  void OnSubresourceFilterGoingAway() override;
  void OnPageActivationComputed(
      content::NavigationHandle* navigation_handle,
      const subresource_filter::mojom::ActivationState& activation_state)
      override;

  void UpdateAdFrameData(content::NavigationHandle* navigation_handle,
                         bool is_adframe,
                         bool should_ignore_detected_ad);

  // Gets the number of bytes that we may have not attributed to ad
  // resources due to the resource being reported as an ad late.
  base::ByteSize GetUnaccountedAdBytes(
      int process_id,
      const mojom::ResourceDataUpdatePtr& resource) const;

  // Updates page level counters for resource loads.
  void ProcessResourceForPage(content::RenderFrameHost* render_frame_host,
                              const mojom::ResourceDataUpdatePtr& resource);
  void ProcessResourceForFrame(content::RenderFrameHost* render_frame_host,
                               const mojom::ResourceDataUpdatePtr& resource);

  void RecordPageResourceTotalHistograms(ukm::SourceId source_id);
  void RecordHistograms(ukm::SourceId source_id);
  void RecordAggregateHistogramsForCpuUsage();
  void RecordAggregateHistogramsForAdTagging(FrameVisibility visibility);
  void RecordAggregateHistogramsForHeavyAds();

  // Should be called on all frames prior to recording any aggregate histograms.
  void RecordPerFrameMetrics(const FrameTreeData& ad_frame_data,
                             ukm::SourceId source_id);
  void RecordPerFrameHistogramsForAdTagging(const FrameTreeData& ad_frame_data);
  void RecordPerFrameHistogramsForCpuUsage(const FrameTreeData& ad_frame_data);
  void RecordPerFrameHistogramsForHeavyAds(const FrameTreeData& ad_frame_data);

  // Checks to see if a resource is waiting for a navigation in the given
  // frame to commit before it can be processed. If so, call
  // OnResourceDataUpdate for the delayed resource.
  void ProcessOngoingNavigationResource(
      content::NavigationHandle* navigation_handle);

  // Find the FrameTreeData object associated with a given FrameTreeNodeId in
  // |ad_frames_data_storage_|.
  FrameTreeData* FindFrameData(content::FrameTreeNodeId id);

  // When a page has reached its limit of heavy ads interventions, will trigger
  // ads interventions for all ads on the page if appropriate.
  void MaybeTriggerStrictHeavyAdIntervention();

  // Triggers the heavy ad intervention page in the target frame if it is safe
  // to do so on this origin, and the frame meets the criteria to be considered
  // a heavy ad. This first sends an intervention report to every affected
  // frame then loads an error page in the root ad frame. The intervention is
  // carried out asynchronously via TriggerHeavyAdIntervention.
  void MaybeTriggerHeavyAdIntervention(
      content::RenderFrameHost* render_frame_host,
      FrameTreeData* frame_data);

  // Carries out the heavy ad intervention posted asynchronously by
  // MaybeTriggerHeavyAdIntervention.
  void TriggerHeavyAdIntervention(
      content::GlobalRenderFrameHostId render_frame_host_id,
      base::WeakPtr<FrameTreeData> frame_data);

  bool IsBlocklisted(bool report);
  heavy_ad_intervention::HeavyAdBlocklist* GetHeavyAdBlocklist();

  // Maps a frame (by id) to the corresponding FrameInstance. Multiple frame ids
  // can point to the same underlying FrameTreeData. The responsible frame is
  // the top-most frame labeled as an ad in the frame's ancestry, which may be
  // itself. If the frame is not an ad, the id will point to a FrameInstance
  // where FrameInstance::Get() returns nullptr..
  std::map<content::FrameTreeNodeId, FrameInstance> ad_frames_data_;

  // The key of the main frame in `ad_frames_data_`. The main frame gets a
  // different `FrameTreeNode` when a prerendered page is activated.
  content::FrameTreeNodeId main_frame_tree_node_id_;

  // Root ad frames that were deleted while the page was prerendering. Their
  // per-frame metrics are recorded when the page is activated.
  std::vector<std::unique_ptr<FrameTreeData>>
      ad_frames_deleted_in_prerendering_;

  int64_t navigation_id_ = -1;
  bool subresource_filter_is_enabled_ = false;

  // When the observer receives report of a document resource loading for a
  // sub-frame before the sub-frame commit occurs, hold onto the resource
  // request info (delay it) until the sub-frame commits.
  std::map<content::FrameTreeNodeId, mojom::ResourceDataUpdatePtr>
      ongoing_navigation_resources_;

  // Tracks page-level information for the navigation.
  std::unique_ptr<AggregateFrameData> aggregate_frame_data_;

  // Flag denoting that this observer should no longer monitor changes in
  // display state for frames. This prevents us from receiving the updates when
  // the frame elements are being destroyed in the renderer.
  bool process_display_state_updates_ = true;

  base::ScopedObservation<subresource_filter::SubresourceFilterObserverManager,
                          subresource_filter::SubresourceFilterObserver>
      subresource_observation_{this};

  // The tick clock used to get the current time. Can be replaced by tests.
  raw_ptr<const base::TickClock> clock_;

  // Whether the page load currently being observed is a reload of a previous
  // page.
  bool page_load_is_reload_ = false;

  // Stores whether the heavy ad intervention is blocklisted or not for the user
  // on the URL of this page. Incognito Profiles will cause this to be set to
  // true. Used as a cache to avoid checking the blocklist once the page is
  // blocklisted. Once blocklisted, a page load cannot be unblocklisted.
  std::optional<blocklist::BlocklistReason> heavy_ads_blocklist_reason_;

  // Pointer to the HeavyAdService from which the heavy ad blocklist is obtained
  // in production.
  raw_ptr<heavy_ad_intervention::HeavyAdService> heavy_ad_service_;

  // Pointer to HistoryService, which records history of pages visited.
  // This pointer is owned by HistoryServiceFactory singleton.
  raw_ptr<history::HistoryService> history_service_;

  // Trackers for the async tasks querying `history_service_` for ad URL.
  base::CancelableTaskTracker query_ad_url_history_task_tracker_;
  base::CancelableTaskTracker query_ad_url_etld_plus_one_history_task_tracker_;

  ApplicationLocaleGetter application_locale_getter_;

  // Pointer to the blocklist used to throttle the heavy ad intervention. Can
  // be replaced by tests.
  raw_ptr<heavy_ad_intervention::HeavyAdBlocklist> heavy_ad_blocklist_;

  // Whether the heavy ad privacy mitigations feature is enabled.
  const bool heavy_ad_privacy_mitigations_enabled_;

  // Whether or not the metrics for this observer have already been recorded.
  // This can occur if the Chrome app is backgrounded.  If so, we continue to
  // keep track of things for interventions, but don't report anything further.
  bool histograms_recorded_ = false;

  std::unique_ptr<HeavyAdThresholdNoiseProvider>
      heavy_ad_threshold_noise_provider_;

  // The maximum ad density measurements for the page during its lifecycle.
  PageAdDensityTracker page_ad_density_tracker_;

  base::WeakPtrFactory<AdsPageLoadMetricsObserver> ads_weak_factory_{this};
};

}  // namespace page_load_metrics

#endif  // COMPONENTS_PAGE_LOAD_METRICS_BROWSER_OBSERVERS_AD_METRICS_ADS_PAGE_LOAD_METRICS_OBSERVER_H_
