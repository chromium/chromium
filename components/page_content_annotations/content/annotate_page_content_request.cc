// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/content/annotate_page_content_request.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/command_line.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "base/trace_event/trace_event.h"
#include "base/types/pass_key.h"
#include "build/build_config.h"
#include "components/content_extraction/content/browser/inner_text.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/content/browser/page_content_proto_util.h"
#include "components/optimization_guide/content/browser/page_context_eligibility.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/page_content_annotations/content/annotate_page_content_request_metrics.h"
#include "components/page_content_annotations/content/browser/page_settled_monitor.h"
#include "components/page_content_annotations/content/logical_page_handle.h"
#include "components/page_content_annotations/content/page_content_extraction_service.h"
#include "components/page_content_annotations/content/page_context.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/page_content_annotations/content/scoped_stage_execution_tracker.h"
#include "components/page_content_annotations/core/page_content_annotations_features.h"
#include "components/page_content_annotations/core/page_content_annotations_switches.h"
#include "components/page_content_annotations/core/page_content_extraction_types.h"
#include "components/pdf/common/constants.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page.h"
#include "net/http/http_response_headers.h"
#include "pdf/buildflags.h"
#include "services/metrics/public/cpp/metrics_utils.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/zlib/google/compression_utils.h"
#include "url/gurl.h"

#if BUILDFLAG(ENABLE_PDF)
#include "components/pdf/browser/pdf_document_helper.h"
#endif  // BUILDFLAG(ENABLE_PDF)

