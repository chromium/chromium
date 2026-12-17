// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/offscreencanvas/offscreen_canvas.h"

#include <limits>
#include <optional>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/platform_thread.h"
#include "components/viz/common/resources/release_callback.h"
#include "components/viz/common/resources/transferable_resource.h"
#include "components/viz/test/test_context_provider.h"
#include "components/viz/test/test_raster_interface.h"
#include "gpu/command_buffer/client/client_shared_image.h"
#include "gpu/command_buffer/client/shared_image_interface.h"
#include "gpu/command_buffer/client/test_shared_image_interface.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/command_buffer/common/sync_token.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "services/viz/public/mojom/hit_test/hit_test_region_list.mojom-blink.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_draw_listener.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_image_source.h"
#include "third_party/blink/renderer/core/html/canvas/html_canvas_element.h"
#include "third_party/blink/renderer/core/html/canvas/unique_font_selector.h"
#include "third_party/blink/renderer/core/imagebitmap/image_bitmap.h"
#include "third_party/blink/renderer/modules/canvas/canvas2d/base_rendering_context_2d.h"
#include "third_party/blink/renderer/modules/canvas/canvas2d/canvas_rendering_context_2d.h"
#include "third_party/blink/renderer/modules/canvas/htmlcanvas/html_canvas_element_module.h"
#include "third_party/blink/renderer/modules/canvas/imagebitmap/image_bitmap_rendering_context.h"
#include "third_party/blink/renderer/modules/canvas/imagebitmap/image_bitmap_source_util.h"
#include "third_party/blink/renderer/modules/canvas/offscreencanvas2d/offscreen_canvas_rendering_context_2d.h"
#include "third_party/blink/renderer/platform/graphics/accelerated_static_bitmap_image.h"
#include "third_party/blink/renderer/platform/graphics/dom_node_id.h"
#include "third_party/blink/renderer/platform/graphics/exported_canvas_resource.h"
#include "third_party/blink/renderer/platform/graphics/gpu/shared_gpu_context.h"
#include "third_party/blink/renderer/platform/graphics/image_orientation.h"
#include "third_party/blink/renderer/platform/graphics/test/gpu_test_utils.h"
#include "third_party/blink/renderer/platform/graphics/test/mock_compositor_frame_sink.h"
#include "third_party/blink/renderer/platform/graphics/test/mock_embedded_frame_sink_provider.h"
#include "third_party/blink/renderer/platform/graphics/test/test_webgraphics_shared_image_interface_provider.h"
#include "third_party/blink/renderer/platform/graphics/unaccelerated_static_bitmap_image.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "third_party/skia/include/core/SkSurface.h"

using ::testing::_;
using ::testing::Combine;
using ::testing::ValuesIn;

