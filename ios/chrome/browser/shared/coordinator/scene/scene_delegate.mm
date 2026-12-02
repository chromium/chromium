// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/coordinator/scene/scene_delegate.h"

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/check_op.h"
#import "base/files/file_path.h"
#import "base/ios/ios_util.h"
#import "base/notreached.h"
#import "base/path_service.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/sys_string_conversions.h"
#import "components/breadcrumbs/core/breadcrumb_persistent_storage_util.h"
#import "components/previous_session_info/previous_session_info.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/main_application_delegate.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/app/task_orchestrator.h"
#import "ios/chrome/app/task_request.h"
#import "ios/chrome/app/tests_hook.h"
#import "ios/chrome/browser/appearance/ui_bundled/appearance_customization.h"
#import "ios/chrome/browser/shared/coordinator/scene/chrome_connection_options.h"
#import "ios/chrome/browser/shared/model/paths/paths.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/chrome_overlay_window/chrome_overlay_window.h"
#import "ios/public/provider/chrome/browser/multiwindow/multiwindow_api.h"

namespace {

NSString* const kOriginDetectedKey = @"OriginDetectedKey";

// Set the breadcrumbs log in PreviousSessionInfo.
void SyncBreadcrumbsLog() {
  static dispatch_once_t once;
  dispatch_once(&once, ^{
    const base::FilePath storage_dir =
        base::PathService::CheckedGet(ios::DIR_USER_DATA);
    NSURL* breadcrumbs_file_url = base::apple::FilePathToNSURL(
        breadcrumbs::GetBreadcrumbPersistentStorageFilePath(storage_dir));
    dispatch_async(
        dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
          NSString* breadcrumbs =
              [NSString stringWithContentsOfURL:breadcrumbs_file_url
                                       encoding:NSUTF8StringEncoding
                                          error:NULL];
          [[PreviousSessionInfo sharedInstance] setBreadcrumbsLog:breadcrumbs];
        });
  });
}
}  // namespace

@implementation SceneDelegate {
  __strong UIWindow* _window;
}

- (void)dealloc {
  CHECK(!_sceneState, base::NotFatalUntil::M152);
}

#pragma mark - UIWindowSceneDelegate

- (UIWindow*)window {
  return _window;
}

// Ensure that `_window` is only set by `-createMainWindow:`.
- (void)setWindow:(UIWindow*)window {
  NOTREACHED();
}

- (void)windowScene:(UIWindowScene*)windowScene
    didUpdateEffectiveGeometry:
        (UIWindowSceneGeometry*)previousEffectiveGeometry {
  _sceneState.multipleScenesAvailable =
      [self multipleScenesAvailableForScene:_sceneState.scene];
}

#pragma mark - UISceneDelegate

- (void)scene:(UIScene*)scene
    willConnectToSession:(UISceneSession*)session
                 options:(UISceneConnectionOptions*)connectionOptions {
  // With iOS15 pre-warming, this appears to be the first callback after the
  // app is restored. Sync the breadcrumbs log as early as possible, before
  // any MetricKit crash reports may come in.
  SyncBreadcrumbsLog();

  ChromeConnectionOptions* chromeOptions =
      tests_hook::GetOverriddenConnectionOptions();
  if (!chromeOptions) {
    chromeOptions = [[ChromeConnectionOptions alloc]
        initWithConnectionOptions:connectionOptions];
  }

  [self scene:scene willConnectToSession:session chromeOptions:chromeOptions];
}

