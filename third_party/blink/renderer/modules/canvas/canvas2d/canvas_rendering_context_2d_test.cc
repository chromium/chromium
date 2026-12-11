// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/canvas/canvas2d/canvas_rendering_context_2d.h"

#include <stddef.h>
#include <stdint.h>

#include <array>
#include <memory>
#include <optional>
#include <unordered_set>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_base.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/buildflag.h"
#include "cc/base/features.h"
#include "cc/layers/texture_layer.h"
#include "cc/paint/display_item_list.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_image.h"
#include "cc/paint/paint_op.h"
#include "cc/paint/paint_op_buffer.h"
#include "cc/paint/paint_shader.h"
#include "cc/test/paint_op_matchers.h"
#include "components/viz/common/resources/release_callback.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "components/viz/common/resources/shared_image_format_utils.h"
#include "components/viz/common/resources/transferable_resource.h"
#include "components/viz/test/test_context_provider.h"
#include "components/viz/test/test_context_support.h"
#include "components/viz/test/test_raster_interface.h"
#include "gpu/GLES2/gl2extchromium.h"
#include "gpu/command_buffer/client/client_shared_image.h"
#include "gpu/command_buffer/common/capabilities.h"
#include "gpu/command_buffer/common/mailbox.h"
#include "gpu/command_buffer/common/shared_image_capabilities.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "media/base/video_frame.h"
#include "media/base/video_types.h"
#include "net/base/net_errors.h"
#include "services/network/public/cpp/resource_request.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/metrics/document_update_reason.h"
#include "third_party/blink/public/mojom/page/page_visibility_state.mojom-blink.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/public/platform/web_url.h"
#include "third_party/blink/public/platform/web_url_error.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_font_face_descriptors.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_image_bitmap_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_image_data_settings.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_typedefs.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_arraybuffer_arraybufferview_string.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_union_float16array_float32array_uint8clampedarray.h"  // IWYU pragma: keep (https://github.com/clangd/clangd/issues/2043)
#include "third_party/blink/renderer/bindings/core/v8/v8_union_object_objectarray_string.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_begin_layer_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_canvas_rendering_context_2d_settings.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_canvas_will_read_frequently.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_typedefs.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_canvasfilter_string.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_cssimagevalue_htmlcanvaselement_htmlimageelement_htmlvideoelement_imagebitmap_offscreencanvas_svgimageelement_videoframe.h"
#include "third_party/blink/renderer/core/accessibility/ax_context.h"
#include "third_party/blink/renderer/core/accessibility/ax_object_cache_base.h"
#include "third_party/blink/renderer/core/annotation/annotation_agent_container_impl.h"
#include "third_party/blink/renderer/core/css/font_face.h"
#include "third_party/blink/renderer/core/css/font_face_set_document.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/frame/frame_test_helpers.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_context_creation_attributes_core.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_image_source.h"
#include "third_party/blink/renderer/core/html/canvas/html_canvas_accessibility_manager.h"
#include "third_party/blink/renderer/core/html/canvas/html_canvas_element.h"
#include "third_party/blink/renderer/core/html/canvas/image_data.h"
#include "third_party/blink/renderer/core/html/canvas/predefined_color_space.h"
#include "third_party/blink/renderer/core/html/canvas/recording_test_utils.h"
#include "third_party/blink/renderer/core/html/forms/html_button_element.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/html/media/html_video_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/imagebitmap/image_bitmap.h"
#include "third_party/blink/renderer/core/layout/layout_box_model_object.h"
#include "third_party/blink/renderer/core/loader/resource/image_resource_content.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/typed_arrays/array_buffer_view_helpers.h"
#include "third_party/blink/renderer/core/typed_arrays/dom_array_buffer_view.h"
#include "third_party/blink/renderer/core/typed_arrays/dom_typed_array.h"
#include "third_party/blink/renderer/modules/accessibility/ax_object.h"
#include "third_party/blink/renderer/modules/accessibility/ax_object_cache_impl.h"
#include "third_party/blink/renderer/modules/canvas/canvas2d/base_rendering_context_2d.h"
#include "third_party/blink/renderer/modules/canvas/canvas2d/canvas_gradient.h"
#include "third_party/blink/renderer/modules/canvas/canvas2d/canvas_pattern.h"
#include "third_party/blink/renderer/modules/canvas/canvas2d/canvas_style_test_utils.h"
#include "third_party/blink/renderer/modules/canvas/canvas2d/mesh_2d_index_buffer.h"
#include "third_party/blink/renderer/modules/canvas/canvas2d/mesh_2d_uv_buffer.h"
#include "third_party/blink/renderer/modules/canvas/canvas2d/mesh_2d_vertex_buffer.h"
#include "third_party/blink/renderer/modules/webcodecs/video_frame.h"
#include "third_party/blink/renderer/modules/webcodecs/video_frame_handle.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/graphics/canvas_hibernation_handler.h"
#include "third_party/blink/renderer/platform/graphics/gpu/canvas_utils.h"
#include "third_party/blink/renderer/platform/graphics/gpu/shared_gpu_context.h"
#include "third_party/blink/renderer/platform/graphics/graphics_types_3d.h"
#include "third_party/blink/renderer/platform/graphics/image.h"
#include "third_party/blink/renderer/platform/graphics/image_orientation.h"
#include "third_party/blink/renderer/platform/graphics/image_orientation_enum.h"
#include "third_party/blink/renderer/platform/graphics/memory_managed_paint_recorder.h"
#include "third_party/blink/renderer/platform/graphics/pattern.h"
#include "third_party/blink/renderer/platform/graphics/skia/skia_utils.h"
#include "third_party/blink/renderer/platform/graphics/test/gpu_compositing_test_platform.h"
#include "third_party/blink/renderer/platform/graphics/test/gpu_test_utils.h"
#include "third_party/blink/renderer/platform/graphics/unaccelerated_static_bitmap_image.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/loader/fetch/memory_cache.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_status.h"
#include "third_party/blink/renderer/platform/loader/fetch/url_loader/url_loader.h"
#include "third_party/blink/renderer/platform/loader/fetch/url_loader/url_loader_client.h"
#include "third_party/blink/renderer/platform/scheduler/public/main_thread_scheduler.h"
#include "third_party/blink/renderer/platform/scheduler/public/thread_scheduler.h"
#include "third_party/blink/renderer/platform/testing/empty_web_media_player.h"
#include "third_party/blink/renderer/platform/testing/paint_test_configurations.h"
#include "third_party/blink/renderer/platform/testing/runtime_enabled_features_test_helpers.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "third_party/blink/renderer/platform/wtf/forward.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/shared_buffer.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/skia/include/core/SkAlphaType.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkColorType.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "third_party/skia/include/core/SkM44.h"
#include "third_party/skia/include/core/SkMatrix.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "third_party/skia/include/core/SkRect.h"
#include "third_party/skia/include/core/SkRefCnt.h"
#include "third_party/skia/include/core/SkSurface.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_enums.mojom-blink.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/size_f.h"
#include "ui/gfx/skia_util.h"

// Including "base/time/time.h" triggers a bug in IWYU:
// https://github.com/include-what-you-use/include-what-you-use/issues/1122
// IWYU pragma: no_include "base/numerics/clamped_math.h"

// GoogleTest expectation macros trigger a bug in IWYU:
// https://github.com/include-what-you-use/include-what-you-use/issues/1546
// IWYU pragma: no_include <string>

class GrDirectContext;

namespace blink {
using event_type_names::kContextlost;
using event_type_names::kContextrestored;

class ExecutionContext;

namespace {

using ::base::test::ScopedFeatureList;
using ::blink_testing::ClearRectFlags;
using ::blink_testing::FillFlags;
using ::blink_testing::RecordedOpsAre;
using ::cc::ClipRectOp;
using ::cc::DrawColorOp;
using ::cc::DrawImageRectOp;
using ::cc::DrawPathOp;
using ::cc::DrawRectOp;
using ::cc::DrawTextBlobOp;
using ::cc::PaintOpEq;
using ::cc::PaintOpIs;
using ::cc::RestoreOp;
using ::cc::SaveLayerAlphaOp;
using ::cc::SaveLayerOp;
using ::cc::SaveOp;
using ::cc::ScaleOp;
using ::cc::SetMatrixOp;
using ::cc::TranslateOp;
using PageVisibilityState = ::blink::mojom::blink::PageVisibilityState;
using ::testing::_;
using ::testing::Eq;
using ::testing::InSequence;
using ::testing::IsNull;
using ::testing::Message;
using ::testing::Mock;
using ::testing::NotNull;
using ::testing::Optional;
using ::testing::Pointee;
using ::testing::SaveArg;

enum BitmapOpacity { kOpaqueBitmap, kTransparentBitmap };

class AcceleratedCompositingTestPlatform
    : public blink::TestingPlatformSupport {
 public:
  bool IsGpuCompositingDisabled() const override { return false; }
};

class FakeImageSource : public CanvasImageSource {
 public:
  struct Options {
    gfx::Size size;
    BitmapOpacity opacity = kOpaqueBitmap;
    ImageOrientation orientation = ImageOrientationEnum::kDefault;
    bool would_taint_origin = false;
  };

  explicit FakeImageSource(Options options);

  scoped_refptr<Image> GetSourceImageForCanvas(SourceImageStatus*,
                                               const gfx::SizeF&) override;

  bool WouldTaintOrigin() const override { return would_taint_origin_; }
  gfx::SizeF ElementSize(
      const gfx::SizeF&,
      const RespectImageOrientationEnum respect_orientation) const override {
    if (image_) {
      return gfx::SizeF(image_->Size(respect_orientation));
    }
    return gfx::SizeF(size_);
  }
  bool IsOpaque() const override { return is_opaque_; }
  bool IsAccelerated() const override { return false; }

  ~FakeImageSource() override = default;

 private:
  gfx::Size size_;
  scoped_refptr<Image> image_;
  bool is_opaque_;
  bool would_taint_origin_ = false;
};

FakeImageSource::FakeImageSource(Options options)
    : size_(options.size),
      is_opaque_(options.opacity == kOpaqueBitmap),
      would_taint_origin_(options.would_taint_origin) {
  sk_sp<SkSurface> surface(SkSurfaces::Raster(
      SkImageInfo::MakeN32Premul(size_.width(), size_.height())));
  surface->getCanvas()->clear(
      options.opacity == kOpaqueBitmap ? SK_ColorWHITE : SK_ColorTRANSPARENT);
  image_ = UnacceleratedStaticBitmapImage::Create(surface->makeImageSnapshot(),
                                                  options.orientation);
}

scoped_refptr<Image> FakeImageSource::GetSourceImageForCanvas(
    SourceImageStatus* status,
    const gfx::SizeF&) {
  if (status)
    *status = kNormalSourceImageStatus;
  return image_;
}

// Event listener that runs a callback when invoked.
class CallbackEventListener : public NativeEventListener {
 public:
  explicit CallbackEventListener(base::RepeatingClosure callback)
      : callback_(callback) {}
  void Invoke(ExecutionContext*, Event*) override { callback_.Run(); }

 private:
  const base::RepeatingClosure callback_;
};

void SetDocumentVisibility(Document& document, PageVisibilityState visibility) {
  document.GetPage()->SetVisibilityState(visibility,
                                         /*is_initial_state=*/false);
}

void RunIdleTasks() {
  ThreadScheduler::Current()
      ->ToMainThreadScheduler()
      ->StartIdlePeriodForTesting();
  blink::test::RunPendingTasks();
}

// Returns true if every pixel of `surface` is `color`.
bool AllPixelsAre(SkSurface& surface, SkColor color) {
  SkPixmap pixmap;
  if (!surface.peekPixels(&pixmap)) {
    return false;
  }
  for (int y = 0; y < pixmap.height(); ++y) {
    for (int x = 0; x < pixmap.width(); ++x) {
      if (pixmap.getColor(x, y) != color) {
        return false;
      }
    }
  }
  return true;
}

}  // namespace

// Helper class to registers an event listener and wait for it to fire.
class EventWatcher {
 public:
  EventWatcher(Element& element, const AtomicString& event_type) {
    element.addEventListener(
        event_type,
        MakeGarbageCollected<CallbackEventListener>(run_loop_.QuitClosure()));
  }
  void Wait() { run_loop_.Run(); }
  bool WasInvoked() { return run_loop_.AnyQuitCalled(); }

 private:
  base::RunLoop run_loop_;
};

//============================================================================

class CanvasRenderingContext2DTestBase : public ::testing::Test,
                                         public PaintTestConfigurations {
 public:
  CanvasRenderingContext2DTestBase();
  void SetUp() override;
  virtual bool AllowsAcceleration() { return false; }

  virtual frame_test_helpers::TestWebFrameClient* GetWebFrameClient() {
    return nullptr;
  }
  virtual void CreateContextProvider(SetIsContextLost set_context_lost) = 0;
  virtual void ConfigureContextProvider(
      viz::TestContextProvider& context_provider) {}

  HTMLCanvasElement& CanvasElement() const { return *canvas_element_; }
  cc::PaintCanvas& Canvas() {
    return const_cast<MemoryManagedPaintCanvas&>(
        Context2D()->Recorder()->getRecordingCanvas());
  }
  CanvasRenderingContext2D* Context2D() const {
    return static_cast<CanvasRenderingContext2D*>(
        CanvasElement().RenderingContext());
  }

  CanvasRenderingContext2DState& GetContext2DState() {
    return Context2D()->GetState();
  }

  CanvasHibernationHandler* GetHibernationHandler() const {
    return Context2D()->GetHibernationHandler();
  }

  void DrawSomething() {
    Context2D()->InitializeBacking();
    CanvasElement().DidDraw();
    Context2D()->FinalizeFrame(FlushReason::kOther);
    CanvasElement().PostFinalizeFrame(FlushReason::kOther);
    // Grabbing an image forces a flush
    CanvasElement().Snapshot(kBackBuffer);
  }

  enum LatencyMode { kNormalLatency, kLowLatency };

  static constexpr size_t kMaxPinnedImageKB = 1;

  void CreateContext(
      LatencyMode = kNormalLatency,
      CanvasContextCreationAttributesCore::WillReadFrequently =
          CanvasContextCreationAttributesCore::WillReadFrequently::kUndefined,
      HTMLCanvasElement* canvas = nullptr);

  ScriptState* GetScriptState() {
    return ToScriptStateForMainWorld(canvas_element_->DomWindow()->GetFrame());
  }

  ExecutionContext* GetExecutionContext() {
    return GetDocument().GetExecutionContext();
  }

  void TearDown() override;

  void TearDownPage() {
    // Synchronously tears down the page, which causes ContextDestroyed() to be
    // invoked on the canvas element (which in turn causes Stop() to be invoked
    // on the rendering context).
    web_view_helper_ = nullptr;
  }

  Document& GetDocument() const {
    return *web_view_helper_->GetWebView()
                ->MainFrameImpl()
                ->GetFrame()
                ->DomWindow()
                ->document();
  }

  void UpdateAllLifecyclePhasesForTest() {
    GetDocument().View()->UpdateAllLifecyclePhasesForTest();
  }

  void LoseContext() {
    test_context_provider_->GetTestRasterInterface()->LoseContextCHROMIUM(
        GL_GUILTY_CONTEXT_RESET_ARB, GL_INNOCENT_CONTEXT_RESET_ARB);
    test::RunPendingTasks();
  }

  // Run a callback in a task and wait for that task to finish. This is needed
  // to run functions drawing in the canvas because these indirectly call
  // `CanvasRenderingContext::DidDraw` which can't be called outside of a task.
  void RunInTask(base::OnceCallback<void()> callback) {
    scheduler::GetSingleThreadTaskRunnerForTesting()->PostTask(
        FROM_HERE, std::move(callback));
    test::RunPendingTasks();
  }

  void WaitForHibernation() {
    if (base::FeatureList::IsEnabled(features::kCanvas2DHibernationDefer)) {
      task_environment_.FastForwardBy(
          CanvasHibernationHandler::kMaxHibernationDelay);
    } else {
      RunIdleTasks();
    }
  }

 protected:
  test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  std::unique_ptr<frame_test_helpers::WebViewHelper> web_view_helper_;
  Persistent<HTMLCanvasElement> canvas_element_;
  ScopedMemoryCacheForTesting scoped_memory_cache_;

 private:
  std::unique_ptr<ScopedAccelerated2dCanvasForTest> allow_accelerated_;

  class WrapGradients final : public GarbageCollected<WrapGradients> {
   public:
    void Trace(Visitor* visitor) const {
      visitor->Trace(opaque_gradient_);
      visitor->Trace(alpha_gradient_);
    }

    Member<CanvasGradient> opaque_gradient_;
    Member<CanvasGradient> alpha_gradient_;
  };

  // TODO(Oilpan): avoid tedious part-object wrapper by supporting on-heap
  // testing::Tests.
  Persistent<WrapGradients> wrap_gradients_;

 protected:
  // Pre-canned objects for testing
  Persistent<ImageData> full_image_data_;
  Persistent<ImageData> partial_image_data_;
  FakeImageSource opaque_bitmap_;
  FakeImageSource alpha_bitmap_;
  scoped_refptr<viz::TestContextProvider> test_context_provider_;

  Member<CanvasGradient>& OpaqueGradient() {
    return wrap_gradients_->opaque_gradient_;
  }
  Member<CanvasGradient>& AlphaGradient() {
    return wrap_gradients_->alpha_gradient_;
  }
};

class MockRasterInterface : public viz::TestRasterInterface {
 public:
  void RasterCHROMIUM(const cc::DisplayItemList* list,
                      cc::ImageProvider* provider,
                      const gfx::Size& content_size,
                      const gfx::Rect& full_raster_rect,
                      const gfx::Rect& playback_rect,
                      const gfx::Vector2dF& post_translate,
                      const gfx::Vector2dF& post_scale,
                      bool requires_clear,
                      const cc::RasterInducingValues* raster_inducing_values,
                      size_t* max_op_size_hint,
                      base::RepeatingCallback<void(SkCanvas*, uint32_t)>
                          custom_raster_callback) override {
    CHECK_EQ(list->paint_op_buffer().size(), 1u);
    const cc::PaintOp& op = list->paint_op_buffer().GetFirstOp();
    CHECK_EQ(op.GetType(), cc::PaintOpType::kDrawRecord);
    RasterRecord(static_cast<const cc::DrawRecordOp&>(op).record);
  }

  MOCK_METHOD(void, RasterRecord, (cc::PaintRecord));
  MOCK_METHOD(void,
              WritePixels,
              (const gpu::Mailbox& dest_mailbox,
               int dst_x_offset,
               int dst_y_offset,
               const SkPixmap& src_sk_pixmap),
              (override));
};

class CanvasRenderingContext2DTest : public CanvasRenderingContext2DTestBase {
 public:
  void CreateContextProvider(SetIsContextLost set_context_lost) override {
    test_context_provider_ = viz::TestContextProvider::CreateRaster(
        std::make_unique<testing::NiceMock<MockRasterInterface>>());
    InitializeSharedGpuContext(test_context_provider_.get(),
                               /*cache=*/nullptr, set_context_lost);
    ConfigureContextProvider(*test_context_provider_);
  }