namespace blink {

namespace {

using ::testing::TestWithParam;
using ::testing::Values;

constexpr uint32_t kClientId = 2;
constexpr uint32_t kSinkId = 1;

struct TestParams {
  bool alpha;
  bool desynchronized;
};

class AcceleratedCompositingTestPlatform
    : public blink::TestingPlatformSupport {
 public:
  bool IsGpuCompositingDisabled() const override { return false; }
};

class TestCanvasDrawListener : public GarbageCollected<TestCanvasDrawListener>,
                               public CanvasDrawListener {
 public:
  TestCanvasDrawListener() = default;

  NewFrameCallback GetNewFrameCallback() override { return {}; }

  bool CanDiscardAlpha() const override { return false; }

  bool NeedsNewFrame() const override { return true; }

  void RequestFrame() override {}
};

// Test SharedImageInterface that captures the most recently allocated software
// compositor SharedImage for pixel inspection.
class CapturingSharedImageInterface final
    : public gpu::TestSharedImageInterface {
 public:
  scoped_refptr<gpu::ClientSharedImage> CreateSharedImageForSoftwareCompositor(
      const gpu::SharedImageInfo& si_info) override {
    auto si =
        gpu::TestSharedImageInterface::CreateSharedImageForSoftwareCompositor(
            si_info);
    last_software_si_ = si;
    return si;
  }

  // Transfers ownership of the captured SharedImage out of this interface to
  // break the `CapturingSharedImageInterface` <-> `ClientSharedImage::sii_`
  // reference cycle.
  scoped_refptr<gpu::ClientSharedImage> TakeLastSoftwareSharedImage() {
    return std::move(last_software_si_);
  }

 protected:
  ~CapturingSharedImageInterface() override = default;

 private:
  scoped_refptr<gpu::ClientSharedImage> last_software_si_;
};

// Creates a 4-quadrant `StaticBitmapImage` with coded storage dimensions
// `coded_width` x `coded_height` and metadata `orientation`:
//   TL = red, TR = green, BL = blue, BR = yellow.
scoped_refptr<UnacceleratedStaticBitmapImage> CreateOrientedTestImage(
    int coded_width,
    int coded_height,
    ImageOrientationEnum orientation,
    bool origin_clean,
    SkAlphaType alpha_type = kPremul_SkAlphaType) {
  SkBitmap bitmap;
  bitmap.allocPixels(
      SkImageInfo::MakeN32(coded_width, coded_height, alpha_type));
  const int half_w = coded_width / 2;
  const int half_h = coded_height / 2;
  bitmap.erase(SK_ColorRED, SkIRect::MakeXYWH(0, 0, half_w, half_h));
  bitmap.erase(SK_ColorGREEN,
               SkIRect::MakeXYWH(half_w, 0, coded_width - half_w, half_h));
  bitmap.erase(SK_ColorBLUE,
               SkIRect::MakeXYWH(0, half_h, half_w, coded_height - half_h));
  bitmap.erase(SK_ColorYELLOW,
               SkIRect::MakeXYWH(half_w, half_h, coded_width - half_w,
                                 coded_height - half_h));
  bitmap.setImmutable();
  auto image = UnacceleratedStaticBitmapImage::Create(
      SkImages::RasterFromBitmap(bitmap), orientation);
  image->SetOriginClean(origin_clean);
  return image;
}

// Verifies the 4 corners of a `CreateOrientedTestImage` rotated 90 deg CW
// (`kOriginRightTop`): TL=blue, TR=red, BL=yellow, BR=green.
void ExpectExif6Corners(const SkPixmap& pixmap) {
  const int max_x = pixmap.width() - 1;
  const int max_y = pixmap.height() - 1;
  EXPECT_EQ(pixmap.getColor(0, 0), SK_ColorBLUE);
  EXPECT_EQ(pixmap.getColor(max_x, 0), SK_ColorRED);
  EXPECT_EQ(pixmap.getColor(0, max_y), SK_ColorYELLOW);
  EXPECT_EQ(pixmap.getColor(max_x, max_y), SK_ColorGREEN);
}

}  // unnamed namespace

class OffscreenCanvasTest : public ::testing::Test,
                            public ::testing::WithParamInterface<TestParams> {
 protected:
  OffscreenCanvasTest();
  void SetUp() override;
  void TearDown() override;

  OffscreenCanvas& offscreen_canvas() const { return *offscreen_canvas_; }
  BaseRenderingContext2D* Context() const { return context_.Get(); }
  CanvasResourceDispatcher* Dispatcher() const {
    return offscreen_canvas_->GetOrCreateResourceDispatcher();
  }
  bool HasResourceDispatcher() const {
    return offscreen_canvas_->frame_dispatcher_ != nullptr;
  }

  void RunInTask(base::FunctionRef<void()> callback) {
    base::RunLoop run_loop;
    GetWindow()
        ->GetTaskRunner(TaskType::kInternalDefault)
        ->PostTask(FROM_HERE, base::BindLambdaForTesting([&]() {
                     callback();
                     run_loop.Quit();
                   }));
    run_loop.Run();
  }
  ScriptState* GetScriptState() const {
    return ToScriptStateForMainWorld(GetDocument().GetFrame());
  }

  LocalDOMWindow* GetWindow() const {
    return web_view_helper_->GetWebView()
        ->MainFrameImpl()
        ->GetFrame()
        ->DomWindow();
  }

  Document& GetDocument() const { return *GetWindow()->document(); }

  base::WeakPtr<WebGraphicsSharedImageInterfaceProvider>
  shared_image_interface_provider() {
    return test_web_shared_image_interface_provider_->GetWeakPtr();
  }

  HTMLCanvasElement* GetCanvasElement() const { return canvas_element_; }

  viz::TestRasterInterface* GetRasterInterface() {
    return test_context_provider_->GetTestRasterInterface();
  }

  static uint32_t FrameGenerationOf(const UniqueFontSelector& selector) {
    return selector.frame_generation_;
  }

 private:
  test::TaskEnvironment task_environment_;
  std::unique_ptr<frame_test_helpers::WebViewHelper> web_view_helper_;
  Persistent<OffscreenCanvas> offscreen_canvas_;
  Persistent<OffscreenCanvasRenderingContext2D> context_;
  Persistent<HTMLCanvasElement> canvas_element_;
  scoped_refptr<viz::TestContextProvider> test_context_provider_;
  std::unique_ptr<
      ScopedTestingPlatformSupport<AcceleratedCompositingTestPlatform>>
      accelerated_compositing_scope_;
  std::unique_ptr<WebGraphicsSharedImageInterfaceProvider>
      test_web_shared_image_interface_provider_;
};

OffscreenCanvasTest::OffscreenCanvasTest() = default;

void OffscreenCanvasTest::SetUp() {
  test_context_provider_ = viz::TestContextProvider::CreateRaster();
  InitializeSharedGpuContext(test_context_provider_.get(),
                             /*cache=*/nullptr, SetIsContextLost::kSetToFalse);

  web_view_helper_ = std::make_unique<frame_test_helpers::WebViewHelper>();
  web_view_helper_->Initialize();
  accelerated_compositing_scope_ = std::make_unique<
      ScopedTestingPlatformSupport<AcceleratedCompositingTestPlatform>>();

  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<body><canvas id='c'></canvas></body>");

  canvas_element_ =
      To<HTMLCanvasElement>(GetDocument().getElementById(AtomicString("c")));

  DummyExceptionStateForTesting exception_state;
  offscreen_canvas_ = HTMLCanvasElementModule::transferControlToOffscreen(
      ToScriptStateForMainWorld(GetWindow()->GetFrame()), *canvas_element_,
      exception_state);
  // |offscreen_canvas_| should inherit the FrameSinkId from |canvas_element|s
  // SurfaceLayerBridge, but in tests this id is zero; fill it up by hand.
  offscreen_canvas_->SetFrameSinkIdForTesting(kClientId, kSinkId);

  CanvasContextCreationAttributesCore attrs;
  if (testing::UnitTest::GetInstance()->current_test_info()->value_param()) {
    attrs.alpha = GetParam().alpha;
    attrs.desynchronized = GetParam().desynchronized;
  }
  context_ = static_cast<OffscreenCanvasRenderingContext2D*>(
      offscreen_canvas_->GetCanvasRenderingContext(
          GetWindow(), CanvasRenderingContext::CanvasRenderingAPI::k2D, attrs));

  test_web_shared_image_interface_provider_ =
      TestWebGraphicsSharedImageInterfaceProvider::Create();
}

void OffscreenCanvasTest::TearDown() {
  CanvasRenderingContext::GetCanvasPerformanceMonitor().ResetForTesting();
  SharedGpuContext::Reset();
  test_context_provider_.reset();
  // destruction order matters due to nested TestPlatformSupport instance.
  accelerated_compositing_scope_ = nullptr;
  web_view_helper_ = nullptr;
}

TEST_F(OffscreenCanvasTest, AnimationNotInitiallySuspended) {
  ScriptState::Scope scope(GetScriptState());
  EXPECT_FALSE(Dispatcher()->IsAnimationSuspended());
}

TEST_F(OffscreenCanvasTest, AnimationUsesSyntheticTimerWhenHidden) {
  ScriptState::Scope scope(GetScriptState());
  ScopedAllowSyntheticTimingForCanvasCaptureForTest timer_feature(true);

  // We need a resource dispatcher, else this all gets queued until we get one.
  offscreen_canvas().GetOrCreateResourceDispatcher();

  // Cause the page to be hidden.
  GetDocument().GetPage()->SetVisibilityState(
      mojom::blink::PageVisibilityState::kHidden, /*is_initial_state=*/false);
  EXPECT_EQ(GetDocument().GetPage()->GetVisibilityState(),
            mojom::blink::PageVisibilityState::kHidden);

  // Without capture, animation should be suspended.
  EXPECT_EQ(GetCanvasElement()->GetAnimationStateForTesting(),
            OffscreenCanvasPlaceholder::AnimationState::kSuspended);

  // Cause the canvas to believe that it's being captured, and verify that we're
  // now using synthetic timing.
  auto* listener = MakeGarbageCollected<TestCanvasDrawListener>();
  GetCanvasElement()->AddListener(listener);
  EXPECT_EQ(
      GetCanvasElement()->GetAnimationStateForTesting(),
      OffscreenCanvasPlaceholder::AnimationState::kActiveWithSyntheticTiming);
  GetCanvasElement()->RemoveListener(listener);
}

TEST_F(OffscreenCanvasTest, SwitchFrameByCanvasImageSource) {
  auto* canvas = OffscreenCanvas::Create(GetScriptState(), 100, 100);
  // Make sure the canvas has the context.
  ASSERT_TRUE(canvas->GetCanvasRenderingContext(
      GetDocument().GetExecutionContext(),
      CanvasRenderingContext::CanvasRenderingAPI::k2D, {}));
  auto* selector = canvas->GetFontSelector();
  uint32_t original_generation = FrameGenerationOf(*selector);

  // GetSourceImageForCanvas() should call UniqueFontSelector::DidSwitchFrame().
  SourceImageStatus source_image_status;
  canvas->GetSourceImageForCanvas(&source_image_status, {100, 100});
  EXPECT_GT(FrameGenerationOf(*selector), original_generation);
}

TEST_F(OffscreenCanvasTest, SwitchFrameByImageBitmapSource) {
  auto* canvas = OffscreenCanvas::Create(GetScriptState(), 100, 100);
  // Make sure the canvas has the context.
  ASSERT_TRUE(canvas->GetCanvasRenderingContext(
      GetDocument().GetExecutionContext(),
      CanvasRenderingContext::CanvasRenderingAPI::k2D, {}));
  auto* selector = canvas->GetFontSelector();
  uint32_t original_generation = FrameGenerationOf(*selector);

  // The ImageBitmap constructor should call
  // UniqueFontSelector::DidSwitchFrame().
  MakeGarbageCollected<ImageBitmap>(canvas, std::nullopt);
  EXPECT_GT(FrameGenerationOf(*selector), original_generation);
}

// Verifies that an offscreen_canvas()s PushFrame() has the appropriate
// opacity/blending information sent to the CompositorFrameSink.
TEST_P(OffscreenCanvasTest, CompositorFrameOpacity) {
  ScopedTestingPlatformSupport<TestingPlatformSupport> platform;
  ScriptState::Scope scope(GetScriptState());
  ::testing::InSequence s;

  // To intercept SubmitCompositorFrame messages sent by OffscreenCanvas's
  // CanvasResourceDispatcher, we have to override the Mojo
  // EmbeddedFrameSinkProvider interface impl and its
  // CompositorFrameSinkClient.
  MockEmbeddedFrameSinkProvider mock_embedded_frame_sink_provider;
  mojo::Receiver<mojom::blink::EmbeddedFrameSinkProvider>
      embedded_frame_sink_provider_receiver(&mock_embedded_frame_sink_provider);
  auto override =
      mock_embedded_frame_sink_provider.CreateScopedOverrideMojoInterface(
          &embedded_frame_sink_provider_receiver);

  // Call here DidDraw() to simulate having drawn something before PushFrame();
  // DidDraw() will in turn cause a CanvasResourceDispatcher to be created and
  // a CreateCompositorFrameSink() to be issued; this sink will get a
  // SetNeedsBeginFrame() message sent upon construction.
  mock_embedded_frame_sink_provider
      .set_num_expected_set_needs_begin_frame_on_sink_construction(1);
  EXPECT_CALL(mock_embedded_frame_sink_provider,
              CreateCompositorFrameSink_(viz::FrameSinkId(kClientId, kSinkId)));
  offscreen_canvas().DidDraw();
  platform->RunUntilIdle();
  // `PushFrame()` below bypasses `GetResourceForPushFrame()`, so initialize
  // the 2D backing explicitly just as a real draw/frame flush would.
  ASSERT_TRUE(Context()->InitializeBacking());

  const bool context_alpha = GetParam().alpha;

  auto* sii = shared_image_interface_provider()->SharedImageInterface();
  auto shared_image = sii->CreateSharedImageForSoftwareCompositor(
      {viz::SinglePlaneFormat::kBGRA_8888, offscreen_canvas().Size(),
       gfx::ColorSpace::CreateSRGB(), kTopLeft_GrSurfaceOrigin,
       kPremul_SkAlphaType, gpu::SHARED_IMAGE_USAGE_CPU_WRITE_ONLY,
       "OffscreenCanvasTest"});
  ASSERT_TRUE(shared_image);
  gpu::SyncToken sync_token = shared_image->creation_sync_token();
  sii->VerifySyncToken(sync_token);

  EXPECT_CALL(mock_embedded_frame_sink_provider.mock_compositor_frame_sink(),
              SubmitCompositorFrame_(_))
      .WillOnce(::testing::WithArg<0>(
          [context_alpha](const viz::CompositorFrame* frame) {
            ASSERT_EQ(frame->render_pass_list.size(), 1u);

            const auto& quad_list = frame->render_pass_list[0]->quad_list;
            ASSERT_EQ(quad_list.size(), 1u);
            EXPECT_EQ(quad_list.front()->needs_blending, context_alpha);

            const auto& shared_quad_state_list =
                frame->render_pass_list[0]->shared_quad_state_list;
            ASSERT_EQ(shared_quad_state_list.size(), 1u);
            EXPECT_NE(shared_quad_state_list.front()->are_contents_opaque,
                      context_alpha);
          }));

  offscreen_canvas().PushFrame(base::MakeRefCounted<ExportedCanvasResource>(
      std::move(shared_image), sync_token,
      viz::TransferableResource::ResourceSource::kCanvas, gfx::HDRMetadata(),
      nullptr, false, base::NullCallback(), base::NullCallback(),
      /*use_legacy_external_canvas_resource_bitmap_path=*/false));
  platform->RunUntilIdle();
}

TEST_P(OffscreenCanvasTest, GetRasterModeAutoRecovery) {
  // Verifies that after a context loss, getting the raster mode from the
  // canvas will restore the context and succeed.
  GetRasterInterface()->set_context_lost(true);
  EXPECT_FALSE(SharedGpuContext::IsValidWithoutRestoringForTesting());
  offscreen_canvas().SetPreferred2DRasterMode(RasterModeHint::kPreferGPU);
  EXPECT_EQ(offscreen_canvas().GetRasterModeForCanvas2D(), RasterMode::kGPU);
  EXPECT_TRUE(SharedGpuContext::IsValidWithoutRestoringForTesting());
}

TEST_F(OffscreenCanvasTest, BitmapRendererResizePreservesTaint) {
  auto* canvas = OffscreenCanvas::Create(GetScriptState(), 100, 100);
  CanvasContextCreationAttributesCore attrs;
  auto* context = static_cast<ImageBitmapRenderingContext*>(
      canvas->GetCanvasRenderingContext(
          GetDocument().GetExecutionContext(),
          CanvasRenderingContext::CanvasRenderingAPI::kBitmaprenderer, attrs));
  ASSERT_NE(context, nullptr);

  // Create a tainted ImageBitmap.
  SkImageInfo info = SkImageInfo::MakeN32Premul(10, 10);
  sk_sp<SkSurface> surface = SkSurfaces::Raster(info);
  auto image =
      UnacceleratedStaticBitmapImage::Create(surface->makeImageSnapshot());
  image->SetOriginClean(false);
  auto* bitmap = MakeGarbageCollected<ImageBitmap>(image);
  EXPECT_FALSE(bitmap->OriginClean());

  // Transfer tainted bitmap to canvas.
  context->transferFromImageBitmap(bitmap, ASSERT_NO_EXCEPTION);
  EXPECT_FALSE(canvas->OriginClean());
  EXPECT_TRUE(context->IsPaintable());

  // Resize the canvas.
  canvas->setWidth(101);

  // origin_clean_ should still be false.
  EXPECT_FALSE(canvas->OriginClean());
  EXPECT_TRUE(context->IsPaintable());
  CanvasRenderingContext::GetCanvasPerformanceMonitor().ResetForTesting();
}

TEST_F(OffscreenCanvasTest, VisibilityPropagation) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        blink::features::kOffscreenCanvasPropagateVisibility);

    EXPECT_TRUE(offscreen_canvas().IsPageVisible());
    offscreen_canvas().SetParentVisibility(false);
    // Should remain visible because the feature is disabled.
    EXPECT_TRUE(offscreen_canvas().IsPageVisible());
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        blink::features::kOffscreenCanvasPropagateVisibility);

    EXPECT_TRUE(offscreen_canvas().IsPageVisible());

    offscreen_canvas().SetParentVisibility(false);
    EXPECT_FALSE(offscreen_canvas().IsPageVisible());

    offscreen_canvas().SetParentVisibility(true);
    EXPECT_TRUE(offscreen_canvas().IsPageVisible());
  }
}

