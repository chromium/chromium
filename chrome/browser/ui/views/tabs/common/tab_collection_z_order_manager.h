// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_COLLECTION_Z_ORDER_MANAGER_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_COLLECTION_Z_ORDER_MANAGER_H_

#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "ui/base/class_property.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"

// Base class for tab collection containers that caches child z-order,
// maintains natural children() order, and propagates z-order property changes
// upward.
class TabCollectionZOrderManager : public views::View {
  METADATA_HEADER(TabCollectionZOrderManager, views::View)

 public:
  enum class ZOrderLevel : int {
    // --- Container-Local Levels Below Tabs (Does not bubble up) ---
    kGroupHighlight = -1,  // Group drag highlight pill

    // --- Propagating Levels (bubbles up to parent containers) ---
    kDefault = 0,        // Inactive tabs, regular group headers
    kAgentActivity = 1,  // Inactive tab with active agent activity effect
    kHovered = 2,        // Hovered tab
    kSelected = 3,       // Selected tab
    kActive = 4,         // Active tab
    kMaxTabLevel = kActive,

    // --- Container-Local Levels (Does not bubble up) ---
    kGroupUnderline = 100,  // Group underline
  };

  // Predicate defining whether a level should elevate parent containers.
  static constexpr bool ShouldPropagateZOrder(ZOrderLevel level) {
    return level >= ZOrderLevel::kDefault && level <= ZOrderLevel::kMaxTabLevel;
  }

  class Delegate {
   public:
    // When true, skips z-order property propagation and layer reordering while
    // still clearing the cache on hierarchy changes so it never retains
    // dangling pointers.
    virtual bool ShouldSuppressZOrderUpdates() const = 0;

   protected:
    virtual ~Delegate() = default;
  };

  explicit TabCollectionZOrderManager(Delegate* delegate = nullptr);
  TabCollectionZOrderManager(const TabCollectionZOrderManager&) = delete;
  TabCollectionZOrderManager& operator=(const TabCollectionZOrderManager&) =
      delete;
  ~TabCollectionZOrderManager() override;

  // Called when a child view's kTabZOrderKey changes.
  void OnChildZOrderChanged(views::View* child);

  // Recomputes this container's z-order cache, property, and layer ordering.
  void InvalidateZOrder();

  // views::View:
  views::View::Views GetChildrenInZOrder() override;
  void ViewHierarchyChanged(
      const views::ViewHierarchyChangedDetails& details) override;

  bool is_z_order_cache_empty_for_testing() const {
    return z_order_cache_.empty();
  }

 private:
  // Clears the z-order cache after a child has been erased from `children()`
  // (before it is destroyed) or reordered, preventing re-entrant
  // `GetChildrenInZOrder()` calls during `ViewHierarchyChanged()` from leaving
  // stale or dangling pointers in `z_order_cache_`.
  class ChildObserver : public views::ViewObserver {
   public:
    explicit ChildObserver(TabCollectionZOrderManager& owner);
    ChildObserver(const ChildObserver&) = delete;
    ChildObserver& operator=(const ChildObserver&) = delete;
    ~ChildObserver() override;

    // views::ViewObserver:
    void OnChildViewRemoved(views::View* observed_view,
                            views::View* child) override;
    void OnChildViewReordered(views::View* observed_view,
                              views::View* child) override;

   private:
    const raw_ref<TabCollectionZOrderManager> owner_;
    base::ScopedObservation<views::View, views::ViewObserver> observation_{
        this};
  };

  bool IsSuppressingUpdates() const;
  void ClearZOrderCache();
  // Recomputes this container's `kTabZOrderKey` and bubbles changes up to a
  // parent `TabCollectionZOrderManager`. Returns true if a parent container was
  // notified.
  bool UpdateOwnZOrderProperty(const views::View* excluded_child = nullptr);

  raw_ptr<Delegate> delegate_ = nullptr;
  bool z_order_dirty_ = true;
  views::View::Views z_order_cache_;
  ChildObserver child_observer_{*this};
};

DECLARE_UI_CLASS_PROPERTY_TYPE(TabCollectionZOrderManager::ZOrderLevel)

// Property key storing a view's ZOrderLevel.
extern const ui::ClassProperty<TabCollectionZOrderManager::ZOrderLevel>* const
    kTabZOrderKey;

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_COLLECTION_Z_ORDER_MANAGER_H_
