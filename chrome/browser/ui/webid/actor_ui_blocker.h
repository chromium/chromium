// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBID_ACTOR_UI_BLOCKER_H_
#define CHROME_BROWSER_UI_WEBID_ACTOR_UI_BLOCKER_H_

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "components/actor/core/task_id.h"

namespace actor {
class ActorTask;
}

namespace content {
class WebContents;
}

namespace webid {

// Observes ActorKeyedService to determine whether an active actor task is
// currently driving the RP WebContents and therefore suppressing FedCM UI.
class ActorUiBlocker {
 public:
  // Invoked on every relevant state change of an actor task on this tab (for
  // example, `kActing` to `kReflecting`), even when `can_show_ui` has not
  // changed from its previous value.
  using CanShowUiChangedCallback =
      base::RepeatingCallback<void(bool can_show_ui)>;

  ActorUiBlocker(content::WebContents* rp_web_contents,
                 CanShowUiChangedCallback on_can_show_ui_changed);
  ActorUiBlocker(const ActorUiBlocker&) = delete;
  ActorUiBlocker& operator=(const ActorUiBlocker&) = delete;
  ~ActorUiBlocker();

  // Returns true when no actor task is controlling `rp_web_contents_`.
  bool ShouldShowUi() const { return acting_task_id_.is_null(); }

  void SetActingTaskIdForTesting(actor::TaskId task_id);

 private:
  void OnActorTaskStateChanged(actor::ActorTask& task);
  void UpdateTaskId(actor::TaskId task_id);

  raw_ptr<content::WebContents> rp_web_contents_;
  CanShowUiChangedCallback on_can_show_ui_changed_;
  // The ID of the actor task currently acting on the tab, if any.
  actor::TaskId acting_task_id_;
  base::CallbackListSubscription actor_task_state_subscription_;
};

}  // namespace webid

#endif  // CHROME_BROWSER_UI_WEBID_ACTOR_UI_BLOCKER_H_
