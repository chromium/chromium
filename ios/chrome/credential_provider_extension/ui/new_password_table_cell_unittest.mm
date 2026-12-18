// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/credential_provider_extension/ui/new_password_table_cell.h"

#import "base/apple/foundation_util.h"
#import "testing/platform_test.h"

namespace {

constexpr CGFloat kWindowWidth = 375.0;
constexpr CGFloat kWindowHeight = 667.0;
constexpr CGFloat kInitialCellHeight = 120.0;
constexpr CGFloat kLayoutTolerance = 1.0;

// Applies `category` to `window` and `cell` and re-lays out `cell` at
// `kWindowWidth`.
void LayoutCellForCategory(UIWindow* window,
                           NewPasswordTableCell* cell,
                           UIContentSizeCategory category) {
  window.traitOverrides.preferredContentSizeCategory = category;
  cell.traitOverrides.preferredContentSizeCategory = category;
  [window updateTraitsIfNeeded];
  [cell updateTraitsIfNeeded];
  CGSize fitting_size = [cell.contentView
        systemLayoutSizeFittingSize:CGSizeMake(
                                        kWindowWidth,
                                        UILayoutFittingCompressedSize.height)
      withHorizontalFittingPriority:UILayoutPriorityRequired
            verticalFittingPriority:UILayoutPriorityFittingSizeLevel];
  cell.frame = CGRectMake(0, 0, kWindowWidth, fitting_size.height);
  [cell setNeedsLayout];
  [cell layoutIfNeeded];
}

// Verifies that `text_stack_view`, `title_label`, and `text_field` use the
// compact horizontal layout within `content_view` for non-accessibility content
// size categories.
void ExpectHorizontalLayout(UIStackView* text_stack_view,
                            UILabel* title_label,
                            UITextField* text_field,
                            UIView* content_view) {
  EXPECT_EQ(text_stack_view.axis, UILayoutConstraintAxisHorizontal);
  EXPECT_EQ(text_field.textAlignment, NSTextAlignmentRight);
  CGRect title_frame = [title_label convertRect:title_label.bounds
                                         toView:content_view];
  CGRect field_frame = [text_field convertRect:text_field.bounds
                                        toView:content_view];
  EXPECT_GT(CGRectGetWidth(title_frame), 0.0);
  EXPECT_GT(CGRectGetWidth(field_frame), 0.0);
  EXPECT_LE(CGRectGetMaxX(title_frame),
            CGRectGetMinX(field_frame) + kLayoutTolerance);
}

// Verifies that `text_stack_view`, `title_label`, and `text_field` use the
// stacked vertical layout within `content_view` for accessibility content size
// categories.
void ExpectVerticalLayout(UIStackView* text_stack_view,
                          UILabel* title_label,
                          UITextField* text_field,
                          UIView* content_view) {
  EXPECT_EQ(text_stack_view.axis, UILayoutConstraintAxisVertical);
  EXPECT_EQ(text_field.textAlignment, NSTextAlignmentLeft);
  CGRect title_frame = [title_label convertRect:title_label.bounds
                                         toView:content_view];
  CGRect field_frame = [text_field convertRect:text_field.bounds
                                        toView:content_view];
  EXPECT_GT(CGRectGetHeight(title_frame), 0.0);
  EXPECT_GT(CGRectGetHeight(field_frame), 0.0);
  EXPECT_GE(CGRectGetMinY(field_frame),
            CGRectGetMaxY(title_frame) - kLayoutTolerance);
}

class NewPasswordTableCellTest : public PlatformTest {};

// Tests that `NewPasswordTableCell` switches its stack axis, alignment, and
// laid-out frames when the preferred content size category crosses the
// accessibility threshold.
TEST_F(NewPasswordTableCellTest, UpdatesLayoutForAccessibilityContentSize) {
  UIWindow* window = [[UIWindow alloc]
      initWithFrame:CGRectMake(0, 0, kWindowWidth, kWindowHeight)];
  UIViewController* root_view_controller = [[UIViewController alloc] init];
  window.rootViewController = root_view_controller;
  [window makeKeyAndVisible];

  NewPasswordTableCell* cell =
      [[NewPasswordTableCell alloc] initWithStyle:UITableViewCellStyleDefault
                                  reuseIdentifier:NewPasswordTableCell.reuseID];
  [cell setCellType:NewPasswordTableCellTypePassword];
  UITextField* text_field = cell.textField;
  UIView* content_view = cell.contentView;
  text_field.text = @"correct-horse-battery";
  cell.frame = CGRectMake(0, 0, kWindowWidth, kInitialCellHeight);
  [root_view_controller.view addSubview:cell];

  UIStackView* text_stack_view =
      base::apple::ObjCCastStrict<UIStackView>(text_field.superview);
  NSArray<UIView*>* arranged_subviews = text_stack_view.arrangedSubviews;
  ASSERT_EQ(arranged_subviews.count, 2u);
  UILabel* title_label =
      base::apple::ObjCCastStrict<UILabel>(arranged_subviews[0]);

  for (UIContentSizeCategory category in @[
         UIContentSizeCategoryLarge,
         UIContentSizeCategoryExtraExtraExtraLarge,
       ]) {
    SCOPED_TRACE(category.UTF8String);
    LayoutCellForCategory(window, cell, category);
    ExpectHorizontalLayout(text_stack_view, title_label, text_field,
                           content_view);
  }

  for (UIContentSizeCategory category in @[
         UIContentSizeCategoryAccessibilityMedium,
         UIContentSizeCategoryAccessibilityLarge,
       ]) {
    SCOPED_TRACE(category.UTF8String);
    LayoutCellForCategory(window, cell, category);
    ExpectVerticalLayout(text_stack_view, title_label, text_field,
                         content_view);
  }

  for (UIContentSizeCategory category in @[
         UIContentSizeCategoryExtraExtraExtraLarge,
         UIContentSizeCategoryLarge,
       ]) {
    SCOPED_TRACE(category.UTF8String);
    LayoutCellForCategory(window, cell, category);
    ExpectHorizontalLayout(text_stack_view, title_label, text_field,
                           content_view);
  }

  window.rootViewController = nil;
  window.hidden = YES;
}

}  // namespace
