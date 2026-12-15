// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/file_select_helper.h"

#include <stddef.h>

#include <array>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/path_service.h"
#include "base/process/launch.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "build/build_config.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/web_contents_user_data.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_web_contents_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/test/test_dialog_model_host.h"
#include "ui/shell_dialogs/selected_file_info.h"

using blink::mojom::FileChooserParams;

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/file_manager/fileapi_util.h"
#include "chrome/browser/ash/fusebox/fusebox_server.h"
#include "content/public/browser/storage_partition.h"
#include "storage/browser/file_system/external_mount_points.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_delegate.h"
#include "chrome/browser/enterprise/connectors/test/deep_scanning_test_utils.h"
#include "chrome/browser/enterprise/connectors/test/fake_content_analysis_delegate.h"
#include "chrome/browser/policy/dm_token_utils.h"
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
#include "base/test/android/content_uri_test_utils.h"
#include "components/enterprise/connectors/core/features.h"
#endif  // BUILDFLAG(IS_ANDROID)

#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/content_features.h"
#include "content/public/test/web_contents_tester.h"

namespace {

// A listener that remembers the list of files chosen.  The |files| argument
// to the ctor must outlive the listener.
class TestFileSelectListener : public content::FileSelectListener {
 public:
  explicit TestFileSelectListener(
      std::vector<blink::mojom::FileChooserFileInfoPtr>* files)
      : files_(files) {}

  bool canceled() const { return canceled_; }

 private:
  ~TestFileSelectListener() override = default;
  // content::FileSelectListener overrides.
  void FileSelected(std::vector<blink::mojom::FileChooserFileInfoPtr> files,
                    const base::FilePath& base_dir,
                    blink::mojom::FileChooserParams::Mode mode) override {
    if (files_) {
      *files_ = std::move(files);
    }
  }
  void FileSelectionCanceled() override { canceled_ = true; }

  raw_ptr<std::vector<blink::mojom::FileChooserFileInfoPtr>> files_;
  bool canceled_ = false;
};

class TestWindowBoundsDelegate : public content::WebContentsDelegate {
 public:
  explicit TestWindowBoundsDelegate(const gfx::Rect& window_bounds)
      : window_bounds_(window_bounds) {}

  void set_window_bounds(const gfx::Rect& window_bounds) {
    window_bounds_ = window_bounds;
  }

  std::optional<gfx::Rect> GetWindowBoundsInScreen() override {
    return window_bounds_;
  }

 private:
  gfx::Rect window_bounds_;
};

}  // namespace

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
namespace {

// Fill in the arguments to be passed to the ContentAnalysisCompletionCallback()
// method based on a list of paths and the desired result for each path.
// This function simulates a path either passing the deep scan (status of true)
// or failing (status of false).
void PrepareContentAnalysisCompletionCallbackArgs(
    std::vector<base::FilePath> paths,
    std::vector<bool> status,
    std::vector<blink::mojom::FileChooserFileInfoPtr>* orig_files,
    enterprise_connectors::ContentAnalysisDelegate::Data* data,
    enterprise_connectors::ContentAnalysisDelegate::Result* result) {
  DCHECK_EQ(status.size(), paths.size());

  if (orig_files) {
    for (auto& path : paths) {
      orig_files->push_back(blink::mojom::FileChooserFileInfo::NewNativeFile(
          blink::mojom::NativeFileInfo::New(path,
                                            path.BaseName().AsUTF16Unsafe(),
                                            std::vector<std::u16string>())));
    }
  }

  data->paths = std::move(paths);
  result->paths_results = std::move(status);
}

}  // namespace
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

class FileSelectHelperTest : public testing::Test {
 public:
  FileSelectHelperTest() = default;

  FileSelectHelperTest(const FileSelectHelperTest&) = delete;
  FileSelectHelperTest& operator=(const FileSelectHelperTest&) = delete;

 protected:
  void SetUp() override {
    ASSERT_TRUE(base::PathService::Get(chrome::DIR_TEST_DATA, &data_dir_));
    data_dir_ = data_dir_.AppendASCII("file_select_helper");
    ASSERT_TRUE(base::PathExists(data_dir_));
  }

  std::unique_ptr<ui::TestDialogModelHost> CreateDialogHost(
      scoped_refptr<FileSelectHelper> file_select_helper) {
    base::FilePath dir(FILE_PATH_LITERAL("dir"));
    base::FilePath file1(FILE_PATH_LITERAL("file1"));
    base::FilePath file2(FILE_PATH_LITERAL("file2"));
    std::vector<blink::mojom::FileChooserFileInfoPtr> selected_files;
    std::vector<std::u16string> base_subdirs;
    selected_files.push_back(blink::mojom::FileChooserFileInfo::NewNativeFile(
        blink::mojom::NativeFileInfo::New(file1, u"file1", base_subdirs)));
    selected_files.push_back(blink::mojom::FileChooserFileInfo::NewNativeFile(
        blink::mojom::NativeFileInfo::New(file2, u"file2", base_subdirs)));

    auto model = file_select_helper->CreateConfirmationDialog(
        u"dir", std::move(selected_files),
        base::BindLambdaForTesting(
            [&](std::vector<blink::mojom::FileChooserFileInfoPtr>
                    selected_files) {
              ++callback_count_;
              selected_files_ = std::move(selected_files);
            }));
    return std::make_unique<ui::TestDialogModelHost>(std::move(model));
  }

  // The path to input data used in tests.
  base::FilePath data_dir_;

  std::vector<blink::mojom::FileChooserFileInfoPtr> selected_files_;
  int callback_count_ = 0;
};

TEST_F(FileSelectHelperTest, IsAcceptTypeValid) {
  EXPECT_TRUE(FileSelectHelper::IsAcceptTypeValid("a/b"));
  EXPECT_TRUE(FileSelectHelper::IsAcceptTypeValid("abc/def"));
  EXPECT_TRUE(FileSelectHelper::IsAcceptTypeValid("abc/*"));
  EXPECT_TRUE(FileSelectHelper::IsAcceptTypeValid(".a"));
  EXPECT_TRUE(FileSelectHelper::IsAcceptTypeValid(".abc"));

  EXPECT_FALSE(FileSelectHelper::IsAcceptTypeValid("."));
  EXPECT_FALSE(FileSelectHelper::IsAcceptTypeValid("/"));
  EXPECT_FALSE(FileSelectHelper::IsAcceptTypeValid("ABC/*"));
  EXPECT_FALSE(FileSelectHelper::IsAcceptTypeValid("abc/def "));
}

#if BUILDFLAG(IS_MAC)
TEST_F(FileSelectHelperTest, ZipPackage) {
  // Zip the package.
  const char app_name[] = "CalculatorFake.app";
  base::FilePath src = data_dir_.Append(app_name);
  base::FilePath dest = FileSelectHelper::ZipPackage(src);
  ASSERT_FALSE(dest.empty());
  ASSERT_TRUE(base::PathExists(dest));

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  // Unzip the package into a temporary directory.
  base::CommandLine cl(base::FilePath("/usr/bin/unzip"));
  cl.AppendArg(dest.value().c_str());
  cl.AppendArg("-d");
  cl.AppendArg(temp_dir.GetPath().value().c_str());
  std::string output;
  EXPECT_TRUE(base::GetAppOutput(cl, &output));

  // Verify that several key files haven't changed.
  const auto files_to_verify = std::to_array<std::string_view>({
      "Contents/Info.plist",
      "Contents/MacOS/Calculator",
      "Contents/_CodeSignature/CodeResources",
  });
  for (std::string_view relative_path : files_to_verify) {
    base::FilePath orig_file = src.Append(relative_path);
    base::FilePath final_file =
        temp_dir.GetPath().Append(app_name).Append(relative_path);
    EXPECT_TRUE(base::ContentsEqual(orig_file, final_file));
  }
}

