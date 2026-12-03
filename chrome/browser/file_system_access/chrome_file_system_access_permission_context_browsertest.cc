// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/file_system_access/chrome_file_system_access_permission_context.h"

#include <optional>
#include <tuple>

#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_file_util.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/browser/apps/platform_apps/app_browsertest_util.h"
#include "chrome/browser/file_system_access/file_system_access_features.h"
#include "chrome/browser/file_system_access/file_system_access_permission_request_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/permissions/features.h"
#include "components/permissions/permission_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/file_system_chooser_test_helpers.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/update_user_activation_state_interceptor.h"
#include "extensions/test/extension_test_message_listener.h"
#include "net/dns/mock_host_resolver.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "ui/shell_dialogs/select_file_dialog_factory.h"
#include "ui/shell_dialogs/select_file_policy.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/apps/app_service/chrome_app_deprecation/chrome_app_deprecation.h"
#endif

namespace {

namespace {
// Helper to grant write permission to the parent directory of a target file.
void GrantParentDirectoryAccess(
    content::FileSystemAccessPermissionContext* permission_context,
    content::WebContents* web_contents,
    const url::Origin& origin,
    const base::FilePath& parent_dir) {
  auto parent_grant = permission_context->GetWritePermissionGrant(
      origin, content::PathInfo(parent_dir),
      ChromeFileSystemAccessPermissionContext::HandleType::kDirectory,
      ChromeFileSystemAccessPermissionContext::AccessTrigger::kOpen);
  base::test::TestFuture<
      content::FileSystemAccessPermissionGrant::PermissionRequestOutcome>
      parent_grant_future;
  auto* rfh = web_contents->GetPrimaryMainFrame();
  parent_grant->RequestPermission(
      content::GlobalRenderFrameHostId(rfh->GetProcess()->GetDeprecatedID(),
                                       rfh->GetRoutingID()),
      content::FileSystemAccessPermissionGrant::UserActivationState::
          kNotRequired,
      parent_grant_future.GetCallback());
  ASSERT_EQ(parent_grant_future.Get(),
            content::FileSystemAccessPermissionGrant::PermissionRequestOutcome::
                kUserGranted);
}
}  // namespace

class TestFileSystemAccessPermissionContext
    : public ChromeFileSystemAccessPermissionContext {
 public:
  explicit TestFileSystemAccessPermissionContext(
      content::BrowserContext* context)
      : ChromeFileSystemAccessPermissionContext(context) {}
  ~TestFileSystemAccessPermissionContext() override = default;

  // ChromeFileSystemAccessPermissionContext:
  void PerformAfterWriteChecks(
      std::unique_ptr<content::FileSystemAccessWriteItem> item,
      content::GlobalRenderFrameHostId frame_id,
      base::OnceCallback<void(AfterWriteCheckResult)> callback) override {
    // Call the callback with `kBlock` to handle the close callback immediately.
    std::move(callback).Run(AfterWriteCheckResult::kBlock);

    content::RenderFrameHost* rfh = content::RenderFrameHost::FromID(frame_id);
    EXPECT_TRUE(rfh->IsActive());
    performed_after_write_checks_ = true;
    if (quit_callback_) {
      std::move(quit_callback_).Run();
    }
  }

  bool performed_after_write_checks() { return performed_after_write_checks_; }

  void WaitForPerformAfterWriteChecks() {
    if (performed_after_write_checks_) {
      return;
    }

    base::RunLoop run_loop;
    quit_callback_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void ConfirmSensitiveEntryAccess(
      const url::Origin& origin,
      const content::PathInfo& path_info,
      HandleType handle_type,
      AccessTrigger access_trigger,
      content::GlobalRenderFrameHostId frame_id,
      base::OnceCallback<void(SensitiveEntryResult)> callback) override {
    confirm_sensitive_entry_access_ = true;
    last_sensitive_entry_path_info_ = path_info;
    last_sensitive_entry_handle_type_ = handle_type;
    last_sensitive_entry_access_trigger_ = access_trigger;
    if (auto_abort_on_save_ && access_trigger == AccessTrigger::kSave) {
      std::move(callback).Run(SensitiveEntryResult::kAbort);
      return;
    }
    ChromeFileSystemAccessPermissionContext::ConfirmSensitiveEntryAccess(
        origin, path_info, handle_type, access_trigger, frame_id,
        std::move(callback));
  }

  bool confirm_sensitive_entry_access() const {
    return confirm_sensitive_entry_access_;
  }

  // Aborts `ConfirmSensitiveEntryAccess()` for AccessTrigger::kSave only.
  // Because for a blocked path, `DidCheckPathAgainstBlocklist()` posts a
  // tab-modal dialog when the action is `kSave`, which a browser test has no
  // way to dismiss. Checks made with `kProgrammaticRead` /
  // `kProgrammaticWrite` resolve synchronously without any UI, so those are
  // deliberately left to run against the real blocklist.
  void set_auto_abort_on_save() { auto_abort_on_save_ = true; }

  // Arguments of the most recent ConfirmSensitiveEntryAccess() call.
  const std::optional<content::PathInfo>& last_sensitive_entry_path_info()
      const {
    return last_sensitive_entry_path_info_;
  }

  HandleType last_sensitive_entry_handle_type() const {
    return last_sensitive_entry_handle_type_;
  }

  AccessTrigger last_sensitive_entry_access_trigger() const {
    return last_sensitive_entry_access_trigger_;
  }

  void reset() {
    performed_after_write_checks_ = false;
    confirm_sensitive_entry_access_ = false;
    last_sensitive_entry_path_info_.reset();
  }

 private:
  bool performed_after_write_checks_ = false;
  bool confirm_sensitive_entry_access_ = false;
  bool auto_abort_on_save_ = false;
  std::optional<content::PathInfo> last_sensitive_entry_path_info_;
  HandleType last_sensitive_entry_handle_type_ = HandleType::kFile;
  AccessTrigger last_sensitive_entry_access_trigger_ = AccessTrigger::kOpen;
  base::OnceClosure quit_callback_;
};

}  // anonymous namespace

class ChromeFileSystemAccessPermissionContextBrowserTestBase
    : public InProcessBrowserTest {
 public:
  ChromeFileSystemAccessPermissionContextBrowserTestBase() = default;
  ~ChromeFileSystemAccessPermissionContextBrowserTestBase() override = default;

  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    InProcessBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
    permission_context_ =
        std::make_unique<ChromeFileSystemAccessPermissionContext>(
            browser()->GetProfile());
    content::SetFileSystemAccessPermissionContext(browser()->GetProfile(),
                                                  permission_context_.get());
  }

  void TearDownOnMainThread() override {
    ui::SelectFileDialog::SetFactory(nullptr);
    content::SetFileSystemAccessPermissionContext(
        browser()->GetProfile(),
        /*permission_context=*/nullptr);
    permission_context_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  void TearDown() override {
    InProcessBrowserTest::TearDown();
    ASSERT_TRUE(temp_dir_.Delete());
  }

 protected:
  base::FilePath CreateTestFile(const std::string& contents) {
    base::ScopedAllowBlockingForTesting allow_blocking;
    base::FilePath result;
    EXPECT_TRUE(base::CreateTemporaryFileInDir(temp_dir_.GetPath(), &result));
    EXPECT_TRUE(base::WriteFile(result, contents));
    return result;
  }

  content::WebContents* GetWebContents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  url::Origin GetOrigin() {
    return GetWebContents()->GetPrimaryMainFrame()->GetLastCommittedOrigin();
  }

  base::ScopedTempDir& temp_dir() { return temp_dir_; }

  ChromeFileSystemAccessPermissionContext* permission_context() {
    return permission_context_.get();
  }

  // Verifies the read, write, and extended permissions for a given `path` and
  // `handle_type`.
  void VerifyPermissions(
      const url::Origin& origin,
      const base::FilePath& path,
      ChromeFileSystemAccessPermissionContext::HandleType handle_type,
      content::PermissionStatus expected_read_status,
      content::PermissionStatus expected_write_status,
      bool expected_extended_read,
      bool expected_extended_write) {
    // Checks permissions.
    auto read_grant = permission_context()->GetReadPermissionGrant(
        origin, content::PathInfo(path), handle_type,
        ChromeFileSystemAccessPermissionContext::AccessTrigger::
            kProgrammaticRead);
    EXPECT_EQ(read_grant->GetStatus(), expected_read_status);

    auto write_grant = permission_context()->GetWritePermissionGrant(
        origin, content::PathInfo(path), handle_type,
        ChromeFileSystemAccessPermissionContext::AccessTrigger::
            kProgrammaticRead);
    EXPECT_EQ(write_grant->GetStatus(), expected_write_status);

    // Checks extended permissions.
    EXPECT_EQ(permission_context()->HasExtendedPermissionForTesting(
                  origin, content::PathInfo(path), handle_type,
                  ChromeFileSystemAccessPermissionContext::GrantType::kRead),
              expected_extended_read);
    EXPECT_EQ(permission_context()->HasExtendedPermissionForTesting(
                  origin, content::PathInfo(path), handle_type,
                  ChromeFileSystemAccessPermissionContext::GrantType::kWrite),
              expected_extended_write);
  }

  // Sets up the test environment with a file handle.
  // This includes creating a test file with at `path_to_verify`, setting up a
  // fake file picker, obtaining a file handle with `handle_name`, and verifying
  // initial read/write permissions.
  void SetUpAndGetHandleWithInitialPermissions(
      const std::string& handle_name,
      const base::FilePath& path_to_verify,
      bool expect_extended_grants = false) {
    ui::SelectFileDialog::SetFactory(
        std::make_unique<content::FakeSelectFileDialogFactory>(
            std::vector<base::FilePath>{path_to_verify}));

    // Auto-grant permissions.
    FileSystemAccessPermissionRequestManager::FromWebContents(GetWebContents())
        ->set_auto_response_for_test(permissions::PermissionAction::GRANTED);

    // Get a handle via showSaveFilePicker. This should grant read/write.
    ASSERT_TRUE(
        content::ExecJs(GetWebContents(), base::StringPrintf(R"(
      (async () => {  self.%s = await self.showSaveFilePicker(); })()
    )",
                                                             handle_name)));

    // Verify initial permissions are granted.
    const url::Origin origin = GetOrigin();
    VerifyPermissions(
        origin, path_to_verify,
        ChromeFileSystemAccessPermissionContext::HandleType::kFile,
        content::PermissionStatus::GRANTED, content::PermissionStatus::GRANTED,
        /*expected_extended_read=*/expect_extended_grants,
        /*expected_extended_write=*/expect_extended_grants);
  }

  base::ScopedTempDir temp_dir_;

 private:
  std::unique_ptr<ChromeFileSystemAccessPermissionContext> permission_context_;
};

class ChromeFileSystemAccessPermissionContextBrowserTest
    : public ChromeFileSystemAccessPermissionContextBrowserTestBase {
 public:
  ChromeFileSystemAccessPermissionContextBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        {features::kFileSystemAccessPersistentPermissions,
         features::kFileSystemAccessMoveWithOverwrite,
         // Exposes `move()` on directory handles.
         blink::features::kFileSystemAccessAPIExperimental},
        {});
  }
  ~ChromeFileSystemAccessPermissionContextBrowserTest() override = default;

 protected:
  // Removes the file via the handle.
  void RemoveFile(const std::string& handle_name) {
    // Remove the file via the handle.
    ASSERT_TRUE(
        content::ExecJs(GetWebContents(), base::StringPrintf(R"((async () => {
          await self.%s.remove();
        })())",
                                                             handle_name)));
  }

  // Evaluates `script_body` in the page with `hooks` bound to the directory
  // handle for `<git_dir_name>/hooks` inside the picked directory, and
  // `dirHandle` bound to the picked directory itself.
  // The `hooks` handle is resolved with {create: false}, which the blocklist
  // always permits -- `.git/hooks` is BlockType::kBlockWrite, so reads are
  // unaffected. This keeps the helper itself from failing, so a rejection
  // always originates from `script_body`.
  // Returns "ALLOWED" if `script_body` resolved, or "BLOCKED: <DOMException
  // name>" if it rejected.
  std::string RunInGitHooks(std::string_view git_dir_name,
                            std::string_view script_body) {
    const std::string script = base::StrCat({content::JsReplace(
                                                 R"((async () => {
                  try {
                    const dirHandle = self.dirHandle;
                    const hooks = await (await dirHandle
                        .getDirectoryHandle($1)).getDirectoryHandle('hooks');
                  )",
                                                 git_dir_name),
                                             script_body,
                                             R"(
                    return 'ALLOWED';
                  } catch (e) {
                    return 'BLOCKED: ' + e.name;
                  }
                })())"});
    return content::EvalJs(GetWebContents(), script).ExtractString();
  }

  // Picks `dir` with the fake file picker and exposes it to the page as
  // `self.dirHandle` with readwrite permission.
  void PickDirectoryAsDirHandle(const base::FilePath& dir) {
    ui::SelectFileDialog::SetFactory(
        std::make_unique<content::FakeSelectFileDialogFactory>(
            std::vector<base::FilePath>{dir}));
    FileSystemAccessPermissionRequestManager::FromWebContents(GetWebContents())
        ->set_auto_response_for_test(permissions::PermissionAction::GRANTED);
    ASSERT_TRUE(content::ExecJs(GetWebContents(), R"((async () => {
          self.dirHandle = await self.showDirectoryPicker({mode: 'readwrite'});
        })())"));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests that moving a file to a destination with a pre-existing permission
