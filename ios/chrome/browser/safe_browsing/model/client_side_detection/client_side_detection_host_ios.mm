// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/safe_browsing/model/client_side_detection/client_side_detection_host_ios.h"

#import <UIKit/UIKit.h>

#import <algorithm>

#import "base/base64.h"
#import "base/check.h"
#import "base/command_line.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/metrics/histogram_functions.h"
#import "base/notreached.h"
#import "base/rand_util.h"
#import "base/strings/strcat.h"
#import "base/strings/utf_string_conversions.h"
#import "components/prefs/pref_service.h"
#import "components/safe_browsing/core/browser/client_side_detection/intelligent_scan_delegate/intelligent_scan_delegate.h"
#import "components/safe_browsing/core/browser/db/allowlist_checker_client.h"
#import "components/safe_browsing/core/browser/db/database_manager.h"
#import "components/safe_browsing/core/browser/sync/safe_browsing_primary_account_token_fetcher.h"
#import "components/safe_browsing/core/browser/verdict_cache_manager.h"
#import "components/safe_browsing/core/common/client_side_detection_enums.h"
#import "components/safe_browsing/core/common/features.h"
#import "components/safe_browsing/core/common/phishing_classifier/phishing_classifier.h"
#import "components/safe_browsing/core/common/phishing_classifier/scorer.h"
#import "components/safe_browsing/core/common/safe_browsing_prefs.h"
#import "components/safe_browsing/core/common/safebrowsing_switches.h"
#import "components/safe_browsing/core/common/threat_enums.h"
#import "components/safe_browsing/core/common/visual_utils.h"
#import "components/safe_browsing/ios/browser/client_side_detection/client_side_detection_feature_cache.h"
#import "components/safe_browsing/ios/browser/safe_browsing_url_allow_list.h"
#import "components/security_interstitials/core/unsafe_resource.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/default_page_context_wrapper_factory.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_config.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_factory.h"
#import "ios/chrome/browser/safe_browsing/model/client_side_detection/client_side_detection_service.h"
#import "ios/chrome/browser/safe_browsing/model/user_population_helper.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/snapshots/model/snapshot_tab_helper.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_service.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_tab_helper.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_unsafe_resource_container.h"
#import "ios/web/public/browser_state.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/web_state.h"
#import "net/base/ip_address.h"
#import "net/base/url_util.h"
#import "ui/display/screen.h"
#import "ui/gfx/image/image.h"
#import "url/url_constants.h"

