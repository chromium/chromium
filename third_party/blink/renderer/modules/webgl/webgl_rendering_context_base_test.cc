// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/webgl/webgl_rendering_context_base.h"

#include <array>
#include <cstring>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/compiler_specific.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "cc/layers/layer.h"
#include "components/ukm/test_ukm_recorder.h"
#include "components/viz/common/resources/release_callback.h"
#include "components/viz/common/resources/transferable_resource.h"
#include "components/viz/test/test_context_provider.h"
#include "gpu/command_buffer/client/shared_image_interface.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/command_buffer/common/sync_token.h"
#include "gpu/config/gpu_driver_bug_workaround_type.h"
#include "gpu/config/gpu_finch_features.h"
#include "media/base/video_frame.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/page/page_visibility_state.mojom-blink.h"
#include "third_party/blink/public/platform/scheduler/test/renderer_scheduler_test_support.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_node_ids.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_context_creation_attributes_core.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_performance_monitor.h"
#include "third_party/blink/renderer/core/html/canvas/canvas_rendering_context.h"
#include "third_party/blink/renderer/core/html/canvas/html_canvas_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/imagebitmap/image_bitmap.h"
#include "third_party/blink/renderer/core/offscreencanvas/offscreen_canvas.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/testing/dummy_page_holder.h"
#include "third_party/blink/renderer/core/workers/worker_thread_test_helper.h"
#include "third_party/blink/renderer/modules/canvas/imagebitmap/image_bitmap_rendering_context.h"
#include "third_party/blink/renderer/modules/webgl/webgl2_rendering_context_base.h"
#include "third_party/blink/renderer/modules/webgl/webgl_framebuffer.h"
#include "third_party/blink/renderer/modules/webgl/webgl_program.h"
#include "third_party/blink/renderer/modules/webgl/webgl_rendering_context.h"
#include "third_party/blink/renderer/modules/webgl/webgl_texture.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/graphics/accelerated_static_bitmap_image.h"
#include "third_party/blink/renderer/platform/graphics/exported_canvas_resource.h"
#include "third_party/blink/renderer/platform/graphics/gpu/drawing_buffer_test_helpers.h"
#include "third_party/blink/renderer/platform/graphics/gpu/shared_gpu_context.h"
#include "third_party/blink/renderer/platform/graphics/image_orientation.h"
#include "third_party/blink/renderer/platform/graphics/skia/skia_utils.h"
#include "third_party/blink/renderer/platform/graphics/test/gpu_compositing_test_platform.h"
#include "third_party/blink/renderer/platform/graphics/test/gpu_test_utils.h"
#include "third_party/blink/renderer/platform/graphics/test/test_webgraphics_shared_image_interface_provider.h"
#include "third_party/blink/renderer/platform/graphics/unaccelerated_static_bitmap_image.h"
#include "third_party/blink/renderer/platform/graphics/web_graphics_context_3d_video_frame_pool.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/testing/layer_tree_host_embedder.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "ui/gfx/hdr_metadata.h"
#include "v8/include/cppgc/common.h"
#include "v8/include/v8-cppgc.h"

namespace blink {

namespace {

class MockGLES2Interface : public GLES2InterfaceForTests {
 public:
  MOCK_METHOD(void, Clear, (GLbitfield), (override));
  MOCK_METHOD(void, EndSharedImageAccessDirectCHROMIUM, (GLuint), (override));
  MOCK_METHOD(void,
              ReadPixels,
              (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*),
              (override));

  GLuint CreateProgram() override { return ++next_program_id_; }
  void GetProgramiv(GLuint program, GLenum pname, GLint* params) override {
    if (pname == GL_LINK_STATUS) {
      *params = GL_TRUE;
      return;
    }
    GLES2InterfaceForTests::GetProgramiv(program, pname, params);
  }

  void TexImage2D(GLenum target,
                  GLint level,
                  GLint internalformat,
                  GLsizei width,
                  GLsizei height,
                  GLint border,
                  GLenum format,
                  GLenum type,
                  const void* pixels) override {
    GLES2InterfaceForTests::TexImage2D(target, level, internalformat, width,
                                       height, border, format, type, pixels);
    last_tex_image_size_ = gfx::Size(width, height);
    last_tex_image_had_pixels_ = pixels != nullptr;
    last_tex_image_bitmap_.reset();
    if (pixels && format == GL_RGBA && type == GL_UNSIGNED_BYTE && width > 0 &&
        height > 0) {
      const SkImageInfo info = SkImageInfo::Make(
          width, height, kRGBA_8888_SkColorType, kUnpremul_SkAlphaType);
      last_tex_image_bitmap_.allocPixels(info);
      last_tex_image_bitmap_.writePixels(
          SkPixmap(info, pixels, info.minRowBytes()));
    }
  }

  gfx::Size LastTexImageSize() const { return last_tex_image_size_; }
  bool LastTexImageHadPixels() const { return last_tex_image_had_pixels_; }
  std::array<uint8_t, 4> LastTexImageRgbaAt(int x, int y) const {
    std::array<uint8_t, 4> rgba = {};
    const SkImageInfo pixel_info =
        SkImageInfo::Make(1, 1, kRGBA_8888_SkColorType, kUnpremul_SkAlphaType);
    CHECK(last_tex_image_bitmap_.readPixels(
        SkPixmap(pixel_info, rgba.data(), pixel_info.minRowBytes()), x, y));
    return rgba;
  }

 private:
  GLuint next_program_id_ = 0;
  gfx::Size last_tex_image_size_;
  bool last_tex_image_had_pixels_ = false;
  SkBitmap last_tex_image_bitmap_;
};

class WebGLTestPlatform : public GpuCompositingTestPlatform {
 public:
  std::unique_ptr<WebGraphicsContext3DProvider>
  CreateWebGLGraphicsContextProvider(
      bool prefer_low_power_gpu,
      bool fail_if_major_performance_caveat,
      Platform::WebGLContextType context_type,
      const WebURL& document_url,
      Platform::WebGLContextInfo* gl_info,
      Platform::GraphicsContextThread context_thread) override {
    if (gl_info) {
      gl_info->using_gpu_compositing = !IsGpuCompositingDisabled();
    }
    return std::make_unique<WebGraphicsContext3DProviderForTests>(
        std::make_unique<testing::NiceMock<MockGLES2Interface>>());
  }
};

class CountingEventListener final : public NativeEventListener {
 public:
  explicit CountingEventListener(bool prevent_default)
      : prevent_default_(prevent_default) {}

  void Invoke(ExecutionContext*, Event* event) override {
    ++count_;
    if (prevent_default_) {
      event->preventDefault();
    }
  }

  int Count() const { return count_; }

 private:
  const bool prevent_default_;
  int count_ = 0;
};

void DrawToWebGLContext(WebGLRenderingContextBase* context) {
  WebGLProgram* program = context->createProgram();
  ASSERT_NE(program, nullptr);
  context->linkProgram(program);
  context->useProgram(program);
  context->drawArrays(GL_POINTS, 0, 1);
}

}  // namespace

class WebGLRenderingContextBaseTest : public testing::Test {
 protected:
  // Initialize features before `task_environment_` starts ThreadPool threads.
  WebGLRenderingContextBaseTest()
      : WebGLRenderingContextBaseTest(
            {blink::features::kWebGLDiscardBackBuffer,
             ::features::kWebGLDeleteBuffersInBackground},
            {}) {}

  WebGLRenderingContextBaseTest(
      const std::vector<base::test::FeatureRef>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features)
      : feature_list_(enabled_features, disabled_features) {}

  void SetUp() override {
    test_context_provider_ = viz::TestContextProvider::CreateRaster();
    InitializeSharedGpuContext(test_context_provider_.get());

    page_holder_ = std::make_unique<DummyPageHolder>(gfx::Size(800, 600));
    page_holder_->GetDocument()
        .documentElement()
        ->SetInnerHTMLWithoutTrustedTypes(
            "<body><canvas id='c' width='100' height='100'></canvas></body>");
    canvas_ = To<HTMLCanvasElement>(
        page_holder_->GetDocument().getElementById(AtomicString("c")));
    ASSERT_NE(canvas_, nullptr);
  }

  void TearDown() override {
    CanvasRenderingContext::GetCanvasPerformanceMonitor().ResetForTesting();
    canvas_ = nullptr;
    page_holder_.reset();
    SharedGpuContext::Reset();
  }

  WebGLRenderingContextBase* CreateWebGLContext(
      const CanvasContextCreationAttributesCore& attrs) {
    auto* webgl =
        DynamicTo<WebGLRenderingContextBase>(canvas_->GetCanvasRenderingContext(
            page_holder_->GetDocument().GetExecutionContext(), "webgl", attrs));
    if (!webgl) {
      return nullptr;
    }
    // Present once so contents_changed_ is cleared and hiding discards buffers.
    viz::TransferableResource resource;
    viz::ReleaseCallback release_callback;
    if (webgl->GetDrawingBuffer()->PrepareTransferableResource(
            &resource, &release_callback) &&
        release_callback) {
      std::move(release_callback).Run(gpu::SyncToken(), /*is_lost=*/false);
    }
    return webgl;
  }

  void SetPageHidden(bool hidden) {
    page_holder_->GetDocument().GetPage()->SetVisibilityState(
        hidden ? mojom::blink::PageVisibilityState::kHidden
               : mojom::blink::PageVisibilityState::kVisible,
        /*is_initial_state=*/false);
  }

  static GLES2InterfaceForTests* ContextGL(WebGLRenderingContextBase* gl_ctx) {
    return static_cast<GLES2InterfaceForTests*>(
        gl_ctx->GetDrawingBuffer()->ContextGL());
  }

  static SharedImageInterfaceForTests* SII(WebGLRenderingContextBase* gl_ctx) {
    return static_cast<SharedImageInterfaceForTests*>(
        gl_ctx->SharedImageInterface());
  }

