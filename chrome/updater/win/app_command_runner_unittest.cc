// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/updater/win/app_command_runner.h"

#include <windows.h>

#include <shellapi.h>
#include <shlobj.h>
#include <stddef.h>

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <vector>

#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/scoped_temp_dir.h"
#include "base/memory/scoped_refptr.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/task_environment.h"
#include "base/test/test_timeouts.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "base/win/scoped_localalloc.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/updater/test/test_scope.h"
#include "chrome/updater/test/unit_test_util_win.h"
#include "chrome/updater/updater_branding.h"
#include "chrome/updater/util/win_util.h"
#include "chrome/updater/win/win_constants.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace updater {
namespace {

constexpr wchar_t kAppId1[] = L"{3B1A3CCA-0525-4418-93E6-A0DB3398EC9B}";

constexpr wchar_t kCmdLineValid[] =
    L"\"C:\\Program Files\\Windows Media Player\\wmpnscfg.exe\" /Close";

constexpr wchar_t kCmdId1[] = L"command 1";
constexpr wchar_t kCmdId2[] = L"command 2";

std::wstring GetCommandLine(int key, const std::wstring& exe_name) {
  base::FilePath programfiles_path;
  EXPECT_TRUE(base::PathService::Get(key, &programfiles_path));
  return base::CommandLine(programfiles_path.Append(exe_name))
      .GetCommandLineString();
}

}  // namespace

class AppCommandRunnerTestBase : public ::testing::Test {
 protected:
  void SetUp() override {
    test::SetupCmdExe(GetUpdaterScopeForTesting(), cmd_exe_command_line_,
                      temp_programfiles_dir_);
  }

  void TearDown() override {
    test::DeleteAppClientKey(GetUpdaterScopeForTesting(), kAppId1);
  }

  HResultOr<scoped_refptr<AppCommandRunner>> CreateAppCommandRunner(
      const std::wstring& app_id,
      const std::wstring& command_id,
      const std::wstring& command_line_format) {
    test::CreateAppCommandRegistry(GetUpdaterScopeForTesting(), app_id,
                                   command_id, command_line_format);
    return AppCommandRunner::LoadAppCommand(GetUpdaterScopeForTesting(), app_id,
                                            command_id);
  }

  HResultOr<scoped_refptr<AppCommandRunner>> CreateProcessLauncherRunner(
      const std::wstring& app_id,
      const std::wstring& name,
      const std::wstring& pv,
      const std::wstring& command_id,
      const std::wstring& command_line_format) {
    EXPECT_TRUE(IsSystemInstall(GetUpdaterScopeForTesting()));
    test::CreateLaunchCmdElevatedRegistry(app_id, name, pv, command_id,
                                          command_line_format);
    return AppCommandRunner::LoadAppCommand(GetUpdaterScopeForTesting(), app_id,
                                            command_id);
  }

  base::CommandLine cmd_exe_command_line_{base::CommandLine::NO_PROGRAM};
  base::ScopedTempDir temp_programfiles_dir_;
  base::test::TaskEnvironment environment_;
};

class AppCommandRunnerTest : public AppCommandRunnerTestBase {};

struct AppCommandFormatComponentsInvalidPathsTestCase {
  const UpdaterScope scope;
  const wchar_t* const command_format;
};

class AppCommandFormatComponentsInvalidPathsTest
    : public ::testing::WithParamInterface<
          AppCommandFormatComponentsInvalidPathsTestCase>,
      public AppCommandRunnerTestBase {};

INSTANTIATE_TEST_SUITE_P(
    AppCommandFormatComponentsInvalidPathsTestCases,
    AppCommandFormatComponentsInvalidPathsTest,
    ::testing::ValuesIn(std::vector<
                        AppCommandFormatComponentsInvalidPathsTestCase>{
        // An empty command format is invalid. `::CommandLineToArgvW` would
        // otherwise return the path of the current executable.
        {UpdaterScope::kUser, L""},
        {UpdaterScope::kSystem, L""},

        // Relative paths are invalid.
        {UpdaterScope::kUser, L"process.exe"},

        // Paths not under %ProgramFiles% or %ProgramFilesX86% are invalid for
        // system.
        {UpdaterScope::kSystem, L"\"C:\\foobar\\process.exe\""},
        {UpdaterScope::kSystem, L"C:\\ProgramFiles\\process.exe"},
        {UpdaterScope::kSystem, L"C:\\windows\\system32\\cmd.exe"},
    }));

