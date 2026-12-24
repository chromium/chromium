// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/password/password_manager_view_controller.h"

#import <UIKit/UIKit.h>

#import <algorithm>
#import <optional>
#import <string>
#import <utility>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/containers/to_vector.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/user_metrics.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/string_util.h"
#import "base/strings/sys_string_conversions.h"
#import "components/password_manager/core/browser/ui/affiliated_group.h"
#import "components/password_manager/core/browser/ui/credential_ui_entry.h"
#import "ios/chrome/browser/net/model/crurl.h"
#import "ios/chrome/browser/passwords/model/password_checkup_metrics.h"
#import "ios/chrome/browser/passwords/ui/create_password_manager_title_view.h"
#import "ios/chrome/browser/settings/password/model/password_list_sorting_filtering.h"
#import "ios/chrome/browser/settings/password/public/password_manager_ui_features.h"
#import "ios/chrome/browser/settings/password/public/passwords_table_view_constants.h"
#import "ios/chrome/browser/settings/ui_bundled/cells/inline_promo_cell.h"
#import "ios/chrome/browser/settings/ui_bundled/cells/inline_promo_item.h"
#import "ios/chrome/browser/settings/ui_bundled/cells/settings_check_item.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_manager_view_controller+Testing.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_manager_view_controller_delegate.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_manager_view_controller_items.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_manager_view_controller_presentation_delegate.h"
#import "ios/chrome/browser/settings/ui_bundled/password/password_utils.h"
#import "ios/chrome/browser/settings/ui_bundled/password/passwords_consumer.h"
#import "ios/chrome/browser/settings/ui_bundled/password/passwords_settings_commands.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_root_table_constants.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_root_table_view_controller+toolbar_add.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_root_table_view_controller+toolbar_settings.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_root_table_view_controller.h"
#import "ios/chrome/browser/shared/ui/elements/home_waiting_view.h"
#import "ios/chrome/browser/shared/ui/image/image_names.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_link_header_footer_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_text_header_footer_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_text_item.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_favicon_data_source.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_illustrated_empty_view.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_model.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_navigation_controller_constants.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_utils.h"
#import "ios/chrome/common/string_util.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/elements/branded_navigation_item_title_view.h"
#import "ios/chrome/common/ui/elements/popover_label_view_controller.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/base/l10n/l10n_util_mac.h"

using base::UmaHistogramEnumeration;

namespace {

// Height of empty footer below the manage account header.
// This ammount added to the internal padding of the manage account header (8pt)
// and the height of the empty header of the next section (10pt) achieves the
// desired vertical spacing (20pt) between the manager account header's text and
// the first item of the next section.
constexpr CGFloat kManageAccountHeaderSectionFooterHeight = 2;

// The maximum width the view can have for the widget promo cell to be
// configured with its narrow layout. When the view's width is above that, the
// cell's layout should be switched to the wide one.
constexpr CGFloat kWidgetPromoLayoutThreshold = 500;

typedef NS_ENUM(NSInteger, ItemType) {
  // Section: SectionIdentifierManageAccountHeader
  ItemTypeLinkHeader = kItemTypeEnumZero,
  // Section: SectionIdentifierWidgetPromo
  ItemTypeWidgetPromo,
  // Section: SectionIdentifierTrustedVaultWidgetPromo
  ItemTypeTrustedVaultWidgetPromo,
  // Section: SectionIdentifierPasswordCheck
  ItemTypePasswordCheckStatus,
  ItemTypeCheckForProblemsButton,
  // Section: SectionIdentifierSavedPasswords
  ItemTypeHeader,
  ItemTypeSavedPassword,  // This is a repeated item type.
  // Section: SectionIdentifierBlocked
  ItemTypeBlocked,  // This is a repeated item type.
  // Section: SectionIdentifierAddPasswordButton
  ItemTypeAddPasswordButton,
};

// Helper method to determine whether the Password Check cell is tappable or
// not.
bool IsPasswordCheckTappable(PasswordCheckUIState passwordCheckState) {
  switch (passwordCheckState) {
    case PasswordCheckStateUnmutedCompromisedPasswords:
    case PasswordCheckStateReusedPasswords:
    case PasswordCheckStateWeakPasswords:
    case PasswordCheckStateDismissedWarnings:
    case PasswordCheckStateSafe:
      return true;
    case PasswordCheckStateDefault:
    case PasswordCheckStateRunning:
    case PasswordCheckStateDisabled:
    case PasswordCheckStateError:
    case PasswordCheckStateSignedOut:
      return false;
  }
}

// Appends `identifier` at the next consecutive section index in `model` and
// records the index in `appendedSections`.
void AppendSectionToModel(TableViewModel* model,
                          NSMutableIndexSet* appendedSections,
                          PasswordSectionIdentifier identifier) {
  NSInteger sectionIndex = appendedSections.count;
  [model insertSectionWithIdentifier:identifier atIndex:sectionIndex];
  [appendedSections addIndex:sectionIndex];
}

}  // namespace

@interface PasswordManagerViewController () <
    PopoverLabelViewControllerDelegate,
    TableViewIllustratedEmptyViewDelegate>

// Current passwords search term.
@property(nonatomic, copy) NSString* searchTerm;

// The scrim view that covers the table view when search bar is focused with
// empty search term. Tapping on the scrim view will dismiss the search bar.
@property(nonatomic, strong) UIControl* scrimView;

// The loading spinner background which appears when loading passwords.
@property(nonatomic, strong) HomeWaitingView* spinnerView;

// Current state of the Password Check.
@property(nonatomic, assign) PasswordCheckUIState passwordCheckState;

// Number of insecure passwords.
@property(assign) NSInteger insecurePasswordsCount;

// Stores the item which has form attribute's username and site equivalent to
// that of `mostRecentlyUpdatedCred`.
@property(nonatomic, weak) TableViewItem* mostRecentlyUpdatedItem;

// YES, if the user triggered a password check by tapping on the "Check Now"
// button.
@property(nonatomic, assign) BOOL checkWasTriggeredManually;

// Return YES if the search bar should be enabled.
@property(nonatomic, assign) BOOL shouldEnableSearchBar;

// The search controller used in this view. This may be added/removed from the
// navigation controller, but the instance will persist here.
@property(nonatomic, strong) UISearchController* searchController;

// Settings button for the toolbar.
@property(nonatomic, strong) UIBarButtonItem* settingsButtonInToolbar;

// Add button for the toolbar.
@property(nonatomic, strong) UIBarButtonItem* addButtonInToolbar;

// Indicates whether the check button should be shown or not.
@property(nonatomic, assign) BOOL shouldShowCheckButton;

// The header for save passwords switch section.
@property(nonatomic, readonly)
    TableViewLinkHeaderFooterItem* manageAccountLinkItem;

// The item related to the password check status.
@property(nonatomic, readonly) SettingsCheckItem* passwordProblemsItem;

// The button to start password check.
@property(nonatomic, readonly) TableViewTextItem* checkForProblemsItem;

// The button to add a password.
@property(nonatomic, readonly) TableViewTextItem* addPasswordItem;

// The item used to present the Password Manager widget promo.
@property(nonatomic, readonly) InlinePromoItem* widgetPromoItem;

// The item used to present the Trusted Vault widget promo.
@property(nonatomic, readonly) InlinePromoItem* trustedVaultWidgetPromoItem;

// Deleting passwords updates the SavedPasswordsPresenter, resulting in an
// observer callback, which handles general data updates with a `reloadData`.
// Visually, it is better to handle user-initiated changes with more specific
// actions such as inserting or removing items/sections, instead of waiting on a
// data reload. This boolean is used to stop the observer callback from acting
// on user-initiated changes.
@property(nonatomic, readwrite, assign) BOOL deletionInProgress;

@end

@implementation PasswordManagerViewController {
  // Boolean indicating that passwords are being saved in an account if YES,
  // and locally if NO.
  BOOL _savingPasswordsToAccount;
  // The list of the user's blocked sites.
  std::vector<password_manager::CredentialUIEntry> _blockedSites;
  // The list of the user's saved grouped passwords.
  std::vector<password_manager::AffiliatedGroup> _affiliatedGroups;
  // Boolean indicating whether adding new passwords is allowed.
  BOOL _allowsAddPassword;
  // Boolean indicating if password forms have been received for the first time.
  // Used to show a loading indicator while waiting for the store response.
  BOOL _didReceivePasswords;
  // Whether -viewDidAppear was called.
  BOOL _hasViewAppeared;
  // Whether the table view is in search mode. That is, it only has the search
  // bar potentially saved passwords and blocked sites.
  BOOL _tableIsInSearchMode;
  // Whether the favicon metric was already logged.
  BOOL _faviconMetricLogged;
  // Whether the search controller should be set as active when the view is
  // presented.
  BOOL _shouldOpenInSearchMode;
  // Whether or not a search user action was recorded for the current search
  // session.
  BOOL _searchPasswordsUserActionWasRecorded;
  // Whether or not the Password Manager widget promo should be shown.
  BOOL _shouldShowPasswordManagerWidgetPromo;
  // Whether or not the TrustedVault widget promo should be shown.
  BOOL _shouldShowTrustedVaultWidgetPromo;
  // Whether the TrustedVault widget promo impression metric was already
  // recorded.
  BOOL _trustedVaultWidgetPromoImpressionWasRecorded;
  // Stores the most recently created or updated password form.
  std::optional<password_manager::CredentialUIEntry> _mostRecentlyUpdatedCred;
  // Stores an email address of a user.
  std::u16string _userEmail;
  // Localized Password Manager Help Center URL.
  CrURL* _helpCenterURL;
  // Whether the VC is currently reloading data. Used to avoid modifying the
  // content while it is reloading.
  BOOL _isReloadingData;
  // The button to close the password manager.
  UIBarButtonItem* _closeButton;
  // The button for the navigation bar to finish editing passwords.
  UIBarButtonItem* _doneEditingButtonForNavigationBar;
  // The button for the toolbar to finish editing passwords. When the search bar
  // is active, the navigation bar is hidden. That is when this button is needed
  // on the bottom toolbar.
  UIBarButtonItem* _doneEditingButtonForToolbar;
  // The button to start editing passwords.
  UIBarButtonItem* _selectButton;
  // The settings gear button for the navigation bar.
  UIBarButtonItem* _settingsButtonInNavigationBar;
  // The pencil icon button for the bottom toolbar to start editing passwords.
  UIBarButtonItem* _editButtonInToolbar;
  // The "Add password…" button for the bottom toolbar in a non-empty list.
  UIBarButtonItem* _addPasswordButtonInToolbar;
  // The sort button for the bottom toolbar.
  UIBarButtonItem* _sortButtonInToolbar;
  // Whether the add password sheet should be presented once an active search
  // controller finishes dismissing.
  BOOL _showAddPasswordAfterSearchDismissal;
  // Current sort order for saved passwords.
  PasswordSortOrder _sortOrder;
}

@synthesize manageAccountLinkItem = _manageAccountLinkItem;
@synthesize widgetPromoItem = _widgetPromoItem;
@synthesize trustedVaultWidgetPromoItem = _trustedVaultWidgetPromoItem;
@synthesize passwordProblemsItem = _passwordProblemsItem;
@synthesize checkForProblemsItem = _checkForProblemsItem;
@synthesize addPasswordItem = _addPasswordItem;

#pragma mark - Initialization

- (instancetype)initWithShouldOpenInSearchMode:(BOOL)shouldOpenInSearchMode {
  self = [super initWithStyle:ChromeTableViewStyle()];
  if (self) {
    self.shouldDisableDoneButtonOnEdit = YES;
    self.searchTerm = @"";

    // Default behavior: search bar is enabled.
    self.shouldEnableSearchBar = YES;
    _shouldOpenInSearchMode = shouldOpenInSearchMode;
    _sortOrder = PasswordSortOrder::kNameAscending;

    [self updateUIForEditState];
  }
  return self;
}

- (void)setMostRecentlyUpdatedPasswordDetails:
    (const password_manager::CredentialUIEntry&)credential {
  _mostRecentlyUpdatedCred = credential;
}

#pragma mark - UIViewController

