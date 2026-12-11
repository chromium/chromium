// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/file_system_access/file_system_access_directory_handle_impl.h"

#include <iterator>
#include <optional>
#include <string>
#include <tuple>

#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_locale.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "components/services/storage/public/cpp/buckets/bucket_locator.h"
#include "content/browser/blob_storage/chrome_blob_storage_context.h"
#include "content/browser/file_system_access/features.h"
#include "content/browser/file_system_access/file_system_access_lock_manager.h"
#include "content/browser/file_system_access/fixed_file_system_access_permission_grant.h"
#include "content/browser/file_system_access/mock_file_system_access_permission_context.h"
#include "content/browser/file_system_access/mock_file_system_access_permission_grant.h"
#include "content/public/browser/file_system_access_permission_context.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "storage/browser/file_system/external_mount_points.h"
#include "storage/browser/quota/quota_manager_proxy.h"
#include "storage/browser/test/async_file_test_helper.h"
#include "storage/browser/test/test_file_system_context.h"
#include "storage/common/file_system/file_system_types.h"
#include "storage/common/file_system/file_system_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/blob/serialized_blob.mojom.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_file_handle.mojom.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/test/android/content_uri_test_utils.h"
#endif

#if BUILDFLAG(IS_POSIX)
#include <unistd.h>
#endif

namespace content {
namespace {
using storage::FileSystemURL;
using testing::_;
using HandleType = FileSystemAccessPermissionContext::HandleType;
using SensitiveEntryResult =
    FileSystemAccessPermissionContext::SensitiveEntryResult;
using AccessTrigger = FileSystemAccessPermissionContext::AccessTrigger;
using LockType = FileSystemAccessLockManager::LockType;
using blink::mojom::PermissionStatus;

// A matcher to check if a `RequestPermission()` call is successful and
// returns the expected permission status.
MATCHER_P(IsOkAndPermissionStatus, status, "") {
  if (arg.first->status != blink::mojom::FileSystemAccessStatus::kOk) {
    *result_listener << "FileSystemAccessStatus is " << arg.first->status;
    return false;
  }
  if (arg.second != status) {
    *result_listener << "PermissionStatus is " << arg.second;
    return false;
  }
  return true;
}
struct WriteModeTestParams {
  const char* test_name_suffix;
  bool is_feature_enabled;
};

constexpr WriteModeTestParams kTestParams[] = {
    {"WriteModeDisabled", false},
    {"WriteModeEnabled", true},
};

// A test implementation of FileSystemAccessDirectoryEntriesListener interface.
class TestFileSystemAccessDirectoryEntriesListener
    : public blink::mojom::FileSystemAccessDirectoryEntriesListener {
 public:
  TestFileSystemAccessDirectoryEntriesListener(
      std::vector<blink::mojom::FileSystemAccessEntryPtr>* entries,
      blink::mojom::FileSystemAccessErrorPtr* final_result,
      base::OnceClosure done)
      : entries_(entries),
        final_result_(final_result),
        done_(std::move(done)) {}

  void DidReadDirectory(
      blink::mojom::FileSystemAccessErrorPtr result,
      std::vector<blink::mojom::FileSystemAccessEntryPtr> entries,
      bool has_more_entries) override {
    entries_->insert(entries_->end(), std::make_move_iterator(entries.begin()),
                     std::make_move_iterator(entries.end()));
    if (has_more_entries) {
      EXPECT_EQ(result->status, blink::mojom::FileSystemAccessStatus::kOk);
    } else {
      *final_result_ = std::move(result);
      std::move(done_).Run();
    }
  }

 private:
  raw_ptr<std::vector<blink::mojom::FileSystemAccessEntryPtr>> entries_ =
      nullptr;
  raw_ptr<blink::mojom::FileSystemAccessErrorPtr> final_result_ = nullptr;
  base::OnceClosure done_;
};
}  // namespace

// Base class for FileSystemAccessDirectoryHandleImpl unit tests.
class FileSystemAccessDirectoryHandleImplTestBase : public testing::Test {
 public:
  FileSystemAccessDirectoryHandleImplTestBase()
      : task_environment_(base::test::TaskEnvironment::MainThreadType::IO) {}

  void SetUp() override {
    ASSERT_TRUE(dir_.CreateUniqueTempDir());

    file_system_context_ = storage::CreateFileSystemContextForTesting(
        /*quota_manager_proxy=*/nullptr, dir_.GetPath());

    chrome_blob_context_ = base::MakeRefCounted<ChromeBlobStorageContext>();
    chrome_blob_context_->InitializeOnIOThread(base::FilePath(),
                                               base::FilePath(), nullptr);

    manager_ = base::MakeRefCounted<FileSystemAccessManagerImpl>(
        file_system_context_, chrome_blob_context_, &permission_context_,
        /*off_the_record=*/false);

    auto url = manager_->CreateFileSystemURLFromPath(PathInfo(dir_.GetPath()));
    handle_ = std::make_unique<FileSystemAccessDirectoryHandleImpl>(
        manager_.get(), kBindingContext, url,
        FileSystemAccessManagerImpl::SharedHandleState(allow_grant_,
                                                       allow_grant_));
    denied_handle_ = std::make_unique<FileSystemAccessDirectoryHandleImpl>(
        manager_.get(), kBindingContext, url,
        FileSystemAccessManagerImpl::SharedHandleState(deny_grant_,
                                                       deny_grant_));

    EXPECT_CALL(permission_context_, IsFileTypeDangerous_(_))
        .WillRepeatedly(testing::Return(false));
  }

  void TearDown() override {
    manager_.reset();
    task_environment_.RunUntilIdle();
  }

  std::unique_ptr<FileSystemAccessDirectoryHandleImpl> GetHandleWithPermissions(
      const base::FilePath& path,
      bool read,
      bool write,
      const std::optional<storage::BucketLocator> url_bucket_override =
          std::nullopt) {
    auto url = manager_->CreateFileSystemURLFromPath(PathInfo(path));
    if (url_bucket_override.has_value()) {
      url.SetBucket(url_bucket_override.value());
    }
    auto handle = std::make_unique<FileSystemAccessDirectoryHandleImpl>(
        manager_.get(), kBindingContext, url,
        FileSystemAccessManagerImpl::SharedHandleState(
            /*read_grant=*/read ? allow_grant_ : deny_grant_,
            /*write_grant=*/write ? allow_grant_ : deny_grant_));
    return handle;
  }

  scoped_refptr<FileSystemAccessLockManager::LockHandle> TakeLockSync(
      const FileSystemAccessManagerImpl::BindingContext binding_context,
      const storage::FileSystemURL& url,
      FileSystemAccessLockManager::LockType lock_type) {
    base::test::TestFuture<
        scoped_refptr<FileSystemAccessLockManager::LockHandle>>
        future;
    manager_->TakeLock(binding_context, url, lock_type, future.GetCallback());
    return future.Take();
  }

 protected:
  const GURL test_src_url_ = GURL("http://example.com/foo");
  const blink::StorageKey test_src_storage_key_ =
      blink::StorageKey::CreateFromStringForTesting("http://example.com/foo");
  const FileSystemAccessManagerImpl::BindingContext kBindingContext = {
      test_src_storage_key_, test_src_url_, /*worker_process_id=*/1,
      /*is_third_party_context=*/false};

  BrowserTaskEnvironment task_environment_;

  base::ScopedTempDir dir_;
  scoped_refptr<storage::FileSystemContext> file_system_context_;
  scoped_refptr<ChromeBlobStorageContext> chrome_blob_context_;
  scoped_refptr<FileSystemAccessManagerImpl> manager_;
  testing::StrictMock<MockFileSystemAccessPermissionContext>
      permission_context_;

  scoped_refptr<FixedFileSystemAccessPermissionGrant> allow_grant_ =
      base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
          FixedFileSystemAccessPermissionGrant::PermissionStatus::GRANTED,
          PathInfo());
  scoped_refptr<FixedFileSystemAccessPermissionGrant> deny_grant_ =
      base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
          FixedFileSystemAccessPermissionGrant::PermissionStatus::DENIED,
          PathInfo());
  std::unique_ptr<FileSystemAccessDirectoryHandleImpl> handle_;
  std::unique_ptr<FileSystemAccessDirectoryHandleImpl> denied_handle_;
};

// Base class for permission-related FileSystemAccessDirectoryHandleImpl unit
// tests.
class FileSystemAccessDirectoryHandleImplPermissionTestBase
    : public FileSystemAccessDirectoryHandleImplTestBase {
 public:
  void SetUp() override {
    FileSystemAccessDirectoryHandleImplTestBase::SetUp();
    mock_read_grant_ = base::MakeRefCounted<
        testing::StrictMock<MockFileSystemAccessPermissionGrant>>();
    mock_write_grant_ = base::MakeRefCounted<
        testing::StrictMock<MockFileSystemAccessPermissionGrant>>();
  }

 protected:
  // Creates a handle to a directory named "test_dir" in the test directory.
  std::unique_ptr<FileSystemAccessDirectoryHandleImpl> CreateHandle() {
    auto test_path = dir_.GetPath().AppendASCII("test_dir");
    EXPECT_TRUE(base::CreateDirectory(test_path));
    auto url = manager_->CreateFileSystemURLFromPath(PathInfo(test_path));
    return std::make_unique<FileSystemAccessDirectoryHandleImpl>(
        manager_.get(), kFrameBindingContext, url,
        FileSystemAccessManagerImpl::SharedHandleState(mock_read_grant_,
                                                       mock_write_grant_));
  }

  // Calls GetPermissionStatus() on the given `handle` and waits for the result.
  void GetPermissionStatus(FileSystemAccessDirectoryHandleImpl* handle,
                           blink::mojom::FileSystemAccessPermissionMode mode,
                           blink::mojom::PermissionStatus* out_status) {
    base::test::TestFuture<blink::mojom::PermissionStatus> future;
    handle->GetPermissionStatus(mode, future.GetCallback());
    *out_status = future.Get();
  }

  // Calls RequestPermission() on the given `handle` and waits for the result.
  std::pair<blink::mojom::FileSystemAccessErrorPtr,
            blink::mojom::PermissionStatus>
  RequestPermission(FileSystemAccessDirectoryHandleImpl* handle,
                    blink::mojom::FileSystemAccessPermissionMode mode) {
    base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                           blink::mojom::PermissionStatus>
        future;
    handle->RequestPermission(mode, future.GetCallback());
    return future.Take();
  }

  // Sets up expectations for a call to `RequestPermission()` on a mock grant.
  void SetUpGrantExpectations(
      testing::StrictMock<MockFileSystemAccessPermissionGrant>& grant,
      PermissionStatus new_status,
      FileSystemAccessPermissionGrant::PermissionRequestOutcome outcome) {
    EXPECT_CALL(grant, GetStatus())
        .WillRepeatedly(testing::Return(PermissionStatus::ASK));
    EXPECT_CALL(
        grant,
        RequestPermission_(
            kFrameId,
            FileSystemAccessPermissionGrant::UserActivationState::kRequired, _))
        .WillOnce(testing::DoAll(
            [&grant, new_status]() {
              EXPECT_CALL(grant, GetStatus())
                  .WillRepeatedly(testing::Return(new_status));
            },
            base::test::RunOnceCallback<2>(outcome)));
  }

  const int kProcessId = 1;
  const int kFrameRoutingId = 2;
  const GlobalRenderFrameHostId kFrameId{kProcessId, kFrameRoutingId};
  const FileSystemAccessManagerImpl::BindingContext kFrameBindingContext = {
      test_src_storage_key_, test_src_url_, kFrameId};

  scoped_refptr<testing::StrictMock<MockFileSystemAccessPermissionGrant>>
      mock_read_grant_;
  scoped_refptr<testing::StrictMock<MockFileSystemAccessPermissionGrant>>
      mock_write_grant_;
};

class FileSystemAccessDirectoryHandleImplTest
    : public FileSystemAccessDirectoryHandleImplTestBase {
 protected:
  blink::mojom::FileSystemAccessErrorPtr MoveDirectory(
      const base::FilePath& source_dir,
      const base::FilePath& dest_dir,
      const std::string& new_name) {
    auto dest_dir_handle =
        GetHandleWithPermissions(dest_dir, /*read=*/true, /*write=*/true);
    auto handle =
        GetHandleWithPermissions(source_dir, /*read=*/true, /*write=*/true);

    mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> dest_token;
    manager_->CreateTransferToken(*dest_dir_handle,
                                  dest_token.InitWithNewPipeAndPassReceiver());

    base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
    handle->Move(std::move(dest_token), new_name, future.GetCallback());
    return future.Take();
  }
};

