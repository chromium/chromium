// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/file_system_access/file_system_access_file_handle_impl.h"

#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/base_paths.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/task/bind_post_task.h"
#include "base/task/execution_fence.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_path_override.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "build/build_config.h"
#include "content/browser/blob_storage/chrome_blob_storage_context.h"
#include "content/browser/file_system_access/features.h"
#include "content/browser/file_system_access/fixed_file_system_access_permission_grant.h"
#include "content/browser/file_system_access/mock_file_system_access_permission_grant.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/public/browser/file_system_access_permission_context.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_web_contents_factory.h"
#include "content/test/test_web_contents.h"
#include "file_system_access_directory_handle_impl.h"
#include "mock_file_system_access_permission_context.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/io_buffer.h"
#include "net/base/mime_util.h"
#include "net/base/net_errors.h"
#include "net/base/test_completion_callback.h"
#include "storage/browser/blob/blob_storage_context.h"
#include "storage/browser/file_system/external_mount_points.h"
#include "storage/browser/file_system/file_stream_reader.h"
#include "storage/browser/file_system/file_system_backend.h"
#include "storage/browser/file_system/file_system_operation_runner.h"
#include "storage/browser/quota/quota_manager_proxy.h"
#include "storage/browser/test/async_file_test_helper.h"
#include "storage/browser/test/mock_quota_manager.h"
#include "storage/browser/test/mock_quota_manager_proxy.h"
#include "storage/browser/test/mock_special_storage_policy.h"
#include "storage/browser/test/test_file_system_context.h"
#include "storage/common/file_system/file_system_types.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/blob/serialized_blob.mojom.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom-shared.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/content_uri_utils.h"
#include "base/android/path_utils.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_view_util.h"
#include "base/test/android/content_uri_test_utils.h"
#include "crypto/obsolete/sha1.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "storage/browser/file_system/file_system_features.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "base/test/test_reg_util_win.h"
#include "base/win/registry.h"
#endif

namespace content {

using blink::mojom::FileSystemAccessStatus;
using blink::mojom::PermissionStatus;
using storage::FileSystemURL;
using testing::_;
using testing::FieldsAre;

namespace {
struct WriteModeTestParams {
  const char* test_name_suffix;
  bool is_feature_enabled;
};

constexpr WriteModeTestParams kTestParams[] = {
    {"WriteModeDisabled", false},
    {"WriteModeEnabled", true},
};
}  // namespace

// A matcher to check if a `RequestPermission()` call is successful and
// returns the expected permission status.
MATCHER_P(IsOkAndPermissionStatus, status, "") {
  if (arg.first->status != FileSystemAccessStatus::kOk) {
    *result_listener << "FileSystemAccessStatus is " << arg.first->status;
    return false;
  }
  if (arg.second != status) {
    *result_listener << "PermissionStatus is " << arg.second;
    return false;
  }
  return true;
}

// A matcher to check the result of a `CreateFileWriter()` call.
MATCHER_P(FileWriterCreationIs, expected_status, "") {
  const auto& result = std::get<0>(arg);
  const auto& writer = std::get<1>(arg);

  if (result->status != expected_status) {
    *result_listener << "FileSystemAccessStatus is " << result->status
                     << ", expected " << expected_status;
    return false;
  }

  bool should_be_valid = (expected_status == FileSystemAccessStatus::kOk);
  if (writer.is_valid() != should_be_valid) {
    *result_listener << "writer validity is " << writer.is_valid()
                     << ", expected " << should_be_valid;
    return false;
  }
  return true;
}

// Test fixture for FileSystemAccessFileHandleImpl.
//
// The permission context in this fixture is always null, so the relevant
// permission checks are skipped.
//
// Tests with mock permission context are in
// FileSystemAccessFileHandleImplMovePermissionsTest.
class FileSystemAccessFileHandleImplTestBase : public testing::Test {
 public:
  FileSystemAccessFileHandleImplTestBase() = default;

  void SetUp() override {
    base::CommandLine::ForCurrentProcess()->AppendSwitch(
        switches::kEnableExperimentalWebPlatformFeatures);

    SetupHelper(storage::kFileSystemTypeTest, /*is_incognito=*/false,
                /*use_content_uri=*/false);
  }

  void TearDown() override { task_environment_.RunUntilIdle(); }

  std::string ReadFile(const FileSystemURL& url) {
    std::unique_ptr<storage::FileStreamReader> reader =
        file_system_context_->CreateFileStreamReader(
            url, 0, std::numeric_limits<int64_t>::max(), base::Time());
    std::string result;
    while (true) {
      auto buf = base::MakeRefCounted<net::IOBufferWithSize>(4096);
      net::TestCompletionCallback callback;
      int rv = reader->Read(buf, buf->size(), callback.callback());
      if (rv == net::ERR_IO_PENDING) {
        rv = callback.WaitForResult();
      }
      EXPECT_GE(rv, 0);
      if (rv < 0) {
        return "(read failure)";
      }
      if (rv == 0) {
        return result;
      }
      result.append(buf->data(), rv);
    }
  }

  std::unique_ptr<FileSystemAccessFileHandleImpl> GetHandleWithPermissions(
      const base::FilePath& path,
      scoped_refptr<FixedFileSystemAccessPermissionGrant> read_grant,
      scoped_refptr<FixedFileSystemAccessPermissionGrant> write_grant) {
    auto url = manager_->CreateFileSystemURLFromPath(PathInfo(path));
    auto handle = std::make_unique<FileSystemAccessFileHandleImpl>(
        manager_.get(),
        FileSystemAccessManagerImpl::BindingContext(
            test_src_storage_key_, test_src_url_,
            web_contents_->GetPrimaryMainFrame()->GetGlobalId()),
        url, path.BaseName().AsUTF8Unsafe(),
        FileSystemAccessManagerImpl::SharedHandleState(std::move(read_grant),
                                                       std::move(write_grant)));
    return handle;
  }

  std::unique_ptr<FileSystemAccessDirectoryHandleImpl>
  GetDirectoryHandleWithPermissions(
      const base::FilePath& path,
      scoped_refptr<FixedFileSystemAccessPermissionGrant> read_grant,
      scoped_refptr<FixedFileSystemAccessPermissionGrant> write_grant) {
    auto url = manager_->CreateFileSystemURLFromPath(PathInfo(path));
    auto handle = std::make_unique<FileSystemAccessDirectoryHandleImpl>(
        manager_.get(),
        FileSystemAccessManagerImpl::BindingContext(
            test_src_storage_key_, test_src_url_,
            web_contents_->GetPrimaryMainFrame()->GetGlobalId()),
        url,
        FileSystemAccessManagerImpl::SharedHandleState(std::move(read_grant),
                                                       std::move(write_grant)));
    return handle;
  }

  storage::QuotaErrorOr<storage::BucketLocator> CreateBucketForTesting() {
    base::test::TestFuture<storage::QuotaErrorOr<storage::BucketInfo>>
        bucket_future;
    quota_manager_proxy_->CreateBucketForTesting(
        test_src_storage_key_, "custom_bucket",
        bucket_future.GetCallback());
    return bucket_future.Take().transform(
        &storage::BucketInfo::ToBucketLocator);
  }

 protected:
  void SetupHelper(storage::FileSystemType type,
                   bool is_incognito,
                   bool use_content_uri = false) {
    ASSERT_TRUE(dir_.CreateUniqueTempDir());
#if BUILDFLAG(IS_WIN)
    // Convert path to long format to avoid mixing long and 8.3 formats in test.
    ASSERT_TRUE(dir_.Set(base::MakeLongFilePath(dir_.Take())));
#endif  // BUILDFLAG(IS_WIN)

    web_contents_ = web_contents_factory_.CreateWebContents(&browser_context_);
    static_cast<TestWebContents*>(web_contents_)
        ->NavigateAndCommit(test_src_url_);

    quota_manager_ = base::MakeRefCounted<storage::MockQuotaManager>(
        is_incognito, dir_.GetPath(),
        base::SingleThreadTaskRunner::GetCurrentDefault(),
        base::MakeRefCounted<storage::MockSpecialStoragePolicy>());
    quota_manager_proxy_ = base::MakeRefCounted<storage::MockQuotaManagerProxy>(
        quota_manager_.get(),
        base::SingleThreadTaskRunner::GetCurrentDefault());

    if (is_incognito) {
      file_system_context_ =
          storage::CreateIncognitoFileSystemContextForTesting(
              base::SingleThreadTaskRunner::GetCurrentDefault(),
              base::SingleThreadTaskRunner::GetCurrentDefault(),
              quota_manager_proxy_.get(), dir_.GetPath());
    } else {
      file_system_context_ = storage::CreateFileSystemContextForTesting(
          quota_manager_proxy_.get(), dir_.GetPath());
    }

    // Use an absolute path for local files, or a relative path otherwise,
    auto test_file_path = type == storage::kFileSystemTypeLocal
                              ? dir_.GetPath().AppendASCII("test")
                              : base::FilePath::FromUTF8Unsafe("test");
#if BUILDFLAG(IS_ANDROID)
    if (use_content_uri) {
      base::FilePath parent =
          *base::test::android::GetInMemoryContentTreeUriFromCacheDirDirectory(
              dir_.GetPath());
      base::FilePath content_uri = base::ContentUriGetChildDocumentOrQuery(
          parent, test_file_path.BaseName().value(), "text/plain",
          /*is_directory=*/false,
          /*create=*/true);
      ASSERT_TRUE(base::ContentUriIsCreateChildDocumentQuery(content_uri));
      test_file_path = content_uri;
    }
#endif
    test_file_url_ = file_system_context_->CreateCrackedFileSystemURL(
        test_src_storage_key_, type, test_file_path);
    if (type == storage::kFileSystemTypeTemporary) {
      ASSERT_OK_AND_ASSIGN(auto bucket, CreateBucketForTesting());
      test_file_url_.SetBucket(std::move(bucket));
    }

    ASSERT_EQ(base::File::FILE_OK,
              storage::AsyncFileTestHelper::CreateFile(
                  file_system_context_.get(), test_file_url_));

    chrome_blob_context_ = base::MakeRefCounted<ChromeBlobStorageContext>();
    chrome_blob_context_->InitializeOnIOThread(base::FilePath(),
                                               base::FilePath(), nullptr);

    manager_ = base::MakeRefCounted<FileSystemAccessManagerImpl>(
        file_system_context_, chrome_blob_context_,
        /*permission_context=*/nullptr,
        /*off_the_record=*/is_incognito);

    handle_ = std::make_unique<FileSystemAccessFileHandleImpl>(
        manager_.get(),
        FileSystemAccessManagerImpl::BindingContext(
            test_src_storage_key_, test_src_url_,
            web_contents_->GetPrimaryMainFrame()->GetGlobalId()),
        test_file_url_, "test",
        FileSystemAccessManagerImpl::SharedHandleState(allow_grant_,
                                                       allow_grant_));
  }

  const GURL test_src_url_ = GURL("http://example.com/foo");
  const blink::StorageKey test_src_storage_key_ =
      blink::StorageKey::CreateFromStringForTesting("http://example.com/foo");

  BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::IO};

  base::ScopedTempDir dir_;

  TestBrowserContext browser_context_;
  TestWebContentsFactory web_contents_factory_;

  scoped_refptr<storage::MockQuotaManager> quota_manager_;
  scoped_refptr<storage::MockQuotaManagerProxy> quota_manager_proxy_;
  scoped_refptr<storage::FileSystemContext> file_system_context_;
  scoped_refptr<ChromeBlobStorageContext> chrome_blob_context_;
  testing::NiceMock<MockFileSystemAccessPermissionContext> permission_context_;
  scoped_refptr<FileSystemAccessManagerImpl> manager_;

  raw_ptr<WebContents> web_contents_ = nullptr;

  FileSystemURL test_file_url_;

  scoped_refptr<FixedFileSystemAccessPermissionGrant> allow_grant_ =
      base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
          FixedFileSystemAccessPermissionGrant::PermissionStatus::GRANTED,
          PathInfo());
  scoped_refptr<FixedFileSystemAccessPermissionGrant> ask_grant_ =
      base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
          FixedFileSystemAccessPermissionGrant::PermissionStatus::ASK,
          PathInfo());
  scoped_refptr<FixedFileSystemAccessPermissionGrant> deny_grant_ =
      base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
          FixedFileSystemAccessPermissionGrant::PermissionStatus::DENIED,
          PathInfo());
  std::unique_ptr<FileSystemAccessFileHandleImpl> handle_;

  base::test::ScopedFeatureList scoped_feature_list;
};

// Verifies that `AsBlob()` is blocked in a third-party context and returns
// `kSecurityError` with a null blob.
TEST_F(FileSystemAccessFileHandleImplTestBase,
       AsBlob_ThirdPartyContext_Blocked) {
  const blink::StorageKey kThirdPartyStorageKey = blink::StorageKey::Create(
      url::Origin::Create(GURL("https://example.com/")),
      net::SchemefulSite(GURL("https://other.com/")),
      blink::mojom::AncestorChainBit::kCrossSite);

  auto handle = std::make_unique<FileSystemAccessFileHandleImpl>(
      manager_.get(),
      FileSystemAccessManagerImpl::BindingContext(
          kThirdPartyStorageKey, test_src_url_,
          web_contents_->GetPrimaryMainFrame()->GetGlobalId()),
      test_file_url_, "test",
      FileSystemAccessManagerImpl::SharedHandleState(deny_grant_, deny_grant_));

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         const base::File::Info&,
                         blink::mojom::SerializedBlobPtr>
      future;
  handle->AsBlob(future.GetCallback());
  EXPECT_EQ(future.Get<0>()->status, FileSystemAccessStatus::kSecurityError);
  EXPECT_TRUE(future.Get<2>().is_null());
}

// Verifies that `AsBlob()` is allowed in a third-party context if the handle
// originated from a drag-and-drop operation.
TEST_F(FileSystemAccessFileHandleImplTestBase,
       AsBlob_ThirdPartyContext_DragAndDrop_Allowed) {
  const blink::StorageKey kThirdPartyStorageKey = blink::StorageKey::Create(
      url::Origin::Create(GURL("https://example.com/")),
      net::SchemefulSite(GURL("https://other.com/")),
      blink::mojom::AncestorChainBit::kCrossSite);

  auto handle = std::make_unique<FileSystemAccessFileHandleImpl>(
      manager_.get(),
      FileSystemAccessManagerImpl::BindingContext(
          kThirdPartyStorageKey, test_src_url_,
          web_contents_->GetPrimaryMainFrame()->GetGlobalId()),
      test_file_url_, "test",
      FileSystemAccessManagerImpl::SharedHandleState(allow_grant_,
                                                     deny_grant_));

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         const base::File::Info&,
                         blink::mojom::SerializedBlobPtr>
      future;
  handle->AsBlob(future.GetCallback());
  EXPECT_EQ(future.Get<0>()->status, FileSystemAccessStatus::kOk);
  EXPECT_FALSE(future.Get<2>().is_null());
}

class FileSystemAccessAccessHandleTest
    : public FileSystemAccessFileHandleImplTestBase {
 public:
  void SetUp() override {
    // AccessHandles are only allowed for temporary file systems.
    SetupHelper(storage::kFileSystemTypeTemporary, /*is_incognito=*/false,
                /*use_content_uri=*/false);
  }

  std::tuple<
      blink::mojom::FileSystemAccessErrorPtr,
      blink::mojom::FileSystemAccessAccessHandleFilePtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessAccessHandleHost>>
  OpenAccessHandle(
      blink::mojom::FileSystemAccessAccessHandleLockMode lock_mode) {
    base::test::TestFuture<
        blink::mojom::FileSystemAccessErrorPtr,
        blink::mojom::FileSystemAccessAccessHandleFilePtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessAccessHandleHost>>
        future;
    handle_->OpenAccessHandle(lock_mode, future.GetCallback());
    return future.Take();
  }

  FileSystemAccessStatus TestLockMode(
      blink::mojom::FileSystemAccessAccessHandleLockMode lock_mode) {
    return std::get<blink::mojom::FileSystemAccessErrorPtr>(
               OpenAccessHandle(lock_mode))
        ->status;
  }
};

// Verifies that creating a file writer on a temporary (sandboxed) file system
// skips the sensitive entry access check.
TEST_F(FileSystemAccessAccessHandleTest,
       CreateFileWriterSkipsSensitiveEntryAccess) {
  manager_->SetPermissionContextForTesting(&permission_context_);
  EXPECT_CALL(permission_context_, ConfirmSensitiveEntryAccess_).Times(0);

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
      future;
  handle_->CreateFileWriter(
      /*keep_existing_data=*/false, /*auto_close=*/false,
      blink::mojom::FileSystemAccessWritableFileStreamLockMode::kExclusive,
      future.GetCallback());
  EXPECT_THAT(future.Take(), FileWriterCreationIs(FileSystemAccessStatus::kOk));
}

class FileSystemAccessAccessHandleIncognitoTest
    : public FileSystemAccessAccessHandleTest {
  void SetUp() override {
    // AccessHandles are only allowed for temporary file systems.
    SetupHelper(storage::kFileSystemTypeTemporary, /*is_incognito=*/true,
                /*use_content_uri=*/false);
  }
};

