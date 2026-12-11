// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_CERT_CHROME_ROOT_STORE_MTC_CA_CERTIFICATE_H_
#define NET_CERT_CHROME_ROOT_STORE_MTC_CA_CERTIFICATE_H_

#include <stdint.h>

#include <limits>
#include <optional>

#include "third_party/boringssl/src/include/openssl/pool.h"
#include "third_party/boringssl/src/include/openssl/span.h"
#include "third_party/boringssl/src/pki/encode_certificate.h"
#include "third_party/boringssl/src/pki/signature_algorithm.h"

// This header is shared by //net and //net/tools/signer_set_tool, which
// cannot depend on //net, so it must remain header-only and depend only on
// BoringSSL.

namespace net {

// The serial number range of every Chrome Root Store MTC CA certificate. This
// is the widest range allowed by draft-ietf-plants-merkle-tree-certs-07,
// Section 5.5.
//
// The range is deliberately fixed, so that a Chrome Root Store MTC CA
// certificate depends only on the CA's ID, signature algorithm, and key.
// As a memory optimization, TrustStoreChrome uses a compiled-in MTC CA cert
// without copying, if it is byte-for-byte identical to an issuer from a
// component update. Restrictions such as revoked ranges from the MTC metadata
// or serial number constraints from the signer set, can't be encoded in the MTC
// CA certificate. Otherwise, a component update could change the certificate,
// which would defeat the above.
inline constexpr uint64_t kChromeRootStoreMtcCaMinSerial = uint64_t{1} << 48;
inline constexpr uint64_t kChromeRootStoreMtcCaMaxSerial =
    std::numeric_limits<uint64_t>::max();

// Converts a `chrome_root_store::SignatureAlgorithm` proto enum value to a
// `bssl::SignatureAlgorithm`, or `std::nullopt` if unsupported. Templated so
// that it can be shared between `root_store_proto_lite` (used by `//net`) and
// `root_store_proto_full` (used by `//net/tools/signer_set_tool`) without
// depending on either protobuf runtime.
template <typename ProtoSignatureAlgorithm>
inline std::optional<bssl::SignatureAlgorithm>
SignerSignatureAlgorithmToBsslSignatureAlgorithm(
    ProtoSignatureAlgorithm signature_algorithm) {
  switch (signature_algorithm) {
    case ProtoSignatureAlgorithm::SIGNATURE_ALGORITHM_ML_DSA44:
      return bssl::SignatureAlgorithm::kMldsa44;
    case ProtoSignatureAlgorithm::SIGNATURE_ALGORITHM_ML_DSA65:
      return bssl::SignatureAlgorithm::kMldsa65;
    case ProtoSignatureAlgorithm::SIGNATURE_ALGORITHM_ML_DSA87:
      return bssl::SignatureAlgorithm::kMldsa87;
    default:
      return std::nullopt;
  }
}

// Returns the Chrome Root Store MTC CA certificate for the MTC CA with ID
// `ca_id` (the DER encoding of a RELATIVE-OID), cosigner signature algorithm
// `ca_signature_algorithm`, and cosigner key `ca_key` (a DER-encoded
// SubjectPublicKeyInfo), or nullptr on error. The certificate is allocated
// from `pool`, which may be null.
inline bssl::UniquePtr<CRYPTO_BUFFER> EncodeChromeRootStoreMtcCaCertificate(
    bssl::Span<const uint8_t> ca_id,
    bssl::SignatureAlgorithm ca_signature_algorithm,
    bssl::Span<const uint8_t> ca_key,
    CRYPTO_BUFFER_POOL* pool) {
  return bssl::EncodeMtcCaCertificate(ca_id, ca_signature_algorithm, ca_key,
                                      kChromeRootStoreMtcCaMinSerial,
                                      kChromeRootStoreMtcCaMaxSerial, pool);
}

}  // namespace net

#endif  // NET_CERT_CHROME_ROOT_STORE_MTC_CA_CERTIFICATE_H_