- (void)viewDidLoad {
  [super viewDidLoad];

  [self setUpTitle];

  self.tableView.allowsMultipleSelectionDuringEditing = YES;
  self.tableView.accessibilityIdentifier = kPasswordsTableViewID;

  // With no header on first appearance, UITableView adds a 35 points space at
  // the beginning of the table view. This space remains after this table view
  // reloads with headers. Setting a small tableHeaderView avoids this.
  self.tableView.tableHeaderView =
      [[UIView alloc] initWithFrame:CGRectMake(0, 0, 0, CGFLOAT_MIN)];

  // SearchController Configuration.
  // Init the searchController with nil so the results are displayed on the same
  // TableView.
  UISearchController* searchController =
      [[UISearchController alloc] initWithSearchResultsController:nil];
  self.searchController = searchController;
  searchController.obscuresBackgroundDuringPresentation = NO;
  searchController.delegate = self;

  UISearchBar* searchBar = searchController.searchBar;
  searchBar.delegate = self;
  searchBar.backgroundColor = UIColor.clearColor;
  searchBar.accessibilityIdentifier = kPasswordsSearchBarID;

  // UIKit needs to know which controller will be presenting the
  // searchController. If we don't add this trying to dismiss while
  // SearchController is active will fail.
  self.definesPresentationContext = YES;

  // Place the search bar in the navigation bar.
  self.navigationItem.searchController = searchController;
  self.navigationItem.hidesSearchBarWhenScrolling = NO;

  self.scrimView = [[UIControl alloc] init];
  self.scrimView.alpha = 0.0f;
  self.scrimView.backgroundColor = [UIColor colorNamed:kScrimBackgroundColor];
  self.scrimView.translatesAutoresizingMaskIntoConstraints = NO;
  self.scrimView.accessibilityIdentifier = kPasswordsScrimViewID;
  [self.scrimView addTarget:self
                     action:@selector(dismissSearchController:)
           forControlEvents:UIControlEventTouchUpInside];

  [self loadModel];

  if (!_didReceivePasswords) {
    [self showLoadingSpinnerBackground];
  }
}

- (void)viewDidAppear:(BOOL)animated {
  [super viewDidAppear:animated];
  _hasViewAppeared = YES;
  [self maybeFocusSearchBar];
  [self maybeShowLevelUpWalkthroughIPH];
}

- (void)viewWillDisappear:(BOOL)animated {
  [super viewWillDisappear:animated];
  _showAddPasswordAfterSearchDismissal = NO;

  // viewWillDisappear is also called if you drag the sheet down then release
  // without actually closing.
  if (!_faviconMetricLogged) {
    [self logPercentageMetricForFavicons];
    _faviconMetricLogged = YES;
  }
}

- (void)viewWillAppear:(BOOL)animated {
  [super viewWillAppear:animated];
  [self updateUIForEditState];
}

- (void)viewDidDisappear:(BOOL)animated {
  [super viewDidDisappear:animated];

  // Dismiss the search bar if presented; otherwise UIKit may retain it and
  // cause a memory leak. If this dismissal happens before viewWillDisappear
  // (e.g., settingsWillBeDismissed) an internal UIKit crash occurs. See also:
  // crbug.com/947417, crbug.com/1350625. Dismissing in viewDidDisappear to make
  // sure that it happens when the view is well and truly gone.
  if (self.navigationItem.searchController.active == YES) {
    self.navigationItem.searchController.active = NO;
  }
}

- (void)didMoveToParentViewController:(UIViewController*)parent {
  [super didMoveToParentViewController:parent];
  if (!parent) {
    [self.presentationDelegate PasswordManagerViewControllerDismissed];
  }
}

- (void)setEditing:(BOOL)editing animated:(BOOL)animated {
  BOOL viewWasInEditMode = self.editing;
  [super setEditing:editing animated:animated];

  if (editing) {
    _showAddPasswordAfterSearchDismissal = NO;
  }

  // The UI needs to be updated only when we are switching between editing
  // states (i.e. no-edit -> edit and edit -> no-edit). Updating the UI using
  // batchUpdate (or equivalent) when the view is already in edit mode, causes
  // the view to forcibly exit edit mode.
  if (viewWasInEditMode == editing) {
    return;
  }

  // Re-enable the search bar whenever exiting edit mode (including
  // programmatic exits when deleting the last credential). Keep
  // `shouldEnableSearchBar` so swipe-to-delete during search (which skips
  // `-editButtonPressed`) does not disable the search bar (crbug.com/1300850).
  if (!editing) {
    self.shouldEnableSearchBar = YES;
  }
  [self setSearchBarEnabled:self.shouldEnableSearchBar];
  [self setWidgetPromoItemEnabled:!editing];
  [self setTrustedVaultWidgetPromoItemEnabled:!editing];
  PasswordCheckUIState passwordCheckState = self.passwordCheckState;
  [self updatePasswordCheckButtonWithState:passwordCheckState];
  [self updatePasswordCheckStatusLabelWithState:passwordCheckState];
  if (!password_manager::features::IsPasswordManagerSortAndFilterEnabled()) {
    [self setAddPasswordButtonEnabled:!editing];
  }
  if ([self.navigationController.topViewController
          isKindOfClass:[PasswordManagerViewController class]]) {
    [self updateUIForEditState];
  }
  [self reconfigurePasswordCheckSectionCellsWithState:passwordCheckState];
}

- (BOOL)hasPasswords {
  return !_affiliatedGroups.empty();
}

- (void)viewWillLayoutSubviews {
  [super viewWillLayoutSubviews];
  [self updateWidgetPromoCellLayoutIfNeeded];
}

- (void)viewDidLayoutSubviews {
  [super viewDidLayoutSubviews];
  if ([self.scrimView isDescendantOfView:self.view]) {
    [self.view bringSubviewToFront:self.scrimView];
  }
}

- (void)deleteItemAtIndexPathsForTesting:(NSArray<NSIndexPath*>*)indexPaths {
  [self deleteItemAtIndexPaths:indexPaths];
}

- (NSIndexPath*)indexPathForLevelUpWalkthrough {
  if ([self.tableViewModel hasItemForItemType:ItemTypePasswordCheckStatus
                            sectionIdentifier:SectionIdentifierPasswordCheck]) {
    return [self.tableViewModel
        indexPathForItemType:ItemTypePasswordCheckStatus
           sectionIdentifier:SectionIdentifierPasswordCheck];
  }
  return nil;
}

#pragma mark - SettingsRootTableViewController

- (void)loadModel {
  [super loadModel];

  if (!_didReceivePasswords) {
    return;
  }

  [self showOrHideEmptyView];

  // If we don't have data or settings to show, add an empty state, then
  // stop so that we don't add anything that overlaps the illustrated
  // background.
  if ([self shouldShowEmptyStateView]) {
    return;
  }

  TableViewModel* model = self.tableViewModel;

  // Don't show sections hidden when search controller is displayed.
  if (!_tableIsInSearchMode) {
    [self insertUpperSectionsInModel];
  }

  // Saved passwords.
  if ([self hasPasswords]) {
    [model addSectionWithIdentifier:SectionIdentifierSavedPasswords];
    TableViewTextHeaderFooterItem* headerItem =
        [[TableViewTextHeaderFooterItem alloc] initWithType:ItemTypeHeader];
    headerItem.text = l10n_util::GetNSString(
        IDS_IOS_SETTINGS_PASSWORDS_PASSKEYS_SAVED_HEADING);
    [model setHeader:headerItem
        forSectionWithIdentifier:SectionIdentifierSavedPasswords];
  }

  // Blocked passwords.
  if (!_blockedSites.empty()) {
    [model addSectionWithIdentifier:SectionIdentifierBlocked];
    TableViewTextHeaderFooterItem* headerItem =
        [[TableViewTextHeaderFooterItem alloc] initWithType:ItemTypeHeader];
    headerItem.text =
        l10n_util::GetNSString(IDS_IOS_SETTINGS_PASSWORDS_EXCEPTIONS_HEADING);
    [model setHeader:headerItem
        forSectionWithIdentifier:SectionIdentifierBlocked];
  }

  [self filterItems:self.searchTerm];
}

- (void)reloadData {
  _isReloadingData = YES;
  [super reloadData];
  _isReloadingData = NO;
}

// Returns YES if the array of index path contains a saved password. This is to
// determine if we need to show the user the alert dialog.
- (BOOL)indexPathsContainsSavedPassword:(NSArray<NSIndexPath*>*)indexPaths {
  for (NSIndexPath* indexPath : indexPaths) {
    if ([self.tableViewModel itemTypeForIndexPath:indexPath] ==
        ItemTypeSavedPassword) {
      return YES;
    }
  }
  return NO;
}

- (void)deleteItems:(NSArray<NSIndexPath*>*)indexPaths {
  // Only show the user the alert dialog if the index path array contain at
  // least one saved password.
  if ([self indexPathsContainsSavedPassword:indexPaths]) {
    // Show password delete dialog before deleting the passwords.
    NSMutableArray<NSString*>* origins = [[NSMutableArray alloc] init];
    for (NSIndexPath* indexPath : indexPaths) {
      NSInteger itemType = [self.tableViewModel itemTypeForIndexPath:indexPath];
      if (itemType == ItemTypeSavedPassword) {
        password_manager::AffiliatedGroup affiliatedGroup =
            base::apple::ObjCCastStrict<AffiliatedGroupTableViewItem>(
                [self.tableViewModel itemAtIndexPath:indexPath])
                .affiliatedGroup;
        [origins addObject:base::SysUTF8ToNSString(
                               affiliatedGroup.GetDisplayName())];
      }
    }
    [self.handler
        showPasswordDeleteDialogWithOrigins:origins
                                 completion:^{
                                   [self deleteItemAtIndexPaths:indexPaths];
                                 }];
  } else {
    // Do not call super as this also deletes the section if it is empty.
    [self deleteItemAtIndexPaths:indexPaths];
  }
}

- (BOOL)editButtonEnabled {
  return [self hasPasswords] || !_blockedSites.empty();
}

- (BOOL)shouldHideToolbar {
  return NO;
}

- (BOOL)shouldShowEditDoneButton {
  // The "Done" button in the navigation bar closes the sheet.
  return NO;
}

- (void)updateUIForEditState {
  [self.navigationController setToolbarHidden:[self shouldHideToolbar]
                                     animated:YES];

  BOOL isEditing = self.tableView.editing;
  UINavigationItem* navigationItem = self.navigationItem;
  if (password_manager::features::IsPasswordManagerSortAndFilterEnabled()) {
    if (isEditing || [self shouldShowEmptyStateView]) {
      navigationItem.leftBarButtonItem = nil;
      navigationItem.leftItemsSupplementBackButton = NO;
    } else {
      navigationItem.leftItemsSupplementBackButton = YES;
      navigationItem.leftBarButtonItem = [self settingsButtonInNavigationBar];
    }
  }

  navigationItem.rightBarButtonItem =
      isEditing ? [self doneEditingButtonForNavigationBar] : [self closeButton];
  [self updatedToolbarForEditState];
}

// Updates the toolbar based on the current edit state.
- (void)updatedToolbarForEditState {
  if (self.tableView.editing) {
    NSArray<UIBarButtonItem*>* toolbarItems =
        _tableIsInSearchMode
            ? @[
                self.deleteButton,
                [UIBarButtonItem flexibleSpaceItem],
                [self doneEditingButtonForToolbar],
              ]
            : @[
                [UIBarButtonItem flexibleSpaceItem],
                self.deleteButton,
                [UIBarButtonItem flexibleSpaceItem],
              ];
    [self setToolbarItems:toolbarItems animated:YES];
    return;
  }

  if ([self shouldShowEmptyStateView]) {
    [self setToolbarItems:@[
      self.settingsButtonInToolbar,
      [UIBarButtonItem flexibleSpaceItem],
      self.addButtonInToolbar,
    ]
                 animated:YES];
    return;
  }

  if (password_manager::features::IsPasswordManagerSortAndFilterEnabled()) {
    NSMutableArray<UIBarButtonItem*>* toolbarItems = [NSMutableArray
        arrayWithObjects:[self editButtonInToolbar],
                         [UIBarButtonItem flexibleSpaceItem], nil];
    if (_allowsAddPassword) {
      [toolbarItems addObject:[self addPasswordButtonInToolbar]];
      [toolbarItems addObject:[UIBarButtonItem flexibleSpaceItem]];
    }
    if ([self hasDisplayedSavedPasswords]) {
      [toolbarItems addObject:[self sortButtonInToolbar]];
    }
    [self setToolbarItems:toolbarItems animated:YES];
    return;
  }

  [self setToolbarItems:@[
    self.settingsButtonInToolbar,
    [UIBarButtonItem flexibleSpaceItem],
    [self selectButton],
  ]
               animated:YES];
}

- (void)editButtonPressed {
  // Disable search bar if the user is bulk editing (edit mode). (Reverse logic
  // because parent method -editButtonPressed is calling setEditing to change
  // the state).
  self.shouldEnableSearchBar = self.tableView.editing;
  self.deleteButton.enabled = NO;
  [super editButtonPressed];
}

#pragma mark - SettingsControllerProtocol

- (void)reportDismissalUserAction {
  base::RecordAction(base::UserMetricsAction("MobilePasswordsSettingsClose"));
}

- (void)reportBackUserAction {
  base::RecordAction(base::UserMetricsAction("MobilePasswordsSettingsBack"));
}

