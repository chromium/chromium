// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/openscreen_platform/udp_socket.h"

#include <stdint.h>

#include <array>
#include <memory>
#include <optional>
#include <utility>

#include "base/containers/span.h"
#include "base/run_loop.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/ip_address.h"
#include "net/base/ip_endpoint.h"
#include "net/base/net_errors.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/mojom/udp_socket.mojom.h"
#include "services/network/test/test_udp_socket.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/openscreen/src/platform/base/error.h"
#include "third_party/openscreen/src/platform/base/ip_address.h"
#include "third_party/openscreen/src/platform/base/udp_packet.h"

using ::testing::_;
using ::testing::Mock;
using ::testing::StrictMock;

namespace openscreen_platform {

namespace {

using DscpMode = openscreen::UdpSocket::DscpMode;

class MockUdpSocketClient : public openscreen::UdpSocket::Client {
 public:
  MOCK_METHOD(void, OnBound, (openscreen::UdpSocket*), (override));
  MOCK_METHOD(void,
              OnError,
              (openscreen::UdpSocket*, const openscreen::Error&),
              (override));
  MOCK_METHOD(void,
              OnSendError,
              (openscreen::UdpSocket*, const openscreen::Error&),
              (override));
  MOCK_METHOD(void,
              OnRead,
              (openscreen::UdpSocket*,
               openscreen::ErrorOr<openscreen::UdpPacket>),
              (override));
};

class FakeMojoUdpSocket : public network::TestUDPSocket {
 public:
  void BindReceiver(mojo::PendingReceiver<network::mojom::UDPSocket> receiver) {
    receiver_.Bind(std::move(receiver));
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  MOCK_METHOD(void,
              Bind,
              (const net::IPEndPoint& local_addr,
               network::mojom::UDPSocketOptionsPtr options,
               BindCallback callback),
              (override));
  MOCK_METHOD(void,
              ReceiveMore,
              (uint32_t num_additional_datagrams),
              (override));
  MOCK_METHOD(
      void,
      SendTo,
      (const net::IPEndPoint& dest_addr,
       base::span<const uint8_t> data,
       const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
       SendToCallback callback),
      (override));
  MOCK_METHOD(void,
              SetDiffServCodePoint,
              (uint8_t dscp, SetDiffServCodePointCallback callback),
              (override));

 private:
  mojo::Receiver<network::mojom::UDPSocket> receiver_{this};
};

}  // namespace

class UdpSocketTest : public ::testing::Test {
 public:
  void SetUp() override {
    mojo::Remote<network::mojom::UDPSocket> socket_remote;
    fake_mojo_socket_.BindReceiver(socket_remote.BindNewPipeAndPassReceiver());

    mojo::PendingRemote<network::mojom::UDPSocketListener> listener_remote;
    auto pending_listener = listener_remote.InitWithNewPipeAndPassReceiver();
    listener_remote_.Bind(std::move(listener_remote));

    socket_ = std::make_unique<UdpSocket>(
        &client_,
        openscreen::IPEndpoint{openscreen::IPAddress::kV4LoopbackAddress(), 0},
        std::move(socket_remote), std::move(pending_listener));
  }

 protected:
  void BindSocket() {
    base::RunLoop bind_loop;
    EXPECT_CALL(fake_mojo_socket_, Bind(_, _, _))
        .WillOnce([](const net::IPEndPoint&,
                     network::mojom::UDPSocketOptionsPtr,
                     network::mojom::UDPSocket::BindCallback callback) {
          std::move(callback).Run(
              net::OK, net::IPEndPoint(net::IPAddress::IPv4Localhost(), 12345));
        });
    EXPECT_CALL(fake_mojo_socket_, ReceiveMore(30))
        .WillOnce([&bind_loop](uint32_t) { bind_loop.Quit(); });
    EXPECT_CALL(client_, OnBound(socket_.get()));

    socket_->Bind();
    bind_loop.Run();
    Mock::VerifyAndClearExpectations(&fake_mojo_socket_);
    Mock::VerifyAndClearExpectations(&client_);
  }

