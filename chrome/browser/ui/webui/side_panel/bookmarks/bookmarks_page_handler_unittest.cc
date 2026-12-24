// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/side_panel/bookmarks/bookmarks_page_handler.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/histogram_base.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/to_string.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/mock_callback.h"
#include "chrome/browser/bookmarks/bookmark_merged_surface_service.h"
#include "chrome/browser/bookmarks/bookmark_merged_surface_service_factory.h"
#include "chrome/browser/bookmarks/bookmark_test_utils.h"
#include "chrome/browser/extensions/api/bookmark_manager_private/bookmark_manager_private_api.h"
#include "chrome/browser/ui/bookmarks/bookmark_stats.h"
#include "chrome/browser/ui/bookmarks/bookmark_utils_desktop.h"
#include "chrome/browser/ui/bookmarks/test_bookmark_navigation_wrapper.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/webui/bookmarks/bookmark_prefs.h"
#include "chrome/browser/ui/webui/side_panel/bookmarks/bookmarks.mojom.h"
#include "chrome/browser/ui/webui/side_panel/bookmarks/bookmarks_side_panel_ui.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/browser/bookmark_node_data.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/bookmarks/managed/managed_bookmark_service.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/bookmarks/test/test_bookmark_client.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/test_web_ui.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/views/widget/any_widget_observer.h"
#include "url/gurl.h"

namespace {

using bookmarks::test::AddNodesFromModelString;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::SizeIs;
using ::testing::UnorderedElementsAre;

// Compares a `side_panel::mojom::BookmarksTreeNodePtr` (arg) with a
// `bookmarks::BookmarkNode` (node) by comparing their `id` and the ids of their
// children recursively.
// Note: the matching node `arg` may contain more children than the expected
// `node` since it could be the representation of a merged node. Therefore we
// only make sure that `node`'s children are a subset of `arg`'s children if
// `arg` actually contains any children.
MATCHER_P(TreeNodeMatchesNode, node, "") {
  const std::string expected_id =
      node->is_folder() ? GetFolderSidePanelIDForTesting(
                              BookmarkParentFolder::FromFolderNode(node))
                        : base::ToString(node->id());

  if (arg->id != expected_id) {
    return false;
  }

  // If the matching node has no children, then expected node shouldn't as well.
  if (!arg->children.has_value() || arg->children->empty()) {
    return node->children().empty();
  }

  // The expected node should have its children contained in the matching node
  // with the same id.
  for (const bookmarks::BookmarkNode* child : node->children()) {
    EXPECT_THAT(arg->children.value(), Contains(TreeNodeMatchesNode(child)))
        << "Some child nodes of '" << node->GetTitle()
        << "' are not contained in the matching node with the same id.";
  }

  return true;
}

MATCHER_P(MatchesNode, node, "") {
  return arg->type() == node->type() && arg->GetTitle() == node->GetTitle() &&
         arg->url() == node->url();
}

class MockBookmarksPage : public side_panel::mojom::BookmarksPage {
 public:
  MockBookmarksPage() = default;
  ~MockBookmarksPage() override = default;

  mojo::PendingRemote<side_panel::mojom::BookmarksPage> BindAndGetRemote() {
    DCHECK(!receiver_.is_bound());
    return receiver_.BindNewPipeAndPassRemote();
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  void Reset() { receiver_.reset(); }

  MOCK_METHOD(void,
              OnBookmarkNodeAdded,
              (side_panel::mojom::BookmarksTreeNodePtr));
  MOCK_METHOD(void, OnBookmarkNodesRemoved, (const std::vector<std::string>&));
  MOCK_METHOD(void,
              OnBookmarkParentFolderChildrenReordered,
              (const std::string&, const std::vector<std::string>&));
  MOCK_METHOD(void,
              OnBookmarkNodeMoved,
              (const std::string&, uint32_t, const std::string&, uint32_t));
  MOCK_METHOD(void,
              OnBookmarkNodeChanged,
              (const std::string&, const std::string&, const std::string&));

 private:
  mojo::Receiver<side_panel::mojom::BookmarksPage> receiver_{this};
};

class TestBookmarkNavigationWrapper : public TestingBookmarkNavigationWrapper {
 public:
  TestBookmarkNavigationWrapper() = default;
  explicit TestBookmarkNavigationWrapper(base::RepeatingClosure on_navigate)
      : on_navigate_(std::move(on_navigate)) {}
  ~TestBookmarkNavigationWrapper() override = default;

  base::WeakPtr<content::NavigationHandle> NavigateTo(
      NavigateParams* params) override {
    TestingBookmarkNavigationWrapper::NavigateTo(params);
    if (on_navigate_) {
      on_navigate_.Run();
    }
    return nullptr;
  }

  void PromptForOpenAll(BrowserWindowInterface* browser,
                        size_t child_count,
                        base::OnceCallback<void(bool)> callback) override {
    prompt_child_count_ = child_count;
    prompt_callback_ = std::move(callback);
  }

  size_t navigate_count() const { return urls().size(); }
  bool has_pending_prompt() const { return !prompt_callback_.is_null(); }
  std::optional<size_t> prompt_child_count() const {
    return prompt_child_count_;
  }

  void ResolvePrompt(bool confirmed) {
    CHECK(prompt_callback_);
    std::move(prompt_callback_).Run(confirmed);
  }

 private:
  base::RepeatingClosure on_navigate_;
  std::optional<size_t> prompt_child_count_;
  base::OnceCallback<void(bool)> prompt_callback_;
};

// Helper class to handle the return value of
// `BookmarksPageHandler::CreateFolder()` through a callback. It resets
// internally after retrieving the results so that it can be used multiple times
// within the same instance.
class CreateFolderFunctionHelper {
 public:
  std::string GetResultWhenReady() {
    if (!result_) {
      run_loop_.Run();
    }

    return ClearAndReturnResult();
  }

  void OnCreateFolderResult(const std::string& result) {
    result_ = result;

    if (run_loop_.running()) {
      run_loop_.Quit();
    }
  }

 private:
  std::string ClearAndReturnResult() {
    CHECK(result_.has_value());
    std::string ret_value = result_.value();
    result_.reset();
    return ret_value;
  }

  std::optional<std::string> result_;
  base::RunLoop run_loop_;
};

class BookmarksPageHandlerTest : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    ON_CALL(mock_browser_window_interface_, GetProfile())
        .WillByDefault(testing::Return(profile()));
    tab_strip_model_delegate_.SetBrowserWindowInterface(
        &mock_browser_window_interface_);
    tab_strip_model_ =
        std::make_unique<TabStripModel>(&tab_strip_model_delegate_, profile());
    ON_CALL(mock_browser_window_interface_, GetTabStripModel())
        .WillByDefault(testing::Return(tab_strip_model_.get()));
    CreateHandler();
    LoadBookmarkModel();
  }