- (void)scene:(UIScene*)scene
    willConnectToSession:(UISceneSession*)session
           chromeOptions:(ChromeConnectionOptions*)options {
  CHECK(!_sceneState);
  MainApplicationDelegate* appDelegate =
      base::apple::ObjCCastStrict<MainApplicationDelegate>(
          UIApplication.sharedApplication.delegate);

  [self createMainWindow:base::apple::ObjCCastStrict<UIWindowScene>(scene)
                appState:appDelegate.appState];

  _sceneState = [[SceneState alloc] init];
  _sceneController = [[SceneController alloc] initWithSceneState:_sceneState];
  _sceneState.controller = _sceneController;

  _sceneState.window = _window;
  _sceneState.scene = _window.windowScene;
  _sceneState.currentOrigin = [self originFromSession:session options:options];
  _sceneState.activationLevel = SceneActivationLevelBackground;
  _sceneState.multipleScenesAvailable =
      [self multipleScenesAvailableForScene:_sceneState.scene];
  if (IsEnableNewStartupFlowEnabled()) {
    if (options.shortcutItem) {
      [self addTaskRequestForShortcutItem:options.shortcutItem
                              isColdStart:YES
                                  handler:nil];
    }
    if (options.URLContexts.count != 0) {
      for (UIOpenURLContext* URLContext in options.URLContexts) {
        [self addTaskRequestForURLContext:URLContext isColdStart:YES];
      }
    }
    if (options.userActivities.count != 0) {
      for (NSUserActivity* userActivity in options.userActivities) {
        [self addTaskRequestForUserActivity:userActivity isColdStart:YES];
      }
    }
  } else {
    _sceneState.connectionOptions = options;
  }

  if (options.shortcutItem != nil || options.URLContexts.count != 0 ||
      options.userActivities.count != 0) {
    _sceneState.startupHadExternalIntent = YES;
  }

  [appDelegate.appState sceneStateConnected:_sceneState];
}

- (void)sceneDidDisconnect:(UIScene*)scene {
  CHECK(_sceneState);
  MainApplicationDelegate* appDelegate =
      base::apple::ObjCCastStrict<MainApplicationDelegate>(
          UIApplication.sharedApplication.delegate);
  [appDelegate.appState sceneStateDisconnected:_sceneState];

  if (IsClearRootViewControllerAfterSceneDisconnectEnabled()) {
    _sceneState.activationLevel = SceneActivationLevelDisconnected;
    _window.rootViewController = nil;
  } else {
    _window.rootViewController = nil;
    _sceneState.activationLevel = SceneActivationLevelDisconnected;
  }
  _sceneState = nil;
  // Setting the level to Disconnected had the side effect of tearing down the
  // controller’s UI.
  _sceneController = nil;
}

#pragma mark - private

- (WindowActivityOrigin)originFromSession:(UISceneSession*)session
                                  options:(ChromeConnectionOptions*)options {
  WindowActivityOrigin origin = WindowActivityUnknownOrigin;

  // When restoring the session, the origin is set to restore to avoid
  // observers treating this as a new request. Also the only time the origin
  // can be correctly detected is on the first observation, because subsequent
  // view are restored, and do not contain the user activities. The key
  // kOriginDetectedKey is set in the session uerInfo to track just that.
  if (session.userInfo[kOriginDetectedKey]) {
    origin = WindowActivityRestoredOrigin;
  } else {
    NSMutableDictionary* userInfo =
        [NSMutableDictionary dictionaryWithDictionary:session.userInfo];
    userInfo[kOriginDetectedKey] = kOriginDetectedKey;
    session.userInfo = userInfo;
    origin = WindowActivityExternalOrigin;
    for (NSUserActivity* activity in options.userActivities) {
      WindowActivityOrigin activityOrigin = OriginOfActivity(activity);
      if (activityOrigin != WindowActivityUnknownOrigin) {
        origin = activityOrigin;
        break;
      }
    }
  }

  return origin;
}

- (BOOL)multipleScenesAvailableForScene:(UIWindowScene*)scene {
  return base::ios::IsMultipleScenesSupported() &&
         ios::provider::IsWindowSceneActivationAllowed(scene) &&
         !tests_hook::IsWindowSceneOnDuoCoverDisplay(scene);
}

#pragma mark Transitioning to the Foreground

- (void)sceneWillEnterForeground:(UIScene*)scene {
  if (tests_hook::ShouldPauseStartupAtBackgroundStage()) {
    return;
  }
  _sceneState.currentOrigin = WindowActivityRestoredOrigin;
  _sceneState.activationLevel = SceneActivationLevelForegroundInactive;
}

- (void)sceneDidBecomeActive:(UIScene*)scene {
  if (tests_hook::ShouldPauseStartupAtBackgroundStage()) {
    return;
  }
  _sceneState.currentOrigin = WindowActivityRestoredOrigin;
  _sceneState.activationLevel = SceneActivationLevelForegroundActive;
}

#pragma mark Transitioning to the Background

