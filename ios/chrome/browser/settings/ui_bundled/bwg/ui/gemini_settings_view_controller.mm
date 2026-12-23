// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/bwg/ui/gemini_settings_view_controller.h"

#import "base/apple/foundation_util.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/features.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/net/model/crurl.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/coordinator/gemini_settings_mutator.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/model/gemini_dynamic_settings_item.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/model/gemini_settings_action.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/model/gemini_settings_action_type.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/model/gemini_settings_constants.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/model/gemini_settings_context.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/model/gemini_settings_metadata.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/ui/gemini_location_view_controller.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/utils/gemini_settings_metrics.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_link_header_footer_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_multi_detail_text_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_switch_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_text_header_footer_item.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_utils.h"
#import "ios/chrome/common/string_util.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "net/base/apple/url_conversions.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "url/gurl.h"

namespace {

// Section identifiers in the Gemini settings table view.
typedef NS_ENUM(NSInteger, SectionIdentifier) {
  SectionIdentifierLocation = kSectionIdentifierEnumZero,
  SectionIdentifierCamera,
  SectionIdentifierPageContent,
  SectionIdentifierSuggestions,
  SectionIdentifierPreferences,
  SectionIdentifierMicrophone,
  SectionIdentifierAutoBrowse,
};

typedef NS_ENUM(NSInteger, ItemType) {
  ItemTypeLocation = kItemTypeEnumZero,
  ItemTypeCamera,
  ItemTypePageContentSharing,
  ItemTypeAppActivity,
  ItemTypeExtensions,
  ItemTypeClosedCaptioning,
  ItemTypeMicrophone,
  ItemTypeSuggestions,
  ItemTypeAutoBrowse,
  ItemTypeLocationFooter,
  ItemTypeCameraFooter,
  ItemTypePageContentSharingFooter,
  ItemTypeAppActivityFooter,
  ItemTypeClosedCaptioningFooter,
  ItemTypeMicrophoneFooter,
  ItemTypeSuggestionsFooter,
};

// Row identifiers.
NSString* const kClosedCaptioningCellId = @"ClosedCaptioningCellId";
NSString* const kLocationCellId = @"LocationCellId";
NSString* const kCameraCellId = @"CameraCellId";
NSString* const kMicrophoneCellId = @"MicrophoneCellId";
NSString* const kPageContentSharingCellId = @"PageContentSharingCellId";
NSString* const kSuggestionsCellId = @"SuggestionsCellId";
NSString* const kAutoBrowseCellId = @"AutoBrowseCellId";

// Action identifier on a tap on links.
NSString* const kLocationLinkAction = @"LocationLinkAction";
NSString* const kPageContentSharingAction = @"PageContentSharingAction";

}  // namespace

@interface GeminiSettingsViewController () <
    TableViewLinkHeaderFooterItemDelegate>
@end

@implementation GeminiSettingsViewController {
  // Switch item for toggling closed captioning.
  TableViewSwitchItem* _closedCaptioningItem;
  // Precise location item.
  TableViewMultiDetailTextItem* _preciseLocationItem;
  // Switch item for toggling camera permission.
  TableViewSwitchItem* _cameraItem;
  // Suggestions item.
  TableViewMultiDetailTextItem* _suggestionsItem;
  // Auto browse item.
  TableViewMultiDetailTextItem* _autoBrowseItem;
  // Switch item for toggling microphone.
  TableViewSwitchItem* _microphoneItem;
  // Switch item for toggling page content sharing.
  TableViewSwitchItem* _pageContentSharingItem;
  // Location view controller shown when precise location row is tapped.
  GeminiLocationViewController* _locationViewController;
  // Closed captioning preference value.
  BOOL _closedCaptioningEnabled;
  // Precise location preference value.
  BOOL _preciseLocationEnabled;
  // Camera preference value.
  BOOL _cameraEnabled;
  // Suggestions preference value.
  BOOL _suggestionsEnabled;
  // Auto browse preference value.
  BOOL _autoBrowseEnabled;
  // Microphone preference value.
  BOOL _microphoneEnabled;
  // Page content sharing preference value.
  BOOL _pageContentSharingEnabled;
  // Dynamic settings items.
  NSArray<GeminiDynamicSettingsItem*>* _dynamicSettingsItems;
}

