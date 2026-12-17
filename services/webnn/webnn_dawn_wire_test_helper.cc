// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/webnn/webnn_dawn_wire_test_helper.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "build/build_config.h"
#include "gpu/webgpu/dawn_testing_command_serializer.h"
#include "services/webnn/public/cpp/webgpu_context_properties.h"
#include "third_party/dawn/include/dawn/wire/WireClient.h"         // nogncheck
#include "third_party/dawn/include/dawn/wire/WireServer.h"         // nogncheck
#include "third_party/dawn/include/dawn/wire/client/webgpu_cpp.h"  // nogncheck

namespace webnn::test {

namespace {

constexpr wgpu::BackendType GetPreferredDawnBackendType() {
#if BUILDFLAG(IS_APPLE)
  return wgpu::BackendType::Metal;
#elif BUILDFLAG(IS_WIN)
  return wgpu::BackendType::D3D12;
#elif BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)
  return wgpu::BackendType::Vulkan;
#else
  return wgpu::BackendType::Undefined;
#endif
}

constexpr bool ShouldForceFallbackAdapter() {
#if BUILDFLAG(IS_LINUX)
  // Prefer Chromium's bundled SwiftShader ICD on Linux unit tests instead of
  // loading uninstrumented host Vulkan drivers (which are slow to initialize
  // and incompatible with TSan/MSan).
  return true;
#else
  return false;
#endif
}

// Owns an in-process Dawn wire client/server pair and its injected native Dawn
// instance for a single test WebGPU context.
//
// Threading and synchronization invariants:
// - Construction, `Initialize()`, `device()`, `Flush()`, and destruction must
//   all run on the same owning sequence (verified by `sequence_checker_`).
// - Uses `base::RefCountedThreadSafe` because `webgpu_flush`
//   (`base::RepeatingClosure`) captures a `scoped_refptr<TestDawnWireContext>`
//   inside `WebGpuContextProperties`, which may be copied or moved across
//   sequences before its last reference is released on the owning sequence.
// - `WireServer` may invoke spontaneous callbacks on Dawn backend threads;
//   `s2c_serializer_` (`stage_on_flush = true`) stages completed chunks
//   thread-safely under `Server::mSerializer`'s lock, and `Flush()` delivers
//   them strictly on the owning sequence via `Drain()`.
class TestDawnWireContext
    : public base::RefCountedThreadSafe<TestDawnWireContext> {
 public:
  TestDawnWireContext() = default;

  bool Initialize(std::unique_ptr<TestDawnNativeInstance> native_instance) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (!native_instance || !native_instance->Get()) {
      return false;
    }
    native_instance_ = std::move(native_instance);

    dawn::wire::WireServerDescriptor server_desc = {};
    server_desc.procs = &native_instance_->GetProcs();
    server_desc.serializer = &s2c_serializer_;
    // Keep spontaneous server flushes enabled so `Server::Flush()` publishes
    // completed S2C commands into `s2c_serializer_`'s ready queue under
    // `Server::mSerializer`'s lock; in `stage_on_flush` mode, `Flush()` only
    // stages chunks and never invokes `WireClient::HandleCommands()` directly.
    server_desc.useSpontaneousCallbacks = true;
    wire_server_ = std::make_unique<dawn::wire::WireServer>(server_desc);
    c2s_serializer_.SetHandler(wire_server_.get());

    dawn::wire::WireClientDescriptor client_desc = {};
    client_desc.serializer = &c2s_serializer_;
    wire_client_ = std::make_unique<dawn::wire::WireClient>(client_desc);
    s2c_serializer_.SetHandler(wire_client_.get());

    static constexpr wgpu::InstanceFeatureName kTimedWaitAny =
        wgpu::InstanceFeatureName::TimedWaitAny;
    wgpu::InstanceDescriptor wire_instance_desc = {};
    wire_instance_desc.requiredFeatureCount = 1;
    wire_instance_desc.requiredFeatures = &kTimedWaitAny;

    dawn::wire::ReservedInstance reserved_instance =
        wire_client_->ReserveInstance(
            &static_cast<const WGPUInstanceDescriptor&>(wire_instance_desc));
    client_instance_ = wgpu::Instance::Acquire(reserved_instance.instance);
    if (!client_instance_ ||
        !wire_server_->InjectInstance(native_instance_->Get(),
                                      reserved_instance.handle)) {
      return false;
    }

    auto request_adapter = [&](wgpu::BackendType backend_type,
                               bool force_fallback) -> wgpu::Adapter {
      wgpu::RequestAdapterOptions adapter_options = {};
      adapter_options.backendType = backend_type;
      adapter_options.forceFallbackAdapter = force_fallback;
      wgpu::Adapter result;
      client_instance_.RequestAdapter(
          &adapter_options, wgpu::CallbackMode::AllowProcessEvents,
          [&](wgpu::RequestAdapterStatus status, wgpu::Adapter result_adapter,
              wgpu::StringView /*message*/) {
            if (status == wgpu::RequestAdapterStatus::Success) {
              result = std::move(result_adapter);
            }
          });
      Flush();
      client_instance_.ProcessEvents();
      return result;
    };

    constexpr wgpu::BackendType kPreferredBackend =
        GetPreferredDawnBackendType();
    constexpr bool kForceFallback = ShouldForceFallbackAdapter();
    wgpu::Adapter adapter = request_adapter(kPreferredBackend, kForceFallback);
    if (!adapter &&
        (kPreferredBackend != wgpu::BackendType::Undefined || kForceFallback)) {
      adapter = request_adapter(wgpu::BackendType::Undefined, false);
    }
    if (!adapter) {
      return false;
    }

    std::vector<wgpu::FeatureName> required_features;
    for (wgpu::FeatureName feature : {
             wgpu::FeatureName::ShaderF16,
             wgpu::FeatureName::Subgroups,
             wgpu::FeatureName::TimestampQuery,
             wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix,
         }) {
      if (adapter.HasFeature(feature)) {
        required_features.push_back(feature);
      }
    }

    wgpu::DeviceDescriptor dawn_desc = {};
    if (!required_features.empty()) {
      dawn_desc.requiredFeatures = required_features.data();
      dawn_desc.requiredFeatureCount = required_features.size();
    }

    wgpu::Limits adapter_limits = {};
    if (adapter.GetLimits(&adapter_limits) == wgpu::Status::Success) {
      dawn_desc.requiredLimits = &adapter_limits;
    }

    dawn_desc.SetDeviceLostCallback(
        wgpu::CallbackMode::AllowSpontaneous,
        [](const wgpu::Device&, wgpu::DeviceLostReason, wgpu::StringView) {});

    wgpu::Device result_device;
    adapter.RequestDevice(
        &dawn_desc, wgpu::CallbackMode::AllowProcessEvents,
        [&](wgpu::RequestDeviceStatus status, wgpu::Device device,
            wgpu::StringView /*message*/) {
          if (status == wgpu::RequestDeviceStatus::Success) {
            result_device = std::move(device);
          }
        });
    Flush();
    client_instance_.ProcessEvents();

    client_device_ = std::move(result_device);
    return client_device_ != nullptr;
  }

