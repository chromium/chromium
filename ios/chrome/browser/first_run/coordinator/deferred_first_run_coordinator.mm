// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/coordinator/deferred_first_run_coordinator.h"

#import <UIKit/UIKit.h>

#import <optional>

#import "base/check.h"
#import "base/check_deref.h"
#import "base/check_op.h"
#import "base/files/file.h"
#import "base/metrics/histogram_functions.h"
#import "base/notreached.h"
#import "base/time/time.h"
#import "components/signin/public/base/signin_metrics.h"
#import "ios/chrome/browser/authentication/history_sync/coordinator/history_sync_coordinator.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_context_style.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/first_run/animated_lens/coordinator/animated_lens_promo_coordinator.h"
#import "ios/chrome/browser/first_run/best_features/coordinator/best_features_screen_coordinator.h"
#import "ios/chrome/browser/first_run/default_browser/coordinator/default_browser_screen_coordinator.h"
#import "ios/chrome/browser/first_run/interactive_lens/coordinator/interactive_lens_promo_coordinator.h"
#import "ios/chrome/browser/first_run/model/deferred_first_run_util.h"
#import "ios/chrome/browser/first_run/model/first_run.h"
#import "ios/chrome/browser/first_run/model/first_run_metrics.h"
#import "ios/chrome/browser/first_run/public/first_run_screen_delegate.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager_factory.h"
#import "ios/chrome/browser/screen/ui_bundled/screen_type.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/promos_manager_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"

@interface DeferredFirstRunCoordinator () <
    FirstRunScreenDelegate,
    HistorySyncCoordinatorDelegate,
    UIAdaptivePresentationControllerDelegate>
@end

@implementation DeferredFirstRunCoordinator {
  // Navigation controller hosting the deferred screen sequence.
  UINavigationController* _navigationController;
  // Currently presented child screen coordinator.
  ChromeCoordinator* _childCoordinator;
  // `YES` once `_childCoordinator` has finished `-start` without skipping.
  BOOL _childScreenStarted;
  // `YES` while the coordinator is running between `-start` and `-stop`.
  BOOL _started;
  // `YES` while a presented deferred flow has not yet completed or aborted.
  BOOL _flowPresented;
  // `YES` once the flow has requested dismissal.
  BOOL _finished;
  // `YES` once promo dismissal has been reported to the Promos Manager.
  BOOL _dismissalReported;
}

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser {
  self = [super initWithBaseViewController:viewController browser:browser];
  if (self) {
    CHECK_EQ(browser->type(), Browser::Type::kRegular);
  }
  return self;
}

- (void)dealloc {
  CHECK(!_navigationController);
  CHECK(!_childCoordinator);
}

#pragma mark - ChromeCoordinator

- (void)start {
  [super start];
  _started = YES;
  _navigationController =
      [[UINavigationController alloc] initWithNavigationBarClass:nil
                                                    toolbarClass:nil];
  _navigationController.modalPresentationStyle = UIModalPresentationFormSheet;

  // Eligibility may have changed since the promo was registered, so the
  // deferred screens that are no longer eligible are removed before presenting.
  ProfileIOS* profile = self.profile;
  RemoveIneligibleDeferredFirstRunScreens(
      CHECK_DEREF(GetApplicationContext()->GetLocalState()),
      CHECK_DEREF(profile->GetPrefs()),
      CHECK_DEREF(SyncServiceFactory::GetForProfile(profile)),
      CHECK_DEREF(AuthenticationServiceFactory::GetForProfile(profile)),
      CHECK_DEREF(feature_engagement::TrackerFactory::GetForProfile(profile)));

  // Populate the initial screen before presenting `_navigationController` to
  // avoid flashing an empty sheet. Child coordinators (e.g.,
  // `HistorySyncCoordinator` or `BestFeaturesScreenCoordinator`) can auto-skip
  // synchronously during `-start`; if every deferred screen skips,
  // `-presentNextScreen` sends `-hideDeferredFirstRunPromo`, whose handler
  // stops and releases `self` before returning. Dispatching via `weakSelf`
  // avoids dereferencing a potentially deallocated `self` and skips presenting
  // an empty modal.
  __weak __typeof(self) weakSelf = self;
  [self presentNextScreen];
  [weakSelf presentNavigationControllerIfNeeded];
}