- (void)sceneWillResignActive:(UIScene*)scene {
  _sceneState.activationLevel = SceneActivationLevelForegroundInactive;
}

- (void)sceneDidEnterBackground:(UIScene*)scene {
  _sceneState.activationLevel = SceneActivationLevelBackground;
}

- (void)scene:(UIScene*)scene
    openURLContexts:(NSSet<UIOpenURLContext*>*)URLContexts {
  DCHECK(!_sceneState.URLContextsToOpen);
  _sceneState.startupHadExternalIntent = YES;
  if (IsEnableNewStartupFlowEnabled()) {
    for (UIOpenURLContext* URLContext in URLContexts) {
      [self addTaskRequestForURLContext:URLContext isColdStart:NO];
    }
  } else {
    _sceneState.URLContextsToOpen = URLContexts;
  }
}

- (void)windowScene:(UIWindowScene*)windowScene
    performActionForShortcutItem:(UIApplicationShortcutItem*)shortcutItem
               completionHandler:(void (^)(BOOL succeeded))completionHandler {
  _sceneState.startupHadExternalIntent = YES;
  if (IsEnableNewStartupFlowEnabled()) {
    [self addTaskRequestForShortcutItem:shortcutItem
                            isColdStart:NO
                                handler:completionHandler];
  } else {
    [_sceneController performActionForShortcutItem:shortcutItem
                                 completionHandler:completionHandler];
  }
}

- (void)scene:(UIScene*)scene
    continueUserActivity:(NSUserActivity*)userActivity {
  _sceneState.startupHadExternalIntent = YES;
  if (IsEnableNewStartupFlowEnabled()) {
    [self addTaskRequestForUserActivity:userActivity isColdStart:NO];
  } else {
    _sceneState.pendingUserActivity = userActivity;
  }
}

#pragma mark - Task Helpers

- (void)addTaskRequestForShortcutItem:(UIApplicationShortcutItem*)shortcutItem
                          isColdStart:(BOOL)isColdStart
                              handler:(void (^)(BOOL))completionHandler {
  TaskRequest* request = [TaskRequest taskForShortcutItem:shortcutItem
                                               sceneState:_sceneState
                                                  handler:completionHandler
                                              isColdStart:isColdStart];
  [self addTaskRequest:request];
}

- (void)addTaskRequestForURLContext:(UIOpenURLContext*)URLContext
                        isColdStart:(BOOL)isColdStart {
  TaskRequest* request = [TaskRequest taskForURLContext:URLContext
                                             sceneState:_sceneState
                                            isColdStart:isColdStart];
  [self addTaskRequest:request];
}

- (void)addTaskRequestForUserActivity:(NSUserActivity*)userActivity
                          isColdStart:(BOOL)isColdStart {
  TaskRequest* request = [TaskRequest taskForUserActivity:userActivity
                                               sceneState:_sceneState
                                              isColdStart:isColdStart];
  [self addTaskRequest:request];
}

// Adds `request` to the task orchestrator.
- (void)addTaskRequest:(TaskRequest*)request {
  // Access `AppState` through the application delegate because during cold
  // start the scene's `ProfileState` has not yet been connected.
  MainApplicationDelegate* appDelegate =
      base::apple::ObjCCastStrict<MainApplicationDelegate>(
          UIApplication.sharedApplication.delegate);

  [appDelegate.appState.taskOrchestrator addTaskRequest:request];
}

#pragma mark - Private

// Creates the main window if necessary. May be called again if the SceneState
// is disconnected and reconnected programmatically (e.g. while switching the
// loaded ProfileIOS).
- (void)createMainWindow:(UIWindowScene*)windowScene
                appState:(AppState*)appState {
  if (!_window) {
    // Sizing of the window is handled by UIKit.
    _window = [[ChromeOverlayWindow alloc] initWithWindowScene:windowScene];

    CustomizeUIWindowAppearance(_window);

    // Assign an a11y identifier for using in EGTest.
    // See comment for [ChromeMatchersAppInterface windowWithNumber:] matcher
    // for context.
    _window.accessibilityIdentifier = base::SysUTF8ToNSString(
        base::NumberToString(appState.connectedScenes.count));
  }

  CHECK([_window isKindOfClass:[ChromeOverlayWindow class]]);
  CHECK_EQ(_window.windowScene, windowScene);
}

@end
