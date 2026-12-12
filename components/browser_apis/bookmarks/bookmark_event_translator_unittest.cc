// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/browser_apis/bookmarks/bookmark_event_translator.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/uuid.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_undo_provider.h"
#include "components/bookmarks/browser/scoped_group_bookmark_actions.h"
#include "components/bookmarks/test/test_bookmark_client.h"
#include "components/browser_apis/bookmarks/bookmarks_view_observer.h"
#include "components/browser_apis/bookmarks/testing/default_bookmarks_view.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace bookmarks_api {

namespace {

base::test::ScopedFeatureList EnableAccountBookmarkStorage() {
  base::test::ScopedFeatureList features;
  features.InitFromCommandLine("SyncEnableBookmarksInTransportMode", "");
  return features;
}

class UndoCapturingClient : public bookmarks::TestBookmarkClient {
 public:
  void OnBookmarkNodeRemovedUndoable(
      const bookmarks::BookmarkNode* parent,
      size_t index,
      std::unique_ptr<bookmarks::BookmarkNode> node) override {
    removed_parent_ = parent;
    removed_index_ = index;
    removed_node_ = std::move(node);
  }

  void RestoreTo(bookmarks::BookmarkModel* model) {
    ASSERT_NE(removed_parent_, nullptr);
    ASSERT_TRUE(removed_node_);
    const bookmarks::BookmarkNode* parent =
        std::exchange(removed_parent_, nullptr);
    static_cast<bookmarks::BookmarkUndoProvider*>(model)->RestoreRemovedNode(
        parent, removed_index_, std::move(removed_node_));
  }

 private:
  raw_ptr<const bookmarks::BookmarkNode> removed_parent_ = nullptr;
  size_t removed_index_ = 0;
  std::unique_ptr<bookmarks::BookmarkNode> removed_node_;
};

}  // namespace

