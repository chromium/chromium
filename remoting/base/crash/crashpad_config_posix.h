// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_BASE_CRASH_CRASHPAD_CONFIG_POSIX_H_
#define REMOTING_BASE_CRASH_CRASHPAD_CONFIG_POSIX_H_

#include <stddef.h>
#include <sys/types.h>

#include <optional>
#include <string>

#include "base/files/file_path.h"

namespace remoting {

inline constexpr char kCrashpadUploadUrlKey[] = "upload_url";
inline constexpr char kCrashpadDisableRateLimitKey[] = "disable_rate_limit";
inline constexpr size_t kMaxCrashpadConfigBytes = 16 * 1024;

struct CrashpadConfig {
  std::optional<std::string> upload_url;
  bool disable_rate_limit = false;
};

// Reads and validates optional admin-controlled Crashpad overrides via
// `ReadSecureFile()`. Both the parent directory and config file must be owned
// by `expected_owner_uid`, not symlinks, and not group- or world-writable.
// Missing files, invalid values, or insecure files are ignored (the latter two
// are logged) and fall back to defaults.
CrashpadConfig ReadCrashpadConfigFile(const base::FilePath& path,
                                      uid_t expected_owner_uid);

}  // namespace remoting

#endif  // REMOTING_BASE_CRASH_CRASHPAD_CONFIG_POSIX_H_
