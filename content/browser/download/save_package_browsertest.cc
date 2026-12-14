// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/download/save_package.h"

#include <string>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/thread_restrictions.h"
#include "build/build_config.h"
#include "components/download/public/common/download_features.h"
#include "components/download/public/common/download_item.h"
#include "components/download/public/common/download_task_runner.h"
#include "content/browser/download/download_manager_impl.h"
#include "content/browser/download/save_item.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/download_test_observer.h"
#include "content/public/test/test_utils.h"
#include "content/shell/browser/shell.h"
#include "content/shell/browser/shell_download_manager_delegate.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/mojom/frame/frame.mojom.h"
#include "third_party/blink/public/mojom/loader/referrer.mojom.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include <optional>

#include "base/test/file_path_reparse_point_win.h"
#endif  // BUILDFLAG(IS_WIN)

namespace content {

namespace {

const char kTestFile[] = "/simple_page.html";

class TestShellDownloadManagerDelegate : public ShellDownloadManagerDelegate {
 public:
  explicit TestShellDownloadManagerDelegate(SavePageType save_page_type)
      : save_page_type_(save_page_type) {}

  void ChooseSavePath(WebContents* web_contents,
                      const base::FilePath& suggested_path,
                      const base::FilePath::StringType& default_extension,
                      bool can_save_as_complete,
                      SavePackagePathPickedCallback callback) override {
    content::SavePackagePathPickedParams params;
    params.file_path = suggested_path;
    params.save_type = save_page_type_;
    std::move(callback).Run(std::move(params),
                            SavePackageDownloadCreatedCallback());
  }

  void GetSaveDir(BrowserContext* context,
                  base::FilePath* website_save_dir,
                  base::FilePath* download_save_dir) override {
    *website_save_dir = download_dir_;
    *download_save_dir = download_dir_;
  }

  bool ShouldCompleteDownload(download::DownloadItem* download,
                              base::OnceClosure closure) override {
    return true;
  }

  base::FilePath download_dir_;
  SavePageType save_page_type_;
};

class DownloadicidalObserver : public DownloadManager::Observer {
 public:
  DownloadicidalObserver(bool remove_download, base::OnceClosure after_closure)
      : remove_download_(remove_download),
        after_closure_(std::move(after_closure)) {}
  void OnDownloadCreated(DownloadManager* manager,
                         download::DownloadItem* item) override {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(
                       [](bool remove_download, base::OnceClosure closure,
                          download::DownloadItem* item) {
                         remove_download ? item->Remove() : item->Cancel(true);
                         std::move(closure).Run();
                       },
                       remove_download_, std::move(after_closure_), item));
  }

 private:
  bool remove_download_;
  base::OnceClosure after_closure_;
};

class DownloadCompleteObserver : public DownloadManager::Observer {
 public:
  explicit DownloadCompleteObserver(base::OnceClosure completed_closure)
      : completed_closure_(std::move(completed_closure)) {}
  DownloadCompleteObserver(const DownloadCompleteObserver&) = delete;
  DownloadCompleteObserver& operator=(const DownloadCompleteObserver&) = delete;

  void OnDownloadCreated(DownloadManager* manager,
                         download::DownloadItem* item) override {
    DCHECK(!item_observer_);
    mime_type_ = item->GetMimeType();
    target_file_path_ = item->GetTargetFilePath();
    item_observer_ = std::make_unique<DownloadItemCompleteObserver>(
        item, std::move(completed_closure_));
  }

  const std::string& mime_type() const { return mime_type_; }
  const base::FilePath& target_file_path() const { return target_file_path_; }

 private:
  class DownloadItemCompleteObserver : public download::DownloadItem::Observer {
   public:
    DownloadItemCompleteObserver(download::DownloadItem* item,
                                 base::OnceClosure completed_closure)
        : item_(item), completed_closure_(std::move(completed_closure)) {
      item_->AddObserver(this);
    }
    DownloadItemCompleteObserver(const DownloadItemCompleteObserver&) = delete;
    DownloadItemCompleteObserver& operator=(
        const DownloadItemCompleteObserver&) = delete;

