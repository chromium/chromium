// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/updater/win/ui/validated_token_launch.h"

#include <windows.h>

#include <memory>
#include <optional>
#include <string>

#include "base/base_paths.h"
#include "base/base_switches.h"
#include "base/command_line.h"
#include "base/environment.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/path_service.h"
#include "base/process/process.h"
#include "base/scoped_environment_variable_override.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/multiprocess_test.h"
#include "base/test/test_timeouts.h"
#include "base/types/expected.h"
#include "base/win/access_token.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/multiprocess_func_list.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"

namespace updater::ui {

namespace {

// Set only in the parent; the child fails if it sees it.
constexpr char kParentOnlyEnvironmentVariable[] =
    "VALIDATED_TOKEN_LAUNCH_PARENT_ONLY_94D4A320";

// Tells the child which current directory to expect.
constexpr char kExpectedCurrentDirectorySwitch[] = "expected-current-directory";

// Exit codes of the child.
constexpr int kChildSucceeded = 0;
constexpr int kChildSawParentEnvironment = 1;
constexpr int kChildMissingUserEnvironment = 2;
constexpr int kChildNoCurrentDirectory = 3;
constexpr int kChildWrongCurrentDirectory = 4;

MULTIPROCESS_TEST_MAIN(ValidatedTokenLaunchChild) {
  std::unique_ptr<base::Environment> environment = base::Environment::Create();
  if (environment->HasVar(kParentOnlyEnvironmentVariable)) {
    return kChildSawParentEnvironment;
  }
  // An empty environment would also pass the check above. `USERPROFILE` is in
  // the environment of a user whose profile is loaded.
  if (!environment->HasVar("USERPROFILE")) {
    return kChildMissingUserEnvironment;
  }
  base::FilePath current_directory;
  if (!base::GetCurrentDirectory(&current_directory)) {
    return kChildNoCurrentDirectory;
  }
  return current_directory ==
                 base::CommandLine::ForCurrentProcess()->GetSwitchValuePath(
                     kExpectedCurrentDirectorySwitch)
             ? kChildSucceeded
             : kChildWrongCurrentDirectory;
}

}  // namespace

TEST(ValidatedTokenLaunchTest, UsesTokenEnvironmentAndCurrentDirectory) {
  // Skip unless this process can enable `SE_IMPERSONATE_NAME`. Restore the
  // previous state right away, so that the launch enables the privilege itself
  // when it starts disabled.
  std::optional<base::win::AccessToken> process_token =
      base::win::AccessToken::FromCurrentProcess(/*impersonation=*/false,
                                                 TOKEN_ADJUST_PRIVILEGES);
  ASSERT_TRUE(process_token);
  const std::optional<bool> previous_impersonate =
      process_token->SetPrivilege(SE_IMPERSONATE_NAME, /*enable=*/true);
  if (!previous_impersonate) {
    GTEST_SKIP() << "SE_IMPERSONATE_NAME is unavailable";
  }
  ASSERT_TRUE(
      process_token->SetPrivilege(SE_IMPERSONATE_NAME, *previous_impersonate));

  std::optional<base::win::AccessToken> token =
      base::win::AccessToken::FromCurrentProcess(/*impersonation=*/false,
                                                 TOKEN_DUPLICATE);
  ASSERT_TRUE(token);

  base::ScopedTempDir current_directory;
  ASSERT_TRUE(current_directory.CreateUniqueTempDir());
  base::ScopedEnvironmentVariableOverride parent_environment(
      kParentOnlyEnvironmentVariable, "parent-only");
  ASSERT_TRUE(
      base::Environment::Create()->HasVar(kParentOnlyEnvironmentVariable));

  base::CommandLine command_line =
      base::GetMultiProcessTestChildBaseCommandLine();
  command_line.AppendSwitchASCII(switches::kTestChildProcess,
                                 "ValidatedTokenLaunchChild");
  command_line.AppendSwitchPath(kExpectedCurrentDirectorySwitch,
                                current_directory.GetPath());

  ASSERT_OK_AND_ASSIGN(base::Process process,
                       LaunchWithValidatedToken(command_line, *token,
                                                current_directory.GetPath()));
  // Wait for the child to exit, so that it doesn't hold `current_directory`
  // when `ScopedTempDir` deletes it.
  absl::Cleanup terminate_process = [&] {
    process.Terminate(/*exit_code=*/0, /*wait=*/true);
  };
  int exit_code = -1;
  ASSERT_TRUE(process.WaitForExitWithTimeout(TestTimeouts::action_timeout(),
                                             &exit_code));
  EXPECT_EQ(exit_code, kChildSucceeded);
}

// The launch fails, rather than running the process as the caller, when the
// token cannot be duplicated. Nothing is started, so the error is the result.
TEST(ValidatedTokenLaunchTest, FailsWithoutDuplicateAccess) {
  std::optional<base::win::AccessToken> token =
      base::win::AccessToken::FromCurrentProcess(/*impersonation=*/false,
                                                 TOKEN_QUERY);
  ASSERT_TRUE(token);

  base::FilePath system_dir;
  ASSERT_TRUE(base::PathService::Get(base::DIR_SYSTEM, &system_dir));
  EXPECT_THAT(
      LaunchWithValidatedToken(base::CommandLine::FromString(L"more.com"),
                               *token, system_dir),
      base::test::ErrorIs(static_cast<DWORD>(ERROR_ACCESS_DENIED)));
}

// A command line longer than `CreateProcessWithTokenW()` accepts fails before
// anything is launched.
TEST(ValidatedTokenLaunchTest, FailsWithTooLongCommandLine) {
  std::optional<base::win::AccessToken> token =
      base::win::AccessToken::FromCurrentProcess(/*impersonation=*/false,
                                                 TOKEN_DUPLICATE);
  ASSERT_TRUE(token);

  base::CommandLine command_line = base::CommandLine::FromString(L"more.com");
  command_line.AppendArgNative(std::wstring(1024, L'x'));

  base::FilePath system_dir;
  ASSERT_TRUE(base::PathService::Get(base::DIR_SYSTEM, &system_dir));
  EXPECT_THAT(
      LaunchWithValidatedToken(command_line, *token, system_dir),
      base::test::ErrorIs(static_cast<DWORD>(ERROR_FILENAME_EXCED_RANGE)));
}

}  // namespace updater::ui
