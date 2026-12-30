// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SAFE_BROWSING_MODEL_CLIENT_SIDE_DETECTION_CLIENT_SIDE_DETECTION_HOST_IOS_H_
#define IOS_CHROME_BROWSER_SAFE_BROWSING_MODEL_CLIENT_SIDE_DETECTION_CLIENT_SIDE_DETECTION_HOST_IOS_H_

#import <optional>
#import <string>
#import <vector>

#import "base/memory/raw_ptr.h"
#import "base/memory/raw_ref.h"
#import "base/memory/weak_ptr.h"
#import "base/scoped_observation.h"
#import "base/time/time.h"
#import "base/timer/timer.h"
#import "base/types/expected.h"
#import "components/safe_browsing/core/browser/client_side_detection/client_side_detection_host_base.h"
#import "components/safe_browsing/core/browser/db/database_manager.h"
#import "components/safe_browsing/core/common/client_side_detection_enums.h"
#import "components/safe_browsing/core/common/phishing_classifier/phishing_classifier.h"
#import "components/safe_browsing/core/common/visual_utils.h"
#import "ios/chrome/browser/safe_browsing/model/client_side_detection/client_side_detection_service.h"
#import "ios/chrome/browser/web/model/web_performance_metrics/web_performance_metrics_tab_helper.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_query_manager.h"
#import "ios/web/public/web_state_observer.h"
#import "net/http/http_status_code.h"
#import "ui/gfx/image/image.h"
#import "url/gurl.h"

class PageContextWrapperFactory;
class PrefService;
@class PageContextWrapper;
@class UIImage;

namespace history {
class HistoryService;
}  // namespace history

namespace signin {
class IdentityManager;
}  // namespace signin

namespace web {
class NavigationContext;
}  // namespace web

