// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/network/p2p/socket_tcp.h"

#include <stddef.h>
#include <stdint.h>

#include <array>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>

#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/numerics/byte_conversions.h"
#include "base/numerics/safe_conversions.h"
#include "base/run_loop.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "components/webrtc/fake_ssl_client_socket.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "net/base/address_list.h"
#include "net/base/features.h"
#include "net/base/host_port_pair.h"
#include "net/base/ip_address.h"
#include "net/base/ip_endpoint.h"
#include "net/base/network_anonymization_key.h"
#include "net/dns/mock_host_resolver.h"
#include "net/socket/socket_test_util.h"
#include "net/socket/stream_socket.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "net/url_request/url_request_context.h"
#include "net/url_request/url_request_context_builder.h"
#include "net/url_request/url_request_test_util.h"
#include "services/network/p2p/socket_test_utils.h"
#include "services/network/proxy_resolving_client_socket_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/webrtc/rtc_base/time_utils.h"

using ::testing::_;
using ::testing::Assign;
using ::testing::DeleteArg;
using ::testing::DoAll;
using ::testing::Return;
using ::testing::SaveArg;

namespace network {

class P2PSocketTcpTestBase : public testing::Test {
 protected:
  // It is the helper method to get easy access to matcher.
  MOCK_METHOD(void,
              SinglePacketReceptionHelper,
              (const net::IPEndPoint& socket_address,
               base::span<const uint8_t> data,
               base::TimeTicks timestamp));

  explicit P2PSocketTcpTestBase(P2PSocketType type) : socket_type_(type) {}

  void SetUp() override {
    mojo::PendingRemote<mojom::P2PSocketClient> socket_client;
    mojo::PendingRemote<mojom::P2PSocket> socket;
    auto socket_receiver = socket.InitWithNewPipeAndPassReceiver();

    fake_client_ = std::make_unique<FakeSocketClient>(
        std::move(socket), socket_client.InitWithNewPipeAndPassReceiver());

    EXPECT_CALL(*fake_client_.get(), SocketCreated(_, _)).Times(1);

    // Unpack received batching packets for testing.
    ON_CALL(*fake_client_.get(), DataReceived(_))
        .WillByDefault(
            [this](const std::vector<network::mojom::P2PReceivedPacketPtr>
                       packets) {
              for (auto& packet : packets) {
                SinglePacketReceptionHelper(packet->socket_address,
                                            packet->data, packet->timestamp);
              }
              return;
            });

    if (socket_type_ == P2P_SOCKET_TCP_CLIENT) {
      socket_impl_ = std::make_unique<P2PSocketTcp>(
          &socket_delegate_, std::move(socket_client),
          std::move(socket_receiver), P2P_SOCKET_TCP_CLIENT,
          TRAFFIC_ANNOTATION_FOR_TESTS, nullptr);
    } else {
      socket_impl_ = std::make_unique<P2PSocketStunTcp>(
          &socket_delegate_, std::move(socket_client),
          std::move(socket_receiver), P2P_SOCKET_STUN_TCP_CLIENT,
          TRAFFIC_ANNOTATION_FOR_TESTS, nullptr);
    }

    socket_ = new FakeSocket(&sent_data_);
    socket_->SetLocalAddress(ParseAddress(kTestLocalIpAddress, kTestPort1));
    socket_impl_->socket_.reset(socket_);

    dest_.ip_address = ParseAddress(kTestIpAddress1, kTestPort1);

    local_address_ = ParseAddress(kTestLocalIpAddress, kTestPort1);

    socket_impl_->remote_address_ = dest_;
    socket_impl_->OnConnected(net::OK);
    base::RunLoop().RunUntilIdle();
  }

  // Opens the socket again as if it had connected by hostname to
  // `peer_address`. Test-only shortcut: `SetUp()` already opened the socket.
  void ReconnectWithPeerAddress(const net::IPEndPoint& peer_address) {
    socket_->SetPeerAddress(peer_address);
    socket_impl_->remote_address_.ip_address =
        net::IPEndPoint(net::IPAddress(), peer_address.port());
    socket_impl_->OnConnected(net::OK);
  }

  std::string IntToSize(int size) {
    return std::string(base::as_string_view(
        base::U16ToBigEndian(base::checked_cast<uint16_t>(size))));
  }

  base::test::TaskEnvironment task_environment_;
  std::string sent_data_;
  std::unique_ptr<P2PSocketTcpBase> socket_impl_;
  raw_ptr<FakeSocket> socket_;  // Owned by |socket_impl_|.
  FakeP2PSocketDelegate socket_delegate_;
  std::unique_ptr<FakeSocketClient> fake_client_;

