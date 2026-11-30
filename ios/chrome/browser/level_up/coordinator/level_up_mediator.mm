// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/level_up/coordinator/level_up_mediator.h"

#import <memory>
#import <set>
#import <vector>

#import "base/memory/raw_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "components/prefs/ios/pref_observer_bridge.h"
#import "components/prefs/pref_change_registrar.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/objc/identity_manager_observer_bridge.h"
#import "ios/chrome/browser/level_up/coordinator/level_up_category.h"
#import "ios/chrome/browser/level_up/coordinator/level_up_stat.h"
#import "ios/chrome/browser/level_up/coordinator/level_up_task.h"
#import "ios/chrome/browser/level_up/model/level_up_metrics.h"
#import "ios/chrome/browser/level_up/model/level_up_service.h"
#import "ios/chrome/browser/level_up/model/level_up_service_observer_bridge.h"
#import "ios/chrome/browser/level_up/model/task_info.h"
#import "ios/chrome/browser/level_up/model/task_types.h"
#import "ios/chrome/browser/level_up/ui/level_up_all_tasks_consumer.h"
#import "ios/chrome/browser/level_up/ui/level_up_consumer.h"
#import "ios/chrome/browser/level_up/ui/level_up_profile_consumer.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/avatar/avatar_provider.h"
#import "ios/chrome/browser/signin/model/constants.h"
#import "ios/chrome/browser/signin/model/system_identity.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

@interface LevelUpMediator () <IdentityManagerObserving,
                               PrefObserverDelegate,
                               LevelUpServiceObserving>
@end

@implementation LevelUpMediator {
  // The authentication service.
  raw_ptr<AuthenticationService> _authService;
  // The identity manager.
  raw_ptr<signin::IdentityManager> _identityManager;
  // Bridge to register for IdentityManager changes.
  std::unique_ptr<signin::IdentityManagerObserverBridge>
      _identityManagerObserverBridge;
  // The level up service.
  raw_ptr<LevelUpService> _levelUpService;
  // The pref service.
  raw_ptr<PrefService> _prefService;
  // The currently displayed identity.
  id<SystemIdentity> _currentIdentity;
  // The list of task categories.
  NSArray<LevelUpCategory*>* _categories;

  // Registrar for user Pref changes notifications.
  PrefChangeRegistrar _prefChangeRegistrar;
  // Bridge to listen to Pref changes.
  std::unique_ptr<PrefObserverBridge> _prefObserverBridge;
  // Bridge to listen to LevelUpService changes.
  std::unique_ptr<LevelUpServiceObserverBridge> _levelUpServiceObserverBridge;
  // The active level variable.
  int _level;
  // The number of remaining tasks to reach the next level.
  int _remainingTasksForNextLevel;
  // The list of recommended tasks.
  NSMutableArray<LevelUpTask*>* _recommendedTasks;
}

- (instancetype)
    initWithAuthenticationService:(AuthenticationService*)authService
                  identityManager:(signin::IdentityManager*)identityManager
                   levelUpService:(LevelUpService*)levelUpService
                      prefService:(PrefService*)prefService {
  self = [super init];
  if (self) {
    CHECK(authService);
    CHECK(identityManager);
    _authService = authService;
    _identityManager = identityManager;
    _identityManagerObserverBridge =
        std::make_unique<signin::IdentityManagerObserverBridge>(
            _identityManager, self);
    _levelUpService = levelUpService;
    _prefService = prefService;
    _prefObserverBridge = std::make_unique<PrefObserverBridge>(self);
    _prefChangeRegistrar.Init(prefService);
    _prefObserverBridge->ObserveChangesForPreference(prefs::kLevelUpUIEnabled,
                                                     &_prefChangeRegistrar);
    _prefObserverBridge->ObserveChangesForPreference(prefs::kLevelUpOptIn,
                                                     &_prefChangeRegistrar);
    _prefObserverBridge->ObserveChangesForPreference(
        prefs::kLevelUpNewTasksNotificationEnabled, &_prefChangeRegistrar);
    _levelUpServiceObserverBridge =
        std::make_unique<LevelUpServiceObserverBridge>(_levelUpService, self);
  }
  return self;
}

- (void)setProfileConsumer:(id<LevelUpProfileConsumer>)profileConsumer {
  _profileConsumer = profileConsumer;

  // Skip doing unnecessary work if there's no consumer for it.
  if (!self.profileConsumer) {
    return;
  }

  [self updateProfileInfo];
}

