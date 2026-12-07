// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_UI_NOOP_ACTOR_UI_STATE_MANAGER_H_
#define CHROME_BROWSER_ACTOR_UI_NOOP_ACTOR_UI_STATE_MANAGER_H_

#include "build/build_config.h"
#include "chrome/browser/actor/ui/actor_ui_state_manager_interface.h"

namespace actor::ui {

// An ActorUiStateManagerInterface that drops every UI event. Tasks created
// with it show none of the UI that the profile-wide ActorUiStateManager drives.
class NoOpActorUiStateManager : public ActorUiStateManagerInterface {
 public:
  NoOpActorUiStateManager();
  NoOpActorUiStateManager(const NoOpActorUiStateManager&) = delete;
  NoOpActorUiStateManager& operator=(const NoOpActorUiStateManager&) = delete;
  ~NoOpActorUiStateManager() override;

  // ActorUiStateManagerInterface:
  void OnUiEvent(AsyncUiEvent event, UiCompleteCallback callback) override;
  void OnUiEvent(SyncUiEvent event) override;
#if !BUILDFLAG(IS_ANDROID)
  void LazyInitTabTracker() override;
#endif
  base::WeakPtr<ActorNavigationThrottle::Delegate> GetNavigationDelegate()
      override;
};

}  // namespace actor::ui

#endif  // CHROME_BROWSER_ACTOR_UI_NOOP_ACTOR_UI_STATE_MANAGER_H_
