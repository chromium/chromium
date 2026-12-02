// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/manual_fill/ui/manual_fill_summary_view_controller.h"

#import "base/apple/foundation_util.h"
#import "base/notreached.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/manual_fill_action.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/manual_fill_summary_item.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/manual_fill_summary_mutator.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_text_header_footer_item.h"
#import "ios/chrome/browser/shared/ui/table_view/content_configuration/table_view_cell_content_configuration.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_loading_view.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_utils.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"

namespace {

// Vertical spacing above and below grouped sections.
constexpr CGFloat kSectionHeaderHeight = 6.0;
constexpr CGFloat kSectionFooterHeight = 6.0;

// Section identifiers for the diffable data source.
enum class SectionIdentifier : NSInteger {
  kSummaryItems,
  kActions,
  kEmptyState,
};

// Boxes `section` as an `NSNumber` for the diffable data source snapshot.
NSNumber* SectionNumber(SectionIdentifier section) {
  return @(static_cast<NSInteger>(section));
}

// Dequeues and configures a cell for a summary item or footer action.
UITableViewCell* CellProvider(UITableView* table_view,
                              NSIndexPath* index_path,
                              NSObject* item) {
  UITableViewCell* cell =
      [TableViewCellContentConfiguration dequeueTableViewCell:table_view
                                                 forIndexPath:index_path];
  if (ManualFillSummaryItem* summary_item =
          base::apple::ObjCCast<ManualFillSummaryItem>(item)) {
    [summary_item configureCell:cell];
  } else if (ManualFillAction* action =
                 base::apple::ObjCCast<ManualFillAction>(item)) {
    [action configureCell:cell];
  } else {
    NOTREACHED();
  }
  return cell;
}

}  // namespace

@implementation ManualFillSummaryViewController {
  // Summary row items displayed in the primary grouped section.
  NSArray<ManualFillSummaryItem*>* _summaryItems;
  // Footer action items displayed in the bottom section.
  NSArray<ManualFillAction*>* _actions;
  // Localized empty-state text shown when `_summaryItems` is empty.
  NSString* _emptyStateMessage;
  // Accessibility identifier cached until `self.tableView` is loaded.
  NSString* _tableViewAccessibilityIdentifier;
  // Whether async data loading is currently in progress.
  BOOL _loading;
  // Active loading view placed on `self.tableView.backgroundView`.
  TableViewLoadingView* _loadingView;
  // Diffable data source backing `self.tableView`.
  UITableViewDiffableDataSource<NSNumber*, NSObject*>* _dataSource;
}

#pragma mark - Public

- (instancetype)init {
  return [super initWithStyle:ChromeTableViewStyle()];
}

#pragma mark - UIViewController

- (void)viewDidLoad {
  [super viewDidLoad];

  UIColor* backgroundColor;
  if (@available(iOS 26, *)) {
    backgroundColor = UIColor.clearColor;
  } else {
    backgroundColor = [UIColor colorNamed:kGroupedPrimaryBackgroundColor];
  }
  self.tableView.backgroundColor = backgroundColor;

  self.tableView.sectionHeaderTopPadding = 0;

  if (_tableViewAccessibilityIdentifier) {
    self.tableView.accessibilityIdentifier = _tableViewAccessibilityIdentifier;
  }

  [self loadModel];
}

#pragma mark - ManualFillSummaryConsumer

- (void)presentSummaryItems:(NSArray<ManualFillSummaryItem*>*)items {
  _summaryItems = [items copy];
  [self applySnapshotIfLoadedReloadingEmptyState:NO];
}

- (void)presentActions:(NSArray<ManualFillAction*>*)actions {
  _actions = [actions copy];
  [self applySnapshotIfLoadedReloadingEmptyState:NO];
}

- (void)setEmptyStateMessage:(NSString*)message {
  if (_emptyStateMessage == message ||
      [_emptyStateMessage isEqualToString:message]) {
    return;
  }
  _emptyStateMessage = [message copy];
  [self applySnapshotIfLoadedReloadingEmptyState:YES];
}

- (void)setLoading:(BOOL)loading {
  if (_loading == loading) {
    return;
  }
  _loading = loading;
  [self applySnapshotIfLoadedReloadingEmptyState:NO];
}

- (void)setTableViewAccessibilityIdentifier:(NSString*)identifier {
  if (_tableViewAccessibilityIdentifier == identifier ||
      [_tableViewAccessibilityIdentifier isEqualToString:identifier]) {
    return;
  }
  _tableViewAccessibilityIdentifier = [identifier copy];
  if (self.viewLoaded) {
    self.tableView.accessibilityIdentifier = _tableViewAccessibilityIdentifier;
  }
}

#pragma mark - UITableViewDelegate

- (void)tableView:(UITableView*)tableView
    didSelectRowAtIndexPath:(NSIndexPath*)indexPath {
  [tableView deselectRowAtIndexPath:indexPath animated:YES];
  NSObject* item = [_dataSource itemIdentifierForIndexPath:indexPath];
  if (ManualFillSummaryItem* summaryItem =
          base::apple::ObjCCast<ManualFillSummaryItem>(item)) {
    [self.mutator didSelectSummaryItemWithIdentifier:summaryItem.identifier];
  } else if (ManualFillAction* action =
                 base::apple::ObjCCast<ManualFillAction>(item)) {
    [self.mutator didSelectActionWithIdentifier:action.identifier];
  }
}

