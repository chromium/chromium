// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/cert/internal/system_trust_store.h"

#include "base/strings/string_view_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "crypto/keypair.h"
#include "net/base/features.h"
#include "net/cert/internal/test_helpers.h"
#include "net/cert/x509_certificate.h"
#include "net/cert/x509_util.h"
#include "net/net_buildflags.h"
#include "net/test/cert_builder.h"
#include "net/test/cert_test_util.h"
#include "net/test/chrome_root_store_test_util.h"
#include "net/test/test_data_directory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/boringssl/src/include/openssl/span.h"
#include "third_party/boringssl/src/pki/parsed_certificate.h"
#include "third_party/boringssl/src/pki/signature_algorithm.h"
#include "third_party/boringssl/src/pki/trust_store.h"

#if BUILDFLAG(CHROME_ROOT_STORE_SUPPORTED)
#include <vector>

#include "net/cert/internal/platform_trust_store.h"
#include "net/cert/internal/trust_store_chrome.h"
#include "net/cert/root_store_proto_lite/root_store.pb.h"
#include "net/cert/root_store_proto_lite/signer_set.pb.h"
#endif  // CHROME_ROOT_STORE_SUPPORTED

namespace net {

#if BUILDFLAG(CHROME_ROOT_STORE_SUPPORTED)
#include "net/data/ssl/chrome_root_store/chrome-root-store-test-data-inc.cc"  // nogncheck

class TestPlatformTrustStore : public PlatformTrustStore {
 public:
  explicit TestPlatformTrustStore(std::unique_ptr<bssl::TrustStore> trust_store)
      : trust_store_(std::move(trust_store)) {}

  void SyncGetIssuersOf(const bssl::ParsedCertificate* cert,
                        bssl::ParsedCertificateList* issuers) override {
    trust_store_->SyncGetIssuersOf(cert, issuers);
  }

  // bssl::TrustStore implementation:
  bssl::CertificateTrust GetTrust(
      const bssl::ParsedCertificate* cert) override {
    return trust_store_->GetTrust(cert);
  }

  // net::PlatformTrustStore implementation:
  std::vector<net::PlatformTrustStore::CertWithTrust> GetAllUserAddedCerts()
      override {
    return {};
  }