    ~DownloadItemCompleteObserver() override {
      if (item_)
        item_->RemoveObserver(this);
    }

   private:
    void OnDownloadUpdated(download::DownloadItem* item) override {
      DCHECK_EQ(item_, item);
      if (item_->GetState() == download::DownloadItem::COMPLETE)
        std::move(completed_closure_).Run();
    }

    void OnDownloadDestroyed(download::DownloadItem* item) override {
      DCHECK_EQ(item_, item);
      item_->RemoveObserver(this);
      item_ = nullptr;
    }

    raw_ptr<download::DownloadItem> item_;
    base::OnceClosure completed_closure_;
  };

  std::unique_ptr<DownloadItemCompleteObserver> item_observer_;
  base::OnceClosure completed_closure_;
  std::string mime_type_;
  base::FilePath target_file_path_;
};

}  // namespace

class SavePackageBrowserTest : public ContentBrowserTest {
 protected:
  void SetUp() override {
    ASSERT_TRUE(save_dir_.CreateUniqueTempDir());
    ContentBrowserTest::SetUp();
  }

  // Returns full paths of destination file and directory.
  void GetDestinationPaths(const std::string& prefix,
                           base::FilePath* full_file_name,
                           base::FilePath* dir) {
    *full_file_name = save_dir_.GetPath().AppendASCII(prefix + ".htm");
    *dir = save_dir_.GetPath().AppendASCII(prefix + "_files");
  }

  void FlushDownloadTaskRunner() {
    base::RunLoop flush_loop;
    download::GetDownloadTaskRunner()->PostTaskAndReply(
        FROM_HERE, base::DoNothing(), flush_loop.QuitClosure());
    flush_loop.Run();
  }

  void SavePageAndWait(const base::FilePath& full_file_name,
                       const base::FilePath& dir,
                       SavePageType save_page_type,
                       download::DownloadItem::DownloadState expected_state) {
    auto* download_manager = static_cast<DownloadManagerImpl*>(
        shell()->web_contents()->GetBrowserContext()->GetDownloadManager());
    base::RunLoop run_loop;
    SavePackageFinishedObserver finished_observer(download_manager,
                                                  run_loop.QuitClosure());
    ASSERT_TRUE(
        shell()->web_contents()->SavePage(full_file_name, dir, save_page_type));
    run_loop.Run();
    FlushDownloadTaskRunner();

    DownloadManager::DownloadVector downloads;
    download_manager->GetAllDownloads(&downloads);
    ASSERT_FALSE(downloads.empty());
    EXPECT_EQ(expected_state, downloads.back()->GetState());
  }

  // Start a SavePackage download and then cancels it. If |remove_download| is
  // true, the download item will be removed while page is being saved.
  // Otherwise, the download item will be canceled.
  void RunAndCancelSavePackageDownload(SavePageType save_page_type,
                                       bool remove_download) {
    ASSERT_TRUE(embedded_test_server()->Start());
    GURL url = embedded_test_server()->GetURL("/page_with_iframe.html");
    EXPECT_TRUE(NavigateToURL(shell(), url));
    auto* download_manager = static_cast<DownloadManagerImpl*>(
        shell()->web_contents()->GetBrowserContext()->GetDownloadManager());
    auto delegate =
        std::make_unique<TestShellDownloadManagerDelegate>(save_page_type);
    delegate->download_dir_ = save_dir_.GetPath();
    auto* old_delegate = download_manager->GetDelegate();
    download_manager->SetDelegate(delegate.get());

    {
      base::RunLoop run_loop;
      DownloadicidalObserver download_item_killer(remove_download,
                                                  run_loop.QuitClosure());
      download_manager->AddObserver(&download_item_killer);

      scoped_refptr<SavePackage> save_package(
          new SavePackage(web_contents_impl()->GetPrimaryPage()));
      save_package->GetSaveInfo();
      run_loop.Run();
      download_manager->RemoveObserver(&download_item_killer);
      EXPECT_TRUE(save_package->canceled());
    }

    // Run a second download to completion so that any pending tasks will get
    // flushed out. If the previous SavePackage operation didn't cleanup after
    // itself, then there could be stray tasks that invoke the now defunct
    // download item.
    {
      base::RunLoop run_loop;
      SavePackageFinishedObserver finished_observer(download_manager,
                                                    run_loop.QuitClosure());
      shell()->web_contents()->OnSavePage();
      run_loop.Run();
    }
    download_manager->SetDelegate(old_delegate);
  }

