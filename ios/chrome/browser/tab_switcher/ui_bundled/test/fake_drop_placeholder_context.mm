// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/test/fake_drop_placeholder_context.h"

@implementation FakeDropPlaceholderContext

#pragma mark - UICollectionViewDropPlaceholderContext

- (UIDragItem*)dragItem {
  return nil;
}

- (BOOL)commitInsertionWithDataSourceUpdates:
    (void(NS_NOESCAPE ^)(NSIndexPath* insertionIndexPath))dataSourceUpdates {
  return NO;
}

- (BOOL)deletePlaceholder {
  self.placeholderDeleted = YES;
  return YES;
}

- (void)setNeedsCellUpdate {
  // No-op.
}

#pragma mark - UIDragAnimating

- (void)addAnimations:(void (^)(void))animations {
  // No-op.
}

- (void)addCompletion:
    (void (^)(UIViewAnimatingPosition finalPosition))completion {
  // No-op.
}

@end