  net::IPEndPoint local_address_;
  P2PHostAndIPEndPoint dest_;
  P2PSocketType socket_type_;
};

class P2PSocketTcpTest : public P2PSocketTcpTestBase {
 protected:
  P2PSocketTcpTest() : P2PSocketTcpTestBase(P2P_SOCKET_TCP_CLIENT) {}
};

class P2PSocketStunTcpTest : public P2PSocketTcpTestBase {
 protected:
  P2PSocketStunTcpTest() : P2PSocketTcpTestBase(P2P_SOCKET_STUN_TCP_CLIENT) {}
};

// Verify that we can send STUN message and that they are formatted
// properly.
TEST_F(P2PSocketTcpTest, SendStunNoAuth) {
  EXPECT_CALL(*fake_client_.get(), SendComplete(_)).Times(3);

  webrtc::AsyncSocketPacketOptions options;
  std::vector<uint8_t> packet1;
  CreateStunRequest(&packet1);
  socket_impl_->Send(packet1, P2PPacketInfo(dest_.ip_address, options, 0));

  std::vector<uint8_t> packet2;
  CreateStunResponse(&packet2);
  socket_impl_->Send(packet2, P2PPacketInfo(dest_.ip_address, options, 0));

  std::vector<uint8_t> packet3;
  CreateStunError(&packet3);
  socket_impl_->Send(packet3, P2PPacketInfo(dest_.ip_address, options, 0));

  std::string expected_data;
  expected_data.append(IntToSize(packet1.size()));
  expected_data.append(packet1.begin(), packet1.end());
  expected_data.append(IntToSize(packet2.size()));
  expected_data.append(packet2.begin(), packet2.end());
  expected_data.append(IntToSize(packet3.size()));
  expected_data.append(packet3.begin(), packet3.end());

  EXPECT_EQ(expected_data, sent_data_);

  base::RunLoop().RunUntilIdle();
}

// Verify that we can receive STUN messages from the socket, and that
// the messages are parsed properly.
TEST_F(P2PSocketTcpTest, ReceiveStun) {
  EXPECT_CALL(*fake_client_.get(), SendComplete(_)).Times(3);

  webrtc::AsyncSocketPacketOptions options;
  std::vector<uint8_t> packet1;
  CreateStunRequest(&packet1);
  socket_impl_->Send(packet1, P2PPacketInfo(dest_.ip_address, options, 0));

  std::vector<uint8_t> packet2;
  CreateStunResponse(&packet2);
  socket_impl_->Send(packet2, P2PPacketInfo(dest_.ip_address, options, 0));

  std::vector<uint8_t> packet3;
  CreateStunError(&packet3);
  socket_impl_->Send(packet3, P2PPacketInfo(dest_.ip_address, options, 0));

  std::string received_data;
  received_data.append(IntToSize(packet1.size()));
  received_data.append(packet1.begin(), packet1.end());
  received_data.append(IntToSize(packet2.size()));
  received_data.append(packet2.begin(), packet2.end());
  received_data.append(IntToSize(packet3.size()));
  received_data.append(packet3.begin(), packet3.end());

  EXPECT_CALL(*fake_client_.get(), DataReceived(_)).Times(3);
  EXPECT_CALL(*this, SinglePacketReceptionHelper(_, SpanEq(packet1), _));
  EXPECT_CALL(*this, SinglePacketReceptionHelper(_, SpanEq(packet2), _));
  EXPECT_CALL(*this, SinglePacketReceptionHelper(_, SpanEq(packet3), _));

  size_t pos = 0;
  auto step_sizes = std::to_array<size_t>({3, 2, 1});
  size_t step = 0;
  while (pos < received_data.size()) {
    size_t step_size = std::min(step_sizes[step], received_data.size() - pos);
    socket_->AppendInputData(
        std::string_view(received_data).substr(pos, step_size));
    pos += step_size;
    if (++step >= std::size(step_sizes))
      step = 0;
  }

  base::RunLoop().RunUntilIdle();
}

// Verify that we can't send data before we've received STUN response
// from the other side.
TEST_F(P2PSocketTcpTest, SendDataNoAuth) {
  webrtc::AsyncSocketPacketOptions options;
  std::vector<uint8_t> packet;
  CreateRandomPacket(&packet);

  socket_ = nullptr;  // Since about to give up ownership of `socket_impl_`.
  auto* socket_impl_ptr = socket_impl_.get();
  socket_delegate_.ExpectDestruction(std::move(socket_impl_));
  socket_impl_ptr->Send(packet, P2PPacketInfo(dest_.ip_address, options, 0));

  EXPECT_EQ(0U, sent_data_.size());

  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(fake_client_->connection_error());
}

// Verify that a failing socket doesn't call its delegate after
// ClearDelegate(). FakeP2PSocketDelegate::DestroySocket() CHECKs that the
// socket is expected to be destroyed.
TEST_F(P2PSocketTcpTest, NoDelegateCallAfterClearDelegate) {
  webrtc::AsyncSocketPacketOptions options;
  std::vector<uint8_t> packet;
  CreateRandomPacket(&packet);

  socket_impl_->ClearDelegate();
  // Sending data before receiving a STUN response fails the socket.
  socket_impl_->Send(packet, P2PPacketInfo(dest_.ip_address, options, 0));

  EXPECT_EQ(0U, sent_data_.size());
  EXPECT_TRUE(
      base::test::RunUntil([&] { return fake_client_->connection_error(); }));
}

// Verify that we can send data after we've received STUN response
// from the other side.
TEST_F(P2PSocketTcpTest, SendAfterStunRequest) {
  // Receive packet from |dest_|.
  std::vector<uint8_t> request_packet;
  CreateStunRequest(&request_packet);

  std::string received_data;
  received_data.append(IntToSize(request_packet.size()));
  received_data.append(request_packet.begin(), request_packet.end());

  EXPECT_CALL(*fake_client_.get(), SendComplete(_));

  EXPECT_CALL(*fake_client_.get(), DataReceived(_)).Times(1);
  EXPECT_CALL(*this, SinglePacketReceptionHelper(_, SpanEq(request_packet), _));
  socket_->AppendInputData(received_data);

  webrtc::AsyncSocketPacketOptions options;
  // Now we should be able to send any data to |dest_|.
  std::vector<uint8_t> packet;
  CreateRandomPacket(&packet);
  socket_impl_->Send(packet, P2PPacketInfo(dest_.ip_address, options, 0));

  std::string expected_data;
  expected_data.append(IntToSize(packet.size()));
  expected_data.append(packet.begin(), packet.end());

  EXPECT_EQ(expected_data, sent_data_);

  base::RunLoop().RunUntilIdle();
}

// Verify that asynchronous writes are handled correctly.
TEST_F(P2PSocketTcpTest, AsyncWrites) {
  socket_->set_async_write(true);

  EXPECT_CALL(*fake_client_.get(), SendComplete(_)).Times(2);

  webrtc::AsyncSocketPacketOptions options;
  std::vector<uint8_t> packet1;
  CreateStunRequest(&packet1);

  socket_impl_->Send(packet1, P2PPacketInfo(dest_.ip_address, options, 0));

  std::vector<uint8_t> packet2;
  CreateStunResponse(&packet2);
  socket_impl_->Send(packet2, P2PPacketInfo(dest_.ip_address, options, 0));

  base::RunLoop().RunUntilIdle();

  std::string expected_data;
  expected_data.append(IntToSize(packet1.size()));
  expected_data.append(packet1.begin(), packet1.end());
  expected_data.append(IntToSize(packet2.size()));
  expected_data.append(packet2.begin(), packet2.end());

  EXPECT_EQ(expected_data, sent_data_);

  base::RunLoop().RunUntilIdle();
}

TEST_F(P2PSocketTcpTest, PacketIdIsPropagated) {
  socket_->set_async_write(true);

  const int32_t kRtcPacketId = 1234;

  int64_t now = webrtc::TimeMillis();

  EXPECT_CALL(*fake_client_.get(),
              SendComplete(MatchSendPacketMetrics(kRtcPacketId, now)))
      .Times(1);

  webrtc::AsyncSocketPacketOptions options;
  options.packet_id = kRtcPacketId;
  std::vector<uint8_t> packet1;
  CreateStunRequest(&packet1);

  socket_impl_->Send(packet1, P2PPacketInfo(dest_.ip_address, options, 0));

  base::RunLoop().RunUntilIdle();

  std::string expected_data;
  expected_data.append(IntToSize(packet1.size()));
  expected_data.append(packet1.begin(), packet1.end());

  EXPECT_EQ(expected_data, sent_data_);
}

TEST_F(P2PSocketTcpTest, SendDataWithPacketOptions) {
  std::vector<uint8_t> request_packet;
  CreateStunRequest(&request_packet);

  std::string received_data;
  received_data.append(IntToSize(request_packet.size()));
  received_data.append(request_packet.begin(), request_packet.end());

  EXPECT_CALL(*fake_client_.get(), SendComplete(_)).Times(1);
  EXPECT_CALL(*fake_client_.get(), DataReceived(_)).Times(1);
  EXPECT_CALL(*this, SinglePacketReceptionHelper(_, SpanEq(request_packet), _));
  socket_->AppendInputData(received_data);

  webrtc::AsyncSocketPacketOptions options;
  options.packet_time_params.rtp_sendtime_extension_id = 3;
  // Now we should be able to send any data to |dest_|.
  std::vector<uint8_t> packet;
  CreateRandomPacket(&packet);
  // Make it a RTP packet.
  base::span(packet).first<2>().copy_from(
      base::U16ToBigEndian(uint16_t{0x8000}));
  socket_impl_->Send(packet, P2PPacketInfo(dest_.ip_address, options, 0));

  std::string expected_data;
  expected_data.append(IntToSize(packet.size()));
  expected_data.append(packet.begin(), packet.end());

  EXPECT_EQ(expected_data, sent_data_);

  base::RunLoop().RunUntilIdle();
}

// Verify that we ignore an empty frame.
TEST_F(P2PSocketTcpTest, IgnoreEmptyFrame) {
  std::vector<uint8_t> response_packet;
  CreateStunResponse(&response_packet);

  std::string received_data;
  received_data.append(IntToSize(response_packet.size()));
  received_data.append(response_packet.begin(), response_packet.end());
  socket_->AppendInputData(received_data);

  std::vector<uint8_t> empty_packet;
  received_data.resize(0);
  received_data.append(IntToSize(empty_packet.size()));
  received_data.append(empty_packet.begin(), empty_packet.end());
  socket_->AppendInputData(received_data);
  EXPECT_CALL(*fake_client_.get(), DataReceived(_)).Times(0);
  EXPECT_CALL(*this, SinglePacketReceptionHelper(_, _, _)).Times(0);
}

// Verify that we can send STUN message and that they are formatted
// properly.
TEST_F(P2PSocketStunTcpTest, SendStunNoAuth) {
  EXPECT_CALL(*fake_client_.get(), SendComplete(_)).Times(3);

  webrtc::AsyncSocketPacketOptions options;
  std::vector<uint8_t> packet1;
  CreateStunRequest(&packet1);
  socket_impl_->Send(packet1, P2PPacketInfo(dest_.ip_address, options, 0));

  std::vector<uint8_t> packet2;
  CreateStunResponse(&packet2);
  socket_impl_->Send(packet2, P2PPacketInfo(dest_.ip_address, options, 0));

  std::vector<uint8_t> packet3;
  CreateStunError(&packet3);
  socket_impl_->Send(packet3, P2PPacketInfo(dest_.ip_address, options, 0));

  std::string expected_data;
  expected_data.append(packet1.begin(), packet1.end());
  expected_data.append(packet2.begin(), packet2.end());
  expected_data.append(packet3.begin(), packet3.end());

  EXPECT_EQ(expected_data, sent_data_);

  base::RunLoop().RunUntilIdle();
}

// Verify that we can receive STUN messages from the socket, and that
// the messages are parsed properly.
TEST_F(P2PSocketStunTcpTest, ReceiveStun) {
  EXPECT_CALL(*fake_client_.get(), SendComplete(_)).Times(3);

  webrtc::AsyncSocketPacketOptions options;
  std::vector<uint8_t> packet1;
  CreateStunRequest(&packet1);
  socket_impl_->Send(packet1, P2PPacketInfo(dest_.ip_address, options, 0));

  std::vector<uint8_t> packet2;
  CreateStunResponse(&packet2);
  socket_impl_->Send(packet2, P2PPacketInfo(dest_.ip_address, options, 0));

  std::vector<uint8_t> packet3;
  CreateStunError(&packet3);
  socket_impl_->Send(packet3, P2PPacketInfo(dest_.ip_address, options, 0));

  std::string received_data;
  received_data.append(packet1.begin(), packet1.end());
  received_data.append(packet2.begin(), packet2.end());
  received_data.append(packet3.begin(), packet3.end());

  EXPECT_CALL(*fake_client_.get(), DataReceived(_)).Times(3);
  EXPECT_CALL(*this, SinglePacketReceptionHelper(_, SpanEq(packet1), _));
  EXPECT_CALL(*this, SinglePacketReceptionHelper(_, SpanEq(packet2), _));
  EXPECT_CALL(*this, SinglePacketReceptionHelper(_, SpanEq(packet3), _));

  size_t pos = 0;
  auto step_sizes = std::to_array<size_t>({3, 2, 1});
  size_t step = 0;
  while (pos < received_data.size()) {
    size_t step_size = std::min(step_sizes[step], received_data.size() - pos);
    socket_->AppendInputData(
        std::string_view(received_data).substr(pos, step_size));
    pos += step_size;
    if (++step >= std::size(step_sizes))
      step = 0;
  }

  base::RunLoop().RunUntilIdle();
}

// Verify that we can't send data before we've received STUN response
// from the other side.
TEST_F(P2PSocketStunTcpTest, SendDataNoAuth) {
  webrtc::AsyncSocketPacketOptions options;
  std::vector<uint8_t> packet;
  CreateRandomPacket(&packet);

  socket_ = nullptr;  // Since about to give up ownership of `socket_impl_`.
  auto* socket_impl_ptr = socket_impl_.get();
  socket_delegate_.ExpectDestruction(std::move(socket_impl_));
  socket_impl_ptr->Send(packet, P2PPacketInfo(dest_.ip_address, options, 0));

  EXPECT_EQ(0U, sent_data_.size());

  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(fake_client_->connection_error());
}

// Verify that asynchronous writes are handled correctly.
TEST_F(P2PSocketStunTcpTest, AsyncWrites) {
  socket_->set_async_write(true);

  EXPECT_CALL(*fake_client_.get(), SendComplete(_)).Times(2);

  webrtc::AsyncSocketPacketOptions options;
  std::vector<uint8_t> packet1;
  CreateStunRequest(&packet1);
  socket_impl_->Send(packet1, P2PPacketInfo(dest_.ip_address, options, 0));

  std::vector<uint8_t> packet2;
  CreateStunResponse(&packet2);
  socket_impl_->Send(packet2, P2PPacketInfo(dest_.ip_address, options, 0));

  base::RunLoop().RunUntilIdle();

  std::string expected_data;
  expected_data.append(packet1.begin(), packet1.end());
  expected_data.append(packet2.begin(), packet2.end());

  EXPECT_EQ(expected_data, sent_data_);
}

// When pseudo-tls is used (e.g. for P2P_SOCKET_SSLTCP_CLIENT),
// ProxyResolvingClientSocket::Connect() won't be called twice.
// Regression test for crbug.com/840797.
TEST(P2PSocketTcpWithPseudoTlsTest, Basic) {
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);

