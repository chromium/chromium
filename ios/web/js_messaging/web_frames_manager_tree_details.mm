// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/js_messaging/web_frames_manager_tree_details.h"

#import <utility>
#import <vector>

#import "base/check.h"
#import "base/strings/string_util.h"
#import "ios/web/js_messaging/web_frame_internal.h"
#import "ios/web/js_messaging/web_frame_tree_details.h"
#import "ios/web/js_messaging/web_frames_manager_impl.h"
#import "ios/web/public/js_messaging/web_frame.h"

namespace web {

WebFramesManagerTreeDetails::WebFramesManagerTreeDetails(
    WebFramesManagerImpl* manager)
    : manager_(manager) {
  CHECK(manager_);
}

WebFramesManagerTreeDetails::~WebFramesManagerTreeDetails() = default;

void WebFramesManagerTreeDetails::RegisterParentForParentChildToken(
    const std::string& parent_child_token,
    const std::string& parent_frame_id) {
  if (parent_child_token.empty() || parent_frame_id.empty()) {
    return;
  }

  // Ignore duplicate registrations if the parent already has a child linked
  // with this token (e.g., on `getExistingFrames()` or `document.open()`).
  if (WebFrame* parent_frame = manager_->GetFrameWithId(parent_frame_id)) {
    WebFrameTreeDetails* parent_tree =
        parent_frame->GetWebFrameInternal()->GetFrameTreeDetails();
    CHECK(parent_tree);
    if (parent_tree->GetChildFrameWithToken(parent_child_token)) {
      return;
    }
  }

  // Normalize to lowercase to match `OnFrameAdded()` and `OnFrameRemoved()`.
  pending_parents_[parent_child_token] = base::ToLowerASCII(parent_frame_id);
  TryLinkFrames(parent_child_token);
}

void WebFramesManagerTreeDetails::RegisterChildForParentChildToken(
    const std::string& parent_child_token,
    const std::string& child_frame_id) {
  if (parent_child_token.empty() || child_frame_id.empty()) {
    return;
  }

  // Ignore duplicate registrations if the child is already linked to a parent
  // (e.g., on `getExistingFrames()` or `document.open()`).
  if (WebFrame* child_frame = manager_->GetFrameWithId(child_frame_id)) {
    WebFrameTreeDetails* child_tree =
        child_frame->GetWebFrameInternal()->GetFrameTreeDetails();
    CHECK(child_tree);
    if (child_tree->GetParent()) {
      return;
    }
  }

  // Normalize to lowercase to match `OnFrameAdded()` and `OnFrameRemoved()`.
  pending_children_[parent_child_token] = base::ToLowerASCII(child_frame_id);
  TryLinkFrames(parent_child_token);
}

void WebFramesManagerTreeDetails::OnFrameAdded(const std::string& frame_id) {
  if (pending_parents_.empty() || pending_children_.empty()) {
    return;
  }

  std::string normalized_id = base::ToLowerASCII(frame_id);
  std::vector<std::string> tokens_to_link;
  for (const auto& [token, parent_id] : pending_parents_) {
    auto child_it = pending_children_.find(token);
    if (child_it != pending_children_.end() &&
        (parent_id == normalized_id || child_it->second == normalized_id)) {
      tokens_to_link.push_back(token);
    }
  }
  for (const std::string& token : tokens_to_link) {
    TryLinkFrames(token);
  }
}

void WebFramesManagerTreeDetails::OnFrameRemoved(const std::string& frame_id) {
  if (pending_parents_.empty() && pending_children_.empty()) {
    return;
  }

  std::string normalized_id = base::ToLowerASCII(frame_id);
  std::erase_if(pending_parents_, [&normalized_id](const auto& item) {
    return item.second == normalized_id;
  });
  std::erase_if(pending_children_, [&normalized_id](const auto& item) {
    return item.second == normalized_id;
  });
}

void WebFramesManagerTreeDetails::RemoveAllPendingTokens() {
  pending_parents_.clear();
  pending_children_.clear();
}

void WebFramesManagerTreeDetails::TryLinkFrames(
    const std::string& parent_child_token) {
  auto parent_it = pending_parents_.find(parent_child_token);
  auto child_it = pending_children_.find(parent_child_token);
  if (parent_it == pending_parents_.end() ||
      child_it == pending_children_.end()) {
    return;
  }

  WebFrame* parent_frame = manager_->GetFrameWithId(parent_it->second);
  WebFrame* child_frame = manager_->GetFrameWithId(child_it->second);
  if (!parent_frame || !child_frame) {
    // Keep both entries pending until the missing frame becomes available via
    // `OnFrameAdded()`.
    return;
  }

  WebFrameTreeDetails* parent_tree =
      parent_frame->GetWebFrameInternal()->GetFrameTreeDetails();
  WebFrameTreeDetails* child_tree =
      child_frame->GetWebFrameInternal()->GetFrameTreeDetails();
  CHECK(parent_tree);
  CHECK(child_tree);
  pending_parents_.erase(parent_it);
  pending_children_.erase(child_it);

  if (child_frame->IsMainFrame()) {
    // Defensive check against unexpected registrations linking the main frame
    // as a child.
    return;
  }
  if (child_tree->GetParent() && child_tree->GetParent() != parent_tree) {
    return;
  }

  parent_tree->AddChildFrame(child_tree, parent_child_token);
}

}  // namespace web
