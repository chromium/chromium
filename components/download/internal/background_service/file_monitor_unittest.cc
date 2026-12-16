// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <array>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/test_simple_task_runner.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "components/download/internal/background_service/driver_entry.h"
#include "components/download/internal/background_service/entry.h"
#include "components/download/internal/background_service/file_monitor_impl.h"
#include "components/download/internal/background_service/stats.h"
#include "components/download/internal/background_service/test/entry_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include <winioctl.h>

#include <cstddef>
#include <cstdint>

#include "base/containers/span.h"
#include "base/win/scoped_handle.h"
#endif  // BUILDFLAG(IS_WIN)

using testing::_;

namespace download {

#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)
namespace {
#if BUILDFLAG(IS_POSIX)
bool CreateDirectoryLink(const base::FilePath& link,
                         const base::FilePath& target) {
  return base::CreateSymbolicLink(target, link);
}
#else
// Matches `base/test/file_path_reparse_point_win.cc` (`ntifs.h` unavailable);
// avoids holding an open handle so `base::DeleteFile()` can remove the
// junction.
struct TestReparseDataBuffer {
  ULONG ReparseTag;
  USHORT ReparseDataLength;
  USHORT Reserved;
  USHORT SubstituteNameOffset;
  USHORT SubstituteNameLength;
  USHORT PrintNameOffset;
  USHORT PrintNameLength;
  WCHAR PathBuffer[1];
};

bool CreateDirectoryLink(const base::FilePath& link,
                         const base::FilePath& target) {
  base::win::ScopedHandle dir;
  if (base::CreateDirectory(link)) {
    dir.Set(::CreateFile(link.value().c_str(), GENERIC_READ | GENERIC_WRITE,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS,
                         nullptr));
  }
  if (!dir.is_valid()) {
    return false;
  }
  // `PathBuffer` stores the NUL-terminated substitute name followed by an
  // empty NUL-terminated print name.
  constexpr size_t kMaxReparseBufferBytes = 2000;
  constexpr size_t kReparseHeaderBytes =
      offsetof(TestReparseDataBuffer, SubstituteNameOffset);
  constexpr size_t kPathBufferOffset =
      offsetof(TestReparseDataBuffer, PathBuffer);
  constexpr size_t kMountPointFieldsBytes =
      kPathBufferOffset - kReparseHeaderBytes;
  constexpr size_t kNullTerminatorsBytes = 2 * sizeof(WCHAR);

  std::wstring target_name = L"\\??\\" + target.value();
  auto target_bytes = base::as_byte_span(target_name);
  if (kPathBufferOffset + target_bytes.size() + kNullTerminatorsBytes >
      kMaxReparseBufferBytes) {
    return false;
  }

  alignas(TestReparseDataBuffer) uint8_t buf[kMaxReparseBufferBytes] = {};
  base::span(buf).subspan(kPathBufferOffset).copy_prefix_from(target_bytes);

  auto* data = reinterpret_cast<TestReparseDataBuffer*>(buf);
  const auto target_len = static_cast<USHORT>(target_bytes.size());
  data->ReparseTag = IO_REPARSE_TAG_MOUNT_POINT;
  data->ReparseDataLength = static_cast<USHORT>(
      kMountPointFieldsBytes + target_len + kNullTerminatorsBytes);
  data->SubstituteNameOffset = 0;
  data->SubstituteNameLength = target_len;
  data->PrintNameOffset = static_cast<USHORT>(target_len + sizeof(WCHAR));
  data->PrintNameLength = 0;

  DWORD bytes_returned = 0;
  return ::DeviceIoControl(
             dir.get(), FSCTL_SET_REPARSE_POINT, buf,
             static_cast<DWORD>(kReparseHeaderBytes + data->ReparseDataLength),
             nullptr, 0, &bytes_returned, nullptr) != 0;
}
#endif  // BUILDFLAG(IS_POSIX)
}  // namespace
#endif  // BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)

class FileMonitorTest : public testing::Test {
 public:
  FileMonitorTest()
      : task_runner_(new base::TestSimpleTaskRunner),
        current_default_handle_(task_runner_),
        completion_callback_called_(false) {}

  FileMonitorTest(const FileMonitorTest&) = delete;
  FileMonitorTest& operator=(const FileMonitorTest&) = delete;

  ~FileMonitorTest() override = default;

  void HardRecoveryResponse(bool result);
  void CompletionCallback() { completion_callback_called_ = true; }

