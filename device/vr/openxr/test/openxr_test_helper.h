// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef DEVICE_VR_OPENXR_TEST_OPENXR_TEST_HELPER_H_
#define DEVICE_VR_OPENXR_TEST_OPENXR_TEST_HELPER_H_

#include <array>
#include <memory>
#include <optional>
#include <queue>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "base/synchronization/lock.h"
#include "device/vr/openxr/openxr_platform.h"
#include "device/vr/openxr/openxr_view_configuration.h"
#include "device/vr/public/mojom/test/xr_test_hook.test-mojom.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/shared_remote.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/openxr/src/include/openxr/openxr.h"
#include "third_party/skia/include/core/SkColor.h"

#if BUILDFLAG(IS_WIN)
#include <wrl.h>
#endif

#if BUILDFLAG(IS_ANDROID)
#include "ui/gl/gl_bindings.h"
#endif

namespace gfx {
class Transform;
}  // namespace gfx

class OpenXrTestHelper {
 public:
  static OpenXrTestHelper& Get();

  OpenXrTestHelper();
  ~OpenXrTestHelper();

  // Because the test helper isn't intended to be recreated, even if an instance
  // is destroyed, this should be called whenever a session is/would have been
  // terminated regardless of the path it took to be terminated; otherwise, it
  // may not be possible to request a new session.
  void Reset();
  void TestFailure();

  // TestHookRegistration
  void SetTestHook(mojo::PendingRemote<device_test::mojom::XRTestHook> hook);

  // Moves the session to STOPPING, as a runtime does when it stops a session.
  // After the app calls xrEndSession(), the session becomes IDLE and then
  // `state_after_end`: READY to run again, or EXITING. With nullopt, it stays
  // IDLE until MakeSessionReady().
  void StopSession(std::optional<XrSessionState> state_after_end);
  // Moves an IDLE session to READY. A session that is still STOPPING becomes
  // READY once the app calls xrEndSession().
  void MakeSessionReady();

  // Helper methods called by the mock OpenXR runtime. These methods will
  // call back into the test hook, thus communicating with the test object
  // on the browser process side.
  void OnPresentedFrame(const XrFrameEndInfo* frame_end_info);

  // Helper methods called by the mock OpenXR runtime to query or set the
  // state of the runtime.

  XrSystemId GetSystemId();
  XrSystemProperties GetSystemProperties();

  XrSwapchain CreateSwapchain(const XrSwapchainCreateInfo& create_info);
  XrResult DestroySwapchain(XrSwapchain);
  XrInstance CreateInstance();
  XrResult DestroyInstance(XrInstance instance);
  XrResult CreateSession(XrSession* session);
  XrResult DestroySession(XrSession session);
  XrResult GetActionStateFloat(XrAction action, XrActionStateFloat* data) const;
  XrResult GetActionStateBoolean(XrAction action,
                                 XrActionStateBoolean* data) const;
  XrResult GetActionStateVector2f(XrAction action,
                                  XrActionStateVector2f* data) const;
  XrResult GetActionStatePose(XrAction action, XrActionStatePose* data) const;
  XrResult CreateActionSpace(
      const XrActionSpaceCreateInfo& action_space_create_info,
      XrSpace* space);
  XrSpace CreateReferenceSpace(XrReferenceSpaceType type);
  XrResult DestroySpace(XrSpace space);
  XrResult CreateAction(XrActionSet action_set,
                        const XrActionCreateInfo& create_info,
                        XrAction* action);
  XrActionSet CreateActionSet(const XrActionSetCreateInfo& create_info);
  XrResult DestroyActionSet(XrActionSet action_set);
  XrPath GetPath(std::string path_string);
  XrPath GetCurrentInteractionProfile();
  XrHandTrackerEXT CreateHandTracker(XrHandEXT hand);
  XrResult DestroyHandTracker(XrHandTrackerEXT hand_tracker);

  device::OpenXrViewConfiguration& GetViewConfigInfo(
      XrViewConfigurationType view_config);
  std::vector<XrViewConfigurationType> SupportedViewConfigs() const;
  XrResult GetSecondaryConfigStates(
      uint32_t count,
      XrSecondaryViewConfigurationStateMSFT* raw_states) const;
  XrViewConfigurationType PrimaryViewConfig() const;
  XrResult GetVisibilityMask(XrViewConfigurationType view_configuration_type,
                             uint32_t view_index,
                             XrVisibilityMaskTypeKHR visibility_mask_type,
                             XrVisibilityMaskKHR* visibility_mask);

  XrResult BeginSession(
      const std::vector<XrViewConfigurationType>& view_configs);
  XrResult EndSession();
  XrResult BeginFrame();
  XrResult EndFrame();
  XrSession session() { return session_; }