TEST_F(FileSelectHelperTest, ZipPackageSkipsSymlinks) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  // Set up files outside the package that symlinks will point to.
  const std::string outside_contents = "outside";
  base::FilePath outside_file = temp_dir.GetPath().Append("outside_file");
  ASSERT_TRUE(base::WriteFile(outside_file, outside_contents));
  base::FilePath outside_dir = temp_dir.GetPath().Append("outside_dir");
  ASSERT_TRUE(base::CreateDirectory(outside_dir));
  ASSERT_TRUE(base::WriteFile(outside_dir.Append("secret"), outside_contents));

  // Set up a package containing regular files and symlinks:
  // - Symlinks pointing to files/dirs outside the package.
  // - Symlinks pointing to files inside the package.
  const char app_name[] = "Fake.app";
  base::FilePath package = temp_dir.GetPath().Append(app_name);
  base::FilePath contents = package.Append("Contents");
  ASSERT_TRUE(base::CreateDirectory(contents));
  const std::string plist_contents = "plist";
  base::FilePath plist_file = contents.Append("Info.plist");
  ASSERT_TRUE(base::WriteFile(plist_file, plist_contents));

  // External symlinks (absolute and relative).
  ASSERT_TRUE(
      base::CreateSymbolicLink(outside_file, contents.Append("file_link")));
  ASSERT_TRUE(
      base::CreateSymbolicLink(base::FilePath("../../outside_file"),
                               contents.Append("relative_outside_link")));
  ASSERT_TRUE(
      base::CreateSymbolicLink(outside_dir, contents.Append("dir_link")));
  ASSERT_TRUE(
      base::CreateSymbolicLink(base::FilePath("../../outside_dir"),
                               contents.Append("relative_outside_dir_link")));

  // Internal symlinks (absolute and relative).
  ASSERT_TRUE(base::CreateSymbolicLink(plist_file,
                                       contents.Append("internal_abs_link")));
  ASSERT_TRUE(base::CreateSymbolicLink(base::FilePath("Info.plist"),
                                       contents.Append("internal_rel_link")));

  // Zip the package.
  base::FilePath dest = FileSelectHelper::ZipPackage(package);
  ASSERT_FALSE(dest.empty());
  ASSERT_TRUE(base::PathExists(dest));

  // Unzip the package into a temporary directory.
  base::ScopedTempDir unzip_dir;
  ASSERT_TRUE(unzip_dir.CreateUniqueTempDir());
  base::CommandLine cl(base::FilePath("/usr/bin/unzip"));
  cl.AppendArg(dest.value().c_str());
  cl.AppendArg("-d");
  cl.AppendArg(unzip_dir.GetPath().value().c_str());
  std::string output;
  EXPECT_TRUE(base::GetAppOutput(cl, &output));

  // The regular file and internal symlinks should be present.
  base::FilePath unzipped_contents =
      unzip_dir.GetPath().Append(app_name).Append("Contents");
  std::string read_contents;
  ASSERT_TRUE(base::ReadFileToString(unzipped_contents.Append("Info.plist"),
                                     &read_contents));
  EXPECT_EQ(plist_contents, read_contents);

  ASSERT_TRUE(base::ReadFileToString(
      unzipped_contents.Append("internal_abs_link"), &read_contents));
  EXPECT_EQ(plist_contents, read_contents);

  ASSERT_TRUE(base::ReadFileToString(
      unzipped_contents.Append("internal_rel_link"), &read_contents));
  EXPECT_EQ(plist_contents, read_contents);

  // Symlinks pointing outside the package should not be present, neither as
  // themselves nor as their targets.
  EXPECT_FALSE(base::PathExists(unzipped_contents.Append("file_link")));
  EXPECT_FALSE(
      base::PathExists(unzipped_contents.Append("relative_outside_link")));
  EXPECT_FALSE(base::PathExists(unzipped_contents.Append("dir_link")));
  EXPECT_FALSE(
      base::PathExists(unzipped_contents.Append("dir_link").Append("secret")));
  EXPECT_FALSE(
      base::PathExists(unzipped_contents.Append("relative_outside_dir_link")));
  EXPECT_FALSE(base::PathExists(
      unzipped_contents.Append("relative_outside_dir_link").Append("secret")));

  // A package that is itself a symlink should be rejected.
  base::FilePath symlink_package =
      temp_dir.GetPath().Append("SymlinkPackage.app");
  ASSERT_TRUE(base::CreateSymbolicLink(outside_dir, symlink_package));
  EXPECT_TRUE(FileSelectHelper::ZipPackage(symlink_package).empty());

  // A non-existent package should return an empty path.
  base::FilePath nonexistent = temp_dir.GetPath().Append("Nonexistent.app");
  EXPECT_TRUE(FileSelectHelper::ZipPackage(nonexistent).empty());
}
#endif  // BUILDFLAG(IS_MAC)

TEST_F(FileSelectHelperTest, GetSanitizedFileName) {
  // The empty path should be preserved.
  EXPECT_EQ(base::FilePath(FILE_PATH_LITERAL("")),
            FileSelectHelper::GetSanitizedFileName(base::FilePath()));

  EXPECT_EQ(base::FilePath(FILE_PATH_LITERAL("ascii.txt")),
            FileSelectHelper::GetSanitizedFileName(
                base::FilePath(FILE_PATH_LITERAL("ascii.txt"))));
  EXPECT_EQ(base::FilePath(FILE_PATH_LITERAL("trailing-spaces_")),
            FileSelectHelper::GetSanitizedFileName(
                base::FilePath(FILE_PATH_LITERAL("trailing-spaces "))));
  EXPECT_EQ(base::FilePath(FILE_PATH_LITERAL("path_components_in_name")),
            FileSelectHelper::GetSanitizedFileName(
                base::FilePath(FILE_PATH_LITERAL("path/components/in/name"))));

#if BUILDFLAG(IS_WIN)
  // Invalid UTF-16. However, note that on Windows, the invalid UTF-16 will pass
  // through without error.
  base::FilePath::CharType kBadName[] = {0xd801, 0xdc37, 0xdc17, 0};
#else
  // Invalid UTF-8
  base::FilePath::CharType kBadName[] = {'\xe3', '\x81', '\x81',
                                         '\x81', '\x82', '\0'};
#endif
  base::FilePath bad_filename(kBadName);
  ASSERT_FALSE(bad_filename.empty());
  // The only thing we are testing is that if the source filename was non-empty,
  // the resulting filename is also not empty. Invalid encoded filenames can
  // cause conversions to fail. Such failures shouldn't cause the resulting
  // filename to disappear.
  EXPECT_FALSE(FileSelectHelper::GetSanitizedFileName(bad_filename).empty());
}

