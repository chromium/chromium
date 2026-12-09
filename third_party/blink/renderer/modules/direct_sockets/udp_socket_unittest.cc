// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/direct_sockets/udp_socket.h"

#include "base/memory/raw_ref.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "net/base/net_errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/direct_sockets/direct_sockets.mojom-blink.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_tester.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_dom_exception.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_udp_socket_open_info.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_udp_socket_options.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"

namespace blink {

namespace {

// Serves DirectSocketsService while alive. On open it drops only the
// RestrictedUDPSocket pipe and holds the reply.
class FakeDirectSocketsService : public mojom::blink::DirectSocketsService {
 public:
  explicit FakeDirectSocketsService(const BrowserInterfaceBrokerProxy& broker)
      : broker_(broker) {
    broker_->SetBinderForTesting(
        Name_,
        BindRepeating(&FakeDirectSocketsService::Bind, Unretained(this)));
  }
  ~FakeDirectSocketsService() override {
    broker_->SetBinderForTesting(Name_, {});
  }

  OpenBoundUDPSocketCallback TakeOpenCallback() {
    return std::move(open_callback_);
  }

  void OpenBoundUDPSocket(
      mojom::blink::DirectBoundUDPSocketOptionsPtr,
      mojo::PendingReceiver<network::mojom::blink::RestrictedUDPSocket>,
      mojo::PendingRemote<network::mojom::blink::UDPSocketListener> listener,
      OpenBoundUDPSocketCallback callback) override {
    listener_ = std::move(listener);
    open_callback_ = std::move(callback);
  }
  void OpenTCPSocket(
      mojom::blink::DirectTCPSocketOptionsPtr,
      mojo::PendingReceiver<network::mojom::blink::TCPConnectedSocket>,
      mojo::PendingRemote<network::mojom::blink::SocketObserver>,
      OpenTCPSocketCallback) override {
    NOTREACHED();
  }
  void OpenConnectedUDPSocket(
      mojom::blink::DirectConnectedUDPSocketOptionsPtr,
      mojo::PendingReceiver<network::mojom::blink::RestrictedUDPSocket>,
      mojo::PendingRemote<network::mojom::blink::UDPSocketListener>,
      OpenConnectedUDPSocketCallback) override {
    NOTREACHED();
  }
  void OpenTCPServerSocket(
      mojom::blink::DirectTCPServerSocketOptionsPtr,
      mojo::PendingReceiver<network::mojom::blink::TCPServerSocket>,
      OpenTCPServerSocketCallback) override {
    NOTREACHED();
  }

 private:
  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receiver_.Bind(mojo::PendingReceiver<mojom::blink::DirectSocketsService>(
        std::move(handle)));
  }

  const raw_ref<const BrowserInterfaceBrokerProxy> broker_;
  mojo::Receiver<mojom::blink::DirectSocketsService> receiver_{this};
  mojo::PendingRemote<network::mojom::blink::UDPSocketListener> listener_;
  OpenBoundUDPSocketCallback open_callback_;
};

}  // namespace

TEST(UDPSocketTest, BoundSocketDisconnectedDuringOpenAbortsCleanly) {
  test::TaskEnvironment task_environment;
  V8TestingScope scope(KURL("https://example.test"));
  auto* script_state = scope.GetScriptState();

  FakeDirectSocketsService service(
      scope.GetExecutionContext()->GetBrowserInterfaceBroker());

  auto* options = UDPSocketOptions::Create();
  options->setLocalAddress("127.0.0.1");
  auto* udp_socket =
      UDPSocket::Create(script_state, options, scope.GetExceptionState());
  ASSERT_TRUE(udp_socket);

  ScriptPromiseTester opened_tester(script_state,
                                    udp_socket->opened(script_state));
  ScriptPromiseTester closed_tester(script_state,
                                    udp_socket->closed(script_state));

  // Deliver the socket pipe disconnect before the successful open reply, as
  // when the network service dies mid-open.
  base::RunLoop().RunUntilIdle();
  auto open_callback = service.TakeOpenCallback();
  ASSERT_TRUE(open_callback);
  std::move(open_callback)
      .Run(net::OK, net::IPEndPoint(net::IPAddress::IPv4Localhost(), 12345));

  opened_tester.WaitUntilSettled();
  ASSERT_TRUE(opened_tester.IsFulfilled());

  closed_tester.WaitUntilSettled();
  ASSERT_TRUE(closed_tester.IsRejected());

  DOMException* exception = V8DOMException::ToWrappable(
      scope.GetIsolate(), closed_tester.Value().V8Value());
  ASSERT_NE(exception, nullptr);
  EXPECT_THAT(exception->message().Utf8(),
              testing::HasSubstr("ERR_CONNECTION_ABORTED"));
}

}  // namespace blink
