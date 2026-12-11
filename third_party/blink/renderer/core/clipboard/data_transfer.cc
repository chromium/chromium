/*
 * Copyright (C) 2006, 2007, 2008 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE COMPUTER, INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE COMPUTER, INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/core/clipboard/data_transfer.h"

#include <cmath>
#include <memory>
#include <optional>

#include "build/build_config.h"
#include "third_party/blink/renderer/core/clipboard/clipboard_utilities.h"
#include "third_party/blink/renderer/core/clipboard/data_object.h"
#include "third_party/blink/renderer/core/clipboard/data_transfer_access_policy.h"
#include "third_party/blink/renderer/core/clipboard/data_transfer_item.h"
#include "third_party/blink/renderer/core/clipboard/data_transfer_item_list.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/editing/ephemeral_range.h"
#include "third_party/blink/renderer/core/editing/frame_selection.h"
#include "third_party/blink/renderer/core/editing/serializers/serialization.h"
#include "third_party/blink/renderer/core/editing/visible_selection.h"
#include "third_party/blink/renderer/core/fileapi/file_list.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/visual_viewport.h"
#include "third_party/blink/renderer/core/html/forms/text_control_element.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/keywords.h"
#include "third_party/blink/renderer/core/layout/layout_image.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/loader/resource/image_resource_content.h"
#include "third_party/blink/renderer/core/page/drag_image.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/paint/cull_rect_updater.h"
#include "third_party/blink/renderer/core/paint/paint_info.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/paint/paint_layer_painter.h"
#include "third_party/blink/renderer/platform/graphics/paint/ignore_paint_timing_scope.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_canvas.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_record_builder.h"
#include "third_party/blink/renderer/platform/graphics/static_bitmap_image.h"
#include "third_party/blink/renderer/platform/graphics/unaccelerated_static_bitmap_image.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_response.h"
#include "third_party/blink/renderer/platform/network/http_names.h"
#include "third_party/blink/renderer/platform/network/mime/mime_type_registry.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/skia/include/core/SkSurface.h"
#include "ui/base/clipboard/clipboard_constants.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom-blink.h"
#include "ui/gfx/geometry/rect_conversions.h"

#if BUILDFLAG(IS_WIN)
#include "third_party/blink/renderer/platform/wtf/text/line_ending.h"
#endif

namespace blink {

namespace {

enum class NodeImagePurpose { kDrag, kClipboard };

class NodeImageBuilder {
  STACK_ALLOCATED();

 public:
  NodeImageBuilder(LocalFrame& local_frame,
                   Node& node,
                   NodeImagePurpose purpose)
      : local_frame_(&local_frame),
        node_(&node),
        purpose_(purpose)
#if DCHECK_IS_ON()
        ,
        dom_tree_version_(node.GetDocument().DomTreeVersion())
#endif
  {
    if (purpose_ == NodeImagePurpose::kDrag) {
      for (Node& descendant : NodeTraversal::InclusiveDescendantsOf(*node_)) {
        descendant.SetDragged(true);
      }
    }
  }

  ~NodeImageBuilder() {
#if DCHECK_IS_ON()
    DCHECK_EQ(dom_tree_version_, node_->GetDocument().DomTreeVersion());
#endif
    if (purpose_ == NodeImagePurpose::kDrag) {
      for (Node& descendant : NodeTraversal::InclusiveDescendantsOf(*node_)) {
        descendant.SetDragged(false);
      }
    }
  }

  bool CanCreateImage() { return PrepareImage().has_value(); }

  std::unique_ptr<DragImage> CreateImage() {
    std::optional<gfx::RectF> bounding_box = PrepareImage();
    if (!bounding_box) {
      return nullptr;
    }
    LayoutObject* const dragged_layout_object = node_->GetLayoutObject();
    PaintLayer* layer = dragged_layout_object->EnclosingLayer();
    if (!layer->GetLayoutObject().IsStackingContext()) {
      layer = layer->AncestorStackingContext();
    }
    gfx::RectF cull_rect = *bounding_box;
    cull_rect.Offset(
        gfx::Vector2dF(layer->GetLayoutObject().FirstFragment().PaintOffset()));
    OverriddenCullRectScope cull_rect_scope(
        *layer, CullRect(gfx::ToEnclosingRect(cull_rect)),
        /*disable_expansion*/ true);
    PaintRecordBuilder builder;

    // Ignore paint timing for this offscreen capture, as it can change LCP and
    // cause spurious element timings (see crbug.com/40838402 and
    // crbug.com/547997751).
    IgnorePaintTimingScope ignore_paint_timing;
    IgnorePaintTimingScope::IncrementIgnoreDepth();

    dragged_layout_object->GetDocument().Lifecycle().AdvanceTo(
        DocumentLifecycle::kInPaint);
    PaintLayerPainter(*layer).Paint(builder.Context(),
                                    PaintFlag::kOmitCompositingInfo);
    dragged_layout_object->GetDocument().Lifecycle().AdvanceTo(
        DocumentLifecycle::kPaintClean);

    gfx::Vector2dF paint_offset = bounding_box->OffsetFromOrigin();
    PropertyTreeState border_box_properties = layer->GetLayoutObject()
                                                  .FirstFragment()
                                                  .LocalBorderBoxProperties()
                                                  .Unalias();
    // We paint in the containing transform node's space. Add the offset from
    // the layer to this transform space.
    paint_offset +=
        gfx::Vector2dF(layer->GetLayoutObject().FirstFragment().PaintOffset());

    return DataTransfer::CreateDragImageForFrame(
        *local_frame_, 1.0f, bounding_box->size(), paint_offset, builder,
        border_box_properties,
        purpose_ == NodeImagePurpose::kClipboard
            ? std::make_optional(ClipboardSize(*bounding_box))
            : std::nullopt);
  }

 private:
  // Layout coordinates include page zoom and, on some platforms, device scale.
  // Clipboard pixels should not change when the user changes either one.
  gfx::SizeF ClipboardSize(const gfx::RectF& bounds) const {
    return gfx::ScaleSize(bounds.size(),
                          1.0f / local_frame_->LayoutZoomFactor());
  }

  std::optional<gfx::RectF> PrepareImage() {
#if DCHECK_IS_ON()
    DCHECK_EQ(dom_tree_version_, node_->GetDocument().DomTreeVersion());
#endif
    // Preparing a bitmap requires clean paint properties as well as layout.
    // Detached documents and postponed/reentrant lifecycle updates cannot
    // provide a snapshot.
    if (purpose_ == NodeImagePurpose::kDrag) {
      local_frame_->View()->UpdateAllLifecyclePhasesExceptPaint(
          DocumentUpdateReason::kDragImage);
    } else {
      LocalFrameView* view = local_frame_->View();
      LocalFrameView* root_view = local_frame_->LocalFrameRoot().View();
      // Local roots have no parent layout to attach their view to.
      if (!view || !local_frame_->IsAttached() ||
          (!local_frame_->IsLocalRoot() && !view->IsAttached()) || !root_view ||
          root_view->IsUpdatingLifecycle() ||
          node_->GetDocument().Lifecycle().StateTransitionDisallowed() ||
          !view->UpdateAllLifecyclePhasesExceptPaint(
              DocumentUpdateReason::kContextMenu)) {
        return std::nullopt;
      }
    }
    LayoutObject* const dragged_layout_object = node_->GetLayoutObject();
    if (!dragged_layout_object) {
      return std::nullopt;
    }
    // Paint starting at the nearest stacking context, clipped to the object
    // itself. This will also paint the contents behind the object if the
    // object contains transparency and there are other elements in the same
    // stacking context which stacked below.
    PaintLayer* layer = dragged_layout_object->EnclosingLayer();
    if (!layer->GetLayoutObject().IsStackingContext()) {
      layer = layer->AncestorStackingContext();
    }
    gfx::RectF absolute_bounding_box =
        purpose_ == NodeImagePurpose::kDrag
            ? gfx::RectF(dragged_layout_object
                             ->AbsoluteBoundingBoxRectIncludingDescendants())
            : dragged_layout_object->AbsoluteBoundingBoxRectF();

    if (purpose_ == NodeImagePurpose::kDrag) {
      // Limit drag images to avoid excessive allocation during DnD.
      const int kMaxDimension = 64 * 128;
      if (absolute_bounding_box.width() > kMaxDimension) {
        absolute_bounding_box.set_width(kMaxDimension);
      }
      if (absolute_bounding_box.height() > kMaxDimension) {
        absolute_bounding_box.set_height(kMaxDimension);
      }
    }

    gfx::RectF bounding_box =
        layer->GetLayoutObject()
            .AbsoluteToLocalQuad(gfx::QuadF(gfx::RectF(absolute_bounding_box)))
            .BoundingBox();
    if (purpose_ == NodeImagePurpose::kClipboard) {
      // Limit the final bitmap, rather than zoomed layout bounds. 32M pixels
      // require up to 128 MiB of RGBA storage before PNG encoding. Keep a
      // separate dimension limit for very long, narrow images. These limits
      // bound synchronous clipboard work without cropping the copied image.
      constexpr double kMaxClipboardPixels = 32 * 1024 * 1024;
      constexpr double kMaxClipboardDimension = 32768;
      const gfx::SizeF size = ClipboardSize(bounding_box);
      const double width = std::round(size.width());
      const double height = std::round(size.height());
      if (!std::isfinite(width) || !std::isfinite(height) || width <= 0 ||
          height <= 0 || width > kMaxClipboardDimension ||
          height > kMaxClipboardDimension ||
          width * height > kMaxClipboardPixels) {
        // A clipboard image must not be silently cropped like a drag image.
        return std::nullopt;
      }
    }
    return bounding_box;
  }
  LocalFrame* const local_frame_;
  Node* const node_;
  const NodeImagePurpose purpose_;
