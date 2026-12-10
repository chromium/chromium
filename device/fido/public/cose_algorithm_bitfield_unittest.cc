// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/fido/public/cose_algorithm_bitfield.h"

#include <cstdint>

#include "base/containers/span.h"
#include "device/fido/public/fido_constants.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace device {
namespace {

TEST(CoseAlgorithmBitfieldTest, BitfieldEncoding) {
  EXPECT_EQ(CoseAlgorithmsToBitfield({}), 0);

  static constexpr int32_t kKnown[] = {
      static_cast<int32_t>(CoseAlgorithmIdentifier::kEs256),
      static_cast<int32_t>(CoseAlgorithmIdentifier::kEs256),
      static_cast<int32_t>(CoseAlgorithmIdentifier::kMlDsa65),
  };
  EXPECT_EQ(CoseAlgorithmsToBitfield(kKnown),
            kCoseAlgorithmBitEs256 | kCoseAlgorithmBitMlDsa65);

  static constexpr int32_t kUnknown = 99999;
  EXPECT_EQ(CoseAlgorithmsToBitfield(base::span_from_ref(kUnknown)),
            kCoseAlgorithmBitUnknown);
}

}  // namespace
}  // namespace device
