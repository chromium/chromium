// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/password/passwords_coordinator.h"

#import "base/debug/dump_without_crashing.h"
#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"
#import "components/application_locale_storage/application_locale_storage.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/keyed_service/core/service_access_type.h"
#import "components/password_manager/core/browser/ui/credential_ui_entry.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/sync/service/sync_service_utils.h"
#import "components/trusted_vault/trusted_vault_server_constants.h"
#import "ios/chrome/browser/authentication/trusted_vault_reauthentication/coordinator/trusted_vault_reauthentication_coordinator.h"
#import "ios/chrome/browser/authentication/trusted_vault_reauthentication/coordinator/trusted_vault_reauthentication_coordinator_delegate.h"
#import "ios/chrome/browser/authentication/ui_bundled/do_nothing_continuation.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_context_style.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_coordinator.h"
#import "ios/chrome/browser/bubble/ui_bundled/bubble_constants.h"
#import "ios/chrome/browser/bubble/ui_bundled/bubble_view_controller_presenter.h"
#import "ios/chrome/browser/credential_exchange/coordinator/credential_import_coordinator.h"
#import "ios/chrome/browser/favicon/model/favicon_loader.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_favicon_loader_factory.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_password_check_manager.h"
#import "ios/chrome/browser/passwords/model/ios_chrome_password_check_manager_factory.h"
#import "ios/chrome/browser/passwords/model/metrics/ios_password_manager_metrics.h"
#import "ios/chrome/browser/passwords/model/metrics/ios_password_manager_visits_recorder.h"
#import "ios/chrome/browser/passwords/model/password_checkup_metrics.h"
#import "ios/chrome/browser/passwords/model/password_checkup_utils.h"
#import "ios/chrome/browser/settings/password/reauthentication/coordinator/local_reauthentication_coordinator.h"
#import "ios/chrome/browser/settings/password/widget_promo_instructions/coordinator/widget_promo_instructions_coordinator.h"
#import "ios/chrome/browser/settings/ui_bundled/cells/settings_check_item.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_checkup/password_checkup_coordinator.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_details/add_password_coordinator.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_details/add_password_coordinator_delegate.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_details/password_details_coordinator.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_details/password_details_coordinator_delegate.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_manager_view_controller.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_manager_view_controller_presentation_delegate.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_settings/password_settings_coordinator.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_settings/password_settings_coordinator_delegate.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_utils.h"
#import "ios/chrome/browser/settings/ui_bundled/password/passwords_consumer.h"
#import "ios/chrome/browser/settings/ui_bundled/password/passwords_mediator.h"
#import "ios/chrome/browser/settings/ui_bundled/password/passwords_settings_commands.h"
#import "ios/chrome/browser/shared/coordinator/alert/action_sheet_coordinator.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Total number of pages in the Level Up Password Checkup walkthrough sequence.
constexpr NSInteger kLevelUpPasswordCheckupWalkthroughTotalPages = 3;

}  // namespace

@interface PasswordsCoordinator () <
    AddPasswordCoordinatorDelegate,
    CredentialImportCoordinatorDelegate,
    PasswordManagerViewControllerPresentationDelegate,
    LocalReauthenticationCoordinatorDelegate,
    PasswordDetailsCoordinatorDelegate,
    PasswordCheckupCoordinatorDelegate,
    PasswordSettingsCoordinatorDelegate,
    PasswordsSettingsCommands,
    TrustedVaultReauthenticationCoordinatorDelegate,
    WidgetPromoInstructionsCoordinatorDelegate>

// Main view controller for this coordinator.
@property(nonatomic, strong)
    PasswordManagerViewController* passwordsViewController;

// Main mediator for this coordinator.
@property(nonatomic, strong) PasswordsMediator* mediator;

// Coordinator for Password Checkup.
@property(nonatomic, strong)
    PasswordCheckupCoordinator* passwordCheckupCoordinator;

// Coordinator for editing existing password details.
@property(nonatomic, strong)
    PasswordDetailsCoordinator* passwordDetailsCoordinator;

// The action sheet coordinator, if one is currently being shown.
@property(nonatomic, strong) ActionSheetCoordinator* actionSheetCoordinator;