#pragma mark - Items
- (TableViewLinkHeaderFooterItem*)manageAccountLinkItem {
  if (_manageAccountLinkItem) {
    return _manageAccountLinkItem;
  }

  _manageAccountLinkItem =
      [[TableViewLinkHeaderFooterItem alloc] initWithType:ItemTypeLinkHeader];
  [self populateManageAccountLinkItemContent];
  return _manageAccountLinkItem;
}

- (InlinePromoItem*)widgetPromoItem {
  if (_widgetPromoItem) {
    return _widgetPromoItem;
  }

  _widgetPromoItem = [[InlinePromoItem alloc] initWithType:ItemTypeWidgetPromo];
  _widgetPromoItem.promoImage = [UIImage imageNamed:WidgetPromoImageName()];
  _widgetPromoItem.promoText =
      l10n_util::GetNSString(IDS_IOS_PASSWORD_MANAGER_WIDGET_PROMO_TEXT);
  _widgetPromoItem.moreInfoButtonTitle = l10n_util::GetNSString(
      IDS_IOS_PASSWORD_MANAGER_WIDGET_PROMO_BUTTON_TITLE);
  _widgetPromoItem.shouldHaveWideLayout =
      [self shouldWidgetPromoCellHaveWideLayout];
  _widgetPromoItem.accessibilityIdentifier = kWidgetPromoID;
  return _widgetPromoItem;
}

// Creates a promo widget with recommendation to retrieve a Trusted Vault key.
- (InlinePromoItem*)trustedVaultWidgetPromoItem {
  if (_trustedVaultWidgetPromoItem) {
    return _trustedVaultWidgetPromoItem;
  }

  _trustedVaultWidgetPromoItem =
      [[InlinePromoItem alloc] initWithType:ItemTypeTrustedVaultWidgetPromo];
  _trustedVaultWidgetPromoItem.shouldShowCloseButton = NO;
  _trustedVaultWidgetPromoItem.shouldDisplayBadge = NO;
  _trustedVaultWidgetPromoItem.promoImage =
      [UIImage imageNamed:kPasswordManagerTrustedVaultWidgetPromoImage];
  _trustedVaultWidgetPromoItem.promoText = l10n_util::GetNSStringF(
      IDS_IOS_IDENTITY_ERROR_INFOBAR_KEEP_USING_PASSWORDS_MESSAGE_WITH_EMAIL,
      _userEmail);
  _trustedVaultWidgetPromoItem.moreInfoButtonTitle = l10n_util::GetNSString(
      IDS_IOS_IDENTITY_ERROR_INFOBAR_VERIFY_ITS_YOU_TITLE);
  _trustedVaultWidgetPromoItem.shouldHaveWideLayout =
      [self shouldWidgetPromoCellHaveWideLayout];
  _trustedVaultWidgetPromoItem.accessibilityIdentifier =
      kWidgetTrustedVaultPromoID;
  return _trustedVaultWidgetPromoItem;
}

- (SettingsCheckItem*)passwordProblemsItem {
  if (_passwordProblemsItem) {
    return _passwordProblemsItem;
  }

  _passwordProblemsItem =
      [[SettingsCheckItem alloc] initWithType:ItemTypePasswordCheckStatus];
  _passwordProblemsItem.enabled = NO;
  _passwordProblemsItem.text = l10n_util::GetNSString(IDS_IOS_PASSWORD_CHECKUP);
  _passwordProblemsItem.detailText =
      l10n_util::GetNSString(IDS_IOS_PASSWORD_CHECKUP_DESCRIPTION);
  _passwordProblemsItem.accessibilityTraits = UIAccessibilityTraitHeader;
  _passwordProblemsItem.infoButtonTarget = self;
  _passwordProblemsItem.infoButtonSelector =
      @selector(didTapPasswordCheckInfoButton:);
  return _passwordProblemsItem;
}

- (TableViewTextItem*)checkForProblemsItem {
  if (_checkForProblemsItem) {
    return _checkForProblemsItem;
  }

  _checkForProblemsItem =
      [[TableViewTextItem alloc] initWithType:ItemTypeCheckForProblemsButton];
  _checkForProblemsItem.text =
      l10n_util::GetNSString(IDS_IOS_CHECK_PASSWORDS_NOW_BUTTON);
  _checkForProblemsItem.textColor = [UIColor colorNamed:kTextSecondaryColor];
  _checkForProblemsItem.accessibilityTraits = UIAccessibilityTraitButton;
  return _checkForProblemsItem;
}

- (TableViewTextItem*)addPasswordItem {
  if (_addPasswordItem) {
    return _addPasswordItem;
  }

  _addPasswordItem =
      [[TableViewTextItem alloc] initWithType:ItemTypeAddPasswordButton];
  _addPasswordItem.text = l10n_util::GetNSString(IDS_IOS_ADD_PASSWORD);
  _addPasswordItem.accessibilityIdentifier = kAddPasswordButtonID;
  _addPasswordItem.accessibilityTraits = UIAccessibilityTraitButton;
  _addPasswordItem.textColor = [UIColor colorNamed:kBlueColor];
  return _addPasswordItem;
}

- (AffiliatedGroupTableViewItem*)savedFormItemForAffiliatedGroup:
    (const password_manager::AffiliatedGroup&)affiliatedGroup {
  AffiliatedGroupTableViewItem* passwordItem =
      [[AffiliatedGroupTableViewItem alloc] initWithType:ItemTypeSavedPassword];
  passwordItem.affiliatedGroup = affiliatedGroup;
  passwordItem.showLocalOnlyIcon =
      [self.delegate shouldShowLocalOnlyIconForGroup:affiliatedGroup];
  passwordItem.accessibilityTraits |= UIAccessibilityTraitButton;
  passwordItem.accessoryType = UITableViewCellAccessoryDisclosureIndicator;

  if (_mostRecentlyUpdatedCred) {
    // Find the affiliated group item with a credential on the same sign-on
    // realm as the most recently updated credential.
    auto groupCreds = affiliatedGroup.GetCredentials();
    auto mostRecentlyUpdatedCred = *_mostRecentlyUpdatedCred;
    auto pred = [&mostRecentlyUpdatedCred](
                    const password_manager::CredentialUIEntry& entry) {
      return mostRecentlyUpdatedCred.GetFirstSignonRealm() ==
             entry.GetFirstSignonRealm();
    };
    if (auto it = std::find_if(groupCreds.begin(), groupCreds.end(), pred);
        it != groupCreds.end()) {
      self.mostRecentlyUpdatedItem = passwordItem;
      _mostRecentlyUpdatedCred = std::nullopt;
    }
  }
  return passwordItem;
}

- (BlockedSiteTableViewItem*)blockedSiteItem:
    (const password_manager::CredentialUIEntry&)credential {
  BlockedSiteTableViewItem* passwordItem =
      [[BlockedSiteTableViewItem alloc] initWithType:ItemTypeBlocked];
  passwordItem.credential = credential;
  passwordItem.accessibilityTraits |= UIAccessibilityTraitButton;
  passwordItem.accessoryType = UITableViewCellAccessoryDisclosureIndicator;
  return passwordItem;
}

#pragma mark - PopoverLabelViewControllerDelegate

- (void)didTapLinkURL:(NSURL*)URL {
  [self view:nil didTapLinkURL:[[CrURL alloc] initWithNSURL:URL]];
}

#pragma mark - Actions

// Called when user tapped on the information button of the password check
// item. Shows popover with detailed description of an error.
- (void)didTapPasswordCheckInfoButton:(UIButton*)buttonView {
  NSAttributedString* info = [self.delegate passwordCheckErrorInfo];
  // If no info returned by mediator handle this tap as tap on a cell.
  if (!info) {
    [self showPasswordCheckupPage];
    return;
  }

  PopoverLabelViewController* errorInfoPopover =
      [[PopoverLabelViewController alloc] initWithPrimaryAttributedString:info
                                                secondaryAttributedString:nil];
  errorInfoPopover.delegate = self;

  errorInfoPopover.popoverPresentationController.sourceView = buttonView;
  errorInfoPopover.popoverPresentationController.sourceRect = buttonView.bounds;
  errorInfoPopover.popoverPresentationController.permittedArrowDirections =
      UIPopoverArrowDirectionAny;
  [self presentViewController:errorInfoPopover animated:YES completion:nil];
}

- (void)didTapWidgetPromoCloseButton {
  [self clearSectionWithIdentifier:SectionIdentifierWidgetPromo
                  withRowAnimation:UITableViewRowAnimationFade];
  [self.delegate notifyFETOfPasswordManagerWidgetPromoDismissal];
}

- (void)didTapWidgetPromoMoreInfoButton {
  [self.presentationDelegate showPasswordManagerWidgetPromoInstructions];
}

- (void)didTapTrustedVaultWidgetKeyRetrievalButton {
  // Note: There could be multiple reports of the `kActedUpon` event per a
  // single `kDisplayed` event.
  UmaHistogramEnumeration(
      kPasswordManagerPromoWithTrustedVaultKeyRetrievalActionHistogram,
      PasswordManagerPromoWithTrustedVaultKeyRetrievalAction::kActedUpon);
  [self.presentationDelegate
          performReauthenticationForRetrievingTrustedVaultKey];
}

#pragma mark - PasswordsConsumer

- (void)setPasswordCheckUIState:(PasswordCheckUIState)state
         insecurePasswordsCount:(NSInteger)insecureCount {
  self.insecurePasswordsCount = insecureCount;
  // Update password check status and check button with new state.
  [self updatePasswordCheckButtonWithState:state];
  [self updatePasswordCheckStatusLabelWithState:state];

  // During searching Password Check section is hidden so cells should not be
  // reconfigured.
  if (_tableIsInSearchMode) {
    _passwordCheckState = state;
    return;
  }

  [self reconfigurePasswordCheckSectionCellsWithState:state];

  _passwordCheckState = state;
  [self maybeShowLevelUpWalkthroughIPH];
}

- (void)setSavingPasswordsToAccount:(BOOL)savingPasswordsToAccount {
  if (_savingPasswordsToAccount == savingPasswordsToAccount) {
    return;
  }
  _savingPasswordsToAccount = savingPasswordsToAccount;
  // No need to update the UI before the view is loaded, as loading the view
  // triggers a data reload.
  if (!self.viewLoaded) {
    return;
  }
  [self populateManageAccountLinkItemContent];

  // Only the manage account header depends on `_savingPasswordsToAccount`. If
  // its section isn't shown, the updated item is used once it's added.
  const PasswordSectionIdentifier sectionIdentifier =
      SectionIdentifierManageAccountHeader;
  TableViewModel* model = self.tableViewModel;
  if (![model hasSectionForSectionIdentifier:sectionIdentifier]) {
    return;
  }
  NSInteger section = [model sectionForSectionIdentifier:sectionIdentifier];
  [self.tableView reloadSections:[NSIndexSet indexSetWithIndex:section]
                withRowAnimation:UITableViewRowAnimationNone];
}

- (void)setAllowsAddPassword:(BOOL)allowsAddPassword {
  if (_allowsAddPassword == allowsAddPassword) {
    return;
  }
  _allowsAddPassword = allowsAddPassword;
  if (!allowsAddPassword) {
    _showAddPasswordAfterSearchDismissal = NO;
  }

  // Update the "Add password…" control once the view is loaded. Before
  // passwords have been received, `-viewWillAppear:` and `-didHideSpinner`
  // configure both the navigation bar and toolbar via `-updateUIForEditState`.
  if (self.viewLoaded) {
    if (password_manager::features::IsPasswordManagerSortAndFilterEnabled()) {
      if (_didReceivePasswords) {
        [self updatedToolbarForEditState];
      }
    } else {
      [self reloadData];
    }
  }
}

- (void)setAffiliatedGroups:
            (const std::vector<password_manager::AffiliatedGroup>&)
                affiliatedGroups
               blockedSites:
                   (const std::vector<password_manager::CredentialUIEntry>&)
                       blockedSites {
  if (self.deletionInProgress) {
    return;
  }

  if (!_didReceivePasswords) {
    _blockedSites = blockedSites;
    _affiliatedGroups = affiliatedGroups;
    [self hideLoadingSpinnerBackground];
  } else {
    if (_affiliatedGroups == affiliatedGroups &&
        _blockedSites == blockedSites) {
      return;
    }

    _blockedSites = blockedSites;
    _affiliatedGroups = affiliatedGroups;

    [self updatePasswordManagerUI];
  }
}

