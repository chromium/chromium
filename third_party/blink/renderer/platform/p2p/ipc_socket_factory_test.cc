// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/p2p/ipc_socket_factory.h"

#include <optional>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "services/network/public/mojom/p2p.mojom-blink.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/p2p/socket_dispatcher.h"
#include "third_party/blink/renderer/platform/testing/fake_mojo_binding_context.h"
#include "third_party/blink/renderer/platform/weborigin/known_ports.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/webrtc/api/transport/ecn_marking.h"
#include "third_party/webrtc_overrides/environment.h"

namespace blink {
namespace {

class FakeP2PSocketManager : public network::mojom::blink::P2PSocketManager {
 public:
  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receiver_.Bind(
        mojo::PendingReceiver<network::mojom::blink::P2PSocketManager>(
            std::move(handle)));
    receiver_.set_disconnect_handler(
        base::BindOnce(&FakeP2PSocketManager::Reset, base::Unretained(this)));
  }

  void Reset() { receiver_.reset(); }

  // False once the other end of the connection is gone, too.
  bool is_connected() const { return receiver_.is_bound(); }

  // Waits until everything that the other end has sent so far has arrived,
  // including the notice that it is gone.
  void FlushForTesting() { receiver_.FlushForTesting(); }

  void StartNetworkNotifications(
      mojo::PendingRemote<network::mojom::blink::P2PNetworkNotificationClient>
          client) override {}

  void GetHostAddress(const String& host_name,
                      std::optional<net::AddressFamily> address_family,
                      bool enable_mdns,
                      GetHostAddressCallback callback) override {
    get_host_address_future_.SetValue(std::move(callback));
  }

  void CreateSocket(
      network::P2PSocketType type,
      const net::IPEndPoint& local_address,
      const network::P2PPortRange& port_range,
      const network::P2PHostAndIPEndPoint& remote_address,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
      mojo::PendingRemote<network::mojom::blink::P2PSocketClient> client,
      mojo::PendingReceiver<network::mojom::blink::P2PSocket> socket) override {
  }

  GetHostAddressCallback TakeGetHostAddressCallback() {
    return get_host_address_future_.Take();
  }

 private:
  mojo::Receiver<network::mojom::blink::P2PSocketManager> receiver_{this};
  base::test::TestFuture<GetHostAddressCallback> get_host_address_future_;
};

}  // namespace

// The tests run with the P2PSocketManager bound to a thread pool sequence, and
// with it bound to the thread that first asks for it (the main thread here).
class IpcPacketSocketFactoryTest : public testing::TestWithParam<bool> {
 public:
  IpcPacketSocketFactoryTest() {
    feature_list_.InitWithFeatureState(kWebRtcP2PSocketManagerOnThreadPool,
                                       GetParam());
  }

  void SetUp() override {
    mojo_binding_context_ = MakeGarbageCollected<FakeMojoBindingContext>(
        task_environment_.GetMainThreadTaskRunner());
    socket_factory_ = std::make_unique<IpcPacketSocketFactory>(
        P2PSocketDispatcher::From(*mojo_binding_context_),
        TRAFFIC_ANNOTATION_FOR_TESTS, false);

    socket_ = socket_factory_->CreateUdpSocket(
        WebRtcEnvironment(), webrtc::SocketAddress("127.0.0.1", 0), 0, 0);
    ASSERT_NE(socket_, nullptr);
  }

  void TearDown() override {
    socket_.reset();
    socket_factory_.reset();
    if (mojo_binding_context_) {
      mojo_binding_context_->Dispose();
      mojo_binding_context_ = nullptr;
    }
    // Collect the garbage collected part of P2PSocketDispatcher while
    // `task_environment_` is still alive. That was the last user of the
    // dispatcher, which is destroyed with it.
    ThreadState::Current()->CollectAllGarbageForTesting();
    // The dispatcher has released the P2PSocketManager remote on the sequence
    // that it is bound to. From there, the reply callbacks of calls that were
    // never answered are handed back to this thread for deletion.
    // ~TaskEnvironment() flushes the thread pool, but would drop those
    // deletion tasks and leak the callbacks. There is nothing to observe that
    // tells when they have run, so run everything there is.
    task_environment_.RunUntilIdle();
  }

