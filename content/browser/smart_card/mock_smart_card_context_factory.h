// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_SMART_CARD_MOCK_SMART_CARD_CONTEXT_FACTORY_H_
#define CONTENT_BROWSER_SMART_CARD_MOCK_SMART_CARD_CONTEXT_FACTORY_H_

#include "base/test/test_future.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "services/device/public/mojom/smart_card.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"

namespace content {

class MockSmartCardContextFactory
    : public device::mojom::SmartCardContextFactory,
      public device::mojom::SmartCardContext {
 public:
  MockSmartCardContextFactory();
  ~MockSmartCardContextFactory() override;

  mojo::PendingRemote<device::mojom::SmartCardContextFactory> GetRemote();

  // `device::mojom::SmartCardContextFactory` overrides:
  MOCK_METHOD(void, CreateContext, (CreateContextCallback), (override));

  // `device::mojom::SmartCardContext` overrides:
  MOCK_METHOD(void, ListReaders, (ListReadersCallback callback), (override));
  MOCK_METHOD(
      void,
      GetStatusChange,
      (base::TimeDelta timeout,
       std::vector<device::mojom::SmartCardReaderStateInPtr> reader_states,
       GetStatusChangeCallback callback),
      (override));
  MOCK_METHOD(void, Cancel, (CancelCallback callback), (override));
  MOCK_METHOD(void,
              Connect,
              (const std::string& reader,
               device::mojom::SmartCardShareMode share_mode,
               device::mojom::SmartCardProtocolsPtr preferred_protocols,
               ConnectCallback callback),
              (override));
  MOCK_METHOD(void,
              Release,
              (mojo::PendingRemote<
                  device::mojom::SmartCardContextReleaseObserver> observer),
              (override));

  MOCK_METHOD(void, ContextDisconnected, ());

  // Expect a Connect(`reader`, kShared, kT1) call.
  // A pending remote for the given `connection_receiver` will be passed to
  // the call result on success.
  void ExpectConnectSharedT1(
      const std::string& reader,
      mojo::Receiver<device::mojom::SmartCardConnection>& connection_receiver);

  // Expect a Connect("Fake reader", kShared, kT1) call.
  // A pending remote for the given `connection_receiver` will be passed to
  // the call result on success.
  void ExpectConnectFakeReaderSharedT1(
      mojo::Receiver<device::mojom::SmartCardConnection>& connection_receiver);

  // Expect a ListReaders() call. Will return `readers`.
  void ExpectListReaders(std::vector<std::string> readers);
  void ExpectListReadersError(device::mojom::SmartCardError error);

  void ExpectCreateContextError(device::mojom::SmartCardError error);

  // Expect a Release() call. Closes the context's pipe immediately and notifies
  // the observer with `result`.
  void ExpectRelease(device::mojom::SmartCardResultPtr result =
                         device::mojom::SmartCardResult::NewSuccess(
                             device::mojom::SmartCardSuccess::kOk));

  // Expect a Release() call. Saves its observer in `observer_future` and keeps
  // the context's pipe open.
  void ExpectReleaseAndSaveObserver(
      base::test::TestFuture<
          mojo::PendingRemote<device::mojom::SmartCardContextReleaseObserver>>&
          observer_future);

  void ClearContextReceivers();

 private:
  mojo::ReceiverSet<device::mojom::SmartCardContextFactory> receivers_;
  mojo::ReceiverSet<device::mojom::SmartCardContext> context_receivers_;
};

}  // namespace content

#endif  // CONTENT_BROWSER_SMART_CARD_MOCK_SMART_CARD_CONTEXT_FACTORY_H_
