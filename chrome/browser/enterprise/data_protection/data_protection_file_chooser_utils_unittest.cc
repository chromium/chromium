// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/data_protection/data_protection_file_chooser_utils.h"

#include <initializer_list>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_delegate.h"
#include "chrome/browser/enterprise/connectors/analysis/files_request_handler.h"
#include "chrome/browser/enterprise/connectors/test/deep_scanning_test_utils.h"
#include "chrome/browser/enterprise/connectors/test/fake_content_analysis_delegate.h"
#include "chrome/browser/policy/dm_token_utils.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/enterprise/common/proto/connectors.pb.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/clipboard_request_handler.h"
#include "components/enterprise/connectors/core/common.h"
#include "components/policy/core/common/cloud/dm_token.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/test/scoped_feature_list.h"
#include "components/enterprise/connectors/core/features.h"
#else
#include "chrome/browser/enterprise/connectors/analysis/page_print_request_handler.h"
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)
#include <memory>

#include "chrome/browser/ash/file_manager/fileapi_util.h"
#include "chrome/browser/ash/fusebox/fusebox_server.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/storage_partition.h"
#include "storage/browser/file_system/external_mount_points.h"
#include "storage/browser/file_system/file_system_context.h"
#include "storage/browser/file_system/file_system_url.h"
#include "url/origin.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace enterprise_data_protection {

namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

base::FilePath FakeFilePath(std::string_view name) {
  return base::FilePath(FILE_PATH_LITERAL("/test_data")).AppendASCII(name);
}

std::vector<blink::mojom::FileChooserFileInfoPtr> MakeNativeFiles(
    std::initializer_list<base::FilePath> paths) {
  std::vector<blink::mojom::FileChooserFileInfoPtr> files;
  files.reserve(paths.size());
  for (const auto& path : paths) {
    files.push_back(blink::mojom::FileChooserFileInfo::NewNativeFile(
        blink::mojom::NativeFileInfo::New(path, path.BaseName().AsUTF16Unsafe(),
                                          std::vector<std::u16string>())));
  }
  return files;
}

TEST(DataProtectionFileChooserUtilsTest, FilterFiles_NoFiles) {
  std::vector<bool> paths_results;
  std::vector<blink::mojom::FileChooserFileInfoPtr> files =
      FilterFileChooserFilesAfterContentAnalysisForTesting(
          nullptr, blink::mojom::FileChooserParams::Mode::kOpen, {},
          paths_results);

  EXPECT_THAT(files, IsEmpty());
}

TEST(DataProtectionFileChooserUtilsTest, FilterFiles_OneOKFile) {
  std::vector<bool> paths_results = {true};
  std::vector<blink::mojom::FileChooserFileInfoPtr> files =
      FilterFileChooserFilesAfterContentAnalysisForTesting(
          nullptr, blink::mojom::FileChooserParams::Mode::kOpen,
          MakeNativeFiles({FakeFilePath("foo.doc")}), paths_results);

  EXPECT_EQ(1u, files.size());
}

TEST(DataProtectionFileChooserUtilsTest, FilterFiles_TwoOKFiles) {
  std::vector<bool> paths_results = {true, true};
  std::vector<blink::mojom::FileChooserFileInfoPtr> files =
      FilterFileChooserFilesAfterContentAnalysisForTesting(
          nullptr, blink::mojom::FileChooserParams::Mode::kOpenMultiple,
          MakeNativeFiles({FakeFilePath("foo.doc"), FakeFilePath("bar.doc")}),
          paths_results);

  EXPECT_EQ(2u, files.size());
}

TEST(DataProtectionFileChooserUtilsTest, FilterFiles_TwoBadFiles) {
  std::vector<bool> paths_results = {false, false};
  std::vector<blink::mojom::FileChooserFileInfoPtr> files =
      FilterFileChooserFilesAfterContentAnalysisForTesting(
          nullptr, blink::mojom::FileChooserParams::Mode::kOpenMultiple,
          MakeNativeFiles({FakeFilePath("foo.doc"), FakeFilePath("bar.doc")}),
          paths_results);

  EXPECT_THAT(files, IsEmpty());
}

