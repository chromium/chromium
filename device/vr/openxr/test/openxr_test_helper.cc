// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/vr/openxr/test/openxr_test_helper.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/no_destructor.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "device/vr/openxr/openxr_interaction_profile_paths.h"
#include "device/vr/openxr/openxr_platform.h"
#include "device/vr/openxr/openxr_util.h"
#include "device/vr/openxr/openxr_view_configuration.h"
#include "device/vr/public/mojom/vr_service.mojom.h"
#include "device/vr/test/webxr_test_gamepad_utils.h"
#include "mojo/public/cpp/bindings/sync_call_restrictions.h"
#include "third_party/openxr/src/src/common/hex_and_handles.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/geometry/transform.h"
#include "ui/gfx/geometry/transform_util.h"

#if BUILDFLAG(IS_LINUX)
// The Vulkan functions the fake runtime uses. It loads them itself, since its
// copy of gpu::VulkanFunctionPointers is unbound in non-component builds.
#define FAKE_RUNTIME_VULKAN_FUNCTIONS(F) \
  F(vkAllocateCommandBuffers)            \
  F(vkAllocateMemory)                    \
  F(vkBeginCommandBuffer)                \
  F(vkBindBufferMemory)                  \
  F(vkBindImageMemory)                   \
  F(vkCmdCopyImageToBuffer)              \
  F(vkCmdPipelineBarrier)                \
  F(vkCreateBuffer)                      \
  F(vkCreateCommandPool)                 \
  F(vkCreateFence)                       \
  F(vkCreateImage)                       \
  F(vkDestroyBuffer)                     \
  F(vkDestroyCommandPool)                \
  F(vkDestroyFence)                      \
  F(vkDestroyImage)                      \
  F(vkEndCommandBuffer)                  \
  F(vkFreeMemory)                        \
  F(vkGetBufferMemoryRequirements)       \
  F(vkGetDeviceQueue)                    \
  F(vkGetImageMemoryRequirements)        \
  F(vkGetPhysicalDeviceMemoryProperties) \
  F(vkMapMemory)                         \
  F(vkQueueSubmit)                       \
  F(vkUnmapMemory)                       \
  F(vkWaitForFences)

struct OpenXrTestHelper::VulkanFunctions {
#define DECLARE_VULKAN_FUNCTION(name) PFN_##name name = nullptr;
  FAKE_RUNTIME_VULKAN_FUNCTIONS(DECLARE_VULKAN_FUNCTION)
#undef DECLARE_VULKAN_FUNCTION
};
#endif  // BUILDFLAG(IS_LINUX)

namespace {
bool PathContainsString(const std::string& path, const std::string& s) {
  return path.contains(s);
}

[[maybe_unused]] device::mojom::XREye GetEyeForIndex(uint32_t index,
                                                     uint32_t num_views) {
  DCHECK_LE(num_views, 2u);

  if (num_views == 1) {
    // Per WebXR spec, the eye for the first person observer view is none.
    return device::mojom::XREye::kNone;
  }

  // Per OpenXR spec, the left eye is at index 0 and the right eye at index 1
  // for the XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO view configuration.
  return (index == 0) ? device::mojom::XREye::kLeft
                      : device::mojom::XREye::kRight;
}

int GetOffsetMultiplierForIndex(uint32_t index) {
  return ((index % 2 == 0) ? 1 : -1);
}

[[maybe_unused]] SkColor GetFirstColor(base::span<const uint8_t> pixels) {
  CHECK_GE(pixels.size(), 4u);
  return SkColorSetARGB(pixels[3], pixels[0], pixels[1], pixels[2]);
}

}  // namespace

// static
const std::vector<const char*>& OpenXrTestHelper::GetSupportedExtensions() {
  static const base::NoDestructor<std::vector<const char*>> kExtensions({
      XR_EXT_SAMSUNG_ODYSSEY_CONTROLLER_EXTENSION_NAME,
      XR_EXT_HP_MIXED_REALITY_CONTROLLER_EXTENSION_NAME,
      XR_MSFT_HAND_INTERACTION_EXTENSION_NAME,
      XR_EXT_HAND_INTERACTION_EXTENSION_NAME,
      XR_FB_HAND_TRACKING_MESH_EXTENSION_NAME,
      XR_HTC_VIVE_COSMOS_CONTROLLER_INTERACTION_EXTENSION_NAME,
      XR_META_TOUCH_CONTROLLER_PLUS_EXTENSION_NAME,
      XR_FB_TOUCH_CONTROLLER_PRO_EXTENSION_NAME,
      XR_MSFT_SECONDARY_VIEW_CONFIGURATION_EXTENSION_NAME,
      XR_EXT_HAND_TRACKING_EXTENSION_NAME,
      XR_KHR_VISIBILITY_MASK_EXTENSION_NAME,
      XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME,
#if BUILDFLAG(IS_WIN)
      XR_KHR_D3D11_ENABLE_EXTENSION_NAME,
      XR_EXT_WIN32_APPCONTAINER_COMPATIBLE_EXTENSION_NAME,
#elif BUILDFLAG(IS_ANDROID)
      XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME,
      XR_KHR_CONVERT_TIMESPEC_TIME_EXTENSION_NAME,
      XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME,
      // For layers.
      XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME,
      XR_KHR_COMPOSITION_LAYER_EQUIRECT2_EXTENSION_NAME,
      XR_KHR_COMPOSITION_LAYER_CUBE_EXTENSION_NAME,
#elif BUILDFLAG(IS_LINUX)
      XR_KHR_CONVERT_TIMESPEC_TIME_EXTENSION_NAME,
      // Vulkan graphics binding for Linux sessions.
      XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME,
#endif
  });
  return *kExtensions;
}

OpenXrTestHelper::ActionProperties::ActionProperties()
    : type(XR_ACTION_TYPE_MAX_ENUM) {}

OpenXrTestHelper::ActionProperties::~ActionProperties() = default;

OpenXrTestHelper::ActionProperties::ActionProperties(
    const ActionProperties& other) {
  this->type = other.type;
  this->profile_binding_map = other.profile_binding_map;
}

OpenXrTestHelper::OpenXrTestHelper()
    // since openxr_statics is created first, so the first instance returned
    // should be a fake one since openxr_statics does not need to use
    // test_hook_;
    : interaction_profile_(device::kMicrosoftMotionInteractionProfilePath) {
  // We currently only support one primary and one secondary view configs, but
  // there will likely be more added in the future to support various devices.
  // Add new ones here for testing.

  // Per spec, the primary view configuration is always active.
  primary_configs_supported_.insert(
      {XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
       device::OpenXrViewConfiguration(
           XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, true /*active*/,
           2 /*num_views*/, kPrimaryViewDimension, kSwapCount)});

  // Mark all secondary views as inactive initially until a certain number of
  // frames has passed, so we can to test the process of switching states. It's
  // a common scenario for secondary view configurations to become active or
  // inactive during a session.
  secondary_configs_supported_.insert(
      {XR_VIEW_CONFIGURATION_TYPE_SECONDARY_MONO_FIRST_PERSON_OBSERVER_MSFT,
       device::OpenXrViewConfiguration(
           XR_VIEW_CONFIGURATION_TYPE_SECONDARY_MONO_FIRST_PERSON_OBSERVER_MSFT,
           false /*active*/, 1 /*num_views*/, kSecondaryViewDimension,
           kSwapCount)});
}

OpenXrTestHelper::~OpenXrTestHelper() = default;

void OpenXrTestHelper::Reset() {
  session_ = XR_NULL_HANDLE;
  swapchains_.clear();
  session_state_ = XR_SESSION_STATE_UNKNOWN;
  state_after_end_.reset();

  system_id_ = 0;
  frame_begin_ = false;
#if BUILDFLAG(IS_WIN)
  d3d_device_ = nullptr;
  textures_arr_.clear();
  acquired_swapchain_texture_ = 0;
  released_swapchain_texture_ = 0;
#elif BUILDFLAG(IS_ANDROID)
  opengl_es_textures_arrays_.clear();
  acquired_swapchain_textures_.clear();
  released_swapchain_textures_.clear();
#elif BUILDFLAG(IS_LINUX)
  // DestroySession() destroyed the images, and the device may be gone now.
  vulkan_images_.clear();
  acquired_swapchain_textures_.clear();
  released_swapchain_textures_.clear();
  vulkan_physical_device_ = VK_NULL_HANDLE;
  vulkan_device_ = VK_NULL_HANDLE;
  vulkan_functions_.reset();
#endif
  next_handle_ = 0;
  next_predicted_display_time_ = 0;
  display_refresh_rate_ = kDisplayRefreshRates[1];

  // vectors
  paths_.clear();
  view_configs_enabled_.clear();

  // unordered_maps
  actions_.clear();
  action_spaces_.clear();
  reference_spaces_.clear();
  action_sets_.clear();
  attached_action_sets_.clear();
  float_action_states_.clear();
  boolean_action_states_.clear();
  v2f_action_states_.clear();
  pose_action_state_.clear();

  // unordered_sets
  action_names_.clear();
  action_localized_names_.clear();
  action_set_names_.clear();
  action_set_localized_names_.clear();

  presenting_pose_ = std::nullopt;
  head_velocity_ = nullptr;
  for (auto& controller : controllers_) {
    controller = {};
  }
}

void OpenXrTestHelper::TestFailure() {
  NOTREACHED();
}

// static
OpenXrTestHelper& OpenXrTestHelper::Get() {
  static base::NoDestructor<OpenXrTestHelper> test_helper;
  return *test_helper;
}

void OpenXrTestHelper::SetTestHook(
    mojo::PendingRemote<device_test::mojom::XRTestHook> hook) {
  base::AutoLock auto_lock(lock_);
  test_hook_.reset();
  if (hook.is_valid()) {
    auto task_runner = base::ThreadPool::CreateSequencedTaskRunner({});
    test_hook_.Bind(std::move(hook), task_runner);
    test_hook_.set_disconnect_handler(
        base::BindOnce(&OpenXrTestHelper::OnTestHookDisconnected,
                       base::Unretained(this)),
        task_runner);
  }
}

void OpenXrTestHelper::OnTestHookDisconnected() {
  base::AutoLock auto_lock(lock_);
  test_hook_.reset();
}

mojo::SharedRemote<device_test::mojom::XRTestHook>
OpenXrTestHelper::GetTestHook() {
  base::AutoLock auto_lock(lock_);
  return test_hook_;
}

