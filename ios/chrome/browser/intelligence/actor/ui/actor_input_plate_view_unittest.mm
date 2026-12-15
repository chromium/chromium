// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/ui/actor_input_plate_view.h"

#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_constants.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util.h"

// Fake delegate recording the calls it receives.
@interface FakeActorInputPlateViewDelegate
    : NSObject <ActorInputPlateViewDelegate>
@property(nonatomic, assign) NSInteger sendCount;
@property(nonatomic, copy) NSString* lastText;
// The plate's `text` at the time of the last notification.
@property(nonatomic, copy) NSString* textWhenNotified;
@end

@implementation FakeActorInputPlateViewDelegate
- (void)actorInputPlateView:(ActorInputPlateView*)inputPlateView
                didSendText:(NSString*)text {
  _sendCount++;
  _lastText = text;
  _textWhenNotified = inputPlateView.text;
}
@end

namespace {

using chrome_test_util::FindViewById;

// Sendable and whitespace-only inputs. `kSendableText` is padded to check that
// the payload is trimmed to `kTrimmedText`.
NSString* const kSendableText = @"  Yes  ";
NSString* const kTrimmedText = @"Yes";
NSString* const kWhitespaceText = @" \n\t ";

class ActorInputPlateViewTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    view_ = [[ActorInputPlateView alloc] init];
    delegate_ = [[FakeActorInputPlateViewDelegate alloc] init];
    view_.delegate = delegate_;
  }

  // Returns the send button inside `view_`.
  UIButton* SendButton() {
    return FindViewById<UIButton>(
        view_, kActorInputPlateSendButtonAccessibilityIdentifier);
  }

  // Returns the text field inside `view_`.
  UITextField* TextField() {
    return FindViewById<UITextField>(
        view_, kActorInputPlateTextFieldAccessibilityIdentifier);
  }

  // Simulates the user typing `text`, replacing any existing text.
  void Type(NSString* text) {
    UITextField* text_field = TextField();
    text_field.text = text;
    [text_field sendActionsForControlEvents:UIControlEventEditingChanged];
  }

  ActorInputPlateView* view_ = nil;
  FakeActorInputPlateViewDelegate* delegate_ = nil;
};

// Tests that the send button is enabled only for non-whitespace text.
TEST_F(ActorInputPlateViewTest, SendEnabledOnlyForNonWhitespaceText) {
  ASSERT_NE(SendButton(), nil);
  EXPECT_FALSE(SendButton().enabled);
  Type(kWhitespaceText);
  EXPECT_FALSE(SendButton().enabled);
  Type(kSendableText);
  EXPECT_TRUE(SendButton().enabled);
}

// Tests that tapping send clears the text, then notifies the delegate with the
// trimmed text.
TEST_F(ActorInputPlateViewTest, SendTapClearsTextAndNotifiesDelegate) {
  Type(kSendableText);
  [SendButton() sendActionsForControlEvents:UIControlEventTouchUpInside];

  EXPECT_EQ(delegate_.sendCount, 1);
  EXPECT_NSEQ(delegate_.lastText, kTrimmedText);
  EXPECT_NSEQ(delegate_.textWhenNotified, @"");
  EXPECT_FALSE(SendButton().enabled);
}

// Tests that the return key sends only non-whitespace text.
TEST_F(ActorInputPlateViewTest, ReturnKeySendsOnlyNonWhitespaceText) {
  UITextField* text_field = TextField();
  Type(kWhitespaceText);
  [text_field sendActionsForControlEvents:UIControlEventPrimaryActionTriggered];
  EXPECT_EQ(delegate_.sendCount, 0);

  Type(kSendableText);
  [text_field sendActionsForControlEvents:UIControlEventPrimaryActionTriggered];
  EXPECT_EQ(delegate_.sendCount, 1);
  EXPECT_NSEQ(delegate_.lastText, kTrimmedText);
}

// Tests that `clear` empties the text, restores the default placeholder, and
// disables send without notifying the delegate.
TEST_F(ActorInputPlateViewTest, ClearEmptiesTextWithoutNotifyingDelegate) {
  view_.placeholder = @"Yes, confirm";
  Type(kSendableText);
  [view_ clear];

  EXPECT_NSEQ(view_.text, @"");
  EXPECT_NSEQ(view_.placeholder,
              l10n_util::GetNSString(IDS_IOS_ACTOR_INPUT_PLATE_PLACEHOLDER));
  EXPECT_FALSE(SendButton().enabled);
  EXPECT_EQ(delegate_.sendCount, 0);
}

// Tests that `placeholder` defaults to the localized string, displays custom
// text without enabling submission, and restores the default when cleared.
TEST_F(ActorInputPlateViewTest, CustomPlaceholderRequiresTypedInputAndResets) {
  NSString* default_placeholder =
      l10n_util::GetNSString(IDS_IOS_ACTOR_INPUT_PLATE_PLACEHOLDER);
  UITextField* text_field = TextField();
  ASSERT_NE(text_field, nil);
  EXPECT_NSEQ(view_.placeholder, default_placeholder);
  EXPECT_NSEQ(text_field.placeholder, default_placeholder);

  view_.placeholder = @"Yes, book the tickets";
  EXPECT_NSEQ(view_.placeholder, @"Yes, book the tickets");
  EXPECT_NSEQ(text_field.placeholder, @"Yes, book the tickets");
  EXPECT_FALSE(SendButton().enabled);
  [text_field sendActionsForControlEvents:UIControlEventPrimaryActionTriggered];
  [SendButton() sendActionsForControlEvents:UIControlEventTouchUpInside];
  EXPECT_EQ(delegate_.sendCount, 0);

  Type(kWhitespaceText);
  EXPECT_FALSE(SendButton().enabled);
  [text_field sendActionsForControlEvents:UIControlEventPrimaryActionTriggered];
  EXPECT_EQ(delegate_.sendCount, 0);

  Type(@"No, skip it");
  EXPECT_TRUE(SendButton().enabled);
  [SendButton() sendActionsForControlEvents:UIControlEventTouchUpInside];
  EXPECT_EQ(delegate_.sendCount, 1);
  EXPECT_NSEQ(delegate_.lastText, @"No, skip it");
  EXPECT_NSEQ(view_.placeholder, default_placeholder);

  view_.placeholder = @"Yes, proceed";
  view_.placeholder = @"";
  EXPECT_NSEQ(view_.placeholder, default_placeholder);
  EXPECT_NSEQ(text_field.placeholder, default_placeholder);

  view_.placeholder = @"  Yes, proceed  ";
  EXPECT_NSEQ(view_.placeholder, @"Yes, proceed");
  EXPECT_NSEQ(text_field.placeholder, @"Yes, proceed");
  view_.placeholder = kWhitespaceText;
  EXPECT_NSEQ(view_.placeholder, default_placeholder);
  EXPECT_NSEQ(text_field.placeholder, default_placeholder);

  view_.placeholder = @"Yes, proceed";
  view_.placeholder = nil;
  EXPECT_NSEQ(view_.placeholder, default_placeholder);
  EXPECT_NSEQ(text_field.placeholder, default_placeholder);
}

}  // namespace
