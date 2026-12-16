// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/url_loader_network_service_observer.h"

#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "net/base/net_errors.h"
#include "net/ssl/client_cert_store.h"
#include "net/ssl/ssl_cert_request_info.h"
#include "net/ssl/ssl_private_key.h"
#include "net/url_request/url_request.h"
#include "remoting/base/certificate_helpers.h"
#include "remoting/base/logging.h"
#include "remoting/base/ssl_private_key_wrapper.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "url/gurl.h"

namespace remoting {

namespace {

constexpr char kCertIssuerWildCard[] = "*";

void PrintCertificateDetails(const net::X509Certificate& cert) {
  // Formatted to make log output more readable.
  HOST_LOG << "\n  Client certificate details:\n"
           << "    issued by: " << GetPreferredIssuerFieldValue(cert) << "\n"
           << "    with start date: " << cert.valid_start() << "\n"
           << "    and expiry date: " << cert.valid_expiry();
}

}  // namespace

UrlLoaderNetworkServiceObserver::UrlLoaderNetworkServiceObserver(
    CreateClientCertStoreCallback create_client_cert_store)
    : create_client_cert_store_(std::move(create_client_cert_store)) {
  CHECK(create_client_cert_store_);
}

UrlLoaderNetworkServiceObserver::~UrlLoaderNetworkServiceObserver() = default;

void UrlLoaderNetworkServiceObserver::BindReceiver(
    mojo::PendingReceiver<network::mojom::URLLoaderNetworkServiceObserver>
        receiver) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  receivers_.Add(this, std::move(receiver));
}

void UrlLoaderNetworkServiceObserver::OnSSLCertificateError(
    const GURL& url,
    int net_error,
    const net::SSLInfo& ssl_info,
    bool fatal,
    OnSSLCertificateErrorCallback response) {
  std::move(response).Run(net_error);
}

void UrlLoaderNetworkServiceObserver::OnCertificateRequested(
    const std::optional<base::UnguessableToken>& window_id,
    const scoped_refptr<net::SSLCertRequestInfo>& cert_info,
    mojo::PendingRemote<network::mojom::ClientCertificateResponder>
        client_cert_responder) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  mojo::Remote<network::mojom::ClientCertificateResponder> responder(
      std::move(client_cert_responder));
  // `net::ClientCertStore` is a per-request handle, so create a new instance
  // for each certificate request.
  std::unique_ptr<net::ClientCertStore> client_cert_store =
      create_client_cert_store_.Run();
  if (!client_cert_store) {
    LOG(WARNING)
        << "ClientCertStore is null; request cannot provide client cert";
    ContinueWithCertificate(std::move(responder), nullptr, nullptr);
    return;
  }

  net::ClientCertStore* store_ptr = client_cert_store.get();
  // Unretained is safe as a lookup key: OnCertificatesSelected clears the
  // disconnect handler before DeleteSoon, and OnResponderDisconnected erases
  // `store_ptr`, cancelling GetClientCerts().
  responder.set_disconnect_handler(
      base::BindOnce(&UrlLoaderNetworkServiceObserver::OnResponderDisconnected,
                     weak_factory_.GetWeakPtr(), base::Unretained(store_ptr)));
  // Insert before calling GetClientCerts(), since it may invoke the callback
  // synchronously.
  pending_cert_stores_.insert(std::move(client_cert_store));

  // Note: `cert_info` is bound to the callback as it is the caller's
  // responsibility to keep it alive until the callback has been run by
  // ClientCertStore.
  store_ptr->GetClientCerts(
      cert_info,
      base::BindOnce(&UrlLoaderNetworkServiceObserver::OnCertificatesSelected,
                     weak_factory_.GetWeakPtr(), base::Unretained(store_ptr),
                     std::move(responder), cert_info));
}

void UrlLoaderNetworkServiceObserver::OnAuthRequired(
    const std::optional<base::UnguessableToken>& window_id,
    int32_t request_id,
    const GURL& url,
    bool first_auth_attempt,
    bool do_not_prompt_for_login,
    const net::AuthChallengeInfo& auth_info,
    const scoped_refptr<net::HttpResponseHeaders>& head_headers,
    mojo::PendingRemote<network::mojom::AuthChallengeResponder>
        auth_challenge_responder) {}

void UrlLoaderNetworkServiceObserver::OnLocalNetworkAccessPermissionRequired(
    network::mojom::TransportType type,
    network::mojom::IPAddressSpace ip_address_space,
    OnLocalNetworkAccessPermissionRequiredCallback callback) {}

