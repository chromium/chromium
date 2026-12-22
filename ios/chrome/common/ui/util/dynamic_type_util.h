// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_COMMON_UI_UTIL_DYNAMIC_TYPE_UTIL_H_
#define IOS_CHROME_COMMON_UI_UTIL_DYNAMIC_TYPE_UTIL_H_

#import <UIKit/UIKit.h>

#import <optional>

// Returns a UIFont for the given `style` and `weight` that can be used with
// `adjustsFontForContentSizeCategory = YES` to allow a UILabel to automatically
// adjust to changes in the `preferredContentSizeCategory` trait. If `max_size`
// is given, the font doesn't scale beyond that point size.
UIFont* PreferredFontForTextStyleWithWeight(
    UIFontTextStyle style,
    UIFontWeight weight,
    std::optional<CGFloat> max_size = std::nullopt);

// Returns an UIFont* calculated by `style` and
// min(`currentCategory`,`maxCategory`).
UIFont* PreferredFontForTextStyleWithMaxCategory(
    UIFontTextStyle style,
    UIContentSizeCategory currentCategory,
    UIContentSizeCategory maxCategory);

// Returns min(`currentCategory`,`maxCategory`).
UIContentSizeCategory ContentSizeCategoryWithMaxCategory(
    UIContentSizeCategory currentCategory,
    UIContentSizeCategory maxCategory);

#endif  // IOS_CHROME_COMMON_UI_UTIL_DYNAMIC_TYPE_UTIL_H_
