// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/model/auto_deletion/auto_deletion_service.h"

#import <array>
#import <optional>
#import <string_view>
#import <vector>

#import "base/files/file.h"
#import "base/files/file_path.h"
#import "base/files/file_util.h"
#import "base/files/scoped_temp_dir.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/run_loop.h"
#import "base/task/sequenced_task_runner.h"
#import "base/task/thread_pool/thread_pool_instance.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/run_until.h"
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

  std::vector<std::string> GetScheduledFilePaths() const {
    std::vector<std::string> paths;
    const base::ListValue& scheduled_files =
        GetApplicationContext()->GetLocalState()->GetList(
            prefs::kDownloadAutoDeletionScheduledFiles);
    for (const base::Value& value : scheduled_files) {
      if (std::optional<std::string_view> path =
              value.GetDict().FindStr("path")) {
        paths.emplace_back(*path);
      }
    }
    return paths;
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

  // Flushes pending `ThreadPool` tasks and runs any resulting replies posted to
  // the main sequence.
  void FlushPendingTasks() {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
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
      task.get(), auto_deletion::DeletionEnrollmentStatus::kEnrolled);
  service()->SetDownloadPath(task.get(), directory());

  task->SetState(web::DownloadTask::State::kComplete);
  // Wait until the ThreadPool finishes executing all its tasks.
  task_environment_.RunUntilIdle();

  // Check that the pref has one value.
  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 1u);
}

TEST_F(AutoDeletionServiceTest,
       ScheduleOneFileForDeletionWhenFileLocationIsSetFirst) {
  // Create web::DownloadTask & schedule download for auto deletion.
  std::unique_ptr<web::FakeDownloadTask> task = CreateTask(directory());
  service()->SetDownloadTask(task.get());
  service()->SetDownloadPath(task.get(), directory());
  service()->SetEnrollmentStatus(
      task.get(), auto_deletion::DeletionEnrollmentStatus::kEnrolled);

  task->SetState(web::DownloadTask::State::kComplete);
  // Wait until the ThreadPool finishes executing all its tasks.
  task_environment_.RunUntilIdle();

  // Check that the pref has one value.
  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 1u);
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
    service()->SetDownloadPath(task.get(), directory());
    service()->SetEnrollmentStatus(
        task.get(), auto_deletion::DeletionEnrollmentStatus::kEnrolled);
    task->SetState(web::DownloadTask::State::kComplete);
    // Wait until the ThreadPool finishes executing all its tasks.
    task_environment_.RunUntilIdle();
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
  service()->SetDownloadPath(task.get(), directory());
  service()->SetEnrollmentStatus(
      task.get(), auto_deletion::DeletionEnrollmentStatus::kEnrolled);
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
  service()->SetDownloadPath(task.get(), directory());
  service()->SetEnrollmentStatus(
      task.get(), auto_deletion::DeletionEnrollmentStatus::kEnrolled);
  ASSERT_EQ(GetNumberOfFilesScheduledForDeletion(), 0u);
  task->SetState(web::DownloadTask::State::kComplete);
  // Wait until the ThreadPool finishes executing all its tasks.
  task_environment_.RunUntilIdle();

  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 1u);
}

