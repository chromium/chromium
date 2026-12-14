// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/cert/strong_key_requirements.h"

#include <string>
#include <string_view>

#include "base/build_time.h"
#include "base/memory/scoped_refptr.h"
#include "base/time/time.h"
#include "crypto/keypair.h"
#include "net/cert/strong_key_requirements_test_util.h"
#include "net/cert/x509_certificate.h"
#include "net/test/cert_builder.h"
#include "net/test/test_data_directory.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace net {

namespace {

constexpr char kStrongKeyHost[] = "strong-key-preloaded.test";
constexpr char kIncludeSubdomainsHost[] =
    "include-subdomains-strong-key-preloaded.test";
constexpr char kUnlistedHost[] = "example.test";

void SetKeyFromTestFile(CertBuilder* builder, std::string_view filename) {
  ASSERT_TRUE(
      builder->UseKeyFromFile(GetTestCertsDirectory().AppendASCII(filename)));
}

TEST(StrongKeyRequirementsTest, PreloadedLookup) {
  ScopedPreloadedStrongKeysSource scoped_source;
  const base::Time now = base::Time::Now();

  EXPECT_TRUE(RequiresStrongKey(kStrongKeyHost, now));
  EXPECT_FALSE(RequiresStrongKey("sub.strong-key-preloaded.test", now));

  EXPECT_TRUE(RequiresStrongKey(kIncludeSubdomainsHost, now));
  EXPECT_TRUE(RequiresStrongKey(
      "sub.include-subdomains-strong-key-preloaded.test", now));
  EXPECT_TRUE(RequiresStrongKey(
      "a.b.include-subdomains-strong-key-preloaded.test", now));

  static constexpr char kSingleLabelHost[] = "strong-key-example";
  EXPECT_TRUE(RequiresStrongKey(kSingleLabelHost, now));
  EXPECT_FALSE(RequiresStrongKey("sub.strong-key-example", now));

  // Case-insensitive and trailing dot normalization.
  EXPECT_TRUE(RequiresStrongKey("STRONG-KEY-PRELOADED.TEST", now));
  EXPECT_TRUE(RequiresStrongKey("strong-key-preloaded.test.", now));
  EXPECT_TRUE(RequiresStrongKey(
      "SUB.INCLUDE-SUBDOMAINS-STRONG-KEY-PRELOADED.TEST.", now));

  // Unlisted, empty, and invalid hostnames.
  EXPECT_FALSE(RequiresStrongKey(kUnlistedHost, now));
  EXPECT_FALSE(RequiresStrongKey("", now));
  EXPECT_FALSE(RequiresStrongKey(".", now));
  EXPECT_FALSE(RequiresStrongKey("127.0.0.1", now));
  EXPECT_FALSE(RequiresStrongKey("strong-key-preloaded.test..", now));
}

TEST(StrongKeyRequirementsTest, StaleBuildDisablesPreloadedList) {
  const base::Time build_time = base::GetBuildTime();
  const base::Time timely_time = build_time + base::Days(69);
  const base::Time stale_time = build_time + base::Days(70);

  // Without the always-timely override, builds 10 weeks or older disable the
  // preloaded list.
  {
    ScopedPreloadedStrongKeysSource scoped_source(
        /*always_timely_for_testing=*/false);
    EXPECT_TRUE(RequiresStrongKey(kStrongKeyHost, timely_time));
    EXPECT_TRUE(RequiresStrongKey(kIncludeSubdomainsHost, timely_time));

    EXPECT_FALSE(RequiresStrongKey(kStrongKeyHost, stale_time));
    EXPECT_FALSE(RequiresStrongKey(kIncludeSubdomainsHost, stale_time));
  }

  // With the default always-timely override, the preloaded list stays active
  // even on stale timestamps so unrelated tests do not timebomb on old builds.
  {
    ScopedPreloadedStrongKeysSource scoped_source;
    EXPECT_TRUE(RequiresStrongKey(kStrongKeyHost, stale_time));
    EXPECT_TRUE(RequiresStrongKey(kIncludeSubdomainsHost, stale_time));
  }
}

TEST(StrongKeyRequirementsTest, IsStrongPublicKey) {
  EXPECT_FALSE(IsStrongPublicKey(nullptr));

  struct KeyCase {
    const char* filename;
    bool expected_strong;
  };
  static constexpr KeyCase kCases[] = {
      {"rsa-768-1.key", false},     {"rsa-1024-1.key", false},
      {"rsa-2048-1.key", false},    {"rsa-3072-1.key", true},
      {"rsa-4096-1.key", true},     {"ec-prime256v1-1.key", false},
      {"ec-secp384r1-1.key", true}, {"ec-secp521r1-1.key", true},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.filename);
    auto [leaf, root] = CertBuilder::CreateSimpleChain2();
    ASSERT_TRUE(leaf->UseKeyFromFile(
        GetTestCertsDirectory().AppendASCII(test_case.filename)));
    EXPECT_EQ(test_case.expected_strong, IsStrongPublicKey(leaf->GetKey()));
  }

