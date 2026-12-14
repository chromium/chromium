// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/file_system_access/file_system_access_manager_impl.h"

#include <string>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_view_util.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_file_util.h"
#include "base/test/test_future.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "components/services/storage/public/cpp/buckets/bucket_id.h"
#include "components/services/storage/public/cpp/buckets/bucket_locator.h"
#include "components/services/storage/public/cpp/buckets/constants.h"
#include "content/browser/blob_storage/chrome_blob_storage_context.h"
#include "content/browser/file_system_access/features.h"
#include "content/browser/file_system_access/file_system_access.pb.h"
#include "content/browser/file_system_access/file_system_access_data_transfer_token_impl.h"
#include "content/browser/file_system_access/file_system_access_directory_handle_impl.h"
#include "content/browser/file_system_access/file_system_access_file_handle_impl.h"
#include "content/browser/file_system_access/file_system_access_transfer_token_impl.h"
#include "content/browser/file_system_access/fixed_file_system_access_permission_grant.h"
#include "content/browser/file_system_access/mock_file_system_access_permission_context.h"
#include "content/browser/file_system_access/mock_file_system_access_permission_grant.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/test_web_contents_factory.h"
#include "content/test/test_render_frame_host.h"
#include "content/test/test_web_contents.h"
#include "mojo/public/c/system/data_pipe.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/data_pipe_drainer.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "mojo/public/mojom/base/file_info.mojom.h"
#include "net/base/schemeful_site.h"
#include "storage/browser/blob/blob_storage_context.h"
#include "storage/browser/file_system/external_mount_points.h"
#include "storage/browser/file_system/file_system_backend.h"
#include "storage/browser/file_system/file_system_url.h"
#include "storage/browser/file_system/local_file_util.h"
#include "storage/browser/quota/quota_manager_proxy.h"
#include "storage/browser/test/async_file_test_helper.h"
#include "storage/browser/test/mock_quota_manager.h"
#include "storage/browser/test/mock_quota_manager_proxy.h"
#include "storage/browser/test/mock_special_storage_policy.h"
#include "storage/browser/test/quota_manager_proxy_sync.h"
#include "storage/browser/test/test_file_system_context.h"
#include "storage/common/file_system/file_system_types.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/blob/blob.mojom.h"
#include "third_party/blink/public/mojom/blob/serialized_blob.mojom.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_data_transfer_token.mojom.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_directory_handle.mojom.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_error.mojom.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_manager.mojom.h"
#include "third_party/blink/public/mojom/storage_key/ancestor_chain_bit.mojom-shared.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_ANDROID)
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#endif

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#include <fcntl.h>
#include <sys/prctl.h>
#include <sys/stat.h>

#include "base/files/scoped_file.h"
#include "base/posix/eintr_wrapper.h"
#include "base/threading/thread.h"
#include "sandbox/linux/services/syscall_wrappers.h"      // nogncheck
#include "sandbox/linux/system_headers/linux_landlock.h"  // nogncheck
#endif

namespace content {

namespace {

// A helper class that can be passed to mojo::DataPipeDrainer to read the
// information coming through a data pipe as a string and call a callback
// on completion.
class StringDataPipeReader : public mojo::DataPipeDrainer::Client {
 public:
  StringDataPipeReader(std::string* data_out, base::OnceClosure done_callback)
      : data_out_(data_out), done_callback_(std::move(done_callback)) {}

  void OnDataAvailable(base::span<const uint8_t> data) override {
    data_out_->append(base::as_string_view(data));
  }

  void OnDataComplete() override { std::move(done_callback_).Run(); }

 private:
  raw_ptr<std::string> data_out_ = nullptr;
  base::OnceClosure done_callback_;
};

// Reads the incoming data in `pipe` as an `std::string`. Blocks until all the
// data has been read.
std::string ReadDataPipe(mojo::ScopedDataPipeConsumerHandle pipe) {
  base::RunLoop loop;
  std::string data;
  StringDataPipeReader reader(&data, loop.QuitClosure());
  mojo::DataPipeDrainer drainer(&reader, std::move(pipe));
  loop.Run();
  return data;
}

// Returns the contents of the file referred to by `file_remote` as a
// `std::string`.
std::string ReadStringFromFileRemote(
    mojo::Remote<blink::mojom::FileSystemAccessFileHandle> file_remote) {
  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         base::File::Info, blink::mojom::SerializedBlobPtr>
      future;
  file_remote->AsBlob(future.GetCallback<blink::mojom::FileSystemAccessErrorPtr,
                                         const base::File::Info&,
                                         blink::mojom::SerializedBlobPtr>());
  EXPECT_EQ(future.Get<0>()->status, blink::mojom::FileSystemAccessStatus::kOk);
  blink::mojom::SerializedBlobPtr received_blob = std::get<2>(future.Take());
  EXPECT_FALSE(received_blob.is_null());

  mojo::Remote<blink::mojom::Blob> blob;
  blob.Bind(std::move(received_blob->blob));

  if (!blob) {
    return "";
  }

  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  mojo::ScopedDataPipeProducerHandle producer_handle;

  CHECK_EQ(mojo::CreateDataPipe(nullptr, producer_handle, consumer_handle),
           MOJO_RESULT_OK);

  blob->ReadAll(std::move(producer_handle), mojo::NullRemote());

  return ReadDataPipe(std::move(consumer_handle));
}

constexpr char kTestMountPoint[] = "testfs";

// A ContentBrowserClient that denies every cross-origin file picker request
// and records whether it was consulted, used by tests that exercise the
// browser-side deny path.
class DenyingFilePickerContentBrowserClient : public ContentBrowserClient {
 public:
  bool IsCrossOriginSubframeAllowedToShowFilePicker(
      RenderFrameHost* render_frame_host,
      const url::Origin& requesting_origin) override {
    was_checked_ = true;
    return false;
  }

  bool was_checked() const { return was_checked_; }

 private:
  bool was_checked_ = false;
};

#if BUILDFLAG(IS_ANDROID)
// A WebContentsDelegate that simulates WebView by overriding
// `UseFileChooserForFileSystemAccess()` and handling `RunFileChooser()`.
class TestWebViewWebContentsDelegate : public WebContentsDelegate {
 public:
  bool UseFileChooserForFileSystemAccess() const override { return true; }

  void RunFileChooser(RenderFrameHost* render_frame_host,
                      scoped_refptr<FileSelectListener> listener,
                      const blink::mojom::FileChooserParams& params) override {
    run_file_chooser_called_ = true;
    listener->FileSelected(std::move(files_), base::FilePath(), params.mode);
  }

  void SetFileToSelect(base::FilePath file) {
    files_.push_back(blink::mojom::FileChooserFileInfo::NewNativeFile(
        blink::mojom::NativeFileInfo::New(file, std::u16string(),
                                          std::vector<std::u16string>())));
  }

  bool run_file_chooser_called() const { return run_file_chooser_called_; }

 private:
  bool run_file_chooser_called_ = false;
  std::vector<blink::mojom::FileChooserFileInfoPtr> files_;
};
#endif

}  // namespace

using base::test::RunOnceCallback;
using base::test::RunOnceCallbackRepeatedly;
using blink::mojom::PermissionStatus;
using HandleType = content::FileSystemAccessPermissionContext::HandleType;

class FileSystemAccessManagerImplTest : public testing::Test {
 public:
  FileSystemAccessManagerImplTest()
      : special_storage_policy_(
            base::MakeRefCounted<storage::MockSpecialStoragePolicy>()),
        task_environment_(base::test::TaskEnvironment::MainThreadType::IO) {}

  void SetUp() override {
    ASSERT_TRUE(dir_.CreateUniqueTempDir());
    ASSERT_TRUE(dir_.GetPath().IsAbsolute());

    quota_manager_ = base::MakeRefCounted<storage::MockQuotaManager>(
        /*is_incognito=*/false, dir_.GetPath(),
        base::SingleThreadTaskRunner::GetCurrentDefault(),
        special_storage_policy_);
    quota_manager_proxy_ = base::MakeRefCounted<storage::MockQuotaManagerProxy>(
        quota_manager_.get(),
        base::SingleThreadTaskRunner::GetCurrentDefault().get());

    file_system_context_ = storage::CreateFileSystemContextForTesting(
        quota_manager_proxy_.get(), dir_.GetPath());

    // Register an external mount point to test support for virtual paths.
    // This maps the virtual path a native local path to make sure an external
    // path round trips as an external path, even if the path resolves to a
    // local path.
    ASSERT_TRUE(
        storage::ExternalMountPoints::GetSystemInstance()->RegisterFileSystem(
            kTestMountPoint, storage::kFileSystemTypeLocal,
            storage::FileSystemMountOption(), dir_.GetPath()));

    chrome_blob_context_ = base::MakeRefCounted<ChromeBlobStorageContext>();
    chrome_blob_context_->InitializeOnIOThread(base::FilePath(),
                                               base::FilePath(), nullptr);

    manager_ = base::MakeRefCounted<FileSystemAccessManagerImpl>(
        file_system_context_, chrome_blob_context_, &permission_context_,
        /*off_the_record=*/false);

    // `DeserializeHandle()` re-checks the sensitive-entry blocklist without a
    // frame. Allow that by default so tests that are not about the blocklist
    // stay focused; `DeserializeHandle_*` blocklist tests set stricter
    // expectations, which take precedence.
    EXPECT_CALL(
        permission_context_,
        ConfirmSensitiveEntryAccess_(
            testing::_, testing::_, testing::_,
            FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticRead,
            GlobalRenderFrameHostId(), testing::_))
        .Times(testing::AnyNumber())
        .WillRepeatedly(RunOnceCallbackRepeatedly<5>(
            FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed));

    web_contents_ = web_contents_factory_.CreateWebContents(&browser_context_);
    static_cast<TestWebContents*>(web_contents_)->NavigateAndCommit(kTestURL);

    frame_id_ = web_contents_->GetPrimaryMainFrame()->GetGlobalId();
    binding_context_ = {kTestStorageKey, kTestURL, frame_id_};

    manager_->BindReceiver(binding_context_,
                           manager_remote_.BindNewPipeAndPassReceiver());

    EXPECT_CALL(permission_context_, IsFileTypeDangerous_)
        .WillRepeatedly(testing::Return(false));
    EXPECT_CALL(permission_context_, CanShowFilePicker(testing::_))
        .WillRepeatedly(testing::Return(base::ok()));
  }

  void TearDown() override {
    storage::ExternalMountPoints::GetSystemInstance()->RevokeFileSystem(
        kTestMountPoint);
    // TODO(mek): Figure out what code is leaking open files, and uncomment this
    // to prevent further regressions.
    // ASSERT_TRUE(dir_.Delete());
  }

  template <typename HandleType>
  PermissionStatus GetPermissionStatusSync(
      blink::mojom::FileSystemAccessPermissionMode mode,
      HandleType* handle) {
    base::test::TestFuture<PermissionStatus> future;
    handle->GetPermissionStatus(mode, future.GetCallback());
    return future.Get();
  }

  mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle>
  GetHandleForDirectory(const PathInfo& path_info) {
    auto grant = base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
        FixedFileSystemAccessPermissionGrant::PermissionStatus::GRANTED,
        path_info);

    EXPECT_CALL(permission_context_,
                GetReadPermissionGrant(
                    kTestStorageKey.origin(), path_info, HandleType::kDirectory,
                    FileSystemAccessPermissionContext::AccessTrigger::kOpen))
        .WillOnce(testing::Return(grant));
    EXPECT_CALL(permission_context_,
                GetWritePermissionGrant(
                    kTestStorageKey.origin(), path_info, HandleType::kDirectory,
                    FileSystemAccessPermissionContext::AccessTrigger::kOpen))
        .WillOnce(testing::Return(grant));

    blink::mojom::FileSystemAccessEntryPtr entry =
        manager_->CreateDirectoryEntryFromPath(
            binding_context_, path_info,
            FileSystemAccessPermissionContext::AccessTrigger::kOpen);
    return mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle>(
        std::move(entry->entry_handle->get_directory()));
  }

  testing::Expectation ExpectConfirmSensitiveEntryAccess(
      const PathInfo& path_info,
      FileSystemAccessPermissionContext::SensitiveEntryResult result,
      FileSystemAccessPermissionContext::AccessTrigger access_trigger =
          FileSystemAccessPermissionContext::AccessTrigger::kOpen,
      testing::ExpectationSet after_expectations = {},
      FileSystemAccessPermissionContext::HandleType handle_type =
          FileSystemAccessPermissionContext::HandleType::kFile) {
    return EXPECT_CALL(permission_context_,
                       ConfirmSensitiveEntryAccess_(
                           kTestStorageKey.origin(), path_info, handle_type,
                           access_trigger,
                           web_contents_->GetPrimaryMainFrame()->GetGlobalId(),
                           testing::_))
        .After(after_expectations)
        .WillOnce(RunOnceCallback<5>(result));
  }

  void ExpectGetReadPermissionGrant(
      const PathInfo& path_info,
      FileSystemAccessPermissionContext::AccessTrigger access_trigger =
          FileSystemAccessPermissionContext::AccessTrigger::kOpen,
      FileSystemAccessPermissionContext::HandleType handle_type =
          FileSystemAccessPermissionContext::HandleType::kFile) {
    EXPECT_CALL(permission_context_,
                GetReadPermissionGrant(kTestStorageKey.origin(), path_info,
                                       handle_type, access_trigger))
        .WillOnce(testing::Return(allow_grant_));
  }

  void ExpectGetWritePermissionGrant(
      const PathInfo& path_info,
      FileSystemAccessPermissionContext::AccessTrigger access_trigger =
          FileSystemAccessPermissionContext::AccessTrigger::kOpen,
      FileSystemAccessPermissionContext::HandleType handle_type =
          FileSystemAccessPermissionContext::HandleType::kFile,
      scoped_refptr<FixedFileSystemAccessPermissionGrant> grant = nullptr) {
    EXPECT_CALL(permission_context_,
                GetWritePermissionGrant(kTestStorageKey.origin(), path_info,
                                        handle_type, access_trigger))
        .WillOnce(testing::Return(grant ? grant : allow_grant_));
  }

  void ExpectShowFilePicker(
      bool read_permission = true,
      bool write_permission = false,
      std::optional<PathInfo> last_picked_directory_to_set = std::nullopt) {
    if (read_permission) {
      EXPECT_CALL(permission_context_,
                  CanObtainReadPermission(kTestStorageKey.origin()))
          .WillOnce(testing::Return(true));
    }
    if (write_permission) {
      EXPECT_CALL(permission_context_,
                  CanObtainWritePermission(kTestStorageKey.origin()))
          .WillOnce(testing::Return(true));
    }
    EXPECT_CALL(permission_context_,
                GetWellKnownDirectoryPath(
                    blink::mojom::WellKnownDirectory::kDirDocuments,
                    kTestStorageKey.origin()))
        .WillOnce(testing::Return(base::FilePath()));
    EXPECT_CALL(permission_context_,
                GetLastPickedDirectory(kTestStorageKey.origin(), std::string()))
        .WillOnce(testing::Return(PathInfo()));
    EXPECT_CALL(permission_context_, GetPickerTitle(testing::_))
        .WillOnce(testing::Return(std::u16string()));
    if (last_picked_directory_to_set) {
      EXPECT_CALL(
          permission_context_,
          SetLastPickedDirectory(kTestStorageKey.origin(), std::string(),
                                 *last_picked_directory_to_set));
    }
  }

  void ExpectCheckPathsAgainstEnterprisePolicy(bool allowed = true) {
    EXPECT_CALL(permission_context_, CheckPathsAgainstEnterprisePolicy(
                                         testing::_, testing::_, testing::_))
        .WillOnce(
            [allowed](std::vector<PathInfo> entries,
                      content::GlobalRenderFrameHostId frame_id,
                      MockFileSystemAccessPermissionContext::
                          EntriesAllowedByEnterprisePolicyCallback callback) {
              std::move(callback).Run(allowed ? std::move(entries)
                                              : std::vector<PathInfo>());
            });
  }

  FileSystemAccessTransferTokenImpl* SerializeAndDeserializeToken(
      mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken>
          token_remote) {
    base::test::TestFuture<std::vector<uint8_t>> serialize_future;
    manager_->SerializeHandle(
        kTestStorageKey, std::move(token_remote),
        serialize_future.GetCallback<const std::vector<uint8_t>&>());
    std::vector<uint8_t> serialized = serialize_future.Take();
    EXPECT_FALSE(serialized.empty());

    manager_->DeserializeHandle(kTestStorageKey, serialized,
                                token_remote.InitWithNewPipeAndPassReceiver());
    base::test::TestFuture<FileSystemAccessTransferTokenImpl*> resolve_future;
    manager_->ResolveTransferToken(std::move(token_remote),
                                   resolve_future.GetCallback());
    return resolve_future.Get();
  }

  std::string SerializePathForTesting(const base::FilePath& path) {
    auto path_bytes = base::as_byte_span(path.value());
    return std::string(path_bytes.begin(), path_bytes.end());
  }

  void ExpectDeserializeSensitiveEntryCheck(
      const PathInfo& path_info,
      HandleType handle_type,
      FileSystemAccessPermissionContext::SensitiveEntryResult result) {
    EXPECT_CALL(
        permission_context_,
        ConfirmSensitiveEntryAccess_(
            kTestStorageKey.origin(), path_info, handle_type,
            FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticRead,
            GlobalRenderFrameHostId(), testing::_))
        .WillOnce(RunOnceCallback<5>(result));
  }

  FileSystemAccessHandleData MakeHandleData(
      FileSystemAccessHandleData::HandleType handle_type,
      const base::FilePath& root_path,
      const base::FilePath& relative_path = base::FilePath(),
      PathType path_type = PathType::kLocal) {
    FileSystemAccessHandleData data;
    data.set_handle_type(handle_type);
    LocalFileData* file_data = path_type == PathType::kLocal
                                   ? data.mutable_local()
                                   : data.mutable_external();
    file_data->set_root_path(SerializePathForTesting(root_path));
    file_data->set_relative_path(SerializePathForTesting(relative_path));
    file_data->set_origin(kTestStorageKey.origin().Serialize());
    return data;
  }

  FileSystemAccessTransferTokenImpl* DeserializeAndResolveToken(
      const FileSystemAccessHandleData& data) {
    std::string serialized_string;
    EXPECT_TRUE(data.SerializeToString(&serialized_string));
    std::vector<uint8_t> serialized(serialized_string.begin(),
                                    serialized_string.end());
    EXPECT_FALSE(serialized.empty());

    mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken>
        token_remote;
    manager_->DeserializeHandle(kTestStorageKey, serialized,
                                token_remote.InitWithNewPipeAndPassReceiver());
    base::test::TestFuture<FileSystemAccessTransferTokenImpl*> resolve_future;
    manager_->ResolveTransferToken(std::move(token_remote),
                                   resolve_future.GetCallback());
    return resolve_future.Get();
  }

  void GetEntryFromDataTransferTokenFileTest(
      const PathInfo& file_path_info,
      const std::string& expected_file_contents) {
    // Create a token representing a dropped file at `file_path`.
    mojo::PendingRemote<blink::mojom::FileSystemAccessDataTransferToken>
        token_remote;
    manager_->CreateFileSystemAccessDataTransferToken(
        file_path_info, binding_context_.process_id(),
        token_remote.InitWithNewPipeAndPassReceiver());

    // Expect permission requests when the token is sent to be redeemed.
    EXPECT_CALL(
        permission_context_,
        GetReadPermissionGrant(
            kTestStorageKey.origin(), file_path_info, HandleType::kFile,
            FileSystemAccessPermissionContext::AccessTrigger::kDragAndDrop))
        .WillOnce(testing::Return(allow_grant_));

    EXPECT_CALL(
        permission_context_,
        GetWritePermissionGrant(
            kTestStorageKey.origin(), file_path_info, HandleType::kFile,
            FileSystemAccessPermissionContext::AccessTrigger::kDragAndDrop))
        .WillOnce(testing::Return(allow_grant_));

    // Attempt to resolve `token_remote` and store the resulting
    // FileSystemAccessFileHandle in `file_remote`.
    base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                           blink::mojom::FileSystemAccessEntryPtr>
        future;
    manager_remote_->GetEntryFromDataTransferToken(std::move(token_remote),
                                                   future.GetCallback());
    DCHECK_EQ(future.Get<0>()->status,
              blink::mojom::FileSystemAccessStatus::kOk);
    auto file_system_access_entry = std::get<1>(future.Take());

    ASSERT_FALSE(file_system_access_entry.is_null());
    ASSERT_TRUE(file_system_access_entry->entry_handle->is_file());
    mojo::Remote<blink::mojom::FileSystemAccessFileHandle> file_handle(
        std::move(file_system_access_entry->entry_handle->get_file()));

    // Check to see if the resulting FileSystemAccessFileHandle can read the
    // contents of the file at `file_path`. Single-file drag-and-drop handles
    // are exempt from the read-time sensitive entry access check.
    EXPECT_EQ(ReadStringFromFileRemote(std::move(file_handle)),
              expected_file_contents);
  }

  void GetEntryFromDataTransferTokenDirectoryTest(
      const PathInfo& dir_path_info,
      const std::string& expected_child_dir_name) {
    mojo::PendingRemote<blink::mojom::FileSystemAccessDataTransferToken>
        token_remote;
    manager_->CreateFileSystemAccessDataTransferToken(
        dir_path_info, binding_context_.process_id(),
        token_remote.InitWithNewPipeAndPassReceiver());

    EXPECT_CALL(
        permission_context_,
        ConfirmSensitiveEntryAccess_(
            kTestStorageKey.origin(), dir_path_info,
            FileSystemAccessPermissionContext::HandleType::kDirectory,
            FileSystemAccessPermissionContext::AccessTrigger::kDragAndDrop,
            frame_id_, testing::_))
        .WillOnce(RunOnceCallback<5>(
            FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed));

    // Expect permission requests when the token is sent to be redeemed.
    EXPECT_CALL(
        permission_context_,
        GetReadPermissionGrant(
            kTestStorageKey.origin(), dir_path_info, HandleType::kDirectory,
            FileSystemAccessPermissionContext::AccessTrigger::kDragAndDrop))
        .WillOnce(testing::Return(allow_grant_));

    EXPECT_CALL(
        permission_context_,
        GetWritePermissionGrant(
            kTestStorageKey.origin(), dir_path_info, HandleType::kDirectory,
            FileSystemAccessPermissionContext::AccessTrigger::kDragAndDrop))
        .WillOnce(testing::Return(allow_grant_));

    // Attempt to resolve `token_remote` and store the resulting
    // FileSystemAccessDirectoryHandle in `dir_remote`.
    base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                           blink::mojom::FileSystemAccessEntryPtr>
        get_entry_future;
    manager_remote_->GetEntryFromDataTransferToken(
        std::move(token_remote), get_entry_future.GetCallback());
    DCHECK_EQ(get_entry_future.Get<0>()->status,
              blink::mojom::FileSystemAccessStatus::kOk);
    auto file_system_access_entry = std::get<1>(get_entry_future.Take());

    ASSERT_FALSE(file_system_access_entry.is_null());
    ASSERT_TRUE(file_system_access_entry->entry_handle->is_directory());
    mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle> dir_remote(
        std::move(file_system_access_entry->entry_handle->get_directory()));

    // Use `dir_remote` to verify that dir_path contains a child called
    // expected_child_dir_name.
    base::test::TestFuture<
        blink::mojom::FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>>
        get_directory_future;
    dir_remote->GetDirectory(expected_child_dir_name, /*create=*/false,
                             get_directory_future.GetCallback());
    ASSERT_EQ(get_directory_future.Get<0>()->status,
              blink::mojom::FileSystemAccessStatus::kOk);
  }

  storage::QuotaErrorOr<storage::BucketLocator> CreateBucketForTesting() {
    base::test::TestFuture<storage::QuotaErrorOr<storage::BucketInfo>>
        bucket_future;
    quota_manager_proxy_->CreateBucketForTesting(
        kTestStorageKey, "custom_bucket",
        bucket_future.GetCallback());
    return bucket_future.Take().transform(
        &storage::BucketInfo::ToBucketLocator);
  }

  storage::QuotaErrorOr<storage::BucketLocator>
  CreateSandboxFileSystemAndGetDefaultBucket() {
    base::test::TestFuture<
        blink::mojom::FileSystemAccessErrorPtr,
        mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>>
        future;
    manager_remote_->GetSandboxedFileSystem(future.GetCallback());
    blink::mojom::FileSystemAccessErrorPtr get_fs_result;
    mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>
        directory_remote;
    std::tie(get_fs_result, directory_remote) = future.Take();
    EXPECT_EQ(get_fs_result->status, blink::mojom::FileSystemAccessStatus::kOk);
    mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle> root(
        std::move(directory_remote));
    EXPECT_TRUE(root);

    storage::QuotaManagerProxySync quota_manager_proxy_sync(
        quota_manager_proxy_.get());

    // Check default bucket exists.
    return quota_manager_proxy_sync
        .GetBucket(kTestStorageKey, storage::kDefaultBucketName)
        .transform([&](storage::BucketInfo result) {
          EXPECT_EQ(result.name, storage::kDefaultBucketName);
          EXPECT_EQ(result.storage_key, kTestStorageKey);
          EXPECT_GT(result.id.value(), 0);
          return result.ToBucketLocator();
        });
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

  void ExpectChooseEntriesDeniedWithoutConsumingActivation(
      const blink::StorageKey& storage_key,
      const GURL& url,
      bool expect_browser_client_checked) {
    auto* rfh =
        static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame());
    rfh->SimulateUserActivation();

    DenyingFilePickerContentBrowserClient browser_client;
    ScopedContentBrowserClientSetting browser_client_setting(&browser_client);

    mojo::Remote<blink::mojom::FileSystemAccessManager> manager_remote;
    FileSystemAccessManagerImpl::BindingContext binding_context = {
        storage_key, url, rfh->GetGlobalId()};
    manager_->BindReceiver(binding_context,
                           manager_remote.BindNewPipeAndPassReceiver());

    EXPECT_CALL(permission_context_,
                CanObtainReadPermission(storage_key.origin()))
        .WillOnce(testing::Return(true));

    auto open_file_picker_options = blink::mojom::OpenFilePickerOptions::New(
        blink::mojom::AcceptsTypesInfo::New(
            std::vector<blink::mojom::ChooseFileSystemEntryAcceptsOptionPtr>(),
            /*include_accepts_all=*/true),
        /*can_select_multiple_files=*/false);
    auto picker_options = blink::mojom::FilePickerOptions::New(
        blink::mojom::TypeSpecificFilePickerOptionsUnion::
            NewOpenFilePickerOptions(std::move(open_file_picker_options)),
        /*starting_directory_id=*/std::string(),
        blink::mojom::FilePickerStartInOptionsUnionPtr());

    base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                           std::vector<blink::mojom::FileSystemAccessEntryPtr>>
        future;
    manager_remote->ChooseEntries(std::move(picker_options),
                                  future.GetCallback());
    ASSERT_TRUE(future.Wait());

    EXPECT_EQ(blink::mojom::FileSystemAccessStatus::kPermissionDenied,
              future.Get<0>()->status);
    EXPECT_EQ(expect_browser_client_checked, browser_client.was_checked());
    EXPECT_TRUE(rfh->HasTransientUserActivation());
  }

