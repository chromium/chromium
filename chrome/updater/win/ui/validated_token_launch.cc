// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/updater/win/ui/validated_token_launch.h"

#include <windows.h>

#include <stddef.h>
#include <userenv.h>

#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/logging.h"
#include "base/process/process.h"
#include "base/types/expected.h"
#include "base/win/access_token.h"
#include "base/win/scoped_process_information.h"
#include "base/win/startup_information.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"

namespace updater::ui {

namespace {

// The documented limit of `lpCommandLine` in `CreateProcessWithTokenW()`.
constexpr size_t kMaxCommandLineLength = 1024;

}  // namespace

base::expected<base::Process, DWORD> LaunchWithValidatedToken(
    const base::CommandLine& command_line,
    const base::win::AccessToken& token,
    const base::FilePath& current_directory) {
  CHECK(current_directory.IsAbsolute());

  // `CreateProcessWithTokenW()` accepts at most 1024 characters, far fewer
  // than `CreateProcess()`. Check here so that this failure has its own error.
  std::wstring command_line_string = command_line.GetCommandLineString();
  if (command_line_string.size() > kMaxCommandLineLength) {
    return base::unexpected(static_cast<DWORD>(ERROR_FILENAME_EXCED_RANGE));
  }

  DWORD current_session_id = 0;
  if (!::ProcessIdToSessionId(::GetCurrentProcessId(), &current_session_id)) {
    return base::unexpected(::GetLastError());
  }

  // `CreateProcessWithTokenW()` runs the process in the caller's session, not
  // the session of `token`, and grants the user of `token` access to the
  // caller's window station and desktop. Refuse a token from another session,
  // so that its user doesn't get a process on this desktop. Use an error that
  // the duplication and privilege steps below don't return, so that logs tell
  // a session mismatch apart from a token without the required access.
  if (token.SessionId() != current_session_id) {
    return base::unexpected(static_cast<DWORD>(ERROR_INVALID_PARAMETER));
  }

  std::optional<base::win::AccessToken> primary_token = token.DuplicatePrimary(
      TOKEN_QUERY | TOKEN_ASSIGN_PRIMARY | TOKEN_DUPLICATE |
      TOKEN_ADJUST_DEFAULT | TOKEN_ADJUST_SESSIONID);
  if (!primary_token) {
    return base::unexpected(::GetLastError());
  }

  std::optional<base::win::AccessToken> current_process_token =
      base::win::AccessToken::FromCurrentProcess(/*impersonation=*/false,
                                                 TOKEN_ADJUST_PRIVILEGES);
  if (!current_process_token) {
    return base::unexpected(::GetLastError());
  }
  const std::optional<bool> previous_impersonate =
      current_process_token->SetPrivilege(SE_IMPERSONATE_NAME, /*enable=*/true);
  if (!previous_impersonate) {
    return base::unexpected(::GetLastError());
  }
  absl::Cleanup restore_previous_privileges = [&] {
    current_process_token->SetPrivilege(SE_IMPERSONATE_NAME,
                                        *previous_impersonate);
  };

  // The environment of the user of `token`, not the caller's.
  void* environment = nullptr;
  if (!::CreateEnvironmentBlock(&environment, primary_token->get(),
                                /*bInherit=*/FALSE)) {
    return base::unexpected(::GetLastError());
  }
  absl::Cleanup destroy_environment = [&] {
    ::DestroyEnvironmentBlock(environment);
  };

  base::win::StartupInformation startup_info;
  PROCESS_INFORMATION temp_process_info = {};
  if (!::CreateProcessWithTokenW(
          primary_token->get(), /*dwLogonFlags=*/0,
          command_line.GetProgram().value().c_str(), command_line_string.data(),
          CREATE_UNICODE_ENVIRONMENT, environment,
          current_directory.value().c_str(), startup_info.startup_info(),
          &temp_process_info)) {
    return base::unexpected(::GetLastError());
  }
  base::win::ScopedProcessInformation process_info(temp_process_info);
  base::Process process(process_info.TakeProcessHandle());
  const DWORD pid = process.Pid();
  VLOG(1) << __func__ << ": Started process, PID: " << pid;

  // Allow the spawned process to show windows in the foreground.
  if (!::AllowSetForegroundWindow(pid)) {
    VPLOG(1) << __func__ << ": ::AllowSetForegroundWindow failed";
  }

  return base::ok(std::move(process));
}

}  // namespace updater::ui
