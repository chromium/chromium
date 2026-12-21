// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/authentication/ui_bundled/signin/consistency_promo_signin/consistency_default_account/consistency_default_account_mediator.h"

#import <UIKit/UIKit.h>

#import <optional>

#import "base/check.h"
#import "base/memory/raw_ptr.h"
#import "base/not_fatal_until.h"
#import "base/strings/sys_string_conversions.h"
#import "components/signin/core/browser/account_preview_data_service.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/base/signin_switches.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/objc/identity_manager_observer_bridge.h"
#import "components/strings/grit/components_strings.h"
#import "components/sync/base/user_selectable_type.h"
#import "components/sync/service/sync_service.h"
#import "components/sync/service/sync_user_settings.h"
#import "google_apis/gaia/gaia_id.h"
#import "ios/chrome/browser/authentication/ui_bundled/enterprise/enterprise_utils.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/account_preview_preference_string_utils.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/consistency_promo_signin/consistency_default_account/consistency_default_account_consumer.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_context_style.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_utils.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/signin/model/avatar/avatar_provider.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service.h"
#import "ios/chrome/browser/signin/model/constants.h"
#import "ios/chrome/browser/signin/model/system_identity.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// The label the bottom sheet should display, or nil if there should be none.
// The label should never promise "sign in to achieve X" if an enterprise
// policy is preventing X, thus the 2 parameters:
//   `sync_transport_disabled_by_policy`: Whether the sync-transport layer got
//   completely nuked by the SyncDisabled policy.
//   `sync_types_disabled_by_policy`: Any syncer::UserSelectableTypes disabled
//   via the SyncTypesListDisabled policy.
// Note: `sync_transport_disabled_by_policy` true is a different product state
// from `sync_types_disabled_by_policy` containing all controllable types,
// because some features are not gated behind a user-controllable toggle, e.g.
// send-tab-to-self. That's why both parameters are required.
NSString* GetPromoLabelString(
    signin_metrics::AccessPoint access_point,
    bool sync_transport_disabled_by_policy,
    syncer::UserSelectableTypeSet sync_types_disabled_by_policy,
    const std::optional<
        signin::AccountPreviewDataService::AccountPreviewPreference>&
        preference) {
  switch (access_point) {
    case signin_metrics::AccessPoint::kSendTabToSelfPromo:
      // Sign-in shouldn't be offered if the feature doesn't work.
      CHECK(!sync_transport_disabled_by_policy);
      return l10n_util::GetNSString(IDS_SEND_TAB_TO_SELF_SIGN_IN_PROMO_LABEL);
    case signin_metrics::AccessPoint::kNtpFeedCardMenuPromo:
      // Configuring feed interests is independent of sync.
      return l10n_util::GetNSString(IDS_IOS_FEED_CARD_SIGN_IN_ONLY_PROMO_LABEL);
    case signin_metrics::AccessPoint::kWebSignin:
      // This could check `sync_types_disabled_by_policy` only for the types
      // mentioned in the regular string, but don't bother.
      if (sync_transport_disabled_by_policy ||
          !sync_types_disabled_by_policy.empty()) {
        return l10n_util::GetNSString(
            IDS_IOS_CONSISTENCY_PROMO_DEFAULT_ACCOUNT_LABEL);
      }
      if (NSString* label =
              signin::GetPromoLabelStringForWebSignin(preference)) {
        return label;
      }
      return l10n_util::GetNSString(IDS_IOS_SIGNIN_SHEET_LABEL_FOR_WEB_SIGNIN);
    case signin_metrics::AccessPoint::kNtpSignedOutIcon:
      // This could check `sync_types_disabled_by_policy` only for the types
      // mentioned in the regular string, but keep it here for consistency with
      // other access points.
      if (sync_transport_disabled_by_policy ||
          !sync_types_disabled_by_policy.empty()) {
        return nil;
      }
      if (NSString* label =
              signin::GetPromoLabelStringForDefaultFlow(preference)) {
        return label;
      }
      return l10n_util::GetNSString(IDS_IOS_IDENTITY_DISC_SIGN_IN_PROMO_LABEL);
    case signin_metrics::AccessPoint::kOverflowMenu:
    case signin_metrics::AccessPoint::kLevelUp:
      // This could check `sync_types_disabled_by_policy` only for the types
      // mentioned in the regular string, but don't bother.
      return sync_transport_disabled_by_policy ||
                     !sync_types_disabled_by_policy.empty()
                 ? nil
                 : l10n_util::GetNSString(
                       IDS_IOS_IDENTITY_DISC_SIGN_IN_PROMO_LABEL);
    case signin_metrics::AccessPoint::kSetUpList:
      // "Sync" is mentioned in the setup list (the card, not this sheet). So it
      // was easier to hide it than come up with new strings. In the future, we
      // could tweak the card strings and return nil here.
      CHECK(!sync_transport_disabled_by_policy &&
            sync_types_disabled_by_policy.empty());
      return l10n_util::GetNSString(IDS_IOS_IDENTITY_DISC_SIGN_IN_PROMO_LABEL);
    case signin_metrics::AccessPoint::kNtpFeedTopPromo:
    case signin_metrics::AccessPoint::kNtpFeedBottomPromo:
      // Feed personalization is independent of sync.
      return l10n_util::GetNSString(IDS_IOS_SIGNIN_SHEET_LABEL_FOR_FEED_PROMO);
    case signin_metrics::AccessPoint::kRecentTabs:
      // Sign-in shouldn't be offered if the feature doesn't work.
      CHECK(!sync_transport_disabled_by_policy &&
            !sync_types_disabled_by_policy.Has(
                syncer::UserSelectableType::kTabs));
      return l10n_util::GetNSString(IDS_IOS_SIGNIN_SHEET_LABEL_FOR_RECENT_TABS);
    case signin_metrics::AccessPoint::kNotificationsOptInScreenContentToggle:
      return l10n_util::GetNSString(
          IDS_IOS_NOTIFICATIONS_OPT_IN_SIGN_IN_MESSAGE_CONTENT);
    case signin_metrics::AccessPoint::kSaveToDriveIos:
      return l10n_util::GetNSString(IDS_IOS_SIGNIN_PROMO_SAVE_TO_DRIVE);
    case signin_metrics::AccessPoint::kSaveToPhotosIos:
      return l10n_util::GetNSString(IDS_IOS_SIGNIN_PROMO_SAVE_TO_PHOTOS);
    case signin_metrics::AccessPoint::kDriveFilePickerIos:
      return l10n_util::GetNSString(IDS_IOS_SIGNIN_PROMO_CHOOSE_FROM_DRIVE);
    case signin_metrics::AccessPoint::kIosPageActionMenu:
    case signin_metrics::AccessPoint::kIosAppBar:
    case signin_metrics::AccessPoint::kIosGeminiButtonToolbar:
    case signin_metrics::AccessPoint::kGeminiMagicStackTip:
      return l10n_util::GetNSString(IDS_IOS_SIGNIN_PROMO_GEMINI);
    case signin_metrics::AccessPoint::kSettings:
    case signin_metrics::AccessPoint::kSettingsYourSavedInfo:
    case signin_metrics::AccessPoint::kStartPage:
    case signin_metrics::AccessPoint::kMenu:
    case signin_metrics::AccessPoint::kExtensionInstallBubble:
    case signin_metrics::AccessPoint::kExtensions:
    case signin_metrics::AccessPoint::kBookmarkBubble:
    case signin_metrics::AccessPoint::kBookmarkManager:
    case signin_metrics::AccessPoint::kUserManager:
    case signin_metrics::AccessPoint::kFullscreenSigninPromo:
    case signin_metrics::AccessPoint::kPasswordBubble:
    case signin_metrics::AccessPoint::kAutofillDropdown:
    case signin_metrics::AccessPoint::kResigninInfobar:
    case signin_metrics::AccessPoint::kMachineLogon:
    case signin_metrics::AccessPoint::kForcedSignin:
    case signin_metrics::AccessPoint::kSafetyCheck:
    case signin_metrics::AccessPoint::kSigninInterceptFirstRunExperience:
    case signin_metrics::AccessPoint::kSettingsSyncOffRow:
    case signin_metrics::AccessPoint::kPostDeviceRestoreSigninPromo:
    case signin_metrics::AccessPoint::kPostDeviceRestoreBackgroundSignin:
    case signin_metrics::AccessPoint::kDesktopSigninManager:
    case signin_metrics::AccessPoint::kForYouFre:
    case signin_metrics::AccessPoint::kCreatorFeedFollow:
    case signin_metrics::AccessPoint::kReadingList:
    case signin_metrics::AccessPoint::kReauthInfoBar:
    case signin_metrics::AccessPoint::kAccountConsistencyService:
    case signin_metrics::AccessPoint::kChromeSigninInterceptBubble:
    case signin_metrics::AccessPoint::kRestorePrimaryAccountOnProfileLoad:
    case signin_metrics::AccessPoint::kTipsNotification:
    case signin_metrics::AccessPoint::kSigninChoiceRemembered:
    case signin_metrics::AccessPoint::kProfileMenuSignoutConfirmationPrompt:
    case signin_metrics::AccessPoint::kSettingsSignoutConfirmationPrompt:
    case signin_metrics::AccessPoint::kOidcRedirectionInterception:
    case signin_metrics::AccessPoint::kWebauthnModalDialog:
    case signin_metrics::AccessPoint::kProfileMenuPrimaryButton:
    case signin_metrics::AccessPoint::kProductSpecifications:
    case signin_metrics::AccessPoint::kAccountMenuSwitchAccount:
    case signin_metrics::AccessPoint::kAccountMenuSwitchAccountFailed:
    case signin_metrics::AccessPoint::kAddressBubble:
    case signin_metrics::AccessPoint::kCctAccountMismatchNotification:
    case signin_metrics::AccessPoint::kCollaborationShareTabGroup:
    case signin_metrics::AccessPoint::kGlicLaunchButton:
    case signin_metrics::AccessPoint::kHistoryPage:
    case signin_metrics::AccessPoint::kCollaborationJoinTabGroup:
    case signin_metrics::AccessPoint::kHistorySyncOptinExpansionPillOnStartup:
    case signin_metrics::AccessPoint::kWidget:
    case signin_metrics::AccessPoint::kCollaborationLeaveOrDeleteTabGroup:
    case signin_metrics::AccessPoint::kHistorySyncEducationalTip:
    case signin_metrics::AccessPoint::kManagedProfileAutoSigninIos:
    case signin_metrics::AccessPoint::kNonModalSigninPasswordPromo:
    case signin_metrics::AccessPoint::kNonModalSigninBookmarkPromo:
    case signin_metrics::AccessPoint::kUserManagerWithPrefilledEmail:
    case signin_metrics::AccessPoint::kEnterpriseManagementDisclaimerAtStartup:
    case signin_metrics::AccessPoint::
        kEnterpriseManagementDisclaimerAfterBrowserFocus:
    case signin_metrics::AccessPoint::
        kEnterpriseManagementDisclaimerAfterSignin:
    case signin_metrics::AccessPoint::kNtpFeaturePromo:
    case signin_metrics::AccessPoint::kEnterpriseDialogAfterSigninInterception:
    case signin_metrics::AccessPoint::kCredentialExchangeImport:
    case signin_metrics::AccessPoint::kSetSyncConsentFromSyncInternals:
    case signin_metrics::AccessPoint::kIosChromeWebView:
    case signin_metrics::AccessPoint::kAshUserSessionManager:
    case signin_metrics::AccessPoint::kAshChromeSessionManager:
    case signin_metrics::AccessPoint::kAvatarPillExpandPromo:
    case signin_metrics::AccessPoint::kSearchAIModeBubble:
    case signin_metrics::AccessPoint::kSettingsAutofillAndPasswords:
    case signin_metrics::AccessPoint::kIndigo:
    case signin_metrics::AccessPoint::kDeepLinkDefault:
    case signin_metrics::AccessPoint::kAgeMismatchSignout:
    case signin_metrics::AccessPoint::kSignoutUndoSnackbar:
    case signin_metrics::AccessPoint::kComposeboxDriveContextMenuOptionBubble:
    case signin_metrics::AccessPoint::kSkills:
    case signin_metrics::AccessPoint::kAccountMenuSignedOutState:
    case signin_metrics::AccessPoint::kAppSwitcherAISummarization:
    case signin_metrics::AccessPoint::kGeminiExternalAppStoreEvent:
    case signin_metrics::AccessPoint::kPasswordManagerCard:
    case signin_metrics::AccessPoint::kEnterpriseProxy:
    case signin_metrics::AccessPoint::kOtherDeviceTabsMenu:
    case signin_metrics::AccessPoint::kAccountSwitchingPromo:
    case signin_metrics::AccessPoint::kProfileMenuSwitchAccount:
    case signin_metrics::AccessPoint::kTtcEntryPoint:
    case signin_metrics::AccessPoint::kAppSwitcherAISummarizationV2:
      // Nothing prevents instantiating ConsistencyDefaultAccountViewController
      // with an arbitrary entry point, API-wise. In doubt, no label is a good,
      // generic default that fits all entry points.
      return nil;
  }
}

}  // namespace

