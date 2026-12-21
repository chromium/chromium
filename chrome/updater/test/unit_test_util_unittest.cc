// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/updater/test/unit_test_util.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/base_paths.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/logging.h"
#include "base/path_service.h"
#include "base/process/launch.h"
#include "base/process/process.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/waitable_event.h"
#include "base/test/scoped_command_line.h"
#include "base/test/test_timeouts.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/updater/test/integration_tests_impl.h"
#include "chrome/updater/test/test_scope.h"
#include "chrome/updater/updater_scope.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "third_party/re2/src/re2/re2.h"

#if BUILDFLAG(IS_POSIX)
#include <errno.h>
#include <signal.h>
#include <unistd.h>

#include "base/files/scoped_file.h"
#include "base/posix/eintr_wrapper.h"
#include "base/test/multiprocess_test.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest-spi.h"
#include "testing/multiprocess_func_list.h"
#elif BUILDFLAG(IS_WIN)
#include <windows.h>

#include "base/strings/string_number_conversions_win.h"
#include "base/win/scoped_handle.h"
#include "chrome/updater/util/win_util.h"
#include "chrome/updater/win/test/test_executables.h"
#include "chrome/updater/win/test/test_strings.h"
#endif

namespace updater::test {
namespace {

std::string ToString(const std::string& s) {
  return s;
}

std::string ToString(const std::wstring& s) {
  return base::WideToUTF8(s);
}

}  // namespace

TEST(UnitTestUtil, ToString) {
  EXPECT_EQ(ToString("test"), ToString(L"test"));
}

TEST(UnitTestUtil, Processes) {
  auto print_processes_tester =
      [](const base::FilePath::StringType& process_name) {
        const std::string print_processes = PrintProcesses(process_name);
        const std::string regex_string = absl::StrFormat(
            R"(Found processes:\n)"
            R"(={72}\n(%s, pid=\d*, creation time=.*\n){2}={72}\n$)",
            ToString(process_name).c_str());
        bool is_match =
            re2::RE2::FullMatch(print_processes, re2::RE2(regex_string));
        if (!is_match) {
          ADD_FAILURE() << "regex:'" << regex_string << "'" << std::endl
                        << print_processes;
        }
        return is_match;
      };
#if BUILDFLAG(IS_WIN)
  // Ensure the test process is not running before the test.
  EXPECT_TRUE(KillProcesses(kTestProcessExecutableName, 0));
  EXPECT_TRUE(WaitForProcessesToExit(kTestProcessExecutableName,
                                     TestTimeouts::action_timeout()));
  EXPECT_FALSE(IsProcessRunning(kTestProcessExecutableName));

  // Start two long-lived processes and expect to find them running.
  std::vector<base::Process> long_running;
  long_running.push_back(
      LongRunningProcess(GetUpdaterScopeForTesting(), GetTestName(), nullptr));
  long_running.push_back(
      LongRunningProcess(GetUpdaterScopeForTesting(), GetTestName(), nullptr));
  for (const base::Process& p : long_running) {
    EXPECT_TRUE(p.IsValid());
  }
  EXPECT_TRUE(IsProcessRunning(kTestProcessExecutableName));

  EXPECT_TRUE(print_processes_tester(kTestProcessExecutableName));

  // Terminate the long-lived processes, expect to find them not running, then
  // inspect their exit code.
  static constexpr int kExitCode = 12345;
  EXPECT_FALSE(WaitForProcessesToExit(kTestProcessExecutableName,
                                      base::Milliseconds(1)));
  EXPECT_TRUE(KillProcesses(kTestProcessExecutableName, kExitCode));
  EXPECT_TRUE(WaitForProcessesToExit(kTestProcessExecutableName,
                                     TestTimeouts::action_timeout()));
  EXPECT_FALSE(IsProcessRunning(kTestProcessExecutableName));
  for (const base::Process& p : long_running) {
    int exit_code = 0;
    EXPECT_TRUE(
        p.WaitForExitWithTimeout(TestTimeouts::tiny_timeout(), &exit_code));
    EXPECT_EQ(exit_code, kExitCode);
  }
#else
  // Test the state of the process for the unit test process itself.
  base::FilePath::StringType unit_test = [] {
    base::FilePath unit_test_executable;
    base::PathService::Get(base::FILE_EXE, &unit_test_executable);
    return unit_test_executable.BaseName().value();
  }();
  EXPECT_TRUE(IsProcessRunning(unit_test));
  EXPECT_FALSE(WaitForProcessesToExit(unit_test, base::Milliseconds(1)));
  EXPECT_TRUE(print_processes_tester(unit_test));
#endif  // IS_WIN
}

TEST(UnitTestUtil, GetTestName) {
  EXPECT_EQ(GetTestName(), "UnitTestUtil.GetTestName");
}

// Enable the test to print the effective values for the test timeouts when
// debugging timeout issues.
TEST(UnitTestUtil, DISABLED_PrintTestTimeouts) {
  VLOG(0) << "action-timeout:"
          << TestTimeouts::action_timeout().InMilliseconds()
          << ", action-max-timeout:"
          << TestTimeouts::action_max_timeout().InMilliseconds()
          << ", test-launcher-timeout:"
          << TestTimeouts::test_launcher_timeout().InMilliseconds();
}

TEST(UnitTestUtil, DeleteFileAndEmptyParentDirectories) {
  EXPECT_FALSE(DeleteFileAndEmptyParentDirectories(std::nullopt));

  const base::FilePath path_not_found(FILE_PATH_LITERAL("path-not-found"));
  EXPECT_TRUE(DeleteFileAndEmptyParentDirectories(path_not_found));

  // Create something in temp so that `DeleteFileAndEmptyParentDirectories()`
  // does not delete the temp directory of this process because it is empty.
  base::ScopedTempDir a_temp_dir;
  ASSERT_TRUE(a_temp_dir.CreateUniqueTempDir());

  base::FilePath temp_path;
  ASSERT_TRUE(GetTempDir(&temp_path));

  // Create and delete the following path "some_dir/dir_in_dir/file_in_dir".
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath dir_in_dir;
  EXPECT_TRUE(base::CreateTemporaryDirInDir(
      temp_dir.GetPath(), FILE_PATH_LITERAL("UnitTestUtil"), &dir_in_dir));
  base::FilePath file_in_dir;
  EXPECT_TRUE(CreateTemporaryFileInDir(dir_in_dir, &file_in_dir));
  EXPECT_TRUE(DeleteFileAndEmptyParentDirectories(file_in_dir));
  EXPECT_FALSE(base::DirectoryExists(temp_dir.GetPath()));
  EXPECT_TRUE(base::DirectoryExists(temp_path));
}

#if BUILDFLAG(IS_WIN)
TEST(UnitTestUtil, FindProcesses) {
  base::CommandLine command_line = GetTestProcessCommandLine(
      GetUpdaterScopeForTesting(), test::GetTestName());

  // Create a unique name for a shared event to be waited for in the test
  // process and signaled in this test.
  EventHolder event_holder(CreateWaitableEventForTest());

  command_line.AppendSwitchNative(kTestEventToWaitOn, event_holder.name);

  const base::Process process = base::LaunchProcess(command_line, {});
  ASSERT_TRUE(process.IsValid());

  EXPECT_TRUE(test::WaitFor([&] { return process.IsRunning(); }));
  EXPECT_EQ(test::FindProcesses(kTestProcessExecutableName).size(), 1U);

  event_holder.event.Signal();

  EXPECT_TRUE(test::WaitFor([&] { return !process.IsRunning(); }));
  EXPECT_TRUE(test::FindProcesses(kTestProcessExecutableName).empty());
}

TEST(UnitTestUtil, TerminateTimedOutProcess) {
  base::Process process =
      LongRunningProcess(GetUpdaterScopeForTesting(), test::GetTestName(),
                         /*command_line=*/nullptr);
  ASSERT_TRUE(process.IsValid());

  EXPECT_TRUE(TerminateTimedOutProcess(UpdaterScope::kUser, process));
  int exit_code = 0;
  EXPECT_TRUE(process.WaitForExitWithTimeout(base::TimeDelta(), &exit_code));
  EXPECT_EQ(exit_code, -1);
}

namespace {

void ExpectPathNotFound(const base::FilePath& path) {
  const DWORD attrs = ::GetFileAttributes(path.value().c_str());
  const DWORD error = ::GetLastError();
  ASSERT_EQ(attrs, INVALID_FILE_ATTRIBUTES);
  EXPECT_EQ(error, DWORD{ERROR_FILE_NOT_FOUND});
}

// Uses `FileDispositionInfo` so the file stays delete-pending until `handle`
// closes, even on NTFS versions where `::DeleteFileW()` unlinks eagerly.
bool MarkDeletePending(HANDLE handle) {
  FILE_DISPOSITION_INFO disposition = {/*DeleteFile=*/TRUE};
  return ::SetFileInformationByHandle(handle, FileDispositionInfo, &disposition,
                                      sizeof(disposition)) != 0;
}

}  // namespace

TEST(UnitTestUtil, DeleteFileRetriesWhileLocked) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath file_path =
      temp_dir.GetPath().Append(FILE_PATH_LITERAL("locked.bin"));
  ASSERT_TRUE(base::WriteFile(file_path, "data"));