 protected:
  const GURL kTestURL = GURL("https://example.com/test");
  const blink::StorageKey kTestStorageKey =
      blink::StorageKey::CreateFromStringForTesting(kTestURL.spec());
  GlobalRenderFrameHostId frame_id_;
  // An initial value is required but this is overwritten by `SetUp`.
  FileSystemAccessManagerImpl::BindingContext binding_context_ = {
      kTestStorageKey, kTestURL, GlobalRenderFrameHostId()};

  scoped_refptr<storage::MockSpecialStoragePolicy> special_storage_policy_;

  base::ScopedTempDir dir_;
  BrowserTaskEnvironment task_environment_;

  TestBrowserContext browser_context_;
  TestWebContentsFactory web_contents_factory_;

  scoped_refptr<storage::FileSystemContext> file_system_context_;
  scoped_refptr<ChromeBlobStorageContext> chrome_blob_context_;
  scoped_refptr<storage::MockQuotaManager> quota_manager_;
  scoped_refptr<storage::MockQuotaManagerProxy> quota_manager_proxy_;

  raw_ptr<WebContents> web_contents_ = nullptr;

  testing::StrictMock<MockFileSystemAccessPermissionContext>
      permission_context_;
  scoped_refptr<FileSystemAccessManagerImpl> manager_;
  mojo::Remote<blink::mojom::FileSystemAccessManager> manager_remote_;

  scoped_refptr<FixedFileSystemAccessPermissionGrant> ask_grant_ =
      base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
          FixedFileSystemAccessPermissionGrant::PermissionStatus::ASK,
          PathInfo());
  scoped_refptr<FixedFileSystemAccessPermissionGrant> ask_grant2_ =
      base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
          FixedFileSystemAccessPermissionGrant::PermissionStatus::ASK,
          PathInfo());
  scoped_refptr<FixedFileSystemAccessPermissionGrant> allow_grant_ =
      base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
          FixedFileSystemAccessPermissionGrant::PermissionStatus::GRANTED,
          PathInfo());
  scoped_refptr<FixedFileSystemAccessPermissionGrant> deny_grant_ =
      base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
          FixedFileSystemAccessPermissionGrant::PermissionStatus::DENIED,
          PathInfo());
};

TEST_F(FileSystemAccessManagerImplTest, GetSandboxedFileSystem_CreateBucket) {
  // Check default bucket exists.
  EXPECT_THAT(CreateSandboxFileSystemAndGetDefaultBucket(),
              base::test::ValueIs(
                  ::testing::Field(&storage::BucketLocator::is_default, true)));
}

TEST_F(FileSystemAccessManagerImplTest, GetSandboxedFileSystem_CustomBucket) {
  mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>
      directory_remote;
  FileSystemAccessManagerImpl::BindingContext binding_context = {
      kTestStorageKey, kTestURL,
      web_contents_->GetPrimaryMainFrame()->GetGlobalId()};
  base::test::TestFuture<storage::QuotaErrorOr<storage::BucketInfo>>
      bucket_future;
  quota_manager_proxy_->CreateBucketForTesting(
      kTestStorageKey, "custom_bucket",
      bucket_future.GetCallback());
  ASSERT_OK_AND_ASSIGN(auto bucket, bucket_future.Take());

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>>
      handle_future;
  manager_->GetSandboxedFileSystem(binding_context, bucket.ToBucketLocator(),
                                   /*directory_path_components=*/{},
                                   handle_future.GetCallback());
  EXPECT_EQ(handle_future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kOk);

  mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle> root(
      std::move(std::get<1>(handle_future.Take())));
  // Note: we can test that the open succeeded, but because the FileSystemURL
  // is not exposed to the callback we rely on WPTs to ensure the bucket
  // locator was actually used.
  // TODO(crbug.com/40224463): Ensure the bucket override is actually used.
  ASSERT_TRUE(root);

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>>
      nested_handle_future;

  // Create a directory that we will then retrieve directly from the
  // `GetSandboxedFileSystem` method.
  root->GetDirectory("test_directory", true,
                     nested_handle_future.GetCallback());

  EXPECT_EQ(nested_handle_future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kOk);

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>>
      nested_directory_handle_future;
  // Retrieve the directory from the `GetSandboxedFileSystem` method.
  manager_->GetSandboxedFileSystem(
      binding_context, bucket.ToBucketLocator(), {"test_directory"},
      nested_directory_handle_future.GetCallback());

  EXPECT_EQ(nested_directory_handle_future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kOk);
}

TEST_F(FileSystemAccessManagerImplTest,
       GetSandboxedFileSystem_CustomBucketInvalidPath) {
  mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>
      directory_remote;
  FileSystemAccessManagerImpl::BindingContext binding_context = {
      kTestStorageKey, kTestURL,
      web_contents_->GetPrimaryMainFrame()->GetGlobalId()};
  base::test::TestFuture<storage::QuotaErrorOr<storage::BucketInfo>>
      bucket_future;
  quota_manager_proxy_->CreateBucketForTesting(
      kTestStorageKey, "custom_bucket",
      bucket_future.GetCallback());
  ASSERT_OK_AND_ASSIGN(auto bucket, bucket_future.Take());

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>>
      handle_future;
  manager_->GetSandboxedFileSystem(
      binding_context, bucket.ToBucketLocator(),
      /*directory_path_components=*/{"invalid_path"},
      handle_future.GetCallback());
  EXPECT_EQ(handle_future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kFileError);
}

TEST_F(FileSystemAccessManagerImplTest, GetSandboxedFileSystem_BadBucket) {
  mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>
      directory_remote;
  FileSystemAccessManagerImpl::BindingContext binding_context = {
      kTestStorageKey, kTestURL,
      web_contents_->GetPrimaryMainFrame()->GetGlobalId()};
  const auto bucket = storage::BucketLocator(
      storage::BucketId(12), kTestStorageKey, /*is_default=*/false);

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>>
      handle_future;
  manager_->GetSandboxedFileSystem(binding_context, bucket,
                                   /*directory_path_components=*/{},
                                   handle_future.GetCallback());
  EXPECT_EQ(blink::mojom::FileSystemAccessStatus::kFileError,
            handle_future.Get<0>()->status);
  mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle> root(
      std::move(std::get<1>(handle_future.Take())));
  EXPECT_FALSE(root);
}

TEST_F(FileSystemAccessManagerImplTest, GetSandboxedFileSystem_Permissions) {
  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>>
      future;
  manager_remote_->GetSandboxedFileSystem(future.GetCallback());
  blink::mojom::FileSystemAccessErrorPtr result;
  mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>
      directory_remote;
  std::tie(result, directory_remote) = future.Take();
  EXPECT_EQ(result->status, blink::mojom::FileSystemAccessStatus::kOk);
  mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle> root(
      std::move(directory_remote));
  ASSERT_TRUE(root);
  EXPECT_EQ(
      PermissionStatus::GRANTED,
      GetPermissionStatusSync(
          blink::mojom::FileSystemAccessPermissionMode::kRead, root.get()));
  EXPECT_EQ(PermissionStatus::GRANTED,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kReadWrite,
                root.get()));
}

TEST_F(FileSystemAccessManagerImplTest, CreateFileEntryFromPath_Permissions) {
  const PathInfo kTestPathInfo(dir_.GetPath().AppendASCII("foo"));

  EXPECT_CALL(permission_context_,
              GetReadPermissionGrant(
                  kTestStorageKey.origin(), kTestPathInfo, HandleType::kFile,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(allow_grant_));
  EXPECT_CALL(permission_context_,
              GetWritePermissionGrant(
                  kTestStorageKey.origin(), kTestPathInfo, HandleType::kFile,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(ask_grant_));

  blink::mojom::FileSystemAccessEntryPtr entry =
      manager_->CreateFileEntryFromPath(
          binding_context_, kTestPathInfo,
          FileSystemAccessPermissionContext::AccessTrigger::kOpen,
          FileSystemAccessEntryFactory::SensitiveEntryReadCheck::kEnforce);
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> handle(
      std::move(entry->entry_handle->get_file()));

  EXPECT_EQ(
      PermissionStatus::GRANTED,
      GetPermissionStatusSync(
          blink::mojom::FileSystemAccessPermissionMode::kRead, handle.get()));
  EXPECT_EQ(PermissionStatus::ASK,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kReadWrite,
                handle.get()));
}

TEST_F(FileSystemAccessManagerImplTest,
       CreateWritableFileEntryFromPath_Permissions) {
  const PathInfo kTestPathInfo(dir_.GetPath().AppendASCII("foo"));

  EXPECT_CALL(permission_context_,
              GetReadPermissionGrant(
                  kTestStorageKey.origin(), kTestPathInfo, HandleType::kFile,
                  FileSystemAccessPermissionContext::AccessTrigger::kSave))
      .WillOnce(testing::Return(allow_grant_));
  EXPECT_CALL(permission_context_,
              GetWritePermissionGrant(
                  kTestStorageKey.origin(), kTestPathInfo, HandleType::kFile,
                  FileSystemAccessPermissionContext::AccessTrigger::kSave))
      .WillOnce(testing::Return(allow_grant_));

  blink::mojom::FileSystemAccessEntryPtr entry =
      manager_->CreateFileEntryFromPath(
          binding_context_, kTestPathInfo,
          FileSystemAccessPermissionContext::AccessTrigger::kSave,
          FileSystemAccessEntryFactory::SensitiveEntryReadCheck::kEnforce);
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> handle(
      std::move(entry->entry_handle->get_file()));

  EXPECT_EQ(
      PermissionStatus::GRANTED,
      GetPermissionStatusSync(
          blink::mojom::FileSystemAccessPermissionMode::kRead, handle.get()));
  EXPECT_EQ(PermissionStatus::GRANTED,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kReadWrite,
                handle.get()));
}

TEST_F(FileSystemAccessManagerImplTest,
       CreateDirectoryEntryFromPath_Permissions) {
  const content::PathInfo kTestPathInfo(dir_.GetPath().AppendASCII("foo"));

  EXPECT_CALL(
      permission_context_,
      GetReadPermissionGrant(
          kTestStorageKey.origin(), kTestPathInfo, HandleType::kDirectory,
          FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(allow_grant_));
  EXPECT_CALL(
      permission_context_,
      GetWritePermissionGrant(
          kTestStorageKey.origin(), kTestPathInfo, HandleType::kDirectory,
          FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(ask_grant_));

  blink::mojom::FileSystemAccessEntryPtr entry =
      manager_->CreateDirectoryEntryFromPath(
          binding_context_, kTestPathInfo,
          FileSystemAccessPermissionContext::AccessTrigger::kOpen);
  mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle> handle(
      std::move(entry->entry_handle->get_directory()));
  EXPECT_EQ(
      PermissionStatus::GRANTED,
      GetPermissionStatusSync(
          blink::mojom::FileSystemAccessPermissionMode::kRead, handle.get()));
  EXPECT_EQ(PermissionStatus::ASK,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kReadWrite,
                handle.get()));
}

TEST_F(FileSystemAccessManagerImplTest,
       CreateFileEntryFromPath_Permissions_ProgrammaticWrite) {
  const PathInfo kTestPathInfo(dir_.GetPath().AppendASCII("foo"));

  EXPECT_CALL(
      permission_context_,
      GetReadPermissionGrant(
          kTestStorageKey.origin(), kTestPathInfo, HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticWrite))
      .WillOnce(testing::Return(allow_grant_));
  EXPECT_CALL(
      permission_context_,
      GetWritePermissionGrant(
          kTestStorageKey.origin(), kTestPathInfo, HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticWrite))
      .WillOnce(testing::Return(ask_grant_));

  blink::mojom::FileSystemAccessEntryPtr entry =
      manager_->CreateFileEntryFromPath(
          binding_context_, kTestPathInfo,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticWrite,
          FileSystemAccessEntryFactory::SensitiveEntryReadCheck::kEnforce);
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> handle(
      std::move(entry->entry_handle->get_file()));

  EXPECT_EQ(
      PermissionStatus::GRANTED,
      GetPermissionStatusSync(
          blink::mojom::FileSystemAccessPermissionMode::kRead, handle.get()));
  EXPECT_EQ(PermissionStatus::ASK,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kReadWrite,
                handle.get()));
}

TEST_F(FileSystemAccessManagerImplTest,
       CreateDirectoryEntryFromPath_Permissions_ProgrammaticWrite) {
  const content::PathInfo kTestPathInfo(dir_.GetPath().AppendASCII("foo"));

  EXPECT_CALL(
      permission_context_,
      GetReadPermissionGrant(
          kTestStorageKey.origin(), kTestPathInfo, HandleType::kDirectory,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticWrite))
      .WillOnce(testing::Return(allow_grant_));
  EXPECT_CALL(
      permission_context_,
      GetWritePermissionGrant(
          kTestStorageKey.origin(), kTestPathInfo, HandleType::kDirectory,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticWrite))
      .WillOnce(testing::Return(ask_grant_));

  blink::mojom::FileSystemAccessEntryPtr entry =
      manager_->CreateDirectoryEntryFromPath(
          binding_context_, kTestPathInfo,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticWrite);
  mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle> handle(
      std::move(entry->entry_handle->get_directory()));
  EXPECT_EQ(
      PermissionStatus::GRANTED,
      GetPermissionStatusSync(
          blink::mojom::FileSystemAccessPermissionMode::kRead, handle.get()));
  EXPECT_EQ(PermissionStatus::ASK,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kReadWrite,
                handle.get()));
}

TEST_F(FileSystemAccessManagerImplTest,
       CreateFileEntryFromPath_NoPermissionContext) {
  auto manager = base::MakeRefCounted<FileSystemAccessManagerImpl>(
      file_system_context_, chrome_blob_context_,
      /*permission_context=*/nullptr,
      /*off_the_record=*/false);
  const PathInfo kTestPathInfo(dir_.GetPath().AppendASCII("foo"));

  // For AccessTrigger::kOpen, read permission is GRANTED without a permission
  // context, but write permission is DENIED.
  blink::mojom::FileSystemAccessEntryPtr open_entry =
      manager->CreateFileEntryFromPath(
          binding_context_, kTestPathInfo,
          FileSystemAccessPermissionContext::AccessTrigger::kOpen,
          FileSystemAccessEntryFactory::SensitiveEntryReadCheck::kEnforce);
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> open_handle(
      std::move(open_entry->entry_handle->get_file()));
  EXPECT_EQ(PermissionStatus::GRANTED,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kRead,
                open_handle.get()));
  EXPECT_EQ(PermissionStatus::DENIED,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kReadWrite,
                open_handle.get()));

  // For AccessTrigger::kProgrammaticRead and kProgrammaticWrite, both read and
  // write permissions match the write grant (DENIED).
  blink::mojom::FileSystemAccessEntryPtr read_only_entry =
      manager->CreateFileEntryFromPath(
          binding_context_, kTestPathInfo,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticRead,
          FileSystemAccessEntryFactory::SensitiveEntryReadCheck::kEnforce);
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> read_only_handle(
      std::move(read_only_entry->entry_handle->get_file()));
  EXPECT_EQ(PermissionStatus::DENIED,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kRead,
                read_only_handle.get()));
  EXPECT_EQ(PermissionStatus::DENIED,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kReadWrite,
                read_only_handle.get()));

  blink::mojom::FileSystemAccessEntryPtr read_write_entry =
      manager->CreateFileEntryFromPath(
          binding_context_, kTestPathInfo,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticWrite,
          FileSystemAccessEntryFactory::SensitiveEntryReadCheck::kEnforce);
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> read_write_handle(
      std::move(read_write_entry->entry_handle->get_file()));
  EXPECT_EQ(PermissionStatus::DENIED,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kRead,
                read_write_handle.get()));
  EXPECT_EQ(PermissionStatus::DENIED,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kReadWrite,
                read_write_handle.get()));
}

TEST_F(FileSystemAccessManagerImplTest,
       FileWriterSwapDeletedOnConnectionClose) {
  auto test_file_url = file_system_context_->CreateCrackedFileSystemURL(
      kTestStorageKey, storage::kFileSystemTypeTest,
      base::FilePath::FromUTF8Unsafe("test"));

  auto test_swap_url = file_system_context_->CreateCrackedFileSystemURL(
      kTestStorageKey, storage::kFileSystemTypeTest,
      base::FilePath::FromUTF8Unsafe("test.crswap"));

  ASSERT_EQ(base::File::FILE_OK,
            storage::AsyncFileTestHelper::CreateFile(file_system_context_.get(),
                                                     test_file_url));

  ASSERT_EQ(base::File::FILE_OK,
            storage::AsyncFileTestHelper::CreateFile(file_system_context_.get(),
                                                     test_swap_url));

  auto lock = TakeLockSync(binding_context_, test_file_url,
                           manager_->GetWFSSiloedLockType());
  ASSERT_TRUE(lock);
  auto swap_lock = TakeLockSync(binding_context_, test_swap_url,
                                manager_->GetExclusiveLockType());
  ASSERT_TRUE(swap_lock);

  mojo::Remote<blink::mojom::FileSystemAccessFileWriter> writer_remote(
      manager_->CreateFileWriter(binding_context_, test_file_url, test_swap_url,
                                 std::move(lock), std::move(swap_lock),
                                 FileSystemAccessManagerImpl::SharedHandleState(
                                     allow_grant_, allow_grant_),
                                 /*auto_close=*/false));

  ASSERT_TRUE(writer_remote.is_bound());
  ASSERT_TRUE(storage::AsyncFileTestHelper::FileExists(
      file_system_context_.get(), test_swap_url,
      storage::AsyncFileTestHelper::kDontCheckSize));

  // Severs the mojo pipe, causing the writer to be destroyed.
  writer_remote.reset();
  base::RunLoop().RunUntilIdle();

  ASSERT_FALSE(storage::AsyncFileTestHelper::FileExists(
      file_system_context_.get(), test_swap_url,
      storage::AsyncFileTestHelper::kDontCheckSize));
}

TEST_F(FileSystemAccessManagerImplTest, FileWriterCloseDoesNotAbortOnDestruct) {
  auto test_file_url = file_system_context_->CreateCrackedFileSystemURL(
      kTestStorageKey, storage::kFileSystemTypeTest,
      base::FilePath::FromUTF8Unsafe("test"));

  auto test_swap_url = file_system_context_->CreateCrackedFileSystemURL(
      kTestStorageKey, storage::kFileSystemTypeTest,
      base::FilePath::FromUTF8Unsafe("test.crswap"));

  ASSERT_EQ(base::File::FILE_OK,
            storage::AsyncFileTestHelper::CreateFileWithData(
                file_system_context_.get(), test_swap_url, "foo"));

  auto lock = TakeLockSync(binding_context_, test_file_url,
                           manager_->GetWFSSiloedLockType());
  ASSERT_TRUE(lock);
  auto swap_lock = TakeLockSync(binding_context_, test_swap_url,
                                manager_->GetExclusiveLockType());
  ASSERT_TRUE(swap_lock);

  mojo::Remote<blink::mojom::FileSystemAccessFileWriter> writer_remote(
      manager_->CreateFileWriter(binding_context_, test_file_url, test_swap_url,
                                 std::move(lock), std::move(swap_lock),
                                 FileSystemAccessManagerImpl::SharedHandleState(
                                     allow_grant_, allow_grant_),
                                 /*auto_close=*/false));

  ASSERT_TRUE(writer_remote.is_bound());
  ASSERT_FALSE(storage::AsyncFileTestHelper::FileExists(
      file_system_context_.get(), test_file_url,
      storage::AsyncFileTestHelper::kDontCheckSize));
  writer_remote->Close(base::DoNothing());

  EXPECT_CALL(permission_context_,
              PerformAfterWriteChecks_(testing::_, frame_id_, testing::_))
      .WillOnce(base::test::RunOnceCallback<2>(
          FileSystemAccessPermissionContext::AfterWriteCheckResult::kAllow));

  // Severs the mojo pipe, but the writer should not be destroyed.
  writer_remote.reset();
  base::RunLoop().RunUntilIdle();

  // Since the close should complete, the swap file should have been destroyed
  // and the write should be reflected in the target file.
  ASSERT_FALSE(storage::AsyncFileTestHelper::FileExists(
      file_system_context_.get(), test_swap_url,
      storage::AsyncFileTestHelper::kDontCheckSize));
  ASSERT_TRUE(storage::AsyncFileTestHelper::FileExists(
      file_system_context_.get(), test_file_url, 3));
}

TEST_F(FileSystemAccessManagerImplTest,
       FileWriterNoWritesIfConnectionLostBeforeClose) {
  auto test_file_url = file_system_context_->CreateCrackedFileSystemURL(
      kTestStorageKey, storage::kFileSystemTypeTest,
      base::FilePath::FromUTF8Unsafe("test"));

  auto test_swap_url = file_system_context_->CreateCrackedFileSystemURL(
      kTestStorageKey, storage::kFileSystemTypeTest,
      base::FilePath::FromUTF8Unsafe("test.crswap"));

  ASSERT_EQ(base::File::FILE_OK,
            storage::AsyncFileTestHelper::CreateFileWithData(
                file_system_context_.get(), test_swap_url, "foo"));

  auto lock = TakeLockSync(binding_context_, test_file_url,
                           manager_->GetWFSSiloedLockType());
  ASSERT_TRUE(lock);
  auto swap_lock = TakeLockSync(binding_context_, test_swap_url,
                                manager_->GetExclusiveLockType());
  ASSERT_TRUE(swap_lock);

  mojo::Remote<blink::mojom::FileSystemAccessFileWriter> writer_remote(
      manager_->CreateFileWriter(binding_context_, test_file_url, test_swap_url,
                                 std::move(lock), std::move(swap_lock),
                                 FileSystemAccessManagerImpl::SharedHandleState(
                                     allow_grant_, allow_grant_),
                                 /*auto_close=*/false));

  // Severs the mojo pipe. The writer should be destroyed.
  writer_remote.reset();
  base::RunLoop().RunUntilIdle();

  // Neither the target file nor the swap file should exist.
  ASSERT_FALSE(storage::AsyncFileTestHelper::FileExists(
      file_system_context_.get(), test_file_url,
      storage::AsyncFileTestHelper::kDontCheckSize));
  ASSERT_FALSE(storage::AsyncFileTestHelper::FileExists(
      file_system_context_.get(), test_swap_url,
      storage::AsyncFileTestHelper::kDontCheckSize));
}

TEST_F(FileSystemAccessManagerImplTest,
       FileWriterAutoCloseIfConnectionLostBeforeClose) {
  auto test_file_url = file_system_context_->CreateCrackedFileSystemURL(
      kTestStorageKey, storage::kFileSystemTypeTest,
      base::FilePath::FromUTF8Unsafe("test"));

  auto test_swap_url = file_system_context_->CreateCrackedFileSystemURL(
      kTestStorageKey, storage::kFileSystemTypeTest,
      base::FilePath::FromUTF8Unsafe("test.crswap"));

  ASSERT_EQ(base::File::FILE_OK,
            storage::AsyncFileTestHelper::CreateFileWithData(
                file_system_context_.get(), test_swap_url, "foo"));

  auto lock = TakeLockSync(binding_context_, test_file_url,
                           manager_->GetWFSSiloedLockType());
  ASSERT_TRUE(lock);
  auto swap_lock = TakeLockSync(binding_context_, test_swap_url,
                                manager_->GetExclusiveLockType());
  ASSERT_TRUE(swap_lock);

  mojo::Remote<blink::mojom::FileSystemAccessFileWriter> writer_remote(
      manager_->CreateFileWriter(binding_context_, test_file_url, test_swap_url,
                                 std::move(lock), std::move(swap_lock),
                                 FileSystemAccessManagerImpl::SharedHandleState(
                                     allow_grant_, allow_grant_),
                                 /*auto_close=*/true));

  ASSERT_TRUE(writer_remote.is_bound());
  ASSERT_FALSE(storage::AsyncFileTestHelper::FileExists(
      file_system_context_.get(), test_file_url,
      storage::AsyncFileTestHelper::kDontCheckSize));

  EXPECT_CALL(permission_context_,
              PerformAfterWriteChecks_(testing::_, frame_id_, testing::_))
      .WillOnce(base::test::RunOnceCallback<2>(
          FileSystemAccessPermissionContext::AfterWriteCheckResult::kAllow));

  // Severs the mojo pipe. Since autoClose was specified, the Writer will not be
  // destroyed until the file is written out.
  writer_remote.reset();
  base::RunLoop().RunUntilIdle();

  // Since the close should complete, the swap file should have been destroyed
  // and the write should be reflected in the target file.
  EXPECT_FALSE(storage::AsyncFileTestHelper::FileExists(
      file_system_context_.get(), test_swap_url,
      storage::AsyncFileTestHelper::kDontCheckSize));
  ASSERT_TRUE(storage::AsyncFileTestHelper::FileExists(
      file_system_context_.get(), test_file_url, 3));
}

