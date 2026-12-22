// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/webnn/webnn_test_environment.h"

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/sequence_manager/task_queue.h"
#include "base/task/single_thread_task_runner.h"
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
#include "services/webnn/in_process_context_provider.h"
#endif

#if BUILDFLAG(WEBNN_USE_LITERT)
#include <iterator>
#include <memory>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/no_destructor.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "build/build_config.h"
#include "services/webnn/webnn_dawn_wire_test_helper.h"
#include "third_party/dawn/include/dawn/native/DawnNative.h"  // nogncheck
#include "third_party/dawn/include/dawn/webgpu_cpp.h"         // nogncheck
#endif

#if BUILDFLAG(IS_APPLE)
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "base/logging.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "services/webnn/public/cpp/ep_device_info.h"
#include "services/webnn/webnn_compiler_service_impl.h"
#endif

namespace webnn::test {

namespace {

#if BUILDFLAG(WEBNN_USE_LITERT)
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

class PooledDawnNativeInstance : public TestDawnNativeInstance {
 public:
  explicit PooledDawnNativeInstance(
      std::unique_ptr<dawn::native::Instance> instance)
      : instance_(std::move(instance)) {
    CHECK(instance_);
    CHECK(instance_->Get());
  }

  ~PooledDawnNativeInstance() override {
    GetDawnNativeInstancePool().Release(std::move(instance_));
  }

  WGPUInstanceImpl* Get() override { return instance_->Get(); }
  const DawnProcTable& GetProcs() const override {
    return dawn::native::GetProcs();
  }
  bool ProcessEvents() override {
    return dawn::native::InstanceProcessEvents(instance_->Get());
  }

