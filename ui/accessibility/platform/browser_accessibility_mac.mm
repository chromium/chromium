// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ui/accessibility/platform/browser_accessibility_mac.h"

#import <Cocoa/Cocoa.h>

#include "base/apple/foundation_util.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_policy.h"
#import "base/task/single_thread_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "ui/accessibility/accessibility_features.h"
#import "ui/accessibility/platform/browser_accessibility_cocoa.h"
#include "ui/accessibility/platform/browser_accessibility_manager_mac.h"

namespace ui {

namespace {

bool IsPresentationalButtonDescendant(const BrowserAccessibility& node) {
  if (node.IsText()) {
    return true;
  }

  const AXNodeData& data = node.GetData();
  if (data.IsTextField()) {
    return false;
  }
  if (data.HasStringAttribute(ax::mojom::StringAttribute::kChildTreeId)) {
    return false;
  }
  if (data.IsClickable() || data.HasState(ax::mojom::State::kFocusable)) {
    return false;
  }
  if (data.IsRangeValueSupported()) {
    return false;
  }

  for (const auto& child : node.PlatformChildren()) {
    if (!IsPresentationalButtonDescendant(child)) {
      return false;
    }
  }

  return true;
}

bool HasOnlyPresentationalButtonDescendants(
    const BrowserAccessibility& button) {
  for (auto it = button.InternalChildrenBegin();
       it != button.InternalChildrenEnd(); ++it) {
    if (!IsPresentationalButtonDescendant(*it.get())) {
      return false;
    }
  }

  return true;
}

}  // namespace

// static
std::unique_ptr<BrowserAccessibility> BrowserAccessibility::Create(
    BrowserAccessibilityManager* manager,
    AXNode* node) {
  return base::WrapUnique(new BrowserAccessibilityMac(manager, node));
}

BrowserAccessibilityMac::BrowserAccessibilityMac(
    BrowserAccessibilityManager* manager,
    AXNode* node)
    : BrowserAccessibility(manager, node) {}

BrowserAccessibilityMac::~BrowserAccessibilityMac() = default;

BrowserAccessibilityCocoa* BrowserAccessibilityMac::GetNativeWrapper() const {
  return platform_node_ ? static_cast<BrowserAccessibilityCocoa*>(
                              platform_node()->GetNativeWrapper())
                        : nullptr;
}

void BrowserAccessibilityMac::OnDataChanged() {
  const bool had_native_wrapper = GetNativeWrapper() != nil;
  BrowserAccessibility::OnDataChanged();
  if (had_native_wrapper && GetNativeWrapper() &&
      !features::IsMacAccessibilityOptimizeChildrenChangedEnabled()) {
    [GetNativeWrapper() childrenChanged];
  }
}

void BrowserAccessibilityMac::UpdatePlatformNode() {
  if (!ShouldHavePlatformNode()) {
    platform_node_.reset();
    return;
  }
  if (!GetNativeWrapper()) {
    CreatePlatformNodes();
  }
}

// Replace a native object and refocus if it had focus.
// This will force VoiceOver to re-announce it, and refresh Braille output.
void BrowserAccessibilityMac::ReplaceNativeObject() {
  // Since our native wrapper is owned by a platform node, in order to replace
  // the wrapper, a platform node should always be present. In other words, we
  // could have never called this method without a platform node having been
  // created.
  if (!platform_node_) {
    NOTREACHED() << "No platform node exists, so there should not be any "
                    "native wrapper to replace.";
  }

  // We need to keep the old native wrapper alive until we set up the new one
  // because we need to retrieve some information from the old wrapper in order
  // to add it to the new one, e.g. its list of children.
  AXPlatformNodeCocoa* old_native_obj = platform_node()->ReleaseNativeWrapper();

  // We should have never called this method if a native wrapper has not been
  // created, but keep a null check just in case.
  if (!old_native_obj) {
    NOTREACHED() << "No native wrapper exists, so there is nothing to replace.";
  }

  // Replace child in parent.
  BrowserAccessibility* parent = PlatformGetParent();
  if (!parent)
    return;

  // Re-create native wrapper and also take ownership of that wrapper in
  // `platform_node_` relinquishing the ownership of the old wrapper.
  BrowserAccessibilityCocoa* new_native_obj = CreateNativeWrapper();

  // Rebuild children to pick up a newly created cocoa object.
  BrowserAccessibilityCocoa* parent_native =
      base::apple::ObjCCast<BrowserAccessibilityCocoa>(
          parent->GetNativeViewAccessible().Get());
  [parent_native childrenChanged];

  // If focused, fire a focus notification on the new native object.
  if (manager_->GetFocus() == this) {
    NSAccessibilityPostNotification(
        new_native_obj, NSAccessibilityFocusedUIElementChangedNotification);
  }

  // Detach the old native wrapper to avoid UAF, but suppress the notification
  // so it won't interfere the VO changing focus to the new native object.
  [old_native_obj detachAndNotifyDestroyed:NO];
  // Postpone the old native wrapper destruction. It will be destroyed after
  // a delay so that VO is securely on the new focus first (otherwise the focus
  // event will not be announced).
  // We use 1000ms; however, this magic number isn't necessary to avoid
  // use-after-free or anything scary like that. The worst case scenario if this
  // gets destroyed too early is that VoiceOver announces the wrong thing once.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(
          [](AXPlatformNodeCocoa* destroyed) {
            if (destroyed) {
              NSAccessibilityPostNotification(
                  destroyed, NSAccessibilityUIElementDestroyedNotification);
            }
          },
          old_native_obj),
      base::Milliseconds(1000));
}