@interface ConsistencyDefaultAccountMediator () <IdentityManagerObserving> {
  std::unique_ptr<signin::IdentityManagerObserverBridge>
      _identityManagerObserver;
  signin_metrics::AccessPoint _accessPoint;
  raw_ptr<syncer::SyncService> _syncService;
}

@property(nonatomic, strong) UIImage* avatar;

@end

@implementation ConsistencyDefaultAccountMediator {
  raw_ptr<signin::IdentityManager> _identityManager;
  raw_ptr<ChromeAccountManagerService> _accountManagerService;
  raw_ptr<signin::AccountPreviewDataService> _accountPreviewDataService;
  // Used to customize content on screen.
  SigninContextStyle _contextStyle;
  // Email to pre-select, if any.
  NSString* _prefilledEmail;
}

- (instancetype)initWithIdentityManager:
                    (signin::IdentityManager*)identityManager
                  accountManagerService:
                      (ChromeAccountManagerService*)accountManagerService
              accountPreviewDataService:
                  (signin::AccountPreviewDataService*)accountPreviewDataService
                            syncService:(syncer::SyncService*)syncService
                           contextStyle:(SigninContextStyle)contextStyle
                            accessPoint:(signin_metrics::AccessPoint)accessPoint
                         prefilledEmail:(NSString*)prefilledEmail {
  if ((self = [super init])) {
    CHECK(identityManager);
    CHECK(accountManagerService);
    CHECK(syncService);

    _identityManager = identityManager;
    _accountManagerService = accountManagerService;
    _accountPreviewDataService = accountPreviewDataService;
    _syncService = syncService;
    _contextStyle = contextStyle;
    _accessPoint = accessPoint;
    _prefilledEmail = [prefilledEmail copy];

    _identityManagerObserver =
        std::make_unique<signin::IdentityManagerObserverBridge>(
            _identityManager, self);
  }
  return self;
}