TEST_F(OffscreenCanvasTest, ContextCreationErrorEventReentrancy) {
  class CallbackEventListener final : public NativeEventListener {
   public:
    explicit CallbackEventListener(base::RepeatingClosure callback)
        : callback_(std::move(callback)) {}
    void Invoke(ExecutionContext*, Event*) override { callback_.Run(); }

   private:
    base::RepeatingClosure callback_;
  };

  auto* canvas = OffscreenCanvas::Create(GetScriptState(), 100, 100);
  ExecutionContext* execution_context = GetDocument().GetExecutionContext();
  OffscreenCanvasRenderingContext2D* reentrant_context = nullptr;

  canvas->addEventListener(
      event_type_names::kWebglcontextcreationerror,
      MakeGarbageCollected<CallbackEventListener>(
          base::BindLambdaForTesting([&]() {
            reentrant_context = static_cast<OffscreenCanvasRenderingContext2D*>(
                canvas->GetCanvasRenderingContext(
                    execution_context,
                    CanvasRenderingContext::CanvasRenderingAPI::k2D, {}));
          })));

  // In unit tests without a WebGL context provider, WebGL context creation
  // fails and synchronously dispatches webglcontextcreationerror.
  CanvasRenderingContext* webgl_context = canvas->GetCanvasRenderingContext(
      execution_context, CanvasRenderingContext::CanvasRenderingAPI::kWebgl,
      {});
  EXPECT_EQ(webgl_context, nullptr);
  ASSERT_NE(reentrant_context, nullptr);
  EXPECT_EQ(canvas->RenderingContext(), reentrant_context);

  auto* subsequent_context = static_cast<OffscreenCanvasRenderingContext2D*>(
      canvas->GetCanvasRenderingContext(
          execution_context, CanvasRenderingContext::CanvasRenderingAPI::k2D,
          {}));
  EXPECT_EQ(subsequent_context, reentrant_context);

  // Draw a cross-origin image into the 2D context and verify origin tainting.
  SkImageInfo info = SkImageInfo::MakeN32Premul(10, 10);
  sk_sp<SkSurface> surface = SkSurfaces::Raster(info);
  surface->getCanvas()->clear(SK_ColorRED);
  auto image =
      UnacceleratedStaticBitmapImage::Create(surface->makeImageSnapshot());
  image->SetOriginClean(false);
  auto* tainted_bitmap = MakeGarbageCollected<ImageBitmap>(image);
  ASSERT_FALSE(tainted_bitmap->OriginClean());

  reentrant_context->drawImage(tainted_bitmap, 0, 0, 10, 10, 0, 0, 10, 10,
                               ASSERT_NO_EXCEPTION);
  EXPECT_FALSE(canvas->OriginClean());
  EXPECT_FALSE(reentrant_context->OriginClean());

  {
    DummyExceptionStateForTesting exception_state;
    reentrant_context->getImageData(0, 0, 1, 1, exception_state);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kSecurityError);
  }

  // Resizing the canvas resets the active 2D context and restores origin-clean.
  canvas->setWidth(64);
  EXPECT_TRUE(canvas->OriginClean());
  EXPECT_TRUE(reentrant_context->OriginClean());

  // Drawing another cross-origin image after resize must taint the canvas
  // again and prevent readback.
  reentrant_context->drawImage(tainted_bitmap, 0, 0, 10, 10, 0, 0, 10, 10,
                               ASSERT_NO_EXCEPTION);
  EXPECT_FALSE(canvas->OriginClean());
  EXPECT_FALSE(reentrant_context->OriginClean());

  {
    DummyExceptionStateForTesting exception_state;
    reentrant_context->getImageData(0, 0, 1, 1, exception_state);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kSecurityError);
  }
  CanvasRenderingContext::GetCanvasPerformanceMonitor().ResetForTesting();
}