- (void)updatePasswordManagerUI {
  if ([self shouldShowEmptyStateView]) {
    // Force UI update, as setting table view's editing state to disabled might
    // not update the UI.
    [self updateUIForEditState];
    [self setEditing:NO animated:YES];
    [self reloadData];
    return;
  }

  // Update the UI for the edit state to make sure it reflects the content in
  // the table as the content may have changed since the view controller was
  // created.
  if ([self.navigationController.topViewController
          isKindOfClass:[PasswordManagerViewController class]]) {
    [self updateUIForEditState];
  }

  TableViewModel* model = self.tableViewModel;
  NSMutableIndexSet* sectionIdentifiersToUpdate = [NSMutableIndexSet indexSet];

  // Hold in reverse order of section indexes (bottom up of section
  // displayed). If we don't we'll cause a crash.
  std::vector<PasswordSectionIdentifier> sections = {
      SectionIdentifierBlocked, SectionIdentifierSavedPasswords};

  for (const auto& section : sections) {
    bool hasSection = [model hasSectionForSectionIdentifier:section];
    bool needsSection = section == SectionIdentifierBlocked
                            ? !_blockedSites.empty()
                            : [self hasPasswords];

    // If section exists but it shouldn't - gracefully remove it with
    // animation.
    if (!needsSection && hasSection) {
      [self clearSectionWithIdentifier:section
                      withRowAnimation:UITableViewRowAnimationAutomatic];
    }
    // If section exists and it should - reload it.
    else if (needsSection && hasSection) {
      [sectionIdentifiersToUpdate addIndex:section];
    }
    // If section doesn't exist but it should - add it.
    else if (needsSection && !hasSection) {
      // This is very rare condition, in this case just reload all data and
      // update the toolbar UI.
      //  We want to update the toolbar only if the current view is the Password
      //  Manager.
      if ([self.navigationController.topViewController
              isKindOfClass:[PasswordManagerViewController class]]) {
        [self updateUIForEditState];
      }
      [self reloadData];
      return;
    }
  }

  // After deleting any sections, calculate the indices of sections to be
  // updated. Doing this before deleting sections will lead to incorrect indices
  // and possible crashes.
  NSMutableIndexSet* sectionsToUpdate = [NSMutableIndexSet indexSet];
  [sectionIdentifiersToUpdate
      enumerateIndexesUsingBlock:^(NSUInteger sectionIdentifier, BOOL* stop) {
        [sectionsToUpdate
            addIndex:[model sectionForSectionIdentifier:sectionIdentifier]];
      }];

  // Reload items in sections.
  if (sectionsToUpdate.count > 0) {
    [self filterItems:self.searchTerm];
    [self.tableView reloadSections:sectionsToUpdate
                  withRowAnimation:UITableViewRowAnimationAutomatic];
    [self scrollToLastUpdatedItem];
  } else if (_affiliatedGroups.empty() && _blockedSites.empty()) {
    [self setEditing:NO animated:YES];
  }
  [self maybeShowLevelUpWalkthroughIPH];
}

- (void)setShouldShowPasswordManagerWidgetPromo:
    (BOOL)shouldShowPasswordManagerWidgetPromo {
  if (_shouldShowPasswordManagerWidgetPromo ==
      shouldShowPasswordManagerWidgetPromo) {
    return;
  }
  _shouldShowPasswordManagerWidgetPromo = shouldShowPasswordManagerWidgetPromo;

  // Reload data to display the promo. No need to reload before the view is
  // loaded, as loading the view triggers a data reload.
  if (self.viewLoaded) {
    [self reloadData];
  }
}

- (void)setUserEmail:(const std::u16string&)userEmail {
  _userEmail = userEmail;
}

- (void)setShouldShowTrustedVaultWidgetPromo:
    (BOOL)shouldShowTrustedVaultWidgetPromo {
  if (_shouldShowTrustedVaultWidgetPromo == shouldShowTrustedVaultWidgetPromo) {
    return;
  }
  _shouldShowTrustedVaultWidgetPromo = shouldShowTrustedVaultWidgetPromo;

  // Reload data to display the promo. No need to reload before the view is
  // loaded, as loading the view triggers a data reload.
  if (self.viewLoaded) {
    [self reloadData];
  }
}

- (void)setHelpCenterURL:(CrURL*)helpCenterURL {
  if (_helpCenterURL == helpCenterURL ||
      [_helpCenterURL isEqual:helpCenterURL]) {
    return;
  }
  _helpCenterURL = helpCenterURL;
  [self populateManageAccountLinkItemContent];
}

#pragma mark - UISearchControllerDelegate

- (void)willPresentSearchController:(UISearchController*)searchController {
  [self showScrim];
  // Remove save passwords switch section, password check section and
  // on device encryption.

  _tableIsInSearchMode = YES;
  [self
      performBatchTableViewUpdates:^{
        // Sections must be removed from bottom to top, otherwise it crashes
        [self clearSectionWithIdentifier:SectionIdentifierAddPasswordButton
                        withRowAnimation:UITableViewRowAnimationFade];

        [self clearSectionWithIdentifier:SectionIdentifierPasswordCheck
                        withRowAnimation:UITableViewRowAnimationFade];

        [self clearSectionWithIdentifier:SectionIdentifierWidgetPromo
                        withRowAnimation:UITableViewRowAnimationFade];

        [self
            clearSectionWithIdentifier:SectionIdentifierTrustedVaultWidgetPromo
                      withRowAnimation:UITableViewRowAnimationFade];

        [self clearSectionWithIdentifier:SectionIdentifierManageAccountHeader
                        withRowAnimation:UITableViewRowAnimationFade];
      }
                        completion:nil];
}

- (void)willDismissSearchController:(UISearchController*)searchController {
  _searchPasswordsUserActionWasRecorded = false;

  // No need to restore UI if the Password Manager is being dismissed or if a
  // previous call to `willDismissSearchController` already restored the UI.
  if (self.navigationController.isBeingDismissed || !_tableIsInSearchMode) {
    return;
  }

  [self hideScrim];
  [self searchForTerm:@""];
  // Recover sections hidden during search mode.
  [self.tableView
      performBatchUpdates:^{
        NSIndexSet* insertedSections = [self insertUpperSectionsInModel];
        [self.tableView insertSections:insertedSections
                      withRowAnimation:UITableViewRowAnimationFade];
        _tableIsInSearchMode = NO;
      }
               completion:nil];
}

- (void)didDismissSearchController:(UISearchController*)searchController {
  if ([self shouldShowEmptyStateView]) {
    UINavigationItem* navigationItem = self.navigationItem;
    if (navigationItem.searchController == searchController) {
      navigationItem.searchController = nil;
    }
  }

  if (!_showAddPasswordAfterSearchDismissal) {
    return;
  }
  _showAddPasswordAfterSearchDismissal = NO;
  UINavigationController* navigationController = self.navigationController;
  if (navigationController.beingDismissed ||
      navigationController.topViewController != self ||
      self.tableView.editing) {
    return;
  }
  [self.handler showAddPasswordSheet];
}

#pragma mark - UISearchBarDelegate

- (void)searchBar:(UISearchBar*)searchBar textDidChange:(NSString*)searchText {
  if (searchText.length == 0 && self.navigationItem.searchController.active) {
    [self showScrim];
  } else {
    [self hideScrim];
  }

  [self searchForTerm:searchText];

  // Only record a search user action once per search session.
  if (!_searchPasswordsUserActionWasRecorded) {
    base::RecordAction(
        base::UserMetricsAction("MobilePasswordManagerSearchPasswords"));
    _searchPasswordsUserActionWasRecorded = YES;
  }
}

#pragma mark - Private methods

// Inserts the upper sections (above saved passwords) into `self.tableViewModel`
// starting at index 0 and returns the inserted section indices.
- (NSIndexSet*)insertUpperSectionsInModel {
  TableViewModel* model = self.tableViewModel;
  NSMutableIndexSet* insertedSections = [NSMutableIndexSet indexSet];

  // Manage account header.
  AppendSectionToModel(model, insertedSections,
                       SectionIdentifierManageAccountHeader);
  [model setHeader:self.manageAccountLinkItem
      forSectionWithIdentifier:SectionIdentifierManageAccountHeader];

  // Trusted Vault widget promo.
  if (_shouldShowTrustedVaultWidgetPromo) {
    AppendSectionToModel(model, insertedSections,
                         SectionIdentifierTrustedVaultWidgetPromo);
    [model addItem:self.trustedVaultWidgetPromoItem
        toSectionWithIdentifier:SectionIdentifierTrustedVaultWidgetPromo];
    [self recordTrustedVaultWidgetPromoImpression];
  }

  // Widget promo.
  if (_shouldShowPasswordManagerWidgetPromo) {
    AppendSectionToModel(model, insertedSections, SectionIdentifierWidgetPromo);
    [model addItem:self.widgetPromoItem
        toSectionWithIdentifier:SectionIdentifierWidgetPromo];
  }

  // Password check.
  AppendSectionToModel(model, insertedSections, SectionIdentifierPasswordCheck);
  // Must run before adding `self.passwordProblemsItem` to `model` so
  // `-reconfigureCellsForItems:` remains a no-op during `performBatchUpdates:`
  // before `self.tableView` inserts the section.
  PasswordCheckUIState passwordCheckState = self.passwordCheckState;
  [self updatePasswordCheckStatusLabelWithState:passwordCheckState];
  [model addItem:self.passwordProblemsItem
      toSectionWithIdentifier:SectionIdentifierPasswordCheck];

  [self updatePasswordCheckButtonWithState:passwordCheckState];
  // Only add check button if the current `PasswordCheckUIState` requires the
  // button to be shown.
  if (self.shouldShowCheckButton) {
    [model addItem:self.checkForProblemsItem
        toSectionWithIdentifier:SectionIdentifierPasswordCheck];
  }

  // Add Password button.
  if (_allowsAddPassword &&
      !password_manager::features::IsPasswordManagerSortAndFilterEnabled()) {
    AppendSectionToModel(model, insertedSections,
                         SectionIdentifierAddPasswordButton);
    [model addItem:self.addPasswordItem
        toSectionWithIdentifier:SectionIdentifierAddPasswordButton];
  }

  return insertedSections;
}

// Attempts to show the Level Up Password Checkup IPH bubble.
- (void)maybeShowLevelUpWalkthroughIPH {
  if (_hasViewAppeared && _didReceivePasswords) {
    [self.view layoutIfNeeded];
    [self.presentationDelegate showLevelUpWalkthroughIPH];
  }
}

// Records the Trusted Vault Widget Promo impression (if it hasn't been recorded
// yet).
- (void)recordTrustedVaultWidgetPromoImpression {
  if (!_trustedVaultWidgetPromoImpressionWasRecorded) {
    UmaHistogramEnumeration(
        kPasswordManagerPromoWithTrustedVaultKeyRetrievalActionHistogram,
        PasswordManagerPromoWithTrustedVaultKeyRetrievalAction::kDisplayed);
    _trustedVaultWidgetPromoImpressionWasRecorded = YES;
  }
}

// Populates the text and urls content of the ManageAccountLinkItem.
- (void)populateManageAccountLinkItemContent {
  if (!_manageAccountLinkItem) {
    return;
  }
  if (_savingPasswordsToAccount) {
    _manageAccountLinkItem.text = l10n_util::GetNSString(
        IDS_IOS_SAVE_PASSWORDS_PASSKEYS_MANAGE_ACCOUNT_HEADER);
    _manageAccountLinkItem.urls = _helpCenterURL ? @[ _helpCenterURL ] : @[];
  } else {
    _manageAccountLinkItem.text =
        l10n_util::GetNSString(IDS_IOS_PASSWORD_MANAGER_HEADER_NOT_SYNCING);
    _manageAccountLinkItem.urls = @[];
  }
}

// Shows loading spinner background view.
- (void)showLoadingSpinnerBackground {
  if (!self.spinnerView) {
    self.spinnerView =
        [[HomeWaitingView alloc] initWithFrame:self.tableView.bounds
                               backgroundColor:UIColor.clearColor];
    [self.spinnerView startWaiting];
  }
  self.navigationItem.searchController.searchBar.userInteractionEnabled = NO;
  self.tableView.backgroundView = self.spinnerView;
}

// Hide the loading spinner if it is showing.
- (void)hideLoadingSpinnerBackground {
  DCHECK(self.spinnerView);
  __weak __typeof(self) weakSelf = self;
  [self.spinnerView stopWaitingWithCompletion:^{
    [UIView animateWithDuration:0.2
        animations:^{
          self.spinnerView.alpha = 0.0;
        }
        completion:^(BOOL finished) {
          [weakSelf didHideSpinner];
        }];
  }];
}

// Called after the loading spinner hiding animation finished. Updates
// `tableViewModel` and then the view hierarchy.
- (void)didHideSpinner {
  // Remove spinner view after animation finished.
  self.navigationItem.searchController.searchBar.userInteractionEnabled = YES;
  self.tableView.backgroundView = nil;
  self.spinnerView = nil;
  // Update model and view hierarchy.
  _didReceivePasswords = YES;
  [self updateUIForEditState];
  [self reloadData];
  [self maybeShowLevelUpWalkthroughIPH];
}

