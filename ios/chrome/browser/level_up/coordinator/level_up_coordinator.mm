// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/level_up/coordinator/level_up_coordinator.h"

#import <memory>
#import <string>
#import <utility>

#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/prefs/ios/pref_observer_bridge.h"
#import "components/prefs/pref_change_registrar.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_constants.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/level_up/coordinator/level_up_mediator.h"
#import "ios/chrome/browser/level_up/model/level_up_metrics.h"
#import "ios/chrome/browser/level_up/model/level_up_service.h"
#import "ios/chrome/browser/level_up/model/level_up_service_factory.h"
#import "ios/chrome/browser/level_up/model/task_info.h"
#import "ios/chrome/browser/level_up/public/level_up_entry_point.h"
#import "ios/chrome/browser/level_up/ui/level_up_all_tasks_view_controller.h"
#import "ios/chrome/browser/level_up/ui/level_up_promo_view_controller.h"
#import "ios/chrome/browser/level_up/ui/level_up_view_controller.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager_factory.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/level_up_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_sign_in_commands.h"
#import "ios/chrome/browser/shared/public/commands/show_signin_command.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message_action.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/common/ui/button_stack/button_stack_configuration.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/confirmation_alert/confirmation_alert_action_handler.h"
#import "ios/chrome/common/ui/confirmation_alert/confirmation_alert_view_controller.h"
#import "ios/chrome/common/ui/promo_style/constants.h"
#import "ios/chrome/common/ui/promo_style/promo_style_view_controller_delegate.h"
#import "ios/chrome/common/ui/util/chrome_button.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Spacing before icon in opt out confirmation sheet.
constexpr CGFloat kOptOutSheetSpacingAboveIcon = 24;

// Spacing between content in opt out confirmation sheet.
constexpr CGFloat kOptOutSheetContentSpacing = 16;

// Corner radius for the icon container in opt out confirmation sheet.
constexpr CGFloat kOptOutSheetIconContainerCornerRadius = 12;

// Point size for the icon symbol image in opt out confirmation sheet.
constexpr CGFloat kOptOutSheetIconPointSize = 24;

// Width and height of the icon container in opt out confirmation sheet.
constexpr CGFloat kOptOutSheetIconContainerSize = 56;

// Maximum height detent ratio for the opt out confirmation sheet.
constexpr double kOptOutSheetMaxDetentRatio = 0.75;

void RunPendingAction(TaskInfo::NavigationAction pending_action,
                      base::WeakPtr<Browser> weak_browser) {
  if (weak_browser && !pending_action.is_null()) {
    pending_action.Run(weak_browser->GetCommandDispatcher(),
                       weak_browser.get());
  }
}

}  // namespace

@interface LevelUpCoordinator () <ConfirmationAlertActionHandler,
                                  LevelUpAllTasksViewControllerDelegate,
                                  LevelUpMediatorDelegate,
                                  LevelUpViewControllerDelegate,
                                  PrefObserverDelegate,
                                  PromoStyleViewControllerDelegate,
                                  UIAdaptivePresentationControllerDelegate>

@property(nonatomic, strong) LevelUpMediator* mediator;
@property(nonatomic, strong) UIViewController* viewController;
@property(nonatomic, strong) UINavigationController* navigationController;

@end

@implementation LevelUpCoordinator {
  LevelUpEntryPoint _entryPoint;
  TaskInfo::NavigationAction _pendingNavigationAction;
  ConfirmationAlertViewController* _optOutConfirmationViewController;
  raw_ptr<PrefService> _prefService;
  raw_ptr<AuthenticationService> _authService;
  // Registrar for Pref changes notifications from any window or device.
  PrefChangeRegistrar _prefChangeRegistrar;
  // Bridge to listen to PrefService changes.
  std::unique_ptr<PrefObserverBridge> _prefObserverBridge;
}

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                                entryPoint:(LevelUpEntryPoint)entryPoint {
  self = [super initWithBaseViewController:viewController browser:browser];
  if (self) {
    _entryPoint = entryPoint;
  }
  return self;
}

