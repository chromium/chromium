// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/component_updater/mei_preload_component_installer.h"

#include <memory>
#include <string_view>

#include "base/base_paths.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/values.h"
#include "base/version.h"
#include "chrome/browser/media/media_engagement_preloaded_list.h"
#include "components/component_updater/component_installer.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace component_updater {

namespace {

constexpr base::FilePath::CharType kPreloadedDataFileName[] =
    FILE_PATH_LITERAL("preloaded_data.pb");

base::FilePath GetGeneratedPreloadTestFile(std::string_view filename) {
  return base::PathService::CheckedGet(base::DIR_GEN_TEST_DATA_ROOT)
      .Append(FILE_PATH_LITERAL("chrome/test/data/media/engagement/preload"))
      .AppendASCII(filename);
}

}  // namespace

class MediaEngagementPreloadComponentInstallerPolicyTest
    : public ::testing::Test {
 public:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    preloaded_list_ = std::make_unique<MediaEngagementPreloadedList>();
  }

  void TearDown() override { WaitForPendingLoads(); }

 protected:
  base::FilePath CreateInstallDirWithTestFile(std::string_view test_filename) {
    base::FilePath dir;
    EXPECT_TRUE(base::CreateTemporaryDirInDir(
        temp_dir_.GetPath(), FILE_PATH_LITERAL("mei_preload_"), &dir));
    EXPECT_TRUE(base::CopyFile(GetGeneratedPreloadTestFile(test_filename),
                               dir.Append(kPreloadedDataFileName)));
    return dir;
  }

  void NotifyComponentReady(
      MediaEngagementPreloadComponentInstallerPolicy* policy,
      const base::Version& version,
      const base::FilePath& install_dir) {
    static_cast<ComponentInstallerPolicy*>(policy)->ComponentReady(
        version, install_dir, base::DictValue());
  }

  // Flushes all queued ThreadPool parse tasks (which post their replies to the
  // current sequence before completing) and then runs all queued replies on
  // the current sequence.
  void WaitForPendingLoads() {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  base::ScopedTempDir temp_dir_;
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<MediaEngagementPreloadedList> preloaded_list_;
};

TEST_F(MediaEngagementPreloadComponentInstallerPolicyTest,
       ComponentReadyUpdatesListOnCallingSequence) {
  const url::Origin preloaded_origin =
      url::Origin::Create(GURL("https://example.com"));
  const url::Origin non_preloaded_origin =
      url::Origin::Create(GURL("https://example.org"));

  base::FilePath dir_v1 = CreateInstallDirWithTestFile("test.pb");
  ASSERT_FALSE(preloaded_list_->loaded());

  base::RunLoop load_loop;
  bool loaded_when_closure_ran = false;
  bool origin_present_when_closure_ran = false;
  MediaEngagementPreloadComponentInstallerPolicy policy(
      preloaded_list_->GetWeakPtr(), base::BindLambdaForTesting([&]() {
        loaded_when_closure_ran = preloaded_list_->loaded();
        origin_present_when_closure_ran =
            preloaded_list_->CheckOriginIsPresent(preloaded_origin);
        load_loop.Quit();
      }));
  NotifyComponentReady(&policy, base::Version("1.0.0.1"), dir_v1);

  // Flush ThreadPool tasks without pumping the calling sequence: background
  // parsing must not mutate the list off-sequence.
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_FALSE(preloaded_list_->loaded());
  EXPECT_FALSE(preloaded_list_->CheckOriginIsPresent(preloaded_origin));

  // Pumping the calling sequence applies the parsed data before invoking the
  // completion closure.
  load_loop.Run();
  EXPECT_TRUE(loaded_when_closure_ran);
  EXPECT_TRUE(origin_present_when_closure_ran);
  EXPECT_TRUE(preloaded_list_->loaded());
  EXPECT_FALSE(preloaded_list_->empty());
  EXPECT_TRUE(preloaded_list_->CheckOriginIsPresent(preloaded_origin));
  EXPECT_FALSE(preloaded_list_->CheckOriginIsPresent(non_preloaded_origin));
}

