// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/history/ui_bundled/base_history_view_controller.h"

#import <optional>

#import "base/apple/foundation_util.h"
#import "base/cancelable_callback.h"
#import "base/i18n/time_formatting.h"
#import "base/ios/ios_util.h"
#import "base/memory/raw_ptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"
#import "base/strings/sys_string_conversions.h"
#import "base/timer/elapsed_timer.h"
#import "components/browsing_data/core/browsing_data_utils.h"
#import "components/history/core/browser/features.h"
#import "components/strings/grit/components_strings.h"
#import "components/sync/base/data_type.h"
#import "components/sync/service/sync_service.h"
#import "components/url_formatter/elide_url.h"
#import "components/url_formatter/url_formatter.h"
#import "ios/chrome/app/tests_hook.h"
#import "ios/chrome/browser/drag_and_drop/model/drag_item_util.h"
#import "ios/chrome/browser/drag_and_drop/model/table_view_url_drag_drop_handler.h"
#import "ios/chrome/browser/history/ui_bundled/base_history_view_controller+subclassing.h"
#import "ios/chrome/browser/history/ui_bundled/history_entry_inserter.h"
#import "ios/chrome/browser/history/ui_bundled/history_entry_item.h"
#import "ios/chrome/browser/history/ui_bundled/history_menu_provider.h"
#import "ios/chrome/browser/history/ui_bundled/history_mutator.h"
#import "ios/chrome/browser/history/ui_bundled/history_table_view_controller_delegate.h"
#import "ios/chrome/browser/history/ui_bundled/history_ui_constants.h"
#import "ios/chrome/browser/history/ui_bundled/history_util.h"
#import "ios/chrome/browser/history/ui_bundled/public/history_presentation_delegate.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/keyboard/ui_bundled/UIKeyCommand+Chrome.h"
#import "ios/chrome/browser/metrics/model/new_tab_page_uma.h"
#import "ios/chrome/browser/net/model/crurl.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/shared/coordinator/alert/action_sheet_coordinator.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/quick_delete_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_link_header_footer_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_text_header_footer_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_text_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_text_link_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_url_item.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_favicon_data_source.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_navigation_controller_constants.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_utils.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/browser/window_activities/model/window_activity_helpers.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/favicon/favicon_view.h"
#import "ios/chrome/common/ui/table_view/table_view_cells_constants.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/navigation/referrer.h"
#import "ios/web/public/web_state.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "ui/strings/grit/ui_strings.h"

using history::BrowsingHistoryService;

namespace {
enum ItemType : NSInteger {
  kItemTypeHistoryEntry = kItemTypeEnumZero,
  kItemTypeEntriesStatus,
  kItemTypeEntriesStatusWithLink,
  kItemTypeActivityIndicator,
};

// State machine for the loading indicator.
enum class IndicatorState {
  IDLE,
  FETCHING_RESULTS,
  SHOWING_LOADING_INDICATOR,
  WAITING_FOR_RESULTS,
};

// Section identifier for the header (sync information) section.
const NSInteger kEntriesStatusSectionIdentifier = kSectionIdentifierEnumZero;
// Separation space between sections.
const CGFloat kSeparationSpaceBetweenSections = 9;

// Delay to observe before showing a loading indicator when fetching history.
static const base::TimeDelta kDelayUntilShowLoadingMessageMs =
    base::Milliseconds(300);
// Minimum delay to observe before removing the loading indicator. This avoids
// the loading indicator flashing in the screen.
static const base::TimeDelta kDelayUntilReadyToRemoveLoadingIndicatorsMs =
    base::Seconds(1);

}  // namespace

@interface BaseHistoryViewController () <
    HistoryEntryInserterDelegate,
    TableViewLinkHeaderFooterItemDelegate> {
  // Closure to request next page of history.
  base::OnceClosure _query_history_continuation;
  // The current status message for the tableView, it might be nil.
  NSString* _currentStatusMessage;
  // The current query for visible history entries.
  NSString* _currentQuery;
  // YES if there are no more history entries to load.
  BOOL _finishedLoading;
  // Handler for URL drag interactions.
  TableViewURLDragDropHandler* _dragDropHandler;

  // Results of the last query. Used to cache the information if it's not
  // possible to show it right away.
  std::vector<BrowsingHistoryService::HistoryEntry> _results;
  BrowsingHistoryService::QueryResultsInfo _queryResultsInfo;

  // Indicates the current state of the loading indicator.
  IndicatorState _indicatorState;

  // Callbacks for the loading indicator delayed tasks. Allows for them to be
  // canceled if results are displayed between callback runs.
  base::CancelableOnceCallback<void(void)> _maybeRemoveLoadingIndicatorTask;
  base::CancelableOnceCallback<void(void)> _displayLoadingIndicatorTask;

  std::optional<base::ElapsedTimer> _initialLoadTimer;
  // YES once `_initialLoadTimer` has been started, so that it is only ever
  // started once per controller lifetime.
  BOOL _initialLoadTimerStarted;
  // YES if deleting browser history is allowed by policy.
  BOOL _historyDeletionAllowed;
}
// YES if there are no results to show.
@property(nonatomic, assign) BOOL empty;
// YES if the history panel should show a notice about additional forms of
// browsing history.
@property(nonatomic, assign)
    BOOL shouldShowNoticeAboutOtherFormsOfBrowsingHistory;
// YES if there is an outstanding history query.
@property(nonatomic, assign, getter=isLoading) BOOL loading;
// NSMutableArray that holds all indexPaths for entries that will be filtered
// out by the search controller.
@property(nonatomic, strong)
    NSMutableArray<NSIndexPath*>* filteredOutEntriesIndexPaths;
