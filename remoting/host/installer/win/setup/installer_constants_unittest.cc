// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/installer/win/setup/installer_constants.h"

#include "base/base_paths_win.h"
#include "base/files/file_path.h"
#include "base/path_service.h"
#include "remoting/base/branding.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting::installer {

TEST(InstallerConstantsTest, GetDefaultInstallDir_MatchesBuildLayout) {
  base::FilePath program_files;
  ASSERT_TRUE(
      base::PathService::Get(base::DIR_PROGRAM_FILES6432, &program_files));
#if defined(OFFICIAL_BUILD)
  EXPECT_EQ(GetDefaultInstallDir(),
            program_files.Append(L"Google").Append(L"Chrome Remote Desktop"));
#else
  EXPECT_EQ(GetDefaultInstallDir(), program_files.Append(L"Chromoting"));
#endif
}

TEST(InstallerConstantsTest, GetDefaultHostConfigPath_MatchesRuntimeConfigDir) {
  base::FilePath config_dir = GetConfigDir();
  ASSERT_FALSE(config_dir.empty());
  base::FilePath config_path = GetDefaultHostConfigPath();
  EXPECT_EQ(config_path, config_dir.Append(kHostConfigFileName));
#if defined(OFFICIAL_BUILD)
  EXPECT_EQ(config_path.DirName().BaseName().value(), L"Chrome Remote Desktop");
  EXPECT_EQ(config_path.DirName().DirName().BaseName().value(), L"Google");
#else
  EXPECT_EQ(config_path.DirName().BaseName().value(), L"Chromoting");
#endif
}

}  // namespace remoting::installer
