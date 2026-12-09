// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/command_buffer/service/shared_image/d3d_image_backing.h"

#include <d3d11_3.h>
#include <d3d11on12.h>
#include <wrl/client.h>

#include <variant>

#include "base/compiler_specific.h"

// clang-format off
#include <dawn/native/D3D11Backend.h>
#include <dawn/native/D3D12Backend.h>
#include <dawn/native/D3DBackend.h>
// clang-format on

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/not_fatal_until.h"
#include "base/notreached.h"
#include "base/strings/stringprintf.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/single_thread_task_runner.h"
#include "base/trace_event/trace_event.h"
#include "gpu/command_buffer/common/shared_image_trace_utils.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/command_buffer/service/dawn_context_provider.h"
#include "gpu/command_buffer/service/dxgi_shared_handle_manager.h"
#include "gpu/command_buffer/service/shared_context_state.h"
#include "gpu/command_buffer/service/shared_image/copy_image_plane.h"
#include "gpu/command_buffer/service/shared_image/d3d_access_object.h"
#include "gpu/command_buffer/service/shared_image/d3d_image_representation.h"
#include "gpu/command_buffer/service/shared_image/d3d_image_utils.h"
#include "gpu/command_buffer/service/shared_image/shared_image_format_service_utils.h"
#include "gpu/command_buffer/service/shared_image/skia_gl_image_representation.h"
#include "gpu/command_buffer/service/shared_image/skia_graphite_dawn_image_representation.h"
#include "gpu/config/gpu_finch_features.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "third_party/skia/include/gpu/ganesh/GrBackendSemaphore.h"
#include "ui/gfx/color_space_win.h"
#include "ui/gfx/win/d3d_shared_fence.h"
#include "ui/gl/direct_composition_support.h"
#include "ui/gl/egl_util.h"
#include "ui/gl/gl_angle_util_win.h"
#include "ui/gl/gl_bindings.h"
#include "ui/gl/gl_features.h"
#include "ui/gl/scoped_restore_texture.h"

#if BUILDFLAG(SKIA_USE_DAWN)
#include "gpu/command_buffer/service/dawn_context_provider.h"
#endif

#if BUILDFLAG(DAWN_ENABLE_BACKEND_OPENGLES)
#include "gpu/command_buffer/service/shared_image/dawn_egl_image_representation.h"
#endif

#ifndef EGL_ANGLE_image_d3d11_texture
#define EGL_D3D11_TEXTURE_ANGLE 0x3484
#define EGL_TEXTURE_INTERNAL_FORMAT_ANGLE 0x345D
#define EGL_D3D11_TEXTURE_PLANE_ANGLE 0x3492
#define EGL_D3D11_TEXTURE_ARRAY_SLICE_ANGLE 0x3493
#endif /* EGL_ANGLE_image_d3d11_texture */