// Regression test for cross-window confused-deputy enrollment
// (crbug.com/513018954): when two downloads overlap across tabs/windows, the
// first task is preserved, updates keyed to the dropped second task cannot
// enroll or overwrite the first task's file, and scheduling the first task
// frees the slot afterward.
TEST_F(AutoDeletionServiceTest,
       CrossWindowEnrollmentDoesNotMisattributeConsent) {
  const base::FilePath path_a =
      directory().Append(FILE_PATH_LITERAL("window_a_victim.pdf"));
  const base::FilePath path_b =
      directory().Append(FILE_PATH_LITERAL("window_b_attacker.bin"));
  const std::string data_a = "AAAA-victim-file-contents";
  const std::string data_b = "BBBB-attacker-file-contents";
  ASSERT_TRUE(base::WriteFile(path_a, data_a));
  ASSERT_TRUE(base::WriteFile(path_b, data_b));

  // Window A starts a download; AutoDeletionService tracks task A.
  auto task_a =
      std::make_unique<web::FakeDownloadTask>(GURL(kUrl), "application/pdf");
  task_a->Start(path_a);
  task_a->SetResponseData([NSData dataWithBytes:data_a.data()
                                         length:data_a.size()]);
  task_a->SetGeneratedFileName(path_a.BaseName());
  task_a->SetState(web::DownloadTask::State::kInProgress);
  service()->SetDownloadTask(task_a.get());

  // Window B starts a concurrent download; task B is dropped and task A stays
  // tracked.
  auto task_b = std::make_unique<web::FakeDownloadTask>(
      GURL("https://attacker.test/"), "application/octet-stream");
  task_b->Start(path_b);
  task_b->SetResponseData([NSData dataWithBytes:data_b.data()
                                         length:data_b.size()]);
  task_b->SetGeneratedFileName(path_b.BaseName());
  task_b->SetState(web::DownloadTask::State::kInProgress);
  service()->SetDownloadTask(task_b.get());
  EXPECT_TRUE(service()->IsTrackingTask(task_a.get()));
  EXPECT_FALSE(service()->IsTrackingTask(task_b.get()));

  // Task A finishes downloading and reports its final path while enrollment is
  // still undecided.
  task_a->SetState(web::DownloadTask::State::kComplete);
  service()->SetDownloadPath(task_a.get(), path_a);
  FlushPendingTasks();
  ASSERT_EQ(GetNumberOfFilesScheduledForDeletion(), 0u);

  // Path and enrollment updates for the dropped task B must be ignored and must
  // not schedule window A's file.
  service()->SetDownloadPath(task_b.get(), path_b);
  service()->SetEnrollmentStatus(
      task_b.get(), auto_deletion::DeletionEnrollmentStatus::kEnrolled);
  FlushPendingTasks();
  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 0u);
  EXPECT_TRUE(service()->IsTrackingTask(task_a.get()));

  // Enrolling the preserved task A schedules only window A's file and frees the
  // active slot once scheduling is posted.
  service()->SetEnrollmentStatus(
      task_a.get(), auto_deletion::DeletionEnrollmentStatus::kEnrolled);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetNumberOfFilesScheduledForDeletion() == 1u; }));

  std::vector<std::string> scheduled_paths = GetScheduledFilePaths();
  ASSERT_EQ(scheduled_paths.size(), 1u);
  EXPECT_EQ(scheduled_paths[0], path_a.AsUTF8Unsafe());
  EXPECT_NE(scheduled_paths[0], path_b.AsUTF8Unsafe());
  EXPECT_FALSE(service()->IsTrackingTask(task_a.get()));
}

// Tests that a dropped task setting its download path cannot schedule an
// enrolled first task with the dropped task's file path, and that once the
// first task is scheduled the slot is freed for future downloads.
TEST_F(AutoDeletionServiceTest,
       DroppedTaskPathDoesNotScheduleEnrolledFirstTask) {
  const base::FilePath first_path = directory().Append("first.pdf");
  const base::FilePath second_path = directory().Append("second.pdf");
  ASSERT_TRUE(base::WriteFile(first_path, "first_data"));
  ASSERT_TRUE(base::WriteFile(second_path, "second_data"));

  std::unique_ptr<web::FakeDownloadTask> first_task = CreateTask(first_path);
  std::unique_ptr<web::FakeDownloadTask> second_task = CreateTask(second_path);

  service()->SetDownloadTask(first_task.get());
  service()->SetDownloadTask(second_task.get());
  service()->SetEnrollmentStatus(
      first_task.get(), auto_deletion::DeletionEnrollmentStatus::kEnrolled);
  first_task->SetState(web::DownloadTask::State::kComplete);

  // Dropped second task finishes moving first; must not schedule `second_path`.
  service()->SetDownloadPath(second_task.get(), second_path);
  FlushPendingTasks();
  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 0u);

  // First task reports its own path; schedules `first_path` and frees the slot.
  service()->SetDownloadPath(first_task.get(), first_path);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetNumberOfFilesScheduledForDeletion() == 1u; }));

  std::vector<std::string> scheduled_paths = GetScheduledFilePaths();
  ASSERT_EQ(scheduled_paths.size(), 1u);
  EXPECT_EQ(scheduled_paths[0], first_path.AsUTF8Unsafe());
  EXPECT_FALSE(service()->IsTrackingTask(first_task.get()));

  // A subsequent path update from `second_task` still does nothing, while a
  // brand-new download can now be tracked.
  service()->SetDownloadPath(second_task.get(), second_path);
  FlushPendingTasks();
  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 1u);

  std::unique_ptr<web::FakeDownloadTask> third_task = CreateTask(second_path);
  service()->SetDownloadTask(third_task.get());
  EXPECT_TRUE(service()->IsTrackingTask(third_task.get()));
}

