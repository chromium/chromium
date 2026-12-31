// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_TAB_DATA_EVENT_BRIDGE_H_
#define CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_TAB_DATA_EVENT_BRIDGE_H_

#include <memory>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/glic/browser_ui/tab_underline_controller.h"
#include "chrome/browser/ui/tabs/tab_change_type.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/tab_strip_model_adapter_impl.h"
#include "components/browser_apis/tab_strip/tab_strip_api_events.mojom-forward.h"
#include "components/browser_apis/tab_strip/types/tab.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "components/tabs/public/tab_network_state.h"

namespace content {
class WebContents;
}

namespace tabs {
struct TabData;
}

namespace tabs_api::tab_strip_model {

// Bridges per-tab UI data, alert, resource-usage, and accessible-name changes
// into TabStripModelEventBridge via a callback into MaybeNotify(). Mirrors
// BrowserEventBridge so all emitted events stay in the same batching stream
// and Mojo pipe.
class TabDataEventBridge {
 public:
  using NotifyCallback =
      base::RepeatingCallback<void(mojom::OnDataChangedEventPtr)>;

  TabDataEventBridge(TabStripModelAdapterImpl& tab_strip_model_adapter,
                     NotifyCallback notify_callback);
  TabDataEventBridge(const TabDataEventBridge&) = delete;
  TabDataEventBridge& operator=(const TabDataEventBridge&) = delete;
  ~TabDataEventBridge();

  void ObserveTab(tabs::TabHandle handle);
  void UnobserveTab(tabs::TabHandle handle);
  void ObserveCollectionTabs(tabs::TabCollectionHandle collection_handle);
  void HandleTabReplaced(tabs::TabHandle handle);

  TabUnderlineState GetTabUnderlineState(tabs::TabHandle tab) const;
  glic::TabUnderlineController::UiDelegate* GetTabUnderlineUiDelegateForTesting(
      tabs::TabHandle tab) const;
  void MaybeNotifyAccessibleNameChanged(tabs::TabHandle handle,
                                        bool verify_in_model = true);
  void NotifyCollectionAccessibleNamesChanged(
      const tabs::TabCollection* collection,
      tabs::TabHandle exclude = tabs::TabHandle::Null());

 private:
  struct TabObservation;
  struct UnderlineObservation;

  bool IsLiveTab(tabs::TabHandle handle) const;
  void UpdateCachedAccessibleName(tabs::TabHandle handle);
  bool UpdateCachedNetworkState(tabs::TabHandle handle,
                                tabs::TabNetworkState network_state);
  void OnTabWillDiscardContents(tabs::TabHandle handle,
                                tabs::TabInterface* tab,
                                content::WebContents* old_contents,
                                content::WebContents* new_contents);
  void OnTabDataChanged(tabs::TabHandle handle,
                        TabChangeType change_type,
                        const tabs::TabData& tab_data);
  void OnTabAlertChanged(tabs::TabHandle handle);
  void OnTabUnderlineStateChanged(tabs::TabHandle handle);

  void UpdateCachedActiveAlerts(tabs::TabHandle handle);
  void MaybeNotifyTabDataEvent(tabs::TabHandle handle,
                               TabChangeType change_type);

  raw_ref<TabStripModelAdapterImpl> tab_strip_model_adapter_;
  NotifyCallback notify_callback_;
  // Tabs currently inside DiscardContents(), used to skip TabDataObserver's
  // duplicate kAll emission before TabStripModelChange::kReplaced arrives.
  base::flat_set<tabs::TabHandle> discarding_tabs_;
  base::flat_map<tabs::TabHandle, std::unique_ptr<TabObservation>>
      tab_observations_;
  // Stored separately from `tab_observations_` so HandleTabReplaced() (tab
  // discard, where TabHandle is unchanged) preserves underline state and active
  // context subscriptions.
  base::flat_map<tabs::TabHandle, std::unique_ptr<UnderlineObservation>>
      underline_observations_;
};

}  // namespace tabs_api::tab_strip_model

#endif  // CHROME_BROWSER_UI_TABS_TAB_STRIP_API_TAB_STRIP_MODEL_IMPL_TAB_DATA_EVENT_BRIDGE_H_
