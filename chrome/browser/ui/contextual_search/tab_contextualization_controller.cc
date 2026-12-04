// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/contextual_search/tab_contextualization_controller.h"

#include <algorithm>
#include <tuple>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "chrome/browser/page_content_annotations/page_content_extraction_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "components/lens/lens_features.h"
#include "components/optimization_guide/content/browser/page_context_eligibility.h"
#include "components/page_content_annotations/content/page_content_extraction_service.h"
#include "components/page_content_annotations/core/page_content_extraction_types.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "pdf/buildflags.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/gfx/geometry/size.h"
#include "url/origin.h"

#if BUILDFLAG(ENABLE_PDF)
#include "components/pdf/browser/pdf_document_helper.h"
#include "pdf/mojom/pdf.mojom.h"
#endif  // BUILDFLAG(ENABLE_PDF)

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/flags/android/chrome_feature_list.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace lens {

namespace {

// Timeout for `CopyFromSurfaceSecure()` when capturing a tab screenshot. If a
// background tab's current `LocalSurfaceId` has no activated `viz::Surface`
// (for example, when the tab was hidden or resized before its renderer
// submitted a compositor frame for the new surface ID),
// `PendingCopyOutputRequest` in Viz will time out instead of stalling
// `GetPageContext()` indefinitely, allowing page context extraction to complete
// with the annotated page content.
constexpr base::TimeDelta kCaptureScreenshotTimeout = base::Seconds(1);
#if !BUILDFLAG(IS_ANDROID)
constexpr base::TimeDelta kDesktopPendingPageContextFlushTimeout =
    base::Seconds(5);

bool CanFlushDeferredDesktopPageContext(content::WebContents* web_contents) {
  return web_contents &&
         !web_contents->HasUncommittedNavigationInPrimaryMainFrame() &&
         web_contents->GetPrimaryMainFrame()->IsRenderFrameLive() &&
         !web_contents->IsCrashed();
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace

DEFINE_USER_DATA(TabContextualizationController);

TabContextualizationController::TabContextualizationController(
    tabs::TabInterface* tab)
    : content::WebContentsObserver(tab->GetContents()),
      scoped_unowned_user_data_(tab->GetUnownedUserDataHost(), *this),
      tab_(tab) {
  will_discard_contents_subscription_ = tab->RegisterWillDiscardContents(
      base::BindRepeating(&TabContextualizationController::WillDiscardContents,
                          weak_ptr_factory_.GetWeakPtr()));
  will_detach_subscription_ = tab->RegisterWillDetach(
      base::BindRepeating(&TabContextualizationController::WillDetach,
                          weak_ptr_factory_.GetWeakPtr()));
  screenshot_task_runner_ = base::ThreadPool::CreateTaskRunner(
      {base::TaskPriority::USER_VISIBLE,
       base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN});
  CreatePageContextEligibilityAPI();
}

TabContextualizationController::~TabContextualizationController() {
  CancelInFlightPageContextRequests();
  CompleteDeferredPageContextRequests(false);
}

void TabContextualizationController::WillDiscardContents(
    tabs::TabInterface* tab,
    content::WebContents* old_contents,
    content::WebContents* new_contents) {
  is_page_context_eligible_ = false;
  did_first_visually_non_empty_paint_ = false;
  did_dom_content_loaded_ = false;
  CancelInFlightPageContextRequests();
  CompleteDeferredPageContextRequests(false);
  Observe(new_contents);
}

TabContextualizationController* TabContextualizationController::From(
    tabs::TabInterface* tab) {
  return tab ? Get(tab->GetUnownedUserDataHost()) : nullptr;
}

void TabContextualizationController::CreatePageContextEligibilityAPI() {
  optimization_guide::PageContextEligibility::GetAsync(base::BindOnce(
      &TabContextualizationController::OnPageContextEligibilityAPILoaded,
      weak_ptr_factory_.GetWeakPtr()));
}

void TabContextualizationController::OnPageContextEligibilityAPILoaded(
    optimization_guide::PageContextEligibility* page_context_eligibility) {
  page_context_eligibility_ = page_context_eligibility;
}

void TabContextualizationController::PrimaryPageChanged(content::Page& page) {
  is_page_context_eligible_ = false;
  did_first_visually_non_empty_paint_ = false;
  did_dom_content_loaded_ = false;
  if (deferred_page_context_requests_.empty()) {
    pending_page_context_timer_.Stop();
  }
  CancelInFlightPageContextRequests();
}

void TabContextualizationController::WillDetach(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  is_page_context_eligible_ = false;
  CancelInFlightPageContextRequests();
  CompleteDeferredPageContextRequests(false);
}

void TabContextualizationController::
    DocumentOnLoadCompletedInPrimaryMainFrame() {
  MaybeCompleteDeferredPageContextRequests();
}

void TabContextualizationController::DidFirstVisuallyNonEmptyPaint() {
  did_first_visually_non_empty_paint_ = true;
  MaybeCompleteDeferredPageContextRequests();
}

void TabContextualizationController::DOMContentLoaded(
    content::RenderFrameHost* render_frame_host) {
  if (!render_frame_host->IsInPrimaryMainFrame()) {
    return;
  }
  did_dom_content_loaded_ = true;
  MaybeCompleteDeferredPageContextRequests();
}

void TabContextualizationController::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame()) {
    return;
  }
#if !BUILDFLAG(IS_ANDROID)
  if (navigation_handle->HasCommitted() &&
      !deferred_page_context_requests_.empty()) {
    MaybeStartDesktopPendingPageContextTimer();
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&TabContextualizationController::
                                    MaybeCompleteDeferredPageContextRequests,
                                weak_ptr_factory_.GetWeakPtr()));
}