// Coordinator for add password details.
@property(nonatomic, strong) AddPasswordCoordinator* addPasswordCoordinator;

@property(nonatomic, strong)
    PasswordSettingsCoordinator* passwordSettingsCoordinator;

// Coordinator for blocking password manager until successful Local
// Authentication.
@property(nonatomic, strong)
    LocalReauthenticationCoordinator* reauthCoordinator;

// Coordinator that presents the instructions on how to install the Password
// Manager widget.
@property(nonatomic, strong)
    WidgetPromoInstructionsCoordinator* widgetPromoInstructionsCoordinator;

// Presenter for the Level Up walkthrough IPH.
@property(nonatomic, strong)
    BubbleViewControllerPresenter* levelUpWalkthroughIPHPresenter;

@end

@implementation PasswordsCoordinator {
  // For recording visits after successful authentication.
  IOSPasswordManagerVisitsRecorder* _visitsRecorder;

  // Whether local authentication failed for a child coordinator and thus the
  // whole Password Manager UI is being dismissed.
  BOOL _authDidFailForChildCoordinator;

  // Whether the automatic password check on startup has already been started.
  BOOL _hasStartedPasswordCheck;

  // Displays the Trusted Vault reauthentication dialog.
  TrustedVaultReauthenticationCoordinator*
      _trustedVaultReauthenticationCoordinator;

  // The coordinator for the Credential Exchange feature handling the import.
  CredentialImportCoordinator* _credentialImportCoordinator
      API_AVAILABLE(ios(26.0));

  // If needed, used for sign-in during the Credential Exchange import flow.
  SigninCoordinator* _signinCoordinator;
}

@synthesize baseNavigationController = _baseNavigationController;

- (instancetype)initWithBaseNavigationController:
                    (UINavigationController*)navigationController
                                         browser:(Browser*)browser {
  self = [super initWithBaseViewController:navigationController
                                   browser:browser];
  if (self) {
    _baseNavigationController = navigationController;
  }
  return self;
}

- (void)checkSavedPasswords {
  [self.mediator startPasswordCheck];

  password_manager::LogStartPasswordCheckAutomatically();
}

- (UIViewController*)viewController {
  return self.passwordsViewController;
}

#pragma mark - ChromeCoordinator

- (void)start {
  ProfileIOS* profile = self.profile;
  FaviconLoader* faviconLoader =
      IOSChromeFaviconLoaderFactory::GetForProfile(profile);

  self.mediator = [[PasswordsMediator alloc]
      initWithPasswordCheckManager:IOSChromePasswordCheckManagerFactory::
                                       GetForProfile(profile)
                     faviconLoader:faviconLoader
                       syncService:SyncServiceFactory::GetForProfile(profile)
                       prefService:profile->GetPrefs()
                 applicationLocale:GetApplicationContext()
                                       ->GetApplicationLocaleStorage()
                                       ->GetTag()
                                       .tag_string()];
  self.mediator.tracker =
      feature_engagement::TrackerFactory::GetForProfile(profile);

  PasswordManagerViewController* passwordsViewController =
      [[PasswordManagerViewController alloc]
          initWithShouldOpenInSearchMode:
              self.openViewControllerForPasswordSearch];
  self.passwordsViewController = passwordsViewController;

  CommandDispatcher* dispatcher = self.browser->GetCommandDispatcher();
  passwordsViewController.sceneHandler =
      HandlerForProtocol(dispatcher, SceneCommands);
  passwordsViewController.settingsHandler =
      HandlerForProtocol(dispatcher, SettingsCommands);
  passwordsViewController.snackbarHandler =
      HandlerForProtocol(dispatcher, SnackbarCommands);

  passwordsViewController.handler = self;
  passwordsViewController.delegate = self.mediator;
  passwordsViewController.presentationDelegate = self;
  passwordsViewController.imageDataSource = self.mediator;

  self.mediator.consumer = self.passwordsViewController;

  // Disable animation when content will be blocked for reauth to prevent
  // flickering in navigation bar.
  [self.baseNavigationController pushViewController:self.passwordsViewController
                                           animated:NO];

  _visitsRecorder = [[IOSPasswordManagerVisitsRecorder alloc]
      initWithPasswordManagerSurface:password_manager::PasswordManagerSurface::
                                         kPasswordList];

  // Must be called last: if pushing the reauthentication view controller fails,
  // `LocalReauthenticationCoordinator` synchronously notifies its delegate,
  // which may stop and release `self`.
  [self startReauthCoordinatorWithAuthOnStart:YES];
}