// YES if the table should be filtered by the next received query result.
@property(nonatomic, assign) BOOL filterQueryResult;
// Object to manage insertion of history entries into the table view model.
@property(nonatomic, strong) HistoryEntryInserter* entryInserter;
@end

@implementation BaseHistoryViewController {
  raw_ptr<Browser> _browser;
  raw_ptr<history::BrowsingHistoryService> _historyService;
}

#pragma mark - Public

- (Browser*)browser {
  return _browser.get();
}

- (void)setBrowser:(Browser*)browser {
  _browser = browser;
}

- (history::BrowsingHistoryService*)historyService {
  return _historyService.get();
}

- (void)setHistoryService:(history::BrowsingHistoryService*)historyService {
  _historyService = historyService;
}

- (instancetype)init {
  if ((self = [super initWithStyle:ChromeTableViewStyle()])) {
    _indicatorState = IndicatorState::IDLE;
    _historyDeletionAllowed = YES;
  }
  return self;
}

- (void)detachFromBrowser {
  _initialLoadTimer.reset();
  // Clear C++ ivars.
  _browser = nullptr;
  _historyService = nullptr;

  // Cancel all pending callbacks related to loading indicator.
  [self cancelIndicatorCallbacks];
}

#pragma mark - ViewController Lifecycle.

- (void)viewDidLoad {
  [super viewDidLoad];
  [self loadModel];

  // TableView configuration
  self.tableView.rowHeight = UITableViewAutomaticDimension;
  self.tableView.sectionFooterHeight = 0.0;
  self.tableView.keyboardDismissMode = UIScrollViewKeyboardDismissModeOnDrag;
  self.tableView.allowsMultipleSelectionDuringEditing = YES;
  self.clearsSelectionOnViewWillAppear = NO;
  self.tableView.allowsMultipleSelection = YES;
  self.tableView.accessibilityIdentifier = kHistoryTableViewIdentifier;
  // Add a tableFooterView in order to hide the separator lines where there's no
  // history content.
  self.tableView.tableFooterView = [[UIView alloc] init];

  _dragDropHandler = [[TableViewURLDragDropHandler alloc] init];
  _dragDropHandler.origin = WindowActivityHistoryOrigin;
  _dragDropHandler.dragDataSource = self;
  self.tableView.dragDelegate = _dragDropHandler;
  self.tableView.dragInteractionEnabled = true;
}

#pragma mark - TableViewModel

- (void)loadModel {
  [super loadModel];
  // Add Status section, this section will always exist during the lifetime of
  // HistoryTableVC. Its content will be driven by `updateEntriesStatusMessage`.
  [self.tableViewModel
      addSectionWithIdentifier:kEntriesStatusSectionIdentifier];
  _entryInserter =
      [[HistoryEntryInserter alloc] initWithModel:self.tableViewModel];
  _entryInserter.delegate = self;
  _empty = YES;
}

#pragma mark - Subclassing properties

- (void)showHistoryMatchingQuery:(NSString*)query {
  _finishedLoading = NO;
  _currentQuery = query;
  [self fetchHistoryForQuery:query continuation:false];
}

- (void)filterResults:(NSMutableArray*)resultsItems
          searchQuery:(NSString*)searchQuery {
  if (([searchQuery length] > 0 &&
       [_currentQuery isEqualToString:searchQuery]) ||
      self.filterQueryResult) {
    // If in search mode, filter out entries that are not part of the
    // search result.
    [self filterForHistoryEntries:resultsItems];
    [self
        deleteItemsFromTableViewModelWithIndex:self.filteredOutEntriesIndexPaths
                      deleteItemsFromTableView:NO];
    // Clear all objects that were just deleted from the tableViewModel.
    [self.filteredOutEntriesIndexPaths removeAllObjects];
    self.filterQueryResult = NO;
  }
}

- (BOOL)checkEmptyHistory:
    (const std::vector<BrowsingHistoryService::HistoryEntry>&)results {
  return results.empty() && self.empty;
}

- (BOOL)shouldDisplayLoadingIndicator {
  return self.empty;
}

// Fetches history for search text `query`. If `query` is nil or the empty
// string, all history is fetched. If continuation is false, then the most
// recent results are fetched, otherwise the results more recent than the
// previous query will be returned.
- (void)fetchHistoryForQuery:(NSString*)query continuation:(BOOL)continuation {
  if (!self.browser || !self.historyService || !self.mutator) {
    return;
  }

  self.loading = YES;

  // If we've already requested the loading indicator to be shown, then don't
  // request again.
  BOOL waiting_for_results = _indicatorState != IndicatorState::IDLE;
  if ([self shouldDisplayLoadingIndicator] && !waiting_for_results) {
    // Cancel all pending callbacks related to loading indicator.
    [self cancelIndicatorCallbacks];

    // Wait for kDelayUntilShowLoadingMessageMs, before displaying the loading
    // indicator. If the query returns before, then the results are displayed.
    __weak __typeof(self) weakSelf = self;
    _displayLoadingIndicatorTask.Reset(base::BindOnce(^{
      [weakSelf displayLoadingIndicator];
    }));
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, _displayLoadingIndicatorTask.callback(),
        kDelayUntilShowLoadingMessageMs);
  }

  // If we were already waiting for results, then don't reset the state machine.
  if (!waiting_for_results) {
    _indicatorState = IndicatorState::FETCHING_RESULTS;
  }

  if (continuation) {
    DCHECK(_query_history_continuation);
    std::move(_query_history_continuation).Run();
    return;
  }
  _query_history_continuation.Reset();

  BOOL fetchAllHistory = !query || [query isEqualToString:@""];
  // Only the initial full-history load is measured. Starting a search before
  // the initial results arrive abandons the sample.
  if (fetchAllHistory && !_initialLoadTimerStarted) {
    _initialLoadTimerStarted = YES;
    _initialLoadTimer = base::ElapsedTimer();
  } else if (!fetchAllHistory) {
    _initialLoadTimer.reset();
  }
  [self.mutator queryHistoryWithSearchText:query];
}

