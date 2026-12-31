// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/ui/actuation_task_card_view.h"

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/common/ui/util/chrome_button.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

// Fake delegate implementing only the required methods.
@interface FakeTaskCardViewDelegate : NSObject <ActuationTaskCardViewDelegate>
@end

@implementation FakeTaskCardViewDelegate

- (void)taskCardViewDidTapActionButton:(ActuationTaskCardView*)view {
  // No-op.
}

- (void)taskCardView:(ActuationTaskCardView*)view
    didChangeCollapsedState:(BOOL)isCollapsed {
  // No-op.
}

@end

// Fake delegate that also records the tapped links.
@interface FakeLinkTaskCardViewDelegate : FakeTaskCardViewDelegate
@property(nonatomic, strong) NSURL* tappedURL;
@end

@implementation FakeLinkTaskCardViewDelegate

- (void)taskCardView:(ActuationTaskCardView*)view
    didTapLinkWithURL:(NSURL*)URL {
  self.tappedURL = URL;
}

@end

namespace {

NSString* const kTestURL = @"https://example.com";

class ActuationTaskCardViewTest : public PlatformTest {
 protected:
  // Returns a mock text item with `content_type` and `url`, or no link if `url`
  // is nil.
  UITextItem* MakeTextItem(UITextItemContentType content_type, NSString* url) {
    UITextItem* text_item = OCMClassMock([UITextItem class]);
    OCMStub([text_item contentType]).andReturn(content_type);
    OCMStub([text_item link]).andReturn(url ? [NSURL URLWithString:url] : nil);
    return text_item;
  }

  // Returns the card's subtitle text view.
  UITextView* SubtitleTextView() {
    return chrome_test_util::FindViewByClass<UITextView>(card_view_);
  }

  // Returns the action of the subtitle for a tap on `text_item`, given
  // `default_action_` as UIKit's default.
  UIAction* PrimaryAction(UITextItem* text_item) {
    UITextView* subtitle = SubtitleTextView();
    return [subtitle.delegate textView:subtitle
              primaryActionForTextItem:text_item
                         defaultAction:default_action_];
  }

