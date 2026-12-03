// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/net/core/proxy_bypass_url_loader_factory.h"

#include <utility>

#include "base/check.h"
#include "net/base/load_flags.h"
#include "services/network/public/cpp/resource_request.h"

namespace enterprise_net {

class ProxyBypassURLLoaderFactory::PendingFactory
    : public network::PendingSharedURLLoaderFactory {
 public:
  explicit PendingFactory(
      std::unique_ptr<network::PendingSharedURLLoaderFactory>
          wrapped_pending_factory)
      : wrapped_pending_factory_(std::move(wrapped_pending_factory)) {
    CHECK(wrapped_pending_factory_);
  }

  PendingFactory(const PendingFactory&) = delete;
  PendingFactory& operator=(const PendingFactory&) = delete;
  ~PendingFactory() override = default;

 protected:
  scoped_refptr<network::SharedURLLoaderFactory> CreateFactory() override {
    return base::MakeRefCounted<ProxyBypassURLLoaderFactory>(
        network::SharedURLLoaderFactory::Create(
            std::move(wrapped_pending_factory_)));
  }

 private:
  std::unique_ptr<network::PendingSharedURLLoaderFactory>
      wrapped_pending_factory_;
};

ProxyBypassURLLoaderFactory::ProxyBypassURLLoaderFactory(
    scoped_refptr<network::SharedURLLoaderFactory> wrapped_factory)
    : wrapped_factory_(std::move(wrapped_factory)) {
  CHECK(wrapped_factory_);
}

ProxyBypassURLLoaderFactory::~ProxyBypassURLLoaderFactory() = default;

void ProxyBypassURLLoaderFactory::CreateLoaderAndStart(
    mojo::PendingReceiver<network::mojom::URLLoader> loader,
    int32_t request_id,
    uint32_t options,
    const network::ResourceRequest& request,
    mojo::PendingRemote<network::mojom::URLLoaderClient> client,
    const net::MutableNetworkTrafficAnnotationTag& traffic_annotation) {
  // TODO(crbug.com/592661925): Switch to an overlay-only proxy bypass once
  // `ConfiguredProxyResolutionService` separates base and overlay proxy layers
  // (crbug.com/551937529), so networks requiring a base corporate proxy can
  // still reach `oauth2.googleapis.com`.
  network::ResourceRequest modified_request = request;
  modified_request.load_flags |=
      net::LOAD_BYPASS_PROXY | net::LOAD_DISABLE_CERT_NETWORK_FETCHES;
  wrapped_factory_->CreateLoaderAndStart(std::move(loader), request_id, options,
                                         modified_request, std::move(client),
                                         traffic_annotation);
}

void ProxyBypassURLLoaderFactory::Clone(
    mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver) {
  // Bind `receiver` to `this` rather than forwarding to `wrapped_factory_` so
  // cloned Mojo pipes (e.g. `SimpleURLLoader::SetRetryOptions()`) keep the
  // proxy-bypass load flags, while holding a ref-counted context so `this`
  // stays alive as long as any cloned pipe remains open.
  receivers_.Add(this, std::move(receiver), base::WrapRefCounted(this));
}

std::unique_ptr<network::PendingSharedURLLoaderFactory>
ProxyBypassURLLoaderFactory::Clone() {
  std::unique_ptr<network::PendingSharedURLLoaderFactory>
      wrapped_pending_factory = wrapped_factory_->Clone();
  if (!wrapped_pending_factory) {
    return nullptr;
  }
  return std::make_unique<PendingFactory>(std::move(wrapped_pending_factory));
}

bool ProxyBypassURLLoaderFactory::BypassRedirectChecks() const {
  return wrapped_factory_->BypassRedirectChecks();
}

}  // namespace enterprise_net
