// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/openscreen_platform/tls_connection_factory.h"

#include <iostream>
#include <memory>
#include <utility>

#include "base/run_loop.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "components/openscreen_platform/socket_factory.h"
#include "components/openscreen_platform/tls_client_connection.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "net/base/net_errors.h"
#include "net/cert/x509_certificate.h"
#include "net/cert/x509_util.h"
#include "net/ssl/ssl_info.h"
#include "services/network/public/mojom/socket_factory.mojom.h"
#include "services/network/public/mojom/tcp_socket.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::_;
using ::testing::NiceMock;
using ::testing::StrictMock;

using openscreen::Error;
using openscreen::TlsConnection;
using openscreen::TlsConnectOptions;

namespace openscreen_platform {

namespace {

const openscreen::IPEndpoint kValidOpenscreenEndpoint{
    openscreen::IPAddress{192, 168, 0, 1}, 80};

class MockTlsConnectionFactoryClient
    : public openscreen::TlsConnectionFactory::Client {
 public:
  MOCK_METHOD(void,
              OnAccepted,
              (openscreen::TlsConnectionFactory*,
               std::vector<uint8_t>,
               std::unique_ptr<TlsConnection>),
              (override));
  MOCK_METHOD(void,
              OnConnected,
              (openscreen::TlsConnectionFactory*,
               std::vector<uint8_t>,
               std::unique_ptr<TlsConnection>),
              (override));
  MOCK_METHOD(void,
              OnConnectionFailed,
              (openscreen::TlsConnectionFactory*,
               const openscreen::IPEndpoint&),
              (override));
  MOCK_METHOD(void,
              OnError,
              (openscreen::TlsConnectionFactory*, const Error&),
              (override));
};

class FakeTcpConnectedSocket : public network::mojom::TCPConnectedSocket {
 public:
  explicit FakeTcpConnectedSocket(
      mojo::PendingReceiver<network::mojom::TCPConnectedSocket> receiver)
      : receiver_(this, std::move(receiver)) {}

  void UpgradeToTLS(
      const net::HostPortPair& host_port_pair,
      network::mojom::TLSClientSocketOptionsPtr options,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
      mojo::PendingReceiver<network::mojom::TLSClientSocket> receiver,
      mojo::PendingRemote<network::mojom::SocketObserver> observer,
      UpgradeToTLSCallback callback) override {
    last_options_ = std::move(options);
    upgrade_callback_ = std::move(callback);
    upgrade_called_.SetValue();
  }

  void SetSendBufferSize(int32_t send_buffer_size,
                         SetSendBufferSizeCallback callback) override {
    std::move(callback).Run(net::OK);
  }
  void SetReceiveBufferSize(int32_t receive_buffer_size,
                            SetReceiveBufferSizeCallback callback) override {
    std::move(callback).Run(net::OK);
  }
  void SetNoDelay(bool no_delay, SetNoDelayCallback callback) override {
    std::move(callback).Run(true);
  }
  void SetKeepAlive(bool enable,
                    int32_t delay_secs,
                    SetKeepAliveCallback callback) override {
    std::move(callback).Run(true);
  }

  [[nodiscard]] bool WaitForUpgradeToTls() { return upgrade_called_.Wait(); }

  void ExecuteUpgradeCallback(int32_t net_result,
                              const std::optional<net::SSLInfo>& ssl_info) {
    std::move(upgrade_callback_)
        .Run(net_result, mojo::ScopedDataPipeConsumerHandle{},
             mojo::ScopedDataPipeProducerHandle{}, ssl_info);
  }

  const network::mojom::TLSClientSocketOptions* last_options() const {
    return last_options_.get();
  }

 private:
  network::mojom::TLSClientSocketOptionsPtr last_options_;
  UpgradeToTLSCallback upgrade_callback_;
  base::test::TestFuture<void> upgrade_called_;
  mojo::Receiver<network::mojom::TCPConnectedSocket> receiver_;
};

class FakeSocketFactory : public network::mojom::SocketFactory {
 public:
  void CreateTCPConnectedSocket(
      const std::optional<net::IPEndPoint>& local_addr,
      const net::AddressList& remote_addr_list,
      network::mojom::TCPConnectedSocketOptionsPtr tcp_connected_socket_options,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
      mojo::PendingReceiver<network::mojom::TCPConnectedSocket> socket,
      mojo::PendingRemote<network::mojom::SocketObserver> observer,
      CreateTCPConnectedSocketCallback callback) override {
    ++times_called_;
    tcp_socket_ = std::make_unique<FakeTcpConnectedSocket>(std::move(socket));
    callback_ = std::move(callback);
  }

  void CreateUDPSocket(
      mojo::PendingReceiver<network::mojom::UDPSocket> receiver,
      mojo::PendingRemote<network::mojom::UDPSocketListener> listener)
      override {}

  int times_called() { return times_called_; }
  FakeTcpConnectedSocket* tcp_socket() { return tcp_socket_.get(); }

  void ExecuteCreateCallback(int32_t net_result) {
    std::move(callback_).Run(net_result, std::nullopt, std::nullopt,
                             mojo::ScopedDataPipeConsumerHandle{},
                             mojo::ScopedDataPipeProducerHandle{});
  }

 private:
  std::unique_ptr<FakeTcpConnectedSocket> tcp_socket_;
  CreateTCPConnectedSocketCallback callback_;
  int times_called_ = 0;
};

}  // namespace

class TlsConnectionFactoryTest : public ::testing::Test {
 public:
  void SetUp() override {
    mock_socket_factory = std::make_unique<FakeSocketFactory>();
    SocketFactoryGetter::Set(base::BindRepeating(
        &TlsConnectionFactoryTest::GetSocketFactory, base::Unretained(this)));
  }

