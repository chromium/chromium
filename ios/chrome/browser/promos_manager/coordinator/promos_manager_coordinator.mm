// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/promos_manager/coordinator/promos_manager_coordinator.h"

#import <Foundation/Foundation.h>

#import <map>
#import <optional>

#import "base/check.h"
#import "base/containers/small_map.h"
#import "base/debug/dump_without_crashing.h"
#import "base/feature_list.h"
#import "base/metrics/histogram_functions.h"
#import "base/notreached.h"
#import "base/strings/sys_string_conversions.h"
#import "base/values.h"
#import "components/crash/core/common/crash_key.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/signin_switches.h"
#import "ios/chrome/app/tests_hook.h"
#import "ios/chrome/browser/app_store_rating/coordinator/app_store_rating_display_handler.h"
#import "ios/chrome/browser/app_store_rating/model/features.h"
#import "ios/chrome/browser/authentication/account_switching_promo/coordinator/account_switching_promo_display_handler.h"
#import "ios/chrome/browser/authentication/signin/fullscreen_promo/coordinator/fullscreen_signin_promo_display_handler.h"
#import "ios/chrome/browser/credential_provider_promo/ui_bundled/credential_provider_promo_display_handler.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/default_browser/promo/model/default_browser_off_cycle_promo_display_handler.h"
#import "ios/chrome/browser/default_browser/promo/model/default_browser_promo_display_handler.h"
#import "ios/chrome/browser/default_browser/promo/model/default_browser_remind_me_later_promo_display_handler.h"
#import "ios/chrome/browser/default_browser/promo/post_default_abandonment/public/features.h"
#import "ios/chrome/browser/default_browser/promo/post_default_abandonment/ui/post_default_abandonment_promo_provider.h"
#import "ios/chrome/browser/default_browser/promo/post_restore/coordinator/post_restore_default_browser_promo_provider.h"
#import "ios/chrome/browser/default_browser/promo/tailored/ui/all_tabs_default_browser_promo_view_provider.h"
#import "ios/chrome/browser/default_browser/promo/tailored/ui/made_for_ios_default_browser_promo_view_provider.h"
#import "ios/chrome/browser/default_browser/promo/tailored/ui/stay_safe_default_browser_promo_view_provider.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/first_run/coordinator/deferred_first_run_promo_display_handler.h"
#import "ios/chrome/browser/first_run/public/features.h"
#import "ios/chrome/browser/home_customization/coordinator/home_customization_ephemeral_theme_promo_display_handler.h"
#import "ios/chrome/browser/home_customization/model/home_background_customization_service.h"
#import "ios/chrome/browser/home_customization/model/home_background_customization_service_factory.h"
#import "ios/chrome/browser/level_up/model/level_up_promo_display_handler.h"
#import "ios/chrome/browser/ntp/coordinator/home_background_customization_promo_display_handler.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_feature.h"
#import "ios/chrome/browser/post_restore_signin/ui_bundled/post_restore_signin_provider.h"
#import "ios/chrome/browser/promos_manager/coordinator/bannered_promo_view_provider.h"
#import "ios/chrome/browser/promos_manager/coordinator/promos_manager_coordinator+Testing.h"
#import "ios/chrome/browser/promos_manager/coordinator/promos_manager_mediator.h"
#import "ios/chrome/browser/promos_manager/coordinator/standard_promo_alert_provider.h"
#import "ios/chrome/browser/promos_manager/coordinator/standard_promo_alert_util.h"
#import "ios/chrome/browser/promos_manager/coordinator/standard_promo_display_handler.h"
#import "ios/chrome/browser/promos_manager/coordinator/standard_promo_view_provider.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/promo_config.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager_factory.h"
#import "ios/chrome/browser/promos_manager/public/utils.h"
#import "ios/chrome/browser/safari_data_import/coordinator/safari_data_import_reminder_promo_display_handler.h"
#import "ios/chrome/browser/safari_data_import/model/features.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/credential_provider_promo_commands.h"
#import "ios/chrome/browser/shared/public/commands/level_up_commands.h"
#import "ios/chrome/browser/shared/public/commands/new_tab_page_commands.h"
#import "ios/chrome/browser/shared/public/commands/picture_in_picture_commands.h"
#import "ios/chrome/browser/shared/public/commands/promos_manager_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_sign_in_commands.h"
#import "ios/chrome/browser/shared/public/commands/whats_new_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/features/system_flags.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/whats_new/coordinator/promo/whats_new_promo_display_handler.h"
#import "ios/chrome/browser/whats_new/coordinator/whats_new_util.h"
#import "ios/chrome/common/ui/confirmation_alert/confirmation_alert_action_handler.h"
#import "ios/chrome/common/ui/confirmation_alert/confirmation_alert_view_controller.h"
#import "ios/chrome/common/ui/promo_style/promo_style_view_controller.h"
#import "ios/chrome/common/ui/promo_style/promo_style_view_controller_delegate.h"
#import "ios/public/provider/chrome/browser/signin/choice_api.h"

