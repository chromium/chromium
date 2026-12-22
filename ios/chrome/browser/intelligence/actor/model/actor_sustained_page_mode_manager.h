// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_SUSTAINED_PAGE_MODE_MANAGER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_SUSTAINED_PAGE_MODE_MANAGER_H_

namespace actor {

// Tracks whether the profile is in the background. Profile background and
// foreground notifications are driven by `ActorProfileAgent`. Owned by
// `ActorService`. Every method is safe to call when the feature is disabled.
class ActorSustainedPageModeManager {
 public:
  ActorSustainedPageModeManager();
  ~ActorSustainedPageModeManager();

  ActorSustainedPageModeManager(const ActorSustainedPageModeManager&) = delete;
  ActorSustainedPageModeManager& operator=(
      const ActorSustainedPageModeManager&) = delete;

  // Notifies the manager that the profile has no foreground scenes left.
  void OnProfileEnteredBackground();

  // Notifies the manager that a scene of the profile reached the foreground.
  void OnProfileEnteredForeground();

  // Returns whether the profile currently has no foreground scene.
  bool is_profile_in_background() const { return profile_in_background_; }

 private:
  // Whether the profile has been reported as having no foreground scenes.
  bool profile_in_background_ = false;
};

}  // namespace actor

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_SUSTAINED_PAGE_MODE_MANAGER_H_
