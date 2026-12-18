// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/service/display_embedder/compositor_gpu_thread.h"

#include <utility>

#include "base/allocator/partition_alloc_support.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/memory_coordinator/utils.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/bind_post_task.h"
#include "build/build_config.h"
#include "components/viz/common/features.h"
#include "components/viz/common/switches.h"
#include "gpu/command_buffer/service/feature_info.h"
#include "gpu/command_buffer/service/gpu_task_priority.h"
#include "gpu/command_buffer/service/vulkan_context_provider.h"
#include "gpu/config/gpu_finch_features.h"
#include "gpu/ipc/common/gpu_client_ids.h"
#include "gpu/ipc/service/gpu_channel_manager.h"
#include "gpu/vulkan/buildflags.h"
#include "ui/gl/angle_implementation.h"
#include "ui/gl/gl_bindings.h"
#include "ui/gl/gl_context.h"
#include "ui/gl/gl_features.h"
#include "ui/gl/gl_implementation.h"
#include "ui/gl/gl_surface_egl.h"
#include "ui/gl/init/gl_factory.h"

#if BUILDFLAG(ENABLE_VULKAN)
#include "gpu/command_buffer/service/vulkan_in_process_context_provider.h"
#include "gpu/vulkan/vulkan_device_queue.h"
#include "gpu/vulkan/vulkan_implementation.h"
#endif

#if BUILDFLAG(SKIA_USE_DAWN)
#include "gpu/command_buffer/service/dawn_context_provider.h"
#endif