TEST_F(FileSystemAccessDirectoryHandleImplTest, GetEntries) {
  constexpr const char* kSafeNames[] = {"a", "a.txt", "My Computer", "lnk.txt",
                                        "a.local"};
  constexpr const char* kUnsafeNames[] = {
      "con",   "con.zip",         "NUL",   "a.", "a\"a", "a . .",
      "a.lnk", "My Computer.{a}", "a.url",
  };
  for (const char* name : kSafeNames) {
    ASSERT_TRUE(base::WriteFile(dir_.GetPath().AppendASCII(name), "data"))
        << name;
  }
  for (const char* name : kUnsafeNames) {
    base::FilePath file_path = dir_.GetPath().AppendASCII(name);
    bool success = base::WriteFile(file_path, "data");
#if !BUILDFLAG(IS_WIN)
    // Some of the unsafe names are not legal file names on Windows. This is
    // okay, and doesn't materially effect the outcome of the test, so just
    // ignore any failures writing these files to disk.
    EXPECT_TRUE(success) << "Failed to create file " << file_path;
#else
    std::ignore = success;
#endif
  }
  if (base::FeatureList::IsEnabled(
          features::kFileSystemAccessDirectoryIterationBlocklistCheck)) {
    EXPECT_CALL(permission_context_,
                ConfirmSensitiveEntryAccess_(_, _, HandleType::kFile,
                                             AccessTrigger::kProgrammaticRead,
                                             kBindingContext.frame_id, _))
        .WillRepeatedly(base::test::RunOnceCallbackRepeatedly<5>(
            SensitiveEntryResult::kAllowed));
  }

  std::vector<blink::mojom::FileSystemAccessEntryPtr> entries;
  blink::mojom::FileSystemAccessErrorPtr result;
  base::RunLoop loop;
  mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryEntriesListener>
      listener;
  mojo::MakeSelfOwnedReceiver(
      std::make_unique<TestFileSystemAccessDirectoryEntriesListener>(
          &entries, &result, loop.QuitClosure()),
      listener.InitWithNewPipeAndPassReceiver());
  handle_->GetEntries(std::move(listener));
  loop.Run();

  EXPECT_EQ(result->status, blink::mojom::FileSystemAccessStatus::kOk);
  std::vector<std::string> names;
  for (const auto& entry : entries) {
    names.push_back(entry->name);
  }
  EXPECT_THAT(names, testing::UnorderedElementsAreArray(kSafeNames));
}

TEST_F(FileSystemAccessDirectoryHandleImplTest,
       GetFile_SensitiveEntryAccessCheck) {
  if (!base::FeatureList::IsEnabled(
          features::kFileSystemAccessDirectoryIterationBlocklistCheck)) {
    return;
  }

  PathInfo child_path(dir_.GetPath().AppendASCII("blocked_path"));
  EXPECT_CALL(permission_context_,
              ConfirmSensitiveEntryAccess_(_, child_path, HandleType::kFile,
                                           AccessTrigger::kProgrammaticRead,
                                           kBindingContext.frame_id, _))
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAbort));

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
      future;
  handle_->GetFile("blocked_path", /*create=*/false, future.GetCallback());
  EXPECT_EQ(future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kSecurityError);
}

TEST_F(FileSystemAccessDirectoryHandleImplTest,
       GetFile_SensitiveEntryAccessCheck_Create_Blocked) {
  PathInfo child_path(dir_.GetPath().AppendASCII("blocked_path"));
  EXPECT_CALL(permission_context_,
              ConfirmSensitiveEntryAccess_(_, child_path, HandleType::kFile,
                                           AccessTrigger::kProgrammaticWrite,
                                           kBindingContext.frame_id, _))
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAbort));

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
      future;
  handle_->GetFile("blocked_path", /*create=*/true, future.GetCallback());
  EXPECT_EQ(future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kSecurityError);
  EXPECT_FALSE(base::PathExists(child_path.path));
}

TEST_F(FileSystemAccessDirectoryHandleImplTest,
       GetFile_SensitiveEntryAccessCheck_Create_Allowed) {
  PathInfo child_path(dir_.GetPath().AppendASCII("allowed_path"));
  EXPECT_CALL(permission_context_,
              ConfirmSensitiveEntryAccess_(_, child_path, HandleType::kFile,
                                           AccessTrigger::kProgrammaticWrite,
                                           kBindingContext.frame_id, _))
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
      future;
  handle_->GetFile("allowed_path", /*create=*/true, future.GetCallback());
  EXPECT_EQ(future.Get<0>()->status, blink::mojom::FileSystemAccessStatus::kOk);
  EXPECT_TRUE(base::PathExists(child_path.path));
}

TEST_F(FileSystemAccessDirectoryHandleImplTest,
       GetDirectory_SensitiveEntryAccessCheck_Create_Blocked) {
  PathInfo child_path(dir_.GetPath().AppendASCII("blocked_dir"));
  EXPECT_CALL(permission_context_, ConfirmSensitiveEntryAccess_(
                                       _, child_path, HandleType::kDirectory,
                                       AccessTrigger::kProgrammaticWrite,
                                       kBindingContext.frame_id, _))
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAbort));

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>>
      future;
  handle_->GetDirectory("blocked_dir", /*create=*/true, future.GetCallback());
  EXPECT_EQ(future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kSecurityError);
  EXPECT_FALSE(base::PathExists(child_path.path));
}

TEST_F(FileSystemAccessDirectoryHandleImplTest,
       GetDirectory_SensitiveEntryAccessCheck_Create_Allowed) {
  PathInfo child_path(dir_.GetPath().AppendASCII("allowed_dir"));
  EXPECT_CALL(permission_context_, ConfirmSensitiveEntryAccess_(
                                       _, child_path, HandleType::kDirectory,
                                       AccessTrigger::kProgrammaticWrite,
                                       kBindingContext.frame_id, _))
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>>
      future;
  handle_->GetDirectory("allowed_dir", /*create=*/true, future.GetCallback());
  EXPECT_EQ(future.Get<0>()->status, blink::mojom::FileSystemAccessStatus::kOk);
  EXPECT_TRUE(base::DirectoryExists(child_path.path));
}

TEST_F(FileSystemAccessDirectoryHandleImplTest,
       GetFile_SensitiveEntryAccessCheck_Create_FeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{
          features::kFileSystemAccessWriteBlocklistCheck,
          features::kFileSystemAccessDirectoryIterationBlocklistCheck});

  PathInfo child_path(dir_.GetPath().AppendASCII("allowed_path"));
  EXPECT_CALL(permission_context_, ConfirmSensitiveEntryAccess_).Times(0);

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
      future;
  handle_->GetFile("allowed_path", /*create=*/true, future.GetCallback());
  EXPECT_EQ(future.Get<0>()->status, blink::mojom::FileSystemAccessStatus::kOk);
  EXPECT_TRUE(base::PathExists(child_path.path));
}

TEST_F(
    FileSystemAccessDirectoryHandleImplTest,
    GetFile_SensitiveEntryAccessCheck_Create_WriteCheckDisabledReadOnlyCheckEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kFileSystemAccessDirectoryIterationBlocklistCheck},
      /*disabled_features=*/{features::kFileSystemAccessWriteBlocklistCheck});

  PathInfo child_path(dir_.GetPath().AppendASCII("allowed_path"));
  EXPECT_CALL(permission_context_,
              ConfirmSensitiveEntryAccess_(_, child_path, HandleType::kFile,
                                           AccessTrigger::kProgrammaticRead,
                                           kBindingContext.frame_id, _))
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
      future;
  handle_->GetFile("allowed_path", /*create=*/true, future.GetCallback());
  EXPECT_EQ(future.Get<0>()->status, blink::mojom::FileSystemAccessStatus::kOk);
  EXPECT_TRUE(base::PathExists(child_path.path));
}

TEST_F(FileSystemAccessDirectoryHandleImplTest,
       GetDirectory_SensitiveEntryAccessCheck_Create_FeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kFileSystemAccessWriteBlocklistCheck);

  PathInfo child_path(dir_.GetPath().AppendASCII("allowed_dir"));
  EXPECT_CALL(permission_context_, ConfirmSensitiveEntryAccess_).Times(0);

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>>
      future;
  handle_->GetDirectory("allowed_dir", /*create=*/true, future.GetCallback());
  EXPECT_EQ(future.Get<0>()->status, blink::mojom::FileSystemAccessStatus::kOk);
  EXPECT_TRUE(base::DirectoryExists(child_path.path));
}

TEST_F(FileSystemAccessDirectoryHandleImplTest, GetFile_NoReadAccess) {
  ASSERT_TRUE(base::WriteFile(dir_.GetPath().AppendASCII("filename"), "data"));

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
      future;
  denied_handle_->GetFile("filename", /*create=*/false, future.GetCallback());
  EXPECT_EQ(future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kPermissionDenied);
  EXPECT_FALSE(future.Get<1>().is_valid());
}

TEST_F(FileSystemAccessDirectoryHandleImplTest, GetDirectory_NoReadAccess) {
  ASSERT_TRUE(base::CreateDirectory(dir_.GetPath().AppendASCII("dirname")));

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>>
      future;
  denied_handle_->GetDirectory("GetDirectory_NoReadAccess", /*create=*/false,
                               future.GetCallback());
  EXPECT_EQ(future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kPermissionDenied);
  EXPECT_FALSE(future.Get<1>().is_valid());
}

TEST_F(FileSystemAccessDirectoryHandleImplTest,
       GetEntries_SensitiveEntryAccessCheck) {
  if (!base::FeatureList::IsEnabled(
          features::kFileSystemAccessDirectoryIterationBlocklistCheck)) {
    return;
  }

  ASSERT_TRUE(
      base::WriteFile(dir_.GetPath().AppendASCII("allowed_file_path"), "data"));
  ASSERT_TRUE(
      base::WriteFile(dir_.GetPath().AppendASCII("blocked_file_path"), "data"));
  ASSERT_TRUE(base::CreateDirectory(dir_.GetPath().AppendASCII("subdir")));

  PathInfo allowed_file_path(dir_.GetPath().AppendASCII("allowed_file_path"));
  EXPECT_CALL(permission_context_, ConfirmSensitiveEntryAccess_(
                                       _, allowed_file_path, HandleType::kFile,
                                       AccessTrigger::kProgrammaticRead,
                                       kBindingContext.frame_id, _))
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));

  PathInfo blocked_file_path(dir_.GetPath().AppendASCII("blocked_file_path"));
  EXPECT_CALL(permission_context_, ConfirmSensitiveEntryAccess_(
                                       _, blocked_file_path, HandleType::kFile,
                                       AccessTrigger::kProgrammaticRead,
                                       kBindingContext.frame_id, _))
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAbort));

  // Sensitive entry access is not expected to perform on directories.
  EXPECT_CALL(permission_context_, ConfirmSensitiveEntryAccess_(
                                       _, _, HandleType::kDirectory, _, _, _))
      .Times(0);

  std::vector<blink::mojom::FileSystemAccessEntryPtr> entries;
  blink::mojom::FileSystemAccessErrorPtr result;
  base::RunLoop loop;
  mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryEntriesListener>
      listener;
  mojo::MakeSelfOwnedReceiver(
      std::make_unique<TestFileSystemAccessDirectoryEntriesListener>(
          &entries, &result, loop.QuitClosure()),
      listener.InitWithNewPipeAndPassReceiver());
  handle_->GetEntries(std::move(listener));
  loop.Run();

  EXPECT_EQ(result->status, blink::mojom::FileSystemAccessStatus::kOk);
  std::vector<std::string> names;
  for (const auto& entry : entries) {
    names.push_back(entry->name);
  }
  EXPECT_THAT(names, testing::UnorderedElementsAreArray(
                         {"allowed_file_path", "subdir"}));
}

TEST_F(FileSystemAccessDirectoryHandleImplTest,
       GetEntries_ExternalMountUsesVirtualPath) {
  if (!base::FeatureList::IsEnabled(
          features::kFileSystemAccessDirectoryIterationBlocklistCheck)) {
    return;
  }

  storage::ExternalMountPoints* mount_points =
      storage::ExternalMountPoints::GetSystemInstance();
  constexpr char kMountName[] = "ext_test_mount";
  mount_points->RevokeFileSystem(kMountName);
  ASSERT_TRUE(mount_points->RegisterFileSystem(
      kMountName, storage::kFileSystemTypeTest,
      storage::FileSystemMountOption(), base::FilePath()));
  base::ScopedClosureRunner revoke_mount(base::BindOnce(
      base::IgnoreResult(&storage::ExternalMountPoints::RevokeFileSystem),
      base::Unretained(mount_points), kMountName));

  base::FilePath virtual_root = mount_points->CreateVirtualRootPath(kMountName);
  storage::FileSystemURL root_url = manager_->CreateFileSystemURLFromPath(
      PathInfo(PathType::kExternal, virtual_root));
  storage::FileSystemURL child_url = manager_->CreateFileSystemURLFromPath(
      PathInfo(PathType::kExternal, virtual_root.AppendASCII("child.txt")));
  ASSERT_NE(child_url.virtual_path(), child_url.path());
  ASSERT_EQ(base::File::FILE_OK, storage::AsyncFileTestHelper::CreateFile(
                                     file_system_context_.get(), child_url));

  auto handle = std::make_unique<FileSystemAccessDirectoryHandleImpl>(
      manager_.get(), kBindingContext, root_url,
      FileSystemAccessManagerImpl::SharedHandleState(allow_grant_,
                                                     allow_grant_));

  EXPECT_CALL(permission_context_,
              ConfirmSensitiveEntryAccess_(
                  _,
                  PathInfo(PathType::kExternal,
                           virtual_root.AppendASCII("child.txt"), "child.txt"),
                  HandleType::kFile, AccessTrigger::kProgrammaticRead,
                  kBindingContext.frame_id, _))
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));

  std::vector<blink::mojom::FileSystemAccessEntryPtr> entries;
  blink::mojom::FileSystemAccessErrorPtr result;
  base::RunLoop loop;
  mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryEntriesListener>
      listener;
  mojo::MakeSelfOwnedReceiver(
      std::make_unique<TestFileSystemAccessDirectoryEntriesListener>(
          &entries, &result, loop.QuitClosure()),
      listener.InitWithNewPipeAndPassReceiver());
  handle->GetEntries(std::move(listener));
  loop.Run();

  ASSERT_TRUE(result);
  EXPECT_EQ(result->status, blink::mojom::FileSystemAccessStatus::kOk);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0]->name, "child.txt");
}