namespace safe_browsing {

namespace {
// Delay before initiating snapshot and classification to allow page to settle.
constexpr base::TimeDelta kStabilizationDelay = base::Milliseconds(750);

// Whether local resource / localhost checks should be bypassed for testing.
bool g_bypass_local_resource_check_for_testing = false;

// Returns true if the CSD allowlist check should be bypassed based on for
// `request_type` or command-line switch state.
bool ShouldSkipCSDAllowlist(ClientSideDetectionType request_type) {
  // If we get a suspicious verdict from RTLookupResponse, we should get a
  // second opinion on CSD side, so we skip the allowlist. If we get an
  // explicit request to send a report from the user, we skip the allowlist.
  // We also check the command line flag if the allowlist should be skipped.
  return request_type == ClientSideDetectionType::FORCE_REQUEST ||
         request_type == ClientSideDetectionType::USER_REPORT ||
         base::CommandLine::ForCurrentProcess()->HasSwitch(
             switches::kSkipCSDAllowlistOnPreclassification);
}

// Creates and configures a `PageContextWrapper` with `block_unsafe_pages`
// disabled so Safe Browsing still extracts inner text and multimodal
// screenshots on pages with bypassed SSL or Safe Browsing warnings.
PageContextWrapper* CreateConfiguredPageContextWrapper(
    web::WebState* web_state,
    PageContextWrapperFactory& factory,
    bool should_get_inner_text,
    bool should_get_snapshot,
    base::OnceCallback<void(PageContextWrapperCallbackResponse)> callback) {
  CHECK(web_state);
  PageContextWrapper* wrapper = factory.Create(
      web_state,
      PageContextWrapperConfigBuilder().SetBlockUnsafePages(false).Build(),
      std::move(callback));
  if (should_get_inner_text) {
    [wrapper setShouldGetInnerText:YES];
  }
  if (should_get_snapshot) {
    [wrapper setShouldGetSnapshot:YES];
  }
  return wrapper;
}

// Decodes the Base64 tab screenshot from `response` and returns the decoded
// bytes on success or the corresponding `MultimodalScreenshotCaptureStatus` on
// failure.
ClientSideDetectionHostIOS::DecodedScreenshotResult ExtractTabScreenshot(
    const PageContextWrapperCallbackResponse& response) {
  if (!response.has_value() || !response.value()) {
    return base::unexpected(
        MultimodalScreenshotCaptureStatus::kPageContextFailed);
  }
  if (!response.value()->has_tab_screenshot()) {
    return base::unexpected(
        MultimodalScreenshotCaptureStatus::kSnapshotMissing);
  }
  std::string decoded_screenshot;
  if (base::Base64Decode(response.value()->tab_screenshot(),
                         &decoded_screenshot) &&
      !decoded_screenshot.empty()) {
    return decoded_screenshot;
  }
  return base::unexpected(
      MultimodalScreenshotCaptureStatus::kBase64DecodeFailed);
}

// Maps the fallback `PageContextWrapper` outcome to
// `IOSFallbackScreenshotCaptureStatus` for UMA logging.
IOSFallbackScreenshotCaptureStatus ToFallbackScreenshotCaptureStatus(
    const PageContextWrapperCallbackResponse& response,
    const ClientSideDetectionHostIOS::DecodedScreenshotResult&
        screenshot_result) {
  if (screenshot_result.has_value()) {
    return IOSFallbackScreenshotCaptureStatus::kSuccess;
  }
  if (response.has_value() && response.value()) {
    switch (screenshot_result.error()) {
      case MultimodalScreenshotCaptureStatus::kSnapshotMissing:
        return IOSFallbackScreenshotCaptureStatus::kSnapshotMissing;
      case MultimodalScreenshotCaptureStatus::kBase64DecodeFailed:
        return IOSFallbackScreenshotCaptureStatus::kBase64DecodeFailed;
      case MultimodalScreenshotCaptureStatus::kSuccess:
      case MultimodalScreenshotCaptureStatus::kTabNotVisibleOrUrlChanged:
      case MultimodalScreenshotCaptureStatus::kRenderWidgetHostViewUnavailable:
      case MultimodalScreenshotCaptureStatus::kCopyFromSurfaceFailed:
      case MultimodalScreenshotCaptureStatus::kEmptyBitmap:
      case MultimodalScreenshotCaptureStatus::kEncodingFailed:
      case MultimodalScreenshotCaptureStatus::kWebStateUnavailable:
      case MultimodalScreenshotCaptureStatus::kPageContextFailed:
      case MultimodalScreenshotCaptureStatus::kCopyFromSurfaceTimedOut:
        return IOSFallbackScreenshotCaptureStatus::kOtherError;
    }
    NOTREACHED();
  }
  if (response.has_value()) {
    return IOSFallbackScreenshotCaptureStatus::kOtherError;
  }
  switch (response.error()) {
    case PageContextWrapperError::kScreenshotError:
      return IOSFallbackScreenshotCaptureStatus::kScreenshotError;
    case PageContextWrapperError::kForceDetachError:
      return IOSFallbackScreenshotCaptureStatus::kForceDetachError;
    case PageContextWrapperError::kTimeout:
      return IOSFallbackScreenshotCaptureStatus::kTimeout;
    case PageContextWrapperError::kPageNotExtractableError:
      return IOSFallbackScreenshotCaptureStatus::kPageNotExtractableError;
    case PageContextWrapperError::kGenericError:
      return IOSFallbackScreenshotCaptureStatus::kGenericError;
    case PageContextWrapperError::kPageUnsafeError:
    case PageContextWrapperError::kAPCError:
    case PageContextWrapperError::kPDFDataError:
    case PageContextWrapperError::kInnerTextError:
      return IOSFallbackScreenshotCaptureStatus::kOtherError;
  }
  NOTREACHED();
}

// Maps the fallback inner-text `PageContextWrapper` outcome to
// `IOSFallbackInnerTextCaptureStatus` for UMA logging.
IOSFallbackInnerTextCaptureStatus ToFallbackInnerTextCaptureStatus(
    const PageContextWrapperCallbackResponse& response,
    const std::string& inner_text) {
  if (response.has_value() && response.value()) {
    return (response.value()->has_inner_text() && !inner_text.empty())
               ? IOSFallbackInnerTextCaptureStatus::kSuccess
               : IOSFallbackInnerTextCaptureStatus::kInnerTextMissing;
  }
  if (response.has_value()) {
    return IOSFallbackInnerTextCaptureStatus::kOtherError;
  }
  switch (response.error()) {
    case PageContextWrapperError::kInnerTextError:
      return IOSFallbackInnerTextCaptureStatus::kInnerTextError;
    case PageContextWrapperError::kForceDetachError:
      return IOSFallbackInnerTextCaptureStatus::kForceDetachError;
    case PageContextWrapperError::kTimeout:
      return IOSFallbackInnerTextCaptureStatus::kTimeout;
    case PageContextWrapperError::kPageNotExtractableError:
      return IOSFallbackInnerTextCaptureStatus::kPageNotExtractableError;
    case PageContextWrapperError::kGenericError:
      return IOSFallbackInnerTextCaptureStatus::kGenericError;
    case PageContextWrapperError::kPageUnsafeError:
    case PageContextWrapperError::kScreenshotError:
    case PageContextWrapperError::kAPCError:
    case PageContextWrapperError::kPDFDataError:
      return IOSFallbackInnerTextCaptureStatus::kOtherError;
  }
  NOTREACHED();
}

}  // namespace

#pragma mark - Public

ClientSideDetectionHostIOS::ClientSideDetectionHostIOS(
    web::WebState* web_state,
    ClientSideDetectionService* service,
    VerdictCacheManager* cache_manager,
    IntelligentScanDelegate* intelligent_scan_delegate,
    PrefService* pref_service,
    signin::IdentityManager* identity_manager,
    history::HistoryService* history_service,
    PageContextWrapperFactory* page_context_wrapper_factory)
    : ClientSideDetectionHostBase(
          service ? service->GetWeakPtr() : nullptr,
          cache_manager,
          intelligent_scan_delegate,
          pref_service,
          identity_manager
              ? std::make_unique<SafeBrowsingPrimaryAccountTokenFetcher>(
                    identity_manager)
              : nullptr,
          history_service,
          web_state ? web_state->GetBrowserState()->IsOffTheRecord() : false),
      web_state_(web_state),
      service_(service),
      identity_manager_(identity_manager),
      page_context_wrapper_factory_(
          page_context_wrapper_factory
              ? *page_context_wrapper_factory
              : DefaultPageContextWrapperFactory::GetInstance()) {
  CHECK(web_state_);
  web_state_->AddObserver(this);
  EnsureObservingQueryManager();
}

ClientSideDetectionHostIOS::~ClientSideDetectionHostIOS() {
  if (web_state_) {
    web_state_->RemoveObserver(this);
  }
  CancelPendingRequests();
}

#pragma mark - ClientSideDetectionHostBase

GURL ClientSideDetectionHostIOS::GetCurrentUrl() const {
  return web_state_ ? web_state_->GetLastCommittedURL() : GURL();
}

ClientSideDetectionFeatureCacheBase*
ClientSideDetectionHostIOS::GetFeatureCache() {
  if (!web_state_) {
    return nullptr;
  }

  // This does nothing if the cache already exists.
  ClientSideDetectionFeatureCache::CreateForWebState(web_state_);
  return ClientSideDetectionFeatureCache::FromWebState(web_state_);
}

std::vector<GURL> ClientSideDetectionHostIOS::GetRedirectChain() {
  if (!web_state_) {
    return std::vector<GURL>();
  }

  SafeBrowsingTabHelper* sb_tab_helper =
      SafeBrowsingTabHelper::FromWebState(web_state_);
  if (!sb_tab_helper) {
    return std::vector<GURL>();
  }

  return sb_tab_helper->GetRedirectChain();
}

credit_card_form::ReferringApp ClientSideDetectionHostIOS::GetReferringApp()
    const {
  return credit_card_form::kNoReferringApp;
}

ChromeUserPopulation ClientSideDetectionHostIOS::GetUserPopulation() {
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state_->GetBrowserState());
  return GetUserPopulationForProfile(profile);
}

bool ClientSideDetectionHostIOS::IsAccountSignedIn() {
  return identity_manager_ &&
         identity_manager_->HasPrimaryAccount(signin::ConsentLevel::kSignin);
}

bool ClientSideDetectionHostIOS::IsErrorDocument() {
  return is_error_page_ || web_state_->IsCrashed();
}

void ClientSideDetectionHostIOS::GetInnerText(HostInnerTextCallback callback,
                                              InnerTextPurpose purpose) {
  // TODO(crbug.com/595941785): Delayed second FORCE_REQUEST pings are only
  // enabled on Desktop and Android.
  CHECK(purpose == InnerTextPurpose::kIntelligentScan);
  intelligent_scan_tab_screenshot_.reset();
  intelligent_scan_screenshot_capture_status_.reset();
  if (!web_state_) {
    std::move(callback).Run("");
    return;
  }

  if (pending_inner_text_callback_) {
    RecordFallbackCancelledIfInFlight();
    inner_text_weak_factory_.InvalidateWeakPtrs();
    page_context_wrapper_ = nil;
    std::move(pending_inner_text_callback_).Run("");
  }
  pending_inner_text_callback_ = std::move(callback);

  const bool should_capture_screenshot =
      ShouldCaptureScreenshotForIntelligentScan();
  const base::TimeTicks start_time = tick_clock()->NowTicks();
  auto completion_callback = base::BindOnce(
      [](base::WeakPtr<ClientSideDetectionHostIOS> weak_host,
         bool should_capture_screenshot, base::TimeTicks start_time,
         PageContextWrapperCallbackResponse response) {
        if (!weak_host) {
          return;
        }
        // `PageContextWrapper` drops both fields whenever either requested task
        // fails, so retry once with the surviving single task when multimodal
        // screenshot capture is enabled, leaving shared errors (e.g.,
        // `kForceDetachError`, `kTimeout`) unchanged.
        if (should_capture_screenshot && !response.has_value() &&
            weak_host->web_state_) {
          if (response.error() == PageContextWrapperError::kInnerTextError) {
            weak_host->CaptureFallbackScreenshot(start_time);
            return;
          }
          if (response.error() == PageContextWrapperError::kScreenshotError) {
            weak_host->CaptureFallbackInnerText(start_time);
            return;
          }
        }
        std::string inner_text;
        if (response.has_value() && response.value() &&
            response.value()->has_inner_text()) {
          inner_text = std::move(*response.value()->mutable_inner_text());
        }
        std::optional<DecodedScreenshotResult> screenshot_result;
        if (should_capture_screenshot) {
          screenshot_result = ExtractTabScreenshot(response);
        }
        weak_host->OnPageContextExtracted(should_capture_screenshot, start_time,
                                          std::move(inner_text),
                                          std::move(screenshot_result));
      },
      inner_text_weak_factory_.GetWeakPtr(), should_capture_screenshot,
      start_time);
  // Hold a local strong reference so synchronous early-failure callbacks that
  // clear `page_context_wrapper_` cannot release `wrapper` mid-call.
  PageContextWrapper* wrapper = CreateConfiguredPageContextWrapper(
      web_state_, *page_context_wrapper_factory_,
      /*should_get_inner_text=*/true, should_capture_screenshot,
      std::move(completion_callback));
  page_context_wrapper_ = wrapper;
  [wrapper populatePageContextFieldsAsync];
}