#if BUILDFLAG(IS_ANDROID)
class FileSystemAccessAccessHandleContentUriTest
    : public FileSystemAccessAccessHandleTest {
  void SetUp() override {
    // AccessHandles are only allowed for temporary file systems.
    SetupHelper(storage::kFileSystemTypeLocal, /*is_incognito=*/false,
                /*use_content_uri=*/true);
  }
};
#endif

class FileSystemAccessFileHandleImplCreateFileWriterTest
    : public FileSystemAccessFileHandleImplTestBase {
 public:
  // Creates a file writer and waits for the operation to complete. Returns a
  // pair containing the error and the writer remote.
  std::pair<blink::mojom::FileSystemAccessErrorPtr,
            mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
  CreateFileWriter(
      bool keep_existing_data,
      bool auto_close,
      blink::mojom::FileSystemAccessWritableFileStreamLockMode lock_mode) {
    base::test::TestFuture<
        blink::mojom::FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
        future;
    handle_->CreateFileWriter(keep_existing_data, auto_close, lock_mode,
                              future.GetCallback());
    return future.Take();
  }
};

TEST_F(FileSystemAccessFileHandleImplCreateFileWriterTest, OverLimitNotOK) {
  int max_files = 5;
  handle_->set_max_swap_files_for_testing(max_files);

  const FileSystemURL base_swap_url =
      file_system_context_->CreateCrackedFileSystemURL(
          test_src_storage_key_, storage::kFileSystemTypeTest,
          base::FilePath::FromUTF8Unsafe("test.crswap"));

  std::vector<mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
      writers;
  for (int i = 0; i < max_files; i++) {
    FileSystemURL swap_url;
    if (i == 0) {
      swap_url = base_swap_url;
    } else {
      swap_url = file_system_context_->CreateCrackedFileSystemURL(
          test_src_storage_key_, storage::kFileSystemTypeTest,
          base::FilePath::FromUTF8Unsafe(
              base::StringPrintf("test.%d.crswap", i)));
    }

    auto writer_pair = CreateFileWriter(
        /*keep_existing_data=*/false,
        /*auto_close=*/false,
        blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed);
    ASSERT_THAT(writer_pair, FileWriterCreationIs(FileSystemAccessStatus::kOk));
    EXPECT_EQ("", ReadFile(swap_url));
    writers.push_back(std::move(writer_pair.second));
  }

  EXPECT_THAT(
      CreateFileWriter(
          /*keep_existing_data=*/false,
          /*auto_close=*/false,
          blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed),
      FileWriterCreationIs(FileSystemAccessStatus::kOperationFailed));
}

TEST_F(FileSystemAccessFileHandleImplCreateFileWriterTest, SiloedMode) {
  mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter> writer;

  // Keep the writer alive for the duration of the test.
  auto writer_pair = CreateFileWriter(
      /*keep_existing_data=*/false,
      /*auto_close=*/false,
      blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed);
  ASSERT_THAT(writer_pair, FileWriterCreationIs(FileSystemAccessStatus::kOk));
  writer = std::move(writer_pair.second);

  // If file writer in siloed mode exists for a file handle, can create a writer
  // in siloed mode for the file handle.
  EXPECT_THAT(
      CreateFileWriter(
          /*keep_existing_data=*/false,
          /*auto_close=*/false,
          blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed),
      FileWriterCreationIs(FileSystemAccessStatus::kOk));

  // If file writer in siloed mode exists for a file handle, can't create a
  // writer in exclusive mode for the file handle.
  EXPECT_THAT(
      CreateFileWriter(
          /*keep_existing_data=*/false,
          /*auto_close=*/false,
          blink::mojom::FileSystemAccessWritableFileStreamLockMode::kExclusive),
      FileWriterCreationIs(
          FileSystemAccessStatus::kNoModificationAllowedError));
}

TEST_F(FileSystemAccessFileHandleImplCreateFileWriterTest, ExclusiveMode) {
  mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter> writer;
  auto writer_pair = CreateFileWriter(
      /*keep_existing_data=*/false,
      /*auto_close=*/false,
      blink::mojom::FileSystemAccessWritableFileStreamLockMode::kExclusive);
  ASSERT_THAT(writer_pair, FileWriterCreationIs(FileSystemAccessStatus::kOk));
  writer = std::move(writer_pair.second);

  // If file writer in exclusive mode exists for a file handle, can't create a
  // writer in siloed mode for the file handle.
  EXPECT_THAT(
      CreateFileWriter(
          /*keep_existing_data=*/false,
          /*auto_close=*/false,
          blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed),
      FileWriterCreationIs(
          FileSystemAccessStatus::kNoModificationAllowedError));

  // If file writer in exclusive mode exists for a file handle, can't create a
  // writer in exclusive mode for the file handle.
  EXPECT_THAT(
      CreateFileWriter(
          /*keep_existing_data=*/false,
          /*auto_close=*/false,
          blink::mojom::FileSystemAccessWritableFileStreamLockMode::kExclusive),
      FileWriterCreationIs(
          FileSystemAccessStatus::kNoModificationAllowedError));
}

TEST_F(FileSystemAccessFileHandleImplCreateFileWriterTest,
       WithExistingSwapFile) {
  const FileSystemURL swap_url =
      file_system_context_->CreateCrackedFileSystemURL(
          test_src_storage_key_, storage::kFileSystemTypeTest,
          base::FilePath::FromUTF8Unsafe("test.crswap"));

  // Create pre-existing swap file.
  ASSERT_EQ(base::File::FILE_OK, storage::AsyncFileTestHelper::CreateFile(
                                     file_system_context_.get(), swap_url));

  // Creating the writer still succeeds.
  EXPECT_THAT(
      CreateFileWriter(
          /*keep_existing_data=*/true,
          /*auto_close=*/false,
          blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed),
      FileWriterCreationIs(FileSystemAccessStatus::kOk));
}

// Verifies that `auto_close` is plumbed through to the FileSystemAccessManager.
TEST_F(FileSystemAccessFileHandleImplCreateFileWriterTest, WithAutoClose) {
  EXPECT_THAT(
      CreateFileWriter(
          /*keep_existing_data=*/true,
          /*auto_close=*/true,
          blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed),
      FileWriterCreationIs(FileSystemAccessStatus::kOk));
}

// Verifies that creating a file writer with `keep_existing_data = true`
// requires read permission in addition to write permission.
// This prevents a site from bypassing read permission revocation, e.g. after a
// file is removed and recreated, by reading the existing file contents into a
// swap file via `createWritable`.
TEST_F(FileSystemAccessFileHandleImplCreateFileWriterTest,
       CreateWritableWithKeepExistingDataRequiresReadAccess) {
  base::FilePath file;
  ASSERT_TRUE(base::CreateTemporaryFileInDir(dir_.GetPath(), &file));

  auto handle = GetHandleWithPermissions(
      file,
      /*read_grant=*/deny_grant_,
      /*write_grant=*/allow_grant_);

  // When keep_existing_data is true, we should get kPermissionDenied because
  // we don't have read access.
  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
      future;
  handle->CreateFileWriter(
      /*keep_existing_data=*/true,
      /*auto_close=*/false,
      blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
      future.GetCallback());
  std::pair<blink::mojom::FileSystemAccessErrorPtr,
            mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
      writer_pair = future.Take();
  EXPECT_THAT(writer_pair,
              FileWriterCreationIs(FileSystemAccessStatus::kPermissionDenied));

  // When keep_existing_data is false, the call should succeed because we
  // have write access.
  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
      future_no_keep;
  handle->CreateFileWriter(
      /*keep_existing_data=*/false,
      /*auto_close=*/false,
      blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
      future_no_keep.GetCallback());
  std::pair<blink::mojom::FileSystemAccessErrorPtr,
            mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
      writer_pair_no_keep = future_no_keep.Take();
  EXPECT_THAT(writer_pair_no_keep,
              FileWriterCreationIs(FileSystemAccessStatus::kOk));
}

// Verifies that creating a file writer fails with a security error when the
// path is blocked by the sensitive entry access check.
TEST_F(FileSystemAccessFileHandleImplCreateFileWriterTest,
       SensitiveEntryAccessBlocked) {
  manager_->SetPermissionContextForTesting(&permission_context_);
  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          test_src_storage_key_.origin(),
          PathInfo(PathType::kExternal, test_file_url_.path(), "test"),
          FileSystemAccessPermissionContext::HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticWrite,
          web_contents_->GetPrimaryMainFrame()->GetGlobalId(), testing::_))
      .WillOnce(base::test::RunOnceCallback<5>(
          FileSystemAccessPermissionContext::SensitiveEntryResult::kAbort));

  EXPECT_THAT(
      CreateFileWriter(
          /*keep_existing_data=*/false, /*auto_close=*/false,
          blink::mojom::FileSystemAccessWritableFileStreamLockMode::kExclusive),
      FileWriterCreationIs(FileSystemAccessStatus::kSecurityError));
}

// Verifies that creating a file writer succeeds when the sensitive entry access
// check allows access to the path.
TEST_F(FileSystemAccessFileHandleImplCreateFileWriterTest,
       SensitiveEntryAccessAllowed) {
  manager_->SetPermissionContextForTesting(&permission_context_);
  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          test_src_storage_key_.origin(),
          PathInfo(PathType::kExternal, test_file_url_.path(), "test"),
          FileSystemAccessPermissionContext::HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticWrite,
          web_contents_->GetPrimaryMainFrame()->GetGlobalId(), testing::_))
      .WillOnce(base::test::RunOnceCallback<5>(
          FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed));

  EXPECT_THAT(
      CreateFileWriter(
          /*keep_existing_data=*/false, /*auto_close=*/false,
          blink::mojom::FileSystemAccessWritableFileStreamLockMode::kExclusive),
      FileWriterCreationIs(FileSystemAccessStatus::kOk));
}

// Verifies that creating a file writer on a local file system path fails with a
// security error when blocked by the sensitive entry access check, even if
// permissions were already granted.
TEST_F(FileSystemAccessFileHandleImplCreateFileWriterTest,
       SensitiveEntryAccessBlockedLocalPath) {
  manager_->SetPermissionContextForTesting(&permission_context_);
  base::FilePath file;
  ASSERT_TRUE(base::CreateTemporaryFileInDir(dir_.GetPath(), &file));

  auto handle = GetHandleWithPermissions(file, allow_grant_, allow_grant_);

  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          test_src_storage_key_.origin(),
          PathInfo(PathType::kLocal, file, file.BaseName().AsUTF8Unsafe()),
          FileSystemAccessPermissionContext::HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticWrite,
          web_contents_->GetPrimaryMainFrame()->GetGlobalId(), testing::_))
      .WillOnce(base::test::RunOnceCallback<5>(
          FileSystemAccessPermissionContext::SensitiveEntryResult::kAbort));

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
      future;
  handle->CreateFileWriter(
      /*keep_existing_data=*/false, /*auto_close=*/false,
      blink::mojom::FileSystemAccessWritableFileStreamLockMode::kExclusive,
      future.GetCallback());
  EXPECT_THAT(future.Take(),
              FileWriterCreationIs(FileSystemAccessStatus::kSecurityError));
}

// Verifies that sensitive entry access checks on an external mount whose
// cracked `url.path()` differs from `url.virtual_path()` pass
// `url.virtual_path()` in `PathInfo`.
TEST_F(FileSystemAccessFileHandleImplCreateFileWriterTest,
       SensitiveEntryAccessExternalMountUsesVirtualPath) {
  manager_->SetPermissionContextForTesting(&permission_context_);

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

  base::FilePath virtual_file_path =
      mount_points->CreateVirtualRootPath(kMountName).AppendASCII("test.txt");
  storage::FileSystemURL ext_url = manager_->CreateFileSystemURLFromPath(
      PathInfo(PathType::kExternal, virtual_file_path));
  ASSERT_NE(ext_url.virtual_path(), ext_url.path());
  ASSERT_EQ(base::File::FILE_OK, storage::AsyncFileTestHelper::CreateFile(
                                     file_system_context_.get(), ext_url));

  auto handle = std::make_unique<FileSystemAccessFileHandleImpl>(
      manager_.get(),
      FileSystemAccessManagerImpl::BindingContext(
          test_src_storage_key_, test_src_url_,
          web_contents_->GetPrimaryMainFrame()->GetGlobalId()),
      ext_url, "test.txt",
      FileSystemAccessManagerImpl::SharedHandleState(allow_grant_,
                                                     allow_grant_));

  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          test_src_storage_key_.origin(),
          PathInfo(PathType::kExternal, virtual_file_path, "test.txt"),
          FileSystemAccessPermissionContext::HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticWrite,
          web_contents_->GetPrimaryMainFrame()->GetGlobalId(), testing::_))
      .WillOnce(base::test::RunOnceCallback<5>(
          FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed));

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
      future;
  handle->CreateFileWriter(
      /*keep_existing_data=*/false, /*auto_close=*/false,
      blink::mojom::FileSystemAccessWritableFileStreamLockMode::kExclusive,
      future.GetCallback());
  EXPECT_THAT(future.Take(), FileWriterCreationIs(FileSystemAccessStatus::kOk));
}

// Verifies that creating a file writer skips the sensitive entry access check
// when the feature is disabled.
TEST_F(FileSystemAccessFileHandleImplCreateFileWriterTest,
       SensitiveEntryAccessFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kFileSystemAccessWriteBlocklistCheck);

  manager_->SetPermissionContextForTesting(&permission_context_);
  EXPECT_CALL(permission_context_, ConfirmSensitiveEntryAccess_).Times(0);

  EXPECT_THAT(
      CreateFileWriter(
          /*keep_existing_data=*/false, /*auto_close=*/false,
          blink::mojom::FileSystemAccessWritableFileStreamLockMode::kExclusive),
      FileWriterCreationIs(FileSystemAccessStatus::kOk));
}

// TODO(crbug.com/40276567): Add test to cover that swap file is truncated when
// `keep_existing_data` is false.

#if BUILDFLAG(IS_POSIX)
TEST_F(FileSystemAccessFileHandleImplCreateFileWriterTest,
       CreateFileWriter_SymlinkSourceRejectedWithoutSwapFile) {
  const base::FilePath target_path = dir_.GetPath().AppendASCII("target.txt");
  ASSERT_TRUE(base::WriteFile(target_path, "secret"));
  const base::FilePath link_path = dir_.GetPath().AppendASCII("link.txt");
  ASSERT_TRUE(base::CreateSymbolicLink(target_path, link_path));

  std::unique_ptr<FileSystemAccessFileHandleImpl> handle =
      GetHandleWithPermissions(link_path, allow_grant_, allow_grant_);

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
      future;
  handle->CreateFileWriter(
      /*keep_existing_data=*/false,
      /*auto_close=*/false,
      blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
      future.GetCallback());
  auto [result, writer_remote] = future.Take();
  EXPECT_EQ(result->status, FileSystemAccessStatus::kFileError);
  EXPECT_EQ(result->file_error, base::File::FILE_ERROR_NOT_FOUND);
  EXPECT_FALSE(writer_remote.is_valid());
  EXPECT_FALSE(base::PathExists(dir_.GetPath().AppendASCII("link.txt.crswap")));
}
#endif  // BUILDFLAG(IS_POSIX)

#if BUILDFLAG(IS_ANDROID)
TEST_F(FileSystemAccessAccessHandleContentUriTest, CreateFileWriter) {
  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
      future;
  handle_->CreateFileWriter(
      /*keep_existing_data=*/false,
      /*auto_close=*/false,
      blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
      future.GetCallback());
  blink::mojom::FileSystemAccessErrorPtr result;
  mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter> writer_remote;
  std::tie(result, writer_remote) = future.Take();
  EXPECT_EQ(result->status, FileSystemAccessStatus::kOk);
  EXPECT_TRUE(writer_remote.is_valid());

  // Swap file should be created in cache dir.
  base::FilePath cache_dir;
  EXPECT_TRUE(base::android::GetCacheDirectory(&cache_dir));
  auto hex_encoded_hash =
      content::GetHashedUrlPath(test_file_url_.path().value());
  base::FilePath swap = cache_dir.Append("FileSystemAPISwap")
                            .Append(hex_encoded_hash)
                            .AddExtension(".crswap");
  EXPECT_TRUE(base::PathExists(swap));
}

TEST_F(FileSystemAccessAccessHandleContentUriTest,
       CreateFileWriterWithLongContentUri) {
  // Create a very long virtual path (e.g., > 255 chars) to test regression of
  // filename length limit issues (crbug.com/516978919).
  std::string long_name(300, 'a');
  base::FilePath long_file_path(long_name);

  // Create a new handle with this long content URI
  base::FilePath parent =
      *base::test::android::GetInMemoryContentTreeUriFromCacheDirDirectory(
          dir_.GetPath());
  base::FilePath content_uri = base::ContentUriGetChildDocumentOrQuery(
      parent, long_file_path.value(), "text/plain",
      /*is_directory=*/false,
      /*create=*/true);

  auto test_long_file_url = file_system_context_->CreateCrackedFileSystemURL(
      test_src_storage_key_, storage::kFileSystemTypeLocal, content_uri);

  auto long_handle = std::make_unique<FileSystemAccessFileHandleImpl>(
      manager_.get(),
      FileSystemAccessManagerImpl::BindingContext(
          test_src_storage_key_, test_src_url_,
          web_contents_->GetPrimaryMainFrame()->GetGlobalId()),
      test_long_file_url, long_name,
      FileSystemAccessManagerImpl::SharedHandleState(allow_grant_,
                                                     allow_grant_));

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
      future;
  long_handle->CreateFileWriter(
      /*keep_existing_data=*/false,
      /*auto_close=*/false,
      blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
      future.GetCallback());
  blink::mojom::FileSystemAccessErrorPtr result;
  mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter> writer_remote;
  std::tie(result, writer_remote) = future.Take();

  // This must succeed even if the original content URI is extremely long,
  // because the swap file is created using a SHA1 hash of the URI.
  EXPECT_EQ(result->status, FileSystemAccessStatus::kOk);
  EXPECT_TRUE(writer_remote.is_valid());
}
#endif