// Tests that GPU `GetResourceForPushFrame` / `PushFrameIfNeeded` preserve
// zero-copy transfer, apply EXIF orientation to placeholder dimensions and
// tainting, and invalidate the cached provider when display size changes.
TEST_F(OffscreenCanvasTest, BitmapRendererPushFrameGpuRespectsOrientation) {
  ScriptState::Scope scope(GetScriptState());
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<body><canvas id='br' width='10' height='10'></canvas></body>");
  auto* placeholder =
      To<HTMLCanvasElement>(GetDocument().getElementById(AtomicString("br")));
  OffscreenCanvas* offscreen =
      HTMLCanvasElementModule::transferControlToOffscreen(
          GetScriptState(), *placeholder, ASSERT_NO_EXCEPTION);
  offscreen->SetFrameSinkIdForTesting(kClientId, kSinkId + 1);
  auto* context = static_cast<ImageBitmapRenderingContext*>(
      offscreen->GetCanvasRenderingContext(
          GetWindow(),
          CanvasRenderingContext::CanvasRenderingAPI::kBitmaprenderer, {}));

  // EXIF 6 (90 deg CW) stored as 100x50 has oriented display size 50x100.
  auto rotated_image = CreateOrientedTestImage(
      100, 50, ImageOrientationEnum::kOriginRightTop, /*origin_clean=*/false);
  context->transferFromImageBitmap(
      MakeGarbageCollected<ImageBitmap>(rotated_image), ASSERT_NO_EXCEPTION);
  EXPECT_EQ(context->GetImage().get(), rotated_image.get());

  EXPECT_TRUE(offscreen->PushFrameIfNeeded());
  CanvasRenderingContext::GetCanvasPerformanceMonitor().ResetForTesting();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return placeholder->width() != 10u; }));
  EXPECT_EQ(placeholder->width(), 50u);
  EXPECT_EQ(placeholder->height(), 100u);
  EXPECT_FALSE(placeholder->OriginClean());

  // Transitioning to a default-oriented bitmap with the same coded size
  // (100x50) must drop the cached 50x100 provider and update the placeholder.
  auto default_image = CreateOrientedTestImage(
      100, 50, ImageOrientationEnum::kOriginTopLeft, /*origin_clean=*/true);
  context->transferFromImageBitmap(
      MakeGarbageCollected<ImageBitmap>(default_image), ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(offscreen->PushFrameIfNeeded());
  CanvasRenderingContext::GetCanvasPerformanceMonitor().ResetForTesting();
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return placeholder->width() != 50u; }));
  EXPECT_EQ(placeholder->width(), 100u);
  EXPECT_EQ(placeholder->height(), 50u);
}