// The same origin embedded in a different top-level site gets a different
// StorageKey, and therefore a different OPFS partition. Redeeming an OPFS
// transfer token must require a matching StorageKey, not just a matching
// origin.
TEST_F(FileSystemAccessManagerImplTest,
       TransferToken_SandboxedDifferentTopLevelSite) {
  const url::Origin origin = kTestStorageKey.origin();
  const blink::StorageKey storage_key_a = blink::StorageKey::Create(
      origin,
      net::SchemefulSite(url::Origin::Create(GURL("https://top-a.test"))),
      blink::mojom::AncestorChainBit::kCrossSite);
  const blink::StorageKey storage_key_b = blink::StorageKey::Create(
      origin,
      net::SchemefulSite(url::Origin::Create(GURL("https://top-b.test"))),
      blink::mojom::AncestorChainBit::kCrossSite);
  ASSERT_EQ(storage_key_a.origin(), storage_key_b.origin());
  ASSERT_NE(storage_key_a, storage_key_b);

  mojo::Remote<blink::mojom::FileSystemAccessManager> manager_a;
  mojo::Remote<blink::mojom::FileSystemAccessManager> manager_b;
  manager_->BindReceiver({storage_key_a, kTestURL, frame_id_},
                         manager_a.BindNewPipeAndPassReceiver());
  manager_->BindReceiver({storage_key_b, kTestURL, frame_id_},
                         manager_b.BindNewPipeAndPassReceiver());

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>>
      root_future;
  manager_a->GetSandboxedFileSystem(root_future.GetCallback());
  ASSERT_EQ(root_future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kOk);
  mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle> root(
      std::move(std::get<1>(root_future.Take())));
  ASSERT_TRUE(root);

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
      file_future;
  root->GetFile("file", /*create=*/true, file_future.GetCallback());
  ASSERT_EQ(file_future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kOk);
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> file(
      std::move(std::get<1>(file_future.Take())));
  ASSERT_TRUE(file);

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>>
      directory_future;
  root->GetDirectory("directory", /*create=*/true,
                     directory_future.GetCallback());
  ASSERT_EQ(directory_future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kOk);
  mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle> directory(
      std::move(std::get<1>(directory_future.Take())));
  ASSERT_TRUE(directory);

  auto redeem_file = [&](mojo::Remote<blink::mojom::FileSystemAccessManager>&
                             receiving_manager,
                         bool expected_connected) {
    mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token;
    file->Transfer(token.InitWithNewPipeAndPassReceiver());
    mojo::Remote<blink::mojom::FileSystemAccessFileHandle> redeemed;
    receiving_manager->GetFileHandleFromToken(
        std::move(token), redeemed.BindNewPipeAndPassReceiver());
    redeemed.FlushForTesting();
    EXPECT_EQ(expected_connected, redeemed.is_connected());
  };
  auto redeem_directory =
      [&](mojo::Remote<blink::mojom::FileSystemAccessManager>&
              receiving_manager,
          bool expected_connected) {
        mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token;
        directory->Transfer(token.InitWithNewPipeAndPassReceiver());
        mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle> redeemed;
        receiving_manager->GetDirectoryHandleFromToken(
            std::move(token), redeemed.BindNewPipeAndPassReceiver());
        redeemed.FlushForTesting();
        EXPECT_EQ(expected_connected, redeemed.is_connected());
      };

  // Both handles can be redeemed in their own partition.
  redeem_file(manager_a, true);
  redeem_directory(manager_a, true);

  // The same origin must not grant access to another OPFS partition.
  redeem_file(manager_b, false);
  redeem_directory(manager_b, false);

  mojo::Remote<blink::mojom::FileSystemAccessManager> other_origin_manager;
  manager_->BindReceiver(
      {blink::StorageKey::CreateFromStringForTesting("https://other.example"),
       GURL("https://other.example"), frame_id_},
      other_origin_manager.BindNewPipeAndPassReceiver());
  redeem_file(other_origin_manager, false);
  redeem_directory(other_origin_manager, false);
}

// Native file system handles may still be redeemed by the same origin
// embedded in a different top-level site. Their permission grants are keyed
// by origin, not StorageKey.
TEST_F(FileSystemAccessManagerImplTest,
       TransferToken_NativeDifferentTopLevelSite) {
  const url::Origin origin = kTestStorageKey.origin();
  const blink::StorageKey storage_key_a = blink::StorageKey::Create(
      origin,
      net::SchemefulSite(url::Origin::Create(GURL("https://top-a.test"))),
      blink::mojom::AncestorChainBit::kCrossSite);
  const blink::StorageKey storage_key_b = blink::StorageKey::Create(
      origin,
      net::SchemefulSite(url::Origin::Create(GURL("https://top-b.test"))),
      blink::mojom::AncestorChainBit::kCrossSite);
  ASSERT_EQ(storage_key_a.origin(), storage_key_b.origin());
  ASSERT_NE(storage_key_a, storage_key_b);

  const FileSystemAccessManagerImpl::BindingContext source_context = {
      storage_key_a, kTestURL, frame_id_};
  mojo::Remote<blink::mojom::FileSystemAccessManager> manager_b;
  manager_->BindReceiver({storage_key_b, kTestURL, frame_id_},
                         manager_b.BindNewPipeAndPassReceiver());

  auto file_url = file_system_context_->CreateCrackedFileSystemURL(
      blink::StorageKey(), storage::kFileSystemTypeLocal,
      dir_.GetPath().AppendASCII("native_file"));
  FileSystemAccessFileHandleImpl file(manager_.get(), source_context, file_url,
                                      "native_file",
                                      {allow_grant_, allow_grant_});
  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> file_token;
  manager_->CreateTransferToken(file,
                                file_token.InitWithNewPipeAndPassReceiver());
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> redeemed_file;
  manager_b->GetFileHandleFromToken(std::move(file_token),
                                    redeemed_file.BindNewPipeAndPassReceiver());
  redeemed_file.FlushForTesting();
  EXPECT_TRUE(redeemed_file.is_connected());

  auto directory_url = file_system_context_->CreateCrackedFileSystemURL(
      blink::StorageKey(), storage::kFileSystemTypeLocal,
      dir_.GetPath().AppendASCII("native_directory"));
  FileSystemAccessDirectoryHandleImpl directory(manager_.get(), source_context,
                                                directory_url,
                                                {allow_grant_, allow_grant_});
  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken>
      directory_token;
  manager_->CreateTransferToken(
      directory, directory_token.InitWithNewPipeAndPassReceiver());
  mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle>
      redeemed_directory;
  manager_b->GetDirectoryHandleFromToken(
      std::move(directory_token),
      redeemed_directory.BindNewPipeAndPassReceiver());
  redeemed_directory.FlushForTesting();
  EXPECT_TRUE(redeemed_directory.is_connected());
}

TEST_F(FileSystemAccessManagerImplTest,
       SerializeHandle_SandboxedFile_DefaultBucket) {
  ASSERT_OK_AND_ASSIGN(auto default_bucket,
                       CreateSandboxFileSystemAndGetDefaultBucket());
  auto test_file_url = file_system_context_->CreateCrackedFileSystemURL(
      kTestStorageKey, storage::kFileSystemTypeTemporary,
      base::FilePath::FromUTF8Unsafe("test/foo/bar"));
  test_file_url.SetBucket(default_bucket);
  FileSystemAccessFileHandleImpl file(manager_.get(), binding_context_,
                                      test_file_url, "bar",
                                      {ask_grant_, ask_grant_});
  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token_remote;
  manager_->CreateTransferToken(file,
                                token_remote.InitWithNewPipeAndPassReceiver());

  FileSystemAccessTransferTokenImpl* token =
      SerializeAndDeserializeToken(std::move(token_remote));
  ASSERT_TRUE(token);
  ASSERT_TRUE(token->url().bucket().has_value());
  EXPECT_EQ(test_file_url, token->url());
  EXPECT_EQ(HandleType::kFile, token->type());

  // Deserialized sandboxed filesystem handles should always be readable and
  // writable.
  ASSERT_TRUE(token->GetReadGrant());
  EXPECT_EQ(PermissionStatus::GRANTED, token->GetReadGrant()->GetStatus());
  ASSERT_TRUE(token->GetWriteGrant());
  EXPECT_EQ(PermissionStatus::GRANTED, token->GetWriteGrant()->GetStatus());
}

TEST_F(FileSystemAccessManagerImplTest,
       SerializeHandle_SandboxedFile_CustomBucket) {
  auto test_file_url = file_system_context_->CreateCrackedFileSystemURL(
      kTestStorageKey, storage::kFileSystemTypeTemporary,
      base::FilePath::FromUTF8Unsafe("test/foo/bar"));
  ASSERT_OK_AND_ASSIGN(auto bucket, CreateBucketForTesting());
  test_file_url.SetBucket(std::move(bucket));
  FileSystemAccessFileHandleImpl file(manager_.get(), binding_context_,
                                      test_file_url, "bar",
                                      {ask_grant_, ask_grant_});
  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token_remote;
  manager_->CreateTransferToken(file,
                                token_remote.InitWithNewPipeAndPassReceiver());

  FileSystemAccessTransferTokenImpl* token =
      SerializeAndDeserializeToken(std::move(token_remote));
  ASSERT_TRUE(token);
  ASSERT_TRUE(token->url().bucket().has_value());
  EXPECT_EQ(test_file_url, token->url());
  EXPECT_EQ(HandleType::kFile, token->type());

  // Deserialized sandboxed filesystem handles should always be readable and
  // writable.
  ASSERT_TRUE(token->GetReadGrant());
  EXPECT_EQ(PermissionStatus::GRANTED, token->GetReadGrant()->GetStatus());
  ASSERT_TRUE(token->GetWriteGrant());
  EXPECT_EQ(PermissionStatus::GRANTED, token->GetWriteGrant()->GetStatus());
}

TEST_F(FileSystemAccessManagerImplTest,
       SerializeHandle_SandboxedDirectory_DefaultBucket) {
  ASSERT_OK_AND_ASSIGN(auto default_bucket,
                       CreateSandboxFileSystemAndGetDefaultBucket());
  auto test_file_url = file_system_context_->CreateCrackedFileSystemURL(
      kTestStorageKey, storage::kFileSystemTypeTemporary,
      base::FilePath::FromUTF8Unsafe("hello/world/"));
  test_file_url.SetBucket(default_bucket);
  FileSystemAccessDirectoryHandleImpl directory(manager_.get(),
                                                binding_context_, test_file_url,
                                                {ask_grant_, ask_grant_});
  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token_remote;
  manager_->CreateTransferToken(directory,
                                token_remote.InitWithNewPipeAndPassReceiver());

  FileSystemAccessTransferTokenImpl* token =
      SerializeAndDeserializeToken(std::move(token_remote));
  ASSERT_TRUE(token);
  ASSERT_TRUE(token->url().bucket().has_value());
  EXPECT_EQ(test_file_url, token->url());
  EXPECT_EQ(HandleType::kDirectory, token->type());

  // Deserialized sandboxed filesystem handles should always be readable and
  // writable.
  ASSERT_TRUE(token->GetReadGrant());
  EXPECT_EQ(PermissionStatus::GRANTED, token->GetReadGrant()->GetStatus());
  ASSERT_TRUE(token->GetWriteGrant());
  EXPECT_EQ(PermissionStatus::GRANTED, token->GetWriteGrant()->GetStatus());
}

// Verifies that `DeserializeHandle()` rejects sandboxed file handles associated
// with a storage bucket owned by a different `blink::StorageKey`.
//
// The test serializes a handle pointing to a custom bucket under an alternate
// storage key, then attempts to deserialize it using the test caller's storage
// key. The deserialization must drop the transfer token and fail to resolve.
TEST_F(FileSystemAccessManagerImplTest,
       DeserializeHandle_SandboxedFile_OtherStorageKeyBucket) {
  // Create a non-default bucket owned by a different storage key.
  const blink::StorageKey kOtherStorageKey =
      blink::StorageKey::CreateFromStringForTesting("https://other.example/");
  base::test::TestFuture<storage::QuotaErrorOr<storage::BucketInfo>>
      bucket_future;
  quota_manager_proxy_->CreateBucketForTesting(
      kOtherStorageKey, "custom_bucket",
      bucket_future.GetCallback());
  ASSERT_OK_AND_ASSIGN(auto other_bucket, bucket_future.Take());

  // Serialize a sandboxed file handle that points at the other key's bucket.
  // The handle must be constructed with a matching binding context to satisfy
  // token origin validation during serialization.
  auto test_file_url = file_system_context_->CreateCrackedFileSystemURL(
      kOtherStorageKey, storage::kFileSystemTypeTemporary,
      base::FilePath::FromUTF8Unsafe("test/foo/bar"));
  test_file_url.SetBucket(other_bucket.ToBucketLocator());
  const FileSystemAccessManagerImpl::BindingContext other_binding_context = {
      kOtherStorageKey, GURL("https://other.example/"),
      GlobalRenderFrameHostId()};
  FileSystemAccessFileHandleImpl file(manager_.get(), other_binding_context,
                                      test_file_url, "bar",
                                      {ask_grant_, ask_grant_});
  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token_remote;
  manager_->CreateTransferToken(file,
                                token_remote.InitWithNewPipeAndPassReceiver());

  base::test::TestFuture<std::vector<uint8_t>> serialize_future;
  manager_->SerializeHandle(
      kOtherStorageKey, std::move(token_remote),
      serialize_future.GetCallback<const std::vector<uint8_t>&>());
  std::vector<uint8_t> serialized = serialize_future.Take();
  EXPECT_FALSE(serialized.empty());

  // Deserializing under `kTestStorageKey`, which does not own the bucket, must
  // drop the transfer token and fail to resolve.
  manager_->DeserializeHandle(kTestStorageKey, serialized,
                              token_remote.InitWithNewPipeAndPassReceiver());
  base::test::TestFuture<FileSystemAccessTransferTokenImpl*> resolve_future;
  manager_->ResolveTransferToken(std::move(token_remote),
                                 resolve_future.GetCallback());
  EXPECT_FALSE(resolve_future.Get());
}

TEST_F(FileSystemAccessManagerImplTest,
       SerializeHandle_LocalFile_OtherStorageKey_Rejected) {
  const PathInfo kTestPathInfo(dir_.GetPath().AppendASCII("foo"));
  auto grant = base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
      FixedFileSystemAccessPermissionGrant::PermissionStatus::GRANTED,
      kTestPathInfo);
  EXPECT_CALL(permission_context_,
              GetReadPermissionGrant(kTestStorageKey.origin(), kTestPathInfo,
                                     HandleType::kFile, testing::_))
      .WillRepeatedly(testing::Return(grant));
  EXPECT_CALL(permission_context_,
              GetWritePermissionGrant(kTestStorageKey.origin(), kTestPathInfo,
                                      HandleType::kFile, testing::_))
      .WillRepeatedly(testing::Return(grant));

  blink::mojom::FileSystemAccessEntryPtr entry =
      manager_->CreateFileEntryFromPath(
          binding_context_, kTestPathInfo,
          FileSystemAccessPermissionContext::AccessTrigger::kOpen,
          FileSystemAccessEntryFactory::SensitiveEntryReadCheck::kEnforce);
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> handle(
      std::move(entry->entry_handle->get_file()));

  // Serializing on behalf of the owning storage key succeeds.
  {
    mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken>
        token_remote;
    handle->Transfer(token_remote.InitWithNewPipeAndPassReceiver());
    base::test::TestFuture<std::vector<uint8_t>> serialize_future;
    manager_->SerializeHandle(
        kTestStorageKey, std::move(token_remote),
        serialize_future.GetCallback<const std::vector<uint8_t>&>());
    EXPECT_THAT(serialize_future.Take(), testing::Not(testing::IsEmpty()));
  }

  // Serializing on behalf of a different origin's bucket is refused.
  {
    const blink::StorageKey kOtherStorageKey =
        blink::StorageKey::CreateFromStringForTesting("https://other.example/");
    mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken>
        token_remote;
    handle->Transfer(token_remote.InitWithNewPipeAndPassReceiver());
    base::test::TestFuture<std::vector<uint8_t>> serialize_future;
    manager_->SerializeHandle(
        kOtherStorageKey, std::move(token_remote),
        serialize_future.GetCallback<const std::vector<uint8_t>&>());
    EXPECT_THAT(serialize_future.Take(), testing::IsEmpty());
  }
}

TEST_F(FileSystemAccessManagerImplTest,
       SerializeHandle_SandboxedFile_OtherStorageKey_Rejected) {
  ASSERT_OK_AND_ASSIGN(auto default_bucket,
                       CreateSandboxFileSystemAndGetDefaultBucket());
  auto test_file_url = file_system_context_->CreateCrackedFileSystemURL(
      kTestStorageKey, storage::kFileSystemTypeTemporary,
      base::FilePath::FromUTF8Unsafe("test/foo/bar"));
  test_file_url.SetBucket(default_bucket);
  FileSystemAccessFileHandleImpl file(manager_.get(), binding_context_,
                                      test_file_url, "bar",
                                      {ask_grant_, ask_grant_});

  // Serializing a first-party default-bucket OPFS handle on behalf of a
  // cross-site partitioned StorageKey with the same origin must fail.
  const blink::StorageKey kThirdPartyStorageKey = blink::StorageKey::Create(
      kTestStorageKey.origin(), net::SchemefulSite(GURL("https://other.com")),
      blink::mojom::AncestorChainBit::kCrossSite);
  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token_remote;
  manager_->CreateTransferToken(file,
                                token_remote.InitWithNewPipeAndPassReceiver());
  base::test::TestFuture<std::vector<uint8_t>> serialize_future;
  manager_->SerializeHandle(
      kThirdPartyStorageKey, std::move(token_remote),
      serialize_future.GetCallback<const std::vector<uint8_t>&>());
  EXPECT_THAT(serialize_future.Take(), testing::IsEmpty());
}

TEST_F(FileSystemAccessManagerImplTest,
       SerializeHandle_SandboxedDirectory_CustomBucket) {
  auto test_file_url = file_system_context_->CreateCrackedFileSystemURL(
      kTestStorageKey, storage::kFileSystemTypeTemporary,
      base::FilePath::FromUTF8Unsafe("hello/world/"));
  ASSERT_OK_AND_ASSIGN(auto bucket, CreateBucketForTesting());
  test_file_url.SetBucket(std::move(bucket));
  FileSystemAccessDirectoryHandleImpl directory(manager_.get(),
                                                binding_context_, test_file_url,
                                                {ask_grant_, ask_grant_});
  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token_remote;
  manager_->CreateTransferToken(directory,
                                token_remote.InitWithNewPipeAndPassReceiver());

  FileSystemAccessTransferTokenImpl* token =
      SerializeAndDeserializeToken(std::move(token_remote));
  ASSERT_TRUE(token);
  ASSERT_TRUE(token->url().bucket().has_value());
  EXPECT_EQ(test_file_url, token->url());
  EXPECT_EQ(HandleType::kDirectory, token->type());

  // Deserialized sandboxed filesystem handles should always be readable and
  // writable.
  ASSERT_TRUE(token->GetReadGrant());
  EXPECT_EQ(PermissionStatus::GRANTED, token->GetReadGrant()->GetStatus());
  ASSERT_TRUE(token->GetWriteGrant());
  EXPECT_EQ(PermissionStatus::GRANTED, token->GetWriteGrant()->GetStatus());
}

TEST_F(FileSystemAccessManagerImplTest, SerializeHandle_Native_SingleFile) {
  const PathInfo kTestPathInfo(dir_.GetPath().AppendASCII("foo"));

  auto grant = base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
      FixedFileSystemAccessPermissionGrant::PermissionStatus::GRANTED,
      kTestPathInfo);

  // Expect calls to get grants when creating the initial handle.
  EXPECT_CALL(permission_context_,
              GetReadPermissionGrant(
                  kTestStorageKey.origin(), kTestPathInfo, HandleType::kFile,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(grant));
  EXPECT_CALL(permission_context_,
              GetWritePermissionGrant(
                  kTestStorageKey.origin(), kTestPathInfo, HandleType::kFile,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(grant));

  blink::mojom::FileSystemAccessEntryPtr entry =
      manager_->CreateFileEntryFromPath(
          binding_context_, kTestPathInfo,
          FileSystemAccessPermissionContext::AccessTrigger::kOpen,
          FileSystemAccessEntryFactory::SensitiveEntryReadCheck::kEnforce);
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> handle(
      std::move(entry->entry_handle->get_file()));

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token_remote;
  handle->Transfer(token_remote.InitWithNewPipeAndPassReceiver());

  // Deserializing tokens should re-request grants, with correct user action.
  EXPECT_CALL(
      permission_context_,
      GetReadPermissionGrant(
          kTestStorageKey.origin(), kTestPathInfo, HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kLoadFromStorage))
      .WillOnce(testing::Return(ask_grant_));
  EXPECT_CALL(
      permission_context_,
      GetWritePermissionGrant(
          kTestStorageKey.origin(), kTestPathInfo, HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kLoadFromStorage))
      .WillOnce(testing::Return(ask_grant2_));

  FileSystemAccessTransferTokenImpl* token =
      SerializeAndDeserializeToken(std::move(token_remote));
  ASSERT_TRUE(token);
  const storage::FileSystemURL& url = token->url();
  EXPECT_TRUE(url.origin().opaque());
  EXPECT_EQ(kTestPathInfo.path, url.path());
  EXPECT_EQ(storage::kFileSystemTypeLocal, url.type());
  EXPECT_EQ(storage::kFileSystemTypeLocal, url.mount_type());
  EXPECT_EQ(HandleType::kFile, token->type());
  EXPECT_EQ(ask_grant_, token->GetReadGrant());
  EXPECT_EQ(ask_grant2_, token->GetWriteGrant());
}

TEST_F(FileSystemAccessManagerImplTest,
       SerializeHandle_Native_SingleDirectory) {
  const PathInfo kTestPathInfo(dir_.GetPath().AppendASCII("foobar"));
  mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle> handle =
      GetHandleForDirectory(kTestPathInfo);

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token_remote;
  handle->Transfer(token_remote.InitWithNewPipeAndPassReceiver());

  // Deserializing tokens should re-request grants, with correct user action.
  EXPECT_CALL(
      permission_context_,
      GetReadPermissionGrant(
          kTestStorageKey.origin(), kTestPathInfo, HandleType::kDirectory,
          FileSystemAccessPermissionContext::AccessTrigger::kLoadFromStorage))
      .WillOnce(testing::Return(ask_grant_));
  EXPECT_CALL(
      permission_context_,
      GetWritePermissionGrant(
          kTestStorageKey.origin(), kTestPathInfo, HandleType::kDirectory,
          FileSystemAccessPermissionContext::AccessTrigger::kLoadFromStorage))
      .WillOnce(testing::Return(ask_grant2_));

  FileSystemAccessTransferTokenImpl* token =
      SerializeAndDeserializeToken(std::move(token_remote));
  ASSERT_TRUE(token);
  const storage::FileSystemURL& url = token->url();
  EXPECT_TRUE(url.origin().opaque());
  EXPECT_EQ(kTestPathInfo.path, url.path());
  EXPECT_EQ(storage::kFileSystemTypeLocal, url.type());
  EXPECT_EQ(storage::kFileSystemTypeLocal, url.mount_type());
  EXPECT_EQ(HandleType::kDirectory, token->type());
  EXPECT_EQ(ask_grant_, token->GetReadGrant());
  EXPECT_EQ(ask_grant2_, token->GetWriteGrant());
}

class FileSystemAccessManagerImplSerializeHandleInsideDirectoryTest
    : public FileSystemAccessManagerImplTest,
      public testing::WithParamInterface<bool> {
 public:
  FileSystemAccessManagerImplSerializeHandleInsideDirectoryTest() {
    scoped_feature_list_.InitWithFeatureState(
        features::kFileSystemAccessWriteBlocklistCheck,
        IsWriteBlocklistCheckEnabled());
  }

  bool IsWriteBlocklistCheckEnabled() const { return GetParam(); }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_P(FileSystemAccessManagerImplSerializeHandleInsideDirectoryTest,
       SerializeHandle_Native_FileInsideDirectory) {
  const PathInfo kDirectoryPathInfo(dir_.GetPath().AppendASCII("foo"));
  const std::string kTestName = "test file name";
  base::CreateDirectory(kDirectoryPathInfo.path);

  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          kTestStorageKey.origin(),
          PathInfo(kDirectoryPathInfo.path.AppendASCII(kTestName)),
          FileSystemAccessPermissionContext::HandleType::kFile,
          IsWriteBlocklistCheckEnabled() ? FileSystemAccessPermissionContext::
                                               AccessTrigger::kProgrammaticWrite
                                         : FileSystemAccessPermissionContext::
                                               AccessTrigger::kProgrammaticRead,
          frame_id_, testing::_))
      .WillOnce(RunOnceCallback<5>(
          FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed));

  mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle> directory_handle =
      GetHandleForDirectory(kDirectoryPathInfo);

  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> file_handle;
  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle>>
      future;
  directory_handle->GetFile(kTestName, /*create=*/true, future.GetCallback());
  blink::mojom::FileSystemAccessErrorPtr result;
  mojo::PendingRemote<blink::mojom::FileSystemAccessFileHandle> handle;
  std::tie(result, handle) = future.Take();
  ASSERT_EQ(result->status, blink::mojom::FileSystemAccessStatus::kOk);
  file_handle.Bind(std::move(handle));
  ASSERT_TRUE(file_handle.is_bound());

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token_remote;
  file_handle->Transfer(token_remote.InitWithNewPipeAndPassReceiver());

  // Deserializing tokens should re-request grants, with correct user action.
  EXPECT_CALL(
      permission_context_,
      GetReadPermissionGrant(
          kTestStorageKey.origin(), kDirectoryPathInfo, HandleType::kDirectory,
          FileSystemAccessPermissionContext::AccessTrigger::kLoadFromStorage))
      .WillOnce(testing::Return(ask_grant_));
  EXPECT_CALL(
      permission_context_,
      GetWritePermissionGrant(
          kTestStorageKey.origin(), kDirectoryPathInfo, HandleType::kDirectory,
          FileSystemAccessPermissionContext::AccessTrigger::kLoadFromStorage))
      .WillOnce(testing::Return(ask_grant2_));

  FileSystemAccessTransferTokenImpl* token =
      SerializeAndDeserializeToken(std::move(token_remote));
  ASSERT_TRUE(token);
  const storage::FileSystemURL& url = token->url();
  EXPECT_TRUE(url.origin().opaque());
  EXPECT_EQ(
      kDirectoryPathInfo.path.Append(base::FilePath::FromUTF8Unsafe(kTestName)),
      url.path());
  EXPECT_EQ(storage::kFileSystemTypeLocal, url.type());
  EXPECT_EQ(storage::kFileSystemTypeLocal, url.mount_type());
  EXPECT_EQ(HandleType::kFile, token->type());
  EXPECT_EQ(ask_grant_, token->GetReadGrant());
  EXPECT_EQ(ask_grant2_, token->GetWriteGrant());
}

