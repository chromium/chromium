// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/webnn/webnn_test_environment.h"

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/task/sequence_manager/task_queue.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/run_until.h"
#include "gpu/command_buffer/service/gpu_task_priority.h"
#include "gpu/command_buffer/service/scheduler.h"
#include "gpu/command_buffer/service/sync_point_manager.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "services/webnn/buildflags.h"
#include "services/webnn/host/weights_file_provider.h"
#include "services/webnn/public/mojom/features.mojom-features.h"
#include "services/webnn/webnn_context_impl.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/origin.h"

#if BUILDFLAG(WEBNN_USE_TFLITE) || BUILDFLAG(WEBNN_USE_LITERT)
#include "services/webnn/host/weights_file_creator_impl.h"
#include "services/webnn/public/cpp/in_process_context_provider.h"  // nogncheck
#endif

#if BUILDFLAG(WEBNN_USE_LITERT)
#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/no_destructor.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "build/build_config.h"
#include "third_party/dawn/include/dawn/native/DawnNative.h"  // nogncheck
#include "third_party/dawn/include/dawn/webgpu_cpp.h"         // nogncheck
#include "third_party/dawn/include/dawn/wire/Wire.h"          // nogncheck
#include "third_party/dawn/include/dawn/wire/WireClient.h"    // nogncheck
#include "third_party/dawn/include/dawn/wire/WireServer.h"    // nogncheck
#endif

#if BUILDFLAG(IS_APPLE)
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "services/webnn/public/cpp/ep_device_info.h"
#endif

namespace webnn::test {

namespace {

#if BUILDFLAG(WEBNN_USE_LITERT)
class InMemoryCommandSerializer : public dawn::wire::CommandSerializer {
 public:
  using CommandSpace =
      decltype(std::declval<dawn::wire::CommandSerializer>().GetCommandSpace(
          0));

  InMemoryCommandSerializer() = default;
  ~InMemoryCommandSerializer() override = default;

  void SetHandler(dawn::wire::CommandHandler* handler) { handler_ = handler; }

  size_t GetMaximumAllocationSize() const override { return buffer_.size(); }

  CommandSpace GetCommandSpace(size_t size) override {
    if (size > buffer_.size()) {
      return std::nullopt;
    }
    if (buffer_.size() - size < offset_) {
      if (!Flush()) {
        return std::nullopt;
      }
      return GetCommandSpace(size);
    }
    base::span<std::byte> result = base::span(buffer_).subspan(offset_, size);
    offset_ += size;
    return CommandSpace(std::in_place, result.data(), result.size());
  }

  bool Flush() override {
    if (!handler_ || last_flushed_offset_ == offset_) {
      return true;
    }
    base::span<const std::byte> flush_range = base::span(buffer_).subspan(
        last_flushed_offset_, offset_ - last_flushed_offset_);
    last_flushed_offset_ = offset_;
    bool success =
        handler_->HandleCommands({flush_range.data(), flush_range.size()});
    if (last_flushed_offset_ == offset_) {
      offset_ = 0;
      last_flushed_offset_ = 0;
    }
    return success;
  }

  bool Empty() const { return offset_ == 0; }

 private:
  raw_ptr<dawn::wire::CommandHandler> handler_ = nullptr;
  size_t offset_ = 0;
  size_t last_flushed_offset_ = 0;
  alignas(8) std::array<std::byte, 1024 * 1024> buffer_;
};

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

// Pools `dawn::native::Instance` objects across tests so backend libraries
// (such as Vulkan/Metal/D3D12 ICDs) are not repeatedly `dlopen`ed, enumerated,
// and `dlclose`d for every test context, which otherwise causes `TestFuture`
// timeouts under ASan/TSan. Each active `TestDawnWireContext` exclusively owns
// its checked-out `dawn::native::Instance` while in use.
class DawnNativeInstancePool {
 public:
  void WarmUp() {
    {
      base::AutoLock auto_lock(lock_);
      if (warmed_up_) {
        return;
      }
      warmed_up_ = true;
    }

    // Pre-create and enumerate two instances outside per-call `TestFuture`
    // timeouts (covering tests that hold two contexts simultaneously).
    std::vector<std::unique_ptr<dawn::native::Instance>> instances;
    instances.reserve(2);
    for (int i = 0; i < 2; ++i) {
      if (auto instance = CreateAndEnumerateInstance()) {
        instances.push_back(std::move(instance));
      }
    }

    base::AutoLock auto_lock(lock_);
    for (auto& instance : instances) {
      free_instances_.push_back(std::move(instance));
    }
  }

