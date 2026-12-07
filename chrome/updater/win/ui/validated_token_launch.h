// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_UPDATER_WIN_UI_VALIDATED_TOKEN_LAUNCH_H_
#define CHROME_UPDATER_WIN_UI_VALIDATED_TOKEN_LAUNCH_H_

#include "base/process/process.h"
#include "base/types/expected.h"
#include "base/win/windows_types.h"

namespace base {
class CommandLine;
class FilePath;
}  // namespace base

namespace base::win {
class AccessToken;
}  // namespace base::win

namespace updater::ui {

// Launches `command_line` with a primary token duplicated from `token`, which
// the caller has already validated, and returns the spawned process. Returns a
// Windows error code on failure. Unlike `base::win::RunDeElevated()`, this
// never looks up another token and never falls back to running the process as
// the caller, so the process runs with the validated token or not at all.
//
// `token` must be a primary token, or an impersonation token at
// `SecurityImpersonation` level or higher, with `TOKEN_DUPLICATE` access, and
// it must belong to the session of the caller. Otherwise the function returns
// the error from the duplication, or `ERROR_INVALID_PARAMETER` if the token
// belongs to another session.
//
// The caller must be able to enable `SE_IMPERSONATE_NAME`, which the function
// enables for the duration of the call; otherwise it returns
// `ERROR_NOT_ALL_ASSIGNED`.
//
// The process gets the environment of the user of `token`, not the caller's,
// since the caller can belong to another user during over-the-shoulder
// elevation. It runs in the caller's session, not the session of `token`, and
// gets access to the caller's window station and desktop.
//
// `command_line` must be at most 1024 characters long, the limit of
// `CreateProcessWithTokenW()`; otherwise the function returns
// `ERROR_FILENAME_EXCED_RANGE`. `current_directory` must be an absolute path
// that the user of `token` can open.
base::expected<base::Process, DWORD> LaunchWithValidatedToken(
    const base::CommandLine& command_line,
    const base::win::AccessToken& token,
    const base::FilePath& current_directory);

}  // namespace updater::ui

#endif  // CHROME_UPDATER_WIN_UI_VALIDATED_TOKEN_LAUNCH_H_
