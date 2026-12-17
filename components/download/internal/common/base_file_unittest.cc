// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/public/common/base_file.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/compiler_specific.h"
#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_file_util.h"
#include "build/build_config.h"
#include "components/download/public/common/download_features.h"
#include "components/download/public/common/download_interrupt_reasons.h"
#include "components/download/public/common/download_item.h"
#include "crypto/hash.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include "base/test/file_path_reparse_point_win.h"
#include "base/win/scoped_com_initializer.h"
#endif  // BUILDFLAG(IS_WIN)

namespace download {
namespace {

const std::string_view kTestData1 = "Let's write some data to the file!\n";
const std::string_view kTestData2 = "Writing more data.\n";
const std::string_view kTestData3 = "Final line.";
const std::string_view kTestData4 = "supercalifragilisticexpialidocious";
int64_t kTestDataBytesWasted = 0;

// SHA-256 hash of kTestData1 (excluding terminating NUL).
const auto kHashOfTestData1 = std::to_array<uint8_t>(
    {0x0b, 0x2d, 0x3f, 0x3f, 0x79, 0x43, 0xad, 0x64, 0xb8, 0x60, 0xdf,
     0x94, 0xd0, 0x5c, 0xb5, 0x6a, 0x8a, 0x97, 0xc6, 0xec, 0x57, 0x68,
     0xb5, 0xb7, 0x0b, 0x93, 0x0c, 0x5a, 0xa7, 0xfa, 0x9a, 0xde});

// SHA-256 hash of kTestData1 ++ kTestData2 ++ kTestData3 (excluding terminating
// NUL).
const auto kHashOfTestData1To3 = std::to_array<uint8_t>(
    {0xcb, 0xf6, 0x8b, 0xf1, 0x0f, 0x80, 0x03, 0xdb, 0x86, 0xb3, 0x13,
     0x43, 0xaf, 0xac, 0x8c, 0x71, 0x75, 0xbd, 0x03, 0xfb, 0x5f, 0xc9,
     0x05, 0x65, 0x0f, 0x8c, 0x80, 0xaf, 0x08, 0x74, 0x43, 0xa8});

// Make sure paths are normalized on Windows.
bool IsParentDirectory(const base::FilePath& dir, const base::FilePath& path) {
#if BUILDFLAG(IS_WIN)
  const base::FilePath long_dir = base::MakeLongFilePath(dir);
  const base::FilePath long_path = base::MakeLongFilePath(path);
  if (long_dir.empty() || long_path.empty()) {
    return dir.IsParent(path);
  }
  return long_dir.IsParent(long_path);
#else
  return dir.IsParent(path);
#endif  // BUILDFLAG(IS_WIN)
}

#if BUILDFLAG(IS_POSIX)
void VerifyFileContentAndPermissions(const base::FilePath& path,
                                     std::string_view expected_data,
                                     int expected_mode) {
  std::string actual_data;
  ASSERT_TRUE(base::ReadFileToString(path, &actual_data));
  EXPECT_EQ(expected_data, actual_data);

  int mode = 0;
  ASSERT_TRUE(base::GetPosixFilePermissions(path, &mode));
  EXPECT_EQ(expected_mode, mode);
}
#endif  // BUILDFLAG(IS_POSIX)

}  // namespace

class BaseFileTest : public testing::Test {
 public:
  BaseFileTest()
      : expect_file_survives_(false),
        expect_in_progress_(true),
        expected_error_(DOWNLOAD_INTERRUPT_REASON_NONE) {}

  void SetUp() override {
#if BUILDFLAG(IS_WIN)
    ASSERT_TRUE(com_initializer_.Succeeded());
#endif
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    base_file_ = std::make_unique<BaseFile>(DownloadItem::kInvalidId);
  }

  void TearDown() override {
    EXPECT_FALSE(base_file_->in_progress());
    if (!expected_error_) {
      EXPECT_EQ(static_cast<int64_t>(expected_data_.size()),
                base_file_->bytes_so_far());
    }

    base::FilePath full_path = base_file_->full_path();

    if (!expected_data_.empty() && !expected_error_) {
      // Make sure the data has been properly written to disk.
      std::string disk_data;
      EXPECT_TRUE(base::ReadFileToString(full_path, &disk_data));
      EXPECT_EQ(expected_data_, disk_data);
    }

    base_file_.reset();

    EXPECT_EQ(expect_file_survives_, base::PathExists(full_path));
  }

  bool InitializeFile() {
    DownloadInterruptReason result = base_file_->Initialize(
        base::FilePath(), temp_dir_.GetPath(), base::File(), 0, std::string(),
        std::nullopt, false, &kTestDataBytesWasted);
    EXPECT_EQ(expected_error_, result);
    return result == DOWNLOAD_INTERRUPT_REASON_NONE;
  }

  bool AppendDataToFile(std::string_view data) {
    EXPECT_EQ(expect_in_progress_, base_file_->in_progress());
    DownloadInterruptReason result =
        base_file_->AppendDataToFile(base::as_byte_span(data));
    if (result == DOWNLOAD_INTERRUPT_REASON_NONE)
      EXPECT_TRUE(expect_in_progress_) << " result = " << result;

    EXPECT_EQ(expected_error_, result);
    if (base_file_->in_progress()) {
      expected_data_ += data;
      if (expected_error_ == DOWNLOAD_INTERRUPT_REASON_NONE) {
        EXPECT_EQ(static_cast<int64_t>(expected_data_.size()),
                  base_file_->bytes_so_far());
      }
    }
    return result == DOWNLOAD_INTERRUPT_REASON_NONE;
  }

  void set_expected_data(std::string_view data) { expected_data_ = data; }

  void CloseBaseFile(BaseFile& file) { file.Close(); }

  // Helper functions.
  // Create a file.  Returns the complete file path.
  base::FilePath CreateTestFile() {
    base::FilePath file_name;
    BaseFile file(DownloadItem::kInvalidId);

    EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE,
              file.Initialize(base::FilePath(), temp_dir_.GetPath(),
                              base::File(), 0, std::string(), std::nullopt,
                              false, &kTestDataBytesWasted));
    file_name = file.full_path();
    EXPECT_NE(base::FilePath::StringType(), file_name.value());

    EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE,
              file.AppendDataToFile(base::as_byte_span(kTestData4)));

    // Keep the file from getting deleted when existing_file_name is deleted.
    file.Detach();

    return file_name;
  }

  // Create a file with the specified file name.
  void CreateFileWithName(const base::FilePath& file_name) {
    EXPECT_NE(base::FilePath::StringType(), file_name.value());
    BaseFile duplicate_file(download::DownloadItem::kInvalidId);
    DownloadInterruptReason reason = duplicate_file.Initialize(
        file_name, temp_dir_.GetPath(), base::File(), 0, std::string(),
        std::nullopt, false, &kTestDataBytesWasted);
#if BUILDFLAG(IS_WIN)
    EXPECT_EQ(reason, DOWNLOAD_INTERRUPT_REASON_FILE_FAILED);
#else
    EXPECT_EQ(reason, DOWNLOAD_INTERRUPT_REASON_NONE);
    // Write something into it.
    duplicate_file.AppendDataToFile(base::as_byte_span(kTestData4));
#endif  // BUILDFLAG(IS_WIN)

    // Detach the file so it isn't deleted on destruction of |duplicate_file|.
    duplicate_file.Detach();
  }

  int64_t CurrentSpeedAtTime(base::TimeTicks current_time) {
    EXPECT_TRUE(base_file_.get());
    return base_file_->CurrentSpeedAtTime(current_time);
  }

  base::TimeTicks StartTick() {
    EXPECT_TRUE(base_file_.get());
    return base_file_->start_tick_;
  }

  void set_expected_error(DownloadInterruptReason err) {
    expected_error_ = err;
  }

  void ExpectPermissionError(DownloadInterruptReason err) {
    EXPECT_TRUE(err == DOWNLOAD_INTERRUPT_REASON_FILE_TRANSIENT_ERROR ||
                err == DOWNLOAD_INTERRUPT_REASON_FILE_ACCESS_DENIED)
        << "Interrupt reason = " << err;
  }

  static void ExpectHashValue(
      base::span<const uint8_t, crypto::hash::kSha256Size> expected_hash,
      std::optional<crypto::hash::Hasher> hash_state) {
    std::array<uint8_t, crypto::hash::kSha256Size> result;
    hash_state->Finish(result);
    EXPECT_EQ(base::span(result), expected_hash);
  }

 private:
#if BUILDFLAG(IS_WIN)
  // This must occur early in the member list to ensure COM is initialized first
  // and uninitialized last.
  base::win::ScopedCOMInitializer com_initializer_;
#endif

 protected:
  // BaseClass instance we are testing.
  std::unique_ptr<BaseFile> base_file_;

  // Temporary directory for renamed downloads.
  base::ScopedTempDir temp_dir_;

  // Expect the file to survive deletion of the BaseFile instance.
  bool expect_file_survives_;

  // Expect the file to be in progress.
  bool expect_in_progress_;

 private:
  // Keep track of what data should be saved to the disk file.
  std::string expected_data_;
  DownloadInterruptReason expected_error_;
};

// Test the most basic scenario: just create the object and do a sanity check
// on all its accessors. This is actually a case that rarely happens
// in production, where we would at least Initialize it.
TEST_F(BaseFileTest, CreateDestroy) {
  EXPECT_EQ(base::FilePath().value(), base_file_->full_path().value());
}

// Cancel the download explicitly.
TEST_F(BaseFileTest, Cancel) {
  ASSERT_TRUE(InitializeFile());
  EXPECT_TRUE(base::PathExists(base_file_->full_path()));
  base_file_->Cancel();
  EXPECT_FALSE(base::PathExists(base_file_->full_path()));
  EXPECT_NE(base::FilePath().value(), base_file_->full_path().value());
}