- (void)setConsumer:(id<LevelUpConsumer>)consumer {
  _consumer = consumer;

  // Skip doing unnecessary work if there's no consumer for it.
  if (!self.consumer) {
    return;
  }

  if ([self.consumer
          respondsToSelector:@selector(setProgressUpdatesEnabled:)]) {
    BOOL updatesEnabled = _prefService->GetBoolean(prefs::kLevelUpUIEnabled);
    [self.consumer setProgressUpdatesEnabled:updatesEnabled];
  }

  if ([self.consumer
          respondsToSelector:@selector(setNewTasksNotificationEnabled:)]) {
    BOOL newTasksNotificationEnabled =
        _prefService->GetBoolean(prefs::kLevelUpNewTasksNotificationEnabled);
    [self.consumer setNewTasksNotificationEnabled:newTasksNotificationEnabled];
  }

  _level = _levelUpService->GetCurrentLevel();

  auto [remainingTasksForNextLevel, totalTasksForNextLevel] =
      _levelUpService->GetTasksRemainingForNextLevel();
  _remainingTasksForNextLevel = remainingTasksForNextLevel;

  if ([self.consumer
          respondsToSelector:@selector(setLevel:remainingTasksForNextLevel:
                                       totalTasksForNextLevel:)]) {
    [self.consumer setLevel:_level
        remainingTasksForNextLevel:_remainingTasksForNextLevel
            totalTasksForNextLevel:totalTasksForNextLevel];
  }
  [self createRecommendedTasks];
  [self configureTaskStat];
}

- (void)setAllTasksConsumer:(id<LevelUpAllTasksConsumer>)allTasksConsumer {
  _allTasksConsumer = allTasksConsumer;
  [self updateAllTasksConsumer];
}

- (void)disconnect {
  _identityManagerObserverBridge.reset();
  _prefObserverBridge.reset();
  _levelUpServiceObserverBridge.reset();
  _prefChangeRegistrar.Reset();
  _recommendedTasks = nil;
  _categories = nil;
  _authService = nullptr;
  _identityManager = nullptr;
  _levelUpService = nullptr;
  _prefService = nullptr;
}

#pragma mark - PrefObserverDelegate

- (void)onPreferenceChanged:(const std::string&)preferenceName {
  if (preferenceName == prefs::kLevelUpUIEnabled) {
    BOOL updatesEnabled = _prefService->GetBoolean(prefs::kLevelUpUIEnabled);
    if ([self.consumer
            respondsToSelector:@selector(setProgressUpdatesEnabled:)]) {
      [self.consumer setProgressUpdatesEnabled:updatesEnabled];
    }
  } else if (preferenceName == prefs::kLevelUpOptIn) {
    if (_prefService && !_prefService->GetBoolean(prefs::kLevelUpOptIn)) {
      [self.delegate levelUpMediatorWantsToBeDismissed:self];
    }
  } else if (preferenceName == prefs::kLevelUpNewTasksNotificationEnabled) {
    BOOL newTasksNotificationEnabled =
        _prefService->GetBoolean(prefs::kLevelUpNewTasksNotificationEnabled);
    if ([self.consumer
            respondsToSelector:@selector(setNewTasksNotificationEnabled:)]) {
      [self.consumer
          setNewTasksNotificationEnabled:newTasksNotificationEnabled];
    }
  }
}

#pragma mark - LevelUpServiceObserving

- (void)levelUpServiceDidCompleteTask:(LevelUpService*)service {
  [self updateConsumer];
  // Not gated on a level change like `updateConsumer`: the "All tasks" page
  // lists every task, and a completion can leave the level and remaining count
  // unchanged (e.g. once the max level is reached).
  [self updateAllTasksConsumer];
}

- (void)levelUpServiceDidUpdateStats:(LevelUpService*)service {
  [self configureTaskStat];
}

#pragma mark - Private

// Updates the consumer with the latest data from the LevelUpService.
- (void)updateConsumer {
  if (!self.consumer) {
    return;
  }

  int currentLevel = _levelUpService->GetCurrentLevel();

  auto [remainingTasksForNextLevel, totalTasksForNextLevel] =
      _levelUpService->GetTasksRemainingForNextLevel();

  if (_level != currentLevel ||
      _remainingTasksForNextLevel != remainingTasksForNextLevel) {
    _level = currentLevel;
    _remainingTasksForNextLevel = remainingTasksForNextLevel;
    if ([self.consumer
            respondsToSelector:@selector(setLevel:remainingTasksForNextLevel:
                                         totalTasksForNextLevel:)]) {
      [self.consumer setLevel:_level
          remainingTasksForNextLevel:_remainingTasksForNextLevel
              totalTasksForNextLevel:totalTasksForNextLevel];
    }
    [self updateRecommendedTasks];
    [self configureTaskStat];
  }
}