  XrResult BindActionAndPath(XrPath interaction_profile_path,
                             XrActionSuggestedBinding binding);

  XrResult AttachActionSets(const XrSessionActionSetsAttachInfo& attach_info);
  uint32_t AttachedActionSetsSize() const;
  XrResult SyncActionData(XrActionSet action_set);
  void LocateSpace(XrSpace space, XrPosef* pose);
  // Fills in the velocity that the test set for `space`, if any.
  void LocateSpaceVelocity(XrSpace space, XrSpaceVelocity* velocity);
  std::string PathToString(XrPath path) const;
  bool UpdateData();
  bool UpdateViews(XrViewConfigurationType view_config_type,
                   XrView views[],
                   uint32_t size);
#if BUILDFLAG(IS_WIN)
  void SetD3DDevice(ID3D11Device* d3d_device);
  const std::vector<Microsoft::WRL::ComPtr<ID3D11Texture2D>>&
  GetSwapchainTextures() const;
#endif
#if BUILDFLAG(IS_ANDROID)
  void SetOpenGLESInfo(EGLDisplay display, EGLContext context);
  const std::vector<uint32_t>& GetSwapchainTextureIDs(XrSwapchain swapchain);
#endif
#if BUILDFLAG(IS_LINUX)
  // Stashed from xrCreateVulkanInstanceKHR so the later Vulkan device calls
  // can resolve functions without the caller passing them back in.
  void SetVulkanGetInstanceProcAddr(PFN_vkGetInstanceProcAddr proc_addr);
  void SetVulkanInstance(VkInstance vk_instance);
  PFN_vkGetInstanceProcAddr GetVulkanGetInstanceProcAddr() const;
  VkInstance GetVulkanInstance() const;
  // Swapchain images are created on and read back with this device.
  void SetVulkanDevice(VkPhysicalDevice physical_device,
                       VkDevice device,
                       uint32_t queue_family_index,
                       uint32_t queue_index);
  const std::vector<VkImage>& GetSwapchainImages(XrSwapchain swapchain);
#endif

  uint32_t NextSwapchainImageIndex(XrSwapchain swapchain);
  XrResult ReleaseSwapchainImage(XrSwapchain swapchain);
  XrTime NextPredictedDisplayTime();

  void UpdateEventQueue();
  XrResult PollEvent(XrEventDataBuffer* event_data);

  float display_refresh_rate() const { return display_refresh_rate_; }
  XrResult RequestDisplayRefreshRate(float rate);

  void LocateJoints(XrHandTrackerEXT hand_tracker,
                    const XrHandJointsLocateInfoEXT* locate_info,
                    XrHandJointLocationsEXT* locations);

  // Methods that validate the parameter with the current state of the runtime.
  XrResult ValidateAction(XrAction action) const;
  XrResult ValidateActionCreateInfo(
      const XrActionCreateInfo& create_info) const;
  XrResult ValidateActionSet(XrActionSet action_set) const;
  XrResult ValidateActionSetCreateInfo(
      const XrActionSetCreateInfo& create_info) const;
  XrResult ValidateActionSetNotAttached(XrActionSet action_set) const;
  XrResult ValidateActionSpaceCreateInfo(
      const XrActionSpaceCreateInfo& create_info) const;
  XrResult ValidateHandTracker(XrHandTrackerEXT hand_tracker) const;
  XrResult ValidateInstance(XrInstance instance) const;
  XrResult ValidateSystemId(XrSystemId system_id) const;
  XrResult ValidateSession(XrSession session) const;
  XrResult ValidateSwapchain(XrSwapchain swapchain) const;
  XrResult ValidateSpace(XrSpace space) const;
  XrResult ValidatePath(XrPath path) const;
  XrResult ValidatePredictedDisplayTime(XrTime time) const;
  XrResult ValidateXrCompositionLayerProjection(
      XrViewConfigurationType view_config,
      const XrCompositionLayerProjection& projection_layer);
  XrResult ValidateXrCompositionLayerQuad(
      const XrCompositionLayerQuad& quad_layer);
  XrResult ValidateXrCompositionLayerCylinder(
      const XrCompositionLayerCylinderKHR& cylinder_layer);
  XrResult ValidateXrCompositionLayerEquirect2(
      const XrCompositionLayerEquirect2KHR& equirect_layer);
  XrResult ValidateXrCompositionLayerCube(
      const XrCompositionLayerCubeKHR& cube_layer);
  XrResult ValidateXrPosefIsIdentity(const XrPosef& pose) const;
  XrResult ValidateViews(uint32_t view_capacity_input, XrView* views) const;
  XrResult ValidateViewConfigType(XrViewConfigurationType view_config) const;