std::string ClientSideDetectionHostIOS::GetPageTitle() const {
  if (!web_state_ || !web_state_->GetNavigationManager()) {
    return std::string();
  }
  // Use `NavigationItem::GetTitle()` rather than `WebState::GetTitle()` to
  // avoid falling back to a URL-synthesized display title.
  web::NavigationItem* item =
      web_state_->GetNavigationManager()->GetLastCommittedItem();
  if (!item) {
    return std::string();
  }
  return base::UTF16ToUTF8(item->GetTitle());
}

void ClientSideDetectionHostIOS::MaybeCaptureScreenshotAndStartIntelligentScan(
    std::unique_ptr<ClientPhishingRequest> verdict,
    std::optional<bool> did_match_high_confidence_allowlist,
    bool is_invalid_ip,
    std::string inner_text) {
  // On iOS, the screenshot is already captured alongside inner text in
  // `GetInnerText()` via `PageContextWrapper`, so this method only consumes the
  // cached screenshot rather than triggering a new capture.
  std::optional<std::string> tab_screenshot =
      std::move(intelligent_scan_tab_screenshot_);
  intelligent_scan_tab_screenshot_.reset();
  std::optional<MultimodalScreenshotCaptureStatus> screenshot_status =
      intelligent_scan_screenshot_capture_status_;
  intelligent_scan_screenshot_capture_status_.reset();

  if (ShouldCaptureScreenshotForIntelligentScan()) {
    MultimodalScreenshotCaptureStatus status;
    if (!web_state_) {
      tab_screenshot.reset();
      status = MultimodalScreenshotCaptureStatus::kWebStateUnavailable;
    } else if (screenshot_status.has_value()) {
      status = *screenshot_status;
    } else {
      tab_screenshot.reset();
      status = MultimodalScreenshotCaptureStatus::kSnapshotMissing;
    }
    base::UmaHistogramEnumeration(
        "SBClientPhishing.Multimodal.ScreenshotCaptureStatus", status);
  } else {
    tab_screenshot.reset();
  }
  StartIntelligentScan(std::move(verdict), did_match_high_confidence_allowlist,
                       is_invalid_ip, std::move(inner_text),
                       std::move(tab_screenshot));
}

void ClientSideDetectionHostIOS::ClassifyPhishingThroughThresholds(
    ClientPhishingRequest* verdict) {
  DCHECK(service_);
  service_->ClassifyPhishingThroughThresholds(verdict);
}

void ClientSideDetectionHostIOS::MaybeStartImageEmbedding(
    std::unique_ptr<ClientPhishingRequest> verdict,
    std::optional<bool> did_match_high_confidence_allowlist,
    bool is_invalid_ip,
    safe_browsing::PhishingDetectorResult result) {
  StartBrowserSideImageEmbedding(std::move(verdict),
                                 did_match_high_confidence_allowlist,
                                 is_invalid_ip, result);
}

void ClientSideDetectionHostIOS::MaybeRunUserReportCallback() {
  // TODO(crbug.com/502615476): Implement user report callback.
}

void ClientSideDetectionHostIOS::MaybeStartGeminiAntiscamProtection(
    GURL url,
    ClientSideDetectionType request_type,
    std::optional<bool> did_match_high_confidence_allowlist) {
  // No-op on iOS for now.
}

void ClientSideDetectionHostIOS::MaybeStartPreClassification(
    ClientSideDetectionType request_type) {
  if (!web_state_) {
    return;
  }

  if (base::FeatureList::IsEnabled(kClientSideDetectionKillswitch)) {
    MaybeRunUserReportCallback();
    return;
  }

  if (request_type != ClientSideDetectionType::USER_REPORT &&
      !IsEnhancedProtectionEnabled() &&
      base::FeatureList::IsEnabled(kClientSideDetectionOnlyESBClassification)) {
    return;
  }

  if (is_preclassifying_ || is_classifying() || is_csd_running()) {
    if (base::FeatureList::IsEnabled(kClientSideDetectionTierSystem)) {
      if (!NewRequestTypeTierHigher(request_type)) {
        base::UmaHistogramExactLinear(
            base::StrCat({"SBClientPhishing.BlockingRequestType.",
                          GetRequestTypeName(request_type)}),
            last_request_type(), ClientSideDetectionType_MAX + 1);
        return;
      }
    }
    CancelPendingRequests();
  }

  if (!service_) {
    if (request_type == ClientSideDetectionType::USER_REPORT) {
      MaybeRunUserReportCallback();
    }
    return;
  }

  is_preclassifying_ = true;
  set_last_request_type(request_type);
  set_last_committed_url(request_type, web_state_->GetLastCommittedURL());

  LogClientSideDetectionEvent(
      ClientSideDetectionEvent::kTriggerStartsPreClassification, request_type);

  MaybeStartClassification(web_state_->GetLastCommittedURL());
}

void ClientSideDetectionHostIOS::CancelPendingRequests() {
  weak_ptr_factory_.InvalidateWeakPtrs();
  CancelBrowserSideClassification();
  is_preclassifying_ = false;
  set_is_classifying(false);
  set_is_csd_running(false);
  RecordFallbackCancelledIfInFlight();
  inner_text_weak_factory_.InvalidateWeakPtrs();
  pending_inner_text_callback_.Reset();
  intelligent_scan_tab_screenshot_.reset();
  intelligent_scan_screenshot_capture_status_.reset();
  page_context_wrapper_ = nil;
  ClientSideDetectionHostBase::CancelPendingRequests();
}

