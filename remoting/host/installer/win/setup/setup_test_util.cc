// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/installer/win/setup/setup_test_util.h"

#include <windows.h>

#include <optional>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/win/scoped_handle.h"
#include "base/win/security_descriptor.h"
#include "remoting/host/win/security_descriptor.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace remoting::installer {

void CreateTrustedHostConfigFile(const base::FilePath& config_path) {
  ASSERT_TRUE(base::CreateDirectory(config_path.DirName()));
  std::optional<base::win::SecurityDescriptor> sd =
      base::win::SecurityDescriptor::FromSddl(kAdminOnlyProtectedSddl);
  ASSERT_TRUE(sd.has_value());
  std::optional<base::win::SecurityDescriptor::SelfRelative> relative_sd =
      sd->ToSelfRelative();
  ASSERT_TRUE(relative_sd.has_value());
  SECURITY_ATTRIBUTES sa = {sizeof(sa), relative_sd->get(), FALSE};
  base::win::ScopedHandle file(
      ::CreateFileW(config_path.value().c_str(), GENERIC_WRITE, 0, &sa,
                    CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
  ASSERT_TRUE(file.is_valid());
}

}  // namespace remoting::installer
