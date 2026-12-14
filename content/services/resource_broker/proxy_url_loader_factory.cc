// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/services/resource_broker/proxy_url_loader_factory.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/mojom/early_hints.mojom.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"

namespace content {

// Relays one load's `URLLoaderClient` messages from the network service to the
// renderer. Owned by the factory, which deletes it via `done_callback` when
// the load completes or either side disconnects.
class ProxyURLLoaderFactory::LoadInstance
    : public network::mojom::URLLoaderClient {
 public:
  LoadInstance(mojo::PendingRemote<network::mojom::URLLoaderClient> client,
               base::OnceCallback<void(LoadInstance*)> done_callback)
      : client_(std::move(client)), done_callback_(std::move(done_callback)) {
    CHECK(client_.is_bound());
    CHECK(done_callback_);
    client_.set_disconnect_handler(
        base::BindOnce(&LoadInstance::Done, base::Unretained(this)));
  }

  LoadInstance(const LoadInstance&) = delete;
  LoadInstance& operator=(const LoadInstance&) = delete;

  ~LoadInstance() override = default;

  mojo::PendingRemote<network::mojom::URLLoaderClient>
  BindNewPipeAndPassRemote() {
    mojo::PendingRemote<network::mojom::URLLoaderClient> remote =
        receiver_.BindNewPipeAndPassRemote();
    receiver_.set_disconnect_handler(
        base::BindOnce(&LoadInstance::Done, base::Unretained(this)));
    return remote;
  }

  // network::mojom::URLLoaderClient:
  void OnReceiveEarlyHints(network::mojom::EarlyHintsPtr early_hints) override {
    client_->OnReceiveEarlyHints(std::move(early_hints));
  }

  void OnReceiveResponse(
      network::mojom::URLResponseHeadPtr head,
      mojo::ScopedDataPipeConsumerHandle body,
      std::optional<mojo_base::BigBuffer> cached_metadata) override {
    client_->OnReceiveResponse(std::move(head), std::move(body),
                               std::move(cached_metadata));
  }

  void OnReceiveRedirect(const net::RedirectInfo& redirect_info,
                         network::mojom::URLResponseHeadPtr head) override {
    client_->OnReceiveRedirect(redirect_info, std::move(head));
  }

  void OnUploadProgress(int64_t current_position,
                        int64_t total_size,
                        OnUploadProgressCallback ack_callback) override {
    client_->OnUploadProgress(
        current_position, total_size,
        mojo::WrapCallbackWithDefaultInvokeIfNotRun(std::move(ack_callback)));
  }

  void OnTransferSizeUpdated(int32_t transfer_size_diff) override {
    client_->OnTransferSizeUpdated(transfer_size_diff);
  }

  void OnComplete(const network::URLLoaderCompletionStatus& status) override {
    client_->OnComplete(status);
    Done();
  }

 private:
  // Deletes `this`. Do not access members after this call.
  void Done() { std::move(done_callback_).Run(this); }

  mojo::Remote<network::mojom::URLLoaderClient> client_;
  mojo::Receiver<network::mojom::URLLoaderClient> receiver_{this};
  base::OnceCallback<void(LoadInstance*)> done_callback_;
};

ProxyURLLoaderFactory::ProxyURLLoaderFactory(
    mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver,
    mojo::PendingRemote<network::mojom::URLLoaderFactory> upstream,
    DisconnectCallback disconnect_callback)
    : upstream_(std::move(upstream)),
      disconnect_callback_(std::move(disconnect_callback)) {
  CHECK(receiver.is_valid());
  CHECK(upstream_.is_bound());
  CHECK(disconnect_callback_);
  receivers_.Add(this, std::move(receiver));
  receivers_.set_disconnect_handler(base::BindRepeating(
      &ProxyURLLoaderFactory::OnReceiverDisconnected, base::Unretained(this)));
  upstream_.set_disconnect_handler(base::BindOnce(
      &ProxyURLLoaderFactory::OnUpstreamDisconnected, base::Unretained(this)));
}

ProxyURLLoaderFactory::~ProxyURLLoaderFactory() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void ProxyURLLoaderFactory::CreateLoaderAndStart(
    mojo::PendingReceiver<network::mojom::URLLoader> loader,
    int32_t request_id,
    uint32_t options,
    const network::ResourceRequest& request,
    mojo::PendingRemote<network::mojom::URLLoaderClient> client,
    const net::MutableNetworkTrafficAnnotationTag& traffic_annotation) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(upstream_.is_bound());
  auto load = std::make_unique<LoadInstance>(
      std::move(client), base::BindOnce(&ProxyURLLoaderFactory::OnLoadDone,
                                        base::Unretained(this)));
  mojo::PendingRemote<network::mojom::URLLoaderClient> proxy_client =
      load->BindNewPipeAndPassRemote();
  loads_.insert(std::move(load));
  upstream_->CreateLoaderAndStart(std::move(loader), request_id, options,
                                  request, std::move(proxy_client),
                                  traffic_annotation);
}

void ProxyURLLoaderFactory::Clone(
    mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(upstream_.is_bound());
  receivers_.Add(this, std::move(receiver));
}

void ProxyURLLoaderFactory::OnLoadDone(LoadInstance* load) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = loads_.find(load);
  CHECK(it != loads_.end());
  loads_.erase(it);
  MaybeNotifyDisconnected();
}

void ProxyURLLoaderFactory::OnReceiverDisconnected() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!receivers_.empty()) {
    return;
  }
  // Once the last factory receiver closes, no new loads can start. Existing
  // loads keep their own pipes and finish independently.
  upstream_.reset();
  MaybeNotifyDisconnected();
}

void ProxyURLLoaderFactory::OnUpstreamDisconnected() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Closing all renderer receivers propagates the upstream disconnect to every
  // clone. Existing loads finish or fail on their own pipes.
  receivers_.Clear();
  upstream_.reset();
  MaybeNotifyDisconnected();
}

void ProxyURLLoaderFactory::MaybeNotifyDisconnected() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!receivers_.empty() || !loads_.empty() || !disconnect_callback_) {
    return;
  }
  // Deletes `this`. Do not access members after this call.
  std::move(disconnect_callback_).Run(this);
}

}  // namespace content