- (void)start {
  [super start];
  ProfileIOS* profile = self.browser->GetProfile()->GetOriginalProfile();
  // Updates the kIOSLevelUpPromoUsed event to prevent PromosManager
  // from triggering Level Up promo before it is deregistered.
  feature_engagement::Tracker* tracker =
      feature_engagement::TrackerFactory::GetForProfile(profile);
  CHECK(tracker);
  tracker->NotifyEvent(feature_engagement::events::kIOSLevelUpPromoUsed);
  PromosManagerFactory::GetForProfile(profile)->DeregisterPromo(
      promos_manager::Promo::LevelUp);
  _authService = AuthenticationServiceFactory::GetForProfile(profile);
  _prefService = profile->GetPrefs();
  _prefChangeRegistrar.Init(_prefService);
  _prefObserverBridge = std::make_unique<PrefObserverBridge>(self);
  _prefObserverBridge->ObserveChangesForPreference(prefs::kLevelUpOptIn,
                                                   &_prefChangeRegistrar);

  if (!_prefService->GetBoolean(prefs::kLevelUpOptIn)) {
    [self showLevelUpPromo];
    return;
  }
  [self showLevelUp];
}

- (void)stop {
  _prefObserverBridge.reset();
  _prefChangeRegistrar.Reset();
  if (_optOutConfirmationViewController) {
    [_optOutConfirmationViewController dismissViewControllerAnimated:NO
                                                          completion:nil];
    _optOutConfirmationViewController = nil;
  }

  TaskInfo::NavigationAction pendingAction = _pendingNavigationAction;
  base::WeakPtr<Browser> weakBrowser =
      self.browser ? self.browser->AsWeakPtr() : nullptr;
  [self stopLevelUpNavigationController:^{
    RunPendingAction(pendingAction, weakBrowser);
  }];
  self.mediator.delegate = nil;
  self.mediator.profileConsumer = nil;
  self.mediator.consumer = nil;
  self.mediator.allTasksConsumer = nil;
  [self.mediator disconnect];
  self.mediator = nil;
  [super stop];
}

#pragma mark - LevelUpViewControllerDelegate

- (void)didTapSeeAllTasks:(LevelUpViewController*)controller {
  LevelUpAllTasksViewController* allTasksVC =
      [[LevelUpAllTasksViewController alloc] init];
  allTasksVC.delegate = self;
  self.mediator.allTasksConsumer = allTasksVC;
  [self.navigationController pushViewController:allTasksVC animated:YES];
}

- (void)didTapToggleProgressUpdates:(LevelUpViewController*)controller {
  BOOL enabled = [self.mediator toggleProgressUpdates];
  id<SnackbarCommands> snackbarHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), SnackbarCommands);
  int messageId = enabled ? IDS_IOS_LEVEL_UP_PROGRESS_UPDATES_ENABLED_SNACKBAR
                          : IDS_IOS_LEVEL_UP_PROGRESS_UPDATES_DISABLED_SNACKBAR;
  SnackbarMessage* snackbarMessage =
      [[SnackbarMessage alloc] initWithTitle:l10n_util::GetNSString(messageId)];
  [snackbarHandler showSnackbarMessage:snackbarMessage];
}

- (void)didToggleNewTasksNotification:(BOOL)enabled {
  [self.mediator setNewTasksNotificationEnabled:enabled];
}