 protected:
  MockRasterInterface* test_raster_interface() const {
    return static_cast<MockRasterInterface*>(
        test_context_provider_->GetTestRasterInterface());
  }
};

INSTANTIATE_PAINT_TEST_SUITE_P(CanvasRenderingContext2DTest);

class CanvasRenderingContext2DTestAccelerated
    : public CanvasRenderingContext2DTest {
 protected:
  bool AllowsAcceleration() override { return true; }

  void CreateAlotOfCanvasesWithAccelerationExplicitlyDisabled() {
    for (int i = 0; i < 200; ++i) {
      auto* canvas = MakeGarbageCollected<HTMLCanvasElement>(GetDocument());
      CreateContext(
          kNormalLatency,
          CanvasContextCreationAttributesCore::WillReadFrequently::kUndefined,
          canvas);
      auto* context =
          static_cast<CanvasRenderingContext2D*>(canvas->RenderingContext());
      context->InitializeBacking();
      // Expect that at least the first 10 are accelerated. The exact number
      // depends on the feature params.
      if (i < 10) {
        EXPECT_TRUE(canvas->IsAccelerated());
      }
      context->DisableAcceleration();
    }
  }

 private:
  ScopedTestingPlatformSupport<GpuCompositingTestPlatform> platform_;
};

INSTANTIATE_PAINT_TEST_SUITE_P(CanvasRenderingContext2DTestAccelerated);

CanvasRenderingContext2DTestBase::CanvasRenderingContext2DTestBase()
    : scoped_memory_cache_(MakeGarbageCollected<MemoryCache>(
          blink::scheduler::GetSingleThreadTaskRunnerForTesting())),
      wrap_gradients_(MakeGarbageCollected<WrapGradients>()),
      opaque_bitmap_({.size = gfx::Size(10, 10), .opacity = kOpaqueBitmap}),
      alpha_bitmap_(
          {.size = gfx::Size(10, 10), .opacity = kTransparentBitmap}) {}

void CanvasRenderingContext2DTestBase::CreateContext(
    LatencyMode latency_mode,
    CanvasContextCreationAttributesCore::WillReadFrequently
        will_read_frequently,
    HTMLCanvasElement* canvas) {
  String canvas_type("2d");
  CanvasContextCreationAttributesCore attributes;
  attributes.alpha = true;
  attributes.desynchronized_specified = kLowLatency;
  attributes.desynchronized = latency_mode == kLowLatency;
  attributes.will_read_frequently = will_read_frequently;
  if (!canvas) {
    canvas = canvas_element_;
  }
  canvas->GetCanvasRenderingContext(GetExecutionContext(), canvas_type,
                                    attributes);
}

void CanvasRenderingContext2DTestBase::SetUp() {
  // Create a `TestContextProvider` that automatically restores itself after a
  // GPU context loss.
  CreateContextProvider(SetIsContextLost::kSetToFalse);
  allow_accelerated_ =
      std::make_unique<ScopedAccelerated2dCanvasForTest>(AllowsAcceleration());
  web_view_helper_ = std::make_unique<frame_test_helpers::WebViewHelper>();
  web_view_helper_->Initialize(GetWebFrameClient());

  // Default canvas size is 300x150, per the spec:
  // https://www.w3.org/TR/2012/WD-html5-author-20120329/the-canvas-element.html#the-canvas-element
  // This is above the threshold for canvas hibernation, even when small
  // canvases are excluded.
  GetDocument().documentElement()->SetInnerHTMLWithoutTrustedTypes(
      "<body><canvas id='c'></canvas><canvas id='d'></canvas></body>");
  UpdateAllLifecyclePhasesForTest();

  // Simulate that we allow scripts, so that HTMLCanvasElement uses
  // LayoutHTMLCanvas.
  GetDocument().GetPage()->GetSettings().SetScriptEnabled(true);

  canvas_element_ =
      To<HTMLCanvasElement>(GetDocument().getElementById(AtomicString("c")));

  ImageDataSettings* settings = ImageDataSettings::Create();
  full_image_data_ = ImageData::Create(10, 10, settings, ASSERT_NO_EXCEPTION);
  partial_image_data_ = ImageData::Create(2, 2, settings, ASSERT_NO_EXCEPTION);

  NonThrowableExceptionState exception_state;
  auto* opaque_gradient = MakeGarbageCollected<CanvasGradient>(
      gfx::PointF(0, 0), gfx::PointF(10, 0));
  opaque_gradient->addColorStop(0, String("green"), exception_state);
  EXPECT_FALSE(exception_state.HadException());
  opaque_gradient->addColorStop(1, String("blue"), exception_state);
  EXPECT_FALSE(exception_state.HadException());
  OpaqueGradient() = opaque_gradient;

  auto* alpha_gradient = MakeGarbageCollected<CanvasGradient>(
      gfx::PointF(0, 0), gfx::PointF(10, 0));
  alpha_gradient->addColorStop(0, String("green"), exception_state);
  EXPECT_FALSE(exception_state.HadException());
  alpha_gradient->addColorStop(1, String("rgba(0, 0, 255, 0.5)"),
                               exception_state);
  EXPECT_FALSE(exception_state.HadException());
  AlphaGradient() = alpha_gradient;
}

void CanvasRenderingContext2DTestBase::TearDown() {
  ThreadState::Current()->CollectAllGarbageForTesting(
      ThreadState::StackState::kNoHeapPointers);

  // Tear down WebViewHelper because we override Platform in some tests which
  // must be torn down after WebViewHelper.
  web_view_helper_ = nullptr;

  // Must be torn down after WebViewHelper since its destructor can create a
  // fresh context provider otherwise.
  SharedGpuContext::Reset();

  // Prevent CanvasPerformanceMonitor state from leaking between tests.
  CanvasRenderingContext::GetCanvasPerformanceMonitor().ResetForTesting();

  task_environment_.FastForwardUntilNoTasksRemain();
}

//============================================================================

// Sets up an accelerated CanvasResourceProvider, accelerated compositing, and a
// CcLayer on the passed-in HTMLCanvasElement and context. Returns false if the
// CcLayer couldn't be created.
bool SetUpFullAccelerationAndCcLayer(HTMLCanvasElement& canvas_element,
                                     CanvasRenderingContext2D* context) {
  // Install a CanvasResourceProvider that is accelerated and supports direct
  // compositing (the latter is necessary for
  // GetOrCreateCcLayerForCanvas2DIfNeeded() to succeed).
  CHECK(context->InitializeBacking());

  // Put the host in GPU compositing mode.
  canvas_element.SetPreferred2DRasterMode(RasterModeHint::kPreferGPU);

  // Create the CcLayer.
  return canvas_element.GetOrCreateCcLayerForCanvas2DIfNeeded() != nullptr;
}

TEST_P(CanvasRenderingContext2DTest, NoRecreationOfResourceProviderAfterDraw) {
  CreateContext();
  ASSERT_TRUE(Context2D()->InitializeBacking());
  auto* surface = Context2D()->GetSoftwareSurfaceForTesting();
  ASSERT_TRUE(surface);
  Context2D()->fillRect(3, 3, 1, 1);
  EXPECT_EQ(surface, Context2D()->GetSoftwareSurfaceForTesting());
}

// Tests that new software backings are transparent black, which relies on
// SkSurfaces::Raster() zero-initializing its pixels. This has security
// implications: not clearing re-used memory could leak private data.
TEST_P(CanvasRenderingContext2DTest, NewSoftwareBackingIsTransparentBlack) {
  CreateContext();
  ASSERT_TRUE(Context2D()->InitializeBacking());
  SkSurface* surface = Context2D()->GetSoftwareSurfaceForTesting();
  ASSERT_TRUE(surface);
  EXPECT_TRUE(AllPixelsAre(*surface, SK_ColorTRANSPARENT));

  // Dirty and drop the backing. The new backing must not show its pixels.
  surface->getCanvas()->clear(SK_ColorRED);
  Context2D()->ResetBacking();
  ASSERT_TRUE(Context2D()->InitializeBacking());
  surface = Context2D()->GetSoftwareSurfaceForTesting();
  ASSERT_TRUE(surface);
  EXPECT_TRUE(AllPixelsAre(*surface, SK_ColorTRANSPARENT));
}

// Tests that a new software backing of an `{alpha: false}` canvas is opaque
// black.
TEST_P(CanvasRenderingContext2DTest, NewOpaqueSoftwareBackingIsOpaqueBlack) {
  CanvasContextCreationAttributesCore opaque_attrs;
  opaque_attrs.alpha = false;
  CanvasElement().GetCanvasRenderingContext(GetExecutionContext(), String("2d"),
                                            opaque_attrs);
  auto* context = static_cast<CanvasRenderingContext2D*>(
      CanvasElement().RenderingContext());
  ASSERT_NE(context, nullptr);
  ASSERT_TRUE(context->InitializeBacking());
  SkSurface* surface = context->GetSoftwareSurfaceForTesting();
  ASSERT_TRUE(surface);
  EXPECT_TRUE(AllPixelsAre(*surface, SK_ColorBLACK));
}

TEST_P(CanvasRenderingContext2DTest,
       NonDisplayedNonPaintableCanvasIsNotRateLimited) {
  CreateContext();
  EXPECT_FALSE(!!CanvasElement().RateLimiter());

  CanvasElement().SetIsDisplayed(false);
  EXPECT_FALSE(!!CanvasElement().RateLimiter());

  // Invoking FinalizeFrame() twice should not result in rate limiting as the
  // canvas is not displayed.
  Context2D()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  Context2D()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  EXPECT_FALSE(!!CanvasElement().RateLimiter());
}

TEST_P(CanvasRenderingContext2DTest,
       NonDisplayedPaintableCanvasIsNotRateLimited) {
  CreateContext();
  EXPECT_FALSE(!!CanvasElement().RateLimiter());

  CanvasElement().SetIsDisplayed(false);
  Context2D()->InitializeBacking();
  EXPECT_FALSE(!!CanvasElement().RateLimiter());

  // Invoking FinalizeFrame() twice should not result in rate limiting as the
  // canvas is not displayed.
  Context2D()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  Context2D()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  EXPECT_FALSE(!!CanvasElement().RateLimiter());
}

TEST_P(CanvasRenderingContext2DTest,
       DisplayedNonPaintableCanvasIsNotRateLimited) {
  CreateContext();
  EXPECT_FALSE(!!CanvasElement().RateLimiter());

  CanvasElement().SetIsDisplayed(true);
  EXPECT_FALSE(!!CanvasElement().RateLimiter());

  // Invoking FinalizeFrame() twice should not result in rate limiting as the
  // canvas is not paintable.
  Context2D()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  Context2D()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  EXPECT_FALSE(!!CanvasElement().RateLimiter());
}

TEST_P(CanvasRenderingContext2DTest,
       DisplayedPaintableNonCompositedCanvasIsNotRateLimited) {
  CreateContext();
  EXPECT_FALSE(!!CanvasElement().RateLimiter());

  // Install a software surface, which does not support direct compositing.
  Context2D()->CreateSoftwareSurfaceForTesting();

  CanvasElement().SetIsDisplayed(true);
  EXPECT_FALSE(!!CanvasElement().RateLimiter());

  // Invoking FinalizeFrame() twice should not result in rate limiting as the
  // canvas is not composited.
  Context2D()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  Context2D()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  EXPECT_FALSE(!!CanvasElement().RateLimiter());
  Context2D()->ResetBacking();
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       DisplayedPaintableCompositedCanvasIsRateLimited) {
  CreateContext();
  EXPECT_FALSE(!!CanvasElement().RateLimiter());

  Context2D()->InitializeBacking();
  ASSERT_TRUE(Context2D()->IsComposited());

  CanvasElement().SetIsDisplayed(true);
  EXPECT_FALSE(!!CanvasElement().RateLimiter());

  // Invoking FinalizeFrame() twice should result in rate limiting.
  Context2D()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  Context2D()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  EXPECT_TRUE(!!CanvasElement().RateLimiter());
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       HidingCanvasTurnsOffRateLimiting) {
  CreateContext();
  EXPECT_FALSE(!!CanvasElement().RateLimiter());

  Context2D()->InitializeBacking();
  ASSERT_TRUE(Context2D()->IsComposited());

  CanvasElement().SetIsDisplayed(true);
  EXPECT_FALSE(!!CanvasElement().RateLimiter());

  Context2D()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  Context2D()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  EXPECT_TRUE(!!CanvasElement().RateLimiter());

  CanvasElement().SetIsDisplayed(false);
  EXPECT_FALSE(!!CanvasElement().RateLimiter());

  Context2D()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  Context2D()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  EXPECT_FALSE(!!CanvasElement().RateLimiter());
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       DeferredFlushInFinalizeFrameWhenComposited) {
  ScopedCanvas2dDeferredFlushForTest enable_feature(true);
  CreateContext();

  Context2D()->InitializeBacking();
  ASSERT_TRUE(Context2D()->IsComposited());
  ASSERT_TRUE(CanvasElement().GetOrCreateCcLayerForCanvas2DIfNeeded());

  // Flush is deferred on kCanvasPushFrame for composited canvas.
  Context2D()->fillRect(0, 0, 10, 10);
  EXPECT_TRUE(Context2D()->Recorder()->HasRecordedDrawOps());

  Context2D()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  // Flush is deferred; paint ops remain recorded in the buffer.
  EXPECT_TRUE(Context2D()->Recorder()->HasRecordedDrawOps());

  // PrepareTransferableResource flushes the recording.
  viz::TransferableResource resource;
  viz::ReleaseCallback release_callback;
  ASSERT_TRUE(CanvasElement().PrepareTransferableResource(&resource,
                                                          &release_callback));
  EXPECT_FALSE(Context2D()->Recorder()->HasRecordedDrawOps());
  if (release_callback) {
    std::move(release_callback).Run(gpu::SyncToken(), /*lost_resource=*/true);
  }

  // A non-push-frame reason (e.g. kOther) flushes immediately.
  Context2D()->fillRect(0, 0, 10, 10);
  EXPECT_TRUE(Context2D()->Recorder()->HasRecordedDrawOps());
  Context2D()->FinalizeFrame(FlushReason::kOther);
  EXPECT_FALSE(Context2D()->Recorder()->HasRecordedDrawOps());

  // Disable the feature flag for Canvas2dDeferredFlush to verify it returns
  // to flushing composited canvas frames for FlushReason::kCanvasPushFrame.
  ScopedCanvas2dDeferredFlushForTest disable_feature(false);
  Context2D()->fillRect(0, 0, 10, 10);
  EXPECT_TRUE(Context2D()->Recorder()->HasRecordedDrawOps());
  Context2D()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  EXPECT_FALSE(Context2D()->Recorder()->HasRecordedDrawOps());
}

TEST_P(CanvasRenderingContext2DTest, FlushNotDeferredWhenNonComposited) {
  ScopedCanvas2dDeferredFlushForTest enable_feature(true);
  CreateContext();

  // Install a software surface, which does not support direct compositing.
  Context2D()->CreateSoftwareSurfaceForTesting();
  ASSERT_FALSE(Context2D()->IsComposited());

  // Non-composited canvas flushes immediately on kCanvasPushFrame.
  Context2D()->fillRect(0, 0, 10, 10);
  EXPECT_TRUE(Context2D()->Recorder()->HasRecordedDrawOps());

  Context2D()->FinalizeFrame(FlushReason::kCanvasPushFrame);
  EXPECT_FALSE(Context2D()->Recorder()->HasRecordedDrawOps());

  Context2D()->ResetBacking();
}

TEST_P(CanvasRenderingContext2DTest, GetImageWithAccelerationDisabled) {
  CreateContext();

  Context2D()->InitializeBacking();
  ASSERT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kCPU);

  EXPECT_FALSE(
      Context2D()->GetImage()->PaintImageForCurrentFrame().IsTextureBacked());

  // The GetImage() call should have preserved the rasterization mode as well as
  // the validity of the resource.
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kCPU);
  EXPECT_TRUE(Context2D()->IsBackingValid());
}

TEST_P(CanvasRenderingContext2DTest, FillRect_FullCoverage) {
  // Fill rect no longer supports overdraw optimizations
  // Reason: low real world incidence not worth the test overhead.
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->fillRect(-1, -1, 12, 12);

  EXPECT_THAT(
      Context2D()->FlushCanvas(FlushReason::kOther),
      Optional(RecordedOpsAre(
          PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(3, 3, 1, 1), FillFlags()),
          PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(-1, -1, 12, 12),
                                FillFlags()))));
}

TEST_P(CanvasRenderingContext2DTest, ClearRect_ExactCoverage) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->clearRect(0, 0, 10, 10);

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(PaintOpEq<DrawRectOp>(
                  SkRect::MakeXYWH(0, 0, 10, 10), ClearRectFlags()))));
}

TEST_P(CanvasRenderingContext2DTest, ClearRect_PartialCoverage) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->clearRect(0, 0, 9, 9);

  EXPECT_THAT(
      Context2D()->FlushCanvas(FlushReason::kOther),
      Optional(RecordedOpsAre(
          PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(3, 3, 1, 1), FillFlags()),
          PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(0, 0, 9, 9),
                                ClearRectFlags()))));
}

TEST_P(CanvasRenderingContext2DTest, ClearRect_InsideLayer) {
  // Overdraw is not currently implemented when layers are opened.
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  NonThrowableExceptionState no_exception;
  Context2D()->fillRect(1, 1, 1, 1);
  Context2D()->beginLayer(GetScriptState(), BeginLayerOptions::Create(),
                          no_exception);
  Context2D()->fillRect(2, 2, 2, 2);
  Context2D()->clearRect(0, 0, 10, 10);
  Context2D()->fillRect(3, 3, 3, 3);
  Context2D()->endLayer(no_exception);

  EXPECT_THAT(
      Context2D()->FlushCanvas(FlushReason::kOther),
      Optional(RecordedOpsAre(
          PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(1, 1, 1, 1), FillFlags()),
          DrawRecordOpEq(
              PaintOpEq<SaveLayerAlphaOp>(1.0f),
              PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(2, 2, 2, 2), FillFlags()),
              PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(0, 0, 10, 10),
                                    ClearRectFlags()),
              PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(3, 3, 3, 3), FillFlags()),
              PaintOpEq<RestoreOp>()))));
}

TEST_P(CanvasRenderingContext2DTest, ClearRect_InsideNestedLayer) {
  // Overdraw is not currently implemented when layers are opened.
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  NonThrowableExceptionState no_exception;
  Context2D()->fillRect(1, 1, 1, 1);
  Context2D()->beginLayer(GetScriptState(), BeginLayerOptions::Create(),
                          no_exception);
  Context2D()->fillRect(2, 2, 2, 2);
  Context2D()->beginLayer(GetScriptState(), BeginLayerOptions::Create(),
                          no_exception);
  Context2D()->fillRect(3, 3, 3, 3);
  Context2D()->clearRect(0, 0, 10, 10);
  Context2D()->fillRect(4, 4, 4, 4);
  Context2D()->endLayer(no_exception);
  Context2D()->endLayer(no_exception);

  EXPECT_THAT(
      Context2D()->FlushCanvas(FlushReason::kOther),
      Optional(RecordedOpsAre(
          PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(1, 1, 1, 1), FillFlags()),
          DrawRecordOpEq(
              PaintOpEq<SaveLayerAlphaOp>(1.0f),
              PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(2, 2, 2, 2), FillFlags()),
              PaintOpEq<SaveLayerAlphaOp>(1.0f),
              PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(3, 3, 3, 3), FillFlags()),
              PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(0, 0, 10, 10),
                                    ClearRectFlags()),
              PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(4, 4, 4, 4), FillFlags()),
              PaintOpEq<RestoreOp>(), PaintOpEq<RestoreOp>()))));
}

TEST_P(CanvasRenderingContext2DTest, ClearRect_GlobalAlpha) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  Context2D()->setGlobalAlpha(0.5f);
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->clearRect(0, 0, 10, 10);

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(PaintOpEq<DrawRectOp>(
                  SkRect::MakeXYWH(0, 0, 10, 10), ClearRectFlags()))));
}

TEST_P(CanvasRenderingContext2DTest, ClearRect_TransparentGradient) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  auto* script_state = GetScriptState();
  ScriptState::Scope script_state_scope(script_state);
  SetFillStyleHelper(Context2D(), script_state, AlphaGradient().Get());
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->clearRect(0, 0, 10, 10);

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(PaintOpEq<DrawRectOp>(
                  SkRect::MakeXYWH(0, 0, 10, 10), ClearRectFlags()))));
}

TEST_P(CanvasRenderingContext2DTest, ClearRect_Filter) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  V8UnionCanvasFilterOrString* filter =
      MakeGarbageCollected<V8UnionCanvasFilterOrString>("blur(4px)");
  Context2D()->setFilter(ToScriptStateForMainWorld(GetDocument().GetFrame()),
                         filter);
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->clearRect(0, 0, 10, 10);

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(PaintOpEq<DrawRectOp>(
                  SkRect::MakeXYWH(0, 0, 10, 10), ClearRectFlags()))));
}

TEST_P(CanvasRenderingContext2DTest, ClearRect_TransformPartialCoverage) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  Context2D()->translate(1, 1);
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->clearRect(0, 0, 10, 10);

  EXPECT_THAT(
      Context2D()->FlushCanvas(FlushReason::kOther),
      Optional(RecordedOpsAre(
          PaintOpIs<TranslateOp>(),
          PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(3, 3, 1, 1), FillFlags()),
          PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(0, 0, 10, 10),
                                ClearRectFlags()))));
}

TEST_P(CanvasRenderingContext2DTest, ClearRect_TransformCompleteCoverage) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  Context2D()->translate(1, 1);
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->clearRect(-1, -1, 10, 10);

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(
                  PaintOpEq<SetMatrixOp>(SkM44(1, 0, 0, 1,  //
                                               0, 1, 0, 1,  //
                                               0, 0, 1, 0,  //
                                               0, 0, 0, 1)),
                  PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(-1, -1, 10, 10),
                                        ClearRectFlags()))));
}

TEST_P(CanvasRenderingContext2DTest, ClearRect_IgnoreCompositeOp) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  Context2D()->setGlobalCompositeOperation(String("destination-in"));
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->clearRect(0, 0, 10, 10);

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(PaintOpEq<DrawRectOp>(
                  SkRect::MakeXYWH(0, 0, 10, 10), ClearRectFlags()))));
}

TEST_P(CanvasRenderingContext2DTest, ClearRect_Clipped) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  Context2D()->rect(0, 0, 5, 5);
  Context2D()->clip();
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->clearRect(0, 0, 10, 10);

  EXPECT_THAT(
      Context2D()->FlushCanvas(FlushReason::kOther),
      Optional(RecordedOpsAre(
          PaintOpIs<ClipRectOp>(),
          PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(3, 3, 1, 1), FillFlags()),
          PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(0, 0, 10, 10),
                                ClearRectFlags()))));
}

TEST_P(CanvasRenderingContext2DTest, DrawImage_ExactCoverage) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  NonThrowableExceptionState exception_state;
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->drawImage(&opaque_bitmap_, 0, 0, 10, 10, 0, 0, 10, 10,
                         exception_state);

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(PaintOpIs<DrawImageRectOp>())));
}

TEST_P(CanvasRenderingContext2DTest, DrawImage_Magnified) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  NonThrowableExceptionState exception_state;
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->drawImage(&opaque_bitmap_, 0, 0, 1, 1, 0, 0, 10, 10,
                         exception_state);

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(PaintOpIs<DrawImageRectOp>())));
}

TEST_P(CanvasRenderingContext2DTest, DrawImage_GlobalAlpha) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  NonThrowableExceptionState exception_state;
  Context2D()->setGlobalAlpha(0.5f);
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->drawImage(&opaque_bitmap_, 0, 0, 10, 10, 0, 0, 10, 10,
                         exception_state);

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(PaintOpIs<DrawRectOp>(),
                                      PaintOpIs<DrawImageRectOp>())));
}

TEST_P(CanvasRenderingContext2DTest, DrawImage_TransparentBitmap) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  NonThrowableExceptionState exception_state;
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->drawImage(&alpha_bitmap_, 0, 0, 10, 10, 0, 0, 10, 10,
                         exception_state);

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(PaintOpIs<DrawRectOp>(),
                                      PaintOpIs<DrawImageRectOp>())));
}

TEST_P(CanvasRenderingContext2DTest, DrawImage_Filter) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  NonThrowableExceptionState exception_state;
  V8UnionCanvasFilterOrString* filter =
      MakeGarbageCollected<V8UnionCanvasFilterOrString>("blur(4px)");
  Context2D()->setFilter(ToScriptStateForMainWorld(GetDocument().GetFrame()),
                         filter);
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->drawImage(&opaque_bitmap_, 0, 0, 10, 10, 0, 0, 10, 10,
                         exception_state);

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(
                  // Composited DrawRectOp:
                  PaintOpIs<SetMatrixOp>(), PaintOpIs<SaveLayerOp>(),
                  PaintOpIs<SetMatrixOp>(), PaintOpIs<DrawRectOp>(),
                  PaintOpIs<RestoreOp>(), PaintOpIs<SetMatrixOp>(),
                  // Composited DrawImageRectOp:
                  PaintOpIs<SetMatrixOp>(), PaintOpIs<SaveLayerOp>(),
                  PaintOpIs<SetMatrixOp>(), PaintOpIs<DrawImageRectOp>(),
                  PaintOpIs<RestoreOp>(), PaintOpIs<SetMatrixOp>())));
}

TEST_P(CanvasRenderingContext2DTest, DrawImage_PartialCoverage1) {
  base::HistogramTester histogram_tester;
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  NonThrowableExceptionState exception_state;
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->drawImage(&opaque_bitmap_, 0, 0, 10, 10, 1, 0, 10, 10,
                         exception_state);

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(PaintOpIs<DrawRectOp>(),
                                      PaintOpIs<DrawImageRectOp>())));
  EXPECT_FALSE(exception_state.HadException());
}

TEST_P(CanvasRenderingContext2DTest, DrawImage_PartialCoverage2) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  NonThrowableExceptionState exception_state;
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->drawImage(&opaque_bitmap_, 0, 0, 10, 10, 0, 0, 9, 9,
                         exception_state);

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(PaintOpIs<DrawRectOp>(),
                                      PaintOpIs<DrawImageRectOp>())));
}

TEST_P(CanvasRenderingContext2DTest, DrawImage_FullCoverage) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  NonThrowableExceptionState exception_state;
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->drawImage(&opaque_bitmap_, 0, 0, 10, 10, 0, 0, 11, 11,
                         exception_state);

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(PaintOpIs<DrawImageRectOp>())));
}

TEST_P(CanvasRenderingContext2DTest, DrawImage_TransformFullCoverage) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  NonThrowableExceptionState exception_state;
  Context2D()->translate(-1, 0);
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->drawImage(&opaque_bitmap_, 0, 0, 10, 10, 1, 0, 10, 10,
                         exception_state);

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(PaintOpIs<SetMatrixOp>(),
                                      PaintOpIs<DrawImageRectOp>())));
}

TEST_P(CanvasRenderingContext2DTest, DrawImage_TransformPartialCoverage) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  NonThrowableExceptionState exception_state;
  Context2D()->translate(-1, 0);
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->drawImage(&opaque_bitmap_, 0, 0, 10, 10, 0, 0, 10, 10,
                         exception_state);

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(PaintOpIs<TranslateOp>(),  //
                                      PaintOpIs<DrawRectOp>(),   //
                                      PaintOpIs<DrawImageRectOp>())));
}

TEST_P(CanvasRenderingContext2DTest, DrawImage_TransparenBitmapOpaqueGradient) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  auto* script_state = GetScriptState();
  ScriptState::Scope script_state_scope(script_state);
  NonThrowableExceptionState exception_state;
  SetFillStyleHelper(Context2D(), GetScriptState(), OpaqueGradient().Get());
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->drawImage(&alpha_bitmap_, 0, 0, 10, 10, 0, 0, 10, 10,
                         exception_state);

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(PaintOpIs<DrawRectOp>(),
                                      PaintOpIs<DrawImageRectOp>())));
}

TEST_P(CanvasRenderingContext2DTest,
       DrawImage_OpaqueBitmapTransparentGradient) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  auto* script_state = GetScriptState();
  ScriptState::Scope script_state_scope(script_state);
  NonThrowableExceptionState exception_state;
  SetFillStyleHelper(Context2D(), GetScriptState(), AlphaGradient().Get());
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->drawImage(&opaque_bitmap_, 0, 0, 10, 10, 0, 0, 10, 10,
                         exception_state);

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(PaintOpIs<DrawImageRectOp>())));
}

TEST_P(CanvasRenderingContext2DTest, DrawImage_CopyPartialCoverage) {
  // The 'copy' blend mode no longer trigger the overdraw optimization
  // Reason: low real-world incidence, test overhead not justified.
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  NonThrowableExceptionState exception_state;
  Context2D()->setGlobalCompositeOperation(String("copy"));
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->drawImage(&opaque_bitmap_, 0, 0, 10, 10, 1, 0, 10, 10,
                         exception_state);

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(
                  // Copy composite op clears the frame before each draw ops.
                  PaintOpIs<DrawColorOp>(), PaintOpIs<DrawRectOp>(),
                  PaintOpIs<DrawColorOp>(), PaintOpIs<DrawImageRectOp>())));
}

TEST_P(CanvasRenderingContext2DTest, DrawImage_CopyTransformPartialCoverage) {
  // Overdraw optimizations with the 'copy' composite operation are no longer
  // supported. Reason: low real-world incidence, test overhead not justified.
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  NonThrowableExceptionState exception_state;
  Context2D()->setGlobalCompositeOperation(String("copy"));
  Context2D()->translate(1, 1);
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->drawImage(&opaque_bitmap_, 0, 0, 10, 10, 1, 0, 10, 10,
                         exception_state);

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(
                  PaintOpIs<TranslateOp>(),
                  // Copy composite op clears the frame before each draw ops.
                  PaintOpIs<DrawColorOp>(), PaintOpIs<DrawRectOp>(),
                  PaintOpIs<DrawColorOp>(), PaintOpIs<DrawImageRectOp>())));
}

TEST_P(CanvasRenderingContext2DTest, DrawImage_Clipped) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  NonThrowableExceptionState exception_state;
  Context2D()->rect(0, 0, 5, 5);
  Context2D()->clip();
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->drawImage(&opaque_bitmap_, 0, 0, 10, 10, 0, 0, 10, 10,
                         exception_state);

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(PaintOpIs<ClipRectOp>(),  //
                                      PaintOpIs<DrawRectOp>(),  //
                                      PaintOpIs<DrawImageRectOp>())));
}

// Tests that an `{alpha: false}` canvas source returns `IsOpaque() == false`
// while it has open layers, and returns `true` again once the layer is closed.
TEST_P(CanvasRenderingContext2DTest, OpenLayerOpaqueCanvasIsNotOpaque) {
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  static constexpr int kCanvasSize = 10;

  auto* src_canvas = MakeGarbageCollected<HTMLCanvasElement>(GetDocument());
  src_canvas->SetSize(gfx::Size(kCanvasSize, kCanvasSize));
  CanvasContextCreationAttributesCore opaque_attrs;
  opaque_attrs.alpha = false;
  src_canvas->GetCanvasRenderingContext(GetExecutionContext(), String("2d"),
                                        opaque_attrs);
  auto* src_context =
      static_cast<CanvasRenderingContext2D*>(src_canvas->RenderingContext());
  ASSERT_NE(src_context, nullptr);
  ASSERT_TRUE(src_context->InitializeBacking());
  EXPECT_TRUE(src_canvas->IsOpaque());

  NonThrowableExceptionState no_exception;
  src_context->beginLayer(GetScriptState(), BeginLayerOptions::Create(),
                          no_exception);
  EXPECT_FALSE(src_canvas->IsOpaque());
  src_context->endLayer(no_exception);
  EXPECT_TRUE(src_canvas->IsOpaque());
}

