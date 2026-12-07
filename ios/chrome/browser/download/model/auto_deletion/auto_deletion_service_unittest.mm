// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/model/auto_deletion/auto_deletion_service.h"

#import <array>
#import <string_view>
#import <vector>

#import "base/files/file.h"
#import "base/files/file_path.h"
#import "base/files/file_util.h"
#import "base/files/scoped_temp_dir.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/run_loop.h"
#import "base/task/thread_pool/thread_pool_instance.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/time/time.h"
#import "base/values.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/download/model/auto_deletion/auto_deletion_histograms.h"
#import "ios/chrome/browser/download/model/auto_deletion/auto_deletion_test_utils.h"
#import "ios/chrome/browser/download/model/auto_deletion/scheduled_file.h"
#import "ios/chrome/browser/download/model/auto_deletion/scheduler.h"
#import "ios/chrome/browser/download/model/download_directory_util.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_download_task.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"

namespace {

// Arbitrary URL.
const char kUrl[] = "https://example.test/";
// Arbitrary example file name.
const base::FilePath::CharType kDownloadFileName[] =
    FILE_PATH_LITERAL("file_download.pdf");
// Arbitrary file content.
const std::string kDownloadFileData = "file_download_data";

// Creates a FakeDownloadTask for testing.
std::unique_ptr<web::FakeDownloadTask> CreateTask(
    const base::FilePath& file_path) {
  auto task = std::make_unique<web::FakeDownloadTask>(GURL(kUrl), "test/test");
  NSData* data = [NSData dataWithBytes:kDownloadFileData.data()
                                length:kDownloadFileData.size()];
  task->Start(file_path);
  task->SetResponseData(std::move(data));
  task->SetGeneratedFileName(base::FilePath(kDownloadFileName));

  return task;
}

}  // namespace

namespace auto_deletion {

class AutoDeletionServiceTest : public PlatformTest {
 public:
  size_t GetNumberOfFilesScheduledForDeletion() const {
    return GetApplicationContext()
        ->GetLocalState()
        ->GetList(prefs::kDownloadAutoDeletionScheduledFiles)
        .size();
  }

 protected:
  AutoDeletionServiceTest() {
    auto_deletion_service_ =
        std::make_unique<AutoDeletionService>(local_state());
  }

  void SetUp() override {
    ASSERT_TRUE(scoped_temp_directory_.CreateUniqueTempDir());
    directory_ = scoped_temp_directory_.GetPath();
    test::SetDownloadsDirectoryForTesting(&directory_);
  }

  void TearDown() override {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    test::SetDownloadsDirectoryForTesting(nullptr);
    PlatformTest::TearDown();
  }

  PrefService* local_state() {
    return GetApplicationContext()->GetLocalState();
  }
  AutoDeletionService* service() { return auto_deletion_service_.get(); }
  const base::FilePath& directory() const { return directory_; }

 protected:
  base::test::TaskEnvironment task_environment_;

 private:
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<AutoDeletionService> auto_deletion_service_;
  base::ScopedTempDir scoped_temp_directory_;
  base::FilePath directory_;
};

// Tests that the auto deletion service successfully schedules one file for
// deletion.
TEST_F(AutoDeletionServiceTest, ScheduleOneFileForDeletion) {
  // Create web::DownloadTask & schedule download for auto deletion.
  std::unique_ptr<web::FakeDownloadTask> task = CreateTask(directory());
  service()->SetDownloadTask(task.get());
  service()->SetEnrollmentStatus(
      auto_deletion::DeletionEnrollmentStatus::kEnrolled);
  service()->SetDownloadPath(directory());

  task->SetState(web::DownloadTask::State::kComplete);
  // Wait until the ThreadPool finishes executing all its tasks.
  task_environment_.RunUntilIdle();

  // Check that the pref has one value.
  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 1u);
  service()->Reset();
}

TEST_F(AutoDeletionServiceTest,
       ScheduleOneFileForDeletionWhenFileLocationIsSetFirst) {
  // Create web::DownloadTask & schedule download for auto deletion.
  std::unique_ptr<web::FakeDownloadTask> task = CreateTask(directory());
  service()->SetDownloadTask(task.get());
  service()->SetDownloadPath(directory());
  service()->SetEnrollmentStatus(
      auto_deletion::DeletionEnrollmentStatus::kEnrolled);

  task->SetState(web::DownloadTask::State::kComplete);
  // Wait until the ThreadPool finishes executing all its tasks.
  task_environment_.RunUntilIdle();

  // Check that the pref has one value.
  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 1u);
  service()->Reset();
}

