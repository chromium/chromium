// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_logging_settings.h"
#include "base/test/test_file_util.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "build/build_config.h"
#include "content/browser/file_system_access/file_system_access_manager_impl.h"
#include "content/browser/file_system_access/fixed_file_system_access_permission_grant.h"
#include "content/browser/file_system_access/mock_file_system_access_permission_context.h"
#include "content/browser/file_system_access/mock_file_system_access_permission_grant.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/fake_file_system_access_permission_context.h"
#include "content/public/test/file_system_chooser_test_helpers.h"
#include "content/public/test/test_devtools_protocol_client.h"
#include "content/public/test/test_utils.h"
#include "content/shell/browser/shell.h"
#include "content/test/content_browser_test_utils_internal.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "storage/browser/file_system/external_mount_points.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_manager.mojom-shared.h"
#include "third_party/blink/public/mojom/frame/fullscreen.mojom.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "ui/shell_dialogs/select_file_dialog_factory.h"
#include "ui/shell_dialogs/select_file_policy.h"
#include "ui/shell_dialogs/selected_file_info.h"
#include "url/origin.h"

#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_ANDROID)
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "base/files/scoped_file.h"
#include "base/posix/eintr_wrapper.h"
#endif

namespace content {

using base::test::RunOnceCallback;
using blink::mojom::PermissionStatus;
using SensitiveEntryResult =
    FileSystemAccessPermissionContext::SensitiveEntryResult;

static constexpr char kTestMountPoint[] = "testfs";

#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_ANDROID)
namespace {

class ScopedUmaskSetter {
 public:
  explicit ScopedUmaskSetter(mode_t target_mask)
      : old_umask_(umask(target_mask)) {}
  ScopedUmaskSetter(const ScopedUmaskSetter&) = delete;
  ScopedUmaskSetter& operator=(const ScopedUmaskSetter&) = delete;
  ~ScopedUmaskSetter() { umask(old_umask_); }

 private:
  const mode_t old_umask_;
};

}  // namespace
#endif

// This browser test implements end-to-end tests for the file picker
// APIs.
class FileSystemChooserBrowserTest : public ContentBrowserTest {
 public:
  FileSystemChooserBrowserTest() {
    scoped_features_.InitAndEnableFeature(
        blink::features::kFileSystemAccessLocal);
    vmodule_switches_.InitWithSwitches(
        "file_system_chooser=1,web_contents_based_canceller=1");
  }

  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
#if BUILDFLAG(IS_WIN)
    // Convert path to long format to avoid mixing long and 8.3 formats in test.
    ASSERT_TRUE(temp_dir_.Set(base::MakeLongFilePath(temp_dir_.Take())));
#endif  // BUILDFLAG(IS_WIN)

    // Register an external mount point to test support for virtual paths.
    // This maps the virtual path a native local path to make these tests work
    // on all platforms. We're not testing more complicated ChromeOS specific
    // file system backends here.
    storage::ExternalMountPoints::GetSystemInstance()->RegisterFileSystem(
        kTestMountPoint, storage::kFileSystemTypeLocal,
        storage::FileSystemMountOption(), temp_dir_.GetPath());

    ASSERT_TRUE(embedded_test_server()->Start());

    RenderWidgetHostImpl::DisableResizeAckCheckForTesting();
    ContentBrowserTest::SetUp();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    // Enable experimental web platform features to enable write access.
    command_line->AppendSwitch(
        switches::kEnableExperimentalWebPlatformFeatures);
  }

  void TearDown() override {
    ContentBrowserTest::TearDown();
    storage::ExternalMountPoints::GetSystemInstance()->RevokeFileSystem(
        kTestMountPoint);
    ASSERT_TRUE(temp_dir_.Delete());
  }

  bool IsFullscreen() {
    WebContents* web_contents = shell()->web_contents();
    return web_contents->IsFullscreen();
  }

  void EnterFullscreen() {
    WebContentsImpl* web_contents_impl =
        static_cast<WebContentsImpl*>(shell()->web_contents());
    web_contents_impl->EnterFullscreenMode(
        web_contents_impl->GetPrimaryMainFrame(), {});
  }

  base::FilePath CreateTestFile(const std::string& contents) {
    base::ScopedAllowBlockingForTesting allow_blocking;
    base::FilePath result;
    EXPECT_TRUE(base::CreateTemporaryFileInDir(temp_dir_.GetPath(), &result));
    EXPECT_TRUE(base::WriteFile(result, contents));
    return result;
  }

  base::FilePath CreateTestDir() {
    base::ScopedAllowBlockingForTesting allow_blocking;
    base::FilePath result;
    EXPECT_TRUE(base::CreateTemporaryDirInDir(
        temp_dir_.GetPath(), FILE_PATH_LITERAL("test"), &result));
    return result;
  }

  // Makes the `FileSystemAccessManagerImpl` of the shell use
  // `permission_context` until the returned object is destroyed, which has to
  // happen before `permission_context` is destroyed.
  base::ScopedClosureRunner SetPermissionContext(
      FileSystemAccessPermissionContext* permission_context) {
    auto* manager = static_cast<FileSystemAccessManagerImpl*>(
        shell()
            ->web_contents()
            ->GetBrowserContext()
            ->GetStoragePartition(shell()->web_contents()->GetSiteInstance())
            ->GetFileSystemAccessEntryFactory());
    manager->SetPermissionContextForTesting(permission_context);
    return base::ScopedClosureRunner(base::BindOnce(
        &FileSystemAccessManagerImpl::SetPermissionContextForTesting,
        base::WrapRefCounted(manager), nullptr));
  }

  // Expects the calls that a directory picker of the main frame makes on
  // `permission_context` when it shows one file dialog and `dir` is selected,
  // up to the permission requests on `read_grant` and `write_grant`.
  // `request_write` tells whether the picker asks for write access.
  void ExpectDirectoryPicker(
      MockFileSystemAccessPermissionContext& permission_context,
      const PathInfo& dir,
      bool request_write,
      scoped_refptr<MockFileSystemAccessPermissionGrant> read_grant,
      scoped_refptr<MockFileSystemAccessPermissionGrant> write_grant) {
    RenderFrameHost* rfh = shell()->web_contents()->GetPrimaryMainFrame();
    const url::Origin origin =
        url::Origin::Create(embedded_test_server()->GetURL("/title1.html"));

    EXPECT_CALL(permission_context, CanShowFilePicker(rfh))
        .WillOnce(testing::Return(base::ok()));

    EXPECT_CALL(permission_context, CanObtainReadPermission(origin))
        .WillOnce(testing::Return(true));
    if (request_write) {
      EXPECT_CALL(permission_context, CanObtainWritePermission(origin))
          .WillOnce(testing::Return(true));
    }

    EXPECT_CALL(permission_context,
                GetWellKnownDirectoryPath(
                    blink::mojom::WellKnownDirectory::kDirDocuments, origin))
        .WillOnce(testing::Return(base::FilePath()));
    EXPECT_CALL(permission_context,
                GetLastPickedDirectory(origin, std::string()))
        .WillOnce(testing::Return(PathInfo()));
    EXPECT_CALL(permission_context, GetPickerTitle(testing::_))
        .WillOnce(testing::Return(std::u16string()));
    EXPECT_CALL(permission_context,
                SetLastPickedDirectory(origin, std::string(), dir));

    EXPECT_CALL(permission_context,
                ConfirmSensitiveEntryAccess_(
                    origin, dir,
                    FileSystemAccessPermissionContext::HandleType::kDirectory,
                    FileSystemAccessPermissionContext::AccessTrigger::kOpen,
                    rfh->GetGlobalId(), testing::_))
        .WillOnce(RunOnceCallback<5>(SensitiveEntryResult::kAllowed));

    EXPECT_CALL(permission_context,
                GetReadPermissionGrant(
                    origin, dir,
                    FileSystemAccessPermissionContext::HandleType::kDirectory,
                    FileSystemAccessPermissionContext::AccessTrigger::kOpen))
        .WillOnce(testing::Return(read_grant));
    EXPECT_CALL(permission_context,
                GetWritePermissionGrant(
                    origin, dir,
                    FileSystemAccessPermissionContext::HandleType::kDirectory,
                    FileSystemAccessPermissionContext::AccessTrigger::kOpen))
        .WillOnce(testing::Return(write_grant));
    EXPECT_CALL(permission_context, CheckPathsAgainstEnterprisePolicy(
                                        testing::_, testing::_, testing::_))
        .WillOnce([](std::vector<PathInfo> entries,
                     content::GlobalRenderFrameHostId frame_id,
                     FileSystemAccessPermissionContext::
                         EntriesAllowedByEnterprisePolicyCallback callback) {
          std::move(callback).Run(std::move(entries));
        });
  }

  static void SetInterceptFileChooserInBrowser(
      TestDevToolsProtocolClient& client,
      bool enabled) {
    base::DictValue params;
    params.Set("enabled", enabled);
    if (enabled) {
      params.Set("mode", "handle");
    }
    ASSERT_TRUE(client.SendCommandSync("Page.setInterceptFileChooserDialog",
                                       std::move(params)));
  }

  static void AcceptNextFileChooser(TestDevToolsProtocolClient& client,
                                    const base::FilePath& path) {
    base::DictValue notification = client.WaitForNotification(
        "Page.fileChooserOpened", /*allow_existing=*/true);
    const std::optional<std::string_view> request_id =
        notification.FindStr("requestId");
    ASSERT_TRUE(request_id);
    base::DictValue params;
    params.Set("requestId", *request_id);
    params.Set("action", "accept");
    base::ListValue paths;
    paths.Append(path.AsUTF8Unsafe());
    params.Set("paths", std::move(paths));
    ASSERT_TRUE(
        client.SendCommandSync("Page.handleFileChooser", std::move(params)));
  }

 protected:
  base::ScopedTempDir temp_dir_;
  SelectFileDialogParams dialog_params_;

 private:
  base::test::ScopedFeatureList scoped_features_;
  logging::ScopedVmoduleSwitches vmodule_switches_;
};

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, CancelDialog) {
  ScopedSelectFileDialogFactory dialog_factory;
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  auto result = EvalJs(shell(), "self.showOpenFilePicker()");
  EXPECT_TRUE(result.ExtractError().find("aborted") != std::string::npos)
      << result;
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, OpenFile) {
  const std::string file_contents = "hello world!";
  const base::FilePath test_file = CreateTestFile(file_contents);
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_file}, &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ(test_file.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let [e] = await self.showOpenFilePicker();"
                   "  self.selected_entry = e;"
                   "  return e.name; })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_OPEN_FILE, dialog_params_.type);
  EXPECT_EQ(shell()->web_contents()->GetTopLevelNativeWindow(),
            dialog_params_.owning_window);
  EXPECT_EQ(
      file_contents,
      EvalJs(shell(),
             "(async () => { const file = await self.selected_entry.getFile(); "
             "return await file.text(); })()"));
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, OpenFileNonASCII) {
  const std::string file_contents = "hello world!";
  const base::FilePath test_file =
      temp_dir_.GetPath().Append(base::FilePath::FromUTF8Unsafe("😋.txt"));
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    EXPECT_TRUE(base::WriteFile(test_file, file_contents));
  }

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_file}, &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ(test_file.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let [e] = await self.showOpenFilePicker();"
                   "  self.selected_entry = e;"
                   "  return e.name; })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_OPEN_FILE, dialog_params_.type);
  EXPECT_EQ(shell()->web_contents()->GetTopLevelNativeWindow(),
            dialog_params_.owning_window);
  EXPECT_EQ(
      file_contents,
      EvalJs(shell(),
             "(async () => { const file = await self.selected_entry.getFile(); "
             "return await file.text(); })()"));
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       OpenFile_DisplayNameNotBaseName) {
  const base::FilePath test_file = CreateTestFile("hello world!");
  std::string display_name = "display-name";
  ui::SelectedFileInfo selected_file = {test_file, test_file};
  selected_file.display_name = base::FilePath::FromASCII(display_name).value();

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<ui::SelectedFileInfo>{selected_file}, &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ(display_name, EvalJs(shell(),
                                 "(async () => {"
                                 "  let [e] = await self.showOpenFilePicker();"
                                 "  return e.name; })()"));
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, FullscreenOpenFile) {
  const std::string file_contents = "hello world!";
  const base::FilePath test_file = CreateTestFile(file_contents);
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_file}, &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EnterFullscreen();
  EXPECT_TRUE(IsFullscreen());
  EXPECT_EQ(test_file.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let [e] = await self.showOpenFilePicker();"
                   "  self.selected_entry = e;"
                   "  return e.name; })()"));
  EXPECT_FALSE(IsFullscreen());
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       OpenFile_BlockedPermission) {
  const base::FilePath test_file = CreateTestFile("Save File");
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_file}, &dialog_params_));

  testing::StrictMock<MockFileSystemAccessPermissionContext> permission_context;
  static_cast<FileSystemAccessManagerImpl*>(
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetStoragePartition(shell()->web_contents()->GetSiteInstance())
          ->GetFileSystemAccessEntryFactory())
      ->SetPermissionContextForTesting(&permission_context);

  EXPECT_CALL(permission_context,
              CanObtainReadPermission(url::Origin::Create(
                  embedded_test_server()->GetURL("/title1.html"))))
      .WillOnce(testing::Return(false));

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  auto result = EvalJs(shell(), "self.showOpenFilePicker()");
  EXPECT_TRUE(result.ExtractError().find("not allowed") != std::string::npos)
      << result;
  EXPECT_EQ(ui::SelectFileDialog::SELECT_NONE, dialog_params_.type);
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, OpenFile_ExternalPath) {
  const std::string file_contents = "hello world!";
  const base::FilePath test_file = CreateTestFile(file_contents);
  const base::FilePath virtual_path =
      base::FilePath::FromASCII(kTestMountPoint).Append(test_file.BaseName());

  ui::SelectedFileInfo selected_file = {base::FilePath(), base::FilePath()};
  selected_file.virtual_path = virtual_path;

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<ui::SelectedFileInfo>{selected_file}, &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ(virtual_path.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let [e] = await self.showOpenFilePicker();"
                   "  self.selected_entry = e;"
                   "  return e.name; })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_OPEN_FILE, dialog_params_.type);
  EXPECT_EQ(shell()->web_contents()->GetTopLevelNativeWindow(),
            dialog_params_.owning_window);
  EXPECT_EQ(
      file_contents,
      EvalJs(shell(),
             "(async () => { const file = await self.selected_entry.getFile(); "
             "return await file.text(); })()"));
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, SaveFile_NonExistingFile) {
  const std::string file_contents = "file contents to write";
  const base::FilePath test_file = CreateTestFile("");
  {
    // Delete file, since SaveFile should be able to deal with non-existing
    // files.
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::DeleteFile(test_file));
  }
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_file}, &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  {
#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_ANDROID)
    ScopedUmaskSetter scoped_umask(0002);
#endif
    EXPECT_EQ(test_file.BaseName().AsUTF8Unsafe(),
              EvalJs(shell(),
                     "(async () => {"
                     "  let e = await self.showSaveFilePicker();"
                     "  self.entry = e;"
                     "  return e.name; })()"));
  }
