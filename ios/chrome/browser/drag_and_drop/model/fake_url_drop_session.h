// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_DRAG_AND_DROP_MODEL_FAKE_URL_DROP_SESSION_H_
#define IOS_CHROME_BROWSER_DRAG_AND_DROP_MODEL_FAKE_URL_DROP_SESSION_H_

#import <UIKit/UIKit.h>

// Fake `UIDropSession` for drag-and-drop URL handler unit tests.
@interface FakeURLDropSession : NSObject <UIDropSession>

// Items included in the drop session (`readonly` without `copy` to match
// `UIDragDropSession` under `-Wproperty-attribute-mismatch`; copied in init).
@property(nonatomic, readonly) NSArray<UIDragItem*>* items;
// URL returned by `loadObjectsOfClass:completion:`, or `nil` for empty results.
@property(nonatomic, strong) NSURL* loadedURL;
// Location returned by `locationInView:`, defaulting to `CGPointZero`.
@property(nonatomic, assign) CGPoint dropLocation;
// When `YES`, `loadObjectsOfClass:completion:` stores the completion block
// until `completeDeferredLoad` is called.
@property(nonatomic, assign) BOOL shouldDeferCompletion;
// Standard `UIDropSession` properties.
@property(nonatomic, assign) BOOL allowsMoveOperation;
@property(nonatomic, assign, getter=isRestrictedToDraggingApplication)
    BOOL restrictedToDraggingApplication;
@property(nonatomic, strong) id<UIDragSession> localDragSession;
@property(nonatomic, assign)
    UIDropSessionProgressIndicatorStyle progressIndicatorStyle;
@property(nonatomic, strong) NSProgress* progress;

// Initializes a fake drop session with `items` and an optional `loadedURL`.
- (instancetype)initWithItems:(NSArray<UIDragItem*>*)items
                    loadedURL:(NSURL*)loadedURL NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

// Invokes any completion block previously captured while
// `shouldDeferCompletion` was `YES`.
- (void)completeDeferredLoad;

@end

#endif  // IOS_CHROME_BROWSER_DRAG_AND_DROP_MODEL_FAKE_URL_DROP_SESSION_H_
