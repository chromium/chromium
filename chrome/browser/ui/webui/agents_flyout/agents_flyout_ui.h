// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_AGENTS_FLYOUT_AGENTS_FLYOUT_UI_H_
#define CHROME_BROWSER_UI_WEBUI_AGENTS_FLYOUT_AGENTS_FLYOUT_UI_H_

#include <string_view>

#include "chrome/browser/ui/webui/top_chrome/top_chrome_web_ui_controller.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_config.h"

class AgentsFlyoutUI;

class AgentsFlyoutUIConfig
    : public DefaultTopChromeWebUIConfig<AgentsFlyoutUI> {
 public:
  AgentsFlyoutUIConfig();

  // DefaultTopChromeWebUIConfig:
  bool IsWebUIEnabled(content::BrowserContext* browser_context) override;
  bool ShouldAutoResizeHost() override;
};

// WebUI controller for chrome://agents-flyout.top-chrome, the flyout shown for
// an agent's toolbar entry point.
class AgentsFlyoutUI : public TopChromeWebUIController {
 public:
  explicit AgentsFlyoutUI(content::WebUI* web_ui);
  AgentsFlyoutUI(const AgentsFlyoutUI&) = delete;
  AgentsFlyoutUI& operator=(const AgentsFlyoutUI&) = delete;
  ~AgentsFlyoutUI() override;

  static constexpr std::string_view GetWebUIName() { return "AgentsFlyout"; }

 private:
  WEB_UI_CONTROLLER_TYPE_DECL();
};

#endif  // CHROME_BROWSER_UI_WEBUI_AGENTS_FLYOUT_AGENTS_FLYOUT_UI_H_
