// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/canvas/canvas2d/base_rendering_context_2d.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/byte_size.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "cc/base/math_util.h"
#include "cc/paint/paint_canvas.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_image.h"
#include "cc/paint/paint_op.h"
#include "cc/paint/paint_record.h"
#include "cc/test/fake_paint_image_generator.h"
#include "cc/test/paint_op_matchers.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "components/viz/test/test_context_provider.h"
#include "components/viz/test/test_raster_interface.h"
#include "gpu/GLES2/gl2extchromium.h"
#include "gpu/command_buffer/client/client_shared_image.h"
#include "gpu/command_buffer/common/shared_image_capabilities.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/command_buffer/common/sync_token.h"
#include "gpu/config/gpu_finch_features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_begin_layer_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_cssimagevalue_htmlcanvaselement_htmlimageelement_htmlvideoelement_imagebitmap_offscreencanvas_svgimageelement_videoframe.h"
#include "third_party/blink/renderer/core/css/css_property_value_set.h"
#include "third_party/blink/renderer/core/css/parser/css_parser.h"
#include "third_party/blink/renderer/core/css/resolver/font_style_resolver.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/geometry/dom_matrix.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_context_creation_attributes_core.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_performance_monitor.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_rendering_context.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_rendering_context_host.h"
#include "third_party/blink/renderer/core/html/canvas/html_canvas_element.h"
#include "third_party/blink/renderer/core/html/canvas/recording_test_utils.h"
#include "third_party/blink/renderer/core/html/canvas/unique_font_selector.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/imagebitmap/image_bitmap.h"
#include "third_party/blink/renderer/modules/canvas/canvas2d/canvas_filter.h"
#include "third_party/blink/renderer/modules/canvas/canvas2d/canvas_filter_test_utils.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/fonts/font_description.h"
#include "third_party/blink/renderer/platform/geometry/length.h"
#include "third_party/blink/renderer/platform/graphics/draw_looper_builder.h"
#include "third_party/blink/renderer/platform/graphics/exported_canvas_resource.h"
#include "third_party/blink/renderer/platform/graphics/flush_reason.h"
#include "third_party/blink/renderer/platform/graphics/gpu/shared_gpu_context.h"
#include "third_party/blink/renderer/platform/graphics/memory_managed_paint_recorder.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_filter.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_image.h"
#include "third_party/blink/renderer/platform/graphics/static_bitmap_image.h"
#include "third_party/blink/renderer/platform/graphics/test/gpu_compositing_test_platform.h"
#include "third_party/blink/renderer/platform/graphics/test/gpu_test_utils.h"
#include "third_party/blink/renderer/platform/graphics/test/test_webgraphics_shared_image_interface_provider.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/skia/include/core/SkAlphaType.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "third_party/skia/include/core/SkRect.h"
#include "third_party/skia/include/core/SkRefCnt.h"
#include "third_party/skia/include/core/SkTileMode.h"
#include "ui/gfx/color_space.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/hdr_metadata.h"

namespace blink {

class MemoryManagedPaintCanvas;

namespace {

using ::blink_testing::ParseFilter;
using ::blink_testing::RecordedOpsAre;
using ::cc::DrawImageOp;
using ::cc::PaintOpEq;
using ::cc::PaintOpIs;
using ::cc::RestoreOp;
using ::cc::SaveLayerOp;

// Test version of BaseRenderingContext2D. BaseRenderingContext2D can't be
// tested directly because it's an abstract class. This test class essentially
// just gives a definition to all pure virtual method, making it instantiable.
class TestRenderingContext2D final
    : public GarbageCollected<TestRenderingContext2D>,
      public BaseRenderingContext2D {
 public:
  explicit TestRenderingContext2D(
      V8TestingScope& scope,
      const CanvasContextCreationAttributesCore& attrs =
          CanvasContextCreationAttributesCore(),
      const gfx::Size& size = gfx::Size(300, 300))
      : BaseRenderingContext2D(
            MakeGarbageCollected<HTMLCanvasElement>(scope.GetDocument()),
            attrs,
            scheduler::GetSingleThreadTaskRunnerForTesting()),
        execution_context_(scope.GetExecutionContext()) {
    HostAsHTMLCanvasElement()->SetSize(size);
    ConfigureRecorder(size, /*is_graphite=*/false);
  }
  ~TestRenderingContext2D() override = default;

  // Returns the content of the paint recorder, leaving it empty.
  cc::PaintRecord FlushRecorder() { return Recorder()->ReleaseMainRecording(); }

  bool CanCreateBacking() override { return false; }

  MemoryManagedPaintCanvas* GetOrCreatePaintCanvas() override {
    return GetPaintCanvas();
  }
  using BaseRenderingContext2D::ConfigureRecorder;
  using BaseRenderingContext2D::CreateSharedImagePool;
  using BaseRenderingContext2D::CreateSharedImagePoolForSoftwareCompositor;
  using BaseRenderingContext2D::CreateSoftwareSurface;
  using BaseRenderingContext2D::FlushIfRecordingLimitExceeded;
  using BaseRenderingContext2D::Snapshot;
  using BaseRenderingContext2D::WritePixelsToBacking;
  void WillDraw(const gfx::Rect& dirty_rect,
                CanvasPerformanceMonitor::DrawType) override {}

  sk_sp<PaintFilter> StateGetFilter() override {
    return GetState().GetFilterForOffscreenCanvas({}, this);
  }

  CanvasRenderingContextHost* GetCanvasRenderingContextHost() const override {
    return nullptr;
  }

  void SetContextLost(LostContextMode context_lost_mode) {
    context_lost_mode_ = context_lost_mode;
  }

  void SetIsPaintable(bool is_paintable) { is_paintable_ = is_paintable; }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(execution_context_);
    BaseRenderingContext2D::Trace(visitor);
  }

  HTMLCanvasElement* HostAsHTMLCanvasElement() const override {
    return static_cast<HTMLCanvasElement*>(Host());
  }

  std::optional<cc::PaintRecord> FlushCanvasForTesting(
      FlushReason reason = FlushReason::kOther) {
    return FlushCanvas(reason);
  }

 private:
  void InitializeForRecording(cc::PaintCanvas* canvas) const override {
    if (restore_matrix_enabled_) {
      RestoreMatrixClipStack(canvas);
    }
  }

  std::optional<cc::PaintRecord> FlushCanvas(FlushReason reason) override {
    if (HasBacking()) {
      return BaseRenderingContext2D::FlushCanvas(reason);
    }
    return Recorder()->ReleaseMainRecording();
  }