  // Before the task environment because it does not support getting destructed
  // concurrently to base::Feature accesses.
  base::test::ScopedFeatureList feature_list_;
  test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  ScopedTestingPlatformSupport<WebGLTestPlatform> platform_;
  scoped_refptr<viz::TestContextProvider> test_context_provider_;
  std::unique_ptr<DummyPageHolder> page_holder_;
  Persistent<HTMLCanvasElement> canvas_;
};

// Regression test for crbug.com/514593915: when EnsureBuffers() fails while
// hidden, same-turn clear (with RGB emulation), copyTexImage2D, resize, and
// snapshot calls unwind cleanly without re-entrant destruction, dispatch a
// single webglcontextlost, and auto-recover once visible.
TEST_F(WebGLRenderingContextBaseTest,
       EnsureBuffersFailureUnwindsAndAutoRecovers) {
  auto* lost_listener =
      MakeGarbageCollected<CountingEventListener>(/*prevent_default=*/true);
  auto* restored_listener =
      MakeGarbageCollected<CountingEventListener>(/*prevent_default=*/false);
  canvas_->addEventListener(event_type_names::kWebglcontextlost, lost_listener);
  canvas_->addEventListener(event_type_names::kWebglcontextrestored,
                            restored_listener);

  CanvasContextCreationAttributesCore attrs;
  attrs.alpha = false;
  attrs.depth = true;
  attrs.stencil = true;
  attrs.preserve_drawing_buffer = false;
  WebGLRenderingContextBase* gl_ctx = CreateWebGLContext(attrs);
  ASSERT_NE(gl_ctx, nullptr);

  WebGLTexture* tex = gl_ctx->createTexture();
  ASSERT_NE(tex, nullptr);
  gl_ctx->bindTexture(GL_TEXTURE_2D, tex);

  SetPageHidden(true);
  // Fail on the second CheckFramebufferStatus call
  // (EnsureMSAADepthStencilBuffers after EnsureBackColorBuffer succeeds).
  ContextGL(gl_ctx)->SetFramebufferStatus(0, /*fail_on_nth_call=*/2);

  scheduler::GetSingleThreadTaskRunnerForTesting()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&]() {
        gl_ctx->clear(GL_COLOR_BUFFER_BIT);
        gl_ctx->copyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 0, 0, 10, 10, 0);
        canvas_->SetSize(gfx::Size(200, 200));
        CanvasRenderingContext* rendering_ctx = gl_ctx;
        EXPECT_EQ(nullptr,
                  rendering_ctx->PaintRenderingResultsToSnapshot(kFrontBuffer));
        // Context loss is posted rather than executed re-entrantly mid-call.
        EXPECT_FALSE(gl_ctx->isContextLost());
      }));
  test::RunPendingTasks();

  EXPECT_TRUE(gl_ctx->isContextLost());
  EXPECT_EQ(1, lost_listener->Count());

  SetPageHidden(false);
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(1, restored_listener->Count());
  EXPECT_FALSE(gl_ctx->isContextLost());
}

// Verifies that gl.bindFramebuffer(gl.FRAMEBUFFER, null) still unbinds a user
// WebGLFramebuffer when EnsureBuffers() fails, and that an earlier context loss
// running ahead of the posted task does not synthesize GL_INVALID_OPERATION.
TEST_F(WebGLRenderingContextBaseTest,
       BindDefaultFramebufferFailureUnbindsUserFboAndSkipsDuplicateLoss) {
  auto* lost_listener =
      MakeGarbageCollected<CountingEventListener>(/*prevent_default=*/false);
  canvas_->addEventListener(event_type_names::kWebglcontextlost, lost_listener);

  CanvasContextCreationAttributesCore attrs;
  attrs.depth = true;
  attrs.preserve_drawing_buffer = false;
  WebGLRenderingContextBase* gl_ctx = CreateWebGLContext(attrs);
  ASSERT_NE(gl_ctx, nullptr);

  WebGLFramebuffer* user_fbo = gl_ctx->createFramebuffer();
  ASSERT_NE(user_fbo, nullptr);
  const GLuint user_fbo_id = user_fbo->Object();

  SetPageHidden(true);
  gl_ctx->bindFramebuffer(GL_FRAMEBUFFER, user_fbo);
  GLES2InterfaceForTests* gl = ContextGL(gl_ctx);
  SII(gl_ctx)->SetFailSharedImageCreation(true);

  gl_ctx->bindFramebuffer(GL_FRAMEBUFFER, nullptr);
  GLint bound_fbo = 0;
  gl->GetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &bound_fbo);
  EXPECT_NE(static_cast<GLint>(user_fbo_id), bound_fbo);
  EXPECT_NE(0, bound_fbo);

  // Simulate CommandBufferProxyImpl's lost-context callback running ahead of
  // ForceLostContextFromDrawingBuffer.
  gl_ctx->ForceLostContext(WebGLRenderingContextBase::kRealLostContext,
                           WebGLRenderingContextBase::kAuto);
  test::RunPendingTasks();

  EXPECT_EQ(static_cast<GLenum>(GC3D_CONTEXT_LOST_WEBGL), gl_ctx->getError());
  EXPECT_EQ(static_cast<GLenum>(GL_NO_ERROR), gl_ctx->getError());
  EXPECT_EQ(1, lost_listener->Count());
}

// Verifies that while a detached WebGL context remains reachable, GC preserves
// its DrawingBuffer and compositor layer updates, and once unreachable, Oilpan
// pre-finalization tears down the DrawingBuffer and detaches its layer client
// before incremental sweeping finalizes the C++ object.
TEST_F(WebGLRenderingContextBaseTest,
       DetachesTextureLayerBeforeIncrementalSweepingFinalizesContext) {
  LayerTreeHostEmbedder layer_tree;
  scoped_refptr<cc::Layer> retained_layer;
  scoped_refptr<DrawingBuffer> retained_buffer;
  WeakPersistent<WebGLRenderingContextBase> weak_ctx;

  v8::CppHeap& cpp_heap = ThreadState::Current()->cpp_heap();
  cpp_heap.SetForceIncrementalSweepingForTesting(true);
  base::ScopedClosureRunner restore_sweeping(base::BindLambdaForTesting([&]() {
    cpp_heap.FinishSweepingForTesting();
    cpp_heap.SetForceIncrementalSweepingForTesting(false);
  }));

  {
    Persistent<WebGLRenderingContextBase> strong_ctx;
    {
      CanvasContextCreationAttributesCore attrs;
      WebGLRenderingContextBase* gl_ctx = CreateWebGLContext(attrs);
      ASSERT_NE(gl_ctx, nullptr);
      strong_ctx = gl_ctx;
      weak_ctx = gl_ctx;

      WebGLTexture* tex = gl_ctx->createTexture();
      ASSERT_NE(tex, nullptr);
      gl_ctx->bindTexture(GL_TEXTURE_2D, tex);

      retained_buffer = gl_ctx->GetDrawingBuffer();
      ASSERT_NE(retained_buffer, nullptr);
      retained_layer = static_cast<CanvasRenderingContext*>(gl_ctx)->CcLayer();
      ASSERT_NE(retained_layer, nullptr);
      layer_tree.layer_tree_host()->SetRootLayer(retained_layer);
    }

    // Detach the canvas from DOM while `strong_ctx` remains reachable. GC must
    // preserve the DrawingBuffer and allow normal compositor layer updates.
    canvas_->remove();
    canvas_ = nullptr;
    cpp_heap.CollectGarbageForTesting(
        cppgc::EmbedderStackState::kNoHeapPointers);
    cpp_heap.FinishSweepingForTesting();

    ASSERT_FALSE(strong_ctx->isContextLost());
    EXPECT_FALSE(retained_buffer->destroyed());
    EXPECT_TRUE(retained_layer->draws_content());
    scheduler::GetSingleThreadTaskRunnerForTesting()->PostTask(
        FROM_HERE, base::BindLambdaForTesting(
                       [&]() { strong_ctx->clear(GL_COLOR_BUFFER_BIT); }));
    test::RunPendingTasks();
    EXPECT_TRUE(retained_layer->Update());

    // Dirty the back buffer again, then drop the remaining strong reference
    // while `layer_tree` and `retained_buffer` stay alive.
    scheduler::GetSingleThreadTaskRunnerForTesting()->PostTask(
        FROM_HERE, base::BindLambdaForTesting(
                       [&]() { strong_ctx->clear(GL_COLOR_BUFFER_BIT); }));
    test::RunPendingTasks();
  }

  // Trigger a single garbage collection with incremental sweeping forced so
  // pre-finalizers execute while C++ destructor finalization remains deferred.
  cpp_heap.CollectGarbageForTesting(cppgc::EmbedderStackState::kNoHeapPointers);

  ASSERT_EQ(nullptr, weak_ctx.Get());
  EXPECT_TRUE(retained_buffer->destroyed());
  EXPECT_EQ(nullptr, retained_buffer->client());
  EXPECT_EQ(nullptr, retained_buffer->CcLayer());
  EXPECT_FALSE(retained_layer->draws_content());
  EXPECT_FALSE(retained_layer->Update());

  viz::TransferableResource resource;
  viz::ReleaseCallback release_callback;
  EXPECT_FALSE(retained_buffer->PrepareTransferableResource(&resource,
                                                            &release_callback));
}

