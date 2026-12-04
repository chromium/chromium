// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_JS_MESSAGING_WEB_FRAMES_MANAGER_TREE_DETAILS_H_
#define IOS_WEB_JS_MESSAGING_WEB_FRAMES_MANAGER_TREE_DETAILS_H_

#import <map>
#import <string>

#import "base/memory/raw_ptr.h"

namespace web {

class WebFramesManagerImpl;

// Manages transient parent-child tokens and links WebFrames into a frame tree
// hierarchy for a WebFramesManagerImpl instance. Establishing a parent-child
// link requires both the parent and child WebFrames to be available in the
// manager and both the parent and child token registrations to have been
// received (in any order).
class WebFramesManagerTreeDetails {
 public:
  explicit WebFramesManagerTreeDetails(WebFramesManagerImpl* manager);
  ~WebFramesManagerTreeDetails();

  WebFramesManagerTreeDetails(const WebFramesManagerTreeDetails&) = delete;
  WebFramesManagerTreeDetails& operator=(const WebFramesManagerTreeDetails&) =
      delete;

  // Registers a parent frame ID for a parent-child token.
  void RegisterParentForParentChildToken(const std::string& parent_child_token,
                                         const std::string& parent_frame_id);

  // Registers a child frame ID for a parent-child token.
  void RegisterChildForParentChildToken(const std::string& parent_child_token,
                                        const std::string& child_frame_id);

  // Attempts to link any pending token registrations involving `frame_id`.
  void OnFrameAdded(const std::string& frame_id);

  // Cleans up any pending token mappings associated with `frame_id`.
  void OnFrameRemoved(const std::string& frame_id);

  // Clears all pending parent and child token mappings.
  void RemoveAllPendingTokens();

 private:
  // Attempts to link the parent and child frames registered for
  // `parent_child_token`.
  void TryLinkFrames(const std::string& parent_child_token);

  // The WebFramesManagerImpl that owns this tree details.
  const raw_ptr<WebFramesManagerImpl> manager_ = nullptr;

  // Pending parent-child token mappings to frame IDs. Frame IDs are stored
  // instead of `WebFrame*` because tokens may arrive before the corresponding
  // `WebFrame` is added to `manager_`.
  std::map<std::string, std::string> pending_parents_;
  std::map<std::string, std::string> pending_children_;
};

}  // namespace web

#endif  // IOS_WEB_JS_MESSAGING_WEB_FRAMES_MANAGER_TREE_DETAILS_H_