// Covers a directory handle on an external mount point that is revoked while
// the handle is still alive. On ChromeOS, most user files (MyFiles, Google
// Drive, removable media, archives, ...) are on external mount points, which
// are revoked when e.g. a volume is unmounted. The handle's own URL was cracked
// while the mount was registered, so reading the directory still works, but
// URLs for its children can no longer be cracked.
class FileSystemAccessDirectoryHandleImplRevokedMountTest
    : public FileSystemAccessDirectoryHandleImplTestBase {
 public:
  void SetUp() override {
    FileSystemAccessDirectoryHandleImplTestBase::SetUp();

    storage::ExternalMountPoints* mount_points =
        storage::ExternalMountPoints::GetSystemInstance();
    mount_points->RevokeFileSystem(kMountName);
    ASSERT_TRUE(mount_points->RegisterFileSystem(
        kMountName, storage::kFileSystemTypeTest,
        storage::FileSystemMountOption(), base::FilePath()));

    // Create <mount>/dir and <mount>/file.txt while the mount is registered.
    const base::FilePath virtual_root =
        mount_points->CreateVirtualRootPath(kMountName);
    storage::FileSystemURL root_url = manager_->CreateFileSystemURLFromPath(
        PathInfo(PathType::kExternal, virtual_root));
    ASSERT_TRUE(root_url.is_valid());
    ASSERT_EQ(base::File::FILE_OK,
              storage::AsyncFileTestHelper::CreateDirectory(
                  file_system_context_.get(),
                  manager_->CreateFileSystemURLFromPath(PathInfo(
                      PathType::kExternal, virtual_root.AppendASCII("dir")))));
    ASSERT_EQ(
        base::File::FILE_OK,
        storage::AsyncFileTestHelper::CreateFile(
            file_system_context_.get(),
            manager_->CreateFileSystemURLFromPath(PathInfo(
                PathType::kExternal, virtual_root.AppendASCII("file.txt")))));

    root_handle_ = std::make_unique<FileSystemAccessDirectoryHandleImpl>(
        manager_.get(), kBindingContext, root_url,
        FileSystemAccessManagerImpl::SharedHandleState(allow_grant_,
                                                       allow_grant_));

    ASSERT_TRUE(mount_points->RevokeFileSystem(kMountName));
  }

  void TearDown() override {
    root_handle_.reset();
    storage::ExternalMountPoints::GetSystemInstance()->RevokeFileSystem(
        kMountName);
    FileSystemAccessDirectoryHandleImplTestBase::TearDown();
  }

 protected:
  static constexpr char kMountName[] = "revoked_test_mount";
  std::unique_ptr<FileSystemAccessDirectoryHandleImpl> root_handle_;
};

// Directory iteration used to return handles with invalid URLs for these
// children. Passing one to `isSameEntry()` reached `NOTREACHED()` in
// `SerializeURLImpl()`, and file children crashed even earlier, in the
// sensitive entry check. Such children are now skipped.
TEST_F(FileSystemAccessDirectoryHandleImplRevokedMountTest,
       GetEntries_SkipsChildren) {
  std::vector<blink::mojom::FileSystemAccessEntryPtr> entries;
  blink::mojom::FileSystemAccessErrorPtr result;
  base::RunLoop loop;
  mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryEntriesListener>
      listener;
  mojo::MakeSelfOwnedReceiver(
      std::make_unique<TestFileSystemAccessDirectoryEntriesListener>(
          &entries, &result, loop.QuitClosure()),
      listener.InitWithNewPipeAndPassReceiver());
  root_handle_->GetEntries(std::move(listener));
  loop.Run();

  ASSERT_TRUE(result);
  EXPECT_EQ(result->status, blink::mojom::FileSystemAccessStatus::kOk);
  EXPECT_TRUE(entries.empty());
}

// Looking up a child used to crash in the sensitive entry check, which builds a
// `PathInfo` from the child's empty virtual path. Child operations, including
// moving an entry into the directory, now fail with `NotFoundError`.
TEST_F(FileSystemAccessDirectoryHandleImplRevokedMountTest,
       ChildOperations_ReturnNotFound) {
  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
      file_future;
  root_handle_->GetFile("file.txt", /*create=*/false,
                        file_future.GetCallback());
  EXPECT_EQ(file_future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kFileError);
  EXPECT_EQ(file_future.Get<0>()->file_error, base::File::FILE_ERROR_NOT_FOUND);
  EXPECT_FALSE(file_future.Get<1>().is_valid());

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>>
      directory_future;
  root_handle_->GetDirectory("dir", /*create=*/false,
                             directory_future.GetCallback());
  EXPECT_EQ(directory_future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kFileError);
  EXPECT_EQ(directory_future.Get<0>()->file_error,
            base::File::FILE_ERROR_NOT_FOUND);
  EXPECT_FALSE(directory_future.Get<1>().is_valid());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> remove_future;
  root_handle_->RemoveEntry("file.txt", /*recurse=*/false,
                            remove_future.GetCallback());
  EXPECT_EQ(remove_future.Get()->status,
            blink::mojom::FileSystemAccessStatus::kFileError);
  EXPECT_EQ(remove_future.Get()->file_error, base::File::FILE_ERROR_NOT_FOUND);

  // Move a directory from outside the mount point into this directory.
  const base::FilePath source_dir = dir_.GetPath().AppendASCII("source");
  ASSERT_TRUE(base::CreateDirectory(source_dir));
  auto source_handle =
      GetHandleWithPermissions(source_dir, /*read=*/true, /*write=*/true);
  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> dest_token;
  manager_->CreateTransferToken(*root_handle_,
                                dest_token.InitWithNewPipeAndPassReceiver());
  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> move_future;
  source_handle->Move(std::move(dest_token), "moved",
                      move_future.GetCallback());
  EXPECT_EQ(move_future.Get()->status,
            blink::mojom::FileSystemAccessStatus::kFileError);
  EXPECT_EQ(move_future.Get()->file_error, base::File::FILE_ERROR_NOT_FOUND);
  EXPECT_TRUE(base::DirectoryExists(source_dir));
}

TEST_F(FileSystemAccessDirectoryHandleImplTest,
       GetEntries_SandboxedSkipsSensitiveEntryAccessCheck) {
  storage::FileSystemURL root_url =
      file_system_context_->CreateCrackedFileSystemURL(
          test_src_storage_key_, storage::kFileSystemTypeTemporary,
          base::FilePath());
  root_url.SetBucket(storage::BucketLocator(
      storage::BucketId(1), test_src_storage_key_, /*is_default=*/true));
  auto handle = std::make_unique<FileSystemAccessDirectoryHandleImpl>(
      manager_.get(), kBindingContext, root_url,
      FileSystemAccessManagerImpl::SharedHandleState(allow_grant_,
                                                     allow_grant_));

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
      create_future;
  handle->GetFile("opfs_file.txt", /*create=*/true,
                  create_future.GetCallback());
  ASSERT_EQ(create_future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kOk);

  EXPECT_CALL(permission_context_, ConfirmSensitiveEntryAccess_).Times(0);

  std::vector<blink::mojom::FileSystemAccessEntryPtr> entries;
  blink::mojom::FileSystemAccessErrorPtr result;
  base::RunLoop loop;
  mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryEntriesListener>
      listener;
  mojo::MakeSelfOwnedReceiver(
      std::make_unique<TestFileSystemAccessDirectoryEntriesListener>(
          &entries, &result, loop.QuitClosure()),
      listener.InitWithNewPipeAndPassReceiver());
  handle->GetEntries(std::move(listener));
  loop.Run();

  ASSERT_TRUE(result);
  EXPECT_EQ(result->status, blink::mojom::FileSystemAccessStatus::kOk);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0]->name, "opfs_file.txt");
}

TEST_F(FileSystemAccessDirectoryHandleImplTest, GetEntries_NoReadAccess) {
  ASSERT_TRUE(base::WriteFile(dir_.GetPath().AppendASCII("filename"), "data"));
  if (base::FeatureList::IsEnabled(
          features::kFileSystemAccessDirectoryIterationBlocklistCheck)) {
    EXPECT_CALL(permission_context_,
                ConfirmSensitiveEntryAccess_(_, _, HandleType::kFile,
                                             AccessTrigger::kProgrammaticRead,
                                             kBindingContext.frame_id, _))
        .Times(0);
  }

  std::vector<blink::mojom::FileSystemAccessEntryPtr> entries;
  blink::mojom::FileSystemAccessErrorPtr result;
  base::RunLoop loop;
  mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryEntriesListener>
      listener;
  mojo::MakeSelfOwnedReceiver(
      std::make_unique<TestFileSystemAccessDirectoryEntriesListener>(
          &entries, &result, loop.QuitClosure()),
      listener.InitWithNewPipeAndPassReceiver());
  denied_handle_->GetEntries(std::move(listener));
  loop.Run();

  EXPECT_EQ(result->status,
            blink::mojom::FileSystemAccessStatus::kPermissionDenied);
  EXPECT_TRUE(entries.empty());
}

// Verifies that `GetFile()` is blocked in a third-party context and returns
// `kSecurityError` with an invalid remote.
TEST_F(FileSystemAccessDirectoryHandleImplTest,
       GetFile_ThirdPartyContext_Blocked) {
  const blink::StorageKey kThirdPartyStorageKey = blink::StorageKey::Create(
      url::Origin::Create(GURL("https://example.com/")),
      net::SchemefulSite(GURL("https://other.com/")),
      blink::mojom::AncestorChainBit::kCrossSite);
  const FileSystemAccessManagerImpl::BindingContext kThirdPartyBindingContext =
      {kThirdPartyStorageKey, test_src_url_, /*worker_process_id=*/1,
       /*is_third_party_context=*/true};
  auto url = manager_->CreateFileSystemURLFromPath(PathInfo(dir_.GetPath()));
  auto handle = std::make_unique<FileSystemAccessDirectoryHandleImpl>(
      manager_.get(), kThirdPartyBindingContext, url,
      FileSystemAccessManagerImpl::SharedHandleState(deny_grant_, deny_grant_));

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
      future;
  handle->GetFile("child", /*create=*/false, future.GetCallback());
  EXPECT_EQ(future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kSecurityError);
  EXPECT_FALSE(future.Get<1>().is_valid());
}

// Verifies that `GetDirectory()` is blocked in a third-party context and
// returns `kSecurityError` with an invalid remote.
TEST_F(FileSystemAccessDirectoryHandleImplTest,
       GetDirectory_ThirdPartyContext_Blocked) {
  const blink::StorageKey kThirdPartyStorageKey = blink::StorageKey::Create(
      url::Origin::Create(GURL("https://example.com/")),
      net::SchemefulSite(GURL("https://other.com/")),
      blink::mojom::AncestorChainBit::kCrossSite);
  const FileSystemAccessManagerImpl::BindingContext kThirdPartyBindingContext =
      {kThirdPartyStorageKey, test_src_url_, /*worker_process_id=*/1,
       /*is_third_party_context=*/true};
  auto url = manager_->CreateFileSystemURLFromPath(PathInfo(dir_.GetPath()));
  auto handle = std::make_unique<FileSystemAccessDirectoryHandleImpl>(
      manager_.get(), kThirdPartyBindingContext, url,
      FileSystemAccessManagerImpl::SharedHandleState(deny_grant_, deny_grant_));

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>>
      future;
  handle->GetDirectory("child", /*create=*/false, future.GetCallback());
  EXPECT_EQ(future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kSecurityError);
  EXPECT_FALSE(future.Get<1>().is_valid());
}

// Verifies that `GetEntries()` is blocked in a third-party context and
// returns `kSecurityError` with an empty entries list.
TEST_F(FileSystemAccessDirectoryHandleImplTest,
       GetEntries_ThirdPartyContext_Blocked) {
  const blink::StorageKey kThirdPartyStorageKey = blink::StorageKey::Create(
      url::Origin::Create(GURL("https://example.com/")),
      net::SchemefulSite(GURL("https://other.com/")),
      blink::mojom::AncestorChainBit::kCrossSite);
  const FileSystemAccessManagerImpl::BindingContext kThirdPartyBindingContext =
      {kThirdPartyStorageKey, test_src_url_, /*worker_process_id=*/1,
       /*is_third_party_context=*/true};
  auto url = manager_->CreateFileSystemURLFromPath(PathInfo(dir_.GetPath()));
  auto handle = std::make_unique<FileSystemAccessDirectoryHandleImpl>(
      manager_.get(), kThirdPartyBindingContext, url,
      FileSystemAccessManagerImpl::SharedHandleState(deny_grant_, deny_grant_));

  std::vector<blink::mojom::FileSystemAccessEntryPtr> entries;
  blink::mojom::FileSystemAccessErrorPtr result;
  base::RunLoop loop;
  mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryEntriesListener>
      listener;
  mojo::MakeSelfOwnedReceiver(
      std::make_unique<TestFileSystemAccessDirectoryEntriesListener>(
          &entries, &result, loop.QuitClosure()),
      listener.InitWithNewPipeAndPassReceiver());
  handle->GetEntries(std::move(listener));
  loop.Run();

  EXPECT_EQ(result->status,
            blink::mojom::FileSystemAccessStatus::kSecurityError);
  EXPECT_TRUE(entries.empty());
}

// Verifies that `GetEntries()` is allowed in a third-party context if the
// handle originated from a drag-and-drop operation.
TEST_F(FileSystemAccessDirectoryHandleImplTest,
       GetEntries_ThirdPartyContext_DragAndDrop_Allowed) {
  const blink::StorageKey kThirdPartyStorageKey = blink::StorageKey::Create(
      url::Origin::Create(GURL("https://example.com/")),
      net::SchemefulSite(GURL("https://other.com/")),
      blink::mojom::AncestorChainBit::kCrossSite);
  const FileSystemAccessManagerImpl::BindingContext kThirdPartyBindingContext =
      {kThirdPartyStorageKey, test_src_url_, /*worker_process_id=*/1,
       /*is_third_party_context=*/true};
  auto url = manager_->CreateFileSystemURLFromPath(PathInfo(dir_.GetPath()));
  auto handle = std::make_unique<FileSystemAccessDirectoryHandleImpl>(
      manager_.get(), kThirdPartyBindingContext, url,
      FileSystemAccessManagerImpl::SharedHandleState(allow_grant_,
                                                     deny_grant_));

  std::vector<blink::mojom::FileSystemAccessEntryPtr> entries;
  blink::mojom::FileSystemAccessErrorPtr result;
  base::RunLoop loop;
  mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryEntriesListener>
      listener;
  mojo::MakeSelfOwnedReceiver(
      std::make_unique<TestFileSystemAccessDirectoryEntriesListener>(
          &entries, &result, loop.QuitClosure()),
      listener.InitWithNewPipeAndPassReceiver());
  handle->GetEntries(std::move(listener));
  loop.Run();

  EXPECT_EQ(result->status, blink::mojom::FileSystemAccessStatus::kOk);
}

