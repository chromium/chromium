// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/browser_apis/bookmarks/bookmarks_service_impl.h"

#include <memory>
#include <vector>

#include "base/check.h"
#include "base/containers/to_vector.h"
#include "base/location.h"
#include "base/strings/utf_string_conversions.h"
#include "base/types/expected_macros.h"
#include "components/bookmarks/browser/bookmark_client.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/browser/bookmark_utils.h"
#include "components/bookmarks/common/bookmark_metrics.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/browser_apis/bookmarks/bookmark_event_translator.h"
#include "components/prefs/pref_service.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"

namespace bookmarks_api {

namespace {

mojo_base::mojom::ErrorPtr MakeError(mojo_base::mojom::Code code,
                                     std::string_view message) {
  return mojo_base::mojom::Error::New(code, std::string(message));
}

}  // namespace

BookmarksServiceImpl::BookmarksServiceImpl(
    std::unique_ptr<BookmarksView> view,
    bookmarks::BookmarkClient& bookmark_client,
    PrefService& prefs)
    : view_(std::move(view)), bookmark_client_(bookmark_client), prefs_(prefs) {
  CHECK(view_);
  view_->AddObserver(this);
}

BookmarksServiceImpl::~BookmarksServiceImpl() {
  if (view_) {
    view_->RemoveObserver(this);
  }
}

void BookmarksServiceImpl::Accept(
    mojo::PendingReceiver<mojom::BookmarksService> receiver) {
  receivers_.Add(&bridge_, std::move(receiver));
}

mojom::BookmarksService::GetBookmarksResult
BookmarksServiceImpl::GetBookmarks() {
  auto snapshot = mojom::BookmarksSnapshot::New();
  snapshot->root = ConvertRootNode(view_->GetRootNode());

  mojo::AssociatedRemote<mojom::BookmarksObserver> stream;
  auto pending_receiver = stream.BindNewEndpointAndPassReceiver();
  observers_.Add(std::move(stream));
  snapshot->stream = std::move(pending_receiver);

  return snapshot;
}

mojom::BookmarksService::GetBookmarkResult BookmarksServiceImpl::GetBookmark(
    const base::Uuid& id) {
  ASSIGN_OR_RETURN(const bookmarks::BookmarkNode* node,
                   view_->FindNodeByUuid(id), &MakeError,
                   mojo_base::mojom::Code::kNotFound, "Bookmark not found");
  return ConvertNode(node);
}

bool BookmarksServiceImpl::CanEditBookmarks() const {
  return prefs_->GetBoolean(bookmarks::prefs::kEditBookmarksEnabled);
}

bool BookmarksServiceImpl::IsManagedNode(
    const bookmarks::BookmarkNode* node) const {
  // Skip `BookmarkClient::IsNodeManaged()` for root nodes (including a view's
  // synthetic root).
  return !IsRootNode(node) && bookmark_client_->IsNodeManaged(node);
}

bool BookmarksServiceImpl::IsRootNode(
    const bookmarks::BookmarkNode* node) const {
  // Check both `GetRootNode()` and `is_root()` so views with a synthetic root
  // still reject `BookmarkModel::root_node()` if `FindNodeByUuid()` returns it.
  return node == view_->GetRootNode() || node->is_root();
}

mojom::BookmarkNodePtr BookmarksServiceImpl::ConvertNode(
    const bookmarks::BookmarkNode* node) {
  return view_->GetEventTranslator().ConvertNode(node);
}

mojom::RootNodePtr BookmarksServiceImpl::ConvertRootNode(
    const bookmarks::BookmarkNode* node) {
  return view_->GetEventTranslator().ConvertRootNode(node);
}

mojom::BookmarksService::CreateBookmarkNodeResult
BookmarksServiceImpl::CreateBookmarkNode(const base::Uuid& parent_id,
                                         std::optional<int32_t> index,
                                         mojom::BookmarkNodePtr node) {
  if (!CanEditBookmarks()) {
    return base::unexpected(MakeError(mojo_base::mojom::Code::kPermissionDenied,
                                      "Bookmark editing is disabled"));
  }

  if (!node) {
    return base::unexpected(MakeError(mojo_base::mojom::Code::kInvalidArgument,
                                      "Node cannot be null"));
  }

  ASSIGN_OR_RETURN(
      const bookmarks::BookmarkNode* parent, view_->FindNodeByUuid(parent_id),
      &MakeError, mojo_base::mojom::Code::kNotFound, "Parent folder not found");

  if (IsRootNode(parent)) {
    return base::unexpected(MakeError(
        mojo_base::mojom::Code::kInvalidArgument,
        "Nodes can only be created under permanent or user folders. The "
        "provided node is a root node."));
  }

  if (!parent->is_folder()) {
    return base::unexpected(MakeError(mojo_base::mojom::Code::kInvalidArgument,
                                      "Parent node is not a folder"));
  }

  if (IsManagedNode(parent)) {
    return base::unexpected(
        MakeError(mojo_base::mojom::Code::kPermissionDenied,
                  "Cannot create bookmark in managed folder"));
  }

  size_t visual_index;
  if (index.has_value()) {
    int32_t val = index.value();
    if (val < 0) {
      return base::unexpected(
          MakeError(mojo_base::mojom::Code::kInvalidArgument,
                    "Index cannot be negative"));
    }
    visual_index = static_cast<size_t>(val);
    if (visual_index > view_->GetChildren(parent).size()) {
      return base::unexpected(MakeError(
          mojo_base::mojom::Code::kInvalidArgument, "Index out of range"));
    }
  } else {
    visual_index = view_->GetChildren(parent).size();
  }

  switch (node->which()) {
    case mojom::BookmarkNode::Tag::kUrl: {
      const auto& url_data = node->get_url();
      GURL gurl = url_data->url;
      if (!gurl.is_valid()) {
        return base::unexpected(
            MakeError(mojo_base::mojom::Code::kInvalidArgument, "Invalid URL"));
      }
      auto* new_node = view_->AddURL(parent, visual_index,
                                     base::UTF8ToUTF16(url_data->title), gurl);
      if (!new_node) {
        return base::unexpected(MakeError(mojo_base::mojom::Code::kInternal,
                                          "Failed to create bookmark node"));
      }
      return ConvertNode(new_node);
    }
    case mojom::BookmarkNode::Tag::kFolder: {
      const auto& folder_data = node->get_folder();
      auto* new_node = view_->AddFolder(parent, visual_index,
                                        base::UTF8ToUTF16(folder_data->title));
      if (!new_node) {
        return base::unexpected(MakeError(mojo_base::mojom::Code::kInternal,
                                          "Failed to create bookmark node"));
      }
      return ConvertNode(new_node);
    }
  }
}

mojom::BookmarksService::UpdateBookmarkNodeResult
BookmarksServiceImpl::UpdateBookmarkNode(mojom::BookmarkNodePtr node) {
  if (!CanEditBookmarks()) {
    return base::unexpected(MakeError(mojo_base::mojom::Code::kPermissionDenied,
                                      "Bookmark editing is disabled"));
  }

  if (!node) {
    return base::unexpected(MakeError(mojo_base::mojom::Code::kInvalidArgument,
                                      "Node cannot be null"));
  }

  base::Uuid id;
  switch (node->which()) {
    case mojom::BookmarkNode::Tag::kUrl: {
      const auto& url_data = node->get_url();
      if (!url_data->id.has_value()) {
        return base::unexpected(
            MakeError(mojo_base::mojom::Code::kInvalidArgument,
                      "bookmark id is required"));
      }
      id = url_data->id.value();
      break;
    }
    case mojom::BookmarkNode::Tag::kFolder: {
      const auto& folder_data = node->get_folder();
      if (!folder_data->id.has_value()) {
        return base::unexpected(MakeError(
            mojo_base::mojom::Code::kInvalidArgument, "folder id is required"));
      }
      id = folder_data->id.value();
      break;
    }
  }

  ASSIGN_OR_RETURN(
      const bookmarks::BookmarkNode* model_node, view_->FindNodeByUuid(id),
      &MakeError, mojo_base::mojom::Code::kNotFound, "Bookmark node not found");

  if (IsManagedNode(model_node)) {
    return base::unexpected(MakeError(mojo_base::mojom::Code::kPermissionDenied,
                                      "Cannot update managed node"));
  }

  if (view_->IsPermanentNode(model_node)) {
    return base::unexpected(MakeError(mojo_base::mojom::Code::kInvalidArgument,
                                      "Cannot update permanent node"));
  }

  switch (node->which()) {
    case mojom::BookmarkNode::Tag::kUrl: {
      const auto& url_data = node->get_url();
      GURL gurl = url_data->url;
      if (!gurl.is_valid()) {
        return base::unexpected(
            MakeError(mojo_base::mojom::Code::kInvalidArgument, "Invalid URL"));
      }
      if (model_node->is_folder()) {
        return base::unexpected(
            MakeError(mojo_base::mojom::Code::kInvalidArgument,
                      "Cannot update folder with URL node"));
      }
      view_->SetTitle(model_node, base::UTF8ToUTF16(url_data->title),
                      bookmarks::metrics::BookmarkEditSource::kUser);
      view_->SetURL(model_node, gurl,
                    bookmarks::metrics::BookmarkEditSource::kUser);
      ASSIGN_OR_RETURN(const bookmarks::BookmarkNode* updated_node,
                       view_->FindNodeByUuid(id), &MakeError,
                       mojo_base::mojom::Code::kInternal,
                       "Failed to refetch updated node");
      return ConvertNode(updated_node);
    }
    case mojom::BookmarkNode::Tag::kFolder: {
      if (model_node->is_url()) {
        return base::unexpected(
            MakeError(mojo_base::mojom::Code::kInvalidArgument,
                      "Cannot update URL node with folder node"));
      }
      const auto& folder_data = node->get_folder();
      view_->SetTitle(model_node, base::UTF8ToUTF16(folder_data->title),
                      bookmarks::metrics::BookmarkEditSource::kUser);
      ASSIGN_OR_RETURN(const bookmarks::BookmarkNode* updated_node,
                       view_->FindNodeByUuid(id), &MakeError,
                       mojo_base::mojom::Code::kInternal,
                       "Failed to refetch updated node");
      return ConvertNode(updated_node);
    }
  }
}

mojom::BookmarksService::MoveBookmarkNodeResult
BookmarksServiceImpl::MoveBookmarkNode(const base::Uuid& id,
                                       const base::Uuid& new_parent_id,
                                       std::optional<int32_t> index) {
  if (!CanEditBookmarks()) {
    return base::unexpected(MakeError(mojo_base::mojom::Code::kPermissionDenied,
                                      "Bookmark editing is disabled"));
  }

  ASSIGN_OR_RETURN(
      const bookmarks::BookmarkNode* node, view_->FindNodeByUuid(id),
      &MakeError, mojo_base::mojom::Code::kNotFound, "Bookmark node not found");

  if (IsManagedNode(node)) {
    return base::unexpected(MakeError(mojo_base::mojom::Code::kPermissionDenied,
                                      "Cannot move managed node"));
  }

  if (view_->IsPermanentNode(node)) {
    return base::unexpected(MakeError(mojo_base::mojom::Code::kInvalidArgument,
                                      "Cannot move permanent node"));
  }

  ASSIGN_OR_RETURN(const bookmarks::BookmarkNode* new_parent,
                   view_->FindNodeByUuid(new_parent_id), &MakeError,
                   mojo_base::mojom::Code::kNotFound,
                   "New parent folder not found");

  if (IsRootNode(new_parent)) {
    return base::unexpected(MakeError(
        mojo_base::mojom::Code::kInvalidArgument,
        "Nodes can only be moved under permanent or user folders. The provided "
        "parent is a root node."));
  }

  if (!new_parent->is_folder()) {
    return base::unexpected(MakeError(mojo_base::mojom::Code::kInvalidArgument,
                                      "New parent node is not a folder"));
  }

  if (IsManagedNode(new_parent)) {
    return base::unexpected(
        MakeError(mojo_base::mojom::Code::kPermissionDenied,
                  "Cannot move bookmark into managed folder"));
  }

  if (new_parent->HasAncestor(node)) {
    return base::unexpected(
        MakeError(mojo_base::mojom::Code::kInvalidArgument,
                  "Cannot move folder into itself or a descendant"));
  }

  size_t visual_index;
  if (index.has_value()) {
    if (index.value() < 0 || static_cast<size_t>(index.value()) >
                                 view_->GetChildren(new_parent).size()) {
      return base::unexpected(MakeError(
          mojo_base::mojom::Code::kInvalidArgument, "Index out of range"));
    }
    visual_index = static_cast<size_t>(index.value());
  } else {
    visual_index = view_->GetChildren(new_parent).size();
  }

  view_->Move(node, new_parent, visual_index);

  return std::monostate();
}

mojom::BookmarksService::DeleteBookmarkNodesResult
BookmarksServiceImpl::DeleteBookmarkNodes(const std::vector<base::Uuid>& ids) {
  if (!CanEditBookmarks()) {
    return base::unexpected(MakeError(mojo_base::mojom::Code::kPermissionDenied,
                                      "Bookmark editing is disabled"));
  }

  if (ids.empty()) {
    return std::monostate();
  }

  std::vector<const bookmarks::BookmarkNode*> pruned_nodes;
  {
    absl::flat_hash_set<const bookmarks::BookmarkNode*> requested;
    requested.reserve(ids.size());
    std::vector<const bookmarks::BookmarkNode*> nodes_to_remove;
    nodes_to_remove.reserve(ids.size());
    for (const auto& id : ids) {
      ASSIGN_OR_RETURN(const bookmarks::BookmarkNode* node,
                       view_->FindNodeByUuid(id), &MakeError,
                       mojo_base::mojom::Code::kNotFound,
                       "Bookmark node not found");

      if (IsManagedNode(node)) {
        return base::unexpected(
            MakeError(mojo_base::mojom::Code::kPermissionDenied,
                      "Cannot delete managed node"));
      }

      if (view_->IsPermanentNode(node)) {
        return base::unexpected(
            MakeError(mojo_base::mojom::Code::kInvalidArgument,
                      "Cannot delete permanent node"));
      }
      if (requested.insert(node).second) {
        nodes_to_remove.push_back(node);
      }
    }

    // Drop any node whose ancestor is also being deleted so
    // `BookmarksView::RemoveNodes()` never dereferences a node freed by an
    // earlier removal in the same batch. Hash lookups keep this O(n * depth)
    // for renderer-supplied input while preserving first-occurrence order.
    // Scoping `requested` and `nodes_to_remove` ensures neither container holds
    // dangling node pointers after `RemoveNodes()` runs.
    pruned_nodes.reserve(nodes_to_remove.size());
    for (const bookmarks::BookmarkNode* node : nodes_to_remove) {
      bool has_requested_ancestor = false;
      for (const bookmarks::BookmarkNode* ancestor = node->parent(); ancestor;
           ancestor = ancestor->parent()) {
        if (requested.contains(ancestor)) {
          has_requested_ancestor = true;
          break;
        }
      }
      if (!has_requested_ancestor) {
        pruned_nodes.push_back(node);
      }
    }
  }

  CHECK(!pruned_nodes.empty());
  view_->RemoveNodes(pruned_nodes,
                     bookmarks::metrics::BookmarkEditSource::kUser, FROM_HERE);

  return std::monostate();
}

void BookmarksServiceImpl::OnBookmarksEvents(
    BookmarksView* view,
    const std::vector<mojom::BookmarksEventPtr>& events) {
  CHECK_EQ(view, view_.get());
  BroadcastEvents(events);
}

void BookmarksServiceImpl::OnBookmarksViewBeingDeleted(BookmarksView* view) {
  CHECK_EQ(view, view_.get());
}

void BookmarksServiceImpl::BroadcastEvents(
    const std::vector<mojom::BookmarksEventPtr>& events) {
  for (auto& observer : observers_) {
    observer->OnBookmarksEvents(
        base::ToVector(events, &mojom::BookmarksEventPtr::Clone));
  }
}

}  // namespace bookmarks_api