class FileSystemAccessFileHandleImplRemoveTest
    : public FileSystemAccessFileHandleImplTestBase {};

TEST_F(FileSystemAccessFileHandleImplRemoveTest, NoWriteAccess) {
  base::FilePath file;
  ASSERT_TRUE(base::CreateTemporaryFileInDir(dir_.GetPath(), &file));

  auto handle = GetHandleWithPermissions(file, /*read_grant=*/allow_grant_,
                                         /*write_grant=*/deny_grant_);

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Remove(future.GetCallback());
  EXPECT_EQ(future.Get()->status, FileSystemAccessStatus::kPermissionDenied);
  EXPECT_TRUE(base::PathExists(file));
}

TEST_F(FileSystemAccessFileHandleImplRemoveTest, HasWriteAccess) {
  base::FilePath file;
  ASSERT_TRUE(base::CreateTemporaryFileInDir(dir_.GetPath(), &file));

  auto handle = GetHandleWithPermissions(file, /*read_grant=*/allow_grant_,
                                         /*write_grant=*/allow_grant_);

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Remove(future.GetCallback());
  EXPECT_EQ(future.Get()->status, FileSystemAccessStatus::kOk);
  EXPECT_FALSE(base::PathExists(file));
}

TEST_F(FileSystemAccessFileHandleImplRemoveTest, SensitiveEntryBlocked) {
  testing::StrictMock<MockFileSystemAccessPermissionContext> permission_context;
  manager_->SetPermissionContextForTesting(&permission_context);

  base::FilePath file;
  ASSERT_TRUE(base::CreateTemporaryFileInDir(dir_.GetPath(), &file));
  auto handle = GetHandleWithPermissions(file, /*read_grant=*/allow_grant_,
                                         /*write_grant=*/allow_grant_);

  EXPECT_CALL(
      permission_context,
      ConfirmSensitiveEntryAccess_(
          test_src_storage_key_.origin(), content::PathInfo(file),
          FileSystemAccessPermissionContext::HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticWrite,
          web_contents_->GetPrimaryMainFrame()->GetGlobalId(), testing::_))
      .WillOnce(base::test::RunOnceCallback<5>(
          FileSystemAccessPermissionContext::SensitiveEntryResult::kAbort));

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Remove(future.GetCallback());
  EXPECT_EQ(future.Get()->status, FileSystemAccessStatus::kSecurityError);
  EXPECT_TRUE(base::PathExists(file));
  manager_->SetPermissionContextForTesting(nullptr);
}

TEST_F(FileSystemAccessAccessHandleTest, OpenAccessHandle) {
  blink::mojom::FileSystemAccessErrorPtr result;
  blink::mojom::FileSystemAccessAccessHandleFilePtr file;
  mojo::PendingRemote<blink::mojom::FileSystemAccessAccessHandleHost>
      access_handle_remote;
  std::tie(result, file, access_handle_remote) = OpenAccessHandle(
      blink::mojom::FileSystemAccessAccessHandleLockMode::kReadwrite);
  EXPECT_EQ(result->status, FileSystemAccessStatus::kOk);
  // File should be valid and no incognito remote is needed.
  EXPECT_TRUE(file->is_regular_file());
  blink::mojom::FileSystemAccessRegularFilePtr regular_file =
      std::move(file->get_regular_file());
  EXPECT_TRUE(regular_file->os_file.IsValid());
  EXPECT_EQ(regular_file->file_size, 0);
  EXPECT_TRUE(regular_file->file_modification_host.is_valid());
  EXPECT_TRUE(access_handle_remote.is_valid());
}

TEST_F(FileSystemAccessAccessHandleTest, OpenAccessHandleDestroyedDuringOpen) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  auto quota_manager = base::MakeRefCounted<storage::MockQuotaManager>(
      /*is_incognito=*/false, temp_dir.GetPath(),
      base::SingleThreadTaskRunner::GetCurrentDefault(),
      base::MakeRefCounted<storage::MockSpecialStoragePolicy>());
  auto quota_manager_proxy =
      base::MakeRefCounted<storage::MockQuotaManagerProxy>(
          quota_manager.get(),
          base::SingleThreadTaskRunner::GetCurrentDefault());

  // Use a ThreadPool file task runner (matching production) so file opens run
  // off the main (UI) thread and blocking can be disallowed on the main thread.
  scoped_refptr<storage::FileSystemContext> file_system_context =
      storage::CreateFileSystemContextWithAdditionalProvidersForTesting(
          base::SingleThreadTaskRunner::GetCurrentDefault(),
          base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock()}),
          quota_manager_proxy.get(),
          std::vector<std::unique_ptr<storage::FileSystemBackend>>(),
          temp_dir.GetPath());

  FileSystemURL url = file_system_context->CreateCrackedFileSystemURL(
      test_src_storage_key_, storage::kFileSystemTypeTemporary,
      base::FilePath::FromUTF8Unsafe("test"));
  base::test::TestFuture<storage::QuotaErrorOr<storage::BucketInfo>>
      bucket_future;
  quota_manager_proxy->CreateBucketForTesting(
      test_src_storage_key_, "custom_bucket", bucket_future.GetCallback());
  ASSERT_OK_AND_ASSIGN(auto bucket_info, bucket_future.Take());
  url.SetBucket(bucket_info.ToBucketLocator());
  ASSERT_EQ(base::File::FILE_OK, storage::AsyncFileTestHelper::CreateFile(
                                     file_system_context.get(), url));

  auto manager = base::MakeRefCounted<FileSystemAccessManagerImpl>(
      file_system_context, chrome_blob_context_,
      /*permission_context=*/nullptr, /*off_the_record=*/false);
  auto handle = std::make_unique<FileSystemAccessFileHandleImpl>(
      manager.get(),
      FileSystemAccessManagerImpl::BindingContext(
          test_src_storage_key_, test_src_url_,
          web_contents_->GetPrimaryMainFrame()->GetGlobalId()),
      url, "test",
      FileSystemAccessManagerImpl::SharedHandleState(allow_grant_,
                                                     allow_grant_));

  {
    base::ScopedDisallowBlocking disallow_blocking;
    handle->OpenAccessHandle(
        blink::mojom::FileSystemAccessAccessHandleLockMode::kReadwrite,
        base::DoNothing());
    handle.reset();
    task_environment_.RunUntilIdle();
  }

  EXPECT_FALSE(manager->IsContentious(url, manager->GetExclusiveLockType()));

  // Release the FileSystemContext and flush ThreadPool teardown tasks before
  // `temp_dir` is deleted.
  manager.reset();
  file_system_context.reset();
  task_environment_.RunUntilIdle();
}

TEST_F(FileSystemAccessAccessHandleIncognitoTest, OpenAccessHandle) {
  blink::mojom::FileSystemAccessErrorPtr result;
  blink::mojom::FileSystemAccessAccessHandleFilePtr file;
  mojo::PendingRemote<blink::mojom::FileSystemAccessAccessHandleHost>
      access_handle_remote;
  std::tie(result, file, access_handle_remote) = OpenAccessHandle(
      blink::mojom::FileSystemAccessAccessHandleLockMode::kReadwrite);
  EXPECT_EQ(result->status, FileSystemAccessStatus::kOk);
  // Incognito remote should be valid and no file is needed.
  EXPECT_TRUE(file->is_incognito_file_delegate());
  EXPECT_TRUE(file->get_incognito_file_delegate().is_valid());
  EXPECT_TRUE(access_handle_remote.is_valid());
}

TEST_F(FileSystemAccessAccessHandleIncognitoTest,
       ManagerDestructionWithPendingOpenAccessHandle) {
  auto* bfcache_rfh =
      static_cast<RenderFrameHostImpl*>(web_contents_->GetPrimaryMainFrame());
  const FileSystemAccessManagerImpl::BindingContext bfcache_context(
      test_src_storage_key_, test_src_url_, bfcache_rfh->GetGlobalId());
  const FileSystemAccessManagerImpl::SharedHandleState shared_handle_state(
      allow_grant_, allow_grant_);

  constexpr size_t kNumFiles = 4;
  std::vector<FileSystemURL> file_urls;
  std::vector<mojo::Remote<blink::mojom::FileSystemAccessFileHandle>>
      bfcache_file_handles;
  std::vector<
      mojo::PendingRemote<blink::mojom::FileSystemAccessAccessHandleHost>>
      held_access_handles;

  auto [initial_result, initial_file, initial_access_handle_remote] =
      OpenAccessHandle(
          blink::mojom::FileSystemAccessAccessHandleLockMode::kReadwrite);
  ASSERT_EQ(initial_result->status, FileSystemAccessStatus::kOk);
  ASSERT_TRUE(initial_access_handle_remote.is_valid());
  held_access_handles.push_back(std::move(initial_access_handle_remote));

  for (size_t i = 0; i < kNumFiles; ++i) {
    auto safe_name = base::SafeBaseName::Create(
        base::FilePath::FromUTF8Unsafe(base::StringPrintf("file_%zu", i)));
    ASSERT_TRUE(safe_name.has_value());
    FileSystemURL url = test_file_url_.CreateSibling(*safe_name);
    ASSERT_EQ(base::File::FILE_OK, storage::AsyncFileTestHelper::CreateFile(
                                       file_system_context_.get(), url));
    file_urls.push_back(url);

    mojo::Remote<blink::mojom::FileSystemAccessFileHandle> file_handle(
        manager_->CreateFileHandle(bfcache_context, url,
                                   base::StringPrintf("file_%zu", i),
                                   shared_handle_state));
    base::test::TestFuture<
        blink::mojom::FileSystemAccessErrorPtr,
        blink::mojom::FileSystemAccessAccessHandleFilePtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessAccessHandleHost>>
        open_future;
    file_handle->OpenAccessHandle(
        blink::mojom::FileSystemAccessAccessHandleLockMode::kReadwrite,
        open_future.GetCallback());
    auto [result, file, access_handle_remote] = open_future.Take();
    ASSERT_EQ(result->status, FileSystemAccessStatus::kOk);
    ASSERT_TRUE(access_handle_remote.is_valid());
    bfcache_file_handles.push_back(std::move(file_handle));
    held_access_handles.push_back(std::move(access_handle_remote));
  }

  bfcache_rfh->SetLifecycleState(
      RenderFrameHostImpl::LifecycleStateImpl::kInBackForwardCache);
  EXPECT_FALSE(bfcache_rfh->is_evicted_from_back_forward_cache());

  WebContents* active_web_contents =
      web_contents_factory_.CreateWebContents(&browser_context_);
  static_cast<TestWebContents*>(active_web_contents)
      ->NavigateAndCommit(test_src_url_);
  const FileSystemAccessManagerImpl::BindingContext active_context(
      test_src_storage_key_, test_src_url_,
      active_web_contents->GetPrimaryMainFrame()->GetGlobalId());

  std::vector<mojo::Remote<blink::mojom::FileSystemAccessFileHandle>>
      active_file_handles;
  std::vector<std::unique_ptr<base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      blink::mojom::FileSystemAccessAccessHandleFilePtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessAccessHandleHost>>>>
      pending_futures;

  for (size_t i = 0; i < kNumFiles; ++i) {
    mojo::Remote<blink::mojom::FileSystemAccessFileHandle> file_handle(
        manager_->CreateFileHandle(active_context, file_urls[i],
                                   base::StringPrintf("file_%zu", i),
                                   shared_handle_state));
    auto pending_future = std::make_unique<base::test::TestFuture<
        blink::mojom::FileSystemAccessErrorPtr,
        blink::mojom::FileSystemAccessAccessHandleFilePtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessAccessHandleHost>>>();
    file_handle->OpenAccessHandle(
        blink::mojom::FileSystemAccessAccessHandleLockMode::kReadwrite,
        pending_future->GetCallback());
    file_handle.FlushForTesting();
    EXPECT_FALSE(pending_future->IsReady());
    active_file_handles.push_back(std::move(file_handle));
    pending_futures.push_back(std::move(pending_future));
  }

  // Also queue a pending OpenAccessHandle request on a standalone handle
  // owned outside `manager_->file_receivers_`.
  auto standalone_handle = std::make_unique<FileSystemAccessFileHandleImpl>(
      manager_.get(), active_context, test_file_url_, "test",
      shared_handle_state);
  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      blink::mojom::FileSystemAccessAccessHandleFilePtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessAccessHandleHost>>
      standalone_future;
  standalone_handle->OpenAccessHandle(
      blink::mojom::FileSystemAccessAccessHandleLockMode::kReadwrite,
      standalone_future.GetCallback());
  EXPECT_TRUE(bfcache_rfh->is_evicted_from_back_forward_cache());
  ASSERT_FALSE(standalone_future.IsReady());

  // Destroying the manager while access handles are held by a BFCache frame
  // and contending OpenAccessHandle requests are pending must not re-entrantly
  // mutate `access_handle_host_receivers_` during its destruction.
  handle_.reset();
  manager_.reset();

  ASSERT_TRUE(standalone_future.IsReady());
  EXPECT_EQ(std::get<0>(standalone_future.Take())->status,
            FileSystemAccessStatus::kNoModificationAllowedError);
  standalone_handle.reset();
}

TEST_F(FileSystemAccessAccessHandleIncognitoTest,
       ManagerDestructionWithPendingOpenAccessHandleAndFileWriter) {
  auto* bfcache_rfh =
      static_cast<RenderFrameHostImpl*>(web_contents_->GetPrimaryMainFrame());
  const FileSystemAccessManagerImpl::SharedHandleState shared_handle_state(
      allow_grant_, allow_grant_);

  // Open and close an access handle first so `access_handle_host_receivers_`
  // retains non-zero capacity while empty when the manager is later destroyed.
  {
    auto [warmup_result, warmup_file, warmup_access_handle_remote] =
        OpenAccessHandle(
            blink::mojom::FileSystemAccessAccessHandleLockMode::kReadwrite);
    ASSERT_EQ(warmup_result->status, FileSystemAccessStatus::kOk);
    ASSERT_TRUE(warmup_access_handle_remote.is_valid());
    mojo::Remote<blink::mojom::FileSystemAccessAccessHandleHost> warmup_remote(
        std::move(warmup_access_handle_remote));
    base::test::TestFuture<void> close_future;
    warmup_remote->Close(close_future.GetCallback());
    EXPECT_TRUE(close_future.Wait());
  }

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
      writer_future;
  handle_->CreateFileWriter(
      /*keep_existing_data=*/false, /*auto_close=*/false,
      blink::mojom::FileSystemAccessWritableFileStreamLockMode::kExclusive,
      writer_future.GetCallback());
  auto [writer_result, writer_remote] = writer_future.Take();
  ASSERT_EQ(writer_result->status, FileSystemAccessStatus::kOk);
  ASSERT_TRUE(writer_remote.is_valid());

  bfcache_rfh->SetLifecycleState(
      RenderFrameHostImpl::LifecycleStateImpl::kInBackForwardCache);

  WebContents* active_web_contents =
      web_contents_factory_.CreateWebContents(&browser_context_);
  static_cast<TestWebContents*>(active_web_contents)
      ->NavigateAndCommit(test_src_url_);
  const FileSystemAccessManagerImpl::BindingContext active_context(
      test_src_storage_key_, test_src_url_,
      active_web_contents->GetPrimaryMainFrame()->GetGlobalId());

  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> active_file_handle(
      manager_->CreateFileHandle(active_context, test_file_url_, "test",
                                 shared_handle_state));
  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      blink::mojom::FileSystemAccessAccessHandleFilePtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessAccessHandleHost>>
      pending_future;
  active_file_handle->OpenAccessHandle(
      blink::mojom::FileSystemAccessAccessHandleLockMode::kReadwrite,
      pending_future.GetCallback());
  active_file_handle.FlushForTesting();
  EXPECT_FALSE(pending_future.IsReady());
  EXPECT_TRUE(bfcache_rfh->is_evicted_from_back_forward_cache());

  handle_.reset();
  manager_.reset();
}

