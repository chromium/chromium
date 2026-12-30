// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/media_router/common/providers/cast/certificate/net_trust_store.h"

#include <memory>
#include <string>
#include <vector>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/time/time.h"
#include "net/cert/x509_util.h"
#include "net/test/cert_builder.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/boringssl/src/pki/extended_key_usage.h"
#include "third_party/boringssl/src/pki/parse_certificate.h"
#include "third_party/boringssl/src/pki/trust_store_in_memory.h"
#include "third_party/openscreen/src/cast/common/public/certificate_types.h"
#include "third_party/openscreen/src/platform/base/error.h"

namespace cast_certificate {
namespace {

constexpr openscreen::cast::DateTime kVerifyTime{2026, 6, 1, 0, 0, 0};

void SetFixedValidity(net::CertBuilder* builder) {
  base::Time not_before;
  base::Time not_after;
  CHECK(base::Time::FromUTCString("2025-01-01T00:00:00Z", &not_before));
  CHECK(base::Time::FromUTCString("2027-01-01T00:00:00Z", &not_after));
  builder->SetValidity(not_before, not_after);
}

TEST(NetTrustStoreTest, VerifiesValidDeviceChainAndIntermediate) {
  auto [leaf, intermediate, root] = net::CertBuilder::CreateSimpleChain3();
  SetFixedValidity(root.get());
  SetFixedValidity(intermediate.get());
  SetFixedValidity(leaf.get());
  leaf->SetKeyUsages({bssl::KEY_USAGE_BIT_DIGITAL_SIGNATURE});
  leaf->SetExtendedKeyUsages({bssl::der::Input(bssl::kClientAuth)});

  NetTrustStore store;
  store.AddAnchor(base::as_byte_span(root->GetDER()));

  const std::vector<std::string> chain = {leaf->GetDER(),
                                          intermediate->GetDER()};
  auto device_result = store.FindCertificatePath(chain, kVerifyTime);
  ASSERT_TRUE(device_result.is_value()) << device_result.error();
  EXPECT_EQ(device_result.value().size(), 3u);

  auto crl_result = store.FindCrlSignerPath(chain, kVerifyTime);
  ASSERT_TRUE(crl_result.is_value()) << crl_result.error();
  EXPECT_EQ(crl_result.value().size(), 3u);
}

TEST(NetTrustStoreTest, FindCrlSignerPathAllowsMissingKeyUsage) {
  auto [leaf, root] = net::CertBuilder::CreateSimpleChain2();
  SetFixedValidity(root.get());
  SetFixedValidity(leaf.get());
  leaf->EraseExtension(bssl::der::Input(bssl::kKeyUsageOid));
  leaf->SetExtendedKeyUsages({bssl::der::Input(bssl::kClientAuth)});

  NetTrustStore store;
  store.AddAnchor(base::as_byte_span(root->GetDER()));

  const std::vector<std::string> chain = {leaf->GetDER()};
  auto device_result = store.FindCertificatePath(chain, kVerifyTime);
  ASSERT_TRUE(device_result.is_error());
  EXPECT_EQ(device_result.error().code(),
            openscreen::Error::Code::kErrCertsRestrictions);

  auto crl_result = store.FindCrlSignerPath(chain, kVerifyTime);
  ASSERT_TRUE(crl_result.is_value()) << crl_result.error();
  EXPECT_EQ(crl_result.value().size(), 2u);
}

TEST(NetTrustStoreTest, FindCrlSignerPathAllowsNonDigitalSignatureKeyUsage) {
  auto [leaf, root] = net::CertBuilder::CreateSimpleChain2();
  SetFixedValidity(root.get());
  SetFixedValidity(leaf.get());
  leaf->SetKeyUsages({bssl::KEY_USAGE_BIT_KEY_ENCIPHERMENT});
  leaf->SetExtendedKeyUsages({bssl::der::Input(bssl::kClientAuth)});

  NetTrustStore store;
  store.AddAnchor(base::as_byte_span(root->GetDER()));

  const std::vector<std::string> chain = {leaf->GetDER()};
  auto device_result = store.FindCertificatePath(chain, kVerifyTime);
  ASSERT_TRUE(device_result.is_error());
  EXPECT_EQ(device_result.error().code(),
            openscreen::Error::Code::kErrCertsRestrictions);

  auto crl_result = store.FindCrlSignerPath(chain, kVerifyTime);
  ASSERT_TRUE(crl_result.is_value()) << crl_result.error();
  EXPECT_EQ(crl_result.value().size(), 2u);
}

TEST(NetTrustStoreTest, FindCrlSignerPathAllowsAnyExtendedKeyUsage) {
  auto [leaf, root] = net::CertBuilder::CreateSimpleChain2();
  SetFixedValidity(root.get());
  SetFixedValidity(leaf.get());
  leaf->SetKeyUsages({bssl::KEY_USAGE_BIT_DIGITAL_SIGNATURE});
  leaf->SetExtendedKeyUsages({bssl::der::Input(bssl::kCodeSigning)});

  NetTrustStore store;
  store.AddAnchor(base::as_byte_span(root->GetDER()));

  const std::vector<std::string> chain = {leaf->GetDER()};
  auto device_result = store.FindCertificatePath(chain, kVerifyTime);
  EXPECT_TRUE(device_result.is_error());

  auto crl_result = store.FindCrlSignerPath(chain, kVerifyTime);
  ASSERT_TRUE(crl_result.is_value()) << crl_result.error();
  EXPECT_EQ(crl_result.value().size(), 2u);
}

TEST(NetTrustStoreTest, BorrowedTrustStoreVerifiesBothPaths) {
  auto [leaf, root] = net::CertBuilder::CreateSimpleChain2();
  SetFixedValidity(root.get());
  SetFixedValidity(leaf.get());
  leaf->SetKeyUsages({bssl::KEY_USAGE_BIT_DIGITAL_SIGNATURE});
  leaf->SetExtendedKeyUsages({bssl::der::Input(bssl::kClientAuth)});

  bssl::TrustStoreInMemory raw_store;
  std::shared_ptr<const bssl::ParsedCertificate> root_cert(
      net::x509_util::CreateParsedCertificate(
          net::x509_util::CreateCryptoBuffer(root->GetDER()), nullptr));
  ASSERT_TRUE(root_cert);
  raw_store.AddTrustAnchorWithConstraints(std::move(root_cert));

  NetTrustStore store(&raw_store);
  const std::vector<std::string> chain = {leaf->GetDER()};
  auto device_result = store.FindCertificatePath(chain, kVerifyTime);
  ASSERT_TRUE(device_result.is_value()) << device_result.error();
  EXPECT_EQ(device_result.value().size(), 2u);

  leaf->EraseExtension(bssl::der::Input(bssl::kKeyUsageOid));
  auto crl_result = store.FindCrlSignerPath({leaf->GetDER()}, kVerifyTime);
  ASSERT_TRUE(crl_result.is_value()) << crl_result.error();
  EXPECT_EQ(crl_result.value().size(), 2u);
}

TEST(NetTrustStoreTest, ErrorCasesReturnExpectedCodes) {
  auto [leaf, root] = net::CertBuilder::CreateSimpleChain2();
  SetFixedValidity(root.get());
  SetFixedValidity(leaf.get());
  leaf->SetKeyUsages({bssl::KEY_USAGE_BIT_DIGITAL_SIGNATURE});
  leaf->SetExtendedKeyUsages({bssl::der::Input(bssl::kClientAuth)});

  NetTrustStore empty_store;
  EXPECT_EQ(empty_store.FindCertificatePath({}, kVerifyTime).error().code(),
            openscreen::Error::Code::kErrCertsMissing);
  EXPECT_EQ(empty_store.FindCrlSignerPath({}, kVerifyTime).error().code(),
            openscreen::Error::Code::kErrCertsMissing);

  EXPECT_EQ(empty_store.FindCertificatePath({"not-a-der-cert"}, kVerifyTime)
                .error()
                .code(),
            openscreen::Error::Code::kErrCertsParse);
  EXPECT_EQ(empty_store.FindCrlSignerPath({"not-a-der-cert"}, kVerifyTime)
                .error()
                .code(),
            openscreen::Error::Code::kErrCertsParse);

  const std::vector<std::string> chain = {leaf->GetDER()};
  EXPECT_EQ(empty_store.FindCertificatePath(chain, kVerifyTime).error().code(),
            openscreen::Error::Code::kErrCertsVerifyUntrustedCert);
  EXPECT_EQ(empty_store.FindCrlSignerPath(chain, kVerifyTime).error().code(),
            openscreen::Error::Code::kErrCertsVerifyUntrustedCert);

  NetTrustStore store;
  store.AddAnchor(base::as_byte_span(root->GetDER()));
  constexpr openscreen::cast::DateTime kAfterExpiry{2028, 1, 1, 0, 0, 0};
  EXPECT_EQ(store.FindCertificatePath(chain, kAfterExpiry).error().code(),
            openscreen::Error::Code::kErrCertsDateInvalid);
  EXPECT_EQ(store.FindCrlSignerPath(chain, kAfterExpiry).error().code(),
            openscreen::Error::Code::kErrCertsDateInvalid);
}

}  // namespace
}  // namespace cast_certificate
