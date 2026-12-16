// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/omnibox/model/omnibox_text_controller.h"

#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import <optional>
#import <utility>

#import "base/functional/bind.h"
#import "base/memory/weak_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "components/omnibox/browser/autocomplete_classifier.h"
#import "components/omnibox/browser/autocomplete_controller.h"
#import "components/omnibox/browser/autocomplete_provider_client.h"
#import "components/omnibox/browser/omnibox_prefs.h"
#import "components/omnibox/browser/test_location_bar_model.h"
#import "components/omnibox/browser/test_scheme_classifier.h"
#import "components/variations/scoped_variations_ids_provider.h"
#import "ios/chrome/browser/omnibox/model/fake_omnibox_client.h"
#import "ios/chrome/browser/omnibox/model/omnibox_autocomplete_controller.h"
#import "ios/chrome/browser/omnibox/model/omnibox_text_model.h"
#import "ios/chrome/browser/omnibox/ui/omnibox_text_field_ios.h"
#import "ios/chrome/browser/omnibox/ui/omnibox_text_input.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_write_options.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/sync/model/mock_sync_service_utils.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/common/uikit_ui_util.h"
#import "ios/web/public/test/web_task_environment.h"
#import "net/base/apple/url_conversions.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

// Mocking the text controller to not rely on the textfield view.
@interface TestOmniboxTextController : OmniboxTextController
@end

@implementation TestOmniboxTextController {
  std::u16string text_;
}

- (std::u16string)displayedText {
  return text_;
}

- (void)setWindowText:(const std::u16string&)text
             caretPos:(size_t)caretPos
    startAutocomplete:(BOOL)startAutocomplete
    notifyTextChanged:(BOOL)notifyTextChanged {
  [super setWindowText:text
               caretPos:caretPos
      startAutocomplete:startAutocomplete
      notifyTextChanged:notifyTextChanged];
  text_ = text;
}

- (void)updateAutocompleteIfTextChanged:(const std::u16string&)userText
                         autocompletion:
                             (const std::u16string&)inlineAutocomplete {
  [super updateAutocompleteIfTextChanged:userText
                          autocompletion:inlineAutocomplete];
  text_ = userText + inlineAutocomplete;
}

@end

namespace {

// Selects `length` characters starting at `location` in `text_field`.
void SelectRange(OmniboxTextFieldIOS* text_field,
                 NSInteger location,
                 NSInteger length) {
  UITextPosition* start =
      [text_field positionFromPosition:text_field.beginningOfDocument
                                offset:location];
  UITextPosition* end = [text_field positionFromPosition:start offset:length];
  text_field.selectedTextRange = [text_field textRangeFromPosition:start
                                                        toPosition:end];
}

}  // namespace

