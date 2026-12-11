// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/start_surface/ui_bundled/start_surface_util.h"

#import <string_view>

#import "base/apple/foundation_util.h"
#import "base/time/time.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/application_delegate/app_state_observer.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state_prefs.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/incognito_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_ui_blocker_state.h"
#import "ios/chrome/browser/shared/public/features/system_flags.h"
#import "ios/chrome/browser/start_surface/ui_bundled/start_surface_features.h"

namespace {

// The key to store the timestamp when the scene enters into background.
constexpr std::string_view kStartSurfaceSceneEnterIntoBackgroundTime =
    "StartSurfaceSceneEnterIntoBackgroundTime";

// Shared implementation to set the surface start time to a specific value.
void SetStartSurfaceSessionObjectForSceneStateImpl(SceneState* scene_state,
                                                   base::Time timestamp) {
  [scene_state.prefs setTime:timestamp
                      forKey:kStartSurfaceSceneEnterIntoBackgroundTime];
}

}  // namespace

namespace test {

void SetStartSurfaceSessionObjectForSceneStateForTesting(  // IN-TEST
    SceneState* scene_state,
    base::Time timestamp) {
  SetStartSurfaceSessionObjectForSceneStateImpl(scene_state, timestamp);
}

}  // namespace test

std::optional<base::Time> GetTimeMostRecentTabWasOpenForSceneState(
    SceneState* scene_state) {
  SceneStatePrefs* prefs = scene_state.prefs;
  const base::Time time =
      [prefs timeForKey:kStartSurfaceSceneEnterIntoBackgroundTime];
  return time != base::Time() ? std::make_optional(time) : std::nullopt;
}

std::optional<base::TimeDelta> GetTimeSinceMostRecentTabWasOpenForSceneState(
    SceneState* scene_state) {
  if (const std::optional<base::Time> timestamp =
          GetTimeMostRecentTabWasOpenForSceneState(scene_state)) {
    return base::Time::Now() - *timestamp;
  }
  return std::nullopt;
}

bool ShouldShowTabGroupInGridForSceneState(SceneState* scene_state) {
  const std::optional<base::TimeDelta> elapsed =
      GetTimeSinceMostRecentTabWasOpenForSceneState(scene_state);
  if (!elapsed.has_value()) {
    return false;
  }

  const base::TimeDelta min_duration = GetReturnToTabGroupInGridDuration();
  const base::TimeDelta max_duration =
      experimental_flags::GetReturnToHomeSurfaceDuration();

  if (*elapsed <= min_duration || *elapsed >= max_duration) {
    return false;
  }
  if (scene_state.uiBlockerState.presentingModalOverlay ||
      scene_state.startupHadExternalIntent) {
    return false;
  }
  return true;
}

bool ShouldShowStartSurfaceForSceneState(SceneState* scene_state) {
  const std::optional<base::TimeDelta> elapsed =
      GetTimeSinceMostRecentTabWasOpenForSceneState(scene_state);
  if (!elapsed.has_value() ||
      *elapsed < experimental_flags::GetReturnToHomeSurfaceDuration()) {
    return false;
  }
  if (scene_state.uiBlockerState.presentingModalOverlay ||
      scene_state.startupHadExternalIntent ||
      scene_state.incognitoState.incognitoContentVisible) {
    return false;
  }
  return true;
}

void SetStartSurfaceSessionObjectForSceneState(SceneState* scene_state) {
  SetStartSurfaceSessionObjectForSceneStateImpl(scene_state, base::Time::Now());
}