  std::unique_ptr<dawn::native::Instance> Acquire() {
    {
      base::AutoLock auto_lock(lock_);
      if (!free_instances_.empty()) {
        auto instance = std::move(free_instances_.back());
        free_instances_.pop_back();
        return instance;
      }
    }
    return CreateAndEnumerateInstance();
  }

  void Release(std::unique_ptr<dawn::native::Instance> instance) {
    if (!instance || !instance->Get()) {
      return;
    }
    base::AutoLock auto_lock(lock_);
    free_instances_.push_back(std::move(instance));
  }

 private:
  static std::unique_ptr<dawn::native::Instance> CreateAndEnumerateInstance() {
    static constexpr wgpu::InstanceFeatureName kTimedWaitAny =
        wgpu::InstanceFeatureName::TimedWaitAny;
    wgpu::InstanceDescriptor instance_desc = {};
    instance_desc.requiredFeatureCount = 1;
    instance_desc.requiredFeatures = &kTimedWaitAny;

    static constexpr const char* kEnabledInstanceToggles[] = {
        "allow_unsafe_apis"};
    wgpu::DawnTogglesDescriptor toggles_desc = {};
    toggles_desc.enabledToggles = kEnabledInstanceToggles;
    toggles_desc.enabledToggleCount = std::size(kEnabledInstanceToggles);
    instance_desc.nextInChain = &toggles_desc;

    auto instance = std::make_unique<dawn::native::Instance>(&instance_desc);
    if (!instance->Get()) {
      return nullptr;
    }

    wgpu::RequestAdapterOptions adapter_options = {};
    adapter_options.backendType = GetPreferredDawnBackendType();
    adapter_options.forceFallbackAdapter = ShouldForceFallbackAdapter();
    if (instance->EnumerateAdapters(&adapter_options).empty() &&
        adapter_options.backendType != wgpu::BackendType::Undefined) {
      adapter_options.backendType = wgpu::BackendType::Undefined;
      adapter_options.forceFallbackAdapter = false;
      instance->EnumerateAdapters(&adapter_options);
    }
    return instance;
  }

