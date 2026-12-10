// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef DEVICE_FIDO_PUBLIC_COSE_ALGORITHM_BITFIELD_H_
#define DEVICE_FIDO_PUBLIC_COSE_ALGORITHM_BITFIELD_H_

#include <cstdint>

#include "base/component_export.h"
#include "base/containers/span.h"

namespace device {

// Bitfield values for WebAuthentication.*SupportedAlgorithmsBitfield sparse
// histograms. Values are persisted to logs; do not renumber or reuse bits.
// A value of 0 indicates no algorithms were set.
inline constexpr int32_t kCoseAlgorithmBitUnknown = 1 << 0;
inline constexpr int32_t kCoseAlgorithmBitEs256 = 1 << 1;
inline constexpr int32_t kCoseAlgorithmBitEs384 = 1 << 2;
inline constexpr int32_t kCoseAlgorithmBitEs512 = 1 << 3;
inline constexpr int32_t kCoseAlgorithmBitRs256 = 1 << 4;
inline constexpr int32_t kCoseAlgorithmBitEd25519 = 1 << 5;
inline constexpr int32_t kCoseAlgorithmBitMlDsa44 = 1 << 6;
inline constexpr int32_t kCoseAlgorithmBitMlDsa65 = 1 << 7;
inline constexpr int32_t kCoseAlgorithmBitMlDsa87 = 1 << 8;

// Converts a sequence of COSE algorithm identifiers into a 32-bit bitfield.
// Returns 0 if `algorithms` is empty. Unrecognized algorithm identifiers set
// `kCoseAlgorithmBitUnknown`.
COMPONENT_EXPORT(FIDO_PUBLIC)
int32_t CoseAlgorithmsToBitfield(base::span<const int32_t> algorithms);

}  // namespace device

#endif  // DEVICE_FIDO_PUBLIC_COSE_ALGORITHM_BITFIELD_H_
