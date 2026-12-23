// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/accessibility/web_contents_accessibility_static_tree.h"

#include <memory>

#include "base/check.h"
#include "content/browser/accessibility/browser_accessibility_manager_android.h"
#include "content/browser/accessibility/browser_accessibility_state_impl.h"
#include "ui/accessibility/ax_tree_update.h"

namespace content {

WebContentsAccessibilityStaticTree::WebContentsAccessibilityStaticTree(
    const ui::AXTreeUpdate* ax_tree_snapshot) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(ax_tree_snapshot);
  root_manager_ = std::make_unique<BrowserAccessibilityManagerAndroid>(
      *ax_tree_snapshot, helper_.GetWeakPtr(), *this, nullptr);
  root_manager_->BuildAXTreeHitTestCache();
}

WebContentsAccessibilityStaticTree::~WebContentsAccessibilityStaticTree() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

BrowserAccessibilityManagerAndroid*
WebContentsAccessibilityStaticTree::GetRootBrowserAccessibilityManager() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return root_manager_.get();
}

ui::AXMode WebContentsAccessibilityStaticTree::GetAccessibilityModeForMetrics()
    const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return BrowserAccessibilityStateImpl::GetInstance()->GetAccessibilityMode();
}

void WebContentsAccessibilityStaticTree::OnJavaObjectDeleteEarly() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  delete this;
}

ui::AXPlatformNodeId
WebContentsAccessibilityStaticTree::GetOrCreateAXNodeUniqueId(
    ui::AXNodeID ax_node_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto [iter, inserted] =
      ax_unique_ids_.try_emplace(ax_node_id, ui::AXUniqueId::CreateInvalid());
  if (inserted) {
    iter->second = ui::AXUniqueId::Create();
  }
  return iter->second;
}

void WebContentsAccessibilityStaticTree::OnAXNodeDeleted(
    ui::AXNodeID ax_node_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ax_unique_ids_.erase(ax_node_id);
}

}  // namespace content
