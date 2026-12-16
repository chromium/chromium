// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef DEVICE_FIDO_COSE_ALGORITHM_INFERENCE_H_
#define DEVICE_FIDO_COSE_ALGORITHM_INFERENCE_H_

#include <cstdint>
#include <optional>

#include "base/component_export.h"
#include "base/containers/span.h"
#include "device/fido/public/fido_constants.h"

namespace device {

// Heuristically infers the COSE algorithm identifier of a WebAuthn assertion
// signature from its byte length, since GetAssertion responses do not carry the
// algorithm identifier.
//
// Returns std::nullopt if the signature length is unrecognized. RSA signatures
// (256, 384, or 512 bytes) are attributed to kRs256.
COMPONENT_EXPORT(DEVICE_FIDO)
std::optional<CoseAlgorithmIdentifier> InferCoseAlgorithmFromSignature(
    base::span<const uint8_t> signature);

}  // namespace device

#endif  // DEVICE_FIDO_COSE_ALGORITHM_INFERENCE_H_