// Pushes new categories (no previous entry) or updated categories (different
// completed count) to AllTasksConsumer.
- (void)updateAllTasksConsumer {
  // The all tasks consumer is only set while the "All tasks" page is shown.
  if (!self.allTasksConsumer) {
    return;
  }

  NSMutableDictionary<NSString*, LevelUpCategory*>* previousCategories =
      [[NSMutableDictionary alloc] init];
  for (LevelUpCategory* category in _categories) {
    previousCategories[category.title] = category;
  }

  NSArray<LevelUpCategory*>* categories = [self groupTasksByCategories];
  for (LevelUpCategory* category in categories) {
    LevelUpCategory* previous = previousCategories[category.title];
    BOOL changed = !previous || previous.completedTasks.count !=
                                    category.completedTasks.count;
    if (changed) {
      [self.allTasksConsumer setCategory:category];
    }
  }
  _categories = categories;
}

// Groups all `LevelUpService` tasks into their `LevelUpCategory`, with the
// current completion state of each task.
- (NSArray<LevelUpCategory*>*)groupTasksByCategories {
  NSMutableArray<LevelUpTask*>* productivityTasks =
      [[NSMutableArray alloc] init];
  NSMutableArray<LevelUpTask*>* safetyTasks = [[NSMutableArray alloc] init];
  NSMutableArray<LevelUpTask*>* searchTasks = [[NSMutableArray alloc] init];

  const auto& tasks = _levelUpService->GetTasks();
  for (const auto& [type, info] : tasks) {
    BOOL completed = _levelUpService->IsTaskCompleted(type);
    LevelUpTask* task = [[LevelUpTask alloc] initWithTaskInfo:info.get()
                                                    completed:completed];

    switch (task.category) {
      case LevelUpTaskCategory::kProductivity:
        [productivityTasks addObject:task];
        break;
      case LevelUpTaskCategory::kSafety:
        [safetyTasks addObject:task];
        break;
      case LevelUpTaskCategory::kSearch:
        [searchTasks addObject:task];
        break;
    }
  }

  return @[
    [[LevelUpCategory alloc]
        initWithTitle:l10n_util::GetNSString(
                          IDS_IOS_LEVEL_UP_CATEGORY_PRODUCTIVITY)
                tasks:productivityTasks],
    [[LevelUpCategory alloc]
        initWithTitle:l10n_util::GetNSString(IDS_IOS_LEVEL_UP_CATEGORY_SAFETY)
                tasks:safetyTasks],
    [[LevelUpCategory alloc]
        initWithTitle:l10n_util::GetNSString(IDS_IOS_LEVEL_UP_CATEGORY_SEARCH)
                tasks:searchTasks]
  ];
}

// Creates four random recommended tasks in "All tasks" section. If there are
// less than four new tasks available, backfill with completed tasks.
- (void)createRecommendedTasks {
  _recommendedTasks = [[NSMutableArray alloc] init];
  const auto recommendedTaskInfos = _levelUpService->GetRecommendedTasks();
  for (const TaskInfo* info : recommendedTaskInfos) {
    BOOL completed = _levelUpService->IsTaskCompleted(info->GetTaskType());
    [_recommendedTasks
        addObject:[[LevelUpTask alloc] initWithTaskInfo:info
                                              completed:completed]];
  }
  if ([self.consumer respondsToSelector:@selector(setRecommendedTasks:)]) {
    [self.consumer setRecommendedTasks:_recommendedTasks];
  }
}

