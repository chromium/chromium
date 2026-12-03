// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/colocation/colocation_proof_signer.h"

#include <cstdint>
#include <utility>
#include <vector>

namespace browser_actuator {

ColocationSignature::ColocationSignature() = default;

ColocationSignature::ColocationSignature(std::vector<uint8_t> public_keyset,
                                         std::vector<uint8_t> der_signature)
    : public_keyset(std::move(public_keyset)),
      der_signature(std::move(der_signature)) {}

ColocationSignature::ColocationSignature(const ColocationSignature&) = default;

ColocationSignature& ColocationSignature::operator=(
    const ColocationSignature&) = default;

ColocationSignature::ColocationSignature(ColocationSignature&&) noexcept =
    default;

ColocationSignature& ColocationSignature::operator=(
    ColocationSignature&&) noexcept = default;

ColocationSignature::~ColocationSignature() = default;

ColocationProofSigner::ColocationProofSigner() = default;

ColocationProofSigner::~ColocationProofSigner() = default;

}  // namespace browser_actuator