  mojo::PendingRemote<mojom::P2PSocketClient> socket_client;
  mojo::PendingRemote<mojom::P2PSocket> socket;
  auto socket_receiver = socket.InitWithNewPipeAndPassReceiver();

  FakeSocketClient fake_client2(std::move(socket),
                                socket_client.InitWithNewPipeAndPassReceiver());
  EXPECT_CALL(fake_client2, SocketCreated(_, _)).Times(1);

  net::MockClientSocketFactory mock_socket_factory;
  auto context_builder = net::CreateTestURLRequestContextBuilder();
  context_builder->set_client_socket_factory_for_testing(&mock_socket_factory);
  auto context = context_builder->Build();
  ProxyResolvingClientSocketFactory factory(context.get());

  std::string_view ssl_client_hello =
      webrtc::FakeSSLClientSocket::GetSslClientHello();
  std::string_view ssl_server_hello =
      webrtc::FakeSSLClientSocket::GetSslServerHello();
  net::MockRead reads[] = {
      net::MockRead(net::ASYNC, ssl_server_hello),
      net::MockRead(net::SYNCHRONOUS, net::ERR_IO_PENDING)};
  net::MockWrite writes[] = {
      net::MockWrite(net::SYNCHRONOUS, ssl_client_hello)};
  net::StaticSocketDataProvider data_provider(reads, writes);
  net::IPEndPoint server_addr(net::IPAddress::IPv4Localhost(), 1234);
  data_provider.set_connect_data(
      net::MockConnect(net::SYNCHRONOUS, net::OK, server_addr));
  mock_socket_factory.AddSocketDataProvider(&data_provider);