  WebContentsImpl* web_contents_impl() {
    return static_cast<WebContentsImpl*>(shell()->web_contents());
  }

  // Temporary directory we will save pages to.
  base::ScopedTempDir save_dir_;
};

// Create a SavePackage and delete it without calling Init.
// SavePackage dtor has various asserts/checks that should not fire.
IN_PROC_BROWSER_TEST_F(SavePackageBrowserTest, ImplicitCancel) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL(kTestFile);
  EXPECT_TRUE(NavigateToURL(shell(), url));
  base::FilePath full_file_name, dir;
  GetDestinationPaths("a", &full_file_name, &dir);
  scoped_refptr<SavePackage> save_package(
      new SavePackage(web_contents_impl()->GetPrimaryPage(),
                      SAVE_PAGE_TYPE_AS_ONLY_HTML, full_file_name, dir));
}

// Create a SavePackage, call Cancel, then delete it.
// SavePackage dtor has various asserts/checks that should not fire.
IN_PROC_BROWSER_TEST_F(SavePackageBrowserTest, ExplicitCancel) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL(kTestFile);
  EXPECT_TRUE(NavigateToURL(shell(), url));
  base::FilePath full_file_name, dir;
  GetDestinationPaths("a", &full_file_name, &dir);
  scoped_refptr<SavePackage> save_package(
      new SavePackage(web_contents_impl()->GetPrimaryPage(),
                      SAVE_PAGE_TYPE_AS_ONLY_HTML, full_file_name, dir));
  save_package->Cancel(true);
}

IN_PROC_BROWSER_TEST_F(SavePackageBrowserTest, DownloadItemDestroyed) {
  RunAndCancelSavePackageDownload(SAVE_PAGE_TYPE_AS_COMPLETE_HTML, true);
}

IN_PROC_BROWSER_TEST_F(SavePackageBrowserTest, DownloadItemCanceled) {
  RunAndCancelSavePackageDownload(SAVE_PAGE_TYPE_AS_MHTML, false);
}

IN_PROC_BROWSER_TEST_F(SavePackageBrowserTest, SaveHTMLOnly) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL(kTestFile);
  EXPECT_TRUE(NavigateToURL(shell(), url));
  auto* download_manager = static_cast<DownloadManagerImpl*>(
      shell()->web_contents()->GetBrowserContext()->GetDownloadManager());
  auto delegate = std::make_unique<TestShellDownloadManagerDelegate>(
      SAVE_PAGE_TYPE_AS_ONLY_HTML);
  delegate->download_dir_ = save_dir_.GetPath();
  auto* old_delegate = download_manager->GetDelegate();
  download_manager->SetDelegate(delegate.get());

  base::RunLoop run_loop;
  SavePackageFinishedObserver finished_observer(download_manager,
                                                run_loop.QuitClosure());
  shell()->web_contents()->OnSavePage();
  run_loop.Run();
  download_manager->SetDelegate(old_delegate);
}