TEST_P(FileSystemAccessManagerImplSerializeHandleInsideDirectoryTest,
       SerializeHandle_Native_DirectoryInsideDirectory) {
  const PathInfo kDirectoryPathInfo(dir_.GetPath().AppendASCII("foo"));
  const std::string kTestName = "test dir name";
  base::CreateDirectory(kDirectoryPathInfo.path);

  if (IsWriteBlocklistCheckEnabled()) {
    EXPECT_CALL(permission_context_,
                ConfirmSensitiveEntryAccess_(
                    kTestStorageKey.origin(),
                    PathInfo(kDirectoryPathInfo.path.AppendASCII(kTestName)),
                    FileSystemAccessPermissionContext::HandleType::kDirectory,
                    FileSystemAccessPermissionContext::AccessTrigger::
                        kProgrammaticWrite,
                    frame_id_, testing::_))
        .WillOnce(RunOnceCallback<5>(
            FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed));
  }

  mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle> directory_handle =
      GetHandleForDirectory(kDirectoryPathInfo);

  mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle> child_handle;
  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle>>
      future;
  directory_handle->GetDirectory(kTestName, /*create=*/true,
                                 future.GetCallback());
  blink::mojom::FileSystemAccessErrorPtr result;
  mojo::PendingRemote<blink::mojom::FileSystemAccessDirectoryHandle> handle;
  std::tie(result, handle) = future.Take();
  ASSERT_EQ(result->status, blink::mojom::FileSystemAccessStatus::kOk);
  child_handle.Bind(std::move(handle));
  ASSERT_TRUE(child_handle.is_bound());

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token_remote;
  child_handle->Transfer(token_remote.InitWithNewPipeAndPassReceiver());

  // Deserializing tokens should re-request grants, with correct user action.
  EXPECT_CALL(
      permission_context_,
      GetReadPermissionGrant(
          kTestStorageKey.origin(), kDirectoryPathInfo, HandleType::kDirectory,
          FileSystemAccessPermissionContext::AccessTrigger::kLoadFromStorage))
      .WillOnce(testing::Return(ask_grant_));
  EXPECT_CALL(
      permission_context_,
      GetWritePermissionGrant(
          kTestStorageKey.origin(), kDirectoryPathInfo, HandleType::kDirectory,
          FileSystemAccessPermissionContext::AccessTrigger::kLoadFromStorage))
      .WillOnce(testing::Return(ask_grant2_));

  FileSystemAccessTransferTokenImpl* token =
      SerializeAndDeserializeToken(std::move(token_remote));
  ASSERT_TRUE(token);
  const storage::FileSystemURL& url = token->url();
  EXPECT_TRUE(url.origin().opaque());
  EXPECT_EQ(kDirectoryPathInfo.path.AppendASCII(kTestName), url.path());
  EXPECT_EQ(storage::kFileSystemTypeLocal, url.type());
  EXPECT_EQ(storage::kFileSystemTypeLocal, url.mount_type());
  EXPECT_EQ(HandleType::kDirectory, token->type());
  EXPECT_EQ(ask_grant_, token->GetReadGrant());
  EXPECT_EQ(ask_grant2_, token->GetWriteGrant());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    FileSystemAccessManagerImplSerializeHandleInsideDirectoryTest,
    testing::Bool(),
    [](const testing::TestParamInfo<bool>& info) {
      return info.param ? "WriteBlocklistCheckEnabled"
                        : "WriteBlocklistCheckDisabled";
    });

TEST_F(FileSystemAccessManagerImplTest, SerializeHandle_ExternalFile) {
  const PathInfo kTestPathInfo(
      PathType::kExternal,
      base::FilePath::FromUTF8Unsafe(kTestMountPoint).AppendASCII("foo"));

  auto grant = base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
      FixedFileSystemAccessPermissionGrant::PermissionStatus::GRANTED,
      kTestPathInfo);

  // Expect calls to get grants when creating the initial handle.
  EXPECT_CALL(permission_context_,
              GetReadPermissionGrant(
                  kTestStorageKey.origin(), kTestPathInfo, HandleType::kFile,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(grant));
  EXPECT_CALL(permission_context_,
              GetWritePermissionGrant(
                  kTestStorageKey.origin(), kTestPathInfo, HandleType::kFile,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(grant));

  blink::mojom::FileSystemAccessEntryPtr entry =
      manager_->CreateFileEntryFromPath(
          binding_context_, kTestPathInfo,
          FileSystemAccessPermissionContext::AccessTrigger::kOpen,
          FileSystemAccessEntryFactory::SensitiveEntryReadCheck::kEnforce);
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> handle(
      std::move(entry->entry_handle->get_file()));

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token_remote;
  handle->Transfer(token_remote.InitWithNewPipeAndPassReceiver());

  // Deserializing tokens should re-request grants, with correct user action.
  EXPECT_CALL(
      permission_context_,
      GetReadPermissionGrant(
          kTestStorageKey.origin(), kTestPathInfo, HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kLoadFromStorage))
      .WillOnce(testing::Return(ask_grant_));
  EXPECT_CALL(
      permission_context_,
      GetWritePermissionGrant(
          kTestStorageKey.origin(), kTestPathInfo, HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kLoadFromStorage))
      .WillOnce(testing::Return(ask_grant2_));

  FileSystemAccessTransferTokenImpl* token =
      SerializeAndDeserializeToken(std::move(token_remote));
  ASSERT_TRUE(token);
  const storage::FileSystemURL& url = token->url();
  EXPECT_TRUE(url.origin().opaque());
  EXPECT_EQ(kTestPathInfo.path, url.virtual_path());
  EXPECT_EQ(storage::kFileSystemTypeExternal, url.mount_type());
  EXPECT_EQ(HandleType::kFile, token->type());
  EXPECT_EQ(ask_grant_, token->GetReadGrant());
  EXPECT_EQ(ask_grant2_, token->GetWriteGrant());
}

TEST_F(FileSystemAccessManagerImplTest,
       DeserializeHandle_NativeFile_OtherOrigin) {
  const PathInfo kTestPathInfo(dir_.GetPath().AppendASCII("foo"));
  const blink::StorageKey kOtherStorageKey =
      blink::StorageKey::CreateFromStringForTesting("https://other.example/");
  const FileSystemAccessManagerImpl::BindingContext other_binding_context = {
      kOtherStorageKey, GURL("https://other.example/"),
      GlobalRenderFrameHostId()};

  auto grant = base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
      FixedFileSystemAccessPermissionGrant::PermissionStatus::GRANTED,
      kTestPathInfo);

  EXPECT_CALL(permission_context_,
              GetReadPermissionGrant(
                  kOtherStorageKey.origin(), kTestPathInfo, HandleType::kFile,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(grant));
  EXPECT_CALL(permission_context_,
              GetWritePermissionGrant(
                  kOtherStorageKey.origin(), kTestPathInfo, HandleType::kFile,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(grant));

  blink::mojom::FileSystemAccessEntryPtr entry =
      manager_->CreateFileEntryFromPath(
          other_binding_context, kTestPathInfo,
          FileSystemAccessPermissionContext::AccessTrigger::kOpen,
          FileSystemAccessEntryFactory::SensitiveEntryReadCheck::kEnforce);
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> handle(
      std::move(entry->entry_handle->get_file()));

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token_remote;
  handle->Transfer(token_remote.InitWithNewPipeAndPassReceiver());

  base::test::TestFuture<std::vector<uint8_t>> serialize_future;
  manager_->SerializeHandle(
      kOtherStorageKey, std::move(token_remote),
      serialize_future.GetCallback<const std::vector<uint8_t>&>());
  std::vector<uint8_t> serialized = serialize_future.Take();
  ASSERT_THAT(serialized, testing::Not(testing::IsEmpty()));

  // Deserializing under `kTestStorageKey`, which has a different origin, must
  // drop the transfer token without requesting permission grants.
  EXPECT_CALL(permission_context_, GetReadPermissionGrant).Times(0);
  EXPECT_CALL(permission_context_, GetWritePermissionGrant).Times(0);

  manager_->DeserializeHandle(kTestStorageKey, serialized,
                              token_remote.InitWithNewPipeAndPassReceiver());
  base::test::TestFuture<FileSystemAccessTransferTokenImpl*> resolve_future;
  manager_->ResolveTransferToken(std::move(token_remote),
                                 resolve_future.GetCallback());
  EXPECT_EQ(resolve_future.Get(), nullptr);
}

TEST_F(FileSystemAccessManagerImplTest,
       DeserializeHandle_NativeDirectory_OtherOrigin) {
  const PathInfo kTestPathInfo(dir_.GetPath().AppendASCII("foobar"));
  const blink::StorageKey kOtherStorageKey =
      blink::StorageKey::CreateFromStringForTesting("https://other.example/");
  const FileSystemAccessManagerImpl::BindingContext other_binding_context = {
      kOtherStorageKey, GURL("https://other.example/"),
      GlobalRenderFrameHostId()};

  auto grant = base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
      FixedFileSystemAccessPermissionGrant::PermissionStatus::GRANTED,
      kTestPathInfo);

  EXPECT_CALL(
      permission_context_,
      GetReadPermissionGrant(
          kOtherStorageKey.origin(), kTestPathInfo, HandleType::kDirectory,
          FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(grant));
  EXPECT_CALL(
      permission_context_,
      GetWritePermissionGrant(
          kOtherStorageKey.origin(), kTestPathInfo, HandleType::kDirectory,
          FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(grant));

  blink::mojom::FileSystemAccessEntryPtr entry =
      manager_->CreateDirectoryEntryFromPath(
          other_binding_context, kTestPathInfo,
          FileSystemAccessPermissionContext::AccessTrigger::kOpen);
  mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle> handle(
      std::move(entry->entry_handle->get_directory()));

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token_remote;
  handle->Transfer(token_remote.InitWithNewPipeAndPassReceiver());

  base::test::TestFuture<std::vector<uint8_t>> serialize_future;
  manager_->SerializeHandle(
      kOtherStorageKey, std::move(token_remote),
      serialize_future.GetCallback<const std::vector<uint8_t>&>());
  std::vector<uint8_t> serialized = serialize_future.Take();
  ASSERT_THAT(serialized, testing::Not(testing::IsEmpty()));

  EXPECT_CALL(permission_context_, GetReadPermissionGrant).Times(0);
  EXPECT_CALL(permission_context_, GetWritePermissionGrant).Times(0);

  manager_->DeserializeHandle(kTestStorageKey, serialized,
                              token_remote.InitWithNewPipeAndPassReceiver());
  base::test::TestFuture<FileSystemAccessTransferTokenImpl*> resolve_future;
  manager_->ResolveTransferToken(std::move(token_remote),
                                 resolve_future.GetCallback());
  EXPECT_EQ(resolve_future.Get(), nullptr);
}

TEST_F(FileSystemAccessManagerImplTest,
       DeserializeHandle_ExternalFile_OtherOrigin) {
  const PathInfo kTestPathInfo(
      PathType::kExternal,
      base::FilePath::FromUTF8Unsafe(kTestMountPoint).AppendASCII("foo"));
  const blink::StorageKey kOtherStorageKey =
      blink::StorageKey::CreateFromStringForTesting("https://other.example/");
  const FileSystemAccessManagerImpl::BindingContext other_binding_context = {
      kOtherStorageKey, GURL("https://other.example/"),
      GlobalRenderFrameHostId()};

  auto grant = base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
      FixedFileSystemAccessPermissionGrant::PermissionStatus::GRANTED,
      kTestPathInfo);

  EXPECT_CALL(permission_context_,
              GetReadPermissionGrant(
                  kOtherStorageKey.origin(), kTestPathInfo, HandleType::kFile,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(grant));
  EXPECT_CALL(permission_context_,
              GetWritePermissionGrant(
                  kOtherStorageKey.origin(), kTestPathInfo, HandleType::kFile,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(grant));

  blink::mojom::FileSystemAccessEntryPtr entry =
      manager_->CreateFileEntryFromPath(
          other_binding_context, kTestPathInfo,
          FileSystemAccessPermissionContext::AccessTrigger::kOpen,
          FileSystemAccessEntryFactory::SensitiveEntryReadCheck::kEnforce);
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> handle(
      std::move(entry->entry_handle->get_file()));

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token_remote;
  handle->Transfer(token_remote.InitWithNewPipeAndPassReceiver());

  base::test::TestFuture<std::vector<uint8_t>> serialize_future;
  manager_->SerializeHandle(
      kOtherStorageKey, std::move(token_remote),
      serialize_future.GetCallback<const std::vector<uint8_t>&>());
  std::vector<uint8_t> serialized = serialize_future.Take();
  ASSERT_THAT(serialized, testing::Not(testing::IsEmpty()));

  EXPECT_CALL(permission_context_, GetReadPermissionGrant).Times(0);
  EXPECT_CALL(permission_context_, GetWritePermissionGrant).Times(0);

  manager_->DeserializeHandle(kTestStorageKey, serialized,
                              token_remote.InitWithNewPipeAndPassReceiver());
  base::test::TestFuture<FileSystemAccessTransferTokenImpl*> resolve_future;
  manager_->ResolveTransferToken(std::move(token_remote),
                                 resolve_future.GetCallback());
  EXPECT_EQ(resolve_future.Get(), nullptr);
}

// Regression test for crbug.com/588328253
TEST_F(FileSystemAccessManagerImplTest, DeserializeHandle_LegacyWithoutOrigin) {
  for (PathType path_type : {PathType::kLocal, PathType::kExternal}) {
    const PathInfo path_info(
        path_type, (path_type == PathType::kLocal
                        ? dir_.GetPath()
                        : base::FilePath::FromUTF8Unsafe(kTestMountPoint))
                       .AppendASCII("foo"));
    for (FileSystemAccessHandleData::HandleType handle_type :
         {FileSystemAccessHandleData::kFile,
          FileSystemAccessHandleData::kDirectory}) {
      SCOPED_TRACE(testing::Message()
                   << "path_type=" << static_cast<int>(path_type)
                   << ", handle_type=" << handle_type);
      FileSystemAccessHandleData data = MakeHandleData(
          handle_type, path_info.path, base::FilePath(), path_type);
      LocalFileData* file_data = path_type == PathType::kLocal
                                     ? data.mutable_local()
                                     : data.mutable_external();
      // Unset the origin to simulate an older serialization format.
      file_data->clear_origin();
      const HandleType expected_type =
          handle_type == FileSystemAccessHandleData::kFile
              ? HandleType::kFile
              : HandleType::kDirectory;
      EXPECT_CALL(permission_context_,
                  GetReadPermissionGrant(kTestStorageKey.origin(), path_info,
                                         expected_type,
                                         FileSystemAccessPermissionContext::
                                             AccessTrigger::kLoadFromStorage))
          .WillOnce(testing::Return(ask_grant_));
      EXPECT_CALL(permission_context_,
                  GetWritePermissionGrant(kTestStorageKey.origin(), path_info,
                                          expected_type,
                                          FileSystemAccessPermissionContext::
                                              AccessTrigger::kLoadFromStorage))
          .WillOnce(testing::Return(ask_grant2_));

      // The origin is set again when it comes through deserialization.
      FileSystemAccessTransferTokenImpl* token =
          DeserializeAndResolveToken(data);
      ASSERT_TRUE(token);
      EXPECT_EQ(token->origin(), kTestStorageKey.origin());
      EXPECT_EQ(token->type(), expected_type);
      EXPECT_EQ(token->url().virtual_path(), path_info.path);
      EXPECT_EQ(token->GetReadGrant(), ask_grant_);
      EXPECT_EQ(token->GetWriteGrant(), ask_grant2_);

      // Re-serializing a legacy handle binds it to its owning origin.
      mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> remote;
      token->Clone(remote.InitWithNewPipeAndPassReceiver());
      base::test::TestFuture<std::vector<uint8_t>> serialize_future;
      manager_->SerializeHandle(
          kTestStorageKey, std::move(remote),
          serialize_future.GetCallback<const std::vector<uint8_t>&>());
      const std::vector<uint8_t> serialized = serialize_future.Take();
      ASSERT_FALSE(serialized.empty());
      FileSystemAccessHandleData saved_data;
      ASSERT_TRUE(saved_data.ParseFromString(base::as_string_view(serialized)));
      const LocalFileData& saved_file_data = path_type == PathType::kLocal
                                                 ? saved_data.local()
                                                 : saved_data.external();
      EXPECT_TRUE(saved_file_data.has_origin());
      EXPECT_EQ(saved_file_data.origin(), kTestStorageKey.origin().Serialize());
    }
  }
}

TEST_F(FileSystemAccessManagerImplTest,
       DeserializeHandle_Native_InvalidOrigin) {
  const base::FilePath root_path = dir_.GetPath().AppendASCII("foo");
  const std::string invalid_origins[] = {
      "",
      "null",
      "about:blank",
      "https://example.com/",
      "https://other.example",
  };

  EXPECT_CALL(permission_context_, GetReadPermissionGrant).Times(0);
  EXPECT_CALL(permission_context_, GetWritePermissionGrant).Times(0);

  for (auto handle_type : {FileSystemAccessHandleData::kFile,
                           FileSystemAccessHandleData::kDirectory}) {
    for (const auto& invalid_origin : invalid_origins) {
      FileSystemAccessHandleData data;
      data.set_handle_type(handle_type);
      data.mutable_local()->set_root_path(SerializePathForTesting(root_path));
      data.mutable_local()->set_relative_path(
          SerializePathForTesting(base::FilePath()));
      data.mutable_local()->set_origin(invalid_origin);
      EXPECT_EQ(DeserializeAndResolveToken(data), nullptr) << invalid_origin;
    }
  }

  // Deserializing with an opaque `StorageKey` even if `origin` is "null".
  {
    FileSystemAccessHandleData data;
    data.set_handle_type(FileSystemAccessHandleData::kFile);
    data.mutable_local()->set_root_path(SerializePathForTesting(root_path));
    data.mutable_local()->set_relative_path(
        SerializePathForTesting(base::FilePath()));
    data.mutable_local()->set_origin(url::Origin().Serialize());

    std::string serialized_string;
    ASSERT_TRUE(data.SerializeToString(&serialized_string));
    std::vector<uint8_t> serialized(serialized_string.begin(),
                                    serialized_string.end());

    mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken>
        token_remote;
    manager_->DeserializeHandle(blink::StorageKey(), serialized,
                                token_remote.InitWithNewPipeAndPassReceiver());
    base::test::TestFuture<FileSystemAccessTransferTokenImpl*> resolve_future;
    manager_->ResolveTransferToken(std::move(token_remote),
                                   resolve_future.GetCallback());
    EXPECT_EQ(resolve_future.Get(), nullptr);
  }
}

TEST_F(FileSystemAccessManagerImplTest,
       DeserializeHandle_Native_InvalidRelativePath) {
  const base::FilePath root_path = dir_.GetPath().AppendASCII("foo");
  const base::FilePath invalid_relative_paths[] = {
      base::FilePath(FILE_PATH_LITERAL("..")),
      base::FilePath(FILE_PATH_LITERAL("../bar")),
      base::FilePath(FILE_PATH_LITERAL("../other_dir")),
      base::FilePath(FILE_PATH_LITERAL("sub/../../bar")),
      base::FilePath(FILE_PATH_LITERAL(".")),
      base::FilePath(FILE_PATH_LITERAL("./bar")),
      base::FilePath(FILE_PATH_LITERAL("evil.lnk")),
      base::FilePath(FILE_PATH_LITERAL("evil.lnk/child.txt")),
      dir_.GetPath().AppendASCII("bar"),
#if BUILDFLAG(IS_WIN)
      base::FilePath(FILE_PATH_LITERAL("C:bar")),
      base::FilePath(FILE_PATH_LITERAL("\\bar")),
#endif
  };

  EXPECT_CALL(permission_context_, ConfirmSensitiveEntryAccess_).Times(0);
  EXPECT_CALL(permission_context_, GetReadPermissionGrant).Times(0);
  EXPECT_CALL(permission_context_, GetWritePermissionGrant).Times(0);

  for (auto handle_type : {FileSystemAccessHandleData::kFile,
                           FileSystemAccessHandleData::kDirectory}) {
    for (const auto& relative_path : invalid_relative_paths) {
      EXPECT_FALSE(DeserializeAndResolveToken(
          MakeHandleData(handle_type, root_path, relative_path)))
          << relative_path;
    }
  }
}

TEST_F(FileSystemAccessManagerImplTest,
       DeserializeHandle_Native_SensitiveEntryBlocked) {
  using SensitiveEntryResult =
      FileSystemAccessPermissionContext::SensitiveEntryResult;
  const PathInfo kSensitiveRoot(dir_.GetPath().AppendASCII("sensitive"));
  EXPECT_CALL(permission_context_, GetReadPermissionGrant).Times(0);
  EXPECT_CALL(permission_context_, GetWritePermissionGrant).Times(0);

  for (const base::FilePath& rel_path :
       {base::FilePath(), base::FilePath(FILE_PATH_LITERAL("child.txt"))}) {
    ExpectDeserializeSensitiveEntryCheck(kSensitiveRoot, HandleType::kDirectory,
                                         SensitiveEntryResult::kAbort);
    EXPECT_FALSE(DeserializeAndResolveToken(
        MakeHandleData(rel_path.empty() ? FileSystemAccessHandleData::kDirectory
                                        : FileSystemAccessHandleData::kFile,
                       kSensitiveRoot.path, rel_path)));
  }

  const PathInfo kAllowedRoot(dir_.GetPath().AppendASCII("allowed"));
  const PathInfo kBlockedChild(kAllowedRoot.path.AppendASCII("secret"));
  for (auto [proto_type, expected_type] :
       {std::pair{FileSystemAccessHandleData::kFile, HandleType::kFile},
        std::pair{FileSystemAccessHandleData::kDirectory,
                  HandleType::kDirectory}}) {
    ExpectDeserializeSensitiveEntryCheck(kAllowedRoot, HandleType::kDirectory,
                                         SensitiveEntryResult::kAllowed);
    ExpectDeserializeSensitiveEntryCheck(kBlockedChild, expected_type,
                                         SensitiveEntryResult::kAbort);
    EXPECT_FALSE(DeserializeAndResolveToken(
        MakeHandleData(proto_type, kAllowedRoot.path,
                       base::FilePath(FILE_PATH_LITERAL("secret")))));
  }
}

TEST_F(FileSystemAccessManagerImplTest,
       DeserializeHandle_External_SensitiveEntryCheck) {
  using SensitiveEntryResult =
      FileSystemAccessPermissionContext::SensitiveEntryResult;
  const base::FilePath kExtRoot =
      base::FilePath::FromUTF8Unsafe(kTestMountPoint).AppendASCII("allowed");
  const PathInfo kExtPermissionRoot(PathType::kExternal, kExtRoot);
  const PathInfo kLocalRoot(dir_.GetPath().AppendASCII("allowed"));
  const PathInfo kLocalChild(kLocalRoot.path.AppendASCII("child.txt"));

  ExpectDeserializeSensitiveEntryCheck(kLocalRoot, HandleType::kDirectory,
                                       SensitiveEntryResult::kAbort);
  EXPECT_CALL(permission_context_, GetReadPermissionGrant).Times(0);
  EXPECT_CALL(permission_context_, GetWritePermissionGrant).Times(0);
  EXPECT_FALSE(DeserializeAndResolveToken(
      MakeHandleData(FileSystemAccessHandleData::kDirectory, kExtRoot,
                     base::FilePath(), PathType::kExternal)));

  ExpectDeserializeSensitiveEntryCheck(kLocalRoot, HandleType::kDirectory,
                                       SensitiveEntryResult::kAllowed);
  ExpectDeserializeSensitiveEntryCheck(kLocalChild, HandleType::kFile,
                                       SensitiveEntryResult::kAllowed);
  ExpectGetReadPermissionGrant(
      kExtPermissionRoot,
      FileSystemAccessPermissionContext::AccessTrigger::kLoadFromStorage,
      HandleType::kDirectory);
  ExpectGetWritePermissionGrant(
      kExtPermissionRoot,
      FileSystemAccessPermissionContext::AccessTrigger::kLoadFromStorage,
      HandleType::kDirectory);

  FileSystemAccessTransferTokenImpl* token =
      DeserializeAndResolveToken(MakeHandleData(
          FileSystemAccessHandleData::kFile, kExtRoot,
          base::FilePath(FILE_PATH_LITERAL("child.txt")), PathType::kExternal));
  ASSERT_TRUE(token);
  EXPECT_EQ(storage::kFileSystemTypeExternal, token->url().mount_type());
}

TEST_F(FileSystemAccessManagerImplTest,
       DeserializeHandle_Native_BlocklistCheckDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kFileSystemAccessDeserializeBlocklistCheck);

  const PathInfo kTestPathInfo(dir_.GetPath().AppendASCII("foobar"));
  EXPECT_CALL(permission_context_, ConfirmSensitiveEntryAccess_).Times(0);
  ExpectGetReadPermissionGrant(
      kTestPathInfo,
      FileSystemAccessPermissionContext::AccessTrigger::kLoadFromStorage,
      HandleType::kDirectory);
  ExpectGetWritePermissionGrant(
      kTestPathInfo,
      FileSystemAccessPermissionContext::AccessTrigger::kLoadFromStorage,
      HandleType::kDirectory);

  ASSERT_TRUE(DeserializeAndResolveToken(MakeHandleData(
      FileSystemAccessHandleData::kDirectory, kTestPathInfo.path)));

  // Unsafe `relative_path` components are still rejected unconditionally.
  EXPECT_FALSE(DeserializeAndResolveToken(
      MakeHandleData(FileSystemAccessHandleData::kFile, kTestPathInfo.path,
                     base::FilePath(FILE_PATH_LITERAL("evil.lnk")))));
}

TEST_F(FileSystemAccessManagerImplTest,
       DeserializeHandle_Native_InvalidRootPath) {
  const base::FilePath invalid_root_paths[] = {
      base::FilePath(),
      dir_.GetPath().AppendASCII("foo").Append(FILE_PATH_LITERAL("../bar")),
      dir_.GetPath().Append(FILE_PATH_LITERAL(".")),
      dir_.GetPath().Append(FILE_PATH_LITERAL("./foo")),
      base::FilePath(FILE_PATH_LITERAL(".")),
      base::FilePath(FILE_PATH_LITERAL("./foo")),
      base::FilePath(FILE_PATH_LITERAL("relative/root")),
#if BUILDFLAG(IS_POSIX)
      base::FilePath(FILE_PATH_LITERAL("/.")),
#elif BUILDFLAG(IS_WIN)
      base::FilePath(FILE_PATH_LITERAL("C:\\.")),
#endif
#if BUILDFLAG(IS_ANDROID)
      base::FilePath("content://authority/tree/foo/."),
#endif
  };
  const base::FilePath relative_paths[] = {
      base::FilePath(),
      base::FilePath(FILE_PATH_LITERAL("child")),
  };

  EXPECT_CALL(permission_context_, GetReadPermissionGrant).Times(0);
  EXPECT_CALL(permission_context_, GetWritePermissionGrant).Times(0);

  for (auto handle_type : {FileSystemAccessHandleData::kFile,
                           FileSystemAccessHandleData::kDirectory}) {
    for (const auto& root_path : invalid_root_paths) {
      for (const auto& relative_path : relative_paths) {
        FileSystemAccessHandleData data;
        data.set_handle_type(handle_type);
        data.mutable_local()->set_root_path(SerializePathForTesting(root_path));
        data.mutable_local()->set_relative_path(
            SerializePathForTesting(relative_path));
        data.mutable_local()->set_origin(kTestStorageKey.origin().Serialize());
        EXPECT_FALSE(DeserializeAndResolveToken(data))
            << root_path << " / " << relative_path;
      }
    }
  }
}

TEST_F(FileSystemAccessManagerImplTest,
       DeserializeHandle_External_InvalidPaths) {
  EXPECT_CALL(permission_context_, GetReadPermissionGrant).Times(0);
  EXPECT_CALL(permission_context_, GetWritePermissionGrant).Times(0);

  {
    FileSystemAccessHandleData data;
    data.set_handle_type(FileSystemAccessHandleData::kFile);
    data.mutable_external()->set_root_path(SerializePathForTesting(
        base::FilePath::FromUTF8Unsafe(kTestMountPoint).AppendASCII("foo")));
    data.mutable_external()->set_relative_path(
        SerializePathForTesting(base::FilePath(FILE_PATH_LITERAL("../bar"))));
    data.mutable_external()->set_origin(kTestStorageKey.origin().Serialize());
    EXPECT_FALSE(DeserializeAndResolveToken(data));
  }

  const base::FilePath invalid_external_root_paths[] = {
      base::FilePath::FromUTF8Unsafe(kTestMountPoint)
          .Append(FILE_PATH_LITERAL("../foo")),
      base::FilePath(FILE_PATH_LITERAL(".")),
      base::FilePath::FromUTF8Unsafe(base::StrCat({"./", kTestMountPoint})),
      base::FilePath::FromUTF8Unsafe(
          base::StrCat({"./", kTestMountPoint, "/foo"})),
      base::FilePath::FromUTF8Unsafe(kTestMountPoint)
          .Append(FILE_PATH_LITERAL(".")),
      base::FilePath::FromUTF8Unsafe(kTestMountPoint)
          .Append(FILE_PATH_LITERAL("./foo")),
  };
  for (const auto& root_path : invalid_external_root_paths) {
    FileSystemAccessHandleData data;
    data.set_handle_type(FileSystemAccessHandleData::kFile);
    data.mutable_external()->set_root_path(SerializePathForTesting(root_path));
    data.mutable_external()->set_relative_path(
        SerializePathForTesting(base::FilePath()));
    data.mutable_external()->set_origin(kTestStorageKey.origin().Serialize());
    EXPECT_FALSE(DeserializeAndResolveToken(data)) << root_path;
  }

  // Unregistered external mounts produce an invalid `root` URL. Without the
  // `root.is_valid()` check, `CreateCrackedFileSystemURL` on
  // `kFileSystemTypeUnknown` returns a URL with `is_valid() == true`.
  {
    FileSystemAccessHandleData data;
    data.set_handle_type(FileSystemAccessHandleData::kFile);
    data.mutable_external()->set_root_path(SerializePathForTesting(
        base::FilePath::FromUTF8Unsafe("unregistered_mount")
            .AppendASCII("foo")));
    data.mutable_external()->set_relative_path(
        SerializePathForTesting(base::FilePath()));
    data.mutable_external()->set_origin(kTestStorageKey.origin().Serialize());
    EXPECT_FALSE(DeserializeAndResolveToken(data));
  }

#if BUILDFLAG(IS_WIN)
  // A bare drive letter passes `IsValidRootPath` for `kExternal`, but
  // `FilePath::BaseName()` strips the drive letter and returns an empty string.
  {
    FileSystemAccessHandleData data;
    data.set_handle_type(FileSystemAccessHandleData::kDirectory);
    data.mutable_external()->set_root_path(
        SerializePathForTesting(base::FilePath(FILE_PATH_LITERAL("C:"))));
    data.mutable_external()->set_relative_path(
        SerializePathForTesting(base::FilePath()));
    data.mutable_external()->set_origin(kTestStorageKey.origin().Serialize());
    EXPECT_FALSE(DeserializeAndResolveToken(data));
  }
#endif
}

TEST_F(FileSystemAccessManagerImplTest,
       DeserializeHandle_Sandboxed_InvalidData) {
  // `CreateCrackedFileSystemURL` for `kFileSystemTypeTemporary` does not reject
  // `..` or `.` segments, so `DeserializeHandle` must reject them directly.
  const base::FilePath invalid_virtual_paths[] = {
      base::FilePath(FILE_PATH_LITERAL("../bar")),
      base::FilePath(FILE_PATH_LITERAL(".")),
      base::FilePath(FILE_PATH_LITERAL("./bar")),
      base::FilePath(FILE_PATH_LITERAL("a/./b")),
  };
  for (const auto& virtual_path : invalid_virtual_paths) {
    FileSystemAccessHandleData data;
    data.set_handle_type(FileSystemAccessHandleData::kFile);
    data.mutable_sandboxed()->set_virtual_path(
        SerializePathForTesting(virtual_path));
    EXPECT_FALSE(DeserializeAndResolveToken(data)) << virtual_path;
  }

  {
    FileSystemAccessHandleData data;
    data.set_handle_type(FileSystemAccessHandleData::kFile);
    EXPECT_FALSE(DeserializeAndResolveToken(data));
  }
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(FileSystemAccessManagerImplTest,
       SerializeHandle_AndroidContentUri_FileInsideDirectory) {
  const base::FilePath kRootTreeUri("content://authority/tree/foo");
  const base::FilePath kChildDocUri(
      "content://authority/tree/foo/document/doc%3Abar");
  const PathInfo kRootPathInfo(kRootTreeUri, "foo_dir");

  auto grant = base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
      FixedFileSystemAccessPermissionGrant::PermissionStatus::GRANTED,
      kRootPathInfo);
  storage::FileSystemURL child_url =
      file_system_context_->CreateCrackedFileSystemURL(
          blink::StorageKey(), storage::kFileSystemTypeLocal, kChildDocUri);
  FileSystemAccessFileHandleImpl file(manager_.get(), binding_context_,
                                      child_url, "bar", {grant, grant});
  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token_remote;
  manager_->CreateTransferToken(file,
                                token_remote.InitWithNewPipeAndPassReceiver());

  EXPECT_CALL(
      permission_context_,
      GetReadPermissionGrant(
          kTestStorageKey.origin(), kRootPathInfo, HandleType::kDirectory,
          FileSystemAccessPermissionContext::AccessTrigger::kLoadFromStorage))
      .WillOnce(testing::Return(ask_grant_));
  EXPECT_CALL(
      permission_context_,
      GetWritePermissionGrant(
          kTestStorageKey.origin(), kRootPathInfo, HandleType::kDirectory,
          FileSystemAccessPermissionContext::AccessTrigger::kLoadFromStorage))
      .WillOnce(testing::Return(ask_grant2_));

  FileSystemAccessTransferTokenImpl* token =
      SerializeAndDeserializeToken(std::move(token_remote));
  ASSERT_TRUE(token);
  EXPECT_EQ(kChildDocUri, token->url().path());
  EXPECT_EQ(HandleType::kFile, token->type());
  EXPECT_EQ(ask_grant_, token->GetReadGrant());
  EXPECT_EQ(ask_grant2_, token->GetWriteGrant());
}
#endif

// FileSystemAccessManager should successfully resolve a
// FileSystemAccessDataTransferToken representing a file in the user's file
// system into a valid Remote<blink::mojom::FileSystemAccessFileHandle>, given
// that the PID is valid.
TEST_F(FileSystemAccessManagerImplTest,
       GetEntryFromDataTransferToken_File_ValidPID) {
  // Create a file and write some text into it.
  const base::FilePath file_path = dir_.GetPath().AppendASCII("mr_file");
  const std::string file_contents = "Deleted code is debugged code.";
  ASSERT_TRUE(base::WriteFile(file_path, file_contents));

  GetEntryFromDataTransferTokenFileTest(PathInfo(file_path), file_contents);
}

// FileSystemAccessManager should successfully resolve a
// FileSystemAccessDataTransferToken representing a
// FileSystemAccessDirectoryEntry into a valid
// Remote<blink::mojom::FileSystemAccessDirectoryHandle>, given that the PID is
// valid.
TEST_F(FileSystemAccessManagerImplTest,
       GetEntryFromDataTransferToken_Directory_ValidPID) {
  // Create a directory and create a FileSystemAccessDataTransferToken
  // representing the new directory.
  const base::FilePath dir_path = dir_.GetPath().AppendASCII("mr_dir");
  ASSERT_TRUE(base::CreateDirectory(dir_path));
  const std::string child_dir_name = "child_dir";
  ASSERT_TRUE(base::CreateDirectory(dir_path.AppendASCII(child_dir_name)));

  GetEntryFromDataTransferTokenDirectoryTest(PathInfo(dir_path),
                                             child_dir_name);
}

// FileSystemAccessManager should successfully resolve a
// FileSystemAccessDataTransferToken representing a file in the user's file
// system into a valid Remote<blink::mojom::FileSystemAccessFileHandle>, given
// that the PID is valid.
TEST_F(FileSystemAccessManagerImplTest,
       GetEntryFromDataTransferToken_File_ExternalPath) {
  // Create a file and write some text into it.
  const base::FilePath file_path = dir_.GetPath().AppendASCII("mr_file");
  const std::string file_contents = "Deleted code is debugged code.";
  ASSERT_TRUE(base::WriteFile(file_path, file_contents));

  const base::FilePath virtual_file_path =
      base::FilePath::FromUTF8Unsafe(kTestMountPoint)
          .Append(file_path.BaseName());

  GetEntryFromDataTransferTokenFileTest(
      PathInfo(PathType::kExternal, virtual_file_path), file_contents);
}

// FileSystemAccessManager should successfully resolve a
// FileSystemAccessDataTransferToken representing a
// FileSystemAccessDirectoryEntry into a valid
// Remote<blink::mojom::FileSystemAccessDirectoryHandle>, given that the PID is
// valid.
TEST_F(FileSystemAccessManagerImplTest,
       GetEntryFromDataTransferToken_Directory_ExternalPath) {
  // Create a directory and create a FileSystemAccessDataTransferToken
  // representing the new directory.
  const base::FilePath dir_path = dir_.GetPath().AppendASCII("mr_dir");
  ASSERT_TRUE(base::CreateDirectory(dir_path));
  const std::string child_dir_name = "child_dir";
  ASSERT_TRUE(base::CreateDirectory(dir_path.AppendASCII(child_dir_name)));

  const base::FilePath virtual_dir_path =
      base::FilePath::FromUTF8Unsafe(kTestMountPoint)
          .Append(dir_path.BaseName());

  GetEntryFromDataTransferTokenDirectoryTest(
      PathInfo(PathType::kExternal, virtual_dir_path), child_dir_name);
}

// FileSystemAccessManager should refuse to resolve a
// FileSystemAccessDataTransferToken representing a file on the user's file
// system if the PID of the redeeming process doesn't match the one assigned at
// creation.
TEST_F(FileSystemAccessManagerImplTest,
       GetEntryFromDataTransferToken_File_InvalidPID) {
  base::FilePath file_path = dir_.GetPath().AppendASCII("mr_file");
  ASSERT_TRUE(base::CreateTemporaryFile(&file_path));

  // Create a FileSystemAccessDataTransferToken with a PID different than the
  // process attempting to redeem to the token.
  mojo::PendingRemote<blink::mojom::FileSystemAccessDataTransferToken>
      token_remote;
  manager_->CreateFileSystemAccessDataTransferToken(
      PathInfo(file_path),
      /*renderer_id=*/binding_context_.process_id() - 1,
      token_remote.InitWithNewPipeAndPassReceiver());

  // Try to redeem the FileSystemAccessDataTransferToken for a
  // FileSystemAccessFileHandle, expecting `bad_message_observer` to intercept
  // a bad message callback.
  mojo::test::BadMessageObserver bad_message_observer;
  manager_remote_->GetEntryFromDataTransferToken(std::move(token_remote),
                                                 base::DoNothing());
  EXPECT_EQ("Invalid renderer ID.", bad_message_observer.WaitForBadMessage());
}

// FileSystemAccessManager should refuse to resolve a
// FileSystemAccessDataTransferToken representing a directory on the user's file
// system if the PID of the redeeming process doesn't match the one assigned at
// creation.
TEST_F(FileSystemAccessManagerImplTest,
       GetEntryFromDataTransferToken_Directory_InvalidPID) {
  const base::FilePath& kDirPath = dir_.GetPath().AppendASCII("mr_directory");
  ASSERT_TRUE(base::CreateDirectory(kDirPath));

  // Create a FileSystemAccessDataTransferToken with an PID different than the
  // process attempting to redeem to the token.
  mojo::PendingRemote<blink::mojom::FileSystemAccessDataTransferToken>
      token_remote;
  manager_->CreateFileSystemAccessDataTransferToken(
      PathInfo(kDirPath),
      /*renderer_id=*/binding_context_.process_id() - 1,
      token_remote.InitWithNewPipeAndPassReceiver());

  // Try to redeem the FileSystemAccessDataTransferToken for a
  // FileSystemAccessFileHandle, expecting `bad_message_observer` to intercept
  // a bad message callback.
  mojo::test::BadMessageObserver bad_message_observer;
  manager_remote_->GetEntryFromDataTransferToken(std::move(token_remote),
                                                 base::DoNothing());
  EXPECT_EQ("Invalid renderer ID.", bad_message_observer.WaitForBadMessage());
}

TEST_F(FileSystemAccessManagerImplTest,
       GetEntryFromDataTransferToken_File_NoSensitiveAccessCheck) {
  PathInfo file_info(dir_.GetPath().AppendASCII("mr_file"));
  const std::string file_contents = "Deleted code is debugged code.";
  ASSERT_TRUE(base::WriteFile(file_info.path, file_contents));

  mojo::PendingRemote<blink::mojom::FileSystemAccessDataTransferToken>
      token_remote;
  manager_->CreateFileSystemAccessDataTransferToken(
      file_info, binding_context_.process_id(),
      token_remote.InitWithNewPipeAndPassReceiver());

  EXPECT_CALL(permission_context_,
              ConfirmSensitiveEntryAccess_(testing::_, testing::_, testing::_,
                                           testing::_, testing::_, testing::_))
      .Times(0);

  // Expect permission requests when the token is sent to be redeemed.
  EXPECT_CALL(
      permission_context_,
      GetReadPermissionGrant(
          kTestStorageKey.origin(), file_info, HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kDragAndDrop))
      .WillOnce(testing::Return(allow_grant_));

  EXPECT_CALL(
      permission_context_,
      GetWritePermissionGrant(
          kTestStorageKey.origin(), file_info, HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kDragAndDrop))
      .WillOnce(testing::Return(allow_grant_));

  // Attempt to resolve `token_remote` and store the resulting
  // FileSystemAccessFileHandle in `file_remote`.
  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         blink::mojom::FileSystemAccessEntryPtr>
      get_entry_future;
  manager_remote_->GetEntryFromDataTransferToken(
      std::move(token_remote), get_entry_future.GetCallback());
  DCHECK_EQ(get_entry_future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kOk);
  auto file_system_access_entry = std::get<1>(get_entry_future.Take());
  testing::Mock::VerifyAndClearExpectations(&permission_context_);

  EXPECT_FALSE(file_system_access_entry.is_null());
  ASSERT_TRUE(file_system_access_entry->entry_handle->is_file());
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> file_handle(
      std::move(file_system_access_entry->entry_handle->get_file()));

  // Check to see if the resulting FileSystemAccessFileHandle can read the
  // contents of the file at `file_path`. Single-file drag-and-drop handles
  // skip the sensitive entry access check both at token redemption and on
  // `AsBlob()`.
  EXPECT_CALL(permission_context_, ConfirmSensitiveEntryAccess_).Times(0);
  EXPECT_EQ(ReadStringFromFileRemote(std::move(file_handle)), file_contents);
}

TEST_F(FileSystemAccessManagerImplTest,
       GetEntryFromDataTransferToken_File_ReadAllowedWhenBlocklisted) {
  base::FilePath file_path = dir_.GetPath().AppendASCII("dropped_file.txt");
  const std::string file_contents = "Dropped from temp dir.";
  ASSERT_TRUE(base::WriteFile(file_path, file_contents));
  const PathInfo file_info(file_path);

  mojo::PendingRemote<blink::mojom::FileSystemAccessDataTransferToken>
      token_remote;
  manager_->CreateFileSystemAccessDataTransferToken(
      file_info, binding_context_.process_id(),
      token_remote.InitWithNewPipeAndPassReceiver());

  EXPECT_CALL(
      permission_context_,
      GetReadPermissionGrant(
          kTestStorageKey.origin(), file_info, HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kDragAndDrop))
      .WillOnce(testing::Return(allow_grant_));
  EXPECT_CALL(
      permission_context_,
      GetWritePermissionGrant(
          kTestStorageKey.origin(), file_info, HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kDragAndDrop))
      .WillOnce(testing::Return(allow_grant_));

  // Simulate the path being on the sensitive-entry blocklist: any read-time
  // blocklist check would abort. Single-file drag-and-drop reads must skip it.
  ON_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          testing::_, testing::_, testing::_,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticRead,
          testing::_, testing::_))
      .WillByDefault(RunOnceCallback<5>(
          FileSystemAccessPermissionContext::SensitiveEntryResult::kAbort));
  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          testing::_, testing::_, testing::_,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticRead,
          testing::_, testing::_))
      .Times(0);

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         blink::mojom::FileSystemAccessEntryPtr>
      get_entry_future;
  manager_remote_->GetEntryFromDataTransferToken(
      std::move(token_remote), get_entry_future.GetCallback());
  ASSERT_EQ(get_entry_future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kOk);
  auto file_system_access_entry = std::get<1>(get_entry_future.Take());
  ASSERT_FALSE(file_system_access_entry.is_null());
  ASSERT_TRUE(file_system_access_entry->entry_handle->is_file());
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> file_handle(
      std::move(file_system_access_entry->entry_handle->get_file()));

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         base::File::Info, blink::mojom::SerializedBlobPtr>
      as_blob_future;
  file_handle->AsBlob(
      as_blob_future.GetCallback<blink::mojom::FileSystemAccessErrorPtr,
                                 const base::File::Info&,
                                 blink::mojom::SerializedBlobPtr>());
  EXPECT_EQ(as_blob_future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kOk);
  EXPECT_FALSE(as_blob_future.Get<2>().is_null());

  // Writes on the same handle must still consult the blocklist and fail when
  // aborted.
  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          kTestStorageKey.origin(), file_info, HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticWrite,
          frame_id_, testing::_))
      .WillOnce(RunOnceCallback<5>(
          FileSystemAccessPermissionContext::SensitiveEntryResult::kAbort));

  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
      writer_future;
  file_handle->CreateFileWriter(
      /*keep_existing_data=*/false, /*auto_close=*/false,
      blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
      writer_future.GetCallback());
  EXPECT_EQ(writer_future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kSecurityError);
}