  base::win::ScopedHandle handle(::CreateFile(
      file_path.value().c_str(), GENERIC_READ,
      FILE_SHARE_READ | FILE_SHARE_WRITE, /*lpSecurityAttributes=*/nullptr,
      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, /*hTemplateFile=*/nullptr));
  ASSERT_TRUE(handle.is_valid());

  int attempts = 0;
  const std::optional<DWORD> error =
      RetryDeleteFile(file_path, [&](const base::FilePath& path) {
        ++attempts;
        const bool deleted = base::DeleteFile(path);
        const DWORD last_error = ::GetLastError();
        if (attempts == 1) {
          EXPECT_FALSE(deleted);
          EXPECT_EQ(last_error, DWORD{ERROR_SHARING_VIOLATION});
          handle.Close();
          ::SetLastError(last_error);
        }
        return deleted;
      });
  EXPECT_EQ(error, std::nullopt);
  EXPECT_EQ(attempts, 2);
  ExpectPathNotFound(file_path);
}

TEST(UnitTestUtil, DeleteFileRetriesWhileAlreadyDeletePending) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath file_path =
      temp_dir.GetPath().Append(FILE_PATH_LITERAL("already_pending.bin"));
  ASSERT_TRUE(base::WriteFile(file_path, "data"));

  base::win::ScopedHandle handle(
      ::CreateFile(file_path.value().c_str(), DELETE,
                   FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                   /*lpSecurityAttributes=*/nullptr, OPEN_EXISTING,
                   FILE_ATTRIBUTE_NORMAL, /*hTemplateFile=*/nullptr));
  ASSERT_TRUE(handle.is_valid());
  ASSERT_TRUE(MarkDeletePending(handle.get()));

  // Exercises `base::DeleteFile()` returning false on a delete-pending entry.
  int attempts = 0;
  const std::optional<DWORD> error =
      RetryDeleteFile(file_path, [&](const base::FilePath& path) {
        ++attempts;
        const bool deleted = base::DeleteFile(path);
        const DWORD last_error = ::GetLastError();
        if (attempts == 1) {
          EXPECT_FALSE(deleted);
          EXPECT_EQ(last_error, DWORD{ERROR_ACCESS_DENIED});
          handle.Close();
          ::SetLastError(last_error);
        }
        return deleted;
      });
  EXPECT_EQ(error, std::nullopt);
  EXPECT_EQ(attempts, 2);
  ExpectPathNotFound(file_path);
}

