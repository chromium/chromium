// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/model/auto_deletion/scheduler.h"

#import <vector>

#import "base/files/file_path.h"
#import "base/time/time.h"
#import "base/values.h"
#import "components/prefs/pref_service.h"
#import "components/prefs/scoped_user_pref_update.h"
#import "ios/chrome/browser/download/model/auto_deletion/auto_deletion_test_utils.h"
#import "ios/chrome/browser/download/model/auto_deletion/scheduled_file.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "testing/platform_test.h"

namespace auto_deletion {

class SchedulerTest : public PlatformTest {
 protected:
  SchedulerTest() = default;

  PrefService* local_state() {
    return GetApplicationContext()->GetLocalState();
  }

  const base::ListValue& scheduled_files() {
    return local_state()->GetList(prefs::kDownloadAutoDeletionScheduledFiles);
  }

 private:
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
};

// Tests that files that are scheduled less than 30 days ago will not be
// identified for deletion.
TEST_F(SchedulerTest, IdentifyNoFilesForDeletion) {
  base::TimeDelta start_point_in_past = base::Days(0);
  size_t number_of_files = 10;
  auto_deletion::Scheduler scheduler(local_state());
  PopulateSchedulerWithAutoDeletionSchedule(scheduler, start_point_in_past,
                                            number_of_files);

  std::vector<ScheduledFile> files_for_deletion =
      scheduler.IdentifyExpiredFiles(base::Time::Now());

  EXPECT_EQ(files_for_deletion.size(), 0u);
}

// Tests that files that are scheduled earlier than 30 days ago will not be
// identified for deletion.
TEST_F(SchedulerTest, IdentifyEveryFileForDeletion) {
  base::TimeDelta start_point_in_past = base::Days(30);
  size_t number_of_files = 10;
  auto_deletion::Scheduler scheduler(local_state());
  PopulateSchedulerWithAutoDeletionSchedule(scheduler, start_point_in_past,
                                            number_of_files);

  std::vector<ScheduledFile> files_for_deletion =
      scheduler.IdentifyExpiredFiles(base::Time::Now());

  EXPECT_EQ(files_for_deletion.size(), 10u);
}

// Tests that `RemoveExpiredFiles()` erases only the specified entries and
// retains all other entries.
TEST_F(SchedulerTest, RemoveExpiredFilesRemovesOnlySpecifiedFiles) {
  const base::Time now = base::Time::Now();
  const ScheduledFile file1(base::FilePath("file1.pdf"), now - base::Days(35));
  const ScheduledFile file2(base::FilePath("file2.pdf"), now - base::Days(33));
  const ScheduledFile file3(base::FilePath("file3.pdf"), now - base::Days(31));

  Scheduler scheduler(local_state());
  scheduler.ScheduleFile(file1);
  scheduler.ScheduleFile(file2);
  scheduler.ScheduleFile(file3);
  ASSERT_EQ(scheduled_files().size(), 3u);

  scheduler.RemoveExpiredFiles({file1, file3});

  EXPECT_EQ(scheduled_files().size(), 1u);
  std::vector<ScheduledFile> remaining = scheduler.IdentifyExpiredFiles(now);
  ASSERT_EQ(remaining.size(), 1u);
  EXPECT_EQ(remaining[0], file2);
}

// Tests that `RemoveExpiredFiles()` cleans up malformed pref entries alongside
// the specified files while preserving remaining valid entries.
TEST_F(SchedulerTest, RemoveExpiredFilesRemovesMalformedEntries) {
  const base::Time now = base::Time::Now();
  const ScheduledFile file1(base::FilePath("file1.pdf"), now - base::Days(35));
  const ScheduledFile file2(base::FilePath("file2.pdf"), now - base::Days(32));

  {
    ScopedListPrefUpdate update(local_state(),
                                prefs::kDownloadAutoDeletionScheduledFiles);
    update->Append("not_a_dict");
    update->Append(base::DictValue().Set("only_key", "missing_time_and_path"));
  }
  Scheduler scheduler(local_state());
  scheduler.ScheduleFile(file1);
  scheduler.ScheduleFile(file2);
  ASSERT_EQ(scheduled_files().size(), 4u);

  scheduler.RemoveExpiredFiles({file1});

  EXPECT_EQ(scheduled_files().size(), 1u);
  std::vector<ScheduledFile> remaining = scheduler.IdentifyExpiredFiles(now);
  ASSERT_EQ(remaining.size(), 1u);
  EXPECT_EQ(remaining[0], file2);
}

}  // namespace auto_deletion
