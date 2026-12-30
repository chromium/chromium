// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// This file contains native implementation of AccountInfoSerializer.java
// methods.

#include <optional>
#include <string>

#include "base/android/jni_string.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "components/signin/internal/identity_manager/account_info_util.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "third_party/jni_zero/default_conversions.h"

// Must come after headers that provide symbols used by @JniType.
#include "components/signin/public/android/test_support_jni_headers/AccountInfoSerializer_jni.h"

namespace signin {

static std::optional<std::string>
JNI_AccountInfoSerializer_AccountInfoToJsonString(
    const AccountInfo& account_info) {
  return base::WriteJson(signin::SerializeAccountInfo(account_info));
}

static std::optional<AccountInfo>
JNI_AccountInfoSerializer_JsonStringToAccountInfo(
    const std::string& json_string) {
  // Parse the JSON string into a base::DictValue.
  std::optional<base::Value> value =
      base::JSONReader::Read(json_string, base::JSON_PARSE_RFC);
  if (!value || !value->is_dict()) {
    return std::nullopt;
  }

  // Call the static C++ function to deserialize the AccountInfo.
  std::optional<AccountInfo> account_info =
      signin::DeserializeAccountInfo(value->GetDict());

  if (!account_info.has_value() || account_info->IsEmpty()) {
    return std::nullopt;
  }
  return account_info;
}

}  // namespace signin

DEFINE_JNI(AccountInfoSerializer)
