// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/omnibox/ui/omnibox_view_controller.h"

#import <UIKit/UIKit.h>

#import "base/apple/foundation_util.h"
#import "base/test/task_environment.h"
#import "components/open_from_clipboard/clipboard_recent_content.h"
#import "components/open_from_clipboard/fake_clipboard_recent_content.h"
#import "ios/chrome/browser/omnibox/public/omnibox_presentation_context.h"
#import "ios/chrome/browser/omnibox/ui/omnibox_mutator.h"
#import "ios/chrome/browser/omnibox/ui/omnibox_text_field_ios.h"
#import "ios/chrome/browser/omnibox/ui/omnibox_text_input.h"
#import "ios/chrome/browser/omnibox/ui/omnibox_text_input_delegate.h"
#import "ios/chrome/browser/omnibox/ui/omnibox_text_view_ios.h"
#import "ios/web/common/uikit_ui_util.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

@interface OmniboxViewController (Testing) <OmniboxTextInputDelegate>
- (void)updateCachedClipboardState;
@end

@interface FakeOmniboxTextInputMode : UITextInputMode
@property(nonatomic, copy) NSString* fakePrimaryLanguage;
@end

@implementation FakeOmniboxTextInputMode

- (NSString*)primaryLanguage {
  return self.fakePrimaryLanguage;
}

@end

// Fake `OmniboxMutator` capturing `textInput` state synchronously during
// `-onCopy`.
@interface FakeOmniboxMutator : NSObject <OmniboxMutator>

@property(nonatomic, weak) id<OmniboxTextInput> textInput;
@property(nonatomic, assign) BOOL shouldChangeReturnValue;
@property(nonatomic, assign, readonly) int copyCount;
@property(nonatomic, assign, readonly) int shouldChangeCount;
@property(nonatomic, assign, readonly) NSRange lastShouldChangeRange;
@property(nonatomic, assign, readonly) int textDidChangeUserEventCount;
@property(nonatomic, assign, readonly) BOOL copiedPreEditing;
@property(nonatomic, assign, readonly) BOOL copiedHasAutocompleteText;
@property(nonatomic, copy, readonly) NSString* copiedText;
@property(nonatomic, copy, readonly) NSString* copiedSelectedText;

@end

@interface FakeOmniboxMutator ()

@property(nonatomic, assign, readwrite) int copyCount;
@property(nonatomic, assign, readwrite) int shouldChangeCount;
@property(nonatomic, assign, readwrite) NSRange lastShouldChangeRange;
@property(nonatomic, assign, readwrite) int textDidChangeUserEventCount;
@property(nonatomic, assign, readwrite) BOOL copiedPreEditing;
@property(nonatomic, assign, readwrite) BOOL copiedHasAutocompleteText;
@property(nonatomic, copy, readwrite) NSString* copiedText;
@property(nonatomic, copy, readwrite) NSString* copiedSelectedText;

@end

@implementation FakeOmniboxMutator

- (instancetype)init {
  self = [super init];
  if (self) {
    _shouldChangeReturnValue = YES;
  }
  return self;
}

- (void)removeThumbnail {
  // No-op.
}

- (void)removeAdditionalText {
  // No-op.
}

- (void)clearText {
  // No-op.
}

- (void)acceptInput {
  // No-op.
}

- (void)prepareForScribble {
  // No-op.
}

- (void)cleanupAfterScribble {
  // No-op.
}

- (void)onTextInputModeChange {
  // No-op.
}

- (void)onDidBeginEditing {
  // No-op.
}

- (void)onDidEndEditing {
  // No-op.
}

- (BOOL)shouldChangeCharactersInRange:(NSRange)range
                    replacementString:(NSString*)newText {
  self.shouldChangeCount++;
  self.lastShouldChangeRange = range;
  return self.shouldChangeReturnValue;
}

- (void)textDidChangeWithUserEvent:(BOOL)isProcessingUserEvent {
  if (isProcessingUserEvent) {
    self.textDidChangeUserEventCount++;
  }
}

- (void)onAcceptAutocomplete {
  // No-op.
}