TEST_F(FileSystemAccessAccessHandleTest, OpenAccessHandleLockModes_Readwrite) {
  // For a file with an open access handle in READWRITE mode, no other access
  // handles can be open.
  mojo::PendingRemote<blink::mojom::FileSystemAccessAccessHandleHost>
      access_handle_remote;

  blink::mojom::FileSystemAccessErrorPtr result;
  blink::mojom::FileSystemAccessAccessHandleFilePtr file;
  std::tie(result, file, access_handle_remote) = OpenAccessHandle(
      blink::mojom::FileSystemAccessAccessHandleLockMode::kReadwrite);
  EXPECT_EQ(result->status, FileSystemAccessStatus::kOk);

  // Cannot open another access handle in READWRITE mode.
  EXPECT_EQ(TestLockMode(
                blink::mojom::FileSystemAccessAccessHandleLockMode::kReadwrite),
            FileSystemAccessStatus::kNoModificationAllowedError);

  // Cannot open another access handle in a different mode.
  EXPECT_EQ(TestLockMode(
                blink::mojom::FileSystemAccessAccessHandleLockMode::kReadOnly),
            FileSystemAccessStatus::kNoModificationAllowedError);
  EXPECT_EQ(
      TestLockMode(
          blink::mojom::FileSystemAccessAccessHandleLockMode::kReadwriteUnsafe),
      FileSystemAccessStatus::kNoModificationAllowedError);
}

TEST_F(FileSystemAccessAccessHandleTest, OpenAccessHandleLockModes_ReadOnly) {
  // For a file with an open access handle in READ_ONLY mode, only access
  // handles in READ_ONLY mode may be open.
  mojo::PendingRemote<blink::mojom::FileSystemAccessAccessHandleHost>
      access_handle_remote;

  blink::mojom::FileSystemAccessErrorPtr result;
  blink::mojom::FileSystemAccessAccessHandleFilePtr file;
  std::tie(result, file, access_handle_remote) = OpenAccessHandle(
      blink::mojom::FileSystemAccessAccessHandleLockMode::kReadOnly);
  EXPECT_EQ(result->status, FileSystemAccessStatus::kOk);

  // Can open another access handle in READ_ONLY mode.
  EXPECT_EQ(TestLockMode(
                blink::mojom::FileSystemAccessAccessHandleLockMode::kReadOnly),
            FileSystemAccessStatus::kOk);

  // Cannot open another access handle in a different mode.
  EXPECT_EQ(TestLockMode(
                blink::mojom::FileSystemAccessAccessHandleLockMode::kReadwrite),
            FileSystemAccessStatus::kNoModificationAllowedError);
  EXPECT_EQ(
      TestLockMode(
          blink::mojom::FileSystemAccessAccessHandleLockMode::kReadwriteUnsafe),
      FileSystemAccessStatus::kNoModificationAllowedError);
}

TEST_F(FileSystemAccessAccessHandleTest,
       OpenAccessHandleLockModes_ReadwriteUnsafe) {
  // For a file with an open access handle in READWRITE_UNSAFE mode, only access
  // handles in READWRITE_UNSAFE mode may be open.
  mojo::PendingRemote<blink::mojom::FileSystemAccessAccessHandleHost>
      access_handle_remote;

  blink::mojom::FileSystemAccessErrorPtr result;
  blink::mojom::FileSystemAccessAccessHandleFilePtr file;
  std::tie(result, file, access_handle_remote) = OpenAccessHandle(
      blink::mojom::FileSystemAccessAccessHandleLockMode::kReadwriteUnsafe);
  EXPECT_EQ(result->status, FileSystemAccessStatus::kOk);

  // Can open another access handle in READ_ONLY mode.
  EXPECT_EQ(
      TestLockMode(
          blink::mojom::FileSystemAccessAccessHandleLockMode::kReadwriteUnsafe),
      FileSystemAccessStatus::kOk);

  // Cannot open another access handle in a different mode.
  EXPECT_EQ(TestLockMode(
                blink::mojom::FileSystemAccessAccessHandleLockMode::kReadwrite),
            FileSystemAccessStatus::kNoModificationAllowedError);
  EXPECT_EQ(TestLockMode(
                blink::mojom::FileSystemAccessAccessHandleLockMode::kReadOnly),
            FileSystemAccessStatus::kNoModificationAllowedError);
}

class FileSystemAccessFileHandleImplRenameTest
    : public FileSystemAccessFileHandleImplTestBase {};

TEST_F(FileSystemAccessFileHandleImplRenameTest, NoWriteAccess) {
  base::FilePath file;
  ASSERT_TRUE(base::CreateTemporaryFileInDir(dir_.GetPath(), &file));
  base::FilePath renamed_file = file.DirName().AppendASCII("new_name.txt");

  auto handle = GetHandleWithPermissions(file, /*read_grant=*/allow_grant_,
                                         /*write_grant=*/ask_grant_);

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Rename(renamed_file.BaseName().AsUTF8Unsafe(), future.GetCallback());
  EXPECT_EQ(future.Get()->status, FileSystemAccessStatus::kPermissionDenied);
  EXPECT_TRUE(base::PathExists(file));
  EXPECT_FALSE(base::PathExists(renamed_file));
}

TEST_F(FileSystemAccessFileHandleImplRenameTest, HasWriteAccess) {
  base::FilePath file;
  ASSERT_TRUE(base::CreateTemporaryFileInDir(dir_.GetPath(), &file));
  base::FilePath renamed_file = file.DirName().AppendASCII("new_name.txt");

  auto handle = GetHandleWithPermissions(file, /*read_grant=*/allow_grant_,
                                         /*write_grant=*/allow_grant_);

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Rename(renamed_file.BaseName().AsUTF8Unsafe(), future.GetCallback());
  EXPECT_EQ(future.Get()->status, FileSystemAccessStatus::kOk);
  EXPECT_FALSE(base::PathExists(file));
  EXPECT_TRUE(base::PathExists(renamed_file));
}

TEST_F(FileSystemAccessFileHandleImplRenameTest,
       SourceReplacedByDirectoryFails) {
  base::FilePath source_path = dir_.GetPath().AppendASCII("source.ext");
  ASSERT_TRUE(base::WriteFile(source_path, "sample_data"));
  base::FilePath renamed_path = dir_.GetPath().AppendASCII("renamed.ext");

  auto handle = GetHandleWithPermissions(
      source_path, /*read_grant=*/allow_grant_, /*write_grant=*/allow_grant_);

  // Replace the source file with a directory at the same path.
  ASSERT_TRUE(base::DeleteFile(source_path));
  ASSERT_TRUE(base::CreateDirectory(source_path));
  ASSERT_TRUE(
      base::WriteFile(source_path.AppendASCII("nested.txt"), "sample_data"));

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Rename(renamed_path.BaseName().AsUTF8Unsafe(), future.GetCallback());
  EXPECT_EQ(future.Get()->status, FileSystemAccessStatus::kFileError);
  EXPECT_EQ(future.Get()->file_error, base::File::FILE_ERROR_NOT_A_FILE);
  EXPECT_TRUE(base::DirectoryExists(source_path));
  EXPECT_FALSE(base::PathExists(renamed_path));
}

class FileSystemAccessFileHandleImplMoveTest
    : public FileSystemAccessFileHandleImplTestBase {};

TEST_F(FileSystemAccessFileHandleImplMoveTest, NoWriteAccess) {
  base::FilePath dest_dir;
  ASSERT_TRUE(base::CreateTemporaryDirInDir(
      dir_.GetPath(), FILE_PATH_LITERAL("dest"), &dest_dir));
  base::FilePath file;
  ASSERT_TRUE(base::CreateTemporaryFileInDir(dir_.GetPath(), &file));
  base::FilePath renamed_file = dest_dir.AppendASCII("new_name.txt");

  auto dest_dir_handle =
      GetDirectoryHandleWithPermissions(dest_dir, /*read_grant=*/allow_grant_,
                                        /*write_grant=*/allow_grant_);
  auto handle = GetHandleWithPermissions(file, /*read_grant=*/allow_grant_,
                                         /*write_grant=*/deny_grant_);

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> dir_remote;
  manager_->CreateTransferToken(*dest_dir_handle,
                                dir_remote.InitWithNewPipeAndPassReceiver());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Move(std::move(dir_remote), renamed_file.BaseName().AsUTF8Unsafe(),
               future.GetCallback());
  EXPECT_EQ(future.Get()->status, FileSystemAccessStatus::kPermissionDenied);
  EXPECT_TRUE(base::PathExists(file));
  EXPECT_FALSE(base::PathExists(renamed_file));
}

TEST_F(FileSystemAccessFileHandleImplMoveTest, NoDestWriteAccess) {
  base::FilePath dest_dir;
  ASSERT_TRUE(base::CreateTemporaryDirInDir(
      dir_.GetPath(), FILE_PATH_LITERAL("dest"), &dest_dir));
  base::FilePath file;
  ASSERT_TRUE(base::CreateTemporaryFileInDir(dir_.GetPath(), &file));
  base::FilePath renamed_file = dest_dir.AppendASCII("new_name.txt");

  auto dest_dir_handle =
      GetDirectoryHandleWithPermissions(dest_dir, /*read_grant=*/allow_grant_,
                                        /*write_grant=*/deny_grant_);
  auto handle = GetHandleWithPermissions(file, /*read_grant=*/allow_grant_,
                                         /*write_grant=*/allow_grant_);

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> dir_remote;
  manager_->CreateTransferToken(*dest_dir_handle,
                                dir_remote.InitWithNewPipeAndPassReceiver());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Move(std::move(dir_remote), renamed_file.BaseName().AsUTF8Unsafe(),
               future.GetCallback());
  EXPECT_EQ(future.Get()->status, FileSystemAccessStatus::kPermissionDenied);
  EXPECT_TRUE(base::PathExists(file));
  EXPECT_FALSE(base::PathExists(renamed_file));
}

TEST_F(FileSystemAccessFileHandleImplMoveTest, HasDestWriteAccess) {
  base::FilePath dest_dir;
  ASSERT_TRUE(base::CreateTemporaryDirInDir(
      dir_.GetPath(), FILE_PATH_LITERAL("dest"), &dest_dir));
  base::FilePath file;
  ASSERT_TRUE(base::CreateTemporaryFileInDir(dir_.GetPath(), &file));
  base::FilePath renamed_file = dest_dir.AppendASCII("new_name.txt");

  auto dest_dir_handle =
      GetDirectoryHandleWithPermissions(dest_dir, /*read_grant=*/allow_grant_,
                                        /*write_grant=*/allow_grant_);
  auto handle = GetHandleWithPermissions(file, /*read_grant=*/allow_grant_,
                                         /*write_grant=*/allow_grant_);

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> dir_remote;
  manager_->CreateTransferToken(*dest_dir_handle,
                                dir_remote.InitWithNewPipeAndPassReceiver());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Move(std::move(dir_remote), renamed_file.BaseName().AsUTF8Unsafe(),
               future.GetCallback());
  EXPECT_EQ(future.Get()->status, FileSystemAccessStatus::kOk);
  EXPECT_FALSE(base::PathExists(file));
  EXPECT_TRUE(base::PathExists(renamed_file));
}

TEST_F(FileSystemAccessFileHandleImplMoveTest, SourceReplacedByDirectoryFails) {
  base::FilePath dest_dir;
  ASSERT_TRUE(base::CreateTemporaryDirInDir(
      dir_.GetPath(), FILE_PATH_LITERAL("dest"), &dest_dir));
  base::FilePath source_path = dir_.GetPath().AppendASCII("source.ext");
  ASSERT_TRUE(base::WriteFile(source_path, "sample_data"));
  base::FilePath moved_path = dest_dir.AppendASCII("moved.ext");

  auto dest_dir_handle =
      GetDirectoryHandleWithPermissions(dest_dir, /*read_grant=*/allow_grant_,
                                        /*write_grant=*/allow_grant_);
  auto handle = GetHandleWithPermissions(
      source_path, /*read_grant=*/allow_grant_, /*write_grant=*/allow_grant_);

  // Replace the source file with a directory at the same path.
  ASSERT_TRUE(base::DeleteFile(source_path));
  ASSERT_TRUE(base::CreateDirectory(source_path));
  ASSERT_TRUE(
      base::WriteFile(source_path.AppendASCII("nested.txt"), "sample_data"));

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> dir_remote;
  manager_->CreateTransferToken(*dest_dir_handle,
                                dir_remote.InitWithNewPipeAndPassReceiver());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Move(std::move(dir_remote), moved_path.BaseName().AsUTF8Unsafe(),
               future.GetCallback());
  EXPECT_EQ(future.Get()->status, FileSystemAccessStatus::kFileError);
  EXPECT_EQ(future.Get()->file_error, base::File::FILE_ERROR_NOT_A_FILE);
  EXPECT_TRUE(base::DirectoryExists(source_path));
  EXPECT_FALSE(base::PathExists(moved_path));
}

// A write-only source handle (e.g. one whose read grant was revoked by
// remove()) must not be moved into a directory the site can read.
// See crbug.com/523741272.
TEST_F(FileSystemAccessFileHandleImplMoveTest, NoReadAccess) {
  base::FilePath dest_dir;
  ASSERT_TRUE(base::CreateTemporaryDirInDir(
      dir_.GetPath(), FILE_PATH_LITERAL("dest"), &dest_dir));
  base::FilePath file;
  ASSERT_TRUE(base::CreateTemporaryFileInDir(dir_.GetPath(), &file));
  base::FilePath renamed_file = dest_dir.AppendASCII("new_name.txt");

  auto dest_dir_handle =
      GetDirectoryHandleWithPermissions(dest_dir, /*read_grant=*/allow_grant_,
                                        /*write_grant=*/allow_grant_);
  auto handle = GetHandleWithPermissions(file, /*read_grant=*/deny_grant_,
                                         /*write_grant=*/allow_grant_);

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> dir_remote;
  manager_->CreateTransferToken(*dest_dir_handle,
                                dir_remote.InitWithNewPipeAndPassReceiver());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Move(std::move(dir_remote), renamed_file.BaseName().AsUTF8Unsafe(),
               future.GetCallback());
  EXPECT_EQ(future.Get()->status, FileSystemAccessStatus::kPermissionDenied);
  EXPECT_TRUE(base::PathExists(file));
  EXPECT_FALSE(base::PathExists(renamed_file));
}