class OmniboxTextControllerTest : public PlatformTest {
 public:
  OmniboxTextControllerTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateMockSyncService));
    builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    profile_ = std::move(builder).Build();

    omnibox_client_ = std::make_unique<FakeOmniboxClient>(profile_.get());

    omnibox_text_model_ =
        std::make_unique<OmniboxTextModel>(omnibox_client_.get());

    autocomplete_controller_ = std::make_unique<AutocompleteController>(
        omnibox_client_->CreateAutocompleteProviderClient(),
        AutocompleteControllerConfig{
            .provider_types =
                AutocompleteClassifier::DefaultOmniboxProviders()});

    autocomplete_classifier_override_ =
        std::make_unique<AutocompleteClassifier>(
            std::make_unique<AutocompleteController>(
                omnibox_client_->CreateAutocompleteProviderClient(),
                AutocompleteControllerConfig{
                    .provider_types =
                        AutocompleteClassifier::DefaultOmniboxProviders()}),
            std::make_unique<TestSchemeClassifier>());

    omnibox_client_->set_autocomplete_classifier(
        autocomplete_classifier_override_.get());

    omnibox_autocomplete_controller_ = [[OmniboxAutocompleteController alloc]
         initWithOmniboxClient:omnibox_client_.get()
        autocompleteController:autocomplete_controller_.get()
              omniboxTextModel:omnibox_text_model_.get()
           presentationContext:OmniboxPresentationContext::kLocationBar];

    pasteboard_service_.emplace(
        /*is_off_the_record=*/false,
        base::BindRepeating(&OmniboxTextControllerTest::RecordPasteboardWrite,
                            weak_factory_.GetWeakPtr()));

    omnibox_text_controller_ = [[TestOmniboxTextController alloc]
        initWithOmniboxClient:omnibox_client_.get()
             omniboxTextModel:omnibox_text_model_.get()
          presentationContext:OmniboxPresentationContext::kLocationBar
            pasteboardService:&*pasteboard_service_];

    omnibox_text_controller_.omniboxAutocompleteController =
        omnibox_autocomplete_controller_;
  }

  ~OmniboxTextControllerTest() override {
    TearDownTextField();
    [omnibox_text_controller_ disconnect];
    omnibox_text_controller_ = nil;
    [omnibox_autocomplete_controller_ disconnect];
    omnibox_autocomplete_controller_ = nil;
    omnibox_text_model_.reset();
    autocomplete_classifier_override_->Shutdown();
    autocomplete_controller_.reset();
    omnibox_client_.reset();
    profile_.reset();
  }

  // Attaches a real `OmniboxTextFieldIOS` to the key window and binds it as
  // `omnibox_text_controller_.textInput`.
  OmniboxTextFieldIOS* SetUpTextField() {
    TearDownTextField();
    text_field_ = [[OmniboxTextFieldIOS alloc]
              initWithFrame:CGRectMake(0, 0, 300, 44)
        presentationContext:OmniboxPresentationContext::kLocationBar];
    [GetAnyKeyWindow().rootViewController.view addSubview:text_field_];
    [text_field_ becomeFirstResponder];
    omnibox_text_controller_.textInput = text_field_;
    return text_field_;
  }

  // Removes and resets `text_field_` and clears UIKit undo/notification state.
  void TearDownTextField() {
    if (!text_field_) {
      return;
    }
    if (text_field_.isFirstResponder) {
      [text_field_ resignFirstResponder];
    }
    [text_field_.undoManager removeAllActions];
    // UIKit may retain the last active responder past test teardown; unregister
    // it so later tests do not dispatch notifications onto torn-down objects.
    [NSNotificationCenter.defaultCenter removeObserver:text_field_];
    [text_field_ removeFromSuperview];
    omnibox_text_controller_.textInput = nil;
    text_field_ = nil;
  }

  // Configures `omnibox_client_` and a pre-edit `OmniboxTextFieldIOS` for
  // `url`.
  void SetUpPreEditURL(const GURL& url) {
    const std::u16string spec16 = base::UTF8ToUTF16(url.spec());
    omnibox_client_->set_url(url);
    omnibox_client_->set_navigation_entry_url(url);
    omnibox_client_->set_url_for_display(spec16);
    omnibox_client_->set_formatted_full_url(spec16);
    [omnibox_text_controller_ resetDisplayTexts];
    [omnibox_text_controller_ revertState];

    OmniboxTextFieldIOS* text_field = SetUpTextField();
    text_field.text = base::SysUTF8ToNSString(url.spec());
    [text_field enterPreEditState];
  }

  PrefService* classifier_pref_service() {
    return profile_->GetPrefs();  // fallback
  }


  bool current_text_is_URL() const {
    return !omnibox_text_model_->user_input_in_progress ||
           !AutocompleteMatch::IsSearchType(
               [omnibox_text_controller_ currentMatch:nullptr].type);
  }

 protected:
  web::WebTaskEnvironment environment_;
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;

  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<AutocompleteController> autocomplete_controller_;
  std::unique_ptr<AutocompleteClassifier> autocomplete_classifier_override_;
  NSArray<NSDictionary<NSString*, id>*>* recorded_pasteboard_items_;
  std::optional<PasteboardService> pasteboard_service_;
  OmniboxAutocompleteController* omnibox_autocomplete_controller_;
  TestOmniboxTextController* omnibox_text_controller_;
  std::unique_ptr<OmniboxTextModel> omnibox_text_model_;
  std::unique_ptr<FakeOmniboxClient> omnibox_client_;
  OmniboxTextFieldIOS* text_field_ = nil;

 private:
  // Records written pasteboard `items` and runs `completion`.
  void RecordPasteboardWrite(NSArray<NSDictionary<NSString*, id>*>* items,
                             PasteboardWriteOptions options,
                             base::OnceClosure completion) {
    recorded_pasteboard_items_ = [items copy];
    std::move(completion).Run();
  }

  base::WeakPtrFactory<OmniboxTextControllerTest> weak_factory_{this};
};