// Verifies that synchronous non-GC Dispose() marks the context lost, detaches
// its DrawingBuffer and layer client, removes it from ActiveContexts() across
// subsequent context evictions, and remains idempotent across GC.
TEST_F(WebGLRenderingContextBaseTest,
       ManualDisposeDeactivatesContextAndIsIdempotentAcrossGC) {
  LayerTreeHostEmbedder layer_tree;
  scoped_refptr<cc::Layer> retained_layer;
  scoped_refptr<DrawingBuffer> retained_buffer;
  WeakPersistent<WebGLRenderingContextBase> weak_disposed_ctx;

  {
    CanvasContextCreationAttributesCore attrs;
    WebGLRenderingContextBase* gl_ctx = CreateWebGLContext(attrs);
    ASSERT_NE(gl_ctx, nullptr);
    weak_disposed_ctx = gl_ctx;

    CanvasRenderingContext* rendering_ctx = gl_ctx;
    retained_buffer = gl_ctx->GetDrawingBuffer();
    ASSERT_NE(retained_buffer, nullptr);
    retained_layer = rendering_ctx->CcLayer();
    ASSERT_NE(retained_layer, nullptr);
    layer_tree.layer_tree_host()->SetRootLayer(retained_layer);

    scheduler::GetSingleThreadTaskRunnerForTesting()->PostTask(
        FROM_HERE, base::BindLambdaForTesting(
                       [gl_ctx]() { gl_ctx->clear(GL_COLOR_BUFFER_BIT); }));
    test::RunPendingTasks();
    rendering_ctx->DisposeForTesting();

    EXPECT_TRUE(gl_ctx->isContextLost());
    EXPECT_EQ(nullptr, gl_ctx->GetDrawingBuffer());
    EXPECT_EQ(nullptr, rendering_ctx->CcLayer());
    EXPECT_EQ(0, gl_ctx->drawingBufferWidth());
    EXPECT_TRUE(retained_buffer->destroyed());
    EXPECT_EQ(nullptr, retained_buffer->client());
    EXPECT_EQ(nullptr, retained_buffer->CcLayer());
    EXPECT_FALSE(retained_layer->Update());

    HeapVector<Member<HTMLCanvasElement>> extra_canvases;
    for (int i = 0; i < 17; ++i) {
      auto* extra_canvas = To<HTMLCanvasElement>(
          page_holder_->GetDocument().CreateRawElement(html_names::kCanvasTag));
      extra_canvases.push_back(extra_canvas);
      EXPECT_NE(nullptr, extra_canvas->GetCanvasRenderingContext(
                             page_holder_->GetDocument().GetExecutionContext(),
                             "webgl", attrs));
    }
    test::RunPendingTasks();

    canvas_->remove();
    canvas_ = nullptr;
  }

  ThreadState::Current()->CollectAllGarbageForTesting(
      ThreadState::StackState::kNoHeapPointers);
  EXPECT_EQ(nullptr, weak_disposed_ctx.Get());
}

// Verifies that evicted contexts are scheduled for restoration during Oilpan
// pre-finalization (both when an active context is collected and when a
// stopped context is collected) before deferred sweeping completes.
TEST_F(WebGLRenderingContextBaseTest,
       RestoresEvictedContextDuringPreFinalizerDisposal) {
  auto* lost_listener =
      MakeGarbageCollected<CountingEventListener>(/*prevent_default=*/true);
  auto* restored_listener =
      MakeGarbageCollected<CountingEventListener>(/*prevent_default=*/false);
  canvas_->addEventListener(event_type_names::kWebglcontextlost, lost_listener);
  canvas_->addEventListener(event_type_names::kWebglcontextrestored,
                            restored_listener);

  CanvasContextCreationAttributesCore attrs;
  WebGLRenderingContextBase* evicted_ctx = CreateWebGLContext(attrs);
  ASSERT_NE(evicted_ctx, nullptr);

  evicted_ctx->ForceLostContext(
      WebGLRenderingContextBase::kSyntheticLostContext,
      WebGLRenderingContextBase::kWhenAvailable);
  ASSERT_TRUE(evicted_ctx->isContextLost());
  test::RunPendingTasks();
  EXPECT_EQ(1, lost_listener->Count());
  EXPECT_EQ(0, restored_listener->Count());

  v8::CppHeap& cpp_heap = ThreadState::Current()->cpp_heap();
  cpp_heap.SetForceIncrementalSweepingForTesting(true);
  base::ScopedClosureRunner restore_sweeping(base::BindLambdaForTesting([&]() {
    cpp_heap.FinishSweepingForTesting();
    cpp_heap.SetForceIncrementalSweepingForTesting(false);
  }));

  {
    auto* extra =
        MakeGarbageCollected<HTMLCanvasElement>(page_holder_->GetDocument());
    extra->SetSize(gfx::Size(16, 16));
    page_holder_->GetDocument().body()->AppendChild(extra);
    ASSERT_NE(
        extra->GetCanvasRenderingContext(
            page_holder_->GetDocument().GetExecutionContext(), "webgl", attrs),
        nullptr);
    extra->remove();
  }

  cpp_heap.CollectGarbageForTesting(cppgc::EmbedderStackState::kNoHeapPointers);
  test::RunPendingTasks();

  EXPECT_EQ(1, restored_listener->Count());
  EXPECT_FALSE(evicted_ctx->isContextLost());

  // Also verify recovery when the collected context had already been stopped.
  evicted_ctx->ForceLostContext(
      WebGLRenderingContextBase::kSyntheticLostContext,
      WebGLRenderingContextBase::kWhenAvailable);
  ASSERT_TRUE(evicted_ctx->isContextLost());
  test::RunPendingTasks();
  EXPECT_EQ(2, lost_listener->Count());
  EXPECT_EQ(1, restored_listener->Count());

  {
    auto* stopped_canvas =
        MakeGarbageCollected<HTMLCanvasElement>(page_holder_->GetDocument());
    stopped_canvas->SetSize(gfx::Size(16, 16));
    page_holder_->GetDocument().body()->AppendChild(stopped_canvas);
    auto* stopped_ctx = DynamicTo<WebGLRenderingContextBase>(
        stopped_canvas->GetCanvasRenderingContext(
            page_holder_->GetDocument().GetExecutionContext(), "webgl", attrs));
    ASSERT_NE(stopped_ctx, nullptr);
    static_cast<CanvasRenderingContext*>(stopped_ctx)->Stop();
    EXPECT_EQ(nullptr, stopped_ctx->GetDrawingBuffer());
    stopped_canvas->remove();
  }

  cpp_heap.CollectGarbageForTesting(cppgc::EmbedderStackState::kNoHeapPointers);
  test::RunPendingTasks();

  EXPECT_EQ(2, restored_listener->Count());
  EXPECT_FALSE(evicted_ctx->isContextLost());
}

// Verifies that Worker heap termination (which clears thread-local Persistents
// before invoking pre-finalizers under DisallowGarbageCollectionScope) cleanly
// disposes both active and forcibly-evicted OffscreenCanvas WebGL contexts.
TEST_F(WebGLRenderingContextBaseTest,
       WorkerTerminationWithActiveAndEvictedWebGLContexts) {
  MockWorkerReportingProxy reporting_proxy;
  auto worker_thread = std::make_unique<WorkerThreadForTest>(reporting_proxy);
  scoped_refptr<const SecurityOrigin> security_origin =
      SecurityOrigin::Create(KURL("http://fake.url/"));
  worker_thread->StartWithSourceCode(security_origin.get(), "// worker");
  reporting_proxy.WaitUntilDidEvaluateTopLevelScript();

  bool created_contexts = false;
  base::RunLoop run_loop;
  PostCrossThreadTask(
      *worker_thread->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
      CrossThreadBindOnce(
          [](WorkerThreadForTest* thread, bool* out_created,
             CrossThreadOnceClosure quit_closure) {
            ExecutionContext* execution_context = thread->GlobalScope();
            CanvasContextCreationAttributesCore attrs;
            auto* canvas1 = MakeGarbageCollected<OffscreenCanvas>(
                execution_context, gfx::Size(32, 32), 0, 0, kInvalidDOMNodeId);
            auto* gl1 = DynamicTo<WebGLRenderingContextBase>(
                canvas1->GetCanvasRenderingContext(
                    execution_context,
                    CanvasRenderingContext::CanvasRenderingAPI::kWebgl, attrs));
            auto* canvas2 = MakeGarbageCollected<OffscreenCanvas>(
                execution_context, gfx::Size(32, 32), 0, 0, kInvalidDOMNodeId);
            auto* gl2 = DynamicTo<WebGLRenderingContextBase>(
                canvas2->GetCanvasRenderingContext(
                    execution_context,
                    CanvasRenderingContext::CanvasRenderingAPI::kWebgl, attrs));
            if (gl1 && gl2) {
              gl2->ForceLostContext(
                  WebGLRenderingContextBase::kSyntheticLostContext,
                  WebGLRenderingContextBase::kWhenAvailable);
              *out_created = !gl1->isContextLost() && gl2->isContextLost();
            }
            PostCrossThreadTask(
                *scheduler::GetSingleThreadTaskRunnerForTesting(), FROM_HERE,
                std::move(quit_closure));
          },
          CrossThreadUnretained(worker_thread.get()),
          CrossThreadUnretained(&created_contexts),
          CrossThreadOnceClosure(run_loop.QuitClosure())));
  run_loop.Run();
  EXPECT_TRUE(created_contexts);

  worker_thread->Terminate();
  worker_thread->WaitForShutdownForTesting();
}

// Tests that `WebGLRenderingContextBase::IsOpaque()` and
// `HTMLCanvasElement::IsOpaque()` return false when the drawing buffer is
// clamped below the canvas size.
TEST_F(WebGLRenderingContextBaseTest, ClampedOpaqueWebGLCanvasIsNotOpaque) {
  static constexpr int kUnclampedSize = 100;
  static constexpr int kClampedWidth = 2048;

  CanvasContextCreationAttributesCore attrs;
  attrs.alpha = false;
  WebGLRenderingContextBase* gl_ctx = CreateWebGLContext(attrs);
  ASSERT_NE(gl_ctx, nullptr);

  EXPECT_EQ(gl_ctx->drawingBufferWidth(), kUnclampedSize);
  EXPECT_EQ(gl_ctx->drawingBufferHeight(), kUnclampedSize);
  EXPECT_TRUE(gl_ctx->IsOpaque());
  EXPECT_TRUE(canvas_->IsOpaque());

  // Resize beyond `GL_MAX_TEXTURE_SIZE` (1024 in `GLES2InterfaceForTests`) so
  // the drawing buffer width is clamped below the canvas width.
  canvas_->SetSize(gfx::Size(kClampedWidth, kUnclampedSize));
  EXPECT_LT(gl_ctx->drawingBufferWidth(), kClampedWidth);
  EXPECT_FALSE(gl_ctx->IsOpaque());
  EXPECT_FALSE(canvas_->IsOpaque());

  // Restoring to an unclamped size restores opacity.
  canvas_->SetSize(gfx::Size(kUnclampedSize, kUnclampedSize));
  EXPECT_EQ(gl_ctx->drawingBufferWidth(), kUnclampedSize);
  EXPECT_TRUE(gl_ctx->IsOpaque());
  EXPECT_TRUE(canvas_->IsOpaque());
}

