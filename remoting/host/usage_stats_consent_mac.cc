// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/usage_stats_consent.h"

#include <optional>
#include <string>

#include "base/check_is_test.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/json/json_reader.h"
#include "base/no_destructor.h"
#include "base/notimplemented.h"
#include "base/values.h"
#include "remoting/host/host_config.h"
#include "remoting/host/mac/constants_mac.h"

namespace remoting {
namespace {

base::FilePath& GetTestConfigPathOverride() {
  static base::NoDestructor<base::FilePath> path;
  return *path;
}

base::FilePath GetConfigFilePath() {
  const base::FilePath& override_path = GetTestConfigPathOverride();
  if (!override_path.empty()) {
    CHECK_IS_TEST();
    return override_path;
  }
  return base::FilePath(kHostConfigFilePath);
}

}  // namespace

bool GetUsageStatsConsent(bool* allowed, bool* set_by_policy) {
  *set_by_policy = false;
  *allowed = false;

  // This runs synchronously before crash-reporter initialization, so it cannot
  // use ConfigFileWatcher. Read and parse directly from the canonical host
  // config file so all macOS host binaries agree on a single source of truth
  // regardless of --host-config, fail closed quietly when the file is absent or
  // unreadable (e.g. Me2Me is unconfigured or the caller lacks ACL access to
  // the 0600 host config), and avoid HostConfigFromJsonFile()'s legacy field
  // migrations and logging before crash reporting is initialized.
  // TODO(crbug.com/41314872): Once macOS multi-process restricts
  // `kHostConfigFilePath` to root-only (removing the registering-user read
  // ACL), read from an unprivileged/stripped config copy (like
  // `host_unprivileged.json` on Linux) instead; otherwise standalone user-run
  // helpers (`me2me_native_messaging_host`, `remote_webauthn`) will silently
  // fail closed on EACCES and `DaemonControllerDelegateMac` will fall back to
  // `allowed = true` even when opted out.
  const base::FilePath config_path = GetConfigFilePath();
  std::string serialized;
  if (!base::ReadFileToString(config_path, &serialized)) {
    return false;
  }

  std::optional<base::DictValue> host_config =
      base::JSONReader::ReadDict(serialized, base::JSON_ALLOW_TRAILING_COMMAS);
  if (host_config.has_value()) {
    std::optional<bool> host_config_value =
        host_config->FindBool(kUsageStatsConsentConfigPath);
    if (host_config_value.has_value()) {
      *allowed = *host_config_value;
      return true;
    }
  }
  return false;
}

bool IsUsageStatsAllowed() {
  bool allowed;
  bool set_by_policy;
  return GetUsageStatsConsent(&allowed, &set_by_policy) && allowed;
}

bool SetUsageStatsConsent(bool allowed) {
  NOTIMPLEMENTED();
  return false;
}

void SetUsageStatsConsentConfigPathForTesting(const base::FilePath& path) {
  CHECK_IS_TEST();
  GetTestConfigPathOverride() = path;
}

}  // namespace remoting
