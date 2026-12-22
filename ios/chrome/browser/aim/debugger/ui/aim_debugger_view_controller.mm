// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/aim/debugger/ui/aim_debugger_view_controller.h"

#import "base/apple/foundation_util.h"
#import "ios/chrome/browser/aim/debugger/ui/aim_debugger_mutator.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/legacy_table_view_cell.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_detail_icon_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_detail_text_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_multi_line_text_edit_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_text_button_item.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_utils.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"

typedef NS_ENUM(NSUInteger, AimDebuggerSection) {
  AimDebuggerSectionStatus = 0,
  AimDebuggerSectionDetails,
};

typedef NS_ENUM(NSUInteger, AimDebuggerItemType) {
  AimDebuggerItemStatusEligibility = 0,
  AimDebuggerItemPolicy,
  AimDebuggerItemDSE,
  AimDebuggerItemServer,
  AimDebuggerItemCobrowse,
  AimDebuggerItemFusebox,
  AimDebuggerItemSource,
  AimDebuggerItemSrpInputMode,
  AimDebuggerItemResponse,
  AimDebuggerItemActionRequest,
  AimDebuggerItemActionApply,
  AimDebuggerItemActionCopy,
  AimDebuggerItemActionView,
  AimDebuggerItemActionDraft,
};

#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_multi_line_text_edit_item_delegate.h"

@interface AimDebuggerViewController () <TableViewMultiLineTextEditItemDelegate>
@end

@implementation AimDebuggerViewController {
  AimEligibilitySet _eligibilityStatus;
  NSString* _serverResponseSource;
  NSString* _srpInputMode;
  NSString* _base64Response;
  UITableViewDiffableDataSource<NSNumber*, TableViewItem*>* _dataSource;
}

- (void)viewDidLoad {
  [super viewDidLoad];
  self.title = @"AIM Eligibility Debugger";
  self.tableView.allowsSelection = YES;
  self.tableView.separatorStyle = UITableViewCellSeparatorStyleNone;
  [self loadModel];
}

#pragma mark - AimDebuggerConsumer

- (void)setEligibilityStatus:(AimEligibilitySet)status {
  _eligibilityStatus = status;
  [self updateSnapshot];
}

- (void)setServerResponse:(NSString*)base64Response {
  _base64Response = base64Response;
  [self updateSnapshot];
}

- (void)setResponseSource:(NSString*)source {
  _serverResponseSource = source;
  [self updateSnapshot];
}

- (void)setSrpInputMode:(NSString*)srpInputMode {
  _srpInputMode = srpInputMode;
  [self updateSnapshot];
}

#pragma mark - Actions

- (void)didTapRequestButton {
  [self.mutator didTapRequestServerEligibility];
}

- (void)didTapApplyButton {
  [self.mutator didTapApplyResponse:_base64Response];
}

- (void)didTapCopyButton {
  [self.mutator didTapCopyResponse:_base64Response];
}

- (void)didTapCopyViewLinkButton {
  [self.mutator didTapCopyViewLink:_base64Response];
}

- (void)didTapCopyDraftLinkButton {
  [self.mutator didTapCopyDraftLink];
}

#pragma mark - TableViewMultiLineTextEditItemDelegate

- (void)textViewItemDidChange:(TableViewMultiLineTextEditItem*)tableViewItem {
  _base64Response = tableViewItem.text;
}

#pragma mark - Private

- (void)loadModel {
  __weak __typeof(self) weakSelf = self;
  _dataSource = [[UITableViewDiffableDataSource alloc]
      initWithTableView:self.tableView
           cellProvider:^UITableViewCell*(UITableView* tableView,
                                          NSIndexPath* indexPath,
                                          TableViewItem* item) {
             return [weakSelf cellForTableView:tableView
                                          item:item
                                     indexPath:indexPath];
           }];

  RegisterTableViewCell<LegacyTableViewCell>(self.tableView);
  RegisterTableViewCell<TableViewMultiLineTextEditCell>(self.tableView);
  RegisterTableViewCell<TableViewTextButtonCell>(self.tableView);

  [self updateSnapshot];
}

