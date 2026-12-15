// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/credential_provider/gaiacp/gcp_utils.h"

#include <windows.h>

#include <shlobj.h>

#include <algorithm>
#include <array>
#include <string_view>

#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/process/launch.h"
#include "base/strings/strcat.h"
#include "base/strings/strcat_win.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/test_file_util.h"
#include "base/test/test_reg_util_win.h"
#include "base/values.h"
#include "base/win/access_token.h"
#include "base/win/scoped_bstr.h"
#include "base/win/scoped_handle.h"
#include "base/win/security_descriptor.h"
#include "base/win/security_util.h"
#include "base/win/sid.h"
#include "build/build_config.h"
#include "chrome/credential_provider/common/gcp_strings.h"
#include "chrome/credential_provider/gaiacp/mdm_utils.h"
#include "chrome/credential_provider/gaiacp/reg_utils.h"
#include "chrome/credential_provider/test/gcp_fakes.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace credential_provider {

using ::testing::AllOf;
using ::testing::HasSubstr;
using ::testing::Not;
using ::testing::Optional;
using ::testing::StartsWith;

TEST(GcpPasswordTest, GenerateRandomPassword) {
  wchar_t password[64];

  OSUserManager* manager = OSUserManager::Get();

  // Password buffer must be minimum length.
  ASSERT_NE(S_OK, manager->GenerateRandomPassword(password, 0));
  ASSERT_NE(S_OK, manager->GenerateRandomPassword(password, 23));

  // Generate a few passwords and make sure length i correct.
  for (int i = 0; i < 100; ++i) {
    ASSERT_EQ(S_OK,
              manager->GenerateRandomPassword(password, std::size(password)));
    ASSERT_LT(24u, wcslen(password));
  }
}

TEST(GcpOsVersionTest, GetOsFromRegistries) {
  registry_util::RegistryOverrideManager registry_override_;
  InitializeRegistryOverrideForTesting(&registry_override_);
  wchar_t kOsRegistryPath[] =
      L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
  wchar_t kOsMajorName[] = L"CurrentMajorVersionNumber";
  wchar_t kOsMinorName[] = L"CurrentMinorVersionNumber";
  wchar_t kOsBuildName[] = L"CurrentBuildNumber";
  wchar_t kOsBuild[] = L"10819";
  DWORD major = 15;
  DWORD minor = 1;

  SetMachineRegDWORD(kOsRegistryPath, kOsMajorName, major);
  SetMachineRegDWORD(kOsRegistryPath, kOsMinorName, minor);
  SetMachineRegString(kOsRegistryPath, kOsBuildName, kOsBuild);

  std::string version;
  GetOsVersion(&version);

  ASSERT_EQ(version, "15.1.10819");
}

class GcpProcHelperTest : public ::testing::Test {
 protected:
  void CreateHandle(base::win::ScopedHandle* handle);

  bool TestPipe(const base::win::ScopedHandle::Handle& reading,
                const base::win::ScopedHandle::Handle& writing);

  void StripCrLf(base::span<char> buffer);

  FakeOSUserManager fake_os_user_manager_;
};