- (void)updateTableViewAfterDeletingEntries {
  [self updateTableViewEmptyState];
}

- (void)updateTableViewEmptyState {
  // If only the header section remains, there are no history entries.
  if ([self.tableViewModel numberOfSections] == 1) {
    self.empty = YES;
    [self addEmptyTableViewBackground];
  }
  [self updateEntriesStatusMessageWithMessage:nil messageWillContainLink:NO];
}

- (void)addEmptyTableViewBackground {
  [self addEmptyTableViewWithImage:[UIImage imageNamed:@"history_empty"]
                             title:l10n_util::GetNSString(
                                       IDS_IOS_HISTORY_EMPTY_TITLE)
                          subtitle:l10n_util::GetNSString(
                                       IDS_IOS_HISTORY_EMPTY_MESSAGE)];
}

- (void)removeEmptyTableViewBackground {
  [self removeEmptyTableView];
}

#pragma mark - HistoryConsumer

// Tells the consumer that the result of a history query has been retrieved.
// Entries in `result` are already sorted.
- (void)historyQueryWasCompletedWithResults:
            (const std::vector<BrowsingHistoryService::HistoryEntry>&)results
                           queryResultsInfo:
                               (const BrowsingHistoryService::QueryResultsInfo&)
                                   queryResultsInfo
                        continuationClosure:
                            (base::OnceClosure)continuationClosure {
  if (!self.browser) {
    return;
  }

  self.loading = NO;
  _query_history_continuation = std::move(continuationClosure);

  // If history sync is enabled and there hasn't been a response from synced
  // history, try fetching again.
  syncer::SyncService* syncService =
      SyncServiceFactory::GetForProfile(self.browser->GetProfile());
  if (syncService &&
      syncService->GetActiveDataTypes().Has(
          syncer::HISTORY_DELETE_DIRECTIVES) &&
      queryResultsInfo.sync_timed_out) {
    [self showHistoryMatchingQuery:_currentQuery];
    return;
  }

  _results = results;
  _queryResultsInfo = queryResultsInfo;
  [self maybeUpdateUIWithResults];
}

- (void)showNoticeAboutOtherFormsOfBrowsingHistory:(BOOL)shouldShowNotice {
  self.shouldShowNoticeAboutOtherFormsOfBrowsingHistory = shouldShowNotice;
  // Update the history entries status message if there is no query in progress.
  if (!self.isLoading) {
    [self updateEntriesStatusMessageWithMessage:nil messageWillContainLink:NO];
  }
}

- (void)historyWasDeleted {
  // If history has been deleted, reload history filtering for the current
  // results. This only observes local changes to history, i.e. removing
  // history via delete browsing data.
  self.filterQueryResult = YES;
  [self showHistoryMatchingQuery:_currentQuery];
}

- (void)setHistoryDeletionAllowed:(BOOL)historyDeletionAllowed {
  if (_historyDeletionAllowed == historyDeletionAllowed) {
    return;
  }
  _historyDeletionAllowed = historyDeletionAllowed;
  if (!self.viewLoaded) {
    return;
  }
  // Force update a11y actions based on history deletion policy.
  TableViewModel<TableViewItem*>* tableViewModel = self.tableViewModel;
  for (int section = 0; section < [tableViewModel numberOfSections];
       section++) {
    if (![tableViewModel numberOfItemsInSection:section]) {
      continue;
    }
    NSInteger sectionIdentifier =
        [tableViewModel sectionIdentifierForSectionIndex:section];
    [self reconfigureCellsForItems:
              [tableViewModel itemsInSectionWithIdentifier:sectionIdentifier]];
  }
}

#pragma mark - HistoryEntryInserterDelegate

- (void)historyEntryInserter:(HistoryEntryInserter*)inserter
    didInsertItemAtIndexPath:(NSIndexPath*)indexPath {
  // NO-OP since [self.tableView reloadData] will be called after the inserter
  // has completed its updates.
}

- (void)historyEntryInserter:(HistoryEntryInserter*)inserter
     didInsertSectionAtIndex:(NSInteger)sectionIndex {
  // NO-OP since [self.tableView reloadData] will be called after the inserter
  // has completed its updates.
}

- (void)historyEntryInserter:(HistoryEntryInserter*)inserter
     didRemoveSectionAtIndex:(NSInteger)sectionIndex {
  // NO-OP since [self.tableView reloadData] will be called after the inserter
  // has completed its updates.
}

#pragma mark - HistoryEntryItemDelegate

- (BOOL)isHistoryDeletionAllowed {
  return _historyDeletionAllowed;
}

- (void)historyEntryItemDidRequestOpen:(HistoryEntryItem*)item {
  [self openURL:item.URL];
}

