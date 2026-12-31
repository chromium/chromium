// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_TAB_STRIP_MODEL_EVENT_BRIDGE_H_
#define CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_TAB_STRIP_MODEL_EVENT_BRIDGE_H_

#include <memory>
#include <optional>
#include <vector>

#include "base/containers/flat_map.h"
#include "chrome/browser/glic/browser_ui/tab_underline_controller.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/tab_strip_model_adapter_impl.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "components/browser_apis/tab_strip/adapters/event_bridge.h"
#include "components/browser_apis/tab_strip/types/path.h"
#include "components/browser_apis/tab_strip/types/tab.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_collection_observer.h"

namespace tabs_api::tab_strip_model {

class TabDataEventBridge;

class TabStripModelEventBridge : public EventBridge,
                                 public TabStripModelObserver,
                                 public tabs::TabCollectionObserver {
 public:
  explicit TabStripModelEventBridge(
      TabStripModelAdapterImpl& tab_strip_model_adapter);
  TabStripModelEventBridge(const TabStripModelEventBridge&&) = delete;
  TabStripModelEventBridge operator=(const TabStripModelEventBridge&) = delete;
  ~TabStripModelEventBridge() override;

  // EventBridge:
  void AddObserver(events::EventObserver* observer) override;
  void RemoveObserver(events::EventObserver* observer) override;

  // Re-emits favicon updates for all tabs, or only generated default favicons
  // when `default_favicons_only` is true.
  void NotifyFaviconsChanged(bool default_favicons_only = false);

  // Returns the current tracked Glic/contextual-task/dictation underline state
  // for `tab`.
  TabUnderlineState GetTabUnderlineState(tabs::TabHandle tab) const;

  // Returns the per-tab underline UiDelegate for testing, or nullptr if `tab`
  // is not underline-eligible.
  glic::TabUnderlineController::UiDelegate* GetTabUnderlineUiDelegateForTesting(
      tabs::TabHandle tab) const;

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override;
  void OnTabWillBeRemoved(tabs::TabHandle tab) override;
  void OnTabChanged(tabs::TabHandle tab, TabChangeType change_type) override;
  void OnTabBlockedStateChanged(tabs::TabHandle tab) override;
  void OnTabGroupChanged(const TabGroupChange& change) override;
  void OnSplitTabChanged(const SplitTabChange& change) override;

  void WillCloseAllTabs(TabStripModel* tab_strip_model) override;

  void CloseAllTabsStopped(TabStripModel* tab_strip_model,
                           CloseAllStoppedReason reason) override;

  // tabs::TabCollectionObserver:
  void OnChildrenAdded(const tabs::TabCollection::Position& position,
                       const tabs::TabCollectionNodes& handles,
                       bool insert_from_detached) override;

  void OnChildrenRemoved(const tabs::TabCollection::Position& position,
                         const tabs::TabCollectionNodes& handles,
                         bool remove_for_detach) override;

  void OnChildMoved(const tabs::TabCollection::Position& to_position,
                    const NodeData& node_data) override;

 private:
  class ScopedEventBatch;

  void MaybeNotify(mojom::OnDataChangedEventPtr event);
  void Notify(events::Event event);
  void Notify(std::vector<events::Event> events);
  void FlushPendingEvents();

  base::ObserverList<events::EventObserver> observers_;
  raw_ref<TabStripModelAdapterImpl> tab_strip_model_adapter_;
  // 2-tab SplitTab collection handles (and their pre-destruction paths)
  // currently being unsplit because one of their tabs is being removed.
  // Cleared when the SplitTab collection is removed or when the corresponding
  // TabStripModelChange::kRemoved finishes.
  base::flat_map<tabs::TabCollectionHandle, Path> pending_unsplit_splits_;
  // When true, buffers emitted events between OnTabWillBeRemoved for a 2-tab
  // SplitTab and the matching TabStripModelChange::kRemoved so the unsplit
  // move, split removal, and tab removal arrive in one OnEvents batch.
  bool batching_unsplit_removal_ = false;
  // Nesting depth of active ScopedEventBatch instances for single-callback
  // batching.
  int event_batch_depth_ = 0;
  std::vector<events::Event> pending_events_;
  std::unique_ptr<TabDataEventBridge> tab_data_event_bridge_;
};

}  // namespace tabs_api::tab_strip_model

#endif  // CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_TAB_STRIP_MODEL_EVENT_BRIDGE_H_
