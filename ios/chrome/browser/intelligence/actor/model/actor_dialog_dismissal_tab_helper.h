// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_DIALOG_DISMISSAL_TAB_HELPER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_DIALOG_DISMISSAL_TAB_HELPER_H_

#import "base/callback_list.h"
#import "base/memory/raw_ref.h"
#import "ios/web/public/web_state_user_data.h"

namespace actor {
enum class ActorControlState;
}  // namespace actor

namespace web {
class WebState;
}  // namespace web

// Observes `ActorTabHelper` on a `WebState` and dismisses open blocking web
// dialogs when an actor task takes control of the tab. Must be attached after
// `ActorTabHelper` and `OverlayRequestQueue`.
class ActorDialogDismissalTabHelper
    : public web::WebStateUserData<ActorDialogDismissalTabHelper> {
 public:
  ActorDialogDismissalTabHelper(const ActorDialogDismissalTabHelper&) = delete;
  ActorDialogDismissalTabHelper& operator=(
      const ActorDialogDismissalTabHelper&) = delete;

  ~ActorDialogDismissalTabHelper() override;

 private:
  friend class web::WebStateUserData<ActorDialogDismissalTabHelper>;

  explicit ActorDialogDismissalTabHelper(web::WebState* web_state);

  // Called when the associated `ActorTabHelper`'s control state changes.
  void OnControlStateChanged(actor::ActorControlState previous_control_state,
                             actor::ActorControlState new_control_state);

  // Dismisses open blocking web dialogs if the tab is currently controlled by
  // an actor task.
  void DismissOpenDialogsIfActuating();

  // The `WebState` this helper is attached to.
  const raw_ref<web::WebState> web_state_;

  // Subscription to `ActorTabHelper` control state changes.
  base::CallbackListSubscription actor_control_state_subscription_;
};

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_DIALOG_DISMISSAL_TAB_HELPER_H_
