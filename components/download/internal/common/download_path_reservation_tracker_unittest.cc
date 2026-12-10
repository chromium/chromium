// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/public/common/download_path_reservation_tracker.h"

#include <stddef.h>
#include <stdint.h>

#include <array>
#include <initializer_list>
#include <memory>
#include <optional>

#include "base/compiler_specific.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_file_util.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/download/public/common/mock_download_item.h"
#include "net/base/filename_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include "components/download/internal/common/android/download_collection_bridge.h"
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN)
#include "base/test/file_path_reparse_point_win.h"
#endif  // BUILDFLAG(IS_WIN)

using testing::AnyNumber;
using testing::Return;
using testing::ReturnRef;
using testing::ReturnRefOfCopy;

namespace download {

namespace {

class DownloadPathReservationTrackerTest : public testing::Test {
 public:
  DownloadPathReservationTrackerTest();

  // testing::Test
  void SetUp() override;
  void TearDown() override;

  std::unique_ptr<MockDownloadItem> CreateDownloadItem(int32_t id);
  base::FilePath GetPathInDownloadsDirectory(
      const base::FilePath::CharType* suffix);
  bool IsPathInUse(const base::FilePath& path);
  void RunUntilIdle();
  void CallGetReservedPath(
      DownloadItem* download_item,
      const base::FilePath& target_path,
      bool create_directory,
      DownloadPathReservationTracker::FilenameConflictAction conflict_action,
      base::FilePath* return_path,
      PathValidationResult* return_result,
      const base::FilePath& containment_directory = base::FilePath());
  void CreateReservation(
      MockDownloadItem* item,
      const base::FilePath& path,
      DownloadPathReservationTracker::FilenameConflictAction conflict_action,
      PathValidationResult expected_result,
      const base::FilePath& expected_reserved_path);
  void ExpectContainmentReservation(
      const base::FilePath& target_path,
      bool create_directory,
      DownloadPathReservationTracker::FilenameConflictAction conflict_action,
      PathValidationResult expected_result,
      const base::FilePath& expected_path,
      const base::FilePath& containment_dir = base::FilePath(),
      DownloadItem::TargetDisposition disposition =
          DownloadItem::TARGET_DISPOSITION_OVERWRITE,
      DownloadInterruptReason last_reason =
          DOWNLOAD_INTERRUPT_REASON_SERVER_CONTENT_LENGTH_MISMATCH);

  const base::FilePath& default_download_path() const {
    return default_download_path_;
  }
  void set_default_download_path(const base::FilePath& path) {
    default_download_path_ = path;
  }
  void set_fallback_directory(const base::FilePath& path) {
    fallback_directory_ = path;
  }
  // Creates a name of form 'a'*repeat + suffix
  base::FilePath GetLongNamePathInDownloadsDirectory(
      size_t repeat,
      const base::FilePath::CharType* suffix);

 protected:
  base::ScopedTempDir test_download_dir_;
  base::FilePath default_download_path_;
  base::FilePath fallback_directory_;
  base::test::TaskEnvironment task_environment_;

 private:
  void TestReservedPathCallback(base::FilePath* return_path,
                                PathValidationResult* return_result,
                                PathValidationResult result,
                                const base::FilePath& path);
  int next_download_id_ = 1;
};

DownloadPathReservationTrackerTest::DownloadPathReservationTrackerTest() =
    default;

void DownloadPathReservationTrackerTest::SetUp() {
  ASSERT_TRUE(test_download_dir_.CreateUniqueTempDir());
  set_default_download_path(test_download_dir_.GetPath());
#if BUILDFLAG(IS_ANDROID)
  // Initialize the global file name map for testing.
  if (DownloadCollectionBridge::ShouldPublishDownload(
          GetPathInDownloadsDirectory(FILE_PATH_LITERAL("foo.txt")))) {
    DownloadCollectionBridge::ResetExistingFileNamesForTesting();
  }
#endif
}

void DownloadPathReservationTrackerTest::TearDown() {
  RunUntilIdle();
}

std::unique_ptr<MockDownloadItem>
DownloadPathReservationTrackerTest::CreateDownloadItem(int32_t id) {
  auto item = std::make_unique<::testing::StrictMock<MockDownloadItem>>();
  EXPECT_CALL(*item, GetId()).WillRepeatedly(Return(id));
  EXPECT_CALL(*item, GetTargetFilePath())
      .WillRepeatedly(ReturnRefOfCopy(base::FilePath()));
  EXPECT_CALL(*item, GetTemporaryFilePath())
      .WillRepeatedly(Return(base::FilePath()));
  EXPECT_CALL(*item, GetState())
      .WillRepeatedly(Return(DownloadItem::IN_PROGRESS));
  EXPECT_CALL(*item, GetURL()).WillRepeatedly(ReturnRefOfCopy(GURL()));
  EXPECT_CALL(*item, IsTransient()).WillRepeatedly(Return(false));
  EXPECT_CALL(*item, GetForcedFilePath())
      .WillRepeatedly(ReturnRefOfCopy(base::FilePath()));
  EXPECT_CALL(*item, GetLastReason())
      .WillRepeatedly(Return(DOWNLOAD_INTERRUPT_REASON_NONE));
  EXPECT_CALL(*item, GetTargetDisposition())
      .WillRepeatedly(Return(DownloadItem::TARGET_DISPOSITION_OVERWRITE));

  static constexpr base::Time::Exploded kReferenceTime = {.year = 2019,
                                                          .month = 1,
                                                          .day_of_week = 3,
                                                          .day_of_month = 23,
                                                          .hour = 16,
                                                          .minute = 35,
                                                          .second = 30,
                                                          .millisecond = 20};
  base::Time test_time;
  EXPECT_TRUE(base::Time::FromLocalExploded(kReferenceTime, &test_time));

  EXPECT_CALL(*item, GetStartTime()).WillRepeatedly(Return(test_time));
  return item;
}

base::FilePath DownloadPathReservationTrackerTest::GetPathInDownloadsDirectory(
    const base::FilePath::CharType* suffix) {
  return default_download_path().Append(suffix).NormalizePathSeparators();
}

bool DownloadPathReservationTrackerTest::IsPathInUse(
    const base::FilePath& path) {
  RunUntilIdle();
  return DownloadPathReservationTracker::IsPathInUseForTesting(path);
}

void DownloadPathReservationTrackerTest::RunUntilIdle() {
  task_environment_.RunUntilIdle();
}

void DownloadPathReservationTrackerTest::CallGetReservedPath(
    DownloadItem* download_item,
    const base::FilePath& target_path,
    bool create_directory,
    DownloadPathReservationTracker::FilenameConflictAction conflict_action,
    base::FilePath* return_path,
    PathValidationResult* return_result,
    const base::FilePath& containment_directory) {
  // Weak pointer factory to prevent the callback from running after this
  // function has returned.
  base::WeakPtrFactory<DownloadPathReservationTrackerTest> weak_ptr_factory(
      this);
  DownloadPathReservationTracker::GetReservedPath(
      download_item, target_path, default_download_path(), fallback_directory_,
      create_directory, conflict_action,
      base::BindOnce(
          &DownloadPathReservationTrackerTest::TestReservedPathCallback,
          weak_ptr_factory.GetWeakPtr(), return_path, return_result),
      containment_directory);
  task_environment_.RunUntilIdle();
}

void DownloadPathReservationTrackerTest::TestReservedPathCallback(
    base::FilePath* return_path,
    PathValidationResult* return_result,
    PathValidationResult result,
    const base::FilePath& path) {
  *return_path = path;
  *return_result = result;
}

base::FilePath
DownloadPathReservationTrackerTest::GetLongNamePathInDownloadsDirectory(
    size_t repeat,
    const base::FilePath::CharType* suffix) {
  return GetPathInDownloadsDirectory(
      (base::FilePath::StringType(repeat, FILE_PATH_LITERAL('a')) + suffix)
          .c_str());
}

void SetDownloadItemState(MockDownloadItem* download_item,
                          DownloadItem::DownloadState state) {
  EXPECT_CALL(*download_item, GetState()).WillRepeatedly(Return(state));
  download_item->NotifyObserversDownloadUpdated();
}

void DownloadPathReservationTrackerTest::ExpectContainmentReservation(
    const base::FilePath& target_path,
    bool create_directory,
    DownloadPathReservationTracker::FilenameConflictAction conflict_action,
    PathValidationResult expected_result,
    const base::FilePath& expected_path,
    const base::FilePath& containment_dir,
    DownloadItem::TargetDisposition disposition,
    DownloadInterruptReason last_reason) {
  std::unique_ptr<MockDownloadItem> item =
      CreateDownloadItem(next_download_id_++);
  EXPECT_CALL(*item, GetTargetDisposition())
      .WillRepeatedly(Return(disposition));
  EXPECT_CALL(*item, GetLastReason()).WillRepeatedly(Return(last_reason));
  base::FilePath reserved_path;
  PathValidationResult result = PathValidationResult::NAME_TOO_LONG;
  CallGetReservedPath(item.get(), target_path, create_directory,
                      conflict_action, &reserved_path, &result,
                      containment_dir);
  EXPECT_EQ(expected_result, result);
  EXPECT_EQ(expected_path, reserved_path);
  SetDownloadItemState(item.get(), DownloadItem::COMPLETE);
}

void DownloadPathReservationTrackerTest::CreateReservation(
    MockDownloadItem* item,
    const base::FilePath& path,
    DownloadPathReservationTracker::FilenameConflictAction conflict_action,
    PathValidationResult expected_result,
    const base::FilePath& expected_reserved_path) {
  base::FilePath reserved_path;
  PathValidationResult result = PathValidationResult::NAME_TOO_LONG;
  bool create_directory = false;
  CallGetReservedPath(item, path, create_directory, conflict_action,
                      &reserved_path, &result);
  if (result != PathValidationResult::PATH_NOT_WRITABLE)
    EXPECT_TRUE(IsPathInUse(path));
  EXPECT_EQ(expected_result, result);
  EXPECT_EQ(expected_reserved_path, reserved_path);
}

}  // namespace

// A basic reservation is acquired and committed.
TEST_F(DownloadPathReservationTrackerTest, BasicReservation) {
  std::unique_ptr<MockDownloadItem> item = CreateDownloadItem(1);
  base::FilePath path(
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("foo.txt")));
  ASSERT_FALSE(IsPathInUse(path));
  CreateReservation(item.get(), path, DownloadPathReservationTracker::OVERWRITE,
                    PathValidationResult::SUCCESS, path);