- (void)dealloc {
  DCHECK(!_identityManager);
  DCHECK(!_accountManagerService);
  DCHECK(!_syncService);
}

#pragma mark - Public

- (void)disconnect {
  _identityManager = nullptr;
  _accountManagerService = nullptr;
  _accountPreviewDataService = nullptr;
  _syncService = nullptr;
  _identityManagerObserver.reset();
}

#pragma mark - Properties

- (void)setConsumer:(id<ConsistencyDefaultAccountConsumer>)consumer {
  CHECK(_syncService);

  _consumer = consumer;

  NSString* skipButtonText =
      _accessPoint == signin_metrics::AccessPoint::kWebSignin
          ? l10n_util::GetNSString(IDS_IOS_CONSISTENCY_PROMO_SKIP)
          : l10n_util::GetNSString(IDS_CANCEL);
  [_consumer setSkipButtonText:skipButtonText];
  [self selectDefaultIdentity];
}

// Sets `self.selectedIdentity` and update the UI.
- (void)setSelectedIdentity:(id<SystemIdentity>)identity {
  if ([_selectedIdentity isEqual:identity]) {
    return;
  }
  _selectedIdentity = identity;
  [self updateSelectedIdentityUI];
}

#pragma mark - Private

// Selects the default identity to be either:
// * the account matching `_prefilledEmail` if on device,
// * otherwise the preferred account from `_accountPreviewDataService`,
// * otherwise the device default identity if any,
// * otherwise nil.
// Also updates the UI accordingly.
- (void)selectDefaultIdentity {
  if (!_identityManager || !_accountManagerService) {
    return;
  }

  id<SystemIdentity> identity;
  if (_prefilledEmail.length > 0) {
    std::optional<AccountInfo> accountInfo =
        signin::GetAccountInfoOnDeviceWithEmail(
            _identityManager, base::SysNSStringToUTF8(_prefilledEmail));
    if (accountInfo.has_value()) {
      identity = _accountManagerService->GetIdentityOnDeviceWithGaiaID(
          accountInfo->GetGaiaId());
    }
  }

  std::optional<signin::AccountPreviewDataService::AccountPreviewPreference>
      preference;
  if (_accountPreviewDataService &&
      base::FeatureList::IsEnabled(
          switches::kEnableAccountPreviewPreferredAccount)) {
    preference = _accountPreviewDataService->GetPreferredAccountForSignin();
    if (preference.has_value()) {
      if (identity) {
        // TODO(crbug.com/579498250): Check which string to use if an account is
        // both preferred and prefilled.
        if (identity.gaiaId != preference->gaia_id) {
          preference = std::nullopt;
        }
      } else {
        identity =
            _accountManagerService->GetIdentityWithGaiaID(preference->gaia_id);
        if (!identity) {
          preference = std::nullopt;
        }
      }
    }
  }
  if (!identity) {
    // Here, default identity may be nil.
    identity = signin::GetDefaultIdentityOnDevice(_identityManager,
                                                  _accountManagerService);
  }

  // `updateLabelTextWithPreference:` must be called before setting
  // `selectedIdentity` because the view does not refresh afterwards.
  [self updateLabelTextWithPreference:preference];
  self.selectedIdentity = identity;
}

