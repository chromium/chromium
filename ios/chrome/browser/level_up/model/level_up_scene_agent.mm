// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/level_up/model/level_up_scene_agent.h"

#import <UIKit/UIKit.h>

#import <map>
#import <string>

#import "base/check_op.h"
#import "base/functional/bind.h"
#import "base/logging.h"
#import "base/memory/raw_ptr.h"
#import "base/metrics/user_metrics.h"
#import "base/strings/sys_string_conversions.h"
#import "base/time/time.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/browser/level_up/model/level_up_metrics.h"
#import "ios/chrome/browser/level_up/model/level_up_service.h"
#import "ios/chrome/browser/level_up/model/level_up_service_factory.h"
#import "ios/chrome/browser/level_up/public/level_up_entry_point.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/incognito_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/level_up_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message_action.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// The listening scene agent whose window was last focused or interacted with.
__weak LevelUpSceneAgent* g_active_agent = nil;

// Number of `LevelUpSceneAgent` instances currently listening for user actions.
int g_listening_agent_count = 0;

}  // namespace

@interface LevelUpSceneAgent () <UIGestureRecognizerDelegate>
@end

@implementation LevelUpSceneAgent {
  // The callback registered with `base::AddActionCallback`.
  base::ActionCallback _actionCallback;
  // The level up service.
  raw_ptr<LevelUpService> _levelUpService;
  // Map from user action to task type for fast lookup.
  std::map<std::string, TaskType> _actionToTaskMap;
  // Map from user action to stat type for fast lookup.
  std::map<std::string, LevelUpTaskStatType> _actionToStatMap;
  // Gesture recognizer that detects touches and key presses on the window.
  UIGestureRecognizer* _gestureRecognizer;
}

- (void)setSceneState:(SceneState*)sceneState {
  [super setSceneState:sceneState];
  [self handleActivationLevel:sceneState.activationLevel];
}

- (void)sceneState:(SceneState*)sceneState
    transitionedToActivationLevel:(SceneActivationLevel)level {
  [self handleActivationLevel:level];
}

- (void)sceneStateDidDisableUI:(SceneState*)sceneState {
  [self stopListening];
}

// Handles scene activation level changes.
- (void)handleActivationLevel:(SceneActivationLevel)level {
  if (level >= SceneActivationLevelForegroundActive) {
    [self startListening];
    [self recordForegroundMetrics];
  } else {
    [self stopListening];
  }
}

// Records Level Up metrics when the scene becomes active in the foreground.
- (void)recordForegroundMetrics {
  if (!_levelUpService || !_levelUpService->IsOptedIn()) {
    return;
  }
  RecordLevelUpCurrentLevel(_levelUpService->GetCurrentLevel());
}

- (void)startListening {
  if (_actionCallback) {
    return;
  }

  ProfileIOS* profile = self.sceneState.profileState.profile;
  if (!profile) {
    return;
  }
  _levelUpService = LevelUpServiceFactory::GetForProfile(profile);
  if (!_levelUpService) {
    return;
  }

  _actionToTaskMap.clear();
  for (const auto& [type, info] : _levelUpService->GetTasks()) {
    for (const std::string& action : info->GetTriggerUserActions()) {
      _actionToTaskMap[action] = type;
    }
  }
  _actionToStatMap = _levelUpService->GetStatTriggerUserActions();

  __weak LevelUpSceneAgent* weakSelf = self;
  _actionCallback = base::BindRepeating(
      ^(const std::string& action, base::TimeTicks action_time) {
        [weakSelf onUserAction:action];
      });
  base::AddActionCallback(_actionCallback);
  g_listening_agent_count = g_listening_agent_count + 1;
  // A newly activated Split View window may have already called
  // `-makeKeyAndVisible` while inactive, leaving the prior window's focus
  // stale. Reset so actions fail closed until a window receives focus or input.
  if (g_listening_agent_count > 1) {
    g_active_agent = nil;
  }
  [self startObservingWindow];
}

- (void)stopListening {
  if (!_actionCallback) {
    return;
  }
  base::RemoveActionCallback(_actionCallback);
  _actionCallback.Reset();
  [self stopObservingWindow];
  g_listening_agent_count = g_listening_agent_count - 1;
  if (g_active_agent == self) {
    g_active_agent = nil;
  }
  _levelUpService = nullptr;
  _actionToTaskMap.clear();
  _actionToStatMap.clear();
}

- (void)dealloc {
  [self stopListening];
}

- (void)onUserAction:(const std::string&)action {
  if (!_levelUpService || !_levelUpService->IsOptedIn()) {
    return;
  }
  if (![self shouldHandleUserActions] || ![self currentBrowser]) {
    return;
  }

  if (![self isIncognitoVisible]) {
    auto statIt = _actionToStatMap.find(action);
    if (statIt != _actionToStatMap.end()) {
      _levelUpService->IncrementStatValue(statIt->second, 1);
    }
  }

  auto it = _actionToTaskMap.find(action);
  if (it != _actionToTaskMap.end()) {
    TaskType taskType = it->second;
    if (!_levelUpService->IsTaskCompleted(taskType)) {
      _levelUpService->MarkTaskCompleted(taskType);
      if (_levelUpService->IsUIEnabled()) {
        [self showCompletionSnackbarForTask:taskType];
      }
    }
  }
}