  // Destroying the item should release the reservation.
  SetDownloadItemState(item.get(), DownloadItem::COMPLETE);
  item.reset();
  RunUntilIdle();
  EXPECT_FALSE(IsPathInUse(path));
}

// A download that is interrupted should lose its reservation.
TEST_F(DownloadPathReservationTrackerTest, InterruptedDownload) {
  std::unique_ptr<MockDownloadItem> item = CreateDownloadItem(1);
  base::FilePath path(
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("foo.txt")));
  ASSERT_FALSE(IsPathInUse(path));
  CreateReservation(item.get(), path, DownloadPathReservationTracker::OVERWRITE,
                    PathValidationResult::SUCCESS, path);

  // Once the download is interrupted, the path should become available again.
  SetDownloadItemState(item.get(), DownloadItem::INTERRUPTED);
  RunUntilIdle();
  EXPECT_FALSE(IsPathInUse(path));
}

// A completed download should also lose its reservation.
TEST_F(DownloadPathReservationTrackerTest, CompleteDownload) {
  std::unique_ptr<MockDownloadItem> item = CreateDownloadItem(1);
  base::FilePath path(
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("foo.txt")));
  ASSERT_FALSE(IsPathInUse(path));

  CreateReservation(item.get(), path, DownloadPathReservationTracker::OVERWRITE,
                    PathValidationResult::SUCCESS, path);

  // Once the download completes, the path should become available again. For a
  // real download, at this point only the path reservation will be released.
  // The path wouldn't be available since it is occupied on disk by the
  // completed download.
  SetDownloadItemState(item.get(), DownloadItem::COMPLETE);
  RunUntilIdle();
  EXPECT_FALSE(IsPathInUse(path));
}

// If there are files on the file system, a unique reservation should uniquify
// around it.
TEST_F(DownloadPathReservationTrackerTest, ConflictingFiles) {
  std::unique_ptr<MockDownloadItem> item = CreateDownloadItem(1);

  base::FilePath path(
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("foo.txt")));
  base::FilePath path1(
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("foo (1).txt")));
  bool use_download_collection = false;
#if BUILDFLAG(IS_ANDROID)
  if (DownloadCollectionBridge::ShouldPublishDownload(path)) {
    use_download_collection = true;
    DownloadCollectionBridge::AddExistingFileNameForTesting(path.BaseName());
  }
#endif  // BUILDFLAG(IS_ANDROID)
  if (!use_download_collection) {
    // Create a file at |path|, and a .crdownload file at |path1|.
    ASSERT_TRUE(base::WriteFile(path, ""));
    ASSERT_TRUE(base::WriteFile(
        base::FilePath(path1.value() + FILE_PATH_LITERAL(".crdownload")), ""));
  }

  ASSERT_TRUE(IsPathInUse(path));

  CreateReservation(item.get(), path, DownloadPathReservationTracker::UNIQUIFY,
                    PathValidationResult::SUCCESS_RESOLVED_CONFLICT, path1);

  SetDownloadItemState(item.get(), DownloadItem::COMPLETE);
  item.reset();
  RunUntilIdle();
  EXPECT_TRUE(IsPathInUse(path));
  EXPECT_FALSE(IsPathInUse(path1));
}

// As above, but checks for existing files that differ only by case.
TEST_F(DownloadPathReservationTrackerTest, CaseConflictingFiles) {
  std::unique_ptr<MockDownloadItem> item = CreateDownloadItem(1);

  base::FilePath path(
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("foo.txt")));
  base::FilePath target_path(
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("FOO.txt")));
  base::FilePath path1(
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("FOO (1).txt")));
  bool use_download_collection = false;
#if BUILDFLAG(IS_ANDROID)
  if (DownloadCollectionBridge::ShouldPublishDownload(path)) {
    use_download_collection = true;
    DownloadCollectionBridge::AddExistingFileNameForTesting(path.BaseName());
  }
#endif  // BUILDFLAG(IS_ANDROID)
  if (!use_download_collection) {
    // Create a file at |path|, and a .crdownload file at |path1|.
    ASSERT_TRUE(base::WriteFile(path, ""));
    ASSERT_TRUE(base::WriteFile(
        base::FilePath(path1.value() + FILE_PATH_LITERAL(".crdownload")), ""));
  }

  ASSERT_TRUE(IsPathInUse(path));

  // Whether this counts as a conflict depends on whether the filesystem is
  // actually case-sensitive.
  CreateReservation(
      item.get(), target_path, DownloadPathReservationTracker::UNIQUIFY,
      IsPathInUse(target_path) ? PathValidationResult::SUCCESS_RESOLVED_CONFLICT
                               : PathValidationResult::SUCCESS,
      IsPathInUse(target_path) ? path1 : target_path);

  SetDownloadItemState(item.get(), DownloadItem::COMPLETE);
  item.reset();
  RunUntilIdle();
  EXPECT_TRUE(IsPathInUse(path));
  EXPECT_FALSE(IsPathInUse(path1));
}

// If there are conflicting files on the file system, an overwriting reservation
// should succeed without altering the target path.
TEST_F(DownloadPathReservationTrackerTest, ConflictingFiles_Overwrite) {
  std::unique_ptr<MockDownloadItem> item = CreateDownloadItem(1);
  base::FilePath path(
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("foo.txt")));
  bool use_download_collection = false;
#if BUILDFLAG(IS_ANDROID)
  if (DownloadCollectionBridge::ShouldPublishDownload(path)) {
    use_download_collection = true;
    DownloadCollectionBridge::AddExistingFileNameForTesting(path.BaseName());
  }
#endif  // BUILDFLAG(IS_ANDROID)
  if (!use_download_collection) {
    // Create a file at |path|.
    ASSERT_TRUE(base::WriteFile(path, ""));
  }
  ASSERT_TRUE(IsPathInUse(path));

  CreateReservation(item.get(), path, DownloadPathReservationTracker::OVERWRITE,
                    PathValidationResult::SUCCESS, path);

  SetDownloadItemState(item.get(), DownloadItem::COMPLETE);
  item.reset();
  RunUntilIdle();
}