void ClientSideDetectionHostIOS::ShowBlockingPage(
    GURL phishing_url,
    safe_browsing::ClientSideDetectionType request_type,
    std::optional<safe_browsing::ClientSideDetectionType> cached_request_type,
    std::optional<safe_browsing::IntelligentScanVerdict>
        intelligent_scan_verdict,
    bool is_phishing,
    bool should_show_scam_warning) {
  if (!web_state_ || !web_state_->GetNavigationManager() ||
      !kCsdEnforceIos.Get()) {
    return;
  }

  // Canonicalize `phishing_url` to match `SafeBrowsingTabHelper` (which runs
  // `GetCanonicalizedUrl()` before querying `SafeBrowsingUrlAllowList` and
  // matching stored `UnsafeResource` entries on reload). Without this, hosts
  // whose canonical form differs (such as trailing-dot hostnames like
  // `evil.com.`) both miss prior URL-based bypasses and fail to match the
  // stored resource/pending decision on reload, causing a reload loop.
  const GURL canonical_url =
      SafeBrowsingTabHelper::GetCanonicalizedUrl(phishing_url);

  // Suppress re-prompting if the user already bypassed a Safe Browsing warning
  // on this origin in this tab, matching Desktop/Android's
  // `BaseUIManager::IsAllowlisted()` suppression behavior (checking the URL
  // directly rather than the redirect chain). This prevents both
  // double-prompting after bypassing a URL-based warning and an infinite reload
  // loop after bypassing a CSD/SLAMS warning.
  SafeBrowsingUrlAllowList* allow_list =
      SafeBrowsingUrlAllowList::FromWebState(web_state_);
  if (allow_list && allow_list->AreUnsafeNavigationsAllowed(canonical_url)) {
    // Refund consumed SLAMS quota when a dangerous scam verdict is suppressed
    // so browsing a bypassed origin does not exhaust the user's non-warning
    // budget, without emitting false warning-shown metrics (`kWarningShown` or
    // `ServerSideModelQuotaCountOnScamWarningShown`).
    if (should_show_scam_warning && intelligent_scan_verdict.has_value() &&
        GetIntelligentScanDelegate()) {
      GetIntelligentScanDelegate()->RefundIntelligentScanQuota();
    }
    return;
  }

  LogClientSideDetectionEvent(ClientSideDetectionEvent::kWarningShown,
                              request_type);

  security_interstitials::UnsafeResource resource;
  resource.url = canonical_url;
  resource.original_url = canonical_url;
  resource.navigation_url = canonical_url;
  resource.threat_source = safe_browsing::ThreatSource::CLIENT_SIDE_DETECTION;
  resource.is_from_notification_permission_prompt =
      cached_request_type.value_or(request_type) ==
      safe_browsing::ClientSideDetectionType::NOTIFICATION_PERMISSION_PROMPT;
  resource.weak_web_state = web_state_->GetWeakPtr();
  // When we present a scam warning, we want to add separate interstitial
  // metrics to track specifics.
  if (should_show_scam_warning && intelligent_scan_verdict.has_value()) {
    resource.threat_subtype = GetThreatSubtype(*intelligent_scan_verdict);
    if (GetIntelligentScanDelegate()) {
      GetIntelligentScanDelegate()->OnScamWarningShown();
    }
  }
  resource.threat_type =
      GetBlockingPageThreatType(is_phishing, resource.threat_subtype);

  if (allow_list) {
    allow_list->AddPendingUnsafeNavigationDecision(resource.url,
                                                   resource.threat_type);
  }

  SafeBrowsingUnsafeResourceContainer* container =
      SafeBrowsingUnsafeResourceContainer::FromWebState(web_state_);
  // The unsafe resource container should always be present. If it's not, then
  // the reload will not trigger an interstitial.
  DCHECK(container);
  container->StoreMainFrameUnsafeResource(resource);

  web_state_->GetNavigationManager()->Reload(web::ReloadType::NORMAL,
                                             /*check_for_repost=*/false);
}

void ClientSideDetectionHostIOS::UpdateDebuggingMetadataWithNetworkResult(
    GURL phishing_url,
    net::HttpStatusCode response_code) {
  if (web_state_) {
    ClientSideDetectionFeatureCacheBase* feature_cache = GetFeatureCache();
    if (feature_cache) {
      LoginReputationClientRequest::DebuggingMetadata* debugging_metadata =
          feature_cache->GetOrCreateDebuggingMetadataForURL(phishing_url);
      if (debugging_metadata) {
        debugging_metadata->set_network_result(response_code);
      }
    }
  }
}

void ClientSideDetectionHostIOS::AddReferrerChain(
    safe_browsing::ClientPhishingRequest* verdict) {
  if (!verdict || !web_state_ || !web_state_->GetNavigationManager()) {
    return;
  }

  if (!IsEnhancedProtectionEnabled()) {
    return;
  }

  web::NavigationItem* item =
      web_state_->GetNavigationManager()->GetLastCommittedItem();
  if (!item) {
    return;
  }

  safe_browsing::ReferrerChainEntry* entry = verdict->add_referrer_chain();
  entry->set_url(verdict->url());
  entry->set_type(safe_browsing::ReferrerChainEntry::EVENT_URL);

  if (!item->GetReferrer().url.is_empty()) {
    entry->set_referrer_url(item->GetReferrer().url.spec());
  }
}

#pragma mark - web::WebStateObserver

void ClientSideDetectionHostIOS::DidFinishNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  if (navigation_context->HasCommitted() &&
      !navigation_context->IsSameDocument()) {
    if (is_csd_running()) {
      base::UmaHistogramExactLinear(
          "SBClientPhishing.ClientSideDetection.InterruptedByNavigation",
          last_request_type(), ClientSideDetectionType_MAX + 1);
    }
    CancelPendingRequests();
    set_last_request_type(
        ClientSideDetectionType::CLIENT_SIDE_DETECTION_TYPE_UNSPECIFIED);
    set_should_send_as_force_request(false);
    set_trigger_model_request_sent_as_force_request(false);
    clear_clipboard_extracted_data();

    MaybeRunUserReportCallback();

    set_current_url(navigation_context->GetUrl());
    is_page_loaded_ = false;
    is_fcp_received_ = false;
    is_error_page_ = navigation_context->GetError() != nullptr;
    did_match_high_confidence_allowlist_ = std::nullopt;
    send_sample_ping_ = false;
    stabilization_timer_.Stop();
    EnsureObservingMetricsHelper();
    EnsureObservingQueryManager();
  }
}

void ClientSideDetectionHostIOS::PageLoaded(
    web::WebState* web_state,
    web::PageLoadCompletionStatus load_completion_status) {
  if (load_completion_status == web::PageLoadCompletionStatus::SUCCESS) {
    EnsureObservingMetricsHelper();
    is_page_loaded_ = true;
    MaybeTriggerClassification();
  }
}

void ClientSideDetectionHostIOS::WebStateDestroyed(web::WebState* web_state) {
  query_manager_observation_.Reset();
  metrics_helper_observation_.Reset();
  CancelPendingRequests();
  stabilization_timer_.Stop();
  web_state_->RemoveObserver(this);
  web_state_ = nullptr;
}

#pragma mark - SafeBrowsingQueryManager::Observer

void ClientSideDetectionHostIOS::SafeBrowsingAsyncQueryFinished(
    const SafeBrowsingQueryManager::QueryData& query_data) {
  // Ensure the completed query matches the current main-frame URL or is part of
  // its redirect chain before evaluating force-request verdicts.
  if (query_data.query->url != GetCurrentUrl() &&
      !std::ranges::contains(GetRedirectChain(), query_data.query->url)) {
    return;
  }
  OnAsyncSafeBrowsingCheckCompleted();
}

void ClientSideDetectionHostIOS::SafeBrowsingQueryManagerDestroyed(
    SafeBrowsingQueryManager* manager) {
  DCHECK(query_manager_observation_.IsObservingSource(manager));
  query_manager_observation_.Reset();
}

