// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_INSTALLER_WIN_SETUP_SETUP_TEST_UTIL_H_
#define REMOTING_HOST_INSTALLER_WIN_SETUP_SETUP_TEST_UTIL_H_

namespace base {
class FilePath;
}  // namespace base

namespace remoting::installer {

// Creates an empty host configuration file at `config_path` (creating and
// hardening its parent directory with `kHostConfigDirSddl` so the directory
// itself passes `SecureConfigDirectory()`'s owner and DACL checks) with an
// admin-only protected DACL (`SYSTEM` + `Administrators`) so it survives
// `SecureConfigDirWorkItem`'s untrusted-entry purge during install pipeline
// tests. Callers should wrap calls in `ASSERT_NO_FATAL_FAILURE(...)`.
void CreateTrustedHostConfigFile(const base::FilePath& config_path);

}  // namespace remoting::installer

#endif  // REMOTING_HOST_INSTALLER_WIN_SETUP_SETUP_TEST_UTIL_H_