// As above, but checks for existing files that differ only by case. On a
// case-sensitive filesystem this is redundant, since the files won't actually
// conflict, but it's easier to run the test everywhere than to check the
// filesystem type.
TEST_F(DownloadPathReservationTrackerTest, CaseConflictingFiles_Overwrite) {
  std::unique_ptr<MockDownloadItem> item = CreateDownloadItem(1);
  base::FilePath path(
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("foo.txt")));
  base::FilePath target_path(
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("FOO.txt")));
  bool use_download_collection = false;
#if BUILDFLAG(IS_ANDROID)
  if (DownloadCollectionBridge::ShouldPublishDownload(path)) {
    use_download_collection = true;
    DownloadCollectionBridge::AddExistingFileNameForTesting(path.BaseName());
  }
#endif  // BUILDFLAG(IS_ANDROID)
  if (!use_download_collection) {
    // Create a file at |path|.
    ASSERT_TRUE(base::WriteFile(path, ""));
  }
  ASSERT_TRUE(IsPathInUse(path));

  CreateReservation(item.get(), target_path,
                    DownloadPathReservationTracker::OVERWRITE,
                    PathValidationResult::SUCCESS, target_path);

  SetDownloadItemState(item.get(), DownloadItem::COMPLETE);
  item.reset();
  RunUntilIdle();
}

// If the source is a file:// URL that is in the download directory, then Chrome
// could download the file onto itself. Test that this is flagged by DPRT.
TEST_F(DownloadPathReservationTrackerTest, ConflictWithSource) {
  std::unique_ptr<MockDownloadItem> item = CreateDownloadItem(1);
  base::FilePath path(
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("foo.txt")));
  bool use_download_collection = false;
#if BUILDFLAG(IS_ANDROID)
  if (DownloadCollectionBridge::ShouldPublishDownload(path)) {
    use_download_collection = true;
    DownloadCollectionBridge::AddExistingFileNameForTesting(path.BaseName());
  }
#endif  // BUILDFLAG(IS_ANDROID)
  if (!use_download_collection) {
    ASSERT_TRUE(base::WriteFile(path, ""));
  }
  ASSERT_TRUE(IsPathInUse(path));
  EXPECT_CALL(*item, GetURL())
      .WillRepeatedly(ReturnRefOfCopy(net::FilePathToFileURL(path)));

  CreateReservation(item.get(), path, DownloadPathReservationTracker::UNIQUIFY,
                    PathValidationResult::SAME_AS_SOURCE, path);

  SetDownloadItemState(item.get(), DownloadItem::COMPLETE);
  item.reset();
  RunUntilIdle();
}

// As above, but check for a file:// URL that differs only by case. This should
// be flagged on all file systems, even case-sensitive ones, for safety.
TEST_F(DownloadPathReservationTrackerTest, CaseConflictWithSource) {
  std::unique_ptr<MockDownloadItem> item = CreateDownloadItem(1);
  base::FilePath path(
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("foo.txt")));
  base::FilePath target_path(
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("FOO.txt")));
  bool use_download_collection = false;
#if BUILDFLAG(IS_ANDROID)
  if (DownloadCollectionBridge::ShouldPublishDownload(path)) {
    use_download_collection = true;
    DownloadCollectionBridge::AddExistingFileNameForTesting(path.BaseName());
  }
#endif  // BUILDFLAG(IS_ANDROID)
  if (!use_download_collection) {
    ASSERT_TRUE(base::WriteFile(path, ""));
  }
  ASSERT_TRUE(IsPathInUse(path));
  EXPECT_CALL(*item, GetURL())
      .WillRepeatedly(ReturnRefOfCopy(net::FilePathToFileURL(path)));

  CreateReservation(item.get(), target_path,
                    DownloadPathReservationTracker::UNIQUIFY,
                    PathValidationResult::SAME_AS_SOURCE, target_path);

  SetDownloadItemState(item.get(), DownloadItem::COMPLETE);
  item.reset();
  RunUntilIdle();
}

// Multiple reservations for the same path should uniquify around each other.
TEST_F(DownloadPathReservationTrackerTest, ConflictingReservations) {
  std::unique_ptr<MockDownloadItem> item1 = CreateDownloadItem(1);
  base::FilePath path(
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("foo.txt")));
  base::FilePath uniquified_path(
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("foo (1).txt")));
  ASSERT_FALSE(IsPathInUse(path));
  ASSERT_FALSE(IsPathInUse(uniquified_path));

  CreateReservation(item1.get(), path, DownloadPathReservationTracker::UNIQUIFY,
                    PathValidationResult::SUCCESS, path);

  {
    // Requesting a reservation for the same path with uniquification results in
    // a uniquified path.
    std::unique_ptr<MockDownloadItem> item2 = CreateDownloadItem(2);
    CreateReservation(
        item2.get(), path, DownloadPathReservationTracker::UNIQUIFY,
        PathValidationResult::SUCCESS_RESOLVED_CONFLICT, uniquified_path);
    SetDownloadItemState(item2.get(), DownloadItem::COMPLETE);
  }
  RunUntilIdle();
  EXPECT_TRUE(IsPathInUse(path));
  EXPECT_FALSE(IsPathInUse(uniquified_path));

  {
    // Since the previous download item was removed, requesting a reservation
    // for the same path should result in the same uniquified path.
    std::unique_ptr<MockDownloadItem> item2 = CreateDownloadItem(2);
    CreateReservation(
        item2.get(), path, DownloadPathReservationTracker::UNIQUIFY,
        PathValidationResult::SUCCESS_RESOLVED_CONFLICT, uniquified_path);
    SetDownloadItemState(item2.get(), DownloadItem::COMPLETE);
  }
  RunUntilIdle();

  // Now acquire an overwriting reservation. It should end up with a CONFLICT
  // result.
  std::unique_ptr<MockDownloadItem> item3 = CreateDownloadItem(2);
  CreateReservation(item3.get(), path,
                    DownloadPathReservationTracker::OVERWRITE,
                    PathValidationResult::CONFLICT, path);

  SetDownloadItemState(item1.get(), DownloadItem::COMPLETE);
  SetDownloadItemState(item3.get(), DownloadItem::COMPLETE);
}

// An OVERWRITE reservation with the same path as an active reservation should
// return a CONFLICT result.
TEST_F(DownloadPathReservationTrackerTest, ConflictingReservation_Prevented) {
  std::unique_ptr<MockDownloadItem> item1 = CreateDownloadItem(1);
  base::FilePath path(
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("foo.txt")));
  ASSERT_FALSE(IsPathInUse(path));

  CreateReservation(item1.get(), path,
                    DownloadPathReservationTracker::OVERWRITE,
                    PathValidationResult::SUCCESS, path);

  std::unique_ptr<MockDownloadItem> item2 = CreateDownloadItem(2);
  CreateReservation(item2.get(), path,
                    DownloadPathReservationTracker::OVERWRITE,
                    PathValidationResult::CONFLICT, path);

  SetDownloadItemState(item1.get(), DownloadItem::COMPLETE);
  SetDownloadItemState(item2.get(), DownloadItem::COMPLETE);
}

// Two active downloads shouldn't be able to reserve paths that only differ by
// case.
TEST_F(DownloadPathReservationTrackerTest, ConflictingCaseReservations) {
  std::unique_ptr<MockDownloadItem> item1 = CreateDownloadItem(1);
  std::unique_ptr<MockDownloadItem> item2 = CreateDownloadItem(2);

  base::FilePath path_foo =
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("foo.txt"));
  base::FilePath path_Foo =
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("Foo.txt"));

  CreateReservation(item1.get(), path_foo,
                    DownloadPathReservationTracker::UNIQUIFY,
                    PathValidationResult::SUCCESS, path_foo);

  // Foo should also be in use at this point.
  EXPECT_TRUE(IsPathInUse(path_Foo));

  CreateReservation(
      item2.get(), path_Foo, DownloadPathReservationTracker::UNIQUIFY,
      PathValidationResult::SUCCESS_RESOLVED_CONFLICT,
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("Foo (1).txt")));

  SetDownloadItemState(item1.get(), DownloadItem::COMPLETE);
  SetDownloadItemState(item2.get(), DownloadItem::COMPLETE);
}