TEST_F(FileSystemAccessManagerImplTest,
       CreateFileEntryFromPath_SkipReadBlocklistCheck) {
  base::FilePath file_path = dir_.GetPath().AppendASCII("launched_file.txt");
  const std::string file_contents = "Opened via file handler.";
  ASSERT_TRUE(base::WriteFile(file_path, file_contents));
  const PathInfo file_info(file_path);

  EXPECT_CALL(permission_context_,
              GetReadPermissionGrant(
                  kTestStorageKey.origin(), file_info, HandleType::kFile,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(allow_grant_));
  EXPECT_CALL(permission_context_,
              GetWritePermissionGrant(
                  kTestStorageKey.origin(), file_info, HandleType::kFile,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(allow_grant_));

  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          testing::_, testing::_, testing::_,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticRead,
          testing::_, testing::_))
      .Times(0);

  blink::mojom::FileSystemAccessEntryPtr entry =
      manager_->CreateFileEntryFromPath(
          binding_context_, file_info,
          FileSystemAccessPermissionContext::AccessTrigger::kOpen,
          FileSystemAccessEntryFactory::SensitiveEntryReadCheck::kSkip);
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> handle(
      std::move(entry->entry_handle->get_file()));

  // Reading the launched handle directly skips the read blocklist check.
  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         base::File::Info, blink::mojom::SerializedBlobPtr>
      as_blob_future;
  handle->AsBlob(
      as_blob_future.GetCallback<blink::mojom::FileSystemAccessErrorPtr,
                                 const base::File::Info&,
                                 blink::mojom::SerializedBlobPtr>());
  EXPECT_EQ(as_blob_future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kOk);
  EXPECT_FALSE(as_blob_future.Get<2>().is_null());

  // Transferring the handle within the same origin preserves the exemption.
  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token_remote;
  handle->Transfer(token_remote.InitWithNewPipeAndPassReceiver());
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> transferred_handle;
  manager_remote_->GetFileHandleFromToken(
      std::move(token_remote), transferred_handle.BindNewPipeAndPassReceiver());
  EXPECT_EQ(ReadStringFromFileRemote(std::move(transferred_handle)),
            file_contents);

  // Writes on the launched handle still enforce the sensitive-entry blocklist.
  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          kTestStorageKey.origin(), file_info, HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticWrite,
          frame_id_, testing::_))
      .WillOnce(RunOnceCallback<5>(
          FileSystemAccessPermissionContext::SensitiveEntryResult::kAbort));
  base::test::TestFuture<
      blink::mojom::FileSystemAccessErrorPtr,
      mojo::PendingRemote<blink::mojom::FileSystemAccessFileWriter>>
      writer_future;
  handle->CreateFileWriter(
      /*keep_existing_data=*/false, /*auto_close=*/false,
      blink::mojom::FileSystemAccessWritableFileStreamLockMode::kSiloed,
      writer_future.GetCallback());
  EXPECT_EQ(writer_future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kSecurityError);
}

TEST_F(FileSystemAccessManagerImplTest,
       CreateFileEntryFromPath_EnforceReadBlocklistCheck) {
  base::FilePath file_path = dir_.GetPath().AppendASCII("picked_file.txt");
  ASSERT_TRUE(base::WriteFile(file_path, "Picked via file picker."));
  const PathInfo file_info(file_path);

  EXPECT_CALL(permission_context_,
              GetReadPermissionGrant(
                  kTestStorageKey.origin(), file_info, HandleType::kFile,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(allow_grant_));
  EXPECT_CALL(permission_context_,
              GetWritePermissionGrant(
                  kTestStorageKey.origin(), file_info, HandleType::kFile,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(allow_grant_));

  blink::mojom::FileSystemAccessEntryPtr entry =
      manager_->CreateFileEntryFromPath(
          binding_context_, file_info,
          FileSystemAccessPermissionContext::AccessTrigger::kOpen,
          FileSystemAccessEntryFactory::SensitiveEntryReadCheck::kEnforce);
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> handle(
      std::move(entry->entry_handle->get_file()));

  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          kTestStorageKey.origin(), file_info, HandleType::kFile,
          FileSystemAccessPermissionContext::AccessTrigger::kProgrammaticRead,
          frame_id_, testing::_))
      .WillOnce(RunOnceCallback<5>(
          FileSystemAccessPermissionContext::SensitiveEntryResult::kAbort));

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         base::File::Info, blink::mojom::SerializedBlobPtr>
      as_blob_future;
  handle->AsBlob(
      as_blob_future.GetCallback<blink::mojom::FileSystemAccessErrorPtr,
                                 const base::File::Info&,
                                 blink::mojom::SerializedBlobPtr>());
  EXPECT_EQ(as_blob_future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kSecurityError);
  EXPECT_TRUE(as_blob_future.Get<2>().is_null());
}

TEST_F(FileSystemAccessManagerImplTest,
       GetEntryFromDataTransferToken_Directory_SensitivePath) {
  const PathInfo kDirPathInfo(dir_.GetPath().AppendASCII("mr_directory"));
  ASSERT_TRUE(base::CreateDirectory(kDirPathInfo.path));

  mojo::PendingRemote<blink::mojom::FileSystemAccessDataTransferToken>
      token_remote;
  manager_->CreateFileSystemAccessDataTransferToken(
      kDirPathInfo, binding_context_.process_id(),
      token_remote.InitWithNewPipeAndPassReceiver());

  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          kTestStorageKey.origin(), kDirPathInfo,
          FileSystemAccessPermissionContext::HandleType::kDirectory,
          FileSystemAccessPermissionContext::AccessTrigger::kDragAndDrop,
          frame_id_, testing::_))
      .WillOnce(RunOnceCallback<5>(
          FileSystemAccessPermissionContext::SensitiveEntryResult::kAbort));

  // Attempt to resolve `token_remote` should abort.
  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         blink::mojom::FileSystemAccessEntryPtr>
      get_entry_future;
  manager_remote_->GetEntryFromDataTransferToken(
      std::move(token_remote), get_entry_future.GetCallback());
  DCHECK_EQ(get_entry_future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kOperationAborted);
  auto file_system_access_entry = std::get<1>(get_entry_future.Take());
  EXPECT_TRUE(file_system_access_entry.is_null());
}