- (void)stop {
  // A flow that is still presented at this point was stopped externally.
  [self recordFlowOutcome:first_run::kFirstRunInterrupted];
  [self stopChildCoordinator];
  if (_started) {
    _started = NO;
    [self reportPromoDismissed];
  }
  _navigationController.presentationController.delegate = nil;
  [_navigationController.presentingViewController
      dismissViewControllerAnimated:YES
                         completion:nil];
  _navigationController = nil;
  [super stop];
}

#pragma mark - FirstRunScreenDelegate

- (void)firstRunScreenCoordinatorWantsToBeStopped:
    (ChromeCoordinator*)coordinator {
  CHECK_EQ(coordinator, _childCoordinator);
  [self stopChildCoordinator];
  [self presentNextScreen];
}

#pragma mark - HistorySyncCoordinatorDelegate

- (void)historySyncCoordinator:(HistorySyncCoordinator*)historySyncCoordinator
                    withResult:(HistorySyncResult)result {
  CHECK_EQ(_childCoordinator, historySyncCoordinator);
  // Ignore results reported synchronously before `-start` finishes (e.g., when
  // `HistorySyncCoordinator` auto-skips with `kAlreadyOptedIn`), and any other
  // result where the screen closed without an answer.
  if (_childScreenStarted) {
    if (result == HistorySyncResult::kSuccess) {
      base::UmaHistogramEnumeration(
          first_run::kDeferredFirstRunStageHistogram,
          first_run::kHistorySyncScreenCompletionWithSync);
    } else if (result == HistorySyncResult::kUserCanceled) {
      base::UmaHistogramEnumeration(
          first_run::kDeferredFirstRunStageHistogram,
          first_run::kHistorySyncScreenCompletionWithoutSync);
    }
  }
  [self firstRunScreenCoordinatorWantsToBeStopped:historySyncCoordinator];
}

#pragma mark - UIAdaptivePresentationControllerDelegate

- (void)presentationControllerDidDismiss:
    (UIPresentationController*)presentationController {
  [self recordFlowOutcome:first_run::kFirstRunInterrupted];
  [self finishDeferredFirstRun];
}

#pragma mark - Private

// Presents `_navigationController` and records the start of the flow, unless
// the flow already finished synchronously during `-start`.
- (void)presentNavigationControllerIfNeeded {
  if (!_navigationController || _finished) {
    return;
  }
  _flowPresented = YES;
  base::UmaHistogramEnumeration(first_run::kDeferredFirstRunStageHistogram,
                                first_run::kStart);
  // There is no First Run time to measure from if the sentinel is missing.
  if (std::optional<base::File::Info> sentinelInfo =
          FirstRun::GetSentinelInfo()) {
    base::UmaHistogramCounts100(
        first_run::kDeferredFirstRunDaysSinceFirstRunWhenShownHistogram,
        (base::Time::Now() - sentinelInfo->creation_time).InDays());
  }
  _navigationController.presentationController.delegate = self;
  [_navigationController setNavigationBarHidden:YES animated:NO];
  [self.baseViewController presentViewController:_navigationController
                                        animated:YES
                                      completion:nil];
}

// Pops the next deferred screen from `LocalState` and presents it, or finishes
// the flow on `ScreenType::kStepsCompleted`.
- (void)presentNextScreen {
  ScreenType type = PopNextDeferredFirstRunScreen(
      CHECK_DEREF(GetApplicationContext()->GetLocalState()),
      CHECK_DEREF(
          feature_engagement::TrackerFactory::GetForProfile(self.profile)));
  if (type == ScreenType::kStepsCompleted) {
    [self recordFlowOutcome:first_run::kComplete];
    [self finishDeferredFirstRun];
    return;
  }
  [_navigationController setNavigationBarHidden:YES animated:NO];
  ChromeCoordinator* childCoordinator =
      [self createChildCoordinatorWithScreenType:type];
  _childCoordinator = childCoordinator;
  __weak __typeof(self) weakSelf = self;
  [childCoordinator start];
  // A child coordinator (e.g., `BestFeaturesScreenCoordinator`) can skip
  // synchronously during `-start`, advancing or tearing down `self` before
  // `-start` returns. Only record the screen's start stage if it remained the
  // active child coordinator.
  [weakSelf recordScreenStartForType:type ifActiveCoordinator:childCoordinator];
}

