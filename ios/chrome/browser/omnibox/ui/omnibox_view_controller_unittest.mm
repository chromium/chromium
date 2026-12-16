// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/omnibox/ui/omnibox_view_controller.h"

#import <UIKit/UIKit.h>

#import "base/apple/foundation_util.h"
#import "base/test/task_environment.h"
#import "ios/chrome/browser/omnibox/public/omnibox_presentation_context.h"
#import "ios/chrome/browser/omnibox/ui/omnibox_text_field_ios.h"
#import "ios/chrome/browser/omnibox/ui/omnibox_text_input.h"
#import "ios/chrome/browser/omnibox/ui/omnibox_text_input_delegate.h"
#import "ios/chrome/browser/omnibox/ui/omnibox_text_view_ios.h"
#import "testing/gtest/include/gtest/gtest.h"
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

namespace {

class OmniboxViewControllerTest : public PlatformTest {
 protected:
  base::test::TaskEnvironment task_environment_;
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

}  // namespace
