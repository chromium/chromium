// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/test/app/uikit_test_util.h"

#import "base/apple/foundation_util.h"
#import "base/location.h"
#import "base/strings/sys_string_conversions.h"
#import "testing/gtest/include/gtest/gtest.h"

namespace chrome_test_util {
namespace {

// Recursively collects all `UIAction`s in `menu` and its submenus for which
// `predicate` returns YES into `found_actions`.
void CollectActionsWithPredicate(UIMenu* menu,
                                 BOOL (^predicate)(UIAction*),
                                 NSMutableArray<UIAction*>* found_actions) {
  for (UIMenuElement* element in menu.children) {
    if (UIAction* action = base::apple::ObjCCast<UIAction>(element)) {
      if (predicate(action)) {
        [found_actions addObject:action];
      }
    } else if (UIMenu* submenu = base::apple::ObjCCast<UIMenu>(element)) {
      CollectActionsWithPredicate(submenu, predicate, found_actions);
    }
  }
}

// Recursively searches `menu` and its submenus for a `UIAction` for which
// `predicate` returns YES. Returns the first matching action, or nil if not
// found. If `expect_uniqueness` is true, expects at most one matching action.
UIAction* FindActionWithPredicate(UIMenu* menu,
                                  BOOL (^predicate)(UIAction*),
                                  bool expect_uniqueness,
                                  const base::Location& location) {
  EXPECT_NE(menu, nil);
  EXPECT_NE(predicate, nil);
  NSMutableArray<UIAction*>* found_actions = [NSMutableArray array];
  CollectActionsWithPredicate(menu, predicate, found_actions);
  if (expect_uniqueness) {
    EXPECT_LE(found_actions.count, 1u)
        << "Menu " << base::SysNSStringToUTF8(menu.description)
        << " was expected to have at most 1 matching UIAction, but "
        << found_actions.count << " were found.\n"
        << location.ToString();
  }
  return found_actions.firstObject;
}

}  // namespace

UIWindowScene* GetAnyWindowScene() {
  UIWindowScene* scene = nil;
  for (UIScene* connectedScene in UIApplication.sharedApplication
           .connectedScenes) {
    scene = base::apple::ObjCCast<UIWindowScene>(connectedScene);
    if (scene) {
      return scene;
    }
  }

  return nil;
}

UILabel* FindLabelWithText(UIView* view,
                           NSString* text,
                           bool expect_uniqueness,
                           const base::Location& location) {
  EXPECT_NE(view, nil);
  EXPECT_NE(text, nil);
  return FindViewWithPredicate<UILabel>(
      view,
      ^BOOL(UIView* candidate) {
        UILabel* label = base::apple::ObjCCast<UILabel>(candidate);
        return [label.text isEqualToString:text];
      },
      expect_uniqueness, location);
}

UIAction* FindActionWithTitle(UIMenu* menu,
                              NSString* title,
                              bool expect_uniqueness,
                              const base::Location& location) {
  EXPECT_NE(title, nil);
  return FindActionWithPredicate(
      menu,
      ^BOOL(UIAction* action) {
        return [action.title isEqualToString:title];
      },
      expect_uniqueness, location);
}

UIAction* FindActionWithId(UIMenu* menu,
                           NSString* accessibility_id,
                           bool expect_uniqueness,
                           const base::Location& location) {
  EXPECT_NE(accessibility_id, nil);
  return FindActionWithPredicate(
      menu,
      ^BOOL(UIAction* action) {
        return
            [action.accessibilityIdentifier isEqualToString:accessibility_id];
      },
      expect_uniqueness, location);
}

bool IsSameDynamicColor(UIColor* color, UIColor* expected) {
  for (UIUserInterfaceStyle style :
       {UIUserInterfaceStyleLight, UIUserInterfaceStyleDark}) {
    UITraitCollection* traits =
        [UITraitCollection traitCollectionWithUserInterfaceStyle:style];
    if (![[color resolvedColorWithTraitCollection:traits]
            isEqual:[expected resolvedColorWithTraitCollection:traits]]) {
      return false;
    }
  }
  return true;
}

}  // namespace chrome_test_util