// Records the start stage for `type` if `coordinator` is still the active
// child coordinator after `-start`.
- (void)recordScreenStartForType:(ScreenType)type
             ifActiveCoordinator:(ChromeCoordinator*)coordinator {
  if (_finished || _childCoordinator != coordinator) {
    return;
  }
  _childScreenStarted = YES;
  using enum ScreenType;
  first_run::FirstRunStage stage;
  switch (type) {
    case kHistorySync:
      stage = first_run::kHistorySyncScreenStart;
      break;
    case kDefaultBrowserPromo:
      stage = first_run::kDefaultBrowserScreenStart;
      break;
    case kBestFeatures:
      stage = first_run::kBestFeaturesExperienceStart;
      break;
    case kLensInteractivePromo:
      stage = first_run::kInteractiveLensStart;
      break;
    case kLensAnimatedPromo:
      stage = first_run::kAnimatedLensPromoStart;
      break;
    case kSignIn:
    case kChoice:
    case kSyncedSetUp:
    case kGuidedTour:
    case kSafariImport:
    case kStepsCompleted:
      NOTREACHED();
  }
  base::UmaHistogramEnumeration(first_run::kDeferredFirstRunStageHistogram,
                                stage);
}

// Records `stage` as the outcome of the presented flow. Does nothing if the
// flow was never presented or if its outcome was already recorded, so that each
// `kStart` is matched by at most one `kComplete` or `kFirstRunInterrupted`.
- (void)recordFlowOutcome:(first_run::FirstRunStage)stage {
  if (!_flowPresented) {
    return;
  }
  _flowPresented = NO;
  base::UmaHistogramEnumeration(first_run::kDeferredFirstRunStageHistogram,
                                stage);
}

// Creates the child coordinator corresponding to `type`.
- (ChromeCoordinator*)createChildCoordinatorWithScreenType:(ScreenType)type {
  using enum ScreenType;
  switch (type) {
    case kHistorySync:
      return [[HistorySyncCoordinator alloc]
          initWithBaseNavigationController:_navigationController
                                   browser:self.browser
                                  delegate:self
                                  firstRun:NO
                             showUserEmail:YES
                                isOptional:YES
                              contextStyle:SigninContextStyle::kDefault
                               accessPoint:signin_metrics::AccessPoint::
                                               kStartPage];
    case kDefaultBrowserPromo:
      return [[DefaultBrowserScreenCoordinator alloc]
          initWithBaseNavigationController:_navigationController
                                   browser:self.browser
                                  firstRun:NO
                                  delegate:self];
    case kBestFeatures:
      return [[BestFeaturesScreenCoordinator alloc]
          initWithBaseNavigationController:_navigationController
                                   browser:self.browser
                                  firstRun:NO
                                  delegate:self];
    case kLensInteractivePromo: {
      InteractiveLensPromoCoordinator* coordinator =
          [[InteractiveLensPromoCoordinator alloc]
              initWithBaseNavigationController:_navigationController
                                       browser:self.browser
                                      firstRun:NO];
      coordinator.firstRunDelegate = self;
      return coordinator;
    }
    case kLensAnimatedPromo: {
      AnimatedLensPromoCoordinator* coordinator =
          [[AnimatedLensPromoCoordinator alloc]
              initWithBaseNavigationController:_navigationController
                                       browser:self.browser
                                      firstRun:NO];
      coordinator.firstRunDelegate = self;
      return coordinator;
    }
    case kSignIn:
    case kChoice:
    case kSyncedSetUp:
    case kGuidedTour:
    case kSafariImport:
    case kStepsCompleted:
      NOTREACHED();
  }
}

// Stops the active child coordinator.
- (void)stopChildCoordinator {
  _childScreenStarted = NO;
  [_childCoordinator stop];
  _childCoordinator = nil;
}

// Reports promo dismissal to the Promos Manager, then sends
// `-hideDeferredFirstRunPromo` so that the `PromosManagerCommands` handler
// stops and releases `self`.
- (void)finishDeferredFirstRun {
  if (_finished) {
    return;
  }
  _finished = YES;
  id<PromosManagerCommands> promosManagerHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), PromosManagerCommands);
  [self reportPromoDismissed];
  [promosManagerHandler hideDeferredFirstRunPromo];
}

// Reports the dismissal of the deferred First Run promo to the Promos Manager,
// ensuring it is reported at most once and only if DeferredFirstRun is still
// the currently displayed promo.
- (void)reportPromoDismissed {
  if (_dismissalReported) {
    return;
  }
  _dismissalReported = YES;
  PromosManager* promosManager =
      PromosManagerFactory::GetForProfile(self.profile);
  if (promosManager->CurrentPromo() ==
      promos_manager::Promo::DeferredFirstRun) {
    promosManager->PromoWasDismissed();
  }
}

@end
