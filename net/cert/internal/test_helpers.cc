// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/cert/internal/test_helpers.h"

#include <limits>
#include <utility>

#include "base/base_paths.h"
#include "base/check.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/files/file_util.h"
#include "base/path_service.h"
#include "net/cert/chrome_root_store_mtc_ca_certificate.h"
#include "net/cert/x509_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/boringssl/src/include/openssl/pool.h"
#include "third_party/boringssl/src/pki/cert_errors.h"
#include "third_party/boringssl/src/pki/pem.h"

namespace net {
bool ReadCertChainFromFile(const std::string& file_path_ascii,
                           bssl::ParsedCertificateList* chain) {
  // Reset all the out parameters to their defaults.
  chain->clear();

  std::string file_data = ReadTestFileToString(file_path_ascii);
  if (file_data.empty()) {
    return false;
  }

  std::vector<std::string> pem_headers = {"CERTIFICATE"};

  bssl::PEMTokenizer pem_tokenizer(file_data, pem_headers);
  while (pem_tokenizer.GetNext()) {
    const std::string& block_data = pem_tokenizer.data();

    bssl::CertErrors errors;
    if (!bssl::ParsedCertificate::CreateAndAddToVector(
            bssl::UniquePtr<CRYPTO_BUFFER>(CRYPTO_BUFFER_new(
                reinterpret_cast<const uint8_t*>(block_data.data()),
                block_data.size(), nullptr)),
            {}, chain, &errors)) {
      ADD_FAILURE() << errors.ToDebugString();
      return false;
    }
  }

  return true;
}

std::shared_ptr<const bssl::ParsedCertificate> ReadCertFromFile(
    const std::string& file_path_ascii) {
  bssl::ParsedCertificateList chain;
  if (!ReadCertChainFromFile(file_path_ascii, &chain)) {
    return nullptr;
  }
  if (chain.size() != 1) {
    return nullptr;
  }
  return chain[0];
}

std::string ReadTestFileToString(const std::string& file_path_ascii) {
  // Compute the full path, relative to the src/ directory.
  base::FilePath src_root;
  base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &src_root);
  base::FilePath filepath = src_root.AppendASCII(file_path_ascii);

  // Read the full contents of the file.
  std::string file_data;
  if (!base::ReadFileToString(filepath, &file_data)) {
    ADD_FAILURE() << "Couldn't read file: " << filepath.value();
    return std::string();
  }

  return file_data;
}

std::shared_ptr<const bssl::ParsedCertificate> CreateMtcCaCertificateForTesting(
    base::span<const uint8_t> ca_id,
    bssl::SignatureAlgorithm ca_signature_algorithm,
    base::span<const uint8_t> ca_key) {
  bssl::UniquePtr<CRYPTO_BUFFER> der = EncodeChromeRootStoreMtcCaCertificate(
      ca_id, ca_signature_algorithm, ca_key, x509_util::GetBufferPool());
  if (!der) {
    return nullptr;
  }
  return bssl::ParsedCertificate::Create(
      std::move(der), x509_util::DefaultParseCertificateOptions(),
      /*errors=*/nullptr);
}

bssl::CertificateTrust MtcCaTrustForTesting(
    std::vector<bssl::LogTrustedSubtrees> log_trusted_subtrees) {
  bssl::CertificateTrust trust = bssl::CertificateTrust::ForTrustAnchor();
  trust.trusted_subtrees =
      bssl::TrustedSubtreeSet::Create(std::move(log_trusted_subtrees));
  CHECK(trust.trusted_subtrees);
  return trust;
}

}  // namespace net
