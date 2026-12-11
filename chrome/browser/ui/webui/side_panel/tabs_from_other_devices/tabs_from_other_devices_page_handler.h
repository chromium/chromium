// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_TABS_FROM_OTHER_DEVICES_PAGE_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_TABS_FROM_OTHER_DEVICES_PAGE_HANDLER_H_

#include "base/memory/raw_ref.h"
#include "chrome/browser/ui/webui/side_panel/tabs_from_other_devices/tabs_from_other_devices.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"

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
  // `host_contents`). The embedding browser is resolved dynamically via
  // `webui::GetBrowserWindowInterface(host_contents)`.
  TabsFromOtherDevicesPageHandler(
      mojo::PendingReceiver<tabs_from_other_devices::mojom::PageHandler>
          receiver,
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
  // Returns the active tab's `WebContents` in the hosting browser if it belongs
  // to `profile_`, or nullptr otherwise.
  content::WebContents* GetActiveWebContents();
  // Builds a snapshot of active-tab sendability and sorted target devices.
  tabs_from_other_devices::mojom::SendTabToSelfStatePtr
  BuildSendTabToSelfState();

  mojo::Receiver<tabs_from_other_devices::mojom::PageHandler> receiver_;

  // Outlives this handler because `host_contents_` (which owns the WebUI
  // controller and handler) is destroyed before `profile_`.
  const raw_ref<Profile> profile_;
  // Owned by the side panel hosting this WebUI and outlives this handler.
  const raw_ref<content::WebContents> host_contents_;
};

#endif  // CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_TABS_FROM_OTHER_DEVICES_PAGE_HANDLER_H_