namespace page_content_annotations {

namespace {

// Must match a `PageContentMediatorStageName` variant in
// tools/metrics/histograms/metadata/optimization/histograms.xml.
constexpr char kStageName[] = "PageContentExtraction";

// Serializes and gzip-compresses `page_content`, for keeping it in the
// `AnnotatedPageContentRequest`'s cache. Runs on the thread pool. Returns
// `std::nullopt` if serialization fails (e.g. proto > 2 GiB) or compression
// fails (e.g. OOM).
std::optional<std::string> SerializeAndCompressPageContent(
    scoped_refptr<const RefCountedAnnotatedPageContent> page_content) {
  base::ElapsedTimer timer;
  std::string serialized;
  if (!page_content->data.SerializeToString(&serialized)) {
    base::UmaHistogramEnumeration(
        "OptimizationGuide.PageContentExtraction.CachedContent."
        "CompressionResult",
        AnnotatedPageContentRequest::CachedContentCompressionResult::
            kSerializationFailed);
    return std::nullopt;
  }
  // Compress into a fresh string rather than in place on `serialized`, since
  // `GzipCompress()` overwrites the target string without shrinking its
  // capacity.
  std::string compressed;
  if (!compression::GzipCompress(serialized, &compressed) ||
      compressed.empty()) {
    base::UmaHistogramEnumeration(
        "OptimizationGuide.PageContentExtraction.CachedContent."
        "CompressionResult",
        AnnotatedPageContentRequest::CachedContentCompressionResult::
            kCompressionFailed);
    return std::nullopt;
  }
  base::UmaHistogramEnumeration(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "CompressionResult",
      AnnotatedPageContentRequest::CachedContentCompressionResult::kSuccess);
  base::UmaHistogramCounts10000(
      "OptimizationGuide.PageContentExtraction.CachedContent.CompressedSize",
      base::saturated_cast<int>(compressed.size() / 1024));
  base::UmaHistogramTimes(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "CompressionLatency",
      timer.Elapsed());
  if (!serialized.empty()) {
    base::UmaHistogramPercentage(
        "OptimizationGuide.PageContentExtraction.CachedContent."
        "CompressionRatio",
        static_cast<int>(std::min<uint64_t>(
            100, uint64_t{compressed.size()} * 100 / serialized.size())));
  }
  return compressed;
}

#if BUILDFLAG(ENABLE_PDF)
void RecordPdfPageCountMetrics(
    ukm::SourceId source_id,
    pdf::mojom::PdfListener::GetPdfBytesStatus status,
    const std::vector<uint8_t>& bytes,
    uint32_t page_count) {
  if (status == pdf::mojom::PdfListener::GetPdfBytesStatus::kFailed) {
    return;
  }
  ukm::builders::OptimizationGuide_AnnotatedPdfContent(source_id)
      .SetPdfPageCount(ukm::GetExponentialBucketMinForCounts1000(page_count))
      .Record(ukm::UkmRecorder::Get());
}
#endif  // BUILDFLAG(ENABLE_PDF)

bool ContainsAnnotatedPageContent(const FetchPageContextResult& result) {
  return result.annotated_page_content_result.has_value();
}

bool ContainsPDFText(const FetchPageContextResult& result) {
  return result.pdf_result.has_value() &&
         std::holds_alternative<std::string>(result.pdf_result->data);
}

std::optional<PageContent> TakePageContent(FetchPageContextResult result) {
  if (base::FeatureList::IsEnabled(
          features::kAnnotatedPageContentPDFTextExtraction)) {
    // Handling PDF text from the result.
    if (ContainsPDFText(result)) {
      // The `FetchPageContextResult` cannot contain both AnnotatedPageContent
      // and PDF text at the same time.
      CHECK(!ContainsAnnotatedPageContent(result));

      return base::MakeRefCounted<RefCountedPDFText>(
          std::get<std::string>(std::move(result.pdf_result->data)));
    }
  }

  // Handling APC from the result.
  if (ContainsAnnotatedPageContent(result)) {
    // The `FetchPageContextResult` cannot contain both AnnotatedPageContent
    // and PDF text at the same time.
    CHECK(!ContainsPDFText(result));
    return base::MakeRefCounted<RefCountedAnnotatedPageContent>(
        std::move(result.annotated_page_content_result->proto));
  }

  // Neither APC nor PDF text is available.
  return std::nullopt;
}

std::optional<ExtractedPageContentResult>
RecordAndReturnOnDemandExtractionResult(
    base::ElapsedTimer timer,
    std::optional<ExtractedPageContentResult> result) {
  base::UmaHistogramTimes(
      "OptimizationGuide.PageContentExtraction.OnDemand.Latency",
      timer.Elapsed());
  base::UmaHistogramBoolean(
      "OptimizationGuide.PageContentExtraction.OnDemand.Success",
      result.has_value());
  return result;
}

blink::mojom::AIPageContentOptionsPtr CreateOptions() {
  auto options = blink::mojom::AIPageContentOptions::New();
  options->mode =
      (page_content_annotations::features::AnnotatedPageContentMode() ==
       "actionable")
          ? blink::mojom::AIPageContentMode::kActionableElements
          : blink::mojom::AIPageContentMode::kDefault;
  options->on_critical_path = page_content_annotations::features::
      IsAnnotatedPageContentOnCriticalPath();

  if (page_content_annotations::features::
          ShouldAnnotatedPageContentExcludeAdRelated()) {
    options->non_salient_content_config =
        blink::mojom::NonSalientContentConfig::New();
    options->non_salient_content_config->exclude_ad_related = true;
  }

  return options;
}

bool ShouldExtractPageContent(content::NavigationHandle* navigation_handle) {
  CHECK(navigation_handle->IsInPrimaryMainFrame());

  if (!navigation_handle->HasCommitted()) {
    return false;
  }

  if (!navigation_handle->IsSameDocument()) {
    return true;
  }

  // This is a heuristic to tradeoff how frequently the content is updated and
  // ensuring we have coverage for single-page-apps in the data. If the
  // navigation will appear in the browser history, it's likely a significant
  // change in page state.
  if (!navigation_handle->ShouldUpdateHistory()) {
    return false;
  }

  // We want to ignore navigations to 404 pages, but at this point, we should
  // only be looking at committed same-document navigations, and same-document
  // navigations have no network request and therefore no response code. So
  // instead of looking to the `NavigationHandle` for the response code, look at
  // the response code for the request that brought us to the current document
  // to determine if we're on a 404 page.
  const auto* document_response_head =
      navigation_handle->GetRenderFrameHost()->GetLastResponseHead();
  if (!document_response_head || !document_response_head->headers) {
    return false;
  }
  const int status_code = document_response_head->headers->response_code();
  if (status_code == 404) {
    return false;
  }

  return true;
}

}  // namespace

DEFINE_USER_DATA(AnnotatedPageContentRequest);

AnnotatedPageContentRequest::AnnotatedPageContentRequest(
    tabs::TabInterface& tab,
    content::WebContents* web_contents,
    PageContentExtractionService& page_content_extraction_service,
    FetchPageContextCallback fetch_page_context_callback,
    GetTabIdCallback get_tab_id_callback)
    : content::WebContentsObserver(web_contents),
      page_content_extraction_service_(page_content_extraction_service),
      options_(CreateOptions()),
      include_inner_text_(
          features::ShouldAnnotatedPageContentStudyIncludeInnerText()),
      is_pdf_text_extraction_enabled_(base::FeatureList::IsEnabled(
          features::kAnnotatedPageContentPDFTextExtraction)),
      use_page_settled_monitor_(base::FeatureList::IsEnabled(
          features::kPageContentExtractionUsingPageSettledMonitor)),
      primary_page_(web_contents->GetPrimaryPage().GetWeakPtr()),
      fetch_page_context_callback_(std::move(fetch_page_context_callback)),
      get_tab_id_callback_(std::move(get_tab_id_callback)),
      scoped_unowned_user_data_(tab.GetUnownedUserDataHost(), *this) {
  optimization_guide::PageContextEligibility::GetAsync(base::BindOnce(
      &AnnotatedPageContentRequest::OnPageContextEligibilityAPILoaded,
      weak_factory_.GetWeakPtr()));
}

AnnotatedPageContentRequest::~AnnotatedPageContentRequest() {
  ResetOutgoingPageState();
  if (primary_page_) {
    PageContext::ClearLogicalPageHandle(
        base::PassKey<AnnotatedPageContentRequest>(), *primary_page_);
  }
  if (web_contents()) {
    CHECK(!web_contents()->IsBeingDestroyed());
    content::Page& current_page = web_contents()->GetPrimaryPage();
    if (primary_page_.get() != &current_page) {
      PageContext::ClearLogicalPageHandle(
          base::PassKey<AnnotatedPageContentRequest>(), current_page);
    }
  }
}

// static
AnnotatedPageContentRequest* AnnotatedPageContentRequest::From(
    tabs::TabInterface* tab) {
  return tab ? Get(tab->GetUnownedUserDataHost()) : nullptr;
}

// static
AnnotatedPageContentRequest* AnnotatedPageContentRequest::FromWebContents(
    content::WebContents* web_contents) {
  return web_contents
             ? From(tabs::TabInterface::MaybeGetFromContents(web_contents))
             : nullptr;
}

void AnnotatedPageContentRequest::PrimaryPageWillBeDeactivated(
    content::Page& page) {
  // Reset extraction state before the outgoing `content::Page` is swapped out
  // or destroyed at commit (e.g., same-site RenderDocument swaps or
  // same-RenderFrameHost commits that destroy `page` before
  // `PrimaryPageChanged()` runs). Keep `primary_page_` pointing at `page` so
  // `PrimaryPageChanged()` can still clear any handle created on `page` by a
  // later `PrimaryPageWillBeDeactivated()` observer if `page` survives (e.g.,
  // in BFCache or pending deletion).
  primary_page_ = page.GetWeakPtr();
  ResetOutgoingPageState();
  PageContext::ClearLogicalPageHandle(
      base::PassKey<AnnotatedPageContentRequest>(), page);
}

void AnnotatedPageContentRequest::PrimaryPageChanged(content::Page& page) {
  if (use_page_settled_monitor_) {
    // Track the new primary page without clearing its handle so handles
    // created by earlier `WebContentsObserver::PrimaryPageChanged()` observers
    // are preserved. Still reset outgoing state and clear any surviving
    // `old_page` handle (covering crash-recovery RFH reuse that bypasses
    // `PrimaryPageWillBeDeactivated()`, as well as handles created by later
    // `PrimaryPageWillBeDeactivated()` observers).
    base::WeakPtr<content::Page> old_page =
        std::exchange(primary_page_, page.GetWeakPtr());
    ResetOutgoingPageState();
    if (old_page && old_page.get() != &page) {
      PageContext::ClearLogicalPageHandle(
          base::PassKey<AnnotatedPageContentRequest>(), *old_page);
    }
    return;
  }

  ResetForNewNavigation(/*is_same_document=*/false);
}

void AnnotatedPageContentRequest::DidStartNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!use_page_settled_monitor_) {
    return;
  }

  if (!navigation_handle->IsInPrimaryMainFrame()) {
    return;
  }

  // Instantiating the monitor at DidStartNavigation allows us to establish the
  // Mojo pipeline on the frame before the navigation begins.
  //
  // This early creation is critical for capturing an accurate "pre-navigation"
  // baseline of page activity (e.g., current network request counts) before
  // the navigation-driven activity begins.
  //
  // For same-document navigations, this is particularly important because they
  // lack standard browser-side loading signals to tell the monitor when to
  // pause and wait for quiescence.
  //
  // For cross-document navigations, the renderer-side monitor established on
  // the source frame acts as a sentinel; it returns immediately when the
  // navigation commits, at which point the system transitions to relying on
  // browser-side signals to determine stability for the new document.
  //
  // TODO(b/422120832): We are currently using the default `PageStabilityConfig`
  // to align with the `NavigateTool` for the actor framework. Consider if it's
  // useful to monitor interaction contentful paints with the
  // `PaintStabilityMonitor` for same-document navigations.
  auto [it, inserted] = pending_page_settled_monitors_.try_emplace(
      navigation_handle->GetNavigationId(), nullptr);
  if (inserted) {
    it->second = std::make_unique<PageSettledMonitor>(
        web_contents()->GetPrimaryMainFrame(),
        std::make_unique<PageSettledMonitor::Delegate>(
            PageSettledMonitor::PageStabilityConfig{}));
  }
}