- (void)onCopy {
  self.copyCount++;
  id<OmniboxTextInput> textInput = self.textInput;
  self.copiedPreEditing = [textInput isPreEditing];
  self.copiedHasAutocompleteText = [textInput hasAutocompleteText];
  self.copiedText = textInput.text;
  UITextRange* selectedRange = textInput.selectedTextRange;
  self.copiedSelectedText =
      selectedRange ? [textInput textInRange:selectedRange] : nil;
}

- (void)willPaste {
  // No-op.
}

- (void)onDeleteBackward {
  // No-op.
}

- (void)pasteToSearch:(NSArray<NSItemProvider*>*)itemProviders {
  // No-op.
}

- (void)searchCopiedText {
  // No-op.
}

- (void)searchCopiedImage {
  // No-op.
}

- (void)lensCopiedImage {
  // No-op.
}

- (void)visitCopiedLink {
  // No-op.
}

@end

namespace {

NSString* const kTestOmniboxText = @"omnibox test string";
NSString* const kExpectedTextAfterCut = @"omnibox string";

// Selects `length` characters starting at `location` in `text_input`.
void SelectRange(id<OmniboxTextInput> text_input,
                 NSInteger location,
                 NSInteger length) {
  UITextPosition* start =
      [text_input positionFromPosition:text_input.beginningOfDocument
                                offset:location];
  UITextPosition* end = [text_input positionFromPosition:start offset:length];
  text_input.selectedTextRange = [text_input textRangeFromPosition:start
                                                        toPosition:end];
}

class OmniboxViewControllerTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    ClipboardRecentContent::SetInstance(
        std::make_unique<FakeClipboardRecentContent>());
    SetUpViewController(OmniboxPresentationContext::kLocationBar);
  }

  void TearDown() override {
    TearDownViewController();
    ClipboardRecentContent::SetInstance(nullptr);
    PlatformTest::TearDown();
  }

  // Instantiates and attaches `view_controller_` for `context`.
  void SetUpViewController(OmniboxPresentationContext context) {
    TearDownViewController();
    view_controller_ =
        [[OmniboxViewController alloc] initWithPresentationContext:context];
    fake_mutator_ = [[FakeOmniboxMutator alloc] init];
    view_controller_.mutator = fake_mutator_;

    UIViewController* root_view_controller =
        GetAnyKeyWindow().rootViewController;
    UIView* controller_view = view_controller_.view;
    controller_view.frame = CGRectMake(0, 0, 300, 44);
    [root_view_controller.view addSubview:controller_view];
    [controller_view layoutIfNeeded];
    fake_mutator_.textInput = view_controller_.textInput;
  }

  // Detaches `view_controller_` and clears UIKit undo and notification state.
  void TearDownViewController() {
    if (!view_controller_) {
      return;
    }
    UIView* input_view = [view_controller_.textInput view];
    if (input_view.isFirstResponder) {
      [input_view resignFirstResponder];
    }
    [input_view.undoManager removeAllActions];
    // UIKit may retain the last active `UITextView` responder past test
    // teardown; unregister it so later test teardown pasteboard clears cannot
    // dispatch `GetGeneralPasteboard()` without a `ThreadPool`.
    [NSNotificationCenter.defaultCenter removeObserver:input_view];
    [view_controller_.view removeFromSuperview];
    view_controller_.mutator = nil;
    view_controller_ = nil;
    fake_mutator_ = nil;
  }

  base::test::TaskEnvironment task_environment_;
  OmniboxViewController* view_controller_;
  FakeOmniboxMutator* fake_mutator_;
};