  bool ResolveFont(const String& new_font) override {
    if (Host() == nullptr) {
      return false;
    }
    auto* style = CSSParser::ParseFont(new_font, execution_context_);
    if (style == nullptr) {
      return false;
    }
    auto* selector = Host()->GetFontSelector();
    std::optional<FontDescription> maybe_desc =
        FontStyleResolver::ComputeFont(*style, selector->BaseFontSelector());
    if (!maybe_desc.has_value()) {
      return false;
    }
    GetState().SetFont(maybe_desc.value(), selector);
    return true;
  }

  bool InitializeBacking() override { return false; }
  void ScheduleContextLostEvent() override {}

  // Implementing pure virtual functions from CanvasRenderingContext.
  scoped_refptr<StaticBitmapImage> GetImage() override { return nullptr; }

  bool IsComposited() const override { return false; }
  bool IsPaintable() const override { return is_paintable_; }
  void Stop() override {}

  Member<ExecutionContext> execution_context_;
  bool restore_matrix_enabled_ = true;
  bool is_paintable_ = true;
};

BeginLayerOptions* FilterOption(blink::V8TestingScope& scope,
                                const std::string& filter) {
  BeginLayerOptions* options = BeginLayerOptions::Create();
  options->setFilter(ParseFilter(scope, filter));
  return options;
}

TEST(BaseRenderingContextLayerTests, ContextLost) {
  test::TaskEnvironment task_environment;
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  V8TestingScope scope;
  auto* context = MakeGarbageCollected<TestRenderingContext2D>(scope);
  NonThrowableExceptionState exception_state;

  context->SetContextLost(CanvasRenderingContext::kRealLostContext);
  context->beginLayer(scope.GetScriptState(), BeginLayerOptions::Create(),
                      exception_state);
  context->endLayer(exception_state);

  EXPECT_THAT(context->FlushRecorder(), RecordedOpsAre());
}

TEST(BaseRenderingContextLayerTests, putImageDataThrowsInLayer) {
  test::TaskEnvironment task_environment;
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  V8TestingScope scope;
  auto* context = MakeGarbageCollected<TestRenderingContext2D>(scope);

  NonThrowableExceptionState no_exception;
  ImageData* image =
      context->createImageData(/*sw=*/10, /*sh=*/10, no_exception);
  // `putImageData` shouldn't throw on it's own.
  context->putImageData(image, /*dx=*/0, /*dy=*/0, no_exception);
  // Make sure the exception isn't caused by calling the function twice.
  context->putImageData(image, /*dx=*/0, /*dy=*/0, no_exception);
  // Calling again inside a layer should throw.
  context->beginLayer(scope.GetScriptState(), BeginLayerOptions::Create(),
                      no_exception);
  context->putImageData(image, /*dx=*/0, /*dy=*/0, scope.GetExceptionState());
  EXPECT_EQ(scope.GetExceptionState().CodeAs<DOMExceptionCode>(),
            DOMExceptionCode::kInvalidStateError);
}

TEST(BaseRenderingContextLayersCSSTests,
     FilterOperationsWithStyleResolutionHost) {
  test::TaskEnvironment task_environment;
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  V8TestingScope scope;
  auto* context = MakeGarbageCollected<TestRenderingContext2D>(scope);
  context->setFont("10px sans-serif");
  NonThrowableExceptionState exception_state;
  context->beginLayer(scope.GetScriptState(),
                      FilterOption(scope, "'blur(1em)'"), exception_state);
  context->endLayer(exception_state);

  cc::PaintFlags flags;
  flags.setImageFilter(
      sk_make_sp<BlurPaintFilter>(10.0f, 10.0f, SkTileMode::kDecal, nullptr));
  EXPECT_THAT(context->FlushRecorder(),
              RecordedOpsAre(DrawRecordOpEq(PaintOpEq<SaveLayerOp>(flags),
                                            PaintOpEq<RestoreOp>())));
}

TEST(BaseRenderingContext2DTest, GetPaintCanvasRequiresIsPaintable) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  auto* context = MakeGarbageCollected<TestRenderingContext2D>(scope);
  ASSERT_NE(context->Recorder(), nullptr);
  EXPECT_NE(context->GetPaintCanvas(), nullptr);

  context->SetIsPaintable(false);
  EXPECT_NE(context->Recorder(), nullptr);
  EXPECT_EQ(context->GetPaintCanvas(), nullptr);

  context->SetIsPaintable(true);
  EXPECT_NE(context->GetPaintCanvas(), nullptr);
}

TEST(BaseRenderingContext2DTest, RecordingLimits) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  auto* context = MakeGarbageCollected<TestRenderingContext2D>(scope);
  const MemoryManagedPaintRecorder* initial_recorder = context->Recorder();
  EXPECT_NE(initial_recorder, nullptr);
  EXPECT_EQ(context->max_recorded_op_bytes(),
            BaseRenderingContext2D::kMaxRecordedOpBytes);
  EXPECT_EQ(context->max_pinned_image_bytes(),
            BaseRenderingContext2D::kMaxPinnedImageBytes);

  context->ConfigureRecorder(gfx::Size(300, 300), /*is_graphite=*/true);
  EXPECT_EQ(context->Recorder(), initial_recorder);
  EXPECT_EQ(context->max_recorded_op_bytes(),
            BaseRenderingContext2D::kMaxRecordedOpGraphiteBytes);
  EXPECT_EQ(context->max_pinned_image_bytes(),
            BaseRenderingContext2D::kMaxPinnedImageBytes);

  context->ConfigureRecorder(gfx::Size(300, 300), /*is_graphite=*/false);
  EXPECT_EQ(context->Recorder(), initial_recorder);
  EXPECT_EQ(context->max_recorded_op_bytes(),
            BaseRenderingContext2D::kMaxRecordedOpBytes);
}

