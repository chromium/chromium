// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TRACING_WINDOWS_SYSTEM_TRACING_CLIENT_IMPL_WIN_H_
#define CHROME_BROWSER_TRACING_WINDOWS_SYSTEM_TRACING_CLIENT_IMPL_WIN_H_

#include <wrl/client.h>

#include <optional>
#include <utility>

#include "base/auto_reset.h"
#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/process/process_handle.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "base/threading/sequence_bound.h"
#include "base/types/expected.h"
#include "base/win/windows_types.h"
#include "chrome/browser/tracing/windows_system_tracing_client_win.h"
#include "chrome/windows_services/elevated_tracing_service/public/mojom/elevated_tracing_service.mojom.h"
#include "chrome/windows_services/elevated_tracing_service/tracing_service_idl.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/message_pipe.h"

// Sequence-affine refcounted client owning the pipelined `mojo::Remote` and a
// `SequenceBound<Host>` on a shared COM STA thread; cleared as the active
// `GetInstance()` singleton on launch failure, disconnect, or last release.
class WindowsSystemTracingClientImpl final : public WindowsSystemTracingClient {
 public:
  using ServiceState =
      std::pair<base::ProcessId, mojo::ScopedMessagePipeHandle>;

  // Lives on a STA COM thread. Public for ease of testing.
  class Host {
   public:
    Host(const CLSID& clsid, const IID& iid);
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;
    virtual ~Host();

    // Launches the system tracing service. Returns the service's pid and
    // initial message pipe on success, or a failure reason in case of failure.
    virtual base::expected<ServiceState, HRESULT> LaunchService();

    // Creates the trace session object. Public for ease of testing.
    base::expected<Microsoft::WRL::ComPtr<ISystemTraceSession>, HRESULT>
    CreateSession();

    // Sends the mojo invitation to the service. Public for ease of testing.
    base::expected<ServiceState, HRESULT> Invite(
        Microsoft::WRL::ComPtr<ISystemTraceSession> trace_session);

    virtual void ResetSession();

   private:
    // The system tracing service's class and interface ids.
    const CLSID clsid_;
    const IID iid_;

    // The trace session in the system tracing service.
    Microsoft::WRL::ComPtr<ISystemTraceSession> trace_session_;
  };

  using HostFactory = base::RepeatingCallback<base::SequenceBound<Host>()>;

  // Overrides the `Host` factory used by `GetInstance()` for the lifetime of
  // the returned `AutoReset`.
  static base::AutoReset<HostFactory> SetHostFactoryForTesting(
      HostFactory factory);

  WindowsSystemTracingClientImpl(const WindowsSystemTracingClientImpl&) =
      delete;
  WindowsSystemTracingClientImpl& operator=(
      const WindowsSystemTracingClientImpl&) = delete;

  // WindowsSystemTracingClient:
  elevated_tracing_service::mojom::ElevatedTracingService& GetService()
      override;
  std::optional<LaunchResult> GetLaunchResult() const override;
  [[nodiscard]] base::CallbackListSubscription WaitForLaunch(
      LaunchCallback callback) override;

 private:
  friend class WindowsSystemTracingClient;

  explicit WindowsSystemTracingClientImpl(base::SequenceBound<Host> host);
  ~WindowsSystemTracingClientImpl() override;

  void OnLaunchServiceResult(base::expected<ServiceState, HRESULT> result);
  void OnServiceDisconnected();
  void NotifyLaunchCallbacks() VALID_CONTEXT_REQUIRED(sequence_checker_);

  SEQUENCE_CHECKER(sequence_checker_);
  // Destroyed after `remote_` so closing the Mojo pipe precedes tearing down
  // the COM session on the worker thread.
  base::SequenceBound<Host> host_ GUARDED_BY_CONTEXT(sequence_checker_);
  mojo::Remote<elevated_tracing_service::mojom::ElevatedTracingService> remote_
      GUARDED_BY_CONTEXT(sequence_checker_);
  // Holds the local receiver end of `remote_` until COM launch completes, then
  // fuses it with the service's pipe on success or closes it after recording
  // `launch_result_` on failure.
  mojo::PendingReceiver<elevated_tracing_service::mojom::ElevatedTracingService>
      pending_receiver_ GUARDED_BY_CONTEXT(sequence_checker_);
  std::optional<LaunchResult> launch_result_
      GUARDED_BY_CONTEXT(sequence_checker_);
  base::OnceCallbackList<void(LaunchResult)> launch_callbacks_
      GUARDED_BY_CONTEXT(sequence_checker_);
  base::WeakPtrFactory<WindowsSystemTracingClientImpl> weak_factory_
      GUARDED_BY_CONTEXT(sequence_checker_){this};
};

#endif  // CHROME_BROWSER_TRACING_WINDOWS_SYSTEM_TRACING_CLIENT_IMPL_WIN_H_