#pragma mark - UIViewController

- (void)viewDidLoad {
  [super viewDidLoad];
  self.tableView.accessibilityIdentifier = kGeminiSettingsViewTableIdentifier;
  self.title = l10n_util::GetNSString(IDS_IOS_BWG_SETTINGS_TITLE);
  RecordGeminiSettingsOpened();
  [self loadModel];
  [self.mutator loadDynamicSettings];
}

- (void)didMoveToParentViewController:(UIViewController*)parent {
  [super didMoveToParentViewController:parent];
  if (!parent) {
    [self.presentationDelegate geminiSettingsViewControllerWasRemoved:self];
  }
}

#pragma mark - CollectionViewController

- (void)loadModel {
  [super loadModel];

  _closedCaptioningItem = [self
           switchItemWithType:ItemTypeClosedCaptioning
                         text:
                             l10n_util::GetNSString(
                                 IDS_IOS_GEMINI_SETTINGS_CAPTIONS_TITLE)
                  switchValue:_closedCaptioningEnabled
      accessibilityIdentifier:kClosedCaptioningCellId];
  _closedCaptioningItem.target = self;
  _closedCaptioningItem.selector = @selector(closedCaptioningSwitchTapped:);

  _preciseLocationItem =
      [self detailItemWithType:ItemTypeLocation
                             text:l10n_util::GetNSString(
                                      IDS_IOS_BWG_SETTINGS_LOCATION_TITLE)
               trailingDetailText:[self preciseLocationTrailingDetailText]
          accessibilityIdentifier:kLocationCellId];

  _microphoneItem =
      [self switchItemWithType:ItemTypeMicrophone
                             text:l10n_util::GetNSString(
                                      IDS_IOS_GEMINI_SETTINGS_MIC_TITLE)
                      switchValue:_microphoneEnabled
          accessibilityIdentifier:kMicrophoneCellId];
  _microphoneItem.target = self;
  _microphoneItem.selector = @selector(microphoneSwitchTapped:);

  _pageContentSharingItem = [self
           switchItemWithType:ItemTypePageContentSharing
                         text:
                             l10n_util::GetNSString(
                                 IDS_IOS_BWG_SETTINGS_PAGE_CONTENT_SHARING_TITLE)
                  switchValue:_pageContentSharingEnabled
      accessibilityIdentifier:kPageContentSharingCellId];
  _pageContentSharingItem.target = self;
  _pageContentSharingItem.selector = @selector(pageContentSharingSwitchTapped:);

  TableViewLinkHeaderFooterItem* closedCaptioningFooterItem = [self
      headerFooterItemWithType:ItemTypeClosedCaptioningFooter
                          text:
                              l10n_util::GetNSString(
                                  IDS_IOS_GEMINI_SETTINGS_CAPTIONS_FOOTER_TEXT)
                       linkURL:GURL()];

  TableViewLinkHeaderFooterItem* locationFooterItem = [self
      headerFooterItemWithType:ItemTypeLocationFooter
                          text:l10n_util::GetNSString(
                                   IDS_IOS_BWG_SETTINGS_LOCATION_FOOTER_TEXT)
                       linkURL:GURL(kGeminiPreciseLocationURL)];

  TableViewLinkHeaderFooterItem* suggestionsFooterItem;
  if (contextual_cueing::IsGeminiContextualSuggestionsCuesEnabled()) {
    _suggestionsItem = [self
             detailItemWithType:ItemTypeSuggestions
                           text:l10n_util::GetNSString(
                                    IDS_IOS_GEMINI_SETTINGS_SUGGESTIONS_TITLE)
             trailingDetailText:[self suggestionsTrailingDetailText]
        accessibilityIdentifier:kSuggestionsCellId];

    NSString* suggestionsFooterText =
        l10n_util::GetNSString(IDS_IOS_GEMINI_SETTINGS_SUGGESTIONS_FOOTER_TEXT);
    suggestionsFooterItem =
        [self headerFooterItemWithType:ItemTypeSuggestionsFooter
                                  text:suggestionsFooterText
                               linkURL:GURL(kGeminiPageContentSharingURL)];
  }

  TableViewLinkHeaderFooterItem* microphoneFooterItem = [self
      headerFooterItemWithType:ItemTypeMicrophoneFooter
                          text:
                              l10n_util::GetNSString(
                                  IDS_IOS_GEMINI_SETTINGS_MIC_FOOTER_TEXT)
                       linkURL:GURL()];

  TableViewLinkHeaderFooterItem* pageContentSharingFooterItem = [self
      headerFooterItemWithType:ItemTypePageContentSharingFooter
                          text:
                              l10n_util::GetNSString(
                                  IDS_IOS_BWG_SETTINGS_PAGE_CONTENT_FOOTER_TEXT)
                       linkURL:GURL(kGeminiPageContentSharingURL)];

  TableViewModel* model = self.tableViewModel;

  // 1. Preferences Section.
  [model addSectionWithIdentifier:SectionIdentifierPreferences];
  [model setHeader:[self headerItemWithText:
                             l10n_util::GetNSString(
                                 IDS_IOS_GEMINI_SETTINGS_PREFERENCES_HEADER)]
      forSectionWithIdentifier:SectionIdentifierPreferences];
  [model addItem:_closedCaptioningItem
      toSectionWithIdentifier:SectionIdentifierPreferences];
  [model setFooter:closedCaptioningFooterItem
      forSectionWithIdentifier:SectionIdentifierPreferences];

  // 2. Permissions group of sections.
   std::optional<SectionIdentifier> firstPermissionsSectionIdentifier;

  if (IsGeminiPreciseLocationEnabled()) {
    [model addSectionWithIdentifier:SectionIdentifierLocation];
    if (!firstPermissionsSectionIdentifier) {
      firstPermissionsSectionIdentifier = SectionIdentifierLocation;
    }
    [model addItem:_preciseLocationItem
        toSectionWithIdentifier:SectionIdentifierLocation];
    [model setFooter:locationFooterItem
        forSectionWithIdentifier:SectionIdentifierLocation];
  }

  if ([self.mutator isImageRemixAvailable]) {
    _cameraItem =
        [self switchItemWithType:ItemTypeCamera
                               text:l10n_util::GetNSString(
                                        IDS_IOS_GEMINI_SETTINGS_CAMERA_TITLE)
                        switchValue:_cameraEnabled
            accessibilityIdentifier:kCameraCellId];
    _cameraItem.target = self;
    _cameraItem.selector = @selector(cameraSwitchTapped:);

    TableViewLinkHeaderFooterItem* cameraFooterItem = [self
        headerFooterItemWithType:ItemTypeCameraFooter
                            text:l10n_util::GetNSString(
                                     IDS_IOS_GEMINI_SETTINGS_CAMERA_FOOTER_TEXT)
                         linkURL:GURL()];

    [model addSectionWithIdentifier:SectionIdentifierCamera];
    if (!firstPermissionsSectionIdentifier) {
      firstPermissionsSectionIdentifier = SectionIdentifierCamera;
    }
    [model addItem:_cameraItem toSectionWithIdentifier:SectionIdentifierCamera];
    [model setFooter:cameraFooterItem
        forSectionWithIdentifier:SectionIdentifierCamera];
  }

  [model addSectionWithIdentifier:SectionIdentifierMicrophone];
  if (!firstPermissionsSectionIdentifier) {
    firstPermissionsSectionIdentifier = SectionIdentifierMicrophone;
  }
  [model addItem:_microphoneItem
      toSectionWithIdentifier:SectionIdentifierMicrophone];
  [model setFooter:microphoneFooterItem
      forSectionWithIdentifier:SectionIdentifierMicrophone];

  [model addSectionWithIdentifier:SectionIdentifierPageContent];
  if (!firstPermissionsSectionIdentifier) {
    firstPermissionsSectionIdentifier = SectionIdentifierPageContent;
  }
  [model addItem:_pageContentSharingItem
      toSectionWithIdentifier:SectionIdentifierPageContent];
  [model setFooter:pageContentSharingFooterItem
      forSectionWithIdentifier:SectionIdentifierPageContent];

  if (contextual_cueing::IsGeminiContextualSuggestionsCuesEnabled()) {
    [model addSectionWithIdentifier:SectionIdentifierSuggestions];
    if (!firstPermissionsSectionIdentifier) {
      firstPermissionsSectionIdentifier = SectionIdentifierSuggestions;
    }
    [model addItem:_suggestionsItem
        toSectionWithIdentifier:SectionIdentifierSuggestions];
    [model setFooter:suggestionsFooterItem
        forSectionWithIdentifier:SectionIdentifierSuggestions];
  }

  if (firstPermissionsSectionIdentifier) {
    [model setHeader:[self headerItemWithText:
                               l10n_util::GetNSString(
                                   IDS_IOS_GEMINI_SETTINGS_PERMISSIONS_HEADER)]
        forSectionWithIdentifier:*firstPermissionsSectionIdentifier];
  }

  // 3. Auto Browse Section.
  // Enterprise policy gating (`CanActOnWeb`) will be added in a follow-up.
  if (IsGeminiActorEnabled()) {
    _autoBrowseItem = [self
             detailItemWithType:ItemTypeAutoBrowse
                           text:l10n_util::GetNSString(
                                    IDS_IOS_GEMINI_SETTINGS_AUTO_BROWSE_TITLE)
             trailingDetailText:[self autoBrowseTrailingDetailText]
        accessibilityIdentifier:kAutoBrowseCellId];
    [model addSectionWithIdentifier:SectionIdentifierAutoBrowse];
    [model setHeader:[self headerItemWithText:
                               l10n_util::GetNSString(
                                   IDS_IOS_GEMINI_SETTINGS_AUTO_BROWSE_TITLE)]
        forSectionWithIdentifier:SectionIdentifierAutoBrowse];
    [model addItem:_autoBrowseItem
        toSectionWithIdentifier:SectionIdentifierAutoBrowse];
  }
}