// A write-only source handle may still be moved into a write-only directory.
// The destination has no read grant, so the moved file cannot become readable.
TEST_F(FileSystemAccessFileHandleImplMoveTest, NoReadAccessWriteOnlyDest) {
  base::FilePath dest_dir;
  ASSERT_TRUE(base::CreateTemporaryDirInDir(
      dir_.GetPath(), FILE_PATH_LITERAL("dest"), &dest_dir));
  base::FilePath file;
  ASSERT_TRUE(base::CreateTemporaryFileInDir(dir_.GetPath(), &file));
  base::FilePath renamed_file = dest_dir.AppendASCII("new_name.txt");

  auto dest_dir_handle =
      GetDirectoryHandleWithPermissions(dest_dir, /*read_grant=*/deny_grant_,
                                        /*write_grant=*/allow_grant_);
  auto handle = GetHandleWithPermissions(file, /*read_grant=*/deny_grant_,
                                         /*write_grant=*/allow_grant_);

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> dir_remote;
  manager_->CreateTransferToken(*dest_dir_handle,
                                dir_remote.InitWithNewPipeAndPassReceiver());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Move(std::move(dir_remote), renamed_file.BaseName().AsUTF8Unsafe(),
               future.GetCallback());
  EXPECT_EQ(future.Get()->status, FileSystemAccessStatus::kOk);
  EXPECT_FALSE(base::PathExists(file));
  EXPECT_TRUE(base::PathExists(renamed_file));
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(FileSystemAccessFileHandleImplMoveTest,
       ContentUriRenameMoveNotSupported) {
  base::FilePath dest_dir;
  ASSERT_TRUE(base::CreateTemporaryDirInDir(
      dir_.GetPath(), FILE_PATH_LITERAL("dest"), &dest_dir));
  base::FilePath file;
  ASSERT_TRUE(base::CreateTemporaryFileInDir(dir_.GetPath(), &file));
  base::FilePath renamed_file = file.DirName().AppendASCII("new_name.txt");
  base::FilePath moved_file = dest_dir.AppendASCII("new_name.txt");

  base::FilePath content_uri_dest_dir =
      *base::test::android::GetContentUriFromCacheDirFilePath(dest_dir);
  base::FilePath content_uri_file =
      *base::test::android::GetContentUriFromCacheDirFilePath(file);

  auto dest_dir_handle = GetDirectoryHandleWithPermissions(
      content_uri_dest_dir, /*read_grant=*/allow_grant_,
      /*write_grant=*/allow_grant_);
  auto handle =
      GetHandleWithPermissions(content_uri_file, /*read_grant=*/allow_grant_,
                               /*write_grant=*/allow_grant_);

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> dir_remote;
  manager_->CreateTransferToken(*dest_dir_handle,
                                dir_remote.InitWithNewPipeAndPassReceiver());

  // Rename is not supported.
  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> rename_future;
  handle->Rename(renamed_file.BaseName().AsUTF8Unsafe(),
                 rename_future.GetCallback());
  EXPECT_EQ(rename_future.Get()->status,
            FileSystemAccessStatus::kInvalidModificationError);
  EXPECT_TRUE(base::PathExists(file));
  EXPECT_FALSE(base::PathExists(renamed_file));

  // Move is not supported.
  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> move_future;
  handle->Move(std::move(dir_remote), moved_file.BaseName().AsUTF8Unsafe(),
               move_future.GetCallback());
  EXPECT_EQ(move_future.Get()->status,
            FileSystemAccessStatus::kInvalidModificationError);
  EXPECT_TRUE(base::PathExists(file));
  EXPECT_FALSE(base::PathExists(moved_file));
}
#endif

#if BUILDFLAG(IS_MAC)
// Tests that swap file cloning (i.e. creating a swap file using underlying
// platform support for copy-on-write files) behaves as expected. Swap file
// cloning requires storage::kFileSystemTypeLocal.
class FileSystemAccessFileHandleSwapFileCloningTest
    : public FileSystemAccessFileHandleImplTestBase {
 public:
  enum class CloneFileResult {
    kDidNotAttempt,
    kAttemptedAndAborted,
    kAttemptedAndCompletedUnexpectedly,
    kAttemptedAndCompletedAsExpected
  };

  void SetUp() override {
    SetupHelper(storage::kFileSystemTypeLocal, /*is_incognito=*/false,
                /*use_content_uri=*/false);
  }

  CloneFileResult GetCloneFileResult(
      const std::unique_ptr<FileSystemAccessFileHandleImpl>& handle) {
    auto maybe_clone_result = handle->get_swap_file_clone_result_for_testing();

    if (!maybe_clone_result.has_value()) {
      return CloneFileResult::kDidNotAttempt;
    }

    if (maybe_clone_result.value() == base::File::Error::FILE_ERROR_ABORT) {
      return CloneFileResult::kAttemptedAndAborted;
    }

    // We should not attempt to clone the file if the swap file exists. Other
    // errors are okay.
    if (maybe_clone_result.value() == base::File::Error::FILE_ERROR_EXISTS) {
      return CloneFileResult::kAttemptedAndCompletedUnexpectedly;
    }

    // Ideally we could just check that the result is FILE_OK, but
    // clonefile() may spuriously fail. See https://crbug.com/1439179. For the
    // purposes of these tests, we'll consider these spurious errors as
    // "expected".
    return CloneFileResult::kAttemptedAndCompletedAsExpected;
  }
};

TEST_F(FileSystemAccessFileHandleSwapFileCloningTest, BasicClone) {
  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
      future;
  handle_->CreateFileWriter(
      /*keep_existing_data=*/true,
      /*auto_close=*/false,
      blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
      future.GetCallback());
  blink::mojom::FileSystemAccessErrorPtr result;
  mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter> writer_remote;
  std::tie(result, writer_remote) = future.Take();
  EXPECT_EQ(result->status, FileSystemAccessStatus::kOk);
  EXPECT_TRUE(writer_remote.is_valid());
  EXPECT_EQ(GetCloneFileResult(handle_),
            CloneFileResult::kAttemptedAndCompletedAsExpected);
}

TEST_F(FileSystemAccessFileHandleSwapFileCloningTest,
       IgnoringExistingDataDoesNotClone) {
  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
      future;
  handle_->CreateFileWriter(
      /*keep_existing_data=*/false,
      /*auto_close=*/false,
      blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
      future.GetCallback());
  blink::mojom::FileSystemAccessErrorPtr result;
  mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter> writer_remote;
  std::tie(result, writer_remote) = future.Take();
  EXPECT_EQ(result->status, FileSystemAccessStatus::kOk);
  EXPECT_TRUE(writer_remote.is_valid());
  EXPECT_EQ(GetCloneFileResult(handle_), CloneFileResult::kDidNotAttempt);
}

TEST_F(FileSystemAccessFileHandleSwapFileCloningTest, HandleExistingSwapFile) {
  const FileSystemURL swap_url =
      file_system_context_->CreateCrackedFileSystemURL(
          test_src_storage_key_, storage::kFileSystemTypeLocal,
          dir_.GetPath().AppendASCII("test.crswap"));

  // Create pre-existing swap file.
  ASSERT_EQ(base::File::FILE_OK, storage::AsyncFileTestHelper::CreateFile(
                                     file_system_context_.get(), swap_url));

  // Creating the writer still succeeds, even though clonefile() will fail if
  // the destination file already exists.
  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
      future;
  handle_->CreateFileWriter(
      /*keep_existing_data=*/true,
      /*auto_close=*/false,
      blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
      future.GetCallback());
  blink::mojom::FileSystemAccessErrorPtr result;
  mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter> writer_remote;
  std::tie(result, writer_remote) = future.Take();
  EXPECT_EQ(result->status, FileSystemAccessStatus::kOk);
  EXPECT_TRUE(writer_remote.is_valid());
  EXPECT_EQ(GetCloneFileResult(handle_),
            CloneFileResult::kAttemptedAndCompletedAsExpected);
}

TEST_F(FileSystemAccessFileHandleSwapFileCloningTest, HandleCloneFailure) {
  handle_->set_swap_file_cloning_will_fail_for_testing();

  // Creating the writer still succeeds, even if cloning fails.
  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
      future;
  handle_->CreateFileWriter(
      /*keep_existing_data=*/true,
      /*auto_close=*/false,
      blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
      future.GetCallback());
  blink::mojom::FileSystemAccessErrorPtr result;
  mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter> writer_remote;
  std::tie(result, writer_remote) = future.Take();
  EXPECT_EQ(result->status, FileSystemAccessStatus::kOk);
  EXPECT_TRUE(writer_remote.is_valid());
  EXPECT_EQ(GetCloneFileResult(handle_), CloneFileResult::kAttemptedAndAborted);
}

TEST_F(FileSystemAccessFileHandleSwapFileCloningTest,
       HandleDanglingSymlinkSwapFile) {
  const base::FilePath swap_path = dir_.GetPath().AppendASCII("test.crswap");
  const base::FilePath symlink_target =
      dir_.GetPath().AppendASCII("symlink_target");
  ASSERT_TRUE(base::CreateSymbolicLink(symlink_target, swap_path));
  ASSERT_FALSE(base::PathExists(symlink_target));

  // A dangling symlink at `test.crswap` passes `FileExists` as NOT_FOUND
  // because `LocalFileUtil` hides symlinks, so `CreateCowSwapFile` must reject
  // the symlink rather than letting `clonefile()` follow it and create
  // `symlink_target`, and advance to `test.1.crswap`.
  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
      future;
  handle_->CreateFileWriter(
      /*keep_existing_data=*/true,
      /*auto_close=*/false,
      blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
      future.GetCallback());
  blink::mojom::FileSystemAccessErrorPtr result;
  mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter> writer_remote;
  std::tie(result, writer_remote) = future.Take();
  EXPECT_EQ(result->status, FileSystemAccessStatus::kOk);
  EXPECT_TRUE(writer_remote.is_valid());
  EXPECT_EQ(GetCloneFileResult(handle_),
            CloneFileResult::kAttemptedAndCompletedAsExpected);
  EXPECT_FALSE(base::PathExists(symlink_target));
  EXPECT_TRUE(base::IsLink(swap_path));
  EXPECT_TRUE(base::PathExists(dir_.GetPath().AppendASCII("test.1.crswap")));
}

TEST_F(FileSystemAccessFileHandleSwapFileCloningTest, SymlinkSourceFileFails) {
  const base::FilePath other_path = dir_.GetPath().AppendASCII("other");
  ASSERT_TRUE(base::WriteFile(other_path, "secret"));
  ASSERT_TRUE(base::DeleteFile(test_file_url_.path()));
  ASSERT_TRUE(base::CreateSymbolicLink(other_path, test_file_url_.path()));

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
      future;
  handle_->CreateFileWriter(
      /*keep_existing_data=*/true,
      /*auto_close=*/false,
      blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
      future.GetCallback());
  blink::mojom::FileSystemAccessErrorPtr result;
  mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter> writer_remote;
  std::tie(result, writer_remote) = future.Take();
  EXPECT_EQ(result->status, FileSystemAccessStatus::kFileError);
  EXPECT_EQ(result->file_error, base::File::FILE_ERROR_NOT_FOUND);
  EXPECT_FALSE(writer_remote.is_valid());
  // `HasWritePermission()` rejects invalid root scopes before swap cloning
  // runs.
  EXPECT_EQ(handle_->get_swap_file_clone_result_for_testing(), std::nullopt);
  EXPECT_FALSE(base::PathExists(dir_.GetPath().AppendASCII("test.crswap")));
}

TEST_F(FileSystemAccessFileHandleSwapFileCloningTest,
       SymlinkSourceFileFails_RootSymlinkCheckDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      storage::features::kFileSystemAccessLocalRootSymlinkCheck);

  const base::FilePath other_path = dir_.GetPath().AppendASCII("other");
  ASSERT_TRUE(base::WriteFile(other_path, "secret"));
  ASSERT_TRUE(base::DeleteFile(test_file_url_.path()));
  ASSERT_TRUE(base::CreateSymbolicLink(other_path, test_file_url_.path()));

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
      future;
  handle_->CreateFileWriter(
      /*keep_existing_data=*/true,
      /*auto_close=*/false,
      blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
      future.GetCallback());
  auto [result, writer_remote] = future.Take();
  EXPECT_EQ(result->status, FileSystemAccessStatus::kFileError);
  EXPECT_EQ(result->file_error, base::File::FILE_ERROR_NOT_FOUND);
  EXPECT_FALSE(writer_remote.is_valid());
  EXPECT_EQ(handle_->get_swap_file_clone_result_for_testing(),
            base::File::Error::FILE_ERROR_NOT_FOUND);
  EXPECT_FALSE(base::PathExists(dir_.GetPath().AppendASCII("test.crswap")));
}
#endif  // BUILDFLAG(IS_MAC)

struct MovePermissionsTestCase {
  // Is there a file to be overwritten?
  bool target_present;
  // Does the site have user activation?
  bool gesture_present;
  // Is the parent directory check feature enabled?
  bool parent_check_enabled;
};