#if DCHECK_IS_ON()
  const uint64_t dom_tree_version_;
#endif
};

std::optional<DragOperationsMask> ConvertEffectAllowedToDragOperationsMask(
    const AtomicString& op) {
  // Values specified in
  // https://html.spec.whatwg.org/multipage/dnd.html#dom-datatransfer-effectallowed
  if (op == keywords::kUninitialized) {
    return kDragOperationEvery;
  }
  if (op == keywords::kNone)
    return kDragOperationNone;
  if (op == "copy")
    return kDragOperationCopy;
  if (op == "link")
    return kDragOperationLink;
  if (op == "move")
    return kDragOperationMove;
  if (op == "copyLink") {
    return static_cast<DragOperationsMask>(kDragOperationCopy |
                                           kDragOperationLink);
  }
  if (op == "copyMove") {
    return static_cast<DragOperationsMask>(kDragOperationCopy |
                                           kDragOperationMove);
  }
  if (op == "linkMove") {
    return static_cast<DragOperationsMask>(kDragOperationLink |
                                           kDragOperationMove);
  }
  if (op == "all")
    return kDragOperationEvery;
  return std::nullopt;
}

AtomicString ConvertEffectAllowedToDropEffect(
    const AtomicString& effect_allowed) {
  auto mask = ConvertEffectAllowedToDragOperationsMask(effect_allowed);
  if (!mask.has_value()) {
    return keywords::kNone;
  }
  // The spec [1] doesn't define a specific order drop effects should be
  // prioritized in, and leaves it up to user agents to adapt to their
  // platform's convention.
  // [1] https://html.spec.whatwg.org/multipage/dnd.html#the-dragevent-interface
  // For example, if `effectAllowed` is "all", the entry in the spec table
  // mentions that `dropEffect` should be:
  // > "copy", or, if appropriate, either "link" or "move"
  // In desktop platforms, the usual expectation is that when you drag something
  // within the file system it will be moved (if it's on the same disk).
  // This ordering matches `DragController::DefaultOperationForDrag`.
  if (mask == kDragOperationEvery) {
    return AtomicString("copy");
  }
  if (mask.value() & kDragOperationMove) {
    return AtomicString("move");
  }
  if ((mask.value() & kDragOperationCopy)) {
    return AtomicString("copy");
  }
  if (mask.value() & kDragOperationLink) {
    return AtomicString("link");
  }
  return keywords::kNone;
}