// Dismisses the search controller when there's a touch event on the scrim.
- (void)dismissSearchController:(UIControl*)sender {
  if (self.navigationItem.searchController.active) {
    self.navigationItem.searchController.active = NO;
  }
}

// Shows scrim overlay and hide toolbar.
- (void)showScrim {
  UIView* scrimView = self.scrimView;
  if (scrimView.alpha >= 1.0f) {
    return;
  }
  scrimView.alpha = 0.0f;
  [self.tableView addSubview:scrimView];

  UIView* superview = self.tableView.superview;

  // We attach our constraints to the superview because the tableView is
  // a scrollView and it seems that we get an empty frame when attaching to
  // it.
  if (@available(iOS 26, *)) {
    // On iOS 26+, the search bar won't be obscured by the scrim view even when
    // the scrim view's top constraint is aligned with the superview's top,
    // likely due to changes in UIKit's layout system or view hierarchy
    // handling.
    AddSameConstraints(scrimView, superview);
  } else {
    [NSLayoutConstraint activateConstraints:@[
      [scrimView.leadingAnchor constraintEqualToAnchor:superview.leadingAnchor],
      [scrimView.trailingAnchor
          constraintEqualToAnchor:superview.trailingAnchor],
      [scrimView.bottomAnchor constraintEqualToAnchor:superview.bottomAnchor],
      [scrimView.topAnchor
          constraintEqualToAnchor:self.navigationController.navigationBar
                                      .bottomAnchor],
    ]];
  }

  self.tableView.accessibilityElementsHidden = YES;
  self.tableView.scrollEnabled = NO;
  [UIView animateWithDuration:kTableViewNavigationScrimFadeDuration
                   animations:^{
                     scrimView.alpha = 1.0f;
                     [self.view layoutIfNeeded];
                   }];
}

// Hides scrim and restore toolbar.
- (void)hideScrim {
  if (self.scrimView.alpha > 0.0f) {
    [UIView animateWithDuration:kTableViewNavigationScrimFadeDuration
        animations:^{
          self.scrimView.alpha = 0.0f;
        }
        completion:^(BOOL finished) {
          [self.scrimView removeFromSuperview];
          self.tableView.accessibilityElementsHidden = NO;
          self.tableView.scrollEnabled = YES;
        }];
  }
}

- (void)searchForTerm:(NSString*)searchTerm {
  TableViewModel* model = self.tableViewModel;
  const BOOL hadDisplayedSavedPasswords =
      [model hasItemForItemType:ItemTypeSavedPassword
              sectionIdentifier:SectionIdentifierSavedPasswords];
  self.searchTerm = searchTerm;
  [self filterItems:searchTerm];
  if (password_manager::features::IsPasswordManagerSortAndFilterEnabled() &&
      hadDisplayedSavedPasswords !=
          [model hasItemForItemType:ItemTypeSavedPassword
                  sectionIdentifier:SectionIdentifierSavedPasswords]) {
    [self updatedToolbarForEditState];
  }

  NSMutableIndexSet* indexSet = [NSMutableIndexSet indexSet];
  if ([model hasSectionForSectionIdentifier:SectionIdentifierSavedPasswords]) {
    NSInteger passwordSection =
        [model sectionForSectionIdentifier:SectionIdentifierSavedPasswords];
    [indexSet addIndex:passwordSection];
  }
  if ([model hasSectionForSectionIdentifier:SectionIdentifierBlocked]) {
    NSInteger blockedSection =
        [model sectionForSectionIdentifier:SectionIdentifierBlocked];
    [indexSet addIndex:blockedSection];
  }
  if (indexSet.count > 0) {
    BOOL animationsWereEnabled = [UIView areAnimationsEnabled];
    [UIView setAnimationsEnabled:NO];
    [self.tableView reloadSections:indexSet
                  withRowAnimation:UITableViewRowAnimationAutomatic];
    [UIView setAnimationsEnabled:animationsWereEnabled];
  }
}

// Adds filtered list of saved passwords.
- (void)addPasswordsSectionWithSearchTerm:(NSString*)searchTerm {
  const std::string searchTermStr =
      searchTerm.length == 0
          ? std::string()
          : base::ToLowerASCII(base::SysNSStringToUTF8(searchTerm));

  const std::vector<const password_manager::AffiliatedGroup*> affiliatedGroups =
      password_manager::features::IsPasswordManagerSortAndFilterEnabled()
          ? SortAffiliatedGroups(_affiliatedGroups, _sortOrder)
          : base::ToVector(_affiliatedGroups,
                           [](const password_manager::AffiliatedGroup& group) {
                             return &group;
                           });

  for (const password_manager::AffiliatedGroup* group : affiliatedGroups) {
    if (searchTermStr.empty() ||
        password_manager::MatchAffiliatedGroupsForTerm(*group, searchTermStr)) {
      AffiliatedGroupTableViewItem* item =
          [self savedFormItemForAffiliatedGroup:*group];
      [self.tableViewModel addItem:item
           toSectionWithIdentifier:SectionIdentifierSavedPasswords];
    }
  }
}

// Adds filtered list of blocked sites.
- (void)addBlockedSitesSectionWithSearchTerm:(NSString*)searchTerm {
  const std::string searchTermStr =
      searchTerm.length == 0
          ? std::string()
          : base::ToLowerASCII(base::SysNSStringToUTF8(searchTerm));
  for (const auto& credential : _blockedSites) {
    if (searchTermStr.empty() ||
        password_manager::MatchCredentialForTerm(credential, searchTermStr)) {
      BlockedSiteTableViewItem* item = [self blockedSiteItem:credential];
      [self.tableViewModel addItem:item
           toSectionWithIdentifier:SectionIdentifierBlocked];
    }
  }
}

// Rebuilds the filtered list of passwords/blocked based on given
// `searchTerm`.
- (void)filterItems:(NSString*)searchTerm {
  TableViewModel* model = self.tableViewModel;

  if ([self hasPasswords]) {
    [model deleteAllItemsFromSectionWithIdentifier:
               SectionIdentifierSavedPasswords];
    [self addPasswordsSectionWithSearchTerm:searchTerm];
  }

  if (!_blockedSites.empty()) {
    [model deleteAllItemsFromSectionWithIdentifier:SectionIdentifierBlocked];
    [self addBlockedSitesSectionWithSearchTerm:searchTerm];
  }
}

// Updates password check button according to provided state.
- (void)updatePasswordCheckButtonWithState:(PasswordCheckUIState)state {
  self.checkForProblemsItem.text =
      l10n_util::GetNSString(IDS_IOS_CHECK_PASSWORDS_NOW_BUTTON);

  if (self.editing) {
    [self setCheckForProblemsItemEnabled:NO];
    return;
  }

  switch (state) {
    case PasswordCheckStateSafe:
    case PasswordCheckStateUnmutedCompromisedPasswords:
    case PasswordCheckStateReusedPasswords:
    case PasswordCheckStateWeakPasswords:
    case PasswordCheckStateDismissedWarnings:
    case PasswordCheckStateRunning:
      self.shouldShowCheckButton = NO;
      break;
    case PasswordCheckStateDefault:
    case PasswordCheckStateError:
      self.shouldShowCheckButton = YES;
      [self setCheckForProblemsItemEnabled:YES];
      break;
    case PasswordCheckStateSignedOut:
      self.shouldShowCheckButton = YES;
      [self setCheckForProblemsItemEnabled:NO];
      break;
    // Fall through.
    case PasswordCheckStateDisabled:
      self.shouldShowCheckButton = YES;
      [self setCheckForProblemsItemEnabled:NO];
      break;
  }
}

// Updates password check status label according to provided state.
- (void)updatePasswordCheckStatusLabelWithState:(PasswordCheckUIState)state {
  self.passwordProblemsItem.trailingImage = nil;
  self.passwordProblemsItem.trailingImageTintColor = nil;
  self.passwordProblemsItem.enabled = !self.editing;
  self.passwordProblemsItem.indicatorHidden = YES;
  self.passwordProblemsItem.infoButtonHidden = YES;
  self.passwordProblemsItem.accessoryType =
      IsPasswordCheckTappable(state)
          ? UITableViewCellAccessoryDisclosureIndicator
          : UITableViewCellAccessoryNone;
  self.passwordProblemsItem.text =
      l10n_util::GetNSString(IDS_IOS_PASSWORD_CHECKUP);
  self.passwordProblemsItem.detailText =
      l10n_util::GetNSString(IDS_IOS_PASSWORD_CHECKUP_DESCRIPTION);

  switch (state) {
    case PasswordCheckStateRunning: {
      self.passwordProblemsItem.text =
          l10n_util::GetNSString(IDS_IOS_PASSWORD_CHECKUP_ONGOING);
      self.passwordProblemsItem.detailText =
          base::SysUTF16ToNSString(l10n_util::GetPluralStringFUTF16(
              IDS_IOS_PASSWORD_CHECKUP_SITES_AND_APPS_COUNT,
              _affiliatedGroups.size()));
      self.passwordProblemsItem.indicatorHidden = NO;
      break;
    }
    case PasswordCheckStateDisabled: {
      self.passwordProblemsItem.enabled = NO;
      break;
    }
    case PasswordCheckStateUnmutedCompromisedPasswords: {
      self.passwordProblemsItem.detailText =
          base::SysUTF16ToNSString(l10n_util::GetPluralStringFUTF16(
              IDS_IOS_PASSWORD_CHECKUP_COMPROMISED_COUNT,
              self.insecurePasswordsCount));
      self.passwordProblemsItem.warningState = WarningState::kSevereWarning;
      break;
    }
    case PasswordCheckStateReusedPasswords: {
      self.passwordProblemsItem.detailText = l10n_util::GetNSStringF(
          IDS_IOS_PASSWORD_CHECKUP_REUSED_COUNT,
          base::NumberToString16(self.insecurePasswordsCount));
      self.passwordProblemsItem.warningState = WarningState::kWarning;
      break;
    }
    case PasswordCheckStateWeakPasswords: {
      self.passwordProblemsItem.detailText = base::SysUTF16ToNSString(
          l10n_util::GetPluralStringFUTF16(IDS_IOS_PASSWORD_CHECKUP_WEAK_COUNT,
                                           self.insecurePasswordsCount));
      self.passwordProblemsItem.warningState = WarningState::kWarning;
      break;
    }
    case PasswordCheckStateDismissedWarnings: {
      self.passwordProblemsItem.detailText =
          base::SysUTF16ToNSString(l10n_util::GetPluralStringFUTF16(
              IDS_IOS_PASSWORD_CHECKUP_DISMISSED_COUNT,
              self.insecurePasswordsCount));
      self.passwordProblemsItem.warningState = WarningState::kWarning;
      break;
    }
    case PasswordCheckStateSafe: {
      self.passwordProblemsItem.detailText =
          [self.delegate formattedElapsedTimeSinceLastCheck];
      self.passwordProblemsItem.warningState = WarningState::kSafe;
      break;
    }
    case PasswordCheckStateDefault:
      break;
    case PasswordCheckStateError:
    case PasswordCheckStateSignedOut: {
      self.passwordProblemsItem.detailText =
          l10n_util::GetNSString(IDS_IOS_PASSWORD_CHECKUP_ERROR);
      self.passwordProblemsItem.infoButtonHidden = NO;
      break;
    }
  }

  // Notify accessibility to focus on the Password Check Status cell if needed.
  if ([self shouldFocusAccessibilityOnPasswordCheckStatusForState:state]) {
    [self focusAccessibilityOnPasswordCheckStatus];
    self.checkWasTriggeredManually = NO;
  }

  // Apply the changes to the "Password Check" cell.
  [self reconfigureCellsForItems:@[ self.passwordProblemsItem ]];
}

// Enables or disables the `widgetPromoItem`.
- (void)setWidgetPromoItemEnabled:(BOOL)enabled {
  if (self.widgetPromoItem.enabled == enabled) {
    return;
  }

  self.widgetPromoItem.enabled = enabled;
  self.widgetPromoItem.promoImage =
      [UIImage imageNamed:enabled ? WidgetPromoImageName()
                                  : WidgetPromoDisabledImageName()];
  if (!_isReloadingData) {
    [self reconfigureCellsForItems:@[ self.widgetPromoItem ]];
  }
}

// Enables or disables the `trustedVaultWidgetPromoItem`.
- (void)setTrustedVaultWidgetPromoItemEnabled:(BOOL)enabled {
  if (self.trustedVaultWidgetPromoItem.enabled == enabled) {
    return;
  }

  self.trustedVaultWidgetPromoItem.enabled = enabled;
  self.trustedVaultWidgetPromoItem.promoImage = [UIImage
      imageNamed:enabled
                     ? kPasswordManagerTrustedVaultWidgetPromoImage
                     : kPasswordManagerTrustedVaultWidgetPromoDisabledImage];
  if (!_isReloadingData) {
    [self reconfigureCellsForItems:@[ self.trustedVaultWidgetPromoItem ]];
  }
}