TEST_P(AppCommandFormatComponentsInvalidPathsTest, TestCases) {
  base::FilePath executable;
  std::vector<std::wstring> parameters;
  EXPECT_EQ(
      AppCommandRunner::GetAppCommandFormatComponents(
          GetParam().scope, GetParam().command_format, executable, parameters),
      E_INVALIDARG);
}

class AppCommandFormatComponentsProgramFilesPathsTest
    : public ::testing::WithParamInterface<int>,
      public AppCommandRunnerTestBase {};

INSTANTIATE_TEST_SUITE_P(AppCommandFormatComponentsProgramFilesPathsTestCases,
                         AppCommandFormatComponentsProgramFilesPathsTest,
                         ::testing::ValuesIn(std::vector<int>{
                             base::DIR_PROGRAM_FILES,
                             base::DIR_PROGRAM_FILESX86,
                             base::DIR_PROGRAM_FILES6432}));

TEST_P(AppCommandFormatComponentsProgramFilesPathsTest, TestCases) {
  base::FilePath executable;
  std::vector<std::wstring> parameters;
  const std::wstring process_command_line =
      GetCommandLine(GetParam(), L"process.exe");
  ASSERT_EQ(AppCommandRunner::GetAppCommandFormatComponents(
                GetUpdaterScopeForTesting(), process_command_line, executable,
                parameters),
            S_OK);
  EXPECT_EQ(executable,
            base::CommandLine::FromString(process_command_line).GetProgram());
  EXPECT_TRUE(parameters.empty());
}

struct AppCommandFormatParameterTestCase {
  const wchar_t* const format_string;
  const wchar_t* const expected_output;
  const std::vector<std::wstring> substitutions;
  const std::wstring caller_sid = {};
};

class AppCommandFormatParameterTest
    : public ::testing::WithParamInterface<AppCommandFormatParameterTestCase>,
      public AppCommandRunnerTestBase {};