- (void)historyEntryItemDidRequestDelete:(HistoryEntryItem*)item {
  if (![self isHistoryDeletionAllowed]) {
    return;
  }
  NSInteger sectionIdentifier =
      [_entryInserter sectionIdentifierForTimestamp:item.timestamp];
  if ([self.tableViewModel hasSectionForSectionIdentifier:sectionIdentifier] &&
      [self.tableViewModel hasItem:item
           inSectionWithIdentifier:sectionIdentifier]) {
    NSIndexPath* indexPath = [self.tableViewModel indexPathForItem:item];
    [self.tableView selectRowAtIndexPath:indexPath
                                animated:NO
                          scrollPosition:UITableViewScrollPositionNone];
    [self deleteSelectedItemsFromHistory];
  }
}

- (void)historyEntryItemDidRequestCopy:(HistoryEntryItem*)item {
  [self.mutator copyURL:item.URL];
}

- (void)historyEntryItemDidRequestOpenInNewTab:(HistoryEntryItem*)item {
  [self openURLInNewTab:item.URL];
}

- (void)historyEntryItemDidRequestOpenInNewIncognitoTab:
    (HistoryEntryItem*)item {
  [self openURLInNewIncognitoTab:item.URL];
}

- (void)historyEntryItemShouldUpdateView:(HistoryEntryItem*)item {
  NSInteger sectionIdentifier =
      [_entryInserter sectionIdentifierForTimestamp:item.timestamp];
  // If the item is still in the model, reconfigure it.
  if ([self.tableViewModel hasSectionForSectionIdentifier:sectionIdentifier] &&
      [self.tableViewModel hasItem:item
           inSectionWithIdentifier:sectionIdentifier]) {
    [self reconfigureCellsForItems:@[ item ]];
  }
}

#pragma mark - TableViewLinkHeaderFooterItemDelegate

- (void)view:(TableViewLinkHeaderFooterView*)view didTapLinkURL:(CrURL*)URL {
  [self openURLInNewTab:URL.gurl];
}

#pragma mark - History Data Updates

// Deletes selected items from browser history and removes them from the
// tableView.
- (void)deleteSelectedItemsFromHistory {
  browsing_data::RecordDeleteBrowsingDataAction(
      browsing_data::DeleteBrowsingDataAction::kHistoryPageEntries);

  if (!self.browser || !self.historyService ||
      ![self isHistoryDeletionAllowed]) {
    return;
  }

  // Validate indexes of items to delete and abort if any have been made invalid
  // by a crossing actions (like query refresh or animations).
  NSArray* toDeleteIndexPaths = self.tableView.indexPathsForSelectedRows;
  for (NSIndexPath* indexPath in toDeleteIndexPaths) {
    if (![self.tableViewModel hasItemAtIndexPath:indexPath]) {
      return;
    }
  }

  // Delete items from Browser History.
  self.historyService->RemoveVisits(
      [self entriesForItemsAtIndexPaths:toDeleteIndexPaths]);

  // Delete items from `self.tableView` using performBatchUpdates.
  __weak __typeof(self) weakSelf = self;
  [self.tableView
      performBatchUpdates:^{
        [weakSelf deleteItemsFromTableViewModelWithIndex:toDeleteIndexPaths
                                deleteItemsFromTableView:YES];
      }
      completion:^(BOOL) {
        [weakSelf updateTableViewAfterDeletingEntries];
      }];
  base::RecordAction(base::UserMetricsAction("HistoryPage_RemoveSelected"));
}

// Returns the history entries for the items at `indexPaths`. If similar visits
// grouping is enabled, each entry contains all the timestamps of the similar
// visits, otherwise each entry contains just one timestamp.
- (std::vector<BrowsingHistoryService::HistoryEntry>)
    entriesForItemsAtIndexPaths:(NSArray<NSIndexPath*>*)indexPaths {
  std::vector<BrowsingHistoryService::HistoryEntry> entries;
  entries.reserve(indexPaths.count);
  for (NSIndexPath* indexPath in indexPaths) {
    HistoryEntryItem* object = base::apple::ObjCCastStrict<HistoryEntryItem>(
        [self.tableViewModel itemAtIndexPath:indexPath]);
    BrowsingHistoryService::HistoryEntry entry;
    entry.url = object.URL;
    if (base::FeatureList::IsEnabled(
            history::kBrowsingHistorySimilarVisitsGrouping)) {
      entry.all_timestamps = object.allTimestamps;
    } else {
      entry.all_timestamps[object.URL].insert(object.timestamp);
    }
    entries.push_back(entry);
  }
  return entries;
}

#pragma mark - UITableViewDelegate

- (CGFloat)tableView:(UITableView*)tableView
    heightForFooterInSection:(NSInteger)section {
  if ([self.tableViewModel sectionIdentifierForSectionIndex:section] ==
      kEntriesStatusSectionIdentifier) {
    return 0;
  }
  return kSeparationSpaceBetweenSections;
}

- (CGFloat)tableView:(UITableView*)tableView
    heightForHeaderInSection:(NSInteger)section {
  // Hide the status header if the currentStatusMessage is nil.
  if ([self.tableViewModel sectionIdentifierForSectionIndex:section] ==
          kEntriesStatusSectionIdentifier &&
      [_currentStatusMessage length] == 0) {
    return 0;
  }
  return UITableViewAutomaticDimension;
}

- (void)tableView:(UITableView*)tableView
    didSelectRowAtIndexPath:(NSIndexPath*)indexPath {
  DCHECK_EQ(tableView, self.tableView);
  TableViewItem* item = [self.tableViewModel itemAtIndexPath:indexPath];
  // Only navigate and record metrics if a kItemTypeHistoryEntry was selected.
  if (item.type == kItemTypeHistoryEntry) {
    HistoryEntryItem* historyItem =
        base::apple::ObjCCastStrict<HistoryEntryItem>(item);
    [self openURL:historyItem.URL];
  }
}