// Write data to the file and detach it, so it doesn't get deleted
// automatically when base_file_ is destructed.
TEST_F(BaseFileTest, WriteAndDetach) {
  ASSERT_TRUE(InitializeFile());
  ASSERT_TRUE(AppendDataToFile(kTestData1));
  base_file_->Finish();
  base_file_->Detach();
  expect_file_survives_ = true;
}

// Write data to the file and detach it, and calculate its sha256 hash.
TEST_F(BaseFileTest, WriteWithHashAndDetach) {
  ASSERT_TRUE(InitializeFile());
  ASSERT_TRUE(AppendDataToFile(kTestData1));
  ExpectHashValue(kHashOfTestData1, base_file_->Finish());
  base_file_->Detach();
  expect_file_survives_ = true;
}

// Rename the file after writing to it, then detach.
TEST_F(BaseFileTest, WriteThenRenameAndDetach) {
  ASSERT_TRUE(InitializeFile());

  base::FilePath initial_path(base_file_->full_path());
  EXPECT_TRUE(base::PathExists(initial_path));
  base::FilePath new_path(temp_dir_.GetPath().AppendASCII("NewFile"));
  EXPECT_FALSE(base::PathExists(new_path));

  ASSERT_TRUE(AppendDataToFile(kTestData1));

  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE, base_file_->Rename(new_path));
  EXPECT_FALSE(base::PathExists(initial_path));
  EXPECT_TRUE(base::PathExists(new_path));

  ExpectHashValue(kHashOfTestData1, base_file_->Finish());
  base_file_->Detach();
  expect_file_survives_ = true;
}

// Write data to the file once.
TEST_F(BaseFileTest, SingleWrite) {
  ASSERT_TRUE(InitializeFile());
  ASSERT_TRUE(AppendDataToFile(kTestData1));
  ExpectHashValue(kHashOfTestData1, base_file_->Finish());
}

// Write data to the file multiple times.
TEST_F(BaseFileTest, MultipleWrites) {
  ASSERT_TRUE(InitializeFile());
  ASSERT_TRUE(AppendDataToFile(kTestData1));
  ASSERT_TRUE(AppendDataToFile(kTestData2));
  ASSERT_TRUE(AppendDataToFile(kTestData3));
  ExpectHashValue(kHashOfTestData1To3, base_file_->Finish());
}

// Write data to the file multiple times, interrupt it, and continue using
// another file.  Calculate the resulting combined sha256 hash.
TEST_F(BaseFileTest, MultipleWritesInterruptedWithHash) {
  ASSERT_TRUE(InitializeFile());
  // Write some data
  ASSERT_TRUE(AppendDataToFile(kTestData1));
  ASSERT_TRUE(AppendDataToFile(kTestData2));
  // Get the hash state and file name.
  std::optional<crypto::hash::Hasher> hash_state = base_file_->Finish();

  base::FilePath new_file_path(temp_dir_.GetPath().Append(
      base::FilePath(FILE_PATH_LITERAL("second_file"))));

  ASSERT_TRUE(base::CopyFile(base_file_->full_path(), new_file_path));

  // Create another file
  BaseFile second_file(download::DownloadItem::kInvalidId);
  ASSERT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE,
            second_file.Initialize(new_file_path, base::FilePath(),
                                   base::File(), base_file_->bytes_so_far(),
                                   std::string(), std::move(hash_state), false,
                                   &kTestDataBytesWasted));
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE,
            second_file.AppendDataToFile(base::as_byte_span(kTestData3)));
  ExpectHashValue(kHashOfTestData1To3, second_file.Finish());
}

// Rename the file after all writes to it.
TEST_F(BaseFileTest, WriteThenRename) {
  ASSERT_TRUE(InitializeFile());

  base::FilePath initial_path(base_file_->full_path());
  EXPECT_TRUE(base::PathExists(initial_path));
  base::FilePath new_path(temp_dir_.GetPath().AppendASCII("NewFile"));
  EXPECT_FALSE(base::PathExists(new_path));

  ASSERT_TRUE(AppendDataToFile(kTestData1));

  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE, base_file_->Rename(new_path));
  EXPECT_FALSE(base::PathExists(initial_path));
  EXPECT_TRUE(base::PathExists(new_path));

  ExpectHashValue(kHashOfTestData1, base_file_->Finish());
}

// Rename the file while the download is still in progress.
TEST_F(BaseFileTest, RenameWhileInProgress) {
  ASSERT_TRUE(InitializeFile());

  base::FilePath initial_path(base_file_->full_path());
  EXPECT_TRUE(base::PathExists(initial_path));
  base::FilePath new_path(temp_dir_.GetPath().AppendASCII("NewFile"));
  EXPECT_FALSE(base::PathExists(new_path));

  ASSERT_TRUE(AppendDataToFile(kTestData1));

  EXPECT_TRUE(base_file_->in_progress());
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE, base_file_->Rename(new_path));
  EXPECT_FALSE(base::PathExists(initial_path));
  EXPECT_TRUE(base::PathExists(new_path));

  ASSERT_TRUE(AppendDataToFile(kTestData2));
  ASSERT_TRUE(AppendDataToFile(kTestData3));

  ExpectHashValue(kHashOfTestData1To3, base_file_->Finish());
}

#if BUILDFLAG(IS_POSIX)
// Test that `BaseFile::Rename()` fails if the intermediate file path was
// replaced with a symbolic link before reopening, and does not modify the
// target's contents or permissions.
TEST_F(BaseFileTest, RenameFailsIfReplacedWithSymbolicLink) {
  ASSERT_TRUE(InitializeFile());
  base::FilePath initial_path(base_file_->full_path());
  EXPECT_TRUE(base::PathExists(initial_path));
  EXPECT_TRUE(base_file_->in_progress());

  base::FilePath existing_target =
      temp_dir_.GetPath().AppendASCII("existing_file");
  constexpr std::string_view kOriginalData = "original data\n";
  ASSERT_TRUE(base::WriteFile(existing_target, kOriginalData));
  ASSERT_TRUE(base::SetPosixFilePermissions(existing_target, 0600));

  // Replace initial file path with a symbolic link pointing to
  // `existing_target`.
  ASSERT_TRUE(base::DeleteFile(initial_path));
  ASSERT_TRUE(base::CreateSymbolicLink(existing_target, initial_path));

  base::FilePath new_path(
      temp_dir_.GetPath().AppendASCII("renamed_file.crdownload"));
  set_expected_error(DOWNLOAD_INTERRUPT_REASON_FILE_FAILED);
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_FILE_FAILED,
            base_file_->Rename(new_path));
  EXPECT_FALSE(base::PathExists(new_path));

  // Writing to the file should fail because it was not opened.
  expect_in_progress_ = false;
  EXPECT_FALSE(AppendDataToFile("sample data\n"));

  // The existing target file must remain unchanged in both content and mode.
  ASSERT_NO_FATAL_FAILURE(
      VerifyFileContentAndPermissions(existing_target, kOriginalData, 0600));
}

// Test that `BaseFile::Rename()` over an existing destination symbolic link
// replaces the symlink itself and leaves the symlink target untouched.
TEST_F(BaseFileTest, RenameToSymbolicLinkReplacesSymlinkNotTarget) {
  ASSERT_TRUE(InitializeFile());
  ASSERT_TRUE(AppendDataToFile(kTestData1));

  base::FilePath existing_target =
      temp_dir_.GetPath().AppendASCII("existing_target");
  constexpr std::string_view kOriginalData = "original data\n";
  ASSERT_TRUE(base::WriteFile(existing_target, kOriginalData));
  ASSERT_TRUE(base::SetPosixFilePermissions(existing_target, 0600));

  base::FilePath symlink_dest =
      temp_dir_.GetPath().AppendASCII("symlink_dest.crdownload");
  ASSERT_TRUE(base::CreateSymbolicLink(existing_target, symlink_dest));

  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE, base_file_->Rename(symlink_dest));
  EXPECT_FALSE(base::IsLink(symlink_dest));
  ASSERT_NO_FATAL_FAILURE(
      VerifyFileContentAndPermissions(existing_target, kOriginalData, 0600));
  ExpectHashValue(kHashOfTestData1, base_file_->Finish());
}
#endif  // BUILDFLAG(IS_POSIX)

#if BUILDFLAG(IS_FUCHSIA)
// TODO(crbug.com/40221266): Re-enable when RenameWithError works on Fuchsia.
#define MAYBE_RenameWithError DISABLED_RenameWithError
#else
#define MAYBE_RenameWithError RenameWithError
#endif
// Test that a failed rename reports the correct error.
TEST_F(BaseFileTest, MAYBE_RenameWithError) {
  ASSERT_TRUE(InitializeFile());

  // TestDir is a subdirectory in |temp_dir_| that we will make read-only so
  // that the rename will fail.
  base::FilePath test_dir(temp_dir_.GetPath().AppendASCII("TestDir"));
  ASSERT_TRUE(base::CreateDirectory(test_dir));

  base::FilePath new_path(test_dir.AppendASCII("TestFile"));
  EXPECT_FALSE(base::PathExists(new_path));

  {
    base::FilePermissionRestorer restore_permissions_for(test_dir);
    ASSERT_TRUE(base::MakeFileUnwritable(test_dir));
    ExpectPermissionError(base_file_->Rename(new_path));
  }

  base_file_->Finish();
}