// Tests that beginning editing on an empty `OmniboxTextFieldIOS` updates the
// text alignment for the active keyboard language (RTL and LTR) while keeping
// natural alignment for non-empty text.
TEST_F(OmniboxViewControllerTest,
       TextInputDidBeginEditingUpdatesTextFieldDirection) {
  OmniboxViewController* view_controller = [[OmniboxViewController alloc]
      initWithPresentationContext:OmniboxPresentationContext::kLocationBar];
  [view_controller loadViewIfNeeded];

  id vc_mock = OCMPartialMock(view_controller);
  OCMStub([vc_mock updateCachedClipboardState]);

  OmniboxTextFieldIOS* text_field =
      base::apple::ObjCCastStrict<OmniboxTextFieldIOS>(
          view_controller.textInput.view);
  FakeOmniboxTextInputMode* input_mode =
      [[FakeOmniboxTextInputMode alloc] init];
  // Empty field with an already-active RTL keyboard should right-align.
  input_mode.fakePrimaryLanguage = @"ar";
  text_field.text = @"";
  text_field.textAlignment = NSTextAlignmentLeft;
  id text_field_mock = OCMPartialMock(text_field);
  OCMStub([text_field_mock textInputMode]).andReturn(input_mode);
  [view_controller textInputDidBeginEditing:view_controller.textInput];
  EXPECT_EQ(view_controller.semanticContentAttribute,
            UISemanticContentAttributeForceRightToLeft);
  EXPECT_EQ(text_field.textAlignment, NSTextAlignmentRight);

  // Empty field with an LTR keyboard should left-align.
  input_mode.fakePrimaryLanguage = @"en-US";
  text_field.textAlignment = NSTextAlignmentRight;
  [view_controller textInputDidBeginEditing:view_controller.textInput];
  EXPECT_EQ(view_controller.semanticContentAttribute,
            UISemanticContentAttributeForceLeftToRight);
  EXPECT_EQ(text_field.textAlignment, NSTextAlignmentLeft);

  // Non-empty text should preserve natural alignment even with an RTL keyboard.
  [text_field_mock stopMocking];
  text_field.text = @"https://example.com";
  text_field.textAlignment = NSTextAlignmentLeft;
  input_mode.fakePrimaryLanguage = @"ar";
  text_field_mock = OCMPartialMock(text_field);
  OCMStub([text_field_mock textInputMode]).andReturn(input_mode);
  [view_controller textInputDidBeginEditing:view_controller.textInput];
  EXPECT_EQ(text_field.textAlignment, NSTextAlignmentNatural);

  [text_field_mock stopMocking];
  [vc_mock stopMocking];
}

// Tests that beginning editing on `OmniboxTextViewIOS` updates both the text
// view and placeholder label alignment for the active keyboard language.
TEST_F(OmniboxViewControllerTest,
       TextInputDidBeginEditingUpdatesTextViewDirection) {
  OmniboxViewController* view_controller = [[OmniboxViewController alloc]
      initWithPresentationContext:OmniboxPresentationContext::kComposebox];
  [view_controller loadViewIfNeeded];

  id vc_mock = OCMPartialMock(view_controller);
  OCMStub([vc_mock updateCachedClipboardState]);

  OmniboxTextViewIOS* text_view =
      base::apple::ObjCCastStrict<OmniboxTextViewIOS>(
          view_controller.textInput.view);
  FakeOmniboxTextInputMode* input_mode =
      [[FakeOmniboxTextInputMode alloc] init];
  // Empty text view with an already-active RTL keyboard should right-align both
  // the text view and its placeholder label.
  text_view.text = @"";
  text_view.textAlignment = NSTextAlignmentLeft;
  text_view.placeholderLabel.textAlignment = NSTextAlignmentLeft;
  input_mode.fakePrimaryLanguage = @"ar";
  id text_view_mock = OCMPartialMock(text_view);
  OCMStub([text_view_mock textInputMode]).andReturn(input_mode);
  [view_controller textInputDidBeginEditing:view_controller.textInput];
  EXPECT_EQ(view_controller.semanticContentAttribute,
            UISemanticContentAttributeForceRightToLeft);
  EXPECT_EQ(text_view.textAlignment, NSTextAlignmentRight);
  EXPECT_EQ(text_view.placeholderLabel.textAlignment, NSTextAlignmentRight);

  // Switching to an LTR keyboard should left-align both.
  input_mode.fakePrimaryLanguage = @"en-US";
  text_view.textAlignment = NSTextAlignmentRight;
  text_view.placeholderLabel.textAlignment = NSTextAlignmentRight;
  [view_controller textInputDidBeginEditing:view_controller.textInput];
  EXPECT_EQ(view_controller.semanticContentAttribute,
            UISemanticContentAttributeForceLeftToRight);
  EXPECT_EQ(text_view.textAlignment, NSTextAlignmentLeft);
  EXPECT_EQ(text_view.placeholderLabel.textAlignment, NSTextAlignmentLeft);

  [text_view_mock stopMocking];
  [vc_mock stopMocking];
}

