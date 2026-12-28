// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/installer/win/setup/installer_constants.h"

#include "base/base_paths_win.h"
#include "base/logging.h"
#include "base/path_service.h"
#include "remoting/base/branding.h"

namespace remoting::installer {

base::FilePath GetDefaultInstallDir() {
  base::FilePath program_files_dir;
  if (!base::PathService::Get(base::DIR_PROGRAM_FILES6432,
                              &program_files_dir)) {
    LOG(ERROR) << "Failed to resolve DIR_PROGRAM_FILES6432";
    return {};
  }

  // Switch on `OFFICIAL_BUILD` to match `chromoting.wxs` and
  // `legacy_msi_cleanup.cc`.
#if defined(OFFICIAL_BUILD)
  return program_files_dir.Append(FILE_PATH_LITERAL("Google"))
      .Append(FILE_PATH_LITERAL("Chrome Remote Desktop"));
#else
  return program_files_dir.Append(FILE_PATH_LITERAL("Chromoting"));
#endif
}

base::FilePath GetDefaultHostConfigPath() {
  // Delegate to `remoting::GetConfigDir()` (which switches on
  // `OFFICIAL_BUILD`) so setup and the host runtime never disagree on the
  // configuration directory.
  base::FilePath config_dir = GetConfigDir();
  if (config_dir.empty()) {
    return {};
  }
  return config_dir.Append(kHostConfigFileName);
}

}  // namespace remoting::installer