  void TearDown() override {
    if (tab_strip_model_) {
      tab_strip_model_->CloseAllTabs();
    }
    ClearHandler();
    tab_strip_model_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  TestingProfile::TestingFactories GetTestingFactories() const override {
    return {TestingProfile::TestingFactory{
        BookmarkModelFactory::GetInstance(),
        BookmarkModelFactory::GetDefaultFactory()}};
  }

  BookmarksPageHandler* handler() { return handler_.get(); }
  bookmarks::BookmarkModel* model() { return bookmark_model_.get(); }
  bookmarks::ManagedBookmarkService* managed_bookmark_service() {
    return managed_bookmark_service_.get();
  }
  BookmarkMergedSurfaceService* service() { return bookmark_merged_service_; }
  sync_preferences::TestingPrefServiceSyncable* prefs() { return prefs_.get(); }
  testing::NiceMock<MockBookmarksPage>& mock_bookmarks_page() {
    return mock_bookmarks_page_;
  }
  content::WebContents* side_panel_web_contents() {
    return fake_side_panel_web_contents_.get();
  }
  TabStripModel* tab_strip_model() { return tab_strip_model_.get(); }
  testing::NiceMock<MockBrowserWindowInterface>&
  mock_browser_window_interface() {
    return mock_browser_window_interface_;
  }

  enum class ManagedBookmarkMode {
    kWithManagedNode,
    kWithoutManagedNode,
    kNoManagedService,
  };

  void CreateHandler(int managed_bookmarks_count = 0,
                     ManagedBookmarkMode managed_mode =
                         ManagedBookmarkMode::kWithManagedNode) {
    CHECK(!handler_);

    prefs_ = std::make_unique<sync_preferences::TestingPrefServiceSyncable>();

    std::unique_ptr<bookmarks::TestBookmarkClient> bookmark_client;
    switch (managed_mode) {
      case ManagedBookmarkMode::kWithManagedNode:
        managed_bookmark_service_ =
            CreateManagedBookmarkService(prefs_.get(), managed_bookmarks_count);
        bookmark_client =
            std::make_unique<TestBookmarkClientWithManagedService>(
                managed_bookmark_service_.get());
        break;
      case ManagedBookmarkMode::kWithoutManagedNode:
        CHECK_EQ(managed_bookmarks_count, 0);
        managed_bookmark_service_ = CreateManagedBookmarkService(
            prefs_.get(), /*managed_bookmarks_size=*/0);
        bookmark_client = std::make_unique<bookmarks::TestBookmarkClient>();
        break;
      case ManagedBookmarkMode::kNoManagedService:
        CHECK_EQ(managed_bookmarks_count, 0);
        bookmark_client = std::make_unique<bookmarks::TestBookmarkClient>();
        break;
    }
    bookmark_model_ =
        std::make_unique<bookmarks::BookmarkModel>(std::move(bookmark_client));

    auto bookmark_merged_service =
        std::make_unique<BookmarkMergedSurfaceService>(
            bookmark_model_.get(), managed_bookmark_service_.get());
    bookmark_merged_service_ = bookmark_merged_service.get();

    BookmarkMergedSurfaceServiceFactory::GetInstance()->SetTestingFactory(
        profile(), base::BindRepeating(
                       [](BookmarkMergedSurfaceService* service,
                          content::BrowserContext* context)
                           -> std::unique_ptr<KeyedService> {
                         return base::WrapUnique(service);
                       },
                       bookmark_merged_service.release()));

    // This is not the actual side panel web contents, but random contents
    // created in order to attach them to the `bookmarks_ui_`.
    fake_side_panel_web_contents_ =
        content::WebContentsTester::CreateTestWebContents(
            profile(), content::SiteInstance::Create(profile()));
    web_ui_.set_web_contents(fake_side_panel_web_contents_.get());
    webui::SetBrowserWindowInterface(fake_side_panel_web_contents_.get(),
                                     &mock_browser_window_interface_);

    bookmarks_ui_ = std::make_unique<BookmarksSidePanelUI>(&web_ui_);

    extensions::BookmarkManagerPrivateDragEventRouter::CreateForWebContents(
        fake_side_panel_web_contents_.get());

    handler_ = std::make_unique<BookmarksPageHandler>(
        mojo::PendingReceiver<side_panel::mojom::BookmarksPageHandler>(),
        mock_bookmarks_page_.BindAndGetRemote(),
        /*bookmarks_ui=*/bookmarks_ui_.get(), &web_ui_);
  }

  void LoadBookmarkModel() {
    bookmark_model_->LoadEmptyForTest();
    bookmark_merged_service_->LoadForTesting({});
  }

  void ClearHandler() {
    handler_.reset();
    mock_bookmarks_page_.Reset();
    bookmarks_ui_.reset();
    web_ui_.set_web_contents(nullptr);
    fake_side_panel_web_contents_.reset();
    bookmark_merged_service_ = nullptr;
    BookmarkMergedSurfaceServiceFactory::GetInstance()->SetTestingFactory(
        profile(), {});
    bookmark_model_.reset();
    managed_bookmark_service_.reset();
    prefs_.reset();
  }

  int64_t GetBookmarkIdFromString(const std::string& string_id) {
    int64_t bookmark_id;
    CHECK(base::StringToInt64(string_id, &bookmark_id));
    return bookmark_id;
  }

  void PrepareDragData(
      const std::vector<const bookmarks::BookmarkNode*>& nodes) {
    bookmarks::BookmarkNodeData data;
    for (const bookmarks::BookmarkNode* node : nodes) {
      data.elements.emplace_back(node);
    }
    data.SetOriginatingProfilePath(profile()->GetPath());
    extensions::BookmarkManagerPrivateDragEventRouter::FromWebContents(
        fake_side_panel_web_contents_.get())
        ->OnDrop(data);
  }

  void DropBookmarks(const std::string& folder_id) {
    base::MockCallback<BookmarksPageHandler::DropBookmarksCallback>
        mock_callback;
    EXPECT_CALL(mock_callback, Run());
    handler_->DropBookmarks(folder_id, mock_callback.Get());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      switches::kSyncEnableBookmarksInTransportMode};

  const tabs::TabModel::PreventFeatureInitializationForTesting
      prevent_tab_features_;
  TestTabStripModelDelegate tab_strip_model_delegate_;
  std::unique_ptr<TabStripModel> tab_strip_model_;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window_interface_;

  std::unique_ptr<sync_preferences::TestingPrefServiceSyncable> prefs_;

  std::unique_ptr<bookmarks::ManagedBookmarkService> managed_bookmark_service_;
  std::unique_ptr<bookmarks::BookmarkModel> bookmark_model_;
  raw_ptr<BookmarkMergedSurfaceService> bookmark_merged_service_;
  std::unique_ptr<BookmarksSidePanelUI> bookmarks_ui_;
  std::unique_ptr<content::WebContents> fake_side_panel_web_contents_;
  content::TestWebUI web_ui_;

  testing::NiceMock<MockBookmarksPage> mock_bookmarks_page_;

  std::unique_ptr<BookmarksPageHandler> handler_;
};

TEST_F(BookmarksPageHandlerTest, SetSortOrder) {
  auto sort_order = side_panel::mojom::SortOrder::kOldest;
  handler()->SetSortOrder(sort_order);
  PrefService* pref_service = profile()->GetPrefs();
  ASSERT_EQ(
      pref_service->GetInteger(bookmarks_webui::prefs::kBookmarksSortOrder),
      static_cast<int>(sort_order));
}

TEST_F(BookmarksPageHandlerTest, SetViewType) {
  auto view_type = side_panel::mojom::ViewType::kExpanded;
  handler()->SetViewType(view_type);
  PrefService* pref_service = profile()->GetPrefs();
  ASSERT_EQ(
      pref_service->GetInteger(bookmarks_webui::prefs::kBookmarksViewType),
      static_cast<int>(view_type));
}

TEST_F(BookmarksPageHandlerTest, GetAllBookmarksOnBookmarkModelLoaded) {
  // Reset the handler so that the model is not already loaded. Load it
  // explicitly late.
  ClearHandler();
  CreateHandler();

  base::MockCallback<BookmarksPageHandler::GetAllBookmarksCallback>
      mock_callback;

  EXPECT_CALL(mock_callback, Run(testing::_)).Times(0);
  handler()->GetAllBookmarks(mock_callback.Get());

  testing::Mock::VerifyAndClearExpectations(&mock_callback);

  EXPECT_CALL(mock_callback, Run(testing::_)).Times(1);
  LoadBookmarkModel();
}

TEST_F(BookmarksPageHandlerTest,
       GetAllBookmarksContentWithEmptyPermanentNodes) {
  const bookmarks::BookmarkNode* bookmark_bar = model()->bookmark_bar_node();
  const bookmarks::BookmarkNode* other_node = model()->other_node();
  const bookmarks::BookmarkNode* mobile_node = model()->mobile_node();
  const bookmarks::BookmarkNode* managed_node =
      managed_bookmark_service()->managed_node();

  base::MockCallback<BookmarksPageHandler::GetAllBookmarksCallback>
      mock_callback;
  EXPECT_CALL(mock_callback, Run(testing::_))
      .WillOnce([&](const std::vector<side_panel::mojom::BookmarksTreeNodePtr>&
                        nodes) {
        // Total count: 4 - `BookmarkBar` + `Other` + `Mobile` + `Managed` (even
        // if empty, so later synced or policy-loaded bookmarks find their
        // parent in the WebUI).
        EXPECT_THAT(nodes, SizeIs(4));
        ASSERT_TRUE(bookmark_bar->children().empty());
        EXPECT_THAT(nodes, Contains(TreeNodeMatchesNode(bookmark_bar)));
        ASSERT_TRUE(other_node->children().empty());
        EXPECT_THAT(nodes, Contains(TreeNodeMatchesNode(other_node)));
        ASSERT_TRUE(mobile_node->children().empty());
        EXPECT_THAT(nodes, Contains(TreeNodeMatchesNode(mobile_node)));
        ASSERT_TRUE(managed_node->children().empty());
        EXPECT_THAT(nodes, Contains(TreeNodeMatchesNode(managed_node)));
      });
  handler()->GetAllBookmarks(mock_callback.Get());
}

TEST_F(BookmarksPageHandlerTest,
       MobileBookmarkSyncedAfterEmptyInitialLoadHasSentParent) {
  std::string sent_mobile_folder_id;
  base::MockCallback<BookmarksPageHandler::GetAllBookmarksCallback>
      mock_callback;
  EXPECT_CALL(mock_callback, Run(testing::_))
      .WillOnce([&](const std::vector<side_panel::mojom::BookmarksTreeNodePtr>&
                        nodes) {
        for (const auto& node : nodes) {
          if (node->id == kSidePanelMobileBookmarksID) {
            sent_mobile_folder_id = node->id;
          }
        }
      });
  handler()->GetAllBookmarks(mock_callback.Get());
  ASSERT_EQ(kSidePanelMobileBookmarksID, sent_mobile_folder_id);

  model()->CreateAccountPermanentFolders();
  EXPECT_CALL(mock_bookmarks_page(), OnBookmarkNodeAdded(testing::_))
      .WillOnce([&](side_panel::mojom::BookmarksTreeNodePtr mojo_node) {
        EXPECT_EQ(sent_mobile_folder_id, mojo_node->parent_id);
      });
  AddNodesFromModelString(model(), model()->account_mobile_node(), "m1 ");
  mock_bookmarks_page().FlushForTesting();
}

TEST_F(BookmarksPageHandlerTest,
       ManagedBookmarkLoadedAfterEmptyInitialLoadHasSentParent) {
  std::string sent_managed_folder_id;
  base::MockCallback<BookmarksPageHandler::GetAllBookmarksCallback>
      mock_callback;
  EXPECT_CALL(mock_callback, Run(testing::_))
      .WillOnce([&](const std::vector<side_panel::mojom::BookmarksTreeNodePtr>&
                        nodes) {
        for (const auto& node : nodes) {
          if (node->id == kSidePanelManagedBookmarksID) {
            sent_managed_folder_id = node->id;
          }
        }
      });
  handler()->GetAllBookmarks(mock_callback.Get());
  ASSERT_EQ(kSidePanelManagedBookmarksID, sent_managed_folder_id);

  EXPECT_CALL(mock_bookmarks_page(),
              OnBookmarkNodeChanged(kSidePanelManagedBookmarksID,
                                    "Enterprise Bookmarks", ""));
  prefs()->SetString(bookmarks::prefs::kManagedBookmarksFolderName,
                     "Enterprise Bookmarks");
  mock_bookmarks_page().FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&mock_bookmarks_page());

