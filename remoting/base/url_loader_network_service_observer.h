// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_BASE_URL_LOADER_NETWORK_SERVICE_OBSERVER_H_
#define REMOTING_BASE_URL_LOADER_NETWORK_SERVICE_OBSERVER_H_

#include <memory>
#include <set>
#include <string>
#include <vector>

#include "base/containers/unique_ptr_adapters.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/ssl/client_cert_store.h"
#include "services/network/public/mojom/url_loader_network_service_observer.mojom.h"
#include "url/gurl.h"

namespace remoting {

// Helper class for providing client certificates for HTTPS requests.
class UrlLoaderNetworkServiceObserver
    : public network::mojom::URLLoaderNetworkServiceObserver {
 public:
  using CreateClientCertStoreCallback =
      base::RepeatingCallback<std::unique_ptr<net::ClientCertStore>()>;

  // `create_client_cert_store` must be non-null; if it returns nullptr,
  // certificate requests continue without a certificate.
  explicit UrlLoaderNetworkServiceObserver(
      CreateClientCertStoreCallback create_client_cert_store);
  ~UrlLoaderNetworkServiceObserver() override;

  UrlLoaderNetworkServiceObserver(const UrlLoaderNetworkServiceObserver&) =
      delete;
  UrlLoaderNetworkServiceObserver& operator=(
      const UrlLoaderNetworkServiceObserver&) = delete;

  void BindReceiver(
      mojo::PendingReceiver<network::mojom::URLLoaderNetworkServiceObserver>
          receiver);

 private:
  // network::mojom::URLLoaderNetworkServiceObserver overrides.
  void OnSSLCertificateError(const GURL& url,
                             int net_error,
                             const net::SSLInfo& ssl_info,
                             bool fatal,
                             OnSSLCertificateErrorCallback response) override;
  void OnCertificateRequested(
      const std::optional<base::UnguessableToken>& window_id,
      const scoped_refptr<net::SSLCertRequestInfo>& cert_info,
      mojo::PendingRemote<network::mojom::ClientCertificateResponder>
          cert_responder) override;
  void OnAuthRequired(
      const std::optional<base::UnguessableToken>& window_id,
      int32_t request_id,
      const GURL& url,
      bool first_auth_attempt,
      bool do_not_prompt_for_login,
      const net::AuthChallengeInfo& auth_info,
      const scoped_refptr<net::HttpResponseHeaders>& head_headers,
      mojo::PendingRemote<network::mojom::AuthChallengeResponder>
          auth_challenge_responder) override;
  void OnLocalNetworkAccessPermissionRequired(
      network::mojom::TransportType type,
      network::mojom::IPAddressSpace ip_address_space,
      OnLocalNetworkAccessPermissionRequiredCallback callback) override;
  void OnPlatformLocalNetworkPermissionRequired(
      OnPlatformLocalNetworkPermissionRequiredCallback callback) override;
  void OnClearSiteData(
      const GURL& url,
      const std::optional<net::SchemefulSite>& top_level_site,
      const std::optional<base::UnguessableToken>& nonce,
      bool has_cross_site_ancestor,
      const std::string& header_value,
      int load_flags,
      const std::optional<net::CookiePartitionKey>& cookie_partition_key,
      bool partitioned_state_allowed_only,
      OnClearSiteDataCallback callback) override;
  void OnLoadingStateUpdate(network::mojom::LoadInfoPtr info,
                            OnLoadingStateUpdateCallback callback) override;
  void OnDataUseUpdate(int32_t network_traffic_annotation_id_hash,
                       base::ByteSize recv_bytes,
                       base::ByteSize sent_bytes) override;
  void Clone(
      mojo::PendingReceiver<network::mojom::URLLoaderNetworkServiceObserver>
          listener) override;
  void OnWebSocketConnectedToLocalNetwork(
      const GURL& request_url,
      network::mojom::IPAddressSpace ip_address_space) override;
  void OnUrlLoaderConnectedToLocalNetwork(
      const GURL& request_url,
      network::mojom::IPAddressSpace response_address_space,
      network::mojom::IPAddressSpace client_address_space,
      network::mojom::IPAddressSpace target_address_space) override;

  void OnCertificatesSelected(
      net::ClientCertStore* store,
      mojo::Remote<network::mojom::ClientCertificateResponder> responder,
      const scoped_refptr<net::SSLCertRequestInfo>& cert_info,
      net::ClientCertIdentityList selected_certs);

  void ContinueWithCertificate(
      mojo::Remote<network::mojom::ClientCertificateResponder> responder,
      scoped_refptr<net::X509Certificate> client_cert,
      scoped_refptr<net::SSLPrivateKey> client_private_key);

  void OnResponderDisconnected(net::ClientCertStore* store);

  SEQUENCE_CHECKER(sequence_checker_);

  mojo::ReceiverSet<network::mojom::URLLoaderNetworkServiceObserver> receivers_;
  CreateClientCertStoreCallback create_client_cert_store_;
  std::set<std::unique_ptr<net::ClientCertStore>, base::UniquePtrComparator>
      pending_cert_stores_;

  base::WeakPtrFactory<UrlLoaderNetworkServiceObserver> weak_factory_{this};
};

}  // namespace remoting

#endif  // REMOTING_BASE_URL_LOADER_NETWORK_SERVICE_OBSERVER_H_
