// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/smart_card/smart_card_service.h"

#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/self_deleting.h"
#include "base/observer_list.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/test_future.h"
#include "content/browser/smart_card/mock_smart_card_context_factory.h"
#include "content/browser/smart_card/smart_card_histograms.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/smart_card_delegate.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/device/public/mojom/smart_card.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/smart_card/smart_card.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content {

namespace {

using base::test::TestFuture;
using device::mojom::SmartCardConnection;
using device::mojom::SmartCardConnectionState;
using device::mojom::SmartCardConnectResult;
using device::mojom::SmartCardConnectResultPtr;
using device::mojom::SmartCardConnectSuccess;
using device::mojom::SmartCardContext;
using device::mojom::SmartCardContextReleaseObserver;
using device::mojom::SmartCardCreateContextResultPtr;
using device::mojom::SmartCardDisposition;
using device::mojom::SmartCardError;
using device::mojom::SmartCardListReadersResultPtr;
using device::mojom::SmartCardProtocol;
using device::mojom::SmartCardProtocols;
using device::mojom::SmartCardResult;
using device::mojom::SmartCardResultPtr;
using device::mojom::SmartCardShareMode;
using device::mojom::SmartCardStatus;
using device::mojom::SmartCardStatusResult;
using device::mojom::SmartCardStatusResultPtr;
using device::mojom::SmartCardSuccess;
using device::mojom::SmartCardTransaction;
using device::mojom::SmartCardTransactionResult;
using device::mojom::SmartCardTransactionResultPtr;
using testing::_;
using testing::NiceMock;
using testing::Return;
using testing::StrictMock;

constexpr char kTestUrl[] = "https://example.com/";
constexpr char kReaderA[] = "Reader A";
constexpr char kReaderB[] = "Reader B";

class MockSmartCardConnection : public SmartCardConnection {
 public:
  MOCK_METHOD(void,
              Disconnect,
              (SmartCardDisposition disposition, DisconnectCallback callback),
              (override));
  MOCK_METHOD(void,
              Transmit,
              (SmartCardProtocol protocol,
               const std::vector<uint8_t>& data,
               TransmitCallback callback),
              (override));
  MOCK_METHOD(void,
              Control,
              (uint32_t control_code,
               const std::vector<uint8_t>& data,
               ControlCallback callback),
              (override));
  MOCK_METHOD(void,
              GetAttrib,
              (uint32_t id, GetAttribCallback callback),
              (override));
  MOCK_METHOD(void,
              SetAttrib,
              (uint32_t id,
               const std::vector<uint8_t>& data,
               SetAttribCallback callback),
              (override));
  MOCK_METHOD(void, Status, (StatusCallback callback), (override));
  MOCK_METHOD(void,
              BeginTransaction,
              (BeginTransactionCallback callback),
              (override));
};

class MockSmartCardTransaction : public SmartCardTransaction {
 public:
  MOCK_METHOD(void,
              EndTransaction,
              (SmartCardDisposition disposition,
               EndTransactionCallback callback),
              (override));
};

class MockSmartCardDelegate : public SmartCardDelegate {
 public:
  MOCK_METHOD(mojo::PendingRemote<device::mojom::SmartCardContextFactory>,
              GetSmartCardContextFactory,
              (RenderFrameHost & render_frame_host),
              (override));
  MOCK_METHOD(bool,
              IsPermissionBlocked,
              (RenderFrameHost & render_frame_host),
              (override));
  MOCK_METHOD(bool,
              HasReaderPermission,
              (RenderFrameHost & render_frame_host,
               const std::string& reader_name),
              (override));
  MOCK_METHOD(void,
              RequestReaderPermission,
              (RenderFrameHost & render_frame_host,
               const std::string& reader_name,
               RequestReaderPermissionCallback callback),
              (override));
  MOCK_METHOD(void,
              NotifyConnectionUsed,
              (RenderFrameHost & render_frame_host),
              (override));
  MOCK_METHOD(void,
              NotifyLastConnectionLost,
              (RenderFrameHost & render_frame_host),
              (override));
  MOCK_METHOD(void,
              AddObserver,
              (RenderFrameHost & render_frame_host,
               PermissionObserver* observer),
              (override));
  MOCK_METHOD(void,
              RemoveObserver,
              (RenderFrameHost & render_frame_host,
               PermissionObserver* observer),
              (override));
  MOCK_METHOD(void,
              SetEmulationFactory,
              (GlobalRenderFrameHostId frame_id,
               base::RepeatingCallback<mojo::PendingRemote<
                   device::mojom::SmartCardContextFactory>()> factory_getter),
              (override));
  MOCK_METHOD(void,
              ClearEmulationFactory,
              (GlobalRenderFrameHostId frame_id),
              (override));

