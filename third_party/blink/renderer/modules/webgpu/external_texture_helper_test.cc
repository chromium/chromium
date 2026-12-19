// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/webgpu/external_texture_helper.h"

#include <dawn/dawn_proc.h>
#include <dawn/wire/WireClient.h>
#include <dawn/wire/WireServer.h>

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <utility>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/time/time.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "components/viz/test/test_context_provider.h"
#include "gpu/command_buffer/client/shared_image_interface.h"
#include "gpu/command_buffer/client/webgpu_interface_stub.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/webgpu/dawn_testing_command_serializer.h"
#include "media/base/video_frame.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_gpu_device_descriptor.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_gpu_request_adapter_options.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/navigator.h"
#include "third_party/blink/renderer/modules/webgpu/gpu.h"
#include "third_party/blink/renderer/modules/webgpu/gpu_adapter.h"
#include "third_party/blink/renderer/modules/webgpu/gpu_device.h"
#include "third_party/blink/renderer/platform/graphics/gpu/dawn_control_client_holder.h"
#include "third_party/blink/renderer/platform/graphics/gpu/drawing_buffer_test_helpers.h"
#include "third_party/blink/renderer/platform/graphics/gpu/shared_gpu_context.h"
#include "third_party/blink/renderer/platform/graphics/gpu/webgpu_mailbox_texture.h"
#include "third_party/blink/renderer/platform/graphics/gpu/webgpu_native_test_support.h"
#include "third_party/blink/renderer/platform/graphics/test/gpu_compositing_test_platform.h"
#include "third_party/blink/renderer/platform/graphics/test/gpu_test_utils.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "ui/gfx/color_space.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

namespace blink {
namespace {

using MatrixID = gfx::ColorSpace::MatrixID;
using PrimaryID = gfx::ColorSpace::PrimaryID;
using RangeID = gfx::ColorSpace::RangeID;
using TransferID = gfx::ColorSpace::TransferID;

// The fields of the WGPUExternalTextureDescriptor that Dawn received.
struct CapturedExternalTexture {
  bool called = false;
  bool do_yuv_to_rgb_conversion_only = false;
  std::array<float, 7> src_transfer = {};
};

// Backs reserved wire textures with native Null-backend textures so that
// CreateExternalTexture() can create views on them. `wire_client` and
// `wire_server` must be non-null and outlive this object.
class FakeWebGPUInterface : public gpu::webgpu::WebGPUInterfaceStub {
 public:
  FakeWebGPUInterface(dawn::wire::WireClient* wire_client,
                      dawn::wire::WireServer* wire_server)
      : wire_client_(raw_ref<dawn::wire::WireClient>::from_ptr(wire_client)),
        wire_server_(raw_ref<dawn::wire::WireServer>::from_ptr(wire_server)) {}

  gpu::webgpu::ReservedTexture ReserveTexture(
      WGPUDevice device,
      const WGPUTextureDescriptor* desc) override {
    auto reserved = wire_client_->ReserveTexture(device, desc);
    WGPUDevice server_device = wire_server_->GetDevice(
        reserved.deviceHandle.id, reserved.deviceHandle.generation);
    if (server_device && desc) {
      WGPUTexture native_texture =
          GetDawnNativeProcs().deviceCreateTexture(server_device, desc);
      wire_server_->InjectTexture(native_texture, reserved.handle,
                                  reserved.deviceHandle);
      GetDawnNativeProcs().textureRelease(native_texture);
    }
    return {
        .texture = reserved.texture,
        .id = reserved.handle.id,
        .generation = reserved.handle.generation,
        .deviceId = reserved.deviceHandle.id,
        .deviceGeneration = reserved.deviceHandle.generation,
    };
  }