INSTANTIATE_TEST_SUITE_P(
    AppCommandFormatParameterTestCases,
    AppCommandFormatParameterTest,
    ::testing::ValuesIn(std::vector<AppCommandFormatParameterTestCase>{
        // Format string does not have any placeholders.
        {.format_string = L"abc=1 xyz=2 q",
         .expected_output = L"abc=1 xyz=2 q",
         .substitutions = {}},
        {.format_string = L" abc=1    xyz=2 q ",
         .expected_output = L" abc=1    xyz=2 q ",
         .substitutions = {}},

        // Format string has placeholders.
        {.format_string = L"abc=%1",
         .expected_output = L"abc=p1",
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.format_string = L"abc=%1  %3 %2=x  ",
         .expected_output = L"abc=p1  p3 p2=x  ",
         .substitutions = {L"p1", L"p2", L"p3"}},

        // Format string has correctly escaped literal `%` signs.
        {.format_string = L"%1",
         .expected_output = L"p1",
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.format_string = L"%%1",
         .expected_output = L"%1",
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.format_string = L"%%%1",
         .expected_output = L"%p1",
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.format_string = L"abc%%def%%",
         .expected_output = L"abc%def%",
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.format_string = L"%12",
         .expected_output = L"p12",
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.format_string = L"%1%2",
         .expected_output = L"p1p2",
         .substitutions = {L"p1", L"p2", L"p3"}},

        // Format string has %CALLER_SID%.
        {.format_string = L"%CALLER_SID%",
         .expected_output = L"S-1-5-21-1",
         .substitutions = {},
         .caller_sid = L"S-1-5-21-1"},
        {.format_string = L"--user-sid=%CALLER_SID%",
         .expected_output = L"--user-sid=S-1-5-21-1",
         .substitutions = {},
         .caller_sid = L"S-1-5-21-1"},
        {.format_string = L"--user-sid=\"%CALLER_SID%\"",
         .expected_output = L"--user-sid=\"S-1-5-21-1\"",
         .substitutions = {},
         .caller_sid = L"S-1-5-21-1"},
        {.format_string = L"--user-sid=%CALLER_SID% --udd=%1",
         .expected_output = L"--user-sid=S-1-5-21-1 --udd=p1",
         .substitutions = {L"p1"},
         .caller_sid = L"S-1-5-21-1"},
        {.format_string = L"%%CALLER_SID%%",
         .expected_output = L"%CALLER_SID%",
         .substitutions = {},
         .caller_sid = L"S-1-5-21-1"},
        {.format_string = L"%%%CALLER_SID%",
         .expected_output = L"%S-1-5-21-1",
         .substitutions = {},
         .caller_sid = L"S-1-5-21-1"},
        {.format_string = L"%caller_sid%",
         .expected_output = nullptr,
         .substitutions = {},
         .caller_sid = L"S-1-5-21-1"},
        {.format_string = L"%CALLER_SID",
         .expected_output = nullptr,
         .substitutions = {},
         .caller_sid = L"S-1-5-21-1"},
        {.format_string = L"%CALLER_SID%%",
         .expected_output = nullptr,
         .substitutions = {},
         .caller_sid = L"S-1-5-21-1"},
        {.format_string = L"%%CALLER_SID",
         .expected_output = L"%CALLER_SID",
         .substitutions = {},
         .caller_sid = L"S-1-5-21-1"},
        {.format_string = L"%1%CALLER_SID%",
         .expected_output = L"p1S-1-5-21-1",
         .substitutions = {L"p1"},
         .caller_sid = L"S-1-5-21-1"},
        {.format_string = L"--a=%CALLER_SID% --b=%CALLER_SID%",
         .expected_output = L"--a=S-1-5-21-1 --b=S-1-5-21-1",
         .substitutions = {},
         .caller_sid = L"S-1-5-21-1"},
        {.format_string = L"%1",
         .expected_output = L"%CALLER_SID%",
         .substitutions = {L"%CALLER_SID%"},
         .caller_sid = L"S-1-5-21-1"},

        // Format string has %CALLER_SID% but no caller_sid.
        {.format_string = L"%CALLER_SID%",
         .expected_output = nullptr,
         .substitutions = {}},
        {.format_string = L"--user-sid=%CALLER_SID%",
         .expected_output = nullptr,
         .substitutions = {}},

        // Format string has incorrect escaped `%` signs.
        {.format_string = L"unescaped percent %",
         .expected_output = nullptr,
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.format_string = L"unescaped %%% percents",
         .expected_output = nullptr,
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.format_string = L"always escape percent otherwise %error",
         .expected_output = nullptr,
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.format_string = L"% percents need to be escaped%",
         .expected_output = nullptr,
         .substitutions = {L"p1", L"p2", L"p3"}},

        // Format string has invalid values for the placeholder index.
        {.format_string = L"placeholder needs to be between 1 and 9, not %A",
         .expected_output = nullptr,
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.format_string = L"placeholder %4  is > size of substitutions vector",
         .expected_output = nullptr,
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.format_string = L"%1 is ok, but %8 or %9 is not ok",
         .expected_output = nullptr,
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.format_string = L"%4",
         .expected_output = nullptr,
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.format_string = L"abc=%1",
         .expected_output = nullptr,
         .substitutions = {}},
    }));

TEST_P(AppCommandFormatParameterTest, TestCases) {
  std::optional<std::wstring> output = AppCommandRunner::FormatParameter(
      GetParam().format_string, GetParam().substitutions,
      [&] { return GetParam().caller_sid; });
  if (GetParam().expected_output) {
    EXPECT_EQ(output.value(), GetParam().expected_output);
  } else {
    EXPECT_EQ(output, std::nullopt);
  }
}

struct AppCommandFormatComponentsAndCommandLineTestCase {
  const std::vector<std::wstring> input;
  const wchar_t* const output;
  const std::vector<std::wstring> substitutions;
  const std::wstring caller_sid = {};
};

class AppCommandFormatComponentsAndCommandLineTest
    : public ::testing::WithParamInterface<
          AppCommandFormatComponentsAndCommandLineTestCase>,
      public AppCommandRunnerTestBase {};