TEST_F(FileSelectHelperTest, LastSelectedDirectory) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  scoped_refptr<FileSelectHelper> file_select_helper =
      new FileSelectHelper(&profile);

  const int index = 0;

  const base::FilePath dir_path_1 = data_dir_.AppendASCII("dir1");
  const base::FilePath dir_path_2 = data_dir_.AppendASCII("dir2");
  const base::FilePath file_path_1 = dir_path_1.AppendASCII("file1.txt");
  const base::FilePath file_path_2 = dir_path_1.AppendASCII("file2.txt");
  const base::FilePath file_path_3 = dir_path_2.AppendASCII("file3.txt");
  std::vector<base::FilePath> files;  // Both in dir1.
  files.push_back(file_path_1);
  files.push_back(file_path_2);
  std::vector<base::FilePath> dirs;
  dirs.push_back(dir_path_1);
  dirs.push_back(dir_path_2);

  // Modes where the parent of the selection is remembered.
  const std::vector<FileChooserParams::Mode> modes = {
      FileChooserParams::Mode::kOpen, FileChooserParams::Mode::kOpenMultiple,
      FileChooserParams::Mode::kSave,
  };

  for (const auto& mode : modes) {
    file_select_helper->dialog_mode_ = mode;

    file_select_helper->FileSelected(ui::SelectedFileInfo(file_path_1), index);
    EXPECT_EQ(dir_path_1, profile.last_selected_directory());

    file_select_helper->FileSelected(ui::SelectedFileInfo(file_path_2), index);
    EXPECT_EQ(dir_path_1, profile.last_selected_directory());

    file_select_helper->FileSelected(ui::SelectedFileInfo(file_path_3), index);
    EXPECT_EQ(dir_path_2, profile.last_selected_directory());

    file_select_helper->MultiFilesSelected(
        ui::FilePathListToSelectedFileInfoList(files));
    EXPECT_EQ(dir_path_1, profile.last_selected_directory());
  }

  // Type where the selected folder itself is remembered.
  file_select_helper->dialog_mode_ = FileChooserParams::Mode::kUploadFolder;

  file_select_helper->FileSelected(ui::SelectedFileInfo(dir_path_1), index);
  EXPECT_EQ(dir_path_1, profile.last_selected_directory());

  file_select_helper->FileSelected(ui::SelectedFileInfo(dir_path_2), index);
  EXPECT_EQ(dir_path_2, profile.last_selected_directory());

  file_select_helper->MultiFilesSelected(
      ui::FilePathListToSelectedFileInfoList(dirs));
  EXPECT_EQ(dir_path_1, profile.last_selected_directory());
}

// The following tests depend on the enterprise cloud content analysis feature
// set.
#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

TEST_F(FileSelectHelperTest, ContentAnalysisCompletionCallback_NoFiles) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  scoped_refptr<FileSelectHelper> file_select_helper =
      new FileSelectHelper(&profile);

  std::vector<blink::mojom::FileChooserFileInfoPtr> files;
  auto listener = base::MakeRefCounted<TestFileSelectListener>(&files);
  file_select_helper->SetFileSelectListenerForTesting(std::move(listener));
  file_select_helper->DontAbortOnMissingWebContentsForTesting();

  std::vector<blink::mojom::FileChooserFileInfoPtr> orig_files;
  enterprise_connectors::ContentAnalysisDelegate::Data data;
  enterprise_connectors::ContentAnalysisDelegate::Result result;
  file_select_helper->ContentAnalysisCompletionCallback(std::move(orig_files),
                                                        data, result);

  EXPECT_EQ(0u, files.size());
}

TEST_F(FileSelectHelperTest, ContentAnalysisCompletionCallback_OneOKFile) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  scoped_refptr<FileSelectHelper> file_select_helper =
      new FileSelectHelper(&profile);

  std::vector<blink::mojom::FileChooserFileInfoPtr> files;
  auto listener = base::MakeRefCounted<TestFileSelectListener>(&files);
  file_select_helper->SetFileSelectListenerForTesting(std::move(listener));
  file_select_helper->DontAbortOnMissingWebContentsForTesting();

  std::vector<blink::mojom::FileChooserFileInfoPtr> orig_files;
  enterprise_connectors::ContentAnalysisDelegate::Data data;
  enterprise_connectors::ContentAnalysisDelegate::Result result;
  PrepareContentAnalysisCompletionCallbackArgs(
      {data_dir_.AppendASCII("foo.doc")}, {true}, &orig_files, &data, &result);

  file_select_helper->ContentAnalysisCompletionCallback(std::move(orig_files),
                                                        data, result);

  EXPECT_EQ(1u, files.size());
}

TEST_F(FileSelectHelperTest, ContentAnalysisCompletionCallback_TwoOKFiles) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  scoped_refptr<FileSelectHelper> file_select_helper =
      new FileSelectHelper(&profile);

  std::vector<blink::mojom::FileChooserFileInfoPtr> files;
  auto listener = base::MakeRefCounted<TestFileSelectListener>(&files);
  file_select_helper->SetFileSelectListenerForTesting(std::move(listener));
  file_select_helper->DontAbortOnMissingWebContentsForTesting();

  std::vector<blink::mojom::FileChooserFileInfoPtr> orig_files;
  enterprise_connectors::ContentAnalysisDelegate::Data data;
  enterprise_connectors::ContentAnalysisDelegate::Result result;
  PrepareContentAnalysisCompletionCallbackArgs(
      {data_dir_.AppendASCII("foo.doc"), data_dir_.AppendASCII("bar.doc")},
      {true, true}, &orig_files, &data, &result);

  file_select_helper->ContentAnalysisCompletionCallback(std::move(orig_files),
                                                        data, result);

  EXPECT_EQ(2u, files.size());
}

TEST_F(FileSelectHelperTest, ContentAnalysisCompletionCallback_TwoBadFiles) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  scoped_refptr<FileSelectHelper> file_select_helper =
      new FileSelectHelper(&profile);

  std::vector<blink::mojom::FileChooserFileInfoPtr> files;
  auto listener = base::MakeRefCounted<TestFileSelectListener>(&files);
  file_select_helper->SetFileSelectListenerForTesting(std::move(listener));
  file_select_helper->DontAbortOnMissingWebContentsForTesting();

  std::vector<blink::mojom::FileChooserFileInfoPtr> orig_files;
  enterprise_connectors::ContentAnalysisDelegate::Data data;
  enterprise_connectors::ContentAnalysisDelegate::Result result;
  PrepareContentAnalysisCompletionCallbackArgs(
      {data_dir_.AppendASCII("foo.doc"), data_dir_.AppendASCII("bar.doc")},
      {false, false}, &orig_files, &data, &result);

  file_select_helper->ContentAnalysisCompletionCallback(std::move(orig_files),
                                                        data, result);

  EXPECT_EQ(0u, files.size());
}

TEST_F(FileSelectHelperTest, ContentAnalysisCompletionCallback_OKBadFiles) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  scoped_refptr<FileSelectHelper> file_select_helper =
      new FileSelectHelper(&profile);

  std::vector<blink::mojom::FileChooserFileInfoPtr> files;
  auto listener = base::MakeRefCounted<TestFileSelectListener>(&files);
  file_select_helper->SetFileSelectListenerForTesting(std::move(listener));
  file_select_helper->DontAbortOnMissingWebContentsForTesting();

  std::vector<blink::mojom::FileChooserFileInfoPtr> orig_files;
  enterprise_connectors::ContentAnalysisDelegate::Data data;
  enterprise_connectors::ContentAnalysisDelegate::Result result;
  PrepareContentAnalysisCompletionCallbackArgs(
      {data_dir_.AppendASCII("foo.doc"), data_dir_.AppendASCII("bar.doc")},
      {false, true}, &orig_files, &data, &result);

  file_select_helper->ContentAnalysisCompletionCallback(std::move(orig_files),
                                                        data, result);

  ASSERT_EQ(1u, files.size());
  EXPECT_EQ(data_dir_.AppendASCII("bar.doc"),
            files[0]->get_native_file()->file_path);
}

