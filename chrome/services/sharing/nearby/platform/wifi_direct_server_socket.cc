// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/services/sharing/nearby/platform/wifi_direct_server_socket.h"

#include "base/barrier_closure.h"
#include "base/check.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/histogram_functions.h"
#include "base/synchronization/waitable_event.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/services/sharing/nearby/platform/wifi_direct_socket.h"
#include "net/socket/tcp_client_socket.h"

namespace nearby::chrome {

WifiDirectServerSocket::WifiDirectServerSocket(
    scoped_refptr<base::SequencedTaskRunner> task_runner,
    mojo::PlatformHandle handle,
    mojo::PendingRemote<sharing::mojom::FirewallHole> firewall_hole,
    std::unique_ptr<net::TCPServerSocket> tcp_server_socket)
    : task_runner_(std::move(task_runner)),
      handle_(std::move(handle)),
      tcp_server_socket_(std::move(tcp_server_socket)) {
  CHECK(task_runner_);
  if (tcp_server_socket_) {
    // `tcp_server_socket_` adopted and owns closing the underlying FD.
    handle_.release();
  }
  firewall_hole_.Bind(std::move(firewall_hole), task_runner_);
  firewall_hole_.set_disconnect_handler(
      base::BindOnce(&WifiDirectServerSocket::OnFirewallHoleDisconnect,
                     weak_ptr_factory_.GetWeakPtr()),
      task_runner_);
}

WifiDirectServerSocket::~WifiDirectServerSocket() {
  Close();
}

// api::WifiDirectServerSocket
std::string WifiDirectServerSocket::GetIPAddress() const {
  CHECK(tcp_server_socket_);
  net::IPEndPoint address;
  tcp_server_socket_->GetLocalAddress(&address);
  return address.address().ToString();
}

int WifiDirectServerSocket::GetPort() const {
  CHECK(tcp_server_socket_);
  net::IPEndPoint address;
  tcp_server_socket_->GetLocalAddress(&address);
  return address.port();
}

std::unique_ptr<api::WifiDirectSocket> WifiDirectServerSocket::Accept() {
  CHECK(!task_runner_->RunsTasksInCurrentSequence());

  bool success = false;
  net::IPEndPoint accepted_address;
  std::unique_ptr<net::StreamSocket> accepted_socket;
  base::WaitableEvent accept_event;
  if (task_runner_->PostTask(
          FROM_HERE, base::BindOnce(&WifiDirectServerSocket::DoAccept,
                                    base::Unretained(this), &accepted_address,
                                    &accepted_socket, &success,
                                    base::ScopedClosureRunner(base::BindOnce(
                                        &base::WaitableEvent::Signal,
                                        base::Unretained(&accept_event)))))) {
    base::ScopedAllowBaseSyncPrimitives allow_wait;
    accept_event.Wait();
  }

  base::UmaHistogramBoolean(
      "Nearby.Connections.WifiDirect.ServerSocket.Accept.Result", success);
  if (!success) {
    return nullptr;
  }

  return std::make_unique<WifiDirectSocket>(task_runner_,
                                            std::move(accepted_socket));
}

Exception WifiDirectServerSocket::Close() {
  bool was_open = false;

  // Directly call `CloseSocket` if the current sequence is on the appropriate
  // task runner.
  if (task_runner_->RunsTasksInCurrentSequence()) {
    CloseSocket(&was_open, base::ScopedClosureRunner());
    return {was_open ? Exception::kSuccess : Exception::kFailed};
  }

  // Cleanup the socket on the IO thread. `ScopedClosureRunner` ensures
  // `waitable_event` is signaled even if `task_runner_` drops the task during
  // shutdown.
  base::WaitableEvent waitable_event;
  if (task_runner_->PostTask(
          FROM_HERE, base::BindOnce(&WifiDirectServerSocket::CloseSocket,
                                    base::Unretained(this), &was_open,
                                    base::ScopedClosureRunner(base::BindOnce(
                                        &base::WaitableEvent::Signal,
                                        base::Unretained(&waitable_event)))))) {
    base::ScopedAllowBaseSyncPrimitives allow_wait;
    waitable_event.Wait();
  }

  return {was_open ? Exception::kSuccess : Exception::kFailed};
}

void WifiDirectServerSocket::DoAccept(
    net::IPEndPoint* accepted_address,
    std::unique_ptr<net::StreamSocket>* accepted_socket,
    bool* did_succeed,
    base::ScopedClosureRunner on_complete) {
  CHECK(task_runner_->RunsTasksInCurrentSequence());
  // We cannot accept connections if the firewall hole has disconnected.
  // Check this before `!tcp_server_socket_` because the disconnect handler
  // also closes the server socket.
  if (is_firewall_hole_disconnected_) {
    base::UmaHistogramEnumeration(
        "Nearby.Connections.WifiDirect.ServerSocket.Accept.Error",
        WifiDirectServerSocketError::kFirewallHoleDisconnected);
    return;
  }

  // Ensure that the socket has not been closed.
  if (!tcp_server_socket_) {
    base::UmaHistogramEnumeration(
        "Nearby.Connections.WifiDirect.ServerSocket.Accept.Error",
        WifiDirectServerSocketError::kSocketClosed);
    return;
  }

  // Use a two-step barrier so `on_complete` does not signal `Accept()` until
  // both `DoAccept()` returns and the `OnAccept` callback has either run or
  // been dropped. On synchronous completion (`result != net::ERR_IO_PENDING`),
  // `tcp_server_socket_->Accept()` drops its callback before `DoAccept()` calls
  // `OnAccept()`, so holding `do_accept_done` prevents `Accept()` from waking
  // before `accepted_socket`, `accepted_address`, and `*did_succeed` are
  // written.
  base::RepeatingClosure barrier =
      base::BarrierClosure(2, on_complete.Release());
  base::ScopedClosureRunner do_accept_done(barrier);

  int result = tcp_server_socket_->Accept(
      accepted_socket,
      base::BindOnce(&WifiDirectServerSocket::OnAccept, base::Unretained(this),
                     did_succeed, base::ScopedClosureRunner(barrier)),
      accepted_address);
  // In the case where there was not a pending connection request, this call
  // will return `ERR_IO_PENDING`. This means the provided callback will be
  // called with the result, when it occurs. In all other cases, we have the
  // result immediately and should manually propagate this to the callback.
  if (result != net::ERR_IO_PENDING) {
    OnAccept(did_succeed, base::ScopedClosureRunner(), result);
  }
}

void WifiDirectServerSocket::OnAccept(bool* did_succeed,
                                      base::ScopedClosureRunner on_complete,
                                      int result) {
  CHECK(task_runner_->RunsTasksInCurrentSequence());
  *did_succeed = (result == net::OK);
  if (!did_succeed) {
    base::UmaHistogramEnumeration(
        "Nearby.Connections.WifiDirect.ServerSocket.Accept.Error",
        WifiDirectServerSocketError::kSocketFailure);
  }
  on_complete.RunAndReset();
}

void WifiDirectServerSocket::CloseSocket(
    bool* was_open,
    base::ScopedClosureRunner on_complete) {
  CHECK(task_runner_->RunsTasksInCurrentSequence());
  // Invalidate weak pointers on `task_runner_` before teardown so any queued
  // `OnFirewallHoleDisconnect` callback becomes a no-op even if this object is
  // destroyed immediately after `Close()` returns (on or off `task_runner_`).
  weak_ptr_factory_.InvalidateWeakPtrs();
  if (was_open) {
    *was_open = (tcp_server_socket_ != nullptr);
  }
  firewall_hole_.reset();
  handle_.reset();

  // Destroying `tcp_server_socket_` cancels any pending accept (unregistering
  // its epoll watcher before closing the FD) and drops its `OnAccept` callback,
  // whose `ScopedClosureRunner` unblocks the waiting `Accept()` call after
  // socket cleanup has finished.
  tcp_server_socket_.reset();
  on_complete.RunAndReset();
}

void WifiDirectServerSocket::OnFirewallHoleDisconnect() {
  CHECK(task_runner_->RunsTasksInCurrentSequence());
  is_firewall_hole_disconnected_ = true;

  // Close the socket so that Nearby Connections knows that there will not be
  // any new incoming connections.
  // Note: This is a callback that is bound to the provided `task_runner`, which
  // is the appropriate place to destroy the stored socket and firewall hole.
  CloseSocket(/*was_open=*/nullptr, base::ScopedClosureRunner());
}

}  // namespace nearby::chrome
