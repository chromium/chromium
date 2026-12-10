// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_browser_agent.h"

#import "base/check.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_service_factory.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/actor_overlay_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/web/public/web_state.h"

ActorBrowserAgent::ActorBrowserAgent(Browser* browser)
    : BrowserUserData<ActorBrowserAgent>(browser),
      browser_id_(SessionID::NewUnique()) {
  CHECK(browser);
  web_state_list_observation_.Observe(browser->GetWebStateList());
  UpdateActiveWebState(nullptr,
                       browser->GetWebStateList()->GetActiveWebState());
}

ActorBrowserAgent::~ActorBrowserAgent() = default;

SessionID ActorBrowserAgent::browser_id() const {
  return browser_id_;
}

void ActorBrowserAgent::WebStateListDidChange(
    WebStateList* web_state_list,
    const WebStateListChange& change,
    const WebStateListStatus& status) {
  if (status.active_web_state_change()) {
    UpdateActiveWebState(status.old_active_web_state,
                         status.new_active_web_state);
  }

  if (change.type() != WebStateListChange::Type::kDetach) {
    return;
  }
  const WebStateListChangeDetach& detach =
      change.As<WebStateListChangeDetach>();
  if (!detach.is_closing()) {
    // The tab is moved, e.g. to another window: its task keeps running.
    return;
  }
  web::WebState* closed_web_state = detach.detached_web_state();
  ActorTabHelper* tab_helper = ActorTabHelper::FromWebState(closed_web_state);
  if (tab_helper && tab_helper->closed_by_task()) {
    // The task closes this tab as one of its actions: it keeps running.
    return;
  }
  // A task cannot continue without the tab it controls. It is ended here, as
  // there are too many ways of closing a tab to end it from each of them.
  // TODO(crbug.com/579485200): Also end the task when the last tab of a group
  // is replaced instead of closed.
  // The service belongs to the original profile, also for incognito tabs. It
  // is not created here: no task can control the tab if it does not exist yet.
  actor::ActorService* actor_service =
      actor::ActorServiceFactory::GetForProfileIfExists(
          browser_->GetProfile()->GetOriginalProfile());
  if (!actor_service) {
    return;
  }
  actor_service->StopTaskControllingWebState(
      closed_web_state, detach.is_user_action()
                            ? actor::ActorTaskStoppedReason::kStoppedByUser
                            : actor::ActorTaskStoppedReason::kTabDetached);
}

void ActorBrowserAgent::WebStateListDestroyed(WebStateList* web_state_list) {
  tab_helper_observation_.Reset();
  web_state_list_observation_.Reset();
}

void ActorBrowserAgent::OnControlStateChanged(
    ActorTabHelper* tab_helper,
    web::WebState* web_state,
    actor::ActorControlState previous_control_state,
    actor::ActorControlState new_control_state) {
  UpdateOverlayForControlState(new_control_state);
}

void ActorBrowserAgent::UpdateActiveWebState(web::WebState* old_web_state,
                                             web::WebState* new_web_state) {
  if (old_web_state == new_web_state) {
    return;
  }

  tab_helper_observation_.Reset();

  ActorTabHelper* old_tab_helper =
      old_web_state ? ActorTabHelper::FromWebState(old_web_state) : nullptr;
  const actor::ActorControlState old_control_state =
      old_tab_helper ? old_tab_helper->GetControlState()
                     : actor::ActorControlState::kInactive;

  ActorTabHelper* new_tab_helper =
      new_web_state ? ActorTabHelper::FromWebState(new_web_state) : nullptr;
  const actor::ActorControlState new_control_state =
      new_tab_helper ? new_tab_helper->GetControlState()
                     : actor::ActorControlState::kInactive;

  if (old_control_state != new_control_state) {
    UpdateOverlayForControlState(new_control_state);
  }

  if (new_tab_helper) {
    tab_helper_observation_.Observe(new_tab_helper);
  }
}

void ActorBrowserAgent::UpdateOverlayForControlState(
    actor::ActorControlState control_state) {
  id<ActorOverlayCommands> handler = HandlerForProtocol(
      browser_->GetCommandDispatcher(), ActorOverlayCommands);
  switch (control_state) {
    case actor::ActorControlState::kInactive:
      [handler hideActorOverlay];
      break;
    case actor::ActorControlState::kActorControlled:
      [handler showActorOverlayWithScrim];
      break;
    case actor::ActorControlState::kUserControlled:
      [handler showActorOverlayWithoutScrim];
      break;
  }
}
