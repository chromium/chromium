// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/css/style_traversal_root.h"

#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/node_traversal.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_recalc_in_progress_scope.h"

namespace blink {

void StyleTraversalRoot::Update(ContainerNode* common_ancestor,
                                Node* dirty_node,
                                Node* fallback_root) {
  DCHECK(dirty_node);
  DCHECK(dirty_node->isConnected());
#if DCHECK_IS_ON()
  DCHECK(!fallback_root ||
         IsInclusiveDescendantOf(*dirty_node, *fallback_root));
#endif
  AssertRootNodeInvariants();

  if (!common_ancestor) {
    // This is either first dirty node in which case we are using it as a
    // single root, or the document/documentElement which we set as a common
    // root. If `dirty_node` already has child-dirty bits set (e.g., from a
    // display-locked or moveBefore() subtree), clean descendants may already
    // have child-dirty bits set, so it must be a common root rather than a
    // single root.
    //
    // TODO(futhark): Disallow Document as the root. All traversals start at
    // the RootElement().
    Element* document_element = dirty_node->GetDocument().documentElement();
    if (dirty_node->IsDocumentNode() ||
        (root_node_ && dirty_node == document_element)) {
      root_type_ = RootType::kCommonRoot;
    } else {
      DCHECK(!document_element ||
             (!root_node_ && root_type_ == RootType::kSingleRoot));
      if (IsChildDirty(*dirty_node)) {
        root_type_ = RootType::kCommonRoot;
      }
    }
    root_node_ = dirty_node;
    AssertRootNodeInvariants();
    return;
  }

  DCHECK(root_node_);
#if DCHECK_IS_ON()
  DCHECK(Parent(*dirty_node));
  DCHECK(!IsDirty(*Parent(*dirty_node)) || IsChildDirty(*dirty_node));
#endif  // DCHECK_IS_ON()
  if (common_ancestor == root_node_ || IsDirty(*common_ancestor)) {
    // If our common ancestor candidate is dirty, we are a descendant of the
    // current root node.
    root_type_ = RootType::kCommonRoot;
    return;
  }
  if (root_type_ == RootType::kCommonRoot) {
    // We already have a common root and we don't know if the common ancestor is
    // a descendent or ancestor of the current root. Fall back to
    // `fallback_root` if provided, or make the document the root node.
    root_node_ =
        fallback_root ? fallback_root : &common_ancestor->GetDocument();
    AssertRootNodeInvariants();
    return;
  }
  root_node_ = common_ancestor;
  root_type_ = RootType::kCommonRoot;
}

#if DCHECK_IS_ON()
bool StyleTraversalRoot::IsModifyingFlatTree() const {
  DCHECK(root_node_);
  return root_node_->GetDocument().GetStyleEngine().InDOMRemoval() ||
         SlotAssignmentRecalcInProgressScope::IsActive();
}

bool StyleTraversalRoot::IsInclusiveDescendantOf(const Node& node,
                                                 const Node& ancestor) const {
  if (ancestor.IsDocumentNode()) {
    return &node.GetDocument() == &ancestor;
  }
  for (const Node* current = &node; current; current = Parent(*current)) {
    if (current == &ancestor) {
      return true;
    }
  }
  return false;
}
#endif

}  // namespace blink