#pragma mark - SettingsControllerProtocol

- (void)reportDismissalUserAction {
  RecordGeminiSettingsClose();
}

- (void)reportBackUserAction {
  RecordGeminiSettingsBack();
}

#pragma mark - Private

- (void)recordItemShownForContext:(GeminiSettingsContext)context {
  switch (context) {
    case GeminiSettingsContextGeminiAppsActivity:
      RecordGeminiSettingsItemShown(IOSGeminiSettingsItem::kGeminiAppsActivity);
      break;
    case GeminiSettingsContextPersonalization:
      RecordGeminiSettingsItemShown(IOSGeminiSettingsItem::kPersonalization);
      break;
    case GeminiSettingsContextExtensions:
      RecordGeminiSettingsItemShown(IOSGeminiSettingsItem::kExtensions);
      break;
    case GeminiSettingsContextUsageLimits:
      RecordGeminiSettingsItemShown(IOSGeminiSettingsItem::kUsageLimits);
      break;
    case GeminiSettingsContextManagePlan:
      RecordGeminiSettingsItemShown(IOSGeminiSettingsItem::kManagePlan);
      break;
    default:
      RecordGeminiSettingsItemShown(IOSGeminiSettingsItem::kUnknown);
      break;
  }
}

- (void)recordItemUsedForContext:(GeminiSettingsContext)context {
  switch (context) {
    case GeminiSettingsContextGeminiAppsActivity:
      RecordGeminiSettingsItemUsed(IOSGeminiSettingsItem::kGeminiAppsActivity);
      RecordGeminiSettingsAppsActivity();
      break;
    case GeminiSettingsContextPersonalization:
      RecordGeminiSettingsItemUsed(IOSGeminiSettingsItem::kPersonalization);
      RecordGeminiSettingsPersonalization();
      break;
    case GeminiSettingsContextExtensions:
      RecordGeminiSettingsItemUsed(IOSGeminiSettingsItem::kExtensions);
      RecordGeminiSettingsExtensions();
      break;
    case GeminiSettingsContextUsageLimits:
      RecordGeminiSettingsItemUsed(IOSGeminiSettingsItem::kUsageLimits);
      RecordGeminiSettingsUsageLimits();
      break;
    case GeminiSettingsContextManagePlan:
      RecordGeminiSettingsItemUsed(IOSGeminiSettingsItem::kManagePlan);
      RecordGeminiSettingsManagePlan();
      break;
    default:
      RecordGeminiSettingsItemUsed(IOSGeminiSettingsItem::kUnknown);
      break;
  }
}

