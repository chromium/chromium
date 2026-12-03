// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_SIDE_PANEL_ACTOR_TASK_ACTOR_TASK_SIDE_PANEL_COORDINATOR_H_
#define CHROME_BROWSER_UI_VIEWS_SIDE_PANEL_ACTOR_TASK_ACTOR_TASK_SIDE_PANEL_COORDINATOR_H_

#include "base/memory/raw_ref.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class BrowserWindowInterface;
class Profile;

// Registers the actor task side panel entry for a browser window, and opens
// and closes it.
class ActorTaskSidePanelCoordinator {
 public:
  DECLARE_USER_DATA(ActorTaskSidePanelCoordinator);

  // `browser` must be non-null and must outlive this object.
  explicit ActorTaskSidePanelCoordinator(BrowserWindowInterface* browser);
  ActorTaskSidePanelCoordinator(const ActorTaskSidePanelCoordinator&) = delete;
  ActorTaskSidePanelCoordinator& operator=(
      const ActorTaskSidePanelCoordinator&) = delete;
  ~ActorTaskSidePanelCoordinator();

  // Returns the coordinator for `browser`, or null if it does not have one.
  static ActorTaskSidePanelCoordinator* From(BrowserWindowInterface* browser);

  // Returns whether `profile` can show the actor task side panel. Always false
  // when the WebUI browser is enabled.
  static bool IsSupported(Profile* profile);

  // Opens the actor task panel in this window.
  void Show();

  // Closes the side panel if it is showing the actor task panel. Does nothing
  // while the panel is still loading, and the panel then opens once the page
  // calls `ShowUI()`.
  // TODO(crbug.com/592655458): Cancel a pending `Show()` once `SidePanelUI` can
  // reset the loading entry for a key.
  void Close();

  // Returns whether the side panel is showing the actor task panel.
  bool IsShowing() const;

 private:
  ui::ScopedUnownedUserData<ActorTaskSidePanelCoordinator>
      scoped_unowned_user_data_;

  const raw_ref<BrowserWindowInterface> browser_;
};

#endif  // CHROME_BROWSER_UI_VIEWS_SIDE_PANEL_ACTOR_TASK_ACTOR_TASK_SIDE_PANEL_COORDINATOR_H_