  // Properties of the mock OpenXR runtime that do not change are created
  static const std::vector<const char*>& GetSupportedExtensions();

  static constexpr uint32_t kPrimaryViewDimension = 128;
  static constexpr uint32_t kSecondaryViewDimension = 64;

  static constexpr uint32_t kSwapCount = 1;
  static constexpr uint32_t kMinSwapchainBuffering = 3;

  static constexpr XrEnvironmentBlendMode kEnvironmentBlendMode =
      XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
  static constexpr std::array<float, 3> kDisplayRefreshRates = {72.0f, 90.0f,
                                                                120.0f};
  static constexpr const char* kLocalReferenceSpacePath =
      "/reference_space/local";
  static constexpr const char* kStageReferenceSpacePath =
      "/reference_space/stage";
  static constexpr const char* kViewReferenceSpacePath =
      "/reference_space/view";
  static constexpr const char* kUnboundedReferenceSpacePath =
      "/reference_space/unbounded";
  static constexpr XrSystemProperties kSystemProperties = {
      XR_TYPE_SYSTEM_PROPERTIES, nullptr,           0, 0xBADFACE, "Test System",
      {2048, 2048, 1},           {XR_TRUE, XR_TRUE}};


  static constexpr XrSpaceLocationFlags kValidTrackedPoseFlags =
      XR_SPACE_LOCATION_ORIENTATION_VALID_BIT |
      XR_SPACE_LOCATION_POSITION_VALID_BIT |
      XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT |
      XR_SPACE_LOCATION_POSITION_TRACKED_BIT;

#if BUILDFLAG(IS_ANDROID)
  static constexpr int kSwapchainFormat = GL_SRGB8_ALPHA8_EXT;
#endif

 private:
  struct ActionProperties {
    std::unordered_map<XrPath, XrPath> profile_binding_map;
    XrActionType type;
    ActionProperties();
    ~ActionProperties();
    ActionProperties(const ActionProperties& other);
  };

  void ReinitializeTextures();
#if BUILDFLAG(IS_WIN)
  void CreateTextures(uint32_t width, uint32_t height);
  void CopyTextureDataIntoFrameData(uint32_t x_start, device::ViewData& data);
#elif BUILDFLAG(IS_ANDROID)
  void CreateTextures(XrSwapchain swapchain);
  void CopyTextureDataIntoFrameData(const XrSwapchainSubImage& sub_image,
                                    device::ViewData& data);
  SkColor ReadTextureColor(const XrSwapchainSubImage&);
  std::vector<SkColor> ReadCubeMapFirstPixelColor(XrSwapchain swapchain);
#elif BUILDFLAG(IS_LINUX)
  struct VulkanFunctions;
  struct VulkanSwapchainImages {
    VulkanSwapchainImages();
    ~VulkanSwapchainImages();
    VulkanSwapchainImages(VulkanSwapchainImages&&);
    VulkanSwapchainImages& operator=(VulkanSwapchainImages&&);

    VkFormat format = VK_FORMAT_UNDEFINED;
    std::vector<VkImage> images;
    std::vector<VkDeviceMemory> memories;
  };
  void CreateTextures(XrSwapchain swapchain);
  void DestroyTextures(XrSwapchain swapchain);
  void CopyTextureDataIntoFrameData(const XrSwapchainSubImage& sub_image,
                                    device::ViewData& data);
#endif
  void AddDimensions(const device::OpenXrViewConfiguration& view_config,
                     uint32_t& width,
                     uint32_t& height) const;
  XrResult UpdateAction(XrAction action);
  void SetSessionState(XrSessionState state);
  std::optional<gfx::Transform> GetPose();
  std::optional<device::DeviceConfig> GetDeviceConfig();
  device::ControllerFrameData GetControllerDataFromPath(
      std::string path_string) const;
  void UpdateInteractionProfile(
      device::mojom::OpenXrInteractionProfileType type);
  bool IsSessionRunning() const;
  bool GetCanCreateSession();
  std::optional<gfx::Transform> GetTransformForSpace(XrSpace space);

  // Properties of the mock OpenXR runtime that doesn't change throughout the
  // lifetime of the instance. However, these aren't static because they are
  // initialized to an invalid value and set to their actual value in their
  // respective Get*/Create* functions. This allows these variables to be used
  // to validate that they were queried before being used.
  XrSystemId system_id_ = 0;
  XrSession session_ = XR_NULL_HANDLE;
  absl::flat_hash_map<XrSwapchain, XrSwapchainCreateInfo> swapchains_;
  XrHandTrackerEXT left_hand_;
  XrHandTrackerEXT right_hand_;