// Tests that `WebGLRenderingContextBase::IsOpaque()` and
// `HTMLCanvasElement::IsOpaque()` return false when the context is lost.
TEST_F(WebGLRenderingContextBaseTest, LostOpaqueWebGLCanvasIsNotOpaque) {
  CanvasContextCreationAttributesCore attrs;
  attrs.alpha = false;
  WebGLRenderingContextBase* gl_ctx = CreateWebGLContext(attrs);
  ASSERT_NE(gl_ctx, nullptr);

  EXPECT_TRUE(gl_ctx->IsOpaque());
  EXPECT_TRUE(canvas_->IsOpaque());

  gl_ctx->ForceLostContext(WebGLRenderingContextBase::kRealLostContext,
                           WebGLRenderingContextBase::kAuto);
  EXPECT_TRUE(gl_ctx->isContextLost());
  EXPECT_FALSE(gl_ctx->IsOpaque());
  EXPECT_FALSE(canvas_->IsOpaque());
}

// Verifies that when `GetSharedImageResourceProvider()` fails and
// `PaintRenderingResultsToSnapshot()` falls back to `cached_snapshot_`, the
// cached snapshot is reused while no new draw occurs and refreshed after a
// subsequent draw.
TEST_F(
    WebGLRenderingContextBaseTest,
    PaintRenderingResultsToSnapshotRefreshesCachedSnapshotOnSubsequentDraws) {
  CanvasContextCreationAttributesCore attrs;
  WebGLRenderingContextBase* gl_ctx = CreateWebGLContext(attrs);
  ASSERT_NE(gl_ctx, nullptr);

  // Force `SharedGpuContext::ContextProviderWrapper()` to return nullptr so
  // `GetSharedImageResourceProvider()` returns nullptr and
  // `PaintRenderingResultsToSnapshot()` uses `cached_snapshot_`.
  SharedGpuContext::Reset();
  SharedGpuContext::SetContextProviderFactoryForTesting(
      BindRepeating([]() -> std::unique_ptr<WebGraphicsContext3DProvider> {
        return nullptr;
      }));

  CanvasRenderingContext* rendering_ctx = gl_ctx;
  gl_ctx->clear(GL_COLOR_BUFFER_BIT);
  scoped_refptr<StaticBitmapImage> snapshot1 =
      rendering_ctx->PaintRenderingResultsToSnapshot(kBackBuffer);
  ASSERT_NE(snapshot1, nullptr);

  // Without a new draw, `cached_snapshot_` should be returned directly.
  scoped_refptr<StaticBitmapImage> snapshot2 =
      rendering_ctx->PaintRenderingResultsToSnapshot(kBackBuffer);
  EXPECT_EQ(snapshot1, snapshot2);

  // After a new draw, `cached_snapshot_` must be refreshed rather than
  // returning the stale snapshot.
  gl_ctx->clear(GL_COLOR_BUFFER_BIT);
  scoped_refptr<StaticBitmapImage> snapshot3 =
      rendering_ctx->PaintRenderingResultsToSnapshot(kBackBuffer);
  ASSERT_NE(snapshot3, nullptr);
  EXPECT_NE(snapshot1, snapshot3);
}

// Verifies that when `preserveDrawingBuffer` is false, a direct post-composite
// `PaintRenderingResultsToSnapshot()` refreshes the cached snapshot after
// clearing the drawing buffer and then re-caches the cleared snapshot.
TEST_F(WebGLRenderingContextBaseTest,
       PaintRenderingResultsToSnapshotRefreshesAfterCompositeAndRecaches) {
  CanvasContextCreationAttributesCore attrs;
  attrs.preserve_drawing_buffer = false;
  WebGLRenderingContextBase* gl_ctx = CreateWebGLContext(attrs);
  ASSERT_NE(gl_ctx, nullptr);

  CanvasRenderingContext* rendering_ctx = gl_ctx;
  gl_ctx->clear(GL_COLOR_BUFFER_BIT);
  scoped_refptr<StaticBitmapImage> snapshot1 =
      rendering_ctx->PaintRenderingResultsToSnapshot(kBackBuffer);
  ASSERT_NE(snapshot1, nullptr);

  // Without compositing or another draw, the cached snapshot is reused.
  scoped_refptr<StaticBitmapImage> snapshot2 =
      rendering_ctx->PaintRenderingResultsToSnapshot(kBackBuffer);
  EXPECT_EQ(snapshot1, snapshot2);

  // After compositing, the next snapshot clears the drawing buffer and must
  // refresh rather than returning the pre-composite snapshot.
  rendering_ctx->MarkLayerComposited();
  scoped_refptr<StaticBitmapImage> snapshot3 =
      rendering_ctx->PaintRenderingResultsToSnapshot(kBackBuffer);
  ASSERT_NE(snapshot3, nullptr);
  EXPECT_NE(snapshot1, snapshot3);

  // Subsequent snapshots without further compositing or draws reuse the
  // refreshed snapshot.
  scoped_refptr<StaticBitmapImage> snapshot4 =
      rendering_ctx->PaintRenderingResultsToSnapshot(kBackBuffer);
  EXPECT_EQ(snapshot3, snapshot4);
}

// Verifies that when `preserveDrawingBuffer` is true, compositing and
// subsequent non-draw operations (`ClearIfComposited()` returning `kSkipped`)
// do not spuriously invalidate the cached snapshot.
TEST_F(
    WebGLRenderingContextBaseTest,
    PaintRenderingResultsToSnapshotPreservesCacheWhenPreserveDrawingBufferTrue) {
  CanvasContextCreationAttributesCore attrs;
  attrs.preserve_drawing_buffer = true;
  WebGLRenderingContextBase* gl_ctx = CreateWebGLContext(attrs);
  ASSERT_NE(gl_ctx, nullptr);

  WebGLTexture* tex = gl_ctx->createTexture();
  ASSERT_NE(tex, nullptr);
  gl_ctx->bindTexture(GL_TEXTURE_2D, tex);

  CanvasRenderingContext* rendering_ctx = gl_ctx;
  gl_ctx->clear(GL_COLOR_BUFFER_BIT);
  scoped_refptr<StaticBitmapImage> snapshot1 =
      rendering_ctx->PaintRenderingResultsToSnapshot(kBackBuffer);
  ASSERT_NE(snapshot1, nullptr);

  // With `preserveDrawingBuffer: true`, compositing does not schedule an
  // implicit clear, so `ClearIfComposited()` skips clearing and the cached
  // snapshot remains valid.
  rendering_ctx->MarkLayerComposited();
  gl_ctx->copyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 0, 0, 10, 10, 0);
  scoped_refptr<StaticBitmapImage> snapshot2 =
      rendering_ctx->PaintRenderingResultsToSnapshot(kBackBuffer);
  EXPECT_EQ(snapshot1, snapshot2);

  // An actual draw still invalidates and refreshes the cached snapshot.
  gl_ctx->clear(GL_COLOR_BUFFER_BIT);
  scoped_refptr<StaticBitmapImage> snapshot3 =
      rendering_ctx->PaintRenderingResultsToSnapshot(kBackBuffer);
  ASSERT_NE(snapshot3, nullptr);
  EXPECT_NE(snapshot1, snapshot3);
}

// Verifies that when a non-draw operation (such as `copyTexImage2D()`) clears
// the drawing buffer after compositing, a subsequent
// `PaintRenderingResultsToSnapshot()` refreshes rather than returning a stale
// pre-clear snapshot (both with GPU compositing and when falling back to an
// unaccelerated snapshot).
TEST_F(WebGLRenderingContextBaseTest,
       PaintRenderingResultsToSnapshotRefreshesAfterNonDrawClearIfComposited) {
  CanvasContextCreationAttributesCore attrs;
  attrs.preserve_drawing_buffer = false;
  WebGLRenderingContextBase* gl_ctx = CreateWebGLContext(attrs);
  ASSERT_NE(gl_ctx, nullptr);

  WebGLTexture* tex = gl_ctx->createTexture();
  ASSERT_NE(tex, nullptr);
  gl_ctx->bindTexture(GL_TEXTURE_2D, tex);

  CanvasRenderingContext* rendering_ctx = gl_ctx;

  // 1. Default GPU-composited snapshot path.
  gl_ctx->clear(GL_COLOR_BUFFER_BIT);
  scoped_refptr<StaticBitmapImage> snapshot1 =
      rendering_ctx->PaintRenderingResultsToSnapshot(kBackBuffer);
  ASSERT_NE(snapshot1, nullptr);

  rendering_ctx->MarkLayerComposited();
  gl_ctx->copyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 0, 0, 10, 10, 0);

  scoped_refptr<StaticBitmapImage> snapshot2 =
      rendering_ctx->PaintRenderingResultsToSnapshot(kBackBuffer);
  ASSERT_NE(snapshot2, nullptr);
  EXPECT_NE(snapshot1, snapshot2);

  // 2. Unaccelerated fallback snapshot path when `SharedGpuContext` is
  // unavailable.
  SharedGpuContext::Reset();
  SharedGpuContext::SetContextProviderFactoryForTesting(
      BindRepeating([]() -> std::unique_ptr<WebGraphicsContext3DProvider> {
        return nullptr;
      }));
  canvas_->SetSize(gfx::Size(50, 50));

  gl_ctx->clear(GL_COLOR_BUFFER_BIT);
  scoped_refptr<StaticBitmapImage> fallback_snapshot1 =
      rendering_ctx->PaintRenderingResultsToSnapshot(kBackBuffer);
  ASSERT_NE(fallback_snapshot1, nullptr);

  rendering_ctx->MarkLayerComposited();
  gl_ctx->copyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 0, 0, 10, 10, 0);

  scoped_refptr<StaticBitmapImage> fallback_snapshot2 =
      rendering_ctx->PaintRenderingResultsToSnapshot(kBackBuffer);
  ASSERT_NE(fallback_snapshot2, nullptr);
  EXPECT_NE(fallback_snapshot1, fallback_snapshot2);
}