// Tests that rejecting enrollment clears the tracked task so subsequent
// downloads can be tracked.
TEST_F(AutoDeletionServiceTest,
       RejectingEnrollmentClearsActiveTaskForNextDownload) {
  std::unique_ptr<web::FakeDownloadTask> first_task = CreateTask(directory());
  std::unique_ptr<web::FakeDownloadTask> second_task = CreateTask(directory());

  service()->SetDownloadTask(first_task.get());
  service()->SetEnrollmentStatus(
      first_task.get(), auto_deletion::DeletionEnrollmentStatus::kNotEnrolled);
  EXPECT_FALSE(service()->IsTrackingTask(first_task.get()));
  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 0u);

  service()->SetDownloadTask(second_task.get());
  EXPECT_TRUE(service()->IsTrackingTask(second_task.get()));
}

// Tests that cancelled and non-resumable failed tasks are not scheduled and
// clear the active slot.
TEST_F(AutoDeletionServiceTest,
       CancelledAndUnresumableFailedTasksClearActiveTaskWithoutScheduling) {
  std::unique_ptr<web::FakeDownloadTask> cancelled_task =
      CreateTask(directory());
  service()->SetDownloadTask(cancelled_task.get());
  service()->SetEnrollmentStatus(
      cancelled_task.get(), auto_deletion::DeletionEnrollmentStatus::kEnrolled);
  service()->SetDownloadPath(cancelled_task.get(), directory());
  cancelled_task->SetState(web::DownloadTask::State::kCancelled);
  FlushPendingTasks();

  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 0u);
  EXPECT_FALSE(service()->IsTrackingTask(cancelled_task.get()));

  std::unique_ptr<web::FakeDownloadTask> failed_task = CreateTask(directory());
  service()->SetDownloadTask(failed_task.get());
  service()->SetEnrollmentStatus(
      failed_task.get(), auto_deletion::DeletionEnrollmentStatus::kEnrolled);
  service()->SetDownloadPath(failed_task.get(), directory());
  failed_task->SetState(web::DownloadTask::State::kFailedNotResumable);
  FlushPendingTasks();

  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 0u);
  EXPECT_FALSE(service()->IsTrackingTask(failed_task.get()));
}

// Tests that SetDownloadTask() ignores tasks that are already cancelled or in
// a non-resumable failed state so they cannot wedge the active slot.
TEST_F(AutoDeletionServiceTest,
       CancelledAndUnresumableFailedTasksAreIgnoredOnSetDownloadTask) {
  std::unique_ptr<web::FakeDownloadTask> cancelled_task =
      CreateTask(directory());
  cancelled_task->SetState(web::DownloadTask::State::kCancelled);
  service()->SetDownloadTask(cancelled_task.get());
  EXPECT_FALSE(service()->IsTrackingTask(cancelled_task.get()));

  std::unique_ptr<web::FakeDownloadTask> failed_task = CreateTask(directory());
  failed_task->SetState(web::DownloadTask::State::kFailedNotResumable);
  service()->SetDownloadTask(failed_task.get());
  EXPECT_FALSE(service()->IsTrackingTask(failed_task.get()));

  // Subsequent active downloads can still claim the slot.
  std::unique_ptr<web::FakeDownloadTask> next_task = CreateTask(directory());
  service()->SetDownloadTask(next_task.get());
  EXPECT_TRUE(service()->IsTrackingTask(next_task.get()));
}

