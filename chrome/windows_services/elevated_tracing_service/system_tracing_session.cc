// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/windows_services/elevated_tracing_service/system_tracing_session.h"

#include <windows.h>

#include <stdint.h>

#include <utility>

#include "base/check.h"
#include "base/dcheck_is_on.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/no_destructor.h"
#include "base/sequence_checker.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/thread_annotations.h"
#include "base/win/windows_handle_util.h"
#include "chrome/windows_services/elevated_tracing_service/public/mojom/elevated_tracing_service.mojom.h"
#include "chrome/windows_services/elevated_tracing_service/service_integration.h"
#include "chrome/windows_services/service_program/crash_reporting.h"
#include "chrome/windows_services/service_program/get_calling_process.h"
#include "chrome/windows_services/service_program/scoped_client_impersonation.h"
#include "chrome/windows_services/service_program/user_crash_state.h"
#include "components/tracing/common/etw_system_data_source_win.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/platform/platform_channel_endpoint.h"
#include "mojo/public/cpp/platform/platform_handle.h"
#include "mojo/public/cpp/system/handle.h"
#include "mojo/public/cpp/system/invitation.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "services/tracing/public/cpp/traced_process.h"
#include "services/tracing/public/mojom/traced_process.mojom.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"

namespace elevated_tracing_service {

// Handles ElevatedTracingService Mojo calls on the service's main task runner.
// Owned via SequenceBound by SystemTracingSession so tearing down the COM
// session deterministically closes the Mojo receiver and releases any
// TracedProcess bound by this session.
class SystemTracingSession::ElevatedTracingServiceImpl final
    : public mojom::ElevatedTracingService {
 public:
  ElevatedTracingServiceImpl(
      base::ProcessId client_pid,
      mojo::PendingReceiver<mojom::ElevatedTracingService> receiver)
      : client_pid_(client_pid), receiver_(this, std::move(receiver)) {}

  ElevatedTracingServiceImpl(const ElevatedTracingServiceImpl&) = delete;
  ElevatedTracingServiceImpl& operator=(const ElevatedTracingServiceImpl&) =
      delete;

  ~ElevatedTracingServiceImpl() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    // Only reset the process-global `TracedProcess` receiver if no newer
    // session has superseded this one (e.g., if `OnClientTerminated()` cleared
    // `SessionRegistry` before a transient COM ref dropped). Leave
    // `LatestTracedProcessOwnerId()` strictly monotonic so a delayed teardown
    // from an older session can never match a newer session's ID.
    if (traced_process_owner_id_ != 0 &&
        traced_process_owner_id_ == LatestTracedProcessOwnerId()) {
      tracing::TracedProcess::ResetTracedProcessReceiver();
    }
  }

  // mojom::ElevatedTracingService:
  void BindTracedProcess(
      mojo::PendingReceiver<tracing::mojom::TracedProcess> receiver) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    // Register the ETW data source the first time a handle is received.
    [[maybe_unused]] static const bool etw_data_source_registered =
        [client_pid = client_pid_] {
          tracing::EtwSystemDataSource::Register(client_pid);
          return true;
        }();
    // Drop any previous connection before accepting the new one.
    tracing::TracedProcess::ResetTracedProcessReceiver();
    tracing::TracedProcess::OnTracedProcessRequest(std::move(receiver));
    traced_process_owner_id_ = ++LatestTracedProcessOwnerId();
  }

 private:
  // Returns the strictly monotonic identifier of the
  // `ElevatedTracingServiceImpl` that most recently bound the process-global
  // `TracedProcess` receiver.
  static uint64_t& LatestTracedProcessOwnerId() {
    struct State {
      uint64_t owner_id GUARDED_BY_CONTEXT(sequence_checker) = 0;
      SEQUENCE_CHECKER(sequence_checker);
    };
#if DCHECK_IS_ON()
    static base::NoDestructor<State> state;
    DCHECK_CALLED_ON_VALID_SEQUENCE(state->sequence_checker);
    return state->owner_id;
#else
    static State state;
    return state.owner_id;
#endif
  }

  SEQUENCE_CHECKER(sequence_checker_);
  const base::ProcessId client_pid_;
  uint64_t traced_process_owner_id_ GUARDED_BY_CONTEXT(sequence_checker_) = 0;
  mojo::Receiver<mojom::ElevatedTracingService> receiver_
      GUARDED_BY_CONTEXT(sequence_checker_);
};

SystemTracingSession::SystemTracingSession() = default;

HRESULT SystemTracingSession::RuntimeClassInitialize(
    scoped_refptr<base::SequencedTaskRunner> task_runner,
    scoped_refptr<SessionRegistry> session_registry) {
  CHECK(task_runner);
  CHECK(session_registry);
  task_runner_ = std::move(task_runner);
  session_registry_ = std::move(session_registry);
  return S_OK;
}