- (void)stop {
  self.passwordsViewController.delegate = nil;
  self.passwordsViewController = nil;

  [self.passwordCheckupCoordinator stop];
  self.passwordCheckupCoordinator.delegate = nil;
  self.passwordCheckupCoordinator = nil;

  [self.passwordDetailsCoordinator stop];
  self.passwordDetailsCoordinator.delegate = nil;
  self.passwordDetailsCoordinator = nil;

  // When the coordinator is stopped due to failed authentication, the whole
  // Password Manager UI is dismissed via command. Not dismissing the top
  // presented coordinator UI before everything else prevents the Password
  // Manager UI from being visible without local authentication.
  [self.passwordSettingsCoordinator
      stopWithUIDismissal:!_authDidFailForChildCoordinator];
  self.passwordSettingsCoordinator.delegate = nil;
  self.passwordSettingsCoordinator = nil;

  [self.addPasswordCoordinator
      stopWithUIDismissal:!_authDidFailForChildCoordinator];
  self.addPasswordCoordinator.delegate = nil;
  self.addPasswordCoordinator = nil;

  if (@available(iOS 26, *)) {
    [self dismissCredentialImportCoordinator];
  }
  [self dismissSigninCoordinator];

  [self.reauthCoordinator stop];
  self.reauthCoordinator.delegate = nil;
  self.reauthCoordinator = nil;
  [self dismissActionSheetCoordinator];
  [self dismissTrustedVaultReauthenticationCoordinator];

  [self.levelUpWalkthroughIPHPresenter dismissAnimated:NO];
  self.levelUpWalkthroughIPHPresenter = nil;

  [self.mediator disconnect];
  self.mediator = nil;
}

#pragma mark - PasswordsSettingsCommands

- (void)showPasswordCheckup {
  if (self.passwordCheckupCoordinator &&
      self.baseNavigationController.topViewController !=
          self.passwordsViewController) {
    base::debug::DumpWithoutCrashing();
  }

  [self stopReauthCoordinatorBeforeStartingChildCoordinator];

  self.passwordCheckupCoordinator = [[PasswordCheckupCoordinator alloc]
      initWithBaseNavigationController:self.baseNavigationController
                               browser:self.browser
                              referrer:password_manager::PasswordCheckReferrer::
                                           kPasswordSettings];
  self.passwordCheckupCoordinator.delegate = self;
  [self.passwordCheckupCoordinator start];
}

- (void)showDetailedViewForCredential:
    (const password_manager::CredentialUIEntry&)credential {
  if (self.passwordDetailsCoordinator &&
      self.baseNavigationController.topViewController !=
          self.passwordsViewController) {
    base::debug::DumpWithoutCrashing();
  }

  [self stopReauthCoordinatorBeforeStartingChildCoordinator];

  self.passwordDetailsCoordinator = [[PasswordDetailsCoordinator alloc]
      initWithBaseNavigationController:self.baseNavigationController
                               browser:self.browser
                            credential:credential
                               context:DetailsContext::kPasswordSettings];
  self.passwordDetailsCoordinator.delegate = self;
  [self.passwordDetailsCoordinator start];
}

- (void)showDetailedViewForAffiliatedGroup:
    (const password_manager::AffiliatedGroup&)affiliatedGroup {
  if (self.passwordDetailsCoordinator &&
      self.baseNavigationController.topViewController !=
          self.passwordsViewController) {
    base::debug::DumpWithoutCrashing();
  }

  [self stopReauthCoordinatorBeforeStartingChildCoordinator];
  self.passwordDetailsCoordinator = [[PasswordDetailsCoordinator alloc]
      initWithBaseNavigationController:self.baseNavigationController
                               browser:self.browser
                       affiliatedGroup:affiliatedGroup
                               context:DetailsContext::kPasswordSettings];
  self.passwordDetailsCoordinator.delegate = self;
  [self.passwordDetailsCoordinator start];
}

