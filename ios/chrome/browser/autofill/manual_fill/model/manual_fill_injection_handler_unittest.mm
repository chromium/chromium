// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_injection_handler.h"

#import <memory>

#import "base/functional/bind.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "components/autofill/ios/form_util/test_form_activity_tab_helper.h"
#import "ios/chrome/browser/autofill/model/form_suggestion_client.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/fake_web_state_list_delegate.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {

using ManualFillInjectionHandlerTest = PlatformTest;

// Tests that a card or address form fill is dropped after focus moves to
// another frame.
TEST_F(ManualFillInjectionHandlerTest,
       DropsFormFillAfterFocusMovesToAnotherFrame) {
  FakeWebStateListDelegate web_state_list_delegate;
  WebStateList web_state_list(&web_state_list_delegate);
  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  web_state_list.InsertWebState(
      std::move(web_state),
      WebStateList::InsertionParams::AtIndex(0).Activate());

  autofill::TestFormActivityTabHelper test_form_activity_tab_helper(
      web_state_list.GetActiveWebState());
  id client = OCMProtocolMock(@protocol(FormSuggestionClient));
  ManualFillInjectionHandler* injection_handler =
      [[ManualFillInjectionHandler alloc]
            initWithWebStateList:&web_state_list
            securityAlertHandler:nil
          reauthenticationModule:nil
            formSuggestionClient:client
          autofillProviderGetter:base::BindRepeating(
                                     [](web::WebState*)
                                         -> id<FormSuggestionProvider> {
                                       return nil;
                                     })];

  auto main_frame = web::FakeWebFrame::CreateMainWebFrame(
      url::Origin::Create(GURL("https://example.test")));
  autofill::FormActivityParams focus_params;
  focus_params.type = autofill::FormActivityParams::ActivityType::kFocus;
  focus_params.frame_id = main_frame->GetFrameId();
  focus_params.has_user_gesture = true;
  test_form_activity_tab_helper.FormActivityRegistered(main_frame.get(),
                                                       focus_params);
  [injection_handler recordFocusedFrame];
  EXPECT_TRUE([injection_handler isFocusInRecordedFrame]);

  auto child = web::FakeWebFrame::CreateChildWebFrame(
      url::Origin::Create(GURL("https://other.test")));
  autofill::FormActivityParams child_focus_params;
  child_focus_params.type = autofill::FormActivityParams::ActivityType::kFocus;
  child_focus_params.frame_id = child->GetFrameId();
  child_focus_params.has_user_gesture = true;
  test_form_activity_tab_helper.FormActivityRegistered(child.get(),
                                                       child_focus_params);
  EXPECT_FALSE([injection_handler isFocusInRecordedFrame]);

  OCMReject([client didSelectSuggestion:[OCMArg any]
                                atIndex:0
                             completion:[OCMArg any]])
      .ignoringNonObjectArgs();
  [injection_handler
      autofillFormWithSuggestion:
          [FormSuggestion
              suggestionWithValue:nil
               displayDescription:nil
                             icon:nil
                             type:autofill::SuggestionType::kCreditCardEntry
                          payload:autofill::Suggestion::Payload()
                   requiresReauth:NO]
                         atIndex:0];
  EXPECT_OCMOCK_VERIFY(client);
}

}  // namespace