void AnnotatedPageContentRequest::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (use_page_settled_monitor_) {
    DidFinishNavigationWithPageSettledMonitor(navigation_handle);
    return;
  }

  if (!navigation_handle->IsInPrimaryMainFrame()) {
    return;
  }

  // Cross-document navigations are handled in PrimaryPageChanged.
  if (!navigation_handle->IsSameDocument() ||
      !ShouldExtractPageContent(navigation_handle)) {
    return;
  }

  ResetForNewNavigation(/*is_same_document=*/true);
  MaybeScheduleExtraction();
}

void AnnotatedPageContentRequest::DidFinishNavigationWithPageSettledMonitor(
    content::NavigationHandle* navigation_handle) {
  CHECK(use_page_settled_monitor_);

  if (!navigation_handle->IsInPrimaryMainFrame()) {
    return;
  }

  std::unique_ptr<PageSettledMonitor> monitor;

  auto it =
      pending_page_settled_monitors_.find(navigation_handle->GetNavigationId());
  if (it != pending_page_settled_monitors_.end()) {
    monitor = std::move(it->second);
    pending_page_settled_monitors_.erase(it);
  }

  if (!ShouldExtractPageContent(navigation_handle)) {
    return;
  }

  ResetForNewNavigation(navigation_handle->IsSameDocument());

  // Skip about:blank navigations. Legacy path waits for FCP which never occurs
  // for about:blank, effectively skipping it. We match that behavior here
  // to avoid unnecessary extractions for pages without meaningful content.
  if (navigation_handle->GetURL().IsAboutBlank()) {
    return;
  }

  const bool monitor_already_exists = !!monitor;
  if (!monitor_already_exists) {
    // If the monitor was not created in DidStartNavigation (e.g. because this
    // observer was attached after the navigation started), create a fallback
    // monitor now to manage the post-navigation settling process.
    //
    // We skip the renderer-side stability check because it requires a
    // pre-navigation baseline that we have already missed at this point in the
    // navigation lifecycle. Since `AnnotatedPageContentRequest` is created at
    // tab creation, this edge case most likely happens for the first
    // navigation. The monitor will still rely on browser-side stability
    // signals.
    monitor = std::make_unique<PageSettledMonitor>(
        web_contents()->GetPrimaryMainFrame(),
        std::make_unique<PageSettledMonitor::Delegate>(
            /*page_stability_config=*/std::nullopt));
  }

  base::UmaHistogramBoolean(
      "OptimizationGuide.PageContentExtraction."
      "HadSettledMonitorAtDidFinishNavigation",
      monitor_already_exists);

  active_page_settled_monitor_ = std::move(monitor);
  active_page_settled_monitor_->Wait(
      web_contents(),
      base::BindOnce(&AnnotatedPageContentRequest::OnPageSettled,
                     weak_factory_.GetWeakPtr()));
}

void AnnotatedPageContentRequest::DidStopLoading() {
  // Ensure that the main frame's Document has finished loading.
  if (!web_contents()->IsDocumentOnLoadCompletedInPrimaryMainFrame()) {
    return;
  }

  // Once the main Document has fired the `load` event, wait for all subframes
  // currently in the FrameTree to also finish loading.
  if (web_contents()->IsLoading()) {
    return;
  }

  // TODO(b/490161242): Investigate if we should return early here if we are not
  // waiting for load to avoid duplicate extractions for same-document
  // navigations.
  if (waiting_for_load_) {
    // Only set the timer for cross-document navigations.
    stop_loading_timer_ = base::ElapsedTimer();
  }

  waiting_for_load_ = false;

  if (use_page_settled_monitor_) {
    // PageSettledMonitor handles its own load signal.
    return;
  }

  if (IsPdf() ||
      web_contents()->GetVisibility() == content::Visibility::HIDDEN ||
      base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kPageContentAnnotationsSkipFCPWaitForTesting)) {
    // Pdfs and hidden tabs don't provide a reliable FirstContentfulPaint
    // signal, so skip waiting for it for these Documents.
    waiting_for_fcp_ = false;
  }

  MaybeScheduleExtraction();
}

void AnnotatedPageContentRequest::OnFirstContentfulPaintInPrimaryMainFrame(
    base::TimeTicks presentation_time) {
  if (use_page_settled_monitor_) {
    // PageSettledMonitor handles its own contentful paint signal.
    return;
  }
  waiting_for_fcp_ = false;
  MaybeScheduleExtraction();
}

void AnnotatedPageContentRequest::OnPageSettled() {
  waiting_for_page_settled_ = false;
  MaybeScheduleExtraction();

  if (page_settled_callback_for_testing_) {
    std::move(page_settled_callback_for_testing_).Run();
  }
}

void AnnotatedPageContentRequest::ResetOutgoingPageState() {
  lifecycle_ = Lifecycle::kInitial;
  waiting_for_fcp_ = false;
  waiting_for_load_ = false;
  waiting_for_page_settled_ = false;
  navigation_commit_timer_ = std::nullopt;
  active_page_settled_monitor_.reset();
  cached_content_ = std::nullopt;

  // Drop pending extraction request for the previous page, if any.
  weak_factory_.InvalidateWeakPtrs();

  stop_loading_timer_ = std::nullopt;
  extraction_timer_ = std::nullopt;

  ResolveAllCallbacksWith(std::nullopt);
}

