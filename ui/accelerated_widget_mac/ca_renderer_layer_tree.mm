// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/accelerated_widget_mac/ca_renderer_layer_tree.h"

#import <AVFoundation/AVFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreMedia/CoreMedia.h>
#include <CoreVideo/CoreVideo.h>
#include <GLES2/gl2extchromium.h>

#include <array>
#include <cmath>
#include <utility>

#include "base/apple/foundation_util.h"
#include "base/apple/scoped_cftyperef.h"
#include "base/command_line.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/strings/sys_string_conversions.h"
#include "base/trace_event/trace_event.h"
#include "components/metal_util/hdr_copier_layer.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/cocoa/animation_utils.h"
#include "ui/base/cocoa/ca_backdrop_filter_api.h"
#include "ui/base/ui_base_switches.h"
#include "ui/gfx/geometry/dip_util.h"
#include "ui/gfx/geometry/rrect_f.h"
#include "ui/gfx/hdr_metadata.h"
#include "ui/gfx/hdr_metadata_mac.h"
#include "ui/gfx/mac/io_surface.h"
#include "ui/gfx/tone_map_util.h"
#include "ui/gl/ca_renderer_layer_params.h"

namespace ui {

// Transitioning between AVSampleBufferDisplayLayer and CALayer with IOSurface
// contents can cause flickering.
// https://crbug.com/1441762
BASE_FEATURE(kFullscreenLowPowerBackdropMac, base::FEATURE_DISABLED_BY_DEFAULT);

namespace {

#if BUILDFLAG(IS_MAC)
// Show borders around RenderPassDrawQuad CALayers. which is the output of a
// non-root render pass.
BASE_FEATURE(kShowMacRenderPassDrawQuadBorders,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif

// Use the CALayer contentsHeadroom attribute, if available.
BASE_FEATURE(kUseCALayerContentsHeadroom, base::FEATURE_ENABLED_BY_DEFAULT);

bool UseCALayerContentsHeadroom() {
  if (@available(macOS 26, iOS 26, *)) {
    static bool feature_enabled =
        base::FeatureList::IsEnabled(kUseCALayerContentsHeadroom);
    return feature_enabled;
  }
  return false;
}

// Computes the CALayer `cornerRadius` (in `rrect` units) and `maskedCorners`
// for `rrect` if it can be represented natively by CALayer (no rounded corners,
// uniform circular corners on all 4 corners, or a single uniform circular
// radius on a subset of corners with the remaining corners square). Returns
// false if `rrect` has elliptical corners or multiple distinct non-zero corner
// radii.
bool GetCALayerCornerRadius(const gfx::RRectF& rrect,
                            float* corner_radius,
                            CACornerMask* corner_mask) {
  if (rrect.GetType() <= gfx::RRectF::Type::kSingle) {
    *corner_radius = rrect.GetSimpleRadius();
    *corner_mask = kCALayerMinXMinYCorner | kCALayerMaxXMinYCorner |
                   kCALayerMaxXMaxYCorner | kCALayerMinXMaxYCorner;
    return true;
  }

  // Note that corners are already flipped for Apple "Y = 0 is the bottom of the
  // screen" coordinate system. This makes the RRect corner names misleading.
  using Corner = gfx::RRectF::Corner;
  static constexpr std::pair<Corner, CACornerMask> kCorners[] = {
      {Corner::kUpperLeft, kCALayerMinXMinYCorner},
      {Corner::kUpperRight, kCALayerMaxXMinYCorner},
      {Corner::kLowerRight, kCALayerMaxXMaxYCorner},
      {Corner::kLowerLeft, kCALayerMinXMaxYCorner},
  };
  float uniform_radius = 0.0f;
  CACornerMask masked_corners = 0;
  for (const auto& [corner, mask] : kCorners) {
    const gfx::Vector2dF radii = rrect.GetCornerRadii(corner);
    if (radii.x() != radii.y()) {
      return false;
    }
    if (radii.x() > 0.0f) {
      if (uniform_radius > 0.0f && uniform_radius != radii.x()) {
        return false;
      }
      uniform_radius = radii.x();
      masked_corners |= mask;
    }
  }
  *corner_radius = uniform_radius;
  *corner_mask = masked_corners;
  return true;
}

// Applies hardware `cornerRadius` and `maskedCorners` to `layer` if `rrect` can
// be represented natively by CALayer. Returns false (leaving `layer` unchanged)
// otherwise. See GetCALayerCornerRadius().
bool ApplyCornerRadiusToCALayer(CALayer* layer,
                                const gfx::RRectF& rrect,
                                float scale_factor) {
  float corner_radius = 0.0f;
  CACornerMask corner_mask = 0;
  if (!GetCALayerCornerRadius(rrect, &corner_radius, &corner_mask)) {
    return false;
  }
  layer.cornerRadius = corner_radius / scale_factor;
  layer.maskedCorners = corner_mask;
  return true;
}

// Clips CALayer `layer`'s to `rrect` using `scale_factor`. Sets all clipping,
// transform, and corner properties necessary to ensure a correct clip.
//
// Fails on any `rrect` which is not compatible with CALayer's rendering
// capabilities (this should have been detected earlier and sent through a
// different rendering pathway).
void ClipCALayerToRRectF(CALayer* layer,
                         const gfx::RRectF& rrect,
                         float scale_factor) {
  // Do common configuration regardless of RRectF type.
  gfx::RectF dip_rounded_corner_bounds = gfx::RectF(rrect.rect());
  dip_rounded_corner_bounds.Scale(1 / scale_factor);
  layer.masksToBounds = true;
  layer.position =
      CGPointMake(dip_rounded_corner_bounds.x(), dip_rounded_corner_bounds.y());
  layer.bounds = CGRectMake(0, 0, dip_rounded_corner_bounds.width(),
                            dip_rounded_corner_bounds.height());
  layer.sublayerTransform = CATransform3DMakeTranslation(
      -dip_rounded_corner_bounds.x(), -dip_rounded_corner_bounds.y(), 0);

  CHECK(ApplyCornerRadiusToCALayer(layer, rrect, scale_factor));
}

base::apple::ScopedCFTypeRef<CGPathRef> CreatePathForRRect(gfx::RRectF rrect,
                                                           float scale_factor) {
  if (scale_factor > 0.0f && scale_factor != 1.0f) {
    rrect.Scale(1.0f / scale_factor);
  }
  const CGFloat w = rrect.rect().width();
  const CGFloat h = rrect.rect().height();

  base::apple::ScopedCFTypeRef<CGMutablePathRef> path(CGPathCreateMutable());
  if (rrect.GetType() == gfx::RRectF::Type::kOval) {
    CGPathAddEllipseInRect(path.get(), nullptr, CGRectMake(0, 0, w, h));
    return base::apple::ScopedCFTypeRef<CGPathRef>(path.release());
  }

  const auto ul = rrect.GetCornerRadii(gfx::RRectF::Corner::kUpperLeft);
  const auto ur = rrect.GetCornerRadii(gfx::RRectF::Corner::kUpperRight);
  const auto lr = rrect.GetCornerRadii(gfx::RRectF::Corner::kLowerRight);
  const auto ll = rrect.GetCornerRadii(gfx::RRectF::Corner::kLowerLeft);

  // Magic constant for cubic Bezier approximation of a quarter ellipse.
  // k = 4/3 * (sqrt(2) - 1)
  constexpr CGFloat k = 0.5522847498307933984022516322796;

  // Start at upper-left corner end (beginning of top horizontal segment).
  CGPathMoveToPoint(path.get(), nullptr, ul.x(), 0);

  // Top edge and upper-right corner.
  CGPathAddLineToPoint(path.get(), nullptr, w - ur.x(), 0);
  if (ur.x() > 0 && ur.y() > 0) {
    CGPathAddCurveToPoint(path.get(), nullptr, w - (1.0 - k) * ur.x(), 0, w,
                          (1.0 - k) * ur.y(), w, ur.y());
  }

  // Right edge and lower-right corner.
  CGPathAddLineToPoint(path.get(), nullptr, w, h - lr.y());
  if (lr.x() > 0 && lr.y() > 0) {
    CGPathAddCurveToPoint(path.get(), nullptr, w, h - (1.0 - k) * lr.y(),
                          w - (1.0 - k) * lr.x(), h, w - lr.x(), h);
  }

  // Bottom edge and lower-left corner.
  CGPathAddLineToPoint(path.get(), nullptr, ll.x(), h);
  if (ll.x() > 0 && ll.y() > 0) {
    CGPathAddCurveToPoint(path.get(), nullptr, (1.0 - k) * ll.x(), h, 0,
                          h - (1.0 - k) * ll.y(), 0, h - ll.y());
  }

  // Left edge and upper-left corner.
  CGPathAddLineToPoint(path.get(), nullptr, 0, ul.y());
  if (ul.x() > 0 && ul.y() > 0) {
    CGPathAddCurveToPoint(path.get(), nullptr, 0, (1.0 - k) * ul.y(),
                          (1.0 - k) * ul.x(), 0, ul.x(), 0);
  }

  CGPathCloseSubpath(path.get());
  return base::apple::ScopedCFTypeRef<CGPathRef>(path.release());
}

class ComparatorSkColor4f {
 public:
  bool operator()(const SkColor4f& a, const SkColor4f& b) const {
    return std::tie(a.fR, a.fG, a.fB, a.fA) < std::tie(b.fR, b.fG, b.fB, b.fA);
  }
};

// This will enqueue |io_surface| to be drawn by |av_layer|. This will
// retain |cv_pixel_buffer| until it is no longer being displayed.
bool AVSampleBufferDisplayLayerEnqueueCVPixelBuffer(
    AVSampleBufferDisplayLayer* av_layer,
    CVPixelBufferRef cv_pixel_buffer) {
  base::apple::ScopedCFTypeRef<CMVideoFormatDescriptionRef> video_info;
  OSStatus os_status = CMVideoFormatDescriptionCreateForImageBuffer(
      nullptr, cv_pixel_buffer, video_info.InitializeInto());
  if (os_status != noErr) {
    LOG(ERROR) << "CMVideoFormatDescriptionCreateForImageBuffer failed with "
               << os_status;
    return false;
  }

  // The frame time doesn't matter because we will specify to display
  // immediately.
  CMTime frame_time = CMTimeMake(0, 1);
  CMSampleTimingInfo timing_info = {frame_time, frame_time, kCMTimeInvalid};

  base::apple::ScopedCFTypeRef<CMSampleBufferRef> sample_buffer;
  os_status = CMSampleBufferCreateForImageBuffer(
      nullptr, cv_pixel_buffer, YES, nullptr, nullptr, video_info.get(),
      &timing_info, sample_buffer.InitializeInto());
  if (os_status != noErr) {
    LOG(ERROR) << "CMSampleBufferCreateForImageBuffer failed with "
               << os_status;
    return false;
  }

  // Specify to display immediately via the sample buffer attachments.
  CFArrayRef attachments = CMSampleBufferGetSampleAttachmentsArray(
      sample_buffer.get(), /*createIfNecessary=*/YES);
  if (!attachments) {
    LOG(ERROR) << "CMSampleBufferGetSampleAttachmentsArray failed";
    return false;
  }
  if (CFArrayGetCount(attachments) < 1) {
    LOG(ERROR) << "CMSampleBufferGetSampleAttachmentsArray result was empty";
    return false;
  }
  CFMutableDictionaryRef attachments_dictionary =
      reinterpret_cast<CFMutableDictionaryRef>(
          const_cast<void*>(CFArrayGetValueAtIndex(attachments, 0)));
  if (!attachments_dictionary) {
    LOG(ERROR) << "Failed to get attachments dictionary";
    return false;
  }
  CFDictionarySetValue(attachments_dictionary,
                       kCMSampleAttachmentKey_DisplayImmediately,
                       kCFBooleanTrue);

  AVQueuedSampleBufferRenderingStatus status;
  NSError* error;
  if (@available(macOS 14, iOS 17, *)) {
    AVSampleBufferVideoRenderer* renderer = av_layer.sampleBufferRenderer;
    [renderer enqueueSampleBuffer:sample_buffer.get()];
    status = renderer.status;
    error = renderer.error;
  } else {
    [av_layer enqueueSampleBuffer:sample_buffer.get()];
    status = av_layer.status;
    error = av_layer.error;
  }

  switch (status) {
    case AVQueuedSampleBufferRenderingStatusUnknown:
      LOG(ERROR) << "AVSampleBufferDisplayLayer has status unknown, but should "
                    "be rendering.";
      return false;
    case AVQueuedSampleBufferRenderingStatusFailed:
      LOG(ERROR) << "AVSampleBufferDisplayLayer has status failed, error: "
                 << base::SysNSStringToUTF8(error.description);
      return false;
    case AVQueuedSampleBufferRenderingStatusRendering:
      break;
  }

  return true;
}

// This will enqueue |io_surface| to be drawn by |av_layer| by wrapping
// |io_surface| in a CVPixelBuffer. This will increase the in-use count
// of and retain |io_surface| until it is no longer being displayed.
bool AVSampleBufferDisplayLayerEnqueueIOSurface(
    AVSampleBufferDisplayLayer* av_layer,
    IOSurfaceRef io_surface,
    const gfx::ColorSpace& io_surface_color_space,
    const gfx::HDRMetadata& hdr_metadata) {
  CVReturn cv_return = kCVReturnSuccess;

  base::apple::ScopedCFTypeRef<CVPixelBufferRef> cv_pixel_buffer;
  cv_return = CVPixelBufferCreateWithIOSurface(
      nullptr, io_surface, /*pixelBufferAttributes=*/nullptr,
      cv_pixel_buffer.InitializeInto());
  if (cv_return != kCVReturnSuccess) {
    LOG(ERROR) << "CVPixelBufferCreateWithIOSurface failed with " << cv_return;
    return false;
  }

  if (io_surface_color_space.GetPrimaryID() ==
          gfx::ColorSpace::PrimaryID::BT2020 &&
      io_surface_color_space.GetMatrixID() ==
          gfx::ColorSpace::MatrixID::BT2020_NCL &&
      (io_surface_color_space.GetTransferID() ==
           gfx::ColorSpace::TransferID::PQ ||
       io_surface_color_space.GetTransferID() ==
           gfx::ColorSpace::TransferID::HLG)) {
    CVBufferSetAttachment(cv_pixel_buffer.get(),
                          kCVImageBufferColorPrimariesKey,
                          kCVImageBufferColorPrimaries_ITU_R_2020,
                          kCVAttachmentMode_ShouldPropagate);
    CVBufferSetAttachment(cv_pixel_buffer.get(), kCVImageBufferYCbCrMatrixKey,
                          kCVImageBufferYCbCrMatrix_ITU_R_2020,
                          kCVAttachmentMode_ShouldPropagate);

    switch (io_surface_color_space.GetTransferID()) {
      case gfx::ColorSpace::TransferID::HLG:
        CVBufferSetAttachment(cv_pixel_buffer.get(),
                              kCVImageBufferTransferFunctionKey,
                              kCVImageBufferTransferFunction_ITU_R_2100_HLG,
                              kCVAttachmentMode_ShouldPropagate);
        CVBufferSetAttachment(cv_pixel_buffer.get(),
                              kCVImageBufferAmbientViewingEnvironmentKey,
                              gfx::GenerateAmbientViewingEnvironment().get(),
                              kCVAttachmentMode_ShouldPropagate);
        break;
      case gfx::ColorSpace::TransferID::PQ:
        CVBufferSetAttachment(cv_pixel_buffer.get(),
                              kCVImageBufferTransferFunctionKey,
                              kCVImageBufferTransferFunction_SMPTE_ST_2084_PQ,
                              kCVAttachmentMode_ShouldPropagate);
        CVBufferSetAttachment(cv_pixel_buffer.get(),
                              kCVImageBufferMasteringDisplayColorVolumeKey,
                              gfx::GenerateMasteringDisplayColorVolume(
                                  hdr_metadata, /*fallback_to_defaults=*/true)
                                  .get(),
                              kCVAttachmentMode_ShouldPropagate);
        CVBufferSetAttachment(
            cv_pixel_buffer.get(), kCVImageBufferContentLightLevelInfoKey,
            gfx::GenerateContentLightLevelInfo(hdr_metadata).get(),
            kCVAttachmentMode_ShouldPropagate);
        break;
      default:
        break;
    }
  }

  return AVSampleBufferDisplayLayerEnqueueCVPixelBuffer(av_layer,
                                                        cv_pixel_buffer.get());
}

CATransform3D ToCATransform3D(const gfx::Transform& t) {
  return CATransform3D{
      t.rc(0, 0), t.rc(1, 0), t.rc(2, 0), t.rc(3, 0),  //
      t.rc(0, 1), t.rc(1, 1), t.rc(2, 1), t.rc(3, 1),  //
      t.rc(0, 2), t.rc(1, 2), t.rc(2, 2), t.rc(3, 2),  //
      t.rc(0, 3), t.rc(1, 3), t.rc(2, 3), t.rc(3, 3)   //
  };
}

}  // namespace

class CARendererLayerTree::SolidColorContents
    : public base::RefCounted<CARendererLayerTree::SolidColorContents> {
 public:
  static scoped_refptr<SolidColorContents> Get(SkColor4f color);
  id GetContents() const;
  IOSurfaceRef GetIOSurfaceRef() const;

 private:
  friend class base::RefCounted<SolidColorContents>;

  SolidColorContents(SkColor4f color,
                     base::apple::ScopedCFTypeRef<IOSurfaceRef> io_surface);
  ~SolidColorContents();

  using Map = std::map<SkColor4f,
                       CARendererLayerTree::SolidColorContents*,
                       ComparatorSkColor4f>;
  static Map* GetMap();

  const SkColor4f color_;
  base::apple::ScopedCFTypeRef<IOSurfaceRef> io_surface_;
};

// static
scoped_refptr<CARendererLayerTree::SolidColorContents>
CARendererLayerTree::SolidColorContents::Get(SkColor4f color) {
  const int kSolidColorContentsSize = 16;

  auto* map = GetMap();
  auto found = map->find(color);
  if (found != map->end())
    return found->second;

  const gfx::Size size(kSolidColorContentsSize, kSolidColorContentsSize);
  viz::SharedImageFormat si_format = viz::SinglePlaneFormat::kBGRA_8888;
  SkColorType color_type = kBGRA_8888_SkColorType;
  gfx::ColorSpace color_space = gfx::ColorSpace::CreateSRGB();

  // Use P3 for non-sRGB solid colors, because that is likely the tile
  // rasterization color space.
  // https://crbug.com/1376717
  if (!color.fitsInBytes()) {
    color_space = gfx::ColorSpace::CreateDisplayP3D65();
  }

  base::apple::ScopedCFTypeRef<IOSurfaceRef> io_surface =
      CreateIOSurface(size, si_format);
  if (!io_surface)
    return nullptr;
  IOSurfaceSetColorSpace(io_surface.get(), color_space);

  {
    size_t bytes_per_row =
        IOSurfaceGetBytesPerRowOfPlane(io_surface.get(), /*planeIndex=*/0);
    IOSurfaceLock(io_surface.get(), /*options=*/0, /*seed=*/nullptr);
    char* base_address =
        reinterpret_cast<char*>(IOSurfaceGetBaseAddress(io_surface.get()));
    SkImageInfo info =
        SkImageInfo::Make(size.width(), size.height(), color_type,
                          kPremul_SkAlphaType, color_space.ToSkColorSpace());
    auto canvas = SkCanvas::MakeRasterDirect(info, base_address, bytes_per_row);
    CHECK(canvas, base::NotFatalUntil::M163);
    canvas->clear(color);

    IOSurfaceUnlock(io_surface.get(), /*options=*/0, /*seed=*/nullptr);
  }
  return new SolidColorContents(color, io_surface);
}

id CARendererLayerTree::SolidColorContents::GetContents() const {
  return (__bridge id)io_surface_.get();
}

IOSurfaceRef CARendererLayerTree::SolidColorContents::GetIOSurfaceRef() const {
  return io_surface_.get();
}

CARendererLayerTree::SolidColorContents::SolidColorContents(
    SkColor4f color,
    base::apple::ScopedCFTypeRef<IOSurfaceRef> io_surface)
    : color_(color), io_surface_(std::move(io_surface)) {
  auto* map = GetMap();
  CHECK(map->find(color_) == map->end(), base::NotFatalUntil::M163);
  map->insert(std::make_pair(color_, this));
}

CARendererLayerTree::SolidColorContents::~SolidColorContents() {
  auto* map = GetMap();
  auto found = map->find(color_);
  CHECK(found != map->end(), base::NotFatalUntil::M163);
  CHECK(found->second == this, base::NotFatalUntil::M163);
  map->erase(color_);
}

// static
CARendererLayerTree::SolidColorContents::Map*
CARendererLayerTree::SolidColorContents::GetMap() {
  static base::NoDestructor<Map> map;
  return map.get();
}

CARendererLayerTree::CARendererLayerTree(
    bool allow_av_sample_buffer_display_layer,
    bool allow_solid_color_layers,
    id<MTLDevice> metal_device)
    : allow_av_sample_buffer_display_layer_(
          allow_av_sample_buffer_display_layer),
      allow_solid_color_layers_(allow_solid_color_layers),
      metal_device_(metal_device) {}
CARendererLayerTree::~CARendererLayerTree() = default;

bool CARendererLayerTree::ScheduleCALayer(const CARendererLayerParams& params) {
  if (has_committed_) {
    DLOG(ERROR) << "ScheduleCALayer called after CommitScheduledCALayers.";
    return false;
  }
  if (!params.backdrop_filters.empty()) {
    // In Viz/CSS, a RenderPassDrawQuad's opacity applies to the combined
    // (filtered backdrop + foreground content) group as a whole. Here the
    // quad is split into two sibling CALayers (a CABackdropLayer and a
    // foreground content CALayer): setting `opacity` on the foreground layer
    // only fades the foreground, setting it on both blends them sequentially
    // rather than as a group, and wrapping them in an isolated group layer
    // (allowsGroupOpacity) would prevent CABackdropLayer from sampling the
    // backdrop behind the group. Viz overlay promotion must reject non-unit
    // opacity before reaching here.
    CHECK_EQ(params.opacity, 1.0f);
  }
  return root_layer_.AddContentLayer(params);
}

void CARendererLayerTree::CommitScheduledCALayers(
    CALayer* superlayer,
    std::unique_ptr<CARendererLayerTree> old_tree,
    const gfx::Size& pixel_size,
    float scale_factor) {
  TRACE_EVENT0("gpu", "CARendererLayerTree::CommitScheduledCALayers");
  scale_factor_ = scale_factor;

  // The CALayerTree optimization reuses the matched CALayer from the previous.
  MatchLayersToOldTree(old_tree.get());

  root_layer_.CommitToCA(superlayer, pixel_size);
  // If there are any extra CALayers in |old_tree| that were not stolen by this
  // tree, they will be removed from the CALayer tree in this deallocation.
  old_tree.reset();
  has_committed_ = true;
}

void CARendererLayerTree::MatchLayersToOldTree(CARendererLayerTree* old_tree) {
  if (!old_tree)
    return;
  CHECK(old_tree->has_committed_, base::NotFatalUntil::M163);

  // Match the root layer.
  if (old_tree->scale_factor_ != scale_factor_)
    return;

  DCHECK(ca_layer_map_.empty()) << "ca_layer_map_ is not empty.";

  root_layer_.old_layer_ =
      old_tree->root_layer_.weak_factory_for_new_layer_.GetWeakPtr();

  int layer_order = 0;
  int last_old_layer_order;
  for (auto& clip_and_sorting_layer : root_layer_.clip_and_sorting_layers_) {
    for (auto& transform_layer : clip_and_sorting_layer.transform_layers_) {
      for (auto& content_layer : transform_layer.content_layers_) {
        content_layer.UpdateMapAndMatchOldLayers(
            old_tree->ca_layer_map_, layer_order, last_old_layer_order);
      }
    }
  }

  // Try to match unused old layers to saving reallocation of CALayer even
  // though the IOSurface will be different.
  root_layer_.CALayerFallBack();
}

void CARendererLayerTree::ContentLayer::UpdateMapAndMatchOldLayers(
    CALayerMap& old_ca_layer_map,
    int& layer_order,
    int& last_old_layer_order) {
  IOSurfaceRef io_surface_ref = io_surface_.get();

  if (!io_surface_ref)
    return;

  // Add this ContentLayer to the map for this tree.
  tree()->ca_layer_map_.insert(
      std::make_pair(io_surface_ref, weak_factory_for_new_layer_.GetWeakPtr()));

  layer_order_ = ++layer_order;

  // Find a matched io surface from the old tree.
  auto it = old_ca_layer_map.find(io_surface_ref);
  if (it == old_ca_layer_map.end())
    return;

  auto matched_content_layer = it->second;

  // Should we try multimap for the same IOSurface used twice in the old tree?
  if (matched_content_layer->ca_layer_used_)
    return;

  TransformLayer* matched_transform_layer =
      matched_content_layer->parent_layer_;
  ClipAndSortingLayer* matched_clip_layer =
      matched_transform_layer->parent_layer_;

  // If the parent is different, the superlayer must have changed. It should be
  // removed from its superlayer and inserted back to the new superlayer in
  // CommitToCa().

  // clip_and_sorting_layer
  if (!parent_layer_->parent_layer_->old_layer_) {
    if (!matched_clip_layer->ca_layer_used_) {
      // Use this clip_and_sorting_layer as an old layer.
      parent_layer_->parent_layer_->old_layer_ =
          matched_clip_layer->weak_factory_for_new_layer_.GetWeakPtr();
      matched_clip_layer->ca_layer_used_ = true;
    } else {
      [matched_transform_layer->ca_layer_ removeFromSuperlayer];
    }
  }

  // transform_layer
  if (!parent_layer_->old_layer_) {
    if (!matched_transform_layer->ca_layer_used_) {
      // Use this clip_and_sorting_layer as an old layer.
      parent_layer_->old_layer_ =
          matched_transform_layer->weak_factory_for_new_layer_.GetWeakPtr();
      matched_transform_layer->ca_layer_used_ = true;
    } else {
      [matched_content_layer->ca_layer_ removeFromSuperlayer];
    }
  }

  if (matched_clip_layer != parent_layer_->parent_layer_->old_layer_.get()) {
    [matched_transform_layer->ca_layer_ removeFromSuperlayer];
  }

  if (matched_transform_layer != parent_layer_->old_layer_.get()) {
    [matched_content_layer->ca_layer_ removeFromSuperlayer];
  } else if (matched_content_layer->layer_order_ < last_old_layer_order) {
    // For the content layers with the same superlayer, if the order changes.
    // this matched old layer should be removed from its superlayer first.
    [matched_content_layer->ca_layer_ removeFromSuperlayer];
    [matched_transform_layer->ca_layer_ removeFromSuperlayer];
    [matched_clip_layer->clipping_ca_layer_ removeFromSuperlayer];
  }

  // This is the one to be used as an old layer.
  old_layer_ = matched_content_layer;
  old_layer_->ca_layer_used_ = true;
  last_old_layer_order = matched_content_layer->layer_order_;

  // Debug print
  std::string str;
  if (matched_transform_layer->ca_layer_.superlayer == nil) {
    str = ", transform layer's superlayer has changed";
  }
  if (matched_content_layer->ca_layer_.superlayer == nil) {
    str = ",  clip layer's superlayer has changed ";
  }
}

void CARendererLayerTree::RootLayer::CALayerFallBack() {
  if (old_layer_) {
    auto old_layer_child_it = old_layer_->clip_and_sorting_layers_.begin();
    for (auto& child : clip_and_sorting_layers_) {
      if (child.old_layer_) {
        // Remove any children of `old_layer_` that appear before
        // `child.old_layer_`. They may be re-parented (in the case of
        // transposed content), or removed entirely.
        while (old_layer_child_it !=
               old_layer_->clip_and_sorting_layers_.end()) {
          auto* old_layer_child = &(*old_layer_child_it);
          if (child.old_layer_.get() == old_layer_child) {
            ++old_layer_child_it;
            break;
          }
          [old_layer_child->clipping_ca_layer_ removeFromSuperlayer];
          ++old_layer_child_it;
        }
      } else {
        // If `child.old_layer_` is unset, then set it to the next child of
        // `old_layer_` (if it exists and has not been taken).
        if (old_layer_child_it != old_layer_->clip_and_sorting_layers_.end()) {
          if (!old_layer_child_it->ca_layer_used_) {
            child.old_layer_ =
                old_layer_child_it->weak_factory_for_new_layer_.GetWeakPtr();
            ++old_layer_child_it;
          } else {
            // keep the current |old_layer_child_it|.
          }
        }
      }

      child.CALayerFallBack();
    }
  } else {
    for (auto& child : clip_and_sorting_layers_)
      child.CALayerFallBack();
  }
}

void CARendererLayerTree::ClipAndSortingLayer::CALayerFallBack() {
  if (old_layer_) {
    auto old_layer_child_it = old_layer_->transform_layers_.begin();
    for (auto& child : transform_layers_) {
      if (child.old_layer_) {
        // Remove any children of `old_layer_` that appear before
        // `child.old_layer_`. They may be re-parented (in the case of
        // transposed content), or removed entirely.
        while (old_layer_child_it != old_layer_->transform_layers_.end()) {
          auto* old_layer_child = &(*old_layer_child_it);
          if (child.old_layer_.get() == old_layer_child) {
            ++old_layer_child_it;
            break;
          }
          [old_layer_child->ca_layer_ removeFromSuperlayer];
          ++old_layer_child_it;
        }
      } else {
        // If `child.old_layer_` is unset, then set it to the next child of
        // `old_layer_` (if it exists and has not been taken).
        if (old_layer_child_it != old_layer_->transform_layers_.end()) {
          if (!old_layer_child_it->ca_layer_used_) {
            child.old_layer_ =
                old_layer_child_it->weak_factory_for_new_layer_.GetWeakPtr();
            ++old_layer_child_it;
          } else {
            // keep the current |old_layer_child_it|.
          }
        }
      }

      child.CALayerFallBack();
    }
  } else {
    for (auto& child : transform_layers_)
      child.CALayerFallBack();
  }
}

void CARendererLayerTree::TransformLayer::CALayerFallBack() {
  if (old_layer_) {
    auto old_layer_child_it = old_layer_->content_layers_.begin();
    for (auto& child : content_layers_) {
      if (child.old_layer_) {
        // Remove any children of `old_layer_` that appear before
        // `child.old_layer_`. They may be re-parented (in the case of
        // transposed content), or removed entirely.
        while (old_layer_child_it != old_layer_->content_layers_.end()) {
          auto* old_layer_child = &(*old_layer_child_it);
          if (child.old_layer_.get() == old_layer_child) {
            ++old_layer_child_it;
            break;
          }
          [old_layer_child->ca_layer_ removeFromSuperlayer];
          ++old_layer_child_it;
        }
      } else {
        // If `child.old_layer_` is unset, then set it to the next child of
        // `old_layer_` (if it exists and has not been taken).
        if (old_layer_child_it != old_layer_->content_layers_.end()) {
          if (!old_layer_child_it->ca_layer_used_) {
            child.old_layer_ =
                old_layer_child_it->weak_factory_for_new_layer_.GetWeakPtr();
            ++old_layer_child_it;
          } else {
            // keep the current |old_layer_child_it|.
          }
        }
      }
    }
  }
}

bool CARendererLayerTree::RootLayer::WantsFullscreenLowPowerBackdrop() const {
  if (!base::FeatureList::IsEnabled(kFullscreenLowPowerBackdropMac)) {
    return false;
  }

  bool found_video_layer = false;
  for (auto& clip_layer : clip_and_sorting_layers_) {
    for (auto& transform_layer : clip_layer.transform_layers_) {
      for (auto& content_layer : transform_layer.content_layers_) {
        // Detached mode requires that no layers be on top of the video layer.
        if (found_video_layer)
          return false;

        // See if this is the video layer.
        if (content_layer.type_ == CALayerType::kVideo) {
          found_video_layer = true;
          if (!transform_layer.transform_.IsPositiveScaleOrTranslation())
            return false;
          if (content_layer.opacity_ != 1)
            return false;
          continue;
        }

        // If we haven't found the video layer yet, make sure everything is
        // solid black or transparent
        if (content_layer.io_surface_)
          return false;
        if (content_layer.background_color_ != SkColors::kBlack &&
            content_layer.background_color_ != SkColors::kTransparent) {
          return false;
        }
      }
    }
  }
  return found_video_layer;
}

void CARendererLayerTree::RootLayer::DowngradeAVLayersToCALayers() {
  for (auto& clip_layer : clip_and_sorting_layers_) {
    for (auto& transform_layer : clip_layer.transform_layers_) {
      for (auto& content_layer : transform_layer.content_layers_) {
        if (content_layer.type_ == CALayerType::kVideo &&
            content_layer.video_type_can_downgrade_) {
          content_layer.type_ = CALayerType::kDefault;
        }
      }
    }
  }
}

id CARendererLayerTree::ContentsForSolidColorForTesting(SkColor4f color) {
  return SolidColorContents::Get(color)->GetContents();
}

IOSurfaceRef CARendererLayerTree::GetContentIOSurface() const {
  size_t clip_count = root_layer_.clip_and_sorting_layers_.size();
  if (clip_count != 1) {
    DLOG(ERROR) << "Can only return contents IOSurface when there is 1 "
                << "ClipAndSortingLayer, there are " << clip_count << ".";
    return nullptr;
  }
  const ClipAndSortingLayer& clip_and_sorting =
      root_layer_.clip_and_sorting_layers_.front();
  size_t transform_count = clip_and_sorting.transform_layers_.size();
  if (transform_count != 1) {
    DLOG(ERROR) << "Can only return contents IOSurface when there is 1 "
                << "TransformLayer, there are " << transform_count << ".";
    return nullptr;
  }
  const TransformLayer& transform = clip_and_sorting.transform_layers_.front();
  size_t content_count = transform.content_layers_.size();
  if (content_count != 1) {
    DLOG(ERROR) << "Can only return contents IOSurface when there is 1 "
                << "ContentLayer, there are " << transform_count << ".";
    return nullptr;
  }
  const ContentLayer& content = transform.content_layers_.front();
  return content.io_surface_.get();
}

CARendererLayerTree::RootLayer::RootLayer(CARendererLayerTree* tree)
    : tree_(tree) {}

// Note that for all destructors, the the CALayer will have been reset to nil if
// another layer has taken it.
CARendererLayerTree::RootLayer::~RootLayer() {
  [ca_layer_ removeFromSuperlayer];
}

CARendererLayerTree::ClipAndSortingLayer::ClipAndSortingLayer(
    RootLayer* parent_layer,
    bool is_clipped,
    gfx::Rect clip_rect,
    gfx::RRectF rounded_corner_bounds_arg,
    unsigned sorting_context_id,
    bool is_singleton_sorting_context)
    : parent_layer_(parent_layer),
      is_clipped_(is_clipped),
      clip_rect_(clip_rect),
      rounded_corner_bounds_(rounded_corner_bounds_arg),
      sorting_context_id_(sorting_context_id),
      is_singleton_sorting_context_(is_singleton_sorting_context) {}

CARendererLayerTree::ClipAndSortingLayer::~ClipAndSortingLayer() {
  [clipping_ca_layer_ removeFromSuperlayer];
  [rounded_corner_ca_layer_ removeFromSuperlayer];
}

CARendererLayerTree::TransformLayer::TransformLayer(
    ClipAndSortingLayer* parent_layer,
    const gfx::Transform& transform)
    : parent_layer_(parent_layer), transform_(transform) {}

CARendererLayerTree::TransformLayer::~TransformLayer() {
  [ca_layer_ removeFromSuperlayer];
}

CARendererLayerTree::ContentLayer::ContentLayer(
    TransformLayer* parent_layer,
    const CARendererLayerParams& params)
    : parent_layer_(parent_layer),
      io_surface_(params.io_surface),
      cv_pixel_buffer_(base::apple::ScopedCFTypeRef<CVPixelBufferRef>()),
      contents_rect_(params.contents_rect),
      rect_(params.rect),
      background_color_(params.background_color),
      io_surface_color_space_(params.io_surface_color_space),
      ca_edge_aa_mask_(0),
      opacity_(params.opacity),
      ca_filter_(params.nearest_neighbor_filter ? kCAFilterNearest
                                                : kCAFilterLinear),
      hdr_metadata_(params.hdr_metadata),
      protected_video_type_(params.protected_video_type),
      is_render_pass_draw_quad_(params.is_render_pass_draw_quad) {
  // On macOS 10.12, solid color layers are not color converted to the output
  // monitor color space, but IOSurface-backed layers are color converted. Note
  // that this is only the case when the CALayers are shared across processes.
  // To make colors consistent across both solid color and IOSurface-backed
  // layers, use a cache of solid-color IOSurfaces as contents. Black and
  // transparent layers must use real colors to be eligible for low power
  // detachment in fullscreen.
  // https://crbug.com/633805
  if (!io_surface_ && !tree()->allow_solid_color_layers_ &&
      background_color_ != SkColors::kBlack &&
      background_color_ != SkColors::kTransparent) {
    solid_color_contents_ = SolidColorContents::Get(background_color_);
    contents_rect_ = gfx::RectF(0, 0, 1, 1);
  }

  // Because the root layer has setGeometryFlipped:YES, there is some ambiguity
  // about what exactly top and bottom mean. This ambiguity is resolved in
  // different ways for solid color CALayers and for CALayers that have content
  // (surprise!). For CALayers with IOSurface content, the top edge in the AA
  // mask refers to what appears as the bottom edge on-screen. For CALayers
  // without content (solid color layers), the top edge in the AA mask is the
  // top edge on-screen.
  // https://crbug.com/567946
  if (params.edge_aa_mask & CALayerEdge::kLayerEdgeLeft) {
    ca_edge_aa_mask_ |= kCALayerLeftEdge;
  }
  if (params.edge_aa_mask & CALayerEdge::kLayerEdgeRight) {
    ca_edge_aa_mask_ |= kCALayerRightEdge;
  }
  if (io_surface_ || solid_color_contents_) {
    if (params.edge_aa_mask & CALayerEdge::kLayerEdgeTop) {
      ca_edge_aa_mask_ |= kCALayerBottomEdge;
    }
    if (params.edge_aa_mask & CALayerEdge::kLayerEdgeBottom) {
      ca_edge_aa_mask_ |= kCALayerTopEdge;
    }
  } else {
    if (params.edge_aa_mask & CALayerEdge::kLayerEdgeTop) {
      ca_edge_aa_mask_ |= kCALayerTopEdge;
    }
    if (params.edge_aa_mask & CALayerEdge::kLayerEdgeBottom) {
      ca_edge_aa_mask_ |= kCALayerBottomEdge;
    }
  }

  // Determine which type of CALayer subclass we should use.
  if (!UseCALayerContentsHeadroom() &&
      metal::ShouldUseHDRCopier(io_surface_.get(), hdr_metadata_,
                                io_surface_color_space_)) {
    type_ = CALayerType::kHDRCopier;
  } else if (io_surface_) {
    // Only allow YUV frames which fill the layer's contents or protected
    // video to be promoted to AV layers.
    if (tree()->allow_av_sample_buffer_display_layer_) {
      if (contents_rect_ == gfx::RectF(0, 0, 1, 1)) {
        const uint32_t pixel_format =
            IOSurfaceGetPixelFormat(io_surface_.get());
        if (gfx::IOSurfacePixelFormatCanDisplayAsAVSampleBuffer(pixel_format)) {
          type_ = CALayerType::kVideo;
          if (gfx::IOSurfacePixelFormatMaxBitsPerComponent(pixel_format) <= 8) {
            video_type_can_downgrade_ = !io_surface_color_space_.IsHDR();
          } else {
            video_type_can_downgrade_ = false;
          }
        }
      }

      if (protected_video_type_ != gfx::ProtectedVideoType::kClear) {
        type_ = CALayerType::kVideo;
        video_type_can_downgrade_ = false;
      }
    }
  }

  if (type_ == CALayerType::kVideo) {
    // If the layer's aspect ratio could be made to match the video's aspect
    // ratio by expanding either dimension by a fractional pixel, do so. The
    // mismatch probably resulted from rounding the dimensions to integers. This
    // works around a macOS bug which breaks detached fullscreen playback of
    // slightly distorted videos (https://crbug.com/792632).
    const auto av_rect(
        cv_pixel_buffer_
            ? gfx::RectF(CVPixelBufferGetWidth(cv_pixel_buffer_.get()),
                         CVPixelBufferGetHeight(cv_pixel_buffer_.get()))
            : gfx::RectF(IOSurfaceGetWidth(io_surface_.get()),
                         IOSurfaceGetHeight(io_surface_.get())));
    const CGFloat av_ratio = av_rect.width() / av_rect.height();
    const CGFloat layer_ratio = rect_.width() / rect_.height();
    const CGFloat ratio_error = av_ratio / layer_ratio;

    if (ratio_error > 1) {
      const float width_correction =
          rect_.width() * ratio_error - rect_.width();
      if (width_correction < 1)
        rect_.Inset(gfx::InsetsF::VH(0, -width_correction / 2));
    } else if (ratio_error < 1) {
      const float height_correction =
          rect_.height() / ratio_error - rect_.height();
      if (height_correction < 1)
        rect_.Inset(gfx::InsetsF::VH(-height_correction / 2, 0));
    }
  }
}

CARendererLayerTree::ContentLayer::ContentLayer(
    TransformLayer* parent_layer,
    const CABackdropFilters& backdrop_filters,
    const gfx::RRectF& backdrop_filter_bounds,
    const std::optional<gfx::RectF>& backdrop_filter_clip)
    : parent_layer_(parent_layer),
      rect_(backdrop_filter_bounds.rect()),
      ca_filter_(kCAFilterLinear),
      type_(CALayerType::kBackdropFilter),
      backdrop_filters_(backdrop_filters),
      backdrop_filter_bounds_(backdrop_filter_bounds),
      backdrop_filter_clip_(backdrop_filter_clip) {}

CARendererLayerTree::ContentLayer::~ContentLayer() {
  [ca_layer_ removeFromSuperlayer];
  ca_layer_.mask = nil;
  [update_indicator_layer_ removeFromSuperlayer];
}

bool CARendererLayerTree::RootLayer::AddContentLayer(
    const CARendererLayerParams& params) {
  bool needs_new_clip_and_sorting_layer = true;

  // In sorting_context_id 0, all quads are listed in back-to-front order.
  // This is accomplished by having the CALayers be siblings of each other.
  // If a quad has a 3D transform, it is necessary to put it in its own sorting
  // context, so that it will not intersect with quads before and after it.
  bool is_singleton_sorting_context =
      !params.sorting_context_id && !params.transform.IsFlat();

  if (!clip_and_sorting_layers_.empty()) {
    ClipAndSortingLayer& current_layer = clip_and_sorting_layers_.back();
    // It is in error to change the clipping settings within a non-zero sorting
    // context. The result will be incorrect layering and intersection.
    if (params.sorting_context_id &&
        current_layer.sorting_context_id_ == params.sorting_context_id &&
        (current_layer.is_clipped_ != params.is_clipped ||
         current_layer.clip_rect_ != params.clip_rect ||
         current_layer.rounded_corner_bounds_ !=
             params.rounded_corner_bounds)) {
      DLOG(ERROR) << "CALayer changed clip inside non-zero sorting context.";
      return false;
    }
    if (!is_singleton_sorting_context &&
        !current_layer.is_singleton_sorting_context_ &&
        current_layer.is_clipped_ == params.is_clipped &&
        current_layer.clip_rect_ == params.clip_rect &&
        current_layer.rounded_corner_bounds_ == params.rounded_corner_bounds &&
        current_layer.sorting_context_id_ == params.sorting_context_id) {
      needs_new_clip_and_sorting_layer = false;
    }
  }
  if (needs_new_clip_and_sorting_layer) {
    clip_and_sorting_layers_.emplace_back(
        this, params.is_clipped, params.clip_rect, params.rounded_corner_bounds,
        params.sorting_context_id, is_singleton_sorting_context);
  }
  clip_and_sorting_layers_.back().AddContentLayer(params);
  return true;
}

void CARendererLayerTree::ClipAndSortingLayer::AddContentLayer(
    const CARendererLayerParams& params) {
  bool needs_new_transform_layer = true;
  if (!transform_layers_.empty()) {
    const TransformLayer& current_layer = transform_layers_.back();
    if (current_layer.transform_ == params.transform)
      needs_new_transform_layer = false;
  }
  if (needs_new_transform_layer)
    transform_layers_.emplace_back(this, params.transform);

  transform_layers_.back().AddContentLayer(params);
}

void CARendererLayerTree::TransformLayer::AddContentLayer(
    const CARendererLayerParams& params) {
  if (!params.backdrop_filters.empty()) {
    gfx::RRectF bounds = params.backdrop_filter_bounds.value_or(
        gfx::RRectF(gfx::RectF(params.rect)));
    content_layers_.emplace_back(this, params.backdrop_filters, bounds,
                                 params.backdrop_filter_clip);
  }
  content_layers_.emplace_back(this, params);
}

void CARendererLayerTree::RootLayer::CommitToCA(CALayer* superlayer,
                                                const gfx::Size& pixel_size) {
  if (old_layer_) {
    CHECK(old_layer_->ca_layer_, base::NotFatalUntil::M163);
    std::swap(ca_layer_, old_layer_->ca_layer_);
  } else {
    ca_layer_ = [[CALayer alloc] init];
    ca_layer_.anchorPoint = CGPointZero;
    superlayer.sublayers = nil;
    [superlayer addSublayer:ca_layer_];
    superlayer.borderWidth = 0;
  }

  DCHECK_EQ(ca_layer_.superlayer, superlayer)
      << "CARendererLayerTree root layer not attached to tree.";

  if (WantsFullscreenLowPowerBackdrop()) {
    // In fullscreen low power mode there exists a single video layer on a
    // solid black background.
    const gfx::RectF bg_rect(
        ScaleSize(gfx::SizeF(pixel_size), 1 / tree_->scale_factor_));
    if (gfx::RectF(ca_layer_.frame) != bg_rect) {
      ca_layer_.frame = bg_rect.ToCGRect();
    }
    if (!ca_layer_.backgroundColor) {
      ca_layer_.backgroundColor = CGColorGetConstantColor(kCGColorBlack);
    }
  } else {
    if (gfx::RectF(ca_layer_.frame) != gfx::RectF()) {
      ca_layer_.frame = CGRectZero;
    }
    if (ca_layer_.backgroundColor) {
      ca_layer_.backgroundColor = nil;
    }
    // We know that we are not in fullscreen low power mode, so there is no
    // power savings (and a slight power cost) to using
    // AVSampleBufferDisplayLayer.
    // https://crbug.com/1143477
    // We also want to minimize our use of AVSampleBufferDisplayLayer because we
    // don't track which video element corresponded to which CALayer, and
    // AVSampleBufferDisplayLayer is not updated with the CATransaction.
    // Combined, these can result in result in videos jumping around.
    // https://crbug.com/923427
    DowngradeAVLayersToCALayers();
  }

  CALayer* last_committed_clip_ca_layer = nullptr;
  for (auto& child_layer : clip_and_sorting_layers_) {
    child_layer.CommitToCA(last_committed_clip_ca_layer);
    last_committed_clip_ca_layer = child_layer.clipping_ca_layer_;
  }
}

void CARendererLayerTree::ClipAndSortingLayer::CommitToCA(
    CALayer* last_committed_clip_ca_layer) {
  CALayer* superlayer = parent_layer_->ca_layer_;
  bool update_is_clipped = true;
  bool update_clip_rect = true;
  if (old_layer_) {
    CHECK(old_layer_->clipping_ca_layer_, base::NotFatalUntil::M163);
    CHECK(old_layer_->rounded_corner_ca_layer_, base::NotFatalUntil::M163);
    std::swap(clipping_ca_layer_, old_layer_->clipping_ca_layer_);
    std::swap(rounded_corner_ca_layer_, old_layer_->rounded_corner_ca_layer_);
    update_is_clipped = old_layer_->is_clipped_ != is_clipped_;
    update_clip_rect =
        update_is_clipped || old_layer_->clip_rect_ != clip_rect_;

  } else {
    clipping_ca_layer_ = [[CALayer alloc] init];
    clipping_ca_layer_.anchorPoint = CGPointZero;

    rounded_corner_ca_layer_ = [[CALayer alloc] init];
    rounded_corner_ca_layer_.anchorPoint = CGPointZero;
    [clipping_ca_layer_ addSublayer:rounded_corner_ca_layer_];
  }

  if (clipping_ca_layer_.superlayer != superlayer) {
    CHECK_EQ(clipping_ca_layer_.superlayer, nil, base::NotFatalUntil::M163);
    if (last_committed_clip_ca_layer == nullptr) {
      [superlayer insertSublayer:clipping_ca_layer_ atIndex:0];
    } else {
      [superlayer insertSublayer:clipping_ca_layer_
                           above:last_committed_clip_ca_layer];
    }
  }

  if (!old_layer_ ||
      old_layer_->rounded_corner_bounds_ != rounded_corner_bounds_) {
    if (!rounded_corner_bounds_.IsEmpty()) {
      ClipCALayerToRRectF(rounded_corner_ca_layer_, rounded_corner_bounds_,
                          tree()->scale_factor_);
    } else {
      rounded_corner_ca_layer_.masksToBounds = false;
      rounded_corner_ca_layer_.position = CGPointZero;
      rounded_corner_ca_layer_.bounds = CGRectZero;
      rounded_corner_ca_layer_.sublayerTransform = CATransform3DIdentity;
      rounded_corner_ca_layer_.cornerRadius = 0;
    }
  }

  DCHECK_EQ(clipping_ca_layer_.superlayer, superlayer)
      << "CARendererLayerTree root layer not attached to tree."
      << "clipping_ca_layer_: " << clipping_ca_layer_
      << " last clilp ca_layer: " << last_committed_clip_ca_layer;

  if (update_is_clipped)
    clipping_ca_layer_.masksToBounds = is_clipped_;

  if (update_clip_rect) {
    if (is_clipped_) {
      gfx::RectF dip_clip_rect = gfx::RectF(clip_rect_);
      dip_clip_rect.Scale(1 / tree()->scale_factor_);
      clipping_ca_layer_.position =
          CGPointMake(dip_clip_rect.x(), dip_clip_rect.y());
      clipping_ca_layer_.bounds =
          CGRectMake(0, 0, dip_clip_rect.width(), dip_clip_rect.height());
      clipping_ca_layer_.sublayerTransform = CATransform3DMakeTranslation(
          -dip_clip_rect.x(), -dip_clip_rect.y(), 0);
    } else {
      clipping_ca_layer_.position = CGPointZero;
      clipping_ca_layer_.bounds = CGRectZero;
      clipping_ca_layer_.sublayerTransform = CATransform3DIdentity;
    }
  }

  CALayer* last_committed_transform_ca_layer = nullptr;
  for (auto& child_layer : transform_layers_) {
    child_layer.CommitToCA(last_committed_transform_ca_layer);
    last_committed_transform_ca_layer = child_layer.ca_layer_;
  }
}

void CARendererLayerTree::TransformLayer::CommitToCA(
    CALayer* last_committed_transform_ca_layer) {
  CALayer* superlayer = parent_layer_->rounded_corner_ca_layer_;
  bool update_transform = true;

  if (old_layer_) {
    CHECK(old_layer_->ca_layer_, base::NotFatalUntil::M163);
    std::swap(ca_layer_, old_layer_->ca_layer_);
    update_transform = old_layer_->transform_ != transform_;
  } else {
    ca_layer_ = [[CATransformLayer alloc] init];
  }

  if (ca_layer_.superlayer != superlayer) {
    CHECK_EQ(ca_layer_.superlayer, nil, base::NotFatalUntil::M163);
    if (last_committed_transform_ca_layer == nullptr) {
      [superlayer insertSublayer:ca_layer_ atIndex:0];
    } else {
      [superlayer insertSublayer:ca_layer_
                           above:last_committed_transform_ca_layer];
    }
  }

  DCHECK_EQ(ca_layer_.superlayer, superlayer)
      << "ca_layer: " << ca_layer_
      << " last transform ca_layer: " << last_committed_transform_ca_layer;

  if (update_transform) {
    gfx::Transform pre_scale;
    gfx::Transform post_scale;
    pre_scale.Scale(1 / tree()->scale_factor_, 1 / tree()->scale_factor_);
    post_scale.Scale(tree()->scale_factor_, tree()->scale_factor_);
    gfx::Transform conjugated_transform = pre_scale * transform_ * post_scale;

    CATransform3D ca_transform = ToCATransform3D(conjugated_transform);
    ca_layer_.transform = ca_transform;
  }

  CALayer* last_committed_content_ca_layer_ = nullptr;
  for (auto& child_layer : content_layers_) {
    child_layer.CommitToCA(last_committed_content_ca_layer_);
    last_committed_content_ca_layer_ = child_layer.ca_layer_;
  }
}

void CARendererLayerTree::ContentLayer::CommitToCA(
    CALayer* last_committed_ca_layer) {
  CALayer* superlayer = parent_layer_->ca_layer_;
  bool update_contents = true;
  bool update_contents_rect = true;
  bool update_rect = true;
  bool update_background_color = true;
  bool update_ca_edge_aa_mask = true;
  bool update_opacity = true;
  bool update_ca_filter = true;
  bool update_backdrop_filter_bounds = true;
  bool update_backdrop_filter = true;

  if (old_layer_ && old_layer_->type_ == type_) {
    CHECK(old_layer_->ca_layer_, base::NotFatalUntil::M163);
    std::swap(ca_layer_, old_layer_->ca_layer_);
    std::swap(av_layer_, old_layer_->av_layer_);
    std::swap(backdrop_mask_ca_layer_, old_layer_->backdrop_mask_ca_layer_);
    update_contents =
        old_layer_->io_surface_ != io_surface_ ||
        old_layer_->io_surface_color_space_ != io_surface_color_space_ ||
        old_layer_->cv_pixel_buffer_ != cv_pixel_buffer_ ||
        old_layer_->solid_color_contents_ != solid_color_contents_ ||
        old_layer_->hdr_metadata_ != hdr_metadata_;
    // If the HDR headroom has changed then the HDRCopierLayer's tone mapping
    // may change, so re-draw this layer.
    if (old_layer_->type_ == CALayerType::kHDRCopier &&
        old_layer_->tree()->display_hdr_headroom_ !=
            tree()->display_hdr_headroom_) {
      update_contents = true;
    }
    update_contents_rect = old_layer_->contents_rect_ != contents_rect_;
    update_rect = old_layer_->rect_ != rect_;
    update_background_color =
        old_layer_->background_color_ != background_color_;
    update_ca_edge_aa_mask = old_layer_->ca_edge_aa_mask_ != ca_edge_aa_mask_;
    update_opacity = old_layer_->opacity_ != opacity_;
    update_ca_filter = old_layer_->ca_filter_ != ca_filter_;
    update_backdrop_filter_bounds =
        old_layer_->backdrop_filter_bounds_ != backdrop_filter_bounds_ ||
        old_layer_->backdrop_filter_clip_ != backdrop_filter_clip_;
    update_backdrop_filter = old_layer_->backdrop_filters_ != backdrop_filters_;
    if (type_ == CALayerType::kVideo) {
      av_layer_.preventsCapture =
          protected_video_type_ != gfx::ProtectedVideoType::kClear;
    }
  } else {
    switch (type_) {
      case CALayerType::kHDRCopier:
        ca_layer_ = metal::MakeHDRCopierLayer();
        break;
      case CALayerType::kVideo:
        av_layer_ = [[AVSampleBufferDisplayLayer alloc] init];
        // Workaround for https://crbug.com/398425794. The documentation for
        // geometryFlipped specifies that "The value of this property does not
        // affect the rendering of the layer’s content." If this is not
        // specified, then AVSampleBufferDisplayLayer, when rendering HDR
        // content that is transformed (by, e.g, a 90 degree rotation), will
        // be flipped vertically.
        av_layer_.geometryFlipped = YES;
        ca_layer_ = av_layer_;
        av_layer_.videoGravity = AVLayerVideoGravityResize;
        if (protected_video_type_ != gfx::ProtectedVideoType::kClear) {
          av_layer_.preventsCapture = true;
        }
        break;
      case CALayerType::kBackdropFilter:
        ca_layer_ = CreateCABackdropLayer();
        ca_layer_.masksToBounds = YES;
        break;
      case CALayerType::kDefault:
        ca_layer_ = [[CALayer alloc] init];
        break;
    }
    ca_layer_.anchorPoint = CGPointZero;
  }

  if (ca_layer_.superlayer != superlayer) {
    CHECK_EQ(ca_layer_.superlayer, nil, base::NotFatalUntil::M163);
    if (last_committed_ca_layer == nullptr) {
      [superlayer insertSublayer:ca_layer_ atIndex:0];
    } else {
      [superlayer insertSublayer:ca_layer_ above:last_committed_ca_layer];
    }
  }

  DCHECK_EQ(ca_layer_.superlayer, superlayer)
      << " last content ca_layer: " << last_committed_ca_layer;

  bool update_anything = update_contents || update_contents_rect ||
                         update_rect || update_background_color ||
                         update_ca_edge_aa_mask || update_opacity ||
                         update_ca_filter || update_backdrop_filter_bounds ||
                         update_backdrop_filter;

  if (update_rect) {
    gfx::RectF dip_rect = gfx::RectF(rect_);
    dip_rect.Scale(1 / tree()->scale_factor_);
    ca_layer_.position = CGPointMake(dip_rect.x(), dip_rect.y());
    ca_layer_.bounds = CGRectMake(0, 0, dip_rect.width(), dip_rect.height());
  }

  if (type_ == CALayerType::kBackdropFilter) {
    CommitBackdropFilterToCA(update_backdrop_filter,
                             update_backdrop_filter_bounds);
  } else {
    CommitContentsToCA(update_contents, update_contents_rect);
  }

  if (update_background_color) {
    CGFloat rgba_color_components[4] = {
        background_color_.fR,
        background_color_.fG,
        background_color_.fB,
        background_color_.fA,
    };
    base::apple::ScopedCFTypeRef<CGColorSpaceRef> color_space(
        CGColorSpaceCreateWithName(kCGColorSpaceExtendedSRGB));
    base::apple::ScopedCFTypeRef<CGColorRef> srgb_background_color(
        CGColorCreate(color_space.get(), rgba_color_components));
    ca_layer_.backgroundColor = srgb_background_color.get();
  }
  if (update_ca_edge_aa_mask) {
    ca_layer_.edgeAntialiasingMask = ca_edge_aa_mask_;
  }
  if (update_opacity) {
    ca_layer_.opacity = opacity_;
  }
  if (update_ca_filter) {
    ca_layer_.magnificationFilter = ca_filter_;
    ca_layer_.minificationFilter = ca_filter_;
  }

  CommitDebugBordersToCA(update_anything);
}

void CARendererLayerTree::ContentLayer::CommitContentsToCA(
    bool update_contents,
    bool update_contents_rect) {
  if (update_contents) {
    switch (type_) {
      case CALayerType::kHDRCopier:
        metal::UpdateHDRCopierLayer(ca_layer_, io_surface_.get(),
                                    tree()->metal_device_,
                                    tree()->display_hdr_headroom_,
                                    io_surface_color_space_, hdr_metadata_);
        break;
      case CALayerType::kVideo: {
        bool result = false;
        if (cv_pixel_buffer_) {
          result = AVSampleBufferDisplayLayerEnqueueCVPixelBuffer(
              av_layer_, cv_pixel_buffer_.get());
          if (!result) {
            LOG(ERROR)
                << "AVSampleBufferDisplayLayerEnqueueCVPixelBuffer failed";
          }
        } else {
          result = AVSampleBufferDisplayLayerEnqueueIOSurface(
              av_layer_, io_surface_.get(), io_surface_color_space_,
              hdr_metadata_);
          if (!result) {
            LOG(ERROR) << "AVSampleBufferDisplayLayerEnqueueIOSurface failed";
          }
        }
        // TODO(ccameron): Recreate the AVSampleBufferDisplayLayer on failure.
        // This is not being done yet, to determine if this happens concurrently
        // with video flickering.
        // https://crbug.com/702369
        break;
      }
      case CALayerType::kDefault:
        if (io_surface_) {
          ca_layer_.contents = (__bridge id)io_surface_.get();
        } else if (solid_color_contents_) {
          ca_layer_.contents = solid_color_contents_->GetContents();
        } else {
          ca_layer_.contents = nil;
        }
        ca_layer_.contentsScale = tree()->scale_factor_;
        break;
      case CALayerType::kBackdropFilter:
        NOTREACHED();
    }

    if (UseCALayerContentsHeadroom()) {
      if (@available(macOS 26, iOS 26, *)) {
        float max_hdr_headroom = gfx::ToneMapUtil::GetMaxHdrHeadroom(
            io_surface_color_space_, hdr_metadata_);
        if (io_surface_color_space_.IsHDR() || max_hdr_headroom > 0.f) {
          // Assume that all HDR content uses the full 4 stops (16x linear)
          // headroom that an XDR display supports. Replace this when an
          // accurate
          // TODO(https://crbug.com/540031280): Accurately track content HDR
          // headroom.
          ca_layer_.contentsHeadroom = 16.f;
          ca_layer_.preferredDynamicRange = CADynamicRangeHigh;
        } else {
          // `contentsHeadroom` 0 leaves the layer's headroom unknown, so
          // Core Animation passes values > 1.0 through to EDR output when
          // the window hosts any extended-range layer. 1.0 pins this layer
          // to SDR white.
          ca_layer_.contentsHeadroom = 1.f;
          ca_layer_.preferredDynamicRange = CADynamicRangeStandard;
        }
      }
    }
  }

  if (update_contents_rect) {
    if (type_ != CALayerType::kVideo) {
      ca_layer_.contentsRect = contents_rect_.ToCGRect();
    }
  }
}

void CARendererLayerTree::ContentLayer::CommitBackdropFilterToCA(
    bool update_backdrop_filter,
    bool update_backdrop_filter_bounds) {
  DCHECK_EQ(type_, CALayerType::kBackdropFilter);
  if (update_backdrop_filter) {
    NSMutableArray* backdrop_filters =
        [NSMutableArray arrayWithCapacity:backdrop_filters_.size()];
    for (const auto& filter : backdrop_filters_) {
      if (const auto* const blur_filter =
              std::get_if<ui::CABackdropBlurFilter>(&filter)) {
        if (blur_filter->blur_radius > 0.0f &&
            std::isfinite(blur_filter->blur_radius)) {
          // `blur_radius` is in RenderPass local pixels. Convert it to points
          // in the layer's local space. This relies on CoreAnimation scaling
          // filter radii by the ancestor TransformLayer's transform.
          [backdrop_filters
              addObject:CreateCABlurFilter(blur_filter->blur_radius /
                                           tree()->scale_factor_)];
        }
      } else {
        const auto& color_filter = std::get<ui::CABackdropColorFilter>(filter);
        [backdrop_filters
            addObject:CreateCAColorMatrixFilter(color_filter.color_matrix)];
      }
    }
    ca_layer_.filters = backdrop_filters;
  }
  if (update_backdrop_filter_bounds) {
    const gfx::RRectF& bounds = backdrop_filter_bounds_;
    // Pure rectangles, uniform corner radii, and partial-corner uniform
    // circular radii are clipped natively in hardware by CABackdropLayer via
    // cornerRadius, maskedCorners, and masksToBounds = YES, avoiding expensive
    // offscreen mask render passes in WindowServer. Only fall back to a
    // CAShapeLayer mask when the corners are elliptical or have multiple
    // distinct non-zero radii, or an otherwise-allowed shape is being clipped
    // in a way that stops it from being valid.
    if (!backdrop_filter_clip_ &&
        ApplyCornerRadiusToCALayer(ca_layer_, bounds, tree()->scale_factor_)) {
      if (ca_layer_.mask) {
        ca_layer_.mask = nil;
      }
      backdrop_mask_ca_layer_ = nil;
    } else {
      if (!backdrop_mask_ca_layer_) {
        backdrop_mask_ca_layer_ = [[CAShapeLayer alloc] init];
        backdrop_mask_ca_layer_.anchorPoint = CGPointZero;
        backdrop_mask_ca_layer_.fillColor =
            CGColorGetConstantColor(kCGColorBlack);
      }
      backdrop_mask_ca_layer_.position = CGPointZero;
      if (backdrop_filter_clip_.has_value()) {
        gfx::RectF dip_clip_rect = backdrop_filter_clip_.value();
        dip_clip_rect.Scale(1.0f / tree()->scale_factor_);
        backdrop_mask_ca_layer_.bounds =
            CGRectMake(dip_clip_rect.x(), dip_clip_rect.y(),
                       dip_clip_rect.width(), dip_clip_rect.height());
      } else {
        backdrop_mask_ca_layer_.bounds = ca_layer_.bounds;
      }
      backdrop_mask_ca_layer_.contentsScale = tree()->scale_factor_;
      base::apple::ScopedCFTypeRef<CGPathRef> path =
          CreatePathForRRect(bounds, tree()->scale_factor_);
      backdrop_mask_ca_layer_.path = path.get();
      if (ca_layer_.mask != backdrop_mask_ca_layer_) {
        ca_layer_.mask = backdrop_mask_ca_layer_;
      }
      ca_layer_.cornerRadius = 0.0f;
      ca_layer_.maskedCorners = 0;
    }
  }
}

void CARendererLayerTree::ContentLayer::CommitDebugBordersToCA(
    bool update_anything) {
#if BUILDFLAG(IS_MAC)
  static bool show_overlay_borders =
      base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kShowMacOverlayBorders);
  static bool show_rpdq_borders =
      base::FeatureList::IsEnabled(kShowMacRenderPassDrawQuadBorders);