TEST_F(FileSelectHelperTest,
       ContentAnalysisCompletionCallback_FolderUpload_OK) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  scoped_refptr<FileSelectHelper> file_select_helper =
      new FileSelectHelper(&profile);

  std::vector<blink::mojom::FileChooserFileInfoPtr> files;
  auto listener = base::MakeRefCounted<TestFileSelectListener>(&files);
  file_select_helper->SetFileSelectListenerForTesting(std::move(listener));
  file_select_helper->DontAbortOnMissingWebContentsForTesting();

  std::vector<blink::mojom::FileChooserFileInfoPtr> orig_files;
  enterprise_connectors::ContentAnalysisDelegate::Data data;
  enterprise_connectors::ContentAnalysisDelegate::Result result;

  // Set the dialog type to folder upload to test folder handling logic.
  file_select_helper->dialog_type_ = ui::SelectFileDialog::SELECT_UPLOAD_FOLDER;
  PrepareContentAnalysisCompletionCallbackArgs(
      {data_dir_.AppendASCII("foo.doc"), data_dir_.AppendASCII("bar.doc")},
      {true, true}, &orig_files, &data, &result);

  file_select_helper->ContentAnalysisCompletionCallback(std::move(orig_files),
                                                        data, result);

  EXPECT_EQ(2u, files.size());
}

TEST_F(FileSelectHelperTest,
       ContentAnalysisCompletionCallback_FolderUpload_Bad) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  scoped_refptr<FileSelectHelper> file_select_helper =
      new FileSelectHelper(&profile);

  std::vector<blink::mojom::FileChooserFileInfoPtr> files;
  auto listener = base::MakeRefCounted<TestFileSelectListener>(&files);
  file_select_helper->SetFileSelectListenerForTesting(std::move(listener));
  file_select_helper->DontAbortOnMissingWebContentsForTesting();

  std::vector<blink::mojom::FileChooserFileInfoPtr> orig_files;
  enterprise_connectors::ContentAnalysisDelegate::Data data;
  enterprise_connectors::ContentAnalysisDelegate::Result result;

  // Set the dialog type to folder upload to test folder handling logic.
  file_select_helper->dialog_type_ = ui::SelectFileDialog::SELECT_UPLOAD_FOLDER;
  PrepareContentAnalysisCompletionCallbackArgs(
      {data_dir_.AppendASCII("foo.doc"), data_dir_.AppendASCII("bar.doc")},
      {false, false}, &orig_files, &data, &result);

  file_select_helper->ContentAnalysisCompletionCallback(std::move(orig_files),
                                                        data, result);
  EXPECT_EQ(0u, files.size());
}

TEST_F(FileSelectHelperTest,
       ContentAnalysisCompletionCallback_FolderUpload_OKBad) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  scoped_refptr<FileSelectHelper> file_select_helper =
      new FileSelectHelper(&profile);

  std::vector<blink::mojom::FileChooserFileInfoPtr> files;
  auto listener = base::MakeRefCounted<TestFileSelectListener>(&files);
  file_select_helper->SetFileSelectListenerForTesting(std::move(listener));
  file_select_helper->DontAbortOnMissingWebContentsForTesting();

  std::vector<blink::mojom::FileChooserFileInfoPtr> orig_files;
  enterprise_connectors::ContentAnalysisDelegate::Data data;
  enterprise_connectors::ContentAnalysisDelegate::Result result;

  // Set the dialog type to folder upload to test folder handling logic.
  file_select_helper->dialog_type_ = ui::SelectFileDialog::SELECT_UPLOAD_FOLDER;
  PrepareContentAnalysisCompletionCallbackArgs(
      {data_dir_.AppendASCII("foo.doc"), data_dir_.AppendASCII("bar.doc")},
      {true, false}, &orig_files, &data, &result);

  file_select_helper->ContentAnalysisCompletionCallback(std::move(orig_files),
                                                        data, result);

  // Files should be cleared.
  EXPECT_EQ(0u, files.size());
}

// Tests that closing the WebContents while a content analysis task is running
// does not cause a double release (https://crbug.com/500416901).
TEST_F(FileSelectHelperTest, WebContentsDestroyedDuringAsyncFileProcessing) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  scoped_refptr<FileSelectHelper> file_select_helper =
      new FileSelectHelper(&profile);

  base::WeakPtr<FileSelectHelper> weak_ptr =
      file_select_helper->weak_ptr_factory_.GetWeakPtr();

  auto listener = base::MakeRefCounted<TestFileSelectListener>(nullptr);
  file_select_helper->SetFileSelectListenerForTesting(std::move(listener));

  // Simulate FileSelectHelper::RunFileChooser setting self_ptr_
  file_select_helper->self_ptr_ = file_select_helper;

  // Simuluate a background content analysis task that zips files (e.g. when
  // selecting a macOS package).
  std::vector<base::FilePath> temporary_files;
  temporary_files.emplace_back(FILE_PATH_LITERAL("fake.zip"));

  // While the background task is running, the WebContents is
  // destroyed (e.g. user closes the tab).
  // This schedules the deletion of temporary files and drops the internal
  // reference.
  file_select_helper->WebContentsDestroyed();

  // The background zipping task completes and returns to the UI thread.
  // In a real scenario, the BindOnce in ProcessSelectedFilesMac would hold
  // a scoped_refptr to 'this', keeping it alive for this call.
  std::vector<ui::SelectedFileInfo> files;
#if BUILDFLAG(IS_MAC)
  file_select_helper->ProcessSelectedFilesMacOnUIThread(files, temporary_files);
#else
  // On non-mac platforms, there is no background zipping task, so simulate the
  // end of the operation directly.
  file_select_helper->temporary_files_ = std::move(temporary_files);
  file_select_helper->DeleteTemporaryFiles();
  file_select_helper->RunFileChooserEnd();
#endif

  // The helper should be kept alive by file_select_helper.
  EXPECT_TRUE(weak_ptr);

  // Drop the last reference and ensure it's destroyed.
  file_select_helper = nullptr;
  task_environment.RunUntilIdle();
  EXPECT_FALSE(weak_ptr);
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(FileSelectHelperTest, ContentAnalysisCompletionCallback_ContentUriFile) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  scoped_refptr<FileSelectHelper> file_select_helper =
      new FileSelectHelper(&profile);

  std::vector<blink::mojom::FileChooserFileInfoPtr> files;
  auto listener = base::MakeRefCounted<TestFileSelectListener>(&files);
  file_select_helper->SetFileSelectListenerForTesting(std::move(listener));
  file_select_helper->DontAbortOnMissingWebContentsForTesting();

  std::vector<blink::mojom::FileChooserFileInfoPtr> orig_files;
  enterprise_connectors::ContentAnalysisDelegate::Data data;
  enterprise_connectors::ContentAnalysisDelegate::Result result;
  base::FilePath content_uri_1(
      FILE_PATH_LITERAL("content://media/external/file/101"));
  base::FilePath content_uri_2(
      FILE_PATH_LITERAL("content://media/external/file/102"));
  PrepareContentAnalysisCompletionCallbackArgs({content_uri_1, content_uri_2},
                                               {false, true}, &orig_files,
                                               &data, &result);

  file_select_helper->ContentAnalysisCompletionCallback(std::move(orig_files),
                                                        data, result);

  ASSERT_EQ(1u, files.size());
  EXPECT_EQ(content_uri_2, files[0]->get_native_file()->file_path);
}
#endif  // BUILDFLAG(IS_ANDROID)
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)
namespace {

std::vector<base::FilePath> PathsOf(
    const std::vector<blink::mojom::FileChooserFileInfoPtr>& files) {
  std::vector<base::FilePath> paths;
  for (const auto& file : files) {
    paths.push_back(file->get_native_file()->file_path);
  }
  return paths;
}

}  // namespace