void TabContextualizationController::DidStopLoading() {
  MaybeCompleteDeferredPageContextRequests();
}

void TabContextualizationController::NavigationStopped() {
  MaybeCompleteDeferredPageContextRequests();
}

void TabContextualizationController::BeforeUnloadDialogCancelled() {
  MaybeCompleteDeferredPageContextRequests();
}

TabContextualizationController::PageContextAvailability
TabContextualizationController::GetPageContextAvailability() const {
  content::WebContents* web_contents = tab_->GetContents();
  if (!web_contents) {
    return PageContextAvailability::kUnavailable;
  }

  if (web_contents->HasUncommittedNavigationInPrimaryMainFrame()) {
    return PageContextAvailability::kLoading;
  }
  if (!web_contents->GetPrimaryMainFrame()->IsRenderFrameLive() ||
      web_contents->IsCrashed()) {
    return PageContextAvailability::kUnavailable;
  }
  if (web_contents->IsDocumentOnLoadCompletedInPrimaryMainFrame()) {
    return PageContextAvailability::kReadyToExtract;
  }
#if BUILDFLAG(IS_ANDROID)
  const bool is_optimization_enabled = base::FeatureList::IsEnabled(
      chrome::android::kOnDemandBackgroundTabContextCaptureOptimization);
  const bool is_activated = tab_->IsActivated();

  // If the initial visual paint has already completed, the page is visually
  // rendered and the primary DOM is ready. We can safely extract immediately
  // without waiting for subresources or ads to finish loading, provided either:
  // 1) early first paint completion is enabled, or
  // 2) this is the active foreground tab and skip_delay_for_active_tab is on.
  const bool is_first_paint_optimization_enabled =
      is_optimization_enabled &&
      (chrome::android::kOnDemandBackgroundTabContextCaptureEnableFirstPaint
           .Get() ||
       (is_activated &&
        chrome::android::
            kOnDemandBackgroundTabContextCaptureSkipDelayForActiveTab.Get()));
  const bool has_first_paint =
      did_first_visually_non_empty_paint_ ||
      web_contents->CompletedFirstVisuallyNonEmptyPaint();
  if (has_first_paint && is_first_paint_optimization_enabled) {
    return PageContextAvailability::kReadyToExtract;
  }

  // First paint is unreliable for background tabs, so it cannot be the only
  // readiness signal. Annotated page content is extracted from the DOM rather
  // than from pixels, so a parsed document is sufficient to extract.
  const bool is_background_dom_content_loaded_enabled =
      !is_activated && is_optimization_enabled &&
      chrome::android::
          kOnDemandBackgroundTabContextCaptureBackgroundTabUseDomContentLoaded
              .Get();
  const bool has_dom_content_loaded =
      did_dom_content_loaded_ ||
      web_contents->GetPrimaryMainFrame()->IsDOMContentLoaded();
  if (has_dom_content_loaded && is_background_dom_content_loaded_enabled) {
    return PageContextAvailability::kReadyToExtract;
  }
#endif  // BUILDFLAG(IS_ANDROID)
  return web_contents->IsLoading() ? PageContextAvailability::kLoading
                                   : PageContextAvailability::kUnavailable;
}

