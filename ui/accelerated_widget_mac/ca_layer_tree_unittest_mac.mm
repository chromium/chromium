// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <AVFoundation/AVFoundation.h>
#import <QuartzCore/QuartzCore.h>

#include <array>
#include <memory>
#include <optional>

#include "base/apple/foundation_util.h"
#include "base/test/scoped_feature_list.h"
#include "components/metal_util/hdr_copier_layer.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "gpu/GLES2/gl2extchromium.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/gtest_mac.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accelerated_widget_mac/ca_renderer_layer_tree.h"
#include "ui/base/cocoa/ca_backdrop_filter_api.h"
#include "ui/gfx/geometry/dip_util.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/mac/io_surface.h"
#include "ui/gl/ca_renderer_layer_params.h"

API_AVAILABLE(macos(26.0), ios(26.0))
@interface CALayer (ContentsHeadroom)
@property float contentsHeadroom;
@end

namespace gpu {

namespace {

// Returns true if `layer` is an HDRCopierLayer (a CAMetalLayer subclass) with
// extended dynamic range content enabled.
bool IsHDRCopierLayer(CALayer* layer) {
  CAMetalLayer* metal_layer = base::apple::ObjCCast<CAMetalLayer>(layer);
  return metal_layer && metal_layer.wantsExtendedDynamicRangeContent;
}

struct CALayerProperties {
  CALayerProperties() = default;
  ~CALayerProperties() = default;

  bool is_clipped = true;
  gfx::Rect clip_rect;
  gfx::RRectF rounded_corner_bounds;
  int sorting_context_id = 0;
  gfx::Transform transform;
  gfx::RectF contents_rect = gfx::RectF(0.0f, 0.0f, 1.0f, 1.0f);
  gfx::Rect rect = gfx::Rect(0, 0, 256, 256);
  SkColor4f background_color = SkColors::kWhite;
  unsigned edge_aa_mask = 0;
  float opacity = 1.0f;
  float scale_factor = 1.0f;
  unsigned filter = GL_LINEAR;
  gfx::ScopedIOSurface io_surface;
  gfx::ColorSpace color_space;
  base::apple::ScopedCFTypeRef<CVPixelBufferRef> cv_pixel_buffer;
  gfx::ProtectedVideoType protected_video_type =
      gfx::ProtectedVideoType::kClear;

  bool allow_av_layers = true;
  bool allow_solid_color_layers = true;
  ui::CABackdropFilters backdrop_filters;
  std::optional<gfx::RRectF> backdrop_filter_bounds;
  std::optional<gfx::RectF> backdrop_filter_clip;
};

base::apple::ScopedCFTypeRef<CVPixelBufferRef> CreateCVPixelBuffer(
    gfx::ScopedIOSurface io_surface) {
  base::apple::ScopedCFTypeRef<CVPixelBufferRef> cv_pixel_buffer;
  CVPixelBufferCreateWithIOSurface(nullptr, io_surface.get(), nullptr,
                                   cv_pixel_buffer.InitializeInto());
  return cv_pixel_buffer;
}

bool ScheduleCALayer(ui::CARendererLayerTree* tree,
                     CALayerProperties* properties) {
  gfx::ScopedIOSurface io_surface;
  gfx::ColorSpace io_surface_color_space;
  if (properties->io_surface) {
    io_surface = properties->io_surface;
    io_surface_color_space = properties->color_space;
  }
  return tree->ScheduleCALayer(ui::CARendererLayerParams(
      properties->is_clipped, properties->clip_rect,
      properties->rounded_corner_bounds, properties->sorting_context_id,
      properties->transform, io_surface, io_surface_color_space,
      properties->contents_rect, properties->rect, properties->background_color,
      properties->edge_aa_mask, properties->opacity, properties->filter,
      gfx::HDRMetadata(), properties->protected_video_type, false,
      properties->backdrop_filters, properties->backdrop_filter_bounds,
      properties->backdrop_filter_clip));
}

void UpdateCALayerTree(std::unique_ptr<ui::CARendererLayerTree>& ca_layer_tree,
                       CALayerProperties* properties,
                       CALayer* superlayer) {
  std::unique_ptr<ui::CARendererLayerTree> new_ca_layer_tree(
      new ui::CARendererLayerTree(properties->allow_av_layers,
                                  properties->allow_solid_color_layers));
  bool result = ScheduleCALayer(new_ca_layer_tree.get(), properties);
  EXPECT_TRUE(result);
  new_ca_layer_tree->CommitScheduledCALayers(
      superlayer, std::move(ca_layer_tree), properties->rect.size(),
      properties->scale_factor);
  std::swap(new_ca_layer_tree, ca_layer_tree);
}

}  // namespace

class CALayerTreeTest : public testing::Test {
 protected:
  void SetUp() override { superlayer_ = [[CALayer alloc] init]; }
  // Traverse the tree and return the single transform layer.
  CALayer* GetOnlyTransformLayer() {
    EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
    CALayer* root_layer = [superlayer_ sublayers][0];
    EXPECT_EQ(1u, [[root_layer sublayers] count]);
    CALayer* clip_and_sorting_layer = [root_layer sublayers][0];
    EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);
    CALayer* rounded_rect_layer = [clip_and_sorting_layer sublayers][0];
    EXPECT_EQ(1u, [[rounded_rect_layer sublayers] count]);
    return [rounded_rect_layer sublayers][0];
  }
  // Traverse the tree. Validate that there exists only one content layer, and
  // return that layer.
  CALayer* GetOnlyContentLayer() {
    CALayer* transform_layer = GetOnlyTransformLayer();
    EXPECT_EQ(1u, [[transform_layer sublayers] count]);
    return [transform_layer sublayers][0];
  }
  CALayer* __strong superlayer_;
};

// Test updating each layer's properties.
class CALayerTreePropertyUpdatesTest : public CALayerTreeTest {
 public:
  void RunTest(bool allow_solid_color_layers) {
    CALayerProperties properties;
    properties.allow_solid_color_layers = allow_solid_color_layers;
    properties.clip_rect = gfx::Rect(2, 4, 8, 16);
    properties.rounded_corner_bounds = gfx::RRectF(2, 4, 8, 16, 13);
    properties.transform.Translate(10, 20);
    properties.contents_rect = gfx::RectF(0.0f, 0.25f, 0.5f, 0.75f);
    properties.rect = gfx::Rect(16, 32, 64, 128);
    properties.background_color = SkColors::kRed;
    properties.edge_aa_mask = ui::CALayerEdge::kLayerEdgeLeft;
    properties.opacity = 0.5f;
    properties.io_surface = gfx::CreateIOSurface(
        gfx::Size(256, 256), viz::SinglePlaneFormat::kBGRA_8888);

    std::unique_ptr<ui::CARendererLayerTree> ca_layer_tree;
    CALayer* root_layer = nil;
    CALayer* clip_and_sorting_layer = nil;
    CALayer* rounded_rect_layer = nil;
    CALayer* transform_layer = nil;
    CALayer* content_layer = nil;

    // Validate the initial values.
    {
      std::unique_ptr<ui::CARendererLayerTree> new_ca_layer_tree(
          new ui::CARendererLayerTree(true, allow_solid_color_layers));

      UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

      // Validate the tree structure.
      EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
      root_layer = [superlayer_ sublayers][0];
      EXPECT_EQ(1u, [[root_layer sublayers] count]);
      clip_and_sorting_layer = [root_layer sublayers][0];
      EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);

      CALayer* superlayer_for_transform = clip_and_sorting_layer;
      if (!properties.rounded_corner_bounds.IsEmpty()) {
        rounded_rect_layer = [clip_and_sorting_layer sublayers][0];
        EXPECT_EQ(1u, [[rounded_rect_layer sublayers] count]);
        superlayer_for_transform = rounded_rect_layer;
      }
      transform_layer = [superlayer_for_transform sublayers][0];
      EXPECT_EQ(1u, [[transform_layer sublayers] count]);
      content_layer = [transform_layer sublayers][0];

      // Validate the clip and sorting context layer.
      EXPECT_TRUE([clip_and_sorting_layer masksToBounds]);
      EXPECT_EQ(gfx::Rect(properties.clip_rect.size()),
                gfx::Rect([clip_and_sorting_layer bounds]));
      EXPECT_EQ(properties.rounded_corner_bounds.GetSimpleRadius(),
                [rounded_rect_layer cornerRadius]);
      EXPECT_EQ(properties.clip_rect.origin(),
                gfx::Point([clip_and_sorting_layer position]));
      EXPECT_EQ(-properties.clip_rect.origin().x(),
                [clip_and_sorting_layer sublayerTransform].m41);
      EXPECT_EQ(-properties.clip_rect.origin().y(),
                [clip_and_sorting_layer sublayerTransform].m42);

      // Validate the transform layer.
      EXPECT_EQ(properties.transform.rc(3, 0),
                [transform_layer sublayerTransform].m41);
      EXPECT_EQ(properties.transform.rc(3, 1),
                [transform_layer sublayerTransform].m42);

      // Validate the content layer.
      EXPECT_EQ((__bridge id)properties.io_surface.get(),
                [content_layer contents]);
      EXPECT_EQ(properties.contents_rect,
                gfx::RectF([content_layer contentsRect]));
      EXPECT_EQ(properties.rect.origin(), gfx::Point([content_layer position]));
      EXPECT_EQ(gfx::Rect(properties.rect.size()),
                gfx::Rect([content_layer bounds]));
      EXPECT_EQ(kCALayerLeftEdge, [content_layer edgeAntialiasingMask]);
      EXPECT_EQ(properties.opacity, [content_layer opacity]);
      EXPECT_NSEQ(kCAFilterNearest, [content_layer minificationFilter]);
      EXPECT_NSEQ(kCAFilterNearest, [content_layer magnificationFilter]);
      EXPECT_EQ(properties.scale_factor, [content_layer contentsScale]);
    }

    // Update just the clip rect and re-commit.
    {
      properties.clip_rect = gfx::Rect(4, 8, 16, 32);
      UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

      // Validate the tree structure
      EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
      EXPECT_EQ(root_layer, [superlayer_ sublayers][0]);
      EXPECT_EQ(1u, [[root_layer sublayers] count]);
      EXPECT_EQ(clip_and_sorting_layer, [root_layer sublayers][0]);
      EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);
      EXPECT_EQ(rounded_rect_layer, [clip_and_sorting_layer sublayers][0]);
      EXPECT_EQ(1u, [[rounded_rect_layer sublayers] count]);
      EXPECT_EQ(transform_layer, [rounded_rect_layer sublayers][0]);