  FakeP2PSocketDelegate socket_delegate;
  P2PSocketTcp host(&socket_delegate, std::move(socket_client),
                    std::move(socket_receiver), P2P_SOCKET_SSLTCP_CLIENT,
                    TRAFFIC_ANNOTATION_FOR_TESTS, &factory);
  P2PHostAndIPEndPoint dest;
  dest.ip_address = server_addr;
  host.Init(net::IPEndPoint(net::IPAddress::IPv4Localhost(), 0), 0, 0, dest,
            net::NetworkAnonymizationKey());

  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(data_provider.AllReadDataConsumed());
  EXPECT_TRUE(data_provider.AllWriteDataConsumed());
}

// Test the case where P2PHostAndIPEndPoint::hostname is populated. Make sure
// there's a DNS lookup using the right hostname and NetworkAnonymizationKey.
TEST(P2PSocketTcpWithPseudoTlsTest, Hostname) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      net::features::kPartitionConnectionsByNetworkIsolationKey);

  const char kHostname[] = "foo.test";
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);

  mojo::PendingRemote<mojom::P2PSocketClient> socket_client;
  mojo::PendingRemote<mojom::P2PSocket> socket;
  auto socket_receiver = socket.InitWithNewPipeAndPassReceiver();

  FakeSocketClient fake_client2(std::move(socket),
                                socket_client.InitWithNewPipeAndPassReceiver());
  EXPECT_CALL(fake_client2, SocketCreated(_, _)).Times(1);

  net::MockClientSocketFactory mock_socket_factory;
  auto context_builder = net::CreateTestURLRequestContextBuilder();
  context_builder->set_client_socket_factory_for_testing(&mock_socket_factory);
  auto host_resolver = std::make_unique<net::MockCachingHostResolver>();
  host_resolver->rules()->AddRule(kHostname, "1.2.3.4");
  context_builder->set_host_resolver(std::move(host_resolver));
  auto context = context_builder->Build();
  ProxyResolvingClientSocketFactory factory(context.get());

  std::string_view ssl_client_hello =
      webrtc::FakeSSLClientSocket::GetSslClientHello();
  std::string_view ssl_server_hello =
      webrtc::FakeSSLClientSocket::GetSslServerHello();
  net::MockRead reads[] = {
      net::MockRead(net::ASYNC, ssl_server_hello),
      net::MockRead(net::SYNCHRONOUS, net::ERR_IO_PENDING)};
  net::MockWrite writes[] = {
      net::MockWrite(net::SYNCHRONOUS, ssl_client_hello)};
  net::StaticSocketDataProvider data_provider(reads, writes);
  net::IPEndPoint server_addr(net::IPAddress::IPv4Localhost(), 1234);
  data_provider.set_connect_data(
      net::MockConnect(net::SYNCHRONOUS, net::OK, server_addr));
  mock_socket_factory.AddSocketDataProvider(&data_provider);

  FakeP2PSocketDelegate socket_delegate;
  P2PSocketTcp host(&socket_delegate, std::move(socket_client),
                    std::move(socket_receiver), P2P_SOCKET_SSLTCP_CLIENT,
                    TRAFFIC_ANNOTATION_FOR_TESTS, &factory);
  P2PHostAndIPEndPoint dest;
  dest.ip_address = server_addr;
  dest.hostname = kHostname;
  net::NetworkAnonymizationKey network_anonymization_key =
      net::NetworkAnonymizationKey::CreateTransient();
  host.Init(net::IPEndPoint(net::IPAddress::IPv4Localhost(), 0), 0, 0, dest,
            network_anonymization_key);

  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(data_provider.AllReadDataConsumed());
  EXPECT_TRUE(data_provider.AllWriteDataConsumed());

  // Check that the URL in kHostname is in the HostCache, with
  // |network_anonymization_key|.
  const net::HostPortPair kHostPortPair = net::HostPortPair(kHostname, 0);
  net::HostResolver::ResolveHostParameters params;
  params.source = net::HostResolverSource::LOCAL_ONLY;
  std::unique_ptr<net::HostResolver::ResolveHostRequest> request1 =
      context->host_resolver()->CreateRequest(
          kHostPortPair, network_anonymization_key,
          net::handles::kInvalidNetworkHandle, net::NetLogWithSource(), params);
  net::TestCompletionCallback callback1;
  int result = request1->Start(callback1.callback());
  EXPECT_EQ(net::OK, callback1.GetResult(result));

  // Check that the hostname is not in the DNS cache for other possible NIKs.
  const url::Origin kDestinationOrigin =
      url::Origin::Create(GURL(base::StringPrintf("https://%s", kHostname)));
  const net::NetworkAnonymizationKey kOtherNaks[] = {
      net::NetworkAnonymizationKey(),
      net::NetworkAnonymizationKey::CreateSameSite(
          net::SchemefulSite(kDestinationOrigin)),
  };
  for (const auto& other_nak : kOtherNaks) {
    std::unique_ptr<net::HostResolver::ResolveHostRequest> request2 =
        context->host_resolver()->CreateRequest(
            kHostPortPair, other_nak, net::handles::kInvalidNetworkHandle,
            net::NetLogWithSource(), params);
    net::TestCompletionCallback callback2;
    result = request2->Start(callback2.callback());
    EXPECT_EQ(net::ERR_NAME_NOT_RESOLVED, callback2.GetResult(result));
  }
}

class P2PSocketTcpWithTlsTest
    : public testing::TestWithParam<std::tuple<net::IoMode, P2PSocketType>> {};

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    P2PSocketTcpWithTlsTest,
    ::testing::Combine(::testing::Values(net::SYNCHRONOUS, net::ASYNC),
                       ::testing::Values(P2P_SOCKET_TLS_CLIENT,
                                         P2P_SOCKET_STUN_TLS_CLIENT)));

// Tests that if a socket type satisfies IsTlsClientSocket(), TLS connection is
// established.
TEST_P(P2PSocketTcpWithTlsTest, Basic) {
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);

  mojo::PendingRemote<mojom::P2PSocketClient> socket_client;
  mojo::PendingRemote<mojom::P2PSocket> socket;
  auto socket_receiver = socket.InitWithNewPipeAndPassReceiver();

  FakeSocketClient fake_client2(std::move(socket),
                                socket_client.InitWithNewPipeAndPassReceiver());
  EXPECT_CALL(fake_client2, SocketCreated(_, _)).Times(1);

  net::MockClientSocketFactory mock_socket_factory;
  auto context_builder = net::CreateTestURLRequestContextBuilder();
  context_builder->set_client_socket_factory_for_testing(&mock_socket_factory);
  auto context = context_builder->Build();
  ProxyResolvingClientSocketFactory factory(context.get());
  const net::IoMode io_mode = std::get<0>(GetParam());
  const P2PSocketType socket_type = std::get<1>(GetParam());
  // OnOpen() calls DoRead(), so populate the mock socket with a pending read.
  net::MockRead reads[] = {
      net::MockRead(net::SYNCHRONOUS, net::ERR_IO_PENDING)};
  net::StaticSocketDataProvider data_provider(
      reads, base::span<const net::MockWrite>());
  net::IPEndPoint server_addr(net::IPAddress::IPv4Localhost(), 1234);
  data_provider.set_connect_data(
      net::MockConnect(io_mode, net::OK, server_addr));
  net::SSLSocketDataProvider ssl_socket_provider(io_mode, net::OK);
  mock_socket_factory.AddSocketDataProvider(&data_provider);
  mock_socket_factory.AddSSLSocketDataProvider(&ssl_socket_provider);

  FakeP2PSocketDelegate socket_delegate;
  std::unique_ptr<P2PSocketTcpBase> host;
  if (socket_type == P2P_SOCKET_STUN_TLS_CLIENT) {
    host = std::make_unique<P2PSocketStunTcp>(
        &socket_delegate, std::move(socket_client), std::move(socket_receiver),
        socket_type, TRAFFIC_ANNOTATION_FOR_TESTS, &factory);
  } else {
    host = std::make_unique<P2PSocketTcp>(
        &socket_delegate, std::move(socket_client), std::move(socket_receiver),
        socket_type, TRAFFIC_ANNOTATION_FOR_TESTS, &factory);
  }
  P2PHostAndIPEndPoint dest;
  dest.ip_address = server_addr;
  host->Init(net::IPEndPoint(net::IPAddress::IPv4Localhost(), 0), 0, 0, dest,
             net::NetworkAnonymizationKey());

  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(data_provider.AllReadDataConsumed());
  EXPECT_TRUE(data_provider.AllWriteDataConsumed());
  EXPECT_TRUE(ssl_socket_provider.ConnectDataConsumed());
}

