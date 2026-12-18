// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/service/display/software_renderer.h"

#include <array>
#include <memory>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/process/memory.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "cc/base/math_util.h"
#include "cc/paint/image_provider.h"
#include "cc/paint/render_surface_filters.h"
#include "components/viz/common/display/renderer_settings.h"
#include "components/viz/common/features.h"
#include "components/viz/common/frame_sinks/copy_output_request.h"
#include "components/viz/common/frame_sinks/copy_output_util.h"
#include "components/viz/common/quads/aggregated_render_pass_draw_quad.h"
#include "components/viz/common/quads/compositor_render_pass_draw_quad.h"
#include "components/viz/common/quads/debug_border_draw_quad.h"
#include "components/viz/common/quads/picture_draw_quad.h"
#include "components/viz/common/quads/solid_color_draw_quad.h"
#include "components/viz/common/quads/texture_draw_quad.h"
#include "components/viz/common/quads/tile_draw_quad.h"
#include "components/viz/common/skia_helper.h"
#include "components/viz/common/viz_utils.h"
#include "components/viz/service/debugger/viz_debugger.h"
#include "components/viz/service/display/output_surface.h"
#include "components/viz/service/display/output_surface_frame.h"
#include "components/viz/service/display/renderer_utils.h"
#include "components/viz/service/display/software_output_device.h"
#include "skia/ext/image_operations.h"
#include "skia/ext/legacy_display_globals.h"
#include "skia/ext/opacity_filter_canvas.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkColorFilter.h"
#include "third_party/skia/include/core/SkColorSpace.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkImageFilter.h"
#include "third_party/skia/include/core/SkMaskFilter.h"
#include "third_party/skia/include/core/SkMatrix.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "third_party/skia/include/core/SkPoint.h"
#include "third_party/skia/include/core/SkShader.h"
#include "third_party/skia/include/core/SkSwizzle.h"
#include "third_party/skia/include/effects/SkShaderMaskFilter.h"
#include "ui/gfx/geometry/axis_transform2d.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/geometry/transform.h"

namespace viz {
namespace {

// Return a color filter that multiplies the incoming color by the fixed alpha
sk_sp<SkColorFilter> MakeOpacityFilter(float alpha, sk_sp<SkColorFilter> in) {
  SkColor4f alpha_as_color = {1.0, 1.0, 1.0, alpha};
  // MakeModeFilter treats fixed color as src, and input color as dst.
  // kDstIn is (srcAlpha * dstColor, srcAlpha * dstAlpha) so this makes the
  // output color equal to input color * alpha.
  // TODO(michaelludwig): Update to pass alpha_as_color as-is once
  // skbug.com/13637 is resolved (adds Blend + SkColor4f variation).
  sk_sp<SkColorFilter> opacity =
      SkColorFilters::Blend(alpha_as_color.toSkColor(), SkBlendMode::kDstIn);
  // Opaque (alpha = 1.0) and kDstIn returns nullptr to signal a no-op, so that
  // case should just return 'in'.
  if (opacity) {
    return opacity->makeComposed(std::move(in));
  } else {
    return in;
  }
}

class AnimatedImagesProvider : public cc::ImageProvider {
 public:
  AnimatedImagesProvider(
      const PictureDrawQuad::ImageAnimationMap* image_animation_map)
      : image_animation_map_(image_animation_map) {}
  ~AnimatedImagesProvider() override = default;

  ImageProvider::ScopedResult GetRasterContent(
      const cc::DrawImage& draw_image) override {
    // TODO(xidachen): Ensure this function works for paint worklet generated
    // images.
    const auto& paint_image = draw_image.paint_image();
    auto it = image_animation_map_->find(paint_image.stable_id());
    size_t frame_index = it == image_animation_map_->end()
                             ? cc::PaintImage::kDefaultFrameIndex
                             : it->second;
    return ScopedResult(cc::DecodedDrawImage(
        paint_image.GetSkImageForFrame(
            frame_index, cc::PaintImage::kDefaultGeneratorClientId),
        nullptr, SkSize::Make(0, 0), SkSize::Make(1.f, 1.f),
        draw_image.filter_quality(), true /* is_budgeted */));
  }