  base::Lock lock_;
  bool warmed_up_ GUARDED_BY(lock_) = false;
  std::vector<std::unique_ptr<dawn::native::Instance>> free_instances_
      GUARDED_BY(lock_);
};

DawnNativeInstancePool& GetDawnNativeInstancePool() {
  static base::NoDestructor<DawnNativeInstancePool> pool;
  return *pool;
}

class TestDawnWireContext
    : public base::RefCountedThreadSafe<TestDawnWireContext> {
 public:
  TestDawnWireContext() = default;

  bool Initialize() {
    dawn::wire::WireServerDescriptor server_desc = {};
    server_desc.procs = &dawn::native::GetProcs();
    server_desc.serializer = &s2c_serializer_;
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

    native_instance_ = GetDawnNativeInstancePool().Acquire();
    if (!native_instance_) {
      return false;
    }

    const DawnProcTable& wire_procs = dawn::wire::client::GetProcs();

    dawn::wire::ReservedInstance reserved_instance =
        wire_client_->ReserveInstance(
            &static_cast<const WGPUInstanceDescriptor&>(wire_instance_desc));
    client_instance_ = reserved_instance.instance;
    if (!client_instance_ ||
        !wire_server_->InjectInstance(native_instance_->Get(),
                                      reserved_instance.handle)) {
      return false;
    }

    auto request_adapter = [&](wgpu::BackendType backend_type,
                               bool force_fallback) -> WGPUAdapter {
      wgpu::RequestAdapterOptions adapter_options = {};
      adapter_options.backendType = backend_type;
      adapter_options.forceFallbackAdapter = force_fallback;
      WGPUAdapter result = nullptr;
      WGPURequestAdapterCallbackInfo adapter_callback_info =
          WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
      adapter_callback_info.mode =
          static_cast<WGPUCallbackMode>(wgpu::CallbackMode::AllowProcessEvents);
      adapter_callback_info.userdata1 = &result;
      adapter_callback_info.callback =
          [](WGPURequestAdapterStatus status, WGPUAdapter result_adapter,
             WGPUStringView /*message*/, void* userdata1, void* /*userdata2*/) {
            if (static_cast<wgpu::RequestAdapterStatus>(status) ==
                wgpu::RequestAdapterStatus::Success) {
              *static_cast<WGPUAdapter*>(userdata1) = result_adapter;
            } else if (result_adapter) {
              dawn::wire::client::GetProcs().adapterRelease(result_adapter);
            }
          };
      wire_procs.instanceRequestAdapter(
          client_instance_,
          &static_cast<const WGPURequestAdapterOptions&>(adapter_options),
          adapter_callback_info);
      Flush();
      wire_procs.instanceProcessEvents(client_instance_);
      return result;
    };

    constexpr wgpu::BackendType kPreferredBackend =
        GetPreferredDawnBackendType();
    constexpr bool kForceFallback = ShouldForceFallbackAdapter();
    WGPUAdapter adapter = request_adapter(kPreferredBackend, kForceFallback);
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
      if (wire_procs.adapterHasFeature(adapter,
                                       static_cast<WGPUFeatureName>(feature))) {
        required_features.push_back(feature);
      }
    }

    wgpu::DeviceDescriptor dawn_desc = {};
    if (!required_features.empty()) {
      dawn_desc.requiredFeatures = required_features.data();
      dawn_desc.requiredFeatureCount = required_features.size();
    }

    wgpu::Limits adapter_limits = {};
    if (static_cast<wgpu::Status>(wire_procs.adapterGetLimits(
            adapter, reinterpret_cast<WGPULimits*>(&adapter_limits))) ==
        wgpu::Status::Success) {
      dawn_desc.requiredLimits = &adapter_limits;
    }

    dawn_desc.SetDeviceLostCallback(
        wgpu::CallbackMode::AllowSpontaneous,
        [](const wgpu::Device&, wgpu::DeviceLostReason, wgpu::StringView) {});

    WGPUDevice raw_device = nullptr;
    WGPURequestDeviceCallbackInfo device_callback_info =
        WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
    device_callback_info.mode =
        static_cast<WGPUCallbackMode>(wgpu::CallbackMode::AllowProcessEvents);
    device_callback_info.userdata1 = &raw_device;
    device_callback_info.callback =
        [](WGPURequestDeviceStatus status, WGPUDevice result_device,
           WGPUStringView /*message*/, void* userdata1, void* /*userdata2*/) {
          if (static_cast<wgpu::RequestDeviceStatus>(status) ==
              wgpu::RequestDeviceStatus::Success) {
            *static_cast<WGPUDevice*>(userdata1) = result_device;
          } else if (result_device) {
            dawn::wire::client::GetProcs().deviceRelease(result_device);
          }
        };
    wire_procs.adapterRequestDevice(
        adapter, &static_cast<const WGPUDeviceDescriptor&>(dawn_desc),
        device_callback_info);
    Flush();
    wire_procs.instanceProcessEvents(client_instance_);
    wire_procs.adapterRelease(adapter);

    client_device_ = raw_device;
    return client_device_ != nullptr;
  }

  void Flush() {
    while (true) {
      c2s_serializer_.Flush();
      s2c_serializer_.Flush();
      if (!dawn::native::InstanceProcessEvents(native_instance_->Get())) {
        s2c_serializer_.Flush();
        if (c2s_serializer_.Empty() && s2c_serializer_.Empty()) {
          break;
        }
      }
    }
  }

  WGPUDevice device() const { return client_device_.get(); }

 private:
  friend class base::RefCountedThreadSafe<TestDawnWireContext>;

