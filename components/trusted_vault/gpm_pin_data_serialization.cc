// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/gpm_pin_data_serialization.h"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/notreached.h"
#include "components/trusted_vault/gpm_pin_state.h"
#include "components/trusted_vault/proto/local_domains_data.pb.h"
#include "components/trusted_vault/proto_string_bytes_conversion.h"
#include "crypto/process_bound_string.h"

namespace trusted_vault {

namespace {

bool IsValidScryptDifficulty(int hash_difficulty) {
  return hash_difficulty >= HashedGpmPin::kMinScryptDifficulty &&
         hash_difficulty <= HashedGpmPin::kMaxScryptDifficulty &&
         std::has_single_bit(static_cast<uint64_t>(hash_difficulty));
}

std::optional<GpmPinForm> ProtoToPinForm(
    trusted_vault_pb::GpmPinData::PinForm pin_form) {
  switch (pin_form) {
    case trusted_vault_pb::GpmPinData::SIX_DIGITS:
      return GpmPinForm::kSixDigits;
    case trusted_vault_pb::GpmPinData::ARBITRARY:
      return GpmPinForm::kArbitrary;
    case trusted_vault_pb::GpmPinData::PIN_FORM_UNSPECIFIED:
      return std::nullopt;
  }
  return std::nullopt;
}

trusted_vault_pb::GpmPinData::PinForm PinFormToProto(GpmPinForm pin_form) {
  switch (pin_form) {
    case GpmPinForm::kSixDigits:
      return trusted_vault_pb::GpmPinData::SIX_DIGITS;
    case GpmPinForm::kArbitrary:
      return trusted_vault_pb::GpmPinData::ARBITRARY;
  }
  NOTREACHED();
}

}  // namespace

std::optional<GpmPinState> ParseGpmPinDataFromProto(
    const trusted_vault_pb::GpmPinData& pin_data,
    crypto::ProcessBoundString scrypt_hash) {
  if (scrypt_hash.size() != HashedGpmPin::kScryptHashSize ||
      !pin_data.has_hash_salt() || pin_data.hash_salt().empty() ||
      !pin_data.has_hash_difficulty() ||
      !IsValidScryptDifficulty(pin_data.hash_difficulty()) ||
      !pin_data.has_failed_attempts() || pin_data.failed_attempts() < 0) {
    return std::nullopt;
  }
  std::optional<GpmPinForm> pin_form = ProtoToPinForm(pin_data.pin_form());
  if (!pin_form.has_value()) {
    return std::nullopt;
  }
  return GpmPinState(HashedGpmPin(std::move(scrypt_hash),
                                  ProtoStringToBytes(pin_data.hash_salt()),
                                  pin_data.hash_difficulty(), *pin_form),
                     std::min<int32_t>(pin_data.failed_attempts(),
                                       GpmPinState::kMaxFailedAttempts));
}

trusted_vault_pb::GpmPinData SerializeGpmPinStateToProto(
    const GpmPinState& state) {
  CHECK_EQ(state.hashed_pin.scrypt_hash.size(), HashedGpmPin::kScryptHashSize);
  CHECK(!state.hashed_pin.hash_salt.empty());
  CHECK(IsValidScryptDifficulty(state.hashed_pin.hash_difficulty));
  CHECK_GE(state.failed_attempts, 0);

  trusted_vault_pb::GpmPinData pin_data;
  AssignBytesToProtoString(state.hashed_pin.hash_salt,
                           pin_data.mutable_hash_salt());
  pin_data.set_hash_difficulty(state.hashed_pin.hash_difficulty);
  pin_data.set_pin_form(PinFormToProto(state.hashed_pin.pin_form));
  pin_data.set_failed_attempts(
      std::min(state.failed_attempts, GpmPinState::kMaxFailedAttempts));
  return pin_data;
}

}  // namespace trusted_vault