// FileSystemAccessManager should refuse to resolve a
// FileSystemAccessDataTransferToken if the value of the token was not
// recognized by the FileSystemAccessManager.
TEST_F(FileSystemAccessManagerImplTest,
       GetEntryFromDataTransferToken_UnrecognizedToken) {
  const base::FilePath& kDirPath = dir_.GetPath().AppendASCII("mr_directory");
  ASSERT_TRUE(base::CreateDirectory(kDirPath));

  // Create a FileSystemAccessDataTransferToken without registering it to the
  // FileSystemAccessManager.
  mojo::PendingRemote<blink::mojom::FileSystemAccessDataTransferToken>
      token_remote;
  auto drag_drop_token_impl =
      std::make_unique<FileSystemAccessDataTransferTokenImpl>(
          manager_.get(), PathInfo(kDirPath), binding_context_.process_id(),
          token_remote.InitWithNewPipeAndPassReceiver());

  // Try to redeem the FileSystemAccessDataTransferToken for a
  // FileSystemAccessFileHandle, expecting `bad_message_observer` to intercept
  // a bad message callback.
  mojo::test::BadMessageObserver bad_message_observer;
  manager_remote_->GetEntryFromDataTransferToken(std::move(token_remote),
                                                 base::DoNothing());
  EXPECT_EQ("Unrecognized drag drop token.",
            bad_message_observer.WaitForBadMessage());
}

TEST_F(FileSystemAccessManagerImplTest, ChooseEntries_OpenFile) {
  base::FilePath test_file = dir_.GetPath().AppendASCII("foo");
  ASSERT_TRUE(base::CreateTemporaryFile(&test_file));
  PathInfo test_file_info(test_file);

  manager_->SetFilePickerResultForTesting(test_file_info);

  static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  mojo::Remote<blink::mojom::FileSystemAccessManager> manager_remote;
  FileSystemAccessManagerImpl::BindingContext binding_context = {
      kTestStorageKey, kTestURL,
      web_contents_->GetPrimaryMainFrame()->GetGlobalId()};
  manager_->BindReceiver(binding_context,
                         manager_remote.BindNewPipeAndPassReceiver());

  ExpectShowFilePicker(
      /*read_permission=*/true, /*write_permission=*/false,
      PathInfo(test_file_info.path.DirName()));

  ExpectConfirmSensitiveEntryAccess(
      test_file_info,
      FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed);
  ExpectGetReadPermissionGrant(test_file_info);
  ExpectGetWritePermissionGrant(test_file_info);
  ExpectCheckPathsAgainstEnterprisePolicy();

  auto open_file_picker_options = blink::mojom::OpenFilePickerOptions::New(
      blink::mojom::AcceptsTypesInfo::New(
          std::vector<blink::mojom::ChooseFileSystemEntryAcceptsOptionPtr>(),
          /*include_accepts_all=*/true),
      /*can_select_multiple_files=*/false);
  auto picker_options = blink::mojom::FilePickerOptions::New(
      blink::mojom::TypeSpecificFilePickerOptionsUnion::
          NewOpenFilePickerOptions(std::move(open_file_picker_options)),
      /*starting_directory_id=*/std::string(),
      blink::mojom::FilePickerStartInOptionsUnionPtr());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         std::vector<blink::mojom::FileSystemAccessEntryPtr>>
      future;
  manager_remote->ChooseEntries(std::move(picker_options),
                                future.GetCallback());
  ASSERT_TRUE(future.Wait());
}

TEST_F(FileSystemAccessManagerImplTest, ChooseEntries_WithoutUserActivation) {
  mojo::Remote<blink::mojom::FileSystemAccessManager> manager_remote;
  FileSystemAccessManagerImpl::BindingContext binding_context = {
      kTestStorageKey, kTestURL,
      web_contents_->GetPrimaryMainFrame()->GetGlobalId()};
  manager_->BindReceiver(binding_context,
                         manager_remote.BindNewPipeAndPassReceiver());

  EXPECT_CALL(permission_context_,
              CanObtainReadPermission(kTestStorageKey.origin()))
      .WillOnce(testing::Return(true));

  auto open_file_picker_options = blink::mojom::OpenFilePickerOptions::New(
      blink::mojom::AcceptsTypesInfo::New(
          std::vector<blink::mojom::ChooseFileSystemEntryAcceptsOptionPtr>(),
          /*include_accepts_all=*/true),
      /*can_select_multiple_files=*/false);
  auto picker_options = blink::mojom::FilePickerOptions::New(
      blink::mojom::TypeSpecificFilePickerOptionsUnion::
          NewOpenFilePickerOptions(std::move(open_file_picker_options)),
      /*starting_directory_id=*/std::string(),
      blink::mojom::FilePickerStartInOptionsUnionPtr());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         std::vector<blink::mojom::FileSystemAccessEntryPtr>>
      future;
  manager_remote->ChooseEntries(std::move(picker_options),
                                future.GetCallback());
  EXPECT_TRUE(future.Wait());
  EXPECT_EQ(future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kPermissionDenied);
  EXPECT_EQ(future.Get<0>()->message, "User activation required.");
  EXPECT_TRUE(future.Get<1>().empty());
}

// Test opening multiple files where all selected files are safe (i.e., they
// pass the sensitive entry check with `kAllowed`). Verifies that the recursive
// check successfully iterates through all entries and returns handles for all
// files.
TEST_F(FileSystemAccessManagerImplTest,
       ChooseEntries_OpenMultipleFiles_AllAllowed) {
  base::FilePath test_file1 = dir_.GetPath().AppendASCII("foo1");
  ASSERT_TRUE(base::CreateTemporaryFile(&test_file1));
  PathInfo test_file_info1(test_file1);

  base::FilePath test_file2 = dir_.GetPath().AppendASCII("foo2");
  ASSERT_TRUE(base::CreateTemporaryFile(&test_file2));
  PathInfo test_file_info2(test_file2);

  manager_->SetFilePickerResultsForTesting({test_file_info1, test_file_info2});

  static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  mojo::Remote<blink::mojom::FileSystemAccessManager> manager_remote;
  FileSystemAccessManagerImpl::BindingContext binding_context = {
      kTestStorageKey, kTestURL,
      web_contents_->GetPrimaryMainFrame()->GetGlobalId()};
  manager_->BindReceiver(binding_context,
                         manager_remote.BindNewPipeAndPassReceiver());

  ExpectShowFilePicker(
      /*read_permission=*/true, /*write_permission=*/false,
      PathInfo(test_file_info1.path.DirName()));

  // ConfirmSensitiveEntryAccess should be called for BOTH files.
  testing::Expectation e1 = ExpectConfirmSensitiveEntryAccess(
      test_file_info1,
      FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed);
  ExpectConfirmSensitiveEntryAccess(
      test_file_info2,
      FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed,
      FileSystemAccessPermissionContext::AccessTrigger::kOpen, e1);

  ExpectGetReadPermissionGrant(test_file_info1);
  ExpectGetWritePermissionGrant(test_file_info1);

  ExpectGetReadPermissionGrant(test_file_info2);
  ExpectGetWritePermissionGrant(test_file_info2);

  ExpectCheckPathsAgainstEnterprisePolicy();

  auto open_file_picker_options = blink::mojom::OpenFilePickerOptions::New(
      blink::mojom::AcceptsTypesInfo::New(
          std::vector<blink::mojom::ChooseFileSystemEntryAcceptsOptionPtr>(),
          /*include_accepts_all=*/true),
      /*can_select_multiple_files=*/true);
  auto picker_options = blink::mojom::FilePickerOptions::New(
      blink::mojom::TypeSpecificFilePickerOptionsUnion::
          NewOpenFilePickerOptions(std::move(open_file_picker_options)),
      /*starting_directory_id=*/std::string(),
      blink::mojom::FilePickerStartInOptionsUnionPtr());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         std::vector<blink::mojom::FileSystemAccessEntryPtr>>
      future;
  manager_remote->ChooseEntries(std::move(picker_options),
                                future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get<0>()->status, blink::mojom::FileSystemAccessStatus::kOk);
  EXPECT_EQ(future.Get<1>().size(), 2u);
}

// Test opening multiple files where a file at a later index is determined to be
// sensitive (returns `kAbort`). Verifies that the recursion is halted as soon
// as a sensitive entry is encountered, and the picker is aborted.
TEST_F(FileSystemAccessManagerImplTest,
       ChooseEntries_OpenMultipleFiles_OneSensitiveBlocked) {
  base::FilePath test_file1 = dir_.GetPath().AppendASCII("foo1");
  ASSERT_TRUE(base::CreateTemporaryFile(&test_file1));
  PathInfo test_file_info1(test_file1);

  base::FilePath test_file2 = dir_.GetPath().AppendASCII("foo2");
  ASSERT_TRUE(base::CreateTemporaryFile(&test_file2));
  PathInfo test_file_info2(test_file2);

  manager_->SetFilePickerResultsForTesting({test_file_info1, test_file_info2});

  static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  mojo::Remote<blink::mojom::FileSystemAccessManager> manager_remote;
  FileSystemAccessManagerImpl::BindingContext binding_context = {
      kTestStorageKey, kTestURL,
      web_contents_->GetPrimaryMainFrame()->GetGlobalId()};
  manager_->BindReceiver(binding_context,
                         manager_remote.BindNewPipeAndPassReceiver());

  ExpectShowFilePicker();

  // ConfirmSensitiveEntryAccess is called for BOTH. The first is allowed, the
  // second is aborted.
  testing::Expectation e1 = ExpectConfirmSensitiveEntryAccess(
      test_file_info1,
      FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed);
  ExpectConfirmSensitiveEntryAccess(
      test_file_info2,
      FileSystemAccessPermissionContext::SensitiveEntryResult::kAbort,
      FileSystemAccessPermissionContext::AccessTrigger::kOpen, e1);

  auto open_file_picker_options = blink::mojom::OpenFilePickerOptions::New(
      blink::mojom::AcceptsTypesInfo::New(
          std::vector<blink::mojom::ChooseFileSystemEntryAcceptsOptionPtr>(),
          /*include_accepts_all=*/true),
      /*can_select_multiple_files=*/true);
  auto picker_options = blink::mojom::FilePickerOptions::New(
      blink::mojom::TypeSpecificFilePickerOptionsUnion::
          NewOpenFilePickerOptions(std::move(open_file_picker_options)),
      /*starting_directory_id=*/std::string(),
      blink::mojom::FilePickerStartInOptionsUnionPtr());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         std::vector<blink::mojom::FileSystemAccessEntryPtr>>
      future;
  manager_remote->ChooseEntries(std::move(picker_options),
                                future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kOperationAborted);
  EXPECT_TRUE(future.Get<1>().empty());
}

// Test opening multiple files where the very first file is determined to be
// sensitive (returns `kAbort`). Verifies that the recursion halts immediately
// on the first entry, and no subsequent files are checked.
TEST_F(FileSystemAccessManagerImplTest,
       ChooseEntries_OpenMultipleFiles_FirstSensitiveBlocked) {
  base::FilePath test_file1 = dir_.GetPath().AppendASCII("foo1");
  ASSERT_TRUE(base::CreateTemporaryFile(&test_file1));
  PathInfo test_file_info1(test_file1);

  base::FilePath test_file2 = dir_.GetPath().AppendASCII("foo2");
  ASSERT_TRUE(base::CreateTemporaryFile(&test_file2));
  PathInfo test_file_info2(test_file2);

  manager_->SetFilePickerResultsForTesting({test_file_info1, test_file_info2});

  static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  mojo::Remote<blink::mojom::FileSystemAccessManager> manager_remote;
  FileSystemAccessManagerImpl::BindingContext binding_context = {
      kTestStorageKey, kTestURL,
      web_contents_->GetPrimaryMainFrame()->GetGlobalId()};
  manager_->BindReceiver(binding_context,
                         manager_remote.BindNewPipeAndPassReceiver());

  ExpectShowFilePicker();

  // ConfirmSensitiveEntryAccess is called for the first file and is aborted.
  // The second file should NOT be checked.
  ExpectConfirmSensitiveEntryAccess(
      test_file_info1,
      FileSystemAccessPermissionContext::SensitiveEntryResult::kAbort);

  EXPECT_CALL(permission_context_,
              ConfirmSensitiveEntryAccess_(kTestStorageKey.origin(),
                                           test_file_info2, testing::_,
                                           testing::_, testing::_, testing::_))
      .Times(0);

  auto open_file_picker_options = blink::mojom::OpenFilePickerOptions::New(
      blink::mojom::AcceptsTypesInfo::New(
          std::vector<blink::mojom::ChooseFileSystemEntryAcceptsOptionPtr>(),
          /*include_accepts_all=*/true),
      /*can_select_multiple_files=*/true);
  auto picker_options = blink::mojom::FilePickerOptions::New(
      blink::mojom::TypeSpecificFilePickerOptionsUnion::
          NewOpenFilePickerOptions(std::move(open_file_picker_options)),
      /*starting_directory_id=*/std::string(),
      blink::mojom::FilePickerStartInOptionsUnionPtr());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         std::vector<blink::mojom::FileSystemAccessEntryPtr>>
      future;
  manager_remote->ChooseEntries(std::move(picker_options),
                                future.GetCallback());
  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kOperationAborted);
  EXPECT_TRUE(future.Get<1>().empty());
}

// Covers the re-entrancy and lifetime safety of `RenderFrameHost` and
// `WebContents` in `ShowFilePickerOnUIThread`. Specifically, it covers the
// scenario where the frame is detached/destroyed during the
// `CanShowFilePicker` permission check.
//
// Without the fix, this scenario triggers a crash when the code attempts to
// access the destroyed `WebContents` to drop fullscreen
// `web_contents->ForSecurityDropFullscreen(...)`.
//
// Note: If destruction occurred during the fullscreen exit loop instead, the
// crash would occur in `FileSystemChooser::CreateAndShow()` when dereferencing
// the dangling RenderFrameHost.
TEST_F(FileSystemAccessManagerImplTest,
       ChooseEntries_CanShowFilePickerDestroysFrameUAF) {
  static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  mojo::Remote<blink::mojom::FileSystemAccessManager> manager_remote;
  FileSystemAccessManagerImpl::BindingContext binding_context = {
      kTestStorageKey, kTestURL,
      web_contents_->GetPrimaryMainFrame()->GetGlobalId()};
  manager_->BindReceiver(binding_context,
                         manager_remote.BindNewPipeAndPassReceiver());

  ExpectShowFilePicker();

  // Mock CanShowFilePicker to synchronously destroy the WebContents, which
  // destroys the RFH. This simulates the frame being detached/destroyed
  // during the yielding permission check.
  EXPECT_CALL(permission_context_, CanShowFilePicker(testing::_))
      .WillOnce([&](content::RenderFrameHost* rfh) {
        auto* temp_wc = web_contents_.get();
        web_contents_ = nullptr;
        web_contents_factory_.DestroyWebContents(temp_wc);
        return base::ok();
      });

  auto open_file_picker_options = blink::mojom::OpenFilePickerOptions::New(
      blink::mojom::AcceptsTypesInfo::New(
          std::vector<blink::mojom::ChooseFileSystemEntryAcceptsOptionPtr>(),
          /*include_accepts_all=*/true),
      /*can_select_multiple_files=*/false);
  auto picker_options = blink::mojom::FilePickerOptions::New(
      blink::mojom::TypeSpecificFilePickerOptionsUnion::
          NewOpenFilePickerOptions(std::move(open_file_picker_options)),
      /*starting_directory_id=*/std::string(),
      blink::mojom::FilePickerStartInOptionsUnionPtr());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         std::vector<blink::mojom::FileSystemAccessEntryPtr>>
      future;
  manager_remote->ChooseEntries(std::move(picker_options),
                                future.GetCallback());
  ASSERT_TRUE(future.Wait());

  // The call should be aborted gracefully since the frame was destroyed.
  // Without the fix, this would have crashed during the picker call.
  EXPECT_EQ(blink::mojom::FileSystemAccessStatus::kOperationAborted,
            future.Get<0>()->status);
}

// Chooser should not be shown when WebContents is hidden.
TEST_F(FileSystemAccessManagerImplTest, ChooseEntries_HiddenWebContents) {
  static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  // Must set VISIBLE first before HIDDEN will work.
  web_contents_->UpdateWebContentsVisibility(Visibility::VISIBLE);
  web_contents_->UpdateWebContentsVisibility(Visibility::HIDDEN);

  mojo::Remote<blink::mojom::FileSystemAccessManager> manager_remote;
  FileSystemAccessManagerImpl::BindingContext binding_context = {
      kTestStorageKey, kTestURL,
      web_contents_->GetPrimaryMainFrame()->GetGlobalId()};
  manager_->BindReceiver(binding_context,
                         manager_remote.BindNewPipeAndPassReceiver());

  ExpectShowFilePicker();

  auto open_file_picker_options = blink::mojom::OpenFilePickerOptions::New(
      blink::mojom::AcceptsTypesInfo::New(
          std::vector<blink::mojom::ChooseFileSystemEntryAcceptsOptionPtr>(),
          /*include_accepts_all=*/true),
      /*can_select_multiple_files=*/false);
  auto picker_options = blink::mojom::FilePickerOptions::New(
      blink::mojom::TypeSpecificFilePickerOptionsUnion::
          NewOpenFilePickerOptions(std::move(open_file_picker_options)),
      /*starting_directory_id=*/std::string(),
      blink::mojom::FilePickerStartInOptionsUnionPtr());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         std::vector<blink::mojom::FileSystemAccessEntryPtr>>
      future;
  manager_remote->ChooseEntries(std::move(picker_options),
                                future.GetCallback());
  ASSERT_TRUE(future.Wait());

  EXPECT_EQ(blink::mojom::FileSystemAccessStatus::kOperationAborted,
            future.Get<0>()->status);
  EXPECT_TRUE(future.Get<1>().empty());
}

#if BUILDFLAG(IS_ANDROID)
// WebView has a WebContentsDelegate and calls back to the hosting app which
// implements WebContentsClient.
TEST_F(FileSystemAccessManagerImplTest, WebView_ChooseEntries_OpenFile) {
  base::FilePath test_file = dir_.GetPath().AppendASCII("foo");
  ASSERT_TRUE(base::CreateTemporaryFile(&test_file));
  PathInfo test_file_info(test_file);

  TestWebViewWebContentsDelegate delegate;
  delegate.SetFileToSelect(test_file);
  web_contents_->SetDelegate(&delegate);

  static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  mojo::Remote<blink::mojom::FileSystemAccessManager> manager_remote;
  FileSystemAccessManagerImpl::BindingContext binding_context = {
      kTestStorageKey, kTestURL,
      web_contents_->GetPrimaryMainFrame()->GetGlobalId()};
  manager_->BindReceiver(binding_context,
                         manager_remote.BindNewPipeAndPassReceiver());

  ExpectShowFilePicker(
      /*read_permission=*/true, /*write_permission=*/false,
      PathInfo(test_file_info.path.DirName()));
  ExpectConfirmSensitiveEntryAccess(
      test_file_info,
      FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed);
  ExpectGetReadPermissionGrant(test_file_info);
  ExpectGetWritePermissionGrant(test_file_info);
  ExpectCheckPathsAgainstEnterprisePolicy();

  auto open_file_picker_options = blink::mojom::OpenFilePickerOptions::New(
      blink::mojom::AcceptsTypesInfo::New(
          std::vector<blink::mojom::ChooseFileSystemEntryAcceptsOptionPtr>(),
          /*include_accepts_all=*/true),
      /*can_select_multiple_files=*/false);
  auto picker_options = blink::mojom::FilePickerOptions::New(
      blink::mojom::TypeSpecificFilePickerOptionsUnion::
          NewOpenFilePickerOptions(std::move(open_file_picker_options)),
      /*starting_directory_id=*/std::string(),
      blink::mojom::FilePickerStartInOptionsUnionPtr());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         std::vector<blink::mojom::FileSystemAccessEntryPtr>>
      future;
  manager_remote->ChooseEntries(std::move(picker_options),
                                future.GetCallback());
  ASSERT_TRUE(future.Wait());

  EXPECT_TRUE(delegate.run_file_chooser_called());
  EXPECT_EQ(future.Get<0>()->status, blink::mojom::FileSystemAccessStatus::kOk);
  EXPECT_EQ(future.Get<1>().size(), 1u);
}

// WebView WebContentsDelegate should not be called when WebContents is hidden.
TEST_F(FileSystemAccessManagerImplTest,
       WebView_ChooseEntries_HiddenWebContents) {
  TestWebViewWebContentsDelegate delegate;
  web_contents_->SetDelegate(&delegate);

  static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  // Must set VISIBLE first before HIDDEN will work.
  web_contents_->UpdateWebContentsVisibility(Visibility::VISIBLE);
  web_contents_->UpdateWebContentsVisibility(Visibility::HIDDEN);

  mojo::Remote<blink::mojom::FileSystemAccessManager> manager_remote;
  FileSystemAccessManagerImpl::BindingContext binding_context = {
      kTestStorageKey, kTestURL,
      web_contents_->GetPrimaryMainFrame()->GetGlobalId()};
  manager_->BindReceiver(binding_context,
                         manager_remote.BindNewPipeAndPassReceiver());

  ExpectShowFilePicker();

  auto open_file_picker_options = blink::mojom::OpenFilePickerOptions::New(
      blink::mojom::AcceptsTypesInfo::New(
          std::vector<blink::mojom::ChooseFileSystemEntryAcceptsOptionPtr>(),
          /*include_accepts_all=*/true),
      /*can_select_multiple_files=*/false);
  auto picker_options = blink::mojom::FilePickerOptions::New(
      blink::mojom::TypeSpecificFilePickerOptionsUnion::
          NewOpenFilePickerOptions(std::move(open_file_picker_options)),
      /*starting_directory_id=*/std::string(),
      blink::mojom::FilePickerStartInOptionsUnionPtr());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         std::vector<blink::mojom::FileSystemAccessEntryPtr>>
      future;
  manager_remote->ChooseEntries(std::move(picker_options),
                                future.GetCallback());
  ASSERT_TRUE(future.Wait());

  EXPECT_FALSE(delegate.run_file_chooser_called());
  EXPECT_EQ(blink::mojom::FileSystemAccessStatus::kOperationAborted,
            future.Get<0>()->status);
  EXPECT_TRUE(future.Get<1>().empty());
}
#endif

TEST_F(FileSystemAccessManagerImplTest,
       ChooseEntries_CrossOriginDenialDoesNotConsumeActivation) {
  const blink::StorageKey cross_origin_storage_key =
      blink::StorageKey::CreateFromStringForTesting("https://other.example");
  ExpectChooseEntriesDeniedWithoutConsumingActivation(
      cross_origin_storage_key, GURL("https://other.example/test"),
      /*expect_browser_client_checked=*/true);
}

// Regression test for crbug.com/595807058.
TEST_F(FileSystemAccessManagerImplTest,
       ChooseEntries_ThirdPartyStorageKeyDenialDoesNotConsumeActivation) {
  // Same origin as `web_contents_` (`kTestStorageKey`), but with a nonce
  // (e.g., a credentialless iframe) so `IsThirdPartyContext()` is true.
  const blink::StorageKey nonce_storage_key =
      blink::StorageKey::CreateWithNonce(kTestStorageKey.origin(),
                                         base::UnguessableToken::Create());
  ASSERT_TRUE(nonce_storage_key.IsThirdPartyContext());
  ExpectChooseEntriesDeniedWithoutConsumingActivation(
      nonce_storage_key, kTestURL, /*expect_browser_client_checked=*/false);

  // Same origin as `web_contents_`, but with a cross-site ancestor chain bit
  // (e.g., an A->B->A iframe) so `IsThirdPartyContext()` is true.
  const blink::StorageKey cross_site_ancestor_storage_key =
      blink::StorageKey::Create(kTestStorageKey.origin(),
                                net::SchemefulSite(kTestStorageKey.origin()),
                                blink::mojom::AncestorChainBit::kCrossSite);
  ASSERT_TRUE(cross_site_ancestor_storage_key.IsThirdPartyContext());
  ExpectChooseEntriesDeniedWithoutConsumingActivation(
      cross_site_ancestor_storage_key, kTestURL,
      /*expect_browser_client_checked=*/false);

  // Cross-origin third-party frame (e.g., a cross-site iframe): rejected by
  // `IsThirdPartyContext()` before consulting the cross-origin exemption hook.
  const GURL cross_origin_url("https://other.example/test");
  const blink::StorageKey cross_origin_third_party_storage_key =
      blink::StorageKey::Create(url::Origin::Create(cross_origin_url),
                                net::SchemefulSite(kTestStorageKey.origin()),
                                blink::mojom::AncestorChainBit::kCrossSite);
  ASSERT_TRUE(cross_origin_third_party_storage_key.IsThirdPartyContext());
  ExpectChooseEntriesDeniedWithoutConsumingActivation(
      cross_origin_third_party_storage_key, cross_origin_url,
      /*expect_browser_client_checked=*/false);
}