// Displays the completion snackbar for the given task.
- (void)showCompletionSnackbarForTask:(TaskType)taskType {
  const TaskInfo* taskInfo = _levelUpService->GetTaskInfo(taskType);
  if (!taskInfo) {
    return;
  }

  std::string message = taskInfo->GetCompletionSnackbarMessage();
  if (message.empty()) {
    return;
  }

  Browser* browser = [self currentBrowser];
  // By design, no completion snackbar is shown in incognito.
  if (!browser || [self isIncognitoVisible]) {
    return;
  }

  id<SnackbarCommands> snackbarHandler =
      HandlerForProtocol(browser->GetCommandDispatcher(), SnackbarCommands);

  SnackbarMessage* snackbarMessage =
      [[SnackbarMessage alloc] initWithTitle:base::SysUTF8ToNSString(message)];

  SnackbarMessageAction* action = [[SnackbarMessageAction alloc] init];
  action.title = l10n_util::GetNSString(IDS_IOS_LEVEL_UP_SNACKBAR_ACTION);

  __weak LevelUpSceneAgent* weakSelf = self;
  action.handler = ^{
    [weakSelf onSnackbarAction];
  };

  snackbarMessage.action = action;

  [snackbarHandler showSnackbarMessage:snackbarMessage];
}

#pragma mark - Private

// Returns whether this `LevelUpSceneAgent` handles user actions.
- (BOOL)shouldHandleUserActions {
  if (self.sceneState.activationLevel < SceneActivationLevelForegroundActive) {
    return NO;
  }
  LevelUpSceneAgent* activeAgent = g_active_agent;
  if (activeAgent) {
    return activeAgent == self;
  }
  // Single window works without a prior touch; multiple active windows fail
  // closed until one receives focus or input.
  return g_listening_agent_count == 1;
}

// Returns whether Incognito UI is currently visible in this scene.
- (BOOL)isIncognitoVisible {
  Browser* browser = [self currentBrowser];
  if (browser && browser->type() == Browser::Type::kIncognito) {
    return YES;
  }
  if (self.sceneState.incognitoState.incognitoContentVisible) {
    return YES;
  }
  TabGridState* tabGridState = self.sceneState.tabGridState;
  return tabGridState.tabGridVisible &&
         tabGridState.currentPage == TabGridPageIncognitoTabs;
}

// Starts observing touches, key presses, and key-window focus on the scene's
// window so interacting with it routes user actions to this agent.
- (void)startObservingWindow {
  UIWindow* window = self.sceneState.window;
  if (!window) {
    return;
  }
  _gestureRecognizer = [[UIGestureRecognizer alloc] initWithTarget:nil
                                                            action:nil];
  _gestureRecognizer.delegate = self;
  [window addGestureRecognizer:_gestureRecognizer];
  [[NSNotificationCenter defaultCenter]
      addObserver:self
         selector:@selector(windowDidBecomeKey:)
             name:UIWindowDidBecomeKeyNotification
           object:window];
}

// Stops observing the scene's window.
- (void)stopObservingWindow {
  [_gestureRecognizer.view removeGestureRecognizer:_gestureRecognizer];
  _gestureRecognizer = nil;
  // Pass `nil` for `object` so the observer is removed even if the weak
  // `sceneState.window` has already been cleared.
  [[NSNotificationCenter defaultCenter]
      removeObserver:self
                name:UIWindowDidBecomeKeyNotification
              object:nil];
}

// Marks this agent as active when its scene's window becomes key.
- (void)windowDidBecomeKey:(NSNotification*)notification {
  UIWindow* window = self.sceneState.window;
  if (!_actionCallback || !window || notification.object != window ||
      self.sceneState.activationLevel < SceneActivationLevelForegroundActive) {
    return;
  }
  g_active_agent = self;
}

// Returns the current active browser for the associated scene.
- (Browser*)currentBrowser {
  return self.sceneState.browserProviderInterface.currentBrowser;
}

// Called when the user taps the action button in the completion snackbar.
- (void)onSnackbarAction {
  Browser* browser = [self currentBrowser];
  if (!browser) {
    return;
  }

  // Since there is no active NTP, an NTP will be created before presenting
  // Level Up.
  id<SceneCommands> sceneHandler =
      HandlerForProtocol(browser->GetCommandDispatcher(), SceneCommands);
  __weak LevelUpSceneAgent* weakSelf = self;
  [sceneHandler prepareToPresentModalWithSnackbarDismissal:NO
                                                completion:^{
                                                  [weakSelf showLevelUp];
                                                }];
}

// Shows the Level Up UI.
- (void)showLevelUp {
  Browser* browser = [self currentBrowser];
  if (!browser) {
    return;
  }

  id<LevelUpCommands> levelUpHandler =
      HandlerForProtocol(browser->GetCommandDispatcher(), LevelUpCommands);
  [levelUpHandler showLevelUpFromEntryPoint:LevelUpEntryPoint::kSnackbar];
}

#pragma mark - UIGestureRecognizerDelegate

- (BOOL)gestureRecognizer:(UIGestureRecognizer*)gestureRecognizer
       shouldReceiveTouch:(UITouch*)touch {
  g_active_agent = self;
  return NO;
}

- (BOOL)gestureRecognizer:(UIGestureRecognizer*)gestureRecognizer
       shouldReceivePress:(UIPress*)press {
  g_active_agent = self;
  return NO;
}

@end