// If a unique path cannot be determined after trying kMaxUniqueFiles
// uniquifiers, then the callback should notified that verification failed, and
// the returned path should be set to the original requested path.
TEST_F(DownloadPathReservationTrackerTest, UnresolvedConflicts) {
  base::FilePath path(
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("foo.txt")));
  // Make room for the path with no uniquifier, the |kMaxUniqueFiles|
  // numerically uniquified paths, and then one more for the timestamp
  // uniquified path.
  std::array<std::unique_ptr<MockDownloadItem>,
             DownloadPathReservationTracker::kMaxUniqueFiles + 2>
      items;

  // Create |kMaxUniqueFiles + 2| reservations for |path|. The first reservation
  // will have no uniquifier. Then |kMaxUniqueFiles| paths have numeric
  // uniquifiers. Then one more will have a timestamp uniquifier.
  for (int i = 0; i <= DownloadPathReservationTracker::kMaxUniqueFiles + 1;
       i++) {
    SCOPED_TRACE(testing::Message() << "i = " << i);
    base::FilePath expected_path;
    PathValidationResult expected_result =
        PathValidationResult::SUCCESS_RESOLVED_CONFLICT;
    if (i == 0) {
      expected_path = path;
      expected_result = PathValidationResult::SUCCESS;
    } else if (i > 0 && i <= DownloadPathReservationTracker::kMaxUniqueFiles) {
      expected_path =
          path.InsertBeforeExtensionASCII(base::StringPrintf(" (%d)", i));
    } else {
      expected_path =
          path.InsertBeforeExtensionASCII(" - 2019-01-23T163530.020");
    }
    items[i] = CreateDownloadItem(i);
    EXPECT_FALSE(IsPathInUse(expected_path));

    CreateReservation(items[i].get(), path,
                      DownloadPathReservationTracker::UNIQUIFY, expected_result,
                      expected_path);
  }
  // The next reservation for |path| will fail to be unique.
  std::unique_ptr<MockDownloadItem> download_item =
      CreateDownloadItem(DownloadPathReservationTracker::kMaxUniqueFiles + 2);
  CreateReservation(download_item.get(), path,
                    DownloadPathReservationTracker::UNIQUIFY,
                    PathValidationResult::CONFLICT, path);

  SetDownloadItemState(download_item.get(), DownloadItem::COMPLETE);
  for (auto& item : items)
    SetDownloadItemState(item.get(), DownloadItem::COMPLETE);
}

#if BUILDFLAG(IS_FUCHSIA)
// TODO(crbug.com/40221275): Re-enable when UnwriteableDirectory works on
// Fuchsia.
#define MAYBE_UnwriteableDirectory DISABLED_UnwriteableDirectory
#else
#define MAYBE_UnwriteableDirectory UnwriteableDirectory
#endif
// If the target directory is unwriteable, then callback should be notified that
// verification failed.
TEST_F(DownloadPathReservationTrackerTest, MAYBE_UnwriteableDirectory) {
  std::unique_ptr<MockDownloadItem> item = CreateDownloadItem(1);
  base::FilePath path(
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("foo.txt")));
#if BUILDFLAG(IS_ANDROID)
  // This test is only valid works if download collection is not used.
  if (DownloadCollectionBridge::ShouldPublishDownload(path))
    return;
#endif  // BUILDFLAG(IS_ANDROID)
  base::FilePath dir(path.DirName());
  ASSERT_FALSE(IsPathInUse(path));

  {
    // Scope for FilePermissionRestorer
    base::FilePermissionRestorer restorer(dir);
    EXPECT_TRUE(base::MakeFileUnwritable(dir));
    base::FilePath fallback_dir(FILE_PATH_LITERAL("/tmp/download"));
    set_fallback_directory(fallback_dir);
    CreateReservation(item.get(), path,
                      DownloadPathReservationTracker::OVERWRITE,
                      PathValidationResult::PATH_NOT_WRITABLE,
                      fallback_dir.Append(path.BaseName()));

    // Change the default download dir to something else and model a
    // user-selected target path outside it so the unwritable fallback is hit.
    base::FilePath default_download_path =
        GetPathInDownloadsDirectory(FILE_PATH_LITERAL("foo/foo.txt"));
    set_default_download_path(default_download_path);
    EXPECT_CALL(*item, GetTargetDisposition())
        .WillRepeatedly(Return(DownloadItem::TARGET_DISPOSITION_PROMPT));

    CreateReservation(item.get(), path,
                      DownloadPathReservationTracker::OVERWRITE,
                      PathValidationResult::PATH_NOT_WRITABLE,
                      default_download_path.Append(path.BaseName()));
  }

  SetDownloadItemState(item.get(), DownloadItem::COMPLETE);
}

// If the default download directory doesn't exist, then it should be
// created. But only if we are actually going to create the download path there.
TEST_F(DownloadPathReservationTrackerTest, CreateDefaultDownloadPath) {
  base::FilePath path(
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("foo/foo.txt")));
#if BUILDFLAG(IS_ANDROID)
  // This test is only valid works if download collection is not used.
  if (DownloadCollectionBridge::ShouldPublishDownload(path))
    return;
#endif  // BUILDFLAG(IS_ANDROID)
  base::FilePath dir(path.DirName());
  ASSERT_FALSE(base::DirectoryExists(dir));

  {
    std::unique_ptr<MockDownloadItem> item = CreateDownloadItem(1);
    CreateReservation(
        item.get(), path, DownloadPathReservationTracker::OVERWRITE,
        PathValidationResult::PATH_NOT_WRITABLE,
        GetPathInDownloadsDirectory(FILE_PATH_LITERAL("foo.txt")));
    SetDownloadItemState(item.get(), DownloadItem::COMPLETE);
  }
  ASSERT_FALSE(IsPathInUse(path));
  {
    std::unique_ptr<MockDownloadItem> item = CreateDownloadItem(1);
    set_default_download_path(dir);
    CreateReservation(item.get(), path,
                      DownloadPathReservationTracker::OVERWRITE,
                      PathValidationResult::SUCCESS, path);
    EXPECT_TRUE(base::DirectoryExists(dir));
    SetDownloadItemState(item.get(), DownloadItem::COMPLETE);
  }
}

// If the target path of the download item changes, the reservation should be
// updated to match.
TEST_F(DownloadPathReservationTrackerTest, UpdatesToTargetPath) {
  std::unique_ptr<MockDownloadItem> item = CreateDownloadItem(1);
  base::FilePath path(
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("foo.txt")));
  ASSERT_FALSE(IsPathInUse(path));

  CreateReservation(item.get(), path, DownloadPathReservationTracker::OVERWRITE,
                    PathValidationResult::SUCCESS, path);

  // The target path is initially empty. If an OnDownloadUpdated() is issued in
  // this state, we shouldn't lose the reservation.
  ASSERT_EQ(base::FilePath::StringType(), item->GetTargetFilePath().value());
  item->NotifyObserversDownloadUpdated();
  RunUntilIdle();
  EXPECT_TRUE(IsPathInUse(path));

  // If the target path changes, we should update the reservation to match.
  base::FilePath new_target_path(
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("bar.txt")));
  ASSERT_FALSE(IsPathInUse(new_target_path));
  EXPECT_CALL(*item, GetTargetFilePath())
      .WillRepeatedly(ReturnRef(new_target_path));
  item->NotifyObserversDownloadUpdated();
  RunUntilIdle();
  EXPECT_FALSE(IsPathInUse(path));
  EXPECT_TRUE(IsPathInUse(new_target_path));

  // Destroying the item should release the reservation.
  SetDownloadItemState(item.get(), DownloadItem::COMPLETE);
  item.reset();
  RunUntilIdle();
  EXPECT_FALSE(IsPathInUse(new_target_path));
}

// Tests for long name truncation. On other platforms automatic truncation
// is not performed (yet).
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_APPLE) || BUILDFLAG(IS_CHROMEOS)