// Verifies that when a user framebuffer is bound after compositing and a call
// clears the default drawing buffer (e.g., `clear(0)` triggering the implicit
// post-composite clear), a subsequent `PaintRenderingResultsToSnapshot()`
// refreshes rather than returning a stale pre-clear snapshot.
TEST_F(WebGLRenderingContextBaseTest,
       PaintRenderingResultsToSnapshotRefreshesAfterUserFboClearPostComposite) {
  CanvasContextCreationAttributesCore attrs;
  attrs.preserve_drawing_buffer = false;
  WebGLRenderingContextBase* gl_ctx = CreateWebGLContext(attrs);
  ASSERT_NE(gl_ctx, nullptr);

  CanvasRenderingContext* rendering_ctx = gl_ctx;
  gl_ctx->clear(GL_COLOR_BUFFER_BIT);
  scoped_refptr<StaticBitmapImage> snapshot1 =
      rendering_ctx->PaintRenderingResultsToSnapshot(kBackBuffer);
  ASSERT_NE(snapshot1, nullptr);

  rendering_ctx->MarkLayerComposited();
  WebGLFramebuffer* user_fbo = gl_ctx->createFramebuffer();
  ASSERT_NE(user_fbo, nullptr);
  gl_ctx->bindFramebuffer(GL_FRAMEBUFFER, user_fbo);
  gl_ctx->clear(0);

  scoped_refptr<StaticBitmapImage> snapshot2 =
      rendering_ctx->PaintRenderingResultsToSnapshot(kBackBuffer);
  ASSERT_NE(snapshot2, nullptr);
  EXPECT_NE(snapshot1, snapshot2);
}

// Verifies that under software compositing, pushing a WebGL OffscreenCanvas
// frame to its placeholder HTMLCanvasElement produces a Snapshot() with
// top-left pixel rows and kOriginTopLeft orientation (as expected by CPU
// consumers such as toDataURL, toBlob, captureStream, VideoFrame, and
// createImageBitmap).
TEST_F(WebGLRenderingContextBaseTest,
       SoftwareOffscreenCanvasPlaceholderReadbackOrientation) {
  SharedGpuContext::Reset();
  platform_->SetGpuCompositingDisabled(true);
  SharedGpuContext::SetSharedImageInterfaceProviderForTesting(
      TestWebGraphicsSharedImageInterfaceProvider::Create());

  canvas_->RegisterPlaceholderCanvas(canvas_->GetDomNodeId());
  auto* offscreen = MakeGarbageCollected<OffscreenCanvas>(
      page_holder_->GetDocument().GetExecutionContext(), gfx::Size(1, 2), 0, 0,
      canvas_->GetDomNodeId());
  CanvasContextCreationAttributesCore attrs;
  auto* gl_ctx =
      DynamicTo<WebGLRenderingContextBase>(offscreen->GetCanvasRenderingContext(
          page_holder_->GetDocument().GetExecutionContext(),
          CanvasRenderingContext::CanvasRenderingAPI::kWebgl, attrs));
  ASSERT_NE(gl_ctx, nullptr);
  ASSERT_FALSE(gl_ctx->GetDrawingBuffer()->IsUsingGpuCompositing());

  // Mock glReadPixels returning 1x2 WebGL bottom-left RGBA rows:
  // row 0 (bottom) = opaque blue, row 1 (top) = opaque red.
  ON_CALL(*static_cast<MockGLES2Interface*>(ContextGL(gl_ctx)),
          ReadPixels(0, 0, 1, 2, GL_RGBA, GL_UNSIGNED_BYTE, testing::_))
      .WillByDefault(
          [](GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void* pixels) {
            constexpr std::array<uint8_t, 8> kBottomBlueTopRed = {
                0, 0, 255, 255, 255, 0, 0, 255};
            // SAFETY: GLES2Interface::ReadPixels guarantees `pixels` points to
            // at least `width * height * 4` (8) bytes for 1x2 GL_RGBA /
            // GL_UNSIGNED_BYTE with pack alignment 1.
            UNSAFE_BUFFERS(std::memcpy(pixels, kBottomBlueTopRed.data(),
                                       kBottomBlueTopRed.size()));
          });

  gl_ctx->clear(GL_COLOR_BUFFER_BIT);
  bool should_call_push_frame = false;
  scoped_refptr<ExportedCanvasResource> resource =
      static_cast<CanvasRenderingContext*>(gl_ctx)->GetResourceForPushFrame(
          should_call_push_frame);
  ASSERT_NE(resource, nullptr);
  ASSERT_TRUE(should_call_push_frame);

  canvas_->SetOffscreenCanvasResource(std::move(resource));
  scoped_refptr<StaticBitmapImage> snapshot = canvas_->Snapshot(kBackBuffer);
  ASSERT_NE(snapshot, nullptr);
  EXPECT_EQ(ImageOrientationEnum::kOriginTopLeft,
            snapshot->Orientation().Orientation());

  SkPixmap pixmap;
  ASSERT_TRUE(snapshot->PaintImageForCurrentFrame().GetSwSkImage()->peekPixels(
      &pixmap));
  EXPECT_EQ(SK_ColorRED, pixmap.getColor(0, 0));
  EXPECT_EQ(SK_ColorBLUE, pixmap.getColor(0, 1));
}

TEST_F(WebGLRenderingContextBaseTest,
       GetResourceForPushFrameExportsAfterReshapeAndTransferToImageBitmap) {
  auto* offscreen = MakeGarbageCollected<OffscreenCanvas>(
      page_holder_->GetDocument().GetExecutionContext(), gfx::Size(10, 20), 0,
      0, canvas_->GetDomNodeId());
  CanvasContextCreationAttributesCore attrs;
  auto* gl_ctx =
      DynamicTo<WebGLRenderingContextBase>(offscreen->GetCanvasRenderingContext(
          page_holder_->GetDocument().GetExecutionContext(),
          CanvasRenderingContext::CanvasRenderingAPI::kWebgl, attrs));
  ASSERT_NE(gl_ctx, nullptr);

  // Resize the OffscreenCanvas and immediately call transferToImageBitmap() in
  // the same task (as in offscreencanvas.resize.html). transferToImageBitmap()
  // clears DrawingBuffer::contents_changed_, but GetResourceForPushFrame() must
  // still export the resized, cleared back buffer so the placeholder updates.
  offscreen->setWidth(30);
  offscreen->setHeight(40);
  EXPECT_TRUE(offscreen->IsPendingFrame());
  ASSERT_NE(gl_ctx->GetDrawingBuffer()->TransferToStaticBitmapImage(), nullptr);
  gl_ctx->GetDrawingBuffer()->RequireExplicitBufferClear();

  bool should_call_push_frame = false;
  scoped_refptr<ExportedCanvasResource> resource =
      static_cast<CanvasRenderingContext*>(gl_ctx)->GetResourceForPushFrame(
          should_call_push_frame);
  ASSERT_NE(resource, nullptr);
  EXPECT_TRUE(should_call_push_frame);
  EXPECT_EQ(resource->Size(), gfx::Size(30, 40));
}

TEST_F(WebGLRenderingContextBaseTest,
       CanvasWebGLDrawnToRecordsNewUkmEventAndDeduplicates) {
  ukm::TestAutoSetUkmRecorder recorder;
  Document& doc = page_holder_->GetDocument();
  ExecutionContext* execution_context = doc.GetExecutionContext();
  CanvasContextCreationAttributesCore attrs;

  auto* webgl1_a = DynamicTo<WebGLRenderingContextBase>(
      canvas_->GetCanvasRenderingContext(execution_context, "webgl", attrs));
  ASSERT_NE(webgl1_a, nullptr);

  auto* canvas_b = MakeGarbageCollected<HTMLCanvasElement>(doc);
  canvas_b->SetSize(gfx::Size(16, 16));
  doc.body()->AppendChild(canvas_b);
  auto* webgl1_b = DynamicTo<WebGLRenderingContextBase>(
      canvas_b->GetCanvasRenderingContext(execution_context, "webgl", attrs));
  ASSERT_NE(webgl1_b, nullptr);

  auto* canvas_c = MakeGarbageCollected<HTMLCanvasElement>(doc);
  canvas_c->SetSize(gfx::Size(16, 16));
  doc.body()->AppendChild(canvas_c);
  auto* webgl2 = DynamicTo<WebGLRenderingContextBase>(
      canvas_c->GetCanvasRenderingContext(execution_context, "webgl2", attrs));
  ASSERT_NE(webgl2, nullptr);

  // Creation events are deduplicated per document per rendering API, and no
  // DrawnTo events have been recorded yet.
  auto creation_entries =
      recorder.GetEntriesByName(ukm::builders::ClientRenderingAPI::kEntryName);
  ASSERT_EQ(creation_entries.size(), 2u);
  ukm::TestUkmRecorder::ExpectEntryMetric(
      creation_entries[0].get(),
      ukm::builders::ClientRenderingAPI::kCanvas_RenderingContextName,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::kWebgl));
  ukm::TestUkmRecorder::ExpectEntryMetric(
      creation_entries[1].get(),
      ukm::builders::ClientRenderingAPI::kCanvas_RenderingContextName,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::kWebgl2));
  EXPECT_TRUE(recorder
                  .GetEntriesByName(
                      ukm::builders::ClientRenderingAPI_DrawnTo::kEntryName)
                  .empty());

  // Draw to both WebGL 1 contexts (including repeated draws) and the WebGL 2
  // context.
  DrawToWebGLContext(webgl1_a);
  webgl1_a->drawArrays(GL_POINTS, 0, 1);
  DrawToWebGLContext(webgl1_b);
  DrawToWebGLContext(webgl2);

  // DrawnTo must be emitted on ClientRenderingAPI.DrawnTo (deduplicated per
  // rendering API) and never on ClientRenderingAPI.
  creation_entries =
      recorder.GetEntriesByName(ukm::builders::ClientRenderingAPI::kEntryName);
  EXPECT_EQ(creation_entries.size(), 2u);
  for (const ukm::mojom::UkmEntry* entry : creation_entries) {
    EXPECT_FALSE(ukm::TestUkmRecorder::EntryHasMetric(
        entry, ukm::builders::ClientRenderingAPI::
                   kCanvas_RenderingContextDrawnToName));
  }

  auto drawn_to_entries = recorder.GetEntriesByName(
      ukm::builders::ClientRenderingAPI_DrawnTo::kEntryName);
  ASSERT_EQ(drawn_to_entries.size(), 2u);
  ukm::TestUkmRecorder::ExpectEntryMetric(
      drawn_to_entries[0].get(),
      ukm::builders::ClientRenderingAPI_DrawnTo::
          kCanvas_RenderingContextDrawnToName,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::kWebgl));
  ukm::TestUkmRecorder::ExpectEntryMetric(
      drawn_to_entries[1].get(),
      ukm::builders::ClientRenderingAPI_DrawnTo::
          kCanvas_RenderingContextDrawnToName,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::kWebgl2));
}