      // Validate the clip and sorting context layer.
      EXPECT_TRUE([clip_and_sorting_layer masksToBounds]);
      EXPECT_EQ(gfx::Rect(properties.clip_rect.size()),
                gfx::Rect([clip_and_sorting_layer bounds]));
      EXPECT_EQ(properties.clip_rect.origin(),
                gfx::Point([clip_and_sorting_layer position]));
      EXPECT_EQ(-properties.clip_rect.origin().x(),
                [clip_and_sorting_layer sublayerTransform].m41);
      EXPECT_EQ(-properties.clip_rect.origin().y(),
                [clip_and_sorting_layer sublayerTransform].m42);
    }

    // Disable clipping and re-commit.
    {
      properties.is_clipped = false;
      UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

      // Validate the tree structure
      EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
      EXPECT_EQ(root_layer, [superlayer_ sublayers][0]);
      EXPECT_EQ(1u, [[root_layer sublayers] count]);
      EXPECT_EQ(clip_and_sorting_layer, [root_layer sublayers][0]);
      EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);
      EXPECT_EQ(rounded_rect_layer, [clip_and_sorting_layer sublayers][0]);
      EXPECT_EQ(1u, [[rounded_rect_layer sublayers] count]);
      EXPECT_EQ(transform_layer, [rounded_rect_layer sublayers][0]);

      // Validate the clip and sorting context layer.
      EXPECT_FALSE([clip_and_sorting_layer masksToBounds]);
      EXPECT_EQ(gfx::Rect(), gfx::Rect([clip_and_sorting_layer bounds]));
      EXPECT_EQ(gfx::Point(), gfx::Point([clip_and_sorting_layer position]));
      EXPECT_EQ(0.0, [clip_and_sorting_layer sublayerTransform].m41);
      EXPECT_EQ(0.0, [clip_and_sorting_layer sublayerTransform].m42);
      EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);
    }

    // Change the transform and re-commit.
    {
      properties.transform.Translate(5, 5);
      UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

      // Validate the tree structure.
      EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
      EXPECT_EQ(root_layer, [superlayer_ sublayers][0]);
      EXPECT_EQ(1u, [[root_layer sublayers] count]);
      EXPECT_EQ(clip_and_sorting_layer, [root_layer sublayers][0]);
      EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);
      EXPECT_EQ(rounded_rect_layer, [clip_and_sorting_layer sublayers][0]);
      EXPECT_EQ(1u, [[rounded_rect_layer sublayers] count]);
      EXPECT_EQ(transform_layer, [rounded_rect_layer sublayers][0]);

      // Validate the transform layer.
      EXPECT_EQ(properties.transform.rc(3, 0),
                [transform_layer sublayerTransform].m41);
      EXPECT_EQ(properties.transform.rc(3, 1),
                [transform_layer sublayerTransform].m42);
    }

    // Change the edge antialiasing mask and commit.
    {
      properties.edge_aa_mask = ui::CALayerEdge::kLayerEdgeTop;
      UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

      // Validate the tree structure.
      EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
      EXPECT_EQ(root_layer, [superlayer_ sublayers][0]);
      EXPECT_EQ(1u, [[root_layer sublayers] count]);
      EXPECT_EQ(clip_and_sorting_layer, [root_layer sublayers][0]);
      EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);
      EXPECT_EQ(rounded_rect_layer, [clip_and_sorting_layer sublayers][0]);
      EXPECT_EQ(1u, [[rounded_rect_layer sublayers] count]);
      EXPECT_EQ(transform_layer, [rounded_rect_layer sublayers][0]);
      EXPECT_EQ(content_layer, [transform_layer sublayers][0]);

      // Validate the content layer. Note that top and bottom edges flip.
      EXPECT_EQ(kCALayerBottomEdge, [content_layer edgeAntialiasingMask]);
    }

    // Change the contents and commit.
    {
      properties.io_surface = gfx::ScopedIOSurface();
      UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

      // Validate the tree structure.
      EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
      EXPECT_EQ(root_layer, [superlayer_ sublayers][0]);
      EXPECT_EQ(1u, [[root_layer sublayers] count]);
      EXPECT_EQ(clip_and_sorting_layer, [root_layer sublayers][0]);
      EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);
      EXPECT_EQ(rounded_rect_layer, [clip_and_sorting_layer sublayers][0]);
      EXPECT_EQ(1u, [[rounded_rect_layer sublayers] count]);
      EXPECT_EQ(transform_layer, [rounded_rect_layer sublayers][0]);
      EXPECT_EQ(content_layer, [transform_layer sublayers][0]);

      // Validate the content layer. Note that edge anti-aliasing does not flip
      // for solid colors.
      if (allow_solid_color_layers) {
        EXPECT_EQ(nil, [content_layer contents]);
        EXPECT_EQ(kCALayerTopEdge, [content_layer edgeAntialiasingMask]);
      } else {
        EXPECT_EQ(ca_layer_tree->ContentsForSolidColorForTesting(
                      properties.background_color),
                  [content_layer contents]);
        EXPECT_EQ(kCALayerBottomEdge, [content_layer edgeAntialiasingMask]);
      }
    }

    // Change the rect size.
    {
      properties.rect = gfx::Rect(properties.rect.origin(), gfx::Size(32, 16));
      UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

      // Validate the tree structure.
      EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
      EXPECT_EQ(root_layer, [superlayer_ sublayers][0]);
      EXPECT_EQ(1u, [[root_layer sublayers] count]);
      EXPECT_EQ(clip_and_sorting_layer, [root_layer sublayers][0]);
      EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);
      EXPECT_EQ(rounded_rect_layer, [clip_and_sorting_layer sublayers][0]);
      EXPECT_EQ(1u, [[rounded_rect_layer sublayers] count]);
      EXPECT_EQ(transform_layer, [rounded_rect_layer sublayers][0]);
      EXPECT_EQ(content_layer, [transform_layer sublayers][0]);

      // Validate the content layer.
      EXPECT_EQ(properties.rect.origin(), gfx::Point([content_layer position]));
      EXPECT_EQ(gfx::Rect(properties.rect.size()),
                gfx::Rect([content_layer bounds]));
    }

    // Change the rect position.
    {
      properties.rect = gfx::Rect(gfx::Point(16, 4), properties.rect.size());
      UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

      // Validate the tree structure.
      EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
      EXPECT_EQ(root_layer, [superlayer_ sublayers][0]);
      EXPECT_EQ(1u, [[root_layer sublayers] count]);
      EXPECT_EQ(clip_and_sorting_layer, [root_layer sublayers][0]);
      EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);
      EXPECT_EQ(rounded_rect_layer, [clip_and_sorting_layer sublayers][0]);
      EXPECT_EQ(1u, [[rounded_rect_layer sublayers] count]);
      EXPECT_EQ(transform_layer, [rounded_rect_layer sublayers][0]);
      EXPECT_EQ(content_layer, [transform_layer sublayers][0]);

      // Validate the content layer.
      EXPECT_EQ(properties.rect.origin(), gfx::Point([content_layer position]));
      EXPECT_EQ(gfx::Rect(properties.rect.size()),
                gfx::Rect([content_layer bounds]));
    }

    // Change the opacity.
    {
      properties.opacity = 1.0f;
      UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

      // Validate the tree structure.
      EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
      EXPECT_EQ(root_layer, [superlayer_ sublayers][0]);
      EXPECT_EQ(1u, [[root_layer sublayers] count]);
      EXPECT_EQ(clip_and_sorting_layer, [root_layer sublayers][0]);
      EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);
      EXPECT_EQ(rounded_rect_layer, [clip_and_sorting_layer sublayers][0]);
      EXPECT_EQ(1u, [[rounded_rect_layer sublayers] count]);
      EXPECT_EQ(transform_layer, [rounded_rect_layer sublayers][0]);
      EXPECT_EQ(content_layer, [transform_layer sublayers][0]);

      // Validate the content layer.
      EXPECT_EQ(properties.opacity, [content_layer opacity]);
    }

    // Change the filter.
    {
      properties.filter = GL_NEAREST;
      UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

      // Validate the tree structure.
      EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
      EXPECT_EQ(root_layer, [superlayer_ sublayers][0]);
      EXPECT_EQ(1u, [[root_layer sublayers] count]);
      EXPECT_EQ(clip_and_sorting_layer, [root_layer sublayers][0]);
      EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);
      EXPECT_EQ(rounded_rect_layer, [clip_and_sorting_layer sublayers][0]);
      EXPECT_EQ(1u, [[rounded_rect_layer sublayers] count]);
      EXPECT_EQ(transform_layer, [rounded_rect_layer sublayers][0]);
      EXPECT_EQ(content_layer, [transform_layer sublayers][0]);

      // Validate the content layer.
      EXPECT_NSEQ(kCAFilterNearest, [content_layer minificationFilter]);
      EXPECT_NSEQ(kCAFilterNearest, [content_layer magnificationFilter]);
    }

    // Add the clipping and IOSurface contents back.
    {
      properties.is_clipped = true;
      properties.io_surface = gfx::CreateIOSurface(
          gfx::Size(256, 256), viz::SinglePlaneFormat::kBGRA_8888);
      UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

      // Validate the tree structure.
      EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
      EXPECT_EQ(root_layer, [superlayer_ sublayers][0]);
      EXPECT_EQ(1u, [[root_layer sublayers] count]);
      EXPECT_EQ(clip_and_sorting_layer, [root_layer sublayers][0]);
      EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);
      EXPECT_EQ(rounded_rect_layer, [clip_and_sorting_layer sublayers][0]);
      EXPECT_EQ(1u, [[rounded_rect_layer sublayers] count]);
      EXPECT_EQ(transform_layer, [rounded_rect_layer sublayers][0]);
      EXPECT_EQ(content_layer, [transform_layer sublayers][0]);

      // Validate the content layer.
      EXPECT_EQ((__bridge id)properties.io_surface.get(),
                [content_layer contents]);
      EXPECT_EQ(kCALayerBottomEdge, [content_layer edgeAntialiasingMask]);
    }

    // Change the scale factor. This should result in a new tree being created.
    {
      properties.scale_factor = 2.0f;
      UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

      // Validate the tree structure.
      EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
      EXPECT_NE(root_layer, [superlayer_ sublayers][0]);
      root_layer = [superlayer_ sublayers][0];
      EXPECT_EQ(1u, [[root_layer sublayers] count]);
      EXPECT_NE(clip_and_sorting_layer, [root_layer sublayers][0]);
      clip_and_sorting_layer = [root_layer sublayers][0];
      EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);

      EXPECT_NE(rounded_rect_layer, [clip_and_sorting_layer sublayers][0]);
      rounded_rect_layer = [clip_and_sorting_layer sublayers][0];

      // Under a 2.0 scale factor, the corner-radius should be halved.
      EXPECT_EQ(properties.rounded_corner_bounds.GetSimpleRadius() / 2.0f,
                [rounded_rect_layer cornerRadius]);

      EXPECT_EQ(1u, [[rounded_rect_layer sublayers] count]);
      EXPECT_NE(transform_layer, [clip_and_sorting_layer sublayers][0]);
      transform_layer = [rounded_rect_layer sublayers][0];
      EXPECT_EQ(1u, [[transform_layer sublayers] count]);
      EXPECT_NE(content_layer, [transform_layer sublayers][0]);
      content_layer = [transform_layer sublayers][0];

      // Validate the clip and sorting context layer.
      EXPECT_TRUE([clip_and_sorting_layer masksToBounds]);
      EXPECT_EQ(
          gfx::ToFlooredRectDeprecated(gfx::ConvertRectToDips(
              gfx::Rect(properties.clip_rect.size()), properties.scale_factor)),
          gfx::Rect([clip_and_sorting_layer bounds]));
      EXPECT_EQ(gfx::ToFlooredPoint(gfx::ConvertPointToDips(
                    properties.clip_rect.origin(), properties.scale_factor)),
                gfx::Point([clip_and_sorting_layer position]));
      EXPECT_EQ(-properties.clip_rect.origin().x() / properties.scale_factor,
                [clip_and_sorting_layer sublayerTransform].m41);
      EXPECT_EQ(-properties.clip_rect.origin().y() / properties.scale_factor,
                [clip_and_sorting_layer sublayerTransform].m42);

      // Validate the transform layer.
      EXPECT_EQ(properties.transform.rc(3, 0) / properties.scale_factor,
                [transform_layer sublayerTransform].m41);
      EXPECT_EQ(properties.transform.rc(3, 1) / properties.scale_factor,
                [transform_layer sublayerTransform].m42);

      // Validate the content layer.
      EXPECT_EQ((__bridge id)properties.io_surface.get(),
                [content_layer contents]);
      EXPECT_EQ(properties.contents_rect,
                gfx::RectF([content_layer contentsRect]));
      EXPECT_EQ(gfx::ToFlooredPoint(gfx::ConvertPointToDips(
                    properties.rect.origin(), properties.scale_factor)),
                gfx::Point([content_layer position]));
      EXPECT_EQ(
          gfx::ToFlooredRectDeprecated(gfx::ConvertRectToDips(
              gfx::Rect(properties.rect.size()), properties.scale_factor)),
          gfx::Rect([content_layer bounds]));
      EXPECT_EQ(kCALayerBottomEdge, [content_layer edgeAntialiasingMask]);
      EXPECT_EQ(properties.opacity, [content_layer opacity]);
      EXPECT_EQ(properties.scale_factor, [content_layer contentsScale]);
    }

    // Remove the rounded corners. This should result in the rounded corners
    // being removed on that layer.
    {
      properties.rounded_corner_bounds = gfx::RRectF();
      UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

      // Validate the tree structure.
      EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
      EXPECT_EQ(root_layer, [superlayer_ sublayers][0]);
      EXPECT_EQ(1u, [[root_layer sublayers] count]);
      EXPECT_EQ(clip_and_sorting_layer, [root_layer sublayers][0]);
      EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);
      EXPECT_EQ(rounded_rect_layer, [clip_and_sorting_layer sublayers][0]);
      EXPECT_EQ(0, [rounded_rect_layer cornerRadius]);
      EXPECT_FALSE([rounded_rect_layer masksToBounds]);
      EXPECT_EQ(1u, [[rounded_rect_layer sublayers] count]);
      EXPECT_EQ(transform_layer, [rounded_rect_layer sublayers][0]);
      EXPECT_EQ(1u, [[transform_layer sublayers] count]);
      EXPECT_EQ(content_layer, [transform_layer sublayers][0]);
    }

    {
      // A no-op update should not invalidate any of the layers.
      UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

      // Validate the tree structure.
      EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
      EXPECT_EQ(root_layer, [superlayer_ sublayers][0]);
      EXPECT_EQ(1u, [[root_layer sublayers] count]);
      EXPECT_EQ(clip_and_sorting_layer, [root_layer sublayers][0]);
      EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);
      EXPECT_EQ(rounded_rect_layer, [clip_and_sorting_layer sublayers][0]);
      EXPECT_EQ(1u, [[rounded_rect_layer sublayers] count]);
      EXPECT_EQ(transform_layer, [rounded_rect_layer sublayers][0]);
      EXPECT_EQ(1u, [[transform_layer sublayers] count]);
      EXPECT_EQ(content_layer, [transform_layer sublayers][0]);
    }

    // Re-add rounded corners.
    {
      properties.rounded_corner_bounds = gfx::RRectF(1, 2, 3, 4, 5);
      UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

      // Validate the tree structure.
      EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
      EXPECT_EQ(root_layer, [superlayer_ sublayers][0]);
      EXPECT_EQ(1u, [[root_layer sublayers] count]);
      EXPECT_EQ(clip_and_sorting_layer, [root_layer sublayers][0]);
      EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);
      EXPECT_EQ(rounded_rect_layer, [clip_and_sorting_layer sublayers][0]);
      // Under a 2.0 scale factor, the corer-radius should be halved.
      EXPECT_EQ(properties.rounded_corner_bounds.GetSimpleRadius() / 2.0f,
                [rounded_rect_layer cornerRadius]);
      EXPECT_TRUE([rounded_rect_layer masksToBounds]);
      EXPECT_EQ(transform_layer, [rounded_rect_layer sublayers][0]);
      EXPECT_EQ(1u, [[transform_layer sublayers] count]);
      EXPECT_EQ(content_layer, [transform_layer sublayers][0]);
    }
  }
};

