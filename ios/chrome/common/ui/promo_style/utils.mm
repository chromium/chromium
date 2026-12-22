// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/common/ui/promo_style/utils.h"

#import "ios/chrome/common/ui/util/dynamic_type_util.h"
#import "ios/chrome/common/ui/util/ui_util.h"

UIFontTextStyle GetTitleLabelFontTextStyle(UIViewController* view_controller) {
  UIViewController* presenter = view_controller.presentingViewController
                                    ? view_controller.presentingViewController
                                    : view_controller;
  BOOL accessibility_category = UIContentSizeCategoryIsAccessibilityCategory(
      presenter.traitCollection.preferredContentSizeCategory);
  if (accessibility_category) {
    return UIFontTextStyleTitle2;
  }
  if (IsRegularXRegularSizeClass(presenter.traitCollection)) {
    return UIFontTextStyleTitle1;
  }
  return UIFontTextStyleLargeTitle;
}

UIFont* GetFRETitleFont(UIFontTextStyle text_style) {
  return PreferredFontForTextStyleWithWeight(text_style, UIFontWeightBold);
}