TEST_F(WebGLRenderingContextBaseTest,
       OffscreenCanvasWebGLDrawnToRecordsNewUkmEventAndDeduplicates) {
  ukm::TestAutoSetUkmRecorder recorder;
  Document& doc = page_holder_->GetDocument();
  ExecutionContext* execution_context = doc.GetExecutionContext();
  CanvasContextCreationAttributesCore attrs;

  auto* offscreen_a = MakeGarbageCollected<OffscreenCanvas>(
      execution_context, gfx::Size(16, 16), 0, 0, kInvalidDOMNodeId);
  auto* offscreen_webgl1_a = DynamicTo<WebGLRenderingContextBase>(
      offscreen_a->GetCanvasRenderingContext(
          execution_context, CanvasRenderingContext::CanvasRenderingAPI::kWebgl,
          attrs));
  ASSERT_NE(offscreen_webgl1_a, nullptr);

  auto* offscreen_b = MakeGarbageCollected<OffscreenCanvas>(
      execution_context, gfx::Size(16, 16), 0, 0, kInvalidDOMNodeId);
  auto* offscreen_webgl1_b = DynamicTo<WebGLRenderingContextBase>(
      offscreen_b->GetCanvasRenderingContext(
          execution_context, CanvasRenderingContext::CanvasRenderingAPI::kWebgl,
          attrs));
  ASSERT_NE(offscreen_webgl1_b, nullptr);

  auto* offscreen_c = MakeGarbageCollected<OffscreenCanvas>(
      execution_context, gfx::Size(16, 16), 0, 0, kInvalidDOMNodeId);
  auto* offscreen_webgl2 = DynamicTo<WebGLRenderingContextBase>(
      offscreen_c->GetCanvasRenderingContext(
          execution_context,
          CanvasRenderingContext::CanvasRenderingAPI::kWebgl2, attrs));
  ASSERT_NE(offscreen_webgl2, nullptr);

  // Also create an HTMLCanvasElement WebGL 1 context in the same document to
  // verify Canvas and OffscreenCanvas deduplication buckets stay separate.
  auto* html_webgl1 = DynamicTo<WebGLRenderingContextBase>(
      canvas_->GetCanvasRenderingContext(execution_context, "webgl", attrs));
  ASSERT_NE(html_webgl1, nullptr);

  DrawToWebGLContext(offscreen_webgl1_a);
  DrawToWebGLContext(offscreen_webgl1_b);
  DrawToWebGLContext(offscreen_webgl2);
  DrawToWebGLContext(html_webgl1);

  auto creation_entries =
      recorder.GetEntriesByName(ukm::builders::ClientRenderingAPI::kEntryName);
  ASSERT_EQ(creation_entries.size(), 3u);
  for (const ukm::mojom::UkmEntry* entry : creation_entries) {
    EXPECT_FALSE(ukm::TestUkmRecorder::EntryHasMetric(
        entry, ukm::builders::ClientRenderingAPI::
                   kOffscreenCanvas_RenderingContextDrawnToName));
    EXPECT_FALSE(ukm::TestUkmRecorder::EntryHasMetric(
        entry, ukm::builders::ClientRenderingAPI::
                   kCanvas_RenderingContextDrawnToName));
  }
  ukm::TestUkmRecorder::ExpectEntryMetric(
      creation_entries[0].get(),
      ukm::builders::ClientRenderingAPI::kOffscreenCanvas_RenderingContextName,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::kWebgl));
  ukm::TestUkmRecorder::ExpectEntryMetric(
      creation_entries[1].get(),
      ukm::builders::ClientRenderingAPI::kOffscreenCanvas_RenderingContextName,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::kWebgl2));
  ukm::TestUkmRecorder::ExpectEntryMetric(
      creation_entries[2].get(),
      ukm::builders::ClientRenderingAPI::kCanvas_RenderingContextName,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::kWebgl));

  auto drawn_to_entries = recorder.GetEntriesByName(
      ukm::builders::ClientRenderingAPI_DrawnTo::kEntryName);
  ASSERT_EQ(drawn_to_entries.size(), 3u);
  ukm::TestUkmRecorder::ExpectEntryMetric(
      drawn_to_entries[0].get(),
      ukm::builders::ClientRenderingAPI_DrawnTo::
          kOffscreenCanvas_RenderingContextDrawnToName,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::kWebgl));
  ukm::TestUkmRecorder::ExpectEntryMetric(
      drawn_to_entries[1].get(),
      ukm::builders::ClientRenderingAPI_DrawnTo::
          kOffscreenCanvas_RenderingContextDrawnToName,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::kWebgl2));
  ukm::TestUkmRecorder::ExpectEntryMetric(
      drawn_to_entries[2].get(),
      ukm::builders::ClientRenderingAPI_DrawnTo::
          kCanvas_RenderingContextDrawnToName,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::kWebgl));
}