TEST(BaseRenderingContext2DTest, FlushIfRecordingLimitExceeded) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  auto* context = MakeGarbageCollected<TestRenderingContext2D>(scope);
  const size_t initial_op_count = context->Recorder()->TotalOpCount();

  // Under limit: no flush.
  context->fillRect(0, 0, 1, 1);
  EXPECT_GT(context->Recorder()->TotalOpCount(), initial_op_count);
  const size_t op_count_under_limit = context->Recorder()->TotalOpCount();
  context->FlushIfRecordingLimitExceeded();
  EXPECT_EQ(context->Recorder()->TotalOpCount(), op_count_under_limit);

  // Exceed op budget: FlushIfRecordingLimitExceeded flushes.
  while (context->Recorder()->TotalOpBytesUsed() <=
         context->max_recorded_op_bytes()) {
    context->fillRect(0, 0, 1, 1);
  }
  context->FlushIfRecordingLimitExceeded();
  EXPECT_EQ(context->Recorder()->TotalOpCount(), initial_op_count);

  // When printing and clear_frame() is true, no flush occurs even if over
  // limit.
  scope.GetDocument().SetPrinting(Document::kPrinting);
  while (context->Recorder()->TotalOpBytesUsed() <=
         context->max_recorded_op_bytes()) {
    context->fillRect(0, 0, 1, 1);
  }
  EXPECT_TRUE(context->clear_frame());
  const size_t printing_op_count = context->Recorder()->TotalOpCount();
  EXPECT_GT(printing_op_count, initial_op_count);
  context->FlushIfRecordingLimitExceeded();
  EXPECT_EQ(context->Recorder()->TotalOpCount(), printing_op_count);

  // When printing but clear_frame() is false, flushing does occur when over
  // limit.
  context->set_clear_frame(false);
  context->FlushIfRecordingLimitExceeded();
  EXPECT_EQ(context->Recorder()->TotalOpCount(), initial_op_count);
}

TEST(BaseRenderingContext2DTest,
     FlushIfRecordingLimitExceededReleasesDrawlessRecording) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  auto* context = MakeGarbageCollected<TestRenderingContext2D>(scope);
  context->CreateSoftwareSurface();
  NonThrowableExceptionState exception_state;

  // Establish a non-identity transform that must survive the recording reset.
  context->translate(10, 20);
  const size_t baseline_op_count = context->Recorder()->TotalOpCount();

  // Accumulate drawless state ops past the recording byte budget.
  while (context->Recorder()->ReleasableOpBytesUsed() <=
         context->max_recorded_op_bytes()) {
    context->save();
    context->restore(exception_state);
  }
  ASSERT_FALSE(context->Recorder()->HasReleasableDrawOps());
  EXPECT_GT(context->Recorder()->TotalOpCount(), baseline_op_count);

  context->FlushIfRecordingLimitExceeded();
  EXPECT_EQ(context->Recorder()->TotalOpCount(), baseline_op_count);
  EXPECT_TRUE(context->clear_frame());
  EXPECT_EQ(context->GetPaintCanvas()->getLocalToDevice(),
            SkM44::Translate(10, 20));
}

TEST(BaseRenderingContext2DTest,
     FlushIfRecordingLimitExceededKillswitchDisablesDrawlessRelease) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kReleaseDrawlessCanvasRecordingAtLimit);

  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  auto* context = MakeGarbageCollected<TestRenderingContext2D>(scope);
  context->CreateSoftwareSurface();
  NonThrowableExceptionState exception_state;

  while (context->Recorder()->ReleasableOpBytesUsed() <=
         context->max_recorded_op_bytes()) {
    context->save();
    context->restore(exception_state);
  }
  const size_t op_count_over_limit = context->Recorder()->TotalOpCount();

  context->FlushIfRecordingLimitExceeded();
  EXPECT_EQ(context->Recorder()->TotalOpCount(), op_count_over_limit);
}

TEST(BaseRenderingContext2DTest, HdrMetadata) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  const gfx::Size kSize(10, 10);
  gfx::HDRMetadata hdr_metadata;
  hdr_metadata.SetExtendedRangeWithHeadroom(2.f);

  CanvasContextCreationAttributesCore attrs;
  attrs.hdr_metadata = hdr_metadata;
  auto* context =
      MakeGarbageCollected<TestRenderingContext2D>(scope, attrs, kSize);
  context->CreateSoftwareSurface();

  ASSERT_TRUE(context->HasBacking());
  scoped_refptr<StaticBitmapImage> snapshot = context->Snapshot();
  ASSERT_TRUE(snapshot);
  EXPECT_EQ(snapshot->GetHdrMetadata(), hdr_metadata);
}

TEST(BaseRenderingContext2DTest, AllocatedBufferSizeSoftware) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  constexpr gfx::Size kSize(10, 10);

  auto* context = MakeGarbageCollected<TestRenderingContext2D>(
      scope, CanvasContextCreationAttributesCore(), kSize);
  context->CreateSoftwareSurface();

  ASSERT_TRUE(context->HasBacking());
  EXPECT_EQ(context->AllocatedBufferSize(),
            base::ByteSize(kSize.width() * kSize.height() * 4));
}

constexpr int kMaxTextureSize = 1024;

class BaseRenderingContext2DSharedImageTest : public testing::Test {
 public:
  void SetUp() override {
    test_context_provider_ = viz::TestContextProvider::CreateRaster();
    auto* test_raster = test_context_provider_->UnboundTestRasterInterface();
    test_raster->set_max_texture_size(kMaxTextureSize);
    test_raster->set_texture_format_bgra8888(true);
    test_raster->set_texture_half_float_linear(true);

    gpu::SharedImageCapabilities shared_image_caps;
    shared_image_caps.supports_scanout_shared_images = true;
#if BUILDFLAG(IS_WIN)
    shared_image_caps.shared_image_swap_chain = true;
#endif
    test_context_provider_->SharedImageInterface()->SetCapabilities(
        shared_image_caps);

    InitializeSharedGpuContext(test_context_provider_.get());
  }

  void TearDown() override { SharedGpuContext::Reset(); }

 protected:
  static constexpr gfx::Size kSize{10, 10};

  TestRenderingContext2D* CreateBackedContext(
      V8TestingScope& scope,
      RasterMode raster_mode = RasterMode::kGPU,
      gpu::SharedImageUsageSet shared_image_usage_flags =
          gpu::SHARED_IMAGE_USAGE_DISPLAY_READ |
          gpu::SHARED_IMAGE_USAGE_SCANOUT) {
    auto* context = MakeGarbageCollected<TestRenderingContext2D>(
        scope, CanvasContextCreationAttributesCore(), kSize);
    context->CreateSharedImagePool(raster_mode, shared_image_usage_flags);
    return context;
  }

  TestRenderingContext2D* CreateSingleBufferedContext(V8TestingScope& scope) {
    return CreateBackedContext(
        scope, RasterMode::kGPU,
        gpu::SHARED_IMAGE_USAGE_DISPLAY_READ | gpu::SHARED_IMAGE_USAGE_SCANOUT |
            gpu::SHARED_IMAGE_USAGE_CONCURRENT_READ_WRITE);
  }

