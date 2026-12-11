// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/network/public/cpp/signed_certificate_timestamp_mojom_traits.h"

#include <stdint.h>

#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/cert/signed_certificate_timestamp.h"
#include "services/network/public/mojom/signed_certificate_timestamp.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/boringssl/src/include/openssl/ssl.h"

namespace network {
namespace {

// The signature scheme is passed through uninterpreted, so values that are not
// implemented (or not assigned) must round-trip too.
TEST(DigitallySignedTraitsTest, Roundtrips) {
  for (uint16_t scheme : {
           uint16_t{0x0000},
           uint16_t{SSL_SIGN_RSA_PKCS1_SHA256},
           uint16_t{SSL_SIGN_ECDSA_SECP256R1_SHA256},
           uint16_t{SSL_SIGN_ML_DSA_44},
           uint16_t{0xffff},
       }) {
    net::ct::DigitallySigned original;
    original.signature_scheme = scheme;
    original.signature_data.assign(5, static_cast<char>(scheme & 0xff));

    net::ct::DigitallySigned copied;
    EXPECT_TRUE(mojo::test::SerializeAndDeserialize<mojom::DigitallySigned>(
        original, copied))
        << "with signature_scheme " << scheme;
    EXPECT_EQ(original.signature_scheme, copied.signature_scheme);
    EXPECT_EQ(original.signature_data, copied.signature_data);
  }
}

TEST(DigitallySignedTraitsTest, EmptySignatureRejected) {
  net::ct::DigitallySigned original;
  original.signature_scheme = SSL_SIGN_ECDSA_SECP256R1_SHA256;
  original.signature_data.clear();

  net::ct::DigitallySigned copied;
  EXPECT_FALSE(mojo::test::SerializeAndDeserialize<mojom::DigitallySigned>(
      original, copied));
}

}  // namespace
}  // namespace network