TEST_F(CALayerTreePropertyUpdatesTest, AllowSolidColors) {
  RunTest(true);
}

TEST_F(CALayerTreePropertyUpdatesTest, DisallowSolidColors) {
  RunTest(false);
}

// Verify that sorting context zero is split at non-flat transforms.
TEST_F(CALayerTreeTest, SplitSortingContextZero) {
  CALayerProperties properties;
  properties.is_clipped = false;
  properties.clip_rect = gfx::Rect();
  properties.rect = gfx::Rect(0, 0, 256, 256);

  // We'll use the IOSurface contents to identify the content layers.
  std::array<gfx::ScopedIOSurface, 5> io_surfaces;
  for (auto& surface : io_surfaces) {
    surface = gfx::CreateIOSurface(gfx::Size(256, 256),
                                   viz::SinglePlaneFormat::kBGRA_8888);
  }

  // Have 5 transforms:
  // * 2 flat but different (1 sorting context layer, 2 transform layers)
  // * 1 non-flat (new sorting context layer)
  // * 2 flat and the same (new sorting context layer, 1 transform layer)
  std::array<gfx::Transform, 5> transforms;
  transforms[0].Translate(10, 10);
  transforms[1].RotateAboutZAxis(45.0f);
  transforms[2].RotateAboutYAxis(45.0f);
  transforms[3].Translate(10, 10);
  transforms[4].Translate(10, 10);

  // Schedule and commit the layers.
  std::unique_ptr<ui::CARendererLayerTree> ca_layer_tree(
      new ui::CARendererLayerTree(true, true));
  for (size_t i = 0; i < 5; ++i) {
    properties.io_surface = io_surfaces[i];
    properties.transform = transforms[i];
    bool result = ScheduleCALayer(ca_layer_tree.get(), &properties);
    EXPECT_TRUE(result);
  }
  ca_layer_tree->CommitScheduledCALayers(
      superlayer_, nullptr, properties.rect.size(), properties.scale_factor);

  // Validate the root layer.
  EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
  CALayer* root_layer = [superlayer_ sublayers][0];

  // Validate that we have 3 sorting context layers.
  EXPECT_EQ(3u, [[root_layer sublayers] count]);
  CALayer* clip_and_sorting_layer_0 = [root_layer sublayers][0];
  CALayer* clip_and_sorting_layer_1 = [root_layer sublayers][1];
  CALayer* clip_and_sorting_layer_2 = [root_layer sublayers][2];
  CALayer* rounded_rect_layer_0 = [clip_and_sorting_layer_0 sublayers][0];
  CALayer* rounded_rect_layer_1 = [clip_and_sorting_layer_1 sublayers][0];
  CALayer* rounded_rect_layer_2 = [clip_and_sorting_layer_2 sublayers][0];

  // Validate that the first sorting context has 2 transform layers each with
  // one content layer.
  EXPECT_EQ(2u, [[rounded_rect_layer_0 sublayers] count]);
  CALayer* transform_layer_0_0 = [rounded_rect_layer_0 sublayers][0];
  CALayer* transform_layer_0_1 = [rounded_rect_layer_0 sublayers][1];
  EXPECT_EQ(1u, [[transform_layer_0_0 sublayers] count]);
  CALayer* content_layer_0 = [transform_layer_0_0 sublayers][0];
  EXPECT_EQ(1u, [[transform_layer_0_1 sublayers] count]);
  CALayer* content_layer_1 = [transform_layer_0_1 sublayers][0];

  // Validate that the second sorting context has 1 transform layer with one
  // content layer.
  EXPECT_EQ(1u, [[rounded_rect_layer_1 sublayers] count]);
  CALayer* transform_layer_1_0 = [rounded_rect_layer_1 sublayers][0];
  EXPECT_EQ(1u, [[transform_layer_1_0 sublayers] count]);
  CALayer* content_layer_2 = [transform_layer_1_0 sublayers][0];

  // Validate that the third sorting context has 1 transform layer with two
  // content layers.
  EXPECT_EQ(1u, [[rounded_rect_layer_2 sublayers] count]);
  CALayer* transform_layer_2_0 = [rounded_rect_layer_2 sublayers][0];
  EXPECT_EQ(2u, [[transform_layer_2_0 sublayers] count]);
  CALayer* content_layer_3 = [transform_layer_2_0 sublayers][0];
  CALayer* content_layer_4 = [transform_layer_2_0 sublayers][1];

  // Validate that the layers come out in order.
  EXPECT_EQ((__bridge id)io_surfaces[0].get(), [content_layer_0 contents]);
  EXPECT_EQ((__bridge id)io_surfaces[1].get(), [content_layer_1 contents]);
  EXPECT_EQ((__bridge id)io_surfaces[2].get(), [content_layer_2 contents]);
  EXPECT_EQ((__bridge id)io_surfaces[3].get(), [content_layer_3 contents]);
  EXPECT_EQ((__bridge id)io_surfaces[4].get(), [content_layer_4 contents]);
}