  // Properties that changes depending on the state of the runtime.
  uint32_t frame_count_ = 0;
  XrSessionState session_state_ = XR_SESSION_STATE_UNKNOWN;
  // The state after IDLE when the app calls xrEndSession(). See StopSession().
  std::optional<XrSessionState> state_after_end_;
  bool frame_begin_ = false;
  uint32_t next_handle_ = 0;
  XrTime next_predicted_display_time_ = 0;
  std::string interaction_profile_;

  // TODO(https://crbug.com/381076468): Consider abstractions for platform
  // specific code.
#if BUILDFLAG(IS_WIN)
  Microsoft::WRL::ComPtr<ID3D11Device> d3d_device_;
  uint32_t acquired_swapchain_texture_ = 0;
  uint32_t released_swapchain_texture_ = 0;
  std::vector<Microsoft::WRL::ComPtr<ID3D11Texture2D>> textures_arr_;
#elif BUILDFLAG(IS_ANDROID)
  // Acquired and last released swapchain texture per swapchain.
  absl::flat_hash_map<XrSwapchain, uint32_t> acquired_swapchain_textures_;
  absl::flat_hash_map<XrSwapchain, uint32_t> released_swapchain_textures_;
  absl::flat_hash_map<XrSwapchain, std::vector<uint32_t>>
      opengl_es_textures_arrays_;
#elif BUILDFLAG(IS_LINUX)
  PFN_vkGetInstanceProcAddr vulkan_get_instance_proc_addr_ = nullptr;
  VkInstance vulkan_instance_ = VK_NULL_HANDLE;
  VkPhysicalDevice vulkan_physical_device_ = VK_NULL_HANDLE;
  VkDevice vulkan_device_ = VK_NULL_HANDLE;
  uint32_t vulkan_queue_family_index_ = 0;
  uint32_t vulkan_queue_index_ = 0;
  std::unique_ptr<VulkanFunctions> vulkan_functions_;
  // Acquired and last released image index, and images per swapchain.
  absl::flat_hash_map<XrSwapchain, uint32_t> acquired_swapchain_textures_;
  absl::flat_hash_map<XrSwapchain, uint32_t> released_swapchain_textures_;
  absl::flat_hash_map<XrSwapchain, VulkanSwapchainImages> vulkan_images_;
#endif

  // paths_ is used to keep tracked of strings that already has a corresponding
  // path.
  std::vector<std::string> paths_;
  // ActionProperties has an
  // index_in_action_state_arr member which can help index into the following
  // *_action_states_ vector and retrieve data.
  std::unordered_map<XrAction, ActionProperties> actions_;
  std::unordered_map<XrSpace, XrAction> action_spaces_;
  std::unordered_map<XrSpace, std::string> reference_spaces_;
  std::unordered_map<XrActionSet, std::vector<XrAction>> action_sets_;
  std::unordered_map<XrActionSet, std::vector<XrAction>> attached_action_sets_;
  std::unordered_map<XrAction, XrActionStateFloat> float_action_states_;
  std::unordered_map<XrAction, XrActionStateBoolean> boolean_action_states_;
  std::unordered_map<XrAction, XrActionStateVector2f> v2f_action_states_;
  std::unordered_map<XrAction, XrActionStatePose> pose_action_state_;

  // action_names_, action_localized_names_, action_set_names_,
  // action_set_localized_names_ are used to make sure that there won't be any
  // duplicate which is specified in the spec. They are all independent.
  std::unordered_set<std::string> action_names_;
  std::unordered_set<std::string> action_localized_names_;
  std::unordered_set<std::string> action_set_names_;
  std::unordered_set<std::string> action_set_localized_names_;

  // View configurations that were requested by the client when the session
  // begins. There should only be one supported primary view configurations and
  // any number of secondary view configurations.
  std::vector<XrViewConfigurationType> view_configs_enabled_;

  // All view configurations that we currently support, including ones not
  // requested by the client.
  std::unordered_map<XrViewConfigurationType, device::OpenXrViewConfiguration>
      primary_configs_supported_;
  std::unordered_map<XrViewConfigurationType, device::OpenXrViewConfiguration>
      secondary_configs_supported_;

  std::vector<device::ControllerFrameData> controllers_;
  std::optional<gfx::Transform> presenting_pose_;
  device::mojom::XRVelocityPtr head_velocity_;

  std::queue<XrEventDataBuffer> event_queue_;

  float display_refresh_rate_ = kDisplayRefreshRates[1];

  void OnTestHookDisconnected();
  mojo::SharedRemote<device_test::mojom::XRTestHook> GetTestHook();

  mojo::SharedRemote<device_test::mojom::XRTestHook> test_hook_
      GUARDED_BY(lock_);
  base::Lock lock_;
};

#endif  // DEVICE_VR_OPENXR_TEST_OPENXR_TEST_HELPER_H_
