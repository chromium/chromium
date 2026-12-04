// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/internals/actor_task_ui_helper.h"
#include "chrome/browser/ui/views/side_panel/actor_task/actor_task_side_panel_coordinator.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"

namespace browser_actuator {

namespace {

// Returns the actor task side panel coordinator for the window that hosts
// `web_contents`, or null if there is no such window or it has no coordinator.
ActorTaskSidePanelCoordinator* GetActorTaskSidePanelCoordinator(
    content::WebContents* web_contents) {
  BrowserWindowInterface* browser =
      web_contents ? webui::GetBrowserWindowInterface(web_contents) : nullptr;
  return browser ? ActorTaskSidePanelCoordinator::From(browser) : nullptr;
}

}  // namespace

bool IsActorTaskUiSupported(Profile* profile) {
  return ActorTaskSidePanelCoordinator::IsSupported(profile);
}

void ShowActorTaskUi(content::WebContents* host_contents) {
  if (ActorTaskSidePanelCoordinator* coordinator =
          GetActorTaskSidePanelCoordinator(host_contents)) {
    coordinator->Show();
  }
}

void HideActorTaskUi(content::WebContents* host_contents) {
  if (ActorTaskSidePanelCoordinator* coordinator =
          GetActorTaskSidePanelCoordinator(host_contents)) {
    coordinator->Close();
  }
}

}  // namespace browser_actuator
