// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_dialog_dismissal_tab_helper.h"

#import "base/check.h"
#import "base/check_deref.h"
#import "base/check_op.h"
#import "base/functional/bind.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/intelligence/actor/util/actor_dialog_utils.h"
#import "ios/chrome/browser/overlays/model/public/overlay_modality.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue.h"
#import "ios/web/public/web_state.h"

ActorDialogDismissalTabHelper::ActorDialogDismissalTabHelper(
    web::WebState* web_state)
    : web_state_(CHECK_DEREF(web_state)) {
  ActorTabHelper* actor_tab_helper =
      ActorTabHelper::FromWebState(&web_state_.get());
  CHECK(actor_tab_helper);
  CHECK(OverlayRequestQueue::FromWebState(&web_state_.get(),
                                          OverlayModality::kWebContentArea));
  actor_control_state_subscription_ =
      actor_tab_helper->AddControlStateChangedCallback(base::BindRepeating(
          &ActorDialogDismissalTabHelper::OnControlStateChanged,
          base::Unretained(this)));
  DismissOpenDialogsIfActuating();
}

ActorDialogDismissalTabHelper::~ActorDialogDismissalTabHelper() = default;

void ActorDialogDismissalTabHelper::OnControlStateChanged(
    actor::ActorControlState previous_control_state,
    actor::ActorControlState new_control_state) {
  CHECK_NE(previous_control_state, new_control_state);
  DismissOpenDialogsIfActuating();
}

void ActorDialogDismissalTabHelper::DismissOpenDialogsIfActuating() {
  if (!ActorTabHelper::IsActorControlled(&web_state_.get())) {
    return;
  }

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      &web_state_.get(), OverlayModality::kWebContentArea);
  if (queue->size() > 0 &&
      ShouldSuppressDialogDuringActuation(
          &web_state_.get(), ActorSuppressedDialogType::kPreExistingDialogs)) {
    queue->CancelAllRequests();
  }
}