TEST(DataProtectionFileChooserUtilsTest, FilterFiles_OKBadFiles) {
  std::vector<bool> paths_results = {false, true};
  std::vector<blink::mojom::FileChooserFileInfoPtr> files =
      FilterFileChooserFilesAfterContentAnalysisForTesting(
          nullptr, blink::mojom::FileChooserParams::Mode::kOpenMultiple,
          MakeNativeFiles({FakeFilePath("foo.doc"), FakeFilePath("bar.doc")}),
          paths_results);

  ASSERT_EQ(1u, files.size());
  EXPECT_EQ(FakeFilePath("bar.doc"), files[0]->get_native_file()->file_path);
}

TEST(DataProtectionFileChooserUtilsTest, FilterFiles_FolderUpload_OK) {
  std::vector<bool> paths_results = {true, true};
  std::vector<blink::mojom::FileChooserFileInfoPtr> files =
      FilterFileChooserFilesAfterContentAnalysisForTesting(
          nullptr, blink::mojom::FileChooserParams::Mode::kUploadFolder,
          MakeNativeFiles({FakeFilePath("foo.doc"), FakeFilePath("bar.doc")}),
          paths_results);

  EXPECT_EQ(2u, files.size());
}

TEST(DataProtectionFileChooserUtilsTest, FilterFiles_FolderUpload_Bad) {
  std::vector<bool> paths_results = {false, false};
  std::vector<blink::mojom::FileChooserFileInfoPtr> files =
      FilterFileChooserFilesAfterContentAnalysisForTesting(
          nullptr, blink::mojom::FileChooserParams::Mode::kUploadFolder,
          MakeNativeFiles({FakeFilePath("foo.doc"), FakeFilePath("bar.doc")}),
          paths_results);

  EXPECT_THAT(files, IsEmpty());
}

TEST(DataProtectionFileChooserUtilsTest, FilterFiles_FolderUpload_OKBad) {
  std::vector<bool> paths_results = {true, false};
  std::vector<blink::mojom::FileChooserFileInfoPtr> files =
      FilterFileChooserFilesAfterContentAnalysisForTesting(
          nullptr, blink::mojom::FileChooserParams::Mode::kUploadFolder,
          MakeNativeFiles({FakeFilePath("foo.doc"), FakeFilePath("bar.doc")}),
          paths_results);

  // Files should be cleared and all verdicts marked as blocked.
  EXPECT_THAT(files, IsEmpty());
  EXPECT_THAT(paths_results, ElementsAre(false, false));
}

#if BUILDFLAG(IS_ANDROID)
TEST(DataProtectionFileChooserUtilsTest, FilterFiles_ContentUriFile) {
  base::FilePath content_uri_1(
      FILE_PATH_LITERAL("content://media/external/file/101"));
  base::FilePath content_uri_2(
      FILE_PATH_LITERAL("content://media/external/file/102"));
  std::vector<bool> paths_results = {false, true};

  std::vector<blink::mojom::FileChooserFileInfoPtr> files =
      FilterFileChooserFilesAfterContentAnalysisForTesting(
          nullptr, blink::mojom::FileChooserParams::Mode::kOpenMultiple,
          MakeNativeFiles({content_uri_1, content_uri_2}), paths_results);

  ASSERT_EQ(1u, files.size());
  EXPECT_EQ(content_uri_2, files[0]->get_native_file()->file_path);
}
#endif  // BUILDFLAG(IS_ANDROID)