  ~TestDawnWireContext() {
    const DawnProcTable& wire_procs = dawn::wire::client::GetProcs();
    if (client_device_) {
      wire_procs.deviceRelease(client_device_.ExtractAsDangling());
    }
    if (client_instance_) {
      wire_procs.instanceRelease(client_instance_.ExtractAsDangling());
    }
    if (native_instance_ && native_instance_->Get()) {
      Flush();
    }
    c2s_serializer_.SetHandler(nullptr);
    s2c_serializer_.SetHandler(nullptr);
    wire_client_.reset();
    wire_server_.reset();
    if (native_instance_ && native_instance_->Get()) {
      dawn::native::InstanceProcessEvents(native_instance_->Get());
    }
    GetDawnNativeInstancePool().Release(std::move(native_instance_));
  }

  InMemoryCommandSerializer c2s_serializer_;
  InMemoryCommandSerializer s2c_serializer_;
  std::unique_ptr<dawn::native::Instance> native_instance_;
  std::unique_ptr<dawn::wire::WireServer> wire_server_;
  std::unique_ptr<dawn::wire::WireClient> wire_client_;
  raw_ptr<WGPUInstanceImpl> client_instance_ = nullptr;
  raw_ptr<WGPUDeviceImpl> client_device_ = nullptr;
};

void CreateTestWebGpuContext(
    scoped_refptr<base::SingleThreadTaskRunner> task_runner,
    WebGpuContextHelperOnceCallback callback) {
  if (!task_runner->RunsTasksInCurrentSequence()) {
    task_runner->PostTask(FROM_HERE,
                          base::BindOnce(&CreateTestWebGpuContext, task_runner,
                                         std::move(callback)));
    return;
  }

  auto wire_context = base::MakeRefCounted<TestDawnWireContext>();
  if (!wire_context->Initialize()) {
    std::move(callback).Run(WebGpuContextProperties());
    return;
  }

  WebGpuContextProperties properties{
      .webgpu_flush = base::BindRepeating(
          [](scoped_refptr<TestDawnWireContext> wire_context) {
            wire_context->Flush();
          },
          wire_context),
      .wgpu_device = wire_context->device(),
      .dawn_procs = &dawn::wire::client::GetProcs()};
  std::move(callback).Run(std::move(properties));
}
#endif  // BUILDFLAG(WEBNN_USE_LITERT)

// Mimics the renderer-process behavior of falling back to an in-process
// backend (TFLite, LiteRT, or ORT) when the GPU-process
// `WebNNContextProvider` rejects a request.
class InProcessFallbackContextProvider : public mojom::WebNNContextProvider {
 public:
  InProcessFallbackContextProvider(
      mojo::PendingRemote<mojom::WebNNContextProvider> gpu_process_remote,
      bool is_incognito,
      scoped_refptr<base::SingleThreadTaskRunner> task_runner)
      : gpu_process_remote_(std::move(gpu_process_remote)),
        is_incognito_(is_incognito),
        task_runner_(std::move(task_runner)) {}

  ~InProcessFallbackContextProvider() override = default;

  InProcessFallbackContextProvider(const InProcessFallbackContextProvider&) =
      delete;
  InProcessFallbackContextProvider& operator=(
      const InProcessFallbackContextProvider&) = delete;

  // mojom::WebNNContextProvider:
  void CreateWebNNContext(mojom::CreateContextOptionsPtr options,
                          CreateWebNNContextCallback callback) override {
    // Try the GPU-process provider first; on error,
    // `OnGpuProcessCreateContextResult` may fall back to the in-process
    // provider with the same options.
    auto options_clone = options.Clone();
    gpu_process_remote_->CreateWebNNContext(
        std::move(options),
        base::BindOnce(
            &InProcessFallbackContextProvider::OnGpuProcessCreateContextResult,
            base::Unretained(this), std::move(options_clone),
            std::move(callback)));
  }

