// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/file_select_helper.h"

#include "base/functional/bind.h"
#include "base/test/run_until.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_utils.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/shell_dialogs/fake_select_file_dialog.h"

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/bind.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_delegate.h"
#include "chrome/browser/enterprise/connectors/test/deep_scanning_test_utils.h"
#include "chrome/browser/enterprise/connectors/test/fake_content_analysis_delegate.h"
#include "chrome/browser/policy/dm_token_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "components/enterprise/common/proto/connectors.pb.h"
#include "components/enterprise/connectors/core/common.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/web_contents_delegate.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)

class FileSelectHelperBrowserTest : public InProcessBrowserTest {
 public:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
  }

};

// A file chooser requested by a tab that is not the active tab must not be
// shown. The dialog is parented to the browser window rather than to the tab,
// so showing it would place it on top of whichever page the user is actually
// looking at.
IN_PROC_BROWSER_TEST_F(FileSelectHelperBrowserTest, NoDialogForBackgroundTab) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/file_input.html")));
  content::WebContents* background_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  // Open a second tab in the foreground, so the page above is no longer the
  // active tab.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), embedded_test_server()->GetURL("/title1.html"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  ASSERT_NE(background_contents,
            browser()->tab_strip_model()->GetActiveWebContents());

  ui::FakeSelectFileDialog::ScopedFactory factory;
  bool dialog_opened = false;
  factory.SetOpenCallback(base::BindRepeating(
      [](bool* opened) { *opened = true; }, &dialog_opened));

  // Request a file chooser from the background tab. ExecJs supplies a user
  // gesture, so this reaches the browser exactly as a real request would.
  EXPECT_TRUE(ExecJs(background_contents,
                     "document.getElementById('fileinput').click();"));

  // Flush the thread pool hop that RunFileChooser() posts, plus the reply back
  // to the UI thread, so that the dialog would have been shown by now.
  content::RunAllTasksUntilIdle();

  EXPECT_FALSE(dialog_opened);
  EXPECT_FALSE(factory.GetLastDialog());
}

// Verifies that subsequent file picker dialogs can be opened. This was added
// to prevent regressions like https://crrev.com/c/7810279, where
// FileSelectionCanceled was not called and thus the file picker dialog would
// not open more than once.
IN_PROC_BROWSER_TEST_F(FileSelectHelperBrowserTest, MultipleFilePickers) {
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/file_input.html")));

  ui::FakeSelectFileDialog::ScopedFactory factory;

  // Open the file picker dialog
  bool dialog_opened_1 = false;
  factory.SetOpenCallback(base::BindRepeating(
      [](bool* opened) { *opened = true; }, &dialog_opened_1));
  EXPECT_TRUE(
      ExecJs(web_contents, "document.getElementById('fileinput').click();"));
  ASSERT_TRUE(base::test::RunUntil([&]() { return dialog_opened_1; }));

  // Cancel it
  ui::FakeSelectFileDialog* dialog_1 = factory.GetLastDialog();
  ASSERT_TRUE(dialog_1);
  dialog_1->CallFileSelectionCanceled();

  // Open a second dialog
  bool dialog_opened_2 = false;
  factory.SetOpenCallback(base::BindRepeating(
      [](bool* opened) { *opened = true; }, &dialog_opened_2));
  EXPECT_TRUE(
      ExecJs(web_contents, "document.getElementById('fileinput').click();"));
  ASSERT_TRUE(base::test::RunUntil([&]() { return dialog_opened_2; }));

  // Retrieve the second dialog and cancel it too.
  ui::FakeSelectFileDialog* dialog_2 = factory.GetLastDialog();
  ASSERT_TRUE(dialog_2);
  dialog_2->CallFileSelectionCanceled();
}

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
namespace {

class DirectFileChooserWebContentsDelegate
    : public content::WebContentsDelegate {
 public:
  DirectFileChooserWebContentsDelegate(std::vector<base::FilePath> paths,
                                       base::FilePath base_dir)
      : paths_(std::move(paths)), base_dir_(std::move(base_dir)) {}

  void RunFileChooser(content::RenderFrameHost* render_frame_host,
                      scoped_refptr<content::FileSelectListener> listener,
                      const blink::mojom::FileChooserParams& params) override {
    std::vector<blink::mojom::FileChooserFileInfoPtr> files;
    for (const base::FilePath& path : paths_) {
      files.push_back(blink::mojom::FileChooserFileInfo::NewNativeFile(
          blink::mojom::NativeFileInfo::New(path,
                                            path.BaseName().AsUTF16Unsafe(),
                                            std::vector<std::u16string>())));
    }
    listener->FileSelected(std::move(files), base_dir_, params.mode);
  }

 private:
  std::vector<base::FilePath> paths_;
  base::FilePath base_dir_;
};

}  // namespace

