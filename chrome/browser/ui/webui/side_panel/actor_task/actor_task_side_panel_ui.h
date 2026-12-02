// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_ACTOR_TASK_ACTOR_TASK_SIDE_PANEL_UI_H_
#define CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_ACTOR_TASK_ACTOR_TASK_SIDE_PANEL_UI_H_

#include <string_view>

#include "chrome/browser/ui/webui/top_chrome/top_chrome_web_ui_controller.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_config.h"

class ActorTaskSidePanelUI;

class ActorTaskSidePanelUIConfig
    : public DefaultTopChromeWebUIConfig<ActorTaskSidePanelUI> {
 public:
  ActorTaskSidePanelUIConfig();

  // DefaultTopChromeWebUIConfig:
  bool IsWebUIEnabled(content::BrowserContext* browser_context) override;
};

// WebUI controller for chrome://actor-task-side-panel.top-chrome, the actor
// task side panel.
class ActorTaskSidePanelUI : public TopChromeWebUIController {
 public:
  explicit ActorTaskSidePanelUI(content::WebUI* web_ui);
  ActorTaskSidePanelUI(const ActorTaskSidePanelUI&) = delete;
  ActorTaskSidePanelUI& operator=(const ActorTaskSidePanelUI&) = delete;
  ~ActorTaskSidePanelUI() override;

  static constexpr std::string_view GetWebUIName() {
    return "ActorTaskSidePanel";
  }

 private:
  WEB_UI_CONTROLLER_TYPE_DECL();
};

#endif  // CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_ACTOR_TASK_ACTOR_TASK_SIDE_PANEL_UI_H_