  EXPECT_CALL(mock_bookmarks_page(), OnBookmarkNodeAdded(testing::_))
      .WillOnce([&](side_panel::mojom::BookmarksTreeNodePtr mojo_node) {
        EXPECT_EQ(sent_managed_folder_id, mojo_node->parent_id);
      });
  base::ListValue managed_list;
  managed_list.Append(
      base::DictValue().Set("name", "Managed").Set("url", "https://foo.com/"));
  prefs()->SetManagedPref(bookmarks::prefs::kManagedBookmarks,
                          std::move(managed_list));
  mock_bookmarks_page().FlushForTesting();
}

TEST_F(BookmarksPageHandlerTest, ManagedFolderAndNodesCannotBeModified) {
  ClearHandler();
  CreateHandler(/*managed_bookmarks_count=*/1);
  LoadBookmarkModel();

  const bookmarks::BookmarkNode* managed_node =
      managed_bookmark_service()->managed_node();
  ASSERT_EQ(1u, managed_node->children().size());
  const bookmarks::BookmarkNode* managed_child = managed_node->children()[0];
  const std::u16string original_title = managed_child->GetTitle();

  base::MockCallback<BookmarksPageHandler::CreateFolderCallback>
      create_callback;
  EXPECT_CALL(create_callback, Run(""));
  handler()->CreateFolder(kSidePanelManagedBookmarksID, "Blocked",
                          create_callback.Get());
  testing::Mock::VerifyAndClearExpectations(&create_callback);

  EXPECT_CALL(create_callback, Run(""));
  handler()->CreateFolder(base::ToString(managed_child->id()), "Blocked",
                          create_callback.Get());
  EXPECT_EQ(1u, managed_node->children().size());

  handler()->BookmarkCurrentTabInFolder(kSidePanelManagedBookmarksID);
  EXPECT_EQ(1u, managed_node->children().size());

  handler()->RenameBookmark(managed_child->id(), "Renamed");
  EXPECT_EQ(original_title, managed_child->GetTitle());

  base::MockCallback<BookmarksPageHandler::RemoveBookmarksCallback>
      remove_callback;
  EXPECT_CALL(remove_callback, Run());
  handler()->RemoveBookmarks({managed_child->id()}, remove_callback.Get());
  EXPECT_EQ(1u, managed_node->children().size());
}

TEST_F(BookmarksPageHandlerTest, GetAllBookmarksContentWithAllNodes) {
  // Clears the handler to recreate it with the managed bookmarks.
  ClearHandler();
  CreateHandler(/*managed_bookmarks_count=*/10);
  LoadBookmarkModel();

  const bookmarks::BookmarkNode* bookmark_bar = model()->bookmark_bar_node();
  AddNodesFromModelString(model(), bookmark_bar, "1 2 ");
  const bookmarks::BookmarkNode* other_node = model()->other_node();
  AddNodesFromModelString(model(), other_node, "3 f1:[ 4 5 ]");

  const bookmarks::BookmarkNode* mobile_node = model()->mobile_node();
  AddNodesFromModelString(model(), mobile_node, "6 f2:[ 7 8 ]");

  const bookmarks::BookmarkNode* managed_node =
      managed_bookmark_service()->managed_node();

  base::MockCallback<BookmarksPageHandler::GetAllBookmarksCallback>
      mock_callback;
  EXPECT_CALL(mock_callback, Run(testing::_))
      .WillOnce([&](const std::vector<side_panel::mojom::BookmarksTreeNodePtr>&
                        nodes) {
        // Total count: 4 - BookmarkBar + Other node + Mobile node + Managed.
        EXPECT_THAT(nodes, SizeIs(4));
        EXPECT_THAT(nodes, Contains(TreeNodeMatchesNode(bookmark_bar)));
        EXPECT_THAT(nodes, Contains(TreeNodeMatchesNode(other_node)));
        EXPECT_THAT(nodes, Contains(TreeNodeMatchesNode(mobile_node)));
        EXPECT_THAT(nodes, Contains(TreeNodeMatchesNode(managed_node)));
      });
  handler()->GetAllBookmarks(mock_callback.Get());
}

TEST_F(BookmarksPageHandlerTest, GetAllBookmarksContentWithAccountNodes) {
  model()->CreateAccountPermanentFolders();

  const bookmarks::BookmarkNode* bookmark_bar = model()->bookmark_bar_node();
  AddNodesFromModelString(model(), bookmark_bar, "1 2 ");

  const bookmarks::BookmarkNode* account_bookmark_bar =
      model()->account_bookmark_bar_node();
  AddNodesFromModelString(model(), account_bookmark_bar, "a1 a2 ");

  const bookmarks::BookmarkNode* other_node = model()->other_node();
  AddNodesFromModelString(model(), other_node, "3 4 ");

  const bookmarks::BookmarkNode* account_other_node =
      model()->account_other_node();
  AddNodesFromModelString(model(), account_other_node, "a3 a4 ");

  const bookmarks::BookmarkNode* account_mobile_node =
      model()->account_mobile_node();
  AddNodesFromModelString(model(), account_mobile_node, "a5 ");
  const bookmarks::BookmarkNode* mobile_node = model()->mobile_node();
  const bookmarks::BookmarkNode* managed_node =
      managed_bookmark_service()->managed_node();

  base::MockCallback<BookmarksPageHandler::GetAllBookmarksCallback>
      mock_callback;
  EXPECT_CALL(mock_callback, Run(testing::_))
      .WillOnce([&](const std::vector<side_panel::mojom::BookmarksTreeNodePtr>&
                        nodes) {
        // Total count: 4 - `BookmarkBar` (Merged) + `Other` (Merged) + `Mobile`
        // + `Managed`.
        EXPECT_THAT(nodes, SizeIs(4));
        // Both `bookmark_bar` and `account_bookmark_bar` are merged into one.
        EXPECT_THAT(nodes, Contains(TreeNodeMatchesNode(bookmark_bar)));
        EXPECT_THAT(nodes, Contains(TreeNodeMatchesNode(account_bookmark_bar)));
        // Both `other_node` and `account_other_node` are merged into one.
        EXPECT_THAT(nodes, Contains(TreeNodeMatchesNode(other_node)));
        EXPECT_THAT(nodes, Contains(TreeNodeMatchesNode(account_other_node)));
        // Both `mobile_node` and `account_mobile_node` are merged into one.
        // Even if `mobile_node` is empty, it is still represented since there
        // are at least one total mobile node.
        EXPECT_THAT(nodes, Contains(TreeNodeMatchesNode(account_mobile_node)));
        ASSERT_TRUE(mobile_node->children().empty());
        EXPECT_THAT(nodes, Contains(TreeNodeMatchesNode(mobile_node)));
        EXPECT_THAT(nodes, Contains(TreeNodeMatchesNode(managed_node)));
      });
  handler()->GetAllBookmarks(mock_callback.Get());
}