- (BOOL)tableView:(UITableView*)tableView
    canEditRowAtIndexPath:(NSIndexPath*)indexPath {
  TableViewItem* item = [self.tableViewModel itemAtIndexPath:indexPath];
  return (item.type == kItemTypeHistoryEntry);
}

- (UIContextMenuConfiguration*)tableView:(UITableView*)tableView
    contextMenuConfigurationForRowAtIndexPath:(NSIndexPath*)indexPath
                                        point:(CGPoint)point {
  // TODO(crbug.com/428177163): Remove this workaround when the underlying iOS
  // issue handling context menu presentation during an active drag/drop session
  // is resolved.
  if (tableView.hasActiveDrag || tableView.hasActiveDrop) {
    return nil;
  }
  if (![self.tableViewModel hasItemAtIndexPath:indexPath]) {
    // It's possible that indexPath is invalid due to crossing action (like
    // query refresh or animations).
    return nil;
  }
  if (indexPath.section ==
      [self.tableViewModel
          sectionForSectionIdentifier:kEntriesStatusSectionIdentifier]) {
    return nil;
  }

  HistoryEntryItem* entry = base::apple::ObjCCastStrict<HistoryEntryItem>(
      [self.tableViewModel itemAtIndexPath:indexPath]);
  UIView* cell = [self.tableView cellForRowAtIndexPath:indexPath];
  return [self.menuProvider contextMenuConfigurationForItem:entry
                                                   withView:cell];
}

#pragma mark - UITableViewDataSource

- (UIView*)tableView:(UITableView*)tableView
    viewForHeaderInSection:(NSInteger)section {
  UIView* view = [super tableView:tableView viewForHeaderInSection:section];
  NSInteger sectionIdentifier =
      [self.tableViewModel sectionIdentifierForSectionIndex:section];
  switch (sectionIdentifier) {
    case kEntriesStatusSectionIdentifier: {
      // Might be a different type of header.
      TableViewLinkHeaderFooterView* linkView =
          base::apple::ObjCCast<TableViewLinkHeaderFooterView>(view);
      linkView.delegate = self;
    } break;
    default:
      break;
  }
  return view;
}

- (UITableViewCell*)tableView:(UITableView*)tableView
        cellForRowAtIndexPath:(NSIndexPath*)indexPath {
  TableViewItem* item = [self.tableViewModel itemAtIndexPath:indexPath];
  if (item.type == kItemTypeHistoryEntry) {
    HistoryEntryItem* URLItem =
        base::apple::ObjCCastStrict<HistoryEntryItem>(item);
    if (!URLItem.faviconAttributes) {
      __weak __typeof(self) weakSelf = self;
      CrURL* crurl = [[CrURL alloc] initWithGURL:URLItem.URL];
      [self.imageDataSource
          faviconForPageURL:crurl
                 completion:^(FaviconAttributes* attributes, bool cached) {
                   [weakSelf didFetchFaviconAttributes:attributes
                                                cached:cached
                                                  item:URLItem
                                             indexPath:indexPath];
                 }];
    }
  }

  UITableViewCell* cellToReturn = [super tableView:tableView
                             cellForRowAtIndexPath:indexPath];
  cellToReturn.userInteractionEnabled = !(item.type == kItemTypeEntriesStatus);

  return cellToReturn;
}

#pragma mark - UIScrollViewDelegate

- (void)scrollViewDidScroll:(UIScrollView*)scrollView {
  if (_finishedLoading) {
    return;
  }

  CGFloat insetHeight =
      scrollView.contentInset.top + scrollView.contentInset.bottom;
  CGFloat contentViewHeight = scrollView.bounds.size.height - insetHeight;
  CGFloat contentHeight = scrollView.contentSize.height;
  CGFloat contentOffset = scrollView.contentOffset.y;
  CGFloat buffer = contentViewHeight;
  // If the scroll view is approaching the end of loaded history, try to fetch
  // more history. Do so when the content offset is greater than the content
  // height minus the view height, minus a buffer to start the fetch early.
  if (contentOffset > (contentHeight - contentViewHeight) - buffer &&
      !self.isLoading) {
    // If at end, try to grab more history.
    NSInteger lastSection = [self.tableViewModel numberOfSections] - 1;
    NSInteger lastItemIndex =
        [self.tableViewModel numberOfItemsInSection:lastSection] - 1;
    if (lastSection == 0 || lastItemIndex < 0) {
      return;
    }

    [self fetchHistoryForQuery:_currentQuery continuation:true];
  }
}

#pragma mark - TableViewURLDragDataSource

// Returns a wrapper object with URL and title to drag for the item at
// `indexPath` in `tableView`. Returns nil if item at `indexPath` is not
// draggable.
- (URLInfo*)tableView:(UITableView*)tableView
    URLInfoAtIndexPath:(NSIndexPath*)indexPath {
  TableViewItem* item = [self.tableViewModel itemAtIndexPath:indexPath];
  switch (item.type) {
    case kItemTypeHistoryEntry: {
      HistoryEntryItem* URLItem =
          base::apple::ObjCCastStrict<HistoryEntryItem>(item);
      return [[URLInfo alloc] initWithURL:URLItem.URL title:URLItem.text];
    }
    case kItemTypeEntriesStatus:
    case kItemTypeActivityIndicator:
    case kItemTypeEntriesStatusWithLink:
      break;
  }
  return nil;
}