#if BUILDFLAG(IS_FUCHSIA)
// TODO(crbug.com/40221266): Re-enable when RenameWithErrorInProgress works on
// Fuchsia.
#define MAYBE_RenameWithErrorInProgress DISABLED_RenameWithErrorInProgress
#else
#define MAYBE_RenameWithErrorInProgress RenameWithErrorInProgress
#endif
// Test that if a rename fails for an in-progress BaseFile, it remains writeable
// and renameable.
TEST_F(BaseFileTest, MAYBE_RenameWithErrorInProgress) {
  ASSERT_TRUE(InitializeFile());

  base::FilePath test_dir(temp_dir_.GetPath().AppendASCII("TestDir"));
  ASSERT_TRUE(base::CreateDirectory(test_dir));

  base::FilePath new_path(test_dir.AppendASCII("TestFile"));
  EXPECT_FALSE(base::PathExists(new_path));

  // Write some data to start with.
  ASSERT_TRUE(AppendDataToFile(kTestData1));
  ASSERT_TRUE(base_file_->in_progress());

  base::FilePath old_path = base_file_->full_path();

  {
    base::FilePermissionRestorer restore_permissions_for(test_dir);
    ASSERT_TRUE(base::MakeFileUnwritable(test_dir));
    ExpectPermissionError(base_file_->Rename(new_path));

    // The file should still be open and we should be able to continue writing
    // to it.
    ASSERT_TRUE(base_file_->in_progress());
    ASSERT_TRUE(AppendDataToFile(kTestData2));
    ASSERT_EQ(old_path.value(), base_file_->full_path().value());

    // Try to rename again, just for kicks. It should still fail.
    ExpectPermissionError(base_file_->Rename(new_path));
  }

  // Now that TestDir is writeable again, we should be able to successfully
  // rename the file.
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE, base_file_->Rename(new_path));
  ASSERT_EQ(new_path.value(), base_file_->full_path().value());
  ASSERT_TRUE(AppendDataToFile(kTestData3));

  ExpectHashValue(kHashOfTestData1To3, base_file_->Finish());
}

#if BUILDFLAG(IS_FUCHSIA)
// TODO(crbug.com/40221270): Re-enable when WriteWithError works on Fuchsia.
#define MAYBE_WriteWithError DISABLED_WriteWithError
#else
#define MAYBE_WriteWithError WriteWithError
#endif
// Test that a failed write reports an error.
TEST_F(BaseFileTest, MAYBE_WriteWithError) {
  base::FilePath path;
  ASSERT_TRUE(base::CreateTemporaryFile(&path));

  // Pass a file handle which was opened without the WRITE flag.
  // This should result in an error when writing.
  base::File file(path, base::File::FLAG_OPEN_ALWAYS | base::File::FLAG_READ);
  base_file_ = std::make_unique<BaseFile>(download::DownloadItem::kInvalidId);
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE,
            base_file_->Initialize(path, base::FilePath(), std::move(file), 0,
                                   std::string(), std::nullopt, false,
                                   &kTestDataBytesWasted));
#if BUILDFLAG(IS_WIN)
  set_expected_error(DOWNLOAD_INTERRUPT_REASON_FILE_ACCESS_DENIED);
#elif BUILDFLAG(IS_POSIX)
  set_expected_error(DOWNLOAD_INTERRUPT_REASON_FILE_FAILED);
#endif
  ASSERT_FALSE(AppendDataToFile(kTestData1));
  base_file_->Finish();
}

// Try to write to uninitialized file.
TEST_F(BaseFileTest, UninitializedFile) {
  expect_in_progress_ = false;
  set_expected_error(DOWNLOAD_INTERRUPT_REASON_FILE_FAILED);
  EXPECT_FALSE(AppendDataToFile(kTestData1));
}

// Create two |BaseFile|s with the same file, and attempt to write to both.
// Overwrite base_file_ with another file with the same name and
// non-zero contents, and make sure the last file to close 'wins'.
TEST_F(BaseFileTest, DuplicateBaseFile) {
  ASSERT_TRUE(InitializeFile());

  // Create another |BaseFile| referring to the file that |base_file_| owns.
  CreateFileWithName(base_file_->full_path());

  ASSERT_TRUE(AppendDataToFile(kTestData1));
  base_file_->Finish();
}

// Create a file and append to it.
TEST_F(BaseFileTest, AppendToBaseFile) {
  // Create a new file.
  base::FilePath existing_file_name = CreateTestFile();
  set_expected_data(kTestData4);

  // Use the file we've just created.
  base_file_ = std::make_unique<BaseFile>(download::DownloadItem::kInvalidId);
  ASSERT_EQ(
      DOWNLOAD_INTERRUPT_REASON_NONE,
      base_file_->Initialize(existing_file_name, base::FilePath(), base::File(),
                             kTestData4.size(), std::string(), std::nullopt,
                             false, &kTestDataBytesWasted));

  const base::FilePath file_name = base_file_->full_path();
  EXPECT_NE(base::FilePath::StringType(), file_name.value());

  // Write into the file.
  EXPECT_TRUE(AppendDataToFile(kTestData1));

  base_file_->Finish();
  base_file_->Detach();
  expect_file_survives_ = true;
}

#if BUILDFLAG(IS_FUCHSIA)
// TODO(crbug.com/40221265): Re-enable when ReadonlyBaseFile works on Fuchsia.
#define MAYBE_ReadonlyBaseFile DISABLED_ReadonlyBaseFile
#else
#define MAYBE_ReadonlyBaseFile ReadonlyBaseFile
#endif
// Create a read-only file and attempt to write to it.
TEST_F(BaseFileTest, MAYBE_ReadonlyBaseFile) {
  // Create a new file.
  base::FilePath readonly_file_name = CreateTestFile();

  // Restore permissions to the file when we are done with this test.
  base::FilePermissionRestorer restore_permissions(readonly_file_name);

  // Make it read-only.
  EXPECT_TRUE(base::MakeFileUnwritable(readonly_file_name));

  // Try to overwrite it.
  base_file_ = std::make_unique<BaseFile>(download::DownloadItem::kInvalidId);
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_FILE_ACCESS_DENIED,
            base_file_->Initialize(readonly_file_name, base::FilePath(),
                                   base::File(), 0, std::string(), std::nullopt,
                                   false, &kTestDataBytesWasted));

  expect_in_progress_ = false;

  const base::FilePath file_name = base_file_->full_path();
  EXPECT_NE(base::FilePath::StringType(), file_name.value());

  // Write into the file.
  set_expected_error(DOWNLOAD_INTERRUPT_REASON_FILE_FAILED);
  EXPECT_FALSE(AppendDataToFile(kTestData1));

  base_file_->Finish();
  base_file_->Detach();
  expect_file_survives_ = true;
}

// Open an existing file and continue writing to it. The hash of the partial
// file is known and matches the existing contents.
TEST_F(BaseFileTest, ExistingBaseFileKnownHash) {
  base::FilePath file_path = temp_dir_.GetPath().AppendASCII("existing");
  ASSERT_TRUE(base::WriteFile(file_path, kTestData1));

  std::string hash_so_far(std::begin(kHashOfTestData1),
                          std::end(kHashOfTestData1));
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE,
            base_file_->Initialize(file_path, base::FilePath(), base::File(),
                                   kTestData1.size(), hash_so_far, std::nullopt,
                                   false, &kTestDataBytesWasted));
  set_expected_data(kTestData1);
  ASSERT_TRUE(AppendDataToFile(kTestData2));
  ASSERT_TRUE(AppendDataToFile(kTestData3));
  ExpectHashValue(kHashOfTestData1To3, base_file_->Finish());
}

// Open an existing file and continue writing to it. The hash of the partial
// file is unknown.
TEST_F(BaseFileTest, ExistingBaseFileUnknownHash) {
  base::FilePath file_path = temp_dir_.GetPath().AppendASCII("existing");
  ASSERT_TRUE(base::WriteFile(file_path, kTestData1));

  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE,
            base_file_->Initialize(file_path, base::FilePath(), base::File(),
                                   kTestData1.size(), std::string(),
                                   std::nullopt, false, &kTestDataBytesWasted));
  set_expected_data(kTestData1);
  ASSERT_TRUE(AppendDataToFile(kTestData2));
  ASSERT_TRUE(AppendDataToFile(kTestData3));
  ExpectHashValue(kHashOfTestData1To3, base_file_->Finish());
}

// Open an existing file. The contentsof the file doesn't match the known hash.
TEST_F(BaseFileTest, ExistingBaseFileIncorrectHash) {
  base::FilePath file_path = temp_dir_.GetPath().AppendASCII("existing");
  ASSERT_TRUE(base::WriteFile(file_path, kTestData2));

  std::string hash_so_far(std::begin(kHashOfTestData1),
                          std::end(kHashOfTestData1));
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_FILE_HASH_MISMATCH,
            base_file_->Initialize(file_path, base::FilePath(), base::File(),
                                   kTestData2.size(), hash_so_far, std::nullopt,
                                   false, &kTestDataBytesWasted));
  set_expected_error(download::DOWNLOAD_INTERRUPT_REASON_FILE_HASH_MISMATCH);
}

// Open a large existing file with a known hash and continue writing to it.
TEST_F(BaseFileTest, ExistingBaseFileLargeSizeKnownHash) {
  base::FilePath file_path = temp_dir_.GetPath().AppendASCII("existing");
  std::string big_buffer(1024 * 200, 'a');
  ASSERT_TRUE(base::WriteFile(file_path, big_buffer));

  // Hash of partial file (1024*200 * 'a')
  const uint8_t kExpectedPartialHash[] = {
      0x4b, 0x4f, 0x0f, 0x46, 0xac, 0x02, 0xd1, 0x77, 0xde, 0xa0, 0xab,
      0x36, 0xa6, 0x6a, 0x65, 0x78, 0x40, 0xe2, 0xfb, 0x98, 0xb2, 0x0b,
      0xb2, 0x7a, 0x68, 0x8d, 0xb4, 0xd8, 0xea, 0x9c, 0xd2, 0x2c};

  // Hash of entire file (1024*400 * 'a')
  const uint8_t kExpectedFullHash[] = {
      0x0c, 0xe9, 0xf6, 0x78, 0x6b, 0x0f, 0x58, 0x49, 0x36, 0xe8, 0x83,
      0xc5, 0x09, 0x16, 0xbc, 0x5e, 0x2d, 0x07, 0x95, 0xb9, 0x42, 0x20,
      0x41, 0x7c, 0xb3, 0x38, 0xd3, 0xf4, 0xe0, 0x78, 0x89, 0x46};

  ASSERT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE,
            base_file_->Initialize(file_path, base::FilePath(), base::File(),
                                   big_buffer.size(),
                                   std::string(std::begin(kExpectedPartialHash),
                                               std::end(kExpectedPartialHash)),
                                   std::nullopt, false, &kTestDataBytesWasted));
  set_expected_data(big_buffer);  // Contents of the file on Open.
  ASSERT_TRUE(AppendDataToFile(big_buffer));
  ExpectHashValue(kExpectedFullHash, base_file_->Finish());
}

