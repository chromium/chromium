// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/mirroring/service/fake_socket_factory.h"

#include <algorithm>
#include <memory>

#include "base/compiler_specific.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "net/base/ip_address.h"
#include "net/base/net_errors.h"
#include "net/log/net_log_source.h"
#include "net/socket/udp_server_socket.h"
#include "services/network/public/mojom/clear_data_filter.mojom.h"
#include "services/network/test/test_url_loader_factory.h"

namespace mirroring {

net::IPEndPoint GetFreeLocalPort() {
  std::unique_ptr<net::UDPServerSocket> receive_socket(
      new net::UDPServerSocket(nullptr, net::NetLogSource()));
  receive_socket->AllowAddressReuse();
  CHECK_EQ(net::OK, receive_socket->Listen(
                        net::IPEndPoint(net::IPAddress::IPv4Localhost(), 0)));
  net::IPEndPoint endpoint;
  CHECK_EQ(net::OK, receive_socket->GetLocalAddress(&endpoint));
  return endpoint;
}

MockUdpSocket::MockUdpSocket(
    mojo::PendingReceiver<network::mojom::UDPSocket> receiver,
    mojo::PendingRemote<network::mojom::UDPSocketListener> listener)
    : receiver_(this, std::move(receiver)), listener_(std::move(listener)) {}

MockUdpSocket::~MockUdpSocket() = default;

void MockUdpSocket::Bind(const net::IPEndPoint& local_addr,
                         network::mojom::UDPSocketOptionsPtr options,
                         BindCallback callback) {
  const uint16_t port = GetFreeLocalPort().port();
  bound_local_addr_ = net::IPEndPoint(local_addr.address().IsIPv6()
                                          ? net::IPAddress::IPv6Localhost()
                                          : net::IPAddress::IPv4Localhost(),
                                      port);
  std::move(callback).Run(net::OK, bound_local_addr_);
}

void MockUdpSocket::Connect(const net::IPEndPoint& remote_addr,
                            network::mojom::UDPSocketOptionsPtr options,
                            ConnectCallback callback) {
  std::move(callback).Run(net::OK, GetFreeLocalPort());
}

void MockUdpSocket::SetDiffServCodePoint(
    uint8_t dscp,
    SetDiffServCodePointCallback callback) {
  OnSetDiffServCodePoint(dscp);
  std::move(callback).Run(set_dscp_result_);
}

void MockUdpSocket::ReceiveMore(uint32_t num_additional_datagrams) {
  num_ask_for_receive_ += num_additional_datagrams;
}

void MockUdpSocket::SendTo(
    const net::IPEndPoint& dest_addr,
    base::span<const uint8_t> data,
    const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
    SendToCallback callback) {
  if (bound_local_addr_.address().IsValid() &&
      dest_addr.GetFamily() != bound_local_addr_.GetFamily()) {
    std::move(callback).Run(net::ERR_ADDRESS_INVALID);
    return;
  }
  sending_packet_ =
      std::make_unique<media::cast::Packet>(data.begin(), data.end());
  std::move(callback).Run(net::OK);
  if (packet_callback_) {
    packet_callback_.Run(*sending_packet_);
  }
  OnSendTo();
}

void MockUdpSocket::Send(
    base::span<const uint8_t> data,
    const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
    SendCallback callback) {
  sending_packet_ =
      std::make_unique<media::cast::Packet>(data.begin(), data.end());
  std::move(callback).Run(net::OK);
  if (packet_callback_) {
    packet_callback_.Run(*sending_packet_);
  }
  OnSend();
}

void MockUdpSocket::OnReceivedPacket(const media::cast::Packet& packet,
                                     const net::IPEndPoint& source_endpoint) {
  if (num_ask_for_receive_) {
    listener_->OnReceived(net::OK, source_endpoint,
                          base::span<const uint8_t>(packet));
    ASSERT_LT(0, num_ask_for_receive_);
    --num_ask_for_receive_;
  }
}

void MockUdpSocket::VerifySendingPacket(const media::cast::Packet& packet) {
  EXPECT_TRUE(std::ranges::equal(packet, *sending_packet_));
}

MockSocketFactory::MockSocketFactory(
    mojo::PendingReceiver<network::mojom::SocketFactory> receiver)
    : receiver_(this, std::move(receiver)) {}
MockSocketFactory::~MockSocketFactory() = default;

void MockSocketFactory::CreateUDPSocket(
    mojo::PendingReceiver<network::mojom::UDPSocket> receiver,
    mojo::PendingRemote<network::mojom::UDPSocketListener> listener) {
  udp_socket_ = std::make_unique<testing::NiceMock<MockUdpSocket>>(
      std::move(receiver), std::move(listener));
  if (on_udp_socket_created_cb_) {
    on_udp_socket_created_cb_.Run(udp_socket_.get());
  }
  OnUDPSocketCreated();
}

void MockSocketFactory::CreateTCPConnectedSocket(
    const std::optional<net::IPEndPoint>& local_addr,
    const net::AddressList& remote_addr_list,
    network::mojom::TCPConnectedSocketOptionsPtr tcp_connected_socket_options,
    const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
    mojo::PendingReceiver<network::mojom::TCPConnectedSocket> socket,
    mojo::PendingRemote<network::mojom::SocketObserver> observer,
    CreateTCPConnectedSocketCallback callback) {
  std::move(callback).Run(net::ERR_FAILED, std::nullopt, std::nullopt,
                          mojo::ScopedDataPipeConsumerHandle{},
                          mojo::ScopedDataPipeProducerHandle{});
}

}  // namespace mirroring
