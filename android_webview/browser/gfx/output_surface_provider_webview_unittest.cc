// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/gfx/output_surface_provider_webview.h"

#include <memory>

#include "android_webview/browser/gfx/aw_gl_surface.h"
#include "android_webview/browser/gfx/gpu_service_webview.h"
#include "android_webview/browser/gfx/scoped_app_gl_state_restore.h"
#include "android_webview/browser/gfx/task_queue_webview.h"
#include "android_webview/browser/gfx/test/fake_hwui_gl_context.h"
#include "android_webview/browser/gfx/viz_compositor_thread_runner_webview.h"
#include "android_webview/common/aw_features.h"
#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "components/viz/service/display/display_compositor_memory_and_task_controller.h"
#include "components/viz/service/display/output_surface.h"
#include "gpu/command_buffer/common/constants.h"
#include "gpu/command_buffer/service/shared_context_state.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/gl/gl_bindings.h"
#include "ui/gl/gl_display.h"

namespace android_webview {
namespace {

class OutputSurfaceProviderWebViewTest : public testing::Test {
 protected:
  void SetUp() override {
    scoped_feature_list_.InitAndEnableFeature(
        features::kWebViewSingleSharedContextState);
    task_environment_ = std::make_unique<base::test::TaskEnvironment>();
    TaskQueueWebView::GetInstance()->ResetRenderThreadForTesting();
    GpuServiceWebView::GetInstance();
    gl_context_.CreateOffscreenContext(100, 100);
    gl_context_.MakeCurrent();
  }

