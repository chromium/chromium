// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/net/network_diagnostics/fake_udp_socket.h"

#include <optional>
#include <utility>

#include "base/containers/span.h"
#include "net/base/ip_endpoint.h"

namespace ash {
namespace network_diagnostics {

namespace {}  // namespace

FakeUdpSocket::FakeUdpSocket() = default;

FakeUdpSocket::~FakeUdpSocket() = default;

void FakeUdpSocket::Connect(const net::IPEndPoint& remote_addr,
                            network::mojom::UDPSocketOptionsPtr options,
                            ConnectCallback callback) {
  CHECK(task_environment_, base::NotFatalUntil::M161);

  task_environment_->FastForwardBy(connection_delay_);
  if (mojo_disconnect_on_connect_) {
    receiver_.reset();
    return;
  }
  std::move(callback).Run(udp_connect_code_, net::IPEndPoint());
}

void FakeUdpSocket::Bind(const net::IPEndPoint& local_addr,
                         network::mojom::UDPSocketOptionsPtr options,
                         BindCallback callback) {
  NOTREACHED();
}

void FakeUdpSocket::SetBroadcast(bool broadcast,
                                 SetBroadcastCallback callback) {
  NOTREACHED();
}

void FakeUdpSocket::SetSendBufferSize(int32_t send_buffer_size,
                                      SetSendBufferSizeCallback callback) {
  NOTREACHED();
}

void FakeUdpSocket::SetReceiveBufferSize(int32_t receive_buffer_size,
                                         SetSendBufferSizeCallback callback) {
  NOTREACHED();
}

void FakeUdpSocket::SetDiffServCodePoint(
    uint8_t dscp,
    SetDiffServCodePointCallback callback) {
  NOTREACHED();
}

void FakeUdpSocket::JoinGroup(
    const net::IPAddress& group_address,
    const std::optional<net::IPAddress>& source_address,
    JoinGroupCallback callback) {
  NOTREACHED();
}

void FakeUdpSocket::LeaveGroup(
    const net::IPAddress& group_address,
    const std::optional<net::IPAddress>& source_address,
    LeaveGroupCallback callback) {
  NOTREACHED();
}

void FakeUdpSocket::ReceiveMore(uint32_t num_additional_datagrams) {
  CHECK(remote_.is_bound(), base::NotFatalUntil::M161);
  CHECK(task_environment_, base::NotFatalUntil::M161);

  task_environment_->FastForwardBy(receive_delay_);
  if (mojo_disconnect_on_receive_) {
    remote_.reset();
    return;
  }

  remote_->OnReceived(udp_on_received_code_, net::IPEndPoint(),
                      std::move(udp_on_received_data_));
}

void FakeUdpSocket::ReceiveMoreWithBufferSize(uint32_t num_additional_datagrams,
                                              uint32_t buffer_size) {
  NOTREACHED();
}

void FakeUdpSocket::SendTo(
    const net::IPEndPoint& dest_addr,
    base::span<const uint8_t> data,
    const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
    SendToCallback callback) {
  NOTREACHED();
}

void FakeUdpSocket::Send(
    base::span<const uint8_t> data,
    const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
    SendCallback callback) {
  CHECK(task_environment_, base::NotFatalUntil::M161);

  task_environment_->FastForwardBy(send_delay_);
  if (mojo_disconnect_on_send_) {
    receiver_.reset();
    return;
  }
  std::move(callback).Run(udp_send_code_);
}

void FakeUdpSocket::Close() {
  NOTREACHED();
}

void FakeUdpSocket::BindReceiver(
    mojo::PendingReceiver<network::mojom::UDPSocket> socket) {
  CHECK(!receiver_.is_bound(), base::NotFatalUntil::M161);

  receiver_.Bind(std::move(socket));
}

void FakeUdpSocket::BindRemote(
    mojo::PendingRemote<network::mojom::UDPSocketListener> socket_listener) {
  CHECK(!remote_.is_bound(), base::NotFatalUntil::M161);

  remote_.Bind(std::move(socket_listener));
}

}  // namespace network_diagnostics
}  // namespace ash
