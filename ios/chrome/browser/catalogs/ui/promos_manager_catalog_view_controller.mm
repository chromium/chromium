// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/catalogs/ui/promos_manager_catalog_view_controller.h"

#import <map>
#import <memory>

#import "base/memory/scoped_refptr.h"
#import "base/notreached.h"
#import "base/strings/sys_string_conversions.h"
#import "components/prefs/in_memory_pref_store.h"
#import "components/prefs/pref_registry_simple.h"
#import "components/prefs/pref_service.h"
#import "components/prefs/pref_service_factory.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "google_apis/gaia/gaia_id.h"
#import "ios/chrome/browser/authentication/fullscreen_signin_screen/ui/fullscreen_signin_screen_view_controller.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_context_style.h"
#import "ios/chrome/browser/catalogs/ui/promo_catalog_view_controller+subclassing.h"
#import "ios/chrome/browser/credential_provider_promo/ui_bundled/credential_provider_promo_constants.h"
#import "ios/chrome/browser/credential_provider_promo/ui_bundled/credential_provider_promo_mediator.h"
#import "ios/chrome/browser/credential_provider_promo/ui_bundled/credential_provider_promo_view_controller.h"
#import "ios/chrome/browser/default_browser/promo/post_default_abandonment/ui/post_default_abandonment_promo_provider.h"
#import "ios/chrome/browser/default_browser/promo/post_restore/coordinator/post_restore_default_browser_promo_provider.h"
#import "ios/chrome/browser/default_browser/promo/tailored/ui/all_tabs_default_browser_promo_view_provider.h"
#import "ios/chrome/browser/default_browser/promo/tailored/ui/made_for_ios_default_browser_promo_view_provider.h"
#import "ios/chrome/browser/default_browser/promo/tailored/ui/stay_safe_default_browser_promo_view_provider.h"
#import "ios/chrome/browser/home_customization/ui/home_customization_main_view_controller.h"
#import "ios/chrome/browser/home_customization/ui/home_customization_mutator.h"
#import "ios/chrome/browser/home_customization/utils/home_customization_constants.h"
#import "ios/chrome/browser/level_up/ui/level_up_promo_view_controller.h"
#import "ios/chrome/browser/post_restore_signin/ui_bundled/post_restore_signin_provider.h"
#import "ios/chrome/browser/promos_manager/model/app_store_review_swift.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/safari_data_import/ui/safari_data_import_entry_point_view_controller.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/public/commands/whats_new_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_model.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/signin/model/constants.h"
#import "ios/chrome/browser/signin/model/signin_util.h"
#import "ios/chrome/browser/whats_new/ui/data_source/whats_new_data_source.h"
#import "ios/chrome/browser/whats_new/ui/data_source/whats_new_item.h"
#import "ios/chrome/browser/whats_new/ui/whats_new_screenshot_view_controller.h"
#import "ios/chrome/browser/whats_new/ui/whats_new_table_view_controller.h"
#import "ios/chrome/browser/whats_new/ui/whats_new_table_view_delegate.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {

// Sections used in the Promos Manager Catalog page.
enum SectionIdentifier {
  kSectionIdentifierFullscreen = kSectionIdentifierEnumZero,
  kSectionIdentifierAlert,
};

// Item types used in the Promos Manager Catalog page.
enum ItemType {
  kItemTypeHeader = kItemTypeEnumZero,
  kItemTypeAccountSwitching,
  kItemTypeAllTabsDefaultBrowser,
  kItemTypeCredentialProviderExtension,
  kItemTypeDefaultBrowser,
  kItemTypeDefaultBrowserOffCycle,
  kItemTypeDefaultBrowserRemindMeLater,
  kItemTypeEphemeralTheme,
  kItemTypeFullscreenSignin,
  kItemTypeHomeBackgroundCustomization,
  kItemTypeLevelUp,
  kItemTypeMadeForIOSDefaultBrowser,
  kItemTypeSafariImportRemindMeLater,
  kItemTypeStaySafeDefaultBrowser,
  kItemTypeWhatsNew,
  kItemTypeAppStoreRating,
  kItemTypePostDefaultAbandonment,
  kItemTypePostRestoreDefaultBrowserAlert,
  kItemTypePostRestoreSignInAlert,
};