 private:
  std::unique_ptr<dawn::native::Instance> instance_;
};

std::unique_ptr<TestDawnNativeInstance> AcquirePooledDawnNativeInstance() {
  std::unique_ptr<dawn::native::Instance> instance =
      GetDawnNativeInstancePool().Acquire();
  if (!instance || !instance->Get()) {
    return nullptr;
  }
  return std::make_unique<PooledDawnNativeInstance>(std::move(instance));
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
    WebGPUContextHelperCallback webgpu_context_helper;
#if BUILDFLAG(WEBNN_USE_LITERT)
    webgpu_context_helper = base::BindRepeating(&CreateTestWebGpuContext);
#endif
    BindInProcessContextProvider(
        in_process_remote_.BindNewPipeAndPassReceiver(),
        std::move(weights_file_creator), task_runner_,
        std::move(webgpu_context_helper));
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

#if BUILDFLAG(WEBNN_USE_LITERT)
void CreateTestWebGpuContext(
    scoped_refptr<base::SingleThreadTaskRunner> task_runner,
    WebGpuContextHelperOnceCallback callback) {
  CreateTestDawnWireWebGpuContext(
      base::BindOnce(&AcquirePooledDawnNativeInstance), std::move(task_runner),
      std::move(callback));
}
#endif  // BUILDFLAG(WEBNN_USE_LITERT)

#if BUILDFLAG(IS_WIN)
class FakeWebNNBrowserHostForTesting::InProcessCompilerHost
    : public mojom::WebNNCompilerHost {
 public:
  explicit InProcessCompilerHost(const EpDeviceInfo& target_device)
      : target_device_(target_device),
        compiler_service_(WebNNCompilerServiceImpl::CreateForTesting(
            compiler_service_remote_.BindNewPipeAndPassReceiver(),
            target_device)) {}

  InProcessCompilerHost(const InProcessCompilerHost&) = delete;
  InProcessCompilerHost& operator=(const InProcessCompilerHost&) = delete;

  ~InProcessCompilerHost() override = default;

  // Returns false after `Terminate()`, like a killed Compiler process.
  bool is_bound() const { return compiler_service_remote_.is_bound(); }

  void CreateCompilerContext(
      mojom::CreateContextOptionsPtr context_options,
      const ContextProperties& context_properties,
      mojo::PendingRemote<mojom::WebNNModelLoader> model_loader_remote,
      mojo::PendingReceiver<mojom::WebNNCompilerContext>
          compiler_context_receiver,
      mojo::PendingReceiver<mojom::WebNNCompilerHost> compiler_host_receiver,
      mojom::WebNNBrowserHost::RequestCompilerContextCallback callback) {
    // `base::Unretained()` is safe because `this` owns the remote, which drops
    // the reply if `this` is destroyed first.
    compiler_service_remote_->CreateCompilerContext(
        std::move(context_options), context_properties,
        std::move(model_loader_remote), std::move(compiler_context_receiver),
        base::BindOnce(&InProcessCompilerHost::OnCompilerContextCreated,
                       base::Unretained(this),
                       std::move(compiler_host_receiver), std::move(callback)));
  }

 private:
  void OnCompilerContextCreated(
      mojo::PendingReceiver<mojom::WebNNCompilerHost> compiler_host_receiver,
      mojom::WebNNBrowserHost::RequestCompilerContextCallback callback,
      bool success) {
    // The dispatch context closes its ModelLoader pipe when this pipe
    // disconnects, so keep it bound for the compiled graphs to be loaded.
    if (success) {
      compiler_host_receivers_.Add(this, std::move(compiler_host_receiver));
    }
    std::move(callback).Run(success);
  }

  // mojom::WebNNCompilerHost:
  void Terminate() override {
    // The dispatch context asks for this when a compiled model fails
    // validation. Tear down the service as the browser tears down the
    // Compiler process.
    LOG(ERROR) << "[WebNN] In-process compiler service is terminated for ["
               << target_device_.ToSwitchValue() << "].";
    compiler_host_receivers_.Clear();
    compiler_service_.reset();
    compiler_service_remote_.reset();
  }

  const EpDeviceInfo target_device_;
  mojo::Remote<mojom::WebNNCompilerService> compiler_service_remote_;
  std::unique_ptr<WebNNCompilerServiceImpl> compiler_service_;
  mojo::ReceiverSet<mojom::WebNNCompilerHost> compiler_host_receivers_;
};
#endif  // BUILDFLAG(IS_WIN)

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
  if (context_options->device == mojom::Device::kCpu ||
      !base::FeatureList::IsEnabled(mojom::features::kWebNNCompilerProcess) ||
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
#elif BUILDFLAG(IS_WIN)
  if (!base::FeatureList::IsEnabled(mojom::features::kWebNNCompilerProcess) ||
      !base::FeatureList::IsEnabled(mojom::features::kWebNNOnnxRuntime)) {
    std::move(callback).Run(false);
    return;
  }
  // Each EP device gets its own compiler service. Replace a terminated one,
  // like the browser launching a new Compiler process.
  std::unique_ptr<InProcessCompilerHost>& compiler_host =
      compiler_hosts_[target_device];
  if (!compiler_host || !compiler_host->is_bound()) {
    compiler_host = std::make_unique<InProcessCompilerHost>(target_device);
  }
  compiler_host->CreateCompilerContext(
      std::move(context_options), context_properties,
      std::move(model_loader_remote), std::move(compiler_context_receiver),
      std::move(compiler_host_receiver),
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(std::move(callback),
                                                  /*success=*/false));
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
    bool is_incognito,
    bool are_third_party_cookies_blocked) {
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
      {.is_incognito = is_incognito,
       .are_third_party_cookies_blocked = are_third_party_cookies_blocked,
       .client_id = kFakeClientIdForTesting,
       .client_tracing_id = kFakeClientTracingIdForTesting});

  mojo::MakeSelfOwnedReceiver(
      std::make_unique<InProcessFallbackContextProvider>(
          std::move(gpu_process_remote), is_incognito,
          task_environment_->GetMainThreadTaskRunner()),
      std::move(pending_receiver));
  pending_receiver_count_++;
}

void WebNNTestEnvironment::BindGpuProcessWebNNContextProvider(
    mojo::PendingReceiver<mojom::WebNNContextProvider> pending_receiver,
    bool is_incognito,
    bool are_third_party_cookies_blocked) {
  constexpr int32_t kFakeClientIdForTesting = 0;
  constexpr uint64_t kFakeClientTracingIdForTesting = 0;

  context_provider_->BindWebNNContextProvider(
      std::move(pending_receiver),
      {.is_incognito = is_incognito,
       .are_third_party_cookies_blocked = are_third_party_cookies_blocked,
       .client_id = kFakeClientIdForTesting,
       .client_tracing_id = kFakeClientTracingIdForTesting});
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