// Create a SavePackage and reload the page. This tests that when the
// Reload destroys the primary Page SavePackage's ContinueSaveInfo
// will not crash with a destroyed Page reference.
IN_PROC_BROWSER_TEST_F(SavePackageBrowserTest, Reload) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL url = embedded_test_server()->GetURL(kTestFile);
  EXPECT_TRUE(NavigateToURL(shell(), url));
  base::FilePath full_file_name, dir;
  GetDestinationPaths("a", &full_file_name, &dir);

  auto* download_manager = static_cast<DownloadManagerImpl*>(
      shell()->web_contents()->GetBrowserContext()->GetDownloadManager());
  auto delegate = std::make_unique<TestShellDownloadManagerDelegate>(
      SAVE_PAGE_TYPE_AS_ONLY_HTML);
  delegate->download_dir_ = save_dir_.GetPath();
  auto* old_delegate = download_manager->GetDelegate();
  download_manager->SetDelegate(delegate.get());

  scoped_refptr<SavePackage> save_package(
      new SavePackage(web_contents_impl()->GetPrimaryPage(),
                      SAVE_PAGE_TYPE_AS_ONLY_HTML, full_file_name, dir));
  save_package->GetSaveInfo();
  shell()->web_contents()->GetController().Reload(content::ReloadType::NORMAL,
                                                  false /* check_for_repost */);
  download_manager->SetDelegate(old_delegate);
}

#if BUILDFLAG(IS_POSIX)
IN_PROC_BROWSER_TEST_F(SavePackageBrowserTest,
                       SavePageRejectsLiveDestinationSymlink) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/page_with_iframe.html")));

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir external_dir;
  ASSERT_TRUE(external_dir.CreateUniqueTempDir());

  base::FilePath live_target = external_dir.GetPath().AppendASCII("live.txt");
  ASSERT_TRUE(base::WriteFile(live_target, "initial_content"));

  base::FilePath full_file_name, dir;
  GetDestinationPaths("live_link", &full_file_name, &dir);
  ASSERT_TRUE(base::CreateSymbolicLink(live_target, full_file_name));

  ASSERT_NO_FATAL_FAILURE(SavePageAndWait(full_file_name, dir,
                                          SAVE_PAGE_TYPE_AS_ONLY_HTML,
                                          download::DownloadItem::CANCELLED));

  // Rejecting the save before renaming leaves the pre-existing symlink intact
  // without modifying its target.
  EXPECT_TRUE(base::IsLink(full_file_name));
  std::string content;
  ASSERT_TRUE(base::ReadFileToString(live_target, &content));
  EXPECT_EQ("initial_content", content);
}

IN_PROC_BROWSER_TEST_F(SavePackageBrowserTest,
                       SavePageRejectsDanglingDestinationSymlink) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/page_with_iframe.html")));

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir external_dir;
  ASSERT_TRUE(external_dir.CreateUniqueTempDir());

  base::FilePath dangling_target =
      external_dir.GetPath().AppendASCII("dangling.txt");
  base::FilePath full_file_name, dir;
  GetDestinationPaths("dangling_link", &full_file_name, &dir);
  ASSERT_TRUE(base::CreateSymbolicLink(dangling_target, full_file_name));

  ASSERT_NO_FATAL_FAILURE(SavePageAndWait(full_file_name, dir,
                                          SAVE_PAGE_TYPE_AS_ONLY_HTML,
                                          download::DownloadItem::CANCELLED));

  EXPECT_TRUE(base::IsLink(full_file_name));
  EXPECT_FALSE(base::PathExists(dangling_target));
}

IN_PROC_BROWSER_TEST_F(SavePackageBrowserTest,
                       SavePageRejectsSymlinkResourceDir) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/page_with_iframe.html")));

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir external_dir;
  ASSERT_TRUE(external_dir.CreateUniqueTempDir());
  base::FilePath external_sub_dir =
      external_dir.GetPath().AppendASCII("external_sub");
  ASSERT_TRUE(base::CreateDirectory(external_sub_dir));

  base::FilePath full_file_name, dir;
  GetDestinationPaths("complete_link", &full_file_name, &dir);
  ASSERT_TRUE(base::CreateSymbolicLink(external_sub_dir, dir));

  ASSERT_NO_FATAL_FAILURE(SavePageAndWait(full_file_name, dir,
                                          SAVE_PAGE_TYPE_AS_COMPLETE_HTML,
                                          download::DownloadItem::CANCELLED));

  EXPECT_TRUE(base::IsLink(dir));
  EXPECT_TRUE(base::IsDirectoryEmpty(external_sub_dir));
  EXPECT_FALSE(base::PathExists(full_file_name));
}

