// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/test/app/uikit_test_util.h"

#import <UIKit/UIKit.h>

#import "testing/gtest/include/gtest/gtest-spi.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace chrome_test_util {
namespace {

// Test fixture for UIKit test utility functions.
using UIKitTestUtilTest = PlatformTest;

// Tests that `FindViewById` matches the root view directly.
TEST_F(UIKitTestUtilTest, FindViewByIdFindsRootView) {
  UIView* root = [[UIView alloc] initWithFrame:CGRectZero];
  root.accessibilityIdentifier = @"root_id";

  UIView* found = FindViewById(root, @"root_id");
  EXPECT_EQ(found, root);
}

// Tests that `FindViewById` finds child and deeply nested subviews.
TEST_F(UIKitTestUtilTest, FindViewByIdFindsNestedSubviews) {
  UIView* root = [[UIView alloc] initWithFrame:CGRectZero];
  UIView* child = [[UIView alloc] initWithFrame:CGRectZero];
  child.accessibilityIdentifier = @"child_id";
  [root addSubview:child];

  UIView* grandchild = [[UIView alloc] initWithFrame:CGRectZero];
  grandchild.accessibilityIdentifier = @"grandchild_id";
  [child addSubview:grandchild];

  EXPECT_EQ(FindViewById(root, @"child_id"), child);
  EXPECT_EQ(FindViewById(root, @"grandchild_id"), grandchild);
}

// Tests that `FindViewById` returns nil when the view is not found.
TEST_F(UIKitTestUtilTest, FindViewByIdReturnsNilWhenNotFound) {
  UIView* root = [[UIView alloc] initWithFrame:CGRectZero];
  UIView* child = [[UIView alloc] initWithFrame:CGRectZero];
  child.accessibilityIdentifier = @"child_id";
  [root addSubview:child];

  EXPECT_EQ(FindViewById(root, @"non_existent_id"), nil);
}

// Tests that `FindViewById` returns the first matching view when duplicates
// exist.
TEST_F(UIKitTestUtilTest, FindViewByIdReturnsFirstMatchWhenDuplicatesExist) {
  UIView* root = [[UIView alloc] initWithFrame:CGRectZero];
  UIView* first_child = [[UIView alloc] initWithFrame:CGRectZero];
  first_child.accessibilityIdentifier = @"duplicate_id";
  [root addSubview:first_child];

  UIView* second_child = [[UIView alloc] initWithFrame:CGRectZero];
  second_child.accessibilityIdentifier = @"duplicate_id";
  [root addSubview:second_child];

  EXPECT_EQ(FindViewById(root, @"duplicate_id", /*expect_uniqueness=*/false),
            first_child);
  EXPECT_NONFATAL_FAILURE(FindViewById(root, @"duplicate_id"),
                          "at most 1 matching subview");
}

// Tests that `FindViewByClass` returns the first matching view of the given
// class (or nil if none exists), and `FindViewsByClass` returns all matching
// views in depth-first order.
TEST_F(UIKitTestUtilTest, FindViewByClass) {
  UIView* root = [[UIView alloc] initWithFrame:CGRectZero];
  UIView* container = [[UIView alloc] initWithFrame:CGRectZero];
  [root addSubview:container];

  UIButton* button1 = [[UIButton alloc] initWithFrame:CGRectZero];
  UIButton* button2 = [[UIButton alloc] initWithFrame:CGRectZero];
  [container addSubview:button1];
  [root addSubview:button2];

  EXPECT_EQ(FindViewByClass<UIButton>(container), button1);
  EXPECT_EQ(FindViewByClass<UIButton>(root, /*expect_uniqueness=*/false),
            button1);
  EXPECT_NONFATAL_FAILURE(FindViewByClass<UIButton>(root),
                          "at most 1 matching subview");
  EXPECT_EQ(FindViewByClass<UILabel>(root), nil);

  NSArray<UIButton*>* buttons = FindViewsByClass<UIButton>(root);
  ASSERT_EQ(buttons.count, 2u);
  EXPECT_EQ(buttons[0], button1);
  EXPECT_EQ(buttons[1], button2);

  ExpectSubviewCount<UIButton>(root, 2);
  ExpectUniqueSubview<UIButton>(container);
  ExpectNoSubview<UILabel>(root);
}

// Tests that `FindLabelWithText` returns the UILabel matching the given text,
// or nil if no label has that text.
TEST_F(UIKitTestUtilTest, FindLabelWithText) {
  UIView* root = [[UIView alloc] initWithFrame:CGRectZero];
  UILabel* label = [[UILabel alloc] initWithFrame:CGRectZero];
  label.text = @"Hello World";
  [root addSubview:label];

  EXPECT_EQ(FindLabelWithText(root, @"Hello World"), label);
  EXPECT_EQ(FindLabelWithText(root, @"Other"), nil);
}

// Tests that `FindViewWithPredicate` and `FindLabelWithText` enforce uniqueness
// by default when multiple views match, and return the first match when
// `expect_uniqueness` is false.
TEST_F(UIKitTestUtilTest, ExpectUniquenessOnPredicateAndLabelHelpers) {
  UIView* root = [[UIView alloc] initWithFrame:CGRectZero];
  UILabel* first_label = [[UILabel alloc] initWithFrame:CGRectZero];
  first_label.text = @"Duplicate";
  [root addSubview:first_label];

  UILabel* second_label = [[UILabel alloc] initWithFrame:CGRectZero];
  second_label.text = @"Duplicate";
  [root addSubview:second_label];

  BOOL (^is_label)(UIView*) = ^BOOL(UIView* candidate) {
    return [candidate isKindOfClass:[UILabel class]];
  };

  EXPECT_EQ(FindViewWithPredicate<UILabel>(root, is_label,
                                           /*expect_uniqueness=*/false),
            first_label);
  EXPECT_NONFATAL_FAILURE(FindViewWithPredicate<UILabel>(root, is_label),
                          "at most 1 matching subview");

  EXPECT_EQ(FindLabelWithText(root, @"Duplicate", /*expect_uniqueness=*/false),
            first_label);
  EXPECT_NONFATAL_FAILURE(FindLabelWithText(root, @"Duplicate"),
                          "at most 1 matching subview");
}

// Tests that `FindActionWithTitle` finds direct and nested actions, returns nil
// when not found, and enforces uniqueness by default.
TEST_F(UIKitTestUtilTest, FindActionWithTitle) {
  UIAction* top_action = [UIAction actionWithTitle:@"Top"
                                             image:nil
                                        identifier:nil
                                           handler:^(UIAction*){
                                           }];
  UIAction* nested_action = [UIAction actionWithTitle:@"Nested"
                                                image:nil
                                           identifier:nil
                                              handler:^(UIAction*){
                                              }];
  UIAction* duplicate_first = [UIAction actionWithTitle:@"Duplicate"
                                                  image:nil
                                             identifier:nil
                                                handler:^(UIAction*){
                                                }];
  UIAction* duplicate_second = [UIAction actionWithTitle:@"Duplicate"
                                                   image:nil
                                              identifier:nil
                                                 handler:^(UIAction*){
                                                 }];
  UIMenu* submenu = [UIMenu menuWithTitle:@"Submenu"
                                 children:@[ nested_action, duplicate_second ]];
  UIMenu* root_menu =
      [UIMenu menuWithTitle:@"Root"
                   children:@[ top_action, duplicate_first, submenu ]];

  EXPECT_EQ(FindActionWithTitle(root_menu, @"Top"), top_action);
  EXPECT_EQ(FindActionWithTitle(root_menu, @"Nested"), nested_action);
  EXPECT_EQ(FindActionWithTitle(root_menu, @"Missing"), nil);
  EXPECT_EQ(
      FindActionWithTitle(root_menu, @"Duplicate", /*expect_uniqueness=*/false),
      duplicate_first);
  EXPECT_NONFATAL_FAILURE(FindActionWithTitle(root_menu, @"Duplicate"),
                          "at most 1 matching UIAction");
}

// Tests that `FindActionWithId` finds direct and nested actions by
// accessibility identifier, returns nil when not found, and enforces uniqueness
// by default.
TEST_F(UIKitTestUtilTest, FindActionWithId) {
  UIAction* top_action = [UIAction actionWithTitle:@"Top"
                                             image:nil
                                        identifier:nil
                                           handler:^(UIAction*){
                                           }];
  top_action.accessibilityIdentifier = @"top_id";
  UIAction* nested_action = [UIAction actionWithTitle:@"Nested"
                                                image:nil
                                           identifier:nil
                                              handler:^(UIAction*){
                                              }];
  nested_action.accessibilityIdentifier = @"nested_id";
  UIAction* duplicate_first = [UIAction actionWithTitle:@"First"
                                                  image:nil
                                             identifier:nil
                                                handler:^(UIAction*){
                                                }];
  duplicate_first.accessibilityIdentifier = @"duplicate_id";
  UIAction* duplicate_second = [UIAction actionWithTitle:@"Second"
                                                   image:nil
                                              identifier:nil
                                                 handler:^(UIAction*){
                                                 }];
  duplicate_second.accessibilityIdentifier = @"duplicate_id";
  UIMenu* submenu = [UIMenu menuWithTitle:@"Submenu"
                                 children:@[ nested_action, duplicate_second ]];
  UIMenu* root_menu =
      [UIMenu menuWithTitle:@"Root"
                   children:@[ top_action, duplicate_first, submenu ]];

  EXPECT_EQ(FindActionWithId(root_menu, @"top_id"), top_action);
  EXPECT_EQ(FindActionWithId(root_menu, @"nested_id"), nested_action);
  EXPECT_EQ(FindActionWithId(root_menu, @"missing_id"), nil);
  EXPECT_EQ(FindActionWithId(root_menu, @"duplicate_id",
                             /*expect_uniqueness=*/false),
            duplicate_first);
  EXPECT_NONFATAL_FAILURE(FindActionWithId(root_menu, @"duplicate_id"),
                          "at most 1 matching UIAction");
}

}  // namespace
}  // namespace chrome_test_util