// Verify that sorting contexts are allocated appropriately.
TEST_F(CALayerTreeTest, SortingContexts) {
  CALayerProperties properties;
  properties.is_clipped = false;
  properties.clip_rect = gfx::Rect();
  properties.rect = gfx::Rect(0, 0, 256, 256);

  // We'll use the IOSurface contents to identify the content layers.
  std::array<gfx::ScopedIOSurface, 3> io_surfaces;
  for (auto& surface : io_surfaces) {
    surface = gfx::CreateIOSurface(gfx::Size(256, 256),
                                   viz::SinglePlaneFormat::kBGRA_8888);
  }

  std::array<int, 3> sorting_context_ids = {3, -1, 0};

  // Schedule and commit the layers.
  std::unique_ptr<ui::CARendererLayerTree> ca_layer_tree(
      new ui::CARendererLayerTree(true, true));
  for (size_t i = 0; i < 3; ++i) {
    properties.sorting_context_id = sorting_context_ids[i];
    properties.io_surface = io_surfaces[i];
    bool result = ScheduleCALayer(ca_layer_tree.get(), &properties);
    EXPECT_TRUE(result);
  }
  ca_layer_tree->CommitScheduledCALayers(
      superlayer_, nullptr, properties.rect.size(), properties.scale_factor);

  // Validate the root layer.
  EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
  CALayer* root_layer = [superlayer_ sublayers][0];

  // Validate that we have 3 sorting context layers.
  EXPECT_EQ(3u, [[root_layer sublayers] count]);
  CALayer* clip_and_sorting_layer_0 = [root_layer sublayers][0];
  CALayer* clip_and_sorting_layer_1 = [root_layer sublayers][1];
  CALayer* clip_and_sorting_layer_2 = [root_layer sublayers][2];
  CALayer* rounded_rect_layer_0 = [clip_and_sorting_layer_0 sublayers][0];
  CALayer* rounded_rect_layer_1 = [clip_and_sorting_layer_1 sublayers][0];
  CALayer* rounded_rect_layer_2 = [clip_and_sorting_layer_2 sublayers][0];

  // Validate that each sorting context has 1 transform layer.
  EXPECT_EQ(1u, [[rounded_rect_layer_0 sublayers] count]);
  CALayer* transform_layer_0 = [rounded_rect_layer_0 sublayers][0];
  EXPECT_EQ(1u, [[rounded_rect_layer_1 sublayers] count]);
  CALayer* transform_layer_1 = [rounded_rect_layer_1 sublayers][0];
  EXPECT_EQ(1u, [[rounded_rect_layer_2 sublayers] count]);
  CALayer* transform_layer_2 = [rounded_rect_layer_2 sublayers][0];

  // Validate that each transform has 1 content layer.
  EXPECT_EQ(1u, [[transform_layer_0 sublayers] count]);
  CALayer* content_layer_0 = [transform_layer_0 sublayers][0];
  EXPECT_EQ(1u, [[transform_layer_1 sublayers] count]);
  CALayer* content_layer_1 = [transform_layer_1 sublayers][0];
  EXPECT_EQ(1u, [[transform_layer_2 sublayers] count]);
  CALayer* content_layer_2 = [transform_layer_2 sublayers][0];

  // Validate that the layers come out in order.
  EXPECT_EQ((__bridge id)io_surfaces[0].get(), [content_layer_0 contents]);
  EXPECT_EQ((__bridge id)io_surfaces[1].get(), [content_layer_1 contents]);
  EXPECT_EQ((__bridge id)io_surfaces[2].get(), [content_layer_2 contents]);
}

// Verify that sorting contexts must all have the same clipping properties.
TEST_F(CALayerTreeTest, SortingContextMustHaveConsistentClip) {
  CALayerProperties properties;

  // Vary the clipping parameters within sorting contexts.
  std::array<bool, 3> is_clippeds = {true, true, false};
  std::array<gfx::Rect, 3> clip_rects = {
      gfx::Rect(0, 0, 16, 16),
      gfx::Rect(4, 8, 16, 32),
      gfx::Rect(0, 0, 16, 16),
  };

  std::unique_ptr<ui::CARendererLayerTree> ca_layer_tree(
      new ui::CARendererLayerTree(true, true));
  // First send the various clip parameters to sorting context zero. This is
  // legitimate.
  for (size_t i = 0; i < 3; ++i) {
    properties.is_clipped = is_clippeds[i];
    properties.clip_rect = clip_rects[i];

    bool result = ScheduleCALayer(ca_layer_tree.get(), &properties);
    EXPECT_TRUE(result);
  }

  // Next send the various clip parameters to a non-zero sorting context. This
  // will fail when we try to change the clip within the sorting context.
  for (size_t i = 0; i < 3; ++i) {
    properties.sorting_context_id = 3;
    properties.is_clipped = is_clippeds[i];
    properties.clip_rect = clip_rects[i];

    bool result = ScheduleCALayer(ca_layer_tree.get(), &properties);
    if (i == 0)
      EXPECT_TRUE(result);
    else
      EXPECT_FALSE(result);
  }
  // Try once more with the original clip and verify it works.
  {
    properties.is_clipped = is_clippeds[0];
    properties.clip_rect = clip_rects[0];

    bool result = ScheduleCALayer(ca_layer_tree.get(), &properties);
    EXPECT_TRUE(result);
  }
}

// Test updating each layer's properties.
TEST_F(CALayerTreeTest, AVLayer) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures({ui::kFullscreenLowPowerBackdropMac}, {});

  CALayerProperties properties;
  properties.io_surface = gfx::CreateIOSurface(
      gfx::Size(256, 256), viz::SinglePlaneFormat::kBGRA_8888);

  std::unique_ptr<ui::CARendererLayerTree> ca_layer_tree;
  CALayer* content_layer_old = nil;
  CALayer* content_layer_new = nil;

  // Validate the initial values.
  {
    UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);
    content_layer_new = GetOnlyContentLayer();
    EXPECT_FALSE([content_layer_new
        isKindOfClass:NSClassFromString(@"AVSampleBufferDisplayLayer")]);
  }
  content_layer_old = content_layer_new;

  // Pass a YUV 420 frame. This will become an AVSampleBufferDisplayLayer
  // because it is in fullscreen low power mode.
  properties.io_surface =
      gfx::CreateIOSurface(gfx::Size(256, 256), viz::MultiPlaneFormat::kNV12);
  {
    UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);
    content_layer_new = GetOnlyContentLayer();
    EXPECT_TRUE([content_layer_new
        isKindOfClass:NSClassFromString(@"AVSampleBufferDisplayLayer")]);
    EXPECT_NE(content_layer_new, content_layer_old);
  }
  content_layer_old = content_layer_new;

  // Pass a similar frame. Nothing should change.
  properties.io_surface =
      gfx::CreateIOSurface(gfx::Size(256, 128), viz::MultiPlaneFormat::kNV12);
  {
    UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);
    content_layer_new = GetOnlyContentLayer();
    EXPECT_TRUE([content_layer_new
        isKindOfClass:NSClassFromString(@"AVSampleBufferDisplayLayer")]);
    EXPECT_EQ(content_layer_new, content_layer_old);
  }
  content_layer_old = content_layer_new;

  // Break fullscreen low power mode by changing opacity. This should cause
  // us to drop out of using AVSampleBufferDisplayLayer.
  properties.opacity = 0.9;
  {
    UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);
    content_layer_new = GetOnlyContentLayer();
    EXPECT_FALSE([content_layer_new
        isKindOfClass:NSClassFromString(@"AVSampleBufferDisplayLayer")]);
    EXPECT_NE(content_layer_new, content_layer_old);
  }
  content_layer_old = content_layer_new;

  // Now try a P010 frame. Because this may be HDR, we should jump back to
  // having an AVSampleBufferDisplayLayer.
  properties.io_surface =
      gfx::CreateIOSurface(gfx::Size(128, 256), viz::MultiPlaneFormat::kP010);
  {
    UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);
    content_layer_new = GetOnlyContentLayer();
    EXPECT_TRUE([content_layer_new
        isKindOfClass:NSClassFromString(@"AVSampleBufferDisplayLayer")]);
    EXPECT_NE(content_layer_new, content_layer_old);
  }
  content_layer_old = content_layer_new;

  // Go back to testing AVSampleBufferLayer and fullscreen low power.
  properties.opacity = 1.0;

  // Pass a frame with a CVPixelBuffer which, when scaled down, will have a
  // fractional dimension.
  properties.io_surface =
      gfx::CreateIOSurface(gfx::Size(513, 512), viz::MultiPlaneFormat::kNV12);
  properties.cv_pixel_buffer = CreateCVPixelBuffer(properties.io_surface);
  properties.color_space = gfx::ColorSpace::CreateREC709();
  {
    UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);
    content_layer_new = GetOnlyContentLayer();

    // Validate that the layer's size is adjusted to include the fractional
    // width, which works around a macOS bug (https://crbug.com/792632).
    CGSize layer_size = content_layer_new.bounds.size;
    EXPECT_EQ(256.5, layer_size.width);
    EXPECT_EQ(256, layer_size.height);
  }
  content_layer_old = content_layer_new;

  // Pass a frame that is clipped.
  properties.contents_rect = gfx::RectF(0, 0, 1, 0.9);
  properties.io_surface =
      gfx::CreateIOSurface(gfx::Size(256, 256), viz::MultiPlaneFormat::kNV12);
  {
    UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);
    content_layer_new = GetOnlyContentLayer();
    EXPECT_FALSE([content_layer_new
        isKindOfClass:NSClassFromString(@"AVSampleBufferDisplayLayer")]);
    EXPECT_NE(content_layer_new, content_layer_old);
  }
  content_layer_old = content_layer_new;
}

// Ensure that blocklisting AVSampleBufferDisplayLayer works.
TEST_F(CALayerTreeTest, AVLayerBlocklist) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures({ui::kFullscreenLowPowerBackdropMac}, {});

  CALayerProperties properties;
  properties.io_surface =
      gfx::CreateIOSurface(gfx::Size(256, 256), viz::MultiPlaneFormat::kNV12);

  std::unique_ptr<ui::CARendererLayerTree> ca_layer_tree;
  CALayer* root_layer = nil;
  CALayer* clip_and_sorting_layer = nil;
  CALayer* rounded_rect_layer = nil;
  CALayer* transform_layer = nil;
  CALayer* content_layer1 = nil;
  CALayer* content_layer2 = nil;

  {
    UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

    // Validate the tree structure.
    EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
    root_layer = [superlayer_ sublayers][0];
    EXPECT_EQ(1u, [[root_layer sublayers] count]);
    clip_and_sorting_layer = [root_layer sublayers][0];
    EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);
    rounded_rect_layer = [clip_and_sorting_layer sublayers][0];
    EXPECT_EQ(1u, [[rounded_rect_layer sublayers] count]);
    transform_layer = [rounded_rect_layer sublayers][0];
    EXPECT_EQ(1u, [[transform_layer sublayers] count]);
    content_layer1 = [transform_layer sublayers][0];

    // Validate the content layer.
    EXPECT_TRUE([content_layer1
        isKindOfClass:NSClassFromString(@"AVSampleBufferDisplayLayer")]);
  }

  {
    properties.allow_av_layers = false;
    UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

    // Validate the tree structure.
    EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
    root_layer = [superlayer_ sublayers][0];
    EXPECT_EQ(1u, [[root_layer sublayers] count]);
    clip_and_sorting_layer = [root_layer sublayers][0];
    EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);
    rounded_rect_layer = [clip_and_sorting_layer sublayers][0];
    EXPECT_EQ(1u, [[rounded_rect_layer sublayers] count]);
    transform_layer = [rounded_rect_layer sublayers][0];
    EXPECT_EQ(1u, [[transform_layer sublayers] count]);
    content_layer2 = [transform_layer sublayers][0];

    // Validate the content layer.
    EXPECT_FALSE([content_layer2
        isKindOfClass:NSClassFromString(@"AVSampleBufferDisplayLayer")]);
    EXPECT_NE(content_layer1, content_layer2);
  }
}

