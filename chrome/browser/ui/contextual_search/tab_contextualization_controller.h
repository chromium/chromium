// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_CONTEXTUAL_SEARCH_TAB_CONTEXTUALIZATION_CONTROLLER_H_
#define CHROME_BROWSER_UI_CONTEXTUAL_SEARCH_TAB_CONTEXTUALIZATION_CONTROLLER_H_

#include <memory>
#include <optional>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/task_runner.h"
#include "base/timer/timer.h"
#include "base/unguessable_token.h"
#include "components/lens/contextual_input.h"
#include "components/lens/lens_bitmap_processing.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_api.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents_observer.h"
#include "pdf/buildflags.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

#if BUILDFLAG(ENABLE_PDF)
#include "components/pdf/browser/pdf_document_helper.h"
#include "pdf/mojom/pdf.mojom.h"
#endif  // BUILDFLAG(ENABLE_PDF)

namespace optimization_guide {
class PageContextEligibility;
}  // namespace optimization_guide

namespace lens {

class TabContextualizationController : public content::WebContentsObserver {
 public:
  explicit TabContextualizationController(tabs::TabInterface* tab);
  ~TabContextualizationController() override;

  DECLARE_USER_DATA(TabContextualizationController);
  static TabContextualizationController* From(tabs::TabInterface* tab);

  // Callback type alias for when the page context is retrieved.
  using GetPageContextCallback = base::OnceCallback<void(
      std::unique_ptr<lens::ContextualInputData> page_content_data)>;

  // Callback type alias for when the page context and eligibility are
  // retrieved. The frame metadata will be empty if the page is not eligible.
  using GetApcResultCallback = base::OnceCallback<void(
      bool page_context_eligible,
      optimization_guide::AIPageContentResultOrError apc)>;

  // Callback type alias for when the annotated page content is retrieved.
  using GetAnnotatedPageContentCallback =
      optimization_guide::OnAIPageContentDone;

  // Callback type alias for when the screenshot is captured.
  using CaptureScreenshotCallback = base::OnceCallback<void(const SkBitmap&)>;

  // Triggers initial page context eligibility check on the current page.
  // Equivalent to calling `optimization_guide::IsPageContextEligible()` with
  // empty frame_metadata.
  virtual bool GetInitialPageContextEligibility();

  // Returns whether the page is context eligible based on the latest cached
  // state. If the page context eligibility API has not been loaded, this will
  // return false. Only needed for the Chromnient use case, lower priority to
  // implement.
  bool GetCurrentPageContextEligibility();

  // Gets contextual page content for the tab. Restores/reloads the tab if it
  // has been frozen or discarded, and defers context extraction until the tab
  // finishes loading.
  virtual void GetPageContext(GetPageContextCallback callback);

  void GetPageContext(GetPageContextCallback callback,
                      const base::UnguessableToken& cancellation_id);

  bool CancelPageContextRequest(const base::UnguessableToken& cancellation_id);

  // Updates current page eligibility once received.
  void OnEligibilityChecked(bool is_page_context_eligible,
                            optimization_guide::AIPageContentResultOrError apc);

  // Starts the steps needed to update the page context eligibility.
  void UpdatePageContextEligibility(GetApcResultCallback callback);

  // Captures a screenshot of the current tab's viewport, downscales it if
  // necessary, and calls the callback with the screenshot.
  virtual void CaptureScreenshot(
      std::optional<lens::ImageEncodingOptions> image_options,
      CaptureScreenshotCallback callback);

 protected:
  // Returns whether the page is context eligible. Virtual for testing.
  virtual bool IsPageContextEligible(
      const GURL& url,
      const std::vector<optimization_guide::FrameMetadata>& frame_metadata);

  // Performs actual page context retrieval after WebContents load completes.
  // Virtual for testing.
  virtual void FetchPageContextInternal(GetPageContextCallback callback);

  // GetApcResultCallback for when the APC and eligibility are received
  // for the GetPageContext flow. Adds the APC to the contextual input data and
  // returns it to the callback.
  void OnApcAndEligibilityReceivedForGetPageContext(
      GetPageContextCallback callback,
      std::unique_ptr<lens::ContextualInputData> data,
      bool page_context_eligible,
      optimization_guide::AIPageContentResultOrError result);

 private:
  enum class PageContextAvailability {
    kReadyToExtract,
    kLoading,
    kUnavailable,
  };

  // Creates the eligibility API if it has not been created.
  void CreatePageContextEligibilityAPI();

  // Called when the page context eligibility API is loaded.
  void OnPageContextEligibilityAPILoaded(
      optimization_guide::PageContextEligibility* page_context_eligibility);

  // content::WebContentsObserver:
  void PrimaryPageChanged(content::Page& page) override;
  void DocumentOnLoadCompletedInPrimaryMainFrame() override;
  void DidFirstVisuallyNonEmptyPaint() override;
  void DOMContentLoaded(content::RenderFrameHost* render_frame_host) override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DidStopLoading() override;
  void NavigationStopped() override;
  void BeforeUnloadDialogCancelled() override;

  // TabInterface::WillDiscardContentsCallback:
  void WillDiscardContents(tabs::TabInterface* tab,
                           content::WebContents* old_contents,
                           content::WebContents* new_contents);