  void Flush() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (flushing_) {
      return;
    }
    base::AutoReset<bool> flushing(&flushing_, true);

    while (true) {
      if (!c2s_serializer_.Flush() || !s2c_serializer_.Drain()) {
        break;
      }
      if (!native_instance_->ProcessEvents()) {
        if (!s2c_serializer_.Drain()) {
          break;
        }
        if (c2s_serializer_.Empty() && s2c_serializer_.Empty()) {
          break;
        }
      }
    }
  }

  // Runs the client callbacks made ready by `Flush()` (for example a buffer
  // map), like `DawnWireServices::ProcessEvents()` does in the renderer.
  void ProcessClientEvents() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    client_instance_.ProcessEvents();
  }

  WGPUDevice device() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return client_device_.Get();
  }

 private:
  friend class base::RefCountedThreadSafe<TestDawnWireContext>;

  ~TestDawnWireContext() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    client_device_ = nullptr;
    // Drain device teardown (which synchronously destroys the native device and
    // joins pending backend tasks) and pending queue callbacks while
    // `client_instance_` is still alive.
    if (native_instance_) {
      Flush();
    }
    client_instance_ = nullptr;
    if (native_instance_) {
      Flush();
    }
    if (wire_client_) {
      wire_client_->Disconnect();
    }
    // Detach handlers and destroy `wire_server_` before `wire_client_` so
    // server teardown finishes before client objects and serializers go away.
    c2s_serializer_.SetHandler(nullptr);
    s2c_serializer_.SetHandler(nullptr);
    wire_server_.reset();
    wire_client_.reset();
    if (native_instance_) {
      native_instance_->ProcessEvents();
    }
    native_instance_.reset();
  }

  SEQUENCE_CHECKER(sequence_checker_);
  bool flushing_ = false;
  gpu::webgpu::DawnTestingCommandSerializer c2s_serializer_;
  gpu::webgpu::DawnTestingCommandSerializer s2c_serializer_{
      /*stage_on_flush=*/true};
  std::unique_ptr<TestDawnNativeInstance> native_instance_;
  std::unique_ptr<dawn::wire::WireClient> wire_client_;
  std::unique_ptr<dawn::wire::WireServer> wire_server_;
  wgpu::Instance client_instance_;
  wgpu::Device client_device_;
};

}  // namespace

void CreateTestDawnWireWebGpuContext(
    AcquireTestDawnNativeInstanceCallback acquire_native_instance,
    scoped_refptr<base::SingleThreadTaskRunner> task_runner,
    WebGpuContextHelperOnceCallback callback) {
  if (!task_runner->RunsTasksInCurrentSequence()) {
    task_runner->PostTask(FROM_HERE,
                          base::BindOnce(&CreateTestDawnWireWebGpuContext,
                                         std::move(acquire_native_instance),
                                         task_runner, std::move(callback)));
    return;
  }

  auto wire_context = base::MakeRefCounted<TestDawnWireContext>();
  std::unique_ptr<TestDawnNativeInstance> native_instance =
      std::move(acquire_native_instance).Run();
  if (!wire_context->Initialize(std::move(native_instance))) {
    std::move(callback).Run(WebGpuContextProperties());
    return;
  }

  WebGpuContextProperties properties{
      .webgpu_flush = base::BindRepeating(
          [](scoped_refptr<TestDawnWireContext> wire_context) {
            wire_context->Flush();
            // As in the renderer, where `WebGPUImplementation` posts
            // `ProcessEvents()` when the wire's replies arrive, run the
            // `AllowProcessEvents` callbacks in a fresh call stack.
            base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                FROM_HERE,
                base::BindOnce(&TestDawnWireContext::ProcessClientEvents,
                               wire_context));
          },
          wire_context),
      .wgpu_device = wire_context->device(),
      .dawn_procs = &dawn::wire::client::GetProcs()};
  std::move(callback).Run(std::move(properties));
}

}  // namespace webnn::test