#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_ANDROID)
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    int mode;
    ASSERT_TRUE(base::GetPosixFilePermissions(test_file, &mode));
    EXPECT_EQ(0664, mode & base::FILE_PERMISSION_MASK);
  }
#endif
  EXPECT_EQ(ui::SelectFileDialog::SELECT_SAVEAS_FILE, dialog_params_.type);
  EXPECT_EQ(static_cast<int>(file_contents.size()),
            EvalJs(shell(),
                   JsReplace("(async () => {"
                             "  const w = await self.entry.createWritable();"
                             "  await w.write(new Blob([$1]));"
                             "  await w.close();"
                             "  return (await self.entry.getFile()).size; })()",
                             file_contents)));
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    std::string read_contents;
    EXPECT_TRUE(base::ReadFileToString(test_file, &read_contents));
    EXPECT_EQ(file_contents, read_contents);
  }
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       SaveFile_TruncatesExistingFile) {
  const base::FilePath test_file = CreateTestFile("Hello World");
#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_ANDROID)
  constexpr int kInitialMode = 0620;
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::SetPosixFilePermissions(test_file, kInitialMode));
  }
#endif

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_file}, &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ(test_file.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let e = await self.showSaveFilePicker();"
                   "  self.entry = e;"
                   "  return e.name; })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_SAVEAS_FILE, dialog_params_.type);
  EXPECT_EQ("",
            EvalJs(shell(),
                   "(async () => { const file = await self.entry.getFile(); "
                   "return await file.text(); })()"));
#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_ANDROID)
  base::ScopedAllowBlockingForTesting allow_blocking;
  int mode;
  ASSERT_TRUE(base::GetPosixFilePermissions(test_file, &mode));
  EXPECT_EQ(kInitialMode, mode & base::FILE_PERMISSION_MASK);
#endif
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, SaveFile_CancelDialog) {
  ScopedSelectFileDialogFactory dialog_factory;
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ("AbortError", EvalJs(shell(),
                                 "self.showSaveFilePicker().then("
                                 "() => 'unexpected success', e => e.name)"));
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, SaveFile_ReadOnlyFile) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  const std::string file_contents = "existing contents";
  const base::FilePath test_file = CreateTestFile(file_contents);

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

    ui::ScopedSetSelectFileDialogFactory dialog_factory(
        std::make_unique<FakeSelectFileDialogFactory>(
            std::vector<base::FilePath>{test_file}, &dialog_params_));
    ASSERT_TRUE(
        NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
    EXPECT_EQ("NoModificationAllowedError",
              EvalJs(shell(),
                     "self.showSaveFilePicker().then("
                     "() => 'unexpected success', e => e.name)"));
  }

  std::string actual_contents;
  ASSERT_TRUE(base::ReadFileToString(test_file, &actual_contents));
  EXPECT_EQ(file_contents, actual_contents);
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       SaveFile_MissingParentDirectory) {
  const base::FilePath test_file =
      temp_dir_.GetPath().AppendASCII("missing").AppendASCII("file");
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_file}, &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ("NotFoundError",
            EvalJs(shell(),
                   "self.showSaveFilePicker().then("
                   "() => 'unexpected success', e => e.name)"));

  base::ScopedAllowBlockingForTesting allow_blocking;
  EXPECT_FALSE(base::PathExists(test_file));
}

#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       SaveFile_RejectsSymbolicLink) {
  const std::string target_contents = "target contents";
  const base::FilePath target_file = CreateTestFile(target_contents);
  const base::FilePath symbolic_link =
      target_file.DirName().AppendASCII("symbolic-link");
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::CreateSymbolicLink(target_file, symbolic_link));
  }

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{symbolic_link}, &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ(true, EvalJs(shell(),
                         "(async () => {"
                         "  try {"
                         "    await self.showSaveFilePicker();"
                         "    return false;"
                         "  } catch (e) {"
                         "    return true;"
                         "  }"
                         "})()"));

  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    std::string actual_contents;
    ASSERT_TRUE(base::ReadFileToString(target_file, &actual_contents));
    EXPECT_EQ(target_contents, actual_contents);
  }
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, SaveFile_RejectsFifo) {
  const base::FilePath fifo_path = temp_dir_.GetPath().AppendASCII("fifo");
  base::ScopedFD fifo_reader;
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_EQ(0, mkfifo(fifo_path.value().c_str(), 0600));
    // Keep a reader open so the write-only open succeeds and exercises the
    // regular-file check.
    fifo_reader.reset(HANDLE_EINTR(
        open(fifo_path.value().c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC)));
  }
  ASSERT_TRUE(fifo_reader.is_valid());

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{fifo_path}, &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ(true, EvalJs(shell(),
                         "(async () => {"
                         "  try {"
                         "    await self.showSaveFilePicker();"
                         "    return false;"
                         "  } catch (e) {"
                         "    return true;"
                         "  }"
                         "})()"));
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       SaveFile_RejectsFifoWithoutReader) {
  const base::FilePath fifo_path =
      temp_dir_.GetPath().AppendASCII("fifo-without-reader");
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_EQ(0, mkfifo(fifo_path.value().c_str(), 0600));
  }

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{fifo_path}, &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ(true, EvalJs(shell(),
                         "(async () => {"
                         "  try {"
                         "    await self.showSaveFilePicker();"
                         "    return false;"
                         "  } catch (e) {"
                         "    return true;"
                         "  }"
                         "})()"));
}
#endif