- (void)updateSnapshot {
  NSDiffableDataSourceSnapshot<NSNumber*, TableViewItem*>* snapshot =
      [[NSDiffableDataSourceSnapshot alloc] init];

  [snapshot appendSectionsWithIdentifiers:@[
    @(AimDebuggerSectionStatus),
    @(AimDebuggerSectionDetails),
  ]];

  // Status Section
  TableViewDetailIconItem* statusItem = [[TableViewDetailIconItem alloc]
      initWithType:AimDebuggerItemStatusEligibility];
  statusItem.text = @"Overall Status";
  BOOL eligible = _eligibilityStatus.Has(AimEligibilityCheck::kIsEligible);
  statusItem.detailText = eligible ? @"Eligible" : @"Not Eligible";
  statusItem.iconImage =
      eligible ? SymbolTemplateWithPointSize(SymbolCheckmarkCircleFill, 18)
               : SymbolTemplateWithPointSize(SymbolXMarkCircleFill, 18);
  statusItem.iconTintColor = eligible ? [UIColor colorNamed:kGreenColor]
                                      : [UIColor colorNamed:kRedColor];
  [snapshot appendItemsWithIdentifiers:@[ statusItem ]
             intoSectionWithIdentifier:@(AimDebuggerSectionStatus)];

  if (!_eligibilityStatus.empty()) {
    TableViewDetailIconItem* policyItem =
        [[TableViewDetailIconItem alloc] initWithType:AimDebuggerItemPolicy];
    policyItem.text = @"AiModeSettings Policy";
    BOOL allowed =
        _eligibilityStatus.Has(AimEligibilityCheck::kIsEligibleByPolicy);
    policyItem.detailText = allowed ? @"Allowed" : @"Not Allowed";
    policyItem.iconImage =
        allowed ? SymbolTemplateWithPointSize(SymbolCheckmark, 18)
                : SymbolTemplateWithPointSize(SymbolXMark, 18);
    policyItem.iconTintColor = allowed ? [UIColor colorNamed:kGreenColor]
                                       : [UIColor colorNamed:kRedColor];

    TableViewDetailIconItem* dseItem =
        [[TableViewDetailIconItem alloc] initWithType:AimDebuggerItemDSE];
    dseItem.text = @"Default Search Engine";
    BOOL google = _eligibilityStatus.Has(AimEligibilityCheck::kIsEligibleByDse);
    dseItem.detailText = google ? @"Google" : @"Other";
    dseItem.iconImage = google
                            ? SymbolTemplateWithPointSize(SymbolCheckmark, 18)
                            : SymbolTemplateWithPointSize(SymbolXMark, 18);
    dseItem.iconTintColor = google ? [UIColor colorNamed:kGreenColor]
                                   : [UIColor colorNamed:kRedColor];

    TableViewDetailIconItem* serverItem =
        [[TableViewDetailIconItem alloc] initWithType:AimDebuggerItemServer];
    serverItem.text = @"Server Eligibility";
    BOOL serverEligible =
        _eligibilityStatus.Has(AimEligibilityCheck::kIsEligibleByServer);
    serverItem.detailText = serverEligible ? @"Eligible" : @"Not Eligible";
    serverItem.iconImage =
        serverEligible ? SymbolTemplateWithPointSize(SymbolCheckmark, 18)
                       : SymbolTemplateWithPointSize(SymbolXMark, 18);
    serverItem.iconTintColor = serverEligible ? [UIColor colorNamed:kGreenColor]
                                              : [UIColor colorNamed:kRedColor];

    TableViewDetailIconItem* cobrowseItem =
        [[TableViewDetailIconItem alloc] initWithType:AimDebuggerItemCobrowse];
    cobrowseItem.text = @"Co-Browse Eligible";
    BOOL cobrowseEligible =
        _eligibilityStatus.Has(AimEligibilityCheck::kIsCobrowseEligible);
    cobrowseItem.detailText = cobrowseEligible ? @"Eligible" : @"Not Eligible";
    cobrowseItem.iconImage =
        cobrowseEligible ? SymbolTemplateWithPointSize(SymbolCheckmark, 18)
                         : SymbolTemplateWithPointSize(SymbolXMark, 18);
    cobrowseItem.iconTintColor = cobrowseEligible
                                     ? [UIColor colorNamed:kGreenColor]
                                     : [UIColor colorNamed:kRedColor];

    TableViewDetailIconItem* fuseboxItem =
        [[TableViewDetailIconItem alloc] initWithType:AimDebuggerItemFusebox];
    fuseboxItem.text = @"Fusebox Eligibility";
    BOOL fuseboxEligible =
        _eligibilityStatus.Has(AimEligibilityCheck::kIsFuseboxEligible);
    fuseboxItem.detailText = fuseboxEligible ? @"Eligible" : @"Not Eligible";
    fuseboxItem.iconImage =
        fuseboxEligible ? SymbolTemplateWithPointSize(SymbolCheckmark, 18)
                        : SymbolTemplateWithPointSize(SymbolXMark, 18);
    fuseboxItem.iconTintColor = fuseboxEligible
                                    ? [UIColor colorNamed:kGreenColor]
                                    : [UIColor colorNamed:kRedColor];

    [snapshot appendItemsWithIdentifiers:@[
      policyItem, dseItem, serverItem, cobrowseItem, fuseboxItem
    ]
               intoSectionWithIdentifier:@(AimDebuggerSectionStatus)];
  }

  // Details Section
  TableViewDetailIconItem* sourceItem =
      [[TableViewDetailIconItem alloc] initWithType:AimDebuggerItemSource];
  sourceItem.text = @"Eligibility Response Source";
  sourceItem.detailText = _serverResponseSource ?: @"Unknown";

  TableViewDetailIconItem* srpInputModeItem = [[TableViewDetailIconItem alloc]
      initWithType:AimDebuggerItemSrpInputMode];
  srpInputModeItem.text = @"SRP Input Rules";
  srpInputModeItem.detailText = _srpInputMode ?: @"Unknown";

  TableViewMultiLineTextEditItem* responseItem =
      [[TableViewMultiLineTextEditItem alloc]
          initWithType:AimDebuggerItemResponse];
  responseItem.label = @"Eligibility Response";
  responseItem.text = _base64Response;
  responseItem.delegate = self;
  responseItem.editingEnabled = YES;

  TableViewTextButtonItem* requestItem = [[TableViewTextButtonItem alloc]
      initWithType:AimDebuggerItemActionRequest];
  requestItem.buttonText = @"Request";

  TableViewTextButtonItem* saveItem =
      [[TableViewTextButtonItem alloc] initWithType:AimDebuggerItemActionApply];
  saveItem.buttonText = @"Apply";

  TableViewTextButtonItem* copyItem =
      [[TableViewTextButtonItem alloc] initWithType:AimDebuggerItemActionCopy];
  copyItem.buttonText = @"Copy Response";

  TableViewTextButtonItem* viewItem =
      [[TableViewTextButtonItem alloc] initWithType:AimDebuggerItemActionView];
  viewItem.buttonText = @"Copy View Link";

  TableViewTextButtonItem* draftItem =
      [[TableViewTextButtonItem alloc] initWithType:AimDebuggerItemActionDraft];
  draftItem.buttonText = @"Copy Draft Link";

  [snapshot appendItemsWithIdentifiers:@[
    sourceItem, srpInputModeItem, responseItem, requestItem, saveItem, copyItem,
    viewItem, draftItem
  ]
             intoSectionWithIdentifier:@(AimDebuggerSectionDetails)];

  [_dataSource applySnapshot:snapshot animatingDifferences:NO];
}

