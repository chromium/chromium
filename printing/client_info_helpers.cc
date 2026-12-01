// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "printing/client_info_helpers.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string_view>

#include "base/strings/string_util.h"
#include "printing/mojom/print.mojom.h"

namespace printing {

namespace {

bool ValidateClientType(mojom::IppClientInfo::ClientType type) {
  return type >= mojom::IppClientInfo::ClientType::kMinValue &&
         type <= mojom::IppClientInfo::ClientType::kMaxValue;
}

bool IsValidChar(char c) {
  return base::IsAsciiAlphaNumeric(c) || c == '_' || c == '.' || c == '-';
}

bool ValidateStringMember(std::optional<std::string_view> value,
                          size_t max_length) {
  return !value.has_value() || (value->size() <= max_length &&
                                std::ranges::all_of(*value, IsValidChar));
}

}  // namespace

bool ValidateClientInfoItem(const mojom::IppClientInfo& client_info) {
  return ValidateClientType(client_info.client_type) &&
         ValidateStringMember(client_info.client_name,
                              kClientInfoMaxNameLength) &&
         ValidateStringMember(client_info.client_string_version,
                              kClientInfoMaxStringVersionLength) &&
         ValidateStringMember(client_info.client_patches,
                              kClientInfoMaxPatchesLength) &&
         ValidateStringMember(client_info.client_version,
                              kClientInfoMaxVersionLength);
}

}  // namespace printing