void AnnotatedPageContentRequest::ResetForNewNavigation(bool is_same_document) {
  content::Page& current_page = web_contents()->GetPrimaryPage();
  base::WeakPtr<content::Page> old_page =
      std::exchange(primary_page_, current_page.GetWeakPtr());

  ResetOutgoingPageState();

  lifecycle_ = Lifecycle::kNavigated;

  // We don't have reliable load and FCP signals for same-document navigations.
  // So we assume the content is ready as soon as the navigation commits.
  waiting_for_fcp_ = !is_same_document;
  waiting_for_load_ = !is_same_document;

  waiting_for_page_settled_ = true;
  is_same_document_navigation_ = is_same_document;
  navigation_commit_timer_ = base::ElapsedTimer();

  if (is_same_document) {
    PageContext::ClearLogicalPageHandle(
        base::PassKey<AnnotatedPageContentRequest>(), current_page);
  } else if (old_page && old_page.get() != &current_page) {
    PageContext::ClearLogicalPageHandle(
        base::PassKey<AnnotatedPageContentRequest>(), *old_page);
  }

  page_content_extraction_service_->OnNewNavigation(
      get_tab_id_callback_.Run(web_contents()), web_contents(),
      is_same_document);
}

void AnnotatedPageContentRequest::MaybeScheduleExtraction(bool on_hide) {
  MaybeRecordReadyToExtractMetrics();

  std::optional<TriggerSource> trigger_source =
      ShouldScheduleExtraction(on_hide);
  if (!trigger_source) {
    return;
  }

  lifecycle_ = Lifecycle::kScheduled;

  content::GetUIThreadTaskRunner()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&AnnotatedPageContentRequest::OnExtractionTimerFired,
                     weak_factory_.GetWeakPtr(), *trigger_source),
      use_page_settled_monitor_
          ? features::GetPageSettledCaptureDelay()
          : features::GetAnnotatedPageContentCaptureDelay());
}

void AnnotatedPageContentRequest::OnExtractionTimerFired(
    TriggerSource trigger_source) {
  // If there was a navigation in between the delay, skip extraction.
  if (lifecycle_ != Lifecycle::kScheduled) {
    return;
  }

  StartExtraction(trigger_source);
}

void AnnotatedPageContentRequest::StartExtraction(
    TriggerSource trigger_source) {
  lifecycle_ = Lifecycle::kRunning;

  // We don't record metrics for same-document navigations.
  if (stop_loading_timer_) {
    extraction_timer_ = base::ElapsedTimer();

    if (trigger_source == TriggerSource::kOnLoad) {
      base::UmaHistogramTimes(
          "OptimizationGuide.PageContentExtraction.AutomaticOnLoad."
          "StabilityLatency",
          stop_loading_timer_->Elapsed());
    }
  }

  if (IsPdf()) {
#if BUILDFLAG(ENABLE_PDF)
    RequestPdf(trigger_source);
#endif  // BUILDFLAG(ENABLE_PDF)
  } else {
    RecordRequestType(ExtractionRequestType::kAnnotatedPageContent);
    RequestAnnotatedPageContentSync(trigger_source);
  }
}

void AnnotatedPageContentRequest::RequestAnnotatedPageContentSync(
    TriggerSource trigger_source) {
  TRACE_EVENT0("browser",
               "AnnotatedPageContentRequest::RequestAnnotatedPageContentSync");

  // Note: This is not fetching pdfs since we do not want to cache pdfs in disk
  // in PageContentCache.
  FetchPageContextOptions options;
  options.annotated_page_content_options = options_->Clone();
  if (features::kPageContentCacheEnableScreenshot.Get()) {
    ScreenshotOptions::ScreenshotCollectionOptions
        screenshot_collection_options;
    screenshot_collection_options.screenshot_image_format =
        ScreenshotOptions::ScreenshotImageFormat::kPng;
    options.screenshot_options =
        ScreenshotOptions::ViewportOnly(std::nullopt, std::nullopt);
  }
  base::WeakPtr<AnnotatedPageContentRequest> weak_this =
      weak_factory_.GetWeakPtr();
  LogicalPageHandle& logical_page = PageContext::GetOrCreateLogicalPageHandle(
      web_contents()->GetPrimaryPage());
  fetch_page_context_callback_.Run(
      *web_contents(), options, /*progress_listener=*/nullptr,
      base::BindOnce(&AnnotatedPageContentRequest::OnPageContextFetched,
                     weak_this, trigger_source,
                     ScopedStageExecutionTracker::CreateForRootStage(
                         kStageName, logical_page)));
  if (!weak_this) {
    return;
  }

  if (include_inner_text_) {
    content_extraction::GetInnerText(
        *web_contents()->GetPrimaryMainFrame(), std::nullopt,
        base::BindOnce(&AnnotatedPageContentRequest::OnInnerTextReceived,
                       weak_factory_.GetWeakPtr(), base::TimeTicks::Now()));
  }
}

std::optional<AnnotatedPageContentRequest::TriggerSource>
AnnotatedPageContentRequest::ShouldScheduleExtraction(bool on_hide) const {
  if (!ShouldAllowPageContentExtraction()) {
    return std::nullopt;
  }

  // If the page is not loaded/stabilized, the extraction would not work.
  if (!IsPageReadyForExtraction()) {
    return std::nullopt;
  }

  if (lifecycle_ == Lifecycle::kInitial ||
      lifecycle_ == Lifecycle::kScheduled ||
      lifecycle_ == Lifecycle::kRunning) {
    // Until the initial navigation completes, extraction is disallowed.
    // Otherwise, an extraction is already scheduled or running, no need to
    // duplicate.
    return std::nullopt;
  }

  auto triggering_mode = features::GetPageContentExtractionTriggeringMode();
  bool trigger_on_hide =
      triggering_mode ==
          features::PageContentExtractionTriggeringMode::kOnHidden ||
      triggering_mode ==
          features::PageContentExtractionTriggeringMode::kOnLoadAndHidden;

  // PDF extraction skips the on-hidden trigger to avoid redundant extraction of
  // static content.
  if (trigger_on_hide && !IsPdf()) {
    // We trigger extraction any time the page transitions to hidden, or if the
    // page finished loading while already in the background.
    bool newly_hidden =
        on_hide || (lifecycle_ == Lifecycle::kNavigated && is_hidden_);
    if (newly_hidden) {
      CHECK(is_hidden_);
      return TriggerSource::kOnHidden;
    }
  } else if (base::FeatureList::IsEnabled(
                 features::kAnnotatedPageContentExtractionOnHideFix) &&
             on_hide) {
    // Ignore visibility events when not configured to trigger on hide, or if
    // the page is a PDF (which skips on-hidden triggers). This prevents
    // triggering on hide when observers register after load is complete and the
    // page is stable.
    return std::nullopt;
  }

  if (lifecycle_ != Lifecycle::kNavigated) {
    return std::nullopt;
  }

  bool trigger_on_load =
      triggering_mode ==
          features::PageContentExtractionTriggeringMode::kOnLoad ||
      triggering_mode ==
          features::PageContentExtractionTriggeringMode::kOnLoadAndHidden;

  if (trigger_on_load || !on_demand_callbacks_.empty()) {
    CHECK(!base::FeatureList::IsEnabled(
              features::kAnnotatedPageContentExtractionOnHideFix) ||
          !on_hide);
    if (!on_demand_callbacks_.empty()) {
      return TriggerSource::kOnDemand;
    }
    return TriggerSource::kOnLoad;
  }

  return std::nullopt;
}