TEST_F(BookmarksPageHandlerTest, OnBookmarkNodeAdded) {
  // Make sure that nodes added directly to the bookmark_bar folder have the
  // correct parent id computed for the side panel.
  EXPECT_CALL(mock_bookmarks_page(), OnBookmarkNodeAdded(testing::_))
      .Times(3)
      .WillRepeatedly([&](side_panel::mojom::BookmarksTreeNodePtr mojo_node) {
        EXPECT_EQ(kSidePanelBookmarkBarID, mojo_node->parent_id);
      });
  AddNodesFromModelString(model(), model()->bookmark_bar_node(), "1 2 3 ");
  mock_bookmarks_page().FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&mock_bookmarks_page());

  // When adding a folder, only the folder should have this side panel id as the
  // parent id, sub elements should just have the new folder as parent id.
  EXPECT_CALL(mock_bookmarks_page(), OnBookmarkNodeAdded(testing::_))
      .Times(3)
      .WillRepeatedly([&](side_panel::mojom::BookmarksTreeNodePtr mojo_node) {
        if (mojo_node->url.has_value()) {
          EXPECT_NE(kSidePanelBookmarkBarID, mojo_node->parent_id);
        } else {
          // Folder but should not have children as it will be sent with
          // separate notification.
          EXPECT_FALSE(mojo_node->children.has_value());
          EXPECT_EQ(kSidePanelBookmarkBarID, mojo_node->parent_id);
        }
      });
  AddNodesFromModelString(model(), model()->bookmark_bar_node(), "f1:[ 4 5 ]");
  mock_bookmarks_page().FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&mock_bookmarks_page());

  model()->CreateAccountPermanentFolders();
  // Permanent nodes do not trigger a notification.
  EXPECT_CALL(mock_bookmarks_page(), OnBookmarkNodeAdded(testing::_)).Times(0);
  mock_bookmarks_page().FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&mock_bookmarks_page());

  // Adding direct children to the account node should also have the side panel
  // bookmark bar id as their parent id.
  EXPECT_CALL(mock_bookmarks_page(), OnBookmarkNodeAdded(testing::_))
      .Times(2)
      .WillRepeatedly([&](side_panel::mojom::BookmarksTreeNodePtr mojo_node) {
        EXPECT_EQ(kSidePanelBookmarkBarID, mojo_node->parent_id);
      });
  AddNodesFromModelString(model(), model()->account_bookmark_bar_node(),
                          "a1 a2 ");
  mock_bookmarks_page().FlushForTesting();
}

TEST_F(BookmarksPageHandlerTest, OnBookmarkNodesRemoved) {
  model()->CreateAccountPermanentFolders();

  const bookmarks::BookmarkNode* other_node = model()->other_node();
  const bookmarks::BookmarkNode* account_other_node =
      model()->account_other_node();

  AddNodesFromModelString(model(), other_node, "1 2:[ 3 ]");
  AddNodesFromModelString(model(), account_other_node, "4 5 6 ");

  const bookmarks::BookmarkNode* folder_in_other = other_node->children()[1];
  ASSERT_TRUE(folder_in_other->is_folder());

  // Only folder id expected; without its children ids.
  EXPECT_CALL(mock_bookmarks_page(),
              OnBookmarkNodesRemoved(
                  UnorderedElementsAre(base::ToString(folder_in_other->id()))));
  model()->Remove(folder_in_other,
                  bookmarks::metrics::BookmarkEditSource::kOther, FROM_HERE);
  mock_bookmarks_page().FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&mock_bookmarks_page());

  const bookmarks::BookmarkNode* first_account_node =
      account_other_node->children()[1];
  ASSERT_TRUE(first_account_node->is_url());

  EXPECT_CALL(mock_bookmarks_page(),
              OnBookmarkNodesRemoved(UnorderedElementsAre(
                  base::ToString(first_account_node->id()))));
  model()->Remove(first_account_node,
                  bookmarks::metrics::BookmarkEditSource::kOther, FROM_HERE);
  mock_bookmarks_page().FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&mock_bookmarks_page());

  // 2 remaining nodes in `account_other_node`.
  EXPECT_CALL(mock_bookmarks_page(),
              OnBookmarkNodesRemoved(UnorderedElementsAre(
                  base::ToString(account_other_node->children()[0]->id()),
                  base::ToString(account_other_node->children()[1]->id()))));
  model()->RemoveAccountPermanentFolders();
  mock_bookmarks_page().FlushForTesting();
}

TEST_F(BookmarksPageHandlerTest,
       OnBookmarkParentFolderChildrenReorderedFromLocalNode) {
  model()->CreateAccountPermanentFolders();

  const bookmarks::BookmarkNode* other_node = model()->other_node();
  const bookmarks::BookmarkNode* account_other_node =
      model()->account_other_node();

  AddNodesFromModelString(model(), other_node, "2 1:[ 3 ]");
  std::string first_other_node_id =
      base::ToString(other_node->children()[0]->id());
  std::string second_other_node_id =
      base::ToString(other_node->children()[1]->id());
  AddNodesFromModelString(model(), account_other_node, "5 4 ");
  std::string first_account_other_node_id =
      base::ToString(account_other_node->children()[0]->id());
  std::string second_account_other_node_id =
      base::ToString(account_other_node->children()[1]->id());

  // All merged nodes are part of the notification, but only local nodes are
  // reorderd.
  EXPECT_CALL(
      mock_bookmarks_page(),
      OnBookmarkParentFolderChildrenReordered(
          kSidePanelOtherBookmarksID,
          ElementsAre(first_account_other_node_id, second_account_other_node_id,
                      second_other_node_id, first_other_node_id)));
  // Sort local nodes.
  model()->SortChildren(other_node);
  mock_bookmarks_page().FlushForTesting();
}

TEST_F(BookmarksPageHandlerTest,
       OnBookmarkParentFolderChildrenReorderedFromAccountNode) {
  model()->CreateAccountPermanentFolders();

  const bookmarks::BookmarkNode* other_node = model()->other_node();
  const bookmarks::BookmarkNode* account_other_node =
      model()->account_other_node();

  AddNodesFromModelString(model(), other_node, "2 1:[ 3 ]");
  std::string first_other_node_id =
      base::ToString(other_node->children()[0]->id());
  std::string second_other_node_id =
      base::ToString(other_node->children()[1]->id());
  AddNodesFromModelString(model(), account_other_node, "5 4 ");
  std::string first_account_other_node_id =
      base::ToString(account_other_node->children()[0]->id());
  std::string second_account_other_node_id =
      base::ToString(account_other_node->children()[1]->id());

  // All merged nodes are part of the notification, but only account nodes are
  // reorderd.
  EXPECT_CALL(
      mock_bookmarks_page(),
      OnBookmarkParentFolderChildrenReordered(
          kSidePanelOtherBookmarksID,
          ElementsAre(second_account_other_node_id, first_account_other_node_id,
                      first_other_node_id, second_other_node_id)));
  // Sort account nodes.
  model()->SortChildren(account_other_node);
  mock_bookmarks_page().FlushForTesting();
}

TEST_F(BookmarksPageHandlerTest, OnBookmarkNodeMoved) {
  model()->CreateAccountPermanentFolders();

  const bookmarks::BookmarkNode* other_node = model()->other_node();
  const bookmarks::BookmarkNode* account_bookmark_bar_node =
      model()->account_bookmark_bar_node();

  AddNodesFromModelString(model(), other_node, "2 1:[ 3 ]");
  const bookmarks::BookmarkNode* node_to_move = other_node->children()[0];
  AddNodesFromModelString(model(), account_bookmark_bar_node, "5 4 ");

  EXPECT_CALL(mock_bookmarks_page(),
              OnBookmarkNodeMoved(kSidePanelOtherBookmarksID, testing::_,
                                  kSidePanelBookmarkBarID, testing::_));

  model()->Move(node_to_move, account_bookmark_bar_node, 0);
  mock_bookmarks_page().FlushForTesting();
}