// Replaces completed task(s) with new task(s) in the "All tasks" section.
// If there are less than four new tasks available, keep the completed tasks
// in completed status.
- (void)updateRecommendedTasks {
  const auto& tasks = _levelUpService->GetTasks();
  std::set<TaskType> recommendedTaskTypes;
  for (LevelUpTask* task in _recommendedTasks) {
    recommendedTaskTypes.insert(task.taskInfo->GetTaskType());
  }
  for (NSUInteger i = 0; i < _recommendedTasks.count; ++i) {
    if (_levelUpService->IsTaskCompleted(
            _recommendedTasks[i].taskInfo->GetTaskType())) {
      _recommendedTasks[i].completed = YES;
      for (const auto& [type, info] : tasks) {
        if (!_levelUpService->IsTaskCompleted(type) &&
            !recommendedTaskTypes.contains(type)) {
          _recommendedTasks[i] =
              [[LevelUpTask alloc] initWithTaskInfo:info.get() completed:NO];
          recommendedTaskTypes.insert(type);
          break;
        }
      }
    }
  }
  if ([self.consumer respondsToSelector:@selector(setRecommendedTasks:)]) {
    [self.consumer setRecommendedTasks:_recommendedTasks];
  }
}

// Configures the task stats sorted in reverse order of their associated task's
// completion recency (most recent first).
- (void)configureTaskStat {
  if (![self.consumer respondsToSelector:@selector(setStats:)]) {
    return;
  }

  NSMutableArray<LevelUpStat*>* stats = [[NSMutableArray alloc] init];

  for (LevelUpTaskStatType statType : _levelUpService->GetOrderedStatTypes()) {
    LevelUpStat* stat = nil;
    switch (statType) {
      case LevelUpTaskStatType::kTabsDecluttered:
        stat = [self tabsDeclutteredStat];
        break;
      case LevelUpTaskStatType::kPasswordsAutofilled:
        stat = [self passwordsAutofilledStat];
        break;
      case LevelUpTaskStatType::kPasswordsVerified:
        stat = [self passwordsVerifiedStat];
        break;
      case LevelUpTaskStatType::kPhotoSearchesPerformed:
        stat = [self photoSearchesPerformedStat];
        break;
    }
    if (stat) {
      [stats addObject:stat];
    }
  }

  [self.consumer setStats:stats];
}

- (LevelUpStat*)tabsDeclutteredStat {
  int tabsDecluttered =
      _levelUpService->GetStatValue(LevelUpTaskStatType::kTabsDecluttered);
  if (tabsDecluttered <= 0) {
    return nil;
  }

  NSString* title;
  if (tabsDecluttered <= 15) {
    title = l10n_util::GetPluralNSStringF(
        IDS_IOS_LEVEL_UP_STAT_TABS_DECLUTTERED, tabsDecluttered);
  } else {
    title = l10n_util::GetNSString(IDS_IOS_LEVEL_UP_STAT_TABS_DECLUTTERED_MAX);
  }
  NSString* subtitle =
      l10n_util::GetNSString(IDS_IOS_LEVEL_UP_STAT_SUBTITLE_TABS_DECLUTTERED);
  return
      [[LevelUpStat alloc] initWithTitle:title
                                subtitle:subtitle
                         imageLottieName:@"tabs_decluttered"
                                    type:LevelUpTaskStatType::kTabsDecluttered];
}

- (LevelUpStat*)passwordsAutofilledStat {
  int passwordsAutofilled =
      _levelUpService->GetStatValue(LevelUpTaskStatType::kPasswordsAutofilled);
  if (passwordsAutofilled <= 0) {
    return nil;
  }

  NSString* title;
  if (passwordsAutofilled <= 40) {
    title = l10n_util::GetPluralNSStringF(
        IDS_IOS_LEVEL_UP_STAT_PASSWORDS_AUTOFILLED, passwordsAutofilled);
  } else {
    title =
        l10n_util::GetNSString(IDS_IOS_LEVEL_UP_STAT_PASSWORDS_AUTOFILLED_MAX);
  }
  NSString* subtitle = l10n_util::GetNSString(
      IDS_IOS_LEVEL_UP_STAT_SUBTITLE_PASSWORDS_AUTOFILLED);
  return [[LevelUpStat alloc]
        initWithTitle:title
             subtitle:subtitle
      imageLottieName:@"typing_saved"
                 type:LevelUpTaskStatType::kPasswordsAutofilled];
}

- (LevelUpStat*)passwordsVerifiedStat {
  int passwordsVerified =
      _levelUpService->GetStatValue(LevelUpTaskStatType::kPasswordsVerified);
  if (passwordsVerified <= 0) {
    return nil;
  }

  NSString* title;
  if (passwordsVerified <= 25) {
    title = l10n_util::GetPluralNSStringF(
        IDS_IOS_LEVEL_UP_STAT_PASSWORDS_VERIFIED, passwordsVerified);
  } else {
    title =
        l10n_util::GetNSString(IDS_IOS_LEVEL_UP_STAT_PASSWORDS_VERIFIED_MAX);
  }

  NSString* subtitle =
      l10n_util::GetNSString(IDS_IOS_LEVEL_UP_STAT_SUBTITLE_PASSWORDS_VERIFIED);
  return [[LevelUpStat alloc]
        initWithTitle:title
             subtitle:subtitle
      imageLottieName:@"passwords_verified"
                 type:LevelUpTaskStatType::kPasswordsVerified];
}

