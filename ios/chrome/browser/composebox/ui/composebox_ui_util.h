// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_COMPOSEBOX_UI_COMPOSEBOX_UI_UTIL_H_
#define IOS_CHROME_BROWSER_COMPOSEBOX_UI_COMPOSEBOX_UI_UTIL_H_

#import <UIKit/UIKit.h>

#import "third_party/omnibox_proto/icon_resource_ids.pb.h"

// Default point size for active tool chip icons.
inline constexpr CGFloat kComposeboxToolChipIconPointSize = 14.0;

// Returns an image for the given icon resource ID with the given point size, or
// nil if the ID is unspecified or unknown.
UIImage* ImageForIconResourceId(omnibox::IconResourceIds icon_id,
                                CGFloat point_size);

#endif  // IOS_CHROME_BROWSER_COMPOSEBOX_UI_COMPOSEBOX_UI_UTIL_H_