// Tests that cutting in pre-edit copies the pre-edit text before exiting
// pre-edit and clearing the omnibox text.
TEST_F(OmniboxViewControllerTest, CutInPreEdit) {
  id<OmniboxTextInput> text_input = view_controller_.textInput;
  text_input.text = kTestOmniboxText;
  [[text_input view] becomeFirstResponder];
  [text_input enterPreEditState];

  [[text_input view] cut:nil];
  EXPECT_EQ(1, fake_mutator_.copyCount);
  EXPECT_TRUE(fake_mutator_.copiedPreEditing);
  EXPECT_NSEQ(kTestOmniboxText, fake_mutator_.copiedText);
  EXPECT_FALSE([text_input isPreEditing]);
  EXPECT_NSEQ(@"", text_input.text);
}

// Tests that cutting selected text outside pre-edit checks the mutator, copies
// the selected text before deleting it, and notifies
// `textDidChangeWithUserEvent`.
TEST_F(OmniboxViewControllerTest, CutSelectedText) {
  id<OmniboxTextInput> text_input = view_controller_.textInput;
  text_input.text = kTestOmniboxText;
  [[text_input view] becomeFirstResponder];
  SelectRange(text_input, 8, 5);

  [[text_input view] cut:nil];
  EXPECT_EQ(1, fake_mutator_.shouldChangeCount);
  EXPECT_TRUE(
      NSEqualRanges(NSMakeRange(8, 5), fake_mutator_.lastShouldChangeRange));
  EXPECT_EQ(1, fake_mutator_.copyCount);
  EXPECT_FALSE(fake_mutator_.copiedPreEditing);
  EXPECT_NSEQ(@"test ", fake_mutator_.copiedSelectedText);
  EXPECT_EQ(1, fake_mutator_.textDidChangeUserEventCount);
  EXPECT_NSEQ(kExpectedTextAfterCut, text_input.text);
}

// Tests that cutting selected text overlapping active inline autocomplete
// copies while autocomplete state is intact, then flattens autocomplete safely.
TEST_F(OmniboxViewControllerTest, CutWithInlineAutocomplete) {
  id<OmniboxTextInput> text_input = view_controller_.textInput;
  [[text_input view] becomeFirstResponder];
  [text_input setText:[[NSAttributedString alloc] initWithString:@"google.com"]
       userTextLength:6];
  ASSERT_TRUE([text_input hasAutocompleteText]);
  SelectRange(text_input, 4, 6);

  [[text_input view] cut:nil];
  EXPECT_EQ(1, fake_mutator_.shouldChangeCount);
  EXPECT_TRUE(
      NSEqualRanges(NSMakeRange(4, 6), fake_mutator_.lastShouldChangeRange));
  EXPECT_EQ(1, fake_mutator_.copyCount);
  EXPECT_TRUE(fake_mutator_.copiedHasAutocompleteText);
  EXPECT_NSEQ(@"le.com", fake_mutator_.copiedSelectedText);
  EXPECT_EQ(1, fake_mutator_.textDidChangeUserEventCount);
  EXPECT_FALSE([text_input hasAutocompleteText]);
  EXPECT_NSEQ(@"goog", text_input.text);
}

// Tests that a cut rejected by the mutator leaves active inline autocomplete
// intact and does not copy.
TEST_F(OmniboxViewControllerTest, CutRejectedByMutatorPreservesAutocomplete) {
  id<OmniboxTextInput> text_input = view_controller_.textInput;
  [[text_input view] becomeFirstResponder];
  [text_input setText:[[NSAttributedString alloc] initWithString:@"google.com"]
       userTextLength:6];
  ASSERT_TRUE([text_input hasAutocompleteText]);
  SelectRange(text_input, 5, 1);

  fake_mutator_.shouldChangeReturnValue = NO;
  [[text_input view] cut:nil];
  EXPECT_EQ(1, fake_mutator_.shouldChangeCount);
  EXPECT_TRUE(
      NSEqualRanges(NSMakeRange(5, 1), fake_mutator_.lastShouldChangeRange));
  EXPECT_EQ(0, fake_mutator_.copyCount);
  EXPECT_TRUE([text_input hasAutocompleteText]);
  EXPECT_NSEQ(@"google.com", [text_input displayedText]);
}