// Tests that an `{alpha: false}` canvas source without a backing or hibernated
// snapshot returns `IsOpaque() == false`, preventing `drawImage` from
// discarding prior draw ops via the overdraw optimization, and returns `true`
// once its backing is initialized.
TEST_P(CanvasRenderingContext2DTest,
       DrawImage_UnbackedOpaqueCanvasDoesNotOverdraw) {
  static constexpr int kCanvasSize = 10;
  static constexpr int kFillRectCoord = 3;
  static constexpr int kFillRectSize = 1;
  CreateContext();
  CanvasElement().SetSize(gfx::Size(kCanvasSize, kCanvasSize));

  auto* src_canvas = MakeGarbageCollected<HTMLCanvasElement>(GetDocument());
  src_canvas->SetSize(gfx::Size(kCanvasSize, kCanvasSize));
  CanvasContextCreationAttributesCore opaque_attrs;
  opaque_attrs.alpha = false;
  src_canvas->GetCanvasRenderingContext(GetExecutionContext(), String("2d"),
                                        opaque_attrs);
  auto* src_context =
      static_cast<CanvasRenderingContext2D*>(src_canvas->RenderingContext());
  ASSERT_NE(src_context, nullptr);
  ASSERT_FALSE(src_context->HasBacking());
  EXPECT_FALSE(src_canvas->IsOpaque());

  Context2D()->fillRect(kFillRectCoord, kFillRectCoord, kFillRectSize,
                        kFillRectSize);
  Context2D()->drawImage(src_canvas, 0, 0, kCanvasSize, kCanvasSize, 0, 0,
                         kCanvasSize, kCanvasSize, ASSERT_NO_EXCEPTION);
  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(PaintOpIs<DrawRectOp>(),
                                      PaintOpIs<DrawImageRectOp>())));

  ASSERT_TRUE(src_context->InitializeBacking());
  EXPECT_TRUE(src_canvas->IsOpaque());
}

// Tests that an `{alpha: false}` canvas source returns `IsOpaque() == false`
// when its context is lost, preventing `drawImage` from discarding prior draw
// ops via the overdraw optimization.
TEST_P(CanvasRenderingContext2DTest,
       DrawImage_LostOpaqueCanvasDoesNotOverdraw) {
  static constexpr int kCanvasSize = 10;
  CreateContext();
  CanvasElement().SetSize(gfx::Size(kCanvasSize, kCanvasSize));

  auto* src_canvas = MakeGarbageCollected<HTMLCanvasElement>(GetDocument());
  src_canvas->SetSize(gfx::Size(kCanvasSize, kCanvasSize));
  CanvasContextCreationAttributesCore opaque_attrs;
  opaque_attrs.alpha = false;
  src_canvas->GetCanvasRenderingContext(GetExecutionContext(), String("2d"),
                                        opaque_attrs);
  auto* src_context =
      static_cast<CanvasRenderingContext2D*>(src_canvas->RenderingContext());
  ASSERT_NE(src_context, nullptr);
  ASSERT_TRUE(src_context->InitializeBacking());
  EXPECT_TRUE(src_canvas->IsOpaque());

  src_context->LoseContext(CanvasRenderingContext::kSyntheticLostContext);
  EXPECT_FALSE(src_canvas->IsOpaque());

  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->drawImage(src_canvas, 0, 0, kCanvasSize, kCanvasSize, 0, 0,
                         kCanvasSize, kCanvasSize, ASSERT_NO_EXCEPTION);
  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(PaintOpIs<DrawRectOp>(),
                                      PaintOpIs<DrawImageRectOp>())));
}

// Tests that the `cc::TextureLayer` created for an `{alpha: false}` accelerated
// 2D canvas marks `contents_opaque()` as `true` even when the backing is
// initialized after context creation (for example, after resizing from empty).
TEST_P(CanvasRenderingContext2DTestAccelerated,
       OpaqueCanvasCcLayerIsOpaqueAfterDeferredBackingInit) {
  static constexpr int kCanvasWidth = 300;
  static constexpr int kCanvasHeight = 150;
  CanvasElement().SetSize(gfx::Size());
  CanvasContextCreationAttributesCore opaque_attrs;
  opaque_attrs.alpha = false;
  CanvasElement().GetCanvasRenderingContext(GetExecutionContext(), String("2d"),
                                            opaque_attrs);
  auto* context = static_cast<CanvasRenderingContext2D*>(
      CanvasElement().RenderingContext());
  ASSERT_NE(context, nullptr);
  ASSERT_FALSE(context->IsOpaque());

  CanvasElement().SetSize(gfx::Size(kCanvasWidth, kCanvasHeight));
  ASSERT_TRUE(context->InitializeBacking());
  ASSERT_TRUE(context->IsComposited());

  cc::TextureLayer* layer =
      CanvasElement().GetOrCreateCcLayerForCanvas2DIfNeeded();
  ASSERT_NE(layer, nullptr);
  EXPECT_TRUE(layer->contents_opaque());
}

TEST_P(CanvasRenderingContext2DTestAccelerated, PutImageData_FullCoverage) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));
  Context2D()->InitializeBacking();

  // The recording will be cleared, so nothing will be rastered before
  // `WritePixels` is called.
  InSequence s;
  EXPECT_CALL(*test_raster_interface(), RasterRecord).Times(0);
  EXPECT_CALL(*test_raster_interface(), WritePixels).Times(1);

  NonThrowableExceptionState exception_state;
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->putImageData(full_image_data_.Get(), 0, 0, exception_state);

  // `putImageData` isn't included in the recording, keeping it empty.
  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther), Eq(std::nullopt));

  // `putImageData` overdraw isn't handled by
  // `BaseRenderingContext2D::CheckOverdraw` like other draw operations, so the
  // histograms aren't updated.
}

TEST_P(CanvasRenderingContext2DTestAccelerated, PutImageData_PartialCoverage) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));
  Context2D()->InitializeBacking();

  // `putImageData` forces a flush, so the `fillRect` will get rasterized before
  // `WritePixels` is called.
  InSequence s;
  EXPECT_CALL(*test_raster_interface(),
              RasterRecord(RecordedOpsAre(PaintOpIs<DrawRectOp>())))
      .Times(1);
  EXPECT_CALL(*test_raster_interface(), WritePixels).Times(1);

  // `putImageData` forces a flush, which clears the recording.
  NonThrowableExceptionState exception_state;
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->putImageData(partial_image_data_.Get(), 0, 0, exception_state);

  // `putImageData` isn't included in the recording, keeping it empty.
  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther), Eq(std::nullopt));

  // `putImageData` overdraw isn't handled by
  // `BaseRenderingContext2D::CheckOverdraw` like other draw operations, so the
  // histograms aren't updated.
}

TEST_P(CanvasRenderingContext2DTest, Path_FullCoverage) {
  // This case is an overdraw but the current detection logic rejects all
  // paths.
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->rect(-1, -1, 12, 12);
  Context2D()->fill();

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(PaintOpIs<DrawRectOp>(),
                                      PaintOpIs<DrawPathOp>())));
}

TEST_P(CanvasRenderingContext2DTest, WritePixelsDoesNotClearFrame) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));

  // A fresh canvas starts with clear_frame() == true.
  EXPECT_TRUE(Context2D()->clear_frame());

  // Calling putImageData (WritePixels) covering the entire canvas writes raw
  // pixels directly to the backing store without recording paint ops. Thus,
  // clear_frame() must become false so that subsequent draws are not
  // mistakenly vector-printed without these pixels.
  NonThrowableExceptionState exception_state;
  Context2D()->putImageData(full_image_data_.Get(), 0, 0, exception_state);
  EXPECT_FALSE(Context2D()->clear_frame());

  // Subsequent drawing and flushing must also leave clear_frame() as false.
  Context2D()->fillRect(0, 0, 5, 5);
  Context2D()->FlushCanvas(FlushReason::kOther);
  EXPECT_FALSE(Context2D()->clear_frame());

  // An explicit clear resets clear_frame() back to true.
  Context2D()->clearRect(0, 0, 10, 10);
  EXPECT_TRUE(Context2D()->clear_frame());

  // Partial-coverage putImageData also leaves clear_frame() as false.
  Context2D()->putImageData(partial_image_data_.Get(), 0, 0, exception_state);
  EXPECT_FALSE(Context2D()->clear_frame());
}

//==============================================================================

TEST_P(CanvasRenderingContext2DTest, ImageResourceLifetime) {
  auto* canvas = To<HTMLCanvasElement>(
      GetDocument().CreateRawElement(html_names::kCanvasTag));
  canvas->SetSize(gfx::Size(40, 40));
  ImageBitmap* image_bitmap_derived = nullptr;
  {
    const ImageBitmapOptions* default_options = ImageBitmapOptions::Create();
    std::optional<gfx::Rect> crop_rect =
        gfx::Rect(0, 0, canvas->width(), canvas->height());
    auto* image_bitmap_from_canvas =
        MakeGarbageCollected<ImageBitmap>(canvas, crop_rect, default_options);
    ASSERT_TRUE(image_bitmap_from_canvas);

    crop_rect = gfx::Rect(0, 0, 20, 20);
    image_bitmap_derived = MakeGarbageCollected<ImageBitmap>(
        image_bitmap_from_canvas, crop_rect, default_options);
    ASSERT_TRUE(image_bitmap_derived);
  }
  CanvasContextCreationAttributesCore attributes;
  CanvasRenderingContext2D* context =
      static_cast<CanvasRenderingContext2D*>(canvas->GetCanvasRenderingContext(
          GetExecutionContext(), "2d", attributes));
  DummyExceptionStateForTesting exception_state;
  auto* image_source =
      MakeGarbageCollected<V8CanvasImageSource>(image_bitmap_derived);
  context->drawImage(image_source, 0, 0, exception_state);
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       GPUMemoryUpdateForAcceleratedCanvas) {
  CreateContext();

  gfx::Size size(10, 10);
  CanvasElement().SetPreferred2DRasterMode(RasterModeHint::kPreferGPU);
  CanvasElement().SetSize(size);
  Context2D()->InitializeBacking();

  // 800 = 10 * 10 * 4 * 2 where 10*10 is canvas size, 4 is num of bytes per
  // pixel per buffer, and 2 is an estimate of num of gpu buffers required

  // Switching accelerated mode to non-accelerated mode
  CanvasElement().SetPreferred2DRasterMode(RasterModeHint::kPreferCPU);
  CanvasElement().UpdateMemoryUsage();

  // Switching non-accelerated mode to accelerated mode
  CanvasElement().SetPreferred2DRasterMode(RasterModeHint::kPreferGPU);
  CanvasElement().UpdateMemoryUsage();

  // Creating a different accelerated image buffer
  auto* anotherCanvas =
      To<HTMLCanvasElement>(GetDocument().getElementById(AtomicString("d")));
  CanvasContextCreationAttributesCore attributes;
  anotherCanvas->GetCanvasRenderingContext(GetExecutionContext(), "2d",
                                           attributes);
  gfx::Size size2(10, 5);
  anotherCanvas->SetPreferred2DRasterMode(RasterModeHint::kPreferGPU);
  anotherCanvas->SetSize(size2);
  auto* second_canvas_context =
      static_cast<CanvasRenderingContext2D*>(anotherCanvas->RenderingContext());
  second_canvas_context->InitializeBacking();

  // Tear down the first image buffer that resides in current canvas element
  CanvasElement().SetSize(gfx::Size(20, 20));

  // Tear down the second image buffer
  anotherCanvas->SetSize(gfx::Size(20, 20));
}

TEST_P(CanvasRenderingContext2DTest, CanvasDisposedBeforeContext) {
  CreateContext();
  Context2D()->fillRect(0, 0, 1, 1);  // results in task observer registration

  // Dispose the canvas element before the context, matching the case where
  // HTMLCanvasElement::Dispose() runs before
  // CanvasRenderingContext2D::Dispose() within the same Oilpan GC pause.
  CanvasRenderingContext2D* context = Context2D();
  CanvasElement().DisposeForTesting();
  context->DisposeForTesting();
}

TEST_P(CanvasRenderingContext2DTest, ContextDisposedBeforeCanvas) {
  CreateContext();

  CanvasElement().DetachContext();
  // Passes by not crashing later during teardown
}

TEST_P(CanvasRenderingContext2DTest,
       UnacceleratedLowLatencyIsNotSingleBuffered) {
  ScopedCanvasUtils scoped_canvas_utils;
  // Ensure that the context will create a SharedImage provider for the test to
  // be meaningful.
  SetUseMappableSharedImagesForCanvas2DForTesting(true);
  ScopedTestingPlatformSupport<GpuCompositingTestPlatform> platform;
  const_cast<gpu::Capabilities&>(SharedGpuContext::ContextProviderWrapper()
                                     ->ContextProvider()
                                     .GetCapabilities())
      .texture_format_bgra8888 = true;

  CreateContext(kLowLatency);
  // No need to set-up the layer bridge when testing low latency mode.
  DrawSomething();
  EXPECT_TRUE(Context2D()->getContextAttributes()->desynchronized());
  EXPECT_TRUE(CanvasElement().LowLatencyEnabled());
  EXPECT_FALSE(Context2D()->IsSingleBuffered());
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kCPU);
}

TEST_P(CanvasRenderingContext2DTest,
       UnacceleratedIfNormalLatencyWillReadFrequently) {
  CreateContext(kNormalLatency,
                CanvasContextCreationAttributesCore::WillReadFrequently::kTrue);
  DrawSomething();
  EXPECT_TRUE(Context2D()->getContextAttributes()->willReadFrequently());
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kCPU);
}

TEST_P(CanvasRenderingContext2DTest,
       UnacceleratedIfLowLatencyWillReadFrequently) {
  CreateContext(kLowLatency,
                CanvasContextCreationAttributesCore::WillReadFrequently::kTrue);
  // No need to set-up the layer bridge when testing low latency mode.
  DrawSomething();
  EXPECT_TRUE(Context2D()->getContextAttributes()->willReadFrequently());
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kCPU);
}

// A willReadFrequently canvas rasterizes on the CPU, so drawing into it and
// reading it back must not create the shared GPU context, even when
// acceleration is allowed.
TEST_P(CanvasRenderingContext2DTestAccelerated,
       WillReadFrequentlyDoesNotCreateSharedGpuContext) {
  ASSERT_FALSE(SharedGpuContext::IsValidWithoutRestoringForTesting());

  auto* canvas = MakeGarbageCollected<HTMLCanvasElement>(GetDocument());
  CreateContext(kNormalLatency,
                CanvasContextCreationAttributesCore::WillReadFrequently::kTrue,
                canvas);
  auto* context =
      static_cast<CanvasRenderingContext2D*>(canvas->RenderingContext());

  NonThrowableExceptionState exception_state;
  context->fillRect(0, 0, 5, 5);
  context->drawImage(&opaque_bitmap_, 0, 0, 10, 10, 0, 0, 10, 10,
                     exception_state);
  context->getImageData(0, 0, 10, 10, exception_state);

  EXPECT_EQ(canvas->GetRasterModeForCanvas2D(), RasterMode::kCPU);
  EXPECT_FALSE(SharedGpuContext::IsValidWithoutRestoringForTesting());
}

TEST_P(CanvasRenderingContext2DTest,
       UnacceleratedAfterGetImageDataWithDefaultWillReadFrequently) {
  base::test::ScopedFeatureList feature_list_;
  CreateContext(kNormalLatency);
  gfx::Size size(10, 10);
  CanvasElement().SetPreferred2DRasterMode(RasterModeHint::kPreferGPU);
  CanvasElement().SetSize(size);

  DrawSomething();
  NonThrowableExceptionState exception_state;
  ImageDataSettings* settings = ImageDataSettings::Create();
  int read_count = BaseRenderingContext2D::kFallbackToCPUAfterReadbacks;
  while (read_count--) {
    Context2D()->getImageData(0, 0, 1, 1, settings, exception_state);
  }
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kCPU);
}

TEST_P(CanvasRenderingContext2DTest, AutoFlush) {
  CreateContext();
  gfx::Size size(10, 10);
  CanvasElement().SetPreferred2DRasterMode(RasterModeHint::kPreferGPU);
  CanvasElement().SetSize(size);
  Context2D()->fillRect(0, 0, 1, 1);  // Ensure resource provider is created.
  const size_t initial_op_count = Context2D()->Recorder()->TotalOpCount();

  while (Context2D()->Recorder()->TotalOpBytesUsed() <=
         BaseRenderingContext2D::kMaxRecordedOpBytes) {
    Context2D()->fillRect(0, 0, 1, 1);
    // Verify that auto-flush did not happen
    ASSERT_GT(Context2D()->Recorder()->TotalOpCount(), initial_op_count);
  }
  Context2D()->fillRect(0, 0, 1, 1);
  // Verify that auto-flush happened
  ASSERT_EQ(Context2D()->Recorder()->TotalOpCount(), initial_op_count);
}

TEST_P(CanvasRenderingContext2DTest, AutoFlushPinnedImages) {
  CreateContext();
  gfx::Size size(10, 10);
  CanvasElement().SetPreferred2DRasterMode(RasterModeHint::kPreferGPU);
  CanvasElement().SetSize(size);

  Context2D()->fillRect(0, 0, 1, 1);  // Ensure resource provider is created.
  Context2D()->SetMaxPinnedImageBytesForTesting(kMaxPinnedImageKB * 1024);

  constexpr unsigned int kImageSize = 10;
  constexpr unsigned int kBytesPerImage = 400;

  const size_t initial_op_count = Context2D()->Recorder()->TotalOpCount();

  // We repeat the test twice to verify that the state was properly
  // reset by the Flush.
  for (int repeat = 0; repeat < 2; ++repeat) {
    size_t expected_op_count = initial_op_count;
    for (size_t pinned_bytes = 0; pinned_bytes <= kMaxPinnedImageKB * 1024;
         pinned_bytes += kBytesPerImage) {
      FakeImageSource unique_image({.size = gfx::Size(kImageSize, kImageSize),
                                    .opacity = kOpaqueBitmap});
      NonThrowableExceptionState exception_state;
      Context2D()->drawImage(&unique_image, 0, 0, 1, 1, 0, 0, 1, 1,
                             exception_state);
      EXPECT_FALSE(exception_state.HadException());
      ++expected_op_count;
      ASSERT_EQ(Context2D()->Recorder()->TotalOpCount(), expected_op_count);
    }
    Context2D()->fillRect(0, 0, 1, 1);  // Trigger flush due to memory limit
    ASSERT_EQ(Context2D()->Recorder()->TotalOpCount(), initial_op_count);
  }
}

TEST_P(CanvasRenderingContext2DTest, OverdrawResetsPinnedImageBytes) {
  CreateContext();
  gfx::Size size(10, 10);
  CanvasElement().SetPreferred2DRasterMode(RasterModeHint::kPreferGPU);
  CanvasElement().SetSize(size);

  constexpr unsigned int kImageSize = 10;
  constexpr unsigned int kBytesPerImage = 400;

  FakeImageSource unique_image(
      {.size = gfx::Size(kImageSize, kImageSize), .opacity = kOpaqueBitmap});
  NonThrowableExceptionState exception_state;
  Context2D()->drawImage(&unique_image, 0, 0, 10, 10, 0, 0, 10, 10,
                         exception_state);
  size_t initial_op_count = Context2D()->Recorder()->TotalOpCount();
  ASSERT_EQ(Context2D()->Recorder()->ReleasableImageBytesUsed(),
            kBytesPerImage);

  Context2D()->clearRect(0, 0, 10, 10);  // Overdraw
  ASSERT_EQ(Context2D()->Recorder()->TotalOpCount(), initial_op_count);
  ASSERT_EQ(Context2D()->Recorder()->ReleasableImageBytesUsed(), 0u);
}

TEST_P(CanvasRenderingContext2DTest, AutoFlushSameImage) {
  CreateContext();
  gfx::Size size(10, 10);
  CanvasElement().SetPreferred2DRasterMode(RasterModeHint::kPreferGPU);
  CanvasElement().SetSize(size);

  Context2D()->fillRect(0, 0, 1, 1);  // Ensure resource provider is created.
  Context2D()->SetMaxPinnedImageBytesForTesting(kMaxPinnedImageKB * 1024);
  size_t expected_op_count = Context2D()->Recorder()->TotalOpCount();

  constexpr unsigned int kImageSize = 10;
  constexpr unsigned int kBytesPerImage = 400;

  FakeImageSource image(
      {.size = gfx::Size(kImageSize, kImageSize), .opacity = kOpaqueBitmap});

  for (size_t pinned_bytes = 0; pinned_bytes <= 2 * kMaxPinnedImageKB * 1024;
       pinned_bytes += kBytesPerImage) {
    NonThrowableExceptionState exception_state;
    Context2D()->drawImage(&image, 0, 0, 1, 1, 0, 0, 1, 1, exception_state);
    EXPECT_FALSE(exception_state.HadException());
    ++expected_op_count;
    ASSERT_EQ(Context2D()->Recorder()->TotalOpCount(), expected_op_count);
  }
}

TEST_P(CanvasRenderingContext2DTest, AutoFlushDelayedByLayer) {
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  CreateContext();
  gfx::Size size(10, 10);
  CanvasElement().SetPreferred2DRasterMode(RasterModeHint::kPreferGPU);
  CanvasElement().SetSize(size);
  NonThrowableExceptionState exception_state;
  Context2D()->beginLayer(ToScriptStateForMainWorld(GetDocument().GetFrame()),
                          BeginLayerOptions::Create(), exception_state);
  const size_t initial_op_count = Context2D()->Recorder()->TotalOpCount();
  while (Context2D()->Recorder()->TotalOpBytesUsed() <=
         BaseRenderingContext2D::kMaxRecordedOpBytes + 1024) {
    Context2D()->fillRect(0, 0, 1, 1);
    ASSERT_GT(Context2D()->Recorder()->TotalOpCount(), initial_op_count);
  }
  // Closing the layer means next op can trigger auto flush
  Context2D()->endLayer(exception_state);
  Context2D()->fillRect(0, 0, 1, 1);
  ASSERT_EQ(Context2D()->Recorder()->TotalOpCount(), initial_op_count);
}

TEST_P(CanvasRenderingContext2DTest,
       SoftwareCanvasIsCompositedIfMappableSharedImageIsUsed) {
  ScopedCanvasUtils scoped_canvas_utils;
  SetUseMappableSharedImagesForCanvas2DForTesting(true);

  // Ensure that support for BGRA overlays is present, as otherwise compositing
  // will not occur regardless.
  ScopedTestingPlatformSupport<GpuCompositingTestPlatform> platform;
  const_cast<gpu::Capabilities&>(SharedGpuContext::ContextProviderWrapper()
                                     ->ContextProvider()
                                     .GetCapabilities())
      .texture_format_bgra8888 = true;

  CreateContext();
  EXPECT_TRUE(Context2D()->InitializeBacking());

  // Draw to the canvas and verify that the canvas is composited.
  Context2D()->fillRect(0, 0, 1, 1);
  EXPECT_TRUE(Context2D()->IsComposited());
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kCPU);
}

TEST_P(CanvasRenderingContext2DTest,
       SoftwareCanvasIsNotCompositedIfMappableSharedImageIsNotUsed) {
  ScopedCanvasUtils scoped_canvas_utils;
  SetUseMappableSharedImagesForCanvas2DForTesting(false);

  CreateContext();
  EXPECT_TRUE(Context2D()->InitializeBacking());

  // Ensure that support for BGRA overlays is present, as otherwise compositing
  // will not occur regardless.
  ScopedTestingPlatformSupport<GpuCompositingTestPlatform> platform;
  const_cast<gpu::Capabilities&>(SharedGpuContext::ContextProviderWrapper()
                                     ->ContextProvider()
                                     .GetCapabilities())
      .texture_format_bgra8888 = true;

  // Draw to the canvas and verify that the canvas is not composited.
  Context2D()->fillRect(0, 0, 1, 1);
  EXPECT_FALSE(Context2D()->IsComposited());
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kCPU);
}