  void SetUp() override {
    EXPECT_TRUE(scoped_temp_dir_.CreateUniqueTempDir());
    download_dir_ = scoped_temp_dir_.GetPath().AppendASCII("Files");
    ASSERT_TRUE(base::CreateDirectory(download_dir_));
    monitor_ = std::make_unique<FileMonitorImpl>(download_dir_, task_runner_);
  }

  void TearDown() override { ASSERT_TRUE(scoped_temp_dir_.Delete()); }

 protected:
  base::FilePath CreateTemporaryFile(std::string file_name);

  bool RunInitCallback(FileMonitor* monitor,
                       void (FileMonitor::*fn)(FileMonitor::InitCallback)) {
    std::optional<bool> ok;
    (monitor->*fn)(base::BindOnce(
        [](std::optional<bool>* out, bool v) { *out = v; }, &ok));
    task_runner_->RunUntilIdle();
    EXPECT_TRUE(ok.has_value());
    return ok.value_or(false);
  }

  void RunAllDeleteOperations(FileMonitor* monitor,
                              const base::FilePath& path) {
    Entry e = test::BuildEntry(DownloadClient::TEST, "id");
    e.target_file_path = path;
    monitor->DeleteUnknownFiles({}, {}, base::DoNothing());
    monitor->DeleteFiles({path}, stats::FileCleanupReason::ORPHANED);
    monitor->CleanupFilesForCompletedEntries({&e}, base::DoNothing());
    task_runner_->RunUntilIdle();
  }

  base::ScopedTempDir scoped_temp_dir_;
  scoped_refptr<base::TestSimpleTaskRunner> task_runner_;
  base::SingleThreadTaskRunner::CurrentDefaultHandle current_default_handle_;
  base::FilePath download_dir_;
  bool completion_callback_called_;
  std::unique_ptr<FileMonitor> monitor_;