// Invoked on an arbitrary RPC thread.
HRESULT SystemTracingSession::AcceptInvitation(UINT32 endpoint_handle,
                                               DWORD* pid) {
  if (!pid || endpoint_handle == 0 ||
      base::win::IsPseudoHandle(base::win::Uint32ToHandle(endpoint_handle))) {
    return E_INVALIDARG;
  }
  *pid = base::kNullProcessId;

  {
    base::AutoLock lock(lock_);
    if (session_ || accepting_invitation_) {
      return kErrorSessionAlreadyActive;
    }
    accepting_invitation_ = true;
  }
  absl::Cleanup clear_accepting = [this] {
    base::AutoLock lock(lock_);
    accepting_invitation_ = false;
  };

  // Obtain a handle to the client's process. I_RpcOpenClientProcess implicitly
  // verifies the calling client's capabilities. Calling this while
  // impersonating the client can fail or mask the RPC context.
  base::Process client_process = GetCallingProcess(
      PROCESS_DUP_HANDLE | PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE);
  if (!client_process.IsValid()) {
    return kErrorCouldNotObtainCallingProcess;
  }

  // Impersonate the client to get per-user state related to crash handling.
  std::unique_ptr<UserCrashState> user_crash_state;
  if (ScopedClientImpersonation impersonate; impersonate.is_valid()) {
    user_crash_state = UserCrashState::Create(impersonate, client_process);
  } else {
    return impersonate.result();
  }

  const auto client_pid = client_process.Pid();
  if (client_pid == base::kNullProcessId) {
    return kErrorCouldNotGetCallingProcessPid;
  }

  // Duplicate the client's message pipe handle into the service process.
  HANDLE raw_handle = nullptr;
  if (!::DuplicateHandle(client_process.Handle(),
                         base::win::Uint32ToHandle(endpoint_handle),
                         ::GetCurrentProcess(), &raw_handle,
                         /*dwDesiredAccess=*/0,
                         /*bInheritHandle=*/FALSE, DUPLICATE_SAME_ACCESS)) {
    return E_INVALIDARG;  // Invalid endpoint handle.
  }
  mojo::PlatformChannelEndpoint endpoint(mojo::PlatformHandle(
      base::win::ScopedHandle(std::exchange(raw_handle, nullptr))));
  if (::GetFileType(endpoint.platform_handle().GetHandle().get()) !=
      FILE_TYPE_PIPE) {
    return E_INVALIDARG;  // Invalid endpoint handle.
  }

  // Duplicate a SYNCHRONIZE-only handle for the active session registry so it
  // only retains permission to wait for client termination.
  HANDLE raw_client_handle = nullptr;
  if (!::DuplicateHandle(::GetCurrentProcess(), client_process.Handle(),
                         ::GetCurrentProcess(), &raw_client_handle, SYNCHRONIZE,
                         /*bInheritHandle=*/FALSE, /*dwOptions=*/0)) {
    return kErrorCouldNotDuplicateCallingProcessHandle;
  }

  // This instance is ready to become the active session provided that no
  // session has already been registered and shutdown has not started.
  auto session_or_error = session_registry_->RegisterActiveSession(
      base::Process(std::exchange(raw_client_handle, nullptr)));
  if (!session_or_error.has_value()) {
    return session_or_error.error() == SessionRegistry::RegisterError::kStopping
               ? CO_E_SERVER_STOPPING
               : kErrorSessionInProgress;
  }

  // Start the crash handler with a user-specific database on `task_runner_` so
  // it runs strictly before `ElevatedTracingServiceImpl` is constructed without
  // blocking this RPC thread on a `ThreadPool` worker during shutdown.
  if (user_crash_state &&
      !task_runner_->PostTask(
          FROM_HERE, base::BindOnce(
                         [](std::unique_ptr<UserCrashState> user_crash_state,
                            base::FilePath::StringType directory_name) {
                           windows_services::StartCrashHandler(
                               std::move(user_crash_state), directory_name,
                               /*process_type=*/"elevated-tracing-service");
                         },
                         std::move(user_crash_state),
                         elevated_tracing_service::GetStorageDirBasename()))) {
    return CO_E_SERVER_STOPPING;
  }

  mojo::IncomingInvitation invitation = mojo::IncomingInvitation::Accept(
      std::move(endpoint), MOJO_ACCEPT_INVITATION_FLAG_ELEVATED,
      client_process.Handle());
  if (!invitation.is_valid()) {
    return E_INVALIDARG;
  }

  BindService(client_pid, invitation.ExtractMessagePipe(/*name=*/0));

  {
    base::AutoLock lock(lock_);
    accepting_invitation_ = false;
    session_ = std::move(*session_or_error);
  }
  std::move(clear_accepting).Cancel();
  *pid = ::GetCurrentProcessId();
  return S_OK;
}

void SystemTracingSession::BindServiceForTesting(
    base::ProcessId client_pid,
    mojo::ScopedMessagePipeHandle pipe) {
  BindService(client_pid, std::move(pipe));
}

SystemTracingSession::~SystemTracingSession() = default;

void SystemTracingSession::BindService(base::ProcessId client_pid,
                                       mojo::ScopedMessagePipeHandle pipe) {
  service_.emplace(
      task_runner_, client_pid,
      mojo::PendingReceiver<mojom::ElevatedTracingService>(std::move(pipe)));
}

}  // namespace elevated_tracing_service