@interface PromosManagerCoordinator () <
    ConfirmationAlertActionHandler,
    PromoStyleViewControllerDelegate,
    UIAdaptivePresentationControllerDelegate> {
  // Promos that conform to the StandardPromoDisplayHandler protocol.
  base::small_map<
      std::map<promos_manager::Promo, id<StandardPromoDisplayHandler>>>
      _displayHandlerPromos;

  // Promos that conform to the StandardPromoViewProvider protocol.
  base::small_map<
      std::map<promos_manager::Promo, id<StandardPromoViewProvider>>>
      _viewProviderPromos;

  // Promos that conform to the BanneredPromoViewProvider protocol.
  base::small_map<
      std::map<promos_manager::Promo, id<BanneredPromoViewProvider>>>
      _banneredViewProviderPromos;

  // Promos that conform to the StandardPromoAlertProvider protocol.
  base::small_map<
      std::map<promos_manager::Promo, id<StandardPromoAlertProvider>>>
      _alertProviderPromos;

  // The handler for the SceneCommands.
  id<SceneCommands> _sceneHandler;

  // Whether this coordinator directly presented the currently displayed promo
  // (via a view, bannered view, or alert provider) and therefore owns reporting
  // its dismissal.
  BOOL _ownsDisplayedPromo;
}

// A mediator that observes when it's a good time to display a promo.
@property(nonatomic, strong) PromosManagerMediator* mediator;

// The current StandardPromoViewProvider, if any.
@property(nonatomic, weak) id<StandardPromoViewProvider> provider;

// The current BanneredPromoViewProvider, if any.
@property(nonatomic, weak) id<BanneredPromoViewProvider> banneredProvider;

// The current promo view controller, if any.
@property(nonatomic, strong) UIViewController* viewController;

// The current PromoStyleViewController, if any.
@property(nonatomic, strong) PromoStyleViewController* banneredViewController;

@end

@implementation PromosManagerCoordinator

#pragma mark - Initialization

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                              sceneHandler:(id<SceneCommands>)sceneHandler {
  DCHECK(ShouldPromoManagerDisplayPromos());
  if ((self = [super initWithBaseViewController:viewController
                                        browser:browser])) {
    CHECK(viewController);
    CHECK(browser);
    _sceneHandler = sceneHandler;

    [self registerPromos];

    BOOL promosExist = _displayHandlerPromos.size() > 0 ||
                       _viewProviderPromos.size() > 0 ||
                       _banneredViewProviderPromos.size() > 0 ||
                       _alertProviderPromos.size() > 0;

    if (promosExist) {
      // Don't create PromosManagerMediator unless promos exist that are
      // registered with PromosManagerCoordinator via `registerPromos`.
      PromosManager* promosManager =
          PromosManagerFactory::GetForProfile(browser->GetProfile());
      _mediator = [[PromosManagerMediator alloc]
          initWithPromosManager:promosManager
                   promoConfigs:[self promoConfigs]
                   webStateList:browser->GetWebStateList()];
    }
  }

  return self;
}

- (void)dealloc {
  CHECK(!_mediator);
  CHECK(!self.viewController);
  CHECK(!self.banneredViewController);
}

#pragma mark - Public

- (void)start {
  [self displayPromoIfAvailable];
}

- (void)stop {
  // The dismissal of the displayed promo is reported through the mediator, so
  // this must happen before the mediator is disconnected.
  [self dismissViewControllers];
  [self.mediator disconnect];
  self.mediator = nil;
  _displayHandlerPromos.clear();
  _viewProviderPromos.clear();
  _banneredViewProviderPromos.clear();
  _alertProviderPromos.clear();
}