// Ensure that preventsCapture is updated when recycling
// AVSampleBufferDisplayLayer. Regression test for crbug.com/505192638.
TEST_F(CALayerTreeTest, AVLayerPreventsCapture) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures({ui::kFullscreenLowPowerBackdropMac}, {});

  CALayerProperties properties;
  properties.io_surface =
      gfx::CreateIOSurface(gfx::Size(256, 256), viz::MultiPlaneFormat::kNV12);

  std::unique_ptr<ui::CARendererLayerTree> ca_layer_tree;
  AVSampleBufferDisplayLayer* av_layer_old = nil;
  AVSampleBufferDisplayLayer* av_layer_new = nil;

  // Initially, video is clear, so preventsCapture should be NO.
  {
    properties.protected_video_type = gfx::ProtectedVideoType::kClear;
    UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);
    CALayer* content_layer = GetOnlyContentLayer();
    EXPECT_TRUE([content_layer
        isKindOfClass:NSClassFromString(@"AVSampleBufferDisplayLayer")]);
    av_layer_new = (AVSampleBufferDisplayLayer*)content_layer;
    EXPECT_FALSE(av_layer_new.preventsCapture);
  }
  av_layer_old = av_layer_new;

  // Change to protected video. The layer should be recycled and preventsCapture
  // should be updated to YES.
  {
    properties.protected_video_type =
        gfx::ProtectedVideoType::kHardwareProtected;
    UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);
    CALayer* content_layer = GetOnlyContentLayer();
    EXPECT_TRUE([content_layer
        isKindOfClass:NSClassFromString(@"AVSampleBufferDisplayLayer")]);
    av_layer_new = (AVSampleBufferDisplayLayer*)content_layer;
    EXPECT_EQ(av_layer_new, av_layer_old);
    EXPECT_TRUE(av_layer_new.preventsCapture);
  }
  av_layer_old = av_layer_new;

  // Change back to clear video. The layer should be recycled and
  // preventsCapture should be updated to NO.
  {
    properties.protected_video_type = gfx::ProtectedVideoType::kClear;
    UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);
    CALayer* content_layer = GetOnlyContentLayer();
    EXPECT_TRUE([content_layer
        isKindOfClass:NSClassFromString(@"AVSampleBufferDisplayLayer")]);
    av_layer_new = (AVSampleBufferDisplayLayer*)content_layer;
    EXPECT_EQ(av_layer_new, av_layer_old);
    EXPECT_FALSE(av_layer_new.preventsCapture);
  }
}

// Test fullscreen low power detection.
TEST_F(CALayerTreeTest, FullscreenLowPower) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures({ui::kFullscreenLowPowerBackdropMac}, {});

  CALayerProperties properties;
  properties.io_surface =
      gfx::CreateIOSurface(gfx::Size(256, 256), viz::MultiPlaneFormat::kNV12);
  properties.cv_pixel_buffer = CreateCVPixelBuffer(properties.io_surface);
  properties.color_space = gfx::ColorSpace::CreateREC709();
  properties.is_clipped = false;

  CALayerProperties properties_black;
  properties_black.is_clipped = false;
  properties_black.background_color = SkColors::kBlack;
  CALayerProperties properties_white;
  properties_white.is_clipped = false;
  properties_white.background_color = SkColors::kWhite;

  std::unique_ptr<ui::CARendererLayerTree> ca_layer_tree;

  // Test a configuration with no background.
  {
    std::unique_ptr<ui::CARendererLayerTree> new_ca_layer_tree(
        new ui::CARendererLayerTree(true, true));
    bool result = ScheduleCALayer(new_ca_layer_tree.get(), &properties);
    EXPECT_TRUE(result);
    new_ca_layer_tree->CommitScheduledCALayers(
        superlayer_, std::move(ca_layer_tree), properties.rect.size(),
        properties.scale_factor);
    std::swap(new_ca_layer_tree, ca_layer_tree);

    // Validate the tree structure.
    EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
    CALayer* root_layer = [superlayer_ sublayers][0];
    EXPECT_EQ(1u, [[root_layer sublayers] count]);
    CALayer* clip_and_sorting_layer = [root_layer sublayers][0];
    EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);
    CALayer* rounded_rect_layer = [clip_and_sorting_layer sublayers][0];
    EXPECT_EQ(1u, [[rounded_rect_layer sublayers] count]);
    CALayer* transform_layer = [rounded_rect_layer sublayers][0];
    EXPECT_EQ(1u, [[transform_layer sublayers] count]);

    // Validate the content layer and fullscreen low power mode.
    EXPECT_FALSE(CGRectEqualToRect([root_layer frame], CGRectZero));
    EXPECT_NE([root_layer backgroundColor], nil);
  }

  // Test a configuration with a black background.
  {
    std::unique_ptr<ui::CARendererLayerTree> new_ca_layer_tree(
        new ui::CARendererLayerTree(true, true));
    bool result = ScheduleCALayer(new_ca_layer_tree.get(), &properties_black);
    EXPECT_TRUE(result);
    result = ScheduleCALayer(new_ca_layer_tree.get(), &properties);
    EXPECT_TRUE(result);
    new_ca_layer_tree->CommitScheduledCALayers(
        superlayer_, std::move(ca_layer_tree), properties.rect.size(),
        properties.scale_factor);
    std::swap(new_ca_layer_tree, ca_layer_tree);

    // Validate the tree structure.
    EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
    CALayer* root_layer = [superlayer_ sublayers][0];
    EXPECT_EQ(1u, [[root_layer sublayers] count]);
    CALayer* clip_and_sorting_layer = [root_layer sublayers][0];
    EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);
    CALayer* rounded_rect_layer = [clip_and_sorting_layer sublayers][0];
    EXPECT_EQ(1u, [[rounded_rect_layer sublayers] count]);
    CALayer* transform_layer = [rounded_rect_layer sublayers][0];
    EXPECT_EQ(2u, [[transform_layer sublayers] count]);

    // Validate the content layer and fullscreen low power mode.
    EXPECT_FALSE(CGRectEqualToRect([root_layer frame], CGRectZero));
    EXPECT_NE([root_layer backgroundColor], nil);
  }

  // Test a configuration with a white background. It will fail.
  {
    std::unique_ptr<ui::CARendererLayerTree> new_ca_layer_tree(
        new ui::CARendererLayerTree(true, true));
    bool result = ScheduleCALayer(new_ca_layer_tree.get(), &properties_white);
    EXPECT_TRUE(result);
    result = ScheduleCALayer(new_ca_layer_tree.get(), &properties);
    EXPECT_TRUE(result);
    new_ca_layer_tree->CommitScheduledCALayers(
        superlayer_, std::move(ca_layer_tree), properties.rect.size(),
        properties.scale_factor);
    std::swap(new_ca_layer_tree, ca_layer_tree);

    // Validate the tree structure.
    EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
    CALayer* root_layer = [superlayer_ sublayers][0];
    EXPECT_EQ(1u, [[root_layer sublayers] count]);
    CALayer* clip_and_sorting_layer = [root_layer sublayers][0];
    EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);
    CALayer* rounded_rect_layer = [clip_and_sorting_layer sublayers][0];
    EXPECT_EQ(1u, [[rounded_rect_layer sublayers] count]);
    CALayer* transform_layer = [rounded_rect_layer sublayers][0];
    EXPECT_EQ(2u, [[transform_layer sublayers] count]);

    // Validate the content layer and fullscreen low power mode.
    EXPECT_TRUE(CGRectEqualToRect([root_layer frame], CGRectZero));
    EXPECT_EQ([root_layer backgroundColor], nil);
  }

  // Test a configuration with a black foreground. It too will fail.
  {
    std::unique_ptr<ui::CARendererLayerTree> new_ca_layer_tree(
        new ui::CARendererLayerTree(true, true));
    bool result = ScheduleCALayer(new_ca_layer_tree.get(), &properties);
    EXPECT_TRUE(result);
    result = ScheduleCALayer(new_ca_layer_tree.get(), &properties_black);
    EXPECT_TRUE(result);
    new_ca_layer_tree->CommitScheduledCALayers(
        superlayer_, std::move(ca_layer_tree), properties.rect.size(),
        properties.scale_factor);
    std::swap(new_ca_layer_tree, ca_layer_tree);

    // Validate the tree structure.
    EXPECT_EQ(1u, [[superlayer_ sublayers] count]);
    CALayer* root_layer = [superlayer_ sublayers][0];
    EXPECT_EQ(1u, [[root_layer sublayers] count]);
    CALayer* clip_and_sorting_layer = [root_layer sublayers][0];
    EXPECT_EQ(1u, [[clip_and_sorting_layer sublayers] count]);
    CALayer* rounded_rect_layer = [clip_and_sorting_layer sublayers][0];
    EXPECT_EQ(1u, [[rounded_rect_layer sublayers] count]);
    CALayer* transform_layer = [rounded_rect_layer sublayers][0];
    EXPECT_EQ(2u, [[transform_layer sublayers] count]);

    // Validate the content layer and fullscreen low power mode.
    EXPECT_TRUE(CGRectEqualToRect([root_layer frame], CGRectZero));
    EXPECT_EQ([root_layer backgroundColor], nil);
  }
}