// Creates a multi detail item with multiple options.
- (TableViewMultiDetailTextItem*)detailItemWithType:(NSInteger)type
                                               text:(NSString*)text
                                 trailingDetailText:(NSString*)trailingText
                            accessibilityIdentifier:
                                (NSString*)accessibilityIdentifier {
  TableViewMultiDetailTextItem* detailItem =
      [[TableViewMultiDetailTextItem alloc] initWithType:type];
  detailItem.text = text;
  detailItem.trailingDetailText = trailingText;
  detailItem.accessoryType = UITableViewCellAccessoryDisclosureIndicator;
  detailItem.accessibilityTraits |= UIAccessibilityTraitButton;
  detailItem.accessibilityIdentifier = accessibilityIdentifier;
  return detailItem;
}

// Creates a switch item with multiple options.
- (TableViewSwitchItem*)switchItemWithType:(NSInteger)type
                                      text:(NSString*)title
                               switchValue:(BOOL)isOn
                   accessibilityIdentifier:(NSString*)accessibilityIdentifier {
  TableViewSwitchItem* switchItem =
      [[TableViewSwitchItem alloc] initWithType:type];
  switchItem.text = title;
  switchItem.on = isOn;
  switchItem.accessibilityIdentifier = accessibilityIdentifier;

  return switchItem;
}
// Creates a footer item with an optional URL.
- (TableViewLinkHeaderFooterItem*)headerFooterItemWithType:(NSInteger)type
                                                      text:(NSString*)footerText
                                                   linkURL:(GURL)linkURL {
  TableViewLinkHeaderFooterItem* headerFooterItem =
      [[TableViewLinkHeaderFooterItem alloc] initWithType:type];
  headerFooterItem.text = footerText;

  if (!linkURL.is_empty()) {
    NSMutableArray* urls = [[NSMutableArray alloc] init];
    [urls addObject:[[CrURL alloc] initWithGURL:linkURL]];
    headerFooterItem.urls = urls;
  }

  return headerFooterItem;
}

