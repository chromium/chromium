// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/windows_services/elevated_tracing_service/system_tracing_session.h"

#include <windows.h>

#include <utility>

#include "base/check.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/win/windows_handle_util.h"
#include "chrome/windows_services/elevated_tracing_service/service_integration.h"
#include "chrome/windows_services/service_program/crash_reporting.h"
#include "chrome/windows_services/service_program/get_calling_process.h"
#include "chrome/windows_services/service_program/scoped_client_impersonation.h"
#include "chrome/windows_services/service_program/user_crash_state.h"
#include "components/tracing/common/etw_system_data_source_win.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/platform/platform_channel_endpoint.h"
#include "mojo/public/cpp/platform/platform_handle.h"
#include "mojo/public/cpp/system/handle.h"
#include "mojo/public/cpp/system/invitation.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "services/tracing/public/cpp/traced_process.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"

namespace elevated_tracing_service {

namespace {

// Invoked on `task_runner_`.
void OnTracedProcessReceiver(base::ProcessId client_pid,
                             mojo::ScopedMessagePipeHandle pipe) {
  // Register the ETW data source the first time a handle is received.
  [[maybe_unused]] static const bool etw_data_source_registered = [client_pid] {
    tracing::EtwSystemDataSource::Register(client_pid);
    return true;
  }();
  // Drop any previous connection before accepting the new one.
  tracing::TracedProcess::ResetTracedProcessReceiver();
  tracing::TracedProcess::OnTracedProcessRequest(
      mojo::PendingReceiver<tracing::mojom::TracedProcess>(std::move(pipe)));
}

}  // namespace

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
  // it runs strictly before `OnTracedProcessReceiver` without blocking this RPC
  // thread on a `ThreadPool` worker during shutdown.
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

  if (!task_runner_->PostTask(
          FROM_HERE,
          base::BindOnce(&OnTracedProcessReceiver, client_pid,
                         invitation.ExtractMessagePipe(/*name=*/0)))) {
    return CO_E_SERVER_STOPPING;
  }

  {
    base::AutoLock lock(lock_);
    accepting_invitation_ = false;
    session_ = std::move(*session_or_error);
  }
  std::move(clear_accepting).Cancel();
  *pid = ::GetCurrentProcessId();
  return S_OK;
}

SystemTracingSession::~SystemTracingSession() = default;

}  // namespace elevated_tracing_service
