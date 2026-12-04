// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_JS_MESSAGING_WEB_FRAME_TREE_DETAILS_H_
#define IOS_WEB_JS_MESSAGING_WEB_FRAME_TREE_DETAILS_H_

#import <map>
#import <string>

#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"

namespace web {

class WebFrame;

// Internal representation of the tree hierarchy relationships (parent and
// child frames) for a `WebFrame` instance.
class WebFrameTreeDetails {
 public:
  explicit WebFrameTreeDetails(WebFrame* owner_frame);
  ~WebFrameTreeDetails();

  WebFrameTreeDetails(const WebFrameTreeDetails&) = delete;
  WebFrameTreeDetails& operator=(const WebFrameTreeDetails&) = delete;

  // Returns the `WebFrame` associated with this tree node.
  WebFrame* GetFrame() const;

  // Returns the parent frame tree node, or `nullptr` if this is the root/main
  // frame or if the parent is unknown.
  WebFrameTreeDetails* GetParent() const;

  // Returns the map of direct child frame tree nodes keyed by frame ID.
  const std::map<std::string, base::WeakPtr<WebFrameTreeDetails>>& GetChildren()
      const;

  // Returns the direct child frame tree node with `frame_id`, or `nullptr` if
  // not found.
  WebFrameTreeDetails* GetChildFrameWithId(const std::string& frame_id) const;

  // Returns the direct child `WebFrameTreeDetails` associated with `token`, or
  // `nullptr` if not found.
  WebFrameTreeDetails* GetChildFrameWithToken(const std::string& token) const;

  // Adds `child_frame_tree` as a child of this node and sets its parent to
  // this. If `parent_child_token` is non-empty, maps it to `child_frame_tree`.
  // Ignores calls that would create a cycle in the tree.
  void AddChildFrame(WebFrameTreeDetails* child_frame_tree,
                     const std::string& parent_child_token);

 private:
  // Removes `child_frame_tree` from the children of this node.
  void RemoveChildFrame(WebFrameTreeDetails* child_frame_tree);

  // Sets the parent frame tree node for this node. Reparenting or removing
  // the parent is not supported.
  void SetParentFrame(base::WeakPtr<WebFrameTreeDetails> parent_frame_tree);

  // The frame that owns this WebFrameTreeDetails instance.
  const raw_ptr<WebFrame> owner_frame_ = nullptr;

  // The parent frame tree node of this frame.
  base::WeakPtr<WebFrameTreeDetails> parent_frame_tree_;

  // The child frame tree nodes of this frame keyed by frame ID.
  std::map<std::string, base::WeakPtr<WebFrameTreeDetails>> child_frame_trees_;

  // Map of parent-child token to child frame tree node.
  std::map<std::string, base::WeakPtr<WebFrameTreeDetails>>
      child_tokens_to_frame_tree_;

  // The token that links this frame to its parent frame, if any.
  std::string parent_child_token_;

  base::WeakPtrFactory<WebFrameTreeDetails> weak_ptr_factory_{this};
};

}  // namespace web

#endif  // IOS_WEB_JS_MESSAGING_WEB_FRAME_TREE_DETAILS_H_