// Tests if the controller updates the inline autocomplete text.
TEST_F(OmniboxTextControllerTest, InlineAutocompleteText) {
  EXPECT_EQ(std::u16string(), omnibox_text_model_->inline_autocompletion);
  [omnibox_text_controller_ setUserText:u"he"];
  [omnibox_text_controller_ onPopupDataChanged:u"llo"
                                additionalText:std::u16string()
                                      newMatch:{}];
  EXPECT_EQ(u"hello", [omnibox_text_controller_ displayedText]);
  EXPECT_EQ(u"llo", omnibox_text_model_->inline_autocompletion);

  [omnibox_text_controller_ setUserText:u"hel"];
  EXPECT_EQ(std::u16string(), omnibox_text_model_->inline_autocompletion);
  [omnibox_text_controller_ onPopupDataChanged:u"lo"
                                additionalText:std::u16string()
                                      newMatch:{}];
  EXPECT_EQ(u"hello", [omnibox_text_controller_ displayedText]);
  EXPECT_EQ(u"lo", omnibox_text_model_->inline_autocompletion);

  [omnibox_text_controller_ revertState];
  EXPECT_EQ(std::u16string(), [omnibox_text_controller_ displayedText]);
  EXPECT_EQ(std::u16string(), omnibox_text_model_->inline_autocompletion);

  [omnibox_text_controller_ setUserText:u"he"];
  [omnibox_text_controller_ onPopupDataChanged:u"llo"
                                additionalText:std::u16string()
                                      newMatch:{}];
  EXPECT_EQ(u"hello", [omnibox_text_controller_ displayedText]);
  EXPECT_EQ(u"llo", omnibox_text_model_->inline_autocompletion);
}

TEST_F(OmniboxTextControllerTest, CurrentMatch) {
  // Test the HTTP case.
  {
    omnibox_client_->set_url(GURL("http://www.example.com/"));
    omnibox_client_->set_url_for_display(u"example.com");
    omnibox_client_->set_formatted_full_url(u"http://www.example.com/");
    [omnibox_text_controller_ resetDisplayTexts];
    [omnibox_text_controller_ revertState];

    EXPECT_EQ(u"http://www.example.com/",
              [omnibox_text_controller_ displayedText]);

    AutocompleteMatch match = [omnibox_text_controller_ currentMatch:nullptr];
    EXPECT_EQ(omnibox::AutocompleteMatchType::kUrlWhatYouTyped, match.type);
    EXPECT_TRUE(current_text_is_URL());
    EXPECT_EQ("http://www.example.com/", match.destination_url.spec());
  }

  // Test that generating a match from an elided HTTPS URL doesn't drop the
  // secure scheme.
  {
    omnibox_client_->set_url(GURL("https://www.google.com/"));
    omnibox_client_->set_url_for_display(u"google.com");
    omnibox_client_->set_formatted_full_url(u"https://www.google.com/");
    [omnibox_text_controller_ resetDisplayTexts];
    [omnibox_text_controller_ revertState];

    EXPECT_EQ(u"https://www.google.com/",
              [omnibox_text_controller_ displayedText]);

    AutocompleteMatch match = [omnibox_text_controller_ currentMatch:nullptr];
    EXPECT_EQ(omnibox::AutocompleteMatchType::kUrlWhatYouTyped, match.type);
    EXPECT_TRUE(current_text_is_URL());

    // Additionally verify we aren't accidentally dropping the HTTPS scheme.
    EXPECT_EQ("https://www.google.com/", match.destination_url.spec());
  }
}

TEST_F(OmniboxTextControllerTest, DisplayText) {
  omnibox_client_->set_url(GURL("https://www.example.com/"));
  omnibox_client_->set_url_for_display(u"example.com");
  omnibox_client_->set_formatted_full_url(u"https://www.example.com/");

  EXPECT_TRUE([omnibox_text_controller_ resetDisplayTexts]);
  [omnibox_text_controller_ revertState];

  EXPECT_TRUE(current_text_is_URL());

  // iOS OmniboxEditModel always provides the full URL as the OmniboxView
  // permanent display text.
  EXPECT_EQ(u"https://www.example.com/", omnibox_text_model_->url_for_editing);
  EXPECT_EQ(u"https://www.example.com/",
            [omnibox_text_controller_ displayedText]);
  EXPECT_FALSE(omnibox_text_model_->user_input_in_progress);

  EXPECT_EQ(u"https://www.example.com/",
            [omnibox_text_controller_ displayedText]);
  EXPECT_TRUE(current_text_is_URL());
}

// Tests that calling onTextChanged after disconnect doesn't crash.
TEST_F(OmniboxTextControllerTest, OnTextChangedAfterDisconnect) {
  [omnibox_text_controller_ disconnect];
  [omnibox_text_controller_ onTextChanged];
  // The test passes if it doesn't crash.
}