- (void)showAddPasswordSheet {
  if (self.addPasswordCoordinator &&
      self.baseNavigationController.topViewController !=
          self.passwordsViewController) {
    base::debug::DumpWithoutCrashing();
  }

  [self stopReauthCoordinatorBeforeStartingChildCoordinator];
  self.addPasswordCoordinator = [[AddPasswordCoordinator alloc]
      initWithBaseViewController:self.viewController
                         browser:self.browser];
  self.addPasswordCoordinator.delegate = self;
  [self.addPasswordCoordinator start];
}

- (void)showPasswordDeleteDialogWithOrigins:(NSArray<NSString*>*)origins
                                 completion:(void (^)(void))completion {
  std::pair<NSString*, NSString*> titleAndMessage =
      password_manager::GetPasswordAlertTitleAndMessageForOrigins(origins);
  NSString* title = titleAndMessage.first;
  NSString* message = titleAndMessage.second;

  self.actionSheetCoordinator = [[ActionSheetCoordinator alloc]
      initWithBaseViewController:self.viewController
                         browser:self.browser
                           title:title
                         message:message
                   barButtonItem:self.passwordsViewController.deleteButton];

  NSString* deleteButtonString =
      l10n_util::GetNSString(IDS_IOS_DELETE_ACTION_TITLE);
  __weak PasswordsCoordinator* weakSelf = self;

  [self.actionSheetCoordinator
      addItemWithTitle:deleteButtonString
                action:^{
                  completion();
                  [weakSelf dismissActionSheetCoordinator];
                }
                 style:UIAlertActionStyleDestructive];

  [self.actionSheetCoordinator
      addItemWithTitle:l10n_util::GetNSString(IDS_IOS_CANCEL_PASSWORD_DELETION)
                action:^{
                  [weakSelf dismissActionSheetCoordinator];
                }
                 style:UIAlertActionStyleCancel];

  [self.actionSheetCoordinator start];
}

#pragma mark - PasswordManagerViewControllerPresentationDelegate

- (void)PasswordManagerViewControllerDismissed {
  [self.delegate passwordsCoordinatorDidRemove:self];
}

- (void)showPasswordSettingsSubmenu {
  if (self.passwordSettingsCoordinator &&
      self.baseNavigationController.topViewController !=
          self.passwordsViewController) {
    base::debug::DumpWithoutCrashing();
  }

  [self stopReauthCoordinatorBeforeStartingChildCoordinator];

  self.passwordSettingsCoordinator = [[PasswordSettingsCoordinator alloc]
      initWithBaseViewController:self.viewController
                         browser:self.browser];
  self.passwordSettingsCoordinator.delegate = self;
  // No auth required as Passwords Coordinator already is auth protected.
  self.passwordSettingsCoordinator.skipAuthenticationOnStart = YES;

  base::RecordAction(base::UserMetricsAction("PasswordManager_OpenSettings"));
  [self.passwordSettingsCoordinator start];
}

- (void)showPasswordManagerWidgetPromoInstructions {
  if (self.widgetPromoInstructionsCoordinator &&
      self.baseNavigationController.topViewController !=
          self.passwordsViewController) {
    base::debug::DumpWithoutCrashing();
  }

  [self stopReauthCoordinatorBeforeStartingChildCoordinator];

  self.widgetPromoInstructionsCoordinator =
      [[WidgetPromoInstructionsCoordinator alloc]
          initWithBaseViewController:self.viewController
                             browser:self.browser];
  self.widgetPromoInstructionsCoordinator.delegate = self;
  [self.widgetPromoInstructionsCoordinator start];
}