TEST(UnitTestUtil, DeleteFileRetriesWhileDeletePendingAfterDelete) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath file_path =
      temp_dir.GetPath().Append(FILE_PATH_LITERAL("pending_after_delete.bin"));
  ASSERT_TRUE(base::WriteFile(file_path, "data"));

  base::win::ScopedHandle handle(
      ::CreateFile(file_path.value().c_str(), DELETE,
                   FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                   /*lpSecurityAttributes=*/nullptr, OPEN_EXISTING,
                   FILE_ATTRIBUTE_NORMAL, /*hTemplateFile=*/nullptr));
  ASSERT_TRUE(handle.is_valid());

  // Exercises the post-delete attribute check when `delete_fn` returns true
  // while leaving the entry delete-pending.
  int attempts = 0;
  const std::optional<DWORD> error =
      RetryDeleteFile(file_path, [&](const base::FilePath& path) {
        ++attempts;
        if (attempts == 1) {
          EXPECT_TRUE(MarkDeletePending(handle.get()));
          return true;
        }
        handle.Close();
        return base::DeleteFile(path);
      });
  EXPECT_EQ(error, std::nullopt);
  EXPECT_EQ(attempts, 2);
  ExpectPathNotFound(file_path);
}

TEST(UnitTestUtil, DeleteFileRetriesWhileEntryStillPresentAfterDelete) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath file_path =
      temp_dir.GetPath().Append(FILE_PATH_LITERAL("still_present.bin"));
  ASSERT_TRUE(base::WriteFile(file_path, "data"));

  int attempts = 0;
  const std::optional<DWORD> error =
      RetryDeleteFile(file_path, [&](const base::FilePath& path) {
        ++attempts;
        if (attempts == 1) {
          return true;
        }
        return base::DeleteFile(path);
      });
  EXPECT_EQ(error, std::nullopt);
  EXPECT_EQ(attempts, 2);
  ExpectPathNotFound(file_path);
}

