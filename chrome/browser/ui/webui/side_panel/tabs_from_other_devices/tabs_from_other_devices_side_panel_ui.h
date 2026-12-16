// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_TABS_FROM_OTHER_DEVICES_SIDE_PANEL_UI_H_
#define CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_TABS_FROM_OTHER_DEVICES_SIDE_PANEL_UI_H_

#include <memory>

#include "chrome/browser/ui/webui/side_panel/tabs_from_other_devices/tabs_from_other_devices.mojom.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_web_ui_controller.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_config.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "ui/webui/resources/cr_components/history/foreign_sessions.mojom.h"

class BrowserWindowInterface;
class TabsFromOtherDevicesPageHandler;
class TabsFromOtherDevicesSidePanelMetrics;
class TabsFromOtherDevicesSidePanelUI;

namespace browser_sync {
class ForeignSessionHandler;
}  // namespace browser_sync

class TabsFromOtherDevicesUIConfig
    : public DefaultTopChromeWebUIConfig<TabsFromOtherDevicesSidePanelUI> {
 public:
  TabsFromOtherDevicesUIConfig();

  // DefaultTopChromeWebUIConfig:
  bool IsWebUIEnabled(content::BrowserContext* browser_context) override;
  std::optional<int> GetCommandIdForTesting() override;
};

class TabsFromOtherDevicesSidePanelUI
    : public TopChromeWebUIController,
      public history::mojom::ForeignSessionPageHandlerFactory,
      public tabs_from_other_devices::mojom::PageHandlerFactory {
 public:
  explicit TabsFromOtherDevicesSidePanelUI(content::WebUI* web_ui);
  TabsFromOtherDevicesSidePanelUI(const TabsFromOtherDevicesSidePanelUI&) =
      delete;
  TabsFromOtherDevicesSidePanelUI& operator=(
      const TabsFromOtherDevicesSidePanelUI&) = delete;
  ~TabsFromOtherDevicesSidePanelUI() override;

  // Expected to be called immediately after construction.
  void SetBrowserWindowInterface(
      BrowserWindowInterface* browser_window_interface);

  // Instantiates the implementor of the mojom::PageHandlerFactory mojo
  // interface passing the pending receiver that will be internally bound.
  void BindInterface(
      mojo::PendingReceiver<history::mojom::ForeignSessionPageHandlerFactory>
          pending_receiver);

  // history::mojom::ForeignSessionPageHandlerFactory:
  void CreateForeignSessionPageHandler(
      mojo::PendingRemote<history::mojom::ForeignSessionPage> page,
      mojo::PendingReceiver<history::mojom::ForeignSessionPageHandler> receiver)
      override;

  // Instantiates the implementor of `tabs_from_other_devices::mojom::
  // PageHandlerFactory` passing the pending receiver to bind.
  void BindInterface(
      mojo::PendingReceiver<tabs_from_other_devices::mojom::PageHandlerFactory>
          pending_receiver);

  // tabs_from_other_devices::mojom::PageHandlerFactory:
  void CreatePageHandler(
      mojo::PendingRemote<tabs_from_other_devices::mojom::Page> page,
      mojo::PendingReceiver<tabs_from_other_devices::mojom::PageHandler>
          receiver) override;

  BrowserWindowInterface* browser_window_interface() {
    return browser_window_interface_;
  }

  void SetMetricsRecorder(
      base::WeakPtr<TabsFromOtherDevicesSidePanelMetrics> metrics_recorder) {
    metrics_recorder_ = metrics_recorder;
  }
  base::WeakPtr<TabsFromOtherDevicesSidePanelMetrics> metrics_recorder() {
    return metrics_recorder_;
  }

  static constexpr std::string_view GetWebUIName() {
    return "TabsFromOtherDevicesSidePanel";
  }

 private:
  raw_ptr<BrowserWindowInterface> browser_window_interface_;

  std::unique_ptr<browser_sync::ForeignSessionHandler> foreign_session_handler_;
  std::unique_ptr<TabsFromOtherDevicesPageHandler> page_handler_;

  mojo::Receiver<history::mojom::ForeignSessionPageHandlerFactory>
      foreign_session_page_handler_factory_receiver_{this};
  mojo::Receiver<tabs_from_other_devices::mojom::PageHandlerFactory>
      page_factory_receiver_{this};

  base::WeakPtr<TabsFromOtherDevicesSidePanelMetrics> metrics_recorder_;

  WEB_UI_CONTROLLER_TYPE_DECL();
};

#endif  // CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_TABS_FROM_OTHER_DEVICES_TABS_FROM_OTHER_DEVICES_SIDE_PANEL_UI_H_