AtomicString ConvertDragOperationsMaskToEffectAllowed(DragOperationsMask op) {
  if (((op & kDragOperationMove) && (op & kDragOperationCopy) &&
       (op & kDragOperationLink)) ||
      (op == kDragOperationEvery))
    return AtomicString("all");
  if ((op & kDragOperationMove) && (op & kDragOperationCopy))
    return AtomicString("copyMove");
  if ((op & kDragOperationMove) && (op & kDragOperationLink))
    return AtomicString("linkMove");
  if ((op & kDragOperationCopy) && (op & kDragOperationLink))
    return AtomicString("copyLink");
  if (op & kDragOperationMove)
    return AtomicString("move");
  if (op & kDragOperationCopy)
    return AtomicString("copy");
  if (op & kDragOperationLink)
    return AtomicString("link");
  return keywords::kNone;
}

// We provide the IE clipboard types (URL and Text), and the clipboard types
// specified in the HTML spec. See
// https://html.spec.whatwg.org/multipage/dnd.html#the-datatransfer-interface
String NormalizeType(const String& type, bool* convert_to_url = nullptr) {
  constexpr char kTypeText[] = "text";
  constexpr char kTypeUrl[] = "url";
  constexpr char kMimeTypePlainTextEtc[] = "text/plain;";

  String clean_type = type.StripWhiteSpace().ToAsciiLower();
  if (clean_type == kTypeText ||
      clean_type.starts_with(kMimeTypePlainTextEtc)) {
    return ui::kMimeTypePlainText;
  }
  if (clean_type == kTypeUrl) {
    if (convert_to_url) {
      *convert_to_url = true;
    }
    return ui::kMimeTypeUriList;
  }
  return clean_type;
}

}  // namespace

