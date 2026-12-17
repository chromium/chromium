// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/tracing/windows_system_tracing_client_impl_win.h"

#include <objbase.h>

#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/win/com_init_util.h"
#include "base/win/win_util.h"
#include "base/win/windows_handle_util.h"
#include "chrome/install_static/install_util.h"
#include "chrome/installer/util/install_service_work_item.h"
#include "mojo/public/cpp/platform/platform_channel.h"
#include "mojo/public/cpp/system/invitation.h"
#include "mojo/public/cpp/system/message_pipe.h"

namespace {

// Non-owning pointer to the currently active or connecting generation. Cleared
// on launch failure, Mojo disconnect, or when the last reference drops.
WindowsSystemTracingClientImpl* g_instance = nullptr;

WindowsSystemTracingClientImpl::HostFactory& GetHostFactory() {
  static base::NoDestructor<WindowsSystemTracingClientImpl::HostFactory>
      factory;
  return *factory;
}

enum class LaunchStage {
  kCoCreateInstance,
  kCoSetProxyBlanket,
  kAcceptInvitation,
};

// Records the result of one stage while launching the elevated tracing service.
void RecordLaunchResult(LaunchStage stage, HRESULT result) {
  std::string_view stage_name;
  switch (stage) {
    case LaunchStage::kCoCreateInstance:
      stage_name = "CoCreateInstance";
      break;
    case LaunchStage::kCoSetProxyBlanket:
      stage_name = "CoSetProxyBlanket";
      break;
    case LaunchStage::kAcceptInvitation:
      stage_name = "AcceptInvitation";
      break;
  }
  base::UmaHistogramSparse(
      base::StrCat(
          {"Tracing.ElevatedTracingService.LaunchResult.", stage_name}),
      result);
}

}  // namespace

// WindowsSystemTracingClientImpl::Host ----------------------------------------

WindowsSystemTracingClientImpl::Host::Host(const CLSID& clsid, const IID& iid)
    : clsid_(clsid), iid_(iid) {}

WindowsSystemTracingClientImpl::Host::~Host() = default;

base::expected<WindowsSystemTracingClientImpl::ServiceState, HRESULT>
WindowsSystemTracingClientImpl::Host::LaunchService() {
  base::win::AssertComInitialized();

  if (auto session_or_result = CreateSession(); session_or_result.has_value()) {
    return Invite(std::move(session_or_result).value());
  } else {
    return base::unexpected(session_or_result.error());
  }
}

base::expected<Microsoft::WRL::ComPtr<ISystemTraceSession>, HRESULT>
WindowsSystemTracingClientImpl::Host::CreateSession() {
  Microsoft::WRL::ComPtr<ISystemTraceSession> trace_session;
  HRESULT hresult = ::CoCreateInstance(
      clsid_, /*pUnkOuter=*/nullptr, CLSCTX_LOCAL_SERVER, iid_, &trace_session);
  // Do not record failure to create the instance if the service isn't
  // registered. This is expected for per-machine beta and stable installs for
  // which the user has not manually registered the service via
  // chrome://traces-internals/scenarios.
  if (hresult != REGDB_E_CLASSNOTREG ||
      installer::InstallServiceWorkItem::IsComServiceInstalled(clsid_)) {
    RecordLaunchResult(LaunchStage::kCoCreateInstance, hresult);
  }
  if (FAILED(hresult)) {
    return base::unexpected(hresult);
  }

  hresult = ::CoSetProxyBlanket(trace_session.Get(), RPC_C_AUTHN_DEFAULT,
                                RPC_C_AUTHZ_DEFAULT, COLE_DEFAULT_PRINCIPAL,
                                RPC_C_AUTHN_LEVEL_PKT_PRIVACY,
                                RPC_C_IMP_LEVEL_IMPERSONATE,
                                /*pAuthInfo=*/nullptr, EOAC_DYNAMIC_CLOAKING);
  RecordLaunchResult(LaunchStage::kCoSetProxyBlanket, hresult);
  if (FAILED(hresult)) {
    return base::unexpected(hresult);
  }
  return base::ok(std::move(trace_session));
}

base::expected<WindowsSystemTracingClientImpl::ServiceState, HRESULT>
WindowsSystemTracingClientImpl::Host::Invite(
    Microsoft::WRL::ComPtr<ISystemTraceSession> trace_session) {
  mojo::PlatformChannel channel;
  DWORD pid = base::kNullProcessId;
  auto remote_endpoint = channel.TakeRemoteEndpoint();
  HRESULT hresult = trace_session->AcceptInvitation(
      base::win::HandleToUint32(
          remote_endpoint.platform_handle().GetHandle().get()),
      &pid);
  RecordLaunchResult(LaunchStage::kAcceptInvitation, hresult);
  if (FAILED(hresult)) {
    return base::unexpected(hresult);
  }

  mojo::OutgoingInvitation invitation;
  invitation.set_extra_flags(MOJO_SEND_INVITATION_FLAG_ELEVATED);
  mojo::ScopedMessagePipeHandle pipe = invitation.AttachMessagePipe(/*name=*/0);
  mojo::OutgoingInvitation::Send(std::move(invitation),
                                 /*target_process=*/base::kNullProcessHandle,
                                 channel.TakeLocalEndpoint());

  trace_session_ = std::move(trace_session);
  return base::ok(ServiceState(pid, std::move(pipe)));
}