// Tests that a resumable failed task stays tracked and is scheduled if it
// later completes.
TEST_F(AutoDeletionServiceTest,
       ResumableFailedTaskRemainsTrackedUntilComplete) {
  std::unique_ptr<web::FakeDownloadTask> task = CreateTask(directory());
  service()->SetDownloadTask(task.get());
  service()->SetEnrollmentStatus(
      task.get(), auto_deletion::DeletionEnrollmentStatus::kEnrolled);
  service()->SetDownloadPath(task.get(), directory());

  task->SetState(web::DownloadTask::State::kFailed);
  FlushPendingTasks();
  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 0u);
  EXPECT_TRUE(service()->IsTrackingTask(task.get()));

  task->SetState(web::DownloadTask::State::kComplete);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetNumberOfFilesScheduledForDeletion() == 1u; }));
}

// Tests that registering an already-complete task and immediately forwarding
// its confirmed post-move path does not schedule while enrollment is undecided,
// and schedules one file and clears the active slot once enrolled.
TEST_F(AutoDeletionServiceTest,
       AlreadyCompleteTaskSchedulesWhenPathForwardedBeforeEnrollment) {
  const base::FilePath path = directory().Append("already_moved.pdf");
  ASSERT_TRUE(base::WriteFile(path, kDownloadFileData));

  std::unique_ptr<web::FakeDownloadTask> completed_task = CreateTask(path);
  completed_task->SetState(web::DownloadTask::State::kComplete);

  service()->SetDownloadTask(completed_task.get());
  EXPECT_TRUE(service()->IsTrackingTask(completed_task.get()));

  service()->SetDownloadPath(completed_task.get(), path);
  FlushPendingTasks();
  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 0u);
  EXPECT_TRUE(service()->IsTrackingTask(completed_task.get()));

  service()->SetEnrollmentStatus(
      completed_task.get(), auto_deletion::DeletionEnrollmentStatus::kEnrolled);
  FlushPendingTasks();

  std::vector<std::string> scheduled_paths = GetScheduledFilePaths();
  ASSERT_EQ(scheduled_paths.size(), 1u);
  EXPECT_EQ(scheduled_paths[0], path.AsUTF8Unsafe());
  EXPECT_FALSE(service()->IsTrackingTask(completed_task.get()));

  // Subsequent downloads can claim the slot once scheduling is posted.
  std::unique_ptr<web::FakeDownloadTask> next_task = CreateTask(directory());
  service()->SetDownloadTask(next_task.get());
  EXPECT_TRUE(service()->IsTrackingTask(next_task.get()));
}

// Tests that registering an already-complete task whose file move is still in
// flight waits after enrollment until `SetDownloadPath()` arrives, then
// schedules one file and clears the active slot.
TEST_F(AutoDeletionServiceTest,
       AlreadyCompleteTaskSchedulesWhenEnrolledBeforePathArrives) {
  const base::FilePath path = directory().Append("move_in_flight.pdf");
  ASSERT_TRUE(base::WriteFile(path, kDownloadFileData));

  std::unique_ptr<web::FakeDownloadTask> completed_task = CreateTask(path);
  completed_task->SetState(web::DownloadTask::State::kComplete);

  service()->SetDownloadTask(completed_task.get());
  EXPECT_TRUE(service()->IsTrackingTask(completed_task.get()));

  service()->SetEnrollmentStatus(
      completed_task.get(), auto_deletion::DeletionEnrollmentStatus::kEnrolled);
  FlushPendingTasks();
  EXPECT_EQ(GetNumberOfFilesScheduledForDeletion(), 0u);
  EXPECT_TRUE(service()->IsTrackingTask(completed_task.get()));

  service()->SetDownloadPath(completed_task.get(), path);
  FlushPendingTasks();

  std::vector<std::string> scheduled_paths = GetScheduledFilePaths();
  ASSERT_EQ(scheduled_paths.size(), 1u);
  EXPECT_EQ(scheduled_paths[0], path.AsUTF8Unsafe());
  EXPECT_FALSE(service()->IsTrackingTask(completed_task.get()));

  // Subsequent downloads can claim the slot once scheduling is posted.
  std::unique_ptr<web::FakeDownloadTask> next_task = CreateTask(directory());
  service()->SetDownloadTask(next_task.get());
  EXPECT_TRUE(service()->IsTrackingTask(next_task.get()));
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