// Title of the catalog page.
NSString* const kCatalogTitle = @"Promos Manager Catalog";

// Section header titles.
NSString* const kFullscreenHeaderTitle = @"Fullscreen Promos";
NSString* const kAlertHeaderTitle = @"Alert Promos";

// Placeholder identity details used to render account-personalized previews
// without reading or mutating profile state.
NSString* const kPreviewUserEmail = @"fake.user@example.com";
NSString* const kPreviewUserGivenName = @"Fake";
NSString* const kPreviewUserFullName = @"Fake User";
constexpr char kPreviewGaiaId[] = "preview_gaia";

}  // namespace

@interface PromosManagerCatalogViewController () <
    FullscreenSigninScreenViewControllerDelegate,
    HomeCustomizationMutator,
    WhatsNewCommands,
    WhatsNewTableViewDelegate>
@end

@implementation PromosManagerCatalogViewController {
  // Maps each row's `ItemType` to its corresponding `promos_manager::Promo`.
  std::map<NSInteger, promos_manager::Promo> _promoByItemType;
  // Ephemeral in-memory `PrefService` backing `PostRestoreSignInProvider`
  // previews so `raw_ptr<PrefService>` on the provider never dangles.
  std::unique_ptr<PrefService> _previewPrefService;
}

#pragma mark - UIViewController

- (void)viewDidLoad {
  [super viewDidLoad];
  self.title = kCatalogTitle;
  [self loadModel];
}

#pragma mark - LegacyChromeTableViewController