// Verify that HDR is triggered appropriately.
TEST_F(CALayerTreeTest, HDRTrigger) {
  std::unique_ptr<ui::CARendererLayerTree> ca_layer_trees[4]{
      std::make_unique<ui::CARendererLayerTree>(true, true),
      std::make_unique<ui::CARendererLayerTree>(true, true),
      std::make_unique<ui::CARendererLayerTree>(true, true),
      std::make_unique<ui::CARendererLayerTree>(true, true),
  };
  CALayerProperties properties;
  properties.is_clipped = false;
  properties.clip_rect = gfx::Rect();
  properties.rect = gfx::Rect(0, 0, 256, 256);
  bool result = false;

  // We only copy images that have both high-bit-depth and an HDR color space.
  auto sdr_image = gfx::CreateIOSurface(gfx::Size(256, 256),
                                        viz::SinglePlaneFormat::kBGRA_8888);
  auto tricky_sdr_image = gfx::CreateIOSurface(
      gfx::Size(256, 256), viz::SinglePlaneFormat::kBGRA_8888);
  auto hdr_image = gfx::CreateIOSurface(gfx::Size(256, 256),
                                        viz::SinglePlaneFormat::kRGBA_F16);

  // Schedule and commit the HDR layer.
  properties.io_surface = hdr_image;
  properties.color_space = gfx::ColorSpace::CreateExtendedSRGB();
  result = ScheduleCALayer(ca_layer_trees[0].get(), &properties);
  EXPECT_TRUE(result);
  ca_layer_trees[0]->CommitScheduledCALayers(
      superlayer_, nullptr, properties.rect.size(), properties.scale_factor);

  // Validate that the content layer is triggering HDR.
  CALayer* content_layer = GetOnlyContentLayer();
  if (@available(macOS 26, *)) {
    if (![content_layer isKindOfClass:[CAMetalLayer class]]) {
      // With UseCALayerContentsHeadroom enabled on macOS 26+, HDR is configured
      // directly on a plain CALayer via preferredDynamicRange and
      // contentsHeadroom, reusing the same layer across SDR/HDR transitions.
      EXPECT_NSEQ(content_layer.preferredDynamicRange, CADynamicRangeHigh);
      EXPECT_GT(content_layer.contentsHeadroom, 1.f);

      // Commit the SDR layer.
      properties.io_surface = sdr_image;
      properties.color_space = gfx::ColorSpace::CreateSRGB();
      result = ScheduleCALayer(ca_layer_trees[1].get(), &properties);
      EXPECT_TRUE(result);
      ca_layer_trees[1]->CommitScheduledCALayers(
          superlayer_, std::move(ca_layer_trees[0]), properties.rect.size(),
          properties.scale_factor);

      // Validate that HDR is off and the content layer was reused.
      EXPECT_EQ(content_layer, GetOnlyContentLayer());
      EXPECT_NSEQ(content_layer.preferredDynamicRange, CADynamicRangeStandard);
      EXPECT_EQ(content_layer.contentsHeadroom, 1.f);

      // Commit the HDR layer again.
      properties.io_surface = hdr_image;
      properties.color_space = gfx::ColorSpace::CreateExtendedSRGB();
      result = ScheduleCALayer(ca_layer_trees[2].get(), &properties);
      EXPECT_TRUE(result);
      ca_layer_trees[2]->CommitScheduledCALayers(
          superlayer_, std::move(ca_layer_trees[1]), properties.rect.size(),
          properties.scale_factor);

      // Validate that HDR is back on and the content layer was reused.
      EXPECT_EQ(content_layer, GetOnlyContentLayer());
      EXPECT_NSEQ(content_layer.preferredDynamicRange, CADynamicRangeHigh);
      EXPECT_GT(content_layer.contentsHeadroom, 1.f);
      return;
    }
  }

  EXPECT_TRUE(IsHDRCopierLayer(content_layer));

  // Commit the SDR layer.
  properties.io_surface = sdr_image;
  properties.color_space = gfx::ColorSpace::CreateSRGB();
  result = ScheduleCALayer(ca_layer_trees[1].get(), &properties);
  EXPECT_TRUE(result);
  ca_layer_trees[1]->CommitScheduledCALayers(
      superlayer_, std::move(ca_layer_trees[0]), properties.rect.size(),
      properties.scale_factor);

  // Validate that HDR is off. The previous content layer should have been
  // un-parented.
  EXPECT_EQ([content_layer superlayer], nil);
  content_layer = GetOnlyContentLayer();
  EXPECT_FALSE(IsHDRCopierLayer(content_layer));

  // Commit the tricky SDR layer.
  properties.io_surface = tricky_sdr_image;
  properties.color_space = gfx::ColorSpace::CreateExtendedSRGB();
  result = ScheduleCALayer(ca_layer_trees[2].get(), &properties);
  EXPECT_TRUE(result);
  ca_layer_trees[2]->CommitScheduledCALayers(
      superlayer_, std::move(ca_layer_trees[1]), properties.rect.size(),
      properties.scale_factor);

  // Validate that HDR is still off, and that the content layer hasn't changed.
  EXPECT_EQ(content_layer, GetOnlyContentLayer());
  EXPECT_FALSE(IsHDRCopierLayer(content_layer));

  // Commit the HDR layer.
  properties.io_surface = hdr_image;
  properties.color_space = gfx::ColorSpace::CreateExtendedSRGB();
  result = ScheduleCALayer(ca_layer_trees[3].get(), &properties);
  EXPECT_TRUE(result);
  ca_layer_trees[3]->CommitScheduledCALayers(
      superlayer_, std::move(ca_layer_trees[2]), properties.rect.size(),
      properties.scale_factor);

  // Validate that HDR is back on. The previous content layer should have
  // been un-parented.
  EXPECT_EQ([content_layer superlayer], nil);
  content_layer = GetOnlyContentLayer();
  EXPECT_TRUE(IsHDRCopierLayer(content_layer));
}

// An SDR layer sharing a window with an EDR layer must keep SDR headroom so
// its rgba16float overshoot does not light up EDR output.
TEST_F(CALayerTreeTest, SDRLayerPinnedToSDRHeadroom) {
  if (@available(macOS 26, iOS 26, *)) {
  } else {
    GTEST_SKIP() << "contentsHeadroom requires macOS 26 / iOS 26.";
  }

  std::unique_ptr<ui::CARendererLayerTree> ca_layer_trees[2]{
      std::make_unique<ui::CARendererLayerTree>(true, true),
      std::make_unique<ui::CARendererLayerTree>(true, true),
  };
  CALayerProperties properties;
  properties.is_clipped = false;
  properties.clip_rect = gfx::Rect();
  properties.rect = gfx::Rect(0, 0, 256, 256);

  auto sdr_image = gfx::CreateIOSurface(gfx::Size(256, 256),
                                        viz::SinglePlaneFormat::kRGBA_F16);
  auto hdr_image = gfx::CreateIOSurface(gfx::Size(256, 256),
                                        viz::SinglePlaneFormat::kRGBA_F16);

  properties.io_surface = sdr_image;
  properties.color_space = gfx::ColorSpace::CreateSRGB();
  EXPECT_TRUE(ScheduleCALayer(ca_layer_trees[0].get(), &properties));
  ca_layer_trees[0]->CommitScheduledCALayers(
      superlayer_, nullptr, properties.rect.size(), properties.scale_factor);
  CALayer* sdr_content_layer = GetOnlyContentLayer();
  if (@available(macOS 26, iOS 26, *)) {
    EXPECT_EQ(sdr_content_layer.contentsHeadroom, 1.f);
  }

  properties.io_surface = hdr_image;
  properties.color_space = gfx::ColorSpace::CreateExtendedSRGB();
  EXPECT_TRUE(ScheduleCALayer(ca_layer_trees[1].get(), &properties));
  ca_layer_trees[1]->CommitScheduledCALayers(
      superlayer_, std::move(ca_layer_trees[0]), properties.rect.size(),
      properties.scale_factor);
  CALayer* hdr_content_layer = GetOnlyContentLayer();
  if (@available(macOS 26, iOS 26, *)) {
    EXPECT_EQ(hdr_content_layer.contentsHeadroom, 16.f);
  }
}

TEST_F(CALayerTreeTest, BackdropFilterBlur) {
  CALayerProperties properties;
  properties.rect = gfx::Rect(64, 64, 256, 256);
  properties.scale_factor = 2.0f;
  properties.backdrop_filters.push_back(
      ui::CABackdropBlurFilter{.blur_radius = 20.0f});
  properties.backdrop_filter_bounds =
      gfx::RRectF(gfx::RectF(properties.rect), 16.0f);

  std::unique_ptr<ui::CARendererLayerTree> ca_layer_tree;
  UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

  CALayer* transform_layer = GetOnlyTransformLayer();
  // Expect two sublayers: backdrop layer and content layer.
  ASSERT_EQ(2u, [[transform_layer sublayers] count]);
  CALayer* backdrop_layer = [transform_layer sublayers][0];
  CALayer* content_layer = [transform_layer sublayers][1];

  EXPECT_TRUE(
      [backdrop_layer isKindOfClass:NSClassFromString(@"CABackdropLayer")]);
  EXPECT_EQ(1u, [[backdrop_layer filters] count]);
  id filter = [backdrop_layer filters][0];
  // inputRadius should be scaled by 1 / scale_factor: 20.0 / 2.0 = 10.0.
  EXPECT_DOUBLE_EQ(10.0, [[filter valueForKey:@"inputRadius"] doubleValue]);

  // Position should match rect scaled by 1 / scale_factor: 64.0 / 2.0 = 32.0.
  EXPECT_DOUBLE_EQ(32.0, backdrop_layer.position.x);
  EXPECT_DOUBLE_EQ(32.0, backdrop_layer.position.y);
  EXPECT_DOUBLE_EQ(128.0, backdrop_layer.bounds.size.width);
  EXPECT_DOUBLE_EQ(128.0, backdrop_layer.bounds.size.height);

  EXPECT_DOUBLE_EQ(32.0, content_layer.position.x);
  EXPECT_DOUBLE_EQ(32.0, content_layer.position.y);
  EXPECT_DOUBLE_EQ(128.0, content_layer.bounds.size.width);
  EXPECT_DOUBLE_EQ(128.0, content_layer.bounds.size.height);

  // Representable bounds use cornerRadius, not the CAShapeLayer fallback.
  EXPECT_EQ(nil, backdrop_layer.mask);
  EXPECT_DOUBLE_EQ(8.0, backdrop_layer.cornerRadius);
}

TEST_F(CALayerTreeTest, BackdropFilterRemoval) {
  CALayerProperties properties;
  properties.rect = gfx::Rect(64, 64, 256, 256);
  properties.scale_factor = 2.0f;
  properties.backdrop_filters.push_back(
      ui::CABackdropBlurFilter{.blur_radius = 20.0f});

  std::unique_ptr<ui::CARendererLayerTree> ca_layer_tree;
  UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

  CALayer* transform_layer = GetOnlyTransformLayer();
  ASSERT_EQ(2u, [[transform_layer sublayers] count]);
  CALayer* backdrop_layer = [transform_layer sublayers][0];
  EXPECT_TRUE(
      [backdrop_layer isKindOfClass:NSClassFromString(@"CABackdropLayer")]);

  // Remove the backdrop filter; only the content layer should remain.
  properties.backdrop_filters.clear();
  UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);
  ASSERT_EQ(1u, [[transform_layer sublayers] count]);
  EXPECT_EQ(nil, backdrop_layer.superlayer);
  EXPECT_FALSE([[transform_layer sublayers][0]
      isKindOfClass:NSClassFromString(@"CABackdropLayer")]);

  // Re-add the backdrop filter; a new backdrop layer should be inserted
  // underneath the content layer.
  properties.backdrop_filters.push_back(
      ui::CABackdropBlurFilter{.blur_radius = 20.0f});
  UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);
  ASSERT_EQ(2u, [[transform_layer sublayers] count]);
  EXPECT_TRUE([[transform_layer sublayers][0]
      isKindOfClass:NSClassFromString(@"CABackdropLayer")]);
  EXPECT_FALSE([[transform_layer sublayers][1]
      isKindOfClass:NSClassFromString(@"CABackdropLayer")]);
}

TEST_F(CALayerTreeTest, BackdropFilterSiblingZOrder) {
  CALayerProperties back_sibling;
  back_sibling.rect = gfx::Rect(0, 0, 256, 256);
  back_sibling.background_color = SkColors::kRed;

  CALayerProperties middle_backdrop;
  middle_backdrop.rect = gfx::Rect(32, 32, 128, 128);
  middle_backdrop.background_color = SkColors::kTransparent;
  middle_backdrop.backdrop_filters.push_back(
      ui::CABackdropBlurFilter{.blur_radius = 16.0f});

  CALayerProperties front_sibling;
  front_sibling.rect = gfx::Rect(64, 64, 64, 64);
  front_sibling.background_color = SkColors::kBlue;

  auto tree = std::make_unique<ui::CARendererLayerTree>(true, true);
  EXPECT_TRUE(ScheduleCALayer(tree.get(), &back_sibling));
  EXPECT_TRUE(ScheduleCALayer(tree.get(), &middle_backdrop));
  EXPECT_TRUE(ScheduleCALayer(tree.get(), &front_sibling));
  tree->CommitScheduledCALayers(superlayer_, nullptr, gfx::Size(256, 256),
                                1.0f);

  // Expected back-to-front order: back sibling, backdrop layer, middle content
  // layer, front sibling. Layers are identified by their (distinct) widths.
  CALayer* transform_layer = GetOnlyTransformLayer();
  ASSERT_EQ(4u, [[transform_layer sublayers] count]);
  NSArray<CALayer*>* sublayers = [transform_layer sublayers];
  Class backdrop_class = NSClassFromString(@"CABackdropLayer");

  EXPECT_FALSE([sublayers[0] isKindOfClass:backdrop_class]);
  EXPECT_DOUBLE_EQ(256.0, sublayers[0].bounds.size.width);

  EXPECT_TRUE([sublayers[1] isKindOfClass:backdrop_class]);
  EXPECT_DOUBLE_EQ(32.0, sublayers[1].position.x);
  EXPECT_DOUBLE_EQ(128.0, sublayers[1].bounds.size.width);

  EXPECT_FALSE([sublayers[2] isKindOfClass:backdrop_class]);
  EXPECT_DOUBLE_EQ(32.0, sublayers[2].position.x);
  EXPECT_DOUBLE_EQ(128.0, sublayers[2].bounds.size.width);

  EXPECT_FALSE([sublayers[3] isKindOfClass:backdrop_class]);
  EXPECT_DOUBLE_EQ(64.0, sublayers[3].bounds.size.width);
}