TEST_P(CanvasRenderingContext2DTest, TextRenderingTest) {
  CreateContext(kLowLatency);
  Context2D()->setFont("10px sans-serif");
  EXPECT_EQ(GetContext2DState().GetFontDescription().TextRendering(),
            TextRenderingMode::kAuto);
  // Update the textRendering to "geometricPrecision"
  std::optional<V8CanvasTextRendering> textRendering =
      V8CanvasTextRendering::Create("geometricPrecision");
  Context2D()->setTextRendering(textRendering.value());
  EXPECT_EQ(GetContext2DState().GetFontDescription().TextRendering(),
            TextRenderingMode::kGeometricPrecision);
  Context2D()->setFont("12px sans-serif");
  EXPECT_EQ(GetContext2DState().GetFontDescription().TextRendering(),
            TextRenderingMode::kGeometricPrecision);

  // Update the textRendering to "optimizeLegibility"
  textRendering = V8CanvasTextRendering::Create("optimizeLegibility");
  Context2D()->setTextRendering(textRendering.value());
  EXPECT_EQ(GetContext2DState().GetFontDescription().TextRendering(),
            TextRenderingMode::kOptimizeLegibility);
  Context2D()->setFont("12px sans-serif");
  EXPECT_EQ(GetContext2DState().GetFontDescription().TextRendering(),
            TextRenderingMode::kOptimizeLegibility);

  // Update the textRendering to "optimizeSpeed"
  textRendering = V8CanvasTextRendering::Create("optimizeSpeed");
  Context2D()->setTextRendering(textRendering.value());
  EXPECT_EQ(GetContext2DState().GetFontDescription().TextRendering(),
            TextRenderingMode::kOptimizeSpeed);
  Context2D()->setFont("12px sans-serif");
  EXPECT_EQ(GetContext2DState().GetFontDescription().TextRendering(),
            TextRenderingMode::kOptimizeSpeed);
}

TEST_P(CanvasRenderingContext2DTestAccelerated, GetImage) {
  CreateContext();

  ASSERT_TRUE(Context2D()->InitializeBacking());
  ASSERT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);

  // Verify that CanvasRenderingContext2D::GetImage() creates an accelerated
  // image given that the underlying CanvasResourceProvider does so.
  EXPECT_TRUE(
      Context2D()->GetImage()->PaintImageForCurrentFrame().IsTextureBacked());

  // The GetImage() call should have preserved the rasterization mode as well as
  // the validity of the resource.
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
  EXPECT_TRUE(Context2D()->IsBackingValid());
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       ReleaseLostTransferableResource) {
  CreateContext();

  ASSERT_TRUE(Context2D()->InitializeBacking());

  // Invoking PrepareTransferableResource() has a precondition that a CC layer
  // is present.
  ASSERT_TRUE(CanvasElement().GetOrCreateCcLayerForCanvas2DIfNeeded());

  Context2D()->fillRect(3, 3, 1, 1);

  // Prepare a TransferableResource, then report the resource as lost.
  // This test passes by not crashing and not triggering assertions.
  viz::TransferableResource resource;
  viz::ReleaseCallback release_callback;
  ASSERT_TRUE(CanvasElement().PrepareTransferableResource(&resource,
                                                          &release_callback));
  bool lost_resource = true;
  std::move(release_callback).Run(gpu::SyncToken(), lost_resource);
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       NoRegenerationOfTransferableResourceWhenAlreadyInCcLayer) {
  CreateContext();

  ASSERT_TRUE(Context2D()->InitializeBacking());

  // Invoking PrepareTransferableResource() has a precondition that a CC layer
  // is present.
  ASSERT_TRUE(CanvasElement().GetOrCreateCcLayerForCanvas2DIfNeeded());

  Context2D()->fillRect(3, 3, 1, 1);

  viz::TransferableResource resource;
  viz::ReleaseCallback release_callback;
  ASSERT_TRUE(CanvasElement().PrepareTransferableResource(&resource,
                                                          &release_callback));

  // Put the resource in the Cc layer and then make a second call to prepare a
  // TransferableResource without modifying the canvas in between. This new call
  // should not generate a new TransferableResource as the canvas' resource is
  // already present in the CC layer.
  CanvasElement().GetCanvas2DCcLayerForTesting()->SetTransferableResource(
      resource, std::move(release_callback));
  viz::ReleaseCallback release_callback2;
  EXPECT_FALSE(CanvasElement().PrepareTransferableResource(&resource,
                                                           &release_callback2));
  EXPECT_FALSE(release_callback2);
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       ContextLostAndRestoredEventsAreEmittedAfterGPUContextLost) {
  CreateContext();
  Context2D()->InitializeBacking();
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
  EXPECT_TRUE(Context2D()->HasBacking());
  EXPECT_TRUE(Context2D()->IsBackingValid());

  // Lose the GPU context.
  EventWatcher lost_event(CanvasElement(), kContextlost);
  LoseContext();
  EXPECT_TRUE(Context2D()->IsContextLost());
  EXPECT_FALSE(Context2D()->HasBacking());
  lost_event.Wait();

  // Wait for context to be restored.
  {
    EventWatcher restored_event(CanvasElement(), kContextrestored);
    task_environment_.FastForwardBy(
        BaseRenderingContext2D::kTryRestoreContextInterval);
    EXPECT_TRUE(restored_event.WasInvoked());
    EXPECT_FALSE(Context2D()->IsContextLost());
    EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
    EXPECT_TRUE(Context2D()->HasBacking());
    EXPECT_TRUE(Context2D()->IsBackingValid());
  }
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       ContextRestorationAbortsAfterRetry) {
  // Configure context provider to stay lost after context losses.
  CreateContextProvider(SetIsContextLost::kNotModifyValue);

  CreateContext();
  Context2D()->InitializeBacking();
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
  EXPECT_TRUE(Context2D()->HasBacking());
  EXPECT_TRUE(Context2D()->IsBackingValid());

  EventWatcher lost_event(CanvasElement(), event_type_names::kContextlost);
  LoseContext();
  EXPECT_TRUE(Context2D()->IsContextLost());
  EXPECT_FALSE(Context2D()->HasBacking());
  lost_event.Wait();

  // Context restoration will fail, wait for the context to give up.
  {
    base::RunLoop run_loop;
    Context2D()->SetRestoreFailedCallbackForTesting(run_loop.QuitClosure());
    task_environment_.FastForwardBy(
        (BaseRenderingContext2D::kMaxTryRestoreContextAttempts + 1) *
        BaseRenderingContext2D::kTryRestoreContextInterval);
    run_loop.Run();
    EXPECT_TRUE(Context2D()->IsContextLost());
    EXPECT_FALSE(Context2D()->HasBacking());
  }
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       GetResourceProviderAfterContextLoss) {
  CreateContext();

  EXPECT_TRUE(Context2D()->InitializeBacking());

  test_context_provider_->GetTestRasterInterface()->set_context_lost(true);
  EXPECT_FALSE(Context2D()->InitializeBacking());
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       PrepareTransferableResourceAfterContextLoss) {
  CreateContext();

  ASSERT_TRUE(Context2D()->InitializeBacking());

  // Invoking PrepareTransferableResource() has a precondition that a CC layer
  // is present.
  ASSERT_TRUE(CanvasElement().GetOrCreateCcLayerForCanvas2DIfNeeded());

  EXPECT_TRUE(CanvasElement().GetRasterModeForCanvas2D() == RasterMode::kGPU);

  viz::TransferableResource resource;
  viz::ReleaseCallback release_callback;
  EXPECT_TRUE(CanvasElement().PrepareTransferableResource(&resource,
                                                          &release_callback));

  // When the context is lost we are not sure if we should still be producing
  // GL frames for the compositor or not, so fail to generate frames.
  test_context_provider_->GetTestRasterInterface()->set_context_lost(true);
  EXPECT_FALSE(CanvasElement().PrepareTransferableResource(&resource,
                                                           &release_callback));
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       ReleaseLostTransferableResourceWithLostContext) {
  CreateContext();

  ASSERT_TRUE(Context2D()->InitializeBacking());

  // Invoking PrepareTransferableResource() has a precondition that a CC layer
  // is present.
  ASSERT_TRUE(CanvasElement().GetOrCreateCcLayerForCanvas2DIfNeeded());

  EXPECT_TRUE(CanvasElement().GetRasterModeForCanvas2D() == RasterMode::kGPU);

  viz::TransferableResource resource;
  viz::ReleaseCallback release_callback;
  EXPECT_TRUE(CanvasElement().PrepareTransferableResource(&resource,
                                                          &release_callback));

  test_context_provider_->GetTestRasterInterface()->set_context_lost(true);

  // Get a new context provider so that the WeakPtr to the old one is null.
  // This verifies that ReleaseFrameResources() handles null
  // context_provider_wrapper properly.
  SharedGpuContext::ContextProviderWrapper();
  std::move(release_callback).Run(gpu::SyncToken(), /*lost_resource=*/true);
  SharedGpuContext::Reset();
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       FallbackToSoftwareIfContextLost) {
  // Configure context provider to stay lost after context losses.
  CreateContextProvider(SetIsContextLost::kNotModifyValue);

  CreateContext();

  test_context_provider_->GetTestRasterInterface()->set_context_lost(true);

  ASSERT_TRUE(Context2D()->InitializeBacking());

  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kCPU);
  EXPECT_TRUE(Context2D()->IsBackingValid());
}

TEST_P(CanvasRenderingContext2DTestAccelerated, GetImageAfterContextLoss) {
  CreateContext();

  // For CanvasRenderingContextHost to check for the GPU context being
  // lost as part of checking resource validity, it is necessary to have both
  // accelerated raster/compositing and a CC layer.
  ASSERT_TRUE(SetUpFullAccelerationAndCcLayer(CanvasElement(), Context2D()));

  EXPECT_TRUE(Context2D()->IsBackingValid());
  EXPECT_TRUE(Context2D()->GetImage());

  test_context_provider_->GetTestRasterInterface()->set_context_lost(true);

  EXPECT_FALSE(Context2D()->GetImage());
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       PrepareMailboxWhenContextIsLostWithFailedRestore) {
  CreateContext();

  // For CanvasRenderingContextHost to check for the GPU context being
  // lost as part of checking resource validity, it is necessary to have both
  // accelerated raster/compositing and a CC layer.
  ASSERT_TRUE(SetUpFullAccelerationAndCcLayer(CanvasElement(), Context2D()));

  // The resource should start off valid.
  EXPECT_TRUE(Context2D()->IsBackingValid());

  viz::TransferableResource resource;
  viz::ReleaseCallback release_callback;
  EXPECT_TRUE(CanvasElement().PrepareTransferableResource(&resource,
                                                          &release_callback));

  // Losing the context should result in the resource becoming invalid and the
  // host being unable to produce a TransferableResource from it.
  test_context_provider_->GetTestRasterInterface()->set_context_lost(true);
  EXPECT_FALSE(Context2D()->IsBackingValid());
  EXPECT_FALSE(CanvasElement().PrepareTransferableResource(&resource,
                                                           &release_callback));

  // Restoration of the context should fail because
  // Platform::createSharedOffscreenGraphicsContext3DProvider() is stubbed in
  // unit tests. This simulates what would happen when attempting to restore
  // while the GPU process is down.
  Context2D()->TryRestoreContextEvent(/*timer=*/nullptr);
  EXPECT_FALSE(Context2D()->IsBackingValid());
  EXPECT_FALSE(CanvasElement().PrepareTransferableResource(&resource,
                                                           &release_callback));
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       RemainAcceleratedAfterGetImageDataWithWillNotReadFrequently) {
  base::test::ScopedFeatureList feature_list_;
  CreateContext(
      kNormalLatency,
      CanvasContextCreationAttributesCore::WillReadFrequently::kFalse);
  gfx::Size size(10, 10);
  CanvasElement().SetPreferred2DRasterMode(RasterModeHint::kPreferGPU);
  CanvasElement().SetSize(size);

  DrawSomething();
  NonThrowableExceptionState exception_state;
  ImageDataSettings* settings = ImageDataSettings::Create();
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
  Context2D()->getImageData(0, 0, 1, 1, settings, exception_state);
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       GetImageDataDoesntEndHibernation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  CreateContext();
  Context2D()->InitializeBacking();

  auto& handler = CHECK_DEREF(GetHibernationHandler());
  ASSERT_FALSE(handler.IsHibernating());

  GetDocument().GetPage()->SetVisibilityState(
      mojom::blink::PageVisibilityState::kHidden,
      /*is_initial_state=*/false);

  WaitForHibernation();
  ASSERT_TRUE(handler.IsHibernating());

  NonThrowableExceptionState exception_state;
  Context2D()->getImageData(0, 0, 1, 1, exception_state);

  EXPECT_TRUE(handler.IsHibernating());
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       AllocatedBufferSizeDuringHibernation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  CreateContext();
  Context2D()->InitializeBacking();

  auto& handler = CHECK_DEREF(GetHibernationHandler());
  ASSERT_FALSE(handler.IsHibernating());
  base::ByteSize active_size = Context2D()->AllocatedBufferSize();
  EXPECT_GT(active_size, base::ByteSize(0));

  GetDocument().GetPage()->SetVisibilityState(
      mojom::blink::PageVisibilityState::kHidden,
      /*is_initial_state=*/false);

  WaitForHibernation();
  ASSERT_TRUE(handler.IsHibernating());

  EXPECT_EQ(Context2D()->AllocatedBufferSize(),
            base::ByteSize(handler.memory_size()));
  EXPECT_GT(Context2D()->AllocatedBufferSize(), base::ByteSize(0));
}

// https://crbug.com/708445: When the canvas hibernates or wakes up from
// hibernation, the compositing reasons for the canvas element may change. In
// these cases, the element should request a compositing update.
TEST_P(CanvasRenderingContext2DTestAccelerated,
       ElementRequestsCompositingUpdateOnHibernateAndWakeUp) {
  CreateContext();
  gfx::Size size(300, 300);
  CanvasElement().SetPreferred2DRasterMode(RasterModeHint::kPreferGPU);
  CanvasElement().SetSize(size);

  // Trigger resource provider creation.
  Context2D()->fillRect(3, 3, 1, 1);
  EXPECT_TRUE(Context2D()->HasBacking());
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);

  auto* box = CanvasElement().GetLayoutBoxModelObject();
  EXPECT_TRUE(box);
  PaintLayer* painting_layer = box->PaintingLayer();
  EXPECT_TRUE(painting_layer);
  UpdateAllLifecyclePhasesForTest();

  // Hide element to trigger hibernation (if enabled).
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);

  // The above fillRect() call caused the CanvasPerformanceMonitor to start
  // observing tasks. Reset this task observation before running pending tasks
  // to avoid a CHECK that goes off in its WillProcessTask() method due to its
  // not being expected to be called at this point in the flow.
  CanvasRenderingContext::GetCanvasPerformanceMonitor().ResetForTesting();

  WaitForHibernation();
  // If enabled, hibernation should cause repaint of the painting layer.
  EXPECT_FALSE(box->NeedsPaintPropertyUpdate());
  EXPECT_EQ(features::IsCanvas2DHibernationEnabled(),
            painting_layer->SelfNeedsRepaint());
  EXPECT_EQ(features::IsCanvas2DHibernationEnabled(),
            !Context2D()->HasBacking());

  // The page is hidden so it doesn't make sense to paint, and doing so will
  // DCHECK. Update all other lifecycle phases.
  GetDocument().View()->UpdateAllLifecyclePhasesExceptPaint(
      DocumentUpdateReason::kTest);

  // Wake up again, which should request repaint of the painting layer.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kVisible);
  EXPECT_FALSE(box->NeedsPaintPropertyUpdate());
  EXPECT_EQ(features::IsCanvas2DHibernationEnabled(),
            painting_layer->SelfNeedsRepaint());
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       ClearFramePreservedAcrossHibernation) {
  base::test::ScopedFeatureList enable_hibernation{
      features::kCanvas2DHibernation};
  CreateContext();
  CanvasElement().SetPreferred2DRasterMode(RasterModeHint::kPreferGPU);
  CanvasElement().SetSize(gfx::Size(300, 300));

  // A new context starts with clear_frame() == true.
  EXPECT_TRUE(Context2D()->clear_frame());

  // Draw something and flush it.
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->FlushCanvas(FlushReason::kOther);
  EXPECT_FALSE(Context2D()->clear_frame());

  // Hide element to trigger hibernation.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);
  CanvasRenderingContext::GetCanvasPerformanceMonitor().ResetForTesting();
  WaitForHibernation();

  auto& handler = CHECK_DEREF(GetHibernationHandler());
  EXPECT_TRUE(handler.IsHibernating());
  EXPECT_FALSE(Context2D()->clear_frame());

  // Wake up again.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kVisible);
  EXPECT_FALSE(handler.IsHibernating());

  // After waking up, clear_frame() must remain false because the backbuffer
  // was restored from the pre-hibernation image.
  EXPECT_FALSE(Context2D()->clear_frame());

  // Explicit clear resets clear_frame() to true.
  Context2D()->clearRect(0, 0, 300, 300);
  EXPECT_TRUE(Context2D()->clear_frame());
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       ClearFrameSetOnResetDuringHibernation) {
  base::test::ScopedFeatureList enable_hibernation{
      features::kCanvas2DHibernation};
  CreateContext();
  CanvasElement().SetPreferred2DRasterMode(RasterModeHint::kPreferGPU);
  CanvasElement().SetSize(gfx::Size(300, 300));

  // Draw something and flush it so clear_frame() is false.
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->FlushCanvas(FlushReason::kOther);
  EXPECT_FALSE(Context2D()->clear_frame());

  // Hide element to trigger hibernation.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);
  CanvasRenderingContext::GetCanvasPerformanceMonitor().ResetForTesting();
  WaitForHibernation();

  auto& handler = CHECK_DEREF(GetHibernationHandler());
  EXPECT_TRUE(handler.IsHibernating());
  EXPECT_FALSE(Context2D()->clear_frame());

  // Resizing the canvas resets the context and clears the frame.
  CanvasElement().SetSize(gfx::Size(400, 400));
  EXPECT_FALSE(handler.IsHibernating());

  // After reset, clear_frame() must be true.
  EXPECT_TRUE(Context2D()->clear_frame());
}

TEST_P(CanvasRenderingContext2DTestAccelerated, NoHibernationForSmallCanvas) {
  base::test::ScopedFeatureList enable_hibernation{
      features::kCanvas2DHibernation};
  CreateContext();
  canvas_element_->SetSize(gfx::Size(64, 64));
  Context2D()->InitializeBacking();
  ASSERT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
  auto& handler = CHECK_DEREF(GetHibernationHandler());

  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(
        features::kCanvas2DHibernationNoSmallCanvas);
    SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);
    WaitForHibernation();
    EXPECT_TRUE(handler.IsHibernating());
  }

  SetDocumentVisibility(GetDocument(), PageVisibilityState::kVisible);
  EXPECT_FALSE(handler.IsHibernating());

  {
    base::test::ScopedFeatureList scoped_feature_list{
        features::kCanvas2DHibernationNoSmallCanvas};
    SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);
    WaitForHibernation();
    EXPECT_FALSE(handler.IsHibernating());
  }
}

TEST_P(CanvasRenderingContext2DTestAccelerated, AlwaysHibernateLargeCanvas) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {features::kCanvas2DHibernation,
       features::kCanvas2DHibernationNoSmallCanvas},
      {});
  CreateContext();
  canvas_element_->SetSize(gfx::Size(200, 200));
  Context2D()->InitializeBacking();
  ASSERT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
  auto& handler = CHECK_DEREF(GetHibernationHandler());

  SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);
  WaitForHibernation();
  EXPECT_TRUE(handler.IsHibernating());
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       PageComingToForegroundEndsHibernation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  CreateContext();
  Context2D()->InitializeBacking();
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);

  auto& handler = CHECK_DEREF(GetHibernationHandler());
  EXPECT_FALSE(handler.IsHibernating());

  // Verify that going to the background triggers hibernation asynchronously.
  {
    base::HistogramTester histogram_tester;
    SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);

    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::kHibernationScheduled, 1);
    EXPECT_FALSE(handler.IsHibernating());
  }

  WaitForHibernation();

  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kCPU);
  EXPECT_TRUE(handler.IsHibernating());
  EXPECT_FALSE(Context2D()->IsBackingValid());

  // Verify that coming to the foreground ends hibernation synchronously.
  {
    base::HistogramTester histogram_tester;
    SetDocumentVisibility(GetDocument(), PageVisibilityState::kVisible);

    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::kHibernationEndedNormally,
        1);
    EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
    EXPECT_FALSE(handler.IsHibernating());
    EXPECT_TRUE(Context2D()->IsBackingValid());
  }
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       ResourcesAreDiscardedAggressivelyOnlyDuringHibernation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});
  CreateContext();
  Context2D()->InitializeBacking();
  CanvasHibernationHandler* handler = GetHibernationHandler();
  viz::TestContextSupport* context_support = test_context_provider_->support();

  EXPECT_FALSE(handler->IsHibernating());
  EXPECT_FALSE(context_support->GetAggressivelyFreeResources());

  // Hide the page, queuing hibernation in an idle task.
  // Resource should start being aggressively freed immediately.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);
  EXPECT_TRUE(context_support->GetAggressivelyFreeResources());
  EXPECT_FALSE(handler->IsHibernating());

  WaitForHibernation();
  EXPECT_TRUE(context_support->GetAggressivelyFreeResources());
  EXPECT_TRUE(handler->IsHibernating());

  // Show the page, resources should no longer be freed aggressively.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kVisible);
  EXPECT_FALSE(handler->IsHibernating());
  EXPECT_FALSE(context_support->GetAggressivelyFreeResources());
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       AggressiveResourceDiscardingCanBeStoppedEvenWhenContextIsLost) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});
  CreateContext();
  Context2D()->InitializeBacking();
  CanvasHibernationHandler* handler = GetHibernationHandler();
  viz::TestContextSupport* context_support = test_context_provider_->support();

  EXPECT_FALSE(handler->IsHibernating());
  EXPECT_FALSE(context_support->GetAggressivelyFreeResources());

  // Hide the page, queuing hibernation in an idle task.
  // Resource should start being aggressively freed immediately.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);
  EXPECT_TRUE(context_support->GetAggressivelyFreeResources());
  EXPECT_FALSE(handler->IsHibernating());

  // Simulate GPU context loss while the canvas is hibernated.
  EventWatcher restored_event(CanvasElement(), kContextrestored);
  EXPECT_FALSE(Context2D()->IsContextLost());
  LoseContext();
  EXPECT_TRUE(Context2D()->IsContextLost());
  EXPECT_FALSE(Context2D()->HasBacking());

  WaitForHibernation();
  EXPECT_TRUE(context_support->GetAggressivelyFreeResources());
  EXPECT_FALSE(handler->IsHibernating());

  // Show the page, resources should no longer be freed aggressively.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kVisible);
  EXPECT_FALSE(handler->IsHibernating());
  EXPECT_FALSE(context_support->GetAggressivelyFreeResources());

  // Wait for context to be restored.
  task_environment_.FastForwardBy(
      BaseRenderingContext2D::kTryRestoreContextInterval);
  restored_event.Wait();
  EXPECT_FALSE(Context2D()->IsContextLost());
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
  EXPECT_TRUE(Context2D()->HasBacking());
  EXPECT_TRUE(Context2D()->IsBackingValid());
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       HibernationPostForegroundBackgroundToggleOccursNormally) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  CreateContext();
  Context2D()->InitializeBacking();
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);

  auto& handler = CHECK_DEREF(GetHibernationHandler());
  EXPECT_FALSE(handler.IsHibernating());

  // Verify that going to the background triggers hibernation asynchronously.
  {
    base::HistogramTester histogram_tester;
    SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);

    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::kHibernationScheduled, 1);
    EXPECT_FALSE(handler.IsHibernating());
  }

  // Toggle visibility to foreground before the task that enters hibernation
  // gets a chance to run.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kVisible);

  // Go back to background. A new hibernation task is scheduled.
  {
    base::HistogramTester histogram_tester;
    SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);

    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::kHibernationScheduled, 1);
    EXPECT_FALSE(handler.IsHibernating());
  }

  {
    base::HistogramTester histogram_tester;

    WaitForHibernation();
    // The first hibernation task returned due to epoch mismatch.
    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::
            kHibernationAbortedDueToEpochMismatch,
        1);
  }

  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kCPU);
  EXPECT_TRUE(handler.IsHibernating());
  EXPECT_FALSE(Context2D()->IsBackingValid());

  // Verify that coming to the foreground ends hibernation synchronously.
  {
    base::HistogramTester histogram_tester;
    SetDocumentVisibility(GetDocument(), PageVisibilityState::kVisible);

    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::kHibernationEndedNormally,
        1);
    EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
    EXPECT_FALSE(handler.IsHibernating());
    EXPECT_TRUE(Context2D()->IsBackingValid());
  }
}

TEST_P(CanvasRenderingContext2DTestAccelerated, TeardownEndsHibernation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  CreateContext();
  Context2D()->InitializeBacking();
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);

  auto& handler = CHECK_DEREF(GetHibernationHandler());
  EXPECT_FALSE(handler.IsHibernating());

  // Verify that going to the background triggers hibernation asynchronously.
  {
    base::HistogramTester histogram_tester;
    SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);

    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::kHibernationScheduled, 1);
    EXPECT_FALSE(handler.IsHibernating());
  }

  WaitForHibernation();

  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kCPU);
  EXPECT_TRUE(handler.IsHibernating());
  EXPECT_FALSE(Context2D()->IsBackingValid());

  // Verify that tearing down the page ends hibernation synchronously.
  {
    base::HistogramTester histogram_tester;
    TearDownPage();
    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::
            kHibernationEndedWithTeardown,
        1);
  }
}