// Tests that software `GetResourceForPushFrame` produces oriented dimensions
// and pixels.
TEST_F(OffscreenCanvasTest,
       BitmapRendererPushFrameSoftwareRespectsOrientation) {
  ScopedTestingPlatformSupport<TestingPlatformSupport> software_platform;
  SharedGpuContext::Reset();
  SharedGpuContext::SetSharedImageInterfaceProviderForTesting(
      TestWebGraphicsSharedImageInterfaceProvider::Create());

  ScriptState::Scope scope(GetScriptState());
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<body><canvas id='sw_br' width='10' height='10'></canvas></body>");
  auto* placeholder = To<HTMLCanvasElement>(
      GetDocument().getElementById(AtomicString("sw_br")));
  OffscreenCanvas* offscreen =
      HTMLCanvasElementModule::transferControlToOffscreen(
          GetScriptState(), *placeholder, ASSERT_NO_EXCEPTION);
  offscreen->SetFrameSinkIdForTesting(kClientId, kSinkId + 2);
  auto* context = static_cast<ImageBitmapRenderingContext*>(
      offscreen->GetCanvasRenderingContext(
          GetWindow(),
          CanvasRenderingContext::CanvasRenderingAPI::kBitmaprenderer, {}));

  auto image = CreateOrientedTestImage(
      8, 4, ImageOrientationEnum::kOriginRightTop, /*origin_clean=*/false);
  context->transferFromImageBitmap(MakeGarbageCollected<ImageBitmap>(image),
                                   ASSERT_NO_EXCEPTION);

  bool should_push = false;
  scoped_refptr<ExportedCanvasResource> resource =
      context->GetResourceForPushFrame(should_push);
  ASSERT_TRUE(should_push);
  ASSERT_NE(resource, nullptr);
  ASSERT_EQ(resource->Size(), gfx::Size(4, 8));

  auto mapping = resource->GetSharedImageForTesting()->Map();
  ASSERT_TRUE(mapping);
  ExpectExif6Corners(mapping->GetSkPixmapForPlane(0));
}

