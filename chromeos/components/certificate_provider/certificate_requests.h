// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_COMPONENTS_CERTIFICATE_PROVIDER_CERTIFICATE_REQUESTS_H_
#define CHROMEOS_COMPONENTS_CERTIFICATE_PROVIDER_CERTIFICATE_REQUESTS_H_

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/component_export.h"
#include "base/functional/callback.h"
#include "chromeos/components/certificate_provider/certificate_provider.h"
#include "net/ssl/client_cert_identity.h"

namespace chromeos {
namespace certificate_provider {

class COMPONENT_EXPORT(CERTIFICATE_PROVIDER) CertificateRequests {
 public:
  // Metadata and completion callback extracted when removing a pending request.
  struct COMPONENT_EXPORT(CERTIFICATE_PROVIDER) RemovedRequest {
    RemovedRequest(
        CertificateRequestType request_type,
        base::OnceCallback<void(net::ClientCertIdentityList)> callback);
    RemovedRequest(const RemovedRequest&) = delete;
    RemovedRequest& operator=(const RemovedRequest&) = delete;
    RemovedRequest(RemovedRequest&&) noexcept;
    RemovedRequest& operator=(RemovedRequest&&);
    ~RemovedRequest();

    CertificateRequestType request_type = CertificateRequestType::kNonTls;
    base::OnceCallback<void(net::ClientCertIdentityList)> callback;
  };

  CertificateRequests();
  CertificateRequests(const CertificateRequests&) = delete;
  CertificateRequests& operator=(const CertificateRequests&) = delete;
  ~CertificateRequests();

  // Returns the id of the new request. |callback| will be stored with this
  // request and be returned by RemoveRequest(). |timeout_callback| will be
  // called with the request id if this request times out before
  // SetExtensionReplyReceived() was called for all extensions in
  // |extension_ids|.
  int AddRequest(const std::vector<std::string>& extension_ids,
                 CertificateRequestType request_type,
                 base::OnceCallback<void(net::ClientCertIdentityList)> callback,
                 base::OnceCallback<void(int)> timeout_callback);

  // Returns whether this reply was expected, i.e. the request with |request_id|
  // was waiting for a reply from this extension. If it was expected,
  // |completed| is set to whether this request has no more pending replies.
  // Otherwise |completed| will be set to false.
  bool SetExtensionReplyReceived(const std::string& extension_id,
                                 int request_id,
                                 bool* completed);

  // If this request is pending, removes it and returns its metadata and
  // callback. Otherwise returns `std::nullopt`.
  std::optional<RemovedRequest> RemoveRequest(int request_id);

  // Removes this extension from all pending requests and returns the ids of
  // all completed requests.
  std::vector<int> DropExtension(const std::string& extension_id);

 private:
  struct CertificateRequestState;

  std::map<int, std::unique_ptr<CertificateRequestState>> requests_;
  int next_free_request_id_ = 0;
};

}  // namespace certificate_provider
}  // namespace chromeos

#endif  // CHROMEOS_COMPONENTS_CERTIFICATE_PROVIDER_CERTIFICATE_REQUESTS_H_