// Tests that tearing down the page causes a pending hibernation to be aborted
// because the page teardown causes the resource provider to be discarded.
TEST_P(CanvasRenderingContext2DTestAccelerated,
       TeardownWhileHibernationIsPendingAbortsHibernationDueToSurfaceLoss) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  CreateContext();
  Context2D()->InitializeBacking();
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);

  auto& handler = CHECK_DEREF(GetHibernationHandler());
  EXPECT_FALSE(handler.IsHibernating());

  // Verify that going to the background triggers hibernation asynchronously.
  {
    base::HistogramTester histogram_tester;
    SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);

    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::kHibernationScheduled, 1);
    EXPECT_FALSE(handler.IsHibernating());
  }

  // Tear down the page while hibernation is pending.
  TearDownPage();

  // Verify that running the hibernation task aborts hibernation (and doesn't
  // crash by calling into the destroyed state).
  {
    base::HistogramTester histogram_tester;

    WaitForHibernation();

    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::
            kHibernationAbortedBecauseNoSurface,
        1);
  }
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       DisablingAccelerationWhileHibernationIsPendingAbortsHibernation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  CreateContext();
  Context2D()->InitializeBacking();
  ASSERT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);

  ASSERT_FALSE(Context2D()->IsHibernating());

  // Verify that going to the background triggers hibernation asynchronously.
  {
    base::HistogramTester histogram_tester;
    SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);

    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::kHibernationScheduled, 1);
    ASSERT_FALSE(Context2D()->IsHibernating());
  }

  Context2D()->DisableAcceleration();
  ASSERT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kCPU);

  // Verify that running the hibernation task aborts hibernation due to the
  // switch to software rendering.
  {
    base::HistogramTester histogram_tester;

    WaitForHibernation();

    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::
            kHibernationAbortedDueToSwitchToUnacceleratedRendering,
        1);
    EXPECT_FALSE(Context2D()->IsHibernating());
  }
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       DisablingAccelerationWhileHibernatingLogsAnHistogram) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  CreateContext();
  Context2D()->InitializeBacking();
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
  auto& handler = CHECK_DEREF(GetHibernationHandler());

  // Hide the page and run hibernation task.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);
  WaitForHibernation();
  EXPECT_TRUE(handler.IsHibernating());

  // Disable acceleration on this canvas and a large number of other canvases,
  // to permanently disable acceleration on this document.
  Context2D()->DisableAcceleration();
  CreateAlotOfCanvasesWithAccelerationExplicitlyDisabled();

  // Waking up after acceleration was disabled logs an UMA histogram.
  {
    base::HistogramTester histogram_tester;
    SetDocumentVisibility(GetDocument(), PageVisibilityState::kVisible);
    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::
            kHibernationEndedWithFallbackToSW,
        1);
    EXPECT_TRUE(Context2D()->IsBackingValid());
    EXPECT_FALSE(handler.IsHibernating());
    EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kCPU);
  }
}

TEST_P(
    CanvasRenderingContext2DTestAccelerated,
    DisablingThenReenablingAccelerationWhileHibernationIsPendingDoesntAbortHibernation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  CreateContext();
  Context2D()->InitializeBacking();
  ASSERT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
  ASSERT_FALSE(Context2D()->IsHibernating());

  // Verify that going to the background triggers hibernation asynchronously.
  {
    base::HistogramTester histogram_tester;
    SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);

    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::kHibernationScheduled, 1);
    ASSERT_FALSE(Context2D()->IsHibernating());
  }

  Context2D()->DisableAcceleration();
  ASSERT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kCPU);
  Context2D()->EnableAccelerationIfPossible();
  ASSERT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);

  WaitForHibernation();
  EXPECT_TRUE(Context2D()->IsHibernating());
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       ForegroundingWhileHibernationIsPendingAbortsHibernation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  CreateContext();
  Context2D()->InitializeBacking();
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);

  auto& handler = CHECK_DEREF(GetHibernationHandler());
  EXPECT_FALSE(handler.IsHibernating());

  // Verify that going to the background triggers hibernation asynchronously.
  {
    base::HistogramTester histogram_tester;
    SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);

    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::kHibernationScheduled, 1);
    EXPECT_FALSE(handler.IsHibernating());
  }

  // Foreground the page while hibernation is pending.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kVisible);

  // Verify that running the hibernation task aborts hibernation due to the
  // page having been foregrounded.
  {
    base::HistogramTester histogram_tester;

    WaitForHibernation();

    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::
            kHibernationAbortedDueToVisibilityChange,
        1);
    EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
    EXPECT_FALSE(handler.IsHibernating());
    EXPECT_TRUE(Context2D()->IsBackingValid());
  }
}

TEST_P(CanvasRenderingContext2DTestAccelerated, ContextLossAbortsHibernation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  CreateContext();

  // For CanvasRenderingContextHost to check for the GPU context being
  // lost as part of checking resource validity, it is necessary to have both
  // accelerated raster/compositing and a CC layer.
  ASSERT_TRUE(SetUpFullAccelerationAndCcLayer(CanvasElement(), Context2D()));

  EXPECT_TRUE(Context2D()->IsBackingValid());

  auto& handler = CHECK_DEREF(GetHibernationHandler());
  EXPECT_FALSE(handler.IsHibernating());

  // Simulate GPU context loss.
  test_context_provider_->GetTestRasterInterface()->set_context_lost(true);

  // Verify that going to the background triggers hibernation asynchronously.
  {
    base::HistogramTester histogram_tester;
    SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);

    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::kHibernationScheduled, 1);
    EXPECT_FALSE(handler.IsHibernating());
  }

  // Verify that running the hibernation task aborts hibernation due to the
  // GPU context having been lost.
  {
    base::HistogramTester histogram_tester;

    WaitForHibernation();

    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::
            kHibernationAbortedDueGpuContextLoss,
        1);
    EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
    EXPECT_FALSE(handler.IsHibernating());
    EXPECT_FALSE(Context2D()->IsBackingValid());
  }
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       CanvasCanDehibernateIfGpuContextIsLostAndRestored) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  CreateContext();
  Context2D()->InitializeBacking();
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
  auto& handler = CHECK_DEREF(GetHibernationHandler());

  // Hide the page and run hibernation task.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);
  WaitForHibernation();
  EXPECT_TRUE(handler.IsHibernating());

  // Lose GPU context. Because the canvas is hibernating, it has no GPU
  // resources and is therefore not impacted by the context loss.
  LoseContext();
  EXPECT_FALSE(Context2D()->IsContextLost());
  EXPECT_TRUE(handler.IsHibernating());

  // The GPU context is automatically restored and the canvas can correctly
  // de-hibernate.
  {
    base::HistogramTester histogram_tester;
    SetDocumentVisibility(GetDocument(), PageVisibilityState::kVisible);
    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::kHibernationEndedNormally,
        1);
  }

  EXPECT_FALSE(Context2D()->IsContextLost());
  EXPECT_FALSE(handler.IsHibernating());
  EXPECT_TRUE(Context2D()->IsBackingValid());
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       MakingPageVisibleDowngradesHibernatedCanvasToCpuIfContextIsLost) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  // Configure context provider to stay lost after context losses.
  CreateContextProvider(SetIsContextLost::kNotModifyValue);

  CreateContext();
  Context2D()->InitializeBacking();
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
  auto& handler = CHECK_DEREF(GetHibernationHandler());

  // Hide the page and run hibernation task.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);
  WaitForHibernation();
  EXPECT_TRUE(handler.IsHibernating());

  // Lose GPU context. Because the canvas is hibernating, it has no GPU
  // resources and is therefore not impacted by the context loss.
  LoseContext();
  EXPECT_FALSE(Context2D()->IsContextLost());
  EXPECT_TRUE(handler.IsHibernating());

  // Since the GPU context is still lost, waking from hibernation will cause the
  // canvas to downgrade to CPU.
  {
    base::HistogramTester histogram_tester;
    SetDocumentVisibility(GetDocument(), PageVisibilityState::kVisible);
    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::
            kHibernationEndedWithFallbackToSW,
        1);
  }

  EXPECT_FALSE(handler.IsHibernating());
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kCPU);
  // Detection of GPU context losses isn't currently supported while hibernated.
  EXPECT_FALSE(Context2D()->IsContextLost());
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       BackgroundRenderingDowngradesHibernatedCanvasToCpuIfContextIsLost) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  // Configure context provider to stay lost after context losses.
  CreateContextProvider(SetIsContextLost::kNotModifyValue);

  CreateContext();
  Context2D()->InitializeBacking();
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
  auto& handler = CHECK_DEREF(GetHibernationHandler());

  // Hide the page and run hibernation task.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);
  WaitForHibernation();
  EXPECT_TRUE(handler.IsHibernating());

  // Lose GPU context. Because the canvas is hibernating, it has no GPU
  // resources and is therefore not impacted by the context loss.
  LoseContext();
  EXPECT_FALSE(Context2D()->IsContextLost());
  EXPECT_TRUE(handler.IsHibernating());

  // Since the GPU context is still lost, background rendering will wake up the
  // canvas in CPU mode.
  {
    base::HistogramTester histogram_tester;
    RunInTask(base::BindLambdaForTesting(
        [this] { Context2D()->fillRect(0, 0, 10, 10); }));
    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::
            kHibernationEndedWithSwitchToBackgroundRendering,
        1);
  }

  EXPECT_FALSE(handler.IsHibernating());
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kCPU);
  // Detection of GPU context losses isn't currently supported while hibernated.
  EXPECT_FALSE(Context2D()->IsContextLost());
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       ResetDowngradesHibernatedCanvasToCpuIfContextIsLost) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  // Configure context provider to stay lost after context losses.
  CreateContextProvider(SetIsContextLost::kNotModifyValue);

  CreateContext();
  Context2D()->InitializeBacking();
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
  auto& handler = CHECK_DEREF(GetHibernationHandler());

  // Hide the page and run hibernation task.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);
  WaitForHibernation();
  EXPECT_TRUE(handler.IsHibernating());

  // Lose GPU context. Because the canvas is hibernating, it has no GPU
  // resources and is therefore not impacted by the context loss.
  LoseContext();
  EXPECT_FALSE(Context2D()->IsContextLost());

  // Since the GPU context is still lost, resetting the canvas will end
  // hibernation in CPU mode.
  {
    base::HistogramTester histogram_tester;
    RunInTask(base::BindLambdaForTesting(
        [this] { CanvasElement().SetSize(gfx::Size(10, 10)); }));
    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::kHibernationEndedOnReset,
        1);
  }

  EXPECT_FALSE(handler.IsHibernating());
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kCPU);
  // Detection of GPU context losses isn't currently supported while hibernated.
  EXPECT_FALSE(Context2D()->IsContextLost());
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       BackgroundRenderingEndsHibernation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  CreateContext();
  Context2D()->InitializeBacking();
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
  auto& handler = CHECK_DEREF(GetHibernationHandler());

  // Hide the page and run hibernation task.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);
  WaitForHibernation();
  EXPECT_TRUE(handler.IsHibernating());
  EXPECT_FALSE(Context2D()->IsBackingValid());

  // Recreate a backing to simulate background rendering.
  {
    base::HistogramTester histogram_tester;
    Context2D()->InitializeBacking();
    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::
            kHibernationEndedWithSwitchToBackgroundRendering,
        1);
    EXPECT_FALSE(handler.IsHibernating());
    EXPECT_TRUE(Context2D()->IsBackingValid());
  }
}

TEST_P(CanvasRenderingContext2DTestAccelerated, ResizeEndsHibernation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  CreateContext();
  Context2D()->InitializeBacking();
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
  auto& handler = CHECK_DEREF(GetHibernationHandler());

  // Hide the page and run hibernation task.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);
  WaitForHibernation();
  EXPECT_TRUE(handler.IsHibernating());

  // Resize the canvas, resetting it and ending hibernation.
  {
    base::HistogramTester histogram_tester;
    RunInTask(base::BindLambdaForTesting(
        [this] { CanvasElement().SetSize(gfx::Size(10, 10)); }));
    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::kHibernationEndedOnReset,
        1);
    EXPECT_FALSE(handler.IsHibernating());
  }
}

TEST_P(CanvasRenderingContext2DTestAccelerated, ResetEndsHibernation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  CreateContext();
  Context2D()->InitializeBacking();
  const MemoryManagedPaintRecorder* initial_recorder = Context2D()->Recorder();
  ASSERT_NE(initial_recorder, nullptr);
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
  auto& handler = CHECK_DEREF(GetHibernationHandler());

  // Hide the page and run hibernation task.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);
  WaitForHibernation();
  EXPECT_TRUE(handler.IsHibernating());
  EXPECT_EQ(Context2D()->Recorder(), initial_recorder);

  // Reset the canvas, ending hibernation.
  {
    base::HistogramTester histogram_tester;
    RunInTask(base::BindLambdaForTesting([this] { Context2D()->reset(); }));
    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::kHibernationEndedOnReset,
        1);
    EXPECT_FALSE(handler.IsHibernating());
    EXPECT_EQ(Context2D()->Recorder(), initial_recorder);
  }
}

TEST_P(CanvasRenderingContext2DTestAccelerated, ResizeAbortsHibernation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  CreateContext();
  Context2D()->InitializeBacking();
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
  auto& handler = CHECK_DEREF(GetHibernationHandler());

  // Hide the page and run hibernation task.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);

  // Resize the canvas before the hibernation task runs. Resizing the canvas
  // discards the resource provider. There's nothing to hibernate anymore, so
  // hibernation is cancelled.
  {
    base::HistogramTester histogram_tester;
    RunInTask(base::BindLambdaForTesting(
        [this] { CanvasElement().SetSize(gfx::Size(10, 10)); }));

    // Run hibernation task. Hibernation aborts since there's no more resources.
    WaitForHibernation();

    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::
            kHibernationAbortedBecauseNoSurface,
        1);
    EXPECT_FALSE(handler.IsHibernating());
  }
}

TEST_P(CanvasRenderingContext2DTestAccelerated, ResetDoesntAbortHibernation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  CreateContext();
  Context2D()->InitializeBacking();
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
  auto& handler = CHECK_DEREF(GetHibernationHandler());

  // Hide the page and run hibernation task.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);

  // Reset the canvas before the hibernation task runs. Resetting the canvas
  // clears the canvas, but preserves the resource provider. Hibernation can
  // proceed normally, with a blank canvas.
  {
    base::HistogramTester histogram_tester;
    RunInTask(base::BindLambdaForTesting([this] { Context2D()->reset(); }));
    WaitForHibernation();
    EXPECT_TRUE(handler.IsHibernating());
  }
}

TEST_P(CanvasRenderingContext2DTestAccelerated, ResourceRecycling) {
  CreateContext();

  viz::TransferableResource resources[3];
  viz::ReleaseCallback callbacks[3];
  cc::PaintFlags flags;

  Context2D()->fillRect(3, 3, 1, 1);

  // Invoking PrepareTransferableResource() has a precondition that a CC layer
  // be present.
  CanvasElement().GetOrCreateCcLayerForCanvas2DIfNeeded();

  ASSERT_TRUE(CanvasElement().PrepareTransferableResource(&resources[0],
                                                          &callbacks[0]));

  Context2D()->fillRect(3, 3, 1, 1);

  ASSERT_TRUE(CanvasElement().PrepareTransferableResource(&resources[1],
                                                          &callbacks[1]));
  EXPECT_NE(resources[0].mailbox(), resources[1].mailbox());

  // Now release the first resource and draw again. It should be reused due to
  // recycling.
  std::move(callbacks[0]).Run(gpu::SyncToken(), false);

  Context2D()->fillRect(3, 3, 1, 1);

  ASSERT_TRUE(CanvasElement().PrepareTransferableResource(&resources[2],
                                                          &callbacks[2]));
  EXPECT_EQ(resources[0].mailbox(), resources[2].mailbox());
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       NoResourceRecyclingWhenPageHidden) {
  CreateContext();

  EXPECT_FALSE(Context2D()->HasBacking());

  Context2D()->fillRect(3, 3, 1, 1);

  ASSERT_TRUE(Context2D()->HasBacking());
  EXPECT_FALSE(Context2D()->HasUnusedResourcesForTesting());

  // Invoking PrepareTransferableResource() has a precondition that a CC layer
  // be present.
  CanvasElement().GetOrCreateCcLayerForCanvas2DIfNeeded();

  viz::TransferableResource resources[2];
  viz::ReleaseCallback callbacks[2];

  // Emulate sending the canvas' resource to the display compositor.
  ASSERT_TRUE(CanvasElement().PrepareTransferableResource(&resources[0],
                                                          &callbacks[0]));

  // Write to the canvas.
  Context2D()->fillRect(3, 3, 1, 1);

  // Note that the write did not in of itself trigger copy-on-write since
  // rasterization has not occurred yet.
  EXPECT_FALSE(Context2D()->HasUnusedResourcesForTesting());

  // Emulate sending the canvas' resource to the display compositor, which
  // forces copy-on-write before rasterization as the display compositor has a
  // read ref on the first resource.
  ASSERT_TRUE(CanvasElement().PrepareTransferableResource(&resources[1],
                                                          &callbacks[1]));
  EXPECT_NE(resources[0].mailbox(), resources[1].mailbox());
  EXPECT_FALSE(Context2D()->HasUnusedResourcesForTesting());

  // Emulate the display compositor releasing the first resource. The released
  // resource should be saved for recycling (i.e., it should not be dropped).
  std::move(callbacks[0]).Run(gpu::SyncToken(), false);
  EXPECT_TRUE(Context2D()->HasUnusedResourcesForTesting());

  // Move the page to the background. This should cause resource recycling to be
  // disabled and the previously-released resource to now be dropped.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);
  EXPECT_FALSE(Context2D()->HasUnusedResourcesForTesting());

  // Emulate the display compositor releasing the second resource. The resource
  // should not be dropped because it's the current render target for the canvas
  // and so the canvas itself still has a reference on this resource. This
  // resource should be dropped only if the canvas is hibernated.
  std::move(callbacks[1]).Run(gpu::SyncToken(), false);
  EXPECT_TRUE(Context2D()->HasBacking());
  EXPECT_FALSE(Context2D()->HasUnusedResourcesForTesting());
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       PushPropertiesAfterVisibilityChange) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({::features::kClearCanvasResourcesInBackground},
                                {features::kCanvas2DHibernation});

  CreateContext();

  ASSERT_TRUE(SetUpFullAccelerationAndCcLayer(CanvasElement(), Context2D()));

  SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);
  EXPECT_FALSE(CanvasElement()
                   .GetCanvas2DCcLayerForTesting()
                   ->needs_set_resource_for_testing());

  SetDocumentVisibility(GetDocument(), PageVisibilityState::kVisible);
  EXPECT_TRUE(CanvasElement()
                  .GetCanvas2DCcLayerForTesting()
                  ->needs_set_resource_for_testing());
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       PrepareTransferableResourceFailsWhileHibernating) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  CreateContext();

  // Invoking PrepareTransferableResource() has a precondition that a CC layer
  // is present, while GPU compositing is necessary for hibernation to succeed.
  ASSERT_TRUE(SetUpFullAccelerationAndCcLayer(CanvasElement(), Context2D()));

  auto& handler = CHECK_DEREF(GetHibernationHandler());
  EXPECT_FALSE(handler.IsHibernating());

  // Verify that going to the background triggers hibernation asynchronously.
  {
    base::HistogramTester histogram_tester;
    SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);

    histogram_tester.ExpectUniqueSample(
        kCanvasHibernationEventHistogramName,
        CanvasHibernationHandler::HibernationEvent::kHibernationScheduled, 1);
    EXPECT_FALSE(handler.IsHibernating());
  }

  WaitForHibernation();
  EXPECT_TRUE(handler.IsHibernating());

  // Verify that PrepareTransferableResource() fails while hibernating.
  viz::TransferableResource resource;
  viz::ReleaseCallback release_callback;
  EXPECT_FALSE(CanvasElement().PrepareTransferableResource(&resource,
                                                           &release_callback));
  EXPECT_TRUE(handler.IsHibernating());
  EXPECT_FALSE(Context2D()->IsBackingValid());
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       CanvasDrawInBackgroundEndsHibernation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  CreateContext();
  Context2D()->InitializeBacking();

  auto& handler = CHECK_DEREF(GetHibernationHandler());

  EXPECT_FALSE(handler.is_encoded());
  EXPECT_FALSE(handler.IsHibernating());

  // Hide the page to trigger the hibernation task.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);

  // Hibernation is triggered asynchronously.
  EXPECT_FALSE(handler.is_encoded());
  EXPECT_FALSE(handler.IsHibernating());

  WaitForHibernation();
  EXPECT_FALSE(Context2D()->HasBacking());
  EXPECT_TRUE(handler.IsHibernating());

  // Wait for encoding to complete on a background thread.
  task_environment_.FastForwardBy(
      CanvasHibernationHandler::kBeforeCompressionDelay);
  EXPECT_TRUE(handler.is_encoded());

  // Draw into the canvas while the page is backgrounded.
  Context2D()->fillRect(0, 0, 1, 1);

  // That draw should have caused hibernation to end and the encoded canvas to
  // be dropped.
  EXPECT_FALSE(handler.IsHibernating());
  EXPECT_FALSE(handler.is_encoded());
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       CanvasSnapshotWhileHibernating) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({features::kCanvas2DHibernation}, {});

  CreateContext();
  ASSERT_TRUE(Context2D()->InitializeBacking());
  ASSERT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);

  auto& handler = CHECK_DEREF(GetHibernationHandler());
  ASSERT_FALSE(handler.is_encoded());
  ASSERT_FALSE(handler.IsHibernating());

  // Hide the page to trigger the hibernation task.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);

  // Hibernation is triggered asynchronously.
  ASSERT_FALSE(handler.is_encoded());
  ASSERT_FALSE(handler.IsHibernating());

  WaitForHibernation();

  ASSERT_FALSE(Context2D()->HasBacking());
  ASSERT_TRUE(handler.IsHibernating());
  ASSERT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kCPU);

  task_environment_.FastForwardBy(
      CanvasHibernationHandler::kBeforeCompressionDelay);
  ASSERT_TRUE(handler.is_encoded());

  // Taking a snapshot of the canvas while hibernating should produce an
  // unaccelerated image.
  EXPECT_FALSE(Context2D()->GetImage()->IsTextureBacked());

  // The action of taking the snapshot should not have impacted the state of
  // hibernation.
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kCPU);
  EXPECT_TRUE(handler.IsHibernating());
  EXPECT_TRUE(handler.is_encoded());
}

sk_sp<SkImage> CreateSkImage(int width, int height, SkColor color) {
  sk_sp<SkSurface> surface =
      SkSurfaces::Raster(SkImageInfo::MakeN32Premul(width, height));
  surface->getCanvas()->clear(color);
  return surface->makeImageSnapshot();
}

ImageBitmap* CreateImageBitmap(int width, int height, SkColor color) {
  return MakeGarbageCollected<ImageBitmap>(
      UnacceleratedStaticBitmapImage::Create(
          CreateSkImage(width, height, color)));
}

MATCHER_P(DrawImageRectOpIs, sk_image, "") {
  if (!ExplainMatchResult(PaintOpIs<DrawImageRectOp>(), arg, result_listener)) {
    return false;
  }
  const auto& draw_op = static_cast<const DrawImageRectOp&>(arg);
  SkBitmap lhs, rhs;
  draw_op.image.GetSwSkImage()->asLegacyBitmap(&lhs);
  sk_image->asLegacyBitmap(&rhs);
  if (!gfx::BitmapsAreEqual(lhs, rhs)) {
    *result_listener << "DrawImageRectOp has an unexpected image content";
    return false;
  }
  return true;
}