// Uses a mock permission context to ensure the correct permission grant for the
// target file (and parent, for renames) is used, since moves retrieve the
// target's permission grant via GetSharedHandleStateForNonSandboxedPath() which
// always returns GRANTED for tests without a permission context.
//
// Moves do not call GetSharedHandleStateForNonSandboxedPath() on the
// destination directory, so the above tests are sufficient to test moves
// without access to the destination directory. These tests always grant write
// access to the destination directory.
class FileSystemAccessFileHandleImplMovePermissionsTest
    : public FileSystemAccessFileHandleImplTestBase,
      public testing::WithParamInterface<MovePermissionsTestCase> {
 public:
  void SetUp() override {
    base::CommandLine::ForCurrentProcess()->AppendSwitch(
        switches::kEnableExperimentalWebPlatformFeatures);
    if (GetParam().parent_check_enabled) {
      // Enable the feature and FORCE it to run everywhere (`only_in_homedir`
      // = false) so we can test it in the test's temporary directory.
      scoped_feature_list.InitAndEnableFeatureWithParameters(
          features::kFileSystemAccessRenameRequiresParentWritePermission,
          {{"OnlyInHomedir", "false"}});
    } else {
      scoped_feature_list.InitAndDisableFeature(
          features::kFileSystemAccessRenameRequiresParentWritePermission);
    }
    SetupHelper(storage::kFileSystemTypeLocal, /*is_incognito=*/false,
                /*use_content_uri=*/false);
    manager_->SetPermissionContextForTesting(&permission_context_);
  }

  bool target_present() const { return GetParam().target_present; }
  bool gesture_present() const { return GetParam().gesture_present; }

  std::pair<base::FilePath, base::FilePath> CreateSourceAndMaybeTarget() {
    base::FilePath source;
    EXPECT_TRUE(base::CreateTemporaryFileInDir(dir_.GetPath(), &source));

    base::FilePath target;
    if (target_present()) {
      EXPECT_TRUE(base::CreateTemporaryFileInDir(dir_.GetPath(), &target));
    } else {
      target = dir_.GetPath().AppendASCII("new_name.txt");
    }

    return {source, target};
  }

  void SetupRenamePermissionExpectations(
      const url::Origin& origin,
      const base::FilePath& target,
      scoped_refptr<FixedFileSystemAccessPermissionGrant> target_grant,
      bool parent_check_enabled,
      scoped_refptr<FixedFileSystemAccessPermissionGrant> parent_grant) {
    EXPECT_CALL(permission_context_,
                GetReadPermissionGrant(
                    origin, content::PathInfo(target),
                    FileSystemAccessPermissionContext::HandleType::kFile,
                    FileSystemAccessPermissionContext::AccessTrigger::
                        kProgrammaticRead))
        .WillOnce(testing::Return(target_grant));
    EXPECT_CALL(permission_context_,
                GetWritePermissionGrant(
                    origin, content::PathInfo(target),
                    FileSystemAccessPermissionContext::HandleType::kFile,
                    FileSystemAccessPermissionContext::AccessTrigger::
                        kProgrammaticRead))
        .WillOnce(testing::Return(target_grant));

    const bool target_write_granted =
        target_grant->GetStatus() == PermissionStatus::GRANTED;

    if (parent_check_enabled && !target_write_granted) {
      auto parent_path = target.DirName();
      EXPECT_CALL(permission_context_,
                  GetReadPermissionGrant(
                      origin, content::PathInfo(parent_path),
                      FileSystemAccessPermissionContext::HandleType::kDirectory,
                      FileSystemAccessPermissionContext::AccessTrigger::
                          kProgrammaticRead))
          .WillOnce(testing::Return(parent_grant));
      EXPECT_CALL(permission_context_,
                  GetWritePermissionGrant(
                      origin, content::PathInfo(parent_path),
                      FileSystemAccessPermissionContext::HandleType::kDirectory,
                      FileSystemAccessPermissionContext::AccessTrigger::
                          kProgrammaticRead))
          .WillOnce(testing::Return(parent_grant));
    }
  }

  void ExpectConfirmSensitiveEntryAccess(
      const base::FilePath& path,
      FileSystemAccessPermissionContext::AccessTrigger trigger,
      FileSystemAccessPermissionContext::SensitiveEntryResult result) {
    EXPECT_CALL(
        permission_context_,
        ConfirmSensitiveEntryAccess_(
            test_src_storage_key_.origin(), content::PathInfo(path),
            FileSystemAccessPermissionContext::HandleType::kFile, trigger,
            web_contents_->GetPrimaryMainFrame()->GetGlobalId(), testing::_))
        .WillOnce(base::test::RunOnceCallback<5>(result));
  }

  void ExpectRenameResult(
      const base::FilePath& source,
      const base::FilePath& target,
      scoped_refptr<FixedFileSystemAccessPermissionGrant> target_grant,
      FileSystemAccessStatus expected_status,
      bool expects_safe_name = true,
      std::optional<FileSystemAccessPermissionContext::SensitiveEntryResult>
          expected_sensitive_entry_result = std::nullopt,
      scoped_refptr<FixedFileSystemAccessPermissionGrant> parent_grant =
          nullptr,
      std::optional<FileSystemAccessPermissionContext::SensitiveEntryResult>
          expected_source_sensitive_entry_result = std::nullopt) {
    using SensitiveEntryResult =
        FileSystemAccessPermissionContext::SensitiveEntryResult;
    using AccessTrigger = FileSystemAccessPermissionContext::AccessTrigger;

    auto source_handle =
        GetHandleWithPermissions(source, /*read_grant=*/allow_grant_,
                                 /*write_grant=*/allow_grant_);
    auto target_handle =
        GetHandleWithPermissions(target, /*read_grant=*/target_grant,
                                 /*write_grant=*/target_grant);
    auto origin = test_src_storage_key_.origin();
    auto target_basename = target.BaseName();

    EXPECT_CALL(permission_context_, IsFileTypeDangerous_(target_basename))
        .WillRepeatedly(testing::Return(!expects_safe_name));

    auto source_check = expected_source_sensitive_entry_result;
    auto dest_check = expected_sensitive_entry_result;
    if (expected_status == FileSystemAccessStatus::kOk) {
      DCHECK(!source_check.has_value() ||
             *source_check == SensitiveEntryResult::kAllowed);
      DCHECK(!dest_check.has_value() ||
             *dest_check == SensitiveEntryResult::kAllowed);
      source_check = SensitiveEntryResult::kAllowed;
      dest_check = SensitiveEntryResult::kAllowed;
    } else if (dest_check.has_value() && !source_check.has_value()) {
      source_check = SensitiveEntryResult::kAllowed;
    }
    if (source_check.has_value() && source != target) {
      ExpectConfirmSensitiveEntryAccess(
          source, AccessTrigger::kProgrammaticWrite, *source_check);
    }
    if (dest_check.has_value() &&
        source_check != SensitiveEntryResult::kAbort) {
      ExpectConfirmSensitiveEntryAccess(target, AccessTrigger::kSave,
                                        *dest_check);
    }

    if (!parent_grant) {
      parent_grant = allow_grant_;
    }

    if (expects_safe_name) {
      // If safe name check has passed, it should be expected to get grants.
      SetupRenamePermissionExpectations(origin, target, target_grant,
                                        GetParam().parent_check_enabled,
                                        parent_grant);
    }

    if (expected_status == FileSystemAccessStatus::kOk) {
      if (source != target) {
        // On Windows, CreateTemporaryFileInDir() creates files with the '.tmp'
        // extension. Safe Browsing checks are not run on same-file-system moves
        // in which the extension does not change. For more context, see
        // FileSystemAccessSafeMoveHelper::RequireAfterWriteChecks().
        if (source.Extension() != FILE_PATH_LITERAL(".tmp") ||
            target.Extension() != FILE_PATH_LITERAL(".tmp")) {
          EXPECT_CALL(
              permission_context_,
              PerformAfterWriteChecks_(testing::_, testing::_, testing::_))
              .WillOnce(base::test::RunOnceCallback<2>(
                  FileSystemAccessPermissionContext::AfterWriteCheckResult::
                      kAllow));
        }
      }
      EXPECT_CALL(permission_context_,
                  NotifyEntryMoved(origin, PathInfo(source), PathInfo(target)));
    }

    // No after-write checks needed since the file should not have been moved on
    // failure.
    if (gesture_present()) {
      static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame())
          ->SimulateUserActivation();
    }

    base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
    source_handle->Rename(target_basename.AsUTF8Unsafe(), future.GetCallback());
    EXPECT_EQ(future.Get()->status, expected_status);

    if (expected_status == FileSystemAccessStatus::kOk) {
      if (source != target) {
        EXPECT_FALSE(base::PathExists(source));
      }
      EXPECT_TRUE(base::PathExists(target));
    } else {
      EXPECT_TRUE(base::PathExists(source));
      EXPECT_EQ(target_present(), base::PathExists(target));
    }
  }

  void ExpectFileRenameSuccess(
      const base::FilePath& source,
      const base::FilePath& target,
      scoped_refptr<FixedFileSystemAccessPermissionGrant> target_grant) {
    ExpectRenameResult(source, target, target_grant,
                       FileSystemAccessStatus::kOk);
  }

  void ExpectFileRenameFailure(
      const base::FilePath& source,
      const base::FilePath& target,
      scoped_refptr<FixedFileSystemAccessPermissionGrant> target_grant,
      FileSystemAccessStatus result,
      bool expects_safe_name = true,
      std::optional<FileSystemAccessPermissionContext::SensitiveEntryResult>
          expected_sensitive_entry_result = std::nullopt,
      scoped_refptr<FixedFileSystemAccessPermissionGrant> parent_grant =
          nullptr,
      std::optional<FileSystemAccessPermissionContext::SensitiveEntryResult>
          expected_source_sensitive_entry_result = std::nullopt) {
    ExpectRenameResult(source, target, target_grant, result, expects_safe_name,
                       expected_sensitive_entry_result, parent_grant,
                       expected_source_sensitive_entry_result);
  }

  void ExpectFileMoveSuccess(const base::FilePath& source,
                             const base::FilePath& target,
                             bool expect_source_blocklist_check = true) {
    using SensitiveEntryResult =
        FileSystemAccessPermissionContext::SensitiveEntryResult;
    using AccessTrigger = FileSystemAccessPermissionContext::AccessTrigger;

    base::FilePath target_parent = target.DirName();
    // File move cannot succeed if the site does not have write access to the
    // destination directory.
    auto dest_dir_handle = GetDirectoryHandleWithPermissions(
        target_parent, /*read_grant=*/allow_grant_,
        /*write_grant=*/allow_grant_);
    auto handle = GetHandleWithPermissions(source, /*read_grant=*/allow_grant_,
                                           /*write_grant=*/allow_grant_);
    auto origin = test_src_storage_key_.origin();
    auto target_basename = target.BaseName();

    EXPECT_CALL(permission_context_, IsFileTypeDangerous_(target_basename))
        .WillRepeatedly(testing::Return(false));
    if (expect_source_blocklist_check && source != target) {
      ExpectConfirmSensitiveEntryAccess(source,
                                        AccessTrigger::kProgrammaticWrite,
                                        SensitiveEntryResult::kAllowed);
    }
    ExpectConfirmSensitiveEntryAccess(target, AccessTrigger::kSave,
                                      SensitiveEntryResult::kAllowed);

    // These checks should only be called if the file is successfully moved.
    if (source != target) {
      // On Windows, CreateTemporaryFileInDir() creates files with the '.tmp'
      // extension. Safe Browsing checks are not run on same-file-system moves
      // in which the extension does not change. For more context, see
      // FileSystemAccessSafeMoveHelper::RequireAfterWriteChecks().
      if (source.Extension() != FILE_PATH_LITERAL(".tmp") ||
          target.Extension() != FILE_PATH_LITERAL(".tmp")) {
        EXPECT_CALL(
            permission_context_,
            PerformAfterWriteChecks_(testing::_, testing::_, testing::_))
            .WillOnce(base::test::RunOnceCallback<2>(
                FileSystemAccessPermissionContext::AfterWriteCheckResult::
                    kAllow));
      }
    }
    EXPECT_CALL(permission_context_,
                NotifyEntryMoved(origin, PathInfo(source), PathInfo(target)));

    mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> dir_remote;
    manager_->CreateTransferToken(*dest_dir_handle,
                                  dir_remote.InitWithNewPipeAndPassReceiver());

    base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
    handle->Move(std::move(dir_remote), target_basename.AsUTF8Unsafe(),
                 future.GetCallback());
    EXPECT_EQ(future.Get()->status, FileSystemAccessStatus::kOk);
    if (source != target) {
      EXPECT_FALSE(base::PathExists(source));
    }
    EXPECT_TRUE(base::PathExists(target));
  }

  void ExpectFileMoveFailure(
      const base::FilePath& source,
      const base::FilePath& target,
      scoped_refptr<FixedFileSystemAccessPermissionGrant> target_grant,
      FileSystemAccessStatus result,
      bool expects_safe_name = true,
      std::optional<FileSystemAccessPermissionContext::SensitiveEntryResult>
          expected_sensitive_entry_result = std::nullopt,
      std::optional<FileSystemAccessPermissionContext::SensitiveEntryResult>
          expected_source_sensitive_entry_result = std::nullopt) {
    using SensitiveEntryResult =
        FileSystemAccessPermissionContext::SensitiveEntryResult;
    using AccessTrigger = FileSystemAccessPermissionContext::AccessTrigger;

    base::FilePath target_parent = target.DirName();
    // The site has write access to the destination directory.
    auto dest_dir_handle = GetDirectoryHandleWithPermissions(
        target_parent, /*read_grant=*/target_grant,
        /*write_grant=*/target_grant);
    auto handle = GetHandleWithPermissions(source, /*read_grant=*/allow_grant_,
                                           /*write_grant=*/allow_grant_);
    auto target_basename = target.BaseName();

    EXPECT_CALL(permission_context_, IsFileTypeDangerous_(target_basename))
        .WillRepeatedly(testing::Return(!expects_safe_name));
    auto source_check = expected_source_sensitive_entry_result;
    if (expected_sensitive_entry_result.has_value() &&
        !source_check.has_value()) {
      source_check = SensitiveEntryResult::kAllowed;
    }
    if (source_check.has_value() && source != target) {
      ExpectConfirmSensitiveEntryAccess(
          source, AccessTrigger::kProgrammaticWrite, *source_check);
    }
    if (expected_sensitive_entry_result.has_value() &&
        source_check != SensitiveEntryResult::kAbort) {
      ExpectConfirmSensitiveEntryAccess(target, AccessTrigger::kSave,
                                        *expected_sensitive_entry_result);
    }

    // No after-write checks needed since the file should not have been moved.

    mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> dir_remote;
    manager_->CreateTransferToken(*dest_dir_handle,
                                  dir_remote.InitWithNewPipeAndPassReceiver());

    base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
    handle->Move(std::move(dir_remote), target_basename.AsUTF8Unsafe(),
                 future.GetCallback());
    EXPECT_EQ(future.Get()->status, result);

    // The source file should not have been removed.
    EXPECT_TRUE(base::PathExists(source));
    EXPECT_EQ(base::PathExists(target), target_present());
  }

 protected:
  testing::StrictMock<MockFileSystemAccessPermissionContext>
      permission_context_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    FileSystemAccessFileHandleImplMovePermissionsTest,
    ::testing::Values(
        // Flag disabled
        MovePermissionsTestCase{.target_present = false,
                                .gesture_present = false,
                                .parent_check_enabled = false},
        MovePermissionsTestCase{.target_present = false,
                                .gesture_present = true,
                                .parent_check_enabled = false},
        MovePermissionsTestCase{.target_present = true,
                                .gesture_present = false,
                                .parent_check_enabled = false},
        MovePermissionsTestCase{.target_present = true,
                                .gesture_present = true,
                                .parent_check_enabled = false},
        // Flag enabled
        MovePermissionsTestCase{.target_present = false,
                                .gesture_present = false,
                                .parent_check_enabled = true},
        MovePermissionsTestCase{.target_present = false,
                                .gesture_present = true,
                                .parent_check_enabled = true},
        MovePermissionsTestCase{.target_present = true,
                                .gesture_present = false,
                                .parent_check_enabled = true},
        MovePermissionsTestCase{.target_present = true,
                                .gesture_present = true,
                                .parent_check_enabled = true}),
    [](const testing::TestParamInfo<
        FileSystemAccessFileHandleImplMovePermissionsTest::ParamType>& info) {
      return base::StrCat(
          {(info.param.target_present ? "" : "No"), "TargetPresent_",
           (info.param.gesture_present ? "" : "No"), "GesturePresent_",
           (info.param.parent_check_enabled ? "" : "No"),
           "ParentCheckEnabled"});
    });

TEST_P(FileSystemAccessFileHandleImplMovePermissionsTest,
       Rename_HasTargetWriteAccess) {
  auto [source, target] = CreateSourceAndMaybeTarget();
  ExpectFileRenameSuccess(source, target, /*target_grant=*/allow_grant_);
}

TEST_P(FileSystemAccessFileHandleImplMovePermissionsTest,
       Rename_AskTargetWriteAccess) {
  auto [source, target] = CreateSourceAndMaybeTarget();

  // The site has not yet asked for access to the target entry.
  auto target_grant = ask_grant_;
  if (GetParam().parent_check_enabled) {
    // When the flag is enabled, we only check parent directory write
    // permission. Since parent write permission is granted by default, this
    // should always succeed.
    ExpectFileRenameSuccess(source, target, target_grant);
  } else {
    // Legacy behavior when the flag is disabled.
    if (!gesture_present()) {
      // The rename should fail because write access to the target is not
      // granted.
      ExpectFileRenameFailure(source, target, target_grant,
                              FileSystemAccessStatus::kPermissionDenied
                              // No user activation, so the sensitive entry
                              // access check is not performed.
      );
    } else if (target_present()) {
      // The rename should fail because write access to the target is not
      // granted.
      ExpectFileRenameFailure(
          source, target, target_grant,
          FileSystemAccessStatus::kInvalidModificationError,
          /*expects_safe_name=*/true,
          // With user activation, the sensitive entry access check should be
          // performed and allowed.
          FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed);
    } else {
      ExpectFileRenameSuccess(source, target, target_grant);
    }
  }
}

TEST_P(FileSystemAccessFileHandleImplMovePermissionsTest, Rename_SameFile) {
  auto [source, target] = CreateSourceAndMaybeTarget();

  target = source;

  ExpectFileRenameSuccess(source, target, /*target_grant=*/allow_grant_);
}

TEST_P(FileSystemAccessFileHandleImplMovePermissionsTest, Rename_UnsafeName) {
  auto [source, target] = CreateSourceAndMaybeTarget();

  ExpectFileRenameFailure(
      source, target, /*target_grant=*/allow_grant_,
      FileSystemAccessStatus::kInvalidArgument,
      /*expects_safe_name=*/false
      // The access is already granted to the target, so the sensitive entry
      // access check should not be performed.
  );
}

TEST_P(FileSystemAccessFileHandleImplMovePermissionsTest,
       Rename_SensitiveName) {
  auto [source, target] = CreateSourceAndMaybeTarget();

  ExpectFileRenameFailure(
      source, target, /*target_grant=*/allow_grant_,
      FileSystemAccessStatus::kInvalidArgument,
      /*expects_safe_name=*/true,
      // Let the test fail because the sensitive entry access check is aborted.
      FileSystemAccessPermissionContext::SensitiveEntryResult::kAbort);
}

TEST_P(FileSystemAccessFileHandleImplMovePermissionsTest,
       Rename_NoParentWriteAccessFails) {
  auto [source, target] = CreateSourceAndMaybeTarget();

  if (GetParam().parent_check_enabled) {
    // Rename fails if there's no parent directory write access, regardless of
    // the file access or user gesture.
    ExpectFileRenameFailure(source, target, /*target_grant=*/ask_grant_,
                            FileSystemAccessStatus::kPermissionDenied,
                            /*expects_safe_name=*/true,
                            /*expected_sensitive_entry_result=*/std::nullopt,
                            /*parent_grant=*/deny_grant_);
  } else {
    // Legacy behavior allows rename without parent write access if target write
    // access is granted.
    ExpectFileRenameSuccess(source, target, /*target_grant=*/allow_grant_);
  }
}

TEST_P(FileSystemAccessFileHandleImplMovePermissionsTest,
       Rename_HasSourceAndTargetWriteAccessButNoParentWriteAccess) {
  auto [source, target] = CreateSourceAndMaybeTarget();
  if (!target_present()) {
    return;
  }

  auto target_grant = allow_grant_;  // We have write access to target 'b'.
  auto parent_grant =
      deny_grant_;  // But no write access to the parent directory.

  // Both old and new behavior allow rename because we have target write access
  // without parent directory access.
  ExpectFileRenameSuccess(source, target, target_grant);
}

TEST_P(FileSystemAccessFileHandleImplMovePermissionsTest, Move) {
  auto [source, target] = CreateSourceAndMaybeTarget();

  ExpectFileMoveSuccess(source, target);
}

TEST_P(FileSystemAccessFileHandleImplMovePermissionsTest,
       Move_NoTargetWriteAccessFails) {
  auto [source, target] = CreateSourceAndMaybeTarget();
  ExpectFileMoveFailure(source, target, /*target_grant=*/ask_grant_,
                        FileSystemAccessStatus::kPermissionDenied);
}

TEST_P(FileSystemAccessFileHandleImplMovePermissionsTest, Move_SameFile) {
  auto [source, unused] = CreateSourceAndMaybeTarget();

  ExpectFileMoveSuccess(source, source);
}

TEST_P(FileSystemAccessFileHandleImplMovePermissionsTest, Move_UnsafeName) {
  auto [source, target] = CreateSourceAndMaybeTarget();

  ExpectFileMoveFailure(source, target, /*target_grant=*/allow_grant_,
                        FileSystemAccessStatus::kInvalidArgument,
                        /*expects_safe_name=*/false
                        // The access is already granted to the target, so the
                        // sensitive entry access check should not be performed.
  );
}

TEST_P(FileSystemAccessFileHandleImplMovePermissionsTest, Move_SensitiveName) {
  auto [source, target] = CreateSourceAndMaybeTarget();

  ExpectFileMoveFailure(
      source, target, /*target_grant=*/allow_grant_,
      FileSystemAccessStatus::kInvalidArgument,
      /*expects_safe_name=*/true,
      // Let the test fail because the sensitive entry access check is aborted.
      FileSystemAccessPermissionContext::SensitiveEntryResult::kAbort);
}

TEST_P(FileSystemAccessFileHandleImplMovePermissionsTest,
       Rename_SensitiveSource) {
  auto [source, target] = CreateSourceAndMaybeTarget();
  ExpectFileRenameFailure(
      source, target, /*target_grant=*/allow_grant_,
      FileSystemAccessStatus::kSecurityError, /*expects_safe_name=*/true,
      /*expected_sensitive_entry_result=*/std::nullopt,
      /*parent_grant=*/nullptr,
      FileSystemAccessPermissionContext::SensitiveEntryResult::kAbort);
}

TEST_P(FileSystemAccessFileHandleImplMovePermissionsTest,
       Move_SensitiveSource) {
  auto [source, target] = CreateSourceAndMaybeTarget();
  ExpectFileMoveFailure(
      source, target, /*target_grant=*/allow_grant_,
      FileSystemAccessStatus::kSecurityError, /*expects_safe_name=*/true,
      /*expected_sensitive_entry_result=*/std::nullopt,
      FileSystemAccessPermissionContext::SensitiveEntryResult::kAbort);
}

TEST_P(FileSystemAccessFileHandleImplMovePermissionsTest,
       Move_SourceWriteBlocklistCheckDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kFileSystemAccessRemoveAndMoveSourceBlocklistCheck);
  auto [source, target] = CreateSourceAndMaybeTarget();
  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          _, content::PathInfo(source), _,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticWrite,
          _, _))
      .Times(0);
  ExpectFileMoveSuccess(source, target,
                        /*expect_source_blocklist_check=*/false);
}