// Tests that calling getInfoForCurrentText after disconnect doesn't crash.
TEST_F(OmniboxTextControllerTest, GetInfoForCurrentTextAfterDisconnect) {
  [omnibox_text_controller_ disconnect];
  AutocompleteMatch match;
  GURL alternate_url;
  [omnibox_text_controller_ getInfoForCurrentText:&match
                           alternateNavigationURL:&alternate_url];
  // The test passes if it doesn't crash.
}

// Tests that calling setUserText after disconnect doesn't crash.
TEST_F(OmniboxTextControllerTest, SetUserTextAfterDisconnect) {
  [omnibox_text_controller_ disconnect];
  [omnibox_text_controller_ setUserText:u"test"];
  // The test passes if it doesn't crash.
}

// Tests that calling currentMatch after disconnect doesn't crash.
TEST_F(OmniboxTextControllerTest, CurrentMatchAfterDisconnect) {
  [omnibox_text_controller_ disconnect];
  GURL alternate_url;
  [omnibox_text_controller_ currentMatch:&alternate_url];
  // The test passes if it doesn't crash.
}

// Tests that calling onPopupDataChanged after disconnect doesn't crash.
TEST_F(OmniboxTextControllerTest, OnPopupDataChangedAfterDisconnect) {
  [omnibox_text_controller_ disconnect];
  [omnibox_text_controller_ onPopupDataChanged:u"inline"
                                additionalText:u"additional"
                                      newMatch:AutocompleteMatch()];
  // The test passes if it doesn't crash.
}

// Tests that calling onCopy after disconnect does not crash or write to the
// pasteboard.
TEST_F(OmniboxTextControllerTest, OnCopyAfterDisconnect) {
  [omnibox_text_controller_ disconnect];
  [omnibox_text_controller_ onCopy];
  EXPECT_EQ(0u, recorded_pasteboard_items_.count);
}

// Tests that `onCopy` writes both URL and plain text representations for a
// valid URL in pre-edit state.
TEST_F(OmniboxTextControllerTest, OnCopyWritesURLAndPlainText) {
  GURL url("https://example.com/");
  ASSERT_TRUE(url.is_valid());
  SetUpPreEditURL(url);

  [omnibox_text_controller_ onCopy];

  ASSERT_EQ(1u, recorded_pasteboard_items_.count);
  EXPECT_NSEQ([NSURL URLWithString:@"https://example.com/"],
              recorded_pasteboard_items_[0][UTTypeURL.identifier]);
  EXPECT_NSEQ(@"https://example.com/",
              recorded_pasteboard_items_[0][UTTypePlainText.identifier]);
}

// Tests that `onCopy` skips the URL representation and still writes plain text
// when `net::NSURLWithGURL` returns nil for a valid `GURL`.
TEST_F(OmniboxTextControllerTest, OnCopyWithUnconvertibleNSURLWritesPlainText) {
  GURL unconvertible_url("http://{domain}/");
  ASSERT_TRUE(unconvertible_url.is_valid());
  ASSERT_FALSE(net::NSURLWithGURL(unconvertible_url));
  SetUpPreEditURL(unconvertible_url);

  [omnibox_text_controller_ onCopy];

  ASSERT_EQ(1u, recorded_pasteboard_items_.count);
  EXPECT_NSEQ(@{UTTypePlainText.identifier : @"http://{domain}/"},
              recorded_pasteboard_items_[0]);
}

// Tests that `onCopy` writes only the selected plain text when copying outside
// pre-edit state.
TEST_F(OmniboxTextControllerTest, OnCopyWritesSelectedTextOutsidePreEdit) {
  OmniboxTextFieldIOS* text_field = SetUpTextField();
  text_field.text = @"omnibox test string";
  SelectRange(text_field, 8, 4);

  [omnibox_text_controller_ onCopy];

  ASSERT_EQ(1u, recorded_pasteboard_items_.count);
  EXPECT_NSEQ(@{UTTypePlainText.identifier : @"test"},
              recorded_pasteboard_items_[0]);
}

// Tests that deleting a single-character non-empty selection at the end of
// user text while inline autocomplete is active is allowed.
TEST_F(OmniboxTextControllerTest,
       ShouldChangeCharactersInRangeAllowsSelectionDeletionWithAutocomplete) {
  OmniboxTextFieldIOS* text_field = SetUpTextField();
  [text_field setText:[[NSAttributedString alloc] initWithString:@"google.com"]
       userTextLength:6];
  SelectRange(text_field, 5, 1);

  EXPECT_TRUE([omnibox_text_controller_
      shouldChangeCharactersInRange:NSMakeRange(5, 1)
                  replacementString:@""]);
}