  base::test::TaskEnvironment task_environment_;
  StrictMock<MockUdpSocketClient> client_;
  FakeMojoUdpSocket fake_mojo_socket_;
  mojo::Remote<network::mojom::UDPSocketListener> listener_remote_;
  std::unique_ptr<UdpSocket> socket_;
};

TEST_F(UdpSocketTest, SetDscpForwardsCodePoint) {
  BindSocket();

  constexpr std::array<DscpMode, 5> kModes = {
      DscpMode::kBestEffort, DscpMode::kAF11, DscpMode::kAF41, DscpMode::kEF,
      DscpMode::kMaxValue};
  for (DscpMode mode : kModes) {
    base::HistogramTester histogram_tester;
    base::RunLoop run_loop;
    EXPECT_CALL(fake_mojo_socket_,
                SetDiffServCodePoint(static_cast<uint8_t>(mode), _))
        .WillOnce(
            [&run_loop](
                uint8_t,
                network::mojom::UDPSocket::SetDiffServCodePointCallback cb) {
              std::move(cb).Run(net::OK);
              run_loop.Quit();
            });
    socket_->SetDscp(mode);
    run_loop.Run();
    fake_mojo_socket_.FlushForTesting();
    Mock::VerifyAndClearExpectations(&fake_mojo_socket_);
    ASSERT_TRUE(base::test::RunUntil([&] {
      return !histogram_tester
                  .GetAllSamples("CastStreaming.Sender.Dscp.SetResult")
                  .empty();
    }));
    histogram_tester.ExpectUniqueSample("CastStreaming.Sender.Dscp.SetResult",
                                        net::OK, 1);
  }
}

TEST_F(UdpSocketTest, SetDscpFailureDoesNotCallClientOnError) {
  BindSocket();

  constexpr std::array<int, 5> kErrors = {
      net::ERR_NOT_IMPLEMENTED, net::ERR_UNEXPECTED, net::ERR_INVALID_ARGUMENT,
      net::ERR_FAILED, net::ERR_SOCKET_NOT_CONNECTED};
  for (int error : kErrors) {
    base::HistogramTester histogram_tester;
    base::RunLoop run_loop;
    EXPECT_CALL(fake_mojo_socket_,
                SetDiffServCodePoint(static_cast<uint8_t>(DscpMode::kAF41), _))
        .WillOnce(
            [&run_loop, error](
                uint8_t,
                network::mojom::UDPSocket::SetDiffServCodePointCallback cb) {
              std::move(cb).Run(error);
              run_loop.Quit();
            });
    socket_->SetDscp(DscpMode::kAF41);
    run_loop.Run();
    fake_mojo_socket_.FlushForTesting();
    Mock::VerifyAndClearExpectations(&fake_mojo_socket_);
    ASSERT_TRUE(base::test::RunUntil([&] {
      return !histogram_tester
                  .GetAllSamples("CastStreaming.Sender.Dscp.SetResult")
                  .empty();
    }));
    histogram_tester.ExpectUniqueSample("CastStreaming.Sender.Dscp.SetResult",
                                        -error, 1);
  }

  // The socket must remain usable after DSCP marking fails.
  const std::array<uint8_t, 4> kPayload = {1, 2, 3, 4};
  base::RunLoop send_loop;
  EXPECT_CALL(fake_mojo_socket_, SendTo(_, _, _, _))
      .WillOnce(
          [&send_loop](const net::IPEndPoint&, base::span<const uint8_t>,
                       const net::MutableNetworkTrafficAnnotationTag&,
                       network::mojom::UDPSocket::SendToCallback callback) {
            std::move(callback).Run(net::OK);
            send_loop.Quit();
          });
  socket_->SendMessage(kPayload,
                       openscreen::IPEndpoint{
                           openscreen::IPAddress::kV4LoopbackAddress(), 9000});
  send_loop.Run();
  fake_mojo_socket_.FlushForTesting();
}

TEST_F(UdpSocketTest, SetDscpBeforeBindForwardsAndIgnoresError) {
  base::HistogramTester histogram_tester;
  base::RunLoop run_loop;
  EXPECT_CALL(fake_mojo_socket_,
              SetDiffServCodePoint(static_cast<uint8_t>(DscpMode::kAF41), _))
      .WillOnce(
          [&run_loop](
              uint8_t,
              network::mojom::UDPSocket::SetDiffServCodePointCallback cb) {
            std::move(cb).Run(net::ERR_UNEXPECTED);
            run_loop.Quit();
          });

  socket_->SetDscp(DscpMode::kAF41);
  run_loop.Run();
  fake_mojo_socket_.FlushForTesting();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !histogram_tester
                .GetAllSamples("CastStreaming.Sender.Dscp.SetResult")
                .empty();
  }));
  histogram_tester.ExpectUniqueSample("CastStreaming.Sender.Dscp.SetResult",
                                      -net::ERR_UNEXPECTED, 1);
}

TEST_F(UdpSocketTest, SetDscpSafeWhenDestroyedBeforeCallbackRuns) {
  BindSocket();

  base::HistogramTester histogram_tester;
  base::RunLoop run_loop;
  network::mojom::UDPSocket::SetDiffServCodePointCallback captured_callback;
  EXPECT_CALL(fake_mojo_socket_,
              SetDiffServCodePoint(static_cast<uint8_t>(DscpMode::kAF41), _))
      .WillOnce(
          [&run_loop, &captured_callback](
              uint8_t,
              network::mojom::UDPSocket::SetDiffServCodePointCallback cb) {
            captured_callback = std::move(cb);
            run_loop.Quit();
          });

  socket_->SetDscp(DscpMode::kAF41);
  run_loop.Run();
  ASSERT_TRUE(captured_callback);

  socket_.reset();
  std::move(captured_callback).Run(net::ERR_FAILED);
  fake_mojo_socket_.FlushForTesting();
  histogram_tester.ExpectTotalCount("CastStreaming.Sender.Dscp.SetResult", 0);
}

}  // namespace openscreen_platform