// Verifies that `GetFile()` is allowed on a dropped directory in a third-party
// context and reading the child file succeeds.
TEST_F(FileSystemAccessDirectoryHandleImplTest,
       GetFile_ThirdPartyContext_DragAndDrop_Allowed) {
  const blink::StorageKey kThirdPartyStorageKey = blink::StorageKey::Create(
      url::Origin::Create(GURL("https://example.com/")),
      net::SchemefulSite(GURL("https://other.com/")),
      blink::mojom::AncestorChainBit::kCrossSite);
  const FileSystemAccessManagerImpl::BindingContext kThirdPartyBindingContext =
      {kThirdPartyStorageKey, test_src_url_, /*worker_process_id=*/1,
       /*is_third_party_context=*/true};
  auto url = manager_->CreateFileSystemURLFromPath(PathInfo(dir_.GetPath()));
  auto handle = std::make_unique<FileSystemAccessDirectoryHandleImpl>(
      manager_.get(), kThirdPartyBindingContext, url,
      FileSystemAccessManagerImpl::SharedHandleState(allow_grant_,
                                                     deny_grant_));

  base::FilePath child_file_path = dir_.GetPath().AppendASCII("child_file.txt");
  ASSERT_TRUE(base::WriteFile(child_file_path, "child file contents"));

  if (base::FeatureList::IsEnabled(
          features::kFileSystemAccessDirectoryIterationBlocklistCheck)) {
    EXPECT_CALL(permission_context_,
                ConfirmSensitiveEntryAccess_(
                    _, _, HandleType::kFile, AccessTrigger::kProgrammaticRead,
                    kThirdPartyBindingContext.frame_id, _))
        .Times(2)
        .WillRepeatedly(base::test::RunOnceCallbackRepeatedly<5>(
            SensitiveEntryResult::kAllowed));
  }

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
      get_file_future;
  handle->GetFile("child_file.txt", /*create=*/false,
                  get_file_future.GetCallback());
  EXPECT_EQ(get_file_future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kOk);
  auto [status, child_remote] = get_file_future.Take();
  EXPECT_TRUE(child_remote.is_valid());

  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> file_handle(
      std::move(child_remote));
  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         const base::File::Info&,
                         blink::mojom::SerializedBlobPtr>
      as_blob_future;
  file_handle->AsBlob(as_blob_future.GetCallback());
  EXPECT_EQ(as_blob_future.template Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kOk);
  EXPECT_FALSE(as_blob_future.template Get<2>().is_null());
}

// Verifies that `RemoveEntry()` is blocked with `kSecurityError` on a dropped
// directory in a third-party context.
TEST_F(FileSystemAccessDirectoryHandleImplTest,
       RemoveEntry_ThirdPartyContext_DragAndDrop_Blocked) {
  const blink::StorageKey kThirdPartyStorageKey = blink::StorageKey::Create(
      url::Origin::Create(GURL("https://example.com/")),
      net::SchemefulSite(GURL("https://other.com/")),
      blink::mojom::AncestorChainBit::kCrossSite);
  const FileSystemAccessManagerImpl::BindingContext kThirdPartyBindingContext =
      {kThirdPartyStorageKey, test_src_url_, /*worker_process_id=*/1,
       /*is_third_party_context=*/true};
  auto url = manager_->CreateFileSystemURLFromPath(PathInfo(dir_.GetPath()));
  auto handle = std::make_unique<FileSystemAccessDirectoryHandleImpl>(
      manager_.get(), kThirdPartyBindingContext, url,
      FileSystemAccessManagerImpl::SharedHandleState(allow_grant_,
                                                     deny_grant_));

  base::FilePath child_file_path = dir_.GetPath().AppendASCII("child_file.txt");
  ASSERT_TRUE(base::WriteFile(child_file_path, "child file contents"));

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->RemoveEntry("child_file.txt", /*recurse=*/false,
                      future.GetCallback());
  EXPECT_EQ(future.Get()->status,
            blink::mojom::FileSystemAccessStatus::kSecurityError);
  EXPECT_TRUE(base::PathExists(child_file_path));
}

TEST_F(FileSystemAccessDirectoryHandleImplTest, InvalidPathComponent) {
  constexpr const char* kInvalidNames[] = {"", "..", "../a", "a/b", "a\\b"};
  for (const char* name : kInvalidNames) {
    SCOPED_TRACE(name);
    {
      base::test::TestFuture<
          blink::mojom::FileSystemAccessErrorPtr,
          mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
          future;
      handle_->GetFile(name, /*create=*/false, future.GetCallback());
      EXPECT_EQ(future.Get<0>()->status,
                blink::mojom::FileSystemAccessStatus::kInvalidArgument);
      EXPECT_FALSE(future.Get<1>().is_valid());
    }
    {
      base::test::TestFuture<
          blink::mojom::FileSystemAccessErrorPtr,
          mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>>
          future;
      handle_->GetDirectory(name, /*create=*/false, future.GetCallback());
      EXPECT_EQ(future.Get<0>()->status,
                blink::mojom::FileSystemAccessStatus::kInvalidArgument);
      EXPECT_FALSE(future.Get<1>().is_valid());
    }
    {
      base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
      handle_->RemoveEntry(name, /*recurse=*/false, future.GetCallback());
      EXPECT_EQ(future.Get()->status,
                blink::mojom::FileSystemAccessStatus::kInvalidArgument);
    }
  }
}

#if BUILDFLAG(IS_ANDROID)
// Verifies that `GetFile`, `GetDirectory` and `RemoveEntry` reject names that
// are not valid path components when the directory handle is backed by a
// content URI.
TEST_F(FileSystemAccessDirectoryHandleImplTest, ContentUri_InvalidName) {
  std::optional<base::FilePath> content_uri =
      base::test::android::GetInMemoryContentTreeUriFromCacheDirDirectory(
          dir_.GetPath());
  EXPECT_TRUE(content_uri.has_value());
  if (!content_uri.has_value()) {
    return;
  }
  EXPECT_TRUE(content_uri->IsContentUri());
  if (!content_uri->IsContentUri()) {
    return;
  }
  auto handle =
      GetHandleWithPermissions(*content_uri, /*read=*/true, /*write=*/true);
  EXPECT_TRUE(handle);
  if (!handle) {
    return;
  }

  constexpr const char* kInvalidNames[] = {"", "..", "../a", "a/b", "a\\b"};
  for (const char* name : kInvalidNames) {
    SCOPED_TRACE(name);
    {
      base::test::TestFuture<
          blink::mojom::FileSystemAccessErrorPtr,
          mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
          future;
      handle->GetFile(name, /*create=*/false, future.GetCallback());
      EXPECT_EQ(future.Get<0>()->status,
                blink::mojom::FileSystemAccessStatus::kInvalidArgument);
      EXPECT_FALSE(future.Get<1>().is_valid());
    }
    {
      base::test::TestFuture<
          blink::mojom::FileSystemAccessErrorPtr,
          mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>>
          future;
      handle->GetDirectory(name, /*create=*/false, future.GetCallback());
      EXPECT_EQ(future.Get<0>()->status,
                blink::mojom::FileSystemAccessStatus::kInvalidArgument);
      EXPECT_FALSE(future.Get<1>().is_valid());
    }
    {
      base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
      handle->RemoveEntry(name, /*recurse=*/false, future.GetCallback());
      EXPECT_EQ(future.Get()->status,
                blink::mojom::FileSystemAccessStatus::kInvalidArgument);
    }
  }
}
#endif  // BUILDFLAG(IS_ANDROID)

// A write-only source directory handle (e.g. one whose read grant was revoked
// by remove()) must not be moved into a directory the site can read.
// See crbug.com/523741272.
TEST_F(FileSystemAccessDirectoryHandleImplTest, MoveNoReadAccess) {
  base::FilePath source_dir = dir_.GetPath().AppendASCII("source");
  ASSERT_TRUE(base::CreateDirectory(source_dir));
  base::FilePath dest_dir = dir_.GetPath().AppendASCII("dest");
  ASSERT_TRUE(base::CreateDirectory(dest_dir));
  base::FilePath moved_dir = dest_dir.AppendASCII("moved");

  auto dest_dir_handle =
      GetHandleWithPermissions(dest_dir, /*read=*/true, /*write=*/true);
  auto handle =
      GetHandleWithPermissions(source_dir, /*read=*/false, /*write=*/true);

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> dest_token;
  manager_->CreateTransferToken(*dest_dir_handle,
                                dest_token.InitWithNewPipeAndPassReceiver());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Move(std::move(dest_token), moved_dir.BaseName().AsUTF8Unsafe(),
               future.GetCallback());
  EXPECT_EQ(future.Get()->status,
            blink::mojom::FileSystemAccessStatus::kPermissionDenied);
  EXPECT_TRUE(base::DirectoryExists(source_dir));
  EXPECT_FALSE(base::DirectoryExists(moved_dir));
}

TEST_F(FileSystemAccessDirectoryHandleImplTest,
       RenameSourceReplacedByFileFails) {
  base::FilePath source_dir = dir_.GetPath().AppendASCII("source");
  ASSERT_TRUE(base::CreateDirectory(source_dir));
  base::FilePath renamed_dir = dir_.GetPath().AppendASCII("renamed");

  auto handle =
      GetHandleWithPermissions(source_dir, /*read=*/true, /*write=*/true);

  // Replace the source directory with a regular file at the same path.
  ASSERT_TRUE(base::DeletePathRecursively(source_dir));
  ASSERT_TRUE(base::WriteFile(source_dir, "sample_data"));

  EXPECT_CALL(permission_context_, GetReadPermissionGrant)
      .WillOnce(testing::Return(allow_grant_));
  EXPECT_CALL(permission_context_, GetWritePermissionGrant)
      .WillOnce(testing::Return(allow_grant_));
  EXPECT_CALL(permission_context_,
              ConfirmSensitiveEntryAccess_(
                  _, PathInfo(source_dir), HandleType::kDirectory,
                  AccessTrigger::kProgrammaticWrite, _, _))
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));
  EXPECT_CALL(permission_context_,
              ConfirmSensitiveEntryAccess_(_, _, HandleType::kDirectory,
                                           AccessTrigger::kSave, _, _))
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Rename(renamed_dir.BaseName().AsUTF8Unsafe(), future.GetCallback());
  EXPECT_EQ(future.Get()->status,
            blink::mojom::FileSystemAccessStatus::kFileError);
  EXPECT_EQ(future.Get()->file_error, base::File::FILE_ERROR_NOT_A_DIRECTORY);
  EXPECT_TRUE(base::PathExists(source_dir));
  EXPECT_FALSE(base::DirectoryExists(source_dir));
  EXPECT_FALSE(base::PathExists(renamed_dir));
}

TEST_F(FileSystemAccessDirectoryHandleImplTest, MoveSourceReplacedByFileFails) {
  base::FilePath source_dir = dir_.GetPath().AppendASCII("source");
  ASSERT_TRUE(base::CreateDirectory(source_dir));
  base::FilePath dest_dir = dir_.GetPath().AppendASCII("dest");
  ASSERT_TRUE(base::CreateDirectory(dest_dir));
  base::FilePath moved_dir = dest_dir.AppendASCII("moved");

  auto dest_dir_handle =
      GetHandleWithPermissions(dest_dir, /*read=*/true, /*write=*/true);
  auto handle =
      GetHandleWithPermissions(source_dir, /*read=*/true, /*write=*/true);

  // Replace the source directory with a regular file at the same path.
  ASSERT_TRUE(base::DeletePathRecursively(source_dir));
  ASSERT_TRUE(base::WriteFile(source_dir, "sample_data"));

  EXPECT_CALL(permission_context_,
              ConfirmSensitiveEntryAccess_(
                  _, PathInfo(source_dir), HandleType::kDirectory,
                  AccessTrigger::kProgrammaticWrite, _, _))
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));
  EXPECT_CALL(permission_context_,
              ConfirmSensitiveEntryAccess_(_, _, HandleType::kDirectory,
                                           AccessTrigger::kSave, _, _))
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> dest_token;
  manager_->CreateTransferToken(*dest_dir_handle,
                                dest_token.InitWithNewPipeAndPassReceiver());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Move(std::move(dest_token), moved_dir.BaseName().AsUTF8Unsafe(),
               future.GetCallback());
  EXPECT_EQ(future.Get()->status,
            blink::mojom::FileSystemAccessStatus::kFileError);
  EXPECT_EQ(future.Get()->file_error, base::File::FILE_ERROR_NOT_A_DIRECTORY);
  EXPECT_TRUE(base::PathExists(source_dir));
  EXPECT_FALSE(base::DirectoryExists(source_dir));
  EXPECT_FALSE(base::PathExists(moved_dir));
}