- (LevelUpStat*)photoSearchesPerformedStat {
  int photoSearchesPerformed = _levelUpService->GetStatValue(
      LevelUpTaskStatType::kPhotoSearchesPerformed);
  if (photoSearchesPerformed <= 0) {
    return nil;
  }
  NSString* title;
  if (photoSearchesPerformed <= 20) {
    title = l10n_util::GetPluralNSStringF(
        IDS_IOS_LEVEL_UP_STAT_PHOTO_SEARCHES_PERFORMED, photoSearchesPerformed);
  } else {
    title = l10n_util::GetNSString(
        IDS_IOS_LEVEL_UP_STAT_PHOTO_SEARCHES_PERFORMED_MAX);
  }
  NSString* subtitle = l10n_util::GetNSString(
      IDS_IOS_LEVEL_UP_STAT_SUBTITLE_PHOTO_SEARCHES_PERFORMED);
  return [[LevelUpStat alloc]
        initWithTitle:title
             subtitle:subtitle
      imageLottieName:@"photo_searches_performed"
                 type:LevelUpTaskStatType::kPhotoSearchesPerformed];
}

- (BOOL)toggleProgressUpdates {
  CHECK(_prefService);
  BOOL oldValue = _prefService->GetBoolean(prefs::kLevelUpUIEnabled);
  BOOL newValue = !oldValue;
  _prefService->SetBoolean(prefs::kLevelUpUIEnabled, newValue);
  RecordLevelUpNotificationsStateChanged(newValue);
  if ([self.consumer
          respondsToSelector:@selector(setProgressUpdatesEnabled:)]) {
    [self.consumer setProgressUpdatesEnabled:newValue];
  }
  return newValue;
}

- (void)setNewTasksNotificationEnabled:(BOOL)enabled {
  _prefService->SetBoolean(prefs::kLevelUpNewTasksNotificationEnabled, enabled);
  RecordLevelUpNewTaskNotificationsStateChanged(enabled);
}

- (void)turnOffLevelUp {
  if (!_levelUpService) {
    return;
  }
  RecordLevelUpOptInStateChanged(false);
  // `ResetAllTasksStatus()` will be triggered by OnOptInPrefChanged in
  // LevelUpService.mm if _prefService exists.
  if (_prefService) {
    _prefService->SetBoolean(prefs::kLevelUpOptIn, false);
  } else {
    _levelUpService->ResetAllTasksStatus();
    [self.delegate levelUpMediatorWantsToBeDismissed:self];
  }
}

// Updates the profile consumer with the primary identity credentials.
- (void)updateProfileInfo {
  id<SystemIdentity> identity = _authService->GetPrimaryIdentity();
  if (_currentIdentity == identity) {
    return;
  }
  _currentIdentity = identity;

  if (!identity) {
    [self.delegate levelUpMediatorWantsToBeDismissed:self];
    return;
  }

  NSString* userFullName = identity.userFullName;
  UIImage* userAvatar =
      GetApplicationContext()->GetIdentityAvatarProvider()->GetIdentityAvatar(
          identity, IdentityAvatarSize::Large);
  [self.profileConsumer setUserFullName:userFullName userAvatar:userAvatar];
}

#pragma mark - IdentityManagerObserving

- (void)primaryAccountDidChange:
    (const signin::PrimaryAccountChangeEvent&)event {
  if (_identityManager->IsBatchOfPrimaryAccountChangesInProgress()) {
    return;
  }
  switch (event.GetEventTypeFor(signin::ConsentLevel::kSignin)) {
    case signin::PrimaryAccountChangeEvent::Type::kNone:
      break;
    case signin::PrimaryAccountChangeEvent::Type::kSet:
    case signin::PrimaryAccountChangeEvent::Type::kCleared:
      [self updateProfileInfo];
      break;
  }
}

- (void)extendedAccountInfoDidUpdate:(const AccountInfo&)info {
  if (_identityManager->IsBatchOfPrimaryAccountChangesInProgress()) {
    return;
  }
  [self updateProfileInfo];
}

@end
