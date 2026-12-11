// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_collection_z_order_manager.h"

#include <algorithm>

#include "base/check.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/views/view_hierarchy_changed_details.h"
#include "ui/views/view_utils.h"

DEFINE_UI_CLASS_PROPERTY_TYPE(TabCollectionZOrderManager::ZOrderLevel)

DEFINE_UI_CLASS_PROPERTY_KEY(TabCollectionZOrderManager::ZOrderLevel,
                             kTabZOrderKey,
                             TabCollectionZOrderManager::ZOrderLevel::kDefault)

namespace {

bool SubtreeHasLayer(const views::View* view) {
  return view->layer() ||
         std::ranges::any_of(view->children(), &SubtreeHasLayer);
}

}  // namespace

TabCollectionZOrderManager::ChildObserver::ChildObserver(
    TabCollectionZOrderManager& owner)
    : owner_(owner) {
  observation_.Observe(&owner);
}

TabCollectionZOrderManager::ChildObserver::~ChildObserver() = default;

void TabCollectionZOrderManager::ChildObserver::OnChildViewRemoved(
    views::View* observed_view,
    views::View* child) {
  owner_->ClearZOrderCache();
}

void TabCollectionZOrderManager::ChildObserver::OnChildViewReordered(
    views::View* observed_view,
    views::View* child) {
  owner_->ClearZOrderCache();
}

TabCollectionZOrderManager::TabCollectionZOrderManager(Delegate* delegate)
    : delegate_(delegate) {}

TabCollectionZOrderManager::~TabCollectionZOrderManager() = default;

void TabCollectionZOrderManager::InvalidateZOrder() {
  ClearZOrderCache();
  const bool notified_parent = UpdateOwnZOrderProperty();
  if ((layer() || !notified_parent) &&
      std::ranges::any_of(children(), &SubtreeHasLayer)) {
    ReorderLayers();
  }
}

void TabCollectionZOrderManager::OnChildZOrderChanged(views::View* child) {
  CHECK(child);
  z_order_dirty_ = true;
  if (IsSuppressingUpdates()) {
    return;
  }
  const bool notified_parent = UpdateOwnZOrderProperty();
  // If `this` has no layer and bubbled up to a parent container, the parent's
  // `OnChildZOrderChanged(this)` already reordered the same ancestor layer.
  if ((layer() || !notified_parent) && SubtreeHasLayer(child)) {
    ReorderLayers();
  }
}

bool TabCollectionZOrderManager::IsSuppressingUpdates() const {
  return delegate_ && delegate_->ShouldSuppressZOrderUpdates();
}

void TabCollectionZOrderManager::ClearZOrderCache() {
  z_order_dirty_ = true;
  z_order_cache_.clear();
}

bool TabCollectionZOrderManager::UpdateOwnZOrderProperty(
    const views::View* excluded_child) {
  auto max_child_z = ZOrderLevel::kDefault;

  for (const views::View* child : children()) {
    if (child == excluded_child) {
      continue;
    }
    ZOrderLevel child_z = child->GetProperty(kTabZOrderKey);

    // Formally filter out non-propagating levels (e.g. kGroupUnderline).
    if (ShouldPropagateZOrder(child_z)) {
      max_child_z = std::max(max_child_z, child_z);
    }
  }

  // If container's own effective level didn't change, don't bubble up.
  if (GetProperty(kTabZOrderKey) == max_child_z) {
    return false;
  }

  SetProperty(kTabZOrderKey, max_child_z);

  // Bubble up to ancestor container.
  if (auto* parent_container =
          views::AsViewClass<TabCollectionZOrderManager>(parent())) {
    parent_container->OnChildZOrderChanged(this);
    return true;
  }
  return false;
}

views::View::Views TabCollectionZOrderManager::GetChildrenInZOrder() {
  if (z_order_dirty_ || z_order_cache_.size() != children().size()) {
    z_order_cache_ = children();
    std::stable_sort(z_order_cache_.begin(), z_order_cache_.end(),
                     [](const views::View* a, const views::View* b) {
                       return a->GetProperty(kTabZOrderKey) <
                              b->GetProperty(kTabZOrderKey);
                     });
    z_order_dirty_ = false;
  }
  return z_order_cache_;
}

void TabCollectionZOrderManager::ViewHierarchyChanged(
    const views::ViewHierarchyChangedDetails& details) {
  views::View::ViewHierarchyChanged(details);

  if (details.parent == this) {
    ClearZOrderCache();
    if (IsSuppressingUpdates()) {
      return;
    }
    // The view to be removed shouldn't be part of the z-order calculation.
    UpdateOwnZOrderProperty(!details.is_add ? details.child.get() : nullptr);
    if (!details.is_add) {
      // `UpdateOwnZOrderProperty()` may trigger `ReorderLayers()` on an
      // ancestor while `details.child` is still in `children()`. Clear the
      // cache again so it does not retain the view being removed.
      ClearZOrderCache();
    }
  }
}

BEGIN_METADATA(TabCollectionZOrderManager)
END_METADATA