// Tests that deleting a multi-character selection spanning inline autocomplete
// is allowed.
TEST_F(
    OmniboxTextControllerTest,
    ShouldChangeCharactersInRangeAllowsMultiCharSelectionDeletionWithAutocomplete) {
  OmniboxTextFieldIOS* text_field = SetUpTextField();
  [text_field setText:[[NSAttributedString alloc] initWithString:@"google.com"]
       userTextLength:6];
  SelectRange(text_field, 5, 5);

  EXPECT_TRUE([omnibox_text_controller_
      shouldChangeCharactersInRange:NSMakeRange(5, 5)
                  replacementString:@""]);
}

// Tests that a collapsed backspace at the end of user text clears active inline
// autocomplete instead of editing text.
TEST_F(OmniboxTextControllerTest,
       ShouldChangeCharactersInRangeCollapsedBackspaceClearsAutocomplete) {
  OmniboxTextFieldIOS* text_field = SetUpTextField();
  [text_field setText:[[NSAttributedString alloc] initWithString:@"google.com"]
       userTextLength:6];
  SelectRange(text_field, 6, 0);
  ASSERT_TRUE([text_field hasAutocompleteText]);

  EXPECT_FALSE([omnibox_text_controller_
      shouldChangeCharactersInRange:NSMakeRange(5, 1)
                  replacementString:@""]);
  EXPECT_FALSE([text_field hasAutocompleteText]);
  EXPECT_NSEQ(@"google", [text_field userText]);
  EXPECT_NSEQ(@"google", text_field.text);
}

TEST_F(OmniboxTextControllerTest, RefineWithTextSanitizesJavaScript) {
  id textInputMock = OCMProtocolMock(@protocol(OmniboxTextInput));
  OCMStub([textInputMock exitPreEditState]);
  OCMStub([textInputMock view]).andReturn([[UIView alloc] init]);
  OCMStub([textInputMock omniboxTextInputDelegate]).andReturn(nil);

  __block NSString* textValue = @"";
  OCMStub([textInputMock setText:[OCMArg any]])
      .andDo(^(NSInvocation* invocation) {
        void* arg;
        [invocation getArgument:&arg atIndex:2];
        textValue = (__bridge NSString*)arg;
      });
  OCMStub([textInputMock text]).andDo(^(NSInvocation* invocation) {
    [invocation setReturnValue:&textValue];
  });

  omnibox_text_controller_.textInput = textInputMock;

  [omnibox_text_controller_ refineWithText:u"https://example.com"];
  EXPECT_EQ(u"https://example.com", [omnibox_text_controller_ displayedText]);

  [omnibox_text_controller_ refineWithText:u"javascript:alert(1)"];
  EXPECT_EQ(u"alert(1)", [omnibox_text_controller_ displayedText]);

  [omnibox_text_controller_ refineWithText:u"java\x0d\x0ascript:alert(2)"];
  EXPECT_EQ(u"alert(2)", [omnibox_text_controller_ displayedText]);
}

// Tests that `currentMatch` updates `fill_into_edit` as the user types longer
// text in Composebox mode.
TEST_F(OmniboxTextControllerTest, ComposeboxCurrentMatchUpdatesFillIntoEdit) {
  omnibox_autocomplete_controller_.omniboxTextController =
      omnibox_text_controller_;
  omnibox_client_->set_page_classification(
      metrics::OmniboxEventProto::NTP_OMNIBOX_COMPOSEBOX);

  omnibox_text_model_->OnSetFocus();

  const std::u16string short_query = u"foo:bar";
  omnibox_text_model_->UpdateUserText(short_query);
  [omnibox_text_controller_ setWindowText:short_query
                                 caretPos:0
                        startAutocomplete:YES
                        notifyTextChanged:YES];
  EXPECT_EQ(short_query,
            [omnibox_text_controller_ currentMatch:nullptr].fill_into_edit);

  const std::u16string long_query =
      u"foo:bar followed by a much longer typed text in composebox ai mode";
  omnibox_text_model_->UpdateUserText(long_query);
  [omnibox_text_controller_ setWindowText:long_query
                                 caretPos:0
                        startAutocomplete:YES
                        notifyTextChanged:YES];
  EXPECT_EQ(long_query,
            [omnibox_text_controller_ currentMatch:nullptr].fill_into_edit);
}