 private:
  const raw_ref<dawn::wire::WireClient> wire_client_;
  const raw_ref<dawn::wire::WireServer> wire_server_;
};

class ExternalTextureHelperTest : public testing::Test {
 protected:
  void SetUp() override {
    test_context_provider_ = viz::TestContextProvider::CreateRaster();
    InitializeSharedGpuContext(test_context_provider_.get());

    c2s_serializer_.SetHandler(&wire_server_);
    s2c_serializer_.SetHandler(&wire_client_);

    wgpu::InstanceDescriptor instance_desc = {};
    auto reservation = wire_client_.ReserveInstance(
        reinterpret_cast<WGPUInstanceDescriptor*>(&instance_desc));

    WGPUInstance native_instance = MakeNativeWGPUInstance();
    wire_server_.InjectInstance(native_instance, reservation.handle);
    GetDawnNativeProcs().instanceRelease(native_instance);

    instance_ = wgpu::Instance::Acquire(reservation.instance);

    wgpu::RequestAdapterOptions options = {
        .backendType = wgpu::BackendType::Null,
    };
    instance_.RequestAdapter(
        &options, wgpu::CallbackMode::AllowSpontaneous,
        [&](wgpu::RequestAdapterStatus, wgpu::Adapter adapter,
            wgpu::StringView) { adapter_handle_ = std::move(adapter); });
    ASSERT_TRUE(c2s_serializer_.Flush());
    ASSERT_TRUE(s2c_serializer_.Flush());
    ASSERT_NE(adapter_handle_, nullptr);

    static constexpr std::array<wgpu::FeatureName, 1> kRequiredFeatures = {
        wgpu::FeatureName::DawnMultiPlanarFormats,
    };
    wgpu::DeviceDescriptor device_desc = {};
    device_desc.requiredFeatureCount = kRequiredFeatures.size();
    device_desc.requiredFeatures = kRequiredFeatures.data();
    adapter_handle_.RequestDevice(
        &device_desc, wgpu::CallbackMode::AllowSpontaneous,
        [&](wgpu::RequestDeviceStatus, wgpu::Device device, wgpu::StringView) {
          device_handle_ = std::move(device);
        });
    ASSERT_TRUE(c2s_serializer_.Flush());
    ASSERT_TRUE(s2c_serializer_.Flush());
    ASSERT_NE(device_handle_, nullptr);
  }

  void TearDown() override {
    // Destroy FakeWebGPUInterface, which DawnControlClientHolder releases via a
    // posted task, while `wire_client_` and `wire_server_` are still alive.
    ThreadState::Current()->CollectAllGarbageForTesting();
    task_environment_.RunUntilIdle();
    device_handle_ = nullptr;
    adapter_handle_ = nullptr;
    instance_ = nullptr;
    c2s_serializer_.SetHandler(nullptr);
    s2c_serializer_.SetHandler(nullptr);
    SharedGpuContext::Reset();
  }

  // Calls CreateExternalTexture() on a 4x4 NV12 frame using the zero-copy or
  // one-copy (CopyVideoFrameToSharedImage) path and returns what Dawn received.
  CapturedExternalTexture Capture(const gfx::ColorSpace& src_color_space,
                                  PredefinedColorSpace dst_color_space,
                                  bool zero_copy) {
    V8TestingScope scope;
    CapturedExternalTexture captured;
    base::AutoReset<CapturedExternalTexture*> reset(&captured_, &captured);
    std::optional<ExternalTexture> external_texture = CreateExternalTexture(
        CreateDevice(scope), dst_color_space,
        CreateNV12Frame(src_color_space,
                        zero_copy ? gpu::SHARED_IMAGE_USAGE_WEBGPU_READ
                                  : gpu::SHARED_IMAGE_USAGE_RASTER_READ));
    CHECK(external_texture);
    CHECK_EQ(external_texture->is_zero_copy, zero_copy);
    external_texture.reset();
    CHECK(c2s_serializer_.Flush());
    CHECK(s2c_serializer_.Flush());
    CHECK(captured.called);
    return captured;
  }

 private:
  GPUDevice* CreateDevice(V8TestingScope& scope) {
    ExecutionContext* execution_context = scope.GetExecutionContext();
    auto* gpu = MakeGarbageCollected<GPU>(*scope.GetWindow().navigator());

    auto provider = std::make_unique<WebGraphicsContext3DProviderForTests>(
        std::make_unique<FakeWebGPUInterface>(&wire_client_, &wire_server_));
    auto dawn_control_client = DawnControlClientHolder::Create(
        std::move(provider),
        execution_context->GetTaskRunner(TaskType::kWebGPU));
    gpu->SetDawnControlClientHolderForTesting(dawn_control_client);

    auto* adapter = MakeGarbageCollected<GPUAdapter>(
        gpu, adapter_handle_, dawn_control_client,
        GPURequestAdapterOptions::Create());
    auto* device = MakeGarbageCollected<GPUDevice>(
        execution_context, dawn_control_client, adapter, String());
    device->Initialize(device_handle_, GPUDeviceDescriptor::Create(),
                       /*lost_info=*/nullptr);
    return device;
  }

