// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_ACCESSIBILITY_WEB_CONTENTS_ACCESSIBILITY_STATIC_TREE_H_
#define CONTENT_BROWSER_ACCESSIBILITY_WEB_CONTENTS_ACCESSIBILITY_STATIC_TREE_H_

#include <cstdint>
#include <memory>

#include "base/sequence_checker.h"
#include "content/browser/accessibility/web_contents_accessibility_helper.h"
#include "content/common/content_export.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "ui/accessibility/ax_node_id_forward.h"
#include "ui/accessibility/platform/ax_node_id_delegate.h"
#include "ui/accessibility/platform/ax_unique_id.h"

namespace ui {
struct AXTreeUpdate;
}  // namespace ui

namespace content {

class BrowserAccessibilityManagerAndroid;

// Delegate for a static accessibility tree initialized via `initWithAXTree`
// (such as Paint Preview or frozen tabs) with no live `WebContents`. This is
// distinct from Android's Assist `requestAccessibilitySnapshot()` API. Owned by
// the Java `WebContentsAccessibilityImpl` and destroyed via
// `OnJavaObjectDeleteEarly()`.
class CONTENT_EXPORT WebContentsAccessibilityStaticTree final
    : public WebContentsAccessibilityHelper::Delegate,
      public ui::AXNodeIdDelegate {
 public:
  // Borrows `ax_tree_snapshot` without taking ownership.
  explicit WebContentsAccessibilityStaticTree(
      const ui::AXTreeUpdate* ax_tree_snapshot);

  WebContentsAccessibilityStaticTree(
      const WebContentsAccessibilityStaticTree&) = delete;
  WebContentsAccessibilityStaticTree& operator=(
      const WebContentsAccessibilityStaticTree&) = delete;

  ~WebContentsAccessibilityStaticTree() override;

  WebContentsAccessibilityHelper& helper() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return helper_;
  }

  // WebContentsAccessibilityHelper::Delegate:
  BrowserAccessibilityManagerAndroid* GetRootBrowserAccessibilityManager()
      const override;
  ui::AXMode GetAccessibilityModeForMetrics() const override;
  void OnJavaObjectDeleteEarly() override;

  // ui::AXNodeIdDelegate:
  ui::AXPlatformNodeId GetOrCreateAXNodeUniqueId(
      ui::AXNodeID ax_node_id) override;
  void OnAXNodeDeleted(ui::AXNodeID ax_node_id) override;

 private:
  SEQUENCE_CHECKER(sequence_checker_);

  // Member order matters (destroyed bottom to top): `root_manager_` must be
  // destroyed first so node deletions still find `ax_unique_ids_` and
  // `helper_`'s weak pointers, followed by `helper_` notifying Java, then
  // `ax_unique_ids_`.
  absl::flat_hash_map<ui::AXNodeID, ui::AXUniqueId> ax_unique_ids_
      GUARDED_BY_CONTEXT(sequence_checker_);
  WebContentsAccessibilityHelper helper_ GUARDED_BY_CONTEXT(sequence_checker_){
      *this};
  std::unique_ptr<BrowserAccessibilityManagerAndroid> root_manager_
      GUARDED_BY_CONTEXT(sequence_checker_);
};

}  // namespace content

#endif  // CONTENT_BROWSER_ACCESSIBILITY_WEB_CONTENTS_ACCESSIBILITY_STATIC_TREE_H_
