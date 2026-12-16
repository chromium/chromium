// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_TABS_FROM_OTHER_DEVICES_PAGE_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_TABS_FROM_OTHER_DEVICES_PAGE_HANDLER_H_

#include "base/callback_list.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/ui/webui/side_panel/tabs_from_other_devices/tabs_from_other_devices.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"

class Profile;

namespace content {
class WebContents;
}  // namespace content

// Handles Send Tab to Self state queries for the Tabs from Other Devices side
// panel WebUI.
class TabsFromOtherDevicesPageHandler
    : public tabs_from_other_devices::mojom::PageHandler {
 public:
  // `profile` and `host_contents` must be non-null and outlive this handler
  // (which is owned by `TabsFromOtherDevicesSidePanelUI` inside
  // `host_contents`). The embedding browser is tracked via
  // `webui::GetBrowserWindowInterface()` and
  // `webui::RegisterBrowserWindowInterfaceChanged()`.
  TabsFromOtherDevicesPageHandler(
      mojo::PendingReceiver<tabs_from_other_devices::mojom::PageHandler>
          receiver,
      mojo::PendingRemote<tabs_from_other_devices::mojom::Page> page,
      Profile* profile,
      content::WebContents* host_contents);
  TabsFromOtherDevicesPageHandler(const TabsFromOtherDevicesPageHandler&) =
      delete;
  TabsFromOtherDevicesPageHandler& operator=(
      const TabsFromOtherDevicesPageHandler&) = delete;
  ~TabsFromOtherDevicesPageHandler() override;

  // tabs_from_other_devices::mojom::PageHandler:
  void GetSendTabToSelfState(GetSendTabToSelfStateCallback callback) override;

 private:
  // Pushes updated state when `host_contents_` moves to another browser or its
  // embedding browser has closed.
  void OnEmbeddingBrowserChanged();
  // Returns the active tab's `WebContents` in the hosting browser if it belongs
  // to `profile_`, or nullptr otherwise.
  content::WebContents* GetActiveWebContents();
  // Builds a snapshot of active-tab sendability and sorted target devices.
  tabs_from_other_devices::mojom::SendTabToSelfStatePtr
  BuildSendTabToSelfState();
  // Pushes the latest Send Tab to Self state to `page_` when it changes.
  void NotifyStateChanged();

  mojo::Receiver<tabs_from_other_devices::mojom::PageHandler> receiver_;
  mojo::Remote<tabs_from_other_devices::mojom::Page> page_;

  // Outlives this handler because `host_contents_` (which owns the WebUI
  // controller and handler) is destroyed before `profile_`.
  const raw_ref<Profile> profile_;
  // Owned by the side panel hosting this WebUI and outlives this handler.
  const raw_ref<content::WebContents> host_contents_;

  base::CallbackListSubscription embedding_browser_subscription_;

  tabs_from_other_devices::mojom::SendTabToSelfStatePtr last_sent_state_;
};

#endif  // CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_TABS_FROM_OTHER_DEVICES_PAGE_HANDLER_H_
