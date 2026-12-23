// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/bookmarks/combined_bookmarks_view.h"

#include <inttypes.h>

#include <algorithm>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/uuid.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/browser/scoped_group_bookmark_actions.h"
#include "components/bookmarks/managed/managed_bookmark_service.h"
#include "components/browser_apis/bookmarks/bookmark_event_translator.h"
#include "components/browser_apis/bookmarks/bookmarks_view_observer.h"
#include "url/gurl.h"

CombinedBookmarksView::CombinedBookmarksView(
    bookmarks::BookmarkModel* model,
    bookmarks::ManagedBookmarkService* managed_bookmark_service)
    : model_(model),
      managed_bookmark_service_(managed_bookmark_service),
      synthetic_root_node_(std::make_unique<bookmarks::BookmarkNode>(
          /*id=*/0,
          base::Uuid::GenerateRandomV4(),
          GURL())) {
  CHECK(model_);
  CHECK(model_->loaded()) << "the view can only accept loaded models";
  model_observation_.Observe(model_);
  translator_.Init();
}

CombinedBookmarksView::~CombinedBookmarksView() = default;

void CombinedBookmarksView::AddObserver(
    bookmarks_api::BookmarksViewObserver* observer) {
  observers_.AddObserver(observer);
}

void CombinedBookmarksView::RemoveObserver(
    bookmarks_api::BookmarksViewObserver* observer) {
  observers_.RemoveObserver(observer);
}

bool CombinedBookmarksView::IsDoingExtensiveChanges() const {
  return model_->IsDoingExtensiveChanges();
}

const bookmarks::BookmarkNode* CombinedBookmarksView::GetRootNode() const {
  return synthetic_root_node_.get();
}

std::vector<const bookmarks::BookmarkNode*> CombinedBookmarksView::GetChildren(
    const bookmarks::BookmarkNode* parent) const {
  CHECK(parent != nullptr);
  CHECK(parent->is_folder());

  if (parent == synthetic_root_node_.get()) {
    std::vector<const bookmarks::BookmarkNode*> children;
    for (const bookmarks::BookmarkNode* child :
         model_->root_node()->children()) {
      if (child->IsVisible()) {
        children.push_back(child);
      }
    }
    return children;
  }

  std::vector<const bookmarks::BookmarkNode*> children;
  children.reserve(parent->children().size());
  for (const bookmarks::BookmarkNode* child : parent->children()) {
    children.push_back(child);
  }
  return children;
}

std::optional<const bookmarks::BookmarkNode*>
CombinedBookmarksView::FindNodeByUuid(const base::Uuid& uuid) const {
  if (uuid == synthetic_root_node_->uuid()) {
    return synthetic_root_node_.get();
  }
  std::optional<bookmarks_api::BookmarkIdTuple> tuple =
      uuid_mapper_.MaybeGetModelId(uuid);
  if (!tuple) {
    return std::nullopt;
  }

  // According to specs, we should attempt to lookup the account nodes first.
  auto* account_node = model_->GetNodeByUuid(
      tuple->uuid(),
      bookmarks::BookmarkModel::NodeTypeForUuidLookup::kAccountNodes);
  if (account_node && account_node->id() == tuple->id()) {
    return account_node;
  }

  // Then fallback to local nodes.
  auto* local_node = model_->GetNodeByUuid(
      tuple->uuid(),
      bookmarks::BookmarkModel::NodeTypeForUuidLookup::kLocalOrSyncableNodes);
  if (local_node && local_node->id() == tuple->id() &&
      !model_->is_root_node(local_node)) {
    return local_node;
  }
  // Technically we could attempt to lookup by the id, but if we can't find it
  // by uuid, we should not be able to find it by id as well. Id lookup is also
  // slow because it would have to traverse the bookmark hierarchy.
  return std::nullopt;
}

bool CombinedBookmarksView::IsPermanentNode(
    const bookmarks::BookmarkNode* node) const {
  if (node == synthetic_root_node_.get()) {
    return true;
  }
  return model_->is_permanent_node(node);
}