 private:
  void OnGpuProcessCreateContextResult(mojom::CreateContextOptionsPtr options,
                                       CreateWebNNContextCallback callback,
                                       mojom::CreateContextResultPtr result) {
#if BUILDFLAG(WEBNN_USE_TFLITE) || BUILDFLAG(WEBNN_USE_LITERT)
    // Fall back to the in-process provider on GPU-process failure, mirroring
    // `ML::CreateInProcessContext` in the renderer.
    if (result->is_error() &&
        !WebNNContextProviderImpl::HasBackendForTesting()) {
      EnsureInProcessConnection();
      in_process_remote_->CreateWebNNContext(std::move(options),
                                             std::move(callback));
      return;
    }
#endif  // BUILDFLAG(WEBNN_USE_TFLITE) || BUILDFLAG(WEBNN_USE_LITERT)
    std::move(callback).Run(std::move(result));
  }

#if BUILDFLAG(WEBNN_USE_TFLITE) || BUILDFLAG(WEBNN_USE_LITERT)
  // Lazily binds the in-process provider remote on first use, mirroring
  // `ML::EnsureInProcessConnection` in the renderer.
  void EnsureInProcessConnection() {
    if (in_process_remote_.is_bound()) {
      return;
    }
    mojo::PendingRemote<mojom::WebNNWeightsFileCreator> weights_file_creator;
    WeightsFileCreatorImpl::Create(
        weights_file_creator.InitWithNewPipeAndPassReceiver(), url::Origin(),
        is_incognito_);
    mojo::ScopedMessagePipeHandle in_process_pipe =
        webnn::CreateInProcessContextProvider(
            weights_file_creator.PassPipe(), task_runner_,
#if BUILDFLAG(WEBNN_USE_LITERT)
            base::BindRepeating(&CreateTestWebGpuContext)
#else
            WebGPUContextHelperCallback()
#endif
        );
    in_process_remote_.Bind(mojo::PendingRemote<mojom::WebNNContextProvider>(
        std::move(in_process_pipe), 0u));
  }
#endif  // BUILDFLAG(WEBNN_USE_TFLITE) || BUILDFLAG(WEBNN_USE_LITERT)

  mojo::Remote<mojom::WebNNContextProvider> gpu_process_remote_;
  mojo::Remote<mojom::WebNNContextProvider> in_process_remote_;
  [[maybe_unused]] const bool is_incognito_;
  [[maybe_unused]] const scoped_refptr<base::SingleThreadTaskRunner>
      task_runner_;
};

class TaskEnvironmentWithGpuPriorities : public base::test::TaskEnvironment {
 public:
  TaskEnvironmentWithGpuPriorities()
      : base::test::TaskEnvironment(CreateTaskEnvironmentWithPriorities(
            gpu::CreateGpuPrioritySettings(),
            SubclassCreatesDefaultTaskRunner{})) {
    task_queue_ = sequence_manager()->CreateTaskQueue(
        base::sequence_manager::TaskQueue::Spec(
            base::sequence_manager::QueueName::TASK_ENVIRONMENT_DEFAULT_TQ));
    DeferredInitFromSubclass(task_queue_.get());
  }

 private:
  base::sequence_manager::TaskQueue::Handle task_queue_;
};

}  // namespace

FakeWebNNBrowserHostForTesting::FakeWebNNBrowserHostForTesting()
    : receiver_(this) {}

FakeWebNNBrowserHostForTesting::~FakeWebNNBrowserHostForTesting() = default;

void FakeWebNNBrowserHostForTesting::Bind(
    mojo::PendingReceiver<mojom::WebNNBrowserHost> receiver) {
  receiver_.Bind(std::move(receiver));
}

#if BUILDFLAG(IS_WIN)
void FakeWebNNBrowserHostForTesting::EnsureExecutionProvidersReady(
    EnsureExecutionProvidersReadyCallback callback) {
  // Initializes the execution providers used by the WebNN ORT backend.
  webnn::EnsureExecutionProvidersReady(std::move(callback));
}
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_APPLE)
void FakeWebNNBrowserHostForTesting::RequestCompilerContext(
    webnn::mojom::CreateContextOptionsPtr context_options,
    const webnn::ContextProperties& context_properties,
#if BUILDFLAG(IS_WIN)
    const webnn::EpDeviceInfo& target_device,
#endif
    mojo::PendingReceiver<webnn::mojom::WebNNCompilerContext>
        compiler_context_receiver,
    mojo::PendingRemote<webnn::mojom::WebNNModelLoader> model_loader_remote,
    mojo::PendingReceiver<webnn::mojom::WebNNCompilerHost>
        compiler_host_receiver,
    RequestCompilerContextCallback callback) {
#if BUILDFLAG(IS_APPLE)
  if (!base::FeatureList::IsEnabled(mojom::features::kWebNNCompilerProcess) ||
      !base::FeatureList::IsEnabled(mojom::features::kWebNNCoreML)) {
    std::move(callback).Run(false);
    return;
  }
  if (!compiler_service_) {
    compiler_service_ = std::make_unique<WebNNCompilerServiceImpl>(
        compiler_service_remote_.BindNewPipeAndPassReceiver());
  }
  compiler_host_receivers_.Add(this, std::move(compiler_host_receiver));
  compiler_service_remote_->CreateCompilerContext(
      std::move(context_options), context_properties,
      std::move(model_loader_remote), std::move(compiler_context_receiver),
      std::move(callback));
#else
  std::move(callback).Run(false);
#endif
}
#endif