// Drives a file selection end to end through content analysis:
// MultiFilesSelected() -> PerformContentAnalysisIfNeeded() ->
// ContentAnalysisDelegate -> the real FilesRequestHandler, which opens and
// reads each file. Only the upload is faked, through
// FakeContentAnalysisDelegate, whose status callback decides the verdict per
// file.
class FileSelectHelperContentAnalysisTest
    : public ChromeRenderViewHostTestHarness {
 public:
  FileSelectHelperContentAnalysisTest() {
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
                &FileSelectHelperContentAnalysisTest::ScanStatus,
                base::Unretained(this)),
            "dm_token"));
    enterprise_connectors::ContentAnalysisDelegate::DisableUIForTesting();
  }

  void TearDown() override {
    enterprise_connectors::ContentAnalysisDelegate::ResetFactoryForTesting();
    enterprise_connectors::ContentAnalysisDelegate::EnableUIAfterTesting();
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

  // Creates `name` under the temp dir and returns its path.
  base::FilePath CreateFile(std::string_view name) {
    base::FilePath path = temp_dir_.GetPath().AppendASCII(name);
    EXPECT_TRUE(base::WriteFile(path, "file content"));
    return path;
  }

#if BUILDFLAG(IS_ANDROID)
  void DisableFlag() {
    feature_list_.Reset();
    feature_list_.InitAndDisableFeature(
        enterprise_connectors::kEnableFileAttachedEnterpriseScanOnClank);
  }

  // Returns a FileProvider content URI for `path`, as the Android file picker
  // would hand to FileSelectHelper.
  base::FilePath ContentUriFor(const base::FilePath& path) {
    std::optional<base::FilePath> uri =
        base::test::android::GetContentUriFromCacheDirFilePath(path);
    EXPECT_TRUE(uri.has_value());
    EXPECT_TRUE(uri->IsContentUri());
    return uri.value_or(base::FilePath());
  }
#endif  // BUILDFLAG(IS_ANDROID)

  // Files whose scan should return a BLOCK verdict.
  void SetBlockedFiles(std::set<base::FilePath> paths) {
    blocked_files_ = std::move(paths);
  }

  // Simulates the picker returning `selected` and runs the result through
  // content analysis. Returns the files the listener received.
  std::vector<blink::mojom::FileChooserFileInfoPtr> SelectFiles(
      const std::vector<ui::SelectedFileInfo>& selected) {
    scan_count_ = 0;
    scoped_refptr<FileSelectHelper> helper = new FileSelectHelper(profile());
    std::vector<blink::mojom::FileChooserFileInfoPtr> result;
    helper->SetFileSelectListenerForTesting(
        base::MakeRefCounted<TestFileSelectListener>(&result));
    // State that RunFileChooser() sets before opening the picker.
    helper->render_frame_host_ = main_rfh();
    helper->web_contents_ = web_contents();
    helper->dialog_type_ = ui::SelectFileDialog::SELECT_OPEN_MULTI_FILE;
    helper->dialog_mode_ = blink::mojom::FileChooserParams::Mode::kOpenMultiple;

    helper->MultiFilesSelected(selected);
    // The scan completes asynchronously; the listener is notified last.
    EXPECT_TRUE(base::test::RunUntil([&]() { return !helper->listener_; }));
    return result;
  }

  int scan_count() const { return scan_count_; }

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

  base::test::ScopedFeatureList feature_list_;
  base::ScopedTempDir temp_dir_;
  std::set<base::FilePath> blocked_files_;
  int scan_count_ = 0;
};

TEST_F(FileSelectHelperContentAnalysisTest, AllowedFilesAreUploaded) {
  EnablePolicy();
  base::FilePath foo = CreateFile("foo.txt");
  base::FilePath bar = CreateFile("bar.txt");

  auto result =
      SelectFiles({ui::SelectedFileInfo(foo), ui::SelectedFileInfo(bar)});

  EXPECT_EQ(scan_count(), 2);
  EXPECT_THAT(PathsOf(result), testing::ElementsAre(foo, bar));
}

TEST_F(FileSelectHelperContentAnalysisTest, BlockedFileIsRemoved) {
  EnablePolicy();
  base::FilePath foo = CreateFile("foo.txt");
  base::FilePath bar = CreateFile("bar.txt");
  SetBlockedFiles({foo});

  auto result =
      SelectFiles({ui::SelectedFileInfo(foo), ui::SelectedFileInfo(bar)});

  EXPECT_EQ(scan_count(), 2);
  EXPECT_THAT(PathsOf(result), testing::ElementsAre(bar));
}

TEST_F(FileSelectHelperContentAnalysisTest, AllFilesBlocked) {
  EnablePolicy();
  base::FilePath foo = CreateFile("foo.txt");
  base::FilePath bar = CreateFile("bar.txt");
  SetBlockedFiles({foo, bar});

  auto result =
      SelectFiles({ui::SelectedFileInfo(foo), ui::SelectedFileInfo(bar)});

  EXPECT_EQ(scan_count(), 2);
  EXPECT_TRUE(result.empty());
}

TEST_F(FileSelectHelperContentAnalysisTest, NotScannedWithoutPolicy) {
  base::FilePath foo = CreateFile("foo.txt");
  SetBlockedFiles({foo});  // Would be removed if it were scanned.

  auto result = SelectFiles({ui::SelectedFileInfo(foo)});

  EXPECT_EQ(scan_count(), 0);
  EXPECT_THAT(PathsOf(result), testing::ElementsAre(foo));
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(FileSelectHelperContentAnalysisTest, NotScannedWithFlagDisabled) {
  DisableFlag();
  EnablePolicy();
  base::FilePath foo = CreateFile("foo.txt");
  SetBlockedFiles({foo});  // Would be removed if it were scanned.

  auto result = SelectFiles({ui::SelectedFileInfo(foo)});

  EXPECT_EQ(scan_count(), 0);
  EXPECT_THAT(PathsOf(result), testing::ElementsAre(foo));
}

// The Android picker returns content URIs with a display name rather than
// file system paths. They must be read through the content resolver and
// filtered by verdict like regular files, and the URIs (not the display names)
// must be handed to the page.
TEST_F(FileSelectHelperContentAnalysisTest, ContentUris) {
  EnablePolicy();
  base::FilePath foo_uri = ContentUriFor(CreateFile("foo.txt"));
  base::FilePath bar_uri = ContentUriFor(CreateFile("bar.txt"));
  ui::SelectedFileInfo foo(foo_uri);
  foo.display_name = "foo.txt";
  ui::SelectedFileInfo bar(bar_uri);
  bar.display_name = "bar.txt";

  auto result = SelectFiles({foo, bar});
  EXPECT_EQ(scan_count(), 2);
  ASSERT_THAT(PathsOf(result), testing::ElementsAre(foo_uri, bar_uri));
  EXPECT_EQ(result[0]->get_native_file()->display_name, u"foo.txt");

  SetBlockedFiles({foo_uri});
  result = SelectFiles({foo, bar});
  EXPECT_EQ(scan_count(), 2);
  EXPECT_THAT(PathsOf(result), testing::ElementsAre(bar_uri));

  SetBlockedFiles({foo_uri, bar_uri});
  result = SelectFiles({foo, bar});
  EXPECT_EQ(scan_count(), 2);
  EXPECT_TRUE(result.empty());
}
#endif  // BUILDFLAG(IS_ANDROID)
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) || BUILDFLAG(IS_ANDROID)