#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       SaveFile_ExternalPathUsesStorageBackend) {
  const base::FilePath test_file =
      temp_dir_.GetPath().AppendASCII("external-save");
  const base::FilePath virtual_path =
      base::FilePath::FromASCII(kTestMountPoint).Append(test_file.BaseName());
  ui::SelectedFileInfo selected_file = {base::FilePath(), base::FilePath()};
  selected_file.virtual_path = virtual_path;

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<ui::SelectedFileInfo>{selected_file}, &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  {
    ScopedUmaskSetter scoped_umask(0022);
    EXPECT_EQ(virtual_path.BaseName().AsUTF8Unsafe(),
              EvalJs(shell(), "self.showSaveFilePicker().then(e => e.name)"));
  }

  base::ScopedAllowBlockingForTesting allow_blocking;
  int mode;
  ASSERT_TRUE(base::GetPosixFilePermissions(test_file, &mode));
  EXPECT_EQ(0600, mode & base::FILE_PERMISSION_MASK);
}
#endif

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       SaveFile_NoEnterpriseChecks) {
  const PathInfo test_file_info(CreateTestFile("Save File"));
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_file_info.path}, &dialog_params_));

  testing::StrictMock<MockFileSystemAccessPermissionContext> permission_context;
  static_cast<FileSystemAccessManagerImpl*>(
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetStoragePartition(shell()->web_contents()->GetSiteInstance())
          ->GetFileSystemAccessEntryFactory())
      ->SetPermissionContextForTesting(&permission_context);

  auto read_grant = base::MakeRefCounted<
      testing::StrictMock<MockFileSystemAccessPermissionGrant>>();
  auto write_grant = base::MakeRefCounted<
      testing::StrictMock<MockFileSystemAccessPermissionGrant>>();

  auto origin =
      url::Origin::Create(embedded_test_server()->GetURL("/title1.html"));
  auto frame_id = GlobalRenderFrameHostId(
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID(),
      shell()->web_contents()->GetPrimaryMainFrame()->GetRoutingID());

  EXPECT_CALL(permission_context, CanObtainReadPermission(origin))
      .WillOnce(testing::Return(true));
  EXPECT_CALL(permission_context, CanObtainWritePermission(origin))
      .WillOnce(testing::Return(true));

  EXPECT_CALL(permission_context,
              CanShowFilePicker(shell()->web_contents()->GetPrimaryMainFrame()))
      .WillOnce(testing::Return(base::ok()));

  EXPECT_CALL(permission_context,
              GetWellKnownDirectoryPath(
                  blink::mojom::WellKnownDirectory::kDirDocuments, origin))
      .WillOnce(testing::Return(base::FilePath()));
  EXPECT_CALL(permission_context, GetLastPickedDirectory(origin, std::string()))
      .WillOnce(testing::Return(PathInfo()));
  EXPECT_CALL(permission_context, GetPickerTitle(testing::_))
      .WillOnce(testing::Return(std::u16string()));
  EXPECT_CALL(permission_context,
              SetLastPickedDirectory(testing::_, testing::_, testing::_));
  EXPECT_CALL(permission_context,
              OnFileCreatedFromShowSaveFilePicker(testing::_, testing::_))
      .WillOnce(testing::Return());

  EXPECT_CALL(permission_context,
              ConfirmSensitiveEntryAccess_(
                  origin, test_file_info,
                  FileSystemAccessPermissionContext::HandleType::kFile,
                  FileSystemAccessPermissionContext::AccessTrigger::kSave,
                  frame_id, testing::_))
      .WillOnce(RunOnceCallback<5>(SensitiveEntryResult::kAllowed));

  EXPECT_CALL(permission_context,
              GetReadPermissionGrant(
                  origin, test_file_info,
                  FileSystemAccessPermissionContext::HandleType::kFile,
                  FileSystemAccessPermissionContext::AccessTrigger::kSave))
      .WillOnce(testing::Return(read_grant));
  EXPECT_CALL(permission_context,
              GetWritePermissionGrant(
                  origin, test_file_info,
                  FileSystemAccessPermissionContext::HandleType::kFile,
                  FileSystemAccessPermissionContext::AccessTrigger::kSave))
      .WillOnce(testing::Return(write_grant));

  EXPECT_CALL(permission_context, CheckPathsAgainstEnterprisePolicy(
                                      testing::_, testing::_, testing::_))
                                      .Times(0);

  EXPECT_CALL(*read_grant, GetStatus())
      .WillRepeatedly(testing::Return(PermissionStatus::GRANTED));
  EXPECT_CALL(*write_grant, GetStatus())
      .WillRepeatedly(testing::Return(PermissionStatus::GRANTED));

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ(test_file_info.path.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let e = await self.showSaveFilePicker();"
                   "  self.selected_entry = e;"
                   "  return e.name; })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_SAVEAS_FILE, dialog_params_.type);
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       SaveFile_BlockedPermission) {
  const base::FilePath test_file = CreateTestFile("Save File");
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_file}, &dialog_params_));

  testing::StrictMock<MockFileSystemAccessPermissionContext> permission_context;
  static_cast<FileSystemAccessManagerImpl*>(
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetStoragePartition(shell()->web_contents()->GetSiteInstance())
          ->GetFileSystemAccessEntryFactory())
      ->SetPermissionContextForTesting(&permission_context);

  EXPECT_CALL(permission_context,
              CanObtainReadPermission(url::Origin::Create(
                  embedded_test_server()->GetURL("/title1.html"))))
      .WillOnce(testing::Return(true));
  EXPECT_CALL(permission_context,
              CanObtainWritePermission(url::Origin::Create(
                  embedded_test_server()->GetURL("/title1.html"))))
      .WillOnce(testing::Return(false));

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  auto result = EvalJs(shell(), "self.showSaveFilePicker()");
  EXPECT_TRUE(result.ExtractError().find("not allowed") != std::string::npos)
      << result;
  EXPECT_EQ(ui::SelectFileDialog::SELECT_NONE, dialog_params_.type);
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, FullscreenSaveFile) {
  const base::FilePath test_file = CreateTestFile("Hello World");

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_file}, &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EnterFullscreen();
  EXPECT_EQ(test_file.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let e = await self.showSaveFilePicker();"
                   "  self.entry = e;"
                   "  return e.name; })()"));
  EXPECT_FALSE(IsFullscreen());
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, OpenMultipleFiles) {
  const base::FilePath test_file1 = CreateTestFile("file1");
  const base::FilePath test_file2 = CreateTestFile("file2");
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_file1, test_file2},
          &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ(ListValueOf(test_file1.BaseName().AsUTF8Unsafe(),
                        test_file2.BaseName().AsUTF8Unsafe()),
            EvalJs(shell(),
                   "(async () => {"
                   "  let e = await self.showOpenFilePicker("
                   "      {multiple: true});"
                   "  return e.map(x => x.name); })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_OPEN_MULTI_FILE, dialog_params_.type);
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       FullscreenOpenMultipleFiles) {
  const base::FilePath test_file1 = CreateTestFile("file1");
  const base::FilePath test_file2 = CreateTestFile("file2");
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_file1, test_file2},
          &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EnterFullscreen();
  EXPECT_EQ(ListValueOf(test_file1.BaseName().AsUTF8Unsafe(),
                        test_file2.BaseName().AsUTF8Unsafe()),
            EvalJs(shell(),
                   "(async () => {"
                   "  let e = await self.showOpenFilePicker("
                   "      {multiple: true});"
                   "  return e.map(x => x.name); })()"));
  EXPECT_FALSE(IsFullscreen());
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, OpenDirectory) {
  base::FilePath test_dir = CreateTestDir();
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_dir}, &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ(test_dir.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let e = await self.showDirectoryPicker();"
                   "  self.selected_entry = e;"
                   "  return e.name; })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_FOLDER, dialog_params_.type);
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, FullscreenOpenDirectory) {
  base::FilePath test_dir = CreateTestDir();
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_dir}, &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EnterFullscreen();
  EXPECT_EQ(test_dir.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let e = await self.showDirectoryPicker();"
                   "  self.selected_entry = e;"
                   "  return e.name; })()"));
  EXPECT_FALSE(IsFullscreen());
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       OpenDirectory_BlockedPermission) {
  base::FilePath test_dir = CreateTestDir();
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_dir}, &dialog_params_));

  testing::StrictMock<MockFileSystemAccessPermissionContext> permission_context;
  static_cast<FileSystemAccessManagerImpl*>(
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetStoragePartition(shell()->web_contents()->GetSiteInstance())
          ->GetFileSystemAccessEntryFactory())
      ->SetPermissionContextForTesting(&permission_context);

  EXPECT_CALL(permission_context,
              CanObtainReadPermission(url::Origin::Create(
                  embedded_test_server()->GetURL("/title1.html"))))
      .WillOnce(testing::Return(false));

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  auto result = EvalJs(shell(), "self.showDirectoryPicker()");
  EXPECT_TRUE(result.ExtractError().find("not allowed") != std::string::npos)
      << result;
  EXPECT_EQ(ui::SelectFileDialog::SELECT_NONE, dialog_params_.type);
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, OpenDirectory_DenyAccess) {
  PathInfo test_dir_info(CreateTestDir());
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_dir_info.path}, &dialog_params_));

  testing::StrictMock<MockFileSystemAccessPermissionContext> permission_context;
  static_cast<FileSystemAccessManagerImpl*>(
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetStoragePartition(shell()->web_contents()->GetSiteInstance())
          ->GetFileSystemAccessEntryFactory())
      ->SetPermissionContextForTesting(&permission_context);

  auto read_grant = base::MakeRefCounted<
      testing::StrictMock<MockFileSystemAccessPermissionGrant>>();
  auto write_grant = base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
      PermissionStatus::ASK, PathInfo());

  auto origin =
      url::Origin::Create(embedded_test_server()->GetURL("/title1.html"));
  auto frame_id = GlobalRenderFrameHostId(
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID(),
      shell()->web_contents()->GetPrimaryMainFrame()->GetRoutingID());

  EXPECT_CALL(permission_context,
              CanShowFilePicker(shell()->web_contents()->GetPrimaryMainFrame()))
      .WillOnce(testing::Return(base::ok()));

  EXPECT_CALL(permission_context, CanObtainReadPermission(origin))
      .WillOnce(testing::Return(true));

  EXPECT_CALL(permission_context,
              GetWellKnownDirectoryPath(
                  blink::mojom::WellKnownDirectory::kDirDocuments, origin))
      .WillOnce(testing::Return(base::FilePath()));
  EXPECT_CALL(permission_context, GetLastPickedDirectory(origin, std::string()))
      .WillOnce(testing::Return(PathInfo()));
  EXPECT_CALL(permission_context, GetPickerTitle(testing::_))
      .WillOnce(testing::Return(std::u16string()));
  EXPECT_CALL(permission_context,
              SetLastPickedDirectory(origin, std::string(), test_dir_info));

  EXPECT_CALL(permission_context,
              ConfirmSensitiveEntryAccess_(
                  origin, test_dir_info,
                  FileSystemAccessPermissionContext::HandleType::kDirectory,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen,
                  frame_id, testing::_))
      .WillOnce(RunOnceCallback<5>(SensitiveEntryResult::kAllowed));

  EXPECT_CALL(permission_context,
              GetReadPermissionGrant(
                  origin, test_dir_info,
                  FileSystemAccessPermissionContext::HandleType::kDirectory,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(read_grant));
  EXPECT_CALL(permission_context,
              GetWritePermissionGrant(
                  origin, test_dir_info,
                  FileSystemAccessPermissionContext::HandleType::kDirectory,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(write_grant));
  EXPECT_CALL(permission_context, CheckPathsAgainstEnterprisePolicy(
                                      testing::_, testing::_, testing::_))
      .WillOnce([](std::vector<PathInfo> entries,
                   content::GlobalRenderFrameHostId frame_id,
                   FileSystemAccessPermissionContext::
                       EntriesAllowedByEnterprisePolicyCallback callback) {
        std::move(callback).Run(std::move(entries));
      });

  EXPECT_CALL(
      *read_grant,
      RequestPermission_(
          frame_id,
          FileSystemAccessPermissionGrant::UserActivationState::kNotRequired,
          testing::_))
      .WillOnce(RunOnceCallback<2>(FileSystemAccessPermissionGrant::
                                       PermissionRequestOutcome::kUserDenied));
  EXPECT_CALL(*read_grant, GetStatus())
      .WillRepeatedly(testing::Return(PermissionStatus::ASK));

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  auto result = EvalJs(shell(), "self.showDirectoryPicker()");
  EXPECT_TRUE(result.ExtractError().find("aborted") != std::string::npos)
      << result;
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       OpenDirectoryWithReadAccess) {
  PathInfo test_dir_info(CreateTestDir());
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_dir_info.path}, &dialog_params_));

  testing::StrictMock<MockFileSystemAccessPermissionContext> permission_context;
  static_cast<FileSystemAccessManagerImpl*>(
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetStoragePartition(shell()->web_contents()->GetSiteInstance())
          ->GetFileSystemAccessEntryFactory())
      ->SetPermissionContextForTesting(&permission_context);

  auto read_grant = base::MakeRefCounted<
      testing::StrictMock<MockFileSystemAccessPermissionGrant>>();
  auto write_grant = base::MakeRefCounted<
      testing::StrictMock<MockFileSystemAccessPermissionGrant>>();

  auto origin =
      url::Origin::Create(embedded_test_server()->GetURL("/title1.html"));
  auto frame_id = GlobalRenderFrameHostId(
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID(),
      shell()->web_contents()->GetPrimaryMainFrame()->GetRoutingID());

  EXPECT_CALL(permission_context,
              CanShowFilePicker(shell()->web_contents()->GetPrimaryMainFrame()))
      .WillOnce(testing::Return(base::ok()));

  EXPECT_CALL(permission_context, CanObtainReadPermission(origin))
      .WillOnce(testing::Return(true));

  EXPECT_CALL(permission_context,
              GetWellKnownDirectoryPath(
                  blink::mojom::WellKnownDirectory::kDirDocuments, origin))
      .WillOnce(testing::Return(base::FilePath()));
  EXPECT_CALL(permission_context, GetLastPickedDirectory(origin, std::string()))
      .WillOnce(testing::Return(PathInfo()));
  EXPECT_CALL(permission_context, GetPickerTitle(testing::_))
      .WillOnce(testing::Return(std::u16string()));
  EXPECT_CALL(permission_context,
              SetLastPickedDirectory(origin, std::string(), test_dir_info));

  EXPECT_CALL(permission_context,
              ConfirmSensitiveEntryAccess_(
                  origin, test_dir_info,
                  FileSystemAccessPermissionContext::HandleType::kDirectory,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen,
                  frame_id, testing::_))
      .WillOnce(RunOnceCallback<5>(SensitiveEntryResult::kAllowed));

  EXPECT_CALL(permission_context,
              GetReadPermissionGrant(
                  origin, test_dir_info,
                  FileSystemAccessPermissionContext::HandleType::kDirectory,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(read_grant));
  EXPECT_CALL(permission_context,
              GetWritePermissionGrant(
                  origin, test_dir_info,
                  FileSystemAccessPermissionContext::HandleType::kDirectory,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(write_grant));
  EXPECT_CALL(permission_context, CheckPathsAgainstEnterprisePolicy(
                                      testing::_, testing::_, testing::_))
      .WillOnce([](std::vector<PathInfo> entries,
                   content::GlobalRenderFrameHostId frame_id,
                   FileSystemAccessPermissionContext::
                       EntriesAllowedByEnterprisePolicyCallback callback) {
        std::move(callback).Run(std::move(entries));
      });

  EXPECT_CALL(
      *read_grant,
      RequestPermission_(
          frame_id,
          FileSystemAccessPermissionGrant::UserActivationState::kNotRequired,
          testing::_))
      .WillOnce(RunOnceCallback<2>(FileSystemAccessPermissionGrant::
                                       PermissionRequestOutcome::kUserGranted));
  EXPECT_CALL(*read_grant, GetStatus())
      .WillRepeatedly(testing::Return(PermissionStatus::GRANTED));

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ(test_dir_info.path.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let e = await self.showDirectoryPicker({mode: 'read'});"
                   "  self.selected_entry = e;"
                   "  return e.name; })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_FOLDER, dialog_params_.type);
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       OpenDirectoryWithReadWriteAccess) {
  PathInfo test_dir_info(CreateTestDir());
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_dir_info.path}, &dialog_params_));

  testing::StrictMock<MockFileSystemAccessPermissionContext> permission_context;
  base::ScopedClosureRunner reset_permission_context =
      SetPermissionContext(&permission_context);

  auto read_grant = base::MakeRefCounted<
      testing::StrictMock<MockFileSystemAccessPermissionGrant>>();
  auto write_grant = base::MakeRefCounted<
      testing::StrictMock<MockFileSystemAccessPermissionGrant>>();

  ExpectDirectoryPicker(permission_context, test_dir_info,
                        /*request_write=*/true, read_grant, write_grant);

  const GlobalRenderFrameHostId frame_id =
      shell()->web_contents()->GetPrimaryMainFrame()->GetGlobalId();

  EXPECT_CALL(
      *read_grant,
      RequestPermission_(
          frame_id,
          FileSystemAccessPermissionGrant::UserActivationState::kNotRequired,
          testing::_))
      .WillOnce(RunOnceCallback<2>(FileSystemAccessPermissionGrant::
                                       PermissionRequestOutcome::kUserGranted));
  EXPECT_CALL(*read_grant, GetStatus())
      .WillRepeatedly(testing::Return(PermissionStatus::GRANTED));
  // Write permission should be requested alongside read permission.
  EXPECT_CALL(
      *write_grant,
      RequestPermission_(
          frame_id,
          FileSystemAccessPermissionGrant::UserActivationState::kNotRequired,
          testing::_))
      .WillOnce(RunOnceCallback<2>(FileSystemAccessPermissionGrant::
                                       PermissionRequestOutcome::kUserGranted));
  EXPECT_CALL(*write_grant, GetStatus())
      .WillRepeatedly(testing::Return(PermissionStatus::GRANTED));

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ(
      test_dir_info.path.BaseName().AsUTF8Unsafe(),
      EvalJs(shell(),
             "(async () => {"
             "  let e = await self.showDirectoryPicker({mode: 'readwrite'});"
             "  self.selected_entry = e;"
             "  return e.name; })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_FOLDER, dialog_params_.type);
}

// A directory picker whose file dialog is answered by a DevTools client
// (`Page.handleFileChooser` with `action: "accept"`) requests its permissions
// with `RequestPermissionForPickerAcceptedByDevTools()` instead of
// `RequestPermission()`.
IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       OpenDirectoryAcceptedByDevTools) {
  testing::StrictMock<MockFileSystemAccessPermissionContext> permission_context;
  base::ScopedClosureRunner reset_permission_context =
      SetPermissionContext(&permission_context);

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  const GlobalRenderFrameHostId frame_id =
      shell()->web_contents()->GetPrimaryMainFrame()->GetGlobalId();

  TestDevToolsProtocolClient devtools_client;
  devtools_client.AttachToWebContents(shell()->web_contents());
  base::ScopedClosureRunner detach_client(
      base::BindOnce(&TestDevToolsProtocolClient::DetachProtocolClient,
                     base::Unretained(&devtools_client)));

  SetInterceptFileChooserInBrowser(devtools_client, /*enabled=*/true);

  for (const bool request_write : {false, true}) {
    SCOPED_TRACE(testing::Message() << "request_write: " << request_write);
    PathInfo test_dir_info(CreateTestDir());

    auto read_grant = base::MakeRefCounted<
        testing::StrictMock<MockFileSystemAccessPermissionGrant>>();
    auto write_grant = base::MakeRefCounted<
        testing::StrictMock<MockFileSystemAccessPermissionGrant>>();
    ExpectDirectoryPicker(permission_context, test_dir_info, request_write,
                          read_grant, write_grant);

    EXPECT_CALL(*read_grant, RequestPermissionForPickerAcceptedByDevTools_(
                                 frame_id, testing::_))
        .WillOnce(
            RunOnceCallback<1>(FileSystemAccessPermissionGrant::
                                   PermissionRequestOutcome::kUserGranted));
    EXPECT_CALL(*read_grant, GetStatus())
        .WillRepeatedly(testing::Return(PermissionStatus::GRANTED));
    if (request_write) {
      // Write permission should be requested alongside read permission.
      EXPECT_CALL(*write_grant, RequestPermissionForPickerAcceptedByDevTools_(
                                    frame_id, testing::_))
          .WillOnce(
              RunOnceCallback<1>(FileSystemAccessPermissionGrant::
                                     PermissionRequestOutcome::kUserGranted));
      EXPECT_CALL(*write_grant, GetStatus())
          .WillRepeatedly(testing::Return(PermissionStatus::GRANTED));
    }

    ExecuteScriptAsync(shell(),
                       JsReplace("window.pickerResult = (async () => {"
                                 "  let e = await self.showDirectoryPicker("
                                 "      {mode: $1});"
                                 "  self.selected_entry = e;"
                                 "  return e.name; })()",
                                 request_write ? "readwrite" : "read"));
    AcceptNextFileChooser(devtools_client, test_dir_info.path);

    EXPECT_EQ(test_dir_info.path.BaseName().AsUTF8Unsafe(),
              EvalJs(shell(), "window.pickerResult"));
  }
}