bookmarks_api::mojom::PermanentFolderType
CombinedBookmarksView::GetPermanentFolderType(
    const bookmarks::BookmarkNode* node) const {
  if (node == synthetic_root_node_.get()) {
    return bookmarks_api::mojom::PermanentFolderType::kUnknown;
  }
  if (node->type() == bookmarks::BookmarkNode::Type::BOOKMARK_BAR) {
    return bookmarks_api::mojom::PermanentFolderType::kBookmarkBar;
  }
  if (node->type() == bookmarks::BookmarkNode::Type::OTHER_NODE) {
    return bookmarks_api::mojom::PermanentFolderType::kOther;
  }
  if (node->type() == bookmarks::BookmarkNode::Type::MOBILE) {
    return bookmarks_api::mojom::PermanentFolderType::kMobile;
  }
  if (managed_bookmark_service_ &&
      node == managed_bookmark_service_->managed_node()) {
    return bookmarks_api::mojom::PermanentFolderType::kManaged;
  }
  return bookmarks_api::mojom::PermanentFolderType::kUnknown;
}

base::Uuid CombinedBookmarksView::GetUuid(const bookmarks::BookmarkNode* node) {
  CHECK(node);
  if (node == synthetic_root_node_.get()) {
    return synthetic_root_node_->uuid();
  }
  return uuid_mapper_.GetUuidFor(node, [this, node]() {
    const bool in_account_storage =
        model_->GetNodeByUuid(
            node->uuid(),
            bookmarks::BookmarkModel::NodeTypeForUuidLookup::kAccountNodes) ==
        node;
    return in_account_storage ? bookmarks_api::BookmarkStorage::kAccount
                              : bookmarks_api::BookmarkStorage::kLocal;
  });
}

bool CombinedBookmarksView::IsSynced(
    const bookmarks::BookmarkNode* node) const {
  if (node == synthetic_root_node_.get()) {
    return false;
  }
  return !model_->IsLocalOnlyNode(*node);
}

bookmarks_api::BookmarkEventTranslator&
CombinedBookmarksView::GetEventTranslator() {
  return translator_;
}

const bookmarks::BookmarkNode* CombinedBookmarksView::AddURL(
    const bookmarks::BookmarkNode* parent,
    size_t index,
    const std::u16string& title,
    const GURL& url) {
  CHECK(parent != nullptr);
  CHECK_NE(parent, synthetic_root_node_.get());
  CHECK(!model_->is_root_node(parent));
  CHECK(parent->is_folder());

  return model_->AddNewURL(parent, index, title, url);
}

const bookmarks::BookmarkNode* CombinedBookmarksView::AddFolder(
    const bookmarks::BookmarkNode* parent,
    size_t index,
    const std::u16string& title) {
  CHECK(parent != nullptr);
  CHECK_NE(parent, synthetic_root_node_.get());
  CHECK(!model_->is_root_node(parent));
  CHECK(parent->is_folder());

  return model_->AddFolder(parent, index, title);
}

void CombinedBookmarksView::Move(const bookmarks::BookmarkNode* node,
                                 const bookmarks::BookmarkNode* new_parent,
                                 size_t index) {
  CHECK_NE(new_parent, synthetic_root_node_.get());
  model_->Move(node, new_parent, index);
}

void CombinedBookmarksView::SetTitle(
    const bookmarks::BookmarkNode* node,
    const std::u16string& title,
    bookmarks::metrics::BookmarkEditSource source) {
  model_->SetTitle(node, title, source);
}

void CombinedBookmarksView::SetURL(
    const bookmarks::BookmarkNode* node,
    const GURL& url,
    bookmarks::metrics::BookmarkEditSource source) {
  model_->SetURL(node, url, source);
}

void CombinedBookmarksView::Remove(
    const bookmarks::BookmarkNode* node,
    bookmarks::metrics::BookmarkEditSource source,
    const base::Location& location) {
  model_->Remove(node, source, location);
}

void CombinedBookmarksView::RemoveNodes(
    const std::vector<const bookmarks::BookmarkNode*>& nodes,
    bookmarks::metrics::BookmarkEditSource source,
    const base::Location& location) {
  bookmarks::ScopedGroupBookmarkActions group_deletes(model_);
  for (const auto* node : nodes) {
    model_->Remove(node, source, location);
  }
}

void CombinedBookmarksView::BookmarkModelLoaded(bool ids_reassigned) {}

void CombinedBookmarksView::BookmarkModelBeingDeleted() {
  for (auto& observer : observers_) {
    observer.OnBookmarksViewBeingDeleted(this);
  }
}

void CombinedBookmarksView::BookmarkNodeAdded(
    const bookmarks::BookmarkNode* parent,
    size_t index,
    bool added_by_user) {
  if (parent == model_->root_node()) {
    const bookmarks::BookmarkNode* node = parent->children()[index];
    if (node->IsVisible()) {
      NotifyPermanentNodeAdded(node);
    }
    return;
  }
  std::vector<bookmarks_api::mojom::BookmarksEventPtr> events;
  events.push_back(translator_.CreateAddedEvent(parent, index));
  Notify(std::move(events));
}