// Display a promo if one is available.
- (void)displayPromoIfAvailable {
  // Wait to present a promo until the feature engagement tracker database
  // is fully initialized.
  __weak __typeof(self) weakSelf = self;
  void (^onInitializedBlock)(bool) = ^(bool successfullyLoaded) {
    if (!successfullyLoaded) {
      return;
    }
    [weakSelf displayPromoCallback];
  };

  feature_engagement::Tracker* tracker =
      feature_engagement::TrackerFactory::GetForProfile(self.profile);
  tracker->AddOnInitializedCallback(base::BindOnce(onInitializedBlock));
}

- (void)displayPromoCallback {
  if (tests_hook::DisablePromoManagerDisplayingPromo()) {
    return;
  }

  // Check if UI is no longer available before proceeding. It is possible that
  // while tracker is being initialized the UI can change and become not
  // available.
  if (!IsUIAvailableForPromo(self.browser->GetSceneState(),
                             self.baseViewController)) {
    return;
  }

  // If there's already a displayed promo, in any window of the profile, skip.
  if ([self.mediator isPromoDisplayed]) {
    return;
  }

  std::optional<PromoDisplayData> nextPromoForDisplay =
      [self.mediator nextPromoForDisplay];

  if (nextPromoForDisplay.has_value()) {
    [self displayPromo:nextPromoForDisplay.value()];
  }
}

- (void)displayPromo:(PromoDisplayData)promoData {
  if (tests_hook::DisablePromoManagerDisplayingPromo()) {
    return;
  }

  promos_manager::Promo promo = promoData.promo;
  auto handler_it = _displayHandlerPromos.find(promo);
  auto provider_it = _viewProviderPromos.find(promo);
  auto bannered_provider_it = _banneredViewProviderPromos.find(promo);
  auto alert_provider_it = _alertProviderPromos.find(promo);

  // Only promos presented directly by this coordinator are dismissed by it.
  // Promos in `_displayHandlerPromos` report their own dismissal.
  _ownsDisplayedPromo =
      handler_it == _displayHandlerPromos.end() &&
      (provider_it != _viewProviderPromos.end() ||
       bannered_provider_it != _banneredViewProviderPromos.end() ||
       alert_provider_it != _alertProviderPromos.end());

  // Recorded before the promo is handed to its handler or provider, as some
  // promos report their dismissal synchronously.
  [self.mediator promoWillBeDisplayed:promoData];

  if (handler_it != _displayHandlerPromos.end()) {
    id<StandardPromoDisplayHandler> handler = handler_it->second;

    [handler handleDisplay];

    [self.mediator deregisterAfterDisplay:handler.config.identifier];

    base::UmaHistogramEnumeration("IOS.PromosManager.Promo", promo);
    base::UmaHistogramEnumeration("IOS.PromosManager.Promo.Type",
                                  promos_manager::IOSPromosManagerPromoType::
                                      kStandardPromoDisplayHandler);

    if ([handler respondsToSelector:@selector(promoWasDisplayed)]) {
      [handler promoWasDisplayed];
    }
  } else if (provider_it != _viewProviderPromos.end()) {
    id<StandardPromoViewProvider> provider = provider_it->second;

    self.viewController = [provider viewControllerWithActionHandler:self];
    self.viewController.presentationController.delegate = self;

    self.provider = provider;

    [self.baseViewController presentViewController:self.viewController
                                          animated:YES
                                        completion:nil];

    [self.mediator deregisterAfterDisplay:provider.config.identifier];

    base::UmaHistogramEnumeration("IOS.PromosManager.Promo", promo);
    base::UmaHistogramEnumeration(
        "IOS.PromosManager.Promo.Type",
        promos_manager::IOSPromosManagerPromoType::kStandardPromoViewProvider);

    if ([provider respondsToSelector:@selector(promoWasDisplayed)]) {
      [provider promoWasDisplayed];
    }
  } else if (bannered_provider_it != _banneredViewProviderPromos.end()) {
    id<BanneredPromoViewProvider> banneredProvider =
        bannered_provider_it->second;

    self.banneredViewController = [banneredProvider viewController];

    self.banneredViewController.presentationController.delegate = self;
    self.banneredViewController.delegate = self;
    self.banneredProvider = banneredProvider;

    [self.baseViewController presentViewController:self.banneredViewController
                                          animated:YES
                                        completion:nil];

    [self.mediator deregisterAfterDisplay:banneredProvider.config.identifier];

    base::UmaHistogramEnumeration("IOS.PromosManager.Promo", promo);
    base::UmaHistogramEnumeration(
        "IOS.PromosManager.Promo.Type",
        promos_manager::IOSPromosManagerPromoType::kBanneredPromoViewProvider);

    if ([banneredProvider respondsToSelector:@selector(promoWasDisplayed)]) {
      [banneredProvider promoWasDisplayed];
    }
  } else if (alert_provider_it != _alertProviderPromos.end()) {
    id<StandardPromoAlertProvider> alertProvider = alert_provider_it->second;

    DCHECK([alertProvider.title length] != 0);
    DCHECK([alertProvider.message length] != 0);
    // The "Default Action" should always be implemented by feature
    DCHECK([alertProvider
        respondsToSelector:@selector(standardPromoAlertDefaultAction)]);

    __weak __typeof(self) weakSelf = self;
    __weak id<StandardPromoAlertProvider> weakAlertProvider = alertProvider;
    PromoAlertActionBlock defaultActionBlock = ^(UIAlertAction* action) {
      [weakSelf alertDefaultActionTappedForProvider:weakAlertProvider];
    };
    PromoAlertActionBlock cancelActionBlock = ^(UIAlertAction* action) {
      [weakSelf alertCancelActionTappedForProvider:weakAlertProvider];
    };
    UIAlertController* alert = CreateStandardPromoAlert(
        alertProvider, defaultActionBlock, cancelActionBlock);

    [self.baseViewController presentViewController:alert
                                          animated:YES
                                        completion:nil];

    [self.mediator deregisterAfterDisplay:alertProvider.config.identifier];

    base::UmaHistogramEnumeration("IOS.PromosManager.Promo", promo);
    base::UmaHistogramEnumeration(
        "IOS.PromosManager.Promo.Type",
        promos_manager::IOSPromosManagerPromoType::kStandardPromoAlertProvider);

    if ([alertProvider respondsToSelector:@selector(promoWasDisplayed)]) {
      [alertProvider promoWasDisplayed];
    }
  } else {
    // Deregister the promo in edge cases:
    //
    // 1. When promos are forced for display (via Experimental Settings toggle)
    // but not properly enabled (via chrome://flags).
    //
    // 2. When the promo's flag is disabled but was registered before and hasn't
    // been displayed yet.
    //
    // These are niche edge cases that almost exclusively occur during local,
    // manual testing.
    [self.mediator deregisterPromo:promo];

    // The promo is not displayed after all.
    [self.mediator promoWasDismissed];
  }
}

