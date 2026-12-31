// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_UI_ELEMENTS_BLUE_DOT_UTIL_H_
#define IOS_CHROME_BROWSER_SHARED_UI_ELEMENTS_BLUE_DOT_UTIL_H_

#import <UIKit/UIKit.h>

// Updates the layer mask of `view_to_mask` to punch a hole for a blue dot in
// its top trailing corner. `has_blue_dot` controls whether the mask is applied
// or removed.
void UpdateBlueDotMaskForView(UIView* view_to_mask, bool has_blue_dot);

// Creates, configures, and adds a blue dot view to the top trailing corner of
// `button`. The dot is inserted below the button's image view in the hierarchy
// if the button has one and no configuration, and on top of its subviews
// otherwise. Returns the created blue dot view.
UIView* ConfigureAndAddBlueDotView(UIButton* button);

#endif  // IOS_CHROME_BROWSER_SHARED_UI_ELEMENTS_BLUE_DOT_UTIL_H_