 protected:
  // Makes `fake_socket_manager` the P2PSocketManager of the context, until the
  // returned object is destroyed. The interface broker is shared by all tests.
  [[nodiscard]] base::ScopedClosureRunner UseSocketManager(
      FakeP2PSocketManager& fake_socket_manager) {
    CHECK(
        mojo_binding_context_->GetBrowserInterfaceBroker().SetBinderForTesting(
            network::mojom::blink::P2PSocketManager::Name_,
            base::BindRepeating(&FakeP2PSocketManager::Bind,
                                base::Unretained(&fake_socket_manager))));
    return base::ScopedClosureRunner(base::BindOnce(
        [](MojoBindingContext* context) {
          context->GetBrowserInterfaceBroker().SetBinderForTesting(
              network::mojom::blink::P2PSocketManager::Name_,
              base::NullCallback());
        },
        WrapPersistent(mojo_binding_context_.Get())));
  }

  base::test::ScopedFeatureList feature_list_;
  base::test::TaskEnvironment task_environment_;

  Persistent<FakeMojoBindingContext> mojo_binding_context_;
  std::unique_ptr<webrtc::PacketSocketFactory> socket_factory_;
  std::unique_ptr<webrtc::AsyncPacketSocket> socket_;
};

// Verify that the socket correctly handles the OPT_RECV_ECCN option.
TEST_P(IpcPacketSocketFactoryTest, SetOptions) {
  int desired_recv_ecn = 1;
  int recv_ecn_option = 0;
  EXPECT_EQ(0,
            socket_->GetOption(webrtc::Socket::OPT_RECV_ECN, &recv_ecn_option));
  EXPECT_EQ(-1, recv_ecn_option);
  EXPECT_EQ(0,
            socket_->SetOption(webrtc::Socket::OPT_RECV_ECN, desired_recv_ecn));
  EXPECT_EQ(0,
            socket_->GetOption(webrtc::Socket::OPT_RECV_ECN, &recv_ecn_option));
  EXPECT_EQ(webrtc::EcnMarking::kEct1,
            static_cast<webrtc::EcnMarking>(recv_ecn_option));
}

// Verify destroying an active AsyncDnsResolverInterface cancels the underlying
// P2PAsyncAddressResolver before the pending Mojo callback can be dropped.
TEST_P(IpcPacketSocketFactoryTest, DestroyPendingAsyncDnsResolver) {
  FakeP2PSocketManager fake_socket_manager;
  base::ScopedClosureRunner reset_socket_manager =
      UseSocketManager(fake_socket_manager);

  auto resolver = socket_factory_->CreateAsyncDnsResolver();
  ASSERT_NE(resolver, nullptr);
  resolver->Start(webrtc::SocketAddress("example.com", 80), [] {});
  resolver.reset();

  // Wait for GetHostAddress to reach the mock interface before tearing down so
  // the pending client-side Mojo response callback is actually exercised.
  auto callback = fake_socket_manager.TakeGetHostAddressCallback();
  // Disconnect the mock endpoint before dropping the response callback.
  fake_socket_manager.Reset();
  callback.Reset();
}

// A host resolution that is in flight when the P2PSocketManager is
// disconnected, e.g. because the network service has crashed, never gets an
// answer. It must fail rather than stay pending.
TEST_P(IpcPacketSocketFactoryTest, DisconnectedWithPendingAsyncDnsResolver) {
  FakeP2PSocketManager fake_socket_manager;
  base::ScopedClosureRunner reset_socket_manager =
      UseSocketManager(fake_socket_manager);

  auto resolver = socket_factory_->CreateAsyncDnsResolver();
  ASSERT_NE(resolver, nullptr);
  base::RunLoop run_loop;
  resolver->Start(webrtc::SocketAddress("example.com", 80),
                  [&] { run_loop.Quit(); });
  // The request has reached the P2PSocketManager, which does not answer it.
  auto callback = fake_socket_manager.TakeGetHostAddressCallback();
  // Disconnect the mock endpoint before dropping the response callback.
  fake_socket_manager.Reset();
  callback.Reset();

  run_loop.Run();
  EXPECT_NE(resolver->result().GetError(), 0);
}

// The P2PSocketManager destroys the sockets that were created through it when
// it is disconnected. That must not happen as soon as the context is
// destroyed: whoever uses the sockets may still send on them while shutting
// down. The connection is closed once nothing uses the dispatcher anymore.
TEST_P(IpcPacketSocketFactoryTest, ConnectionOutlivesContext) {
  FakeP2PSocketManager fake_socket_manager;
  base::ScopedClosureRunner reset_socket_manager =
      UseSocketManager(fake_socket_manager);
  // Creating `socket_` has requested a connection.
  ASSERT_TRUE(
      base::test::RunUntil([&] { return fake_socket_manager.is_connected(); }));

  mojo_binding_context_->Dispose();
  mojo_binding_context_ = nullptr;
  fake_socket_manager.FlushForTesting();
  EXPECT_TRUE(fake_socket_manager.is_connected());

  socket_.reset();
  socket_factory_.reset();
  // Collect the garbage collected part of the dispatcher, its last user.
  // `reset_socket_manager` keeps the context, and with it that part, alive.
  reset_socket_manager.RunAndReset();
  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return !fake_socket_manager.is_connected(); }));
}

