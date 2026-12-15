// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_TABS_TAB_FREEZING_VOTE_CONTROLLER_H_
#define CHROME_BROWSER_UI_TABS_TAB_FREEZING_VOTE_CONTROLLER_H_

#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class TabStripModel;

namespace content {
class WebContents;
}  // namespace content

namespace tabs {

// Owns and manages performance_manager::freezing::FreezingVotes for a single
// tab based on collapsed-group and focus-mode state. Owned by TabFeatures so
// freezing votes work identically across Views and WebUI tab strip surfaces.
class TabFreezingVoteController {
 public:
  using CreateVoteCallback =
      base::RepeatingCallback<base::ScopedClosureRunner(content::WebContents*)>;

  DECLARE_USER_DATA(TabFreezingVoteController);

  explicit TabFreezingVoteController(
      TabInterface& tab,
      CreateVoteCallback create_vote_callback = base::NullCallback());
  TabFreezingVoteController(const TabFreezingVoteController&) = delete;
  TabFreezingVoteController& operator=(const TabFreezingVoteController&) =
      delete;
  ~TabFreezingVoteController();

  static TabFreezingVoteController* From(TabInterface* tab);
  static const TabFreezingVoteController* From(const TabInterface* tab);

  bool HasFreezingVote(FreezingVoteReason reason) const;
  bool HasFreezingVote() const;

  // Re-evaluates freezing votes against `model`.
  void UpdateCollapsedGroupFreezing(const TabStripModel& model);
  void UpdateFocusModeFreezing(const TabStripModel& model);
  void UpdateFreezingVotes(const TabStripModel& model);

  // Releases all freezing votes currently held for this tab.
  void ClearFreezingVotes();

 private:
  void CreateFreezingVote(FreezingVoteReason reason,
                          content::WebContents* contents);
  void ReleaseFreezingVote(FreezingVoteReason reason);
  base::ScopedClosureRunner& GetFreezingVote(FreezingVoteReason reason);

  void OnWillDetach(TabInterface* tab, TabInterface::DetachReason reason);
  void OnDidInsert(TabInterface* tab);
  void OnWillDiscardContents(TabInterface* tab,
                             content::WebContents* old_contents,
                             content::WebContents* new_contents);

  const raw_ref<TabInterface> tab_;
  CreateVoteCallback create_vote_callback_;

  // Freezing vote held while the tab's group is collapsed.
  base::ScopedClosureRunner collapsed_freezing_vote_;
  // Freezing vote held while another group is focused in focus mode.
  base::ScopedClosureRunner focus_mode_freezing_vote_;

  // True between OnWillDetach() and OnDidInsert() so mid-detach notifications
  // (such as TabGroupStateChanged()) do not create spurious freezing votes.
  bool is_detaching_ = false;

  std::vector<base::CallbackListSubscription> tab_subscriptions_;
  ui::ScopedUnownedUserData<TabFreezingVoteController>
      scoped_unowned_user_data_;
};

}  // namespace tabs

#endif  // CHROME_BROWSER_UI_TABS_TAB_FREEZING_VOTE_CONTROLLER_H_