TEST_F(DownloadPathReservationTrackerTest, BasicTruncation) {
  int real_max_length =
      base::GetMaximumPathComponentLength(default_download_path());
  ASSERT_NE(-1, real_max_length);

#if BUILDFLAG(IS_WIN)
  const size_t max_length = real_max_length - strlen(":Zone.Identifier");
#else
  // TODO(kinaba): the current implementation leaves spaces for appending
  // ".crdownload". So take it into account. Should be removed in the future.
  const size_t max_length = real_max_length - 11;
#endif  // BUILDFLAG(IS_WIN)

  std::unique_ptr<MockDownloadItem> item = CreateDownloadItem(1);
  base::FilePath path(GetLongNamePathInDownloadsDirectory(
      max_length, FILE_PATH_LITERAL(".txt")));
  ASSERT_FALSE(IsPathInUse(path));

  base::FilePath reserved_path;
  PathValidationResult result = PathValidationResult::NAME_TOO_LONG;
  DownloadPathReservationTracker::FilenameConflictAction conflict_action =
      DownloadPathReservationTracker::OVERWRITE;
  bool create_directory = false;
  CallGetReservedPath(item.get(), path, create_directory, conflict_action,
                      &reserved_path, &result);
  EXPECT_TRUE(IsPathInUse(reserved_path));
  EXPECT_EQ(PathValidationResult::SUCCESS, result);
  // The file name length is truncated to max_length.
  EXPECT_EQ(max_length, reserved_path.BaseName().value().size());
  // But the extension is kept unchanged.
  EXPECT_EQ(path.Extension(), reserved_path.Extension());
  SetDownloadItemState(item.get(), DownloadItem::COMPLETE);
}

TEST_F(DownloadPathReservationTrackerTest, TruncationConflict) {
  int real_max_length =
      base::GetMaximumPathComponentLength(default_download_path());
  ASSERT_NE(-1, real_max_length);
#if BUILDFLAG(IS_WIN)
  const size_t max_length = real_max_length - strlen(":Zone.Identifier");
#else
  const size_t max_length = real_max_length - 11;
#endif  // BUILDFLAG(IS_WIN)

  std::unique_ptr<MockDownloadItem> item = CreateDownloadItem(1);
  base::FilePath path(GetLongNamePathInDownloadsDirectory(
      max_length, FILE_PATH_LITERAL(".txt")));
  base::FilePath path0(GetLongNamePathInDownloadsDirectory(
      max_length - 4, FILE_PATH_LITERAL(".txt")));
  base::FilePath path1(GetLongNamePathInDownloadsDirectory(
      max_length - 8, FILE_PATH_LITERAL(" (1).txt")));
  base::FilePath path2(GetLongNamePathInDownloadsDirectory(
      max_length - 8, FILE_PATH_LITERAL(" (2).txt")));
  ASSERT_FALSE(IsPathInUse(path));
  // "aaa...aaaaaaa.txt" (truncated path) and
  // "aaa...aaa (1).txt" (truncated and first uniquification try) exists.
  // "aaa...aaa (2).txt" should be used.
  ASSERT_TRUE(base::WriteFile(path0, ""));
  ASSERT_TRUE(base::WriteFile(path1, ""));

  base::FilePath reserved_path;
  PathValidationResult result = PathValidationResult::NAME_TOO_LONG;
  DownloadPathReservationTracker::FilenameConflictAction conflict_action =
      DownloadPathReservationTracker::UNIQUIFY;
  bool create_directory = false;
  CallGetReservedPath(item.get(), path, create_directory, conflict_action,
                      &reserved_path, &result);
  EXPECT_TRUE(IsPathInUse(reserved_path));
  EXPECT_EQ(PathValidationResult::SUCCESS_RESOLVED_CONFLICT, result);
  EXPECT_EQ(path2, reserved_path);
  SetDownloadItemState(item.get(), DownloadItem::COMPLETE);
}

TEST_F(DownloadPathReservationTrackerTest, TruncationFail) {
  int real_max_length =
      base::GetMaximumPathComponentLength(default_download_path());
  ASSERT_NE(-1, real_max_length);
#if BUILDFLAG(IS_WIN)
  const size_t max_length = real_max_length - strlen(":Zone.Identifier");
#else
  const size_t max_length = real_max_length - 11;
#endif  // BUILDFLAG(IS_WIN)

  std::unique_ptr<MockDownloadItem> item = CreateDownloadItem(1);
  base::FilePath path(GetPathInDownloadsDirectory(
      (FILE_PATH_LITERAL("a.") + base::FilePath::StringType(max_length, 'b'))
          .c_str()));
  ASSERT_FALSE(IsPathInUse(path));

  base::FilePath reserved_path;
  PathValidationResult result = PathValidationResult::SUCCESS;
  DownloadPathReservationTracker::FilenameConflictAction conflict_action =
      DownloadPathReservationTracker::OVERWRITE;
  bool create_directory = false;
  CallGetReservedPath(item.get(), path, create_directory, conflict_action,
                      &reserved_path, &result);
  // We cannot truncate a path with very long extension.
  EXPECT_EQ(PathValidationResult::NAME_TOO_LONG, result);
  SetDownloadItemState(item.get(), DownloadItem::COMPLETE);
}

#endif  // Platforms that support filename truncation.

#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_ANDROID)
TEST_F(DownloadPathReservationTrackerTest, SymlinkTraversingPath) {
  std::unique_ptr<MockDownloadItem> item = CreateDownloadItem(1);
  base::ScopedTempDir external_dir;
  ASSERT_TRUE(external_dir.CreateUniqueTempDir());

  base::FilePath symlink_path =
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("symlink_dir"));
  ASSERT_TRUE(base::CreateSymbolicLink(external_dir.GetPath(), symlink_path));

  base::FilePath target_path =
      symlink_path.Append(FILE_PATH_LITERAL("payload.txt"));
  ASSERT_FALSE(IsPathInUse(target_path));

  CreateReservation(
      item.get(), target_path, DownloadPathReservationTracker::OVERWRITE,
      PathValidationResult::PATH_NOT_WRITABLE,
      default_download_path().Append(FILE_PATH_LITERAL("payload.txt")));

  SetDownloadItemState(item.get(), DownloadItem::COMPLETE);
}