void AnnotatedPageContentRequest::OnPageContextFetched(
    TriggerSource trigger_source,
    ScopedStageExecutionTracker tracker,
    FetchPageContextResultCallbackArg result) {
  lifecycle_ = Lifecycle::kExtracted;

  base::UmaHistogramEnumeration(
      "OptimizationGuide.PageContentExtraction.TriggerSource", trigger_source);

  // When using PageSettledMonitor, it's possible for the page to be considered
  // "settled" (triggering extraction) before the browser considers it to have
  // "stopped loading". If `DidStopLoading()` fires while an extraction is
  // already in progress, `stop_loading_timer_` will be initialized, but
  // `extraction_timer_` will remain null (since it is only initialized in
  // StartExtraction if `stop_loading_timer_` already exists). In this race
  // condition, we simply skip recording the AutomaticOnLoad latency metrics.
  if (!use_page_settled_monitor_) {
    CHECK_EQ(stop_loading_timer_.has_value(), extraction_timer_.has_value());
  }

  if (trigger_source == TriggerSource::kOnLoad && extraction_timer_) {
    CHECK(stop_loading_timer_);
    base::UmaHistogramTimes(
        "OptimizationGuide.PageContentExtraction.AutomaticOnLoad."
        "ExtractionLatency",
        extraction_timer_->Elapsed());
    base::UmaHistogramTimes(
        "OptimizationGuide.PageContentExtraction.AutomaticOnLoad."
        "OverallLatency",
        stop_loading_timer_->Elapsed());
  }

  // The page context result is null.
  if (!result.has_value() || !result.value()) {
    tracker.SetExecutionStatus(ScopedStageExecutionTracker::Status::kFailed);
    ResolveAllCallbacksWith(std::nullopt);
    return;
  }

  base::Time extraction_time = base::Time::Now();
  FetchPageContextResult& page_content_result = *result.value();

  // Retrieve screenshot data. Screenshot data must be retrieved before
  // `TakePageContent` to avoid use-after-move.
  std::vector<uint8_t> screenshot_data;
  if (page_content_result.screenshot_result.has_value()) {
    screenshot_data = std::move(
        page_content_result.screenshot_result.value().screenshot_data);
  }

  // Calculate server upload eligibility. Note this applies to the result if and
  // only if it holds an APC. Eligibility must be calculated before
  // `TakePageContent` to avoid use-after-move.
  bool is_eligible_for_server_upload = false;
  if (ContainsAnnotatedPageContent(page_content_result)) {
    GURL url = web_contents()->GetLastCommittedURL();
    is_eligible_for_server_upload =
        !page_context_eligibility_ ||
        optimization_guide::IsPageContextEligible(
            url.GetHost(), url.GetPath(),
            optimization_guide::GetFrameMetadataFromPageContent(
                page_content_result.annotated_page_content_result.value()),
            page_context_eligibility_);
  }

  // Take either the APC or PDF text from the result.
  std::optional<PageContent> page_content =
      TakePageContent(std::move(page_content_result));

  // Cannot find APC or PDF text in page context result.
  if (!page_content) {
    tracker.SetExecutionStatus(ScopedStageExecutionTracker::Status::kFailed);
    ResolveAllCallbacksWith(/*result=*/std::nullopt);
    return;
  }

  tracker.SetExecutionStatus(ScopedStageExecutionTracker::Status::kSucceeded);
  if (IsPDFTextPtr(page_content.value())) {
    // Note: Unlike APC result, PDF text result is not stored to the
    // `cached_content_` below, which is used for supporting on-demand APC
    // fetching.
    // TODO(b/487632737): Investigate the support for on-demand PDF text
    // extraction, which may require storing the result to `cached_content_`.
    page_content_extraction_service_->OnPageContentExtracted(
        web_contents()->GetPrimaryPage(), tracker, page_content.value(),
        screenshot_data, get_tab_id_callback_.Run(web_contents()),
        extraction_time);
    ResolveAllCallbacksWith(/*result=*/std::nullopt);
    return;
  }

  // Fill the cache before notifying `page_content_extraction_service_` so that
  // observers querying cached content or server upload eligibility during
  // `OnPageContentExtracted()` see the newly extracted result.
  cached_content_.emplace(
      ExtractedPageContentResult(GetAnnotatedPageContentPtrFromPageContent(
                                     std::move(page_content.value())),
                                 extraction_time, is_eligible_for_server_upload,
                                 std::move(screenshot_data)));
  scoped_refptr<const RefCountedAnnotatedPageContent> annotated_page_content =
      cached_content_->result.page_content;
  CHECK(annotated_page_content);

  base::WeakPtr<AnnotatedPageContentRequest> weak_this =
      weak_factory_.GetWeakPtr();

  page_content_extraction_service_->OnPageContentExtracted(
      web_contents()->GetPrimaryPage(), tracker, annotated_page_content,
      cached_content_->result.screenshot_data,
      get_tab_id_callback_.Run(web_contents()), extraction_time);

  if (!weak_this) {
    return;
  }

  RecordAnnotatedPageContentMetrics(annotated_page_content->data);

  if (HasPendingCallbacks()) {
    ResolveAllCallbacksWith(GetCachedContent());
    if (!weak_this) {
      return;
    }
  }

  // Replace the parsed form in the cache with a compressed one, produced off
  // the UI thread. (The cache may have been reset or replaced during the
  // callbacks.)
  if (cached_content_ &&
      cached_content_->result.page_content == annotated_page_content &&
      base::FeatureList::IsEnabled(
          features::kPageContentExtractionCompressCache)) {
    base::OnceCallback<std::optional<std::string>()> compress_task =
        base::BindOnce(&SerializeAndCompressPageContent,
                       annotated_page_content);
    // Use `USER_VISIBLE` rather than `BEST_EFFORT` so parsed protos are
    // compressed and freed promptly (including during startup/session restore,
    // when `BEST_EFFORT` tasks are fenced).
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::TaskPriority::USER_VISIBLE}, std::move(compress_task),
        base::BindOnce(&AnnotatedPageContentRequest::OnPageContentCompressed,
                       weak_factory_.GetWeakPtr(),
                       std::move(annotated_page_content)));
  }
}