- (CGFloat)tableView:(UITableView*)tableView
    heightForHeaderInSection:(NSInteger)section {
  if ([self isEmptyStateSection:section]) {
    return UITableViewAutomaticDimension;
  }
  return kSectionHeaderHeight;
}

- (CGFloat)tableView:(UITableView*)tableView
    heightForFooterInSection:(NSInteger)section {
  if ([self isEmptyStateSection:section]) {
    return 0;
  }
  return kSectionFooterHeight;
}

- (UIView*)tableView:(UITableView*)tableView
    viewForHeaderInSection:(NSInteger)section {
  if ([self isEmptyStateSection:section]) {
    TableViewTextHeaderFooterView* header =
        DequeueTableViewHeaderFooter<TableViewTextHeaderFooterView>(tableView);
    [header setTitle:_emptyStateMessage];
    header.textLabel.font =
        [UIFont preferredFontForTextStyle:UIFontTextStyleBody];
    header.textLabel.adjustsFontForContentSizeCategory = YES;
    header.textLabel.textColor = [UIColor colorNamed:kTextSecondaryColor];
    return header;
  }
  return [[UIView alloc] initWithFrame:CGRectZero];
}

- (UIView*)tableView:(UITableView*)tableView
    viewForFooterInSection:(NSInteger)section {
  return [[UIView alloc] initWithFrame:CGRectZero];
}

#pragma mark - Private

// Returns whether `section` corresponds to `SectionIdentifier::kEmptyState`.
- (BOOL)isEmptyStateSection:(NSInteger)section {
  return [[_dataSource sectionIdentifierForIndex:section]
      isEqual:SectionNumber(SectionIdentifier::kEmptyState)];
}

// Configures the diffable data source and applies the initial snapshot.
- (void)loadModel {
  [TableViewCellContentConfiguration registerCellForTableView:self.tableView];
  RegisterTableViewHeaderFooter<TableViewTextHeaderFooterView>(self.tableView);

  _dataSource = [[UITableViewDiffableDataSource alloc]
      initWithTableView:self.tableView
           cellProvider:^UITableViewCell*(
               UITableView* tableView, NSIndexPath* indexPath, NSObject* item) {
             return CellProvider(tableView, indexPath, item);
           }];

  [self applySnapshotIfLoadedReloadingEmptyState:NO];
}

// Updates the loading view and rebuilds the diffable snapshot when ready.
// Reloads a surviving empty-state section only when `reloadEmptyState` is YES.
- (void)applySnapshotIfLoadedReloadingEmptyState:(BOOL)reloadEmptyState {
  if (!_dataSource) {
    return;
  }

  [self updateLoadingView];

  NSDiffableDataSourceSnapshot<NSNumber*, NSObject*>* snapshot =
      [[NSDiffableDataSourceSnapshot alloc] init];
  if (_loading) {
    [_dataSource applySnapshot:snapshot animatingDifferences:NO];
    return;
  }

  if (_summaryItems.count > 0) {
    NSNumber* summarySection = SectionNumber(SectionIdentifier::kSummaryItems);
    [snapshot appendSectionsWithIdentifiers:@[ summarySection ]];
    [snapshot appendItemsWithIdentifiers:_summaryItems
               intoSectionWithIdentifier:summarySection];
  } else if (_emptyStateMessage.length > 0) {
    NSNumber* emptySection = SectionNumber(SectionIdentifier::kEmptyState);
    [snapshot appendSectionsWithIdentifiers:@[ emptySection ]];
    // Header text is not part of the diffable section identity, so reload a
    // surviving empty-state section when `_emptyStateMessage` changed.
    if (reloadEmptyState &&
        [_dataSource.snapshot indexOfSectionIdentifier:emptySection] !=
            NSNotFound) {
      [snapshot reloadSectionsWithIdentifiers:@[ emptySection ]];
    }
  }
  if (_actions.count > 0) {
    NSNumber* actionsSection = SectionNumber(SectionIdentifier::kActions);
    [snapshot appendSectionsWithIdentifiers:@[ actionsSection ]];
    [snapshot appendItemsWithIdentifiers:_actions
               intoSectionWithIdentifier:actionsSection];
  }
  [_dataSource applySnapshot:snapshot animatingDifferences:NO];
}

// Synchronizes `self.tableView.backgroundView` with `_loading`.
- (void)updateLoadingView {
  if (_loading) {
    if (!_loadingView) {
      _loadingView =
          [[TableViewLoadingView alloc] initWithFrame:self.tableView.bounds
                                       loadingMessage:@""];
      self.tableView.backgroundView = _loadingView;
      [_loadingView startLoadingIndicator];
    }
  } else if (_loadingView) {
    [_loadingView stopLoadingIndicatorWithCompletion:nil];
    self.tableView.backgroundView = nil;
    _loadingView = nil;
  }
}

@end
