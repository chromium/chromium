// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/get_screenshot_tool.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/tool_result_data.h"
#include "chrome/browser/actor/tools/get_screenshot_tool_result.h"
#include "chrome/browser/actor/tools/page_capture_utils.h"
#include "chrome/browser/actor/tools/screenshot_frame_redaction.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/page_content_annotations/content/page_context_fetcher_options.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/frame/frame_owner_element_type.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/codec/jpeg_codec.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace actor {

namespace {

// Returns true if `page` contains an active cross-origin subframe whose bounds
// Blink omits from `AnnotatedPageContent` and `ScreenshotInfo` (<object>,
// <embed>, <frame>, or inner frame trees; see crbug.com/381273397). Cross-
// origin <iframe>s and their clipped descendants (such as the OOPIF PDF
// viewer's nested <embed>) are already redacted by
// `PaintOverCrossOriginFrames()`.
bool HasUnredactableCrossOriginSubframe(content::Page& page) {
  content::RenderFrameHost& main_rfh = page.GetMainDocument();
  const url::Origin& main_origin = main_rfh.GetLastCommittedOrigin();
  bool found = false;
  main_rfh.ForEachRenderFrameHostWithAction([&](content::RenderFrameHost* rfh) {
    if (rfh == &main_rfh) {
      return content::RenderFrameHost::FrameIterationAction::kContinue;
    }
    if (!rfh->IsActive()) {
      return content::RenderFrameHost::FrameIterationAction::kSkipChildren;
    }
    if (rfh->GetFrameOwnerElementType() ==
        blink::FrameOwnerElementType::kIframe) {
      return main_origin.IsSameOriginWith(rfh->GetLastCommittedOrigin())
                 ? content::RenderFrameHost::FrameIterationAction::kContinue
                 : content::RenderFrameHost::FrameIterationAction::
                       kSkipChildren;
    }
    // Blink skips the entire non-iframe embedded subtree in APC, so fail
    // closed if this frame or any active descendant is cross-origin.
    rfh->ForEachRenderFrameHostWithAction([&](content::RenderFrameHost* desc) {
      if (!desc->IsActive()) {
        return content::RenderFrameHost::FrameIterationAction::kSkipChildren;
      }
      if (!main_origin.IsSameOriginWith(desc->GetLastCommittedOrigin())) {
        found = true;
        return content::RenderFrameHost::FrameIterationAction::kStop;
      }
      return content::RenderFrameHost::FrameIterationAction::kContinue;
    });
    return found
               ? content::RenderFrameHost::FrameIterationAction::kStop
               : content::RenderFrameHost::FrameIterationAction::kSkipChildren;
  });
  return found;
}

// Decodes `viewport.screenshot`, paints over cross-origin iframes and popups,
// and re-encodes as JPEG. Fails closed if decode or encode fails so unredacted
// pixels never leave Chrome.
ToolResult RedactAndEncodeScreenshot(CapturedViewport viewport) {
  SkBitmap bitmap = gfx::JPEGCodec::Decode(viewport.screenshot);
  std::vector<uint8_t>().swap(viewport.screenshot);
  if (bitmap.drawsNothing()) {
    return ToolResult(
        ToolError(mojom::ActionResultCode::kScreenshotCaptureFailed,
                  "Captured screenshot could not be decoded for redaction"));
  }
  PaintOverCrossOriginFrames(viewport.page_content, viewport.screenshot_info,
                             bitmap);
  viewport = {};

  using page_content_annotations::ScreenshotOptions;
  ScreenshotOptions::ScreenshotCollectionOptions encode_options;
  encode_options.screenshot_image_format =
      ScreenshotOptions::ScreenshotImageFormat::kJpeg;
  encode_options.screenshot_compression_quality =
      ScreenshotOptions::ScreenshotCompressionQuality::kHigh;
  std::optional<std::vector<uint8_t>> encoded =
      page_content_annotations::EncodeScreenshot(bitmap, encode_options);
  if (!encoded || encoded->empty()) {
    return ToolResult(
        ToolError(mojom::ActionResultCode::kScreenshotCaptureFailed,
                  "Redacted screenshot could not be encoded"));
  }
  return ToolResult(
      GetScreenshotToolResult(std::move(*encoded), "image/jpeg",
                              gfx::Size(bitmap.width(), bitmap.height())));
}

}  // namespace

GetScreenshotTool::GetScreenshotTool(TaskId task_id,
                                     ToolDelegate& tool_delegate,
                                     ActorSurface& actor_surface,
                                     base::WeakPtr<content::Page> target_page)
    : Tool(task_id, tool_delegate),
      actor_surface_handle_(actor_surface.GetHandle()),
      target_page_(std::move(target_page)) {}

GetScreenshotTool::~GetScreenshotTool() = default;