IN_PROC_BROWSER_TEST_F(SavePackageBrowserTest,
                       SavePageRejectsSubresourceSymlink) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/page_with_iframe.html")));

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir external_dir;
  ASSERT_TRUE(external_dir.CreateUniqueTempDir());
  base::FilePath victim_file =
      external_dir.GetPath().AppendASCII("subresource_victim.txt");
  ASSERT_TRUE(base::WriteFile(victim_file, "victim_content"));

  base::FilePath full_file_name, dir;
  GetDestinationPaths("subresource_link", &full_file_name, &dir);
  ASSERT_TRUE(base::CreateDirectory(dir));
  base::FilePath subresource_symlink = dir.AppendASCII("title1.html");
  ASSERT_TRUE(base::CreateSymbolicLink(victim_file, subresource_symlink));

  ASSERT_NO_FATAL_FAILURE(SavePageAndWait(full_file_name, dir,
                                          SAVE_PAGE_TYPE_AS_COMPLETE_HTML,
                                          download::DownloadItem::CANCELLED));

  EXPECT_TRUE(base::IsLink(subresource_symlink));
  EXPECT_FALSE(base::PathExists(full_file_name));
  EXPECT_FALSE(base::PathExists(dir.AppendASCII("image.jpg")));
  std::string content;
  ASSERT_TRUE(base::ReadFileToString(victim_file, &content));
  EXPECT_EQ("victim_content", content);
}

IN_PROC_BROWSER_TEST_F(SavePackageBrowserTest,
                       SavePageCompleteHtmlRejectsDestinationSymlink) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/page_with_iframe.html")));

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir external_dir;
  ASSERT_TRUE(external_dir.CreateUniqueTempDir());
  base::FilePath victim_file =
      external_dir.GetPath().AppendASCII("complete_victim.txt");
  ASSERT_TRUE(base::WriteFile(victim_file, "victim_content"));

  base::FilePath full_file_name, dir;
  GetDestinationPaths("complete_dest_link", &full_file_name, &dir);
  ASSERT_TRUE(base::CreateSymbolicLink(victim_file, full_file_name));

  ASSERT_NO_FATAL_FAILURE(SavePageAndWait(full_file_name, dir,
                                          SAVE_PAGE_TYPE_AS_COMPLETE_HTML,
                                          download::DownloadItem::CANCELLED));

  EXPECT_FALSE(base::PathExists(dir));
  std::string content;
  ASSERT_TRUE(base::ReadFileToString(victim_file, &content));
  EXPECT_EQ("victim_content", content);
}
#endif  // BUILDFLAG(IS_POSIX)

IN_PROC_BROWSER_TEST_F(SavePackageBrowserTest,
                       SavePageRejectsFileAsResourceDir) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/page_with_iframe.html")));

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::FilePath full_file_name, dir;
  GetDestinationPaths("file_as_dir", &full_file_name, &dir);
  ASSERT_TRUE(base::WriteFile(dir, "not_a_directory"));

  ASSERT_NO_FATAL_FAILURE(SavePageAndWait(full_file_name, dir,
                                          SAVE_PAGE_TYPE_AS_COMPLETE_HTML,
                                          download::DownloadItem::CANCELLED));

  EXPECT_FALSE(base::PathExists(full_file_name));
  std::string content;
  ASSERT_TRUE(base::ReadFileToString(dir, &content));
  EXPECT_EQ("not_a_directory", content);
}