TEST_F(FileSystemAccessDirectoryHandleImplTest, MoveSensitiveSourceBlocked) {
  base::FilePath source_dir = dir_.GetPath().AppendASCII("source");
  ASSERT_TRUE(base::CreateDirectory(source_dir));
  base::FilePath dest_dir = dir_.GetPath().AppendASCII("dest");
  ASSERT_TRUE(base::CreateDirectory(dest_dir));
  base::FilePath moved_dir = dest_dir.AppendASCII("moved");

  EXPECT_CALL(permission_context_,
              ConfirmSensitiveEntryAccess_(
                  _, PathInfo(source_dir), HandleType::kDirectory,
                  AccessTrigger::kProgrammaticWrite, _, _))
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAbort));

  EXPECT_EQ(
      MoveDirectory(source_dir, dest_dir, moved_dir.BaseName().AsUTF8Unsafe())
          ->status,
      blink::mojom::FileSystemAccessStatus::kSecurityError);
  EXPECT_TRUE(base::DirectoryExists(source_dir));
  EXPECT_FALSE(base::DirectoryExists(moved_dir));
}

TEST_F(FileSystemAccessDirectoryHandleImplTest,
       MoveChecksDescendantsAtDestination) {
  base::FilePath source_dir = dir_.GetPath().AppendASCII("source.d");
  base::FilePath source_sub_dir = source_dir.AppendASCII("sub");
  ASSERT_TRUE(base::CreateDirectory(source_sub_dir));
  ASSERT_TRUE(base::WriteFile(source_sub_dir.AppendASCII("file.txt"), "data"));

  base::FilePath dest_dir = dir_.GetPath().AppendASCII("dest");
  ASSERT_TRUE(base::CreateDirectory(dest_dir));
  base::FilePath moved_dir = dest_dir.AppendASCII("moved.d");

  testing::Expectation source_check =
      EXPECT_CALL(permission_context_,
                  ConfirmSensitiveEntryAccess_(
                      test_src_storage_key_.origin(), PathInfo(source_dir),
                      HandleType::kDirectory, AccessTrigger::kProgrammaticWrite,
                      kBindingContext.frame_id, _))
          .WillOnce(
              base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));
  testing::Expectation save_check =
      EXPECT_CALL(permission_context_,
                  ConfirmSensitiveEntryAccess_(
                      test_src_storage_key_.origin(), PathInfo(moved_dir),
                      HandleType::kDirectory, AccessTrigger::kSave,
                      kBindingContext.frame_id, _))
          .After(source_check)
          .WillOnce(
              base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));
  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          test_src_storage_key_.origin(),
          PathInfo(moved_dir.AppendASCII("sub")), HandleType::kDirectory,
          AccessTrigger::kProgrammaticWrite, kBindingContext.frame_id, _))
      .After(save_check)
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));
  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          test_src_storage_key_.origin(),
          PathInfo(moved_dir.AppendASCII("sub").AppendASCII("file.txt")),
          HandleType::kFile, AccessTrigger::kProgrammaticWrite,
          kBindingContext.frame_id, _))
      .After(save_check)
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));
  EXPECT_CALL(permission_context_,
              NotifyEntryMoved(test_src_storage_key_.origin(),
                               PathInfo(source_dir), PathInfo(moved_dir)));

  EXPECT_EQ(
      MoveDirectory(source_dir, dest_dir, moved_dir.BaseName().AsUTF8Unsafe())
          ->status,
      blink::mojom::FileSystemAccessStatus::kOk);
  EXPECT_TRUE(
      base::PathExists(moved_dir.AppendASCII("sub").AppendASCII("file.txt")));
  EXPECT_FALSE(base::PathExists(source_dir));
}

TEST_F(FileSystemAccessDirectoryHandleImplTest,
       RenameFailsWhenDescendantIsBlocked) {
  base::FilePath source_dir = dir_.GetPath().AppendASCII("staging.git");
  ASSERT_TRUE(base::CreateDirectory(source_dir));
  base::FilePath source_config = source_dir.AppendASCII("config");
  ASSERT_TRUE(base::WriteFile(source_config, "[core]\n"));
  base::FilePath renamed_dir = dir_.GetPath().AppendASCII(".git");

  auto handle =
      GetHandleWithPermissions(source_dir, /*read=*/true, /*write=*/true);

  EXPECT_CALL(permission_context_, GetReadPermissionGrant)
      .WillOnce(testing::Return(allow_grant_));
  EXPECT_CALL(permission_context_, GetWritePermissionGrant)
      .WillOnce(testing::Return(allow_grant_));
  testing::Expectation source_check =
      EXPECT_CALL(permission_context_,
                  ConfirmSensitiveEntryAccess_(
                      test_src_storage_key_.origin(), PathInfo(source_dir),
                      HandleType::kDirectory, AccessTrigger::kProgrammaticWrite,
                      kBindingContext.frame_id, _))
          .WillOnce(
              base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));
  testing::Expectation save_check =
      EXPECT_CALL(permission_context_,
                  ConfirmSensitiveEntryAccess_(
                      test_src_storage_key_.origin(), PathInfo(renamed_dir),
                      HandleType::kDirectory, AccessTrigger::kSave,
                      kBindingContext.frame_id, _))
          .After(source_check)
          .WillOnce(
              base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));
  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          test_src_storage_key_.origin(),
          PathInfo(renamed_dir.AppendASCII("config")), HandleType::kFile,
          AccessTrigger::kProgrammaticWrite, kBindingContext.frame_id, _))
      .After(save_check)
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAbort));

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Rename(renamed_dir.BaseName().AsUTF8Unsafe(), future.GetCallback());
  EXPECT_EQ(future.Get()->status,
            blink::mojom::FileSystemAccessStatus::kInvalidArgument);
  EXPECT_TRUE(base::PathExists(source_config));
  EXPECT_FALSE(base::PathExists(renamed_dir));
}

TEST_F(FileSystemAccessDirectoryHandleImplTest,
       MoveSkipsDescendantChecksWithoutWriteBlocklistCheck) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kFileSystemAccessWriteBlocklistCheck);

  base::FilePath source_dir = dir_.GetPath().AppendASCII("source.d");
  base::FilePath source_sub_dir = source_dir.AppendASCII("sub");
  ASSERT_TRUE(base::CreateDirectory(source_sub_dir));
  ASSERT_TRUE(base::WriteFile(source_sub_dir.AppendASCII("file.txt"), "data"));

  base::FilePath dest_dir = dir_.GetPath().AppendASCII("dest");
  ASSERT_TRUE(base::CreateDirectory(dest_dir));
  base::FilePath moved_dir = dest_dir.AppendASCII("moved.d");

  testing::Expectation source_check =
      EXPECT_CALL(permission_context_,
                  ConfirmSensitiveEntryAccess_(
                      test_src_storage_key_.origin(), PathInfo(source_dir),
                      HandleType::kDirectory, AccessTrigger::kProgrammaticWrite,
                      kBindingContext.frame_id, _))
          .WillOnce(
              base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));
  // `StrictMock` verifies no descendant `kProgrammaticWrite` checks occur.
  EXPECT_CALL(permission_context_,
              ConfirmSensitiveEntryAccess_(
                  test_src_storage_key_.origin(), PathInfo(moved_dir),
                  HandleType::kDirectory, AccessTrigger::kSave,
                  kBindingContext.frame_id, _))
      .After(source_check)
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));
  EXPECT_CALL(permission_context_,
              NotifyEntryMoved(test_src_storage_key_.origin(),
                               PathInfo(source_dir), PathInfo(moved_dir)));

  EXPECT_EQ(
      MoveDirectory(source_dir, dest_dir, moved_dir.BaseName().AsUTF8Unsafe())
          ->status,
      blink::mojom::FileSystemAccessStatus::kOk);
  EXPECT_TRUE(
      base::PathExists(moved_dir.AppendASCII("sub").AppendASCII("file.txt")));
  EXPECT_FALSE(base::PathExists(source_dir));
}

TEST_F(FileSystemAccessDirectoryHandleImplTest, MoveFromExternalPathFails) {
  storage::ExternalMountPoints* mount_points =
      storage::ExternalMountPoints::GetSystemInstance();
  constexpr char kMountName[] = "ext_move_test_mount";
  mount_points->RevokeFileSystem(kMountName);
  ASSERT_TRUE(mount_points->RegisterFileSystem(
      kMountName, storage::kFileSystemTypeTest,
      storage::FileSystemMountOption(), base::FilePath()));
  base::ScopedClosureRunner revoke_mount(base::BindOnce(
      base::IgnoreResult(&storage::ExternalMountPoints::RevokeFileSystem),
      base::Unretained(mount_points), kMountName));

  base::FilePath virtual_root = mount_points->CreateVirtualRootPath(kMountName);
  storage::FileSystemURL source_url = manager_->CreateFileSystemURLFromPath(
      PathInfo(PathType::kExternal, virtual_root.AppendASCII("source.d")));
  ASSERT_EQ(base::File::FILE_OK, storage::AsyncFileTestHelper::CreateDirectory(
                                     file_system_context_.get(), source_url));
  auto handle = std::make_unique<FileSystemAccessDirectoryHandleImpl>(
      manager_.get(), kBindingContext, source_url,
      FileSystemAccessManagerImpl::SharedHandleState(allow_grant_,
                                                     allow_grant_));

  base::FilePath dest_dir = dir_.GetPath().AppendASCII("dest");
  ASSERT_TRUE(base::CreateDirectory(dest_dir));
  base::FilePath moved_dir = dest_dir.AppendASCII("moved.d");
  auto dest_dir_handle =
      GetHandleWithPermissions(dest_dir, /*read=*/true, /*write=*/true);

  testing::Expectation source_check =
      EXPECT_CALL(permission_context_,
                  ConfirmSensitiveEntryAccess_(
                      test_src_storage_key_.origin(),
                      PathInfo(PathType::kExternal,
                               virtual_root.AppendASCII("source.d")),
                      HandleType::kDirectory, AccessTrigger::kProgrammaticWrite,
                      kBindingContext.frame_id, _))
          .WillOnce(
              base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));
  EXPECT_CALL(permission_context_,
              ConfirmSensitiveEntryAccess_(
                  test_src_storage_key_.origin(), PathInfo(moved_dir),
                  HandleType::kDirectory, AccessTrigger::kSave,
                  kBindingContext.frame_id, _))
      .After(source_check)
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> dest_token;
  manager_->CreateTransferToken(*dest_dir_handle,
                                dest_token.InitWithNewPipeAndPassReceiver());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Move(std::move(dest_token), moved_dir.BaseName().AsUTF8Unsafe(),
               future.GetCallback());
  EXPECT_EQ(future.Get()->status,
            blink::mojom::FileSystemAccessStatus::kInvalidArgument);
  EXPECT_TRUE(storage::AsyncFileTestHelper::DirectoryExists(
      file_system_context_.get(), source_url));
  EXPECT_FALSE(base::PathExists(moved_dir));
}

#if BUILDFLAG(IS_POSIX)
TEST_F(FileSystemAccessDirectoryHandleImplTest,
       MoveChecksSymlinkDescendantAsFile) {
  base::FilePath target_dir = dir_.GetPath().AppendASCII("target");
  ASSERT_TRUE(base::CreateDirectory(target_dir));
  ASSERT_TRUE(base::WriteFile(target_dir.AppendASCII("inner.txt"), "secret"));

  base::FilePath source_dir = dir_.GetPath().AppendASCII("source.d");
  ASSERT_TRUE(base::CreateDirectory(source_dir));
  ASSERT_TRUE(
      base::CreateSymbolicLink(target_dir, source_dir.AppendASCII("link")));

  base::FilePath dest_dir = dir_.GetPath().AppendASCII("dest");
  ASSERT_TRUE(base::CreateDirectory(dest_dir));
  base::FilePath moved_dir = dest_dir.AppendASCII("moved.d");

  testing::Expectation source_check =
      EXPECT_CALL(permission_context_,
                  ConfirmSensitiveEntryAccess_(
                      test_src_storage_key_.origin(), PathInfo(source_dir),
                      HandleType::kDirectory, AccessTrigger::kProgrammaticWrite,
                      kBindingContext.frame_id, _))
          .WillOnce(
              base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));
  testing::Expectation save_check =
      EXPECT_CALL(permission_context_,
                  ConfirmSensitiveEntryAccess_(
                      test_src_storage_key_.origin(), PathInfo(moved_dir),
                      HandleType::kDirectory, AccessTrigger::kSave,
                      kBindingContext.frame_id, _))
          .After(source_check)
          .WillOnce(
              base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));
  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          test_src_storage_key_.origin(),
          PathInfo(moved_dir.AppendASCII("link")), HandleType::kFile,
          AccessTrigger::kProgrammaticWrite, kBindingContext.frame_id, _))
      .After(save_check)
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));
  EXPECT_CALL(permission_context_,
              NotifyEntryMoved(test_src_storage_key_.origin(),
                               PathInfo(source_dir), PathInfo(moved_dir)));

  EXPECT_EQ(
      MoveDirectory(source_dir, dest_dir, moved_dir.BaseName().AsUTF8Unsafe())
          ->status,
      blink::mojom::FileSystemAccessStatus::kOk);
  EXPECT_TRUE(base::IsLink(moved_dir.AppendASCII("link")));
  EXPECT_TRUE(base::PathExists(target_dir.AppendASCII("inner.txt")));
  EXPECT_FALSE(base::PathExists(source_dir));
}