void FakeWebNNBrowserHostForTesting::CreateWeightsFile(
    CreateWeightsFileCallback callback) {
  webnn::CreateWeightsFile(std::move(callback));
}

#if BUILDFLAG(IS_APPLE)
void FakeWebNNBrowserHostForTesting::CopyCompiledModel(
    const base::FilePath& compiler_model_path,
    CopyCompiledModelCallback callback) {
  base::ScopedTempDir gpu_temp_dir;
  if (!gpu_temp_dir.CreateUniqueTempDir()) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  base::FilePath dest_path =
      gpu_temp_dir.GetPath().AppendASCII("model.mlmodelc");
  if (!base::CopyDirectory(compiler_model_path, dest_path,
                           /*recursive=*/true)) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  // Release ownership; ContextImplCoreml::OnCompiledModelCopied adopts
  // dest_path.DirName() into its own ScopedTempDir.
  std::ignore = gpu_temp_dir.Take();
  std::move(callback).Run(dest_path);
}

void FakeWebNNBrowserHostForTesting::Terminate() {
  compiler_service_.reset();
  compiler_service_remote_.reset();
  compiler_host_receivers_.Clear();
}
#endif

WebNNTestEnvironment::WebNNTestEnvironment(
    WebNNContextProviderImpl::WebNNStatus status,
    WebNNContextProviderImpl::LoseAllContextsCallback
        lose_all_contexts_callback,
    std::unique_ptr<base::test::TaskEnvironment> task_environment)
    : task_environment_(
          task_environment
              ? std::move(task_environment)
              : std::make_unique<TaskEnvironmentWithGpuPriorities>()),
      sync_point_manager_(std::make_unique<gpu::SyncPointManager>()),
      scheduler_(gpu::Scheduler::Create(sync_point_manager_.get())),
      initial_created_context_count_(
          WebNNContextImpl::GetTotalCreatedContextCountForTesting()) {
  WebNNContextImpl::SetDestructionCallbackForTesting(base::BindRepeating(
      [](scoped_refptr<base::SingleThreadTaskRunner> main_task_runner,
         base::WeakPtr<WebNNTestEnvironment> self) {
        if (main_task_runner->RunsTasksInCurrentSequence()) {
          if (self) {
            self->OnContextDestroyed();
          }
        } else {
          main_task_runner->PostTask(
              FROM_HERE,
              base::BindOnce(&WebNNTestEnvironment::OnContextDestroyed,
                             std::move(self)));
        }
      },
      task_environment_->GetMainThreadTaskRunner(),
      weak_factory_.GetWeakPtr()));
  gpu::GpuFeatureInfo gpu_feature_info;
  gpu::GPUInfo gpu_info;

  for (auto& status_value : gpu_feature_info.status_values) {
    status_value = gpu::GpuFeatureStatus::kGpuFeatureStatusDisabled;
  }
  if (status !=
      WebNNContextProviderImpl::WebNNStatus::kWebNNGpuFeatureStatusDisabled) {
    gpu_feature_info.status_values[gpu::GPU_FEATURE_TYPE_WEBNN] =
        gpu::kGpuFeatureStatusEnabled;
  }
  if (status == WebNNContextProviderImpl::WebNNStatus::kWebNNGpuDisabled) {
    gpu_feature_info.enabled_gpu_driver_bug_workarounds.push_back(
        DISABLE_WEBNN_FOR_GPU);
  }

  mojo::PendingRemote<mojom::WebNNBrowserHost> webnn_browser_host_proxy;
  fake_webnn_browser_host_.Bind(
      webnn_browser_host_proxy.InitWithNewPipeAndPassReceiver());
  context_provider_ = WebNNContextProviderImpl::Create(
      std::move(gpu_feature_info), std::move(gpu_info),
      /*shared_image_manager=*/nullptr, /*peak_memory_monitor=*/nullptr,
      std::move(lose_all_contexts_callback),
      task_environment_->GetMainThreadTaskRunner(), scheduler_.get(),
      std::move(webnn_browser_host_proxy));
  context_provider_->SetDisconnectHandlerForTesting(base::BindRepeating(
      &WebNNTestEnvironment::OnReceiverDisconnected, base::Unretained(this)));
}

