// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/vr/openxr/test/fake_openxr_impl_api.h"

#include <algorithm>

#include "base/containers/span.h"
#include "base/no_destructor.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "device/vr/openxr/openxr_util.h"
#include "device/vr/openxr/test/openxr_mock_helper.h"
#include "device/vr/openxr/test/openxr_test_helper.h"

#if BUILDFLAG(IS_WIN)
#include <wrl.h>
#endif

#if BUILDFLAG(IS_LINUX)
#include <vector>
#endif

namespace openxr_mock {

namespace {
OpenXrTestHelper& GetTestHelper() {
  return OpenXrTestHelper::Get();
}
}  // namespace

// Extension methods

// Mock implementations of openxr runtime.dll APIs.
// Please add new APIs in alphabetical order.

XrResult XRAPI_PTR
xrAcquireSwapchainImage(XrSwapchain swapchain,
                        const XrSwapchainImageAcquireInfo* acquire_info,
                        uint32_t* index) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSwapchain(swapchain));
  RETURN_IF(acquire_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrSwapchainImageAcquireInfo is nullptr");
  RETURN_IF(acquire_info->type != XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO,
            XR_ERROR_VALIDATION_FAILURE,
            "xrAcquireSwapchainImage type invalid");
  RETURN_IF(acquire_info->next != nullptr, XR_ERROR_VALIDATION_FAILURE,
            "xrAcquireSwapchainImage next not nullptr");

  RETURN_IF(index == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "xrAcquireSwapchainImage index is nullptr");
  *index = GetTestHelper().NextSwapchainImageIndex(swapchain);

  return XR_SUCCESS;
}

XrResult XRAPI_PTR
xrAttachSessionActionSets(XrSession session,
                          const XrSessionActionSetsAttachInfo* attach_info) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  RETURN_IF(attach_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrSessionActionSetsAttachInfo is nullptr");
  RETURN_IF_XR_FAILED(GetTestHelper().AttachActionSets(*attach_info));

  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrBeginFrame(XrSession session,
                                const XrFrameBeginInfo* frame_begin_info) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  RETURN_IF(frame_begin_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrFrameBeginInfo is nullptr");
  RETURN_IF(frame_begin_info->type != XR_TYPE_FRAME_BEGIN_INFO,
            XR_ERROR_VALIDATION_FAILURE, "XrFrameBeginInfo type invalid");
  RETURN_IF(frame_begin_info->next != nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrFrameBeginInfo next is not nullptr");
  return GetTestHelper().BeginFrame();
}

XrResult XRAPI_PTR xrBeginSession(XrSession session,
                                  const XrSessionBeginInfo* begin_info) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  RETURN_IF(begin_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrSessionBeginInfo is nullptr");
  RETURN_IF(begin_info->type != XR_TYPE_SESSION_BEGIN_INFO,
            XR_ERROR_VALIDATION_FAILURE, "XrSessionBeginInfo type invalid");

  // Create a list of all the view configurations requested by the client.
  std::vector<XrViewConfigurationType> view_configs = {
      begin_info->primaryViewConfigurationType};
  if (begin_info->next != nullptr) {
    // Secondary views are requested if a next pointer is specified.
    const XrSecondaryViewConfigurationSessionBeginInfoMSFT* second_begin_info =
        reinterpret_cast<
            const XrSecondaryViewConfigurationSessionBeginInfoMSFT*>(
            begin_info->next);
    RETURN_IF(second_begin_info->type !=
                  XR_TYPE_SECONDARY_VIEW_CONFIGURATION_SESSION_BEGIN_INFO_MSFT,
              XR_ERROR_VALIDATION_FAILURE,
              "XrSecondaryViewConfigurationSessionBeginInfoMSFT type invalid");
    RETURN_IF(
        second_begin_info->next != nullptr, XR_ERROR_VALIDATION_FAILURE,
        "XrSecondaryViewConfigurationSessionBeginInfoMSFT next is not nullptr");

    // SAFETY: Test-only implementation of a C-Style API that thus has to
    // provide arrays as a pointer and a size. The sole callers are our own
    // product/test code.
    auto enabled_secondary_view_configs = UNSAFE_BUFFERS(
        base::span(second_begin_info->enabledViewConfigurationTypes,
                   second_begin_info->viewConfigurationCount));
    std::ranges::copy(enabled_secondary_view_configs,
                      std::back_inserter(view_configs));
  }

  RETURN_IF_XR_FAILED(GetTestHelper().BeginSession(view_configs));

  return XR_SUCCESS;
}

#if !BUILDFLAG(IS_WIN)
XrResult XRAPI_PTR xrConvertTimeToTimespecTimeKHR(XrInstance instance,
                                                  XrTime time,
                                                  timespec* timespec_time) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateInstance(instance));
  RETURN_IF(timespec_time == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "timespec_time is nullptr");
  // The mock runtime's XrTime counts nanoseconds of CLOCK_MONOTONIC.
  timespec_time->tv_sec = time / base::Time::kNanosecondsPerSecond;
  timespec_time->tv_nsec = time % base::Time::kNanosecondsPerSecond;
  return XR_SUCCESS;
}
#endif