  gpu::SyncToken GetSyncToken(const ExportedCanvasResource* resource) {
    return resource->GetSyncTokenForTesting();
  }

  test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  scoped_refptr<viz::TestContextProvider> test_context_provider_;
  ScopedTestingPlatformSupport<GpuCompositingTestPlatform> platform_;
};

TEST_F(BaseRenderingContext2DSharedImageTest, UnacceleratedOverlay) {
  V8TestingScope scope;
  auto* context = CreateBackedContext(scope, RasterMode::kCPU);
  ASSERT_TRUE(context->IsBackingValid());
  EXPECT_FALSE(context->Is2DCanvasAccelerated());

  auto resource = context->PaintRenderingResultsToResource(kBackBuffer,
                                                           FlushReason::kOther);
  ASSERT_TRUE(resource);
  auto shared_image = resource->GetSharedImageForTesting();
  ASSERT_TRUE(shared_image);
  EXPECT_EQ(shared_image->size(), kSize);
  EXPECT_EQ(shared_image->format(), viz::SharedImageFormat::N32Format());
  EXPECT_EQ(shared_image->alpha_type(), kPremul_SkAlphaType);
  EXPECT_EQ(shared_image->color_space(), gfx::ColorSpace::CreateSRGB());
  // We do not support single buffering for unaccelerated low latency canvas.
  EXPECT_FALSE(
      shared_image->usage().Has(gpu::SHARED_IMAGE_USAGE_CONCURRENT_READ_WRITE));
}

TEST_F(BaseRenderingContext2DSharedImageTest,
       UnacceleratedSharedImageRemainsInvalidAfterSharedGpuContextRecreation) {
  V8TestingScope scope;
  auto* context = CreateBackedContext(scope, RasterMode::kCPU);
  ASSERT_TRUE(context->IsBackingValid());

  // Hold onto an exported resource ref so that a subsequent
  // PaintRenderingResultsToResource() would have to allocate a new resource if
  // the backing were treated as valid.
  auto held_resource = context->PaintRenderingResultsToResource(
      kBackBuffer, FlushReason::kOther);
  ASSERT_TRUE(held_resource);

  context->fillRect(0, 0, 1, 1);
  context->FlushCanvasForTesting();

  // Recreate SharedGpuContext's context provider while the existing backing has
  // not yet been reset.
  SharedGpuContext::Reset();
  auto new_context_provider = viz::TestContextProvider::CreateRaster();
  InitializeSharedGpuContext(new_context_provider.get());

  EXPECT_FALSE(context->IsBackingValid());

  // Flushing software raster must not cause the backing to appear valid again.
  context->fillRect(1, 1, 1, 1);
  context->FlushCanvasForTesting();

  EXPECT_FALSE(context->IsBackingValid());
  EXPECT_FALSE(context->PaintRenderingResultsToResource(kBackBuffer,
                                                        FlushReason::kOther));

  SharedGpuContext::Reset();
}

TEST_F(BaseRenderingContext2DSharedImageTest, ResourceRecyclingViaSnapshot) {
  V8TestingScope scope;
  auto* context = CreateBackedContext(scope, RasterMode::kGPU);
  ASSERT_TRUE(context->IsBackingValid());

  // Same resource returned until the canvas is updated.
  auto image = context->PaintRenderingResultsToSnapshot(kBackBuffer);
  ASSERT_TRUE(image);
  auto new_image = context->PaintRenderingResultsToSnapshot(kBackBuffer);
  EXPECT_EQ(image->GetSharedImage(), new_image->GetSharedImage());
  EXPECT_EQ(
      context->PaintRenderingResultsToResource(kBackBuffer, FlushReason::kOther)
          ->GetSharedImageForTesting(),
      image->GetSharedImage());

  // Resource updated after draw.
  context->fillRect(0, 0, 1, 1);
  new_image = context->PaintRenderingResultsToSnapshot(kBackBuffer);
  EXPECT_NE(new_image->GetSharedImage(), image->GetSharedImage());

  // Resource recycled.
  auto original_shared_image = image->GetSharedImage();
  image.reset();
  context->fillRect(0, 0, 1, 1);
  EXPECT_EQ(
      original_shared_image,
      context->PaintRenderingResultsToSnapshot(kBackBuffer)->GetSharedImage());
}

TEST_F(BaseRenderingContext2DSharedImageTest, AllocatedBufferSizeAccelerated) {
  V8TestingScope scope;
  auto* context = CreateBackedContext(scope, RasterMode::kGPU);
  ASSERT_TRUE(context->IsBackingValid());
  EXPECT_TRUE(context->Is2DCanvasAccelerated());
  EXPECT_EQ(context->AllocatedBufferSize(),
            base::ByteSize(kSize.width() * kSize.height() * 4));
}