// Open a large existing file. The contents doesn't match the known hash.
TEST_F(BaseFileTest, ExistingBaseFileLargeSizeIncorrectHash) {
  base::FilePath file_path = temp_dir_.GetPath().AppendASCII("existing");
  std::string big_buffer(1024 * 200, 'a');
  ASSERT_TRUE(base::WriteFile(file_path, big_buffer));

  // Incorrect hash of partial file (1024*200 * 'a')
  const uint8_t kExpectedPartialHash[] = {
      0xc2, 0xa9, 0x08, 0xd9, 0x8f, 0x5d, 0xf9, 0x87, 0xad, 0xe4, 0x1b,
      0x5f, 0xce, 0x21, 0x30, 0x67, 0xef, 0x6c, 0xc2, 0x1e, 0xf2, 0x24,
      0x02, 0x12, 0xa4, 0x1e, 0x54, 0xb5, 0xe7, 0xc2, 0x8a, 0xe5};

  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_FILE_HASH_MISMATCH,
            base_file_->Initialize(file_path, base::FilePath(), base::File(),
                                   big_buffer.size(),
                                   std::string(std::begin(kExpectedPartialHash),
                                               std::end(kExpectedPartialHash)),
                                   std::nullopt, false, &kTestDataBytesWasted));
  set_expected_error(download::DOWNLOAD_INTERRUPT_REASON_FILE_HASH_MISMATCH);
}

// Open an existing file. The size of the file is too short.
TEST_F(BaseFileTest, ExistingBaseFileTooShort) {
  base::FilePath file_path = temp_dir_.GetPath().AppendASCII("existing");
  ASSERT_TRUE(base::WriteFile(file_path, kTestData1));

  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_FILE_TOO_SHORT,
            base_file_->Initialize(file_path, base::FilePath(), base::File(),
                                   kTestData1.size() + 1, std::string(),
                                   std::nullopt, false, &kTestDataBytesWasted));
  set_expected_error(download::DOWNLOAD_INTERRUPT_REASON_FILE_TOO_SHORT);
}

// Open an existing file. The size is larger than expected.
TEST_F(BaseFileTest, ExistingBaseFileKnownHashTooLong) {
  base::FilePath file_path = temp_dir_.GetPath().AppendASCII("existing");
  std::string contents;
  contents.append(kTestData1);
  contents.append("Something extra");
  ASSERT_TRUE(base::WriteFile(file_path, contents));

  std::string hash_so_far(std::begin(kHashOfTestData1),
                          std::end(kHashOfTestData1));
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE,
            base_file_->Initialize(file_path, base::FilePath(), base::File(),
                                   kTestData1.size(), hash_so_far, std::nullopt,
                                   false, &kTestDataBytesWasted));
  set_expected_data(kTestData1);  // Our starting position.
  ASSERT_TRUE(AppendDataToFile(kTestData2));
  ASSERT_TRUE(AppendDataToFile(kTestData3));
  ExpectHashValue(kHashOfTestData1To3, base_file_->Finish());
}

// Open an existing file. The size is large than expected and the hash is
// unknown.
TEST_F(BaseFileTest, ExistingBaseFileUnknownHashTooLong) {
  base::FilePath file_path = temp_dir_.GetPath().AppendASCII("existing");
  std::string contents;
  contents.append(kTestData1);
  contents.append("Something extra");
  ASSERT_TRUE(base::WriteFile(file_path, contents));

  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE,
            base_file_->Initialize(file_path, base::FilePath(), base::File(),
                                   kTestData1.size(), std::string(),
                                   std::nullopt, false, &kTestDataBytesWasted));
  set_expected_data(kTestData1);
  ASSERT_TRUE(AppendDataToFile(kTestData2));
  ASSERT_TRUE(AppendDataToFile(kTestData3));
  ExpectHashValue(kHashOfTestData1To3, base_file_->Finish());
}

// Similar to ExistingBaseFileKnownHashTooLong test, but with a file large
// enough to requre multiple Read()s to complete. This provides additional code
// coverage for the CalculatePartialHash() logic.
TEST_F(BaseFileTest, ExistingBaseFileUnknownHashTooLongForLargeFile) {
  base::FilePath file_path = temp_dir_.GetPath().AppendASCII("existing");
  const size_t kFileSize = 1024 * 1024;
  const size_t kIntermediateSize = kFileSize / 2 + 111;
  // |contents| is 100 bytes longer than kIntermediateSize. The latter is the
  // expected size.
  std::string contents(kIntermediateSize + 100, 'a');
  ASSERT_TRUE(base::WriteFile(file_path, contents));

  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE,
            base_file_->Initialize(file_path, base::FilePath(), base::File(),
                                   kIntermediateSize, std::string(),
                                   std::nullopt, false, &kTestDataBytesWasted));
  // The extra bytes should be stripped during Initialize().
  contents.resize(kIntermediateSize, 'a');
  set_expected_data(contents);
  std::string new_data(kFileSize - kIntermediateSize, 'a');
  ASSERT_TRUE(AppendDataToFile(new_data));
  const auto kExpectedHash = std::to_array<uint8_t>({
      0x9b, 0xc1, 0xb2, 0xa2, 0x88, 0xb2, 0x6a, 0xf7, 0x25, 0x7a, 0x36,
      0x27, 0x7a, 0xe3, 0x81, 0x6a, 0x7d, 0x4f, 0x16, 0xe8, 0x9c, 0x1e,
      0x7e, 0x77, 0xd0, 0xa5, 0xc4, 0x8b, 0xad, 0x62, 0xb3, 0x60,
  });
  ExpectHashValue(kExpectedHash, base_file_->Finish());
}

// Test that a temporary file is created in the default download directory.
TEST_F(BaseFileTest, CreatedInDefaultDirectory) {
  ASSERT_TRUE(base_file_->full_path().empty());
  ASSERT_TRUE(InitializeFile());
  EXPECT_FALSE(base_file_->full_path().empty());

  // On Windows, CreateTemporaryFileInDir() will cause a path with short names
  // to be expanded into a path with long names. Thus temp_dir.GetPath() might
  // not
  // be a string-wise match to base_file_->full_path().DirName() even though
  // they are in the same directory.
  base::FilePath temp_file;
  ASSERT_TRUE(base::CreateTemporaryFileInDir(temp_dir_.GetPath(), &temp_file));
  ASSERT_FALSE(temp_file.empty());
  EXPECT_STREQ(temp_file.DirName().value().c_str(),
               base_file_->full_path().DirName().value().c_str());
  base_file_->Finish();
}

// Test that a temporary file is created in the system temporary directory
// when no default directory is provided.
TEST_F(BaseFileTest, CreatedInSystemTempDirectory) {
  ASSERT_TRUE(base_file_->full_path().empty());
  DownloadInterruptReason result = base_file_->Initialize(
      base::FilePath(), base::FilePath(), base::File(), 0, std::string(),
      std::nullopt, false, &kTestDataBytesWasted);
  ASSERT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE, result);
  EXPECT_FALSE(base_file_->full_path().empty());
  EXPECT_TRUE(base_file_->in_progress());

  base::FilePath system_temp_dir;
  ASSERT_TRUE(base::GetTempDir(&system_temp_dir));
  EXPECT_TRUE(IsParentDirectory(system_temp_dir, base_file_->full_path()))
      << "system_temp_dir=" << system_temp_dir
      << " full_path=" << base_file_->full_path();
  base_file_->Finish();
}

// Test that a temporary file is created in the system temporary directory
// when the default directory is unwritable (fallback mechanism).
#if BUILDFLAG(IS_FUCHSIA)
// TODO(crbug.com/40221266): Re-enable when MakeFileUnwritable works on Fuchsia.
#define MAYBE_CreatedInSystemTempDirectoryFallback \
  DISABLED_CreatedInSystemTempDirectoryFallback
#else
#define MAYBE_CreatedInSystemTempDirectoryFallback \
  CreatedInSystemTempDirectoryFallback
#endif
TEST_F(BaseFileTest, MAYBE_CreatedInSystemTempDirectoryFallback) {
  base::FilePath unwritable_dir(
      temp_dir_.GetPath().AppendASCII("UnwritableDir"));
  ASSERT_TRUE(base::CreateDirectory(unwritable_dir));

  base::FilePermissionRestorer restore_permissions(unwritable_dir);
  ASSERT_TRUE(base::MakeFileUnwritable(unwritable_dir));

  ASSERT_TRUE(base_file_->full_path().empty());
  DownloadInterruptReason result = base_file_->Initialize(
      base::FilePath(), unwritable_dir, base::File(), 0, std::string(),
      std::nullopt, false, &kTestDataBytesWasted);
  ASSERT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE, result);
  EXPECT_FALSE(base_file_->full_path().empty());
  EXPECT_TRUE(base_file_->in_progress());

  EXPECT_FALSE(IsParentDirectory(unwritable_dir, base_file_->full_path()));
  base::FilePath system_temp_dir;
  ASSERT_TRUE(base::GetTempDir(&system_temp_dir));
  EXPECT_TRUE(IsParentDirectory(system_temp_dir, base_file_->full_path()))
      << "system_temp_dir=" << system_temp_dir
      << " full_path=" << base_file_->full_path();
  base_file_->Finish();
}

