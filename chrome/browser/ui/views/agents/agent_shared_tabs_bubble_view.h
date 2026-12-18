// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_SHARED_TABS_BUBBLE_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_SHARED_TABS_BUBBLE_VIEW_H_

#include "base/functional/callback.h"
#include "chrome/browser/ui/views/agents/agent_shared_tabs_controller.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/view_tracker.h"

namespace views {
class View;
}  // namespace views

namespace agents {

// Pure bubble view anchored to `AgentSharedTabsChip` displaying the tabs
// currently shared with an agent's active conversation (or union across active
// tasks) with click-to-focus and per-tab Stop buttons. Driven by
// `AgentSharedTabsController`.
class AgentSharedTabsBubbleView : public views::BubbleDialogDelegate {
 public:
  using ActivateTabCallback = base::RepeatingCallback<void(tabs::TabHandle)>;
  using StopSharingTabCallback =
      base::RepeatingCallback<void(AgentSharedTabEntry)>;

  AgentSharedTabsBubbleView(views::View* anchor_view,
                            const AgentSharedTabsSnapshot& initial_snapshot,
                            ActivateTabCallback on_activate_tab,
                            StopSharingTabCallback on_stop_sharing_tab);
  AgentSharedTabsBubbleView(const AgentSharedTabsBubbleView&) = delete;
  AgentSharedTabsBubbleView& operator=(const AgentSharedTabsBubbleView&) =
      delete;
  ~AgentSharedTabsBubbleView() override;

  // Updates the bubble title, conversation subtitle, and tab rows from
  // `snapshot`. Updates existing rows in place when the ordered set of tab
  // handles is unchanged to preserve keyboard focus and scroll position.
  void Update(const AgentSharedTabsSnapshot& snapshot);

  views::View* tab_list_container_for_testing() {
    return tab_list_container_tracker_.view();
  }

 private:
  ActivateTabCallback on_activate_tab_;
  StopSharingTabCallback on_stop_sharing_tab_;

  views::ViewTracker tab_list_container_tracker_;
};

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_SHARED_TABS_BUBBLE_VIEW_H_