void AnnotatedPageContentRequest::OnPageContentCompressed(
    scoped_refptr<const RefCountedAnnotatedPageContent> page_content,
    std::optional<std::string> compressed) {
  // Leave the parsed proto in place if background compression failed.
  if (!compressed || compressed->empty()) {
    return;
  }
  // Drop stale replies if the cache was cleared (e.g. on navigation) or
  // replaced by a newer extraction while compression was in flight.
  if (!cached_content_ ||
      cached_content_->result.page_content != page_content) {
    return;
  }
  CHECK(!cached_content_->compressed_page_content.has_value());
  cached_content_->compressed_page_content = std::move(*compressed);
  cached_content_->result.page_content.reset();
}

std::optional<ExtractedPageContentResult>
AnnotatedPageContentRequest::GetCachedContent() {
  if (!cached_content_) {
    return std::nullopt;
  }
  if (cached_content_->result.page_content) {
    return cached_content_->result;
  }
  if (!cached_content_->compressed_page_content) {
    return std::nullopt;
  }
  CHECK(!cached_content_->compressed_page_content->empty());
  base::ElapsedTimer timer;
  std::string serialized;
  if (!compression::GzipUncompress(*cached_content_->compressed_page_content,
                                   &serialized)) {
    base::UmaHistogramEnumeration(
        "OptimizationGuide.PageContentExtraction.CachedContent."
        "DecompressionResult",
        CachedContentDecompressionResult::kDecompressionFailed);
    cached_content_->ClearContent();
    return std::nullopt;
  }
  auto parsed = base::MakeRefCounted<RefCountedAnnotatedPageContent>();
  if (!parsed->data.ParseFromString(serialized)) {
    base::UmaHistogramEnumeration(
        "OptimizationGuide.PageContentExtraction.CachedContent."
        "DecompressionResult",
        CachedContentDecompressionResult::kParseFailed);
    cached_content_->ClearContent();
    return std::nullopt;
  }
  base::UmaHistogramEnumeration(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "DecompressionResult",
      CachedContentDecompressionResult::kSuccess);
  base::UmaHistogramTimes(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "DecompressionLatency",
      timer.Elapsed());
  ExtractedPageContentResult inflated = cached_content_->result;
  inflated.page_content = std::move(parsed);
  return inflated;
}

AnnotatedPageContentRequest::CachedContent::CachedContent(
    ExtractedPageContentResult result)
    : result(std::move(result)) {
  CHECK(this->result.page_content);
}
AnnotatedPageContentRequest::CachedContent::CachedContent(
    CachedContent&&) noexcept = default;
AnnotatedPageContentRequest::CachedContent&
AnnotatedPageContentRequest::CachedContent::operator=(CachedContent&&) =
    default;
AnnotatedPageContentRequest::CachedContent::~CachedContent() = default;

void AnnotatedPageContentRequest::CachedContent::ClearContent() {
  result.page_content.reset();
  result.extraction_timestamp = base::Time();
  std::vector<uint8_t>().swap(result.screenshot_data);
  compressed_page_content.reset();
}

void AnnotatedPageContentRequest::OnInnerTextReceived(
    base::TimeTicks start_time,
    std::unique_ptr<content_extraction::InnerTextResult> result) {
  if (!result) {
    return;
  }
  UMA_HISTOGRAM_TIMES("OptimizationGuide.InnerText.TotalLatency",
                      base::TimeTicks::Now() - start_time);
  UMA_HISTOGRAM_CUSTOM_COUNTS("OptimizationGuide.InnerText.TotalSize2",
                              result->inner_text.length() / 1024, 10, 5000, 50);
}

void AnnotatedPageContentRequest::RecordAnnotatedPageContentMetrics(
    const optimization_guide::proto::AnnotatedPageContent& proto) {
  // Note: Similar structural and performance metrics are recorded globally (but
  // without caller/client granularity) during extraction in
  // PageContentProtoProvider.
  //
  // TODO(b/515360778): Consider granularizing the global metrics in
  // PageContentProtoProvider by caller/client to avoid duplicate metrics
  // gathering.
  base::ThreadPool::PostTask(
      FROM_HERE, {base::TaskPriority::BEST_EFFORT},
      base::BindOnce(
          [](const optimization_guide::proto::AnnotatedPageContent proto) {
            optimization_guide::ContentNodeMetrics metrics;
            optimization_guide::ComputeContentNodeMetrics(proto.root_node(),
                                                          &metrics);

            size_t proto_size = proto.ByteSizeLong();
            UMA_HISTOGRAM_CUSTOM_COUNTS(
                "OptimizationGuide.PageContentExtraction.AnnotatedPageContent."
                "ProtoSize",
                proto_size / 1024, 10, 5000, 50);
            UMA_HISTOGRAM_CUSTOM_COUNTS(
                "OptimizationGuide.PageContentExtraction.AnnotatedPageContent."
                "NodeCount",
                metrics.node_count, 1,
                optimization_guide::kMaxNodeLimitForMetrics, 50);
            UMA_HISTOGRAM_CUSTOM_COUNTS(
                "OptimizationGuide.PageContentExtraction.AnnotatedPageContent."
                "WordCount",
                metrics.word_count, 1,
                optimization_guide::kMaxWordLimitForMetrics, 50);
          },
          proto));
}

#if BUILDFLAG(ENABLE_PDF)
void AnnotatedPageContentRequest::RequestPdf(TriggerSource trigger_source) {
  CHECK(IsPdf());

  if (auto* pdf_helper =
          pdf::PDFDocumentHelper::MaybeGetForWebContents(*web_contents())) {
    // If the PDF content request callback is not run in the end because the
    // PDF load never completes, this will record the status to the histogram.
    base::ScopedClosureRunner metrics_recorder(base::BindOnce([]() {
      RecordPDFDocumentStatus(PDFDocumentStatus::kLoadNotComplete);
    }));

    // TODO(b/422120832): Replace `RegisterForDocumentLoadComplete` with the
    // `PDFDocumentHelper::IsDocumentLoadComplete` check once
    // `PageSettledMonitor` is enabled by default. `PageSettledMonitor` already
    // waits for PDF document load complete. However, a load complete check is
    // still required as `PageSettledMonitor` notifies page settled when it
    // times out. In this case, the PDF document may not complete loading.
    if (is_pdf_text_extraction_enabled_) {
      LogicalPageHandle& logical_page =
          PageContext::GetOrCreateLogicalPageHandle(
              web_contents()->GetPrimaryPage());
      pdf_helper->RegisterForDocumentLoadComplete(
          base::BindOnce(&AnnotatedPageContentRequest::RequestPdfText,
                         weak_factory_.GetWeakPtr(), trigger_source,
                         ScopedStageExecutionTracker::CreateForRootStage(
                             kStageName, logical_page),
                         std::move(metrics_recorder)));
    } else {
      pdf_helper->RegisterForDocumentLoadComplete(base::BindOnce(
          &AnnotatedPageContentRequest::RequestPdfPageCount,
          weak_factory_.GetWeakPtr(), std::move(metrics_recorder)));
    }
  } else {
    RecordPDFDocumentStatus(PDFDocumentStatus::kPDFDocumentHelperUnavailable);
  }

  // Requests for PDFs are synchronously rejected in
  // RefreshExtractedPageContentAndEligibilityForPage. Therefore, they never get
  // added to the on_demand_callbacks_ queue, so it will always be empty here.
  CHECK(on_demand_callbacks_.empty());

  ResolveAllCallbacksWith(std::nullopt);
}

