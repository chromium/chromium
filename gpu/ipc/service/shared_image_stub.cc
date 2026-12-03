// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/ipc/service/shared_image_stub.h"

#include <inttypes.h>

#include <memory>
#include <utility>

#include "base/feature_list.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/strings/string_number_conversions.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/command_buffer/service/scheduler.h"
#include "gpu/command_buffer/service/shared_image/shared_image_factory.h"
#include "gpu/command_buffer/service/shared_image/shared_image_representation.h"
#include "gpu/command_buffer/service/shared_image/shared_memory_image_backing_factory.h"
#include "gpu/config/gpu_finch_features.h"
#include "gpu/ipc/common/command_buffer_id.h"
#include "gpu/ipc/common/gpu_peak_memory.h"
#include "gpu/ipc/service/gpu_channel.h"
#include "gpu/ipc/service/gpu_channel_manager.h"
#include "gpu/ipc/service/gpu_channel_shared_image_interface.h"
#include "ui/gfx/gpu_fence_handle.h"
#include "ui/gfx/gpu_memory_buffer_handle.h"
#include "ui/gfx/native_pixmap_handle.h"
#include "ui/gl/gl_context.h"

#if BUILDFLAG(IS_WIN)
#include "ui/gfx/win/d3d_shared_fence.h"
#endif

namespace {

constexpr char kSICreationFailureError[] =
    "SharedImageStub: Unable to create shared image";

bool IsSupportedFormat(viz::SharedImageFormat format) {
#if BUILDFLAG(IS_APPLE) || BUILDFLAG(IS_WIN)
  if (format.PrefersExternalSampler()) {
    LOG(ERROR) << "SharedImageStub: Incompatible format: " << format.ToString();
    return false;
  }
#endif

  if (format == viz::SinglePlaneFormat::kRG_88 ||
      format == viz::SinglePlaneFormat::kR_16 ||
      format == viz::SinglePlaneFormat::kRG_1616) {
    LOG(ERROR) << "SharedImageStub: Incompatible format: " << format.ToString();
    return false;
  }

  // `k16F` channel format does not support UV planes which have 2 channels.
  if (format.is_multi_plane() &&
      format.channel_format() == viz::SharedImageFormat::ChannelFormat::k16F &&
      (format.plane_config() == viz::SharedImageFormat::PlaneConfig::kY_UV ||
       format.plane_config() == viz::SharedImageFormat::PlaneConfig::kY_UV_A)) {
    LOG(ERROR) << "SharedImageStub: Incompatible format: " << format.ToString();
    return false;
  }

  return true;
}

bool IsSupportedUsageForFormat(viz::SharedImageFormat format,
                               gpu::SharedImageUsageSet usage,
                               viz::mojom::GpuClientType client_type) {
  if (format != viz::SinglePlaneFormat::kR_8 &&
      format != viz::SinglePlaneFormat::kR_F16) {
    return true;
  }

  // MLContext (WebNN) can create kR_8 and kR_F16 shared images.
  if (usage.Has(gpu::SHARED_IMAGE_USAGE_WEBNN_SHARED_TENSOR)) {
    constexpr gpu::SharedImageUsageSet kSupportedWebNNUsages =
        gpu::SHARED_IMAGE_USAGE_WEBNN_SHARED_TENSOR |
        gpu::SHARED_IMAGE_USAGE_WEBNN_SHARED_TENSOR_READ |
        gpu::SHARED_IMAGE_USAGE_WEBNN_SHARED_TENSOR_WRITE |
        gpu::SHARED_IMAGE_USAGE_WEBGPU_READ |
        gpu::SHARED_IMAGE_USAGE_WEBGPU_WRITE |
        gpu::SHARED_IMAGE_USAGE_WEBGPU_SHARED_BUFFER;
    if (kSupportedWebNNUsages.HasAll(usage)) {
      return true;
    }
  }

#if BUILDFLAG(IS_CHROMEOS)
  // CameraBufferFactory on ChromeOS can create kR_8 shared images.
  if (format == viz::SinglePlaneFormat::kR_8 &&
      client_type == viz::mojom::GpuClientType::kVideoCapture &&
      usage.Has(gpu::SHARED_IMAGE_USAGE_CPU_ONLY_READ_WRITE)) {
    constexpr gpu::SharedImageUsageSet kSupportedCameraUsages =
        gpu::SHARED_IMAGE_USAGE_CPU_ONLY_READ_WRITE |
        gpu::SHARED_IMAGE_USAGE_CPU_READ |
        gpu::SHARED_IMAGE_USAGE_CPU_WRITE_ONLY;
    if (kSupportedCameraUsages.HasAll(usage)) {
      return true;
    }
  }
#endif

  LOG(ERROR) << "SharedImageStub: Incompatible usage: " << usage.ToString()
             << " for format: " << format.ToString();
  return false;
}

bool ValidateClientInfo(const gpu::SharedImageMetadata& info,
                        viz::mojom::GpuClientType client_type) {
  if (!IsSupportedFormat(info.format)) {
    return false;
  }

  if (!gpu::IsValidClientUsage(info.usage)) {
    LOG(ERROR) << "SharedImageStub: Invalid client usage: "
               << info.usage.ToString();
    return false;
  }

  if (!IsSupportedUsageForFormat(info.format, info.usage, client_type)) {
    return false;
  }

  return true;
}

}  // namespace

