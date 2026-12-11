// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/cert/ct_sct_to_string.h"

#include "base/logging.h"
#include "base/notreached.h"
#include "base/strings/stringprintf.h"
#include "third_party/boringssl/src/include/openssl/ssl.h"

namespace net::ct {

const std::string HashAlgorithmToString(uint16_t signature_scheme) {
  switch (signature_scheme) {
    case SSL_SIGN_RSA_PKCS1_SHA256:
    case SSL_SIGN_ECDSA_SECP256R1_SHA256:
      return "SHA-256";
    default:
      return "Unknown";
  }
}

const std::string SignatureAlgorithmToString(uint16_t signature_scheme) {
  switch (signature_scheme) {
    case SSL_SIGN_RSA_PKCS1_SHA256:
      return "RSA";
    case SSL_SIGN_ECDSA_SECP256R1_SHA256:
      return "ECDSA";
    default:
      return "Unknown";
  }
}

const std::string SignatureSchemeToString(uint16_t signature_scheme) {
  // Exclude the curve, as RFC 6962 uses the TLS 1.2 meaning of the ECDSA code
  // points, which does not tie them to a curve.
  const char* name =
      SSL_get_signature_algorithm_name(signature_scheme, /*include_curve=*/0);
  if (name) {
    return name;
  }
  return base::StringPrintf("0x%04x", signature_scheme);
}

const std::string OriginToString(SignedCertificateTimestamp::Origin origin) {
  switch (origin) {
    case SignedCertificateTimestamp::SCT_EMBEDDED:
      return "Embedded in certificate";
    case SignedCertificateTimestamp::SCT_FROM_TLS_EXTENSION:
      return "TLS extension";
    case SignedCertificateTimestamp::SCT_FROM_OCSP_RESPONSE:
      return "OCSP";
    case SignedCertificateTimestamp::SCT_ORIGIN_MAX:
      NOTREACHED();
  }
  return "Unknown";
}

const std::string StatusToString(SCTVerifyStatus status) {
  switch (status) {
    case SCT_STATUS_LOG_UNKNOWN:
      return "From unknown log";
    case SCT_STATUS_INVALID_SIGNATURE:
      return "Invalid signature";
    case SCT_STATUS_OK:
      return "Verified";
    case SCT_STATUS_NONE:
      return "None";
    case SCT_STATUS_INVALID_TIMESTAMP:
      return "Invalid timestamp";
  }
  return "Unknown";
}

}  // namespace net::ct
