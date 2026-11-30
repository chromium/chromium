// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/content_settings/web_inspector_state_table_view_controller.h"

#import "base/apple/foundation_util.h"
#import "base/metrics/user_metrics.h"
#import "ios/chrome/browser/net/model/crurl.h"
#import "ios/chrome/browser/settings/ui_bundled/content_settings/web_inspector_state_table_view_controller_delegate.h"
#import "ios/chrome/browser/settings/ui_bundled/elements/enterprise_info_popover_view_controller.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_table_view_controller_constants.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_detail_icon_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_info_button_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_link_header_footer_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_switch_item.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/device_form_factor.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

typedef NS_ENUM(NSInteger, SectionIdentifier) {
  SectionIdentifierWebInspectorEnabled = kSectionIdentifierEnumZero,
};

typedef NS_ENUM(NSInteger, ItemType) {
  ItemTypeSettingsWebInspectorEnabled = kItemTypeEnumZero,
  ItemTypeSettingsWebInspectorManaged,
  ItemTypeFooter,
};

}  // namespace

@interface WebInspectorStateTableViewController () <
    PopoverLabelViewControllerDelegate>

// The item related to the switch for the "Web Inspector" setting.
@property(nonatomic, strong) TableViewSwitchItem* webInspectorEnabledItem;

// The item related to the managed "Web Inspector" setting.
@property(nonatomic, strong) TableViewInfoButtonItem* webInspectorManagedItem;

@end

@implementation WebInspectorStateTableViewController {
  // Whether Web Inspector is enabled.
  BOOL _enabled;
  // Whether the Web Inspector setting is managed by policy.
  BOOL _managedByPolicy;
}

- (void)viewDidLoad {
  [super viewDidLoad];
  self.title = l10n_util::GetNSString(IDS_IOS_WEB_INSPECTOR_TITLE);
  self.tableView.accessibilityIdentifier = kWebInspectorSettingsTableViewId;
  [self loadModel];
}

#pragma mark - LegacyChromeTableViewController

- (void)loadModel {
  [super loadModel];

  TableViewModel* model = self.tableViewModel;
  [model addSectionWithIdentifier:SectionIdentifierWebInspectorEnabled];
  TableViewItem* item = _managedByPolicy ? self.webInspectorManagedItem
                                         : self.webInspectorEnabledItem;
  [model addItem:item
      toSectionWithIdentifier:SectionIdentifierWebInspectorEnabled];

  TableViewLinkHeaderFooterItem* footer =
      [[TableViewLinkHeaderFooterItem alloc] initWithType:ItemTypeFooter];
  footer.text =
      ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET
          ? l10n_util::GetNSString(IDS_IOS_WEB_INSPECTOR_SUBTITLE_IPAD)
          : l10n_util::GetNSString(IDS_IOS_WEB_INSPECTOR_SUBTITLE_IPHONE);
  [model setFooter:footer
      forSectionWithIdentifier:SectionIdentifierWebInspectorEnabled];
}

#pragma mark - WebInspectorStateConsumer

- (void)setWebInspectorEnabled:(BOOL)enabled
               managedByPolicy:(BOOL)managedByPolicy {
  if (_enabled == enabled && _managedByPolicy == managedByPolicy) {
    return;
  }

  BOOL policyChanged = (_managedByPolicy != managedByPolicy);
  _enabled = enabled;
  _managedByPolicy = managedByPolicy;

  TableViewModel* model = self.tableViewModel;
  if (![model hasSectionForSectionIdentifier:
                  SectionIdentifierWebInspectorEnabled]) {
    return;
  }

  TableViewItem* activeItem = nil;
  if (_managedByPolicy) {
    TableViewInfoButtonItem* managedItem = self.webInspectorManagedItem;
    managedItem.statusText = l10n_util::GetNSString(
        enabled ? IDS_IOS_SETTING_ON : IDS_IOS_SETTING_OFF);
    activeItem = managedItem;
  } else {
    TableViewSwitchItem* switchItem = self.webInspectorEnabledItem;
    switchItem.on = enabled;
    activeItem = switchItem;
  }

  if (policyChanged) {
    ItemType removedType = _managedByPolicy
                               ? ItemTypeSettingsWebInspectorEnabled
                               : ItemTypeSettingsWebInspectorManaged;
    if ([model hasItemForItemType:removedType
                sectionIdentifier:SectionIdentifierWebInspectorEnabled]) {
      [model removeItemWithType:removedType
          fromSectionWithIdentifier:SectionIdentifierWebInspectorEnabled];
    }
    [model addItem:activeItem
        toSectionWithIdentifier:SectionIdentifierWebInspectorEnabled];
    NSUInteger index = [model
        sectionForSectionIdentifier:SectionIdentifierWebInspectorEnabled];
    [self.tableView reloadSections:[NSIndexSet indexSetWithIndex:index]
                  withRowAnimation:UITableViewRowAnimationAutomatic];
    return;
  }

  [self reconfigureCellsForItems:@[ activeItem ]];
}