#if BUILDFLAG(IS_MAC)
// RGBA_8888 IOSurfaces cannot be imported by ANGLE's Vulkan backend or
// consumed by the VideoToolbox encoder, so the canvas must be BGRA_8888 when
// VIDEO_ENCODE_ACCELERATOR is set. A standalone OffscreenCanvas sets
// VIDEO_ENCODE_ACCELERATOR without SCANOUT.
TEST_F(BaseRenderingContext2DSharedImageTest,
       AcceleratedVideoEncodeAcceleratorUsesBGRA) {
  V8TestingScope scope;

  // Baseline: with neither SCANOUT nor VIDEO_ENCODE_ACCELERATOR the accelerated
  // canvas stays RGBA_8888.
  {
    auto* context = CreateBackedContext(scope, RasterMode::kGPU,
                                        gpu::SHARED_IMAGE_USAGE_DISPLAY_READ);
    ASSERT_TRUE(context->IsBackingValid());
    EXPECT_TRUE(context->Is2DCanvasAccelerated());

    auto resource = context->PaintRenderingResultsToResource(
        kBackBuffer, FlushReason::kOther);
    ASSERT_TRUE(resource);
    auto shared_image = resource->GetSharedImageForTesting();
    ASSERT_TRUE(shared_image);
    EXPECT_FALSE(shared_image->usage().HasAny(
        gpu::SHARED_IMAGE_USAGE_SCANOUT |
        gpu::SHARED_IMAGE_USAGE_VIDEO_ENCODE_ACCELERATOR));
    EXPECT_EQ(shared_image->format(), viz::SinglePlaneFormat::kRGBA_8888);
  }

  // Under kWebRtcMacSharedImageEncode, VIDEO_ENCODE_ACCELERATOR alone flips
  // the format to BGRA_8888.
  {
    base::test::ScopedFeatureList feature_list(
        features::kWebRtcMacSharedImageEncode);
    auto* context = CreateBackedContext(
        scope, RasterMode::kGPU,
        gpu::SHARED_IMAGE_USAGE_DISPLAY_READ |
            gpu::SHARED_IMAGE_USAGE_VIDEO_ENCODE_ACCELERATOR);
    ASSERT_TRUE(context->IsBackingValid());
    EXPECT_TRUE(context->Is2DCanvasAccelerated());

    auto resource = context->PaintRenderingResultsToResource(
        kBackBuffer, FlushReason::kOther);
    ASSERT_TRUE(resource);
    auto shared_image = resource->GetSharedImageForTesting();
    ASSERT_TRUE(shared_image);
    EXPECT_FALSE(shared_image->usage().Has(gpu::SHARED_IMAGE_USAGE_SCANOUT));
    EXPECT_TRUE(shared_image->usage().Has(
        gpu::SHARED_IMAGE_USAGE_VIDEO_ENCODE_ACCELERATOR));
    EXPECT_EQ(shared_image->format(), viz::SinglePlaneFormat::kBGRA_8888);
  }

  // Without the feature, VIDEO_ENCODE_ACCELERATOR does not change the format.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(features::kWebRtcMacSharedImageEncode);
    auto* context = CreateBackedContext(
        scope, RasterMode::kGPU,
        gpu::SHARED_IMAGE_USAGE_DISPLAY_READ |
            gpu::SHARED_IMAGE_USAGE_VIDEO_ENCODE_ACCELERATOR);
    ASSERT_TRUE(context->IsBackingValid());
    EXPECT_TRUE(context->Is2DCanvasAccelerated());

    auto resource = context->PaintRenderingResultsToResource(
        kBackBuffer, FlushReason::kOther);
    ASSERT_TRUE(resource);
    auto shared_image = resource->GetSharedImageForTesting();
    ASSERT_TRUE(shared_image);
    EXPECT_EQ(shared_image->format(), viz::SinglePlaneFormat::kRGBA_8888);
  }
}
#endif  // BUILDFLAG(IS_MAC)