TEST(UnitTestUtil, DeleteFileSucceedsForExistingAbsentAndMissingParent) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath existing =
      temp_dir.GetPath().Append(FILE_PATH_LITERAL("existing.bin"));
  ASSERT_TRUE(base::WriteFile(existing, "data"));

  ASSERT_NO_FATAL_FAILURE(DeleteFile(UpdaterScope::kUser, existing));
  ExpectPathNotFound(existing);
  ASSERT_NO_FATAL_FAILURE(
      DeleteFile(UpdaterScope::kUser,
                 temp_dir.GetPath().Append(FILE_PATH_LITERAL("missing.bin"))));
  ASSERT_NO_FATAL_FAILURE(DeleteFile(
      UpdaterScope::kUser, temp_dir.GetPath()
                               .Append(FILE_PATH_LITERAL("missing_dir"))
                               .Append(FILE_PATH_LITERAL("missing.bin"))));
}

TEST(UnitTestUtil, DeleteFileFailsFastOnNonTransientError) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath file_path =
      temp_dir.GetPath().Append(FILE_PATH_LITERAL("bad.bin"));

  int attempts = 0;
  const std::optional<DWORD> error =
      RetryDeleteFile(file_path, [&](const base::FilePath&) {
        ++attempts;
        ::SetLastError(ERROR_BAD_PATHNAME);
        return false;
      });
  EXPECT_EQ(error, DWORD{ERROR_BAD_PATHNAME});
  EXPECT_EQ(attempts, 1);
}