// When a restricted directory is selected and the user asks to pick another
// one, the picker shows its file dialog again. Whether a DevTools client
// answers that dialog is determined anew: here the DevTools client stops
// intercepting file dialogs in between, so the permissions are requested with
// `RequestPermission()`.
IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       OpenDirectoryAcceptedByDevTools_RetryAfterReset) {
  PathInfo restricted_dir_info(CreateTestDir());
  PathInfo test_dir_info(CreateTestDir());
  // Answers the file dialogs that the DevTools client does not intercept.
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_dir_info.path}, &dialog_params_));

  testing::StrictMock<MockFileSystemAccessPermissionContext> permission_context;
  base::ScopedClosureRunner reset_permission_context =
      SetPermissionContext(&permission_context);

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  RenderFrameHost* rfh = shell()->web_contents()->GetPrimaryMainFrame();
  const GlobalRenderFrameHostId frame_id = rfh->GetGlobalId();

  TestDevToolsProtocolClient devtools_client;
  devtools_client.AttachToWebContents(shell()->web_contents());
  base::ScopedClosureRunner detach_client(
      base::BindOnce(&TestDevToolsProtocolClient::DetachProtocolClient,
                     base::Unretained(&devtools_client)));

  SetInterceptFileChooserInBrowser(devtools_client, /*enabled=*/true);

  auto read_grant = base::MakeRefCounted<
      testing::StrictMock<MockFileSystemAccessPermissionGrant>>();
  auto write_grant = base::MakeRefCounted<
      testing::StrictMock<MockFileSystemAccessPermissionGrant>>();
  ExpectDirectoryPicker(permission_context, test_dir_info,
                        /*request_write=*/true, read_grant, write_grant);

  // The first file dialog is answered by the DevTools client and selects the
  // restricted directory.
  EXPECT_CALL(permission_context, CanShowFilePicker(rfh))
      .WillOnce(testing::Return(base::ok()))
      .RetiresOnSaturation();
  EXPECT_CALL(
      permission_context,
      ConfirmSensitiveEntryAccess_(
          url::Origin::Create(embedded_test_server()->GetURL("/title1.html")),
          restricted_dir_info,
          FileSystemAccessPermissionContext::HandleType::kDirectory,
          FileSystemAccessPermissionContext::AccessTrigger::kOpen, frame_id,
          testing::_))
      .WillOnce(testing::DoAll(
          [&devtools_client]() {
            SetInterceptFileChooserInBrowser(devtools_client,
                                             /*enabled=*/false);
          },
          RunOnceCallback<5>(SensitiveEntryResult::kTryAgain)));

  EXPECT_CALL(
      *read_grant,
      RequestPermission_(
          frame_id,
          FileSystemAccessPermissionGrant::UserActivationState::kNotRequired,
          testing::_))
      .WillOnce(RunOnceCallback<2>(FileSystemAccessPermissionGrant::
                                       PermissionRequestOutcome::kUserGranted));
  EXPECT_CALL(*read_grant, GetStatus())
      .WillRepeatedly(testing::Return(PermissionStatus::GRANTED));
  EXPECT_CALL(
      *write_grant,
      RequestPermission_(
          frame_id,
          FileSystemAccessPermissionGrant::UserActivationState::kNotRequired,
          testing::_))
      .WillOnce(RunOnceCallback<2>(FileSystemAccessPermissionGrant::
                                       PermissionRequestOutcome::kUserGranted));
  EXPECT_CALL(*write_grant, GetStatus())
      .WillRepeatedly(testing::Return(PermissionStatus::GRANTED));

  ExecuteScriptAsync(
      shell(),
      "window.pickerResult = (async () => {"
      "  let e = await self.showDirectoryPicker({mode: 'readwrite'});"
      "  self.selected_entry = e;"
      "  return e.name; })()");
  AcceptNextFileChooser(devtools_client, restricted_dir_info.path);

  EXPECT_EQ(test_dir_info.path.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(), "window.pickerResult"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_FOLDER, dialog_params_.type);
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       SaveFile_SensitiveDirectory_ExistingFile) {
  const std::string file_contents = "Hello World";
  const base::FilePath test_file = CreateTestFile(file_contents);

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_file}, &dialog_params_));

  testing::StrictMock<MockFileSystemAccessPermissionContext> permission_context;
  static_cast<FileSystemAccessManagerImpl*>(
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetStoragePartition(shell()->web_contents()->GetSiteInstance())
          ->GetFileSystemAccessEntryFactory())
      ->SetPermissionContextForTesting(&permission_context);

  auto origin =
      url::Origin::Create(embedded_test_server()->GetURL("/title1.html"));
  auto frame_id = GlobalRenderFrameHostId(
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID(),
      shell()->web_contents()->GetPrimaryMainFrame()->GetRoutingID());

  EXPECT_CALL(permission_context, CanObtainReadPermission(origin))
      .WillOnce(testing::Return(true));
  EXPECT_CALL(permission_context, CanObtainWritePermission(origin))
      .WillOnce(testing::Return(true));

  EXPECT_CALL(permission_context,
              CanShowFilePicker(shell()->web_contents()->GetPrimaryMainFrame()))
      .WillOnce(testing::Return(base::ok()));

  EXPECT_CALL(permission_context,
              GetWellKnownDirectoryPath(
                  blink::mojom::WellKnownDirectory::kDirDocuments, origin))
      .WillOnce(testing::Return(base::FilePath()));
  EXPECT_CALL(permission_context, GetLastPickedDirectory(origin, std::string()))
      .WillOnce(testing::Return(PathInfo()));
  EXPECT_CALL(permission_context, GetPickerTitle(testing::_))
      .WillOnce(testing::Return(std::u16string()));

  EXPECT_CALL(permission_context,
              ConfirmSensitiveEntryAccess_(
                  origin, PathInfo(test_file),
                  FileSystemAccessPermissionContext::HandleType::kFile,
                  FileSystemAccessPermissionContext::AccessTrigger::kSave,
                  frame_id, testing::_))
      .WillOnce(RunOnceCallback<5>(SensitiveEntryResult::kAbort));

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  auto result = EvalJs(shell(), "self.showSaveFilePicker()");
  EXPECT_TRUE(result.ExtractError().find("aborted") != std::string::npos)
      << result;

  {
    // File should still exist, and be unmodified.
    base::ScopedAllowBlockingForTesting allow_blocking;
    std::string read_contents;
    EXPECT_TRUE(base::ReadFileToString(test_file, &read_contents));
    EXPECT_EQ(file_contents, read_contents);
  }
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       SaveFile_SensitiveDirectory_NonExistingFile) {
  const base::FilePath test_file = CreateTestFile("");
  {
    // Delete file, since SaveFile should be able to deal with non-existing
    // files.
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::DeleteFile(test_file));
  }

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_file}, &dialog_params_));

  testing::StrictMock<MockFileSystemAccessPermissionContext> permission_context;
  static_cast<FileSystemAccessManagerImpl*>(
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetStoragePartition(shell()->web_contents()->GetSiteInstance())
          ->GetFileSystemAccessEntryFactory())
      ->SetPermissionContextForTesting(&permission_context);

  auto origin =
      url::Origin::Create(embedded_test_server()->GetURL("/title1.html"));
  auto frame_id = GlobalRenderFrameHostId(
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID(),
      shell()->web_contents()->GetPrimaryMainFrame()->GetRoutingID());

  EXPECT_CALL(permission_context, CanObtainReadPermission(origin))
      .WillOnce(testing::Return(true));
  EXPECT_CALL(permission_context, CanObtainWritePermission(origin))
      .WillOnce(testing::Return(true));

  EXPECT_CALL(permission_context,
              CanShowFilePicker(shell()->web_contents()->GetPrimaryMainFrame()))
      .WillOnce(testing::Return(base::ok()));

  EXPECT_CALL(permission_context,
              GetWellKnownDirectoryPath(
                  blink::mojom::WellKnownDirectory::kDirDocuments, origin))
      .WillOnce(testing::Return(base::FilePath()));
  EXPECT_CALL(permission_context, GetLastPickedDirectory(origin, std::string()))
      .WillOnce(testing::Return(PathInfo()));
  EXPECT_CALL(permission_context, GetPickerTitle(testing::_))
      .WillOnce(testing::Return(std::u16string()));

  EXPECT_CALL(permission_context,
              ConfirmSensitiveEntryAccess_(
                  origin, PathInfo(test_file),
                  FileSystemAccessPermissionContext::HandleType::kFile,
                  FileSystemAccessPermissionContext::AccessTrigger::kSave,
                  frame_id, testing::_))
      .WillOnce(RunOnceCallback<5>(SensitiveEntryResult::kAbort));

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  auto result = EvalJs(shell(), "self.showSaveFilePicker()");
  EXPECT_TRUE(result.ExtractError().find("aborted") != std::string::npos)
      << result;

  {
    // File should not have been created.
    base::ScopedAllowBlockingForTesting allow_blocking;
    EXPECT_FALSE(base::PathExists(test_file));
  }
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, AcceptsOptions) {
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<CancellingSelectFileDialogFactory>(&dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  auto result =
      EvalJs(shell(),
             "self.showOpenFilePicker({types: ["
             "  {description: 'foo', accept: {'text/custom': ['.txt', '.Js']}},"
             "  {accept: {'image/jpeg': []}},"
             "  {accept: {'image/svg+xml': '.svg'}},"
             "]})");
  EXPECT_TRUE(result.ExtractError().find("aborted") != std::string::npos)
      << result;

  ASSERT_TRUE(dialog_params_.file_types);
  EXPECT_TRUE(dialog_params_.file_types->include_all_files);
  ASSERT_EQ(3u, dialog_params_.file_types->extensions.size());
  ASSERT_EQ(2u, dialog_params_.file_types->extensions[0].size());
  EXPECT_EQ(FILE_PATH_LITERAL("txt"),
            dialog_params_.file_types->extensions[0][0]);
  EXPECT_EQ(FILE_PATH_LITERAL("Js"),
            dialog_params_.file_types->extensions[0][1]);
  EXPECT_TRUE(std::ranges::contains(dialog_params_.file_types->extensions[1],
                                    FILE_PATH_LITERAL("jpg")));
  EXPECT_TRUE(std::ranges::contains(dialog_params_.file_types->extensions[1],
                                    FILE_PATH_LITERAL("jpeg")));
  EXPECT_TRUE(std::ranges::contains(dialog_params_.file_types->extensions[2],
                                    FILE_PATH_LITERAL("svg")));

  ASSERT_EQ(3u,
            dialog_params_.file_types->extension_description_overrides.size());
  EXPECT_EQ(u"foo",
            dialog_params_.file_types->extension_description_overrides[0]);
  EXPECT_EQ(u"", dialog_params_.file_types->extension_description_overrides[1]);
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, UndefinedAccepts) {
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<CancellingSelectFileDialogFactory>(&dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  auto result =
      EvalJs(shell(), "self.showOpenFilePicker({types: [undefined]})");
  EXPECT_TRUE(result.ExtractError().find("aborted") != std::string::npos)
      << result;

  ASSERT_TRUE(dialog_params_.file_types);
  EXPECT_TRUE(dialog_params_.file_types->include_all_files);
  ASSERT_EQ(0u, dialog_params_.file_types->extensions.size());
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       OpenDirectory_LastPickedDirExists) {
  PathInfo test_dir_info(CreateTestDir());

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_dir_info.path}, &dialog_params_));

  testing::StrictMock<MockFileSystemAccessPermissionContext> permission_context;
  static_cast<FileSystemAccessManagerImpl*>(
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetStoragePartition(shell()->web_contents()->GetSiteInstance())
          ->GetFileSystemAccessEntryFactory())
      ->SetPermissionContextForTesting(&permission_context);

  auto read_grant = base::MakeRefCounted<
      testing::StrictMock<MockFileSystemAccessPermissionGrant>>();
  auto write_grant = base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
      PermissionStatus::GRANTED, PathInfo());

  auto origin =
      url::Origin::Create(embedded_test_server()->GetURL("/title1.html"));
  auto frame_id = GlobalRenderFrameHostId(
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID(),
      shell()->web_contents()->GetPrimaryMainFrame()->GetRoutingID());

  EXPECT_CALL(permission_context,
              CanShowFilePicker(shell()->web_contents()->GetPrimaryMainFrame()))
      .WillOnce(testing::Return(base::ok()));

  EXPECT_CALL(permission_context, CanObtainReadPermission(origin))
      .WillOnce(testing::Return(true));

  // The last picked directory exists.
  PathInfo good_dir_info(temp_dir_.GetPath());

  EXPECT_CALL(permission_context, GetLastPickedDirectory(origin, std::string()))
      .WillOnce(testing::Return(good_dir_info));
  EXPECT_CALL(permission_context, GetPickerTitle(testing::_))
      .WillOnce(testing::Return(std::u16string()));
  EXPECT_CALL(permission_context,
              SetLastPickedDirectory(origin, std::string(), test_dir_info));

  EXPECT_CALL(permission_context,
              ConfirmSensitiveEntryAccess_(
                  origin, test_dir_info,
                  FileSystemAccessPermissionContext::HandleType::kDirectory,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen,
                  frame_id, testing::_))
      .WillOnce(RunOnceCallback<5>(SensitiveEntryResult::kAllowed));

  EXPECT_CALL(permission_context,
              GetReadPermissionGrant(
                  origin, test_dir_info,
                  FileSystemAccessPermissionContext::HandleType::kDirectory,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(read_grant));
  EXPECT_CALL(permission_context,
              GetWritePermissionGrant(
                  origin, test_dir_info,
                  FileSystemAccessPermissionContext::HandleType::kDirectory,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(write_grant));
  EXPECT_CALL(permission_context, CheckPathsAgainstEnterprisePolicy(
                                      testing::_, testing::_, testing::_))
      .WillOnce([](std::vector<PathInfo> entries,
                   content::GlobalRenderFrameHostId frame_id,
                   FileSystemAccessPermissionContext::
                       EntriesAllowedByEnterprisePolicyCallback callback) {
        std::move(callback).Run(std::move(entries));
      });

  EXPECT_CALL(
      *read_grant,
      RequestPermission_(
          frame_id,
          FileSystemAccessPermissionGrant::UserActivationState::kNotRequired,
          testing::_))
      .WillOnce(RunOnceCallback<2>(FileSystemAccessPermissionGrant::
                                       PermissionRequestOutcome::kUserGranted));
  EXPECT_CALL(*read_grant, GetStatus())
      .WillRepeatedly(testing::Return(PermissionStatus::GRANTED));

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ(test_dir_info.path.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let e = await self.showDirectoryPicker();"
                   "  self.selected_entry = e;"
                   "  return e.name; })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_FOLDER, dialog_params_.type);
  EXPECT_EQ(good_dir_info.path.AsEndingWithSeparator(),
            dialog_params_.default_path);
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       OpenDirectory_LastPickedDirNotExists) {
  PathInfo test_dir_info(CreateTestDir());

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_dir_info.path}, &dialog_params_));

  testing::StrictMock<MockFileSystemAccessPermissionContext> permission_context;
  static_cast<FileSystemAccessManagerImpl*>(
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetStoragePartition(shell()->web_contents()->GetSiteInstance())
          ->GetFileSystemAccessEntryFactory())
      ->SetPermissionContextForTesting(&permission_context);

  auto read_grant = base::MakeRefCounted<
      testing::StrictMock<MockFileSystemAccessPermissionGrant>>();
  auto write_grant = base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
      PermissionStatus::GRANTED, PathInfo());

  auto origin =
      url::Origin::Create(embedded_test_server()->GetURL("/title1.html"));
  auto frame_id = GlobalRenderFrameHostId(
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID(),
      shell()->web_contents()->GetPrimaryMainFrame()->GetRoutingID());

  EXPECT_CALL(permission_context,
              CanShowFilePicker(shell()->web_contents()->GetPrimaryMainFrame()))
      .WillOnce(testing::Return(base::ok()));

  EXPECT_CALL(permission_context, CanObtainReadPermission(origin))
      .WillOnce(testing::Return(true));

  // The last picked directory no longer exists, so resort to showing the
  // default directory, then set the test_file's dir as last picked.
  PathInfo bad_dir_info(temp_dir_.GetPath().AppendASCII("nonexistent"));
  base::FilePath default_dir;
  default_dir = temp_dir_.GetPath().AppendASCII("default");

  EXPECT_CALL(permission_context,
              GetWellKnownDirectoryPath(
                  blink::mojom::WellKnownDirectory::kDirDocuments, origin))
      .WillOnce(testing::Return(default_dir));
  EXPECT_CALL(permission_context, GetLastPickedDirectory(origin, std::string()))
      .WillOnce(testing::Return(bad_dir_info));
  EXPECT_CALL(permission_context, GetPickerTitle(testing::_))
      .WillOnce(testing::Return(std::u16string()));
  EXPECT_CALL(permission_context,
              SetLastPickedDirectory(origin, std::string(), test_dir_info));

  EXPECT_CALL(permission_context,
              ConfirmSensitiveEntryAccess_(
                  origin, test_dir_info,
                  FileSystemAccessPermissionContext::HandleType::kDirectory,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen,
                  frame_id, testing::_))
      .WillOnce(RunOnceCallback<5>(SensitiveEntryResult::kAllowed));

  EXPECT_CALL(permission_context,
              GetReadPermissionGrant(
                  origin, test_dir_info,
                  FileSystemAccessPermissionContext::HandleType::kDirectory,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(read_grant));
  EXPECT_CALL(permission_context,
              GetWritePermissionGrant(
                  origin, test_dir_info,
                  FileSystemAccessPermissionContext::HandleType::kDirectory,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(write_grant));
  EXPECT_CALL(permission_context, CheckPathsAgainstEnterprisePolicy(
                                      testing::_, testing::_, testing::_))
      .WillOnce([](std::vector<PathInfo> entries,
                   content::GlobalRenderFrameHostId frame_id,
                   FileSystemAccessPermissionContext::
                       EntriesAllowedByEnterprisePolicyCallback callback) {
        std::move(callback).Run(std::move(entries));
      });

  EXPECT_CALL(
      *read_grant,
      RequestPermission_(
          frame_id,
          FileSystemAccessPermissionGrant::UserActivationState::kNotRequired,
          testing::_))
      .WillOnce(RunOnceCallback<2>(FileSystemAccessPermissionGrant::
                                       PermissionRequestOutcome::kUserGranted));
  EXPECT_CALL(*read_grant, GetStatus())
      .WillRepeatedly(testing::Return(PermissionStatus::GRANTED));

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ(test_dir_info.path.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let e = await self.showDirectoryPicker();"
                   "  self.selected_entry = e;"
                   "  return e.name; })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_FOLDER, dialog_params_.type);
  EXPECT_EQ(default_dir.AsEndingWithSeparator(), dialog_params_.default_path);
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       OpenDirectory_LastPickedDirExistsExternal) {
  PathInfo test_dir_info(CreateTestDir());

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_dir_info.path}, &dialog_params_));

  testing::StrictMock<MockFileSystemAccessPermissionContext> permission_context;
  static_cast<FileSystemAccessManagerImpl*>(
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetStoragePartition(shell()->web_contents()->GetSiteInstance())
          ->GetFileSystemAccessEntryFactory())
      ->SetPermissionContextForTesting(&permission_context);

  auto read_grant = base::MakeRefCounted<
      testing::StrictMock<MockFileSystemAccessPermissionGrant>>();
  auto write_grant = base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
      PermissionStatus::GRANTED, PathInfo());

  auto origin =
      url::Origin::Create(embedded_test_server()->GetURL("/title1.html"));
  auto frame_id = GlobalRenderFrameHostId(
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID(),
      shell()->web_contents()->GetPrimaryMainFrame()->GetRoutingID());

  EXPECT_CALL(permission_context,
              CanShowFilePicker(shell()->web_contents()->GetPrimaryMainFrame()))
      .WillOnce(testing::Return(base::ok()));

  EXPECT_CALL(permission_context, CanObtainReadPermission(origin))
      .WillOnce(testing::Return(true));

  // The last picked directory exists.
  PathInfo good_dir_info;
  good_dir_info.path = base::FilePath::FromASCII(kTestMountPoint);
  good_dir_info.type = PathType::kExternal;

  EXPECT_CALL(permission_context, GetLastPickedDirectory(origin, std::string()))
      .WillOnce(testing::Return(good_dir_info));
  EXPECT_CALL(permission_context, GetPickerTitle(testing::_))
      .WillOnce(testing::Return(std::u16string()));
  EXPECT_CALL(permission_context,
              SetLastPickedDirectory(origin, std::string(), test_dir_info));

  EXPECT_CALL(permission_context,
              ConfirmSensitiveEntryAccess_(
                  origin, test_dir_info,
                  FileSystemAccessPermissionContext::HandleType::kDirectory,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen,
                  frame_id, testing::_))
      .WillOnce(RunOnceCallback<5>(SensitiveEntryResult::kAllowed));

  EXPECT_CALL(permission_context,
              GetReadPermissionGrant(
                  origin, test_dir_info,
                  FileSystemAccessPermissionContext::HandleType::kDirectory,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(read_grant));
  EXPECT_CALL(permission_context,
              GetWritePermissionGrant(
                  origin, test_dir_info,
                  FileSystemAccessPermissionContext::HandleType::kDirectory,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(write_grant));
  EXPECT_CALL(permission_context, CheckPathsAgainstEnterprisePolicy(
                                      testing::_, testing::_, testing::_))
      .WillOnce([](std::vector<PathInfo> entries,
                   content::GlobalRenderFrameHostId frame_id,
                   FileSystemAccessPermissionContext::
                       EntriesAllowedByEnterprisePolicyCallback callback) {
        std::move(callback).Run(std::move(entries));
      });

  EXPECT_CALL(
      *read_grant,
      RequestPermission_(
          frame_id,
          FileSystemAccessPermissionGrant::UserActivationState::kNotRequired,
          testing::_))
      .WillOnce(RunOnceCallback<2>(FileSystemAccessPermissionGrant::
                                       PermissionRequestOutcome::kUserGranted));
  EXPECT_CALL(*read_grant, GetStatus())
      .WillRepeatedly(testing::Return(PermissionStatus::GRANTED));

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ(test_dir_info.path.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let e = await self.showDirectoryPicker();"
                   "  self.selected_entry = e;"
                   "  return e.name; })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_FOLDER, dialog_params_.type);
  // temp_dir_.GetPath() maps to kTestMountPoint.
  EXPECT_EQ(temp_dir_.GetPath().AsEndingWithSeparator(),
            dialog_params_.default_path);
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       OpenDirectory_LastPickedDirNotExistsExternal) {
  PathInfo test_dir_info(CreateTestDir());

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_dir_info.path}, &dialog_params_));

  testing::StrictMock<MockFileSystemAccessPermissionContext> permission_context;
  static_cast<FileSystemAccessManagerImpl*>(
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetStoragePartition(shell()->web_contents()->GetSiteInstance())
          ->GetFileSystemAccessEntryFactory())
      ->SetPermissionContextForTesting(&permission_context);

  auto read_grant = base::MakeRefCounted<
      testing::StrictMock<MockFileSystemAccessPermissionGrant>>();
  auto write_grant = base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
      PermissionStatus::GRANTED, PathInfo());

  auto origin =
      url::Origin::Create(embedded_test_server()->GetURL("/title1.html"));
  auto frame_id = GlobalRenderFrameHostId(
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID(),
      shell()->web_contents()->GetPrimaryMainFrame()->GetRoutingID());

  EXPECT_CALL(permission_context,
              CanShowFilePicker(shell()->web_contents()->GetPrimaryMainFrame()))
      .WillOnce(testing::Return(base::ok()));

  EXPECT_CALL(permission_context, CanObtainReadPermission(origin))
      .WillOnce(testing::Return(true));

  // The last picked directory no longer exists, so resort to showing the
  // default directory, then set the test_file's dir as last picked.
  PathInfo bad_dir_info;
  bad_dir_info.path =
      base::FilePath::FromASCII(kTestMountPoint).AppendASCII("nonexistent");
  base::FilePath default_dir;
  default_dir = temp_dir_.GetPath().AppendASCII("default");

  EXPECT_CALL(permission_context,
              GetWellKnownDirectoryPath(
                  blink::mojom::WellKnownDirectory::kDirDocuments, origin))
      .WillOnce(testing::Return(default_dir));
  EXPECT_CALL(permission_context, GetLastPickedDirectory(origin, std::string()))
      .WillOnce(testing::Return(bad_dir_info));
  EXPECT_CALL(permission_context, GetPickerTitle(testing::_))
      .WillOnce(testing::Return(std::u16string()));
  EXPECT_CALL(permission_context,
              SetLastPickedDirectory(origin, std::string(), test_dir_info));

  EXPECT_CALL(permission_context,
              ConfirmSensitiveEntryAccess_(
                  origin, test_dir_info,
                  FileSystemAccessPermissionContext::HandleType::kDirectory,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen,
                  frame_id, testing::_))
      .WillOnce(RunOnceCallback<5>(SensitiveEntryResult::kAllowed));

  EXPECT_CALL(permission_context,
              GetReadPermissionGrant(
                  origin, test_dir_info,
                  FileSystemAccessPermissionContext::HandleType::kDirectory,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(read_grant));
  EXPECT_CALL(permission_context,
              GetWritePermissionGrant(
                  origin, test_dir_info,
                  FileSystemAccessPermissionContext::HandleType::kDirectory,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(write_grant));
  EXPECT_CALL(permission_context, CheckPathsAgainstEnterprisePolicy(
                                      testing::_, testing::_, testing::_))
      .WillOnce([](std::vector<PathInfo> entries,
                   content::GlobalRenderFrameHostId frame_id,
                   FileSystemAccessPermissionContext::
                       EntriesAllowedByEnterprisePolicyCallback callback) {
        std::move(callback).Run(std::move(entries));
      });

  EXPECT_CALL(
      *read_grant,
      RequestPermission_(
          frame_id,
          FileSystemAccessPermissionGrant::UserActivationState::kNotRequired,
          testing::_))
      .WillOnce(RunOnceCallback<2>(FileSystemAccessPermissionGrant::
                                       PermissionRequestOutcome::kUserGranted));
  EXPECT_CALL(*read_grant, GetStatus())
      .WillRepeatedly(testing::Return(PermissionStatus::GRANTED));

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ(test_dir_info.path.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let e = await self.showDirectoryPicker();"
                   "  self.selected_entry = e;"
                   "  return e.name; })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_FOLDER, dialog_params_.type);
  EXPECT_EQ(default_dir.AsEndingWithSeparator(), dialog_params_.default_path);
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       StartIn_WellKnownDirectory) {
  PathInfo test_dir_info(CreateTestDir());

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_dir_info.path}, &dialog_params_));

  testing::StrictMock<MockFileSystemAccessPermissionContext> permission_context;
  static_cast<FileSystemAccessManagerImpl*>(
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetStoragePartition(shell()->web_contents()->GetSiteInstance())
          ->GetFileSystemAccessEntryFactory())
      ->SetPermissionContextForTesting(&permission_context);

  auto read_grant = base::MakeRefCounted<
      testing::StrictMock<MockFileSystemAccessPermissionGrant>>();
  auto write_grant = base::MakeRefCounted<FixedFileSystemAccessPermissionGrant>(
      PermissionStatus::GRANTED, PathInfo());

  auto origin =
      url::Origin::Create(embedded_test_server()->GetURL("/title1.html"));
  auto frame_id = GlobalRenderFrameHostId(
      shell()->web_contents()->GetPrimaryMainFrame()->GetProcess()->GetID(),
      shell()->web_contents()->GetPrimaryMainFrame()->GetRoutingID());
  EXPECT_CALL(permission_context, CanObtainReadPermission(origin))
      .WillOnce(testing::Return(true));

  // Ensure Desktop directory exists.
  base::FilePath desktop_dir;
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    EXPECT_TRUE(base::CreateTemporaryDirInDir(
        temp_dir_.GetPath(), FILE_PATH_LITERAL("Desktop"), &desktop_dir));
  }

  // Well-known starting directory specified, so do not call
  // GetLastPickedDirectory.
  EXPECT_CALL(permission_context,
              GetWellKnownDirectoryPath(
                  blink::mojom::WellKnownDirectory::kDirDesktop, origin))
      .WillOnce(testing::Return(desktop_dir));
  EXPECT_CALL(permission_context, GetPickerTitle(testing::_))
      .WillOnce(testing::Return(std::u16string()));
  EXPECT_CALL(permission_context,
              SetLastPickedDirectory(origin, std::string(), test_dir_info));

  EXPECT_CALL(permission_context,
              ConfirmSensitiveEntryAccess_(
                  origin, test_dir_info,
                  FileSystemAccessPermissionContext::HandleType::kDirectory,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen,
                  frame_id, testing::_))
      .WillOnce(RunOnceCallback<5>(SensitiveEntryResult::kAllowed));

  EXPECT_CALL(permission_context,
              CanShowFilePicker(shell()->web_contents()->GetPrimaryMainFrame()))
      .WillOnce(testing::Return(base::ok()));

  EXPECT_CALL(permission_context,
              GetReadPermissionGrant(
                  origin, test_dir_info,
                  FileSystemAccessPermissionContext::HandleType::kDirectory,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(read_grant));
  EXPECT_CALL(permission_context,
              GetWritePermissionGrant(
                  origin, test_dir_info,
                  FileSystemAccessPermissionContext::HandleType::kDirectory,
                  FileSystemAccessPermissionContext::AccessTrigger::kOpen))
      .WillOnce(testing::Return(write_grant));
  EXPECT_CALL(permission_context, CheckPathsAgainstEnterprisePolicy(
                                      testing::_, testing::_, testing::_))
      .WillOnce([](std::vector<PathInfo> entries,
                   content::GlobalRenderFrameHostId frame_id,
                   FileSystemAccessPermissionContext::
                       EntriesAllowedByEnterprisePolicyCallback callback) {
        std::move(callback).Run(std::move(entries));
      });

  EXPECT_CALL(
      *read_grant,
      RequestPermission_(
          frame_id,
          FileSystemAccessPermissionGrant::UserActivationState::kNotRequired,
          testing::_))
      .WillOnce(RunOnceCallback<2>(FileSystemAccessPermissionGrant::
                                       PermissionRequestOutcome::kUserGranted));
  EXPECT_CALL(*read_grant, GetStatus())
      .WillRepeatedly(testing::Return(PermissionStatus::GRANTED));

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ(
      test_dir_info.path.BaseName().AsUTF8Unsafe(),
      EvalJs(shell(),
             "(async () => {"
             "  let e = await self.showDirectoryPicker({ startIn: 'desktop' });"
             "  self.selected_entry = e;"
             "  return e.name; })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_FOLDER, dialog_params_.type);
  EXPECT_EQ(desktop_dir.AsEndingWithSeparator(), dialog_params_.default_path);
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, StartIn_FileHandle) {
  // Ensure test file exists in a directory which could not be a default.
  base::FilePath test_file_dir;
  base::FilePath test_file;
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    EXPECT_TRUE(base::CreateTemporaryDirInDir(
        temp_dir_.GetPath(), FILE_PATH_LITERAL("handles"), &test_file_dir));
    EXPECT_TRUE(base::CreateTemporaryFileInDir(test_file_dir, &test_file));
  }

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_file}, &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  // Acquire a FileSystemHandle to the test_file.
  EXPECT_EQ(test_file.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let [e] = await self.showOpenFilePicker();"
                   "  self.selected_entry = e;"
                   "  return e.name; })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_OPEN_FILE, dialog_params_.type);
  EXPECT_EQ(shell()->web_contents()->GetTopLevelNativeWindow(),
            dialog_params_.owning_window);

  EXPECT_EQ(test_file.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let [e] = await self.showOpenFilePicker({ startIn: "
                   "              self.selected_entry });"
                   "  self.selected_entry = e;"
                   "  return e.name; })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_OPEN_FILE, dialog_params_.type);
  // Windows file system is case-insensitive.
  EXPECT_TRUE(base::FilePath::CompareEqualIgnoreCase(
      test_file_dir.AsEndingWithSeparator().value(),
      dialog_params_.default_path.value()));
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, StartIn_DirectoryHandle) {
  // Ensure test directory exists and could not be a default.
  base::FilePath test_dir;
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    EXPECT_TRUE(base::CreateTemporaryDirInDir(
        temp_dir_.GetPath(), FILE_PATH_LITERAL("handles"), &test_dir));
  }

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_dir}, &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  // Acquire a FileSystemHandle to the test_dir.
  EXPECT_EQ(test_dir.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let e = await self.showDirectoryPicker();"
                   "  self.selected_entry = e;"
                   "  return e.name; })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_FOLDER, dialog_params_.type);
  EXPECT_EQ(shell()->web_contents()->GetTopLevelNativeWindow(),
            dialog_params_.owning_window);

  EXPECT_EQ(test_dir.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let e = await self.showDirectoryPicker({ startIn: "
                   "              self.selected_entry });"
                   "  self.selected_entry = e;"
                   "  return e.name; })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_FOLDER, dialog_params_.type);
  EXPECT_EQ(test_dir.AsEndingWithSeparator(), dialog_params_.default_path);
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       StartIn_FileHandle_External) {
  const base::FilePath test_file = CreateTestFile("");
  const base::FilePath virtual_path =
      base::FilePath::FromASCII(kTestMountPoint).Append(test_file.BaseName());

  ui::SelectedFileInfo selected_file = {base::FilePath(), base::FilePath()};
  selected_file.virtual_path = virtual_path;

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<ui::SelectedFileInfo>{selected_file}, &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  // Acquire a FileSystemHandle to the test_file.
  EXPECT_EQ(virtual_path.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let [e] = await self.showOpenFilePicker();"
                   "  self.selected_entry = e;"
                   "  return e.name; })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_OPEN_FILE, dialog_params_.type);
  EXPECT_EQ(shell()->web_contents()->GetTopLevelNativeWindow(),
            dialog_params_.owning_window);

  EXPECT_EQ(virtual_path.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let [e] = await self.showOpenFilePicker({ startIn: "
                   "              self.selected_entry });"
                   "  self.selected_entry = e;"
                   "  return e.name; })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_OPEN_FILE, dialog_params_.type);
  // temp_dir_.GetPath() maps to kTestMountPoint.
  EXPECT_EQ(temp_dir_.GetPath().AsEndingWithSeparator(),
            dialog_params_.default_path);
}

// Correctly saving a symlink as the starting directory should work on all OSes,
// but `base::CreateSymbolicLink` is only available on Posix.
#if BUILDFLAG(IS_POSIX)
IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, StartIn_Symlink) {
  // Ensure test directory exists and could not be a default.
  base::FilePath test_dir;
  base::FilePath symlink = temp_dir_.GetPath().AppendASCII("symbolic");
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    EXPECT_TRUE(base::CreateTemporaryDirInDir(
        temp_dir_.GetPath(), FILE_PATH_LITERAL("handles"), &test_dir));
    base::CreateSymbolicLink(test_dir, symlink);
  }

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{symlink}, &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  // Acquire a FileSystemHandle to the symlink.
  EXPECT_EQ(symlink.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let e = await self.showDirectoryPicker();"
                   "  self.selected_entry = e;"
                   "  return e.name; })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_FOLDER, dialog_params_.type);
  EXPECT_EQ(shell()->web_contents()->GetTopLevelNativeWindow(),
            dialog_params_.owning_window);

  EXPECT_EQ(symlink.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let e = await self.showDirectoryPicker({ startIn: "
                   "              self.selected_entry });"
                   "  self.selected_entry = e;"
                   "  return e.name; })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_FOLDER, dialog_params_.type);
  EXPECT_EQ(symlink.AsEndingWithSeparator(), dialog_params_.default_path);
}
#endif  // BUILDFLAG(IS_POSIX)

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, SuggestedName) {
  const base::FilePath test_file = CreateTestFile("");

  struct info {
    std::string suggested_name;
    base::Value accepted_extensions;
    bool exclude_accept_all_option = true;
    std::string expected_result;
    bool expected_exclude_accept_all_option = false;
  };

  std::vector<info> name_infos;
  // Empty suggested name should be ok.
  name_infos.push_back({"", ListValueOf(".txt"), true, "", true});
  name_infos.push_back({"", ListValueOf(".txt"), false, "", false});
  name_infos.push_back({"", ListValueOf(), true, "", false});

  // Suggested extension listed as accepted extension.
  name_infos.push_back(
      {"ext_match.txt", ListValueOf(".txt"), true, "ext_match.txt", true});
  name_infos.push_back(
      {"ext_match.txt", ListValueOf(".txt"), false, "ext_match.txt", false});
  name_infos.push_back(
      {"ext_match.txt", ListValueOf(), true, "ext_match.txt", false});

  // No suggested extension. Don't try to infer one, and behave as if
  // `excludeAcceptAllOption` is false.
  name_infos.push_back(
      {"no_extension", ListValueOf(".txt"), true, "no_extension", false});
  name_infos.push_back(
      {"no_extension", ListValueOf(".txt"), false, "no_extension", false});
  name_infos.push_back(
      {"no_extension", ListValueOf(), true, "no_extension", false});

  // Suggested extension not listed as an accepted extension. Allow extension,
  // but behave as if `excludeAcceptAllOption` is false.
  name_infos.push_back({"not_matching.jpg", ListValueOf(".txt"), true,
                        "not_matching.jpg", false});
  name_infos.push_back({"not_matching.jpg", ListValueOf(".txt"), false,
                        "not_matching.jpg", false});

  // ".lnk", ".local", ".scf", and ".url" extensions should be sanitized.
  name_infos.push_back({"dangerous_extension.lnk", ListValueOf(".lnk"), true,
                        "dangerous_extension.download", false});
  name_infos.push_back({"dangerous_extension.lnk", ListValueOf(".LNK"), true,
                        "dangerous_extension.download", false});
  name_infos.push_back({"dangerous_extension.LNK", ListValueOf(".lnk"), true,
                        "dangerous_extension.download", false});
  name_infos.push_back({"dangerous_extension.LNK", ListValueOf(".LNK"), true,
                        "dangerous_extension.download", false});
  name_infos.push_back({"dangerous_extension.local", ListValueOf(".local"),
                        true, "dangerous_extension.download", false});
  name_infos.push_back({"dangerous_extension.scf", ListValueOf(".scf"), true,
                        "dangerous_extension.download", false});
  name_infos.push_back({"dangerous_extension.url", ListValueOf(".url"), true,
                        "dangerous_extension.download", false});
  // Compound extensions ending in a dangerous extension should be sanitized.
  name_infos.push_back({"dangerous_extension.png.local", ListValueOf(".local"),
                        true, "dangerous_extension.png.download", false});
  name_infos.push_back({"dangerous_extension.png.lnk", ListValueOf(".lnk"),
                        true, "dangerous_extension.png.download", false});
  name_infos.push_back({"dangerous_extension.png.scf", ListValueOf(".scf"),
                        true, "dangerous_extension.png.download", false});
  name_infos.push_back({"dangerous_extension.png.url", ListValueOf(".url"),
                        true, "dangerous_extension.png.download", false});
  // Compound extensions not ending in a dangerous extension should not be
  // sanitized.
  name_infos.push_back({"dangerous_extension.local.png", ListValueOf(".png"),
                        true, "dangerous_extension.local.png", true});
  name_infos.push_back({"dangerous_extension.lnk.png", ListValueOf(".png"),
                        true, "dangerous_extension.lnk.png", true});
  name_infos.push_back({"dangerous_extension.scf.png", ListValueOf(".png"),
                        true, "dangerous_extension.scf.png", true});
  name_infos.push_back({"dangerous_extension.url.png", ListValueOf(".png"),
                        true, "dangerous_extension.url.png", true});
  // Extensions longer than 16 characters should be stripped.
  name_infos.push_back({"long_extension.len10plus123456",
                        ListValueOf(".len10plus123456"), true,
                        "long_extension.len10plus123456", true});
  name_infos.push_back({"long_extension.len10plus1234567", ListValueOf(".nope"),
                        true, "long_extension", false});
  // Invalid characters should be sanitized.
  name_infos.push_back({R"(inv*l:d\\ch%rבאמת!a<ters🤓.txt)",
                        ListValueOf(".txt"), true,
                        R"(inv_l_d__ch_rבאמת!a_ters🤓.txt)", true});

  for (const auto& name_info : name_infos) {
    SCOPED_TRACE(name_info.suggested_name);
    ui::ScopedSetSelectFileDialogFactory dialog_factory(
        std::make_unique<FakeSelectFileDialogFactory>(
            std::vector<base::FilePath>{test_file}, &dialog_params_));
    ASSERT_TRUE(
        NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
    EXPECT_EQ(
        test_file.BaseName().AsUTF8Unsafe(),
        EvalJs(shell(), JsReplace("(async () => {"
                                  "  let e = await self.showSaveFilePicker({"
                                  "    suggestedName: $1,"
                                  "    types: [{accept: {'text/custom': $2}}],"
                                  "    excludeAcceptAllOption: $3"
                                  "});"
                                  "  return e.name; })()",
                                  name_info.suggested_name,
                                  name_info.accepted_extensions,
                                  name_info.exclude_accept_all_option)));
    EXPECT_EQ(ui::SelectFileDialog::SELECT_SAVEAS_FILE, dialog_params_.type);
    EXPECT_EQ(base::FilePath::FromUTF8Unsafe(name_info.expected_result),
              dialog_params_.default_path.BaseName());
    EXPECT_NE(name_info.expected_exclude_accept_all_option,
              dialog_params_.file_types->include_all_files);
  }
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       SuggestedName_CorrectIndex) {
  const base::FilePath test_file = CreateTestFile("");

  struct info {
    std::string suggested_name;
    std::string expected_result;
    bool expected_exclude_accept_all_option = false;
    int expected_index;
  };

  std::vector<info> name_infos;
  // There are valid accepted extensions, so default to index 1.
  name_infos.push_back({"ext_no_match.foo", "ext_no_match.foo", false, 1});
  name_infos.push_back({"ext_match.jpg", "ext_match.jpg", true, 1});
  name_infos.push_back({"ext_match.txt", "ext_match.txt", true, 2});
  name_infos.push_back({"ext_mime_match.text", "ext_mime_match.text", true, 2});

  for (const auto& name_info : name_infos) {
    SCOPED_TRACE(name_info.suggested_name);
    ui::ScopedSetSelectFileDialogFactory dialog_factory(
        std::make_unique<FakeSelectFileDialogFactory>(
            std::vector<base::FilePath>{test_file}, &dialog_params_));
    ASSERT_TRUE(
        NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
    EXPECT_EQ(
        test_file.BaseName().AsUTF8Unsafe(),
        EvalJs(shell(), JsReplace("(async () => {"
                                  "  let e = await self.showSaveFilePicker({"
                                  "    suggestedName: $1,"
                                  "    types: ["
                                  "     {accept: {'image/custom': ['.jpg']}},"
                                  "     {accept: {'text/plain': ['.txt']}},"
                                  "    ],"
                                  "    excludeAcceptAllOption: true"
                                  "});"
                                  "  return e.name; })()",
                                  name_info.suggested_name)));
    EXPECT_EQ(ui::SelectFileDialog::SELECT_SAVEAS_FILE, dialog_params_.type);
    EXPECT_EQ(base::FilePath::FromUTF8Unsafe(name_info.expected_result),
              dialog_params_.default_path.BaseName());
    EXPECT_NE(name_info.expected_exclude_accept_all_option,
              dialog_params_.file_types->include_all_files);
    EXPECT_EQ(name_info.expected_index, dialog_params_.file_type_index);
  }
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, StartIn_ID) {
  base::FilePath test_dir;
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    // Ensure directory we're selecting exists.
    EXPECT_TRUE(base::CreateTemporaryDirInDir(
        temp_dir_.GetPath(), FILE_PATH_LITERAL("test123"), &test_dir));
  }

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_dir}, &dialog_params_));

  FakeFileSystemAccessPermissionContext permission_context;
  static_cast<FileSystemAccessManagerImpl*>(
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetStoragePartition(shell()->web_contents()->GetSiteInstance())
          ->GetFileSystemAccessEntryFactory())
      ->SetPermissionContextForTesting(&permission_context);

  // Specify an `id` for the directory that is picked.
  std::string id = "testing";

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  // #1: `id` is unset. Fall back to the default starting directory.
  EXPECT_EQ(
      test_dir.BaseName().AsUTF8Unsafe(),
      EvalJs(shell(),
             JsReplace("(async () => {"
                       "  let e = await self.showDirectoryPicker({ id: $1 });"
                       "  self.selected_entry = e;"
                       "  return e.name; })()",
                       id)));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_FOLDER, dialog_params_.type);
  EXPECT_EQ(base::FilePath(), dialog_params_.default_path);

  // #2: `id` is set. Use the LastPickedDirectory given this `id`.
  EXPECT_EQ(
      test_dir.BaseName().AsUTF8Unsafe(),
      EvalJs(shell(),
             JsReplace("(async () => {"
                       "  let e = await self.showDirectoryPicker({ id: $1 });"
                       "  self.selected_entry = e;"
                       "  return e.name; })()",
                       id)));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_FOLDER, dialog_params_.type);
  EXPECT_EQ(test_dir.AsEndingWithSeparator(), dialog_params_.default_path);
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, StartIn_Priority) {
  // Priority:
  //   1) `startIn` via a file/directory handle
  //   2) non-empty `id, if stored
  //   3) `startIn` via a well-known directory
  //   4) default `id`, if stored
  //   5) default path
  //
  // Test A checks #5
  //      B checks #4
  //      C checks #3
  //      D checks #2
  //      E checks #1

  base::FilePath test_dir;
  base::FilePath desktop_dir;
  base::FilePath music_dir;
  base::FilePath dir_handle;
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    // Ensure directories we're selecting exist.
    EXPECT_TRUE(base::CreateTemporaryDirInDir(
        temp_dir_.GetPath(), FILE_PATH_LITERAL("test123"), &test_dir));
    EXPECT_TRUE(base::CreateTemporaryDirInDir(
        temp_dir_.GetPath(), FILE_PATH_LITERAL("Desktop"), &desktop_dir));
    EXPECT_TRUE(base::CreateTemporaryDirInDir(
        temp_dir_.GetPath(), FILE_PATH_LITERAL("Music"), &music_dir));
    EXPECT_TRUE(base::CreateTemporaryDirInDir(
        temp_dir_.GetPath(), FILE_PATH_LITERAL("handle"), &dir_handle));
  }

  FakeFileSystemAccessPermissionContext permission_context;
  static_cast<FileSystemAccessManagerImpl*>(
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetStoragePartition(shell()->web_contents()->GetSiteInstance())
          ->GetFileSystemAccessEntryFactory())
      ->SetPermissionContextForTesting(&permission_context);

  permission_context.SetWellKnownDirectoryPath(
      blink::mojom::WellKnownDirectory::kDirDesktop, desktop_dir);
  permission_context.SetWellKnownDirectoryPath(
      blink::mojom::WellKnownDirectory::kDirMusic, music_dir);

  // Specify an `id` for the directory that is picked.
  std::string id = "testing";

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));

  {
    // (A) Acquire a handle to the "handle" directory to be used later. Use the
    // default `id`.
    ui::ScopedSetSelectFileDialogFactory dialog_factory(
        std::make_unique<FakeSelectFileDialogFactory>(
            std::vector<base::FilePath>{dir_handle}, &dialog_params_));
    EXPECT_EQ(
        dir_handle.BaseName().AsUTF8Unsafe(),
        EvalJs(shell(), JsReplace("(async () => {"
                                  "  let e = await self.showDirectoryPicker();"
                                  "  self.handle = e;"
                                  "  return e.name; })()",
                                  id)));
    EXPECT_EQ(ui::SelectFileDialog::SELECT_FOLDER, dialog_params_.type);
    EXPECT_EQ(base::FilePath(), dialog_params_.default_path);

    // (B) Use the default `id`, which should have been set.
    EXPECT_EQ(
        dir_handle.BaseName().AsUTF8Unsafe(),
        EvalJs(shell(), JsReplace("(async () => {"
                                  "  let e = await self.showDirectoryPicker();"
                                  "  self.handle = e;"
                                  "  return e.name; })()",
                                  id)));
    EXPECT_EQ(ui::SelectFileDialog::SELECT_FOLDER, dialog_params_.type);
    EXPECT_EQ(dir_handle.AsEndingWithSeparator(), dialog_params_.default_path);
  }

  {
    // (C) Since this new `id` has not yet been set, fall back on using the
    // WellKnownDirectory specified via `startIn`.
    ui::ScopedSetSelectFileDialogFactory dialog_factory(
        std::make_unique<FakeSelectFileDialogFactory>(
            std::vector<base::FilePath>{desktop_dir}, &dialog_params_));
    EXPECT_EQ(
        desktop_dir.BaseName().AsUTF8Unsafe(),
        EvalJs(shell(), JsReplace("(async () => {"
                                  "  let e = await self.showDirectoryPicker({ "
                                  "id: $1, startIn: 'desktop' });"
                                  "  self.selected_entry = e;"
                                  "  return e.name; })()",
                                  id)));
    EXPECT_EQ(ui::SelectFileDialog::SELECT_FOLDER, dialog_params_.type);
    EXPECT_EQ(desktop_dir.AsEndingWithSeparator(), dialog_params_.default_path);

    // (D) The `id` is set. Use the LastPickedDirectory given this `id`.
    EXPECT_EQ(
        desktop_dir.BaseName().AsUTF8Unsafe(),
        EvalJs(shell(), JsReplace("(async () => {"
                                  "  let e = await self.showDirectoryPicker({ "
                                  "id: $1, startIn: 'music' });"
                                  "  self.selected_entry = e;"
                                  "  return e.name; })()",
                                  id)));
    EXPECT_EQ(ui::SelectFileDialog::SELECT_FOLDER, dialog_params_.type);
    EXPECT_EQ(desktop_dir.AsEndingWithSeparator(), dialog_params_.default_path);
  }

  {
    // (E) A directory handle is specified via `startIn`, so prioritize this
    // over the stored ID.
    ui::ScopedSetSelectFileDialogFactory dialog_factory(
        std::make_unique<FakeSelectFileDialogFactory>(
            std::vector<base::FilePath>{dir_handle}, &dialog_params_));
    EXPECT_EQ(
        dir_handle.BaseName().AsUTF8Unsafe(),
        EvalJs(shell(), JsReplace("(async () => {"
                                  "  let e = await self.showDirectoryPicker({ "
                                  "id: $1, startIn: self.handle });"
                                  "  self.selected_entry = e;"
                                  "  return e.name; })()",
                                  id)));
    EXPECT_EQ(ui::SelectFileDialog::SELECT_FOLDER, dialog_params_.type);
    EXPECT_EQ(dir_handle.AsEndingWithSeparator(), dialog_params_.default_path);
  }
}

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, PickerTitle) {
  base::FilePath test_dir = CreateTestDir();

  FakeFileSystemAccessPermissionContext permission_context;
  static_cast<FileSystemAccessManagerImpl*>(
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetStoragePartition(shell()->web_contents()->GetSiteInstance())
          ->GetFileSystemAccessEntryFactory())
      ->SetPermissionContextForTesting(&permission_context);

  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_dir}, &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ(test_dir.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let e = await self.showDirectoryPicker();"
                   "  self.selected_entry = e;"
                   "  return e.name; })()"));
  EXPECT_EQ(ui::SelectFileDialog::SELECT_FOLDER, dialog_params_.type);
  // Check that the title of the file picker was plumbed through correctly.
  EXPECT_EQ(FakeFileSystemAccessPermissionContext::kPickerTitle,
            dialog_params_.title);
}

// Hide the WebContents and ensure the dialog is not shown.
IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, DontShowWhileHidden) {
  FakeFileSystemAccessPermissionContext permission_context;
  static_cast<FileSystemAccessManagerImpl*>(
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetStoragePartition(shell()->web_contents()->GetSiteInstance())
          ->GetFileSystemAccessEntryFactory())
      ->SetPermissionContextForTesting(&permission_context);

  GURL url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(NavigateToURL(shell(), url));

  // Record the state of the dialog.
  SelectFileDialogRecorder recorder;
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<ObservableSelectFileDialogFactory>(
          recorder.GetWeakPtr()));

  // Hide the WebContents.
  WebContents* wc = shell()->web_contents();
  wc->UpdateWebContentsVisibility(content::Visibility::HIDDEN);

  // JS should see the dialog as aborted.
  EXPECT_EQ(
      "AbortError",
      content::EvalJs(wc, "window.showOpenFilePicker().catch(e => e.name)"));
  // The dialog should not have been created.
  EXPECT_EQ(recorder.state, SelectFileDialogRecorder::kNotCreated);
}

