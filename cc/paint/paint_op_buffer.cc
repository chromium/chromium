// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "cc/paint/paint_op_buffer.h"

#include <algorithm>
#include <bit>
#include <limits>
#include <utility>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/memory/safety_checks.h"
#include "base/notreached.h"
#include "base/types/optional_util.h"
#include "cc/paint/display_item_list.h"
#include "cc/paint/image_provider.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_image_builder.h"
#include "cc/paint/paint_op.h"
#include "cc/paint/paint_op_buffer_iterator.h"
#include "cc/paint/paint_op_reader.h"
#include "cc/paint/paint_op_writer.h"
#include "cc/paint/paint_record.h"
#include "cc/paint/raster_inducing_values.h"
#include "cc/paint/scoped_raster_flags.h"
#include "cc/paint/skottie_serialization_history.h"
#include "third_party/abseil-cpp/absl/container/inlined_vector.h"
#include "third_party/skia/include/core/SkTextBlob.h"
#include "third_party/skia/include/gpu/ganesh/GrRecordingContext.h"
#include "third_party/skia/include/gpu/graphite/Recorder.h"
#include "third_party/skia/include/private/chromium/Slug.h"

namespace cc {

PlaybackCallbacks::PlaybackCallbacks() = default;
PlaybackCallbacks::~PlaybackCallbacks() = default;
PlaybackCallbacks::PlaybackCallbacks(const PlaybackCallbacks&) = default;
PlaybackCallbacks& PlaybackCallbacks::operator=(const PlaybackCallbacks&) =
    default;

PlaybackParams::PlaybackParams(ImageProvider* image_provider,
                               const SkM44& original_ctm,
                               const PlaybackCallbacks& callbacks)
    : image_provider(image_provider),
      original_ctm(original_ctm),
      callbacks(callbacks) {}

PlaybackParams::PlaybackParams(const PlaybackParams&) = default;
PlaybackParams& PlaybackParams::operator=(const PlaybackParams&) = default;
PlaybackParams::~PlaybackParams() = default;

PaintOpBuffer::SerializeOptions::SerializeOptions(
    ImageProvider* image_provider,
    TransferCacheSerializeHelper* transfer_cache,
    ClientPaintCache* paint_cache,
    SkStrikeServer* strike_server,
    sk_sp<SkColorSpace> color_space,
    SkottieSerializationHistory* skottie_serialization_history,
    bool can_use_lcd_text,
    bool context_supports_distance_field_text,
    int max_texture_size,
    const RasterInducingValues* raster_inducing_values)
    : image_provider(image_provider),
      transfer_cache(transfer_cache),
      paint_cache(paint_cache),
      strike_server(strike_server),
      color_space(std::move(color_space)),
      skottie_serialization_history(skottie_serialization_history),
      can_use_lcd_text(can_use_lcd_text),
      context_supports_distance_field_text(
          context_supports_distance_field_text),
      max_texture_size(max_texture_size),
      raster_inducing_values(raster_inducing_values) {}

PaintOpBuffer::SerializeOptions::SerializeOptions() = default;
PaintOpBuffer::SerializeOptions::SerializeOptions(const SerializeOptions&) =
    default;
PaintOpBuffer::SerializeOptions& PaintOpBuffer::SerializeOptions::operator=(
    const SerializeOptions&) = default;
PaintOpBuffer::SerializeOptions::~SerializeOptions() = default;

PaintOpBuffer::PaintOpBuffer() = default;

PaintOpBuffer::PaintOpBuffer(PaintOpBuffer&& other) {
  *this = std::move(other);
}

PaintRecord PaintOpBuffer::DeepCopyAsRecord(
    bool strip_read_back_disallowed_ops) const {
  // TODO(paint-dev): This was added at a time when DrawTextBlobOp was racy, but
  // it's not any more, so is this method still necessary, or can we safely
  // share PaintOpBuffers across threads?
  if (is_read_back_disallowed_ && strip_read_back_disallowed_ops) {
    return PaintRecord();
  }
  auto result = sk_make_sp<PaintOpBuffer>();
  result->Append(*this, /*replacements=*/nullptr,
                 strip_read_back_disallowed_ops);
  if (is_read_back_disallowed_) {
    result->set_is_read_back_disallowed();
  }
  result->ShrinkToFit();
  DCHECK(!strip_read_back_disallowed_ops ||
         !result->has_read_back_disallowed_content());
  return PaintRecord(std::move(result));
}

PaintRecord PaintOpBuffer::ReplaceCustomData(
    const base::flat_map<uint32_t, PaintRecord>& replacements,
    bool strip_read_back_disallowed_ops) const {
  if (replacements.empty()) {
    return DeepCopyAsRecord(strip_read_back_disallowed_ops);
  }
  if (is_read_back_disallowed_ && strip_read_back_disallowed_ops) {
    return PaintRecord();
  }
  auto result = sk_make_sp<PaintOpBuffer>();
  result->Append(*this, &replacements, strip_read_back_disallowed_ops);
  if (is_read_back_disallowed_) {
    result->set_is_read_back_disallowed();
  }
  // Replacing `CustomDataOp` with a larger `DrawRecordOp` can grow `result`
  // geometrically, and stripping ops can leave unused capacity.
  result->ShrinkToFit();
  DCHECK(!strip_read_back_disallowed_ops ||
         !result->has_read_back_disallowed_content());
  return PaintRecord(std::move(result));
}

void PaintOpBuffer::Append(const PaintOpBuffer& other,
                           bool strip_read_back_disallowed_ops) {
  if (!strip_read_back_disallowed_ops) {
    CHECK(!other.is_read_back_disallowed_);
  } else if (other.is_read_back_disallowed_) {
    return;
  }
  const bool had_disallowed = has_read_back_disallowed_content_;
  Append(other, /*replacements=*/nullptr, strip_read_back_disallowed_ops);
  DCHECK(!strip_read_back_disallowed_ops || had_disallowed ||
         !has_read_back_disallowed_content_);
}

PaintOpBuffer& PaintOpBuffer::operator+=(const PaintOpBuffer& other) {
  Append(other, /*strip_read_back_disallowed_ops=*/false);
  return *this;
}

namespace {

bool ContainsCustomDataToReplace(
    const PaintOpBuffer& buffer,
    const base::flat_map<uint32_t, PaintRecord>& replacements) {
  for (const PaintOp& op : buffer) {
    if (op.GetType() == PaintOpType::kCustomData) {
      if (replacements.contains(static_cast<const CustomDataOp&>(op).id)) {
        return true;
      }
    } else if (op.GetType() == PaintOpType::kDrawRecord) {
      if (ContainsCustomDataToReplace(
              static_cast<const DrawRecordOp&>(op).record.buffer(),
              replacements)) {
        return true;
      }
    } else if (op.GetType() == PaintOpType::kDrawScrollingContents) {
      if (ContainsCustomDataToReplace(
              static_cast<const DrawScrollingContentsOp&>(op)
                  .display_item_list->paint_op_buffer(),
              replacements)) {
        return true;
      }
    }
  }
  return false;
}

}  // namespace

void PaintOpBuffer::Append(
    const PaintOpBuffer& other,
    const base::flat_map<uint32_t, PaintRecord>* replacements,
    bool strip_read_back_disallowed_ops) {
  CHECK_NE(this, &other);
  DCHECK(!other.is_read_back_disallowed_ ||
         (empty() && !strip_read_back_disallowed_ops));
  if (other.used_) {
    // Note: If `replacements` is provided, replacing CustomDataOp with
    // DrawRecordOp may exceed this initial reservation. `push()` will
    // reallocate if needed.
    ReallocBuffer(used_ + other.used_);
  }
  const bool check_disallowed_ops =
      strip_read_back_disallowed_ops && other.has_read_back_disallowed_content_;
  // Tracks save-stack depth inside an omitted SaveLayer[Filters]Op so its
  // matching RestoreOp (and any nested Save..Restore pairs) is also skipped
  // without unbalancing the outer save stack.
  size_t omitted_save_layer_depth = 0;
  for (const PaintOp& op : other) {
    if (omitted_save_layer_depth > 0) {
      switch (op.GetType()) {
        case PaintOpType::kSave:
        case PaintOpType::kSaveLayer:
        case PaintOpType::kSaveLayerAlpha:
        case PaintOpType::kSaveLayerFilters:
          ++omitted_save_layer_depth;
          break;
        case PaintOpType::kRestore:
          --omitted_save_layer_depth;
          break;
        default:
          break;
      }
      continue;
    }
    if (check_disallowed_ops && op.GetType() != PaintOpType::kDrawRecord &&
        op.GetType() != PaintOpType::kDrawScrollingContents &&
        PaintOp::OpHasReadBackDisallowedContent(op)) {
      if (op.GetType() == PaintOpType::kSaveLayer ||
          op.GetType() == PaintOpType::kSaveLayerFilters) {
        omitted_save_layer_depth = 1;
      }
      continue;
    }
    switch (op.GetType()) {
      case PaintOpType::kAnnotate: {
        const auto& o = static_cast<const AnnotateOp&>(op);
        push<AnnotateOp>(o.annotation_type, o.rect, o.data);
      } break;
      case PaintOpType::kClipPath: {
        const auto& o = static_cast<const ClipPathOp&>(op);
        push<ClipPathOp>(o.path, o.op, o.antialias, o.use_cache);
      } break;
      case PaintOpType::kClipRect: {
        const auto& o = static_cast<const ClipRectOp&>(op);
        push<ClipRectOp>(o.rect, o.op, o.antialias);
      } break;
      case PaintOpType::kClipRRect: {
        const auto& o = static_cast<const ClipRRectOp&>(op);
        push<ClipRRectOp>(o.rrect, o.op, o.antialias);
      } break;
      case PaintOpType::kConcat: {
        const auto& o = static_cast<const ConcatOp&>(op);
        push<ConcatOp>(o.matrix);
      } break;
      case PaintOpType::kCustomData: {
        const auto& o = static_cast<const CustomDataOp&>(op);
        if (replacements) {
          auto it = replacements->find(o.id);
          if (it != replacements->end()) {
            if (strip_read_back_disallowed_ops &&
                it->second.has_read_back_disallowed_content()) {
              PaintRecord filtered = it->second.buffer().DeepCopyAsRecord(
                  /*strip_read_back_disallowed_ops=*/true);
              if (!filtered.empty()) {
                push<DrawRecordOp>(std::move(filtered));
              }
            } else if (!it->second.empty()) {
              push<DrawRecordOp>(it->second);
            }
            break;
          }
        }
        push<CustomDataOp>(o.id);
      } break;
      case PaintOpType::kDrawArc: {
        const auto& o = static_cast<const DrawArcOp&>(op);
        push<DrawArcOp>(o.oval, o.start_angle_degrees, o.sweep_angle_degrees,
                        o.flags);
      } break;
      case PaintOpType::kDrawArcLite: {
        const auto& o = static_cast<const DrawArcLiteOp&>(op);
        push<DrawArcLiteOp>(o.oval, o.start_angle_degrees,
                            o.sweep_angle_degrees, o.core_paint_flags);
      } break;
      case PaintOpType::kDrawColor: {
        const auto& o = static_cast<const DrawColorOp&>(op);
        push<DrawColorOp>(o.color, o.mode);
      } break;
      case PaintOpType::kDrawDRRect: {
        const auto& o = static_cast<const DrawDRRectOp&>(op);
        push<DrawDRRectOp>(o.outer, o.inner, o.flags);
      } break;
      case PaintOpType::kDrawImage: {
        const auto& o = static_cast<const DrawImageOp&>(op);
        push<DrawImageOp>(o.image, o.left, o.top, o.sampling, &o.flags);
      } break;
      case PaintOpType::kDrawImageRect: {
        const auto& o = static_cast<const DrawImageRectOp&>(op);
        push<DrawImageRectOp>(o.image, o.src, o.dst, o.sampling, &o.flags,
                              o.constraint);
      } break;
      case PaintOpType::kDrawIRect: {
        const auto& o = static_cast<const DrawIRectOp&>(op);
        push<DrawIRectOp>(o.rect, o.flags);
      } break;
      case PaintOpType::kDrawLine: {
        const auto& o = static_cast<const DrawLineOp&>(op);
        push<DrawLineOp>(o.x0, o.y0, o.x1, o.y1, o.flags);
      } break;
      case PaintOpType::kDrawLineLite: {
        const auto& o = static_cast<const DrawLineLiteOp&>(op);
        push<DrawLineLiteOp>(o.x0, o.y0, o.x1, o.y1, o.core_paint_flags);
      } break;
      case PaintOpType::kDrawOval: {
        const auto& o = static_cast<const DrawOvalOp&>(op);
        push<DrawOvalOp>(o.oval, o.flags);
      } break;
      case PaintOpType::kDrawPath: {
        const auto& o = static_cast<const DrawPathOp&>(op);
        push<DrawPathOp>(o.path, o.flags, o.use_cache);
      } break;
      case PaintOpType::kDrawRecord: {
        const auto& o = static_cast<const DrawRecordOp&>(op);
        PaintRecord record =
            replacements ? o.record.ReplaceCustomData(
                               *replacements, strip_read_back_disallowed_ops)
                         : o.record.buffer().DeepCopyAsRecord(
                               strip_read_back_disallowed_ops);
        if (!record.empty()) {
          push<DrawRecordOp>(std::move(record), o.local_ctm);
        }
      } break;
      case PaintOpType::kDrawRect: {
        const auto& o = static_cast<const DrawRectOp&>(op);
        push<DrawRectOp>(o.rect, o.flags);
      } break;
      case PaintOpType::kDrawRRect: {
        const auto& o = static_cast<const DrawRRectOp&>(op);
        push<DrawRRectOp>(o.rrect, o.flags);
      } break;
      case PaintOpType::kDrawScrollingContents: {
        const auto& o = static_cast<const DrawScrollingContentsOp&>(op);
        const bool replace_custom_data =
            replacements &&
            ContainsCustomDataToReplace(o.display_item_list->paint_op_buffer(),
                                        *replacements);
        const bool strip_scrolling_ops =
            check_disallowed_ops &&
            o.HasReadBackDisallowedContentIgnoringFlags();
        if (replace_custom_data || strip_scrolling_ops) {
          PaintRecord subrecord =
              replace_custom_data
                  ? o.display_item_list->paint_op_buffer().ReplaceCustomData(
                        *replacements, strip_read_back_disallowed_ops)
                  : o.display_item_list->paint_op_buffer().DeepCopyAsRecord(
                        strip_read_back_disallowed_ops);
          if (subrecord.empty()) {
            break;
          }
          auto new_list = base::MakeRefCounted<DisplayItemList>();
          new_list->StartPaint();
          new_list->push<DrawRecordOp>(std::move(subrecord));
          constexpr gfx::Rect kInfiniteBounds(
              std::numeric_limits<int>::min() / 2,
              std::numeric_limits<int>::min() / 2,
              std::numeric_limits<int>::max(), std::numeric_limits<int>::max());
          new_list->EndPaintOfUnpaired(
              o.display_item_list->bounds().value_or(kInfiniteBounds));
          new_list->Finalize();
          push<DrawScrollingContentsOp>(o.scroll_element_id,
                                        std::move(new_list));
          break;
        }
        push<DrawScrollingContentsOp>(o.scroll_element_id, o.display_item_list);
      } break;
      case PaintOpType::kDrawSkottie: {
        const auto& o = static_cast<const DrawSkottieOp&>(op);
        push<DrawSkottieOp>(o.skottie, o.dst, o.t, o.images, o.color_map,
                            o.text_map);
      } break;
      case PaintOpType::kDrawSlug: {
        const auto& o = static_cast<const DrawSlugOp&>(op);
        push<DrawSlugOp>(o.slug, o.flags);
      } break;
      case PaintOpType::kDrawTextBlob: {
        const auto& o = static_cast<const DrawTextBlobOp&>(op);
        push<DrawTextBlobOp>(o.blob, o.x, o.y, o.node_id, o.flags);
      } break;
      case PaintOpType::kDrawTextSlugs: {
        NOTREACHED();
      }
      case PaintOpType::kDrawVertices: {
        const auto& o = static_cast<const DrawVerticesOp&>(op);
        push<DrawVerticesOp>(o.vertices, o.uvs, o.indices, o.flags);
      } break;
      case PaintOpType::kNoop: {
        push<NoopOp>();
      } break;
      case PaintOpType::kRestore: {
        push<RestoreOp>();
      } break;
      case PaintOpType::kRotate: {
        const auto& o = static_cast<const RotateOp&>(op);
        push<RotateOp>(o.degrees);
      } break;
      case PaintOpType::kSave: {
        push<SaveOp>();
      } break;
      case PaintOpType::kSaveLayer: {
        const auto& o = static_cast<const SaveLayerOp&>(op);
        push<SaveLayerOp>(o.bounds, o.flags);
      } break;
      case PaintOpType::kSaveLayerAlpha: {
        const auto& o = static_cast<const SaveLayerAlphaOp&>(op);
        push<SaveLayerAlphaOp>(o.bounds, o.alpha);
      } break;
      case PaintOpType::kSaveLayerFilters: {
        const auto& o = static_cast<const SaveLayerFiltersOp&>(op);
        auto f = o.filters;
        auto bf = o.backdrop_filter;
        push<SaveLayerFiltersOp>(o.bounds, std::move(f), std::move(bf),
                                 o.flags);
      } break;
      case PaintOpType::kScale: {
        const auto& o = static_cast<const ScaleOp&>(op);
        push<ScaleOp>(o.sx, o.sy);
      } break;
      case PaintOpType::kSetMatrix: {
        const auto& o = static_cast<const SetMatrixOp&>(op);
        push<SetMatrixOp>(o.matrix);
      } break;
      case PaintOpType::kSetNodeId: {
        const auto& o = static_cast<const SetNodeIdOp&>(op);
        push<SetNodeIdOp>(o.node_id);
      } break;
      case PaintOpType::kTranslate: {
        const auto& o = static_cast<const TranslateOp&>(op);
        push<TranslateOp>(o.dx, o.dy);
      } break;
    }
  }
}

PaintOpBuffer::~PaintOpBuffer() {
  // Frees immutable serialized `PaintOp` value/Skia buffers and internal
  // `AlignedAlloc` backing bytes with no JS/DOM callbacks or escaping
  // untrusted pointers. Excluding paint teardown avoids quarantine churn on
  // the backing buffer and allows immediate `ThreadCache` reuse of
  // `SkTextBlob` and `SkPathData` allocations.
  base::ScopedSafetyChecksExclusion excluded;
  DestroyOps();
  // Explicitly free `data_` before `excluded` goes out of scope, since member
  // destructors run after the destructor body exits.
  data_ = BufferData();
}

PaintOpBuffer& PaintOpBuffer::operator=(PaintOpBuffer&& other) {
  data_ = std::move(other.data_);
  DCHECK(other.data_.empty());
  used_ = other.used_;
  op_count_ = other.op_count_;
  num_slow_paths_up_to_min_for_MSAA_ = other.num_slow_paths_up_to_min_for_MSAA_;
  subrecord_bytes_used_ = other.subrecord_bytes_used_;
  subrecord_op_count_ = other.subrecord_op_count_;
  has_non_aa_paint_ = other.has_non_aa_paint_;
  has_draw_ops_ = other.has_draw_ops_;
  has_draw_text_ops_ = other.has_draw_text_ops_;
  has_save_layer_alpha_ops_ = other.has_save_layer_alpha_ops_;
  has_effects_preventing_lcd_text_for_save_layer_alpha_ =
      other.has_effects_preventing_lcd_text_for_save_layer_alpha_;
  has_discardable_images_ = other.has_discardable_images_;
  is_read_back_disallowed_ = other.is_read_back_disallowed_;
  has_read_back_disallowed_content_ = other.has_read_back_disallowed_content_;
  has_deferred_property_keys_ = other.has_deferred_property_keys_;
  content_color_volume_ = other.content_color_volume_;

  // Make sure the other pob can destruct safely or is ready for reuse.
  other.ResetRetainingBuffer();
  return *this;
}

void PaintOpBuffer::DestroyOps() {
  if (!data_.empty()) {
    for (size_t offset = 0; offset < used_;) {
      auto* op = reinterpret_cast<PaintOp*>(&data_[offset]);
      offset += op->AlignedSize();
      op->DestroyThis();
    }
  }
}

void PaintOpBuffer::Reset() {
  DCHECK(is_mutable());
  {
    // Frees immutable serialized `PaintOp` value/Skia buffers with no JS/DOM
    // callbacks or escaping untrusted pointers, allowing immediate
    // `ThreadCache` reuse of `SkTextBlob` and `SkPathData` allocations during
    // paint teardown.
    base::ScopedSafetyChecksExclusion excluded;
    DestroyOps();
  }
  // Leave data_ allocated, reserved_ unchanged. ShrinkToFit() will take care
  // of that if called.
  ResetRetainingBuffer();
}

void PaintOpBuffer::ResetRetainingBuffer() {
  DCHECK(is_mutable());
  used_ = 0;
  op_count_ = 0;
  num_slow_paths_up_to_min_for_MSAA_ = 0;
  has_non_aa_paint_ = false;
  subrecord_bytes_used_ = 0;
  subrecord_op_count_ = 0;
  has_draw_ops_ = false;
  has_draw_text_ops_ = false;
  has_save_layer_alpha_ops_ = false;
  has_effects_preventing_lcd_text_for_save_layer_alpha_ = false;
  has_discardable_images_ = false;
  is_read_back_disallowed_ = false;
  has_read_back_disallowed_content_ = false;
  has_deferred_property_keys_ = false;
  content_color_volume_ = gfx::ContentColorVolume();
}

void PaintOpBuffer::Playback(SkCanvas* canvas) const {
  PlaybackParams params(nullptr);
  params.raster_inducing_values = &RasterInducingValues::Empty();
  Playback(canvas, params, /*local_ctm=*/true, /*offsets=*/nullptr);
}

void PaintOpBuffer::Playback(SkCanvas* canvas,
                             const PlaybackParams& params,
                             bool local_ctm) const {
  Playback(canvas, params, local_ctm, /*offsets=*/nullptr);
}

PaintRecord PaintOpBuffer::ReleaseAsRecord() {
  DCHECK(is_mutable());
  auto result = sk_make_sp<PaintOpBuffer>(std::move(*this));
  if (BufferData old_data = result->ReallocIfNeededToFit(); !old_data.empty()) {
    // Reuse the original buffer for future recording.
    data_ = std::move(old_data);
  }
  return PaintRecord(std::move(result));
}

namespace {

// Keeps image decodes from SaveLayerOp/SaveLayerFiltersOp alive until the
// matching layer is restored, since SkCanvas evaluates layer filters and
// shaders during restore() rather than saveLayer().
class ScopedSaveLayerDecodes {
  STACK_ALLOCATED();