  EXPECT_TRUE(
      IsStrongPublicKey(crypto::keypair::PrivateKey::GenerateMldsa44().key()));
  EXPECT_TRUE(
      IsStrongPublicKey(crypto::keypair::PrivateKey::GenerateMldsa65().key()));
  EXPECT_TRUE(
      IsStrongPublicKey(crypto::keypair::PrivateKey::GenerateMldsa87().key()));
  EXPECT_FALSE(
      IsStrongPublicKey(crypto::keypair::PrivateKey::GenerateEd25519().key()));
}

TEST(StrongKeyRequirementsTest, CheckStrongKeyRequirementAllPositions) {
  ScopedPreloadedStrongKeysSource scoped_source;
  const base::Time now = base::Time::Now();

  // Null chain fails for listed host, passes for unlisted host.
  EXPECT_FALSE(CheckStrongKeyRequirement(kStrongKeyHost, nullptr, now));
  EXPECT_TRUE(CheckStrongKeyRequirement(kUnlistedHost, nullptr, now));

  // Weak chain passes for unlisted host, fails for listed host.
  scoped_refptr<X509Certificate> weak_chain =
      CreateWeakKeyCertChainForTesting({kStrongKeyHost});
  EXPECT_TRUE(CheckStrongKeyRequirement(kUnlistedHost, weak_chain.get(), now));
  EXPECT_FALSE(
      CheckStrongKeyRequirement(kStrongKeyHost, weak_chain.get(), now));

  // Strong chain passes for listed host.
  scoped_refptr<X509Certificate> strong_chain =
      CreateStrongKeyCertChainForTesting({kStrongKeyHost});
  EXPECT_TRUE(
      CheckStrongKeyRequirement(kStrongKeyHost, strong_chain.get(), now));

  // Mixed strong keys (ECDSA P-384 leaf, RSA-3072 intermediate, ECDSA P-521
  // root) pass.
  {
    auto [leaf, intermediate, root] = CertBuilder::CreateSimpleChain3();
    SetKeyFromTestFile(leaf.get(), "ec-secp384r1-1.key");
    SetKeyFromTestFile(intermediate.get(), "rsa-3072-1.key");
    SetKeyFromTestFile(root.get(), "ec-secp521r1-1.key");
    scoped_refptr<X509Certificate> chain = leaf->GetX509CertificateFullChain();
    EXPECT_TRUE(HasOnlyStrongPublicKeys(*chain));
    EXPECT_TRUE(CheckStrongKeyRequirement(kStrongKeyHost, chain.get(), now));
  }

  // ML-DSA-44 chain passes.
  {
    auto [leaf, root] = CertBuilder::CreateSimpleChain2();
    leaf->GenerateMldsa44Key();
    root->GenerateMldsa44Key();
    scoped_refptr<X509Certificate> chain = leaf->GetX509CertificateFullChain();
    EXPECT_TRUE(HasOnlyStrongPublicKeys(*chain));
    EXPECT_TRUE(CheckStrongKeyRequirement(kStrongKeyHost, chain.get(), now));
  }

  // Weak key in leaf, intermediate, or root each causes the chain to fail.
  for (int weak_pos = 0; weak_pos < 3; ++weak_pos) {
    SCOPED_TRACE(weak_pos);
    auto [leaf, intermediate, root] = CertBuilder::CreateSimpleChain3();
    SetKeyFromTestFile(leaf.get(),
                       weak_pos == 0 ? "rsa-2048-1.key" : "ec-secp384r1-1.key");
    SetKeyFromTestFile(intermediate.get(), weak_pos == 1 ? "ec-prime256v1-2.key"
                                                         : "rsa-3072-2.key");
    SetKeyFromTestFile(root.get(),
                       weak_pos == 2 ? "rsa-2048-3.key" : "rsa-4096-3.key");
    scoped_refptr<X509Certificate> chain = leaf->GetX509CertificateFullChain();
    EXPECT_FALSE(HasOnlyStrongPublicKeys(*chain));
    EXPECT_FALSE(CheckStrongKeyRequirement(kStrongKeyHost, chain.get(), now));
  }
}

}  // namespace

}  // namespace net