// grant should work correctly.
IN_PROC_BROWSER_TEST_F(ChromeFileSystemAccessPermissionContextBrowserTest,
                       Move_FileDestinationPermissionExists) {
  // Navigate to a test page.
  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Create a file under a directory, and get their handles.
  const base::FilePath dir_path = temp_dir().GetPath();
  const base::FilePath test_file_path = dir_path.AppendASCII("test.txt");
  SetUpAndGetHandleWithInitialPermissions("handle", test_file_path);

  // Remove the file.
  RemoveFile("handle");

  // Create a new file handle at a different path.
  const base::FilePath test_file_path2 = CreateTestFile("test file contents");
  SetUpAndGetHandleWithInitialPermissions("handle2", test_file_path2);

  // Move the new file to the removed file path which is under the target
  // directory `dir_path`.
  ui::SelectFileDialog::SetFactory(
      std::make_unique<content::FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{dir_path}));
  ASSERT_TRUE(content::ExecJs(GetWebContents(), R"((async () => {
        self.dirHandle = await self.showDirectoryPicker({mode: 'readwrite'});
      })())"));

  ASSERT_TRUE(content::ExecJs(GetWebContents(), R"((async () => {
        await self.handle2.move(self.dirHandle, 'test.txt');
      })())"));

  // Not verifying any permissions, but the test should end without crashing.

  ui::SelectFileDialog::SetFactory(nullptr);
}

// Verifies that if a `FileSystemFileHandle`'s underlying file is removed and
// replaced with a directory at the same path, both in-place rename and
// cross-directory `move()` reject with `TypeMismatchError` instead of moving
// the directory.
IN_PROC_BROWSER_TEST_F(ChromeFileSystemAccessPermissionContextBrowserTest,
                       MoveSourceFileReplacedByDirectoryRejected) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  const base::FilePath test_dir = temp_dir().GetPath().AppendASCII("test");
  ASSERT_TRUE(base::CreateDirectory(test_dir));

  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  base::ScopedClosureRunner reset_dialog_factory(
      base::BindOnce([]() { ui::SelectFileDialog::SetFactory(nullptr); }));
  ASSERT_NO_FATAL_FAILURE(PickDirectoryAsDirHandle(test_dir));

  EXPECT_EQ(content::EvalJs(GetWebContents(), R"((async () => {
        const fileHandle = await self.dirHandle.getFileHandle(
            'staging.ext', {create: true});
        await self.dirHandle.removeEntry('staging.ext');
        const stagingDir = await self.dirHandle.getDirectoryHandle(
            'staging.ext', {create: true});
        await stagingDir.getFileHandle('nested.txt', {create: true});
        const destDir = await self.dirHandle.getDirectoryHandle(
            'dest', {create: true});

        const renameResult = await fileHandle.move('renamed.ext')
            .then(() => 'ALLOWED')
            .catch(e => 'BLOCKED: ' + e.name);
        const moveResult = await fileHandle.move(destDir, 'moved.ext')
            .then(() => 'ALLOWED')
            .catch(e => 'BLOCKED: ' + e.name);

        return renameResult + ' / ' + moveResult;
      })())")
                .ExtractString(),
            "BLOCKED: TypeMismatchError / BLOCKED: TypeMismatchError");

  EXPECT_TRUE(base::PathExists(
      test_dir.AppendASCII("staging.ext").AppendASCII("nested.txt")));
  EXPECT_FALSE(base::PathExists(test_dir.AppendASCII("renamed.ext")));
  EXPECT_FALSE(
      base::PathExists(test_dir.AppendASCII("dest").AppendASCII("moved.ext")));
}

// Verifies that creating `.git` or writing into non-allowlisted paths under
// `.git` (such as `hooks` and `commondir`, including case variations) is
// rejected, while reads and writes elsewhere are unaffected. See
// crbug.com/545006893 and crbug.com/577352729.
//
// This test deliberately runs against the real
// ChromeFileSystemAccessPermissionContext installed by SetUpOnMainThread(),
// i.e. against the real blocklist. Every check it exercises is made with
// AccessTrigger::kProgrammaticRead or kProgrammaticWrite, for which
// DidCheckPathAgainstBlocklist() resolves synchronously without showing any
// dialog, so no test double is required.
IN_PROC_BROWSER_TEST_F(ChromeFileSystemAccessPermissionContextBrowserTest,
                       GitHooksWriteBlocked) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  // Set up a repo directory containing `.git/hooks` and the case variant
  // `.Git/hooks`, each with a pre-existing hook file, plus a `src` directory
  // that is not on the blocklist to act as a negative control.
  constexpr char kHookContents[] = "#!/bin/sh\nexit 0\n";
  const base::FilePath test_dir = temp_dir().GetPath().AppendASCII("test");
  for (const char* git_dir : {".git", ".Git"}) {
    const base::FilePath hooks =
        test_dir.AppendASCII(git_dir).AppendASCII("hooks");
    ASSERT_TRUE(base::CreateDirectory(hooks));
    ASSERT_TRUE(
        base::WriteFile(hooks.AppendASCII("pre-commit"), kHookContents));
  }
  const base::FilePath src_dir = test_dir.AppendASCII("src");
  ASSERT_TRUE(base::CreateDirectory(src_dir));

  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  base::ScopedClosureRunner reset_dialog_factory(
      base::BindOnce([]() { ui::SelectFileDialog::SetFactory(nullptr); }));
  ASSERT_NO_FATAL_FAILURE(PickDirectoryAsDirHandle(test_dir));

  for (const char* git_dir : {".git", ".Git"}) {
    SCOPED_TRACE(git_dir);
    const base::FilePath git_path = test_dir.AppendASCII(git_dir);
    const base::FilePath hooks = git_path.AppendASCII("hooks");

    // Reading an existing hook is still allowed: `.git` is blocked for write
    // only. This also establishes that the rejections below come from the
    // write operation rather than from resolving the handle.
    EXPECT_EQ(
        RunInGitHooks(git_dir, "await hooks.getFileHandle('pre-commit');"),
        "ALLOWED");

    // Calling getDirectoryHandle('.git', {create: true}) or writing entries
    // directly under `.git` (such as `commondir`) is blocked.
    EXPECT_EQ(content::EvalJs(GetWebContents(), content::JsReplace(
                                                    R"((async () => {
                        try {
                          await self.dirHandle.getDirectoryHandle(
                              $1, {create: true});
                          return 'ALLOWED';
                        } catch (e) {
                          return 'BLOCKED: ' + e.name;
                        }
                      })())",
                                                    git_dir))
                  .ExtractString(),
              "BLOCKED: SecurityError");
    EXPECT_EQ(content::EvalJs(GetWebContents(), content::JsReplace(
                                                    R"((async () => {
                        try {
                          const git =
                              await self.dirHandle.getDirectoryHandle($1);
                          await git.getFileHandle('commondir', {create: true});
                          return 'ALLOWED';
                        } catch (e) {
                          return 'BLOCKED: ' + e.name;
                        }
                      })())",
                                                    git_dir))
                  .ExtractString(),
              "BLOCKED: SecurityError");
    EXPECT_FALSE(base::PathExists(git_path.AppendASCII("commondir")));

    // Creating a new `.git` file or `.git` directory inside an unblocked
    // directory (`src`) is also blocked.
    EXPECT_EQ(content::EvalJs(GetWebContents(), content::JsReplace(
                                                    R"((async () => {
                        try {
                          const src =
                              await self.dirHandle.getDirectoryHandle('src');
                          await src.getFileHandle($1, {create: true});
                          return 'ALLOWED';
                        } catch (e) {
                          return 'BLOCKED: ' + e.name;
                        }
                      })())",
                                                    git_dir))
                  .ExtractString(),
              "BLOCKED: SecurityError");
    EXPECT_EQ(content::EvalJs(GetWebContents(), content::JsReplace(
                                                    R"((async () => {
                        try {
                          const src =
                              await self.dirHandle.getDirectoryHandle('src');
                          await src.getDirectoryHandle($1, {create: true});
                          return 'ALLOWED';
                        } catch (e) {
                          return 'BLOCKED: ' + e.name;
                        }
                      })())",
                                                    git_dir))
                  .ExtractString(),
              "BLOCKED: SecurityError");
    EXPECT_FALSE(base::PathExists(src_dir.AppendASCII(git_dir)));

    // FileSystemAccessDirectoryHandleImpl::GetFileResolved(): creating a new
    // hook file is blocked.
    EXPECT_EQ(RunInGitHooks(
                  git_dir,
                  "await hooks.getFileHandle('post-commit', {create: true});"),
              "BLOCKED: SecurityError");
    EXPECT_FALSE(base::PathExists(hooks.AppendASCII("post-commit")));

    // FileSystemAccessFileHandleImpl::CreateFileWriterImpl(): overwriting an
    // existing hook file is blocked. The handle is obtained with
    // {create: false} so that the rejection can only come from
    // createWritable().
    EXPECT_EQ(RunInGitHooks(git_dir,
                            "const h = await hooks.getFileHandle('pre-commit');"
                            "await h.createWritable();"),
              "BLOCKED: SecurityError");
    std::string contents;
    EXPECT_TRUE(
        base::ReadFileToString(hooks.AppendASCII("pre-commit"), &contents));
    EXPECT_EQ(contents, kHookContents);

    // FileSystemAccessDirectoryHandleImpl::GetDirectoryResolved(): creating a
    // subdirectory under the hooks directory is blocked.
    EXPECT_EQ(
        RunInGitHooks(git_dir,
                      "await hooks.getDirectoryHandle('sub', {create: true});"),
        "BLOCKED: SecurityError");
    EXPECT_FALSE(base::PathExists(hooks.AppendASCII("sub")));
  }

  // Negative control: the same operations succeed in a sibling directory that
  // is not on the blocklist (including dotfiles like `.gitignore`), so the
  // rejections above are specific to `.git` rather than a blanket denial.
  // `abort()` is used instead of `close()` to keep after-write (Safe Browsing)
  // checks out of this test.
  EXPECT_EQ(content::EvalJs(GetWebContents(), R"((async () => {
        try {
          const src = await self.dirHandle.getDirectoryHandle('src');
          const f = await src.getFileHandle('post-commit', {create: true});
          await (await f.createWritable()).abort();
          const ignore = await src.getFileHandle('.gitignore', {create: true});
          await (await ignore.createWritable()).abort();
          await src.getDirectoryHandle('sub', {create: true});
          return 'ALLOWED';
        } catch (e) {
          return 'BLOCKED: ' + e.name;
        }
      })())")
                .ExtractString(),
            "ALLOWED");
  EXPECT_TRUE(base::PathExists(src_dir.AppendASCII("post-commit")));
  EXPECT_TRUE(base::PathExists(src_dir.AppendASCII(".gitignore")));
  EXPECT_TRUE(base::DirectoryExists(src_dir.AppendASCII("sub")));
}