// Updates the view controller using the default identity, or hide the default
// identity button if no identity is present on device.
- (void)updateSelectedIdentityUI {
  if (!self.selectedIdentity) {
    [self.consumer hideDefaultAccount];
    return;
  }

  id<SystemIdentity> selectedIdentity = self.selectedIdentity;
  UIImage* avatar =
      GetApplicationContext()->GetIdentityAvatarProvider()->GetIdentityAvatar(
          selectedIdentity, IdentityAvatarSize::TableViewIcon);
  CHECK(self.selectedIdentity);
  BOOL isManaged = [self isIdentityKnownToBeManaged:selectedIdentity];
  [self.consumer showDefaultAccountWithFullName:selectedIdentity.userFullName
                                      givenName:selectedIdentity.userGivenName
                                          email:selectedIdentity.userEmail
                                         avatar:avatar
                                        managed:isManaged];
}

- (void)updateLabelTextWithPreference:
    (const std::optional<
        signin::AccountPreviewDataService::AccountPreviewPreference>&)
        preference {
  syncer::UserSelectableTypeSet disabledTypes;
  syncer::SyncUserSettings* syncSettings = _syncService->GetUserSettings();
  for (syncer::UserSelectableType type :
       syncSettings->GetRegisteredSelectableTypes()) {
    if (syncSettings->IsTypeManagedByPolicy(type)) {
      disabledTypes.Put(type);
    }
  }

  NSString* labelText = GetPromoLabelString(
      _accessPoint,
      _syncService->HasDisableReason(
          syncer::SyncService::DISABLE_REASON_ENTERPRISE_POLICY),
      disabledTypes, preference);
  switch (_contextStyle) {
    case SigninContextStyle::kCollaborationJoinTabGroup:
      NOTREACHED() << "kCollaborationShareTabGroup style should be presented "
                      "in a full screen signin screen.";
    case SigninContextStyle::kCollaborationShareTabGroup:
      labelText = l10n_util::GetNSString(
          IDS_IOS_SIGNIN_GROUP_COLLABORATION_HALF_SHEET_SUBTITLE);
      break;
    case SigninContextStyle::kDeeplinkSignin:
    case SigninContextStyle::kAccountSwitchingPromo:
    case SigninContextStyle::kDefault:
      break;
  }
  [_consumer setLabelText:labelText];
}