TEST_P(CanvasRenderingContext2DTestAccelerated, HibernationWithUnclosedLayer) {
  ScopedCanvas2dLayersForTest layer_feature{/*enabled=*/true};
  ScopedFeatureList scoped_feature_list(features::kCanvas2DHibernation);
  CreateContext();
  CanvasElement().SetPreferred2DRasterMode(RasterModeHint::kPreferGPU);

  gfx::Size size(200, 200);
  CanvasElement().SetSize(size);
  Context2D()->InitializeBacking();

  // Recorded draw ops are rasterized on hibernation.
  cc::PaintRecord hibernation_raster;
  EXPECT_CALL(*test_raster_interface(), RasterRecord)
      .Times(1)
      .WillOnce(SaveArg<0>(&hibernation_raster));

  ThreadScheduler::Current()->PostIdleTask(
      FROM_HERE, BindOnce(
                     [](CanvasRenderingContext2DTestAccelerated* fixture,
                        base::TimeTicks /*idleDeadline*/) {
                       NonThrowableExceptionState exception_state;

                       // Will be rasterized on hibernation.
                       fixture->Context2D()->fillRect(0, 0, 1, 1);

                       fixture->Context2D()->beginLayer(
                           fixture->GetScriptState(),
                           BeginLayerOptions::Create(), exception_state);

                       // Will be preserved as a paint op in hibernation.
                       fixture->Context2D()->fillRect(1, 1, 1, 1);

                       // Referred image should survive hibernation.
                       fixture->Context2D()->drawImage(
                           CreateImageBitmap(/*width=*/1, /*height=*/1,
                                             SK_ColorRED),          //
                           /*sx=*/0, /*sy=*/0, /*sw=*/1, /*sh*/ 1,  //
                           /*dx=*/0, /*dy=*/0, /*dw=*/1, /*dh=*/1,  //
                           exception_state);
                     },
                     Unretained(this)));
  // Make sure the task above runs.
  RunIdleTasks();

  const MemoryManagedPaintRecorder* initial_recorder = Context2D()->Recorder();
  ASSERT_NE(initial_recorder, nullptr);

  SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);
  WaitForHibernation();
  Mock::VerifyAndClearExpectations(test_raster_interface());
  EXPECT_TRUE(GetHibernationHandler()->IsHibernating());
  EXPECT_EQ(Context2D()->Recorder(), initial_recorder);

  // Hibernating should have rastered paint ops preceding `beginLayer`.
  EXPECT_THAT(hibernation_raster,
              RecordedOpsAre(PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(0, 0, 1, 1),
                                                   FillFlags())));

  // Wake up from hibernation.
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kVisible);

  NonThrowableExceptionState exception_state;
  Context2D()->endLayer(exception_state);
  EXPECT_EQ(Context2D()->Recorder(), initial_recorder);

  // Post hibernation recording now holds the layer content.
  EXPECT_THAT(
      Context2D()->FlushCanvas(FlushReason::kOther),
      Optional(RecordedOpsAre(DrawRecordOpEq(
          PaintOpEq<SaveLayerAlphaOp>(1.0f),
          PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(1, 1, 1, 1), FillFlags()),
          DrawImageRectOpIs(
              CreateSkImage(/*width=*/1, /*height=*/1, SK_ColorRED)),
          PaintOpEq<RestoreOp>()))));
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       NoHibernationIfNoResourceProvider) {
  CreateContext();
  gfx::Size size(300, 300);
  CanvasElement().SetPreferred2DRasterMode(RasterModeHint::kPreferGPU);
  CanvasElement().SetSize(size);
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);

  EXPECT_TRUE(CanvasElement().GetLayoutBoxModelObject());
  auto* box = CanvasElement().GetLayoutBoxModelObject();
  EXPECT_TRUE(box);
  PaintLayer* painting_layer = box->PaintingLayer();
  EXPECT_TRUE(painting_layer);
  UpdateAllLifecyclePhasesForTest();

  // The backing gets lazily created. Force it to be dropped.
  Context2D()->ResetBacking();

  // Hide element to trigger hibernation (if enabled).
  SetDocumentVisibility(GetDocument(), PageVisibilityState::kHidden);
  WaitForHibernation();

  // Never hibernate a canvas with no resource provider.
  EXPECT_FALSE(box->NeedsPaintPropertyUpdate());
  EXPECT_FALSE(painting_layer->SelfNeedsRepaint());
}

TEST_P(CanvasRenderingContext2DTestAccelerated, LowLatencyIsNotSingleBuffered) {
  CreateContext(kLowLatency);
  // No need to set-up the layer bridge when testing low latency mode.
  DrawSomething();
  EXPECT_TRUE(Context2D()->getContextAttributes()->desynchronized());
  EXPECT_FALSE(Context2D()->getContextAttributes()->willReadFrequently());
  EXPECT_TRUE(CanvasElement().LowLatencyEnabled());
  EXPECT_FALSE(Context2D()->IsSingleBuffered());
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
}

TEST_P(CanvasRenderingContext2DTestAccelerated, DrawImage_Video_Flush) {
  V8TestingScope scope;

  CreateContext();
  // No need to set-up the layer bridge when testing low latency mode.
  Context2D()->InitializeBacking();
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);

  gfx::Size visible_size(10, 10);
  scoped_refptr<media::VideoFrame> media_frame =
      media::VideoFrame::WrapVideoFrame(
          media::VideoFrame::CreateBlackFrame(/*size=*/gfx::Size(16, 16)),
          media::PIXEL_FORMAT_I420,
          /*visible_rect=*/gfx::Rect(visible_size),
          /*natural_size=*/visible_size);
  media_frame->set_timestamp(base::Microseconds(1000));
  VideoFrame* frame = MakeGarbageCollected<VideoFrame>(std::move(media_frame),
                                                       GetExecutionContext());
  NonThrowableExceptionState exception_state;

  Context2D()->fillRect(0, 0, 5, 5);
  EXPECT_TRUE(Context2D()->Recorder()->HasRecordedDrawOps());

  Context2D()->drawImage(frame, 0, 0, 10, 10, 0, 0, 10, 10, exception_state);
  EXPECT_FALSE(exception_state.HadException());
  // The drawImage Operation is supposed to trigger a flush, which means that
  // There should not be any Recorded ops at this point.
  EXPECT_FALSE(Context2D()->Recorder()->HasRecordedDrawOps());
}

TEST_P(CanvasRenderingContext2DTestAccelerated, DrawImage_RotatedVideoFrame) {
  V8TestingScope scope;

  CreateContext();
  Context2D()->InitializeBacking();
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);

  gfx::Size visible_size(16, 8);
  scoped_refptr<media::VideoFrame> media_frame =
      media::VideoFrame::WrapVideoFrame(
          media::VideoFrame::CreateBlackFrame(/*size=*/gfx::Size(16, 16)),
          media::PIXEL_FORMAT_I420,
          /*visible_rect=*/gfx::Rect(visible_size),
          /*natural_size=*/visible_size);
  media_frame->metadata().transformation =
      media::VideoTransformation(media::VIDEO_ROTATION_90);
  media_frame->set_timestamp(base::Microseconds(1000));

  VideoFrame* frame = MakeGarbageCollected<VideoFrame>(std::move(media_frame),
                                                       GetExecutionContext());
  NonThrowableExceptionState exception_state;

  EXPECT_EQ(frame->displayWidth(), 8u);
  EXPECT_EQ(frame->displayHeight(), 16u);

  auto* v8_frame = MakeGarbageCollected<V8CanvasImageSource>(frame);
  Context2D()->drawImage(v8_frame, 0, 0, 8, 16, exception_state);
  EXPECT_FALSE(exception_state.HadException());

  Context2D()->drawImage(frame, 0, 0, 8, 16, 0, 0, 10, 20, exception_state);
  EXPECT_FALSE(exception_state.HadException());

  // Also test drawing an SkImage-backed VideoFrame (as produced by
  // ImageDecoder).
  SkBitmap bitmap;
  bitmap.allocN32Pixels(16, 8);
  bitmap.eraseColor(SkColors::kRed);
  sk_sp<SkImage> sk_image = SkImages::RasterFromBitmap(bitmap);

  scoped_refptr<media::VideoFrame> media_frame2 =
      media::VideoFrame::WrapVideoFrame(
          media::VideoFrame::CreateBlackFrame(/*size=*/gfx::Size(16, 16)),
          media::PIXEL_FORMAT_I420,
          /*visible_rect=*/gfx::Rect(visible_size),
          /*natural_size=*/visible_size);
  media_frame2->metadata().transformation =
      media::VideoTransformation(media::VIDEO_ROTATION_90);

  auto handle = base::MakeRefCounted<VideoFrameHandle>(
      media_frame2, sk_image, std::nullopt, GetExecutionContext());
  VideoFrame* sk_frame = MakeGarbageCollected<VideoFrame>(std::move(handle));
  auto* v8_sk_frame = MakeGarbageCollected<V8CanvasImageSource>(sk_frame);

  Context2D()->drawImage(v8_sk_frame, 0, 0, 8, 16, exception_state);
  EXPECT_FALSE(exception_state.HadException());

  Context2D()->drawImage(v8_sk_frame, 0, 0, 8, 17, exception_state);
  EXPECT_FALSE(exception_state.HadException());
}

TEST_P(CanvasRenderingContext2DTest, FlushRestoresClipStack) {
  CreateContext();

  // Ensure that the backing and canvas are created.
  Context2D()->InitializeBacking();

  // Set a transform.
  Context2D()->translate(5, 0);
  EXPECT_EQ(Canvas().getLocalToDevice().rc(0, 3), 5);

  // Draw something so that there is something to flush.
  cc::PaintFlags flags;
  Canvas().drawLine(0, 0, 2, 2, flags);

  // Flush the canvas and verify that a new drawing canvas is created that has
  // the transform restored.
  EXPECT_TRUE(Context2D()->FlushCanvas(FlushReason::kOther));
  EXPECT_EQ(Canvas().getLocalToDevice().rc(0, 3), 5);
}

TEST_P(CanvasRenderingContext2DTest, PutImageDataRestoresClipStack) {
  CreateContext();

  // Ensure that the backing and canvas are created.
  Context2D()->InitializeBacking();

  // Set a transform.
  Context2D()->translate(5, 0);
  EXPECT_EQ(Canvas().getLocalToDevice().rc(0, 3), 5);

  // Invoke putImageData(). This forces a flush, after which the transform
  // should be restored.
  NonThrowableExceptionState exception_state;
  Context2D()->fillRect(3, 3, 1, 1);
  Context2D()->putImageData(full_image_data_.Get(), 0, 0, exception_state);

  EXPECT_EQ(Canvas().getLocalToDevice().rc(0, 3), 5);
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       DISABLED_DisableAcceleration_UpdateGPUMemoryUsage) {
  CreateContext();

  gfx::Size size(10, 10);
  CanvasElement().SetPreferred2DRasterMode(RasterModeHint::kPreferGPU);
  CanvasElement().SetSize(size);
  CanvasRenderingContext2D* context = Context2D();

  // 800 = 10 * 10 * 4 * 2 where 10*10 is canvas size, 4 is num of bytes per
  // pixel per buffer, and 2 is an estimate of num of gpu buffers required

  context->fillRect(10, 10, 100, 100);
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);

  Context2D()->DisableAcceleration();
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kCPU);

  context->fillRect(10, 10, 100, 100);
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       DisableAccelerationPreservesRecording) {
  ScopedCanvas2dLayersForTest layer_feature{/*enabled=*/true};
  CreateContext();

  Context2D()->InitializeBacking();
  const MemoryManagedPaintRecorder* initial_recorder = Context2D()->Recorder();
  ASSERT_NE(initial_recorder, nullptr);

  NonThrowableExceptionState exception_state;
  Context2D()->fillRect(10, 10, 20, 20);
  Context2D()->save();
  Context2D()->beginLayer(GetScriptState(), BeginLayerOptions::Create(),
                          exception_state);
  Context2D()->fillRect(10, 20, 30, 40);

  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
  Context2D()->DisableAcceleration();
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kCPU);
  EXPECT_EQ(Context2D()->Recorder(), initial_recorder);

  Context2D()->endLayer(exception_state);
  Context2D()->restore(exception_state);

  // Disabling acceleration caused pending paint ops to be rasterized. The
  // resulting raster is drawn into the the new CPU surface. We are only left
  // with the paint ops that could not be rasterized.
  EXPECT_THAT(
      Context2D()->FlushCanvas(FlushReason::kOther),
      Optional(RecordedOpsAre(
          PaintOpEq<SaveOp>(),
          DrawRecordOpEq(PaintOpEq<SaveLayerAlphaOp>(1.0f),
                         PaintOpEq<DrawRectOp>(SkRect::MakeXYWH(10, 20, 30, 40),
                                               FillFlags()),
                         PaintOpEq<RestoreOp>()),
          PaintOpEq<RestoreOp>())));
}