// Tests that synchronous double `transferToImageBitmap` resets the internal
// transparent bitmap using oriented display dimensions.
TEST_F(OffscreenCanvasTest,
       BitmapRendererTransferToImageBitmapResetRespectsOrientation) {
  ScriptState::Scope scope(GetScriptState());
  auto* offscreen = OffscreenCanvas::Create(GetScriptState(), 10, 10);
  auto* context = static_cast<ImageBitmapRenderingContext*>(
      offscreen->GetCanvasRenderingContext(
          GetWindow(),
          CanvasRenderingContext::CanvasRenderingAPI::kBitmaprenderer, {}));

  auto rotated_image = CreateOrientedTestImage(
      100, 50, ImageOrientationEnum::kOriginRightTop, /*origin_clean=*/false);
  context->transferFromImageBitmap(
      MakeGarbageCollected<ImageBitmap>(rotated_image), ASSERT_NO_EXCEPTION);

  // First call consumes `rotated_image` and resets the internal transparent
  // bitmap; the second call observes the reset bitmap's dimensions.
  ASSERT_NE(
      offscreen->transferToImageBitmap(GetScriptState(), ASSERT_NO_EXCEPTION),
      nullptr);
  ImageBitmap* second =
      offscreen->transferToImageBitmap(GetScriptState(), ASSERT_NO_EXCEPTION);
  ASSERT_NE(second, nullptr);
  EXPECT_EQ(second->width(), 50u);
  EXPECT_EQ(second->height(), 100u);
}

// Tests that direct `<canvas>` GPU compositing (`MakeAccelerated`) applies EXIF
// orientation for unpremultiplied and already-texture-backed SCANOUT sources.
TEST_F(OffscreenCanvasTest, BitmapRendererDirectCanvasGpuRespectsOrientation) {
  ScriptState::Scope scope(GetScriptState());
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<body><canvas id='html_br_gpu' width='10' height='10'></canvas></body>");
  auto* canvas = To<HTMLCanvasElement>(
      GetDocument().getElementById(AtomicString("html_br_gpu")));
  auto* context = static_cast<ImageBitmapRenderingContext*>(
      canvas->GetCanvasRenderingContext(GetWindow(), "bitmaprenderer",
                                        CanvasContextCreationAttributesCore()));

  // Unpremultiplied EXIF-6 source exercises `PrepareTransferableResource` ->
  // `MakeAccelerated` and `kUnpremul` -> `kPremul` coercion.
  auto unpremul_image =
      CreateOrientedTestImage(100, 50, ImageOrientationEnum::kOriginRightTop,
                              /*origin_clean=*/false, kUnpremul_SkAlphaType);
  context->transferFromImageBitmap(
      MakeGarbageCollected<ImageBitmap>(unpremul_image), ASSERT_NO_EXCEPTION);

  viz::TransferableResource gpu_resource;
  viz::ReleaseCallback gpu_release_callback;
  ASSERT_TRUE(context->PrepareTransferableResource(&gpu_resource,
                                                   &gpu_release_callback));
  EXPECT_EQ(gpu_resource.GetSize(), gfx::Size(50, 100));
  EXPECT_EQ(gpu_resource.GetAlphaType(), kPremul_SkAlphaType);
  std::move(gpu_release_callback).Run(gpu::SyncToken(), /*is_lost=*/false);

  // Already texture-backed SCANOUT source with non-default orientation must not
  // bypass re-orientation in `MakeAccelerated`.
  auto provider_wrapper = SharedGpuContext::ContextProviderWrapper();
  auto* sii = provider_wrapper->ContextProvider().SharedImageInterface();
  auto client_si = sii->CreateSharedImage(
      {GetN32FormatForCanvas(), gfx::Size(100, 50),
       gfx::ColorSpace::CreateSRGB(), kTopLeft_GrSurfaceOrigin,
       kPremul_SkAlphaType,
       gpu::SharedImageUsageSet(gpu::SHARED_IMAGE_USAGE_DISPLAY_READ |
                                gpu::SHARED_IMAGE_USAGE_RASTER_READ |
                                gpu::SHARED_IMAGE_USAGE_SCANOUT),
       "OffscreenCanvasTest"},
      gpu::kNullSurfaceHandle);
  scoped_refptr<StaticBitmapImage> accelerated_source =
      AcceleratedStaticBitmapImage::CreateFromCanvasSharedImage(
          std::move(client_si), sii->GenUnverifiedSyncToken(),
          kPremul_SkAlphaType, gfx::HDRMetadata(), provider_wrapper,
          base::PlatformThread::CurrentRef(),
          base::SingleThreadTaskRunner::GetCurrentDefault(), base::DoNothing());
  accelerated_source->SetOrientation(ImageOrientationEnum::kOriginRightTop);

  auto oriented_accelerated = ImageBitmapRenderingContext::MakeAccelerated(
      accelerated_source, provider_wrapper);
  ASSERT_TRUE(oriented_accelerated);
  EXPECT_NE(oriented_accelerated.get(), accelerated_source.get());
  EXPECT_EQ(oriented_accelerated->Size(), gfx::Size(50, 100));
}

