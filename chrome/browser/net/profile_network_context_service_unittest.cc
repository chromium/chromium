// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/net/profile_network_context_service.h"

#include <stdint.h>

#include <limits>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/time/time.h"
#include "crypto/keypair.h"
#include "net/cert/x509_util.h"
#include "net/test/cert_builder.h"
#include "services/network/public/mojom/cert_verifier_service_updater.mojom.h"
#include "services/network/public/mojom/ssl_config.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/boringssl/src/include/openssl/pool.h"
#include "third_party/boringssl/src/pki/encode_certificate.h"
#include "third_party/boringssl/src/pki/signature_algorithm.h"

namespace {

using testing::ElementsAre;
using testing::IsEmpty;

std::vector<uint8_t> CreateTestMtcCaDer(base::span<const uint8_t> ca_id) {
  auto key = crypto::keypair::PrivateKey::GenerateEcP256();
  std::vector<uint8_t> spki = key.ToSubjectPublicKeyInfo();
  bssl::UniquePtr<CRYPTO_BUFFER> der = bssl::EncodeMtcCaCertificate(
      ca_id, bssl::SignatureAlgorithm::kEcdsaSha256, spki,
      /*min_serial=*/uint64_t{1} << 48,
      /*max_serial=*/std::numeric_limits<uint64_t>::max(), /*pool=*/nullptr);
  CHECK(der);
  return base::ToVector(net::x509_util::CryptoBufferAsSpan(der.get()));
}

std::vector<uint8_t> CreateTestClassicCertDer() {
  auto [leaf, root] = net::CertBuilder::CreateSimpleChain2();
  return base::ToVector(
      net::x509_util::CryptoBufferAsSpan(root->GetCertBuffer()));
}

TEST(ProfileNetworkContextServiceTest, ExtractMtcCaTrustAnchorIDsEmpty) {
  auto additional_certs = cert_verifier::mojom::AdditionalCertificates::New();
  EXPECT_THAT(ProfileNetworkContextService::ExtractMtcCaTrustAnchorIDs(
                  *additional_certs),
              IsEmpty());
}

TEST(ProfileNetworkContextServiceTest,
     ExtractMtcCaTrustAnchorIDsAllTrustAnchorLists) {
  const std::vector<uint8_t> kTai1 = {0x01, 0x01};
  const std::vector<uint8_t> kTai2 = {0x02, 0x02};
  const std::vector<uint8_t> kTai3 = {0x03, 0x03};
  const std::vector<uint8_t> kTai4 = {0x04, 0x04};
  const std::vector<uint8_t> kTaiHint = {0x05, 0x05};
  const std::vector<uint8_t> kTaiLeaf = {0x06, 0x06};

  auto additional_certs = cert_verifier::mojom::AdditionalCertificates::New();

  // Add in reverse order to also test sorting.
  additional_certs->trust_anchors.push_back(CreateTestMtcCaDer(kTai4));
  additional_certs->trust_anchors_with_enforced_constraints.push_back(
      CreateTestMtcCaDer(kTai3));

  auto constrained = cert_verifier::mojom::CertWithConstraints::New();
  constrained->certificate = CreateTestMtcCaDer(kTai2);
  constrained->permitted_dns_names.push_back("example.com");
  additional_certs->trust_anchors_with_additional_constraints.push_back(
      std::move(constrained));

  auto anchor_and_leaf = cert_verifier::mojom::CertWithConstraints::New();
  anchor_and_leaf->certificate = CreateTestMtcCaDer(kTai1);
  additional_certs->trust_anchors_and_leafs.push_back(
      std::move(anchor_and_leaf));

  // Classic cert and invalid DER should be ignored.
  additional_certs->trust_anchors_with_enforced_constraints.push_back(
      CreateTestClassicCertDer());
  additional_certs->trust_anchors.push_back({0xde, 0xad, 0xbe, 0xef});

  // Hints and leaf-only certs should not contribute TAIs.
  additional_certs->all_certificates.push_back(CreateTestMtcCaDer(kTaiHint));
  auto leaf_only = cert_verifier::mojom::CertWithConstraints::New();
  leaf_only->certificate = CreateTestMtcCaDer(kTaiLeaf);
  additional_certs->trust_leafs.push_back(std::move(leaf_only));

  // Duplicate CA ID should be deduplicated.
  additional_certs->trust_anchors.push_back(CreateTestMtcCaDer(kTai2));

  EXPECT_THAT(ProfileNetworkContextService::ExtractMtcCaTrustAnchorIDs(
                  *additional_certs),
              ElementsAre(kTai1, kTai2, kTai3, kTai4));
}

TEST(ProfileNetworkContextServiceTest, MergeTrustAnchorIDsEmptyAdditional) {
  const std::vector<uint8_t> kGlobalTai = {0x01, 0x02};
  auto config = network::mojom::SSLConfig::New();
  config->trust_anchor_ids =
      net::x509_util::EncodeTlsRequestedTrustAnchorIDList({kGlobalTai});

  ProfileNetworkContextService::MergeTrustAnchorIDs({}, config.get());

  EXPECT_THAT(net::x509_util::ParseTlsTrustAnchorIDs(config->trust_anchor_ids),
              ElementsAre(kGlobalTai));
  EXPECT_FALSE(config->time_bound_trust_anchor_ids);
}

TEST(ProfileNetworkContextServiceTest, MergeTrustAnchorIDsIntoEmptyGlobal) {
  const std::vector<uint8_t> kLocalTai1 = {0x03, 0x04};
  const std::vector<uint8_t> kLocalTai2 = {0x01, 0x02};
  auto config = network::mojom::SSLConfig::New();

  ProfileNetworkContextService::MergeTrustAnchorIDs({kLocalTai1, kLocalTai2},
                                                    config.get());

  EXPECT_THAT(net::x509_util::ParseTlsTrustAnchorIDs(config->trust_anchor_ids),
              ElementsAre(kLocalTai2, kLocalTai1));
  EXPECT_FALSE(config->time_bound_trust_anchor_ids);
}

TEST(ProfileNetworkContextServiceTest,
     MergeTrustAnchorIDsDeduplicatesAndUpdatesTimeBound) {
  const std::vector<uint8_t> kGlobalTai = {0x01, 0x02};
  const std::vector<uint8_t> kLandmarkTai = {0x02, 0x03};
  const std::vector<uint8_t> kLocalTai = {0x03, 0x04};
  const base::Time kMaxUsableTime = base::Time::Now() + base::Days(7);

  auto config = network::mojom::SSLConfig::New();
  config->trust_anchor_ids =
      net::x509_util::EncodeTlsRequestedTrustAnchorIDList({kGlobalTai});
  config->time_bound_trust_anchor_ids =
      network::mojom::TimeBoundTrustAnchorIDs::New();
  config->time_bound_trust_anchor_ids->max_usable_time = kMaxUsableTime;
  config->time_bound_trust_anchor_ids->trust_anchor_ids =
      net::x509_util::EncodeTlsRequestedTrustAnchorIDList(
          {kGlobalTai, kLandmarkTai});

  // Include kGlobalTai as a duplicate alongside kLocalTai.
  ProfileNetworkContextService::MergeTrustAnchorIDs({kGlobalTai, kLocalTai},
                                                    config.get());

  EXPECT_THAT(net::x509_util::ParseTlsTrustAnchorIDs(config->trust_anchor_ids),
              ElementsAre(kGlobalTai, kLocalTai));
  ASSERT_TRUE(config->time_bound_trust_anchor_ids);
  EXPECT_EQ(config->time_bound_trust_anchor_ids->max_usable_time,
            kMaxUsableTime);
  EXPECT_THAT(net::x509_util::ParseTlsTrustAnchorIDs(
                  config->time_bound_trust_anchor_ids->trust_anchor_ids),
              ElementsAre(kGlobalTai, kLandmarkTai, kLocalTai));
}

}  // namespace
