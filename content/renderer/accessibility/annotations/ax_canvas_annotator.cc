// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/renderer/accessibility/annotations/ax_canvas_annotator.h"

#include <stddef.h>

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/containers/map_util.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "content/public/renderer/render_frame.h"
#include "content/renderer/accessibility/render_accessibility_impl.h"
#include "skia/ext/image_operations.h"
#include "skia/ext/skia_utils_base.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/web/web_ax_context.h"
#include "third_party/blink/public/web/web_ax_object.h"
#include "third_party/blink/public/web/web_document.h"
#include "third_party/blink/public/web/web_element.h"
#include "third_party/blink/public/web/web_node.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColorSpace.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "ui/accessibility/ax_role_properties.h"
#include "ui/accessibility/ax_tree_update.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/skia_util.h"

namespace content {

namespace {

constexpr int kMaxCanvasDimension = 2048;

// Converts non-sRGB-gamma bitmaps (e.g. float16 or linear-space canvases) to
// sRGB N32Premul, converts other non-N32, unpremultiplied, or row-padded
// bitmaps via `skia::SkBitmapToN32OpaqueOrPremul()` as required by
// `skia.mojom.BitmapN32`, and proportionally downsamples bitmaps larger than
// `kMaxCanvasDimension`. Returns `std::nullopt` on failure.
std::optional<SkBitmap> ConvertToBitmapN32AndResize(SkBitmap bitmap) {
  CHECK(!bitmap.drawsNothing());
  CHECK(bitmap.getPixels());
  // OCR processes grayscale pixels assuming sRGB gamma, so Display-P3 N32
  // (which shares sRGB gamma) does not need a full-frame CPU color conversion.
  if (bitmap.colorSpace() && !bitmap.colorSpace()->gammaCloseToSRGB()) {
    SkBitmap converted;
    if (!converted.tryAllocPixels(SkImageInfo::MakeN32Premul(
            bitmap.width(), bitmap.height(), SkColorSpace::MakeSRGB())) ||
        !bitmap.readPixels(converted.pixmap())) {
      return std::nullopt;
    }
    bitmap = std::move(converted);
  } else {
    // Convert non-N32, unpremultiplied, or row-padded bitmaps in one pass.
    SkBitmap converted;
    if (!skia::SkBitmapToN32OpaqueOrPremul(bitmap, &converted)) {
      return std::nullopt;
    }
    bitmap = std::move(converted);
  }

  // Proportionally downsample large canvases (e.g. on High-DPI / Retina
  // displays) to fit within `kMaxCanvasDimension` instead of dropping them.
  // `RESIZE_BETTER` is used to avoid main-thread UI stalls from Lanczos-3.
  if (bitmap.width() > kMaxCanvasDimension ||
      bitmap.height() > kMaxCanvasDimension) {
    const float scale = static_cast<float>(kMaxCanvasDimension) /
                        std::max(bitmap.width(), bitmap.height());
    gfx::Size target_size = gfx::ScaleToFlooredSize(
        gfx::Size(bitmap.width(), bitmap.height()), scale);
    target_size.SetToMax(gfx::Size(1, 1));
    target_size.SetToMin(gfx::Size(kMaxCanvasDimension, kMaxCanvasDimension));
    bitmap = skia::ImageOperations::Resize(
        bitmap, skia::ImageOperations::RESIZE_BETTER, target_size.width(),
        target_size.height());
    if (bitmap.drawsNothing()) {
      return std::nullopt;
    }
  }

  return bitmap;
}

// Extracts newline-separated non-empty text lines from `visual_annotation`.
// TODO(crbug.com/498093320): Use OCR blocks and paragraphs to better
// represent the structure of drawn text.
std::string ExtractOcrText(
    const screen_ai::mojom::VisualAnnotation& visual_annotation) {
  size_t total_size = 0;
  for (const auto& line : visual_annotation.lines) {
    if (!line->text_line.empty()) {
      total_size += line->text_line.size() + 1;
    }
  }
  std::string text;
  text.reserve(total_size);
  for (const auto& line : visual_annotation.lines) {
    if (line->text_line.empty()) {
      continue;
    }
    if (!text.empty()) {
      text += "\n";
    }
    text += line->text_line;
  }
  return text;
}

}  // namespace

AXCanvasAnnotator::CanvasAnnotationInfo::CanvasAnnotationInfo() = default;
AXCanvasAnnotator::CanvasAnnotationInfo::~CanvasAnnotationInfo() = default;

// static
std::optional<SkBitmap>
AXCanvasAnnotator::ConvertToBitmapN32AndResizeForTesting(SkBitmap bitmap) {
  return ConvertToBitmapN32AndResize(std::move(bitmap));
}

AXCanvasAnnotator::AXCanvasAnnotator(
    RenderAccessibilityImpl* const render_accessibility)
    : render_accessibility_(CHECK_DEREF(render_accessibility)) {}

AXCanvasAnnotator::~AXCanvasAnnotator() = default;

void AXCanvasAnnotator::Annotate(const blink::WebDocument& document,
                                 ui::AXTreeUpdate* update,
                                 bool load_complete) {
  if (!annotations_enabled_) {
    return;
  }

  PruneStaleAnnotations(document);

  for (auto& node_data : update->nodes) {
    if (node_data.role != ax::mojom::Role::kCanvas) {
      continue;
    }

    blink::WebAXObject src =
        blink::WebAXObject::FromWebDocumentByID(document, node_data.id);
    AddCanvasAnnotationForNode(src, node_data);
  }
}

void AXCanvasAnnotator::DidCreateNewDocument() {
  annotations_enabled_ = false;
  annotator_remote_.reset();
  canvas_annotations_.clear();
}

void AXCanvasAnnotator::EnableAnnotations() {
  annotations_enabled_ = true;
}

void AXCanvasAnnotator::CancelAnnotations() {
  if (!annotations_enabled_) {
    return;
  }
  annotations_enabled_ = false;
  OnOcrDisconnected();
}

bool AXCanvasAnnotator::ConnectOcrIfNeeded() {
  // If remote is already bound and connected, reuse it. If bound but
  // disconnected (e.g., OCR service restarted or disconnected), falling through
  // to reset() safely resets the remote so it can be rebound.
  if (annotator_remote_.is_bound() && annotator_remote_.is_connected()) {
    return true;
  }
  if (!render_accessibility_->render_frame()) {
    return false;
  }
  annotator_remote_.reset();
  render_accessibility_->render_frame()
      ->GetBrowserInterfaceBroker()
      .GetInterface(annotator_remote_.BindNewPipeAndPassReceiver());
  annotator_remote_->SetClientType(screen_ai::mojom::OcrClientType::kCanvas);
  annotator_remote_.set_disconnect_handler(base::BindOnce(
      &AXCanvasAnnotator::OnOcrDisconnected, weak_factory_.GetWeakPtr()));
  return true;
}

void AXCanvasAnnotator::OnOcrDisconnected() {
  annotator_remote_.reset();
  for (auto& [ax_id, info] : canvas_annotations_) {
    if (info.pending_request_weak_factory.has_value()) {
      info.pending_request_weak_factory.reset();
      // Reset the cached bitmap hash so that if the canvas still needs OCR,
      // it can be re-evaluated when the service reconnects.
      info.last_bitmap_hash.reset();
    }
  }
}

uint32_t AXCanvasAnnotator::GetAXModeToEnableAnnotations() {
  return kEnableAXMode;
}

bool AXCanvasAnnotator::HasAXActionToEnableAnnotations() {
  return false;
}

ax::mojom::Action AXCanvasAnnotator::GetAXActionToEnableAnnotations() {
  return ax::mojom::Action::kNone;
}

void AXCanvasAnnotator::AddDebuggingAttributes(
    const std::vector<ui::AXTreeUpdate>& updates) {
  DVLOG(1) << "AXCanvasAnnotator::AddDebuggingAttributes - "
              "Canvas annotations size: "
           << canvas_annotations_.size();
  for (const auto& [ax_id, info] : canvas_annotations_) {
    DVLOG(1) << "  AXID: " << ax_id << ", is_pending: "
             << (info.pending_request_weak_factory.has_value() ? "true"
                                                               : "false")
             << ", text: \"" << info.text << "\"";
  }
}

void AXCanvasAnnotator::AddCanvasAnnotationForNode(
    const blink::WebAXObject& src,
    ui::AXNodeData& dst) {
  if (src.IsDetached() || src.IsIgnored()) {
    // Skip ignored canvases without evicting cached OCR text so hidden static
    // canvases keep their annotation when shown again. As a result, if a
    // hidden canvas is tainted and then resized back to origin-clean before
    // being shown again, the stale pre-taint text can be attached until the
    // next OCR pass runs. This only uses pre-taint text and never exposes
    // tainted pixels.
    return;
  }

  RefreshCanvasAnnotation(src, dst.id);

  if (const auto* info = base::FindOrNull(canvas_annotations_, dst.id);
      info && !info->text.empty()) {
    // Preserve existing OCR annotation text when no new OCR pass is needed
    // or while a new OCR request runs asynchronously.
    dst.AddStringAttribute(ax::mojom::StringAttribute::kCanvasAnnotation,
                           info->text);
  }
}

void AXCanvasAnnotator::RefreshCanvasAnnotation(const blink::WebAXObject& src,
                                                int ax_id) {
  CHECK(!src.IsDetached());
  CHECK(!src.IsIgnored());

  // Discard cached or in-flight OCR state when the canvas is no longer
  // origin-clean, while leaving Basic Mode 2D text annotations on `dst`
  // intact.
  if (!src.GetNode().DynamicTo<blink::WebElement>().IsCanvasOriginClean()) {
    EvictCanvasAnnotation(src, ax_id);
    return;
  }

  // Do not initiate image extraction if annotation was not requested for this
  // canvas.
  if (!src.HasRequestedAnnotation()) {
    return;
  }

  // Wait for any in-flight OCR request to complete before taking a screenshot;
  // OnCanvasAnnotated() triggers a follow-up serialization pass that will
  // process the latest canvas state.
  CanvasAnnotationInfo& info = canvas_annotations_[ax_id];
  if (info.pending_request_weak_factory.has_value()) {
    return;
  }

  blink::WebElement element = src.GetNode().To<blink::WebElement>();
  CHECK(!element.IsNull());
  SkBitmap bitmap = element.ImageContents();
  std::optional<size_t> bitmap_hash = gfx::FastHashBitmap(bitmap);
  if (!bitmap_hash.has_value()) {
    // Clear cached OCR text when the screenshot is empty, while leaving `dst`
    // untouched so any 2D text runs Blink serialized onto `dst` stay intact.
    EvictCanvasAnnotation(src, ax_id);
    return;
  }

  // Skip OCR if the pixel contents match the last frame dispatched for OCR.
  if (bitmap_hash == info.last_bitmap_hash) {
    KeepCachedCanvasAnnotation(src);
    return;
  }

  std::optional<SkBitmap> prepared_bitmap =
      ConvertToBitmapN32AndResize(std::move(bitmap));
  if (!prepared_bitmap.has_value()) {
    // Evict cached state and clear the request flag so failed pixel conversion
    // or downsampling does not leave stale text or trigger repeated readbacks.
    EvictCanvasAnnotation(src, ax_id);
    return;
  }

  if (!ConnectOcrIfNeeded()) {
    // Keep HasRequestedAnnotation() set so a later update retries once
    // connected.
    return;
  }

  // Only clear the annotation request flag on the source node once the
  // bitmap and OCR service connection have succeeded and the request is being
  // dispatched.
  src.ClearHasRequestedAnnotation();

  info.pending_request_weak_factory.emplace(this);
  info.last_bitmap_hash = bitmap_hash;

  annotator_remote_->PerformOcrAndReturnAnnotation(
      *prepared_bitmap,
      base::BindOnce(&AXCanvasAnnotator::OnCanvasAnnotated,
                     info.pending_request_weak_factory->GetWeakPtr(), ax_id));
}

void AXCanvasAnnotator::EvictCanvasAnnotation(const blink::WebAXObject& src,
                                              int ax_id) {
  src.ClearHasRequestedAnnotation();
  canvas_annotations_.erase(ax_id);
}

void AXCanvasAnnotator::KeepCachedCanvasAnnotation(
    const blink::WebAXObject& src) {
  // Keep `text` and `last_bitmap_hash` in `canvas_annotations_` and clear
  // Blink's request flag since the pixel contents have not changed.
  src.ClearHasRequestedAnnotation();
}

void AXCanvasAnnotator::SetCanvasAnnotation(CanvasAnnotationInfo& info,
                                            std::string text) {
  info.text = std::move(text);
  info.pending_request_weak_factory.reset();
}

void AXCanvasAnnotator::OnCanvasAnnotated(
    int ax_id,
    screen_ai::mojom::VisualAnnotationPtr visual_annotation) {
  CanvasAnnotationInfo* info = FindPendingAnnotation(ax_id);
  if (!info) {
    return;
  }

  blink::WebAXContext* ax_context = render_accessibility_->GetAXContext();
  CHECK(ax_context);
  if (!ax_context->HasActiveDocument()) {
    return;
  }

  // Updating layout and AX across all documents brings the lifecycle to
  // kLayoutClean before MarkWebAXObjectDirty() checks IsIncludedInTree(). It
  // can also synchronously serialize (re-entering Annotate() and
  // PruneStaleAnnotations()) or run observers that destroy this annotator or
  // replace `ax_context_`.
  // Guard with the per-request WeakPtr so both annotator destruction and
  // re-entrant eviction or replacement of this request are detected.
  // TODO(crbug.com/498093320): Replace synchronous UpdateAXForAllDocuments()
  // with an asynchronous post-layout callback (e.g. RunAfterAXLayoutClean())
  // once available.
  base::WeakPtr<AXCanvasAnnotator> request_weak_ptr =
      info->pending_request_weak_factory->GetWeakPtr();
  ax_context->UpdateAXForAllDocuments();
  if (!request_weak_ptr) {
    return;
  }
  ax_context = render_accessibility_->GetAXContext();
  CHECK(ax_context);
  if (!ax_context->HasActiveDocument()) {
    return;
  }

  ApplyCanvasAnnotation(ax_id, *ax_context, *visual_annotation);
}

void AXCanvasAnnotator::ApplyCanvasAnnotation(
    int ax_id,
    blink::WebAXContext& ax_context,
    const screen_ai::mojom::VisualAnnotation& visual_annotation) {
  CanvasAnnotationInfo* info = FindPendingAnnotation(ax_id);
  if (!info) {
    return;
  }

  // Resolve the live WebAXObject by `ax_id` rather than binding a WebAXObject
  // directly, since WebAXObject::AxID() returns -1 once detached and would fail
  // to erase the pending entry if the AXObject was detached or recreated.
  blink::WebAXObject canvas = blink::WebAXObject::FromWebDocumentByID(
      render_accessibility_->GetMainDocument(), ax_id);
  if (canvas.IsDetached()) {
    EvictCanvasAnnotation(canvas, ax_id);
    return;
  }
  if (!canvas.GetNode().DynamicTo<blink::WebElement>().IsCanvasOriginClean()) {
    const bool had_cached_text = !info->text.empty();
    EvictCanvasAnnotation(canvas, ax_id);
    if (had_cached_text) {
      MarkCanvasDirty(canvas, ax_context);
    }
    return;
  }

  std::string text = ExtractOcrText(visual_annotation);
  const bool text_changed = info->text != text;
  SetCanvasAnnotation(*info, std::move(text));

  // Dirty the canvas and schedule immediate serialization when the annotation
  // text changed or when another frame was queued while this request was in
  // flight (`canvas.HasRequestedAnnotation()`).
  if (text_changed || canvas.HasRequestedAnnotation()) {
    MarkCanvasDirty(canvas, ax_context);
  }
}

AXCanvasAnnotator::CanvasAnnotationInfo*
AXCanvasAnnotator::FindPendingAnnotation(int ax_id) {
  auto* info = base::FindOrNull(canvas_annotations_, ax_id);
  if (!info || !info->pending_request_weak_factory.has_value()) {
    return nullptr;
  }
  // Disabling or resetting annotations always clears
  // `pending_request_weak_factory` across the cache, so a pending entry can
  // only exist while annotations are enabled.
  CHECK(annotations_enabled_);
  return info;
}

void AXCanvasAnnotator::MarkCanvasDirty(const blink::WebAXObject& canvas,
                                        blink::WebAXContext& ax_context) {
  if (canvas.IsIncludedInTree()) {
    render_accessibility_->MarkWebAXObjectDirty(canvas);
    ax_context.ScheduleImmediateSerialization();
  }
}

void AXCanvasAnnotator::PruneStaleAnnotations(
    const blink::WebDocument& document) {
  // TODO(crbug.com/498093320): Add metrics on cache size and cleanup and
  // consider storing the annotations directly in Blink's HTMLCanvasElement to
  // avoid the need for a cache.
  std::erase_if(canvas_annotations_, [&document](const auto& item) {
    return blink::WebAXObject::FromWebDocumentByID(document, item.first)
        .IsDetached();
  });
}

}  // namespace content