void UrlLoaderNetworkServiceObserver::OnPlatformLocalNetworkPermissionRequired(
    OnPlatformLocalNetworkPermissionRequiredCallback callback) {
  std::move(callback).Run(/*granted=*/false);
}

void UrlLoaderNetworkServiceObserver::OnClearSiteData(
    const GURL& url,
    const std::optional<net::SchemefulSite>& top_level_site,
    const std::optional<base::UnguessableToken>& nonce,
    bool has_cross_site_ancestor,
    const std::string& header_value,
    int32_t load_flags,
    const std::optional<net::CookiePartitionKey>& cookie_partition_key,
    bool partitioned_state_allowed_only,
    OnClearSiteDataCallback callback) {
  std::move(callback).Run();
}

void UrlLoaderNetworkServiceObserver::OnLoadingStateUpdate(
    network::mojom::LoadInfoPtr info,
    OnLoadingStateUpdateCallback callback) {
  std::move(callback).Run();
}

void UrlLoaderNetworkServiceObserver::OnDataUseUpdate(
    int32_t network_traffic_annotation_id_hash,
    base::ByteSize recv_bytes,
    base::ByteSize sent_bytes) {}


void UrlLoaderNetworkServiceObserver::Clone(
    mojo::PendingReceiver<network::mojom::URLLoaderNetworkServiceObserver>
        observer) {
  BindReceiver(std::move(observer));
}

void UrlLoaderNetworkServiceObserver::OnWebSocketConnectedToLocalNetwork(
    const GURL& request_url,
    network::mojom::IPAddressSpace ip_address_space) {}

void UrlLoaderNetworkServiceObserver::OnUrlLoaderConnectedToLocalNetwork(
    const GURL& request_url,
    network::mojom::IPAddressSpace response_address_space,
    network::mojom::IPAddressSpace client_address_space,
    network::mojom::IPAddressSpace target_address_space) {}

void UrlLoaderNetworkServiceObserver::OnCertificatesSelected(
    net::ClientCertStore* store,
    mojo::Remote<network::mojom::ClientCertificateResponder> responder,
    const scoped_refptr<net::SSLCertRequestInfo>& cert_info,
    net::ClientCertIdentityList selected_certs) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  responder.set_disconnect_handler(base::NullCallback());
  auto it = pending_cert_stores_.find(store);
  CHECK(it != pending_cert_stores_.end());
  // Delete asynchronously since `store` is currently invoking this callback.
  base::SequencedTaskRunner::GetCurrentDefault()->DeleteSoon(
      FROM_HERE, std::move(pending_cert_stores_.extract(it).value()));

  base::Time now = base::Time::Now();
  auto best_match =
      GetBestMatchFromCertificateList(kCertIssuerWildCard, now, selected_certs);
  if (!best_match) {
    ContinueWithCertificate(std::move(responder), nullptr, nullptr);
    return;
  }

  scoped_refptr<net::X509Certificate> cert = best_match->certificate();
  if (!IsCertificateValid(kCertIssuerWildCard, now, *cert.get())) {
    LOG(ERROR) << "Best client certificate match was not valid.";
    PrintCertificateDetails(*cert.get());
    ContinueWithCertificate(std::move(responder), nullptr, nullptr);
    return;
  }

  net::ClientCertIdentity::SelfOwningAcquirePrivateKey(
      std::move(best_match),
      base::BindOnce(&UrlLoaderNetworkServiceObserver::ContinueWithCertificate,
                     weak_factory_.GetWeakPtr(), std::move(responder),
                     std::move(cert)));
}

void UrlLoaderNetworkServiceObserver::ContinueWithCertificate(
    mojo::Remote<network::mojom::ClientCertificateResponder> responder,
    scoped_refptr<net::X509Certificate> client_cert,
    scoped_refptr<net::SSLPrivateKey> private_key) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (client_cert) {
    PrintCertificateDetails(*client_cert);
  }

  if (!client_cert || !private_key) {
    responder->ContinueWithoutCertificate();
    return;
  }

  mojo::PendingRemote<network::mojom::SSLPrivateKey> ssl_private_key;
  mojo::MakeSelfOwnedReceiver(
      std::make_unique<SSLPrivateKeyWrapper>(private_key),
      ssl_private_key.InitWithNewPipeAndPassReceiver());

  responder->ContinueWithCertificate(
      client_cert, private_key->GetProviderName(),
      private_key->GetAlgorithmPreferences(), std::move(ssl_private_key));
}

void UrlLoaderNetworkServiceObserver::OnResponderDisconnected(
    net::ClientCertStore* store) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = pending_cert_stores_.find(store);
  CHECK(it != pending_cert_stores_.end());
  pending_cert_stores_.erase(it);
}

}  // namespace remoting