TEST_F(FileSystemAccessDirectoryHandleImplTest,
       MoveFailsWhenDescendantCannotBeListed) {
  if (geteuid() == 0) {
    GTEST_SKIP() << "Root ignores directory permission bits.";
  }

  for (int mode : {0000, 0400}) {
    SCOPED_TRACE(mode == 0000 ? "0000" : "0400");

    base::FilePath source_dir = dir_.GetPath().AppendASCII("source.d");
    base::FilePath locked_dir = source_dir.AppendASCII("locked");
    ASSERT_TRUE(base::CreateDirectory(locked_dir));
    ASSERT_TRUE(base::WriteFile(locked_dir.AppendASCII("file.txt"), "data"));
    ASSERT_TRUE(base::SetPosixFilePermissions(locked_dir, mode));
    base::ScopedClosureRunner restore_permissions(base::BindOnce(
        [](const base::FilePath& path) {
          EXPECT_TRUE(base::SetPosixFilePermissions(path, 0700));
        },
        locked_dir));

    base::FilePath dest_dir = dir_.GetPath().AppendASCII("dest");
    ASSERT_TRUE(base::CreateDirectory(dest_dir));
    base::FilePath moved_dir = dest_dir.AppendASCII("moved.d");

    testing::Expectation source_check =
        EXPECT_CALL(
            permission_context_,
            ConfirmSensitiveEntryAccess_(
                test_src_storage_key_.origin(), PathInfo(source_dir),
                HandleType::kDirectory, AccessTrigger::kProgrammaticWrite,
                kBindingContext.frame_id, _))
            .WillOnce(
                base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));
    EXPECT_CALL(permission_context_,
                ConfirmSensitiveEntryAccess_(
                    test_src_storage_key_.origin(), PathInfo(moved_dir),
                    HandleType::kDirectory, AccessTrigger::kSave,
                    kBindingContext.frame_id, _))
        .After(source_check)
        .WillOnce(
            base::test::RunOnceCallback<5>(SensitiveEntryResult::kAllowed));

    EXPECT_EQ(
        MoveDirectory(source_dir, dest_dir, moved_dir.BaseName().AsUTF8Unsafe())
            ->status,
        blink::mojom::FileSystemAccessStatus::kInvalidArgument);
    EXPECT_TRUE(base::PathExists(source_dir));
    EXPECT_FALSE(base::PathExists(moved_dir));
  }
}
#endif  // BUILDFLAG(IS_POSIX)

// Tests for `FileSystemAccessDirectoryHandleImpl::Remove()`.
class FileSystemAccessDirectoryHandleImplRemoveTest
    : public FileSystemAccessDirectoryHandleImplPermissionTestBase,
      public testing::WithParamInterface<WriteModeTestParams> {
 public:
  FileSystemAccessDirectoryHandleImplRemoveTest() {
    if (GetParam().is_feature_enabled) {
      scoped_feature_list_.InitWithFeatures(
          {blink::features::kFileSystemAccessWriteMode,
           blink::features::kFileSystemAccessRevokeReadOnRemove},
          {});
    } else {
      scoped_feature_list_.InitWithFeatures(
          {}, {blink::features::kFileSystemAccessWriteMode,
               blink::features::kFileSystemAccessRevokeReadOnRemove});
    }
  }

  // testing::Test:
  void SetUp() override {
    FileSystemAccessDirectoryHandleImplPermissionTestBase::SetUp();
    EXPECT_CALL(permission_context_,
                ConfirmSensitiveEntryAccess_(
                    _, _, _, AccessTrigger::kProgrammaticWrite, _, _))
        .WillRepeatedly(base::test::RunOnceCallbackRepeatedly<5>(
            SensitiveEntryResult::kAllowed));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Verifies that `Remove` returns a permission denied error when the handle does
// not have write access.
TEST_P(FileSystemAccessDirectoryHandleImplRemoveTest, NoWriteAccess) {
  base::FilePath dir = dir_.GetPath().AppendASCII("dirname");
  ASSERT_TRUE(base::CreateDirectory(dir));

  auto handle = GetHandleWithPermissions(dir, /*read=*/true, /*write=*/false);

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Remove(
      /*recurse=*/false, future.GetCallback());
  EXPECT_EQ(future.Get()->status,
            blink::mojom::FileSystemAccessStatus::kPermissionDenied);
  EXPECT_TRUE(base::DirectoryExists(dir));
}

// Verifies that `Remove` successfully removes a directory when the handle has
// write access.
TEST_P(FileSystemAccessDirectoryHandleImplRemoveTest, HasWriteAccess) {
  base::FilePath dir = dir_.GetPath().AppendASCII("dirname");
  ASSERT_TRUE(base::CreateDirectory(dir));

  if (GetParam().is_feature_enabled) {
    EXPECT_CALL(permission_context_, NotifyEntryRemovalAttempted(_, _))
        .Times(1);
  }

  auto handle = GetHandleWithPermissions(dir, /*read=*/true, /*write=*/true);

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Remove(
      /*recurse=*/false, future.GetCallback());
  EXPECT_EQ(future.Get()->status, blink::mojom::FileSystemAccessStatus::kOk);
  EXPECT_FALSE(base::DirectoryExists(dir));
}

// Verifies that `Remove` with `recurse=true` successfully removes a non-empty
// directory.
TEST_P(FileSystemAccessDirectoryHandleImplRemoveTest, Recurse_NonEmpty) {
  base::FilePath dir = dir_.GetPath().AppendASCII("dirname");
  ASSERT_TRUE(base::CreateDirectory(dir));
  base::FilePath file = dir.AppendASCII("test_file.txt");
  ASSERT_TRUE(base::WriteFile(file, "test data"));
  if (GetParam().is_feature_enabled) {
    EXPECT_CALL(permission_context_, NotifyEntryRemovalAttempted(_, _))
        .Times(1);
  }

  auto handle = GetHandleWithPermissions(dir, /*read=*/true, /*write=*/true);

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Remove(
      /*recurse=*/true, future.GetCallback());
  EXPECT_EQ(future.Get()->status, blink::mojom::FileSystemAccessStatus::kOk);
  EXPECT_FALSE(base::DirectoryExists(dir));
}

// Verifies that `Remove` with `recurse=false` fails to remove a non-empty
// directory.
TEST_P(FileSystemAccessDirectoryHandleImplRemoveTest, NoRecurse_NonEmpty) {
  base::FilePath dir = dir_.GetPath().AppendASCII("dirname");
  ASSERT_TRUE(base::CreateDirectory(dir));
  base::FilePath file = dir.AppendASCII("test_file.txt");
  ASSERT_TRUE(base::WriteFile(file, "test data"));

  auto handle = GetHandleWithPermissions(dir, /*read=*/true, /*write=*/true);

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Remove(
      /*recurse=*/false, future.GetCallback());
  EXPECT_EQ(future.Get()->status,
            blink::mojom::FileSystemAccessStatus::kFileError);
  EXPECT_TRUE(base::DirectoryExists(dir));
}

// Verifies that `Remove` fails when the directory does not exist.
TEST_P(FileSystemAccessDirectoryHandleImplRemoveTest, NonExistent) {
  base::FilePath dir = dir_.GetPath().AppendASCII("non_existent_dir");
  auto handle = GetHandleWithPermissions(dir, /*read=*/true, /*write=*/true);

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Remove(
      /*recurse=*/false, future.GetCallback());
  EXPECT_EQ(future.Get()->status,
            blink::mojom::FileSystemAccessStatus::kFileError);
}

TEST_P(FileSystemAccessDirectoryHandleImplRemoveTest, Recurse_NonExistent) {
  const base::FilePath dir = dir_.GetPath().AppendASCII("non_existent_dir");
  auto handle = GetHandleWithPermissions(dir, /*read=*/true, /*write=*/true);
  if (GetParam().is_feature_enabled) {
    EXPECT_CALL(permission_context_,
                NotifyEntryRemovalAttempted(_, PathInfo(dir)));
  }

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Remove(/*recurse=*/true, future.GetCallback());

  EXPECT_EQ(future.Get()->file_error, base::File::FILE_ERROR_NOT_FOUND);
}

// Verifies that `Remove()` requests the correct permissions before removing a
// directory. When `kFileSystemAccessWriteMode` is
// - disabled: it should request both read and write permissions.
// - enabled: it should only request write permission.
TEST_P(FileSystemAccessDirectoryHandleImplRemoveTest,
       RequestsCorrectPermissions) {
  auto handle = CreateHandle();
  auto test_dir_path = dir_.GetPath().AppendASCII("test_dir");

  if (GetParam().is_feature_enabled) {
    EXPECT_CALL(permission_context_, NotifyEntryRemovalAttempted(_, _))
        .Times(1);
  } else {
    SetUpGrantExpectations(*mock_read_grant_, PermissionStatus::GRANTED,
                           FileSystemAccessPermissionGrant::
                               PermissionRequestOutcome::kUserGranted);
  }
  SetUpGrantExpectations(
      *mock_write_grant_, PermissionStatus::GRANTED,
      FileSystemAccessPermissionGrant::PermissionRequestOutcome::kUserGranted);

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Remove(/*recurse=*/false, future.GetCallback());
  EXPECT_EQ(future.Get()->status, blink::mojom::FileSystemAccessStatus::kOk);
  EXPECT_FALSE(base::PathExists(test_dir_path));
}

TEST_P(FileSystemAccessDirectoryHandleImplRemoveTest, SensitiveEntryBlocked) {
  base::FilePath dir = dir_.GetPath().AppendASCII("blocked_dir");
  ASSERT_TRUE(base::CreateDirectory(dir));
  auto handle = GetHandleWithPermissions(dir, /*read=*/true, /*write=*/true);

  EXPECT_CALL(permission_context_, ConfirmSensitiveEntryAccess_(
                                       _, PathInfo(dir), HandleType::kDirectory,
                                       AccessTrigger::kProgrammaticWrite, _, _))
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAbort));

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Remove(/*recurse=*/false, future.GetCallback());
  EXPECT_EQ(future.Get()->status,
            blink::mojom::FileSystemAccessStatus::kSecurityError);
  EXPECT_TRUE(base::DirectoryExists(dir));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    FileSystemAccessDirectoryHandleImplRemoveTest,
    testing::ValuesIn(kTestParams),
    [](const testing::TestParamInfo<WriteModeTestParams>& info) {
      return info.param.test_name_suffix;
    });

// TODO(crbug.com/40276567): Verifies that `Remove` fails when called on a file
// handle.