- (void)handleIdentityUpdated:(id<SystemIdentity>)identity {
  if ([self.selectedIdentity isEqual:identity]) {
    [self updateSelectedIdentityUI];
  }
}

// Returns true if `identity` is known to be managed.
// Returns false if the identity is known not to be managed or if the management
// status is unknown. If the management status is unknown, it is fetched by
// calling `FetchManagedStatusForIdentity`. `handleIdentityUpdated:` will be
// called asynchronously when the management status if retrieved and the
// identity is managed.
- (BOOL)isIdentityKnownToBeManaged:(id<SystemIdentity>)identity {
  CHECK(identity);
  if (std::optional<BOOL> managed = IsIdentityManaged(identity);
      managed.has_value()) {
    return managed.value();
  }

  __weak __typeof(self) weakSelf = self;
  FetchManagedStatusForIdentity(identity, base::BindOnce(^(bool managed) {
                                  if (managed) {
                                    [weakSelf handleIdentityUpdated:identity];
                                  }
                                }));
  return NO;
}

#pragma mark -  IdentityManagerObserver

- (void)accountsOnDeviceDidChange {
  CHECK(_identityManager, base::NotFatalUntil::M165);
  if (!_identityManager) {
    return;
  }
  BOOL isSelectedIdentityOnDevice = NO;
  if (self.selectedIdentity) {
    const GaiaId& selectedGaiaId = self.selectedIdentity.gaiaId;
    for (const AccountInfo& accountInfo :
         _identityManager->GetAccountsOnDevice()) {
      if (accountInfo.GetGaiaId() == selectedGaiaId) {
        isSelectedIdentityOnDevice = YES;
        break;
      }
    }
  }
  if (!isSelectedIdentityOnDevice) {
    // The currently selected identity is not on the device anymore. Let’s
    // select the default identity instead.
    [self selectDefaultIdentity];
  }
}

- (void)extendedAccountInfoDidUpdate:(const AccountInfo&)info {
  // TODO(crbug.com/576575308): `extendedAccountInfoDidUpdate:` can be called
  // for accounts on the device that are filtered by
  // `prefs::kRestrictAccountsToPatterns` via
  // `ChromeAccountManagerService::OnIdentityOnDeviceUpdated`, for which
  // `GetIdentityOnDeviceWithGaiaID` returns `nil`.
  id<SystemIdentity> identity =
      _accountManagerService->GetIdentityOnDeviceWithGaiaID(info.GetGaiaId());
  [self handleIdentityUpdated:identity];
}
@end