void WindowsSystemTracingClientImpl::Host::ResetSession() {
  trace_session_.Reset();
}

// WindowsSystemTracingClientImpl ----------------------------------------------

// static
base::AutoReset<WindowsSystemTracingClientImpl::HostFactory>
WindowsSystemTracingClientImpl::SetHostFactoryForTesting(HostFactory factory) {
  CHECK(!g_instance);
  return base::AutoReset<HostFactory>(&GetHostFactory(), std::move(factory));
}

WindowsSystemTracingClientImpl::WindowsSystemTracingClientImpl(
    base::SequenceBound<Host> host)
    : host_(std::move(host)),
      pending_receiver_(remote_.BindNewPipeAndPassReceiver()) {
  CHECK(host_);
  // Unretained is safe because `remote_` is owned by `this`.
  remote_.set_disconnect_handler(
      base::BindOnce(&WindowsSystemTracingClientImpl::OnServiceDisconnected,
                     base::Unretained(this)));

  host_.AsyncCall(&Host::LaunchService)
      .Then(
          base::BindOnce(&WindowsSystemTracingClientImpl::OnLaunchServiceResult,
                         weak_factory_.GetWeakPtr()));
}

WindowsSystemTracingClientImpl::~WindowsSystemTracingClientImpl() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // `g_instance` may already be null or point to a newer generation if this
  // generation previously failed to launch or disconnected.
  if (g_instance == this) {
    g_instance = nullptr;
  }
}

elevated_tracing_service::mojom::ElevatedTracingService&
WindowsSystemTracingClientImpl::GetService() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return *remote_.get();
}

std::optional<WindowsSystemTracingClient::LaunchResult>
WindowsSystemTracingClientImpl::GetLaunchResult() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return launch_result_;
}

base::CallbackListSubscription WindowsSystemTracingClientImpl::WaitForLaunch(
    LaunchCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::CallbackListSubscription subscription =
      launch_callbacks_.Add(std::move(callback));
  if (launch_result_.has_value()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&WindowsSystemTracingClientImpl::NotifyLaunchCallbacks,
                       weak_factory_.GetWeakPtr()));
  }
  return subscription;
}

void WindowsSystemTracingClientImpl::OnLaunchServiceResult(
    base::expected<ServiceState, HRESULT> result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!launch_result_.has_value());

  if (result.has_value()) {
    auto [pid, service_pipe] = std::move(result).value();
    CHECK_EQ(mojo::FuseMessagePipes(pending_receiver_.PassPipe(),
                                    std::move(service_pipe)),
             MOJO_RESULT_OK);
    launch_result_ = base::ok(pid);
  } else {
    launch_result_ = base::unexpected(result.error());
    if (g_instance == this) {
      g_instance = nullptr;
    }
    // Close pipe 0 only after `launch_result_` is recorded and `g_instance` is
    // cleared so pipelined error handlers observe `GetLaunchResult()`.
    pending_receiver_.reset();
  }

  NotifyLaunchCallbacks();
}

void WindowsSystemTracingClientImpl::OnServiceDisconnected() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (launch_result_.has_value() && !launch_result_->has_value()) {
    return;
  }
  if (g_instance == this) {
    g_instance = nullptr;
  }
  // Keep `remote_` bound in its disconnected state so `GetService()` remains
  // safely callable for surviving holders.
  host_.AsyncCall(&Host::ResetSession);
}

void WindowsSystemTracingClientImpl::NotifyLaunchCallbacks() {
  scoped_refptr<WindowsSystemTracingClientImpl> keep_alive(this);
  launch_callbacks_.Notify(launch_result_.value());
}

// WindowsSystemTracingClient --------------------------------------------------

// static
scoped_refptr<WindowsSystemTracingClient>
WindowsSystemTracingClient::GetInstance() {
  if (g_instance) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(g_instance->sequence_checker_);
    return base::WrapRefCounted(g_instance);
  }

  auto& test_factory = GetHostFactory();
  base::SequenceBound<WindowsSystemTracingClientImpl::Host> host =
      test_factory ? test_factory.Run()
                   : base::SequenceBound<WindowsSystemTracingClientImpl::Host>(
                         base::ThreadPool::CreateCOMSTATaskRunner(
                             {base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN,
                              base::MayBlock()}),
                         install_static::GetTracingServiceClsid(),
                         install_static::GetTracingServiceIid());
  scoped_refptr<WindowsSystemTracingClientImpl> client =
      base::AdoptRef(new WindowsSystemTracingClientImpl(std::move(host)));
  g_instance = client.get();
  return client;
}