class DataProtectionFileChooserUtilsPolicyTest
    : public ChromeRenderViewHostTestHarness {
 public:
  DataProtectionFileChooserUtilsPolicyTest() {
#if BUILDFLAG(IS_ANDROID)
    feature_list_.InitAndEnableFeature(
        enterprise_connectors::kEnableFileAttachedEnterpriseScanOnClank);
#endif  // BUILDFLAG(IS_ANDROID)
  }

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    NavigateAndCommit(GURL("https://example.com"));
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());

    policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
    enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
        base::BindRepeating(
            &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
            base::DoNothing(),
            base::BindRepeating(
                &DataProtectionFileChooserUtilsPolicyTest::ScanStatus,
                base::Unretained(this)),
            "dm_token"));
    enterprise_connectors::ContentAnalysisDelegate::DisableUIForTesting();
  }

  void TearDown() override {
    enterprise_connectors::ContentAnalysisDelegate::ResetFactoryForTesting();
    enterprise_connectors::ContentAnalysisDelegate::EnableUIAfterTesting();
    enterprise_connectors::FilesRequestHandler::ResetFactoryForTesting();
    enterprise_connectors::ClipboardRequestHandler::ResetFactoryForTesting();
#if !BUILDFLAG(IS_ANDROID)
    enterprise_connectors::PagePrintRequestHandler::ResetFactoryForTesting();
#endif  // !BUILDFLAG(IS_ANDROID)
    policy::SetDMTokenForTesting(policy::DMToken::CreateEmptyToken());
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  void EnablePolicy() {
    static constexpr char kPolicy[] = R"({
      "service_provider": "google",
      "enable": [{"url_list": ["*"], "tags": ["dlp"]}],
      "block_until_verdict": 1
    })";
    enterprise_connectors::test::SetAnalysisConnector(
        profile()->GetPrefs(), enterprise_connectors::FILE_ATTACHED, kPolicy);
  }

  base::FilePath CreateFile(std::string_view name) {
    base::FilePath path = temp_dir_.GetPath().AppendASCII(name);
    EXPECT_TRUE(base::WriteFile(path, "file content"));
    return path;
  }

  std::vector<blink::mojom::FileChooserFileInfoPtr> CheckFiles(
      std::initializer_list<base::FilePath> paths) {
    scan_count_ = 0;
    base::test::TestFuture<std::vector<blink::mojom::FileChooserFileInfoPtr>>
        future;
    CheckFileChooserFilesAllowedByPolicy(
        main_rfh(), MakeNativeFiles(paths),
        blink::mojom::FileChooserParams::Mode::kOpenMultiple,
        future.GetCallback());
    return future.Take();
  }

  std::set<base::FilePath> blocked_files_;
  int scan_count_ = 0;

 private:
  enterprise_connectors::ContentAnalysisResponse ScanStatus(
      const std::string& contents,
      const base::FilePath& path) {
    ++scan_count_;
    using FakeDelegate =
        enterprise_connectors::test::FakeContentAnalysisDelegate;
    if (blocked_files_.contains(path)) {
      return FakeDelegate::DlpResponse(
          enterprise_connectors::ContentAnalysisResponse::Result::SUCCESS,
          "block_rule",
          enterprise_connectors::ContentAnalysisResponse::Result::
              TriggeredRule::BLOCK);
    }
    return FakeDelegate::SuccessfulResponse({"dlp"});
  }

#if BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList feature_list_;
#endif  // BUILDFLAG(IS_ANDROID)
  base::ScopedTempDir temp_dir_;
};

TEST_F(DataProtectionFileChooserUtilsPolicyTest, NoPolicyAllowsAllFiles) {
  base::FilePath foo = CreateFile("foo.txt");
  blocked_files_.insert(foo);

  std::vector<blink::mojom::FileChooserFileInfoPtr> files = CheckFiles({foo});

  EXPECT_EQ(scan_count_, 0);
  ASSERT_EQ(files.size(), 1u);
  EXPECT_EQ(files[0]->get_native_file()->file_path, foo);
}

TEST_F(DataProtectionFileChooserUtilsPolicyTest, FiltersBlockedFiles) {
  EnablePolicy();
  base::FilePath blocked = CreateFile("blocked.txt");
  base::FilePath allowed = CreateFile("allowed.txt");
  blocked_files_.insert(blocked);

  std::vector<blink::mojom::FileChooserFileInfoPtr> files =
      CheckFiles({blocked, allowed});

  EXPECT_EQ(scan_count_, 2);
  ASSERT_EQ(files.size(), 1u);
  EXPECT_EQ(files[0]->get_native_file()->file_path, allowed);
}