// LINT.IfChange(PromosManagerRegisteredPromos)
- (void)loadModel {
  [super loadModel];
  _promoByItemType.clear();

  [self addSectionWithIdentifier:kSectionIdentifierFullscreen
                     headerTitle:kFullscreenHeaderTitle
                  headerItemType:kItemTypeHeader];

  [self addPromoItemWithType:kItemTypeAccountSwitching
                       promo:promos_manager::Promo::AccountSwitching
                    subtitle:@"Shows smart account switching fullscreen promo"
                   toSection:kSectionIdentifierFullscreen];

  [self addPromoItemWithType:kItemTypeAllTabsDefaultBrowser
                       promo:promos_manager::Promo::AllTabsDefaultBrowser
                    subtitle:@"Shows All Tabs tailored Default Browser promo"
                   toSection:kSectionIdentifierFullscreen];

  [self addPromoItemWithType:kItemTypeCredentialProviderExtension
                       promo:promos_manager::Promo::CredentialProviderExtension
                    subtitle:@"Shows Credential Provider Extension promo"
                   toSection:kSectionIdentifierFullscreen];

  [self addPromoItemWithType:kItemTypeDefaultBrowser
                       promo:promos_manager::Promo::DefaultBrowser
                    subtitle:@"Shows generic fullscreen Default Browser promo"
                   toSection:kSectionIdentifierFullscreen];

  [self addPromoItemWithType:kItemTypeDefaultBrowserOffCycle
                       promo:promos_manager::Promo::DefaultBrowserOffCycle
                    subtitle:@"Shows off-cycle fullscreen Default Browser promo"
                   toSection:kSectionIdentifierFullscreen];

  [self
      addPromoItemWithType:kItemTypeDefaultBrowserRemindMeLater
                     promo:promos_manager::Promo::DefaultBrowserRemindMeLater
                  subtitle:@"Shows Default Browser promo from reminder trigger"
                 toSection:kSectionIdentifierFullscreen];

  [self addPromoItemWithType:kItemTypeEphemeralTheme
                       promo:promos_manager::Promo::EphemeralTheme
                    subtitle:@"Shows Home Customization menu for ephemeral "
                             @"theme promo"
                   toSection:kSectionIdentifierFullscreen];

  [self addPromoItemWithType:kItemTypeFullscreenSignin
                       promo:promos_manager::Promo::FullscreenSignin
                    subtitle:@"Shows fullscreen sign-in promo"
                   toSection:kSectionIdentifierFullscreen];

  [self addPromoItemWithType:kItemTypeHomeBackgroundCustomization
                       promo:promos_manager::Promo::HomeBackgroundCustomization
                    subtitle:@"Shows Home Background Customization menu"
                   toSection:kSectionIdentifierFullscreen];

  [self addPromoItemWithType:kItemTypeLevelUp
                       promo:promos_manager::Promo::LevelUp
                    subtitle:@"Shows Level Up fullscreen opt-in promo"
                   toSection:kSectionIdentifierFullscreen];

  [self
      addPromoItemWithType:kItemTypeMadeForIOSDefaultBrowser
                     promo:promos_manager::Promo::MadeForIOSDefaultBrowser
                  subtitle:@"Shows Made for iOS tailored Default Browser promo"
                 toSection:kSectionIdentifierFullscreen];

  [self
      addPromoItemWithType:kItemTypeSafariImportRemindMeLater
                     promo:promos_manager::Promo::SafariImportRemindMeLater
                  subtitle:@"Shows Safari Data Import entry point from reminder"
                 toSection:kSectionIdentifierFullscreen];

  [self addPromoItemWithType:kItemTypeStaySafeDefaultBrowser
                       promo:promos_manager::Promo::StaySafeDefaultBrowser
                    subtitle:@"Shows Stay Safe tailored Default Browser promo"
                   toSection:kSectionIdentifierFullscreen];

  [self addPromoItemWithType:kItemTypeWhatsNew
                       promo:promos_manager::Promo::WhatsNew
                    subtitle:@"Shows What's New fullscreen promo"
                   toSection:kSectionIdentifierFullscreen];

  [self addSectionWithIdentifier:kSectionIdentifierAlert
                     headerTitle:kAlertHeaderTitle
                  headerItemType:kItemTypeHeader];

  [self addPromoItemWithType:kItemTypeAppStoreRating
                       promo:promos_manager::Promo::AppStoreRating
                    subtitle:@"Requests OS App Store rating prompt"
                   toSection:kSectionIdentifierAlert];

  [self addPromoItemWithType:kItemTypePostDefaultAbandonment
                       promo:promos_manager::Promo::PostDefaultAbandonment
                    subtitle:@"Shows Post-Default Browser Abandonment alert"
                   toSection:kSectionIdentifierAlert];

  [self
      addPromoItemWithType:kItemTypePostRestoreDefaultBrowserAlert
                     promo:promos_manager::Promo::PostRestoreDefaultBrowserAlert
                  subtitle:@"Shows Post-Restore Default Browser alert"
                 toSection:kSectionIdentifierAlert];

  [self addPromoItemWithType:kItemTypePostRestoreSignInAlert
                       promo:promos_manager::Promo::PostRestoreSignInAlert
                    subtitle:@"Shows Post-Restore Sign-In alert"
                   toSection:kSectionIdentifierAlert];
}
// LINT.ThenChange()

#pragma mark - UITableViewDelegate

- (void)tableView:(UITableView*)tableView
    didSelectRowAtIndexPath:(NSIndexPath*)indexPath {
  [tableView deselectRowAtIndexPath:indexPath animated:YES];
  if (self.presentedViewController) {
    return;
  }

  NSInteger itemType = [self.tableViewModel itemTypeForIndexPath:indexPath];
  auto it = _promoByItemType.find(itemType);
  if (it == _promoByItemType.end()) {
    return;
  }

  [self presentPreviewForPromo:it->second];
}

#pragma mark - FullscreenSigninScreenViewControllerDelegate

- (void)showAccountPickerFromPoint:(CGPoint)point {
  // No-op in catalog preview.
}

- (void)fullscreenSigninScreenViewControllerViewDidLoad:
    (FullscreenSigninScreenViewController*)viewController {
  // No-op in catalog preview.
}

#pragma mark - HomeCustomizationMutator

- (void)toggleModuleVisibilityForType:(CustomizationToggleType)type
                              enabled:(BOOL)enabled {
  // No-op in catalog preview.
}

- (void)navigateToSubmenuForType:(CustomizationToggleType)type {
  // No-op in catalog preview.
}

- (void)navigateToLinkForType:(CustomizationLinkType)type {
  // No-op in catalog preview.
}

- (void)dismissMenuPage {
  [self dismissPresentedPromo];
}