  scoped_refptr<media::VideoFrame> CreateNV12Frame(
      const gfx::ColorSpace& color_space,
      gpu::SharedImageUsageSet usage) {
    static constexpr gfx::Size kFrameSize(4, 4);
    auto shared_image =
        test_context_provider_->SharedImageInterface()->CreateSharedImage(
            {viz::MultiPlaneFormat::kNV12, kFrameSize, color_space, usage,
             "ExternalTextureHelperTest"},
            gpu::kNullSurfaceHandle);
    auto frame = media::VideoFrame::WrapSharedImage(
        media::PIXEL_FORMAT_NV12, std::move(shared_image),
        test_context_provider_->SharedImageInterface()->GenVerifiedSyncToken(),
        base::DoNothing(), gfx::Rect(kFrameSize), kFrameSize,
        base::TimeDelta());
    frame->set_color_space(color_space);
    return frame;
  }

  // DawnProcTable entries are plain function pointers without user data, so
  // the interceptor reaches the in-flight capture through a static.
  static WGPUExternalTexture CaptureCreateExternalTexture(
      WGPUDevice device,
      const WGPUExternalTextureDescriptor* descriptor) {
    if (captured_) {
      captured_->called = true;
      captured_->do_yuv_to_rgb_conversion_only =
          descriptor->doYuvToRgbConversionOnly;
      if (descriptor->srcTransferFunctionParameters) {
        // SAFETY: Dawn's C API defines srcTransferFunctionParameters as an
        // array of 7 floats.
        auto src = UNSAFE_BUFFERS(base::span<const float, 7>(
            descriptor->srcTransferFunctionParameters, 7u));
        std::ranges::copy(src, captured_->src_transfer.begin());
      }
    }
    return GetDawnNativeProcs().deviceCreateExternalTexture(device, descriptor);
  }

  static DawnProcTable MakeInterceptingProcs() {
    DawnProcTable procs = GetDawnNativeProcs();
    procs.deviceCreateExternalTexture = &CaptureCreateExternalTexture;
    return procs;
  }

  inline static CapturedExternalTexture* captured_ = nullptr;

  test::TaskEnvironment task_environment_;
  ScopedTestingPlatformSupport<GpuCompositingTestPlatform> platform_;
  scoped_refptr<viz::TestContextProvider> test_context_provider_;

  DawnProcTable server_procs_ = MakeInterceptingProcs();
  gpu::webgpu::DawnTestingCommandSerializer c2s_serializer_;
  gpu::webgpu::DawnTestingCommandSerializer s2c_serializer_;
  dawn::wire::WireClient wire_client_{{.serializer = &c2s_serializer_}};
  dawn::wire::WireServer wire_server_{{.procs = &server_procs_,
                                       .serializer = &s2c_serializer_,
                                       .useSpontaneousCallbacks = true}};
  wgpu::Instance instance_;
  wgpu::Adapter adapter_handle_;
  wgpu::Device device_handle_;
};

// BT709_APPLE frames are treated as sRGB and Dawn skips the transfer
// conversion on both zero-copy and one-copy paths.
TEST_F(ExternalTextureHelperTest, BT709AppleSkipsTransferConversion) {
  const gfx::ColorSpace src(PrimaryID::BT709, TransferID::BT709_APPLE,
                            MatrixID::BT709, RangeID::LIMITED);
  EXPECT_TRUE(Capture(src, PredefinedColorSpace::kSRGB, /*zero_copy=*/true)
                  .do_yuv_to_rgb_conversion_only);
  EXPECT_TRUE(Capture(src, PredefinedColorSpace::kSRGB, /*zero_copy=*/false)
                  .do_yuv_to_rgb_conversion_only);
}

// When a gamut conversion is still needed, Dawn decodes with sRGB.
TEST_F(ExternalTextureHelperTest, BT709AppleToDisplayP3DecodesWithSRGB) {
  const gfx::ColorSpace apple(PrimaryID::BT709, TransferID::BT709_APPLE,
                              MatrixID::BT709, RangeID::LIMITED);
  const gfx::ColorSpace srgb(PrimaryID::BT709, TransferID::SRGB,
                             MatrixID::BT709, RangeID::LIMITED);
  EXPECT_EQ(Capture(apple, PredefinedColorSpace::kP3, /*zero_copy=*/true)
                .src_transfer,
            Capture(srgb, PredefinedColorSpace::kP3, /*zero_copy=*/true)
                .src_transfer);
}

// Only the transfer function is replaced; SMPTE170M primaries still convert.
TEST_F(ExternalTextureHelperTest, SMPTE170MBT709AppleKeepsGamutConversion) {
  const gfx::ColorSpace src(PrimaryID::SMPTE170M, TransferID::BT709_APPLE,
                            MatrixID::SMPTE170M, RangeID::LIMITED);
  EXPECT_FALSE(Capture(src, PredefinedColorSpace::kSRGB, /*zero_copy=*/true)
                   .do_yuv_to_rgb_conversion_only);
}

}  // namespace
}  // namespace blink
