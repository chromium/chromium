// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_VIZ_SERVICE_DISPLAY_PIXEL_TEST_H_
#define COMPONENTS_VIZ_SERVICE_DISPLAY_PIXEL_TEST_H_

#include <memory>
#include <utility>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "cc/test/pixel_comparator.h"
#include "components/viz/client/client_resource_provider.h"
#include "components/viz/common/gpu/raster_context_provider.h"
#include "components/viz/common/quads/compositor_render_pass.h"
#include "components/viz/service/display/aggregated_frame.h"
#include "components/viz/service/display/output_surface.h"
#include "components/viz/service/display/skia_renderer.h"
#include "components/viz/service/display/software_renderer.h"
#include "components/viz/test/test_gpu_service_holder.h"
#include "components/viz/test/test_types.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gl/gl_implementation.h"

namespace cc {
class FakeOutputSurfaceClient;
}  // namespace cc

namespace viz {
class CopyOutputResult;
class DirectRenderer;
class DisplayResourceProvider;
class GpuServiceImpl;

// Viz pixel test base class. When SetUp() is called the appropriate
// DirectRenderer implementation is initialized based on RendererType
// parameter passed to the constructor.
//
// Use PixelTestWithParam as a parameterized test base class to run the same
// test with different renderers/graphics backends. If a test requires multiple
// parameters then PixelTest is the appropriate base class. One of the
// parameters would be passed to the PixelTest constructor to select the
// RendererType.
class PixelTest : public testing::Test {
 public:
  static constexpr char kGraphiteStr[] = "_graphite";
  static constexpr char kANGLEMetalStr[] = "_angle_metal";

  static bool IsANGLEMetal();

  explicit PixelTest(RendererType type);
  ~PixelTest() override;

  // testing::Test implementation.
  void SetUp() override;
  void TearDown() override;

  RendererType renderer_type() const { return renderer_type_; }

  const char* renderer_str() const {
    switch (renderer_type_) {
      case RendererType::kSoftware:
        return "software";
      case RendererType::kSkiaGL:
      case RendererType::kSkiaVk:
        return "skia";
      case RendererType::kSkiaGraphiteDawn:
      case RendererType::kSkiaGraphiteVulkan:
        return "graphite";
    }
  }

  bool is_software_renderer() const {
    return renderer_type_ == RendererType::kSoftware;
  }
  bool is_skia_graphite() const {
    return renderer_type_ == RendererType::kSkiaGraphiteDawn ||
           renderer_type_ == RendererType::kSkiaGraphiteVulkan;
  }

 protected:
  virtual gfx::SurfaceOrigin GetSurfaceOrigin() const;

  bool RunPixelTest(AggregatedRenderPassList* pass_list,
                    const base::FilePath& ref_file,
                    const cc::PixelComparator& comparator);

  bool RunPixelTest(AggregatedRenderPassList* pass_list,
                    std::vector<SkColor>* ref_pixels,
                    const cc::PixelComparator& comparator);

  bool RunPixelTest(AggregatedRenderPassList* pass_list,
                    SkBitmap ref_bitmap,
                    const cc::PixelComparator& comparator);

  bool RunPixelTest(AggregatedRenderPassList* pass_list,
                    AggregatedRenderPassList* ref_pass_list,
                    const cc::PixelComparator& comparator);

  bool RunPixelTestWithCopyOutputRequest(AggregatedRenderPassList* pass_list,
                                         AggregatedRenderPass* target,
                                         const base::FilePath& ref_file,
                                         const cc::PixelComparator& comparator);

  bool RunPixelTestWithCopyOutputRequestAndArea(
      AggregatedRenderPassList* pass_list,
      AggregatedRenderPass* target,
      const base::FilePath& ref_file,
      const cc::PixelComparator& comparator,
      const gfx::Rect* copy_rect);

  GpuServiceImpl* gpu_service() { return gpu_service_holder_->gpu_service(); }

  // Copies the contents of |source| into a software-backed TransferableResource
  // and imports that resource into `context_provider`.
  ResourceId AllocateAndFillSoftwareResource(
      scoped_refptr<RasterContextProvider> context_provider,
      const gfx::Size& size,
      const SkBitmap& source);

  // |scoped_feature_list_| must be the first member to ensure that it is
  // destroyed after any member that might be using it.
  base::test::ScopedFeatureList scoped_feature_list_;
  TestGpuServiceHolder::ScopedResetter gpu_service_resetter_;

  // For SkiaRenderer.
  raw_ptr<TestGpuServiceHolder> gpu_service_holder_ = nullptr;

  RendererSettings renderer_settings_;
  DebugRendererSettings debug_settings_;
  gfx::Size device_viewport_size_;
  gfx::DisplayColorSpaces display_color_spaces_;
  SurfaceDamageRectList surface_damage_rect_list_;
  std::unique_ptr<DisplayCompositorMemoryAndTaskController> display_controller_;
  std::unique_ptr<cc::FakeOutputSurfaceClient> output_surface_client_;
  std::unique_ptr<OutputSurface> output_surface_;
  std::unique_ptr<DisplayResourceProvider> resource_provider_;
  scoped_refptr<RasterContextProvider> child_context_provider_;
  std::unique_ptr<ClientResourceProvider> child_resource_provider_;
  std::unique_ptr<DirectRenderer> renderer_;
  raw_ptr<SoftwareRenderer> software_renderer_ = nullptr;
  std::unique_ptr<SkBitmap> result_bitmap_;
  // The tracked element rects that will be passed into renderer_->DrawFrame().
  // They should be in the coordinate space of the root render pass.
  TrackedElementRects initial_tracked_element_rects_;
  // The tracked element rects that are returned in the CopyOutputResult. They
  // should be in the coordinate space of the output bitmap.
  TrackedElementRects result_tracked_element_rects_;

 private:
  void SetUpSkiaRenderer(gfx::SurfaceOrigin output_surface_origin);
  void SetUpSoftwareRenderer();
  void FinishSetup();

  // Render |pass_list| and readback the |copy_rect| portion of |target| to
  // |result_bitmap_|.
  void RenderReadbackTargetAndAreaToResultBitmap(
      AggregatedRenderPassList* pass_list,
      AggregatedRenderPass* target,
      const gfx::Rect* copy_rect);

  void ReadbackResult(base::OnceClosure quit_run_loop,
                      std::unique_ptr<CopyOutputResult> result);

  const RendererType renderer_type_;
  std::unique_ptr<gl::DisableNullDrawGLBindings> enable_pixel_output_;
};

// Parameterized test helper with a single RendererType parameter.
class PixelTestWithParam : public PixelTest,
                           public testing::WithParamInterface<RendererType> {
 public:
  PixelTestWithParam();
};

}  // namespace viz

#endif  // COMPONENTS_VIZ_SERVICE_DISPLAY_PIXEL_TEST_H_