#pragma mark - PromoStyleViewControllerDelegate

// Invoked when the primary action button is tapped.
- (void)didTapPrimaryActionButton {
  if (!self.banneredProvider) {
    return;
  }

  if (![self.banneredProvider
          respondsToSelector:@selector(standardPromoPrimaryAction)]) {
    return;
  }

  [self.banneredProvider standardPromoPrimaryAction];
  [self dismissPromo];
}

// Invoked when the secondary action button is tapped.
- (void)didTapSecondaryActionButton {
  if (!self.banneredProvider) {
    return;
  }

  // Sometimes the secondary action button for a PromoStyleViewController is
  // used as the dismiss action button.
  if ([self.banneredProvider
          respondsToSelector:@selector(standardPromoDismissAction)]) {
    [self.banneredProvider standardPromoDismissAction];
    [self dismissViewControllers];
  } else if ([self.banneredProvider
                 respondsToSelector:@selector(standardPromoSecondaryAction)]) {
    [self.banneredProvider standardPromoSecondaryAction];
    [self dismissPromo];
  }
}

// Invoked when the tertiary action button is tapped.
- (void)didTapTertiaryActionButton {
  if (!self.banneredProvider) {
    return;
  }

  if (![self.banneredProvider
          respondsToSelector:@selector(standardPromoTertiaryAction)]) {
    return;
  }

  [self.banneredProvider standardPromoTertiaryAction];
}

// Invoked when the top left question mark button is tapped.
- (void)didTapLearnMoreButton {
  NOTREACHED();
}

#pragma mark - ConfirmationAlertActionHandler