- (void)performReauthenticationForRetrievingTrustedVaultKey {
  trusted_vault::SecurityDomainId securityDomainID =
      trusted_vault::SecurityDomainId::kChromeSync;
  trusted_vault::TrustedVaultUserActionTriggerForUMA trigger = trusted_vault::
      TrustedVaultUserActionTriggerForUMA::kPasswordManagerSettings;
  if (_trustedVaultReauthenticationCoordinator) {
    // This method can be called while the previous trusted vault reauth is
    // being dismissed. This is probably a mistap. If not, the user can tap
    // again once the view is entirely dismissed, as this will cause the
    // execution of `dismissTrustedVaultReauthenticationCoordinator`.
    return;
  }
  _trustedVaultReauthenticationCoordinator =
      [[TrustedVaultReauthenticationCoordinator alloc]
          initWithBaseViewController:self.passwordsViewController
                             browser:self.browser
                              intent:SigninTrustedVaultDialogIntentFetchKeys
                    securityDomainID:securityDomainID
                             trigger:trigger];
  _trustedVaultReauthenticationCoordinator.delegate = self;
  [_trustedVaultReauthenticationCoordinator start];
}

- (void)showLevelUpWalkthroughIPH {
  if (!self.shouldShowLevelUpWalkthroughIPH) {
    return;
  }

  UIView* targetView = self.passwordsViewController.view;
  if (!targetView || !targetView.window) {
    return;
  }

  CGPoint anchorPoint = CGPointZero;
  BubbleArrowDirection arrowDirection = BubbleArrowDirectionDown;

  NSIndexPath* passwordProblemsItemIndexPath =
      [self.passwordsViewController indexPathForLevelUpWalkthrough];
  if (passwordProblemsItemIndexPath) {
    UITableViewCell* cell = [self.passwordsViewController.tableView
        cellForRowAtIndexPath:passwordProblemsItemIndexPath];
    if (cell && cell.window) {
      CGPoint anchorPointInCell =
          CGPointMake(CGRectGetMidX(cell.bounds), CGRectGetMaxY(cell.bounds));
      anchorPoint = [cell convertPoint:anchorPointInCell toView:cell.window];
      arrowDirection = BubbleArrowDirectionUp;
    }
  }

  NSString* text = l10n_util::GetNSString(
      IDS_IOS_LEVEL_UP_WALKTHROUGH_OPEN_PASSWORD_CHECKUP);
  __weak __typeof(self) weakSelf = self;
  CallbackWithIPHDismissalReasonType dismissalCallback =
      ^(IPHDismissalReasonType reason) {
        [weakSelf levelUpWalkthroughIPHDidDismissWithReasonType:reason];
      };

  BubbleViewControllerPresenter* presenter =
      [[BubbleViewControllerPresenter alloc]
                   initWithText:text
                          title:nil
                 arrowDirection:arrowDirection
                      alignment:BubbleAlignmentBottomOrTrailing
                     bubbleType:BubbleViewTypeRichWithNext
                pageControlPage:BubblePageControlPageThird
          totalPageControlPages:kLevelUpPasswordCheckupWalkthroughTotalPages
          customNextButtonTitle:nil
              dismissalCallback:dismissalCallback];
  presenter.dismissalTimerDisabled = YES;

  if ([presenter canPresentInView:targetView anchorPoint:anchorPoint]) {
    self.shouldShowLevelUpWalkthroughIPH = NO;
    self.levelUpWalkthroughIPHPresenter = presenter;
    [presenter presentInViewController:self.passwordsViewController
                           anchorPoint:anchorPoint];
  }
}

#pragma mark - PasswordCheckupCoordinatorDelegate

- (void)passwordCheckupCoordinatorDidRemove:
    (PasswordCheckupCoordinator*)coordinator {
  DCHECK_EQ(self.passwordCheckupCoordinator, coordinator);
  [self.passwordCheckupCoordinator stop];
  self.passwordCheckupCoordinator.delegate = nil;
  self.passwordCheckupCoordinator = nil;
  [self restartReauthCoordinator];
}

#pragma mark - PasswordManagerReauthenticationDelegate

- (void)dismissPasswordManagerAfterFailedReauthentication {
  _authDidFailForChildCoordinator = YES;
  [_delegate dismissPasswordManagerAfterFailedReauthentication];
}

#pragma mark PasswordDetailsCoordinatorDelegate