  // TabInterface::WillDetach:
  void WillDetach(tabs::TabInterface* tab,
                  tabs::TabInterface::DetachReason reason);

  PageContextAvailability GetPageContextAvailability() const;
  bool ReloadTabIfPossible();
#if !BUILDFLAG(IS_ANDROID)
  void MaybeStartDesktopPendingPageContextTimer();
#endif  // !BUILDFLAG(IS_ANDROID)
  void MaybeCompleteDeferredPageContextRequests();
  void CompleteDeferredPageContextRequests(bool should_extract);
  GetPageContextCallback WrapInFlightPageContextCallback(
      GetPageContextCallback callback);
  void CompleteInFlightPageContextRequest(
      const base::UnguessableToken& request_id,
      std::unique_ptr<lens::ContextualInputData> data);
  void CancelInFlightPageContextRequests();

  // Gets the annotated page content from the page context eligibility API.
  void GetAnnotatedPageContent(GetAnnotatedPageContentCallback callback);

  // Callback for when the annotated page content is received. Checks if the
  // page is eligible and returns the result to the callback.
  void OnAnnotatedPageContentReceived(
      GetApcResultCallback callback,
      optimization_guide::AIPageContentResultOrError result);

#if BUILDFLAG(ENABLE_PDF)
  // Callback for when the PDF bytes are received. Triggers the PDF page
  // index fetch and adds the pdf data to the contextual input data.
  void OnPdfBytesReceived(std::unique_ptr<lens::ContextualInputData> data,
                          GetPageContextCallback callback,
                          pdf::mojom::PdfListener::GetPdfBytesStatus status,
                          const std::vector<uint8_t>& bytes,
                          uint32_t page_count);

  // Callback for when the PDF page index is received.
  // Adds the PDF page index to the contextual input data and returns it to the
  // callback.
  void OnPdfPageIndexReceived(std::unique_ptr<lens::ContextualInputData> data,
                              GetPageContextCallback callback,
                              std::optional<uint32_t> page_index);
#endif  // BUILDFLAG(ENABLE_PDF)

  // Downscales the screenshot if it exceeds the max dimension and calls the
  // callback with the downscaled screenshot.
  void DownscaleScreenshotAndContinue(
      base::ScopedClosureRunner decrement_capturer_count_runner,
      std::optional<lens::ImageEncodingOptions> image_options,
      CaptureScreenshotCallback callback,
      const content::CopyFromSurfaceResult& result);

  // Called when screenshot is captured. Calls the callback with the supplied
  // contextual input data including the screenshot.
  void AddScreenshotToContextDataAndContinue(
      GetPageContextCallback callback,
      std::unique_ptr<lens::ContextualInputData> data,
      const SkBitmap& screenshot);

  // The page context eligibility API if it has been fetched. Can be nullptr.
  raw_ptr<optimization_guide::PageContextEligibility>
      page_context_eligibility_ = nullptr;

  ::ui::ScopedUnownedUserData<TabContextualizationController>
      scoped_unowned_user_data_;

  const raw_ptr<tabs::TabInterface> tab_;

  base::CallbackListSubscription will_discard_contents_subscription_;
  base::CallbackListSubscription will_detach_subscription_;

  // Task runner used to downscale the tab screenshot in the background.
  scoped_refptr<base::TaskRunner> screenshot_task_runner_;

  bool is_page_context_eligible_ = false;
  bool did_first_visually_non_empty_paint_ = false;

  // Whether the primary main frame has dispatched DOMContentLoaded for the
  // current page. Reset in PrimaryPageChanged().
  bool did_dom_content_loaded_ = false;

  struct DeferredPageContextRequest {
    std::optional<base::UnguessableToken> cancellation_id;
    GetPageContextCallback callback;
  };

  struct InFlightPageContextRequest {
    base::UnguessableToken request_id;
    std::optional<base::UnguessableToken> cancellation_id;
    GetPageContextCallback callback;
  };

  // Client supplied callbacks received for tabs that are currently loading.
  // Page content extraction is deferred until the loading completes after which
  // these callbacks will be used.
  std::vector<DeferredPageContextRequest> deferred_page_context_requests_;

  // Callbacks for active asynchronous page context extractions. Completed with
  // nullptr if the tab navigates, is discarded, detaches, or is destroyed.
  std::vector<InFlightPageContextRequest> in_flight_page_context_requests_;

  std::optional<base::UnguessableToken> scoped_cancellation_id_;

  // Timer to flush pending page context callbacks if page load completion is
  // not received within the timeout period.
  base::OneShotTimer pending_page_context_timer_;

  // Must be the last members.
  // Used for in-flight contextualization requests (APC, screenshot, PDF bytes).
  // Invalidated on tab navigation, discard, or detach to prevent cross-origin
  // leaks.
  base::WeakPtrFactory<TabContextualizationController>
      in_flight_weak_ptr_factory_{this};

  // Used for general controller lifecycle and subscriptions.
  base::WeakPtrFactory<TabContextualizationController> weak_ptr_factory_{this};
};

}  // namespace lens

#endif  // CHROME_BROWSER_UI_CONTEXTUAL_SEARCH_TAB_CONTEXTUALIZATION_CONTROLLER_H_