TEST_P(CanvasRenderingContext2DTestAccelerated,
       TaintedCanvasReshapeSameSizeDoesNotReuseSharedImage) {
  CreateContext();
  HTMLCanvasElement& canvas = CanvasElement();
  CanvasRenderingContext2D* context = Context2D();
  ASSERT_TRUE(SetUpFullAccelerationAndCcLayer(canvas, context));
  ASSERT_TRUE(context->Is2DCanvasAccelerated());
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(canvas.GetLayoutObject());
  ASSERT_FALSE(canvas.GetLayoutObject()->ShouldDoFullPaintInvalidation());

  // Taint the canvas by drawing a cross-origin image and flush to populate the
  // backing SharedImage. Drop the snapshot ref afterward so the context holds
  // the sole reference to the backing resource.
  FakeImageSource cross_origin_source({
      .size = gfx::Size(10, 10),
      .would_taint_origin = true,
  });
  context->drawImage(&cross_origin_source, 0, 0, 10, 10, 0, 0, 10, 10,
                     ASSERT_NO_EXCEPTION);
  ASSERT_FALSE(canvas.OriginClean());

  gpu::Mailbox tainted_mailbox;
  {
    scoped_refptr<StaticBitmapImage> tainted_snapshot = context->GetImage();
    ASSERT_TRUE(tainted_snapshot);
    ASSERT_TRUE(tainted_snapshot->IsTextureBacked());
    ASSERT_FALSE(tainted_snapshot->OriginClean());
    tainted_mailbox = tainted_snapshot->GetSharedImage()->mailbox();
  }
  ASSERT_FALSE(tainted_mailbox.IsZero());

  // Resizing the tainted canvas to the same dimensions must restore OriginClean
  // and drop the backing and CcLayer (triggering paint invalidation) rather
  // than clearing the tainted SharedImage in place.
  canvas.setWidth(canvas.width(), ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(canvas.OriginClean());
  EXPECT_TRUE(context->OriginClean());
  EXPECT_FALSE(context->HasBacking());
  EXPECT_EQ(canvas.GetCanvas2DCcLayerForTesting(), nullptr);
  EXPECT_TRUE(canvas.GetLayoutObject()->ShouldDoFullPaintInvalidation());
  EXPECT_EQ(context->GetImage(), nullptr);

  // Drawing again after the reset must allocate a fresh SharedImage rather than
  // reusing the tainted one.
  DrawSomething();
  scoped_refptr<StaticBitmapImage> clean_snapshot = context->GetImage();
  ASSERT_TRUE(clean_snapshot);
  ASSERT_TRUE(clean_snapshot->IsTextureBacked());
  EXPECT_TRUE(clean_snapshot->OriginClean());
  EXPECT_NE(clean_snapshot->GetSharedImage()->mailbox(), tainted_mailbox);
}

class CanvasRenderingContext2DTestAcceleratedMultipleDisables
    : public CanvasRenderingContext2DTestAccelerated {
 protected:
  void CreateAlotOfCanvasesWithAccelerationExplicitlyDisabled() {
    for (int i = 0; i < 100; ++i) {
      auto* canvas = MakeGarbageCollected<HTMLCanvasElement>(GetDocument());
      CreateContext(
          kNormalLatency,
          CanvasContextCreationAttributesCore::WillReadFrequently::kUndefined,
          canvas);
      auto* context =
          static_cast<CanvasRenderingContext2D*>(canvas->RenderingContext());
      context->InitializeBacking();
      EXPECT_TRUE(canvas->IsAccelerated());
      context->DisableAcceleration();
    }
  }
};

INSTANTIATE_PAINT_TEST_SUITE_P(
    CanvasRenderingContext2DTestAcceleratedMultipleDisables);

TEST_P(CanvasRenderingContext2DTestAcceleratedMultipleDisables,
       ReadFrequentlyUndefined) {
  CreateAlotOfCanvasesWithAccelerationExplicitlyDisabled();
  CreateContext(
      kNormalLatency,
      CanvasContextCreationAttributesCore::WillReadFrequently::kUndefined);
  Context2D()->InitializeBacking();
  // Because a bunch of canvases had acceleration explicitly disabled, canvases
  // created with `kUndefined` should start with acceleration disabled.
  EXPECT_FALSE(CanvasElement().IsAccelerated());
}

TEST_P(CanvasRenderingContext2DTestAcceleratedMultipleDisables,
       ReadFrequentlyFalse) {
  CreateAlotOfCanvasesWithAccelerationExplicitlyDisabled();
  CreateContext(
      kNormalLatency,
      CanvasContextCreationAttributesCore::WillReadFrequently::kFalse);
  Context2D()->InitializeBacking();
  // Canvases created with `kFalse` should always start with acceleration
  // enabled regardless of how many canvases had acceleration disabled.
  EXPECT_TRUE(CanvasElement().IsAccelerated());
}

TEST_P(CanvasRenderingContext2DTestAcceleratedMultipleDisables,
       ReadFrequentlyTrue) {
  CreateAlotOfCanvasesWithAccelerationExplicitlyDisabled();
  CreateContext(kNormalLatency,
                CanvasContextCreationAttributesCore::WillReadFrequently::kTrue);
  Context2D()->InitializeBacking();
  // Canvases created with `kTrue` should always start with acceleration
  // disabled regardless of how many canvases had acceleration explicitly
  // disabled.
  EXPECT_FALSE(CanvasElement().IsAccelerated());
}

class CanvasRenderingContext2DTestLowLatency
    : public CanvasRenderingContext2DTestAccelerated {
 protected:
  CanvasRenderingContext2DTestLowLatency()
      : CanvasRenderingContext2DTestAccelerated() {
    SetLowLatencyUsageSupportedForCanvas2DForTesting(true);
  }

  void ConfigureContextProvider(
      viz::TestContextProvider& context_provider) override {
    auto* test_raster = context_provider.GetTestRasterInterface();
    test_raster->set_max_texture_size(1024);
    test_raster->set_texture_format_bgra8888(true);

    gpu::SharedImageCapabilities shared_image_caps;
    shared_image_caps.supports_scanout_shared_images = true;
    context_provider.SharedImageInterface()->SetCapabilities(shared_image_caps);
  }

 private:
  ScopedCanvasUtils scoped_canvas_utils_;
};

INSTANTIATE_PAINT_TEST_SUITE_P(CanvasRenderingContext2DTestLowLatency);

TEST_P(CanvasRenderingContext2DTestLowLatency, LowLatencyIsSingleBuffered) {
  CreateContext(kLowLatency);
  // No need to set-up the layer bridge when testing low latency mode.
  DrawSomething();
  EXPECT_TRUE(Context2D()->getContextAttributes()->desynchronized());
  EXPECT_FALSE(Context2D()->getContextAttributes()->willReadFrequently());
  EXPECT_TRUE(CanvasElement().LowLatencyEnabled());
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
  EXPECT_TRUE(Context2D()->IsSingleBuffered());
  auto frame1_resource = Context2D()->PaintRenderingResultsToResource(
      kBackBuffer, FlushReason::kOther);
  EXPECT_TRUE(frame1_resource);
  DrawSomething();
  auto frame2_resource = Context2D()->PaintRenderingResultsToResource(
      kBackBuffer, FlushReason::kOther);
  EXPECT_TRUE(frame2_resource);
  EXPECT_EQ(frame1_resource->GetSharedImageForTesting(),
            frame2_resource->GetSharedImageForTesting());
}

TEST_P(CanvasRenderingContext2DTestLowLatency, TaintedCanvasSnapshot) {
  NonThrowableExceptionState exception_state;
  CreateContext(CanvasRenderingContext2DTestBase::kLowLatency);
  Context2D()->InitializeBacking();
  Context2D()->fillRect(0, 0, 10, 10);

  scoped_refptr<ExportedCanvasResource> pre_taint_resource =
      Context2D()->PaintRenderingResultsToResource(kBackBuffer,
                                                   FlushReason::kOther);
  ASSERT_TRUE(pre_taint_resource);

  // Snapshot returns a copy of the resource.
  scoped_refptr<StaticBitmapImage> pre_taint_snapshot =
      CanvasElement().Snapshot(kBackBuffer);
  ASSERT_TRUE(pre_taint_snapshot);
  EXPECT_NE(pre_taint_snapshot->GetSharedImage(),
            pre_taint_resource->GetSharedImageForTesting());

  // Taint the single-buffered canvas by drawing a cross-origin image.
  FakeImageSource cross_origin_source(
      {.size = gfx::Size(10, 10), .would_taint_origin = true});
  Context2D()->drawImage(&cross_origin_source, 0, 0, 10, 10, 0, 0, 10, 10,
                         exception_state);

  // The single-buffered resource is the same as before, but it's now tainted.
  scoped_refptr<ExportedCanvasResource> post_taint_resource =
      Context2D()->PaintRenderingResultsToResource(kBackBuffer,
                                                   FlushReason::kOther);
  ASSERT_TRUE(post_taint_resource);
  ASSERT_EQ(post_taint_resource->GetSharedImageForTesting(),
            pre_taint_resource->GetSharedImageForTesting());
  ASSERT_FALSE(CanvasElement().OriginClean());

  // A new snapshot must be tainted.
  scoped_refptr<StaticBitmapImage> post_taint_snapshot =
      CanvasElement().Snapshot(kBackBuffer);
  ASSERT_TRUE(post_taint_snapshot);
  EXPECT_FALSE(post_taint_snapshot->OriginClean());

  // The snapshot acquired before tainting must remain origin-clean.
  EXPECT_TRUE(pre_taint_snapshot->OriginClean());
}

#if BUILDFLAG(IS_WIN)
class CanvasRenderingContext2DTestSwapChain
    : public CanvasRenderingContext2DTestAccelerated {
 protected:
  CanvasRenderingContext2DTestSwapChain()
      : CanvasRenderingContext2DTestAccelerated() {}

  void ConfigureContextProvider(
      viz::TestContextProvider& context_provider) override {
    auto* test_raster = context_provider.GetTestRasterInterface();
    test_raster->set_max_texture_size(1024);

    gpu::SharedImageCapabilities shared_image_caps;
    shared_image_caps.shared_image_swap_chain = true;
    context_provider.SharedImageInterface()->SetCapabilities(shared_image_caps);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_PAINT_TEST_SUITE_P(CanvasRenderingContext2DTestSwapChain);

TEST_P(CanvasRenderingContext2DTestSwapChain, LowLatencyIsSingleBuffered) {
  CreateContext(kLowLatency);
  // No need to set-up the layer bridge when testing low latency mode.
  DrawSomething();
  EXPECT_TRUE(Context2D()->getContextAttributes()->desynchronized());
  EXPECT_FALSE(Context2D()->getContextAttributes()->willReadFrequently());
  EXPECT_TRUE(CanvasElement().LowLatencyEnabled());
  EXPECT_EQ(CanvasElement().GetRasterModeForCanvas2D(), RasterMode::kGPU);
  EXPECT_TRUE(Context2D()->IsSingleBuffered());
  auto frame1_resource = Context2D()->PaintRenderingResultsToResource(
      kBackBuffer, FlushReason::kOther);
  EXPECT_TRUE(frame1_resource);
  DrawSomething();
  auto frame2_resource = Context2D()->PaintRenderingResultsToResource(
      kBackBuffer, FlushReason::kOther);
  EXPECT_TRUE(frame2_resource);
  EXPECT_EQ(frame1_resource->GetSharedImageForTesting(),
            frame2_resource->GetSharedImageForTesting());
}
#endif

TEST_P(CanvasRenderingContext2DTest, DrawFocusWithContextLost) {
  CreateContext();

  // Resize the canvas to an invalid size.
  // This will cause a context loss downstream.
  CanvasElement().SetSize(gfx::Size(42000, 42000));

  Context2D()->rect(0, 0, 100, 100);

  // Add a focused element + a11y context to trigger the problematic code path.
  auto* button = GetDocument().CreateRawElement(html_names::kButtonTag);
  CanvasElement().appendChild(button);
  To<HTMLButtonElement>(button)->Focus();
  AXContext ax_context(GetDocument(), ui::kAXModeComplete);

  // DrawFocusIfNeeded() triggers a context loss internally, due to the invalid
  // canvas size.  The test passes if we don't crash.
  Context2D()->drawFocusIfNeeded(button);
}

TEST_P(CanvasRenderingContext2DTest, AccessibilityCanvasAnnotation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(::features::kAccessibilityCanvas);

  CreateContext();

  // Enable accessibility.
  AXContext ax_context(GetDocument(), ui::kAXModeComplete);
  AXObjectCache* cache = GetDocument().ExistingAXObjectCache();
  ASSERT_TRUE(cache);

  // Force layout update to ensure AX objects are created.
  UpdateAllLifecyclePhasesForTest();

  AXObject* ax_canvas = To<AXObjectCacheBase>(cache)->Get(&CanvasElement());
  ASSERT_TRUE(ax_canvas);

  auto serialize_canvas = [&](ui::AXNodeData* node_data) {
    cache->UpdateAXForAllDocuments();
    ScopedFreezeAXCache freeze(*cache);
    ax_canvas->Serialize(node_data, ax_context.GetAXMode());
  };

  // Initially, canvas annotation should be empty.
  ui::AXNodeData node_data;
  serialize_canvas(&node_data);
  EXPECT_FALSE(node_data.HasStringAttribute(
      ax::mojom::StringAttribute::kCanvasAnnotation));

  // Draw some text.
  Context2D()->fillText("Hello", 0, 0);
  CanvasElement().PostFinalizeFrame(FlushReason::kOther);

  // Serialize again.
  node_data = ui::AXNodeData();
  serialize_canvas(&node_data);
  EXPECT_TRUE(node_data.HasStringAttribute(
      ax::mojom::StringAttribute::kCanvasAnnotation));
  EXPECT_EQ(node_data.GetStringAttribute(
                ax::mojom::StringAttribute::kCanvasAnnotation),
            "Hello");

  // Draw more text.
  Context2D()->fillText("World", 50, 0);
  CanvasElement().PostFinalizeFrame(FlushReason::kOther);

  node_data = ui::AXNodeData();
  serialize_canvas(&node_data);
  EXPECT_TRUE(node_data.HasStringAttribute(
      ax::mojom::StringAttribute::kCanvasAnnotation));
  EXPECT_EQ(node_data.GetStringAttribute(
                ax::mojom::StringAttribute::kCanvasAnnotation),
            "Hello World");

  // Partial clear that doesn't cover "Hello" (at 0,0) but covers "World" (at
  // 50,0). Clear rect (40, -10, 60, 20) should cover "World" but not "Hello".
  Context2D()->clearRect(40, -10, 60, 20);
  CanvasElement().PostFinalizeFrame(FlushReason::kOther);

  node_data = ui::AXNodeData();
  serialize_canvas(&node_data);
  EXPECT_TRUE(node_data.HasStringAttribute(
      ax::mojom::StringAttribute::kCanvasAnnotation));
  EXPECT_EQ(node_data.GetStringAttribute(
                ax::mojom::StringAttribute::kCanvasAnnotation),
            "Hello");

  // Draw "Overwrite" at 0,0 (should overwrite "Hello").
  Context2D()->fillText("Overwrite", 0, 0);
  CanvasElement().PostFinalizeFrame(FlushReason::kOther);

  node_data = ui::AXNodeData();
  serialize_canvas(&node_data);
  EXPECT_TRUE(node_data.HasStringAttribute(
      ax::mojom::StringAttribute::kCanvasAnnotation));
  EXPECT_EQ(node_data.GetStringAttribute(
                ax::mojom::StringAttribute::kCanvasAnnotation),
            "Overwrite");

  // Full clear.
  Context2D()->clearRect(0, 0, CanvasElement().width(),
                         CanvasElement().height());
  CanvasElement().PostFinalizeFrame(FlushReason::kOther);

  node_data = ui::AXNodeData();
  serialize_canvas(&node_data);
  EXPECT_FALSE(node_data.HasStringAttribute(
      ax::mojom::StringAttribute::kCanvasAnnotation));
}

TEST_P(CanvasRenderingContext2DTest,
       AccessibilityCanvasAnnotation_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(::features::kAccessibilityCanvas);

  CreateContext();

  // Enable accessibility.
  AXContext ax_context(GetDocument(), ui::kAXModeComplete);
  AXObjectCache* cache = GetDocument().ExistingAXObjectCache();
  ASSERT_TRUE(cache);

  // Force layout update to ensure AX objects are created.
  UpdateAllLifecyclePhasesForTest();

  AXObject* ax_canvas = To<AXObjectCacheBase>(cache)->Get(&CanvasElement());
  ASSERT_TRUE(ax_canvas);

  auto serialize_canvas = [&](ui::AXNodeData* node_data) {
    cache->UpdateAXForAllDocuments();
    ScopedFreezeAXCache freeze(*cache);
    ax_canvas->Serialize(node_data, ax_context.GetAXMode());
  };

  // Initially, canvas annotation should be empty.
  ui::AXNodeData node_data;
  serialize_canvas(&node_data);
  EXPECT_FALSE(node_data.HasStringAttribute(
      ax::mojom::StringAttribute::kCanvasAnnotation));

  // Draw some text.
  Context2D()->fillText("Hello", 0, 0);
  CanvasElement().PostFinalizeFrame(FlushReason::kOther);

  // Serialize again. Canvas annotation should STILL be empty because feature is
  // disabled.
  node_data = ui::AXNodeData();
  serialize_canvas(&node_data);
  EXPECT_FALSE(node_data.HasStringAttribute(
      ax::mojom::StringAttribute::kCanvasAnnotation));
}

TEST_P(CanvasRenderingContext2DTest, AccessibilityCanvasAnnotation_StrokeText) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(::features::kAccessibilityCanvas);

  CreateContext();

  // Enable accessibility.
  AXContext ax_context(GetDocument(), ui::kAXModeComplete);
  AXObjectCache* cache = GetDocument().ExistingAXObjectCache();
  ASSERT_TRUE(cache);

  // Force layout update to ensure AX objects are created.
  UpdateAllLifecyclePhasesForTest();

  AXObject* ax_canvas = To<AXObjectCacheBase>(cache)->Get(&CanvasElement());
  ASSERT_TRUE(ax_canvas);

  auto serialize_canvas = [&](ui::AXNodeData* node_data) {
    cache->UpdateAXForAllDocuments();
    ScopedFreezeAXCache freeze(*cache);
    ax_canvas->Serialize(node_data, ax_context.GetAXMode());
  };

  // Initially, canvas annotation should be empty.
  ui::AXNodeData node_data;
  serialize_canvas(&node_data);
  EXPECT_FALSE(node_data.HasStringAttribute(
      ax::mojom::StringAttribute::kCanvasAnnotation));

  // Draw some text.
  Context2D()->strokeText("Hello", 0, 0);
  CanvasElement().PostFinalizeFrame(FlushReason::kOther);

  // Serialize again.
  node_data = ui::AXNodeData();
  serialize_canvas(&node_data);
  EXPECT_TRUE(node_data.HasStringAttribute(
      ax::mojom::StringAttribute::kCanvasAnnotation));
  EXPECT_EQ(node_data.GetStringAttribute(
                ax::mojom::StringAttribute::kCanvasAnnotation),
            "Hello");
}

TEST_P(CanvasRenderingContext2DTest, AccessibilityCanvasAnnotation_MaxWidth) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(::features::kAccessibilityCanvas);

  CreateContext();

  // Enable accessibility.
  AXContext ax_context(GetDocument(), ui::kAXModeComplete);
  AXObjectCache* cache = GetDocument().ExistingAXObjectCache();
  ASSERT_TRUE(cache);

  // Force layout update to ensure AX objects are created.
  UpdateAllLifecyclePhasesForTest();

  AXObject* ax_canvas = To<AXObjectCacheBase>(cache)->Get(&CanvasElement());
  ASSERT_TRUE(ax_canvas);

  auto serialize_canvas = [&](ui::AXNodeData* node_data) {
    cache->UpdateAXForAllDocuments();
    ScopedFreezeAXCache freeze(*cache);
    ax_canvas->Serialize(node_data, ax_context.GetAXMode());
  };

  // Draw some text with max_width.
  Context2D()->fillText("Hello World", 0, 0, 10);
  CanvasElement().PostFinalizeFrame(FlushReason::kOther);

  // Serialize.
  ui::AXNodeData node_data;
  serialize_canvas(&node_data);
  EXPECT_TRUE(node_data.HasStringAttribute(
      ax::mojom::StringAttribute::kCanvasAnnotation));
  EXPECT_EQ(node_data.GetStringAttribute(
                ax::mojom::StringAttribute::kCanvasAnnotation),
            "Hello World");
}

TEST_P(CanvasRenderingContext2DTestAccelerated, FlushForImage) {
  CreateContext();
  CanvasElement().SetSize(gfx::Size(10, 10));
  CHECK(Context2D()->InitializeBacking());

  auto* src_canvas_element =
      To<HTMLCanvasElement>(GetDocument().getElementById(AtomicString("d")));
  src_canvas_element->SetSize(gfx::Size(10, 10));
  CreateContext(
      kNormalLatency,
      CanvasContextCreationAttributesCore::WillReadFrequently::kUndefined,
      src_canvas_element);
  auto* src_context = static_cast<CanvasRenderingContext2D*>(
      src_canvas_element->RenderingContext());
  CHECK(src_context->InitializeBacking());

  src_context->fillRect(0, 0, 10, 10);

  PaintImage paint_image =
      src_context->PaintRenderingResultsToSnapshot(kBackBuffer)
          ->PaintImageForCurrentFrame();
  PaintImage::ContentId src_content_id = paint_image.GetContentIdForFrame(0u);

  MemoryManagedPaintCanvas& dst_canvas = const_cast<MemoryManagedPaintCanvas&>(
      Context2D()->Recorder()->getRecordingCanvas());
  EXPECT_FALSE(dst_canvas.IsCachingImage(src_content_id));

  dst_canvas.drawImage(paint_image, 0, 0, SkSamplingOptions(), nullptr);
  EXPECT_TRUE(dst_canvas.IsCachingImage(src_content_id));

  // Modify the source context to trigger OnFlushForImage
  src_context->fillRect(0, 0, 1, 1);
  src_context->FlushCanvas(FlushReason::kOther);

  MemoryManagedPaintCanvas& new_dst_canvas =
      const_cast<MemoryManagedPaintCanvas&>(
          Context2D()->Recorder()->getRecordingCanvas());

  // OnFlushForImage should detect the modification of the source resource and
  // clear the cache of the destination canvas to avoid a copy-on-write.
  EXPECT_FALSE(new_dst_canvas.IsCachingImage(src_content_id));
}

MATCHER_P2(PatternSizeIs, width, height, "") {
  cc::PaintFlags flags;
  arg.GetPattern()->ApplyToFlags(flags, SkMatrix::I());
  const cc::PaintShader* shader = flags.getShader();
  return shader && shader->shader_type() == cc::PaintShader::Type::kImage &&
         shader->paint_image().GetSkImageInfo().dimensions().equals(width,
                                                                    height);
}

TEST_P(CanvasRenderingContext2DTest,
       CreatePatternRespectsOrientationOfSameOriginImagesByDefault) {
  CreateContext();
  NonThrowableExceptionState exception_state;

  FakeImageSource same_origin_source({
      .size = gfx::Size(10, 20),
      .orientation = ImageOrientationEnum::kOriginRightTop,
      .would_taint_origin = false,
  });

  EXPECT_THAT(Context2D()->createPattern(&same_origin_source, "repeat",
                                         exception_state),
              Pointee(PatternSizeIs(20, 10)));
}

TEST_P(CanvasRenderingContext2DTest,
       CreatePatternRespectsOrientationOfCrossOriginImagesByDefault) {
  CreateContext();
  NonThrowableExceptionState exception_state;

  FakeImageSource cross_origin_source({
      .size = gfx::Size(10, 20),
      .orientation = ImageOrientationEnum::kOriginRightTop,
      .would_taint_origin = true,
  });

  EXPECT_THAT(Context2D()->createPattern(&cross_origin_source, "repeat",
                                         exception_state),
              Pointee(PatternSizeIs(20, 10)));
}

TEST_P(CanvasRenderingContext2DTest,
       CreatePatternCanIgnoreOrientationOfSameOriginImages) {
  CreateContext();
  NonThrowableExceptionState exception_state;

  CanvasElement().setAttribute(html_names::kStyleAttr,
                               AtomicString("image-orientation: none;"));
  UpdateAllLifecyclePhasesForTest();

  FakeImageSource same_origin_source({
      .size = gfx::Size(10, 20),
      .orientation = ImageOrientationEnum::kOriginRightTop,
      .would_taint_origin = false,
  });

  EXPECT_THAT(Context2D()->createPattern(&same_origin_source, "repeat",
                                         exception_state),
              Pointee(PatternSizeIs(10, 20)));
}

TEST_P(CanvasRenderingContext2DTest,
       CreatePatternCannotIgnoreOrientationOfCrossOriginImages) {
  CreateContext();
  NonThrowableExceptionState exception_state;

  CanvasElement().setAttribute(html_names::kStyleAttr,
                               AtomicString("image-orientation: none;"));
  UpdateAllLifecyclePhasesForTest();

  FakeImageSource cross_origin_source({
      .size = gfx::Size(10, 20),
      .orientation = ImageOrientationEnum::kOriginRightTop,
      .would_taint_origin = true,
  });

  EXPECT_THAT(Context2D()->createPattern(&cross_origin_source, "repeat",
                                         exception_state),
              Pointee(PatternSizeIs(20, 10)));
}

TEST_P(CanvasRenderingContext2DTest, ContextCreationErrorEventReentrancy) {
  HTMLCanvasElement& canvas = CanvasElement();
  ExecutionContext* execution_context = GetDocument().GetExecutionContext();
  CanvasRenderingContext2D* reentrant_context = nullptr;

  canvas.addEventListener(
      event_type_names::kWebglcontextcreationerror,
      MakeGarbageCollected<CallbackEventListener>(
          base::BindLambdaForTesting([&]() {
            reentrant_context = static_cast<CanvasRenderingContext2D*>(
                canvas.GetCanvasRenderingContext(execution_context, "2d", {}));
          })));

  CanvasRenderingContext* webgl_context =
      canvas.GetCanvasRenderingContext(execution_context, "webgl", {});
  EXPECT_EQ(webgl_context, nullptr);
  ASSERT_NE(reentrant_context, nullptr);
  EXPECT_EQ(canvas.RenderingContext(), reentrant_context);

  auto* subsequent_context = static_cast<CanvasRenderingContext2D*>(
      canvas.GetCanvasRenderingContext(execution_context, "2d", {}));
  EXPECT_EQ(subsequent_context, reentrant_context);

  FakeImageSource cross_origin_source({
      .size = gfx::Size(10, 10),
      .would_taint_origin = true,
  });

  reentrant_context->drawImage(&cross_origin_source, 0, 0, 10, 10, 0, 0, 10, 10,
                               ASSERT_NO_EXCEPTION);
  EXPECT_FALSE(canvas.OriginClean());
  EXPECT_FALSE(reentrant_context->OriginClean());

  {
    DummyExceptionStateForTesting exception_state;
    reentrant_context->getImageData(0, 0, 1, 1, exception_state);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kSecurityError);
  }

  // Resizing the canvas resets the active 2D context and restores origin-clean.
  canvas.setWidth(64, ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(canvas.OriginClean());
  EXPECT_TRUE(reentrant_context->OriginClean());

  // Drawing another cross-origin image after resize must taint the canvas
  // again and prevent readback.
  reentrant_context->drawImage(&cross_origin_source, 0, 0, 10, 10, 0, 0, 10, 10,
                               ASSERT_NO_EXCEPTION);
  EXPECT_FALSE(canvas.OriginClean());
  EXPECT_FALSE(reentrant_context->OriginClean());

  {
    DummyExceptionStateForTesting exception_state;
    reentrant_context->getImageData(0, 0, 1, 1, exception_state);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(exception_state.CodeAs<DOMExceptionCode>(),
              DOMExceptionCode::kSecurityError);
  }
}

// Tests that resizing a tainted canvas to the same dimensions drops the
// backing store rather than reusing it (crbug.com/581364640).
TEST_P(CanvasRenderingContext2DTest, TaintedCanvasReshapeSameSizeDropsBacking) {
  CreateContext();
  HTMLCanvasElement& canvas = CanvasElement();
  CanvasRenderingContext2D* context = Context2D();

  // Draw something to initialize the backing store.
  DrawSomething();
  ASSERT_TRUE(context->HasBacking());
  ASSERT_TRUE(canvas.OriginClean());

  // Resizing an untainted canvas to the same dimensions preserves deferred
  // clear. This is not a spec requirement: it's to allow overdraw
  // optimisations to drop the clear op.
  canvas.setWidth(canvas.width(), ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(canvas.OriginClean());
  EXPECT_TRUE(context->HasBacking());
  EXPECT_TRUE(context->clear_frame());

  // Taint the canvas by drawing a cross-origin image.
  FakeImageSource cross_origin_source({
      .size = gfx::Size(10, 10),
      .would_taint_origin = true,
  });
  context->drawImage(&cross_origin_source, 0, 0, 10, 10, 0, 0, 10, 10,
                     ASSERT_NO_EXCEPTION);
  EXPECT_FALSE(canvas.OriginClean());
  EXPECT_FALSE(context->OriginClean());
  ASSERT_TRUE(context->HasBacking());
  EXPECT_TRUE(context->clear_frame());

  // Resizing the tainted canvas to the same dimensions restores OriginClean
  // on the element and drops the backing store so cross-origin data cannot
  // survive in a reused backing.
  canvas.setWidth(canvas.width(), ASSERT_NO_EXCEPTION);

  EXPECT_TRUE(canvas.OriginClean());
  EXPECT_TRUE(context->OriginClean());
  EXPECT_FALSE(context->HasBacking());
  EXPECT_TRUE(context->clear_frame());
}

// Tests that calling reset() on a tainted canvas immediately flushes the
// clear canvas to the backing store instead of leaving it deferred
// (crbug.com/581364640).
TEST_P(CanvasRenderingContext2DTest, TaintedCanvasResetFlushesClear) {
  CreateContext();
  HTMLCanvasElement& canvas = CanvasElement();
  CanvasRenderingContext2D* context = Context2D();

  // Draw something to initialize the backing store.
  DrawSomething();
  ASSERT_TRUE(context->HasBacking());
  ASSERT_TRUE(canvas.OriginClean());

  // Calling reset() on an untainted canvas preserves deferred clear.
  context->reset();
  EXPECT_TRUE(canvas.OriginClean());
  EXPECT_TRUE(context->HasBacking());
  EXPECT_TRUE(context->clear_frame());

  // Taint the canvas by drawing a cross-origin image.
  FakeImageSource cross_origin_source({
      .size = gfx::Size(10, 10),
      .would_taint_origin = true,
  });
  context->drawImage(&cross_origin_source, 0, 0, 10, 10, 0, 0, 10, 10,
                     ASSERT_NO_EXCEPTION);
  EXPECT_FALSE(canvas.OriginClean());
  EXPECT_FALSE(context->OriginClean());
  ASSERT_TRUE(context->HasBacking());
  EXPECT_TRUE(context->clear_frame());

  // Calling reset() on the tainted canvas must immediately flush the clear
  // canvas to the backing store so clear_frame() transitions to false.
  context->reset();

  EXPECT_FALSE(canvas.OriginClean());
  EXPECT_FALSE(context->OriginClean());
  EXPECT_TRUE(context->HasBacking());
  EXPECT_FALSE(context->clear_frame());
}

namespace {

class CallbackAnnotationAgentObserver final
    : public GarbageCollected<CallbackAnnotationAgentObserver>,
      public AnnotationAgentContainerImpl::Observer {
 public:
  explicit CallbackAnnotationAgentObserver(base::RepeatingClosure callback)
      : callback_(std::move(callback)) {}

  void WillPerformAttach() override { callback_.Run(); }

 private:
  base::RepeatingClosure callback_;
};

}  // namespace

// Tests for script running during canvas filter resolution. Resolving a CSS
// url() filter performs a synchronous style and layout update; the
// AnnotationAgentContainerImpl observer hook is called from within that update
// and stands in for page script (e.g. resetting a canvas or changing its
// filter).
class CanvasRenderingContext2DFilterReentrancyTest
    : public CanvasRenderingContext2DTest {
 protected:
  void SetUp() override {
    CanvasRenderingContext2DTest::SetUp();

    CreateContext(kNormalLatency);
    source_canvas_ =
        To<HTMLCanvasElement>(GetDocument().getElementById(AtomicString("d")));
    ASSERT_NE(source_canvas_, nullptr);
    CreateContext(
        kNormalLatency,
        CanvasContextCreationAttributesCore::WillReadFrequently::kUndefined,
        source_canvas_);
    SourceContext()->fillRect(0, 0, 10, 10);

    // Reference filters: `clean` does not taint, `taint` does (currentColor).
    Element* svg = GetDocument().CreateRawElement(html_names::kDivTag);
    svg->SetInnerHTMLWithoutTrustedTypes(
        "<svg><filter id='clean'><feFlood flood-color='#00ff00'/></filter>"
        "<filter id='taint'><feFlood flood-color='currentColor'/></filter>"
        "</svg>");
    GetDocument().body()->AppendChild(svg);
    UpdateAllLifecyclePhasesForTest();

    // A url() filter forces a style and layout update on every draw.
    SetFilter("url(#none)");

    container_ = AnnotationAgentContainerImpl::CreateIfNeeded(GetDocument());
    ASSERT_NE(container_, nullptr);
    observer_ = MakeGarbageCollected<CallbackAnnotationAgentObserver>(
        base::BindLambdaForTesting([this] { OnLayout(); }));
    container_->AddObserver(observer_);
  }

  void TearDown() override {
    if (container_) {
      container_->RemoveObserver(observer_);
    }
    observer_ = nullptr;
    container_ = nullptr;
    source_canvas_ = nullptr;
    CanvasRenderingContext2DTest::TearDown();
  }

  CanvasRenderingContext2D* SourceContext() const {
    return static_cast<CanvasRenderingContext2D*>(
        source_canvas_->RenderingContext());
  }

  // Runs `action` from within the `layout_pass`-th style and layout update
  // after this call.
  void RunDuringFilterResolution(base::OnceClosure action,
                                 int layout_pass = 1) {
    action_ = std::move(action);
    layouts_until_action_ = layout_pass;
    action_ran_ = false;
  }

  bool ActionRan() const { return action_ran_; }

  void SetFilter(const char* filter) {
    Context2D()->setFilter(
        GetScriptState(),
        MakeGarbageCollected<V8UnionCanvasFilterOrString>(filter));
  }

  // Same-size width assignments, which reset the canvas and its origin taint.
  void ResetDestination() {
    CanvasElement().setWidth(CanvasElement().width(), ASSERT_NO_EXCEPTION);
  }
  void ResetSource() {
    source_canvas_->setWidth(source_canvas_->width(), ASSERT_NO_EXCEPTION);
  }

  void DrawImageFromSource() {
    Context2D()->drawImage(source_canvas_.Get(), 0, 0, 10, 10, 0, 0, 10, 10,
                           ASSERT_NO_EXCEPTION);
  }

  void DrawMeshFromSource() {
    auto* vertices = MakeGarbageCollected<Mesh2DVertexBuffer>(
        base::MakeRefCounted<cc::RefCountedBuffer<SkPoint>>(
            std::vector<SkPoint>{{0, 0}, {100, 0}, {100, 100}, {0, 100}}));
    auto* uvs = MakeGarbageCollected<Mesh2DUVBuffer>(
        base::MakeRefCounted<cc::RefCountedBuffer<SkPoint>>(
            std::vector<SkPoint>{{0, 0}, {1, 0}, {1, 1}, {0, 1}}));
    auto* indices = MakeGarbageCollected<Mesh2DIndexBuffer>(
        base::MakeRefCounted<cc::RefCountedBuffer<uint16_t>>(
            std::vector<uint16_t>{0, 1, 2, 0, 2, 3}));
    Context2D()->drawMesh(
        vertices, uvs, indices,
        MakeGarbageCollected<V8CanvasImageSource>(source_canvas_.Get()),
        ASSERT_NO_EXCEPTION);
  }

  Persistent<HTMLCanvasElement> source_canvas_;

 private:
  void OnLayout() {
    if (!action_ || --layouts_until_action_ > 0) {
      return;
    }
    action_ran_ = true;
    std::move(action_).Run();
  }

  Persistent<AnnotationAgentContainerImpl> container_;
  Persistent<CallbackAnnotationAgentObserver> observer_;
  base::OnceClosure action_;
  int layouts_until_action_ = 0;
  bool action_ran_ = false;
};

INSTANTIATE_PAINT_TEST_SUITE_P(CanvasRenderingContext2DFilterReentrancyTest);

// drawImage with a tainted source must leave the canvas tainted if the
// destination is reset during filter resolution.
TEST_P(CanvasRenderingContext2DFilterReentrancyTest,
       DrawImageDestinationResetPreservesTaint) {
  source_canvas_->SetOriginTainted();

  RunDuringFilterResolution(
      base::BindLambdaForTesting([this] { ResetDestination(); }));
  DrawImageFromSource();
  ASSERT_TRUE(ActionRan());

  EXPECT_FALSE(CanvasElement().OriginClean());
}

// drawMesh with a tainted source must leave the canvas tainted if the
// destination is reset during filter resolution.
TEST_P(CanvasRenderingContext2DFilterReentrancyTest,
       DrawMeshDestinationResetPreservesTaint) {
  source_canvas_->SetOriginTainted();

  RunDuringFilterResolution(
      base::BindLambdaForTesting([this] { ResetDestination(); }));
  DrawMeshFromSource();
  ASSERT_TRUE(ActionRan());

  EXPECT_FALSE(CanvasElement().OriginClean());
}

// beginLayer with a tainting layer filter must leave the canvas tainted if the
// destination is reset while resolving the context filter. A CSS url() layer
// filter triggers its own (1st) style and layout update; the context filter
// resolution performs the 2nd.
TEST_P(CanvasRenderingContext2DFilterReentrancyTest,
       BeginLayerDestinationResetPreservesTaint) {
  ScopedCanvas2dLayersForTest layer_feature(/*enabled=*/true);
  BeginLayerOptions* options = BeginLayerOptions::Create();
  options->setFilter(
      MakeGarbageCollected<V8CanvasFilterInput>(String("url(#taint)")));

  RunDuringFilterResolution(
      base::BindLambdaForTesting([this] { ResetDestination(); }),
      /*layout_pass=*/2);
  Context2D()->beginLayer(GetScriptState(), options, ASSERT_NO_EXCEPTION);
  ASSERT_TRUE(ActionRan());
  Context2D()->endLayer(ASSERT_NO_EXCEPTION);

  EXPECT_FALSE(CanvasElement().OriginClean());
}

// The image is captured before filter resolution, so its taint is decided
// then: resetting a tainted source (making it origin-clean) during filter
// resolution must still taint the destination.
TEST_P(CanvasRenderingContext2DFilterReentrancyTest,
       DrawImageSourceResetPreservesTaint) {
  source_canvas_->SetOriginTainted();

  RunDuringFilterResolution(
      base::BindLambdaForTesting([this] { ResetSource(); }));
  DrawImageFromSource();
  ASSERT_TRUE(ActionRan());
  ASSERT_TRUE(source_canvas_->OriginClean());

  EXPECT_FALSE(CanvasElement().OriginClean());
}

// Conversely, tainting a clean source during filter resolution must not taint
// the destination: the drawn image was captured while the source was clean.
TEST_P(CanvasRenderingContext2DFilterReentrancyTest,
       DrawImageSourceTaintedDuringResolutionDoesNotTaint) {
  RunDuringFilterResolution(base::BindLambdaForTesting(
      [this] { source_canvas_->SetOriginTainted(); }));
  DrawImageFromSource();
  ASSERT_TRUE(ActionRan());
  ASSERT_FALSE(source_canvas_->OriginClean());

  EXPECT_TRUE(CanvasElement().OriginClean());
}

// A draw with an origin-clean source must not re-taint a previously tainted
// canvas that is reset during filter resolution: the reset discards the
// tainted content.
TEST_P(CanvasRenderingContext2DFilterReentrancyTest,
       CleanDrawImageDestinationResetClearsTaint) {
  // Taint the destination with an earlier draw, then make the source clean.
  source_canvas_->SetOriginTainted();
  DrawImageFromSource();
  ASSERT_FALSE(CanvasElement().OriginClean());
  ResetSource();
  SourceContext()->fillRect(0, 0, 10, 10);
  ASSERT_TRUE(source_canvas_->OriginClean());

  RunDuringFilterResolution(
      base::BindLambdaForTesting([this] { ResetDestination(); }));
  DrawImageFromSource();
  ASSERT_TRUE(ActionRan());

  EXPECT_TRUE(CanvasElement().OriginClean());
}

// The filter is resolved after the style and layout update, so its own taint
// (e.g. from secondary inputs) reflects changes made during that update:
// switching to a tainting filter taints the destination...
TEST_P(CanvasRenderingContext2DFilterReentrancyTest,
       FilterBecomesTaintingDuringResolutionTaints) {
  SetFilter("url(#clean)");

  RunDuringFilterResolution(
      base::BindLambdaForTesting([this] { SetFilter("url(#taint)"); }));
  DrawImageFromSource();
  ASSERT_TRUE(ActionRan());

  EXPECT_FALSE(CanvasElement().OriginClean());
}

// ...and switching away from a tainting filter does not.
TEST_P(CanvasRenderingContext2DFilterReentrancyTest,
       FilterBecomesCleanDuringResolutionDoesNotTaint) {
  SetFilter("url(#taint)");

  RunDuringFilterResolution(
      base::BindLambdaForTesting([this] { SetFilter("url(#clean)"); }));
  DrawImageFromSource();
  ASSERT_TRUE(ActionRan());

  EXPECT_TRUE(CanvasElement().OriginClean());
}

namespace {

class FakeTaintingWebMediaPlayer : public EmptyWebMediaPlayer {
 public:
  explicit FakeTaintingWebMediaPlayer(bool would_taint_origin)
      : would_taint_origin_(would_taint_origin) {}

  bool HasAvailableVideoFrame() const override { return true; }
  gfx::Size NaturalSize() const override { return gfx::Size(10, 10); }
  bool WouldTaintOrigin() const override { return would_taint_origin_; }

 private:
  bool would_taint_origin_;
};

class VideoTaintTestWebFrameClient
    : public frame_test_helpers::TestWebFrameClient {
 public:
  void SetWouldTaintOrigin(bool would_taint_origin) {
    would_taint_origin_ = would_taint_origin;
  }

  std::unique_ptr<WebMediaPlayer> CreateMediaPlayer(
      const WebMediaPlayerSource&,
      WebMediaPlayerClient*,
      MediaInspectorContext*,
      WebMediaPlayerEncryptedMediaClient*,
      WebContentDecryptionModule*,
      const WebString& sink_id,
      const cc::LayerTreeSettings* settings,
      scoped_refptr<base::TaskRunner> compositor_worker_task_runner) override {
    return std::make_unique<FakeTaintingWebMediaPlayer>(would_taint_origin_);
  }

 private:
  bool would_taint_origin_ = false;
};

}  // namespace

class CanvasRenderingContext2DVideoTaintTest
    : public CanvasRenderingContext2DTest {
 protected:
  frame_test_helpers::TestWebFrameClient* GetWebFrameClient() override {
    return &frame_client_;
  }

  HTMLVideoElement* CreateDataUrlVideo(bool would_taint_origin) {
    frame_client_.SetWouldTaintOrigin(would_taint_origin);
    auto* video = MakeGarbageCollected<HTMLVideoElement>(GetDocument());
    GetDocument().body()->appendChild(video);
    video->SetSrc(AtomicString("data:video/webm,"));
    test::RunPendingTasks();
    return video;
  }

 private:
  VideoTaintTestWebFrameClient frame_client_;
};

INSTANTIATE_PAINT_TEST_SUITE_P(CanvasRenderingContext2DVideoTaintTest);

// Regression test for crbug.com/590196194: a data: URL in video.currentSrc
// must not bypass the WebMediaPlayer's origin taint check when drawing or
// creating a pattern from an HTMLVideoElement.
TEST_P(CanvasRenderingContext2DVideoTaintTest,
       DataUrlCurrentSrcDoesNotBypassTaintedVideoPlayer) {
  CreateContext();
  HTMLVideoElement* video = CreateDataUrlVideo(/*would_taint_origin=*/true);
  ASSERT_TRUE(video->currentSrc().ProtocolIsData());
  ASSERT_TRUE(video->WouldTaintOrigin());

  CanvasPattern* pattern =
      Context2D()->createPattern(video, "repeat", ASSERT_NO_EXCEPTION);
  ASSERT_NE(pattern, nullptr);
  EXPECT_FALSE(pattern->OriginClean());

  ASSERT_TRUE(CanvasElement().OriginClean());
  Context2D()->drawImage(video, 0, 0, 10, 10, 0, 0, 10, 10,
                         ASSERT_NO_EXCEPTION);
  EXPECT_FALSE(CanvasElement().OriginClean());
}

TEST_P(CanvasRenderingContext2DVideoTaintTest,
       UntaintedDataUrlVideoRemainsOriginClean) {
  CreateContext();
  HTMLVideoElement* video = CreateDataUrlVideo(/*would_taint_origin=*/false);
  ASSERT_TRUE(video->currentSrc().ProtocolIsData());
  ASSERT_FALSE(video->WouldTaintOrigin());

  CanvasPattern* pattern =
      Context2D()->createPattern(video, "repeat", ASSERT_NO_EXCEPTION);
  ASSERT_NE(pattern, nullptr);
  EXPECT_TRUE(pattern->OriginClean());

  Context2D()->drawImage(video, 0, 0, 10, 10, 0, 0, 10, 10,
                         ASSERT_NO_EXCEPTION);
  EXPECT_TRUE(CanvasElement().OriginClean());
}

namespace {

gfx::RectF SerializeCanvasAXBounds(AXObjectCacheImpl& cache, Element* element) {
  AXObject* ax_obj = cache.Get(element);
  CHECK(ax_obj);
  ui::AXNodeData data;
  ScopedFreezeAXCache freeze(cache);
  ax_obj->Serialize(&data, ui::kAXModeComplete);
  return data.relative_bounds.bounds;
}

void DrawFocusRect(CanvasRenderingContext2D* ctx,
                   Element* el,
                   double x,
                   double y,
                   double w,
                   double h) {
  ctx->beginPath();
  ctx->rect(x, y, w, h);
  ctx->drawFocusIfNeeded(el);
}

}  // namespace

template <bool Enabled>
struct WithCanvasAsyncActionsFeature {
  WithCanvasAsyncActionsFeature() {
    if constexpr (Enabled) {
      feature_list.InitAndEnableFeature(::features::kAccessibilityAsyncActions);
    } else {
      feature_list.InitAndDisableFeature(
          ::features::kAccessibilityAsyncActions);
    }
  }
  base::test::ScopedFeatureList feature_list;
};

class CanvasRenderingContext2DAsyncActionsTest
    : private WithCanvasAsyncActionsFeature<true>,
      public CanvasRenderingContext2DTest {};

INSTANTIATE_PAINT_TEST_SUITE_P(CanvasRenderingContext2DAsyncActionsTest);

class CanvasRenderingContext2DAsyncActionsDisabledTest
    : private WithCanvasAsyncActionsFeature<false>,
      public CanvasRenderingContext2DTest {};

INSTANTIATE_PAINT_TEST_SUITE_P(
    CanvasRenderingContext2DAsyncActionsDisabledTest);

TEST_P(CanvasRenderingContext2DAsyncActionsTest,
       DrawFocusIfNeededDefersAccessibilityBoundsUntilLayoutClean) {
  CreateContext();
  auto* button = GetDocument().CreateRawElement(html_names::kButtonTag);
  CanvasElement().appendChild(button);
  AXContext ax_context(GetDocument(), ui::kAXModeComplete);
  auto* cache = To<AXObjectCacheImpl>(GetDocument().ExistingAXObjectCache());
  ASSERT_TRUE(cache);
  UpdateAllLifecyclePhasesForTest();

  Element* dynamic_button = nullptr;
  RunInTask(base::BindLambdaForTesting([&] {
    GetDocument().body()->SetInlineStyleProperty(CSSPropertyID::kMarginTop,
                                                 "12px");
    CanvasElement().SetInlineStyleProperty(CSSPropertyID::kBorderLeftWidth,
                                           "4px");
    CanvasElement().SetInlineStyleProperty(CSSPropertyID::kBorderLeftStyle,
                                           "solid");
    CanvasElement().SetInlineStyleProperty(CSSPropertyID::kPaddingTop, "6px");
    ASSERT_TRUE(GetDocument().NeedsLayoutTreeUpdate());
    DrawFocusRect(Context2D(), button, 1, 2, 3, 4);
    DrawFocusRect(Context2D(), button, 15, 25, 40, 20);
    dynamic_button = GetDocument().CreateRawElement(html_names::kButtonTag);
    CanvasElement().appendChild(dynamic_button);
    DrawFocusRect(Context2D(), dynamic_button, 30, 40, 25, 15);
    EXPECT_TRUE(GetDocument().NeedsLayoutTreeUpdate());
  }));

  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(GetDocument().NeedsLayoutTreeUpdate());
  EXPECT_FALSE(cache->IsDirty());
  EXPECT_EQ(gfx::RectF(15 + 4, 25 + 6, 40, 20),
            SerializeCanvasAXBounds(*cache, button));
  EXPECT_EQ(gfx::RectF(30 + 4, 40 + 6, 25, 15),
            SerializeCanvasAXBounds(*cache, dynamic_button));
}

TEST_P(CanvasRenderingContext2DAsyncActionsTest,
       DrawFocusIfNeededClearsBoundsOnRemoveOrMoveOutOfCanvas) {
  CreateContext();
  auto* button = GetDocument().CreateRawElement(html_names::kButtonTag);
  CanvasElement().appendChild(button);
  AXContext ax_context(GetDocument(), ui::kAXModeComplete);
  auto* cache = To<AXObjectCacheImpl>(GetDocument().ExistingAXObjectCache());
  ASSERT_TRUE(cache);
  UpdateAllLifecyclePhasesForTest();

  // Case 1: Removing the fallback element while an update is queued (or after
  // it applied) and re-inserting it into the same <canvas> must not restore
  // stale canvas bounds.
  RunInTask(base::BindLambdaForTesting([&] {
    GetDocument().body()->SetInlineStyleProperty(CSSPropertyID::kMarginTop,
                                                 "8px");
    DrawFocusRect(Context2D(), button, 5, 5, 20, 10);
  }));
  button->remove();
  UpdateAllLifecyclePhasesForTest();
  CanvasElement().appendChild(button);
  UpdateAllLifecyclePhasesForTest();
  AXObject* ax_button = cache->Get(button);
  ASSERT_TRUE(ax_button);
  EXPECT_EQ(std::nullopt,
            cache->GetCanvasElementBounds(ax_button->AXObjectID()));

  // Case 2: Moving the fallback element out of <canvas> and placing <canvas>
  // inside it must clear the stored bounds so no offset-container cycle forms.
  RunInTask(base::BindLambdaForTesting(
      [&] { DrawFocusRect(Context2D(), button, 10, 15, 30, 20); }));
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(
      cache->GetCanvasElementBounds(ax_button->AXObjectID()).has_value());

  GetDocument().body()->appendChild(button);
  button->SetInlineStyleProperty(CSSPropertyID::kPosition, "relative");
  button->appendChild(&CanvasElement());
  UpdateAllLifecyclePhasesForTest();
  ax_button = cache->Get(button);
  ASSERT_TRUE(ax_button);
  EXPECT_EQ(std::nullopt,
            cache->GetCanvasElementBounds(ax_button->AXObjectID()));
}

TEST_P(CanvasRenderingContext2DAsyncActionsTest,
       DrawFocusIfNeededSkipsDirtyingWhenBoundsUnchanged) {
  CreateContext();
  auto* button = GetDocument().CreateRawElement(html_names::kButtonTag);
  CanvasElement().appendChild(button);
  AXContext ax_context(GetDocument(), ui::kAXModeComplete);
  auto* cache = To<AXObjectCacheImpl>(GetDocument().ExistingAXObjectCache());
  ASSERT_TRUE(cache);
  UpdateAllLifecyclePhasesForTest();

  RunInTask(base::BindLambdaForTesting(
      [&] { DrawFocusRect(Context2D(), button, 10, 20, 30, 40); }));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(gfx::RectF(10, 20, 30, 40),
            SerializeCanvasAXBounds(*cache, button));

  // Clear pending serialization objects, then call drawFocusIfNeeded with the
  // exact same bounds: HandleCanvasObjectBoundsChangedWithCleanLayout() should
  // not mark the fallback element or <canvas> dirty again.
  cache->ResetSerializer();
  ASSERT_FALSE(cache->HasObjectsPendingSerialization());

  RunInTask(base::BindLambdaForTesting(
      [&] { DrawFocusRect(Context2D(), button, 10, 20, 30, 40); }));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_FALSE(cache->HasObjectsPendingSerialization());

  // Changing the bounds must still mark the fallback element dirty.
  RunInTask(base::BindLambdaForTesting(
      [&] { DrawFocusRect(Context2D(), button, 20, 30, 40, 50); }));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(cache->HasObjectsPendingSerialization());
  EXPECT_EQ(gfx::RectF(20, 30, 40, 50),
            SerializeCanvasAXBounds(*cache, button));

  // If the canvas becomes display:none while a new rect B is drawn,
  // last_applied must reset so redrawing the earlier rect A after the canvas
  // returns still marks the fallback element dirty.
  CanvasElement().SetInlineStyleProperty(CSSPropertyID::kDisplay, "none");
  RunInTask(base::BindLambdaForTesting(
      [&] { DrawFocusRect(Context2D(), button, 5, 6, 7, 8); }));
  UpdateAllLifecyclePhasesForTest();

  CanvasElement().RemoveInlineStyleProperty(CSSPropertyID::kDisplay);
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(gfx::RectF(5, 6, 7, 8), SerializeCanvasAXBounds(*cache, button));

  cache->ResetSerializer();
  ASSERT_FALSE(cache->HasObjectsPendingSerialization());
  RunInTask(base::BindLambdaForTesting(
      [&] { DrawFocusRect(Context2D(), button, 20, 30, 40, 50); }));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_TRUE(cache->HasObjectsPendingSerialization());
  EXPECT_EQ(gfx::RectF(20, 30, 40, 50),
            SerializeCanvasAXBounds(*cache, button));
}

TEST_P(CanvasRenderingContext2DAsyncActionsDisabledTest,
       DrawFocusIfNeededKillSwitchFallsBackSynchronously) {
  CreateContext();
  auto* button = GetDocument().CreateRawElement(html_names::kButtonTag);
  CanvasElement().appendChild(button);
  AXContext ax_context(GetDocument(), ui::kAXModeComplete);
  auto* cache = To<AXObjectCacheImpl>(GetDocument().ExistingAXObjectCache());
  ASSERT_TRUE(cache);
  UpdateAllLifecyclePhasesForTest();

  RunInTask(base::BindLambdaForTesting([&] {
    GetDocument().body()->SetInlineStyleProperty(CSSPropertyID::kMarginTop,
                                                 "8px");
    ASSERT_TRUE(GetDocument().NeedsLayoutTreeUpdate());
    DrawFocusRect(Context2D(), button, 12, 18, 36, 22);
    EXPECT_FALSE(GetDocument().NeedsLayoutTreeUpdate());
    EXPECT_FALSE(cache->IsDirty());
  }));
  UpdateAllLifecyclePhasesForTest();
  EXPECT_EQ(gfx::RectF(12, 18, 36, 22),
            SerializeCanvasAXBounds(*cache, button));
}

namespace {

// A `URLLoader` that synchronously fails asynchronous requests and invokes a
// test-provided callback to exercise re-entrant canvas mutation during font
// loading.
class SyncFailingURLLoader final : public URLLoader {
 public:
  explicit SyncFailingURLLoader(base::RepeatingClosure on_load)
      : on_load_(std::move(on_load)) {}

  void LoadAsynchronously(
      std::unique_ptr<network::ResourceRequest> request,
      scoped_refptr<const SecurityOrigin> /*top_frame_origin*/,
      bool /*no_mime_sniffing*/,
      std::unique_ptr<ResourceLoadInfoNotifierWrapper>
      /*resource_load_info_notifier_wrapper*/,
      CodeCacheHost* /*code_cache_host*/,
      bool /*should_fetch_code_cache*/,
      URLLoaderClient* client) override {
    const WebURL url(KURL(request->url));
    // `ResourceLoader::HandleError()` destroys `this` synchronously inside
    // `DidFail()`, so move the callback to a local before calling `DidFail()`.
    base::RepeatingClosure on_load = std::move(on_load_);
    client->DidFail(WebURLError(net::ERR_ABORTED, url), base::TimeTicks::Now(),
                    0, 0, 0);
    if (on_load) {
      on_load.Run();
    }
  }

 private:
  base::RepeatingClosure on_load_;
};

class FontReentrancyWebFrameClient final
    : public frame_test_helpers::TestWebFrameClient {
 public:
  void SetOnLoad(base::RepeatingClosure on_load) {
    on_load_ = std::move(on_load);
  }

  std::unique_ptr<URLLoader> CreateURLLoaderForTesting() override {
    return std::make_unique<SyncFailingURLLoader>(on_load_);
  }

 private:
  base::RepeatingClosure on_load_;
};

// Tests for re-entrant canvas mutations during font loads triggered by
// `fillText()`. Uses `SyncFailingURLLoader` to run a callback when a remote
// font load starts during text shaping.
class CanvasRenderingContext2DFontReentrancyTest
    : public CanvasRenderingContext2DTest {
 protected:
  frame_test_helpers::TestWebFrameClient* GetWebFrameClient() override {
    return &web_frame_client_;
  }

  void SetUp() override {
    CanvasRenderingContext2DTest::SetUp();
    CreateContext();
    // Register a remote 'TestFont' face that only loads when shaping 'a'.
    AddRemoteFontFace("url('https://example.test/font1.woff2')");
    Context2D()->setFont("10px TestFont, sans-serif");
    UpdateAllLifecyclePhasesForTest();
  }

  void TearDown() override {
    web_frame_client_.SetOnLoad(base::NullCallback());
    CanvasRenderingContext2DTest::TearDown();
  }

  // Adds a remote 'TestFont' face restricted to 'a' (U+0061) so `PrimaryFont()`
  // resolves to the fallback font and loading starts during text shaping.
  void AddRemoteFontFace(const String& source_css) {
    ScriptState* script_state = GetScriptState();
    ScriptState::Scope scope(script_state);
    auto* source =
        MakeGarbageCollected<V8UnionArrayBufferOrArrayBufferViewOrString>(
            source_css);
    auto* descriptors = FontFaceDescriptors::Create();
    descriptors->setUnicodeRange("U+0061");
    FontFace* face = FontFace::Create(
        GetExecutionContext(), AtomicString("TestFont"), source, descriptors);
    FontFaceSetDocument::From(GetDocument())
        ->addForBinding(script_state, face, ASSERT_NO_EXCEPTION);
  }

  void SetOnFontLoad(base::RepeatingClosure action) {
    font_load_count_ = 0;
    web_frame_client_.SetOnLoad(
        base::BindLambdaForTesting([this, action = std::move(action)] {
          ++font_load_count_;
          if (action) {
            action.Run();
          }
        }));
  }

  wtf_size_t FontLoadCount() const { return font_load_count_; }

 private:
  FontReentrancyWebFrameClient web_frame_client_;
  wtf_size_t font_load_count_ = 0;
};

INSTANTIATE_PAINT_TEST_SUITE_P(CanvasRenderingContext2DFontReentrancyTest);

TEST_P(CanvasRenderingContext2DFontReentrancyTest,
       ResizeToZeroDuringMeasurement) {
  // No recorder exists before `fillText()`, so seeing one in the callback
  // proves the font load ran after `GetOrCreatePaintCanvas()` (during
  // measurement).
  ASSERT_EQ(Context2D()->Recorder(), nullptr);
  SetOnFontLoad(base::BindLambdaForTesting([this] {
    EXPECT_NE(Context2D()->Recorder(), nullptr);
    CanvasElement().setWidth(0, ASSERT_NO_EXCEPTION);
  }));

  Context2D()->fillText("aaaa", 0, 20, /*max_width=*/4);

  EXPECT_EQ(FontLoadCount(), 1u);
  EXPECT_EQ(Context2D()->Recorder(), nullptr);
}

TEST_P(CanvasRenderingContext2DFontReentrancyTest,
       ResizeToNonZeroDuringMeasurement) {
  // Confirm the load runs after `GetOrCreatePaintCanvas()` so `setWidth()`
  // resets a live recorder during measurement.
  ASSERT_EQ(Context2D()->Recorder(), nullptr);
  SetOnFontLoad(base::BindLambdaForTesting([this] {
    EXPECT_NE(Context2D()->Recorder(), nullptr);
    CanvasElement().setWidth(64, ASSERT_NO_EXCEPTION);
  }));

  Context2D()->fillText("aaaa", 0, 20, /*max_width=*/4);

  EXPECT_EQ(FontLoadCount(), 1u);
  EXPECT_EQ(CanvasElement().width(), 64u);
  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(PaintOpIs<SaveOp>(), PaintOpIs<ScaleOp>(),
                                      PaintOpIs<DrawTextBlobOp>(),
                                      PaintOpIs<RestoreOp>())));
}

TEST_P(CanvasRenderingContext2DFontReentrancyTest,
       StateRestoreDuringMeasurementCapturesUpdatedTransform) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(::features::kAccessibilityCanvas);
  AXContext ax_context(GetDocument(), ui::kAXModeComplete);
  UpdateAllLifecyclePhasesForTest();
  ASSERT_TRUE(CanvasElement().ShouldCaptureRenderedText());

  // Push a translated state before `fillText()` and pop it during measurement
  // so `GetState()` returns a different state object than before measurement.
  Context2D()->save();
  Context2D()->translate(150, 0);
  SetOnFontLoad(base::BindLambdaForTesting(
      [this] { Context2D()->restore(ASSERT_NO_EXCEPTION); }));

  Context2D()->fillText("aaaa", 0, 20);
  EXPECT_EQ(FontLoadCount(), 1u);

  HTMLCanvasAccessibilityManager* manager =
      CanvasElement().GetAccessibilityManagerForTesting();
  ASSERT_NE(manager, nullptr);
  manager->UpdateAnnotation();
  EXPECT_EQ(manager->CanvasAnnotation(), "aaaa");

  // Verify the recorded text bounds used the post-`restore()` identity
  // transform (near x = 0) rather than the pre-measurement `translate(150, 0)`.
  Context2D()->clearRect(0, 0, 100, 50);
  manager->UpdateAnnotation();
  EXPECT_TRUE(manager->CanvasAnnotation().empty());
}