// Creates a header item with the given text.
- (TableViewTextHeaderFooterItem*)headerItemWithText:(NSString*)text {
  TableViewTextHeaderFooterItem* header =
      [[TableViewTextHeaderFooterItem alloc] initWithType:kItemTypeEnumZero];
  header.text = text;
  return header;
}

// Called from the PageContentSharing setting's UIControlEventTouchUpInside.
// Updates underlying page content sharing pref.
- (void)pageContentSharingSwitchTapped:(UISwitch*)switchView {
  [self.mutator setPageContentSharingPref:switchView.isOn];
}

// Called from the ClosedCaptioning setting's UIControlEventTouchUpInside.
// Updates underlying closed captioning pref.
- (void)closedCaptioningSwitchTapped:(UISwitch*)switchView {
  [self.mutator setClosedCaptioningPref:switchView.isOn];
}

// Called from the Camera setting's `UIControlEventValueChanged`.
// Updates underlying camera permission pref.
- (void)cameraSwitchTapped:(UISwitch*)switchView {
  RecordGeminiCameraSettingsToggled(switchView.isOn);
  [self.mutator setCameraPermissionPref:switchView.isOn];
}

// Called from the Microphone setting's UIControlEventTouchUpInside.
// Updates underlying microphone pref.
- (void)microphoneSwitchTapped:(UISwitch*)switchView {
  [self.mutator setMicrophonePref:switchView.isOn];
}

// Returns precise Location trailing detail text which depends on the related
// pref value.
- (NSString*)preciseLocationTrailingDetailText {
  if (_preciseLocationEnabled) {
    return l10n_util::GetNSString(IDS_IOS_SETTING_ON);
  }

  return l10n_util::GetNSString(IDS_IOS_SETTING_OFF);
}

// Returns suggestions trailing detail text which depends on the related pref
// value.
- (NSString*)suggestionsTrailingDetailText {
  if (_suggestionsEnabled) {
    return l10n_util::GetNSString(IDS_IOS_SETTING_ON);
  }

  return l10n_util::GetNSString(IDS_IOS_SETTING_OFF);
}

