// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/peerconnection/rtc_transport/rtc_transport_dependencies.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "services/network/public/mojom/p2p.mojom-blink.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/modules/peerconnection/rtc_transport/rtc_transport_test_helpers.h"
#include "third_party/blink/renderer/platform/p2p/port_allocator.h"
#include "third_party/blink/renderer/platform/p2p/socket_dispatcher.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/webrtc/p2p/base/port_allocator.h"

namespace blink {

namespace {

using network::mojom::blink::P2PNetworkNotificationClient;
using network::mojom::blink::P2PSocketManager;
using NetworkState = RtcTransportDependencies::NetworkState;

// A P2PSocketManager that lives on the thread of the test, which can tell when
// it is connected and whether network notifications were requested from it.
class FakeP2PSocketManager : public P2PSocketManager {
 public:
  void SetOnBindClosure(base::OnceClosure on_bind_closure) {
    on_bind_closure_ = std::move(on_bind_closure);
  }

  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receiver_.Bind(mojo::PendingReceiver<P2PSocketManager>(std::move(handle)));
    if (on_bind_closure_) {
      std::move(on_bind_closure_).Run();
    }
  }

  void StartNetworkNotifications(
      mojo::PendingRemote<P2PNetworkNotificationClient> client) override {
    notification_client_.reset();
    notification_client_.Bind(std::move(client));
    notification_client_->NetworkListChanged({}, {}, {});
  }

  void GetHostAddress(const String& host_name,
                      std::optional<net::AddressFamily> address_family,
                      bool enable_mdns,
                      GetHostAddressCallback callback) override {
    NOTREACHED();
  }

  void CreateSocket(
      network::P2PSocketType type,
      const net::IPEndPoint& local_address,
      const network::P2PPortRange& port_range,
      const network::P2PHostAndIPEndPoint& remote_address,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
      mojo::PendingRemote<network::mojom::blink::P2PSocketClient> client,
      mojo::PendingReceiver<network::mojom::blink::P2PSocket> socket) override {
    NOTREACHED();
  }

  bool DidStartNetworkNotifications() const {
    return notification_client_.is_bound();
  }

  // Waits until the calls that have been made so far have arrived. They are
  // sent from another sequence than the one that makes them.
  void FlushForTesting() { receiver_.FlushForTesting(); }

 private:
  base::OnceClosure on_bind_closure_;
  mojo::Receiver<P2PSocketManager> receiver_{this};
  mojo::Remote<P2PNetworkNotificationClient> notification_client_;
};

// Must be called on the network thread.
std::unique_ptr<webrtc::PortAllocatorSession> InitializeAndCreateSession(
    P2PPortAllocator& port_allocator) {
  port_allocator.Initialize();
  return port_allocator.CreateSession("test", /*component=*/1, "ice_ufrag",
                                      "ice_password");
}

}  // namespace

class RtcTransportDependenciesTest : public ::testing::Test {
 protected:
  // The network thread outlives the test. Let it finish what the test started
  // while the test environment still exists.
  void TearDown() override { FlushRtcTransportNetworkThread(); }

 private:
  test::TaskEnvironment task_environment_;
};

TEST_F(RtcTransportDependenciesTest, InitializationAndDestruction) {
  V8TestingScope scope;
  scoped_refptr<NetworkState> network_state =
      RtcTransportDependencies::From(*scope.GetExecutionContext())
          .GetNetworkState();

  RunOnRtcTransportNetworkThread([&] {
    std::unique_ptr<P2PPortAllocator> port_allocator =
        network_state->CreatePortAllocator();
    // Creating a session makes the port allocator use the network manager and
    // the socket factory.
    std::unique_ptr<webrtc::PortAllocatorSession> session =
        InitializeAndCreateSession(*port_allocator);
    EXPECT_TRUE(session);
  });
}

// In the following tests the context of a frame goes away at different points
// of the initialization that is done for it on the network thread.

// Regression test for crbug.com/594348782.
TEST_F(RtcTransportDependenciesTest, ContextDestroyedBeforeNetworkThreadInit) {
  FakeP2PSocketManager fake_socket_manager;
  std::optional<V8TestingScope> scope(std::in_place);

  auto& broker = scope->GetExecutionContext()->GetBrowserInterfaceBroker();
  ASSERT_TRUE(broker.SetBinderForTesting(
      P2PSocketManager::Name_,
      blink::BindRepeating(&FakeP2PSocketManager::Bind,
                           blink::Unretained(&fake_socket_manager))));

  // Keep the P2PSocketDispatcher alive across the detachment of the frame, and
  // make sure that it is connected to the P2PSocketManager before the context
  // is destroyed.
  base::RunLoop bind_loop;
  fake_socket_manager.SetOnBindClosure(bind_loop.QuitClosure());
  scoped_refptr<P2PSocketDispatcher> dispatcher =
      P2PSocketDispatcher::From(*scope->GetExecutionContext());
  dispatcher->GetP2PSocketManager();
  bind_loop.Run();

  {
    // Hold the network thread, so that the frame is detached before the
    // NetworkState is initialized there.
    ScopedBlockedRtcTransportNetworkThread blocked_network_thread;
    RtcTransportDependencies::From(*scope->GetExecutionContext());
    broker.SetBinderForTesting(P2PSocketManager::Name_, base::NullCallback());
    scope.reset();
  }
  // Let the tasks run that the initialization posted to this thread, if any.
  test::RunPendingTasks();
  FlushRtcTransportNetworkThread();
  fake_socket_manager.FlushForTesting();

  EXPECT_FALSE(fake_socket_manager.DidStartNetworkNotifications());
}