XrResult XRAPI_PTR xrCreateAction(XrActionSet action_set,
                                  const XrActionCreateInfo* create_info,
                                  XrAction* action) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF(create_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrActionCreateInfo is nullptr");
  RETURN_IF_XR_FAILED(
      GetTestHelper().CreateAction(action_set, *create_info, action));

  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrCreateActionSet(XrInstance instance,
                                     const XrActionSetCreateInfo* create_info,
                                     XrActionSet* action_set) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateInstance(instance));
  RETURN_IF(create_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrActionSetCreateInfo is nullptr");
  RETURN_IF_XR_FAILED(
      GetTestHelper().ValidateActionSetCreateInfo(*create_info));
  RETURN_IF(action_set == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrActionSet is nullptr");
  *action_set = GetTestHelper().CreateActionSet(*create_info);

  return XR_SUCCESS;
}

XrResult XRAPI_PTR
xrCreateActionSpace(XrSession session,
                    const XrActionSpaceCreateInfo* create_info,
                    XrSpace* space) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  RETURN_IF(create_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrActionSpaceCreateInfo is nullptr");
  RETURN_IF(space == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrSpace is nullptr");
  RETURN_IF_XR_FAILED(GetTestHelper().CreateActionSpace(*create_info, space));

  return XR_SUCCESS;
}

XrResult XRAPI_PTR
xrCreateHandTrackerEXT(XrSession session,
                       const XrHandTrackerCreateInfoEXT* create_info,
                       XrHandTrackerEXT* hand_tracker) {
  DVLOG(2) << __func__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  RETURN_IF(create_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrHandTrackerCreateInfoEXT is nullptr");
  RETURN_IF(create_info->hand == XR_HAND_MAX_ENUM_EXT,
            XR_ERROR_VALIDATION_FAILURE, "XrHand is unsupported");
  RETURN_IF(hand_tracker == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrHandTrackerEXT is null");
  *hand_tracker = GetTestHelper().CreateHandTracker(create_info->hand);
  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrCreateInstance(const XrInstanceCreateInfo* create_info,
                                    XrInstance* instance) {
  DVLOG(2) << __FUNCTION__;

  RETURN_IF(create_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrInstanceCreateInfo is nullptr");
  RETURN_IF(create_info->applicationInfo.apiVersion != XR_API_VERSION_1_0,
            XR_ERROR_API_VERSION_UNSUPPORTED, "apiVersion unsupported");

  RETURN_IF(create_info->type != XR_TYPE_INSTANCE_CREATE_INFO,
            XR_ERROR_VALIDATION_FAILURE, "XrInstanceCreateInfo type invalid");

#if BUILDFLAG(IS_WIN)
  RETURN_IF(create_info->next != nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrInstanceCreateInfo next is not nullptr");
#elif BUILDFLAG(IS_ANDROID)
  RETURN_IF(create_info->next == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrInstanceCreateInfo next is nullptr");
  const XrInstanceCreateInfoAndroidKHR* android_create_info =
      reinterpret_cast<const XrInstanceCreateInfoAndroidKHR*>(
          create_info->next);
  RETURN_IF(
      android_create_info->type != XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR,
      XR_ERROR_VALIDATION_FAILURE,
      "XrInstanceCreateInfoAndroidKHR type invalid");
  RETURN_IF(android_create_info->applicationVM == nullptr,
            XR_ERROR_VALIDATION_FAILURE,
            "XrInstanceCreateInfoAndroidKHR applicationVM is nullptr");
  // For testing purposes, assume applicationActivity is provided.
  RETURN_IF(android_create_info->applicationActivity == nullptr,
            XR_ERROR_VALIDATION_FAILURE,
            "XrInstanceCreateInfoAndroidKHR applicationActivity is nullptr");
#endif

  RETURN_IF(create_info->createFlags != 0, XR_ERROR_VALIDATION_FAILURE,
            "XrInstanceCreateInfo createFlags is not 0");

  RETURN_IF(
      create_info->enabledApiLayerCount != 0 ||
          create_info->enabledApiLayerNames != nullptr,
      XR_ERROR_VALIDATION_FAILURE,
      "XrInstanceCreateInfo ApiLayer is not supported by this version of test");

  // SAFETY: Test-only implementation of a C-Style API that thus has to provide
  // arrays as a pointer and a size. The sole callers are our own product/test
  // code.
  auto enabled_extensions = UNSAFE_BUFFERS(base::span(
      create_info->enabledExtensionNames, create_info->enabledExtensionCount));
  auto supported_extensions = OpenXrTestHelper::GetSupportedExtensions();
  bool all_valid = std::ranges::all_of(
      enabled_extensions, [&supported_extensions](std::string_view name) {
        return std::ranges::contains(supported_extensions, name);
      });

  RETURN_IF_FALSE(all_valid, XR_ERROR_VALIDATION_FAILURE,
                  "enabledExtensionNames contains invalid extensions");

  RETURN_IF(instance == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrInstance is nullptr");
  *instance = GetTestHelper().CreateInstance();

  return XR_SUCCESS;
}

XrResult XRAPI_PTR
xrCreateReferenceSpace(XrSession session,
                       const XrReferenceSpaceCreateInfo* create_info,
                       XrSpace* space) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  RETURN_IF(create_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrReferenceSpaceCreateInfo is nullptr");
  RETURN_IF(create_info->type != XR_TYPE_REFERENCE_SPACE_CREATE_INFO,
            XR_ERROR_VALIDATION_FAILURE,
            "XrReferenceSpaceCreateInfo type invalid");
  RETURN_IF(create_info->next != nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrReferenceSpaceCreateInfo next is not nullptr");
  RETURN_IF(
      create_info->referenceSpaceType != XR_REFERENCE_SPACE_TYPE_LOCAL &&
          create_info->referenceSpaceType != XR_REFERENCE_SPACE_TYPE_VIEW &&
          create_info->referenceSpaceType != XR_REFERENCE_SPACE_TYPE_STAGE &&
          create_info->referenceSpaceType !=
              XR_REFERENCE_SPACE_TYPE_UNBOUNDED_MSFT,
      XR_ERROR_REFERENCE_SPACE_UNSUPPORTED,
      "XrReferenceSpaceCreateInfo referenceSpaceType invalid");
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateXrPosefIsIdentity(
      create_info->poseInReferenceSpace));
  RETURN_IF(space == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrSpace is nullptr");
  *space =
      GetTestHelper().CreateReferenceSpace(create_info->referenceSpaceType);

  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrCreateSession(XrInstance instance,
                                   const XrSessionCreateInfo* create_info,
                                   XrSession* session) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateInstance(instance));
  RETURN_IF(create_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrSessionCreateInfo is nullptr");
  RETURN_IF(create_info->type != XR_TYPE_SESSION_CREATE_INFO,
            XR_ERROR_VALIDATION_FAILURE, "XrSessionCreateInfo type invalid");
  RETURN_IF(create_info->createFlags != 0, XR_ERROR_VALIDATION_FAILURE,
            "XrSessionCreateInfo createFlags is not 0");
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSystemId(create_info->systemId));
#if BUILDFLAG(IS_WIN)
  const XrGraphicsBindingD3D11KHR* binding =
      static_cast<const XrGraphicsBindingD3D11KHR*>(create_info->next);
  RETURN_IF(binding->type != XR_TYPE_GRAPHICS_BINDING_D3D11_KHR,
            XR_ERROR_VALIDATION_FAILURE,
            "XrGraphicsBindingD3D11KHR type invalid");
  RETURN_IF(binding->next != nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrGraphicsBindingD3D11KHR next is not nullptr");
  RETURN_IF(binding->device == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "D3D11Device is nullptr");

  GetTestHelper().SetD3DDevice(binding->device);
#elif BUILDFLAG(IS_LINUX)
  // Linux sessions are Vulkan-bound: next points to
  // XrGraphicsBindingVulkan2KHR.
  const XrGraphicsBindingVulkan2KHR* binding =
      static_cast<const XrGraphicsBindingVulkan2KHR*>(create_info->next);
  RETURN_IF(binding == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrGraphicsBindingVulkan2KHR is nullptr");
  RETURN_IF(binding->type != XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR,
            XR_ERROR_VALIDATION_FAILURE,
            "xrCreateSession next has unexpected type for Linux");
  RETURN_IF(binding->instance == VK_NULL_HANDLE, XR_ERROR_VALIDATION_FAILURE,
            "XrGraphicsBindingVulkan2KHR instance is VK_NULL_HANDLE");
  RETURN_IF(binding->physicalDevice == VK_NULL_HANDLE,
            XR_ERROR_VALIDATION_FAILURE,
            "XrGraphicsBindingVulkan2KHR physicalDevice is VK_NULL_HANDLE");
  RETURN_IF(binding->device == VK_NULL_HANDLE, XR_ERROR_VALIDATION_FAILURE,
            "XrGraphicsBindingVulkan2KHR device is VK_NULL_HANDLE");
  GetTestHelper().SetVulkanDevice(binding->physicalDevice, binding->device,
                                  binding->queueFamilyIndex,
                                  binding->queueIndex);
#elif BUILDFLAG(IS_ANDROID)
  const XrGraphicsBindingOpenGLESAndroidKHR* binding =
      static_cast<const XrGraphicsBindingOpenGLESAndroidKHR*>(
          create_info->next);
  RETURN_IF(binding == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrGraphicsBindingOpenGLESAndroidKHR is nullptr");
  RETURN_IF(binding->type != XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR,
            XR_ERROR_VALIDATION_FAILURE,
            "XrGraphicsBindingOpenGLESAndroidKHR type invalid");
  RETURN_IF(binding->next != nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrGraphicsBindingOpenGLESAndroidKHR next is not nullptr");
  GetTestHelper().SetOpenGLESInfo(binding->display, binding->context);
#endif
  RETURN_IF(session == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrSession is nullptr");
  RETURN_IF_XR_FAILED(GetTestHelper().CreateSession(session));

  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrCreateSwapchain(XrSession session,
                                     const XrSwapchainCreateInfo* create_info,
                                     XrSwapchain* swapchain) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  RETURN_IF(create_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrSwapchainCreateInfo is nullptr");
  RETURN_IF(create_info->type != XR_TYPE_SWAPCHAIN_CREATE_INFO,
            XR_ERROR_VALIDATION_FAILURE, "XrSwapchainCreateInfo type invalid");
  RETURN_IF(create_info->next != nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrSwapchainCreateInfo next is not nullptr");
  RETURN_IF(create_info->createFlags != 0, XR_ERROR_VALIDATION_FAILURE,
            "XrSwapchainCreateInfo createFlags is not 0");
  RETURN_IF(create_info->usageFlags != XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT,
            XR_ERROR_VALIDATION_FAILURE,
            "XrSwapchainCreateInfo usageFlags is not "
            "XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT");
#if BUILDFLAG(IS_WIN)
  RETURN_IF(create_info->format != DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,
            XR_ERROR_SWAPCHAIN_FORMAT_UNSUPPORTED,
            "XrSwapchainCreateInfo format unsupported");
#elif BUILDFLAG(IS_ANDROID)
  RETURN_IF(create_info->format != OpenXrTestHelper::kSwapchainFormat,
            XR_ERROR_SWAPCHAIN_FORMAT_UNSUPPORTED,
            "XrSwapchainCreateInfo format unsupported");
#endif
  RETURN_IF(create_info->sampleCount != OpenXrTestHelper::kSwapCount,
            XR_ERROR_VALIDATION_FAILURE,
            "XrSwapchainCreateInfo sampleCount invalid");
  RETURN_IF(create_info->width == 0, XR_ERROR_VALIDATION_FAILURE,
            "XrSwapchainCreateInfo width is zero");
  RETURN_IF(create_info->height == 0, XR_ERROR_VALIDATION_FAILURE,
            "XrSwapchainCreateInfo height is zero");
  RETURN_IF(create_info->faceCount != 1 && create_info->faceCount != 6,
            XR_ERROR_VALIDATION_FAILURE,
            "XrSwapchainCreateInfo faceCount is not 1 or 6");
  RETURN_IF(create_info->arraySize != 1 &&
                create_info->arraySize != device::kNumPrimaryViews,
            XR_ERROR_VALIDATION_FAILURE,
            "XrSwapchainCreateInfo arraySize invalid");
  RETURN_IF(create_info->mipCount != 1, XR_ERROR_VALIDATION_FAILURE,
            "XrSwapchainCreateInfo mipCount is not 1");

  RETURN_IF(swapchain == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrSwapchain is nullptr");
  *swapchain = GetTestHelper().CreateSwapchain(*create_info);

  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrDestroyActionSet(XrActionSet action_set) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().DestroyActionSet(action_set));
  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrDestroyHandTrackerEXT(XrHandTrackerEXT hand_tracker) {
  DVLOG(2) << __func__;
  RETURN_IF_XR_FAILED(GetTestHelper().DestroyHandTracker(hand_tracker));
  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrDestroyInstance(XrInstance instance) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().DestroyInstance(instance));
  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrDestroySession(XrSession session) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().DestroySession(session));
  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrDestroySpace(XrSpace space) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().DestroySpace(space));
  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrDestroySwapchain(XrSwapchain swapchain) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().DestroySwapchain(swapchain));
  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrEndFrame(XrSession session,
                              const XrFrameEndInfo* frame_end_info) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  RETURN_IF(frame_end_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrFrameEndInfo is nullptr");
  RETURN_IF(frame_end_info->type != XR_TYPE_FRAME_END_INFO,
            XR_ERROR_VALIDATION_FAILURE, "XrFrameEndInfo type invalid");
  RETURN_IF_XR_FAILED(GetTestHelper().ValidatePredictedDisplayTime(
      frame_end_info->displayTime));
  RETURN_IF(frame_end_info->environmentBlendMode !=
                OpenXrTestHelper::kEnvironmentBlendMode,
            XR_ERROR_VALIDATION_FAILURE,
            "XrFrameEndInfo environmentBlendMode invalid");
  if (frame_end_info->layerCount) {
    RETURN_IF(frame_end_info->layers == nullptr, XR_ERROR_LAYER_INVALID,
              "XrFrameEndInfo has nullptr layers");

    // SAFETY: Test-only implementation of a C-Style API that thus has to
    // provide arrays as a pointer and a size. The sole callers are our own
    // product/test code.
    auto layers = UNSAFE_BUFFERS(
        base::span(frame_end_info->layers, frame_end_info->layerCount));
    for (const auto* layer : layers) {
      if (layer->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION) {
        const XrCompositionLayerProjection* primary_layer_ptr =
            reinterpret_cast<const XrCompositionLayerProjection*>(layer);
        RETURN_IF_XR_FAILED(
            GetTestHelper().ValidateXrCompositionLayerProjection(
                GetTestHelper().PrimaryViewConfig(), *primary_layer_ptr));
      } else if (layer->type == XR_TYPE_COMPOSITION_LAYER_QUAD) {
        const auto* quad_layer_ptr =
            reinterpret_cast<const XrCompositionLayerQuad*>(layer);
        RETURN_IF_XR_FAILED(
            GetTestHelper().ValidateXrCompositionLayerQuad(*quad_layer_ptr));
      } else if (layer->type == XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR) {
        const auto* cylinder_layer_ptr =
            reinterpret_cast<const XrCompositionLayerCylinderKHR*>(layer);
        RETURN_IF_XR_FAILED(GetTestHelper().ValidateXrCompositionLayerCylinder(
            *cylinder_layer_ptr));
      } else if (layer->type == XR_TYPE_COMPOSITION_LAYER_EQUIRECT2_KHR) {
        const auto* equirect_layer_ptr =
            reinterpret_cast<const XrCompositionLayerEquirect2KHR*>(layer);
        RETURN_IF_XR_FAILED(GetTestHelper().ValidateXrCompositionLayerEquirect2(
            *equirect_layer_ptr));
      } else if (layer->type == XR_TYPE_COMPOSITION_LAYER_CUBE_KHR) {
        const auto* cube_layer_ptr =
            reinterpret_cast<const XrCompositionLayerCubeKHR*>(layer);
        RETURN_IF_XR_FAILED(
            GetTestHelper().ValidateXrCompositionLayerCube(*cube_layer_ptr));
      }
    }
  }

  if (frame_end_info->next != nullptr) {
    // If the next pointer is specified, secondary views are active.
    const XrSecondaryViewConfigurationFrameEndInfoMSFT* second_end_info =
        reinterpret_cast<const XrSecondaryViewConfigurationFrameEndInfoMSFT*>(
            frame_end_info->next);

    RETURN_IF(second_end_info->type !=
                  XR_TYPE_SECONDARY_VIEW_CONFIGURATION_FRAME_END_INFO_MSFT,
              XR_ERROR_VALIDATION_FAILURE,
              "XR_TYPE_SECONDARY_VIEW_CONFIGURATION_FRAME_END_INFO_MSFT type "
              "invalid");
    RETURN_IF(
        second_end_info->next != nullptr, XR_ERROR_VALIDATION_FAILURE,
        "XrSecondaryViewConfigurationFrameEndInfoMSFT next is not nullptr");

    // SAFETY: Test-only implementation of a C-Style API that thus has to
    // provide arrays as a pointer and a size. The sole callers are our own
    // product/test code.
    auto secondary_view_layer_infos =
        UNSAFE_BUFFERS(base::span(second_end_info->viewConfigurationLayersInfo,
                                  second_end_info->viewConfigurationCount));
    for (const auto& layer_info : secondary_view_layer_infos) {
      RETURN_IF(layer_info.type !=
                    XR_TYPE_SECONDARY_VIEW_CONFIGURATION_LAYER_INFO_MSFT,
                XR_ERROR_VALIDATION_FAILURE,
                "XrSecondaryViewConfigurationLayerInfoMSFT type invalid");
      RETURN_IF(
          layer_info.next != nullptr, XR_ERROR_VALIDATION_FAILURE,
          "XrSecondaryViewConfigurationLayerInfoMSFT next is not nullptr");
      RETURN_IF(layer_info.viewConfigurationType ==
                    GetTestHelper().PrimaryViewConfig(),
                XR_ERROR_LAYER_INVALID,
                "XrSecondaryViewConfigurationLayerInfoMSFT cannot have a "
                "primary view configuration");
      RETURN_IF_XR_FAILED(GetTestHelper().ValidateViewConfigType(
          layer_info.viewConfigurationType));
      RETURN_IF(layer_info.environmentBlendMode !=
                    OpenXrTestHelper::kEnvironmentBlendMode,
                XR_ERROR_VALIDATION_FAILURE,
                "XrSecondaryViewConfigurationLayerInfoMSFT "
                "environmentBlendMode invalid");
      RETURN_IF(layer_info.layerCount == 0, XR_ERROR_VALIDATION_FAILURE,
                "XrSecondaryViewConfigurationLayerInfoMSFT layerCount invalid");
      RETURN_IF(layer_info.layers == nullptr, XR_ERROR_LAYER_INVALID,
                "XrSecondaryViewConfigurationLayerInfoMSFT has nullptr layers");

      // SAFETY: Test-only implementation of a C-Style API that thus has to
      // provide arrays as a pointer and a size. The sole callers are our own
      // product/test code.
      auto secondary_layers =
          UNSAFE_BUFFERS(base::span(layer_info.layers, layer_info.layerCount));
      for (const auto* layer : secondary_layers) {
        const XrCompositionLayerProjection* secondary_layer_ptr =
            reinterpret_cast<const XrCompositionLayerProjection*>(layer);
        RETURN_IF_XR_FAILED(
            GetTestHelper().ValidateXrCompositionLayerProjection(
                layer_info.viewConfigurationType, *secondary_layer_ptr));
      }
    }
  }

  RETURN_IF_XR_FAILED(GetTestHelper().EndFrame());
  GetTestHelper().OnPresentedFrame(frame_end_info);
  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrEndSession(XrSession session) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  RETURN_IF_XR_FAILED(GetTestHelper().EndSession());

  return XR_SUCCESS;
}

XrResult XRAPI_PTR
xrEnumerateDisplayRefreshRatesFB(XrSession session,
                                 uint32_t display_refresh_rate_capacity_input,
                                 uint32_t* display_refresh_rate_count_output,
                                 float* display_refresh_rates) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  RETURN_IF(display_refresh_rate_count_output == nullptr,
            XR_ERROR_VALIDATION_FAILURE,
            "display_refresh_rate_count_output is nullptr");

  const auto& rates = OpenXrTestHelper::kDisplayRefreshRates;
  *display_refresh_rate_count_output = rates.size();
  if (display_refresh_rate_capacity_input == 0) {
    return XR_SUCCESS;
  }

  RETURN_IF(display_refresh_rates == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "display_refresh_rates is nullptr");
  RETURN_IF(display_refresh_rate_capacity_input < rates.size(),
            XR_ERROR_SIZE_INSUFFICIENT,
            "display_refresh_rate_capacity_input size is insufficient");

  std::ranges::copy(rates, display_refresh_rates);

  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrEnumerateEnvironmentBlendModes(
    XrInstance instance,
    XrSystemId system_id,
    XrViewConfigurationType view_configuration_type,
    uint32_t environment_blend_mode_capacity_input,
    uint32_t* environment_blend_mode_count_output,
    XrEnvironmentBlendMode* environment_blend_modes) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateInstance(instance));
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSystemId(system_id));
  RETURN_IF_XR_FAILED(
      GetTestHelper().ValidateViewConfigType(view_configuration_type));

  RETURN_IF(environment_blend_mode_count_output == nullptr,
            XR_ERROR_VALIDATION_FAILURE,
            "environment_blend_mode_count_output is nullptr");
  *environment_blend_mode_count_output = 1;
  if (environment_blend_mode_capacity_input == 0) {
    return XR_SUCCESS;
  }

  RETURN_IF(environment_blend_mode_capacity_input != 1,
            XR_ERROR_VALIDATION_FAILURE,
            "environment_blend_mode_capacity_input is neither 0 or 1");
  RETURN_IF(environment_blend_modes == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrEnvironmentBlendMode is nullptr");
  *environment_blend_modes = OpenXrTestHelper::kEnvironmentBlendMode;

  return XR_SUCCESS;
}

// Even thought xrEnumerateInstanceExtensionProperties is not directly called
// in our implementation, it is used inside loader so this function mock is
// needed
XrResult XRAPI_PTR
xrEnumerateInstanceExtensionProperties(const char* layer_name,
                                       uint32_t property_capacity_input,
                                       uint32_t* property_count_output,
                                       XrExtensionProperties* properties) {
  DVLOG(2) << __FUNCTION__;

  auto supported_extensions = OpenXrTestHelper::GetSupportedExtensions();

  RETURN_IF(property_capacity_input < supported_extensions.size() &&
                property_capacity_input != 0,
            XR_ERROR_SIZE_INSUFFICIENT,
            "XrExtensionProperties array is too small");

  RETURN_IF(property_count_output == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "property_count_output is nullptr");
  *property_count_output = supported_extensions.size();
  if (property_capacity_input == 0) {
    return XR_SUCCESS;
  }

  RETURN_IF(property_capacity_input != supported_extensions.size(),
            XR_ERROR_VALIDATION_FAILURE,
            "property_capacity_input is neither 0 or kNumExtensionsSupported");
  RETURN_IF(properties == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrExtensionProperties is nullptr");
  // SAFETY: Test-only implementation of a C-Style API that thus has to provide
  // arrays as a pointer and a size. The sole callers are our own product/test
  // code.
  auto properties_span =
      UNSAFE_BUFFERS(base::span(properties, property_capacity_input));
  for (uint32_t i = 0; i < supported_extensions.size(); i++) {
    size_t dest_size = std::size(properties_span[i].extensionName);
    DCHECK(dest_size > 0);
    properties_span[i].type = XR_TYPE_EXTENSION_PROPERTIES;
    size_t copy_length = base::strlcpy(properties_span[i].extensionName,
                                       supported_extensions[i]);
    DCHECK(copy_length < dest_size);
    properties_span[i].extensionVersion = 1;
  }

  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrEnumerateViewConfigurations(
    XrInstance instance,
    XrSystemId system_id,
    uint32_t view_configuration_type_capacity_input,
    uint32_t* view_configuration_type_count_output,
    XrViewConfigurationType* view_configuration_types) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateInstance(instance));
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSystemId(system_id));
  RETURN_IF(view_configuration_type_count_output == nullptr,
            XR_ERROR_VALIDATION_FAILURE,
            "view_configuration_type_count_output is nullptr");

  std::vector<XrViewConfigurationType> view_configs =
      GetTestHelper().SupportedViewConfigs();
  *view_configuration_type_count_output = view_configs.size();
  if (view_configuration_type_capacity_input == 0) {
    return XR_SUCCESS;
  }

  RETURN_IF(view_configuration_types == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "view_configuration_types is nullptr");
  RETURN_IF(view_configuration_type_capacity_input != view_configs.size(),
            XR_ERROR_SIZE_INSUFFICIENT,
            "view_configuration_type_capacity_input size is insufficient");

  // SAFETY: Test-only implementation of a C-Style API that thus has to provide
  // arrays as a pointer and a size. The sole callers are our own product/test
  // code.
  auto view_configuration_types_span = UNSAFE_BUFFERS(base::span(
      view_configuration_types, view_configuration_type_capacity_input));
  view_configuration_types_span.copy_from_nonoverlapping(view_configs);

  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrEnumerateViewConfigurationViews(
    XrInstance instance,
    XrSystemId system_id,
    XrViewConfigurationType view_configuration_type,
    uint32_t view_capacity_input,
    uint32_t* view_count_output,
    XrViewConfigurationView* views) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateInstance(instance));
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSystemId(system_id));
  RETURN_IF_XR_FAILED(
      GetTestHelper().ValidateViewConfigType(view_configuration_type));
  RETURN_IF(view_count_output == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "view_count_output is nullptr");

  const std::vector<device::OpenXrViewProperties>& view_properties =
      GetTestHelper().GetViewConfigInfo(view_configuration_type).Properties();
  *view_count_output = view_properties.size();
  if (view_capacity_input == 0) {
    return XR_SUCCESS;
  }

  RETURN_IF(view_capacity_input != view_properties.size(),
            XR_ERROR_SIZE_INSUFFICIENT, "view_capacity_input is insufficient");
  RETURN_IF(views == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrViewConfigurationView is nullptr");
  // SAFETY: Test-only implementation of a C-Style API that thus has to provide
  // arrays as a pointer and a size. The sole callers are our own product/test
  // code.
  auto views_span = UNSAFE_BUFFERS(base::span(views, view_capacity_input));
  for (uint32_t i = 0; i < view_properties.size(); i++) {
    views_span[i] = view_properties[i].GetPropertiesForTest();
  }

  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrEnumerateSwapchainFormats(XrSession session,
                                               uint32_t format_capacity_input,
                                               uint32_t* format_count_output,
                                               int64_t* formats) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  // Linux advertises both RGBA and BGRA SRGB so the Vulkan binding's format
  // selection can be tested. Windows/Android keep a single hardcoded format.
#if BUILDFLAG(IS_LINUX)
  constexpr uint32_t kNumFormats = 2;
#else
  constexpr uint32_t kNumFormats = 1;
#endif
  RETURN_IF(format_capacity_input != kNumFormats && format_capacity_input != 0,
            XR_ERROR_SIZE_INSUFFICIENT,
            "xrEnumerateSwapchainFormats does not equal length returned by "
            "previous call");
  RETURN_IF(format_count_output == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "format_count_output is nullptr");
  *format_count_output = kNumFormats;
  if (format_capacity_input == 0) {
    return XR_SUCCESS;
  }

  RETURN_IF(format_capacity_input < *format_count_output,
            XR_ERROR_SIZE_INSUFFICIENT,
            "format_capacity_input is less than required size");
  RETURN_IF(formats == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "Formats Array is nullptr");
#if BUILDFLAG(IS_WIN)
  // This is what is hardcoded in `OpenXrGraphicsBindingD3D11`.
  formats[0] = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
#elif BUILDFLAG(IS_ANDROID)
  // This is what is hardcoded in `OpenXrGraphicsBindingOpenGLES`.
  formats[0] = OpenXrTestHelper::kSwapchainFormat;
#elif BUILDFLAG(IS_LINUX)
  // SAFETY: `formats` is a caller-provided array of at least
  // `format_capacity_input` elements, which the RETURN_IFs above confirmed
  // is >= *format_count_output == kNumFormats.
  auto formats_span = UNSAFE_BUFFERS(base::span(formats, size_t{kNumFormats}));
  formats_span[0] = VK_FORMAT_R8G8B8A8_SRGB;
  formats_span[1] = VK_FORMAT_B8G8R8A8_SRGB;
#endif

  return XR_SUCCESS;
}

XrResult XRAPI_PTR
xrEnumerateSwapchainImages(XrSwapchain swapchain,
                           uint32_t image_capacity_input,
                           uint32_t* image_count_output,
                           XrSwapchainImageBaseHeader* images) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSwapchain(swapchain));
  RETURN_IF(image_capacity_input != OpenXrTestHelper::kMinSwapchainBuffering &&
                image_capacity_input != 0,
            XR_ERROR_SIZE_INSUFFICIENT,
            "xrEnumerateSwapchainImages does not equal length returned by "
            "xrCreateSwapchain");

  RETURN_IF(image_count_output == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "image_capacity_input is nullptr");
  *image_count_output = OpenXrTestHelper::kMinSwapchainBuffering;
  if (image_capacity_input == 0) {
    return XR_SUCCESS;
  }

  RETURN_IF(image_capacity_input != OpenXrTestHelper::kMinSwapchainBuffering,
            XR_ERROR_VALIDATION_FAILURE,
            "image_capacity_input is neither 0 or kMinSwapchainBuffering");
  RETURN_IF(images == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrSwapchainImageBaseHeader is nullptr");
#if BUILDFLAG(IS_WIN)
  const std::vector<Microsoft::WRL::ComPtr<ID3D11Texture2D>>& textures =
      GetTestHelper().GetSwapchainTextures();
  DCHECK_EQ(textures.size(), image_capacity_input);

  // SAFETY: Test-only implementation of a C-Style API that thus has to provide
  // arrays as a pointer and a size. The sole callers are our own product/test
  // code.
  auto images_span = UNSAFE_BUFFERS(
      base::span(reinterpret_cast<XrSwapchainImageD3D11KHR*>(images),
                 image_capacity_input));
  for (uint32_t i = 0; i < image_capacity_input; i++) {
    XrSwapchainImageD3D11KHR& image = images_span[i];

    RETURN_IF(image.type != XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR,
              XR_ERROR_VALIDATION_FAILURE,
              "XrSwapchainImageD3D11KHR type invalid");
    RETURN_IF(image.next != nullptr, XR_ERROR_VALIDATION_FAILURE,
              "XrSwapchainImageD3D11KHR next is not nullptr");

    image.texture = textures[i].Get();
  }
#elif BUILDFLAG(IS_ANDROID)
  const std::vector<uint32_t>& texture_ids =
      GetTestHelper().GetSwapchainTextureIDs(swapchain);
  DCHECK_EQ(texture_ids.size(), image_capacity_input);

  // SAFETY: Test-only implementation of a C-Style API that thus has to provide
  // arrays as a pointer and a size. The sole callers are our own product/test
  // code.
  auto images_span = UNSAFE_BUFFERS(
      base::span(reinterpret_cast<XrSwapchainImageOpenGLESKHR*>(images),
                 image_capacity_input));
  for (uint32_t i = 0; i < image_capacity_input; i++) {
    XrSwapchainImageOpenGLESKHR& image = images_span[i];

    RETURN_IF(image.type != XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR,
              XR_ERROR_VALIDATION_FAILURE,
              "XrSwapchainImageOpenGLESKHR type invalid");
    RETURN_IF(image.next != nullptr, XR_ERROR_VALIDATION_FAILURE,
              "XrSwapchainImageOpenGLESKHR next is not nullptr");

    image.image = texture_ids[i];
  }
#elif BUILDFLAG(IS_LINUX)
  // SAFETY: Test-only implementation of a C-Style API that thus has to provide
  // arrays as a pointer and a size. The sole callers are our own product/test
  // code.
  auto images_span = UNSAFE_BUFFERS(
      base::span(reinterpret_cast<XrSwapchainImageVulkan2KHR*>(images),
                 image_capacity_input));
  const std::vector<VkImage>& vk_images =
      GetTestHelper().GetSwapchainImages(swapchain);
  DCHECK_EQ(vk_images.size(), image_capacity_input);
  for (uint32_t i = 0; i < image_capacity_input; i++) {
    XrSwapchainImageVulkan2KHR& image = images_span[i];
    RETURN_IF(image.type != XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR,
              XR_ERROR_VALIDATION_FAILURE,
              "XrSwapchainImageVulkan2KHR type invalid");
    image.image = vk_images[i];
  }
#endif

  return XR_SUCCESS;
}

#if BUILDFLAG(IS_WIN)
XrResult XRAPI_PTR xrGetD3D11GraphicsRequirementsKHR(
    XrInstance instance,
    XrSystemId system_id,
    XrGraphicsRequirementsD3D11KHR* graphics_requirements) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateInstance(instance));
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSystemId(system_id));
  RETURN_IF(graphics_requirements == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrGraphicsRequirementsD3D11KHR is nullptr");
  RETURN_IF(
      graphics_requirements->type != XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR,
      XR_ERROR_VALIDATION_FAILURE,
      "XrGraphicsRequirementsD3D11KHR type invalid");
  RETURN_IF(graphics_requirements->next != nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrGraphicsRequirementsD3D11KHR next is not nullptr");

  Microsoft::WRL::ComPtr<IDXGIFactory1> dxgi_factory;
  Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
  HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(&dxgi_factory));
  DCHECK(SUCCEEDED(hr));
  if (SUCCEEDED(dxgi_factory->EnumAdapters(0, &adapter))) {
    DXGI_ADAPTER_DESC desc;
    adapter->GetDesc(&desc);
    graphics_requirements->adapterLuid = desc.AdapterLuid;

    // Require D3D11.1 to support shared NT handles.
    graphics_requirements->minFeatureLevel = D3D_FEATURE_LEVEL_11_1;

    return XR_SUCCESS;
  }

  RETURN_IF_FALSE(false, XR_ERROR_VALIDATION_FAILURE,
                  "Unable to create query DXGI Adapter");
}
#endif

XrResult XRAPI_PTR xrGetActionStateFloat(XrSession session,
                                         const XrActionStateGetInfo* get_info,
                                         XrActionStateFloat* state) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  RETURN_IF(get_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrActionStateGetInfo is nullptr");
  RETURN_IF(get_info->type != XR_TYPE_ACTION_STATE_GET_INFO,
            XR_ERROR_VALIDATION_FAILURE,
            "xrGetActionStateFloat has wrong type");
  RETURN_IF(get_info->next != nullptr, XR_ERROR_VALIDATION_FAILURE,
            "xrGetActionStateFloat next is not nullptr");
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateAction(get_info->action));
  RETURN_IF(get_info->subactionPath != XR_NULL_PATH,
            XR_ERROR_VALIDATION_FAILURE,
            "xrGetActionStateFloat has subactionPath != nullptr which is not "
            "supported by current version of test.");
  RETURN_IF_XR_FAILED(
      GetTestHelper().GetActionStateFloat(get_info->action, state));

  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrGetActionStateBoolean(XrSession session,
                                           const XrActionStateGetInfo* get_info,
                                           XrActionStateBoolean* state) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  RETURN_IF(get_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrActionStateGetInfo is nullptr");
  RETURN_IF(get_info->type != XR_TYPE_ACTION_STATE_GET_INFO,
            XR_ERROR_VALIDATION_FAILURE,
            "xrGetActionStateBoolean get_info has wrong type");
  RETURN_IF(get_info->next != nullptr, XR_ERROR_VALIDATION_FAILURE,
            "xrGetActionStateBoolean next is not nullptr");
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateAction(get_info->action));
  RETURN_IF(get_info->subactionPath != XR_NULL_PATH,
            XR_ERROR_VALIDATION_FAILURE,
            "xrGetActionStateBoolean has subactionPath != nullptr which is not "
            "supported by current version of test.");
  RETURN_IF_XR_FAILED(
      GetTestHelper().GetActionStateBoolean(get_info->action, state));

  return XR_SUCCESS;
}

XrResult XRAPI_PTR
xrGetActionStateVector2f(XrSession session,
                         const XrActionStateGetInfo* get_info,
                         XrActionStateVector2f* state) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  RETURN_IF(get_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrActionStateGetInfo is nullptr");
  RETURN_IF(get_info->type != XR_TYPE_ACTION_STATE_GET_INFO,
            XR_ERROR_VALIDATION_FAILURE,
            "xrGetActionStateVector2f get_info has wrong type");
  RETURN_IF(get_info->next != nullptr, XR_ERROR_VALIDATION_FAILURE,
            "xrGetActionStateVector2f next is not nullptr");
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateAction(get_info->action));
  RETURN_IF(
      get_info->subactionPath != XR_NULL_PATH, XR_ERROR_VALIDATION_FAILURE,
      "xrGetActionStateVector2f has subactionPath != nullptr which is not "
      "supported by current version of test.");
  RETURN_IF_XR_FAILED(
      GetTestHelper().GetActionStateVector2f(get_info->action, state));

  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrGetActionStatePose(XrSession session,
                                        const XrActionStateGetInfo* get_info,
                                        XrActionStatePose* state) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  RETURN_IF(get_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrActionStateGetInfo is nullptr");
  RETURN_IF(get_info->type != XR_TYPE_ACTION_STATE_GET_INFO,
            XR_ERROR_VALIDATION_FAILURE,
            "xrGetActionStatePose get_info has wrong type");
  RETURN_IF(get_info->next != nullptr, XR_ERROR_VALIDATION_FAILURE,
            "xrGetActionStatePose next is not nullptr");
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateAction(get_info->action));
  RETURN_IF(get_info->subactionPath != XR_NULL_PATH,
            XR_ERROR_VALIDATION_FAILURE,
            "xrGetActionStatePose has subactionPath != nullptr which is not "
            "supported by current version of test.");
  RETURN_IF_XR_FAILED(
      GetTestHelper().GetActionStatePose(get_info->action, state));

  return XR_SUCCESS;
}

XrResult XRAPI_PTR
xrGetCurrentInteractionProfile(XrSession session,
                               XrPath top_level_user_path,
                               XrInteractionProfileState* interaction_profile) {
  DVLOG(1) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  RETURN_IF(
      GetTestHelper().AttachedActionSetsSize() == 0,
      XR_ERROR_ACTIONSET_NOT_ATTACHED,
      "xrGetCurrentInteractionProfile action sets have not been attached yet");
  RETURN_IF_XR_FAILED(GetTestHelper().ValidatePath(top_level_user_path));
  RETURN_IF(interaction_profile == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrInteractionProfileState is nullptr");
  RETURN_IF(interaction_profile->type != XR_TYPE_INTERACTION_PROFILE_STATE,
            XR_ERROR_VALIDATION_FAILURE,
            "xrGetCurrentInteractionProfile type is not "
            "XR_TYPE_INTERACTION_PROFILE_STATE");
  RETURN_IF(interaction_profile->next != nullptr, XR_ERROR_VALIDATION_FAILURE,
            "xrGetCurrentInteractionProfile next is not "
            "nullptr");
  interaction_profile->interactionProfile =
      GetTestHelper().GetCurrentInteractionProfile();
  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrGetDisplayRefreshRateFB(XrSession session,
                                             float* display_refresh_rate) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  RETURN_IF(display_refresh_rate == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "display_refresh_rate is nullptr");
  *display_refresh_rate = GetTestHelper().display_refresh_rate();
  return XR_SUCCESS;
}

#if BUILDFLAG(IS_ANDROID)
XrResult XRAPI_PTR xrGetOpenGLESGraphicsRequirementsKHR(
    XrInstance instance,
    XrSystemId system_id,
    XrGraphicsRequirementsOpenGLESKHR* graphics_requirements) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateInstance(instance));
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSystemId(system_id));
  RETURN_IF(graphics_requirements == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "graphicsRequirements object must not be nullptr");
  return XR_SUCCESS;
}
#endif

XrResult XRAPI_PTR
xrGetReferenceSpaceBoundsRect(XrSession session,
                              XrReferenceSpaceType refernece_space_type,
                              XrExtent2Df* bounds) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  RETURN_IF(refernece_space_type != XR_REFERENCE_SPACE_TYPE_STAGE,
            XR_ERROR_REFERENCE_SPACE_UNSUPPORTED,
            "xrGetReferenceSpaceBoundsRect type is not stage");
  RETURN_IF(bounds == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrExtent2Df is nullptr");
  bounds->width = 0;
  bounds->height = 0;
  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrGetViewConfigurationProperties(
    XrInstance instance,
    XrSystemId system_id,
    XrViewConfigurationType view_configuration_type,
    XrViewConfigurationProperties* configuration_properties) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateInstance(instance));
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSystemId(system_id));
  RETURN_IF(
      view_configuration_type != XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
      XR_ERROR_VALIDATION_FAILURE, "viewConfigurationType must be stereo");
  RETURN_IF(
      configuration_properties->type != XR_TYPE_VIEW_CONFIGURATION_PROPERTIES,
      XR_ERROR_VALIDATION_FAILURE,
      "XrViewConfigurationProperties.type must be "
      "XR_TYPE_VIEW_CONFIGURATION_PROPERTIES");
  RETURN_IF(configuration_properties->next != nullptr,
            XR_ERROR_VALIDATION_FAILURE,
            "XrViewConfigurationProperties.next must be nullptr");
  configuration_properties->viewConfigurationType =
      XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
  configuration_properties->fovMutable = XR_TRUE;
  return XR_SUCCESS;
}

XrResult XRAPI_PTR
xrGetVisibilityMaskKHR(XrSession session,
                       XrViewConfigurationType viewConfigurationType,
                       uint32_t viewIndex,
                       XrVisibilityMaskTypeKHR visibilityMaskType,
                       XrVisibilityMaskKHR* visibilityMask) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  RETURN_IF_XR_FAILED(
      GetTestHelper().ValidateViewConfigType(viewConfigurationType));
  RETURN_IF(visibilityMask == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrVisibilityMaskKHR is nullptr");
  RETURN_IF(visibilityMask->type != XR_TYPE_VISIBILITY_MASK_KHR,
            XR_ERROR_VALIDATION_FAILURE,
            "xrGetVisibilityMaskKHR visibilityMask type invalid");

  return GetTestHelper().GetVisibilityMask(viewConfigurationType, viewIndex,
                                           visibilityMaskType, visibilityMask);
}

XrResult XRAPI_PTR xrGetSystem(XrInstance instance,
                               const XrSystemGetInfo* get_info,
                               XrSystemId* system_id) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateInstance(instance));
  RETURN_IF(get_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrSystemGetInfo is nullptr");
  RETURN_IF(get_info->type != XR_TYPE_SYSTEM_GET_INFO,
            XR_ERROR_VALIDATION_FAILURE, "XrSystemGetInfo type invalid");
  RETURN_IF(get_info->next != nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrSystemGetInfo next is not nullptr");
  RETURN_IF(get_info->formFactor != XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY,
            XR_ERROR_VALIDATION_FAILURE, "XrSystemGetInfo formFactor invalid");

  RETURN_IF(system_id == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrSystemId is nullptr");
  *system_id = GetTestHelper().GetSystemId();

  return XR_SUCCESS;
}

XrResult XRAPI_PTR
xrGetSystemProperties(XrInstance instance,
                      XrSystemId system_id,
                      XrSystemProperties* system_properties) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateInstance(instance));
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSystemId(system_id));
  RETURN_IF(system_properties == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrSystemProperties is nullptr");
  RETURN_IF(system_properties->type != XR_TYPE_SYSTEM_PROPERTIES,
            XR_ERROR_VALIDATION_FAILURE, "XrSystemProperties type invalid");

  *system_properties = GetTestHelper().GetSystemProperties();
  system_properties->systemId = system_id;
  system_properties->graphicsProperties.maxLayerCount = 16;

  return XR_SUCCESS;
}