- (void)passwordDetailsCoordinatorDidRemove:
    (PasswordDetailsCoordinator*)coordinator {
  DCHECK_EQ(self.passwordDetailsCoordinator, coordinator);
  [self.passwordDetailsCoordinator stop];
  self.passwordDetailsCoordinator.delegate = nil;
  self.passwordDetailsCoordinator = nil;
  [self restartReauthCoordinator];
}

#pragma mark AddPasswordDetailsCoordinatorDelegate

- (void)passwordDetailsTableViewControllerDidFinish:
    (AddPasswordCoordinator*)coordinator {
  DCHECK_EQ(self.addPasswordCoordinator, coordinator);
  [self.addPasswordCoordinator stop];
  self.addPasswordCoordinator.delegate = nil;
  self.addPasswordCoordinator = nil;
  [self restartReauthCoordinator];
}

- (void)setMostRecentlyUpdatedPasswordDetails:
    (const password_manager::CredentialUIEntry&)credential {
  [self.passwordsViewController
      setMostRecentlyUpdatedPasswordDetails:credential];
}

- (void)dismissAddViewControllerAndShowPasswordDetails:
            (const password_manager::CredentialUIEntry&)credential
                                           coordinator:(AddPasswordCoordinator*)
                                                           coordinator {
  DCHECK(self.addPasswordCoordinator &&
         self.addPasswordCoordinator == coordinator);
  [self passwordDetailsTableViewControllerDidFinish:coordinator];
  [self showDetailedViewForCredential:credential];
  [self.passwordDetailsCoordinator
          showPasswordDetailsInEditModeWithoutAuthentication];
}

#pragma mark - PasswordSettingsCoordinatorDelegate

- (void)passwordSettingsCoordinatorDidRemove:
    (PasswordSettingsCoordinator*)coordinator {
  DCHECK_EQ(self.passwordSettingsCoordinator, coordinator);
  [self.passwordSettingsCoordinator stop];
  self.passwordSettingsCoordinator.delegate = nil;
  self.passwordSettingsCoordinator = nil;

  [self restartReauthCoordinator];
}

#pragma mark - LocalReauthenticationCoordinatorDelegate

- (void)successfulReauthenticationWithCoordinator:
    (LocalReauthenticationCoordinator*)coordinator {
  DCHECK_EQ(_reauthCoordinator, coordinator);

  [_visitsRecorder maybeRecordVisitMetric];

  if (@available(iOS 26, *)) {
    if (self.credentialImportUUID) {
      [self startCredentialImport];
      return;
    }
  }

  if (!_hasStartedPasswordCheck) {
    _hasStartedPasswordCheck = YES;
    [self checkSavedPasswords];
  }

  [self.mediator askFETToShowPasswordManagerWidgetPromo];

  // Make sure that the Password Manager's toolbar is in the correct state once
  // the reauthentication view controller is dismissed. This is a fix for
  // crbug.com/1503081 that works well in pratice, but isn't perfect due to
  // possible race conditions.
  if (_baseNavigationController.topViewController ==
      self.passwordsViewController) {
    [self.passwordsViewController updateUIForEditState];
  }
}

- (void)dismissUIAfterFailedReauthenticationWithCoordinator:
    (LocalReauthenticationCoordinator*)coordinator {
  CHECK_EQ(_reauthCoordinator, coordinator);

  [_delegate dismissPasswordManagerAfterFailedReauthentication];
}

- (void)willPushReauthenticationViewController {
  [self dismissActionSheetCoordinator];
  [self dismissTrustedVaultReauthenticationCoordinator];
  [self dismissSigninCoordinator];
}

#pragma mark - WidgetPromoInstructionsCoordinatorDelegate

- (void)removeWidgetPromoInstructionsCoordinator:
    (WidgetPromoInstructionsCoordinator*)coordinator {
  DCHECK_EQ(self.widgetPromoInstructionsCoordinator, coordinator);
  [self.widgetPromoInstructionsCoordinator stop];
  self.widgetPromoInstructionsCoordinator.delegate = nil;
  self.widgetPromoInstructionsCoordinator = nil;
  [self restartReauthCoordinator];
}