class InactiveWebContentsDelegate : public content::WebContentsDelegate {
  bool IsContentsActive(WebContents* wc) override { return false; }
};

IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, DontShowWhileInactive) {
  GURL url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(NavigateToURL(shell(), url));

  // Record the state of the dialog.
  SelectFileDialogRecorder recorder;
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<ObservableSelectFileDialogFactory>(
          recorder.GetWeakPtr()));

  // Provide a WebContentsDelegate that marks all web contents as inactive.
  WebContents* wc = shell()->web_contents();
  std::unique_ptr<InactiveWebContentsDelegate> mock =
      std::make_unique<InactiveWebContentsDelegate>();
  wc->SetDelegate(mock.get());

  // JS should see the dialog as aborted.
  EXPECT_EQ(
      "AbortError",
      content::EvalJs(wc, "window.showOpenFilePicker().catch(e => e.name)"));
  // The dialog should not have been created.
  EXPECT_EQ(recorder.state, SelectFileDialogRecorder::kNotCreated);
}

// TODO(crbug.com/457495639): We need a different way to detect when a
// WebContents is no longer displayed to the user for android since the
// intent to select a file always causes a HIDDEN event as the whole app
// receives onStop().
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_ShowThenHide DISABLED_ShowThenHide
#else
#define MAYBE_ShowThenHide ShowThenHide
#endif
// Show the dialog then hide the WebContents and ensure the dialog is dismissed.
IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest, MAYBE_ShowThenHide) {
  GURL url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(NavigateToURL(shell(), url));

  WebContents* wc = shell()->web_contents();

  // Record the state of the dialog.
  SelectFileDialogRecorder recorder;
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<ObservableSelectFileDialogFactory>(
          recorder.GetWeakPtr()));

  base::HistogramTester histograms;

  // Open the dialog and wait until it's created.
  ASSERT_EQ(
      42,
      content::EvalJs(
          wc, "window.p = self.showOpenFilePicker().catch(e => e.name); 42"));
  ASSERT_TRUE(base::test::RunUntil([&recorder]() {
    return recorder.state != SelectFileDialogRecorder::kNotCreated;
  }));

  // Hide the WebContents.
  wc->UpdateWebContentsVisibility(
      content::Visibility::HIDDEN);  // Hide the web contents.
  ASSERT_TRUE(base::test::RunUntil([&recorder]() {
    return recorder.state == SelectFileDialogRecorder::kDestroyed;
  }));

  // JS should see the dialog as aborted.
  EXPECT_EQ("AbortError", content::EvalJs(wc, "p"));
  histograms.ExpectUniqueSample("Content.FileChooser.CancelledByWindowResize",
                                false, 1);
}

