// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/history/ui_bundled/history_entry_item.h"

#import "base/apple/foundation_util.h"
#import "base/hash/hash.h"
#import "components/history/core/browser/browsing_history_service.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/history/ui_bundled/history_entry_item_delegate.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_url_item.h"
#import "ios/chrome/browser/shared/ui/table_view/content_configuration/favicon_content_configuration.h"
#import "ios/chrome/browser/shared/ui/table_view/content_configuration/table_view_cell_content_configuration.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

namespace {
// Number of lines on which to display the title.
const NSInteger kNumberOfTitleLines = 2;
}  // namespace

@implementation HistoryEntryItem {
  // Delegate to perform custom accessibility actions.
  __weak id<HistoryEntryItemDelegate> _accessibilityDelegate;
}
@synthesize text = _text;
@synthesize detailText = _detailText;
@synthesize timeText = _timeText;
@synthesize URL = _URL;
@synthesize timestamp = _timestamp;
@synthesize allTimestamps = _allTimestamps;
@synthesize actorVisit = _actorVisit;

- (instancetype)initWithType:(NSInteger)type
       accessibilityDelegate:(id<HistoryEntryItemDelegate>)delegate {
  self = [super initWithType:type];
  if (self) {
    self.cellClass = [LegacyTableViewCell class];
    _accessibilityDelegate = delegate;
  }
  return self;
}

- (void)configureCell:(LegacyTableViewCell*)cell {
  [super configureCell:cell];

  TableViewCellContentConfiguration* configuration =
      [[TableViewCellContentConfiguration alloc] init];

  NSString* title = self.text;
  if (self.actorVisit) {
    CHECK(IsActorEnabled());
    // TODO(crbug.com/576310648): Replace this placeholder with the actor visit
    // UI specified in the UX specs.
    title = [@"(actor) " stringByAppendingString:title ?: @""];
  }
  configuration.title = title;
  configuration.titleNumberOfLines = kNumberOfTitleLines;
  configuration.subtitle = self.detailText;
  configuration.trailingText = self.timeText;

  FaviconContentConfiguration* faviconConfiguration =
      [[FaviconContentConfiguration alloc] init];
  faviconConfiguration.faviconAttributes = self.faviconAttributes;

  configuration.leadingConfiguration = faviconConfiguration;

  cell.contentConfiguration = configuration;

  cell.isAccessibilityElement = YES;
  cell.accessibilityLabel = configuration.accessibilityLabel;
  cell.accessibilityValue = configuration.accessibilityValue;
  cell.accessibilityCustomActions =
      _accessibilityDelegate.isEditing ? nil : self.accessibilityActions;
  cell.accessibilityTraits |= UIAccessibilityTraitButton;
}

- (LegacyTableViewCell*)cellForTableView:(UITableView*)tableView {
  [TableViewCellContentConfiguration legacyRegisterCellForTableView:tableView];
  return
      [TableViewCellContentConfiguration legacyDequeueTableViewCell:tableView];
}

#pragma mark - Accessibility

- (NSArray*)accessibilityActions {
  NSMutableArray<UIAccessibilityCustomAction*>* actions =
      [[NSMutableArray alloc] init];
  if (!_accessibilityDelegate ||
      [_accessibilityDelegate isHistoryDeletionAllowed]) {
    UIAccessibilityCustomAction* deleteAction =
        [[UIAccessibilityCustomAction alloc]
            initWithName:l10n_util::GetNSString(
                             IDS_HISTORY_ENTRY_ACCESSIBILITY_DELETE)
                  target:self
                selector:@selector(deleteHistoryEntry)];
    [actions addObject:deleteAction];
  }
  UIAccessibilityCustomAction* openInNewTabAction =
      [[UIAccessibilityCustomAction alloc]
          initWithName:l10n_util::GetNSString(
                           IDS_IOS_CONTENT_CONTEXT_OPENLINKNEWTAB)
                target:self
              selector:@selector(openInNewTab)];
  UIAccessibilityCustomAction* openInNewIncognitoTabAction =
      [[UIAccessibilityCustomAction alloc]
          initWithName:l10n_util::GetNSString(
                           IDS_IOS_CONTENT_CONTEXT_OPENLINKNEWINCOGNITOTAB)
                target:self
              selector:@selector(openInNewIncognitoTab)];
  UIAccessibilityCustomAction* copyURLAction =
      [[UIAccessibilityCustomAction alloc]
          initWithName:l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_COPY)
                target:self
              selector:@selector(copyURL)];
  [actions addObjectsFromArray:@[
    openInNewTabAction, openInNewIncognitoTabAction, copyURLAction
  ]];
  return actions;
}

- (void)deleteHistoryEntry {
  [_accessibilityDelegate historyEntryItemDidRequestDelete:self];
}

- (void)openInNewTab {
  [_accessibilityDelegate historyEntryItemDidRequestOpenInNewTab:self];
}

- (void)openInNewIncognitoTab {
  [_accessibilityDelegate historyEntryItemDidRequestOpenInNewIncognitoTab:self];
}

- (void)copyURL {
  [_accessibilityDelegate historyEntryItemDidRequestCopy:self];
}

#pragma mark - NSObject

- (BOOL)isEqualToHistoryEntryItem:(HistoryEntryItem*)item {
  return item && item.URL == self.URL && item.timestamp == self.timestamp &&
         item.actorVisit == self.actorVisit;
}

- (BOOL)isEqual:(id)object {
  if (self == object) {
    return YES;
  }

  if (![object isMemberOfClass:[HistoryEntryItem class]]) {
    return NO;
  }

  return [self isEqualToHistoryEntryItem:object];
}

- (NSUInteger)hash {
  return base::HashCombine(base::FastHash(self.URL.spec()),
                           self.timestamp.since_origin().InMicroseconds(),
                           static_cast<bool>(self.actorVisit));
}

@end
