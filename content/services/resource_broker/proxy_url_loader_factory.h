// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_SERVICES_RESOURCE_BROKER_PROXY_URL_LOADER_FACTORY_H_
#define CONTENT_SERVICES_RESOURCE_BROKER_PROXY_URL_LOADER_FACTORY_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <set>

#include "base/containers/unique_ptr_adapters.h"
#include "base/functional/callback.h"
#include "base/sequence_checker.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"

namespace content {

// A `URLLoaderFactory` that sits between one renderer and the network service.
// Requests are forwarded to `upstream` unchanged, and the renderer's
// `URLLoader` receiver is passed straight to the network service so redirects,
// priority changes, and cancellations do not go through the broker. Only the
// `URLLoaderClient` side is interposed.
//
// Lives on the service's sequence and owns its in-flight loads. Once either
// `upstream` disconnects or all renderer receivers (including clones)
// disconnect and the last in-flight load finishes, it asks its owner to delete
// it via `disconnect_callback`.
class ProxyURLLoaderFactory : public network::mojom::URLLoaderFactory {
 public:
  using DisconnectCallback = base::OnceCallback<void(ProxyURLLoaderFactory*)>;

  ProxyURLLoaderFactory(
      mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver,
      mojo::PendingRemote<network::mojom::URLLoaderFactory> upstream,
      DisconnectCallback disconnect_callback);

  ProxyURLLoaderFactory(const ProxyURLLoaderFactory&) = delete;
  ProxyURLLoaderFactory& operator=(const ProxyURLLoaderFactory&) = delete;

  ~ProxyURLLoaderFactory() override;

  // network::mojom::URLLoaderFactory:
  void CreateLoaderAndStart(
      mojo::PendingReceiver<network::mojom::URLLoader> loader,
      int32_t request_id,
      uint32_t options,
      const network::ResourceRequest& request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation)
      override;
  void Clone(mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver)
      override;

  bool is_connected_for_testing() const { return !receivers_.empty(); }
  size_t in_flight_load_count_for_testing() const { return loads_.size(); }

 private:
  class LoadInstance;

  void OnLoadDone(LoadInstance* load);
  void OnReceiverDisconnected();
  void OnUpstreamDisconnected();
  void MaybeNotifyDisconnected();

  mojo::ReceiverSet<network::mojom::URLLoaderFactory> receivers_;
  mojo::Remote<network::mojom::URLLoaderFactory> upstream_;
  DisconnectCallback disconnect_callback_;

  std::set<std::unique_ptr<LoadInstance>, base::UniquePtrComparator> loads_;

  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace content

#endif  // CONTENT_SERVICES_RESOURCE_BROKER_PROXY_URL_LOADER_FACTORY_H_