// A dispatcher can be requested for a context that has been destroyed already.
// It never connects to a P2PSocketManager.
TEST_P(IpcPacketSocketFactoryTest, CreatedForDestroyedContext) {
  auto* context = MakeGarbageCollected<FakeMojoBindingContext>(
      task_environment_.GetMainThreadTaskRunner());
  context->Dispose();

  // Used through its interface, like `socket_factory_`: only the constructor
  // of IpcPacketSocketFactory is exported from the platform component.
  std::unique_ptr<webrtc::PacketSocketFactory> socket_factory =
      std::make_unique<IpcPacketSocketFactory>(
          P2PSocketDispatcher::From(*context), TRAFFIC_ANNOTATION_FOR_TESTS,
          false);
  EXPECT_EQ(
      socket_factory->CreateUdpSocket(
          WebRtcEnvironment(), webrtc::SocketAddress("127.0.0.1", 0), 0, 0),
      nullptr);

  // `context` and the garbage collected part of its dispatcher are collected
  // in TearDown(), which checks that no lifecycle observer was left waiting
  // for a notification that the destroyed context never sends.
}

TEST_P(IpcPacketSocketFactoryTest, CreateClientTcpSocketBlockedAndAllowedPort) {
  webrtc::PacketSocketTcpOptions opts;
  // Port 25 is restricted by default.
  auto blocked_socket = socket_factory_->CreateClientTcpSocket(
      WebRtcEnvironment(), webrtc::SocketAddress("127.0.0.1", 0),
      webrtc::SocketAddress("127.0.0.1", 25), opts);
  EXPECT_EQ(nullptr, blocked_socket);

  // Explicitly allow port 25.
  const uint16_t allowed_ports[] = {25};
  SetExplicitlyAllowedPorts(allowed_ports);

  auto allowed_socket = socket_factory_->CreateClientTcpSocket(
      WebRtcEnvironment(), webrtc::SocketAddress("127.0.0.1", 0),
      webrtc::SocketAddress("127.0.0.1", 25), opts);
  EXPECT_NE(nullptr, allowed_socket);

  // Reset explicitly allowed ports.
  SetExplicitlyAllowedPorts({});
}

TEST_P(IpcPacketSocketFactoryTest, OperationsAfterContextDestroyedDoNotCrash) {
  // The dispatcher learns about the destruction of the context synchronously.
  // Tasks that it has posted to the context's thread by now find the garbage
  // collected part of the dispatcher gone when they run.
  mojo_binding_context_->Dispose();
  mojo_binding_context_ = nullptr;
  ThreadState::Current()->CollectAllGarbageForTesting();

  // Creating UDP or TCP sockets after context destruction must fail cleanly
  // without dereferencing any Oilpan-managed state.
  auto post_destroy_udp_socket = socket_factory_->CreateUdpSocket(
      WebRtcEnvironment(), webrtc::SocketAddress("127.0.0.1", 0), 0, 0);
  EXPECT_EQ(post_destroy_udp_socket, nullptr);

  webrtc::PacketSocketTcpOptions tcp_opts;
  auto post_destroy_tcp_socket = socket_factory_->CreateClientTcpSocket(
      WebRtcEnvironment(), webrtc::SocketAddress("127.0.0.1", 0),
      webrtc::SocketAddress("127.0.0.1", 443), tcp_opts);
  EXPECT_EQ(post_destroy_tcp_socket, nullptr);

  // Starting an async DNS resolver after context destruction must complete
  // cleanly with an empty result instead of hanging or crashing.
  auto resolver = socket_factory_->CreateAsyncDnsResolver();
  ASSERT_NE(resolver, nullptr);
  base::RunLoop run_loop;
  resolver->Start(webrtc::SocketAddress("example.com", 80),
                  [&] { run_loop.Quit(); });
  run_loop.Run();
  EXPECT_NE(resolver->result().GetError(), 0);
}

INSTANTIATE_TEST_SUITE_P(All,
                         IpcPacketSocketFactoryTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "SocketManagerOnThreadPool"
                                             : "SocketManagerOnCallingThread";
                         });

}  // namespace blink