// A `start_in` directory token that belongs to a different origin than the
// calling context must be rejected instead of being used as the picker's
// default directory.
TEST_F(FileSystemAccessManagerImplTest,
       ChooseEntries_CrossOriginStartInTokenRejected) {
  base::FilePath other_origin_dir = dir_.GetPath().AppendASCII("other");
  ASSERT_TRUE(base::CreateDirectory(other_origin_dir));
  base::FilePath file_in_dir = other_origin_dir.AppendASCII("file");
  ASSERT_TRUE(base::WriteFile(file_in_dir, "data"));
  PathInfo other_origin_dir_info(other_origin_dir);

  // Create a directory handle owned by another origin and register a
  // transfer token for it.
  const GURL kOtherURL("https://other.example/test");
  const blink::StorageKey kOtherStorageKey =
      blink::StorageKey::CreateFromStringForTesting(kOtherURL.spec());
  ASSERT_NE(kTestStorageKey.origin(), kOtherStorageKey.origin());
  FileSystemAccessManagerImpl::BindingContext other_binding_context = {
      kOtherStorageKey, kOtherURL,
      web_contents_->GetPrimaryMainFrame()->GetGlobalId()};
  auto grant = base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
      FixedFileSystemAccessPermissionGrant::PermissionStatus::GRANTED,
      other_origin_dir_info);
  FileSystemAccessDirectoryHandleImpl directory_handle(
      manager_.get(), other_binding_context,
      manager_->CreateFileSystemURLFromPath(other_origin_dir_info),
      FileSystemAccessManagerImpl::SharedHandleState(grant, grant));
  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token_remote;
  manager_->CreateTransferToken(directory_handle,
                                token_remote.InitWithNewPipeAndPassReceiver());

  manager_->SetFilePickerResultForTesting(PathInfo(file_in_dir));

  static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  mojo::Remote<blink::mojom::FileSystemAccessManager> manager_remote;
  FileSystemAccessManagerImpl::BindingContext binding_context = {
      kTestStorageKey, kTestURL,
      web_contents_->GetPrimaryMainFrame()->GetGlobalId()};
  manager_->BindReceiver(binding_context,
                         manager_remote.BindNewPipeAndPassReceiver());

  EXPECT_CALL(permission_context_,
              CanObtainReadPermission(kTestStorageKey.origin()))
      .WillOnce(testing::Return(true));

  auto open_file_picker_options = blink::mojom::OpenFilePickerOptions::New(
      blink::mojom::AcceptsTypesInfo::New(
          std::vector<blink::mojom::ChooseFileSystemEntryAcceptsOptionPtr>(),
          /*include_accepts_all=*/true),
      /*can_select_multiple_files=*/false);
  auto picker_options = blink::mojom::FilePickerOptions::New(
      blink::mojom::TypeSpecificFilePickerOptionsUnion::
          NewOpenFilePickerOptions(std::move(open_file_picker_options)),
      /*starting_directory_id=*/std::string(),
      blink::mojom::FilePickerStartInOptionsUnion::NewDirectoryToken(
          std::move(token_remote)));

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         std::vector<blink::mojom::FileSystemAccessEntryPtr>>
      future;
  manager_remote->ChooseEntries(std::move(picker_options),
                                future.GetCallback());
  ASSERT_TRUE(future.Wait());

  EXPECT_EQ(blink::mojom::FileSystemAccessStatus::kInvalidArgument,
            future.Get<0>()->status);
  EXPECT_TRUE(future.Get<1>().empty());
}

TEST_F(FileSystemAccessManagerImplTest,
       ChooseEntries_OpenFile_EnterpriseBlock) {
  base::FilePath test_file = dir_.GetPath().AppendASCII("foo");
  ASSERT_TRUE(base::CreateTemporaryFile(&test_file));
  PathInfo test_file_info(test_file);

  manager_->SetFilePickerResultForTesting(test_file_info);

  static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  mojo::Remote<blink::mojom::FileSystemAccessManager> manager_remote;
  FileSystemAccessManagerImpl::BindingContext binding_context = {
      kTestStorageKey, kTestURL,
      web_contents_->GetPrimaryMainFrame()->GetGlobalId()};
  manager_->BindReceiver(binding_context,
                         manager_remote.BindNewPipeAndPassReceiver());

  ExpectShowFilePicker();
  ExpectConfirmSensitiveEntryAccess(
      test_file_info,
      FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed);
  ExpectCheckPathsAgainstEnterprisePolicy(/*allowed=*/false);

  auto open_file_picker_options = blink::mojom::OpenFilePickerOptions::New(
      blink::mojom::AcceptsTypesInfo::New(
          std::vector<blink::mojom::ChooseFileSystemEntryAcceptsOptionPtr>(),
          /*include_accepts_all=*/true),
      /*can_select_multiple_files=*/false);
  auto picker_options = blink::mojom::FilePickerOptions::New(
      blink::mojom::TypeSpecificFilePickerOptionsUnion::
          NewOpenFilePickerOptions(std::move(open_file_picker_options)),
      /*starting_directory_id=*/std::string(),
      blink::mojom::FilePickerStartInOptionsUnionPtr());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         std::vector<blink::mojom::FileSystemAccessEntryPtr>>
      future;
  manager_remote->ChooseEntries(std::move(picker_options),
                                future.GetCallback());
  ASSERT_TRUE(future.Wait());
}

TEST_F(FileSystemAccessManagerImplTest, ChooseEntries_SaveFile) {
  base::FilePath test_file = dir_.GetPath().AppendASCII("foo");
  ASSERT_TRUE(base::CreateTemporaryFile(&test_file));
  PathInfo test_file_info(test_file);

  manager_->SetFilePickerResultForTesting(test_file_info);

  static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  mojo::Remote<blink::mojom::FileSystemAccessManager> manager_remote;
  FileSystemAccessManagerImpl::BindingContext binding_context = {
      kTestStorageKey, kTestURL,
      web_contents_->GetPrimaryMainFrame()->GetGlobalId()};
  manager_->BindReceiver(binding_context,
                         manager_remote.BindNewPipeAndPassReceiver());

  ExpectShowFilePicker(
      /*read_permission=*/true, /*write_permission=*/true,
      PathInfo(test_file_info.path.DirName()));
  ExpectConfirmSensitiveEntryAccess(
      test_file_info,
      FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed,
      FileSystemAccessPermissionContext::AccessTrigger::kSave);
  ExpectGetReadPermissionGrant(
      test_file_info, FileSystemAccessPermissionContext::AccessTrigger::kSave);
  ExpectGetWritePermissionGrant(
      test_file_info, FileSystemAccessPermissionContext::AccessTrigger::kSave);

  EXPECT_CALL(permission_context_,
              OnFileCreatedFromShowSaveFilePicker(
                  /*file_picker_binding_context=*/binding_context.url,
                  file_system_context_->CreateCrackedFileSystemURL(
                      blink::StorageKey(),
                      storage::FileSystemType::kFileSystemTypeLocal,
                      test_file_info.path)));
  EXPECT_CALL(permission_context_, CheckPathsAgainstEnterprisePolicy(
                                       testing::_, testing::_, testing::_))
      .Times(0);

  auto save_file_picker_options = blink::mojom::SaveFilePickerOptions::New(
      blink::mojom::AcceptsTypesInfo::New(
          std::vector<blink::mojom::ChooseFileSystemEntryAcceptsOptionPtr>(),
          /*include_accepts_all=*/true),
      /*suggested_name=*/std::string());
  auto picker_options = blink::mojom::FilePickerOptions::New(
      blink::mojom::TypeSpecificFilePickerOptionsUnion::
          NewSaveFilePickerOptions(std::move(save_file_picker_options)),
      /*starting_directory_id=*/std::string(),
      blink::mojom::FilePickerStartInOptionsUnionPtr());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         std::vector<blink::mojom::FileSystemAccessEntryPtr>>
      future;
  manager_remote->ChooseEntries(std::move(picker_options),
                                future.GetCallback());
  ASSERT_TRUE(future.Wait());
}

namespace {

class FileSystemAccessManagerImplSaveFileTest
    : public FileSystemAccessManagerImplTest,
      public testing::WithParamInterface<PathType> {
 protected:
  void ExpectSaveFileError(const base::FilePath& relative_path,
                           base::File::Error expected_error) {
    const base::FilePath root =
        GetParam() == PathType::kLocal
            ? dir_.GetPath()
            : base::FilePath::FromASCII(kTestMountPoint);
    const PathInfo path_info(GetParam(), root.Append(relative_path));
    manager_->SetFilePickerResultForTesting(path_info);
    static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame())
        ->SimulateUserActivation();

    ExpectShowFilePicker(
        /*read_permission=*/true, /*write_permission=*/true,
        PathInfo(path_info.type, path_info.path.DirName()));
    ExpectConfirmSensitiveEntryAccess(
        path_info,
        FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed,
        FileSystemAccessPermissionContext::AccessTrigger::kSave);
    EXPECT_CALL(permission_context_,
                OnFileCreatedFromShowSaveFilePicker(testing::_, testing::_))
        .Times(0);

    auto save_file_picker_options = blink::mojom::SaveFilePickerOptions::New(
        blink::mojom::AcceptsTypesInfo::New(
            std::vector<blink::mojom::ChooseFileSystemEntryAcceptsOptionPtr>(),
            /*include_accepts_all=*/true),
        /*suggested_name=*/std::string());
    auto picker_options = blink::mojom::FilePickerOptions::New(
        blink::mojom::TypeSpecificFilePickerOptionsUnion::
            NewSaveFilePickerOptions(std::move(save_file_picker_options)),
        /*starting_directory_id=*/std::string(),
        blink::mojom::FilePickerStartInOptionsUnionPtr());

    base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                           std::vector<blink::mojom::FileSystemAccessEntryPtr>>
        future;
    manager_remote_->ChooseEntries(std::move(picker_options),
                                   future.GetCallback());
    ASSERT_TRUE(future.Wait());
    auto [error, entries] = future.Take();
    EXPECT_EQ(blink::mojom::FileSystemAccessStatus::kFileError, error->status);
    EXPECT_EQ(expected_error, error->file_error);
    EXPECT_TRUE(entries.empty());
  }
};

TEST_P(FileSystemAccessManagerImplSaveFileTest, ReadOnlyFile) {
  const base::FilePath relative_path(FILE_PATH_LITERAL("readonly"));
  const base::FilePath test_file = dir_.GetPath().Append(relative_path);
  const std::string file_contents = "existing contents";
  ASSERT_TRUE(base::WriteFile(test_file, file_contents));

  // On Windows, MakeFileUnwritable() also prevents reading, so restore the
  // permissions before checking the file's contents.
  {
    base::FilePermissionRestorer permission_restorer(test_file);
    ASSERT_TRUE(base::MakeFileUnwritable(test_file));
    base::File file(test_file, base::File::FLAG_OPEN | base::File::FLAG_WRITE);
    if (file.IsValid()) {
      GTEST_SKIP() << "File permissions do not prevent writing.";
    }
    ASSERT_EQ(base::File::FILE_ERROR_ACCESS_DENIED, file.error_details());

    ExpectSaveFileError(relative_path, base::File::FILE_ERROR_ACCESS_DENIED);
  }

  std::string actual_contents;
  ASSERT_TRUE(base::ReadFileToString(test_file, &actual_contents));
  EXPECT_EQ(file_contents, actual_contents);
}

TEST_P(FileSystemAccessManagerImplSaveFileTest, MissingParentDirectory) {
  const base::FilePath relative_path =
      base::FilePath(FILE_PATH_LITERAL("missing")).AppendASCII("file");

  ExpectSaveFileError(relative_path, base::File::FILE_ERROR_NOT_FOUND);

  EXPECT_FALSE(base::PathExists(dir_.GetPath().Append(relative_path)));
}

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
TEST_P(FileSystemAccessManagerImplSaveFileTest, TruncateFailure) {
  if (sandbox::landlock_create_ruleset(nullptr, 0,
                                       LANDLOCK_CREATE_RULESET_VERSION) < 3) {
    GTEST_SKIP() << "Landlock does not support restricting truncation.";
  }

  const base::FilePath relative_path(FILE_PATH_LITERAL("truncate-failure"));
  const base::FilePath test_file = dir_.GetPath().Append(relative_path);
  const std::string file_contents = "existing contents";
  ASSERT_TRUE(base::WriteFile(test_file, file_contents));

  // Landlock restrictions cannot be removed, so apply them only to a dedicated
  // file thread that will be stopped when this test finishes.
  base::Thread file_thread("SaveFileTruncateFailure");
  ASSERT_TRUE(file_thread.Start());
  base::test::TestFuture<bool> restricted;
  file_thread.task_runner()->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindLambdaForTesting([test_file] {
        const landlock_ruleset_attr ruleset = {.handled_access_fs =
                                                   LANDLOCK_ACCESS_FS_TRUNCATE};
        base::ScopedFD ruleset_fd(
            sandbox::landlock_create_ruleset(&ruleset, sizeof(ruleset), 0));
        if (!ruleset_fd.is_valid() ||
            prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0 ||
            sandbox::landlock_restrict_self(ruleset_fd.get(), 0) != 0) {
          return false;
        }

        // Opening and checking the regular file must still succeed, so the
        // picker will reach SetLength() rather than an earlier failure.
        base::ScopedFD descriptor(HANDLE_EINTR(open(
            test_file.value().c_str(),
            O_CREAT | O_WRONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW, 0666)));
        struct stat file_info;
        return descriptor.is_valid() &&
               HANDLE_EINTR(fstat(descriptor.get(), &file_info)) == 0 &&
               S_ISREG(file_info.st_mode);
      }),
      restricted.GetCallback());
  ASSERT_TRUE(restricted.Get());

  // Release the manager and its context while their file thread is still alive,
  // including when an assertion below exits the test early.
  base::ScopedClosureRunner release_context(base::BindLambdaForTesting([&] {
    manager_remote_.reset();
    manager_.reset();
    // Wait for the manager's sequence-bound operation runner to be deleted on
    // the IO sequence before releasing its context.
    base::RunLoop manager_cleanup;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, manager_cleanup.QuitClosure());
    manager_cleanup.Run();
    file_system_context_.reset();
    file_thread.FlushForTesting();
  }));
  manager_remote_.reset();
  manager_.reset();
  file_system_context_ =
      storage::CreateFileSystemContextWithAdditionalProvidersForTesting(
          base::SingleThreadTaskRunner::GetCurrentDefault(),
          file_thread.task_runner(), quota_manager_proxy_, {}, dir_.GetPath());
  manager_ = base::MakeRefCounted<FileSystemAccessManagerImpl>(
      file_system_context_, chrome_blob_context_, &permission_context_,
      /*off_the_record=*/false);
  manager_->BindReceiver(binding_context_,
                         manager_remote_.BindNewPipeAndPassReceiver());

  // NativeFileUtil currently reports a generic error for SetLength() failures;
  // the POSIX local path preserves the access-denied error from Landlock.
  ExpectSaveFileError(relative_path, GetParam() == PathType::kLocal
                                         ? base::File::FILE_ERROR_ACCESS_DENIED
                                         : base::File::FILE_ERROR_FAILED);

  std::string actual_contents;
  ASSERT_TRUE(base::ReadFileToString(test_file, &actual_contents));
  EXPECT_EQ(file_contents, actual_contents);
}
#endif

INSTANTIATE_TEST_SUITE_P(All,
                         FileSystemAccessManagerImplSaveFileTest,
                         testing::Values(PathType::kLocal, PathType::kExternal),
                         [](const testing::TestParamInfo<PathType>& info) {
                           return info.param == PathType::kLocal ? "Local"
                                                                 : "External";
                         });

}  // namespace

TEST_F(FileSystemAccessManagerImplTest, ChooseEntries_OpenDirectory) {
  PathInfo test_dir_info(dir_.GetPath());

  manager_->SetFilePickerResultForTesting(test_dir_info);

  static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  mojo::Remote<blink::mojom::FileSystemAccessManager> manager_remote;
  FileSystemAccessManagerImpl::BindingContext binding_context = {
      kTestStorageKey, kTestURL,
      web_contents_->GetPrimaryMainFrame()->GetGlobalId()};
  manager_->BindReceiver(binding_context,
                         manager_remote.BindNewPipeAndPassReceiver());

  ExpectShowFilePicker(
      /*read_permission=*/true, /*write_permission=*/false, test_dir_info);
  ExpectConfirmSensitiveEntryAccess(
      test_dir_info,
      FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed,
      FileSystemAccessPermissionContext::AccessTrigger::kOpen, {},
      FileSystemAccessPermissionContext::HandleType::kDirectory);
  ExpectGetReadPermissionGrant(
      test_dir_info, FileSystemAccessPermissionContext::AccessTrigger::kOpen,
      FileSystemAccessPermissionContext::HandleType::kDirectory);
  ExpectGetWritePermissionGrant(
      test_dir_info, FileSystemAccessPermissionContext::AccessTrigger::kOpen,
      FileSystemAccessPermissionContext::HandleType::kDirectory);
  ExpectCheckPathsAgainstEnterprisePolicy();

  auto picker_options = blink::mojom::FilePickerOptions::New(
      blink::mojom::TypeSpecificFilePickerOptionsUnion::
          NewDirectoryPickerOptions(blink::mojom::DirectoryPickerOptions::New(
              blink::mojom::FileSystemAccessPermissionMode::kRead)),
      /*starting_directory_id=*/std::string(),
      blink::mojom::FilePickerStartInOptionsUnionPtr());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         std::vector<blink::mojom::FileSystemAccessEntryPtr>>
      future;
  manager_remote->ChooseEntries(std::move(picker_options),
                                future.GetCallback());
  ASSERT_TRUE(future.Wait());
}

TEST_F(FileSystemAccessManagerImplTest, ChooseEntries_OpenDirectory_ReadWrite) {
  PathInfo test_dir_info(dir_.GetPath());

  manager_->SetFilePickerResultForTesting(test_dir_info);

  static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  mojo::Remote<blink::mojom::FileSystemAccessManager> manager_remote;
  FileSystemAccessManagerImpl::BindingContext binding_context = {
      kTestStorageKey, kTestURL,
      web_contents_->GetPrimaryMainFrame()->GetGlobalId()};
  manager_->BindReceiver(binding_context,
                         manager_remote.BindNewPipeAndPassReceiver());

  ExpectShowFilePicker(
      /*read_permission=*/true, /*write_permission=*/true, test_dir_info);
  ExpectConfirmSensitiveEntryAccess(
      test_dir_info,
      FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed,
      FileSystemAccessPermissionContext::AccessTrigger::kOpen, {},
      FileSystemAccessPermissionContext::HandleType::kDirectory);
  ExpectGetReadPermissionGrant(
      test_dir_info, FileSystemAccessPermissionContext::AccessTrigger::kOpen,
      FileSystemAccessPermissionContext::HandleType::kDirectory);
  ExpectGetWritePermissionGrant(
      test_dir_info, FileSystemAccessPermissionContext::AccessTrigger::kOpen,
      FileSystemAccessPermissionContext::HandleType::kDirectory);
  ExpectCheckPathsAgainstEnterprisePolicy();

  auto picker_options = blink::mojom::FilePickerOptions::New(
      blink::mojom::TypeSpecificFilePickerOptionsUnion::
          NewDirectoryPickerOptions(blink::mojom::DirectoryPickerOptions::New(
              blink::mojom::FileSystemAccessPermissionMode::kReadWrite)),
      /*starting_directory_id=*/std::string(),
      blink::mojom::FilePickerStartInOptionsUnionPtr());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         std::vector<blink::mojom::FileSystemAccessEntryPtr>>
      future;
  manager_remote->ChooseEntries(std::move(picker_options),
                                future.GetCallback());
  ASSERT_TRUE(future.Wait());
}

TEST_F(FileSystemAccessManagerImplTest,
       ChooseEntries_OpenDirectory_ReadWrite_WriteDenied) {
  PathInfo test_dir_info(dir_.GetPath());

  manager_->SetFilePickerResultForTesting(test_dir_info);

  static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  mojo::Remote<blink::mojom::FileSystemAccessManager> manager_remote;
  FileSystemAccessManagerImpl::BindingContext binding_context = {
      kTestStorageKey, kTestURL,
      web_contents_->GetPrimaryMainFrame()->GetGlobalId()};
  manager_->BindReceiver(binding_context,
                         manager_remote.BindNewPipeAndPassReceiver());

  ExpectShowFilePicker(
      /*read_permission=*/true, /*write_permission=*/true, test_dir_info);
  ExpectConfirmSensitiveEntryAccess(
      test_dir_info,
      FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed,
      FileSystemAccessPermissionContext::AccessTrigger::kOpen, {},
      FileSystemAccessPermissionContext::HandleType::kDirectory);
  ExpectGetReadPermissionGrant(
      test_dir_info, FileSystemAccessPermissionContext::AccessTrigger::kOpen,
      FileSystemAccessPermissionContext::HandleType::kDirectory);
  ExpectGetWritePermissionGrant(
      test_dir_info, FileSystemAccessPermissionContext::AccessTrigger::kOpen,
      FileSystemAccessPermissionContext::HandleType::kDirectory, deny_grant_);
  ExpectCheckPathsAgainstEnterprisePolicy();

  auto picker_options = blink::mojom::FilePickerOptions::New(
      blink::mojom::TypeSpecificFilePickerOptionsUnion::
          NewDirectoryPickerOptions(blink::mojom::DirectoryPickerOptions::New(
              blink::mojom::FileSystemAccessPermissionMode::kReadWrite)),
      /*starting_directory_id=*/std::string(),
      blink::mojom::FilePickerStartInOptionsUnionPtr());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         std::vector<blink::mojom::FileSystemAccessEntryPtr>>
      future;
  manager_remote->ChooseEntries(std::move(picker_options),
                                future.GetCallback());
  ASSERT_TRUE(future.Wait());

  auto& [error, entries] = future.Get();
  EXPECT_EQ(error->status, blink::mojom::FileSystemAccessStatus::kOk);
  ASSERT_EQ(entries.size(), 1u);
  ASSERT_TRUE(entries[0]->entry_handle->is_directory());
  mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle> handle(
      std::move(entries[0]->entry_handle->get_directory()));

  EXPECT_EQ(
      PermissionStatus::GRANTED,
      GetPermissionStatusSync(
          blink::mojom::FileSystemAccessPermissionMode::kRead, handle.get()));
  EXPECT_EQ(PermissionStatus::DENIED,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kReadWrite,
                handle.get()));
}

TEST_F(FileSystemAccessManagerImplTest,
       ChooseEntries_OpenDirectory_EnterpriseBlock) {
  PathInfo test_dir_info(dir_.GetPath());

  manager_->SetFilePickerResultForTesting(test_dir_info);

  static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  mojo::Remote<blink::mojom::FileSystemAccessManager> manager_remote;
  FileSystemAccessManagerImpl::BindingContext binding_context = {
      kTestStorageKey, kTestURL,
      web_contents_->GetPrimaryMainFrame()->GetGlobalId()};
  manager_->BindReceiver(binding_context,
                         manager_remote.BindNewPipeAndPassReceiver());

  ExpectShowFilePicker();
  ExpectConfirmSensitiveEntryAccess(
      test_dir_info,
      FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed,
      FileSystemAccessPermissionContext::AccessTrigger::kOpen, {},
      FileSystemAccessPermissionContext::HandleType::kDirectory);
  ExpectCheckPathsAgainstEnterprisePolicy(/*allowed=*/false);

  auto picker_options = blink::mojom::FilePickerOptions::New(
      blink::mojom::TypeSpecificFilePickerOptionsUnion::
          NewDirectoryPickerOptions(blink::mojom::DirectoryPickerOptions::New(
              blink::mojom::FileSystemAccessPermissionMode::kRead)),
      /*starting_directory_id=*/std::string(),
      blink::mojom::FilePickerStartInOptionsUnionPtr());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         std::vector<blink::mojom::FileSystemAccessEntryPtr>>
      future;
  manager_remote->ChooseEntries(std::move(picker_options),
                                future.GetCallback());
  ASSERT_TRUE(future.Wait());
}

