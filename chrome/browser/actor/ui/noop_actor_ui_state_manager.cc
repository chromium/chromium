// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/ui/noop_actor_ui_state_manager.h"

#include <utility>

#include "build/build_config.h"
#include "chrome/common/actor/action_result.h"

namespace actor::ui {

NoOpActorUiStateManager::NoOpActorUiStateManager() = default;

NoOpActorUiStateManager::~NoOpActorUiStateManager() = default;

void NoOpActorUiStateManager::OnUiEvent(AsyncUiEvent event,
                                        UiCompleteCallback callback) {
  std::move(callback).Run(MakeOkResult());
}

void NoOpActorUiStateManager::OnUiEvent(SyncUiEvent event) {}

#if !BUILDFLAG(IS_ANDROID)
void NoOpActorUiStateManager::LazyInitTabTracker() {}
#endif

base::WeakPtr<ActorNavigationThrottle::Delegate>
NoOpActorUiStateManager::GetNavigationDelegate() {
  return nullptr;
}

}  // namespace actor::ui