namespace safe_browsing {

class ClientSideDetectionHostIOSTest;
class IntelligentScanDelegate;
class VerdictCacheManager;

// Host that manages client-side phishing detection for a WebState.
class ClientSideDetectionHostIOS
    : public ClientSideDetectionHostBase,
      public web::WebStateObserver,
      public SafeBrowsingQueryManager::Observer,
      public WebPerformanceMetricsTabHelper::Observer {
 public:
  // Result of decoding a Base64 tab screenshot from `PageContextWrapper`, or
  // the failure status explaining why no screenshot was obtained.
  using DecodedScreenshotResult =
      base::expected<std::string, MultimodalScreenshotCaptureStatus>;

  // Constructs a host instance managing client-side detection for `web_state`.
  // `service`, `cache_manager`, `pref_service`, `identity_manager`, and
  // `history_service` supply required service dependencies.
  // `intelligent_scan_delegate` is optional and may be null if intelligent
  // scanning is unsupported or disabled. `page_context_wrapper_factory` is
  // optional and defaults to `DefaultPageContextWrapperFactory::GetInstance()`
  // if null.
  ClientSideDetectionHostIOS(
      web::WebState* web_state,
      ClientSideDetectionService* service,
      VerdictCacheManager* cache_manager,
      IntelligentScanDelegate* intelligent_scan_delegate,
      PrefService* pref_service,
      signin::IdentityManager* identity_manager,
      history::HistoryService* history_service,
      PageContextWrapperFactory* page_context_wrapper_factory = nullptr);
  ~ClientSideDetectionHostIOS() override;

  ClientSideDetectionHostIOS(const ClientSideDetectionHostIOS&) = delete;
  ClientSideDetectionHostIOS& operator=(const ClientSideDetectionHostIOS&) =
      delete;

  // ClientSideDetectionHostBase overrides:
  GURL GetCurrentUrl() const override;
  ClientSideDetectionFeatureCacheBase* GetFeatureCache() override;
  std::vector<GURL> GetRedirectChain() override;
  credit_card_form::ReferringApp GetReferringApp() const override;
  ChromeUserPopulation GetUserPopulation() override;
  bool IsAccountSignedIn() override;
  bool IsErrorDocument() override;
  void GetInnerText(HostInnerTextCallback callback,
                    InnerTextPurpose purpose) override;
  std::string GetPageTitle() const override;
  // Note: On iOS, the tab screenshot is captured alongside inner text in
  // `GetInnerText()` via `PageContextWrapper` and cached in
  // `intelligent_scan_tab_screenshot_`, rather than being captured here.
  void MaybeCaptureScreenshotAndStartIntelligentScan(
      std::unique_ptr<ClientPhishingRequest> verdict,
      std::optional<bool> did_match_high_confidence_allowlist,
      bool is_invalid_ip,
      std::string inner_text) override;
  void ClassifyPhishingThroughThresholds(
      ClientPhishingRequest* verdict) override;
  void MaybeStartImageEmbedding(
      std::unique_ptr<ClientPhishingRequest> verdict,
      std::optional<bool> did_match_high_confidence_allowlist,
      bool is_invalid_ip,
      PhishingDetectorResult result) override;
  void MaybeRunUserReportCallback() override;
  // Note: `GeminiAntiscamProtectionService` is a desktop/Android MQLS telemetry
  // feature and is not supported on iOS.
  void MaybeStartGeminiAntiscamProtection(
      GURL url,
      ClientSideDetectionType request_type,
      std::optional<bool> did_match_high_confidence_allowlist) override;
  void MaybeStartPreClassification(
      ClientSideDetectionType request_type) override;
  void CancelPendingRequests() override;
  void ShowBlockingPage(
      GURL phishing_url,
      ClientSideDetectionType request_type,
      std::optional<ClientSideDetectionType> cached_request_type,
      std::optional<IntelligentScanVerdict> intelligent_scan_verdict,
      bool is_phishing,
      bool should_show_scam_warning) override;
  void UpdateDebuggingMetadataWithNetworkResult(
      GURL phishing_url,
      net::HttpStatusCode response_code) override;
  // Note: Full multi-hop referrer chain tracking is not yet supported on iOS.
  // This provides a minimal fallback containing only the current event URL and
  // its immediate HTTP referrer.
  void AddReferrerChain(ClientPhishingRequest* verdict) override;
  void CaptureScreenshot(ScreenshotCallback callback) override;
  visual_utils::CanExtractVisualFeaturesResult
  DetermineVisualFeaturesExtraction() override;
  void OnVisualClassificationEarlyReturn(
      VisualClassificationEarlyReturnReason reason) override;

  // web::WebStateObserver implementation:
  void DidFinishNavigation(web::WebState* web_state,
                           web::NavigationContext* navigation_context) override;
  void PageLoaded(
      web::WebState* web_state,
      web::PageLoadCompletionStatus load_completion_status) override;
  void WebStateDestroyed(web::WebState* web_state) override;

  // `SafeBrowsingQueryManager::Observer` implementation:
  void SafeBrowsingAsyncQueryFinished(
      const SafeBrowsingQueryManager::QueryData& query_data) override;
  void SafeBrowsingQueryManagerDestroyed(
      SafeBrowsingQueryManager* manager) override;

  // Simulates visual classification completion for testing by bypassing UI
  // snapshotting and asynchronous ML inference (`PhishingClassifier`).
  // Synthesizes the provided `visual_scores` into a `ClientPhishingRequest`
  // verdict and feeds it directly into `OnClassificationDone()`. Cancels any
  // pending stabilization timer and resolves `last_request_type()` if
  // unspecified.
  void OnVisualClassificationDoneForTesting(
      const GURL& url,
      const std::vector<double>& visual_scores);

  // Sets whether the local resource / localhost pre-classification check should
  // be bypassed for testing.
  static void SetBypassLocalResourceCheckForTesting(bool bypass);

 private:
  friend class ClientSideDetectionHostIOSTest;

  // Tracks which fallback `PageContextWrapper` request, if any, is in flight.
  enum class InFlightFallbackType {
    kNone,
    kScreenshot,
    kInnerText,
  };

  // WebPerformanceMetricsTabHelper::Observer implementation:
  void OnFirstContentfulPaint(WebPerformanceMetricsTabHelper* tab_helper,
                              double first_contentful_paint) override;

  // Ensures observation of `WebPerformanceMetricsTabHelper` for FCP signals.
  void EnsureObservingMetricsHelper();

  // Ensures observation of `SafeBrowsingQueryManager` for real-time check
  // signals.
  void EnsureObservingQueryManager();

  // Checks if page load and FCP conditions are met to start stabilization
  // timer.
  void MaybeTriggerClassification();

  // Initiates model trigger pre-classification after stabilization delay.
  void TriggerClassificationAfterDelay();

  // Starts the pre-classification check and eventually classification.
  void MaybeStartClassification(const GURL& url);

  // Records the pre-classification check result to histograms and updates the
  // feature cache if Enhanced Protection is enabled. This serves a similar
  // purpose to content's
  // `ClientSideDetectionHost::ShouldClassifyUrlRequest::`
  // `DontClassifyForPhishing()`.
  // It differs from the base class's
  // `RecordPreClassificationCheckResultWithAndWithoutSuffix()` which only
  // handles histogram recording.
  void RecordPreClassificationCheckResult(const GURL& url,
                                          PreClassificationCheckResult reason);

  // Callback invoked when CSD allowlist lookup completes. Initiates
  // high-confidence allowlist check if the CSD allowlist did not match.
  void OnAllowlistCheckDone(const GURL& url, bool match_allowlist);

  // Callback invoked when High-Confidence allowlist lookup completes. Evaluates
  // allowlist results and logs duration metrics.
  void OnHighConfidenceAllowlistCheckDone(
      const GURL& url,
      base::TimeTicks check_start_time,
      bool url_on_high_confidence_allowlist,
      std::optional<SafeBrowsingDatabaseManager::
                        HighConfidenceAllowlistCheckLoggingDetails>
          logging_details);

  // Evaluates sampling, cache hit, and report limit checks after allowlist
  // validation before triggering snapshot extraction and visual classification.
  void ContinueClassificationAfterAllowlistChecks(
      const GURL& url,
      PreClassificationCheckResult phishing_reason);

  // Returns whether pre-classification should stop based on the behavioral
  // trigger sampling rate.
  bool ShouldStopAtPreClassification();

  // Handles visual classification early returns by resetting CSD running state
  // and recording the early return reason histogram.
  void HandleVisualClassificationEarlyReturn(
      VisualClassificationEarlyReturnReason reason);

  // Callback invoked when `SnapshotTabHelper` produces a snapshot of the page.
  void OnSnapshotReceived(const GURL& url, UIImage* ui_image);

  // Forwards a completed visual classification to the base class together
  // with the pre-classification state (`send_sample_ping_`,
  // `did_match_high_confidence_allowlist_`) held by this host.
  void OnClassificationDone(const GURL& url,
                            const gfx::Image& image,
                            ClientSideDetectionType request_type,
                            base::TimeTicks classification_start_time,
                            const ClientPhishingRequest& verdict,
                            PhishingClassifier::Result result);

  // Callback invoked when `PageContextWrapper` completes inner text and/or
  // tab screenshot extraction.
  void OnPageContextExtracted(
      bool should_capture_screenshot,
      base::TimeTicks start_time,
      std::string inner_text,
      std::optional<DecodedScreenshotResult> screenshot_result);

  // Starts a snapshot-only `PageContextWrapper` fallback request after primary
  // inner text extraction failed with `kInnerTextError`.
  void CaptureFallbackScreenshot(base::TimeTicks primary_start_time);

  // Starts an inner-text-only `PageContextWrapper` fallback request after
  // primary extraction failed with `kScreenshotError`.
  void CaptureFallbackInnerText(base::TimeTicks primary_start_time);

  // Records `kCancelled` in the active fallback histogram if a fallback
  // `PageContextWrapper` request is currently in flight, and clears the
  // in-flight fallback state.
  void RecordFallbackCancelledIfInFlight();

  // Associated WebState.
  raw_ptr<web::WebState> web_state_ = nullptr;

  // Reference to the service.
  raw_ptr<ClientSideDetectionService> service_ = nullptr;

  // Reference to the identity manager.
  raw_ptr<signin::IdentityManager> identity_manager_ = nullptr;

  // In-flight callback for inner text extraction.
  HostInnerTextCallback pending_inner_text_callback_;

  // Tracks which fallback `PageContextWrapper` request, if any, is in flight.
  InFlightFallbackType in_flight_fallback_type_ = InFlightFallbackType::kNone;

  // Raw PNG bytes of the tab screenshot extracted alongside inner text for
  // multimodal intelligent scan, and the corresponding capture status.
  std::optional<std::string> intelligent_scan_tab_screenshot_;
  std::optional<MultimodalScreenshotCaptureStatus>
      intelligent_scan_screenshot_capture_status_;

  // `PageContextWrapper` for inner text extraction.
  __strong PageContextWrapper* page_context_wrapper_ = nil;

  // Factory used to create `PageContextWrapper` instances.
  const raw_ref<PageContextWrapperFactory> page_context_wrapper_factory_;

  bool is_preclassifying_ = false;
  bool is_page_loaded_ = false;
  bool is_fcp_received_ = false;
  bool is_error_page_ = false;
  std::optional<bool> did_match_high_confidence_allowlist_;
  bool send_sample_ping_ = false;
  base::OneShotTimer stabilization_timer_;

  base::ScopedObservation<WebPerformanceMetricsTabHelper,
                          WebPerformanceMetricsTabHelper::Observer>
      metrics_helper_observation_{this};

  base::ScopedObservation<SafeBrowsingQueryManager,
                          SafeBrowsingQueryManager::Observer>
      query_manager_observation_{this};

  // Invalidation factory dedicated to inner text extraction callbacks.
  base::WeakPtrFactory<ClientSideDetectionHostIOS> inner_text_weak_factory_{
      this};

  base::WeakPtrFactory<ClientSideDetectionHostIOS> weak_ptr_factory_{this};
};

}  // namespace safe_browsing

#endif  // IOS_CHROME_BROWSER_SAFE_BROWSING_MODEL_CLIENT_SIDE_DETECTION_CLIENT_SIDE_DETECTION_HOST_IOS_H_
