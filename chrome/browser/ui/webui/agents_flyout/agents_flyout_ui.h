// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_AGENTS_FLYOUT_AGENTS_FLYOUT_UI_H_
#define CHROME_BROWSER_UI_WEBUI_AGENTS_FLYOUT_AGENTS_FLYOUT_UI_H_

#include <memory>
#include <optional>
#include <string_view>

#include "chrome/browser/ui/webui/agents_flyout/agents_flyout.mojom.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_web_ui_controller.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_config.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"

class AgentsFlyoutPageHandler;
class AgentsFlyoutUI;

class AgentsFlyoutUIConfig
    : public DefaultTopChromeWebUIConfig<AgentsFlyoutUI> {
 public:
  AgentsFlyoutUIConfig();

  // DefaultTopChromeWebUIConfig:
  bool IsWebUIEnabled(content::BrowserContext* browser_context) override;
  bool ShouldAutoResizeHost() override;
};

// WebUI controller for chrome://agents-flyout, the flyout shown for
// an agent's toolbar entry point.
class AgentsFlyoutUI : public TopChromeWebUIController,
                       public agents_flyout::mojom::PageHandlerFactory {
 public:
  explicit AgentsFlyoutUI(content::WebUI* web_ui);
  AgentsFlyoutUI(const AgentsFlyoutUI&) = delete;
  AgentsFlyoutUI& operator=(const AgentsFlyoutUI&) = delete;
  ~AgentsFlyoutUI() override;

  static constexpr std::string_view GetWebUIName() { return "AgentsFlyout"; }

  // Instantiates the implementor of the mojom::PageHandlerFactory mojo
  // interface passing the pending receiver that will be internally bound.
  void BindInterface(
      mojo::PendingReceiver<agents_flyout::mojom::PageHandlerFactory> receiver);

 private:
  // agents_flyout::mojom::PageHandlerFactory:
  void CreatePageHandler(
      mojo::PendingRemote<agents_flyout::mojom::Page> page,
      mojo::PendingReceiver<agents_flyout::mojom::PageHandler> receiver)
      override;

  // Shows the WebUI in its embedder (e.g. a bubble), if any.
  void ShowUI();
  // Closes the WebUI's embedder (e.g. the bubble), if any.
  void CloseUI();
  // Returns the extension API ID of the active tab in the window hosting this
  // WebUI, if any.
  std::optional<int> GetActiveTabId();

  std::unique_ptr<AgentsFlyoutPageHandler> page_handler_;
  mojo::Receiver<agents_flyout::mojom::PageHandlerFactory>
      page_factory_receiver_{this};

  WEB_UI_CONTROLLER_TYPE_DECL();
};

#endif  // CHROME_BROWSER_UI_WEBUI_AGENTS_FLYOUT_AGENTS_FLYOUT_UI_H_
