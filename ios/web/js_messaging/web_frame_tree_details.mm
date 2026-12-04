// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/js_messaging/web_frame_tree_details.h"

#import <utility>

#import "base/check.h"
#import "base/check_op.h"
#import "base/strings/string_util.h"
#import "ios/web/public/js_messaging/web_frame.h"

namespace web {

WebFrameTreeDetails::WebFrameTreeDetails(WebFrame* owner_frame)
    : owner_frame_(owner_frame) {
  CHECK(owner_frame_);
}

WebFrameTreeDetails::~WebFrameTreeDetails() {
  if (parent_frame_tree_) {
    parent_frame_tree_->RemoveChildFrame(this);
  }
}

WebFrame* WebFrameTreeDetails::GetFrame() const {
  return owner_frame_;
}

WebFrameTreeDetails* WebFrameTreeDetails::GetParent() const {
  return parent_frame_tree_.get();
}

const std::map<std::string, base::WeakPtr<WebFrameTreeDetails>>&
WebFrameTreeDetails::GetChildren() const {
  return child_frame_trees_;
}

WebFrameTreeDetails* WebFrameTreeDetails::GetChildFrameWithId(
    const std::string& frame_id) const {
  auto it = child_frame_trees_.find(base::ToLowerASCII(frame_id));
  if (it != child_frame_trees_.end()) {
    return it->second.get();
  }
  return nullptr;
}

WebFrameTreeDetails* WebFrameTreeDetails::GetChildFrameWithToken(
    const std::string& token) const {
  auto it = child_tokens_to_frame_tree_.find(token);
  if (it != child_tokens_to_frame_tree_.end()) {
    return it->second.get();
  }
  return nullptr;
}

void WebFrameTreeDetails::AddChildFrame(WebFrameTreeDetails* child_frame_tree,
                                        const std::string& parent_child_token) {
  CHECK(child_frame_tree);
  CHECK(child_frame_tree->GetFrame());
  for (const WebFrameTreeDetails* ancestor = this; ancestor;
       ancestor = ancestor->GetParent()) {
    if (ancestor == child_frame_tree) {
      return;
    }
  }
  child_frame_tree->SetParentFrame(weak_ptr_factory_.GetWeakPtr());

  const std::string child_frame_id =
      base::ToLowerASCII(child_frame_tree->GetFrame()->GetFrameId());
  if (!parent_child_token.empty()) {
    const std::string& previous_token = child_frame_tree->parent_child_token_;
    if (!previous_token.empty() && previous_token != parent_child_token) {
      auto prev_it = child_tokens_to_frame_tree_.find(previous_token);
      if (prev_it != child_tokens_to_frame_tree_.end() &&
          prev_it->second.get() == child_frame_tree) {
        child_tokens_to_frame_tree_.erase(prev_it);
      }
    }
    child_tokens_to_frame_tree_[parent_child_token] =
        child_frame_tree->weak_ptr_factory_.GetWeakPtr();
    child_frame_tree->parent_child_token_ = parent_child_token;
  }
  auto it = child_frame_trees_.find(child_frame_id);
  if (it != child_frame_trees_.end() && it->second.get() == child_frame_tree) {
    return;
  }
  child_frame_trees_[child_frame_id] =
      child_frame_tree->weak_ptr_factory_.GetWeakPtr();
}

void WebFrameTreeDetails::RemoveChildFrame(
    WebFrameTreeDetails* child_frame_tree) {
  CHECK(child_frame_tree);
  CHECK(child_frame_tree->GetFrame());
  const std::string child_frame_id =
      base::ToLowerASCII(child_frame_tree->GetFrame()->GetFrameId());
  auto it = child_frame_trees_.find(child_frame_id);
  if (it != child_frame_trees_.end() && it->second.get() == child_frame_tree) {
    child_frame_trees_.erase(it);
  }
  if (!child_frame_tree->parent_child_token_.empty()) {
    auto token_it =
        child_tokens_to_frame_tree_.find(child_frame_tree->parent_child_token_);
    if (token_it != child_tokens_to_frame_tree_.end() &&
        token_it->second.get() == child_frame_tree) {
      child_tokens_to_frame_tree_.erase(token_it);
    }
  }
}

void WebFrameTreeDetails::SetParentFrame(
    base::WeakPtr<WebFrameTreeDetails> parent_frame_tree) {
  CHECK(parent_frame_tree);
  CHECK_NE(parent_frame_tree.get(), this);
  CHECK(!parent_frame_tree_ ||
        parent_frame_tree_.get() == parent_frame_tree.get());
  parent_frame_tree_ = std::move(parent_frame_tree);
}

}  // namespace web