// Base class for file handle tests that require mock permission grants.
class FileSystemAccessFileHandleImplMockGrantTestBase
    : public FileSystemAccessFileHandleImplTestBase {
 public:
  void SetUp() override {
    FileSystemAccessFileHandleImplTestBase::SetUp();
    mock_read_grant_ = base::MakeRefCounted<
        testing::StrictMock<MockFileSystemAccessPermissionGrant>>();
    mock_write_grant_ = base::MakeRefCounted<
        testing::StrictMock<MockFileSystemAccessPermissionGrant>>();
  }

 protected:
  // Creates a handle to a file named "test_file" in the test directory.
  std::unique_ptr<FileSystemAccessFileHandleImpl> CreateHandle() {
    auto test_path = dir_.GetPath().AppendASCII("test_file");
    EXPECT_TRUE(base::WriteFile(test_path, ""));
    auto url = manager_->CreateFileSystemURLFromPath(PathInfo(test_path));
    return std::make_unique<FileSystemAccessFileHandleImpl>(
        manager_.get(), kFrameBindingContext, url, "test_file",
        FileSystemAccessManagerImpl::SharedHandleState(mock_read_grant_,
                                                       mock_write_grant_));
  }

  // Calls GetPermissionStatus() on the given `handle` and waits for the result.
  void GetPermissionStatus(FileSystemAccessFileHandleImpl* handle,
                           blink::mojom::FileSystemAccessPermissionMode mode,
                           blink::mojom::PermissionStatus* out_status) {
    base::test::TestFuture<blink::mojom::PermissionStatus> future;
    handle->GetPermissionStatus(mode, future.GetCallback());
    *out_status = future.Get();
  }

  // Calls RequestPermission() on the given `handle` and waits for the result.
  std::pair<blink::mojom::FileSystemAccessErrorPtr,
            blink::mojom::PermissionStatus>
  RequestPermission(FileSystemAccessFileHandleImpl* handle,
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

class FileSystemAccessFileHandleImplGetPermissionStatusTest
    : public FileSystemAccessFileHandleImplMockGrantTestBase {};

TEST_F(FileSystemAccessFileHandleImplGetPermissionStatusTest, ReadHandle) {
  auto test_path = dir_.GetPath().AppendASCII("test_file");
  ASSERT_TRUE(base::WriteFile(test_path, ""));

  auto read_only_handle =
      GetHandleWithPermissions(test_path, allow_grant_, deny_grant_);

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

TEST_F(FileSystemAccessFileHandleImplGetPermissionStatusTest, WriteHandle) {
  auto test_path = dir_.GetPath().AppendASCII("test_file");
  ASSERT_TRUE(base::WriteFile(test_path, ""));

  auto write_handle =
      GetHandleWithPermissions(test_path, deny_grant_, allow_grant_);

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

TEST_F(FileSystemAccessFileHandleImplGetPermissionStatusTest, ReadWriteHandle) {
  auto test_path = dir_.GetPath().AppendASCII("test_file");
  ASSERT_TRUE(base::WriteFile(test_path, ""));

  auto read_write_handle =
      GetHandleWithPermissions(test_path, allow_grant_, allow_grant_);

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

class FileSystemAccessFileHandleImplRequestPermissionTest
    : public FileSystemAccessFileHandleImplMockGrantTestBase {};

TEST_F(FileSystemAccessFileHandleImplRequestPermissionTest,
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

TEST_F(FileSystemAccessFileHandleImplRequestPermissionTest,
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

TEST_F(FileSystemAccessFileHandleImplRequestPermissionTest,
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

TEST_F(FileSystemAccessFileHandleImplRequestPermissionTest,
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

TEST_F(FileSystemAccessFileHandleImplRequestPermissionTest,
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

TEST_F(FileSystemAccessFileHandleImplRequestPermissionTest,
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

TEST_F(FileSystemAccessFileHandleImplRequestPermissionTest,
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

class FileSystemAccessFileHandleImplRemoveWriteModeTest
    : public FileSystemAccessFileHandleImplMockGrantTestBase,
      public testing::WithParamInterface<WriteModeTestParams> {
 public:
  FileSystemAccessFileHandleImplRemoveWriteModeTest() {
    scoped_feature_list_.InitWithFeatureState(
        blink::features::kFileSystemAccessWriteMode,
        GetParam().is_feature_enabled);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Verifies that `Remove()` requests the correct permissions before removing a
// file. When `kFileSystemAccessWriteMode` is
// - disabled: it should request both read and write permissions.
// - enabled: it should only request write permission.
TEST_P(FileSystemAccessFileHandleImplRemoveWriteModeTest,
       RequestsCorrectPermissions) {
  auto handle = CreateHandle();
  if (!GetParam().is_feature_enabled) {
    SetUpGrantExpectations(*mock_read_grant_, PermissionStatus::GRANTED,
                           FileSystemAccessPermissionGrant::
                               PermissionRequestOutcome::kUserGranted);
  }
  SetUpGrantExpectations(
      *mock_write_grant_, PermissionStatus::GRANTED,
      FileSystemAccessPermissionGrant::PermissionRequestOutcome::kUserGranted);

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Remove(future.GetCallback());
  EXPECT_EQ(future.Get()->status, FileSystemAccessStatus::kOk);
  EXPECT_FALSE(base::PathExists(dir_.GetPath().AppendASCII("test_file")));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    FileSystemAccessFileHandleImplRemoveWriteModeTest,
    testing::ValuesIn(kTestParams),
    [](const testing::TestParamInfo<WriteModeTestParams>& info) {
      return info.param.test_name_suffix;
    });

// Tests for the rename() method on the file handle, parameterized to run
// with the kFileSystemAccessWriteMode feature enabled and disabled.
class FileSystemAccessFileHandleImplRenameWriteModeTest
    : public FileSystemAccessFileHandleImplMockGrantTestBase,
      public testing::WithParamInterface<WriteModeTestParams> {
 public:
  FileSystemAccessFileHandleImplRenameWriteModeTest() {
    scoped_feature_list_.InitWithFeatureState(
        blink::features::kFileSystemAccessWriteMode,
        GetParam().is_feature_enabled);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Verifies that rename() on a file handle requests the correct permission
// mode depending on whether the kFileSystemAccessWriteMode feature is enabled.
TEST_P(FileSystemAccessFileHandleImplRenameWriteModeTest,
       RequestsCorrectPermissions) {
  auto handle = CreateHandle();
  if (!GetParam().is_feature_enabled) {
    SetUpGrantExpectations(*mock_read_grant_, PermissionStatus::GRANTED,
                           FileSystemAccessPermissionGrant::
                               PermissionRequestOutcome::kUserGranted);
  }
  SetUpGrantExpectations(
      *mock_write_grant_, PermissionStatus::GRANTED,
      FileSystemAccessPermissionGrant::PermissionRequestOutcome::kUserGranted);

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Rename("new-name", future.GetCallback());
  EXPECT_EQ(future.Get()->status, FileSystemAccessStatus::kOk);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    FileSystemAccessFileHandleImplRenameWriteModeTest,
    testing::ValuesIn(kTestParams),
    [](const testing::TestParamInfo<WriteModeTestParams>& info) {
      return info.param.test_name_suffix;
    });

// Tests for the move() method on the file handle, parameterized to run
// with the kFileSystemAccessWriteMode feature enabled and disabled.
class FileSystemAccessFileHandleImplMoveWriteModeTest
    : public FileSystemAccessFileHandleImplMockGrantTestBase,
      public testing::WithParamInterface<WriteModeTestParams> {
 public:
  FileSystemAccessFileHandleImplMoveWriteModeTest() {
    scoped_feature_list_.InitWithFeatureState(
        blink::features::kFileSystemAccessWriteMode,
        GetParam().is_feature_enabled);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Verifies that move() into a readable destination directory requests the
// correct source permissions. When kFileSystemAccessWriteMode is disabled the
// source is gated on read+write, so read is prompted. When enabled the source
// is gated on write, and read access is checked to prevent moving a
// read-revoked object to a destination that has read grants.
// See crbug.com/523741272.
TEST_P(FileSystemAccessFileHandleImplMoveWriteModeTest,
       RequestsCorrectPermissions) {
  auto handle = CreateHandle();
  auto dest_handle = GetDirectoryHandleWithPermissions(
      dir_.GetPath(), allow_grant_, allow_grant_);

  if (!GetParam().is_feature_enabled) {
    SetUpGrantExpectations(*mock_read_grant_, PermissionStatus::GRANTED,
                           FileSystemAccessPermissionGrant::
                               PermissionRequestOutcome::kUserGranted);
  } else {
    EXPECT_CALL(*mock_read_grant_, GetStatus())
        .WillRepeatedly(testing::Return(PermissionStatus::GRANTED));
  }
  SetUpGrantExpectations(
      *mock_write_grant_, PermissionStatus::GRANTED,
      FileSystemAccessPermissionGrant::PermissionRequestOutcome::kUserGranted);

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> dest_token;
  manager_->CreateTransferToken(*dest_handle,
                                dest_token.InitWithNewPipeAndPassReceiver());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  handle->Move(std::move(dest_token), "new-name", future.GetCallback());
  EXPECT_EQ(future.Get()->status, FileSystemAccessStatus::kOk);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    FileSystemAccessFileHandleImplMoveWriteModeTest,
    testing::ValuesIn(kTestParams),
    [](const testing::TestParamInfo<WriteModeTestParams>& info) {
      return info.param.test_name_suffix;
    });

// Test fixture to verify that the parent write check is correctly restricted
// to the home directory when `only_in_homedir` is true.
class FileSystemAccessFileHandleImplRenameOnlyInHomedirTest
    : public FileSystemAccessFileHandleImplTestBase {
 public:
  void SetUp() override {
    FileSystemAccessFileHandleImplTestBase::SetUp();
    // Enable the feature flag and set `only_in_homedir` to true.
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        features::kFileSystemAccessRenameRequiresParentWritePermission,
        {{"OnlyInHomedir", "true"}});
    manager_->SetPermissionContextForTesting(&permission_context_);
  }

 protected:
  testing::StrictMock<MockFileSystemAccessPermissionContext>
      permission_context_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Test that renaming a file inside the home directory requires parent write
// permission.
TEST_F(FileSystemAccessFileHandleImplRenameOnlyInHomedirTest,
       InsideHomedirRequiresParentWrite) {
  auto origin = test_src_storage_key_.origin();
  // Set up a custom home directory for the test.
  base::FilePath home_dir = dir_.GetPath().AppendASCII("home");
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::CreateDirectory(home_dir));
  }
  base::ScopedPathOverride home_override(base::DIR_HOME, home_dir, true, true);
  // Source and target are inside the home directory.
  base::FilePath source = home_dir.AppendASCII("source.txt");
  base::FilePath target = home_dir.AppendASCII("target.txt");
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::WriteFile(source, "data"));
  }
  auto source_handle =
      GetHandleWithPermissions(source, allow_grant_, allow_grant_);
  auto target_basename = target.BaseName();
  EXPECT_CALL(permission_context_, IsFileTypeDangerous_(target_basename))
      .WillOnce(testing::Return(false));

  // Mock the target file permission check. Returning `ask_grant_` (which is not
  // granted) ensures the logic falls back to checking the parent directory
  // permissions.
  EXPECT_CALL(
      permission_context_,
      GetReadPermissionGrant(
          origin, content::PathInfo(target),
          FileSystemAccessPermissionContext::HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticRead))
      .WillOnce(testing::Return(ask_grant_));
  EXPECT_CALL(
      permission_context_,
      GetWritePermissionGrant(
          origin, content::PathInfo(target),
          FileSystemAccessPermissionContext::HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticRead))
      .WillOnce(testing::Return(ask_grant_));

  // Since target is in homedir, parent directory grants should be checked.
  auto parent_path = target.DirName();
  EXPECT_CALL(
      permission_context_,
      GetReadPermissionGrant(
          origin, content::PathInfo(parent_path),
          FileSystemAccessPermissionContext::HandleType::kDirectory,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticRead))
      .WillOnce(testing::Return(allow_grant_));
  EXPECT_CALL(
      permission_context_,
      GetWritePermissionGrant(
          origin, content::PathInfo(parent_path),
          FileSystemAccessPermissionContext::HandleType::kDirectory,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticRead))
      .WillOnce(testing::Return(deny_grant_));  // Denied parent write.
  // Rename should fail because parent write is denied.
  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  source_handle->Rename(target_basename.AsUTF8Unsafe(), future.GetCallback());
  EXPECT_EQ(future.Get()->status, FileSystemAccessStatus::kPermissionDenied);

  base::ScopedAllowBlockingForTesting allow_blocking;
  EXPECT_TRUE(base::PathExists(source));
}

// Test that renaming a file outside the home directory does not require parent
// write permission.
TEST_F(FileSystemAccessFileHandleImplRenameOnlyInHomedirTest,
       OutsideHomedirDoesNotRequireParentWrite) {
  auto origin = test_src_storage_key_.origin();
  // Set up a custom home directory for the test.
  base::FilePath home_dir = dir_.GetPath().AppendASCII("home");
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::CreateDirectory(home_dir));
  }
  base::ScopedPathOverride home_override(base::DIR_HOME, home_dir, true, true);
  // Source and target are outside the home directory (directly under temp dir).
  // Note that the files need to have different extensions to trigger
  // SafeBrowsing.
  base::FilePath source = dir_.GetPath().AppendASCII("source.exe");
  base::FilePath target = dir_.GetPath().AppendASCII("target.txt");
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::WriteFile(source, "data"));
  }
  auto source_handle =
      GetHandleWithPermissions(source, allow_grant_, allow_grant_);
  auto target_basename = target.BaseName();
  EXPECT_CALL(permission_context_, IsFileTypeDangerous_(target_basename))
      .WillOnce(testing::Return(false));
  // Since target is outside homedir, it should fallback to checking target file
  // grants (legacy behavior).
  EXPECT_CALL(
      permission_context_,
      GetReadPermissionGrant(
          origin, content::PathInfo(target),
          FileSystemAccessPermissionContext::HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticRead))
      .WillOnce(testing::Return(allow_grant_));
  EXPECT_CALL(
      permission_context_,
      GetWritePermissionGrant(
          origin, content::PathInfo(target),
          FileSystemAccessPermissionContext::HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticRead))
      .WillOnce(testing::Return(allow_grant_));
  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          origin, content::PathInfo(target),
          FileSystemAccessPermissionContext::HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kSave,
          web_contents_->GetPrimaryMainFrame()->GetGlobalId(), testing::_))
      .WillOnce(base::test::RunOnceCallback<5>(
          FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed));
  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          origin, content::PathInfo(source),
          FileSystemAccessPermissionContext::HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticWrite,
          web_contents_->GetPrimaryMainFrame()->GetGlobalId(), testing::_))
      .WillOnce(base::test::RunOnceCallback<5>(
          FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed));
  EXPECT_CALL(permission_context_,
              PerformAfterWriteChecks_(testing::_, testing::_, testing::_))
      .WillOnce(base::test::RunOnceCallback<2>(
          FileSystemAccessPermissionContext::AfterWriteCheckResult::kAllow));
  EXPECT_CALL(permission_context_,
              NotifyEntryMoved(origin, PathInfo(source), PathInfo(target)));
  // Rename should succeed even though we didn't grant parent write permission.
  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr> future;
  source_handle->Rename(target_basename.AsUTF8Unsafe(), future.GetCallback());
  EXPECT_EQ(future.Get()->status, FileSystemAccessStatus::kOk);

  base::ScopedAllowBlockingForTesting allow_blocking;
  EXPECT_FALSE(base::PathExists(source));
  EXPECT_TRUE(base::PathExists(target));
}

class FileSystemAccessFileHandleImplAsBlobTest
    : public FileSystemAccessFileHandleImplTestBase {
 public:
  // testing::Test:
  void SetUp() override {
    SetupHelper(storage::kFileSystemTypeLocal, /*is_incognito=*/false);
  }

 protected:
  // Re-creates `handle_` with `display_name` and optional
  // `read_blocklist_exempt_path` on its `SharedHandleState`.
  void SetHandleWithExemptPath(
      const std::string& display_name,
      std::optional<base::FilePath> read_blocklist_exempt_path) {
    handle_ = std::make_unique<FileSystemAccessFileHandleImpl>(
        manager_.get(),
        FileSystemAccessManagerImpl::BindingContext(
            test_src_storage_key_, test_src_url_,
            web_contents_->GetPrimaryMainFrame()->GetGlobalId()),
        test_file_url_, display_name,
        FileSystemAccessManagerImpl::SharedHandleState(
            allow_grant_, allow_grant_, std::move(read_blocklist_exempt_path)));
  }

  void SetDisplayName(const std::string& display_name) {
    SetHandleWithExemptPath(display_name,
                            /*read_blocklist_exempt_path=*/std::nullopt);
  }

  std::pair<FileSystemAccessStatus, blink::mojom::SerializedBlobPtr> GetBlob() {
    base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                           base::File::Info, blink::mojom::SerializedBlobPtr>
        future;
    handle_->AsBlob(future.GetCallback<blink::mojom::FileSystemAccessErrorPtr,
                                       const base::File::Info&,
                                       blink::mojom::SerializedBlobPtr>());
    auto result = future.Take();
    return {std::get<0>(result)->status, std::move(std::get<2>(result))};
  }
};

MATCHER_P(IsOkBlobWithContentType, content_type, "") {
  if (arg.first != FileSystemAccessStatus::kOk || !arg.second) {
    *result_listener << "status is " << arg.first << ", blob is "
                     << (arg.second ? "present" : "null");
    return false;
  }
  return arg.second->content_type == content_type;
}

TEST_F(FileSystemAccessFileHandleImplAsBlobTest, PlatformMimeType) {
#if BUILDFLAG(IS_WIN)
  // Use an isolated registry so this also covers machines without a QuickTime
  // association. Unlike ScopedOverrideGetMimeTypeForTesting, this does not
  // affect the well-known MIME lookup.
  registry_util::RegistryOverrideManager registry_override;
  ASSERT_NO_FATAL_FAILURE(
      registry_override.OverrideRegistry(HKEY_CLASSES_ROOT));
  base::win::RegKey key;
  ASSERT_EQ(ERROR_SUCCESS,
            key.Create(HKEY_CLASSES_ROOT, L".mov", KEY_SET_VALUE));
  ASSERT_EQ(ERROR_SUCCESS, key.WriteValue(L"Content Type", L"video/quicktime"));
#endif

  const base::FilePath display_name(FILE_PATH_LITERAL("video.mov"));
  std::string well_known_type;
  ASSERT_FALSE(
      net::GetWellKnownMimeTypeFromFile(display_name, &well_known_type));

  std::string platform_type;
#if BUILDFLAG(IS_WIN)
  ASSERT_TRUE(net::GetMimeTypeFromFile(display_name, &platform_type));
  ASSERT_EQ("video/quicktime", platform_type);
#else
  if (!net::GetMimeTypeFromFile(display_name, &platform_type)) {
    GTEST_SKIP() << "The platform has no MIME mapping for .mov";
  }
#endif
  ASSERT_FALSE(platform_type.empty());

  SetDisplayName(display_name.AsUTF8Unsafe());
  EXPECT_THAT(GetBlob(), IsOkBlobWithContentType(platform_type));
}

TEST_F(FileSystemAccessFileHandleImplAsBlobTest, WellKnownMimeType) {
  const struct {
    const char* display_name;
    const char* content_type;
  } test_cases[] = {
      {"image.png", "image/png"},
      {"image.PNG", "image/png"},
      {"video.mp4", "video/mp4"},
  };
  for (const auto& test_case : test_cases) {
    SCOPED_TRACE(test_case.display_name);
    SetDisplayName(test_case.display_name);
    EXPECT_THAT(GetBlob(), IsOkBlobWithContentType(test_case.content_type));
  }
}

#if BUILDFLAG(IS_WIN)
TEST_F(FileSystemAccessFileHandleImplAsBlobTest,
       PlatformOverridesSecondaryMimeType) {
  registry_util::RegistryOverrideManager registry_override;
  ASSERT_NO_FATAL_FAILURE(
      registry_override.OverrideRegistry(HKEY_CLASSES_ROOT));
  base::win::RegKey key;
  ASSERT_EQ(ERROR_SUCCESS,
            key.Create(HKEY_CLASSES_ROOT, L".txt", KEY_SET_VALUE));
  ASSERT_EQ(ERROR_SUCCESS,
            key.WriteValue(L"Content Type", L"application/x-fsa-test"));

  // A well-known-first fallback would incorrectly preserve text/plain here.
  SetDisplayName("file.txt");
  EXPECT_THAT(GetBlob(), IsOkBlobWithContentType("application/x-fsa-test"));
}
#endif

TEST_F(FileSystemAccessFileHandleImplAsBlobTest, UnknownMimeType) {
  SetDisplayName("file.fsa-unknown-mime-type-422124053");
  EXPECT_THAT(GetBlob(), IsOkBlobWithContentType(""));
}

TEST_F(FileSystemAccessFileHandleImplAsBlobTest, NoExtension) {
  SetDisplayName("file");
  EXPECT_THAT(GetBlob(), IsOkBlobWithContentType(""));
}

TEST_F(FileSystemAccessFileHandleImplAsBlobTest, UsesDisplayName) {
  test_file_url_ = file_system_context_->CreateCrackedFileSystemURL(
      test_src_storage_key_, storage::kFileSystemTypeLocal,
      dir_.GetPath().AppendASCII("stored.mp4"));
  ASSERT_EQ(base::File::FILE_OK,
            storage::AsyncFileTestHelper::CreateFile(file_system_context_.get(),
                                                     test_file_url_));
  SetDisplayName("displayed.png");
  EXPECT_THAT(GetBlob(), IsOkBlobWithContentType("image/png"));
}

TEST_F(FileSystemAccessFileHandleImplAsBlobTest,
       DestroyHandleWhileMimeTypeLookupPending) {
  SetDisplayName("image.png");
  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         base::File::Info, blink::mojom::SerializedBlobPtr>
      future;
  {
    base::ScopedThreadPoolExecutionFence fence;
    handle_->AsBlob(future.GetCallback<blink::mojom::FileSystemAccessErrorPtr,
                                       const base::File::Info&,
                                       blink::mojom::SerializedBlobPtr>());
    // File operations and their replies use the main sequence in this fixture.
    // Wait for a second metadata request to ensure AsBlob's metadata callback
    // has run, while keeping the MIME lookup queued on the ThreadPool.
    base::test::TestFuture<base::File::Error, base::File::Info> metadata_future;
    manager_->DoFileSystemOperation(
        FROM_HERE, &storage::FileSystemOperationRunner::GetMetadata,
        metadata_future
            .GetCallback<base::File::Error, const base::File::Info&>(),
        test_file_url_,
        storage::FileSystemOperation::GetMetadataFieldSet(
            {storage::FileSystemOperation::GetMetadataField::kIsDirectory,
             storage::FileSystemOperation::GetMetadataField::kSize,
             storage::FileSystemOperation::GetMetadataField::kLastModified}));
    ASSERT_EQ(base::File::FILE_OK, metadata_future.Get<0>());
    EXPECT_FALSE(future.IsReady());
    handle_.reset();
  }
  // The worker posts its reply before completing. Queue the quit callback on
  // the same sequence after that reply, so a dropped WeakPtr reply is drained.
  base::RunLoop run_loop;
  base::ThreadPoolInstance::Get()->FlushAsyncForTesting(
      base::BindPostTaskToCurrentDefault(run_loop.QuitClosure()));
  run_loop.Run();
  EXPECT_FALSE(future.IsReady());
}

// Verifies that `AsBlob()` fails with a security error and a null blob when the
// path is blocked by the sensitive entry access check, even if read permission
// was already granted.
TEST_F(FileSystemAccessFileHandleImplAsBlobTest, SensitiveEntryAccessBlocked) {
  manager_->SetPermissionContextForTesting(&permission_context_);
  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          test_src_storage_key_.origin(),
          PathInfo(PathType::kLocal, test_file_url_.path(), "test"),
          FileSystemAccessPermissionContext::HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticRead,
          web_contents_->GetPrimaryMainFrame()->GetGlobalId(), testing::_))
      .WillOnce(base::test::RunOnceCallback<5>(
          FileSystemAccessPermissionContext::SensitiveEntryResult::kAbort));

  auto [status, blob] = GetBlob();
  EXPECT_EQ(status, FileSystemAccessStatus::kSecurityError);
  EXPECT_TRUE(blob.is_null());
}

// Verifies that `AsBlob()` succeeds when the sensitive entry access check
// allows access to the path.
TEST_F(FileSystemAccessFileHandleImplAsBlobTest, SensitiveEntryAccessAllowed) {
  manager_->SetPermissionContextForTesting(&permission_context_);
  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          test_src_storage_key_.origin(),
          PathInfo(PathType::kLocal, test_file_url_.path(), "test"),
          FileSystemAccessPermissionContext::HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticRead,
          web_contents_->GetPrimaryMainFrame()->GetGlobalId(), testing::_))
      .WillOnce(base::test::RunOnceCallback<5>(
          FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed));

  auto [status, blob] = GetBlob();
  EXPECT_EQ(status, FileSystemAccessStatus::kOk);
  EXPECT_FALSE(blob.is_null());
}

// Verifies that `AsBlob()` on an external file system path fails with a
// security error when blocked by the sensitive entry access check.
TEST_F(FileSystemAccessFileHandleImplAsBlobTest,
       SensitiveEntryAccessBlockedExternalPath) {
  test_file_url_ = file_system_context_->CreateCrackedFileSystemURL(
      test_src_storage_key_, storage::kFileSystemTypeTest,
      base::FilePath::FromUTF8Unsafe("test"));
  ASSERT_EQ(base::File::FILE_OK,
            storage::AsyncFileTestHelper::CreateFile(file_system_context_.get(),
                                                     test_file_url_));
  SetDisplayName("test");

  manager_->SetPermissionContextForTesting(&permission_context_);
  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          test_src_storage_key_.origin(),
          PathInfo(PathType::kExternal, test_file_url_.path(), "test"),
          FileSystemAccessPermissionContext::HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticRead,
          web_contents_->GetPrimaryMainFrame()->GetGlobalId(), testing::_))
      .WillOnce(base::test::RunOnceCallback<5>(
          FileSystemAccessPermissionContext::SensitiveEntryResult::kAbort));

  auto [status, blob] = GetBlob();
  EXPECT_EQ(status, FileSystemAccessStatus::kSecurityError);
  EXPECT_TRUE(blob.is_null());
}