- (void)didTapTurnOffLevelUp:(LevelUpViewController*)controller {
  ButtonStackConfiguration* config = [[ButtonStackConfiguration alloc] init];
  config.primaryActionString =
      l10n_util::GetNSString(IDS_IOS_LEVEL_UP_TURN_OFF_LEVEL_UP);
  config.primaryButtonStyle = ChromeButtonStylePrimaryDestructive;
  config.secondaryActionString = l10n_util::GetNSString(IDS_CANCEL);

  ConfirmationAlertViewController* confirmationAlert =
      [[ConfirmationAlertViewController alloc] initWithConfiguration:config];
  confirmationAlert.titleString =
      l10n_util::GetNSString(IDS_IOS_LEVEL_UP_TURN_OFF_LEVEL_UP);
  confirmationAlert.subtitleString =
      l10n_util::GetNSString(IDS_IOS_LEVEL_UP_TURN_OFF_CONFIRMATION_SUBTITLE);
  confirmationAlert.actionHandler = self;
  confirmationAlert.topAlignedLayout = YES;
  confirmationAlert.customSpacingBeforeImage = kOptOutSheetSpacingAboveIcon;
  confirmationAlert.customSpacing = kOptOutSheetContentSpacing;
  confirmationAlert.addsContentViewBottomInset = NO;

  // Use a full-width wrapper view so the icon container is centered
  // horizontally without being stretched by the stack view's fill alignment.
  UIView* iconWrapper = [[UIView alloc] init];
  iconWrapper.translatesAutoresizingMaskIntoConstraints = NO;

  UIView* iconContainer = [[UIView alloc] init];
  iconContainer.translatesAutoresizingMaskIntoConstraints = NO;
  iconContainer.backgroundColor = [UIColor colorNamed:kRed100Color];
  iconContainer.layer.cornerRadius = kOptOutSheetIconContainerCornerRadius;

  UIImageView* iconImageView = [[UIImageView alloc]
      initWithImage:SymbolTemplateWithPointSize(SymbolArrowshapeUp,
                                                kOptOutSheetIconPointSize)];
  iconImageView.translatesAutoresizingMaskIntoConstraints = NO;
  iconImageView.tintColor = [UIColor colorNamed:kRed500Color];
  [iconContainer addSubview:iconImageView];
  [iconWrapper addSubview:iconContainer];

  [NSLayoutConstraint activateConstraints:@[
    [iconContainer.widthAnchor
        constraintEqualToConstant:kOptOutSheetIconContainerSize],
    [iconContainer.heightAnchor
        constraintEqualToConstant:kOptOutSheetIconContainerSize],
    [iconContainer.topAnchor constraintEqualToAnchor:iconWrapper.topAnchor],
    [iconContainer.bottomAnchor
        constraintEqualToAnchor:iconWrapper.bottomAnchor],
    [iconContainer.centerXAnchor
        constraintEqualToAnchor:iconWrapper.centerXAnchor],

    [iconImageView.centerXAnchor
        constraintEqualToAnchor:iconContainer.centerXAnchor],
    [iconImageView.centerYAnchor
        constraintEqualToAnchor:iconContainer.centerYAnchor],
  ]];

  confirmationAlert.aboveTitleView = iconWrapper;
  confirmationAlert.modalPresentationStyle = UIModalPresentationPageSheet;

  UISheetPresentationController* sheet =
      confirmationAlert.sheetPresentationController;
  sheet.prefersGrabberVisible = NO;

  __weak ConfirmationAlertViewController* weakAlert = confirmationAlert;

  auto preferredHeightForSheetContent = ^CGFloat(
      id<UISheetPresentationControllerDetentResolutionContext> context) {
    CGFloat height = [weakAlert preferredHeightForContent];
    // Make sure detent is not too large, but also make
    // sure it looks like a sheet, not a full screen card.
    return MIN(height, kOptOutSheetMaxDetentRatio * context.maximumDetentValue);
  };
  sheet.detents = @[ [UISheetPresentationControllerDetent
      customDetentWithIdentifier:nil
                        resolver:preferredHeightForSheetContent] ];

  _optOutConfirmationViewController = confirmationAlert;
  [self.navigationController presentViewController:confirmationAlert
                                          animated:YES
                                        completion:nil];
}