INSTANTIATE_TEST_SUITE_P(
    AppCommandFormatComponentsAndCommandLineTestCases,
    AppCommandFormatComponentsAndCommandLineTest,
    ::testing::ValuesIn(std::vector<
                        AppCommandFormatComponentsAndCommandLineTestCase>{
        // Unformatted parameters.
        {.input = {L"abc=1"}, .output = L"abc=1", .substitutions = {}},
        {.input = {L"abc=1", L"xyz=2"},
         .output = L"abc=1 xyz=2",
         .substitutions = {}},
        {.input = {L"abc=1", L"xyz=2", L"q"},
         .output = L"abc=1 xyz=2 q",
         .substitutions = {}},
        {.input = {L" abc=1  ", L"  xyz=2", L"q "},
         .output = L"abc=1 xyz=2 q",
         .substitutions = {}},
        {.input = {L"\"abc = 1\""},
         .output = L"\"abc = 1\"",
         .substitutions = {}},
        {.input = {L"abc\" = \"1", L"xyz=2"},
         .output = L"\"abc = 1\" xyz=2",
         .substitutions = {}},
        {.input = {L"\"abc = 1\""},
         .output = L"\"abc = 1\"",
         .substitutions = {}},
        {.input = {L"abc\" = \"1"},
         .output = L"\"abc = 1\"",
         .substitutions = {}},

        // Simple parameters.
        {.input = {L"abc=%1"},
         .output = L"abc=p1",
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.input = {L"abc=%1 ", L" %3", L" %2=x  "},
         .output = L"abc=p1 p3 p2=x",
         .substitutions = {L"p1", L"p2", L"p3"}},

        // Escaping valid `%` signs.
        {.input = {L"%1"},
         .output = L"p1",
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.input = {L"%%1"},
         .output = L"%1",
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.input = {L"%%%1"},
         .output = L"%p1",
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.input = {L"abc%%def%%"},
         .output = L"abc%def%",
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.input = {L"%12"},
         .output = L"p12",
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.input = {L"%1%2"},
         .output = L"p1p2",
         .substitutions = {L"p1", L"p2", L"p3"}},

        // Invalid `%` signs.
        {.input = {L"unescaped", L"percent", L"%"},
         .output = nullptr,
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.input = {L"unescaped", L"%%%", L"percents"},
         .output = nullptr,
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.input = {L"always", L"escape", L"percent", L"otherwise", L"%foobar"},
         .output = nullptr,
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.input = {L"%", L"percents", L"need", L"to", L"be", L"escaped%"},
         .output = nullptr,
         .substitutions = {L"p1", L"p2", L"p3"}},

        // Parameter index invalid or greater than substitutions.
        {.input = {L"placeholder", L"needs", L"to", L"be", L"between", L"1",
                   L"and", L"9,", L"not", L"%A"},
         .output = nullptr,
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.input = {L"placeholder", L"%4 ", L"is", L">", L"size", L"of",
                   L"input", L"substitutions"},
         .output = nullptr,
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.input = {L"%1", L"is", L"ok,", L"but", L"%8", L"or", L"%9", L"is",
                   L"not", L"ok"},
         .output = nullptr,
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.input = {L"%4"},
         .output = nullptr,
         .substitutions = {L"p1", L"p2", L"p3"}},
        {.input = {L"abc=%1"}, .output = nullptr, .substitutions = {}},

        // Special characters in the substitution.
        // embedded \ and \\.
        {.input = {L"%1"},
         .output = L"\"a\\b\\\\c\"",
         .substitutions = {L"a\\b\\\\c"}},
        // trailing \.
        {.input = {L"%1"}, .output = L"\"a\\\\\"", .substitutions = {L"a\\"}},
        // trailing \\.
        {.input = {L"%1"},
         .output = L"\"a\\\\\\\\\"",
         .substitutions = {L"a\\\\"}},
        // only \\.
        {.input = {L"%1"},
         .output = L"\"\\\\\\\\\"",
         .substitutions = {L"\\\\"}},
        // embedded quote.
        {.input = {L"%1"}, .output = L"\"a\\\"b\"", .substitutions = {L"a\"b"}},
        // trailing quote.
        {.input = {L"%1"},
         .output = L"\"abc\\\"\"",
         .substitutions = {L"abc\""}},
        // embedded \\".
        {.input = {L"%1"},
         .output = L"\"a\\\\\\\\\\\"b\"",
         .substitutions = {L"a\\\\\"b"}},
        // trailing \\".
        {.input = {L"%1"},
         .output = L"\"abc\\\\\\\\\\\"\"",
         .substitutions = {L"abc\\\\\""}},
        // embedded space.
        {.input = {L"%1"},
         .output = L"\"abc def\"",
         .substitutions = {L"abc def"}},
        // trailing space.
        {.input = {L"%1"},
         .output = L"\"abcdef \"",
         .substitutions = {L"abcdef "}},
        // leading space.
        {.input = {L"%1"},
         .output = L"\" abcdef\"",
         .substitutions = {L" abcdef"}},

        // %CALLER_SID% parameter.
        {.input = {L"--user-sid=%CALLER_SID%"},
         .output = L"--user-sid=S-1-5-21-1",
         .substitutions = {},
         .caller_sid = L"S-1-5-21-1"},
        {.input = {L"--user-sid=%CALLER_SID%", L"--udd=%1"},
         .output = L"--user-sid=S-1-5-21-1 --udd=p1",
         .substitutions = {L"p1"},
         .caller_sid = L"S-1-5-21-1"},
        {.input = {L"--user-sid=%CALLER_SID%"},
         .output = nullptr,
         .substitutions = {}},
    }));

