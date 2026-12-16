// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_COMPONENTS_CERTIFICATE_PROVIDER_SIGN_REQUESTS_H_
#define CHROMEOS_COMPONENTS_CERTIFICATE_PROVIDER_SIGN_REQUESTS_H_

#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/component_export.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "chromeos/components/certificate_provider/certificate_provider.h"
#include "components/account_id/account_id.h"
#include "net/cert/x509_certificate.h"
#include "net/ssl/ssl_private_key.h"

namespace chromeos {
namespace certificate_provider {

class COMPONENT_EXPORT(CERTIFICATE_PROVIDER) SignRequests {
 public:
  using ExtensionNameRequestIdPair = std::pair<std::string, int>;

  // Holds state for a single pending sign request.
  struct COMPONENT_EXPORT(CERTIFICATE_PROVIDER) Request {
    Request(const scoped_refptr<net::X509Certificate>& certificate,
            const std::optional<AccountId>& authenticating_user_account_id,
            CertificateRequestType request_type,
            net::SSLPrivateKey::SignCallback callback);
    Request(const Request&) = delete;
    Request& operator=(const Request&) = delete;
    Request(Request&& other) noexcept;
    Request& operator=(Request&&);
    ~Request();

    scoped_refptr<net::X509Certificate> certificate;
    std::optional<AccountId> authenticating_user_account_id;
    // Caller context forwarded to service observers when the sign completes.
    CertificateRequestType request_type = CertificateRequestType::kNonTls;
    net::SSLPrivateKey::SignCallback callback;
  };

  SignRequests();
  ~SignRequests();

  // Returns the id of the new request. The returned request id is specific to
  // the given extension.
  int AddRequest(const std::string& extension_id,
                 const scoped_refptr<net::X509Certificate>& certificate,
                 const std::optional<AccountId>& authenticating_user_account_id,
                 CertificateRequestType request_type,
                 net::SSLPrivateKey::SignCallback callback);

  // Returns the list of requests that correspond to the authentication of the
  // given user.
  std::vector<ExtensionNameRequestIdPair> FindRequestsForAuthenticatingUser(
      const AccountId& authenticating_user_account_id) const;

  // If a pending request with the given id exists for `extension_id`, removes
  // and returns it. Otherwise returns `std::nullopt`.
  std::optional<Request> RemoveRequest(const std::string& extension_id,
                                       int request_id);

  // Remove all pending requests for this extension and return their
  // callbacks.
  std::vector<net::SSLPrivateKey::SignCallback> RemoveAllRequests(
      const std::string& extension_id);

 private:
  // Holds state of all sign requests to a single extension.
  struct RequestsState {
    RequestsState();
    RequestsState(RequestsState&& other);
    RequestsState& operator=(RequestsState&&);
    ~RequestsState();

    // Maps from request id to the request state.
    std::map<int, Request> pending_requests;

    // The request id that will be used for the next sign request to this
    // extension.
    int next_free_id = 0;
  };

  // Contains the state of all sign requests per extension.
  std::map<std::string, RequestsState> extension_to_requests_;
};

}  // namespace certificate_provider
}  // namespace chromeos

#endif  // CHROMEOS_COMPONENTS_CERTIFICATE_PROVIDER_SIGN_REQUESTS_H_