TEST_F(DownloadPathReservationTrackerTest,
       SymlinkTraversingPathOnResumedDownload) {
  base::ScopedTempDir other_dir;
  ASSERT_TRUE(other_dir.CreateUniqueTempDir());

  base::FilePath symlink_path =
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("symlink_dir"));
  ASSERT_TRUE(base::CreateSymbolicLink(other_dir.GetPath(), symlink_path));

  // 1. Resumed download traversing an escaping symlink (both with explicit and
  // empty containment directory) must be redirected without creating external
  // subdirectories.
  for (const base::FilePath& containment_dir :
       {default_download_path(), base::FilePath()}) {
    ExpectContainmentReservation(
        symlink_path.Append(FILE_PATH_LITERAL("nested_dir/sample.txt")),
        /*create_directory=*/true, DownloadPathReservationTracker::OVERWRITE,
        PathValidationResult::PATH_NOT_WRITABLE,
        GetPathInDownloadsDirectory(FILE_PATH_LITERAL("sample.txt")),
        containment_dir);
    EXPECT_FALSE(base::PathExists(
        other_dir.GetPath().Append(FILE_PATH_LITERAL("nested_dir"))));
  }

  // 2. TARGET_DISPOSITION_PROMPT with containment_directory set (e.g.
  // extension-suggested path prior to confirmation) must enforce containment.
  ExpectContainmentReservation(
      symlink_path.Append(FILE_PATH_LITERAL("prompt_nested/sample.txt")),
      /*create_directory=*/true, DownloadPathReservationTracker::OVERWRITE,
      PathValidationResult::PATH_NOT_WRITABLE,
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("sample.txt")),
      default_download_path(), DownloadItem::TARGET_DISPOSITION_PROMPT,
      download::DOWNLOAD_INTERRUPT_REASON_NONE);
  EXPECT_FALSE(base::PathExists(
      other_dir.GetPath().Append(FILE_PATH_LITERAL("prompt_nested"))));

  // 3. Dangling directory symlink pointing outside containment fails closed and
  // does not create directories outside containment.
  base::FilePath dangling_dir_link =
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("dangling_dir_link"));
  ASSERT_TRUE(base::CreateSymbolicLink(
      other_dir.GetPath().Append(FILE_PATH_LITERAL("missing_dir")),
      dangling_dir_link));
  ExpectContainmentReservation(
      dangling_dir_link.Append(FILE_PATH_LITERAL("sub/sample.txt")),
      /*create_directory=*/true, DownloadPathReservationTracker::OVERWRITE,
      PathValidationResult::PATH_NOT_WRITABLE,
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("sample.txt")),
      default_download_path());
  EXPECT_FALSE(base::PathExists(
      other_dir.GetPath().Append(FILE_PATH_LITERAL("missing_dir"))));

  // 4. Non-regression: symlinks resolving inside containment and previously
  // confirmed external containment directories remain allowed on resumption.
  base::FilePath internal_dir =
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("internal_dir"));
  ASSERT_TRUE(base::CreateDirectory(internal_dir));
  base::FilePath internal_link =
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("internal_link"));
  ASSERT_TRUE(base::CreateSymbolicLink(internal_dir, internal_link));
  base::FilePath internal_target =
      internal_link.Append(FILE_PATH_LITERAL("sub/sample.txt"));
  ExpectContainmentReservation(internal_target, /*create_directory=*/true,
                               DownloadPathReservationTracker::OVERWRITE,
                               PathValidationResult::SUCCESS, internal_target,
                               default_download_path());
  EXPECT_TRUE(
      base::DirectoryExists(internal_dir.Append(FILE_PATH_LITERAL("sub"))));

  base::FilePath confirmed_external =
      other_dir.GetPath().Append(FILE_PATH_LITERAL("confirmed.txt"));
  ExpectContainmentReservation(
      confirmed_external, /*create_directory=*/false,
      DownloadPathReservationTracker::OVERWRITE, PathValidationResult::SUCCESS,
      confirmed_external, other_dir.GetPath(),
      DownloadItem::TARGET_DISPOSITION_PROMPT,
      download::DOWNLOAD_INTERRUPT_REASON_NETWORK_FAILED);

  // 5. Intermediate `.` component and symlinked `default_download_path` alias
  // cannot bypass containment when `containment_directory` is empty.
  ExpectContainmentReservation(
      default_download_path()
          .Append(FILE_PATH_LITERAL("."))
          .Append(FILE_PATH_LITERAL("symlink_dir"))
          .Append(FILE_PATH_LITERAL("dot_sample.txt")),
      /*create_directory=*/true, DownloadPathReservationTracker::OVERWRITE,
      PathValidationResult::PATH_NOT_WRITABLE,
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("dot_sample.txt")));

  base::FilePath real_downloads = default_download_path();
  base::ScopedTempDir alias_parent;
  ASSERT_TRUE(alias_parent.CreateUniqueTempDir());
  base::FilePath downloads_alias =
      alias_parent.GetPath().Append(FILE_PATH_LITERAL("downloads_alias"));
  ASSERT_TRUE(base::CreateSymbolicLink(real_downloads, downloads_alias));
  set_default_download_path(downloads_alias);
  base::FilePath resolved_real_downloads;
  ASSERT_TRUE(
      base::NormalizeFilePath(real_downloads, &resolved_real_downloads));
  ExpectContainmentReservation(
      resolved_real_downloads.Append(FILE_PATH_LITERAL("symlink_dir"))
          .Append(FILE_PATH_LITERAL("alias_sample.txt")),
      /*create_directory=*/true, DownloadPathReservationTracker::OVERWRITE,
      PathValidationResult::PATH_NOT_WRITABLE,
      downloads_alias.Append(FILE_PATH_LITERAL("alias_sample.txt")));
  set_default_download_path(real_downloads);

  // 6. Dangling symlink used as `containment_directory` fails closed and does
  // not create external directories.
  base::FilePath missing_containment_target =
      other_dir.GetPath().Append(FILE_PATH_LITERAL("missing_containment"));
  base::FilePath dangling_containment =
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("dangling_containment"));
  ASSERT_TRUE(base::CreateSymbolicLink(missing_containment_target,
                                       dangling_containment));
  ExpectContainmentReservation(
      dangling_containment.Append(FILE_PATH_LITERAL("sub/sample.txt")),
      /*create_directory=*/true, DownloadPathReservationTracker::OVERWRITE,
      PathValidationResult::PATH_NOT_WRITABLE,
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("sample.txt")),
      dangling_containment);
  EXPECT_FALSE(base::PathExists(missing_containment_target));
}

#if !BUILDFLAG(IS_APPLE)
TEST_F(DownloadPathReservationTrackerTest,
       CaseDifferentSiblingDirectoryAllowedOnCaseSensitivePosix) {
  base::FilePath upper_downloads =
      test_download_dir_.GetPath().Append(FILE_PATH_LITERAL("Downloads"));
  base::FilePath lower_downloads =
      test_download_dir_.GetPath().Append(FILE_PATH_LITERAL("downloads"));
  ASSERT_TRUE(base::CreateDirectory(upper_downloads));
  ASSERT_TRUE(base::CreateDirectory(lower_downloads));
  set_default_download_path(upper_downloads);

  base::FilePath target_path =
      lower_downloads.Append(FILE_PATH_LITERAL("sample.txt"));
  ExpectContainmentReservation(target_path, /*create_directory=*/false,
                               DownloadPathReservationTracker::OVERWRITE,
                               PathValidationResult::SUCCESS, target_path,
                               /*containment_dir=*/base::FilePath(),
                               DownloadItem::TARGET_DISPOSITION_PROMPT,
                               download::DOWNLOAD_INTERRUPT_REASON_NONE);
}
#endif  // !BUILDFLAG(IS_APPLE)

