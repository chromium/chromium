// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "google_apis/gaia/oauth2_id_token_decoder.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64url.h"
#include "base/json/json_reader.h"
#include "base/logging.h"
#include "base/strings/string_split.h"
#include "base/values.h"
#include "google_apis/gaia/gaia_id.h"

namespace {

// The name of the service flag that defines the account is Unicorn.
const char kChildAccountServiceFlag[] = "uca";

// The name of the service flag that defines the account is in advanced
// protection program.
const char kAdvancedProtectionAccountServiceFlag[] = "tia";

// Keys in the ID token JSON payload.
const char kServicesKey[] = "services";
constexpr char kSubjectKey[] = "sub";

// Decodes the JWT ID token to a dictionary. Returns whether the decoding was
// successful.
std::optional<base::DictValue> DecodeIdToken(std::string_view id_token) {
  const std::vector<std::string_view> token_pieces = base::SplitStringPiece(
      id_token, ".", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  if (token_pieces.size() != 3) {
    VLOG(1) << "Invalid id_token: not in JWT format";
    return std::nullopt;
  }
  // Only the payload is used. The header is ignored, and signature
  // verification is not needed since the token was obtained directly from LSO.
  std::string payload;
  if (!base::Base64UrlDecode(token_pieces[1],
                             base::Base64UrlDecodePolicy::IGNORE_PADDING,
                             &payload)) {
    VLOG(1) << "Invalid id_token: not in Base64Url encoding";
    return std::nullopt;
  }
  std::optional<base::Value> decoded_payload =
      base::JSONReader::Read(payload, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  if (!decoded_payload.has_value() ||
      decoded_payload->type() != base::Value::Type::DICT) {
    VLOG(1) << "Invalid id_token: paylod is not a well-formed JSON";
    return std::nullopt;
  }
  return std::move(decoded_payload->GetDict());
}

gaia::TokenServiceFlags ParseServiceFlagsFromPayload(
    const base::DictValue& decoded_payload) {
  gaia::TokenServiceFlags token_service_flags;
  const base::ListValue* service_flags_value_raw =
      decoded_payload.FindList(kServicesKey);
  if (service_flags_value_raw == nullptr) {
    VLOG(1) << "Missing service flags in the id_token";
    return token_service_flags;
  }
  for (const auto& flag_value : *service_flags_value_raw) {
    const std::string* flag = flag_value.GetIfString();
    if (!flag) {
      continue;
    }
    if (*flag == kChildAccountServiceFlag) {
      token_service_flags.is_child_account = true;
    } else if (*flag == kAdvancedProtectionAccountServiceFlag) {
      token_service_flags.is_under_advanced_protection = true;
    }
  }
  return token_service_flags;
}

}  // namespace

namespace gaia {

TokenServiceFlags ParseServiceFlags(const std::string& id_token) {
  return ParseIdTokenClaims(id_token).service_flags;
}

IdTokenClaims ParseIdTokenClaims(std::string_view id_token) {
  IdTokenClaims claims;
  std::optional<base::DictValue> decoded_payload = DecodeIdToken(id_token);
  if (!decoded_payload.has_value()) {
    VLOG(1) << "Failed to decode the id_token";
    return claims;
  }

  claims.service_flags = ParseServiceFlagsFromPayload(*decoded_payload);
  if (const std::string* sub = decoded_payload->FindString(kSubjectKey);
      sub && !sub->empty()) {
    claims.gaia_id = GaiaId(*sub);
  }
  return claims;
}

}  // namespace gaia
