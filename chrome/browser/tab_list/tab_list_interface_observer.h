// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TAB_LIST_TAB_LIST_INTERFACE_OBSERVER_H_
#define CHROME_BROWSER_TAB_LIST_TAB_LIST_INTERFACE_OBSERVER_H_

#include <set>
#include <vector>

#include "base/observer_list_types.h"
#include "chrome/browser/tab_list/tab_removed_reason.h"
#include "components/split_tabs/split_tab_id.h"

namespace content {
class WebContents;
}

namespace split_tabs {
class SplitTabVisualData;
}

namespace tabs {
class TabInterface;
}

class TabListInterface;

// An observer for events that may occur on a TabListInterface, irrespective of
// platform.
// TODO(https://crbug.com/482392299): Move to a more appropriate directory.
class TabListInterfaceObserver : public base::CheckedObserver {
 public:
  // Called when a new tab is added to the tab list. `tab` is the newly-added
  // tab, and `index` is the index at which it was added. Note that this doesn't
  // necessarily mean `tab` is a newly-created tab; it may have moved from a
  // different tab list.
  // TODO(https://crbug.com/433545116): This may not be called in all situations
  // on Android platforms, such as if a tab that was closed is re-introduced
  // (see also tabClosureUndone() here:
  // https://source.chromium.org/chromium/chromium/src/+/main:chrome/browser/tabmodel/android/java/src/org/chromium/chrome/browser/tabmodel/TabModelObserver.java;drc=e2bb611334ebe2b1cbe519ff183f5178896b8c55;l=140).
  virtual void OnTabAdded(TabListInterface& tab_list,
                          tabs::TabInterface* tab,
                          int index) {}

  // Called when the active tab changed. `tab` is the new active tab and is
  // never null.
  virtual void OnActiveTabChanged(TabListInterface& tab_list,
                                  tabs::TabInterface* tab) {}

  // Called when a tab is removed from the tab list. This may be the result of
  // detaching the tab for reparenting, or for the tab being closed. `tab` is
  // the removed tab and may be null after this call.  `removed_reason`
  // indicates the reason for the tab removal.
  virtual void OnTabRemoved(TabListInterface& tab_list,
                            tabs::TabInterface* tab,
                            TabRemovedReason removed_reason) {}

  // Called when a request to close `tab` in `tab_list` is cancelled (for
  // example, when the tab is not closable or the user cancels a beforeunload
  // or custom unload confirmation dialog).
  // Note: Currently only called on Desktop; not yet wired on Android.
  virtual void OnTabCloseCancelled(TabListInterface& tab_list,
                                   tabs::TabInterface* tab) {}

  // Called when a tab is moved within the tab list from `from_index` to
  // `to_index`.
  virtual void OnTabMoved(TabListInterface& tab_list,
                          tabs::TabInterface* tab,
                          int from_index,
                          int to_index) {}

  // Called when the set of highlighted tabs changes in the tab list.
  virtual void OnHighlightedTabsChanged(
      TabListInterface& tab_list,
      const std::set<tabs::TabInterface*>& highlighted_tabs) {}

  // Called when the WebContents of a tab is replaced. This is used on Desktop
  // to maintain backwards compatibility with the old discard path.
  // `old_contents` is the WebContents being replaced, and `new_contents` is the
  // WebContents that is replacing it.
  virtual void OnWebContentsReplaced(TabListInterface& tab_list,
                                     tabs::TabInterface* tab,
                                     content::WebContents* old_contents,
                                     content::WebContents* new_contents) {}

  // Called when the TabListInterface is destroyed.
  virtual void OnTabListDestroyed(TabListInterface& tab_list) {}

  // Called when all tabs in the TabListInterface are closing.
  virtual void OnAllTabsAreClosing(TabListInterface& tab_list) {}

  // Called when the TabList becomes active or inactive (e.g. on Android when
  // switching between standard and incognito tab models).
  virtual void OnTabListActiveChanged(TabListInterface& tab_list,
                                      bool is_active) {}

  // Called when a Split View is added.
  //
  // `tab_list`: The tab list to which the Split View was added.
  // `split_id`: Identifies the newly-added Split View.
  // `tabs`: The tabs in the Split View, ordered by pane position (matching
  //     their contiguous index order in `tab_list`).
  // `visual_data`: The initial `SplitTabVisualData`.
  virtual void OnSplitTabAdded(
      TabListInterface& tab_list,
      split_tabs::SplitTabId split_id,
      const std::vector<tabs::TabInterface*>& tabs,
      const split_tabs::SplitTabVisualData& visual_data) {}

  // Called when a Split View is removed.
  //
  // When removal is triggered by closing or detaching one or more of the Split
  // View's tabs, this is invoked before `OnTabRemoved()`, and the removed
  // tab(s) may already be absent from `tab_list` (though still alive).
  //
  // `tab_list`: The tab list from which the Split View was removed.
  // `split_id`: Identifies the removed Split View.
  // `tabs`: The tabs that belonged to the Split View, ordered by their pane
  //     position prior to removal (matching their prior contiguous index order
  //     in `tab_list`).
  virtual void OnSplitTabRemoved(TabListInterface& tab_list,
                                 split_tabs::SplitTabId split_id,
                                 const std::vector<tabs::TabInterface*>& tabs) {
  }

  // Called when the visual data of a Split View changes.
  //
  // `tab_list`: The tab list containing the Split View.
  // `split_id`: Identifies the Split View whose visual data changed.
  // `old_visual_data`: The visual data before the change.
  // `new_visual_data`: The visual data after the change.
  virtual void OnSplitTabVisualsChanged(
      TabListInterface& tab_list,
      split_tabs::SplitTabId split_id,
      const split_tabs::SplitTabVisualData& old_visual_data,
      const split_tabs::SplitTabVisualData& new_visual_data) {}

  // Called when the tabs inside an existing Split View change
  // (e.g., when panes are reversed or swapped).
  //
  // `tab_list`: The tab list containing the Split View.
  // `split_id`: Identifies the Split View whose contents changed.
  // `prev_tabs`: The Split View's tabs before the change, ordered by pane
  //     position (matching their contiguous index order in `tab_list` before
  //     the change).
  // `new_tabs`: The Split View's tabs after the change, ordered by pane
  //     position (matching their contiguous index order in `tab_list` after the
  //     change).
  //
  // TODO(crbug.com/585322669): Support this notification on Android.
  virtual void OnSplitTabContentsChanged(
      TabListInterface& tab_list,
      split_tabs::SplitTabId split_id,
      const std::vector<tabs::TabInterface*>& prev_tabs,
      const std::vector<tabs::TabInterface*>& new_tabs) {}
};

#endif  // CHROME_BROWSER_TAB_LIST_TAB_LIST_INTERFACE_OBSERVER_H_
