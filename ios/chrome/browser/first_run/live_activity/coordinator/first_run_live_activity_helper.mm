// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/live_activity/coordinator/first_run_live_activity_helper.h"

#import <optional>

#import "base/check.h"
#import "base/memory/raw_ptr.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/web_resource/web_resource_pref_names.h"
#import "ios/chrome/browser/first_run/live_activity/model/first_run_live_activity_service.h"
#import "ios/chrome/browser/first_run/live_activity/public/features.h"
#import "ios/chrome/browser/first_run/live_activity/public/first_run_live_activity_constants.h"
#import "ios/chrome/browser/first_run/live_activity/public/first_run_live_activity_screen_util.h"
#import "ios/chrome/browser/screen/ui_bundled/screen_provider.h"
#import "ios/chrome/browser/screen/ui_bundled/screen_type.h"

@implementation FirstRunLiveActivityHelper {
  // Non-owning pointer to the profile-scoped Live Activity service. Guaranteed
  // non-null until cleared in `-disconnect`.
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

- (void)start {
  CHECK(IsFreLiveActivityEnabled());
  CHECK(!_disconnected);
  CHECK(_screenProvider);
  FirstRunLiveActivityStep restoredStep =
      _liveActivityService->RestoreStepFromPreviousSession();
  switch (restoredStep) {
    case FirstRunLiveActivityStep::kNone:
      return;
    case FirstRunLiveActivityStep::kSignIn:
      // The Sign-In screen presents the Terms of Service / EULA and sign-in
      // flow itself, so neither `prefs::kEulaAccepted` nor a primary account
      // is required beforehand.
      break;
    case FirstRunLiveActivityStep::kHistorySync:
      if (!_identityManager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
        return;
      }
      [[fallthrough]];
    case FirstRunLiveActivityStep::kDefaultBrowserPromo:
    case FirstRunLiveActivityStep::kLensInteractivePromo:
      if (!_localState->GetBoolean(prefs::kEulaAccepted)) {
        return;
      }
      break;
  }
  if (!IsFreLiveActivityEligibleForScreens(_screenProvider.userFacingScreens)) {
    return;
  }
  std::optional<ScreenType> targetScreenType =
      ScreenTypeForLiveActivityStep(restoredStep);
  CHECK(targetScreenType.has_value());
  [_screenProvider setNextScreenType:*targetScreenType];
}

- (void)disconnect {
  _liveActivityService = nullptr;
  _screenProvider = nil;
  _identityManager = nullptr;
  _localState = nullptr;
  _disconnected = YES;
}

@end