#pragma mark - Private methods

// Called when a favicon is fetched.
- (void)didFetchFaviconAttributes:(FaviconAttributes*)attributes
                           cached:(bool)cached
                             item:(HistoryEntryItem*)item
                        indexPath:(NSIndexPath*)indexPath {
  item.faviconAttributes = attributes;
  if (!cached && attributes.faviconImage) {
    // Since the favicon fetch is asynchronous, `self.tableViewModel` may have
    // updated. Ensure `indexPath` is still valid for this item before updating.
    if (![self.tableViewModel hasItemAtIndexPath:indexPath] ||
        [self.tableViewModel itemAtIndexPath:indexPath] != item) {
      return;
    }
    LegacyTableViewCell* cell =
        base::apple::ObjCCastStrict<LegacyTableViewCell>(
            [self.tableView cellForRowAtIndexPath:indexPath]);
    if (!cell) {
      return;
    }
    // Even if Apple documentation hints toward reconfiguring the row instead
    // of just updating the cell, it creates a visible jank. Use the item
    // configuration method instead. See crbug.com/479692041 for more info.
    [item configureCell:cell];
  }
}

// Opens URL in a new non-incognito tab and dismisses the history view.
- (void)openURLInNewTab:(const GURL&)URL {
  base::RecordAction(
      base::UserMetricsAction("MobileHistoryPage_EntryLinkOpenNewTab"));
  UrlLoadParams params = UrlLoadParams::InNewTab(URL);
  __weak __typeof(self) weakSelf = self;
  [self.delegate dismissViewController:self
                        withCompletion:^{
                          [weakSelf
                              loadAndActivateTabFromHistoryWithParams:params
                                                            incognito:NO];
                        }];
}

// Opens URL in a new incognito tab and dismisses the history view.
- (void)openURLInNewIncognitoTab:(const GURL&)URL {
  base::RecordAction(base::UserMetricsAction(
      "MobileHistoryPage_EntryLinkOpenNewIncognitoTab"));
  UrlLoadParams params = UrlLoadParams::InNewTab(URL);
  params.in_incognito = YES;
  __weak __typeof(self) weakSelf = self;
  [self.delegate dismissViewController:self
                        withCompletion:^{
                          [weakSelf
                              loadAndActivateTabFromHistoryWithParams:params
                                                            incognito:YES];
                        }];
}

// Displays the loading indicator for a minimum of
// `kDelayUntilReadyToRemoveLoadingIndicatorsMs`.
- (void)displayLoadingIndicator {
  if (!self.loading) {
    return;  // UI has been updated in the meaning time.
  }

  CHECK_EQ(_indicatorState, IndicatorState::FETCHING_RESULTS);
  _indicatorState = IndicatorState::SHOWING_LOADING_INDICATOR;
  [self startLoadingIndicatorWithLoadingMessage:l10n_util::GetNSString(
                                                    IDS_HISTORY_NO_RESULTS)];
  __weak __typeof(self) weakSelf = self;
  _maybeRemoveLoadingIndicatorTask.Reset(base::BindOnce(^{
    [weakSelf maybeRemoveLoadingIndicator];
  }));
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, _maybeRemoveLoadingIndicatorTask.callback(),
      kDelayUntilReadyToRemoveLoadingIndicatorsMs);
}

// Attempts to remove the loading indicator. If the query has returned, then
// removes the loading indicator and updates the UI with the results. If the
// query hasn't returned, then no-op.
- (void)maybeRemoveLoadingIndicator {
  CHECK_EQ(_indicatorState, IndicatorState::SHOWING_LOADING_INDICATOR);
  _indicatorState = IndicatorState::WAITING_FOR_RESULTS;

  // If results have returned, then the UI is updated right away.
  [self maybeUpdateUIWithResults];
}

