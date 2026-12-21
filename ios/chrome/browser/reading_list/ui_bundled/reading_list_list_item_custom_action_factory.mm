// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_list_item_custom_action_factory.h"

#import "components/send_tab_to_self/features.h"
#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_list_item.h"
#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_list_item_accessibility_delegate.h"
#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_list_item_factory_delegate.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

#pragma mark - ReadingListCustomAction

// A custom item subclass that holds a reference to its ListItem.
@interface ReadingListCustomAction : UIAccessibilityCustomAction

// The reading list item.
@property(nonatomic, readonly, strong) id<ReadingListListItem> item;

- (instancetype)initWithName:(NSString*)name
                      target:(id)target
                    selector:(SEL)selector
                        item:(id<ReadingListListItem>)item
    NS_DESIGNATED_INITIALIZER;
- (instancetype)initWithName:(NSString*)name
                      target:(id)target
                    selector:(SEL)selector NS_UNAVAILABLE;
@end

@implementation ReadingListCustomAction
@synthesize item = _item;

- (instancetype)initWithName:(NSString*)name
                      target:(id)target
                    selector:(SEL)selector
                        item:(id<ReadingListListItem>)item {
  if ((self = [super initWithName:name target:target selector:selector])) {
    _item = item;
  }
  return self;
}

@end

#pragma mark - ReadingListListItemCustomActionFactory

@implementation ReadingListListItemCustomActionFactory
@synthesize accessibilityDelegate = _accessibilityDelegate;

- (NSArray<UIAccessibilityCustomAction*>*)customActionsForItem:
    (id<ReadingListListItem>)item {
  if ([self.accessibilityDelegate isEditing]) {
    return nil;
  }
  ReadingListCustomAction* toggleReadStatus = nil;
  if ([self.accessibilityDelegate isItemRead:item]) {
    toggleReadStatus = [[ReadingListCustomAction alloc]
        initWithName:l10n_util::GetNSString(
                         IDS_IOS_READING_LIST_MARK_UNREAD_BUTTON)
              target:self
            selector:@selector(markUnread:)
                item:item];
  } else {
    toggleReadStatus = [[ReadingListCustomAction alloc]
        initWithName:l10n_util::GetNSString(
                         IDS_IOS_READING_LIST_MARK_READ_BUTTON)
              target:self
            selector:@selector(markRead:)
                item:item];
  }

  NSMutableArray* customActions =
      [NSMutableArray arrayWithObjects:toggleReadStatus, nil];

  if (![self.incognitoDelegate isIncognitoForced]) {
    ReadingListCustomAction* openInNewTabAction =
        [[ReadingListCustomAction alloc]
            initWithName:l10n_util::GetNSString(
                             IDS_IOS_CONTENT_CONTEXT_OPENLINKNEWTAB)
                  target:self
                selector:@selector(openInNewTab:)
                    item:item];
    [customActions addObject:openInNewTabAction];
  }

  if ([self.incognitoDelegate isIncognitoAvailable]) {
    ReadingListCustomAction* openInNewIncognitoTabAction =
        [[ReadingListCustomAction alloc]
            initWithName:l10n_util::GetNSString(
                             IDS_IOS_CONTENT_CONTEXT_OPENLINKNEWINCOGNITOTAB)
                  target:self
                selector:@selector(openInNewIncognitoTab:)
                    item:item];
    [customActions addObject:openInNewIncognitoTabAction];
  }

  __weak __typeof(self) weakSelf = self;
  UIAccessibilityCustomAction* copyURLAction =
      [[UIAccessibilityCustomAction alloc]
           initWithName:l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_COPY)
          actionHandler:^BOOL(UIAccessibilityCustomAction* action) {
            return [weakSelf copyURLForItem:item];
          }];
  [customActions addObject:copyURLAction];



  if (send_tab_to_self::AreIOSTabRemindersEnabled()) {
    ReadingListCustomAction* remindAction = [[ReadingListCustomAction alloc]
        initWithName:l10n_util::GetNSString(
                         IDS_IOS_REMINDER_NOTIFICATIONS_SWIPE_ACTION_REMIND)
              target:self
            selector:@selector(remind:)
                item:item];
    [customActions addObject:remindAction];
  }

  return customActions;
}

- (BOOL)markRead:(ReadingListCustomAction*)action {
  [self.accessibilityDelegate markItemRead:action.item];
  return YES;
}

- (BOOL)markUnread:(ReadingListCustomAction*)action {
  [self.accessibilityDelegate markItemUnread:action.item];
  return YES;
}

- (BOOL)remind:(ReadingListCustomAction*)action {
  [self.accessibilityDelegate remindItem:action.item];
  return YES;
}

- (BOOL)openInNewTab:(ReadingListCustomAction*)action {
  if ([self.incognitoDelegate isIncognitoForced]) {
    return YES;
  }

  [self.accessibilityDelegate openItemInNewTab:action.item];
  return YES;
}

- (BOOL)openInNewIncognitoTab:(ReadingListCustomAction*)action {
  if (![self.incognitoDelegate isIncognitoAvailable]) {
    return YES;
  }

  [self.accessibilityDelegate openItemInNewIncognitoTab:action.item];
  return YES;
}

#pragma mark - Private

// Copies `item`'s URL via the accessibility delegate.
- (BOOL)copyURLForItem:(id<ReadingListListItem>)item {
  id<ReadingListListItemAccessibilityDelegate> accessibilityDelegate =
      self.accessibilityDelegate;
  if (!accessibilityDelegate) {
    return NO;
  }
  [accessibilityDelegate copyItemURL:item];
  return YES;
}

@end