size_t BrowserAccessibilityMac::PlatformChildCount() const {
  size_t child_count = BrowserAccessibility::PlatformChildCount();

  // If this is a table, include the extra fake nodes generated by
  // AXTableInfo, for the column nodes and the table header container, all of
  // which are only important on macOS.
  const std::vector<raw_ptr<AXNode, DanglingUntriaged>>* extra_mac_nodes =
      node()->GetExtraMacNodes();
  if (!extra_mac_nodes)
    return child_count;

  return child_count + extra_mac_nodes->size();
}

BrowserAccessibility* BrowserAccessibilityMac::PlatformGetChild(
    size_t child_index) const {
  if (child_index < BrowserAccessibility::PlatformChildCount())
    return BrowserAccessibility::PlatformGetChild(child_index);

  if (child_index >= PlatformChildCount())
    return nullptr;

  // If this is a table, include the extra fake nodes generated by
  // AXTableInfo, for the column nodes and the table header container, all of
  // which are only important on macOS.
  const std::vector<raw_ptr<AXNode, DanglingUntriaged>>* extra_mac_nodes =
      node()->GetExtraMacNodes();
  if (!extra_mac_nodes || extra_mac_nodes->empty())
    return nullptr;

  child_index -= BrowserAccessibility::PlatformChildCount();
  if (child_index < extra_mac_nodes->size())
    return manager_->GetFromAXNode((*extra_mac_nodes)[child_index]);

  return nullptr;
}

bool BrowserAccessibilityMac::IsLeaf() const {
  if (IsIgnored()) {
    return BrowserAccessibility::IsLeaf();
  }
  if (BrowserAccessibility::IsLeaf()) {
    return true;
  }

  // TODO(https://github.com/w3c/aria/issues/2856): Reassess how buttons with
  // non-presentational descendants are detected and treated, and whether this
  // behavior should be platform-agnostic, once the standards discussion is
  // resolved.
  return GetRole() == ax::mojom::Role::kButton &&
         HasOnlyPresentationalButtonDescendants(*this);
}

BrowserAccessibility* BrowserAccessibilityMac::PlatformGetFirstChild() const {
  return PlatformGetChild(0);
}

BrowserAccessibility* BrowserAccessibilityMac::PlatformGetLastChild() const {
  const std::vector<raw_ptr<AXNode, DanglingUntriaged>>* extra_mac_nodes =
      node()->GetExtraMacNodes();
  if (extra_mac_nodes && !extra_mac_nodes->empty())
    return manager_->GetFromAXNode(extra_mac_nodes->back());
  return BrowserAccessibility::PlatformGetLastChild();
}

BrowserAccessibility* BrowserAccessibilityMac::PlatformGetNextSibling() const {
  BrowserAccessibility* parent = PlatformGetParent();
  if (parent) {
    size_t next_child_index =
        node()->GetUnignoredIndexInParentCrossingTreeBoundary() + 1;
    if (next_child_index >= parent->InternalChildCount() &&
        next_child_index < parent->PlatformChildCount()) {
      // Get the extra_mac_node.
      return parent->PlatformGetChild(next_child_index);
    } else if (next_child_index >= parent->PlatformChildCount()) {
      return nullptr;
    }
  }
  return BrowserAccessibility::PlatformGetNextSibling();
}

BrowserAccessibility* BrowserAccessibilityMac::PlatformGetPreviousSibling()
    const {
  BrowserAccessibility* parent = PlatformGetParent();
  if (parent) {
    size_t child_index =
        node()->GetUnignoredIndexInParentCrossingTreeBoundary();
    if (child_index > parent->InternalChildCount() &&
        child_index <= parent->PlatformChildCount()) {
      // Get the extra_mac_node.
      return parent->PlatformGetChild(child_index - 1);
    } else if (child_index == 0) {
      return nullptr;
    }
  }
  return BrowserAccessibility::PlatformGetPreviousSibling();
}

gfx::NativeViewAccessible BrowserAccessibilityMac::GetNativeViewAccessible() {
  return gfx::NativeViewAccessible(GetNativeWrapper());
}

gfx::NativeViewAccessible BrowserAccessibilityMac::GetNSWindow() {
  id window = [GetNativeWrapper() window];
  return gfx::NativeViewAccessible(window);
}

AXPlatformNode* BrowserAccessibilityMac::GetAXPlatformNode() const {
  return platform_node_.get();
}

void BrowserAccessibilityMac::CreatePlatformNodes() {
  CHECK(!platform_node_, base::NotFatalUntil::M163);
  platform_node_ = AXPlatformNode::Create(*this);
  CreateNativeWrapper();
}

BrowserAccessibilityCocoa* BrowserAccessibilityMac::CreateNativeWrapper() {
  CHECK(platform_node_, base::NotFatalUntil::M163);

  BrowserAccessibilityCocoa* node_cocoa =
      [[BrowserAccessibilityCocoa alloc] initWithObject:this
                                       withPlatformNode:platform_node()];

  platform_node()->SetNativeWrapper(node_cocoa);
  return node_cocoa;
}

}  // namespace ui