TEST_F(WebGLRenderingContextBaseTest,
       WorkerOffscreenCanvasWebGLDrawnToRecordsAndDeduplicates) {
  MockWorkerReportingProxy reporting_proxy;
  auto worker_thread = std::make_unique<WorkerThreadForTest>(reporting_proxy);
  scoped_refptr<const SecurityOrigin> security_origin =
      SecurityOrigin::Create(KURL("http://fake.url/"));
  const KURL script_url("http://fake.url/");
  auto params = GlobalScopeCreationParams::CreateForWorkerForTesting(
      security_origin.get(), script_url);
  params->ukm_source_id = ukm::UkmRecorder::GetNewSourceID();
  worker_thread->Start(std::move(params),
                       WorkerBackingThreadStartupData::CreateDefault(),
                       std::make_unique<WorkerDevToolsParams>());
  RunWorkerToplevelScriptForTesting(*worker_thread, security_origin.get(),
                                    "// worker", script_url);
  reporting_proxy.WaitUntilDidEvaluateTopLevelScript();

  struct WorkerUkmResults {
    size_t creation_count = 0;
    size_t drawn_to_count = 0;
    std::optional<int64_t> creation_0;
    std::optional<int64_t> creation_1;
    std::optional<int64_t> drawn_to_0;
    std::optional<int64_t> drawn_to_1;
  } results;
  base::RunLoop run_loop;
  base::RepeatingClosure quit_closure = run_loop.QuitClosure();
  PostCrossThreadTask(
      *worker_thread->GetTaskRunner(TaskType::kInternalTest), FROM_HERE,
      CrossThreadBindOnce(
          [](WorkerThreadForTest* thread, WorkerUkmResults* out_results,
             base::RepeatingClosure* done) {
            auto* global_scope =
                static_cast<FakeWorkerGlobalScope*>(thread->GlobalScope());
            CanvasContextCreationAttributesCore attrs;

            auto* canvas1 = MakeGarbageCollected<OffscreenCanvas>(
                global_scope, gfx::Size(16, 16), 0, 0, kInvalidDOMNodeId);
            auto* gl1 = DynamicTo<WebGLRenderingContextBase>(
                canvas1->GetCanvasRenderingContext(
                    global_scope,
                    CanvasRenderingContext::CanvasRenderingAPI::kWebgl, attrs));

            auto* canvas2 = MakeGarbageCollected<OffscreenCanvas>(
                global_scope, gfx::Size(16, 16), 0, 0, kInvalidDOMNodeId);
            auto* gl2 = DynamicTo<WebGLRenderingContextBase>(
                canvas2->GetCanvasRenderingContext(
                    global_scope,
                    CanvasRenderingContext::CanvasRenderingAPI::kWebgl, attrs));

            auto* canvas3 = MakeGarbageCollected<OffscreenCanvas>(
                global_scope, gfx::Size(16, 16), 0, 0, kInvalidDOMNodeId);
            auto* gl3 = DynamicTo<WebGLRenderingContextBase>(
                canvas3->GetCanvasRenderingContext(
                    global_scope,
                    CanvasRenderingContext::CanvasRenderingAPI::kWebgl2,
                    attrs));

            if (!gl1 || !gl2 || !gl3) {
              ADD_FAILURE()
                  << "Failed to create worker OffscreenCanvas WebGL contexts";
              done->Run();
              return;
            }
            DrawToWebGLContext(gl1);
            DrawToWebGLContext(gl2);
            DrawToWebGLContext(gl3);

            // Emit an unrelated sentinel entry on the same FIFO Mojo
            // UkmRecorderInterface pipe so SetOnAddEntryCallback fires only
            // after every preceding ClientRenderingAPI / DrawnTo AddEntry
            // message has been delivered to ScopedFakeUkmRecorder.
            ukm::TestUkmRecorder* recorder =
                global_scope->scoped_fake_ukm_recorder_->recorder();
            recorder->SetOnAddEntryCallback(
                ukm::builders::DocumentCreated::kEntryName,
                blink::BindRepeating(
                    [](const ukm::TestUkmRecorder* ukm_recorder,
                       WorkerUkmResults* callback_results,
                       base::RepeatingClosure* signal_done) {
                      auto creation_entries = ukm_recorder->GetEntriesByName(
                          ukm::builders::ClientRenderingAPI::kEntryName);
                      auto drawn_to_entries = ukm_recorder->GetEntriesByName(
                          ukm::builders::ClientRenderingAPI_DrawnTo::
                              kEntryName);
                      callback_results->creation_count =
                          creation_entries.size();
                      callback_results->drawn_to_count =
                          drawn_to_entries.size();
                      if (creation_entries.size() >= 1u) {
                        if (const auto* metric_value =
                                ukm::TestUkmRecorder::GetEntryMetric(
                                    creation_entries[0].get(),
                                    ukm::builders::ClientRenderingAPI::
                                        kOffscreenCanvas_RenderingContextName)) {
                          callback_results->creation_0 = *metric_value;
                        }
                      }
                      if (creation_entries.size() >= 2u) {
                        if (const auto* metric_value =
                                ukm::TestUkmRecorder::GetEntryMetric(
                                    creation_entries[1].get(),
                                    ukm::builders::ClientRenderingAPI::
                                        kOffscreenCanvas_RenderingContextName)) {
                          callback_results->creation_1 = *metric_value;
                        }
                      }
                      if (drawn_to_entries.size() >= 1u) {
                        if (const auto* metric_value =
                                ukm::TestUkmRecorder::GetEntryMetric(
                                    drawn_to_entries[0].get(),
                                    ukm::builders::ClientRenderingAPI_DrawnTo::
                                        kOffscreenCanvas_RenderingContextDrawnToName)) {
                          callback_results->drawn_to_0 = *metric_value;
                        }
                      }
                      if (drawn_to_entries.size() >= 2u) {
                        if (const auto* metric_value =
                                ukm::TestUkmRecorder::GetEntryMetric(
                                    drawn_to_entries[1].get(),
                                    ukm::builders::ClientRenderingAPI_DrawnTo::
                                        kOffscreenCanvas_RenderingContextDrawnToName)) {
                          callback_results->drawn_to_1 = *metric_value;
                        }
                      }
                      signal_done->Run();
                    },
                    blink::Unretained(recorder), blink::Unretained(out_results),
                    blink::Unretained(done)));
            ukm::builders::DocumentCreated(global_scope->UkmSourceID())
                .Record(global_scope->UkmRecorder());
          },
          CrossThreadUnretained(worker_thread.get()),
          CrossThreadUnretained(&results),
          CrossThreadUnretained(&quit_closure)));
  run_loop.Run();

  EXPECT_EQ(results.creation_count, 2u);
  EXPECT_EQ(results.drawn_to_count, 2u);
  EXPECT_EQ(
      results.creation_0,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::kWebgl));
  EXPECT_EQ(
      results.creation_1,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::kWebgl2));
  EXPECT_EQ(
      results.drawn_to_0,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::kWebgl));
  EXPECT_EQ(
      results.drawn_to_1,
      static_cast<int>(CanvasRenderingContext::CanvasRenderingAPI::kWebgl2));

  worker_thread->Terminate();
  worker_thread->WaitForShutdownForTesting();
}

class WebGLRenderingContextBaseDefaultFeaturesTest
    : public WebGLRenderingContextBaseTest {
 protected:
  WebGLRenderingContextBaseDefaultFeaturesTest()
      : WebGLRenderingContextBaseTest(
            {kWebGLClearBeforeExport},
            {blink::features::kWebGLDiscardBackBuffer}) {}
};

// Verifies that after a frame is presented with preserveDrawingBuffer: false,
// GetImage() clears the swapped-in back buffer before releasing SharedImage
// access for the cross-context copy.
TEST_F(WebGLRenderingContextBaseDefaultFeaturesTest,
       GetImageClearsBackBufferBeforeCrossContextCopy) {
  CanvasContextCreationAttributesCore attrs;
  attrs.preserve_drawing_buffer = false;
  WebGLRenderingContextBase* gl_ctx = CreateWebGLContext(attrs);
  ASSERT_NE(gl_ctx, nullptr);

  auto* mock_gl = static_cast<MockGLES2Interface*>(ContextGL(gl_ctx));
  {
    testing::InSequence seq;
    EXPECT_CALL(*mock_gl, Clear(testing::_)).Times(testing::AtLeast(1));
    EXPECT_CALL(*mock_gl, EndSharedImageAccessDirectCHROMIUM(testing::_))
        .Times(testing::AtLeast(1));
  }

  CanvasRenderingContext* rendering_ctx = gl_ctx;
  EXPECT_NE(rendering_ctx->GetImage(), nullptr);
}

// Verifies that after a frame is presented with preserveDrawingBuffer: false,
// CopyRenderingResultsToVideoFrame() clears the swapped-in back buffer before
// releasing SharedImage access for the cross-context copy.
TEST_F(WebGLRenderingContextBaseDefaultFeaturesTest,
       CopyRenderingResultsToVideoFrameClearsBackBufferBeforeCrossContextCopy) {
  CanvasContextCreationAttributesCore attrs;
  attrs.preserve_drawing_buffer = false;
  WebGLRenderingContextBase* gl_ctx = CreateWebGLContext(attrs);
  ASSERT_NE(gl_ctx, nullptr);

  WebGraphicsContext3DVideoFramePool frame_pool(
      SharedGpuContext::ContextProviderWrapper(), media::PIXEL_FORMAT_NV12);

  auto* mock_gl = static_cast<MockGLES2Interface*>(ContextGL(gl_ctx));
  {
    testing::InSequence seq;
    EXPECT_CALL(*mock_gl, Clear(testing::_)).Times(testing::AtLeast(1));
    EXPECT_CALL(*mock_gl, EndSharedImageAccessDirectCHROMIUM(testing::_))
        .Times(testing::AtLeast(1));
  }

  CanvasRenderingContext* rendering_ctx = gl_ctx;
  rendering_ctx->CopyRenderingResultsToVideoFrame(
      &frame_pool, kBackBuffer, gfx::ColorSpace::CreateREC709(),
      base::DoNothing());
}

// Verifies that clears and draws issued while GL_RASTERIZER_DISCARD is enabled
// do not mark the WebGL2 drawing buffer as changed and therefore do not cause
// subsequent exports to expose an invalidated, un-cleared back buffer.
TEST_F(WebGLRenderingContextBaseTest,
       RasterizerDiscardDoesNotMarkCanvasChangedForExport) {
  auto* offscreen = MakeGarbageCollected<OffscreenCanvas>(
      page_holder_->GetDocument().GetExecutionContext(), gfx::Size(16, 16), 0,
      0, canvas_->GetDomNodeId());
  CanvasContextCreationAttributesCore attrs;
  attrs.preserve_drawing_buffer = false;
  auto* base_ctx =
      DynamicTo<WebGLRenderingContextBase>(offscreen->GetCanvasRenderingContext(
          page_holder_->GetDocument().GetExecutionContext(),
          CanvasRenderingContext::CanvasRenderingAPI::kWebgl2, attrs));
  ASSERT_NE(base_ctx, nullptr);
  ASSERT_TRUE(base_ctx->IsWebGL2());
  auto* gl_ctx = static_cast<WebGL2RenderingContextBase*>(base_ctx);

  WebGLProgram* program = gl_ctx->createProgram();
  ASSERT_NE(program, nullptr);
  gl_ctx->linkProgram(program);
  gl_ctx->useProgram(program);

  // Export the initial frame so the back buffer is swapped and awaiting an
  // implicit clear.
  scoped_refptr<StaticBitmapImage> initial_image =
      gl_ctx->GetDrawingBuffer()->TransferToStaticBitmapImage();
  ASSERT_NE(initial_image, nullptr);
  EXPECT_TRUE(initial_image->IsTextureBacked());

  constexpr std::array<GLfloat, 4> kRed = {1.0f, 0.0f, 0.0f, 1.0f};
  auto expect_no_back_buffer_export = [&]() {
    viz::TransferableResource resource;
    viz::ReleaseCallback release_callback;
    EXPECT_FALSE(gl_ctx->GetDrawingBuffer()->PrepareTransferableResource(
        &resource, &release_callback));

    scoped_refptr<StaticBitmapImage> exported =
        gl_ctx->GetDrawingBuffer()->TransferToStaticBitmapImage();
    ASSERT_NE(exported, nullptr);
    EXPECT_FALSE(exported->IsTextureBacked());
    SkPixmap pixmap;
    ASSERT_TRUE(
        exported->PaintImageForCurrentFrame().GetSwSkImage()->peekPixels(
            &pixmap));
    EXPECT_EQ(SK_ColorTRANSPARENT, pixmap.getColor(0, 0));
  };

  gl_ctx->enable(GL_RASTERIZER_DISCARD);

  gl_ctx->clear(GL_COLOR_BUFFER_BIT);
  expect_no_back_buffer_export();

  gl_ctx->clearBufferfv(GL_COLOR, 0, kRed, 0);
  expect_no_back_buffer_export();

  gl_ctx->drawArrays(GL_TRIANGLES, 0, 3);
  expect_no_back_buffer_export();

  // With GL_RASTERIZER_DISCARD disabled, each operation genuinely modifies the
  // drawing buffer and exports an accelerated frame.
  gl_ctx->disable(GL_RASTERIZER_DISCARD);

  gl_ctx->clear(GL_COLOR_BUFFER_BIT);
  scoped_refptr<StaticBitmapImage> clear_image =
      gl_ctx->GetDrawingBuffer()->TransferToStaticBitmapImage();
  ASSERT_NE(clear_image, nullptr);
  EXPECT_TRUE(clear_image->IsTextureBacked());

  gl_ctx->clearBufferfv(GL_COLOR, 0, kRed, 0);
  scoped_refptr<StaticBitmapImage> clear_buffer_image =
      gl_ctx->GetDrawingBuffer()->TransferToStaticBitmapImage();
  ASSERT_NE(clear_buffer_image, nullptr);
  EXPECT_TRUE(clear_buffer_image->IsTextureBacked());

  gl_ctx->drawArrays(GL_TRIANGLES, 0, 3);
  scoped_refptr<StaticBitmapImage> draw_image =
      gl_ctx->GetDrawingBuffer()->TransferToStaticBitmapImage();
  ASSERT_NE(draw_image, nullptr);
  EXPECT_TRUE(draw_image->IsTextureBacked());
}