  void TrackObservers() {
    ON_CALL(*this, AddObserver)
        .WillByDefault([this](RenderFrameHost&, PermissionObserver* observer) {
          observers_.AddObserver(observer);
        });
    ON_CALL(*this, RemoveObserver)
        .WillByDefault([this](RenderFrameHost&, PermissionObserver* observer) {
          observers_.RemoveObserver(observer);
        });
  }

  void RemoveTrackedObserver(PermissionObserver* observer) {
    observers_.RemoveObserver(observer);
  }

  void NotifyPermissionRevoked(const url::Origin& origin) {
    observers_.Notify(&PermissionObserver::OnPermissionRevoked, origin);
  }

 private:
  base::ObserverList<PermissionObserver> observers_;
};

class SmartCardTestContentBrowserClient : public ContentBrowserClient {
 public:
  explicit SmartCardTestContentBrowserClient(SmartCardDelegate* delegate)
      : delegate_(delegate) {}
  ~SmartCardTestContentBrowserClient() override = default;

  SmartCardDelegate* GetSmartCardDelegate() override { return delegate_; }

 private:
  raw_ptr<SmartCardDelegate> delegate_;
};

class SmartCardServiceTest : public RenderViewHostTestHarness {
 public:
  void SetUp() override {
    RenderViewHostTestHarness::SetUp();
    NavigateAndCommit(GURL(kTestUrl));

    delegate_.TrackObservers();
    ON_CALL(delegate_, IsPermissionBlocked).WillByDefault(Return(false));

    base::MakeSelfDeleting<SmartCardService>(
        *main_rfh(), service_.BindNewPipeAndPassReceiver(),
        mock_context_factory_.GetRemote());
  }

  url::Origin test_origin() const {
    return url::Origin::Create(GURL(kTestUrl));
  }

  mojo::Remote<SmartCardContext> CreateContext() {
    TestFuture<SmartCardCreateContextResultPtr> future;
    service_->CreateContext(future.GetCallback());
    SmartCardCreateContextResultPtr result = future.Take();
    EXPECT_TRUE(result->is_context());
    return mojo::Remote<SmartCardContext>(std::move(result->get_context()));
  }

  void Connect(SmartCardContext& context,
               const std::string& reader,
               SmartCardContext::ConnectCallback callback) {
    auto protocols = SmartCardProtocols::New();
    protocols->t1 = true;
    context.Connect(reader, SmartCardShareMode::kShared, std::move(protocols),
                    std::move(callback));
  }

  void ExpectBackendConnect(
      const std::string& expected_reader,
      base::OnceCallback<void(SmartCardContext::ConnectCallback)> handler) {
    EXPECT_CALL(mock_context_factory_,
                Connect(expected_reader, SmartCardShareMode::kShared, _, _))
        .WillOnce([handler = std::move(handler)](
                      const std::string&, SmartCardShareMode,
                      device::mojom::SmartCardProtocolsPtr,
                      SmartCardContext::ConnectCallback callback) mutable {
          std::move(handler).Run(std::move(callback));
        });
  }

  mojo::Remote<SmartCardConnection> ConnectReader(
      SmartCardContext& context,
      const std::string& reader,
      mojo::Receiver<SmartCardConnection>& connection_receiver) {
    EXPECT_CALL(delegate_, HasReaderPermission(_, reader))
        .WillOnce(Return(true));
    ExpectBackendConnect(
        reader,
        base::BindOnce(
            [](mojo::Receiver<SmartCardConnection>* receiver,
               SmartCardContext::ConnectCallback callback) {
              std::move(callback).Run(SmartCardConnectResult::NewSuccess(
                  SmartCardConnectSuccess::New(
                      receiver->BindNewPipeAndPassRemote(),
                      SmartCardProtocol::kT1)));
            },
            &connection_receiver));

    TestFuture<SmartCardConnectResultPtr> future;
    Connect(context, reader, future.GetCallback());
    SmartCardConnectResultPtr result = future.Take();
    EXPECT_TRUE(result->is_success());
    return mojo::Remote<SmartCardConnection>(
        std::move(result->get_success()->connection));
  }

  mojo::AssociatedRemote<SmartCardTransaction> BeginTransaction(
      SmartCardConnection& connection,
      MockSmartCardConnection& mock_connection,
      mojo::AssociatedReceiver<SmartCardTransaction>& transaction_receiver) {
    EXPECT_CALL(mock_connection, BeginTransaction(_))
        .WillOnce([&transaction_receiver](
                      SmartCardConnection::BeginTransactionCallback callback) {
          std::move(callback).Run(SmartCardTransactionResult::NewTransaction(
              transaction_receiver.BindNewEndpointAndPassRemote()));
        });
    TestFuture<SmartCardTransactionResultPtr> future;
    connection.BeginTransaction(future.GetCallback());
    SmartCardTransactionResultPtr result = future.Take();
    EXPECT_TRUE(result->is_transaction());
    return mojo::AssociatedRemote<SmartCardTransaction>(
        std::move(result->get_transaction()));
  }