TEST_F(BaseFileTest, NoDoubleDeleteAfterCancel) {
  ASSERT_TRUE(InitializeFile());
  base::FilePath full_path = base_file_->full_path();
  ASSERT_FALSE(full_path.empty());
  ASSERT_TRUE(base::PathExists(full_path));

  base_file_->Cancel();
  ASSERT_FALSE(base::PathExists(full_path));

  const char kData[] = "hello";
  ASSERT_TRUE(base::WriteFile(full_path, kData));
  // The file that we created here should stick around when the BaseFile is
  // destroyed during TearDown.
  expect_file_survives_ = true;
}

// Test that writing data to a sparse file works.
TEST_F(BaseFileTest, WriteDataToSparseFile) {
  base::FilePath file_path = temp_dir_.GetPath().AppendASCII("existing");
  ASSERT_TRUE(base::WriteFile(file_path, kTestData1));

  base_file_->Initialize(file_path, base::FilePath(), base::File(),
                         kTestData1.size(), std::string(), std::nullopt, true,
                         &kTestDataBytesWasted);
  // This will create a hole in the file.
  base_file_->WriteDataToFile(kTestData1.size() + kTestData2.size(),
                              base::as_byte_span(kTestData3));
  // This should fill the hole.
  base_file_->WriteDataToFile(kTestData1.size(),
                              base::as_byte_span(kTestData2));
  set_expected_data(base::JoinString({kTestData1, kTestData2, kTestData3}, ""));
  ExpectHashValue(kHashOfTestData1To3, base_file_->Finish());
}

// Open an existing file as a sparse file. The size on disk is larger than the
// total number of bytes written by the time the download finishes. The
// trailing bytes should be discarded so that the renamed file matches the
// reported hash.
TEST_F(BaseFileTest, ExistingSparseFileTooLong) {
  base::FilePath file_path = temp_dir_.GetPath().AppendASCII("existing");
  std::string contents;
  contents.append(kTestData1);
  contents.resize(kTestData1.size() + kTestData2.size() + kTestData3.size() +
                      kTestData4.size(),
                  'x');
  ASSERT_TRUE(base::WriteFile(file_path, contents));

  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE,
            base_file_->Initialize(file_path, base::FilePath(), base::File(),
                                   kTestData1.size(), std::string(),
                                   std::nullopt, true, &kTestDataBytesWasted));
  base_file_->WriteDataToFile(kTestData1.size(),
                              base::as_byte_span(kTestData2));
  base_file_->WriteDataToFile(kTestData1.size() + kTestData2.size(),
                              base::as_byte_span(kTestData3));
  ExpectHashValue(kHashOfTestData1To3, base_file_->Finish());

  base::FilePath new_path(temp_dir_.GetPath().AppendASCII("NewFile"));
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE, base_file_->Rename(new_path));
  set_expected_data(base::JoinString({kTestData1, kTestData2, kTestData3}, ""));
  base_file_->Detach();
  expect_file_survives_ = true;
}

// Test that validating data in a file works.
TEST_F(BaseFileTest, ValidateDataInFile) {
  ASSERT_TRUE(InitializeFile());
  ASSERT_TRUE(AppendDataToFile(kTestData1));

  auto validate = [&](int64_t offset, std::string_view data) {
    return base_file_->ValidateDataInFile(offset, base::as_byte_span(data));
  };

  ASSERT_TRUE(validate(0, "Let's"));
  ASSERT_TRUE(validate(1, "et's "));
  ASSERT_TRUE(validate(0, kTestData1));
  ASSERT_TRUE(validate(kTestData1.size() - 1, "\n"));
  ASSERT_FALSE(validate(kTestData1.size(), "\n"));
  ASSERT_FALSE(validate(kTestData1.size() - 1, "y\n"));
  ASSERT_FALSE(validate(0, "et's "));
  ASSERT_FALSE(validate(0, "Let's write some data to the file1\n"));
  ASSERT_FALSE(validate(0, "Let's write some data to the file1!\n"));

  base_file_->Finish();
}

// Regression test for crbug.com/500510384. Truncating a file to 0 should reset
// the hash state.
TEST_F(BaseFileTest, TruncateToZeroResetsHash) {
  ASSERT_TRUE(InitializeFile());
  ASSERT_TRUE(AppendDataToFile(kTestData1));
  base::FilePath path = base_file_->full_path();

  // "Finish" to get the hash state.
  std::optional<crypto::hash::Hasher> hash_state = base_file_->Finish();
  base_file_->Detach();

  // Now "resume" the download from 0, but provide the stale hash state.
  // This simulates what happens in DownloadFileImpl::Initialize when
  // DownloadItemImpl::ResumeInterruptedDownload clamps the offset to 0
  // but passes along the moved hash_state_.
  base_file_ = std::make_unique<BaseFile>(DownloadItem::kInvalidId);
  set_expected_data("");
  DownloadInterruptReason result = base_file_->Initialize(
      path, base::FilePath(), base::File(), 0, std::string(),
      std::move(hash_state), false, &kTestDataBytesWasted);
  ASSERT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE, result);

  // Write some new data.
  ASSERT_TRUE(AppendDataToFile(kTestData2));

  // The final hash should be just SHA256(kTestData2).
  std::optional<crypto::hash::Hasher> final_hash_state = base_file_->Finish();

  std::array<uint8_t, crypto::hash::kSha256Size> actual_hash;
  final_hash_state->Finish(actual_hash);

  const auto expected_hash =
      crypto::hash::Sha256(base::as_byte_span(kTestData2));

  // Verification that the hash state was correctly reset.
  EXPECT_EQ(expected_hash, actual_hash);
}

TEST_F(BaseFileTest, GetEffectiveAuthorityURL) {
  const GURL kHttpSource("https://source.example.com/a");
  const GURL kHttpReferrer("https://referrer.example.com/b");
  const GURL kDataSource("data:text/plain,hi");
  const url::Origin kHttpInitiator =
      url::Origin::Create(GURL("https://initiator.example.com/"));
  const url::Origin kOpaqueInitiator;

  // An HTTP/S source URL is authoritative on its own.
  EXPECT_EQ(kHttpSource, BaseFile::GetEffectiveAuthorityURL(
                             kHttpSource, kHttpReferrer, kHttpInitiator));
  EXPECT_EQ(kHttpSource, BaseFile::GetEffectiveAuthorityURL(
                             kHttpSource, kHttpReferrer, std::nullopt));

  // file:, ftp: and blob: sources are also used directly.
  EXPECT_EQ(GURL("file:///tmp/a"),
            BaseFile::GetEffectiveAuthorityURL(GURL("file:///tmp/a"),
                                               kHttpReferrer, kHttpInitiator));
  EXPECT_EQ(GURL("ftp://host/a"),
            BaseFile::GetEffectiveAuthorityURL(GURL("ftp://host/a"),
                                               kHttpReferrer, kHttpInitiator));
  EXPECT_EQ(GURL("https://blob.example.com/"),
            BaseFile::GetEffectiveAuthorityURL(
                GURL("blob:https://blob.example.com/"
                     "550e8400-e29b-41d4-a716-446655440000"),
                kHttpReferrer, kHttpInitiator));

  // data: sources have no authority. The browser-validated request initiator
  // is preferred over the renderer-supplied referrer.
  EXPECT_EQ(GURL("https://initiator.example.com/"),
            BaseFile::GetEffectiveAuthorityURL(kDataSource, kHttpReferrer,
                                               kHttpInitiator));

  // If the initiator is opaque (or otherwise non-HTTP/S), the referrer from
  // the same context is not a more reliable signal, so the result is empty.
  EXPECT_EQ(GURL(), BaseFile::GetEffectiveAuthorityURL(
                        kDataSource, kHttpReferrer, kOpaqueInitiator));

  // When no initiator is available (e.g. browser-initiated downloads), fall
  // back to the referrer.
  EXPECT_EQ(kHttpReferrer, BaseFile::GetEffectiveAuthorityURL(
                               kDataSource, kHttpReferrer, std::nullopt));
  EXPECT_EQ(kHttpReferrer, BaseFile::GetEffectiveAuthorityURL(
                               GURL(), kHttpReferrer, std::nullopt));

  // Nothing usable.
  EXPECT_EQ(GURL(),
            BaseFile::GetEffectiveAuthorityURL(GURL(), GURL(), std::nullopt));
}

TEST_F(BaseFileTest, PreserveLastModifiedEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kPreserveDownloadLastModified);

  ASSERT_TRUE(InitializeFile());
  ASSERT_TRUE(AppendDataToFile(kTestData1));

  const std::string kLastModified = "Wed, 21 Oct 2015 07:28:00 GMT";
  base::Time expected_mtime;
  ASSERT_TRUE(base::Time::FromString(kLastModified.c_str(), &expected_mtime));

  base_file_->Finish(0, kLastModified);

  base::File::Info file_info;
  ASSERT_TRUE(base::GetFileInfo(base_file_->full_path(), &file_info));
  EXPECT_NEAR(expected_mtime.InSecondsFSinceUnixEpoch(),
              file_info.last_modified.InSecondsFSinceUnixEpoch(), 1.0);
}

TEST_F(BaseFileTest, PreserveLastModifiedDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kPreserveDownloadLastModified);

  ASSERT_TRUE(InitializeFile());
  ASSERT_TRUE(AppendDataToFile(kTestData1));

  const std::string kLastModified = "Wed, 21 Oct 2015 07:28:00 GMT";
  base::Time expected_mtime;
  ASSERT_TRUE(base::Time::FromString(kLastModified.c_str(), &expected_mtime));

  base_file_->Finish(0, kLastModified);

  base::File::Info file_info;
  ASSERT_TRUE(base::GetFileInfo(base_file_->full_path(), &file_info));
  EXPECT_NE(expected_mtime, file_info.last_modified);
}