XrResult XRAPI_PTR
xrLocateHandJointsEXT(XrHandTrackerEXT hand_tracker,
                      const XrHandJointsLocateInfoEXT* locate_info,
                      XrHandJointLocationsEXT* locations) {
  DVLOG(2) << __func__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateHandTracker(hand_tracker));
  RETURN_IF(locate_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrHandJointsLocateInfoEXT is nullptr");
  RETURN_IF(locations == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrHandJointLocationsEXT is nullptr");
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSpace(locate_info->baseSpace));
  GetTestHelper().LocateJoints(hand_tracker, locate_info, locations);
  // No tests actually use hand joint data, so we leave them unpopulated at this
  // time.
  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrLocateSpace(XrSpace space,
                                 XrSpace base_space,
                                 XrTime time,
                                 XrSpaceLocation* location) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSpace(space));
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSpace(base_space));
  RETURN_IF_XR_FAILED(GetTestHelper().ValidatePredictedDisplayTime(time));

  RETURN_IF(location == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrSpaceLocation is nullptr");
  GetTestHelper().LocateSpace(space, &(location->pose));

  location->locationFlags = OpenXrTestHelper::kValidTrackedPoseFlags;

  if (location->next) {
    auto* velocity = static_cast<XrSpaceVelocity*>(location->next);
    RETURN_IF(velocity->type != XR_TYPE_SPACE_VELOCITY,
              XR_ERROR_VALIDATION_FAILURE,
              "xrLocateSpace only supports chaining XrSpaceVelocity for test");
    GetTestHelper().LocateSpaceVelocity(space, velocity);
  }

  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrLocateViews(XrSession session,
                                 const XrViewLocateInfo* view_locate_info,
                                 XrViewState* view_state,
                                 uint32_t view_capacity_input,
                                 uint32_t* view_count_output,
                                 XrView* views) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  RETURN_IF(view_locate_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrViewLocateInfo is nullptr");
  RETURN_IF(view_locate_info->type != XR_TYPE_VIEW_LOCATE_INFO,
            XR_ERROR_VALIDATION_FAILURE,
            "xrLocateViews view_locate_info type invalid");
  RETURN_IF(view_locate_info->next != nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrViewLocateInfo next is not nullptr");
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateViewConfigType(
      view_locate_info->viewConfigurationType));
  RETURN_IF_XR_FAILED(GetTestHelper().ValidatePredictedDisplayTime(
      view_locate_info->displayTime));
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSpace(view_locate_info->space));
  RETURN_IF(view_state == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrViewState is nullptr");
  RETURN_IF(view_count_output == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "view_count_output is nullptr");

  const device::OpenXrViewConfiguration& view_config =
      GetTestHelper().GetViewConfigInfo(
          view_locate_info->viewConfigurationType);
  const std::vector<XrView>& view_config_views = view_config.Views();
  *view_count_output = view_config_views.size();
  if (view_capacity_input == 0) {
    return XR_SUCCESS;
  }

  RETURN_IF(view_capacity_input != view_config_views.size(),
            XR_ERROR_SIZE_INSUFFICIENT,
            "view_capacity_input is neither 0 or OpenXrTestHelper::kViewCount");
  RETURN_IF_XR_FAILED(
      GetTestHelper().ValidateViews(view_capacity_input, views));
  RETURN_IF_FALSE(
      GetTestHelper().UpdateViews(view_locate_info->viewConfigurationType,
                                  views, view_capacity_input),
      XR_ERROR_VALIDATION_FAILURE, "xrLocateViews UpdateViews failed");
  view_state->viewStateFlags =
      XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_VALID_BIT;

  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrPollEvent(XrInstance instance,
                               XrEventDataBuffer* event_data) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateInstance(instance));

  return GetTestHelper().PollEvent(event_data);
}