TEST_F(MediaEngagementPreloadComponentInstallerPolicyTest,
       ComponentUpdateReplacesListOnCallingSequence) {
  const url::Origin preloaded_origin =
      url::Origin::Create(GURL("https://example.com"));
  const url::Origin non_preloaded_origin =
      url::Origin::Create(GURL("https://example.org"));

  base::FilePath dir_v1 = CreateInstallDirWithTestFile("test.pb");
  base::FilePath dir_v2 = CreateInstallDirWithTestFile("empty.pb");

  base::RunLoop initial_load_loop;
  MediaEngagementPreloadComponentInstallerPolicy policy(
      preloaded_list_->GetWeakPtr(), initial_load_loop.QuitClosure());

  // Initial load of v1.
  NotifyComponentReady(&policy, base::Version("1.0.0.1"), dir_v1);
  initial_load_loop.Run();

  ASSERT_TRUE(preloaded_list_->loaded());
  ASSERT_FALSE(preloaded_list_->empty());
  EXPECT_TRUE(preloaded_list_->CheckOriginIsPresent(preloaded_origin));
  EXPECT_FALSE(preloaded_list_->CheckOriginIsPresent(non_preloaded_origin));

  // Trigger a component replacement with v2 (empty list). Flush background
  // ThreadPool tasks without pumping the calling sequence: the background
  // worker must not replace the list off-sequence, so v1 remains active until
  // the calling sequence processes the reply.
  NotifyComponentReady(&policy, base::Version("1.0.0.2"), dir_v2);
  base::ThreadPoolInstance::Get()->FlushForTesting();

  EXPECT_FALSE(preloaded_list_->empty());
  EXPECT_TRUE(preloaded_list_->CheckOriginIsPresent(preloaded_origin));

  // Pumping the calling sequence applies the replacement safely on sequence.
  WaitForPendingLoads();

  EXPECT_TRUE(preloaded_list_->loaded());
  EXPECT_TRUE(preloaded_list_->empty());
  EXPECT_FALSE(preloaded_list_->CheckOriginIsPresent(preloaded_origin));
}

TEST_F(MediaEngagementPreloadComponentInstallerPolicyTest,
       BackToBackComponentUpdatesApplyInOrder) {
  const url::Origin preloaded_origin =
      url::Origin::Create(GURL("https://example.com"));

  base::FilePath populated_dir = CreateInstallDirWithTestFile("test.pb");
  base::FilePath empty_dir = CreateInstallDirWithTestFile("empty.pb");

  MediaEngagementPreloadComponentInstallerPolicy policy(
      preloaded_list_->GetWeakPtr(), base::NullCallback());

  // Queue populated then empty: empty must win.
  NotifyComponentReady(&policy, base::Version("1.0.0.1"), populated_dir);
  NotifyComponentReady(&policy, base::Version("1.0.0.2"), empty_dir);
  WaitForPendingLoads();

  EXPECT_TRUE(preloaded_list_->loaded());
  EXPECT_TRUE(preloaded_list_->empty());
  EXPECT_FALSE(preloaded_list_->CheckOriginIsPresent(preloaded_origin));

  // Queue empty then populated: populated must win.
  NotifyComponentReady(&policy, base::Version("1.0.0.3"), empty_dir);
  NotifyComponentReady(&policy, base::Version("1.0.0.4"), populated_dir);
  WaitForPendingLoads();

  EXPECT_TRUE(preloaded_list_->loaded());
  EXPECT_FALSE(preloaded_list_->empty());
  EXPECT_TRUE(preloaded_list_->CheckOriginIsPresent(preloaded_origin));
}

TEST_F(MediaEngagementPreloadComponentInstallerPolicyTest,
       InvalidComponentUpdatePreservesExistingListAndRunsCallback) {
  const url::Origin preloaded_origin =
      url::Origin::Create(GURL("https://example.com"));

  base::FilePath valid_dir = CreateInstallDirWithTestFile("test.pb");
  base::FilePath bad_dir = CreateInstallDirWithTestFile("bad_format.pb");

  {
    MediaEngagementPreloadComponentInstallerPolicy policy(
        preloaded_list_->GetWeakPtr(), base::NullCallback());
    NotifyComponentReady(&policy, base::Version("1.0.0.1"), valid_dir);
    WaitForPendingLoads();
    ASSERT_TRUE(preloaded_list_->loaded());
    ASSERT_TRUE(preloaded_list_->CheckOriginIsPresent(preloaded_origin));
  }

  // Updating with a malformed protobuf must preserve the previously loaded data
  // while still invoking the completion closure.
  base::RunLoop load_loop;
  MediaEngagementPreloadComponentInstallerPolicy policy(
      preloaded_list_->GetWeakPtr(), load_loop.QuitClosure());
  NotifyComponentReady(&policy, base::Version("1.0.0.2"), bad_dir);
  load_loop.Run();

  EXPECT_TRUE(preloaded_list_->loaded());
  EXPECT_FALSE(preloaded_list_->empty());
  EXPECT_TRUE(preloaded_list_->CheckOriginIsPresent(preloaded_origin));
}

TEST_F(MediaEngagementPreloadComponentInstallerPolicyTest,
       DestroyedListBeforeReplyDoesNotCrashAndRunsCallback) {
  base::FilePath dir_v1 = CreateInstallDirWithTestFile("test.pb");

  base::RunLoop load_loop;
  bool closure_ran = false;
  MediaEngagementPreloadComponentInstallerPolicy policy(
      preloaded_list_->GetWeakPtr(), base::BindLambdaForTesting([&]() {
        closure_ran = true;
        load_loop.Quit();
      }));
  NotifyComponentReady(&policy, base::Version("1.0.0.1"), dir_v1);

  // Flush ThreadPool parsing without pumping the calling sequence, then destroy
  // the target list before the reply runs.
  base::ThreadPoolInstance::Get()->FlushForTesting();
  preloaded_list_.reset();

  // Pumping the calling sequence must not crash and must still invoke the
  // completion closure.
  load_loop.Run();
  EXPECT_TRUE(closure_ran);
}

}  // namespace component_updater