TEST_F(BaseFileTest, PreserveLastModifiedInvalidString) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kPreserveDownloadLastModified);

  ASSERT_TRUE(InitializeFile());
  ASSERT_TRUE(AppendDataToFile(kTestData1));

  base_file_->Finish(0, "not-a-valid-timestamp");

  base::File::Info file_info;
  ASSERT_TRUE(base::GetFileInfo(base_file_->full_path(), &file_info));
  EXPECT_FALSE(file_info.last_modified.is_null());
}

#if BUILDFLAG(IS_POSIX)
TEST_F(BaseFileTest, InitializeRejectsSymlink) {
  base::FilePath target_path = temp_dir_.GetPath().AppendASCII("target.txt");
  constexpr std::string_view kOriginalData = "original secret content";
  ASSERT_TRUE(base::WriteFile(target_path, kOriginalData));
  ASSERT_TRUE(base::SetPosixFilePermissions(target_path, 0600));

  base::FilePath symlink_path =
      temp_dir_.GetPath().AppendASCII("link.crdownload");
  ASSERT_TRUE(base::CreateSymbolicLink(target_path, symlink_path));

  set_expected_error(DOWNLOAD_INTERRUPT_REASON_FILE_FAILED);
  EXPECT_EQ(
      DOWNLOAD_INTERRUPT_REASON_FILE_FAILED,
      base_file_->Initialize(symlink_path, temp_dir_.GetPath(), base::File(), 0,
                             std::string(), std::nullopt,
                             /*is_sparse_file=*/false, &kTestDataBytesWasted));
  EXPECT_FALSE(base_file_->in_progress());

  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(target_path, &contents));
  EXPECT_EQ(kOriginalData, contents);

  int mode = 0;
  ASSERT_TRUE(base::GetPosixFilePermissions(target_path, &mode));
  EXPECT_EQ(0600, mode);
}

TEST_F(BaseFileTest, InitializeRejectsSymlinkedParentDir) {
  base::FilePath victim_dir = temp_dir_.GetPath().AppendASCII("victim_dir");
  ASSERT_TRUE(base::CreateDirectory(victim_dir));
  base::FilePath victim_file = victim_dir.AppendASCII("id_rsa");
  constexpr std::string_view kSecret = "secret key material";
  ASSERT_TRUE(base::WriteFile(victim_file, kSecret));
  ASSERT_TRUE(base::SetPosixFilePermissions(victim_file, 0600));

  // Case 1: Symlinked `Files` storage directory.
  base::FilePath service_dir =
      temp_dir_.GetPath().AppendASCII("Download Service");
  ASSERT_TRUE(base::CreateDirectory(service_dir));
  base::FilePath files_link = service_dir.AppendASCII("Files");
  ASSERT_TRUE(base::CreateSymbolicLink(victim_dir, files_link));

  {
    BaseFile local_file(DownloadItem::kInvalidId);
    EXPECT_EQ(
        DOWNLOAD_INTERRUPT_REASON_FILE_ACCESS_DENIED,
        local_file.Initialize(files_link.AppendASCII("id_rsa"),
                              temp_dir_.GetPath(), base::File(),
                              /*bytes_so_far=*/1, std::string(), std::nullopt,
                              /*is_sparse_file=*/true, &kTestDataBytesWasted,
                              /*disallow_parent_symlinks=*/true));
    EXPECT_FALSE(local_file.in_progress());
  }

  // Case 2: Symlinked `Download Service` parent directory.
  base::FilePath victim_service =
      temp_dir_.GetPath().AppendASCII("victim_service");
  base::FilePath victim_service_files = victim_service.AppendASCII("Files");
  ASSERT_TRUE(base::CreateDirectory(victim_service_files));
  base::FilePath nested_victim = victim_service_files.AppendASCII("id_rsa");
  ASSERT_TRUE(base::WriteFile(nested_victim, kSecret));
  base::FilePath service_link =
      temp_dir_.GetPath().AppendASCII("Download Service Link");
  ASSERT_TRUE(base::CreateSymbolicLink(victim_service, service_link));

  {
    BaseFile local_file(DownloadItem::kInvalidId);
    EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_FILE_ACCESS_DENIED,
              local_file.Initialize(
                  service_link.AppendASCII("Files").AppendASCII("id_rsa"),
                  temp_dir_.GetPath(), base::File(), /*bytes_so_far=*/1,
                  std::string(), std::nullopt, /*is_sparse_file=*/true,
                  &kTestDataBytesWasted, /*disallow_parent_symlinks=*/true));
    EXPECT_FALSE(local_file.in_progress());
  }

  // Case 3: Symlinked `<profile>` (`Default`) grandparent directory.
  base::FilePath victim_profile =
      temp_dir_.GetPath().AppendASCII("victim_profile");
  base::FilePath victim_profile_files =
      victim_profile.AppendASCII("Download Service").AppendASCII("Files");
  ASSERT_TRUE(base::CreateDirectory(victim_profile_files));
  base::FilePath profile_victim = victim_profile_files.AppendASCII("id_rsa");
  ASSERT_TRUE(base::WriteFile(profile_victim, kSecret));
  base::FilePath profile_link = temp_dir_.GetPath().AppendASCII("Default");
  ASSERT_TRUE(base::CreateSymbolicLink(victim_profile, profile_link));

  {
    BaseFile local_file(DownloadItem::kInvalidId);
    EXPECT_EQ(
        DOWNLOAD_INTERRUPT_REASON_FILE_ACCESS_DENIED,
        local_file.Initialize(profile_link.AppendASCII("Download Service")
                                  .AppendASCII("Files")
                                  .AppendASCII("id_rsa"),
                              temp_dir_.GetPath(), base::File(),
                              /*bytes_so_far=*/1, std::string(), std::nullopt,
                              /*is_sparse_file=*/true, &kTestDataBytesWasted,
                              /*disallow_parent_symlinks=*/true));
    EXPECT_FALSE(local_file.in_progress());
  }

  // Case 4: Leaf symlink inside a real directory is also rejected.
  base::FilePath real_files = temp_dir_.GetPath().AppendASCII("real_leaf_dir");
  ASSERT_TRUE(base::CreateDirectory(real_files));
  base::FilePath leaf_link = real_files.AppendASCII("leaf_link");
  ASSERT_TRUE(base::CreateSymbolicLink(victim_file, leaf_link));
  {
    BaseFile local_file(DownloadItem::kInvalidId);
    EXPECT_EQ(
        DOWNLOAD_INTERRUPT_REASON_FILE_FAILED,
        local_file.Initialize(leaf_link, temp_dir_.GetPath(), base::File(),
                              /*bytes_so_far=*/1, std::string(), std::nullopt,
                              /*is_sparse_file=*/true, &kTestDataBytesWasted,
                              /*disallow_parent_symlinks=*/true));
    EXPECT_FALSE(local_file.in_progress());
  }

  // Case 5: Current-directory (`.`) segments cannot bypass parent pinning.
  for (const base::FilePath& dot_path :
       {files_link.AppendASCII(".").AppendASCII("id_rsa"),
        service_link.AppendASCII(".").AppendASCII("Files").AppendASCII(
            "id_rsa")}) {
    BaseFile local_file(DownloadItem::kInvalidId);
    EXPECT_EQ(
        DOWNLOAD_INTERRUPT_REASON_FILE_ACCESS_DENIED,
        local_file.Initialize(dot_path, temp_dir_.GetPath(), base::File(),
                              /*bytes_so_far=*/1, std::string(), std::nullopt,
                              /*is_sparse_file=*/true, &kTestDataBytesWasted,
                              /*disallow_parent_symlinks=*/true));
    EXPECT_FALSE(local_file.in_progress());
  }

  ASSERT_NO_FATAL_FAILURE(
      VerifyFileContentAndPermissions(victim_file, kSecret, 0600));
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(nested_victim, &contents));
  EXPECT_EQ(kSecret, contents);
  contents.clear();
  ASSERT_TRUE(base::ReadFileToString(profile_victim, &contents));
  EXPECT_EQ(kSecret, contents);
}

TEST_F(BaseFileTest, RenameRejectsSymlinkedSourceAndDestParentDir) {
  base::FilePath victim_dir = temp_dir_.GetPath().AppendASCII("victim_dir");
  ASSERT_TRUE(base::CreateDirectory(victim_dir));
  base::FilePath victim_file = victim_dir.AppendASCII("id_rsa");
  constexpr std::string_view kSecret = "secret key material";
  ASSERT_TRUE(base::WriteFile(victim_file, kSecret));
  ASSERT_TRUE(base::SetPosixFilePermissions(victim_file, 0600));

  base::FilePath real_files = temp_dir_.GetPath().AppendASCII("real_files");
  ASSERT_TRUE(base::CreateDirectory(real_files));
  base::FilePath download_path = real_files.AppendASCII("id_rsa");
  ASSERT_TRUE(base::WriteFile(download_path, "legit"));

  // Destination parent is a symlink: `Rename()` must reject without writing.
  base::FilePath dest_link = temp_dir_.GetPath().AppendASCII("dest_link");
  ASSERT_TRUE(base::CreateSymbolicLink(victim_dir, dest_link));
  {
    BaseFile local_file(DownloadItem::kInvalidId);
    EXPECT_EQ(
        DOWNLOAD_INTERRUPT_REASON_NONE,
        local_file.Initialize(download_path, temp_dir_.GetPath(), base::File(),
                              /*bytes_so_far=*/1, std::string(), std::nullopt,
                              /*is_sparse_file=*/true, &kTestDataBytesWasted,
                              /*disallow_parent_symlinks=*/true));
    ASSERT_TRUE(local_file.in_progress());

    EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_FILE_ACCESS_DENIED,
              local_file.Rename(dest_link.AppendASCII("id_rsa")));
    ASSERT_NO_FATAL_FAILURE(
        VerifyFileContentAndPermissions(victim_file, kSecret, 0600));

    // Swap `real_files` with a symlink to `victim_dir` before `Rename()`.
    ASSERT_TRUE(base::DeletePathRecursively(real_files));
    ASSERT_TRUE(base::CreateSymbolicLink(victim_dir, real_files));

    base::FilePath dest_path = temp_dir_.GetPath().AppendASCII("exfil.txt");
    EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_FILE_ACCESS_DENIED,
              local_file.Rename(dest_path));
    EXPECT_FALSE(base::PathExists(dest_path));
    local_file.Detach();
  }

  ASSERT_NO_FATAL_FAILURE(
      VerifyFileContentAndPermissions(victim_file, kSecret, 0600));
}