// Verifies end-to-end that web-based Git clients holding a readwrite directory
// grant on an existing repository can update allowlisted data, ref, and index
// paths under `.git` (including lockfile rename to `index`), while
// `.git/config` and `.git/objects/info` remain blocked with `SecurityError`.
IN_PROC_BROWSER_TEST_F(ChromeFileSystemAccessPermissionContextBrowserTest,
                       GitSafeDataPathsWriteAllowed) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  // Each case variant of `.git` lives in its own repository directory so that
  // the variants do not alias each other on case-insensitive file systems (the
  // default on macOS and Windows).
  static constexpr struct {
    const char* repo;
    const char* git_dir;
  } kRepos[] = {{"repo1", ".git"}, {"repo2", ".Git"}};

  const base::FilePath test_dir = temp_dir().GetPath().AppendASCII("test");
  for (const auto& [repo, git_dir] : kRepos) {
    ASSERT_TRUE(base::CreateDirectory(
        test_dir.AppendASCII(repo).AppendASCII(git_dir).AppendASCII(
            "objects")));
  }

  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  base::ScopedClosureRunner reset_dialog_factory(
      base::BindOnce([]() { ui::SelectFileDialog::SetFactory(nullptr); }));
  ASSERT_NO_FATAL_FAILURE(PickDirectoryAsDirHandle(test_dir));

  for (const auto& [repo, git_dir] : kRepos) {
    SCOPED_TRACE(git_dir);
    const base::FilePath git_path =
        test_dir.AppendASCII(repo).AppendASCII(git_dir);

    // Allowlisted repository data, ref, and index writes (including atomic
    // `index.lock` -> `index` rename) succeed on an existing `.git` directory.
    // `abort()` is used instead of `close()` to keep after-write (Safe
    // Browsing) checks out of this test. No writable is opened on `index.lock`
    // before it is moved: `abort()` resolves in the renderer before the browser
    // releases the writer's lock, so the move could fail with
    // `NoModificationAllowedError`.
    EXPECT_EQ(content::EvalJs(GetWebContents(), content::JsReplace(
                                                    R"((async () => {
                        try {
                          const repo =
                              await self.dirHandle.getDirectoryHandle($1);
                          const git = await repo.getDirectoryHandle($2);
                          const head =
                              await git.getFileHandle('HEAD', {create: true});
                          await (await head.createWritable()).abort();

                          const lock = await git.getFileHandle(
                              'index.lock', {create: true});
                          await lock.move('index');

                          const refs = await git.getDirectoryHandle(
                              'refs', {create: true});
                          const heads = await refs.getDirectoryHandle(
                              'heads', {create: true});
                          const mainRef =
                              await heads.getFileHandle('main', {create: true});
                          await (await mainRef.createWritable()).abort();

                          const objects =
                              await git.getDirectoryHandle('objects');
                          const looseDir = await objects.getDirectoryHandle(
                              'aa', {create: true});
                          const looseObj = await looseDir.getFileHandle(
                              'bbccdd', {create: true});
                          await (await looseObj.createWritable()).abort();
                          return 'ALLOWED';
                        } catch (e) {
                          return 'BLOCKED: ' + e.name;
                        }
                      })())",
                                                    repo, git_dir))
                  .ExtractString(),
              "ALLOWED");
    EXPECT_TRUE(base::PathExists(git_path.AppendASCII("HEAD")));
    EXPECT_TRUE(base::PathExists(git_path.AppendASCII("index")));
    EXPECT_FALSE(base::PathExists(git_path.AppendASCII("index.lock")));
    EXPECT_TRUE(base::PathExists(
        git_path.AppendASCII("refs").AppendASCII("heads").AppendASCII("main")));
    EXPECT_TRUE(base::PathExists(
        git_path.AppendASCII("objects").AppendASCII("aa").AppendASCII(
            "bbccdd")));

    // `.git/objects/info` and `.git/config` remain blocked for write even
    // though `.git/objects` is allowlisted.
    EXPECT_EQ(content::EvalJs(GetWebContents(), content::JsReplace(
                                                    R"((async () => {
                        try {
                          const repo =
                              await self.dirHandle.getDirectoryHandle($1);
                          const git = await repo.getDirectoryHandle($2);
                          const objects =
                              await git.getDirectoryHandle('objects');
                          await objects.getDirectoryHandle(
                              'info', {create: true});
                          return 'ALLOWED';
                        } catch (e) {
                          return 'BLOCKED: ' + e.name;
                        }
                      })())",
                                                    repo, git_dir))
                  .ExtractString(),
              "BLOCKED: SecurityError");
    EXPECT_FALSE(
        base::PathExists(git_path.AppendASCII("objects").AppendASCII("info")));

    EXPECT_EQ(content::EvalJs(GetWebContents(), content::JsReplace(
                                                    R"((async () => {
                        try {
                          const repo =
                              await self.dirHandle.getDirectoryHandle($1);
                          const git = await repo.getDirectoryHandle($2);
                          await git.getFileHandle('config', {create: true});
                          return 'ALLOWED';
                        } catch (e) {
                          return 'BLOCKED: ' + e.name;
                        }
                      })())",
                                                    repo, git_dir))
                  .ExtractString(),
              "BLOCKED: SecurityError");
    EXPECT_FALSE(base::PathExists(git_path.AppendASCII("config")));
  }
}

// Verifies that moving a file into `.git/hooks` consults
// ConfirmSensitiveEntryAccess() for the resolved destination path, and that
// aborting that check rejects the move.
//
// Unlike GitHooksWriteBlocked above, the move path checks its destination with
// AccessTrigger::kSave, for which a blocked path posts a tab-modal dialog that
// a browser test cannot dismiss. The verdict is therefore stubbed out, and the
// test asserts on the arguments the destination check was made with.
IN_PROC_BROWSER_TEST_F(ChromeFileSystemAccessPermissionContextBrowserTest,
                       GitHooksMoveBlocked) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  // The probe file is created on disk rather than through the API: writing it
  // via the API would have to go through close(), and
  // TestFileSystemAccessPermissionContext blocks all after-write checks.
  const base::FilePath test_dir = temp_dir().GetPath().AppendASCII("test");
  const base::FilePath git_hooks_dir =
      test_dir.AppendASCII(".git").AppendASCII("hooks");
  ASSERT_TRUE(base::CreateDirectory(git_hooks_dir));
  ASSERT_TRUE(base::WriteFile(test_dir.AppendASCII("probe.txt"), "probe"));

  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  Profile* const profile = browser()->GetProfile();
  TestFileSystemAccessPermissionContext permission_context(profile);
  content::SetFileSystemAccessPermissionContext(profile, &permission_context);
  // Restore unconditionally: leaving the profile pointing at this stack object
  // would dangle if an assertion below returns early.
  base::ScopedClosureRunner restore_permission_context(base::BindOnce(
      [](Profile* profile,
         content::FileSystemAccessPermissionContext* context) {
        content::SetFileSystemAccessPermissionContext(profile, context);
      },
      profile, this->permission_context()));
  base::ScopedClosureRunner reset_dialog_factory(
      base::BindOnce([]() { ui::SelectFileDialog::SetFactory(nullptr); }));

  ASSERT_NO_FATAL_FAILURE(PickDirectoryAsDirHandle(test_dir));

  // Only stub out kSave, which is what move() uses for its destination check.
  // The kProgrammaticRead check that getFileHandle() performs must still run
  // against the real blocklist so that resolving `probe.txt` succeeds.
  permission_context.reset();
  permission_context.set_auto_abort_on_save();

  // Note: move() returns kInvalidArgument (TypeError) when its destination
  // sensitive entry check is aborted, following existing
  // FileSystemHandle::move() conventions, whereas CreateFileWriter and
  // GetFile/GetDirectory return kSecurityError (SecurityError).
  EXPECT_EQ(RunInGitHooks(".git",
                          "const probe = await dirHandle"
                          ".getFileHandle('probe.txt');"
                          "await probe.move(hooks, 'post-commit');"),
            "BLOCKED: TypeError");

  // The destination check must have been made against the resolved path inside
  // the hooks directory, not against the source path.
  ASSERT_TRUE(permission_context.last_sensitive_entry_path_info().has_value());
  EXPECT_EQ(permission_context.last_sensitive_entry_path_info()->path,
            git_hooks_dir.AppendASCII("post-commit"));
  EXPECT_EQ(permission_context.last_sensitive_entry_access_trigger(),
            ChromeFileSystemAccessPermissionContext::AccessTrigger::kSave);
  EXPECT_EQ(permission_context.last_sensitive_entry_handle_type(),
            ChromeFileSystemAccessPermissionContext::HandleType::kFile);
  EXPECT_FALSE(base::PathExists(git_hooks_dir.AppendASCII("post-commit")));
  EXPECT_TRUE(base::PathExists(test_dir.AppendASCII("probe.txt")));
}

// Verifies that moving a directory checks each descendant's destination path
// against the blocklist. `.git/refs/<name>` is allowlisted so the destination
// kSave check passes, while a nested `.git` inside `nested.d` is rejected as a
// descendant. Likewise, `.git/objects` itself is allowlisted, so only the
// descendant check rejects turning the page-writable `info/alternates` into
// blocked `.git/objects/info/alternates`.
IN_PROC_BROWSER_TEST_F(ChromeFileSystemAccessPermissionContextBrowserTest,
                       GitDirectoryMoveChecksDescendants) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  const base::FilePath test_dir = temp_dir().GetPath().AppendASCII("test");
  const base::FilePath git_dir =
      test_dir.AppendASCII("repo").AppendASCII(".git");
  const base::FilePath refs_dir = git_dir.AppendASCII("refs");
  ASSERT_TRUE(base::CreateDirectory(refs_dir));

  const base::FilePath nested_git_dir =
      test_dir.AppendASCII("nested.d").AppendASCII(".git");
  ASSERT_TRUE(base::CreateDirectory(nested_git_dir));
  const base::FilePath nested_config = nested_git_dir.AppendASCII("config");
  ASSERT_TRUE(base::WriteFile(nested_config, "[core]\n"));

  const base::FilePath alt_info_dir =
      test_dir.AppendASCII("alt").AppendASCII("info");
  ASSERT_TRUE(base::CreateDirectory(alt_info_dir));
  const base::FilePath alt_alternates = alt_info_dir.AppendASCII("alternates");
  ASSERT_TRUE(base::WriteFile(alt_alternates, "/tmp\n"));

  const base::FilePath heads_dir = test_dir.AppendASCII("heads.d");
  ASSERT_TRUE(base::CreateDirectory(heads_dir));
  ASSERT_TRUE(base::WriteFile(heads_dir.AppendASCII("main"), "ref\n"));

  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  base::ScopedClosureRunner reset_dialog_factory(
      base::BindOnce([]() { ui::SelectFileDialog::SetFactory(nullptr); }));
  ASSERT_NO_FATAL_FAILURE(PickDirectoryAsDirHandle(test_dir));

  auto move_into_refs = [&](std::string_view dir_name) {
    const std::string script = content::JsReplace(
        R"((async () => {
          try {
            const repo = await self.dirHandle.getDirectoryHandle('repo');
            const git = await repo.getDirectoryHandle('.git');
            const refs = await git.getDirectoryHandle('refs');
            const src = await self.dirHandle.getDirectoryHandle($1);
            await src.move(refs);
            return 'ALLOWED';
          } catch (e) {
            return 'BLOCKED: ' + e.name;
          }
        })())",
        dir_name);
    return content::EvalJs(GetWebContents(), script).ExtractString();
  };

  EXPECT_EQ(move_into_refs("nested.d"), "BLOCKED: TypeError");
  EXPECT_TRUE(base::PathExists(nested_config));
  EXPECT_FALSE(base::PathExists(refs_dir.AppendASCII("nested.d")));

  const std::string move_alt_into_git = R"((async () => {
    try {
      const repo = await self.dirHandle.getDirectoryHandle('repo');
      const git = await repo.getDirectoryHandle('.git');
      const src = await self.dirHandle.getDirectoryHandle('alt');
      await src.move(git, 'objects');
      return 'ALLOWED';
    } catch (e) {
      return 'BLOCKED: ' + e.name;
    }
  })())";
  EXPECT_EQ(
      content::EvalJs(GetWebContents(), move_alt_into_git).ExtractString(),
      "BLOCKED: TypeError");
  EXPECT_TRUE(base::PathExists(alt_alternates));
  EXPECT_FALSE(base::PathExists(git_dir.AppendASCII("objects")));

  EXPECT_EQ(move_into_refs("heads.d"), "ALLOWED");
  EXPECT_TRUE(
      base::PathExists(refs_dir.AppendASCII("heads.d").AppendASCII("main")));
}