 private:
  raw_ptr<const PictureDrawQuad::ImageAnimationMap> image_animation_map_;
};

// Returns true if blending a source pixel `s` onto a transparent destination
// `d = (0, 0, 0, 0)` with `blend_mode` produces `s`, and therefore can be
// replaced with `SkBlendMode::kSrcOver` (which enables Skia's fast legacy
// C++/SIMD blitters in SoftwareRenderer).
bool CanReplaceBlendModeWithSrcOverOnTransparentPass(SkBlendMode blend_mode) {
  switch (blend_mode) {
    // Keep kSrc as-is so unscaled sprite blits can still use memcpy.
    // The remaining modes evaluate to 0 (transparent) when d = 0 (da = 0):
    // - kClear:    0
    // - kDst:      d = 0
    // - kSrcIn:    s * da = 0
    // - kDstIn:    d * sa = 0
    // - kDstOut:   d * (1 - sa) = 0
    // - kSrcATop:  s * da + d * (1 - sa) = 0
    // - kModulate: s * d = 0
    case SkBlendMode::kClear:
    case SkBlendMode::kSrc:
    case SkBlendMode::kDst:
    case SkBlendMode::kSrcIn:
    case SkBlendMode::kDstIn:
    case SkBlendMode::kDstOut:
    case SkBlendMode::kSrcATop:
    case SkBlendMode::kModulate:
      return false;

    // Porter-Duff and additive modes with source coefficient 1 or (1 - da)
    // evaluate to `s` when d = 0 (da = 0):
    // - kSrcOver: s + d * (1 - sa) = s
    // - kDstOver: s * (1 - da) + d = s
    // - kSrcOut:  s * (1 - da) = s
    // - kDstATop: s * (1 - da) + d * sa = s
    // - kXor:     s * (1 - da) + d * (1 - sa) = s
    // - kPlus:    min(s + d, 1) = s
    //
    // Separable and non-separable blend modes follow the W3C alpha-compositing
    // formula:
    //   ra = sa + (1 - sa) * da
    //   rc = (1 - da) * sc + (1 - sa) * dc + sa * da * B(cd, cs)
    // When d = 0 (dc = 0, da = 0), this simplifies to ra = sa and rc = sc.
    case SkBlendMode::kSrcOver:
    case SkBlendMode::kDstOver:
    case SkBlendMode::kSrcOut:
    case SkBlendMode::kDstATop:
    case SkBlendMode::kXor:
    case SkBlendMode::kPlus:
    case SkBlendMode::kScreen:
    case SkBlendMode::kOverlay:
    case SkBlendMode::kDarken:
    case SkBlendMode::kLighten:
    case SkBlendMode::kColorDodge:
    case SkBlendMode::kColorBurn:
    case SkBlendMode::kHardLight:
    case SkBlendMode::kSoftLight:
    case SkBlendMode::kDifference:
    case SkBlendMode::kExclusion:
    case SkBlendMode::kMultiply:
    case SkBlendMode::kHue:
    case SkBlendMode::kSaturation:
    case SkBlendMode::kColor:
    case SkBlendMode::kLuminosity:
      return true;
  }
}

}  // namespace

SoftwareRenderer::SoftwareRenderer(
    const RendererSettings* settings,
    const DebugRendererSettings* debug_settings,
    OutputSurface* output_surface,
    DisplayResourceProviderSoftware* resource_provider,
    OverlayProcessorInterface* overlay_processor)
    : DirectRenderer(settings,
                     debug_settings,
                     output_surface,
                     resource_provider,
                     overlay_processor),
      output_device_(output_surface->software_device()) {}

SoftwareRenderer::~SoftwareRenderer() = default;

bool SoftwareRenderer::CanPartialSwap() {
  return true;
}

void SoftwareRenderer::BeginDrawingFrame() {
  TRACE_EVENT0("viz", "SoftwareRenderer::BeginDrawingFrame");
}

void SoftwareRenderer::FinishDrawingFrame() {
  TRACE_EVENT0("viz", "SoftwareRenderer::FinishDrawingFrame");
  // `current_canvas_` may be pointing to `current_framebuffer_canvas_`. Make
  // sure to reset it before destroying `current_framebuffer_canvas_`.
  current_canvas_ = nullptr;
  current_framebuffer_canvas_.reset();

  if (root_canvas_)
    output_device_->EndPaint();
  root_canvas_ = nullptr;
}

void SoftwareRenderer::SwapBuffers(SwapFrameData swap_frame_data) {
  DCHECK(has_back_buffers_);
  TRACE_EVENT0("viz", "SoftwareRenderer::SwapBuffers");
  OutputSurfaceFrame output_frame;
  output_frame.latency_info = std::move(swap_frame_data.latency_info);
  output_frame.data = std::move(swap_frame_data.frame_data);
  output_surface_->SwapBuffers(std::move(output_frame));
}

void SoftwareRenderer::EnsureScissorTestDisabled() {
  is_scissor_enabled_ = false;
}

void SoftwareRenderer::SetScissorTestRect(const gfx::Rect& scissor_rect) {
  is_scissor_enabled_ = true;
  scissor_rect_ = scissor_rect;
}

void SoftwareRenderer::SetClipRect(const gfx::Rect& rect) {
  if (!current_canvas_)
    return;
  // Skia applies the current matrix to clip rects so we reset it temporarily.
  SkMatrix current_matrix = current_canvas_->getTotalMatrix();
  current_canvas_->resetMatrix();

  // Checks below are incompatible with WebView as the canvas size and clip
  // provided by Android or embedder app. And Chrome doesn't use
  // SoftwareRenderer on Android.
#if !BUILDFLAG(IS_ANDROID)
  // SetClipRect is assumed to be applied temporarily, on an
  // otherwise-unclipped canvas.
  DCHECK_EQ(current_canvas_->getDeviceClipBounds().width(),
            current_canvas_->imageInfo().width());
  DCHECK_EQ(current_canvas_->getDeviceClipBounds().height(),
            current_canvas_->imageInfo().height());
#endif
  current_canvas_->clipRect(gfx::RectToSkRect(rect));
  current_canvas_->setMatrix(current_matrix);
}

void SoftwareRenderer::SetClipRRect(const gfx::RRectF& rrect) {
  if (!current_canvas_)
    return;

  SkRRect result;
  if (SkRRect(rrect).transform(gfx::AxisTransform2dToSkMatrix(
                                   current_frame()->target_to_device_transform),
                               &result)) {
    // Skia applies the current matrix to clip rects so we reset it temporarily.
    SkMatrix current_matrix = current_canvas_->getTotalMatrix();
    current_canvas_->resetMatrix();
    current_canvas_->clipRRect(result, true);
    current_canvas_->setMatrix(current_matrix);
  }
}

void SoftwareRenderer::ClearCanvas(SkColor color) {
  if (!current_canvas_)
    return;

  if (is_scissor_enabled_) {
    // The same paint used by SkCanvas::clear, but applied to the scissor rect.
    SkPaint clear_paint;
    clear_paint.setColor(color);
    clear_paint.setBlendMode(SkBlendMode::kSrc);
    current_canvas_->drawRect(gfx::RectToSkRect(scissor_rect_), clear_paint);
  } else {
    current_canvas_->clear(color);
  }
}

void SoftwareRenderer::ClearFramebuffer() {
  if (current_frame()->current_render_pass->has_transparent_background) {
    ClearCanvas(SkColorSetARGB(0, 0, 0, 0));
  } else {
#ifndef NDEBUG
    // On DEBUG builds, opaque render passes are cleared to blue
    // to easily see regions that were not drawn on the screen.
    ClearCanvas(SkColorSetARGB(255, 0, 0, 255));
#endif
  }
}

void SoftwareRenderer::BeginDrawingRenderPass(
    const AggregatedRenderPass* render_pass,
    bool needs_clear,
    const gfx::Rect& render_pass_update_rect,
    const gfx::Size& viewport_size) {
  if (render_pass == current_frame()->root_render_pass) {
    DCHECK(!root_canvas_);

    root_canvas_ =
        output_device_->BeginPaint(current_frame()->root_damage_rect);
    if (!root_canvas_) {
      output_device_->EndPaint();
    }
    // `current_canvas_` may be pointing to `current_framebuffer_canvas_`. Make
    // sure to re-assign it before destroying `current_framebuffer_canvas_`
    current_canvas_ = root_canvas_;
    current_framebuffer_canvas_.reset();
  } else {
    auto it = render_pass_bitmaps_.find(GetRenderPassBackingId(render_pass));
    CHECK(it != render_pass_bitmaps_.end());
    SkBitmap& bitmap = it->second.bitmap;

    current_framebuffer_canvas_ = std::make_unique<SkCanvas>(
        bitmap, skia::LegacyDisplayGlobals::GetSkSurfaceProps());
    current_canvas_ = current_framebuffer_canvas_.get();
  }

  if (render_pass_update_rect == gfx::Rect(viewport_size)) {
    EnsureScissorTestDisabled();
  } else {
    SetScissorTestRect(render_pass_update_rect);
  }

  if (needs_clear) {
    ClearFramebuffer();
  }
  is_render_pass_transparent_ =
      needs_clear && render_pass->has_transparent_background &&
      base::FeatureList::IsEnabled(
          features::kUseSrcOverForFirstQuadInTransparentPass);
}

bool SoftwareRenderer::IsSoftwareResource(ResourceId resource_id) {
  return resource_provider()->IsResourceSoftwareBacked(resource_id);
}

void SoftwareRenderer::DoDrawQuad(const DrawQuad* quad,
                                  const gfx::QuadF* draw_region) {
  if (!current_canvas_)
    return;

  TRACE_EVENT0("viz", "SoftwareRenderer::DoDrawQuad");
  const bool should_apply_rounded_corner = ShouldApplyRoundedCorner(quad);
  bool do_save =
      draw_region || is_scissor_enabled_ || should_apply_rounded_corner;
  SkAutoCanvasRestore canvas_restore(current_canvas_, do_save);
  if (is_scissor_enabled_) {
    SetClipRect(scissor_rect_);
  }

  if (should_apply_rounded_corner)
    SetClipRRect(
        quad->shared_quad_state->mask_filter_info.rounded_corner_bounds());

  gfx::Transform contents_device_transform =
      quad->shared_quad_state->quad_to_target_transform;
  contents_device_transform.PostConcat(
      current_frame()->target_to_device_transform);
  contents_device_transform.Flatten();
  SkMatrix sk_device_matrix =
      gfx::TransformToFlattenedSkMatrix(contents_device_transform);
  current_canvas_->setMatrix(sk_device_matrix);

  current_paint_.reset();
  if (settings_->force_antialiasing ||
      !IsScaleAndIntegerTranslate(sk_device_matrix)) {
    // TODO(danakj): Until we can enable AA only on exterior edges of the
    // layer, disable AA if any interior edges are present. crbug.com/248175
    bool all_four_edges_are_exterior =
        quad->IsTopEdge() && quad->IsLeftEdge() && quad->IsBottomEdge() &&
        quad->IsRightEdge();
    if (settings_->allow_antialiasing &&
        (settings_->force_antialiasing || all_four_edges_are_exterior))
      current_paint_.setAntiAlias(true);
  }

  const bool is_first_quad_in_transparent_pass =
      std::exchange(is_render_pass_transparent_, false);
  if (quad->ShouldDrawWithBlending() ||
      quad->shared_quad_state->blend_mode != SkBlendMode::kSrcOver) {
    SkBlendMode blend_mode = quad->shared_quad_state->blend_mode;
    const auto* rpdq = quad->DynamicCast<AggregatedRenderPassDrawQuad>();
    if (is_first_quad_in_transparent_pass &&
        CanReplaceBlendModeWithSrcOverOnTransparentPass(blend_mode) &&
        (!rpdq || rpdq->backdrop_filters.IsEmpty())) {
      blend_mode = SkBlendMode::kSrcOver;
    }
    current_paint_.setAlpha(quad->shared_quad_state->opacity * 255);
    current_paint_.setBlendMode(blend_mode);
  } else {
    current_paint_.setBlendMode(SkBlendMode::kSrc);
  }

  if (draw_region) {
    gfx::QuadF local_draw_region(*draw_region);
    local_draw_region -= quad->visible_rect.OffsetFromOrigin();

    std::array<SkPoint, 4> clip_points;
    QuadFToSkPoints(local_draw_region, clip_points);

    current_canvas_->clipPath(SkPath::Polygon(clip_points, true));
  }

  switch (quad->material) {
    case DrawQuad::Material::kAggregatedRenderPass:
      DrawRenderPassQuad(AggregatedRenderPassDrawQuad::MaterialCast(quad));
      break;
    case DrawQuad::Material::kDebugBorder:
      DrawDebugBorderQuad(DebugBorderDrawQuad::MaterialCast(quad));
      break;
    case DrawQuad::Material::kPictureContent:
      DrawPictureQuad(PictureDrawQuad::MaterialCast(quad));
      break;
    case DrawQuad::Material::kCompositorRenderPass:
      // At this point, all RenderPassDrawQuads should be converted to
      // AggregatedRenderPassDrawQuads.
      NOTREACHED();
    case DrawQuad::Material::kSolidColor:
      DrawSolidColorQuad(SolidColorDrawQuad::MaterialCast(quad));
      break;
    case DrawQuad::Material::kTextureContent:
      DrawTextureQuad(TextureDrawQuad::MaterialCast(quad));
      break;
    case DrawQuad::Material::kTiledContent:
      DrawTileQuad(TileDrawQuad::MaterialCast(quad));
      break;
    case DrawQuad::Material::kSurfaceContent:
      // Surface content should be fully resolved to other quad types before
      // reaching a direct renderer.
      NOTREACHED();
    case DrawQuad::Material::kInvalid:
    case DrawQuad::Material::kSharedElement:
      NOTREACHED();
    case DrawQuad::Material::kVideoHole:
      // VideoHoleDrawQuad should only be used by Cast, and should
      // have been replaced by cast-specific OverlayProcessor before
      // reach here. In non-cast build, an untrusted render could send such
      // Quad and the quad would then reach here unexpectedly. Therefore
      // we should skip NOTREACHED() so an untrusted render is not capable
      // of causing a crash.
      DrawUnsupportedQuad(quad);
      break;
  }

  current_canvas_->resetMatrix();
}

void SoftwareRenderer::DrawDebugBorderQuad(const DebugBorderDrawQuad* quad) {
  SkMatrix m = current_canvas_->getTotalMatrix();
  current_canvas_->resetMatrix();

  const SkPath path = SkPathBuilder()
                          .addRect(gfx::RectToSkRect(quad->rect))
                          .transform(m)
                          .detach();

  current_paint_.setColor(quad->color);
  current_paint_.setAlphaf(quad->shared_quad_state->opacity * quad->color.fA);
  current_paint_.setStyle(SkPaint::kStroke_Style);
  current_paint_.setStrokeJoin(SkPaint::kMiter_Join);
  current_paint_.setStrokeWidth(quad->width);

  current_canvas_->drawPath(path, current_paint_);
}

void SoftwareRenderer::DrawPictureQuad(const PictureDrawQuad* quad) {
  current_canvas_->concat(SkMatrix::RectToRect(
      gfx::RectFToSkRect(quad->tex_coord_rect), gfx::RectToSkRect(quad->rect)));

  const bool needs_transparency =
      SkScalarRoundToInt(quad->shared_quad_state->opacity * 255) < 255;
  const bool disable_image_filtering = quad->nearest_neighbor;

  TRACE_EVENT0("viz", "SoftwareRenderer::DrawPictureQuad");

  SkCanvas* raster_canvas = current_canvas_;

  std::optional<skia::OpacityFilterCanvas> opacity_canvas;
  if (needs_transparency || disable_image_filtering) {
    // TODO(aelias): This isn't correct in all cases. We should detect these
    // cases and fall back to a persistent bitmap backing
    // (http://crbug.com/280374).
    // TODO(vmpstr): Fold this canvas into playback and have raster source
    // accept a set of settings on playback that will determine which canvas to
    // apply. (http://crbug.com/594679)
    opacity_canvas.emplace(raster_canvas, quad->shared_quad_state->opacity,
                           disable_image_filtering);
    raster_canvas = &*opacity_canvas;
  }

  // Treat all subnormal values as zero for performance.
  cc::ScopedSubnormalFloatDisabler disabler;

  // Use an image provider to select the correct frame for animated images.
  AnimatedImagesProvider image_provider(&quad->image_animation_map);

  raster_canvas->save();
  raster_canvas->translate(-quad->content_rect.x(), -quad->content_rect.y());
  raster_canvas->clipRect(gfx::RectToSkRect(quad->content_rect));
  raster_canvas->scale(quad->contents_scale, quad->contents_scale);
  quad->display_item_list->Raster(raster_canvas, &image_provider,
                                  &quad->raster_inducing_values);
  raster_canvas->restore();
}

void SoftwareRenderer::DrawSolidColorQuad(const SolidColorDrawQuad* quad) {
  current_paint_.setColor(quad->color);
  current_paint_.setAlphaf(quad->shared_quad_state->opacity * quad->color.fA);
  current_canvas_->drawRect(gfx::RectToSkRect(quad->visible_rect),
                            current_paint_);
}

void SoftwareRenderer::DrawTextureQuad(const TextureDrawQuad* quad) {
  if (!IsSoftwareResource(quad->resource_id)) {
    DrawUnsupportedQuad(quad);
    return;
  }

  DisplayResourceProviderSoftware::ScopedReadLockSkImage lock(
      resource_provider(), quad->resource_id);

  if (!lock.valid())
    return;
  const SkImage* image = lock.sk_image();
  gfx::RectF uv_rect = quad->GetUnnormalizedTexCoords(
      gfx::Size(image->width(), image->height()));
  gfx::RectF visible_uv_rect = cc::MathUtil::ScaleRectProportional(
      uv_rect, gfx::RectF(quad->rect), gfx::RectF(quad->visible_rect));
  SkRect sk_uv_rect = gfx::RectFToSkRect(visible_uv_rect);
  SkRect quad_rect = gfx::RectToSkRect(quad->visible_rect);

  const bool y_flipped = resource_provider()->GetOrigin(quad->resource_id) ==
                         kBottomLeft_GrSurfaceOrigin;
  if (y_flipped) {
    current_canvas_->translate(0, quad->rect.height());
    current_canvas_->scale(1, -1);
  }

  bool blend_background =
      quad->background_color != SkColors::kTransparent && !image->isOpaque();
  if (blend_background) {
    // Add a color filter that does DstOver blending between texture and the
    // background color. Then, modulate by quad's opacity *after* blending.
    // TODO(crbug.com/40219248) remove toSkColor and make all SkColor4f
    sk_sp<SkColorFilter> cf = SkColorFilters::Blend(
        quad->background_color.toSkColor(), SkBlendMode::kDstOver);
    if (current_paint_.getAlphaf() < 1.f) {
      cf = MakeOpacityFilter(current_paint_.getAlphaf(), std::move(cf));
      current_paint_.setAlphaf(1.f);
      DCHECK(cf);
    }
    // |cf| could be null if alpha in |quad->background_color| is 0.
    if (cf) {
      current_paint_.setColorFilter(
          cf->makeComposed(current_paint_.refColorFilter()));
    }
  }
  SkSamplingOptions sampling(quad->nearest_neighbor ? SkFilterMode::kNearest
                                                    : SkFilterMode::kLinear);
  current_canvas_->drawImageRect(image, sk_uv_rect, quad_rect, sampling,
                                 &current_paint_,
                                 SkCanvas::kStrict_SrcRectConstraint);
}

DBG_FLAG_FBOOL("software.toggle.capture", software_toggle_capture)

void SoftwareRenderer::DrawTileQuad(const TileDrawQuad* quad) {
  // |resource_provider_| can be NULL in resourceless software draws, which
  // should never produce tile quads in the first place.
  DCHECK(resource_provider_);
  DCHECK(IsSoftwareResource(quad->resource_id));

  DisplayResourceProviderSoftware::ScopedReadLockSkImage lock(
      resource_provider(), quad->resource_id);
  if (!lock.valid())
    return;

  gfx::RectF visible_tex_coord_rect = cc::MathUtil::ScaleRectProportional(
      quad->tex_coord_rect, gfx::RectF(quad->rect),
      gfx::RectF(quad->visible_rect));
  SkRect uv_rect = gfx::RectFToSkRect(visible_tex_coord_rect);
  SkSamplingOptions sampling(quad->nearest_neighbor ? SkFilterMode::kNearest
                                                    : SkFilterMode::kLinear);
  current_canvas_->drawImageRect(
      lock.sk_image(), uv_rect, gfx::RectToSkRect(quad->visible_rect), sampling,
      &current_paint_, SkCanvas::kStrict_SrcRectConstraint);

  if (software_toggle_capture()) {
    SkPixmap pixmap;
    if (lock.sk_image()->peekPixels(&pixmap)) {
      int buff_id = 0;
      auto& transform = quad->shared_quad_state->quad_to_target_transform;
      auto display_rect = gfx::RectF(quad->visible_rect);
      display_rect = transform.MapRect(display_rect);
      visible_tex_coord_rect.Scale(1.0f / pixmap.width(),
                                   1.0f / pixmap.height());
      DBG_DRAW_RECT_BUFF_UV("software.tile.buffer", display_rect, &buff_id,
                            visible_tex_coord_rect);
      VizDebugger::BufferInfo buffer_info;
      buffer_info.bitmap.setInfo(
          SkImageInfo::Make(pixmap.width(), pixmap.height(),
                            kBGRA_8888_SkColorType, kPremul_SkAlphaType));
      buffer_info.bitmap.allocPixels();
      buffer_info.bitmap.writePixels(pixmap);
      DBG_COMPLETE_BUFFERS(buff_id, buffer_info);
    }
  }
}

void SoftwareRenderer::DrawRenderPassQuad(
    const AggregatedRenderPassDrawQuad* quad) {
  auto it = render_pass_bitmaps_.find(quad->render_pass_id);
  // Set to `nullptr` if there is no bitmap (e.g. if the backing has empty
  // size), in case this RPDQ contains a filter that does not require an input
  // image (e.g. a solid color fill).
  const SkBitmap* source_bitmap = nullptr;
  SkBitmap logical_bitmap;
  if (base::FeatureList::IsEnabled(features::kRenderPassBackingLogicalBounds)) {
    if (it != render_pass_bitmaps_.end()) {
      const SkIRect logical_bounds =
          gfx::RectFToSkRect(GetRenderPassLogicalBounds(quad->render_pass_id))
              .roundOut();
      // Keep source_bitmap null for an empty pass, even if it retains an old
      // backing.
      if (!logical_bounds.isEmpty()) {
        CHECK(it->second.bitmap.extractSubset(&logical_bitmap, logical_bounds));
        source_bitmap = &logical_bitmap;
      }
    }
  } else {
    source_bitmap =
        it != render_pass_bitmaps_.end() ? &it->second.bitmap : nullptr;
  }

  SkRect dest_rect = gfx::RectToSkRect(quad->rect);
  SkRect dest_visible_rect = gfx::RectToSkRect(quad->visible_rect);
  SkRect content_rect = RectFToSkRect(quad->tex_coord_rect());

  if (source_bitmap && content_rect.isEmpty()) {
    // In case someone forgets to set it, we're treating an empty
    // `tex_coord_rect` as "the full image".
    content_rect = gfx::RectToSkRect(
        gfx::Rect(source_bitmap->width(), source_bitmap->height()));
  }

  sk_sp<SkImage> filter_image;
  if (!quad->filters.IsEmpty()) {
    auto paint_filter =
        cc::RenderSurfaceFilters::BuildImageFilter(quad->filters);
    auto image_filter =
        paint_filter ? paint_filter->cached_sk_filter_ : nullptr;
    if (image_filter) {
      SkIRect result_rect;
      // TODO(ajuma): Apply the filter in the same pass as the content where
      // possible (e.g. when there's no origin offset). See crbug.com/308201.
      filter_image = ApplyImageFilter(
          image_filter.get(), quad, source_bitmap ? *source_bitmap : SkBitmap(),
          /*offset_expanded_bounds=*/true, &result_rect);
      if (result_rect.isEmpty()) {
        return;
      }
      if (filter_image) {
        dest_rect = dest_visible_rect = SkRect::Make(result_rect);
        content_rect =
            SkRect::MakeWH(result_rect.width(), result_rect.height());
      }
    }
  }

  SkMatrix content_mat = SkMatrix::RectToRect(content_rect, dest_rect);

  const SkSamplingOptions sampling(
      settings_->force_antialiasing ||
              !IsScaleAndIntegerTranslate(current_canvas_->getTotalMatrix())
          ? SkFilterMode::kLinear
          : SkFilterMode::kNearest);
  sk_sp<SkShader> shader;
  if (!filter_image) {
    if (!source_bitmap) {
      // There is no render pass backing bitmap and no filter that can possibly
      // draw pixels.
      return;
    }
    shader = source_bitmap->makeShader(sampling, content_mat);
  } else {
    shader = filter_image->makeShader(sampling, content_mat);
  }

  if (quad->mask_resource_id()) {
    DisplayResourceProviderSoftware::ScopedReadLockSkImage mask_lock(
        resource_provider(), quad->mask_resource_id());
    if (!mask_lock.valid())
      return;

    // Scale normalized uv rect into absolute texel coordinates.
    SkRect mask_rect = gfx::RectFToSkRect(
        gfx::ScaleRect(quad->mask_uv_rect, quad->mask_texture_size.width(),
                       quad->mask_texture_size.height()));

    SkMatrix mask_mat = SkMatrix::RectToRect(mask_rect, dest_rect);

    current_paint_.setMaskFilter(SkShaderMaskFilter::Make(
        mask_lock.sk_image()->makeShader(sampling, mask_mat)));
  }

  // If we have a backdrop filter shader, render its results first.
  sk_sp<SkShader> backdrop_filter_shader =
      GetBackdropFilterShader(quad, SkTileMode::kDecal);
  if (backdrop_filter_shader) {
    SkPaint paint;
    paint.setShader(std::move(backdrop_filter_shader));
    paint.setMaskFilter(current_paint_.refMaskFilter());
    current_canvas_->drawRect(dest_visible_rect, paint);
  }
  current_paint_.setShader(std::move(shader));
  current_canvas_->drawRect(dest_visible_rect, current_paint_);
}

void SoftwareRenderer::DrawUnsupportedQuad(const DrawQuad* quad) {
#ifdef NDEBUG
  current_paint_.setColor(SkColors::kWhite);
#else
  current_paint_.setColor(SkColors::kMagenta);
#endif
  current_paint_.setAlpha(quad->shared_quad_state->opacity * 255);
  current_canvas_->drawRect(gfx::RectToSkRect(quad->rect), current_paint_);
}

void SoftwareRenderer::CopyDrawnRenderPass(
    const copy_output::RenderPassGeometry& geometry,
    std::unique_ptr<CopyOutputRequest> request) {
  sk_sp<SkColorSpace> color_space = CurrentRenderPassSkColorSpace();
  DCHECK(color_space);

  if (base::FeatureList::IsEnabled(
          features::kSoftwareReadbackIntoBlitDestination) &&
      ReadPixelsIntoBlitDestination(geometry, *color_space, *request)) {
    return;
  }

  SkBitmap bitmap;
  if (request->is_scaled()) {
    // Resolve the source for the scaling input: Initialize a SkPixmap that
    // selects the current RenderPass's output rect within the current canvas
    // and provides access to its pixels.
    SkPixmap render_pass_output;
    if (!current_canvas_->peekPixels(&render_pass_output))
      return;
    {
      render_pass_output =
          SkPixmap(render_pass_output.info()
                       .makeWH(geometry.sampling_bounds.width(),
                               geometry.sampling_bounds.height())
                       .makeColorSpace(std::move(color_space)),
                   render_pass_output.addr(geometry.sampling_bounds.x(),
                                           geometry.sampling_bounds.y()),
                   render_pass_output.rowBytes());
    }

    // Execute the scaling: For downscaling, use the RESIZE_BETTER strategy
    // (appropriate for thumbnailing); and, for upscaling, use the RESIZE_BEST
    // strategy. Note that processing is only done on the subset of the
    // RenderPass output that contributes to the result.
    using skia::ImageOperations;
    const bool is_downscale_in_both_dimensions =
        request->scale_to().x() < request->scale_from().x() &&
        request->scale_to().y() < request->scale_from().y();
    const ImageOperations::ResizeMethod method =
        is_downscale_in_both_dimensions ? ImageOperations::RESIZE_BETTER
                                        : ImageOperations::RESIZE_BEST;
    bitmap = ImageOperations::Resize(
        render_pass_output, method, geometry.result_bounds.width(),
        geometry.result_bounds.height(),
        SkIRect{geometry.result_selection.x(), geometry.result_selection.y(),
                geometry.result_selection.right(),
                geometry.result_selection.bottom()});
  } else /* if (!request->is_scaled()) */ {
    SkImageInfo info = SkImageInfo::MakeN32Premul(
        geometry.result_selection.width(), geometry.result_selection.height(),
        std::move(color_space));
    if (!bitmap.tryAllocPixels(info))
      return;

    if (!current_canvas_->readPixels(bitmap, geometry.readback_offset.x(),
                                     geometry.readback_offset.y()))
      return;
  }

  bitmap.setImmutable();

  // Returning kSharedImage results is only supported with blit requests, so
  // we copy to client provided image.
  if (request->result_destination() ==
          CopyOutputResult::Destination::kSharedImage &&
      request->has_blit_request()) {
    const auto& blit_request = request->blit_request();

    auto representation = resource_provider()->GetSharedImageRepresentation(
        blit_request.shared_image(), blit_request.sync_token(),
        /*readonly=*/false);

    if (!representation) {
      DLOG(ERROR) << "BlitRequest: Couldn't create shared image representation";
      return;
    }

    const auto dest_rect =
        gfx::Rect(blit_request.destination_region_offset(),
                  gfx::Size(bitmap.width(), bitmap.height()));

    if (!gfx::Rect(representation->size()).Contains(dest_rect)) {
      DLOG(ERROR) << "BlitRequest: Destination is outside of shared image";
      return;
    }

    // TODO(crbug.com/330920521): This should be write access, but
    // MemoryImageRepresentation doesn't have one and there are no
    // synchronization requirements.
    auto read_access = representation->BeginScopedReadAccess();
    if (!read_access) {
      DLOG(ERROR) << "BlitRequest: Couldn't access the shared image";
      return;
    }

    auto surface = SkSurfaces::WrapPixels(
        read_access->pixmap().info(), read_access->pixmap().writable_addr(),
        read_access->pixmap().rowBytes(), nullptr);

    CHECK(surface);

    if (blit_request.letterboxing_behavior() ==
        LetterboxingBehavior::kLetterbox) {
      surface->getCanvas()->clear(SK_ColorBLACK);
    }

    SkPaint blit_request_paint;
    blit_request_paint.setBlendMode(SkBlendMode::kSrc);
    surface->getCanvas()->drawImage(SkImages::RasterFromBitmap(bitmap),
                                    dest_rect.x(), dest_rect.y(),
                                    SkSamplingOptions(), &blit_request_paint);

    for (const BlendBitmap& blend_bitmap : blit_request.blend_bitmaps()) {
      SkPaint blend_bitmap_paint;
      blend_bitmap_paint.setBlendMode(SkBlendMode::kSrcOver);

      surface->getCanvas()->drawImageRect(
          blend_bitmap.image(), gfx::RectToSkRect(blend_bitmap.source_region()),
          gfx::RectToSkRect(blend_bitmap.destination_region()),
          SkSamplingOptions(SkFilterMode::kLinear), &blend_bitmap_paint,
          SkCanvas::kFast_SrcRectConstraint);
    }

    request->SendResult(std::make_unique<CopyOutputSharedImageResult>(
        CopyOutputResult::Format::RGBA, geometry.result_selection,
        request->blit_request().shared_image(), ReleaseCallback()));

    return;
  }

  // Deliver the result. SoftwareRenderer supports system memory destinations
  // only. For legacy reasons, if a RGBA texture request is being made, clients
  // are prepared to accept system memory results.

  // Note: The CopyOutputSkBitmapResult already implies that results are
  // returned in system memory and automatically provides I420 format
  // conversion, if needed.
  auto result = std::make_unique<CopyOutputSkBitmapResult>(
      request->result_format(), geometry.result_selection, std::move(bitmap));
  result->SetTrackedElementRects(geometry.tracked_element_rects);
  request->SendResult(std::move(result));
}

bool SoftwareRenderer::ReadPixelsIntoBlitDestination(
    const copy_output::RenderPassGeometry& geometry,
    const SkColorSpace& color_space,
    CopyOutputRequest& request) {
  if (request.is_scaled() ||
      request.result_destination() !=
          CopyOutputResult::Destination::kSharedImage ||
      !request.has_blit_request()) {
    return false;
  }
  const BlitRequest& blit_request = request.blit_request();
  if (blit_request.letterboxing_behavior() !=
          LetterboxingBehavior::kDoNotLetterbox ||
      !blit_request.blend_bitmaps().empty()) {
    return false;
  }

  auto representation = resource_provider()->GetSharedImageRepresentation(
      blit_request.shared_image(), blit_request.sync_token(),
      /*readonly=*/false);
  if (!representation) {
    return false;
  }
  const gfx::Rect dest_rect(blit_request.destination_region_offset(),
                            geometry.result_selection.size());
  if (!gfx::Rect(representation->size()).Contains(dest_rect)) {
    return false;
  }
  // See CopyDrawnRenderPass() about using read access.
  auto read_access = representation->BeginScopedReadAccess();
  if (!read_access) {
    return false;
  }

  // The general path reads into an N32 premul bitmap in `color_space`, and
  // draws that into the destination with kSrc, unscaled, at an integer offset.
  // Reading directly into the destination gives the same pixels when the
  // destination is 8-bit premul in the same color space, where only the channel
  // order may differ.
  const SkPixmap& pixmap = read_access->pixmap();
  SkPixmap dest_pixmap;
  if ((pixmap.colorType() != kRGBA_8888_SkColorType &&
       pixmap.colorType() != kBGRA_8888_SkColorType) ||
      pixmap.alphaType() != kPremul_SkAlphaType ||
      !SkColorSpace::Equals(pixmap.colorSpace(), &color_space) ||
      !pixmap.extractSubset(&dest_pixmap, gfx::RectToSkIRect(dest_rect)) ||
      !current_canvas_->readPixels(dest_pixmap, geometry.readback_offset.x(),
                                   geometry.readback_offset.y())) {
    return false;
  }

  request.SendResult(std::make_unique<CopyOutputSharedImageResult>(
      CopyOutputResult::Format::RGBA, geometry.result_selection,
      blit_request.shared_image(), ReleaseCallback()));
  return true;
}

void SoftwareRenderer::DidChangeHasBackBuffers() {
  if (has_back_buffers_) {
    output_surface_->EnsureBackbuffer();
  } else {
    output_surface_->DiscardBackbuffer();
  }
}

bool SoftwareRenderer::ShouldApplyBackdropFilters(
    const cc::FilterOperations* backdrop_filters,
    const AggregatedRenderPassDrawQuad* quad) const {
  if (!backdrop_filters)
    return false;
  if (quad->shared_quad_state->opacity == 0.f)
    return false;
  DCHECK(!backdrop_filters->IsEmpty());
  return true;
}

// Applies |filter| to |to_filter| bitmap. |result_rect| will be filled with the
// automatically-computed destination bounds. If |offset_expanded_bounds| is
// true, the bitmap will be offset for any pixel-moving filters. This function
// is called for both filters and backdrop_filters. The difference between those
// two paths is that the filter path wants to offset to the expanded bounds
// (including border for pixel moving filters) when drawing the bitmap into the
// canvas, while the backdrop filter path needs to keep the origin unmoved (at
// quad->rect origin) so that it gets put in the right spot relative to the
// underlying backdrop.
sk_sp<SkImage> SoftwareRenderer::ApplyImageFilter(
    SkImageFilter* filter,
    const AggregatedRenderPassDrawQuad* quad,
    const SkBitmap& to_filter,
    bool offset_expanded_bounds,
    SkIRect* result_rect) const {
  DCHECK(result_rect);
  if (!filter)
    return nullptr;

  SkMatrix local_matrix;
  local_matrix.setTranslate(quad->filters_origin.x(), quad->filters_origin.y());
  local_matrix.postScale(quad->filters_scale.x(), quad->filters_scale.y());
  *result_rect =
      filter->filterBounds(gfx::RectToSkIRect(quad->rect), local_matrix,
                           SkImageFilter::kForward_MapDirection);
  gfx::Point canvas_offset =
      offset_expanded_bounds ? gfx::Point(result_rect->x(), result_rect->y())
                             : quad->rect.origin();
  SkImageInfo dst_info =
      SkImageInfo::MakeN32Premul(result_rect->width(), result_rect->height());
  sk_sp<SkSurface> surface = SkSurfaces::Raster(dst_info);
  if (!surface)
    return nullptr;

  SkPaint paint;
  // Treat subnormal float values as zero for performance.
  cc::ScopedSubnormalFloatDisabler disabler;
  paint.setImageFilter(filter->makeWithLocalMatrix(local_matrix));
  surface->getCanvas()->translate(-canvas_offset.x(), -canvas_offset.y());
  if (!to_filter.drawsNothing()) {
    surface->getCanvas()->drawImage(to_filter.asImage(), quad->rect.x(),
                                    quad->rect.y(), SkSamplingOptions(),
                                    &paint);
  } else {
    // It's possible to have filters that don't require an input image. We still
    // want the filter to paint even if `to_filter` is empty, since `drawImage`
    // may exit early if its input image draws nothing.
    surface->getCanvas()->drawRect(SkRect::Make(*result_rect), paint);
  }
  return surface->makeImageSnapshot();
}

sk_sp<SkImage> SoftwareRenderer::ApplyBackdropFilterWithExactOutputSize(
    sk_sp<SkImageFilter> filter,
    const SkBitmap& backdrop_bitmap,
    const SkMatrix local_matrix,
    const SkRect available_backdrop,
    const SkIRect output_rect) const {
  if (!available_backdrop.contains(filter->filterBounds(
          output_rect, local_matrix, SkImageFilter::kReverse_MapDirection,
          /*inputRect=*/nullptr))) {
    filter = SkImageFilters::Compose(
        /*outer=*/std::move(filter),
        /*inner=*/SkImageFilters::Crop(available_backdrop, SkTileMode::kMirror,
                                       nullptr));
  }

  const SkImageInfo dst_info =
      SkImageInfo::MakeN32Premul(output_rect.width(), output_rect.height());
  sk_sp<SkSurface> surface = SkSurfaces::Raster(dst_info);
  if (!surface) {
    return nullptr;
  }

  SkPaint paint;
  // Treat subnormal float values as zero for performance.
  cc::ScopedSubnormalFloatDisabler disabler;
  paint.setImageFilter(filter->makeWithLocalMatrix(local_matrix));
  surface->getCanvas()->translate(-output_rect.x(), -output_rect.y());
  surface->getCanvas()->drawImage(backdrop_bitmap.asImage(), output_rect.x(),
                                  output_rect.y(), SkSamplingOptions(), &paint);
  return surface->makeImageSnapshot();
}

SkBitmap SoftwareRenderer::GetBackdropBitmap(
    const gfx::Rect& bounding_rect) const {
  SkImageInfo info =
      SkImageInfo::MakeN32Premul(bounding_rect.width(), bounding_rect.height());
  SkBitmap bitmap;
  if (!bitmap.tryAllocPixels(info))
    base::TerminateBecauseOutOfMemory(info.computeMinByteSize());

  if (!current_canvas_->readPixels(bitmap, bounding_rect.x(),
                                   bounding_rect.y()))
    bitmap.reset();
  return bitmap;
}

sk_sp<SkShader> SoftwareRenderer::GetBackdropFilterShader(
    const AggregatedRenderPassDrawQuad* quad,
    SkTileMode content_tile_mode) const {
  const cc::FilterOperations* backdrop_filters =
      quad->backdrop_filters.IsEmpty() ? nullptr : &quad->backdrop_filters;
  if (!ShouldApplyBackdropFilters(backdrop_filters, quad)) {
    return nullptr;
  }

  SkMatrix local_matrix;
  local_matrix.setTranslate(quad->filters_origin.x(), quad->filters_origin.y());
  local_matrix.postScale(quad->filters_scale.x(), quad->filters_scale.y());

  gfx::Transform contents_device_transform =
      quad->shared_quad_state->quad_to_target_transform;
  contents_device_transform.PostConcat(
      current_frame()->target_to_device_transform);
  contents_device_transform.Flatten();

  // Get the backdrop-filter-bounds as defined by the renderer. This is usually
  // the area defined by the border box of the element of the backdrop filter.
  // It will be in content space. This defines the area needed to be filtered.
  std::optional<SkPath> backdrop_filter_bounds = quad->backdrop_filter_bounds;

  gfx::Rect content_backdrop_rect;
  if (backdrop_filter_bounds.has_value()) {
    backdrop_filter_bounds =
        backdrop_filter_bounds->makeTransform(local_matrix);
    content_backdrop_rect =
        gfx::SkIRectToRect(backdrop_filter_bounds->getBounds().roundOut());
  } else {
    // NOTE: This code is never hit during rendering of an ordinary webpage.
    // Backdrop_filter_bounds is set unconditionally for any element with a
    // backdrop-filter in
    // PaintLayer::UpdateCompositorFilterOperationsForBackdropFilter. This
    // branch exists for UI code, which sometimes does not calculate its own
    // backdrop_filter_bounds, passing null instead. In this case, defaulting
    // to the visible rect is fine as it is what the UI code is expecting.
    // See: crbug.com/984649
    content_backdrop_rect = quad->visible_rect;
  }

  // Transform to device coordinates so that the actual backdrop image may be
  // retrieved.
  gfx::Rect device_backdrop_rect = cc::MathUtil::MapEnclosingClippedRect(
      contents_device_transform, content_backdrop_rect);
  device_backdrop_rect.Intersect(MoveFromDrawToWindowSpace(
      current_frame()->current_render_pass->output_rect));

  // Transforming the backdrop_rect into device space can sometimes make it
  // grow, resulting in off-by-one errors between itself and its device
  // counterpart. We overwrite here to ensure the two have the same dimensions.
  gfx::Transform contents_device_transform_inverse;
  if (contents_device_transform.GetInverse(
          &contents_device_transform_inverse)) {
    content_backdrop_rect = cc::MathUtil::MapEnclosingClippedRect(
        contents_device_transform_inverse, device_backdrop_rect);
  } else {
    return nullptr;
  }

  SkBitmap src_bitmap = GetBackdropBitmap(device_backdrop_rect);

  sk_sp<cc::PaintFilter> paint_filter =
      cc::RenderSurfaceFilters::BuildImageFilter(*backdrop_filters,
                                                 content_backdrop_rect);
  if (!paint_filter || !paint_filter->cached_sk_filter_) {
    return nullptr;
  }
  sk_sp<SkImageFilter> filter = paint_filter->cached_sk_filter_;

  // software_renderer doesn't support render passes with combined effects.
  // While the effect node tree currently doesn't combine them, it may in the
  // future (crbug.com1495777 and UI layers can combine them. Currently, only
  // the magnifier widget does so, which mixes a ZOOM backdrop filter with an
  // OFFSET filter. Due to crbug.com/1451898, that scenario never reaches this
  // check.
  DCHECK(quad->filters.IsEmpty())
      << "Filters should always be in a separate Effect node";

  // We keep calculations in content space as to not break any crop filters
  // (often found in linked SVG filters)
  SkRect sk_backdrop_bounds = gfx::RectToSkRect(content_backdrop_rect);

  // TODO(crbug.com/448789651): Use the same bounds as both the input and the
  // output to the backdrop filter to match the current skia_renderer behavior.
  // This is definitely not correct, especially in the case of clipped elements.
  sk_sp<SkImage> filtered_image = ApplyBackdropFilterWithExactOutputSize(
      std::move(filter), src_bitmap, local_matrix, sk_backdrop_bounds,
      sk_backdrop_bounds.roundOut());
  if (!filtered_image) {
    return nullptr;
  }

  // Use an SkBitmap to paint the rrect-clipped filtered image.
  SkImageInfo info = SkImageInfo::MakeN32Premul(sk_backdrop_bounds.width(),
                                                sk_backdrop_bounds.height());
  SkBitmap bitmap;
  if (!bitmap.tryAllocPixels(info)) {
    base::TerminateBecauseOutOfMemory(info.computeMinByteSize());
  }

  SkCanvas canvas(bitmap, skia::LegacyDisplayGlobals::GetSkSurfaceProps());

  SkMatrix backdrop_image_tf =
      gfx::TransformToFlattenedSkMatrix(contents_device_transform);
  backdrop_image_tf.postTranslate(-device_backdrop_rect.x(),
                                  -device_backdrop_rect.y());

  // Clip the filtered image to the (rounded) bounding box of the element.
  if (backdrop_filter_bounds) {
    canvas.setMatrix(backdrop_image_tf);
    canvas.clipPath(*backdrop_filter_bounds, SkClipOp::kIntersect,
                    true /* antialias */);
    canvas.resetMatrix();
  }

  // Paint the filtered backdrop image with opacity.
  SkPaint paint;
  if (quad->shared_quad_state->opacity < 1.0) {
    paint.setImageFilter(
        SkiaHelper::BuildOpacityFilter(quad->shared_quad_state->opacity));
  }

  // Now paint the pre-filtered image onto the canvas.
  SkRect sk_image_rect = SkRect::MakeXYWH(0, 0, sk_backdrop_bounds.width(),
                                          sk_backdrop_bounds.height());
  canvas.drawImageRect(filtered_image, sk_image_rect, sk_image_rect,
                       SkSamplingOptions(), &paint,
                       SkCanvas::kStrict_SrcRectConstraint);

  // Figure out the transformations to move it back to content space.
  std::optional<SkMatrix> backdrop_image_tf_inv = backdrop_image_tf.invert();
  if (!backdrop_image_tf_inv.has_value()) {
    return nullptr;
  }

  return SkImages::RasterFromBitmap(bitmap)->makeShader(
      content_tile_mode, content_tile_mode, SkSamplingOptions(),
      *backdrop_image_tf_inv);
}

void SoftwareRenderer::UpdateRenderPassTextures(
    const AggregatedRenderPassList& render_passes_in_draw_order,
    const base::flat_map<AggregatedRenderPassId, RenderPassRequirements>&
        render_passes_in_frame) {
  std::vector<AggregatedRenderPassId> passes_to_delete;
  for (const auto& pair : render_pass_bitmaps_) {
    auto render_pass_it = render_passes_in_frame.find(pair.first);
    if (render_pass_it == render_passes_in_frame.end()) {
      passes_to_delete.push_back(pair.first);
      continue;
    }

    gfx::Size required_size = render_pass_it->second.size;
    // The RenderPassRequirements have a hint, which is only used for gpu
    // compositing so it is ignored here.
    const SkBitmap& bitmap = pair.second.bitmap;

    bool size_appropriate = bitmap.width() >= required_size.width() &&
                            bitmap.height() >= required_size.height();
    if (!size_appropriate)
      passes_to_delete.push_back(pair.first);
  }

  // Delete RenderPass bitmaps from the previous frame that will not be used
  // again.
  for (const AggregatedRenderPassId& id : passes_to_delete)
    render_pass_bitmaps_.erase(id);
}

void SoftwareRenderer::AllocateRenderPassResourceIfNeeded(
    const AggregatedRenderPassId& render_pass_id,
    const RenderPassRequirements& requirements) {
  auto it = render_pass_bitmaps_.find(render_pass_id);
  if (it != render_pass_bitmaps_.end()) {
    DCHECK(it->second.bitmap.width() >= requirements.size.width() &&
           it->second.bitmap.height() >= requirements.size.height());
    return;
  }

  // ColorSpace correctness for software compositing is a performance nightmare,
  // so we don't do it. If we did, then the color space of the current frame's
  // |current_render_pass| should be stored somewhere, but we should not set it
  // on the bitmap itself. Instead, we'd use it with a SkColorSpaceXformCanvas
  // that wraps the SkCanvas drawing into the bitmap.
  SkImageInfo info =
      SkImageInfo::MakeN32(requirements.size.width(),
                           requirements.size.height(), kPremul_SkAlphaType);
  SkBitmap bitmap;
  if (!bitmap.tryAllocPixels(info))
    base::TerminateBecauseOutOfMemory(info.computeMinByteSize());

  render_pass_bitmaps_.emplace(render_pass_id, std::move(bitmap));
}

bool SoftwareRenderer::IsRenderPassResourceAllocated(
    const AggregatedRenderPassId& render_pass_id) const {
  auto it = render_pass_bitmaps_.find(render_pass_id);
  return it != render_pass_bitmaps_.end();
}

gfx::Size SoftwareRenderer::GetRenderPassBackingPixelSize(
    const AggregatedRenderPassId& render_pass_id) {
  SkBitmap& bitmap = render_pass_bitmaps_.at(render_pass_id).bitmap;
  return gfx::Size(bitmap.width(), bitmap.height());
}

void SoftwareRenderer::SetRenderPassBackingDrawnRect(
    const AggregatedRenderPassId& render_pass_id,
    const gfx::Rect& drawn_rect) {
  render_pass_bitmaps_.at(render_pass_id).drawn_rect = drawn_rect;
}

gfx::Rect SoftwareRenderer::GetRenderPassBackingDrawnRect(
    const AggregatedRenderPassId& render_pass_id) const {
  auto it = render_pass_bitmaps_.find(render_pass_id);
  if (it != render_pass_bitmaps_.end()) {
    return it->second.drawn_rect;
  } else {
    // DirectRenderer can call this before it has allocated a render pass
    // backing if this is the first contiguous frame we're seeing
    // |render_pass_id|. This can happen because it calculates the render pass
    // scissor rect before it actually allocates the backing.
    return gfx::Rect();
  }
}

}  // namespace viz
