// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_BASE_BRANDING_H_
#define REMOTING_BASE_BRANDING_H_

#include "base/files/file_path.h"
#include "build/build_config.h"

namespace remoting {

#if BUILDFLAG(IS_WIN)
// Windows chromoting service name.
extern const wchar_t kWindowsServiceName[];

// Relative registry key path under HKLM\SOFTWARE for Chrome Remote Desktop
// (e.g. L"Google\\Chrome Remote Desktop" or L"Chromoting").
extern const wchar_t kChromotingRegistryKeyPath[];

// Windows global event names used for coordinating host updates with running
// sessions.
extern const wchar_t kHostSessionActiveEventName[];
extern const wchar_t kHostUpdatePendingEventName[];

// Returns the per-user local app data directory for chromoting on Windows
// (e.g. %LOCALAPPDATA%\Google\Chrome Remote Desktop).
base::FilePath GetPerUserDataDir();
#endif

// Returns the a directory for storing chromoting config files. Depending on the
// platform, different users may get different config directories.
base::FilePath GetConfigDir();

}  // namespace remoting

#endif  // REMOTING_BASE_BRANDING_H_