#if BUILDFLAG(IS_ANDROID)
#define MAYBE_DontShowInSmallWindow DISABLED_DontShowInSmallWindow
#define MAYBE_ShowThenResizeSmall DISABLED_ShowThenResizeSmall
#else
#define MAYBE_DontShowInSmallWindow DontShowInSmallWindow
#define MAYBE_ShowThenResizeSmall ShowThenResizeSmall
#endif

class WindowBoundsWebContentsDelegate : public content::WebContentsDelegate {
 public:
  WindowBoundsWebContentsDelegate(WebContents* web_contents,
                                  const gfx::Rect& bounds)
      : web_contents_(web_contents),
        previous_delegate_(web_contents->GetDelegate()),
        bounds_(bounds) {
    web_contents_->SetDelegate(this);
  }

  ~WindowBoundsWebContentsDelegate() override {
    web_contents_->SetDelegate(previous_delegate_);
  }

  void set_bounds(const gfx::Rect& bounds) { bounds_ = bounds; }

  std::optional<gfx::Rect> GetWindowBoundsInScreen() override {
    return bounds_;
  }

 private:
  raw_ptr<WebContents> web_contents_;
  raw_ptr<WebContentsDelegate> previous_delegate_;
  gfx::Rect bounds_;
};

class FileSystemChooserMinWindowSizeBrowserTest
    : public FileSystemChooserBrowserTest {
 public:
  FileSystemChooserMinWindowSizeBrowserTest() {
    min_window_size_feature_.InitAndEnableFeature(
        features::kFileChooserMinWindowSize);
  }

 private:
  base::test::ScopedFeatureList min_window_size_feature_;
};

