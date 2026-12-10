// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/fido/prf_input.h"

#include <array>

#include "base/containers/extend.h"
#include "base/containers/span.h"
#include "base/containers/to_array.h"
#include "components/cbor/values.h"
#include "crypto/hash.h"
#include "crypto/hmac.h"
#include "device/fido/public/fido_constants.h"

namespace device {

namespace {
bool CBORToPRFValue(const cbor::Value& v, std::array<uint8_t, 32>* out) {
  CHECK(out);
  if (!v.is_bytestring() || v.GetBytestring().size() != out->size()) {
    return false;
  }
  std::ranges::copy(v.GetBytestring(), out->begin());
  return true;
}

// HashPRFValue hashes a PRF evaluation point with a fixed prefix in order to
// separate the set of points that a website can evaluate. See
// https://w3c.github.io/webauthn/#prf-extension.
std::array<uint8_t, 32> HashPRFValue(base::span<const uint8_t> value) {
  constexpr char kPrefix[] = "WebAuthn PRF";

  crypto::hash::Hasher hasher(crypto::hash::kSha256);
  // This deliberately includes the terminating NUL.
  hasher.Update(base::byte_span_with_nul_from_cstring(kPrefix));
  hasher.Update(value);

  std::array<uint8_t, 32> digest;
  hasher.Finish(digest);
  return digest;
}
}  // namespace

PRFInput::PRFInput() = default;
PRFInput::PRFInput(const PRFInput&) = default;
PRFInput::PRFInput(PRFInput&&) = default;
PRFInput& PRFInput::operator=(const PRFInput&) = default;
PRFInput::~PRFInput() = default;

// static
std::optional<PRFInput> PRFInput::FromCBOR(const cbor::Value& v) {
  if (!v.is_map()) {
    return std::nullopt;
  }
  const cbor::Value::MapValue& map = v.GetMap();
  const auto first_it = map.find(cbor::Value(kExtensionPRFFirst));
  if (first_it == map.end()) {
    return std::nullopt;
  }

  PRFInput ret;
  if (!CBORToPRFValue(first_it->second, &ret.salt1)) {
    return std::nullopt;
  }

  const auto second_it = map.find(cbor::Value(kExtensionPRFSecond));
  if (second_it != map.end()) {
    ret.salt2.emplace();
    if (!CBORToPRFValue(second_it->second, &ret.salt2.value())) {
      return std::nullopt;
    }
  }
  return ret;
}

// static
PRFInput PRFInput::FromUnhashedInputs(
    base::span<const uint8_t> input1,
    std::optional<base::span<const uint8_t>> input2) {
  PRFInput ret;
  ret.input1.assign(input1.begin(), input1.end());
  if (input2.has_value()) {
    ret.input2.emplace(input2->begin(), input2->end());
  }
  ret.HashInputsIntoSalts();
  return ret;
}

cbor::Value::MapValue PRFInput::ToCBOR() const {
  cbor::Value::MapValue ret;
  ret.emplace(kExtensionPRFFirst,
              std::vector<uint8_t>(this->salt1.begin(), this->salt1.end()));
  if (this->salt2) {
    ret.emplace(kExtensionPRFSecond,
                std::vector<uint8_t>(this->salt2->begin(), this->salt2->end()));
  }
  return ret;
}

void PRFInput::HashInputsIntoSalts() {
  this->salt1 = HashPRFValue(this->input1);
  if (this->input2) {
    this->salt2 = HashPRFValue(*(this->input2));
  }
}

std::vector<uint8_t> PRFInput::EvaluateHMAC(
    base::span<const uint8_t> hmac_key,
    const std::array<uint8_t, 32>& hmac_salt1,
    const std::optional<std::array<uint8_t, 32>>& hmac_salt2) {
  std::vector<uint8_t> outputs;
  base::Extend(outputs, crypto::hmac::SignSha256(hmac_key, hmac_salt1));
  if (hmac_salt2) {
    base::Extend(outputs, crypto::hmac::SignSha256(hmac_key, *hmac_salt2));
  }
  return outputs;
}

std::vector<uint8_t> PRFInput::EvaluateHMAC(
    base::span<const uint8_t> hmac_key) const {
  return EvaluateHMAC(hmac_key, this->salt1, this->salt2);
}

}  // namespace device