- (void)confirmationAlertPrimaryAction {
  if (!self.provider) {
    return;
  }

  if (![self.provider
          respondsToSelector:@selector(standardPromoPrimaryAction)]) {
    return;
  }

  [self.provider standardPromoPrimaryAction];
  [self dismissPromo];
}

- (void)confirmationAlertSecondaryAction {
  if (!self.provider) {
    return;
  }

  if (![self.provider
          respondsToSelector:@selector(standardPromoSecondaryAction)]) {
    return;
  }

  [self.provider standardPromoSecondaryAction];
  [self dismissPromo];
}

- (void)confirmationAlertTertiaryAction {
  if (!self.provider) {
    return;
  }

  if (![self.provider
          respondsToSelector:@selector(standardPromoTertiaryAction)]) {
    return;
  }

  [self.provider standardPromoTertiaryAction];
}

#pragma mark - UIAdaptivePresentationControllerDelegate

- (void)presentationControllerDidDismiss:
    (UIPresentationController*)presentationController {
  if (!self.provider && !self.banneredProvider) {
    return;
  }

  if ([self.provider respondsToSelector:@selector(standardPromoDismissSwipe)]) {
    [self.provider standardPromoDismissSwipe];
    [self dismissViewControllers];
  } else if ([self.banneredProvider
                 respondsToSelector:@selector(standardPromoDismissSwipe)]) {
    [self.banneredProvider standardPromoDismissSwipe];
    [self dismissViewControllers];
  } else {
    [self dismissPromo];
  }
}

#pragma mark - Private

// Dismisses the promo.
- (void)dismissPromo {
  if (!self.provider && !self.banneredProvider) {
    return;
  }

  if ([self.provider
          respondsToSelector:@selector(standardPromoDismissAction)]) {
    [self.provider standardPromoDismissAction];
  } else if ([self.banneredProvider
                 respondsToSelector:@selector(standardPromoDismissAction)]) {
    [self.banneredProvider standardPromoDismissAction];
  }

  [self dismissViewControllers];
}

- (void)dismissViewControllers {
  if (self.viewController) {
    [self.viewController.presentingViewController
        dismissViewControllerAnimated:YES
                           completion:nil];
    self.viewController = nil;
  }

  if (self.banneredViewController) {
    [self.banneredViewController.presentingViewController
        dismissViewControllerAnimated:YES
                           completion:nil];
    self.banneredViewController = nil;
  }

  if (_ownsDisplayedPromo) {
    _ownsDisplayedPromo = NO;
    [self.mediator promoWasDismissed];
  }
}

// Runs the default action of `alertProvider`, then records the promo as
// dismissed.
- (void)alertDefaultActionTappedForProvider:
    (id<StandardPromoAlertProvider>)alertProvider {
  if ([alertProvider
          respondsToSelector:@selector(standardPromoAlertDefaultAction)]) {
    [alertProvider standardPromoAlertDefaultAction];
  }

  [self dismissViewControllers];
}

// Runs the cancel action of `alertProvider`, if any, then records the promo as
// dismissed.
- (void)alertCancelActionTappedForProvider:
    (id<StandardPromoAlertProvider>)alertProvider {
  if ([alertProvider
          respondsToSelector:@selector(standardPromoAlertCancelAction)]) {
    [alertProvider standardPromoAlertCancelAction];
  }

  [self dismissViewControllers];
}