TEST_F(DataProtectionFileChooserUtilsPolicyTest,
       DroppedDelegateCallbackReturnsEmpty) {
  EnablePolicy();
  base::FilePath foo = CreateFile("foo.txt");

  // Simulate `ContentAnalysisDialogController` destroying the delegate without
  // invoking its completion callback (e.g., on `PrimaryPageChanged()`).
  base::RunLoop delegate_deleted;
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindLambdaForTesting(
          [quit_closure = delegate_deleted.QuitClosure()](
              content::WebContents* web_contents,
              enterprise_connectors::ContentAnalysisDelegate::Data data,
              enterprise_connectors::ContentAnalysisDelegate::CompletionCallback
                  callback,
              enterprise_connectors::DeepScanAccessPoint access_point) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                Create(quit_closure,
                       base::BindRepeating([](const std::string&,
                                              const base::FilePath&) {
                         return enterprise_connectors::test::
                             FakeContentAnalysisDelegate::SuccessfulResponse(
                                 {"dlp"});
                       }),
                       "dm_token", web_contents, std::move(data),
                       base::DoNothing(), access_point);
          }));

  std::vector<blink::mojom::FileChooserFileInfoPtr> files = CheckFiles({foo});
  delegate_deleted.Run();
  EXPECT_TRUE(files.empty());
}

#if BUILDFLAG(IS_CHROMEOS)

class FakeFuseboxDelegate : public fusebox::Server::Delegate {
 public:
  FakeFuseboxDelegate() = default;
  void OnRegisterFSURLPrefix(const std::string& subdir) override {}
  void OnUnregisterFSURLPrefix(const std::string& subdir) override {}
};

struct FuseboxFileParams {
  base::FilePath::StringViewType virtual_path;
  base::FilePath::StringViewType expected_fusebox_path;
};

class MaybeSubstituteFuseboxFilePathParamTest
    : public ChromeRenderViewHostTestHarness,
      public testing::WithParamInterface<FuseboxFileParams> {
 public:
  MaybeSubstituteFuseboxFilePathParamTest() = default;

 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    // Register fake mount points.
    storage::ExternalMountPoints::GetSystemInstance()->RegisterFileSystem(
        "fake_mount", storage::kFileSystemTypeProvided,
        storage::FileSystemMountOption(),
        base::FilePath(FILE_PATH_LITERAL("/media/archive/fake_mount")));
    storage::ExternalMountPoints::GetSystemInstance()->RegisterFileSystem(
        "not_backed_mount", storage::kFileSystemTypeProvided,
        storage::FileSystemMountOption(),
        base::FilePath(FILE_PATH_LITERAL("/media/archive/not_backed_mount")));

    fusebox_server_ =
        std::make_unique<fusebox::Server>(&fake_fusebox_delegate_);
    fusebox_server_->RegisterFSURLPrefix(
        "fake_mount", "filesystem:chrome://file-manager/external/fake_mount",
        /*read_only=*/false);
  }

  void TearDown() override {
    storage::ExternalMountPoints::GetSystemInstance()->RevokeFileSystem(
        "fake_mount");
    storage::ExternalMountPoints::GetSystemInstance()->RevokeFileSystem(
        "not_backed_mount");
    fusebox_server_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  FakeFuseboxDelegate fake_fusebox_delegate_;
  std::unique_ptr<fusebox::Server> fusebox_server_;
};

TEST_P(MaybeSubstituteFuseboxFilePathParamTest, ConvertVirtualFile) {
  storage::FileSystemContext* context =
      profile()
          ->GetStoragePartition(main_rfh()->GetSiteInstance())
          ->GetFileSystemContext();

  base::FilePath virtual_path(GetParam().virtual_path);
  url::Origin origin = url::Origin::Create(GURL("chrome://file-manager"));
  file_manager::util::FileSystemURLAndHandle isolated_url_and_handle =
      file_manager::util::CreateIsolatedURLFromVirtualPath(*context, origin,
                                                           virtual_path);

  blink::mojom::FileSystemFileInfo fs_info;
  fs_info.url = isolated_url_and_handle.url.ToGURL();

  base::FilePath result =
      MaybeSubstituteFuseboxFilePathForTesting(main_rfh(), fs_info);

  EXPECT_EQ(base::FilePath(GetParam().expected_fusebox_path), result);
}