// Attempts to update the UI with results. If the loading indicator hasn't been
// shown for a minimum time, then no-op. If it has, then updates the UI with the
// results.
- (void)maybeUpdateUIWithResults {
  // Results will be shown at a later stage, when they have been loaded.
  if (self.loading) {
    return;
  }

  // Results will be shown at a later stage, when the loading indicator has been
  // shown enough time.
  if (_indicatorState == IndicatorState::SHOWING_LOADING_INDICATOR) {
    return;
  }

  CHECK(_indicatorState == IndicatorState::WAITING_FOR_RESULTS ||
        _indicatorState == IndicatorState::FETCHING_RESULTS);
  _indicatorState = IndicatorState::IDLE;

  // Cancel all pending callbacks related to loading indicator.
  [self cancelIndicatorCallbacks];

  // Remove the loading indicator if it's being displayed.
  [self stopLoadingIndicatorWithCompletion:nil];

  // If there are no results and no URLs have been loaded, report that no
  // history entries were found.
  if ([self checkEmptyHistory:_results]) {
    _initialLoadTimer.reset();
    [self addEmptyTableViewBackground];
    [self resetResults];
    return;
  }

  _finishedLoading = _queryResultsInfo.reached_beginning;
  self.empty = NO;
  [self removeEmptyTableViewBackground];

  // Header section should be updated outside of batch updates, otherwise
  // loading indicator removal will not be observed.
  [self updateEntriesStatusMessageWithMessage:nil messageWillContainLink:NO];

  NSMutableArray* resultsItems = [NSMutableArray array];
  NSString* searchQuery =
      [base::SysUTF16ToNSString(_queryResultsInfo.search_text) copy];

  // There should always be at least a header section present.
  DCHECK([[self tableViewModel] numberOfSections]);
  const BOOL isActorEnabled = IsActorEnabled();
  for (const BrowsingHistoryService::HistoryEntry& entry : _results) {
    HistoryEntryItem* item =
        [[HistoryEntryItem alloc] initWithType:kItemTypeHistoryEntry
                         accessibilityDelegate:self];
    item.text = [history::FormattedTitle(entry.title, entry.url) copy];
    item.detailText = base::SysUTF16ToNSString(
        url_formatter::
            FormatUrlForDisplayOmitSchemePathTrivialSubdomainsAndMobilePrefix(
                entry.url));
    item.timeText =
        [base::SysUTF16ToNSString(base::TimeFormatTimeOfDay(entry.time)) copy];
    item.URL = entry.url;
    item.timestamp = entry.time;
    item.allTimestamps = entry.all_timestamps;
    // Gate on `IsActorEnabled()` so actor visits are neither badged nor kept as
    // visually identical duplicate rows when the actor feature is disabled.
    item.actorVisit = entry.is_actor_visit && isActorEnabled;
    [resultsItems addObject:item];
  }

  UITableView* tableView = self.tableView;
  TableViewModel<TableViewItem*>* tableViewModel = self.tableViewModel;

  // Save the currently selected items before updating the model so their
  // selection state can be restored at their updated index paths after
  // `reloadData`.
  NSMutableArray<TableViewItem*>* selectedItems = [[NSMutableArray alloc] init];
  for (NSIndexPath* indexPath in tableView.indexPathsForSelectedRows) {
    if ([tableViewModel hasItemAtIndexPath:indexPath]) {
      [selectedItems addObject:[tableViewModel itemAtIndexPath:indexPath]];
    }
  }

  // There could be child classes that need to filter the results. Child classes
  // are responsible for implementing this method based on their needs.
  [self filterResults:resultsItems searchQuery:searchQuery];

  // Insert result items into the model.
  for (HistoryEntryItem* item in resultsItems) {
    [_entryInserter insertHistoryEntryItem:item];
  }

  [tableView reloadData];
  for (TableViewItem* item in selectedItems) {
    if ([tableViewModel hasItem:item]) {
      NSIndexPath* indexPath = [tableViewModel indexPathForItem:item];
      [tableView selectRowAtIndexPath:indexPath
                             animated:NO
                       scrollPosition:UITableViewScrollPositionNone];
    }
  }
  [self updateTableViewEmptyState];
  if (_initialLoadTimer.has_value()) {
    if (!self.empty) {
      // `reloadData` only invalidates the table view. `layoutIfNeeded` forces
      // cell creation so the sample reflects laid-out content.
      [tableView layoutIfNeeded];
      base::UmaHistogramTimes("IOS.HistoryPage.TimeToFirstVisibleContent",
                              _initialLoadTimer->Elapsed());
    }
    _initialLoadTimer.reset();
  }
  [self resetResults];
}

// Resets the results associated with the last query.
- (void)resetResults {
  _results.clear();
  _queryResultsInfo = {};
}

// Deletes all items in the tableView which indexes are included in indexArray,
// if `deleteItemsFromTableView` is YES this method needs to be run inside a
// performBatchUpdates block.
- (void)deleteItemsFromTableViewModelWithIndex:(NSArray*)indexArray
                      deleteItemsFromTableView:(BOOL)deleteItemsFromTableView {
  // Dismiss any context menu so it's not attached to a wrong row.
  [self.tableView.contextMenuInteraction dismissMenu];

  NSArray* sortedIndexPaths =
      [indexArray sortedArrayUsingSelector:@selector(compare:)];
  for (NSIndexPath* indexPath in [sortedIndexPaths reverseObjectEnumerator]) {
    NSInteger sectionIdentifier = [self.tableViewModel
        sectionIdentifierForSectionIndex:indexPath.section];
    NSInteger itemType = [self.tableViewModel itemTypeForIndexPath:indexPath];
    NSUInteger index =
        [self.tableViewModel indexInItemTypeForIndexPath:indexPath];
    [self.tableViewModel removeItemWithType:itemType
                  fromSectionWithIdentifier:sectionIdentifier
                                    atIndex:index];
  }
  if (deleteItemsFromTableView) {
    [self.tableView deleteRowsAtIndexPaths:indexArray
                          withRowAnimation:UITableViewRowAnimationNone];
  }

  // Remove any empty sections, except the header section.
  for (int section = self.tableView.numberOfSections - 1; section > 0;
       --section) {
    if (![self.tableViewModel numberOfItemsInSection:section]) {
      [_entryInserter removeSection:section];
      if (deleteItemsFromTableView) {
        [self.tableView deleteSections:[NSIndexSet indexSetWithIndex:section]
                      withRowAnimation:UITableViewRowAnimationAutomatic];
      }
    }
  }
}

// Selects all items in the tableView that are not included in entries.
- (void)filterForHistoryEntries:(NSArray*)entries {
  for (int section = 1; section < [self.tableViewModel numberOfSections];
       ++section) {
    NSInteger sectionIdentifier =
        [self.tableViewModel sectionIdentifierForSectionIndex:section];
    if ([self.tableViewModel
            hasSectionForSectionIdentifier:sectionIdentifier]) {
      NSArray* items =
          [self.tableViewModel itemsInSectionWithIdentifier:sectionIdentifier];
      for (id item in items) {
        HistoryEntryItem* historyItem =
            base::apple::ObjCCastStrict<HistoryEntryItem>(item);
        if (![entries containsObject:historyItem]) {
          NSIndexPath* indexPath =
              [self.tableViewModel indexPathForItem:historyItem];
          [self.filteredOutEntriesIndexPaths addObject:indexPath];
        }
      }
    }
  }
}

