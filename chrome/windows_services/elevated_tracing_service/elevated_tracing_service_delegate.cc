// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/windows_services/elevated_tracing_service/elevated_tracing_service_delegate.h"

#include <wrl/client.h>
#include <wrl/implements.h>
#include <wrl/module.h>

#include <utility>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/function_ref.h"
#include "base/message_loop/message_pump_type.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "chrome/common/win/eventlog_messages.h"
#include "chrome/install_static/install_util.h"
#include "chrome/windows_services/elevated_tracing_service/session_registry.h"
#include "chrome/windows_services/elevated_tracing_service/system_tracing_session.h"
#include "chrome/windows_services/elevated_tracing_service/tracing_service_idl.h"
#include "mojo/core/embedder/embedder.h"
#include "services/tracing/public/cpp/trace_startup.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"

namespace elevated_tracing_service {

namespace {

// A single-use class factory for SystemTracingSession. `CreateInstance()` may
// be invoked concurrently on arbitrary COM MTA RPC threads; `lock_` guards
// `instance_created_` while `task_runner_` and `session_registry_` are
// initialized once before class registration.
class SystemTracingSessionClassFactory : public Microsoft::WRL::ClassFactory<> {
 public:
  SystemTracingSessionClassFactory() = default;
  SystemTracingSessionClassFactory(const SystemTracingSessionClassFactory&) =
      delete;
  SystemTracingSessionClassFactory& operator=(
      const SystemTracingSessionClassFactory&) = delete;

  // Sets the task runner to be used for general main-thread processing and the
  // registry shared with the service delegate.
  void Initialize(scoped_refptr<base::SequencedTaskRunner> task_runner,
                  scoped_refptr<SessionRegistry> session_registry) {
    task_runner_ = std::move(task_runner);
    session_registry_ = std::move(session_registry);
  }

  // IClassFactory:
  IFACEMETHODIMP CreateInstance(IUnknown* pUnkOuter,
                                REFIID riid,
                                void** ppvObject) override {
    // Bump the object count for the duration of this call and reduce it upon
    // exit to ensure that the service terminates if the factory fails to
    // produce an instance and there is no pre-existing instance.
    auto& module =
        Microsoft::WRL::Module<Microsoft::WRL::OutOfProc>::GetModule();
    module.IncrementObjectCount();
    absl::Cleanup count_decrementer = [&module] {
      module.DecrementObjectCount();
    };

    if (!ppvObject) {
      return E_POINTER;
    }
    *ppvObject = nullptr;

    if (pUnkOuter != nullptr) {
      return CLASS_E_NOAGGREGATION;
    }

    if (session_registry_->IsStopping()) {
      return CO_E_SERVER_STOPPING;
    }

    // Admit at most one successfully created SystemTracingSession over the
    // lifetime of this service process so a second un-activated proxy cannot
    // pin WRL's module count.
    base::AutoLock lock(lock_);
    if (instance_created_) {
      return kErrorSessionInProgress;
    }

    Microsoft::WRL::ComPtr<IUnknown> unknown;
    HRESULT hr = Microsoft::WRL::MakeAndInitialize<SystemTracingSession>(
        &unknown, task_runner_, session_registry_);
    if (FAILED(hr)) {
      return hr;
    }

    hr = unknown.CopyTo(riid, ppvObject);
    if (SUCCEEDED(hr)) {
      instance_created_ = true;
    }
    return hr;
  }

 private:
  // The task runner to be used for general main-thread processing.
  scoped_refptr<base::SequencedTaskRunner> task_runner_;
  scoped_refptr<SessionRegistry> session_registry_;
  base::Lock lock_;
  bool instance_created_ GUARDED_BY(lock_) = false;
};

}  // namespace

Delegate::Delegate()
    : session_registry_(base::MakeRefCounted<SessionRegistry>()) {}

Delegate::~Delegate() = default;

uint16_t Delegate::GetLogEventCategory() {
  return TRACING_SERVICE_CATEGORY;
}

uint32_t Delegate::GetLogEventMessageId() {
  return MSG_TRACING_SERVICE_LOG_MESSAGE;
}

base::expected<base::HeapArray<FactoryAndClsid>, HRESULT>
Delegate::CreateClassFactories() {
  unsigned int flags = Microsoft::WRL::ModuleType::OutOfProc;

  auto result = base::HeapArray<FactoryAndClsid>::WithSize(1);
  Microsoft::WRL::ComPtr<IUnknown> unknown;
  HRESULT hr = Microsoft::WRL::Details::CreateClassFactory<
      SystemTracingSessionClassFactory>(&flags, nullptr,
                                        __uuidof(IClassFactory), &unknown);
  if (SUCCEEDED(hr)) {
    hr = unknown.As(&result[0].factory);
  }
  if (FAILED(hr)) {
    return base::unexpected(hr);
  }

  // CreateClassFactory doesn't support passing arguments while constructing the
  // factory, so pass the task runner and session registry to the factory ex
  // post facto.
  static_cast<SystemTracingSessionClassFactory*>(result[0].factory.Get())
      ->Initialize(
          base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock{}}),
          session_registry_);

  result[0].clsid = base::CommandLine::ForCurrentProcess()->HasSwitch(
                        switches::kSystemTracingClsIdForTestingSwitch)
                        ? kTestSystemTracingSessionClsid
                        : install_static::GetTracingServiceClsid();
  return base::ok(std::move(result));
}

bool Delegate::PreRun() {
  // Initialize mojo and run an IPC thread.
  mojo::core::Init();
  ipc_thread_.StartWithOptions(
      base::Thread::Options(base::MessagePumpType::IO, 0));
  ipc_support_.emplace(ipc_thread_.task_runner(),
                       mojo::core::ScopedIPCSupport::ShutdownPolicy::FAST);

  // Run a ThreadPool before initializing tracing so thread-pool dependent data
  // sources can be registered.
  base::ThreadPoolInstance::CreateAndStartWithDefaultParams(
      "elevated_tracing_service");

  // Initialize tracing in the process.
  tracing::InitTracingPostFeatureList(/*enable_consumer=*/false,
                                      /*will_trace_thread_restart=*/false);

  return true;  // This delegate implements `Run()`.
}

HRESULT Delegate::Run(
    const base::CommandLine& /*command_line*/,
    base::OnceClosure /*on_service_stopping*/,
    base::FunctionRef<HRESULT(base::OnceClosure)> register_class_objects) {
  // `on_service_stopping` is intentionally ignored: this delegate performs no
  // teardown before returning from `Run()`, so reporting `SERVICE_STOP_PENDING`
  // would only add an extra SCM round-trip before `SERVICE_STOPPED`.
  if (session_registry_->IsStopping()) {
    return S_OK;
  }

  // Register the service's class objects with a callback to request shutdown
  // when the module's last reference is released.
  if (const HRESULT hr = register_class_objects(
          base::BindOnce(&SessionRegistry::RequestShutdown, session_registry_));
      FAILED(hr)) {
    return hr;
  }
  // Maximum time the service waits after registering its class objects for a
  // client to activate a session via AcceptInvitation() before shutting down.
  constexpr base::TimeDelta kActivationTimeout = base::Seconds(30);
  session_registry_->WaitForShutdown(kActivationTimeout);
  return S_OK;
}

void Delegate::OnServiceControlStop() {
  session_registry_->RequestShutdown();
}

SessionRegistry& Delegate::session_registry_for_testing() {
  return *session_registry_;
}

}  // namespace elevated_tracing_service