#pragma mark - WhatsNewCommands

- (void)showWhatsNew {
  // No-op in catalog preview.
}

- (void)showWhatsNewWithPromosUIHandler:
    (id<PromosManagerUIHandler>)promosUIHandler {
  // No-op in catalog preview.
}

- (void)dismissWhatsNew {
  [self dismissPresentedPromo];
}

#pragma mark - WhatsNewTableViewDelegate

- (void)detailViewController:
            (WhatsNewTableViewController*)whatsNewTableviewController
    openDetailViewControllerForItem:(WhatsNewItem*)item {
  WhatsNewScreenshotViewController* screenshotViewController =
      [[WhatsNewScreenshotViewController alloc] initWithWhatsNewItem:item
                                                     whatsNewHandler:self];
  screenshotViewController.actionDelegate = self;
  [whatsNewTableviewController.navigationController
      pushViewController:screenshotViewController
                animated:YES];
}

#pragma mark - Private

// Registers a catalog row for `promo` (titled with `ShortNameForPromo(promo)`)
// and appends it to `section`.
- (void)addPromoItemWithType:(ItemType)itemType
                       promo:(promos_manager::Promo)promo
                    subtitle:(NSString*)subtitle
                   toSection:(SectionIdentifier)section {
  _promoByItemType[itemType] = promo;
  [self addPromoRowWithType:itemType
                      title:base::SysUTF8ToNSString(
                                promos_manager::ShortNameForPromo(promo))
                   subtitle:subtitle
                  toSection:section];
}

// Presents a standalone preview of `promo` directly over `self`.
- (void)presentPreviewForPromo:(promos_manager::Promo)promo {
  switch (promo) {
    case promos_manager::Promo::AccountSwitching:
      [self presentAccountSwitchingPromo];
      return;
    case promos_manager::Promo::AppStoreRating: {
      UIWindowScene* scene = self.view.window.windowScene;
      if (scene) {
        [AppStoreReviewAdapter requestReviewInScene:scene];
      }
      return;
    }
    case promos_manager::Promo::CredentialProviderExtension:
      [self presentCredentialProviderPromo];
      return;
    case promos_manager::Promo::DefaultBrowser:
      [self presentDefaultBrowserPromoWithRemindMeLater:YES
                              useDefaultAppsDestination:
                                  IsDefaultAppsDestinationAvailable()];
      return;
    case promos_manager::Promo::DefaultBrowserOffCycle:
      [self presentDefaultBrowserPromoWithRemindMeLater:YES
                              useDefaultAppsDestination:YES];
      return;
    case promos_manager::Promo::DefaultBrowserRemindMeLater:
      [self presentDefaultBrowserPromoWithRemindMeLater:NO
                              useDefaultAppsDestination:
                                  IsDefaultAppsDestinationAvailable()];
      return;
    case promos_manager::Promo::EphemeralTheme:
    case promos_manager::Promo::HomeBackgroundCustomization:
      [self presentHomeCustomizationMenu];
      return;
    case promos_manager::Promo::FullscreenSignin:
      [self presentFullscreenSigninPromo];
      return;
    case promos_manager::Promo::LevelUp:
      [self presentLevelUpPromo];
      return;
    case promos_manager::Promo::SafariImportRemindMeLater:
      [self presentSafariImportPromo];
      return;
    case promos_manager::Promo::WhatsNew:
      [self presentWhatsNewPromo];
      return;
    case promos_manager::Promo::AllTabsDefaultBrowser:
      [self presentViewProviderPromo:[[AllTabsDefaultBrowserPromoViewProvider
                                         alloc] init]];
      return;
    case promos_manager::Promo::MadeForIOSDefaultBrowser:
      [self presentViewProviderPromo:[[MadeForIOSDefaultBrowserPromoViewProvider
                                         alloc] init]];
      return;
    case promos_manager::Promo::StaySafeDefaultBrowser:
      [self presentViewProviderPromo:[[StaySafeDefaultBrowserPromoViewProvider
                                         alloc] init]];
      return;
    case promos_manager::Promo::PostDefaultAbandonment:
      [self
          presentAlertProviderPromo:[[PostDefaultBrowserAbandonmentPromoProvider
                                        alloc] init]];
      return;
    case promos_manager::Promo::PostRestoreDefaultBrowserAlert:
      [self presentAlertProviderPromo:[[PostRestoreDefaultBrowserPromoProvider
                                          alloc] init]];
      return;
    case promos_manager::Promo::PostRestoreSignInAlert:
      [self presentPostRestoreSignInAlert];
      return;
    case promos_manager::Promo::Test:
    case promos_manager::Promo::PostRestoreSignInFullscreen:
    case promos_manager::Promo::DockingPromo:
      // Not registered in `PromosManagerCoordinator` (`Test` is unit-test-only,
      // and `PostRestoreSignInFullscreen` / `DockingPromo` are legacy enum
      // values without coordinator handlers), so no catalog rows are shown.
      NOTREACHED();
    case promos_manager::Promo::DeferredFirstRun:
      // Replays the First Run screens deferred in Local State, so it can't
      // be previewed on its own and has no catalog row.
      NOTREACHED();
  }
}