XrResult XRAPI_PTR xrRequestDisplayRefreshRateFB(XrSession session,
                                                 float display_refresh_rate) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  return GetTestHelper().RequestDisplayRefreshRate(display_refresh_rate);
}

XrResult XRAPI_PTR
xrReleaseSwapchainImage(XrSwapchain swapchain,
                        const XrSwapchainImageReleaseInfo* release_info) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSwapchain(swapchain));
  RETURN_IF(release_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrSwapchainImageReleaseInfo is nullptr");
  RETURN_IF(release_info->type != XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO,
            XR_ERROR_VALIDATION_FAILURE,
            "XrSwapchainImageReleaseInfo type invalid");
  RETURN_IF(release_info->next != nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrSwapchainImageReleaseInfo next is not nullptr");

  return GetTestHelper().ReleaseSwapchainImage(swapchain);
}

XrResult XRAPI_PTR xrSuggestInteractionProfileBindings(
    XrInstance instance,
    const XrInteractionProfileSuggestedBinding* suggested_bindings) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateInstance(instance));
  RETURN_IF(suggested_bindings == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrInteractionProfileSuggestedBinding is nullptr");
  RETURN_IF(
      suggested_bindings->type != XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING,
      XR_ERROR_VALIDATION_FAILURE,
      "xrSetInteractionProfileSuggestedBindings type invalid");
  RETURN_IF(suggested_bindings->next != nullptr, XR_ERROR_VALIDATION_FAILURE,
            "xrSetInteractionProfileSuggestedBindings next is not nullptr");
  RETURN_IF_XR_FAILED(
      GetTestHelper().ValidatePath(suggested_bindings->interactionProfile));

  RETURN_IF(suggested_bindings->suggestedBindings == nullptr,
            XR_ERROR_VALIDATION_FAILURE,
            "XrInteractionProfileSuggestedBinding has nullptr "
            "XrActionSuggestedBinding");
  RETURN_IF(GetTestHelper().AttachedActionSetsSize() != 0,
            XR_ERROR_ACTIONSETS_ALREADY_ATTACHED,
            "xrSuggestInteractionProfileBindings called after "
            "xrAttachSessionActionSets");
  // SAFETY: Test-only implementation of a C-Style API that thus has to provide
  // arrays as a pointer and a size. The sole callers are our own product/test
  // code.
  auto suggested_bindings_span =
      UNSAFE_BUFFERS(base::span(suggested_bindings->suggestedBindings,
                                suggested_bindings->countSuggestedBindings));
  for (XrActionSuggestedBinding suggested_binding : suggested_bindings_span) {
    RETURN_IF_XR_FAILED(GetTestHelper().BindActionAndPath(
        suggested_bindings->interactionProfile, suggested_binding));
  }

  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrStringToPath(XrInstance instance,
                                  const char* path_string,
                                  XrPath* path) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateInstance(instance));
  RETURN_IF(path == nullptr, XR_ERROR_VALIDATION_FAILURE, "path is nullptr");
  *path = GetTestHelper().GetPath(path_string);

  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrPathToString(XrInstance instance,
                                  XrPath path,
                                  uint32_t buffer_capacity_input,
                                  uint32_t* buffer_count_output,
                                  char* buffer) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateInstance(instance));
  RETURN_IF_XR_FAILED(GetTestHelper().ValidatePath(path));

  std::string path_string = GetTestHelper().PathToString(path);
  RETURN_IF(buffer_count_output == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "buffer_count_output is nullptr");
  // OpenXR spec counts terminating '\0'
  *buffer_count_output = path_string.size() + 1;
  if (buffer_capacity_input == 0) {
    return XR_SUCCESS;
  }

  RETURN_IF(
      buffer_capacity_input <= path_string.size(), XR_ERROR_SIZE_INSUFFICIENT,
      "xrPathToString inputsize is not large enough to hold the output string");
  // SAFETY: OpenXR requires the caller to provide `buffer_capacity_input`
  // writable bytes when querying the path string.
  auto dest = UNSAFE_BUFFERS(base::span(buffer, buffer_capacity_input));
  size_t copied_size = base::strlcpy(dest, path_string);
  DCHECK_LT(copied_size, *buffer_count_output);

  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrSyncActions(XrSession session,
                                 const XrActionsSyncInfo* sync_info) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  RETURN_IF(sync_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrActionsSyncInfo is nullptr");
  RETURN_IF(sync_info->type != XR_TYPE_ACTIONS_SYNC_INFO,
            XR_ERROR_VALIDATION_FAILURE, "XrActionsSyncInfo type invalid");
  RETURN_IF(sync_info->next != nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrActionsSyncInfo next is not nullptr");
  RETURN_IF(sync_info->activeActionSets == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrActionsSyncInfo activeActionSets is nullptr");

  // SAFETY: Test-only implementation of a C-Style API that thus has to provide
  // arrays as a pointer and a size. The sole callers are our own product/test
  // code.
  auto active_action_sets = UNSAFE_BUFFERS(base::span(
      sync_info->activeActionSets, sync_info->countActiveActionSets));
  for (XrActiveActionSet action_set : active_action_sets) {
    RETURN_IF(
        action_set.subactionPath != XR_NULL_PATH, XR_ERROR_VALIDATION_FAILURE,
        "xrSyncActionData does not support use of subactionPath for test yet");
    RETURN_IF_XR_FAILED(GetTestHelper().SyncActionData(action_set.actionSet));
  }

  return XR_SUCCESS;
}

XrResult XRAPI_PTR xrWaitFrame(XrSession session,
                               const XrFrameWaitInfo* frame_wait_info,
                               XrFrameState* frame_state) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSession(session));
  RETURN_IF_FALSE(GetTestHelper().UpdateData(), XR_ERROR_VALIDATION_FAILURE,
                  "xrWaitFrame can't receive data from test");
  RETURN_IF(frame_wait_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrFrameWaitInfo is nullptr");
  RETURN_IF(frame_wait_info->type != XR_TYPE_FRAME_WAIT_INFO,
            XR_ERROR_VALIDATION_FAILURE, "frame_wait_info type invalid");
  RETURN_IF(frame_state == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrFrameState is nullptr");
  RETURN_IF(frame_state->type != XR_TYPE_FRAME_STATE,
            XR_ERROR_VALIDATION_FAILURE, "XR_TYPE_FRAME_STATE type invalid");

  if (frame_state->next != nullptr) {
    // If a next pointer is specified, secondary views are active.
    XrSecondaryViewConfigurationFrameStateMSFT* secondary_frame_state =
        reinterpret_cast<XrSecondaryViewConfigurationFrameStateMSFT*>(
            frame_state->next);
    RETURN_IF(secondary_frame_state->type !=
                  XR_TYPE_SECONDARY_VIEW_CONFIGURATION_FRAME_STATE_MSFT,
              XR_ERROR_VALIDATION_FAILURE,
              "XrSecondaryViewConfigurationFrameStateMSFT type invalid");
    RETURN_IF(secondary_frame_state->next != nullptr,
              XR_ERROR_VALIDATION_FAILURE,
              "XrSecondaryViewConfigurationFrameStateMSFT next is not nullptr");
    RETURN_IF(secondary_frame_state->viewConfigurationStates == nullptr,
              XR_ERROR_VALIDATION_FAILURE,
              "XrSecondaryViewConfigurationFrameStateMSFT "
              "viewConfigurationStates must point to an array");

    RETURN_IF_XR_FAILED(GetTestHelper().GetSecondaryConfigStates(
        secondary_frame_state->viewConfigurationCount,
        secondary_frame_state->viewConfigurationStates));
  }

  frame_state->predictedDisplayTime =
      GetTestHelper().NextPredictedDisplayTime();

  return XR_SUCCESS;
}

XrResult XRAPI_PTR
xrWaitSwapchainImage(XrSwapchain swapchain,
                     const XrSwapchainImageWaitInfo* wait_info) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSwapchain(swapchain));
  RETURN_IF(wait_info == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "XrSwapchainImageWaitInfo is nullptr");
  RETURN_IF(wait_info->type != XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO,
            XR_ERROR_VALIDATION_FAILURE, "xrWaitSwapchainImage type invalid");
  RETURN_IF(wait_info->type != XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO,
            XR_ERROR_VALIDATION_FAILURE,
            "xrWaitSwapchainImage next is nullptr");
  RETURN_IF(wait_info->timeout <= 0, XR_ERROR_VALIDATION_FAILURE,
            "xrWaitSwapchainImage timeout must be greater than 0");

  return XR_SUCCESS;
}