// Ensure dialog is not shown if window size is smaller than the minimum
// dimensions.
IN_PROC_BROWSER_TEST_F(FileSystemChooserMinWindowSizeBrowserTest,
                       MAYBE_DontShowInSmallWindow) {
  FakeFileSystemAccessPermissionContext permission_context;
  static_cast<FileSystemAccessManagerImpl*>(
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetStoragePartition(shell()->web_contents()->GetSiteInstance())
          ->GetFileSystemAccessEntryFactory())
      ->SetPermissionContextForTesting(&permission_context);

  GURL url = embedded_test_server()->GetURL("/title1.html");
  EXPECT_TRUE(NavigateToURL(shell(), url));

  // Record the state of the dialog.
  SelectFileDialogRecorder recorder;
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<ObservableSelectFileDialogFactory>(
          recorder.GetWeakPtr()));

  // Resize the window and WebContents to a small dimension.
  WebContents* wc = shell()->web_contents();
  WindowBoundsWebContentsDelegate delegate(wc, gfx::Rect(100, 100));
  shell()->ResizeWebContentForTests(gfx::Size(100, 100));

  base::HistogramTester histograms;

  // JS should see the dialog as aborted.
  EXPECT_EQ(
      "AbortError",
      content::EvalJs(wc, "window.showOpenFilePicker().catch(e => e.name)"));
  // The dialog should not have been created.
  EXPECT_EQ(recorder.state, SelectFileDialogRecorder::kNotCreated);
  histograms.ExpectUniqueSample("Content.FileChooser.SuppressedByWindowSize",
                                true, 1);
  histograms.ExpectTotalCount("Content.FileChooser.CancelledByWindowResize", 0);
  histograms.ExpectTotalCount("Content.FileChooser.SuppressedWindowWidth", 1);
  histograms.ExpectTotalCount("Content.FileChooser.SuppressedWindowHeight", 1);
}