// Presents the smart account switching fullscreen promo populated with
// placeholder identity details.
- (void)presentAccountSwitchingPromo {
  FullscreenSigninScreenViewController* viewController =
      [[FullscreenSigninScreenViewController alloc]
          initWithContextStyle:SigninContextStyle::kAccountSwitchingPromo];
  viewController.screenIntent = SigninScreenConsumerScreenIntentSigninOnly;
  viewController.signinStatus = SigninScreenConsumerSigninStatusAvailable;
  viewController.delegate = self;
  CGSize rowAvatarSize =
      GetSizeForIdentityAvatarSize(IdentityAvatarSize::Regular);
  UIImage* rowAvatar = CircularImageFromImage(
      ImageWithColor([UIColor colorNamed:kBlueColor]), rowAvatarSize.width);
  CGSize headerAvatarSize =
      GetSizeForIdentityAvatarSize(IdentityAvatarSize::Large);
  UIImage* headerAvatar = CircularImageFromImage(
      ImageWithColor([UIColor colorNamed:kBlueColor]), headerAvatarSize.width);
  viewController.subtitleOverride =
      l10n_util::GetNSStringF(IDS_IOS_ACCOUNT_SWITCHING_PROMO_SUBTITLE,
                              base::SysNSStringToUTF16(kPreviewUserEmail));
  [viewController setSelectedIdentityUserName:kPreviewUserFullName
                                        email:kPreviewUserEmail
                                    givenName:kPreviewUserGivenName
                                       avatar:rowAvatar
                                 headerAvatar:headerAvatar
                                      managed:NO];
  [self presentNavigationControllerWithRootViewController:viewController];
}

// Presents the Credential Provider Extension promo view controller.
- (void)presentCredentialProviderPromo {
  CredentialProviderPromoViewController* viewController =
      [[CredentialProviderPromoViewController alloc] init];
  viewController.actionHandler = self;
  // The mediator is only used to push the content of the promo to
  // `viewController`. Without a `PromosManager`, it cannot register the promo
  // for a later display.
  CredentialProviderPromoMediator* mediator =
      [[CredentialProviderPromoMediator alloc] initWithPromosManager:nullptr];
  mediator.consumer = viewController;
  [mediator
      configureConsumerWithTrigger:CredentialProviderPromoTrigger::RemindMeLater
                           context:CredentialProviderPromoContext::kFirstStep];
  [self presentViewController:viewController animated:YES completion:nil];
}

// Presents the fullscreen sign-in promo screen.
- (void)presentFullscreenSigninPromo {
  FullscreenSigninScreenViewController* viewController =
      [[FullscreenSigninScreenViewController alloc]
          initWithContextStyle:SigninContextStyle::kDefault];
  viewController.screenIntent = SigninScreenConsumerScreenIntentSigninOnly;
  viewController.signinStatus = SigninScreenConsumerSigninStatusAvailable;
  viewController.syncEnabled = YES;
  viewController.delegate = self;
  [viewController noIdentityAvailable];
  [self presentNavigationControllerWithRootViewController:viewController];
}