void GcpProcHelperTest::CreateHandle(base::win::ScopedHandle* handle) {
  handle->Set(
      ::CreateFileW(L"nul:", FILE_GENERIC_READ | FILE_GENERIC_WRITE,
                    FILE_SHARE_DELETE | FILE_SHARE_READ | FILE_SHARE_WRITE,
                    nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
  ASSERT_TRUE(handle->is_valid());
}

bool GcpProcHelperTest::TestPipe(
    const base::win::ScopedHandle::Handle& reading,
    const base::win::ScopedHandle::Handle& writing) {
  std::array<char, 8> input_buffer = {};
  std::array<char, 8> output_buffer = {};
  base::span(input_buffer).first(6u).copy_from(std::to_array("hello"));
  const DWORD kExpectedDataLength = strlen(input_buffer.data()) + 1;

  // Make sure what is written can be read.
  DWORD written;
  EXPECT_TRUE(::WriteFile(writing, input_buffer.data(), kExpectedDataLength,
                          &written, nullptr));
  EXPECT_EQ(kExpectedDataLength, written);

  DWORD read;
  EXPECT_TRUE(ReadFile(reading, output_buffer.data(), std::size(output_buffer),
                       &read, nullptr));
  EXPECT_EQ(kExpectedDataLength, read);
  return std::string_view(input_buffer.data()) ==
         std::string_view(output_buffer.data());
}

void GcpProcHelperTest::StripCrLf(base::span<char> buffer) {
  // Find the NUL terminator or use full size if not found.
  auto it = std::ranges::find(buffer, '\0');
  auto content =
      buffer.first(static_cast<size_t>(std::distance(buffer.begin(), it)));
  for (char& c : content) {
    if (c == '\n' || c == '\r') {
      c = 0;
    }
  }
}

TEST_F(GcpProcHelperTest, ScopedStartupInfo) {
  ScopedStartupInfo info;
  ASSERT_EQ(sizeof(STARTUPINFOW), info.GetInfo()->cb);
  ASSERT_EQ(nullptr, info.GetInfo()->lpDesktop);
  ASSERT_EQ(0u, info.GetInfo()->dwFlags & STARTF_USESTDHANDLES);
  ASSERT_EQ(INVALID_HANDLE_VALUE, info.GetInfo()->hStdInput);
  ASSERT_EQ(INVALID_HANDLE_VALUE, info.GetInfo()->hStdOutput);
  ASSERT_EQ(INVALID_HANDLE_VALUE, info.GetInfo()->hStdError);
}

TEST_F(GcpProcHelperTest, ScopedStartupInfo_desktop) {
  ScopedStartupInfo info(L"desktop");
  ASSERT_EQ(sizeof(STARTUPINFOW), info.GetInfo()->cb);
  ASSERT_STREQ(L"desktop", info.GetInfo()->lpDesktop);
  ASSERT_EQ(0u, info.GetInfo()->dwFlags & STARTF_USESTDHANDLES);
  ASSERT_EQ(INVALID_HANDLE_VALUE, info.GetInfo()->hStdInput);
  ASSERT_EQ(INVALID_HANDLE_VALUE, info.GetInfo()->hStdOutput);
  ASSERT_EQ(INVALID_HANDLE_VALUE, info.GetInfo()->hStdError);
}

TEST_F(GcpProcHelperTest, ScopedStartupInfo_handles) {
  ScopedStartupInfo info;
  base::win::ScopedHandle shstdin;
  CreateHandle(&shstdin);
  base::win::ScopedHandle shstdout;
  CreateHandle(&shstdout);
  base::win::ScopedHandle shstderr;
  CreateHandle(&shstderr);

  // Setting handles in the info should take ownership.
  ASSERT_EQ(S_OK, info.SetStdHandles(&shstdin, &shstdout, &shstderr));
  ASSERT_FALSE(shstdin.is_valid());
  ASSERT_FALSE(shstdout.is_valid());
  ASSERT_FALSE(shstderr.is_valid());
  ASSERT_EQ(static_cast<DWORD>(STARTF_USESTDHANDLES),
            info.GetInfo()->dwFlags & STARTF_USESTDHANDLES);
  ASSERT_NE(INVALID_HANDLE_VALUE, info.GetInfo()->hStdInput);
  ASSERT_NE(INVALID_HANDLE_VALUE, info.GetInfo()->hStdOutput);
  ASSERT_NE(INVALID_HANDLE_VALUE, info.GetInfo()->hStdError);
}

TEST_F(GcpProcHelperTest, ScopedStartupInfo_somehandles) {
  ScopedStartupInfo info;
  base::win::ScopedHandle shstdin;
  base::win::ScopedHandle shstdout;
  CreateHandle(&shstdout);
  base::win::ScopedHandle shstderr;

  // Setting handles in the info should take ownership.
  ASSERT_EQ(S_OK, info.SetStdHandles(&shstdin, &shstdout, &shstderr));
  ASSERT_FALSE(shstdin.is_valid());
  ASSERT_FALSE(shstdout.is_valid());
  ASSERT_FALSE(shstderr.is_valid());
  ASSERT_EQ(static_cast<DWORD>(STARTF_USESTDHANDLES),
            info.GetInfo()->dwFlags & STARTF_USESTDHANDLES);
  ASSERT_EQ(::GetStdHandle(STD_INPUT_HANDLE), info.GetInfo()->hStdInput);
  ASSERT_NE(INVALID_HANDLE_VALUE, info.GetInfo()->hStdOutput);
  ASSERT_EQ(::GetStdHandle(STD_ERROR_HANDLE), info.GetInfo()->hStdError);
}

TEST_F(GcpProcHelperTest, CreatePipeForChildProcess_ParentReads) {
  base::win::ScopedHandle reading;
  base::win::ScopedHandle writing;

  ASSERT_EQ(S_OK, CreatePipeForChildProcess(false, false, &reading, &writing));
  ASSERT_TRUE(reading.is_valid());
  ASSERT_TRUE(writing.is_valid());

  DWORD flags;
  ASSERT_TRUE(::GetHandleInformation(reading.get(), &flags));
  ASSERT_EQ(0u, flags & HANDLE_FLAG_INHERIT);
  ASSERT_TRUE(::GetHandleInformation(writing.get(), &flags));
  ASSERT_EQ(static_cast<DWORD>(HANDLE_FLAG_INHERIT),
            flags & HANDLE_FLAG_INHERIT);

  EXPECT_TRUE(TestPipe(reading.get(), writing.get()));
}

TEST_F(GcpProcHelperTest, CreatePipeForChildProcess_ChildReads) {
  base::win::ScopedHandle reading;
  base::win::ScopedHandle writing;

  ASSERT_EQ(S_OK, CreatePipeForChildProcess(true, false, &reading, &writing));
  ASSERT_TRUE(reading.is_valid());
  ASSERT_TRUE(writing.is_valid());

  DWORD flags;
  ASSERT_TRUE(::GetHandleInformation(reading.get(), &flags));
  ASSERT_EQ(static_cast<DWORD>(HANDLE_FLAG_INHERIT),
            flags & HANDLE_FLAG_INHERIT);
  ASSERT_TRUE(::GetHandleInformation(writing.get(), &flags));
  ASSERT_EQ(0u, flags & HANDLE_FLAG_INHERIT);

  EXPECT_TRUE(TestPipe(reading.get(), writing.get()));
}

TEST_F(GcpProcHelperTest, CreatePipeForChildProcess_ParentReadsNul) {
  base::win::ScopedHandle reading;
  base::win::ScopedHandle writing;

  ASSERT_EQ(S_OK, CreatePipeForChildProcess(false, true, &reading, &writing));
  ASSERT_FALSE(reading.is_valid());
  ASSERT_TRUE(writing.is_valid());  // Writes to nul:

  DWORD flags;
  ASSERT_TRUE(::GetHandleInformation(writing.get(), &flags));
  ASSERT_EQ(static_cast<DWORD>(HANDLE_FLAG_INHERIT),
            flags & HANDLE_FLAG_INHERIT);
}

TEST_F(GcpProcHelperTest, CreatePipeForChildProcess_ChildReadsNul) {
  base::win::ScopedHandle reading;
  base::win::ScopedHandle writing;

  ASSERT_EQ(S_OK, CreatePipeForChildProcess(true, true, &reading, &writing));
  ASSERT_TRUE(reading.is_valid());  // Reads from nul:
  ASSERT_FALSE(writing.is_valid());

  DWORD flags;
  ASSERT_TRUE(::GetHandleInformation(reading.get(), &flags));
  ASSERT_EQ(static_cast<DWORD>(HANDLE_FLAG_INHERIT),
            flags & HANDLE_FLAG_INHERIT);
}

TEST_F(GcpProcHelperTest, InitializeStdHandles_ParentToChild) {
  ScopedStartupInfo startupinfo;
  StdParentHandles parent_handles;

  ASSERT_EQ(S_OK, InitializeStdHandles(CommDirection::kParentToChildOnly,
                                       kAllStdHandles,
                                       /* create_named_pipe_for_stdin=*/false,
                                       &startupinfo, &parent_handles));

  // Check parent handles.
  ASSERT_TRUE(parent_handles.hstdin_write.is_valid());
  ASSERT_FALSE(parent_handles.hstdout_read.is_valid());
  ASSERT_FALSE(parent_handles.hstderr_read.is_valid());

  // Check child handles.  stdout and stderr go to nul:.
  ASSERT_NE(nullptr, startupinfo.GetInfo()->hStdInput);
  ASSERT_NE(INVALID_HANDLE_VALUE, startupinfo.GetInfo()->hStdInput);
  ASSERT_NE(nullptr, startupinfo.GetInfo()->hStdOutput);
  ASSERT_NE(INVALID_HANDLE_VALUE, startupinfo.GetInfo()->hStdOutput);
  ASSERT_NE(nullptr, startupinfo.GetInfo()->hStdError);
  ASSERT_NE(INVALID_HANDLE_VALUE, startupinfo.GetInfo()->hStdError);

  EXPECT_TRUE(TestPipe(startupinfo.GetInfo()->hStdInput,
                       parent_handles.hstdin_write.get()));
}

TEST_F(GcpProcHelperTest, InitializeStdHandles_ChildToParent) {
  ScopedStartupInfo startupinfo;
  StdParentHandles parent_handles;

  ASSERT_EQ(S_OK, InitializeStdHandles(CommDirection::kChildToParentOnly,
                                       kAllStdHandles,
                                       /* create_named_pipe_for_stdin=*/false,
                                       &startupinfo, &parent_handles));

  // Check parent handles.
  ASSERT_FALSE(parent_handles.hstdin_write.is_valid());
  ASSERT_TRUE(parent_handles.hstdout_read.is_valid());
  ASSERT_TRUE(parent_handles.hstderr_read.is_valid());

  // Check child handles.  stdin comes from nul:.
  ASSERT_NE(nullptr, startupinfo.GetInfo()->hStdInput);
  ASSERT_NE(INVALID_HANDLE_VALUE, startupinfo.GetInfo()->hStdInput);
  ASSERT_NE(nullptr, startupinfo.GetInfo()->hStdOutput);
  ASSERT_NE(INVALID_HANDLE_VALUE, startupinfo.GetInfo()->hStdOutput);
  ASSERT_NE(nullptr, startupinfo.GetInfo()->hStdError);
  ASSERT_NE(INVALID_HANDLE_VALUE, startupinfo.GetInfo()->hStdError);

  EXPECT_TRUE(TestPipe(parent_handles.hstdout_read.get(),
                       startupinfo.GetInfo()->hStdOutput));
}

TEST_F(GcpProcHelperTest, InitializeStdHandles_ParentChildBirectional) {
  ScopedStartupInfo startupinfo;
  StdParentHandles parent_handles;

  ASSERT_EQ(S_OK,
            InitializeStdHandles(CommDirection::kBidirectional, kAllStdHandles,
                                 /* create_named_pipe_for_stdin=*/false,
                                 &startupinfo, &parent_handles));

  // Check parent handles.
  ASSERT_TRUE(parent_handles.hstdin_write.is_valid());
  ASSERT_TRUE(parent_handles.hstdout_read.is_valid());
  ASSERT_TRUE(parent_handles.hstderr_read.is_valid());

  // Check child handles.  stdin comes from nul:.
  ASSERT_NE(nullptr, startupinfo.GetInfo()->hStdInput);
  ASSERT_NE(INVALID_HANDLE_VALUE, startupinfo.GetInfo()->hStdInput);
  ASSERT_NE(nullptr, startupinfo.GetInfo()->hStdOutput);
  ASSERT_NE(INVALID_HANDLE_VALUE, startupinfo.GetInfo()->hStdOutput);
  ASSERT_NE(nullptr, startupinfo.GetInfo()->hStdError);
  ASSERT_NE(INVALID_HANDLE_VALUE, startupinfo.GetInfo()->hStdError);

  EXPECT_TRUE(TestPipe(startupinfo.GetInfo()->hStdInput,
                       parent_handles.hstdin_write.get()));
  EXPECT_TRUE(TestPipe(parent_handles.hstdout_read.get(),
                       startupinfo.GetInfo()->hStdOutput));
}

TEST_F(GcpProcHelperTest, InitializeStdHandles_SomeHandlesChildToParent) {
  ScopedStartupInfo startupinfo;
  StdParentHandles parent_handles;

  ASSERT_EQ(S_OK, InitializeStdHandles(CommDirection::kChildToParentOnly,
                                       (kStdInput | kStdOutput),
                                       /* create_named_pipe_for_stdin=*/false,
                                       &startupinfo, &parent_handles));

  // Check parent handles.
  ASSERT_FALSE(parent_handles.hstdin_write.is_valid());
  ASSERT_TRUE(parent_handles.hstdout_read.is_valid());
  ASSERT_FALSE(parent_handles.hstderr_read.is_valid());

  // Check child handles. stderr goes to default handle.
  ASSERT_NE(nullptr, startupinfo.GetInfo()->hStdInput);
  ASSERT_NE(INVALID_HANDLE_VALUE, startupinfo.GetInfo()->hStdInput);
  ASSERT_NE(nullptr, startupinfo.GetInfo()->hStdOutput);
  ASSERT_NE(INVALID_HANDLE_VALUE, startupinfo.GetInfo()->hStdOutput);
  ASSERT_EQ(::GetStdHandle(STD_ERROR_HANDLE), startupinfo.GetInfo()->hStdError);

  EXPECT_TRUE(TestPipe(parent_handles.hstdout_read.get(),
                       startupinfo.GetInfo()->hStdOutput));
}

TEST_F(GcpProcHelperTest, InitializeStdHandles_SomeHandlesParentToChild) {
  ScopedStartupInfo startupinfo;
  StdParentHandles parent_handles;

  ASSERT_EQ(S_OK, InitializeStdHandles(CommDirection::kParentToChildOnly,
                                       (kStdInput | kStdOutput),
                                       /* create_named_pipe_for_stdin=*/false,
                                       &startupinfo, &parent_handles));

  // Check parent handles.
  ASSERT_TRUE(parent_handles.hstdin_write.is_valid());
  ASSERT_FALSE(parent_handles.hstdout_read.is_valid());
  ASSERT_FALSE(parent_handles.hstderr_read.is_valid());

  // Check child handles. stderr goes to default handle.
  ASSERT_NE(nullptr, startupinfo.GetInfo()->hStdInput);
  ASSERT_NE(INVALID_HANDLE_VALUE, startupinfo.GetInfo()->hStdInput);
  ASSERT_NE(nullptr, startupinfo.GetInfo()->hStdOutput);
  ASSERT_NE(INVALID_HANDLE_VALUE, startupinfo.GetInfo()->hStdOutput);
  ASSERT_EQ(::GetStdHandle(STD_ERROR_HANDLE), startupinfo.GetInfo()->hStdError);

  EXPECT_TRUE(TestPipe(startupinfo.GetInfo()->hStdInput,
                       parent_handles.hstdin_write.get()));
}

TEST_F(GcpProcHelperTest, InitializeStdHandles_SomeHandlesBidirectional) {
  ScopedStartupInfo startupinfo;
  StdParentHandles parent_handles;

  ASSERT_EQ(S_OK, InitializeStdHandles(CommDirection::kBidirectional,
                                       (kStdInput | kStdOutput),
                                       /* create_named_pipe_for_stdin=*/false,
                                       &startupinfo, &parent_handles));

  // Check parent handles.
  ASSERT_TRUE(parent_handles.hstdin_write.is_valid());
  ASSERT_TRUE(parent_handles.hstdout_read.is_valid());
  ASSERT_FALSE(parent_handles.hstderr_read.is_valid());

  // Check child handles. stderr goes to default handle.
  ASSERT_NE(nullptr, startupinfo.GetInfo()->hStdInput);
  ASSERT_NE(INVALID_HANDLE_VALUE, startupinfo.GetInfo()->hStdInput);
  ASSERT_NE(nullptr, startupinfo.GetInfo()->hStdOutput);
  ASSERT_NE(INVALID_HANDLE_VALUE, startupinfo.GetInfo()->hStdOutput);
  ASSERT_EQ(::GetStdHandle(STD_ERROR_HANDLE), startupinfo.GetInfo()->hStdError);

  EXPECT_TRUE(TestPipe(startupinfo.GetInfo()->hStdInput,
                       parent_handles.hstdin_write.get()));
  EXPECT_TRUE(TestPipe(parent_handles.hstdout_read.get(),
                       startupinfo.GetInfo()->hStdOutput));
}

TEST_F(GcpProcHelperTest, InitializeStdHandles_NamedPipe) {
  ScopedStartupInfo startupinfo;
  StdParentHandles parent_handles;

  ASSERT_EQ(S_OK,
            InitializeStdHandles(CommDirection::kBidirectional, kAllStdHandles,
                                 /*create_named_pipe_for_stdin=*/true,
                                 &startupinfo, &parent_handles));

  // Check parent handles.
  ASSERT_TRUE(parent_handles.hstdin_write.is_valid());
  ASSERT_TRUE(parent_handles.hstdout_read.is_valid());
  ASSERT_TRUE(parent_handles.hstderr_read.is_valid());

  // Check child handles.
  ASSERT_NE(nullptr, startupinfo.GetInfo()->hStdInput);
  ASSERT_NE(INVALID_HANDLE_VALUE, startupinfo.GetInfo()->hStdInput);
  ASSERT_NE(nullptr, startupinfo.GetInfo()->hStdOutput);
  ASSERT_NE(INVALID_HANDLE_VALUE, startupinfo.GetInfo()->hStdOutput);
  ASSERT_NE(nullptr, startupinfo.GetInfo()->hStdError);
  ASSERT_NE(INVALID_HANDLE_VALUE, startupinfo.GetInfo()->hStdError);

  // The child's stdin should be a handle to a named pipe. The parent
  // should be able to write to it.
  EXPECT_TRUE(TestPipe(startupinfo.GetInfo()->hStdInput,
                       parent_handles.hstdin_write.get()));
  EXPECT_TRUE(TestPipe(parent_handles.hstdin_write.get(),
                       startupinfo.GetInfo()->hStdInput));

  // stdout and stderr are regular pipes.
  EXPECT_TRUE(TestPipe(parent_handles.hstdout_read.get(),
                       startupinfo.GetInfo()->hStdOutput));
}

TEST_F(GcpProcHelperTest, WaitForProcess) {
  ScopedStartupInfo startupinfo;
  StdParentHandles parent_handles;

  ASSERT_EQ(S_OK,
            InitializeStdHandles(CommDirection::kBidirectional, kAllStdHandles,
                                 /* create_named_pipe_for_stdin=*/false,
                                 &startupinfo, &parent_handles));
  base::LaunchOptions options;
  options.inherit_mode = base::LaunchOptions::Inherit::kAll;
  options.stdin_handle = startupinfo.GetInfo()->hStdInput;
  options.stdout_handle = startupinfo.GetInfo()->hStdOutput;
  options.stderr_handle = startupinfo.GetInfo()->hStdError;

  // Launch an app that copies stdin to stdout.  This is not a perfect copy
  // of linux cat since it appends \r\n to the output strings.  The test
  // needs to take that in account below.
  base::Process process(base::LaunchProcess(L"find.exe /v \"\"", options));
  ASSERT_TRUE(process.IsValid());

  // Write to stdin of the child process.
  const int kBufferSize = 16;
  std::array<char, kBufferSize> input_buffer = {};
  base::span(input_buffer).first(6u).copy_from(std::to_array("hello"));
  const DWORD kExpectedDataLength = strlen(input_buffer.data()) + 1;
  DWORD written;
  ASSERT_TRUE(::WriteFile(parent_handles.hstdin_write.get(),
                          input_buffer.data(), kExpectedDataLength, &written,
                          nullptr));
  ASSERT_EQ(kExpectedDataLength, written);
  ASSERT_TRUE(FlushFileBuffers(parent_handles.hstdin_write.get()));
  parent_handles.hstdin_write.Close();

  //  Close all child handles that the parent is still holding onto, to ensure
  // the child process quits.  Otherwise the pipe will remain open and the child
  // will continue to wait for input.
  startupinfo.Shutdown();

  DWORD exit_code;
  std::array<char, kBufferSize> output_buffer = {};
  EXPECT_EQ(S_OK, WaitForProcess(process.Handle(), parent_handles, &exit_code,
                                 output_buffer.data(), kBufferSize));
  EXPECT_EQ(0u, exit_code);
  StripCrLf(output_buffer);
  EXPECT_STREQ(input_buffer.data(), output_buffer.data());
}

// Whether the short path of this binary has spaces depends on the 8.3 setting,
// so the argument format is tested by GcpEntryPointArgumentTest instead.
TEST_F(GcpProcHelperTest, GetCommandLineForCrashpadHandler) {
  // Get the path and short path name of this binary.
  wchar_t path[MAX_PATH];
  wchar_t short_path[MAX_PATH];
  ASSERT_LT(0u, GetModuleFileName(nullptr, path, std::size(path)));
  ASSERT_LT(0u, GetShortPathName(path, short_path, std::size(short_path)));

  // This binary is not a dll, so S_FALSE is returned.
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  ASSERT_EQ(S_FALSE, GetCommandLineForCrashpadHandler(base::FilePath(path),
                                                      &command_line));

  EXPECT_EQ(FILE_PATH_LITERAL("rundll32.exe"),
            command_line.GetProgram().BaseName().value());
  ASSERT_EQ(1u, command_line.GetArgs().size());
  EXPECT_EQ(FormatRunDllArgumentForCrashpadHandler(short_path),
            command_line.GetArgs()[0]);
}

TEST_F(GcpProcHelperTest, GetCommandLineForPerformPostSigninActions) {
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);

  // This binary is not a dll, so S_FALSE is returned.
  ASSERT_EQ(S_FALSE,
            GetCommandLineForPerformPostSigninActions(nullptr, &command_line));

  // Get short path name of this binary.
  wchar_t path[MAX_PATH];
  wchar_t short_path[MAX_PATH];
  ASSERT_LT(0u, GetModuleFileName(nullptr, path, std::size(path)));
  ASSERT_LT(0u, GetShortPathName(path, short_path, std::size(short_path)));

  EXPECT_EQ(FILE_PATH_LITERAL("rundll32.exe"),
            command_line.GetProgram().BaseName().value());
  ASSERT_EQ(1u, command_line.GetArgs().size());
  EXPECT_EQ(FormatRunDllArgumentForPerformPostSigninActions(short_path),
            command_line.GetArgs()[0]);
}

TEST(GcpEntryPointArgumentTest, PathIsNotQuotedForCrashpadHandler) {
  constexpr wchar_t kDllPath[] = LR"(C:\PROGRA~1\Google\Gaia1_0.dll)";
  constexpr wchar_t kExpectedArg[] =
      LR"(C:\PROGRA~1\Google\Gaia1_0.dll,RunAsCrashpadHandler)";

  EXPECT_EQ(kExpectedArg, FormatRunDllArgumentForCrashpadHandler(kDllPath));
}

// The crashpad handler cannot start in this case.
TEST(GcpEntryPointArgumentTest, PathWithSpacesIsNotQuotedForCrashpadHandler) {
  constexpr wchar_t kDllPath[] = LR"(C:\Program Files\Google\Gaia1_0.dll)";
  constexpr wchar_t kExpectedArg[] =
      LR"(C:\Program Files\Google\Gaia1_0.dll,RunAsCrashpadHandler)";

  EXPECT_EQ(kExpectedArg, FormatRunDllArgumentForCrashpadHandler(kDllPath));
}

TEST(GcpEntryPointArgumentTest, PathIsQuotedForPerformPostSigninActions) {
  constexpr wchar_t kDllPath[] = LR"(C:\PROGRA~1\Google\Gaia1_0.dll)";
  constexpr wchar_t kExpectedArg[] =
      LR"("C:\PROGRA~1\Google\Gaia1_0.dll",PerformPostSigninActions)";

  EXPECT_EQ(kExpectedArg,
            FormatRunDllArgumentForPerformPostSigninActions(kDllPath));
}

TEST(GcpEntryPointArgumentTest,
     PathWithSpacesIsQuotedForPerformPostSigninActions) {
  constexpr wchar_t kDllPath[] = LR"(C:\Program Files\Google\Gaia1_0.dll)";
  constexpr wchar_t kExpectedArg[] =
      LR"("C:\Program Files\Google\Gaia1_0.dll",PerformPostSigninActions)";

  EXPECT_EQ(kExpectedArg,
            FormatRunDllArgumentForPerformPostSigninActions(kDllPath));
}

TEST(Enroll, EnrollToGoogleMdmIfNeeded_NotEnabled) {
  // Make sure MDM is not enforced.
  registry_util::RegistryOverrideManager registry_override;
  InitializeRegistryOverrideForTesting(&registry_override);

  // EnrollToGoogleMdmIfNeeded() should be a noop.
  ASSERT_EQ(S_OK, EnrollToGoogleMdmIfNeeded(base::DictValue()));
}

// Tests all possible data combinations sent to EnrollToGoogleMdmIfNeeded to
// ensure correct error reporting is performed.
// Parameters are:
// 1. Email.
// 2. Id token.
// 3. Access token.
// 4. User SID.
// 5. Username.
// 6. Domain.
// 7. Serial Number.
// 8. Machine Guid.
// 9. Is ADJoined User.
// 10 Device resource Id.
class GcpEnrollmentArgsTest
    : public ::testing::TestWithParam<std::tuple<const char*,
                                                 const char*,
                                                 const char*,
                                                 const char*,
                                                 const char*,
                                                 const char*,
                                                 const char*,
                                                 const char*,
                                                 const char*,
                                                 const char*>> {};

TEST_P(GcpEnrollmentArgsTest, EnrollToGoogleMdmIfNeeded_MissingArgs) {
  // Enforce successful MDM enrollment. We just want to verify that correct
  // verification of the dictionary is being performed in the function.
  registry_util::RegistryOverrideManager registry_override;
  InitializeRegistryOverrideForTesting(&registry_override);
  ASSERT_EQ(S_OK, SetGlobalFlagForTesting(kRegMdmUrl, L"https://mdm.com"));
  GoogleMdmEnrollmentStatusForTesting forced_enrollment_status(true);
  GoogleMdmEnrolledStatusForTesting forced_enrolled_status(false);

  const char* email = std::get<0>(GetParam());
  const char* id_token = std::get<1>(GetParam());
  const char* access_token = std::get<2>(GetParam());
  const char* sid = std::get<3>(GetParam());
  const char* username = std::get<4>(GetParam());
  const char* domain = std::get<5>(GetParam());
  const char* serial_number = std::get<6>(GetParam());
  const char* machine_guid = std::get<7>(GetParam());
  const char* is_user_ad_joined = std::get<8>(GetParam());
  const char* device_resource_id = std::get<9>(GetParam());
  FakeOSUserManager fake_os_user_manager;

  const auto has = [](const char* param) { return param && param[0]; };
  bool should_succeed = has(email) && has(id_token) && has(access_token) &&
                        has(sid) && has(username) && has(domain) &&
                        has(serial_number) && has(machine_guid) &&
                        has(is_user_ad_joined);

  base::DictValue properties;
  const auto set_property = [&](std::string_view key, const char* value) {
    if (value) {
      properties.Set(key, value);
    }
  };
  set_property(kKeyEmail, email);
  set_property(kKeyMdmIdToken, id_token);
  set_property(kKeyAccessToken, access_token);
  set_property(kKeySID, sid);
  set_property(kKeyUsername, username);
  set_property(kKeyDomain, domain);
  GoogleRegistrationDataForTesting g_registration_data(
      base::UTF8ToWide(serial_number));
  SetMachineGuidForTesting(base::UTF8ToWide(machine_guid));
  set_property(kKeyIsAdJoinedUser, is_user_ad_joined);
  EXPECT_TRUE(
      SUCCEEDED(SetUserProperty(base::UTF8ToWide(sid), kRegUserDeviceResourceId,
                                base::UTF8ToWide(device_resource_id))));

  // EnrollToGoogleMdmIfNeeded() should fail if any field is missing.
  EXPECT_EQ(should_succeed, EnrollToGoogleMdmIfNeeded(properties) == S_OK);
}

INSTANTIATE_TEST_SUITE_P(
    GcpRegistrationData,
    GcpEnrollmentArgsTest,
    ::testing::Combine(::testing::Values("foo@gmail.com", "", nullptr),
                       ::testing::Values("id_token", "", nullptr),
                       ::testing::Values("access_token", "", nullptr),
                       ::testing::Values("sid", ""),
                       ::testing::Values("username", "", nullptr),
                       ::testing::Values("domain", "", nullptr),
                       ::testing::Values("serial_number"),
                       ::testing::Values("machine_guid"),
                       ::testing::Values("true", "false"),
                       ::testing::Values("device_resource_id", "")));

INSTANTIATE_TEST_SUITE_P(
    GcpRegistrationHardwareIds,
    GcpEnrollmentArgsTest,
    ::testing::Combine(::testing::Values("foo@gmail.com"),
                       ::testing::Values("id_token"),
                       ::testing::Values("access_token"),
                       ::testing::Values("sid"),
                       ::testing::Values("username"),
                       ::testing::Values("domain"),
                       ::testing::Values("serial_number", ""),
                       ::testing::Values("machine_guid", ""),
                       ::testing::Values("true"),
                       ::testing::Values("device_resource_id", "")));

class GcpUtilsSecureCreateDirectoryTest : public ::testing::Test {
 protected:
  void SetUp() override {
    if (!::IsUserAnAdmin()) {
      GTEST_SKIP() << "Test requires administrative privileges.";
    }
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
  }

  void TearDown() override {
    if (temp_dir_.IsValid() && ::IsUserAnAdmin()) {
      if (auto token = base::win::AccessToken::FromCurrentProcess(); token) {
        std::vector<base::win::Sid> sids;
        sids.push_back(token->User().Clone());
        base::win::GrantAccessToPath(
            temp_dir_.GetPath(), sids, GENERIC_ALL | STANDARD_RIGHTS_ALL,
            CONTAINER_INHERIT_ACE | OBJECT_INHERIT_ACE);
      }
    }
  }

  base::ScopedTempDir temp_dir_;
};

TEST_F(GcpUtilsSecureCreateDirectoryTest, NewDirectory) {
  base::FilePath new_dir = temp_dir_.GetPath().Append(L"NewSecureDir");
  EXPECT_FALSE(base::DirectoryExists(new_dir));
  EXPECT_TRUE(SecureCreateDirectory(new_dir));
  EXPECT_TRUE(base::DirectoryExists(new_dir));
  EXPECT_THAT(base::GetFileDacl(new_dir),
              AllOf(StartsWith(L"D:P"), HasSubstr(L";;;BA)"),
                    HasSubstr(L";;;SY)"), Not(HasSubstr(L";;;AU)")),
                    Not(HasSubstr(L";;;AC)")), Not(HasSubstr(L";;;WD)"))));
  auto sd = base::win::SecurityDescriptor::FromFile(new_dir,
                                                    OWNER_SECURITY_INFORMATION);
  ASSERT_TRUE(sd.has_value());
  EXPECT_EQ(sd->owner(),
            base::win::Sid(base::win::WellKnownSid::kBuiltinAdministrators));
}

TEST_F(GcpUtilsSecureCreateDirectoryTest, GrantReadOnChildren) {
  base::FilePath new_dir = temp_dir_.GetPath().Append(L"ReadableChildrenDir");
  EXPECT_FALSE(base::DirectoryExists(new_dir));
  EXPECT_TRUE(SecureCreateDirectory(new_dir, /*grant_read_on_children=*/true));
  EXPECT_TRUE(base::DirectoryExists(new_dir));
  EXPECT_THAT(
      base::GetFileDacl(new_dir),
      AllOf(StartsWith(L"D:P"), HasSubstr(L";;;BA)"), HasSubstr(L";;;SY)"),
            HasSubstr(L"(A;OICIIO;RCGR;;;AU)"),
            HasSubstr(L"(A;OICIIO;RCGR;;;AC)"), Not(HasSubstr(L";;;WD)"))));
}

// An existing directory owned by a user is refused and left untouched, as its
// creator could still control it.
TEST_F(GcpUtilsSecureCreateDirectoryTest, RefusesDirectoryOwnedByUser) {
  const base::FilePath dir = temp_dir_.GetPath().Append(L"UserOwnedDir");
  ASSERT_TRUE(base::CreateDirectory(dir));
  const base::FilePath file = dir.Append(L"file");
  ASSERT_TRUE(base::WriteFile(file, "data"));
  auto token = base::win::AccessToken::FromCurrentProcess();
  ASSERT_TRUE(token);
  base::win::SecurityDescriptor user_sd;
  user_sd.set_owner(token->User());
  ASSERT_TRUE(user_sd.WriteToFile(dir, OWNER_SECURITY_INFORMATION));
  const std::wstring dacl = base::GetFileDacl(dir);

  EXPECT_FALSE(SecureCreateDirectory(dir));
  EXPECT_EQ(dacl, base::GetFileDacl(dir));
  EXPECT_TRUE(base::PathExists(file));
  auto sd =
      base::win::SecurityDescriptor::FromFile(dir, OWNER_SECURITY_INFORMATION);
  ASSERT_TRUE(sd.has_value());
  EXPECT_EQ(sd->owner(), token->User());
}

TEST_F(GcpUtilsSecureCreateDirectoryTest,
       IdempotentOnExistingSecuredDirectory) {
  base::FilePath target_dir = temp_dir_.GetPath().Append(L"SecuredDir");
  EXPECT_TRUE(SecureCreateDirectory(target_dir));
  EXPECT_THAT(base::GetFileDacl(target_dir),
              AllOf(StartsWith(L"D:P"), HasSubstr(L";;;BA)"),
                    HasSubstr(L";;;SY)"), Not(HasSubstr(L";;;WD)"))));

  // Apply SecureCreateDirectory a second time to an already secured directory.
  EXPECT_TRUE(SecureCreateDirectory(target_dir));
  EXPECT_THAT(base::GetFileDacl(target_dir),
              AllOf(StartsWith(L"D:P"), HasSubstr(L";;;BA)"),
                    HasSubstr(L";;;SY)"), Not(HasSubstr(L";;;WD)"))));
}

// A directory owned by Administrators is hardened in place and keeps its
// contents.
TEST_F(GcpUtilsSecureCreateDirectoryTest, KeepsDirectoryOwnedByAdmins) {
  const base::FilePath dir = temp_dir_.GetPath().Append(L"AdminDir");
  ASSERT_TRUE(base::CreateDirectory(dir));
  const base::FilePath kept = dir.Append(L"kept");
  ASSERT_TRUE(base::WriteFile(kept, "data"));
  base::win::SecurityDescriptor sd;
  sd.set_owner(base::win::Sid(base::win::WellKnownSid::kBuiltinAdministrators));
  sd.set_dacl_protected(true);
  ASSERT_TRUE(sd.SetDaclEntry(base::win::WellKnownSid::kBuiltinAdministrators,
                              base::win::SecurityAccessMode::kGrant,
                              GENERIC_ALL,
                              CONTAINER_INHERIT_ACE | OBJECT_INHERIT_ACE));
  ASSERT_TRUE(sd.SetDaclEntry(base::win::WellKnownSid::kBuiltinUsers,
                              base::win::SecurityAccessMode::kGrant,
                              GENERIC_READ | GENERIC_EXECUTE,
                              CONTAINER_INHERIT_ACE | OBJECT_INHERIT_ACE));
  ASSERT_TRUE(sd.WriteToFile(
      dir, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION));

  EXPECT_TRUE(SecureCreateDirectory(dir));
  EXPECT_TRUE(base::PathExists(kept));
  EXPECT_THAT(base::GetFileDacl(dir),
              AllOf(StartsWith(L"D:P"), HasSubstr(L";;;BA)"),
                    HasSubstr(L";;;SY)"), Not(HasSubstr(L";;;BU)"))));
}

TEST_F(GcpUtilsSecureCreateDirectoryTest,
       IdempotentOnSecuredDirectoryWithOpenReadHandleWithoutShareDelete) {
  base::FilePath dir = temp_dir_.GetPath().Append(L"OpenReaderDir");
  ASSERT_TRUE(SecureCreateDirectory(dir));
  base::FilePath keep_file = dir.Append(L"keep.txt");
  ASSERT_TRUE(SecureCreateFile(keep_file, "sample_data"));

  base::win::ScopedHandle read_handle(::CreateFileW(
      dir.value().c_str(), FILE_READ_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
      nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
  ASSERT_TRUE(read_handle.is_valid());

  EXPECT_TRUE(SecureCreateDirectory(dir));
  EXPECT_TRUE(base::PathExists(keep_file));
}

TEST_F(GcpUtilsSecureCreateDirectoryTest,
       PromotesInheritedStrictSubdirectoryUnderCompliantParent) {
  base::FilePath parent_dir = temp_dir_.GetPath().Append(L"CompliantParent");
  ASSERT_TRUE(SecureCreateDirectory(parent_dir));

  // Simulate a pre-existing subdirectory created without explicit
  // SECURITY_ATTRIBUTES beneath an already strictly compliant parent (so it
  // inherits strictly SYSTEM and Administrators full-control ACEs).
  base::FilePath child_dir = parent_dir.Append(L"Policies");
  ASSERT_TRUE(base::CreateDirectory(child_dir));
  base::FilePath child_file = child_dir.Append(L"PolicyFetchResponse");
  ASSERT_TRUE(base::WriteFile(child_file, "{}"));

  // Hold an open handle to a child file to verify promotion happens in place
  // without renaming or disrupting live readers.
  base::File open_child(child_file,
                        base::File::FLAG_OPEN | base::File::FLAG_READ);
  ASSERT_TRUE(open_child.IsValid());

  EXPECT_TRUE(SecureCreateDirectory(child_dir));
  EXPECT_TRUE(base::PathExists(child_file));
  EXPECT_THAT(base::GetFileDacl(child_dir),
              AllOf(StartsWith(L"D:P"), HasSubstr(L";;;BA)"),
                    HasSubstr(L";;;SY)"), Not(HasSubstr(L";;;WD)"))));
  auto sd = base::win::SecurityDescriptor::FromFile(child_dir,
                                                    OWNER_SECURITY_INFORMATION);
  ASSERT_TRUE(sd.has_value());
  EXPECT_EQ(sd->owner(),
            base::win::Sid(base::win::WellKnownSid::kBuiltinAdministrators));
}

TEST_F(GcpUtilsSecureCreateDirectoryTest, FailOnExistingFileConflict) {
  base::FilePath file_path = temp_dir_.GetPath().Append(L"ConflictingFile");
  ASSERT_TRUE(base::WriteFile(file_path, "dummy data"));
  EXPECT_TRUE(base::PathExists(file_path));
  EXPECT_FALSE(base::DirectoryExists(file_path));

  // Should fail because file_path exists as a file, not a directory.
  EXPECT_FALSE(SecureCreateDirectory(file_path));
}

TEST_F(GcpUtilsSecureCreateDirectoryTest, FailOnReparsePoint) {
  base::FilePath target_dir = temp_dir_.GetPath().Append(L"TargetDir");
  base::FilePath link_dir = temp_dir_.GetPath().Append(L"LinkDir");
  ASSERT_TRUE(base::CreateDirectory(target_dir));
  if (::CreateSymbolicLinkW(link_dir.value().c_str(),
                            target_dir.value().c_str(),
                            SYMBOLIC_LINK_FLAG_DIRECTORY)) {
    // If symlink/reparse point creation succeeded, SecureCreateDirectory must
    // reject it.
    EXPECT_FALSE(SecureCreateDirectory(link_dir));
  }
}

TEST_F(GcpUtilsSecureCreateDirectoryTest, SecureCreateFile) {
  base::FilePath file_path = temp_dir_.GetPath().Append(L"test_file.txt");
  EXPECT_TRUE(SecureCreateFile(file_path, "initial long content"));
  std::string content;
  EXPECT_TRUE(base::ReadFileToString(file_path, &content));
  EXPECT_EQ("initial long content", content);

  // Overwriting with shorter data must truncate the file.
  EXPECT_TRUE(SecureCreateFile(file_path, "short"));
  EXPECT_TRUE(base::ReadFileToString(file_path, &content));
  EXPECT_EQ("short", content);

  // Hardlink must be rejected without modifying the original file.
  base::FilePath hardlink_path = temp_dir_.GetPath().Append(L"hardlink.txt");
  ASSERT_TRUE(::CreateHardLinkW(hardlink_path.value().c_str(),
                                file_path.value().c_str(), nullptr));
  EXPECT_FALSE(SecureCreateFile(hardlink_path, "overwritten"));
  EXPECT_TRUE(base::ReadFileToString(file_path, &content));
  EXPECT_EQ("short", content);
}

class GcpRegUtilsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    InitializeRegistryOverrideForTesting(&registry_override_);
  }

  registry_util::RegistryOverrideManager registry_override_;
  FakeOSUserManager fake_os_user_manager_;
};

TEST_F(GcpRegUtilsTest, GetSidFromIdAndEmail) {
  const std::wstring gaia_id = L"gaia_id";
  const std::wstring email = L"user@gmail.com";
  const std::wstring username = L"username";
  const std::wstring password = L"password";
  base::win::ScopedBstr sid;

  ASSERT_EQ(S_OK, fake_os_user_manager_.CreateTestOSUser(
                      username, password, L"Full Name", L"Comment",
                      GaiaId(base::WideToUTF8(gaia_id)), email, sid.Receive()));

  wchar_t found_sid[256];
  ASSERT_EQ(S_OK, GetSidFromIdAndEmail(gaia_id, email, found_sid,
                                       std::size(found_sid)));
  EXPECT_EQ(std::wstring(sid.Get()), std::wstring(found_sid));

  // Different email should fail.
  ASSERT_EQ(HRESULT_FROM_WIN32(ERROR_NONE_MAPPED),
            GetSidFromIdAndEmail(gaia_id, L"other@gmail.com", found_sid,
                                 std::size(found_sid)));

  // Different id should fail.
  ASSERT_EQ(HRESULT_FROM_WIN32(ERROR_NONE_MAPPED),
            GetSidFromIdAndEmail(L"other_id", email, found_sid,
                                 std::size(found_sid)));
}

TEST_F(GcpRegUtilsTest, GetSidFromIdAndEmail_Duplicate) {
  const std::wstring gaia_id = L"gaia_id";
  const std::wstring email = L"user@gmail.com";
  base::win::ScopedBstr sid1;
  base::win::ScopedBstr sid2;

  ASSERT_EQ(S_OK,
            fake_os_user_manager_.CreateTestOSUser(
                L"user1", L"pass1", L"Full Name 1", L"Comment 1",
                GaiaId(base::WideToUTF8(gaia_id)), email, sid1.Receive()));

  ASSERT_EQ(S_OK,
            fake_os_user_manager_.CreateTestOSUser(
                L"user2", L"pass2", L"Full Name 2", L"Comment 2",
                GaiaId(base::WideToUTF8(gaia_id)), email, sid2.Receive()));

  wchar_t found_sid[256];
  ASSERT_EQ(
      HRESULT_FROM_WIN32(ERROR_USER_EXISTS),
      GetSidFromIdAndEmail(gaia_id, email, found_sid, std::size(found_sid)));
}

TEST_F(GcpRegUtilsTest, GetSidFromDomainAccountInfo) {
  const std::wstring domain = L"domain";
  const std::wstring username = L"username";
  const std::wstring password = L"password";
  base::win::ScopedBstr sid;

  ASSERT_EQ(S_OK, fake_os_user_manager_.CreateTestOSUser(
                      username, password, L"Full Name", L"Comment", GaiaId(),
                      L"", domain, sid.Receive()));

  // Manually set domain and username properties, as CreateTestOSUser doesn't.
  ASSERT_EQ(S_OK,
            SetUserProperty(sid.Get(), base::UTF8ToWide(kKeyDomain), domain));
  ASSERT_EQ(S_OK, SetUserProperty(sid.Get(), base::UTF8ToWide(kKeyUsername),
                                  username));

  wchar_t found_sid[256];
  ASSERT_EQ(S_OK, GetSidFromDomainAccountInfo(domain, username, found_sid,
                                              std::size(found_sid)));
  EXPECT_EQ(std::wstring(sid.Get()), std::wstring(found_sid));

  // Different domain should fail.
  ASSERT_EQ(E_FAIL,
            GetSidFromDomainAccountInfo(L"other_domain", username, found_sid,
                                        std::size(found_sid)));

  // Different username should fail.
  ASSERT_EQ(E_FAIL,
            GetSidFromDomainAccountInfo(domain, L"other_user", found_sid,
                                        std::size(found_sid)));
}

TEST_F(GcpRegUtilsTest, GetSidFromDomainAccountInfo_Duplicate) {
  const std::wstring domain = L"domain";
  const std::wstring username = L"username";
  base::win::ScopedBstr sid1;
  base::win::ScopedBstr sid2;

  ASSERT_EQ(S_OK, fake_os_user_manager_.CreateTestOSUser(
                      L"user1", L"pass1", L"Full Name 1", L"Comment 1",
                      GaiaId(), L"", domain, sid1.Receive()));

  ASSERT_EQ(S_OK, fake_os_user_manager_.CreateTestOSUser(
                      L"user2", L"pass2", L"Full Name 2", L"Comment 2",
                      GaiaId(), L"", domain, sid2.Receive()));

  // Manually set domain and username properties for both.
  ASSERT_EQ(S_OK,
            SetUserProperty(sid1.Get(), base::UTF8ToWide(kKeyDomain), domain));
  ASSERT_EQ(S_OK, SetUserProperty(sid1.Get(), base::UTF8ToWide(kKeyUsername),
                                  username));

  ASSERT_EQ(S_OK,
            SetUserProperty(sid2.Get(), base::UTF8ToWide(kKeyDomain), domain));
  ASSERT_EQ(S_OK, SetUserProperty(sid2.Get(), base::UTF8ToWide(kKeyUsername),
                                  username));

  wchar_t found_sid[256];
  ASSERT_EQ(HRESULT_FROM_WIN32(ERROR_USER_EXISTS),
            GetSidFromDomainAccountInfo(domain, username, found_sid,
                                        std::size(found_sid)));
}

}  // namespace credential_provider