TEST(UnitTestUtil, DeleteFileFailsOnTimeoutWithLastError) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath file_path =
      temp_dir.GetPath().Append(FILE_PATH_LITERAL("timeout.bin"));
  ASSERT_TRUE(base::WriteFile(file_path, "data"));

  base::win::ScopedHandle handle(::CreateFile(
      file_path.value().c_str(), GENERIC_READ,
      FILE_SHARE_READ | FILE_SHARE_WRITE, /*lpSecurityAttributes=*/nullptr,
      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, /*hTemplateFile=*/nullptr));
  ASSERT_TRUE(handle.is_valid());

  EXPECT_EQ(RetryDeleteFile(file_path, &base::DeleteFile,
                            TestTimeouts::tiny_timeout()),
            DWORD{ERROR_SHARING_VIOLATION});
}
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_POSIX)
namespace {

// Dedicated inherited pipe FDs avoid interference from test startup stdout/
// stderr logging.
constexpr int kBlockReadFd = STDERR_FILENO + 1;
constexpr int kReadyWriteFd = STDERR_FILENO + 2;

int WaitOnPipeAfterSignalingReady() {
  constexpr char kReady = 'r';
  if (HANDLE_EINTR(write(kReadyWriteFd, &kReady, 1)) != 1) {
    return 1;
  }
  char buf = 0;
  while (HANDLE_EINTR(read(kBlockReadFd, &buf, 1)) > 0) {
  }
  return 0;
}

void RunTerminateTimedOutChildTest(const char* child_main_name,
                                   base::TimeDelta sigterm_wait_timeout) {
  base::ScopedFD block_read;
  base::ScopedFD block_write;
  base::ScopedFD ready_read;
  base::ScopedFD ready_write;
  ASSERT_TRUE(base::CreatePipe(&block_read, &block_write));
  ASSERT_TRUE(base::CreatePipe(&ready_read, &ready_write));

  base::LaunchOptions options = base::LaunchOptionsForTest();
  options.fds_to_remap.emplace_back(block_read.get(), kBlockReadFd);
  options.fds_to_remap.emplace_back(ready_write.get(), kReadyWriteFd);
  base::Process child = base::SpawnMultiProcessTestChild(
      child_main_name, base::GetMultiProcessTestChildBaseCommandLine(),
      options);
  ASSERT_TRUE(child.IsValid());
  block_read.reset();
  ready_write.reset();

  char ready = 0;
  ASSERT_EQ(HANDLE_EINTR(read(ready_read.get(), &ready, 1)), 1);
  ASSERT_EQ(ready, 'r');

  ASSERT_TRUE(TerminateTimedOutProcess(UpdaterScope::kUser, child,
                                       sigterm_wait_timeout));
  // EOF on the child's write pipe confirms the child process has exited.
  char eof_check = 0;
  EXPECT_EQ(HANDLE_EINTR(read(ready_read.get(), &eof_check, 1)), 0);
}

}  // namespace

MULTIPROCESS_TEST_MAIN(TerminateTimedOutChild) {
  return WaitOnPipeAfterSignalingReady();
}

MULTIPROCESS_TEST_MAIN(TerminateTimedOutChildIgnoreSigTerm) {
  signal(SIGTERM, SIG_IGN);
  return WaitOnPipeAfterSignalingReady();
}

TEST(UnitTestUtil, TerminateTimedOutProcessSigTerm) {
  RunTerminateTimedOutChildTest("TerminateTimedOutChild", base::Seconds(2));
}

TEST(UnitTestUtil, TerminateTimedOutProcessSigKillEscalation) {
  RunTerminateTimedOutChildTest("TerminateTimedOutChildIgnoreSigTerm",
                                base::Milliseconds(100));
}
#endif  // BUILDFLAG(IS_POSIX)

TEST(UnitTestUtil, TerminateTimedOutProcessInvalid) {
  EXPECT_FALSE(TerminateTimedOutProcess(UpdaterScope::kUser, base::Process()));
}

TEST(UnitTestUtil, GetLogDestinationDirSwitch) {
  base::test::ScopedCommandLine scoped_command_line;
  const base::FilePath expected(FILE_PATH_LITERAL("/tmp/updater_test_logs"));
  scoped_command_line.GetProcessCommandLine()->AppendSwitchPath(
      kLogDestinationDirSwitch, expected);
  EXPECT_EQ(GetLogDestinationDir(), expected);
}