TEST_F(FileSelectHelperTest, EnumerateDirectory_TabDeactivated) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  content::TestWebContentsFactory web_contents_factory;
  content::WebContents* web_contents =
      web_contents_factory.CreateWebContents(&profile);
  TestWindowBoundsDelegate delegate(gfx::Rect(0, 0, 800, 600));
  web_contents->SetDelegate(&delegate);

  tabs::MockTabInterface mock_tab;
  EXPECT_CALL(mock_tab, GetContents())
      .WillRepeatedly(testing::Return(web_contents));
  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents, &mock_tab);

  base::RepeatingCallback<void(tabs::TabInterface*)> deactivation_callback;
  EXPECT_CALL(mock_tab, RegisterWillDeactivate(testing::_))
      .WillOnce([&](base::RepeatingCallback<void(tabs::TabInterface*)> cb) {
        deactivation_callback = std::move(cb);
        return base::CallbackListSubscription();
      });

  std::vector<blink::mojom::FileChooserFileInfoPtr> files;
  auto listener = base::MakeRefCounted<TestFileSelectListener>(&files);

  FileSelectHelper::EnumerateDirectory(web_contents, listener, data_dir_);
  EXPECT_FALSE(listener->canceled());

  ASSERT_FALSE(deactivation_callback.is_null());
  deactivation_callback.Run(&mock_tab);

  EXPECT_TRUE(listener->canceled());
  web_contents->SetDelegate(nullptr);
}

TEST_F(FileSelectHelperTest, EnumerateDirectory_VisibilityChanged) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  content::TestWebContentsFactory web_contents_factory;
  content::WebContents* web_contents =
      web_contents_factory.CreateWebContents(&profile);
  TestWindowBoundsDelegate delegate(gfx::Rect(0, 0, 800, 600));
  web_contents->SetDelegate(&delegate);
  web_contents->WasShown();

  std::vector<blink::mojom::FileChooserFileInfoPtr> files;
  auto listener = base::MakeRefCounted<TestFileSelectListener>(&files);

  FileSelectHelper::EnumerateDirectory(web_contents, listener, data_dir_);
  EXPECT_FALSE(listener->canceled());

#if !BUILDFLAG(IS_ANDROID)
  web_contents->WasHidden();
  EXPECT_TRUE(listener->canceled());
#endif
  web_contents->SetDelegate(nullptr);
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(FileSelectHelperTest, RunFileChooser_HeightOnlyViolation) {
  base::test::ScopedFeatureList feature_list(
      features::kFileChooserMinWindowSize);
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  content::TestWebContentsFactory web_contents_factory;
  content::WebContents* web_contents =
      web_contents_factory.CreateWebContents(&profile);
  web_contents->WasShown();

  // Width (500) >= kMinWindowWidth (400), but height (200) < kMinWindowHeight
  // (300).
  TestWindowBoundsDelegate delegate(gfx::Rect(0, 0, 500, 200));
  web_contents->SetDelegate(&delegate);

  base::HistogramTester histograms;
  std::vector<blink::mojom::FileChooserFileInfoPtr> files;
  auto listener = base::MakeRefCounted<TestFileSelectListener>(&files);

  FileChooserParams params;
  params.mode = FileChooserParams::Mode::kOpen;
  FileSelectHelper::RunFileChooser(web_contents->GetPrimaryMainFrame(),
                                   listener, params);
  ASSERT_TRUE(base::test::RunUntil([&]() { return listener->canceled(); }));

  EXPECT_TRUE(listener->canceled());
  histograms.ExpectUniqueSample("Content.FileChooser.SuppressedByWindowSize",
                                true, 1);
  histograms.ExpectTotalCount("Content.FileChooser.CancelledByWindowResize", 0);
  histograms.ExpectUniqueSample("Content.FileChooser.SuppressedWindowWidth",
                                500, 1);
  histograms.ExpectUniqueSample("Content.FileChooser.SuppressedWindowHeight",
                                200, 1);
  web_contents->SetDelegate(nullptr);
}

TEST_F(FileSelectHelperTest,
       EnumerateDirectory_WindowResizedSmallerLogsCancelledByWindowResize) {
  base::test::ScopedFeatureList feature_list(
      features::kFileChooserMinWindowSize);
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  content::TestWebContentsFactory web_contents_factory;
  content::WebContents* web_contents =
      web_contents_factory.CreateWebContents(&profile);
  web_contents->WasShown();

  TestWindowBoundsDelegate delegate(gfx::Rect(0, 0, 800, 600));
  web_contents->SetDelegate(&delegate);

  base::HistogramTester histograms;
  std::vector<blink::mojom::FileChooserFileInfoPtr> files;
  auto listener = base::MakeRefCounted<TestFileSelectListener>(&files);

  FileSelectHelper::EnumerateDirectory(web_contents, listener, data_dir_);
  EXPECT_FALSE(listener->canceled());
  histograms.ExpectUniqueSample("Content.FileChooser.SuppressedByWindowSize",
                                false, 1);
  histograms.ExpectTotalCount("Content.FileChooser.CancelledByWindowResize", 0);

  delegate.set_window_bounds(gfx::Rect(0, 0, 200, 150));
  content::WebContentsTester::For(web_contents)
      ->SetMainFrameSize(gfx::Size(200, 150));

  EXPECT_TRUE(listener->canceled());
  histograms.ExpectUniqueSample("Content.FileChooser.SuppressedByWindowSize",
                                false, 1);
  histograms.ExpectUniqueSample("Content.FileChooser.CancelledByWindowResize",
                                true, 1);
  histograms.ExpectUniqueSample("Content.FileChooser.SuppressedWindowWidth",
                                200, 1);
  histograms.ExpectUniqueSample("Content.FileChooser.SuppressedWindowHeight",
                                150, 1);
  web_contents->SetDelegate(nullptr);
}

TEST_F(FileSelectHelperTest, EnumerateDirectory_WebUIExemptFromSizeCheck) {
  base::test::ScopedFeatureList feature_list(
      features::kFileChooserMinWindowSize);
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  content::TestWebContentsFactory web_contents_factory;
  content::WebContents* web_contents =
      web_contents_factory.CreateWebContents(&profile);
  web_contents->WasShown();

  content::WebContentsTester::For(web_contents)
      ->NavigateAndCommit(GURL("chrome://version"));

  TestWindowBoundsDelegate delegate(gfx::Rect(0, 0, 100, 100));
  web_contents->SetDelegate(&delegate);

  std::vector<blink::mojom::FileChooserFileInfoPtr> files;
  auto listener = base::MakeRefCounted<TestFileSelectListener>(&files);

  FileSelectHelper::EnumerateDirectory(web_contents, listener, data_dir_);
  EXPECT_FALSE(listener->canceled());
  ASSERT_TRUE(base::test::RunUntil([&]() { return !files.empty(); }));
  web_contents->SetDelegate(nullptr);
}