- (void)levelUpViewController:(LevelUpViewController*)controller
                   didTapTask:(LevelUpTask*)task {
  [self didTapTask:task];
}

#pragma mark - ConfirmationAlertActionHandler

- (void)confirmationAlertPrimaryAction {
  __weak __typeof(self) weakSelf = self;
  [_optOutConfirmationViewController
      dismissViewControllerAnimated:YES
                         completion:^{
                           [weakSelf.mediator turnOffLevelUp];
                         }];
  _optOutConfirmationViewController = nil;
}

- (void)confirmationAlertSecondaryAction {
  [_optOutConfirmationViewController dismissViewControllerAnimated:YES
                                                        completion:nil];
  _optOutConfirmationViewController = nil;
}

#pragma mark - LevelUpMediatorDelegate

- (void)levelUpMediatorWantsToBeDismissed:(LevelUpMediator*)mediator {
  [HandlerForProtocol(self.browser->GetCommandDispatcher(), LevelUpCommands)
      dismissLevelUp];
}

#pragma mark - LevelUpAllTasksViewControllerDelegate

- (void)levelUpAllTasksViewController:(LevelUpAllTasksViewController*)controller
                           didTapTask:(LevelUpTask*)task {
  [self didTapTask:task];
}

#pragma mark - UIAdaptivePresentationControllerDelegate

- (void)presentationControllerDidDismiss:
    (UIPresentationController*)presentationController {
  // Logs the dismiss the promo sheet via swipe down.
  if ([self.viewController isKindOfClass:[LevelUpPromoViewController class]]) {
    RecordLevelUpPromoAction(_entryPoint,
                             PromoStyleSheetAction::kDismissViaSwipe);
  }
  [HandlerForProtocol(self.browser->GetCommandDispatcher(), LevelUpCommands)
      dismissLevelUp];
}

#pragma mark - PromoStyleViewControllerDelegate

- (void)didTapPrimaryActionButton {
  RecordLevelUpPromoAction(_entryPoint,
                           PromoStyleSheetAction::kPrimaryButtonTapped);

  // `kLevelUpOptIn` is account-scoped pref; signed-out users opt in via
  // `handleSignInResult:` instead.
  if (_authService->HasPrimaryIdentity()) {
    _prefService->SetBoolean(prefs::kLevelUpOptIn, true);
    RecordLevelUpOptInStateChanged(true);
  } else {
    [self transitionFromPromoToLevelUp];
  }
}

- (void)didTapSecondaryActionButton {
  [self didTapDismissButton];
}

- (void)didTapDismissButton {
  RecordLevelUpPromoAction(_entryPoint,
                           PromoStyleSheetAction::kDismissButtonTapped);
  id<LevelUpCommands> handler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), LevelUpCommands);
  [handler dismissLevelUp];
}

#pragma mark - PrefObserverDelegate

- (void)onPreferenceChanged:(const std::string&)preferenceName {
  if (preferenceName != prefs::kLevelUpOptIn ||
      !_prefService->GetBoolean(prefs::kLevelUpOptIn)) {
    return;
  }
  [self transitionFromPromoToLevelUp];
}

#pragma mark - Private

// Dismisses the promo and displays the main Level Up screen.
- (void)transitionFromPromoToLevelUp {
  __weak __typeof(self) weakSelf = self;
  [self stopLevelUpNavigationController:^{
    [weakSelf showLevelUp];
  }];
}

// Handles a task tap by closing the level up screen and preparing to navigate
// to the beginning of the tapped task.
- (void)didTapTask:(LevelUpTask*)task {
  RecordLevelUpTaskStarted(task.taskInfo->GetTaskType());

  // Save the task so it can be executed once the level up view is closed.
  _pendingNavigationAction = task.taskInfo->GetNavigationAction();

  CommandDispatcher* dispatcher = self.browser->GetCommandDispatcher();
  id<LevelUpCommands> levelUpHandler =
      HandlerForProtocol(dispatcher, LevelUpCommands);
  [levelUpHandler dismissLevelUp];
}