// LINT.IfChange(PromosManagerRegisteredPromos)
- (void)registerStandardPromoDisplayHandlerPromosWithPromosManagerHandler:
    (id<PromosManagerCommands>)promosManagerHandler {
  ProfileIOS* profile = self.profile;
  CommandDispatcher* dispatcher = self.browser->GetCommandDispatcher();

  // App Store rating promo handler.
  if (IsAppStoreRatingEnabled()) {
    _displayHandlerPromos[promos_manager::Promo::AppStoreRating] =
        [[AppStoreRatingDisplayHandler alloc]
            initWithPromosManagerHandler:promosManagerHandler];
  }

  // What's New promo handler.
  id<WhatsNewCommands> whatsNewHandler =
      HandlerForProtocol(dispatcher, WhatsNewCommands);
  _displayHandlerPromos[promos_manager::Promo::WhatsNew] =
      [[WhatsNewPromoDisplayHandler alloc]
          initWithWhatsNewHandler:whatsNewHandler];

  // Credentials provider promo handler.
  id<CredentialProviderPromoCommands> credentialProviderPromoHandler =
      HandlerForProtocol(dispatcher, CredentialProviderPromoCommands);
  _displayHandlerPromos[promos_manager::Promo::CredentialProviderExtension] =
      [[CredentialProviderPromoDisplayHandler alloc]
          initWithCredentialProviderPromoHandler:
              credentialProviderPromoHandler];

  // Default browser promo handler.
  _displayHandlerPromos[promos_manager::Promo::DefaultBrowser] =
      [[DefaultBrowserPromoDisplayHandler alloc]
          initWithPromosManagerHandler:promosManagerHandler];
  _displayHandlerPromos[promos_manager::Promo::DefaultBrowserRemindMeLater] =
      [[DefaultBrowserRemindMeLaterPromoDisplayHandler alloc]
          initWithPromosManagerHandler:promosManagerHandler];
  if (IsDefaultBrowserOffCyclePromoEnabled()) {
    _displayHandlerPromos[promos_manager::Promo::DefaultBrowserOffCycle] =
        [[DefaultBrowserOffCyclePromoDisplayHandler alloc]
            initWithPromosManagerHandler:promosManagerHandler];
  }

  // Sign-in fullscreen promo handler.
  _displayHandlerPromos[promos_manager::Promo::FullscreenSignin] =
      [[FullscreenSigninPromoDisplayHandler alloc]
          initWithPromosManagerHandler:promosManagerHandler];

  // Smart account switching startup promo handler.
  if (base::FeatureList::IsEnabled(
          switches::kEnableAccountPreviewSwitchingAccount)) {
    _displayHandlerPromos[promos_manager::Promo::AccountSwitching] =
        [[AccountSwitchingPromoDisplayHandler alloc]
            initWithPromosManagerHandler:promosManagerHandler];
  }

  // Safari Import remind me later handler.
  if (ShouldShowSafariDataImportEntryPoint(profile->GetPrefs())) {
    _displayHandlerPromos[promos_manager::Promo::SafariImportRemindMeLater] =
        [[SafariDataImportReminderPromoDisplayHandler alloc]
            initWithSceneHandler:_sceneHandler
                   promosManager:PromosManagerFactory::GetForProfile(profile)];
  }

  // Home background customization promo handler.
  id<NewTabPageCommands> newTabPageHandler =
      HandlerForProtocol(dispatcher, NewTabPageCommands);
  _displayHandlerPromos[promos_manager::Promo::HomeBackgroundCustomization] =
      [[HomeBackgroundCustomizationPromoDisplayHandler alloc]
          initWithNewTabPageHandler:newTabPageHandler];

  // Level Up promo handler.
  if (IsLevelUpEnabled()) {
    id<LevelUpCommands> levelUpHandler =
        HandlerForProtocol(dispatcher, LevelUpCommands);
    _displayHandlerPromos[promos_manager::Promo::LevelUp] =
        [[LevelUpPromoDisplayHandler alloc]
            initWithLevelUpCommandsHandler:levelUpHandler];
  }

  // Deferred First Run promo handler. Check `kFirstRunDeferredScreens` before
  // `IsFREAblationEnabled()` to avoid activating the trial for users without
  // deferred screens.
  PrefService* localState = GetApplicationContext()->GetLocalState();
  CHECK(localState);
  if (!localState->GetList(prefs::kFirstRunDeferredScreens).empty() &&
      first_run::IsFREAblationEnabled()) {
    _displayHandlerPromos[promos_manager::Promo::DeferredFirstRun] =
        [[DeferredFirstRunPromoDisplayHandler alloc]
            initWithPromosManagerHandler:promosManagerHandler];
  }

  // Ephemeral theme promo handler.
  HomeBackgroundCustomizationService* backgroundCustomizationService =
      HomeBackgroundCustomizationServiceFactory::GetForProfile(profile);
  if (!backgroundCustomizationService
           ->IsCustomizationDisabledOrColorManagedByPolicy() &&
      IsNTPEphemeralThemeEnabled()) {
    _displayHandlerPromos[promos_manager::Promo::EphemeralTheme] =
        [[HomeCustomizationEphemeralThemePromoDisplayHandler alloc]
            initWithNewTabPageHandler:newTabPageHandler];
  }
}