 public:
  explicit ScopedSaveLayerDecodes(SkCanvas* canvas) : canvas_(canvas) {}
  ScopedSaveLayerDecodes(const ScopedSaveLayerDecodes&) = delete;
  ScopedSaveLayerDecodes& operator=(const ScopedSaveLayerDecodes&) = delete;

  ~ScopedSaveLayerDecodes() {
    PopRestored();
    if (!entries_.empty()) {
      // Restore any remaining stashed layers before unlocking their decodes,
      // even if unbalanced RestoreOps lowered the save count below the
      // caller's SkAutoCanvasRestore.
      canvas_->restoreToCount(entries_.front().save_count - 1);
    }
  }

  void Push(int save_count_before,
            int save_count_after,
            absl::InlinedVector<ImageProvider::ScopedResult, 1> decodes) {
    PopRestored(save_count_before);
    DCHECK_GT(save_count_after, save_count_before);
    DCHECK(!decodes.empty());
    DCHECK(entries_.empty() || entries_.back().save_count < save_count_after);
    entries_.push_back({save_count_after, std::move(decodes)});
  }

  void PopRestored() {
    if (!entries_.empty()) {
      PopRestored(canvas_->getSaveCount());
    }
  }

 private:
  struct Entry {
    int save_count = 0;
    absl::InlinedVector<ImageProvider::ScopedResult, 1> decodes;
  };