bool TabContextualizationController::ReloadTabIfPossible() {
  content::WebContents* web_contents = tab_->GetContents();
  if (!web_contents) {
    return false;
  }
  content::NavigationEntry* last_committed_entry =
      web_contents->GetController().GetLastCommittedEntry();
  if (!last_committed_entry || last_committed_entry->GetHasPostData() ||
      web_contents->GetLastCommittedURL().is_empty()) {
    return false;
  }
  const bool needs_reload =
      !web_contents->GetPrimaryMainFrame()->IsRenderFrameLive() ||
      web_contents->IsCrashed() || web_contents->WasDiscarded() ||
      web_contents->GetController().NeedsReload();
  if (!needs_reload) {
    return false;
  }
  web_contents->GetController().Reload(content::ReloadType::NORMAL,
                                       /*check_for_repost=*/false);
  return GetPageContextAvailability() == PageContextAvailability::kLoading;
}

void TabContextualizationController::
    MaybeCompleteDeferredPageContextRequests() {
  if (deferred_page_context_requests_.empty()) {
    return;
  }

  const auto availability = GetPageContextAvailability();
  if (availability != PageContextAvailability::kLoading) {
    CompleteDeferredPageContextRequests(
        availability == PageContextAvailability::kReadyToExtract);
  }
}

void TabContextualizationController::CompleteDeferredPageContextRequests(
    bool should_extract) {
  pending_page_context_timer_.Stop();
  for (auto& request : std::exchange(deferred_page_context_requests_, {})) {
    if (should_extract) {
      base::AutoReset<std::optional<base::UnguessableToken>> cancellation_scope(
          &scoped_cancellation_id_, request.cancellation_id);
      FetchPageContextInternal(std::move(request.callback));
    } else {
      std::move(request.callback).Run(nullptr);
    }
  }
}

TabContextualizationController::GetPageContextCallback
TabContextualizationController::WrapInFlightPageContextCallback(
    GetPageContextCallback callback) {
  base::UnguessableToken request_id = base::UnguessableToken::Create();
  in_flight_page_context_requests_.push_back(
      {request_id, scoped_cancellation_id_, std::move(callback)});
  base::ScopedClosureRunner drop_runner(base::BindOnce(
      &TabContextualizationController::CompleteInFlightPageContextRequest,
      in_flight_weak_ptr_factory_.GetWeakPtr(), request_id, nullptr));
  return base::BindOnce(
      [](base::WeakPtr<TabContextualizationController> controller,
         base::UnguessableToken request_id,
         base::ScopedClosureRunner drop_runner,
         std::unique_ptr<lens::ContextualInputData> data) {
        std::ignore = drop_runner.Release();
        if (controller) {
          controller->CompleteInFlightPageContextRequest(request_id,
                                                         std::move(data));
        }
      },
      in_flight_weak_ptr_factory_.GetWeakPtr(), request_id,
      std::move(drop_runner));
}

