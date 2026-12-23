// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_PANE_HOST_H_
#define CHROME_BROWSER_AGENTS_AGENT_PANE_HOST_H_

#include <string_view>

#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class BrowserWindowInterface;

namespace content {
class WebContents;
}  // namespace content

namespace ui {
class UnownedUserDataHost;
}  // namespace ui

namespace agents {

// Controls whether syncing an active tab's docked pane moves keyboard focus
// into the pane's `WebContents`.
enum class AgentPaneFocusBehavior {
  kPreserve,
  kFocus,
};

// Window-scoped host interface for rendering a docked `kCobrowse` pane's
// `WebContents` in a browser window's side panel.
//
// `AgentPaneManager` calls these methods directly in an explicit sequence
// (`DetachPaneWebContents()` before transferring or destroying a `WebContents`,
// then `SyncSidePanelToActiveTab()` after bindings change) rather than driving
// side-panel side effects through `AgentPaneManager::Observer`.
class AgentPaneHost {
 public:
  DECLARE_USER_DATA(AgentPaneHost);

  static AgentPaneHost* From(BrowserWindowInterface* browser);

  explicit AgentPaneHost(ui::UnownedUserDataHost& host);
  AgentPaneHost(const AgentPaneHost&) = delete;
  AgentPaneHost& operator=(const AgentPaneHost&) = delete;
  virtual ~AgentPaneHost();

  // Synchronously detaches `web_contents` from this window's side-panel view
  // and clears any `WebContentsDelegate` pointing to the host. Must not call
  // back into `AgentPaneManager`.
  virtual void DetachPaneWebContents(content::WebContents* web_contents) = 0;

  // Synchronously updates this window's side-panel UI to match the active tab's
  // bound pane (showing, swapping, or hiding as needed). Must not call back
  // into `AgentPaneManager`.
  virtual void SyncSidePanelToActiveTab(
      AgentPaneFocusBehavior focus_behavior) = 0;

  // Returns true if `pane_id` is currently displayed (and not hiding) in this
  // window's side panel.
  virtual bool IsDisplayingPane(std::string_view pane_id) const = 0;

  // Returns true if `pane_id` was replaced in this window's side panel by
  // another entry (such as Bookmarks or an extension panel) and has not been
  // shown again since.
  virtual bool IsPaneShadowed(std::string_view pane_id) const = 0;

 private:
  ui::ScopedUnownedUserData<AgentPaneHost> scoped_unowned_user_data_;
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_PANE_HOST_H_