 private:
  std::unique_ptr<bssl::TrustStore> trust_store_;
};

TEST(SystemTrustStoreChrome, SystemDistrustOverridesChromeTrust) {
  CertificateList certs = CreateCertificateListFromFile(
      GetTestNetDataDirectory().AppendASCII("ssl/chrome_root_store"),
      "test_store.certs", X509Certificate::FORMAT_PEM_CERT_SEQUENCE);
  ASSERT_GE(certs.size(), 1u);

  std::shared_ptr<const bssl::ParsedCertificate> root =
      x509_util::CreateParsedCertificate(bssl::UpRef(certs[0]->cert_buffer()),
                                         nullptr);
  ASSERT_TRUE(root);

  auto test_system_trust_store = std::make_unique<bssl::TrustStoreInMemory>();
  auto* test_system_trust_store_ptr = test_system_trust_store.get();

  std::unique_ptr<TrustStoreChrome> test_trust_store_chrome =
      TrustStoreChrome::CreateTrustStoreForTesting(
          base::span<const ChromeRootCertInfo>(kChromeRootCertList),
          base::span(kEutlRootCertList),
          /*version=*/1);

  std::unique_ptr<net::PlatformTrustStore> test_platform_trust_store =
      std::make_unique<TestPlatformTrustStore>(
          std::move(test_system_trust_store));

  std::unique_ptr<SystemTrustStore> system_trust_store_chrome =
      CreateSystemTrustStoreChromeForTesting(
          std::move(test_trust_store_chrome),
          std::move(test_platform_trust_store));

  // With no trust settings in the fake system trust store, the cert is trusted
  // by the test chrome root store.
  EXPECT_TRUE(system_trust_store_chrome->GetTrustStore()
                  ->GetTrust(root.get())
                  .IsTrustAnchor());

  // Adding a distrust entry in the fake system trust store should override the
  // trust in the chrome root store.
  test_system_trust_store_ptr->AddDistrustedCertificateForTest(root);
  EXPECT_TRUE(system_trust_store_chrome->GetTrustStore()
                  ->GetTrust(root.get())
                  .IsDistrusted());
}

TEST(SystemTrustStoreChrome, SystemLeafTrustDoesNotOverrideChromeTrust) {
  CertificateList certs = CreateCertificateListFromFile(
      GetTestNetDataDirectory().AppendASCII("ssl/chrome_root_store"),
      "test_store.certs", X509Certificate::FORMAT_PEM_CERT_SEQUENCE);
  ASSERT_GE(certs.size(), 1u);

  std::shared_ptr<const bssl::ParsedCertificate> root =
      x509_util::CreateParsedCertificate(bssl::UpRef(certs[0]->cert_buffer()),
                                         nullptr);
  ASSERT_TRUE(root);

  auto test_system_trust_store = std::make_unique<bssl::TrustStoreInMemory>();
  auto* test_system_trust_store_ptr = test_system_trust_store.get();

  std::unique_ptr<TrustStoreChrome> test_trust_store_chrome =
      TrustStoreChrome::CreateTrustStoreForTesting(
          base::span<const ChromeRootCertInfo>(kChromeRootCertList),
          base::span(kEutlRootCertList),
          /*version=*/1);

  std::unique_ptr<net::PlatformTrustStore> test_platform_trust_store =
      std::make_unique<TestPlatformTrustStore>(
          std::move(test_system_trust_store));

  std::unique_ptr<SystemTrustStore> system_trust_store_chrome =
      CreateSystemTrustStoreChromeForTesting(
          std::move(test_trust_store_chrome),
          std::move(test_platform_trust_store));

  // With no trust settings in the fake system trust store, the cert is trusted
  // by the test chrome root store.
  EXPECT_TRUE(system_trust_store_chrome->GetTrustStore()
                  ->GetTrust(root.get())
                  .IsTrustAnchor());

  // Adding the certificate to the fake system store as a trusted leaf doesn't
  // matter, the trust in the chrome root store is still preferred.
  test_system_trust_store_ptr->AddCertificate(
      root, bssl::CertificateTrust::ForTrustedLeaf());
  EXPECT_TRUE(system_trust_store_chrome->GetTrustStore()
                  ->GetTrust(root.get())
                  .IsTrustAnchor());
  EXPECT_FALSE(system_trust_store_chrome->GetTrustStore()
                   ->GetTrust(root.get())
                   .IsTrustLeaf());
}

TEST(SystemTrustStoreChrome, DefaultVersions) {
  std::unique_ptr<SystemTrustStore> system_trust_store =
      CreateChromeOnlySystemTrustStore(std::make_unique<TrustStoreChrome>());

  EXPECT_EQ(system_trust_store->chrome_root_store_version(),
            net::CompiledChromeRootStoreVersion());
  EXPECT_EQ(system_trust_store->mtc_metadata_update_time(), std::nullopt);
}

TEST(SystemTrustStoreChrome, KnownRootsFromRootStoreProto) {
  base::test::ScopedFeatureList scoped_feature_list{features::kVerifyMTCs};

  static constexpr uint8_t kMtcCaId[] = {0x09, 0x08, 0x07};
  static constexpr uint8_t kMtcCaPlants05Id[] = {0x09, 0x08, 0x08};
  static constexpr uint8_t kUnknownMtcCaId[] = {0x02, 0x03, 0x04};
  const std::vector<uint8_t> mtc_ca_key = test::MakeTestMtcCaKey();
  int64_t crs_version = net::CompiledChromeRootStoreVersion();
  auto [unused_leaf, root] = net::CertBuilder::CreateSimpleChain2();

  chrome_root_store::RootStore root_store_proto;
  root_store_proto.set_version_major(++crs_version);

  chrome_root_store::TrustAnchor* anchor = root_store_proto.add_trust_anchors();
  anchor->set_der(root->GetDER());
  std::optional<ChromeRootStoreData> root_store_data =
      ChromeRootStoreData::CreateFromRootStoreProto(root_store_proto);
  ASSERT_TRUE(root_store_data);

  chrome_root_store::SignerSet signer_set;
  test::AddSignerSetIssuer(signer_set, kMtcCaId, "op1", std::nullopt)
      ->set_spec_version(chrome_root_store::SPEC_VERSION_DRAFT07);
  test::AddSignerSetIssuer(signer_set, kMtcCaPlants05Id, "op2", std::nullopt)
      ->set_spec_version(chrome_root_store::SPEC_VERSION_DRAFT05);
  std::optional<ChromeRootStoreSignerSet> parsed_set =
      ChromeRootStoreSignerSet::CreateFromProto(signer_set);
  ASSERT_TRUE(parsed_set);
  root_store_data->SetSignerSet(*parsed_set);

  std::unique_ptr<SystemTrustStore> system_trust_store =
      CreateChromeOnlySystemTrustStore(std::make_unique<TrustStoreChrome>(
          &*root_store_data, /*mtc_metadata=*/nullptr));

  EXPECT_EQ(system_trust_store->chrome_root_store_version(), crs_version);

  // The traditional anchor and MTC anchor that were added from the protos
  // should be recognized as known roots.
  {
    std::shared_ptr<const bssl::ParsedCertificate> parsed_root =
        x509_util::CreateParsedCertificate(bssl::UpRef(root->GetCertBuffer()),
                                           nullptr);
    ASSERT_TRUE(parsed_root);
    EXPECT_TRUE(system_trust_store->IsKnownRoot(parsed_root.get()));
  }
  {
    std::shared_ptr<const bssl::ParsedCertificate> mtc_ca_cert =
        CreateMtcCaCertificateForTesting(
            kMtcCaId, bssl::SignatureAlgorithm::kMldsa44, mtc_ca_key);
    ASSERT_TRUE(mtc_ca_cert);
    EXPECT_TRUE(system_trust_store->IsKnownRoot(mtc_ca_cert.get()));
  }
  {
    // MTC CAs are matched by certificate, so an MTC CA certificate with the
    // same CA ID but a different key is not a known root.
    std::shared_ptr<const bssl::ParsedCertificate> mtc_ca_cert =
        CreateMtcCaCertificateForTesting(
            kMtcCaId, bssl::SignatureAlgorithm::kMldsa44,
            crypto::keypair::PrivateKey::GenerateMldsa44()
                .ToSubjectPublicKeyInfo());
    ASSERT_TRUE(mtc_ca_cert);
    EXPECT_FALSE(system_trust_store->IsKnownRoot(mtc_ca_cert.get()));
  }
  {
    // The draft-05 issuer is ignored, since draft-05 is no longer supported.
    std::shared_ptr<const bssl::ParsedCertificate> mtc_ca_cert =
        CreateMtcCaCertificateForTesting(
            kMtcCaPlants05Id, bssl::SignatureAlgorithm::kMldsa44, mtc_ca_key);
    ASSERT_TRUE(mtc_ca_cert);
    EXPECT_FALSE(system_trust_store->IsKnownRoot(mtc_ca_cert.get()));
  }

  {
    // A different anchor and MTC CA should not be known roots.
    auto [unused_leaf2, root2] = net::CertBuilder::CreateSimpleChain2();
    std::shared_ptr<const bssl::ParsedCertificate> parsed_root2 =
        x509_util::CreateParsedCertificate(bssl::UpRef(root2->GetCertBuffer()),
                                           nullptr);
    ASSERT_TRUE(parsed_root2);
    EXPECT_FALSE(system_trust_store->IsKnownRoot(parsed_root2.get()));

    std::shared_ptr<const bssl::ParsedCertificate> mtc_ca_cert2 =
        CreateMtcCaCertificateForTesting(
            kUnknownMtcCaId, bssl::SignatureAlgorithm::kMldsa44, mtc_ca_key);
    ASSERT_TRUE(mtc_ca_cert2);
    EXPECT_FALSE(system_trust_store->IsKnownRoot(mtc_ca_cert2.get()));
  }
}
#endif  // CHROME_ROOT_STORE_SUPPORTED
        //
}  // namespace net