// Show the dialog then resize the window below minimum dimensions and ensure
// the dialog is dismissed.
IN_PROC_BROWSER_TEST_F(FileSystemChooserMinWindowSizeBrowserTest,
                       MAYBE_ShowThenResizeSmall) {
  GURL url = embedded_test_server()->GetURL("/title1.html");
  EXPECT_TRUE(NavigateToURL(shell(), url));

  WebContents* wc = shell()->web_contents();
  WindowBoundsWebContentsDelegate delegate(wc, gfx::Rect(800, 600));

  // Record the state of the dialog.
  SelectFileDialogRecorder recorder;
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<ObservableSelectFileDialogFactory>(
          recorder.GetWeakPtr()));

  base::HistogramTester histograms;

  // Open the dialog and wait until it's created.
  EXPECT_EQ(
      42,
      content::EvalJs(
          wc, "window.p = self.showOpenFilePicker().catch(e => e.name); 42"));
  EXPECT_TRUE(base::test::RunUntil([&recorder]() {
    return recorder.state != SelectFileDialogRecorder::kNotCreated;
  }));
  histograms.ExpectUniqueSample("Content.FileChooser.SuppressedByWindowSize",
                                false, 1);
  histograms.ExpectTotalCount("Content.FileChooser.CancelledByWindowResize", 0);

  // Resize the window below minimum dimensions.
  delegate.set_bounds(gfx::Rect(100, 100));
  shell()->ResizeWebContentForTests(gfx::Size(100, 100));
  EXPECT_TRUE(base::test::RunUntil([&recorder]() {
    return recorder.state == SelectFileDialogRecorder::kDestroyed;
  }));

  // JS should see the dialog as aborted.
  EXPECT_EQ("AbortError", content::EvalJs(wc, "p"));
  histograms.ExpectUniqueSample("Content.FileChooser.SuppressedByWindowSize",
                                false, 1);
  histograms.ExpectUniqueSample("Content.FileChooser.CancelledByWindowResize",
                                true, 1);
  histograms.ExpectTotalCount("Content.FileChooser.SuppressedWindowWidth", 1);
  histograms.ExpectTotalCount("Content.FileChooser.SuppressedWindowHeight", 1);
}

// Ensure that the dialog is not dismissed on irrelevant navigations.
IN_PROC_BROWSER_TEST_F(FileSystemChooserBrowserTest,
                       DoNotDismissOnSubframeNavigation) {
  FakeFileSystemAccessPermissionContext permission_context;
  static_cast<FileSystemAccessManagerImpl*>(
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetStoragePartition(shell()->web_contents()->GetSiteInstance())
          ->GetFileSystemAccessEntryFactory())
      ->SetPermissionContextForTesting(&permission_context);

  GURL url_a = embedded_test_server()->GetURL("/title1.html");
  GURL url_b = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(NavigateToURL(shell(), url_a));
  RenderFrameHostImplWrapper rfh(
      shell()->web_contents()->GetPrimaryMainFrame());
  RenderFrameHostImplWrapper subframe1(
      CreateSubframe(rfh.get(), "", url_a, /*wait_for_navigation=*/true));
  ASSERT_TRUE(subframe1.get());
  RenderFrameHostImplWrapper subframe2(
      CreateSubframe(rfh.get(), "", url_a, /*wait_for_navigation=*/true));
  ASSERT_TRUE(subframe2.get());

  // Record the state of the dialog.
  SelectFileDialogRecorder recorder;
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<ObservableSelectFileDialogFactory>(
          recorder.GetWeakPtr()));

  WebContents* wc = shell()->web_contents();

  // Open the dialog and wait until it's created.
  ASSERT_EQ(42, content::EvalJs(wc,
                                R"(window.p = "no error";
                                          self.showOpenFilePicker().catch(
                                              e => window.p = e.name);
                                          42;)"));
  ASSERT_TRUE(base::test::RunUntil([&recorder]() {
    return recorder.state != SelectFileDialogRecorder::kNotCreated;
  }));

  // Navigate a subframe. Do it twice to ensure that there is time for the
  // browser's reaction to the first one to propate.
  ASSERT_TRUE(NavigateFrameToURL(subframe1->frame_tree_node(), url_b));
  ASSERT_TRUE(NavigateFrameToURL(subframe2->frame_tree_node(), url_a));
  // The promise should not have been resolved.
  EXPECT_EQ("no error", content::EvalJs(wc, "p"));
  // The dialog should stay in the created state.
  ASSERT_EQ(recorder.state, SelectFileDialogRecorder::kCreated);

  // Navigate away to ensure the dialog is dismissed. If it's not dismissed,
  // this test will fail complaiming about leaked memory due to the callback
  // owned by the dialog. TODO(http://crbug.com/443283015): Remove this by
  // dismissing the dialog based on RenderProcessHost destruction.
  ASSERT_TRUE(NavigateToURL(shell(), url_b));
}

class FileSystemChooserBackForwardCacheBrowserTest
    : public FileSystemChooserBrowserTest {
 public:
  FileSystemChooserBackForwardCacheBrowserTest() {
    InitBackForwardCacheFeature(&feature_list_for_back_forward_cache_,
                                /*enable_back_forward_cache=*/true);
  }

 protected:
  base::test::ScopedFeatureList feature_list_for_back_forward_cache_;
};

IN_PROC_BROWSER_TEST_F(FileSystemChooserBackForwardCacheBrowserTest,
                       IsEligibleForBackForwardCache) {
  const base::FilePath test_file = CreateTestFile("file contents");
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_file}, &dialog_params_));
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title1.html")));
  EXPECT_EQ(test_file.BaseName().AsUTF8Unsafe(),
            EvalJs(shell(),
                   "(async () => {"
                   "  let [e] = await self.showOpenFilePicker();"
                   "  self.selected_entry = e;"
                   "  return e.name; })()"));

  RenderFrameHostWrapper initial_rfh(
      shell()->web_contents()->GetPrimaryMainFrame());

  // Navigate to another page and expect the previous RenderFrameHost to be
  // in the BFCache.
  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/title2.html")));
  EXPECT_TRUE(static_cast<RenderFrameHostImpl*>(initial_rfh.get())
                  ->IsInBackForwardCache());

  // And then navigating back restores `initial_rfh` as the primary main frame.
  ASSERT_TRUE(HistoryGoBack(shell()->web_contents()));
  EXPECT_EQ(initial_rfh.get(), shell()->web_contents()->GetPrimaryMainFrame());
}

// Ensure that the dialog is dismissed on entering back/forward-cache.
IN_PROC_BROWSER_TEST_F(FileSystemChooserBackForwardCacheBrowserTest,
                       DismissOnEnteringBackForwardCache) {
  FakeFileSystemAccessPermissionContext permission_context;
  static_cast<FileSystemAccessManagerImpl*>(
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetStoragePartition(shell()->web_contents()->GetSiteInstance())
          ->GetFileSystemAccessEntryFactory())
      ->SetPermissionContextForTesting(&permission_context);

  GURL url_a = embedded_test_server()->GetURL("/title1.html");
  GURL url_b = embedded_test_server()->GetURL("/title2.html");
  ASSERT_TRUE(NavigateToURL(shell(), url_a));

  // Record the state of the dialog.
  SelectFileDialogRecorder recorder;
  ui::ScopedSetSelectFileDialogFactory dialog_factory(
      std::make_unique<ObservableSelectFileDialogFactory>(
          recorder.GetWeakPtr()));

  WebContents* wc = shell()->web_contents();

  // Open the dialog and wait until it's created.
  ASSERT_EQ(
      42,
      content::EvalJs(
          wc, "window.p = self.showOpenFilePicker().catch(e => e.name); 42"));
  ASSERT_TRUE(base::test::RunUntil([&recorder]() {
    return recorder.state != SelectFileDialogRecorder::kNotCreated;
  }));

  RenderFrameHostImplWrapper rfh(
      shell()->web_contents()->GetPrimaryMainFrame());

  // Navigate away and enter BFCache.
  ASSERT_TRUE(NavigateToURL(shell(), url_b));
  ASSERT_TRUE(rfh->IsInBackForwardCache());

  // Go back.
  ASSERT_TRUE(HistoryGoBack(shell()->web_contents()));

  // JS should see the dialog was aborted.
  EXPECT_EQ("AbortError", content::EvalJs(wc, "p"));
  // The dialog should have been created and destroyed.
  ASSERT_TRUE(base::test::RunUntil([&recorder]() {
    return recorder.state == SelectFileDialogRecorder::kDestroyed;
  }));
}

}  // namespace content