#pragma mark - Testing

void ClientSideDetectionHostIOS::
    OnVisualClassificationDoneForTesting(  // IN-TEST
        const GURL& url,
        const std::vector<double>& visual_scores) {
  stabilization_timer_.Stop();
  set_current_url(url);

  ClientSideDetectionType request_type = last_request_type();
  if (request_type ==
      ClientSideDetectionType::CLIENT_SIDE_DETECTION_TYPE_UNSPECIFIED) {
    if (should_send_as_force_request() || HasForceRequestFromRtUrlLookup()) {
      request_type = ClientSideDetectionType::FORCE_REQUEST;
    } else {
      request_type = ClientSideDetectionType::TRIGGER_MODELS;
    }
    set_last_request_type(request_type);
  }

  ClientPhishingRequest verdict;
  verdict.set_url(url.spec());
  verdict.set_client_score(0.0);
  verdict.set_is_phishing(false);

  Scorer* scorer = service_ ? service_->GetScorer() : nullptr;

  for (size_t i = 0; i < visual_scores.size(); i++) {
    ClientPhishingRequest::CategoryScore* category =
        verdict.add_tflite_model_scores();
    if (scorer && i < static_cast<size_t>(scorer->tflite_thresholds().size())) {
      category->set_label(scorer->tflite_thresholds().at(i).label());
    } else {
      category->set_label("dummy_label");
    }
    category->set_value(visual_scores[i]);
  }

  OnClassificationDone(url, gfx::Image(), request_type,
                       /*classification_start_time=*/tick_clock()->NowTicks(),
                       verdict, PhishingClassifier::Result::kSuccess);
}

// static
void ClientSideDetectionHostIOS::
    SetBypassLocalResourceCheckForTesting(  // IN-TEST
        bool bypass) {
  g_bypass_local_resource_check_for_testing = bypass;
}

#pragma mark - ClientSideDetectionHostBase browser-side classification hooks

void ClientSideDetectionHostIOS::CaptureScreenshot(
    ScreenshotCallback callback) {
  SnapshotTabHelper* snapshot_helper =
      web_state_ ? SnapshotTabHelper::FromWebState(web_state_) : nullptr;
  if (!snapshot_helper) {
    std::move(callback).Run(gfx::Image());
    return;
  }
  snapshot_helper->GenerateSnapshotWithoutOverlaysWithCallback(
      base::CallbackToBlock(base::BindOnce(
          [](ScreenshotCallback callback, UIImage* ui_image) {
            std::move(callback).Run(ui_image ? gfx::Image(ui_image)
                                             : gfx::Image());
          },
          std::move(callback))));
}

void ClientSideDetectionHostIOS::OnVisualClassificationEarlyReturn(
    VisualClassificationEarlyReturnReason reason) {
  HandleVisualClassificationEarlyReturn(reason);
}

#pragma mark - WebPerformanceMetricsTabHelper::Observer

void ClientSideDetectionHostIOS::OnFirstContentfulPaint(
    WebPerformanceMetricsTabHelper* tab_helper,
    double first_contentful_paint) {
  is_fcp_received_ = true;
  MaybeTriggerClassification();
}

#pragma mark - Private

void ClientSideDetectionHostIOS::EnsureObservingMetricsHelper() {
  WebPerformanceMetricsTabHelper* metrics_helper =
      WebPerformanceMetricsTabHelper::FromWebState(web_state_);
  if (metrics_helper) {
    if (!metrics_helper_observation_.IsObserving()) {
      metrics_helper_observation_.Observe(metrics_helper);
    }

    double fcp = metrics_helper->GetAggregateAbsoluteFirstContentfulPaint();
    if (fcp != std::numeric_limits<double>::max()) {
      // FCP has already been received prior to starting observation or for
      // the current navigation.
      is_fcp_received_ = true;
    }
  } else {
    // If the performance metrics helper is not available (e.g. in unit
    // tests), skip the FCP gate and mark it as received immediately.
    is_fcp_received_ = true;
  }
}

void ClientSideDetectionHostIOS::EnsureObservingQueryManager() {
  if (!query_manager_observation_.IsObserving() && web_state_) {
    SafeBrowsingQueryManager* query_manager =
        SafeBrowsingQueryManager::FromWebState(web_state_);
    if (query_manager) {
      query_manager_observation_.Observe(query_manager);
    }
  }
}

void ClientSideDetectionHostIOS::MaybeTriggerClassification() {
  if (!is_page_loaded_ || !is_fcp_received_) {
    return;
  }

  if (!IsEnhancedProtectionEnabled() &&
      base::FeatureList::IsEnabled(kClientSideDetectionOnlyESBClassification)) {
    return;
  }

  if (stabilization_timer_.IsRunning()) {
    return;
  }

  stabilization_timer_.Start(
      FROM_HERE, kStabilizationDelay,
      base::BindOnce(
          &ClientSideDetectionHostIOS::TriggerClassificationAfterDelay,
          weak_ptr_factory_.GetWeakPtr()));
}

void ClientSideDetectionHostIOS::TriggerClassificationAfterDelay() {
  if (should_send_as_force_request() || HasForceRequestFromRtUrlLookup()) {
    base::UmaHistogramBoolean(
        "SBClientPhishing.TriggerModelsConvertedToForceRequestAtLoad", true);
    MaybeStartPreClassification(ClientSideDetectionType::FORCE_REQUEST);
  } else {
    MaybeStartPreClassification(ClientSideDetectionType::TRIGGER_MODELS);
  }
}

