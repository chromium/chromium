// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/smart_card/smart_card_service.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/containers/flat_map.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/smart_card/smart_card_histograms.h"
#include "content/public/browser/isolated_context_util.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/smart_card_delegate.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/device/public/mojom/smart_card.mojom.h"
#include "third_party/blink/public/common/features_generated.h"

namespace content {

using device::mojom::SmartCardConnectResult;
using device::mojom::SmartCardCreateContextResult;
using device::mojom::SmartCardError;

namespace {
SmartCardDelegate& GetSmartCardDelegate() {
  return CHECK_DEREF(GetContentClient()->browser()->GetSmartCardDelegate());
}
}  // namespace

// Wraps an associated SmartCardTransaction pipe between Blink and the backend.
class SmartCardService::TransactionWrapper
    : public device::mojom::SmartCardTransaction {
 public:
  TransactionWrapper(
      ConnectionWrapper& connection,
      mojo::PendingAssociatedReceiver<device::mojom::SmartCardTransaction>
          wrapper_receiver,
      mojo::PendingAssociatedRemote<device::mojom::SmartCardTransaction>
          backend_remote);

  TransactionWrapper(const TransactionWrapper&) = delete;
  TransactionWrapper& operator=(const TransactionWrapper&) = delete;
  ~TransactionWrapper() override = default;

  // Closes only the renderer-facing endpoint, leaving the backend transaction
  // intact until the parent connection disconnects it.
  void CloseReceiver() { receiver_.reset(); }

  bool is_active() const { return active_; }

  // device::mojom::SmartCardTransaction overrides:
  void EndTransaction(device::mojom::SmartCardDisposition disposition,
                      EndTransactionCallback callback) override {
    active_ = false;
    remote_->EndTransaction(disposition, std::move(callback));
  }

 private:
  void OnDisconnected();

  // Outlives `this`, which is owned by `connection_->transactions_`.
  const raw_ref<ConnectionWrapper> connection_;
  bool active_ = true;
  mojo::AssociatedRemote<device::mojom::SmartCardTransaction> remote_;
  // Destroyed before `remote_` so closing the receiver endpoint precedes
  // dropping any pending response callbacks.
  mojo::AssociatedReceiver<device::mojom::SmartCardTransaction> receiver_;
};

// Wraps a SmartCardConnection pipe between Blink and the backend so
// SmartCardService can track usage, record close reasons, and sever connections
// on permission revocation.
class SmartCardService::ConnectionWrapper
    : public device::mojom::SmartCardConnection {
 public:
  ConnectionWrapper(
      ContextWrapper& context,
      std::string reader_name,
      mojo::PendingReceiver<device::mojom::SmartCardConnection>
          wrapper_receiver,
      mojo::PendingRemote<device::mojom::SmartCardConnection> backend_remote);

  ConnectionWrapper(const ConnectionWrapper&) = delete;
  ConnectionWrapper& operator=(const ConnectionWrapper&) = delete;
  ~ConnectionWrapper() override = default;

  const std::string& reader_name() const { return reader_name_; }

  void RemoveTransaction(TransactionWrapper* transaction) {
    transactions_.erase(transaction);
  }

  // Closes the renderer-facing connection and transaction receivers while
  // keeping the backend pipes alive for DisconnectForContextRelease().
  void CloseReceiverForContextRelease() {
    const bool has_active_transaction = std::ranges::any_of(
        transactions_,
        [](const auto& transaction) { return transaction->is_active(); });
    release_disposition_ = has_active_transaction
                               ? device::mojom::SmartCardDisposition::kReset
                               : device::mojom::SmartCardDisposition::kLeave;
    for (const auto& transaction : transactions_) {
      transaction->CloseReceiver();
    }
    receiver_.reset();
  }

  void DisconnectForContextRelease(base::OnceClosure on_done) {
    CHECK(release_disposition_.has_value());
    // Disconnects while Disconnect() is in flight are handled by the
    // default-invoke callback below rather than OnDisconnected().
    remote_.set_disconnect_handler(base::DoNothing());
    remote_->Disconnect(*release_disposition_,
                        mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                            base::IgnoreArgs<device::mojom::SmartCardResultPtr>(
                                std::move(on_done)),
                            device::mojom::SmartCardResultPtr{}));
  }