// Verify that we can send packets using SendBatch
TEST_F(P2PSocketTcpTest, SendAfterStunRequestWithSendBatch) {
  // Receive packet from |dest_|.
  std::vector<uint8_t> request_packet;
  CreateStunRequest(&request_packet);

  std::string received_data;
  received_data.append(IntToSize(request_packet.size()));
  received_data.append(request_packet.begin(), request_packet.end());

  EXPECT_CALL(*fake_client_.get(), SendComplete(_)).Times(2);

  EXPECT_CALL(*fake_client_.get(), DataReceived(_)).Times(1);
  EXPECT_CALL(*this, SinglePacketReceptionHelper(_, SpanEq(request_packet), _));
  socket_->AppendInputData(received_data);

  webrtc::AsyncSocketPacketOptions options;
  // Now we should be able to send any data to |dest_|.
  std::vector<mojom::P2PSendPacketPtr> packet_batch;
  std::vector<uint8_t> packet;
  // CreateRandomPacket(&packet);
  packet = {0x01, 0x02, 0x03};
  std::string expected_data;
  expected_data.append(IntToSize(packet.size()));
  expected_data.append(packet.begin(), packet.end());
  packet_batch.emplace_back(mojom::P2PSendPacket::New(
      packet, P2PPacketInfo(dest_.ip_address, options, 0)));
  std::vector<uint8_t> packet2;
  // CreateRandomPacket(&packet2);
  packet2 = {0x04, 0x05, 0x06};
  expected_data.append(IntToSize(packet2.size()));
  expected_data.append(packet2.begin(), packet2.end());
  packet_batch.emplace_back(mojom::P2PSendPacket::New(
      packet2, P2PPacketInfo(dest_.ip_address, options, 0)));
  socket_impl_->SendBatch(std::move(packet_batch));

  EXPECT_EQ(expected_data, sent_data_);

  base::RunLoop().RunUntilIdle();
}

TEST_F(P2PSocketTcpTest, SendBatchWithBrokenFirstPacket) {
  // Receive packet from |dest_|.
  std::vector<uint8_t> request_packet;
  CreateStunRequest(&request_packet);

  std::string received_data;
  received_data.append(IntToSize(request_packet.size()));
  received_data.append(request_packet.begin(), request_packet.end());
  EXPECT_CALL(*fake_client_.get(), DataReceived(_)).Times(1);
  EXPECT_CALL(*this, SinglePacketReceptionHelper(_, SpanEq(request_packet), _));

  socket_->AppendInputData(received_data);

  webrtc::AsyncSocketPacketOptions options;
  std::vector<mojom::P2PSendPacketPtr> packet_batch;
  std::vector<uint8_t> packet;
  CreateRandomPacket(&packet);
  packet_batch.emplace_back(mojom::P2PSendPacket::New(
      packet, P2PPacketInfo(dest_.ip_address, options, 0)));
  std::vector<uint8_t> packet2;
  CreateRandomPacket(&packet2);
  packet_batch.emplace_back(mojom::P2PSendPacket::New(
      packet2, P2PPacketInfo(dest_.ip_address, options, 0)));
  socket_->set_error_on_next_write(net::ERR_FAILED);
  // We now expect the first packet to cause the connection to be destroyed,
  // and the second packet to never be processed.
  auto socket_impl_ptr = socket_impl_.get();
  socket_delegate_.ExpectDestruction(std::move(socket_impl_));
  // The socket will be destroyed, so clear our raw_ptr to it to avoid
  // a dangling pointer warning.
  socket_ = nullptr;
  socket_impl_ptr->SendBatch(std::move(packet_batch));
  // process any queued callbacks.
  base::RunLoop().RunUntilIdle();
}

TEST_F(P2PSocketTcpTest, InitRejectsRestrictedPort) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kEnforceP2PSocketPortRestrictions);
  mojo::PendingRemote<mojom::P2PSocketClient> socket_client;
  mojo::PendingRemote<mojom::P2PSocket> socket;
  mojo::PendingReceiver<mojom::P2PSocket> socket_receiver =
      socket.InitWithNewPipeAndPassReceiver();

  FakeSocketClient fake_client(std::move(socket),
                               socket_client.InitWithNewPipeAndPassReceiver());

  net::MockClientSocketFactory mock_socket_factory;
  std::unique_ptr<net::URLRequestContextBuilder> context_builder =
      net::CreateTestURLRequestContextBuilder();
  context_builder->set_client_socket_factory_for_testing(&mock_socket_factory);
  std::unique_ptr<net::URLRequestContext> context = context_builder->Build();
  ProxyResolvingClientSocketFactory factory(context.get());

  FakeP2PSocketDelegate socket_delegate;
  auto host = std::make_unique<P2PSocketTcp>(
      &socket_delegate, std::move(socket_client), std::move(socket_receiver),
      P2P_SOCKET_TCP_CLIENT, TRAFFIC_ANNOTATION_FOR_TESTS, &factory);

  P2PSocketTcp* host_ptr = host.get();
  socket_delegate.ExpectDestruction(std::move(host));

  P2PHostAndIPEndPoint dest;
  dest.ip_address = ParseAddress(kTestIpAddress1, 25);
  host_ptr->Init(net::IPEndPoint(net::IPAddress::IPv4Localhost(), 0), 0, 0,
                 dest, net::NetworkAnonymizationKey());

  base::RunLoop().RunUntilIdle();
}

