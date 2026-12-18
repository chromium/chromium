// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/gfx/output_surface_provider_webview.h"

#include <optional>
#include <utility>

#include "android_webview/browser/gfx/aw_gl_surface_external_stencil.h"
#include "android_webview/browser/gfx/aw_vulkan_context_provider.h"
#include "android_webview/browser/gfx/gpu_service_webview.h"
#include "android_webview/browser/gfx/skia_output_surface_dependency_webview.h"
#include "android_webview/browser/gfx/task_queue_webview.h"
#include "android_webview/common/aw_features.h"
#include "android_webview/common/crash_reporter/crash_keys.h"
#include "android_webview/common/gfx/aw_gr_context_options_provider.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/strings/string_number_conversions.h"
#include "components/crash/core/common/crash_key.h"
#include "components/viz/common/features.h"
#include "components/viz/service/display_embedder/skia_output_surface_impl.h"
#include "gpu/command_buffer/service/feature_info.h"
#include "gpu/command_buffer/service/single_task_sequence.h"
#include "gpu/config/gpu_finch_features.h"
#include "gpu/config/gpu_switches.h"
#include "ui/base/ui_base_switches.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gl/angle_implementation.h"
#include "ui/gl/gl_bindings.h"
#include "ui/gl/gl_context.h"
#include "ui/gl/gl_display.h"
#include "ui/gl/gl_implementation.h"
#include "ui/gl/gl_share_group.h"
#include "ui/gl/gl_surface.h"
#include "ui/gl/gl_surface_egl.h"
#include "ui/gl/gl_switches.h"
#include "ui/gl/gl_utils.h"
#include "ui/gl/init/gl_factory.h"