class DefaultBookmarksViewEventTest : public testing::Test,
                                      public BookmarksViewObserver {
 public:
  DefaultBookmarksViewEventTest() {
    model_ = bookmarks::TestBookmarkClient::CreateModel();
    view_ = std::make_unique<DefaultBookmarksView>(model_.get());
    view_->AddObserver(this);
  }

  ~DefaultBookmarksViewEventTest() override {
    if (view_) {
      view_->RemoveObserver(this);
    }
  }

  // BookmarksViewObserver:
  void OnBookmarksEvents(
      BookmarksView* view,
      const std::vector<mojom::BookmarksEventPtr>& events) override {
    CHECK_EQ(view, view_.get());
    for (const auto& event : events) {
      events_.push_back(event.Clone());
    }
  }

  void ClearEvents() { events_.clear(); }

  void ResetModel(std::unique_ptr<bookmarks::TestBookmarkClient> client) {
    if (view_) {
      view_->RemoveObserver(this);
    }
    view_.reset();
    model_.reset();
    ClearEvents();
    model_ =
        bookmarks::TestBookmarkClient::CreateModelWithClient(std::move(client));
    view_ = std::make_unique<DefaultBookmarksView>(model_.get());
    view_->AddObserver(this);
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<bookmarks::BookmarkModel> model_;
  std::unique_ptr<DefaultBookmarksView> view_;
  std::vector<mojom::BookmarksEventPtr> events_;
};

TEST_F(DefaultBookmarksViewEventTest, AddBookmark) {
  const bookmarks::BookmarkNode* parent = model_->bookmark_bar_node();
  model_->AddURL(parent, 0, u"Title", GURL("http://example.com"));

  ASSERT_EQ(events_.size(), 1u);
  ASSERT_TRUE(events_[0]->is_added());
  const auto& added = events_[0]->get_added();
  ASSERT_EQ(added->parent_id, view_->GetUuid(parent));
  ASSERT_EQ(added->index, 0);
  ASSERT_TRUE(added->node->is_url());
  ASSERT_TRUE(added->node->get_url()->id.has_value());
  ASSERT_EQ(added->node->get_url()->title, "Title");
  ASSERT_EQ(added->node->get_url()->url, GURL("http://example.com"));
}

TEST_F(DefaultBookmarksViewEventTest, RemoveBookmark) {
  const bookmarks::BookmarkNode* parent = model_->bookmark_bar_node();
  const bookmarks::BookmarkNode* node =
      model_->AddURL(parent, 0, u"Title", GURL("http://example.com"));
  base::Uuid node_uuid = view_->GetUuid(node);
  ClearEvents();

  model_->Remove(node, bookmarks::metrics::BookmarkEditSource::kUser,
                 FROM_HERE);

  ASSERT_EQ(events_.size(), 1u);
  ASSERT_TRUE(events_[0]->is_removed());
  ASSERT_EQ(events_[0]->get_removed()->id, node_uuid);
}

TEST_F(DefaultBookmarksViewEventTest, MoveBookmark) {
  const bookmarks::BookmarkNode* parent = model_->bookmark_bar_node();
  const bookmarks::BookmarkNode* other_parent = model_->other_node();
  const bookmarks::BookmarkNode* node =
      model_->AddURL(parent, 0, u"Title", GURL("http://example.com"));
  ClearEvents();

  model_->Move(node, other_parent, 0);

  ASSERT_EQ(events_.size(), 1u);
  ASSERT_TRUE(events_[0]->is_moved());
  const auto& moved = events_[0]->get_moved();
  ASSERT_EQ(moved->old_parent_id, view_->GetUuid(parent));
  ASSERT_EQ(moved->new_parent_id, view_->GetUuid(other_parent));
  ASSERT_EQ(moved->old_index, 0);
  ASSERT_EQ(moved->new_index, 0);
}

TEST_F(DefaultBookmarksViewEventTest, ChangeBookmark) {
  const bookmarks::BookmarkNode* parent = model_->bookmark_bar_node();
  const bookmarks::BookmarkNode* node =
      model_->AddURL(parent, 0, u"Title", GURL("http://example.com"));
  ClearEvents();

  model_->SetTitle(node, u"New Title",
                   bookmarks::metrics::BookmarkEditSource::kUser);

  ASSERT_EQ(events_.size(), 1u);
  ASSERT_TRUE(events_[0]->is_changed());
  const auto& changed = events_[0]->get_changed();
  ASSERT_TRUE(changed->node->is_url());
  ASSERT_EQ(changed->node->get_url()->title, "New Title");
}

TEST_F(DefaultBookmarksViewEventTest, ReorderChildren) {
  const bookmarks::BookmarkNode* parent = model_->bookmark_bar_node();
  const bookmarks::BookmarkNode* child0 =
      model_->AddURL(parent, 0, u"Child 0", GURL("http://child0.com"));
  const bookmarks::BookmarkNode* child1 =
      model_->AddURL(parent, 1, u"Child 1", GURL("http://child1.com"));
  ClearEvents();

  std::vector<const bookmarks::BookmarkNode*> new_order = {child1, child0};
  model_->ReorderChildren(parent, new_order);

  ASSERT_EQ(events_.size(), 1u);
  ASSERT_TRUE(events_[0]->is_moved());
  const auto& moved = events_[0]->get_moved();
  ASSERT_EQ(moved->old_parent_id, view_->GetUuid(parent));
  ASSERT_EQ(moved->new_parent_id, view_->GetUuid(parent));
  ASSERT_EQ(moved->old_index, 1);
  ASSERT_EQ(moved->new_index, 0);
}

TEST_F(DefaultBookmarksViewEventTest, ReorderNestedFolderChildren) {
  const bookmarks::BookmarkNode* parent = model_->bookmark_bar_node();
  const bookmarks::BookmarkNode* folder =
      model_->AddFolder(parent, 0, u"Folder");
  const bookmarks::BookmarkNode* child0 =
      model_->AddURL(folder, 0, u"Child 0", GURL("http://child0.com"));
  const bookmarks::BookmarkNode* child1 =
      model_->AddURL(folder, 1, u"Child 1", GURL("http://child1.com"));
  ClearEvents();

  std::vector<const bookmarks::BookmarkNode*> new_order = {child1, child0};
  model_->ReorderChildren(folder, new_order);

  ASSERT_EQ(events_.size(), 1u);
  ASSERT_TRUE(events_[0]->is_moved());
  const auto& moved = events_[0]->get_moved();
  ASSERT_EQ(moved->old_parent_id, view_->GetUuid(folder));
  ASSERT_EQ(moved->new_parent_id, view_->GetUuid(folder));
  ASSERT_EQ(moved->old_index, 1);
  ASSERT_EQ(moved->new_index, 0);
}

TEST_F(DefaultBookmarksViewEventTest, ReorderAfterMoveBetweenFolders) {
  const bookmarks::BookmarkNode* parent = model_->bookmark_bar_node();
  const bookmarks::BookmarkNode* folder =
      model_->AddFolder(parent, 0, u"Folder");
  const bookmarks::BookmarkNode* child0 =
      model_->AddURL(parent, 1, u"Child 0", GURL("http://child0.com"));
  const bookmarks::BookmarkNode* child1 =
      model_->AddURL(parent, 2, u"Child 1", GURL("http://child1.com"));

  model_->Move(child0, folder, 0);
  model_->Move(child1, folder, 1);
  ClearEvents();

  std::vector<const bookmarks::BookmarkNode*> new_order = {child1, child0};
  model_->ReorderChildren(folder, new_order);

  ASSERT_EQ(events_.size(), 1u);
  ASSERT_TRUE(events_[0]->is_moved());
  const auto& moved = events_[0]->get_moved();
  ASSERT_EQ(moved->old_parent_id, view_->GetUuid(folder));
  ASSERT_EQ(moved->new_parent_id, view_->GetUuid(folder));
  ASSERT_EQ(moved->old_index, 1);
  ASSERT_EQ(moved->new_index, 0);
}

TEST_F(DefaultBookmarksViewEventTest, ReorderAfterSameParentMove) {
  const bookmarks::BookmarkNode* parent = model_->bookmark_bar_node();
  const bookmarks::BookmarkNode* child0 =
      model_->AddURL(parent, 0, u"Child 0", GURL("http://child0.com"));
  const bookmarks::BookmarkNode* child1 =
      model_->AddURL(parent, 1, u"Child 1", GURL("http://child1.com"));
  const bookmarks::BookmarkNode* child2 =
      model_->AddURL(parent, 2, u"Child 2", GURL("http://child2.com"));

  model_->Move(child0, parent, 3);  // Order becomes child1, child2, child0
  ClearEvents();

  std::vector<const bookmarks::BookmarkNode*> new_order = {child0, child1,
                                                           child2};
  model_->ReorderChildren(parent, new_order);

  ASSERT_EQ(events_.size(), 1u);
  ASSERT_TRUE(events_[0]->is_moved());
  const auto& moved = events_[0]->get_moved();
  ASSERT_EQ(moved->old_parent_id, view_->GetUuid(parent));
  ASSERT_EQ(moved->new_parent_id, view_->GetUuid(parent));
  ASSERT_EQ(moved->old_index, 2);
  ASSERT_EQ(moved->new_index, 0);
}

TEST_F(DefaultBookmarksViewEventTest, ReorderDuringExtensiveChanges) {
  const bookmarks::BookmarkNode* parent = model_->bookmark_bar_node();

  model_->BeginExtensiveChanges();
  const bookmarks::BookmarkNode* child0 =
      model_->AddURL(parent, 0, u"Child 0", GURL("http://child0.com"));
  const bookmarks::BookmarkNode* child1 =
      model_->AddURL(parent, 1, u"Child 1", GURL("http://child1.com"));

  // Events are queued, not delivered, while the batch is in progress.
  ASSERT_TRUE(events_.empty());

  std::vector<const bookmarks::BookmarkNode*> new_order = {child1, child0};
  model_->ReorderChildren(parent, new_order);
  ASSERT_TRUE(events_.empty());

  model_->EndExtensiveChanges();

  // The two adds and the single reorder move are flushed together, in order.
  ASSERT_EQ(events_.size(), 3u);
  ASSERT_TRUE(events_[0]->is_added());
  ASSERT_TRUE(events_[1]->is_added());
  ASSERT_TRUE(events_[2]->is_moved());
  const auto& moved = events_[2]->get_moved();
  ASSERT_EQ(moved->old_parent_id, view_->GetUuid(parent));
  ASSERT_EQ(moved->old_index, 1);
  ASSERT_EQ(moved->new_parent_id, view_->GetUuid(parent));
  ASSERT_EQ(moved->new_index, 0);
}

TEST_F(DefaultBookmarksViewEventTest, RemoveAllUserBookmarks) {
  const bookmarks::BookmarkNode* parent = model_->bookmark_bar_node();
  const bookmarks::BookmarkNode* node =
      model_->AddURL(parent, 0, u"Title", GURL("http://example.com"));
  base::Uuid node_uuid = view_->GetUuid(node);
  ClearEvents();

  model_->RemoveAllUserBookmarks(FROM_HERE);

  ASSERT_EQ(events_.size(), 1u);
  ASSERT_TRUE(events_[0]->is_removed());
  ASSERT_EQ(events_[0]->get_removed()->id, node_uuid);
}

TEST_F(DefaultBookmarksViewEventTest,
       RestoreRemovedFolderDoesNotDuplicateChildrenInFolderAddedEvent) {
  auto client = std::make_unique<UndoCapturingClient>();
  UndoCapturingClient* client_ptr = client.get();
  ResetModel(std::move(client));

  const bookmarks::BookmarkNode* parent = model_->bookmark_bar_node();
  const bookmarks::BookmarkNode* folder =
      model_->AddFolder(parent, 0, u"Folder");
  const bookmarks::BookmarkNode* subfolder =
      model_->AddFolder(folder, 0, u"Subfolder");
  const bookmarks::BookmarkNode* child =
      model_->AddURL(subfolder, 0, u"Child", GURL("http://child.example.com"));
  model_->Remove(folder, bookmarks::metrics::BookmarkEditSource::kUser,
                 FROM_HERE);
  ClearEvents();

  ASSERT_NO_FATAL_FAILURE(client_ptr->RestoreTo(model_.get()));

  // Restoring a non-empty folder hierarchy emits an `Added` event for the
  // top-level folder followed by an `Added` event for each descendant. Every
  // folder's own `Added` payload must have empty `children` so consumers do not
  // splice each child ID twice.
  ASSERT_EQ(events_.size(), 3u);
  ASSERT_TRUE(events_[0]->is_added());
  EXPECT_EQ(events_[0]->get_added()->parent_id, view_->GetUuid(parent));
  EXPECT_EQ(events_[0]->get_added()->index, 0);
  ASSERT_TRUE(events_[0]->get_added()->node->is_folder());
  EXPECT_EQ(events_[0]->get_added()->node->get_folder()->id,
            view_->GetUuid(folder));
  EXPECT_TRUE(events_[0]->get_added()->node->get_folder()->children.empty());

  ASSERT_TRUE(events_[1]->is_added());
  EXPECT_EQ(events_[1]->get_added()->parent_id, view_->GetUuid(folder));
  EXPECT_EQ(events_[1]->get_added()->index, 0);
  ASSERT_TRUE(events_[1]->get_added()->node->is_folder());
  EXPECT_EQ(events_[1]->get_added()->node->get_folder()->id,
            view_->GetUuid(subfolder));
  EXPECT_TRUE(events_[1]->get_added()->node->get_folder()->children.empty());

  ASSERT_TRUE(events_[2]->is_added());
  EXPECT_EQ(events_[2]->get_added()->parent_id, view_->GetUuid(subfolder));
  EXPECT_EQ(events_[2]->get_added()->index, 0);
  ASSERT_TRUE(events_[2]->get_added()->node->is_url());
  EXPECT_EQ(events_[2]->get_added()->node->get_url()->id,
            view_->GetUuid(child));
}

TEST_F(DefaultBookmarksViewEventTest, ConvertNodeAndFolderIncludeDescendants) {
  const bookmarks::BookmarkNode* parent = model_->bookmark_bar_node();
  const bookmarks::BookmarkNode* folder =
      model_->AddFolder(parent, 0, u"Folder");
  const bookmarks::BookmarkNode* subfolder =
      model_->AddFolder(folder, 0, u"Subfolder");
  const bookmarks::BookmarkNode* child =
      model_->AddURL(subfolder, 0, u"Child", GURL("http://child.example.com"));

  mojom::BookmarkNodePtr converted =
      view_->GetEventTranslator().ConvertNode(folder);
  ASSERT_TRUE(converted->is_folder());
  ASSERT_EQ(converted->get_folder()->children.size(), 1u);
  const mojom::BookmarkNodePtr& converted_subfolder =
      converted->get_folder()->children[0];
  ASSERT_TRUE(converted_subfolder->is_folder());
  EXPECT_EQ(converted_subfolder->get_folder()->id, view_->GetUuid(subfolder));
  ASSERT_EQ(converted_subfolder->get_folder()->children.size(), 1u);
  ASSERT_TRUE(converted_subfolder->get_folder()->children[0]->is_url());
  EXPECT_EQ(converted_subfolder->get_folder()->children[0]->get_url()->id,
            view_->GetUuid(child));

  mojom::FolderPtr converted_folder =
      view_->GetEventTranslator().ConvertFolderNode(folder);
  ASSERT_EQ(converted_folder->children.size(), 1u);
  ASSERT_TRUE(converted_folder->children[0]->is_folder());
  EXPECT_EQ(converted_folder->children[0]->get_folder()->id,
            view_->GetUuid(subfolder));
  ASSERT_EQ(converted_folder->children[0]->get_folder()->children.size(), 1u);
  ASSERT_TRUE(
      converted_folder->children[0]->get_folder()->children[0]->is_url());
  EXPECT_EQ(
      converted_folder->children[0]->get_folder()->children[0]->get_url()->id,
      view_->GetUuid(child));
}

class DefaultBookmarksViewEventAccountTest : public testing::Test,
                                             public BookmarksViewObserver {
 public:
  DefaultBookmarksViewEventAccountTest() {
    model_ = bookmarks::TestBookmarkClient::CreateModel();
    model_->CreateAccountPermanentFolders();
    view_ = std::make_unique<DefaultBookmarksView>(model_.get());
    view_->AddObserver(this);
  }

  ~DefaultBookmarksViewEventAccountTest() override {
    if (view_) {
      view_->RemoveObserver(this);
    }
  }

  // BookmarksViewObserver:
  void OnBookmarksEvents(
      BookmarksView* view,
      const std::vector<mojom::BookmarksEventPtr>& events) override {
    CHECK_EQ(view, view_.get());
    for (const auto& event : events) {
      events_.push_back(event.Clone());
    }
  }

  void ClearEvents() { events_.clear(); }

 protected:
  base::test::ScopedFeatureList features_ = EnableAccountBookmarkStorage();
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<bookmarks::BookmarkModel> model_;
  std::unique_ptr<DefaultBookmarksView> view_;
  std::vector<mojom::BookmarksEventPtr> events_;
};

TEST_F(DefaultBookmarksViewEventAccountTest,
       RemoveAllUserBookmarksIncludesAccountFolders) {
  const bookmarks::BookmarkNode* local_bar = model_->bookmark_bar_node();
  const bookmarks::BookmarkNode* account_bar =
      model_->account_bookmark_bar_node();
  ASSERT_NE(account_bar, nullptr);

  const bookmarks::BookmarkNode* local_node =
      model_->AddURL(local_bar, 0, u"Local", GURL("http://local.com"));
  const bookmarks::BookmarkNode* account_node =
      model_->AddURL(account_bar, 0, u"Account", GURL("http://account.com"));
  const base::Uuid local_uuid = view_->GetUuid(local_node);
  const base::Uuid account_uuid = view_->GetUuid(account_node);
  ClearEvents();

  model_->RemoveAllUserBookmarks(FROM_HERE);

  ASSERT_EQ(events_.size(), 2u);
  ASSERT_TRUE(events_[0]->is_removed());
  ASSERT_EQ(events_[0]->get_removed()->id, local_uuid);
  ASSERT_TRUE(events_[1]->is_removed());
  ASSERT_EQ(events_[1]->get_removed()->id, account_uuid);
}

// Local and account nodes that share a native UUID get distinct API UUIDs, and
// a new view (e.g. after a browser restart) hands out the same ones.
TEST_F(DefaultBookmarksViewEventAccountTest,
       SharedNativeUuidsGetDistinctStableApiUuids) {
  const bookmarks::BookmarkNode* local_bar = model_->bookmark_bar_node();
  const bookmarks::BookmarkNode* account_bar =
      model_->account_bookmark_bar_node();
  ASSERT_NE(account_bar, nullptr);
  ASSERT_EQ(local_bar->uuid(), account_bar->uuid());

  const base::Uuid shared_uuid = base::Uuid::GenerateRandomV4();
  const bookmarks::BookmarkNode* local_node = model_->AddURL(
      local_bar, 0, u"Local", GURL("http://local.com"),
      /*meta_info=*/nullptr, /*creation_time=*/std::nullopt, shared_uuid);
  const bookmarks::BookmarkNode* account_node = model_->AddURL(
      account_bar, 0, u"Account", GURL("http://account.com"),
      /*meta_info=*/nullptr, /*creation_time=*/std::nullopt, shared_uuid);

  const base::Uuid local_bar_uuid = view_->GetUuid(local_bar);
  const base::Uuid account_bar_uuid = view_->GetUuid(account_bar);
  const base::Uuid local_node_uuid = view_->GetUuid(local_node);
  const base::Uuid account_node_uuid = view_->GetUuid(account_node);
  EXPECT_NE(local_bar_uuid, account_bar_uuid);
  EXPECT_NE(local_node_uuid, account_node_uuid);

  DefaultBookmarksView new_view(model_.get());
  EXPECT_EQ(new_view.GetUuid(local_bar), local_bar_uuid);
  EXPECT_EQ(new_view.GetUuid(account_bar), account_bar_uuid);
  EXPECT_EQ(new_view.GetUuid(local_node), local_node_uuid);
  EXPECT_EQ(new_view.GetUuid(account_node), account_node_uuid);
}

TEST_F(DefaultBookmarksViewEventAccountTest,
       ReorderAfterCrossStorageFolderMoveWithUuidReassignment) {
  const bookmarks::BookmarkNode* local_bar = model_->bookmark_bar_node();
  const bookmarks::BookmarkNode* account_bar =
      model_->account_bookmark_bar_node();
  ASSERT_NE(account_bar, nullptr);

  const base::Uuid shared_uuid = base::Uuid::GenerateRandomV4();
  model_->AddURL(account_bar, 0, u"AccountDup", GURL("http://dup.com"),
                 /*meta_info=*/nullptr, /*creation_time=*/std::nullopt,
                 shared_uuid);

  const bookmarks::BookmarkNode* folder =
      model_->AddFolder(local_bar, 0, u"Folder");
  const bookmarks::BookmarkNode* child0 = model_->AddURL(
      folder, 0, u"Child 0", GURL("http://child0.com"),
      /*meta_info=*/nullptr, /*creation_time=*/std::nullopt, shared_uuid);
  const bookmarks::BookmarkNode* child1 =
      model_->AddURL(folder, 1, u"Child 1", GURL("http://child1.com"));

  model_->Move(folder, account_bar, 1);
  ASSERT_NE(child0->uuid(), shared_uuid);
  ClearEvents();

  std::vector<const bookmarks::BookmarkNode*> new_order = {child1, child0};
  model_->ReorderChildren(folder, new_order);

  ASSERT_EQ(events_.size(), 1u);
  ASSERT_TRUE(events_[0]->is_moved());
  const auto& moved = events_[0]->get_moved();
  ASSERT_EQ(moved->old_parent_id, view_->GetUuid(folder));
  ASSERT_EQ(moved->new_parent_id, view_->GetUuid(folder));
  ASSERT_EQ(moved->old_index, 1);
  ASSERT_EQ(moved->new_index, 0);
}

}  // namespace bookmarks_api