// Presents the Home Customization menu.
- (void)presentHomeCustomizationMenu {
  HomeCustomizationMainViewController* viewController =
      [[HomeCustomizationMainViewController alloc] init];
  viewController.mutator = self;
  [viewController
      populateToggles:{
                          {CustomizationToggleType::kMostVisited, YES},
                          {CustomizationToggleType::kMagicStack, YES},
                          {CustomizationToggleType::kDiscover, YES},
  }];
  // `HomeCustomizationMainViewController` has no background of its own: in
  // production, `HomeCustomizationCoordinator` sets one.
  viewController.view.backgroundColor =
      [UIColor colorNamed:kGroupedPrimaryBackgroundColor];
  [self presentNavigationControllerWithRootViewController:viewController];
}

// Presents the Level Up opt-in promo view controller.
- (void)presentLevelUpPromo {
  LevelUpPromoViewController* viewController =
      [[LevelUpPromoViewController alloc] init];
  viewController.delegate = self;
  [self presentNavigationControllerWithRootViewController:viewController];
}

// Presents the Post-Restore Sign-In alert seeded with placeholder pre-restore
// account info in `_previewPrefService`, so the preview renders realistic copy
// without reading or mutating profile state.
- (void)presentPostRestoreSignInAlert {
  if (!_previewPrefService) {
    auto prefRegistry = base::MakeRefCounted<PrefRegistrySimple>();
    prefRegistry->RegisterDictionaryPref(prefs::kIosPreRestoreAccountInfo);
    PrefServiceFactory factory;
    factory.set_user_prefs(base::MakeRefCounted<InMemoryPrefStore>());
    _previewPrefService = factory.Create(prefRegistry);
    AccountInfo account =
        AccountInfo::Builder(GaiaId(kPreviewGaiaId),
                             base::SysNSStringToUTF8(kPreviewUserEmail))
            .SetGivenName(base::SysNSStringToUTF8(kPreviewUserGivenName))
            .SetFullName(base::SysNSStringToUTF8(kPreviewUserFullName))
            .Build();
    StorePreRestoreIdentity(_previewPrefService.get(), account,
                            /*history_sync_enabled=*/false);
  }

  PostRestoreSignInProvider* provider = [[PostRestoreSignInProvider alloc]
      initWithAuthenticationService:nullptr
                    identityManager:nullptr
                        prefService:_previewPrefService.get()];
  [self presentAlertProviderPromo:provider];
}

// Presents the Safari Data Import entry point promo.
- (void)presentSafariImportPromo {
  SafariDataImportEntryPointViewController* viewController =
      [[SafariDataImportEntryPointViewController alloc] init];
  viewController.showReminderButton = YES;
  viewController.actionHandler = self;
  [self presentNavigationControllerWithRootViewController:viewController];
}

// Presents the What's New table view controller populated from
// `WhatsNewFilePath()`.
- (void)presentWhatsNewPromo {
  WhatsNewTableViewController* viewController =
      [[WhatsNewTableViewController alloc] init];
  NSString* whatsNewPath = WhatsNewFilePath();
  [viewController setWhatsNewProperties:WhatsNewChromeTipEntries(whatsNewPath)
                           featureItems:WhatsNewFeatureEntries(whatsNewPath)];
  viewController.delegate = self;
  // Unlike the other promos, `WhatsNewTableViewController` has no dismiss
  // control of its own: in production, `WhatsNewCoordinator` adds this button.
  viewController.navigationItem.rightBarButtonItem = [[UIBarButtonItem alloc]
      initWithBarButtonSystemItem:UIBarButtonSystemItemClose
                           target:self
                           action:@selector(dismissPresentedPromo)];
  [viewController reloadData];
  [self presentNavigationControllerWithRootViewController:viewController];
}

// Presents a navigation controller showing `rootViewController` over `self`.
// The form sheet is the same for every preview that needs a navigation
// controller, whatever the presentation of the promo is in production.
- (void)presentNavigationControllerWithRootViewController:
    (UIViewController*)rootViewController {
  UINavigationController* navigationController = [[UINavigationController alloc]
      initWithRootViewController:rootViewController];
  navigationController.modalPresentationStyle = UIModalPresentationFormSheet;
  [self presentViewController:navigationController animated:YES completion:nil];
}

@end