#if BUILDFLAG(IS_LINUX)
// --- XR_KHR_vulkan_enable2 pass-through implementations ----------------------
// These forward Vulkan creation calls to the real Vulkan loader so that unit
// tests can work with actual VkInstance/VkDevice handles (via SwiftShader).

XrResult XRAPI_PTR xrGetVulkanGraphicsRequirements2KHR(
    XrInstance instance,
    XrSystemId systemId,
    XrGraphicsRequirementsVulkanKHR* graphicsRequirements) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateInstance(instance));
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateSystemId(systemId));
  RETURN_IF(graphicsRequirements == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "graphicsRequirements is nullptr");
  graphicsRequirements->type = XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR;
  graphicsRequirements->next = nullptr;
  graphicsRequirements->minApiVersionSupported = XR_MAKE_VERSION(1, 0, 0);
  graphicsRequirements->maxApiVersionSupported = XR_MAKE_VERSION(1, 3, 0);
  return XR_SUCCESS;
}

XrResult XRAPI_PTR
xrCreateVulkanInstanceKHR(XrInstance instance,
                          const XrVulkanInstanceCreateInfoKHR* createInfo,
                          VkInstance* vulkanInstance,
                          VkResult* vulkanResult) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateInstance(instance));
  RETURN_IF(createInfo == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "createInfo is nullptr");
  RETURN_IF(vulkanInstance == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "vulkanInstance is nullptr");
  RETURN_IF(vulkanResult == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "vulkanResult is nullptr");
  RETURN_IF(!createInfo->pfnGetInstanceProcAddr, XR_ERROR_VALIDATION_FAILURE,
            "pfnGetInstanceProcAddr is null");

  // Stash the getter so xrGetVulkanGraphicsDevice2KHR can use it later.
  GetTestHelper().SetVulkanGetInstanceProcAddr(
      createInfo->pfnGetInstanceProcAddr);

  auto pfn_create_instance = reinterpret_cast<PFN_vkCreateInstance>(
      createInfo->pfnGetInstanceProcAddr(VK_NULL_HANDLE, "vkCreateInstance"));
  if (!pfn_create_instance) {
    *vulkanResult = VK_ERROR_INITIALIZATION_FAILED;
    return XR_ERROR_RUNTIME_FAILURE;
  }
  *vulkanResult =
      pfn_create_instance(createInfo->vulkanCreateInfo,
                          createInfo->vulkanAllocator, vulkanInstance);
  if (*vulkanResult == VK_SUCCESS) {
    GetTestHelper().SetVulkanInstance(*vulkanInstance);
  }
  return (*vulkanResult == VK_SUCCESS) ? XR_SUCCESS : XR_ERROR_RUNTIME_FAILURE;
}