void ClientSideDetectionHostIOS::MaybeStartClassification(const GURL& url) {
  DCHECK(service_);

  // 1. Chrome UI Scheme.
  if (url.SchemeIs(kChromeUIScheme)) {
    RecordPreClassificationCheckResult(
        url, PreClassificationCheckResult::NO_CLASSIFY_CHROME_UI_PAGE);
    return;
  }

  // 2. Local Resource / Localhost Guard.
  std::string_view host = url.host();
  if (!g_bypass_local_resource_check_for_testing) {
    if (base::FeatureList::IsEnabled(
            kClientSideDetectionLocalResourceCheckFix)) {
      if (url.SchemeIsFile() || net::IsLocalhost(url)) {
        RecordPreClassificationCheckResult(
            url, PreClassificationCheckResult::NO_CLASSIFY_LOCAL_RESOURCE);
        return;
      }
    } else {
      if (url.HostIsIPAddress()) {
        net::IPAddress address;
        if (address.AssignFromIPLiteral(host) && !address.IsValid()) {
          RecordPreClassificationCheckResult(
              url, PreClassificationCheckResult::NO_CLASSIFY_LOCAL_RESOURCE);
          return;
        }
      } else if (host == "localhost" ||
                 host.find('.') == std::string_view::npos) {
        // Intranet hostnames have no dots.
        RecordPreClassificationCheckResult(
            url, PreClassificationCheckResult::NO_CLASSIFY_LOCAL_RESOURCE);
        return;
      }
    }
  }

  // 3. Error Page / Document.
  std::string mime_type = web_state_->GetContentsMimeType();
  bool is_mime_type_unsupported =
      mime_type != "text/html" && mime_type != "application/xhtml+xml";
  bool is_error_page = IsErrorDocument();
  if (!is_mime_type_unsupported) {
    base::UmaHistogramBoolean(
        "SBClientPhishing.IsErrorDocumentOnSupportedMimeType", is_error_page);
  }
  if (base::FeatureList::IsEnabled(kClientSideDetectionSkipErrorPage) &&
      is_error_page) {
    RecordPreClassificationCheckResult(
        url, PreClassificationCheckResult::NO_CLASSIFY_ERROR_DOCUMENT);
    return;
  }

  // 4. Unsupported MIME type.
  if (is_mime_type_unsupported) {
    RecordPreClassificationCheckResult(
        url, PreClassificationCheckResult::NO_CLASSIFY_UNSUPPORTED_MIME_TYPE);
    return;
  }

  // 5. Private IP Address.
  if (!g_bypass_local_resource_check_for_testing && url.HostIsIPAddress()) {
    net::IPAddress address;
    if (address.AssignFromIPLiteral(host) &&
        service_->IsPrivateIPAddress(address)) {
      RecordPreClassificationCheckResult(
          url, PreClassificationCheckResult::NO_CLASSIFY_PRIVATE_IP);
      return;
    }
  }

  // 6. Scheme Not Supported (only HTTP/HTTPS are classified).
  if (!url.SchemeIsHTTPOrHTTPS()) {
    RecordPreClassificationCheckResult(
        url, PreClassificationCheckResult::NO_CLASSIFY_SCHEME_NOT_SUPPORTED);
    return;
  }

  // 7. Off The Record (Incognito).
  if (web_state_->GetBrowserState()->IsOffTheRecord()) {
    RecordPreClassificationCheckResult(
        url, PreClassificationCheckResult::NO_CLASSIFY_OFF_THE_RECORD);
    return;
  }

  // 8. Policy Allowlist.
  if (GetPrefs() && IsURLAllowlistedByPolicy(url, *GetPrefs())) {
    RecordPreClassificationCheckResult(
        url, PreClassificationCheckResult::NO_CLASSIFY_ALLOWLISTED_BY_POLICY);
    return;
  }

  // 9. Safe Browsing database manager not available.
  scoped_refptr<safe_browsing::SafeBrowsingDatabaseManager> database_manager =
      GetApplicationContext()->GetSafeBrowsingService()
          ? GetApplicationContext()
                ->GetSafeBrowsingService()
                ->GetDatabaseManager()
          : nullptr;
  if (!database_manager) {
    RecordPreClassificationCheckResult(
        url, PreClassificationCheckResult::NO_CLASSIFY_NO_DATABASE_MANAGER);
    return;
  }

  // 10. Query CSD Allowlist (Asynchronous Database Check).
  if (ShouldSkipCSDAllowlist(last_request_type())) {
    OnAllowlistCheckDone(url, /*match_allowlist=*/false);
    return;
  }

  base::OnceCallback<void(bool)> result_callback =
      base::BindOnce(&ClientSideDetectionHostIOS::OnAllowlistCheckDone,
                     weak_ptr_factory_.GetWeakPtr(), url);
  safe_browsing::AllowlistCheckerClient::StartCheckCsdAllowlist(
      database_manager, url, std::move(result_callback));
}

void ClientSideDetectionHostIOS::RecordPreClassificationCheckResult(
    const GURL& url,
    PreClassificationCheckResult reason) {
  is_preclassifying_ = false;

  LogClientSideDetectionEvent(
      ClientSideDetectionEvent::kPreClassificationCheckComplete,
      last_request_type());

  RecordPreClassificationCheckResultWithAndWithoutSuffix(reason,
                                                         last_request_type());
  if (IsEnhancedProtectionEnabled() && web_state_) {
    ClientSideDetectionFeatureCacheBase* feature_cache = GetFeatureCache();
    if (feature_cache) {
      LoginReputationClientRequest::DebuggingMetadata* debugging_metadata =
          feature_cache->GetOrCreateDebuggingMetadataForURL(url);
      if (debugging_metadata) {
        debugging_metadata->set_preclassification_check_result(reason);
      }
    }
  }
}

void ClientSideDetectionHostIOS::OnAllowlistCheckDone(const GURL& url,
                                                      bool match_allowlist) {
  send_sample_ping_ = CanSendSamplePing(last_request_type());

  switch (last_request_type()) {
    case ClientSideDetectionType::CREDIT_CARD_FORM:
    case ClientSideDetectionType::CLIPBOARD_COPY_API:
    case ClientSideDetectionType::UNFAMILIAR_LOGIN_PAGE:
      base::UmaHistogramBoolean(
          base::StrCat(
              {"SBClientPhishing.MatchCSDAllowlistOn",
               safe_browsing::GetRequestTypeName(last_request_type())}),
          match_allowlist);
      break;
    default:
      break;
  }

  // If the URL matches the CSD allowlist, high confidence allowlist checking is
  // skipped. Log the allowlist match result, reset the high confidence
  // allowlist match state, and continue classification.
  if (match_allowlist) {
    // The CSD allowlist matched and the high-confidence allowlist check is
    // skipped, so `match_csd_allowlist` is true and `match_hc_allowlist` is
    // false.
    ClientSideAllowlistMatchResult match_result =
        GetClientSideAllowlistMatchResult(
            /*match_csd_allowlist=*/true,
            /*match_hc_allowlist=*/false);
    base::UmaHistogramEnumeration(
        "SBClientPhishing.MatchHighConfidenceAllowlist", match_result);
    base::UmaHistogramEnumeration(
        base::StrCat({"SBClientPhishing.MatchHighConfidenceAllowlist.",
                      safe_browsing::GetRequestTypeName(last_request_type())}),
        match_result);

    // On CSD allowlist match, we still want to send a ping on a rare chance.
    PreClassificationCheckResult phishing_reason =
        send_sample_ping_
            ? PreClassificationCheckResult::NO_CLASSIFY_MAX
            : PreClassificationCheckResult::NO_CLASSIFY_MATCH_CSD_ALLOWLIST;

    // Unlike the content/ implementation, where `ShouldClassifyUrlRequest` is
    // constructed per request, this member persists across pre-classification
    // attempts for the same navigation. Reset it so a result from an earlier
    // attempt does not leak into this one.
    did_match_high_confidence_allowlist_ = std::nullopt;

    // Skip the asynchronous high-confidence check and proceed directly to
    // classification.
    ContinueClassificationAfterAllowlistChecks(url, phishing_reason);
    return;
  }

  scoped_refptr<safe_browsing::SafeBrowsingDatabaseManager> database_manager =
      GetApplicationContext()->GetSafeBrowsingService()
          ? GetApplicationContext()
                ->GetSafeBrowsingService()
                ->GetDatabaseManager()
          : nullptr;
  if (!database_manager) {
    OnHighConfidenceAllowlistCheckDone(url, tick_clock()->NowTicks(), false,
                                       std::nullopt);
    return;
  }

  base::OnceCallback<void(
      bool, std::optional<safe_browsing::SafeBrowsingDatabaseManager::
                              HighConfidenceAllowlistCheckLoggingDetails>)>
      hc_callback = base::BindOnce(
          &ClientSideDetectionHostIOS::OnHighConfidenceAllowlistCheckDone,
          weak_ptr_factory_.GetWeakPtr(), url, tick_clock()->NowTicks());

  database_manager->CheckUrlForHighConfidenceAllowlist(url,
                                                       std::move(hc_callback));
}