TEST_P(AppCommandFormatComponentsAndCommandLineTest, TestCases) {
  const std::wstring process_command_line =
      GetCommandLine(base::DIR_PROGRAM_FILES, L"process.exe");
  base::FilePath executable;
  std::vector<std::wstring> parameters;

  ASSERT_EQ(AppCommandRunner::GetAppCommandFormatComponents(
                GetUpdaterScopeForTesting(),
                base::StrCat({process_command_line, L" ",
                              base::JoinString(GetParam().input, L" ")}),
                executable, parameters),
            S_OK);
  EXPECT_EQ(executable,
            base::CommandLine::FromString(process_command_line).GetProgram());
  EXPECT_EQ(parameters.size(), GetParam().input.size());

  std::optional<std::wstring> command_line =
      AppCommandRunner::FormatAppCommandLine(
          parameters, GetParam().substitutions,
          [&] { return GetParam().caller_sid; });
  if (!GetParam().output) {
    EXPECT_EQ(command_line, std::nullopt);
    return;
  }

  EXPECT_EQ(command_line.value(), GetParam().output);

  if (GetParam().input[0] != L"%1" || GetParam().substitutions.size() != 1) {
    return;
  }

  // The formatted output is now sent through ::CommandLineToArgvW to
  // verify that it produces the original substitution.
  std::wstring cmd = base::StrCat({L"process.exe ", command_line.value()});
  int num_args = 0;
  base::win::ScopedLocalAllocTyped<wchar_t*> argv_handle(
      ::CommandLineToArgvW(cmd.c_str(), &num_args));
  ASSERT_TRUE(argv_handle);
  EXPECT_EQ(num_args, 2) << "substitution '" << GetParam().substitutions[0]
                         << "' gave command line '" << cmd
                         << "' which unexpectedly did not parse to a single "
                         << "argument.";

  // SAFETY: the unsafe buffer is present because ::CommandLineToArgvW call. The
  // code is safe because `num_args` is checked as a size_t value.
  UNSAFE_BUFFERS(const base::span<wchar_t*> safe_argv_handle{
      argv_handle.get(), base::checked_cast<size_t>(num_args)});
  EXPECT_EQ(safe_argv_handle[1], GetParam().substitutions[0])
      << "substitution '" << GetParam().substitutions[0]
      << "' gave command line '" << cmd << "' which did not parse back to the "
      << "original substitution";
}

struct AppCommandTestCase {
  const std::vector<std::wstring> input;
  const std::vector<std::wstring> substitutions;
  const int expected_exit_code;
  const std::wstring caller_sid = {};
};

TEST_F(AppCommandRunnerTest, NoApp) {
  HResultOr<scoped_refptr<AppCommandRunner>> app_command_runner =
      AppCommandRunner::LoadAppCommand(GetUpdaterScopeForTesting(), kAppId1,
                                       kCmdId1);
  EXPECT_FALSE(app_command_runner.has_value());
}

TEST_F(AppCommandRunnerTest, NoCmd) {
  test::CreateAppCommandRegistry(GetUpdaterScopeForTesting(), kAppId1, kCmdId1,
                                 kCmdLineValid);
  HResultOr<scoped_refptr<AppCommandRunner>> app_command_runner =
      AppCommandRunner::LoadAppCommand(GetUpdaterScopeForTesting(), kAppId1,
                                       kCmdId2);
  EXPECT_FALSE(app_command_runner.has_value());
}

class RunAppCommandFormatTest
    : public ::testing::WithParamInterface<AppCommandTestCase>,
      public AppCommandRunnerTestBase {};

INSTANTIATE_TEST_SUITE_P(RunAppCommandFormatTestCases,
                         RunAppCommandFormatTest,
                         ::testing::ValuesIn(std::vector<AppCommandTestCase>{
                             {.input = {L"/c", L"exit 7"},
                              .substitutions = {},
                              .expected_exit_code = 7},
                             {.input = {L"/c", L"exit %1"},
                              .substitutions = {L"5420"},
                              .expected_exit_code = 5420},
                             {.input = {L"/c", L"exit %CALLER_SID%"},
                              .substitutions = {},
                              .expected_exit_code = 42,
                              .caller_sid = L"42"},
                         }));

