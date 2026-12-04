// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/graphics/memory_managed_paint_canvas.h"

#include <utility>

#include "base/memory/ptr_util.h"
#include "cc/paint/display_item_list.h"
#include "cc/paint/paint_filter.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_op.h"
#include "cc/paint/paint_op_buffer_iterator.h"
#include "cc/paint/paint_shader.h"

namespace blink {

MemoryManagedPaintCanvas::MemoryManagedPaintCanvas(const gfx::Size& size)
    : cc::InspectableRecordPaintCanvas(size) {}

MemoryManagedPaintCanvas::MemoryManagedPaintCanvas(
    CreateChildCanvasTag,
    const MemoryManagedPaintCanvas& parent)
    : cc::InspectableRecordPaintCanvas(CreateChildCanvasTag(), parent) {}

MemoryManagedPaintCanvas::~MemoryManagedPaintCanvas() = default;

std::unique_ptr<MemoryManagedPaintCanvas>
MemoryManagedPaintCanvas::CreateChildCanvas() {
  // Using `new` to access a non-public constructor.
  auto canvas = base::WrapUnique(
      new MemoryManagedPaintCanvas(CreateChildCanvasTag(), *this));
  if (!IsDrawLinesAsPathsEnabled()) {
    canvas->DisableLineDrawingAsPaths();
  }
  return canvas;
}

cc::PaintRecord MemoryManagedPaintCanvas::ReleaseAsRecord() {
  cached_image_ids_.clear();
  image_bytes_used_ = 0;
  return cc::InspectableRecordPaintCanvas::ReleaseAsRecord();
}

void MemoryManagedPaintCanvas::drawImage(const cc::PaintImage& image,
                                         SkScalar left,
                                         SkScalar top,
                                         const SkSamplingOptions& sampling,
                                         const cc::PaintFlags* flags) {
  DCHECK(!image.IsPaintWorklet());
  cc::InspectableRecordPaintCanvas::drawImage(image, left, top, sampling,
                                              flags);
  UpdateMemoryUsage(image);
}

void MemoryManagedPaintCanvas::drawImageRect(
    const cc::PaintImage& image,
    const SkRect& src,
    const SkRect& dst,
    const SkSamplingOptions& sampling,
    const cc::PaintFlags* flags,
    SkCanvas::SrcRectConstraint constraint) {
  cc::InspectableRecordPaintCanvas::drawImageRect(image, src, dst, sampling,
                                                  flags, constraint);
  UpdateMemoryUsage(image);
}

void MemoryManagedPaintCanvas::drawPicture(cc::PaintRecord record) {
  UpdateMemoryUsage(record.buffer());
  cc::InspectableRecordPaintCanvas::drawPicture(std::move(record));
}

void MemoryManagedPaintCanvas::drawPicture(cc::PaintRecord record,
                                           bool local_ctm) {
  UpdateMemoryUsage(record.buffer());
  cc::InspectableRecordPaintCanvas::drawPicture(std::move(record), local_ctm);
}

void MemoryManagedPaintCanvas::UpdateMemoryUsage(const cc::PaintImage& image) {
  if (!image || image.IsDeferredPaintRecord() || image.FrameCount() == 0u) {
    return;
  }
  const cc::PaintImage::ContentId content_id = image.GetContentIdForFrame(0u);
  if (content_id == cc::PaintImage::kInvalidContentId ||
      !cached_image_ids_.insert(content_id).is_new_entry) {
    return;
  }
  image_bytes_used_ += image.GetSkImageInfo().computeMinByteSize();
}

void MemoryManagedPaintCanvas::UpdateMemoryUsage(
    const cc::PaintShader* shader) {
  if (!shader) {
    return;
  }
  static_assert(static_cast<int>(cc::PaintShader::Type::kShaderCount) == 9,
                "Update UpdateMemoryUsage for new PaintShader::Type.");
  if (shader->shader_type() == cc::PaintShader::Type::kImage) {
    UpdateMemoryUsage(shader->paint_image());
  } else if (shader->shader_type() == cc::PaintShader::Type::kPaintRecord &&
             shader->paint_record()) {
    UpdateMemoryUsage(shader->paint_record()->buffer());
  }
}

void MemoryManagedPaintCanvas::UpdateMemoryUsage(
    const cc::PaintFilter* filter) {
  if (!filter) {
    return;
  }
  static_assert(static_cast<int>(cc::PaintFilter::Type::kMaxValue) == 22,
                "Update UpdateMemoryUsage for new PaintFilter::Type.");
  switch (filter->type()) {
    case cc::PaintFilter::Type::kImage:
      UpdateMemoryUsage(
          static_cast<const cc::ImagePaintFilter&>(*filter).image());
      break;
    case cc::PaintFilter::Type::kPaintRecord:
      UpdateMemoryUsage(
          static_cast<const cc::RecordPaintFilter&>(*filter).record().buffer());
      break;
    case cc::PaintFilter::Type::kShader:
      UpdateMemoryUsage(
          &static_cast<const cc::ShaderPaintFilter&>(*filter).shader());
      break;
    case cc::PaintFilter::Type::kCompose: {
      const auto& f = static_cast<const cc::ComposePaintFilter&>(*filter);
      UpdateMemoryUsage(f.outer().get());
      UpdateMemoryUsage(f.inner().get());
      break;
    }
    case cc::PaintFilter::Type::kXfermode: {
      const auto& f = static_cast<const cc::XfermodePaintFilter&>(*filter);
      UpdateMemoryUsage(f.background().get());
      UpdateMemoryUsage(f.foreground().get());
      break;
    }
    case cc::PaintFilter::Type::kArithmetic: {
      const auto& f = static_cast<const cc::ArithmeticPaintFilter&>(*filter);
      UpdateMemoryUsage(f.background().get());
      UpdateMemoryUsage(f.foreground().get());
      break;
    }
    case cc::PaintFilter::Type::kDisplacementMapEffect: {
      const auto& f =
          static_cast<const cc::DisplacementMapEffectPaintFilter&>(*filter);
      UpdateMemoryUsage(f.displacement().get());
      UpdateMemoryUsage(f.color().get());
      break;
    }
    case cc::PaintFilter::Type::kMerge: {
      const auto& f = static_cast<const cc::MergePaintFilter&>(*filter);
      for (size_t i = 0; i < f.input_count(); ++i) {
        UpdateMemoryUsage(f.input_at(i));
      }
      break;
    }
    case cc::PaintFilter::Type::kTurbulence:
    case cc::PaintFilter::Type::kNullFilter:
      break;
    default:
      // All remaining PaintFilter::Types inherit from OneInputPaintFilter.
      UpdateMemoryUsage(
          static_cast<const cc::OneInputPaintFilter&>(*filter).input().get());
      break;
  }
}

void MemoryManagedPaintCanvas::UpdateMemoryUsage(
    const cc::PaintOpBuffer& buffer) {
  static_assert(cc::PaintOp::kNumOpTypes == 37,
                "Update UpdateMemoryUsage for new PaintOpType.");
  for (const cc::PaintOp& op : buffer) {
    if (op.IsPaintOpWithFlags()) {
      const cc::PaintFlags& flags =
          static_cast<const cc::PaintOpWithFlags&>(op).flags;
      UpdateMemoryUsage(flags.getShader());
      UpdateMemoryUsage(flags.getImageFilter().get());
    }

    switch (op.GetType()) {
      case cc::PaintOpType::kDrawImage:
        UpdateMemoryUsage(static_cast<const cc::DrawImageOp&>(op).image);
        break;
      case cc::PaintOpType::kDrawImageRect:
        UpdateMemoryUsage(static_cast<const cc::DrawImageRectOp&>(op).image);
        break;
      case cc::PaintOpType::kDrawRecord:
        UpdateMemoryUsage(
            static_cast<const cc::DrawRecordOp&>(op).record.buffer());
        break;
      case cc::PaintOpType::kDrawScrollingContents: {
        const auto& scrolling_op =
            static_cast<const cc::DrawScrollingContentsOp&>(op);
        if (scrolling_op.display_item_list) {
          UpdateMemoryUsage(scrolling_op.display_item_list->paint_op_buffer());
        }
        break;
      }
      case cc::PaintOpType::kSaveLayerFilters: {
        const auto& filters_op = static_cast<const cc::SaveLayerFiltersOp&>(op);
        for (const auto& filter : filters_op.filters) {
          UpdateMemoryUsage(filter.get());
        }
        UpdateMemoryUsage(filters_op.backdrop_filter.get());
        break;
      }
      default:
        // Other ops cannot contain images beyond PaintFlags (handled above),
        // except DrawSkottieOp which Blink does not emit.
        DCHECK_NE(op.GetType(), cc::PaintOpType::kDrawSkottie);
        break;
    }
  }
}

bool MemoryManagedPaintCanvas::IsCachingImage(
    const cc::PaintImage::ContentId content_id) const {
  return cached_image_ids_.Contains(content_id);
}

}  // namespace blink