void AnnotatedPageContentRequest::RequestPdfPageCount(
    base::ScopedClosureRunner metrics_recorder) {
  CHECK(IsPdf());

  RecordRequestType(ExtractionRequestType::kPDFPageCount);
  RecordPDFDocumentStatus(PDFDocumentStatus::kLoadComplete);
  std::ignore = metrics_recorder.Release();

  lifecycle_ = Lifecycle::kExtracted;

  if (auto* pdf_helper =
          pdf::PDFDocumentHelper::MaybeGetForWebContents(*web_contents())) {
    // Fetch zero PDF bytes to just receive the total page count.
    pdf_helper->GetPdfBytes(
        /*size_limit=*/0,
        base::BindOnce(
            &RecordPdfPageCountMetrics,
            web_contents()->GetPrimaryMainFrame()->GetPageUkmSourceId()));
  }
}

void AnnotatedPageContentRequest::RequestPdfText(
    TriggerSource trigger_source,
    ScopedStageExecutionTracker tracker,
    base::ScopedClosureRunner metrics_recorder) {
  TRACE_EVENT0("browser", "AnnotatedPageContentRequest::RequestPdfText");
  CHECK(IsPdf());

  RecordRequestType(ExtractionRequestType::kPDFText);
  RecordPDFDocumentStatus(PDFDocumentStatus::kLoadComplete);
  std::ignore = metrics_recorder.Release();

  FetchPageContextOptions options;
  options.pdf_options.emplace(PdfOptions::Format::kText,
                              features::MaxPDFTextExtractionByteSize());

  // PDF text extraction is requested after PDF document load complete. If
  // `PageSettledMonitor` is not used, there is an additional 3-second delay
  // before the extraction (see `kAnnotatedPageContentCaptureDelay`).
  fetch_page_context_callback_.Run(
      *web_contents(), options, /*progress_listener=*/nullptr,
      base::BindOnce(&AnnotatedPageContentRequest::OnPageContextFetched,
                     weak_factory_.GetWeakPtr(), trigger_source,
                     std::move(tracker)));
}
#endif  // BUILDFLAG(ENABLE_PDF)

void AnnotatedPageContentRequest::OnPageContextEligibilityAPILoaded(
    optimization_guide::PageContextEligibility* page_context_eligibility) {
  page_context_eligibility_ = page_context_eligibility;
}

std::optional<ExtractedPageContentResult>
AnnotatedPageContentRequest::GetCachedContentAndEligibility(bool log_metrics) {
  std::optional<ExtractedPageContentResult> result = GetCachedContent();
  if (log_metrics) {
    base::UmaHistogramBoolean(
        "OptimizationGuide.PageContentExtraction.IsCacheHit",
        result.has_value());
  }
  return result;
}

base::Time AnnotatedPageContentRequest::GetCachedExtractionTimestamp() const {
  return cached_content_ ? cached_content_->result.extraction_timestamp
                         : base::Time();
}

std::optional<bool> AnnotatedPageContentRequest::GetServerUploadEligibility() {
  return cached_content_
             ? std::make_optional(
                   cached_content_->result.is_eligible_for_server_upload)
             : std::nullopt;
}

bool AnnotatedPageContentRequest::IsPdf() const {
  return web_contents()->GetContentsMimeType() == pdf::kPDFMimeType;
}

bool AnnotatedPageContentRequest::ShouldAllowPageContentExtraction() const {
  // Setting `is_on_demand` to true when there are pending callbacks does not
  // risk allowing automatic extractions unnecessarily because concurrent
  // extractions are prevented by the lifecycle state machine
  // (kScheduled/kRunning checks), and `on_demand_callbacks_` is cleared
  // whenever an extraction completes or is cancelled.
  return page_content_extraction_service_->ShouldEnablePageContentExtraction(
      /*is_on_demand=*/!on_demand_callbacks_.empty());
}

bool AnnotatedPageContentRequest::ShouldAsyncWaitForExtraction() const {
  if (!ShouldAllowPageContentExtraction()) {
    return false;
  }

  if (IsPdf()) {
    CHECK(!cached_content_.has_value());
    return false;
  }

  switch (lifecycle_) {
    case Lifecycle::kInitial:
      return false;
    case Lifecycle::kNavigated: {
      bool is_on_hidden_mode =
          features::GetPageContentExtractionTriggeringMode() ==
          features::PageContentExtractionTriggeringMode::kOnHidden;
      if (is_on_hidden_mode && !is_hidden_) {
        // In 'on hidden' mode, extraction is only triggered when the page
        // becomes hidden. If it is currently visible, no extraction is
        // scheduled yet, so we return false to avoid waiting indefinitely.
        CHECK(!cached_content_.has_value());
        return false;
      }
      return true;
    }
    case Lifecycle::kScheduled:
    case Lifecycle::kRunning:
      return true;
    case Lifecycle::kExtracted:
      return false;
  }
}

void AnnotatedPageContentRequest::GetCachedContentAndEligibilityAsync(
    GetExtractedPageContentAndEligibilityCallback callback) {
  if (ShouldAsyncWaitForExtraction()) {
    base::UmaHistogramBoolean(
        "OptimizationGuide.PageContentExtraction.IsCacheHit", false);
    pending_content_callbacks_.push_back(std::move(callback));
    return;
  }
  std::move(callback).Run(GetCachedContentAndEligibility());
}

void AnnotatedPageContentRequest::GetServerUploadEligibilityAsync(
    GetServerUploadEligibilityCallback callback) {
  if (ShouldAsyncWaitForExtraction()) {
    pending_eligibility_callbacks_.push_back(std::move(callback));
    return;
  }
  std::move(callback).Run(GetServerUploadEligibility());
}