// Verifies end-to-end against the real blocklist that `remove()`,
// `removeEntry()`, and `move()` on sensitive source paths (`.git/hooks` and
// `.git/hooks/pre-commit`) are rejected with `SecurityError`, while allowed
// paths succeed.
IN_PROC_BROWSER_TEST_F(ChromeFileSystemAccessPermissionContextBrowserTest,
                       GitSensitiveSourceRemoveAndMoveBlocked) {
  base::ScopedAllowBlockingForTesting allow_blocking;

  const base::FilePath test_dir = temp_dir().GetPath().AppendASCII("test");
  const base::FilePath git_dir = test_dir.AppendASCII(".git");
  const base::FilePath hooks_dir = git_dir.AppendASCII("hooks");
  ASSERT_TRUE(base::CreateDirectory(hooks_dir));
  const base::FilePath hook_file = hooks_dir.AppendASCII("pre-commit");
  ASSERT_TRUE(base::WriteFile(hook_file, "#!/bin/sh\nexit 0\n"));
  const base::FilePath index_lock = git_dir.AppendASCII("index.lock");
  ASSERT_TRUE(base::WriteFile(index_lock, ""));
  const base::FilePath src_dir = test_dir.AppendASCII("src");
  ASSERT_TRUE(base::CreateDirectory(src_dir));
  const base::FilePath src_file = src_dir.AppendASCII("file.txt");
  ASSERT_TRUE(base::WriteFile(src_file, "hello"));

  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  base::ScopedClosureRunner reset_dialog_factory(
      base::BindOnce([]() { ui::SelectFileDialog::SetFactory(nullptr); }));
  ASSERT_NO_FATAL_FAILURE(PickDirectoryAsDirHandle(test_dir));

  auto run_script = [&](std::string_view body) {
    const std::string script = base::StrCat({R"((async () => {
          try {
            const git = await self.dirHandle.getDirectoryHandle('.git');
            const hooks = await git.getDirectoryHandle('hooks');
            const src = await self.dirHandle.getDirectoryHandle('src');
            )",
                                             body,
                                             R"(
            return 'ALLOWED';
          } catch (e) {
            return 'BLOCKED: ' + e.name;
          }
        })())"});
    return content::EvalJs(GetWebContents(), script).ExtractString();
  };

  EXPECT_EQ(run_script("await hooks.removeEntry('pre-commit');"),
            "BLOCKED: SecurityError");
  EXPECT_EQ(run_script("await git.removeEntry('hooks', {recursive: true});"),
            "BLOCKED: SecurityError");
  EXPECT_EQ(
      run_script("await (await hooks.getFileHandle('pre-commit')).remove();"),
      "BLOCKED: SecurityError");
  EXPECT_EQ(run_script("await hooks.remove({recursive: true});"),
            "BLOCKED: SecurityError");
  EXPECT_EQ(run_script("await (await hooks.getFileHandle('pre-commit'))"
                       ".move(src, 'moved-hook');"),
            "BLOCKED: SecurityError");
  EXPECT_EQ(run_script("await hooks.move(src, 'moved-hooks');"),
            "BLOCKED: SecurityError");

  EXPECT_TRUE(base::PathExists(hook_file));
  EXPECT_TRUE(base::DirectoryExists(hooks_dir));
  EXPECT_FALSE(base::PathExists(src_dir.AppendASCII("moved-hook")));
  EXPECT_FALSE(base::PathExists(src_dir.AppendASCII("moved-hooks")));

  // Negative controls: allowlisted `.git/index.lock` and non-sensitive files
  // under `src` can be moved and removed.
  EXPECT_EQ(run_script("await git.removeEntry('index.lock');"), "ALLOWED");
  EXPECT_FALSE(base::PathExists(index_lock));

  EXPECT_EQ(run_script("const f = await src.getFileHandle('file.txt');"
                       "await f.move(src, 'renamed.txt');"),
            "ALLOWED");
  EXPECT_FALSE(base::PathExists(src_file));
  EXPECT_TRUE(base::PathExists(src_dir.AppendASCII("renamed.txt")));

  EXPECT_EQ(run_script("await src.removeEntry('renamed.txt');"), "ALLOWED");
  EXPECT_FALSE(base::PathExists(src_dir.AppendASCII("renamed.txt")));
}

// Tests that renaming a file to a destination with a pre-existing permission
// grant should work correctly.
IN_PROC_BROWSER_TEST_F(ChromeFileSystemAccessPermissionContextBrowserTest,
                       Rename_FileDestinationPermissionExists) {
  // Navigate to a test page.
  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Create a file and get its handle.
  const base::FilePath test_file_path = CreateTestFile("test file contents");
  SetUpAndGetHandleWithInitialPermissions("handle", test_file_path);

  // Remove the file.
  RemoveFile("handle");

  // Create a new file handle at a different path.
  const base::FilePath test_file_path2 = CreateTestFile("test file contents 2");
  SetUpAndGetHandleWithInitialPermissions("handle2", test_file_path2);

  // Grant write permission to the parent directory.
  GrantParentDirectoryAccess(permission_context(), GetWebContents(),
                             GetOrigin(), temp_dir().GetPath());

  // Rename the new file to the removed file path.
  ASSERT_TRUE(content::ExecJs(
      GetWebContents(),
      content::JsReplace(R"((async () => {
        await self.handle2.move($1);
      })())",
                         test_file_path.BaseName().AsUTF8Unsafe())));

  // Not verifying any permissions, but the test should end without crashing.

  ui::SelectFileDialog::SetFactory(nullptr);
}

class ChromeFileSystemAccessPermissionContextRevokeAndRestoreBrowserTest
    : public ChromeFileSystemAccessPermissionContextBrowserTestBase {
 public:
  ChromeFileSystemAccessPermissionContextRevokeAndRestoreBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        {blink::features::kFileSystemAccessWriteMode,
         blink::features::kFileSystemAccessRevokeReadOnRemove,
         features::kFileSystemAccessMoveWithOverwrite},
        {});
  }
  ~ChromeFileSystemAccessPermissionContextRevokeAndRestoreBrowserTest()
      override = default;

 protected:
  // Removes the file via the handle and verifies that read permission is
  // revoked while write permission is retained.
  void RemoveFileAndVerifyPermissionsRevoked(
      const std::string& handle_name,
      const url::Origin& origin,
      const base::FilePath& path,
      bool expect_extended_write = false) {
    // Remove the file via the handle.
    ASSERT_TRUE(content::ExecJs(
        GetWebContents(),
        base::StringPrintf("(async () => { await self.%s.remove(); })()",
                           handle_name)));

    // After removal, only read permission should be revoked.
    VerifyPermissions(
        origin, path,
        ChromeFileSystemAccessPermissionContext::HandleType::kFile,
        content::PermissionStatus::DENIED, content::PermissionStatus::GRANTED,
        /*expected_extended_read=*/false,
        /*expected_extended_write=*/expect_extended_write);
    ASSERT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
        origin, path));
  }

  // Verifies that both read and write permissions are restored for a given
  // path and that the path is no longer marked as having a downgraded read
  // permission.
  void VerifyPermissionsRestored(const url::Origin& origin,
                                 const base::FilePath& path,
                                 bool expect_extended_grants = false) {
    VerifyPermissions(
        origin, path,
        ChromeFileSystemAccessPermissionContext::HandleType::kFile,
        content::PermissionStatus::GRANTED, content::PermissionStatus::GRANTED,
        /*expected_extended_read=*/expect_extended_grants,
        /*expected_extended_write=*/expect_extended_grants);
    EXPECT_FALSE(permission_context()->IsPathInDowngradedReadPathsForTesting(
        origin, path));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests that fileHandle.remove() on a file with readwrite permission DOES
// revoke the read permission for the file, but not the write permission.
IN_PROC_BROWSER_TEST_F(
    ChromeFileSystemAccessPermissionContextRevokeAndRestoreBrowserTest,
    RemoveFile_RevokesReadInFileHandlePermissionOnly) {
  const base::FilePath test_file = CreateTestFile("test file contents");
  ui::SelectFileDialog::SetFactory(
      std::make_unique<content::FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_file}));

  // Auto-grant permissions.
  FileSystemAccessPermissionRequestManager::FromWebContents(GetWebContents())
      ->set_auto_response_for_test(permissions::PermissionAction::GRANTED);

  // Navigate to a test page.
  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Get a handle via showSaveFilePicker. This should grant read/write.
  // Note that because a fake file picker factory was installed, this should
  // result in the `test_file` being picked without needs for user interaction.
  ASSERT_TRUE(content::ExecJs(GetWebContents(),
                              "(async () => {"
                              "  self.handle = await self.showSaveFilePicker();"
                              "})()"));

  // Verify initial permissions are granted, including extended permissions.
  EXPECT_EQ("granted", content::EvalJs(GetWebContents(), R"((async () => {
             return await self.handle.queryPermission({mode: 'readwrite'});
            })())"));
  const url::Origin origin = GetOrigin();
  permission_context()->SetOriginHasExtendedPermissionForTesting(origin);
  VerifyPermissions(origin, test_file,
                    ChromeFileSystemAccessPermissionContext::HandleType::kFile,
                    content::PermissionStatus::GRANTED,
                    content::PermissionStatus::GRANTED,
                    /*expected_extended_read=*/true,
                    /*expected_extended_write=*/true);

  // Verify that the path is not added to downgraded_read_paths yet.
  ASSERT_FALSE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      origin, test_file));

  // Remove the file via the handle.
  ASSERT_TRUE(content::ExecJs(GetWebContents(), "self.handle.remove()"));

  // After removal, only read permission should be revoked.
  VerifyPermissions(origin, test_file,
                    ChromeFileSystemAccessPermissionContext::HandleType::kFile,
                    content::PermissionStatus::DENIED,
                    content::PermissionStatus::GRANTED,
                    /*expected_extended_read=*/false,
                    /*expected_extended_write=*/true);

  // Verify that the path is added to downgraded_read_paths.
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      origin, test_file));

  // Verify that the querying readwrite and read permission via file handle is
  // now denied instead of granted.
  // TODO(crbug.com/328458680): Query 'write' permission once it's added.
  EXPECT_EQ("denied", content::EvalJs(GetWebContents(), R"((async () => {
             return await self.handle.queryPermission({mode: 'readwrite'});
            })())"));
  EXPECT_EQ("denied", content::EvalJs(GetWebContents(), R"((async () => {
             return await self.handle.queryPermission({mode: 'read'});
            })())"));

  ui::SelectFileDialog::SetFactory(nullptr);
}

// Tests that recreation of a removed file and calling createWritable with
// keepExistingData fails and preserves read permission revocation.
IN_PROC_BROWSER_TEST_F(
    ChromeFileSystemAccessPermissionContextRevokeAndRestoreBrowserTest,
    BypassRevocationViaCreateWritableWithKeepExistingData) {
  const base::FilePath test_file = CreateTestFile("test file contents");
  ui::SelectFileDialog::SetFactory(
      std::make_unique<content::FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_file}));

  // Auto-grant permissions.
  FileSystemAccessPermissionRequestManager::FromWebContents(GetWebContents())
      ->set_auto_response_for_test(permissions::PermissionAction::GRANTED);

  // Navigate to a test page.
  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Get a handle via showSaveFilePicker. This should grant read/write.
  ASSERT_TRUE(content::ExecJs(GetWebContents(),
                              "(async () => {"
                              "  self.handle = await self.showSaveFilePicker();"
                              "})()"));

  // Verify initial permissions are granted, including extended permissions.
  EXPECT_EQ("granted", content::EvalJs(GetWebContents(), R"((async () => {
             return await self.handle.queryPermission({mode: 'readwrite'});
            })())"));
  const url::Origin origin = GetOrigin();
  permission_context()->SetOriginHasExtendedPermissionForTesting(origin);
  VerifyPermissions(origin, test_file,
                    ChromeFileSystemAccessPermissionContext::HandleType::kFile,
                    content::PermissionStatus::GRANTED,
                    content::PermissionStatus::GRANTED,
                    /*expected_extended_read=*/true,
                    /*expected_extended_write=*/true);

  // Remove the file via the handle.
  ASSERT_TRUE(content::ExecJs(GetWebContents(), "self.handle.remove()"));

  // Verify read permission is revoked, and it's in downgraded read paths.
  VerifyPermissions(origin, test_file,
                    ChromeFileSystemAccessPermissionContext::HandleType::kFile,
                    content::PermissionStatus::DENIED,
                    content::PermissionStatus::GRANTED,
                    /*expected_extended_read=*/false,
                    /*expected_extended_write=*/true);
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      origin, test_file));

  // Recreate the file on disk using base::WriteFile.
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::WriteFile(test_file, "secret data"));
  }

  // Attempt to call self.handle.createWritable({keepExistingData: true}).
  // It should fail with NotAllowedError DOMException.
  auto result = content::EvalJs(GetWebContents(), R"((async () => {
    try {
      await self.handle.createWritable({keepExistingData: true});
      return 'success';
    } catch (e) {
      return e.name;
    }
  })())");
  EXPECT_EQ("NotAllowedError", result.ExtractString());

  // Verify that the read permission remains denied and is in downgraded paths.
  VerifyPermissions(origin, test_file,
                    ChromeFileSystemAccessPermissionContext::HandleType::kFile,
                    content::PermissionStatus::DENIED,
                    content::PermissionStatus::GRANTED,
                    /*expected_extended_read=*/false,
                    /*expected_extended_write=*/true);
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      origin, test_file));

  ui::SelectFileDialog::SetFactory(nullptr);
}