// Updates header section to provide relevant information about the currently
// displayed history entries. There should only ever be at most one item in this
// section.
- (void)updateEntriesStatusMessageWithMessage:(NSString*)message
                       messageWillContainLink:(BOOL)messageWillContainLink {
  // If the new message is the same as the old one, there's no need to do
  // anything else. Compare the objects since they might both be nil.
  if ([_currentStatusMessage isEqualToString:message] ||
      message == _currentStatusMessage) {
    return;
  }

  _currentStatusMessage = message;

  TableViewHeaderFooterItem* item = nil;
  if (messageWillContainLink) {
    TableViewLinkHeaderFooterItem* header =
        [[TableViewLinkHeaderFooterItem alloc]
            initWithType:kItemTypeEntriesStatusWithLink];
    header.text = message;
    header.urls = @[ [[CrURL alloc] initWithGURL:GURL(kHistoryMyActivityURL)] ];
    item = header;
  } else {
    TableViewTextHeaderFooterItem* header =
        [[TableViewTextHeaderFooterItem alloc]
            initWithType:kItemTypeEntriesStatus];
    header.text = message;
    item = header;
  }

  // Block to hold any tableView and model updates that will be performed.
  // Change the header then reload the section to have it taken into
  // account.
  void (^tableUpdates)(void) = ^{
    [self.tableViewModel setHeader:item
          forSectionWithIdentifier:kEntriesStatusSectionIdentifier];
    NSInteger sectionIndex = [self.tableViewModel
        sectionForSectionIdentifier:kEntriesStatusSectionIdentifier];
    [self.tableView reloadSections:[NSIndexSet indexSetWithIndex:sectionIndex]
                  withRowAnimation:UITableViewRowAnimationAutomatic];
  };
  [self.tableView performBatchUpdates:tableUpdates completion:nil];
}

#pragma mark - Helper Methods

// Cancels all the callbacks and as a result the tasks associated with showing
// the loading indicator. At some point, these callbacks were scheduled to run
// within a delayed task.
- (void)cancelIndicatorCallbacks {
  _maybeRemoveLoadingIndicatorTask.Cancel();
  _displayLoadingIndicatorTask.Cancel();
}

// Loads and opens a tab using `params`. If `incognito` is YES the tab will be
// opened in incognito mode.
- (void)loadAndActivateTabFromHistoryWithParams:(const UrlLoadParams&)params
                                      incognito:(BOOL)incognito {
  if (!self.browser) {
    return;
  }

  UrlLoadingBrowserAgent::FromBrowser(_browser)->Load(params);
  if (incognito) {
    [self.presentationDelegate showActiveIncognitoTabFromHistory];
  } else {
    [self.presentationDelegate showActiveRegularTabFromHistory];
  }
}

// Opens URL in the current tab and dismisses the history view.
- (void)openURL:(const GURL&)URL {
  if (!self.browser) {
    return;
  }
  web::WebState* currentWebState =
      self.browser->GetWebStateList()->GetActiveWebState();
  bool is_ntp =
      currentWebState && currentWebState->GetVisibleURL() == kChromeUINewTabURL;
  new_tab_page_uma::RecordNTPAction(
      self.browser->GetProfile()->IsOffTheRecord(), is_ntp,
      new_tab_page_uma::ACTION_OPENED_HISTORY_ENTRY);
  UrlLoadParams params = UrlLoadParams::InCurrentTab(URL);
  params.web_params.transition_type = ui::PAGE_TRANSITION_AUTO_BOOKMARK;
  params.load_strategy = self.loadStrategy;
  __weak __typeof(self) weakSelf = self;
  [self.delegate dismissViewController:self
                        withCompletion:^{
                          [weakSelf
                              loadAndActivateTabFromHistoryWithParams:params
                                                            incognito:NO];
                        }];
}

#pragma mark - UIAccessibilityAction

- (BOOL)accessibilityPerformEscape {
  [self.delegate dismissViewController:self];
  return YES;
}

#pragma mark - UIResponder

// To always be able to register key commands via -keyCommands, the VC must be
// able to become first responder.
- (BOOL)canBecomeFirstResponder {
  return YES;
}

- (NSArray*)keyCommands {
  return @[ UIKeyCommand.cr_close ];
}

- (void)keyCommand_close {
  base::RecordAction(base::UserMetricsAction(kMobileKeyCommandClose));
  [self.delegate dismissViewController:self];
}

#pragma mark - UIAdaptivePresentationControllerDelegate

- (void)presentationControllerWillDismiss:
    (UIPresentationController*)presentationController {
  // Method should be implemented by the child classes.
}

- (void)presentationControllerDidDismiss:
    (UIPresentationController*)presentationController {
  base::RecordAction(base::UserMetricsAction("IOSHistoryCloseWithSwipe"));
  // Call the delegate dismissViewController: to
  // clean up state and stop the Coordinator.
  [self.delegate dismissViewController:self];
}

- (NSMutableArray<NSIndexPath*>*)filteredOutEntriesIndexPaths {
  if (!_filteredOutEntriesIndexPaths) {
    _filteredOutEntriesIndexPaths = [[NSMutableArray alloc] init];
  }
  return _filteredOutEntriesIndexPaths;
}
@end