// Enables or disables the `checkForProblemsItem` and sets it up accordingly.
- (void)setCheckForProblemsItemEnabled:(BOOL)enabled {
  self.checkForProblemsItem.enabled = enabled;
  if (enabled) {
    self.checkForProblemsItem.textColor = [UIColor colorNamed:kBlueColor];
    self.checkForProblemsItem.accessibilityTraits &=
        ~UIAccessibilityTraitNotEnabled;
  } else {
    self.checkForProblemsItem.textColor =
        [UIColor colorNamed:kTextSecondaryColor];
    self.checkForProblemsItem.accessibilityTraits |=
        UIAccessibilityTraitNotEnabled;
  }
}

- (void)setAddPasswordButtonEnabled:(BOOL)enabled {
  if (enabled) {
    self.addPasswordItem.textColor = [UIColor colorNamed:kBlueColor];
    self.addPasswordItem.accessibilityTraits &= ~UIAccessibilityTraitNotEnabled;
  } else {
    self.addPasswordItem.textColor = [UIColor colorNamed:kTextSecondaryColor];
    self.addPasswordItem.accessibilityTraits |= UIAccessibilityTraitNotEnabled;
  }
  if (!_isReloadingData) {
    [self reconfigureCellsForItems:@[ self.addPasswordItem ]];
  }
}

// Removes the given section if it exists.
- (void)clearSectionWithIdentifier:(NSInteger)sectionIdentifier
                  withRowAnimation:(UITableViewRowAnimation)animation {
  TableViewModel* model = self.tableViewModel;
  if ([model hasSectionForSectionIdentifier:sectionIdentifier]) {
    NSInteger section = [model sectionForSectionIdentifier:sectionIdentifier];
    [model removeSectionWithIdentifier:sectionIdentifier];
    [[self tableView] deleteSections:[NSIndexSet indexSetWithIndex:section]
                    withRowAnimation:animation];
  }
}

- (void)deleteItemAtIndexPaths:(NSArray<NSIndexPath*>*)indexPaths {
  self.deletionInProgress = YES;

  std::vector<password_manager::CredentialUIEntry> credentialsToDelete;
  for (NSIndexPath* indexPath in indexPaths) {
    // Only form items are editable.
    NSInteger itemType = [self.tableViewModel itemTypeForIndexPath:indexPath];
    TableViewItem* item = [self.tableViewModel itemAtIndexPath:indexPath];

    // Remove affiliated group.
    if (itemType == ItemTypeSavedPassword) {
      password_manager::AffiliatedGroup affiliatedGroup =
          base::apple::ObjCCastStrict<AffiliatedGroupTableViewItem>(item)
              .affiliatedGroup;

      // Remove from local cache.
      auto iterator = std::ranges::find(_affiliatedGroups, affiliatedGroup);
      if (iterator != _affiliatedGroups.end()) {
        _affiliatedGroups.erase(iterator);
      }

      // Add to the credentials to delete vector to remove from store.
      credentialsToDelete.insert(credentialsToDelete.end(),
                                 affiliatedGroup.GetCredentials().begin(),
                                 affiliatedGroup.GetCredentials().end());
    } else if (itemType == ItemTypeBlocked) {
      password_manager::CredentialUIEntry credential =
          base::apple::ObjCCastStrict<BlockedSiteTableViewItem>(item)
              .credential;

      auto removeCredential =
          [](std::vector<password_manager::CredentialUIEntry>& credentials,
             const password_manager::CredentialUIEntry& credential) {
            auto iterator = std::ranges::find(credentials, credential);
            if (iterator != credentials.end()) {
              credentials.erase(iterator);
            }
          };
      removeCredential(_blockedSites, credential);
      credentialsToDelete.push_back(std::move(credential));
    }
  }

  // Remove empty sections.
  __weak PasswordManagerViewController* weakSelf = self;
  [self.tableView
      performBatchUpdates:^{
        PasswordManagerViewController* strongSelf = weakSelf;
        if (!strongSelf) {
          return;
        }

        [strongSelf removeFromModelItemAtIndexPaths:indexPaths];
        [strongSelf.tableView
            deleteRowsAtIndexPaths:indexPaths
                  withRowAnimation:UITableViewRowAnimationAutomatic];

        // Delete in reverse order of section indexes (bottom up of section
        // displayed), so that indexes in model matches those in the view.  if
        // we don't we'll cause a crash.
        if (strongSelf->_blockedSites.empty()) {
          [strongSelf
              clearSectionWithIdentifier:SectionIdentifierBlocked
                        withRowAnimation:UITableViewRowAnimationAutomatic];
        }
        if (![strongSelf hasPasswords]) {
          [strongSelf
              clearSectionWithIdentifier:SectionIdentifierSavedPasswords
                        withRowAnimation:UITableViewRowAnimationAutomatic];
        }
      }
      completion:^(BOOL finished) {
        PasswordManagerViewController* strongSelf = weakSelf;
        if (!strongSelf) {
          return;
        }
        // If both lists are empty, exit editing mode.
        if (![strongSelf hasPasswords] && strongSelf->_blockedSites.empty()) {
          [strongSelf setEditing:NO animated:YES];
          // An illustrated empty state is required, so reload the whole model.
          [strongSelf reloadData];
        }
        [strongSelf updateUIForEditState];
        strongSelf.deletionInProgress = NO;
      }];
  [self.delegate deleteCredentials:credentialsToDelete];
}

// Notifies the handler to show the Password Checkup homepage if the state of
// the Password Check cell allows it.
- (void)showPasswordCheckupPage {
  if (!IsPasswordCheckTappable(self.passwordCheckState)) {
    return;
  }
  base::RecordAction(
      base::UserMetricsAction("MobilePasswordManagerOpenPasswordCheckup"));
  [self.handler showPasswordCheckup];
}

// Scrolls the password lists such that most recently updated
// SavedFormContentItem is in the top of the screen.
- (void)scrollToLastUpdatedItem {
  if (self.mostRecentlyUpdatedItem) {
    NSIndexPath* indexPath =
        [self.tableViewModel indexPathForItem:self.mostRecentlyUpdatedItem];
    [self.tableView scrollToRowAtIndexPath:indexPath
                          atScrollPosition:UITableViewScrollPositionTop
                                  animated:NO];
    self.mostRecentlyUpdatedItem = nil;
  }
}

// Returns YES if accessibility should focus on the Password Check Status cell.
- (BOOL)shouldFocusAccessibilityOnPasswordCheckStatusForState:
    (PasswordCheckUIState)state {
  if (!UIAccessibilityIsVoiceOverRunning()) {
    return false;
  }

  BOOL passwordCheckStateIsValid = state != PasswordCheckStateDefault &&
                                   state != PasswordCheckStateRunning &&
                                   state != PasswordCheckStateDisabled;

  // Accessibility should focus on the Password Check Status cell when:
  // 1. The password check was triggered manually (because the "Check Now"
  // button dissapears afterwards, so the focus should move to the status cell).
  // OR
  // 2. The focus was already on the Password Check Status cell. AND
  // 3. The password check state changed to insecure (compromised, reused, weak
  // or dismissed warnings), safe or error (i.e., any state other than default,
  // running and disabled).
  return self.checkWasTriggeredManually ||
         ([self isPasswordCheckStatusFocusedByVoiceOver] &&
          passwordCheckStateIsValid);
}

// Returns YES if the Password Check Staus cell is currently focused by
// accessibility.
- (BOOL)isPasswordCheckStatusFocusedByVoiceOver {
  if (![self.tableViewModel
          hasItemForItemType:ItemTypePasswordCheckStatus
           sectionIdentifier:SectionIdentifierPasswordCheck]) {
    return false;
  }

  // Get the Password Check Status cell.
  NSIndexPath* indexPath =
      [self.tableViewModel indexPathForItemType:ItemTypePasswordCheckStatus
                              sectionIdentifier:SectionIdentifierPasswordCheck];
  UITableViewCell* passwordCheckStatusCell =
      [self.tableView cellForRowAtIndexPath:indexPath];

  // Get the view element that is currently focused.
  UIAccessibilityElement* focusedElement = UIAccessibilityFocusedElement(
      UIAccessibilityNotificationVoiceOverIdentifier);

  return [passwordCheckStatusCell.accessibilityLabel
      isEqualToString:focusedElement.accessibilityLabel];
}

// Notifies accessibility to focus on the Password Check Status cell when its
// layout changed.
- (void)focusAccessibilityOnPasswordCheckStatus {
  if ([self.tableViewModel hasItemForItemType:ItemTypePasswordCheckStatus
                            sectionIdentifier:SectionIdentifierPasswordCheck]) {
    NSIndexPath* indexPath = [self.tableViewModel
        indexPathForItemType:ItemTypePasswordCheckStatus
           sectionIdentifier:SectionIdentifierPasswordCheck];
    UITableViewCell* cell = [self.tableView cellForRowAtIndexPath:indexPath];
    UIAccessibilityPostNotification(UIAccessibilityLayoutChangedNotification,
                                    cell);
  }
}

- (void)setPasswordProblemsItemAccessibilityLabelForSafeState {
  NSIndexPath* indexPath =
      [self.tableViewModel indexPathForItemType:ItemTypePasswordCheckStatus
                              sectionIdentifier:SectionIdentifierPasswordCheck];
  UITableViewCell* passwordProblemsCell =
      [self.tableView cellForRowAtIndexPath:indexPath];
  passwordProblemsCell.accessibilityLabel = [NSString
      stringWithFormat:
          @"%@. %@", passwordProblemsCell.accessibilityLabel,
          l10n_util::GetNSString(
              IDS_IOS_PASSWORD_CHECKUP_SAFE_STATE_ACCESSIBILITY_LABEL)];
}

// Logs favicon percentage metric for the Password Manager.
- (void)logPercentageMetricForFavicons {
  DCHECK(!_faviconMetricLogged);

  int n_monograms = 0;
  int n_images = 0;
  std::vector sections_and_types = {
      std::pair{SectionIdentifierSavedPasswords, ItemTypeSavedPassword},
      std::pair{SectionIdentifierBlocked, ItemTypeBlocked}};
  for (auto [section, type] : sections_and_types) {
    if (![self.tableViewModel hasSectionForSectionIdentifier:section]) {
      continue;
    }

    NSArray<NSIndexPath*>* indexPaths =
        [self.tableViewModel indexPathsForItemType:type
                                 sectionIdentifier:section];
    for (NSIndexPath* indexPath : indexPaths) {
      PasswordFormContentCell* cell =
          [self.tableView cellForRowAtIndexPath:indexPath];
      if (!cell) {
        // Cell not queued for displaying yet.
        continue;
      }

      switch (cell.faviconTypeForMetrics) {
        case FaviconTypeNotLoaded:
          continue;
        case FaviconTypeMonogram:
          n_monograms++;
          break;
        case FaviconTypeImage:
          n_images++;
          break;
      }
    }
  }

  if (n_images + n_monograms > 0) {
    base::UmaHistogramPercentage("IOS.PasswordManager.Favicons.Percentage",
                                 100.0f * n_images / (n_images + n_monograms));
  }
}

// Configures the title of this ViewController.
- (void)setUpTitle {
  self.title = l10n_util::GetNSString(IDS_IOS_PASSWORD_MANAGER);

  self.navigationItem.titleView =
      password_manager::CreatePasswordManagerTitleView(/*title=*/self.title);
}

// Don't focus the searchBar before the view has loaded or if the empty state
// view is displayed. It's possible for the view to load before the model or
// vice versa.
- (void)maybeFocusSearchBar {
  if ([self shouldShowEmptyStateView]) {
    return;
  }

  if (!_hasViewAppeared) {
    return;
  }

  if (_shouldOpenInSearchMode) {
    // Queue search bar focus so the keyboard animation doesn't collide with
    // other animations.
    __weak __typeof(self.searchController.searchBar) weakSearchBar =
        self.searchController.searchBar;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(^{
          [weakSearchBar becomeFirstResponder];
        }));

    _shouldOpenInSearchMode = NO;
  }
}

