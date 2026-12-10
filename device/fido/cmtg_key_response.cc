// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/fido/cmtg_key_response.h"

#include <utility>

namespace device {

CmtgKeyResponse::CmtgKeyResponse(std::vector<uint8_t> key,
                                 std::vector<uint8_t> signature)
    : key(std::move(key)), signature(std::move(signature)) {}
CmtgKeyResponse::~CmtgKeyResponse() = default;
CmtgKeyResponse::CmtgKeyResponse(CmtgKeyResponse&&) = default;
CmtgKeyResponse& CmtgKeyResponse::operator=(CmtgKeyResponse&&) = default;

cbor::Value CmtgSignaturesAsCbor(base::span<const CmtgKeyResponse> cmtg_keys) {
  cbor::Value::ArrayValue array;
  for (const CmtgKeyResponse& cmtg_key : cmtg_keys) {
    array.emplace_back(cmtg_key.signature);
  }
  return cbor::Value(std::move(array));
}

bool IsValidCmtgKeysExtensionOutput(const cbor::Value& value) {
  if (!value.is_array() || value.GetArray().empty()) {
    return false;
  }
  for (const cbor::Value& element : value.GetArray()) {
    if (!element.is_bytestring()) {
      return false;
    }
  }
  return true;
}

std::optional<std::vector<CmtgKeyResponse>> ParseCmtgKeyResponses(
    const cbor::Value& public_keys,
    const cbor::Value& signatures) {
  if (!IsValidCmtgKeysExtensionOutput(public_keys) ||
      !IsValidCmtgKeysExtensionOutput(signatures) ||
      public_keys.GetArray().size() != signatures.GetArray().size()) {
    return std::nullopt;
  }
  std::vector<CmtgKeyResponse> cmtg_keys;
  for (size_t i = 0; i < public_keys.GetArray().size(); ++i) {
    cmtg_keys.emplace_back(public_keys.GetArray()[i].GetBytestring(),
                           signatures.GetArray()[i].GetBytestring());
  }
  return cmtg_keys;
}

}  // namespace device