namespace {

constexpr uint16_t kStunPort = 3478;

constexpr uint16_t kRestrictedLocalhostPort = 5000;

// `ip_address` is the IP address that `hostname` resolves to.
P2PHostAndIPEndPoint MakeRemoteAddress(std::string_view hostname,
                                       std::string_view ip_address,
                                       uint16_t port) {
  return P2PHostAndIPEndPoint(std::string(hostname),
                              ParseAddress(std::string(ip_address), port));
}

P2PHostAndIPEndPoint MakeRemoteAddress(std::string_view hostname,
                                       uint16_t port) {
  return MakeRemoteAddress(hostname, kTestIpAddress1, port);
}

// Returns the `test_name` of a parameterized test case as its test name.
template <typename TestCase>
std::string TestCaseName(const testing::TestParamInfo<TestCase>& info) {
  return std::string(info.param.test_name);
}

// Initializes a P2P TCP client socket for `dest` and expects it to be rejected
// without attempting to connect.
void InitAndExpectRejection(const P2PHostAndIPEndPoint& dest) {
  mojo::PendingRemote<mojom::P2PSocketClient> socket_client;
  mojo::PendingRemote<mojom::P2PSocket> socket;
  mojo::PendingReceiver<mojom::P2PSocket> socket_receiver =
      socket.InitWithNewPipeAndPassReceiver();
  FakeSocketClient fake_client(std::move(socket),
                               socket_client.InitWithNewPipeAndPassReceiver());
  EXPECT_CALL(fake_client, SocketCreated(_, _)).Times(0);

  net::MockClientSocketFactory mock_socket_factory;
  // Lets the connection succeed, should one be attempted.
  net::StaticSocketDataProvider data_provider;
  data_provider.set_connect_data(net::MockConnect(net::SYNCHRONOUS, net::OK));
  mock_socket_factory.AddSocketDataProvider(&data_provider);
  std::unique_ptr<net::URLRequestContextBuilder> context_builder =
      net::CreateTestURLRequestContextBuilder();
  context_builder->set_client_socket_factory_for_testing(&mock_socket_factory);
  std::unique_ptr<net::URLRequestContext> context = context_builder->Build();
  ProxyResolvingClientSocketFactory factory(context.get());

  FakeP2PSocketDelegate socket_delegate;
  auto host = std::make_unique<P2PSocketTcp>(
      &socket_delegate, std::move(socket_client), std::move(socket_receiver),
      P2P_SOCKET_TCP_CLIENT, TRAFFIC_ANNOTATION_FOR_TESTS, &factory);
  P2PSocketTcp* host_ptr = host.get();
  socket_delegate.ExpectDestruction(std::move(host));

  host_ptr->Init(net::IPEndPoint(net::IPAddress::IPv4Localhost(), 0), 0, 0,
                 dest, net::NetworkAnonymizationKey());

  EXPECT_TRUE(
      base::test::RunUntil([&] { return fake_client.connection_error(); }));
  EXPECT_EQ(mock_socket_factory.mock_data().next_index(), 0u);
}

// Initializes a P2P TCP client socket for `dest` and expects it to connect to
// `expected_endpoint`. "foo.test" resolves to `kTestIpAddress1`.
void InitAndExpectConnection(const P2PHostAndIPEndPoint& dest,
                             const net::IPEndPoint& expected_endpoint) {
  mojo::PendingRemote<mojom::P2PSocketClient> socket_client;
  mojo::PendingRemote<mojom::P2PSocket> socket;
  mojo::PendingReceiver<mojom::P2PSocket> socket_receiver =
      socket.InitWithNewPipeAndPassReceiver();
  FakeSocketClient fake_client(std::move(socket),
                               socket_client.InitWithNewPipeAndPassReceiver());
  base::RunLoop run_loop;
  EXPECT_CALL(fake_client, SocketCreated(_, _))
      .WillOnce(base::test::RunOnceClosure(run_loop.QuitClosure()));

  net::MockClientSocketFactory mock_socket_factory;
  net::MockRead reads[] = {
      net::MockRead(net::SYNCHRONOUS, net::ERR_IO_PENDING)};
  net::StaticSocketDataProvider data_provider(
      reads, base::span<const net::MockWrite>());
  data_provider.set_connect_data(
      net::MockConnect(net::SYNCHRONOUS, net::OK, expected_endpoint));
  data_provider.set_expected_addresses(net::AddressList(expected_endpoint));
  mock_socket_factory.AddSocketDataProvider(&data_provider);
  std::unique_ptr<net::URLRequestContextBuilder> context_builder =
      net::CreateTestURLRequestContextBuilder();
  context_builder->set_client_socket_factory_for_testing(&mock_socket_factory);
  auto host_resolver = std::make_unique<net::MockHostResolver>();
  host_resolver->rules()->AddRule("foo.test", kTestIpAddress1);
  context_builder->set_host_resolver(std::move(host_resolver));
  std::unique_ptr<net::URLRequestContext> context = context_builder->Build();
  ProxyResolvingClientSocketFactory factory(context.get());

  FakeP2PSocketDelegate socket_delegate;
  P2PSocketTcp host(&socket_delegate, std::move(socket_client),
                    std::move(socket_receiver), P2P_SOCKET_TCP_CLIENT,
                    TRAFFIC_ANNOTATION_FOR_TESTS, &factory);
  host.Init(net::IPEndPoint(net::IPAddress::IPv4Localhost(), 0), 0, 0, dest,
            net::NetworkAnonymizationKey());

  run_loop.Run();
  EXPECT_EQ(mock_socket_factory.mock_data().next_index(), 1u);
}

}  // namespace

TEST(P2PSocketTcpBaseTest,
     GetAllowedDestinationReturnsIpAddressWithoutHostname) {
  EXPECT_EQ(P2PSocketTcpBase::GetAllowedDestination(
                MakeRemoteAddress("", kTestIpAddress1, kStunPort)),
            net::HostPortPair(kTestIpAddress1, kStunPort));
}

TEST(P2PSocketTcpBaseTest,
     GetAllowedDestinationRejectsEmptyIpAddressWithoutHostname) {
  EXPECT_EQ(P2PSocketTcpBase::GetAllowedDestination(P2PHostAndIPEndPoint(
                "", net::IPEndPoint(net::IPAddress(), kStunPort))),
            std::nullopt);
}

struct ValidHostnameTestCase {
  std::string_view test_name;
  std::string_view hostname;
  // The IP address that the renderer resolved `hostname` to.
  std::string_view ip_address;
  std::string_view expected_host;
};

const ValidHostnameTestCase kValidHostnameTestCases[] = {
    {"Hostname", "foo.test", kTestIpAddress1, "foo.test"},
    {"MixedCaseHostname", "FOO.Test", kTestIpAddress1, "foo.test"},
    {"HostnameWithUnderscore", "turn_1.foo.test", kTestIpAddress1,
     "turn_1.foo.test"},
    {"Ipv4", "1.2.3.4", "1.2.3.4", "1.2.3.4"},
    {"HexIpv4ResolvedToSameAddress", "0x7f000001", "127.0.0.1", "127.0.0.1"},
    // WebRTC passes IPv6 literals without brackets.
    {"Ipv6", "2001:db8::1", "2001:db8::1", "2001:db8::1"},
    {"MixedCaseIpv6", "2001:DB8::1", "2001:db8::1", "2001:db8::1"},
    {"Ipv4MappedIpv6", "::ffff:192.0.2.128", "::ffff:192.0.2.128",
     "::ffff:c000:280"},
};

class P2PSocketTcpBaseValidHostnameTest
    : public testing::TestWithParam<ValidHostnameTestCase> {};

INSTANTIATE_TEST_SUITE_P(/* no prefix */,
                         P2PSocketTcpBaseValidHostnameTest,
                         testing::ValuesIn(kValidHostnameTestCases),
                         TestCaseName<ValidHostnameTestCase>);

TEST_P(P2PSocketTcpBaseValidHostnameTest,
       GetAllowedDestinationReturnsCanonicalHost) {
  EXPECT_EQ(P2PSocketTcpBase::GetAllowedDestination(MakeRemoteAddress(
                GetParam().hostname, GetParam().ip_address, kStunPort)),
            net::HostPortPair(GetParam().expected_host, kStunPort));
}