#pragma mark - TrustedVaultReauthenticationCoordinatorDelegate

- (void)trustedVaultReauthenticationCoordinatorWantsToBeStopped:
    (TrustedVaultReauthenticationCoordinator*)coordinator {
  CHECK_EQ(coordinator, _trustedVaultReauthenticationCoordinator);
  [self.mediator displayOrHideTrustedVaultPasswordManagerWidgetPromo];
  [self dismissTrustedVaultReauthenticationCoordinator];
}

#pragma mark - CredentialImportCoordinatorDelegate

- (void)credentialImportCoordinatorDidFinish:
    (CredentialImportCoordinator*)coordinator API_AVAILABLE(ios(26.0)) {
  CHECK_EQ(coordinator, _credentialImportCoordinator);
  [self dismissCredentialImportCoordinator];
  [self restartReauthCoordinator];
}

#pragma mark - Private

// Handles next button tap on the Level Up walkthrough IPH.
- (void)levelUpWalkthroughIPHDidDismissWithReasonType:
    (IPHDismissalReasonType)reason {
  self.levelUpWalkthroughIPHPresenter = nil;
  if (reason == IPHDismissalReasonType::kTappedNext) {
    [self showPasswordCheckup];
  }
}

// Returns a coordinator that displays the Trusted Vault reauthentication
// dialog. This method is being used for the testing purposes.
// TODO(crbug.com/417667093): Remove this after adding EarlGrey tests of the
// Trusted Vault GPM management UI widget.
- (TrustedVaultReauthenticationCoordinator*)
    trustedVaultReauthenticationCoordinator {
  return _trustedVaultReauthenticationCoordinator;
}

// Sets a coordinator for displaying the Trusted Vault reauthentication
// dialog. This method is being used for the testing purposes.
// TODO(crbug.com/417667093): Remove this after adding EarlGrey tests of the
// Trusted Vault GPM management UI widget.
- (void)setTrustedVaultReauthenticationCoordinator:
    (TrustedVaultReauthenticationCoordinator*)
        trustedVaultReauthenticationCoordinator {
  _trustedVaultReauthenticationCoordinator =
      trustedVaultReauthenticationCoordinator;
}

// Starts reauthCoordinator.
// - authOnStart: Pass `YES` to cover password manager with an empty view
// controller until successful Local Authentication when reauthCoordinator
// starts.
//
// Local authentication is required everytime the current
// scene is backgrounded and foregrounded until reauthCoordinator is stopped.
- (void)startReauthCoordinatorWithAuthOnStart:(BOOL)authOnStart {
  // At this point we are either starting the PasswordsCoordinator or we have
  // just dismissed a child coordinator. If the previous reauth coordinator was
  // not stopped and deallocated when the child coordinator was started, we
  // would have multiple reauth coordinators listening for scene states and
  // triggering reauth at the same time with undefined behavior.
  DCHECK(!_reauthCoordinator);

  _reauthCoordinator = [[LocalReauthenticationCoordinator alloc]
      initWithBaseNavigationController:_baseNavigationController
                               browser:self.browser
                           authOnStart:authOnStart];

  _reauthCoordinator.delegate = self;

  [_reauthCoordinator start];
}

// Stop reauth coordinator when a child coordinator will be started.
//
// Needed so reauth coordinator doesn't block for reauth if the scene state
// changes while the child coordinator is presenting its content. The child
// coordinator will add its own reauth coordinator to block its content for
// reauth.
- (void)stopReauthCoordinatorBeforeStartingChildCoordinator {
  // Popping the view controller in case Local Authentication was triggered
  // outside reauthCoordinator before starting the child coordinator. Local
  // Authentication changes the scene state which triggers the presentation of
  // the LocalReauthenticationViewController by reauthCoordinator. Ideally
  // reauthCoordinator would be stopped when Local Authentication is triggered
  // outside of it but still defending against that scenario to avoid leaving an
  // unintended view controller in the navigation stack.
  [_reauthCoordinator stopAndPopViewController];
  _reauthCoordinator.delegate = nil;
  _reauthCoordinator = nil;
}

