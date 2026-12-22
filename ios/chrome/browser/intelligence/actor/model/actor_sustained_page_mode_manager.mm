// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_sustained_page_mode_manager.h"

namespace actor {

ActorSustainedPageModeManager::ActorSustainedPageModeManager() = default;

ActorSustainedPageModeManager::~ActorSustainedPageModeManager() = default;

void ActorSustainedPageModeManager::OnProfileEnteredBackground() {
  profile_in_background_ = true;
}

void ActorSustainedPageModeManager::OnProfileEnteredForeground() {
  profile_in_background_ = false;
}

}  // namespace actor