// Tests that after fileHandle.remove() is called, both the initial file handle
// and a copy of the handle retrieved from IndexedDB have their read permissions
// revoked.
IN_PROC_BROWSER_TEST_F(
    ChromeFileSystemAccessPermissionContextRevokeAndRestoreBrowserTest,
    RemoveFile_RevokesReadPermissionForIndexedDBCopy) {
  const base::FilePath test_file = CreateTestFile("test file contents");
  ui::SelectFileDialog::SetFactory(
      std::make_unique<content::FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_file}));

  // Auto-grant permissions.
  FileSystemAccessPermissionRequestManager::FromWebContents(GetWebContents())
      ->set_auto_response_for_test(permissions::PermissionAction::GRANTED);

  // Navigate to a test page.
  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // 1. Setup IndexedDB helpers.
  ASSERT_TRUE(content::ExecJs(GetWebContents(), R"(
      const db = new Promise((resolve, reject) => {
        const req = indexedDB.open('test-db');
        req.onupgradeneeded = () => req.result.createObjectStore('store');
        req.onsuccess = () => resolve(req.result);
        req.onerror = () => reject(req.error);
      });
      self.get = async function(key) {
        const store = (await db).transaction('store').objectStore('store');
        return new Promise((resolve, reject) => {
          const req = store.get(key);
          req.onsuccess = () => resolve(req.result);
          req.onerror = () => reject(req.error);
        });
      }
      self.set = async function(key, value) {
        const store = (await db)
            .transaction('store', 'readwrite')
            .objectStore('store');
        store.put(value, key);
        return new Promise((resolve, reject) => {
          store.transaction.oncomplete = () => resolve();
          store.transaction.onerror = () => reject(store.transaction.error);
        });
      }
    )"));

  // 2. Get a handle via showSaveFilePicker and verify initial permissions.
  ASSERT_TRUE(content::ExecJs(
      GetWebContents(),
      "(async () => { self.handle1 = await self.showSaveFilePicker(); })()"));
  EXPECT_EQ("granted", content::EvalJs(GetWebContents(), R"((async () => {
             return await self.handle1.queryPermission({mode: 'readwrite'});
            })())"));

  // 3. Store the handle in IndexedDB, retrieve a copy and verify initial
  // permissions.
  ASSERT_TRUE(content::ExecJs(
      GetWebContents(),
      "(async () => { await self.set('fileHandle', self.handle1); })()"));
  ASSERT_TRUE(content::ExecJs(
      GetWebContents(),
      "(async () => { self.handle2 = await self.get('fileHandle'); })()"));
  EXPECT_EQ("granted", content::EvalJs(GetWebContents(), R"((async () => {
             return await self.handle2.queryPermission({mode: 'readwrite'});
            })())"));

  // 4. Remove the file via the initial handle.
  ASSERT_TRUE(content::ExecJs(GetWebContents(), "self.handle1.remove()"));

  // 5. Verify that the permissions for both handles are now 'denied'.
  EXPECT_EQ("denied", content::EvalJs(GetWebContents(), R"((async () => {
             return await self.handle1.queryPermission({mode: 'readwrite'});
            })())"));
  EXPECT_EQ("denied", content::EvalJs(GetWebContents(), R"((async () => {
             return await self.handle1.queryPermission({mode: 'read'});
            })())"));
  EXPECT_EQ("denied", content::EvalJs(GetWebContents(), R"((async () => {
             return await self.handle2.queryPermission({mode: 'readwrite'});
            })())"));
  EXPECT_EQ("denied", content::EvalJs(GetWebContents(), R"((async () => {
             return await self.handle2.queryPermission({mode: 'read'});
            })())"));

  // Verify that the path is added to downgraded_read_paths.
  const url::Origin origin = GetOrigin();
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      origin, test_file));

  ui::SelectFileDialog::SetFactory(nullptr);
}

// Tests that fileHandle.remove() on a file from a directory with readwrite
// permission does NOT revoke the read permission for the file.
IN_PROC_BROWSER_TEST_F(
    ChromeFileSystemAccessPermissionContextRevokeAndRestoreBrowserTest,
    RemoveFileInReadWriteDirectory_DoesNotRevokePermissions) {
  // Create a directory and a file inside it.
  const base::FilePath test_file = CreateTestFile("test file contents");
  const base::FilePath test_dir = temp_dir().GetPath();

  ui::SelectFileDialog::SetFactory(
      std::make_unique<content::FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_dir}));

  // Auto-grant permissions.
  // NOTE: This only works for operations not requiring UserActivation.
  FileSystemAccessPermissionRequestManager::FromWebContents(GetWebContents())
      ->set_auto_response_for_test(permissions::PermissionAction::GRANTED);

  // Navigate to a test page.
  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Get a directory handle. This consumes the initial user activation.
  ASSERT_TRUE(
      content::ExecJs(GetWebContents(),
                      "(async () => {"
                      "  self.dirHandle = await self.showDirectoryPicker();"
                      "})()"));

  // Pre-request a write grant to the test directory
  // We can't use self.dirHandle.requestPermission() because there is no
  // reliable way to ensure a user activation is present at the time
  // `PermissionGrantImpl::RequestPermission()` is called.
  auto grant = permission_context()->GetWritePermissionGrant(
      GetOrigin(), content::PathInfo(test_dir),
      ChromeFileSystemAccessPermissionContext::HandleType::kDirectory,
      ChromeFileSystemAccessPermissionContext::AccessTrigger::kOpen);
  base::test::TestFuture<
      content::FileSystemAccessPermissionGrant::PermissionRequestOutcome>
      future;
  auto* rfh = GetWebContents()->GetPrimaryMainFrame();
  grant->RequestPermission(
      content::GlobalRenderFrameHostId(rfh->GetProcess()->GetDeprecatedID(),
                                       rfh->GetRoutingID()),
      content::FileSystemAccessPermissionGrant::UserActivationState::
          kNotRequired,
      future.GetCallback());

  // Verifies in JS that the readwrite permission is granted to the directory.
  EXPECT_EQ("granted", content::EvalJs(GetWebContents(), R"((async () => {
             return await self.dirHandle.queryPermission({mode: 'readwrite'});
            })())"));

  // Verify directory permissions are granted.
  const url::Origin origin = GetOrigin();
  permission_context()->SetOriginHasExtendedPermissionForTesting(origin);
  VerifyPermissions(
      origin, test_dir,
      ChromeFileSystemAccessPermissionContext::HandleType::kDirectory,
      content::PermissionStatus::GRANTED, content::PermissionStatus::GRANTED,
      /*expected_extended_read=*/true,
      /*expected_extended_write=*/true);

  // Verify file permissions are also granted (inherited).
  VerifyPermissions(origin, test_file,
                    ChromeFileSystemAccessPermissionContext::HandleType::kFile,
                    content::PermissionStatus::GRANTED,
                    content::PermissionStatus::GRANTED,
                    /*expected_extended_read=*/true,
                    /*expected_extended_write=*/true);

  // Verify that the path is not added to downgraded_read_paths yet.
  ASSERT_FALSE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      origin, test_file));

  // Get a handle to the file using the directory handle.
  ASSERT_TRUE(content::ExecJs(
      GetWebContents(),
      content::JsReplace(
          "(async () => {"
          "  self.fileHandle = await self.dirHandle.getFileHandle($1);"
          "})()",
          test_file.BaseName().AsUTF8Unsafe())));

  // Verify initial permissions are granted.
  EXPECT_EQ("granted", content::EvalJs(GetWebContents(), R"((async () => {
             return await self.fileHandle.queryPermission({mode: 'readwrite'});
            })())"));

  // Remove the file using the file handle obtained from directory handle.
  ASSERT_TRUE(content::ExecJs(GetWebContents(),
                              "(async () => {"
                              "  await self.fileHandle.remove();"
                              "})()"));

  // After removal, permissions for the directory should be unchanged.
  VerifyPermissions(
      origin, test_dir,
      ChromeFileSystemAccessPermissionContext::HandleType::kDirectory,
      content::PermissionStatus::GRANTED, content::PermissionStatus::GRANTED,
      /*expected_extended_read=*/true,
      /*expected_extended_write=*/true);

  // Permissions for the file path should also be unchanged (inherited).
  VerifyPermissions(origin, test_file,
                    ChromeFileSystemAccessPermissionContext::HandleType::kFile,
                    content::PermissionStatus::GRANTED,
                    content::PermissionStatus::GRANTED,
                    /*expected_extended_read=*/true,
                    /*expected_extended_write=*/true);

  // Verify that the removed path is NOT added to downgraded_read_paths.
  EXPECT_FALSE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      origin, test_file));

  // Verify that querying the readwrite and read permission using the existing
  // file handle still returns granted, as it is inherited from the
  // still-granted parent directory.
  // TODO(crbug.com/328458680): Query 'write' permission once it's added.
  EXPECT_EQ("granted", content::EvalJs(GetWebContents(), R"((async () => {
             return await self.fileHandle.queryPermission({mode: 'readwrite'});
            })())"));
  EXPECT_EQ("granted", content::EvalJs(GetWebContents(), R"((async () => {
             return await self.fileHandle.queryPermission({mode: 'read'});
            })())"));
  // NOTE: As the file is removed, we can't check the path permission via a new
  // file handle.

  ui::SelectFileDialog::SetFactory(nullptr);
}

// Tests that dirHandle.removeEntry() on a file from a directory with readwrite
// permission does NOT revoke the read permission for the file.
IN_PROC_BROWSER_TEST_F(
    ChromeFileSystemAccessPermissionContextRevokeAndRestoreBrowserTest,
    DirectoryRemoveFile_DoesNotRevokePermissions) {
  // Create a directory and a file inside it.
  const base::FilePath test_file = CreateTestFile("test file contents");
  const base::FilePath test_dir = temp_dir().GetPath();

  ui::SelectFileDialog::SetFactory(
      std::make_unique<content::FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_dir}));

  // Auto-grant permissions.
  FileSystemAccessPermissionRequestManager::FromWebContents(GetWebContents())
      ->set_auto_response_for_test(permissions::PermissionAction::GRANTED);

  // Navigate to a test page.
  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Get a directory handle and request read/write permissions.
  ASSERT_TRUE(content::ExecJs(
      GetWebContents(),
      "(async () => {"
      "  self.dirHandle = await self.showDirectoryPicker({mode: 'readwrite'});"
      "})()"));

  // Verify directory permissions are granted.
  const url::Origin origin = GetOrigin();
  permission_context()->SetOriginHasExtendedPermissionForTesting(origin);
  VerifyPermissions(
      origin, test_dir,
      ChromeFileSystemAccessPermissionContext::HandleType::kDirectory,
      content::PermissionStatus::GRANTED, content::PermissionStatus::GRANTED,
      /*expected_extended_read=*/true,
      /*expected_extended_write=*/true);

  // Verify file permissions are also granted (inherited).
  VerifyPermissions(origin, test_file,
                    ChromeFileSystemAccessPermissionContext::HandleType::kFile,
                    content::PermissionStatus::GRANTED,
                    content::PermissionStatus::GRANTED,
                    /*expected_extended_read=*/true,
                    /*expected_extended_write=*/true);

  // Verify that the path is not added to downgraded_read_paths yet.
  ASSERT_FALSE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      origin, test_file));

  // Get a handle to the file using the directory handle.
  ASSERT_TRUE(content::ExecJs(
      GetWebContents(),
      content::JsReplace(
          "(async () => {"
          "  self.fileHandle = await self.dirHandle.getFileHandle($1);"
          "})()",
          test_file.BaseName().AsUTF8Unsafe())));

  // Verify initial permissions are granted.
  EXPECT_EQ("granted", content::EvalJs(GetWebContents(), R"((async () => {
             return await self.fileHandle.queryPermission({mode: 'readwrite'});
            })())"));

  // Remove the file via the directory handle.
  ASSERT_TRUE(content::ExecJs(
      GetWebContents(),
      content::JsReplace("(async () => {"
                         "  await self.dirHandle.removeEntry($1);"
                         "})()",
                         test_file.BaseName().AsUTF8Unsafe())));

  // After removal, permissions for the directory should be unchanged.
  VerifyPermissions(
      origin, test_dir,
      ChromeFileSystemAccessPermissionContext::HandleType::kDirectory,
      content::PermissionStatus::GRANTED, content::PermissionStatus::GRANTED,
      /*expected_extended_read=*/true,
      /*expected_extended_write=*/true);

  // Permissions for the file path should also be unchanged (inherited).
  VerifyPermissions(origin, test_file,
                    ChromeFileSystemAccessPermissionContext::HandleType::kFile,
                    content::PermissionStatus::GRANTED,
                    content::PermissionStatus::GRANTED,
                    /*expected_extended_read=*/true,
                    /*expected_extended_write=*/true);

  // Verify that the removed file path is NOT added to downgraded_read_paths.
  EXPECT_FALSE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      origin, test_file));

  // Verify that querying the readwrite and read permission using the existing
  // file handle still returns granted, as it is inherited from the
  // still-granted parent directory.
  // TODO(crbug.com/328458680): Query 'write' permission once it's added.
  EXPECT_EQ("granted", content::EvalJs(GetWebContents(), R"((async () => {
             return await self.fileHandle.queryPermission({mode: 'readwrite'});
            })())"));
  EXPECT_EQ("granted", content::EvalJs(GetWebContents(), R"((async () => {
             return await self.fileHandle.queryPermission({mode: 'read'});
            })())"));
  // NOTE: As the file is removed, we can't check the path permission via a new
  // file handle.

  ui::SelectFileDialog::SetFactory(nullptr);
}

