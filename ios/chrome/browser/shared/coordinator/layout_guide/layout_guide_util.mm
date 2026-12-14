// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"

#import "base/check.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_scene_agent.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"

LayoutGuideCenter* LayoutGuideCenterForBrowser(Browser* browser) {
  CHECK(browser) << "Use the new Scene scoped center.";

  SceneState* sceneState = browser->GetSceneState();
  LayoutGuideSceneAgent* layoutGuideSceneAgent =
      [LayoutGuideSceneAgent agentFromScene:sceneState];
  CHECK(layoutGuideSceneAgent);

  ProfileIOS* profile = browser->GetProfile();
  if (profile && profile->IsOffTheRecord()) {
    return layoutGuideSceneAgent.incognitoLayoutGuideCenter;
  } else {
    return layoutGuideSceneAgent.regularLayoutGuideCenter;
  }
}

LayoutGuideCenter* LayoutGuideCenterForScene(SceneState* sceneState) {
  LayoutGuideSceneAgent* layoutGuideSceneAgent =
      [LayoutGuideSceneAgent agentFromScene:sceneState];
  return layoutGuideSceneAgent.sceneLayoutGuideCenter;
}
