// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/reader_mode/coordinator/reader_mode_blur_overlay_coordinator.h"

#import "ios/chrome/browser/reader_mode/ui/reader_mode_blur_overlay_view_controller.h"

@implementation ReaderModeBlurOverlayCoordinator {
  // View controller that displays the blur overlay.
  ReaderModeBlurOverlayViewController* _viewController;
}

#pragma mark - ChromeCoordinator

- (void)start {
  _viewController = [[ReaderModeBlurOverlayViewController alloc] init];
}

- (void)stop {
  _viewController = nil;
}

#pragma mark - Properties

- (UIViewController*)viewController {
  return _viewController;
}

#pragma mark - Public

- (void)animateInWithCompletion:(ProceduralBlock)completion {
  if (_viewController) {
    [_viewController animateInWithCompletion:completion];
  } else if (completion) {
    completion();
  }
}

@end
