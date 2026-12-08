// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/command_buffer/service/shared_image/wrapped_sk_image_backing.h"

#include <optional>
#include <utility>

#include "base/feature.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/task/bind_post_task.h"
#include "base/task/single_thread_task_runner.h"
#include "components/viz/common/resources/shared_image_format_utils.h"
#include "gpu/command_buffer/common/shared_image_info.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/command_buffer/service/shared_context_state.h"
#include "gpu/command_buffer/service/shared_image/compound_image_backing.h"
#include "gpu/command_buffer/service/shared_image/shared_image_representation.h"
#include "gpu/config/gpu_finch_features.h"
#include "gpu/ipc/common/gpu_client_ids.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/skia/include/core/SkAlphaType.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkColorSpace.h"
#include "third_party/skia/include/core/SkColorType.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "third_party/skia/include/core/SkRefCnt.h"
#include "third_party/skia/include/core/SkSurface.h"
#include "third_party/skia/include/core/SkSurfaceProps.h"
#include "third_party/skia/include/core/SkTextureCompressionType.h"
#include "third_party/skia/include/gpu/GpuTypes.h"
#include "third_party/skia/include/gpu/ganesh/GrBackendSurface.h"
#include "third_party/skia/include/gpu/ganesh/GrDirectContext.h"
#include "third_party/skia/include/gpu/ganesh/SkImageGanesh.h"
#include "third_party/skia/include/gpu/ganesh/SkSurfaceGanesh.h"
#include "third_party/skia/include/private/chromium/GrPromiseImageTexture.h"
#include "ui/gl/gl_context.h"
#include "ui/gl/gl_surface.h"
#include "ui/gl/scoped_make_current.h"

namespace gpu {

namespace {

// Given a debug label string from the client, construct a string we can pass to
// debugging tools.
std::string GetLabel(const std::string& debug_label) {
  return std::string("WrappedSkImage_" + debug_label);
}

// Saves the GL context and surface that are current on construction, and
// makes them current again on destruction if a different context or surface
// was made current in between. Backings in this file make the
// SharedContextState current, and may be created or destroyed while another
// client's context (e.g. a command decoder's) is current. That client expects
// its context to still be current afterwards.
class ScopedRestoreCurrentGLContext {
 public:
  ScopedRestoreCurrentGLContext()
      : context_(gl::GLContext::GetCurrent()),
        surface_(gl::GLSurface::GetCurrent()) {}

  ScopedRestoreCurrentGLContext(const ScopedRestoreCurrentGLContext&) = delete;
  ScopedRestoreCurrentGLContext& operator=(
      const ScopedRestoreCurrentGLContext&) = delete;

  ~ScopedRestoreCurrentGLContext() {
    if (!context_ || (gl::GLContext::GetCurrent() == context_.get() &&
                      gl::GLSurface::GetCurrent() == surface_.get())) {
      return;
    }
    if (!context_->MakeCurrent(surface_.get())) {
      LOG(ERROR) << "Failed to restore the previously current GL context.";
      // MakeCurrent can fail without changing the current context. Release
      // whatever is current so the caller does not continue on the wrong
      // context; it will instead fail to find its context current.
      if (gl::GLContext* current = gl::GLContext::GetCurrent()) {
        current->ReleaseCurrent(nullptr);
      }
    }
  }

