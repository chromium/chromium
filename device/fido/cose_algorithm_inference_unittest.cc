// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/fido/cose_algorithm_inference.h"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "device/fido/public/fido_constants.h"
#include "device/fido/virtual_fido_device.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/boringssl/src/include/openssl/ec.h"
#include "third_party/boringssl/src/include/openssl/ec_key.h"
#include "third_party/boringssl/src/include/openssl/ecdsa.h"
#include "third_party/boringssl/src/include/openssl/nid.h"

namespace device {

namespace {

TEST(CoseAlgorithmInferenceTest, RealSignatures) {
  constexpr CoseAlgorithmIdentifier kAlgorithms[] = {
      CoseAlgorithmIdentifier::kEs256,   CoseAlgorithmIdentifier::kEs384,
      CoseAlgorithmIdentifier::kRs256,   CoseAlgorithmIdentifier::kEdDSA,
      CoseAlgorithmIdentifier::kMlDsa44, CoseAlgorithmIdentifier::kMlDsa65,
      CoseAlgorithmIdentifier::kMlDsa87,
  };
  constexpr uint8_t kMessage[] = {1, 2, 3, 4};

  for (CoseAlgorithmIdentifier algo : kAlgorithms) {
    VirtualFidoDevice::PrivateKey key(algo);
    const std::vector<uint8_t> signature = key.Sign(kMessage);
    EXPECT_EQ(InferCoseAlgorithmFromSignature(signature), algo);
  }

  // TODO(crbug.com/594828948): Add P-521 support to //crypto and
  // VirtualFidoDevice::PrivateKey, then move kEs512 into kAlgorithms above.
  bssl::UniquePtr<EC_KEY> p521(EC_KEY_new_by_curve_name(NID_secp521r1));
  ASSERT_TRUE(EC_KEY_generate_key(p521.get()));
  const std::array<uint8_t, 64> digest = {};
  std::vector<uint8_t> es512_sig(ECDSA_size(p521.get()));
  unsigned int sig_len = 0;
  ASSERT_TRUE(ECDSA_sign(0, digest.data(), digest.size(), es512_sig.data(),
                         &sig_len, p521.get()));
  EXPECT_EQ(
      InferCoseAlgorithmFromSignature(base::span(es512_sig).first(sig_len)),
      CoseAlgorithmIdentifier::kEs512);
}

TEST(CoseAlgorithmInferenceTest, UnknownAndEmpty) {
  EXPECT_EQ(InferCoseAlgorithmFromSignature({}), std::nullopt);
  EXPECT_EQ(InferCoseAlgorithmFromSignature(std::vector<uint8_t>(10, 0xab)),
            std::nullopt);
}

}  // namespace

}  // namespace device
