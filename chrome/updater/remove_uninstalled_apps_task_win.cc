// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/updater/remove_uninstalled_apps_task.h"

#include <optional>
#include <string>

#include "base/files/file_path.h"
#include "chrome/updater/constants.h"
#include "chrome/updater/updater_scope.h"
#include "chrome/updater/util/win_util.h"

namespace updater {

std::optional<UninstallPingReason>
RemoveUninstalledAppsTask::GetUnregisterReason(
    const std::string& app_id,
    const base::FilePath& /*ecp*/) const {
  if (AppClientsKeyExists(scope_, app_id)) {
    return {};
  }
  return UninstallPingReason::kUninstalled;
}

}  // namespace updater