TEST_F(CALayerTreeTest, BackdropFilterBlurRadiusUpdate) {
  CALayerProperties properties;
  properties.rect = gfx::Rect(64, 64, 256, 256);
  properties.scale_factor = 2.0f;
  properties.backdrop_filters.push_back(
      ui::CABackdropBlurFilter{.blur_radius = 50.0f});
  properties.backdrop_filter_bounds =
      gfx::RRectF(gfx::RectF(properties.rect), 16.0f);

  std::unique_ptr<ui::CARendererLayerTree> ca_layer_tree;
  UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

  CALayer* transform_layer = GetOnlyTransformLayer();
  ASSERT_EQ(2u, [[transform_layer sublayers] count]);
  CALayer* backdrop_layer = [transform_layer sublayers][0];
  CALayer* content_layer = [transform_layer sublayers][1];
  ASSERT_EQ(1u, [[backdrop_layer filters] count]);
  // inputRadius in CA points: 50.0 / 2.0 = 25.0.
  EXPECT_DOUBLE_EQ(25.0, [[[backdrop_layer filters][0]
                             valueForKey:@"inputRadius"] doubleValue]);

  // Changing only the blur radius reuses both CALayers and updates the filter.
  properties.backdrop_filters[0] =
      ui::CABackdropBlurFilter{.blur_radius = 60.0f};
  UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

  ASSERT_EQ(2u, [[transform_layer sublayers] count]);
  EXPECT_EQ(backdrop_layer, [transform_layer sublayers][0]);
  EXPECT_EQ(content_layer, [transform_layer sublayers][1]);
  ASSERT_EQ(1u, [[backdrop_layer filters] count]);
  // 60.0 / 2.0 = 30.0.
  EXPECT_DOUBLE_EQ(30.0, [[[backdrop_layer filters][0]
                             valueForKey:@"inputRadius"] doubleValue]);
}

TEST_F(CALayerTreeTest, BackdropFilterBoundsPadding) {
  CALayerProperties properties;
  // Content layer rect is expanded to a 64-pixel multiple (e.g. 896x576).
  properties.rect = gfx::Rect(0, -1, 896, 576);
  properties.scale_factor = 2.0f;
  properties.backdrop_filters.push_back(
      ui::CABackdropBlurFilter{.blur_radius = 40.0f});
  // The actual element border box is 880x560 with 24px corner radius.
  properties.backdrop_filter_bounds =
      gfx::RRectF(gfx::RectF(0, 0, 880, 560), 24.0f);

  std::unique_ptr<ui::CARendererLayerTree> ca_layer_tree;
  UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

  CALayer* transform_layer = GetOnlyTransformLayer();
  ASSERT_EQ(2u, [[transform_layer sublayers] count]);
  CALayer* backdrop_layer = [transform_layer sublayers][0];
  CALayer* content_layer = [transform_layer sublayers][1];

  // The content layer has the padded buffer size: 896/2 = 448, 576/2 = 288.
  EXPECT_DOUBLE_EQ(448.0, content_layer.bounds.size.width);
  EXPECT_DOUBLE_EQ(288.0, content_layer.bounds.size.height);

  // The backdrop layer MUST match backdrop_filter_bounds (440x280), NOT the
  // padded rect!
  EXPECT_DOUBLE_EQ(0.0, backdrop_layer.position.x);
  EXPECT_DOUBLE_EQ(0.0, backdrop_layer.position.y);
  EXPECT_DOUBLE_EQ(440.0, backdrop_layer.bounds.size.width);
  EXPECT_DOUBLE_EQ(280.0, backdrop_layer.bounds.size.height);

  // Representable bounds use cornerRadius, not the CAShapeLayer fallback.
  EXPECT_EQ(nil, backdrop_layer.mask);
  EXPECT_DOUBLE_EQ(12.0, backdrop_layer.cornerRadius);
}

TEST_F(CALayerTreeTest, BackdropFilterBoundsAsymmetricCorners) {
  CALayerProperties properties;
  properties.rect = gfx::Rect(0, 0, 280, 160);
  properties.scale_factor = 2.0f;
  properties.backdrop_filters.push_back(
      ui::CABackdropBlurFilter{.blur_radius = 30.0f});
  // Asymmetric corners: top-left 40, top-right 10, bottom-right 40,
  // bottom-left 10.
  properties.backdrop_filter_bounds =
      gfx::RRectF(gfx::RectF(0, 0, 280, 160), 40.0f, 40.0f, 10.0f, 10.0f, 40.0f,
                  40.0f, 10.0f, 10.0f);

  std::unique_ptr<ui::CARendererLayerTree> ca_layer_tree;
  UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

  CALayer* backdrop_layer = [GetOnlyTransformLayer() sublayers][0];
  ASSERT_NE(nil, backdrop_layer.mask);
  EXPECT_TRUE([backdrop_layer.mask isKindOfClass:[CAShapeLayer class]]);
  CAShapeLayer* shape_mask = (CAShapeLayer*)backdrop_layer.mask;
  EXPECT_NE(nil, shape_mask.path);
  EXPECT_DOUBLE_EQ(0.0, backdrop_layer.cornerRadius);
  EXPECT_DOUBLE_EQ(0.0, shape_mask.cornerRadius);
  EXPECT_EQ(nil, shape_mask.backgroundColor);
  EXPECT_NE(nil, shape_mask.fillColor);

  // Transitioning from complex asymmetric corners to a uniform radius should
  // remove the CAShapeLayer mask and switch to hardware cornerRadius.
  properties.backdrop_filter_bounds =
      gfx::RRectF(gfx::RectF(0, 0, 280, 160), 20.0f);
  UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);
  EXPECT_EQ(nil, backdrop_layer.mask);
  EXPECT_DOUBLE_EQ(10.0, backdrop_layer.cornerRadius);

  // Transitioning back from uniform radius to asymmetric corners should
  // reattach a CAShapeLayer mask and reset hardware cornerRadius/maskedCorners.
  properties.backdrop_filter_bounds =
      gfx::RRectF(gfx::RectF(0, 0, 280, 160), 40.0f, 40.0f, 10.0f, 10.0f, 40.0f,
                  40.0f, 10.0f, 10.0f);
  UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);
  ASSERT_NE(nil, backdrop_layer.mask);
  EXPECT_DOUBLE_EQ(0.0, backdrop_layer.cornerRadius);
  EXPECT_EQ(0U, backdrop_layer.maskedCorners);
}

TEST_F(CALayerTreeTest, BackdropFilterBoundsPartialCorners) {
  CALayerProperties properties;
  properties.rect = gfx::Rect(0, 0, 280, 160);
  properties.scale_factor = 2.0f;
  properties.backdrop_filters.push_back(
      ui::CABackdropBlurFilter{.blur_radius = 30.0f});
  // Top-left and top-right rounded (24px), bottom-right and bottom-left square
  // (0px). Should use hardware cornerRadius + maskedCorners.
  properties.backdrop_filter_bounds =
      gfx::RRectF(gfx::RectF(0, 0, 280, 160), 24.0f, 24.0f, 24.0f, 24.0f, 0.0f,
                  0.0f, 0.0f, 0.0f);

  std::unique_ptr<ui::CARendererLayerTree> ca_layer_tree;
  UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

  CALayer* backdrop_layer = [GetOnlyTransformLayer() sublayers][0];
  // Representable bounds use cornerRadius, not the CAShapeLayer fallback.
  EXPECT_EQ(nil, backdrop_layer.mask);
  EXPECT_DOUBLE_EQ(12.0, backdrop_layer.cornerRadius);
  EXPECT_EQ(CACornerMask(kCALayerMinXMinYCorner | kCALayerMaxXMinYCorner),
            backdrop_layer.maskedCorners);
}

TEST_F(CALayerTreeTest, BackdropFilterBoundsCircle) {
  CALayerProperties properties;
  properties.rect = gfx::Rect(0, 0, 160, 160);
  properties.scale_factor = 2.0f;
  properties.backdrop_filters.push_back(
      ui::CABackdropBlurFilter{.blur_radius = 30.0f});
  // Circle: width 160, height 160, radius 80.
  // Circles have uniform X and Y radii (kSingle), so they clip natively via
  // cornerRadius.
  properties.backdrop_filter_bounds =
      gfx::RRectF(SkRRect::MakeOval(SkRect::MakeXYWH(0, 0, 160, 160)));

  std::unique_ptr<ui::CARendererLayerTree> ca_layer_tree;
  UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

  CALayer* backdrop_layer = [GetOnlyTransformLayer() sublayers][0];
  // Representable bounds use cornerRadius, not the CAShapeLayer fallback.
  EXPECT_EQ(nil, backdrop_layer.mask);
  EXPECT_DOUBLE_EQ(40.0, backdrop_layer.cornerRadius);
}

TEST_F(CALayerTreeTest, BackdropFilterTypeChange) {
  // Without fullscreen low power mode, clear NV12 content is downgraded to a
  // regular CALayer, whereas protected content stays an
  // AVSampleBufferDisplayLayer.
  CALayerProperties properties;
  properties.io_surface =
      gfx::CreateIOSurface(gfx::Size(256, 256), viz::MultiPlaneFormat::kNV12);
  properties.backdrop_filters.push_back(
      ui::CABackdropBlurFilter{.blur_radius = 20.0f});

  std::unique_ptr<ui::CARendererLayerTree> ca_layer_tree;
  UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);
  CALayer* transform_layer = GetOnlyTransformLayer();
  ASSERT_EQ(2u, [[transform_layer sublayers] count]);
  CALayer* old_backdrop_layer = [transform_layer sublayers][0];
  EXPECT_TRUE(
      [old_backdrop_layer isKindOfClass:NSClassFromString(@"CABackdropLayer")]);
  EXPECT_FALSE([[transform_layer sublayers][1]
      isKindOfClass:[AVSampleBufferDisplayLayer class]]);

  // Changing the foreground layer type replaces the foreground CALayer while
  // reusing the backdrop CALayer underneath the new foreground content layer.
  properties.protected_video_type = gfx::ProtectedVideoType::kHardwareProtected;
  UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);
  EXPECT_EQ(transform_layer, GetOnlyTransformLayer());
  ASSERT_EQ(2u, [[transform_layer sublayers] count]);
  CALayer* new_backdrop_layer = [transform_layer sublayers][0];
  EXPECT_EQ(old_backdrop_layer, new_backdrop_layer);
  EXPECT_TRUE([[transform_layer sublayers][1]
      isKindOfClass:[AVSampleBufferDisplayLayer class]]);

  // Changing the type and removing the backdrop filter at the same time leaves
  // only the new content layer.
  properties.protected_video_type = gfx::ProtectedVideoType::kClear;
  properties.backdrop_filters.clear();
  UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);
  CALayer* content_layer = GetOnlyContentLayer();
  EXPECT_FALSE(
      [content_layer isKindOfClass:[AVSampleBufferDisplayLayer class]]);
  EXPECT_EQ(nil, new_backdrop_layer.superlayer);
}