void GetScreenshotTool::Validate(DeprecatedToolCallback callback) {
  if (std::optional<mojom::ActionResultCode> error =
          CheckCaptureTargetPage(actor_surface_handle_, target_page_)) {
    PostResponseTask(std::move(callback), MakeResult(*error));
    return;
  }
  PostResponseTask(std::move(callback), MakeOkResult());
}

mojom::ActionResultPtr GetScreenshotTool::TimeOfUseValidation(
    const optimization_guide::proto::AnnotatedPageContent* last_observation) {
  if (std::optional<mojom::ActionResultCode> error =
          CheckCaptureTargetPage(actor_surface_handle_, target_page_)) {
    return MakeResult(*error);
  }
  return MakeOkResult(/*requires_page_stabilization=*/false);
}

void GetScreenshotTool::Invoke(ToolResultCallback callback) {
  ActorSurface* actor_surface = actor_surface_handle_.Get();
  CHECK(actor_surface);
  content::WebContents* web_contents = actor_surface->GetWebContents();
  CHECK(web_contents);

  if (HasUnredactableCrossOriginSubframe(web_contents->GetPrimaryPage())) {
    PostResponseTask(
        std::move(callback),
        ToolResult(ToolError(
            mojom::ActionResultCode::kScreenshotCaptureFailed,
            "Page contains unredactable cross-origin embedded content")));
    return;
  }

  page_content_annotations::FetchPageContextOptions options;
  ConfigureViewportCaptureOptions(options);
  page_context_fetcher_ =
      std::make_unique<page_content_annotations::PageContextFetcher>(
          /*get_screenshot_service_callback=*/base::NullCallback(),
          /*progress_listener=*/nullptr,
          /*fetch_pdf_content_callback=*/base::NullCallback());
  page_context_fetcher_->FetchStart(
      *web_contents, options,
      base::BindOnce(&GetScreenshotTool::OnScreenshotFetched,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void GetScreenshotTool::Cancel() {
  // Destroying the fetcher synchronously runs its pending callback; ignore it.
  weak_ptr_factory_.InvalidateWeakPtrs();
  page_context_fetcher_.reset();
}

void GetScreenshotTool::OnScreenshotFetched(
    ToolResultCallback callback,
    base::expected<
        std::unique_ptr<page_content_annotations::FetchPageContextResult>,
        page_content_annotations::FetchPageContextErrorDetails> result) {
  page_context_fetcher_.reset();

  if (std::optional<mojom::ActionResultCode> error =
          CheckCaptureTargetPage(actor_surface_handle_, target_page_)) {
    PostResponseTask(std::move(callback), ToolResult(ToolError(*error)));
    return;
  }

  if (HasUnredactableCrossOriginSubframe(*target_page_)) {
    PostResponseTask(
        std::move(callback),
        ToolResult(ToolError(
            mojom::ActionResultCode::kScreenshotCaptureFailed,
            "Page contains unredactable cross-origin embedded content")));
    return;
  }

  base::expected<CapturedViewport, ToolError> viewport =
      ExtractCapturedViewport(std::move(result));
  if (!viewport.has_value()) {
    PostResponseTask(std::move(callback),
                     ToolResult(std::move(viewport.error())));
    return;
  }

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::TaskPriority::USER_BLOCKING},
      base::BindOnce(&RedactAndEncodeScreenshot, std::move(*viewport)),
      base::BindOnce(&GetScreenshotTool::OnScreenshotRedacted,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void GetScreenshotTool::OnScreenshotRedacted(ToolResultCallback callback,
                                             ToolResult result) {
  // The tab may have crashed or navigated while redacting off-thread.
  if (std::optional<mojom::ActionResultCode> error =
          CheckCaptureTargetPage(actor_surface_handle_, target_page_)) {
    result = ToolResult(ToolError(*error));
  } else if (result.Ok()) {
    result.deprecated_action_result()->requires_page_stabilization = false;
  }
  std::move(callback).Run(std::move(result));
}

std::string GetScreenshotTool::DebugString() const {
  return "GetScreenshotTool";
}

std::string GetScreenshotTool::JournalEvent() const {
  return "GetScreenshot";
}

GURL GetScreenshotTool::JournalURL() const {
  ActorSurface* actor_surface = actor_surface_handle_.Get();
  if (actor_surface && actor_surface->GetWebContents()) {
    return actor_surface->GetWebContents()->GetLastCommittedURL();
  }
  return GURL();
}

std::unique_ptr<ObservationDelayController>
GetScreenshotTool::GetObservationDelayer(
    ObservationDelayController::PageStabilityConfig page_stability_config) {
  return nullptr;
}

ActorSurfaceHandle GetScreenshotTool::GetTargetActorSurface() const {
  return actor_surface_handle_;
}

}  // namespace actor