// The mount point of a directory picked with showDirectoryPicker() can be
// revoked while the permission prompt is showing, e.g. because the volume is
// unmounted on ChromeOS. The directory's URL can't be cracked after that, so no
// handle should be created for it.
TEST_F(FileSystemAccessManagerImplTest,
       ChooseEntries_OpenDirectory_MountPointRevokedDuringPermissionPrompt) {
  PathInfo test_dir_info(PathType::kExternal,
                         base::FilePath::FromUTF8Unsafe(kTestMountPoint));

  manager_->SetFilePickerResultForTesting(test_dir_info);

  static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  mojo::Remote<blink::mojom::FileSystemAccessManager> manager_remote;
  FileSystemAccessManagerImpl::BindingContext binding_context = {
      kTestStorageKey, kTestURL,
      web_contents_->GetPrimaryMainFrame()->GetGlobalId()};
  manager_->BindReceiver(binding_context,
                         manager_remote.BindNewPipeAndPassReceiver());

  ExpectShowFilePicker(
      /*read_permission=*/true, /*write_permission=*/false, test_dir_info);
  ExpectConfirmSensitiveEntryAccess(
      test_dir_info,
      FileSystemAccessPermissionContext::SensitiveEntryResult::kAllowed,
      FileSystemAccessPermissionContext::AccessTrigger::kOpen, {},
      FileSystemAccessPermissionContext::HandleType::kDirectory);
  ExpectGetWritePermissionGrant(
      test_dir_info, FileSystemAccessPermissionContext::AccessTrigger::kOpen,
      FileSystemAccessPermissionContext::HandleType::kDirectory);
  ExpectCheckPathsAgainstEnterprisePolicy();

  // Revoke the mount point while the read permission is being requested, and
  // then grant the permission.
  auto read_grant =
      base::MakeRefCounted<MockFileSystemAccessPermissionGrant>(allow_grant_);
  EXPECT_CALL(*read_grant,
              RequestPermission_(testing::_, testing::_, testing::_))
      .WillOnce(testing::DoAll(
          [] {
            EXPECT_TRUE(storage::ExternalMountPoints::GetSystemInstance()
                            ->RevokeFileSystem(kTestMountPoint));
          },
          RunOnceCallback<2>(FileSystemAccessPermissionGrant::
                                 PermissionRequestOutcome::kUserGranted)));
  EXPECT_CALL(permission_context_,
              GetReadPermissionGrant(
                  kTestStorageKey.origin(), test_dir_info,
                  FileSystemAccessPermissionContext::HandleType::kDirectory,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(read_grant));

  auto picker_options = blink::mojom::FilePickerOptions::New(
      blink::mojom::TypeSpecificFilePickerOptionsUnion::
          NewDirectoryPickerOptions(blink::mojom::DirectoryPickerOptions::New(
              blink::mojom::FileSystemAccessPermissionMode::kRead)),
      /*starting_directory_id=*/std::string(),
      blink::mojom::FilePickerStartInOptionsUnionPtr());

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         std::vector<blink::mojom::FileSystemAccessEntryPtr>>
      future;
  manager_remote->ChooseEntries(std::move(picker_options),
                                future.GetCallback());
  ASSERT_TRUE(future.Wait());

  auto [error, entries] = future.Take();
  EXPECT_EQ(error->status, blink::mojom::FileSystemAccessStatus::kFileError);
  EXPECT_EQ(error->file_error, base::File::FILE_ERROR_NOT_FOUND);
  EXPECT_TRUE(entries.empty());
}

TEST_F(FileSystemAccessManagerImplTest, ChooseEntries_InvalidStartInID) {
  PathInfo test_dir_info(dir_.GetPath());

  manager_->SetFilePickerResultForTesting(test_dir_info);

  static_cast<TestRenderFrameHost*>(web_contents_->GetPrimaryMainFrame())
      ->SimulateUserActivation();

  mojo::Remote<blink::mojom::FileSystemAccessManager> manager_remote;
  FileSystemAccessManagerImpl::BindingContext binding_context = {
      kTestStorageKey, kTestURL,
      web_contents_->GetPrimaryMainFrame()->GetGlobalId()};
  manager_->BindReceiver(binding_context,
                         manager_remote.BindNewPipeAndPassReceiver());

  // Specifying a `id` with invalid characters should trigger
  // a bad message callback.
  auto picker_options = blink::mojom::FilePickerOptions::New(
      blink::mojom::TypeSpecificFilePickerOptionsUnion::
          NewDirectoryPickerOptions(blink::mojom::DirectoryPickerOptions::New(
              blink::mojom::FileSystemAccessPermissionMode::kRead)),
      /*starting_directory_id=*/"inv*l!d <hars",
      blink::mojom::FilePickerStartInOptionsUnionPtr());

  mojo::test::BadMessageObserver bad_message_observer;
  manager_remote->ChooseEntries(std::move(picker_options), base::DoNothing());
  EXPECT_EQ("Invalid starting directory ID in browser",
            bad_message_observer.WaitForBadMessage());
}

TEST_F(FileSystemAccessManagerImplTest, GetUniqueId) {
  const PathInfo kTestPathInfo(dir_.GetPath().AppendASCII("foo"));
  ASSERT_OK_AND_ASSIGN(auto default_bucket,
                       CreateSandboxFileSystemAndGetDefaultBucket());

  auto grant = base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
      FixedFileSystemAccessPermissionGrant::PermissionStatus::GRANTED,
      kTestPathInfo);

  auto test_url = file_system_context_->CreateCrackedFileSystemURL(
      kTestStorageKey, storage::kFileSystemTypeTemporary, kTestPathInfo.path);
  test_url.SetBucket(default_bucket);

  FileSystemAccessFileHandleImpl file(manager_.get(), binding_context_,
                                      test_url, kTestPathInfo.display_name,
                                      {ask_grant_, ask_grant_});
  auto file_id = manager_->GetUniqueId(file);
  // Ensure a valid ID is provided.
  EXPECT_TRUE(file_id.is_valid());

  // Create a dir handle to the same path. The ID should be different than the
  // ID for the file.
  FileSystemAccessDirectoryHandleImpl dir(manager_.get(), binding_context_,
                                          test_url, {ask_grant_, ask_grant_});
  auto dir_id = manager_->GetUniqueId(dir);
  EXPECT_TRUE(dir_id.is_valid());
  EXPECT_NE(file_id, dir_id);

  // Create a file handle to another path. The ID should be different from
  // either of the other IDs.
  auto other_url = file_system_context_->CreateCrackedFileSystemURL(
      kTestStorageKey, storage::kFileSystemTypeTemporary,
      kTestPathInfo.path.AppendASCII("bar"));
  other_url.SetBucket(default_bucket);
  FileSystemAccessFileHandleImpl other_file(manager_.get(), binding_context_,
                                            other_url, "bar",
                                            {ask_grant_, ask_grant_});
  auto other_id = manager_->GetUniqueId(other_file);
  EXPECT_TRUE(other_id.is_valid());
  EXPECT_NE(other_id, file_id);
  EXPECT_NE(other_id, dir_id);
}

TEST_F(FileSystemAccessManagerImplTest, IsSafePathComponent) {
  // Path components which are allowed everywhere.
  constexpr const char* kSafePathComponents[] = {
      "a", "a.txt", "a b.txt", "My Computer", ".a", "lnk.zip", "lnk", "a.local",
  };

  // Path components which are disallowed everywhere.
  constexpr const char* kAlwaysUnsafePathComponents[] = {
      "", ".", "..", "a/", "a\\", "a\\a", "a/a", "C:\\", "C:/",
  };

  // Path components which are allowed only in sandboxed file systems.
  constexpr const char* kUnsafeLocalPathComponents[] = {
      "...",
      "con",
      "con.zip",
      "NUL",
      "NUL.zip",
      "a.",
      "a\"a",
      "a<a",
      "a>a",
      "a?a",
      "a ",
      "a . .",
      " Computer",
      "My Computer.{a}",
      "My Computer.{20D04FE0-3AEA-1069-A2D8-08002B30309D}",
      "a.lnk",
      "a.url",
      "C:",
  };

  for (const char* component : kSafePathComponents) {
    EXPECT_TRUE(manager_->IsSafePathComponent(storage::kFileSystemTypeTemporary,
                                              component))
        << component;
    EXPECT_TRUE(
        manager_->IsSafePathComponent(storage::kFileSystemTypeLocal, component))
        << component;
    EXPECT_TRUE(manager_->IsSafePathComponent(storage::kFileSystemTypeExternal,
                                              component))
        << component;
  }
  for (const char* component : kAlwaysUnsafePathComponents) {
    EXPECT_FALSE(manager_->IsSafePathComponent(
        storage::kFileSystemTypeTemporary, component))
        << component;
    EXPECT_FALSE(
        manager_->IsSafePathComponent(storage::kFileSystemTypeLocal, component))
        << component;
    EXPECT_FALSE(manager_->IsSafePathComponent(storage::kFileSystemTypeExternal,
                                               component))
        << component;
  }
  for (const char* component : kUnsafeLocalPathComponents) {
    EXPECT_TRUE(manager_->IsSafePathComponent(storage::kFileSystemTypeTemporary,
                                              component))
        << component;
    EXPECT_FALSE(
        manager_->IsSafePathComponent(storage::kFileSystemTypeLocal, component))
        << component;
    EXPECT_FALSE(manager_->IsSafePathComponent(storage::kFileSystemTypeExternal,
                                               component))
        << component;
  }
}

// Verifies that redeeming a first-party `FileSystemAccessTransferToken` with
// `PermissionStatus::GRANTED` inside a third-party `BindingContext` (such as
// via `postMessage` or `StorageAccessHandle.indexedDB`) downgrades
// non-sandboxed file and directory handles to `PermissionStatus::DENIED`, while
// preserving `PermissionStatus::GRANTED` for sandboxed (OPFS) handles.
// TODO(crbug.com/567958637): Disabled due to failures on multiple platforms.
TEST_F(
    FileSystemAccessManagerImplTest,
    DISABLED_GetHandleFromToken_ThirdPartyContextBlocksNonSandboxedReadAndWrite) {
  const blink::StorageKey kThirdPartyStorageKey = blink::StorageKey::Create(
      kTestStorageKey.origin(), net::SchemefulSite(GURL("https://other.com")),
      blink::mojom::AncestorChainBit::kCrossSite);
  const FileSystemAccessManagerImpl::BindingContext third_party_context = {
      kThirdPartyStorageKey, kTestURL, frame_id_};
  mojo::Remote<blink::mojom::FileSystemAccessManager> third_party_manager;
  manager_->BindReceiver(third_party_context,
                         third_party_manager.BindNewPipeAndPassReceiver());

  // 1. Non-sandboxed file token minted in 1P context with GRANTED permissions.
  auto local_file_url = file_system_context_->CreateCrackedFileSystemURL(
      kTestStorageKey, storage::kFileSystemTypeLocal,
      dir_.GetPath().AppendASCII("local_file.txt"));
  FileSystemAccessFileHandleImpl first_party_file(
      manager_.get(), binding_context_, local_file_url, "local_file.txt",
      {allow_grant_, allow_grant_});
  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken>
      file_token_remote;
  manager_->CreateTransferToken(
      first_party_file, file_token_remote.InitWithNewPipeAndPassReceiver());

  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> third_party_file;
  third_party_manager->GetFileHandleFromToken(
      std::move(file_token_remote),
      third_party_file.BindNewPipeAndPassReceiver());
  EXPECT_EQ(PermissionStatus::DENIED,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kRead,
                third_party_file.get()));
  EXPECT_EQ(PermissionStatus::DENIED,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kReadWrite,
                third_party_file.get()));

  // 2. Non-sandboxed directory token minted in 1P context with GRANTED
  // permissions.
  auto local_dir_url = file_system_context_->CreateCrackedFileSystemURL(
      kTestStorageKey, storage::kFileSystemTypeLocal,
      dir_.GetPath().AppendASCII("local_dir"));
  FileSystemAccessDirectoryHandleImpl first_party_dir(
      manager_.get(), binding_context_, local_dir_url,
      {allow_grant_, allow_grant_});
  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken>
      dir_token_remote;
  manager_->CreateTransferToken(
      first_party_dir, dir_token_remote.InitWithNewPipeAndPassReceiver());

  mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle> third_party_dir;
  third_party_manager->GetDirectoryHandleFromToken(
      std::move(dir_token_remote),
      third_party_dir.BindNewPipeAndPassReceiver());
  EXPECT_EQ(PermissionStatus::DENIED,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kRead,
                third_party_dir.get()));
  EXPECT_EQ(PermissionStatus::DENIED,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kReadWrite,
                third_party_dir.get()));

  // 3. Sandboxed (OPFS) file token redeemed in 3P context retains GRANTED.
  ASSERT_OK_AND_ASSIGN(auto default_bucket,
                       CreateSandboxFileSystemAndGetDefaultBucket());
  auto sandboxed_url = file_system_context_->CreateCrackedFileSystemURL(
      kTestStorageKey, storage::kFileSystemTypeTemporary,
      base::FilePath::FromUTF8Unsafe("opfs_file.txt"));
  sandboxed_url.SetBucket(default_bucket);
  FileSystemAccessFileHandleImpl sandboxed_file(
      manager_.get(), binding_context_, sandboxed_url, "opfs_file.txt",
      {allow_grant_, allow_grant_});
  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken>
      sandboxed_token_remote;
  manager_->CreateTransferToken(
      sandboxed_file, sandboxed_token_remote.InitWithNewPipeAndPassReceiver());

  mojo::Remote<blink::mojom::FileSystemAccessFileHandle>
      third_party_sandboxed_file;
  third_party_manager->GetFileHandleFromToken(
      std::move(sandboxed_token_remote),
      third_party_sandboxed_file.BindNewPipeAndPassReceiver());
  EXPECT_EQ(PermissionStatus::GRANTED,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kRead,
                third_party_sandboxed_file.get()));
  EXPECT_EQ(PermissionStatus::GRANTED,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kReadWrite,
                third_party_sandboxed_file.get()));
}

// Verifies that a native file handle deserialized with a first-party storage
// key, as `BucketContext` does for unpartitioned IndexedDB reached through
// `document.requestStorageAccess({indexedDB: true})`, is not readable once
// redeemed in a third-party `BindingContext`, even if the origin holds
// `PermissionStatus::GRANTED`.
TEST_F(FileSystemAccessManagerImplTest,
       DeserializeHandle_FirstPartyKey_RedeemedInThirdPartyContext_Denied) {
  const PathInfo kTestPathInfo(dir_.GetPath().AppendASCII("foo"));
  auto grant = base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
      FixedFileSystemAccessPermissionGrant::PermissionStatus::GRANTED,
      kTestPathInfo);

  // The first-party origin holds GRANTED for both the initial open and the
  // later load from storage.
  EXPECT_CALL(permission_context_,
              GetReadPermissionGrant(kTestStorageKey.origin(), kTestPathInfo,
                                     HandleType::kFile, testing::_))
      .WillRepeatedly(testing::Return(grant));
  EXPECT_CALL(permission_context_,
              GetWritePermissionGrant(kTestStorageKey.origin(), kTestPathInfo,
                                      HandleType::kFile, testing::_))
      .WillRepeatedly(testing::Return(grant));

  blink::mojom::FileSystemAccessEntryPtr entry =
      manager_->CreateFileEntryFromPath(
          binding_context_, kTestPathInfo,
          FileSystemAccessPermissionContext::AccessTrigger::kOpen,
          FileSystemAccessEntryFactory::SensitiveEntryReadCheck::kEnforce);
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> handle(
      std::move(entry->entry_handle->get_file()));
  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token_remote;
  handle->Transfer(token_remote.InitWithNewPipeAndPassReceiver());

  // Serialize, then deserialize with the first-party storage key.
  base::test::TestFuture<std::vector<uint8_t>> serialize_future;
  manager_->SerializeHandle(
      kTestStorageKey, std::move(token_remote),
      serialize_future.GetCallback<const std::vector<uint8_t>&>());
  std::vector<uint8_t> serialized = serialize_future.Take();
  ASSERT_FALSE(serialized.empty());
  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken>
      deserialized_token;
  manager_->DeserializeHandle(
      kTestStorageKey, serialized,
      deserialized_token.InitWithNewPipeAndPassReceiver());

  // Redeem the token in a third-party context.
  const blink::StorageKey kThirdPartyStorageKey = blink::StorageKey::Create(
      kTestStorageKey.origin(), net::SchemefulSite(GURL("https://other.com")),
      blink::mojom::AncestorChainBit::kCrossSite);
  const FileSystemAccessManagerImpl::BindingContext third_party_context = {
      kThirdPartyStorageKey, kTestURL, frame_id_};
  mojo::Remote<blink::mojom::FileSystemAccessManager> third_party_manager;
  manager_->BindReceiver(third_party_context,
                         third_party_manager.BindNewPipeAndPassReceiver());
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> third_party_file;
  third_party_manager->GetFileHandleFromToken(
      std::move(deserialized_token),
      third_party_file.BindNewPipeAndPassReceiver());

  EXPECT_EQ(PermissionStatus::DENIED,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kRead,
                third_party_file.get()));
  EXPECT_EQ(PermissionStatus::DENIED,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kReadWrite,
                third_party_file.get()));
}

// Verifies that a native file handle deserialized with a first-party storage
// key and redeemed in a worker `BindingContext` that has a first-party
// `StorageKey` but `is_third_party_context = true` (such as a `SharedWorker`
// created via `StorageAccessHandle.SharedWorker()` or with
// `sameSiteCookies: 'none'`) is downgraded to `PermissionStatus::DENIED`,
// while a sandboxed (OPFS) file handle retains `PermissionStatus::GRANTED`.
TEST_F(
    FileSystemAccessManagerImplTest,
    DeserializeHandle_FirstPartyKey_RedeemedInStorageAccessWorkerContext_Denied) {
  const PathInfo kTestPathInfo(dir_.GetPath().AppendASCII("foo"));
  auto grant = base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
      FixedFileSystemAccessPermissionGrant::PermissionStatus::GRANTED,
      kTestPathInfo);

  EXPECT_CALL(permission_context_,
              GetReadPermissionGrant(kTestStorageKey.origin(), kTestPathInfo,
                                     HandleType::kFile, testing::_))
      .WillRepeatedly(testing::Return(grant));
  EXPECT_CALL(permission_context_,
              GetWritePermissionGrant(kTestStorageKey.origin(), kTestPathInfo,
                                      HandleType::kFile, testing::_))
      .WillRepeatedly(testing::Return(grant));

  blink::mojom::FileSystemAccessEntryPtr entry =
      manager_->CreateFileEntryFromPath(
          binding_context_, kTestPathInfo,
          FileSystemAccessPermissionContext::AccessTrigger::kOpen,
          FileSystemAccessEntryFactory::SensitiveEntryReadCheck::kEnforce);
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> handle(
      std::move(entry->entry_handle->get_file()));
  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken> token_remote;
  handle->Transfer(token_remote.InitWithNewPipeAndPassReceiver());

  // Serialize, then deserialize with the first-party storage key.
  base::test::TestFuture<std::vector<uint8_t>> serialize_future;
  manager_->SerializeHandle(
      kTestStorageKey, std::move(token_remote),
      serialize_future.GetCallback<const std::vector<uint8_t>&>());
  std::vector<uint8_t> serialized = serialize_future.Take();
  ASSERT_FALSE(serialized.empty());
  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken>
      deserialized_token;
  manager_->DeserializeHandle(
      kTestStorageKey, serialized,
      deserialized_token.InitWithNewPipeAndPassReceiver());

  // Redeem the token in a worker BindingContext that has a first-party
  // StorageKey but `is_third_party_context = true` (as bound by
  // `SharedWorkerHost` when `DoesRequireCrossSiteRequestForCookies()` is true).
  const FileSystemAccessManagerImpl::BindingContext saa_worker_context(
      kTestStorageKey, kTestURL, binding_context_.process_id(),
      /*is_third_party_context=*/true);
  EXPECT_TRUE(saa_worker_context.storage_key.IsFirstPartyContext());
  EXPECT_TRUE(saa_worker_context.is_third_party_context);

  mojo::Remote<blink::mojom::FileSystemAccessManager> saa_worker_manager;
  manager_->BindReceiver(saa_worker_context,
                         saa_worker_manager.BindNewPipeAndPassReceiver());
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> saa_worker_file;
  saa_worker_manager->GetFileHandleFromToken(
      std::move(deserialized_token),
      saa_worker_file.BindNewPipeAndPassReceiver());

  EXPECT_EQ(PermissionStatus::DENIED,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kRead,
                saa_worker_file.get()));
  EXPECT_EQ(PermissionStatus::DENIED,
            GetPermissionStatusSync(
                blink::mojom::FileSystemAccessPermissionMode::kReadWrite,
                saa_worker_file.get()));
}

TEST_F(FileSystemAccessManagerImplTest,
       DeserializeHandleAttachesLocalRootScope) {
  const base::FilePath target_file = dir_.GetPath().AppendASCII("doc.txt");
  const PathInfo test_path_info(target_file);
  auto grant = base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
      FixedFileSystemAccessPermissionGrant::PermissionStatus::GRANTED,
      test_path_info);
  EXPECT_CALL(permission_context_,
              GetReadPermissionGrant(kTestStorageKey.origin(), test_path_info,
                                     HandleType::kFile, testing::_))
      .WillOnce(testing::Return(grant));
  EXPECT_CALL(permission_context_,
              GetWritePermissionGrant(kTestStorageKey.origin(), test_path_info,
                                      HandleType::kFile, testing::_))
      .WillOnce(testing::Return(grant));

  FileSystemAccessTransferTokenImpl* token = DeserializeAndResolveToken(
      MakeHandleData(FileSystemAccessHandleData::kFile, target_file));
  ASSERT_TRUE(token);
  ASSERT_TRUE(token->url().local_root_scope().has_value());
  EXPECT_EQ(token->url().local_root_scope()->root_path(),
            target_file.NormalizePathSeparators().StripTrailingSeparators());
  EXPECT_TRUE(token->url().local_root_scope()->canonical_root_parent().empty());
}

#if BUILDFLAG(IS_POSIX)
TEST_F(FileSystemAccessManagerImplTest,
       DeserializeHandleRetainsInMemoryCanonicalRootParent) {
  const base::FilePath parent_dir = dir_.GetPath().AppendASCII("parent");
  const base::FilePath evil_dir = dir_.GetPath().AppendASCII("evil");
  ASSERT_TRUE(base::CreateDirectory(parent_dir));
  ASSERT_TRUE(base::CreateDirectory(evil_dir));
  const base::FilePath target_file = parent_dir.AppendASCII("doc.txt");
  ASSERT_TRUE(base::WriteFile(target_file, "safe"));
  ASSERT_TRUE(base::WriteFile(evil_dir.AppendASCII("doc.txt"), "evil"));

  base::FilePath expected_canonical_parent;
  ASSERT_TRUE(base::NormalizeFilePath(parent_dir, &expected_canonical_parent));

  const PathInfo test_path_info(target_file);
  mojo::PendingRemote<blink::mojom::FileSystemAccessDataTransferToken>
      dnd_token;
  manager_->CreateFileSystemAccessDataTransferToken(
      test_path_info, binding_context_.process_id(),
      dnd_token.InitWithNewPipeAndPassReceiver());

  EXPECT_CALL(permission_context_,
              GetReadPermissionGrant(kTestStorageKey.origin(), test_path_info,
                                     HandleType::kFile, testing::_))
      .WillRepeatedly(testing::Return(allow_grant_));
  EXPECT_CALL(permission_context_,
              GetWritePermissionGrant(kTestStorageKey.origin(), test_path_info,
                                      HandleType::kFile, testing::_))
      .WillRepeatedly(testing::Return(allow_grant_));

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         blink::mojom::FileSystemAccessEntryPtr>
      entry_future;
  manager_remote_->GetEntryFromDataTransferToken(std::move(dnd_token),
                                                 entry_future.GetCallback());
  ASSERT_EQ(entry_future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kOk);
  mojo::Remote<blink::mojom::FileSystemAccessFileHandle> file_handle(
      std::move(std::get<1>(entry_future.Take())->entry_handle->get_file()));

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken>
      transfer_token;
  file_handle->Transfer(transfer_token.InitWithNewPipeAndPassReceiver());
  FileSystemAccessTransferTokenImpl* token =
      SerializeAndDeserializeToken(std::move(transfer_token));
  ASSERT_TRUE(token);
  ASSERT_TRUE(token->url().local_root_scope().has_value());
  EXPECT_EQ(token->url().local_root_scope()->canonical_root_parent(),
            expected_canonical_parent);
  EXPECT_TRUE(storage::LocalFileUtil::IsValidLocalPath(token->url()));

  ASSERT_TRUE(base::DeletePathRecursively(parent_dir));
  ASSERT_TRUE(base::CreateSymbolicLink(evil_dir, parent_dir));
  EXPECT_FALSE(storage::LocalFileUtil::IsValidLocalPath(token->url()));
}
#endif  // BUILDFLAG(IS_POSIX)

TEST_F(FileSystemAccessManagerImplTest,
       BlockedDataTransferDirectoryDoesNotCacheCanonicalRootParent) {
  const base::FilePath blocked_dir = dir_.GetPath().AppendASCII("blocked_dir");
  ASSERT_TRUE(base::CreateDirectory(blocked_dir));
  const PathInfo test_path_info(blocked_dir);

  mojo::PendingRemote<blink::mojom::FileSystemAccessDataTransferToken>
      dnd_token;
  manager_->CreateFileSystemAccessDataTransferToken(
      test_path_info, binding_context_.process_id(),
      dnd_token.InitWithNewPipeAndPassReceiver());

  EXPECT_CALL(
      permission_context_,
      ConfirmSensitiveEntryAccess_(
          kTestStorageKey.origin(), test_path_info, HandleType::kDirectory,
          FileSystemAccessPermissionContext::AccessTrigger::kDragAndDrop,
          frame_id_, testing::_))
      .WillOnce(RunOnceCallback<5>(
          FileSystemAccessPermissionContext::SensitiveEntryResult::kAbort));

  base::test::TestFuture<blink::mojom::FileSystemAccessErrorPtr,
                         blink::mojom::FileSystemAccessEntryPtr>
      entry_future;
  manager_remote_->GetEntryFromDataTransferToken(std::move(dnd_token),
                                                 entry_future.GetCallback());
  EXPECT_EQ(entry_future.Get<0>()->status,
            blink::mojom::FileSystemAccessStatus::kOperationAborted);

  EXPECT_CALL(permission_context_,
              GetReadPermissionGrant(kTestStorageKey.origin(), test_path_info,
                                     HandleType::kDirectory, testing::_))
      .WillOnce(testing::Return(allow_grant_));
  EXPECT_CALL(permission_context_,
              GetWritePermissionGrant(kTestStorageKey.origin(), test_path_info,
                                      HandleType::kDirectory, testing::_))
      .WillOnce(testing::Return(allow_grant_));

  FileSystemAccessTransferTokenImpl* token = DeserializeAndResolveToken(
      MakeHandleData(FileSystemAccessHandleData::kDirectory, blocked_dir));
  ASSERT_TRUE(token);
  ASSERT_TRUE(token->url().local_root_scope().has_value());
  EXPECT_TRUE(token->url().local_root_scope()->canonical_root_parent().empty());
}

TEST_F(FileSystemAccessManagerImplTest,
       CreateDirectoryEntryFromPathAttachesLocalRootScope) {
  const base::FilePath launched_dir = dir_.GetPath().AppendASCII("launched");
  ASSERT_TRUE(base::CreateDirectory(launched_dir));
  const PathInfo test_path_info(launched_dir);

  EXPECT_CALL(permission_context_,
              GetReadPermissionGrant(kTestStorageKey.origin(), test_path_info,
                                     HandleType::kDirectory, testing::_))
      .WillOnce(testing::Return(allow_grant_));
  EXPECT_CALL(permission_context_,
              GetWritePermissionGrant(kTestStorageKey.origin(), test_path_info,
                                      HandleType::kDirectory, testing::_))
      .WillOnce(testing::Return(allow_grant_));

  blink::mojom::FileSystemAccessEntryPtr entry =
      manager_->CreateDirectoryEntryFromPath(
          binding_context_, test_path_info,
          FileSystemAccessEntryFactory::AccessTrigger::kOpen);
  ASSERT_TRUE(entry);
  ASSERT_TRUE(entry->entry_handle->is_directory());
  mojo::Remote<blink::mojom::FileSystemAccessDirectoryHandle> dir_handle(
      std::move(entry->entry_handle->get_directory()));

  mojo::PendingRemote<blink::mojom::FileSystemAccessTransferToken>
      transfer_token;
  dir_handle->Transfer(transfer_token.InitWithNewPipeAndPassReceiver());
  base::test::TestFuture<std::optional<storage::FileSystemURL>> url_future;
  manager_->ResolveTransferToken(std::move(transfer_token),
                                 url_future.GetCallback());
  ASSERT_TRUE(url_future.Get().has_value());
  ASSERT_TRUE(url_future.Get()->local_root_scope().has_value());
  EXPECT_EQ(url_future.Get()->local_root_scope()->root_path(),
            launched_dir.NormalizePathSeparators().StripTrailingSeparators());
}

}  // namespace content