// static
DataTransfer* DataTransfer::Create() {
  DataTransfer* data = Create(
      kCopyAndPaste, DataTransferAccessPolicy::kWritable, DataObject::Create());
  data->drop_effect_ = keywords::kNone;
  data->effect_allowed_ = keywords::kNone;
  return data;
}

// static
DataTransfer* DataTransfer::Create(DataTransferType type,
                                   DataTransferAccessPolicy policy,
                                   DataObject* data_object) {
  return MakeGarbageCollected<DataTransfer>(type, policy, data_object);
}

DataTransfer::~DataTransfer() = default;

void DataTransfer::resetDropEffect() {
  drop_effect_ = AtomicString();
}

void DataTransfer::setDropEffect(const AtomicString& effect) {
  if (!IsForDragAndDrop())
    return;

  // The attribute must ignore any attempts to set it to a value other than
  // none, copy, link, and move.
  if (effect != keywords::kNone && effect != "copy" && effect != "link" &&
      effect != "move")
    return;

  // The specification states that dropEffect can be changed at all times, even
  // if the DataTransfer instance is protected or neutered.
  drop_effect_ = effect;
}

void DataTransfer::setEffectAllowed(const AtomicString& effect) {
  if (!IsForDragAndDrop())
    return;

  if (!ConvertEffectAllowedToDragOperationsMask(effect)) {
    // This means that there was no conversion, and the effectAllowed that
    // we are passed isn't a valid effectAllowed, so we should ignore it,
    // and not set |effect_allowed_|.

    // The attribute must ignore any attempts to set it to a value other than
    // none, copy, copyLink, copyMove, link, linkMove, move, all, and
    // uninitialized.
    return;
  }

  if (CanWriteData()) {
    effect_allowed_ = effect;
    data_object_->SetSourceEffectAllowed(effect);
  }
}

void DataTransfer::clearData(const String& type) {
  if (!CanWriteData()) {
    return;
  }
  if (type.IsNull()) {
    // As per spec
    // https://html.spec.whatwg.org/multipage/dnd.html#dom-datatransfer-cleardata,
    // `clearData()` doesn't remove `kFileKind` objects from `item_list_`.
    data_object_->ClearStringItems();
  } else {
    data_object_->ClearData(NormalizeType(type));
  }
}

String DataTransfer::getData(const String& type) const {
  if (!CanReadData())
    return String();

  bool convert_to_url = false;
  String data = data_object_->GetData(NormalizeType(type, &convert_to_url));
  if (!convert_to_url)
    return data;
  return ConvertURIListToURL(data);
}

void DataTransfer::setData(const String& type, const String& data) {
  if (!CanWriteData())
    return;

  data_object_->SetData(NormalizeType(type), data);
}

bool DataTransfer::hasDataStoreItemListChanged() const {
  return data_store_item_list_changed_ || !CanReadTypes();
}

void DataTransfer::OnItemListChanged() {
  data_store_item_list_changed_ = true;
  files_->clear();

  if (!CanReadData()) {
    return;
  }

  for (uint32_t i = 0; i < data_object_->length(); ++i) {
    if (data_object_->Item(i)->Kind() == DataObjectItem::kFileKind) {
      File* file = data_object_->Item(i)->GetAsFile();
      if (file) {
        files_->Append(file);
      }
    }
  }
}

Vector<String> DataTransfer::types() {
  if (!CanReadTypes())
    return Vector<String>();

  data_store_item_list_changed_ = false;
  return data_object_->Types();
}

FileList* DataTransfer::files() const {
  if (!CanReadData()) {
    files_->clear();
    return files_.Get();
  }
  return files_.Get();
}