// Starts reauthCoordinator after a child coordinator content was dismissed.
- (void)restartReauthCoordinator {
  // Restart reauth coordinator so it monitors scene state changes and requests
  // local authentication after the scene goes to the background.
  [self startReauthCoordinatorWithAuthOnStart:NO];
}

- (void)dismissActionSheetCoordinator {
  [self.actionSheetCoordinator stop];
  self.actionSheetCoordinator = nil;
}

- (void)dismissTrustedVaultReauthenticationCoordinator {
  [_trustedVaultReauthenticationCoordinator stop];
  _trustedVaultReauthenticationCoordinator.delegate = nil;
  _trustedVaultReauthenticationCoordinator = nil;
}

// Starts the credential import. If the user is signed-in, then displays the
// credential import sheet. Otherwise, display a sign-in sheet.
- (void)startCredentialImport API_AVAILABLE(ios(26.0)) {
  CHECK(self.credentialImportUUID);
  signin::IdentityManager* identityManager =
      IdentityManagerFactory::GetForProfile(self.profile);
  if (identityManager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    [self startCredentialImportCoordinator];
    return;
  }

  AuthenticationService* authenticationService =
      AuthenticationServiceFactory::GetForProfile(self.profile);
  if (!authenticationService->SigninEnabled()) {
    // TODO(crbug.com/564375982): Display some error message to the user.
    self.credentialImportUUID = nil;
    return;
  }

  // According to crbug.com/527063033 two signin coordinator may be opened
  // simultaneously. This seems rare and it’s not clear why. Maybe because the
  // consistency coordinator view is dismissed before the coordinator is
  // stopped; giving a very short time to reopen this view. Let’s just stop
  // the first one and re-open one.
  [_signinCoordinator stop];
  signin_metrics::AccessPoint accessPoint =
      signin_metrics::AccessPoint::kSettings;
  _signinCoordinator = [SigninCoordinator
      consistencyPromoSigninCoordinatorWithBaseViewController:
          self.viewController
                                                      browser:self.browser
                                                 contextStyle:
                                                     SigninContextStyle::
                                                         kDefault
                                                  accessPoint:accessPoint
                                               prefilledEmail:nil
                                         confirmChangeProfile:nil
                                         prepareChangeProfile:nil
                                         continuationProvider:
                                             DoNothingContinuationProvider()];
  __weak __typeof(self) weakSelf = self;
  _signinCoordinator.signinCompletion =
      ^(SigninCoordinator* coordinator,
        SigninCoordinatorResultOrIdentity result) {
        [weakSelf signinForImportFinishedWithCoordinator:coordinator
                                                identity:result.value_or(nil)];
      };
  [_signinCoordinator start];
}

// Handles signin completion for credential import. If user successfully signed
// in, starts the credential import coordinator. Otherwise, just returns as the
// import should not start.
- (void)signinForImportFinishedWithCoordinator:(SigninCoordinator*)coordinator
                                      identity:(id<SystemIdentity>)identity
    API_AVAILABLE(ios(26.0)) {
  CHECK_EQ(coordinator, _signinCoordinator);
  [self dismissSigninCoordinator];
  if (identity) {
    [self startCredentialImportCoordinator];
  }
}

// Starts the credential import coordinator.
- (void)startCredentialImportCoordinator API_AVAILABLE(ios(26.0)) {
  [self stopReauthCoordinatorBeforeStartingChildCoordinator];

  _credentialImportCoordinator = [[CredentialImportCoordinator alloc]
      initWithBaseViewController:self.viewController
                         browser:self.browser
                            UUID:self.credentialImportUUID];
  self.credentialImportUUID = nil;
  _credentialImportCoordinator.delegate = self;
  [_credentialImportCoordinator start];
}

// Stops the credential import coordinator.
- (void)dismissCredentialImportCoordinator API_AVAILABLE(ios(26.0)) {
  [_credentialImportCoordinator stop];
  _credentialImportCoordinator.delegate = nil;
  _credentialImportCoordinator = nil;
}

// Stops the sign-in coordinator.
- (void)dismissSigninCoordinator {
  [_signinCoordinator stop];
  _signinCoordinator = nil;
}

@end