// Tests that cutting when synthetic additional text is present strips the
// additional text before copying and clamps the cut range to displayed text.
TEST_F(OmniboxViewControllerTest, CutWithAdditionalText) {
  id<OmniboxTextInput> text_input = view_controller_.textInput;
  [[text_input view] becomeFirstResponder];
  [text_input setText:[[NSAttributedString alloc] initWithString:@"google.com"]
       userTextLength:10];
  [text_input setAdditionalText:@" - Google"];
  SelectRange(text_input, 6, 10);

  [[text_input view] cut:nil];
  EXPECT_EQ(1, fake_mutator_.shouldChangeCount);
  EXPECT_TRUE(
      NSEqualRanges(NSMakeRange(6, 4), fake_mutator_.lastShouldChangeRange));
  EXPECT_EQ(1, fake_mutator_.copyCount);
  EXPECT_NSEQ(@"google.com", fake_mutator_.copiedText);
  EXPECT_NSEQ(@".com", fake_mutator_.copiedSelectedText);
  EXPECT_EQ(1, fake_mutator_.textDidChangeUserEventCount);
  EXPECT_NSEQ(@"google", text_input.text);
}

// Tests that cutting strictly within synthetic additional text does not copy or
// modify displayed text.
TEST_F(OmniboxViewControllerTest, CutStrictlyWithinAdditionalTextDoesNotCopy) {
  id<OmniboxTextInput> text_input = view_controller_.textInput;
  [[text_input view] becomeFirstResponder];
  [text_input setText:[[NSAttributedString alloc] initWithString:@"google.com"]
       userTextLength:10];
  [text_input setAdditionalText:@" - Google"];
  SelectRange(text_input, 10, 9);

  [[text_input view] cut:nil];
  EXPECT_EQ(0, fake_mutator_.shouldChangeCount);
  EXPECT_EQ(0, fake_mutator_.copyCount);
  EXPECT_NSEQ(@"google.com", [text_input displayedText]);
}

// Tests that cutting with active marked text commits the IME composition before
// resolving the selection.
TEST_F(OmniboxViewControllerTest, CutWithMarkedTextCommitsComposition) {
  id<OmniboxTextInput> text_input = view_controller_.textInput;
  [[text_input view] becomeFirstResponder];
  [text_input setMarkedText:@"abc" selectedRange:NSMakeRange(0, 3)];
  ASSERT_TRUE(text_input.markedTextRange);

  [[text_input view] cut:nil];
  EXPECT_FALSE(text_input.markedTextRange);
  EXPECT_EQ(0, fake_mutator_.copyCount);
  EXPECT_NSEQ(@"abc", text_input.text);
}

// Tests that cutting selected text works in the Composebox
// (`OmniboxTextViewIOS`) presentation context.
TEST_F(OmniboxViewControllerTest, CutSelectedTextInComposebox) {
  SetUpViewController(OmniboxPresentationContext::kComposebox);
  id<OmniboxTextInput> text_input = view_controller_.textInput;
  text_input.text = kTestOmniboxText;
  [[text_input view] becomeFirstResponder];
  SelectRange(text_input, 8, 5);

  [[text_input view] cut:nil];
  EXPECT_EQ(1, fake_mutator_.shouldChangeCount);
  EXPECT_TRUE(
      NSEqualRanges(NSMakeRange(8, 5), fake_mutator_.lastShouldChangeRange));
  EXPECT_EQ(1, fake_mutator_.copyCount);
  EXPECT_NSEQ(@"test ", fake_mutator_.copiedSelectedText);
  EXPECT_EQ(1, fake_mutator_.textDidChangeUserEventCount);
  EXPECT_NSEQ(kExpectedTextAfterCut, text_input.text);
}

}  // namespace
