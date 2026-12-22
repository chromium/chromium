// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/common/ui/util/dynamic_type_util.h"

UIFont* PreferredFontForTextStyleWithWeight(UIFontTextStyle style,
                                            UIFontWeight weight,
                                            std::optional<CGFloat> max_size) {
  // Use the point size of `style` at the default content size category as the
  // base size. `UIFontMetrics` scales the returned font for the content size
  // category in use, so a base size that already depends on that category
  // would be scaled twice.
  UITraitCollection* default_traits =
      [UITraitCollection traitCollectionWithPreferredContentSizeCategory:
                             UIContentSizeCategoryLarge];
  UIFontDescriptor* descriptor =
      [UIFontDescriptor preferredFontDescriptorWithTextStyle:style
                               compatibleWithTraitCollection:default_traits];
  UIFont* base_font = [UIFont systemFontOfSize:descriptor.pointSize
                                        weight:weight];
  UIFontMetrics* metrics = [UIFontMetrics metricsForTextStyle:style];
  if (max_size.has_value()) {
    return [metrics scaledFontForFont:base_font
                     maximumPointSize:max_size.value()];
  }
  return [metrics scaledFontForFont:base_font];
}

UIFont* PreferredFontForTextStyleWithMaxCategory(
    UIFontTextStyle style,
    UIContentSizeCategory currentCategory,
    UIContentSizeCategory maxCategory) {
  UIContentSizeCategory category =
      ContentSizeCategoryWithMaxCategory(currentCategory, maxCategory);
  return [UIFont preferredFontForTextStyle:style
             compatibleWithTraitCollection:
                 [UITraitCollection
                     traitCollectionWithPreferredContentSizeCategory:category]];
}

UIContentSizeCategory ContentSizeCategoryWithMaxCategory(
    UIContentSizeCategory currentCategory,
    UIContentSizeCategory maxCategory) {
  NSComparisonResult result =
      UIContentSizeCategoryCompareToCategory(currentCategory, maxCategory);
  return result == NSOrderedDescending ? maxCategory : currentCategory;
}