void DataTransfer::setDragImage(Element* image, int x, int y) {
  DCHECK(image);

  if (!IsForDragAndDrop())
    return;

  // Convert `drag_loc_` from CSS px to physical pixels.
  // `LocalFrame::LayoutZoomFactor` converts from CSS px to physical px by
  // taking into account both device scale factor and page zoom.
  LocalFrame* frame = image->GetDocument().GetFrame();
  // A frameless document has no layout zoom. Still replace any previous image,
  // matching a detached element of this document.
  const float zoom = frame ? frame->LayoutZoomFactor() : 1;
  gfx::Point location = gfx::ScaleToRoundedPoint(gfx::Point(x, y), zoom);

  auto* html_image_element = DynamicTo<HTMLImageElement>(image);
  if (html_image_element && !image->isConnected())
    SetDragImageResource(html_image_element->CachedImage(), location);
  else
    SetDragImageElement(image, location);
}

void DataTransfer::ClearDragImage() {
  setDragImage(nullptr, nullptr, gfx::Point());
}

void DataTransfer::SetDragImageResource(ImageResourceContent* img,
                                        const gfx::Point& loc) {
  setDragImage(img, nullptr, loc);
}

void DataTransfer::SetDragImageElement(Node* node, const gfx::Point& loc) {
  setDragImage(nullptr, node, loc);
}

// static
gfx::RectF DataTransfer::ClipByVisualViewport(const gfx::RectF& absolute_rect,
                                              const LocalFrame& frame) {
  gfx::Rect viewport_in_root_frame =
      ToEnclosingRect(frame.GetPage()->GetVisualViewport().VisibleRect());
  gfx::RectF absolute_viewport(
      frame.View()->ConvertFromRootFrame(viewport_in_root_frame));
  return IntersectRects(absolute_viewport, absolute_rect);
}

// Returns a DragImage whose bitmap contains |contents|, positioned and scaled
// in device space.
//
// static
std::unique_ptr<DragImage> DataTransfer::CreateDragImageForFrame(
    LocalFrame& frame,
    float opacity,
    const gfx::SizeF& layout_size,
    const gfx::Vector2dF& paint_offset,
    PaintRecordBuilder& builder,
    const PropertyTreeState& property_tree_state,
    std::optional<gfx::SizeF> clipboard_size) {
  const float viewport_scale = frame.GetPage()->GetVisualViewport().Scale();
  gfx::SizeF device_size =
      clipboard_size.value_or(gfx::ScaleSize(layout_size, viewport_scale));
  if (clipboard_size) {
    device_size = gfx::SizeF(std::round(device_size.width()),
                             std::round(device_size.height()));
  }
  const float scale_x = clipboard_size
                            ? device_size.width() / layout_size.width()
                            : viewport_scale;
  const float scale_y = clipboard_size
                            ? device_size.height() / layout_size.height()
                            : viewport_scale;
  AffineTransform transform;
  gfx::Vector2dF device_paint_offset =
      gfx::ScaleVector2d(paint_offset, scale_x, scale_y);
  transform.Translate(-device_paint_offset.x(), -device_paint_offset.y());
  transform.Scale(scale_x, scale_y);

  // Rasterize upfront, since DragImage::create() is going to do it anyway
  // (SkImage::asLegacyBitmap).
  SkSurfaceProps surface_props;
  sk_sp<SkSurface> surface = SkSurfaces::Raster(
      SkImageInfo::MakeN32Premul(device_size.width(), device_size.height()),
      &surface_props);
  if (!surface)
    return nullptr;

  SkiaPaintCanvas skia_paint_canvas(surface->getCanvas());
  skia_paint_canvas.concat(transform.ToSkM44());
  builder.EndRecording(skia_paint_canvas, property_tree_state);

  scoped_refptr<Image> image =
      UnacceleratedStaticBitmapImage::Create(surface->makeImageSnapshot());

  // There is no orientation information in the image, so pass
  // kDoNotRespectImageOrientation in order to avoid wasted work looking
  // at orientation.
  return DragImage::Create(image.get(), kDoNotRespectImageOrientation,
                           GetDefaultInterpolationQuality(), opacity);
}