  void TearDown() override { SocketFactoryGetter::Clear(); }

 protected:
  network::mojom::SocketFactory* GetSocketFactory() {
    return mock_socket_factory.get();
  }

  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<FakeSocketFactory> mock_socket_factory;
};

TEST_F(TlsConnectionFactoryTest, CallsNetworkContextCreateMethod) {
  StrictMock<MockTlsConnectionFactoryClient> mock_client;
  TlsConnectionFactory factory(mock_client);

  factory.Connect(kValidOpenscreenEndpoint, TlsConnectOptions{});

  mock_socket_factory->ExecuteCreateCallback(net::OK);
  EXPECT_EQ(1, mock_socket_factory->times_called());
}

TEST_F(TlsConnectionFactoryTest,
       CallsOnConnectionFailedWhenNetworkContextReportsError) {
  StrictMock<MockTlsConnectionFactoryClient> mock_client;
  TlsConnectionFactory factory(mock_client);
  EXPECT_CALL(mock_client,
              OnConnectionFailed(&factory, kValidOpenscreenEndpoint));

  factory.Connect(kValidOpenscreenEndpoint, TlsConnectOptions{});

  mock_socket_factory->ExecuteCreateCallback(net::ERR_FAILED);
  EXPECT_EQ(1, mock_socket_factory->times_called());
  base::RunLoop().RunUntilIdle();
}

TEST_F(TlsConnectionFactoryTest, UpgradeToTlsRequestsSslInfoAndPassesPeerCert) {
  StrictMock<MockTlsConnectionFactoryClient> mock_client;
  TlsConnectionFactory factory(mock_client);

  std::vector<uint8_t> der_cert = net::x509_util::CreateUnusableCert("CN=Cast");
  net::SSLInfo ssl_info;
  ssl_info.unverified_cert = net::X509Certificate::CreateFromBytes(der_cert);
  ASSERT_TRUE(ssl_info.unverified_cert);

  base::test::TestFuture<void> connected;
  EXPECT_CALL(mock_client, OnConnected(&factory, der_cert, _)).WillOnce([&] {
    connected.SetValue();
  });

  factory.Connect(kValidOpenscreenEndpoint, TlsConnectOptions{});
  mock_socket_factory->ExecuteCreateCallback(net::OK);
  ASSERT_TRUE(mock_socket_factory->tcp_socket()->WaitForUpgradeToTls());
  ASSERT_TRUE(mock_socket_factory->tcp_socket()->last_options());
  EXPECT_TRUE(mock_socket_factory->tcp_socket()->last_options()->send_ssl_info);

  mock_socket_factory->tcp_socket()->ExecuteUpgradeCallback(net::OK, ssl_info);
  EXPECT_TRUE(connected.Wait());
}

TEST_F(TlsConnectionFactoryTest, CallsOnConnectionFailedWhenSslInfoMissing) {
  StrictMock<MockTlsConnectionFactoryClient> mock_client;
  TlsConnectionFactory factory(mock_client);
  base::test::TestFuture<void> failed;
  EXPECT_CALL(mock_client,
              OnConnectionFailed(&factory, kValidOpenscreenEndpoint))
      .WillOnce([&] { failed.SetValue(); });

  factory.Connect(kValidOpenscreenEndpoint, TlsConnectOptions{});
  mock_socket_factory->ExecuteCreateCallback(net::OK);
  ASSERT_TRUE(mock_socket_factory->tcp_socket()->WaitForUpgradeToTls());
  mock_socket_factory->tcp_socket()->ExecuteUpgradeCallback(net::OK,
                                                            std::nullopt);
  EXPECT_TRUE(failed.Wait());
}

TEST_F(TlsConnectionFactoryTest, CallsOnConnectionFailedWhenPeerCertMissing) {
  StrictMock<MockTlsConnectionFactoryClient> mock_client;
  TlsConnectionFactory factory(mock_client);
  base::test::TestFuture<void> failed;
  EXPECT_CALL(mock_client,
              OnConnectionFailed(&factory, kValidOpenscreenEndpoint))
      .WillOnce([&] { failed.SetValue(); });

  factory.Connect(kValidOpenscreenEndpoint, TlsConnectOptions{});
  mock_socket_factory->ExecuteCreateCallback(net::OK);
  ASSERT_TRUE(mock_socket_factory->tcp_socket()->WaitForUpgradeToTls());
  mock_socket_factory->tcp_socket()->ExecuteUpgradeCallback(net::OK,
                                                            net::SSLInfo{});
  EXPECT_TRUE(failed.Wait());
}

TEST_F(TlsConnectionFactoryTest, UsesInjectedSocketFactoryGetter) {
  FakeSocketFactory injected_factory;
  StrictMock<MockTlsConnectionFactoryClient> mock_client;
  TlsConnectionFactory factory(
      mock_client,
      base::BindRepeating(
          [](FakeSocketFactory* factory) -> network::mojom::SocketFactory* {
            return factory;
          },
          base::Unretained(&injected_factory)));

  // Verify precedence over the active global getter set in SetUp().
  factory.Connect(kValidOpenscreenEndpoint, TlsConnectOptions{});
  EXPECT_EQ(1, injected_factory.times_called());
  EXPECT_EQ(0, mock_socket_factory->times_called());

  // Verify the injected getter still works when no global getter is set.
  SocketFactoryGetter::Clear();
  factory.Connect(kValidOpenscreenEndpoint, TlsConnectOptions{});
  EXPECT_EQ(2, injected_factory.times_called());
  EXPECT_EQ(0, mock_socket_factory->times_called());
}

}  // namespace openscreen_platform