// Verifies that `AsBlob()` skips the sensitive entry access check when the
// feature is disabled.
TEST_F(FileSystemAccessFileHandleImplAsBlobTest,
       SensitiveEntryAccessFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kFileSystemAccessAsBlobBlocklistCheck);

  manager_->SetPermissionContextForTesting(&permission_context_);
  EXPECT_CALL(permission_context_, ConfirmSensitiveEntryAccess_).Times(0);

  auto [status, blob] = GetBlob();
  EXPECT_EQ(status, FileSystemAccessStatus::kOk);
  EXPECT_FALSE(blob.is_null());
}

// Verifies that if the permission context drops the
// `ConfirmSensitiveEntryAccess()` callback without running it (e.g. when the
// permission context KeyedService is destroyed during profile shutdown before
// `FileSystemAccessManagerImpl`), `AsBlob()` still invokes its callback with a
// security error rather than dropping the Mojo response callback while the
// handle binding is still open.
TEST_F(FileSystemAccessFileHandleImplAsBlobTest,
       SensitiveEntryAccessCallbackDropped) {
  manager_->SetPermissionContextForTesting(&permission_context_);
  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          test_src_storage_key_.origin(),
          PathInfo(PathType::kLocal, test_file_url_.path(), "test"),
          FileSystemAccessPermissionContext::HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticRead,
          web_contents_->GetPrimaryMainFrame()->GetGlobalId(), testing::_))
      .WillOnce(
          [](const url::Origin&, const PathInfo&,
             FileSystemAccessPermissionContext::HandleType,
             FileSystemAccessPermissionContext::AccessTrigger,
             GlobalRenderFrameHostId,
             base::OnceCallback<void(
                 FileSystemAccessPermissionContext::SensitiveEntryResult)>&
                 callback) {
            // Simulate the permission context dropping the pending callback on
            // shutdown without running it.
            callback.Reset();
          });

  auto [status, blob] = GetBlob();
  EXPECT_EQ(status, FileSystemAccessStatus::kSecurityError);
  EXPECT_TRUE(blob.is_null());
}

// Verifies that `AsBlob()` on a local file system handle with a non-absolute
// path (e.g. a synthetic relative path passed via `LaunchQueue`) fails with a
// security error without invoking `ConfirmSensitiveEntryAccess()`.
TEST_F(FileSystemAccessFileHandleImplAsBlobTest,
       SensitiveEntryAccessRelativeLocalPathBlocked) {
  test_file_url_ = file_system_context_->CreateCrackedFileSystemURL(
      test_src_storage_key_, storage::kFileSystemTypeLocal,
      base::FilePath::FromUTF8Unsafe("relative_test_path"));
  SetDisplayName("relative_test_path");

  manager_->SetPermissionContextForTesting(&permission_context_);
  EXPECT_CALL(permission_context_, ConfirmSensitiveEntryAccess_).Times(0);

  auto [status, blob] = GetBlob();
  EXPECT_EQ(status, FileSystemAccessStatus::kSecurityError);
  EXPECT_TRUE(blob.is_null());
}

// Verifies that `AsBlob()` skips the sensitive entry access check when
// `read_blocklist_exempt_path` matches the handle's exact local path.
TEST_F(FileSystemAccessFileHandleImplAsBlobTest,
       SensitiveEntryAccessExemptPathSkipped) {
  SetHandleWithExemptPath("test", test_file_url_.path());

  manager_->SetPermissionContextForTesting(&permission_context_);
  EXPECT_CALL(permission_context_, ConfirmSensitiveEntryAccess_).Times(0);

  auto [status, blob] = GetBlob();
  EXPECT_EQ(status, FileSystemAccessStatus::kOk);
  EXPECT_FALSE(blob.is_null());
}

// Verifies that `AsBlob()` still enforces the sensitive entry access check if
// `read_blocklist_exempt_path` does not match the handle's current path (e.g.
// after the handle has been moved).
TEST_F(FileSystemAccessFileHandleImplAsBlobTest,
       SensitiveEntryAccessExemptPathMismatchEnforced) {
  SetHandleWithExemptPath("test",
                          test_file_url_.path().DirName().AppendASCII("other"));

  manager_->SetPermissionContextForTesting(&permission_context_);
  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          test_src_storage_key_.origin(),
          PathInfo(PathType::kLocal, test_file_url_.path(), "test"),
          FileSystemAccessPermissionContext::HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticRead,
          web_contents_->GetPrimaryMainFrame()->GetGlobalId(), testing::_))
      .WillOnce(base::test::RunOnceCallback<5>(
          FileSystemAccessPermissionContext::SensitiveEntryResult::kAbort));

  auto [status, blob] = GetBlob();
  EXPECT_EQ(status, FileSystemAccessStatus::kSecurityError);
  EXPECT_TRUE(blob.is_null());
}

// Verifies that `AsBlob()` still blocks a non-absolute local path even when
// `read_blocklist_exempt_path` matches it.
TEST_F(FileSystemAccessFileHandleImplAsBlobTest,
       SensitiveEntryAccessExemptRelativeLocalPathBlocked) {
  test_file_url_ = file_system_context_->CreateCrackedFileSystemURL(
      test_src_storage_key_, storage::kFileSystemTypeLocal,
      base::FilePath::FromUTF8Unsafe("relative_test_path"));
  SetHandleWithExemptPath("relative_test_path", test_file_url_.path());

  manager_->SetPermissionContextForTesting(&permission_context_);
  EXPECT_CALL(permission_context_, ConfirmSensitiveEntryAccess_).Times(0);

  auto [status, blob] = GetBlob();
  EXPECT_EQ(status, FileSystemAccessStatus::kSecurityError);
  EXPECT_TRUE(blob.is_null());
}

class FileSystemAccessSandboxedFileHandleImplAsBlobTest
    : public FileSystemAccessFileHandleImplAsBlobTest {
 public:
  // testing::Test:
  void SetUp() override {
    SetupHelper(storage::kFileSystemTypeTemporary, /*is_incognito=*/false);
  }
};

TEST_F(FileSystemAccessSandboxedFileHandleImplAsBlobTest,
       DoesNotUsePlatformMimeType) {
#if BUILDFLAG(IS_WIN)
  registry_util::RegistryOverrideManager registry_override;
  ASSERT_NO_FATAL_FAILURE(
      registry_override.OverrideRegistry(HKEY_CLASSES_ROOT));
  base::win::RegKey key;
  ASSERT_EQ(ERROR_SUCCESS,
            key.Create(HKEY_CLASSES_ROOT, L".mov", KEY_SET_VALUE));
  ASSERT_EQ(ERROR_SUCCESS, key.WriteValue(L"Content Type", L"video/quicktime"));
#endif

  // OPFS names are chosen by the site, so they must not expose platform MIME
  // associations, even when the platform recognizes the extension.
  std::string well_known_type;
  ASSERT_FALSE(net::GetWellKnownMimeTypeFromFile(
      base::FilePath(FILE_PATH_LITERAL("video.mov")), &well_known_type));
  std::string platform_type;
  if (!net::GetMimeTypeFromFile(base::FilePath(FILE_PATH_LITERAL("video.mov")),
                                &platform_type)) {
    GTEST_SKIP() << "The platform has no MIME mapping for .mov";
  }
  ASSERT_FALSE(platform_type.empty());
  SetDisplayName("video.mov");
  EXPECT_THAT(GetBlob(), IsOkBlobWithContentType(""));
}

TEST_F(FileSystemAccessSandboxedFileHandleImplAsBlobTest, WellKnownMimeType) {
#if BUILDFLAG(IS_WIN)
  registry_util::RegistryOverrideManager registry_override;
  ASSERT_NO_FATAL_FAILURE(
      registry_override.OverrideRegistry(HKEY_CLASSES_ROOT));
  base::win::RegKey key;
  ASSERT_EQ(ERROR_SUCCESS,
            key.Create(HKEY_CLASSES_ROOT, L".txt", KEY_SET_VALUE));
  ASSERT_EQ(ERROR_SUCCESS,
            key.WriteValue(L"Content Type", L"application/x-fsa-test"));
#endif

  SetDisplayName("image.png");
  EXPECT_THAT(GetBlob(), IsOkBlobWithContentType("image/png"));
  SetDisplayName("file.txt");
  EXPECT_THAT(GetBlob(), IsOkBlobWithContentType("text/plain"));
}

// Verifies that `AsBlob()` skips the sensitive entry access check for sandboxed
// file systems (OPFS).
TEST_F(FileSystemAccessSandboxedFileHandleImplAsBlobTest,
       SensitiveEntryAccessSkipped) {
  manager_->SetPermissionContextForTesting(&permission_context_);
  EXPECT_CALL(permission_context_, ConfirmSensitiveEntryAccess_).Times(0);

  auto [status, blob] = GetBlob();
  EXPECT_EQ(status, FileSystemAccessStatus::kOk);
  EXPECT_FALSE(blob.is_null());
}

}  // namespace content
