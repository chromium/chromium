// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_COMPONENTS_CERTIFICATE_PROVIDER_CERTIFICATE_PROVIDER_H_
#define CHROMEOS_COMPONENTS_CERTIFICATE_PROVIDER_CERTIFICATE_PROVIDER_H_

#include "base/component_export.h"
#include "base/functional/callback_forward.h"
#include "net/ssl/client_cert_identity.h"

namespace chromeos {
namespace certificate_provider {

// Describes the caller context of a `CertificateProvider::GetCertificates()`
// query and is forwarded to
// `CertificateProviderService::Observer::OnSignCompleted()`.
enum class CertificateRequestType {
  // Direct TLS server client-certificate handshake (`!is_proxy`).
  kTlsServer,
  // HTTPS proxy TLS client-certificate handshake (`is_proxy`).
  kTlsProxy,
  // Non-TLS certificate enumeration, refresh, or SPKI signing.
  kNonTls,
};

class COMPONENT_EXPORT(CERTIFICATE_PROVIDER) CertificateProvider {
 public:
  CertificateProvider() = default;
  CertificateProvider(const CertificateProvider&) = delete;
  CertificateProvider& operator=(const CertificateProvider&) = delete;
  virtual ~CertificateProvider() = default;

  // Queries extensions for certificates for the given `request_type`.
  virtual void GetCertificates(
      CertificateRequestType request_type,
      base::OnceCallback<void(net::ClientCertIdentityList)> callback) = 0;
};

}  // namespace certificate_provider
}  // namespace chromeos

#endif  // CHROMEOS_COMPONENTS_CERTIFICATE_PROVIDER_CERTIFICATE_PROVIDER_H_
