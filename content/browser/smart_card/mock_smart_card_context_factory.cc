// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/smart_card/mock_smart_card_context_factory.h"

#include "base/test/gmock_callback_support.h"
#include "mojo/public/cpp/bindings/remote.h"

using base::test::RunOnceCallback;
using device::mojom::SmartCardCreateContextResult;
using device::mojom::SmartCardProtocol;
using device::mojom::SmartCardShareMode;
using testing::_;

namespace content {

MockSmartCardContextFactory::MockSmartCardContextFactory() {
  context_receivers_.set_disconnect_handler(
      base::BindRepeating(&MockSmartCardContextFactory::ContextDisconnected,
                          base::Unretained(this)));

  ON_CALL(*this, CreateContext)
      .WillByDefault([this](CreateContextCallback callback) {
        mojo::PendingRemote<device::mojom::SmartCardContext> context_remote;
        context_receivers_.Add(this,
                               context_remote.InitWithNewPipeAndPassReceiver());

        std::move(callback).Run(SmartCardCreateContextResult::NewContext(
            std::move(context_remote)));
      });
}

MockSmartCardContextFactory::~MockSmartCardContextFactory() = default;

mojo::PendingRemote<device::mojom::SmartCardContextFactory>
MockSmartCardContextFactory::GetRemote() {
  mojo::PendingRemote<device::mojom::SmartCardContextFactory> pending_remote;
  receivers_.Add(this, pending_remote.InitWithNewPipeAndPassReceiver());
  return pending_remote;
}

void MockSmartCardContextFactory::ExpectConnectSharedT1(
    const std::string& reader,
    mojo::Receiver<device::mojom::SmartCardConnection>& connection_receiver) {
  EXPECT_CALL(*this, Connect(reader, SmartCardShareMode::kShared, _, _))
      .WillOnce([&connection_receiver](
                    const std::string&, device::mojom::SmartCardShareMode,
                    device::mojom::SmartCardProtocolsPtr preferred_protocols,
                    SmartCardContext::ConnectCallback callback) {
        EXPECT_FALSE(preferred_protocols->t0);
        EXPECT_TRUE(preferred_protocols->t1);
        EXPECT_FALSE(preferred_protocols->raw);

        auto success = device::mojom::SmartCardConnectSuccess::New(
            connection_receiver.BindNewPipeAndPassRemote(),
            SmartCardProtocol::kT1);

        std::move(callback).Run(
            device::mojom::SmartCardConnectResult::NewSuccess(
                std::move(success)));
      });
}

void MockSmartCardContextFactory::ExpectConnectFakeReaderSharedT1(
    mojo::Receiver<device::mojom::SmartCardConnection>& connection_receiver) {
  ExpectConnectSharedT1("Fake reader", connection_receiver);
}

void MockSmartCardContextFactory::ExpectListReaders(
    std::vector<std::string> readers) {
  EXPECT_CALL(*this, ListReaders(_))
      .WillOnce(RunOnceCallback<0>(
          device::mojom::SmartCardListReadersResult::NewReaders(
              std::move(readers))));
}

void MockSmartCardContextFactory::ExpectListReadersError(
    device::mojom::SmartCardError error) {
  EXPECT_CALL(*this, ListReaders(_))
      .WillOnce(RunOnceCallback<0>(
          device::mojom::SmartCardListReadersResult::NewError(error)));
}

void MockSmartCardContextFactory::ExpectCreateContextError(
    device::mojom::SmartCardError error) {
  EXPECT_CALL(*this, CreateContext(_))
      .WillOnce(RunOnceCallback<0>(
          device::mojom::SmartCardCreateContextResult::NewError(error)));
}

void MockSmartCardContextFactory::ExpectRelease(
    device::mojom::SmartCardResultPtr result) {
  EXPECT_CALL(*this, Release(_))
      .WillOnce([this, result = std::move(result)](
                    mojo::PendingRemote<
                        device::mojom::SmartCardContextReleaseObserver>
                        observer) mutable {
        context_receivers_.Remove(context_receivers_.current_receiver());
        mojo::Remote<device::mojom::SmartCardContextReleaseObserver>
            observer_remote(std::move(observer));
        observer_remote->DidRelease(std::move(result));
      });
}

void MockSmartCardContextFactory::ExpectReleaseAndSaveObserver(
    base::test::TestFuture<
        mojo::PendingRemote<device::mojom::SmartCardContextReleaseObserver>>&
        observer_future) {
  EXPECT_CALL(*this, Release(_))
      .WillOnce(base::test::InvokeFuture(observer_future));
}

void MockSmartCardContextFactory::ClearContextReceivers() {
  context_receivers_.Clear();
}

}  // namespace content