// Returns auto browse trailing detail text which depends on the related pref
// value.
- (NSString*)autoBrowseTrailingDetailText {
  if (_autoBrowseEnabled) {
    return l10n_util::GetNSString(IDS_IOS_SETTING_ON);
  }

  return l10n_util::GetNSString(IDS_IOS_SETTING_OFF);
}

#pragma mark - UITableViewDelegate

- (void)tableView:(UITableView*)tableView
    performPrimaryActionForRowAtIndexPath:(NSIndexPath*)indexPath {
  TableViewModel* model = self.tableViewModel;
  NSInteger itemType = [model itemTypeForIndexPath:indexPath];
  switch (itemType) {
    case ItemTypeLocation:
      _locationViewController = [[GeminiLocationViewController alloc]
          initWithStyle:ChromeTableViewStyle()];
      _locationViewController.navigationItem.backButtonTitle =
          l10n_util::GetNSString(IDS_IOS_BWG_LOCATION_BACK_BUTTON_TITLE);
      _locationViewController.preciseLocationEnabled = _preciseLocationEnabled;
      _locationViewController.mutator = self.mutator;
      [self.navigationController pushViewController:_locationViewController
                                           animated:YES];
      break;
    case ItemTypeSuggestions:
      [self.presentationDelegate
          geminiSettingsViewControllerDidSelectSuggestions:self];
      break;
    case ItemTypeAutoBrowse:
      [self.presentationDelegate
          geminiSettingsViewControllerDidSelectAutoBrowse:self];
      break;
    case ItemTypeAppActivity:
      RecordGeminiSettingsItemUsed(IOSGeminiSettingsItem::kGeminiAppsActivity);
      RecordGeminiSettingsAppsActivity();
      [self.mutator openNewTabWithURL:GURL(kGeminiAppActivityURL)];
      break;
    case ItemTypeExtensions:
      RecordGeminiSettingsItemUsed(IOSGeminiSettingsItem::kExtensions);
      RecordGeminiSettingsExtensions();
      [self.mutator openNewTabWithURL:GURL(kGeminiExtensionsURL)];
      break;
    default:
      break;
  }

  TableViewItem* item = [model itemAtIndexPath:indexPath];
  GeminiDynamicSettingsItem* dynamicSettingsItem =
      base::apple::ObjCCast<GeminiDynamicSettingsItem>(item);

  if (dynamicSettingsItem) {
    switch (dynamicSettingsItem.action.type) {
      case GeminiSettingsActionTypeViewController: {
        UIViewController* viewController =
            dynamicSettingsItem.action.viewController;
        if (viewController) {
          // Dynamic view controllers expose a delegate property for dismissal.
          if ([viewController
                  respondsToSelector:
                      @selector(setGeminiSettingsDismissalDelegate:)]) {
            [viewController
                performSelector:@selector(setGeminiSettingsDismissalDelegate:)
                     withObject:self.geminiSettingsDismissalDelegate];
          }
          [self.navigationController pushViewController:viewController
                                               animated:YES];
        }
        break;
      }

      case GeminiSettingsActionTypeURL: {
        GURL gURL = net::GURLWithNSURL(dynamicSettingsItem.action.URL);
        [self.mutator openNewTabWithURL:gURL];
        break;
      }

      case GeminiSettingsActionTypeHandler: {
        if (dynamicSettingsItem.action.handler) {
          dynamicSettingsItem.action.handler(self);
        }
        break;
      }

      case GeminiSettingsActionTypeUnknown:
        break;
    }

    [self recordItemUsedForContext:dynamicSettingsItem.metadata.context];
  }

  [self.tableView deselectRowAtIndexPath:indexPath animated:YES];
}

- (UIView*)tableView:(UITableView*)tableView
    viewForFooterInSection:(NSInteger)section {
  UIView* footerView = [super tableView:tableView
                 viewForFooterInSection:section];
  TableViewLinkHeaderFooterView* footer =
      base::apple::ObjCCast<TableViewLinkHeaderFooterView>(footerView);
  footer.delegate = self;
  return footerView;
}

#pragma mark - TableViewLinkHeaderFooterItemDelegate

- (void)view:(TableViewLinkHeaderFooterView*)view didTapLinkURL:(CrURL*)URL {
  [self.mutator openNewTabWithURL:URL.gurl];
}

#pragma mark - GeminiSettingsConsumer