void OpenXrTestHelper::OnPresentedFrame(const XrFrameEndInfo* frame_end_info) {
#if BUILDFLAG(IS_WIN)
  DCHECK_NE(textures_arr_.size(), 0ull);
#elif BUILDFLAG(IS_ANDROID)
  DCHECK_NE(opengl_es_textures_arrays_.size(), 0ull);
#endif

  std::vector<device::ViewData> submitted_views;
  std::vector<device::LayerData> submitted_layers;
#if BUILDFLAG(IS_WIN)
  uint32_t current_x = 0;
  for (XrViewConfigurationType view_config_type : view_configs_enabled_) {
    const device::OpenXrViewConfiguration& view_config =
        GetViewConfigInfo(view_config_type);
    if (view_config.Active()) {
      const std::vector<device::OpenXrViewProperties>& view_properties =
          view_config.Properties();
      for (uint32_t i = 0; i < view_properties.size(); i++) {
        const device::OpenXrViewProperties& properties = view_properties[i];
        device::ViewData& data = submitted_views.emplace_back();
        data.viewport =
            gfx::Rect(current_x, 0, properties.Width(), properties.Height());
        data.eye = GetEyeForIndex(i, view_properties.size());

        CopyTextureDataIntoFrameData(current_x, data);
        current_x += properties.Width();
      }
    }
  }
#elif BUILDFLAG(IS_ANDROID)
  // SAFETY: Test-only implementation of a C-Style API that thus has to
  // provide arrays as a pointer and a size. The sole callers are our own
  // product/test code.
  auto layers = UNSAFE_BUFFERS(
      base::span(frame_end_info->layers, frame_end_info->layerCount));
  for (uint32_t i = 0; i < frame_end_info->layerCount; i++) {
    const XrCompositionLayerBaseHeader* layer = layers[i];
    if (layer->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION) {
      const auto* proj_layer =
          reinterpret_cast<const XrCompositionLayerProjection*>(layer);
      uint32_t current_x = 0;
      // SAFETY: Test-only implementation of a C-Style API that thus has to
      // provide arrays as a pointer and a size. The sole callers are our own
      // product/test code.
      auto views =
          UNSAFE_BUFFERS(base::span(proj_layer->views, proj_layer->viewCount));
      for (XrViewConfigurationType view_config_type : view_configs_enabled_) {
        const device::OpenXrViewConfiguration& view_config =
            GetViewConfigInfo(view_config_type);
        if (view_config.Active()) {
          const std::vector<device::OpenXrViewProperties>& view_properties =
              view_config.Properties();
          for (uint32_t j = 0; j < view_properties.size(); j++) {
            const device::OpenXrViewProperties& properties = view_properties[j];
            device::ViewData& data = submitted_views.emplace_back();
            data.viewport = gfx::Rect(current_x, 0, properties.Width(),
                                      properties.Height());
            data.eye = GetEyeForIndex(j, view_properties.size());
            CopyTextureDataIntoFrameData(views[j].subImage, data);
            current_x += properties.Width();
          }
        }
      }
    } else if (layer->type == XR_TYPE_COMPOSITION_LAYER_QUAD) {
      device::LayerData& layer_data =
          submitted_layers.emplace_back(device::LayerType::kQuad);
      const auto* quad_layer =
          reinterpret_cast<const XrCompositionLayerQuad*>(layer);
      layer_data.face_colors.push_back(ReadTextureColor(quad_layer->subImage));
    } else if (layer->type == XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR) {
      device::LayerData& layer_data =
          submitted_layers.emplace_back(device::LayerType::kCylinder);
      const auto* cylinder_layer =
          reinterpret_cast<const XrCompositionLayerCylinderKHR*>(layer);
      layer_data.face_colors.push_back(
          ReadTextureColor(cylinder_layer->subImage));
    } else if (layer->type == XR_TYPE_COMPOSITION_LAYER_EQUIRECT2_KHR) {
      device::LayerData& layer_data =
          submitted_layers.emplace_back(device::LayerType::kEquirect);
      const auto* equirect_layer =
          reinterpret_cast<const XrCompositionLayerEquirect2KHR*>(layer);
      layer_data.face_colors.push_back(
          ReadTextureColor(equirect_layer->subImage));
    } else if (layer->type == XR_TYPE_COMPOSITION_LAYER_CUBE_KHR) {
      device::LayerData& layer_data =
          submitted_layers.emplace_back(device::LayerType::kCube);
      const auto* cube_layer =
          reinterpret_cast<const XrCompositionLayerCubeKHR*>(layer);
      layer_data.face_colors =
          ReadCubeMapFirstPixelColor(cube_layer->swapchain);
    }
  }
#elif BUILDFLAG(IS_LINUX)
  // SAFETY: Test-only implementation of a C-Style API that thus has to
  // provide arrays as a pointer and a size. The sole callers are our own
  // product/test code.
  auto layers = UNSAFE_BUFFERS(
      base::span(frame_end_info->layers, frame_end_info->layerCount));
  for (const XrCompositionLayerBaseHeader* layer : layers) {
    if (layer->type != XR_TYPE_COMPOSITION_LAYER_PROJECTION) {
      continue;
    }
    const auto* proj_layer =
        reinterpret_cast<const XrCompositionLayerProjection*>(layer);
    // SAFETY: As above.
    auto views =
        UNSAFE_BUFFERS(base::span(proj_layer->views, proj_layer->viewCount));
    uint32_t current_x = 0;
    for (XrViewConfigurationType view_config_type : view_configs_enabled_) {
      const device::OpenXrViewConfiguration& view_config =
          GetViewConfigInfo(view_config_type);
      if (!view_config.Active()) {
        continue;
      }
      const std::vector<device::OpenXrViewProperties>& view_properties =
          view_config.Properties();
      for (uint32_t j = 0; j < view_properties.size(); j++) {
        const device::OpenXrViewProperties& properties = view_properties[j];
        device::ViewData& data = submitted_views.emplace_back();
        data.viewport =
            gfx::Rect(current_x, 0, properties.Width(), properties.Height());
        data.eye = GetEyeForIndex(j, view_properties.size());
        CopyTextureDataIntoFrameData(views[j].subImage, data);
        current_x += properties.Width();
      }
    }
  }
#endif

  if (auto test_hook = GetTestHook(); test_hook) {
    mojo::ScopedAllowSyncCallForTesting scoped_allow_sync;
    test_hook->OnFrameSubmitted(submitted_views, submitted_layers);
  }
}

#if BUILDFLAG(IS_WIN)
void OpenXrTestHelper::CopyTextureDataIntoFrameData(uint32_t x_start,
                                                    device::ViewData& data) {
  DCHECK(d3d_device_);
  DCHECK_NE(textures_arr_.size(), 0ull);
  Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
  d3d_device_->GetImmediateContext(&context);

  // We copy a 1x1 pixel region from the submitted texture to a staging texture
  // so we can map it to CPU memory and read back the pixel color.
  auto desc = CD3D11_TEXTURE2D_DESC();
  desc.ArraySize = 1;
  desc.Width = 1;
  desc.Height = 1;
  desc.MipLevels = 1;
  desc.SampleDesc.Count = 1;
  desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  desc.Usage = D3D11_USAGE_STAGING;
  desc.BindFlags = 0;
  desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

  Microsoft::WRL::ComPtr<ID3D11Texture2D> texture_destination;
  HRESULT hr =
      d3d_device_->CreateTexture2D(&desc, nullptr, &texture_destination);
  DCHECK_EQ(hr, S_OK);

  // Copy the single pixel at (x_start, 0) into our 1x1 staging texture.
  D3D11_BOX box{x_start, 0, 0, x_start + 1, 1, 1};
  context->CopySubresourceRegion(
      texture_destination.Get(), 0, 0, 0, 0,
      textures_arr_[released_swapchain_texture_].Get(), 0, &box);

  D3D11_MAPPED_SUBRESOURCE map_data = {};
  hr = context->Map(texture_destination.Get(), 0, D3D11_MAP_READ, 0, &map_data);
  DCHECK_EQ(hr, S_OK) << " hex value: " << std::hex << hr;

  // SAFETY: ID3D11DeviceContext::Map guarantees map_data.pData points to
  // memory for the 1x1 DXGI_FORMAT_R8G8B8A8_UNORM texture (4 bytes).
  auto mapped_pixels = UNSAFE_BUFFERS(
      base::span(static_cast<const uint8_t*>(map_data.pData), 4u));
  data.color = GetFirstColor(mapped_pixels);

  context->Unmap(texture_destination.Get(), 0);
}
#elif BUILDFLAG(IS_ANDROID)
void OpenXrTestHelper::CopyTextureDataIntoFrameData(
    const XrSwapchainSubImage& sub_image,
    device::ViewData& data) {
  DCHECK_NE(opengl_es_textures_arrays_.size(), 0u);
  // In some build environment, XR_NULL_HANDLE is a signed integer
  // while XrSwapchain is unsigned.
  DCHECK_NE(sub_image.swapchain, static_cast<XrSwapchain>(XR_NULL_HANDLE));
  auto texture_index = released_swapchain_textures_[sub_image.swapchain];
  DCHECK_LT(texture_index,
            opengl_es_textures_arrays_[sub_image.swapchain].size());
  uint8_t pixel[4];

  // Generate a framebuffer to read from and attach the current texture to it.
  GLuint fbo = 0;
  glGenFramebuffers(1, &fbo);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo);

  const auto& swapchain_info = swapchains_[sub_image.swapchain];
  if (swapchain_info.arraySize > 1) {
    glFramebufferTextureLayer(
        GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
        opengl_es_textures_arrays_[sub_image.swapchain][texture_index], 0,
        sub_image.imageArrayIndex);
  } else {
    glFramebufferTexture2D(
        GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
        opengl_es_textures_arrays_[sub_image.swapchain][texture_index], 0);
  }

  GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
  if (status == GL_FRAMEBUFFER_COMPLETE) {
    // Read the single pixel into our 4-byte RGBA buffer.
    glReadPixels(sub_image.imageRect.offset.x, sub_image.imageRect.offset.y, 1,
                 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    data.color = GetFirstColor(pixel);
  } else {
    DLOG(ERROR) << "Framebuffer not complete: " << std::hex << status;
  }

  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glDeleteFramebuffers(1, &fbo);
}

SkColor OpenXrTestHelper::ReadTextureColor(
    const XrSwapchainSubImage& sub_image) {
  SkColor color = SK_ColorTRANSPARENT;
  DCHECK_NE(opengl_es_textures_arrays_.size(), 0u);
  auto texture_index = released_swapchain_textures_[sub_image.swapchain];
  DCHECK_LT(texture_index,
            opengl_es_textures_arrays_[sub_image.swapchain].size());

  GLuint fbo = 0;
  glGenFramebuffers(1, &fbo);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo);

  auto texture = opengl_es_textures_arrays_[sub_image.swapchain][texture_index];
  const auto& swapchain_info = swapchains_[sub_image.swapchain];
  if (swapchain_info.arraySize > 1) {
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, texture, 0,
                              sub_image.imageArrayIndex);
  } else {
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                           texture, 0);
  }

  GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
  if (status == GL_FRAMEBUFFER_COMPLETE) {
    uint8_t pixel[4];
    glReadPixels(sub_image.imageRect.offset.x, sub_image.imageRect.offset.y, 1,
                 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    color = GetFirstColor(pixel);
  } else {
    DLOG(ERROR) << "Framebuffer not complete: " << std::hex << status;
  }

  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glDeleteFramebuffers(1, &fbo);
  return color;
}

std::vector<SkColor> OpenXrTestHelper::ReadCubeMapFirstPixelColor(
    XrSwapchain swapchain) {
  std::vector<SkColor> colors;
  DCHECK_NE(opengl_es_textures_arrays_.size(), 0u);
  auto texture_index = released_swapchain_textures_[swapchain];
  DCHECK_LT(texture_index, opengl_es_textures_arrays_[swapchain].size());

  GLuint fbo = 0;
  glGenFramebuffers(1, &fbo);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo);

  GLuint texture = opengl_es_textures_arrays_[swapchain][texture_index];
  DCHECK_NE(texture, 0u);
  for (int i = 0; i < 6; ++i) {
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                           GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, texture, 0);

    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status == GL_FRAMEBUFFER_COMPLETE) {
      uint8_t pixel[4];
      glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
      colors.push_back(GetFirstColor(pixel));
    } else {
      DLOG(ERROR) << "Framebuffer not complete: " << std::hex << status;
      colors.emplace_back();
    }
  }

  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glDeleteFramebuffers(1, &fbo);
  return colors;
}
#endif

XrSystemId OpenXrTestHelper::GetSystemId() {
  system_id_ = 1;
  return system_id_;
}

XrSystemProperties OpenXrTestHelper::GetSystemProperties() {
  return kSystemProperties;
}