// Tests that software compositing (`PrepareSoftwareSharedImage`) orients
// non-default bitmaps directly into shared memory.
TEST_F(OffscreenCanvasTest,
       BitmapRendererDirectCanvasSoftwareRespectsOrientation) {
  ScriptState::Scope scope(GetScriptState());
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<body><canvas id='html_br_sw' width='10' height='10'></canvas></body>");
  auto* canvas = To<HTMLCanvasElement>(
      GetDocument().getElementById(AtomicString("html_br_sw")));
  auto* context = static_cast<ImageBitmapRenderingContext*>(
      canvas->GetCanvasRenderingContext(GetWindow(), "bitmaprenderer",
                                        CanvasContextCreationAttributesCore()));

  ScopedTestingPlatformSupport<TestingPlatformSupport> software_platform;
  SharedGpuContext::Reset();
  auto capturing_sii = base::MakeRefCounted<CapturingSharedImageInterface>();
  SharedGpuContext::SetSharedImageInterfaceProviderForTesting(
      std::make_unique<TestWebGraphicsSharedImageInterfaceProvider>(
          capturing_sii));

  auto sw_image = CreateOrientedTestImage(
      100, 50, ImageOrientationEnum::kOriginRightTop, /*origin_clean=*/false);
  context->transferFromImageBitmap(MakeGarbageCollected<ImageBitmap>(sw_image),
                                   ASSERT_NO_EXCEPTION);
  viz::TransferableResource sw_resource;
  viz::ReleaseCallback sw_release_callback;
  const bool prepared =
      context->PrepareTransferableResource(&sw_resource, &sw_release_callback);
  scoped_refptr<gpu::ClientSharedImage> software_si =
      capturing_sii->TakeLastSoftwareSharedImage();
  ASSERT_TRUE(prepared);
  ASSERT_EQ(sw_resource.GetSize(), gfx::Size(50, 100));
  ASSERT_NE(software_si, nullptr);
  auto mapping = software_si->Map();
  ASSERT_TRUE(mapping);
  ExpectExif6Corners(mapping->GetSkPixmapForPlane(0));
  mapping.reset();
  software_si.reset();
  std::move(sw_release_callback).Run(gpu::SyncToken(), /*is_lost=*/false);
}

// Tests that `ElementSize`, `CanvasRenderingContext2D::drawImage`, and
// `GetBitmapFromCanvasImageSource` respect EXIF orientation on `<canvas>` and
// `OffscreenCanvas` `bitmaprenderer` sources even when CSS
// `image-orientation: none` is set.
TEST_F(OffscreenCanvasTest,
       BitmapRendererElementSizeAndDrawImageIgnoreImageOrientationNone) {
  ScriptState::Scope scope(GetScriptState());
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<body>"
      "<canvas id='src_br' width='10' height='10'></canvas>"
      "<canvas id='dst_2d' style='image-orientation: none' width='4' "
      "height='8'></canvas>"
      "</body>");
  GetDocument().View()->UpdateAllLifecyclePhasesForTest();

  auto* src_canvas = To<HTMLCanvasElement>(
      GetDocument().getElementById(AtomicString("src_br")));
  auto* dst_canvas = To<HTMLCanvasElement>(
      GetDocument().getElementById(AtomicString("dst_2d")));
  auto* src_ctx = static_cast<ImageBitmapRenderingContext*>(
      src_canvas->GetCanvasRenderingContext(
          GetWindow(), "bitmaprenderer",
          CanvasContextCreationAttributesCore()));
  CanvasContextCreationAttributesCore dst_attrs;
  dst_attrs.will_read_frequently =
      CanvasContextCreationAttributesCore::WillReadFrequently::kTrue;
  auto* dst_ctx = static_cast<CanvasRenderingContext2D*>(
      dst_canvas->GetCanvasRenderingContext(GetWindow(), "2d", dst_attrs));
  ASSERT_EQ(dst_ctx->RespectImageOrientation(), kDoNotRespectImageOrientation);

  auto expect_drawn_exif6 = [&]() {
    scoped_refptr<StaticBitmapImage> drawn =
        dst_ctx->PaintRenderingResultsToSnapshot(kFrontBuffer);
    ASSERT_TRUE(drawn);
    sk_sp<SkImage> sw_image = drawn->PaintImageForCurrentFrame().GetSwSkImage();
    ASSERT_TRUE(sw_image);
    SkBitmap bitmap;
    bitmap.allocPixels(SkImageInfo::MakeN32Premul(4, 8));
    ASSERT_TRUE(
        sw_image->readPixels(/*context=*/nullptr, bitmap.pixmap(), 0, 0));
    ExpectExif6Corners(bitmap.pixmap());
  };

  auto expect_extracted_exif6 = [&](CanvasImageSource& source) {
    std::optional<SkBitmap> extracted =
        GetBitmapFromCanvasImageSource(source, ASSERT_NO_EXCEPTION);
    ASSERT_TRUE(extracted.has_value());
    ASSERT_EQ(extracted->width(), 4);
    ASSERT_EQ(extracted->height(), 8);
    ExpectExif6Corners(extracted->pixmap());
  };

  src_ctx->transferFromImageBitmap(
      MakeGarbageCollected<ImageBitmap>(CreateOrientedTestImage(
          8, 4, ImageOrientationEnum::kOriginRightTop, /*origin_clean=*/true)),
      ASSERT_NO_EXCEPTION);
  EXPECT_EQ(src_canvas->ElementSize(gfx::SizeF(), kRespectImageOrientation),
            gfx::SizeF(4, 8));
  EXPECT_EQ(
      src_canvas->ElementSize(gfx::SizeF(), kDoNotRespectImageOrientation),
      gfx::SizeF(4, 8));
  dst_ctx->drawImage(src_canvas, 0, 0, 4, 8, 0, 0, 4, 8, ASSERT_NO_EXCEPTION);
  expect_drawn_exif6();
  expect_extracted_exif6(*src_canvas);

  auto* src_offscreen = OffscreenCanvas::Create(GetScriptState(), 10, 10);
  auto* src_offscreen_ctx = static_cast<ImageBitmapRenderingContext*>(
      src_offscreen->GetCanvasRenderingContext(
          GetWindow(),
          CanvasRenderingContext::CanvasRenderingAPI::kBitmaprenderer, {}));
  src_offscreen_ctx->transferFromImageBitmap(
      MakeGarbageCollected<ImageBitmap>(CreateOrientedTestImage(
          8, 4, ImageOrientationEnum::kOriginRightTop, /*origin_clean=*/true)),
      ASSERT_NO_EXCEPTION);
  EXPECT_EQ(src_offscreen->ElementSize(gfx::SizeF(), kRespectImageOrientation),
            gfx::SizeF(4, 8));
  EXPECT_EQ(
      src_offscreen->ElementSize(gfx::SizeF(), kDoNotRespectImageOrientation),
      gfx::SizeF(4, 8));
  dst_ctx->clearRect(0, 0, 4, 8);
  dst_ctx->drawImage(src_offscreen, 0, 0, 4, 8, 0, 0, 4, 8,
                     ASSERT_NO_EXCEPTION);
  expect_drawn_exif6();
  expect_extracted_exif6(*src_offscreen);
}