TEST_F(BaseFileTest, CancelDoesNotDeleteThroughSymlinkedParentDir) {
  base::FilePath victim_dir = temp_dir_.GetPath().AppendASCII("victim_dir");
  ASSERT_TRUE(base::CreateDirectory(victim_dir));
  base::FilePath victim_file = victim_dir.AppendASCII("id_rsa");
  constexpr std::string_view kSecret = "secret key material";
  ASSERT_TRUE(base::WriteFile(victim_file, kSecret));
  ASSERT_TRUE(base::SetPosixFilePermissions(victim_file, 0600));

  base::FilePath real_files = temp_dir_.GetPath().AppendASCII("real_files");
  ASSERT_TRUE(base::CreateDirectory(real_files));
  base::FilePath download_path = real_files.AppendASCII("id_rsa");
  ASSERT_TRUE(base::WriteFile(download_path, "legit"));
  {
    BaseFile local_file(DownloadItem::kInvalidId);
    EXPECT_EQ(
        DOWNLOAD_INTERRUPT_REASON_NONE,
        local_file.Initialize(download_path, temp_dir_.GetPath(), base::File(),
                              /*bytes_so_far=*/1, std::string(), std::nullopt,
                              /*is_sparse_file=*/true, &kTestDataBytesWasted,
                              /*disallow_parent_symlinks=*/true));
    ASSERT_TRUE(local_file.in_progress());

    // Swap `real_files` with a symlink to `victim_dir` before `Cancel()`.
    ASSERT_TRUE(base::DeletePathRecursively(real_files));
    ASSERT_TRUE(base::CreateSymbolicLink(victim_dir, real_files));
    local_file.Cancel();
  }

  // `Cancel()` must not unlink `victim_file` through the swapped symlink.
  ASSERT_NO_FATAL_FAILURE(
      VerifyFileContentAndPermissions(victim_file, kSecret, 0600));

  // Happy path: `Cancel()` still deletes a file inside a real directory when
  // `disallow_parent_symlinks` is true.
  base::FilePath legit_dir = temp_dir_.GetPath().AppendASCII("legit_dir");
  ASSERT_TRUE(base::CreateDirectory(legit_dir));
  base::FilePath legit_file = legit_dir.AppendASCII("legit.bin");
  ASSERT_TRUE(base::WriteFile(legit_file, "legit"));
  {
    BaseFile local_file(DownloadItem::kInvalidId);
    EXPECT_EQ(
        DOWNLOAD_INTERRUPT_REASON_NONE,
        local_file.Initialize(legit_file, temp_dir_.GetPath(), base::File(),
                              /*bytes_so_far=*/1, std::string(), std::nullopt,
                              /*is_sparse_file=*/true, &kTestDataBytesWasted,
                              /*disallow_parent_symlinks=*/true));
    ASSERT_TRUE(local_file.in_progress());
    local_file.Cancel();
  }
  EXPECT_FALSE(base::PathExists(legit_file));
}

TEST_F(BaseFileTest, InitializeEmptyPathSkipsSymlinkDefaultDir) {
  base::FilePath real_downloads =
      temp_dir_.GetPath().AppendASCII("real_downloads");
  ASSERT_TRUE(base::CreateDirectory(real_downloads));
  base::FilePath symlink_downloads =
      temp_dir_.GetPath().AppendASCII("symlink_downloads");
  ASSERT_TRUE(base::CreateSymbolicLink(real_downloads, symlink_downloads));

  base::FilePath target_dir = temp_dir_.GetPath().AppendASCII("target_files");
  ASSERT_TRUE(base::CreateDirectory(target_dir));
  base::FilePath final_path = target_dir.AppendASCII("downloaded.bin");

  BaseFile local_file(DownloadItem::kInvalidId);
  EXPECT_EQ(
      DOWNLOAD_INTERRUPT_REASON_NONE,
      local_file.Initialize(base::FilePath(), symlink_downloads, base::File(),
                            /*bytes_so_far=*/0, std::string(), std::nullopt,
                            /*is_sparse_file=*/false, &kTestDataBytesWasted,
                            /*disallow_parent_symlinks=*/true));
  ASSERT_TRUE(local_file.in_progress());
  EXPECT_NE(symlink_downloads, local_file.full_path().DirName());
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE,
            local_file.AppendDataToFile(base::as_byte_span(kTestData1)));
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE, local_file.Rename(final_path));
  local_file.Finish();
  local_file.Detach();

  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(final_path, &contents));
  EXPECT_EQ(kTestData1, contents);

  // Also skip `default_directory` when a managed ancestor (`Download Service`)
  // is a symlink.
  base::FilePath victim_service =
      temp_dir_.GetPath().AppendASCII("victim_default_service");
  base::FilePath victim_service_files = victim_service.AppendASCII("Files");
  ASSERT_TRUE(base::CreateDirectory(victim_service_files));
  base::FilePath symlink_service =
      temp_dir_.GetPath().AppendASCII("Download Service");
  ASSERT_TRUE(base::CreateSymbolicLink(victim_service, symlink_service));
  base::FilePath aliased_files_dir = symlink_service.AppendASCII("Files");
  base::FilePath second_final_path = target_dir.AppendASCII("downloaded2.bin");

  BaseFile ancestor_file(DownloadItem::kInvalidId);
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE,
            ancestor_file.Initialize(
                base::FilePath(), aliased_files_dir, base::File(),
                /*bytes_so_far=*/0, std::string(), std::nullopt,
                /*is_sparse_file=*/false, &kTestDataBytesWasted,
                /*disallow_parent_symlinks=*/true));
  ASSERT_TRUE(ancestor_file.in_progress());
  EXPECT_NE(aliased_files_dir, ancestor_file.full_path().DirName());
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE,
            ancestor_file.AppendDataToFile(base::as_byte_span(kTestData1)));
  EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE,
            ancestor_file.Rename(second_final_path));
  ancestor_file.Finish();
  ancestor_file.Detach();
  contents.clear();
  ASSERT_TRUE(base::ReadFileToString(second_final_path, &contents));
  EXPECT_EQ(kTestData1, contents);
}

TEST_F(BaseFileTest, AllowParentSymlinksWhenDefaultOrFeatureDisabled) {
  base::FilePath real_dir = temp_dir_.GetPath().AppendASCII("real_dir");
  ASSERT_TRUE(base::CreateDirectory(real_dir));
  base::FilePath symlink_dir = temp_dir_.GetPath().AppendASCII("symlink_dir");
  ASSERT_TRUE(base::CreateSymbolicLink(real_dir, symlink_dir));

  // Regular user download (`disallow_parent_symlinks = false`) succeeds through
  // a symlinked directory (e.g., symlinked `~/Downloads`).
  {
    BaseFile local_file(DownloadItem::kInvalidId);
    EXPECT_EQ(
        DOWNLOAD_INTERRUPT_REASON_NONE,
        local_file.Initialize(symlink_dir.AppendASCII("user.crdownload"),
                              temp_dir_.GetPath(), base::File(),
                              /*bytes_so_far=*/0, std::string(), std::nullopt,
                              /*is_sparse_file=*/false, &kTestDataBytesWasted,
                              /*disallow_parent_symlinks=*/false));
    EXPECT_TRUE(local_file.in_progress());
  }

  // With `kPreventDownloadSymlinkTraversal` disabled,
  // `disallow_parent_symlinks` falls back to legacy behavior.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kPreventDownloadSymlinkTraversal);
  {
    BaseFile local_file(DownloadItem::kInvalidId);
    EXPECT_EQ(
        DOWNLOAD_INTERRUPT_REASON_NONE,
        local_file.Initialize(symlink_dir.AppendASCII("fallback.crdownload"),
                              temp_dir_.GetPath(), base::File(),
                              /*bytes_so_far=*/0, std::string(), std::nullopt,
                              /*is_sparse_file=*/false, &kTestDataBytesWasted,
                              /*disallow_parent_symlinks=*/true));
    EXPECT_TRUE(local_file.in_progress());
  }
}
#endif  // BUILDFLAG(IS_POSIX)

#if BUILDFLAG(IS_WIN)
TEST_F(BaseFileTest, InitializeRejectsSymbolicLinkWin) {
  base::FilePath target_path = temp_dir_.GetPath().AppendASCII("target.txt");
  constexpr std::string_view kOriginalData = "original secret content";
  ASSERT_TRUE(base::WriteFile(target_path, kOriginalData));

  base::FilePath symlink_path =
      temp_dir_.GetPath().AppendASCII("link.crdownload");
  if (!::CreateSymbolicLinkW(symlink_path.value().c_str(),
                             target_path.value().c_str(),
                             SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
    const DWORD err = ::GetLastError();
    if (err == ERROR_PRIVILEGE_NOT_HELD) {
      GTEST_SKIP() << "CreateSymbolicLinkW requires elevated privileges or "
                      "Developer Mode.";
    }
    FAIL() << "CreateSymbolicLinkW failed with error " << err;
  }

  set_expected_error(DOWNLOAD_INTERRUPT_REASON_FILE_FAILED);
  EXPECT_EQ(
      DOWNLOAD_INTERRUPT_REASON_FILE_FAILED,
      base_file_->Initialize(symlink_path, temp_dir_.GetPath(), base::File(), 0,
                             std::string(), std::nullopt,
                             /*is_sparse_file=*/false, &kTestDataBytesWasted));
  EXPECT_FALSE(base_file_->in_progress());

  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(target_path, &contents));
  EXPECT_EQ(kOriginalData, contents);
}