  std::optional<bool> hard_recovery_result_;
};

base::FilePath FileMonitorTest::CreateTemporaryFile(std::string file_name) {
  base::FilePath file_path = download_dir_.AppendASCII(file_name);
  base::File file(file_path, base::File::FLAG_CREATE | base::File::FLAG_WRITE);
  EXPECT_TRUE(file.IsValid());
  file.Close();

  return file_path;
}

void FileMonitorTest::HardRecoveryResponse(bool result) {
  hard_recovery_result_ = result;
}

TEST_F(FileMonitorTest, TestDeleteUnknownFiles) {
  Entry entry1 = test::BuildEntry(
      DownloadClient::TEST, base::Uuid::GenerateRandomV4().AsLowercaseString());
  entry1.target_file_path = CreateTemporaryFile(entry1.guid);

  Entry entry2 = test::BuildEntry(
      DownloadClient::TEST, base::Uuid::GenerateRandomV4().AsLowercaseString());
  entry2.target_file_path = CreateTemporaryFile(entry2.guid);

  DriverEntry driver_entry1;
  driver_entry1.guid = entry1.guid;
  driver_entry1.current_file_path = entry1.target_file_path;

  DriverEntry driver_entry2;
  driver_entry2.guid = base::Uuid::GenerateRandomV4().AsLowercaseString();
  driver_entry2.current_file_path = CreateTemporaryFile(driver_entry2.guid);

  base::FilePath temp_file1 = CreateTemporaryFile("temp1");
  base::FilePath temp_file2 = CreateTemporaryFile("temp2");

  auto check_file_existence = [&](bool e1, bool e2, bool de1, bool de2, bool t1,
                                  bool t2) {
    EXPECT_EQ(e1, base::PathExists(entry1.target_file_path));
    EXPECT_EQ(e2, base::PathExists(entry2.target_file_path));
    EXPECT_EQ(de1, base::PathExists(driver_entry1.current_file_path));
    EXPECT_EQ(de2, base::PathExists(driver_entry2.current_file_path));
    EXPECT_EQ(t1, base::PathExists(temp_file1));
    EXPECT_EQ(t2, base::PathExists(temp_file2));
  };

  check_file_existence(true, true, true, true, true, true);

  std::vector<Entry*> entries = {&entry1, &entry2};
  std::vector<DriverEntry> driver_entries = {driver_entry1, driver_entry2};

  monitor_->DeleteUnknownFiles(entries, driver_entries, base::DoNothing());
  task_runner_->RunUntilIdle();
  check_file_existence(true, true, true, true, false, false);

  entries = {&entry2};
  driver_entries = {driver_entry1, driver_entry2};
  monitor_->DeleteUnknownFiles(entries, driver_entries, base::DoNothing());
  task_runner_->RunUntilIdle();
  check_file_existence(true, true, true, true, false, false);

  entries = {&entry2};
  driver_entries = {driver_entry2};
  monitor_->DeleteUnknownFiles(entries, driver_entries, base::DoNothing());
  task_runner_->RunUntilIdle();
  check_file_existence(false, true, false, true, false, false);

  entries.clear();
  driver_entries.clear();
  monitor_->DeleteUnknownFiles(entries, driver_entries, base::DoNothing());
  task_runner_->RunUntilIdle();
  check_file_existence(false, false, false, false, false, false);
}

TEST_F(FileMonitorTest, TestCleanupFilesForCompletedEntries) {
  Entry entry1 = test::BuildEntry(
      DownloadClient::TEST, base::Uuid::GenerateRandomV4().AsLowercaseString());
  EXPECT_TRUE(
      base::CreateTemporaryFileInDir(download_dir_, &entry1.target_file_path));

  Entry entry2 = test::BuildEntry(
      DownloadClient::TEST, base::Uuid::GenerateRandomV4().AsLowercaseString());
  EXPECT_TRUE(
      base::CreateTemporaryFileInDir(download_dir_, &entry2.target_file_path));

  std::vector<Entry*> entries = {&entry1, &entry2};
  monitor_->CleanupFilesForCompletedEntries(
      entries, base::BindOnce(&FileMonitorTest::CompletionCallback,
                              base::Unretained(this)));
  task_runner_->RunUntilIdle();

  EXPECT_FALSE(base::PathExists(entry1.target_file_path));
  EXPECT_FALSE(base::PathExists(entry2.target_file_path));
  EXPECT_TRUE(completion_callback_called_);
}

TEST_F(FileMonitorTest, TestHardRecovery) {
  base::FilePath temp_file1 = CreateTemporaryFile("temp1");
  base::FilePath temp_file2 = CreateTemporaryFile("temp2");

  auto callback = base::BindOnce(&FileMonitorTest::HardRecoveryResponse,
                                 base::Unretained(this));

  EXPECT_TRUE(base::PathExists(temp_file1));
  EXPECT_TRUE(base::PathExists(temp_file2));

  monitor_->HardRecover(std::move(callback));
  task_runner_->RunUntilIdle();

  EXPECT_TRUE(hard_recovery_result_.has_value());
  EXPECT_TRUE(hard_recovery_result_.value());
  EXPECT_FALSE(base::PathExists(temp_file1));
  EXPECT_FALSE(base::PathExists(temp_file2));
}

#if BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)
TEST_F(FileMonitorTest,
       InitializeReplacesDownloadDirLinkAndStripsTrailingSeparator) {
  base::ScopedTempDir ext_dir;
  ASSERT_TRUE(ext_dir.CreateUniqueTempDir());
  base::FilePath ext_files = ext_dir.GetPath().AppendASCII("Files");
  ASSERT_TRUE(base::CreateDirectory(ext_files));
  base::FilePath ext_file = ext_files.AppendASCII("external.txt");
  ASSERT_TRUE(base::WriteFile(ext_file, "preserved"));

  base::FilePath nested = download_dir_.AppendASCII("Files");
  ASSERT_TRUE(CreateDirectoryLink(nested, ext_files));
  FileMonitorImpl trailing(nested.AsEndingWithSeparator(), task_runner_);
  EXPECT_TRUE(RunInitCallback(&trailing, &FileMonitor::Initialize));
  EXPECT_FALSE(base::IsLink(nested));
  EXPECT_TRUE(base::DirectoryExists(nested));
  EXPECT_TRUE(base::PathExists(ext_file));
}

TEST_F(FileMonitorTest, InitializeAndDeleteUnknownFilesRemoveChildLinks) {
  base::ScopedTempDir ext_dir;
  ASSERT_TRUE(ext_dir.CreateUniqueTempDir());
  base::FilePath ext_files = ext_dir.GetPath().AppendASCII("Files");
  ASSERT_TRUE(base::CreateDirectory(ext_files));
  base::FilePath ext_file = ext_files.AppendASCII("external.txt");
  ASSERT_TRUE(base::WriteFile(ext_file, "preserved"));

  base::FilePath valid = CreateTemporaryFile("valid");
  base::FilePath child_link = download_dir_.AppendASCII("linked_dir");
  ASSERT_TRUE(CreateDirectoryLink(child_link, ext_files));
#if BUILDFLAG(IS_POSIX)
  base::FilePath file_link = download_dir_.AppendASCII("linked_file");
  ASSERT_TRUE(base::CreateSymbolicLink(ext_file, file_link));
#endif
  EXPECT_TRUE(RunInitCallback(monitor_.get(), &FileMonitor::Initialize));
  EXPECT_FALSE(base::IsLink(child_link));
#if BUILDFLAG(IS_POSIX)
  EXPECT_FALSE(base::IsLink(file_link));
#endif
  EXPECT_TRUE(base::PathExists(valid));

  base::FilePath post_link = download_dir_.AppendASCII("post_link");
  ASSERT_TRUE(CreateDirectoryLink(post_link, ext_files));
  monitor_->DeleteUnknownFiles({}, {}, base::DoNothing());
  task_runner_->RunUntilIdle();
  EXPECT_FALSE(base::IsLink(post_link));
  EXPECT_TRUE(base::PathExists(ext_file));
}

TEST_F(FileMonitorTest,
       ReplacedDownloadDirLinkSkippedByDeletesAndFixedByHardRecover) {
  base::ScopedTempDir ext_dir;
  ASSERT_TRUE(ext_dir.CreateUniqueTempDir());
  base::FilePath ext_files = ext_dir.GetPath().AppendASCII("Files");
  ASSERT_TRUE(base::CreateDirectory(ext_files));
  base::FilePath ext_file = ext_files.AppendASCII("external.txt");
  ASSERT_TRUE(base::WriteFile(ext_file, "preserved"));

  base::FilePath replaced = download_dir_.AppendASCII("Replaced");
  FileMonitorImpl replaced_monitor(replaced.AsEndingWithSeparator(),
                                   task_runner_);
  ASSERT_TRUE(CreateDirectoryLink(replaced, ext_files));
  RunAllDeleteOperations(&replaced_monitor,
                         replaced.AppendASCII("external.txt"));
  EXPECT_TRUE(base::IsLink(replaced));

  EXPECT_TRUE(RunInitCallback(&replaced_monitor, &FileMonitor::HardRecover));
  EXPECT_FALSE(base::IsLink(replaced));
  EXPECT_TRUE(base::PathExists(ext_file));
}

TEST_F(FileMonitorTest, LinkedParentDirectoryRejectsAllOperations) {
  base::ScopedTempDir ext_dir;
  ASSERT_TRUE(ext_dir.CreateUniqueTempDir());
  base::FilePath ext_files = ext_dir.GetPath().AppendASCII("Files");
  ASSERT_TRUE(base::CreateDirectory(ext_files));
  base::FilePath ext_file = ext_files.AppendASCII("external.txt");
  ASSERT_TRUE(base::WriteFile(ext_file, "preserved"));

  base::FilePath parent_link = download_dir_.AppendASCII("Download Service");
  ASSERT_TRUE(CreateDirectoryLink(parent_link, ext_dir.GetPath()));
  base::FilePath sub = parent_link.AppendASCII("Files");
  FileMonitorImpl parent_monitor(sub, task_runner_);
  EXPECT_FALSE(RunInitCallback(&parent_monitor, &FileMonitor::Initialize));
  RunAllDeleteOperations(&parent_monitor, sub.AppendASCII("external.txt"));
  EXPECT_FALSE(RunInitCallback(&parent_monitor, &FileMonitor::HardRecover));
  EXPECT_TRUE(base::IsLink(parent_link));
  EXPECT_TRUE(base::PathExists(ext_file));
}
#endif  // BUILDFLAG(IS_POSIX) || BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_POSIX)
TEST_F(FileMonitorTest, DeleteOperationsHandleSymlinksAndSpecialNames) {
  ASSERT_TRUE(RunInitCallback(monitor_.get(), &FileMonitor::Initialize));
  base::ScopedTempDir ext_dir;
  ASSERT_TRUE(ext_dir.CreateUniqueTempDir());
  base::FilePath ext_file = ext_dir.GetPath().AppendASCII("external.txt");
  ASSERT_TRUE(base::WriteFile(ext_file, "preserved"));
  const auto& dir = download_dir_;
  base::FilePath missing = ext_dir.GetPath().AppendASCII("missing");
  std::array<base::FilePath, 4> links = {
      dir.AppendASCII("file_link"), dir.AppendASCII("broken_link"),
      dir.AppendASCII("dir_link"), dir.AppendASCII("link?")};
  ASSERT_TRUE(base::CreateSymbolicLink(ext_file, links[0]));
  ASSERT_TRUE(base::CreateSymbolicLink(missing, links[1]));
  ASSERT_TRUE(base::CreateSymbolicLink(ext_dir.GetPath(), links[2]));
  ASSERT_TRUE(base::CreateSymbolicLink(ext_file, links[3]));
  constexpr std::array<const char*, 5> kSpecial = {
      "unknown*", "unknown?", "unknown:ads", "unknown.", "unknown "};
  for (const char* name : kSpecial) {
    ASSERT_TRUE(base::WriteFile(dir.AppendASCII(name), "s"));
  }
  monitor_->DeleteUnknownFiles({}, {}, base::DoNothing());
  task_runner_->RunUntilIdle();
  for (const auto& link : links) {
    EXPECT_FALSE(base::IsLink(link));
  }
  for (const char* name : kSpecial) {
    EXPECT_FALSE(base::PathExists(dir.AppendASCII(name)));
  }
  base::FilePath sym_parent = dir.AppendASCII("sym_parent");
  ASSERT_TRUE(base::CreateSymbolicLink(ext_file, links[0]));
  ASSERT_TRUE(base::CreateSymbolicLink(missing, links[1]));
  ASSERT_TRUE(base::CreateSymbolicLink(ext_dir.GetPath(), links[2]));
  ASSERT_TRUE(base::CreateSymbolicLink(ext_dir.GetPath(), sym_parent));
  monitor_->DeleteFiles(
      {links[0], links[1], links[2], sym_parent.AppendASCII("external.txt")},
      stats::FileCleanupReason::ORPHANED);
  task_runner_->RunUntilIdle();
  EXPECT_FALSE(base::IsLink(links[0]));
  EXPECT_FALSE(base::IsLink(links[1]));
  EXPECT_FALSE(base::IsLink(links[2]));
  EXPECT_TRUE(base::IsLink(sym_parent));
  EXPECT_TRUE(base::PathExists(ext_file));
  EXPECT_TRUE(base::DirectoryExists(ext_dir.GetPath()));
}
#endif  // BUILDFLAG(IS_POSIX)

#if BUILDFLAG(IS_WIN)
TEST_F(FileMonitorTest, DeleteFilesIgnoresWindowsUnsafeNames) {
  base::FilePath preserved = CreateTemporaryFile("foo");
  std::set<base::FilePath> paths;
  for (const char* n :
       {"..:ads", "foo:bar", "foo*", "foo?", "foo.", "foo ", "CON"}) {
    paths.insert(download_dir_.AppendASCII(n));
  }
  base::HistogramTester histograms;
  monitor_->DeleteFiles(paths, stats::FileCleanupReason::ORPHANED);
  task_runner_->RunUntilIdle();
  EXPECT_TRUE(base::PathExists(preserved));
  for (std::string s : {"Success", "Failure", "External"}) {
    histograms.ExpectUniqueSample("Download.Service.Files.CleanUp." + s, 0, 1);
    histograms.ExpectUniqueSample(
        "Download.Service.Files.CleanUp." + s + ".Orphaned", 0, 1);
  }
}
#endif  // BUILDFLAG(IS_WIN)

TEST_F(FileMonitorTest, InitializeCreatesMissingParents) {
  base::FilePath single_parent = scoped_temp_dir_.GetPath()
                                     .AppendASCII("SingleParent")
                                     .AppendASCII("Files");
  FileMonitorImpl single_monitor(single_parent, task_runner_);
  EXPECT_TRUE(RunInitCallback(&single_monitor, &FileMonitor::Initialize));
  EXPECT_TRUE(base::DirectoryExists(single_parent));

  base::FilePath multi_parent = scoped_temp_dir_.GetPath()
                                    .AppendASCII("MultiA")
                                    .AppendASCII("MultiB")
                                    .AppendASCII("Files");
  FileMonitorImpl multi_monitor(multi_parent, task_runner_);
  EXPECT_TRUE(RunInitCallback(&multi_monitor, &FileMonitor::Initialize));
  EXPECT_TRUE(base::DirectoryExists(multi_parent));
}

TEST_F(FileMonitorTest, InitializeRejectsInvalidAndSymlinkParents) {
  base::FilePath file_parent =
      scoped_temp_dir_.GetPath().AppendASCII("FileParent");
  ASSERT_TRUE(base::WriteFile(file_parent, "blocking"));
  FileMonitorImpl file_parent_monitor(file_parent.AppendASCII("Files"),
                                      task_runner_);
  base::HistogramTester histograms;
  EXPECT_FALSE(RunInitCallback(&file_parent_monitor, &FileMonitor::Initialize));
#if BUILDFLAG(IS_POSIX)
  histograms.ExpectUniqueSample("Download.Service.Files.DirCreationError",
                                -base::File::FILE_ERROR_NOT_A_DIRECTORY, 1);
#endif  // BUILDFLAG(IS_POSIX)

  for (const base::FilePath& invalid_dir :
       {base::FilePath(base::FilePath::kCurrentDirectory),
        base::FilePath(FILE_PATH_LITERAL("/"))}) {
    FileMonitorImpl invalid_monitor(invalid_dir, task_runner_);
    EXPECT_FALSE(RunInitCallback(&invalid_monitor, &FileMonitor::Initialize));
  }

#if BUILDFLAG(IS_POSIX)
  for (const base::FilePath& invalid_posix_dir :
       {base::FilePath(FILE_PATH_LITERAL("///")),
        base::FilePath(base::FilePath::kParentDirectory),
        download_dir_.Append(base::FilePath::kCurrentDirectory),
        download_dir_.Append(base::FilePath::kParentDirectory)}) {
    FileMonitorImpl invalid_monitor(invalid_posix_dir, task_runner_);
    EXPECT_FALSE(RunInitCallback(&invalid_monitor, &FileMonitor::Initialize));
  }

  base::FilePath missing_target =
      scoped_temp_dir_.GetPath().AppendASCII("missing_target");
  base::FilePath dangling_parent =
      scoped_temp_dir_.GetPath().AppendASCII("DanglingParent");
  ASSERT_TRUE(base::CreateSymbolicLink(missing_target, dangling_parent));
  FileMonitorImpl dangling_parent_monitor(dangling_parent.AppendASCII("Files"),
                                          task_runner_);
  EXPECT_FALSE(
      RunInitCallback(&dangling_parent_monitor, &FileMonitor::Initialize));
  EXPECT_TRUE(base::IsLink(dangling_parent));
#endif  // BUILDFLAG(IS_POSIX)
}

#if BUILDFLAG(IS_POSIX)
TEST_F(FileMonitorTest, InitializeRemovesBrokenChildSymlink) {
  base::FilePath missing_target =
      scoped_temp_dir_.GetPath().AppendASCII("missing_target");
  base::FilePath broken_child = download_dir_.AppendASCII("broken_child");
  ASSERT_TRUE(base::CreateSymbolicLink(missing_target, broken_child));
  ASSERT_TRUE(base::IsLink(broken_child));
  EXPECT_TRUE(RunInitCallback(monitor_.get(), &FileMonitor::Initialize));
  EXPECT_FALSE(base::IsLink(broken_child));
}
#endif  // BUILDFLAG(IS_POSIX)

TEST_F(FileMonitorTest, EmptyDownloadDirectorySafelyNoOps) {
  base::FilePath existing = CreateTemporaryFile("existing");
  FileMonitorImpl empty(base::FilePath(), task_runner_);
  EXPECT_FALSE(RunInitCallback(&empty, &FileMonitor::Initialize));
  RunAllDeleteOperations(&empty, existing);
  EXPECT_FALSE(RunInitCallback(&empty, &FileMonitor::HardRecover));
  EXPECT_TRUE(base::PathExists(existing));
}

TEST_F(FileMonitorTest, InitializeReplacesBlockingFileAtDownloadDir) {
  base::FilePath blocker = download_dir_.AppendASCII("Files");
  ASSERT_TRUE(base::WriteFile(blocker, "blocking"));
  FileMonitorImpl nested(blocker, task_runner_);
  EXPECT_TRUE(RunInitCallback(&nested, &FileMonitor::Initialize));
  EXPECT_TRUE(base::DirectoryExists(blocker));
}

TEST_F(FileMonitorTest, DeleteOperationsPreserveSubdirectories) {
  base::FilePath empty_sub = download_dir_.AppendASCII("empty_sub");
  base::FilePath pop_sub = download_dir_.AppendASCII("pop_sub");
  ASSERT_TRUE(base::CreateDirectory(empty_sub));
  ASSERT_TRUE(base::CreateDirectory(pop_sub));
  base::FilePath nested_file = pop_sub.AppendASCII("nested.txt");
  ASSERT_TRUE(base::WriteFile(nested_file, "nested"));
  base::FilePath unknown = CreateTemporaryFile("unknown");

  RunAllDeleteOperations(monitor_.get(), empty_sub);
  RunAllDeleteOperations(monitor_.get(), pop_sub);
  EXPECT_FALSE(base::PathExists(unknown));
  EXPECT_TRUE(base::DirectoryExists(empty_sub));
  EXPECT_TRUE(base::PathExists(nested_file));
}

TEST_F(FileMonitorTest, DeleteAndCleanupEnforceDirectChildContainment) {
  base::FilePath pop_sub = download_dir_.AppendASCII("pop_sub");
  ASSERT_TRUE(base::CreateDirectory(pop_sub));
  base::FilePath nested_file = pop_sub.AppendASCII("nested.txt");
  ASSERT_TRUE(base::WriteFile(nested_file, "nested"));

  base::FilePath ext_file =
      scoped_temp_dir_.GetPath().AppendASCII("external.txt");
  ASSERT_TRUE(base::WriteFile(ext_file, "preserved"));
  base::FilePath valid = CreateTemporaryFile("valid");
  base::FilePath entry = CreateTemporaryFile("entry");
  base::FilePath dot = CreateTemporaryFile("untouched_dot");
  base::FilePath parent_ref =
      download_dir_.Append(FILE_PATH_LITERAL("..")).AppendASCII("external.txt");
  ASSERT_TRUE(base::PathExists(parent_ref));

  monitor_->DeleteFiles(
      {valid, ext_file, parent_ref,
       download_dir_.Append(base::FilePath::kCurrentDirectory),
       download_dir_.Append(base::FilePath::kCurrentDirectory)
           .AppendASCII("untouched_dot"),
       nested_file},
      stats::FileCleanupReason::ORPHANED);
  Entry e = test::BuildEntry(DownloadClient::TEST, "id");
  for (const auto& p : {entry, ext_file, parent_ref}) {
    e.target_file_path = p;
    monitor_->CleanupFilesForCompletedEntries({&e}, base::DoNothing());
  }
  task_runner_->RunUntilIdle();

  EXPECT_FALSE(base::PathExists(valid));
  EXPECT_FALSE(base::PathExists(entry));
  EXPECT_TRUE(base::PathExists(ext_file));
  EXPECT_TRUE(base::PathExists(dot));
  EXPECT_TRUE(base::PathExists(nested_file));
}

TEST_F(FileMonitorTest, DeleteFilesRecordsCleanupHistograms) {
  base::FilePath valid1 = CreateTemporaryFile("valid1");
  base::FilePath valid2 = CreateTemporaryFile("valid2");
  base::FilePath missing = download_dir_.AppendASCII("missing");
  base::FilePath outside =
      scoped_temp_dir_.GetPath().AppendASCII("external.txt");
  ASSERT_TRUE(base::WriteFile(outside, "preserved"));

  base::HistogramTester histograms;
  monitor_->DeleteFiles({valid1, valid2, missing, outside},
                        stats::FileCleanupReason::ORPHANED);
  task_runner_->RunUntilIdle();

  EXPECT_FALSE(base::PathExists(valid1));
  EXPECT_FALSE(base::PathExists(valid2));
  EXPECT_TRUE(base::PathExists(outside));

  histograms.ExpectUniqueSample("Download.Service.Files.CleanUp.Success", 2, 1);
  histograms.ExpectUniqueSample(
      "Download.Service.Files.CleanUp.Success.Orphaned", 2, 1);
  histograms.ExpectUniqueSample("Download.Service.Files.CleanUp.External", 1,
                                1);
  histograms.ExpectUniqueSample(
      "Download.Service.Files.CleanUp.External.Orphaned", 1, 1);
  histograms.ExpectUniqueSample("Download.Service.Files.CleanUp.Failure", 0, 1);
  histograms.ExpectUniqueSample(
      "Download.Service.Files.CleanUp.Failure.Orphaned", 0, 1);
}

}  // namespace download