TEST_F(BookmarksPageHandlerTest, BookmarkCurrentTabInFolder) {
  // Adds tab content that will be used to be bookmarked.
  std::unique_ptr<content::WebContents> tab_contents =
      content::WebContentsTester::CreateTestWebContents(
          profile(), content::SiteInstance::Create(profile()));
  content::WebContentsTester::For(tab_contents.get())
      ->NavigateAndCommit(GURL("http://www.google.com/"));
  tab_strip_model()->AppendWebContents(std::move(tab_contents),
                                       /*foreground=*/true);

  const bookmarks::BookmarkNode* other_node = model()->other_node();
  ASSERT_TRUE(other_node->children().empty());

  // Using side panel id, merged node between local and account nodes.
  handler()->BookmarkCurrentTabInFolder(kSidePanelOtherBookmarksID);
  // Without account nodes, the local node is the default one for merged nodes.
  EXPECT_EQ(1u, other_node->children().size());

  // Initiates the account nodes.
  model()->CreateAccountPermanentFolders();
  const bookmarks::BookmarkNode* account_other_node =
      model()->account_other_node();
  ASSERT_TRUE(account_other_node->children().empty());

  // Account node is now the default one.
  handler()->BookmarkCurrentTabInFolder(kSidePanelOtherBookmarksID);
  EXPECT_EQ(1u, account_other_node->children().size());
  EXPECT_EQ(1u, other_node->children().size());

  // Creating a non merged folder.
  const bookmarks::BookmarkNode* new_folder =
      model()->AddFolder(other_node, 0, u"New Local Folder");
  ASSERT_TRUE(new_folder->children().empty());
  ASSERT_EQ(2u, other_node->children().size());
  // A non meregd folder is directly given as input and impacted.
  handler()->BookmarkCurrentTabInFolder(base::ToString(new_folder->id()));
  EXPECT_EQ(1u, new_folder->children().size());
  EXPECT_EQ(1u, account_other_node->children().size());
  EXPECT_EQ(2u, other_node->children().size());
}

TEST_F(BookmarksPageHandlerTest, CreateFolder) {
  CreateFolderFunctionHelper helper;
  const std::string folder_title = "new_folder_title";

  const bookmarks::BookmarkNode* other_node = model()->other_node();
  ASSERT_TRUE(other_node->children().empty());

  // Using side panel id, merged node between local and account nodes.
  handler()->CreateFolder(
      kSidePanelOtherBookmarksID, folder_title,
      base::BindOnce(&CreateFolderFunctionHelper::OnCreateFolderResult,
                     base::Unretained(&helper)));
  std::string added_local_folder_id = helper.GetResultWhenReady();
  // Without account nodes, the local node is the default one for merged nodes.
  ASSERT_EQ(1u, other_node->children().size());
  EXPECT_EQ(GetBookmarkIdFromString(added_local_folder_id),
            other_node->children()[0]->id());

  // Initiates the account nodes.
  model()->CreateAccountPermanentFolders();
  const bookmarks::BookmarkNode* account_other_node =
      model()->account_other_node();
  ASSERT_TRUE(account_other_node->children().empty());
  // Account node is now the default one.
  handler()->CreateFolder(
      kSidePanelOtherBookmarksID, folder_title,
      base::BindOnce(&CreateFolderFunctionHelper::OnCreateFolderResult,
                     base::Unretained(&helper)));
  std::string added_account_folder_id = helper.GetResultWhenReady();
  ASSERT_EQ(1u, account_other_node->children().size());
  EXPECT_EQ(GetBookmarkIdFromString(added_account_folder_id),
            account_other_node->children()[0]->id());
  EXPECT_EQ(1u, other_node->children().size());

  // Creating a non merged folder.
  const bookmarks::BookmarkNode* new_folder =
      model()->AddFolder(other_node, 0, u"New Local Folder");
  ASSERT_TRUE(new_folder->children().empty());
  ASSERT_EQ(2u, other_node->children().size());
  // A non meregd folder is directly given as input and impacted.
  handler()->CreateFolder(
      base::ToString(new_folder->id()), folder_title,
      base::BindOnce(&CreateFolderFunctionHelper::OnCreateFolderResult,
                     base::Unretained(&helper)));
  std::string added_regular_folder_id = helper.GetResultWhenReady();
  ASSERT_EQ(1u, new_folder->children().size());
  EXPECT_EQ(GetBookmarkIdFromString(added_regular_folder_id),
            new_folder->children()[0]->id());
  EXPECT_EQ(1u, account_other_node->children().size());
  EXPECT_EQ(2u, other_node->children().size());
}

// Should test any handler function that accepts a string as node ID.
// Making sure that the test does not crash and has no effect.
TEST_F(BookmarksPageHandlerTest, HandlerWithInvalidInputs) {
  const std::string invalid_id_string = "random_invalid_id";
  model()->CreateAccountPermanentFolders();

  ASSERT_FALSE(model()->HasBookmarks());

  handler()->BookmarkCurrentTabInFolder(invalid_id_string);

  EXPECT_FALSE(model()->HasBookmarks());

  CreateFolderFunctionHelper helper;
  handler()->CreateFolder(
      invalid_id_string, "folder_title",
      base::BindOnce(&CreateFolderFunctionHelper::OnCreateFolderResult,
                     base::Unretained(&helper)));
  std::string result = helper.GetResultWhenReady();
  EXPECT_TRUE(result.empty());

  EXPECT_FALSE(model()->HasBookmarks());
}

TEST_F(BookmarksPageHandlerTest, DropBookmarks) {
  const bookmarks::BookmarkNode* node1 =
      model()->AddURL(model()->bookmark_bar_node(), 0, u"title",
                      GURL("http://www.google.com/"));
  const bookmarks::BookmarkNode* node2 =
      model()->AddURL(model()->bookmark_bar_node(), 1, u"title",
                      GURL("http://www.google.com/"));

  // Create and prepare the bookmark node data to be dropped.
  bookmarks::BookmarkNodeData data({node1, node2});
  data.SetOriginatingProfilePath(profile()->GetPath());
  extensions::BookmarkManagerPrivateDragEventRouter::FromWebContents(
      side_panel_web_contents())
      ->OnDrop(data);

  // Drop the data. This should move it.
  base::MockCallback<BookmarksPageHandler::DropBookmarksCallback> mock_callback;
  EXPECT_CALL(mock_callback, Run());
  // Using side panel id, merged node between local and account nodes.
  handler()->DropBookmarks(kSidePanelOtherBookmarksID, mock_callback.Get());

  EXPECT_TRUE(model()->bookmark_bar_node()->children().empty());
  EXPECT_THAT(model()->other_node()->children(),
              ElementsAre(MatchesNode(node1), MatchesNode(node2)));
}

TEST_F(BookmarksPageHandlerTest, DropManagedBookmark) {
  const bookmarks::BookmarkNode* node1 =
      model()->AddURL(managed_bookmark_service()->managed_node(), 0, u"title",
                      GURL("http://www.google.com/"));
  const bookmarks::BookmarkNode* node2 =
      model()->AddURL(model()->bookmark_bar_node(), 0, u"title",
                      GURL("http://www.google.com/"));

  // Create and prepare the bookmark node data to be dropped.
  bookmarks::BookmarkNodeData data({node1, node2});
  data.SetOriginatingProfilePath(profile()->GetPath());
  extensions::BookmarkManagerPrivateDragEventRouter::FromWebContents(
      side_panel_web_contents())
      ->OnDrop(data);

  // Drop the data. This should not move either of the bookmarks.
  // TODO(crbug.com/409284055): The data should be copied instead.
  base::MockCallback<BookmarksPageHandler::DropBookmarksCallback> mock_callback;
  EXPECT_CALL(mock_callback, Run());
  // Using side panel id, merged node between local and account nodes.
  handler()->DropBookmarks(kSidePanelOtherBookmarksID, mock_callback.Get());

  EXPECT_THAT(managed_bookmark_service()->managed_node()->children(),
              ElementsAre(MatchesNode(node1)));
  EXPECT_THAT(model()->bookmark_bar_node()->children(),
              ElementsAre(MatchesNode(node2)));
  EXPECT_TRUE(model()->other_node()->children().empty());
}