  static bool fill_layers = false;
  if (show_overlay_borders || fill_layers ||
      (show_rpdq_borders && is_render_pass_draw_quad_)) {
    uint32_t pixel_format =
        io_surface_ ? IOSurfaceGetPixelFormat(io_surface_.get()) : 0;
    float red = 0;
    float green = 0;
    float blue = 0;
    switch (type_) {
      case CALayerType::kHDRCopier:
        // Blue represents a copied HDR layer.
        blue = 1.0;
        break;
      case CALayerType::kVideo:
        if (gfx::IOSurfacePixelFormatMaxBitsPerComponent(pixel_format) <= 8) {
          // Yellow is <= 8-bit AVSampleBufferDisplayLayer.
          red = green = 1;
        } else {
          // Cyan is > 8-bit AVSampleBufferDisplayLayer.
          green = blue = 1;
        }
        break;
      case CALayerType::kBackdropFilter:
      case CALayerType::kDefault:
        if (pixel_format == 0) {
          // Grey is no IOSurface (a solid color layer).
          red = green = blue = 0.5;
        } else if (gfx::IOSurfacePixelFormatCanDisplayAsAVSampleBuffer(
                       pixel_format)) {
          if (gfx::IOSurfacePixelFormatMaxBitsPerComponent(pixel_format) <= 8) {
            // Green is <= 8-bit AVSampleBufferDisplayLayer-capable.
            green = 1;
          } else {
            // Red is > 8-bit AVSampleBufferDisplayLayer-capable.
            red = 1;
          }
        } else {
          // Magenta is a non-video IOSurface.
          red = blue = 1;
        }
        break;
    }

    // If content did not change this frame, then use 0.5 opacity and a 1 pixel
    // border. If it did change, then use full opacity and a 2 pixel border.
    // For a RenderPassDrawQuad, use 6 pixel border.
    float alpha = update_anything ? 1.f : 0.5f;
    ca_layer_.borderWidth =
        is_render_pass_draw_quad_ ? 6 : (update_anything ? 2 : 1);

    // Set the layer color based on usage.
    base::apple::ScopedCFTypeRef<CGColorRef> color(
        CGColorCreateGenericRGB(red, green, blue, alpha));
    ca_layer_.borderColor = color.get();

    // Flash indication of updates.
    if (fill_layers) {
      color.reset(CGColorCreateGenericRGB(red, green, blue, 1.0));
      if (!update_indicator_layer_)
        update_indicator_layer_ = [[CALayer alloc] init];
      if (update_anything) {
        update_indicator_layer_.backgroundColor = color.get();
        update_indicator_layer_.opacity = 0.25;
        [ca_layer_ addSublayer:update_indicator_layer_];
        update_indicator_layer_.frame =
            CGRectMake(0, 0, CGRectGetWidth(ca_layer_.bounds),
                       CGRectGetHeight(ca_layer_.bounds));
      } else {
        [update_indicator_layer_ setOpacity:0.1];
      }
    }
  }
#endif
}

}  // namespace ui