// Tests for `FileSystemAccessDirectoryHandleImpl::RemoveEntry()`.
class FileSystemAccessDirectoryHandleImplRemoveEntryTest
    : public FileSystemAccessDirectoryHandleImplPermissionTestBase,
      public testing::WithParamInterface<WriteModeTestParams> {
 public:
  FileSystemAccessDirectoryHandleImplRemoveEntryTest() {
    if (GetParam().is_feature_enabled) {
      scoped_feature_list_.InitWithFeatures(
          {blink::features::kFileSystemAccessWriteMode,
           blink::features::kFileSystemAccessRevokeReadOnRemove},
          {});
    } else {
      scoped_feature_list_.InitWithFeatures(
          {}, {blink::features::kFileSystemAccessWriteMode,
               blink::features::kFileSystemAccessRevokeReadOnRemove});
    }
  }

  // testing::Test:
  void SetUp() override {
    FileSystemAccessDirectoryHandleImplPermissionTestBase::SetUp();
    EXPECT_CALL(permission_context_,
                ConfirmSensitiveEntryAccess_(
                    _, _, _, AccessTrigger::kProgrammaticWrite, _, _))
        .WillRepeatedly(base::test::RunOnceCallbackRepeatedly<5>(
            SensitiveEntryResult::kAllowed));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Covers various scenarios for `RemoveEntry`, including removing an unlocked
// file, attempting to remove a file with an exclusive lock, and attempting to
// remove a file with a WFS siloed lock.
TEST_P(FileSystemAccessDirectoryHandleImplRemoveEntryTest, RemoveEntry) {
  base::FilePath dir = dir_.GetPath().AppendASCII("dirname");
  ASSERT_TRUE(base::CreateDirectory(dir));
  base::FilePath file;
  storage::FileSystemURL file_url;
  base::CreateTemporaryFileInDir(dir, &file);

  auto handle = GetHandleWithPermissions(dir, /*read=*/true, /*write=*/true);

  LockType exclusive_lock_type = manager_->GetExclusiveLockType();
  LockType wfs_siloed_lock_type = manager_->GetWFSSiloedLockType();

  if (GetParam().is_feature_enabled) {
    EXPECT_CALL(permission_context_, NotifyEntryRemovalAttempted(_, _))
        .Times(1);
  }

  // Calling removeEntry() on an unlocked file should succeed.
  {
    base::CreateTemporaryFileInDir(dir, &file);
    auto base_name = storage::FilePathToString(file.BaseName());
    EXPECT_EQ(handle->GetChildURL(base_name, &file_url)->file_error,
              base::File::Error::FILE_OK);

    base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
    handle->RemoveEntry(base_name,
                        /*recurse=*/false, future.GetCallback());
    EXPECT_EQ(future.Get()->status, blink::mojom::FileSystemAccessStatus::kOk);
    EXPECT_FALSE(base::PathExists(file));
    // The lock acquired during the operation should be released by the time the
    // callback runs.
    EXPECT_TRUE(TakeLockSync(kBindingContext, file_url, exclusive_lock_type));
  }

  // Acquire an exclusive lock on a file before removing to simulate when the
  // file has an open access handle. This should fail.
  {
    base::CreateTemporaryFileInDir(dir, &file);
    auto base_name = storage::FilePathToString(file.BaseName());
    EXPECT_EQ(handle->GetChildURL(base_name, &file_url)->file_error,
              base::File::Error::FILE_OK);
    auto lock = TakeLockSync(kBindingContext, file_url, exclusive_lock_type);
    EXPECT_TRUE(lock);

    base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
    handle->RemoveEntry(base_name,
                        /*recurse=*/false, future.GetCallback());
    EXPECT_EQ(
        future.Get()->status,
        blink::mojom::FileSystemAccessStatus::kNoModificationAllowedError);
    EXPECT_TRUE(base::PathExists(file));
  }

  // Acquire a wfs siloed lock on a file before removing to simulate when the
  // file has an open writable. This should also fail.
  {
    base::CreateTemporaryFileInDir(dir, &file);
    auto base_name = storage::FilePathToString(file.BaseName());
    EXPECT_EQ(handle->GetChildURL(base_name, &file_url)->file_error,
              base::File::Error::FILE_OK);
    auto lock = TakeLockSync(kBindingContext, file_url, wfs_siloed_lock_type);
    ASSERT_TRUE(lock);
    EXPECT_TRUE(lock->type() == wfs_siloed_lock_type);

    base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
    handle->RemoveEntry(base_name,
                        /*recurse=*/false, future.GetCallback());
    EXPECT_EQ(
        future.Get()->status,
        blink::mojom::FileSystemAccessStatus::kNoModificationAllowedError);
    EXPECT_TRUE(base::PathExists(file));
  }
}

// Verifies that `RemoveEntry` fails with an invalid file name.
TEST_P(FileSystemAccessDirectoryHandleImplRemoveEntryTest, InvalidName) {
  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle_->RemoveEntry("invalid:name", /*recurse=*/false, future.GetCallback());

  EXPECT_EQ(future.Get()->status,
            blink::mojom::FileSystemAccessStatus::kInvalidArgument);
}

// Verifies that `RemoveEntry` fails when the entry does not exist.
TEST_P(FileSystemAccessDirectoryHandleImplRemoveEntryTest, NonExistent) {
  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle_->RemoveEntry("non_existent_file", /*recurse=*/false,
                       future.GetCallback());

  EXPECT_EQ(future.Get()->file_error, base::File::FILE_ERROR_NOT_FOUND);
}

// Verifies that `RemoveEntry` fails when the handle does not have write
// access.
TEST_P(FileSystemAccessDirectoryHandleImplRemoveEntryTest, NoWriteAccess) {
  base::FilePath file_path = dir_.GetPath().AppendASCII("test_file.txt");
  ASSERT_TRUE(base::WriteFile(file_path, "test data"));

  auto handle =
      GetHandleWithPermissions(dir_.GetPath(), /*read=*/true, /*write=*/false);

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->RemoveEntry("test_file.txt", /*recurse=*/false, future.GetCallback());

  EXPECT_EQ(future.Get()->status,
            blink::mojom::FileSystemAccessStatus::kPermissionDenied);
  EXPECT_TRUE(base::PathExists(file_path));
}

// Verifies that `RemoveEntry` with `recurse=true` successfully removes a
// non-empty directory.
TEST_P(FileSystemAccessDirectoryHandleImplRemoveEntryTest,
       Recurse_NonEmptyDirectory) {
  base::FilePath subdir_path = dir_.GetPath().AppendASCII("subdir");
  ASSERT_TRUE(base::CreateDirectory(subdir_path));
  base::FilePath file_path = subdir_path.AppendASCII("test_file.txt");
  ASSERT_TRUE(base::WriteFile(file_path, "test data"));
  if (GetParam().is_feature_enabled) {
    EXPECT_CALL(permission_context_, NotifyEntryRemovalAttempted(_, _))
        .Times(1);
  }

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle_->RemoveEntry("subdir", /*recurse=*/true, future.GetCallback());

  EXPECT_EQ(future.Get()->status, blink::mojom::FileSystemAccessStatus::kOk);
  EXPECT_FALSE(base::DirectoryExists(subdir_path));
}

// Verifies that `RemoveEntry` with `recurse=false` fails to remove a non-empty
// directory.
TEST_P(FileSystemAccessDirectoryHandleImplRemoveEntryTest,
       NoRecurse_NonEmptyDirectory) {
  base::FilePath subdir_path = dir_.GetPath().AppendASCII("subdir");
  ASSERT_TRUE(base::CreateDirectory(subdir_path));
  base::FilePath file_path = subdir_path.AppendASCII("test_file.txt");
  ASSERT_TRUE(base::WriteFile(file_path, "test data"));

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle_->RemoveEntry("subdir", /*recurse=*/false, future.GetCallback());

  EXPECT_EQ(future.Get()->status,
            blink::mojom::FileSystemAccessStatus::kFileError);
  EXPECT_TRUE(base::DirectoryExists(subdir_path));
}

// Verifies that `RemoveEntry()` requests the correct permissions before
// removing an entry. When `kFileSystemAccessWriteMode` is
// - disabled: it should request both read and write permissions.
// - enabled: it should only request write permission.
TEST_P(FileSystemAccessDirectoryHandleImplRemoveEntryTest,
       RequestsCorrectPermissions) {
  auto handle = CreateHandle();
  base::FilePath test_dir = dir_.GetPath().AppendASCII("test_dir");
  base::FilePath file_path = test_dir.AppendASCII("test_file.txt");
  ASSERT_TRUE(base::WriteFile(file_path, "test data"));

  if (GetParam().is_feature_enabled) {
    EXPECT_CALL(permission_context_, NotifyEntryRemovalAttempted(_, _))
        .Times(1);
  } else {
    SetUpGrantExpectations(*mock_read_grant_, PermissionStatus::GRANTED,
                           FileSystemAccessPermissionGrant::
                               PermissionRequestOutcome::kUserGranted);
  }
  SetUpGrantExpectations(
      *mock_write_grant_, PermissionStatus::GRANTED,
      FileSystemAccessPermissionGrant::PermissionRequestOutcome::kUserGranted);

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->RemoveEntry("test_file.txt", /*recurse=*/false, future.GetCallback());
  EXPECT_EQ(future.Get()->status, blink::mojom::FileSystemAccessStatus::kOk);
  EXPECT_FALSE(base::PathExists(file_path));
}

TEST_P(FileSystemAccessDirectoryHandleImplRemoveEntryTest,
       SensitiveEntryBlocked) {
  base::FilePath file_path = dir_.GetPath().AppendASCII("blocked.txt");
  ASSERT_TRUE(base::WriteFile(file_path, "keep"));

  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(_, PathInfo(file_path), HandleType::kFile,
                                   AccessTrigger::kProgrammaticWrite, _, _))
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAbort));

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle_->RemoveEntry("blocked.txt", /*recurse=*/false, future.GetCallback());
  EXPECT_EQ(future.Get()->status,
            blink::mojom::FileSystemAccessStatus::kSecurityError);
  EXPECT_TRUE(base::PathExists(file_path));
}

TEST_P(FileSystemAccessDirectoryHandleImplRemoveEntryTest,
       SensitiveDirectoryEntryBlocked) {
  base::FilePath subdir_path = dir_.GetPath().AppendASCII("blocked_dir");
  ASSERT_TRUE(base::CreateDirectory(subdir_path));

  EXPECT_CALL(permission_context_,
              ConfirmSensitiveEntryAccess_(
                  _, PathInfo(subdir_path), HandleType::kDirectory,
                  AccessTrigger::kProgrammaticWrite, _, _))
      .WillOnce(base::test::RunOnceCallback<5>(SensitiveEntryResult::kAbort));

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle_->RemoveEntry("blocked_dir", /*recurse=*/true, future.GetCallback());
  EXPECT_EQ(future.Get()->status,
            blink::mojom::FileSystemAccessStatus::kSecurityError);
  EXPECT_TRUE(base::DirectoryExists(subdir_path));

  storage::FileSystemURL subdir_url;
  ASSERT_EQ(handle_->GetChildURL("blocked_dir", &subdir_url)->file_error,
            base::File::Error::FILE_OK);
  EXPECT_TRUE(TakeLockSync(kBindingContext, subdir_url,
                           manager_->GetExclusiveLockType()));
}

TEST_P(FileSystemAccessDirectoryHandleImplRemoveEntryTest,
       RemoveAndMoveSourceBlocklistCheckDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kFileSystemAccessRemoveAndMoveSourceBlocklistCheck);

  base::FilePath file_path = dir_.GetPath().AppendASCII("allowed.txt");
  ASSERT_TRUE(base::WriteFile(file_path, "data"));

  EXPECT_CALL(permission_context_, ConfirmSensitiveEntryAccess_).Times(0);
  if (GetParam().is_feature_enabled) {
    EXPECT_CALL(permission_context_, NotifyEntryRemovalAttempted(_, _))
        .Times(1);
  }

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle_->RemoveEntry("allowed.txt", /*recurse=*/false, future.GetCallback());
  EXPECT_EQ(future.Get()->status, blink::mojom::FileSystemAccessStatus::kOk);
  EXPECT_FALSE(base::PathExists(file_path));
}

TEST_P(FileSystemAccessDirectoryHandleImplRemoveEntryTest,
       ExternalMountSkipsBlocklistCheck) {
  storage::ExternalMountPoints* mount_points =
      storage::ExternalMountPoints::GetSystemInstance();
  constexpr char kMountName[] = "ext_remove_test_mount";
  mount_points->RevokeFileSystem(kMountName);
  ASSERT_TRUE(mount_points->RegisterFileSystem(
      kMountName, storage::kFileSystemTypeTest,
      storage::FileSystemMountOption(), base::FilePath()));
  base::ScopedClosureRunner revoke_mount(base::BindOnce(
      base::IgnoreResult(&storage::ExternalMountPoints::RevokeFileSystem),
      base::Unretained(mount_points), kMountName));

  base::FilePath virtual_root = mount_points->CreateVirtualRootPath(kMountName);
  storage::FileSystemURL dir_url = manager_->CreateFileSystemURLFromPath(
      PathInfo(PathType::kExternal, virtual_root));
  storage::FileSystemURL file_url = manager_->CreateFileSystemURLFromPath(
      PathInfo(PathType::kExternal, virtual_root.AppendASCII("entry.txt")));
  ASSERT_EQ(base::File::FILE_OK, storage::AsyncFileTestHelper::CreateFile(
                                     file_system_context_.get(), file_url));
  auto handle = std::make_unique<FileSystemAccessDirectoryHandleImpl>(
      manager_.get(), kBindingContext, dir_url,
      FileSystemAccessManagerImpl::SharedHandleState(allow_grant_,
                                                     allow_grant_));

  EXPECT_CALL(permission_context_, ConfirmSensitiveEntryAccess_).Times(0);
  // `DidRemove` skips `NotifyEntryRemovalAttempted` for `kFileSystemTypeTest`
  // because `ShouldTrackUsage()` returns false.
  EXPECT_CALL(permission_context_, NotifyEntryRemovalAttempted(_, _)).Times(0);

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->RemoveEntry("entry.txt", /*recurse=*/false, future.GetCallback());
  EXPECT_EQ(future.Get()->status, blink::mojom::FileSystemAccessStatus::kOk);
  EXPECT_FALSE(storage::AsyncFileTestHelper::FileExists(
      file_system_context_.get(), file_url,
      storage::AsyncFileTestHelper::kDontCheckSize));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    FileSystemAccessDirectoryHandleImplRemoveEntryTest,
    testing::ValuesIn(kTestParams),
    [](const testing::TestParamInfo<WriteModeTestParams>& info) {
      return info.param.test_name_suffix;
    });

TEST_F(FileSystemAccessDirectoryHandleImplTest, GetChildURL_CustomBucket) {
  base::FilePath dir = dir_.GetPath().AppendASCII("dirname");
  ASSERT_TRUE(base::CreateDirectory(dir));
  base::FilePath file;
  base::CreateTemporaryFileInDir(dir, &file);
  auto base_name = storage::FilePathToString(file.BaseName());
  storage::FileSystemURL file_url;

  auto default_handle =
      GetHandleWithPermissions(dir, /*read=*/true, /*write=*/true);
  EXPECT_EQ(default_handle->GetChildURL(base_name, &file_url)->file_error,
            base::File::Error::FILE_OK);
  EXPECT_FALSE(file_url.bucket());

  const auto custom_bucket = storage::BucketLocator(
      storage::BucketId(1),
      blink::StorageKey::CreateFromStringForTesting("http://example/"),
      /*is_default=*/false);
  auto custom_handle =
      GetHandleWithPermissions(dir, /*read=*/true, /*write=*/true,
                               /*url_bucket_override=*/custom_bucket);
  EXPECT_EQ(custom_handle->GetChildURL(base_name, &file_url)->file_error,
            base::File::Error::FILE_OK);
  EXPECT_TRUE(file_url.bucket());
  EXPECT_EQ(file_url.bucket().value(), custom_bucket);
}

#if BUILDFLAG(IS_LINUX)
TEST_F(FileSystemAccessDirectoryHandleImplTest,
       GetChildURL_NonAsciiNameInCLocale) {
  const base::FilePath parent_path("probe");
  storage::FileSystemURL parent_url =
      file_system_context_->CreateCrackedFileSystemURL(
          test_src_storage_key_, storage::kFileSystemTypeTemporary,
          parent_path);
  parent_url.SetBucket(storage::BucketLocator(
      storage::BucketId(1), test_src_storage_key_, /*is_default=*/true));
  auto handle = std::make_unique<FileSystemAccessDirectoryHandleImpl>(
      manager_.get(), kBindingContext, parent_url,
      FileSystemAccessManagerImpl::SharedHandleState(allow_grant_,
                                                     allow_grant_));

  storage::FileSystemURL child_url;
  {
    base::ScopedLocale locale("C");
    ASSERT_EQ(handle->GetChildURL("テスト用の本", &child_url)->file_error,
              base::File::FILE_OK);
  }
  EXPECT_NE(child_url, parent_url);
  EXPECT_EQ(child_url.virtual_path(), base::FilePath("probe/テスト用の本"));
}

