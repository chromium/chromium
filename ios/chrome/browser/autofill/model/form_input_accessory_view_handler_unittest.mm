// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/model/form_input_accessory_view_handler.h"

#import <memory>
#import <utility>

#import "base/apple/foundation_util.h"
#import "base/strings/sys_string_conversions.h"
#import "components/autofill/ios/browser/suggestion_controller_java_script_feature.h"
#import "components/autofill/ios/common/javascript_feature_util.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/js_test_util.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state.h"
#import "testing/platform_test.h"

class FormInputAccessoryViewHandlerTest : public PlatformTest {
 public:
  FormInputAccessoryViewHandlerTest() {
    profile_ = TestProfileIOS::Builder().Build();

    web::WebState::CreateParams params(profile_.get());
    web_state_ = web::WebState::Create(params);
  }

 protected:
  web::WebState* web_state() { return web_state_.get(); }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<web::WebState> web_state_;
};

// Tests that trying to programmatically dismiss the keyboard when it isn't
// visible doesn't crash the browser.
TEST_F(FormInputAccessoryViewHandlerTest, FormInputAccessoryViewHandler) {
  FormInputAccessoryViewHandler* accessory_view_delegate =
      [[FormInputAccessoryViewHandler alloc] init];
  ASSERT_TRUE(accessory_view_delegate);
  [accessory_view_delegate closeKeyboardWithoutButtonPress];
  accessory_view_delegate.webState = web_state();
  [accessory_view_delegate closeKeyboardWithoutButtonPress];
}

// Tests that accessory navigation actions safely no-op after the `WebState` is
// destroyed without dereferencing a dangling pointer.
TEST_F(FormInputAccessoryViewHandlerTest, DoesNotUseWebStateAfterDestruction) {
  FormInputAccessoryViewHandler* handler =
      [[FormInputAccessoryViewHandler alloc] init];
  ASSERT_TRUE(handler);

  handler.webState = web_state();
  [handler setLastFocusFormActivityWebFrameID:@"frame_id"];
  EXPECT_EQ(handler.webState, web_state());

  web_state_.reset();

  EXPECT_EQ(handler.webState, nullptr);
  [handler closeKeyboardWithOmniboxTypingShield];
  [handler closeKeyboardWithButtonPress];
  [handler closeKeyboardWithoutButtonPress];
  [handler selectNextElementWithButtonPress];
  [handler selectNextElementWithoutButtonPress];
  [handler selectPreviousElementWithButtonPress];
  [handler selectPreviousElementWithoutButtonPress];
}

// Tests that accessory navigation no-ops when the cached frame ID is `nil` or
// empty instead of querying the `WebFramesManager` with an empty frame ID.
TEST_F(FormInputAccessoryViewHandlerTest, IgnoresNilAndEmptyFrameID) {
  web::test::OverrideJavaScriptFeatures(
      profile_.get(),
      {autofill::SuggestionControllerJavaScriptFeature::GetInstance()});

  // First verify `nil` and `@""` frame IDs return early without touching a
  // `WebFramesManager` (which is `nullptr` on this `FakeWebState`).
  web::FakeWebState web_state_without_frames_manager;
  web_state_without_frames_manager.SetBrowserState(profile_.get());

  FormInputAccessoryViewHandler* handler =
      [[FormInputAccessoryViewHandler alloc] init];
  handler.webState = &web_state_without_frames_manager;

  [handler setLastFocusFormActivityWebFrameID:nil];
  [handler selectNextElementWithoutButtonPress];
  [handler selectPreviousElementWithoutButtonPress];

  [handler setLastFocusFormActivityWebFrameID:@""];
  [handler selectNextElementWithoutButtonPress];
  [handler selectPreviousElementWithoutButtonPress];

  // Next verify `nil` and `@""` frame IDs do not match an empty-ID `WebFrame`
  // registered in the `WebFramesManager`, while a non-empty frame ID still
  // dispatches navigation JS.
  web::FakeWebState fake_web_state;
  fake_web_state.SetBrowserState(profile_.get());
  auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
  auto empty_frame = web::FakeWebFrame::Create("", /*is_main_frame=*/false);
  empty_frame->set_browser_state(profile_.get());
  web::FakeWebFrame* empty_frame_ptr = empty_frame.get();
  frames_manager->AddWebFrame(std::move(empty_frame));

  auto main_frame = web::FakeWebFrame::CreateMainWebFrame();
  main_frame->set_browser_state(profile_.get());
  web::FakeWebFrame* main_frame_ptr = main_frame.get();
  frames_manager->AddWebFrame(std::move(main_frame));

  fake_web_state.SetWebFramesManager(
      ContentWorldForAutofillJavascriptFeatures(), std::move(frames_manager));

  handler.webState = &fake_web_state;
  [handler setLastFocusFormActivityWebFrameID:nil];
  [handler selectNextElementWithoutButtonPress];
  [handler selectPreviousElementWithoutButtonPress];
  EXPECT_TRUE(empty_frame_ptr->GetJavaScriptCallHistory().empty());
  EXPECT_TRUE(main_frame_ptr->GetJavaScriptCallHistory().empty());

  [handler setLastFocusFormActivityWebFrameID:@""];
  [handler selectNextElementWithoutButtonPress];
  [handler selectPreviousElementWithoutButtonPress];
  EXPECT_TRUE(empty_frame_ptr->GetJavaScriptCallHistory().empty());
  EXPECT_TRUE(main_frame_ptr->GetJavaScriptCallHistory().empty());

  [handler
      setLastFocusFormActivityWebFrameID:base::SysUTF8ToNSString(
                                             main_frame_ptr->GetFrameId())];
  [handler selectNextElementWithoutButtonPress];
  EXPECT_TRUE(empty_frame_ptr->GetJavaScriptCallHistory().empty());
  EXPECT_EQ(1u, main_frame_ptr->GetJavaScriptCallHistory().size());
}