TEST_F(FileSelectHelperTest,
       EnumerateDirectory_NarrowedTabBySidePanelOrSplitViewAllowed) {
  base::test::ScopedFeatureList feature_list(
      features::kFileChooserMinWindowSize);
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  content::TestWebContentsFactory web_contents_factory;
  content::WebContents* web_contents =
      web_contents_factory.CreateWebContents(&profile);
  web_contents->WasShown();

  // Top-level browser window is 800x600, while the tab's WebContents is
  // narrowed to 200x600 (e.g., by a side panel or split view).
  TestWindowBoundsDelegate delegate(gfx::Rect(0, 0, 800, 600));
  web_contents->SetDelegate(&delegate);
  web_contents->Resize(gfx::Rect(0, 0, 200, 600));

  base::HistogramTester histograms;
  std::vector<blink::mojom::FileChooserFileInfoPtr> files;
  auto listener = base::MakeRefCounted<TestFileSelectListener>(&files);

  FileSelectHelper::EnumerateDirectory(web_contents, listener, data_dir_);
  EXPECT_FALSE(listener->canceled());
  ASSERT_TRUE(base::test::RunUntil([&]() { return !files.empty(); }));
  histograms.ExpectUniqueSample("Content.FileChooser.SuppressedByWindowSize",
                                false, 1);
  histograms.ExpectUniqueSample("Content.FileChooser.CancelledByWindowResize",
                                false, 1);
  web_contents->SetDelegate(nullptr);
}

TEST_F(FileSelectHelperTest,
       EnumerateDirectory_KillswitchDisabledAllowsSmallWindow) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kFileChooserMinWindowSize);

  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  content::TestWebContentsFactory web_contents_factory;
  content::WebContents* web_contents =
      web_contents_factory.CreateWebContents(&profile);
  web_contents->WasShown();

  TestWindowBoundsDelegate delegate(gfx::Rect(0, 0, 100, 100));
  web_contents->SetDelegate(&delegate);

  std::vector<blink::mojom::FileChooserFileInfoPtr> files;
  auto listener = base::MakeRefCounted<TestFileSelectListener>(&files);

  FileSelectHelper::EnumerateDirectory(web_contents, listener, data_dir_);
  EXPECT_FALSE(listener->canceled());
  ASSERT_TRUE(base::test::RunUntil([&]() { return !files.empty(); }));
  web_contents->SetDelegate(nullptr);
}

TEST_F(FileSelectHelperTest, RunFileChooser_HiddenNonTabCancelled) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  content::TestWebContentsFactory web_contents_factory;
  content::WebContents* web_contents =
      web_contents_factory.CreateWebContents(&profile);
  // Simulate a non-tab WebContents (no TabInterface attached) becoming hidden
  // before RunFileChooserOnUIThread runs.
  web_contents->WasHidden();

  std::vector<blink::mojom::FileChooserFileInfoPtr> files;
  auto listener = base::MakeRefCounted<TestFileSelectListener>(&files);

  FileChooserParams params;
  params.mode = FileChooserParams::Mode::kOpen;
  FileSelectHelper::RunFileChooser(web_contents->GetPrimaryMainFrame(),
                                   listener, params);
  ASSERT_TRUE(base::test::RunUntil([&]() { return listener->canceled(); }));
  EXPECT_TRUE(listener->canceled());
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(FileSelectHelperTest, GetFileTypesFromAcceptType) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  scoped_refptr<FileSelectHelper> file_select_helper =
      new FileSelectHelper(&profile);

  std::vector<std::u16string> accept_types{
      // normal file extension
      u".mp4",
      // file extension with some chinese
      u".斤拷锟",
      // file extension with fire emoji
      u".🔥",
      // mime type
      u"image/png",
      // non-ascii mime type which should be ignored
      u"text/斤拷锟"};

  std::unique_ptr<ui::SelectFileDialog::FileTypeInfo> file_type_info =
      file_select_helper->GetFileTypesFromAcceptType(accept_types);

  std::vector<std::vector<base::FilePath::StringType>> expected_extensions{
      std::vector<base::FilePath::StringType>{
#if BUILDFLAG(IS_WIN)
          L"mp4", L"斤拷锟", L"🔥", L"png"}};
#else
          "mp4", "斤拷锟", "🔥", "png"}};
#endif
  ASSERT_EQ(expected_extensions, file_type_info->extensions);
}

// This test depends on platform-specific mappings from mime types to file
// extensions in PlatformMimeUtil. It would seem that Linux does not offer a way
// to get extensions, and our Windows implementation still needs to be updated.
#if BUILDFLAG(IS_MAC)
TEST_F(FileSelectHelperTest, MultipleFileExtensionsForMime) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  scoped_refptr<FileSelectHelper> file_select_helper =
      new FileSelectHelper(&profile);

  std::vector<std::u16string> accept_types{u"application/vnd.ms-powerpoint"};
  std::unique_ptr<ui::SelectFileDialog::FileTypeInfo> file_type_info =
      file_select_helper->GetFileTypesFromAcceptType(accept_types);

  std::vector<base::FilePath::StringType> expected_extensions = {
#if BUILDFLAG(IS_WIN)
      L"ppt", L"pot", L"pps"
#else
      "ppt", "pot", "pps"
#endif
  };
  std::sort(expected_extensions.begin(), expected_extensions.end());

  ASSERT_EQ(file_type_info->extensions.size(), 1u);
  std::vector<base::FilePath::StringType> actual_extensions =
      file_type_info->extensions[0];
  std::sort(actual_extensions.begin(), actual_extensions.end());

  EXPECT_EQ(expected_extensions, actual_extensions);
}
#endif

TEST_F(FileSelectHelperTest, ConfirmationDialog) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  scoped_refptr<FileSelectHelper> file_select_helper =
      new FileSelectHelper(&profile);

  // Cancel should be initially focused.
  auto host = CreateDialogHost(file_select_helper);
  EXPECT_EQ(host->GetInitiallyFocusedField(),
            host->GetId(ui::TestDialogModelHost::ButtonId::kCancel));

  // Accept should run callback with all files.
  ui::TestDialogModelHost::Accept(std::move(host));
  EXPECT_EQ(callback_count_, 1);
  EXPECT_EQ(selected_files_.size(), 2u);

  // Cancel should run callback with no files.
  host = CreateDialogHost(file_select_helper);
  ui::TestDialogModelHost::Cancel(std::move(host));
  EXPECT_EQ(callback_count_, 2);
  EXPECT_EQ(selected_files_.size(), 0u);

  // Closing should invokes cancel.
  host = CreateDialogHost(file_select_helper);
  ui::TestDialogModelHost::Close(std::move(host));
  EXPECT_EQ(callback_count_, 3);
  EXPECT_EQ(selected_files_.size(), 0u);
}

#if BUILDFLAG(IS_CHROMEOS)