TEST_F(FileSystemAccessDirectoryHandleImplTest,
       GetEntries_PreservesNonAsciiOPFSName) {
  constexpr char kDirectoryName[] = "テスト用の本";

  storage::FileSystemURL root_url =
      file_system_context_->CreateCrackedFileSystemURL(
          test_src_storage_key_, storage::kFileSystemTypeTemporary,
          base::FilePath());
  root_url.SetBucket(storage::BucketLocator(
      storage::BucketId(1), test_src_storage_key_, /*is_default=*/true));
  auto handle = std::make_unique<FileSystemAccessDirectoryHandleImpl>(
      manager_.get(), kBindingContext, root_url,
      FileSystemAccessManagerImpl::SharedHandleState(allow_grant_,
                                                     allow_grant_));

  std::vector<blink::mojom::FileSystemAccessEntryPtr> entries;
  blink::mojom::FileSystemAccessErrorPtr result;
  {
    base::ScopedLocale locale("C");

    base::test::TestFuture<
        blink::mojom::FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>>
        create_future;
    handle->GetDirectory(kDirectoryName, /*create=*/true,
                         create_future.GetCallback());
    ASSERT_EQ(create_future.Get<0>()->status,
              blink::mojom::FileSystemAccessStatus::kOk);
    ASSERT_TRUE(create_future.Get<1>().is_valid());

    base::RunLoop loop;
    mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryEntriesListener>
        listener;
    mojo::MakeSelfOwnedReceiver(
        std::make_unique<TestFileSystemAccessDirectoryEntriesListener>(
            &entries, &result, loop.QuitClosure()),
        listener.InitWithNewPipeAndPassReceiver());
    handle->GetEntries(std::move(listener));
    loop.Run();
  }

  ASSERT_TRUE(result);
  ASSERT_EQ(result->status, blink::mojom::FileSystemAccessStatus::kOk);
  ASSERT_EQ(entries.size(), 1u);
  ASSERT_TRUE(entries[0]->entry_handle->is_directory());
  EXPECT_EQ(entries[0]->name, kDirectoryName);
}
#endif  // BUILDFLAG(IS_LINUX)

// Tests for `FileSystemAccessDirectoryHandleImpl::GetPermissionStatus()`.
class FileSystemAccessDirectoryHandleImplGetPermissionStatusTest
    : public FileSystemAccessDirectoryHandleImplPermissionTestBase {};

TEST_F(FileSystemAccessDirectoryHandleImplGetPermissionStatusTest, ReadHandle) {
  auto test_path = dir_.GetPath().AppendASCII("test_dir");
  ASSERT_TRUE(base::CreateDirectory(test_path));

  auto read_only_handle =
      GetHandleWithPermissions(test_path, /*read=*/true, /*write=*/false);

  blink::mojom::PermissionStatus status;
  GetPermissionStatus(read_only_handle.get(),
                      blink::mojom::FileSystemAccessPermissionMode::kRead,
                      &status);
  EXPECT_EQ(status, blink::mojom::PermissionStatus::GRANTED);

  {
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeature(blink::features::kFileSystemAccessWriteMode);
    GetPermissionStatus(read_only_handle.get(),
                        blink::mojom::FileSystemAccessPermissionMode::kWrite,
                        &status);
    EXPECT_EQ(status, blink::mojom::PermissionStatus::DENIED);
  }

  GetPermissionStatus(read_only_handle.get(),
                      blink::mojom::FileSystemAccessPermissionMode::kReadWrite,
                      &status);
  EXPECT_EQ(status, blink::mojom::PermissionStatus::DENIED);
}

TEST_F(FileSystemAccessDirectoryHandleImplGetPermissionStatusTest,
       WriteHandle) {
  auto test_path = dir_.GetPath().AppendASCII("test_dir");
  ASSERT_TRUE(base::CreateDirectory(test_path));

  auto write_handle =
      GetHandleWithPermissions(test_path, /*read=*/false, /*write=*/true);

  blink::mojom::PermissionStatus status;
  GetPermissionStatus(write_handle.get(),
                      blink::mojom::FileSystemAccessPermissionMode::kRead,
                      &status);
  EXPECT_EQ(status, blink::mojom::PermissionStatus::DENIED);

  {
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeature(blink::features::kFileSystemAccessWriteMode);
    GetPermissionStatus(write_handle.get(),
                        blink::mojom::FileSystemAccessPermissionMode::kWrite,
                        &status);
    EXPECT_EQ(status, blink::mojom::PermissionStatus::GRANTED);
  }

  GetPermissionStatus(write_handle.get(),
                      blink::mojom::FileSystemAccessPermissionMode::kReadWrite,
                      &status);
  EXPECT_EQ(status, blink::mojom::PermissionStatus::DENIED);
}

TEST_F(FileSystemAccessDirectoryHandleImplGetPermissionStatusTest,
       ReadWriteHandle) {
  auto test_path = dir_.GetPath().AppendASCII("test_dir");
  ASSERT_TRUE(base::CreateDirectory(test_path));

  auto read_write_handle =
      GetHandleWithPermissions(test_path, /*read=*/true, /*write=*/true);

  blink::mojom::PermissionStatus status;
  GetPermissionStatus(read_write_handle.get(),
                      blink::mojom::FileSystemAccessPermissionMode::kRead,
                      &status);
  EXPECT_EQ(status, blink::mojom::PermissionStatus::GRANTED);

  {
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeature(blink::features::kFileSystemAccessWriteMode);
    GetPermissionStatus(read_write_handle.get(),
                        blink::mojom::FileSystemAccessPermissionMode::kWrite,
                        &status);
    EXPECT_EQ(status, blink::mojom::PermissionStatus::GRANTED);
  }

  GetPermissionStatus(read_write_handle.get(),
                      blink::mojom::FileSystemAccessPermissionMode::kReadWrite,
                      &status);
  EXPECT_EQ(status, blink::mojom::PermissionStatus::GRANTED);
}

// Tests for `FileSystemAccessDirectoryHandleImpl::RequestPermission()`.
class FileSystemAccessDirectoryHandleImplRequestPermissionTest
    : public FileSystemAccessDirectoryHandleImplPermissionTestBase {};

TEST_F(FileSystemAccessDirectoryHandleImplRequestPermissionTest,
       RequestRead_Granted) {
  auto handle = CreateHandle();

  SetUpGrantExpectations(
      *mock_read_grant_, PermissionStatus::GRANTED,
      FileSystemAccessPermissionGrant::PermissionRequestOutcome::kUserGranted);

  EXPECT_THAT(
      RequestPermission(handle.get(),
                        blink::mojom::FileSystemAccessPermissionMode::kRead),
      IsOkAndPermissionStatus(PermissionStatus::GRANTED));
}

TEST_F(FileSystemAccessDirectoryHandleImplRequestPermissionTest,
       RequestRead_Denied) {
  auto handle = CreateHandle();

  SetUpGrantExpectations(
      *mock_read_grant_, PermissionStatus::DENIED,
      FileSystemAccessPermissionGrant::PermissionRequestOutcome::kUserDenied);

  EXPECT_THAT(
      RequestPermission(handle.get(),
                        blink::mojom::FileSystemAccessPermissionMode::kRead),
      IsOkAndPermissionStatus(PermissionStatus::DENIED));
}

TEST_F(FileSystemAccessDirectoryHandleImplRequestPermissionTest,
       RequestReadWrite_Granted) {
  auto handle = CreateHandle();

  SetUpGrantExpectations(
      *mock_read_grant_, PermissionStatus::GRANTED,
      FileSystemAccessPermissionGrant::PermissionRequestOutcome::kUserGranted);
  SetUpGrantExpectations(
      *mock_write_grant_, PermissionStatus::GRANTED,
      FileSystemAccessPermissionGrant::PermissionRequestOutcome::kUserGranted);

  EXPECT_THAT(RequestPermission(
                  handle.get(),
                  blink::mojom::FileSystemAccessPermissionMode::kReadWrite),
              IsOkAndPermissionStatus(PermissionStatus::GRANTED));
}

TEST_F(FileSystemAccessDirectoryHandleImplRequestPermissionTest,
       RequestReadWrite_ReadDenied) {
  auto handle = CreateHandle();

  SetUpGrantExpectations(
      *mock_read_grant_, PermissionStatus::DENIED,
      FileSystemAccessPermissionGrant::PermissionRequestOutcome::kUserDenied);
  SetUpGrantExpectations(
      *mock_write_grant_, PermissionStatus::GRANTED,
      FileSystemAccessPermissionGrant::PermissionRequestOutcome::kUserGranted);

  EXPECT_THAT(RequestPermission(
                  handle.get(),
                  blink::mojom::FileSystemAccessPermissionMode::kReadWrite),
              IsOkAndPermissionStatus(PermissionStatus::DENIED));
}

TEST_F(FileSystemAccessDirectoryHandleImplRequestPermissionTest,
       RequestReadWrite_WriteDenied) {
  auto handle = CreateHandle();

  EXPECT_CALL(*mock_read_grant_, GetStatus())
      .WillRepeatedly(testing::Return(PermissionStatus::GRANTED));
  SetUpGrantExpectations(
      *mock_write_grant_, PermissionStatus::DENIED,
      FileSystemAccessPermissionGrant::PermissionRequestOutcome::kUserDenied);

  EXPECT_THAT(RequestPermission(
                  handle.get(),
                  blink::mojom::FileSystemAccessPermissionMode::kReadWrite),
              IsOkAndPermissionStatus(PermissionStatus::DENIED));
}

TEST_F(FileSystemAccessDirectoryHandleImplRequestPermissionTest,
       RequestWrite_Granted) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(blink::features::kFileSystemAccessWriteMode);
  auto handle = CreateHandle();

  SetUpGrantExpectations(
      *mock_write_grant_, PermissionStatus::GRANTED,
      FileSystemAccessPermissionGrant::PermissionRequestOutcome::kUserGranted);

  EXPECT_THAT(
      RequestPermission(handle.get(),
                        blink::mojom::FileSystemAccessPermissionMode::kWrite),
      IsOkAndPermissionStatus(PermissionStatus::GRANTED));
}

TEST_F(FileSystemAccessDirectoryHandleImplRequestPermissionTest,
       RequestWrite_Denied) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(blink::features::kFileSystemAccessWriteMode);
  auto handle = CreateHandle();

  SetUpGrantExpectations(
      *mock_write_grant_, PermissionStatus::DENIED,
      FileSystemAccessPermissionGrant::PermissionRequestOutcome::kUserDenied);

  EXPECT_THAT(
      RequestPermission(handle.get(),
                        blink::mojom::FileSystemAccessPermissionMode::kWrite),
      IsOkAndPermissionStatus(PermissionStatus::DENIED));
}

#if BUILDFLAG(IS_POSIX)
TEST_F(FileSystemAccessDirectoryHandleImplTest,
       KeptSubdirectoryHandleBlockedAfterRootSymlinkReplacement) {
  const base::FilePath root_path = dir_.GetPath().AppendASCII("root");
  const base::FilePath sub_dir_path = root_path.AppendASCII("sub");
  const base::FilePath outside_dir = dir_.GetPath().AppendASCII("outside");
  const base::FilePath outside_sub_dir = outside_dir.AppendASCII("sub");
  ASSERT_TRUE(base::CreateDirectory(sub_dir_path));
  ASSERT_TRUE(base::CreateDirectory(outside_sub_dir));
  ASSERT_TRUE(base::WriteFile(outside_dir.AppendASCII("secret.txt"), "secret"));
  ASSERT_TRUE(
      base::WriteFile(outside_sub_dir.AppendASCII("secret.txt"), "secret"));

  EXPECT_CALL(permission_context_, ConfirmSensitiveEntryAccess_)
      .WillRepeatedly(base::test::RunOnceCallbackRepeatedly<5>(
          SensitiveEntryResult::kAllowed));

  std::unique_ptr<FileSystemAccessDirectoryHandleImpl> root_handle =
      GetHandleWithPermissions(root_path, /*read=*/true, /*write=*/true);

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>>
      get_dir_future;
  root_handle->GetDirectory("sub", /*create=*/false,
                            get_dir_future.GetCallback());
  auto [get_dir_err, sub_remote] = get_dir_future.Take();
  ASSERT_EQ(get_dir_err->status, blink::mojom::FileSystemAccessStatus::kOk);
  mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle> sub_handle(
      std::move(sub_remote));

  auto expect_blocked = [&sub_handle](const base::FilePath& intact_file) {
    base::test::TestFuture<
        blink::mojom::FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
        get_file_future;
    sub_handle->GetFile("secret.txt", /*create=*/false,
                        get_file_future.GetCallback());
    EXPECT_EQ(get_file_future.Get<0>()->status,
              blink::mojom::FileSystemAccessStatus::kFileError);
    EXPECT_EQ(get_file_future.Get<0>()->file_error,
              base::File::FILE_ERROR_NOT_FOUND);

    base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr>
        remove_future;
    sub_handle->RemoveEntry("secret.txt", /*recurse=*/false,
                            remove_future.GetCallback());
    EXPECT_EQ(remove_future.Get()->status,
              blink::mojom::FileSystemAccessStatus::kFileError);
    EXPECT_EQ(remove_future.Get()->file_error,
              base::File::FILE_ERROR_NOT_FOUND);
    EXPECT_TRUE(base::PathExists(intact_file));
  };

  // Replace `root/sub` with a symlink pointing outside `root` while
  // `sub_handle` is kept open.
  ASSERT_TRUE(base::DeletePathRecursively(sub_dir_path));
  ASSERT_TRUE(base::CreateSymbolicLink(outside_dir, sub_dir_path));
  expect_blocked(outside_dir.AppendASCII("secret.txt"));

  // Also replace `root` itself with a symlink pointing outside `root`.
  ASSERT_TRUE(base::DeletePathRecursively(root_path));
  ASSERT_TRUE(base::CreateSymbolicLink(outside_dir, root_path));
  expect_blocked(outside_sub_dir.AppendASCII("secret.txt"));
}
#endif  // BUILDFLAG(IS_POSIX)

}  // namespace content