  void TearDown() override {
    TaskQueueWebView::GetInstance()->ResetRenderThreadForTesting();
    task_environment_.reset();
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<base::test::TaskEnvironment> task_environment_;
  FakeHWUIGLContext gl_context_;
};

// TODO(crbug.com/593026793): 100% flaky in-batch on Android CI due to
// SyncPointOrderData DCHECK failure.
TEST_F(OutputSurfaceProviderWebViewTest,
       DISABLED_SkipsLostCachedContextAndReturnsNullOutputSurface) {
  ScopedAppGLStateRestore state_restore(ScopedAppGLStateRestore::MODE_DRAW);

  auto provider1 = std::make_unique<OutputSurfaceProviderWebView>(
      /*vulkan_context_provider=*/nullptr);
  ASSERT_TRUE(provider1->shared_context_state());
  EXPECT_FALSE(provider1->shared_context_state()->context_lost());

  // Marking the cached SharedContextState lost must prevent subsequent
  // providers from reusing the lost context, and CreateOutputSurface() on a
  // lost context must return null cleanly.
  provider1->shared_context_state()->MarkContextLost(gpu::error::kOutOfMemory);
  ASSERT_TRUE(provider1->shared_context_state()->context_lost());

  bool created_output_surface = true;
  VizCompositorThreadRunnerWebView::GetInstance()->ScheduleOnVizAndBlock(
      base::BindOnce(
          [](OutputSurfaceProviderWebView* provider, bool* out_created) {
            auto controller = provider->CreateDisplayController();
            auto surface = provider->CreateOutputSurface(controller.get());
            *out_created = (surface != nullptr);
          },
          base::Unretained(provider1.get()), &created_output_surface));
  EXPECT_FALSE(created_output_surface);

  auto provider2 = std::make_unique<OutputSurfaceProviderWebView>(
      /*vulkan_context_provider=*/nullptr);
  ASSERT_TRUE(provider2->shared_context_state());
  EXPECT_NE(provider1->shared_context_state().get(),
            provider2->shared_context_state().get());
  EXPECT_FALSE(provider2->shared_context_state()->context_lost());

  // Keep `provider2`'s context current for ~SharedContextState() teardown.
  provider2->shared_context_state()->MakeCurrent(nullptr);
  provider2.reset();
  provider1.reset();
}

TEST_F(OutputSurfaceProviderWebViewTest,
       SharedContextSurvivesProviderDestruction) {
  ScopedAppGLStateRestore state_restore(ScopedAppGLStateRestore::MODE_DRAW);

  auto provider1 = std::make_unique<OutputSurfaceProviderWebView>(
      /*vulkan_context_provider=*/nullptr);
  ASSERT_TRUE(provider1->shared_context_state());
  EXPECT_FALSE(provider1->shared_context_state()->context_lost());

  auto provider2 = std::make_unique<OutputSurfaceProviderWebView>(
      /*vulkan_context_provider=*/nullptr);
  ASSERT_TRUE(provider2->shared_context_state());
  EXPECT_FALSE(provider2->shared_context_state()->context_lost());
  EXPECT_EQ(provider1->shared_context_state().get(),
            provider2->shared_context_state().get());

  // Destroying a non-first provider while its own `gl_surface()` is current
  // frees that surface immediately. ~OutputSurfaceProviderWebView() must detach
  // `last_current_surface_` so a subsequent MakeCurrent(nullptr) on a surviving
  // provider does not dereference the freed surface.
  ASSERT_TRUE(provider2->shared_context_state()->MakeCurrent(
      provider2->gl_surface().get()));
  provider2.reset();
  EXPECT_TRUE(provider1->shared_context_state()->MakeCurrent(nullptr));

  auto provider3 = std::make_unique<OutputSurfaceProviderWebView>(
      /*vulkan_context_provider=*/nullptr);
  ASSERT_TRUE(provider3->shared_context_state());
  EXPECT_EQ(provider1->shared_context_state().get(),
            provider3->shared_context_state().get());

  // Destroying the first provider while another provider still shares the
  // context must leave `gr_context_options_provider_` and
  // `last_current_surface_` valid.
  ASSERT_TRUE(provider1->shared_context_state()->MakeCurrent(
      provider1->gl_surface().get()));
  provider1.reset();
  EXPECT_TRUE(provider3->shared_context_state()->MakeCurrent(nullptr));

  // Leaving `provider3`'s own `gl_surface()` current on final teardown also
  // verifies ~OutputSurfaceProviderWebView() switches to the context's default
  // surface before destroying `gl_surface_` and `~SharedContextState()`.
  EXPECT_TRUE(provider3->shared_context_state()->MakeCurrent(
      provider3->gl_surface().get()));
  provider3.reset();
}

TEST_F(OutputSurfaceProviderWebViewTest,
       DestroyLostSharedProviderAfterReleaseCurrentDoesNotCrash) {
  gl_context_.SetStencilTestEnabled(true);
  ScopedAppGLStateRestore state_restore(ScopedAppGLStateRestore::MODE_DRAW);

  auto provider1 = std::make_unique<OutputSurfaceProviderWebView>(
      /*vulkan_context_provider=*/nullptr);
  auto provider2 = std::make_unique<OutputSurfaceProviderWebView>(
      /*vulkan_context_provider=*/nullptr);
  ASSERT_TRUE(provider1->shared_context_state());
  ASSERT_TRUE(provider2->shared_context_state());
  ASSERT_TRUE(provider1->gl_surface());
  ASSERT_TRUE(provider2->gl_surface());

  // Allocate external stencil FBOs and BlitContexts on both providers so
  // teardown exercises both the live cleanup path (`provider1`) and the
  // lost/abandoned path (`provider2`).
  auto init_external_stencil = [](OutputSurfaceProviderWebView* provider) {
    gpu::SharedContextState* context_state =
        provider->shared_context_state().get();
    AwGLSurface* surface = provider->gl_surface().get();
    ASSERT_TRUE(context_state->MakeCurrent(surface));
    const bool is_angle = surface->is_angle();
    if (is_angle) {
      eglAcquireExternalContextANGLE(context_state->display()->GetDisplay(),
                                     surface->GetHandle());
    }
    gfx::Size viewport(16, 16);
    gfx::Rect clip(0, 0, 16, 16);
    gfx::Transform transform;
    surface->RecalculateClipAndTransform(&viewport, &clip, &transform);
    if (is_angle) {
      eglReleaseExternalContextANGLE(context_state->display()->GetDisplay());
    }
    ASSERT_TRUE(surface->HasExternalStencilFramebuffer());
  };
  ASSERT_NO_FATAL_FAILURE(init_external_stencil(provider1.get()));
  ASSERT_NO_FATAL_FAILURE(init_external_stencil(provider2.get()));

  scoped_refptr<AwGLSurface> surface1 = provider1->gl_surface();
  scoped_refptr<AwGLSurface> surface2 = provider2->gl_surface();

  // Tear down `provider1` while the shared context is healthy (exercising live
  // external-stencil cleanup and Skia reset for surviving providers), then
  // release current (clearing the current GL context on ANGLE), mark the
  // surviving shared context lost, and destroy `provider2`. Teardown must
  // abandon `provider2`'s external stencil resources without attempting GL
  // calls with a lost or null current context.
  provider1.reset();
  EXPECT_FALSE(surface1->HasExternalStencilFramebuffer());

  provider2->shared_context_state()->ReleaseCurrent(nullptr);
  provider2->shared_context_state()->MarkContextLost(gpu::error::kOutOfMemory);
  provider2.reset();
  EXPECT_FALSE(surface2->HasExternalStencilFramebuffer());
}

}  // namespace
}  // namespace android_webview