namespace {

class FakeFuseboxDelegate : public fusebox::Server::Delegate {
 public:
  FakeFuseboxDelegate() = default;
  void OnRegisterFSURLPrefix(const std::string& subdir) override {}
  void OnUnregisterFSURLPrefix(const std::string& subdir) override {}
};

}  // namespace

struct FuseboxFileParams {
  base::FilePath virtual_path;
  base::FilePath expected_fusebox_path;
};

class FileSelectHelperChromeOSTest : public ChromeRenderViewHostTestHarness {
 public:
  FileSelectHelperChromeOSTest() = default;

 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    ASSERT_TRUE(base::PathService::Get(chrome::DIR_TEST_DATA, &data_dir_));
    data_dir_ = data_dir_.AppendASCII("file_select_helper");
    ASSERT_TRUE(base::PathExists(data_dir_));

    // Register fake mount points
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

  scoped_refptr<FileSelectHelper> CreateFileSelectHelper() {
    return new FileSelectHelper(profile());
  }
  void SetWebContents(FileSelectHelper* helper) {
    helper->render_frame_host_ = main_rfh();
    helper->web_contents_ = web_contents();
    helper->InitLifecycleObserver(web_contents());
  }
  base::FilePath MaybeSubstituteFuseboxFilePath(
      FileSelectHelper* helper,
      const blink::mojom::FileSystemFileInfo& fs_info) {
    return helper->MaybeSubstituteFuseboxFilePath(fs_info);
  }
  void SetFileSelectListenerForTesting(
      FileSelectHelper* helper,
      scoped_refptr<content::FileSelectListener> listener) {
    helper->SetFileSelectListenerForTesting(std::move(listener));
  }
  void DontAbortOnMissingWebContentsForTesting(FileSelectHelper* helper) {
    helper->DontAbortOnMissingWebContentsForTesting();
  }
  void ContentAnalysisCompletionCallback(
      FileSelectHelper* helper,
      std::vector<blink::mojom::FileChooserFileInfoPtr> list,
      const enterprise_connectors::ContentAnalysisDelegate::Data& data,
      enterprise_connectors::ContentAnalysisDelegate::Result& result) {
    helper->ContentAnalysisCompletionCallback(std::move(list), data, result);
  }

  base::FilePath data_dir_;
  FakeFuseboxDelegate fake_fusebox_delegate_;
  std::unique_ptr<fusebox::Server> fusebox_server_;
};

class MaybeSubstituteFuseboxFilePathParamTest
    : public FileSelectHelperChromeOSTest,
      public testing::WithParamInterface<FuseboxFileParams> {
 public:
  MaybeSubstituteFuseboxFilePathParamTest() = default;
};

TEST_P(MaybeSubstituteFuseboxFilePathParamTest, ConvertVirtualFile) {
  scoped_refptr<FileSelectHelper> file_select_helper = CreateFileSelectHelper();
  SetWebContents(file_select_helper.get());

  storage::FileSystemContext* context =
      profile()
          ->GetStoragePartition(main_rfh()->GetSiteInstance())
          ->GetFileSystemContext();

  base::FilePath virtual_path = GetParam().virtual_path;
  url::Origin origin = url::Origin::Create(GURL("chrome://file-manager"));
  file_manager::util::FileSystemURLAndHandle isolated_url_and_handle =
      file_manager::util::CreateIsolatedURLFromVirtualPath(*context, origin,
                                                           virtual_path);

  blink::mojom::FileSystemFileInfo fs_info;
  fs_info.url = isolated_url_and_handle.url.ToGURL();

  base::FilePath result =
      MaybeSubstituteFuseboxFilePath(file_select_helper.get(), fs_info);

  EXPECT_EQ(GetParam().expected_fusebox_path, result);
}

TEST_P(MaybeSubstituteFuseboxFilePathParamTest,
       ContentAnalysisCompletionCallback) {
  scoped_refptr<FileSelectHelper> file_select_helper = CreateFileSelectHelper();
  SetWebContents(file_select_helper.get());

  std::vector<blink::mojom::FileChooserFileInfoPtr> files;
  auto listener = base::MakeRefCounted<TestFileSelectListener>(&files);
  SetFileSelectListenerForTesting(file_select_helper.get(),
                                  std::move(listener));
  DontAbortOnMissingWebContentsForTesting(file_select_helper.get());

  storage::FileSystemContext* context =
      profile()
          ->GetStoragePartition(main_rfh()->GetSiteInstance())
          ->GetFileSystemContext();

  std::vector<blink::mojom::FileChooserFileInfoPtr> orig_files;

  // Add the virtual file.
  base::FilePath virtual_path = GetParam().virtual_path;
  url::Origin origin = url::Origin::Create(GURL("chrome://file-manager"));
  file_manager::util::FileSystemURLAndHandle isolated_url_and_handle =
      file_manager::util::CreateIsolatedURLFromVirtualPath(*context, origin,
                                                           virtual_path);
  auto fs_info = blink::mojom::FileSystemFileInfo::New();
  fs_info->url = isolated_url_and_handle.url.ToGURL();
  orig_files.push_back(
      blink::mojom::FileChooserFileInfo::NewFileSystem(std::move(fs_info)));

  // Add native files.
  base::FilePath blocked_native_path = data_dir_.AppendASCII("blocked.doc");
  base::FilePath allowed_native_path = data_dir_.AppendASCII("allowed.doc");
  orig_files.push_back(blink::mojom::FileChooserFileInfo::NewNativeFile(
      blink::mojom::NativeFileInfo::New(blocked_native_path, u"blocked.doc",
                                        std::vector<std::u16string>())));
  orig_files.push_back(blink::mojom::FileChooserFileInfo::NewNativeFile(
      blink::mojom::NativeFileInfo::New(allowed_native_path, u"allowed.doc",
                                        std::vector<std::u16string>())));

  enterprise_connectors::ContentAnalysisDelegate::Data data;
  enterprise_connectors::ContentAnalysisDelegate::Result result;

  base::FilePath expected_fusebox_path = GetParam().expected_fusebox_path;
  bool virtual_file_is_scanned = !expected_fusebox_path.empty();

  if (virtual_file_is_scanned) {
    data.paths.push_back(expected_fusebox_path);
    result.paths_results.push_back(false);  // blocked
  }

  data.paths.push_back(blocked_native_path);
  result.paths_results.push_back(false);  // blocked

  data.paths.push_back(allowed_native_path);
  result.paths_results.push_back(true);  // allowed

  ContentAnalysisCompletionCallback(file_select_helper.get(),
                                    std::move(orig_files), data, result);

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

const FuseboxFileParams kFuseboxTestCases[] = {
    // Case 0: Virtual file -> Should substitute Fusebox path
    {.virtual_path =
         base::FilePath(FILE_PATH_LITERAL("fake_mount/virtual_doc.docx")),
     .expected_fusebox_path = base::FilePath(
         FILE_PATH_LITERAL("/media/fuse/fusebox/fake_mount/virtual_doc.docx"))},
    // Case 1: Virtual file not backed by fusebox -> Should return empty
    {.virtual_path =
         base::FilePath(FILE_PATH_LITERAL("not_backed_mount/virtual_doc.docx")),
     .expected_fusebox_path = base::FilePath()},

};

INSTANTIATE_TEST_SUITE_P(MaybeSubstituteFuseboxFilePath,
                         MaybeSubstituteFuseboxFilePathParamTest,
                         testing::ValuesIn(kFuseboxTestCases));

#endif  // BUILDFLAG(IS_CHROMEOS)
