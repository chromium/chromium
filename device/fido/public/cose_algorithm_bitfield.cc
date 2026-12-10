// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/fido/public/cose_algorithm_bitfield.h"

#include <cstdint>

#include "base/containers/span.h"
#include "device/fido/public/fido_constants.h"

namespace device {

namespace {

int32_t CoseAlgorithmToBit(int32_t algorithm) {
  switch (static_cast<CoseAlgorithmIdentifier>(algorithm)) {
    case CoseAlgorithmIdentifier::kEs256:
      return kCoseAlgorithmBitEs256;
    case CoseAlgorithmIdentifier::kEs384:
      return kCoseAlgorithmBitEs384;
    case CoseAlgorithmIdentifier::kEs512:
      return kCoseAlgorithmBitEs512;
    case CoseAlgorithmIdentifier::kRs256:
      return kCoseAlgorithmBitRs256;
    case CoseAlgorithmIdentifier::kEdDSA:
      return kCoseAlgorithmBitEd25519;
    case CoseAlgorithmIdentifier::kMlDsa44:
      return kCoseAlgorithmBitMlDsa44;
    case CoseAlgorithmIdentifier::kMlDsa65:
      return kCoseAlgorithmBitMlDsa65;
    case CoseAlgorithmIdentifier::kMlDsa87:
      return kCoseAlgorithmBitMlDsa87;
    case CoseAlgorithmIdentifier::kInvalidForTesting:
      return kCoseAlgorithmBitUnknown;
  }
  return kCoseAlgorithmBitUnknown;
}

}  // namespace

int32_t CoseAlgorithmsToBitfield(base::span<const int32_t> algorithms) {
  int32_t bitfield = 0;
  for (int32_t algorithm : algorithms) {
    bitfield |= CoseAlgorithmToBit(algorithm);
  }
  return bitfield;
}

}  // namespace device