- (void)registerStandardPromoViewProviderPromosWithPromosManagerHandler:
    (id<PromosManagerCommands>)promosManagerHandler {
  id<PictureInPictureCommands> PIPHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), PictureInPictureCommands);

  AllTabsDefaultBrowserPromoViewProvider* allTabsProvider =
      [[AllTabsDefaultBrowserPromoViewProvider alloc] init];
  allTabsProvider.PIPHandler = PIPHandler;
  allTabsProvider.promosManagerHandler = promosManagerHandler;
  _viewProviderPromos[promos_manager::Promo::AllTabsDefaultBrowser] =
      allTabsProvider;

  MadeForIOSDefaultBrowserPromoViewProvider* madeForIOSProvider =
      [[MadeForIOSDefaultBrowserPromoViewProvider alloc] init];
  madeForIOSProvider.PIPHandler = PIPHandler;
  madeForIOSProvider.promosManagerHandler = promosManagerHandler;
  _viewProviderPromos[promos_manager::Promo::MadeForIOSDefaultBrowser] =
      madeForIOSProvider;

  StaySafeDefaultBrowserPromoViewProvider* staySafeProvider =
      [[StaySafeDefaultBrowserPromoViewProvider alloc] init];
  staySafeProvider.PIPHandler = PIPHandler;
  staySafeProvider.promosManagerHandler = promosManagerHandler;
  _viewProviderPromos[promos_manager::Promo::StaySafeDefaultBrowser] =
      staySafeProvider;
}

- (void)registerBanneredPromoViewProviderPromos {
  // None yet.
}

- (void)registerStandardPromoAlertProviderPromosWithPromosManagerHandler:
    (id<PromosManagerCommands>)promosManagerHandler {
  ProfileIOS* profile = self.profile;
  // Post-restore sign-in promo handler.
  PostRestoreSignInProvider* postRestoreSignInProvider =
      [[PostRestoreSignInProvider alloc]
          initWithAuthenticationService:AuthenticationServiceFactory::
                                            GetForProfile(profile)
                        identityManager:IdentityManagerFactory::GetForProfile(
                                            profile)
                            prefService:profile->GetPrefs()];
  postRestoreSignInProvider.sceneSignInHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), SceneSignInCommands);
  _alertProviderPromos[promos_manager::Promo::PostRestoreSignInAlert] =
      postRestoreSignInProvider;

  PostRestoreDefaultBrowserPromoProvider* postRestoreProvider =
      [[PostRestoreDefaultBrowserPromoProvider alloc] init];
  postRestoreProvider.PIPHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), PictureInPictureCommands);
  postRestoreProvider.promosManagerHandler = promosManagerHandler;
  _alertProviderPromos[promos_manager::Promo::PostRestoreDefaultBrowserAlert] =
      postRestoreProvider;

  // Post-default browser abandonment promo handler.
  if (IsPostDefaultAbandonmentPromoEnabled()) {
    _alertProviderPromos[promos_manager::Promo::PostDefaultAbandonment] =
        [[PostDefaultBrowserAbandonmentPromoProvider alloc] init];
  }
}

- (void)registerPromos {
  id<PromosManagerCommands> promosManagerHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), PromosManagerCommands);
  [self registerStandardPromoDisplayHandlerPromosWithPromosManagerHandler:
            promosManagerHandler];
  [self registerStandardPromoViewProviderPromosWithPromosManagerHandler:
            promosManagerHandler];
  [self registerBanneredPromoViewProviderPromos];
  [self registerStandardPromoAlertProviderPromosWithPromosManagerHandler:
            promosManagerHandler];
}
// LINT.ThenChange(
//   /ios/chrome/browser/catalogs/ui/promos_manager_catalog_view_controller.mm:PromosManagerRegisteredPromos
// )

- (PromoConfigsSet)promoConfigs {
  PromoConfigsSet result;

  for (auto const& [promo, handler] : _displayHandlerPromos) {
    result.emplace(handler.config);
  }

  for (auto const& [promo, provider] : _viewProviderPromos) {
    result.emplace(provider.config);
  }

  for (auto const& [promo, banneredProvider] : _banneredViewProviderPromos) {
    result.emplace(banneredProvider.config);
  }

  for (auto const& [promo, alertProvider] : _alertProviderPromos) {
    result.emplace(alertProvider.config);
  }

  return result;
}

@end