IN_PROC_BROWSER_TEST_F(SavePackageBrowserTest,
                       SavePagePreservesPreExistingMainFileOnResourceDirError) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/page_with_iframe.html")));

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::FilePath full_file_name, dir;
  GetDestinationPaths("preserve_existing_main", &full_file_name, &dir);
  ASSERT_TRUE(base::WriteFile(full_file_name, "existing_main_content"));
  ASSERT_TRUE(base::WriteFile(dir, "not_a_directory"));

  ASSERT_NO_FATAL_FAILURE(SavePageAndWait(full_file_name, dir,
                                          SAVE_PAGE_TYPE_AS_COMPLETE_HTML,
                                          download::DownloadItem::CANCELLED));

  std::string main_content;
  ASSERT_TRUE(base::ReadFileToString(full_file_name, &main_content));
  EXPECT_EQ("existing_main_content", main_content);
  std::string dir_content;
  ASSERT_TRUE(base::ReadFileToString(dir, &dir_content));
  EXPECT_EQ("not_a_directory", dir_content);
}

IN_PROC_BROWSER_TEST_F(SavePackageBrowserTest,
                       SavePageRejectsParentReferencePath) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/page_with_iframe.html")));

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::FilePath existing_file = save_dir_.GetPath().AppendASCII("escape.htm");
  ASSERT_TRUE(base::WriteFile(existing_file, "keep_intact"));
  base::FilePath subdir = save_dir_.GetPath().AppendASCII("subdir");
  ASSERT_TRUE(base::CreateDirectory(subdir));

  base::FilePath traversal_file =
      subdir.AppendASCII("..").AppendASCII("escape.htm");
  base::FilePath dir = subdir.AppendASCII("escape_files");

  ASSERT_NO_FATAL_FAILURE(SavePageAndWait(traversal_file, dir,
                                          SAVE_PAGE_TYPE_AS_COMPLETE_HTML,
                                          download::DownloadItem::CANCELLED));

  EXPECT_FALSE(base::PathExists(dir));
  std::string content;
  ASSERT_TRUE(base::ReadFileToString(existing_file, &content));
  EXPECT_EQ("keep_intact", content);
}

IN_PROC_BROWSER_TEST_F(SavePackageBrowserTest, SavePageCompleteHtmlSucceeds) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/page_with_iframe.html")));

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::FilePath full_file_name, dir;
  GetDestinationPaths("normal_save", &full_file_name, &dir);

  ASSERT_NO_FATAL_FAILURE(SavePageAndWait(full_file_name, dir,
                                          SAVE_PAGE_TYPE_AS_COMPLETE_HTML,
                                          download::DownloadItem::COMPLETE));

  EXPECT_TRUE(base::PathExists(full_file_name));
  EXPECT_TRUE(base::DirectoryExists(dir));
  EXPECT_TRUE(base::PathExists(dir.AppendASCII("image.jpg")));
  EXPECT_TRUE(base::PathExists(dir.AppendASCII("title1.html")));
}

IN_PROC_BROWSER_TEST_F(SavePackageBrowserTest,
                       SavePageRollsBackSubresourcesOnMidLoopFailure) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/page_with_iframe.html")));

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::FilePath full_file_name, dir;
  GetDestinationPaths("mid_loop_rollback", &full_file_name, &dir);
  ASSERT_TRUE(base::CreateDirectory(dir));
  // Pre-create a regular subdirectory at `title1.html` so the pre-scan passes,
  // `image.jpg` (sorted before `title1.html`) renames first, and renaming
  // `title1.html` fails mid-loop, exercising rollback of `image.jpg`.
  base::FilePath blocking_subdir = dir.AppendASCII("title1.html");
  ASSERT_TRUE(base::CreateDirectory(blocking_subdir));

  ASSERT_NO_FATAL_FAILURE(SavePageAndWait(full_file_name, dir,
                                          SAVE_PAGE_TYPE_AS_COMPLETE_HTML,
                                          download::DownloadItem::CANCELLED));

  EXPECT_FALSE(base::PathExists(full_file_name));
  EXPECT_TRUE(base::DirectoryExists(blocking_subdir));
  EXPECT_FALSE(base::PathExists(dir.AppendASCII("image.jpg")));
}

