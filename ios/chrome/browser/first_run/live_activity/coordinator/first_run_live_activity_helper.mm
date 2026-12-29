// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/live_activity/coordinator/first_run_live_activity_helper.h"

#import <optional>

#import "base/check.h"
#import "base/memory/raw_ptr.h"
#import "base/notreached.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/web_resource/web_resource_pref_names.h"
#import "ios/chrome/browser/first_run/live_activity/model/first_run_live_activity_service.h"
#import "ios/chrome/browser/first_run/live_activity/public/features.h"
#import "ios/chrome/browser/first_run/live_activity/public/first_run_live_activity_constants.h"
#import "ios/chrome/browser/first_run/live_activity/public/first_run_live_activity_screen_util.h"
#import "ios/chrome/browser/screen/ui_bundled/screen_provider.h"
#import "ios/chrome/browser/screen/ui_bundled/screen_type.h"

namespace {

// Returns whether `step` can be resumed onto `ScreenProvider` given the
// current `identity_manager` and `local_state` prerequisites.
bool CanResumeLiveActivityStep(FirstRunLiveActivityStep step,
                               signin::IdentityManager* identity_manager,
                               PrefService* local_state) {
  switch (step) {
    case FirstRunLiveActivityStep::kNone:
      return false;
    case FirstRunLiveActivityStep::kSignIn:
      // The Sign-In screen presents the Terms of Service / EULA and sign-in
      // flow itself, so neither `prefs::kEulaAccepted` nor a primary account
      // is required beforehand.
      return true;
    case FirstRunLiveActivityStep::kHistorySync:
      if (!identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
        return false;
      }
      [[fallthrough]];
    case FirstRunLiveActivityStep::kDefaultBrowserPromo:
    case FirstRunLiveActivityStep::kLensInteractivePromo:
      return local_state->GetBoolean(prefs::kEulaAccepted);
  }
  NOTREACHED();
}

}  // namespace

@implementation FirstRunLiveActivityHelper {
  // Non-owning pointer to the Live Activity service. Guaranteed non-null until
  // cleared in `-disconnect`.
  raw_ptr<FirstRunLiveActivityService> _liveActivityService;
  // Weak reference to the First Run screen provider owned by
  // `FirstRunCoordinator`. Guaranteed valid until cleared in `-disconnect`.
  __weak ScreenProvider* _screenProvider;
  // Non-owning pointer to the profile's identity manager. Guaranteed non-null
  // until cleared in `-disconnect`.
  raw_ptr<signin::IdentityManager> _identityManager;
  // Non-owning pointer to the application local state prefs. Guaranteed
  // non-null until cleared in `-disconnect`.
  raw_ptr<PrefService> _localState;
  // Screen resumed from a previous-session Live Activity, if any. Kept so
  // presenting the resumed screen does not re-stage a duplicate Live Activity.
  std::optional<ScreenType> _resumedScreenType;
  // Whether `-disconnect` has been called.
  BOOL _disconnected;
}

- (instancetype)initWithLiveActivityService:
                    (FirstRunLiveActivityService*)liveActivityService
                             screenProvider:(ScreenProvider*)screenProvider
                            identityManager:
                                (signin::IdentityManager*)identityManager
                                 localState:(PrefService*)localState {
  self = [super init];
  if (self) {
    CHECK(IsFreLiveActivityEnabled());
    CHECK(liveActivityService);
    CHECK(screenProvider);
    CHECK(identityManager);
    CHECK(localState);
    _liveActivityService = liveActivityService;
    _screenProvider = screenProvider;
    _identityManager = identityManager;
    _localState = localState;
  }
  return self;
}

- (void)dealloc {
  CHECK(_disconnected);
}

#pragma mark - Public

- (void)start {
  CHECK(!_disconnected);
  CHECK(_screenProvider);
  FirstRunLiveActivityStep restoredStep =
      _liveActivityService->RestoreStepFromPreviousSession();
  // TODO(crbug.com/590506765): End active FRE Live Activity and track return
  // attribution on launch.
  if (!CanResumeLiveActivityStep(restoredStep, _identityManager, _localState)) {
    return;
  }
  if (!IsFreLiveActivityEligibleForScreens(_screenProvider.userFacingScreens)) {
    return;
  }
  std::optional<ScreenType> targetScreenType =
      ScreenTypeForLiveActivityStep(restoredStep);
  CHECK(targetScreenType.has_value());
  if ([_screenProvider setNextScreenType:*targetScreenType]) {
    _resumedScreenType = *targetScreenType;
  }
}

- (void)didPresentScreen:(ScreenType)screenType
            inForeground:(BOOL)inForeground {
  CHECK(!_disconnected);
  CHECK(_screenProvider);
  // iOS only allows creating Live Activities in the foreground, and a screen
  // resumed from a previous-session Live Activity should not re-stage itself.
  if (!inForeground || _resumedScreenType == screenType ||
      !IsFreLiveActivityEligibleForScreens(_screenProvider.userFacingScreens)) {
    return;
  }
  std::optional<FirstRunLiveActivityStep> step =
      LiveActivityStepForScreenType(screenType);
  if (!step.has_value()) {
    return;
  }
  _liveActivityService->StageActivity(*step);
}

- (void)didEnterBackground {
  CHECK(!_disconnected);
  _liveActivityService->StartActivity();
}

- (void)disconnect {
  _liveActivityService = nullptr;
  _screenProvider = nil;
  _identityManager = nullptr;
  _localState = nullptr;
  _resumedScreenType.reset();
  _disconnected = YES;
}

@end