void AnnotatedPageContentRequest::GetContentAndEligibilityAsync(
    GetExtractedPageContentAndEligibilityCallback callback) {
  // Attempt on-demand extraction if the page has navigated, but the initial
  // extraction hasn't been triggered yet.
  if (lifecycle_ == Lifecycle::kNavigated) {
    base::UmaHistogramBoolean(
        "OptimizationGuide.PageContentExtraction.IsCacheHit", false);
    RefreshExtractedPageContentAndEligibilityForPage(std::move(callback));
    return;
  }

  // Otherwise, the previous or scheduled extraction is sufficient.
  GetCachedContentAndEligibilityAsync(std::move(callback));
}

void AnnotatedPageContentRequest::
    RefreshExtractedPageContentAndEligibilityForPage(
        GetExtractedPageContentAndEligibilityCallback callback) {
  PageContentExtractionEnablementReason enablement_source =
      page_content_extraction_service_
          ->GetPageContentExtractionEnablementReason(/*is_on_demand=*/true);

  base::UmaHistogramEnumeration(
      "OptimizationGuide.PageContentExtraction.OnDemand.EnabledReason",
      enablement_source);

  if (enablement_source == PageContentExtractionEnablementReason::kDisabled) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  base::UmaHistogramBoolean(
      "OptimizationGuide.PageContentExtraction.OnDemand.IsPDF", IsPdf());

  // PDF text is extracted when 'AnnotatedPageContentPDFTextExtraction' feature
  // is enabled. However, the result is never cached.
  if (IsPdf()) {
    CHECK(!cached_content_.has_value());
    std::move(callback).Run(std::nullopt);
    return;
  }

  base::UmaHistogramEnumeration(
      "OptimizationGuide.PageContentExtraction.OnDemand.StateAtRequest2",
      lifecycle_);

  auto wrapped_callback =
      base::BindOnce(&RecordAndReturnOnDemandExtractionResult,
                     base::ElapsedTimer())
          .Then(std::move(callback));
  on_demand_callbacks_.push_back(std::move(wrapped_callback));

  // This on-demand request must coordinate with the automatic extraction.
  if (on_demand_callbacks_.size() == 1) {
    switch (lifecycle_) {
      case Lifecycle::kNavigated:
        // The initial extraction has not been scheduled. Force it to be
        // scheduled if the page is ready. This is a no-op unless the
        // triggering mode is "on hidden" only.
        // TODO(b/490161242): Consider shortening the delay based on how long
        // ago the page navigated.
        MaybeScheduleExtraction();
        break;
      case Lifecycle::kInitial:
      case Lifecycle::kScheduled:
      case Lifecycle::kRunning:
        // Initial navigation not complete, or already scheduled or running.
        // Wait for it.
        break;
      case Lifecycle::kExtracted:
        // The previous extraction is complete. Start a new one immediately.
        StartExtraction(TriggerSource::kOnDemand);
        break;
    }
  }
}

bool AnnotatedPageContentRequest::HasPendingCallbacks() const {
  return !on_demand_callbacks_.empty() || !pending_content_callbacks_.empty() ||
         !pending_eligibility_callbacks_.empty();
}

void AnnotatedPageContentRequest::ResolveAllCallbacksWith(
    const std::optional<ExtractedPageContentResult>& result) {
  if (HasPendingCallbacks()) {
    base::UmaHistogramCounts100(
        "OptimizationGuide.PageContentExtraction.OnDemand."
        "PendingCallbacksBatched",
        on_demand_callbacks_.size());
    base::UmaHistogramCounts100(
        "OptimizationGuide.PageContentExtraction.Async."
        "PendingContentCallbacksBatched",
        pending_content_callbacks_.size());
    base::UmaHistogramCounts100(
        "OptimizationGuide.PageContentExtraction.Async."
        "PendingEligibilityCallbacksBatched",
        pending_eligibility_callbacks_.size());
  }

  auto on_demand_callbacks = std::exchange(on_demand_callbacks_, {});
  auto pending_content_callbacks =
      std::exchange(pending_content_callbacks_, {});
  auto pending_eligibility_callbacks =
      std::exchange(pending_eligibility_callbacks_, {});

  // TODO(b/490161242): Consider wrapping the screenshot data (or the whole
  // ExtractedPageContentResult) in a scoped_refptr to avoid copying for each of
  // the callbacks.
  for (auto& callback : on_demand_callbacks) {
    std::move(callback).Run(result);
  }

  for (auto& callback : pending_content_callbacks) {
    std::move(callback).Run(result);
  }

  std::optional<bool> server_eligibility =
      result ? std::make_optional(result->is_eligible_for_server_upload)
             : std::nullopt;
  for (auto& callback : pending_eligibility_callbacks) {
    std::move(callback).Run(server_eligibility);
  }
}

void AnnotatedPageContentRequest::MaybeRecordReadyToExtractMetrics() {
  if (!navigation_commit_timer_ || !IsPageReadyForExtraction()) {
    return;
  }

  base::TimeDelta elapsed = navigation_commit_timer_->Elapsed();

  base::UmaHistogramTimes(
      base::StrCat(
          {"OptimizationGuide.PageContentExtraction.NavigationToReadyLatency.",
           is_same_document_navigation_ ? "SameDocument" : "CrossDocument"}),
      elapsed);

  ukm::builders::OptimizationGuide_PageContentExtraction(
      web_contents()->GetPrimaryMainFrame()->GetPageUkmSourceId())
      .SetIsSameDocument(is_same_document_navigation_)
      .SetNavigationToReadyLatencyMs(
          ukm::GetExponentialBucketMinForUserTiming(elapsed.InMilliseconds()))
      .Record(ukm::UkmRecorder::Get());

  navigation_commit_timer_.reset();
}

bool AnnotatedPageContentRequest::IsPageReadyForExtraction() const {
  return use_page_settled_monitor_ ? !waiting_for_page_settled_
                                   : (!waiting_for_fcp_ && !waiting_for_load_);
}
void AnnotatedPageContentRequest::OnVisibilityChanged(
    content::Visibility visibility) {
  bool was_hidden = is_hidden_;
  is_hidden_ = visibility == content::Visibility::HIDDEN;
  if (is_hidden_ == was_hidden) {
    return;
  }

  page_content_extraction_service_->OnVisibilityChanged(
      get_tab_id_callback_.Run(web_contents()), web_contents(), visibility);

  if (is_hidden_) {
    MaybeScheduleExtraction(/*on_hide=*/true);
  }
}

void AnnotatedPageContentRequest::SetPageSettledCallbackForTesting(  // IN-TEST
    base::OnceClosure callback) {
  page_settled_callback_for_testing_ = std::move(callback);
}

}  // namespace page_content_annotations
