// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_READER_MODE_COORDINATOR_READER_MODE_BLUR_OVERLAY_COORDINATOR_H_
#define IOS_CHROME_BROWSER_READER_MODE_COORDINATOR_READER_MODE_BLUR_OVERLAY_COORDINATOR_H_

#import "base/ios/block_types.h"
#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/chrome_coordinator.h"

// Coordinator for displaying a blur overlay over the current context.
@interface ReaderModeBlurOverlayCoordinator : ChromeCoordinator

// The view controller displaying the blur overlay.
@property(nonatomic, strong, readonly) UIViewController* viewController;

// Animates the blur overlay in after `viewController` has been added to the
// view hierarchy, invoking `completion` when finished.
- (void)animateInWithCompletion:(ProceduralBlock)completion;

@end

#endif  // IOS_CHROME_BROWSER_READER_MODE_COORDINATOR_READER_MODE_BLUR_OVERLAY_COORDINATOR_H_