XrResult OpenXrTestHelper::CreateSession(XrSession* session) {
  RETURN_IF(session_state_ != XR_SESSION_STATE_UNKNOWN,
            XR_ERROR_VALIDATION_FAILURE,
            "SessionState is not unknown before xrCreateSession");
  session_ = TreatIntegerAsHandle<XrSession>(++next_handle_);
  *session = session_;
  SetSessionState(XR_SESSION_STATE_IDLE);
  if (GetCanCreateSession()) {
    SetSessionState(XR_SESSION_STATE_READY);
  } else {
    SetSessionState(XR_SESSION_STATE_EXITING);
  }
  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::DestroySession(XrSession session) {
  RETURN_IF_XR_FAILED(ValidateSession(session));

#if BUILDFLAG(IS_LINUX)
  // Destroy the images while the session's device is still alive.
  while (!vulkan_images_.empty()) {
    DestroyTextures(vulkan_images_.begin()->first);
  }
#endif

  // Clear the test helper state so that tests can request multiple sessions.
  Reset();

  return XR_SUCCESS;
}

XrSwapchain OpenXrTestHelper::CreateSwapchain(
    const XrSwapchainCreateInfo& create_info) {
  auto swapchain = TreatIntegerAsHandle<XrSwapchain>(++next_handle_);
  swapchains_.emplace(swapchain, create_info);
  return swapchain;
}

XrResult OpenXrTestHelper::DestroySwapchain(XrSwapchain swapchain) {
#if BUILDFLAG(IS_LINUX)
  DestroyTextures(swapchain);
#endif
  return swapchains_.erase(swapchain) ? XR_SUCCESS : XR_ERROR_HANDLE_INVALID;
}

XrInstance OpenXrTestHelper::CreateInstance() {
  return reinterpret_cast<XrInstance>(this);
}

XrResult OpenXrTestHelper::DestroyInstance(XrInstance instance) {
  RETURN_IF_XR_FAILED(ValidateInstance(instance));
  // Though Reset() primarily clears variables relating to being able to create
  // a new session, some tests may instead destroy the device (to simulate a
  // crash or simply removing the headset). It is impossible to keep an active
  // session with a destroyed instance, so this ensures that the test helper is
  // setup to allow a new session to be requested.
  Reset();
  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::GetActionStateFloat(XrAction action,
                                               XrActionStateFloat* data) const {
  RETURN_IF_XR_FAILED(ValidateAction(action));
  const ActionProperties& cur_action_properties = actions_.at(action);
  RETURN_IF(cur_action_properties.type != XR_ACTION_TYPE_FLOAT_INPUT,
            XR_ERROR_ACTION_TYPE_MISMATCH, "XrActionStateFloat type mismatch");
  RETURN_IF(data == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrActionStateFloat is nullptr");
  *data = float_action_states_.at(action);
  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::GetActionStateBoolean(
    XrAction action,
    XrActionStateBoolean* data) const {
  RETURN_IF_XR_FAILED(ValidateAction(action));
  const ActionProperties& cur_action_properties = actions_.at(action);
  RETURN_IF(cur_action_properties.type != XR_ACTION_TYPE_BOOLEAN_INPUT,
            XR_ERROR_ACTION_TYPE_MISMATCH,
            "GetActionStateBoolean type mismatch");
  RETURN_IF(data == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrActionStateBoolean is nullptr");
  *data = boolean_action_states_.at(action);
  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::GetActionStateVector2f(
    XrAction action,
    XrActionStateVector2f* data) const {
  RETURN_IF_XR_FAILED(ValidateAction(action));
  const ActionProperties& cur_action_properties = actions_.at(action);
  RETURN_IF(cur_action_properties.type != XR_ACTION_TYPE_VECTOR2F_INPUT,
            XR_ERROR_ACTION_TYPE_MISMATCH,
            "GetActionStateVector2f type mismatch");
  RETURN_IF(data == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrActionStateVector2f is nullptr");
  *data = v2f_action_states_.at(action);
  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::GetActionStatePose(XrAction action,
                                              XrActionStatePose* data) const {
  RETURN_IF_XR_FAILED(ValidateAction(action));
  const ActionProperties& cur_action_properties = actions_.at(action);
  RETURN_IF(cur_action_properties.type != XR_ACTION_TYPE_POSE_INPUT,
            XR_ERROR_ACTION_TYPE_MISMATCH,
            "GetActionStateVector2f type mismatch");
  RETURN_IF(data == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrActionStatePose is nullptr");
  *data = pose_action_state_.at(action);
  return XR_SUCCESS;
}

XrSpace OpenXrTestHelper::CreateReferenceSpace(XrReferenceSpaceType type) {
  XrSpace cur_space = TreatIntegerAsHandle<XrSpace>(++next_handle_);
  switch (type) {
    case XR_REFERENCE_SPACE_TYPE_VIEW:
      reference_spaces_[cur_space] = kViewReferenceSpacePath;
      break;
    case XR_REFERENCE_SPACE_TYPE_LOCAL:
      reference_spaces_[cur_space] = kLocalReferenceSpacePath;
      break;
    case XR_REFERENCE_SPACE_TYPE_STAGE:
      reference_spaces_[cur_space] = kStageReferenceSpacePath;
      break;
    case XR_REFERENCE_SPACE_TYPE_UNBOUNDED_MSFT:
      reference_spaces_[cur_space] = kUnboundedReferenceSpacePath;
      break;
    default:
      NOTREACHED() << "Unsupported XrReferenceSpaceType: " << type;
  }
  return cur_space;
}

XrResult OpenXrTestHelper::CreateActionSpace(
    const XrActionSpaceCreateInfo& action_space_create_info,
    XrSpace* space) {
  RETURN_IF_XR_FAILED(ValidateActionSpaceCreateInfo(action_space_create_info));
  *space = TreatIntegerAsHandle<XrSpace>(++next_handle_);
  action_spaces_[*space] = action_space_create_info.action;
  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::DestroySpace(XrSpace space) {
  RETURN_IF_XR_FAILED(ValidateSpace(space));
  reference_spaces_.erase(space) || action_spaces_.erase(space);
  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::CreateAction(XrActionSet action_set,
                                        const XrActionCreateInfo& create_info,
                                        XrAction* action) {
  RETURN_IF_XR_FAILED(ValidateActionSet(action_set));
  RETURN_IF_XR_FAILED(ValidateActionSetNotAttached(action_set));
  RETURN_IF_XR_FAILED(ValidateActionCreateInfo(create_info));
  action_names_.emplace(create_info.actionName);
  action_localized_names_.emplace(create_info.localizedActionName);
  // The OpenXR Loader will return an error if the action handle is 0.
  XrAction cur_action = TreatIntegerAsHandle<XrAction>(++next_handle_);
  ActionProperties cur_action_properties;
  cur_action_properties.type = create_info.actionType;
  switch (create_info.actionType) {
    case XR_ACTION_TYPE_FLOAT_INPUT: {
      float_action_states_[cur_action];
      break;
    }
    case XR_ACTION_TYPE_BOOLEAN_INPUT: {
      boolean_action_states_[cur_action];
      break;
    }
    case XR_ACTION_TYPE_VECTOR2F_INPUT: {
      v2f_action_states_[cur_action];
      break;
    }
    case XR_ACTION_TYPE_POSE_INPUT: {
      pose_action_state_[cur_action];
      break;
    }
    default: {
      LOG(ERROR)
          << __FUNCTION__
          << "This type of Action is not supported by test at the moment";
    }
  }

  action_sets_[action_set].push_back(cur_action);
  actions_[cur_action] = cur_action_properties;
  RETURN_IF(action == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrAction is nullptr");
  *action = cur_action;
  return XR_SUCCESS;
}

XrActionSet OpenXrTestHelper::CreateActionSet(
    const XrActionSetCreateInfo& create_info) {
  action_set_names_.emplace(create_info.actionSetName);
  action_set_localized_names_.emplace(create_info.localizedActionSetName);
  // The OpenXR Loader will return an error if the action set handle is 0.
  XrActionSet cur_action_set =
      TreatIntegerAsHandle<XrActionSet>(++next_handle_);
  action_sets_[cur_action_set];
  return cur_action_set;
}

XrResult OpenXrTestHelper::DestroyActionSet(XrActionSet action_set) {
  RETURN_IF_XR_FAILED(ValidateActionSet(action_set));
  action_sets_.erase(action_set);
  return XR_SUCCESS;
}

XrPath OpenXrTestHelper::GetPath(std::string path_string) {
  for (auto it = paths_.begin(); it != paths_.end(); it++) {
    if (it->compare(path_string) == 0) {
      return it - paths_.begin() + 1;
    }
  }
  paths_.emplace_back(path_string);
  // path can't be 0 since 0 is reserved for XR_NULL_HANDLE
  return paths_.size();
}

XrPath OpenXrTestHelper::GetCurrentInteractionProfile() {
  return GetPath(interaction_profile_);
}

XrHandTrackerEXT OpenXrTestHelper::CreateHandTracker(XrHandEXT hand) {
  switch (hand) {
    case XR_HAND_LEFT_EXT:
      DCHECK_EQ(left_hand_, static_cast<XrHandTrackerEXT>(XR_NULL_HANDLE));
      left_hand_ = TreatIntegerAsHandle<XrHandTrackerEXT>(++next_handle_);
      return left_hand_;
    case XR_HAND_RIGHT_EXT:
      DCHECK_EQ(right_hand_, static_cast<XrHandTrackerEXT>(XR_NULL_HANDLE));
      right_hand_ = TreatIntegerAsHandle<XrHandTrackerEXT>(++next_handle_);
      return right_hand_;
    default:
      NOTREACHED();
  }
}

XrResult OpenXrTestHelper::DestroyHandTracker(XrHandTrackerEXT hand_tracker) {
  RETURN_IF_XR_FAILED(ValidateHandTracker(hand_tracker));
  if (left_hand_ == hand_tracker) {
    left_hand_ = XR_NULL_HANDLE;
  } else if (right_hand_ == hand_tracker) {
    right_hand_ = XR_NULL_HANDLE;
  }

  return XR_SUCCESS;
}

device::OpenXrViewConfiguration& OpenXrTestHelper::GetViewConfigInfo(
    XrViewConfigurationType view_config) {
  const auto& primary_config = primary_configs_supported_.find(view_config);
  if (primary_config != primary_configs_supported_.end()) {
    return primary_config->second;
  }

  const auto& secondary_config = secondary_configs_supported_.find(view_config);
  // The view configuration type should have been validated by the caller.
  CHECK(secondary_config != secondary_configs_supported_.end());

  return secondary_config->second;
}

std::vector<XrViewConfigurationType> OpenXrTestHelper::SupportedViewConfigs()
    const {
  std::vector<XrViewConfigurationType> view_configs;
  for (auto& view_config : primary_configs_supported_) {
    view_configs.push_back(view_config.first);
  }
  for (auto& view_config : secondary_configs_supported_) {
    view_configs.push_back(view_config.first);
  }

  return view_configs;
}

XrResult OpenXrTestHelper::GetSecondaryConfigStates(
    uint32_t count,
    XrSecondaryViewConfigurationStateMSFT* raw_states) const {
  // The number of secondary view configurations is the number of total views
  // minus the primary view configuration (there is always exactly one primary
  // config)
  RETURN_IF(count != view_configs_enabled_.size() - 1,
            XR_ERROR_SIZE_INSUFFICIENT,
            "XrSecondaryViewConfigurationFrameStateMSFT "
            "viewConfigurationCount insufficient");

  // SAFETY: Test-only implementation of a C-Style API that thus has to provide
  // arrays as a pointer and a size. The sole callers are our own product/test
  // code.
  auto states = UNSAFE_BUFFERS(base::span(raw_states, count));

  // Start at 1, since the primary view is always added first in BeginSession.
  for (uint32_t i = 1; i < view_configs_enabled_.size(); i++) {
    const device::OpenXrViewConfiguration& view_config =
        secondary_configs_supported_.find(view_configs_enabled_[i])->second;
    states[i - 1] = {XR_TYPE_SECONDARY_VIEW_CONFIGURATION_STATE_MSFT, nullptr,
                     view_config.Type(), view_config.Active()};
  }

  return XR_SUCCESS;
}

XrViewConfigurationType OpenXrTestHelper::PrimaryViewConfig() const {
  return view_configs_enabled_[0];
}

XrResult OpenXrTestHelper::BeginSession(
    const std::vector<XrViewConfigurationType>& view_configs) {
  RETURN_IF(IsSessionRunning(), XR_ERROR_SESSION_RUNNING,
            "Session is already running");
  RETURN_IF(session_state_ != XR_SESSION_STATE_READY,
            XR_ERROR_SESSION_NOT_READY,
            "Session is not XR_ERROR_SESSION_NOT_READY");

  // xrBeginSession in the fake OpenXR runtime should have added the primary
  // view configuration first.
  if (!primary_configs_supported_.contains(view_configs[0])) {
    return XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED;
  }

  // Each xrBeginSession() specifies the view configurations anew, e.g. when the
  // session begins again after the runtime stopped it.
  view_configs_enabled_.clear();
  // Add the primary view configuration first - this assumption is made in other
  // areas of the code.
  view_configs_enabled_.push_back(view_configs[0]);

  // Process the rest of the view configurations, which should all be secondary.
  for (uint32_t i = 1; i < view_configs.size(); i++) {
    if (!secondary_configs_supported_.contains(view_configs[i])) {
      return XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED;
    }

    // Check for additional primary view configuration.
    if (primary_configs_supported_.contains(view_configs[i])) {
      return XR_ERROR_VALIDATION_FAILURE;
    }

    // Check for duplicates.
    if (std::ranges::contains(view_configs_enabled_, view_configs[i])) {
      return XR_ERROR_VALIDATION_FAILURE;
    }

    view_configs_enabled_.push_back(view_configs[i]);
  }

  SetSessionState(XR_SESSION_STATE_FOCUSED);
  return XR_SUCCESS;
}

void OpenXrTestHelper::StopSession(
    std::optional<XrSessionState> state_after_end) {
  state_after_end_ = state_after_end;
  SetSessionState(XR_SESSION_STATE_STOPPING);
}

void OpenXrTestHelper::MakeSessionReady() {
  if (session_state_ == XR_SESSION_STATE_STOPPING) {
    state_after_end_ = XR_SESSION_STATE_READY;
    return;
  }
  CHECK_EQ(session_state_, XR_SESSION_STATE_IDLE);
  SetSessionState(XR_SESSION_STATE_READY);
}

XrResult OpenXrTestHelper::EndSession() {
  // Per OpenXR 1.0 spec: "An application can only call xrEndSession when the
  // session is in the XR_SESSION_STATE_STOPPING state"
  RETURN_IF(session_state_ != XR_SESSION_STATE_STOPPING,
            XR_ERROR_SESSION_NOT_STOPPING,
            "Session state is not XR_ERROR_SESSION_NOT_STOPPING");
  SetSessionState(XR_SESSION_STATE_IDLE);
  if (state_after_end_) {
    SetSessionState(*state_after_end_);
  }
  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::BeginFrame() {
  if (!IsSessionRunning()) {
    return XR_ERROR_SESSION_NOT_RUNNING;
  }

  if (frame_begin_) {
    return XR_FRAME_DISCARDED;
  }
  frame_begin_ = true;
  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::EndFrame() {
  if (!IsSessionRunning()) {
    return XR_ERROR_SESSION_NOT_RUNNING;
  }

  if (!frame_begin_) {
    return XR_ERROR_CALL_ORDER_INVALID;
  }

  frame_begin_ = false;

  ++frame_count_;
  if (frame_count_ % 10 == 0 && view_configs_enabled_.size() > 1) {
    // Flip the active state of all secondary views every 10 frames
    for (uint32_t i = 1; i < view_configs_enabled_.size(); i++) {
      device::OpenXrViewConfiguration& view_config =
          secondary_configs_supported_.find(view_configs_enabled_[i])->second;
      view_config.SetActive(!view_config.Active());
    }

    // Re-create the D3D textures, since adding or removing a view will change
    // the width and height of the overall texture.
    ReinitializeTextures();
  }

  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::BindActionAndPath(XrPath interaction_profile_path,
                                             XrActionSuggestedBinding binding) {
  ActionProperties& current_action = actions_[binding.action];
  current_action.profile_binding_map[interaction_profile_path] =
      binding.binding;
  return XR_SUCCESS;
}

void OpenXrTestHelper::AddDimensions(
    const device::OpenXrViewConfiguration& view_config,
    uint32_t& width,
    uint32_t& height) const {
  const std::vector<device::OpenXrViewProperties>& views =
      view_config.Properties();
  for (const device::OpenXrViewProperties& view : views) {
    width += view.Width();
    height = std::max(height, view.Height());
  }
}

void OpenXrTestHelper::ReinitializeTextures() {
#if BUILDFLAG(IS_WIN)
  DCHECK(d3d_device_);
#endif

  uint32_t total_width = 0;
  uint32_t total_height = 0;

  // The first view config in the enabled list should always be the primary
  // view configuration.
  const auto primary =
      primary_configs_supported_.find(view_configs_enabled_[0]);
  CHECK(primary != primary_configs_supported_.end());
  AddDimensions(primary->second, total_width, total_height);

  // Add secondary views
  for (uint32_t i = 1; i < view_configs_enabled_.size(); i++) {
    // There shouldn't be any more primary views enabled.
    DCHECK(primary_configs_supported_.find(view_configs_enabled_[i]) ==
           primary_configs_supported_.end());
    const auto secondary =
        secondary_configs_supported_.find(view_configs_enabled_[i]);
    CHECK(secondary != secondary_configs_supported_.end());
    if (secondary->second.Active()) {
      AddDimensions(secondary->second, total_width, total_height);
    }
  }

#if BUILDFLAG(IS_WIN)
  CreateTextures(total_width, total_height);
#endif
}

#if BUILDFLAG(IS_WIN)
void OpenXrTestHelper::CreateTextures(uint32_t width, uint32_t height) {
  DCHECK(d3d_device_);
  textures_arr_.clear();

  D3D11_TEXTURE2D_DESC desc{};
  desc.Width = width;
  desc.Height = height;
  desc.MipLevels = 1;
  desc.ArraySize = 1;
  desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Usage = D3D11_USAGE_DEFAULT;
  desc.BindFlags = D3D11_BIND_RENDER_TARGET;

  for (uint32_t i = 0; i < kMinSwapchainBuffering; i++) {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    HRESULT hr = d3d_device_->CreateTexture2D(&desc, nullptr, &texture);
    DCHECK_EQ(hr, S_OK) << " hex value:" << std::hex << hr;

    textures_arr_.push_back(texture);
  }
}
#elif BUILDFLAG(IS_ANDROID)
void OpenXrTestHelper::CreateTextures(XrSwapchain swapchain) {
  DCHECK(swapchains_.contains(swapchain));

  // Assume the first layer is projection layer for now.
  auto& textures = opengl_es_textures_arrays_[swapchain];
  textures.clear();
  if (kMinSwapchainBuffering == 0) {
    return;
  }

  textures.resize(kMinSwapchainBuffering);
  glGenTextures(kMinSwapchainBuffering, textures.data());

  const auto& swapchain_info = swapchains_[swapchain];
  const bool is_cube = swapchain_info.faceCount == 6;
  const bool is_array = swapchain_info.arraySize > 1;
  for (GLuint texture_id : textures) {
    // Allocate storage for the texture.
    if (is_cube) {
      glBindTexture(GL_TEXTURE_CUBE_MAP, texture_id);
      for (unsigned int i = 0; i < 6; i++) {
        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + i, 0, kSwapchainFormat,
                     swapchain_info.width, swapchain_info.height, 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, nullptr);
      }
    } else if (is_array) {
      glBindTexture(GL_TEXTURE_2D_ARRAY, texture_id);
      glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, kSwapchainFormat,
                   swapchain_info.width, swapchain_info.height,
                   swapchain_info.arraySize, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                   nullptr);
    } else {
      glBindTexture(GL_TEXTURE_2D, texture_id);
      glTexImage2D(GL_TEXTURE_2D, 0, kSwapchainFormat, swapchain_info.width,
                   swapchain_info.height, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                   nullptr);
    }
  }
  // Unbind the last texture.
  if (is_cube) {
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
  } else if (is_array) {
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
  } else {
    glBindTexture(GL_TEXTURE_2D, 0);
  }
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN)
void OpenXrTestHelper::SetD3DDevice(ID3D11Device* d3d_device) {
  DCHECK_EQ(d3d_device_, nullptr);
  DCHECK_NE(d3d_device, nullptr);
  d3d_device_ = d3d_device;

  // The device is set when the session is created. However, the view
  // configurations to enable are not specified until a session begins, so we
  // should use the default primary dimensions to create the textures. The width
  // is multiplied by 2 because WebXR uses a single double wide texture.
  CreateTextures(kPrimaryViewDimension * 2, kPrimaryViewDimension);
}
#elif BUILDFLAG(IS_ANDROID)
void OpenXrTestHelper::SetOpenGLESInfo(EGLDisplay display, EGLContext context) {
  // We don't seem to need to use these, but let's verify that we're passed in
  // a valid display/context.
  DCHECK_NE(display, EGL_NO_DISPLAY);
  DCHECK_NE(context, EGL_NO_CONTEXT);
}
#elif BUILDFLAG(IS_LINUX)
void OpenXrTestHelper::SetVulkanGetInstanceProcAddr(
    PFN_vkGetInstanceProcAddr proc_addr) {
  DCHECK(proc_addr);
  vulkan_get_instance_proc_addr_ = proc_addr;
}

void OpenXrTestHelper::SetVulkanInstance(VkInstance vk_instance) {
  DCHECK_NE(vk_instance, VK_NULL_HANDLE);
  vulkan_instance_ = vk_instance;
}

PFN_vkGetInstanceProcAddr OpenXrTestHelper::GetVulkanGetInstanceProcAddr()
    const {
  return vulkan_get_instance_proc_addr_;
}

VkInstance OpenXrTestHelper::GetVulkanInstance() const {
  return vulkan_instance_;
}

OpenXrTestHelper::VulkanSwapchainImages::VulkanSwapchainImages() = default;
OpenXrTestHelper::VulkanSwapchainImages::~VulkanSwapchainImages() = default;
OpenXrTestHelper::VulkanSwapchainImages::VulkanSwapchainImages(
    VulkanSwapchainImages&&) = default;
OpenXrTestHelper::VulkanSwapchainImages&
OpenXrTestHelper::VulkanSwapchainImages::operator=(VulkanSwapchainImages&&) =
    default;

void OpenXrTestHelper::SetVulkanDevice(VkPhysicalDevice physical_device,
                                       VkDevice device,
                                       uint32_t queue_family_index,
                                       uint32_t queue_index) {
  vulkan_physical_device_ = physical_device;
  vulkan_device_ = device;
  vulkan_queue_family_index_ = queue_family_index;
  vulkan_queue_index_ = queue_index;

  vulkan_functions_ = std::make_unique<VulkanFunctions>();
#define LOAD_VULKAN_FUNCTION(name)                              \
  vulkan_functions_->name = reinterpret_cast<PFN_##name>(       \
      vulkan_get_instance_proc_addr_(vulkan_instance_, #name)); \
  CHECK(vulkan_functions_->name) << #name;
  FAKE_RUNTIME_VULKAN_FUNCTIONS(LOAD_VULKAN_FUNCTION)
#undef LOAD_VULKAN_FUNCTION
}

const std::vector<VkImage>& OpenXrTestHelper::GetSwapchainImages(
    XrSwapchain swapchain) {
  if (!vulkan_images_.contains(swapchain)) {
    CreateTextures(swapchain);
  }
  return vulkan_images_[swapchain].images;
}

void OpenXrTestHelper::CreateTextures(XrSwapchain swapchain) {
  DCHECK(swapchains_.contains(swapchain));
  DCHECK_NE(vulkan_device_, VK_NULL_HANDLE);
  const XrSwapchainCreateInfo& info = swapchains_[swapchain];
  VulkanSwapchainImages& images = vulkan_images_[swapchain];
  images.format = static_cast<VkFormat>(info.format);

  const VulkanFunctions* vk = vulkan_functions_.get();
  VkPhysicalDeviceMemoryProperties memory_properties;
  vk->vkGetPhysicalDeviceMemoryProperties(vulkan_physical_device_,
                                          &memory_properties);

  VkImageCreateInfo image_info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  image_info.flags =
      info.faceCount == 6 ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0;
  image_info.imageType = VK_IMAGE_TYPE_2D;
  image_info.format = images.format;
  image_info.extent = {info.width, info.height, 1};
  image_info.mipLevels = 1;
  image_info.arrayLayers = info.arraySize * info.faceCount;
  image_info.samples = VK_SAMPLE_COUNT_1_BIT;
  image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
  image_info.usage =
      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
      VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

  for (uint32_t i = 0; i < kMinSwapchainBuffering; i++) {
    VkImage image = VK_NULL_HANDLE;
    CHECK_EQ(vk->vkCreateImage(vulkan_device_, &image_info, nullptr, &image),
             VK_SUCCESS);
    VkMemoryRequirements requirements;
    vk->vkGetImageMemoryRequirements(vulkan_device_, image, &requirements);
    VkMemoryAllocateInfo allocate_info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocate_info.allocationSize = requirements.size;
    allocate_info.memoryTypeIndex = memory_properties.memoryTypeCount;
    for (uint32_t type = 0; type < memory_properties.memoryTypeCount; type++) {
      if (requirements.memoryTypeBits & (1u << type)) {
        allocate_info.memoryTypeIndex = type;
        break;
      }
    }
    CHECK_LT(allocate_info.memoryTypeIndex, memory_properties.memoryTypeCount);
    VkDeviceMemory memory = VK_NULL_HANDLE;
    CHECK_EQ(
        vk->vkAllocateMemory(vulkan_device_, &allocate_info, nullptr, &memory),
        VK_SUCCESS);
    CHECK_EQ(vk->vkBindImageMemory(vulkan_device_, image, memory, 0),
             VK_SUCCESS);
    images.images.push_back(image);
    images.memories.push_back(memory);
  }
}

void OpenXrTestHelper::DestroyTextures(XrSwapchain swapchain) {
  auto it = vulkan_images_.find(swapchain);
  if (it == vulkan_images_.end()) {
    return;
  }
  const VulkanFunctions* vk = vulkan_functions_.get();
  for (VkImage image : it->second.images) {
    vk->vkDestroyImage(vulkan_device_, image, nullptr);
  }
  for (VkDeviceMemory memory : it->second.memories) {
    vk->vkFreeMemory(vulkan_device_, memory, nullptr);
  }
  vulkan_images_.erase(it);
  acquired_swapchain_textures_.erase(swapchain);
  released_swapchain_textures_.erase(swapchain);
}

void OpenXrTestHelper::CopyTextureDataIntoFrameData(
    const XrSwapchainSubImage& sub_image,
    device::ViewData& data) {
  GetSwapchainImages(sub_image.swapchain);
  const VulkanSwapchainImages& images = vulkan_images_[sub_image.swapchain];
  VkImage image =
      images.images[released_swapchain_textures_[sub_image.swapchain]];
  const VulkanFunctions* vk = vulkan_functions_.get();

  // Copy the sub image's first pixel into a host-visible buffer. The client
  // finished its writes and left the image in COLOR_ATTACHMENT_OPTIMAL.
  VkBufferCreateInfo buffer_info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  buffer_info.size = 4;
  buffer_info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  VkBuffer buffer = VK_NULL_HANDLE;
  CHECK_EQ(vk->vkCreateBuffer(vulkan_device_, &buffer_info, nullptr, &buffer),
           VK_SUCCESS);
  VkMemoryRequirements requirements;
  vk->vkGetBufferMemoryRequirements(vulkan_device_, buffer, &requirements);
  VkPhysicalDeviceMemoryProperties memory_properties;
  vk->vkGetPhysicalDeviceMemoryProperties(vulkan_physical_device_,
                                          &memory_properties);
  constexpr VkMemoryPropertyFlags kHostVisible =
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
      VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  VkMemoryAllocateInfo allocate_info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  allocate_info.allocationSize = requirements.size;
  allocate_info.memoryTypeIndex = memory_properties.memoryTypeCount;
  auto memory_types = base::span(memory_properties.memoryTypes)
                          .first(memory_properties.memoryTypeCount);
  for (uint32_t type = 0; type < memory_types.size(); type++) {
    if ((requirements.memoryTypeBits & (1u << type)) &&
        (memory_types[type].propertyFlags & kHostVisible) == kHostVisible) {
      allocate_info.memoryTypeIndex = type;
      break;
    }
  }
  CHECK_LT(allocate_info.memoryTypeIndex, memory_properties.memoryTypeCount);
  VkDeviceMemory memory = VK_NULL_HANDLE;
  CHECK_EQ(
      vk->vkAllocateMemory(vulkan_device_, &allocate_info, nullptr, &memory),
      VK_SUCCESS);
  CHECK_EQ(vk->vkBindBufferMemory(vulkan_device_, buffer, memory, 0),
           VK_SUCCESS);

  VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  pool_info.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
  pool_info.queueFamilyIndex = vulkan_queue_family_index_;
  VkCommandPool pool = VK_NULL_HANDLE;
  CHECK_EQ(vk->vkCreateCommandPool(vulkan_device_, &pool_info, nullptr, &pool),
           VK_SUCCESS);
  VkCommandBufferAllocateInfo command_info{
      VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  command_info.commandPool = pool;
  command_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  command_info.commandBufferCount = 1;
  VkCommandBuffer command_buffer = VK_NULL_HANDLE;
  CHECK_EQ(vk->vkAllocateCommandBuffers(vulkan_device_, &command_info,
                                        &command_buffer),
           VK_SUCCESS);

  VkCommandBufferBeginInfo begin_info{
      VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  vk->vkBeginCommandBuffer(command_buffer, &begin_info);
  VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  barrier.srcAccessMask =
      VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
  barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
  barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
  barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.image = image;
  barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1,
                              sub_image.imageArrayIndex, 1};
  vk->vkCmdPipelineBarrier(command_buffer, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                           VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                           nullptr, 1, &barrier);
  VkBufferImageCopy region{};
  region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0,
                             sub_image.imageArrayIndex, 1};
  region.imageOffset = {sub_image.imageRect.offset.x,
                        sub_image.imageRect.offset.y, 0};
  region.imageExtent = {1, 1, 1};
  vk->vkCmdCopyImageToBuffer(command_buffer, image,
                             VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1,
                             &region);
  barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
  barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
  barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  vk->vkCmdPipelineBarrier(command_buffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
                           VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0,
                           nullptr, 1, &barrier);
  vk->vkEndCommandBuffer(command_buffer);

  VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  VkFence fence = VK_NULL_HANDLE;
  CHECK_EQ(vk->vkCreateFence(vulkan_device_, &fence_info, nullptr, &fence),
           VK_SUCCESS);
  VkQueue queue = VK_NULL_HANDLE;
  vk->vkGetDeviceQueue(vulkan_device_, vulkan_queue_family_index_,
                       vulkan_queue_index_, &queue);
  VkSubmitInfo submit_info{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  submit_info.commandBufferCount = 1;
  submit_info.pCommandBuffers = &command_buffer;
  CHECK_EQ(vk->vkQueueSubmit(queue, 1, &submit_info, fence), VK_SUCCESS);
  CHECK_EQ(vk->vkWaitForFences(vulkan_device_, 1, &fence, VK_TRUE, UINT64_MAX),
           VK_SUCCESS);

  void* mapped = nullptr;
  CHECK_EQ(vk->vkMapMemory(vulkan_device_, memory, 0, 4, 0, &mapped),
           VK_SUCCESS);
  // SAFETY: vkMapMemory mapped the 4 bytes of the buffer.
  auto pixel =
      UNSAFE_BUFFERS(base::span(static_cast<const uint8_t*>(mapped), 4u));
  const bool bgra = images.format == VK_FORMAT_B8G8R8A8_SRGB ||
                    images.format == VK_FORMAT_B8G8R8A8_UNORM;
  data.color = bgra ? SkColorSetARGB(pixel[3], pixel[2], pixel[1], pixel[0])
                    : GetFirstColor(pixel);
  vk->vkUnmapMemory(vulkan_device_, memory);

  vk->vkDestroyFence(vulkan_device_, fence, nullptr);
  vk->vkDestroyCommandPool(vulkan_device_, pool, nullptr);
  vk->vkDestroyBuffer(vulkan_device_, buffer, nullptr);
  vk->vkFreeMemory(vulkan_device_, memory, nullptr);
}
#endif

XrResult OpenXrTestHelper::AttachActionSets(
    const XrSessionActionSetsAttachInfo& attach_info) {
  RETURN_IF(attach_info.type != XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO,
            XR_ERROR_VALIDATION_FAILURE,
            "XrSessionActionSetsAttachInfo type invalid");
  RETURN_IF(attach_info.next != nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrSessionActionSetsAttachInfo next is not nullptr");
  if (attached_action_sets_.size() != 0) {
    return XR_ERROR_ACTIONSETS_ALREADY_ATTACHED;
  }

  // SAFETY: Test-only implementation of a C-Style API that thus has to provide
  // arrays as a pointer and a size. The sole callers are our own product/test
  // code.
  auto action_sets = UNSAFE_BUFFERS(
      base::span(attach_info.actionSets, attach_info.countActionSets));

  for (XrActionSet action_set : action_sets) {
    RETURN_IF_XR_FAILED(ValidateActionSet(action_set));
    attached_action_sets_[action_set] = action_sets_[action_set];
  }

  return XR_SUCCESS;
}

uint32_t OpenXrTestHelper::AttachedActionSetsSize() const {
  return attached_action_sets_.size();
}

XrResult OpenXrTestHelper::SyncActionData(XrActionSet action_set) {
  RETURN_IF_XR_FAILED(ValidateActionSet(action_set));
  RETURN_IF(ValidateActionSetNotAttached(action_set) !=
                XR_ERROR_ACTIONSETS_ALREADY_ATTACHED,
            XR_ERROR_ACTIONSET_NOT_ATTACHED,
            "XrActionSet has to be attached to the session before sync");
  const std::vector<XrAction>& actions = action_sets_[action_set];
  for (uint32_t i = 0; i < actions.size(); i++) {
    RETURN_IF_XR_FAILED(UpdateAction(actions[i]));
  }
  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::UpdateAction(XrAction action) {
  RETURN_IF_XR_FAILED(ValidateAction(action));
  ActionProperties& cur_action_properties = actions_[action];
  XrPath interaction_profile_path = GetPath(interaction_profile_);

  if (cur_action_properties.profile_binding_map.count(
          interaction_profile_path) == 0) {
    // Only update actions that have binding for current interaction_profile_
    return XR_SUCCESS;
  }

  XrPath action_path =
      cur_action_properties.profile_binding_map[interaction_profile_path];
  std::string path_string = PathToString(action_path);

  bool support_path =
      PathContainsString(path_string, "/user/hand/left/input") ||
      PathContainsString(path_string, "/user/hand/right/input");
  RETURN_IF_FALSE(
      support_path, XR_ERROR_VALIDATION_FAILURE,
      "UpdateAction this action has a path that is not supported by test now");

  device::ControllerFrameData data = GetControllerDataFromPath(path_string);
  const device::mojom::GamepadPtr& gamepad = data.gamepad;

  switch (cur_action_properties.type) {
    case XR_ACTION_TYPE_FLOAT_INPUT: {
      device::XrButtonId button_id = device::XrButtonId::kMax;
      if (PathContainsString(path_string, "/squeeze") ||
          PathContainsString(path_string, "/grasp_ext")) {
        button_id = device::XrButtonId::kGrip;
      } else if (PathContainsString(path_string, "/trigger") ||
                 PathContainsString(path_string, "/force") ||
                 PathContainsString(path_string, "/value") ||
                 PathContainsString(path_string, "/pinch_ext")) {
        button_id = device::XrButtonId::kAxisTrigger;
      } else {
        NOTREACHED() << "Found path with unsupported float action: "
                     << path_string;
      }

      float_action_states_[action].isActive = data.is_valid;
      float_action_states_[action].currentState = 0.0f;
      if (gamepad && data.is_valid) {
        if (const auto* button =
                device::GetGamepadButton(gamepad.get(), button_id)) {
          float_action_states_[action].currentState =
              static_cast<float>(button->value);
        }
      }
      break;
    }
    case XR_ACTION_TYPE_BOOLEAN_INPUT: {
      device::XrButtonId button_id = device::XrButtonId::kMax;
      if (PathContainsString(path_string, "/trigger/") ||
          PathContainsString(path_string, "/select/") ||
          PathContainsString(path_string, "/pinch_ext/")) {
        button_id = device::XrButtonId::kAxisTrigger;
      } else if (PathContainsString(path_string, "/squeeze/") ||
                 PathContainsString(path_string, "/grasp_ext/")) {
        button_id = device::XrButtonId::kGrip;
      } else if (PathContainsString(path_string, "/trackpad/")) {
        button_id = device::XrButtonId::kAxisTrackpad;
      } else if (PathContainsString(path_string, "/thumbstick/")) {
        button_id = device::XrButtonId::kAxisThumbstick;
      } else if (PathContainsString(path_string, "/a/") ||
                 PathContainsString(path_string, "/x/")) {
        button_id = device::XrButtonId::kA;
      } else if (PathContainsString(path_string, "/b/") ||
                 PathContainsString(path_string, "/y/")) {
        button_id = device::XrButtonId::kB;
      } else if (PathContainsString(path_string, "/menu/")) {
        button_id = device::XrButtonId::kMenu;
      } else if (PathContainsString(path_string, "/thumbrest/") ||
                 PathContainsString(path_string, "/shoulder/")) {
        button_id = device::XrButtonId::kThumbRest;
      } else {
        NOTREACHED() << "Unrecognized boolean button: " << path_string;
      }

      boolean_action_states_[action].isActive = data.is_valid;
      const auto* button = device::GetGamepadButton(gamepad.get(), button_id);
      bool button_supported = data.is_valid && (button != nullptr);

      if (PathContainsString(path_string, "/value") ||
          PathContainsString(path_string, "/click")) {
        boolean_action_states_[action].currentState =
            button_supported && button->pressed;
      } else if (PathContainsString(path_string, "/touch")) {
        boolean_action_states_[action].currentState =
            button_supported && button->touched;
      } else {
        NOTREACHED() << "Boolean actions only supports path string ends with "
                        "value, click, or touch: "
                     << path_string;
      }
      break;
    }
    case XR_ACTION_TYPE_VECTOR2F_INPUT: {
      device::XrButtonId button_id;
      if (PathContainsString(path_string, "/trackpad")) {
        button_id = device::XrButtonId::kAxisTrackpad;
      } else if (PathContainsString(path_string, "/thumbstick")) {
        button_id = device::XrButtonId::kAxisThumbstick;
      } else {
        NOTREACHED()
            << "Path is " << path_string
            << " But only Trackpad and thumbstick has 2d vector action";
      }

      auto axis_start = device::GamepadAxisStartIndexFromButtonId(button_id);
      auto required_size =
          device::RequiredGamepadAxesSizeFromButtonId(button_id);
      CHECK(axis_start && required_size);

      v2f_action_states_[action].isActive = data.is_valid;
      v2f_action_states_[action].currentState = {0.0f, 0.0f};

      if (gamepad && data.is_valid && gamepad->axes.size() >= *required_size) {
        v2f_action_states_[action].currentState.x =
            static_cast<float>(gamepad->axes[*axis_start]);
        // We have to negate y because WebXR has different direction for y
        // than OpenXR.
        v2f_action_states_[action].currentState.y =
            static_cast<float>(-gamepad->axes[*axis_start + 1]);
      }
      break;
    }
    case XR_ACTION_TYPE_POSE_INPUT: {
      pose_action_state_[action].isActive = data.is_valid;
      break;
    }
    default: {
      RETURN_IF_FALSE(false, XR_ERROR_VALIDATION_FAILURE,
                      "UpdateAction does not support this type of action");
      break;
    }
  }

  return XR_SUCCESS;
}

void OpenXrTestHelper::SetSessionState(XrSessionState state) {
  session_state_ = state;
  XrEventDataBuffer event_data;
  XrEventDataSessionStateChanged* event_data_ptr =
      reinterpret_cast<XrEventDataSessionStateChanged*>(&event_data);

  event_data_ptr->type = XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED;
  event_data_ptr->session = session_;
  event_data_ptr->state = session_state_;
  event_data_ptr->time = next_predicted_display_time_;

  event_queue_.push(event_data);
}

XrResult OpenXrTestHelper::PollEvent(XrEventDataBuffer* event_data) {
  RETURN_IF(event_data == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrEventDataBuffer is nullptr");
  RETURN_IF_FALSE(event_data->type == XR_TYPE_EVENT_DATA_BUFFER,
                  XR_ERROR_VALIDATION_FAILURE,
                  "xrPollEvent event_data type invalid");
  UpdateEventQueue();
  if (!event_queue_.empty()) {
    *event_data = event_queue_.front();
    event_queue_.pop();
    return XR_SUCCESS;
  }

  return XR_EVENT_UNAVAILABLE;
}

XrResult OpenXrTestHelper::RequestDisplayRefreshRate(float rate) {
  RETURN_IF_FALSE(std::ranges::contains(kDisplayRefreshRates, rate),
                  XR_ERROR_DISPLAY_REFRESH_RATE_UNSUPPORTED_FB,
                  "xrRequestDisplayRefreshRateFB rate is not supported");
  if (rate == display_refresh_rate_) {
    return XR_SUCCESS;
  }

  XrEventDataBuffer event_data;
  XrEventDataDisplayRefreshRateChangedFB* event_data_ptr =
      reinterpret_cast<XrEventDataDisplayRefreshRateChangedFB*>(&event_data);
  event_data_ptr->type = XR_TYPE_EVENT_DATA_DISPLAY_REFRESH_RATE_CHANGED_FB;
  event_data_ptr->next = nullptr;
  event_data_ptr->fromDisplayRefreshRate = display_refresh_rate_;
  event_data_ptr->toDisplayRefreshRate = rate;
  event_queue_.push(event_data);

  display_refresh_rate_ = rate;
  return XR_SUCCESS;
}

#if BUILDFLAG(IS_WIN)
const std::vector<Microsoft::WRL::ComPtr<ID3D11Texture2D>>&
OpenXrTestHelper::GetSwapchainTextures() const {
  return textures_arr_;
}
#elif BUILDFLAG(IS_ANDROID)
const std::vector<uint32_t>& OpenXrTestHelper::GetSwapchainTextureIDs(
    XrSwapchain swapchain) {
  if (!opengl_es_textures_arrays_.contains(swapchain)) {
    CreateTextures(swapchain);
  }
  return opengl_es_textures_arrays_[swapchain];
}
#endif

uint32_t OpenXrTestHelper::NextSwapchainImageIndex(XrSwapchain swapchain) {
#if BUILDFLAG(IS_WIN)
  acquired_swapchain_texture_ =
      (acquired_swapchain_texture_ + 1) % textures_arr_.size();
  return acquired_swapchain_texture_;
#elif BUILDFLAG(IS_ANDROID)
  acquired_swapchain_textures_[swapchain] =
      (acquired_swapchain_textures_[swapchain] + 1) %
      opengl_es_textures_arrays_[swapchain].size();
  return acquired_swapchain_textures_[swapchain];
#elif BUILDFLAG(IS_LINUX)
  acquired_swapchain_textures_[swapchain] =
      (acquired_swapchain_textures_[swapchain] + 1) %
      GetSwapchainImages(swapchain).size();
  return acquired_swapchain_textures_[swapchain];
#else
  return 0;
#endif
}

XrResult OpenXrTestHelper::ReleaseSwapchainImage(XrSwapchain swapchain) {
  RETURN_IF_XR_FAILED(ValidateSwapchain(swapchain));
#if BUILDFLAG(IS_WIN)
  released_swapchain_texture_ = acquired_swapchain_texture_;
#elif BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
  released_swapchain_textures_[swapchain] =
      acquired_swapchain_textures_[swapchain];
#endif
  return XR_SUCCESS;
}

XrTime OpenXrTestHelper::NextPredictedDisplayTime() {
  return ++next_predicted_display_time_;
}

void OpenXrTestHelper::UpdateEventQueue() {
  if (auto test_hook = GetTestHook(); test_hook) {
    mojo::ScopedAllowSyncCallForTesting scoped_allow_sync;
    device_test::mojom::EventDataPtr data;
    do {
      if (!test_hook->WaitGetEventData(&data) || !data) {
        break;
      }
      if (data->type == device_test::mojom::EventType::kSessionLost) {
        StopSession(XR_SESSION_STATE_EXITING);
      } else if (data->type == device_test::mojom::EventType::kSessionStopped) {
        StopSession(/*state_after_end=*/std::nullopt);
      } else if (data->type == device_test::mojom::EventType::kSessionReady) {
        MakeSessionReady();
      } else if (data->type ==
                 device_test::mojom::EventType::kVisibilityVisibleBlurred) {
        // WebXR Visible-Blurred map to OpenXR Visible
        SetSessionState(XR_SESSION_STATE_VISIBLE);
      } else if (data->type == device_test::mojom::EventType::kInstanceLost) {
        XrEventDataBuffer event_data = {
            XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING};
        event_queue_.push(event_data);
      } else if (data->type ==
                 device_test::mojom::EventType::kInteractionProfileChanged) {
        UpdateInteractionProfile(data->interaction_profile);
        XrEventDataBuffer event_data;
        XrEventDataInteractionProfileChanged* interaction_profile_changed =
            reinterpret_cast<XrEventDataInteractionProfileChanged*>(
                &event_data);
        interaction_profile_changed->type =
            XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED;
        interaction_profile_changed->session = session_;
        event_queue_.push(event_data);
      } else if (data->type != device_test::mojom::EventType::kNoEvent) {
        NOTREACHED() << "Event changed event type not implemented for test";
      }
    } while (data && data->type != device_test::mojom::EventType::kNoEvent);
  }
}

std::optional<gfx::Transform> OpenXrTestHelper::GetPose() {
  base::AutoLock lock(lock_);
  return presenting_pose_;
}

std::optional<device::DeviceConfig> OpenXrTestHelper::GetDeviceConfig() {
  if (auto test_hook = GetTestHook(); test_hook) {
    mojo::ScopedAllowSyncCallForTesting scoped_allow_sync;
    device::DeviceConfig config;
    if (test_hook->WaitGetDeviceConfig(&config)) {
      return config;
    }
  }
  return std::nullopt;
}

bool OpenXrTestHelper::GetCanCreateSession() {
  if (auto test_hook = GetTestHook(); test_hook) {
    mojo::ScopedAllowSyncCallForTesting scoped_allow_sync;
    bool can_create_session = true;
    if (test_hook->WaitGetCanCreateSession(&can_create_session)) {
      return can_create_session;
    }
  }

  // In the absence of a test hook telling us that we can't create a session;
  // assume that we can, as there's enough of a default implementation to do so.
  return true;
}

device::ControllerFrameData OpenXrTestHelper::GetControllerDataFromPath(
    std::string path_string) const {
  device::mojom::XRHandedness handedness;
  if (PathContainsString(path_string, "/user/hand/left/")) {
    handedness = device::mojom::XRHandedness::LEFT;
  } else if (PathContainsString(path_string, "/user/hand/right/")) {
    handedness = device::mojom::XRHandedness::RIGHT;
  } else {
    NOTREACHED()
        << "Currently Path should belong to either left or right, received: "
        << path_string;
  }
  device::ControllerFrameData data;
  for (const auto& controller : controllers_) {
    if (controller.handedness == handedness) {
      data = controller;
      if (controller.is_valid) {
        break;
      }
    }
  }
  return data;
}

bool OpenXrTestHelper::IsSessionRunning() const {
  // Per the OpenXR spec, a session runs from xrBeginSession() until
  // xrEndSession(), so the app can still finish a frame while STOPPING.
  return session_state_ == XR_SESSION_STATE_SYNCHRONIZED ||
         session_state_ == XR_SESSION_STATE_VISIBLE ||
         session_state_ == XR_SESSION_STATE_FOCUSED ||
         session_state_ == XR_SESSION_STATE_STOPPING;
}

void OpenXrTestHelper::UpdateInteractionProfile(
    device::mojom::OpenXrInteractionProfileType type) {
  switch (type) {
    case device::mojom::OpenXrInteractionProfileType::kMicrosoftMotion:
      interaction_profile_ = device::kMicrosoftMotionInteractionProfilePath;
      break;
    case device::mojom::OpenXrInteractionProfileType::kKHRSimple:
      interaction_profile_ = device::kKHRSimpleInteractionProfilePath;
      break;
    case device::mojom::OpenXrInteractionProfileType::kOculusTouch:
      interaction_profile_ = device::kOculusTouchInteractionProfilePath;
      break;
    case device::mojom::OpenXrInteractionProfileType::kValveIndex:
      interaction_profile_ = device::kValveIndexInteractionProfilePath;
      break;
    case device::mojom::OpenXrInteractionProfileType::kHTCVive:
      interaction_profile_ = device::kHTCViveInteractionProfilePath;
      break;
    case device::mojom::OpenXrInteractionProfileType::kSamsungOdyssey:
      interaction_profile_ = device::kSamsungOdysseyInteractionProfilePath;
      break;
    case device::mojom::OpenXrInteractionProfileType::kHPReverbG2:
      interaction_profile_ = device::kHPReverbG2InteractionProfilePath;
      break;
    case device::mojom::OpenXrInteractionProfileType::kHandSelectGrasp:
      interaction_profile_ = device::kHandSelectGraspInteractionProfilePath;
      break;
    case device::mojom::OpenXrInteractionProfileType::kViveCosmos:
      interaction_profile_ = device::kHTCViveCosmosInteractionProfilePath;
      break;
    case device::mojom::OpenXrInteractionProfileType::kExtHand:
      interaction_profile_ = device::kExtHandInteractionProfilePath;
      break;
    case device::mojom::OpenXrInteractionProfileType::kMetaTouchPlus:
      interaction_profile_ = device::kMetaTouchPlusInteractionProfilePath;
      break;
    case device::mojom::OpenXrInteractionProfileType::kMetaTouchPro:
      interaction_profile_ = device::kMetaTouchProInteractionProfilePath;
      break;
    case device::mojom::OpenXrInteractionProfileType::kInvalid:
    case device::mojom::OpenXrInteractionProfileType::kMetaHandAim:
      NOTREACHED() << "Invalid EventData interaction_profile type";
  }
}

void OpenXrTestHelper::LocateJoints(
    XrHandTrackerEXT hand_tracker,
    const XrHandJointsLocateInfoEXT* locate_info,
    XrHandJointLocationsEXT* locations) {
  DCHECK_NE(locations, nullptr);
  locations->isActive = false;
  std::string controller_string =
      left_hand_ == hand_tracker ? "/user/hand/left/" : "/user/hand/right/";
  const auto& controller =
      GetControllerDataFromPath(std::move(controller_string));
  if (!controller.hand_data) {
    return;
  }

  // Our test/mojom interface sends the "palm" joint separate from the rest of
  // the finger joints, and thus sends one less joint than we need to populate.
  if (controller.hand_data->hand_joint_data.size() + 1 >
      locations->jointCount) {
    return;
  }

  // SAFETY: Test-only implementation of a C-Style API that thus has to provide
  // arrays as a pointer and a size. The sole callers are our own product/test
  // code.
  auto out_locations = UNSAFE_BUFFERS(base::span<XrHandJointLocationEXT>(
      locations->jointLocations, locations->jointCount));
  if (controller.pose_data) {
    auto& palm_location = out_locations[0];
    palm_location.locationFlags = kValidTrackedPoseFlags;
    palm_location.radius = 1.0f;
    palm_location.pose =
        device::GfxTransformToXrPose(controller.pose_data.value());
  }
  for (const auto& data : controller.hand_data->hand_joint_data) {
    if (!data->mojo_from_joint) {
      // If we're missing the pose, don't fill in any data about this joint.
      continue;
    }
    // The OpenXR joints and mojom joints have the same base number offset by 1.
    auto& joint_location =
        out_locations[static_cast<uint32_t>(data->joint) + 1];
    joint_location.locationFlags = kValidTrackedPoseFlags;
    joint_location.radius = data->radius;
    joint_location.pose =
        device::GfxTransformToXrPose(data->mojo_from_joint.value());
  }

  locations->isActive = true;
}

XrResult OpenXrTestHelper::GetVisibilityMask(
    XrViewConfigurationType view_configuration_type,
    uint32_t view_index,
    XrVisibilityMaskTypeKHR visibility_mask_type,
    XrVisibilityMaskKHR* visibility_mask) {
  RETURN_IF(
      view_configuration_type != XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
      XR_ERROR_VALIDATION_FAILURE,
      "xrGetVisibilityMaskKHR only supports primary stereo for testing");
  RETURN_IF(
      visibility_mask_type != XR_VISIBILITY_MASK_TYPE_VISIBLE_TRIANGLE_MESH_KHR,
      XR_ERROR_VALIDATION_FAILURE,
      "xrGetVisibilityMaskKHR visibility_mask_type must be "
      "VISIBLE_TRIANGLE_MESH");

  device::mojom::XRVisibilityMaskPtr mask;
  if (auto test_hook = GetTestHook(); test_hook) {
    mojo::ScopedAllowSyncCallForTesting scoped_allow_sync;
    test_hook->WaitGetVisibilityMask(view_index, &mask);
  }

  if (!mask) {
    visibility_mask->vertexCountOutput = 0;
    visibility_mask->indexCountOutput = 0;
    return XR_SUCCESS;
  }

  visibility_mask->vertexCountOutput = mask->vertices.size();
  visibility_mask->indexCountOutput = mask->unvalidated_indices.size();

  if (visibility_mask->vertexCapacityInput > 0) {
    RETURN_IF(visibility_mask->vertexCapacityInput <
                  visibility_mask->vertexCountOutput,
              XR_ERROR_SIZE_INSUFFICIENT,
              "xrGetVisibilityMaskKHR vertex buffer too small");
    // SAFETY: Test-only implementation of a C-Style API that thus has to
    // provide arrays as a pointer and a size. The sole callers are our own
    // product/test code.
    auto vertices = UNSAFE_BUFFERS(base::span(
        visibility_mask->vertices, visibility_mask->vertexCountOutput));
    std::transform(
        mask->vertices.begin(), mask->vertices.end(), vertices.begin(),
        [](const gfx::PointF& pt) { return XrVector2f{pt.x(), pt.y()}; });
  }

  if (visibility_mask->indexCapacityInput > 0) {
    RETURN_IF(
        visibility_mask->indexCapacityInput < visibility_mask->indexCountOutput,
        XR_ERROR_SIZE_INSUFFICIENT,
        "xrGetVisibilityMaskKHR index buffer too small");
    // SAFETY: Test-only implementation of a C-Style API that thus has to
    // provide arrays as a pointer and a size. The sole callers are our own
    // product/test code.
    auto indices = UNSAFE_BUFFERS(base::span(
        visibility_mask->indices, visibility_mask->indexCountOutput));
    indices.copy_from_nonoverlapping(mask->unvalidated_indices);
  }

  return XR_SUCCESS;
}

std::optional<gfx::Transform> OpenXrTestHelper::GetTransformForSpace(
    XrSpace space) {
  std::optional<gfx::Transform> transform = std::nullopt;

  if (reference_spaces_.count(space) == 1) {
    if (reference_spaces_.at(space).compare(kStageReferenceSpacePath) == 0) {
      // This locate space call wants the transform from local to stage which we
      // only need to give it identity matrix.
      transform = gfx::Transform();
    } else if (reference_spaces_.at(space).compare(kViewReferenceSpacePath) ==
               0) {
      // This locate space call wants the transform of the head pose.
      transform = GetPose();
    } else {
      NOTREACHED()
          << "Only locate reference space for local and view are implemented";
    }
  } else if (action_spaces_.count(space) == 1) {
    XrAction cur_action = action_spaces_.at(space);
    ActionProperties cur_action_properties = actions_[cur_action];
    std::string path_string =
        PathToString(cur_action_properties
                         .profile_binding_map[GetPath(interaction_profile_)]);
    device::ControllerFrameData data =
        GetControllerDataFromPath(std::move(path_string));
    if (data.pose_data) {
      transform = data.pose_data;
    }
  } else {
    NOTREACHED() << "Locate Space only supports reference space or action "
                    "space for controller";
  }

  return transform;
}

void OpenXrTestHelper::LocateSpace(XrSpace space, XrPosef* pose) {
  DCHECK_NE(pose, nullptr);
  if (auto transform = GetTransformForSpace(space); transform) {
    *pose = device::GfxTransformToXrPose(transform.value());
  } else {
    *pose = device::PoseIdentity();
  }
}

void OpenXrTestHelper::LocateSpaceVelocity(XrSpace space,
                                           XrSpaceVelocity* velocity) {
  device::mojom::XRVelocityPtr space_velocity;
  if (reference_spaces_.count(space) == 1) {
    if (reference_spaces_.at(space) == kViewReferenceSpacePath) {
      base::AutoLock lock(lock_);
      space_velocity = head_velocity_.Clone();
    }
  } else if (action_spaces_.count(space) == 1) {
    const ActionProperties& action_properties =
        actions_[action_spaces_.at(space)];
    auto binding = action_properties.profile_binding_map.find(
        GetPath(interaction_profile_));
    if (binding != action_properties.profile_binding_map.end()) {
      space_velocity = GetControllerDataFromPath(PathToString(binding->second))
                           .velocity.Clone();
    }
  }

  velocity->velocityFlags = 0;
  if (space_velocity && space_velocity->linear) {
    velocity->linearVelocity = {space_velocity->linear->x(),
                                space_velocity->linear->y(),
                                space_velocity->linear->z()};
    velocity->velocityFlags |= XR_SPACE_VELOCITY_LINEAR_VALID_BIT;
  }
  if (space_velocity && space_velocity->angular) {
    velocity->angularVelocity = {space_velocity->angular->x(),
                                 space_velocity->angular->y(),
                                 space_velocity->angular->z()};
    velocity->velocityFlags |= XR_SPACE_VELOCITY_ANGULAR_VALID_BIT;
  }
}

std::string OpenXrTestHelper::PathToString(XrPath path) const {
  return paths_[path - 1];
}

bool OpenXrTestHelper::UpdateData() {
  if (auto test_hook = GetTestHook(); test_hook) {
    mojo::ScopedAllowSyncCallForTesting scoped_allow_sync;
    device_test::mojom::XRTestFrameDataPtr frame_data;
    if (test_hook->WaitGetFrameData(&frame_data) && frame_data) {
      base::AutoLock auto_lock(lock_);
      presenting_pose_ = std::move(frame_data->head_pose);
      head_velocity_ = std::move(frame_data->head_velocity);
      controllers_ = std::move(frame_data->controllers);
    }
    return true;
  }
  return false;
}

bool OpenXrTestHelper::UpdateViews(XrViewConfigurationType view_config_type,
                                   XrView views[],
                                   uint32_t size) {
  device::OpenXrViewConfiguration& view_config =
      GetViewConfigInfo(view_config_type);
  RETURN_IF(size != view_config.Views().size(), XR_ERROR_VALIDATION_FAILURE,
            "UpdateViews mismatched number of views");
  RETURN_IF(size != 1 && size != 2, XR_ERROR_VALIDATION_FAILURE,
            "UpdateViews only supports view configurations with 1 or 2 views");

  std::optional<gfx::Transform> pose = GetPose();
  std::optional<device::DeviceConfig> config = GetDeviceConfig();

  if (!pose.has_value() && !config.has_value()) {
    return true;
  }

  // SAFETY: Test-only implementation of a C-Style API that thus has to provide
  // arrays as a pointer and a size. The sole callers are our own product/test
  // code.
  auto view_span = UNSAFE_BUFFERS(base::span(views, size));

  for (uint32_t i = 0; i < size; i++) {
    auto& view = view_span[i];
    if (pose.has_value()) {
      view.pose = device::GfxTransformToXrPose(*pose);
    }
    if (config.has_value()) {
      // For view configurations with 2 views, assume they are the left and
      // right eye and set the X offset from zero to be half the IPD.
      // View configurations with 1 view are not necessarily always at zero, so
      // just also use half the IPD as an arbitrary offset to avoid adding
      // additional logic to set to zero.
      view.pose.position.x =
          config->interpupillary_distance / 2 * GetOffsetMultiplierForIndex(i);
    }
  }

  return true;
}

XrResult OpenXrTestHelper::ValidateAction(XrAction action) const {
  RETURN_IF(actions_.count(action) != 1, XR_ERROR_HANDLE_INVALID,
            "ValidateAction: Invalid Action");
  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::ValidateActionCreateInfo(
    const XrActionCreateInfo& create_info) const {
  RETURN_IF(create_info.type != XR_TYPE_ACTION_CREATE_INFO,
            XR_ERROR_VALIDATION_FAILURE,
            "ValidateActionCreateInfo type invalid");
  RETURN_IF(create_info.next != nullptr, XR_ERROR_VALIDATION_FAILURE,
            "ValidateActionCreateInfo next is not nullptr");
  RETURN_IF(create_info.actionName[0] == '\0', XR_ERROR_NAME_INVALID,
            "ValidateActionCreateInfo actionName invalid");
  RETURN_IF(create_info.actionType == XR_ACTION_TYPE_MAX_ENUM,
            XR_ERROR_VALIDATION_FAILURE,
            "ValidateActionCreateInfo action type invalid");
  RETURN_IF(create_info.localizedActionName[0] == '\0',
            XR_ERROR_LOCALIZED_NAME_INVALID,
            "ValidateActionCreateInfo localizedActionName invalid");
  RETURN_IF(action_names_.count(create_info.actionName) != 0,
            XR_ERROR_NAME_DUPLICATED,
            "ValidateActionCreateInfo actionName duplicate");
  RETURN_IF(action_localized_names_.count(create_info.localizedActionName) != 0,
            XR_ERROR_LOCALIZED_NAME_DUPLICATED,
            "ValidateActionCreateInfo localizedActionName duplicate");
  RETURN_IF_FALSE(create_info.countSubactionPaths == 0 &&
                      create_info.subactionPaths == nullptr,
                  XR_ERROR_VALIDATION_FAILURE,
                  "ValidateActionCreateInfo has subactionPaths which is not "
                  "supported by current version of test.");
  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::ValidateActionSet(XrActionSet action_set) const {
  RETURN_IF_FALSE(action_sets_.count(action_set), XR_ERROR_HANDLE_INVALID,
                  "ValidateActionSet: Invalid action_set");
  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::ValidateActionSetCreateInfo(
    const XrActionSetCreateInfo& create_info) const {
  RETURN_IF(create_info.type != XR_TYPE_ACTION_SET_CREATE_INFO,
            XR_ERROR_VALIDATION_FAILURE,
            "ValidateActionSetCreateInfo type invalid");
  RETURN_IF(create_info.actionSetName[0] == '\0', XR_ERROR_NAME_INVALID,
            "ValidateActionSetCreateInfo actionSetName invalid");
  RETURN_IF(create_info.localizedActionSetName[0] == '\0',
            XR_ERROR_LOCALIZED_NAME_INVALID,
            "ValidateActionSetCreateInfo localizedActionSetName invalid");
  RETURN_IF(action_set_names_.count(create_info.actionSetName) != 0,
            XR_ERROR_NAME_DUPLICATED,
            "ValidateActionSetCreateInfo actionSetName duplicate");
  RETURN_IF(action_set_localized_names_.count(
                create_info.localizedActionSetName) != 0,
            XR_ERROR_LOCALIZED_NAME_DUPLICATED,
            "ValidateActionSetCreateInfo localizedActionSetName duplicate");
  RETURN_IF(create_info.priority != 0, XR_ERROR_VALIDATION_FAILURE,
            "ValidateActionSetCreateInfo has priority which is not supported "
            "by current version of test.");
  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::ValidateActionSetNotAttached(
    XrActionSet action_set) const {
  if (attached_action_sets_.count(action_set) == 1)
    return XR_ERROR_ACTIONSETS_ALREADY_ATTACHED;
  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::ValidateActionSpaceCreateInfo(
    const XrActionSpaceCreateInfo& create_info) const {
  RETURN_IF(create_info.type != XR_TYPE_ACTION_SPACE_CREATE_INFO,
            XR_ERROR_VALIDATION_FAILURE,
            "ValidateActionSpaceCreateInfo type invalid");
  RETURN_IF(create_info.next != nullptr, XR_ERROR_VALIDATION_FAILURE,
            "ValidateActionSpaceCreateInfo next is not nullptr");
  RETURN_IF_XR_FAILED(ValidateAction(create_info.action));
  ActionProperties cur_action_properties = actions_.at(create_info.action);
  if (cur_action_properties.type != XR_ACTION_TYPE_POSE_INPUT) {
    return XR_ERROR_ACTION_TYPE_MISMATCH;
  }
  RETURN_IF(create_info.subactionPath != XR_NULL_PATH,
            XR_ERROR_VALIDATION_FAILURE,
            "ValidateActionSpaceCreateInfo subactionPath != XR_NULL_PATH");
  RETURN_IF_XR_FAILED(ValidateXrPosefIsIdentity(create_info.poseInActionSpace));
  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::ValidateHandTracker(
    XrHandTrackerEXT hand_tracker) const {
  RETURN_IF(left_hand_ == XR_NULL_HANDLE && right_hand_ == XR_NULL_HANDLE,
            XR_ERROR_HANDLE_INVALID, "No Hand Tracker has been created");
  RETURN_IF(left_hand_ != hand_tracker && right_hand_ != hand_tracker,
            XR_ERROR_HANDLE_INVALID, "Hand Tracker invalid");
  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::ValidateInstance(XrInstance instance) const {
  // The Fake OpenXr Runtime returns this global OpenXrTestHelper object as the
  // instance value on xrCreateInstance.

  RETURN_IF(reinterpret_cast<OpenXrTestHelper*>(instance) != this,
            XR_ERROR_HANDLE_INVALID, "XrInstance invalid");

  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::ValidateSystemId(XrSystemId system_id) const {
  RETURN_IF(system_id_ == 0, XR_ERROR_SYSTEM_INVALID,
            "XrSystemId has not been queried");
  RETURN_IF(system_id != system_id_, XR_ERROR_SYSTEM_INVALID,
            "XrSystemId invalid");

  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::ValidateSession(XrSession session) const {
  RETURN_IF(session_ == XR_NULL_HANDLE, XR_ERROR_HANDLE_INVALID,
            "XrSession has not been queried");
  RETURN_IF(session != session_, XR_ERROR_HANDLE_INVALID, "XrSession invalid");

  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::ValidateSwapchain(XrSwapchain swapchain) const {
  RETURN_IF(swapchains_.empty(), XR_ERROR_HANDLE_INVALID,
            "XrSwapchain has not been queried");
  RETURN_IF(!swapchains_.contains(swapchain), XR_ERROR_HANDLE_INVALID,
            "XrSwapchain invalid");

  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::ValidateSpace(XrSpace space) const {
  RETURN_IF(space == XR_NULL_HANDLE, XR_ERROR_HANDLE_INVALID,
            "XrSpace has not been queried");
  RETURN_IF(
      reference_spaces_.count(space) != 1 && action_spaces_.count(space) != 1,
      XR_ERROR_HANDLE_INVALID, space);

  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::ValidatePath(XrPath path) const {
  RETURN_IF(path > paths_.size(), XR_ERROR_PATH_INVALID, "XrPath invalid");
  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::ValidatePredictedDisplayTime(XrTime time) const {
  RETURN_IF(time == 0, XR_ERROR_VALIDATION_FAILURE,
            "XrTime has not been queried");
  RETURN_IF(time > next_predicted_display_time_, XR_ERROR_VALIDATION_FAILURE,
            "XrTime predicted display time invalid");

  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::ValidateXrCompositionLayerProjection(
    XrViewConfigurationType view_config,
    const XrCompositionLayerProjection& projection_layer) {
  // The caller should have validated the view configuration.
  RETURN_IF(projection_layer.type != XR_TYPE_COMPOSITION_LAYER_PROJECTION,
            XR_ERROR_LAYER_INVALID,
            "XrCompositionLayerProjection type invalid");
  RETURN_IF(projection_layer.next != nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrCompositionLayerProjection next is not nullptr");
  RETURN_IF(reference_spaces_.count(projection_layer.space) != 1,
            XR_ERROR_VALIDATION_FAILURE,
            "XrCompositionLayerProjection space is not reference space");
  std::string space_path = reference_spaces_.at(projection_layer.space);
  RETURN_IF(space_path.compare(kLocalReferenceSpacePath) != 0,
            XR_ERROR_VALIDATION_FAILURE,
            "XrCompositionLayerProjection space is not local space");
  RETURN_IF(projection_layer.views == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrCompositionLayerProjection view is nullptr");

  const device::OpenXrViewConfiguration& config =
      GetViewConfigInfo(view_config);

  RETURN_IF(projection_layer.viewCount != config.Views().size(),
            XR_ERROR_VALIDATION_FAILURE,
            "XrCompositionLayerProjection viewCount invalid");

  RETURN_IF(projection_layer.viewCount > 2, XR_ERROR_VALIDATION_FAILURE,
            "XrCompositionLayerProjection viewCount invalid");

  // SAFETY: Test-only implementation of a C-Style API that thus has to provide
  // arrays as a pointer and a size. The sole callers are our own product/test
  // code.
  auto views = UNSAFE_BUFFERS(
      base::span(projection_layer.views, projection_layer.viewCount));

  for (const auto& view : views) {
    RETURN_IF(view.type != XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW,
              XR_ERROR_VALIDATION_FAILURE,
              "XrCompositionLayerProjectionView type invalid");
    RETURN_IF(view.next != nullptr, XR_ERROR_VALIDATION_FAILURE,
              "XrCompositionLayerProjectionView next is not nullptr");
  }

  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::ValidateXrCompositionLayerQuad(
    const XrCompositionLayerQuad& quad_layer) {
  RETURN_IF(quad_layer.type != XR_TYPE_COMPOSITION_LAYER_QUAD,
            XR_ERROR_LAYER_INVALID, "XrCompositionLayerQuad type invalid");
  RETURN_IF(reference_spaces_.count(quad_layer.space) != 1,
            XR_ERROR_VALIDATION_FAILURE,
            "XrCompositionLayerQuad space is not reference space");
  std::string space_path = reference_spaces_.at(quad_layer.space);
  RETURN_IF(space_path.compare(kLocalReferenceSpacePath) != 0,
            XR_ERROR_VALIDATION_FAILURE,
            "XrCompositionLayerQuad space is not local space");
  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::ValidateXrCompositionLayerCylinder(
    const XrCompositionLayerCylinderKHR& cylinder_layer) {
  RETURN_IF(cylinder_layer.type != XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR,
            XR_ERROR_LAYER_INVALID,
            "XrCompositionLayerCylinderKHR type invalid");
  RETURN_IF(reference_spaces_.count(cylinder_layer.space) != 1,
            XR_ERROR_VALIDATION_FAILURE,
            "XrCompositionLayerCylinderKHR space is not reference space");
  std::string space_path = reference_spaces_.at(cylinder_layer.space);
  RETURN_IF(space_path.compare(kLocalReferenceSpacePath) != 0,
            XR_ERROR_VALIDATION_FAILURE,
            "XrCompositionLayerCylinderKHR space is not local space");
  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::ValidateXrCompositionLayerEquirect2(
    const XrCompositionLayerEquirect2KHR& equirect_layer) {
  RETURN_IF(equirect_layer.type != XR_TYPE_COMPOSITION_LAYER_EQUIRECT2_KHR,
            XR_ERROR_LAYER_INVALID,
            "XrCompositionLayerEquirect2KHR type invalid");
  RETURN_IF(reference_spaces_.count(equirect_layer.space) != 1,
            XR_ERROR_VALIDATION_FAILURE,
            "XrCompositionLayerEquirect2KHR space is not reference space");
  std::string space_path = reference_spaces_.at(equirect_layer.space);
  RETURN_IF(space_path.compare(kLocalReferenceSpacePath) != 0,
            XR_ERROR_VALIDATION_FAILURE,
            "XrCompositionLayerEquirect2KHR space is not local space");
  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::ValidateXrCompositionLayerCube(
    const XrCompositionLayerCubeKHR& cube_layer) {
  RETURN_IF(cube_layer.type != XR_TYPE_COMPOSITION_LAYER_CUBE_KHR,
            XR_ERROR_LAYER_INVALID, "XrCompositionLayerCubeKHR type invalid");
  RETURN_IF(reference_spaces_.count(cube_layer.space) != 1,
            XR_ERROR_VALIDATION_FAILURE,
            "XrCompositionLayerCubeKHR space is not reference space");
  std::string space_path = reference_spaces_.at(cube_layer.space);
  RETURN_IF(space_path.compare(kLocalReferenceSpacePath) != 0,
            XR_ERROR_VALIDATION_FAILURE,
            "XrCompositionLayerCubeKHR space is not local space");
  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::ValidateXrPosefIsIdentity(
    const XrPosef& pose) const {
  XrPosef identity = device::PoseIdentity();
  bool is_identity = true;
  is_identity &= pose.orientation.x == identity.orientation.x;
  is_identity &= pose.orientation.y == identity.orientation.y;
  is_identity &= pose.orientation.z == identity.orientation.z;
  is_identity &= pose.orientation.w == identity.orientation.w;
  is_identity &= pose.position.x == identity.position.x;
  is_identity &= pose.position.y == identity.position.y;
  is_identity &= pose.position.z == identity.position.z;
  RETURN_IF_FALSE(is_identity, XR_ERROR_VALIDATION_FAILURE,
                  "XrPosef is not an identity");

  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::ValidateViews(uint32_t view_capacity_input,
                                         XrView* views) const {
  RETURN_IF(views == nullptr, XR_ERROR_VALIDATION_FAILURE, "XrView is nullptr");
  // SAFETY: Test-only implementation of a C-Style API that thus has to provide
  // arrays as a pointer and a size. The sole callers are our own product/test
  // code.
  auto views_span = UNSAFE_BUFFERS(base::span(views, view_capacity_input));
  for (const auto& view : views_span) {
    RETURN_IF_FALSE(view.type == XR_TYPE_VIEW, XR_ERROR_VALIDATION_FAILURE,
                    "XrView type invalid");
    RETURN_IF(view.next != nullptr, XR_ERROR_VALIDATION_FAILURE,
              "XrView next is not nullptr");
  }

  return XR_SUCCESS;
}

XrResult OpenXrTestHelper::ValidateViewConfigType(
    XrViewConfigurationType view_config) const {
  RETURN_IF(!primary_configs_supported_.contains(view_config) &&
                !secondary_configs_supported_.contains(view_config),
            XR_ERROR_VIEW_CONFIGURATION_TYPE_UNSUPPORTED,
            "XrViewConfigurationType unsupported");

  return XR_SUCCESS;
}
