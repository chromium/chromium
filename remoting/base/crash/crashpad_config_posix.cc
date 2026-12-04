// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/crash/crashpad_config_posix.h"

#include "base/json/json_reader.h"
#include "base/logging.h"
#include "base/values.h"
#include "remoting/base/crash/crashpad_database_manager.h"
#include "remoting/base/secure_file_reader.h"

namespace remoting {

CrashpadConfig ReadCrashpadConfigFile(const base::FilePath& path,
                                      uid_t expected_owner_uid) {
  CrashpadConfig config;
  auto contents =
      ReadSecureFile(path, expected_owner_uid, kMaxCrashpadConfigBytes);
  if (!contents.has_value()) {
    LOG(ERROR) << "Ignoring Crashpad config at " << path << ": "
               << contents.error();
    return config;
  }
  if (!contents->has_value()) {
    return config;
  }

  auto json = base::JSONReader::ReadAndReturnValueWithError(
      **contents, base::JSON_PARSE_RFC);
  if (!json.has_value()) {
    LOG(ERROR) << "Failed to parse Crashpad config JSON in " << path << ": "
               << json.error().message;
    return config;
  }
  if (!json->is_dict()) {
    LOG(ERROR) << "Crashpad config " << path
               << " root JSON value is not a dictionary";
    return config;
  }
  const base::DictValue& dict = json->GetDict();

  if (const base::Value* url_val = dict.Find(kCrashpadUploadUrlKey)) {
    if (!url_val->is_string()) {
      LOG(ERROR) << "Ignoring non-string Crashpad " << kCrashpadUploadUrlKey
                 << " in " << path
                 << " (type=" << base::Value::GetTypeName(url_val->type())
                 << ")";
    } else if (IsValidCrashpadUploadUrlOverride(url_val->GetString())) {
      config.upload_url = url_val->GetString();
    } else {
      LOG(ERROR) << "Ignoring invalid Crashpad " << kCrashpadUploadUrlKey
                 << " in " << path;
    }
  }

  if (const base::Value* rate_val = dict.Find(kCrashpadDisableRateLimitKey)) {
    if (!rate_val->is_bool()) {
      LOG(ERROR) << "Ignoring non-boolean Crashpad "
                 << kCrashpadDisableRateLimitKey << " in " << path
                 << " (type=" << base::Value::GetTypeName(rate_val->type())
                 << ")";
    } else {
      config.disable_rate_limit = rate_val->GetBool();
    }
  }

  for (const auto [key, value] : dict) {
    if (key != kCrashpadUploadUrlKey && key != kCrashpadDisableRateLimitKey) {
      LOG(WARNING) << "Unknown key in Crashpad config " << path << ": " << key;
    }
  }

  return config;
}

}  // namespace remoting