// static
std::unique_ptr<DragImage> DataTransfer::NodeImage(LocalFrame& frame,
                                                   Node& node) {
  // Drag-image lifecycle update covers only `frame`'s local root. An element
  // from another page, another local root, or a frameless document is not in
  // that tree. Painting it would use a stale lifecycle, so use the default
  // drag image instead.
  LocalFrame* node_frame = node.GetDocument().GetFrame();
  if (!node_frame || &node_frame->LocalFrameRoot() != &frame.LocalFrameRoot()) {
    return nullptr;
  }
  NodeImageBuilder image_node(frame, node, NodeImagePurpose::kDrag);
  return image_node.CreateImage();
}

// static
bool DataTransfer::CanCreateNodeImageForClipboard(LocalFrame& frame,
                                                  Node& node) {
  NodeImageBuilder image_node(frame, node, NodeImagePurpose::kClipboard);
  return image_node.CanCreateImage();
}

// static
std::unique_ptr<DragImage> DataTransfer::NodeImageForClipboard(
    LocalFrame& frame,
    Node& node) {
  NodeImageBuilder image_node(frame, node, NodeImagePurpose::kClipboard);
  return image_node.CreateImage();
}

std::unique_ptr<DragImage> DataTransfer::CreateDragImage(
    gfx::Point& loc,
    float device_scale_factor,
    LocalFrame* frame) const {
  loc = drag_loc_;
  if (drag_image_element_) {
    return NodeImage(*frame, *drag_image_element_);
  }
  std::unique_ptr<DragImage> drag_image =
      drag_image_ ? DragImage::Create(drag_image_->GetImage()) : nullptr;
  if (drag_image) {
    drag_image->Scale(device_scale_factor, device_scale_factor);
    return drag_image;
  }
  return nullptr;
}

static ImageResourceContent* GetImageResourceContent(Element* element) {
  // Attempt to pull ImageResourceContent from element
  DCHECK(element);
  if (auto* image = DynamicTo<LayoutImage>(element->GetLayoutObject())) {
    if (image->CachedImage() && !image->CachedImage()->ErrorOccurred())
      return image->CachedImage();
  }
  return nullptr;
}

static void WriteImageToDataObject(DataObject* data_object,
                                   Element* element,
                                   const KURL& image_url) {
  // Shove image data into a DataObject for use as a file
  ImageResourceContent* cached_image = GetImageResourceContent(element);
  if (!cached_image || !cached_image->GetImage() || !cached_image->IsLoaded())
    return;

  Image* image = cached_image->GetImage();
  scoped_refptr<SharedBuffer> image_buffer = image->Data();
  if (!image_buffer || !image_buffer->size())
    return;

  data_object->AddFileSharedBuffer(
      image_buffer, cached_image->IsCorsSameOrigin(), image_url,
      image->FilenameExtension(),
      cached_image->GetResponse().HttpHeaderFields().Get(
          http_names::kContentDisposition));
}

void DataTransfer::DeclareAndWriteDragImage(Element* element,
                                            const KURL& link_url,
                                            const KURL& image_url,
                                            const String& title) {
  if (!data_object_)
    return;

  data_object_->SetURLAndTitle(link_url.IsValid() ? link_url : image_url,
                               title);

  // Write the bytes in the image to the file format.
  WriteImageToDataObject(data_object_.Get(), element, image_url);

  // Put img tag on the clipboard referencing the image
  data_object_->SetData(ui::kMimeTypeHtml,
                        CreateMarkup(element, kIncludeNode, ResolveUrls::kAll));
}

void DataTransfer::WriteURL(Node* node, const KURL& url, const String& title) {
  if (!data_object_)
    return;
  DCHECK(!url.IsEmpty());

  data_object_->SetURLAndTitle(url, title);

  // The URL can also be used as plain text.
  data_object_->SetData(ui::kMimeTypePlainText, url.GetString());

  // The URL can also be used as an HTML fragment.
  data_object_->SetHTMLAndBaseURL(
      CreateMarkup(node, kIncludeNode, ResolveUrls::kAll), url);
}

void DataTransfer::WriteSelection(const FrameSelection& selection) {
  if (!data_object_)
    return;

  if (!EnclosingTextControl(
          selection.ComputeVisibleSelectionInDomTree().Start())) {
    data_object_->SetHTMLAndBaseURL(selection.SelectedHtmlForClipboard(),
                                    selection.GetFrame()->GetDocument()->Url());
  }

  String str = selection.SelectedTextForClipboard();
#if BUILDFLAG(IS_WIN)
  str = NormalizeLineEndingsToCrLf(str);
#endif
  ReplaceNBSPWithSpace(str);
  data_object_->SetData(ui::kMimeTypePlainText, str);
}