  // device::mojom::SmartCardConnection overrides:
  void Disconnect(device::mojom::SmartCardDisposition disposition,
                  DisconnectCallback callback) override {
    NotifyConnectionUsed();
    remote_->Disconnect(
        disposition,
        base::BindOnce(&ConnectionWrapper::OnDisconnectResult,
                       weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
  }

  void Transmit(device::mojom::SmartCardProtocol protocol,
                const std::vector<uint8_t>& data,
                TransmitCallback callback) override {
    NotifyConnectionUsed();
    remote_->Transmit(protocol, data, std::move(callback));
  }

  void Control(uint32_t control_code,
               const std::vector<uint8_t>& data,
               ControlCallback callback) override {
    NotifyConnectionUsed();
    remote_->Control(control_code, data, std::move(callback));
  }

  void GetAttrib(uint32_t id, GetAttribCallback callback) override {
    NotifyConnectionUsed();
    remote_->GetAttrib(id, std::move(callback));
  }

  void SetAttrib(uint32_t id,
                 const std::vector<uint8_t>& data,
                 SetAttribCallback callback) override {
    NotifyConnectionUsed();
    remote_->SetAttrib(id, data, std::move(callback));
  }

  void Status(StatusCallback callback) override {
    NotifyConnectionUsed();
    remote_->Status(std::move(callback));
  }

  void BeginTransaction(BeginTransactionCallback callback) override {
    NotifyConnectionUsed();
    remote_->BeginTransaction(
        base::BindOnce(&ConnectionWrapper::OnBeginTransactionResult,
                       weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
  }

 private:
  void NotifyConnectionUsed();
  void OnDisconnected();
  void OnDisconnectResult(DisconnectCallback callback,
                          device::mojom::SmartCardResultPtr result);
  void OnBeginTransactionResult(
      BeginTransactionCallback callback,
      device::mojom::SmartCardTransactionResultPtr result) {
    if (!receiver_.is_bound()) {
      std::move(callback).Run(
          device::mojom::SmartCardTransactionResult::NewError(
              SmartCardError::kInvalidHandle));
      return;
    }

    if (result->is_error()) {
      std::move(callback).Run(std::move(result));
      return;
    }

    mojo::PendingAssociatedRemote<device::mojom::SmartCardTransaction>
        wrapper_remote;
    transactions_.insert(std::make_unique<TransactionWrapper>(
        *this, wrapper_remote.InitWithNewEndpointAndPassReceiver(),
        std::move(result->get_transaction())));
    result->set_transaction(std::move(wrapper_remote));

    std::move(callback).Run(std::move(result));
  }

  // Outlives `this`, which is owned by `context_->connections_`.
  const raw_ref<ContextWrapper> context_;
  const std::string reader_name_;
  std::optional<device::mojom::SmartCardDisposition> release_disposition_;
  mojo::Remote<device::mojom::SmartCardConnection> remote_;
  // Destroyed before `remote_` so closing the receiver endpoint precedes
  // dropping any pending response callbacks.
  mojo::Receiver<device::mojom::SmartCardConnection> receiver_;
  // Stored as a set rather than a single pointer because EndTransaction() does
  // not close the transaction pipe, so a client may open a new transaction
  // while a previously ended transaction pipe is still open.
  // Destroyed before `receiver_` so associated transaction endpoints detach
  // before the primary connection pipe closes.
  base::flat_set<std::unique_ptr<TransactionWrapper>, base::UniquePtrComparator>
      transactions_;
  base::WeakPtrFactory<ConnectionWrapper> weak_ptr_factory_{this};
};

// Wraps a platform SmartCardContext pipe to enforce reader permissions before
// forwarding calls from Blink and own its wrapped connections.
class SmartCardService::ContextWrapper
    : public device::mojom::SmartCardContext,
      public device::mojom::SmartCardContextReleaseObserver {
 public:
  ContextWrapper(
      SmartCardService& service,
      mojo::PendingReceiver<device::mojom::SmartCardContext> wrapper_receiver,
      mojo::PendingRemote<device::mojom::SmartCardContext> context_remote)
      : service_(service),
        remote_(std::move(context_remote)),
        receiver_(this, std::move(wrapper_receiver)) {
    // base::Unretained is safe because `receiver_` is owned by `this`.
    receiver_.set_disconnect_handler(base::BindOnce(
        &ContextWrapper::OnReceiverDisconnected, base::Unretained(this)));
  }

  ContextWrapper(const ContextWrapper&) = delete;
  ContextWrapper& operator=(const ContextWrapper&) = delete;
  ~ContextWrapper() override = default;

  SmartCardService& service() { return *service_; }

  void RemoveConnection(ConnectionWrapper* connection,
                        SmartCardConnectionClosedReason reason) {
    auto it =
        std::ranges::find_if(connections_, base::MatchesUniquePtr(connection));
    if (it == connections_.end()) {
      return;
    }
    // Destroy the connection (closing its backend remote) before notifying
    // observers so the pipe is already closed.
    connections_.erase(it);
    service_->OnConnectionClosed(reason);
  }

  void RevokeConnectionsWithoutPermission(
      SmartCardDelegate& delegate,
      base::flat_map<std::string, bool>& reader_permissions) {
    // `receiver_` is unbound only while releasing, and a releasing context
    // disconnects its connections itself in ReleaseNextConnectionOrContext().
    if (!receiver_.is_bound()) {
      return;
    }
    std::vector<ConnectionWrapper*> connections_to_remove;
    for (const auto& connection : connections_) {
      auto [it, inserted] =
          reader_permissions.try_emplace(connection->reader_name(), false);
      if (inserted) {
        it->second = delegate.HasReaderPermission(service_->render_frame_host(),
                                                  connection->reader_name());
      }
      if (!it->second) {
        connections_to_remove.push_back(connection.get());
      }
    }
    for (ConnectionWrapper* connection : connections_to_remove) {
      RemoveConnection(connection,
                       SmartCardConnectionClosedReason::
                           kSmartCardConnectionClosedPermissionRevoked);
    }
  }

  // device::mojom::SmartCardContext overrides:
  void ListReaders(ListReadersCallback callback) override {
    remote_->ListReaders(base::BindOnce(&ContextWrapper::OnListReadersResult,
                                        weak_ptr_factory_.GetWeakPtr(),
                                        std::move(callback)));
  }

  void GetStatusChange(
      base::TimeDelta timeout,
      std::vector<device::mojom::SmartCardReaderStateInPtr> reader_states,
      GetStatusChangeCallback callback) override {
    remote_->GetStatusChange(timeout, std::move(reader_states),
                             std::move(callback));
  }

  void Cancel(CancelCallback callback) override {
    remote_->Cancel(std::move(callback));
  }

  void Connect(const std::string& reader,
               device::mojom::SmartCardShareMode share_mode,
               device::mojom::SmartCardProtocolsPtr preferred_protocols,
               ConnectCallback callback) override {
    SmartCardDelegate& delegate = GetSmartCardDelegate();
    RenderFrameHost& render_frame_host = service_->render_frame_host();

    if (delegate.HasReaderPermission(render_frame_host, reader)) {
      ForwardConnect(reader, share_mode, std::move(preferred_protocols),
                     std::move(callback));
      return;
    }

    if (!service_->valid_reader_names_.contains(reader)) {
      // Avoid showing the user a string that comes directly from the
      // application.
      //
      // This will also block the case where an application asks to connect to a
      // reader without first checking whether it exists in the system (via
      // ListReaders). But no sane application should be doing this anyway.  If
      // this turns out to be a problem we will have to do a ListReaders() here
      // on our own before coming to a decision.
      std::move(callback).Run(
          SmartCardConnectResult::NewError(SmartCardError::kPermissionDenied));
      return;
    }

    delegate.RequestReaderPermission(
        render_frame_host, reader,
        base::BindOnce(&ContextWrapper::OnReaderPermissionResult,
                       weak_ptr_factory_.GetWeakPtr(), reader, share_mode,
                       std::move(preferred_protocols), std::move(callback)));
  }

  void Release(
      mojo::PendingRemote<device::mojom::SmartCardContextReleaseObserver>
          observer) override {
    // Close the context pipe immediately so no further methods can arrive.
    receiver_.reset();
    release_observer_.Bind(std::move(observer));

    for (auto& connection : connections_) {
      connection->CloseReceiverForContextRelease();
    }

    ReleaseNextConnectionOrContext();
  }

  // device::mojom::SmartCardContextReleaseObserver overrides:
  void DidRelease(device::mojom::SmartCardResultPtr result) override {
    backend_release_observer_.reset();
    release_observer_->DidRelease(std::move(result));
    service_->RemoveContextWrapper(this);
  }

 private:
  void ForwardConnect(const std::string& reader,
                      device::mojom::SmartCardShareMode share_mode,
                      device::mojom::SmartCardProtocolsPtr preferred_protocols,
                      ConnectCallback callback) {
    remote_->Connect(
        reader, share_mode, std::move(preferred_protocols),
        base::BindOnce(&ContextWrapper::OnConnectResult,
                       weak_ptr_factory_.GetWeakPtr(), reader,
                       service_->permission_revocation_generation(),
                       std::move(callback)));
  }

  void OnListReadersResult(
      ListReadersCallback callback,
      device::mojom::SmartCardListReadersResultPtr result) {
    if (result->is_readers()) {
      // Update our set of valid reader names.
      // Note that this is larger than the set of "currently available readers".
      for (const auto& reader : result->get_readers()) {
        service_->valid_reader_names_.insert(reader);
      }
    }

    // And finally forward the result to the original caller.
    std::move(callback).Run(std::move(result));
  }

  void OnReaderPermissionResult(
      const std::string& reader,
      device::mojom::SmartCardShareMode share_mode,
      device::mojom::SmartCardProtocolsPtr preferred_protocols,
      ConnectCallback callback,
      bool granted) {
    if (!receiver_.is_bound()) {
      std::move(callback).Run(
          SmartCardConnectResult::NewError(SmartCardError::kInvalidHandle));
      return;
    }

    if (!granted) {
      std::move(callback).Run(
          SmartCardConnectResult::NewError(SmartCardError::kPermissionDenied));
      return;
    }

    ForwardConnect(reader, share_mode, std::move(preferred_protocols),
                   std::move(callback));
  }

  void OnConnectResult(const std::string& reader,
                       uint64_t permission_revocation_generation,
                       ConnectCallback callback,
                       device::mojom::SmartCardConnectResultPtr result) {
    if (!receiver_.is_bound()) {
      std::move(callback).Run(
          SmartCardConnectResult::NewError(SmartCardError::kInvalidHandle));
      return;
    }

    if (result->is_error()) {
      std::move(callback).Run(std::move(result));
      return;
    }

    if (permission_revocation_generation !=
            service_->permission_revocation_generation() &&
        !GetSmartCardDelegate().HasReaderPermission(
            service_->render_frame_host(), reader)) {
      std::move(callback).Run(
          SmartCardConnectResult::NewError(SmartCardError::kPermissionDenied));
      return;
    }

    mojo::PendingRemote<device::mojom::SmartCardConnection> wrapper_remote;
    connections_.push_back(std::make_unique<ConnectionWrapper>(
        *this, reader, wrapper_remote.InitWithNewPipeAndPassReceiver(),
        std::move(result->get_success()->connection)));
    result->get_success()->connection = std::move(wrapper_remote);

    service_->OnConnectionCreated();
    std::move(callback).Run(std::move(result));
  }

  void ReleaseNextConnectionOrContext() {
    if (!connections_.empty()) {
      ConnectionWrapper* connection = connections_.front().get();
      connection->DisconnectForContextRelease(
          base::BindOnce(&ContextWrapper::OnConnectionDisconnectedForRelease,
                         weak_ptr_factory_.GetWeakPtr(), connection));
      return;
    }

    auto observer_remote = backend_release_observer_.BindNewPipeAndPassRemote();
    // base::Unretained is safe because `backend_release_observer_` is owned by
    // `this`.
    backend_release_observer_.set_disconnect_handler(
        base::BindOnce(&ContextWrapper::OnBackendReleaseObserverDisconnected,
                       base::Unretained(this)));
    remote_->Release(std::move(observer_remote));
  }

  void OnConnectionDisconnectedForRelease(ConnectionWrapper* connection) {
    RemoveConnection(
        connection,
        SmartCardConnectionClosedReason::kSmartCardConnectionClosedDisconnect);
    ReleaseNextConnectionOrContext();
  }

  void OnBackendReleaseObserverDisconnected() {
    DidRelease(
        device::mojom::SmartCardResult::NewError(SmartCardError::kNoService));
  }

  void OnReceiverDisconnected() {
    while (!connections_.empty()) {
      RemoveConnection(connections_.back().get(),
                       SmartCardConnectionClosedReason::
                           kSmartCardConnectionClosedDisconnect);
    }
    service_->RemoveContextWrapper(this);
  }

  // Outlives `this`, which is owned by `service_->context_wrappers_`.
  const raw_ref<SmartCardService> service_;
  // Intentionally has no disconnect handler so open connections outlive
  // backend context loss.
  mojo::Remote<device::mojom::SmartCardContext> remote_;
  // Destroyed before `remote_` so closing the receiver endpoint precedes
  // dropping any pending response callbacks.
  mojo::Receiver<device::mojom::SmartCardContext> receiver_;
  mojo::Remote<device::mojom::SmartCardContextReleaseObserver>
      release_observer_;
  mojo::Receiver<device::mojom::SmartCardContextReleaseObserver>
      backend_release_observer_{this};
  std::vector<std::unique_ptr<ConnectionWrapper>> connections_;
  base::WeakPtrFactory<ContextWrapper> weak_ptr_factory_{this};
};

SmartCardService::TransactionWrapper::TransactionWrapper(
    ConnectionWrapper& connection,
    mojo::PendingAssociatedReceiver<device::mojom::SmartCardTransaction>
        wrapper_receiver,
    mojo::PendingAssociatedRemote<device::mojom::SmartCardTransaction>
        backend_remote)
    : connection_(connection),
      remote_(std::move(backend_remote)),
      receiver_(this, std::move(wrapper_receiver)) {
  // base::Unretained is safe because `receiver_` and `remote_` are owned by
  // `this`.
  receiver_.set_disconnect_handler(base::BindOnce(
      &TransactionWrapper::OnDisconnected, base::Unretained(this)));
  remote_.set_disconnect_handler(base::BindOnce(
      &TransactionWrapper::OnDisconnected, base::Unretained(this)));
}

void SmartCardService::TransactionWrapper::OnDisconnected() {
  connection_->RemoveTransaction(this);
}

SmartCardService::ConnectionWrapper::ConnectionWrapper(
    ContextWrapper& context,
    std::string reader_name,
    mojo::PendingReceiver<device::mojom::SmartCardConnection> wrapper_receiver,
    mojo::PendingRemote<device::mojom::SmartCardConnection> backend_remote)
    : context_(context),
      reader_name_(std::move(reader_name)),
      remote_(std::move(backend_remote)),
      receiver_(this, std::move(wrapper_receiver)) {
  // base::Unretained is safe because `receiver_` and `remote_` are owned by
  // `this`.
  receiver_.set_disconnect_handler(base::BindOnce(
      &ConnectionWrapper::OnDisconnected, base::Unretained(this)));
  remote_.set_disconnect_handler(base::BindOnce(
      &ConnectionWrapper::OnDisconnected, base::Unretained(this)));
}

void SmartCardService::ConnectionWrapper::NotifyConnectionUsed() {
  GetSmartCardDelegate().NotifyConnectionUsed(
      context_->service().render_frame_host());
}

void SmartCardService::ConnectionWrapper::OnDisconnected() {
  context_->RemoveConnection(
      this,
      SmartCardConnectionClosedReason::kSmartCardConnectionClosedDisconnect);
}

void SmartCardService::ConnectionWrapper::OnDisconnectResult(
    DisconnectCallback callback,
    device::mojom::SmartCardResultPtr result) {
  const bool succeeded = result->is_success();
  std::move(callback).Run(std::move(result));
  // Only remove while bound; an unbound receiver means Context::Release()
  // owns teardown via DisconnectForContextRelease().
  if (succeeded && receiver_.is_bound()) {
    context_->RemoveConnection(
        this,
        SmartCardConnectionClosedReason::kSmartCardConnectionClosedDisconnect);
  }
}

SmartCardService::SmartCardService(
    RenderFrameHost& render_frame_host,
    mojo::PendingReceiver<blink::mojom::SmartCardService> receiver,
    mojo::PendingRemote<device::mojom::SmartCardContextFactory> context_factory,
    base::SelfDeletingPassKey key)
    : DocumentService(render_frame_host, std::move(receiver), key),
      context_factory_(std::move(context_factory)) {
  GetSmartCardDelegate().AddObserver(render_frame_host, this);
}

SmartCardService::~SmartCardService() {
  GetSmartCardDelegate().RemoveObserver(render_frame_host(), this);
  // Destroy wrapped contexts and connections (closing backend pipes) before
  // notifying observers that the last connection was lost.
  context_wrappers_.clear();
  if (active_connection_count_ > 0) {
    GetSmartCardDelegate().NotifyLastConnectionLost(render_frame_host());
  }
}

// static
void SmartCardService::Create(
    RenderFrameHost* render_frame_host,
    mojo::PendingReceiver<blink::mojom::SmartCardService> receiver) {
  if (!base::FeatureList::IsEnabled(blink::features::kSmartCard)) {
    mojo::ReportBadMessage("The SmartCard feature is disabled.");
    return;
  }

  if (!render_frame_host->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kSmartCard)) {
    mojo::ReportBadMessage(
        "Access to the feature \"smart-card\" is disallowed by permissions "
        "policy.");
    return;
  }

  if (!HasIsolatedContextCapability(render_frame_host)) {
    mojo::ReportBadMessage(
        "Frame is not sufficiently isolated to use the Smart Card API.");
    return;
  }

  SmartCardDelegate* delegate =
      GetContentClient()->browser()->GetSmartCardDelegate();
  if (!delegate) {
    mojo::ReportBadMessage("Browser has no Smart Card delegate.");
    return;
  }

  base::MakeSelfDeleting<SmartCardService>(
      *render_frame_host, std::move(receiver),
      delegate->GetSmartCardContextFactory(*render_frame_host));
}

void SmartCardService::CreateContext(CreateContextCallback callback) {
  if (GetSmartCardDelegate().IsPermissionBlocked(render_frame_host())) {
    std::move(callback).Run(SmartCardCreateContextResult::NewError(
        SmartCardError::kPermissionDenied));
    return;
  }

  context_factory_->CreateContext(
      base::BindOnce(&SmartCardService::OnContextCreated,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void SmartCardService::OnContextCreated(
    CreateContextCallback callback,
    ::device::mojom::SmartCardCreateContextResultPtr result) {
  if (result->is_error()) {
    std::move(callback).Run(std::move(result));
    return;
  }

  // Wrap the context so that we can do permission checking/prompting before
  // forwarding a call where appropriate.
  mojo::PendingRemote<device::mojom::SmartCardContext> wrapper_remote;
  context_wrappers_.insert(std::make_unique<ContextWrapper>(
      *this, wrapper_remote.InitWithNewPipeAndPassReceiver(),
      std::move(result->get_context())));
  result->set_context(std::move(wrapper_remote));

  std::move(callback).Run(std::move(result));
}

void SmartCardService::RemoveContextWrapper(ContextWrapper* wrapper) {
  context_wrappers_.erase(wrapper);
}

void SmartCardService::OnConnectionCreated() {
  ++active_connection_count_;
  GetSmartCardDelegate().NotifyConnectionUsed(render_frame_host());
}

void SmartCardService::OnConnectionClosed(
    SmartCardConnectionClosedReason reason) {
  CHECK_GT(active_connection_count_, 0u);
  --active_connection_count_;
  if (active_connection_count_ == 0) {
    GetSmartCardDelegate().NotifyLastConnectionLost(render_frame_host());
  }
  RecordSmartCardConnectionClosedReason(reason);
}

void SmartCardService::OnPermissionRevoked(const url::Origin& origin) {
  if (render_frame_host().GetLastCommittedOrigin() != origin) {
    return;
  }

  ++permission_revocation_generation_;

  SmartCardDelegate& delegate = GetSmartCardDelegate();
  base::flat_map<std::string, bool> reader_permissions;
  for (const auto& context : context_wrappers_) {
    context->RevokeConnectionsWithoutPermission(delegate, reader_permissions);
  }
}

}  // namespace content