XrResult XRAPI_PTR
xrGetVulkanGraphicsDevice2KHR(XrInstance instance,
                              const XrVulkanGraphicsDeviceGetInfoKHR* getInfo,
                              VkPhysicalDevice* vulkanPhysicalDevice) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateInstance(instance));
  RETURN_IF(getInfo == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "getInfo is nullptr");
  RETURN_IF(vulkanPhysicalDevice == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "vulkanPhysicalDevice is nullptr");
  PFN_vkGetInstanceProcAddr get_instance_proc_addr =
      GetTestHelper().GetVulkanGetInstanceProcAddr();
  RETURN_IF(!get_instance_proc_addr, XR_ERROR_RUNTIME_FAILURE,
            "vkGetInstanceProcAddr not available — call "
            "xrCreateVulkanInstanceKHR first");

  auto pfn_enumerate =
      reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(get_instance_proc_addr(
          getInfo->vulkanInstance, "vkEnumeratePhysicalDevices"));
  if (!pfn_enumerate) {
    return XR_ERROR_RUNTIME_FAILURE;
  }

  uint32_t count = 0;
  pfn_enumerate(getInfo->vulkanInstance, &count, nullptr);
  if (count == 0) {
    return XR_ERROR_RUNTIME_FAILURE;
  }

  std::vector<VkPhysicalDevice> devices(count);
  pfn_enumerate(getInfo->vulkanInstance, &count, devices.data());
  *vulkanPhysicalDevice = devices[0];
  return XR_SUCCESS;
}

