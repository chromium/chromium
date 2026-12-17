// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/peerconnection/rtc_transport/rtc_transport_dependencies.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/threading/thread.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "services/network/public/mojom/p2p.mojom-blink.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/p2p/port_allocator.h"
#include "third_party/blink/renderer/platform/p2p/socket_dispatcher.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {
namespace {

using network::mojom::blink::P2PNetworkNotificationClient;
using network::mojom::blink::P2PSocketManager;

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

void FlushMainThread() {
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostNonNestableTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

void FlushNetworkThread() {
  base::WaitableEvent flushed;
  PostCrossThreadTask(*RtcTransportDependencies::NetworkTaskRunner(), FROM_HERE,
                      CrossThreadBindOnce(&base::WaitableEvent::Signal,
                                          CrossThreadUnretained(&flushed)));
  flushed.Wait();
}

}  // namespace

class RtcTransportDependenciesTest : public ::testing::Test {
 private:
  test::TaskEnvironment task_environment_;
};

TEST_F(RtcTransportDependenciesTest, InitializationAndDestruction) {
  V8TestingScope scope;
  base::RunLoop run_loop;
  RtcTransportDependencies::GetInitialized(
      *scope.GetExecutionContext(),
      base::BindLambdaForTesting([&](RtcTransportDependencies* deps) {
        EXPECT_TRUE(deps);

        std::unique_ptr<P2PPortAllocator> port_allocator =
            deps->CreatePortAllocator();

        PostCrossThreadTask(
            *RtcTransportDependencies::NetworkTaskRunner(), FROM_HERE,
            CrossThreadBindOnce(
                [](std::unique_ptr<P2PPortAllocator> port_allocator,
                   CrossThreadOnceClosure loop_quit_closure) {
                  // Get the RtcTransportDependencies's members bound to the
                  // network thread by creating a port allocator session.
                  port_allocator->Initialize();
                  port_allocator->CreateSession("test", /*component=*/1,
                                                "ice_ufrag", "ice_password");
                  std::move(loop_quit_closure).Run();
                },
                std::move(port_allocator),
                CrossThreadOnceClosure(run_loop.QuitClosure())));
      }));
  run_loop.Run();
}

// Regression test for crbug.com/594348782.
TEST_F(RtcTransportDependenciesTest, ContextDestroyedBeforeNetworkThreadInit) {
  FakeP2PSocketManager fake_socket_manager;
  std::optional<V8TestingScope> scope(std::in_place);

  auto& broker = scope->GetExecutionContext()->GetBrowserInterfaceBroker();
  ASSERT_TRUE(broker.SetBinderForTesting(
      P2PSocketManager::Name_,
      blink::BindRepeating(&FakeP2PSocketManager::Bind,
                           blink::Unretained(&fake_socket_manager))));

  // Keep P2PSocketDispatcher alive across frame detachment and ensure its
  // P2PSocketManager remote is connected before the context is destroyed.
  base::RunLoop bind_loop;
  fake_socket_manager.SetOnBindClosure(bind_loop.QuitClosure());
  scoped_refptr<P2PSocketDispatcher> dispatcher =
      P2PSocketDispatcher::From(*scope->GetExecutionContext());
  dispatcher->GetP2PSocketManager();
  bind_loop.Run();

  // Hold the network thread so the context can be destroyed before
  // RtcTransportDependencies's network-thread initialization task runs.
  base::WaitableEvent network_thread_blocked;
  base::WaitableEvent allow_network_thread_to_proceed;
  PostCrossThreadTask(
      *RtcTransportDependencies::NetworkTaskRunner(), FROM_HERE,
      CrossThreadBindOnce(
          [](base::WaitableEvent* blocked, base::WaitableEvent* proceed) {
            blocked->Signal();
            proceed->Wait();
          },
          CrossThreadUnretained(&network_thread_blocked),
          CrossThreadUnretained(&allow_network_thread_to_proceed)));
  network_thread_blocked.Wait();

  bool did_call_callback = false;
  RtcTransportDependencies::GetInitialized(
      *scope->GetExecutionContext(),
      base::BindLambdaForTesting(
          [&](RtcTransportDependencies*) { did_call_callback = true; }));

  // Detach the frame and destroy its task runners before the network thread
  // initializes IpcNetworkManager.
  broker.SetBinderForTesting(P2PSocketManager::Name_, base::NullCallback());
  scope.reset();

  allow_network_thread_to_proceed.Signal();
  // Drain the initialization task and any DeleteSoon cleanup posted by it.
  FlushNetworkThread();
  FlushNetworkThread();

  // Let any main-thread tasks posted by P2PSocketDispatcher run.
  FlushMainThread();
  FlushNetworkThread();
  fake_socket_manager.FlushForTesting();

  EXPECT_FALSE(did_call_callback);
  EXPECT_FALSE(fake_socket_manager.DidStartNetworkNotifications());

  dispatcher = nullptr;
  ThreadState::Current()->CollectAllGarbageForTesting();
  FlushMainThread();
}

// Regression test for crbug.com/594348782.
TEST_F(RtcTransportDependenciesTest, ContextDestroyedBeforeOnInitialized) {
  V8TestingScope scope;

  bool did_call_callback = false;
  RtcTransportDependencies::GetInitialized(
      *scope.GetExecutionContext(),
      base::BindLambdaForTesting(
          [&](RtcTransportDependencies*) { did_call_callback = true; }));

  // Wait for the network thread to create IpcNetworkManager and post
  // OnInitialized back to the main thread before running the main thread loop.
  FlushNetworkThread();

  // Destroy the context before OnInitialized executes.
  scope.GetExecutionContext()->NotifyContextDestroyed();
  FlushMainThread();
  FlushNetworkThread();

  EXPECT_FALSE(did_call_callback);
}

// Regression test for crbug.com/594348782.
TEST_F(RtcTransportDependenciesTest, FrameDetachedBeforeOnInitialized) {
  std::optional<V8TestingScope> scope(std::in_place);

  bool did_call_callback = false;
  RtcTransportDependencies::GetInitialized(
      *scope->GetExecutionContext(),
      base::BindLambdaForTesting(
          [&](RtcTransportDependencies*) { did_call_callback = true; }));

  // Wait for the network thread to post OnInitialized to the frame's
  // networking task runner.
  FlushNetworkThread();

  // Detach the frame so the queued OnInitialized task is dropped on the main
  // thread without running.
  scope.reset();
  FlushMainThread();
  FlushNetworkThread();

  EXPECT_FALSE(did_call_callback);
}

}  // namespace blink