  UIAction* default_action_ = [UIAction actionWithHandler:^(UIAction*){
      // No-op.
  }];
  ActuationTaskCardView* card_view_ =
      [[ActuationTaskCardView alloc] initWithTitle:@"title"
                                       buttonTitle:@"button_title"
                                       collapsible:NO];
};

// Tests that an attributed subtitle is shown, and hidden once empty.
TEST_F(ActuationTaskCardViewTest, ShowsAttributedSubtitle) {
  NSAttributedString* subtitle = [[NSAttributedString alloc]
      initWithString:@"subtitle_text"
          attributes:@{NSFontAttributeName : [UIFont boldSystemFontOfSize:20]}];

  card_view_.attributedSubtitle = subtitle;

  EXPECT_NSEQ(subtitle, card_view_.attributedSubtitle);
  ASSERT_TRUE(SubtitleTextView());
  EXPECT_FALSE(SubtitleTextView().hidden);

  card_view_.attributedSubtitle =
      [[NSAttributedString alloc] initWithString:@""];
  EXPECT_TRUE(SubtitleTextView().hidden);
}

// Tests that VoiceOver announces the title as a heading, skips the decorative
// header icon, and announces whether the chevron button expands or collapses
// the card.
TEST_F(ActuationTaskCardViewTest, Accessibility) {
  ActuationTaskCardView* card_view =
      [[ActuationTaskCardView alloc] initWithTitle:@"title"
                                       buttonTitle:@"button_title"
                                       collapsible:YES];
  card_view.headerIcon = [[UIImage alloc] init];

  NSArray<UILabel*>* labels =
      chrome_test_util::FindViewsByClass<UILabel>(card_view);
  NSUInteger title_count = 0;
  for (UILabel* label in labels) {
    if (![label.text isEqualToString:@"title"]) {
      continue;
    }
    ++title_count;
    EXPECT_TRUE(label.accessibilityTraits & UIAccessibilityTraitHeader);
  }
  EXPECT_GT(title_count, 0u);

  UIImageView* header_icon = nil;
  for (UIImageView* image_view in
           chrome_test_util::FindViewsByClass<UIImageView>(card_view)) {
    if (image_view.image == card_view.headerIcon) {
      header_icon = image_view;
    }
  }
  ASSERT_TRUE(header_icon);
  EXPECT_FALSE(header_icon.isAccessibilityElement);

  UIButton* chevron_button = nil;
  for (UIButton* button in chrome_test_util::FindViewsByClass<UIButton>(
           card_view)) {
    if (![button.accessibilityIdentifier
            isEqualToString:
                kActuationTaskCardActionButtonAccessibilityIdentifier]) {
      chevron_button = button;
    }
  }
  ASSERT_TRUE(chevron_button);
  EXPECT_NSEQ(@"title", chevron_button.accessibilityLabel);
  EXPECT_EQ(UIAccessibilityExpandedStatusCollapsed,
            chevron_button.accessibilityExpandedStatus);
  card_view.collapsed = NO;
  EXPECT_EQ(UIAccessibilityExpandedStatusExpanded,
            chevron_button.accessibilityExpandedStatus);
}

// Tests that a tapped link goes to the delegate, without a long-press menu.
TEST_F(ActuationTaskCardViewTest, ReportsTappedLink) {
  FakeLinkTaskCardViewDelegate* delegate =
      [[FakeLinkTaskCardViewDelegate alloc] init];
  card_view_.delegate = delegate;
  card_view_.attributedSubtitle = [[NSAttributedString alloc]
      initWithString:@"link_text"
          attributes:@{NSLinkAttributeName : [NSURL URLWithString:kTestURL]}];
  UITextItem* text_item = MakeTextItem(UITextItemContentTypeLink, kTestURL);

  UIAction* action = PrimaryAction(text_item);
  ASSERT_TRUE(action);
  [action performWithSender:nil target:nil];

  EXPECT_NSEQ([NSURL URLWithString:kTestURL], delegate.tappedURL);
  UITextView* subtitle = SubtitleTextView();
  EXPECT_FALSE([subtitle.delegate textView:subtitle
              menuConfigurationForTextItem:text_item
                               defaultMenu:[UIMenu menuWithChildren:@[]]]);
}

// Tests that taps on text items other than links have no action.
TEST_F(ActuationTaskCardViewTest, IgnoresTappedNonLink) {
  FakeLinkTaskCardViewDelegate* delegate =
      [[FakeLinkTaskCardViewDelegate alloc] init];
  card_view_.delegate = delegate;
  UITextItem* text_item = MakeTextItem(UITextItemContentTypeTag, kTestURL);

  EXPECT_FALSE(PrimaryAction(text_item));
}

// Tests that links without a URL have no action.
TEST_F(ActuationTaskCardViewTest, IgnoresTappedLinkWithoutURL) {
  FakeLinkTaskCardViewDelegate* delegate =
      [[FakeLinkTaskCardViewDelegate alloc] init];
  card_view_.delegate = delegate;
  UITextItem* text_item = MakeTextItem(UITextItemContentTypeLink, nil);

  EXPECT_FALSE(PrimaryAction(text_item));
}

// Tests that links have no action when the delegate doesn't handle them.
TEST_F(ActuationTaskCardViewTest, IgnoresLinksWithoutDelegateMethod) {
  FakeTaskCardViewDelegate* delegate = [[FakeTaskCardViewDelegate alloc] init];
  card_view_.delegate = delegate;
  UITextItem* text_item = MakeTextItem(UITextItemContentTypeLink, kTestURL);

  EXPECT_FALSE(PrimaryAction(text_item));
}

// Tests that the button icon is displayed by the action button, and removed
// once cleared.
TEST_F(ActuationTaskCardViewTest, ShowsButtonIcon) {
  ActuationTaskCardView* card_view =
      [[ActuationTaskCardView alloc] initWithTitle:@"title"
                                       buttonTitle:@"button_title"
                                       collapsible:NO];
  ChromeButton* button = chrome_test_util::FindViewById<ChromeButton>(
      card_view, kActuationTaskCardActionButtonAccessibilityIdentifier);
  ASSERT_TRUE(button);
  UIImage* icon =
      SymbolWithPointSize(SymbolSquareAndPencil, kSymbolActionPointSize);

  card_view.buttonIcon = icon;

  EXPECT_NSEQ(icon, card_view.buttonIcon);
  EXPECT_NE(button.configuration.image, nil);
  EXPECT_EQ(button.primaryButtonImage, PrimaryButtonImageCustom);

  card_view.buttonIcon = nil;

  EXPECT_EQ(card_view.buttonIcon, nil);
  EXPECT_EQ(button.configuration.image, nil);
  EXPECT_EQ(button.primaryButtonImage, PrimaryButtonImageNone);
}

// Tests that the footnote is shown only when it has text.
TEST_F(ActuationTaskCardViewTest, ShowsFootnoteWithText) {
  card_view_.attributedFootnote =
      [[NSAttributedString alloc] initWithString:@"footnote_text"];
  UILabel* label =
      chrome_test_util::FindLabelWithText(card_view_, @"footnote_text");
  ASSERT_TRUE(label);
  EXPECT_FALSE(label.hidden);

  card_view_.attributedFootnote = nil;
  EXPECT_TRUE(label.hidden);
}

}  // namespace