XrResult XRAPI_PTR
xrCreateVulkanDeviceKHR(XrInstance instance,
                        const XrVulkanDeviceCreateInfoKHR* createInfo,
                        VkDevice* vulkanDevice,
                        VkResult* vulkanResult) {
  DVLOG(2) << __FUNCTION__;
  RETURN_IF_XR_FAILED(GetTestHelper().ValidateInstance(instance));
  RETURN_IF(createInfo == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "createInfo is nullptr");
  RETURN_IF(vulkanDevice == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "vulkanDevice is nullptr");
  RETURN_IF(vulkanResult == nullptr, XR_ERROR_VALIDATION_FAILURE,
            "vulkanResult is nullptr");
  RETURN_IF(!createInfo->pfnGetInstanceProcAddr, XR_ERROR_VALIDATION_FAILURE,
            "pfnGetInstanceProcAddr is null");

  // vkCreateDevice must be resolved through the VkInstance stored from
  // xrCreateVulkanInstanceKHR.
  auto pfn_create_device =
      reinterpret_cast<PFN_vkCreateDevice>(createInfo->pfnGetInstanceProcAddr(
          GetTestHelper().GetVulkanInstance(), "vkCreateDevice"));
  if (!pfn_create_device) {
    *vulkanResult = VK_ERROR_INITIALIZATION_FAILED;
    return XR_ERROR_RUNTIME_FAILURE;
  }
  *vulkanResult = pfn_create_device(createInfo->vulkanPhysicalDevice,
                                    createInfo->vulkanCreateInfo,
                                    createInfo->vulkanAllocator, vulkanDevice);
  return (*vulkanResult == VK_SUCCESS) ? XR_SUCCESS : XR_ERROR_RUNTIME_FAILURE;
}

