// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_BASE_PASSWD_UTILS_H_
#define REMOTING_BASE_PASSWD_UTILS_H_

#include <sys/types.h>

#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/strings/cstring_view.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "remoting/base/loggable.h"

struct passwd;

namespace remoting {

struct PasswdUserInfo {
  std::string username;
  uid_t uid;
  gid_t gid;
  base::FilePath home_dir;
#if BUILDFLAG(IS_LINUX)
  std::vector<gid_t> supplementary_gids;
  // The login shell. May be empty.
  base::FilePath shell;
#endif
};

base::expected<PasswdUserInfo, Loggable> GetPasswdUserInfo(
    base::cstring_view username);

// Converts a `passwd` entry into a `PasswdUserInfo`. Exposed for testing edge
// cases such as a null `pw_dir` field.
base::expected<PasswdUserInfo, Loggable> PasswdEntryToUserInfoForTesting(
    const struct passwd& pw);

}  // namespace remoting

#endif  // REMOTING_BASE_PASSWD_UTILS_H_