TEST_P(RunAppCommandFormatTest, TestCases) {
  scoped_refptr<AppCommandRunner> app_command_runner =
      base::MakeRefCounted<AppCommandRunner>(kAppId1);

  base::Process process;
  ASSERT_EQ(app_command_runner->Run(GetParam().substitutions, process),
            E_UNEXPECTED);

  ASSERT_OK_AND_ASSIGN(
      app_command_runner,
      CreateAppCommandRunner(
          kAppId1, kCmdId1,
          base::StrCat({cmd_exe_command_line_.GetCommandLineString(), L" ",
                        base::JoinString(GetParam().input, L" ")})));
  ASSERT_HRESULT_SUCCEEDED(app_command_runner->Run(
      GetParam().substitutions, [&] { return GetParam().caller_sid; },
      process));

  int exit_code = 0;
  EXPECT_TRUE(process.WaitForExitWithTimeout(TestTimeouts::action_max_timeout(),
                                             &exit_code));
  EXPECT_EQ(exit_code, GetParam().expected_exit_code);
}

TEST_F(AppCommandRunnerTest, RunCallerSidMissing) {
  base::Process process;
  ASSERT_OK_AND_ASSIGN(
      scoped_refptr<AppCommandRunner> app_command_runner,
      CreateAppCommandRunner(
          kAppId1, kCmdId1,
          base::StrCat({cmd_exe_command_line_.GetCommandLineString(),
                        L" /c exit %CALLER_SID%"})));
  EXPECT_EQ(app_command_runner->Run({}, process), E_INVALIDARG);
}

TEST_F(AppCommandRunnerTest, CheckChromeBrandedName) {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  EXPECT_EQ("Google Chrome", BROWSER_PRODUCT_NAME_STRING);
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)
}

struct RunProcessLauncherFormatTestCase {
  const wchar_t* const app_name;
  const wchar_t* const app_version;
  const wchar_t* const cmd_id;
  const std::vector<std::wstring> input;
  const int expected_exit_code;
  const int expected_hr;
};

class RunProcessLauncherFormatTest
    : public ::testing::WithParamInterface<RunProcessLauncherFormatTestCase>,
      public AppCommandRunnerTestBase {};

INSTANTIATE_TEST_SUITE_P(
    RunProcessLauncherFormatTestCases,
    RunProcessLauncherFormatTest,
    ::testing::ValuesIn(std::vector<RunProcessLauncherFormatTestCase>{
        {.app_name = L"foo",
         .app_version = L"1.0.0.0",
         .cmd_id = L"cmd1",
         .input = {L"/c", L"exit 7"},
         .expected_exit_code = 7,
         .expected_hr = E_INVALIDARG},
        {.app_name = L"foo",
         .app_version = L"110.0.5434.0",
         .cmd_id = L"cmd",
         .input = {L"/c", L"exit 7"},
         .expected_exit_code = 7,
         .expected_hr = E_INVALIDARG},
        {.app_name = L"Chrome",
         .app_version = L"110.0.5434.0",
         .cmd_id = L"cmd",
         .input = {L"/c", L"exit 7"},
         .expected_exit_code = 7,
         .expected_hr = E_INVALIDARG},
        {.app_name = L"Not" BROWSER_PRODUCT_NAME_STRING,
         .app_version = L"110.0.5434.0",
         .cmd_id = L"cmd",
         .input = {L"/c", L"exit 7"},
         .expected_exit_code = 7,
         .expected_hr = E_INVALIDARG},
        {.app_name = L"" BROWSER_PRODUCT_NAME_STRING,
         .app_version = L"110.0.5434.0",
         .cmd_id = L"cmd",
         .input = {L"/c", L"exit 7"},
         .expected_exit_code = 7,
         .expected_hr = S_OK},
        {.app_name = L"" BROWSER_PRODUCT_NAME_STRING L" Beta",
         .app_version = L"1.0.0.0",
         .cmd_id = L"cmd",
         .input = {L"/c", L"exit 7"},
         .expected_exit_code = 7,
         .expected_hr = S_OK},
        {.app_name = L"" BROWSER_PRODUCT_NAME_STRING " Dev",
         .app_version = L"110.0.0.0",
         .cmd_id = L"cmd",
         .input = {L"/c", L"exit 7"},
         .expected_exit_code = 7,
         .expected_hr = S_OK},
        {.app_name = L"" BROWSER_PRODUCT_NAME_STRING " SxS",
         .app_version = L"110.0.0.0",
         .cmd_id = L"cmd",
         .input = {L"/c", L"exit 7"},
         .expected_exit_code = 7,
         .expected_hr = S_OK},
    }));