const TestParams kTestCases[] = {
    {false /* alpha */, false /* desynchronized */},
    {false, true},
    {true, false},
    {true, true}};

INSTANTIATE_TEST_SUITE_P(All, OffscreenCanvasTest, ValuesIn(kTestCases));

namespace {

viz::BeginFrameArgs CreateBeginFrameArgs() {
  const base::TimeTicks frame_time = base::TimeTicks::Now();
  const base::TimeDelta interval = viz::BeginFrameArgs::DefaultInterval();
  return viz::BeginFrameArgs::Create(
      BEGINFRAME_FROM_HERE, /*source_id=*/1, /*sequence_number=*/1, frame_time,
      frame_time + interval, interval, viz::BeginFrameArgs::NORMAL);
}

TEST_F(OffscreenCanvasTest, OnBeginFrameWithInvalidSizeDiscardsDispatcher) {
  // Resize to an invalid dimension and dispatch a frame. `OnBeginFrame()` will
  // try to produce a frame, but the invalid size will cause the canvas context
  // to be lost, which destroys `Dispatcher()` while it's being used.
  RunInTask([&]() {
    const unsigned kInvalidCanvasWidth = 70000;
    offscreen_canvas().setWidth(kInvalidCanvasWidth);
    ASSERT_FALSE(offscreen_canvas().IsValidImageSize());
    ASSERT_FALSE(Context()->isContextLost());
    ASSERT_TRUE(HasResourceDispatcher());
    ASSERT_TRUE(offscreen_canvas().IsPendingFrame());

    Dispatcher()->OnBeginFrame(CreateBeginFrameArgs(), /*timing_details=*/{},
                               /*resources=*/{});
  });

  EXPECT_TRUE(Context()->isContextLost());
  EXPECT_FALSE(HasResourceDispatcher());
  EXPECT_FALSE(offscreen_canvas().IsPendingFrame());
}

using OffscreenCanvasValidIdTest = TestWithParam<DOMNodeId>;
INSTANTIATE_TEST_SUITE_P(,
                         OffscreenCanvasValidIdTest,
                         Values(1, std::numeric_limits<DOMNodeId>::max()));
TEST_P(OffscreenCanvasValidIdTest, FromPlaceholderIdReturnsRegisteredCanvas) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  OffscreenCanvas* canvas =
      OffscreenCanvas::Create(scope.GetScriptState(), 10, 7, 0, 0, GetParam());
  EXPECT_EQ(OffscreenCanvas::FromPlaceholderId(scope.GetExecutionContext(),
                                               GetParam()),
            canvas);
}

TEST(OffscreenCanvasPlaceholderIdTest, StandaloneCanvasNotRegistered) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  OffscreenCanvas::Create(scope.GetScriptState(), 10, 7, 0, 0,
                          kInvalidDOMNodeId);
  EXPECT_EQ(OffscreenCanvas::FromPlaceholderId(scope.GetExecutionContext(),
                                               kInvalidDOMNodeId),
            nullptr);
}

TEST(OffscreenCanvasInvalidIdDeathTest, Create) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  EXPECT_CHECK_DEATH(OffscreenCanvas::Create(scope.GetScriptState(), 10, 7, 0,
                                             0, /*canvas_id=*/-1));
}

TEST(OffscreenCanvasInvalidIdDeathTest, FromPlaceholderId) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  EXPECT_CHECK_DEATH(
      OffscreenCanvas::FromPlaceholderId(scope.GetExecutionContext(),
                                         /*canvas_id=*/-1));
}

using OffscreenCanvasUnregisteredIdTest = TestWithParam<DOMNodeId>;
INSTANTIATE_TEST_SUITE_P(,
                         OffscreenCanvasUnregisteredIdTest,
                         Values(2,
                                std::numeric_limits<DOMNodeId>::max(),
                                -2,
                                std::numeric_limits<DOMNodeId>::min()));
TEST_P(OffscreenCanvasUnregisteredIdTest, FromPlaceholderIdReturnsNull) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope;
  OffscreenCanvas::Create(scope.GetScriptState(), 10, 7, 0, 0,
                          /*canvas_id=*/1);
  EXPECT_EQ(OffscreenCanvas::FromPlaceholderId(scope.GetExecutionContext(),
                                               GetParam()),
            nullptr);
}

}  // namespace
}  // namespace blink