TEST_F(BookmarksPageHandlerTest, DropBookmarksInDifferentProfile) {
  base::HistogramTester histogram_tester;

  // Create and prepare another profile.
  TestingProfile::Builder profile_builder;
  profile_builder.AddTestingFactories(GetTestingFactories());
  std::unique_ptr<TestingProfile> different_profile = profile_builder.Build();
  bookmarks::BookmarkModel* different_bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(different_profile.get());
  bookmarks::test::WaitForBookmarkModelToLoad(different_bookmark_model);

  const bookmarks::BookmarkNode* node1 = different_bookmark_model->AddURL(
      different_bookmark_model->bookmark_bar_node(), 0, u"title1",
      GURL("http://www.google1.com/"));
  const bookmarks::BookmarkNode* node2 = different_bookmark_model->AddURL(
      different_bookmark_model->bookmark_bar_node(), 1, u"title2",
      GURL("http://www.google2.com/"));

  // Create and prepare the bookmark node data to be dropped.
  bookmarks::BookmarkNodeData data({node1, node2});
  data.SetOriginatingProfilePath(different_profile->GetPath());
  extensions::BookmarkManagerPrivateDragEventRouter::FromWebContents(
      side_panel_web_contents())
      ->OnDrop(data);

  // Drop the data in the other browser. This should copy it.
  base::MockCallback<BookmarksPageHandler::DropBookmarksCallback> mock_callback;
  EXPECT_CALL(mock_callback, Run());
  // Using side panel id, merged node between local and account nodes.
  handler()->DropBookmarks(kSidePanelOtherBookmarksID, mock_callback.Get());

  EXPECT_THAT(different_bookmark_model->bookmark_bar_node()->children(),
              ElementsAre(MatchesNode(node1), MatchesNode(node2)));
  EXPECT_THAT(model()->other_node()->children(),
              ElementsAre(MatchesNode(node1), MatchesNode(node2)));

  histogram_tester.ExpectTotalCount("Bookmarks.AddedPerProfileType", 1);
}

TEST_F(BookmarksPageHandlerTest, DropBookmarksWithAccountNodes) {
  model()->CreateAccountPermanentFolders();

  const bookmarks::BookmarkNode* node1 =
      model()->AddURL(model()->account_bookmark_bar_node(), 0, u"title",
                      GURL("http://www.google.com/"));
  const bookmarks::BookmarkNode* node2 =
      model()->AddURL(model()->account_bookmark_bar_node(), 1, u"title",
                      GURL("http://www.google.com/"));

  // Create and prepare the bookmark node data to be dropped.
  bookmarks::BookmarkNodeData data({node1, node2});
  data.SetOriginatingProfilePath(profile()->GetPath());
  extensions::BookmarkManagerPrivateDragEventRouter::FromWebContents(
      side_panel_web_contents())
      ->OnDrop(data);

  // Drop the data. This should move it.
  base::MockCallback<BookmarksPageHandler::DropBookmarksCallback> mock_callback;
  EXPECT_CALL(mock_callback, Run());
  // Using side panel id, merged node between local and account nodes.
  handler()->DropBookmarks(kSidePanelOtherBookmarksID, mock_callback.Get());

  EXPECT_TRUE(model()->account_bookmark_bar_node()->children().empty());
  EXPECT_THAT(model()->account_other_node()->children(),
              ElementsAre(MatchesNode(node1), MatchesNode(node2)));
}

TEST_F(BookmarksPageHandlerTest,
       DropBookmarksInDifferentProfileWithAccountNodes) {
  base::HistogramTester histogram_tester;
  model()->CreateAccountPermanentFolders();

  // Create and prepare another profile.
  TestingProfile::Builder profile_builder;
  profile_builder.AddTestingFactories(GetTestingFactories());
  std::unique_ptr<TestingProfile> different_profile = profile_builder.Build();
  bookmarks::BookmarkModel* different_bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(different_profile.get());
  bookmarks::test::WaitForBookmarkModelToLoad(different_bookmark_model);

  const bookmarks::BookmarkNode* node1 = different_bookmark_model->AddURL(
      different_bookmark_model->bookmark_bar_node(), 0, u"title1",
      GURL("http://www.google1.com/"));
  const bookmarks::BookmarkNode* node2 = different_bookmark_model->AddURL(
      different_bookmark_model->bookmark_bar_node(), 1, u"title2",
      GURL("http://www.google2.com/"));

  // Create and prepare the bookmark node data to be dropped.
  bookmarks::BookmarkNodeData data({node1, node2});
  data.SetOriginatingProfilePath(different_profile->GetPath());
  extensions::BookmarkManagerPrivateDragEventRouter::FromWebContents(
      side_panel_web_contents())
      ->OnDrop(data);

  // Drop the data in the other browser. This should copy it.
  base::MockCallback<BookmarksPageHandler::DropBookmarksCallback> mock_callback;
  EXPECT_CALL(mock_callback, Run());
  // Using side panel id, merged node between local and account nodes.
  handler()->DropBookmarks(kSidePanelOtherBookmarksID, mock_callback.Get());

  // When available, the bookmark is saved to the account storage.
  EXPECT_THAT(different_bookmark_model->bookmark_bar_node()->children(),
              ElementsAre(MatchesNode(node1), MatchesNode(node2)));
  EXPECT_THAT(model()->account_other_node()->children(),
              ElementsAre(MatchesNode(node1), MatchesNode(node2)));

  histogram_tester.ExpectTotalCount("Bookmarks.AddedPerProfileType", 1);
}

TEST_F(BookmarksPageHandlerTest, DropBookmarksMovedIntoTargetFolderBeforeDrop) {
  const bookmarks::BookmarkNode* node1 =
      model()->AddURL(model()->bookmark_bar_node(), 0, u"title1",
                      GURL("https://one.example.com/"));
  const bookmarks::BookmarkNode* node2 =
      model()->AddURL(model()->bookmark_bar_node(), 1, u"title2",
                      GURL("https://two.example.com/"));
  const bookmarks::BookmarkNode* target_folder =
      model()->AddFolder(model()->other_node(), 0, u"target_folder");

  // Capture drag payload before `node1` and `node2` move into `target_folder`.
  PrepareDragData({node1, node2});
  model()->Move(node1, target_folder, 0);
  model()->Move(node2, target_folder, 1);
  ASSERT_EQ(2u, target_folder->children().size());

  DropBookmarks(base::ToString(target_folder->id()));

  EXPECT_TRUE(model()->bookmark_bar_node()->children().empty());
  EXPECT_THAT(target_folder->children(), ElementsAre(node1, node2));
}

TEST_F(BookmarksPageHandlerTest,
       DropBookmarksInMergedPermanentFolderAppendsAcrossStorages) {
  model()->CreateAccountPermanentFolders();

  const bookmarks::BookmarkNode* account_existing =
      model()->AddURL(model()->account_other_node(), 0, u"a_existing",
                      GURL("https://account.example.com/"));
  const bookmarks::BookmarkNode* local_existing =
      model()->AddURL(model()->other_node(), 0, u"l_existing",
                      GURL("https://local.example.com/"));
  const bookmarks::BookmarkNode* local_1 = model()->AddURL(
      model()->bookmark_bar_node(), 0, u"l1", GURL("https://one.example.com/"));
  const bookmarks::BookmarkNode* local_2 = model()->AddURL(
      model()->bookmark_bar_node(), 1, u"l2", GURL("https://two.example.com/"));

  PrepareDragData({local_1, local_2});
  DropBookmarks(kSidePanelOtherBookmarksID);

  BookmarkParentFolder other_folder = BookmarkParentFolder::OtherFolder();
  ASSERT_EQ(4u, service()->GetChildrenCount(other_folder));
  EXPECT_EQ(account_existing, service()->GetNodeAtIndex(other_folder, 0));
  EXPECT_EQ(local_existing, service()->GetNodeAtIndex(other_folder, 1));
  EXPECT_EQ(local_1, service()->GetNodeAtIndex(other_folder, 2));
  EXPECT_EQ(local_2, service()->GetNodeAtIndex(other_folder, 3));

  // Verify the drag payload was consumed so a duplicate DropBookmarks call is a
  // no-op.
  EXPECT_EQ(nullptr,
            extensions::BookmarkManagerPrivateDragEventRouter::FromWebContents(
                side_panel_web_contents())
                ->GetBookmarkNodeData());
}