class SavePackageSymlinkFeatureDisabledBrowserTest
    : public SavePackageBrowserTest {
 public:
  SavePackageSymlinkFeatureDisabledBrowserTest() {
    feature_list_.InitAndDisableFeature(
        download::features::kPreventDownloadSymlinkTraversal);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(SavePackageSymlinkFeatureDisabledBrowserTest,
                       SavePageCompleteHtmlSucceedsWithFeatureDisabled) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/page_with_iframe.html")));

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::FilePath full_file_name, dir;
  GetDestinationPaths("feature_disabled_save", &full_file_name, &dir);

  ASSERT_NO_FATAL_FAILURE(SavePageAndWait(full_file_name, dir,
                                          SAVE_PAGE_TYPE_AS_COMPLETE_HTML,
                                          download::DownloadItem::COMPLETE));

  EXPECT_TRUE(base::PathExists(full_file_name));
  EXPECT_TRUE(base::DirectoryExists(dir));
  EXPECT_TRUE(base::PathExists(dir.AppendASCII("image.jpg")));
  EXPECT_TRUE(base::PathExists(dir.AppendASCII("title1.html")));
}

#if BUILDFLAG(IS_WIN)
IN_PROC_BROWSER_TEST_F(SavePackageBrowserTest,
                       SavePageRejectsResourceDirJunction) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/page_with_iframe.html")));

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir external_dir;
  ASSERT_TRUE(external_dir.CreateUniqueTempDir());
  base::FilePath external_sub_dir =
      external_dir.GetPath().AppendASCII("external_sub");
  ASSERT_TRUE(base::CreateDirectory(external_sub_dir));

  base::FilePath full_file_name, dir;
  GetDestinationPaths("junction_complete", &full_file_name, &dir);
  ASSERT_TRUE(base::CreateDirectory(dir));
  std::optional<base::test::FilePathReparsePoint> reparse_point =
      base::test::FilePathReparsePoint::Create(dir, external_sub_dir);
  ASSERT_TRUE(reparse_point.has_value());

  ASSERT_NO_FATAL_FAILURE(SavePageAndWait(full_file_name, dir,
                                          SAVE_PAGE_TYPE_AS_COMPLETE_HTML,
                                          download::DownloadItem::CANCELLED));

  EXPECT_TRUE(base::IsDirectoryEmpty(external_sub_dir));
  EXPECT_FALSE(base::PathExists(full_file_name));
}

IN_PROC_BROWSER_TEST_F(SavePackageBrowserTest,
                       SavePageRejectsDestinationSymlinkWin) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/page_with_iframe.html")));

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir external_dir;
  ASSERT_TRUE(external_dir.CreateUniqueTempDir());
  base::FilePath victim_file =
      external_dir.GetPath().AppendASCII("win_victim.txt");
  ASSERT_TRUE(base::WriteFile(victim_file, "victim_content"));

  base::FilePath full_file_name, dir;
  GetDestinationPaths("win_dest_link", &full_file_name, &dir);
  if (!::CreateSymbolicLinkW(full_file_name.value().c_str(),
                             victim_file.value().c_str(),
                             SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
    const DWORD err = ::GetLastError();
    if (err == ERROR_PRIVILEGE_NOT_HELD) {
      GTEST_SKIP() << "Creating symlinks requires elevated privileges or "
                      "Developer Mode on Windows.";
    }
    FAIL() << "CreateSymbolicLinkW failed with error " << err;
  }

  ASSERT_NO_FATAL_FAILURE(SavePageAndWait(full_file_name, dir,
                                          SAVE_PAGE_TYPE_AS_COMPLETE_HTML,
                                          download::DownloadItem::CANCELLED));

  EXPECT_FALSE(base::PathExists(dir));
  std::string content;
  ASSERT_TRUE(base::ReadFileToString(victim_file, &content));
  EXPECT_EQ("victim_content", content);
}
#endif  // BUILDFLAG(IS_WIN)

