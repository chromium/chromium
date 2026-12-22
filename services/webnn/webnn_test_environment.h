// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_WEBNN_WEBNN_TEST_ENVIRONMENT_H_
#define SERVICES_WEBNN_WEBNN_TEST_ENVIRONMENT_H_

#include <memory>

#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/test/task_environment.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/unique_receiver_set.h"
#include "services/webnn/buildflags.h"
#include "services/webnn/webnn_context_provider_impl.h"

#if BUILDFLAG(WEBNN_USE_LITERT)
#include "base/memory/scoped_refptr.h"
#include "services/webnn/public/cpp/webgpu_context_properties.h"
#endif

#if BUILDFLAG(IS_APPLE)
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "services/webnn/webnn_compiler_service_impl.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "base/containers/flat_map.h"
#include "services/webnn/host/execution_provider_initializer.h"
#include "services/webnn/public/cpp/ep_device_info.h"
#endif

#if BUILDFLAG(WEBNN_USE_LITERT)
namespace base {
class SingleThreadTaskRunner;
}  // namespace base
#endif

namespace gpu {
class Scheduler;
class SyncPointManager;
}  // namespace gpu

namespace webnn {

namespace test {

// A minimal fake WebNNBrowserHost implementation for testing.
class FakeWebNNBrowserHostForTesting : public mojom::WebNNBrowserHost
#if BUILDFLAG(IS_APPLE)
    ,
                                       public mojom::WebNNCompilerHost
#endif
{
 public:
  FakeWebNNBrowserHostForTesting();
  ~FakeWebNNBrowserHostForTesting() override;

  void Bind(mojo::PendingReceiver<mojom::WebNNBrowserHost> receiver);

#if BUILDFLAG(IS_WIN)
  void EnsureExecutionProvidersReady(
      EnsureExecutionProvidersReadyCallback callback) override;
#endif
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_APPLE)
  void RequestCompilerContext(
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
      RequestCompilerContextCallback callback) override;
#endif
  void CreateWeightsFile(CreateWeightsFileCallback callback) override;
#if BUILDFLAG(IS_APPLE)
  void CopyCompiledModel(const base::FilePath& compiler_model_path,
                         CopyCompiledModelCallback callback) override;

  // mojom::WebNNCompilerHost:
  void Terminate() override;
#endif  // BUILDFLAG(IS_APPLE)

 private:
#if BUILDFLAG(IS_WIN)
  // Runs the compiler service for one EP device in this process, standing in
  // for the Compiler process the browser launches for that device.
  //
  // The service compiles with the ORT environment shared by this process, not
  // with one created by `ort::Environment::InitializeForCompilerProcess()`.
  // Virtual devices are not enabled and the target EP device is not warmed up,
  // so compilation can behave differently from the Compiler process.
  class InProcessCompilerHost;
#endif

  mojo::Receiver<mojom::WebNNBrowserHost> receiver_;
#if BUILDFLAG(IS_WIN)
  // One per EP device, like the per-EP-device Compiler processes.
  base::flat_map<EpDeviceInfo, std::unique_ptr<InProcessCompilerHost>>
      compiler_hosts_;
#elif BUILDFLAG(IS_APPLE)
  mojo::Remote<mojom::WebNNCompilerService> compiler_service_remote_;
  std::unique_ptr<WebNNCompilerServiceImpl> compiler_service_;
  mojo::ReceiverSet<mojom::WebNNCompilerHost> compiler_host_receivers_;
#endif
};

class WebNNTestEnvironment {
 public:
  explicit WebNNTestEnvironment(
      WebNNContextProviderImpl::WebNNStatus status =
          WebNNContextProviderImpl::WebNNStatus::kWebNNEnabled,
      WebNNContextProviderImpl::LoseAllContextsCallback
          lose_all_contexts_callback = base::DoNothing(),
      std::unique_ptr<base::test::TaskEnvironment> task_environment = nullptr);

  ~WebNNTestEnvironment();

  void RunUntilIdle();

  // Waits until all WebNNContextImpl instances have been fully destroyed
  // (destructor has run). Call after resetting context remotes to ensure
  // service-side disconnect handlers, removal, and destruction all complete
  // before closing additional pipes.
  void WaitForAllContextsToBeDestroyed();

  void BindWebNNContextProvider(
      mojo::PendingReceiver<mojom::WebNNContextProvider> pending_receiver,
      bool is_incognito = false,
      bool are_third_party_cookies_blocked = false);

  // Binds directly to the GPU-process `WebNNContextProviderImpl` without the
  // in-renderer fallback wrapper so tests can observe `kFallbackToInProcess`
  // directly.
  void BindGpuProcessWebNNContextProvider(
      mojo::PendingReceiver<mojom::WebNNContextProvider> pending_receiver,
      bool is_incognito = false,
      bool are_third_party_cookies_blocked = false);

  // Flushes thread pool tasks and waits for all receivers bound via
  // BindWebNNContextProvider to disconnect. Call in test TearDown after
  // resetting remotes to ensure deterministic cleanup.
  void TearDown();

  std::vector<std::string_view> GetContextBackendNames() const {
    return context_provider_->GetContextBackendNamesForTesting();
  }

 private:
  void OnReceiverDisconnected();
  void OnContextDestroyed();

  FakeWebNNBrowserHostForTesting fake_webnn_browser_host_;
  std::unique_ptr<base::test::TaskEnvironment> task_environment_;
  std::unique_ptr<gpu::SyncPointManager> sync_point_manager_;
  std::unique_ptr<gpu::Scheduler> scheduler_;
  std::unique_ptr<WebNNContextProviderImpl> context_provider_;
  size_t pending_receiver_count_ = 0;
  size_t initial_created_context_count_ = 0;
  size_t destroyed_context_count_ = 0;
  base::WeakPtrFactory<WebNNTestEnvironment> weak_factory_{this};
};

#if BUILDFLAG(WEBNN_USE_LITERT)
// Creates a WebGPU context backed by a pooled native Dawn instance and an
// in-process Dawn wire client/server pair, and invokes `callback` with the
// resulting `WebGpuContextProperties`.
void CreateTestWebGpuContext(
    scoped_refptr<base::SingleThreadTaskRunner> task_runner,
    WebGpuContextHelperOnceCallback callback);
#endif

}  // namespace test

}  // namespace webnn

#endif  // SERVICES_WEBNN_WEBNN_TEST_ENVIRONMENT_H_