// Regression test for crbug.com/594348782.
TEST_F(RtcTransportDependenciesTest, ContextDestroyedAfterNetworkThreadInit) {
  V8TestingScope scope;
  scoped_refptr<NetworkState> network_state =
      RtcTransportDependencies::From(*scope.GetExecutionContext())
          .GetNetworkState();
  // Wait for the network thread to initialize the NetworkState.
  FlushRtcTransportNetworkThread();

  scope.GetExecutionContext()->NotifyContextDestroyed();
  test::RunPendingTasks();
  FlushRtcTransportNetworkThread();

  // The NetworkState stays usable for whoever still holds on to it.
  RunOnRtcTransportNetworkThread([&] {
    std::unique_ptr<P2PPortAllocator> port_allocator =
        network_state->CreatePortAllocator();
    EXPECT_TRUE(InitializeAndCreateSession(*port_allocator));
  });
}

// Regression test for crbug.com/594348782.
TEST_F(RtcTransportDependenciesTest, FrameDetachedAfterNetworkThreadInit) {
  std::optional<V8TestingScope> scope(std::in_place);
  scoped_refptr<NetworkState> network_state =
      RtcTransportDependencies::From(*scope->GetExecutionContext())
          .GetNetworkState();
  // Wait for the network thread to initialize the NetworkState.
  FlushRtcTransportNetworkThread();

  // Detaches the frame, which also stops its task runners.
  scope.reset();
  test::RunPendingTasks();
  FlushRtcTransportNetworkThread();

  // The NetworkState stays usable for whoever still holds on to it.
  RunOnRtcTransportNetworkThread([&] {
    std::unique_ptr<P2PPortAllocator> port_allocator =
        network_state->CreatePortAllocator();
    EXPECT_TRUE(InitializeAndCreateSession(*port_allocator));
  });
}

// In the following tests a worker is terminated, which destroys its context
// and then its Oilpan heap, while work for it is still queued on the network
// thread or objects created for it are still in use there. Nothing on the
// network thread may touch the worker's heap after that.

TEST_F(RtcTransportDependenciesTest, WorkerTerminatedBeforeInitialization) {
  RtcTransportTestWorker worker;
  ScopedBlockedRtcTransportNetworkThread blocked_network_thread;

  worker.RunOnWorkerThread([](ExecutionContext& context) {
    RtcTransportDependencies::From(context);
  });
  worker.TerminateAndWait();

  // Runs NetworkState::Initialize().
  blocked_network_thread.UnblockAndFlush();
}

TEST_F(RtcTransportDependenciesTest, WorkerTerminatedAfterInitialization) {
  RtcTransportTestWorker worker;
  worker.RunOnWorkerThread([](ExecutionContext& context) {
    RtcTransportDependencies::From(context);
  });
  FlushRtcTransportNetworkThread();

  ScopedBlockedRtcTransportNetworkThread blocked_network_thread;
  worker.TerminateAndWait();

  // Runs NetworkState::ContextDestroyed() and deletes the NetworkState.
  blocked_network_thread.UnblockAndFlush();
}

TEST_F(RtcTransportDependenciesTest, PortAllocatorOutlivesWorker) {
  RtcTransportTestWorker worker;
  scoped_refptr<NetworkState> network_state;
  worker.RunOnWorkerThread([&](ExecutionContext& context) {
    network_state = RtcTransportDependencies::From(context).GetNetworkState();
  });

  std::unique_ptr<P2PPortAllocator> port_allocator;
  std::unique_ptr<webrtc::PortAllocatorSession> session;
  RunOnRtcTransportNetworkThread([&] {
    port_allocator = network_state->CreatePortAllocator();
    session = InitializeAndCreateSession(*port_allocator);
    session->StartGettingPorts();
    // From here on only `port_allocator` keeps the NetworkState alive.
    network_state.reset();
  });

  worker.TerminateAndWait();
  FlushRtcTransportNetworkThread();

  // The session and the port allocator still use the socket factory and the
  // network manager of the NetworkState.
  RunOnRtcTransportNetworkThread([&] {
    session.reset();
    port_allocator.reset();
  });
}

TEST_F(RtcTransportDependenciesTest, PortAllocatorCreatedAfterWorker) {
  RtcTransportTestWorker worker;
  scoped_refptr<NetworkState> network_state;
  worker.RunOnWorkerThread([&](ExecutionContext& context) {
    network_state = RtcTransportDependencies::From(context).GetNetworkState();
  });
  worker.TerminateAndWait();
  FlushRtcTransportNetworkThread();

  RunOnRtcTransportNetworkThread([&] {
    std::unique_ptr<P2PPortAllocator> port_allocator =
        network_state->CreatePortAllocator();
    std::unique_ptr<webrtc::PortAllocatorSession> session =
        InitializeAndCreateSession(*port_allocator);
    session->StartGettingPorts();
  });
}

}  // namespace blink