// Tests that `texImage2D` from a `bitmaprenderer` `<canvas>` uses the
// transferred image's oriented display size (ignoring mismatched canvas
// attributes) and uploads EXIF-oriented pixels without error.
TEST_F(WebGLRenderingContextBaseTest,
       TexImage2DBitmapRendererCanvasRespectsExifOrientation) {
  WebGLRenderingContextBase* gl_ctx =
      CreateWebGLContext(CanvasContextCreationAttributesCore());
  ASSERT_NE(gl_ctx, nullptr);

  WebGLTexture* texture = gl_ctx->createTexture();
  gl_ctx->bindTexture(GL_TEXTURE_2D, texture);

  // Create a 4x2 four-quadrant image tagged EXIF 6 (90 deg CW -> 2x4).
  SkBitmap coded_bitmap;
  coded_bitmap.allocPixels(SkImageInfo::MakeN32Premul(4, 2));
  coded_bitmap.erase(SK_ColorRED, SkIRect::MakeXYWH(0, 0, 2, 1));
  coded_bitmap.erase(SK_ColorGREEN, SkIRect::MakeXYWH(2, 0, 2, 1));
  coded_bitmap.erase(SK_ColorBLUE, SkIRect::MakeXYWH(0, 1, 2, 1));
  coded_bitmap.erase(SK_ColorYELLOW, SkIRect::MakeXYWH(2, 1, 2, 1));
  coded_bitmap.setImmutable();
  auto oriented_image = UnacceleratedStaticBitmapImage::Create(
      SkImages::RasterFromBitmap(coded_bitmap),
      ImageOrientationEnum::kOriginRightTop);

  // Intentionally give the source `<canvas>` mismatched 10x10 dimensions.
  auto* src_canvas =
      MakeGarbageCollected<HTMLCanvasElement>(page_holder_->GetDocument());
  src_canvas->SetSize(gfx::Size(10, 10));
  auto* br_ctx = static_cast<ImageBitmapRenderingContext*>(
      src_canvas->GetCanvasRenderingContext(
          page_holder_->GetDocument().GetExecutionContext(), "bitmaprenderer",
          CanvasContextCreationAttributesCore()));
  ASSERT_NE(br_ctx, nullptr);
  br_ctx->transferFromImageBitmap(
      MakeGarbageCollected<ImageBitmap>(oriented_image), ASSERT_NO_EXCEPTION);

  ScriptState* script_state =
      ToScriptStateForMainWorld(page_holder_->GetDocument().GetFrame());
  ScriptState::Scope scope(script_state);
  gl_ctx->texImage2D(script_state, GL_TEXTURE_2D, 0, GL_RGBA, GL_RGBA,
                     GL_UNSIGNED_BYTE, src_canvas, ASSERT_NO_EXCEPTION);

  EXPECT_EQ(gl_ctx->getError(), static_cast<GLenum>(GL_NO_ERROR));
  auto* mock_gl = static_cast<MockGLES2Interface*>(ContextGL(gl_ctx));
  ASSERT_EQ(mock_gl->LastTexImageSize(), gfx::Size(2, 4));
  ASSERT_TRUE(mock_gl->LastTexImageHadPixels());
  // Under EXIF 6 (90 deg CW): TL=blue, TR=red, BL=yellow, BR=green.
  EXPECT_EQ(mock_gl->LastTexImageRgbaAt(0, 0),
            (std::array<uint8_t, 4>{0, 0, 255, 255}));
  EXPECT_EQ(mock_gl->LastTexImageRgbaAt(1, 0),
            (std::array<uint8_t, 4>{255, 0, 0, 255}));
  EXPECT_EQ(mock_gl->LastTexImageRgbaAt(0, 3),
            (std::array<uint8_t, 4>{255, 255, 0, 255}));
  EXPECT_EQ(mock_gl->LastTexImageRgbaAt(1, 3),
            (std::array<uint8_t, 4>{0, 255, 0, 255}));
}

// Tests that `texImage2D` preserves zero-alpha RGB bytes when orienting an
// unpremultiplied `ImageBitmap` with EXIF rotation.
TEST_F(WebGLRenderingContextBaseTest,
       TexImage2DUnpremulImageBitmapPreservesZeroAlphaRgbWithOrientation) {
  WebGLRenderingContextBase* gl_ctx =
      CreateWebGLContext(CanvasContextCreationAttributesCore());
  ASSERT_NE(gl_ctx, nullptr);

  WebGLTexture* texture = gl_ctx->createTexture();
  gl_ctx->bindTexture(GL_TEXTURE_2D, texture);

  std::array<uint8_t, 4 * 2 * 4> raw_rgba = {};
  raw_rgba[0] = 200;
  raw_rgba[1] = 100;
  raw_rgba[2] = 50;
  raw_rgba[3] = 0;
  const SkImageInfo info =
      SkImageInfo::Make(4, 2, kRGBA_8888_SkColorType, kUnpremul_SkAlphaType);
  SkBitmap unpremul_bitmap;
  unpremul_bitmap.allocPixels(info);
  unpremul_bitmap.writePixels(
      SkPixmap(info, raw_rgba.data(), info.minRowBytes()));
  unpremul_bitmap.setImmutable();

  auto oriented_image = UnacceleratedStaticBitmapImage::Create(
      SkImages::RasterFromBitmap(unpremul_bitmap),
      ImageOrientationEnum::kOriginRightTop);
  auto* image_bitmap = MakeGarbageCollected<ImageBitmap>(oriented_image);

  gl_ctx->texImage2D(GL_TEXTURE_2D, 0, GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE,
                     image_bitmap, ASSERT_NO_EXCEPTION);

  EXPECT_EQ(gl_ctx->getError(), static_cast<GLenum>(GL_NO_ERROR));
  auto* mock_gl = static_cast<MockGLES2Interface*>(ContextGL(gl_ctx));
  ASSERT_EQ(mock_gl->LastTexImageSize(), gfx::Size(2, 4));
  ASSERT_TRUE(mock_gl->LastTexImageHadPixels());
  // Coded (0, 0) rotates to oriented (1, 0) under EXIF 6 without zeroing RGB.
  EXPECT_EQ(mock_gl->LastTexImageRgbaAt(1, 0),
            (std::array<uint8_t, 4>{200, 100, 50, 0}));
}

// Tests that `texImage2D` skips the GPU copy fast path for a texture-backed
// `StaticBitmapImage` carrying a non-default EXIF orientation.
TEST_F(WebGLRenderingContextBaseTest,
       TexImage2DAcceleratedOrientedImageSkipsGpuCopyFastPath) {
  WebGLRenderingContextBase* gl_ctx =
      CreateWebGLContext(CanvasContextCreationAttributesCore());
  ASSERT_NE(gl_ctx, nullptr);

  WebGLTexture* texture = gl_ctx->createTexture();
  gl_ctx->bindTexture(GL_TEXTURE_2D, texture);

  auto provider_wrapper = SharedGpuContext::ContextProviderWrapper();
  auto* sii = provider_wrapper->ContextProvider().SharedImageInterface();
  auto client_si = sii->CreateSharedImage(
      {GetN32FormatForCanvas(), gfx::Size(4, 2), gfx::ColorSpace::CreateSRGB(),
       kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
       gpu::SharedImageUsageSet(gpu::SHARED_IMAGE_USAGE_DISPLAY_READ |
                                gpu::SHARED_IMAGE_USAGE_RASTER_READ |
                                gpu::SHARED_IMAGE_USAGE_GLES2_READ),
       "WebGLRenderingContextBaseTest"},
      gpu::kNullSurfaceHandle);
  scoped_refptr<StaticBitmapImage> accelerated_image =
      AcceleratedStaticBitmapImage::CreateFromCanvasSharedImage(
          std::move(client_si), sii->GenUnverifiedSyncToken(),
          kPremul_SkAlphaType, gfx::HDRMetadata(), provider_wrapper,
          base::PlatformThread::CurrentRef(),
          base::SingleThreadTaskRunner::GetCurrentDefault(), base::DoNothing());
  accelerated_image->SetOrientation(ImageOrientationEnum::kOriginRightTop);
  auto* image_bitmap = MakeGarbageCollected<ImageBitmap>(accelerated_image);

  gl_ctx->texImage2D(GL_TEXTURE_2D, 0, GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE,
                     image_bitmap, ASSERT_NO_EXCEPTION);

  EXPECT_EQ(gl_ctx->getError(), static_cast<GLenum>(GL_NO_ERROR));
  auto* mock_gl = static_cast<MockGLES2Interface*>(ContextGL(gl_ctx));
  // Taking `TexImageViaGPU` would allocate via `TexImage2D` with `nullptr`
  // pixels and copy the unoriented texture directly on the GPU.
  EXPECT_EQ(mock_gl->LastTexImageSize(), gfx::Size(2, 4));
  EXPECT_TRUE(mock_gl->LastTexImageHadPixels());
}

}  // namespace blink
