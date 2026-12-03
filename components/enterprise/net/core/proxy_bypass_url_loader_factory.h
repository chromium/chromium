// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_NET_CORE_PROXY_BYPASS_URL_LOADER_FACTORY_H_
#define COMPONENTS_ENTERPRISE_NET_CORE_PROXY_BYPASS_URL_LOADER_FACTORY_H_

#include <cstdint>
#include <memory>

#include "base/memory/scoped_refptr.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/mojom/url_loader.mojom-forward.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"

namespace net {
struct MutableNetworkTrafficAnnotationTag;
}  // namespace net

namespace network {
struct ResourceRequest;
}  // namespace network

namespace enterprise_net {

// `SharedURLLoaderFactory` wrapper that ORs `net::LOAD_BYPASS_PROXY` and
// `net::LOAD_DISABLE_CERT_NETWORK_FETCHES` onto every request so OAuth2 token
// fetches connect directly without deadlocking on the profile's paused
// `NetworkContext` or on proxy auth challenges if PvD rules match Gaia
// endpoints.
class ProxyBypassURLLoaderFactory : public network::SharedURLLoaderFactory {
 public:
  explicit ProxyBypassURLLoaderFactory(
      scoped_refptr<network::SharedURLLoaderFactory> wrapped_factory);

  ProxyBypassURLLoaderFactory(const ProxyBypassURLLoaderFactory&) = delete;
  ProxyBypassURLLoaderFactory& operator=(const ProxyBypassURLLoaderFactory&) =
      delete;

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

  // network::SharedURLLoaderFactory:
  std::unique_ptr<network::PendingSharedURLLoaderFactory> Clone() override;
  bool BypassRedirectChecks() const override;

 private:
  class PendingFactory;

  ~ProxyBypassURLLoaderFactory() override;

  scoped_refptr<network::SharedURLLoaderFactory> wrapped_factory_;
  mojo::ReceiverSet<network::mojom::URLLoaderFactory,
                    scoped_refptr<ProxyBypassURLLoaderFactory>>
      receivers_;
};

}  // namespace enterprise_net

#endif  // COMPONENTS_ENTERPRISE_NET_CORE_PROXY_BYPASS_URL_LOADER_FACTORY_H_
