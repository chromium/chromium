// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/promo/generic/coordinator/default_browser_generic_promo_coordinator.h"

#import "base/memory/raw_ptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/user_metrics.h"
#import "base/time/time.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/tracker.h"
#import "ios/chrome/browser/default_browser/model/features.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/default_browser/promo/generic/coordinator/default_browser_generic_promo_mediator.h"
#import "ios/chrome/browser/default_browser/promo/generic/public/default_browser_generic_promo_commands.h"
#import "ios/chrome/browser/default_browser/promo/ui/default_browser_instructions_view_controller.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager_factory.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/picture_in_picture_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/common/ui/button_stack/button_stack_action_delegate.h"

using base::RecordAction;
using base::UserMetricsAction;

@interface DefaultBrowserGenericPromoCoordinator () <
    ButtonStackActionDelegate,
    UIAdaptivePresentationControllerDelegate>
@end

@implementation DefaultBrowserGenericPromoCoordinator {
  // Main view controller for this coordinator.
  DefaultBrowserInstructionsViewController* _viewController;
  // Default browser promo command handler.
  id<DefaultBrowserGenericPromoCommands> _defaultBrowserPromoHandler;
  // Feature engagement tracker reference.
  raw_ptr<feature_engagement::Tracker> _tracker;
}

#pragma mark - ChromeCoordinator

- (void)start {
  [super start];
  [self recordVideoDefaultBrowserPromoShown];

  ProfileIOS* profile = self.profile;
  _tracker = feature_engagement::TrackerFactory::GetForProfile(profile);
  self.mediator = [[DefaultBrowserGenericPromoMediator alloc]
      initWithPromosManager:PromosManagerFactory::GetForProfile(profile)
          fromRemindMeLater:self.promoWasFromRemindMeLater];

  [self showPromo];
}

- (void)stop {
  [self.mediator disconnect];

  [self.baseViewController dismissViewControllerAnimated:YES completion:nil];
  _viewController = nil;
  self.mediator = nil;
  _tracker = nullptr;

  [super stop];
}

#pragma mark - ButtonStackActionDelegate

- (void)didTapPrimaryActionButton {
  RecordDefaultBrowserPromoLastAction(
      IOSDefaultBrowserPromoAction::kActionButton,
      IOSDefaultBrowserPromoSurface::kFullscreenGeneric);
  base::UmaHistogramEnumeration(
      "IOS.DefaultBrowserVideoPromo.Fullscreen",
      IOSDefaultBrowserVideoPromoAction::kPrimaryActionTapped);
  RecordAction(UserMetricsAction(
      "IOS.DefaultBrowserVideoPromo.Fullscreen.OpenSettingsTapped"));

  if (IsDefaultAppsDestinationAvailable()) {
    [_handler hidePromo];
    id<PictureInPictureCommands> PIPHandler = HandlerForProtocol(
        self.browser->GetCommandDispatcher(), PictureInPictureCommands);
    OpenIOSDefaultBrowserSettingsPage(/*force_default_apps_if_available=*/true,
                                      /*ui_application_to_use=*/nil,
                                      PIPHandler);
    return;
  }

  [_mediator didTapPrimaryActionButton:
                 /*useDefaultAppsDestination=*/_promoWasFromOffCycleTrigger];
  [_handler hidePromo];
}

- (void)didTapSecondaryActionButton {
  RecordDefaultBrowserPromoLastAction(IOSDefaultBrowserPromoAction::kCancel);
  base::UmaHistogramEnumeration(
      "IOS.DefaultBrowserVideoPromo.Fullscreen",
      IOSDefaultBrowserVideoPromoAction::kSecondaryActionTapped);
  RecordAction(
      UserMetricsAction("IOS.DefaultBrowserVideoPromo.Fullscreen.Dismiss"));
  [_handler hidePromo];
}

- (void)didTapTertiaryActionButton {
  RecordDefaultBrowserPromoLastAction(
      IOSDefaultBrowserPromoAction::kRemindMeLater);
  base::UmaHistogramEnumeration(
      "IOS.DefaultBrowserVideoPromo.Fullscreen",
      IOSDefaultBrowserVideoPromoAction::kTertiaryActionTapped);
  RecordAction(UserMetricsAction(
      "IOS.DefaultBrowserVideoPromo.Fullscreen.RemindMeLater"));
  if (_tracker) {
    _tracker->NotifyEvent(
        feature_engagement::events::kDefaultBrowserPromoRemindMeLater);
  }
  PromosManager* promosManager =
      PromosManagerFactory::GetForProfile(self.profile);
  promosManager->RegisterPromoForSingleDisplay(
      promos_manager::Promo::DefaultBrowserRemindMeLater);

  [_handler hidePromo];
}

- (void)didDismissButtonStackViewController {
  // Swipe-down dismissal is handled in `-presentationControllerDidDismiss:` so
  // swipe-down metrics are recorded before the coordinator is stopped.
}

#pragma mark - UIAdaptivePresentationControllerDelegate

- (void)presentationControllerDidDismiss:
    (UIPresentationController*)presentationController {
    RecordDefaultBrowserPromoLastAction(IOSDefaultBrowserPromoAction::kDismiss);
    base::UmaHistogramEnumeration(
        "IOS.DefaultBrowserVideoPromo.Fullscreen",
        IOSDefaultBrowserVideoPromoAction::kSwipeDown);
    RecordAction(
        UserMetricsAction("IOS.DefaultBrowserVideoPromo.Fullscreen.Dismiss"));
    [_handler hidePromo];
}

#pragma mark - Public

- (id<DefaultBrowserGenericPromoCommands>)defaultBrowserPromoHandler {
  id<DefaultBrowserGenericPromoCommands> handler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), DefaultBrowserGenericPromoCommands);

  return handler;
}

#pragma mark - Private

- (void)showPromo {
  BOOL hasRemindMeLater =
      base::FeatureList::IsEnabled(
          feature_engagement::kIPHiOSPromoDefaultBrowserReminderFeature) &&
      !_promoWasFromRemindMeLater;
  _viewController = [[DefaultBrowserInstructionsViewController alloc]
          initWithDismissButton:YES
               hasRemindMeLater:hasRemindMeLater
      useDefaultAppsDestination:IsDefaultAppsDestinationAvailable() ||
                                _promoWasFromOffCycleTrigger
                       hasSteps:NO
                      titleText:nil];
  _viewController.actionDelegate = self;

  CHECK(_viewController);
  RecordAction(
      UserMetricsAction("IOS.DefaultBrowserVideoPromo.Fullscreen.Impression"));
  _viewController.presentationController.delegate = self;
  [self.baseViewController presentViewController:_viewController
                                        animated:YES
                                      completion:nil];
}

// Records that a default browser promo has been shown.
- (void)recordVideoDefaultBrowserPromoShown {
  RecordAction(UserMetricsAction("IOS.DefaultBrowserVideoPromo.Appear"));
  base::UmaHistogramEnumeration("IOS.DefaultBrowserPromo.Shown",
                                IOSDefaultBrowserPromoType::kGeneral);
}

@end