void TabContextualizationController::CompleteInFlightPageContextRequest(
    const base::UnguessableToken& request_id,
    std::unique_ptr<lens::ContextualInputData> data) {
  auto it = std::ranges::find(in_flight_page_context_requests_, request_id,
                              &InFlightPageContextRequest::request_id);
  if (it == in_flight_page_context_requests_.end()) {
    return;
  }
  GetPageContextCallback callback = std::move(it->callback);
  in_flight_page_context_requests_.erase(it);
  std::move(callback).Run(std::move(data));
}

void TabContextualizationController::CancelInFlightPageContextRequests() {
  in_flight_weak_ptr_factory_.InvalidateWeakPtrs();
  for (auto& request : std::exchange(in_flight_page_context_requests_, {})) {
    std::move(request.callback).Run(nullptr);
  }
}

void TabContextualizationController::OnEligibilityChecked(
    bool is_page_context_eligible,
    optimization_guide::AIPageContentResultOrError apc) {
  is_page_context_eligible_ = is_page_context_eligible;
}

void TabContextualizationController::UpdatePageContextEligibility(
    GetApcResultCallback callback) {
  auto* render_frame_host = tab_->GetContents()->GetPrimaryMainFrame();
  if (!render_frame_host) {
    return;
  }

  GetAnnotatedPageContent(base::BindOnce(
      &TabContextualizationController::OnAnnotatedPageContentReceived,
      in_flight_weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void TabContextualizationController::GetAnnotatedPageContent(
    GetAnnotatedPageContentCallback callback) {
  blink::mojom::AIPageContentOptionsPtr ai_page_content_options =
      optimization_guide::DefaultAIPageContentOptions(
          /*on_critical_path=*/true);
  ai_page_content_options->max_meta_elements = 20;
  ai_page_content_options->include_same_site_only =
      base::FeatureList::IsEnabled(
          lens::features::
              kLensRestrictAnnotatedPageContentToSameSiteFramesForNextQueries);

  content::WebContents* web_contents = tab_->GetContents();
  // A hidden page may have been frozen by the renderer scheduler (e.g. Blink
  // freezes pages that have been backgrounded for a while on Android). The
  // extraction request is serviced on a freezable task queue, so it would stay
  // queued until the main frame timeout fires. Mark the page as visible to the
  // renderer for the duration of the extraction so that it is unfrozen.
  base::ScopedClosureRunner wake_hidden_page_runner;
  if (base::FeatureList::IsEnabled(
          lens::features::kLensWakeHiddenTabForPageContentExtraction) &&
      web_contents->GetVisibility() != content::Visibility::VISIBLE) {
    wake_hidden_page_runner = web_contents->IncrementCapturerCount(
        /*capture_size=*/gfx::Size(),
        /*stay_hidden=*/false,
        /*stay_awake=*/false,
        /*is_activity=*/false);
  }

  optimization_guide::GetAIPageContent(
      web_contents, std::move(ai_page_content_options),
      base::BindOnce(
          [](base::ScopedClosureRunner wake_hidden_page_runner,
             GetAnnotatedPageContentCallback callback,
             optimization_guide::AIPageContentResultOrError result) {
            // `wake_hidden_page_runner` is released when this returns.
            std::move(callback).Run(std::move(result));
          },
          std::move(wake_hidden_page_runner), std::move(callback)));
}

void TabContextualizationController::OnAnnotatedPageContentReceived(
    GetApcResultCallback callback,
    optimization_guide::AIPageContentResultOrError result) {
  // The tab URL is used to check if the page is context eligible.
  const auto& tab_url = tab_->GetContents()->GetLastCommittedURL();

  std::vector<optimization_guide::FrameMetadata> frame_metadata_structs;
  if (result.has_value()) {
    // Convert the page metadata to a C struct defined in the
    // `optimization_guide` component so it can be passed to the shared library.
    frame_metadata_structs =
        optimization_guide::GetFrameMetadataFromPageContent(result.value());
  }

  std::move(callback).Run(
      IsPageContextEligible(tab_url, std::move(frame_metadata_structs)),
      std::move(result));
}

void TabContextualizationController::
    OnApcAndEligibilityReceivedForGetPageContext(
        GetPageContextCallback callback,
        std::unique_ptr<lens::ContextualInputData> data,
        bool page_context_eligible,
        optimization_guide::AIPageContentResultOrError result) {
  content::WebContents* web_contents = tab_->GetContents();
  if (!web_contents || !data->page_url.has_value() ||
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin() !=
          url::Origin::Create(data->page_url.value())) {
    std::move(callback).Run(nullptr);
    return;
  }

  data->is_page_context_eligible = page_context_eligible;
  data->primary_content_type = lens::MimeType::kAnnotatedPageContent;
  data->context_input = std::vector<lens::ContextualInput>();
  if (!page_context_eligible || !result.has_value()) {
    // Early return if the page is not context eligible.
    std::move(callback).Run(std::move(data));
    return;
  }

  std::string serialized_apc;
  result->proto.SerializeToString(&serialized_apc);
  data->context_input->emplace_back(
      std::vector<uint8_t>(serialized_apc.begin(), serialized_apc.end()),
      lens::MimeType::kAnnotatedPageContent);

  // TODO(crbug.com/443743308): Parallelize the screenshot capture with the
  // webpage bytes fetch.
  CaptureScreenshot(
      /*image_options=*/std::nullopt,
      base::BindOnce(&TabContextualizationController::
                         AddScreenshotToContextDataAndContinue,
                     in_flight_weak_ptr_factory_.GetWeakPtr(),
                     std::move(callback), std::move(data)));
}

bool TabContextualizationController::GetInitialPageContextEligibility() {
  content::WebContents* web_contents = tab_->GetContents();
  if (!web_contents) {
    return false;
  }

  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  auto* page_content_extraction_service = page_content_annotations::
      PageContentExtractionServiceFactory::GetForProfile(profile);

  if (!page_content_extraction_service) {
    return false;
  }

  std::optional<bool> server_upload_eligibility =
      page_content_extraction_service->GetServerUploadEligibilityForPage(
          web_contents->GetPrimaryPage());
  return server_upload_eligibility.value_or(true);
}

bool TabContextualizationController::GetCurrentPageContextEligibility() {
  return is_page_context_eligible_;
}

void TabContextualizationController::GetPageContext(
    GetPageContextCallback callback) {
  // If the tab doesn't have an active renderer (e.g. tabs after restart on
  // android), or if the tab was discarded, first load the tab on-demand.
  tab_->LoadIfNeeded();

  content::WebContents* web_contents = tab_->GetContents();
  if (!web_contents) {
    std::move(callback).Run(nullptr);
    return;
  }

  Observe(web_contents);

  PageContextAvailability availability = GetPageContextAvailability();
  if (availability == PageContextAvailability::kUnavailable &&
      ReloadTabIfPossible()) {
    availability = PageContextAvailability::kLoading;
  }

  switch (availability) {
    case PageContextAvailability::kReadyToExtract:
      FetchPageContextInternal(std::move(callback));
      return;
    case PageContextAvailability::kUnavailable:
      std::move(callback).Run(nullptr);
      return;
    case PageContextAvailability::kLoading:
      break;
  }
  deferred_page_context_requests_.push_back(
      {scoped_cancellation_id_, std::move(callback)});
#if BUILDFLAG(IS_ANDROID)
  if (base::FeatureList::IsEnabled(
          chrome::android::
              kOnDemandBackgroundTabContextCaptureOptimization)) {
    const bool use_active_tab_timeout =
        tab_->IsActivated() &&
        chrome::android::
            kOnDemandBackgroundTabContextCaptureSkipDelayForActiveTab.Get();
    const int timeout_sec =
        use_active_tab_timeout
            ? chrome::android::
                  kOnDemandBackgroundTabContextCaptureActiveTabFlushTimeoutSeconds
                      .Get()
            : chrome::android::
                  kOnDemandBackgroundTabContextCaptureOverallFlushTimeoutSeconds
                      .Get();
    if (timeout_sec > 0 && !pending_page_context_timer_.IsRunning()) {
      pending_page_context_timer_.Start(
          FROM_HERE, base::Seconds(timeout_sec),
          base::BindOnce(&TabContextualizationController::
                             CompleteDeferredPageContextRequests,
                         weak_ptr_factory_.GetWeakPtr(), true));
    }
  }
#else
  MaybeStartDesktopPendingPageContextTimer();
#endif  // BUILDFLAG(IS_ANDROID)
}

#if !BUILDFLAG(IS_ANDROID)
void TabContextualizationController::
    MaybeStartDesktopPendingPageContextTimer() {
  if (!CanFlushDeferredDesktopPageContext(tab_->GetContents()) ||
      pending_page_context_timer_.IsRunning()) {
    return;
  }
  pending_page_context_timer_.Start(
      FROM_HERE, kDesktopPendingPageContextFlushTimeout,
      base::BindOnce(
          [](base::WeakPtr<TabContextualizationController> self) {
            if (self &&
                CanFlushDeferredDesktopPageContext(self->tab_->GetContents())) {
              self->CompleteDeferredPageContextRequests(true);
            }
          },
          weak_ptr_factory_.GetWeakPtr()));
}
#endif  // !BUILDFLAG(IS_ANDROID)

void TabContextualizationController::GetPageContext(
    GetPageContextCallback callback,
    const base::UnguessableToken& cancellation_id) {
  base::AutoReset<std::optional<base::UnguessableToken>> cancellation_scope(
      &scoped_cancellation_id_, cancellation_id);
  GetPageContext(std::move(callback));
}

bool TabContextualizationController::CancelPageContextRequest(
    const base::UnguessableToken& cancellation_id) {
  size_t erased_deferred = std::erase_if(
      deferred_page_context_requests_,
      [&cancellation_id](const DeferredPageContextRequest& request) {
        return request.cancellation_id == cancellation_id;
      });
  if (deferred_page_context_requests_.empty()) {
    pending_page_context_timer_.Stop();
  }
  size_t erased_in_flight = std::erase_if(
      in_flight_page_context_requests_,
      [&cancellation_id](const InFlightPageContextRequest& request) {
        return request.cancellation_id == cancellation_id;
      });
  return (erased_deferred + erased_in_flight) > 0;
}

void TabContextualizationController::FetchPageContextInternal(
    GetPageContextCallback callback) {
  content::WebContents* web_contents = tab_->GetContents();
  if (!web_contents) {
    std::move(callback).Run(nullptr);
    return;
  }

  callback = WrapInFlightPageContextCallback(std::move(callback));

  auto contextual_input_data = std::make_unique<lens::ContextualInputData>();

  // TODO(crbug.com/439595898): Get contextual input bytes using APC. Also,
  // populate the mime type, tab eligibility, and pdf current page.
  contextual_input_data->context_input = {};

  contextual_input_data->tab_session_id =
      sessions::SessionTabHelper::IdForTab(web_contents);
  contextual_input_data->page_url = web_contents->GetLastCommittedURL();
  contextual_input_data->page_title =
      base::UTF16ToUTF8(web_contents->GetTitle());

#if BUILDFLAG(ENABLE_PDF)
  // Capture the PDF bytes if the PDF helper exists.
  pdf::PDFDocumentHelper* pdf_helper =
      pdf::PDFDocumentHelper::MaybeGetForFullPagePdf(*web_contents);
  if (pdf_helper) {
    // Fetch the PDF bytes then run the callback.
    pdf_helper->GetPdfBytes(
        /*size_limit=*/lens::features::GetLensOverlayFileUploadLimitBytes(),
        base::BindOnce(&TabContextualizationController::OnPdfBytesReceived,
                       in_flight_weak_ptr_factory_.GetWeakPtr(),
                       std::move(contextual_input_data), std::move(callback)));
    return;
  }
#endif  // BUILDFLAG(ENABLE_PDF)

  // If the page is not a PDF, get the annotated page content.
  GetAnnotatedPageContent(base::BindOnce(
      &TabContextualizationController::OnAnnotatedPageContentReceived,
      in_flight_weak_ptr_factory_.GetWeakPtr(),
      base::BindOnce(&TabContextualizationController::
                         OnApcAndEligibilityReceivedForGetPageContext,
                     in_flight_weak_ptr_factory_.GetWeakPtr(),
                     std::move(callback), std::move(contextual_input_data))));
}

#if BUILDFLAG(ENABLE_PDF)
void TabContextualizationController::OnPdfBytesReceived(
    std::unique_ptr<lens::ContextualInputData> data,
    GetPageContextCallback callback,
    pdf::mojom::PdfListener::GetPdfBytesStatus status,
    const std::vector<uint8_t>& bytes,
    uint32_t page_count) {
  content::WebContents* web_contents = tab_->GetContents();
  if (!web_contents || !data->page_url.has_value() ||
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin() !=
          url::Origin::Create(data->page_url.value())) {
    std::move(callback).Run(nullptr);
    return;
  }

  data->primary_content_type = lens::MimeType::kPdf;
  data->context_input = std::vector<lens::ContextualInput>();
  // TODO(crbug.com/370530197): Show user error message if status is not
  // success.
  if (status != pdf::mojom::PdfListener::GetPdfBytesStatus::kSuccess ||
      page_count == 0) {
    std::move(callback).Run(std::move(data));
    return;
  }

  // Check if the PDF is context eligible. This is required since all files
  // are marked context ineligible until their data is received. This is usually
  // done after the annotated page content is received, but since PDFs don't go
  // through that codepath, eligibility must be checked here. This matches the
  // behavior of the launched Lens flow.
  const auto& tab_url = web_contents->GetLastCommittedURL();
  data->is_page_context_eligible =
      IsPageContextEligible(tab_url, /*frame_metadata=*/{});

  base::span<const uint8_t> file_data_span = base::span(bytes);
  std::vector<uint8_t> file_data_vector(file_data_span.begin(),
                                        file_data_span.end());
  data->context_input->push_back(
      lens::ContextualInput(std::move(file_data_vector), lens::MimeType::kPdf));

  // Get the most visible page index if the PDF helper exists.
  pdf::PDFDocumentHelper* pdf_helper =
      pdf::PDFDocumentHelper::MaybeGetForFullPagePdf(*web_contents);
  if (pdf_helper) {
    // TODO(crbug.com/443743308): Parallelize the PDF page index fetch with the
    // PDF bytes fetch.
    pdf_helper->GetMostVisiblePageIndex(
        base::BindOnce(&TabContextualizationController::OnPdfPageIndexReceived,
                       in_flight_weak_ptr_factory_.GetWeakPtr(),
                       std::move(data), std::move(callback)));
    return;
  }

  // If the PDF helper no longer exists, set nullopt for the PDF page index.
  OnPdfPageIndexReceived(std::move(data), std::move(callback),
                         /*page_index=*/std::nullopt);
}

void TabContextualizationController::OnPdfPageIndexReceived(
    std::unique_ptr<lens::ContextualInputData> data,
    GetPageContextCallback callback,
    std::optional<uint32_t> page_index) {
  content::WebContents* web_contents = tab_->GetContents();
  if (!web_contents || !data->page_url.has_value() ||
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin() !=
          url::Origin::Create(data->page_url.value())) {
    std::move(callback).Run(nullptr);
    return;
  }

  if (page_index.has_value()) {
    data->pdf_current_page = page_index.value();
  }

  // TODO(crbug.com/443743308): Parallelize the screenshot capture with the
  // PDF page index fetch.
  CaptureScreenshot(
      /*image_options=*/std::nullopt,
      base::BindOnce(&TabContextualizationController::
                         AddScreenshotToContextDataAndContinue,
                     in_flight_weak_ptr_factory_.GetWeakPtr(),
                     std::move(callback), std::move(data)));
}
#endif  // BUILDFLAG(ENABLE_PDF)

void TabContextualizationController::CaptureScreenshot(
    std::optional<lens::ImageEncodingOptions> image_options,
    CaptureScreenshotCallback callback) {
  content::WebContents* web_contents = tab_->GetContents();
  if (!web_contents) {
    std::move(callback).Run(SkBitmap());
    return;
  }

  content::RenderWidgetHostView* view = web_contents->GetPrimaryMainFrame()
                                            ->GetRenderViewHost()
                                            ->GetWidget()
                                            ->GetView();

  if (!view || !view->IsSurfaceAvailableForCopy()) {
    std::move(callback).Run(SkBitmap());
    return;
  }

  base::ScopedClosureRunner decrement_capturer_count_runner =
      web_contents->IncrementCapturerCount(
          /*capture_size=*/gfx::Size(),
          /*stay_hidden=*/true,
          /*stay_awake=*/false,
          /*is_activity=*/false);

  auto callback_wrapper = base::BindOnce(
      &TabContextualizationController::DownscaleScreenshotAndContinue,
      in_flight_weak_ptr_factory_.GetWeakPtr(),
      std::move(decrement_capturer_count_runner), std::move(image_options),
      std::move(callback));

  // Use CopyFromSurfaceSecure() because Lens / Contextual Search is a trusted
  // internal browser feature.
  view->CopyFromSurfaceSecure(
      /*src_rect=*/gfx::Rect(), /*output_size=*/gfx::Size(),
      kCaptureScreenshotTimeout,
      base::BindPostTask(base::SequencedTaskRunner::GetCurrentDefault(),
                         std::move(callback_wrapper)));
}

void TabContextualizationController::DownscaleScreenshotAndContinue(
    base::ScopedClosureRunner decrement_capturer_count_runner,
    std::optional<lens::ImageEncodingOptions> image_options,
    CaptureScreenshotCallback callback,
    const content::CopyFromSurfaceResult& result) {
  // `DecrementCapturerCount()` is called when `decrement_capturer_count_runner`
  // goes out of scope.
  const SkBitmap& screenshot = result.has_value() ? result->bitmap : SkBitmap();

  if (screenshot.drawsNothing() || !image_options.has_value()) {
    std::move(callback).Run(screenshot);
    return;
  }

  scoped_refptr<lens::RefCountedLensOverlayClientLogs> ref_counted_logs =
      base::MakeRefCounted<lens::RefCountedLensOverlayClientLogs>();

  // Downscaling is done on a background thread to avoid blocking the main
  // thread.
  screenshot_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&lens::DownscaleBitmap, screenshot, ref_counted_logs,
                     image_options.value()),
      std::move(callback));
}

void TabContextualizationController::AddScreenshotToContextDataAndContinue(
    GetPageContextCallback callback,
    std::unique_ptr<lens::ContextualInputData> data,
    const SkBitmap& screenshot) {
  content::WebContents* web_contents = tab_->GetContents();
  if (!web_contents || !data->page_url.has_value() ||
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin() !=
          url::Origin::Create(data->page_url.value())) {
    std::move(callback).Run(nullptr);
    return;
  }

  if (!screenshot.drawsNothing()) {
    data->viewport_screenshot = screenshot;
  }

  std::move(callback).Run(std::move(data));
}

bool TabContextualizationController::IsPageContextEligible(
    const GURL& url,
    const std::vector<optimization_guide::FrameMetadata>& frame_metadata) {
  return optimization_guide::IsPageContextEligible(url.GetHost(), url.GetPath(),
                                                   frame_metadata,
                                                   page_context_eligibility_);
}

}  // namespace lens