class SavePackageSitePerProcessBrowserTest : public ContentBrowserTest {
 public:
  SavePackageSitePerProcessBrowserTest() = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ContentBrowserTest::SetUpCommandLine(command_line);
    IsolateAllSitesForTesting(command_line);
  }

  void SetUpOnMainThread() override {
    ContentBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
  }

 protected:
  WebContentsImpl* web_contents() {
    return static_cast<WebContentsImpl*>(shell()->web_contents());
  }

  RenderFrameHostImpl* current_frame_host(FrameTreeNode* ftn) {
    return ftn->current_frame_host();
  }
};

IN_PROC_BROWSER_TEST_F(SavePackageSitePerProcessBrowserTest,
                       IgnoreSubresourceAfterContainerNavigation) {
  GURL main_url(
      embedded_test_server()->GetURL("a.com", "/page_with_iframe.html"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  FrameTreeNode* root = web_contents()->GetPrimaryFrameTree().root();
  ASSERT_EQ(1u, root->child_count());
  FrameTreeNode* child = root->child_at(0);

  auto save_package =
      base::WrapRefCounted(new SavePackage(web_contents()->GetPrimaryPage()));

  GlobalRenderFrameHostId child_rfh_id =
      current_frame_host(child)->GetGlobalId();
  GURL resource_url(
      embedded_test_server()->GetURL("b.com", "/isolated/secret.txt"));

  save_package->wait_state_ = SavePackage::WaitState::RESOURCES_LIST;
  save_package->number_of_frames_pending_response_ = 2;
  std::vector<GURL> resources = {resource_url};
  save_package->SavableResourceLinksResponse(
      current_frame_host(child), resources, blink::mojom::Referrer::New(),
      std::vector<blink::mojom::SavableSubframePtr>());
  save_package->all_save_items_count_ = 1;

  ASSERT_EQ(1u, save_package->waiting_item_queue_.size());
  SaveItem* queued_item = save_package->waiting_item_queue_.front().get();
  EXPECT_EQ(child_rfh_id, queued_item->requester_frame_host_id());

  GURL cross_site_url(embedded_test_server()->GetURL("c.com", "/title1.html"));
  EXPECT_TRUE(
      NavigateToURLFromRenderer(current_frame_host(child), cross_site_url));
  EXPECT_NE(child_rfh_id, current_frame_host(child)->GetGlobalId());

  save_package->SaveNextFile(/*process_all_remaining_items=*/false);

  EXPECT_TRUE(save_package->waiting_item_queue_.empty());
  EXPECT_TRUE(save_package->in_progress_items_.empty());
  EXPECT_EQ(1u, save_package->saved_failed_items_.size());
}

IN_PROC_BROWSER_TEST_F(SavePackageSitePerProcessBrowserTest,
                       IgnoreSubframeAfterNavigation) {
  GURL main_url(
      embedded_test_server()->GetURL("a.com", "/page_with_iframe.html"));
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  FrameTreeNode* root = web_contents()->GetPrimaryFrameTree().root();
  ASSERT_EQ(1u, root->child_count());
  FrameTreeNode* child = root->child_at(0);

  auto save_package =
      base::WrapRefCounted(new SavePackage(web_contents()->GetPrimaryPage()));

  GlobalRenderFrameHostId original_child_rfh_id =
      current_frame_host(child)->GetGlobalId();

  save_package->EnqueueFrame(original_child_rfh_id, root->frame_tree_node_id(),
                             child->frame_tree_node_id(), child->current_url());
  save_package->all_save_items_count_ = 1;
  EXPECT_EQ(1u, save_package->waiting_item_queue_.size());

  GURL cross_site_url(embedded_test_server()->GetURL("c.com", "/title1.html"));
  EXPECT_TRUE(
      NavigateToURLFromRenderer(current_frame_host(child), cross_site_url));
  EXPECT_NE(original_child_rfh_id, current_frame_host(child)->GetGlobalId());

  save_package->wait_state_ = SavePackage::WaitState::HTML_DATA;
  save_package->GetSerializedHtmlWithLocalLinks();

  EXPECT_EQ(0, save_package->number_of_frames_pending_response_);
  save_package->all_save_items_count_ =
      save_package->waiting_item_queue_.size();
}

}  // namespace content