struct InvalidHostnameTestCase {
  std::string_view test_name;
  std::string_view hostname;
};

constexpr InvalidHostnameTestCase kInvalidHostnameTestCases[] = {
    {"BracketAndUserInfoInjection", "::1]@127.0.0.1:6667#"},
    {"HostnameWithPort", "foo.test:25"},
    {"Ipv4WithPort", "1.2.3.4:80"},
    {"Path", "foo.test/path"},
    {"Query", "foo.test?query"},
    {"Fragment", "foo.test#ref"},
    {"UserInfo", "user@foo.test"},
    {"BackslashPath", "foo.test\\path"},
    {"Space", "foo test"},
    {"PercentEncodedPort", "foo.test%3A25"},
    {"PercentEncodedUserInfo", "foo.test%40127.0.0.1"},
    {"PercentEncodedBracketedIpv6", "%5b%3a%3a1%5d"},
    {"PercentEncodedIpv4", "%31%32%37%2e%30%2e%30%2e%31"},
    {"PercentEncodedLocalhost", "%6c%6f%63%61%6c%68%6f%73%74"},
    {"HexIpv4", "0x7f000001"},
    {"ShortIpv4", "127.1"},
    {"OctalIpv4", "0177.0.0.1"},
    {"DecimalIpv4", "2130706433"},
    {"Ipv4WithTrailingDot", "127.0.0.1."},
    {"OctalIpv4InIpv6", "::ffff:0177.0.0.1"},
    {"HexIpv4InIpv6", "::ffff:0x7f.0.0.1"},
    {"FullwidthIpv6", "::\uff11"},
    {"FullwidthLocalhost",
     "\uff4c\uff4f\uff43\uff41\uff4c\uff48\uff4f\uff53\uff54"},
    {"FullwidthPercentEncodedIpv6", "\uff055b\uff053a\uff053a1\uff055d"},
    {"SmallPercentEncodedIpv4", "\ufe6a31\ufe6a32\ufe6a37.0.0.1"},
    {"IdeographicFullStopsInIpv4InIpv6", "::ffff:0177\u30020\u30020\u30021"},
    {"SoftHyphenInLocalhost", "lo\u00adcalhost"},
    {"BracketedIpv6", "[2001:db8::1]"},
    {"EmbeddedNul", std::string_view("foo\0test", 8)},
};

class P2PSocketTcpBaseInvalidHostnameTest
    : public testing::TestWithParam<InvalidHostnameTestCase> {};

INSTANTIATE_TEST_SUITE_P(/* no prefix */,
                         P2PSocketTcpBaseInvalidHostnameTest,
                         testing::ValuesIn(kInvalidHostnameTestCases),
                         TestCaseName<InvalidHostnameTestCase>);

TEST_P(P2PSocketTcpBaseInvalidHostnameTest,
       GetAllowedDestinationRejectsHostname) {
  // Without an IP address, as when the renderer failed to resolve the hostname.
  EXPECT_EQ(P2PSocketTcpBase::GetAllowedDestination(P2PHostAndIPEndPoint(
                std::string(GetParam().hostname),
                net::IPEndPoint(net::IPAddress(), kStunPort))),
            std::nullopt);
}

// IP literal hostnames must name the address that the renderer resolved them
// to.
TEST(P2PSocketTcpBaseTest,
     GetAllowedDestinationRejectsIpLiteralWithDifferentIpAddress) {
  EXPECT_EQ(P2PSocketTcpBase::GetAllowedDestination(
                MakeRemoteAddress("1.2.3.4", kTestIpAddress1, kStunPort)),
            std::nullopt);
}

// The renderer may parse a leading zero as decimal instead of octal.
TEST(P2PSocketTcpBaseTest,
     GetAllowedDestinationRejectsOctalIpv4ResolvedAsDecimal) {
  EXPECT_EQ(P2PSocketTcpBase::GetAllowedDestination(
                MakeRemoteAddress("0177.0.0.1", "177.0.0.1", kStunPort)),
            std::nullopt);
}

TEST(P2PSocketTcpBaseTest,
     GetAllowedDestinationRejectsOctalIpv4InIpv6ResolvedAsDecimal) {
  EXPECT_EQ(P2PSocketTcpBase::GetAllowedDestination(MakeRemoteAddress(
                "::ffff:0177.0.0.1", "::ffff:177.0.0.1", kStunPort)),
            std::nullopt);
}

TEST(P2PSocketTcpBaseTest,
     GetAllowedDestinationRejectsPortRestrictedForAllHosts) {
  EXPECT_EQ(P2PSocketTcpBase::GetAllowedDestination(
                MakeRemoteAddress("foo.test", 25)),
            std::nullopt);
}

TEST(P2PSocketTcpBaseTest, GetAllowedDestinationRejectsPortZero) {
  EXPECT_EQ(
      P2PSocketTcpBase::GetAllowedDestination(MakeRemoteAddress("foo.test", 0)),
      std::nullopt);
}

// Restricts `kRestrictedLocalhostPort` on localhost during each test.
class P2PSocketTcpBaseLocalhostPortTest : public testing::Test {
 private:
  ScopedRestrictedLocalhostPort restricted_port_{kRestrictedLocalhostPort};
};

TEST_F(P2PSocketTcpBaseLocalhostPortTest,
       GetAllowedDestinationRejectsIpv4LoopbackLiteral) {
  EXPECT_EQ(P2PSocketTcpBase::GetAllowedDestination(MakeRemoteAddress(
                "127.0.0.1", "127.0.0.1", kRestrictedLocalhostPort)),
            std::nullopt);
}

TEST_F(P2PSocketTcpBaseLocalhostPortTest,
       GetAllowedDestinationRejectsIpv6LoopbackLiteral) {
  EXPECT_EQ(P2PSocketTcpBase::GetAllowedDestination(
                MakeRemoteAddress("::1", "::1", kRestrictedLocalhostPort)),
            std::nullopt);
}

TEST_F(P2PSocketTcpBaseLocalhostPortTest,
       GetAllowedDestinationRejectsLocalhostName) {
  EXPECT_EQ(P2PSocketTcpBase::GetAllowedDestination(
                MakeRemoteAddress("localhost", kRestrictedLocalhostPort)),
            std::nullopt);
}

TEST_F(P2PSocketTcpBaseLocalhostPortTest,
       GetAllowedDestinationRejectsLoopbackIpAddressWithoutHostname) {
  EXPECT_EQ(P2PSocketTcpBase::GetAllowedDestination(P2PHostAndIPEndPoint(
                "", net::IPEndPoint(net::IPAddress::IPv4Localhost(),
                                    kRestrictedLocalhostPort))),
            std::nullopt);
}

TEST_F(P2PSocketTcpBaseLocalhostPortTest,
       GetAllowedDestinationAllowsNonLocalhostName) {
  EXPECT_EQ(P2PSocketTcpBase::GetAllowedDestination(
                MakeRemoteAddress("foo.test", kRestrictedLocalhostPort)),
            net::HostPortPair("foo.test", kRestrictedLocalhostPort));
}

// The IP address is not checked if the hostname is not an IP literal, as it is
// not used.
TEST_F(P2PSocketTcpBaseLocalhostPortTest,
       GetAllowedDestinationIgnoresIpAddressWithHostname) {
  EXPECT_EQ(P2PSocketTcpBase::GetAllowedDestination(P2PHostAndIPEndPoint(
                "foo.test", net::IPEndPoint(net::IPAddress::IPv4Localhost(),
                                            kRestrictedLocalhostPort))),
            net::HostPortPair("foo.test", kRestrictedLocalhostPort));
}