TEST_P(CanvasRenderingContext2DFontReentrancyTest,
       SecondFontFaceAddedDuringMeasurementDoesNotTriggerSecondLoad) {
  // Add a second face mid-shaping to verify `DrawTextInternal()` shapes only
  // once and does not shape again inside `Draw()`.
  SetOnFontLoad(base::BindLambdaForTesting([this] {
    if (FontLoadCount() == 1u) {
      AddRemoteFontFace("url('https://example.test/font2.woff2')");
    }
  }));

  Context2D()->fillText("aaaa", 0, 20, /*max_width=*/4);

  EXPECT_EQ(FontLoadCount(), 1u);

  // Verify the second face is live and loads on a subsequent `fillText()`.
  Context2D()->fillText("aaaa", 0, 20, /*max_width=*/4);
  EXPECT_EQ(FontLoadCount(), 2u);
}

TEST_P(CanvasRenderingContext2DTest, FillTextWithBidiOverride) {
  CreateContext();
  CanvasElement().setAttribute(
      html_names::kStyleAttr,
      AtomicString("unicode-bidi: bidi-override; direction: rtl"));
  UpdateAllLifecyclePhasesForTest();

  // Use x = 100 so RTL right-aligned text stays inside the canvas clip bounds.
  Context2D()->fillText("abc", 100, 20);

  EXPECT_THAT(Context2D()->FlushCanvas(FlushReason::kOther),
              Optional(RecordedOpsAre(PaintOpIs<DrawTextBlobOp>())));
}

}  // namespace
}  // namespace blink
