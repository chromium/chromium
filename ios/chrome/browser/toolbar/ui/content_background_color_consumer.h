// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TOOLBAR_UI_CONTENT_BACKGROUND_COLOR_CONSUMER_H_
#define IOS_CHROME_BROWSER_TOOLBAR_UI_CONTENT_BACKGROUND_COLOR_CONSUMER_H_

#import <UIKit/UIKit.h>

// Consumer of the background color of the content on screen (the web page or
// the NTP).
@protocol ContentBackgroundColorConsumer <NSObject>

// Sets the background color of the content on screen.
- (void)setContentBackgroundColor:(UIColor*)color;

@end

#endif  // IOS_CHROME_BROWSER_TOOLBAR_UI_CONTENT_BACKGROUND_COLOR_CONSUMER_H_