TEST_F(CALayerTreeTest, BackdropFilterBoundsOval) {
  CALayerProperties properties;
  properties.rect = gfx::Rect(0, 0, 200, 100);
  properties.scale_factor = 2.0f;
  properties.backdrop_filters.push_back(
      ui::CABackdropBlurFilter{.blur_radius = 30.0f});
  // Non-circular oval: width 200, height 100 (rx != ry).
  // This requires a CAShapeLayer mask since CoreAnimation cornerRadius only
  // supports circular radii.
  properties.backdrop_filter_bounds =
      gfx::RRectF(SkRRect::MakeOval(SkRect::MakeXYWH(0, 0, 200, 100)));

  std::unique_ptr<ui::CARendererLayerTree> ca_layer_tree;
  UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

  CALayer* backdrop_layer = [GetOnlyTransformLayer() sublayers][0];
  ASSERT_NE(nil, backdrop_layer.mask);
  EXPECT_TRUE([backdrop_layer.mask isKindOfClass:[CAShapeLayer class]]);
  CAShapeLayer* shape_mask = (CAShapeLayer*)backdrop_layer.mask;
  EXPECT_NE(nil, shape_mask.path);
  EXPECT_DOUBLE_EQ(100.0, backdrop_layer.mask.bounds.size.width);
  EXPECT_DOUBLE_EQ(50.0, backdrop_layer.mask.bounds.size.height);
  EXPECT_DOUBLE_EQ(0.0, backdrop_layer.cornerRadius);
}

TEST_F(CALayerTreeTest, BackdropFilterBoundsCircleClipped) {
  CALayerProperties properties;
  properties.rect = gfx::Rect(0, 0, 160, 160);
  properties.scale_factor = 2.0f;
  properties.backdrop_filters.push_back(
      ui::CABackdropBlurFilter{.blur_radius = 30.0f});
  // Circle: width 160, height 160, radius 80.
  // Circles have uniform X and Y radii (kSingle), so they would clip natively
  // via cornerRadius if there were no clip.
  properties.backdrop_filter_bounds =
      gfx::RRectF(SkRRect::MakeOval(SkRect::MakeXYWH(0, 0, 160, 160)));
  properties.backdrop_filter_clip = gfx::RectF(20, 20, 140, 140);

  std::unique_ptr<ui::CARendererLayerTree> ca_layer_tree;
  UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

  // This now forces the use of a clipped path.
  CALayer* backdrop_layer = [GetOnlyTransformLayer() sublayers][0];
  ASSERT_NE(nil, backdrop_layer.mask);
  EXPECT_TRUE([backdrop_layer.mask isKindOfClass:[CAShapeLayer class]]);
  CAShapeLayer* shape_mask = (CAShapeLayer*)backdrop_layer.mask;
  EXPECT_NE(nil, shape_mask.path);
  EXPECT_DOUBLE_EQ(10.0, backdrop_layer.mask.bounds.origin.x);
  EXPECT_DOUBLE_EQ(10.0, backdrop_layer.mask.bounds.origin.y);
  EXPECT_DOUBLE_EQ(70.0, backdrop_layer.mask.bounds.size.width);
  EXPECT_DOUBLE_EQ(70.0, backdrop_layer.mask.bounds.size.height);
  EXPECT_DOUBLE_EQ(0.0, backdrop_layer.cornerRadius);
}

TEST_F(CALayerTreeTest, BackdropFilterBoundsOvalClipped) {
  CALayerProperties properties;
  properties.rect = gfx::Rect(0, 0, 200, 100);
  properties.scale_factor = 2.0f;
  properties.backdrop_filters.push_back(
      ui::CABackdropBlurFilter{.blur_radius = 30.0f});
  // Non-circular oval: width 200, height 100 (rx != ry).
  // This requires a CAShapeLayer mask since CoreAnimation cornerRadius only
  // supports circular radii.
  properties.backdrop_filter_bounds =
      gfx::RRectF(SkRRect::MakeOval(SkRect::MakeXYWH(0, 0, 200, 100)));
  // Additionally, add a clip that cuts into the rrect.
  properties.backdrop_filter_clip = gfx::RectF(20, 20, 180, 80);

  std::unique_ptr<ui::CARendererLayerTree> ca_layer_tree;
  UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

  CALayer* backdrop_layer = [GetOnlyTransformLayer() sublayers][0];
  ASSERT_NE(nil, backdrop_layer.mask);
  EXPECT_TRUE([backdrop_layer.mask isKindOfClass:[CAShapeLayer class]]);
  CAShapeLayer* shape_mask = (CAShapeLayer*)backdrop_layer.mask;
  EXPECT_NE(nil, shape_mask.path);
  EXPECT_DOUBLE_EQ(10.0, backdrop_layer.mask.bounds.origin.x);
  EXPECT_DOUBLE_EQ(10.0, backdrop_layer.mask.bounds.origin.y);
  EXPECT_DOUBLE_EQ(90.0, backdrop_layer.mask.bounds.size.width);
  EXPECT_DOUBLE_EQ(40.0, backdrop_layer.mask.bounds.size.height);
  EXPECT_DOUBLE_EQ(0.0, backdrop_layer.cornerRadius);
}

TEST_F(CALayerTreeTest, BackdropFilterBlurAndColorMatrix) {
  CALayerProperties properties;
  properties.rect = gfx::Rect(0, 0, 256, 256);
  properties.scale_factor = 2.0f;
  properties.backdrop_filters.push_back(
      ui::CABackdropBlurFilter{.blur_radius = 40.0f});
  std::array<float, 20> matrix = {
      1.2f, 0.0f, 0.0f, 0.0f, 0.1f,  //
      0.0f, 1.3f, 0.0f, 0.0f, 0.0f,  //
      0.0f, 0.0f, 1.4f, 0.0f, 0.0f,  //
      0.0f, 0.0f, 0.0f, 1.0f, 0.0f   //
  };
  properties.backdrop_filters.push_back(
      ui::CABackdropColorFilter{.color_matrix = matrix});

  std::unique_ptr<ui::CARendererLayerTree> ca_layer_tree;
  UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

  CALayer* backdrop_layer = [GetOnlyTransformLayer() sublayers][0];
  ASSERT_EQ(2u, [[backdrop_layer filters] count]);
  id blur_filter = [backdrop_layer filters][0];
  EXPECT_DOUBLE_EQ(20.0,
                   [[blur_filter valueForKey:@"inputRadius"] doubleValue]);

  id color_matrix_filter = [backdrop_layer filters][1];
  NSValue* matrix_value = [color_matrix_filter valueForKey:@"inputColorMatrix"];
  ASSERT_NE(nil, matrix_value);
  std::array<float, 20> actual_matrix = {};
  [matrix_value getValue:&actual_matrix size:sizeof(actual_matrix)];
  EXPECT_EQ(matrix, actual_matrix);

  // Update to colorMatrix-only (zero blur radius) and verify layer reuse.
  properties.backdrop_filters[0] =
      ui::CABackdropBlurFilter{.blur_radius = 0.0f};
  matrix[0] = 1.5f;
  properties.backdrop_filters[1] =
      ui::CABackdropColorFilter{.color_matrix = matrix};
  UpdateCALayerTree(ca_layer_tree, &properties, superlayer_);

  ASSERT_EQ(1u, [[backdrop_layer filters] count]);
  id updated_filter = [backdrop_layer filters][0];
  NSValue* updated_value = [updated_filter valueForKey:@"inputColorMatrix"];
  ASSERT_NE(nil, updated_value);
  [updated_value getValue:&actual_matrix size:sizeof(actual_matrix)];
  EXPECT_FLOAT_EQ(1.5f, actual_matrix[0]);
}

TEST_F(CALayerTreeTest, CABackdropLayerSPIHelpers) {
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(ui::kCoreAnimationBackdropFilter);
    EXPECT_FALSE(ui::CABackdropLayerSupported());
  }
  base::test::ScopedFeatureList scoped_feature_list{
      ui::kCoreAnimationBackdropFilter};
  EXPECT_TRUE(ui::CABackdropLayerSupported());
  EXPECT_NE(nil, ui::CreateCABackdropLayer());
  EXPECT_NE(nil, ui::CreateCABlurFilter(10.0));
  std::array<float, 20> matrix = {};
  EXPECT_NE(nil, ui::CreateCAColorMatrixFilter(matrix));
}

TEST(HDRCoperLayerTest, Formats) {
  gfx::HDRMetadata metadata_empty;
  auto io_surface_8888 = gfx::CreateIOSurface(
      gfx::Size(256, 256), viz::SinglePlaneFormat::kBGRA_8888);
  auto io_surface_f16 = gfx::CreateIOSurface(gfx::Size(256, 256),
                                             viz::SinglePlaneFormat::kRGBA_F16);
  auto cs_extended_linear = gfx::ColorSpace(
      gfx::ColorSpace::PrimaryID::P3, gfx::ColorSpace::TransferID::LINEAR_HDR);
  auto cs_g22 = gfx::ColorSpace(gfx::ColorSpace::PrimaryID::BT709,
                                gfx::ColorSpace::TransferID::GAMMA22);
  auto cs_g22_hdr = cs_g22.GetAsHDR();

  EXPECT_TRUE(metal::ShouldUseHDRCopier(io_surface_f16.get(), metadata_empty,
                                        cs_extended_linear));
  EXPECT_TRUE(metal::ShouldUseHDRCopier(io_surface_f16.get(), metadata_empty,
                                        cs_g22_hdr));
  EXPECT_FALSE(
      metal::ShouldUseHDRCopier(io_surface_f16.get(), metadata_empty, cs_g22));
  EXPECT_FALSE(metal::ShouldUseHDRCopier(io_surface_8888.get(), metadata_empty,
                                         cs_extended_linear));
  EXPECT_FALSE(metal::ShouldUseHDRCopier(io_surface_8888.get(), metadata_empty,
                                         cs_g22_hdr));
  EXPECT_FALSE(
      metal::ShouldUseHDRCopier(io_surface_8888.get(), metadata_empty, cs_g22));
}

}  // namespace gpu