TEST_F(DownloadPathReservationTrackerTest, EscapingLeafSymlink) {
  base::ScopedTempDir other_dir;
  ASSERT_TRUE(other_dir.CreateUniqueTempDir());

  // Non-regression: leaf symlink targeting an existing file inside containment.
  base::FilePath internal_file =
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("existing_internal.txt"));
  ASSERT_TRUE(base::WriteFile(internal_file, "data"));
  base::FilePath internal_file_link =
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("internal_file_link.txt"));
  ASSERT_TRUE(base::CreateSymbolicLink(internal_file, internal_file_link));
  ExpectContainmentReservation(internal_file_link, /*create_directory=*/false,
                               DownloadPathReservationTracker::OVERWRITE,
                               PathValidationResult::SUCCESS,
                               internal_file_link, default_download_path());

  // Dangling leaf symlink pointing outside containment: OVERWRITE and PROMPT
  // are rejected and uniquified; UNIQUIFY resolves safely inside Downloads.
  base::FilePath dangling_file_link =
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("leaf_link.txt"));
  ASSERT_TRUE(base::CreateSymbolicLink(
      other_dir.GetPath().Append(FILE_PATH_LITERAL("missing_leaf.txt")),
      dangling_file_link));
  ExpectContainmentReservation(
      dangling_file_link, /*create_directory=*/false,
      DownloadPathReservationTracker::OVERWRITE,
      PathValidationResult::PATH_NOT_WRITABLE,
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("leaf_link (1).txt")),
      default_download_path());
  ExpectContainmentReservation(
      dangling_file_link, /*create_directory=*/false,
      DownloadPathReservationTracker::PROMPT,
      PathValidationResult::PATH_NOT_WRITABLE,
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("leaf_link (1).txt")),
      default_download_path());
  ExpectContainmentReservation(
      dangling_file_link, /*create_directory=*/false,
      DownloadPathReservationTracker::UNIQUIFY,
      PathValidationResult::SUCCESS_RESOLVED_CONFLICT,
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("leaf_link (1).txt")),
      default_download_path());

  // Existing external target leaf symlink under OVERWRITE is rejected and
  // uniquified.
  base::FilePath existing_external_file =
      other_dir.GetPath().Append(FILE_PATH_LITERAL("existing_ext.txt"));
  ASSERT_TRUE(base::WriteFile(existing_external_file, "original"));
  base::FilePath existing_file_link =
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("existing_link.txt"));
  ASSERT_TRUE(
      base::CreateSymbolicLink(existing_external_file, existing_file_link));
  ExpectContainmentReservation(
      existing_file_link, /*create_directory=*/false,
      DownloadPathReservationTracker::OVERWRITE,
      PathValidationResult::PATH_NOT_WRITABLE,
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("existing_link (1).txt")),
      default_download_path());

  // Directory escape redirecting onto an escaping leaf symlink in
  // `containment_dir` must uniquify away from the escaping leaf symlink.
  base::FilePath symlink_dir =
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("symlink_dir"));
  ASSERT_TRUE(base::CreateSymbolicLink(other_dir.GetPath(), symlink_dir));
  base::FilePath escaping_leaf_in_downloads =
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("double_escape.txt"));
  ASSERT_TRUE(base::CreateSymbolicLink(existing_external_file,
                                       escaping_leaf_in_downloads));
  ExpectContainmentReservation(
      symlink_dir.Append(FILE_PATH_LITERAL("double_escape.txt")),
      /*create_directory=*/false, DownloadPathReservationTracker::OVERWRITE,
      PathValidationResult::PATH_NOT_WRITABLE,
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("double_escape (1).txt")),
      default_download_path());

  // When `CreateUniqueFilename()` fails on an escaping leaf symlink (e.g., an
  // extension too long to fit a uniquifier suffix), OVERWRITE, PROMPT, and
  // failed UNIQUIFY all fall back to a safe placeholder name.
  int real_max_length =
      base::GetMaximumPathComponentLength(default_download_path());
  if (real_max_length > 20) {
    const size_t max_name_len = static_cast<size_t>(real_max_length) - 11;
    base::FilePath long_ext_link = default_download_path().Append(
        FILE_PATH_LITERAL("a.") +
        base::FilePath::StringType(max_name_len - 2, 'b'));
    ASSERT_TRUE(
        base::CreateSymbolicLink(existing_external_file, long_ext_link));
    for (auto action : {DownloadPathReservationTracker::OVERWRITE,
                        DownloadPathReservationTracker::PROMPT,
                        DownloadPathReservationTracker::UNIQUIFY}) {
      ExpectContainmentReservation(
          long_ext_link, /*create_directory=*/false, action,
          PathValidationResult::PATH_NOT_WRITABLE,
          GetPathInDownloadsDirectory(FILE_PATH_LITERAL("download")),
          default_download_path());
    }
  }

  // Fallback paths chosen when the target directory or `containment_directory`
  // is not writable must also uniquify away from an escaping leaf symlink.
  base::FilePath fallback_link =
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("fallback_escape.txt"));
  ASSERT_TRUE(base::CreateSymbolicLink(existing_external_file, fallback_link));
  ExpectContainmentReservation(
      default_download_path().Append(
          FILE_PATH_LITERAL("missing_subdir/fallback_escape.txt")),
      /*create_directory=*/false, DownloadPathReservationTracker::OVERWRITE,
      PathValidationResult::PATH_NOT_WRITABLE,
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("fallback_escape (1).txt")),
      default_download_path());
  ExpectContainmentReservation(
      other_dir.GetPath().Append(FILE_PATH_LITERAL("fallback_escape.txt")),
      /*create_directory=*/false, DownloadPathReservationTracker::OVERWRITE,
      PathValidationResult::PATH_NOT_WRITABLE,
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("fallback_escape (1).txt")),
      default_download_path().Append(FILE_PATH_LITERAL("missing_root")));
}
#endif

#if BUILDFLAG(IS_WIN)
TEST_F(DownloadPathReservationTrackerTest,
       JunctionTraversingPathOnResumedDownload) {
  base::ScopedTempDir other_dir;
  ASSERT_TRUE(other_dir.CreateUniqueTempDir());

  // 1. Escaping junction with a non-existent trailing subdirectory (both with
  // explicit and empty containment directory) is redirected without creating
  // external directories.
  base::FilePath junction_path =
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("junction_dir"));
  ASSERT_TRUE(base::CreateDirectory(junction_path));
  std::optional<base::test::FilePathReparsePoint> escaping_junction =
      base::test::FilePathReparsePoint::Create(junction_path,
                                               other_dir.GetPath());
  ASSERT_TRUE(escaping_junction.has_value());

  for (const base::FilePath& containment_dir :
       {default_download_path(), base::FilePath()}) {
    ExpectContainmentReservation(
        junction_path.Append(FILE_PATH_LITERAL("nested_dir"))
            .Append(FILE_PATH_LITERAL("sample.txt")),
        /*create_directory=*/true, DownloadPathReservationTracker::OVERWRITE,
        PathValidationResult::PATH_NOT_WRITABLE,
        GetPathInDownloadsDirectory(FILE_PATH_LITERAL("sample.txt")),
        containment_dir);
    EXPECT_FALSE(base::PathExists(
        other_dir.GetPath().Append(FILE_PATH_LITERAL("nested_dir"))));
  }

  // 2. Dangling junction with a non-existent trailing subdirectory fails closed
  // and does not create external directories.
  base::FilePath missing_external =
      other_dir.GetPath().Append(FILE_PATH_LITERAL("missing_dir"));
  base::FilePath dangling_junction_path =
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("dangling_junction"));
  ASSERT_TRUE(base::CreateDirectory(dangling_junction_path));
  std::optional<base::test::FilePathReparsePoint> dangling_junction =
      base::test::FilePathReparsePoint::Create(dangling_junction_path,
                                               missing_external);
  ASSERT_TRUE(dangling_junction.has_value());
  ExpectContainmentReservation(
      dangling_junction_path.Append(FILE_PATH_LITERAL("sub"))
          .Append(FILE_PATH_LITERAL("sample.txt")),
      /*create_directory=*/true, DownloadPathReservationTracker::OVERWRITE,
      PathValidationResult::PATH_NOT_WRITABLE,
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("sample.txt")),
      default_download_path());
  EXPECT_FALSE(base::PathExists(missing_external));

  // 3. Dangling junction used as `containment_directory` itself fails closed.
  base::FilePath missing_containment_target =
      other_dir.GetPath().Append(FILE_PATH_LITERAL("missing_containment"));
  base::FilePath dangling_containment_path =
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("dangling_containment"));
  ASSERT_TRUE(base::CreateDirectory(dangling_containment_path));
  std::optional<base::test::FilePathReparsePoint> dangling_containment =
      base::test::FilePathReparsePoint::Create(dangling_containment_path,
                                               missing_containment_target);
  ASSERT_TRUE(dangling_containment.has_value());
  ExpectContainmentReservation(
      dangling_containment_path.Append(FILE_PATH_LITERAL("sub"))
          .Append(FILE_PATH_LITERAL("sample.txt")),
      /*create_directory=*/true, DownloadPathReservationTracker::OVERWRITE,
      PathValidationResult::PATH_NOT_WRITABLE,
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("sample.txt")),
      dangling_containment_path);
  EXPECT_FALSE(base::PathExists(missing_containment_target));

  // 4. Non-regression: junction resolving inside containment with a
  // non-existent trailing subdirectory remains allowed.
  base::FilePath internal_dir =
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("internal_dir"));
  ASSERT_TRUE(base::CreateDirectory(internal_dir));
  base::FilePath internal_junction_path =
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("internal_junction"));
  ASSERT_TRUE(base::CreateDirectory(internal_junction_path));
  std::optional<base::test::FilePathReparsePoint> internal_junction =
      base::test::FilePathReparsePoint::Create(internal_junction_path,
                                               internal_dir);
  ASSERT_TRUE(internal_junction.has_value());
  base::FilePath internal_target =
      internal_junction_path.Append(FILE_PATH_LITERAL("sub"))
          .Append(FILE_PATH_LITERAL("sample.txt"));
  ExpectContainmentReservation(internal_target, /*create_directory=*/true,
                               DownloadPathReservationTracker::OVERWRITE,
                               PathValidationResult::SUCCESS, internal_target,
                               default_download_path());
  EXPECT_TRUE(
      base::DirectoryExists(internal_dir.Append(FILE_PATH_LITERAL("sub"))));
}
#endif  // BUILDFLAG(IS_WIN)

