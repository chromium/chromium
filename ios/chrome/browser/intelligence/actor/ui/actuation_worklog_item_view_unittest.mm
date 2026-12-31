// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_item_view.h"

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

using chrome_test_util::FindViewsByClass;

class ActuationWorklogItemViewTest : public PlatformTest {
 protected:
  ActuationWorklogItemViewTest()
      : item_view_([[ActuationWorklogItemView alloc] init]) {}

  // Returns the label of `item_view_` whose text contains `substring`, or nil
  // if there is none.
  UILabel* LabelContaining(NSString* substring) {
    for (UILabel* label in FindViewsByClass<UILabel>(item_view_)) {
      if ([label.text containsString:substring]) {
        return label;
      }
    }
    return nil;
  }

  // Returns whether the first occurrence of `substring` in `label` is bold, or
  // false if there is none.
  bool IsBold(UILabel* label, NSString* substring) const {
    NSUInteger index = [label.text rangeOfString:substring].location;
    if (index == NSNotFound) {
      ADD_FAILURE() << "Substring not found";
      return false;
    }
    UIFont* font = [label.attributedText attribute:NSFontAttributeName
                                           atIndex:index
                                    effectiveRange:nullptr];
    return font.fontDescriptor.symbolicTraits & UIFontDescriptorTraitBold;
  }

  ActuationWorklogItemView* item_view_;
};

// Tests that VoiceOver announces the title of a collapsible item as a button
// that expands or collapses the worklog, and not the title of other items.
TEST_F(ActuationWorklogItemViewTest, CollapsibleTitleAccessibility) {
  [item_view_
      configureWithItem:[ActuationWorklogItem simpleItemWithTitle:@"Started"]];
  UILabel* title = LabelContaining(@"Started");
  ASSERT_TRUE(title);
  EXPECT_FALSE(title.accessibilityTraits & UIAccessibilityTraitButton);
  EXPECT_EQ(UIAccessibilityExpandedStatusUnsupported,
            title.accessibilityExpandedStatus);

  item_view_.collapsible = YES;
  EXPECT_TRUE(title.accessibilityTraits & UIAccessibilityTraitButton);
  EXPECT_EQ(UIAccessibilityExpandedStatusExpanded,
            title.accessibilityExpandedStatus);

  item_view_.collapsed = YES;
  EXPECT_EQ(UIAccessibilityExpandedStatusCollapsed,
            title.accessibilityExpandedStatus);

  item_view_.collapsible = NO;
  EXPECT_FALSE(title.accessibilityTraits & UIAccessibilityTraitButton);
  EXPECT_EQ(UIAccessibilityExpandedStatusUnsupported,
            title.accessibilityExpandedStatus);
}

// Tests that the text of a freeform item is rendered as Markdown.
TEST_F(ActuationWorklogItemViewTest, RendersFreeformTextAsMarkdown) {
  [item_view_ configureWithItem:[ActuationWorklogItem
                                    freeformItemWithText:@"Found **2** items"]];

  UILabel* text = LabelContaining(@"Found");
  ASSERT_TRUE(text);
  EXPECT_NSEQ(@"Found 2 items", text.text);
  EXPECT_TRUE(IsBold(text, @"2"));
}

// Tests that links in freeform text are shown as bold text in the text color,
// not as links, as they can't be tapped.
TEST_F(ActuationWorklogItemViewTest, ShowsFreeformLinksAsBoldText) {
  [item_view_
      configureWithItem:
          [ActuationWorklogItem
              freeformItemWithText:@"Go to [example](https://example.com)"]];

  UILabel* text = LabelContaining(@"example");
  ASSERT_TRUE(text);
  EXPECT_NSEQ(@"Go to example", text.text);
  EXPECT_TRUE(IsBold(text, @"example"));
  NSRange link_range = [text.text rangeOfString:@"example"];
  EXPECT_NSEQ([UIColor colorNamed:kTextPrimaryColor],
              [text.attributedText attribute:NSForegroundColorAttributeName
                                     atIndex:link_range.location
                              effectiveRange:nullptr]);
  __block bool has_link = false;
  [text.attributedText
      enumerateAttribute:NSLinkAttributeName
                 inRange:NSMakeRange(0, text.attributedText.length)
                 options:0
              usingBlock:^(id value, NSRange range, BOOL* stop) {
                has_link |= (value != nil);
              }];
  EXPECT_FALSE(has_link);
}

// Tests that the freeform text of a labeled freeform item is rendered as
// Markdown, while its title is not.
TEST_F(ActuationWorklogItemViewTest, RendersLabeledFreeformTextAsMarkdown) {
  [item_view_
      configureWithItem:[ActuationWorklogItem
                            labeledFreeformItemWithTitle:@"**Help** needed"
                                                    text:@"Pick **one**"
                                                    icon:nil]];

  UILabel* text = LabelContaining(@"Pick");
  ASSERT_TRUE(text);
  EXPECT_NSEQ(@"Pick one", text.text);
  EXPECT_TRUE(IsBold(text, @"one"));
  UILabel* title = LabelContaining(@"Help");
  ASSERT_TRUE(title);
  EXPECT_NSEQ(@"**Help** needed", title.text);
}

// Tests that the subtitle of other items, such as the user's own replies, is
// shown as is.
TEST_F(ActuationWorklogItemViewTest, ShowsLabeledSubtitleAsIs) {
  [item_view_ configureWithItem:[ActuationWorklogItem
                                    labeledItemWithTitle:@"Step"
                                                subtitle:@"Use **this**"
                                                    icon:nil]];

  UILabel* subtitle = LabelContaining(@"Use");
  ASSERT_TRUE(subtitle);
  EXPECT_NSEQ(@"Use **this**", subtitle.text);
}

}  // namespace