void CombinedBookmarksView::BookmarkNodeRemoved(
    const bookmarks::BookmarkNode* parent,
    size_t old_index,
    const bookmarks::BookmarkNode* node,
    const std::set<GURL>& removed_urls,
    const base::Location& location) {
  std::vector<bookmarks_api::mojom::BookmarksEventPtr> events;
  if (node->IsVisible()) {
    // Must precede `uuid_mapper_.RemoveNode(node)`: `BookmarkModel` has already
    // erased `node` from `uuid_index_`, so `GetUuid(node)` for account nodes
    // relies on the cached mapping in `uuid_mapper_`.
    events.push_back(translator_.OnNodeRemoved(node));
  }
  uuid_mapper_.RemoveNode(node);
  Notify(std::move(events));
}

void CombinedBookmarksView::BookmarkNodeMoved(
    const bookmarks::BookmarkNode* old_parent,
    size_t old_index,
    const bookmarks::BookmarkNode* new_parent,
    size_t new_index) {
  std::vector<bookmarks_api::mojom::BookmarksEventPtr> events;
  events.push_back(translator_.CreateMovedEvent(old_parent, old_index,
                                                new_parent, new_index));
  Notify(std::move(events));
}

void CombinedBookmarksView::BookmarkNodeChanged(
    const bookmarks::BookmarkNode* node) {
  if (!node->IsVisible()) {
    return;
  }
  std::vector<bookmarks_api::mojom::BookmarksEventPtr> events;
  events.push_back(translator_.CreateChangedEvent(node));
  Notify(std::move(events));
}

void CombinedBookmarksView::BookmarkNodeFaviconChanged(
    const bookmarks::BookmarkNode* node) {
  BookmarkNodeChanged(node);
}

void CombinedBookmarksView::OnWillRemoveAllUserBookmarks(
    const base::Location& location) {
  translator_.OnWillRemoveAllUserBookmarks();
}

void CombinedBookmarksView::OnWillReorderBookmarkNode(
    const bookmarks::BookmarkNode* node) {
  translator_.OnWillReorderFolder(node);
}

void CombinedBookmarksView::BookmarkNodeChildrenReordered(
    const bookmarks::BookmarkNode* node) {
  Notify(translator_.OnFolderReordered(node));
}

void CombinedBookmarksView::BookmarkPermanentNodeVisibilityChanged(
    const bookmarks::BookmarkPermanentNode* node) {
  if (node->IsVisible()) {
    NotifyPermanentNodeAdded(node);
  } else {
    std::vector<bookmarks_api::mojom::BookmarksEventPtr> events;
    events.push_back(translator_.OnNodeRemoved(node));
    Notify(std::move(events));
  }
}

void CombinedBookmarksView::BookmarkAllUserNodesRemoved(
    const std::set<GURL>& removed_urls,
    const base::Location& location) {
  uuid_mapper_.ClearAllExcept(GetChildren(synthetic_root_node_.get()));
  Notify(translator_.OnAllUserBookmarksRemoved());
}

void CombinedBookmarksView::ExtensiveBookmarkChangesBeginning() {
  // Extensive changes are handled internally by queueing events.
}

void CombinedBookmarksView::ExtensiveBookmarkChangesEnded() {
  if (!queued_events_.empty()) {
    for (auto& observer : observers_) {
      observer.OnBookmarksEvents(this, queued_events_);
    }
    queued_events_.clear();
  }
}

void CombinedBookmarksView::NotifyPermanentNodeAdded(
    const bookmarks::BookmarkNode* node) {
  CHECK(node->IsVisible());
  std::vector<const bookmarks::BookmarkNode*> visible_children =
      GetChildren(synthetic_root_node_.get());
  auto it = std::ranges::find(visible_children, node);
  CHECK(it != visible_children.end());
  size_t visible_index = std::distance(visible_children.begin(), it);
  std::vector<bookmarks_api::mojom::BookmarksEventPtr> events;
  events.push_back(
      translator_.CreateAddedEvent(synthetic_root_node_.get(), visible_index));
  Notify(std::move(events));
}

void CombinedBookmarksView::Notify(
    std::vector<bookmarks_api::mojom::BookmarksEventPtr> events) {
  if (events.empty()) {
    return;
  }
  if (IsDoingExtensiveChanges()) {
    std::move(events.begin(), events.end(), std::back_inserter(queued_events_));
    return;
  }
  for (auto& observer : observers_) {
    observer.OnBookmarksEvents(this, events);
  }
}