TEST_P(RunProcessLauncherFormatTest, TestCases) {
  if (!IsSystemInstall(GetUpdaterScopeForTesting())) {
    return;
  }

  base::Process process;
  HResultOr<scoped_refptr<AppCommandRunner>> app_command_runner =
      CreateProcessLauncherRunner(
          kAppId1, GetParam().app_name, GetParam().app_version,
          GetParam().cmd_id,
          base::StrCat({cmd_exe_command_line_.GetCommandLineString(), L" ",
                        base::JoinString(GetParam().input, L" ")}));
  ASSERT_EQ(app_command_runner.error_or(S_OK), GetParam().expected_hr);
  if (FAILED(GetParam().expected_hr)) {
    return;
  }

  ASSERT_HRESULT_SUCCEEDED(app_command_runner.value()->Run({}, process));

  int exit_code = 0;
  EXPECT_TRUE(process.WaitForExitWithTimeout(TestTimeouts::action_max_timeout(),
                                             &exit_code));
  EXPECT_EQ(exit_code, GetParam().expected_exit_code);
}

struct RunBothFormatsTestCase {
  const wchar_t* const cmd_id_to_execute;
  const wchar_t* const cmd_id_appcommand;
  const std::vector<std::wstring> input_appcommand;
  const wchar_t* const cmd_id_processlauncher;
  const std::vector<std::wstring> input_processlauncher;
  const int expected_exit_code;
};

class RunBothFormatsTest
    : public ::testing::WithParamInterface<RunBothFormatsTestCase>,
      public AppCommandRunnerTestBase {};

INSTANTIATE_TEST_SUITE_P(
    RunBothFormatsTestCases,
    RunBothFormatsTest,
    ::testing::ValuesIn(std::vector<RunBothFormatsTestCase>{
        // both formats in registry; AppCommand overrides ProcessLauncher entry.
        {.cmd_id_to_execute = L"cmd",
         .cmd_id_appcommand = L"cmd",
         .input_appcommand = {L"/c", L"exit 7"},
         .cmd_id_processlauncher = L"cmd",
         .input_processlauncher = {L"/c", L"exit 14"},
         .expected_exit_code = 7},
        // only AppCommand format in registry.
        {.cmd_id_to_execute = L"cmd",
         .cmd_id_appcommand = L"cmd",
         .input_appcommand = {L"/c", L"exit 21"},
         .cmd_id_processlauncher = nullptr,
         .input_processlauncher = {},
         .expected_exit_code = 21},
        // only ProcessLauncher format in registry.
        {.cmd_id_to_execute = L"cmd",
         .cmd_id_appcommand = nullptr,
         .input_appcommand = {},
         .cmd_id_processlauncher = L"cmd",
         .input_processlauncher = {L"/c", L"exit 28"},
         .expected_exit_code = 28},
        // both formats in registry, but AppCommand has a different command ID,
        // so does not override ProcessLauncher entry.
        {.cmd_id_to_execute = L"cmd",
         .cmd_id_appcommand = L"cmd2",
         .input_appcommand = {L"/c", L"exit 7"},
         .cmd_id_processlauncher = L"cmd",
         .input_processlauncher = {L"/c", L"exit 35"},
         .expected_exit_code = 35},
    }));

TEST_P(RunBothFormatsTest, TestCases) {
  if (!IsSystemInstall(GetUpdaterScopeForTesting())) {
    GTEST_SKIP();
  }

  scoped_refptr<AppCommandRunner> app_command_runner =
      base::MakeRefCounted<AppCommandRunner>(kAppId1);
  base::Process process;
  ASSERT_EQ(app_command_runner->Run({}, process), E_UNEXPECTED);

  if (GetParam().cmd_id_appcommand) {
    test::CreateAppCommandRegistry(
        GetUpdaterScopeForTesting(), kAppId1, GetParam().cmd_id_appcommand,
        base::StrCat({cmd_exe_command_line_.GetCommandLineString(), L" ",
                      base::JoinString(GetParam().input_appcommand, L" ")}));
  }

  if (GetParam().cmd_id_processlauncher) {
    test::CreateLaunchCmdElevatedRegistry(
        kAppId1, L"" BROWSER_PRODUCT_NAME_STRING, L"1.0.0.0",
        GetParam().cmd_id_processlauncher,
        base::StrCat(
            {cmd_exe_command_line_.GetCommandLineString(), L" ",
             base::JoinString(GetParam().input_processlauncher, L" ")}));
  }

  ASSERT_OK_AND_ASSIGN(
      app_command_runner,
      AppCommandRunner::LoadAppCommand(GetUpdaterScopeForTesting(), kAppId1,
                                       GetParam().cmd_id_to_execute));

  ASSERT_HRESULT_SUCCEEDED(app_command_runner->Run({}, process));

  int exit_code = 0;
  EXPECT_TRUE(process.WaitForExitWithTimeout(TestTimeouts::action_max_timeout(),
                                             &exit_code));
  EXPECT_EQ(exit_code, GetParam().expected_exit_code);

  test::DeleteAppClientKey(GetUpdaterScopeForTesting(), kAppId1);
}

