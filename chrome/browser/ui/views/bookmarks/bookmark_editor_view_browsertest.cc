// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/bookmarks/bookmark_editor_view.h"

#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/bookmarks/bookmark_utils_desktop.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "chrome/browser/ui/views/bookmarks/bookmark_test_utils.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/signin/public/base/signin_switches.h"
#include "content/public/test/browser_test.h"
#include "ui/base/mojom/dialog_button.mojom.h"

// Test harness for integration tests using BookmarkEditorView.
class BookmarkEditorViewBrowserTest : public DialogBrowserTest {
 public:
  BookmarkEditorViewBrowserTest() = default;

  BookmarkEditorViewBrowserTest(const BookmarkEditorViewBrowserTest&) = delete;
  BookmarkEditorViewBrowserTest& operator=(
      const BookmarkEditorViewBrowserTest&) = delete;

  // DialogBrowserTest:
  // Shows the dialog for bookmarking all tabs. This shows a BookmarkEditorView
  // dialog, with a tree view, where a user can rename and select a parent
  // folder.
  void ShowUi(const std::string& name) override {
    bookmarks::ShowBookmarkAllTabsDialog(browser());
  }
};

IN_PROC_BROWSER_TEST_F(BookmarkEditorViewBrowserTest, InvokeUi_all_tabs) {
  ShowAndVerifyUi();
}

// Variant used for account bookmarks.
class BookmarkEditorViewBrowserTestWithAccountBookmarks
    : public BookmarkEditorViewBrowserTest {
 public:
  BookmarkEditorViewBrowserTestWithAccountBookmarks() = default;
  BookmarkEditorViewBrowserTestWithAccountBookmarks(
      const BookmarkEditorViewBrowserTestWithAccountBookmarks&) = delete;
  BookmarkEditorViewBrowserTestWithAccountBookmarks& operator=(
      const BookmarkEditorViewBrowserTestWithAccountBookmarks&) = delete;
  ~BookmarkEditorViewBrowserTestWithAccountBookmarks() override = default;

  void SetUpOnMainThread() override {
    DialogBrowserTest::SetUpOnMainThread();
    SignInAndEnableAccountBookmarkNodes(browser()->GetProfile());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      switches::kSyncEnableBookmarksInTransportMode};
};

