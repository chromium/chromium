// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_APP_MENU_RECENT_TABS_DYNAMIC_MENU_H_
#define CHROME_BROWSER_UI_VIEWS_APP_MENU_RECENT_TABS_DYNAMIC_MENU_H_

#include <memory>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/task/cancelable_task_tracker.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/recent_tabs_builder.h"
#include "chrome/browser/ui/tabs/recent_tabs_sub_menu_model.h"
#include "chrome/browser/ui/views/app_menu/app_menu_drag_and_drop_delegate.h"
#include "components/favicon_base/favicon_types.h"
#include "components/sync_device_info/device_info_tracker.h"
#include "ui/actions/actions.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"

// This class is meant to support the dynamic content needed for the recent tabs
// submenu
class RecentTabsDynamicMenu : public syncer::DeviceInfoTracker::Observer {
 public:
  RecentTabsDynamicMenu(BrowserWindowInterface* browser,
                        AppMenuDragAndDropDelegate::Host* host);
  ~RecentTabsDynamicMenu() override;

  base::WeakPtr<RecentTabsDynamicMenu> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  void BuildRecentTabsActions(actions::BaseAction* parent_item);
  void BuildOtherDeviceTabsActions(actions::BaseAction* parent_item);

  // Returns the URL of the tab `action` restores, or null if `action` is not a
  // tab (e.g. a command that restores a whole window, group or split).
  static const GURL* GetTabUrl(const actions::BaseAction* action);

  void CreateRecentTabsActionForTesting(
      actions::BaseAction* parent_item,
      const std::vector<RecentTabItem>& recent_tabs,
      bool supports_middle_click = false);

 private:
  void CreateRecentTabsAction(actions::BaseAction* parent_item,
                              const std::vector<RecentTabItem>& recent_tabs,
                              bool supports_middle_click);

  void FetchFavicon(actions::ActionItem* action_item,
                    const RecentTabItem& item);
  void OnFaviconDataAvailable(
      base::WeakPtr<actions::ActionItem> action_item,
      const favicon_base::FaviconImageResult& image_result);

  void ExecuteRecentTab(const RecentTabItem& recent_item,
                        actions::ActionItem* item,
                        actions::ActionInvocationContext context);

  void ExecuteRestoreEntry(SessionID id,
                           ui::mojom::WindowOpenDisposition disposition);

  void ExecuteRecentSplit(const RecentTabItem& recent_item,
                          actions::ActionItem* item,
                          actions::ActionInvocationContext context);

  actions::ActionItem::InvokeActionCallback GetInvokeCallback(
      RecentTabItem recent_item);

  // syncer::DeviceInfoTracker::Observer:
  void OnDeviceInfoChange() override;

  raw_ptr<BrowserWindowInterface> browser_window_interface_;
  raw_ptr<AppMenuDragAndDropDelegate::Host> host_;
  base::CallbackListSubscription foreign_session_updated_subscription_;
  base::ScopedObservation<syncer::DeviceInfoTracker,
                          syncer::DeviceInfoTracker::Observer>
      device_info_tracker_observation_{this};
  base::CancelableTaskTracker cancelable_task_tracker_;
  base::WeakPtrFactory<RecentTabsDynamicMenu> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_APP_MENU_RECENT_TABS_DYNAMIC_MENU_H_
