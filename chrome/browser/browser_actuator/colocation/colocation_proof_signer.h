// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSER_ACTUATOR_COLOCATION_COLOCATION_PROOF_SIGNER_H_
#define CHROME_BROWSER_BROWSER_ACTUATOR_COLOCATION_COLOCATION_PROOF_SIGNER_H_

#include <cstdint>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/callback_forward.h"

namespace browser_actuator {

struct ColocationSignature {
  ColocationSignature();
  ColocationSignature(std::vector<uint8_t> public_keyset,
                      std::vector<uint8_t> der_signature);
  ColocationSignature(const ColocationSignature&);
  ColocationSignature& operator=(const ColocationSignature&);
  ColocationSignature(ColocationSignature&&) noexcept;
  ColocationSignature& operator=(ColocationSignature&&) noexcept;
  ~ColocationSignature();

  // Serialized `tink.Keyset` with the signing key's public half, byte for byte
  // as published in local `DeviceInfo` for that key.
  std::vector<uint8_t> public_keyset;
  std::vector<uint8_t> der_signature;  // ECDSA-P256-SHA256, DER.
};

// Publishes the profile's co-location public key to local `DeviceInfo` and
// signs proof payloads with the matching private key.
class ColocationProofSigner {
 public:
  ColocationProofSigner();
  ColocationProofSigner(const ColocationProofSigner&) = delete;
  ColocationProofSigner& operator=(const ColocationProofSigner&) = delete;
  virtual ~ColocationProofSigner();

  // Ensures the profile has a co-location key and its public keyset is
  // published in local `DeviceInfo`. Does nothing if a key is already
  // published or is being created. Publishing may notify `DeviceInfoTracker`
  // observers before `EnsureKeyPublished()` returns. A failed attempt leaves
  // `DeviceInfo` unchanged; call again to retry.
  virtual void EnsureKeyPublished() = 0;

  // Signs `payload` with the profile's existing key and runs `callback` with
  // the result, or with `std::nullopt` if the profile has no key or signing
  // fails. Call `EnsureKeyPublished()` first to create a key. `callback` may
  // run before `Sign()` returns, and `Sign()` may be called again before an
  // earlier `callback` has run.
  virtual void Sign(base::span<const uint8_t> payload,
                    base::OnceCallback<void(std::optional<ColocationSignature>)>
                        callback) = 0;

  // Deletes the profile's co-location key and unpublishes its public keyset
  // from local `DeviceInfo`, without generating a replacement key. Call
  // `EnsureKeyPublished()` once a new key is needed. May notify
  // `DeviceInfoTracker` observers before returning. Implementations should be
  // cheap and idempotent when no key exists, as signed-out profiles call this
  // on every startup.
  virtual void DeleteKey() = 0;
};

}  // namespace browser_actuator

#endif  // CHROME_BROWSER_BROWSER_ACTUATOR_COLOCATION_COLOCATION_PROOF_SIGNER_H_
