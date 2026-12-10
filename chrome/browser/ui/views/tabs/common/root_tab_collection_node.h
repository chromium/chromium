// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_COMMON_ROOT_TAB_COLLECTION_NODE_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_COMMON_ROOT_TAB_COLLECTION_NODE_H_

#include "base/containers/flat_set.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "base/types/expected.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_node.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_collection_observer.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "ui/views/view.h"

class TabStripModel;

// The view model for the tab strip. It is responsible for observing
// the tab collection hierarchy changes and tab selection and activation changes
// and creates the view hierarchy.
class RootTabCollectionNode : public TabCollectionNode,
                              public tabs::TabCollectionObserver,
                              public TabStripModelObserver {
 public:
  explicit RootTabCollectionNode(
      TabStripModel* tab_strip_model,
      CustomAddChildViewCallback add_node_view_to_parent,
      CustomRemoveChildViewCallback remove_node_view_from_parent,
      TabStripOrientation orientation);
  ~RootTabCollectionNode() override;

  void Init();
  void Reset();

  // TabCollectionNode:
  void Deinitialize() override;

  // Gets the node of this tree that has the associated handle, this root
  // included. Returns nullptr if no such node exists.
  TabCollectionNode* GetNodeForHandle(
      const tabs::TabCollectionNodeHandle& handle);
  const TabCollectionNode* GetNodeForHandle(
      const tabs::TabCollectionNodeHandle& handle) const;

  using ChildrenAddedCallback =
      base::RepeatingCallback<void(const tabs::TabCollectionNodes&)>;
  base::CallbackListSubscription RegisterOnChildrenAddedCallback(
      ChildrenAddedCallback callback);
  using ChildWillBeRemovedCallback =
      base::RepeatingCallback<void(TabCollectionNode*)>;
  base::CallbackListSubscription RegisterOnChildWillBeRemovedCallback(
      ChildWillBeRemovedCallback callback);
  base::CallbackListSubscription RegisterOnChildRemovedCallback(
      base::RepeatingClosure callback);
  using ChildMovedCallback =
      base::RepeatingCallback<void(TabCollectionNode* moved_node,
                                   const TabCollectionNode* src_parent_node)>;
  base::CallbackListSubscription RegisterOnChildMovedCallback(
      ChildMovedCallback callback);
  using TabWillBeRemovedCallback =
      base::RepeatingCallback<void(const TabCollectionNode* tab_node)>;
  base::CallbackListSubscription RegisterOnTabWillBeRemovedCallback(
      TabWillBeRemovedCallback callback);

  using ActiveTabChangedCallback =
      base::RepeatingCallback<void(const tabs::TabInterface*)>;
  base::CallbackListSubscription RegisterOnActiveTabChangedCallback(
      ActiveTabChangedCallback callback);

 private:
  using SelectionHandles = base::flat_set<tabs::TabHandle>;
  using HandleToNodeMap = absl::flat_hash_map<tabs::TabCollectionNodeHandle,
                                              raw_ptr<TabCollectionNode>>;

  // tabs::TabCollectionObserver
  void OnChildrenAdded(const tabs::TabCollection::Position& position,
                       const tabs::TabCollectionNodes& handles,
                       bool insert_from_detached) override;
  void OnChildrenRemoved(const tabs::TabCollection::Position& position,
                         const tabs::TabCollectionNodes& handles,
                         bool remove_for_detach) override;
  void OnChildMoved(const tabs::TabCollection::Position& to_position,
                    const NodeData& node_data) override;

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override;
  void OnTabWillBeAdded() override;
  void OnTabWillBeRemoved(tabs::TabHandle tab) override;
  void OnTabGroupChanged(const TabGroupChange& change) override;
  void OnTabGroupFocusChanged(
      std::optional<tab_groups::TabGroupId> new_focused_group_id,
      std::optional<tab_groups::TabGroupId> old_focused_group_id) override;
  void OnTabGroupPromoted(const tab_groups::TabGroupId& group_id) override;
  void WillCloseAllTabs(TabStripModel* tab_strip_model) override;
  void CloseAllTabsStopped(TabStripModel* tab_strip_model,
                           CloseAllStoppedReason reason) override;

  void NotifyTabSelectionChanged(
      const std::set<tabs::TabInterface*>& changed_tabs);
  void UpdateAccessibleTabIndices();

  // Adds `node` and its subtree to / removes them from `handle_to_node_map_`.
  void RegisterSubtree(TabCollectionNode* node);
  void UnregisterSubtree(TabCollectionNode* node);

  raw_ptr<TabStripModel> tab_strip_model_;
  // Every node of this tree by handle, this root included. Nodes only come and
  // go through Init(), Deinitialize() and the tabs::TabCollectionObserver
  // methods above, which keep the index in step with the tree.
  HandleToNodeMap handle_to_node_map_;
  SelectionHandles selected_tabs_;
  CustomAddChildViewCallback add_node_view_to_parent_;
  CustomRemoveChildViewCallback remove_node_view_from_parent_;
  using ChildrenAddedCallbackList =
      base::RepeatingCallbackList<void(const tabs::TabCollectionNodes&)>;
  ChildrenAddedCallbackList on_children_added_callback_list_;
  using ChildWillBeRemovedCallbackList =
      base::RepeatingCallbackList<void(TabCollectionNode*)>;
  ChildWillBeRemovedCallbackList on_child_will_be_removed_callback_list_;
  base::RepeatingClosureList on_children_removed_callback_list_;
  using ChildMovedCallbackList = base::RepeatingCallbackList<void(
      TabCollectionNode* moved_node,
      const TabCollectionNode* src_parent_node)>;
  ChildMovedCallbackList on_child_moved_callback_list_;
  using TabWillBeRemovedCallbackList =
      base::RepeatingCallbackList<void(const TabCollectionNode* tab_node)>;
  TabWillBeRemovedCallbackList on_tab_will_be_removed_callback_list_;
  using ActiveTabChangedCallbackList =
      base::RepeatingCallbackList<void(const tabs::TabInterface*)>;
  ActiveTabChangedCallbackList on_active_tab_changed_callback_list_;

  base::WeakPtrFactory<RootTabCollectionNode> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_COMMON_ROOT_TAB_COLLECTION_NODE_H_