 private:
  scoped_refptr<gl::GLContext> context_;
  scoped_refptr<gl::GLSurface> surface_;
};

}  // namespace

class WrappedSkImageBacking::SkiaImageRepresentationImpl
    : public SkiaGaneshImageRepresentation {
 public:
  SkiaImageRepresentationImpl(SharedImageManager* manager,
                              SharedImageBacking* backing,
                              MemoryTypeTracker* tracker,
                              scoped_refptr<SharedContextState> context_state)
      : SkiaGaneshImageRepresentation(context_state->gr_context(),
                                      manager,
                                      backing,
                                      tracker),
        context_state_(std::move(context_state)) {}

  ~SkiaImageRepresentationImpl() override { DCHECK(write_surfaces_.empty()); }

  std::vector<sk_sp<SkSurface>> BeginWriteAccess(
      int final_msaa_count,
      const SkSurfaceProps& surface_props,
      const gfx::Rect& update_rect,
      std::vector<GrBackendSemaphore>* begin_semaphores,
      std::vector<GrBackendSemaphore>* end_semaphores,
      std::unique_ptr<skgpu::MutableTextureState>* end_state) override {
    if (!wrapped_sk_image()->BeginAccess(/*readonly=*/false)) {
      return {};
    }
    write_surfaces_ = wrapped_sk_image()->GetSkSurfaces(
        final_msaa_count, surface_props, context_state_);
    if (write_surfaces_.empty()) {
      wrapped_sk_image()->EndAccess(/*readonly=*/false);
      return {};
    }
    for (auto& surface : write_surfaces_) {
      [[maybe_unused]] int save_count = surface->getCanvas()->save();
      DCHECK_EQ(1, save_count);
    }
    return write_surfaces_;
  }

  std::vector<sk_sp<GrPromiseImageTexture>> BeginWriteAccess(
      std::vector<GrBackendSemaphore>* begin_semaphores,
      std::vector<GrBackendSemaphore>* end_semaphores,
      std::unique_ptr<skgpu::MutableTextureState>* end_state) override {
    if (!wrapped_sk_image()->BeginAccess(/*readonly=*/false)) {
      return {};
    }
    return wrapped_sk_image()->GetPromiseTextures();
  }

  void EndWriteAccess() override {
    for (auto& write_surface : write_surfaces_) {
      write_surface->getCanvas()->restoreToCount(1);
    }
    write_surfaces_.clear();

#if DCHECK_IS_ON()
    for (auto& promise_texture : wrapped_sk_image()->GetPromiseTextures()) {
      DCHECK(context_state_->CachedSkSurfaceIsUnique(promise_texture.get()));
    }
#endif
    wrapped_sk_image()->EndAccess(/*readonly=*/false);
  }

  std::vector<sk_sp<GrPromiseImageTexture>> BeginReadAccess(
      std::vector<GrBackendSemaphore>* begin_semaphores,
      std::vector<GrBackendSemaphore>* end_semaphores,
      std::unique_ptr<skgpu::MutableTextureState>* end_state) override {
    if (!wrapped_sk_image()->BeginAccess(/*readonly=*/true)) {
      return {};
    }
    return wrapped_sk_image()->GetPromiseTextures();
  }

  void EndReadAccess() override {
    wrapped_sk_image()->EndAccess(/*readonly=*/true);
  }

  std::vector<scoped_refptr<GaneshTextureHolder>> GetGaneshTextureHolders()
      override {
    return wrapped_sk_image()->GetGaneshTextureHolders();
  }

  bool SupportsMultipleConcurrentReadAccess() override { return true; }

 private:
  WrappedSkImageBacking* wrapped_sk_image() {
    return static_cast<WrappedSkImageBacking*>(backing());
  }

  std::vector<sk_sp<SkSurface>> write_surfaces_;
  scoped_refptr<SharedContextState> context_state_;
};

class WrappedSkImageBacking::TextureHolder
    : public SkiaImageRepresentation::GaneshTextureHolder {
 public:
  TextureHolder(GrBackendTexture backend_texture,
                base::WeakPtr<SharedContextState> context_state,
                scoped_refptr<base::SingleThreadTaskRunner> task_runner)
      : GaneshTextureHolder(std::move(backend_texture)),
        promise_texture_(GrPromiseImageTexture::Make(texture_)),
        context_state_(std::move(context_state)),
        task_runner_(std::move(task_runner)) {}

  TextureHolder(const TextureHolder&) = delete;
  TextureHolder& operator=(const TextureHolder&) = delete;

  const sk_sp<GrPromiseImageTexture>& promise_texture() const {
    return promise_texture_;
  }

  static std::pair<void (*)(void*), void*> MakeReleaseProc(
      const scoped_refptr<TextureHolder>& holder) {
    auto release_proc = [](void* context) {
      static_cast<TextureHolder*>(context)->Release();
    };
    return {release_proc, scoped_refptr<TextureHolder>(holder).release()};
  }

 private:
  ~TextureHolder() override {
    auto destroy_resources = [](base::WeakPtr<SharedContextState> context_state,
                                GrBackendTexture backend_texture,
                                sk_sp<GrPromiseImageTexture> promise_texture) {
      std::optional<ScopedRestoreCurrentGLContext> restore_context;
      if (context_state && context_state->IsUsingGL() &&
          !context_state->context_lost()) {
        restore_context.emplace();
        context_state->MakeCurrent(nullptr);
      }
      promise_texture.reset();
      if (backend_texture.isValid() && context_state &&
          context_state->gr_context()) {
        context_state->gr_context()->deleteBackendTexture(backend_texture);
      }
    };

    // A cross-thread release callback or representation destruction can drop
    // the last reference on a thread other than the one that created the
    // texture (e.g. the DrDC CompositorGpuThread). Destroy the Skia backend
    // texture on the thread where it was created.
    if (task_runner_ && !task_runner_->BelongsToCurrentThread()) {
      task_runner_->PostTask(
          FROM_HERE,
          base::BindOnce(destroy_resources, std::move(context_state_),
                         std::move(texture_), std::move(promise_texture_)));
    } else {
      destroy_resources(std::move(context_state_), std::move(texture_),
                        std::move(promise_texture_));
    }
  }

  sk_sp<GrPromiseImageTexture> promise_texture_;
  // WeakPtr to avoid a reference cycle: SharedContextState owns GrDirectContext
  // whose Skia release/finished callbacks retain TextureHolder.
  base::WeakPtr<SharedContextState> context_state_;
  scoped_refptr<base::SingleThreadTaskRunner> task_runner_;
};

WrappedSkImageBacking::WrappedSkImageBacking(
    base::PassKey<WrappedSkImageBackingFactory>,
    const Mailbox& mailbox,
    const SharedImageInfo& si_info,
    scoped_refptr<SharedContextState> context_state,
    const bool thread_safe)
    : ClearTrackingSharedImageBacking(
          mailbox,
          si_info,
          si_info.format.EstimatedSizeInBytes(si_info.size),
          thread_safe),
      context_state_(std::move(context_state)),
      enforce_exclusive_access_(base::FeatureList::IsEnabled(
          features::kWrappedSkiaBackingExclusiveAccess)) {
  DCHECK(!!context_state_);

  // If the backing is meant to be thread safe, then grab the task runner to
  // destroy the object later on same thread on which it was created on. Note
  // that SkSurface and GrBackendTexture are not thread safe and hence should
  // be destroyed on same thread on which it was created on.
  if (is_thread_safe()) {
    // If backing is thread safe, then ensure that we have a task runner to
    // destroy backing on correct thread. Webview doesn't have a task runner
    // but it uses and shares this backing on a single thread (on render
    // passes for display compositor) and DrDc is disabled on webview. Hence
    // using is_thread_safe() to grab task_runner is enough to ensure
    // correctness.
    DCHECK(base::SingleThreadTaskRunner::HasCurrentDefault());
    task_runner_ = base::SingleThreadTaskRunner::GetCurrentDefault();
  }
}

WrappedSkImageBacking::~WrappedSkImageBacking() {
  DCHECK(!is_write_in_progress_);
  DCHECK_EQ(reads_in_progress_, 0u);

  auto destroy_resources =
      [](scoped_refptr<SharedContextState> context_state,
         std::vector<scoped_refptr<TextureHolder>> textures) {
        ScopedRestoreCurrentGLContext restore_context;
        context_state->MakeCurrent(nullptr);

        for (auto& texture : textures) {
          // Note that if we fail to initialize this backing, `texture` or its
          // `promise_texture` could be null while the backing is destroyed
          // after a failed init.
          if (texture && texture->promise_texture()) {
            context_state->EraseCachedSkSurface(
                texture->promise_texture().get());
          }
        }

        // Release the backing's references to `textures` while `context_state`
        // is current and before `context_state` is potentially destroyed.
        textures.clear();

        if (!context_state->context_lost()) {
          context_state->set_need_context_state_reset(true);
        }
      };

  // Since the representation from this backing can be created on either gpu
  // main or drdc thread, the last representation ref and hence the backing
  // could be destroyed in any thread irrespective of the thread it was
  // created on. Hence we need to ensure that the resources and `context_state_`
  // are destroyed on the thread they were created on with the context current.
  if (task_runner_ && !task_runner_->BelongsToCurrentThread()) {
    task_runner_->PostTask(
        FROM_HERE, base::BindOnce(destroy_resources, std::move(context_state_),
                                  std::move(textures_)));
  } else {
    destroy_resources(std::move(context_state_), std::move(textures_));
  }
}

bool WrappedSkImageBacking::Initialize(const std::string& debug_label) {
  DCHECK(!format().IsCompressed());

  // MakeCurrent to avoid destroying another client's state because Skia may
  // change GL state to create and upload textures (crbug.com/1095679).
  ScopedRestoreCurrentGLContext restore_context;
  if (!context_state_->MakeCurrent(nullptr)) {
    return false;
  }
  context_state_->set_need_context_state_reset(true);

  int num_planes = format().NumberOfPlanes();
  textures_.resize(num_planes);
  for (int plane = 0; plane < num_planes; ++plane) {
    gfx::Size plane_size = format().GetPlaneSize(plane, size());

    constexpr GrRenderable is_renderable = GrRenderable::kYes;
    constexpr GrProtected is_protected = GrProtected::kNo;
    GrBackendTexture backend_texture =
        context_state_->gr_context()->createBackendTexture(
            plane_size.width(), plane_size.height(), GetSkColorType(plane),
            skgpu::Mipmapped::kNo, is_renderable, is_protected,
            GetLabel(debug_label));

    if (!backend_texture.isValid()) {
      DLOG(ERROR) << "createBackendTexture() failed with SkColorType:"
                  << GetSkColorType(plane);
      textures_.clear();
      return false;
    }

    auto holder = base::MakeRefCounted<TextureHolder>(
        std::move(backend_texture), context_state_->GetWeakPtr(), task_runner_);

#if DCHECK_IS_ON() && !BUILDFLAG(IS_LINUX)
    // Blue for single-planar and magenta-ish for multi-planar.
    SkColor4f fallback_color =
        format().is_single_plane() ? SkColors::kBlue : SkColors::kWhite;

    // Initializing to a color makes it obvious if the pixels are not properly
    // set before they are displayed (e.g. https://crbug.com/956555).
    // We don't do this on release builds because there is a slight overhead.
    // Filling blue causes slight pixel difference, so linux-ref and
    // linux-blink-ref bots cannot share the same baseline for webtest.
    // So remove this color for this call for dcheck on build for now.
    // TODO(crbug.com/40227119): add it back.
    auto [finished_proc, finished_context] =
        TextureHolder::MakeReleaseProc(holder);
    if (!context_state_->gr_context()->updateBackendTexture(
            holder->texture(), GetSkColorType(plane), fallback_color,
            finished_proc, finished_context)) {
      DLOG(ERROR) << "updateBackendTexture() failed with SkColorType:"
                  << GetSkColorType(plane);
      textures_.clear();
      return false;
    }

    // Call above has write operation to clear the texture, so it requires the
    // submit before texture can be accessed on the different thread.
    if (is_thread_safe()) {
      auto* gr_context = context_state_->gr_context();
      gr_context->submit();
    }
#endif

    textures_[plane] = std::move(holder);
  }

  return true;
}

bool WrappedSkImageBacking::InitializeWithData(
    const std::string& debug_label,
    base::span<const uint8_t> pixels) {
  DCHECK(format().is_single_plane());
  DCHECK(pixels.data());

  // MakeCurrent to avoid destroying another client's state because Skia may
  // change GL state to create and upload textures (crbug.com/1095679).
  ScopedRestoreCurrentGLContext restore_context;
  if (!context_state_->MakeCurrent(nullptr)) {
    return false;
  }
  context_state_->set_need_context_state_reset(true);

  scoped_refptr<TextureHolder> holder;
  {
    std::optional<gpu::raster::GrShaderCache::ScopedCacheUse> cache_use;
    // ScopedCacheUse is used to avoid the empty/invalid client id DCHECKS
    // caused while accessing GrShaderCache. Even though other clients can
    // create shared images, the context used to create the backend texture
    // here i.e. SharedContextState is the one used by display
    // compositor/OOP-R, and therefore using kDisplayCompositorClientId is the
    // right choice.
    context_state_->UseShaderCache(cache_use, gpu::kDisplayCompositorClientId);
    if (format().IsCompressed()) {
      GrBackendTexture backend_texture =
          context_state_->gr_context()->createCompressedBackendTexture(
              size().width(), size().height(),
              SkTextureCompressionType::kETC1_RGB8, pixels.data(),
              pixels.size(), skgpu::Mipmapped::kNo, GrProtected::kNo);
      if (!backend_texture.isValid()) {
        return false;
      }
      holder = base::MakeRefCounted<TextureHolder>(std::move(backend_texture),
                                                   context_state_->GetWeakPtr(),
                                                   task_runner_);
      if (context_state_->GrContextIsVulkan()) {
        auto [finished_proc, finished_context] =
            TextureHolder::MakeReleaseProc(holder);
        GrFlushInfo flush_info;
        flush_info.fFinishedProc = finished_proc;
        flush_info.fFinishedContext = finished_context;
        context_state_->gr_context()->flush(flush_info);
      }
    } else {
      auto info = AsSkImageInfo();
      if (pixels.size() != info.computeMinByteSize()) {
        DLOG(ERROR) << "Invalid initial pixel data size";
        return false;
      }
      GrBackendTexture backend_texture =
          context_state_->gr_context()->createBackendTexture(
              size().width(), size().height(), info.colorType(),
              skgpu::Mipmapped::kNo, GrRenderable::kYes, GrProtected::kNo,
              GetLabel(debug_label));
      if (!backend_texture.isValid()) {
        return false;
      }
      holder = base::MakeRefCounted<TextureHolder>(std::move(backend_texture),
                                                   context_state_->GetWeakPtr(),
                                                   task_runner_);
      SkPixmap pixmap(info, pixels.data(), info.minRowBytes());
      auto [finished_proc, finished_context] =
          TextureHolder::MakeReleaseProc(holder);
      if (!context_state_->gr_context()->updateBackendTexture(
              holder->texture(), pixmap, kTopLeft_GrSurfaceOrigin,
              finished_proc, finished_context)) {
        return false;
      }
    }
  }

  SetCleared();

  textures_.resize(1);
  textures_[0] = std::move(holder);

  // Note that if the backing is meant to be thread safe (when DrDc and Vulkan
  // is enabled), we need to do additional submit here in order to send the
  // gpu commands in the correct order as per sync token dependencies. For eg
  // tapping a tab tile creates a WrappedSkImageBacking mailbox with the the
  // pixel data in LayerTreeHostImpl::CreateUIResource() which was showing
  // corrupt data without this added synchronization.
  if (is_thread_safe()) {
    auto* gr_context = context_state_->gr_context();
    // Note that all skia calls to GrBackendTexture does not require any
    // flush() since the commands are already recorded by skia into the
    // command buffer. Hence only calling submit here since pushing data to a
    // texture will require sending commands to gpu.
    gr_context->submit();
  }

  return true;
}

SharedImageBackingType WrappedSkImageBacking::GetType() const {
  return SharedImageBackingType::kWrappedSkImage;
}

void WrappedSkImageBacking::Update(gfx::GpuFenceHandle in_fence) {
  NOTREACHED();
}

bool WrappedSkImageBacking::UploadFromMemory(
    const std::vector<SkPixmap>& pixmaps) {
  DCHECK_EQ(pixmaps.size(), textures_.size());

  SharedContextState* context_state = GetContextStateForCurrentThread();
  if (!context_state || context_state->context_lost()) {
    return false;
  }

  std::optional<ui::ScopedMakeCurrent> scoped_make_current;
  if (!context_state->IsCurrent(nullptr)) {
    scoped_make_current.emplace(context_state->context(),
                                context_state->surface());
    if (!scoped_make_current->IsContextCurrent()) {
      return false;
    }
  }
  context_state->set_need_context_state_reset(true);

  if (!BeginAccess(/*readonly=*/false)) {
    return false;
  }
  absl::Cleanup end_access = [this]() { EndAccess(/*readonly=*/false); };

  bool updated = true;
  for (size_t i = 0; i < textures_.size(); ++i) {
    auto [finished_proc, finished_context] =
        TextureHolder::MakeReleaseProc(textures_[i]);
    if (!context_state->gr_context()->updateBackendTexture(
            textures_[i]->texture(), &pixmaps[i],
            /*numLevels=*/1, finished_proc, finished_context)) {
      updated = false;
      break;
    }
  }

  if (is_thread_safe()) {
    context_state->gr_context()->submit();
  }

  return updated;
}

bool WrappedSkImageBacking::ReadbackToMemory(
    const std::vector<SkPixmap>& pixmaps) {
  DCHECK_EQ(pixmaps.size(), textures_.size());

  SharedContextState* context_state = GetContextStateForCurrentThread();
  if (!context_state || context_state->context_lost()) {
    return false;
  }

  std::optional<ui::ScopedMakeCurrent> scoped_make_current;
  if (!context_state->IsCurrent(nullptr)) {
    scoped_make_current.emplace(context_state->context(),
                                context_state->surface());
    if (!scoped_make_current->IsContextCurrent()) {
      return false;
    }
  }
  context_state->set_need_context_state_reset(true);

  if (!BeginAccess(/*readonly=*/true)) {
    return false;
  }

  bool read = true;
  for (size_t i = 0; i < textures_.size(); ++i) {
    auto [release_proc, release_context] =
        TextureHolder::MakeReleaseProc(textures_[i]);
    auto sk_image = SkImages::BorrowTextureFrom(
        context_state->gr_context(), textures_[i]->texture(), surface_origin(),
        GetSkColorType(i), alpha_type(), color_space().ToSkColorSpace(),
        release_proc, release_context);
    if (!sk_image) {
      read = false;
      break;
    }
    if (!sk_image->readPixels(context_state->gr_context(), pixmaps[i], 0, 0)) {
      read = false;
      break;
    }
  }

  EndAccess(/*readonly=*/true);
  return read;
}

bool WrappedSkImageBacking::CheckSupportForAccessStream(
    SharedImageAccessStream stream,
    const AccessParams& params) {
  // WrappedSkImageBacking only produces SkiaGaneshImageRepresentation. Reject
  // non-Skia streams and non-Ganesh contexts so CompoundImageBacking allocates
  // a compatible backing instead.
  if (stream != SharedImageAccessStream::kSkia) {
    return false;
  }
  if (params.context_state && !params.context_state->gr_context()) {
    return false;
  }
  return true;
}

bool WrappedSkImageBacking::SupportsAccess(SharedImageAccessStream stream,
                                           const AccessParams& params) const {
  return CheckSupportForAccessStream(stream, params);
}

SharedContextState* WrappedSkImageBacking::GetContextStateForCurrentThread()
    const {
  // `task_runner_` is only set when `is_thread_safe()` is true. On WebView,
  // the render thread doesn't have a task runner or a thread-local
  // SharedContextState, but `is_thread_safe()` is never true on WebView (since
  // DrDC is disabled and WrappedSkImageBacking is only used on a single
  // thread), so `!task_runner_` safely returns `context_state_`.
  if (!task_runner_ || task_runner_->BelongsToCurrentThread()) {
    return context_state_.get();
  }

  // A thread-safe backing can be accessed on a thread other than the one it was
  // created on, e.g. the DrDC CompositorGpuThread, where `context_state_` and
  // its GrDirectContext can't be used. Use the SharedContextState registered
  // for the current thread instead.
  if (SharedContextState* current_context_state =
          SharedContextState::GetForCurrentThread()) {
    if (!current_context_state->gr_context()) {
      LOG(ERROR) << "SharedContextState for current thread is not Ganesh";
      return nullptr;
    }
    return current_context_state;
  }

  LOG(ERROR) << "No SharedContextState registered for current thread";
  return nullptr;
}

std::vector<sk_sp<GrPromiseImageTexture>>
WrappedSkImageBacking::GetPromiseTextures() {
  std::vector<sk_sp<GrPromiseImageTexture>> promise_textures;
  promise_textures.reserve(textures_.size());
  for (auto& texture : textures_) {
    DCHECK(texture->promise_texture());
    promise_textures.push_back(texture->promise_texture());
  }
  return promise_textures;
}

std::vector<scoped_refptr<SkiaImageRepresentation::GaneshTextureHolder>>
WrappedSkImageBacking::GetGaneshTextureHolders() {
  std::vector<scoped_refptr<SkiaImageRepresentation::GaneshTextureHolder>>
      holders;
  holders.reserve(textures_.size());
  for (auto& texture : textures_) {
    holders.push_back(texture);
  }
  return holders;
}

bool WrappedSkImageBacking::BeginAccess(bool readonly) {
  if (!enforce_exclusive_access_) {
    return true;
  }

  AutoLock auto_lock(this);
  if (is_write_in_progress_) {
    LOG(ERROR) << "Unable to begin " << (readonly ? "read" : "write")
               << " access because another write access is in progress";
    return false;
  }
  if (reads_in_progress_ && !readonly) {
    LOG(ERROR) << "Unable to begin write access because a read access is in "
                  "progress";
    return false;
  }
  if (readonly) {
    ++reads_in_progress_;
  } else {
    is_write_in_progress_ = true;
  }
  return true;
}

void WrappedSkImageBacking::EndAccess(bool readonly) {
  if (!enforce_exclusive_access_) {
    return;
  }

  AutoLock auto_lock(this);
  if (readonly) {
    CHECK_GT(reads_in_progress_, 0u);
    --reads_in_progress_;
  } else {
    CHECK(is_write_in_progress_);
    is_write_in_progress_ = false;
  }
}

SkColorType WrappedSkImageBacking::GetSkColorType(int plane_index) {
  return viz::ToClosestSkColorType(format(), plane_index);
}

std::vector<sk_sp<SkSurface>> WrappedSkImageBacking::GetSkSurfaces(
    int final_msaa_count,
    const SkSurfaceProps& surface_props,
    scoped_refptr<SharedContextState> context_state) {
  if (context_state->context_lost()) {
    return {};
  }
  DCHECK(context_state->IsCurrent(nullptr));

  std::vector<sk_sp<SkSurface>> surfaces;
  surfaces.reserve(textures_.size());

  if (context_state == context_state_) {
    for (int plane = 0; plane < format().NumberOfPlanes(); ++plane) {
      auto& texture = textures_[plane];
      // Note that we are using |promise_texture| as a key to the cache below
      // since it is safe to do so. |promise_texture| is not destroyed until we
      // remove the entry from the cache.
      DCHECK(texture->promise_texture());
      auto surface =
          context_state_->GetCachedSkSurface(texture->promise_texture().get());
      if (!surface || final_msaa_count != surface_msaa_count_ ||
          surface_props != surface->props()) {
        auto [release_proc, release_context] =
            TextureHolder::MakeReleaseProc(texture);
        surface = SkSurfaces::WrapBackendTexture(
            context_state_->gr_context(), texture->texture(), surface_origin(),
            final_msaa_count, GetSkColorType(plane),
            color_space().ToSkColorSpace(), &surface_props, release_proc,
            release_context);
        if (!surface) {
          LOG(ERROR) << "MakeFromBackendTexture() failed.";
          context_state_->EraseCachedSkSurface(
              texture->promise_texture().get());
          return {};
        }
        context_state_->CacheSkSurface(texture->promise_texture().get(),
                                       surface);
      }
      surfaces.push_back(std::move(surface));
    }
    surface_msaa_count_ = final_msaa_count;
  } else {
    // If we're going to use surface on a SharedContextState that is different
    // from the one we used to create textures, we can't cache SkSurfaces, so
    // just create them always. Retain the TextureHolder via the surface release
    // proc so the underlying backend texture is not destroyed before Skia has
    // submitted and finished all GPU work referencing this surface on
    // `context_state`.
    for (int plane = 0; plane < format().NumberOfPlanes(); ++plane) {
      auto [release_proc, release_context] =
          TextureHolder::MakeReleaseProc(textures_[plane]);
      auto surface = SkSurfaces::WrapBackendTexture(
          context_state->gr_context(), textures_[plane]->texture(),
          surface_origin(), final_msaa_count, GetSkColorType(plane),
          color_space().ToSkColorSpace(), &surface_props, release_proc,
          release_context);
      if (!surface) {
        LOG(ERROR) << "MakeFromBackendTexture() failed.";
        return {};
      }
      surfaces.push_back(std::move(surface));
    }
  }
  return surfaces;
}

std::unique_ptr<SkiaGaneshImageRepresentation>
WrappedSkImageBacking::ProduceSkiaGanesh(
    SharedImageManager* manager,
    MemoryTypeTracker* tracker,
    scoped_refptr<SharedContextState> context_state) {
  if (context_state_->context_lost()) {
    return nullptr;
  }

  return std::make_unique<SkiaImageRepresentationImpl>(
      manager, this, tracker, std::move(context_state));
}

}  // namespace gpu
