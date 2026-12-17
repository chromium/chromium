// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/page_capture_utils.h"

#include <optional>
#include <utility>

#include "base/check.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/strcat.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/tool_result_data.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/page_content_annotations/content/page_context_fetcher_options.h"
#include "content/public/browser/page.h"
#include "content/public/browser/web_contents.h"

namespace actor {

namespace {

mojom::ActionResultCode ToActionResultCode(
    page_content_annotations::FetchPageContextError error) {
  using page_content_annotations::FetchPageContextError;
  switch (error) {
    case FetchPageContextError::kWebContentsWentAway:
      return mojom::ActionResultCode::kTabWentAway;
    case FetchPageContextError::kWebContentsChanged:
      return mojom::ActionResultCode::kScreenshotCapturePageChanged;
    case FetchPageContextError::kPageContextNotEligible:
      return mojom::ActionResultCode::kScreenshotCapturePageNotEligible;
    case FetchPageContextError::kUnknown:
      return mojom::ActionResultCode::kScreenshotCaptureFailed;
  }
}

}  // namespace

CapturedViewport::CapturedViewport() = default;
CapturedViewport::CapturedViewport(CapturedViewport&&) noexcept = default;
CapturedViewport& CapturedViewport::operator=(CapturedViewport&&) noexcept =
    default;
CapturedViewport::~CapturedViewport() = default;

std::optional<mojom::ActionResultCode> CheckCaptureTargetPage(
    const ActorSurfaceHandle& actor_surface_handle,
    const base::WeakPtr<content::Page>& target_page) {
  ActorSurface* actor_surface = actor_surface_handle.Get();
  if (!actor_surface || !actor_surface->GetWebContents()) {
    return mojom::ActionResultCode::kTabWentAway;
  }
  content::WebContents* web_contents = actor_surface->GetWebContents();
  if (web_contents->IsCrashed()) {
    return mojom::ActionResultCode::kRendererCrashed;
  }
  if (!target_page || &*target_page != &web_contents->GetPrimaryPage()) {
    return mojom::ActionResultCode::kScreenshotCapturePageChanged;
  }
  return std::nullopt;
}

ToolError ToToolError(
    const page_content_annotations::FetchPageContextErrorDetails& error) {
  return ToolError(ToActionResultCode(error.error_code), error.message);
}

void ConfigureViewportCaptureOptions(
    page_content_annotations::FetchPageContextOptions& options) {
  using page_content_annotations::ScreenshotOptions;

  // Capture at natural viewport resolution so the bitmap's pixels match both
  // `AnnotatedPageContent` geometry and `ScreenshotInfo`, with minimal
  // compression because callers redact and re-encode the image afterwards.
  static constexpr int kNoScaling = 0;
  ScreenshotOptions::ScreenshotCollectionOptions collection_options;
  collection_options.max_width = kNoScaling;
  collection_options.max_height = kNoScaling;
  collection_options.screenshot_image_format =
      ScreenshotOptions::ScreenshotImageFormat::kJpeg;
  collection_options.screenshot_compression_quality =
      ScreenshotOptions::ScreenshotCompressionQuality::kNone;

  options.screenshot_options = ScreenshotOptions::ViewportOnly(
      /*paint_preview_options=*/std::nullopt, collection_options);
  options.annotated_page_content_options =
      optimization_guide::ActionableAIPageContentOptions(
          /*on_critical_path=*/true);
}

base::expected<CapturedViewport, ToolError> ExtractCapturedViewport(
    page_content_annotations::FetchPageContextResultCallbackArg fetch_result) {
  if (!fetch_result.has_value()) {
    return base::unexpected(ToToolError(fetch_result.error()));
  }
  CHECK(fetch_result.value());
  page_content_annotations::FetchPageContextResult& fetched =
      *fetch_result.value();
  if (!fetched.screenshot_result.has_value()) {
    return base::unexpected(
        ToolError(mojom::ActionResultCode::kScreenshotCaptureFailed,
                  fetched.screenshot_result.error().message));
  }
  if (fetched.screenshot_result->screenshot_data.empty()) {
    return base::unexpected(
        ToolError(mojom::ActionResultCode::kScreenshotCaptureFailed,
                  "Captured screenshot data is empty"));
  }
  if (!fetched.annotated_page_content_result.has_value()) {
    return base::unexpected(ToolError(
        mojom::ActionResultCode::kScreenshotCaptureFailed,
        base::StrCat({"Captured page content is unavailable: ",
                      fetched.annotated_page_content_result.error().message})));
  }

  CapturedViewport viewport;
  viewport.screenshot = std::move(fetched.screenshot_result->screenshot_data);
  viewport.page_content =
      std::move(fetched.annotated_page_content_result->proto);
  viewport.screenshot_info = std::move(fetched.screenshot_info);
  return viewport;
}

}  // namespace actor