void ClientSideDetectionHostIOS::OnHighConfidenceAllowlistCheckDone(
    const GURL& url,
    base::TimeTicks check_start_time,
    bool url_on_high_confidence_allowlist,
    std::optional<safe_browsing::SafeBrowsingDatabaseManager::
                      HighConfidenceAllowlistCheckLoggingDetails>
        logging_details) {
  base::UmaHistogramMediumTimes(
      "SBClientPhishing.HighConfidenceAllowlistCheckDuration",
      tick_clock()->NowTicks() - check_start_time);

  // Reaching this callback means the URL did not match the CSD allowlist, so
  // `match_csd_allowlist` is always false here.
  ClientSideAllowlistMatchResult match_result =
      GetClientSideAllowlistMatchResult(/*match_csd_allowlist=*/false,
                                        url_on_high_confidence_allowlist);

  base::UmaHistogramEnumeration("SBClientPhishing.MatchHighConfidenceAllowlist",
                                match_result);
  base::UmaHistogramEnumeration(
      base::StrCat({"SBClientPhishing.MatchHighConfidenceAllowlist.",
                    safe_browsing::GetRequestTypeName(last_request_type())}),
      match_result);

  PreClassificationCheckResult phishing_reason =
      PreClassificationCheckResult::NO_CLASSIFY_MAX;

  if (ShouldAcceptHCAllowlist(last_request_type(),
                              url_on_high_confidence_allowlist)) {
    phishing_reason =
        PreClassificationCheckResult::NO_CLASSIFY_MATCH_HC_ALLOWLIST;
  }

  did_match_high_confidence_allowlist_ = url_on_high_confidence_allowlist;

  ContinueClassificationAfterAllowlistChecks(url, phishing_reason);
}

void ClientSideDetectionHostIOS::ContinueClassificationAfterAllowlistChecks(
    const GURL& url,
    PreClassificationCheckResult phishing_reason) {
  if (phishing_reason != PreClassificationCheckResult::NO_CLASSIFY_MAX) {
    RecordPreClassificationCheckResult(url, phishing_reason);
    return;
  }

  if (ShouldStopAtPreClassification()) {
    RecordPreClassificationCheckResult(
        url, PreClassificationCheckResult::NO_CLASSIFY_ALLOWLIST_METRIC);
    return;
  }

  // Cache Guard Check.
  bool is_phishing = false;
  std::optional<ClientSideDetectionType> cached_request_type;
  if (last_request_type() == ClientSideDetectionType::TRIGGER_MODELS &&
      service_ &&
      service_->GetValidCachedResult(url, &is_phishing, &cached_request_type)) {
    RecordPreClassificationCheckResult(
        url, PreClassificationCheckResult::NO_CLASSIFY_RESULT_FROM_CACHE);

    // Directly invoke warning reload if cached as phishy
    MaybeShowPhishingWarning(
        /*is_from_cache=*/true, ClientSideDetectionType::TRIGGER_MODELS,
        cached_request_type, did_match_high_confidence_allowlist_, url,
        is_phishing, /*response_code=*/std::nullopt,
        /*intelligent_scan_verdict=*/std::nullopt);
    return;
  }

  if (last_request_type() != ClientSideDetectionType::USER_REPORT && service_ &&
      service_->AtPhishingReportLimit()) {
    base::UmaHistogramExactLinear("SBClientPhishing.RequestTypeAtReportLimit",
                                  last_request_type(),
                                  ClientSideDetectionType_MAX + 1);
    RecordPreClassificationCheckResult(
        url, PreClassificationCheckResult::NO_CLASSIFY_TOO_MANY_REPORTS);
    return;
  }

  // Successful Pre-classification Gating Metric (Classify!)
  RecordPreClassificationCheckResult(url,
                                     PreClassificationCheckResult::CLASSIFY);

  set_is_csd_running(true);

  if (last_request_type() != ClientSideDetectionType::TRIGGER_MODELS &&
      base::FeatureList::IsEnabled(
          safe_browsing::
              kSkipImageClassificationScoringForNonPageLoadTriggers)) {
    ReportSkippedClassification(last_request_type(), send_sample_ping_,
                                did_match_high_confidence_allowlist_,
                                /*is_invalid_ip=*/false);
    return;
  }

  if (!service_->GetScorer()) {
    HandleVisualClassificationEarlyReturn(
        VisualClassificationEarlyReturnReason::kScorerMissingBeforeSnapshot);
    return;
  }

  SnapshotTabHelper* snapshot_helper =
      SnapshotTabHelper::FromWebState(web_state_);
  if (!snapshot_helper) {
    HandleVisualClassificationEarlyReturn(
        VisualClassificationEarlyReturnReason::kSnapshotHelperMissing);
    return;
  }

  snapshot_helper->GenerateSnapshotWithoutOverlaysWithCallback(
      base::CallbackToBlock(
          base::BindOnce(&ClientSideDetectionHostIOS::OnSnapshotReceived,
                         weak_ptr_factory_.GetWeakPtr(), url)));
}

bool ClientSideDetectionHostIOS::ShouldStopAtPreClassification() {
  switch (last_request_type()) {
    case ClientSideDetectionType::CLIPBOARD_COPY_API:
      return base::RandDouble() >=
             safe_browsing::kCsdClipboardCopyApiSampleRate.Get();
    case ClientSideDetectionType::CREDIT_CARD_FORM:
      return base::RandDouble() >=
             safe_browsing::kCsdCreditCardFormSampleRate.Get();
    default:
      break;
  }
  return false;
}

void ClientSideDetectionHostIOS::HandleVisualClassificationEarlyReturn(
    VisualClassificationEarlyReturnReason reason) {
  set_is_csd_running(false);
  base::UmaHistogramEnumeration(
      "SBClientPhishing.iOS.VisualClassificationEarlyReturnReason", reason);
}

void ClientSideDetectionHostIOS::OnSnapshotReceived(const GURL& url,
                                                    UIImage* ui_image) {
  if (!ui_image) {
    HandleVisualClassificationEarlyReturn(
        VisualClassificationEarlyReturnReason::kSnapshotFailed);
    return;
  }

  // The base class checks for a `Scorer` again (`kScorerMissingAfterSnapshot`)
  // before starting classification.
  StartVisualClassification(url, last_request_type(), send_sample_ping_,
                            did_match_high_confidence_allowlist_,
                            /*is_invalid_ip=*/false, gfx::Image(ui_image));
}

void ClientSideDetectionHostIOS::OnClassificationDone(
    const GURL& url,
    const gfx::Image& image,
    ClientSideDetectionType request_type,
    base::TimeTicks classification_start_time,
    const ClientPhishingRequest& verdict,
    PhishingClassifier::Result result) {
  OnVisualClassificationDone(url, image, request_type, send_sample_ping_,
                             did_match_high_confidence_allowlist_,
                             /*is_invalid_ip=*/false, classification_start_time,
                             verdict, result);
}