TEST_F(P2PSocketTcpBaseLocalhostPortTest,
       GetAllowedDestinationAllowsUnrestrictedLoopbackPort) {
  EXPECT_EQ(P2PSocketTcpBase::GetAllowedDestination(
                MakeRemoteAddress("127.0.0.1", "127.0.0.1", kStunPort)),
            net::HostPortPair("127.0.0.1", kStunPort));
}

TEST_F(P2PSocketTcpBaseLocalhostPortTest,
       GetAllowedDestinationAllowsUnrestrictedLocalhostPort) {
  EXPECT_EQ(P2PSocketTcpBase::GetAllowedDestination(
                MakeRemoteAddress("localhost", kStunPort)),
            net::HostPortPair("localhost", kStunPort));
}

// Regression test for crbug.com/574301146: the hostname must not be able to
// make the socket connect to an endpoint other than the validated one.
TEST(P2PSocketTcpBaseTest, InitRejectsInvalidHostname) {
  base::test::TaskEnvironment task_environment;
  base::test::ScopedFeatureList feature_list(kEnforceP2PSocketPortRestrictions);
  constexpr std::string_view kInvalidHostnames[] = {
      "::1]@127.0.0.1:6667#", "foo.test:25",
      "foo.test/path",        "foo.test?query",
      "foo.test#ref",         "user@foo.test",
      "foo.test%3A25",        "foo.test%40127.0.0.1",
      "[2001:db8::1]",        std::string_view("foo\0test", 8),
  };
  for (std::string_view hostname : kInvalidHostnames) {
    SCOPED_TRACE(hostname);
    // The IP address and port pass the port restrictions.
    InitAndExpectRejection(
        MakeRemoteAddress(hostname, kTestIpAddress1, kStunPort));
  }
}

// Localhost port restrictions apply to the hostname, which is connected to.
TEST(P2PSocketTcpBaseTest, InitRejectsRestrictedLocalhostPortInHostname) {
  base::test::TaskEnvironment task_environment;
  base::test::ScopedFeatureList feature_list(kEnforceP2PSocketPortRestrictions);
  ScopedRestrictedLocalhostPort restricted_port(kRestrictedLocalhostPort);
  InitAndExpectRejection(MakeRemoteAddress("localhost", kTestIpAddress1,
                                           kRestrictedLocalhostPort));
}

TEST(P2PSocketTcpBaseTest, InitConnectsToHostname) {
  base::test::TaskEnvironment task_environment;
  base::test::ScopedFeatureList feature_list(kEnforceP2PSocketPortRestrictions);
  InitAndExpectConnection(
      MakeRemoteAddress("foo.test", kTestIpAddress2, kStunPort),
      ParseAddress(kTestIpAddress1, kStunPort));
}

TEST(P2PSocketTcpBaseTest, InitConnectsToIpv6LiteralHostname) {
  base::test::TaskEnvironment task_environment;
  base::test::ScopedFeatureList feature_list(kEnforceP2PSocketPortRestrictions);
  InitAndExpectConnection(
      MakeRemoteAddress("2001:db8::1", "2001:db8::1", kStunPort),
      ParseAddress("2001:db8::1", kStunPort));
}

TEST(P2PSocketTcpBaseTest, InitConnectsToIpv4LiteralHostname) {
  base::test::TaskEnvironment task_environment;
  base::test::ScopedFeatureList feature_list(kEnforceP2PSocketPortRestrictions);
  InitAndExpectConnection(MakeRemoteAddress("1.2.3.4", "1.2.3.4", kStunPort),
                          ParseAddress("1.2.3.4", kStunPort));
}

// Without a hostname, the IP address is what is connected to, so it must not
// be empty.
TEST(P2PSocketTcpBaseTest, InitRejectsEmptyAddressWithoutHostname) {
  base::test::TaskEnvironment task_environment;
  base::test::ScopedFeatureList feature_list(kEnforceP2PSocketPortRestrictions);
  InitAndExpectRejection(
      P2PHostAndIPEndPoint("", net::IPEndPoint(net::IPAddress(), kStunPort)));
}

// A valid hostname does not exempt the socket from the port restrictions on
// the port of `ip_address`, which is also the port connected to.
TEST(P2PSocketTcpBaseTest, InitRejectsRestrictedPortWithHostname) {
  base::test::TaskEnvironment task_environment;
  base::test::ScopedFeatureList feature_list(kEnforceP2PSocketPortRestrictions);
  InitAndExpectRejection(MakeRemoteAddress("foo.test", kTestIpAddress1, 25));
}

// Without the feature, the hostname is connected to without checks.
TEST(P2PSocketTcpBaseTest, InitConnectsToHostnameWithoutPortRestrictions) {
  base::test::TaskEnvironment task_environment;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kEnforceP2PSocketPortRestrictions);
  ScopedRestrictedLocalhostPort restricted_port(kRestrictedLocalhostPort);
  InitAndExpectConnection(
      MakeRemoteAddress("127.0.0.1", kTestIpAddress2, kRestrictedLocalhostPort),
      ParseAddress("127.0.0.1", kRestrictedLocalhostPort));
}

// Without the feature, the IP address is connected to without checks.
TEST(P2PSocketTcpBaseTest, InitConnectsToIpAddressWithoutPortRestrictions) {
  base::test::TaskEnvironment task_environment;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kEnforceP2PSocketPortRestrictions);
  ScopedRestrictedLocalhostPort restricted_port(kRestrictedLocalhostPort);
  InitAndExpectConnection(
      MakeRemoteAddress("", "127.0.0.1", kRestrictedLocalhostPort),
      ParseAddress("127.0.0.1", kRestrictedLocalhostPort));
}

TEST_F(P2PSocketTcpTest, SendPacketAllowsLinkLocalIpv6WithScopeId) {
  net::IPAddress link_local_ip;
  ASSERT_TRUE(link_local_ip.AssignFromIPLiteral("fe80::1"));
  net::IPEndPoint peer_with_scope(link_local_ip, kTestPort1, /*scope_id=*/7);

  // Simulate a connect by hostname whose OS peer address has a link-local
  // scope ID, and send to the remote address that the client is given.
  net::IPEndPoint client_remote_address;
  base::RunLoop created_loop;
  EXPECT_CALL(*fake_client_, SocketCreated)
      .WillOnce(DoAll(SaveArg<1>(&client_remote_address),
                      base::test::RunOnceClosure(created_loop.QuitClosure())));
  ReconnectWithPeerAddress(peer_with_scope);
  created_loop.Run();

  ASSERT_EQ(client_remote_address.address(), link_local_ip);

  std::vector<uint8_t> request_packet;
  CreateStunRequest(&request_packet);

  bool send_completed = false;
  EXPECT_CALL(*fake_client_, SendComplete)
      .WillOnce(Assign(&send_completed, true));
  socket_impl_->Send(request_packet,
                     P2PPacketInfo(client_remote_address,
                                   webrtc::AsyncSocketPacketOptions(), 0));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return send_completed || fake_client_->connection_error(); }));

  EXPECT_TRUE(send_completed);
  EXPECT_FALSE(fake_client_->connection_error());
}

}  // namespace network