  void VerifyConnectionUsable(SmartCardConnection& connection,
                              MockSmartCardConnection& mock_connection,
                              const std::string& reader) {
    EXPECT_CALL(mock_connection, Status(_))
        .WillOnce([reader](SmartCardConnection::StatusCallback callback) {
          std::move(callback).Run(
              SmartCardStatusResult::NewStatus(SmartCardStatus::New(
                  reader, SmartCardConnectionState::kSpecific,
                  SmartCardProtocol::kT1, std::vector<uint8_t>{})));
        });
    TestFuture<SmartCardStatusResultPtr> future;
    connection.Status(future.GetCallback());
    SmartCardStatusResultPtr result = future.Take();
    ASSERT_TRUE(result->is_status());
    EXPECT_EQ(result->get_status()->reader_name, reader);
  }

 protected:
  NiceMock<MockSmartCardContextFactory> mock_context_factory_;
  NiceMock<MockSmartCardDelegate> delegate_;
  SmartCardTestContentBrowserClient browser_client_{&delegate_};
  ScopedContentBrowserClientSetting browser_client_setting_{&browser_client_};
  mojo::Remote<blink::mojom::SmartCardService> service_;
  base::HistogramTester histogram_tester_;
};

TEST_F(SmartCardServiceTest, PermissionRevokedDuringInFlightConnect) {
  mojo::Remote<SmartCardContext> context = CreateContext();

  EXPECT_CALL(delegate_, HasReaderPermission(_, kReaderA))
      .WillOnce(Return(true));
  TestFuture<SmartCardContext::ConnectCallback> backend_connect_cb;
  ExpectBackendConnect(kReaderA, backend_connect_cb.GetCallback());

  TestFuture<SmartCardConnectResultPtr> connect_result;
  Connect(*context, kReaderA, connect_result.GetCallback());
  ASSERT_TRUE(backend_connect_cb.Wait());

  EXPECT_CALL(delegate_, HasReaderPermission(_, kReaderA))
      .WillOnce(Return(false));
  EXPECT_CALL(delegate_, NotifyConnectionUsed).Times(0);
  EXPECT_CALL(delegate_, NotifyLastConnectionLost).Times(0);
  delegate_.NotifyPermissionRevoked(test_origin());

  MockSmartCardConnection mock_connection;
  mojo::Receiver<SmartCardConnection> connection_receiver(&mock_connection);
  mojo::PendingRemote<SmartCardConnection> pending_connection =
      connection_receiver.BindNewPipeAndPassRemote();
  TestFuture<void> backend_disconnected;
  connection_receiver.set_disconnect_handler(
      backend_disconnected.GetCallback());

  backend_connect_cb.Take().Run(
      SmartCardConnectResult::NewSuccess(SmartCardConnectSuccess::New(
          std::move(pending_connection), SmartCardProtocol::kT1)));

  SmartCardConnectResultPtr result = connect_result.Take();
  ASSERT_TRUE(result->is_error());
  EXPECT_EQ(result->get_error(), SmartCardError::kPermissionDenied);
  EXPECT_TRUE(backend_disconnected.Wait());
  histogram_tester_.ExpectTotalCount("SmartCard.ConnectionClosedReason", 0);
}

TEST_F(SmartCardServiceTest,
       PermissionRevokedDuringInFlightConnectAfterPrompt) {
  mojo::Remote<SmartCardContext> context = CreateContext();

  mock_context_factory_.ExpectListReaders({kReaderA});
  TestFuture<SmartCardListReadersResultPtr> list_future;
  context->ListReaders(list_future.GetCallback());
  ASSERT_TRUE(list_future.Take()->is_readers());

  EXPECT_CALL(delegate_, HasReaderPermission(_, kReaderA))
      .WillOnce(Return(false));
  EXPECT_CALL(delegate_, RequestReaderPermission(_, kReaderA, _))
      .WillOnce([](RenderFrameHost&, const std::string&,
                   SmartCardDelegate::RequestReaderPermissionCallback cb) {
        std::move(cb).Run(true);
      });
  TestFuture<SmartCardContext::ConnectCallback> backend_connect_cb;
  ExpectBackendConnect(kReaderA, backend_connect_cb.GetCallback());

  TestFuture<SmartCardConnectResultPtr> connect_result;
  Connect(*context, kReaderA, connect_result.GetCallback());
  ASSERT_TRUE(backend_connect_cb.Wait());

  EXPECT_CALL(delegate_, HasReaderPermission(_, kReaderA))
      .WillOnce(Return(false));
  EXPECT_CALL(delegate_, NotifyConnectionUsed).Times(0);
  EXPECT_CALL(delegate_, NotifyLastConnectionLost).Times(0);
  delegate_.NotifyPermissionRevoked(test_origin());

  MockSmartCardConnection mock_connection;
  mojo::Receiver<SmartCardConnection> connection_receiver(&mock_connection);
  mojo::PendingRemote<SmartCardConnection> pending_connection =
      connection_receiver.BindNewPipeAndPassRemote();
  TestFuture<void> backend_disconnected;
  connection_receiver.set_disconnect_handler(
      backend_disconnected.GetCallback());

  backend_connect_cb.Take().Run(
      SmartCardConnectResult::NewSuccess(SmartCardConnectSuccess::New(
          std::move(pending_connection), SmartCardProtocol::kT1)));

  SmartCardConnectResultPtr result = connect_result.Take();
  ASSERT_TRUE(result->is_error());
  EXPECT_EQ(result->get_error(), SmartCardError::kPermissionDenied);
  EXPECT_TRUE(backend_disconnected.Wait());
  histogram_tester_.ExpectTotalCount("SmartCard.ConnectionClosedReason", 0);
}

TEST_F(SmartCardServiceTest, NoRevocationDoesNotRecheckPermissionOnConnect) {
  mojo::Remote<SmartCardContext> context = CreateContext();

  // HasReaderPermission must only be called once (before forwarding Connect),
  // so transient focus loss while Connect is in flight does not reject it.
  EXPECT_CALL(delegate_, HasReaderPermission(_, kReaderA))
      .WillOnce(Return(true));
  EXPECT_CALL(delegate_, NotifyConnectionUsed).Times(1);

  MockSmartCardConnection mock_connection;
  mojo::Receiver<SmartCardConnection> connection_receiver(&mock_connection);
  ExpectBackendConnect(
      kReaderA,
      base::BindOnce(
          [](mojo::Receiver<SmartCardConnection>* receiver,
             SmartCardContext::ConnectCallback callback) {
            std::move(callback).Run(
                SmartCardConnectResult::NewSuccess(SmartCardConnectSuccess::New(
                    receiver->BindNewPipeAndPassRemote(),
                    SmartCardProtocol::kT1)));
          },
          &connection_receiver));

  TestFuture<SmartCardConnectResultPtr> connect_result;
  Connect(*context, kReaderA, connect_result.GetCallback());
  ASSERT_TRUE(connect_result.Take()->is_success());
}

TEST_F(SmartCardServiceTest, OtherReaderRevokedDuringInFlightConnectSucceeds) {
  mojo::Remote<SmartCardContext> context = CreateContext();

  EXPECT_CALL(delegate_, HasReaderPermission(_, kReaderA))
      .WillOnce(Return(true));
  TestFuture<SmartCardContext::ConnectCallback> backend_connect_cb;
  ExpectBackendConnect(kReaderA, backend_connect_cb.GetCallback());

  TestFuture<SmartCardConnectResultPtr> connect_result;
  Connect(*context, kReaderA, connect_result.GetCallback());
  ASSERT_TRUE(backend_connect_cb.Wait());

  // Another reader's permission was revoked, but kReaderA still has permission.
  EXPECT_CALL(delegate_, HasReaderPermission(_, kReaderA))
      .WillOnce(Return(true));
  EXPECT_CALL(delegate_, NotifyConnectionUsed).Times(1);
  delegate_.NotifyPermissionRevoked(test_origin());

  MockSmartCardConnection mock_connection;
  mojo::Receiver<SmartCardConnection> connection_receiver(&mock_connection);
  backend_connect_cb.Take().Run(
      SmartCardConnectResult::NewSuccess(SmartCardConnectSuccess::New(
          connection_receiver.BindNewPipeAndPassRemote(),
          SmartCardProtocol::kT1)));

  EXPECT_TRUE(connect_result.Take()->is_success());
}

TEST_F(SmartCardServiceTest, PermissionRevokedWithActiveTransaction) {
  mojo::Remote<SmartCardContext> context = CreateContext();
  MockSmartCardConnection mock_connection;
  mojo::Receiver<SmartCardConnection> connection_receiver(&mock_connection);
  mojo::Remote<SmartCardConnection> connection =
      ConnectReader(*context, kReaderA, connection_receiver);

  MockSmartCardTransaction mock_transaction;
  mojo::AssociatedReceiver<SmartCardTransaction> transaction_receiver(
      &mock_transaction);
  mojo::AssociatedRemote<SmartCardTransaction> transaction =
      BeginTransaction(*connection, mock_connection, transaction_receiver);

  TestFuture<void> renderer_connection_disconnected;
  connection.set_disconnect_handler(
      renderer_connection_disconnected.GetCallback());
  TestFuture<void> renderer_transaction_disconnected;
  transaction.set_disconnect_handler(
      renderer_transaction_disconnected.GetCallback());
  TestFuture<void> backend_connection_disconnected;
  connection_receiver.set_disconnect_handler(
      backend_connection_disconnected.GetCallback());
  TestFuture<void> backend_transaction_disconnected;
  transaction_receiver.set_disconnect_handler(
      backend_transaction_disconnected.GetCallback());

  EXPECT_CALL(delegate_, HasReaderPermission(_, kReaderA))
      .WillOnce(Return(false));
  EXPECT_CALL(delegate_, NotifyLastConnectionLost).Times(1);

  delegate_.NotifyPermissionRevoked(test_origin());

  EXPECT_TRUE(renderer_transaction_disconnected.Wait());
  EXPECT_TRUE(renderer_connection_disconnected.Wait());
  EXPECT_TRUE(backend_transaction_disconnected.Wait());
  EXPECT_TRUE(backend_connection_disconnected.Wait());
  histogram_tester_.ExpectUniqueSample(
      "SmartCard.ConnectionClosedReason",
      SmartCardConnectionClosedReason::
          kSmartCardConnectionClosedPermissionRevoked,
      1);
}

TEST_F(SmartCardServiceTest, PartialPermissionRevocationKeepsPermittedReader) {
  mojo::Remote<SmartCardContext> context = CreateContext();
  MockSmartCardConnection mock_connection_a;
  mojo::Receiver<SmartCardConnection> receiver_a(&mock_connection_a);
  mojo::Remote<SmartCardConnection> connection_a =
      ConnectReader(*context, kReaderA, receiver_a);

  MockSmartCardConnection mock_connection_b;
  mojo::Receiver<SmartCardConnection> receiver_b(&mock_connection_b);
  mojo::Remote<SmartCardConnection> connection_b =
      ConnectReader(*context, kReaderB, receiver_b);

  TestFuture<void> conn_a_disconnected;
  connection_a.set_disconnect_handler(conn_a_disconnected.GetCallback());
  TestFuture<void> recv_a_disconnected;
  receiver_a.set_disconnect_handler(recv_a_disconnected.GetCallback());

  EXPECT_CALL(delegate_, HasReaderPermission(_, kReaderA))
      .WillOnce(Return(false));
  EXPECT_CALL(delegate_, HasReaderPermission(_, kReaderB))
      .WillOnce(Return(true));
  EXPECT_CALL(delegate_, NotifyLastConnectionLost).Times(0);

  delegate_.NotifyPermissionRevoked(test_origin());

  EXPECT_TRUE(conn_a_disconnected.Wait());
  EXPECT_TRUE(recv_a_disconnected.Wait());
  histogram_tester_.ExpectUniqueSample(
      "SmartCard.ConnectionClosedReason",
      SmartCardConnectionClosedReason::
          kSmartCardConnectionClosedPermissionRevoked,
      1);

  EXPECT_CALL(delegate_, NotifyConnectionUsed).Times(1);
  VerifyConnectionUsable(*connection_b, mock_connection_b, kReaderB);
  testing::Mock::VerifyAndClearExpectations(&delegate_);
}

TEST_F(SmartCardServiceTest, MultiContextNotifyLastConnectionLost) {
  mojo::Remote<SmartCardContext> context1 = CreateContext();
  mojo::Remote<SmartCardContext> context2 = CreateContext();

  MockSmartCardConnection mock_conn1;
  mojo::Receiver<SmartCardConnection> recv1(&mock_conn1);
  mojo::Remote<SmartCardConnection> conn1 =
      ConnectReader(*context1, kReaderA, recv1);

  MockSmartCardConnection mock_conn2;
  mojo::Receiver<SmartCardConnection> recv2(&mock_conn2);
  mojo::Remote<SmartCardConnection> conn2 =
      ConnectReader(*context2, kReaderB, recv2);

  TestFuture<void> recv1_disconnected;
  recv1.set_disconnect_handler(recv1_disconnected.GetCallback());
  EXPECT_CALL(delegate_, NotifyLastConnectionLost).Times(0);

  conn1.reset();
  EXPECT_TRUE(recv1_disconnected.Wait());
  testing::Mock::VerifyAndClearExpectations(&delegate_);

  TestFuture<void> last_connection_lost;
  EXPECT_CALL(delegate_, NotifyLastConnectionLost)
      .WillOnce([&last_connection_lost] { last_connection_lost.SetValue(); });

  conn2.reset();
  EXPECT_TRUE(last_connection_lost.Wait());
  histogram_tester_.ExpectUniqueSample(
      "SmartCard.ConnectionClosedReason",
      SmartCardConnectionClosedReason::kSmartCardConnectionClosedDisconnect, 2);
}

TEST_F(SmartCardServiceTest, BackendConnectErrorDoesNotNotifyOrRecord) {
  mojo::Remote<SmartCardContext> context = CreateContext();

  EXPECT_CALL(delegate_, HasReaderPermission(_, kReaderA))
      .WillOnce(Return(true));
  EXPECT_CALL(delegate_, NotifyConnectionUsed).Times(0);
  EXPECT_CALL(delegate_, NotifyLastConnectionLost).Times(0);
  ExpectBackendConnect(
      kReaderA, base::BindOnce([](SmartCardContext::ConnectCallback callback) {
        std::move(callback).Run(
            SmartCardConnectResult::NewError(SmartCardError::kNoSmartcard));
      }));

  TestFuture<SmartCardConnectResultPtr> future;
  Connect(*context, kReaderA, future.GetCallback());
  SmartCardConnectResultPtr result = future.Take();
  ASSERT_TRUE(result->is_error());
  EXPECT_EQ(result->get_error(), SmartCardError::kNoSmartcard);
  histogram_tester_.ExpectTotalCount("SmartCard.ConnectionClosedReason", 0);
}

TEST_F(SmartCardServiceTest, BackendDisconnectErrorKeepsConnectionUsable) {
  mojo::Remote<SmartCardContext> context = CreateContext();
  MockSmartCardConnection mock_connection;
  mojo::Receiver<SmartCardConnection> connection_receiver(&mock_connection);
  mojo::Remote<SmartCardConnection> connection =
      ConnectReader(*context, kReaderA, connection_receiver);

  EXPECT_CALL(delegate_, NotifyLastConnectionLost).Times(0);
  EXPECT_CALL(mock_connection, Disconnect(SmartCardDisposition::kLeave, _))
      .WillOnce([](SmartCardDisposition,
                   SmartCardConnection::DisconnectCallback callback) {
        std::move(callback).Run(
            SmartCardResult::NewError(SmartCardError::kRemovedCard));
      });

  TestFuture<SmartCardResultPtr> disconnect_future;
  connection->Disconnect(SmartCardDisposition::kLeave,
                         disconnect_future.GetCallback());
  SmartCardResultPtr disconnect_result = disconnect_future.Take();
  ASSERT_TRUE(disconnect_result->is_error());
  EXPECT_EQ(disconnect_result->get_error(), SmartCardError::kRemovedCard);

  EXPECT_TRUE(connection.is_connected());
  VerifyConnectionUsable(*connection, mock_connection, kReaderA);
  histogram_tester_.ExpectTotalCount("SmartCard.ConnectionClosedReason", 0);
  testing::Mock::VerifyAndClearExpectations(&delegate_);
}

TEST_F(SmartCardServiceTest, ContextReceiverDisconnectClosesOpenConnections) {
  mojo::Remote<SmartCardContext> context = CreateContext();

  MockSmartCardConnection mock_conn1;
  mojo::Receiver<SmartCardConnection> recv1(&mock_conn1);
  mojo::Remote<SmartCardConnection> conn1 =
      ConnectReader(*context, kReaderA, recv1);

  MockSmartCardConnection mock_conn2;
  mojo::Receiver<SmartCardConnection> recv2(&mock_conn2);
  mojo::Remote<SmartCardConnection> conn2 =
      ConnectReader(*context, kReaderB, recv2);

  TestFuture<void> conn1_disconnected;
  conn1.set_disconnect_handler(conn1_disconnected.GetCallback());
  TestFuture<void> conn2_disconnected;
  conn2.set_disconnect_handler(conn2_disconnected.GetCallback());
  TestFuture<void> recv1_disconnected;
  recv1.set_disconnect_handler(recv1_disconnected.GetCallback());
  TestFuture<void> recv2_disconnected;
  recv2.set_disconnect_handler(recv2_disconnected.GetCallback());
  TestFuture<void> last_connection_lost;
  EXPECT_CALL(delegate_, NotifyLastConnectionLost)
      .WillOnce([&last_connection_lost] { last_connection_lost.SetValue(); });

  context.reset();

  EXPECT_TRUE(conn1_disconnected.Wait());
  EXPECT_TRUE(conn2_disconnected.Wait());
  EXPECT_TRUE(recv1_disconnected.Wait());
  EXPECT_TRUE(recv2_disconnected.Wait());
  EXPECT_TRUE(last_connection_lost.Wait());
  histogram_tester_.ExpectUniqueSample(
      "SmartCard.ConnectionClosedReason",
      SmartCardConnectionClosedReason::kSmartCardConnectionClosedDisconnect, 2);
}

TEST_F(SmartCardServiceTest,
       TransactionDisconnectPropagatesFromBackendToRenderer) {
  mojo::Remote<SmartCardContext> context = CreateContext();
  MockSmartCardConnection mock_connection;
  mojo::Receiver<SmartCardConnection> connection_receiver(&mock_connection);
  mojo::Remote<SmartCardConnection> connection =
      ConnectReader(*context, kReaderA, connection_receiver);

  MockSmartCardTransaction mock_transaction;
  mojo::AssociatedReceiver<SmartCardTransaction> transaction_receiver(
      &mock_transaction);
  mojo::AssociatedRemote<SmartCardTransaction> transaction =
      BeginTransaction(*connection, mock_connection, transaction_receiver);

  TestFuture<void> renderer_tx_disconnected;
  transaction.set_disconnect_handler(renderer_tx_disconnected.GetCallback());

  transaction_receiver.reset();
  EXPECT_TRUE(renderer_tx_disconnected.Wait());

  VerifyConnectionUsable(*connection, mock_connection, kReaderA);
}

TEST_F(SmartCardServiceTest,
       TransactionDisconnectPropagatesFromRendererToBackend) {
  mojo::Remote<SmartCardContext> context = CreateContext();
  MockSmartCardConnection mock_connection;
  mojo::Receiver<SmartCardConnection> connection_receiver(&mock_connection);
  mojo::Remote<SmartCardConnection> connection =
      ConnectReader(*context, kReaderA, connection_receiver);

  MockSmartCardTransaction mock_transaction;
  mojo::AssociatedReceiver<SmartCardTransaction> transaction_receiver(
      &mock_transaction);
  mojo::AssociatedRemote<SmartCardTransaction> transaction =
      BeginTransaction(*connection, mock_connection, transaction_receiver);

  TestFuture<void> backend_tx_disconnected;
  transaction_receiver.set_disconnect_handler(
      backend_tx_disconnected.GetCallback());

  transaction.reset();
  EXPECT_TRUE(backend_tx_disconnected.Wait());

  VerifyConnectionUsable(*connection, mock_connection, kReaderA);
}

TEST_F(SmartCardServiceTest,
       ServiceDestructionNotifiesLastConnectionLostWhenConnectionOpen) {
  mojo::Remote<SmartCardContext> context = CreateContext();
  MockSmartCardConnection mock_connection;
  mojo::Receiver<SmartCardConnection> connection_receiver(&mock_connection);
  mojo::Remote<SmartCardConnection> connection =
      ConnectReader(*context, kReaderA, connection_receiver);

  TestFuture<void> backend_disconnected;
  connection_receiver.set_disconnect_handler(
      backend_disconnected.GetCallback());
  TestFuture<void> renderer_disconnected;
  connection.set_disconnect_handler(renderer_disconnected.GetCallback());

  TestFuture<void> last_connection_lost;
  {
    testing::InSequence s;
    EXPECT_CALL(delegate_, RemoveObserver);
    EXPECT_CALL(delegate_, NotifyLastConnectionLost)
        .WillOnce([&last_connection_lost] { last_connection_lost.SetValue(); });
  }

  service_.reset();

  EXPECT_TRUE(last_connection_lost.Wait());
  EXPECT_TRUE(backend_disconnected.Wait());
  EXPECT_TRUE(renderer_disconnected.Wait());
}

TEST_F(SmartCardServiceTest,
       ServiceDestructionDoesNotNotifyWhenNoConnectionOpen) {
  mojo::Remote<SmartCardContext> context = CreateContext();

  TestFuture<void> observer_removed;
  EXPECT_CALL(delegate_, RemoveObserver)
      .WillOnce([this, &observer_removed](
                    RenderFrameHost&,
                    SmartCardDelegate::PermissionObserver* observer) {
        delegate_.RemoveTrackedObserver(observer);
        observer_removed.SetValue();
      });
  EXPECT_CALL(delegate_, NotifyLastConnectionLost).Times(0);

  service_.reset();

  EXPECT_TRUE(observer_removed.Wait());
}

class TestReleaseObserver : public SmartCardContextReleaseObserver {
 public:
  mojo::PendingRemote<SmartCardContextReleaseObserver>
  BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void DidRelease(SmartCardResultPtr result) override {
    result_future_.SetValue(std::move(result));
  }