TEST_F(BaseFileTest, InitializeRejectsParentReferenceWin) {
  base::FilePath subdir = temp_dir_.GetPath().AppendASCII("subdir");
  ASSERT_TRUE(base::CreateDirectory(subdir));
  base::FilePath existing_target =
      temp_dir_.GetPath().AppendASCII("escape.crdownload");
  constexpr std::string_view kOriginalData = "keep me";
  ASSERT_TRUE(base::WriteFile(existing_target, kOriginalData));

  base::FilePath traversal_path =
      subdir.AppendASCII("..").AppendASCII("escape.crdownload");
  set_expected_error(DOWNLOAD_INTERRUPT_REASON_FILE_ACCESS_DENIED);
  {
    BaseFile local_file(DownloadItem::kInvalidId);
    EXPECT_EQ(
        DOWNLOAD_INTERRUPT_REASON_FILE_ACCESS_DENIED,
        local_file.Initialize(traversal_path, temp_dir_.GetPath(), base::File(),
                              0, std::string(), std::nullopt,
                              /*is_sparse_file=*/false, &kTestDataBytesWasted));
    EXPECT_FALSE(local_file.in_progress());
  }

  // Destroying `local_file` must not delete the traversed target path.
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(existing_target, &contents));
  EXPECT_EQ(kOriginalData, contents);
}

TEST_F(BaseFileTest, InitializeSucceedsWithFeatureDisabledWin) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kPreventDownloadSymlinkTraversal);

  base::FilePath file_path =
      temp_dir_.GetPath().AppendASCII("regular.crdownload");
  EXPECT_EQ(
      DOWNLOAD_INTERRUPT_REASON_NONE,
      base_file_->Initialize(file_path, temp_dir_.GetPath(), base::File(), 0,
                             std::string(), std::nullopt,
                             /*is_sparse_file=*/false, &kTestDataBytesWasted));
  EXPECT_TRUE(base_file_->in_progress());
  EXPECT_TRUE(AppendDataToFile(kTestData1));
  ExpectHashValue(kHashOfTestData1, base_file_->Finish());
}

TEST_F(BaseFileTest, InitializeRenameAndCancelRejectJunctionParentDirWin) {
  base::FilePath victim_dir = temp_dir_.GetPath().AppendASCII("victim_dir");
  ASSERT_TRUE(base::CreateDirectory(victim_dir));
  base::FilePath victim_file = victim_dir.AppendASCII("id_rsa");
  constexpr std::string_view kSecret = "secret key material";
  ASSERT_TRUE(base::WriteFile(victim_file, kSecret));

  // Junction on `Files` directory is rejected by `Initialize()`.
  base::FilePath service_dir =
      temp_dir_.GetPath().AppendASCII("Download Service");
  ASSERT_TRUE(base::CreateDirectory(service_dir));
  base::FilePath files_junction = service_dir.AppendASCII("Files");
  ASSERT_TRUE(base::CreateDirectory(files_junction));
  auto reparse_point =
      base::test::FilePathReparsePoint::Create(files_junction, victim_dir);
  ASSERT_TRUE(reparse_point.has_value());

  {
    BaseFile local_file(DownloadItem::kInvalidId);
    EXPECT_EQ(
        DOWNLOAD_INTERRUPT_REASON_FILE_ACCESS_DENIED,
        local_file.Initialize(files_junction.AppendASCII("id_rsa"),
                              temp_dir_.GetPath(), base::File(),
                              /*bytes_so_far=*/1, std::string(), std::nullopt,
                              /*is_sparse_file=*/true, &kTestDataBytesWasted,
                              /*disallow_parent_symlinks=*/true));
    EXPECT_FALSE(local_file.in_progress());
  }

  // Swapping a real directory to a junction before `Rename()` and `Cancel()`
  // fails safely without moving or deleting `victim_file`.
  base::FilePath real_files = temp_dir_.GetPath().AppendASCII("real_files");
  ASSERT_TRUE(base::CreateDirectory(real_files));
  base::FilePath download_path = real_files.AppendASCII("id_rsa");
  ASSERT_TRUE(base::WriteFile(download_path, "legit"));
  {
    BaseFile local_file(DownloadItem::kInvalidId);
    EXPECT_EQ(
        DOWNLOAD_INTERRUPT_REASON_NONE,
        local_file.Initialize(download_path, temp_dir_.GetPath(), base::File(),
                              /*bytes_so_far=*/1, std::string(), std::nullopt,
                              /*is_sparse_file=*/true, &kTestDataBytesWasted,
                              /*disallow_parent_symlinks=*/true));
    ASSERT_TRUE(local_file.in_progress());
    CloseBaseFile(local_file);

    ASSERT_TRUE(base::DeletePathRecursively(real_files));
    ASSERT_TRUE(base::CreateDirectory(real_files));
    auto swapped_junction =
        base::test::FilePathReparsePoint::Create(real_files, victim_dir);
    ASSERT_TRUE(swapped_junction.has_value());

    EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_FILE_ACCESS_DENIED,
              local_file.Rename(temp_dir_.GetPath().AppendASCII("exfil.txt")));
    local_file.Cancel();
  }

  // Ancestor junction on `Download Service` pointing to a dir with `Files`.
  base::FilePath victim_service =
      temp_dir_.GetPath().AppendASCII("victim_service_win");
  base::FilePath victim_service_files = victim_service.AppendASCII("Files");
  ASSERT_TRUE(base::CreateDirectory(victim_service_files));
  ASSERT_TRUE(
      base::WriteFile(victim_service_files.AppendASCII("id_rsa"), kSecret));
  base::FilePath service_junction =
      temp_dir_.GetPath().AppendASCII("Download Service Junction");
  ASSERT_TRUE(base::CreateDirectory(service_junction));
  auto service_reparse = base::test::FilePathReparsePoint::Create(
      service_junction, victim_service);
  ASSERT_TRUE(service_reparse.has_value());
  {
    BaseFile local_file(DownloadItem::kInvalidId);
    EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_FILE_ACCESS_DENIED,
              local_file.Initialize(
                  service_junction.AppendASCII("Files").AppendASCII("id_rsa"),
                  temp_dir_.GetPath(), base::File(), /*bytes_so_far=*/1,
                  std::string(), std::nullopt, /*is_sparse_file=*/true,
                  &kTestDataBytesWasted, /*disallow_parent_symlinks=*/true));
    EXPECT_FALSE(local_file.in_progress());
  }

  // Ancestor junction on `<profile>` (`Default`) pointing to a dir with
  // `Download Service/Files`.
  base::FilePath victim_profile =
      temp_dir_.GetPath().AppendASCII("victim_profile_win");
  base::FilePath victim_profile_files =
      victim_profile.AppendASCII("Download Service").AppendASCII("Files");
  ASSERT_TRUE(base::CreateDirectory(victim_profile_files));
  ASSERT_TRUE(
      base::WriteFile(victim_profile_files.AppendASCII("id_rsa"), kSecret));
  base::FilePath profile_junction = temp_dir_.GetPath().AppendASCII("Default");
  ASSERT_TRUE(base::CreateDirectory(profile_junction));
  auto profile_reparse = base::test::FilePathReparsePoint::Create(
      profile_junction, victim_profile);
  ASSERT_TRUE(profile_reparse.has_value());
  {
    BaseFile local_file(DownloadItem::kInvalidId);
    EXPECT_EQ(
        DOWNLOAD_INTERRUPT_REASON_FILE_ACCESS_DENIED,
        local_file.Initialize(profile_junction.AppendASCII("Download Service")
                                  .AppendASCII("Files")
                                  .AppendASCII("id_rsa"),
                              temp_dir_.GetPath(), base::File(),
                              /*bytes_so_far=*/1, std::string(), std::nullopt,
                              /*is_sparse_file=*/true, &kTestDataBytesWasted,
                              /*disallow_parent_symlinks=*/true));
    EXPECT_FALSE(local_file.in_progress());
  }

  // Empty `full_path` skips a junctioned `default_directory` and succeeds.
  base::FilePath target_dir =
      temp_dir_.GetPath().AppendASCII("target_files_win");
  ASSERT_TRUE(base::CreateDirectory(target_dir));
  base::FilePath final_path = target_dir.AppendASCII("downloaded.bin");
  {
    BaseFile local_file(DownloadItem::kInvalidId);
    EXPECT_EQ(
        DOWNLOAD_INTERRUPT_REASON_NONE,
        local_file.Initialize(base::FilePath(), files_junction, base::File(),
                              /*bytes_so_far=*/0, std::string(), std::nullopt,
                              /*is_sparse_file=*/false, &kTestDataBytesWasted,
                              /*disallow_parent_symlinks=*/true));
    ASSERT_TRUE(local_file.in_progress());
    EXPECT_NE(files_junction, local_file.full_path().DirName());
    EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE,
              local_file.AppendDataToFile(base::as_byte_span(kTestData1)));
    EXPECT_EQ(DOWNLOAD_INTERRUPT_REASON_NONE, local_file.Rename(final_path));
    local_file.Finish();
    local_file.Detach();
  }
  std::string downloaded;
  ASSERT_TRUE(base::ReadFileToString(final_path, &downloaded));
  EXPECT_EQ(kTestData1, downloaded);

  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(victim_file, &contents));
  EXPECT_EQ(kSecret, contents);
}
#endif  // BUILDFLAG(IS_WIN)

}  // namespace download