namespace viz {

#if BUILDFLAG(IS_ANDROID)
namespace {

void MaybePrewarmSharedContextState(CompositorGpuThread* compositor_gpu_thread,
                                    gpu::GrContextType gr_context_type) {
  DCHECK(!compositor_gpu_thread->task_runner()->BelongsToCurrentThread());
  if (gr_context_type == gpu::GrContextType::kNone) {
    // GrContextType::kNone has no Skia compositor context to initialize, and
    // SharedContextState::IsUsingGL() treats kNone as GL-backed, so creating a
    // SharedContextState without a GLContext under kSkipDisabledGLContextOnDrDC
    // crashes CleanUp() in MakeCurrent(nullptr).
    return;
  }
  // On non-GL backends without ANGLE/Vulkan, GetSharedContextState()
  // creates an unused DrDC GLContext unless kSkipDisabledGLContextOnDrDC
  // is enabled, which contends with early startup CPU. Keep prewarm gated
  // on kSkipDisabledGLContextOnDrDC for consistent trial eligibility.
  if (gr_context_type != gpu::GrContextType::kGL &&
      !base::FeatureList::IsEnabled(features::kSkipDisabledGLContextOnDrDC)) {
    return;
  }
  // Check the prewarm feature last so ineligible configurations (such as
  // non-GL backends without kSkipDisabledGLContextOnDrDC) do not enroll in the
  // trial from CompositorGpuThread creation.
  if (!base::FeatureList::IsEnabled(
          features::kAndroidEarlyGpuChannelAndCompositorPrewarm)) {
    return;
  }
  // Safe with base::Unretained: ~CompositorGpuThread() calls
  // base::Thread::Stop(), joining all queued tasks before destruction and
  // before GpuServiceImpl resets `gpu_channel_manager_`.
  compositor_gpu_thread->task_runner()->PostTask(
      FROM_HERE,
      base::BindOnce(
          base::IgnoreResult(&CompositorGpuThread::GetSharedContextState),
          base::Unretained(compositor_gpu_thread)));
}

}  // namespace
#endif

// static
std::unique_ptr<CompositorGpuThread> CompositorGpuThread::Create(
    const CreateParams& params) {
  DCHECK(params.gpu_channel_manager);

#if DCHECK_IS_ON()
#if BUILDFLAG(IS_ANDROID)
  // When using angle via enabling passthrough command decoder on android, angle
  // context virtualization group extension should be enabled. Also since angle
  // currently always enables this extension with GL backend, we are adding
  // DCHECK() to ensure that instead of enabling/disabling DrDc based on the
  // extension.
  if (gl::GetGLImplementation() == gl::kGLImplementationEGLANGLE &&
      gl::GetANGLEImplementation() == gl::ANGLEImplementation::kOpenGLES) {
    gl::GLDisplayEGL* display_egl = params.display->GetAs<gl::GLDisplayEGL>();
    DCHECK(display_egl->ext->b_EGL_ANGLE_context_virtualization);
  }
#endif
#endif  // DCHECK_IS_ON()

  auto compositor_gpu_thread = base::WrapUnique(new CompositorGpuThread(
      params.gpu_channel_manager, params.display, params.enable_watchdog));

#if BUILDFLAG(ENABLE_VULKAN)
  // Create a VulkanContextProvider.
  if (params.vulkan_implementation && params.device_queue) {
    auto* device_queue = params.device_queue.get();
    auto compositor_thread_device_queue =
        std::make_unique<gpu::VulkanDeviceQueue>(
            params.vulkan_implementation->GetVulkanInstance());
    if (!compositor_thread_device_queue->InitializeForCompositorGpuThread(
            device_queue->GetVulkanPhysicalDevice(),
            device_queue->GetVulkanDevice(), device_queue->GetVulkanQueue(),
            device_queue->GetVulkanQueueLockContext(),
            device_queue->GetVulkanQueueIndex(),
            device_queue->enabled_extensions(),
            device_queue->enabled_device_features_2(),
            device_queue->vma_allocator())) {
      compositor_thread_device_queue->Destroy();
      return nullptr;
    }
    compositor_gpu_thread->vulkan_context_provider_ =
        gpu::VulkanInProcessContextProvider::CreateForCompositorGpuThread(
            params.vulkan_implementation,
            std::move(compositor_thread_device_queue),
            params.gpu_channel_manager->gpu_preferences()
                .vulkan_sync_cpu_memory_limit);
  }
#endif

#if BUILDFLAG(SKIA_USE_DAWN)
  if (params.gpu_channel_manager->gpu_preferences().gr_context_type ==
      gpu::GrContextType::kGraphiteDawn) {
    compositor_gpu_thread->dawn_context_provider_ =
        gpu::DawnContextProvider::CreateWithSharedDevice(
            params.dawn_context_provider);
  }
#endif

  if (!compositor_gpu_thread->Initialize()) {
    return nullptr;
  }
#if BUILDFLAG(IS_ANDROID)
  MaybePrewarmSharedContextState(
      compositor_gpu_thread.get(),
      params.gpu_channel_manager->gpu_preferences().gr_context_type);
#endif
  return compositor_gpu_thread;
}

CompositorGpuThread::CompositorGpuThread(
    gpu::GpuChannelManager* gpu_channel_manager,
    gl::GLDisplay* display,
    bool enable_watchdog)
    : base::Thread("CompositorGpuThread"),
      gpu_channel_manager_(gpu_channel_manager),
      enable_watchdog_(enable_watchdog),
      display_(display),
      weak_ptr_factory_(this) {}

CompositorGpuThread::~CompositorGpuThread() {
  base::Thread::Stop();
}

// static
bool CompositorGpuThread::ShouldInitializeGL(
    gpu::GrContextType gr_context_type) {
  const bool needs_gl = gr_context_type == gpu::GrContextType::kGL;
  const bool skip_for_angle_vulkan =
      gl::GetANGLEImplementation() == gl::ANGLEImplementation::kVulkan &&
      base::FeatureList::IsEnabled(
          features::kSkipDisabledGLContextForANGLEVulkan);
  const bool init_gl =
      needs_gl ||
      (!base::FeatureList::IsEnabled(features::kSkipDisabledGLContextOnDrDC) &&
       !skip_for_angle_vulkan);

  if (init_gl && (needs_gl || skip_for_angle_vulkan)) {
    // ANGLE's Vulkan backend is not thread-safe without share group locks
    // when DrDC creates a second GL context. https://crbug.com/577276072
    CHECK_NE(gl::GetANGLEImplementation(), gl::ANGLEImplementation::kVulkan);
  }
  return init_gl;
}

scoped_refptr<gpu::SharedContextState>
CompositorGpuThread::GetSharedContextState() {
  DCHECK(task_runner()->BelongsToCurrentThread());

  if (shared_context_state_ && !shared_context_state_->context_lost())
    return shared_context_state_;

  // Cleanup the previous context if any.
  gpu::SharedContextState::ClearForCurrentThread();
  shared_context_state_.reset();

  const auto& gpu_preferences = gpu_channel_manager_->gpu_preferences();
  const bool init_gl = ShouldInitializeGL(gpu_preferences.gr_context_type);

  scoped_refptr<gl::GLContext> context;
  if (init_gl) {
    // Create a new share group. Note that this share group is different from
    // the share group which gpu main thread uses.
    auto share_group = base::MakeRefCounted<gl::GLShareGroup>();
    scoped_refptr<gl::GLSurface> surface =
        gl::init::CreateOffscreenGLSurface(display_, gfx::Size());

    const bool use_passthrough_decoder =
        gpu_preferences.use_passthrough_cmd_decoder;
    gl::GLContextAttribs attribs =
        gpu::gles2::GenerateGLContextAttribsForCompositor(
            use_passthrough_decoder);
    attribs.angle_context_virtualization_group_number =
        gl::AngleContextVirtualizationGroup::kDrDc;

    attribs.can_skip_validation = !features::IsANGLEValidationEnabled();

    // Compositor thread context doesn't need access textures and semaphores
    // created with other contexts.
    attribs.global_texture_share_group = false;
    attribs.global_semaphore_share_group = false;

    // Create a new gl context. Note that this gl context is not part of same
    // share group which gpu main thread uses. Hence this context does not share
    // GL resources with the contexts created on gpu main thread.
    context =
        gl::init::CreateGLContext(share_group.get(), surface.get(), attribs);
    if (!context) {
      LOG(ERROR) << "Failed to create shared context";
      return nullptr;
    }

    const auto& gpu_feature_info = gpu_channel_manager_->gpu_feature_info();
    gpu_feature_info.ApplyToGLContext(context.get());

    if (!context->MakeCurrent(surface.get())) {
      LOG(ERROR) << "Failed to make context current";
      return nullptr;
    }
  }

  const auto& workarounds = gpu_channel_manager_->gpu_driver_bug_workarounds();

  // Create a SharedContextState.
  auto shared_context_state = base::MakeRefCounted<gpu::SharedContextState>(
      std::move(context),
      /*use_virtualized_gl_contexts=*/false,
      gpu_channel_manager_->GetContextLostCallback(),
      gpu_preferences.gr_context_type,
#if BUILDFLAG(ENABLE_VULKAN)
      vulkan_context_provider_.get(),
#else
      /*vulkan_context_provider=*/nullptr,
#endif
#if BUILDFLAG(SKIA_USE_DAWN)
      dawn_context_provider_.get(),
#else
      /*dawn_context_provider=*/nullptr,
#endif
      gpu_channel_manager_->peak_memory_monitor(),
      /*direct_rendering_display_compositor_enabled=*/true,
      /*created_on_compositor_gpu_thread=*/true);

  // Initialize GL.
  if (init_gl) {
    if (!shared_context_state->InitializeGL(
            gpu_preferences, workarounds,
            gpu_channel_manager_->gpu_feature_info())) {
      LOG(ERROR) << "Failed to initialize GL for DrDC SharedContextState";
      return nullptr;
    }
  }

  // Initialize Skia.
  if (!shared_context_state->InitializeSkia(
          gpu_preferences, workarounds, gpu_channel_manager_->gr_shader_cache(),
          gpu_channel_manager_->persistent_cache(),
          gpu_channel_manager_->use_shader_cache_shm_count(),
          /*progress_reporter=*/nullptr)) {
    LOG(ERROR) << "Failed to Initialize Skia for DrDC SharedContextState";
  }
  shared_context_state_ = std::move(shared_context_state);
  // Register as the active SharedContextState on the CompositorGpuThread so
  // downstream operations running on this thread can retrieve it. Overwriting
  // a live registration would leave a dangling thread-local pointer.
  CHECK(!gpu::SharedContextState::GetForCurrentThread());
  gpu::SharedContextState::SetForCurrentThread(shared_context_state_.get());
  return shared_context_state_;
}

bool CompositorGpuThread::Initialize() {
  // Setup thread options.
  base::Thread::Options thread_options(base::MessagePumpType::DEFAULT, 0);
  thread_options.thread_type = base::ThreadType::kPresentation;

#if BUILDFLAG(IS_MAC)
  thread_options.message_pump_type = base::MessagePumpType::NS_RUNLOOP;

  // Note: The WorkBatchSize is different from GpuMain thread set. Revisit the
  // following code if any regression is found. See GpuMain() and
  // crbug.com/40668161.
  // std::unique_ptr<base::SingleThreadTaskExecutor> thread_task_executor;
  // thread_task_executor->SetWorkBatchSize(2);
#endif
  thread_options.sequence_manager_settings =
      gpu::CreateGpuSequenceManagerSettings(thread_options.message_pump_type);
  StartWithOptions(std::move(thread_options));

  // Wait until thread is started and Init() is executed in order to return
  // updated |init_succeeded_|.
  WaitUntilThreadStarted();
  return init_succeeded_;
}

void CompositorGpuThread::Init() {
  base::allocator::ReconfigureSchedulerLoopQuarantineBranch(
      base::allocator::SchedulerLoopQuarantineBranchType::kCompositorGpu);
  const auto& gpu_preferences = gpu_channel_manager_->gpu_preferences();
  if (enable_watchdog_ && gpu_channel_manager_->watchdog()) {
    watchdog_thread_ = gpu::GpuWatchdogThread::Create(
        gpu_preferences.watchdog_starts_backgrounded,
        gpu_channel_manager_->watchdog(), "GpuWatchdog_Compositor");
    watchdog_thread_->OnInitComplete();
  }

  init_succeeded_ = true;
}

void CompositorGpuThread::CleanUp() {
  if (watchdog_thread_)
    watchdog_thread_->OnGpuProcessTearDown();

  weak_ptr_factory_.InvalidateWeakPtrs();
  if (shared_context_state_) {
    shared_context_state_->MakeCurrent(nullptr);
    // Clear the thread-local pointer before the compositor context is
    // destroyed.
    gpu::SharedContextState::ClearForCurrentThread();
    shared_context_state_ = nullptr;
  }

  // WatchDogThread destruction should happen on the CompositorGpuThread.
  watchdog_thread_.reset();
}

void CompositorGpuThread::OnBackgrounded() {
  if (watchdog_thread_)
    watchdog_thread_->OnBackgrounded();

  task_runner()->PostTask(
      FROM_HERE,
      base::BindOnce(&CompositorGpuThread::OnBackgroundedOnCompositorGpuThread,
                     weak_ptr_factory_.GetWeakPtr()));
}

void CompositorGpuThread::OnBackgroundedOnCompositorGpuThread() {
  DCHECK(task_runner()->BelongsToCurrentThread());

  if (shared_context_state_) {
    shared_context_state_->PurgeMemory(base::kCriticalMemoryPressureThreshold);
  }
}

void CompositorGpuThread::OnBackgroundCleanup() {
  LoseContext();
}

void CompositorGpuThread::OnForegrounded() {
  if (watchdog_thread_)
    watchdog_thread_->OnForegrounded();
}

void CompositorGpuThread::LoseContext() {
  if (!task_runner()->BelongsToCurrentThread()) {
    task_runner()->PostTask(FROM_HERE,
                            base::BindOnce(&CompositorGpuThread::LoseContext,
                                           weak_ptr_factory_.GetWeakPtr()));
    return;
  }

  if (shared_context_state_) {
    shared_context_state_->MarkContextLost();
    // Clear the thread-local pointer when the compositor context is lost.
    gpu::SharedContextState::ClearForCurrentThread();
    shared_context_state_.reset();
  }
}

void CompositorGpuThread::AddVideoMemoryUsageStatsOnCompositorGpu(
    GetVideoMemoryUsageStatsCallback callback,
    gpu::VideoMemoryUsageStats video_memory_usage_stats) {
  if (!task_runner()->BelongsToCurrentThread()) {
    task_runner()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &CompositorGpuThread::AddVideoMemoryUsageStatsOnCompositorGpu,
            weak_ptr_factory_.GetWeakPtr(), std::move(callback),
            video_memory_usage_stats));
    return;
  }

  uint64_t size = GetSharedContextState()->GetMemoryUsage();
  video_memory_usage_stats.process_map[base::GetCurrentProcId()].video_memory +=
      size;
  video_memory_usage_stats.bytes_allocated += size;
  std::move(callback).Run(video_memory_usage_stats);
}

}  // namespace viz
