// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_TAB_STRIP_MODEL_ADAPTER_IMPL_H_
#define CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_TAB_STRIP_MODEL_ADAPTER_IMPL_H_

#include <optional>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/types/expected.h"
#include "base/types/pass_key.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "components/browser_apis/tab_strip/adapters/tab_strip_model_adapter.h"
#include "components/browser_apis/tab_strip/types/tab.h"
#include "components/tabs/public/tab_collection.h"

class BrowserWindowInterface;

namespace tabs_api {

// A simple forwarder proxy for the tab strip model. Avoid adding logic to this
// class. It should *only* forward requests to the tab strip model.
class TabStripModelAdapterImpl : public TabStripModelAdapter {
 public:
  using TabUnderlineStateProvider =
      base::RepeatingCallback<TabUnderlineState(tabs::TabHandle)>;

  // `tab_strip_model` must outlive this object. `browser_window_interface` may
  // be nullptr; if non-null, it must outlive this object.
  explicit TabStripModelAdapterImpl(
      TabStripModel* tab_strip_model,
      std::string window_id,
      BrowserWindowInterface* browser_window_interface = nullptr);
  TabStripModelAdapterImpl(const TabStripModelAdapterImpl&&) = delete;
  TabStripModelAdapterImpl operator=(const TabStripModelAdapterImpl&) = delete;
  ~TabStripModelAdapterImpl() override;

  void AddModelObserver(TabStripModelObserver* observer);
  void RemoveModelObserver(TabStripModelObserver* observer);
  void AddCollectionObserver(tabs::TabCollectionObserver* collection_observer);
  void RemoveCollectionObserver(
      tabs::TabCollectionObserver* collection_observer);

  // Returns the subtree rooted directly at `collection_handle` without a
  // Data::Window wrapper (used for detached collection insertion events).
  mojom::ContainerPtr GetCollectionSubtree(
      tabs::TabCollection::Handle collection_handle) const;

  // Tracks an in-progress close-all operation so GetTabStripTopology() and
  // GetCollectionSubtree() report accurate TabStrip.is_closing state (unlike
  // TabStripModel::closing_all(), which stays true if close-all is canceled).
  bool IsClosingAll() const { return is_closing_all_; }
  void SetClosingAll(bool is_closing_all) { is_closing_all_ = is_closing_all; }

  // TODO(crbug.com/601294200): Move TabUnderlineState (and window-level
  // underline eligibility) into a separate decorator service keyed by NodeId
  // and remove this provider callback.
  void SetTabUnderlineStateProvider(TabUnderlineStateProvider provider);

  const TabStripModel* tab_strip_model() const { return tab_strip_model_; }

  // TabStripModelAdapter:
  std::vector<tabs::TabHandle> GetTabs() const override;
  types::TabStates GetTabStates(tabs::TabHandle) const override;
  const ui::ColorProvider& GetColorProvider() const override;
  float GetDeviceScaleFactor() const override;
  void CloseTab(size_t tab_index) override;
  void CloseTabGroup(const tab_groups::TabGroupId& group_id) override;
  std::optional<int> GetIndexForHandle(
      tabs::TabHandle tab_handle) const override;
  void ActivateTab(size_t index) override;
  base::expected<void, mojo_base::mojom::ErrorPtr> MoveTab(
      tabs::TabHandle handle,
      const Position& position) override;
  base::expected<void, mojo_base::mojom::ErrorPtr> MoveCollection(
      const NodeId& id,
      const Position& position) override;
  mojom::ContainerPtr GetTabStripTopology(
      tabs::TabCollection::Handle root) const override;
  std::optional<const tab_groups::TabGroupId> FindGroupIdFor(
      const tabs::TabCollection::Handle& collection_handle) const override;
  void UpdateTabGroupVisuals(
      const tab_groups::TabGroupId& group,
      const tab_groups::TabGroupVisualData& visual_data) override;
  void SetTabSelection(const std::vector<tabs::TabHandle>& handles_to_select,
                       tabs::TabHandle to_activate) override;
  std::optional<tab_groups::TabGroupId> GetTabGroupForTab(
      int index) const override;
  tabs::TabCollectionHandle GetCollectionHandleForTabGroupId(
      tab_groups::TabGroupId group_id) const override;
  tabs::TabCollectionHandle GetCollectionHandleForSplitTabId(
      split_tabs::SplitTabId split_id) const override;
  tabs_api::Position GetPositionForAbsoluteIndex(
      int absolute_index) const override;
  tabs_api::Path GetPathForCollection(
      tabs::TabCollectionHandle collection_handle) const override;
  InsertionParams CalculateInsertionParams(
      const std::optional<tabs_api::Position>& pos) const override;
  base::expected<void, mojo_base::mojom::ErrorPtr> ReplaceTabInSplit(
      tabs::TabHandle tab_to_replace,
      int tab_to_insert_index) override;
  const tabs::TabCollection* GetRoot() const override;
  std::string GetWindowId() const override;

  // TabStripModelAdapterImpl uses passkeys to access experimental API methods
  // in TabStripModel or TabCollections.
  // PassKeyForTesting provides a passkey for testing purposes. Note that by
  // using PassKeyForTesting, it deeply couples the test class to this class
  // which breaks the loose coupling benefit of passkeys.
  static base::PassKey<TabStripModelAdapterImpl> PassKeyForTesting() {
    return base::PassKey<TabStripModelAdapterImpl>();
  }

 private:
  struct MoveDestination {
    bool to_pinned = false;
    std::optional<tab_groups::TabGroupId> to_group;
  };

  // Resolves the parent collection targeted by `position`, defaulting an empty
  // path to the unpinned collection. Returns kInvalidArgument for an invalid
  // path or kNotFound if the collection no longer exists.
  base::expected<const tabs::TabCollection*, mojo_base::mojom::ErrorPtr>
  ResolveTargetCollection(const Position& position) const;

  // Validates `target_collection` as a destination for a tab or split move
  // (PINNED, UNPINNED, or GROUP belonging to this strip) and returns the
  // corresponding pinned/group target.
  base::expected<MoveDestination, mojo_base::mojom::ErrorPtr>
  ResolveMoveDestination(const tabs::TabCollection* target_collection) const;

  tabs::TabCollectionHandle GetPinnedTabsCollectionHandle() const;
  tabs::TabCollectionHandle GetUnpinnedTabsCollectionHandle() const;

  raw_ptr<TabStripModel> tab_strip_model_;
  std::string window_id_;
  raw_ptr<BrowserWindowInterface> browser_window_interface_;
  bool is_closing_all_ = false;
  TabUnderlineStateProvider underline_state_provider_;
};

}  // namespace tabs_api

#endif  // CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_TAB_STRIP_MODEL_ADAPTER_IMPL_H_