  void PopRestored(int save_count) {
    while (!entries_.empty() && entries_.back().save_count > save_count) {
      entries_.pop_back();
    }
  }

  SkCanvas* const canvas_;
  std::vector<Entry> entries_;
};

}  // namespace

void PaintOpBuffer::Playback(SkCanvas* canvas,
                             const PlaybackParams& params,
                             bool local_ctm,
                             const std::vector<size_t>* offsets) const {
  if (!op_count_)
    return;
  if (offsets && offsets->empty())
    return;

  // Declared before `save_restore` so `save_restore` restores pending saves
  // above entry count first while stashed decodes are still alive.
  ScopedSaveLayerDecodes save_layer_decodes(canvas);

  // Make sure the there are no pending saves after we are done. Add a save if
  // this `PaintOpBuffer` isn't meant to impact the global CTM (to prevent
  // PaintOps from having side effects back into the canvas)
  SkAutoCanvasRestore save_restore(canvas, /*doSave=*/local_ctm);

  bool save_layer_alpha_should_preserve_lcd_text =
      (!params.save_layer_alpha_should_preserve_lcd_text.has_value() ||
       *params.save_layer_alpha_should_preserve_lcd_text) &&
      has_draw_text_ops_ &&
      !has_effects_preventing_lcd_text_for_save_layer_alpha_;
  if (save_layer_alpha_should_preserve_lcd_text) {
    // Check if the canvas supports LCD text.
    SkSurfaceProps props;
    canvas->getProps(&props);
    if (props.pixelGeometry() == kUnknown_SkPixelGeometry)
      save_layer_alpha_should_preserve_lcd_text = false;
  }

  // TODO(enne): a PaintRecord that contains a SetMatrix assumes that the
  // SetMatrix is local to that PaintRecord itself.  Said differently, if you
  // translate(x, y), then draw a paint record with a SetMatrix(identity),
  // the translation should be preserved instead of clobbering the top level
  // transform.  This could probably be done more efficiently.
  PlaybackParams new_params = params;
  if (local_ctm) {
    new_params.original_ctm = canvas->getLocalToDevice();
  }
  new_params.save_layer_alpha_should_preserve_lcd_text =
      save_layer_alpha_should_preserve_lcd_text;
  for (PlaybackFoldingIterator iter(*this, offsets); iter; ++iter) {
    const PaintOp* op = iter.get();
    if (params.callbacks.convert_op_callback) {
      op = params.callbacks.convert_op_callback.Run(*op);
      if (!op)
        continue;
    }

    // This is an optimization to replicate the behaviour in SkCanvas
    // which rejects ops that draw outside the current clip. In the
    // general case we defer this to the SkCanvas but if we will be
    // using an ImageProvider for pre-decoding images, we can save
    // performing an expensive decode that will never be rasterized.
    const bool skip_op = new_params.image_provider &&
                         PaintOp::OpHasDiscardableImages(*op) &&
                         PaintOp::QuickRejectDraw(*op, canvas);
    if (skip_op)
      continue;

    if (op->IsPaintOpWithFlags()) {
      int max_texture_size;
      if (auto* context = canvas->recordingContext()) {
        max_texture_size = context->maxTextureSize();
      } else if (auto* recorder = canvas->recorder()) {
        max_texture_size = recorder->maxTextureSize();
      } else {
        // This can happen in tests.
        max_texture_size = 0;
      }

      const auto& flags_op = static_cast<const PaintOpWithFlags&>(*op);
      ScopedRasterFlags scoped_flags(
          &flags_op.flags, new_params.image_provider, canvas->getTotalMatrix(),
          max_texture_size, iter.alpha(), new_params.raster_inducing_values);
      if (const auto* raster_flags = scoped_flags.flags()) {
        const bool track_save_layer =
            !op->IsDrawOp() && scoped_flags.HasDecodedImages();
        const int save_count_before =
            track_save_layer ? canvas->getSaveCount() : 0;
        flags_op.RasterWithFlags(canvas, raster_flags, new_params);
        if (track_save_layer) {
          const int save_count_after = canvas->getSaveCount();
          if (save_count_after > save_count_before) {
            save_layer_decodes.Push(save_count_before, save_count_after,
                                    scoped_flags.ReleaseDecodedImages());
          }
        }
      }
    } else {
      DCHECK_EQ(iter.alpha(), 1.0f);
      op->Raster(canvas, new_params);
    }

    save_layer_decodes.PopRestored();

    if (!new_params.callbacks.did_draw_op_callback.is_null()) {
      new_params.callbacks.did_draw_op_callback.Run();
    }
  }
}

bool PaintOpBuffer::Deserialize(base::span<const volatile uint8_t> input,
                                const PaintOp::DeserializeOptions& options) {
  while (!input.empty()) {
    size_t read_bytes = 0;
    if (!PaintOp::DeserializeIntoPaintOpBuffer(input, this, &read_bytes,
                                               options)) {
      return false;
    }
    DCHECK_GT(read_bytes, 0u);
    input = input.subspan(read_bytes);
  }

  DCHECK_GT(size(), 0u);
  return true;
}

// static
sk_sp<PaintOpBuffer> PaintOpBuffer::MakeFromMemory(
    base::span<const volatile uint8_t> input,
    const PaintOp::DeserializeOptions& options) {
  auto buffer = sk_make_sp<PaintOpBuffer>();
  if (input.empty()) {
    return buffer;
  }
  if (!buffer->Deserialize(input, options)) {
    return nullptr;
  }
  return buffer;
}

// static
SkRect PaintOpBuffer::GetFixedScaleBounds(const SkMatrix& ctm,
                                          const SkRect& bounds,
                                          int max_texture_size) {
  SkSize scale;
  if (!ctm.decomposeScale(&scale)) {
    // Decomposition failed, use an approximation.
    scale.set(SkScalarSqrt(ctm.getScaleX() * ctm.getScaleX() +
                           ctm.getSkewX() * ctm.getSkewX()),
              SkScalarSqrt(ctm.getScaleY() * ctm.getScaleY() +
                           ctm.getSkewY() * ctm.getSkewY()));
  }

  SkScalar raster_width = bounds.width() * scale.width();
  SkScalar raster_height = bounds.height() * scale.height();
  SkScalar tile_area = raster_width * raster_height;
  // Clamp the tile area to about 4M pixels, and per-dimension max texture size
  // if it's provided.
  static const SkScalar kMaxTileArea = 2048 * 2048;
  SkScalar down_scale = 1.f;
  if (tile_area > kMaxTileArea) {
    down_scale = SkScalarSqrt(kMaxTileArea / tile_area);
  }
  if (max_texture_size > 0) {
    // This only updates down_scale if the tile is larger than the texture size
    // after ensuring its area is less than kMaxTileArea
    down_scale = std::min(
        down_scale, max_texture_size / std::max(raster_width, raster_height));
  }

  if (down_scale < 1.f) {
    scale.set(down_scale * scale.width(), down_scale * scale.height());
  }
  return SkRect::MakeXYWH(
      bounds.fLeft * scale.width(), bounds.fTop * scale.height(),
      SkScalarCeilToInt(SkScalarAbs(scale.width() * bounds.width())),
      SkScalarCeilToInt(SkScalarAbs(scale.height() * bounds.height())));
}

PaintOpBuffer::BufferData PaintOpBuffer::ReallocBuffer(size_t new_size) {
  DCHECK_GE(new_size, used_);
  DCHECK(is_mutable());

  // SAFETY: base::AlignedAlloc allocates at least `size` bytes.
  auto new_data = UNSAFE_BUFFERS(
      base::HeapArray<uint8_t, base::AlignedFreeDeleter>::FromOwningPointer(
          static_cast<uint8_t*>(base::AlignedAlloc(new_size, kPaintOpAlign)),
          new_size));

  if (!data_.empty()) {
    new_data.copy_prefix_from(data_.first(used_));
  }
  BufferData old_data = std::move(data_);
  data_ = std::move(new_data);
  return old_data;
}

base::span<uint8_t> PaintOpBuffer::AllocatePaintOpSlowPath(
    uint16_t aligned_size) {
  DCHECK(is_mutable());

  size_t required_size = used_ + aligned_size;
  DCHECK_GT(required_size, data_.size()) << "Should not have hit the slow path";
  // Start size at kInitialBufferSize and then double.
  // ShrinkToFit() can make this smaller afterwards.
  size_t new_size = data_.empty() ? kInitialBufferSize : data_.size();
  while (required_size > new_size) {
    new_size *= 2;
  }
  {
    // Frees the superseded internal `AlignedAlloc` backing buffer during
    // geometric growth, with no JS/DOM callbacks or escaping untrusted
    // pointers, avoiding quarantine churn on transient intermediate buffers.
    base::ScopedSafetyChecksExclusion excluded;
    ReallocBuffer(new_size);
  }
  DCHECK_LE(required_size, data_.size());

  return AllocatePaintOp(aligned_size);
}

void PaintOpBuffer::ShrinkToFit() {
  // Frees excess internal `AlignedAlloc` backing bytes during buffer
  // compaction, with no JS/DOM callbacks or escaping untrusted pointers,
  // avoiding quarantine churn on the old backing buffer.
  base::ScopedSafetyChecksExclusion excluded;
  ReallocIfNeededToFit();
}

void PaintOpBuffer::ReleaseExcessCapacity() {
  // Stay on the sizes AllocatePaintOpSlowPath() grows through.
  size_t new_size = std::max<size_t>(kInitialBufferSize, std::bit_ceil(used_));
  if (new_size >= data_.size()) {
    return;
  }
  // Frees excess internal `AlignedAlloc` backing bytes, with no JS/DOM
  // callbacks or escaping untrusted pointers, avoiding quarantine churn on the
  // old backing buffer.
  base::ScopedSafetyChecksExclusion excluded;
  ReallocBuffer(new_size);
}

PaintOpBuffer::BufferData PaintOpBuffer::ReallocIfNeededToFit() {
  if (used_ == data_.size()) {
    return {};
  }
  if (!used_) {
    return std::move(data_);
  }
  return ReallocBuffer(used_);
}

bool PaintOpBuffer::EqualsForTesting(const PaintOpBuffer& other) const {
  // Check status fields first, which is faster than checking equality of
  // paint operations. This doesn't need to be complete, and should not check
  // data buffer capacity related fields because they don't affect equality.
  if (op_count_ != other.op_count_ || used_ != other.used_ ||
      num_slow_paths_up_to_min_for_MSAA_ !=
          other.num_slow_paths_up_to_min_for_MSAA_ ||
      subrecord_op_count_ != other.subrecord_op_count_ ||
      has_draw_ops_ != other.has_draw_ops_ ||
      has_draw_text_ops_ != other.has_draw_text_ops_ ||
      has_effects_preventing_lcd_text_for_save_layer_alpha_ !=
          other.has_effects_preventing_lcd_text_for_save_layer_alpha_ ||
      has_non_aa_paint_ != other.has_non_aa_paint_ ||
      has_discardable_images_ != other.has_discardable_images_ ||
      is_read_back_disallowed_ != other.is_read_back_disallowed_ ||
      has_read_back_disallowed_content_ !=
          other.has_read_back_disallowed_content_ ||
      has_deferred_property_keys_ != other.has_deferred_property_keys_) {
    return false;
  }

  return std::ranges::equal(*this, other,
                            [](const PaintOp& a, const PaintOp& b) {
                              return a.EqualsForTesting(b);  // IN-TEST
                            });
}

bool PaintOpBuffer::NeedsAdditionalInvalidationForLCDText(
    const PaintOpBuffer& old_buffer) const {
  // We need this in addition to blink's raster invalidation because change of
  // has_effects_preventing_lcd_text_for_save_layer_alpha() can affect
  // all SaveLayerAlphaOps of the PaintOpBuffer, not just the area that the
  // changed effects affected.
  if (!has_draw_text_ops() || !has_save_layer_alpha_ops())
    return false;
  if (!old_buffer.has_draw_text_ops() || !old_buffer.has_save_layer_alpha_ops())
    return false;
  return has_effects_preventing_lcd_text_for_save_layer_alpha() !=
         old_buffer.has_effects_preventing_lcd_text_for_save_layer_alpha();
}

void PaintOpBuffer::UpdateSaveLayerBounds(size_t offset, const SkRect& bounds) {
  CHECK_LT(offset, used_);
  CHECK_LE(offset + sizeof(PaintOp), used_);

  auto* op = reinterpret_cast<PaintOp*>(&data_[offset]);
  switch (op->GetType()) {
    case SaveLayerOp::kType:
      CHECK_LE(offset + sizeof(SaveLayerOp), used_);
      static_cast<SaveLayerOp*>(op)->bounds = bounds;
      break;
    case SaveLayerAlphaOp::kType:
      CHECK_LE(offset + sizeof(SaveLayerAlphaOp), used_);
      static_cast<SaveLayerAlphaOp*>(op)->bounds = bounds;
      break;
    case SaveLayerFiltersOp::kType:
      CHECK_LE(offset + sizeof(SaveLayerFiltersOp), used_);
      static_cast<SaveLayerFiltersOp*>(op)->bounds = bounds;
      break;
    default:
      NOTREACHED();
  }
}

PaintOpBuffer::Iterator PaintOpBuffer::begin() const {
  return Iterator(*this);
}

PaintOpBuffer::Iterator PaintOpBuffer::end() const {
  return Iterator(*this).end();
}

const PaintOp& PaintOpBuffer::GetOpAtForTesting(size_t index) const {
  for (const auto& op : *this) {
    if (!index) {
      return op;
    }
    --index;
  }
  NOTREACHED();
}

}  // namespace cc