  bool IsReady() const { return result_future_.IsReady(); }
  SmartCardResultPtr Take() { return result_future_.Take(); }

 private:
  mojo::Receiver<SmartCardContextReleaseObserver> receiver_{this};
  TestFuture<SmartCardResultPtr> result_future_;
};

TEST_F(SmartCardServiceTest, DisconnectThenReleaseDoesNotDuplicateDisconnect) {
  mojo::Remote<SmartCardContext> context = CreateContext();
  StrictMock<MockSmartCardConnection> mock_connection;
  mojo::Receiver<SmartCardConnection> connection_receiver(&mock_connection);
  mojo::Remote<SmartCardConnection> connection =
      ConnectReader(*context, kReaderA, connection_receiver);

  MockSmartCardTransaction mock_transaction;
  mojo::AssociatedReceiver<SmartCardTransaction> transaction_receiver(
      &mock_transaction);
  mojo::AssociatedRemote<SmartCardTransaction> transaction =
      BeginTransaction(*connection, mock_connection, transaction_receiver);

  TestFuture<void> renderer_connection_disconnected;
  connection.set_disconnect_handler(
      renderer_connection_disconnected.GetCallback());
  TestFuture<void> renderer_transaction_disconnected;
  transaction.set_disconnect_handler(
      renderer_transaction_disconnected.GetCallback());

  {
    testing::InSequence s;
    EXPECT_CALL(mock_connection, Disconnect(SmartCardDisposition::kEject, _))
        .WillOnce([](SmartCardDisposition,
                     SmartCardConnection::DisconnectCallback callback) {
          std::move(callback).Run(
              SmartCardResult::NewSuccess(SmartCardSuccess::kOk));
        });
    EXPECT_CALL(delegate_, NotifyLastConnectionLost).Times(1);
    mock_context_factory_.ExpectRelease();
  }

  TestFuture<SmartCardResultPtr> disconnect_future;
  connection->Disconnect(SmartCardDisposition::kEject,
                         disconnect_future.GetCallback());
  ASSERT_TRUE(disconnect_future.Take()->is_success());

  // Immediately release without closing the renderer connection or transaction
  // pipes. The connection is already torn down on Disconnect() success, so
  // Release() must not issue a second Disconnect().
  TestReleaseObserver release_observer;
  context->Release(release_observer.BindNewPipeAndPassRemote());
  EXPECT_TRUE(release_observer.Take()->is_success());
  EXPECT_TRUE(renderer_connection_disconnected.Wait());
  EXPECT_TRUE(renderer_transaction_disconnected.Wait());
  histogram_tester_.ExpectUniqueSample(
      "SmartCard.ConnectionClosedReason",
      SmartCardConnectionClosedReason::kSmartCardConnectionClosedDisconnect, 1);
}

TEST_F(SmartCardServiceTest, PipelinedDisconnectAndReleaseDoesNotCrash) {
  mojo::Remote<SmartCardContext> context = CreateContext();
  StrictMock<MockSmartCardConnection> mock_connection;
  mojo::Receiver<SmartCardConnection> connection_receiver(&mock_connection);
  mojo::Remote<SmartCardConnection> connection =
      ConnectReader(*context, kReaderA, connection_receiver);

  TestFuture<void> backend_disconnected;
  connection_receiver.set_disconnect_handler(
      backend_disconnected.GetCallback());

  TestFuture<SmartCardConnection::DisconnectCallback> first_disconnect_cb;
  TestFuture<SmartCardConnection::DisconnectCallback> release_disconnect_cb;
  testing::MockFunction<void()> before_release_disconnect_reply;

  {
    testing::InSequence s;
    EXPECT_CALL(mock_connection, Disconnect(SmartCardDisposition::kEject, _))
        .WillOnce([&first_disconnect_cb](
                      SmartCardDisposition,
                      SmartCardConnection::DisconnectCallback callback) {
          first_disconnect_cb.SetValue(std::move(callback));
        });
    EXPECT_CALL(mock_connection, Disconnect(SmartCardDisposition::kLeave, _))
        .WillOnce([&release_disconnect_cb](
                      SmartCardDisposition,
                      SmartCardConnection::DisconnectCallback callback) {
          release_disconnect_cb.SetValue(std::move(callback));
        });
    EXPECT_CALL(before_release_disconnect_reply, Call());
    EXPECT_CALL(delegate_, NotifyLastConnectionLost).Times(1);
    mock_context_factory_.ExpectRelease();
  }

  connection->Disconnect(SmartCardDisposition::kEject, base::DoNothing());
  ASSERT_TRUE(first_disconnect_cb.Wait());

  TestReleaseObserver release_observer;
  context->Release(release_observer.BindNewPipeAndPassRemote());
  ASSERT_TRUE(release_disconnect_cb.Wait());

  // Complete the pipelined Disconnect() while DisconnectForContextRelease() is
  // in flight. Because the renderer receiver is already unbound, this must not
  // destroy the wrapper or trigger Release() early.
  first_disconnect_cb.Take().Run(
      SmartCardResult::NewSuccess(SmartCardSuccess::kOk));
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_FALSE(release_observer.IsReady());
  EXPECT_FALSE(backend_disconnected.IsReady());

  before_release_disconnect_reply.Call();
  release_disconnect_cb.Take().Run(
      SmartCardResult::NewSuccess(SmartCardSuccess::kOk));

  EXPECT_TRUE(release_observer.Take()->is_success());
  EXPECT_TRUE(backend_disconnected.Wait());
  histogram_tester_.ExpectUniqueSample(
      "SmartCard.ConnectionClosedReason",
      SmartCardConnectionClosedReason::kSmartCardConnectionClosedDisconnect, 1);
}

}  // namespace

}  // namespace content