// Tests that the auto deletion service successfully schedules multiple file for
// deletion.
TEST_F(AutoDeletionServiceTest, ScheduleMultipleFilesForDeletion) {
  // Create multiple web::DownloadTask tasks.
  std::vector<std::unique_ptr<web::FakeDownloadTask>> tasks;
  for (int i = 0; i < 10; i++) {
    auto task = CreateTask(directory());
    tasks.push_back(std::move(task));
  }

  // Invoke the FileSchedule on all the `tasks`.
  for (const auto& task : tasks) {
    service()->SetDownloadTask(task.get());
    service()->SetDownloadPath(directory());
    service()->SetEnrollmentStatus(
        auto_deletion::DeletionEnrollmentStatus::kEnrolled);
    task->SetState(web::DownloadTask::State::kComplete);
    // Wait until the ThreadPool finishes executing all its tasks.
    task_environment_.RunUntilIdle();
    service()->Reset();
  }

  // Check that the pref has multiple values.
  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 10u);
}

TEST_F(AutoDeletionServiceTest, DeleteOneFileScheduledForDeletion) {
  // Create a Scheduler that contains no files that are ready for deletion.
  base::TimeDelta start_point_in_past = base::Days(20);
  size_t number_of_files = 10;
  Scheduler scheduler(local_state());
  PopulateSchedulerWithAutoDeletionSchedule(scheduler, start_point_in_past,
                                            number_of_files);
  ASSERT_EQ(GetNumberOfFilesScheduledForDeletion(), 10u);

  base::RunLoop run_loop;
  service()->RemoveScheduledFilesReadyForDeletion(run_loop.QuitClosure());

  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 10u);
  run_loop.Run();
  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 9u);
}

TEST_F(AutoDeletionServiceTest, DeleteMultipleFilesScheduledForDeletion) {
  // Create a Scheduler where half of the files are ready for deletion.
  base::TimeDelta start_point_in_past = base::Days(24);
  size_t number_of_files = 10;
  Scheduler scheduler(local_state());
  PopulateSchedulerWithAutoDeletionSchedule(scheduler, start_point_in_past,
                                            number_of_files);
  ASSERT_EQ(GetNumberOfFilesScheduledForDeletion(), 10u);

  base::RunLoop run_loop;
  service()->RemoveScheduledFilesReadyForDeletion(run_loop.QuitClosure());

  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 10u);
  run_loop.Run();
  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 5u);
}

TEST_F(AutoDeletionServiceTest, DeleteAllFilesScheduledForDeletion) {
  // Create a Scheduler that contains no files that are ready for deletion.
  base::TimeDelta start_point_in_past = base::Days(31);
  size_t number_of_files = 10;
  Scheduler scheduler(local_state());
  PopulateSchedulerWithAutoDeletionSchedule(scheduler, start_point_in_past,
                                            number_of_files);
  ASSERT_EQ(GetNumberOfFilesScheduledForDeletion(), 10u);

  base::RunLoop run_loop;
  service()->RemoveScheduledFilesReadyForDeletion(run_loop.QuitClosure());

  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 10u);
  run_loop.Run();
  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 0u);
}

// Tests that the auto deletion service untracks the scheduled file.
TEST_F(AutoDeletionServiceTest, UntrackScheduledFileWhenServiceIsDisabled) {
  // Create web::DownloadTask & schedule download for auto deletion.
  std::unique_ptr<web::FakeDownloadTask> task = CreateTask(directory());
  service()->SetDownloadTask(task.get());
  service()->SetDownloadPath(directory());
  service()->SetEnrollmentStatus(
      auto_deletion::DeletionEnrollmentStatus::kEnrolled);
  task->SetState(web::DownloadTask::State::kComplete);
  // Wait until the ThreadPool finishes executing all its tasks.
  task_environment_.RunUntilIdle();

  // This function is invoked when the Auto-deletion feature is disabled.
  service()->Clear();

  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 0u);
}