namespace gpu {

namespace {

bool WaitFence(const D3DAccessObject& access_object,
               gfx::D3DSharedFence* fence) {
  return std::visit(
      absl::Overload{
          [&](const Microsoft::WRL::ComPtr<ID3D11Device>& device) {
            return fence->WaitD3D11(device);
          },
          [&](const Microsoft::WRL::ComPtr<ID3D12CommandQueue>& queue) {
            return fence->WaitD3D12(queue);
          }},
      access_object);
}

scoped_refptr<gfx::D3DSharedFence> CreateFence(
    const D3DAccessObject& access_object) {
  return std::visit(
      absl::Overload{
          [](const Microsoft::WRL::ComPtr<ID3D11Device>& device) {
            return gfx::D3DSharedFence::CreateForD3D11(device);
          },
          [](const Microsoft::WRL::ComPtr<ID3D12CommandQueue>& queue) {
            return gfx::D3DSharedFence::CreateForD3D12(queue);
          }},
      access_object);
}

bool SignalFence(const D3DAccessObject& access_object,
                 gfx::D3DSharedFence* fence) {
  return std::visit(
      absl::Overload{
          [&](const Microsoft::WRL::ComPtr<ID3D11Device>& /*device*/) {
            return fence->IncrementAndSignalD3D11();
          },
          [&](const Microsoft::WRL::ComPtr<ID3D12CommandQueue>& /*queue*/) {
            return fence->IncrementAndSignalD3D12();
          }},
      access_object);
}

// Returns true if `d3d11_device` is a D3D11On12 device whose texture can be
// unwrapped to a D3D12 resource. Requires the kDCompOnD3D12 feature.
bool CanUseD3D12(ID3D11Device* d3d11_device,
                 const D3D11_TEXTURE2D_DESC& d3d11_texture_desc) {
  if (!base::FeatureList::IsEnabled(features::kDCompOnD3D12)) {
    return false;
  }
  Microsoft::WRL::ComPtr<ID3D11On12Device2> d3d11on12_device;
  HRESULT hr = d3d11_device->QueryInterface(IID_PPV_ARGS(&d3d11on12_device));
  // D3D11 keyed mutex resources can not be unwrapped to D3D12 resources by
  // D3D11On12.
  return SUCCEEDED(hr) && !(d3d11_texture_desc.MiscFlags &
                            D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX);
}

// Unwraps a D3D11on12 texture to its underlying D3D12 resource. Note that
// UnwrapUnderlyingResource is not guaranteed to return the same D3D12 resource
// for multiple calls with the same D3D11 resource.
Microsoft::WRL::ComPtr<ID3D12Resource> PrepareD3D11on12TextureForD3D12(
    ID3D11Resource* d3d11_texture,
    ID3D12CommandQueue* d3d12_command_queue) {
  CHECK(d3d11_texture);
  CHECK(d3d12_command_queue);
  Microsoft::WRL::ComPtr<ID3D11Device> d3d11_device;
  d3d11_texture->GetDevice(&d3d11_device);
  Microsoft::WRL::ComPtr<ID3D11On12Device2> d3d11on12_device;
  HRESULT hr = d3d11_device.As(&d3d11on12_device);
  CHECK_EQ(hr, S_OK);

  // Get D3D12 resource ready.
  Microsoft::WRL::ComPtr<ID3D12Resource> d3d12_resource;
  hr = d3d11on12_device->UnwrapUnderlyingResource(
      d3d11_texture, d3d12_command_queue, IID_PPV_ARGS(&d3d12_resource));
  CHECK_EQ(hr, S_OK) << "Failed to unwrap D3D11 texture: "
                     << logging::SystemErrorCodeToString(hr);

  // UnwrapUnderlyingResource doesn't flush, and it may schedule GPU work. We
  // should therefore flush the D3D11 device context here. See:
  // https://learn.microsoft.com/en-us/windows/win32/api/d3d11on12/nf-d3d11on12-id3d11on12device2-unwrapunderlyingresource
  Microsoft::WRL::ComPtr<ID3D11DeviceContext> device_context;
  d3d11_device->GetImmediateContext(&device_context);
  device_context->Flush();

  return d3d12_resource;
}

// Returns the D3D11on12 texture back to the 11On12 layer.
void PrepareD3D11on12TextureForD3D11(ID3D11Resource* d3d11_texture) {
  Microsoft::WRL::ComPtr<ID3D11Device> d3d11_device;
  d3d11_texture->GetDevice(&d3d11_device);
  Microsoft::WRL::ComPtr<ID3D11On12Device2> d3d11on12_device2;
  HRESULT hr = d3d11_device.As(&d3d11on12_device2);
  CHECK_EQ(hr, S_OK);

  // Acquire wrapped resources.
  d3d11on12_device2->ReturnUnderlyingResource(d3d11_texture, 0, nullptr,
                                              nullptr);
}

Microsoft::WRL::ComPtr<ID3D11Texture2D> OpenD3D12ResourceOnD3D11(
    ID3D12Resource* d3d12_resource,
    ID3D11Device* d3d11_device) {
  CHECK(d3d12_resource);
  CHECK(d3d11_device);

  Microsoft::WRL::ComPtr<ID3D12Device> d3d12_device;
  HRESULT hr = d3d12_resource->GetDevice(IID_PPV_ARGS(&d3d12_device));
  CHECK_EQ(hr, S_OK);

  HANDLE raw_handle = nullptr;
  hr = d3d12_device->CreateSharedHandle(d3d12_resource, /*pAttributes=*/nullptr,
                                        GENERIC_ALL,
                                        /*Name=*/nullptr, &raw_handle);
  if (FAILED(hr)) {
    LOG(ERROR) << "Failed to create shared handle for D3D12 resource: "
               << logging::SystemErrorCodeToString(hr);
    return nullptr;
  }
  base::win::ScopedHandle shared_handle(raw_handle);

  Microsoft::WRL::ComPtr<ID3D11Device1> d3d11_device1;
  CHECK_EQ(d3d11_device->QueryInterface(IID_PPV_ARGS(&d3d11_device1)), S_OK);

  Microsoft::WRL::ComPtr<ID3D11Texture2D> d3d11_texture;
  hr = d3d11_device1->OpenSharedResource1(shared_handle.get(),
                                          IID_PPV_ARGS(&d3d11_texture));
  if (FAILED(hr)) {
    LOG(ERROR) << "Unable to open shared D3D12 resource on D3D11: "
               << logging::SystemErrorCodeToString(hr);
    return nullptr;
  }
  return d3d11_texture;
}

bool BindEGLImageToTexture(GLenum texture_target, void* egl_image) {
  if (!egl_image) {
    LOG(ERROR) << "EGL image is null";
    return false;
  }
  glEGLImageTargetTexture2DOES(texture_target, egl_image);
  if (eglGetError() != static_cast<EGLint>(EGL_SUCCESS)) {
    LOG(ERROR) << "Failed to bind EGL image to the texture"
               << ui::GetLastEGLErrorString();
    return false;
  }
  return true;
}

bool CanUseUpdateSubresource(const std::vector<SkPixmap>& pixmaps) {
  if (pixmaps.size() == 1u) {
    return true;
  }

  const uint8_t* addr = static_cast<const uint8_t*>(pixmaps[0].addr());
  size_t plane_offset = pixmaps[0].computeByteSize();
  for (size_t i = 1; i < pixmaps.size(); ++i) {
    // UpdateSubresource() cannot update planes individually, so the planes'
    // data has to be packed in one memory block.
    if (static_cast<const uint8_t*>(pixmaps[i].addr()) !=
        UNSAFE_TODO(addr + plane_offset)) {
      return false;
    }
    plane_offset += pixmaps[i].computeByteSize();
  }

  return true;
}

Microsoft::WRL::ComPtr<ID3D11Device> GetDawnD3D11Device(
    const wgpu::Device& device,
    wgpu::BackendType backend_type,
    const bool is_graphite_device) {
  // For D3D12 backend, D3D11On12 interop is only set up when the device is the
  // graphite device (the primary device from DawnContextProvider). A
  // non-graphite WebGPU device can also have a D3D12 backend, but in that case
  // we skip the D3D11On12 path and return nullptr. The caller should fall back
  // to using a DXGI shared handle to import the texture into the WebGPU device
  // instead.
  Microsoft::WRL::ComPtr<ID3D11Device> dawn_d3d11_device;
  if (backend_type == wgpu::BackendType::D3D11) {
    dawn_d3d11_device = dawn::native::d3d11::GetD3D11Device(device.Get());
  } else if (base::FeatureList::IsEnabled(features::kDCompOnD3D12) &&
             backend_type == wgpu::BackendType::D3D12 && is_graphite_device) {
    Microsoft::WRL::ComPtr<ID3D11On12Device> dawn_d3d12_device;
    dawn_d3d12_device =
        dawn::native::d3d12::GetOrCreateD3D11On12Device(device.Get());
    HRESULT hr = dawn_d3d12_device.As(&dawn_d3d11_device);
    CHECK_EQ(hr, S_OK);
  }
  // Return a nullptr for D3D12 if kDCompOnD3D12 is not enabled.
  return dawn_d3d11_device;
}

Microsoft::WRL::ComPtr<IDCompositionTexture> CreateDCompTexture(
    IUnknown* d3d_resource,
    SkAlphaType alpha_type,
    const gfx::ColorSpace& color_space) {
  HRESULT hr = S_OK;

  Microsoft::WRL::ComPtr<IDCompositionDevice3> dcomp_device =
      gl::GetDirectCompositionDevice();
  Microsoft::WRL::ComPtr<IDCompositionDevice4> dcomp_device4;
  hr = dcomp_device.As(&dcomp_device4);
  CHECK_EQ(hr, S_OK) << ", QueryInterface failed: "
                     << logging::SystemErrorCodeToString(hr);

  Microsoft::WRL::ComPtr<IDCompositionTexture> dcomp_texture;
  hr = dcomp_device4->CreateCompositionTexture(d3d_resource, &dcomp_texture);
  CHECK_EQ(hr, S_OK) << ", CreateCompositionTexture failed: "
                     << logging::SystemErrorCodeToString(hr);

  hr = dcomp_texture->SetAlphaMode(SkAlphaTypeIsOpaque(alpha_type)
                                       ? DXGI_ALPHA_MODE_IGNORE
                                       : DXGI_ALPHA_MODE_PREMULTIPLIED);
  CHECK_EQ(hr, S_OK) << ", SetAlphaMode failed: "
                     << logging::SystemErrorCodeToString(hr);

  hr = dcomp_texture->SetColorSpace(
      gfx::ColorSpaceWin::GetDXGIColorSpace(color_space));
  CHECK_EQ(hr, S_OK) << ", SetColorSpace failed: "
                     << logging::SystemErrorCodeToString(hr);

  return dcomp_texture;
}

// Returns true if we need to wait for the DComp texture fence, false if the
// fence is already past the wait value.
template <typename T>
bool ShouldWaitForDCompTextureFence(T& d3d_fence,
                                    uint64_t& fence_value,
                                    IDCompositionTexture* dcomp_texture) {
  HRESULT hr =
      dcomp_texture->GetAvailableFence(&fence_value, IID_PPV_ARGS(&d3d_fence));
  CHECK_EQ(hr, S_OK) << ", GetAvailableFence failed: "
                     << logging::SystemErrorCodeToString(hr);
  // `GetAvailableFence` will return a null fence if the texture is still
  // attached to the DComp tree. We cannot end the read access at this point
  // since DWM can still scanout from the texture. This is probably a bug where
  // the output device ended an overlay access while the overlay image was
  // still in the DComp tree.
  //
  // This can also trigger if we have multiple concurrent outstanding overlay
  // read accesses, which is not currently supported.
  CHECK(d3d_fence) << "Overlay access is still in use by DWM.";

  // If the fence is already past the wait value, we don't need to wait on it.
  return d3d_fence->GetCompletedValue() < fence_value;
}

}  // namespace

// GLTextureHolder
D3DImageBacking::GLTextureHolder::GLTextureHolder(
    base::PassKey<D3DImageBacking>,
    scoped_refptr<gles2::TexturePassthrough> texture_passthrough,
    gl::ScopedEGLImage egl_image)
    : texture_passthrough_(std::move(texture_passthrough)),
      egl_image_(std::move(egl_image)) {}

bool D3DImageBacking::GLTextureHolder::BindEGLImageToTexture() {
  if (!needs_rebind_) {
    return true;
  }

  gl::GLApi* const api = gl::g_current_gl_context;
  gl::ScopedRestoreTexture scoped_restore(api, GL_TEXTURE_2D);

  DCHECK_EQ(texture_passthrough_->target(),
            static_cast<unsigned>(GL_TEXTURE_2D));
  api->glBindTextureFn(GL_TEXTURE_2D, texture_passthrough_->service_id());

  if (!::gpu::BindEGLImageToTexture(GL_TEXTURE_2D, egl_image_.get())) {
    return false;
  }

  needs_rebind_ = false;
  return true;
}

void D3DImageBacking::GLTextureHolder::MarkContextLost() {
  if (texture_passthrough_) {
    texture_passthrough_->MarkContextLost();
  }
}

D3DImageBacking::GLTextureHolder::~GLTextureHolder() = default;

// PersistentGraphiteDawnAccess. This is ref counted because it would out-live
// the parent backing when its ref is kept inside a GraphiteTextureHolder.
class D3DImageBacking::PersistentGraphiteDawnAccess
    : public base::RefCountedThreadSafe<PersistentGraphiteDawnAccess> {
 public:
  PersistentGraphiteDawnAccess(scoped_refptr<SharedContextState> context_state,
                               wgpu::Device device,
                               wgpu::Texture texture,
                               wgpu::SharedTextureMemory texture_memory,
                               bool is_multi_plane);

  // Must be called after construction. Since constructor cannot return error,
  // this provides a way to initialize the access and return a result.
  bool BeginAccess(bool is_cleared,
                   scoped_refptr<gfx::D3DSharedFence> wait_fence = nullptr);

  bool access_begun() const { return access_begun_; }

  // Force EndAccess and invalidate the persistent access. It's invalid to use
  // this persistent access afterwards.
  // This function is necessary to disable the persistent access even if its
  // ref is still being held by GraphiteTextureHolder.
  void Invalidate();

  bool WaitForDCompBeforeWrite(
      scoped_refptr<gfx::D3DSharedFence> dcomp_texture_available_fence);

  const wgpu::Device& device() const { return device_; }
  const wgpu::Texture& texture() const { return texture_; }
  const wgpu::SharedTextureMemory& shared_texture_memory() const {
    return texture_memory_;
  }

  void SetNeedFlushCommands(bool need) { need_flush_commands_ = need; }

  // Return true if a flush was made.
  bool FlushCommandsIfNeeded();

  // Update the initialized status of the texture. Might return false if error.
  bool SetCleared(bool is_cleared);

  bool IsGraphiteDevice(const wgpu::Device& device) const;
  bool IsGraphiteD3D11Device(
      const Microsoft::WRL::ComPtr<ID3D11Device>& d3d11_device) const;

 private:
  friend class base::RefCountedThreadSafe<PersistentGraphiteDawnAccess>;

  ~PersistentGraphiteDawnAccess();

  scoped_refptr<SharedContextState> context_state_;
  wgpu::Device device_;
  wgpu::Texture texture_;
  wgpu::SharedTextureMemory texture_memory_;
  const bool is_multi_plane_;
  bool access_begun_ = false;
  // Flag indicates whether should flush graphite's submits before accessing
  // the backing in ANGLE/WebGPU.
  bool need_flush_commands_ = false;
};

D3DImageBacking::PersistentGraphiteDawnAccess::PersistentGraphiteDawnAccess(
    scoped_refptr<SharedContextState> context_state,
    wgpu::Device device,
    wgpu::Texture texture,
    wgpu::SharedTextureMemory texture_memory,
    bool is_multi_plane)
    : context_state_(std::move(context_state)),
      device_(std::move(device)),
      texture_(std::move(texture)),
      texture_memory_(std::move(texture_memory)),
      is_multi_plane_(is_multi_plane) {}

bool D3DImageBacking::PersistentGraphiteDawnAccess::BeginAccess(
    bool is_cleared,
    scoped_refptr<gfx::D3DSharedFence> wait_fence) {
  // In persistent access, we don't require Dawn to signal any fence.
  wgpu::SharedTextureMemoryD3D11BeginState d3d11_begin_state = {};
  d3d11_begin_state.requiresEndAccessFence = false;

  wgpu::SharedTextureMemoryBeginAccessDescriptor desc = {};
  desc.initialized = is_cleared;
  desc.nextInChain = &d3d11_begin_state;

  wgpu::SharedFence shared_fence;
  uint64_t signaled_value = 0;
  if (wait_fence) {
    shared_fence = CreateDawnSharedFence(device_, wait_fence);
    signaled_value = wait_fence->GetFenceValue();
    desc.fenceCount = 1;
    desc.fences = &shared_fence;
    desc.signaledValueCount = 1;
    desc.signaledValues = &signaled_value;
  }

  if (texture_memory_.BeginAccess(texture_, &desc) == wgpu::Status::Success) {
    access_begun_ = true;
    return true;
  }

  LOG(ERROR) << "SharedTextureMemory::BeginAccess() failed.";
  access_begun_ = false;
  texture_memory_ = nullptr;
  texture_ = nullptr;
  return false;
}

D3DImageBacking::PersistentGraphiteDawnAccess::~PersistentGraphiteDawnAccess() {
  Invalidate();
}

void D3DImageBacking::PersistentGraphiteDawnAccess::Invalidate() {
  if (!texture_memory_ || texture_memory_.IsDeviceLost()) {
    access_begun_ = false;
    return;
  }

  if (access_begun_) {
    wgpu::SharedTextureMemoryEndAccessState end_state = {};
    texture_memory_.EndAccess(texture_, &end_state);
    access_begun_ = false;
  }

  texture_memory_ = nullptr;
  texture_ = nullptr;
}

bool D3DImageBacking::PersistentGraphiteDawnAccess::FlushCommandsIfNeeded() {
  if (!need_flush_commands_ || !context_state_) {
    return false;
  }

  need_flush_commands_ = false;

  if (texture_memory_.IsDeviceLost()) {
    // This might happen if the device is lost. Skip submitting.
    return false;
  }

  context_state_->SubmitIfNecessary({}, /*need_graphite_submit=*/true);

  return true;
}

bool D3DImageBacking::PersistentGraphiteDawnAccess::WaitForDCompBeforeWrite(
    scoped_refptr<gfx::D3DSharedFence> dcomp_texture_available_fence) {
  if (!dcomp_texture_available_fence) {
    return true;
  }

  bool is_cleared = false;
  if (access_begun_) {
    // Temporarily end Dawn's access.
    wgpu::SharedTextureMemoryEndAccessState end_state = {};
    texture_memory_.EndAccess(texture_, &end_state);
    access_begun_ = false;

    // Sanity check that EndAccess() didn't forward prior fences because we
    // didn't submit. There should be only one fence exported (owned by Dawn).
    CHECK_LE(end_state.fenceCount, 1u);
    is_cleared = end_state.initialized;
  }

  // Restart BeginAccess to pass the fence to Dawn.
  // When Dawn's submit() is called after this point, it will wait for the fence
  // before sending Dawn's related commands to the driver. Note that if there
  // had been a wait fence being sent priorly and we hadn't submitted, that wait
  // would have been lost. However such situation shouldn't exist. Because we
  // only got here because of an exclusive write access, there shouldn't be any
  // concurrent dcomp texture access in the middle between the prior write
  // access and current write access.
  return BeginAccess(is_cleared, std::move(dcomp_texture_available_fence));
}

bool D3DImageBacking::PersistentGraphiteDawnAccess::SetCleared(
    bool is_cleared) {
  // The only way to notify Dawn about init status is via STM.BeginAccess. So
  // end Dawn's access temporarily and BeginAccess again.
  if (access_begun_) {
    wgpu::SharedTextureMemoryEndAccessState end_state = {};
    texture_memory_.EndAccess(texture_, &end_state);
    access_begun_ = false;
  }

  // Multiplanar textures cannot have Dawn access begun until they are
  // initialized.
  if (is_multi_plane_ && !is_cleared) {
    return true;
  }

  // Call Dawn's BeginAccess again.
  return BeginAccess(is_cleared);
}

bool D3DImageBacking::PersistentGraphiteDawnAccess::IsGraphiteDevice(
    const wgpu::Device& device) const {
  return device_.Get() == device.Get();
}

bool D3DImageBacking::PersistentGraphiteDawnAccess::IsGraphiteD3D11Device(
    const Microsoft::WRL::ComPtr<ID3D11Device>& d3d11_device) const {
  auto graphite_d3d11_device =
      dawn::native::d3d11::GetD3D11Device(device_.Get());
  return d3d11_device.Get() == graphite_d3d11_device.Get();
}

// GraphiteTextureHolder keeps a ref to DawnSharedTextureCache and
// PersistentGraphiteDawnAccess to keep wgpu::Texture & and its access valid
// until this holder is destroyed.
class D3DImageBacking::GraphiteTextureHolder
    : public SkiaImageRepresentation::GraphiteTextureHolder {
 public:
  using Base = SkiaImageRepresentation::GraphiteTextureHolder;

  GraphiteTextureHolder(
      scoped_refptr<DawnSharedTextureCache> shared_texture_cache,
      scoped_refptr<PersistentGraphiteDawnAccess>
          persistent_graphite_dawn_access,
      skgpu::graphite::BackendTexture backend_texture)
      : Base(std::move(backend_texture)),
        shared_texture_cache_(std::move(shared_texture_cache)),
        persistent_graphite_dawn_access_(
            std::move(persistent_graphite_dawn_access)) {}

 private:
  ~GraphiteTextureHolder() override = default;

  scoped_refptr<DawnSharedTextureCache> shared_texture_cache_;
  scoped_refptr<PersistentGraphiteDawnAccess> persistent_graphite_dawn_access_;
};

// static
scoped_refptr<D3DImageBacking::GLTextureHolder>
D3DImageBacking::CreateGLTexture(
    const GLFormatDesc& gl_format_desc,
    Microsoft::WRL::ComPtr<ID3D11Texture2D> d3d11_texture,
    GLenum texture_target,
    unsigned array_slice,
    unsigned plane_index,
    bool is_multi_plane_format) {
  gl::GLApi* const api = gl::g_current_gl_context;
  gl::ScopedRestoreTexture scoped_restore(api, texture_target);

  GLuint service_id = 0;
  api->glGenTexturesFn(1, &service_id);
  api->glBindTextureFn(texture_target, service_id);

  // These need to be set for the texture to be considered mipmap complete.
  api->glTexParameteriFn(texture_target, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  api->glTexParameteriFn(texture_target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

  // These are not strictly required but guard against some checks if NPOT
  // texture support is disabled.
  api->glTexParameteriFn(texture_target, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  api->glTexParameteriFn(texture_target, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

  // EGL_D3D11_TEXTURE_PLANE_ANGLE only applies to multi-planar YUV textures
  // (NV12/P010/P016); packed single-plane YUV formats (Y410/Y210) have no
  // planes and ANGLE rejects the attribute for them.
  std::vector<EGLint> egl_attribs = {
      EGL_TEXTURE_INTERNAL_FORMAT_ANGLE,
      static_cast<EGLint>(gl_format_desc.image_internal_format),
      EGL_D3D11_TEXTURE_ARRAY_SLICE_ANGLE,
      static_cast<EGLint>(array_slice),
  };
  if (is_multi_plane_format) {
    egl_attribs.push_back(EGL_D3D11_TEXTURE_PLANE_ANGLE);
    egl_attribs.push_back(static_cast<EGLint>(plane_index));
  }
  egl_attribs.push_back(EGL_NONE);

  auto egl_image = gl::MakeScopedEGLImage(
      EGL_NO_CONTEXT, EGL_D3D11_TEXTURE_ANGLE,
      static_cast<EGLClientBuffer>(d3d11_texture.Get()), egl_attribs.data());

  if (!egl_image.get()) {
    LOG(ERROR) << "Failed to create an EGL image";
    api->glDeleteTexturesFn(1, &service_id);
    return nullptr;
  }

  if (!BindEGLImageToTexture(texture_target, egl_image.get())) {
    return nullptr;
  }

  auto texture = base::MakeRefCounted<gles2::TexturePassthrough>(
      service_id, texture_target);
  GLint texture_memory_size = 0;
  api->glGetTexParameterivFn(texture_target, GL_MEMORY_SIZE_ANGLE,
                             &texture_memory_size);
  texture->SetEstimatedSize(texture_memory_size);

  return base::MakeRefCounted<GLTextureHolder>(base::PassKey<D3DImageBacking>(),
                                               std::move(texture),
                                               std::move(egl_image));
}

// static
std::unique_ptr<D3DImageBacking> D3DImageBacking::CreateFromSwapChainBuffers(
    const Mailbox& mailbox,
    viz::SharedImageFormat format,
    const gfx::Size& size,
    const gfx::ColorSpace& color_space,
    GrSurfaceOrigin surface_origin,
    SkAlphaType alpha_type,
    gpu::SharedImageUsageSet usage,
    Microsoft::WRL::ComPtr<ID3D11Texture2D> back_buffer_texture,
    Microsoft::WRL::ComPtr<ID3D11Texture2D> front_buffer_texture,
    Microsoft::WRL::ComPtr<IDXGISwapChain3> swap_chain,
    const GLFormatCaps& gl_format_caps) {
  DCHECK(format.is_single_plane());
  auto backing = base::WrapUnique(new D3DImageBacking(
      mailbox,
      SharedImageInfo(format, size, color_space, surface_origin, alpha_type,
                      usage, "SwapChainBuffer"),
      std::move(back_buffer_texture),
      /*dxgi_shared_handle_state=*/nullptr, gl_format_caps, GL_TEXTURE_2D,
      /*array_slice=*/0u));
  backing->swap_chain_ = std::move(swap_chain);
  backing->swap_chain_front_buffer_texture_ = std::move(front_buffer_texture);
  return backing;
}

// static
std::unique_ptr<D3DImageBacking> D3DImageBacking::CreateFromD3D12Buffer(
    const Mailbox& mailbox,
    const gfx::Size& size,
    gpu::SharedImageUsageSet usage,
    std::string debug_label,
    Microsoft::WRL::ComPtr<ID3D12Resource> d3d12_buffer,
    Microsoft::WRL::ComPtr<ID3D12Heap> d3d12_heap,
    std::unique_ptr<void, VirtualAllocAddressDeleter> d3d12_heap_memory,
    bool is_thread_safe) {
  auto backing = base::WrapUnique(new D3DImageBacking(
      mailbox, size, usage, std::move(debug_label), std::move(d3d12_buffer),
      std::move(d3d12_heap), std::move(d3d12_heap_memory), is_thread_safe));
  return backing;
}

// static
std::unique_ptr<D3DImageBacking> D3DImageBacking::Create(
    const Mailbox& mailbox,
    const SharedImageInfo& si_info,
    Microsoft::WRL::ComPtr<ID3D11Texture2D> d3d11_texture,
    scoped_refptr<DXGISharedHandleState> dxgi_shared_handle_state,
    const GLFormatCaps& gl_format_caps,
    GLenum texture_target,
    size_t array_slice,
    bool use_update_subresource1,
    bool want_dcomp_texture,
    bool is_thread_safe,
    bool share_dxgi_handle_with_other_backings) {
  const bool has_webgpu_usage = si_info.usage.HasAny(
      SHARED_IMAGE_USAGE_WEBGPU_READ | SHARED_IMAGE_USAGE_WEBGPU_WRITE);
  // DXGI shared handle is required for WebGPU/Dawn/D3D12 interop.
  CHECK(!has_webgpu_usage || dxgi_shared_handle_state);
  auto backing = base::WrapUnique(new D3DImageBacking(
      mailbox, si_info, std::move(d3d11_texture),
      std::move(dxgi_shared_handle_state), gl_format_caps, texture_target,
      array_slice, use_update_subresource1, want_dcomp_texture, is_thread_safe,
      share_dxgi_handle_with_other_backings));
  return backing;
}

// static
std::unique_ptr<D3DImageBacking> D3DImageBacking::CreateFromD3D12Texture(
    const Mailbox& mailbox,
    const SharedImageInfo& si_info,
    Microsoft::WRL::ComPtr<ID3D12Resource> d3d12_resource,
    const GLFormatCaps& gl_format_caps,
    GLenum texture_target,
    size_t array_slice,
    bool is_thread_safe) {
  CHECK(d3d12_resource);
  auto backing = base::WrapUnique(new D3DImageBacking(
      mailbox, si_info, /*d3d11_texture=*/nullptr,
      /*dxgi_shared_handle_state=*/nullptr, gl_format_caps, texture_target,
      array_slice, /*use_update_subresource1=*/false,
      /*want_dcomp_texture=*/false, is_thread_safe,
      /*share_dxgi_handle_with_other_backings=*/false,
      std::move(d3d12_resource)));
  return backing;
}

D3DImageBacking::D3DImageBacking(
    const Mailbox& mailbox,
    const SharedImageInfo& si_info,
    Microsoft::WRL::ComPtr<ID3D11Texture2D> d3d11_texture,
    scoped_refptr<DXGISharedHandleState> dxgi_shared_handle_state,
    const GLFormatCaps& gl_format_caps,
    GLenum texture_target,
    size_t array_slice,
    bool use_update_subresource1,
    bool want_dcomp_texture,
    bool is_thread_safe,
    bool share_dxgi_handle_with_other_backings,
    Microsoft::WRL::ComPtr<ID3D12Resource> d3d12_resource)
    : ClearTrackingSharedImageBacking(
          mailbox,
          si_info,
          si_info.format.EstimatedSizeInBytes(si_info.size),
          is_thread_safe),
      d3d11_texture_(std::move(d3d11_texture)),
      dxgi_shared_handle_state_(std::move(dxgi_shared_handle_state)),
      gl_format_caps_(gl_format_caps),
      texture_target_(texture_target),
      array_slice_(array_slice),
      use_update_subresource1_(use_update_subresource1),
      share_dxgi_handle_with_other_backings_(
          dxgi_shared_handle_state_ && share_dxgi_handle_with_other_backings),
      want_dcomp_texture_(want_dcomp_texture),
      angle_d3d11_device_(gl::QueryD3D11DeviceObjectFromANGLE()),
      dawn_shared_texture_cache_(
          base::MakeRefCounted<DawnSharedTextureCache>()) {
  if (d3d11_texture_) {
    d3d11_texture_->GetDevice(&texture_d3d11_device_);
    d3d11_texture_->GetDesc(&d3d11_texture_desc_);
    texture_device_can_use_d3d12_ =
        CanUseD3D12(texture_d3d11_device_.Get(), d3d11_texture_desc_);
    if (texture_device_can_use_d3d12_) {
      Microsoft::WRL::ComPtr<ID3D11On12Device2> d3d11on12_device;
      CHECK_EQ(texture_d3d11_device_.As(&d3d11on12_device), S_OK);
      CHECK_EQ(d3d11on12_device->GetD3D12Device(
                   IID_PPV_ARGS(&texture_d3d12_device_)),
               S_OK);
    }
  }
  // If a D3D12 resource is provided, use it directly instead of going through
  // D3D11On12.
  if (d3d12_resource) {
    d3d12_resource_ = std::move(d3d12_resource);
    CHECK_EQ(d3d12_resource_->GetDevice(IID_PPV_ARGS(&texture_d3d12_device_)),
             S_OK);
    is_texture_unwrapped_for_d3d12_ = true;
    texture_device_can_use_d3d12_ = true;
  }
}

D3DImageBacking::D3DImageBacking(
    const Mailbox& mailbox,
    const gfx::Size& size,
    gpu::SharedImageUsageSet usage,
    std::string debug_label,
    Microsoft::WRL::ComPtr<ID3D12Resource> d3d12_buffer,
    Microsoft::WRL::ComPtr<ID3D12Heap> d3d12_heap,
    std::unique_ptr<void, VirtualAllocAddressDeleter> d3d12_heap_memory,
    bool is_thread_safe)
    : ClearTrackingSharedImageBacking(
          mailbox,
          SharedImageInfo(viz::SharedImageFormat(),
                          size,
                          gfx::ColorSpace(),
                          GrSurfaceOrigin::kTopLeft_GrSurfaceOrigin,
                          SkAlphaType::kUnknown_SkAlphaType,
                          usage,
                          std::move(debug_label)),
          size.width(),
          is_thread_safe),
      d3d12_heap_memory_(std::move(d3d12_heap_memory)),
      d3d12_heap_(std::move(d3d12_heap)),
      d3d12_buffer_(std::move(d3d12_buffer)),
      texture_target_(0),
      array_slice_(0),
      use_update_subresource1_(false),
      dawn_shared_texture_cache_(
          base::MakeRefCounted<DawnSharedTextureCache>()) {}

D3DImageBacking::~D3DImageBacking() {
  if (!have_context()) {
    for (auto& texture_holder : gl_texture_holders_) {
      if (texture_holder) {
        texture_holder->MarkContextLost();
      }
    }
  }
}

ID3D11Texture2D* D3DImageBacking::GetOrCreateStagingTexture() {
  if (!staging_texture_) {
    D3D11_TEXTURE2D_DESC staging_desc = {};
    staging_desc.Width = d3d11_texture_desc_.Width;
    staging_desc.Height = d3d11_texture_desc_.Height;
    staging_desc.Format = d3d11_texture_desc_.Format;
    staging_desc.MipLevels = 1;
    staging_desc.ArraySize = 1;
    staging_desc.SampleDesc.Count = 1;
    staging_desc.Usage = D3D11_USAGE_STAGING;
    staging_desc.CPUAccessFlags =
        D3D11_CPU_ACCESS_READ | D3D11_CPU_ACCESS_WRITE;

    CHECK(texture_d3d11_device_);
    HRESULT hr = texture_d3d11_device_->CreateTexture2D(&staging_desc, nullptr,
                                                        &staging_texture_);
    if (FAILED(hr)) {
      LOG(ERROR) << "Failed to create staging texture. hr=" << std::hex << hr;
      return nullptr;
    }

    constexpr char kStagingTextureLabel[] = "SharedImageD3D_StagingTexture";
    // Add debug label to the long lived texture.
    staging_texture_->SetPrivateData(WKPDID_D3DDebugObjectName,
                                     strlen(kStagingTextureLabel),
                                     kStagingTextureLabel);
  }
  return staging_texture_.Get();
}

SharedImageBackingType D3DImageBacking::GetType() const {
  return SharedImageBackingType::kD3D;
}

void D3DImageBacking::Update(gfx::GpuFenceHandle in_fence) {
  // Do nothing since D3DImageBackings are only ever backed by DXGI GMB handles,
  // which are synonymous with D3D textures, and no explicit update is needed.
}

bool D3DImageBacking::UploadFromMemory(const std::vector<SkPixmap>& pixmaps) {
  AutoLock auto_lock(this);
  DCHECK_EQ(pixmaps.size(), static_cast<size_t>(format().NumberOfPlanes()));

  // Flush any previously deferred Graphite commands before uploading to the
  // D3D11 texture to ensure correct ordering.
  FlushGraphiteCommandsIfNeeded();

  if (use_update_subresource1_ && CanUseUpdateSubresource(pixmaps)) {
    CHECK(texture_d3d11_device_);
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> device_context;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext1> device_context_1;
    texture_d3d11_device_->GetImmediateContext(&device_context);
    device_context.As(&device_context_1);

    device_context_1->UpdateSubresource1(
        d3d11_texture_.Get(), /*DstSubresource=*/0, /*pDstBox=*/nullptr,
        pixmaps[0].addr(), pixmaps[0].rowBytes(), /*SrcDepthPitch=*/0,
        D3D11_COPY_DISCARD);

    MarkClearedAfterUpload();
    return true;
  }

  ID3D11Texture2D* staging_texture = GetOrCreateStagingTexture();
  if (!staging_texture) {
    return false;
  }

  CHECK(texture_d3d11_device_);
  Microsoft::WRL::ComPtr<ID3D11DeviceContext> device_context;
  texture_d3d11_device_->GetImmediateContext(&device_context);

  D3D11_MAPPED_SUBRESOURCE mapped_resource = {};
  HRESULT hr = device_context->Map(staging_texture, 0, D3D11_MAP_WRITE, 0,
                                   &mapped_resource);
  if (FAILED(hr)) {
    LOG(ERROR) << "Failed to map texture for write. hr=" << std::hex << hr;
    return false;
  }

  // The mapped staging texture pData points to the first plane's data so an
  // offset is needed for subsequent planes.
  size_t dest_offset = 0;

  for (int plane = 0; plane < format().NumberOfPlanes(); ++plane) {
    auto& pixmap = pixmaps[plane];
    const uint8_t* source_memory = static_cast<const uint8_t*>(pixmap.addr());
    const size_t source_stride = pixmap.rowBytes();

    uint8_t* dest_memory =
        UNSAFE_TODO(static_cast<uint8_t*>(mapped_resource.pData) + dest_offset);
    const size_t dest_stride = mapped_resource.RowPitch;

    gfx::Size plane_size = format().GetPlaneSize(plane, size());
    CopyImagePlane(source_memory, source_stride, dest_memory, dest_stride,
                   pixmap.info().minRowBytes(), plane_size.height());

    dest_offset += mapped_resource.RowPitch * plane_size.height();
  }

  device_context->Unmap(staging_texture, 0);
  device_context->CopyResource(d3d11_texture_.Get(), staging_texture);

  MarkClearedAfterUpload();
  return true;
}

bool D3DImageBacking::CopyToStagingTexture() {
  TRACE_EVENT0("gpu", "D3DImageBacking::CopyToStagingTexture");
  // Flush any previously deferred Graphite commands to ensure the readback
  // doesn't contain stale data.
  FlushGraphiteCommandsIfNeeded();
  ID3D11Texture2D* staging_texture = GetOrCreateStagingTexture();
  if (!staging_texture) {
    return false;
  }
  Microsoft::WRL::ComPtr<ID3D11DeviceContext> device_context;
  texture_d3d11_device_->GetImmediateContext(&device_context);
  device_context->CopyResource(staging_texture, d3d11_texture_.Get());
  return true;
}

bool D3DImageBacking::ReadbackFromStagingTexture(
    const std::vector<SkPixmap>& pixmaps) {
  TRACE_EVENT0("gpu", "D3DImageBacking::ReadbackFromStagingTexture");
  Microsoft::WRL::ComPtr<ID3D11DeviceContext> device_context;
  texture_d3d11_device_->GetImmediateContext(&device_context);

  ID3D11Texture2D* staging_texture = GetOrCreateStagingTexture();

  D3D11_MAPPED_SUBRESOURCE mapped_resource = {};
  HRESULT hr = device_context->Map(staging_texture, 0, D3D11_MAP_READ, 0,
                                   &mapped_resource);
  if (FAILED(hr)) {
    LOG(ERROR) << "Failed to map texture for read. hr=" << std::hex << hr;
    return false;
  }

  // The mapped staging texture pData points to the first plane's data so an
  // offset is needed for subsequent planes.
  size_t source_offset = 0;

  for (int plane = 0; plane < format().NumberOfPlanes(); ++plane) {
    auto& pixmap = pixmaps[plane];
    uint8_t* dest_memory = static_cast<uint8_t*>(pixmap.writable_addr());
    const size_t dest_stride = pixmap.rowBytes();

    const uint8_t* source_memory = UNSAFE_TODO(
        static_cast<uint8_t*>(mapped_resource.pData) + source_offset);
    const size_t source_stride = mapped_resource.RowPitch;

    gfx::Size plane_size = format().GetPlaneSize(plane, size());
    CopyImagePlane(source_memory, source_stride, dest_memory, dest_stride,
                   pixmap.info().minRowBytes(), plane_size.height());

    source_offset += mapped_resource.RowPitch * plane_size.height();
  }

  device_context->Unmap(staging_texture, 0);
  return true;
}

bool D3DImageBacking::ReadbackToMemory(const std::vector<SkPixmap>& pixmaps) {
  TRACE_EVENT0("gpu", "D3DImageBacking::ReadbackToMemory");
  AutoLock auto_lock(this);
  return CopyToStagingTexture() && ReadbackFromStagingTexture(pixmaps);
}

void D3DImageBacking::ReadbackToMemoryAsync(
    const std::vector<SkPixmap>& pixmaps,
    base::OnceCallback<void(bool)> callback) {
  AutoLock auto_lock(this);
  TRACE_EVENT0("gpu", "D3DImageBacking::ReadbackToMemoryAsync");

  if (pending_copy_event_watcher_) {
    LOG(ERROR) << "Existing ReadbackToMemory operation pending";
    std::move(callback).Run(false);
    return;
  }

  if (!CopyToStagingTexture()) {
    std::move(callback).Run(false);
    return;
  }

  base::WaitableEvent copy_complete_event;
  Microsoft::WRL::ComPtr<IDXGIDevice2> dxgi_device;
  const HRESULT hr = texture_d3d11_device_.As(&dxgi_device);
  CHECK_EQ(hr, S_OK);
  dxgi_device->EnqueueSetEvent(copy_complete_event.handle());

  pending_copy_event_watcher_.emplace();
  CHECK(pending_copy_event_watcher_->StartWatching(
      &copy_complete_event,
      base::IgnoreArgs<base::WaitableEvent*>(base::BindOnce(
          &D3DImageBacking::OnCopyToStagingTextureDone,
          weak_ptr_factory_.GetWeakPtr(), pixmaps, std::move(callback))),
      base::SingleThreadTaskRunner::GetCurrentDefault()));
}

void D3DImageBacking::OnCopyToStagingTextureDone(
    const std::vector<SkPixmap>& pixmaps,
    base::OnceCallback<void(bool)> readback_cb) {
  AutoLock auto_lock(this);
  pending_copy_event_watcher_.reset();
  std::move(readback_cb).Run(ReadbackFromStagingTexture(pixmaps));
}

std::unique_ptr<DawnImageRepresentation> D3DImageBacking::ProduceDawn(
    SharedImageManager* manager,
    MemoryTypeTracker* tracker,
    const wgpu::Device& device,
    wgpu::BackendType backend_type,
    std::vector<wgpu::TextureFormat> view_formats,
    scoped_refptr<SharedContextState> context_state) {
  // Dawn can't import packed YUV textures yet, and a failed import loses the
  // Dawn device, and with it the Graphite context.
  // TODO(crbug.com/537818862): Import them through their aliased formats.
  if (format() == viz::SinglePlaneFormat::kY210) {
    LOG(ERROR) << "Dawn doesn't support " << format().ToString()
               << " shared images";
    return nullptr;
  }

#if BUILDFLAG(DAWN_ENABLE_BACKEND_OPENGLES)
  if (backend_type == wgpu::BackendType::OpenGLES) {
    std::unique_ptr<GLTextureImageRepresentationBase> gl_representation =
        ProduceGLTexturePassthrough(manager, tracker);
    auto* d3d_representation =
        static_cast<GLTexturePassthroughD3DImageRepresentation*>(
            gl_representation.get());
    void* egl_image = d3d_representation->GetEGLImage();
    if (!egl_image) {
      LOG(ERROR) << "EGL image is null.";
      return nullptr;
    }
    return std::make_unique<DawnEGLImageRepresentation>(
        std::move(gl_representation), egl_image, manager, this, tracker, device,
        std::move(view_formats));
  }
#endif

  if (backend_type != wgpu::BackendType::D3D11 &&
      backend_type != wgpu::BackendType::D3D12) {
    LOG(ERROR) << "Unsupported Dawn backend: "
               << static_cast<WGPUBackendType>(backend_type);
    return nullptr;
  }

  {
    AutoLock auto_lock(this);
    auto* dawn_context_provider = context_state->dawn_context_provider();
    const bool is_graphite_device =
        dawn_context_provider &&
        dawn_context_provider->GetDevice().Get() == device.Get();

    const bool is_same_device =
        IsSameDawnDevice(device, backend_type, is_graphite_device);
    Microsoft::WRL::ComPtr<ID3D12Resource> unwrapped_d3d12_resource;
    // TODO(crbug.com/481916492) Consider creating a D3D12 resource and
    // wrapping it when the D3D11 texture is required. That way only
    // UploadTo/FromMemory related operations will need D3D11On12.
    if (backend_type == wgpu::BackendType::D3D12 &&
        texture_device_can_use_d3d12_ && is_same_device) {
      // ProduceDawn can be called during D3D12 access. Ensure the texture is
      // unwrapped for D3D12.
      unwrapped_d3d12_resource = EnsureD3D12Resource();
    }

    // Persistently open the shared handle by caching it on this backing.
    auto shared_texture_memory = GetSharedTextureMemory(device);

    if (!shared_texture_memory) {
      if (unwrapped_d3d12_resource) {
        shared_texture_memory =
            CreateDawnSharedTextureMemory(device, unwrapped_d3d12_resource);
        d3d12_shared_texture_memory_is_current_ = true;
      } else if (backend_type == wgpu::BackendType::D3D11 && is_same_device) {
        shared_texture_memory =
            CreateDawnSharedTextureMemory(device, d3d11_texture_);
      } else {
        CHECK(dxgi_shared_handle_state_);
        const HANDLE shared_handle =
            dxgi_shared_handle_state_->GetSharedHandle();
        CHECK(base::win::HandleTraits::IsHandleValid(shared_handle));
        shared_texture_memory = CreateDawnSharedTextureMemory(
            device, dxgi_shared_handle_state_->has_keyed_mutex(),
            shared_handle);
      }

      if (!shared_texture_memory) {
        LOG(ERROR) << "Failed to create shared_texture_memory.";
        return nullptr;
      }

      if (dxgi_shared_handle_state_) {
        dxgi_shared_handle_state_->MaybeCacheSharedTextureMemory(
            device, shared_texture_memory);
      }

      // If this is graphite device, open Dawn's persistent access initially so
      // that we can defer submits. The persistent access will be disabled once
      // a different device accesses this backing.
      //
      // Persistent access is currently ony enabled if:
      // - Graphite dawn's backend is D3D11.
      // - Multhreaded access is disabled. TODO(40239870): Make it work with
      // multithreaded accesses. Typically used by DrDC or video decoding on
      // another thread.
      // - The shared handle must be exclusively owned by this backing.
      // TODO(403773961): We currently disable persistent access if the dxgi
      // handle could be shared with other backings. This is because the
      // persistent access managed by this backing would mess up the other
      // backings' access. It's possible to move the persistent access to be
      // managed by DXGISharedHandleState. However, to make it simple for now,
      // just disable the persistent access in this case.
      const bool already_accessed_by_other_device =
          signaled_fence_map_[D3DAccessObject{texture_d3d11_device_}] !=
          nullptr;
      if (is_graphite_device && context_state->IsGraphiteDawnD3D11() &&
          !is_thread_safe() && !share_dxgi_handle_with_other_backings_ &&
          !already_accessed_by_other_device) {
        CHECK(d3d11_texture_);
        InitPersistentGraphiteDawnAccess(context_state, device,
                                         shared_texture_memory, view_formats);
      }
    }

    if (is_graphite_device) {
      // Cache SharedTextureMemory only for Graphite device.
      // TODO(crbug.com/345674550): Cache the textures for WebGPU device.
      DCHECK(shared_texture_memory);
      auto cached_shared_texture_memory =
          dawn_shared_texture_cache_->GetSharedTextureMemory(device);
      if (!cached_shared_texture_memory) {
        // GetSharedTextureMemory() might return non-null while nothing is
        // cached inside dawn_shared_texture_cache_. This can happen if a 2nd
        // backing is created from an existing DXGISharedHandleState. The STM is
        // stored inside DXGISharedHandleState but not in the 2nd backing's
        // dawn_shared_texture_cache_ yet. In this case, we also need to cache
        // the STM in dawn_shared_texture_cache_ to allow wgpu::Texture to be
        // cached. Otherwise the wgpu::Texture would have been destroyed in
        // EndAccessDawn.
        dawn_shared_texture_cache_->MaybeCacheSharedTextureMemory(
            device, shared_texture_memory);
      } else {
        CHECK_EQ(cached_shared_texture_memory.Get(),
                 shared_texture_memory.Get());
      }
    }
  }  // AutoLock scope

  return std::make_unique<DawnD3DImageRepresentation>(
      manager, this, tracker, device, backend_type, view_formats);
}

void D3DImageBacking::InitPersistentGraphiteDawnAccess(
    scoped_refptr<SharedContextState> context_state,
    const wgpu::Device device,
    const wgpu::SharedTextureMemory& shared_texture_memory,
    const std::vector<wgpu::TextureFormat>& view_formats) {
  persistent_graphite_dawn_access_.reset();

#if DCHECK_IS_ON()
  // This is only supported if graphite and ANGLE shares the same D3D11 device.
  auto dawn_d3d11_device = dawn::native::d3d11::GetD3D11Device(device.Get());
  auto angle_d3d11_device = gl::QueryD3D11DeviceObjectFromANGLE();
  DCHECK(dawn_d3d11_device == angle_d3d11_device);
#endif

  // Query all supported usage of the texture memory.
  wgpu::SharedTextureMemoryProperties props;
  CHECK(shared_texture_memory.GetProperties(&props) == wgpu::Status::Success);

  // Make sure we cache the shared texture memory so that the texture will be
  // properly cleaned up when the cache is destroyed.
  dawn_shared_texture_cache_->MaybeCacheSharedTextureMemory(
      device, shared_texture_memory);

  // Create a single texture that has all supported usages.
  wgpu::Texture texture = GetOrCreateDawnTexture(
      device, shared_texture_memory, /*wgpu_usage=*/props.usage,
      /*wgpu_internal_usage=*/wgpu::TextureUsage::None, view_formats);
  if (!texture) {
    return;
  }

  persistent_graphite_dawn_access_ =
      base::MakeRefCounted<PersistentGraphiteDawnAccess>(
          std::move(context_state), std::move(device), std::move(texture),
          std::move(shared_texture_memory), format().is_multi_plane());

  // Multiplanar textures cannot have Dawn access begun until they are
  // initialized. If this backing is not yet cleared (e.g. lazily allocated in
  // CompoundImageBacking before UploadFromMemory runs), defer BeginAccess until
  // NotifyGraphiteAboutInitializedStatus() or BeginAccessDawn().
  const bool is_cleared = ClearedRectInternal() == gfx::Rect(size());
  if ((!format().is_multi_plane() || is_cleared) &&
      !persistent_graphite_dawn_access_->BeginAccess(is_cleared)) {
    persistent_graphite_dawn_access_.reset();
  }
}

Microsoft::WRL::ComPtr<ID3D12Resource> D3DImageBacking::EnsureD3D12Resource() {
  if (is_texture_unwrapped_for_d3d12_) {
    return d3d12_resource_;
  }
  auto d3d12_resource = PrepareD3D11on12TextureForD3D12(
      d3d11_texture_.Get(), GetOrCreateCommandQueueFor11On12());
  is_texture_unwrapped_for_d3d12_ = true;
  // We want to avoid churning DCompTextures as much as possible. However,
  // `d3d12_resource` may not equal `d3d12_resource_` in the case where
  // D3D11on12 has decided to allocate a new object for the resource.
  // Example: Developer calls UpdateSubresource to modify a resource that is
  // currently being read or written to by the GPU.
  if (d3d12_resource != d3d12_resource_) {
    dcomp_texture_.Reset();
    d3d12_resource_ = std::move(d3d12_resource);
    d3d12_shared_texture_memory_is_current_ = false;
  }
  return d3d12_resource_;
}

wgpu::Texture D3DImageBacking::GetOrCreateDawnTexture(
    const wgpu::Device device,
    const wgpu::SharedTextureMemory& shared_texture_memory,
    wgpu::TextureUsage wgpu_usage,
    wgpu::TextureUsage wgpu_internal_usage,
    const std::vector<wgpu::TextureFormat>& view_formats) {
  wgpu::Texture texture = dawn_shared_texture_cache_->GetCachedWGPUTexture(
      device, wgpu_usage, wgpu_internal_usage, view_formats);
  if (!texture) {
    texture = CreateDawnSharedTexture(shared_texture_memory, wgpu_usage,
                                      wgpu_internal_usage, view_formats);
    if (!texture) {
      LOG(ERROR) << "Failed to create WGPUTexture";
      return nullptr;
    }

    std::string label = base::StrCat({GetName(), "_", debug_label()});
    texture.SetLabel(label.c_str());

    dawn_shared_texture_cache_->MaybeCacheWGPUTexture(
        device, texture, wgpu_usage, wgpu_internal_usage, view_formats);
  }

  return texture;
}

void D3DImageBacking::UpdateExternalFence(
    scoped_refptr<gfx::D3DSharedFence> external_fence) {
  // TODO(crbug.com/40192861): Handle cases that write_fences_ is not empty.
  AutoLock auto_lock(this);
  write_fences_.insert(std::move(external_fence));
}

std::unique_ptr<VideoImageRepresentation> D3DImageBacking::ProduceVideo(
    SharedImageManager* manager,
    MemoryTypeTracker* tracker,
    VideoDevice video_device) {
  D3D11TextureAndArrayIndex src_texture(d3d11_texture_, array_slice_);
  // TODO(crbug.com/543924637) Find a way for D3D11 video_device to access a
  // backing created with a D3D12 resource. E.g VP9 hardware encoding can't be
  // done on D3D12.
  if (std::holds_alternative<Microsoft::WRL::ComPtr<ID3D12CommandQueue>>(
          video_device)) {
    return std::make_unique<D3DVideoImageRepresentation>(
        manager, this, tracker, std::move(video_device),
        std::move(src_texture));
  }

  auto d3d11_device =
      std::get<Microsoft::WRL::ComPtr<ID3D11Device>>(video_device);
  if (d3d11_device != texture_d3d11_device_) {
    // Create a copy since this is much more efficient than forcing readback.
    return D3D11VideoImageCopyRepresentation::CreateFromD3D(
        manager, this, tracker, d3d11_device.Get(), src_texture, debug_label(),
        texture_d3d11_device_.Get());
  }

  return std::make_unique<D3DVideoImageRepresentation>(
      manager, this, tracker, std::move(video_device), std::move(src_texture));
}

std::optional<std::vector<scoped_refptr<gfx::D3DSharedFence>>>
D3DImageBacking::GetPendingWaitFences(const D3DAccessObject& access_object,
                                      const wgpu::Device& wait_dawn_device,
                                      bool write_access) {
  // We don't need to use fences for single device scenarios (no shared handle),
  // or if we're using a keyed mutex instead. The existence of |dcomp_texture_|
  // (i.e. scanout cases) means we always need to check for the presence of the
  // availability fence.
  if (!use_cross_device_fence_synchronization() && !dcomp_texture_) {
    return std::vector<scoped_refptr<gfx::D3DSharedFence>>{};
  }

  // Lazily create and signal a fence on the texture's original device if
  // not present and we're using the backing on another device.
  // TODO(crbug.com/543937339): Convert texture_d3d11_device_ to a
  // D3DAccessObject so that this block works for backings with D3D12 command
  // queues as well.
  if (texture_d3d11_device_ && !IsSameAccessObject(access_object)) {
    const D3DAccessObject texture_object{texture_d3d11_device_};
    auto it = signaled_fence_map_.find(texture_object);
    scoped_refptr<gfx::D3DSharedFence> texture_device_fence =
        it != signaled_fence_map_.end() ? it->second : nullptr;

    if (!texture_device_fence) {
      texture_device_fence = CreateFence(texture_object);
      if (!texture_device_fence) {
        LOG(ERROR) << "Failed to retrieve D3D11 signal fence";
        return std::nullopt;
      }
      // Make `texture_object` wait for |write_fences_| since we'll replace it
      // below.
      for (auto& fence : write_fences_) {
        if (!WaitFence(texture_object, fence.get())) {
          LOG(ERROR) << "Failed to wait for write fence";
          return std::nullopt;
        }
      }
      if (!SignalFence(texture_object, texture_device_fence.get())) {
        LOG(ERROR) << "Failed to signal D3D11 signal fence";
        return std::nullopt;
      }
      // Store it in |write_fences_| so it's waited on for all subsequent
      // access.
      write_fences_.clear();
      write_fences_.insert(texture_device_fence);

      // Insert in the map only when everything succeeds.
      signaled_fence_map_.insert_or_assign(texture_object,
                                           std::move(texture_device_fence));
    }
  }

  // TODO(crbug.com/335003893): Investigate how to avoid passing any fences back
  // to Dawn that were previously signaled by Dawn. Currently there's no way to
  // determine which of the fences that Dawn returns to us in EndAccess fit this
  // criteria.
  std::vector<scoped_refptr<gfx::D3DSharedFence>> wait_fences;
  // Always wait for previous write for both read-only or read-write access.
  // Skip the wait if it's for the fence last signaled by the Dawn device, or
  // for D3D11 if the fence was issued for the same device since D3D11 has a
  // single immediate context for issuing commands.
  for (auto& fence : write_fences_) {
    wait_fences.push_back(fence);
  }
  // Also wait for all previous reads for read-write access.
  if (write_access) {
    for (const auto& read_fence : read_fences_) {
      wait_fences.push_back(read_fence);
    }
    // The presence of a DComp texture fence is considered an outstanding read
    // that must be waited on.
    if (dcomp_texture_available_fence_) {
      wait_fences.push_back(std::move(dcomp_texture_available_fence_));
    }
  }
  return wait_fences;
}

int D3DImageBacking::TrackBeginAccessToWGPUTexture(wgpu::Texture texture) {
  return wgpu_texture_ongoing_accesses_[texture.Get()]++;
}

int D3DImageBacking::TrackEndAccessToWGPUTexture(wgpu::Texture texture) {
  if (!wgpu_texture_ongoing_accesses_.contains(texture.Get())) {
    return 0;
  }

  int num_outstanding_accesses =
      --wgpu_texture_ongoing_accesses_[texture.Get()];
  CHECK_GE(num_outstanding_accesses, 0);

  if (num_outstanding_accesses == 0) {
    wgpu_texture_ongoing_accesses_.erase(texture.Get());
  }

  return num_outstanding_accesses;
}

wgpu::Texture D3DImageBacking::BeginAccessDawn(
    const wgpu::Device& device,
    wgpu::BackendType backend_type,
    wgpu::TextureUsage wgpu_usage,
    wgpu::TextureUsage wgpu_internal_usage,
    std::vector<wgpu::TextureFormat> view_formats) {
  AutoLock auto_lock(this);

  const auto kWriteUsage = wgpu::TextureUsage::CopyDst |
                           wgpu::TextureUsage::StorageBinding |
                           wgpu::TextureUsage::RenderAttachment;
  bool write_access = wgpu_usage & kWriteUsage;
  if (wgpu_internal_usage & kWriteUsage) {
    write_access = true;
  }

  if (!ValidateBeginAccess(write_access)) {
    return nullptr;
  }

  // If this is graphite access, we skip Dawn's BeginAccess here if the access
  // is already open.
  if (persistent_graphite_dawn_access_) {
    if (persistent_graphite_dawn_access_->IsGraphiteDevice(device)) {
      if (!persistent_graphite_dawn_access_->access_begun() &&
          !persistent_graphite_dawn_access_->BeginAccess(
              /*is_cleared=*/ClearedRectInternal() == gfx::Rect(size()))) {
        persistent_graphite_dawn_access_.reset();
        return nullptr;
      }
      if (dcomp_texture_ && write_access) {
        // For dcomp, we only need to wait for dcomp read fence before we write.
        // We don't need to signal any fence after that so it's still safe to
        // use persistent dawn's access.
        if (!persistent_graphite_dawn_access_->WaitForDCompBeforeWrite(
                std::move(dcomp_texture_available_fence_))) {
          persistent_graphite_dawn_access_.reset();
          return nullptr;
        }
      }
      BeginAccessCommon(write_access);
      return persistent_graphite_dawn_access_->texture();
    }

    // A different device tries to access this backing, flush graphite commands
    // and disable persistent access.
    InvalidatePersistentGraphiteDawnAccess();
  }

  // The presence of d3d12_resource_ with D3D12 backend implies ProduceDawn
  // already took the graphite D3D11on12 path.
  const bool is_graphite_device =
      backend_type == wgpu::BackendType::D3D12 && d3d12_resource_;
  Microsoft::WRL::ComPtr<ID3D11Device> dawn_d3d11_device =
      GetDawnD3D11Device(device, backend_type, is_graphite_device);
  const bool is_same_device =
      IsSameDawnDevice(device, backend_type, is_graphite_device);

  // Dawn access is allowed without shared handle for single device scenarios.
  const bool can_import_d3d12_resource =
      backend_type == wgpu::BackendType::D3D12 &&
      texture_device_can_use_d3d12_ && is_same_device;
  CHECK(dxgi_shared_handle_state_ || is_same_device);

  if (can_import_d3d12_resource) {
    auto unwrapped_d3d12_resource = EnsureD3D12Resource();
    // If the resource changed, invalidate and recreate shared texture
    // memory for the new resource.
    if (!d3d12_shared_texture_memory_is_current_) {
      dawn_shared_texture_cache_->EraseDawnSharedTextureCache(device);
      auto shared_texture_memory =
          CreateDawnSharedTextureMemory(device, unwrapped_d3d12_resource);
      dawn_shared_texture_cache_->MaybeCacheSharedTextureMemory(
          device, shared_texture_memory);
      d3d12_shared_texture_memory_is_current_ = true;
    }
  }

  auto shared_texture_memory = GetSharedTextureMemory(device);
  CHECK(shared_texture_memory);

  // Defer clearing fences until later to handle Dawn failure to import texture.
  auto wait_fences = GetPendingWaitFences(D3DAccessObject{dawn_d3d11_device},
                                          device, write_access);
  if (!wait_fences) {
    LOG(ERROR) << "Failed to get pending wait fences";
    return nullptr;
  }
  std::vector<wgpu::SharedFence> shared_fences;
  std::vector<uint64_t> signaled_values;
  for (auto& wait_fence : *wait_fences) {
    // TODO(crbug.com/335003893): Look into caching the wgpu::SharedFence object
    // in gfx::D3DSharedFence.
    shared_fences.push_back(CreateDawnSharedFence(device, wait_fence));
    signaled_values.push_back(wait_fence->GetFenceValue());
  }
  wgpu::SharedTextureMemoryD3DSwapchainBeginState swapchain_begin_state = {};
  swapchain_begin_state.isSwapchain =
      usage().Has(SHARED_IMAGE_USAGE_WEBGPU_SWAP_CHAIN_TEXTURE);

  wgpu::SharedTextureMemoryD3D11BeginState d3d11_begin_state = {};
  d3d11_begin_state.requiresEndAccessFence =
      use_cross_device_fence_synchronization();
  swapchain_begin_state.nextInChain = &d3d11_begin_state;

  wgpu::SharedTextureMemoryBeginAccessDescriptor desc = {};
  const bool is_clear = ClearedRectInternal() == gfx::Rect(size());
  desc.initialized = is_clear;
  // TODO(crbug.com/335003893): Figure out a clear way to express what's allowed
  // and what's not to the client.
  desc.concurrentRead = !write_access && is_clear;
  desc.fenceCount = shared_fences.size();
  desc.fences = shared_fences.data();
  desc.signaledValueCount = signaled_values.size();
  desc.signaledValues = signaled_values.data();
  desc.nextInChain = &swapchain_begin_state;

  wgpu::Texture texture =
      GetOrCreateDawnTexture(device, shared_texture_memory, wgpu_usage,
                             wgpu_internal_usage, view_formats);
  if (!texture) {
    return nullptr;
  }

  // If there is already an ongoing Dawn access for this texture, then the
  // necessary work for starting the access (i.e., waiting on fences and
  // informing SharedTextureMemory) already happened as part of the initial
  // BeginAccess().
  // NOTE: SharedTextureMemory does not allow a BeginAccess() call on a texture
  // that already has an ongoing access (at the internal wgpu::Texture
  // level), so short-circuiting out here is not simply an optimization but
  // is actually necessary.
  int num_accesses_already_present = TrackBeginAccessToWGPUTexture(texture);
  if (num_accesses_already_present > 0) {
    return texture;
  }

  if (shared_texture_memory.BeginAccess(texture, &desc) !=
      wgpu::Status::Success) {
    LOG(ERROR) << "SharedTextureMemory::BeginAccess() failed.";
    dawn_shared_texture_cache_->RemoveWGPUTextureFromCache(device, texture);
    TrackEndAccessToWGPUTexture(texture);
    return nullptr;
  }

  // Clear fences and update state iff Dawn BeginAccess succeeds.
  BeginAccessCommon(write_access);

  return texture;
}

void D3DImageBacking::EndAccessDawn(const wgpu::Device& device,
                                    wgpu::Texture texture) {
  DCHECK(texture);
  AutoLock auto_lock(this);

  // If this is graphite access, and the access is already open, skip EndAccess
  // to keep it alive indefinitely.
  if (persistent_graphite_dawn_access_ &&
      persistent_graphite_dawn_access_->IsGraphiteDevice(device)) {
    DCHECK_EQ(persistent_graphite_dawn_access_->texture().Get(), texture.Get());
    if (dawn::native::IsTextureSubresourceInitialized(texture.Get(), 0, 1, 0,
                                                      1)) {
      SetClearedInternal();
    }
    persistent_graphite_dawn_access_->SetNeedFlushCommands(true);

    CheckForDawnDeviceLoss(
        device, persistent_graphite_dawn_access_->shared_texture_memory());
    EndAccessCommon(/*signaled_fences=*/{});

    return;
  }

  // Always balance TrackBeginAccessToWGPUTexture(), including when the shared
  // texture memory was already evicted after device loss (below). Otherwise a
  // stale WGPUTexture key stays in |wgpu_texture_ongoing_accesses_| and a later
  // texture allocated at the same address skips BeginAccessCommon().
  int num_outstanding_accesses = TrackEndAccessToWGPUTexture(texture);

  auto shared_texture_memory = GetSharedTextureMemory(device);
  // Shared texture memory is removed from cache on first EndAccess after device
  // is lost. It's ok to skip synchronization because it should've already been
  // synchronized before the entry was removed from the cache.
  if (!shared_texture_memory) {
    EndAccessCommon(/*signaled_fences=*/{});
    return;
  }

  // If there is still an ongoing Dawn access on this texture,
  // short-circuit out of doing any other work. In particular, do not consume
  // fences or end the access at the level of SharedTextureMemory. That work
  // will happen when the last ongoing Dawn access finishes.
  if (num_outstanding_accesses > 0) {
    return;
  }

  // EndAccess returns a null fence handle if the device was lost, but that's
  // OK since we check for it explicitly below.
  wgpu::SharedTextureMemoryEndAccessState end_state = {};
  const bool success = shared_texture_memory.EndAccess(
                           texture.Get(), &end_state) == wgpu::Status::Success;
  if (!success) {
    LOG(ERROR) << "SharedTextureMemory::EndAccess() failed.";
  }
  CHECK(end_state.fenceCount == end_state.signaledValueCount);

  if (end_state.initialized) {
    SetClearedInternal();
  }
  // If Dawn failed to end the access it exports no fence for the commands
  // submitted and reports the texture as uninitialized. In that case, don't
  // leave the image marked cleared with no write fence, or the next reader on
  // another device would read it unsynchronized.
  if (in_write_access_ && (!success || !end_state.initialized)) {
    SetClearedRectInternal(gfx::Rect());
  }

  D3DSharedFenceSet signaled_fences;
  if (use_cross_device_fence_synchronization()) {
    auto& cached_fences = dawn_signaled_fences_map_[device.Get()];
    for (size_t i = 0; i < end_state.fenceCount; ++i) {
      auto& signaled_value = UNSAFE_TODO(end_state.signaledValues[i]);
      auto& fence = UNSAFE_TODO(end_state.fences[i]);
      wgpu::SharedFenceDXGISharedHandleExportInfo shared_handle_info;
      wgpu::SharedFenceExportInfo export_info;
      export_info.nextInChain = &shared_handle_info;
      fence.ExportInfo(&export_info);
      DCHECK_EQ(export_info.type, wgpu::SharedFenceType::DXGISharedHandle);

      // Try to find and reuse the last signaled fence if it's the same fence.
      scoped_refptr<gfx::D3DSharedFence> signaled_fence;
      for (auto& cached_fence : cached_fences) {
        if (cached_fence->IsSameFenceAsHandle(shared_handle_info.handle)) {
          signaled_fence = cached_fence;
          break;
        }
      }
      if (!signaled_fence) {
        signaled_fence = gfx::D3DSharedFence::CreateFromUnownedHandle(
            shared_handle_info.handle);
      }
      if (signaled_fence) {
        signaled_fence->Update(signaled_value);
        signaled_fences.insert(signaled_fence);
      } else {
        LOG(ERROR) << "Failed to import D3D fence from Dawn on EndAccess";
      }
    }
    // Cache the fences.
    cached_fences = signaled_fences;
  }

  CheckForDawnDeviceLoss(device, shared_texture_memory);

  dawn_shared_texture_cache_->DestroyWGPUTextureIfNotCached(device, texture);

  EndAccessCommon(signaled_fences);
}

std::vector<scoped_refptr<SkiaImageRepresentation::GraphiteTextureHolder>>
D3DImageBacking::CreateGraphiteTextureHolders(
    wgpu::Device device,
    wgpu::Texture texture,
    std::vector<skgpu::graphite::BackendTexture> backend_textures) {
  AutoLock auto_lock(this);
  // Make sure that the texture is cached inside the dawn_shared_texture_cache_
  DCHECK(texture);
  DCHECK(dawn_shared_texture_cache_
             ->GetCachedWGPUTexture(device, texture.GetUsage(),
                                    /*internal_usage=*/wgpu::TextureUsage::None,
                                    /*view_formats=*/{})
             .Get() == texture.Get());

  std::vector<scoped_refptr<SkiaImageRepresentation::GraphiteTextureHolder>>
      graphite_holders;
  graphite_holders.reserve(backend_textures.size());

  for (auto& backend_texture : backend_textures) {
    graphite_holders.emplace_back(base::MakeRefCounted<GraphiteTextureHolder>(
        dawn_shared_texture_cache_, persistent_graphite_dawn_access_,
        std::move(backend_texture)));
  }

  return graphite_holders;
}

void D3DImageBacking::CheckForDawnDeviceLoss(
    const wgpu::Device& device,
    const wgpu::SharedTextureMemory& shared_texture_memory) {
  if (!shared_texture_memory) {
    return;
  }

  // Erase from cache if shared texture memory is invalid i.e. device was lost.
  if (shared_texture_memory.IsDeviceLost()) {
    dawn_shared_texture_cache_->EraseDataIfDeviceLost();
    dawn_signaled_fences_map_.erase(device.Get());
    if (dxgi_shared_handle_state_) {
      dxgi_shared_handle_state_->EraseDawnSharedTextureMemory(device);
    }

    if (persistent_graphite_dawn_access_ &&
        persistent_graphite_dawn_access_->IsGraphiteDevice(device)) {
      persistent_graphite_dawn_access_.reset();
    }
  }
}

void D3DImageBacking::MarkClearedAfterUpload() {
  SetClearedRectInternal(gfx::Rect(size()));
  // Notifying Graphite ends and restarts Dawn's persistent access. Skip that
  // round trip if Dawn already considers the texture initialized. This queries
  // Dawn directly rather than ClearedRectInternal(), which may have been
  // updated via SetClearedRect() without notifying Dawn.
  if (persistent_graphite_dawn_access_ &&
      persistent_graphite_dawn_access_->access_begun() &&
      dawn::native::IsTextureSubresourceInitialized(
          persistent_graphite_dawn_access_->texture().Get(), 0, 1, 0, 1)) {
    return;
  }
  NotifyGraphiteAboutInitializedStatus();
}

void D3DImageBacking::NotifyGraphiteAboutInitializedStatus() {
  // Since we keep Dawn's access open indefinitely for Graphite, we need to
  // notify Dawn that the texture's content is already initialized externally or
  // not (e.g by WebGL).
  if (!persistent_graphite_dawn_access_) {
    return;
  }

  if (!persistent_graphite_dawn_access_->SetCleared(
          /*is_cleared=*/ClearedRectInternal() == gfx::Rect(size()))) {
    persistent_graphite_dawn_access_.reset();
  }
}

bool D3DImageBacking::IsSameDawnDevice(const wgpu::Device& device,
                                       wgpu::BackendType backend_type,
                                       bool is_graphite_device) const {
  if (d3d11_texture_) {
    return texture_d3d11_device_ ==
           GetDawnD3D11Device(device, backend_type, is_graphite_device);
  }
  if (backend_type != wgpu::BackendType::D3D12) {
    return false;
  }
  CHECK(texture_d3d12_device_);
  return texture_d3d12_device_ ==
         dawn::native::d3d12::GetD3D12Device(device.Get());
}

wgpu::SharedTextureMemory D3DImageBacking::GetSharedTextureMemory(
    const wgpu::Device& device) {
  if (dxgi_shared_handle_state_) {
    return dxgi_shared_handle_state_->GetSharedTextureMemory(device);
  }
  return dawn_shared_texture_cache_->GetSharedTextureMemory(device);
}

bool D3DImageBacking::IsSameAccessObject(
    const D3DAccessObject& access_device) const {
  return std::visit(
      absl::Overload{
          [&](const Microsoft::WRL::ComPtr<ID3D11Device>& device) {
            return device == texture_d3d11_device_;
          },
          [&](const Microsoft::WRL::ComPtr<ID3D12CommandQueue>& queue) {
            CHECK(texture_d3d12_device_);
            Microsoft::WRL::ComPtr<ID3D12Device> queue_device;
            CHECK_EQ(queue->GetDevice(IID_PPV_ARGS(&queue_device)), S_OK);
            return queue_device == texture_d3d12_device_;
          }},
      access_device);
}

bool D3DImageBacking::BeginAccessD3D(const D3DAccessObject& access_device,
                                     bool write_access,
                                     bool is_overlay_access) {
  AutoLock auto_lock(this);
  const auto* d3d11_device =
      std::get_if<Microsoft::WRL::ComPtr<ID3D11Device>>(&access_device);
  // If persistent Graphite Dawn access is held for a different device than the
  // one now accessing the backing, disable it so that it flushes pending
  // Graphite work and ends the access. Keeping access open for a different
  // device could lead to the reading of stale data and leave the backing in an
  // unsafe state.
  if (persistent_graphite_dawn_access_ &&
      !(d3d11_device && persistent_graphite_dawn_access_->IsGraphiteD3D11Device(
                            *d3d11_device))) {
    InvalidatePersistentGraphiteDawnAccess();
  } else {
    FlushGraphiteCommandsIfNeeded();
  }

  if (!ValidateBeginAccess(write_access)) {
    return false;
  }

  Microsoft::WRL::ComPtr<ID3D12Resource> unwrapped_d3d12_resource;
  const bool access_as_d3d12 = std::visit(
      absl::Overload{
          [&](const Microsoft::WRL::ComPtr<ID3D11Device>& device) {
            return CanUseD3D12(device.Get(), d3d11_texture_desc_);
          },
          [](const Microsoft::WRL::ComPtr<ID3D12CommandQueue>& /*queue*/) {
            return true;
          }},
      access_device);
  if (access_as_d3d12) {
    // Unwrap the D3D11 texture via D3D11On12, or return the native D3D12
    // resource.
    unwrapped_d3d12_resource = EnsureD3D12Resource();
  } else if (is_texture_unwrapped_for_d3d12_ && d3d11_texture_) {
    // Return the texture to the 11On12 translation layer for D3D11 access. Do
    // not release the D3D12 resource here since it may back Dawn's shared
    // texture memory or a DComp texture.
    PrepareD3D11on12TextureForD3D11(d3d11_texture_.Get());
    is_texture_unwrapped_for_d3d12_ = false;
  }

  // Defer clearing fences until later to handle failure to synchronize.
  auto wait_fences = GetPendingWaitFences(
      access_device, /*dawn_device=*/nullptr, write_access);
  if (!wait_fences) {
    LOG(ERROR) << "Failed to get pending wait fences";
    return false;
  }
  for (auto& wait_fence : *wait_fences) {
    if (!WaitFence(access_device, wait_fence.get())) {
      LOG(ERROR) << "Failed to wait for fence";
      return false;
    }
  }

  // No keyed mutex synchronization in D3D12.
  if (!access_as_d3d12) {
    CHECK(d3d11_device);
    // D3D11 access is allowed without shared handle for single device
    // scenarios, or via `angle_d3d11_texture_from_d3d12_` for GL on D3D12
    // textures.
    // TODO(crbug.com/542565485): Consider using dxgi_shared_handle_state_ to
    // share texture between D3D12 and ANGLE if needed
    CHECK(dxgi_shared_handle_state_ || angle_d3d11_texture_from_d3d12_ ||
          IsSameAccessObject(access_device));
    if (dxgi_shared_handle_state_) {
      // Trace event for backings with DXGI shared handles (e.g. camera capture
      // textures). Used by the MediaFoundationD3D11VideoCapture trace test.
      TRACE_EVENT0("gpu",
                   "D3DImageBacking::BeginAccessD3D11::DXGISharedHandle");
      if (!dxgi_shared_handle_state_->AcquireKeyedMutex(*d3d11_device)) {
        LOG(ERROR) << "Failed to synchronize using keyed mutex";
        return false;
      }
    }
  }

  if (want_dcomp_texture_ && !dcomp_texture_) {
    IUnknown* dcomp_source =
        access_as_d3d12 ? static_cast<IUnknown*>(unwrapped_d3d12_resource.Get())
                        : static_cast<IUnknown*>(d3d11_texture_.Get());
    dcomp_texture_ =
        CreateDCompTexture(dcomp_source, alpha_type(), color_space());
  }

  if (is_overlay_access && dcomp_texture_) {
    CHECK(!write_access);
    BeginDCompTextureAccess();
  }

  // Clear fences and update state iff BeginAccess succeeds.
  BeginAccessCommon(write_access);

  return true;
}

void D3DImageBacking::EndAccessD3D(
    const D3DAccessObject& access_device,
    bool is_overlay_access,
    scoped_refptr<gfx::D3DSharedFence> external_fence) {
  const bool is_texture_device = IsSameAccessObject(access_device);
  // If shared handle is not present, we can only access on the same device.
  AutoLock auto_lock(this);
  CHECK(dxgi_shared_handle_state_ || angle_d3d11_texture_from_d3d12_ ||
        is_texture_device);

  // For native D3D12 textures, a D3D12 queue on the owning device is treated
  // as `is_texture_device`, so the backing does not signal its own fence here,
  // and `GetPendingWaitFences()` cannot lazily signal one without
  // `texture_d3d11_device_` (crbug.com/543937339). Require an external fence so
  // subsequent readers do not skip waiting.
  if (in_write_access_ && is_d3d12_texture() &&
      std::holds_alternative<Microsoft::WRL::ComPtr<ID3D12CommandQueue>>(
          access_device)) {
    CHECK(external_fence);
  }

  // Do not create a fence for the texture's original device if we're only using
  // the texture on one device or using a keyed mutex. The fence is lazily
  // created on the first access from another device in GetPendingWaitFences().
  D3DSharedFenceSet signaled_fence;
  if (external_fence) {
    // External fences are created and owned outside of D3DImageBacking. We
    // avoid caching them in `signaled_fence_map_` as it would cause the backing
    // to re-signal them; hence publish them directly as a write fence and avoid
    // the `signaled_fence_map_` lookup.
    signaled_fence.insert(std::move(external_fence));
  } else if (use_cross_device_fence_synchronization()) {
    auto& signal_fence = signaled_fence_map_[access_device];
    // If the accessing device was not the texture's original device, create
    // the fence so that future access of the backing waits for all pending work
    // to be completed on `EndAccess`. This is necessary in the case where Dawn
    // may need to access the backing after WebGL has accessed it for write, and
    // therefore must wait for WebGL work to be completed.
    if (!signal_fence && !is_texture_device) {
      signal_fence = CreateFence(access_device);
    }
    if (signal_fence) {
      if (SignalFence(access_device, signal_fence.get())) {
        signaled_fence.insert(signal_fence);
      } else {
        LOG(ERROR) << "Failed to signal device fence on EndAccess";
      }
    }
  }

  if (dxgi_shared_handle_state_ &&
      dxgi_shared_handle_state_->has_keyed_mutex()) {
    if (const auto* d3d11_device =
            std::get_if<Microsoft::WRL::ComPtr<ID3D11Device>>(&access_device)) {
      dxgi_shared_handle_state_->ReleaseKeyedMutex(*d3d11_device);
    }
  }

  if (is_overlay_access && dcomp_texture_) {
    EndDCompTextureAccess();
  }

  if (in_write_access_) {
    NotifyGraphiteAboutInitializedStatus();
  }

  EndAccessCommon(signaled_fence);
}

void D3DImageBacking::BeginDCompTextureAccess() {
  CHECK(dcomp_texture_);
  num_dcomp_texture_readers_++;

  if (num_dcomp_texture_readers_ > 1) {
    // If the DComp texture is already in a visual tree, the available fence is
    // invalid and should not be stored.
    CHECK(!dcomp_texture_available_fence_);
  }

  if (dcomp_texture_available_fence_) {
    // When we are putting the DComp texture back into a visual tree, we expect
    // no other holders of the available fence (which can only be outstanding
    // writers).
    CHECK(dcomp_texture_available_fence_->HasOneRef());
    // A new overlay access invalidates the available fence because it implies
    // that `dcomp_texture_` is going back into the visual tree.
    dcomp_texture_available_fence_.reset();
  }
}

void D3DImageBacking::EndDCompTextureAccess() {
  CHECK(dcomp_texture_);
  CHECK_GT(num_dcomp_texture_readers_, 0);
  num_dcomp_texture_readers_--;

  if (num_dcomp_texture_readers_ > 0) {
    // This DComp texture is in another tree.
    return;
  }

  uint64_t fence_value = 0;
  if (texture_device_can_use_d3d12_) {
    Microsoft::WRL::ComPtr<ID3D12Fence> d3d12_fence;
    if (!ShouldWaitForDCompTextureFence(d3d12_fence, fence_value,
                                        dcomp_texture_.Get())) {
      return;
    }
    CHECK(!dcomp_texture_available_fence_);
    dcomp_texture_available_fence_ = gfx::D3DSharedFence::CreateFromD3D12Fence(
        std::move(d3d12_fence), fence_value);
  } else {
    Microsoft::WRL::ComPtr<ID3D11Fence> d3d11_fence;
    if (!ShouldWaitForDCompTextureFence(d3d11_fence, fence_value,
                                        dcomp_texture_.Get())) {
      return;
    }
    // Note we're passing a null device since the DWM internal device will
    // signal this fence.
    CHECK(!dcomp_texture_available_fence_);
    dcomp_texture_available_fence_ = gfx::D3DSharedFence::CreateFromD3D11Fence(
        /*d3d11_signal_device=*/nullptr, std::move(d3d11_fence), fence_value);
  }
}

std::optional<scoped_refptr<gfx::D3DSharedFence>>
D3DImageBacking::BeginAccessWebNN() {
  AutoLock auto_lock(this);

  // WebNNTensors only support exclusive read-write access.
  if (!ValidateBeginAccess(true)) {
    return std::nullopt;
  }

  scoped_refptr<gfx::D3DSharedFence> write_fence;
  if (!write_fences_.empty()) {
    // WebNNTensors expect to wait on 1 fence that originates from Dawn.
    // If there was WebGPU work, this will be Dawn's submission fence.
    // Otherwise, it will return WebNN's submission fence that was previously
    // passed to BeginAccessDawn.
    CHECK_EQ(write_fences_.size(), 1u);
    write_fence = *write_fences_.begin();
  }

  BeginAccessCommon(true);
  return write_fence;
}

void D3DImageBacking::EndAccessWebNN(
    scoped_refptr<gfx::D3DSharedFence> signaled_fence) {
  AutoLock auto_lock(this);
  if (!signaled_fence) {
    EndAccessCommon(/*signaled_fences=*/{});
    return;
  }
  EndAccessCommon({signaled_fence});
}

std::unique_ptr<DawnBufferRepresentation> D3DImageBacking::ProduceDawnBuffer(
    SharedImageManager* manager,
    MemoryTypeTracker* tracker,
    const wgpu::Device& device,
    wgpu::BackendType backend_type,
    scoped_refptr<SharedContextState> context_state) {
  DCHECK(usage().Has(SHARED_IMAGE_USAGE_WEBGPU_SHARED_BUFFER));
  DCHECK(d3d12_buffer_.Get() != nullptr);

  if (backend_type != wgpu::BackendType::D3D12) {
    LOG(ERROR) << "Unsupported Dawn backend: "
               << static_cast<WGPUBackendType>(backend_type);
    return nullptr;
  }

  {
    AutoLock auto_lock(this);
    // Persistently open the shared handle by caching it on this backing.
    if (!dawn_shared_buffer_memory_) {
      dawn_shared_buffer_memory_ =
          CreateDawnSharedBufferMemory(device, d3d12_buffer_);

      if (!dawn_shared_buffer_memory_) {
        LOG(ERROR) << "Failed to create shared_buffer_memory.";
        return nullptr;
      }
    }
  }  // AutoLock scope

  return std::make_unique<DawnD3DBufferRepresentation>(manager, this, tracker,
                                                       device, backend_type);
}

wgpu::Buffer D3DImageBacking::BeginAccessDawnBuffer(
    const wgpu::Device& device,
    wgpu::BackendType backend_type,
    wgpu::BufferUsage usage) {
  CHECK(this->usage().HasAll(SHARED_IMAGE_USAGE_WEBGPU_SHARED_BUFFER |
                             SHARED_IMAGE_USAGE_WEBGPU_READ |
                             SHARED_IMAGE_USAGE_WEBGPU_WRITE));

  AutoLock auto_lock(this);

  if (!ValidateBeginAccess(true)) {
    return nullptr;
  }

  Microsoft::WRL::ComPtr<ID3D12Device> dawn_d3d12_device;
  if (backend_type == wgpu::BackendType::D3D12) {
    dawn_d3d12_device = dawn::native::d3d12::GetD3D12Device(device.Get());
    CHECK(dawn_d3d12_device);
  }

  CHECK(dawn_shared_buffer_memory_);

  // Pass all fences on the backing to Dawn. In the future, consider optimizing
  // this based on read/write usages and/or using the Dawn fence cache.
  std::vector<wgpu::SharedFence> shared_fences;
  shared_fences.reserve(read_fences_.size() + write_fences_.size());
  std::vector<uint64_t> signaled_values;
  signaled_values.reserve(read_fences_.size() + write_fences_.size());

  for (auto& write_fence : write_fences_) {
    shared_fences.push_back(CreateDawnSharedFence(device, write_fence));
    signaled_values.push_back(write_fence->GetFenceValue());
  }

  for (const auto& read_fence : read_fences_) {
    shared_fences.push_back(CreateDawnSharedFence(device, read_fence));
    signaled_values.push_back(read_fence->GetFenceValue());
  }

  wgpu::SharedBufferMemoryBeginAccessDescriptor desc = {};
  desc.initialized = true;
  desc.fenceCount = shared_fences.size();
  desc.fences = shared_fences.data();
  desc.signaledValueCount = signaled_values.size();
  desc.signaledValues = signaled_values.data();

  wgpu::Buffer buffer =
      CreateDawnSharedBuffer(dawn_shared_buffer_memory_, usage);
  if (!buffer) {
    LOG(ERROR) << "Failed to produce WGPUBuffer";
    return nullptr;
  }

  if (dawn_shared_buffer_memory_.BeginAccess(buffer, &desc) !=
      wgpu::Status::Success) {
    LOG(ERROR) << "Failed to begin access on WGPUBuffer";
    return nullptr;
  }

  // Clear fences and update state if Dawn BeginAccess succeeds.
  BeginAccessCommon(true);
  return buffer;
}

void D3DImageBacking::EndAccessDawnBuffer(const wgpu::Device& device,
                                          wgpu::BackendType backend_type,
                                          wgpu::Buffer buffer) {
  AutoLock auto_lock(this);
  DCHECK(buffer);
  CHECK(dawn_shared_buffer_memory_);

  wgpu::SharedBufferMemoryEndAccessState end_state = {};
  dawn_shared_buffer_memory_.EndAccess(buffer.Get(), &end_state);
  CHECK(end_state.fenceCount == end_state.signaledValueCount);

  D3DSharedFenceSet signaled_fences;
  signaled_fences.reserve(end_state.fenceCount);
  for (size_t i = 0; i < end_state.fenceCount; ++i) {
    auto& signaled_value = UNSAFE_TODO(end_state.signaledValues[i]);
    auto& fence = UNSAFE_TODO(end_state.fences[i]);
    wgpu::SharedFenceDXGISharedHandleExportInfo shared_handle_info;
    wgpu::SharedFenceExportInfo export_info;
    export_info.nextInChain = &shared_handle_info;
    fence.ExportInfo(&export_info);
    DCHECK_EQ(export_info.type, wgpu::SharedFenceType::DXGISharedHandle);

    scoped_refptr<gfx::D3DSharedFence> signaled_fence;
    if (cached_buffer_write_fence_ &&
        cached_buffer_write_fence_->IsSameFenceAsHandle(
            shared_handle_info.handle)) {
      signaled_fence = cached_buffer_write_fence_;
    }

    if (!signaled_fence) {
      if (backend_type == wgpu::BackendType::D3D12) {
        Microsoft::WRL::ComPtr<ID3D12Device> dawn_d3d12_device =
            dawn::native::d3d12::GetD3D12Device(device.Get());
        signaled_fence =
            gfx::D3DSharedFence::CreateFromUnownedHandleAndOpenD3D12Fence(
                dawn_d3d12_device.Get(), shared_handle_info.handle);
      } else {
        signaled_fence = gfx::D3DSharedFence::CreateFromUnownedHandle(
            shared_handle_info.handle);
      }
    }

    if (signaled_fence) {
      signaled_fence->Update(signaled_value);
      signaled_fences.insert(signaled_fence);
      // Update the cache so the next access cycle can reuse the fence and its
      // already opened handle.
      cached_buffer_write_fence_ = signaled_fence;
    } else {
      LOG(ERROR) << "Failed to import D3D fence from Dawn on EndAccess";
    }
  }

  EndAccessCommon(signaled_fences);
}

bool D3DImageBacking::ValidateBeginAccess(bool write_access) const {
  if (usage().Has(SHARED_IMAGE_USAGE_CONCURRENT_READ_WRITE)) {
    // If this backing is being used for concurrent read/write, the only
    // access pattern that's not allowed is concurrent writes.
    if (in_write_access_ && write_access) {
      LOG(ERROR) << "Already being accessed for write";
      return false;
    }
    return true;
  }

  if (in_write_access_) {
    LOG(ERROR) << "Already being accessed for write";
    return false;
  }
  if (write_access && num_readers_ > 0) {
    LOG(ERROR) << "Already being accessed for read";
    return false;
  }
  return true;
}

std::unique_ptr<WebNNTensorRepresentation> D3DImageBacking::ProduceWebNNTensor(
    SharedImageManager* manager,
    MemoryTypeTracker* tracker) {
  CHECK(usage().Has(SHARED_IMAGE_USAGE_WEBNN_SHARED_TENSOR));
  CHECK(d3d12_buffer_.Get() != nullptr);
  return std::make_unique<WebNND3DTensorRepresentation>(manager, this, tracker);
}

void D3DImageBacking::BeginAccessCommon(bool write_access) {
  if (write_access) {
    // For read-write access, we wait for all previous reads and reset fences
    // since all subsequent access will wait on |write_fence_| generated when
    // this access ends.
    write_fences_.clear();
    read_fences_.clear();
    in_write_access_ = true;
  } else {
    num_readers_++;
  }
}

void D3DImageBacking::EndAccessCommon(
    const D3DSharedFenceSet& signaled_fences) {
  DCHECK(std::ranges::all_of(
      signaled_fences,
      [](const scoped_refptr<gfx::D3DSharedFence>& fence) { return !!fence; }));
  if (in_write_access_) {
    DCHECK(write_fences_.empty());
    DCHECK(read_fences_.empty());
    in_write_access_ = false;
    write_fences_ = signaled_fences;

    // If this backing is holding both buffers of a swapchain (i.e., being used
    // for concurrent read/write), ensure that the contents of the write are
    // presented as soon as possible by calling Present() on the swapchain. Note
    // that it is necessary to do this here rather than in EndAccessD3D() to
    // ensure that this executes if Graphite is being used.
    if (swap_chain_front_buffer_texture_) {
      PresentSwapChain();

      // Copy from front buffer to back buffer to ensure that contents are
      // preserved for subsequent reads from the back buffer.
      Microsoft::WRL::ComPtr<ID3D11DeviceContext> device_context;
      texture_d3d11_device_->GetImmediateContext(&device_context);
      device_context->CopyResource(d3d11_texture_.Get(),
                                   swap_chain_front_buffer_texture_.Get());
    }
  } else {
    CHECK_GT(num_readers_, 0, base::NotFatalUntil::M162);
    num_readers_--;
    for (const auto& signaled_fence : signaled_fences) {
      read_fences_.insert(signaled_fence);
    }
  }
}

void* D3DImageBacking::GetEGLImage() const {
  AutoLock auto_lock(this);
  DCHECK(format().is_single_plane());
  return gl_texture_holders_[0] ? gl_texture_holders_[0]->egl_image() : nullptr;
}

bool D3DImageBacking::PresentSwapChain() {
  AutoLock auto_lock(this);
  if (!swap_chain_) {
    LOG(ERROR) << "Backing is not holding swap chain";
    return false;
  }

  // Flush any deferred Graphite submits before presentation.
  FlushGraphiteCommandsIfNeeded();

  TRACE_EVENT1("gpu", "D3DImageBacking::PresentSwapChain", "has_alpha",
               !SkAlphaTypeIsOpaque(alpha_type()));
  constexpr UINT kFlags = DXGI_PRESENT_ALLOW_TEARING;
  constexpr DXGI_PRESENT_PARAMETERS kParams = {};
  HRESULT hr = swap_chain_->Present1(/*interval=*/0, kFlags, &kParams);
  if (FAILED(hr)) {
    LOG(ERROR) << "Present1 failed with error " << std::hex << hr;
    return false;
  }

  DCHECK(format().is_single_plane());

  // we're rebinding to ensure that underlying D3D11 resource views are
  // recreated in ANGLE.
  // TODO(crbug.com/40074896): Determine whether we need to do something similar
  // for Dawn when using Graphite.
  if (gl_texture_holders_[0]) {
    gl_texture_holders_[0]->set_needs_rebind(true);
  }

  // Flush device context otherwise present could be deferred.
  Microsoft::WRL::ComPtr<ID3D11DeviceContext> d3d11_device_context;
  texture_d3d11_device_->GetImmediateContext(&d3d11_device_context);
  d3d11_device_context->Flush();

  return true;
}

std::unique_ptr<GLTexturePassthroughImageRepresentation>
D3DImageBacking::ProduceGLTexturePassthrough(SharedImageManager* manager,
                                             MemoryTypeTracker* tracker) {
  TRACE_EVENT0("gpu", "D3DImageBacking::ProduceGLTexturePassthrough");

  const auto number_of_planes = static_cast<size_t>(format().NumberOfPlanes());
  std::vector<scoped_refptr<GLTextureHolder>> gl_texture_holders(
      number_of_planes);
  {
    AutoLock auto_lock(this);
    DCHECK_GE(gl_texture_holders_.size(), number_of_planes);

    // Flush any previously deferred Graphite commands so that initializing
    // writes are submitted before the GL texture can be sampled.
    FlushGraphiteCommandsIfNeeded();

    // If DXGI shared handle is present, the |d3d11_texture_| might belong to a
    // different device with Graphite so retrieve the ANGLE specific D3D11
    // texture from the |dxgi_shared_handle_state_|. Native D3D12 textures
    // lazily open and cache a D3D11 texture on ANGLE's device.
    Microsoft::WRL::ComPtr<ID3D11Texture2D> d3d11_texture;
    if (d3d11_texture_) {
      const bool is_angle_texture =
          texture_d3d11_device_ == angle_d3d11_device_;
      CHECK(is_angle_texture || dxgi_shared_handle_state_);
      d3d11_texture = is_angle_texture
                          ? d3d11_texture_
                          : dxgi_shared_handle_state_->GetOrCreateD3D11Texture(
                                angle_d3d11_device_);
    } else {
      if (!angle_d3d11_texture_from_d3d12_) {
        angle_d3d11_texture_from_d3d12_ = OpenD3D12ResourceOnD3D11(
            d3d12_resource_.Get(), angle_d3d11_device_.Get());
      }
      d3d11_texture = angle_d3d11_texture_from_d3d12_;
    }
    if (!d3d11_texture) {
      LOG(ERROR) << "Failed to open DXGI shared handle";
      return nullptr;
    }

    for (int plane = 0; plane < format().NumberOfPlanes(); ++plane) {
      auto& holder = gl_texture_holders[plane];
      if (gl_texture_holders_[plane]) {
        holder = gl_texture_holders_[plane].get();
        continue;
      }

      // The GL internal format can differ from the underlying swap chain or
      // texture format e.g. RGBA or RGB instead of BGRA or RED/RG for NV12
      // texture planes. See EGL_ANGLE_d3d_texture_client_buffer spec for format
      // restrictions.
      GLFormatDesc gl_format_desc;
      if (format().is_multi_plane()) {
        gl_format_desc = gl_format_caps_.ToGLFormatDesc(format(), plane);
      } else {
        // For legacy multiplanar formats, `format` is already plane format (eg.
        // RED, RG), so we pass plane_index=0.
        gl_format_desc =
            gl_format_caps_.ToGLFormatDesc(format(), /*plane_index=*/0);
      }

      // Creating the GL texture doesn't require exclusive access to the
      // underlying D3D11 texture.
      holder = CreateGLTexture(gl_format_desc, d3d11_texture, texture_target_,
                               array_slice_, plane, format().is_multi_plane());
      if (!holder) {
        LOG(ERROR) << "Failed to create GL texture for plane: " << plane;
        return nullptr;
      }
      // Cache the gl textures using weak pointers.
      gl_texture_holders_[plane] = holder->GetWeakPtr();
    }
  }

  return std::make_unique<GLTexturePassthroughD3DImageRepresentation>(
      manager, this, tracker, angle_d3d11_device_,
      std::move(gl_texture_holders));
}

std::unique_ptr<SkiaGaneshImageRepresentation>
D3DImageBacking::ProduceSkiaGanesh(
    SharedImageManager* manager,
    MemoryTypeTracker* tracker,
    scoped_refptr<SharedContextState> context_state) {
  auto gl_representation = ProduceGLTexturePassthrough(manager, tracker);
  if (!gl_representation) {
    return nullptr;
  }
  return SkiaGLImageRepresentation::Create(std::move(gl_representation),
                                           std::move(context_state), manager,
                                           this, tracker);
}

#if BUILDFLAG(SKIA_USE_DAWN)
std::unique_ptr<SkiaGraphiteImageRepresentation>
D3DImageBacking::ProduceSkiaGraphite(
    SharedImageManager* manager,
    MemoryTypeTracker* tracker,
    scoped_refptr<SharedContextState> context_state) {
  auto device = context_state->dawn_context_provider()->GetDevice();
  wgpu::AdapterInfo adapter_info;
  device.GetAdapter().GetInfo(&adapter_info);
  auto dawn_representation =
      ProduceDawn(manager, tracker, device.Get(), adapter_info.backendType, {},
                  context_state);
  if (!dawn_representation) {
    LOG(ERROR) << "Could not create Dawn Representation";
    return nullptr;
  }
  return std::make_unique<D3DSkiaGraphiteDawnImageRepresentation>(
      std::move(dawn_representation), context_state,
      context_state->gpu_main_graphite_recorder(), manager, this, tracker,
      array_slice_);
}
#endif  // BUILDFLAG(SKIA_USE_DAWN)

std::unique_ptr<OverlayImageRepresentation> D3DImageBacking::ProduceOverlay(
    SharedImageManager* manager,
    MemoryTypeTracker* tracker) {
  TRACE_EVENT0("gpu", "D3DImageBacking::ProduceOverlay");
  return std::make_unique<OverlayD3DImageRepresentation>(manager, this, tracker,
                                                         texture_d3d11_device_);
}

std::optional<gl::DCLayerOverlayImage>
D3DImageBacking::GetDCLayerOverlayImage() {
  if (dcomp_texture_) {
    return std::make_optional<gl::DCLayerOverlayImage>(
        size(), dcomp_texture_, /*dcomp_surface_serial=*/0);
  }
  if (swap_chain_) {
    return std::make_optional<gl::DCLayerOverlayImage>(size(), swap_chain_);
  }
  return std::make_optional<gl::DCLayerOverlayImage>(size(), d3d11_texture_,
                                                     array_slice_);
}

Microsoft::WRL::ComPtr<ID3D12Resource> D3DImageBacking::GetD3D12Buffer() const {
  return d3d12_buffer_;
}

base::win::ScopedHandle D3DImageBacking::GetD3D12HeapHandle() const {
  if (!d3d12_heap_) {
    return base::win::ScopedHandle();
  }
  Microsoft::WRL::ComPtr<ID3D12Device> d3d12_device;
  CHECK_EQ(d3d12_heap_->GetDevice(IID_PPV_ARGS(&d3d12_device)), S_OK);

  HANDLE shared_handle = nullptr;
  // TODO(crbug.com/419598085): Cache the shared handle.
  CHECK_EQ(
      d3d12_device->CreateSharedHandle(d3d12_heap_.Get(), nullptr, GENERIC_ALL,
                                       nullptr, &shared_handle),
      S_OK);
  return base::win::ScopedHandle(shared_handle);
}

bool D3DImageBacking::HasStagingTextureForTesting() const {
  AutoLock auto_lock(this);
  return !!staging_texture_;
}

void D3DImageBacking::FlushGraphiteCommandsIfNeeded() {
  if (!persistent_graphite_dawn_access_) {
    return;
  }

  if (!persistent_graphite_dawn_access_->FlushCommandsIfNeeded()) {
    return;
  }

  if (dawn::native::IsTextureSubresourceInitialized(
          persistent_graphite_dawn_access_->texture().Get(), 0, 1, 0, 1)) {
    SetClearedRectInternal(gfx::Rect(size()));
  }
}

void D3DImageBacking::InvalidatePersistentGraphiteDawnAccess() {
  DCHECK(persistent_graphite_dawn_access_);

  FlushGraphiteCommandsIfNeeded();

  // Invalidate to force EndAccess(). PersistentGraphiteDawnAccess's dtor is not
  // guaranteed to be triggered here as a ref might still be held by Graphite
  // via GraphiteTextureHolder.
  persistent_graphite_dawn_access_->Invalidate();
  persistent_graphite_dawn_access_.reset();
}

bool D3DImageBacking::SupportsDeferredGraphiteSubmit() const {
  // If we have long lived graphite's access then deferred submits are
  // supported.
  return persistent_graphite_dawn_access_ != nullptr;
}

ID3D12CommandQueue* D3DImageBacking::GetOrCreateCommandQueueFor11On12() {
  if (d3d12_texture_unwrap_command_queue_) {
    return d3d12_texture_unwrap_command_queue_.Get();
  }

  CHECK(texture_d3d12_device_);

  D3D12_COMMAND_QUEUE_DESC command_queue_desc = {};
  command_queue_desc.Type = D3D12_COMMAND_LIST_TYPE_NONE;
  command_queue_desc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
  command_queue_desc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
  command_queue_desc.NodeMask = 0;

  Microsoft::WRL::ComPtr<ID3D12CommandQueue> command_queue;
  // `CreateCommandQueue` with D3D12_COMMAND_QUEUE_FLAG_NONE should always
  // succeed, even if the device has been removed.
  HRESULT hr = texture_d3d12_device_->CreateCommandQueue(
      &command_queue_desc, IID_PPV_ARGS(&command_queue));
  CHECK_EQ(hr, S_OK);
  d3d12_texture_unwrap_command_queue_ = std::move(command_queue);
  return d3d12_texture_unwrap_command_queue_.Get();
}

}  // namespace gpu