#if !BUILDFLAG(IS_ANDROID)
TEST_F(DownloadPathReservationTrackerTest,
       ParentTraversalPathOnResumedDownload) {
  base::FilePath nested_downloads =
      test_download_dir_.GetPath().Append(FILE_PATH_LITERAL("downloads"));
  ASSERT_TRUE(base::CreateDirectory(nested_downloads));
  set_default_download_path(nested_downloads);

  base::FilePath outside_dir =
      default_download_path().DirName().Append(FILE_PATH_LITERAL("outside"));
  ExpectContainmentReservation(
      default_download_path()
          .Append(FILE_PATH_LITERAL(".."))
          .Append(FILE_PATH_LITERAL("outside"))
          .Append(FILE_PATH_LITERAL("sample.txt")),
      /*create_directory=*/true, DownloadPathReservationTracker::OVERWRITE,
      PathValidationResult::PATH_NOT_WRITABLE,
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("sample.txt")));
  EXPECT_FALSE(base::PathExists(outside_dir));

  // Trailing `..` and root paths must fall back to a safe placeholder filename
  // rather than appending `..` or triggering `FilePath::Append` DCHECKs.
  for (const base::FilePath& unsafe_path :
       {default_download_path()
            .Append(FILE_PATH_LITERAL("sub"))
            .Append(FILE_PATH_LITERAL("..")),
        base::FilePath(FILE_PATH_LITERAL("/"))}) {
    ExpectContainmentReservation(
        unsafe_path, /*create_directory=*/false,
        DownloadPathReservationTracker::OVERWRITE,
        PathValidationResult::PATH_NOT_WRITABLE,
        GetPathInDownloadsDirectory(FILE_PATH_LITERAL("download")),
        default_download_path());
  }

  // Non-existent `containment_directory` must still enforce containment and not
  // create external directories.
  base::FilePath missing_containment =
      test_download_dir_.GetPath().Append(FILE_PATH_LITERAL("not_created_yet"));
  base::FilePath external_nested =
      outside_dir.Append(FILE_PATH_LITERAL("nested"));
  ExpectContainmentReservation(
      external_nested.Append(FILE_PATH_LITERAL("sample.txt")),
      /*create_directory=*/true, DownloadPathReservationTracker::OVERWRITE,
      PathValidationResult::PATH_NOT_WRITABLE,
      GetPathInDownloadsDirectory(FILE_PATH_LITERAL("sample.txt")),
      missing_containment);
  EXPECT_FALSE(base::PathExists(external_nested));
}

TEST_F(DownloadPathReservationTrackerTest,
       EnforceDownloadPathContainmentKillSwitchDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitFromCommandLine("", "EnforceDownloadPathContainment");

  base::ScopedTempDir external_dir;
  ASSERT_TRUE(external_dir.CreateUniqueTempDir());
  base::FilePath target_path =
      external_dir.GetPath().Append(FILE_PATH_LITERAL("legacy_resume.txt"));

  // Legacy behavior skips containment for resumed downloads when disabled.
  ExpectContainmentReservation(target_path, /*create_directory=*/false,
                               DownloadPathReservationTracker::OVERWRITE,
                               PathValidationResult::SUCCESS, target_path,
                               default_download_path());
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(DownloadPathReservationTrackerTest,
       ConfirmedPathOutsideDownloadsResumption) {
  std::unique_ptr<MockDownloadItem> item = CreateDownloadItem(1);
  EXPECT_CALL(*item, GetTargetDisposition())
      .WillRepeatedly(Return(DownloadItem::TARGET_DISPOSITION_PROMPT));

  base::ScopedTempDir external_dir;
  ASSERT_TRUE(external_dir.CreateUniqueTempDir());

  base::FilePath target_path =
      external_dir.GetPath().Append(FILE_PATH_LITERAL("payload.txt"));
  ASSERT_FALSE(IsPathInUse(target_path));

  base::FilePath reserved_path;
  PathValidationResult result = PathValidationResult::SUCCESS;
  DownloadPathReservationTracker::FilenameConflictAction conflict_action =
      DownloadPathReservationTracker::OVERWRITE;
  bool create_directory = false;
  CallGetReservedPath(item.get(), target_path, create_directory,
                      conflict_action, &reserved_path, &result);
  EXPECT_EQ(PathValidationResult::SUCCESS, result);
  EXPECT_EQ(target_path, reserved_path);

  SetDownloadItemState(item.get(), DownloadItem::COMPLETE);
}

TEST_F(DownloadPathReservationTrackerTest,
       ResumedPathOutsideDownloadsAfterRestart) {
  std::unique_ptr<MockDownloadItem> item = CreateDownloadItem(1);
  // Simulate a restart where TargetDisposition defaults to OVERWRITE,
  // but the download is recognized as resumed due to a non-zero interrupt
  // reason.
  EXPECT_CALL(*item, GetTargetDisposition())
      .WillRepeatedly(Return(DownloadItem::TARGET_DISPOSITION_OVERWRITE));
  EXPECT_CALL(*item, GetLastReason())
      .WillRepeatedly(Return(download::DOWNLOAD_INTERRUPT_REASON_CRASH));

  base::ScopedTempDir external_dir;
  ASSERT_TRUE(external_dir.CreateUniqueTempDir());

  base::FilePath target_path =
      external_dir.GetPath().Append(FILE_PATH_LITERAL("payload.txt"));
  ASSERT_FALSE(IsPathInUse(target_path));

  base::FilePath reserved_path;
  PathValidationResult result = PathValidationResult::SUCCESS;
  DownloadPathReservationTracker::FilenameConflictAction conflict_action =
      DownloadPathReservationTracker::OVERWRITE;
  bool create_directory = false;
  CallGetReservedPath(item.get(), target_path, create_directory,
                      conflict_action, &reserved_path, &result);
  EXPECT_EQ(PathValidationResult::SUCCESS, result);
  EXPECT_EQ(target_path, reserved_path);

  SetDownloadItemState(item.get(), DownloadItem::COMPLETE);
}

TEST_F(DownloadPathReservationTrackerTest,
       PathOutsideDownloadsButInsideContainment) {
  std::unique_ptr<MockDownloadItem> item = CreateDownloadItem(1);

  base::ScopedTempDir external_dir;
  ASSERT_TRUE(external_dir.CreateUniqueTempDir());

  base::FilePath target_path =
      external_dir.GetPath().Append(FILE_PATH_LITERAL("payload.txt"));
  ASSERT_FALSE(IsPathInUse(target_path));

  base::FilePath reserved_path;
  PathValidationResult result = PathValidationResult::SUCCESS;
  DownloadPathReservationTracker::FilenameConflictAction conflict_action =
      DownloadPathReservationTracker::OVERWRITE;
  bool create_directory = false;

  CallGetReservedPath(item.get(), target_path, create_directory,
                      conflict_action, &reserved_path, &result,
                      external_dir.GetPath());
  EXPECT_EQ(PathValidationResult::SUCCESS, result);
  EXPECT_EQ(target_path, reserved_path);

  SetDownloadItemState(item.get(), DownloadItem::COMPLETE);
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(DownloadPathReservationTrackerTest,
       AndroidPathOutsideDownloadsDirectory) {
  std::unique_ptr<MockDownloadItem> item = CreateDownloadItem(1);

  base::ScopedTempDir external_dir;
  ASSERT_TRUE(external_dir.CreateUniqueTempDir());

  base::FilePath target_path =
      external_dir.GetPath().Append(FILE_PATH_LITERAL("payload.txt"));
  ASSERT_FALSE(IsPathInUse(target_path));

  base::FilePath reserved_path;
  PathValidationResult result = PathValidationResult::SUCCESS;
  DownloadPathReservationTracker::FilenameConflictAction conflict_action =
      DownloadPathReservationTracker::OVERWRITE;
  bool create_directory = false;

  CallGetReservedPath(item.get(), target_path, create_directory,
                      conflict_action, &reserved_path, &result);
  EXPECT_EQ(PathValidationResult::SUCCESS, result);
  EXPECT_EQ(target_path, reserved_path);

  SetDownloadItemState(item.get(), DownloadItem::COMPLETE);
}
#endif

}  // namespace download