void DataTransfer::SetAccessPolicy(DataTransferAccessPolicy policy) {
  // once you go numb, can never go back
  DCHECK(policy_ != DataTransferAccessPolicy::kNumb ||
         policy == DataTransferAccessPolicy::kNumb);
  policy_ = policy;
  if (policy_ == DataTransferAccessPolicy::kNumb && data_object_) {
    data_object_->RemoveObserver(this);
  }
}

bool DataTransfer::CanReadTypes() const {
  return policy_ == DataTransferAccessPolicy::kReadable ||
         policy_ == DataTransferAccessPolicy::kTypesReadable ||
         policy_ == DataTransferAccessPolicy::kWritable;
}

bool DataTransfer::CanReadData() const {
  return policy_ == DataTransferAccessPolicy::kReadable ||
         policy_ == DataTransferAccessPolicy::kWritable;
}

bool DataTransfer::CanWriteData() const {
  return policy_ == DataTransferAccessPolicy::kWritable;
}

bool DataTransfer::CanSetDragImage() const {
  return policy_ == DataTransferAccessPolicy::kWritable;
}

DragOperationsMask DataTransfer::SourceOperation() const {
  std::optional<DragOperationsMask> op =
      ConvertEffectAllowedToDragOperationsMask(effect_allowed_);
  DCHECK(op);
  return *op;
}

ui::mojom::blink::DragOperation DataTransfer::DestinationOperation() const {
  DCHECK(DropEffectIsInitialized());
  std::optional<DragOperationsMask> op =
      ConvertEffectAllowedToDragOperationsMask(drop_effect_);
  return static_cast<ui::mojom::blink::DragOperation>(*op);
}

void DataTransfer::SetSourceEffectAllowed(const AtomicString& effect) {
  if (!ConvertEffectAllowedToDragOperationsMask(effect)) {
    return;
  }
  effect_allowed_ = effect;
  data_object_->SetSourceEffectAllowed(effect);
}

void DataTransfer::SetSourceOperation(DragOperationsMask op) {
  effect_allowed_ = ConvertDragOperationsMaskToEffectAllowed(op);
}

void DataTransfer::SetDestinationOperationFromEffectAllowed() {
  setDropEffect(ConvertEffectAllowedToDropEffect(effect_allowed_));
}

void DataTransfer::SetDestinationOperation(ui::mojom::blink::DragOperation op) {
  setDropEffect(ConvertDragOperationsMaskToEffectAllowed(
      static_cast<DragOperationsMask>(op)));
}

DataTransferItemList* DataTransfer::items() {
  // TODO(crbug.com/331320416): According to the spec, we are supposed to
  // return the same collection of items each time. We now return a wrapper
  // that always wraps the *same* set of items, so JS shouldn't be able to
  // tell, but we probably still want to fix this.
  return MakeGarbageCollected<DataTransferItemList>(this, data_object_);
}

DataObject* DataTransfer::GetDataObject() const {
  return data_object_.Get();
}

DataTransfer::DataTransfer(DataTransferType type,
                           DataTransferAccessPolicy policy,
                           DataObject* data_object)
    : policy_(policy),
      // A new drag data store starts with effectAllowed "uninitialized".
      // https://html.spec.whatwg.org/multipage/dnd.html#the-drag-data-store
      effect_allowed_(keywords::kUninitialized),
      transfer_type_(type),
      data_object_(data_object),
      data_store_item_list_changed_(true),
      files_(MakeGarbageCollected<FileList>()) {
  data_object_->AddObserver(this);
  OnItemListChanged();
}

void DataTransfer::setDragImage(ImageResourceContent* image,
                                Node* node,
                                const gfx::Point& loc) {
  if (!CanSetDragImage())
    return;

  drag_image_ = image;
  drag_loc_ = loc;
  drag_image_element_ = node;
}

void DataTransfer::Trace(Visitor* visitor) const {
  visitor->Trace(data_object_);
  visitor->Trace(drag_image_);
  visitor->Trace(drag_image_element_);
  visitor->Trace(files_);
  ScriptWrappable::Trace(visitor);
}

ScopedDataTransfer::~ScopedDataTransfer() {
  if (data_transfer_) {
    data_transfer_->SetAccessPolicy(DataTransferAccessPolicy::kNumb);
  }
}

}  // namespace blink