// Shows the empty state view when there is no content to display in the
// tableView, otherwise hides the empty state view if one is being displayed.
- (void)showOrHideEmptyView {
  if ([self shouldShowEmptyStateView]) {
    if (_shouldShowTrustedVaultWidgetPromo) {
      // Instead of displaying empty state with image we are currently
      // displaying the Trusted Vault promo widget.
      // TODO(crbug.com/407605858): Discuss with UX the UI behvior in case of
      // the empty state and the trusted vault error (e.g. maybe we could have a
      // dedicated empty view UI in this case). Based on the UX input we might
      // consider refactoring this code.
      [self.tableViewModel
          addSectionWithIdentifier:SectionIdentifierTrustedVaultWidgetPromo];
      [self.tableViewModel addItem:self.trustedVaultWidgetPromoItem
           toSectionWithIdentifier:SectionIdentifierTrustedVaultWidgetPromo];

    } else {
      NSString* title =
          l10n_util::GetNSString(IDS_IOS_SETTINGS_PASSWORD_EMPTY_TITLE);

      NSDictionary* textAttributes =
          [TableViewIllustratedEmptyView defaultTextAttributesForSubtitle];
      NSMutableDictionary* linkAttributes =
          [NSMutableDictionary dictionaryWithDictionary:@{
            NSForegroundColorAttributeName : [UIColor colorNamed:kBlueColor],
          }];
      if (_helpCenterURL.nsurl) {
        linkAttributes[NSLinkAttributeName] = _helpCenterURL.nsurl;
      }
      NSAttributedString* subtitle = AttributedStringFromStringWithLink(
          l10n_util::GetNSString(IDS_IOS_SAVE_PASSWORDS_MANAGE_ACCOUNT_HEADER),
          textAttributes, linkAttributes);

      [self addEmptyTableViewWithImage:[UIImage imageNamed:@"passwords_empty"]
                                 title:title
                    attributedSubtitle:subtitle
                              delegate:self];
    }

    // Clear search state before deactivating `searchController` so
    // `-willDismissSearchController:` does not reinsert upper sections into
    // the empty state. If `searchController` is still dismissing, defer
    // detaching it to the `UISearchControllerDelegate` callback
    // `-didDismissSearchController:` because detaching an actively dismissing
    // `UISearchController` can cause UIKit to queue a second dismissal that
    // dismisses the hosting `UINavigationController`.
    _tableIsInSearchMode = NO;
    self.searchTerm = @"";
    [self hideScrim];
    UISearchController* searchController = self.searchController;
    if (searchController.active) {
      searchController.active = NO;
    }
    if (!searchController.active && !searchController.beingDismissed &&
        self.presentedViewController != searchController) {
      self.navigationItem.searchController = nil;
    }
    self.tableView.alwaysBounceVertical = NO;
  } else {
    [self removeEmptyTableView];
    self.navigationItem.searchController = self.searchController;
    self.tableView.alwaysBounceVertical = YES;
    [self maybeFocusSearchBar];
  }
}

// Private accessor to `_didReceivePasswords` only exposed to unit tests.
- (BOOL)didReceivePasswords {
  return _didReceivePasswords;
}

- (void)settingsButtonCallback {
  _showAddPasswordAfterSearchDismissal = NO;
  [self.presentationDelegate showPasswordSettingsSubmenu];
}

- (void)addButtonCallback {
  if (_showAddPasswordAfterSearchDismissal) {
    return;
  }
  UISearchController* searchController = self.searchController;
  // Ignore taps while search presentation is mid-transition to avoid racing
  // UIKit's presentation stack.
  if (searchController.beingPresented) {
    return;
  }
  // Search is already dismissing; defer presenting the add sheet until
  // `-didDismissSearchController:` if UIKit is actually presenting it.
  if (searchController.beingDismissed) {
    if (searchController.presentingViewController) {
      _showAddPasswordAfterSearchDismissal = YES;
    }
    return;
  }
  // Deactivate active search before presenting the add sheet; when UIKit is
  // presenting `searchController`, wait for `-didDismissSearchController:` so
  // the add sheet does not collide with the dismissal transition.
  if (searchController.active) {
    if (searchController.presentingViewController) {
      _showAddPasswordAfterSearchDismissal = YES;
      searchController.active = NO;
      return;
    }
    searchController.active = NO;
  }
  [self.handler showAddPasswordSheet];
}

- (UIBarButtonItem*)settingsButtonInToolbar {
  if (!_settingsButtonInToolbar) {
    _settingsButtonInToolbar =
        [self settingsButtonWithAction:@selector(settingsButtonCallback)];
  }

  return _settingsButtonInToolbar;
}

- (UIBarButtonItem*)addButtonInToolbar {
  if (!_addButtonInToolbar) {
    _addButtonInToolbar =
        [self addButtonWithAction:@selector(addButtonCallback)];
  }
  return _addButtonInToolbar;
}

// Helper method determining if the empty state view should be displayed.
- (BOOL)shouldShowEmptyStateView {
  return ![self hasPasswords] && _blockedSites.empty();
}

// Reconfigures the cells of the Password Check section. Adds or removes the
// check button from the table view if needed.
- (void)reconfigurePasswordCheckSectionCellsWithState:
    (PasswordCheckUIState)state {
  if (![self.tableViewModel
          hasSectionForSectionIdentifier:SectionIdentifierPasswordCheck]) {
    return;
  }

  __weak __typeof(self) weakSelf = self;
  [self.tableView
      performBatchUpdates:^{
        if (weakSelf.passwordProblemsItem) {
          [weakSelf
              reconfigureCellsForItems:@[ weakSelf.passwordProblemsItem ]];
          // When in safe state, a custom accessibility label needs to be set
          // for the Password Checkup cell.
          if (state == PasswordCheckStateSafe) {
            [weakSelf setPasswordProblemsItemAccessibilityLabelForSafeState];
          }
        }
        if (weakSelf.checkForProblemsItem) {
          BOOL checkForProblemsItemIsInModel = [weakSelf.tableViewModel
              hasItemForItemType:ItemTypeCheckForProblemsButton
               sectionIdentifier:SectionIdentifierPasswordCheck];
          // Check if the check button should be removed from the table view.
          if (!weakSelf.shouldShowCheckButton &&
              checkForProblemsItemIsInModel) {
            NSIndexPath* checkButtonIndexPath = [weakSelf checkButtonIndexPath];
            [weakSelf
                removeFromModelItemAtIndexPaths:@[ checkButtonIndexPath ]];
            [weakSelf.tableView
                deleteRowsAtIndexPaths:@[ checkButtonIndexPath ]
                      withRowAnimation:UITableViewRowAnimationAutomatic];
          } else if (weakSelf.shouldShowCheckButton) {
            [weakSelf
                reconfigureCellsForItems:@[ weakSelf.checkForProblemsItem ]];
            // Check if the check button should be added to the table view.
            if (!checkForProblemsItemIsInModel) {
              [weakSelf.tableViewModel addItem:weakSelf.checkForProblemsItem
                       toSectionWithIdentifier:SectionIdentifierPasswordCheck];
              [weakSelf.tableView
                  insertRowsAtIndexPaths:@[ [weakSelf checkButtonIndexPath] ]
                        withRowAnimation:UITableViewRowAnimationAutomatic];
            }
          }
        }
        [weakSelf.tableView layoutIfNeeded];
      }
               completion:nil];
}

- (NSIndexPath*)checkButtonIndexPath {
  return
      [self.tableViewModel indexPathForItemType:ItemTypeCheckForProblemsButton
                              sectionIdentifier:SectionIdentifierPasswordCheck];
}

- (void)showDetailedViewPageForItem:(TableViewItem*)item {
  base::RecordAction(
      base::UserMetricsAction("MobilePasswordManagerOpenPasswordDetails"));
  [self.handler
      showDetailedViewForAffiliatedGroup:base::apple::ObjCCastStrict<
                                             AffiliatedGroupTableViewItem>(item)
                                             .affiliatedGroup];
}

// Returns whether or not the widget promo cell should be configured with its
// wide layout. Should return `YES` when the view's width is greater than the
// established threshold.
- (BOOL)shouldWidgetPromoCellHaveWideLayout {
  return self.view.frame.size.width > kWidgetPromoLayoutThreshold;
}

// Updates the layout of the widget promo cell when needed. Disables the
// animation while updating to prevent having a weird animation from
// `beginUpdates` and `endUpdates`. `beginUpdates` and `endUpdates` are needed
// to ensure that the cell will be correctly resized when switching from one
// layout to the other.
- (void)updateWidgetPromoCellLayoutIfNeeded {
  BOOL shouldHaveWideLayout = [self shouldWidgetPromoCellHaveWideLayout];

  if (_shouldShowPasswordManagerWidgetPromo &&
      shouldHaveWideLayout != self.widgetPromoItem.shouldHaveWideLayout) {
    [UIView setAnimationsEnabled:NO];
    [self.tableView beginUpdates];
    self.widgetPromoItem.shouldHaveWideLayout = shouldHaveWideLayout;
    [self reconfigureCellsForItems:@[ self.widgetPromoItem ]];
    [self.tableView endUpdates];
    [UIView setAnimationsEnabled:YES];
  }
}

// Returns the button that closes the password manager.
- (UIBarButtonItem*)closeButton {
  if (!_closeButton) {
    _closeButton = [[UIBarButtonItem alloc]
        initWithBarButtonSystemItem:UIBarButtonSystemItemClose
                             target:self
                             action:@selector(closePasswordManager)];
    _closeButton.accessibilityIdentifier = kSettingsDoneButtonId;
  }
  return _closeButton;
}

// Returns the button that starts editing passwords.
- (UIBarButtonItem*)selectButton {
  if (!_selectButton) {
    _selectButton = [[UIBarButtonItem alloc]
        initWithTitle:l10n_util::GetNSString(IDS_IOS_SETTINGS_TOOLBAR_SELECT)
                style:UIBarButtonItemStylePlain
               target:self
               action:@selector(editButtonPressed)];
    _selectButton.accessibilityIdentifier = kSettingsToolbarEditButtonId;
  }
  return _selectButton;
}

// Returns the button for the navigation bar that finishes editing passwords.
- (UIBarButtonItem*)doneEditingButtonForNavigationBar {
  if (!_doneEditingButtonForNavigationBar) {
    _doneEditingButtonForNavigationBar = [[UIBarButtonItem alloc]
        initWithBarButtonSystemItem:UIBarButtonSystemItemDone
                             target:self
                             action:@selector(editButtonPressed)];
    _doneEditingButtonForNavigationBar.accessibilityIdentifier =
        kSettingsToolbarEditDoneButtonId;
  }
  return _doneEditingButtonForNavigationBar;
}

// Returns the button for the toolbar that finishes editing passwords.
- (UIBarButtonItem*)doneEditingButtonForToolbar {
  if (!_doneEditingButtonForToolbar) {
    _doneEditingButtonForToolbar =
        [self createEditModeDoneButtonForToolbar:YES];
  }
  return _doneEditingButtonForToolbar;
}

// Returns the settings gear button for the navigation bar.
- (UIBarButtonItem*)settingsButtonInNavigationBar {
  if (!_settingsButtonInNavigationBar) {
    _settingsButtonInNavigationBar = [[UIBarButtonItem alloc]
        initWithImage:SymbolWithConfiguration(SymbolSettings, nil)
                style:UIBarButtonItemStylePlain
               target:self
               action:@selector(settingsButtonCallback)];
    _settingsButtonInNavigationBar.accessibilityLabel =
        l10n_util::GetNSString(IDS_IOS_PASSWORD_SETTINGS);
    // Reuse `kSettingsToolbarSettingsButtonId` to preserve existing EG test
    // matchers (e.g., `OpenSettingsSubmenu()`).
    _settingsButtonInNavigationBar.accessibilityIdentifier =
        kSettingsToolbarSettingsButtonId;
  }
  return _settingsButtonInNavigationBar;
}

// Returns the pencil icon button for the bottom toolbar that starts editing
// passwords.
- (UIBarButtonItem*)editButtonInToolbar {
  if (!_editButtonInToolbar) {
    _editButtonInToolbar = [[UIBarButtonItem alloc]
        initWithImage:SymbolWithConfiguration(SymbolPencil, nil)
                style:UIBarButtonItemStylePlain
               target:self
               action:@selector(editButtonPressed)];
    _editButtonInToolbar.accessibilityLabel =
        l10n_util::GetNSString(IDS_IOS_NAVIGATION_BAR_EDIT_BUTTON);
    _editButtonInToolbar.accessibilityIdentifier = kSettingsToolbarEditButtonId;
  }
  return _editButtonInToolbar;
}

// Returns the "Add password…" button for the bottom toolbar in a non-empty
// list (distinct from `addButtonInToolbar`, which shows "Add" in the empty
// state).
- (UIBarButtonItem*)addPasswordButtonInToolbar {
  if (!_addPasswordButtonInToolbar) {
    // TODO(crbug.com/584663452): Confirm with UX whether the toolbar button
    // label should omit the trailing ellipsis and update the string and related
    // comments accordingly.
    _addPasswordButtonInToolbar = [[UIBarButtonItem alloc]
        initWithTitle:l10n_util::GetNSString(IDS_IOS_ADD_PASSWORD)
                style:UIBarButtonItemStylePlain
               target:self
               action:@selector(addButtonCallback)];
    _addPasswordButtonInToolbar.accessibilityIdentifier = kAddPasswordButtonID;
  }
  return _addPasswordButtonInToolbar;
}