namespace gpu {
SharedImageStub::SharedImageStub(GpuChannel* channel, int32_t route_id)
    : channel_(channel),
      command_buffer_id_(
          CommandBufferIdFromChannelAndRoute(channel->client_id(), route_id)),
      sequence_(channel->scheduler()->CreateSequence(
#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX)
          base::FeatureList::IsEnabled(features::kSharedImageStubHighPriority)
              ? SchedulingPriority::kHigh
              : SchedulingPriority::kLow,
#else
          SchedulingPriority::kLow,
#endif
          channel_->task_runner(),
          CommandBufferNamespace::GPU_IO,
          command_buffer_id_)),
      memory_tracker_(base::MakeRefCounted<MemoryTracker>(
          command_buffer_id_,
          channel_->client_tracing_id(),
          channel_->gpu_channel_manager()->peak_memory_monitor(),
          GpuPeakMemoryAllocationSource::SHARED_IMAGE_STUB)) {
}

SharedImageStub::~SharedImageStub() {
  channel_->scheduler()->DestroySequence(sequence_);
  if (factory_ && factory_->HasImages()) {
    // Some of the backings might require a current GL context to be destroyed.
    bool have_context = MakeContextCurrent(/*needs_gl=*/true);
    factory_->DestroyAllSharedImages(have_context);
  }
}

const scoped_refptr<gpu::GpuChannelSharedImageInterface>&
SharedImageStub::shared_image_interface() {
  return gpu_channel_shared_image_interface_;
}

std::unique_ptr<SharedImageStub> SharedImageStub::Create(GpuChannel* channel,
                                                         int32_t route_id) {
  auto stub = base::WrapUnique(new SharedImageStub(channel, route_id));
  ContextResult result = stub->Initialize();
  if (result == ContextResult::kSuccess)
    return stub;

  // If it's not a transient failure, treat it as fatal.
  if (result != ContextResult::kTransientFailure)
    return nullptr;

  // For transient failure, retry once to create a shared context state and
  // hence factory again.
  if (stub->Initialize() != ContextResult::kSuccess) {
    return nullptr;
  }
  return stub;
}

void SharedImageStub::ExecuteDeferredRequest(
    mojom::DeferredSharedImageRequestPtr request) {
  switch (request->which()) {
    case mojom::DeferredSharedImageRequest::Tag::kNop:
      break;

    case mojom::DeferredSharedImageRequest::Tag::kCreateSharedImage:
      OnCreateSharedImage(std::move(request->get_create_shared_image()));
      break;

    case mojom::DeferredSharedImageRequest::Tag::kCreateSharedImageWithData:
      OnCreateSharedImageWithData(
          std::move(request->get_create_shared_image_with_data()));
      break;

    case mojom::DeferredSharedImageRequest::Tag::kCreateSharedImageWithBuffer:
      OnCreateSharedImageWithBuffer(
          std::move(request->get_create_shared_image_with_buffer()));
      break;

    case mojom::DeferredSharedImageRequest::Tag::kRegisterUploadBuffer:
      OnRegisterSharedImageUploadBuffer(
          std::move(request->get_register_upload_buffer()));
      break;

    case mojom::DeferredSharedImageRequest::Tag::kUpdateSharedImage: {
      auto& update = *request->get_update_shared_image();
      OnUpdateSharedImage(update.mailbox, std::move(update.in_fence_handle));
      break;
    }

    case mojom::DeferredSharedImageRequest::Tag::kAddReferenceToSharedImage: {
      const auto& add_ref = *request->get_add_reference_to_shared_image();
      OnAddReference(add_ref.mailbox);
      break;
    }

    case mojom::DeferredSharedImageRequest::Tag::kDestroySharedImage:
      OnDestroySharedImage(request->get_destroy_shared_image());
      break;

    case mojom::DeferredSharedImageRequest::Tag::kCopyToGpuMemoryBuffer: {
      auto& params = *request->get_copy_to_gpu_memory_buffer();
      OnCopyToGpuMemoryBuffer(params.mailbox);
      break;
    }

    case mojom::DeferredSharedImageRequest::Tag::kCreateSharedImagePool:
      OnCreateSharedImagePool(
          std::move(request->get_create_shared_image_pool()));
      break;

    case mojom::DeferredSharedImageRequest::Tag::kDestroySharedImagePool:
      OnDestroySharedImagePool(
          std::move(request->get_destroy_shared_image_pool()));
      break;

#if BUILDFLAG(IS_WIN)
    case mojom::DeferredSharedImageRequest::Tag::kRegisterDxgiFence: {
      auto& reg = *request->get_register_dxgi_fence();
      OnRegisterDxgiFence(reg.mailbox, reg.dxgi_token,
                          std::move(reg.fence_handle));
      break;
    }
    case mojom::DeferredSharedImageRequest::Tag::kUpdateDxgiFence: {
      auto& update = *request->get_update_dxgi_fence();
      OnUpdateDxgiFence(update.mailbox, update.dxgi_token, update.fence_value);
      break;
    }
    case mojom::DeferredSharedImageRequest::Tag::kUnregisterDxgiFence: {
      auto& unregister = *request->get_unregister_dxgi_fence();
      OnUnregisterDxgiFence(unregister.mailbox, unregister.dxgi_token);
      break;
    }
#endif  // BUILDFLAG(IS_WIN)
  }
}

void SharedImageStub::OnCreateSharedImagePool(
    mojom::CreateSharedImagePoolParamsPtr params) {
  TRACE_EVENT1("gpu", "SharedImageStub::OnCreateSharedImagePool", "pool_id",
               params->pool_id.ToString());

  if (!factory_->CreateSharedImagePool(params->pool_id,
                                       std::move(params->client_remote))) {
    LOG(ERROR) << "Unable to create SharedImagePool.";
    OnError();
    return;
  }
}

void SharedImageStub::OnDestroySharedImagePool(
    mojom::DestroySharedImagePoolParamsPtr params) {
  TRACE_EVENT1("gpu", "SharedImageStub::OnDestroySharedImagePool", "pool_id",
               params->pool_id.ToString());

  if (!factory_->DestroySharedImagePool(params->pool_id)) {
    LOG(ERROR) << "Unable to destroy SharedImagePool.";
    OnError();
    return;
  }
}

void SharedImageStub::OnCreateSharedImage(
    mojom::CreateSharedImageParamsPtr params) {
  TRACE_EVENT2("gpu", "SharedImageStub::OnCreateSharedImage", "width",
               params->si_info->meta.size.width(), "height",
               params->si_info->meta.size.height());
  if (!ValidateClientInfo(params->si_info->meta, channel_->client_type())) {
    OnError();
    return;
  }

  bool needs_gl = HasGLES2ReadOrWriteUsage(params->si_info->meta.usage);
  if (!MakeContextCurrent(needs_gl)) {
    OnError();
    return;
  }

  if (!factory_->CreateSharedImage(
          params->mailbox,
          SharedImageInfo(params->si_info->meta,
                          GetLabel(params->si_info->debug_label)),
          gpu::kNullSurfaceHandle, std::move(params->pool_id))) {
    LOG(ERROR) << kSICreationFailureError;
    OnError();
    return;
  }
}

void SharedImageStub::OnCreateSharedImageWithData(
    mojom::CreateSharedImageWithDataParamsPtr params) {
  TRACE_EVENT2("gpu", "SharedImageStub::OnCreateSharedImageWithData", "width",
               params->si_info->meta.size.width(), "height",
               params->si_info->meta.size.height());

  auto& metadata = params->si_info->meta;
  if (!ValidateClientInfo(metadata, channel_->client_type())) {
    OnError();
    return;
  }

  if (metadata.array_layers > 1) {
    LOG(ERROR) << "SharedImageStub: array_layers > 1 is not supported for "
                  "pixel upload";
    OnError();
    return;
  }

  bool needs_gl = HasGLES2ReadOrWriteUsage(metadata.usage);
  if (!MakeContextCurrent(needs_gl)) {
    OnError();
    return;
  }

  auto min_size = metadata.format.MaybeEstimatedSizeInBytes(metadata.size);
  if (params->pixel_data_size == 0 || !min_size ||
      params->pixel_data_size < min_size.value()) {
    LOG(ERROR) << "SharedImageStub: upload data size is invalid";
    OnError();
    return;
  }

  base::CheckedNumeric<size_t> safe_required_span_size =
      params->pixel_data_offset;
  safe_required_span_size += params->pixel_data_size;
  size_t required_span_size;
  if (!safe_required_span_size.AssignIfValid(&required_span_size)) {
    LOG(ERROR) << "SharedImageStub: upload data size and offset is invalid";
    OnError();
    return;
  }

  auto memory =
      upload_memory_mapping_.GetMemoryAsSpan<uint8_t>(required_span_size);
  if (memory.empty()) {
    LOG(ERROR) << "SharedImageStub: upload data does not have expected size";
    OnError();
    return;
  }

  auto subspan =
      memory.subspan(params->pixel_data_offset, params->pixel_data_size);

  if (!factory_->CreateSharedImage(
          params->mailbox,
          SharedImageInfo(metadata, GetLabel(params->si_info->debug_label)),
          subspan)) {
    LOG(ERROR) << kSICreationFailureError;
    OnError();
    return;
  }

  // If this is the last upload using a given buffer, release it.
  if (params->done_with_shm) {
    upload_memory_mapping_ = base::ReadOnlySharedMemoryMapping();
    upload_memory_ = base::ReadOnlySharedMemoryRegion();
  }
}

void SharedImageStub::OnCreateSharedImageWithBuffer(
    mojom::CreateSharedImageWithBufferParamsPtr params) {
  TRACE_EVENT2("gpu", "SharedImageStub::OnCreateSharedImageWithBuffer", "width",
               params->si_info->meta.size.width(), "height",
               params->si_info->meta.size.height());
  gfx::GpuMemoryBufferHandle buffer_handle = std::move(params->buffer_handle);

  if (!ValidateGpuMemoryBufferHandleWithMetadata(buffer_handle,
                                                 params->si_info->meta)) {
    OnError();
    return;
  }

  if (!CreateSharedImage(
          params->mailbox,
          SharedImageInfo(params->si_info->meta,
                          GetLabel(params->si_info->debug_label)),
          std::move(buffer_handle), std::move(params->pool_id))) {
    return;
  }
}

bool SharedImageStub::CreateSharedImage(
    const Mailbox& mailbox,
    const SharedImageInfo& info,
    gfx::GpuMemoryBufferHandle handle,
    std::optional<SharedImagePoolId> pool_id) {
  TRACE_EVENT2("gpu", "SharedImageStub::CreateSharedImage", "width",
               info.size.width(), "height", info.size.height());
  if (!ValidateClientInfo(info, channel_->client_type())) {
    OnError();
    return false;
  }

  bool needs_gl = HasGLES2ReadOrWriteUsage(info.usage);
  if (!MakeContextCurrent(needs_gl)) {
    OnError();
    return false;
  }

  if (!factory_->CreateSharedImage(mailbox, info, std::move(handle),
                                   std::move(pool_id))) {
    LOG(ERROR) << kSICreationFailureError;
    OnError();
    return false;
  }
  return true;
}

void SharedImageStub::OnUpdateSharedImage(const Mailbox& mailbox,
                                          gfx::GpuFenceHandle in_fence_handle) {
  TRACE_EVENT0("gpu", "SharedImageStub::OnUpdateSharedImage");

  if (!UpdateSharedImage(mailbox, std::move(in_fence_handle)))
    return;
}

bool SharedImageStub::UpdateSharedImage(const Mailbox& mailbox,
                                        gfx::GpuFenceHandle in_fence_handle) {
  TRACE_EVENT0("gpu", "SharedImageStub::UpdateSharedImage");

  if (!MakeContextCurrent()) {
    OnError();
    return false;
  }
  if (!factory_->UpdateSharedImage(mailbox, std::move(in_fence_handle))) {
    LOG(ERROR) << "SharedImageStub: Unable to update shared image";
    OnError();
    return false;
  }
  return true;
}

void SharedImageStub::OnAddReference(const Mailbox& mailbox) {
  TRACE_EVENT0("gpu", "SharedImageStub::OnAddReference");
  // Adding a secondary reference may materialize lazy GPU backings (e.g., via
  // CompoundImageBacking::OnAddSecondaryReference) which can require a current
  // GL context even when Skia is not using GL (e.g., Vulkan or Graphite).
  if (!MakeContextCurrent(/*needs_gl=*/true)) {
    OnError();
    return;
  }
  if (!factory_->AddSecondaryReference(mailbox)) {
    LOG(ERROR) << "SharedImageStub: Unable to add secondary reference";
    OnError();
    return;
  }
}

void SharedImageStub::OnDestroySharedImage(const Mailbox& mailbox) {
  TRACE_EVENT0("gpu", "SharedImageStub::OnDestroySharedImage");
  bool needs_gl =
      HasGLES2ReadOrWriteUsage(factory_->GetUsageForMailbox(mailbox));
  if (!MakeContextCurrent(needs_gl)) {
    OnError();
    return;
  }

  if (!factory_->DestroySharedImage(mailbox)) {
    LOG(ERROR) << "SharedImageStub: Unable to destroy shared image";
    OnError();
    return;
  }

#if BUILDFLAG(IS_WIN)
  registered_dxgi_fences_.erase(mailbox);
#endif
}

void SharedImageStub::OnCopyToGpuMemoryBuffer(const Mailbox& mailbox) {
  TRACE_EVENT0("gpu", "SharedImageStub::OnCopyToGpuMemoryBuffer");
  if (!MakeContextCurrent()) {
    OnError();
    return;
  }
  if (!factory_->CopyToGpuMemoryBuffer(mailbox)) {
    DLOG(ERROR) << "SharedImageStub: Unable to update shared GMB";
    OnError();
    return;
  }
}

#if BUILDFLAG(IS_WIN)
void SharedImageStub::CopyToGpuMemoryBufferAsync(
    const Mailbox& mailbox,
    base::OnceCallback<void(bool)> callback) {
  TRACE_EVENT0("gpu", "SharedImageStub::CopyToGpuMemoryBufferAsync");
  auto split_cb = base::SplitOnceCallback(std::move(callback));
  if (!factory_->CopyToGpuMemoryBufferAsync(mailbox,
                                            std::move(split_cb.first))) {
    DLOG(ERROR) << "SharedImageStub: Unable to update shared GMB";
    std::move(split_cb.second).Run(false);
    OnError();
    return;
  }
}

void SharedImageStub::OnRegisterDxgiFence(const Mailbox& mailbox,
                                          gfx::DXGIHandleToken dxgi_token,
                                          gfx::GpuFenceHandle fence_handle) {
  TRACE_EVENT0("gpu", "SharedImageStub::OnRegisterDxgiFence");
  if (!factory_->HasSharedImage(mailbox)) {
    LOG(ERROR) << "SharedImageStub: Trying to register a fence handle to a "
                  "invalid SharedImage.";
    OnError();
    return;
  }

  auto& mailbox_fences = registered_dxgi_fences_[mailbox];
  auto it = mailbox_fences.find(dxgi_token);
  if (it != mailbox_fences.end()) {
    LOG(ERROR) << "SharedImageStub: Trying to register the same fence handle "
                  "multiple times in SharedImage.";
    OnError();
    return;
  }

  mailbox_fences.emplace(dxgi_token,
                         gfx::D3DSharedFence::CreateFromScopedHandle(
                             fence_handle.Release(), dxgi_token));
}

void SharedImageStub::OnUpdateDxgiFence(const Mailbox& mailbox,
                                        gfx::DXGIHandleToken dxgi_token,
                                        uint64_t fence_value) {
  TRACE_EVENT0("gpu", "SharedImageStub::OnUpdateDxgiFence");
  if (!factory_->HasSharedImage(mailbox)) {
    LOG(ERROR) << "SharedImageStub: Trying to register a fence handle to a "
                  "invalid SharedImage.";
    OnError();
    return;
  }

  auto mailbox_fences_it = registered_dxgi_fences_.find(mailbox);
  if (mailbox_fences_it == registered_dxgi_fences_.end()) {
    LOG(ERROR) << "Trying to update a fence on shared image with no registered "
                  "fences.";
    OnError();
    return;
  }

  auto& mailbox_fences = mailbox_fences_it->second;
  auto fence_it = mailbox_fences.find(dxgi_token);
  if (fence_it == mailbox_fences.end()) {
    LOG(ERROR) << "Trying to update a fence that has not been registered with "
                  "shared image.";
    OnError();
    return;
  }

  scoped_refptr<gfx::D3DSharedFence> fence = fence_it->second;
  fence->Update(fence_value);

  channel_->gpu_channel_manager()->shared_image_manager()->UpdateExternalFence(
      mailbox, std::move(fence));
}

void SharedImageStub::OnUnregisterDxgiFence(const Mailbox& mailbox,
                                            gfx::DXGIHandleToken dxgi_token) {
  TRACE_EVENT0("gpu", "SharedImageStub::OnUnregisterDxgiFence");
  auto mailbox_fences_it = registered_dxgi_fences_.find(mailbox);
  if (mailbox_fences_it == registered_dxgi_fences_.end()) {
    LOG(ERROR) << "Trying to unregister a fence on shared image with no "
                  "registered fences.";
    OnError();
    return;
  }

  auto& mailbox_fences = mailbox_fences_it->second;
  auto fence_it = mailbox_fences.find(dxgi_token);
  if (fence_it == mailbox_fences.end()) {
    LOG(ERROR) << "Trying to unregister a fence that has not been registered "
                  "with shared image.";
    OnError();
    return;
  }

  mailbox_fences.erase(fence_it);

  if (mailbox_fences.empty()) {
    registered_dxgi_fences_.erase(mailbox_fences_it);
  }
}

#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_FUCHSIA)
void SharedImageStub::RegisterSysmemBufferCollection(
    zx::eventpair service_handle,
    zx::channel sysmem_token,
    const viz::SharedImageFormat& format,
    gfx::BufferUsage usage,
    bool register_with_image_pipe) {
  if (!service_handle || !sysmem_token) {
    OnError();
    return;
  }

  factory_->RegisterSysmemBufferCollection(std::move(service_handle),
                                           std::move(sysmem_token), format,
                                           usage, register_with_image_pipe);
}
#endif  // BUILDFLAG(IS_FUCHSIA)

void SharedImageStub::OnRegisterSharedImageUploadBuffer(
    base::ReadOnlySharedMemoryRegion shm) {
  TRACE_EVENT0("gpu", "SharedImageStub::OnRegisterSharedImageUploadBuffer");
  upload_memory_ = std::move(shm);
  upload_memory_mapping_ = upload_memory_.Map();
  if (!upload_memory_mapping_.IsValid()) {
    LOG(ERROR)
        << "SharedImageStub: Unable to map shared memory for upload data";
    OnError();
    return;
  }
}

bool SharedImageStub::MakeContextCurrent(bool needs_gl) {
  // Software Renderer doesn't have valid context_state_.
  if (!context_state_) {
    return true;
  }

  if (context_state_->context_lost()) {
    LOG(ERROR) << "SharedImageStub: context already lost";
    return false;
  }

  // |factory_| never writes to the surface, so pass nullptr to
  // improve performance. https://crbug.com/457431
  auto* context = context_state_->real_context();
  if (context->IsCurrent(nullptr))
    return !context_state_->CheckResetStatus(needs_gl);
  return context_state_->MakeCurrent(/*surface=*/nullptr, needs_gl);
}

ContextResult SharedImageStub::Initialize() {
  auto* channel_manager = channel_->gpu_channel_manager();
  DCHECK(!context_state_);

  if (gl::GetGLImplementation() != gl::kGLImplementationDisabled) {
    ContextResult result;
    context_state_ = channel_manager->GetSharedContextState(&result);
    if (result != ContextResult::kSuccess) {
      LOG(ERROR) << "SharedImageStub: unable to create context";
      context_state_ = nullptr;
      return result;
    }
    DCHECK(context_state_);
    DCHECK(!context_state_->context_lost());
    // Some shared image backing factories will use GL in ctor, so we need GL
    // even if chrome is using non-GL backing.
    if (!MakeContextCurrent(/*needs_gl=*/true)) {
      context_state_ = nullptr;
      return ContextResult::kTransientFailure;
    }
  }

  factory_ = std::make_unique<SharedImageFactory>(
      channel_manager->gpu_preferences(),
      channel_manager->gpu_driver_bug_workarounds(),
      channel_manager->gpu_feature_info(), context_state_.get(),
      channel_manager->shared_image_manager(), memory_tracker(),
      /*is_for_display_compositor=*/false);
  gpu_channel_shared_image_interface_ =
      base::MakeRefCounted<GpuChannelSharedImageInterface>(
          weak_factory_.GetWeakPtr());
  return ContextResult::kSuccess;
}

void SharedImageStub::OnError() {
  channel_->Stop();
}

uint64_t SharedImageStub::GetSize() const {
  return memory_tracker_->GetSize();
}

bool SharedImageStub::CopyNativeBufferToSharedMemoryAsync(
    gfx::GpuMemoryBufferHandle buffer_handle,
    base::UnsafeSharedMemoryRegion shared_memory) {
  if (!ValidateGpuMemoryBufferHandle(buffer_handle)) {
    return false;
  }

  return factory_->CopyNativeBufferToSharedMemoryAsync(
      std::move(buffer_handle), std::move(shared_memory));
}

gfx::GpuMemoryBufferHandle SharedImageStub::CreateGpuMemoryBufferHandle(
    const gfx::Size& size,
    const viz::SharedImageFormat& format,
    gfx::BufferUsage buffer_usage) {
  if (SharedImageFactory::IsNativeBufferSupported(format, buffer_usage)) {
#if BUILDFLAG(IS_ANDROID)
    // Creation of native buffer handles is not supported on Android (the
    // only way that a non-null GpuMemoryBufferHandle can be created on
    // Android is by importing an external AHB).
    return gfx::GpuMemoryBufferHandle();
#else
    return factory_->CreateNativeGpuMemoryBufferHandle(size, format,
                                                       buffer_usage);
#endif
  } else {
    if (SharedMemoryImageBackingFactory::IsBufferUsageSupported(buffer_usage) &&
        SharedMemoryImageBackingFactory::IsSizeValidForFormat(size, format)) {
      return SharedMemoryImageBackingFactory::CreateGpuMemoryBufferHandle(
          size, format);
    }
  }
  return gfx::GpuMemoryBufferHandle();
}

gfx::GpuMemoryBufferHandle SharedImageStub::CreateSharedImageWithHandle(
    const Mailbox& mailbox,
    mojom::SharedImageInfoPtr info,
    gfx::BufferUsage buffer_usage,
    const std::optional<SharedImagePoolId>& pool_id) {
  auto handle_for_client = CreateGpuMemoryBufferHandle(
      info->meta.size, info->meta.format, buffer_usage);
  auto handle_for_service = handle_for_client.Clone();

  if (!handle_for_service.is_null()) {
    CHECK(!handle_for_client.is_null());

    // Clear the external sampler prefs for shared memory case if it is set.
    // Note that the |si_info.format| is a reference, so any modifications to it
    // will also be reflected at the place from which this method is called
    // from. https://issues.chromium.org/339546249.
    if (info->meta.format.PrefersExternalSampler() &&
        (handle_for_service.type ==
         gfx::GpuMemoryBufferType::SHARED_MEMORY_BUFFER)) {
      info->meta.format.ClearPrefersExternalSampler();
      if (info->meta.alpha_type == kPremul_SkAlphaType) {
        info->meta.alpha_type = kUnpremul_SkAlphaType;
      }
    }
    auto run_on_main = base::BindOnce(
        [](base::WeakPtr<SharedImageStub> stub, const Mailbox& mailbox,
           mojom::SharedImageInfoPtr info, gfx::GpuMemoryBufferHandle handle,
           std::optional<SharedImagePoolId> pool_id) {
          if (stub) {
            stub->CreateSharedImage(
                mailbox,
                SharedImageInfo(info->meta, stub->GetLabel(info->debug_label)),
                std::move(handle), std::move(pool_id));
          }
        },
        weak_factory_.GetWeakPtr(), mailbox, std::move(info),
        std::move(handle_for_service), pool_id);
    channel_->scheduler()->ScheduleTask(
        Scheduler::Task(sequence_, std::move(run_on_main), {}, SyncToken()));
  }

  return handle_for_client;
}

bool SharedImageStub::ValidateGpuMemoryBufferHandle(
    const gfx::GpuMemoryBufferHandle& buffer_handle) {
  if (buffer_handle.is_null()) {
    LOG(ERROR) << "SharedImageStub: GpuMemoryBufferHandle is null.";
    return false;
  }

  // Shared memory always allowed.
  if (buffer_handle.type == gfx::GpuMemoryBufferType::SHARED_MEMORY_BUFFER) {
    return true;
  }

#if BUILDFLAG(IS_ANDROID)
  if (channel_->client_type() == viz::mojom::GpuClientType::kRenderer) {
    LOG(ERROR) << "AHardwareBuffers are not allowed from renderer processes";
    return false;
  }
#endif

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  if (channel_->client_type() == viz::mojom::GpuClientType::kRenderer) {
    if (buffer_handle.type == gfx::GpuMemoryBufferType::NATIVE_PIXMAP) {
      auto modifier = buffer_handle.native_pixmap_handle().modifier;
      if (modifier != gfx::NativePixmapHandle::kNoModifier &&
          modifier != gfx::NativePixmapHandle::kLinearModifier) {
        LOG(ERROR) << "Only linear buffers are allowed from renderer processes";
        return false;
      }
    }
  }
#endif

  // TODO(crbug.com/565252393): Add validation
  return true;
}

bool SharedImageStub::ValidateGpuMemoryBufferHandleWithMetadata(
    const gfx::GpuMemoryBufferHandle& buffer_handle,
    const SharedImageMetadata& metadata) {
  if (!ValidateGpuMemoryBufferHandle(buffer_handle)) {
    return false;
  }

#if BUILDFLAG(IS_OZONE)
  if (channel_->client_type() == viz::mojom::GpuClientType::kOOPVD &&
      buffer_handle.type == gfx::NATIVE_PIXMAP) {
    const auto& pixmap_handle = buffer_handle.native_pixmap_handle();
    auto format = metadata.format;
    // Video Buffer may be packed to have a tighter stride than shared memory
    // row, examples are NV15 or MT2T, where there's no padding bits within the
    // component.
    if (!gfx::CanFitImageForSizeAndFormat(pixmap_handle, metadata.size, format,
                                          /*assume_single_memory_object=*/false,
                                          /*maybe_packed=*/true)) {
      LOG(ERROR)
          << "SharedImageStub: Unable to import buffer, failed validation.";
      return false;
    }
    if (gfx::CloneHandleForIPC(pixmap_handle).planes.empty()) {
      LOG(ERROR) << "SharedImageStub: Unable to import buffer, failed to dup "
                    "buffer fds.";
      return false;
    }
  }

#endif  // BUILDFLAG(IS_OZONE)

  // TODO(crbug.com/565252393): Add validation
  return true;
}

std::string SharedImageStub::GetLabel(const std::string& debug_label) const {
  // For cross process shared images, compose the label from the client pid for
  // easier identification in debug tools.
  return debug_label + "_Pid:" + base::NumberToString(channel_->client_pid());
}

}  // namespace gpu
