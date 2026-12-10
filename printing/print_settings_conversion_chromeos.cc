// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "printing/print_settings_conversion_chromeos.h"

#include <optional>
#include <string_view>

#include "base/check_deref.h"
#include "printing/print_job_constants.h"

namespace printing {

namespace {

// Assumes that `dict` contains valid data for client-info.
mojom::IppClientInfo GetClientInfoFromDict(const base::DictValue& dict) {
  mojom::IppClientInfo client_info;
  client_info.client_type = static_cast<mojom::IppClientInfo::ClientType>(
      dict.FindInt(kSettingIppClientType).value());
  client_info.client_name = CHECK_DEREF(dict.FindStr(kSettingIppClientName));
  client_info.client_string_version =
      CHECK_DEREF(dict.FindStr(kSettingIppClientStringVersion));

  if (std::optional<std::string_view> client_patches =
          dict.FindStr(kSettingIppClientPatches)) {
    client_info.client_patches = *client_patches;
  }
  if (std::optional<std::string_view> client_version =
          dict.FindStr(kSettingIppClientVersion)) {
    client_info.client_version = *client_version;
  }
  return client_info;
}
}  // namespace

base::ListValue ConvertClientInfoToJobSetting(
    const std::vector<mojom::IppClientInfo>& client_infos) {
  base::ListValue client_info_list;
  client_info_list.reserve(client_infos.size());
  for (const auto& client_info : client_infos) {
    base::DictValue dict;
    dict.Set(kSettingIppClientType, static_cast<int>(client_info.client_type));
    dict.Set(kSettingIppClientName, client_info.client_name);
    dict.Set(kSettingIppClientStringVersion, client_info.client_string_version);
    if (client_info.client_patches.has_value()) {
      dict.Set(kSettingIppClientPatches, client_info.client_patches.value());
    }
    if (client_info.client_version.has_value()) {
      dict.Set(kSettingIppClientVersion, client_info.client_version.value());
    }
    client_info_list.Append(std::move(dict));
  }
  return client_info_list;
}

std::vector<mojom::IppClientInfo> ConvertJobSettingToClientInfo(
    const base::ListValue& client_info) {
  std::vector<mojom::IppClientInfo> result;
  for (const base::Value& client_info_value : client_info) {
    result.push_back(GetClientInfoFromDict(client_info_value.GetDict()));
  }
  return result;
}

}  // namespace printing
