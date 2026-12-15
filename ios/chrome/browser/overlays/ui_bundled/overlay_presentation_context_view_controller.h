// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_OVERLAYS_UI_BUNDLED_OVERLAY_PRESENTATION_CONTEXT_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_OVERLAYS_UI_BUNDLED_OVERLAY_PRESENTATION_CONTEXT_VIEW_CONTROLLER_H_

#import <UIKit/UIKit.h>

// View controller that manages the presentation context upon which overlay UI
// is presented. While nothing is presented, this view controller's view has an
// empty frame; popovers anchored directly to `self.view` while its bounds are
// empty are re-anchored to the center of `presentingViewController.view`.
@interface OverlayPresentationContextViewController : UIViewController
@end

#endif  // IOS_CHROME_BROWSER_OVERLAYS_UI_BUNDLED_OVERLAY_PRESENTATION_CONTEXT_VIEW_CONTROLLER_H_