// Verifies that enterprise content analysis runs on `<input type="file">`
// selections delivered through both `FileSelectHelper` and any chooser path
// that answers `FileSelectListener` directly.
IN_PROC_BROWSER_TEST_F(FileSelectHelperBrowserTest,
                       ContentAnalysisRunsForFileChooserAndDirectListener) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath allowed_file =
      temp_dir.GetPath().AppendASCII("allowed.txt");
  const base::FilePath blocked_file =
      temp_dir.GetPath().AppendASCII("blocked.txt");
  ASSERT_TRUE(base::WriteFile(allowed_file, "safe content"));
  ASSERT_TRUE(base::WriteFile(blocked_file, "sensitive content"));

  const base::FilePath folder_dir = temp_dir.GetPath().AppendASCII("folder");
  ASSERT_TRUE(base::CreateDirectory(folder_dir));
  const base::FilePath folder_allowed = folder_dir.AppendASCII("allowed.txt");
  const base::FilePath folder_blocked = folder_dir.AppendASCII("blocked.txt");
  ASSERT_TRUE(base::WriteFile(folder_allowed, "safe"));
  ASSERT_TRUE(base::WriteFile(folder_blocked, "sensitive"));

  constexpr char kBlockingDlpPolicy[] = R"({
    "service_provider": "google",
    "enable": [
      {
        "url_list": ["*"],
        "tags": ["dlp"]
      }
    ],
    "block_until_verdict": 1
  })";
  policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(), enterprise_connectors::FILE_ATTACHED,
      kBlockingDlpPolicy);

  std::vector<base::FilePath> scanned_paths;
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindLambdaForTesting([&scanned_paths](
                                         const std::string& contents,
                                         const base::FilePath& path) {
            scanned_paths.push_back(path);
            if (path.BaseName().AsUTF8Unsafe() == "blocked.txt") {
              return enterprise_connectors::test::FakeContentAnalysisDelegate::
                  DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                  Result::SUCCESS,
                              "dlp_rule",
                              enterprise_connectors::ContentAnalysisResponse::
                                  Result::TriggeredRule::BLOCK);
            }
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                SuccessfulResponse({"dlp"});
          }),
          "dm_token"));
  base::ScopedClosureRunner cleanup(base::BindOnce(
      [](PrefService* prefs) {
        enterprise_connectors::ContentAnalysisDelegate::
            ResetFactoryForTesting();
        enterprise_connectors::test::ClearAnalysisConnector(
            prefs, enterprise_connectors::FILE_ATTACHED);
        policy::SetDMTokenForTesting(policy::DMToken::CreateEmptyToken());
      },
      browser()->GetProfile()->GetPrefs()));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/empty.html")));

  // 1. Standard `FileSelectHelper` + OS dialog path: blocked file is removed.
  {
    ui::FakeSelectFileDialog::ScopedFactory factory;
    bool dialog_opened = false;
    factory.SetOpenCallback(base::BindRepeating(
        [](bool* opened) { *opened = true; }, &dialog_opened));

    content::ExecuteScriptAsync(web_contents, R"JS(
      window.dialogResult = new Promise(resolve => {
        const input = document.createElement('input');
        input.type = 'file';
        input.multiple = true;
        input.addEventListener('change', () => {
          resolve(Array.from(input.files, f => f.name).sort().join(','));
        });
        document.body.appendChild(input);
        input.click();
      });
    )JS");
    ASSERT_TRUE(base::test::RunUntil([&]() { return dialog_opened; }));
    ui::FakeSelectFileDialog* dialog = factory.GetLastDialog();
    ASSERT_TRUE(dialog);
    dialog->CallMultiFilesSelected({allowed_file, blocked_file});

    EXPECT_EQ("allowed.txt",
              content::EvalJs(web_contents, "window.dialogResult"));
    EXPECT_THAT(scanned_paths,
                testing::UnorderedElementsAre(allowed_file, blocked_file));
  }

  // 2. Direct `FileSelectListener` delivery (bypassing `FileSelectHelper`):
  // multi-file upload still runs content analysis and drops the blocked file.
  content::WebContentsDelegate* original_delegate = web_contents->GetDelegate();
  {
    scanned_paths.clear();
    DirectFileChooserWebContentsDelegate multi_delegate(
        {allowed_file, blocked_file}, base::FilePath());
    web_contents->SetDelegate(&multi_delegate);
    base::ScopedClosureRunner restore_delegate(base::BindOnce(
        [](content::WebContents* wc, content::WebContentsDelegate* delegate) {
          wc->SetDelegate(delegate);
        },
        web_contents, original_delegate));

    EXPECT_EQ("allowed.txt", content::EvalJs(web_contents, R"JS(
      new Promise(resolve => {
        const input = document.createElement('input');
        input.type = 'file';
        input.multiple = true;
        input.addEventListener('change', () => {
          resolve(Array.from(input.files, f => f.name).sort().join(','));
        });
        document.body.appendChild(input);
        input.click();
      });
    )JS"));
    EXPECT_THAT(scanned_paths,
                testing::UnorderedElementsAre(allowed_file, blocked_file));
  }

  // 3. Direct `FileSelectListener` delivery for folder upload: a single blocked
  // file blocks the entire folder.
  {
    scanned_paths.clear();
    DirectFileChooserWebContentsDelegate folder_delegate(
        {folder_allowed, folder_blocked}, folder_dir);
    web_contents->SetDelegate(&folder_delegate);
    base::ScopedClosureRunner restore_delegate(base::BindOnce(
        [](content::WebContents* wc, content::WebContentsDelegate* delegate) {
          wc->SetDelegate(delegate);
        },
        web_contents, original_delegate));

    std::string folder_result = content::EvalJs(web_contents, R"JS(
      new Promise(resolve => {
        const input = document.createElement('input');
        input.type = 'file';
        input.webkitdirectory = true;
        const onDone = (e) => {
          const names = Array.from(input.files, f => f.name).join(',');
          resolve(e.type + ':' + names);
        };
        input.addEventListener('change', onDone);
        input.addEventListener('cancel', onDone);
        document.body.appendChild(input);
        input.click();
      });
    )JS")
                                    .ExtractString();
    EXPECT_THAT(folder_result, testing::EndsWith(":"));
    EXPECT_THAT(scanned_paths,
                testing::UnorderedElementsAre(folder_allowed, folder_blocked));
  }
}
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
