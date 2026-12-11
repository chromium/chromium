// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/cert/signed_certificate_timestamp.h"

#include <stdint.h>

#include <string>

#include "base/pickle.h"
#include "net/cert/ct_sct_to_string.h"
#include "net/test/ct_test_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/boringssl/src/include/openssl/ssl.h"

namespace net::ct {

namespace {

const char kLogDescription[] = "somelog";

class SignedCertificateTimestampTest : public ::testing::Test {
 public:
  void SetUp() override {
    GetX509CertSCT(&sample_sct_);
    sample_sct_->origin = SignedCertificateTimestamp::SCT_FROM_OCSP_RESPONSE;
    sample_sct_->log_description = kLogDescription;
  }

 protected:
  scoped_refptr<SignedCertificateTimestamp> sample_sct_;
};

TEST_F(SignedCertificateTimestampTest, PicklesAndUnpickles) {
  base::Pickle pickle;

  sample_sct_->Persist(&pickle);
  base::PickleIterator iter(pickle);

  scoped_refptr<SignedCertificateTimestamp> unpickled_sct(
      SignedCertificateTimestamp::CreateFromPickle(&iter));

  SignedCertificateTimestamp::LessThan less_than;

  ASSERT_FALSE(less_than(sample_sct_, unpickled_sct));
  ASSERT_FALSE(less_than(unpickled_sct, sample_sct_));
  ASSERT_EQ(sample_sct_->origin, unpickled_sct->origin);
  ASSERT_EQ(sample_sct_->log_description, unpickled_sct->log_description);
  EXPECT_EQ(sample_sct_->signature.signature_scheme,
            unpickled_sct->signature.signature_scheme);
}

// The pickle format stores the scheme as two separate bytes. Check that a
// scheme whose bytes are not a valid TLS 1.2 (hash, signature) pair survives.
TEST_F(SignedCertificateTimestampTest, PicklesAndUnpicklesMldsaScheme) {
  sample_sct_->signature.signature_scheme = SSL_SIGN_ML_DSA_65;
  base::Pickle pickle;
  sample_sct_->Persist(&pickle);

  base::PickleIterator iter(pickle);
  scoped_refptr<SignedCertificateTimestamp> unpickled_sct =
      SignedCertificateTimestamp::CreateFromPickle(&iter);
  ASSERT_TRUE(unpickled_sct);
  EXPECT_EQ(unpickled_sct->signature.signature_scheme, SSL_SIGN_ML_DSA_65);
}

TEST_F(SignedCertificateTimestampTest, SignatureSchemeToString) {
  EXPECT_EQ(SignatureSchemeToString(SSL_SIGN_RSA_PKCS1_SHA256),
            "rsa_pkcs1_sha256");
  // RFC 6962 uses the TLS 1.2 meaning of ECDSA code points, which do not imply
  // a curve.
  EXPECT_EQ(SignatureSchemeToString(SSL_SIGN_ECDSA_SECP256R1_SHA256),
            "ecdsa_sha256");
  EXPECT_EQ(SignatureSchemeToString(SSL_SIGN_ML_DSA_44), "mldsa44");

  // Code points without a name are printed in hex.
  EXPECT_EQ(SignatureSchemeToString(0x0000), "0x0000");
  EXPECT_EQ(SignatureSchemeToString(0xffff), "0xffff");
}

TEST_F(SignedCertificateTimestampTest, HashAndSignatureAlgorithmToString) {
  EXPECT_EQ(HashAlgorithmToString(SSL_SIGN_RSA_PKCS1_SHA256), "SHA-256");
  EXPECT_EQ(SignatureAlgorithmToString(SSL_SIGN_RSA_PKCS1_SHA256), "RSA");

  EXPECT_EQ(HashAlgorithmToString(SSL_SIGN_ECDSA_SECP256R1_SHA256), "SHA-256");
  EXPECT_EQ(SignatureAlgorithmToString(SSL_SIGN_ECDSA_SECP256R1_SHA256),
            "ECDSA");

  // Schemes that are not implemented are not distinguished from schemes that
  // are not recognized.
  for (uint16_t scheme : {
           uint16_t{0x0000},
           uint16_t{SSL_SIGN_ECDSA_SECP384R1_SHA384},
           uint16_t{SSL_SIGN_ML_DSA_44},
           uint16_t{0xffff},
       }) {
    SCOPED_TRACE(scheme);
    EXPECT_EQ(HashAlgorithmToString(scheme), "Unknown");
    EXPECT_EQ(SignatureAlgorithmToString(scheme), "Unknown");
  }
}

TEST_F(SignedCertificateTimestampTest, SCTsWithDifferentOriginsNotEqual) {
  scoped_refptr<SignedCertificateTimestamp> another_sct;
  GetX509CertSCT(&another_sct);
  another_sct->origin = SignedCertificateTimestamp::SCT_FROM_TLS_EXTENSION;

  SignedCertificateTimestamp::LessThan less_than;

  ASSERT_TRUE(less_than(sample_sct_, another_sct) ||
              less_than(another_sct, sample_sct_));
}

}  // namespace

}  // namespace net::ct