class BaseRenderingContext2DSharedImageSyncTokenTest
    : public BaseRenderingContext2DSharedImageTest,
      public testing::WithParamInterface<bool> {
 public:
  BaseRenderingContext2DSharedImageSyncTokenTest() {
    if (GetParam()) {
      feature_list_.InitAndEnableFeature(
          ::features::kUseAutomaticSyncTokenManagement);
    } else {
      feature_list_.InitAndDisableFeature(
          ::features::kUseAutomaticSyncTokenManagement);
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         BaseRenderingContext2DSharedImageSyncTokenTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "AutomaticSyncTokens"
                                             : "ManualSyncTokens";
                         });

TEST_P(BaseRenderingContext2DSharedImageSyncTokenTest,
       ResourceRecyclingViaCanvasResource) {
  V8TestingScope scope;
  auto* context = CreateBackedContext(scope, RasterMode::kGPU);
  ASSERT_TRUE(context->IsBackingValid());
  EXPECT_TRUE(context->Is2DCanvasAccelerated());

  // Same resource and sync token if we query again without updating.
  auto resource = context->PaintRenderingResultsToResource(kBackBuffer,
                                                           FlushReason::kOther);
  auto sync_token = GetSyncToken(resource.get());
  ASSERT_TRUE(resource);
  auto shared_image = resource->GetSharedImageForTesting();
  ASSERT_TRUE(shared_image);
  EXPECT_EQ(shared_image->size(), kSize);
  EXPECT_EQ(shared_image->alpha_type(), kPremul_SkAlphaType);
  EXPECT_EQ(shared_image->color_space(), gfx::ColorSpace::CreateSRGB());
  EXPECT_FALSE(
      shared_image->usage().Has(gpu::SHARED_IMAGE_USAGE_CONCURRENT_READ_WRITE));
  // As it is an accelerated canvas, it will internally force it to RGBA8, or
  // BGRA8 on MacOS.
#if BUILDFLAG(IS_MAC)
  EXPECT_EQ(shared_image->format(), viz::SinglePlaneFormat::kBGRA_8888);
#else
  EXPECT_EQ(shared_image->format(), viz::SinglePlaneFormat::kRGBA_8888);
#endif
  EXPECT_EQ(
      resource->GetSharedImageForTesting(),
      context->PaintRenderingResultsToResource(kBackBuffer, FlushReason::kOther)
          ->GetSharedImageForTesting());
  EXPECT_EQ(sync_token, GetSyncToken(resource.get()));

  context->fillRect(0, 0, 1, 1);
  auto new_resource = context->PaintRenderingResultsToResource(
      kBackBuffer, FlushReason::kOther);
  EXPECT_NE(resource, new_resource);
  if (base::FeatureList::IsEnabled(
          ::features::kUseAutomaticSyncTokenManagement)) {
    EXPECT_FALSE(GetSyncToken(resource.get()).HasData());
    EXPECT_FALSE(GetSyncToken(new_resource.get()).HasData());
  } else {
    EXPECT_NE(GetSyncToken(resource.get()), GetSyncToken(new_resource.get()));
  }
  auto old_shared_image = resource->GetSharedImageForTesting();

  // Trigger resource recycling.
  resource.reset();

  context->fillRect(0, 0, 1, 1);
  auto resource_again = context->PaintRenderingResultsToResource(
      kBackBuffer, FlushReason::kOther);
  EXPECT_EQ(old_shared_image.get(), resource_again->GetSharedImageForTesting());
  if (base::FeatureList::IsEnabled(
          ::features::kUseAutomaticSyncTokenManagement)) {
    EXPECT_FALSE(GetSyncToken(resource_again.get()).HasData());
  } else {
    EXPECT_NE(sync_token, GetSyncToken(resource_again.get()));
  }
}

TEST_F(BaseRenderingContext2DSharedImageTest,
       SingleBufferedSnapshotDoesNotSupportConcurrentReadWrite) {
  V8TestingScope scope;
  TestRenderingContext2D* context = CreateSingleBufferedContext(scope);
  ASSERT_TRUE(context->IsSingleBuffered());

  // Single buffered canvas supports concurrent read/write, allowing scanout
  // while the canvas is drawn to.
  scoped_refptr<ExportedCanvasResource> resource =
      context->PaintRenderingResultsToResource(kBackBuffer,
                                               FlushReason::kOther);
  ASSERT_TRUE(resource);
  scoped_refptr<gpu::ClientSharedImage> resource_si =
      resource->GetSharedImageForTesting();
  ASSERT_TRUE(resource_si);
  EXPECT_TRUE(resource_si->usage().HasAll(
      gpu::SHARED_IMAGE_USAGE_CONCURRENT_READ_WRITE |
      gpu::SHARED_IMAGE_USAGE_SCANOUT));

  // Single buffered snapshots do not support concurrent read/write because they
  // are never re-written to.
  scoped_refptr<StaticBitmapImage> snapshot =
      context->PaintRenderingResultsToSnapshot(kBackBuffer);
  ASSERT_TRUE(snapshot);
  scoped_refptr<gpu::ClientSharedImage> snapshot_si =
      snapshot->GetSharedImage();
  ASSERT_TRUE(snapshot_si);
  EXPECT_TRUE(snapshot_si->usage().Has(gpu::SHARED_IMAGE_USAGE_SCANOUT));
  EXPECT_FALSE(
      snapshot_si->usage().Has(gpu::SHARED_IMAGE_USAGE_CONCURRENT_READ_WRITE));
}

TEST_F(BaseRenderingContext2DSharedImageTest,
       SingleBufferedSnapshotsAreCloned) {
  V8TestingScope scope;
  TestRenderingContext2D* context = CreateSingleBufferedContext(scope);
  ASSERT_TRUE(context->IsSingleBuffered());

  // Generate a first single-buffered frame.
  scoped_refptr<ExportedCanvasResource> resource1 =
      context->PaintRenderingResultsToResource(kBackBuffer,
                                               FlushReason::kOther);
  ASSERT_TRUE(resource1);
  scoped_refptr<gpu::ClientSharedImage> resource1_si =
      resource1->GetSharedImageForTesting();
  ASSERT_TRUE(resource1_si);

  // Taking a snapshot clones the frame.
  scoped_refptr<StaticBitmapImage> snapshot1 =
      context->PaintRenderingResultsToSnapshot(kBackBuffer);
  ASSERT_TRUE(snapshot1);
  scoped_refptr<gpu::ClientSharedImage> snapshot1_si =
      snapshot1->GetSharedImage();
  ASSERT_TRUE(snapshot1_si);
  EXPECT_NE(snapshot1_si, resource1_si);

  // The second frame reuses the same single buffered image.
  context->fillRect(0, 0, 1, 1);
  scoped_refptr<ExportedCanvasResource> resource2 =
      context->PaintRenderingResultsToResource(kBackBuffer,
                                               FlushReason::kOther);
  ASSERT_TRUE(resource2);
  EXPECT_EQ(resource2->GetSharedImageForTesting(), resource1_si);

  // A second snapshot produces another distinct clone.
  scoped_refptr<StaticBitmapImage> snapshot2 =
      context->PaintRenderingResultsToSnapshot(kBackBuffer);
  ASSERT_TRUE(snapshot2);
  EXPECT_NE(snapshot2->GetSharedImage(), resource1_si);
  EXPECT_NE(snapshot2->GetSharedImage(), snapshot1_si);
}

TEST_F(BaseRenderingContext2DSharedImageTest,
       SingleBufferedSnapshotsAreCached) {
  V8TestingScope scope;
  TestRenderingContext2D* context = CreateSingleBufferedContext(scope);
  ASSERT_TRUE(context->IsSingleBuffered());

  // Take a first snapshot.
  scoped_refptr<StaticBitmapImage> snapshot1 =
      context->PaintRenderingResultsToSnapshot(kBackBuffer);
  ASSERT_TRUE(snapshot1);
  scoped_refptr<gpu::ClientSharedImage> snapshot1_si =
      snapshot1->GetSharedImage();
  ASSERT_TRUE(snapshot1_si);

  // Taking another snapshot without drawing returns the same cached image.
  scoped_refptr<StaticBitmapImage> snapshot1_repeat =
      context->PaintRenderingResultsToSnapshot(kBackBuffer);
  ASSERT_TRUE(snapshot1_repeat);
  EXPECT_EQ(snapshot1_repeat->GetSharedImage(), snapshot1_si);

  // Taking a snapshot after drawing produces another distinct image.
  context->fillRect(0, 0, 1, 1);
  scoped_refptr<StaticBitmapImage> snapshot2 =
      context->PaintRenderingResultsToSnapshot(kBackBuffer);
  ASSERT_TRUE(snapshot2);
  EXPECT_NE(snapshot2->GetSharedImage(), snapshot1_si);
}

TEST_F(BaseRenderingContext2DSharedImageTest,
       SingleBufferedSnapshotReturnsNullOnContextLoss) {
  V8TestingScope scope;
  TestRenderingContext2D* context = CreateSingleBufferedContext(scope);

  test_context_provider_->GetTestRasterInterface()->LoseContextCHROMIUM(
      GL_GUILTY_CONTEXT_RESET_ARB, GL_INNOCENT_CONTEXT_RESET_ARB);
  EXPECT_EQ(context->Snapshot(), nullptr);
}

TEST_F(BaseRenderingContext2DSharedImageTest,
       LostExportedResourceIsReplacedOnDraw) {
  V8TestingScope scope;
  auto* context = CreateBackedContext(scope, RasterMode::kGPU);
  ASSERT_TRUE(context->IsBackingValid());

  auto resource1 = context->PaintRenderingResultsToResource(
      kBackBuffer, FlushReason::kOther);
  ASSERT_TRUE(resource1);
  auto shared_image1 = resource1->GetSharedImageForTesting();

  // Report `resource1` as lost and drop the sole external ref so the context
  // holds the only remaining ref to the resource.
  resource1->EndDisplayCompositorAccess(gpu::SyncToken(), /*is_lost=*/true);
  resource1.reset();
  EXPECT_FALSE(context->HasUnusedResourcesForTesting());

  // The next draw must still replace the lost target buffer rather than
  // reusing it in place, and must not recycle the lost resource into the pool.
  context->fillRect(0, 0, 1, 1);
  auto resource2 = context->PaintRenderingResultsToResource(
      kBackBuffer, FlushReason::kOther);
  ASSERT_TRUE(resource2);
  EXPECT_NE(resource2->GetSharedImageForTesting(), shared_image1);
  EXPECT_FALSE(context->HasUnusedResourcesForTesting());
}

TEST_F(BaseRenderingContext2DSharedImageTest,
       LostExportedResourcePreventsSecondExportFromRecycling) {
  V8TestingScope scope;
  auto* context = CreateBackedContext(scope, RasterMode::kGPU);
  ASSERT_TRUE(context->IsBackingValid());

  // Export the same frame twice without drawing in between so both exports
  // share the underlying resource.
  auto resource1a = context->PaintRenderingResultsToResource(
      kBackBuffer, FlushReason::kOther);
  auto resource1b = context->PaintRenderingResultsToResource(
      kBackBuffer, FlushReason::kOther);
  ASSERT_TRUE(resource1a);
  ASSERT_TRUE(resource1b);
  ASSERT_EQ(resource1a->GetSharedImageForTesting(),
            resource1b->GetSharedImageForTesting());

  // Draw to trigger copy-on-write so `resource1a` and `resource1b` are the
  // only remaining refs to the original resource.
  context->fillRect(0, 0, 1, 1);
  context->FlushCanvasForTesting();

  // Lose `resource1a`, then release `resource1b` cleanly as the final ref.
  // The original resource must not be recycled.
  resource1a->EndDisplayCompositorAccess(gpu::SyncToken(), /*is_lost=*/true);
  resource1a.reset();
  EXPECT_FALSE(context->HasUnusedResourcesForTesting());

  resource1b->EndDisplayCompositorAccess(gpu::SyncToken(), /*is_lost=*/false);
  resource1b.reset();
  EXPECT_FALSE(context->HasUnusedResourcesForTesting());
}

TEST_F(BaseRenderingContext2DSharedImageTest,
       LostExportedResourcePreventsSnapshotFromRecycling) {
  V8TestingScope scope;
  auto* context = CreateBackedContext(scope, RasterMode::kGPU);
  ASSERT_TRUE(context->IsBackingValid());

  // Create a snapshot and an exported resource sharing the same underlying
  // resource.
  auto snapshot = context->PaintRenderingResultsToSnapshot(kBackBuffer);
  auto resource = context->PaintRenderingResultsToResource(kBackBuffer,
                                                           FlushReason::kOther);
  ASSERT_TRUE(snapshot);
  ASSERT_TRUE(resource);
  ASSERT_EQ(snapshot->GetSharedImage(), resource->GetSharedImageForTesting());

  // Draw to trigger copy-on-write so `snapshot` and `resource` are the only
  // remaining refs to the original resource.
  context->fillRect(0, 0, 1, 1);
  context->FlushCanvasForTesting();

  // Lose `resource` while `snapshot` still holds a ref, then drop `snapshot`
  // as the final ref (whose MailboxRef release callback runs with
  // `is_lost=false`). The resource must not be recycled.
  resource->EndDisplayCompositorAccess(gpu::SyncToken(), /*is_lost=*/true);
  resource.reset();
  EXPECT_FALSE(context->HasUnusedResourcesForTesting());

  snapshot.reset();
  EXPECT_FALSE(context->HasUnusedResourcesForTesting());
}

TEST_F(BaseRenderingContext2DSharedImageTest,
       LostExportedResourceIsReplacedOnUnacceleratedOverlayDraw) {
  V8TestingScope scope;
  auto* context = CreateBackedContext(scope, RasterMode::kCPU);
  ASSERT_TRUE(context->IsBackingValid());
  EXPECT_FALSE(context->Is2DCanvasAccelerated());

  auto resource1 = context->PaintRenderingResultsToResource(
      kBackBuffer, FlushReason::kOther);
  ASSERT_TRUE(resource1);
  auto shared_image1 = resource1->GetSharedImageForTesting();

  // Report `resource1` as lost and drop the sole external ref so the context
  // holds the only remaining ref to the resource.
  resource1->EndDisplayCompositorAccess(gpu::SyncToken(), /*is_lost=*/true);
  resource1.reset();
  EXPECT_FALSE(context->HasUnusedResourcesForTesting());

  // The next draw and export must replace the lost resource in
  // `EndWriteAccess()` even though the context holds the only ref.
  context->fillRect(0, 0, 1, 1);
  auto resource2 = context->PaintRenderingResultsToResource(
      kBackBuffer, FlushReason::kOther);
  ASSERT_TRUE(resource2);
  EXPECT_NE(resource2->GetSharedImageForTesting(), shared_image1);
  EXPECT_FALSE(context->HasUnusedResourcesForTesting());
}

TEST(BaseRenderingContext2DTest,
     SoftwareCompositorLostExportedResourceIsNotRecycled) {
  test::TaskEnvironment task_environment;
  ScopedTestingPlatformSupport<GpuCompositingTestPlatform> platform;
  platform->SetGpuCompositingDisabled(true);
  SharedGpuContext::SetSharedImageInterfaceProviderForTesting(
      TestWebGraphicsSharedImageInterfaceProvider::Create());
  base::ScopedClosureRunner reset_shared_gpu_context(
      base::BindOnce(&SharedGpuContext::Reset));

  V8TestingScope scope;
  constexpr gfx::Size kSize(10, 10);
  auto* context = MakeGarbageCollected<TestRenderingContext2D>(
      scope, CanvasContextCreationAttributesCore(), kSize);
  context->CreateSharedImagePoolForSoftwareCompositor();
  ASSERT_TRUE(context->IsBackingValid());
  EXPECT_FALSE(context->Is2DCanvasAccelerated());

  // A cleanly released software-compositor export is recycled into the pool.
  auto resource1 = context->PaintRenderingResultsToResource(
      kBackBuffer, FlushReason::kOther);
  ASSERT_TRUE(resource1);
  auto shared_image1 = resource1->GetSharedImageForTesting();
  resource1->EndDisplayCompositorAccess(gpu::SyncToken(), /*is_lost=*/false);
  resource1.reset();
  EXPECT_TRUE(context->HasUnusedResourcesForTesting());

  // Next export reuses the recycled resource.
  auto resource2 = context->PaintRenderingResultsToResource(
      kBackBuffer, FlushReason::kOther);
  ASSERT_TRUE(resource2);
  EXPECT_EQ(resource2->GetSharedImageForTesting(), shared_image1);
  EXPECT_FALSE(context->HasUnusedResourcesForTesting());

  // Reporting the export as lost prevents recycling and forces a fresh
  // resource on the next export.
  resource2->EndDisplayCompositorAccess(gpu::SyncToken(), /*is_lost=*/true);
  resource2.reset();
  EXPECT_FALSE(context->HasUnusedResourcesForTesting());

  auto resource3 = context->PaintRenderingResultsToResource(
      kBackBuffer, FlushReason::kOther);
  ASSERT_TRUE(resource3);
  EXPECT_NE(resource3->GetSharedImageForTesting(), shared_image1);
}

// Tests that consecutive software snapshots reuse `PaintImage::ContentId` and
// retain the non-zero `SkImage::uniqueID()` when unmodified.
TEST(BaseRenderingContext2DTest,
     SoftwareSnapshotReusesContentIdWhenUnmodified) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  constexpr gfx::Size kSize(10, 10);

  auto* context = MakeGarbageCollected<TestRenderingContext2D>(
      scope, CanvasContextCreationAttributesCore(), kSize);
  context->CreateSoftwareSurface();
  EXPECT_EQ(context->GetSwSnapshotSkImageIdForTesting(), 0u);

  scoped_refptr<StaticBitmapImage> snapshot1 = context->Snapshot();
  ASSERT_TRUE(snapshot1);
  sk_sp<SkImage> sk_image1 =
      snapshot1->PaintImageForCurrentFrame().GetSwSkImage();
  ASSERT_TRUE(sk_image1);
  EXPECT_NE(sk_image1->uniqueID(), 0u);
  EXPECT_EQ(context->GetSwSnapshotSkImageIdForTesting(), sk_image1->uniqueID());

  scoped_refptr<StaticBitmapImage> snapshot2 = context->Snapshot();
  ASSERT_TRUE(snapshot2);
  EXPECT_EQ(context->GetSwSnapshotSkImageIdForTesting(), sk_image1->uniqueID());
  EXPECT_EQ(snapshot2->PaintImageForCurrentFrame().GetContentIdForFrame(0u),
            snapshot1->PaintImageForCurrentFrame().GetContentIdForFrame(0u));
}

