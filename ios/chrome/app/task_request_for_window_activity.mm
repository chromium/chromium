// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/app/task_request_for_window_activity.h"

#import "base/check.h"
#import "base/notreached.h"
#import "ios/chrome/app/application_delegate/tab_opening.h"
#import "ios/chrome/app/application_mode.h"
#import "ios/chrome/app/task_request_private.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_controller.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/tab_activity_utils.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/browser/window_activities/model/window_activity_helpers.h"
#import "url/gurl.h"

namespace {

// Returns the application mode matching `incognito`.
ApplicationMode ApplicationModeForIncognito(bool incognito) {
  return incognito ? ApplicationMode::INCOGNITO : ApplicationMode::NORMAL;
}

}  // namespace

@implementation TaskRequestForWindowActivity {
  NSUserActivity* _userActivity;
}

+ (BOOL)isWindowActivity:(NSUserActivity*)userActivity {
  return ActivityIsURLLoad(userActivity) || ActivityIsTabMove(userActivity);
}

- (instancetype)initWithUserActivity:(NSUserActivity*)userActivity
                          sceneState:(SceneState*)sceneState
                         isColdStart:(BOOL)isColdStart {
  if ((self = [super initWithSceneState:sceneState isColdStart:isColdStart])) {
    CHECK([TaskRequestForWindowActivity isWindowActivity:userActivity],
          base::NotFatalUntil::M170);
    _userActivity = userActivity;
  }
  return self;
}

#pragma mark - TaskRequest

- (void)execute {
  if (ActivityIsTabMove(_userActivity)) {
    [self moveTab];
  } else if (ActivityIsURLLoad(_userActivity)) {
    UrlLoadParams params = LoadParamsFromActivity(_userActivity);
    [self openTabInMode:ApplicationModeForIncognito(params.in_incognito)
          urlLoadParams:params];
  } else {
    NOTREACHED(base::NotFatalUntil::M170);
  }
}

- (std::optional<ApplicationMode>)initialUIMode {
  if (!ActivityIsTabMove(_userActivity)) {
    return std::nullopt;
  }
  return ApplicationModeForIncognito(
      GetIncognitoFromTabMoveActivity(_userActivity));
}

#pragma mark - Private

// Moves the tab of the activity to the browser of the scene matching its mode,
// or opens a new tab if the tab doesn't exist anymore.
- (void)moveTab {
  const BOOL incognito = GetIncognitoFromTabMoveActivity(_userActivity);
  id<BrowserProviderInterface> interface =
      self.sceneState.browserProviderInterface;
  Browser* browser =
      incognito ? interface.incognitoBrowser : interface.mainBrowser;
  if (browser && IsTabActivityValid(_userActivity, browser->GetProfile())) {
    HandleTabMoveActivity(_userActivity, browser);
    return;
  }
  [self openTabInMode:ApplicationModeForIncognito(incognito)
        urlLoadParams:UrlLoadParams::InNewTab(GURL(kChromeUINewTabURL))];
}

// Opens or reuses a tab in `mode` with `params`.
- (void)openTabInMode:(ApplicationMode)mode
        urlLoadParams:(const UrlLoadParams&)params {
  id<TabOpening> tabOpener = self.sceneState.controller;
  [tabOpener openOrReuseTabInMode:mode
                withUrlLoadParams:params
              tabOpenedCompletion:nil];
}

@end