// Tests that the auto deletion service subscribes to the DownloadTask,
// schedules the file for deletion once the task is finished downloading, and
// remove itself from the task's observer list.
TEST_F(AutoDeletionServiceTest,
       DownloadTaskIsScheduledForDeletionOnceFinishedDownloading) {
  // Create web::DownloadTask.
  std::unique_ptr<web::FakeDownloadTask> task = CreateTask(directory());
  task->SetState(web::DownloadTask::State::kInProgress);
  service()->SetDownloadTask(task.get());
  service()->SetDownloadPath(directory());
  service()->SetEnrollmentStatus(
      auto_deletion::DeletionEnrollmentStatus::kEnrolled);
  ASSERT_EQ(GetNumberOfFilesScheduledForDeletion(), 0u);
  task->SetState(web::DownloadTask::State::kComplete);
  // Wait until the ThreadPool finishes executing all its tasks.
  task_environment_.RunUntilIdle();

  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 1u);
  service()->Reset();
}

// Tests that expired files whose names contain URL-reserved characters,
// percent sequences, spaces, colons, or non-ASCII characters are deleted from
// the downloads directory without URL parsing.
TEST_F(AutoDeletionServiceTest, DeleteFilesWithSpecialCharactersInFilename) {
  static constexpr auto kSpecialFilenames = std::to_array<std::string_view>({
      "report#1.pdf",
      "report?v=2.pdf",
      "100%_done.pdf",
      "file%20name.pdf",
      "file with spaces.pdf",
      "http:report.pdf",
      "notes:2026.pdf",
      "résumé_日本語.pdf",
  });
  const base::Time past_time = base::Time::Now() - base::Days(31);
  base::HistogramTester histogram_tester;

  // Create an unscheduled sibling file whose name matches the percent-decoded
  // form of "file%20name.pdf" with the same timestamp to verify "%20" is not
  // URL-decoded.
  const base::FilePath sibling_path = directory().Append("file name.pdf");
  ASSERT_TRUE(base::WriteFile(sibling_path, kDownloadFileData));
  ASSERT_TRUE(base::TouchFile(sibling_path, past_time, past_time));

  std::vector<base::FilePath> scheduled_paths;
  Scheduler scheduler(local_state());
  for (std::string_view filename : kSpecialFilenames) {
    base::FilePath file_path = directory().Append(filename);
    ASSERT_TRUE(base::WriteFile(file_path, kDownloadFileData));
    ASSERT_TRUE(base::TouchFile(file_path, past_time, past_time));
    base::File::Info info;
    ASSERT_TRUE(base::GetFileInfo(file_path, &info));
    // Schedule using a simulated previous app container path to verify that
    // resolution rebuilds the path under the current downloads directory
    // without URL parsing.
    base::FilePath old_container_path =
        base::FilePath("/old/container/Documents").Append(filename);
    scheduler.ScheduleFile(
        ScheduledFile(old_container_path, info.last_modified));
    scheduled_paths.push_back(file_path);
  }
  ASSERT_EQ(GetNumberOfFilesScheduledForDeletion(), kSpecialFilenames.size());

  base::RunLoop run_loop;
  service()->RemoveScheduledFilesReadyForDeletion(run_loop.QuitClosure());
  run_loop.Run();

  for (const base::FilePath& file_path : scheduled_paths) {
    EXPECT_FALSE(base::PathExists(file_path)) << file_path.value();
  }
  EXPECT_TRUE(base::PathExists(sibling_path));
  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 0u);
  histogram_tester.ExpectBucketCount(
      kAutoDeletionServiceActionsHistogram,
      AutoDeletionServiceActions::kScheduledFileRemovedFromDevice,
      kSpecialFilenames.size());
}

// Tests that a user-modified file is not deleted from disk, but its schedule
// entry is removed.
TEST_F(AutoDeletionServiceTest,
       ModifiedFileIsNotDeletedButRemovedFromSchedule) {
  const base::Time past_time = base::Time::Now() - base::Days(31);
  const base::FilePath file_path = directory().Append("modified#file.pdf");
  ASSERT_TRUE(base::WriteFile(file_path, kDownloadFileData));
  ASSERT_TRUE(base::TouchFile(file_path, past_time, past_time));
  base::File::Info info;
  ASSERT_TRUE(base::GetFileInfo(file_path, &info));

  Scheduler scheduler(local_state());
  scheduler.ScheduleFile(ScheduledFile(file_path, info.last_modified));
  ASSERT_EQ(GetNumberOfFilesScheduledForDeletion(), 1u);

  const base::Time modified_time = past_time + base::Minutes(5);
  ASSERT_TRUE(base::TouchFile(file_path, modified_time, modified_time));

  base::HistogramTester histogram_tester;
  base::RunLoop run_loop;
  service()->RemoveScheduledFilesReadyForDeletion(run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_TRUE(base::PathExists(file_path));
  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 0u);
  histogram_tester.ExpectBucketCount(
      kAutoDeletionServiceFileRemovalFailureHistogram,
      AutoDeletionServiceFileRemovalFailures::kLastModifiedTimestampMismatch,
      1);
}