// Returns `YES` if at least one saved password group matches the active
// `searchTerm`.
- (BOOL)hasDisplayedSavedPasswords {
  if (![self hasPasswords]) {
    return NO;
  }
  NSString* searchTerm = self.searchTerm;
  if (searchTerm.length == 0) {
    return YES;
  }
  const std::string searchTermStr =
      base::ToLowerASCII(base::SysNSStringToUTF8(searchTerm));
  return std::ranges::any_of(
      _affiliatedGroups,
      [&searchTermStr](const password_manager::AffiliatedGroup& group) {
        return password_manager::MatchAffiliatedGroupsForTerm(group,
                                                              searchTermStr);
      });
}

// Returns the sort button for the bottom toolbar.
- (UIBarButtonItem*)sortButtonInToolbar {
  if (!_sortButtonInToolbar) {
    _sortButtonInToolbar = [[UIBarButtonItem alloc]
        initWithImage:SymbolWithConfiguration(SymbolSort, nil)
                 menu:[self createSortMenu]];
    // Prevent UIKit from reversing the menu order when anchored to the bottom
    // toolbar under the default
    // `UIContextMenuConfigurationElementOrderAutomatic`.
    _sortButtonInToolbar.preferredMenuElementOrder =
        UIContextMenuConfigurationElementOrderFixed;
    _sortButtonInToolbar.accessibilityIdentifier =
        kPasswordsToolbarSortButtonIdentifier;
    // TODO(crbug.com/584663452): Update sort button and menu item accessibility
    // labels once accessibility greenlines are approved.
    _sortButtonInToolbar.accessibilityLabel =
        l10n_util::GetNSString(IDS_IOS_PASSWORD_MANAGER_SORT_BY_MENU_TITLE);
  }
  return _sortButtonInToolbar;
}

// Creates a menu action for selecting `sortOrder` with `title`.
- (UIAction*)sortActionWithTitle:(NSString*)title
                       sortOrder:(PasswordSortOrder)sortOrder {
  __weak __typeof(self) weakSelf = self;
  UIAction* action =
      [UIAction actionWithTitle:title
                          image:nil
                     identifier:nil
                        handler:^(UIAction* selectedAction) {
                          [weakSelf didSelectSortOrder:sortOrder];
                        }];
  action.state =
      (_sortOrder == sortOrder) ? UIMenuElementStateOn : UIMenuElementStateOff;
  return action;
}

// Creates the sort context menu reflecting the active `_sortOrder`.
- (UIMenu*)createSortMenu {
  UIAction* nameAscendingAction = [self
      sortActionWithTitle:l10n_util::GetNSString(
                              IDS_IOS_PASSWORD_MANAGER_SORT_BY_NAME_ASCENDING)
                sortOrder:PasswordSortOrder::kNameAscending];
  UIAction* nameDescendingAction = [self
      sortActionWithTitle:l10n_util::GetNSString(
                              IDS_IOS_PASSWORD_MANAGER_SORT_BY_NAME_DESCENDING)
                sortOrder:PasswordSortOrder::kNameDescending];
  return [UIMenu menuWithTitle:l10n_util::GetNSString(
                                   IDS_IOS_PASSWORD_MANAGER_SORT_BY_MENU_TITLE)
                         image:nil
                    identifier:nil
                       options:UIMenuOptionsSingleSelection
                      children:@[ nameAscendingAction, nameDescendingAction ]];
}

// Updates the saved passwords sort order and reloads
// `SectionIdentifierSavedPasswords`.
- (void)didSelectSortOrder:(PasswordSortOrder)sortOrder {
  if (_sortOrder == sortOrder) {
    return;
  }

  _sortOrder = sortOrder;

  [self sortButtonInToolbar].menu = [self createSortMenu];

  TableViewModel* model = self.tableViewModel;
  if ([model hasSectionForSectionIdentifier:SectionIdentifierSavedPasswords]) {
    [model deleteAllItemsFromSectionWithIdentifier:
               SectionIdentifierSavedPasswords];
    [self addPasswordsSectionWithSearchTerm:self.searchTerm];
    NSInteger section =
        [model sectionForSectionIdentifier:SectionIdentifierSavedPasswords];
    [self.tableView reloadSections:[NSIndexSet indexSetWithIndex:section]
                  withRowAnimation:UITableViewRowAnimationAutomatic];
  }
}

// Closes the password manager.
- (void)closePasswordManager {
  SettingsNavigationController* navigationController =
      base::apple::ObjCCast<SettingsNavigationController>(
          self.navigationController);
  [navigationController closeSettings];
}

#pragma mark - UITableViewDelegate

- (void)tableView:(UITableView*)tableView
    didSelectRowAtIndexPath:(NSIndexPath*)indexPath {
  [super tableView:tableView didSelectRowAtIndexPath:indexPath];

  // Actions should only take effect when not in editing mode.
  if (self.editing) {
    self.deleteButton.enabled = YES;
    return;
  }

  TableViewModel* model = self.tableViewModel;
  ItemType itemType =
      static_cast<ItemType>([model itemTypeForIndexPath:indexPath]);
  switch (itemType) {
    case ItemTypePasswordCheckStatus:
      [self showPasswordCheckupPage];
      break;
    case ItemTypeSavedPassword: {
      DCHECK_EQ(SectionIdentifierSavedPasswords,
                [model sectionIdentifierForSectionIndex:indexPath.section]);
      [self showDetailedViewPageForItem:[model itemAtIndexPath:indexPath]];
      break;
    }
    case ItemTypeBlocked: {
      DCHECK_EQ(SectionIdentifierBlocked,
                [model sectionIdentifierForSectionIndex:indexPath.section]);
      password_manager::CredentialUIEntry credential =
          base::apple::ObjCCastStrict<BlockedSiteTableViewItem>(
              [model itemAtIndexPath:indexPath])
              .credential;
      base::RecordAction(
          base::UserMetricsAction("MobilePasswordManagerOpenPasswordDetails"));
      [self.handler showDetailedViewForCredential:credential];
      break;
    }
    case ItemTypeCheckForProblemsButton:
      if (self.passwordCheckState != PasswordCheckStateRunning) {
        [self.delegate startPasswordCheck];
        password_manager::LogStartPasswordCheckManually();
        self.checkWasTriggeredManually = YES;
      }
      break;
    case ItemTypeAddPasswordButton: {
      [self.handler showAddPasswordSheet];
      break;
    }
    case ItemTypeLinkHeader:
    case ItemTypeHeader:
    case ItemTypeWidgetPromo:
    case ItemTypeTrustedVaultWidgetPromo:
      NOTREACHED();
  }
  [tableView deselectRowAtIndexPath:indexPath animated:YES];
}

- (void)tableView:(UITableView*)tableView
    didDeselectRowAtIndexPath:(NSIndexPath*)indexPath {
  [super tableView:tableView didDeselectRowAtIndexPath:indexPath];
  if (!self.editing) {
    return;
  }

  if (self.tableView.indexPathsForSelectedRows.count == 0) {
    self.deleteButton.enabled = NO;
  }
}

- (BOOL)tableView:(UITableView*)tableView
    shouldHighlightRowAtIndexPath:(NSIndexPath*)indexPath {
  NSInteger itemType = [self.tableViewModel itemTypeForIndexPath:indexPath];
  switch (itemType) {
    case ItemTypePasswordCheckStatus:
      return IsPasswordCheckTappable(self.passwordCheckState);
    case ItemTypeCheckForProblemsButton:
      return self.checkForProblemsItem.isEnabled;
    case ItemTypeAddPasswordButton:
      return _allowsAddPassword;
    case ItemTypeWidgetPromo:
    case ItemTypeTrustedVaultWidgetPromo:
      return NO;
  }
  return YES;
}

- (UIView*)tableView:(UITableView*)tableView
    viewForHeaderInSection:(NSInteger)section {
  UIView* view = [super tableView:tableView viewForHeaderInSection:section];

  if ([self.tableViewModel sectionIdentifierForSectionIndex:section] ==
      SectionIdentifierManageAccountHeader) {
    // This is the text at the top of the page with a link. Attach as a delegate
    // to ensure clicks on the link are handled.
    TableViewLinkHeaderFooterView* linkView =
        base::apple::ObjCCastStrict<TableViewLinkHeaderFooterView>(view);
    linkView.delegate = self;
  }

  return view;
}

- (CGFloat)tableView:(UITableView*)tableView
    heightForFooterInSection:(NSInteger)section {
  // Customize height of emtpy footer for manage account header section to
  // achieve desired vertical spacing to next item.
  if ([self.tableViewModel sectionIdentifierForSectionIndex:section] ==
      SectionIdentifierManageAccountHeader) {
    return kManageAccountHeaderSectionFooterHeight;
  }

  return [super tableView:tableView heightForFooterInSection:section];
}

#pragma mark - UITableViewDataSource

- (BOOL)tableView:(UITableView*)tableView
    canEditRowAtIndexPath:(NSIndexPath*)indexPath {
  // Only password cells are editable.
  NSInteger itemType = [self.tableViewModel itemTypeForIndexPath:indexPath];
  return itemType == ItemTypeSavedPassword || itemType == ItemTypeBlocked;
}

- (void)tableView:(UITableView*)tableView
    commitEditingStyle:(UITableViewCellEditingStyle)editingStyle
     forRowAtIndexPath:(NSIndexPath*)indexPath {
  if (editingStyle != UITableViewCellEditingStyleDelete) {
    return;
  }
  [self deleteItemAtIndexPaths:@[ indexPath ]];
}

// TODO(crbug.com/40282917): Stop downcasting cells to configure them.
- (UITableViewCell*)tableView:(UITableView*)tableView
        cellForRowAtIndexPath:(NSIndexPath*)indexPath {
  UITableViewCell* cell = [super tableView:tableView
                     cellForRowAtIndexPath:indexPath];
  UIView* selectedBackgroundView = [[UIView alloc] init];
  selectedBackgroundView.backgroundColor =
      [UIColor colorNamed:kTertiaryBackgroundColor];
  cell.selectedBackgroundView = selectedBackgroundView;
  switch ([self.tableViewModel itemTypeForIndexPath:indexPath]) {
    case ItemTypeTrustedVaultWidgetPromo: {
      InlinePromoCell* widgetPromoCell =
          base::apple::ObjCCastStrict<InlinePromoCell>(cell);
      [widgetPromoCell.moreInfoButton
                 addTarget:self
                    action:@selector(didTapTrustedVaultWidgetKeyRetrievalButton)
          forControlEvents:UIControlEventTouchUpInside];
      widgetPromoCell.promoImageView.accessibilityIdentifier =
          kWidgetTrustedVaultPromoImageID;
      break;
    }
    case ItemTypeWidgetPromo: {
      InlinePromoCell* widgetPromoCell =
          base::apple::ObjCCastStrict<InlinePromoCell>(cell);
      [widgetPromoCell.closeButton
                 addTarget:self
                    action:@selector(didTapWidgetPromoCloseButton)
          forControlEvents:UIControlEventTouchUpInside];
      [widgetPromoCell.moreInfoButton
                 addTarget:self
                    action:@selector(didTapWidgetPromoMoreInfoButton)
          forControlEvents:UIControlEventTouchUpInside];
      widgetPromoCell.closeButton.accessibilityIdentifier =
          kWidgetPromoCloseButtonID;
      widgetPromoCell.promoImageView.accessibilityIdentifier =
          kWidgetPromoImageID;
      break;
    }
    case ItemTypePasswordCheckStatus:
      break;
    case ItemTypeSavedPassword:
    case ItemTypeBlocked: {
      // Load the favicon from cache.
      [base::apple::ObjCCastStrict<PasswordFormContentCell>(cell)
          loadFavicon:self.imageDataSource];
      break;
    }
  }
  return cell;
}

#pragma mark Helper methods

// Enables/disables search bar.
- (void)setSearchBarEnabled:(BOOL)enabled {
  UISearchBar* searchBar = self.searchController.searchBar;
  if (enabled) {
    searchBar.userInteractionEnabled = YES;
    searchBar.alpha = 1.0;
  } else {
    searchBar.userInteractionEnabled = NO;
    searchBar.alpha = kTableViewNavigationAlphaForDisabledSearchBar;
  }
}

#pragma mark - UIAdaptivePresentationControllerDelegate

- (void)presentationControllerDidDismiss:
    (UIPresentationController*)presentationController {
  base::RecordAction(
      base::UserMetricsAction("IOSPasswordsSettingsCloseWithSwipe"));
}

#pragma mark - TableViewIllustratedEmptyViewDelegate

- (void)tableViewIllustratedEmptyView:(TableViewIllustratedEmptyView*)view
                   didTapSubtitleLink:(NSURL*)URL {
  [self didTapLinkURL:URL];
}

@end