IN_PROC_BROWSER_TEST_F(BookmarkEditorViewBrowserTestWithAccountBookmarks,
                       InvokeUi_Default) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(BookmarkEditorViewBrowserTestWithAccountBookmarks,
                       InvokeUi_AccountAndLocalNodes) {
  bookmarks::BookmarkModel* const bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmark_model->AddFolder(bookmark_model->bookmark_bar_node(),
                            /*index=*/0, u"Local Folder");
  bookmark_model->AddFolder(bookmark_model->account_bookmark_bar_node(),
                            /*index=*/0, u"Account Folder");

  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(BookmarkEditorViewBrowserTestWithAccountBookmarks,
                       InvokeUi_OnlyAccountNodes) {
  bookmarks::BookmarkModel* const bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmark_model->AddFolder(bookmark_model->account_bookmark_bar_node(),
                            /*index=*/0, u"Account Folder");
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(BookmarkEditorViewBrowserTestWithAccountBookmarks,
                       InvokeUi_OnlyLocalNodes) {
  bookmarks::BookmarkModel* const bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmark_model->AddFolder(bookmark_model->other_node(),
                            /*index=*/0, u"Local Folder");

  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(BookmarkEditorViewBrowserTestWithAccountBookmarks,
                       InvokeUi_OnlyLocalChildren) {
  bookmarks::BookmarkModel* const bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmark_model->AddURL(bookmark_model->other_node(), 0, u"bookmark 2",
                         GURL("http://www.google.com"));
  bookmark_model->AddURL(bookmark_model->bookmark_bar_node(), 0, u"bookmark",
                         GURL("http://www.google.com"));

  ShowAndVerifyUi();
}

class BookmarkEditorViewBrowserTestMoveDialog
    : public BookmarkEditorViewBrowserTest {
 public:
  // DialogBrowserTest:
  // Shows the dialog for moving one or multiple bookmarks. This shows a
  // BookmarkEditorView dialog with a tree view.
  void ShowUi(const std::string& name) override {
    BookmarkEditor::Show(
        browser()->GetWindow()->GetNativeWindow(), browser()->GetProfile(),
        BookmarkEditor::EditDetails::MoveNodes(
            bookmark_model(), std::vector<const bookmarks::BookmarkNode*>(
                                  nodes_.begin(), nodes_.end())),
        BookmarkEditor::SHOW_TREE);
  }

  // InProcessBrowserTest:
  void TearDownOnMainThread() override {
    nodes_.clear();
    BookmarkEditorViewBrowserTest::TearDownOnMainThread();
  }

  void set_nodes(const std::vector<const bookmarks::BookmarkNode*>& nodes) {
    nodes_.assign(nodes.begin(), nodes.end());
  }

  bookmarks::BookmarkModel* bookmark_model() {
    return BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  }

 private:
  std::vector<raw_ptr<const bookmarks::BookmarkNode>> nodes_;
};

IN_PROC_BROWSER_TEST_F(BookmarkEditorViewBrowserTestMoveDialog,
                       InvokeUi_MoveNodes) {
  const std::vector<const bookmarks::BookmarkNode*> nodes(
      {bookmark_model()->AddURL(bookmark_model()->other_node(), 0,
                                u"bookmark 2", GURL("http://www.google.com")),
       bookmark_model()->AddURL(bookmark_model()->other_node(), 0, u"bookmark",
                                GURL("http://www.google.com"))});

  set_nodes(nodes);
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(BookmarkEditorViewBrowserTestMoveDialog,
                       DeleteNodeDuringMoveDialog) {
  bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model());
  raw_ptr<BookmarkEditorView> editor_raw = nullptr;

  std::vector<const bookmarks::BookmarkNode*> nodes(
      {bookmark_model()->AddURL(bookmark_model()->other_node(), 0,
                                u"bookmark 2", GURL("http://www.google.com")),
       bookmark_model()->AddURL(bookmark_model()->other_node(), 0, u"bookmark",
                                GURL("http://www.google.com"))});

  auto editor = std::make_unique<BookmarkEditorView>(
      browser()->GetProfile(),
      BookmarkEditor::EditDetails::MoveNodes(bookmark_model(), nodes),
      BookmarkEditor::SHOW_TREE, base::DoNothing());
  editor_raw = editor.get();
  editor->Show(browser()->GetWindow()->GetNativeWindow());

  // `BookmarkEditorView` is self-deleting.
  editor.release();

  ASSERT_FALSE(editor_raw->GetWidget()->IsClosed());
  bookmark_model()->Remove(
      nodes[0], bookmarks::metrics::BookmarkEditSource::kOther, FROM_HERE);
  EXPECT_TRUE(editor_raw->GetWidget()->IsClosed());
}

IN_PROC_BROWSER_TEST_F(BookmarkEditorViewBrowserTest,
                       DeleteLastBookmarkInHiddenWhenEmptyFolderDuringEdit) {
  bookmarks::BookmarkModel* const bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model);
  const bookmarks::BookmarkNode* const bookmark =
      bookmark_model->AddURL(bookmark_model->mobile_node(), 0,
                             u"mobile bookmark", GURL("http://www.google.com"));
  ASSERT_TRUE(bookmark_model->mobile_node()->IsVisible());

  auto editor = std::make_unique<BookmarkEditorView>(
      browser()->GetProfile(), BookmarkEditor::EditDetails::EditNode(bookmark),
      BookmarkEditor::SHOW_TREE, base::DoNothing());
  raw_ptr<BookmarkEditorView> editor_raw = editor.get();
  editor->Show(browser()->GetWindow()->GetNativeWindow());

  // `BookmarkEditorView` is self-deleting.
  editor.release();

  ASSERT_FALSE(editor_raw->GetWidget()->IsClosed());
  // Removing the last bookmark in `mobile_node()` hides `mobile_node()` right
  // after `BookmarkNodeRemoved()` schedules an async widget close. The closing
  // dialog must ignore the subsequent visibility notification.
  bookmark_model->Remove(
      bookmark, bookmarks::metrics::BookmarkEditSource::kOther, FROM_HERE);
  EXPECT_FALSE(bookmark_model->mobile_node()->IsVisible());
  EXPECT_TRUE(editor_raw->GetWidget()->IsClosed());
}

IN_PROC_BROWSER_TEST_F(BookmarkEditorViewBrowserTestMoveDialog,
                       RemoveAllUserBookmarksClosesMoveDialog) {
  bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model());
  std::vector<const bookmarks::BookmarkNode*> nodes(
      {bookmark_model()->AddURL(bookmark_model()->other_node(), 0,
                                u"bookmark 2", GURL("http://www.google.com")),
       bookmark_model()->AddURL(bookmark_model()->other_node(), 0, u"bookmark",
                                GURL("http://www.google.com"))});

  auto editor = std::make_unique<BookmarkEditorView>(
      browser()->GetProfile(),
      BookmarkEditor::EditDetails::MoveNodes(bookmark_model(), nodes),
      BookmarkEditor::SHOW_TREE, base::DoNothing());
  raw_ptr<BookmarkEditorView> editor_raw = editor.get();
  editor->Show(browser()->GetWindow()->GetNativeWindow());
  editor.release();

  ASSERT_FALSE(editor_raw->GetWidget()->IsClosed());
  bookmark_model()->RemoveAllUserBookmarks(FROM_HERE);
  EXPECT_TRUE(editor_raw->GetWidget()->IsClosed());
  EXPECT_FALSE(editor_raw->IsDialogButtonEnabled(ui::mojom::DialogButton::kOk));
}

IN_PROC_BROWSER_TEST_F(BookmarkEditorViewBrowserTest,
                       RemoveAllUserBookmarksKeepsPermanentParentDialogOpen) {
  bookmarks::BookmarkModel* const bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model);
  bookmark_model->AddURL(bookmark_model->bookmark_bar_node(), 0, u"bookmark",
                         GURL("http://www.google.com"));

  auto editor = std::make_unique<BookmarkEditorView>(
      browser()->GetProfile(),
      BookmarkEditor::EditDetails::AddNodeInFolder(
          bookmark_model->bookmark_bar_node(), 0, GURL("http://www.google.com"),
          u"new bookmark"),
      BookmarkEditor::SHOW_TREE, base::DoNothing());
  BookmarkEditorView* editor_raw = editor.get();
  editor->Show(browser()->GetWindow()->GetNativeWindow());
  editor.release();

  ASSERT_FALSE(editor_raw->GetWidget()->IsClosed());
  bookmark_model->RemoveAllUserBookmarks(FROM_HERE);
  EXPECT_FALSE(editor_raw->GetWidget()->IsClosed());
  editor_raw->GetWidget()->CloseNow();
}
