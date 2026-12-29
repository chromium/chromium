// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_BASE_ROOT_HOME_ENV_LINUX_H_
#define REMOTING_BASE_ROOT_HOME_ENV_LINUX_H_

#include "base/functional/function_ref.h"
#include "base/types/expected.h"
#include "remoting/base/loggable.h"
#include "remoting/base/passwd_utils.h"

namespace base {
class Environment;
}  // namespace base

namespace remoting {

// Unconditionally sets HOME to the root user's validated passwd home
// directory (verified to have UID 0, falling back to "/dev/null" if
// unavailable or invalid) and unsets XDG_DATA_HOME (and lowercase
// xdg_data_home) so NSS and base::GetHomeDir() use root's passwd home rather
// than /tmp or an inherited directory. Must only be called when running as root
// (`getuid() == 0 || geteuid() == 0`) and while the process is still
// single-threaded (setenv/unsetenv are not thread-safe). Returns true on
// success, or false if updating the environment fails.
bool EnsureSafeRootHomeEnvironment();

// Runs EnsureSafeRootHomeEnvironment() against `env` using
// `get_root_user_info` instead of mutating the process-global environment or
// calling `getpwnam_r()`. `env` must be non-null and is not retained beyond
// the call.
bool EnsureSafeRootHomeEnvironmentForTesting(
    base::Environment* env,
    base::FunctionRef<base::expected<PasswdUserInfo, Loggable>()>
        get_root_user_info);

}  // namespace remoting

#endif  // REMOTING_BASE_ROOT_HOME_ENV_LINUX_H_
