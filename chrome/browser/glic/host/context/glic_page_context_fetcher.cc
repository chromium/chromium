// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/context/glic_page_context_fetcher.h"

#include <stdint.h>

#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_metrics.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "chrome/browser/actor/actor_tab_data.h"
#include "chrome/browser/actor/actor_util.h"
#include "chrome/browser/glic/host/context/glic_pdf_content_analysis.h"
#include "chrome/browser/glic/host/context/glic_sharing_utils.h"
#include "chrome/browser/glic/host/context/glic_tab_data.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_mojom_traits.h"
#include "chrome/browser/page_content_annotations/multi_source_page_context_fetcher.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/content_extraction/content/browser/inner_text.h"
#include "components/favicon/content/content_favicon_driver.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/page.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/base/proto_wrapper.h"
#include "mojo/public/cpp/base/proto_wrapper_passkeys.h"
#include "url/origin.h"

#if !BUILDFLAG(IS_ANDROID)  // NEEDS_ANDROID_IMPL
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/glic/media/glic_media_integration.h"
#include "chrome/browser/glic/selection/selection_overlay_controller.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/android/tab_android.h"
#endif

namespace glic {

class GlicPageContextFetcher {
 public:
  static void LogAnnotatedPageContent(actor::AggregatedJournal* journal,
                                      const GURL& url,
                                      actor::TaskId task_id,
                                      mojo_base::ProtoWrapper& proto_wrapper) {
    if (journal) {
      auto byte_span =
          proto_wrapper.byte_span(mojo_base::ProtoWrapperBytes::GetPassKey());
      if (byte_span.has_value()) {
        journal->LogAnnotatedPageContent(url, task_id, byte_span.value());
      }
    }
  }
};

namespace {

class ChainedProgressListener
    : public page_content_annotations::FetchPageProgressListener {
 public:
  ChainedProgressListener() = default;

  void AddListener(
      std::unique_ptr<page_content_annotations::FetchPageProgressListener>
          listener) {
    listeners_.push_back(std::move(listener));
  }

  void BeginScreenshot() override {
    for (auto& listener : listeners_) {
      listener->BeginScreenshot();
    }
  }

  void ScreenshotCaptured(const SkBitmap& bitmap) override {
    for (auto& listener : listeners_) {
      listener->ScreenshotCaptured(bitmap);
    }
  }

  void ScreenshotRedacted(const SkBitmap& bitmap) override {
    for (auto& listener : listeners_) {
      listener->ScreenshotRedacted(bitmap);
    }
  }

  void EndScreenshot(std::optional<std::string> error) override {
    for (auto& listener : listeners_) {
      listener->EndScreenshot(error);
    }
  }

  void BeginAPC() override {
    for (auto& listener : listeners_) {
      listener->BeginAPC();
    }
  }

  void EndAPC(std::optional<std::string> error) override {
    for (auto& listener : listeners_) {
      listener->EndAPC(error);
    }
  }

 private:
  std::vector<
      std::unique_ptr<page_content_annotations::FetchPageProgressListener>>
      listeners_;
};

struct FetchContextState {
  base::WeakPtr<tabs::TabInterface> tab;
  base::WeakPtr<content::Page> primary_page;
  glic::mojom::TabDataPtr tab_data;
  url::Origin last_committed_origin;
  std::unique_ptr<optimization_guide::proto::ContentNode> media_root_node;
  FetchPageContextCallback callback;
  std::unique_ptr<actor::AggregatedJournal::PendingAsyncEntry> journal_entry;
  bool is_screenshot_annotated = false;
};

// Returns an error if the tab went away or navigated to a new primary page
// since the fetch started.
std::optional<page_content_annotations::FetchPageContextErrorDetails>
CheckTabStillShareable(const base::WeakPtr<tabs::TabInterface>& tab,
                       const base::WeakPtr<content::Page>& primary_page) {
  content::WebContents* web_contents = tab ? tab->GetContents() : nullptr;
  if (!web_contents || web_contents->IsBeingDestroyed()) {
    return page_content_annotations::FetchPageContextErrorDetails{
        page_content_annotations::FetchPageContextError::kWebContentsWentAway,
        "web contents went away"};
  }
  // A page that entered the back/forward cache is still alive, so also check
  // that it is still the tab's primary page.
  if (primary_page.get() != &web_contents->GetPrimaryPage()) {
    return page_content_annotations::FetchPageContextErrorDetails{
        page_content_annotations::FetchPageContextError::kWebContentsChanged,
        "web contents changed"};
  }
  return std::nullopt;
}

// Builds the `TabContextResult` from `page_context`. The tab may have closed
// or navigated since the fetch started, including during the FILE_ATTACHED
// scan, so it is re-checked here.
void BuildTabContextResult(
    FetchContextState state,
    std::unique_ptr<page_content_annotations::FetchPageContextResult>
        page_context_ptr) {
  if (auto error = CheckTabStillShareable(state.tab, state.primary_page)) {
    std::move(state.callback).Run(base::unexpected(std::move(*error)));
    return;
  }

  page_content_annotations::FetchPageContextResult& page_context =
      *page_context_ptr;
  auto tab_context = mojom::TabContextResult::New();
  tab_context->tab_data = std::move(state.tab_data);

  if (page_context.inner_text_result) {
    tab_context->web_page_data = mojom::WebPageData::New(
        mojom::DocumentData::New(state.last_committed_origin,
                                 page_context.inner_text_result->inner_text,
                                 page_context.inner_text_result->truncated));
  }

  // TODO(b/446700005): This path is used for both actor and non-actor context
  // fetching, but includes bits specific to actor.
  actor::AggregatedJournal* journal = nullptr;
  actor::TaskId task_id;
  if (state.journal_entry) {
    journal = &state.journal_entry->GetJournal();
    task_id = state.journal_entry->GetTaskId();
  }
  if (page_context.screenshot_result.has_value()) {
    if (journal) {
      std::optional<std::vector<uint8_t>> iframe_screenshot = std::nullopt;
      if (page_context.annotated_page_content_result.has_value() &&
          page_context.annotated_page_content_result->proto
                  .gemini_in_chrome_page_metadata()
                  .screenshot_info()
                  .iframe_info_size() > 0) {
        iframe_screenshot = actor::GetScreenshotWithIframeBoundingBoxes(
            page_context.screenshot_result->screenshot_data,
            page_context.screenshot_result->mime_type,
            page_context.annotated_page_content_result->proto
                .gemini_in_chrome_page_metadata()
                .screenshot_info());
      }
      journal->LogScreenshot(tab_context->tab_data->url, task_id,
                             page_context.screenshot_result->mime_type,
                             page_context.screenshot_result->screenshot_data,
                             iframe_screenshot);
    }

    tab_context->viewport_screenshot = glic::mojom::Screenshot::New(
        page_context.screenshot_result->dimensions.width(),
        page_context.screenshot_result->dimensions.height(),
        std::move(page_context.screenshot_result->screenshot_data),
        page_context.screenshot_result->mime_type,
        // Implement image annotations (see b/380495633).
        glic::mojom::ImageOriginAnnotations::New(),
        /*encryption_scheme=*/glic::mojom::ScreenshotEncryptionScheme::kNone);
  }

  if (page_context.pdf_result) {
    // Glic requests PDF bytes exclusively. It does not request PDF text. Only
    // populate `pdf_document_data` if the `pdf_result` holds PDF bytes.
    if (auto* pdf_data =
            std::get_if<std::vector<uint8_t>>(&page_context.pdf_result->data)) {
      auto pdf_document_data = mojom::PdfDocumentData::New();
      pdf_document_data->origin = page_context.pdf_result->origin;
      pdf_document_data->pdf_size_limit_exceeded =
          page_context.pdf_result->size_exceeded;
      pdf_document_data->pdf_data = std::move(*pdf_data);
      tab_context->pdf_document_data = std::move(pdf_document_data);
    }
  }

  // If the screenshot is going to be annotated, mark the standalone
  // screenshot_info as such.
  if (state.is_screenshot_annotated && tab_context->viewport_screenshot) {
    if (!page_context.screenshot_info.has_value()) {
      page_context.screenshot_info.emplace();
    }
    page_context.screenshot_info->set_has_selection_region_in_screenshot(true);
  }

  if (page_context.annotated_page_content_result.has_value()) {
    auto annotated_page_data = mojom::AnnotatedPageData::New();
    if (state.media_root_node) {
      optimization_guide::proto::ContentNode* media_node =
          page_context.annotated_page_content_result->proto.mutable_root_node()
              ->add_children_nodes();
      media_node->Swap(state.media_root_node.get());
    }

    if (auto* actor_tab_data = actor::ActorTabData::From(
            actor::ActorSurfaceHandle::From(state.tab->GetHandle()))) {
      actor_tab_data->DidObserveContent(
          *page_context.annotated_page_content_result, actor::ApcSource::kGlic);
    }

    // If the screenshot is going to be annotated mark the APC as such.
    if (state.is_screenshot_annotated && tab_context->viewport_screenshot) {
      page_context.annotated_page_content_result->proto
          .mutable_gemini_in_chrome_page_metadata()
          ->mutable_screenshot_info()
          ->set_has_selection_region_in_screenshot(true);
    }

    annotated_page_data->annotated_page_content = mojo_base::ProtoWrapper(
        page_context.annotated_page_content_result->proto);

    GlicPageContextFetcher::LogAnnotatedPageContent(
        journal, tab_context->tab_data->url, task_id,
        annotated_page_data->annotated_page_content.value());

    annotated_page_data->metadata =
        std::move(page_context.annotated_page_content_result->metadata);

    tab_context->annotated_page_data = std::move(annotated_page_data);
  }

  if (page_context.screenshot_info.has_value()) {
    tab_context->screenshot_info =
        mojo_base::ProtoWrapper(*page_context.screenshot_info);
  }
  std::move(state.callback)
      .Run(base::ok(
          mojom::GetContextResult::NewTabContext(std::move(tab_context))));
}

void HandleFetchPageResult(
    FetchContextState state,
    page_content_annotations::FetchPageContextResultCallbackArg fetch_result) {
  if (!fetch_result.has_value()) {
    std::move(state.callback)
        .Run(base::unexpected(std::move(fetch_result.error())));
    return;
  }

  // Scan any PDF bytes for enterprise content analysis before sharing them.
  base::WeakPtr<tabs::TabInterface> tab = state.tab;
  base::WeakPtr<content::Page> primary_page = state.primary_page;
  MaybeScanPdfForFileAttached(
      std::move(tab), std::move(primary_page), std::move(fetch_result.value()),
      base::BindOnce(&BuildTabContextResult, std::move(state)));
}

}  // namespace

void FetchPageContext(
    tabs::TabInterface* tab,
    const mojom::TabContextOptions& tab_context_options,
    FetchPageContextCallback callback,
    std::unique_ptr<page_content_annotations::FetchPageProgressListener>
        progress_listener,
    bool is_screenshot_annotated,
    UrlChangePolicy url_change_policy) {
  CHECK(tab);
  CHECK(callback);

  auto* web_contents = tab->GetContents();

  std::unique_ptr<actor::AggregatedJournal::PendingAsyncEntry> journal_entry;
#if !BUILDFLAG(IS_ANDROID)  // NEEDS_ANDROID_IMPL
  if (auto* actor_keyed_service =
          actor::ActorKeyedService::Get(web_contents->GetBrowserContext())) {
    const GURL& url = web_contents->GetLastCommittedURL();
    journal_entry = actor_keyed_service->GetJournal().CreatePendingAsyncEntry(
        url, actor::TaskId(), actor::kGlobalTrackUUID, "GlicFetchPageContext",
        {});

    auto journal_listener = actor::CreateActorJournalFetchPageProgressListener(
        actor_keyed_service->GetJournal().GetSafeRef(), url, actor::TaskId());
    if (progress_listener) {
      std::unique_ptr<ChainedProgressListener> chained_listener =
          std::make_unique<ChainedProgressListener>();
      chained_listener->AddListener(std::move(journal_listener));
      chained_listener->AddListener(std::move(progress_listener));
      progress_listener = std::move(chained_listener);
    } else {
      progress_listener = std::move(journal_listener);
    }
  }
#endif

  page_content_annotations::FetchPageContextOptions options;
  if (tab_context_options.inner_text) {
    options.inner_text_bytes_limit = tab_context_options.inner_text_bytes_limit;
  }
  if (tab_context_options.pdf_data && tab_context_options.pdf_size_limit > 0) {
    options.pdf_options.emplace(
        page_content_annotations::PdfOptions::Format::kBytes,
        tab_context_options.pdf_size_limit);
  }

  if ((tab_context_options.viewport_screenshot ||
       tab_context_options.screenshot_collection_options.has_value()) &&
      !IsScreenshotBlockedByEnterprisePolicy(web_contents)) {
    // Disable paint preview backend for glic, and capture the viewport only.
    options.screenshot_options =
        page_content_annotations::ScreenshotOptions::ViewportOnly(
            /*paint_preview_options=*/std::nullopt,
            tab_context_options.screenshot_collection_options);
    options.screenshot_options->set_is_screenshot_allowed_callback(
        base::BindRepeating([](content::WebContents* contents) {
          return !IsScreenshotBlockedByEnterprisePolicy(contents);
        }));
  }

  const bool on_critical_path = true;
  if (tab_context_options.annotated_page_content) {
    if (tab_context_options.annotated_page_content_mode ==
        optimization_guide::proto::
            ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS) {
      options.annotated_page_content_options =
          optimization_guide::ActionableAIPageContentOptions(on_critical_path);
    } else {
      options.annotated_page_content_options =
          optimization_guide::DefaultAIPageContentOptions(on_critical_path);
    }
    options.annotated_page_content_options->max_meta_elements =
        tab_context_options.max_meta_tags;
  }

  std::unique_ptr<optimization_guide::proto::ContentNode> media_root_node;
#if !BUILDFLAG(IS_ANDROID)  // NEEDS_ANDROID_IMPL
  if (auto* media_integration = GlicMediaIntegration::GetFor(web_contents)) {
    media_root_node =
        std::make_unique<optimization_guide::proto::ContentNode>();
    media_integration->AppendContext(web_contents, media_root_node.get());
  }
#endif

  url::Origin main_document_origin =
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin();
#if BUILDFLAG(IS_ANDROID)
  // On Android, a PDF tab's page is an empty chrome-native://pdf placeholder
  // with no website, so its origin is empty (""). Use the origin of the URL
  // shown in the omnibox (`GetLastCommittedURL()`) instead: for web PDFs this
  // is the site, same as the PDF document data and desktop. Local PDFs have no
  // website and stay empty.
  if (auto* tab_android = TabAndroid::FromWebContents(web_contents);
      tab_android && tab_android->IsPdf()) {
    main_document_origin =
        url::Origin::Create(web_contents->GetLastCommittedURL());
  }
#endif

  options.fail_on_same_document_url_change =
      url_change_policy == UrlChangePolicy::kFailOnChange;

  FetchContextState state{
      .tab = tab->GetWeakPtr(),
      .primary_page = web_contents->GetPrimaryPage().GetWeakPtr(),
      .tab_data = CreateTabData(tab),
      .last_committed_origin = std::move(main_document_origin),
      .media_root_node = std::move(media_root_node),
      .callback = std::move(callback),
      .journal_entry = std::move(journal_entry),
      .is_screenshot_annotated = is_screenshot_annotated,
  };
  page_content_annotations::FetchPageContext(
      *web_contents, options, std::move(progress_listener),
      base::BindOnce(&HandleFetchPageResult, std::move(state)));
}

}  // namespace glic