visual_utils::CanExtractVisualFeaturesResult
ClientSideDetectionHostIOS::DetermineVisualFeaturesExtraction() {
  UIView* view = web_state_->GetView();
  int viewport_width = -1;
  int viewport_height = -1;
  gfx::Size size;
  if (view) {
    viewport_width = static_cast<int>(view.bounds.size.width);
    viewport_height = static_cast<int>(view.bounds.size.height);
    size = gfx::Size(viewport_width, viewport_height);
  }

  visual_utils::CanExtractVisualFeaturesResult
      can_extract_visual_features_result =
          visual_utils::CanExtractVisualFeatures(
              IsEnhancedProtectionEnabled(),
              web_state_->GetBrowserState()->IsOffTheRecord(), size);

  base::UmaHistogramSparse("SBClientPhishing.Viewport.Width", viewport_width);
  base::UmaHistogramSparse("SBClientPhishing.Viewport.Height", viewport_height);

  float ppi = 0;
  if (view && display::Screen::Get()) {
    ppi = display::Screen::Get()
              ->GetDisplayNearestView(gfx::NativeView(view))
              .GetPixelsPerInchX();
  }
  base::UmaHistogramSparse("SBClientPhishing.Viewport.PixelsPerInch",
                           static_cast<int>(ppi));

  if (viewport_width <= 0xFFFF && viewport_width >= 0 &&
      viewport_height <= 0xFFFF && viewport_height >= 0) {
    int32_t encoded_resolution = (viewport_width << 16) | viewport_height;
    base::UmaHistogramSparse("SBClientPhishing.Viewport.EncodedResolution",
                             encoded_resolution);
  }

  base::UmaHistogramEnumeration("SBClientPhishing.VisualFeaturesClearReason2",
                                can_extract_visual_features_result);

  return can_extract_visual_features_result;
}

void ClientSideDetectionHostIOS::OnPageContextExtracted(
    bool should_capture_screenshot,
    base::TimeTicks start_time,
    std::string inner_text,
    std::optional<DecodedScreenshotResult> screenshot_result) {
  page_context_wrapper_ = nil;
  if (screenshot_result.has_value()) {
    if (screenshot_result->has_value()) {
      intelligent_scan_tab_screenshot_ = std::move(**screenshot_result);
      intelligent_scan_screenshot_capture_status_ =
          MultimodalScreenshotCaptureStatus::kSuccess;
    } else {
      intelligent_scan_tab_screenshot_.reset();
      intelligent_scan_screenshot_capture_status_ = screenshot_result->error();
    }
  } else {
    intelligent_scan_tab_screenshot_.reset();
    intelligent_scan_screenshot_capture_status_.reset();
  }

  if (!pending_inner_text_callback_) {
    return;
  }

  base::UmaHistogramTimes(
      base::StrCat(
          {"SBClientPhishing.iOS.PageContextCaptureLatency.",
           should_capture_screenshot ? "WithScreenshot" : "WithoutScreenshot"}),
      tick_clock()->NowTicks() - start_time);
  std::move(pending_inner_text_callback_).Run(std::move(inner_text));
}

void ClientSideDetectionHostIOS::CaptureFallbackScreenshot(
    base::TimeTicks primary_start_time) {
  CHECK(web_state_);
  in_flight_fallback_type_ = InFlightFallbackType::kScreenshot;
  const base::TimeTicks fallback_start_time = tick_clock()->NowTicks();
  auto fallback_callback = base::BindOnce(
      [](base::WeakPtr<ClientSideDetectionHostIOS> weak_host,
         base::TimeTicks primary_start_time,
         base::TimeTicks fallback_start_time,
         PageContextWrapperCallbackResponse response) {
        if (!weak_host) {
          return;
        }
        weak_host->in_flight_fallback_type_ = InFlightFallbackType::kNone;
        DecodedScreenshotResult screenshot_result =
            ExtractTabScreenshot(response);
        base::UmaHistogramEnumeration(
            "SBClientPhishing.iOS.FallbackScreenshotCaptureStatus",
            ToFallbackScreenshotCaptureStatus(response, screenshot_result));
        base::UmaHistogramTimes(
            "SBClientPhishing.iOS.FallbackScreenshotCaptureLatency",
            weak_host->tick_clock()->NowTicks() - fallback_start_time);
        weak_host->OnPageContextExtracted(
            /*should_capture_screenshot=*/true, primary_start_time,
            /*inner_text=*/"", std::move(screenshot_result));
      },
      inner_text_weak_factory_.GetWeakPtr(), primary_start_time,
      fallback_start_time);
  // Hold a local strong reference so synchronous early-failure callbacks that
  // clear `page_context_wrapper_` cannot release `wrapper` mid-call.
  PageContextWrapper* wrapper = CreateConfiguredPageContextWrapper(
      web_state_, *page_context_wrapper_factory_,
      /*should_get_inner_text=*/false, /*should_get_snapshot=*/true,
      std::move(fallback_callback));
  page_context_wrapper_ = wrapper;
  [wrapper populatePageContextFieldsAsync];
}

void ClientSideDetectionHostIOS::CaptureFallbackInnerText(
    base::TimeTicks primary_start_time) {
  CHECK(web_state_);
  in_flight_fallback_type_ = InFlightFallbackType::kInnerText;
  const base::TimeTicks fallback_start_time = tick_clock()->NowTicks();
  auto fallback_callback = base::BindOnce(
      [](base::WeakPtr<ClientSideDetectionHostIOS> weak_host,
         base::TimeTicks primary_start_time,
         base::TimeTicks fallback_start_time,
         PageContextWrapperCallbackResponse response) {
        if (!weak_host) {
          return;
        }
        weak_host->in_flight_fallback_type_ = InFlightFallbackType::kNone;
        std::string inner_text;
        if (response.has_value() && response.value() &&
            response.value()->has_inner_text()) {
          inner_text = std::move(*response.value()->mutable_inner_text());
        }
        base::UmaHistogramEnumeration(
            "SBClientPhishing.iOS.FallbackInnerTextCaptureStatus",
            ToFallbackInnerTextCaptureStatus(response, inner_text));
        base::UmaHistogramTimes(
            "SBClientPhishing.iOS.FallbackInnerTextCaptureLatency",
            weak_host->tick_clock()->NowTicks() - fallback_start_time);
        weak_host->OnPageContextExtracted(
            /*should_capture_screenshot=*/true, primary_start_time,
            std::move(inner_text),
            base::unexpected(
                MultimodalScreenshotCaptureStatus::kPageContextFailed));
      },
      inner_text_weak_factory_.GetWeakPtr(), primary_start_time,
      fallback_start_time);
  // Hold a local strong reference so synchronous early-failure callbacks that
  // clear `page_context_wrapper_` cannot release `wrapper` mid-call.
  PageContextWrapper* wrapper = CreateConfiguredPageContextWrapper(
      web_state_, *page_context_wrapper_factory_,
      /*should_get_inner_text=*/true, /*should_get_snapshot=*/false,
      std::move(fallback_callback));
  page_context_wrapper_ = wrapper;
  [wrapper populatePageContextFieldsAsync];
}

void ClientSideDetectionHostIOS::RecordFallbackCancelledIfInFlight() {
  switch (in_flight_fallback_type_) {
    case InFlightFallbackType::kNone:
      return;
    case InFlightFallbackType::kScreenshot:
      base::UmaHistogramEnumeration(
          "SBClientPhishing.iOS.FallbackScreenshotCaptureStatus",
          IOSFallbackScreenshotCaptureStatus::kCancelled);
      break;
    case InFlightFallbackType::kInnerText:
      base::UmaHistogramEnumeration(
          "SBClientPhishing.iOS.FallbackInnerTextCaptureStatus",
          IOSFallbackInnerTextCaptureStatus::kCancelled);
      break;
  }
  in_flight_fallback_type_ = InFlightFallbackType::kNone;
}
}  // namespace safe_browsing