#pragma mark - SettingsControllerProtocol

- (void)reportDismissalUserAction {
  base::RecordAction(
      base::UserMetricsAction("MobileWebInspectorSettingsClose"));
}

- (void)reportBackUserAction {
  base::RecordAction(base::UserMetricsAction("MobileWebInspectorSettingsBack"));
}

#pragma mark - PopoverLabelViewControllerDelegate

- (void)didTapLinkURL:(NSURL*)URL {
  [self view:nil didTapLinkURL:[[CrURL alloc] initWithNSURL:URL]];
}

#pragma mark - Actions

- (void)webInspectorEnabledSwitchToggled:(UISwitch*)switchView {
  [self.delegate didEnableWebInspector:switchView.on];
}

// Called when the user clicks on the information button of the managed
// setting's UI. Shows a textual bubble with the information of the enterprise.
- (void)didTapManagedUIInfoButton:(UIButton*)buttonView {
  EnterpriseInfoPopoverViewController* bubbleViewController =
      [[EnterpriseInfoPopoverViewController alloc] initWithEnterpriseName:nil];
  bubbleViewController.delegate = self;

  // Disable the button when showing the bubble.
  buttonView.enabled = NO;

  // Set the anchor and arrow direction of the bubble.
  UIPopoverPresentationController* popoverPresentationController =
      bubbleViewController.popoverPresentationController;
  popoverPresentationController.sourceView = buttonView;
  popoverPresentationController.sourceRect = buttonView.bounds;
  popoverPresentationController.permittedArrowDirections =
      UIPopoverArrowDirectionAny;

  [self presentViewController:bubbleViewController animated:YES completion:nil];
}

#pragma mark - Properties

- (TableViewSwitchItem*)webInspectorEnabledItem {
  if (!_webInspectorEnabledItem) {
    _webInspectorEnabledItem = [[TableViewSwitchItem alloc]
        initWithType:ItemTypeSettingsWebInspectorEnabled];

    _webInspectorEnabledItem.text =
        l10n_util::GetNSString(IDS_IOS_WEB_INSPECTOR_LABEL);
    _webInspectorEnabledItem.on = _enabled;
    _webInspectorEnabledItem.target = self;
    _webInspectorEnabledItem.selector =
        @selector(webInspectorEnabledSwitchToggled:);
    _webInspectorEnabledItem.accessibilityIdentifier =
        kSettingsWebInspectorSwitchCellId;
  }

  return _webInspectorEnabledItem;
}

- (TableViewInfoButtonItem*)webInspectorManagedItem {
  if (!_webInspectorManagedItem) {
    _webInspectorManagedItem = [[TableViewInfoButtonItem alloc]
        initWithType:ItemTypeSettingsWebInspectorManaged];
    _webInspectorManagedItem.text =
        l10n_util::GetNSString(IDS_IOS_WEB_INSPECTOR_LABEL);
    _webInspectorManagedItem.statusText = l10n_util::GetNSString(
        _enabled ? IDS_IOS_SETTING_ON : IDS_IOS_SETTING_OFF);
    _webInspectorManagedItem.accessibilityHint = l10n_util::GetNSString(
        IDS_IOS_TOGGLE_SETTING_MANAGED_ACCESSIBILITY_HINT);
    _webInspectorManagedItem.target = self;
    _webInspectorManagedItem.selector = @selector(didTapManagedUIInfoButton:);
    _webInspectorManagedItem.accessibilityIdentifier =
        kSettingsWebInspectorManagedCellId;
  }

  return _webInspectorManagedItem;
}

@end
