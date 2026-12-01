// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_CERT_INTERNAL_TEST_HELPERS_H_
#define NET_CERT_INTERNAL_TEST_HELPERS_H_

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/boringssl/src/pki/merkle_tree.h"
#include "third_party/boringssl/src/pki/parsed_certificate.h"
#include "third_party/boringssl/src/pki/signature_algorithm.h"
#include "third_party/boringssl/src/pki/trust_store.h"

namespace net {

// Reads a certificate chain from |file_path_ascii|
bool ReadCertChainFromFile(const std::string& file_path_ascii,
                           bssl::ParsedCertificateList* chain);

// Reads a certificate from |file_path_ascii|. Returns nullptr if the file
// contained more that one certificate.
std::shared_ptr<const bssl::ParsedCertificate> ReadCertFromFile(
    const std::string& file_path_ascii);

// Reads a data file relative to the src root directory.
std::string ReadTestFileToString(const std::string& file_path_ascii);

// Returns an MTC CA certificate with CA ID `ca_id` (the DER encoding of the
// relative OID), CA cosigner signature algorithm `ca_signature_algorithm`, and
// CA cosigner key `ca_key` (a DER-encoded SubjectPublicKeyInfo), encoded with
// EncodeChromeRootStoreMtcCaCertificate() as TrustStoreChrome does for Chrome
// Root Store MTC CAs. Returns nullptr on error.
std::shared_ptr<const bssl::ParsedCertificate> CreateMtcCaCertificateForTesting(
    base::span<const uint8_t> ca_id,
    bssl::SignatureAlgorithm ca_signature_algorithm,
    base::span<const uint8_t> ca_key);

// Returns the trust for an MTC CA trust anchor with trusted subtrees
// `log_trusted_subtrees`, which must be valid.
bssl::CertificateTrust MtcCaTrustForTesting(
    std::vector<bssl::LogTrustedSubtrees> log_trusted_subtrees);

}  // namespace net

#endif  // NET_CERT_INTERNAL_TEST_HELPERS_H_
