// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef DEVICE_FIDO_CMTG_KEY_RESPONSE_H_
#define DEVICE_FIDO_CMTG_KEY_RESPONSE_H_

#include <stdint.h>

#include <optional>
#include <vector>

#include "base/component_export.h"
#include "base/containers/span.h"
#include "components/cbor/values.h"

namespace device {

// A single Credential Manager Trust Group (CMTG) key returned by an
// authenticator, shared between make credential and get assertion responses.
// https://w3c.github.io/webauthn/#sctn-cmtg-keys-extension
struct COMPONENT_EXPORT(DEVICE_FIDO) CmtgKeyResponse {
  CmtgKeyResponse(std::vector<uint8_t> key, std::vector<uint8_t> signature);
  ~CmtgKeyResponse();

  CmtgKeyResponse(CmtgKeyResponse&&);
  CmtgKeyResponse& operator=(CmtgKeyResponse&&);
  CmtgKeyResponse(const CmtgKeyResponse&) = delete;
  CmtgKeyResponse& operator=(const CmtgKeyResponse&) = delete;

  // The CMTG public key, in the same format as the credential public key.
  std::vector<uint8_t> key;

  // The CMTG key signature over the WebAuthn signed data.
  std::vector<uint8_t> signature;
};

// Encodes the signatures in `cmtg_keys` as the `cmtgKeys` unsigned extension
// output: a CBOR array of byte strings.
COMPONENT_EXPORT(DEVICE_FIDO)
cbor::Value CmtgSignaturesAsCbor(base::span<const CmtgKeyResponse> cmtg_keys);

// Returns whether `value` is a well-formed `cmtgKeys` authenticator or unsigned
// extension output, i.e. a non-empty CBOR array of byte strings.
COMPONENT_EXPORT(DEVICE_FIDO)
bool IsValidCmtgKeysExtensionOutput(const cbor::Value& value);

// Combines the `cmtgKeys` authenticator extension output (`public_keys`) and
// unsigned extension output (`signatures`) into a list of `CmtgKeyResponse`s.
// Returns `std::nullopt` if either is not a non-empty CBOR array of byte
// strings, or if they have a different number of elements.
COMPONENT_EXPORT(DEVICE_FIDO)
std::optional<std::vector<CmtgKeyResponse>> ParseCmtgKeyResponses(
    const cbor::Value& public_keys,
    const cbor::Value& signatures);

}  // namespace device

#endif  // DEVICE_FIDO_CMTG_KEY_RESPONSE_H_