namespace android_webview {

namespace {

using GLSurfaceContextPair =
    std::pair<scoped_refptr<gl::GLSurface>, scoped_refptr<gl::GLContext>>;

const AwGrContextOptionsProvider* GetGrContextOptionsProvider() {
  // AwGrContextOptionsProvider is stateless, and SharedContextState stores a
  // raw pointer to it. Keep a process-lifetime instance so the pointer cannot
  // dangle when a shared SharedContextState outlives the first WebView.
  static base::NoDestructor<AwGrContextOptionsProvider> provider;
  return provider.get();
}

bool ShouldCreateUnusedGLContextForVulkan() {
  if (base::FeatureList::IsEnabled(::features::kSkipDisabledGLContextOnDrDC)) {
    return false;
  }
  // ANGLE's Vulkan backend is not thread-safe without share group locks when
  // WebView creates a second GL context. https://crbug.com/577276072
  if (gl::GetANGLEImplementation() == gl::ANGLEImplementation::kVulkan &&
      base::FeatureList::IsEnabled(
          ::features::kSkipDisabledGLContextForANGLEVulkan)) {
    return false;
  }
  return true;
}

GLSurfaceContextPair GetRealContextForVulkan() {
  // ANGLE's Vulkan backend is not thread-safe without share group locks when
  // WebView creates a second GL context. https://crbug.com/577276072
  if (gl::GetANGLEImplementation() == gl::ANGLEImplementation::kVulkan) {
    CHECK(!base::FeatureList::IsEnabled(
        ::features::kSkipDisabledGLContextForANGLEVulkan));
  }

  static base::NoDestructor<base::WeakPtr<gl::GLSurface>> cached_surface;
  static base::NoDestructor<base::WeakPtr<gl::GLContext>> cached_context;

  scoped_refptr<gl::GLSurface> surface = cached_surface.get()->get();
  scoped_refptr<gl::GLContext> context = cached_context.get()->get();
  if (surface && context)
    return std::make_pair(std::move(surface), std::move(context));

  surface = gl::init::CreateOffscreenGLSurface(gl::GetDefaultDisplayEGL(),
                                               gfx::Size(1, 1));
  DCHECK(surface);
  // Allow context and surface to be null and just fallback to
  // not having any real EGL context in that case instead of crashing.
  if (surface) {
    gl::GLContextAttribs attribs;

    // This context is used on the GPU thread. We must avoid it being put in a
    // virtualization group with contexts that Chrome creates and uses on other
    // threads to avoid EGL_BAD_ACCESS errors when ANGLE tries to make the
    // underlying native context current on multiple threads simultaneously.
    attribs.angle_context_virtualization_group_number =
        gl::AngleContextVirtualizationGroup::kWebViewRenderThread;

    context = gl::init::CreateGLContext(nullptr, surface.get(), attribs);
  }
  DCHECK(context);

  if (surface)
    *cached_surface.get() = surface->AsWeakPtr();
  if (context)
    *cached_context.get() = context->AsWeakPtr();
  return std::make_pair(std::move(surface), std::move(context));
}

scoped_refptr<gpu::SharedContextState> CreateSharedContextStateHelper(
    AwVulkanContextProvider* vulkan_context_provider,
    const AwGrContextOptionsProvider* gr_context_options_provider,
    bool enable_vulkan,
    gl::GLSurface* gl_surface,
    GLSurfaceContextPair real_context) {
  gl::GLDisplayEGL* display = gl::GLSurfaceEGL::GetGLDisplayEGL();
  const bool is_angle =
      !enable_vulkan && display->ext->b_EGL_ANGLE_external_context_and_surface;

  scoped_refptr<gl::GLContext> gl_context;
  gpu::GpuDriverBugWorkarounds workarounds(
      GpuServiceWebView::GetInstance()
          ->gpu_feature_info()
          .enabled_gpu_driver_bug_workarounds);

  bool context_made_current = true;
  if (!enable_vulkan || ShouldCreateUnusedGLContextForVulkan()) {
    // ANGLE's Vulkan backend is not thread-safe without share group locks when
    // WebView creates a second GL context. https://crbug.com/577276072
    if (!enable_vulkan) {
      CHECK_NE(gl::GetANGLEImplementation(), gl::ANGLEImplementation::kVulkan);
    } else if (gl::GetANGLEImplementation() ==
               gl::ANGLEImplementation::kVulkan) {
      CHECK(!base::FeatureList::IsEnabled(
          ::features::kSkipDisabledGLContextForANGLEVulkan));
    }
    // If failed to create real context for vulkan, just fallback to using
    // GLNonOwnedContext instead of crashing.
    if (enable_vulkan && real_context.second) {
      gl_context = std::move(real_context.second);
    } else {
      auto share_group = base::MakeRefCounted<gl::GLShareGroup>();
      gl::GLContextAttribs attribs;
      // For ANGLE EGL, we need to create ANGLE context from the current native
      // EGL context and restore state of the native EGL context when releasing
      // the ANGLE context.
      attribs.angle_create_from_external_context = is_angle;

      // By default client arrays are disabled as they are not supported by
      // Chrome's IPC architecture. However, they are required for WebView's
      // usage (in particular, for supporting complex clips).
      attribs.allow_client_arrays = true;

      // Skip validation when dcheck is off.
#if DCHECK_IS_ON()
      attribs.can_skip_validation = false;
#else
      attribs.can_skip_validation = true;
#endif
      gl_context =
          gl::init::CreateGLContext(share_group.get(), gl_surface, attribs);
      if (gl_context) {
        context_made_current = gl_context->MakeCurrent(gl_surface);
      } else {
        context_made_current = false;
      }
    }
  }

  // Context loss is checked and handled on RenderThread in
  // HardwareRenderer::CrashOnContextLoss(), so no immediate OnContextLost
  // callback handler is required here.
  auto shared_context_state = base::MakeRefCounted<gpu::SharedContextState>(
      std::move(gl_context), /*use_virtualized_gl_contexts=*/false,
      base::DoNothing(),
      GpuServiceWebView::GetInstance()->gpu_preferences().gr_context_type,
      vulkan_context_provider, /*dawn_context_provider=*/nullptr,
      /*peak_memory_monitor=*/nullptr,
      /*direct_rendering_display_compositor_enabled=*/false,
      /*created_on_compositor_gpu_thread=*/false, gr_context_options_provider);
  bool initialized = enable_vulkan || context_made_current;
  if (initialized && !enable_vulkan) {
    initialized = shared_context_state->InitializeGL(
        GpuServiceWebView::GetInstance()->gpu_preferences(), workarounds,
        GpuServiceWebView::GetInstance()->gpu_feature_info());
  }

  if (initialized) {
    initialized = shared_context_state->InitializeSkia(
        GpuServiceWebView::GetInstance()->gpu_preferences(), workarounds);
  }

  if (!initialized && !shared_context_state->context_lost()) {
    shared_context_state->MarkContextLost(
        (!enable_vulkan && !context_made_current)
            ? gpu::error::kMakeCurrentFailed
            : gpu::error::kUnknown);
  }

  return shared_context_state;
}

scoped_refptr<gpu::SharedContextState> GetOrCreateSharedContextState(
    AwVulkanContextProvider* vulkan_context_provider,
    const AwGrContextOptionsProvider* gr_context_options_provider,
    bool enable_vulkan,
    gl::GLSurface* gl_surface,
    GLSurfaceContextPair real_context) {
  static base::NoDestructor<base::WeakPtr<gpu::SharedContextState>>
      cached_shared_context_state;
  // The `is_angle` value which was used to create the cached
  // SharedContextState. Note that this can not be recomputed from the cached
  // SharedContextState's GLVersionInfo: the latter is derived from GL_RENDERER,
  // which reports ANGLE whenever the underlying driver is ANGLE - including
  // when Android itself uses ANGLE as the system GLES driver while Chrome runs
  // on native EGL. `is_angle` below instead answers the question we care about
  // here, namely whether *our* EGL implementation is ANGLE.
  static std::optional<bool> cached_is_angle;

  gl::GLDisplayEGL* display = gl::GLSurfaceEGL::GetGLDisplayEGL();
  const bool is_angle =
      !enable_vulkan && display->ext->b_EGL_ANGLE_external_context_and_surface;

  if (*cached_shared_context_state &&
      !(*cached_shared_context_state)->context_lost()) {
    auto* shared_context_state = cached_shared_context_state->get();
    // Validate that the existing SharedContextState has the same properties
    // we would use if creating a new one.
    CHECK_EQ(shared_context_state->IsUsingGL(), !enable_vulkan);
    CHECK_EQ(
        shared_context_state->gr_context_type(),
        GpuServiceWebView::GetInstance()->gpu_preferences().gr_context_type);
    CHECK(!shared_context_state->use_virtualized_gl_contexts());
    if (enable_vulkan) {
      CHECK_EQ(shared_context_state->vk_context_provider(),
               vulkan_context_provider);
    } else {
      CHECK(shared_context_state->feature_info());
      CHECK_EQ(cached_is_angle.value(), is_angle);
    }
    return base::WrapRefCounted(shared_context_state);
  }

  // To avoid confusion of sharing the first WebView's gl_surface_ globally,
  // we create an independent dummy surface for the SharedContextState.
  scoped_refptr<gl::GLSurface> dummy_surface;

  if (enable_vulkan) {
    if (real_context.first) {
      dummy_surface =
          base::MakeRefCounted<AwGLSurface>(display, real_context.first);
    }
  } else {
    // SharedContextState only uses this as a default anchor surface, so
    // a basic AwGLSurface is sufficient instead of AwGLSurfaceExternalStencil.
    dummy_surface = base::MakeRefCounted<AwGLSurface>(display, is_angle);
  }

  if (dummy_surface) {
    dummy_surface->Initialize(gl::GLSurfaceFormat());
  }

  scoped_refptr<gpu::SharedContextState> shared_context_state =
      CreateSharedContextStateHelper(
          vulkan_context_provider, gr_context_options_provider, enable_vulkan,
          dummy_surface ? dummy_surface.get() : gl_surface,
          std::move(real_context));

  if (!shared_context_state->context_lost()) {
    *cached_shared_context_state = shared_context_state->GetWeakPtr();
    cached_is_angle = is_angle;
  }
  return shared_context_state;
}

// Destroys any allocated external-stencil GL resources on `gl_surface`,
// bracketing ANGLE teardown with external context acquire/release. Returns true
// if live GL teardown ran (which mutates raw GL bindings outside Skia's state
// tracker).
bool DestroyExternalStencilOnTeardown(
    AwGLSurface* gl_surface,
    gpu::SharedContextState* shared_context_state,
    gl::GLSurface* default_surface,
    bool has_context) {
  if (!gl_surface->HasExternalStencilFramebuffer()) {
    return false;
  }
  if (!gl_surface->is_angle()) {
    gl_surface->DestroyExternalStencilFramebuffer(has_context);
    return has_context;
  }
  // On ANGLE, ScopedAppGLStateRestoreImplAngle does not save/restore HWUI's
  // native GL state; bracket raw GL teardown with ANGLE external context
  // acquire/release so ANGLE syncs from and restores HWUI.
  if (has_context && default_surface && default_surface->GetHandle() &&
      shared_context_state->display()) {
    eglAcquireExternalContextANGLE(
        shared_context_state->display()->GetDisplay(),
        default_surface->GetHandle());
    gl_surface->DestroyExternalStencilFramebuffer(/*has_context=*/true);
    eglReleaseExternalContextANGLE(
        shared_context_state->display()->GetDisplay());
    return true;
  }
  // Abandon GL handles without issuing GL calls when the context or surface is
  // unavailable/lost.
  gl_surface->DestroyExternalStencilFramebuffer(/*has_context=*/false);
  return false;
}

}  // namespace

OutputSurfaceProviderWebView::OutputSurfaceProviderWebView(
    AwVulkanContextProvider* vulkan_context_provider)
    : vulkan_context_provider_(vulkan_context_provider) {
  // Should be kept in sync with compositor_impl_android.cc.
  renderer_settings_.allow_antialiasing = false;
  renderer_settings_.highp_threshold_min = 2048;

  // Webview does not own the surface so should not clear it.
  renderer_settings_.should_clear_root_render_pass = false;

  enable_vulkan_ = ::features::IsUsingVulkan();
  DCHECK(!enable_vulkan_ || vulkan_context_provider_);

  auto* command_line = base::CommandLine::ForCurrentProcess();
  debug_settings_.tint_composited_content =
      command_line->HasSwitch(switches::kTintCompositedContent);

  InitializeContext();
}

OutputSurfaceProviderWebView::~OutputSurfaceProviderWebView() {
  if (!gl_surface_) {
    return;
  }
  // We must destroy |gl_surface_| before |shared_context_state_|, so we will
  // still have context. Note that with ANGLE we are not actually guaranteed
  // to have a current context at this point, so ensure that it is current
  // here (if not using ANGLE,
  // RenderThreadManager::DestroyHardwareRendererOnRT() ensures that there is
  // a current context via its creation of a ScopedAppGLStateRestoreImpl
  // instance, which creates a placeholder context). NOTE:
  // |shared_context_state_| holds a ref to surface, but it explicitly drops
  // it before releasing the context.
  if (shared_context_state_) {
    gl::GLSurface* const default_surface =
        shared_context_state_->context() ? shared_context_state_->surface()
                                         : nullptr;
    // Make `default_surface` current (rather than `gl_surface_`) so
    // `last_current_surface_` cannot dangle once `gl_surface_` is destroyed,
    // while keeping the context current for `~SharedContextState()` if this
    // was the last reference.
    const bool has_context =
        !shared_context_state_->context_lost() &&
        shared_context_state_->MakeCurrent(default_surface);
    // Given this surface is held by gl::GLContext as a default surface,
    // releasing it here doesn't result in destruction of the GL objects
    // (namely the stencil buffer) when it's released. As a result, when the
    // surface is finally destroyed (happens when the context that also holds
    // that is destroyed), the stencil buffer is destroyed on a wrong context
    // resulting in a no context crash. Thus, explicitly ask to destroy the fb
    // here.
    const bool destroyed_external_stencil = DestroyExternalStencilOnTeardown(
        gl_surface_.get(), shared_context_state_.get(), default_surface,
        has_context);
    if (!shared_context_state_->HasOneRef() && has_context &&
        destroyed_external_stencil) {
      // DestroyExternalStencilFramebuffer() issues raw GL calls (e.g.
      // glBindFramebuffer/glBindTexture) outside Skia's state tracker. When
      // another WebView keeps `shared_context_state_` alive, reset Skia's GL
      // state cache so surviving WebViews do not draw with stale bindings.
      shared_context_state_->PessimisticallyResetGrContext();
    }
    if (shared_context_state_->context_lost() ||
        default_surface != gl_surface_.get()) {
      shared_context_state_->ReleaseCurrent(gl_surface_.get());
    }
  } else {
    gl_surface_->DestroyExternalStencilFramebuffer(/*has_context=*/false);
  }
  gl_surface_.reset();
}

void OutputSurfaceProviderWebView::InitializeContext() {
  DCHECK(!shared_context_state_) << "InitializeContext() called twice";
  gl::GLDisplayEGL* display = gl::GLSurfaceEGL::GetGLDisplayEGL();
  // If EGL supports EGL_ANGLE_external_context_and_surface, then we will create
  // an ANGLE context for the current native GL context.
  const bool is_angle =
      !enable_vulkan_ && display->ext->b_EGL_ANGLE_external_context_and_surface;

  GLSurfaceContextPair real_context;
  if (enable_vulkan_) {
    DCHECK(!is_angle);
    if (ShouldCreateUnusedGLContextForVulkan()) {
      real_context = GetRealContextForVulkan();
      gl_surface_ =
          base::MakeRefCounted<AwGLSurface>(display, real_context.first);
    }
  } else {
    // We need to draw to FBO for External Stencil support with SkiaRenderer
    gl_surface_ =
        base::MakeRefCounted<AwGLSurfaceExternalStencil>(display, is_angle);
  }
  if (gl_surface_) {
    bool result = gl_surface_->Initialize(gl::GLSurfaceFormat());
    DCHECK(result);
  }

  const AwGrContextOptionsProvider* gr_context_options_provider =
      GetGrContextOptionsProvider();
  if (base::FeatureList::IsEnabled(
          features::kWebViewSingleSharedContextState)) {
    shared_context_state_ = GetOrCreateSharedContextState(
        vulkan_context_provider_, gr_context_options_provider, enable_vulkan_,
        gl_surface_.get(), std::move(real_context));
    return;
  }

  shared_context_state_ = CreateSharedContextStateHelper(
      vulkan_context_provider_, gr_context_options_provider, enable_vulkan_,
      gl_surface_.get(), std::move(real_context));
}

std::unique_ptr<viz::DisplayCompositorMemoryAndTaskController>
OutputSurfaceProviderWebView::CreateDisplayController() {
  DCHECK(shared_context_state_)
      << "InitializeContext() must be called before CreateOutputSurface()";

  auto skia_dependency = std::make_unique<SkiaOutputSurfaceDependencyWebView>(
      TaskQueueWebView::GetInstance(), GpuServiceWebView::GetInstance(),
      shared_context_state_.get(), gl_surface_.get(), vulkan_context_provider_);
  return std::make_unique<viz::DisplayCompositorMemoryAndTaskController>(
      std::move(skia_dependency));
}

std::unique_ptr<viz::OutputSurface>
OutputSurfaceProviderWebView::CreateOutputSurface(
    viz::DisplayCompositorMemoryAndTaskController*
        display_compositor_controller) {
  DCHECK(shared_context_state_)
      << "InitializeContext() must be called before CreateOutputSurface()";
  DCHECK(display_compositor_controller)
      << "CreateDisplayController() must be called before "
         "CreateOutputSurface()";
  return viz::SkiaOutputSurfaceImpl::Create(
      display_compositor_controller, renderer_settings_, debug_settings());
}

}  // namespace android_webview