// Tests that rasterizing a PaintRecord to the software surface resets the
// remembered `SkImage::uniqueID()` to `0u` and mints a new
// `PaintImage::ContentId` on the next snapshot.
TEST(BaseRenderingContext2DTest, SoftwareSnapshotResetsSkImageIdOnRaster) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  constexpr gfx::Size kSize(10, 10);

  auto* context = MakeGarbageCollected<TestRenderingContext2D>(
      scope, CanvasContextCreationAttributesCore(), kSize);
  context->CreateSoftwareSurface();

  scoped_refptr<StaticBitmapImage> snapshot1 = context->Snapshot();
  ASSERT_TRUE(snapshot1);
  ASSERT_NE(context->GetSwSnapshotSkImageIdForTesting(), 0u);

  context->fillRect(0, 0, 1, 1);
  context->FlushCanvasForTesting();
  EXPECT_EQ(context->GetSwSnapshotSkImageIdForTesting(), 0u);

  scoped_refptr<StaticBitmapImage> snapshot2 = context->Snapshot();
  ASSERT_TRUE(snapshot2);
  sk_sp<SkImage> sk_image2 =
      snapshot2->PaintImageForCurrentFrame().GetSwSkImage();
  ASSERT_TRUE(sk_image2);
  EXPECT_NE(sk_image2->uniqueID(), 0u);
  EXPECT_EQ(context->GetSwSnapshotSkImageIdForTesting(), sk_image2->uniqueID());
  EXPECT_NE(snapshot2->PaintImageForCurrentFrame().GetContentIdForFrame(0u),
            snapshot1->PaintImageForCurrentFrame().GetContentIdForFrame(0u));
}