void WebNNTestEnvironment::BindWebNNContextProvider(
    mojo::PendingReceiver<mojom::WebNNContextProvider> pending_receiver,
    bool is_incognito) {
#if BUILDFLAG(WEBNN_USE_LITERT)
  if (!WebNNContextProviderImpl::HasBackendForTesting() &&
      base::FeatureList::IsEnabled(
          mojom::features::kWebNNLiteRTGpuInRenderer)) {
    GetDawnNativeInstancePool().WarmUp();
  }
#endif
  // All tests use the same client ID since no other client exists.
  constexpr int32_t kFakeClientIdForTesting = 0;
  // All tests use the same tracing ID since no other client exists.
  constexpr uint64_t kFakeClientTracingIdForTesting = 0;

  mojo::PendingRemote<mojom::WebNNContextProvider> gpu_process_remote;
  context_provider_->BindWebNNContextProvider(
      gpu_process_remote.InitWithNewPipeAndPassReceiver(),
      {is_incognito, kFakeClientIdForTesting, kFakeClientTracingIdForTesting});

  mojo::MakeSelfOwnedReceiver(
      std::make_unique<InProcessFallbackContextProvider>(
          std::move(gpu_process_remote), is_incognito,
          task_environment_->GetMainThreadTaskRunner()),
      std::move(pending_receiver));
  pending_receiver_count_++;
}

void WebNNTestEnvironment::OnReceiverDisconnected() {
  CHECK_GT(pending_receiver_count_, 0u);
  pending_receiver_count_--;
}

void WebNNTestEnvironment::OnContextDestroyed() {
  destroyed_context_count_++;
}

void WebNNTestEnvironment::WaitForAllContextsToBeDestroyed() {
  // Mojo pipe closure notifications are delivered by the IO thread (managed
  // by ScopedMojoIoForTest inside TaskEnvironment). Flushing the thread pool
  // and worker thread ensures those notifications have been forwarded to the
  // GPU scheduler or in-renderer context sequence, which then posts disconnect
  // and removal tasks.
  base::ThreadPoolInstance::Get()->FlushForTesting();
  context_provider_->FlushForTesting();

  // Wait for all contexts created in this environment (both GPU-process and
  // in-renderer) to finish ~WebNNContextImpl(). For contexts deleted on a
  // worker sequence via OnTaskRunnerDeleter, the destruction callback posts
  // back to the main thread to wake RunUntil without data races.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    const size_t created_context_count =
        WebNNContextImpl::GetTotalCreatedContextCountForTesting() -
        initial_created_context_count_;
    return destroyed_context_count_ >= created_context_count;
  }));
  base::ThreadPoolInstance::Get()->FlushForTesting();
  context_provider_->FlushForTesting();
}

void WebNNTestEnvironment::RunUntilIdle() {
  context_provider_->FlushForTesting();
  task_environment_->RunUntilIdle();
}

void WebNNTestEnvironment::TearDown() {
  WaitForAllContextsToBeDestroyed();
  RunUntilIdle();
  EXPECT_EQ(pending_receiver_count_, 0u);
}

WebNNTestEnvironment::~WebNNTestEnvironment() {
  WaitForAllContextsToBeDestroyed();
  context_provider_.reset();
  task_environment_->RunUntilIdle();
  WebNNContextImpl::SetDestructionCallbackForTesting({});
}

}  // namespace webnn::test