// --- end XR_KHR_vulkan_enable2 -----------------------------------------------
#endif  // BUILDFLAG(IS_LINUX)

// Getter for extension methods. Casts the correct function dynamically based on
// the method name provided.
// Please add new OpenXR APIs below in alphabetical order.
#define TRY_LOAD_METHOD(method_name)                                 \
  do {                                                               \
    if (name_view == std::string_view(#method_name)) {               \
      *function = reinterpret_cast<PFN_xrVoidFunction>(method_name); \
      return XR_SUCCESS;                                             \
    }                                                                \
  } while (false)

XrResult XRAPI_PTR xrGetInstanceProcAddr(XrInstance instance,
                                         const char* name,
                                         PFN_xrVoidFunction* function) {
  std::string_view name_view(name);
  TRY_LOAD_METHOD(xrAcquireSwapchainImage);
  TRY_LOAD_METHOD(xrAttachSessionActionSets);
  TRY_LOAD_METHOD(xrBeginFrame);
  TRY_LOAD_METHOD(xrBeginSession);
#if !BUILDFLAG(IS_WIN)
  TRY_LOAD_METHOD(xrConvertTimeToTimespecTimeKHR);
#endif
  TRY_LOAD_METHOD(xrCreateAction);
  TRY_LOAD_METHOD(xrCreateActionSet);
  TRY_LOAD_METHOD(xrCreateActionSpace);
  TRY_LOAD_METHOD(xrCreateHandTrackerEXT);
  TRY_LOAD_METHOD(xrCreateInstance);
  TRY_LOAD_METHOD(xrCreateReferenceSpace);
  TRY_LOAD_METHOD(xrCreateSession);
  TRY_LOAD_METHOD(xrCreateSwapchain);
#if BUILDFLAG(IS_LINUX)
  TRY_LOAD_METHOD(xrCreateVulkanDeviceKHR);
  TRY_LOAD_METHOD(xrCreateVulkanInstanceKHR);
#endif
  TRY_LOAD_METHOD(xrDestroyActionSet);
  TRY_LOAD_METHOD(xrDestroyHandTrackerEXT);
  TRY_LOAD_METHOD(xrDestroyInstance);
  TRY_LOAD_METHOD(xrDestroySession);
  TRY_LOAD_METHOD(xrDestroySpace);
  TRY_LOAD_METHOD(xrDestroySwapchain);
  TRY_LOAD_METHOD(xrEndFrame);
  TRY_LOAD_METHOD(xrEndSession);
  TRY_LOAD_METHOD(xrEnumerateDisplayRefreshRatesFB);
  TRY_LOAD_METHOD(xrEnumerateEnvironmentBlendModes);
  TRY_LOAD_METHOD(xrEnumerateInstanceExtensionProperties);
  TRY_LOAD_METHOD(xrEnumerateSwapchainFormats);
  TRY_LOAD_METHOD(xrEnumerateSwapchainImages);
  TRY_LOAD_METHOD(xrEnumerateViewConfigurations);
  TRY_LOAD_METHOD(xrEnumerateViewConfigurationViews);
#if BUILDFLAG(IS_WIN)
  TRY_LOAD_METHOD(xrGetD3D11GraphicsRequirementsKHR);
#endif
  TRY_LOAD_METHOD(xrGetActionStateFloat);
  TRY_LOAD_METHOD(xrGetActionStateBoolean);
  TRY_LOAD_METHOD(xrGetActionStateVector2f);
  TRY_LOAD_METHOD(xrGetActionStatePose);
  TRY_LOAD_METHOD(xrGetCurrentInteractionProfile);
  TRY_LOAD_METHOD(xrGetDisplayRefreshRateFB);
#if BUILDFLAG(IS_ANDROID)
  TRY_LOAD_METHOD(xrGetOpenGLESGraphicsRequirementsKHR);
#endif
  TRY_LOAD_METHOD(xrGetReferenceSpaceBoundsRect);
  TRY_LOAD_METHOD(xrGetViewConfigurationProperties);
  TRY_LOAD_METHOD(xrGetVisibilityMaskKHR);
#if BUILDFLAG(IS_LINUX)
  TRY_LOAD_METHOD(xrGetVulkanGraphicsDevice2KHR);
  TRY_LOAD_METHOD(xrGetVulkanGraphicsRequirements2KHR);
#endif
  TRY_LOAD_METHOD(xrGetSystem);
  TRY_LOAD_METHOD(xrGetSystemProperties);
  TRY_LOAD_METHOD(xrLocateHandJointsEXT);
  TRY_LOAD_METHOD(xrLocateSpace);
  TRY_LOAD_METHOD(xrLocateViews);
  TRY_LOAD_METHOD(xrPollEvent);
  TRY_LOAD_METHOD(xrReleaseSwapchainImage);
  TRY_LOAD_METHOD(xrRequestDisplayRefreshRateFB);
  TRY_LOAD_METHOD(xrSuggestInteractionProfileBindings);
  TRY_LOAD_METHOD(xrStringToPath);
  TRY_LOAD_METHOD(xrPathToString);
  TRY_LOAD_METHOD(xrSyncActions);
  TRY_LOAD_METHOD(xrWaitFrame);
  TRY_LOAD_METHOD(xrWaitSwapchainImage);

  return XR_ERROR_FUNCTION_UNSUPPORTED;
}

#undef TRY_LOAD_METHOD

}  // namespace openxr_mock

PFN_xrGetInstanceProcAddr GetMockXrGetInstanceProcAddr() {
  return &openxr_mock::xrGetInstanceProcAddr;
}
