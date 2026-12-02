// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/drag_and_drop/model/fake_url_drop_session.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

namespace {

using DropSessionLoadObjectsCompletionBlock =
    void (^)(NSArray<__kindof id<NSItemProviderReading>>* objects);

}  // namespace

@implementation FakeURLDropSession {
  DropSessionLoadObjectsCompletionBlock _pendingCompletion;
}

- (instancetype)initWithItems:(NSArray<UIDragItem*>*)items
                    loadedURL:(NSURL*)loadedURL {
  self = [super init];
  if (self) {
    _items = [items copy];
    _loadedURL = loadedURL;
    _dropLocation = CGPointZero;
    _progressIndicatorStyle = UIDropSessionProgressIndicatorStyleNone;
  }
  return self;
}

- (void)completeDeferredLoad {
  DropSessionLoadObjectsCompletionBlock completion = _pendingCompletion;
  _pendingCompletion = nil;
  if (completion) {
    completion(self.loadedURL ? @[ self.loadedURL ] : @[]);
  }
}

#pragma mark - UIDropSession

- (CGPoint)locationInView:(UIView*)view {
  return self.dropLocation;
}

- (BOOL)hasItemsConformingToTypeIdentifiers:
    (NSArray<NSString*>*)typeIdentifiers {
  return [typeIdentifiers containsObject:UTTypeURL.identifier];
}

- (BOOL)canLoadObjectsOfClass:(Class<NSItemProviderReading>)aClass {
  return aClass == [NSURL class];
}

- (NSProgress*)loadObjectsOfClass:(Class<NSItemProviderReading>)aClass
                       completion:
                           (DropSessionLoadObjectsCompletionBlock)completion {
  if (self.shouldDeferCompletion) {
    _pendingCompletion = [completion copy];
    return nil;
  }
  if (completion) {
    completion(self.loadedURL ? @[ self.loadedURL ] : @[]);
  }
  return nil;
}

@end