// Tests that after a file is written to the removed file path via
// `createWritable()`, the read permission is restored.
IN_PROC_BROWSER_TEST_F(
    ChromeFileSystemAccessPermissionContextRevokeAndRestoreBrowserTest,
    RestoreReadOnWrite_CreateWritable) {
  // Navigate to a test page.
  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Create a file and get a handle to it.
  const base::FilePath test_file_path = CreateTestFile("test file contents");
  SetUpAndGetHandleWithInitialPermissions("handle", test_file_path);

  // Remove the file.
  const url::Origin origin = GetOrigin();
  RemoveFileAndVerifyPermissionsRevoked("handle", origin, test_file_path);

  // Write to the same file path via a new writable stream created from the
  // existing file handle.
  ASSERT_TRUE(content::ExecJs(GetWebContents(), R"((async () => {
    const w = await self.handle.createWritable();
    await w.write('new contents');
    await w.close();
  })()
  )"));

  // After writing, read permission should be restored.
  VerifyPermissionsRestored(origin, test_file_path);

  ui::SelectFileDialog::SetFactory(nullptr);
}

// Tests that after a file is moved to the removed file path, the read
// permission for the removed file path is restored.
//
// To prevent the `showDirectoryPicker` call from wiping dormant permissions
// (a security feature for new sessions), this test grants the origin "Extended
// Permission" at the beginning. This simulates the behavior of a trusted,
// installed PWA and ensures that the initial grants are preserved throughout
// the test, allowing us to verify the `move` operation's restoration logic
// on a stable set of permissions. Consequently, all permission checks from the
// beginning of the test expect auto-grantable ("extended") permissions.
IN_PROC_BROWSER_TEST_F(
    ChromeFileSystemAccessPermissionContextRevokeAndRestoreBrowserTest,
    RestoreReadOnWrite_Move) {
  // Navigate to a test page.
  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  const url::Origin origin = GetOrigin();

  // Grant the origin Extended Permission at the start of the test.
  // This step is necessary in this test to prevent the
  // subsequent `showDirectoryPicker()` call from wiping all pre-existing
  // "dormant" grants from the two files handles when it reaches
  // `UpdateGrantsOnPermissionRequestResult()`.
  // As a result, all extended permissions in this test are expected to be true.
  permission_context()->SetOriginHasExtendedPermissionForTesting(origin);

  // Create the 1st file handles under a directory, and get their handles.
  const base::FilePath dir_path = temp_dir().GetPath();
  const base::FilePath test_file_path = dir_path.AppendASCII("test.txt");
  SetUpAndGetHandleWithInitialPermissions("handle", test_file_path,
                                          /*expect_extended_grants=*/true);

  // Remove the 1st file.
  RemoveFileAndVerifyPermissionsRevoked("handle", origin, test_file_path,
                                        /*expect_extended_write=*/true);

  // Create the 2nd file handle at a different path.
  const base::FilePath test_file_path2 = dir_path.AppendASCII("test2.txt");
  SetUpAndGetHandleWithInitialPermissions("handle2", test_file_path2,
                                          /*expect_extended_grants=*/true);

  // Move the new file to the removed file path which is under the target
  // directory `dir_path`.
  ui::SelectFileDialog::SetFactory(
      std::make_unique<content::FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{dir_path}));
  ASSERT_TRUE(content::ExecJs(GetWebContents(), R"((async () => {
        self.dirHandle = await self.showDirectoryPicker({mode: 'readwrite'});
      })())"));
  ASSERT_TRUE(content::ExecJs(GetWebContents(), R"((async () => {
        await self.handle2.move(self.dirHandle, 'test.txt');
      })())"));

  // After moving, read permission should be restored for the previously removed
  // file path.
  VerifyPermissionsRestored(origin, test_file_path,
                            /*expect_extended_grants=*/true);

  ui::SelectFileDialog::SetFactory(nullptr);
}

// Verifies that once remove() revokes a file handle's read grant, moving the
// handle into a directory the site can read is denied. Otherwise the site could
// read an externally-recreated file via the destination directory's read grant,
// bypassing the revocation. Regression test for crbug.com/523741272.
IN_PROC_BROWSER_TEST_F(
    ChromeFileSystemAccessPermissionContextRevokeAndRestoreBrowserTest,
    MoveOfRevokedHandleIntoReadableDirectoryIsDenied) {
  // Navigate to a test page.
  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  const url::Origin origin = GetOrigin();

  // Grant the origin Extended Permission so the later showDirectoryPicker()
  // call does not wipe the file handle's dormant write grant.
  permission_context()->SetOriginHasExtendedPermissionForTesting(origin);

  // Get a read/write handle to a file.
  const base::FilePath test_file_path = CreateTestFile("test file contents");
  SetUpAndGetHandleWithInitialPermissions("handle", test_file_path,
                                          /*expect_extended_grants=*/true);

  // Remove the file.
  RemoveFileAndVerifyPermissionsRevoked("handle", origin, test_file_path,
                                        /*expect_extended_write=*/true);

  // Simulate an external application recreating the file with sensitive data
  // that the site is no longer authorized to read.
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::WriteFile(test_file_path, "sensitive external data"));
  }

  // Get a read/write handle to a separate directory the site controls. Moving
  // the file here would expose it via this directory's read grant.
  base::FilePath dest_dir_path;
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::CreateTemporaryDirInDir(
        temp_dir().GetPath(), FILE_PATH_LITERAL("dest"), &dest_dir_path));
  }
  ui::SelectFileDialog::SetFactory(
      std::make_unique<content::FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{dest_dir_path}));
  ASSERT_TRUE(content::ExecJs(GetWebContents(), R"((async () => {
        self.dirHandle = await self.showDirectoryPicker({mode: 'readwrite'});
      })())"));

  // Moving the revoked handle into that readable directory must be denied,
  // since the source handle no longer has read permission.
  EXPECT_EQ("NotAllowedError",
            content::EvalJs(GetWebContents(), R"((async () => {
        try {
          await self.handle.move(self.dirHandle);
          return 'moved';
        } catch (e) {
          return e.name;
        }
      })())"));

  // The file must not have been relocated into the readable directory.
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    EXPECT_TRUE(base::PathExists(test_file_path));
    EXPECT_FALSE(
        base::PathExists(dest_dir_path.Append(test_file_path.BaseName())));
  }

  // Read permission for the removed path must remain revoked.
  VerifyPermissions(origin, test_file_path,
                    ChromeFileSystemAccessPermissionContext::HandleType::kFile,
                    content::PermissionStatus::DENIED,
                    content::PermissionStatus::GRANTED,
                    /*expected_extended_read=*/false,
                    /*expected_extended_write=*/true);

  ui::SelectFileDialog::SetFactory(nullptr);
}

// Verifies that after remove() revokes a directory handle's read grant, an
// external application recreating the directory (with contents) does not
// restore read access. The site loses read access to both the directory and any
// file inside it, while retaining only its write grant. See
// crbug.com/523741272.
IN_PROC_BROWSER_TEST_F(
    ChromeFileSystemAccessPermissionContextRevokeAndRestoreBrowserTest,
    RemovedDirectoryRecreatedExternallyKeepsReadRevoked) {
  // Navigate to a test page.
  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  const url::Origin origin = GetOrigin();

  // Grant the origin Extended Permission so the picker call below does not wipe
  // pre-existing grants. See `RestoreReadOnWrite_Move` for details.
  permission_context()->SetOriginHasExtendedPermissionForTesting(origin);

  // Create a directory with no readable ancestor grant (so removing it actually
  // revokes read) and obtain a read/write handle to it.
  base::FilePath test_dir_path;
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::CreateTemporaryDirInDir(
        temp_dir().GetPath(), FILE_PATH_LITERAL("target"), &test_dir_path));
  }
  ui::SelectFileDialog::SetFactory(
      std::make_unique<content::FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_dir_path}));
  FileSystemAccessPermissionRequestManager::FromWebContents(GetWebContents())
      ->set_auto_response_for_test(permissions::PermissionAction::GRANTED);
  ASSERT_TRUE(content::ExecJs(GetWebContents(), R"((async () => {
        self.dirHandle = await self.showDirectoryPicker({mode: 'readwrite'});
      })())"));

  // Verify initial read/write permissions are granted to the directory.
  VerifyPermissions(
      origin, test_dir_path,
      ChromeFileSystemAccessPermissionContext::HandleType::kDirectory,
      content::PermissionStatus::GRANTED, content::PermissionStatus::GRANTED,
      /*expected_extended_read=*/true, /*expected_extended_write=*/true);

  // Remove the directory. Read permission is revoked while write is retained.
  ASSERT_TRUE(content::ExecJs(GetWebContents(), R"((async () => {
        await self.dirHandle.remove({recursive: true});
      })())"));
  VerifyPermissions(
      origin, test_dir_path,
      ChromeFileSystemAccessPermissionContext::HandleType::kDirectory,
      content::PermissionStatus::DENIED, content::PermissionStatus::GRANTED,
      /*expected_extended_read=*/false, /*expected_extended_write=*/true);
  ASSERT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      origin, test_dir_path));

  // Simulate an external application recreating the directory with a file
  // inside it that the site is not authorized to read.
  const base::FilePath secret_file = test_dir_path.AppendASCII("secret.txt");
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::CreateDirectory(test_dir_path));
    ASSERT_TRUE(base::WriteFile(secret_file, "secret contents"));
  }

  // External recreation must not restore read. It stays revoked and the path
  // stays downgraded, while the write grant is retained.
  VerifyPermissions(
      origin, test_dir_path,
      ChromeFileSystemAccessPermissionContext::HandleType::kDirectory,
      content::PermissionStatus::DENIED, content::PermissionStatus::GRANTED,
      /*expected_extended_read=*/false, /*expected_extended_write=*/true);
  EXPECT_TRUE(permission_context()->IsPathInDowngradedReadPathsForTesting(
      origin, test_dir_path));

  // The revocation is observable to the site via the existing handle.
  EXPECT_EQ("denied", content::EvalJs(GetWebContents(), R"((async () => {
             return await self.dirHandle.queryPermission({mode: 'read'});
            })())"));

  // The site also cannot reach the externally-planted file through the
  // revoked directory handle. Obtaining a child handle requires read access.
  EXPECT_EQ("NotAllowedError",
            content::EvalJs(GetWebContents(), R"((async () => {
        try {
          await self.dirHandle.getFileHandle('secret.txt');
          return 'got handle';
        } catch (e) {
          return e.name;
        }
      })())"));

  ui::SelectFileDialog::SetFactory(nullptr);
}

IN_PROC_BROWSER_TEST_F(
    ChromeFileSystemAccessPermissionContextRevokeAndRestoreBrowserTest,
    PartialRecursiveRemoveFailureRevokesReadPermission) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  const base::FilePath directory = temp_dir().GetPath().AppendASCII("target");
  const base::FilePath removed_file = directory.AppendASCII("removed.txt");
  const base::FilePath blocked_directory = directory.AppendASCII("blocked");
  const base::FilePath blocked_file =
      blocked_directory.AppendASCII("blocked.txt");
  ASSERT_TRUE(base::CreateDirectory(blocked_directory));
  ASSERT_TRUE(base::WriteFile(removed_file, "initial contents"));
  ASSERT_TRUE(base::WriteFile(blocked_file, "blocked contents"));

  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  const url::Origin origin = GetOrigin();
  permission_context()->SetOriginHasExtendedPermissionForTesting(origin);
  SetUpAndGetHandleWithInitialPermissions("fileHandle", removed_file,
                                          /*expect_extended_grants=*/true);

  ui::SelectFileDialog::SetFactory(
      std::make_unique<content::FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{directory}));
  ASSERT_TRUE(content::ExecJs(GetWebContents(), R"((async () => {
        self.dirHandle = await self.showDirectoryPicker({mode: 'readwrite'});
      })())"));
  VerifyPermissions(
      origin, directory,
      ChromeFileSystemAccessPermissionContext::HandleType::kDirectory,
      content::PermissionStatus::GRANTED, content::PermissionStatus::GRANTED,
      /*expected_extended_read=*/true, /*expected_extended_write=*/true);