TEST(UnitTestUtil, GetFileLengthAndReadLogDelta) {
  EXPECT_EQ(GetFileLength(base::FilePath()), 0);
  EXPECT_EQ(ReadLogDelta(base::FilePath(), 0), "");

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath missing =
      temp_dir.GetPath().Append(FILE_PATH_LITERAL("missing.log"));
  EXPECT_EQ(GetFileLength(missing), 0);
  EXPECT_EQ(ReadLogDelta(missing, 0), "");

  // Keep an append handle open (matching `base::logging`) to verify live file
  // length and reads while the writer handle remains open.
  const base::FilePath log_path =
      temp_dir.GetPath().Append(FILE_PATH_LITERAL("updater_test_system.log"));
  base::File writer(log_path, base::File::FLAG_CREATE_ALWAYS |
                                  base::File::FLAG_APPEND |
                                  base::File::FLAG_WIN_SHARE_DELETE);
  ASSERT_TRUE(writer.IsValid());

  const std::string line1 = "first line\n";
  ASSERT_TRUE(writer.WriteAtCurrentPosAndCheck(base::as_byte_span(line1)));
  const int64_t offset_after_line1 = GetFileLength(log_path);
  EXPECT_EQ(offset_after_line1, static_cast<int64_t>(line1.size()));
  EXPECT_EQ(ReadLogDelta(log_path, offset_after_line1), "");

  const std::string appended = "line2\nline3\n";
  ASSERT_TRUE(writer.WriteAtCurrentPosAndCheck(base::as_byte_span(appended)));
  EXPECT_EQ(GetFileLength(log_path),
            static_cast<int64_t>(line1.size() + appended.size()));
  EXPECT_EQ(ReadLogDelta(log_path, offset_after_line1), appended);
  EXPECT_EQ(ReadLogDelta(log_path, offset_after_line1, /*max_bytes=*/0), "");

  // Truncation across multiple lines aligns to the next newline boundary.
  EXPECT_EQ(ReadLogDelta(log_path, 0, /*max_bytes=*/14),
            "... (truncated) ...\nline2\nline3\n");

  // Single line exceeding `max_bytes` with multi-byte UTF-8 characters (`€` is
  // 3 bytes: 0xE2 0x82 0xAC) and a trailing newline: slicing mid-codepoint
  // advances past leading continuation bytes and preserves valid UTF-8.
  const base::FilePath utf8_path =
      temp_dir.GetPath().Append(FILE_PATH_LITERAL("utf8.log"));
  const std::string utf8_line = "prefix \xE2\x82\xAC\xE2\x82\xAC\xE2\x82\xAC\n";
  ASSERT_TRUE(base::WriteFile(utf8_path, utf8_line));
  // Tail of 9 bytes starts at the second byte (0x82) of the first `€`, followed
  // by 0xAC, two full `€` codepoints (6 bytes), and `\n`.
  const std::string utf8_tail = ReadLogDelta(utf8_path, 0, /*max_bytes=*/9);
  EXPECT_TRUE(base::IsStringUTF8(utf8_tail));
  EXPECT_EQ(utf8_tail, "... (truncated) ...\n\xE2\x82\xAC\xE2\x82\xAC\n");

  // Single line exceeding `max_bytes` without any newline at all.
  const base::FilePath no_newline_path =
      temp_dir.GetPath().Append(FILE_PATH_LITERAL("no_newline.log"));
  ASSERT_TRUE(base::WriteFile(no_newline_path, "abcdefghij"));
  EXPECT_EQ(ReadLogDelta(no_newline_path, /*start_offset=*/-5, /*max_bytes=*/4),
            "... (truncated) ...\nghij");
}

#if BUILDFLAG(IS_POSIX)
TEST(UnitTestUtil, DeleteFileFailsWithErrorOnNonEmptyDirectory) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  ASSERT_TRUE(base::WriteFile(
      temp_dir.GetPath().Append(FILE_PATH_LITERAL("child.txt")), "data"));

  testing::TestPartResultArray failures;
  {
    testing::ScopedFakeTestPartResultReporter reporter(
        testing::ScopedFakeTestPartResultReporter::
            INTERCEPT_ONLY_CURRENT_THREAD,
        &failures);
    DeleteFile(UpdaterScope::kUser, temp_dir.GetPath());
  }
  ASSERT_EQ(failures.size(), 1);
  EXPECT_EQ(failures.GetTestPartResult(0).type(),
            testing::TestPartResult::kFatalFailure);
  EXPECT_THAT(
      failures.GetTestPartResult(0).message(),
      testing::AllOf(
          testing::HasSubstr("Can't delete"),
          testing::AnyOf(
              testing::HasSubstr(logging::SystemErrorCodeToString(ENOTEMPTY)),
              testing::HasSubstr(logging::SystemErrorCodeToString(EEXIST)))));
}
#endif  // BUILDFLAG(IS_POSIX)

}  // namespace updater::test