// Tests that writing pixels directly to the software surface resets the
// remembered `SkImage::uniqueID()` to `0u` and mints a new
// `PaintImage::ContentId` on the next snapshot.
TEST(BaseRenderingContext2DTest, SoftwareSnapshotResetsSkImageIdOnWritePixels) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  constexpr gfx::Size kSize(10, 10);

  auto* context = MakeGarbageCollected<TestRenderingContext2D>(
      scope, CanvasContextCreationAttributesCore(), kSize);
  context->CreateSoftwareSurface();

  scoped_refptr<StaticBitmapImage> snapshot1 = context->Snapshot();
  ASSERT_TRUE(snapshot1);
  ASSERT_NE(context->GetSwSnapshotSkImageIdForTesting(), 0u);

  constexpr uint32_t kPixel = 0xFF00FF00u;
  ASSERT_TRUE(context->WritePixelsToBacking(SkImageInfo::MakeN32Premul(1, 1),
                                            &kPixel, sizeof(kPixel), 0, 0));
  EXPECT_EQ(context->GetSwSnapshotSkImageIdForTesting(), 0u);

  scoped_refptr<StaticBitmapImage> snapshot2 = context->Snapshot();
  ASSERT_TRUE(snapshot2);
  sk_sp<SkImage> sk_image2 =
      snapshot2->PaintImageForCurrentFrame().GetSwSkImage();
  ASSERT_TRUE(sk_image2);
  EXPECT_NE(sk_image2->uniqueID(), 0u);
  EXPECT_EQ(context->GetSwSnapshotSkImageIdForTesting(), sk_image2->uniqueID());
  EXPECT_NE(snapshot2->PaintImageForCurrentFrame().GetContentIdForFrame(0u),
            snapshot1->PaintImageForCurrentFrame().GetContentIdForFrame(0u));
}

TEST(BaseRenderingContext2DTest, SubnormalFloatsDisabledDuringSoftwareRaster) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  const gfx::Size kSize(10, 10);
  auto* context = MakeGarbageCollected<TestRenderingContext2D>(
      scope, CanvasContextCreationAttributesCore(), kSize);
  context->CreateSoftwareSurface();
  ASSERT_TRUE(context->HasBacking());

  auto generator = sk_make_sp<cc::FakePaintImageGenerator>(
      SkImageInfo::MakeN32Premul(10, 10), base::BindLambdaForTesting([]() {
        EXPECT_TRUE(cc::ScopedSubnormalFloatDisabler::
                        IsUnsupportedOrActiveForTesting());
      }));
  PaintImage paint_image = PaintImageBuilder::WithDefault()
                               .set_id(PaintImage::GetNextId())
                               .set_paint_image_generator(generator)
                               .TakePaintImage();
  context->GetOrCreatePaintCanvas()->drawImage(paint_image, 0, 0,
                                               SkSamplingOptions(), nullptr);
  ASSERT_TRUE(
      cc::ScopedSubnormalFloatDisabler::IsUnsupportedOrInactiveForTesting());
  context->FlushCanvasForTesting(FlushReason::kOther);
  EXPECT_EQ(generator->frames_decoded().size(), 1u);
  EXPECT_TRUE(
      cc::ScopedSubnormalFloatDisabler::IsUnsupportedOrInactiveForTesting());
}

}  // namespace
}  // namespace blink