#if BUILDFLAG(IS_POSIX)
  // Restore write access on scope exit so test cleanup can delete the contents.
  base::FilePermissionRestorer restore_permissions(blocked_directory);
  ASSERT_TRUE(base::MakeFileUnwritable(blocked_directory));
#elif BUILDFLAG(IS_WIN)
  // Omitting FLAG_WIN_SHARE_DELETE prevents deletion while this handle is open.
  base::File locked_file(blocked_file,
                         base::File::FLAG_OPEN | base::File::FLAG_READ);
  ASSERT_TRUE(locked_file.IsValid());
#endif

  // Files are deleted before descending into subdirectories.
  EXPECT_EQ("InvalidStateError",
            content::EvalJs(GetWebContents(), R"((async () => {
        try {
          await self.dirHandle.remove({recursive: true});
          return 'removed';
        } catch (e) {
          return e.name;
        }
      })())"));
  ASSERT_FALSE(base::PathExists(removed_file));
  ASSERT_TRUE(base::PathExists(blocked_file));

  VerifyPermissions(
      origin, directory,
      ChromeFileSystemAccessPermissionContext::HandleType::kDirectory,
      content::PermissionStatus::DENIED, content::PermissionStatus::GRANTED,
      /*expected_extended_read=*/false, /*expected_extended_write=*/true);
  VerifyPermissions(origin, removed_file,
                    ChromeFileSystemAccessPermissionContext::HandleType::kFile,
                    content::PermissionStatus::DENIED,
                    content::PermissionStatus::GRANTED,
                    /*expected_extended_read=*/false,
                    /*expected_extended_write=*/true);

  ASSERT_TRUE(base::WriteFile(removed_file, "externally restored contents"));
  EXPECT_EQ("NotAllowedError",
            content::EvalJs(GetWebContents(), R"((async () => {
        try {
          await self.fileHandle.getFile();
          return 'readable';
        } catch (e) {
          return e.name;
        }
      })())"));

  ui::SelectFileDialog::SetFactory(nullptr);
}

IN_PROC_BROWSER_TEST_F(
    ChromeFileSystemAccessPermissionContextRevokeAndRestoreBrowserTest,
    RecursiveRemoveFailureWithoutDeletionRevokesReadPermission) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  const base::FilePath directory = temp_dir().GetPath().AppendASCII("target");
  const base::FilePath file = directory.AppendASCII("blocked.txt");
  ASSERT_TRUE(base::CreateDirectory(directory));
  ASSERT_TRUE(base::WriteFile(file, "initial contents"));

  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  const url::Origin origin = GetOrigin();
  permission_context()->SetOriginHasExtendedPermissionForTesting(origin);
  ui::SelectFileDialog::SetFactory(
      std::make_unique<content::FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{directory}));
  FileSystemAccessPermissionRequestManager::FromWebContents(GetWebContents())
      ->set_auto_response_for_test(permissions::PermissionAction::GRANTED);
  ASSERT_TRUE(content::ExecJs(GetWebContents(), R"((async () => {
        self.dirHandle = await self.showDirectoryPicker({mode: 'readwrite'});
      })())"));
  VerifyPermissions(
      origin, directory,
      ChromeFileSystemAccessPermissionContext::HandleType::kDirectory,
      content::PermissionStatus::GRANTED, content::PermissionStatus::GRANTED,
      /*expected_extended_read=*/true, /*expected_extended_write=*/true);

#if BUILDFLAG(IS_POSIX)
  // Restore write access on scope exit so test cleanup can delete the contents.
  base::FilePermissionRestorer restore_permissions(directory);
  ASSERT_TRUE(base::MakeFileUnwritable(directory));
#elif BUILDFLAG(IS_WIN)
  // Omitting FLAG_WIN_SHARE_DELETE prevents deletion while this handle is open.
  base::File locked_file(file, base::File::FLAG_OPEN | base::File::FLAG_READ);
  ASSERT_TRUE(locked_file.IsValid());
#endif

  EXPECT_EQ("InvalidStateError",
            content::EvalJs(GetWebContents(), R"((async () => {
        try {
          await self.dirHandle.remove({recursive: true});
          return 'removed';
        } catch (e) {
          return e.name;
        }
      })())"));
  ASSERT_TRUE(base::DirectoryExists(directory));
  ASSERT_TRUE(base::PathExists(file));

  VerifyPermissions(
      origin, directory,
      ChromeFileSystemAccessPermissionContext::HandleType::kDirectory,
      content::PermissionStatus::DENIED, content::PermissionStatus::GRANTED,
      /*expected_extended_read=*/false, /*expected_extended_write=*/true);

  ui::SelectFileDialog::SetFactory(nullptr);
}

// Tests that after a file is renamed to the removed file path, the read
// permission for that file path is restored.
IN_PROC_BROWSER_TEST_F(
    ChromeFileSystemAccessPermissionContextRevokeAndRestoreBrowserTest,
    RestoreReadOnWrite_Rename) {
  // Navigate to a test page.
  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  const url::Origin origin = GetOrigin();
  // Granting parent directory permission implicitly activates the origin's
  // persistent permission state. Grant the origin Extended Permission at the
  // start of the test in order to avoid changing the expected persistent
  // permission state in mid-test.
  permission_context()->SetOriginHasExtendedPermissionForTesting(origin);

  // Create a file and get its handle.
  const base::FilePath test_file_path = CreateTestFile("test file contents");
  SetUpAndGetHandleWithInitialPermissions("handle", test_file_path,
                                          /*expect_extended_grants=*/true);

  // Remove the file.
  RemoveFileAndVerifyPermissionsRevoked("handle", origin, test_file_path,
                                        /*expect_extended_write=*/true);

  // Create a new file handle at a different path.
  const base::FilePath test_file_path2 = CreateTestFile("test file contents 2");
  SetUpAndGetHandleWithInitialPermissions("handle2", test_file_path2,
                                          /*expect_extended_grants=*/true);

  // Grant write permission to the parent directory.
  GrantParentDirectoryAccess(permission_context(), GetWebContents(), origin,
                             temp_dir().GetPath());

  // Wait for database write of handle2 to finish to avoid race condition
  // between `ObjectPermissionContextBase::GrantObjectPermission()` called by
  // `SetUpAndGetHandleWithInitialPermissions()` above and
  // `ObjectPermissionContextBase::GetGrantedObject()` called by
  // `handle2.move()` below.
  content::RunAllTasksUntilIdle();

  // Rename the new file to the removed file path.
  ASSERT_TRUE(content::ExecJs(
      GetWebContents(),
      content::JsReplace(R"((async () => {
        await self.handle2.move($1);
      })())",
                         test_file_path.BaseName().AsUTF8Unsafe())));

  // After renaming, read permission should be restored for the previously
  // removed file path.
  VerifyPermissionsRestored(origin, test_file_path,
                            /*expect_extended_grants=*/true);

  ui::SelectFileDialog::SetFactory(nullptr);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
// A handle granted under another spelling of an overwritten destination must
// not expose the contents of a source whose read permission was revoked.
IN_PROC_BROWSER_TEST_F(
    ChromeFileSystemAccessPermissionContextRevokeAndRestoreBrowserTest,
    RenameRevokedSourceRevokesDestinationCaseAlias) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/empty.html")));
  const base::FilePath source = CreateTestFile("original source");
  const base::FilePath lower = temp_dir().GetPath().AppendASCII("decoy.txt");
  const base::FilePath upper = temp_dir().GetPath().AppendASCII("DECOY.TXT");
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::WriteFile(lower, "decoy"));
    // This regression exercises actual aliasing on a case-insensitive volume.
    if (!base::PathExists(upper)) {
      GTEST_SKIP() << "The test directory is case-sensitive";
    }
  }

  SetUpAndGetHandleWithInitialPermissions("source", source);
  RemoveFileAndVerifyPermissionsRevoked("source", GetOrigin(), source);
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::WriteFile(source, "replacement secret"));
  }

  ui::SelectFileDialog::SetFactory(
      std::make_unique<content::FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{lower}));
  ASSERT_TRUE(content::ExecJs(GetWebContents(), R"(
    (async () => {
      [self.alias] = await self.showOpenFilePicker();
    })()
  )"));
  ASSERT_EQ(content::EvalJs(GetWebContents(), "self.alias.queryPermission()"),
            "granted");
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::DeleteFile(lower));
  }
  SetUpAndGetHandleWithInitialPermissions("destination", upper);
  content::RunAllTasksUntilIdle();

  // Confirm that the recreated source is unreadable before the overwrite.
  ASSERT_EQ(content::EvalJs(GetWebContents(), R"(
    self.source.getFile().then(() => 'readable', e => e.name)
  )"),
            "NotAllowedError");
  ASSERT_TRUE(content::ExecJs(GetWebContents(), R"(
    self.source.move('DECOY.TXT')
  )"));
  // The move really happened; a failure to move must not make this test pass.
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    std::string contents;
    ASSERT_TRUE(base::ReadFileToString(upper, &contents));
    EXPECT_EQ(contents, "replacement secret");
    EXPECT_FALSE(base::PathExists(source));
  }
  EXPECT_EQ(content::EvalJs(GetWebContents(), "self.source.queryPermission()"),
            "denied");
  EXPECT_EQ(content::EvalJs(GetWebContents(), "self.alias.queryPermission()"),
            "denied");
  EXPECT_EQ(content::EvalJs(GetWebContents(), R"(
    self.alias.getFile().then(file => file.text(), e => e.name)
  )"),
            "NotAllowedError");
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)

class ChromeFileSystemAccessPermissionContextPrerenderingBrowserTest
    : public InProcessBrowserTest {
 public:
  ChromeFileSystemAccessPermissionContextPrerenderingBrowserTest()
      : prerender_test_helper_(base::BindRepeating(
            &ChromeFileSystemAccessPermissionContextPrerenderingBrowserTest::
                GetWebContents,
            base::Unretained(this))) {}
  ~ChromeFileSystemAccessPermissionContextPrerenderingBrowserTest() override =
      default;

  void SetUp() override {
    // Create a scoped directory under %TEMP% instead of using
    // `base::ScopedTempDir::CreateUniqueTempDir`.
    // `base::ScopedTempDir::CreateUniqueTempDir` creates a path under
    // %ProgramFiles% on Windows when running as Admin, which is a blocked path
    // (`kBlockedPaths`). This can fail some of the tests.
    ASSERT_TRUE(
        temp_dir_.CreateUniqueTempDirUnderPath(base::GetTempDirForTesting()));

    prerender_test_helper_.RegisterServerRequestMonitor(embedded_test_server());
    InProcessBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    test_server_handle_ = embedded_test_server()->StartAndReturnHandle();
  }

  void TearDown() override {
    InProcessBrowserTest::TearDown();
    ASSERT_TRUE(temp_dir_.Delete());
  }

  base::FilePath CreateTestFile(const std::string& contents) {
    base::ScopedAllowBlockingForTesting allow_blocking;
    base::FilePath result;
    EXPECT_TRUE(base::CreateTemporaryFileInDir(temp_dir_.GetPath(), &result));
    EXPECT_TRUE(base::WriteFile(result, contents));
    return result;
  }

  content::test::PrerenderTestHelper& prerender_helper() {
    return prerender_test_helper_;
  }

  content::WebContents* GetWebContents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

 private:
  content::test::PrerenderTestHelper prerender_test_helper_;
  net::test_server::EmbeddedTestServerHandle test_server_handle_;
  base::ScopedTempDir temp_dir_;
};