TEST_F(BookmarksPageHandlerTest,
       DropBookmarksWithStaleTargetOrMissingDragData) {
  const bookmarks::BookmarkNode* node1 =
      model()->AddURL(model()->bookmark_bar_node(), 0, u"title1",
                      GURL("https://one.example.com/"));
  const bookmarks::BookmarkNode* target_folder =
      model()->AddFolder(model()->other_node(), 0, u"target_folder");
  const std::string deleted_folder_id = base::ToString(target_folder->id());

  // Missing drag payload should be a no-op.
  DropBookmarks(deleted_folder_id);

  // Removing the target folder before the drop arrives should be a no-op.
  PrepareDragData({node1});
  model()->Remove(target_folder, bookmarks::metrics::BookmarkEditSource::kOther,
                  FROM_HERE);
  DropBookmarks(deleted_folder_id);

  // URL, root, and empty managed permanent folder IDs should all be no-ops.
  DropBookmarks(base::ToString(node1->id()));
  DropBookmarks(base::ToString(model()->root_node()->id()));
  DropBookmarks(kSidePanelManagedBookmarksID);

  // Attempting to drop a permanent folder node should also be a no-op.
  PrepareDragData({model()->bookmark_bar_node()});
  DropBookmarks(kSidePanelOtherBookmarksID);

  EXPECT_THAT(model()->bookmark_bar_node()->children(), ElementsAre(node1));
  EXPECT_TRUE(model()->other_node()->children().empty());
}

TEST_F(BookmarksPageHandlerTest, DropBookmarksBeforeBookmarkModelLoads) {
  ClearHandler();
  CreateHandler(/*managed_bookmarks_count=*/0);

  // Seed external URL drag data so these calls would reach `DropBookmarks`
  // and hit `loaded()` CHECKs if the `!loaded()` guard were missing.
  bookmarks::BookmarkNodeData data;
  ASSERT_TRUE(data.ReadFromTuple(GURL("https://example.com/"), u"title"));
  auto* drag_event_router =
      extensions::BookmarkManagerPrivateDragEventRouter::FromWebContents(
          side_panel_web_contents());
  drag_event_router->OnDrop(data);

  DropBookmarks(kSidePanelOtherBookmarksID);
  DropBookmarks(kSidePanelManagedBookmarksID);
  DropBookmarks("1");

  EXPECT_NE(nullptr, drag_event_router->GetBookmarkNodeData());
}

TEST_F(BookmarksPageHandlerTest,
       DropBookmarksInManagedFolderWithoutManagedNode) {
  for (ManagedBookmarkMode mode : {ManagedBookmarkMode::kNoManagedService,
                                   ManagedBookmarkMode::kWithoutManagedNode}) {
    SCOPED_TRACE(mode == ManagedBookmarkMode::kNoManagedService
                     ? "NoManagedService"
                     : "WithoutManagedNode");
    ClearHandler();
    CreateHandler(/*managed_bookmarks_count=*/0, mode);
    LoadBookmarkModel();

    ASSERT_TRUE(service()->loaded());
    if (mode == ManagedBookmarkMode::kNoManagedService) {
      ASSERT_EQ(nullptr, service()->managed_bookmark_service());
    } else {
      ASSERT_NE(nullptr, service()->managed_bookmark_service());
      ASSERT_EQ(nullptr, managed_bookmark_service()->managed_node());
    }

    const bookmarks::BookmarkNode* node =
        model()->AddURL(model()->bookmark_bar_node(), 0, u"title",
                        GURL("https://one.example.com/"));
    PrepareDragData({node});
    DropBookmarks(kSidePanelManagedBookmarksID);

    EXPECT_THAT(model()->bookmark_bar_node()->children(), ElementsAre(node));
    EXPECT_NE(
        nullptr,
        extensions::BookmarkManagerPrivateDragEventRouter::FromWebContents(
            side_panel_web_contents())
            ->GetBookmarkNodeData());
  }
}

TEST_F(BookmarksPageHandlerTest, OpenBookmark) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  const bookmarks::BookmarkNode* bookmark_bar = model()->bookmark_bar_node();
  const bookmarks::BookmarkNode* node = model()->AddURL(
      bookmark_bar, 0, u"Google", GURL("https://www.google.com"));

  TestBookmarkNavigationWrapper wrapper;
  bookmarks::BookmarkNavigationWrapper::SetInstanceForTesting(&wrapper);
  base::ScopedClosureRunner reset_nav_wrapper(base::BindOnce(
      &bookmarks::BookmarkNavigationWrapper::SetInstanceForTesting, nullptr));

  handler()->OpenBookmark(node->id(), /*parent_folder_depth=*/0,
                          ui::mojom::ClickModifiers::New());

  EXPECT_EQ(
      1, user_action_tester.GetActionCount("SidePanel.Bookmarks.Navigation"));
  histogram_tester.ExpectUniqueSample(
      "Bookmarks.LaunchLocation", BookmarkLaunchLocation::kSidePanelFolder, 1);
}

TEST_F(BookmarksPageHandlerTest, OpenBookmarkSynchronouslyDestroysHandler) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  const bookmarks::BookmarkNode* bookmark_bar = model()->bookmark_bar_node();
  const bookmarks::BookmarkNode* node = model()->AddURL(
      bookmark_bar, 0, u"Google", GURL("https://www.google.com"));

  bool handler_destroyed = false;
  ON_CALL(mock_browser_window_interface(), GetProfile()).WillByDefault([&]() {
    EXPECT_FALSE(handler_destroyed);
    return profile();
  });

  TestBookmarkNavigationWrapper wrapper(base::BindLambdaForTesting([&]() {
    handler_destroyed = true;
    ClearHandler();
  }));
  bookmarks::BookmarkNavigationWrapper::SetInstanceForTesting(&wrapper);
  base::ScopedClosureRunner reset_nav_wrapper(base::BindOnce(
      &bookmarks::BookmarkNavigationWrapper::SetInstanceForTesting, nullptr));

  // Opening a bookmark may synchronously close the side panel and destroy the
  // handler. Ensure this does not cause a crash or use-after-free, and that
  // metrics are still recorded.
  handler()->OpenBookmark(node->id(), /*parent_folder_depth=*/0,
                          ui::mojom::ClickModifiers::New());

  EXPECT_TRUE(handler_destroyed);
  EXPECT_EQ(
      1, user_action_tester.GetActionCount("SidePanel.Bookmarks.Navigation"));
  histogram_tester.ExpectUniqueSample(
      "Bookmarks.LaunchLocation", BookmarkLaunchLocation::kSidePanelFolder, 1);
}

TEST_F(BookmarksPageHandlerTest, OpenBookmarkPromptConfirmed) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  base::AutoReset<size_t> prompt_threshold(
      &bookmarks::kNumBookmarkUrlsBeforePrompting, 2);

  const bookmarks::BookmarkNode* folder =
      model()->AddFolder(model()->bookmark_bar_node(), 0, u"Folder");
  model()->AddURL(folder, 0, u"Site 1", GURL("https://example.com/1"));
  model()->AddURL(folder, 1, u"Site 2", GURL("https://example.com/2"));

  TestBookmarkNavigationWrapper wrapper;
  bookmarks::BookmarkNavigationWrapper::SetInstanceForTesting(&wrapper);
  base::ScopedClosureRunner reset_nav_wrapper(base::BindOnce(
      &bookmarks::BookmarkNavigationWrapper::SetInstanceForTesting, nullptr));

  handler()->OpenBookmark(folder->id(), /*parent_folder_depth=*/1,
                          ui::mojom::ClickModifiers::New());

  // Metrics must not be logged while the confirmation prompt is pending.
  ASSERT_TRUE(wrapper.has_pending_prompt());
  EXPECT_EQ(2u, wrapper.prompt_child_count());
  EXPECT_EQ(0u, wrapper.navigate_count());
  EXPECT_EQ(
      0, user_action_tester.GetActionCount("SidePanel.Bookmarks.Navigation"));
  histogram_tester.ExpectTotalCount("Bookmarks.LaunchLocation", 0);
  histogram_tester.ExpectTotalCount("Bookmarks.UsageCountPerProfileType", 0);

  // Confirming the prompt opens all URLs and logs launch metrics once.
  wrapper.ResolvePrompt(/*confirmed=*/true);

  EXPECT_EQ(2u, wrapper.navigate_count());
  EXPECT_EQ(
      1, user_action_tester.GetActionCount("SidePanel.Bookmarks.Navigation"));
  histogram_tester.ExpectUniqueSample(
      "Bookmarks.LaunchLocation", BookmarkLaunchLocation::kSidePanelSubfolder,
      1);
  histogram_tester.ExpectTotalCount("Bookmarks.UsageCountPerProfileType", 1);
}

