// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/root_home_env_linux.h"

#include <unistd.h>

#include <memory>

#include "base/check.h"
#include "base/environment.h"
#include "base/files/file_path.h"
#include "base/functional/function_ref.h"
#include "base/logging.h"
#include "base/types/expected.h"
#include "remoting/base/loggable.h"
#include "remoting/base/passwd_utils.h"

namespace remoting {

namespace {

// Fallback HOME when UID 0's passwd entry is missing, has a non-zero UID, or
// has an invalid home directory. Root cannot create subdirectories under
// /dev/null, avoiding root-owned NSS database litter from
// PrepareDefaultConfigDirectory().
constexpr char kFallbackRootHomeDir[] = "/dev/null";

bool IsValidHomeDir(const base::FilePath& path) {
  return path.IsAbsolute() && !path.ReferencesParent();
}

bool EnsureSafeRootHomeEnvironmentImpl(
    base::Environment* env,
    base::FunctionRef<base::expected<PasswdUserInfo, Loggable>()>
        get_root_user_info) {
  base::expected<PasswdUserInfo, Loggable> root_info = get_root_user_info();
  base::FilePath safe_home;
  if (!root_info.has_value()) {
    LOG(WARNING) << "Failed to look up root passwd entry: "
                 << root_info.error().ToString() << "; falling back to "
                 << kFallbackRootHomeDir;
    safe_home = base::FilePath(kFallbackRootHomeDir);
  } else if (root_info->uid != 0) {
    LOG(WARNING) << "Root passwd entry does not have UID 0; falling back to "
                 << kFallbackRootHomeDir;
    safe_home = base::FilePath(kFallbackRootHomeDir);
  } else if (!IsValidHomeDir(root_info->home_dir)) {
    LOG(WARNING)
        << "Root passwd entry has invalid home directory; falling back to "
        << kFallbackRootHomeDir;
    safe_home = base::FilePath(kFallbackRootHomeDir);
  } else {
    safe_home = root_info->home_dir;
  }

  if (!env->SetVar(base::env_vars::kHome, safe_home.value())) {
    PLOG(ERROR) << "Failed to set HOME environment variable";
    return false;
  }

  // Also unset XDG_DATA_HOME (and lowercase xdg_data_home, which
  // base::Environment::GetVar falls back to) so NSS does not open a database
  // under a caller-supplied XDG directory when $HOME/.pki/nssdb is absent.
  if (!env->UnSetVar("XDG_DATA_HOME") || !env->UnSetVar("xdg_data_home")) {
    PLOG(ERROR) << "Failed to unset XDG_DATA_HOME environment variable";
    return false;
  }
  return true;
}

}  // namespace

bool EnsureSafeRootHomeEnvironment() {
  CHECK(getuid() == 0 || geteuid() == 0);
  std::unique_ptr<base::Environment> env = base::Environment::Create();
  return EnsureSafeRootHomeEnvironmentImpl(
      env.get(), []() { return GetPasswdUserInfo("root"); });
}

bool EnsureSafeRootHomeEnvironmentForTesting(
    base::Environment* env,
    base::FunctionRef<base::expected<PasswdUserInfo, Loggable>()>
        get_root_user_info) {
  return EnsureSafeRootHomeEnvironmentImpl(env, get_root_user_info);
}

}  // namespace remoting
