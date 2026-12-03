// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/gfx/output_surface_provider_webview.h"

#include <memory>

#include "android_webview/browser/gfx/gpu_service_webview.h"
#include "android_webview/browser/gfx/scoped_app_gl_state_restore.h"
#include "android_webview/browser/gfx/task_queue_webview.h"
#include "android_webview/browser/gfx/test/fake_hwui_gl_context.h"
#include "android_webview/browser/gfx/viz_compositor_thread_runner_webview.h"
#include "android_webview/common/aw_features.h"
#include "base/functional/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "components/viz/service/display/display_compositor_memory_and_task_controller.h"
#include "components/viz/service/display/output_surface.h"
#include "gpu/command_buffer/common/constants.h"
#include "gpu/command_buffer/service/shared_context_state.h"
#include "testing/gtest/include/gtest/gtest.h"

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

}  // namespace
}  // namespace android_webview