TEST_F(BookmarksPageHandlerTest, OpenBookmarkPromptCancelled) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  base::AutoReset<size_t> prompt_threshold(
      &bookmarks::kNumBookmarkUrlsBeforePrompting, 2);

  const bookmarks::BookmarkNode* folder =
      model()->AddFolder(model()->bookmark_bar_node(), 0, u"Folder");
  model()->AddURL(folder, 0, u"Site 1", GURL("https://example.com/1"));
  model()->AddURL(folder, 1, u"Site 2", GURL("https://example.com/2"));

  TestBookmarkNavigationWrapper wrapper;
  bookmarks::BookmarkNavigationWrapper::SetInstanceForTesting(&wrapper);
  base::ScopedClosureRunner reset_nav_wrapper(base::BindOnce(
      &bookmarks::BookmarkNavigationWrapper::SetInstanceForTesting, nullptr));

  handler()->OpenBookmark(folder->id(), /*parent_folder_depth=*/0,
                          ui::mojom::ClickModifiers::New());

  ASSERT_TRUE(wrapper.has_pending_prompt());
  wrapper.ResolvePrompt(/*confirmed=*/false);

  EXPECT_EQ(0u, wrapper.navigate_count());
  EXPECT_EQ(
      0, user_action_tester.GetActionCount("SidePanel.Bookmarks.Navigation"));
  histogram_tester.ExpectTotalCount("Bookmarks.LaunchLocation", 0);
  histogram_tester.ExpectTotalCount("Bookmarks.UsageCountPerProfileType", 0);
}

TEST_F(BookmarksPageHandlerTest,
       OpenBookmarkPromptConfirmedAfterHandlerDestroyed) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  base::AutoReset<size_t> prompt_threshold(
      &bookmarks::kNumBookmarkUrlsBeforePrompting, 2);

  const bookmarks::BookmarkNode* folder =
      model()->AddFolder(model()->bookmark_bar_node(), 0, u"Folder");
  model()->AddURL(folder, 0, u"Site 1", GURL("https://example.com/1"));
  model()->AddURL(folder, 1, u"Site 2", GURL("https://example.com/2"));

  TestBookmarkNavigationWrapper wrapper;
  bookmarks::BookmarkNavigationWrapper::SetInstanceForTesting(&wrapper);
  base::ScopedClosureRunner reset_nav_wrapper(base::BindOnce(
      &bookmarks::BookmarkNavigationWrapper::SetInstanceForTesting, nullptr));

  handler()->OpenBookmark(folder->id(), /*parent_folder_depth=*/0,
                          ui::mojom::ClickModifiers::New());

  ASSERT_TRUE(wrapper.has_pending_prompt());

  // Closing the side panel while the confirmation dialog is open destroys the
  // handler before the user confirms the dialog.
  ClearHandler();
  wrapper.ResolvePrompt(/*confirmed=*/true);

  EXPECT_EQ(2u, wrapper.navigate_count());
  EXPECT_EQ(
      1, user_action_tester.GetActionCount("SidePanel.Bookmarks.Navigation"));
  histogram_tester.ExpectUniqueSample(
      "Bookmarks.LaunchLocation", BookmarkLaunchLocation::kSidePanelFolder, 1);
  histogram_tester.ExpectTotalCount("Bookmarks.UsageCountPerProfileType", 1);
}

TEST_F(BookmarksPageHandlerTest, OpenBookmarkDoesNotLogWhenNoBookmarksOpened) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;

  const bookmarks::BookmarkNode* bookmark_bar = model()->bookmark_bar_node();
  const bookmarks::BookmarkNode* empty_folder =
      model()->AddFolder(bookmark_bar, 0, u"Empty Folder");
  const bookmarks::BookmarkNode* js_bookmark = model()->AddURL(
      bookmark_bar, 1, u"Bookmarklet", GURL("javascript:void(0)"));
  const bookmarks::BookmarkNode* js_only_folder =
      model()->AddFolder(bookmark_bar, 2, u"JS Folder");
  model()->AddURL(js_only_folder, 0, u"Nested Bookmarklet",
                  GURL("javascript:void(0)"));

  TestBookmarkNavigationWrapper wrapper;
  bookmarks::BookmarkNavigationWrapper::SetInstanceForTesting(&wrapper);
  base::ScopedClosureRunner reset_nav_wrapper(base::BindOnce(
      &bookmarks::BookmarkNavigationWrapper::SetInstanceForTesting, nullptr));

  // Empty folders do not open any tabs.
  handler()->OpenBookmark(empty_folder->id(), /*parent_folder_depth=*/0,
                          ui::mojom::ClickModifiers::New());
  EXPECT_EQ(0u, wrapper.navigate_count());
  EXPECT_EQ(
      0, user_action_tester.GetActionCount("SidePanel.Bookmarks.Navigation"));
  histogram_tester.ExpectTotalCount("Bookmarks.LaunchLocation", 0);

  // Javascript bookmarklets are blocked from opening in a new tab.
  auto middle_click = ui::mojom::ClickModifiers::New();
  middle_click->middle_button = true;
  handler()->OpenBookmark(js_bookmark->id(), /*parent_folder_depth=*/0,
                          std::move(middle_click));
  EXPECT_EQ(0u, wrapper.navigate_count());
  EXPECT_EQ(
      0, user_action_tester.GetActionCount("SidePanel.Bookmarks.Navigation"));
  histogram_tester.ExpectTotalCount("Bookmarks.LaunchLocation", 0);

  // Javascript bookmarklets are also blocked in the current tab from the side
  // panel, both directly and inside folders.
  handler()->OpenBookmark(js_bookmark->id(), /*parent_folder_depth=*/0,
                          ui::mojom::ClickModifiers::New());
  handler()->OpenBookmark(js_only_folder->id(), /*parent_folder_depth=*/0,
                          ui::mojom::ClickModifiers::New());
  EXPECT_EQ(0u, wrapper.navigate_count());
  EXPECT_EQ(
      0, user_action_tester.GetActionCount("SidePanel.Bookmarks.Navigation"));
  histogram_tester.ExpectTotalCount("Bookmarks.LaunchLocation", 0);
}

TEST_F(BookmarksPageHandlerTest, OpenBookmarkFiltersJavascriptUrlsInFolder) {
  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  base::AutoReset<size_t> prompt_threshold(
      &bookmarks::kNumBookmarkUrlsBeforePrompting, 3);

  const bookmarks::BookmarkNode* folder =
      model()->AddFolder(model()->bookmark_bar_node(), 0, u"Mixed Folder");
  model()->AddURL(folder, 0, u"Bookmarklet", GURL("javascript:void(0)"));
  model()->AddURL(folder, 1, u"Site 1", GURL("https://example.com/1"));
  model()->AddURL(folder, 2, u"Site 2", GURL("https://example.com/2"));
  const bookmarks::BookmarkNode* subfolder =
      model()->AddFolder(folder, 3, u"Subfolder");
  model()->AddURL(subfolder, 0, u"Nested Site",
                  GURL("https://example.com/nested"));

  TestBookmarkNavigationWrapper wrapper;
  bookmarks::BookmarkNavigationWrapper::SetInstanceForTesting(&wrapper);
  base::ScopedClosureRunner reset_nav_wrapper(base::BindOnce(
      &bookmarks::BookmarkNavigationWrapper::SetInstanceForTesting, nullptr));

  // Opening a mixed folder skips javascript: URLs (and does not count them
  // toward the confirmation prompt threshold) and ignores nested subfolders,
  // opening only the direct non-javascript: URLs.
  handler()->OpenBookmark(folder->id(), /*parent_folder_depth=*/0,
                          ui::mojom::ClickModifiers::New());

  EXPECT_FALSE(wrapper.has_pending_prompt());
  EXPECT_THAT(wrapper.urls(), ElementsAre(GURL("https://example.com/1"),
                                          GURL("https://example.com/2")));
  EXPECT_EQ(
      1, user_action_tester.GetActionCount("SidePanel.Bookmarks.Navigation"));
  histogram_tester.ExpectUniqueSample(
      "Bookmarks.LaunchLocation", BookmarkLaunchLocation::kSidePanelFolder, 1);
}

}  // namespace
