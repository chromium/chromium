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
#include "base/unguessable_token.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"

namespace content {

struct ObservationRecord;

// A `URLLoaderFactory` that sits between one renderer and the network service.
// Requests are forwarded to `upstream` unchanged, and the renderer's
// `URLLoader` receiver is passed straight to the network service so redirects,
// priority changes, and cancellations do not go through the broker. Only the
// `URLLoaderClient` side is interposed: GET response bodies that pass head
// eligibility stream through a `BodyPump`, which hashes them on the way to the
// renderer and reports an `ObservationRecord`. Everything else is relayed
// as-is.
//
// Lives on the service's sequence and owns its in-flight loads. Once either
// `upstream` disconnects or all renderer receivers (including clones)
// disconnect and the last in-flight load finishes, it asks its owner to delete
// it via `disconnect_callback`.
class ProxyURLLoaderFactory : public network::mojom::URLLoaderFactory {
 public:
  // Maximum concurrent `BodyPump` streams per factory so stalled or frozen
  // readers cannot pin unbounded shared-memory pipes. Excess loads fall back to
  // zero-copy passthrough.
  // TODO(crbug.com/560232768): Consider also enforcing a broker-wide cap across
  // factories in `ResourceBrokerServiceImpl`.
  static constexpr size_t kMaxActivePumps = 16;

  using ObservationCallback = base::RepeatingCallback<void(ObservationRecord)>;
  using DisconnectCallback = base::OnceCallback<void(ProxyURLLoaderFactory*)>;

  ProxyURLLoaderFactory(
      mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver,
      mojo::PendingRemote<network::mojom::URLLoaderFactory> upstream,
      const base::UnguessableToken& partition_key,
      int32_t renderer_process_id,
      ObservationCallback observation_callback,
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

  int32_t renderer_process_id() const { return renderer_process_id_; }

  bool is_connected_for_testing() const { return !receivers_.empty(); }
  size_t in_flight_load_count_for_testing() const { return loads_.size(); }
  size_t active_pump_count_for_testing() const { return active_pumps_; }

 private:
  class LoadInstance;

  void OnLoadDone(LoadInstance* load);
  void OnReceiverDisconnected();
  void OnUpstreamDisconnected();
  void MaybeNotifyDisconnected();

  mojo::ReceiverSet<network::mojom::URLLoaderFactory> receivers_;
  mojo::Remote<network::mojom::URLLoaderFactory> upstream_;
  const base::UnguessableToken partition_key_;
  const int32_t renderer_process_id_;
  ObservationCallback observation_callback_;
  DisconnectCallback disconnect_callback_;

  size_t active_pumps_ = 0;
  std::set<std::unique_ptr<LoadInstance>, base::UniquePtrComparator> loads_;

  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace content

#endif  // CONTENT_SERVICES_RESOURCE_BROKER_PROXY_URL_LOADER_FACTORY_H_