// Tests that subscribers are notified of file creation events originating from
// `window.showSaveFilePicker()`.
IN_PROC_BROWSER_TEST_F(
    ChromeFileSystemAccessPermissionContextPrerenderingBrowserTest,
    NotifyFileCreatedFromShowSaveFilePicker) {
  // Install fake file picker factory.
  const base::FilePath expected_file_path = CreateTestFile("");
  ui::SelectFileDialog::SetFactory(
      std::make_unique<content::FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{expected_file_path}));

  // Initialize permission context.
  Profile* const profile = browser()->GetProfile();
  TestFileSystemAccessPermissionContext permission_context(profile);
  content::SetFileSystemAccessPermissionContext(profile, &permission_context);
  FileSystemAccessPermissionRequestManager::FromWebContents(GetWebContents())
      ->set_auto_response_for_test(permissions::PermissionAction::GRANTED);

  // Subscribe to be notified of file creation events.
  base::test::TestFuture<const GURL&, const storage::FileSystemURL&>
      file_created_from_show_save_file_picker_future;
  base::CallbackListSubscription
      file_created_from_show_save_file_picker_subscription_ =
          permission_context.AddFileCreatedFromShowSaveFilePickerCallback(
              file_created_from_show_save_file_picker_future
                  .GetRepeatingCallback());

  // Navigate web contents.
  const GURL expected_url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_NE(ui_test_utils::NavigateToURL(browser(), expected_url), nullptr);

  // Invoke `window.showSaveFilePicker()` from web contents. Note that because
  // a fake file picker factory was installed, this should result in the
  // `expected_file_path` being picked without the need for user interaction.
  ASSERT_TRUE(content::ExecJs(GetWebContents(),
                              "(() => { self.showSaveFilePicker({}); })()"));

  // Wait for and verify details of the file creation event.
  auto [file_picker_binding_context, url] =
      file_created_from_show_save_file_picker_future.Take();
  EXPECT_EQ(file_picker_binding_context, expected_url);
  EXPECT_EQ(url.path(), expected_file_path);

  // Uninstall fake file picker factory.
  ui::SelectFileDialog::SetFactory(nullptr);
}

// Tests that PerformAfterWriteChecks() that is called by
// 'FileSystemWritableFileStream.close()' works with the RenderFrameHost in an
// active state, not the prerendered RenderFrameHost.
IN_PROC_BROWSER_TEST_F(
    ChromeFileSystemAccessPermissionContextPrerenderingBrowserTest,
    PerformAfterWriteChecks) {
  const base::FilePath test_file = CreateTestFile("");
  ui::SelectFileDialog::SetFactory(
      std::make_unique<content::FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_file}));

  TestFileSystemAccessPermissionContext permission_context(
      browser()->GetProfile());
  content::SetFileSystemAccessPermissionContext(browser()->GetProfile(),
                                                &permission_context);
  FileSystemAccessPermissionRequestManager::FromWebContents(GetWebContents())
      ->set_auto_response_for_test(permissions::PermissionAction::GRANTED);

  // Initial navigation.
  GURL initial_url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_NE(ui_test_utils::NavigateToURL(browser(), initial_url), nullptr);

  // Add prerendering.
  GURL prerender_url = embedded_test_server()->GetURL("/title1.html");
  content::PrerenderHostId host_id =
      prerender_helper().AddPrerender(prerender_url);
  content::RenderFrameHost* prerendered_frame_host =
      prerender_helper().GetPrerenderedMainFrameHost(host_id);

  // In order to get the file handle without the file picker dialog in the
  // prerendered page, BroadcastChannel gets the file handle from the current
  // active page.
  std::ignore =
      content::ExecJs(prerendered_frame_host, R"(
            var createWritableAndClose = (async () => {
              let b = new BroadcastChannel('channel');
              self.message_promise = new Promise(resolve => {
                b.onmessage = resolve;
              });
              let e = await self.message_promise;
              self.entry = e.data.entry;
              const w = await self.entry.createWritable();
              await w.write(new Blob(['hello']));
              await w.close();
              return "";})();
            )",
                      content::EvalJsOptions::EXECUTE_SCRIPT_NO_USER_GESTURE);

  // The active page picks files and sends it to the prerendered page to test
  // 'close()' in prerendering.
  std::ignore = content::ExecJs(
      GetWebContents(),
      "(async () => {"
      "  let [e] = await self.showOpenFilePicker();"
      "  self.entry = e;"
      "  new BroadcastChannel('channel').postMessage({entry: e});"
      "  return e.name; })()");

  // PerformAfterWriteChecks() is not called in prerendering.
  EXPECT_FALSE(permission_context.performed_after_write_checks());

  // Activate the prerendered page.
  prerender_helper().NavigatePrimaryPage(prerender_url);
  content::UpdateUserActivationStateInterceptor user_activation_interceptor(
      GetWebContents()->GetPrimaryMainFrame());
  user_activation_interceptor.UpdateUserActivationState(
      blink::mojom::UserActivationUpdateType::kNotifyActivation,
      blink::mojom::UserActivationNotificationType::kTest);
  permission_context.WaitForPerformAfterWriteChecks();

  // PerformAfterWriteChecks() should be called in the activated page.
  EXPECT_TRUE(permission_context.performed_after_write_checks());

  ui::SelectFileDialog::SetFactory(nullptr);
}

// Tests that ConfirmSensitiveEntryAccess() is called by
// 'FileSystemFileHandle.move()'.
IN_PROC_BROWSER_TEST_F(
    ChromeFileSystemAccessPermissionContextPrerenderingBrowserTest,
    MoveFileAndConfirmSensitiveEntryAccess) {
  const base::FilePath test_file = CreateTestFile("test.txt");
  ui::SelectFileDialog::SetFactory(
      std::make_unique<content::FakeSelectFileDialogFactory>(
          std::vector<base::FilePath>{test_file}));

  TestFileSystemAccessPermissionContext permission_context(
      browser()->GetProfile());
  content::SetFileSystemAccessPermissionContext(browser()->GetProfile(),
                                                &permission_context);
  FileSystemAccessPermissionRequestManager::FromWebContents(GetWebContents())
      ->set_auto_response_for_test(permissions::PermissionAction::GRANTED);

  // Initial navigation.
  GURL initial_url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_NE(ui_test_utils::NavigateToURL(browser(), initial_url), nullptr);

  // Expects no user interaction: showSaveFilePicker() automatically gets
  // `test_file` from the fake file picker factory
  // `FakeSelectFileDialogFactory` without the need for user interaction.
  ASSERT_TRUE(ExecJs(GetWebContents(),
                     R"(
    var handle;
    (async () =>{
      handle = await self.showSaveFilePicker();
    })()
  )"));
  EXPECT_EQ(test_file.BaseName().AsUTF8Unsafe(),
            EvalJs(GetWebContents(), "handle.name"));
  // Checks that PerformAfterWriteChecks() must not be called.
  EXPECT_FALSE(permission_context.performed_after_write_checks());
  // Checks that ConfirmSensitiveEntryAccess() is called within file picker,
  // i.e. FileSystemAccessManagerImpl::DidChooseEntries.
  EXPECT_TRUE(permission_context.confirm_sensitive_entry_access());

  // Resets permission_context to receive new behavior.
  permission_context.reset();

  // Calling move() with '.swf' will trigger a SafeBrowsing check after calling
  // `ConfirmSensitiveEntryAccess()`, which prompts the user to confirm saving
  // such file.

  // Automatically abort `ConfirmSensitiveEntryAccess()` only for
  // `AccessTrigger::kSave` so the move source `kProgrammaticWrite` check runs
  // normally while the destination check bypasses the SafeBrowsing dialog.
  // Commenting this out will bring up the dialog and fail the test without a
  // manual click.
  permission_context.set_auto_abort_on_save();

  // Grant write permission to the parent directory.
  GrantParentDirectoryAccess(
      &permission_context, GetWebContents(),
      GetWebContents()->GetPrimaryMainFrame()->GetLastCommittedOrigin(),
      test_file.DirName());

  EXPECT_THAT(
      EvalJs(GetWebContents(),
             R"(
      handle.move("test.swf");
  )"),
      content::EvalJsResult::ErrorIs(testing::Eq(
          "a JavaScript error: \"TypeError: Failed to execute 'move' on "
          "'FileSystemFileHandle'\"\n")));
  // Checks that ConfirmSensitiveEntryAccess() is called again to verify the
  // move target file name.
  EXPECT_TRUE(permission_context.confirm_sensitive_entry_access());

  // Uninstall fake file picker factory.
  ui::SelectFileDialog::SetFactory(nullptr);
}

class FileSystemChromeAppTest : public extensions::PlatformAppBrowserTest {
 public:
  FileSystemChromeAppTest() {
    scoped_feature_list_.InitWithFeatures(
        {features::kFileSystemAccessPersistentPermissions}, {});
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(FileSystemChromeAppTest,
                       FileSystemAccessPersistentPermissionsPrompt) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ExtensionTestMessageListener launched_listener("Launched");

  // Install Platform App.
  content::CreateAndLoadWebContentsObserver app_loaded_observer;
  const extensions::Extension* extension =
      InstallPlatformApp("file_system_test");
  ASSERT_TRUE(extension);

#if BUILDFLAG(IS_CHROMEOS)
  apps::chrome_app_deprecation::ScopedAddAppToAllowlistForTesting allowlist(
      extension->id());
#endif

  // Launch Platform App.
  LaunchPlatformApp(extension);
  app_loaded_observer.Wait();
  ASSERT_TRUE(launched_listener.WaitUntilSatisfied());

  // Initialize permission context.
  content::WebContents* web_contents = GetFirstAppWindowWebContents();
  Profile* const profile = browser()->GetProfile();
  TestFileSystemAccessPermissionContext permission_context(profile);
  content::SetFileSystemAccessPermissionContext(profile, &permission_context);

  // Initialize file permission grant.
  const url::Origin kTestOrigin = extension->origin();
  const content::PathInfo kTestPathInfo(FILE_PATH_LITERAL("/foo/bar"));
  auto grant = permission_context.GetReadPermissionGrant(
      kTestOrigin, kTestPathInfo,
      ChromeFileSystemAccessPermissionContext::HandleType::kFile,
      ChromeFileSystemAccessPermissionContext::AccessTrigger::kOpen);
  EXPECT_EQ(grant->GetStatus(), content::PermissionStatus::GRANTED);

  // Dormant grants exist after tabs are backgrounded for the amount of time
  // specified by the extended permissions policy.
  permission_context.OnAllTabsInBackgroundTimerExpired(
      kTestOrigin,
      OneTimePermissionsTrackerObserver::BackgroundExpiryType::kLongTimeout);
  EXPECT_EQ(grant->GetStatus(), content::PermissionStatus::ASK);

  // When `requestPermission()` is called on the handle of an existing
  // dormant grant, the restore prompt is not triggered because there is a
  // platform app installed.
  base::test::TestFuture<
      content::FileSystemAccessPermissionGrant::PermissionRequestOutcome>
      future;
  auto* rfh = web_contents->GetPrimaryMainFrame();
  grant->RequestPermission(
      content::GlobalRenderFrameHostId(rfh->GetProcess()->GetDeprecatedID(),
                                       rfh->GetRoutingID()),
      content::FileSystemAccessPermissionGrant::UserActivationState::
          kNotRequired,
      future.GetCallback());
  auto result = future.Get();
  EXPECT_NE(result, content::FileSystemAccessPermissionGrant::
                        PermissionRequestOutcome::kGrantedByRestorePrompt);
}

class ChromeFileSystemAccessPermissionContextParentWriteRequiredBrowserTest
    : public ChromeFileSystemAccessPermissionContextBrowserTestBase {
 public:
  ChromeFileSystemAccessPermissionContextParentWriteRequiredBrowserTest() {
    // On some bots, a temporary directory and the home directory are the same,
    // and on others they are not. Enable the feature and set `OnlyInHomedir` to
    // false so the test always blocks renaming.
    scoped_feature_list_.InitFromCommandLine(
        "FileSystemAccessRenameRequiresParentWritePermission:OnlyInHomedir/"
        "false",
        "");
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Verify that renaming a local file fails with NotAllowedError when the website
// does not have write access to the parent directory.
IN_PROC_BROWSER_TEST_F(
    ChromeFileSystemAccessPermissionContextParentWriteRequiredBrowserTest,
    Rename_NoParentWriteAccessFails) {
  // Navigate to a test page.
  const GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  // Create a file and get its handle.
  const base::FilePath test_file_path = CreateTestFile("test file contents");
  SetUpAndGetHandleWithInitialPermissions("handle", test_file_path);
  // We do not grant write permission to the parent directory.
  // Rename the file. It should fail with NotAllowedError.
  EXPECT_EQ(
      "NotAllowedError",
      content::EvalJs(GetWebContents(), content::JsReplace(R"((async () => {
                              try {
                                await self.handle.move($1);
                                return "success";
                              } catch (e) {
                                return e.name;
                              }
                            })())",
                                                           "new_name.txt")));
  // Verify the file was not renamed and old file still exists on disk.
  base::ScopedAllowBlockingForTesting allow_blocking;
  EXPECT_TRUE(base::PathExists(test_file_path));
}