- (void)setPreciseLocationEnabled:(BOOL)enabled {
  _preciseLocationEnabled = enabled;

  // Propagate precise location pref changes to other views that may be opened
  // such as an alternate multi-window screen.
  if (_locationViewController) {
    _locationViewController.preciseLocationEnabled = enabled;
  }

  if ([self isViewLoaded]) {
    _preciseLocationItem.trailingDetailText =
        [self preciseLocationTrailingDetailText];
    [self reconfigureCellsForItems:@[ _preciseLocationItem ]];
  }
}

- (void)setCameraPermissionEnabled:(BOOL)enabled {
  _cameraEnabled = enabled;

  if ([self isViewLoaded] && _cameraItem) {
    _cameraItem.on = _cameraEnabled;
    [self reconfigureCellsForItems:@[ _cameraItem ]];
  }
}

- (void)setGeminiSuggestionsEnabled:(BOOL)enabled {
  if (!contextual_cueing::IsGeminiContextualSuggestionsCuesEnabled()) {
    return;
  }

  _suggestionsEnabled = enabled;

  if ([self isViewLoaded]) {
    _suggestionsItem.trailingDetailText = [self suggestionsTrailingDetailText];
    [self reconfigureCellsForItems:@[ _suggestionsItem ]];
  }
}

- (void)setAutoBrowseEnabled:(BOOL)enabled {
  if (!IsGeminiActorEnabled()) {
    return;
  }

  _autoBrowseEnabled = enabled;

  if ([self isViewLoaded] && _autoBrowseItem) {
    _autoBrowseItem.trailingDetailText = [self autoBrowseTrailingDetailText];
    [self reconfigureCellsForItems:@[ _autoBrowseItem ]];
  }
}

- (void)setClosedCaptioningEnabled:(BOOL)enabled {
  _closedCaptioningEnabled = enabled;

  if ([self isViewLoaded]) {
    _closedCaptioningItem.on = _closedCaptioningEnabled;
    [self reconfigureCellsForItems:@[ _closedCaptioningItem ]];
  }
}

- (void)setMicrophoneEnabled:(BOOL)enabled {
  _microphoneEnabled = enabled;

  if ([self isViewLoaded]) {
    _microphoneItem.on = _microphoneEnabled;
    [self reconfigureCellsForItems:@[ _microphoneItem ]];
  }
}

- (void)setPageContentSharingEnabled:(BOOL)enabled {
  _pageContentSharingEnabled = enabled;

  if ([self isViewLoaded]) {
    _pageContentSharingItem.on = _pageContentSharingEnabled;
    [self reconfigureCellsForItems:@[ _pageContentSharingItem ]];
  }
}

- (void)updateDynamicSettingsItems:
    (NSArray<GeminiDynamicSettingsItem*>*)newItems {
  // Remove previous dynamic settings sections.
  for (GeminiDynamicSettingsItem* oldItem in _dynamicSettingsItems) {
    [self.tableViewModel removeSectionWithIdentifier:oldItem.type];
  }

  _dynamicSettingsItems = newItems;

  // Add a new section, item and optional footer for each dynamic setting.
  for (GeminiDynamicSettingsItem* newItem in newItems) {
    [self recordItemShownForContext:newItem.metadata.context];

    NSInteger settingIdentifier = newItem.type;

    [self.tableViewModel addSectionWithIdentifier:settingIdentifier];
    [self.tableViewModel addItem:newItem
         toSectionWithIdentifier:settingIdentifier];

    if (newItem.metadata.subtitle) {
      GURL linkURL;
      StringWithTags parsedSubtitle =
          ParseStringWithLinks(newItem.metadata.subtitle);
      if (!parsedSubtitle.ranges.empty() &&
          newItem.metadata.context == GeminiSettingsContextGeminiAppsActivity) {
        linkURL = GURL(kGeminiAppActivityURL);
      }
      TableViewLinkHeaderFooterItem* settingFooterItem =
          [self headerFooterItemWithType:ItemTypeAppActivityFooter
                                    text:newItem.metadata.subtitle
                                 linkURL:linkURL];
      [self.tableViewModel setFooter:settingFooterItem
            forSectionWithIdentifier:settingIdentifier];
    }
  }
  [self.tableView reloadData];
}

@end