// Tests that a transient deletion error retains the file's schedule entry so
// it can be deleted on a later run, while still removing permanently resolved
// entries from the same batch.
TEST_F(AutoDeletionServiceTest, TransientRemovalErrorRetainsScheduleEntry) {
  const base::Time past_time = base::Time::Now() - base::Days(31);
  const base::FilePath retained_path = directory().Append("retained#1.pdf");
  ASSERT_TRUE(base::WriteFile(retained_path, kDownloadFileData));
  ASSERT_TRUE(base::TouchFile(retained_path, past_time, past_time));
  base::File::Info info;
  ASSERT_TRUE(base::GetFileInfo(retained_path, &info));

  Scheduler scheduler(local_state());
  scheduler.ScheduleFile(
      ScheduledFile(directory().Append("missing.pdf"), past_time));
  scheduler.ScheduleFile(ScheduledFile(retained_path, info.last_modified));
  ASSERT_EQ(GetNumberOfFilesScheduledForDeletion(), 2u);

  // Remove write permission from the downloads directory so
  // `base::DeleteFile()` fails while `base::PathExists()` and
  // `base::GetFileInfo()` still succeed.
  base::ScopedClosureRunner restore_permissions(base::BindOnce(
      [](const base::FilePath& dir) {
        EXPECT_TRUE(base::SetPosixFilePermissions(dir, 0755));
      },
      directory()));
  ASSERT_TRUE(base::SetPosixFilePermissions(directory(), 0555));

  base::HistogramTester histogram_tester;
  {
    base::RunLoop run_loop;
    service()->RemoveScheduledFilesReadyForDeletion(run_loop.QuitClosure());
    run_loop.Run();
  }

  EXPECT_TRUE(base::PathExists(retained_path));
  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 1u);
  histogram_tester.ExpectBucketCount(
      kAutoDeletionServiceFileRemovalFailureHistogram,
      AutoDeletionServiceFileRemovalFailures::kFileDoesNotExist, 1);
  histogram_tester.ExpectBucketCount(
      kAutoDeletionServiceFileRemovalFailureHistogram,
      AutoDeletionServiceFileRemovalFailures::kGenericRemovalError, 1);

  restore_permissions.RunAndReset();
  {
    base::RunLoop run_loop;
    service()->RemoveScheduledFilesReadyForDeletion(run_loop.QuitClosure());
    run_loop.Run();
  }

  EXPECT_FALSE(base::PathExists(retained_path));
  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 0u);
  histogram_tester.ExpectBucketCount(
      kAutoDeletionServiceActionsHistogram,
      AutoDeletionServiceActions::kScheduledFileRemovedFromDevice, 1);
}

// Tests that expired entries with invalid paths are removed from the schedule
// with `kFileDoesNotExist` without modifying `directory()`.
TEST_F(AutoDeletionServiceTest, InvalidScheduledPathsAreRemovedFromSchedule) {
  static constexpr auto kInvalidPaths = std::to_array<std::string_view>({
      "",
      "/",
      ".",
      "..",
  });
  const base::Time past_time = base::Time::Now() - base::Days(31);
  const base::FilePath existing_file = directory().Append("existing.pdf");
  ASSERT_TRUE(base::WriteFile(existing_file, kDownloadFileData));

  Scheduler scheduler(local_state());
  for (std::string_view path : kInvalidPaths) {
    scheduler.ScheduleFile(ScheduledFile(base::FilePath(path), past_time));
  }
  ASSERT_EQ(GetNumberOfFilesScheduledForDeletion(), kInvalidPaths.size());

  base::HistogramTester histogram_tester;
  base::RunLoop run_loop;
  service()->RemoveScheduledFilesReadyForDeletion(run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_TRUE(base::DirectoryExists(directory()));
  EXPECT_TRUE(base::PathExists(existing_file));
  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 0u);
  histogram_tester.ExpectBucketCount(
      kAutoDeletionServiceFileRemovalFailureHistogram,
      AutoDeletionServiceFileRemovalFailures::kFileDoesNotExist,
      kInvalidPaths.size());
  histogram_tester.ExpectBucketCount(
      kAutoDeletionServiceActionsHistogram,
      AutoDeletionServiceActions::kScheduledFileRemovedFromDevice, 0);
}

}  // namespace auto_deletion