struct EachAppCommand {
  const std::vector<std::wstring> input;
  const wchar_t* const command_id;
};

using LoadAutoRunOnOsUpgradeAppCommandsTestCase = std::vector<EachAppCommand>;

class LoadAutoRunOnOsUpgradeAppCommandsTest
    : public ::testing::WithParamInterface<
          LoadAutoRunOnOsUpgradeAppCommandsTestCase>,
      public AppCommandRunnerTestBase {};

INSTANTIATE_TEST_SUITE_P(
    LoadAutoRunOnOsUpgradeAppCommandsTestCases,
    LoadAutoRunOnOsUpgradeAppCommandsTest,
    ::testing::ValuesIn(std::vector<LoadAutoRunOnOsUpgradeAppCommandsTestCase>{
        {
            {{L"/c", L"exit 7"}, kCmdId1},
            {{L"/c", L"exit 5420"}, kCmdId2},
        },
        {
            {{L"/c", L"exit 7"}, kCmdId1},
            {{L"/c", L"exit 5420"}, kCmdId2},
            {{L"/c", L"exit 3"}, L"command 3"},
            {{L"/c", L"exit 4"}, L"command 4"},
        }}));

TEST_P(LoadAutoRunOnOsUpgradeAppCommandsTest, TestCases) {
  std::ranges::for_each(GetParam(), [&](const auto& app_command) {
    test::CreateAppCommandOSUpgradeRegistry(
        GetUpdaterScopeForTesting(), kAppId1, app_command.command_id,
        base::StrCat({cmd_exe_command_line_.GetCommandLineString(), L" ",
                      base::JoinString(app_command.input, L" ")}));
  });

  const std::vector<scoped_refptr<AppCommandRunner>> app_command_runners =
      AppCommandRunner::LoadAutoRunOnOsUpgradeAppCommands(
          GetUpdaterScopeForTesting(), kAppId1);

  ASSERT_EQ(std::size(app_command_runners), std::size(GetParam()));
  std::ranges::for_each(
      app_command_runners, [&](const auto& app_command_runner) {
        base::Process process;
        EXPECT_HRESULT_SUCCEEDED(app_command_runner->Run({}, process));
        EXPECT_TRUE(process.WaitForExit(/*exit_code=*/nullptr));
      });
}

struct AppCommandOutputTestCase {
  const std::vector<std::wstring> input;
  const std::string expected_output;
};

class AppCommandOutputTest
    : public ::testing::WithParamInterface<AppCommandOutputTestCase>,
      public AppCommandRunnerTestBase {};

INSTANTIATE_TEST_SUITE_P(
    AppCommandOutputTestCases,
    AppCommandOutputTest,
    ::testing::ValuesIn(std::vector<AppCommandOutputTestCase>{
        {{L"/c", L"\"echo hello\""}, "hello\r\n"},
        {{L"/c", L"exit"}, ""},
    }));

TEST_P(AppCommandOutputTest, TestCases) {
  base::Process process;
  ASSERT_OK_AND_ASSIGN(
      scoped_refptr<AppCommandRunner> app_command_runner,
      CreateAppCommandRunner(
          kAppId1, kCmdId1,
          base::StrCat({cmd_exe_command_line_.GetCommandLineString(), L" ",
                        base::JoinString(GetParam().input, L" ")})));
  ASSERT_HRESULT_SUCCEEDED(app_command_runner->Run({}, process));

  EXPECT_TRUE(
      app_command_runner->TimedWait(TestTimeouts::action_max_timeout()));
  EXPECT_FALSE(process.IsRunning());
  EXPECT_EQ(app_command_runner->output(), GetParam().expected_output);
  EXPECT_EQ(app_command_runner->exit_code(), 0U);
}

}  // namespace updater