// Displays the viewController in the navigationController.
- (void)presentViewController:(UIViewController*)viewController
    withModalPresentationStyle:(UIModalPresentationStyle)presentationStyle {
  self.viewController = viewController;
  self.navigationController = [[UINavigationController alloc]
      initWithRootViewController:self.viewController];
  self.navigationController.modalPresentationStyle = presentationStyle;
  self.navigationController.presentationController.delegate = self;

  [self.baseViewController presentViewController:self.navigationController
                                        animated:YES
                                      completion:nil];
}

// Displays the Level Up main UIpage.
- (void)showLevelUp {
  if (!_authService->HasPrimaryIdentity()) {
    [self showSignInSheet];
    return;
  }
  LevelUpViewController* viewController = [[LevelUpViewController alloc] init];
  viewController.handler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), LevelUpCommands);
  viewController.delegate = self;

  ProfileIOS* profile = self.browser->GetProfile()->GetOriginalProfile();
  signin::IdentityManager* identityManager =
      IdentityManagerFactory::GetForProfile(profile);
  LevelUpService* levelUpService =
      LevelUpServiceFactory::GetForProfile(profile);

  self.mediator =
      [[LevelUpMediator alloc] initWithAuthenticationService:_authService
                                             identityManager:identityManager
                                              levelUpService:levelUpService
                                                 prefService:_prefService];

  self.mediator.delegate = self;
  self.mediator.profileConsumer = viewController;
  self.mediator.consumer = viewController;

  [self presentViewController:viewController
      withModalPresentationStyle:UIModalPresentationPageSheet];
}

// Displays the Level Up Promo Screen.
- (void)showLevelUpPromo {
  RecordLevelUpPromoEntryPoint(_entryPoint);
  LevelUpPromoViewController* promoViewController =
      [[LevelUpPromoViewController alloc] init];
  promoViewController.delegate = self;
  [self presentViewController:promoViewController
      withModalPresentationStyle:UIModalPresentationFormSheet];
}

// Dismisses and cleans up the navigation controller.
- (void)stopLevelUpNavigationController:(void (^)())completion {
  self.navigationController.presentationController.delegate = nil;
  [(id)self.viewController setDelegate:nil];
  [self.navigationController.presentingViewController
      dismissViewControllerAnimated:YES
                         completion:completion];
  self.navigationController = nil;
  self.viewController = nil;
}

// Presents the sign-in bottom sheet and signs user in.
- (void)showSignInSheet {
  __weak __typeof(self) weakSelf = self;
  ShowSigninCommand* command = [[ShowSigninCommand alloc]
      initWithOperation:AuthenticationOperation::kSigninOnly
               identity:nil
            accessPoint:signin_metrics::AccessPoint::kLevelUp
            promoAction:signin_metrics::PromoAction::
                            PROMO_ACTION_NO_SIGNIN_PROMO
             completion:^(SigninCoordinator* coordinator,
                          SigninCoordinatorResultOrIdentity result) {
               [weakSelf handleSignInResult:std::move(result)];
             }];
  id<SceneSignInCommands> sceneSignInHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), SceneSignInCommands);
  [sceneSignInHandler showSignin:command
              baseViewController:self.baseViewController];
}

// Handles completed sign in request after non-signed in user accepts Level Up.
- (void)handleSignInResult:(SigninCoordinatorResultOrIdentity)result {
  if (result.has_value()) {
    _prefService->SetBoolean(prefs::kLevelUpOptIn, true);
    RecordLevelUpOptInStateChanged(true);
    [self showLevelUp];
  } else {
    // TODO(crbug.com/598335273): Dismiss via `LevelUpCommands` directly so
    // failed or cancelled sign-in does not record `kDismissButtonTapped`.
    [self didTapDismissButton];
  }
}

@end