TEST_P(MaybeSubstituteFuseboxFilePathParamTest, FilterFiles) {
  storage::FileSystemContext* context =
      profile()
          ->GetStoragePartition(main_rfh()->GetSiteInstance())
          ->GetFileSystemContext();

  std::vector<blink::mojom::FileChooserFileInfoPtr> orig_files;

  // Add the virtual file.
  base::FilePath virtual_path(GetParam().virtual_path);
  url::Origin origin = url::Origin::Create(GURL("chrome://file-manager"));
  file_manager::util::FileSystemURLAndHandle isolated_url_and_handle =
      file_manager::util::CreateIsolatedURLFromVirtualPath(*context, origin,
                                                           virtual_path);
  auto fs_info = blink::mojom::FileSystemFileInfo::New();
  fs_info->url = isolated_url_and_handle.url.ToGURL();
  orig_files.push_back(
      blink::mojom::FileChooserFileInfo::NewFileSystem(std::move(fs_info)));

  // Add native files.
  base::FilePath blocked_native_path = FakeFilePath("blocked.doc");
  base::FilePath allowed_native_path = FakeFilePath("allowed.doc");
  orig_files.push_back(blink::mojom::FileChooserFileInfo::NewNativeFile(
      blink::mojom::NativeFileInfo::New(blocked_native_path, u"blocked.doc",
                                        std::vector<std::u16string>())));
  orig_files.push_back(blink::mojom::FileChooserFileInfo::NewNativeFile(
      blink::mojom::NativeFileInfo::New(allowed_native_path, u"allowed.doc",
                                        std::vector<std::u16string>())));

  bool virtual_file_is_scanned = !GetParam().expected_fusebox_path.empty();
  std::vector<bool> paths_results;
  if (virtual_file_is_scanned) {
    paths_results.push_back(false);  // blocked
  }
  paths_results.push_back(false);  // blocked
  paths_results.push_back(true);   // allowed

  std::vector<blink::mojom::FileChooserFileInfoPtr> files =
      FilterFileChooserFilesAfterContentAnalysisForTesting(
          main_rfh(), blink::mojom::FileChooserParams::Mode::kOpenMultiple,
          std::move(orig_files), paths_results);

  if (virtual_file_is_scanned) {
    ASSERT_EQ(1u, files.size());
    EXPECT_TRUE(files[0]->is_native_file());
    EXPECT_EQ(allowed_native_path, files[0]->get_native_file()->file_path);
  } else {
    ASSERT_EQ(2u, files.size());
    EXPECT_TRUE(files[0]->is_file_system());
    EXPECT_TRUE(files[1]->is_native_file());
    EXPECT_EQ(allowed_native_path, files[1]->get_native_file()->file_path);
  }
}

constexpr FuseboxFileParams kFuseboxTestCases[] = {
    // Case 0: Virtual file -> Should substitute Fusebox path.
    {.virtual_path = FILE_PATH_LITERAL("fake_mount/virtual_doc.docx"),
     .expected_fusebox_path =
         FILE_PATH_LITERAL("/media/fuse/fusebox/fake_mount/virtual_doc.docx")},
    // Case 1: Virtual file not backed by fusebox -> Should return empty.
    {.virtual_path = FILE_PATH_LITERAL("not_backed_mount/virtual_doc.docx"),
     .expected_fusebox_path = FILE_PATH_LITERAL("")},
};

INSTANTIATE_TEST_SUITE_P(MaybeSubstituteFuseboxFilePath,
                         MaybeSubstituteFuseboxFilePathParamTest,
                         testing::ValuesIn(kFuseboxTestCases));

#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace

}  // namespace enterprise_data_protection