- (UITableViewCell*)cellForTableView:(UITableView*)tableView
                                item:(TableViewItem*)item
                           indexPath:(NSIndexPath*)indexPath {
  AimDebuggerItemType itemType = (AimDebuggerItemType)item.type;
  switch (itemType) {
    case AimDebuggerItemResponse: {
      TableViewMultiLineTextEditCell* cell =
          DequeueTableViewCell<TableViewMultiLineTextEditCell>(tableView);
      [item configureCell:cell];
      return cell;
    }
    case AimDebuggerItemActionRequest:
    case AimDebuggerItemActionCopy:
    case AimDebuggerItemActionView:
    case AimDebuggerItemActionDraft:
    case AimDebuggerItemActionApply: {
      TableViewTextButtonCell* cell =
          DequeueTableViewCell<TableViewTextButtonCell>(tableView);
      [item configureCell:cell];
      cell.button.userInteractionEnabled = NO;
      return cell;
    }
    case AimDebuggerItemStatusEligibility:
    case AimDebuggerItemPolicy:
    case AimDebuggerItemDSE:
    case AimDebuggerItemServer:
    case AimDebuggerItemCobrowse:
    case AimDebuggerItemFusebox:
    case AimDebuggerItemSource:
    case AimDebuggerItemSrpInputMode:
    default: {
      LegacyTableViewCell* cell =
          DequeueTableViewCell<LegacyTableViewCell>(tableView);
      [item configureCell:cell];
      return cell;
    }
  }
}

- (void)tableView:(UITableView*)tableView
    didSelectRowAtIndexPath:(NSIndexPath*)indexPath {
  [tableView deselectRowAtIndexPath:indexPath animated:YES];
  TableViewItem* item = [_dataSource itemIdentifierForIndexPath:indexPath];
  AimDebuggerItemType itemType = (AimDebuggerItemType)item.type;

  switch (itemType) {
    case AimDebuggerItemActionRequest:
      [self didTapRequestButton];
      break;
    case AimDebuggerItemActionCopy:
      [self didTapCopyButton];
      break;
    case AimDebuggerItemActionView:
      [self didTapCopyViewLinkButton];
      break;
    case AimDebuggerItemActionDraft:
      [self didTapCopyDraftLinkButton];
      break;
    case AimDebuggerItemActionApply:
      [self didTapApplyButton];
      break;
    default:
      break;
  }
}

@end
