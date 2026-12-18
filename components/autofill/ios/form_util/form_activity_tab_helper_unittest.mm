// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/autofill/ios/form_util/form_activity_tab_helper.h"

#import <UIKit/UIKit.h>

#import <algorithm>
#import <cstdint>
#import <optional>
#import <ostream>
#import <string>
#import <utility>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/feature_list.h"
#import "base/memory/raw_ptr.h"
#import "base/scoped_observation.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/bind.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/with_feature_override.h"
#import "base/time/time.h"
#import "base/unguessable_token.h"
#import "components/autofill/core/common/autofill_features.h"
#import "components/autofill/core/common/autofill_test_util.h"
#import "components/autofill/core/common/form_data.h"
#import "components/autofill/core/common/form_field_data.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/browser/autofill_java_script_feature.h"
#import "components/autofill/ios/browser/autofill_util.h"
#import "components/autofill/ios/common/autofill_optimization_features.h"
#import "components/autofill/ios/common/constants.h"
#import "components/autofill/ios/common/features.h"
#import "components/autofill/ios/common/field_data_manager_factory_ios.h"
#import "components/autofill/ios/common/javascript_feature_util.h"
#import "components/autofill/ios/form_util/autofill_form_features_java_script_feature.h"
#import "components/autofill/ios/form_util/autofill_test_with_web_state.h"
#import "components/autofill/ios/form_util/form_activity_observer.h"
#import "components/autofill/ios/form_util/form_handlers_java_script_feature.h"
#import "components/autofill/ios/form_util/programmatic_form_submission_handler_java_script_feature.h"
#import "components/autofill/ios/form_util/renderer_id_test_util.h"
#import "components/autofill/ios/form_util/test_form_activity_observer.h"
#import "ios/web/public/js_messaging/java_script_feature.h"
#import "ios/web/public/js_messaging/script_message.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/fakes/fake_web_state_observer_util.h"
#import "ios/web/public/test/js_test_util.h"
#import "ios/web/public/test/web_test_with_web_state.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "url/origin.h"

namespace autofill {

namespace {

using base::test::WithFeatureOverride;
using base::test::ios::kWaitForJSCompletionTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;
using test::FormDataEq;
using test::kTrackFormMutationsDelayInMs;
using test::WithoutUnserializedData;
using ::testing::_;
using ::testing::Contains;
using ::testing::Each;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::IsEmpty;
using ::testing::IsTrue;
using ::testing::Not;
using ::testing::SizeIs;
using ::testing::StrEq;
using ::testing::UnorderedElementsAre;
using ::testing::VariantWith;
using web::JavaScriptFeature;
using web::WebFrame;

// Number of short-lived objects allocated per garbage collection attempt.
constexpr int kGarbageCollectionAttemptObjectCount = 1000000;

// Maximum number of garbage collection attempts. A single attempt collects an
// unreferenced detached element most of the time, but not always.
constexpr int kMaxGarbageCollectionAttempts = 10;

// Returns a script running `statement`, then allocating short-lived objects
// in a new task until a garbage collection is detected. Once done,
// `window.__gcCollected` tells whether a garbage collection was detected.
//
// Garbage collections are detected with sentinels: detached elements only
// referenced by `WeakRef`s. One sentinel is needed per attempt because a
// successful `deref()` keeps its target alive until the end of the task.
//
// The allocations run in a new task because creating or dereferencing a
// `WeakRef` (e.g. when `statements` registers an element) also keeps its target
// alive until the end of the task. That task is scheduled with a 0 ms timer, so
// it runs before the pending mutations are processed.
NSString* RunAndCollectGarbageScript(NSString* statement) {
  return [NSString
      stringWithFormat:
          @"delete window.__gcCollected;"
           " (async () => {"
           " const sentinels = Array.from({length: %d},"
           " () => new WeakRef(document.createElement('div')));"
           " %@"
           " await new Promise(resolve => setTimeout(resolve));"
           " window.__gcCollected = sentinels.some(sentinel => {"
           " let a = []; for (let i = 0; i < %d; i++) { a.push({i}); }"
           " a = null; return !sentinel.deref(); });"
           " })(); true;",
          kMaxGarbageCollectionAttempts, statement,
          kGarbageCollectionAttemptObjectCount];
}

// HTML containing one form with a text field and a submit button.
constexpr NSString* kTestHTMLForm = @"<form name='form-name'>"
                                     "<input type='text' id='text'/>"
                                     "<input type='submit' id='button'/>"
                                     "</form>";
// HTML containing one form wrapping two iframe elements.
constexpr NSString* kTestHTMLFormWithIframes =
    @"<form name='form-name'>"
     "<iframe id='frame1' srcdoc='<form><input type=\"text\" name=\"username\" "
     "id=\"username\"></form>'></iframe>"
     "<iframe id='frame2' srcdoc='<form><input type=\"password\" "
     "name=\"password\" id=\"password\"></form>'></iframe>"
     "</form>";

// Returns the `FormData` representation of the form in `kTestHTMLForm`.
[[nodiscard]] FormData BuildTestFormData(std::string frame_id) {
  std::optional<base::UnguessableToken> host_frame =
      DeserializeJavaScriptFrameId(frame_id);
  GURL url = GURL("https://chromium.test/");

  FormData test_form_data;
  test_form_data.set_name(u"form-name");
  test_form_data.set_main_frame_origin(url::Origin::Create(url));
  test_form_data.set_url(url);
  test_form_data.set_action(url);
  test_form_data.set_name_attribute(u"form-name");
  test_form_data.set_renderer_id(FormRendererId(1));
  test_form_data.set_host_frame(LocalFrameToken(*host_frame));

  FormFieldData test_field_data;
  test_field_data.set_name(u"text");
  test_field_data.set_origin(url::Origin::Create(url));
  test_field_data.set_form_control_type(FormControlType::kInputText);
  test_field_data.set_host_frame(LocalFrameToken(*host_frame));
  test_field_data.set_host_form_id(test_form_data.renderer_id());
  test_field_data.set_host_form_signature(
      FormSignature(14616800528926333697ul));
  test_field_data.set_renderer_id(FieldRendererId(2));
  test_field_data.set_form_control_ax_id(2);
  test_field_data.set_id_attribute(u"text");
  test_field_data.set_max_length(FormFieldData::kDefaultMaxLength);

  test_form_data.set_fields({test_field_data});

  return test_form_data;
}

}  // namespace

// Tests fixture for FormActivityTabHelper class.
class FormActivityTabHelperTest : public AutofillTestWithWebState {
 public:
  FormActivityTabHelperTest()
      : AutofillTestWithWebState(std::make_unique<web::FakeWebClient>()) {
    web::FakeWebClient* web_client =
        static_cast<web::FakeWebClient*>(GetWebClient());
    std::vector<JavaScriptFeature*> features = {
        FormHandlersJavaScriptFeature::GetInstance(),
        AutofillJavaScriptFeature::GetInstance(),
        ProgrammaticFormSubmissionHandlerJavaScriptFeature::GetInstance(),
    };
    web_client->SetJavaScriptFeatures(features);
  }

  void SetUp() override {
    web::WebTestWithWebState::SetUp();

    FormActivityTabHelper* tab_helper =
        FormActivityTabHelper::GetOrCreateForWebState(web_state());
    observer_ = std::make_unique<TestFormActivityObserver>(web_state());
    tab_helper->AddObserver(observer_.get());
  }

  void TearDown() override {
    [web_state()->GetView() removeFromSuperview];
    FormActivityTabHelper* tab_helper =
        FormActivityTabHelper::GetOrCreateForWebState(web_state());
    tab_helper->RemoveObserver(observer_.get());
    web::WebTestWithWebState::TearDown();
  }

 protected:
  // Attaches the `WebState` view to the key window and makes the web view first
  // responder so WebKit dispatches trusted `focus` events from
  // `element.focus()`. Must be called after `LoadHtml()`.
  [[nodiscard]] bool FocusWebViewInKeyWindow() {
    bool attached = false;
    for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
      UIWindowScene* window_scene = base::apple::ObjCCast<UIWindowScene>(scene);
      if (!window_scene) {
        continue;
      }
      for (UIWindow* window in window_scene.windows) {
        if (window.isKeyWindow) {
          UIView* view = web_state()->GetView();
          view.frame = window.bounds;
          [window.rootViewController.view addSubview:view];
          web_state()->WasShown();
          attached = true;
          break;
        }
      }
      if (attached) {
        break;
      }
    }
    if (!attached) {
      ADD_FAILURE() << "No key window found for attaching WebState view.";
      return false;
    }
    [web_state()->GetWebViewProxy() becomeFirstResponder];
    return WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
      return [ExecuteJavaScript(@"document.hasFocus()") isEqual:@YES];
    });
  }

  WebFrame* WaitForMainFrame(web::ContentWorld content_world) {
    __block WebFrame* main_frame = nullptr;
    EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^bool {
      web::WebFramesManager* frames_manager =
          web_state()->GetWebFramesManager(content_world);
      main_frame = frames_manager->GetMainWebFrame();
      return main_frame != nullptr;
    }));
    return main_frame;
  }

  WebFrame* WaitForMainFrame() {
    return WaitForMainFrame(ContentWorldForAutofillJavascriptFeatures());
  }

  // Verifies the form activity params received after a form mutation.
  void ValidateParamsAfterFormChangedEvent(const FormActivityParams& params) {
    FormActivityParams expected_activity_params;
    expected_activity_params.frame_id = WaitForMainFrame()->GetFrameId();
    expected_activity_params.is_main_frame = true;
    expected_activity_params.type =
        FormActivityParams::ActivityType::kFormChanged;

    EXPECT_EQ(params, expected_activity_params);
  }

  // Returns the value of `__gCrHasBeenPassword` symbol for the specified HTML
  // element
  id GetHasBeenPasswordForElement(NSString* element_id) {
    NSString* script =
        [NSString stringWithFormat:@"document.getElementById('%@')[Symbol.for('"
                                   @"__gCrHasBeenPassword')]",
                                   element_id];
    return ExecuteJavaScript(script);
  }

  base::HistogramTester histogram_tester_;
  std::unique_ptr<TestFormActivityObserver> observer_;
};

// Tests that a password input element added dynamically is marked as has been
// password.
TEST_F(FormActivityTabHelperTest, TestPasswordSymbolSetOnNewElement) {
  // Load an empty page so main_frame exists.
  LoadHtml(@"<div />");

  web::WebFramesManager* frames_manager =
      AutofillJavaScriptFeature::GetInstance()->GetWebFramesManager(
          web_state());
  web::WebFrame* main_frame = frames_manager->GetMainWebFrame();
  ASSERT_TRUE(main_frame);

  FormHandlersJavaScriptFeature::GetInstance()->TrackFormMutations(
      main_frame, /*mutation_tracking_delay=*/200);

  // Adds a password input in the page to see if the mutation callback
  // will set the attribute correctly.
  ExecuteJavaScript(
      @"document.body.innerHTML = '<input type=\"password\" id=\"pw\"/>';");
  ExecuteJavaScript(
      @"__gCrWeb.getRegisteredApi('autofill').getFunction('extractForms')("
      @"false);");

  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^bool {
    return [GetHasBeenPasswordForElement(@"pw") isEqual:@YES];
  }));
}

// Tests that an input is marked as has been password when the type changes to
// password.
TEST_F(FormActivityTabHelperTest, TestPasswordSymbolSetOnTypeChange) {
  LoadHtml(@"<input type='text' id='user'/>"
            "<input type='email' id='email'/>"
            "<input type='password' id='pw'/>");

  web::WebFramesManager* frames_manager =
      AutofillJavaScriptFeature::GetInstance()->GetWebFramesManager(
          web_state());
  web::WebFrame* main_frame = frames_manager->GetMainWebFrame();
  ASSERT_TRUE(main_frame);

  FormHandlersJavaScriptFeature::GetInstance()->TrackFormMutations(
      main_frame, /*mutation_tracking_delay=*/200);
  ExecuteJavaScript(
      @"__gCrWeb.getRegisteredApi('autofill').getFunction('extractForms')("
      @"false);");

  // Loading the page should have set the attribute since the input is a
  // password.
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^bool {
    return [GetHasBeenPasswordForElement(@"pw") isEqual:@YES];
  }));

  // Change the type to text to simulate `Show Password`.
  ExecuteJavaScript(@"document.getElementById('pw').type = 'text';"
                     "document.getElementById('email').remove();");

  // The input still have the attribute set correctly.
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^bool {
    return [GetHasBeenPasswordForElement(@"pw") isEqual:@YES];
  }));
}

// Tests that password inputs revealed to text and text inputs switched to
// password before Autofill scans the page or enables form mutation tracking are
// marked as having been password fields, while non-input elements and inputs
// switched to non-text types are not marked (or have the mark cleared).
TEST_F(FormActivityTabHelperTest,
       TestPasswordSymbolSetWhenRevealedBeforeAutofillScan) {
  LoadHtml(@"<input type='password' id='pw' value='secret'/>"
            "<input type='PASSWORD' id='pw_upper' value='secret'/>"
            "<input type='password' id='pw_removed' value='secret'/>"
            "<input type='text' id='text_to_pw' value='secret'/>"
            "<input type='password' id='pw_to_checkbox' value='secret'/>"
            "<button type='password' id='non_input'></button>");

  ExecuteJavaScript(
      @"document.getElementById('pw').type = 'text';"
       "document.getElementById('pw_upper').type = 'text';"
       "document.getElementById('pw_removed').removeAttribute('type');"
       "document.getElementById('text_to_pw').type = 'password';"
       "document.getElementById('pw_to_checkbox').type = 'checkbox';"
       "document.getElementById('non_input').setAttribute('type', 'submit');");

  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^bool {
    return [GetHasBeenPasswordForElement(@"pw") isEqual:@YES] &&
           [GetHasBeenPasswordForElement(@"pw_upper") isEqual:@YES] &&
           [GetHasBeenPasswordForElement(@"pw_removed") isEqual:@YES] &&
           [GetHasBeenPasswordForElement(@"text_to_pw") isEqual:@YES];
  }));
  EXPECT_FALSE([GetHasBeenPasswordForElement(@"pw_to_checkbox") isEqual:@YES]);
  EXPECT_FALSE([GetHasBeenPasswordForElement(@"non_input") isEqual:@YES]);

  // Switching a previously marked text field to a non-text type clears the
  // symbol, mirroring Blink's UpdateHasBeenPasswordField.
  ExecuteJavaScript(@"document.getElementById('pw').type = 'checkbox';");
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^bool {
    return ![GetHasBeenPasswordForElement(@"pw") isEqual:@YES];
  }));
}

// Tests that an input revealed from password to text synchronously during
// initial page load is still marked as having been a password field.
TEST_F(FormActivityTabHelperTest,
       TestPasswordSymbolSetWhenRevealedDuringPageLoad) {
  LoadHtml(@"<input type='password' id='pw' value='secret'/>"
            "<script>document.getElementById('pw').type = 'text';</script>");

  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^bool {
    return [GetHasBeenPasswordForElement(@"pw") isEqual:@YES];
  }));
}

// Tests that password type-change tracking keeps working even after form
// mutation tracking is stopped.
TEST_F(FormActivityTabHelperTest,
       TestPasswordSymbolPersistsAfterStoppingFormMutationTracking) {
  LoadHtml(@"<input type='password' id='pw' value='secret'/>");

  WebFrame* main_frame = WaitForMainFrame();
  ASSERT_TRUE(main_frame);

  FormHandlersJavaScriptFeature::GetInstance()->TrackFormMutations(
      main_frame, /*mutation_tracking_delay=*/200);
  FormHandlersJavaScriptFeature::GetInstance()->TrackFormMutations(
      main_frame, /*mutation_tracking_delay=*/0);

  ExecuteJavaScript(@"document.getElementById('pw').type = 'text';");

  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^bool {
    return [GetHasBeenPasswordForElement(@"pw") isEqual:@YES];
  }));
}

// Tests that observer is called on form submission using submit control.
TEST_F(FormActivityTabHelperTest, TestObserverDocumentSubmitted) {
  LoadHtml(kTestHTMLForm);

  WebFrame* main_frame = WaitForMainFrame();
  ASSERT_TRUE(main_frame);

  ASSERT_FALSE(observer_->submit_document_info());

  FormData test_form_data = BuildTestFormData(main_frame->GetFrameId());

  ExecuteJavaScript(@"document.getElementById('button').click();");
  ASSERT_TRUE(observer_->submit_document_info());
  EXPECT_EQ(main_frame->GetFrameId(),
            observer_->submit_document_info()->sender_frame_id);
  EXPECT_THAT(
      WithoutUnserializedData(observer_->submit_document_info()->form_data),
      FormDataEq(WithoutUnserializedData(test_form_data)));

  EXPECT_FALSE(observer_->submit_document_info()->has_user_gesture);

  histogram_tester_.ExpectUniqueSample(kProgrammaticFormSubmissionHistogram,
                                       false, 1);

  histogram_tester_.ExpectUniqueSample(kFormSubmissionOutcomeHistogram, 0, 1);
  histogram_tester_.ExpectTotalCount(kInvalidSubmittedFormReasonHistogram, 0);

  // Verify that there isn't any form activity metric recorded as the form
  // submit signals aren't covered.
  histogram_tester_.ExpectTotalCount("Autofill.iOS.FormActivity.DropCount", 0);
  histogram_tester_.ExpectTotalCount("Autofill.iOS.FormActivity.SendCount", 0);
  histogram_tester_.ExpectTotalCount("Autofill.iOS.FormActivity.SendRatio", 0);
}

// Tests that submit event from same-origin iframe correctly delivered to
// WebStateObserver.
TEST_F(FormActivityTabHelperTest, FormSubmittedFromSameOriginIFrame) {
  LoadHtml(@"<iframe id='frame1'></iframe>");
  ExecuteJavaScript(
      @"document.getElementById('frame1').contentDocument.body.innerHTML = "
       "'<form id=\"form1\">"
       "<input type=\"password\" name=\"password\" id=\"id2\">"
       "<input type=\"submit\" id=\"submit_input\"/>"
       "</form>'");
  ExecuteJavaScript(
      @"document.getElementById('frame1').contentDocument.getElementById('"
      @"submit_input').click();");
  TestSubmitDocumentInfo* info = observer_->submit_document_info();
  ASSERT_TRUE(info);
  EXPECT_EQ(u"form1", info->form_data.name());
}

// Tests that observer is called on form activity (input event).
// TODO(crbug.com/40902648): Disabled test due to bot failure. Re-enable when
// fixed.
TEST_F(FormActivityTabHelperTest,
       DISABLED_TestObserverFormActivityFrameMessaging) {
  LoadHtml(@"<form name='form-name'>"
            "<input type='input' name='field-name' id='fieldid'/>"
            "</form>");

  WebFrame* main_frame = WaitForMainFrame();
  ASSERT_TRUE(main_frame);

  ASSERT_FALSE(observer_->form_activity_info());
  // First call will set document.activeElement (which is usually set by user
  // action. Second call will trigger the message.
  ExecuteJavaScript(@"document.getElementById('fieldid').focus();");
  ASSERT_FALSE(observer_->form_activity_info());
  ExecuteJavaScript(@"document.getElementById('fieldid').focus();");
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool {
        return observer_->form_activity_info() != nullptr;
      }));
  EXPECT_EQ(main_frame->GetFrameId(),
            observer_->form_activity_info()->sender_frame_id);
  EXPECT_EQ("form-name",
            observer_->form_activity_info()->form_activity.form_name);
  EXPECT_EQ(FormActivityParams::FieldType::kText,
            observer_->form_activity_info()->form_activity.field_type);
  EXPECT_EQ(FormActivityParams::ActivityType::kFocus,
            observer_->form_activity_info()->form_activity.type);
  EXPECT_EQ("", observer_->form_activity_info()->form_activity.value);
  EXPECT_TRUE(observer_->form_activity_info()->form_activity.is_main_frame);
  EXPECT_TRUE(observer_->form_activity_info()->form_activity.has_user_gesture);
}

// Tests that keyup event is not delivered to WebStateObserver if the element is
// not focused.
TEST_F(FormActivityTabHelperTest, KeyUpEventNotFocused) {
  LoadHtml(@"<input id='test'/>");
  ASSERT_FALSE(observer_->form_activity_info());
  ExecuteJavaScript(@"var e = document.getElementById('test');"
                     "var ev = new KeyboardEvent('keyup', {bubbles:true});"
                     "e.dispatchEvent(ev);");

  // Pump the run loop to get the renderer response.
  WaitForBackgroundTasks();

  TestFormActivityInfo* info = observer_->form_activity_info();
  ASSERT_FALSE(info);
}

// Tests that focus event correctly delivered to WebStateObserver.
TEST_F(FormActivityTabHelperTest, FocusMainFrame) {
  LoadHtml(@"<form>"
            "<input type='text' name='username' id='id1'>"
            "<input type='password' name='password' id='id2'>"
            "</form>");
  ASSERT_FALSE(observer_->form_activity_info());
  ExecuteJavaScript(@"var el = document.getElementById('id1');"
                    @"el.focus();"
                    @"el.dispatchEvent(new Event('focus', {bubbles: true}));");
  TestFormActivityObserver* block_observer = observer_.get();
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return block_observer->form_activity_info() != nullptr;
  }));
  TestFormActivityInfo* info = observer_->form_activity_info();
  ASSERT_TRUE(info);
  EXPECT_EQ(FormActivityParams::ActivityType::kFocus, info->form_activity.type);
  EXPECT_FALSE(info->form_activity.input_missing);
}

namespace {

// Records `(field_identifier, type, has_user_gesture)` for each observed form
// activity.
class FormActivityRecorder : public FormActivityObserver {
 public:
  struct ActivityRecord {
    std::string field_identifier;
    FormActivityParams::ActivityType type;
    bool has_user_gesture;

    bool operator==(const ActivityRecord&) const = default;
  };

  void FormActivityRegistered(web::WebState* web_state,
                              web::WebFrame* sender_frame,
                              const FormActivityParams& params) override {
    records_.push_back(
        {params.field_identifier, params.type, params.has_user_gesture});
  }

  const std::vector<ActivityRecord>& records() const { return records_; }

  void Clear() { records_.clear(); }

 private:
  std::vector<ActivityRecord> records_;
};

}  // namespace

// Tests that synthetic blur events dispatched after an element has genuinely
// lost focus are ignored.
TEST_F(FormActivityTabHelperTest, SyntheticBlurIgnoredAfterElementBlurs) {
  LoadHtml(@"<form>"
            "<input type='text' name='username' id='id1'>"
            "<input type='password' name='password' id='id2'>"
            "</form>");
  ASSERT_FALSE(observer_->form_activity_info());

  // Focus `id1`.
  ExecuteJavaScript(@"var el = document.getElementById('id1');"
                    @"el.focus();"
                    @"el.dispatchEvent(new Event('focus', {bubbles: true}));");
  TestFormActivityObserver* block_observer = observer_.get();
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return block_observer->form_activity_info() != nullptr &&
           block_observer->form_activity_info()->form_activity.type ==
               FormActivityParams::ActivityType::kFocus;
  }));

  // Genuinely blur `id1`, delivering the blur once and clearing
  // `lastFocusedElement`.
  ExecuteJavaScript(@"var el = document.getElementById('id1');"
                    @"el.blur();"
                    @"el.dispatchEvent(new Event('blur', {bubbles: true}));");
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return block_observer->form_activity_info()->form_activity.type ==
           FormActivityParams::ActivityType::kBlur;
  }));

  FormActivityRecorder recorder;
  base::ScopedObservation<FormActivityTabHelper, FormActivityObserver>
      observation(&recorder);
  observation.Observe(
      FormActivityTabHelper::GetOrCreateForWebState(web_state()));

  // Dispatching another synthetic blur on the unfocused `id1` must not produce
  // a form activity message. Schedule a focus on `id2` on the next macrotask so
  // FIFO timer ordering guarantees any spurious `blur` message from `id1` is
  // delivered before `id2`'s focus message reaches the browser.
  ExecuteJavaScript(@"document.getElementById('id1').dispatchEvent("
                    @"    new Event('blur', {bubbles: true}));"
                    @"setTimeout(function() {"
                    @"  var el2 = document.getElementById('id2');"
                    @"  el2.focus();"
                    @"  el2.dispatchEvent(new Event('focus', {bubbles: true}));"
                    @"}, 0);");
  FormActivityRecorder* recorder_ptr = &recorder;
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return std::ranges::any_of(
        recorder_ptr->records(),
        [](const FormActivityRecorder::ActivityRecord& record) {
          return record.field_identifier == "id2" &&
                 record.type == FormActivityParams::ActivityType::kFocus;
        });
  }));
  EXPECT_THAT(
      recorder.records(),
      Not(Contains(Field(
          &FormActivityRecorder::ActivityRecord::field_identifier, "id1"))));
}

// Tests that a pending trusted `focus` event is not downgraded by a same-turn
// untrusted `focus` and is flushed instead of overwritten when the same field
// synchronously dispatches a follow-up `keyup` event on the same runloop turn.
TEST_F(FormActivityTabHelperTest, FocusPreservedBeforeSameTurnKeyUp) {
  LoadHtml(@"<form>"
            "<input type='text' name='username' id='id1'>"
            "</form>");
  ASSERT_TRUE(FocusWebViewInKeyWindow());

  FormActivityRecorder recorder;
  base::ScopedObservation<FormActivityTabHelper, FormActivityObserver>
      observation(&recorder);
  observation.Observe(
      FormActivityTabHelper::GetOrCreateForWebState(web_state()));

  // Dispatch a trusted `focus` via `el.focus()`, followed in the same turn by
  // an untrusted `focus` (which must not downgrade `hasUserGesture`) and a
  // `keyup` (which must flush the trusted `focus` first).
  ExecuteJavaScript(@"var el = document.getElementById('id1');"
                    @"el.focus();"
                    @"el.dispatchEvent(new Event('focus', {bubbles: true}));"
                    @"el.dispatchEvent("
                    @"    new KeyboardEvent('keyup', {bubbles: true}));");

  FormActivityRecorder* recorder_ptr = &recorder;
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return std::ranges::any_of(
        recorder_ptr->records(),
        [](const FormActivityRecorder::ActivityRecord& record) {
          return record.field_identifier == "id1" &&
                 record.type == FormActivityParams::ActivityType::kKeyUp;
        });
  }));

  EXPECT_THAT(recorder.records(),
              ElementsAre(
                  FormActivityRecorder::ActivityRecord{
                      "id1", FormActivityParams::ActivityType::kFocus,
                      /*has_user_gesture=*/true},
                  FormActivityRecorder::ActivityRecord{
                      "id1", FormActivityParams::ActivityType::kKeyUp,
                      /*has_user_gesture=*/false}));
}

// Tests that a same-turn untrusted `blur` does not overwrite a pending trusted
// `focus` message.
TEST_F(FormActivityTabHelperTest,
       SameTurnUntrustedBlurDoesNotOverwriteTrustedFocus) {
  LoadHtml(@"<form>"
            "<input type='text' name='username' id='id1'>"
            "<input type='text' name='sentinel' id='sentinel'>"
            "</form>");
  ASSERT_TRUE(FocusWebViewInKeyWindow());

  FormActivityRecorder recorder;
  base::ScopedObservation<FormActivityTabHelper, FormActivityObserver>
      observation(&recorder);
  observation.Observe(
      FormActivityTabHelper::GetOrCreateForWebState(web_state()));

  // Dispatch a trusted `focus` via `el.focus()`, followed in the same turn by
  // a synthetic (untrusted) `blur` while `el` stays focused, then focus
  // `sentinel` on the next macrotask so any trailing untrusted `blur` would
  // arrive before `sentinel`'s `focus`.
  ExecuteJavaScript(@"var el = document.getElementById('id1');"
                    @"el.focus();"
                    @"el.dispatchEvent(new Event('blur', {bubbles: true}));"
                    @"setTimeout(function() {"
                    @"  document.getElementById('sentinel').focus();"
                    @"}, 0);");

  FormActivityRecorder* recorder_ptr = &recorder;
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return std::ranges::any_of(
        recorder_ptr->records(),
        [](const FormActivityRecorder::ActivityRecord& record) {
          return record.field_identifier == "sentinel" &&
                 record.type == FormActivityParams::ActivityType::kFocus;
        });
  }));

  EXPECT_THAT(recorder.records(),
              ElementsAre(
                  FormActivityRecorder::ActivityRecord{
                      "id1", FormActivityParams::ActivityType::kFocus,
                      /*has_user_gesture=*/true},
                  FormActivityRecorder::ActivityRecord{
                      "sentinel", FormActivityParams::ActivityType::kFocus,
                      /*has_user_gesture=*/true}));
}

// Tests that a same-turn synthetic `reset` event does not overwrite a pending
// trusted `focus` message.
TEST_F(FormActivityTabHelperTest,
       SameTurnSyntheticResetDoesNotOverwriteTrustedFocus) {
  LoadHtml(@"<form>"
            "<input type='text' name='username' id='id1'>"
            "<input type='text' name='sentinel' id='sentinel'>"
            "</form>");
  ASSERT_TRUE(FocusWebViewInKeyWindow());

  FormActivityRecorder recorder;
  base::ScopedObservation<FormActivityTabHelper, FormActivityObserver>
      observation(&recorder);
  observation.Observe(
      FormActivityTabHelper::GetOrCreateForWebState(web_state()));

  // Dispatch a trusted `focus` via `el.focus()`, followed in the same turn by
  // a synthetic `reset`, then focus `sentinel` on the next macrotask.
  ExecuteJavaScript(@"var el = document.getElementById('id1');"
                    @"el.focus();"
                    @"el.dispatchEvent(new Event('reset', {bubbles: true}));"
                    @"setTimeout(function() {"
                    @"  document.getElementById('sentinel').focus();"
                    @"}, 0);");

  FormActivityRecorder* recorder_ptr = &recorder;
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return std::ranges::any_of(
        recorder_ptr->records(),
        [](const FormActivityRecorder::ActivityRecord& record) {
          return record.field_identifier == "sentinel" &&
                 record.type == FormActivityParams::ActivityType::kFocus;
        });
  }));

  EXPECT_THAT(recorder.records(),
              ElementsAre(
                  FormActivityRecorder::ActivityRecord{
                      "id1", FormActivityParams::ActivityType::kFocus,
                      /*has_user_gesture=*/true},
                  FormActivityRecorder::ActivityRecord{
                      "sentinel", FormActivityParams::ActivityType::kFocus,
                      /*has_user_gesture=*/true}));
}

namespace {

// Disables `kAutofillScopeFormActivityToFocusedFieldIos` before
// `FormActivityTabHelperTest` constructs its `WebState`.
class DisableFormActivityScopingSetup {
 public:
  DisableFormActivityScopingSetup() {
    scoped_feature_list_.InitAndDisableFeature(
        kAutofillScopeFormActivityToFocusedFieldIos);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class FormActivityTabHelperScopingDisabledTest
    : public DisableFormActivityScopingSetup,
      public FormActivityTabHelperTest {};

// Tests that disabling `kAutofillScopeFormActivityToFocusedFieldIos` wires the
// JS feature placeholder to false and restores legacy `sendMessageOnNextLoop`
// and `blur` behavior.
TEST_F(FormActivityTabHelperScopingDisabledTest,
       DisabledScopingFlagRestoresLegacyJsBehavior) {
  LoadHtml(@"<form>"
            "<input type='text' name='username' id='id1'>"
            "<input type='password' name='password' id='id2'>"
            "</form>");
  ASSERT_TRUE(FocusWebViewInKeyWindow());

  EXPECT_TRUE([ExecuteJavaScript(
      @"__gCrWeb.getRegisteredApi('autofill_form_features')."
      @"getFunction("
      @"'isAutofillScopeFormActivityToFocusedFieldEnabled')();") isEqual:@NO]);

  FormActivityRecorder recorder;
  base::ScopedObservation<FormActivityTabHelper, FormActivityObserver>
      observation(&recorder);
  observation.Observe(
      FormActivityTabHelper::GetOrCreateForWebState(web_state()));

  // Without scoping, a same-turn `keyup` overwrites the pending trusted `focus`
  // instead of flushing it first.
  ExecuteJavaScript(@"var el = document.getElementById('id1');"
                    @"el.focus();"
                    @"el.dispatchEvent("
                    @"    new KeyboardEvent('keyup', {bubbles: true}));");
  FormActivityRecorder* recorder_ptr = &recorder;
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return !recorder_ptr->records().empty();
  }));
  EXPECT_THAT(recorder.records(),
              ElementsAre(FormActivityRecorder::ActivityRecord{
                  "id1", FormActivityParams::ActivityType::kKeyUp,
                  /*has_user_gesture=*/false}));

  // Without scoping, a genuine `blur` does not clear `lastFocusedElement`, so a
  // subsequent synthetic `blur` on `id1` is still delivered before `id2` focus.
  recorder.Clear();
  ExecuteJavaScript(@"var el = document.getElementById('id1');"
                    @"el.blur();"
                    @"el.dispatchEvent(new Event('blur', {bubbles: true}));");
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return !recorder_ptr->records().empty();
  }));

  recorder.Clear();
  ExecuteJavaScript(@"document.getElementById('id1').dispatchEvent("
                    @"    new Event('blur', {bubbles: true}));"
                    @"setTimeout(function() {"
                    @"  var el2 = document.getElementById('id2');"
                    @"  el2.focus();"
                    @"  el2.dispatchEvent(new Event('focus', {bubbles: true}));"
                    @"}, 0);");
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return std::ranges::any_of(
        recorder_ptr->records(),
        [](const FormActivityRecorder::ActivityRecord& record) {
          return record.field_identifier == "id2" &&
                 record.type == FormActivityParams::ActivityType::kFocus;
        });
  }));
  EXPECT_THAT(recorder.records(),
              Contains(FormActivityRecorder::ActivityRecord{
                  "id1", FormActivityParams::ActivityType::kBlur,
                  /*has_user_gesture=*/false}));
}

}  // namespace

// Tests using only fakes do not need to create a real WebState.
using FormActivityTabHelperUnitTest = PlatformTest;

// Tests that reentrant observer notifications (such as a form.removal message
// dispatched while handling a form.activity message due to a nested run loop)
// do not crash.
TEST_F(FormActivityTabHelperUnitTest, ReentrantObserverNotification) {
  class ReentrantFormActivityObserver : public FormActivityObserver {
   public:
    explicit ReentrantFormActivityObserver(base::OnceClosure on_activity)
        : on_activity_(std::move(on_activity)) {}

    void FormActivityRegistered(web::WebState* web_state,
                                web::WebFrame* sender_frame,
                                const FormActivityParams& params) override {
      if (on_activity_) {
        std::move(on_activity_).Run();
      }
    }

   private:
    base::OnceClosure on_activity_;
  };

  web::FakeWebState fake_web_state;
  auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
  web::FakeWebFramesManager* frames_manager_ptr = frames_manager.get();
  fake_web_state.SetWebFramesManager(
      ContentWorldForAutofillJavascriptFeatures(), std::move(frames_manager));
  auto main_frame =
      web::FakeWebFrame::CreateMainWebFrame(GURL("https://chromium.test/"));
  web::WebFrame* main_frame_ptr = main_frame.get();
  frames_manager_ptr->AddWebFrame(std::move(main_frame));

  FormActivityTabHelper* tab_helper =
      FormActivityTabHelper::GetOrCreateForWebState(&fake_web_state);
  TestFormActivityObserver test_observer(&fake_web_state);
  tab_helper->AddObserver(&test_observer);

  ReentrantFormActivityObserver reentrant_observer(
      base::BindLambdaForTesting([&]() {
        auto removal_body =
            base::Value(base::DictValue()
                            .Set("command", "form.removal")
                            .Set("frameID", main_frame_ptr->GetFrameId())
                            .Set("removedFormIDs", "[\"1\"]")
                            .Set("removedFieldIDs", "[]"));
        web::ScriptMessage removal_message(
            std::make_unique<base::Value>(std::move(removal_body)),
            /*is_user_interacting=*/true,
            /*is_main_frame=*/true,
            /*request_url=*/std::nullopt, main_frame_ptr->GetSecurityOrigin());
        tab_helper->OnFormMessageReceived(&fake_web_state, removal_message);
      }));

  tab_helper->AddObserver(&reentrant_observer);

  auto activity_body =
      base::Value(base::DictValue()
                      .Set("command", "form.activity")
                      .Set("frameID", main_frame_ptr->GetFrameId())
                      .Set("formName", "form1")
                      .Set("formRendererID", "1")
                      .Set("fieldIdentifier", "id1")
                      .Set("fieldRendererID", "2")
                      .Set("fieldType", "text")
                      .Set("type", "focus")
                      .Set("value", "")
                      .Set("hasUserGesture", true));
  web::ScriptMessage activity_message(
      std::make_unique<base::Value>(std::move(activity_body)),
      /*is_user_interacting=*/true,
      /*is_main_frame=*/true,
      /*request_url=*/std::nullopt, main_frame_ptr->GetSecurityOrigin());
  tab_helper->OnFormMessageReceived(&fake_web_state, activity_message);

  tab_helper->RemoveObserver(&reentrant_observer);
  tab_helper->RemoveObserver(&test_observer);

  EXPECT_TRUE(test_observer.form_activity_info());
  EXPECT_TRUE(test_observer.form_removal_info());
}

namespace {

// Observer that removes the sender frame while being notified, emulating a
// frame destroyed by a nested run loop during observer notifications.
class FrameRemovingFormActivityObserver : public FormActivityObserver {
 public:
  explicit FrameRemovingFormActivityObserver(
      web::FakeWebFramesManager* frames_manager)
      : frames_manager_(frames_manager) {}

  void FormActivityRegistered(web::WebState* web_state,
                              web::WebFrame* sender_frame,
                              const FormActivityParams& params) override {
    frames_manager_->RemoveWebFrame(sender_frame->GetFrameId());
  }

  void FormRemoved(web::WebState* web_state,
                   web::WebFrame* sender_frame,
                   const FormRemovalParams& params) override {
    frames_manager_->RemoveWebFrame(sender_frame->GetFrameId());
  }

 private:
  raw_ptr<web::FakeWebFramesManager> frames_manager_;
};

// Test fixture for notifications where the sender frame is destroyed by an
// observer before all observers are notified.
class FormActivityTabHelperFrameDestroyedTest : public PlatformTest {
 protected:
  FormActivityTabHelperFrameDestroyedTest() {
    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    frames_manager_ = frames_manager.get();
    web_state_.SetWebFramesManager(ContentWorldForAutofillJavascriptFeatures(),
                                   std::move(frames_manager));
    auto main_frame =
        web::FakeWebFrame::CreateMainWebFrame(GURL("https://chromium.test/"));
    frame_id_ = main_frame->GetFrameId();
    frame_origin_ = main_frame->GetSecurityOrigin();
    frames_manager_->AddWebFrame(std::move(main_frame));

    tab_helper_ = FormActivityTabHelper::GetOrCreateForWebState(&web_state_);
    frame_removing_observer_ =
        std::make_unique<FrameRemovingFormActivityObserver>(frames_manager_);
    test_observer_ = std::make_unique<TestFormActivityObserver>(&web_state_);
    // Observers are notified in insertion order, so `test_observer_` is
    // notified after the frame is removed.
    tab_helper_->AddObserver(frame_removing_observer_.get());
    tab_helper_->AddObserver(test_observer_.get());
  }

  ~FormActivityTabHelperFrameDestroyedTest() override {
    tab_helper_->RemoveObserver(test_observer_.get());
    tab_helper_->RemoveObserver(frame_removing_observer_.get());
  }

  // Sends a form message with `body` from the main frame.
  void SendMessage(base::DictValue body) {
    web::ScriptMessage message(std::make_unique<base::Value>(std::move(body)),
                               /*is_user_interacting=*/true,
                               /*is_main_frame=*/true,
                               /*request_url=*/std::nullopt, frame_origin_);
    tab_helper_->OnFormMessageReceived(&web_state_, message);
  }

  web::FakeWebState web_state_;
  raw_ptr<web::FakeWebFramesManager> frames_manager_;
  std::string frame_id_;
  url::Origin frame_origin_;
  raw_ptr<FormActivityTabHelper> tab_helper_;
  std::unique_ptr<FrameRemovingFormActivityObserver> frame_removing_observer_;
  std::unique_ptr<TestFormActivityObserver> test_observer_;
};

}  // namespace

// Tests that observers are no longer notified of form activity once the sender
// frame is destroyed during notifications.
TEST_F(FormActivityTabHelperFrameDestroyedTest, FormActivity) {
  SendMessage(base::DictValue()
                  .Set("command", "form.activity")
                  .Set("frameID", frame_id_)
                  .Set("formName", "form1")
                  .Set("formRendererID", "1")
                  .Set("fieldIdentifier", "id1")
                  .Set("fieldRendererID", "2")
                  .Set("fieldType", "text")
                  .Set("type", "focus")
                  .Set("value", "")
                  .Set("hasUserGesture", true));

  EXPECT_FALSE(frames_manager_->GetFrameWithId(frame_id_));
  EXPECT_FALSE(test_observer_->form_activity_info());
}

// Tests that observers are no longer notified of form removal once the sender
// frame is destroyed during notifications.
TEST_F(FormActivityTabHelperFrameDestroyedTest, FormRemoval) {
  SendMessage(base::DictValue()
                  .Set("command", "form.removal")
                  .Set("frameID", frame_id_)
                  .Set("removedFormIDs", "[\"1\"]")
                  .Set("removedFieldIDs", "[]"));

  EXPECT_FALSE(frames_manager_->GetFrameWithId(frame_id_));
  EXPECT_FALSE(test_observer_->form_removal_info());
}

using FormActivityTabHelperSubmissionCountTest = PlatformTest;

// Tests that malformed `form.submit.count` messages record `kCantParse` and do
// not crash or hang, while valid messages record the expected histograms.
TEST_F(FormActivityTabHelperSubmissionCountTest, Validation) {
  web::FakeWebState web_state;
  FormActivityTabHelper* tab_helper =
      FormActivityTabHelper::GetOrCreateForWebState(&web_state);
  auto send_message = [&](base::DictValue body) {
    web::ScriptMessage message(std::make_unique<base::Value>(std::move(body)),
                               /*is_user_interacting=*/true,
                               /*is_main_frame=*/true,
                               /*request_url=*/std::nullopt, url::Origin());
    tab_helper->OnFormMessageReceived(&web_state, message);
  };

  base::HistogramTester histogram_tester;

  // Missing all fields.
  send_message(base::DictValue().Set("command", "form.submit.count"));
  // Invalid source.
  send_message(base::DictValue()
                   .Set("command", "form.submit.count")
                   .Set("source", 99)
                   .Set("htmlEvent", 1)
                   .Set("programmatic", 0));
  // Fractional source.
  send_message(base::DictValue()
                   .Set("command", "form.submit.count")
                   .Set("source", 0.5)
                   .Set("htmlEvent", 1)
                   .Set("programmatic", 0));
  // Out-of-int-range source.
  send_message(base::DictValue()
                   .Set("command", "form.submit.count")
                   .Set("source", 1.0e20)
                   .Set("htmlEvent", 1)
                   .Set("programmatic", 0));
  // Missing htmlEvent.
  send_message(base::DictValue()
                   .Set("command", "form.submit.count")
                   .Set("source", 0)
                   .Set("programmatic", 1));
  // Missing programmatic.
  send_message(base::DictValue()
                   .Set("command", "form.submit.count")
                   .Set("source", 0)
                   .Set("htmlEvent", 1));
  // Negative count.
  send_message(base::DictValue()
                   .Set("command", "form.submit.count")
                   .Set("source", 0)
                   .Set("htmlEvent", -1)
                   .Set("programmatic", 0));
  // Excessive count.
  send_message(base::DictValue()
                   .Set("command", "form.submit.count")
                   .Set("source", 0)
                   .Set("htmlEvent", 1.0e9)
                   .Set("programmatic", 0));
  // Fractional count.
  send_message(base::DictValue()
                   .Set("command", "form.submit.count")
                   .Set("source", 0)
                   .Set("htmlEvent", 1.5)
                   .Set("programmatic", 0));

  histogram_tester.ExpectBucketCount(
      "Autofill.iOS.FormActivity.SubmissionDetectedBeforeProcessing.PerType."
      "FromAll",
      CountedSubmissionType::kCantParse, 9);
  histogram_tester.ExpectTotalCount(
      "Autofill.iOS.FormActivity.SubmissionDetectedBeforeProcessing.BatchSize",
      0);

  // Valid message.
  send_message(base::DictValue()
                   .Set("command", "form.submit.count")
                   .Set("source", 0)
                   .Set("htmlEvent", 2)
                   .Set("programmatic", 1));

  histogram_tester.ExpectBucketCount(
      "Autofill.iOS.FormActivity.SubmissionDetectedBeforeProcessing.PerType."
      "FromInstant",
      CountedSubmissionType::kHtmlEvent, 2);
  histogram_tester.ExpectBucketCount(
      "Autofill.iOS.FormActivity.SubmissionDetectedBeforeProcessing.PerType."
      "FromInstant",
      CountedSubmissionType::kProgrammatic, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.iOS.FormActivity.SubmissionDetectedBeforeProcessing.PerType."
      "FromAll",
      CountedSubmissionType::kHtmlEvent, 2);
  histogram_tester.ExpectBucketCount(
      "Autofill.iOS.FormActivity.SubmissionDetectedBeforeProcessing.PerType."
      "FromAll",
      CountedSubmissionType::kProgrammatic, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.iOS.FormActivity.SubmissionDetectedBeforeProcessing.BatchSize",
      3, 1);
}

// Tests that focus event from same-origin iframe correctly delivered to
// WebStateObserver.
TEST_F(FormActivityTabHelperTest, FocusSameOriginIFrame) {
  LoadHtml(@"<iframe id='frame1'></iframe>");
  ExecuteJavaScript(
      @"document.getElementById('frame1').contentDocument.body.innerHTML = "
       "'<form>"
       "<input type=\"text\" name=\"username\" id=\"id1\">"
       "<input type=\"password\" name=\"password\" id=\"id2\">"
       "</form>'");

  ExecuteJavaScript(
      @"var doc = document.getElementById('frame1').contentDocument;"
      @"var el = doc.getElementById('id1');"
      @"el.focus();"
      @"el.dispatchEvent(new Event('focus', {bubbles: true}));");
  TestFormActivityObserver* block_observer = observer_.get();
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return block_observer->form_activity_info() != nullptr;
  }));
  TestFormActivityInfo* info = observer_->form_activity_info();
  ASSERT_TRUE(info);
  EXPECT_EQ(FormActivityParams::ActivityType::kFocus, info->form_activity.type);
  EXPECT_FALSE(info->form_activity.input_missing);
}

// Tests that a new element that contains 'form' in the tag name does not
// trigger a form_changed event.
TEST_F(FormActivityTabHelperTest, AddCustomElement) {
  LoadHtml(@"<body></body>");
  web::WebFrame* main_frame = WaitForMainFrame();
  ASSERT_TRUE(main_frame);
  TrackFormMutations(main_frame);

  ExecuteJavaScript(@"var form = document.createElement('my-form');"
                    @"document.body.appendChild(form);");

  // Check that no activity is observed upon JS completion.
  TestFormActivityObserver* block_observer = observer_.get();
  __block TestFormActivityInfo* info = nil;
  EXPECT_FALSE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    info = block_observer->form_activity_info();
    return info != nil;
  }));
}

// Parameters for `FormMutationTest` covering all combinations of the form
// search and form mutation tracking optimization flags.
struct FormMutationTestParams {
  const char* name;
  bool optimize_form_search;
  bool optimize_track_form_mutations;
};

void PrintTo(const FormMutationTestParams& params, std::ostream* os) {
  *os << params.name;
}

// Initializes feature flags before `FormActivityTabHelperTest` constructs its
// `WebTaskEnvironment`.
class FormMutationFeatureSetup
    : public ::testing::WithParamInterface<FormMutationTestParams> {
 public:
  FormMutationFeatureSetup() {
    scoped_feature_list_.InitWithFeatureStates({
        {features::kAutofillOptimizationFormSearchIos,
         GetParam().optimize_form_search},
        {features::kAutofillTrackFormMutationsOptimizationIos,
         GetParam().optimize_track_form_mutations},
    });
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Test fixture verifying the behavior of FormActivityTabHelper when handling
// form mutation events. `FormMutationFeatureSetup` must stay first for the
// feature flags to be initialized before the helper.
class FormMutationTest : public FormMutationFeatureSetup,
                         public FormActivityTabHelperTest {
 protected:
  // Loads the specified HTML content, prepares for form mutation tracking.
  void LoadHtmlForMutationTest(NSString* html) {
    LoadHtml(html);
    web::WebFrame* main_frame = WaitForMainFrame();
    ASSERT_TRUE(main_frame);
    TrackFormMutations(main_frame);
    // Force fetching forms to set the elements renderer IDs.
    // Element IDs are set on demand, the first time they are queried for an
    // element. Setting them here make the tests easier to maintain because the
    // elements in a DOM will get the ID assigned in the order they appear in
    // the document.
    ASSERT_TRUE(SetUpUniqueIDs());
  }

  // Runs `statement`, then returns whether a garbage collection was detected
  // before the mutations are processed.
  bool RunAndCollectGarbage(NSString* statement) {
    ExecuteJavaScript(RunAndCollectGarbageScript(statement));
    __block id collected = nil;
    bool done = WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
      collected = ExecuteJavaScript(@"window.__gcCollected");
      return collected != nil;
    });
    return done && [collected boolValue];
  }

  // Waits for a `form_changed` event and validates its parameters.
  void ExpectFormChangedEvent() {
    TestFormActivityObserver* block_observer = observer_.get();
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
      return block_observer->form_activity_info() != nullptr;
    }));
    ValidateParamsAfterFormChangedEvent(
        observer_->form_activity_info()->form_activity);
  }

  /**
   * Removes the specified HTML element from the DOM and returns the
   * corresponding form removal parameters.
   *  - `element_id`  The ID of the HTML element to remove.
   * Retruns an `std::optional` containing the `FormRemovalParams` if the
   * removal was successful and the event was received within the timeout;
   * otherwise, an empty `std::optional`.
   */
  std::optional<FormRemovalParams> RemoveElement(NSString* element_id) {
    ExecuteJavaScript(
        [NSString stringWithFormat:@"document.getElementById('%@').remove();",
                                   element_id]);

    TestFormActivityObserver* block_observer = observer_.get();
    __block TestFormRemovalInfo* info = nil;

    // Wait for form removal message delivery.
    bool form_removal_info_received =
        WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
          info = block_observer->form_removal_info();
          return info != nil;
        });

    if (!form_removal_info_received) {
      return std::nullopt;
    }

    web::WebFrame* main_frame = WaitForMainFrame();
    CHECK(main_frame);

    EXPECT_EQ(main_frame->GetFrameId(), info->sender_frame_id);
    EXPECT_THAT(info->form_removal_params.frame_id,
                StrEq(main_frame->GetFrameId()));

    return info->form_removal_params;
  }

  // Forces fetching forms in the main frame which sets renderer IDs in the
  // relevant forms and fields. IDs are set in the order the elements appear in
  // the DOM tree.
  bool SetUpUniqueIDs() {
    WebFrame* main_frame = WaitForMainFrame();
    if (!main_frame) {
      return false;
    }

    __block bool finished = false;
    AutofillJavaScriptFeature::GetInstance()->FetchForms(
        main_frame, base::BindOnce(^(NSString* result) {
          finished = true;
        }));

    return WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^bool {
      return finished;
    });
  }
};

// Tests that observer is called on form removal.
TEST_P(FormMutationTest, PasswordFormRemovalRegistered) {
  LoadHtmlForMutationTest(
      @"<form name=\"form1\" id=\"form1\">"
       "<input type=\"text\" name=\"username\" id=\"id1\">"
       "<input type=\"password\" name=\"password\" id=\"id2\">"
       "<input type=\"submit\" id=\"submit_input\"/>"
       "</form>");

  ASSERT_FALSE(observer_->form_removal_info());

  std::optional<FormRemovalParams> form_removal_params =
      RemoveElement(/*element_id=*/@"form1");
  ASSERT_TRUE(form_removal_params);

  EXPECT_THAT(form_removal_params.value().removed_forms,
              ElementsAre(FormRendererId(1)));
  EXPECT_THAT(form_removal_params.value().removed_unowned_fields, IsEmpty());

  histogram_tester_.ExpectUniqueSample("Autofill.iOS.FormActivity.DropCount",
                                       /*sample=*/0,
                                       /*expected_bucket_count=*/1);
  histogram_tester_.ExpectUniqueSample("Autofill.iOS.FormActivity.SendCount",
                                       /*sample=*/1,
                                       /*expected_bucket_count=*/1);
  histogram_tester_.ExpectUniqueSample("Autofill.iOS.FormActivity.SendRatio",
                                       /*sample=*/100,
                                       /*expected_bucket_count=*/1);

  // Validates that only the removal event is received, since `form.removal`
  // already covers the fields removed with the form.
  ASSERT_FALSE(WaitUntilConditionOrTimeout(
      base::Milliseconds(kTrackFormMutationsDelayInMs * 2), ^bool {
        return observer_->number_of_events_received() > 1;
      }));
  EXPECT_FALSE(observer_->form_activity_info());
}

// Tests that removing a form whose field was registered before the form
// sends only `form.removal` and no `form_changed`.
TEST_P(FormMutationTest, RemoveFormWithFieldRegisteredFirst) {
  LoadHtml(@"<input id='field'>");
  ASSERT_TRUE(SetUpUniqueIDs());

  ExecuteJavaScript(@"const form = document.createElement('form');"
                    @"form.id = 'form1';"
                    @"form.appendChild(document.getElementById('field'));"
                    @"document.body.appendChild(form);"
                    @"true;");
  ASSERT_TRUE(SetUpUniqueIDs());
  TrackFormMutations(WaitForMainFrame());

  ASSERT_TRUE(RemoveElement(/*element_id=*/@"form1"));
  histogram_tester_.ExpectUniqueSample("Autofill.iOS.FormActivity.SendCount",
                                       /*sample=*/1,
                                       /*expected_bucket_count=*/1);
  EXPECT_FALSE(observer_->form_activity_info());
}

// Tests that removing a registered field into an unregistered detached form
// falls back to `form_changed` rather than sending `form.removal`.
TEST_P(FormMutationTest, RemoveFieldIntoUnregisteredForm) {
  LoadHtmlForMutationTest(@"<input id='field'>");

  ExecuteJavaScript(@"document.createElement('form').appendChild("
                    @"    document.getElementById('field')); true;");

  ExpectFormChangedEvent();
  EXPECT_FALSE(observer_->form_removal_info());
}

// Tests that removing an unowned control that is no longer autofillable
// triggers `form_changed`, since `form.removal` doesn't report it.
TEST_P(FormMutationTest, RemoveRegisteredControlTurnedHidden) {
  LoadHtmlForMutationTest(@"<input id='field' type='text'>");

  ExecuteJavaScript(@"const field = document.getElementById('field');"
                    @"field.type = 'hidden';"
                    @"field.remove();");

  ExpectFormChangedEvent();
  EXPECT_FALSE(observer_->form_removal_info());
}

// Tests that removing non-password form triggers
// 'form_removed" event.
TEST_P(FormMutationTest, RemoveNonPasswordForm) {
  // Load html with one form.
  LoadHtmlForMutationTest(@"<form id='form1'>"
                           "<input type='text'>"
                           "</form>");

  std::optional<FormRemovalParams> form_removal_params =
      RemoveElement(/*element_id=*/@"form1");

  ASSERT_TRUE(form_removal_params);
  EXPECT_THAT(form_removal_params.value().removed_forms,
              ElementsAre(FormRendererId(1)));
  EXPECT_THAT(form_removal_params.value().removed_unowned_fields, IsEmpty());
}

// Tests that the removal of a form and an unowned field that the page doesn't
// reference anymore is reported even if a garbage collection runs before the
// mutations are processed.
TEST_P(FormMutationTest, RemoveUnreferencedElementsWithGarbageCollection) {
  LoadHtmlForMutationTest(@"<form id='form1'><input type='password'></form>"
                           "<div id='div'>"
                           "<form><input type='password'></form>"
                           "<input type='text'>"
                           "</div>");

  // Removes the first form and waits for its removal to be processed.
  ASSERT_TRUE(RemoveElement(/*element_id=*/@"form1"));

  // Starts a new timer by removing the div, then runs the GC while the timer
  // is pending. This tests that the tracking state was reset after the first
  // removal.
  if (!RunAndCollectGarbage(@"document.getElementById('div').remove();")) {
    GTEST_SKIP() << "No garbage collection was detected.";
  }

  // The observer only keeps the last removal, so this waits for the second one.
  TestFormActivityObserver* block_observer = observer_.get();
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    TestFormRemovalInfo* info = block_observer->form_removal_info();
    return info &&
           info->form_removal_params.removed_forms.contains(FormRendererId(3));
  }));
  const FormRemovalParams& params =
      observer_->form_removal_info()->form_removal_params;
  EXPECT_THAT(params.removed_forms, ElementsAre(FormRendererId(3)));
  EXPECT_THAT(params.removed_unowned_fields, ElementsAre(FieldRendererId(5)));
}

// Tests that the removal of a form registered while a batch of mutations is
// pending is reported even if a garbage collection runs before the batch is
// processed.
TEST_P(FormMutationTest, RemoveFormRegisteredDuringDelayWithGarbageCollection) {
  LoadHtmlForMutationTest(@"<div></div>");
  ASSERT_FALSE(observer_->form_removal_info());

  // Starts the form mutation observer timer by adding an element, then adds a
  // form, registers it with `extractForms` and removes it once the timer is
  // pending, so that nothing references the form anymore.
  if (!RunAndCollectGarbage(
          @"document.body.appendChild(document.createElement('span'));"
           "await null;"
           "document.body.insertAdjacentHTML('beforeend',"
           " '<form><input></form>');"
           "__gCrWeb.getRegisteredApi('autofill')"
           ".getFunction('extractForms')(false);"
           "document.querySelector('form').remove();")) {
    GTEST_SKIP() << "No garbage collection was detected.";
  }

  // The page has no other form, so the removed one is the registered form.
  TestFormActivityObserver* block_observer = observer_.get();
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return block_observer->form_removal_info() != nil;
  }));
  EXPECT_THAT(observer_->form_removal_info()->form_removal_params.removed_forms,
              SizeIs(1));
  EXPECT_THAT(observer_->form_removal_info()
                  ->form_removal_params.removed_unowned_fields,
              IsEmpty());
}

// Tests that removing multiple forms triggers
// 'form_removed" event.
TEST_P(FormMutationTest, RemoveMultipleForms) {
  // Load html with multiple forms.
  LoadHtmlForMutationTest(@"<div id='div'>"
                           "<form id='form1'>"
                           "<input type='password'>"
                           "</form>"
                           "<form id='form2'>"
                           "<input type='text'>"
                           "</form>"
                           "<form id='form3'>"
                           "<input type='email'>"
                           "</form>"
                           "</div>");

  std::optional<FormRemovalParams> form_removal_params =
      RemoveElement(/*element_id=*/@"div");

  ASSERT_TRUE(form_removal_params);

  const FormRendererId form1_id = FormRendererId(1);
  const FormRendererId form2_id = FormRendererId(3);
  const FormRendererId form3_id = FormRendererId(5);

  EXPECT_THAT(form_removal_params.value().removed_forms,
              UnorderedElementsAre(form1_id, form2_id, form3_id));

  EXPECT_THAT(form_removal_params.value().removed_unowned_fields, IsEmpty());
}

// Tests that removing unowned password fields triggers 'password_form_removed"
// event.
TEST_P(FormMutationTest, RemoveFormlessPasswordFields) {
  LoadHtmlForMutationTest(
      @"<body><div>"
       "<input type=\"password\" name=\"password\" id=\"pw\">"
       "<input type=\"submit\" id=\"submit_input\"/>"
       "</div></body>");

  web::WebFrame* main_frame = WaitForMainFrame();
  ASSERT_TRUE(main_frame);

  std::optional<FormRemovalParams> form_removal_params =
      RemoveElement(/*element_id=*/@"pw");

  ASSERT_TRUE(form_removal_params);
  EXPECT_THAT(form_removal_params.value().removed_forms, IsEmpty());
  EXPECT_THAT(form_removal_params.value().removed_unowned_fields,
              ElementsAre(FieldRendererId(1)));
  EXPECT_THAT(form_removal_params.value().frame_id, Not(IsEmpty()));

  histogram_tester_.ExpectUniqueSample("Autofill.iOS.FormActivity.DropCount",
                                       /*sample=*/0,
                                       /*expected_bucket_count=*/1);
  histogram_tester_.ExpectUniqueSample("Autofill.iOS.FormActivity.SendCount",
                                       /*sample=*/1,
                                       /*expected_bucket_count=*/1);
  histogram_tester_.ExpectUniqueSample("Autofill.iOS.FormActivity.SendRatio",
                                       /*sample=*/100,
                                       /*expected_bucket_count=*/1);

  // Validate that only one removal event is received.
  ASSERT_FALSE(WaitUntilConditionOrTimeout(
      base::Milliseconds(kTrackFormMutationsDelayInMs * 2), ^bool {
        return observer_->number_of_events_received() > 1;
      }));
}

// Tests that removing multiple forms and formless fields triggers
// 'form_removed" event.
TEST_P(FormMutationTest, RemoveMultipleFormsAndFormlessFields) {
  // Load html with multiple forms and formless fields.
  LoadHtmlForMutationTest(@"<div id='div'>"
                           "<form id='form1'>"
                           "<input type='password'/>"
                           "</form>"
                           "<form id='form2'>"
                           "<input type='text'/>"
                           "</form>"
                           "<form id='form3'>"
                           "<input type='email'/>"
                           "</form>"
                           "<input id='password' type='password'/>"
                           "<input id='text' type='text'/>"
                           "</div>");

  std::optional<FormRemovalParams> form_removal_params =
      RemoveElement(/*element_id=*/@"div");

  ASSERT_TRUE(form_removal_params);

  const FormRendererId form1_id = FormRendererId(1);
  const FormRendererId form2_id = FormRendererId(3);
  const FormRendererId form3_id = FormRendererId(5);
  const FieldRendererId password_id = FieldRendererId(7);
  const FieldRendererId text_id = FieldRendererId(8);

  EXPECT_THAT(form_removal_params.value().removed_forms,
              UnorderedElementsAre(form1_id, form2_id, form3_id));
  EXPECT_THAT(form_removal_params.value().removed_unowned_fields,
              UnorderedElementsAre(password_id, text_id));
}
// Tests that removing a form control element and adding a new one in the same
// mutations batch is notified with a message for each mutation, sent
// back-to-back.
TEST_P(FormMutationTest, RemovedAndAddedFormsRegistered) {
  // Basic HTML page in which we add a HTML form.
  NSString* const html = @"<html><body><form id=\"form1\">"
                          "<input type=\"password\"></form></body></html>";
  LoadHtmlForMutationTest(html);

  web::WebFrame* main_frame = WaitForMainFrame();
  ASSERT_TRUE(main_frame);

  ASSERT_FALSE(observer_->form_removal_info());
  ASSERT_FALSE(observer_->form_activity_info());

  // Make a script to create a new form and replace the old form with it.
  NSString* const replace_form_JS =
      @"const newForm = document.createElement('form'); "
       "newForm.id = 'form2'; "
       "const oldForm = document.forms[0]; "
       "oldForm.parentNode.replaceChild(newForm, oldForm);";

  // Replace the form to trigger an added and a removed form mutation event
  // batched together.
  ExecuteJavaScript(replace_form_JS);

  // Wait on all the messages in the batch.
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^bool {
    return observer_->form_removal_info() != nullptr &&
           observer_->form_activity_info() != nullptr;
  }));

  FormRemovalParams form_removal_params =
      observer_->form_removal_info()->form_removal_params;
  EXPECT_THAT(form_removal_params.frame_id, Not(IsEmpty()));
  EXPECT_THAT(form_removal_params.removed_unowned_fields, IsEmpty());
  EXPECT_THAT(form_removal_params.removed_forms,
              ElementsAre(FormRendererId(1)));

  ValidateParamsAfterFormChangedEvent(
      observer_->form_activity_info()->form_activity);

  histogram_tester_.ExpectUniqueSample("Autofill.iOS.FormActivity.DropCount",
                                       /*sample=*/0,
                                       /*expected_bucket_count=*/1);
  histogram_tester_.ExpectUniqueSample("Autofill.iOS.FormActivity.SendCount",
                                       /*sample=*/2,
                                       /*expected_bucket_count=*/1);
  histogram_tester_.ExpectUniqueSample("Autofill.iOS.FormActivity.SendRatio",
                                       /*sample=*/100,
                                       /*expected_bucket_count=*/1);
}

// Tests that messages that were batched and dropped are correctly recorded as
// such.
TEST_P(FormMutationTest, RemovedAndAddedFormsRegistered_WithDroppedMessages) {
  // Basic HTML page with 2 password forms and one formless password form.
  NSString* const html = @"<html><body><form id=\"form1\">"
                          "<input type=\"password\"></form>"
                          "<form id=\"form2\"><input type=\"password\"></form>"
                          "<input id=\"input1\" type=\"password\">"
                          "</body></html>";
  LoadHtmlForMutationTest(html);

  web::WebFrame* main_frame = WaitForMainFrame();
  ASSERT_TRUE(main_frame);

  ASSERT_FALSE(observer_->form_removal_info());
  ASSERT_FALSE(observer_->form_activity_info());

  // Make a script that batches 2 messages and ignore all other cases once full.
  NSString* const add_and_remove_form_JS =
      @"const parentNode = document.forms[0].parentNode; "
       // Add a generic form and remove a password form, both of which will be
       // notified in the same batch.
       "parentNode.appendChild(document.createElement('form')); "
       "const form1 = document.getElementById('form1'); "
       "form1.remove(); "
       // Form transformations from here should be ignored.
       // Add non-password form and remove it, 2 notifications dropped.
       "parentNode.appendChild(document.createElement('form')).remove(); "
       // Remove formless password input, 1 notification dropped.
       "document.getElementById('input1').remove();"
       // Remove password form, 1 notification dropped.
       "document.getElementById('form2').remove();";

  ExecuteJavaScript(add_and_remove_form_JS);

  // Wait on all the messages in the batch.
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^bool {
    return observer_->form_removal_info() != nullptr &&
           observer_->form_activity_info() != nullptr;
  }));

  if (base::FeatureList::IsEnabled(
          features::kAutofillTrackFormMutationsOptimizationIos)) {
    EXPECT_THAT(
        observer_->form_removal_info()->form_removal_params.removed_forms,
        UnorderedElementsAre(FormRendererId(1), FormRendererId(3)));
    EXPECT_THAT(observer_->form_removal_info()
                    ->form_removal_params.removed_unowned_fields,
                ElementsAre(FieldRendererId(5)));
    ValidateParamsAfterFormChangedEvent(
        observer_->form_activity_info()->form_activity);

    histogram_tester_.ExpectUniqueSample("Autofill.iOS.FormActivity.DropCount",
                                         /*sample=*/0,
                                         /*expected_bucket_count=*/1);
    histogram_tester_.ExpectUniqueSample("Autofill.iOS.FormActivity.SendCount",
                                         /*sample=*/2,
                                         /*expected_bucket_count=*/1);
    histogram_tester_.ExpectUniqueSample("Autofill.iOS.FormActivity.SendRatio",
                                         /*sample=*/100,
                                         /*expected_bucket_count=*/1);
  } else {
    EXPECT_THAT(
        observer_->form_removal_info()->form_removal_params.removed_forms,
        ElementsAre(FormRendererId(1)));
    EXPECT_THAT(observer_->form_removal_info()
                    ->form_removal_params.removed_unowned_fields,
                IsEmpty());
    ValidateParamsAfterFormChangedEvent(
        observer_->form_activity_info()->form_activity);

    histogram_tester_.ExpectUniqueSample("Autofill.iOS.FormActivity.DropCount",
                                         /*sample=*/4,
                                         /*expected_bucket_count=*/1);
    histogram_tester_.ExpectUniqueSample("Autofill.iOS.FormActivity.SendCount",
                                         /*sample=*/2,
                                         /*expected_bucket_count=*/1);
    histogram_tester_.ExpectUniqueSample("Autofill.iOS.FormActivity.SendRatio",
                                         /*sample=*/33,
                                         /*expected_bucket_count=*/1);
  }
}

// Tests that removing input fields triggers the right events.
TEST_P(FormMutationTest, RemoveFormlessFields) {
  LoadHtmlForMutationTest(@"<body><div id='div'>"
                           "<input type='password' id='password'/>"
                           "<input type='text' id='text'/>"
                           "<input type='submit' id='submit_input'/>"
                           "<input type='email' id='email'/>"
                           "<input type='tel' id='phone'/>"
                           "<input type='url' id='url'/>"
                           "<input type='number' id='number'/>"
                           "<input type='checkbox' id='checkbox' />"
                           "<input type='radio' id='radio'/>"
                           "<select id='select'>"
                           "  <option value='v1'>v1</option>"
                           "  <option value='v2'>v2</option>"
                           "</select>"
                           "<textarea id='textarea'/>"
                           "</div></body>");

  std::optional<FormRemovalParams> form_removal_params =
      RemoveElement(/*element_id=*/@"div");

  ASSERT_TRUE(form_removal_params);
  EXPECT_TRUE(form_removal_params.value().removed_forms.empty());

  const FieldRendererId password_id = FieldRendererId(1);
  const FieldRendererId text_id = FieldRendererId(2);
  const FieldRendererId email_id = FieldRendererId(3);
  const FieldRendererId phone_id = FieldRendererId(4);
  const FieldRendererId url_id = FieldRendererId(5);
  const FieldRendererId number_id = FieldRendererId(6);
  const FieldRendererId select_id = FieldRendererId(7);
  const FieldRendererId textarea_id = FieldRendererId(8);

  EXPECT_THAT(form_removal_params.value().removed_forms, IsEmpty());

  EXPECT_THAT(form_removal_params.value().removed_unowned_fields,
              UnorderedElementsAre(password_id, text_id, email_id, phone_id,
                                   url_id, number_id, select_id, textarea_id));
}

// Tests that a new form triggers form_changed event.
TEST_P(FormMutationTest, AddForm) {
  LoadHtmlForMutationTest(@"<body></body>");

  web::WebFrame* main_frame = WaitForMainFrame();
  ASSERT_TRUE(main_frame);

  ExecuteJavaScript(@"var form = document.createElement('form');"
                    @"document.body.appendChild(form);");
  TestFormActivityObserver* block_observer = observer_.get();
  __block TestFormActivityInfo* info = nil;
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    info = block_observer->form_activity_info();
    return info != nil;
  }));

  ValidateParamsAfterFormChangedEvent(info->form_activity);
}

// Tests that adding a field to a registered form triggers `form_changed`, even
// when an unregistered control is removed in the same batch.
TEST_P(FormMutationTest, AddFieldToRegisteredForm) {
  LoadHtmlForMutationTest(
      @"<form id='form'><input><input id='hidden' type='hidden'></form>");

  ExecuteJavaScript(@"document.getElementById('hidden').remove();"
                    @"document.getElementById('form').appendChild("
                    @"    document.createElement('input'));");

  ExpectFormChangedEvent();
}

// Tests that moving a container holding a registered field into another form
// triggers `form_changed`.
TEST_P(FormMutationTest, MoveFieldIntoAnotherForm) {
  LoadHtmlForMutationTest(@"<form id='form1'>"
                           "<div id='row'><input></div>"
                           "</form>"
                           "<form id='form2'><input></form>");

  ExecuteJavaScript(@"document.getElementById('form2').appendChild("
                    @"    document.getElementById('row'));");

  ExpectFormChangedEvent();
}

// Tests that adding a field to a container already cached as empty earlier
// in the same debounce window still triggers `form_changed`.
TEST_P(FormMutationTest, AddFieldToPreviouslyEmptyContainer) {
  LoadHtmlForMutationTest(@"<form><input></form><div id='row'></div>");

  ExecuteJavaScript(@"(async () => {"
                    @"  const row = document.getElementById('row');"
                    @"  row.appendChild(document.createElement('span'));"
                    // Yields a microtask so the observer caches `row` as empty.
                    @"  await null;"
                    @"  row.appendChild(document.createElement('input'));"
                    @"})();");

  ExpectFormChangedEvent();
}

// Tests that mutations happening in separate event loop tasks before the
// scheduling delay elapses are throttled and recorded as dropped.
TEST_P(FormMutationTest, OptimizedFormMutations_ThrottledAcrossTicks) {
  LoadHtmlForMutationTest(@"<body></body>");

  WebFrame* main_frame = WaitForMainFrame();
  ASSERT_TRUE(main_frame);

  // 1. Trigger the first mutation task.
  ExecuteJavaScript(@"var form1 = document.createElement('form');"
                    @"document.body.appendChild(form1);");

  // 2. Trigger the second mutation task immediately, without waiting for
  // background tasks or timers to settle.
  ExecuteJavaScript(@"var form2 = document.createElement('form');"
                    @"document.body.appendChild(form2);");

  // 3. Wait for the native side to receive the single permitted event.
  TestFormActivityObserver* block_observer = observer_.get();
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return block_observer->form_activity_info() != nullptr;
  }));

  // Allow any other potential scheduled messages to clear.
  base::test::ios::SpinRunLoopWithMinDelay(
      base::Milliseconds(kTrackFormMutationsDelayInMs * 2));

  // Confirm only 1 event was received by the observer (the second was dropped).
  EXPECT_EQ(observer_->number_of_events_received(), 1);

  bool optimization_enabled = base::FeatureList::IsEnabled(
      autofill::features::kAutofillTrackFormMutationsOptimizationIos);
  int expected_drop_count = optimization_enabled ? 0 : 1;
  histogram_tester_.ExpectUniqueSample("Autofill.iOS.FormActivity.DropCount",
                                       /*sample=*/expected_drop_count,
                                       /*expected_bucket_count=*/1);
  histogram_tester_.ExpectUniqueSample("Autofill.iOS.FormActivity.SendCount",
                                       /*sample=*/1,
                                       /*expected_bucket_count=*/1);
}

INSTANTIATE_TEST_SUITE_P(
    /* No InstantiationName */,
    FormMutationTest,
    ::testing::Values(
        FormMutationTestParams{
            .name = "Standard",
            .optimize_form_search = false,
            .optimize_track_form_mutations = false,
        },
        FormMutationTestParams{
            .name = "FormSearch",
            .optimize_form_search = true,
            .optimize_track_form_mutations = false,
        },
        FormMutationTestParams{
            .name = "TrackFormMutations",
            .optimize_form_search = false,
            .optimize_track_form_mutations = true,
        },
        FormMutationTestParams{
            .name = "FormSearchAndTrackFormMutations",
            .optimize_form_search = true,
            .optimize_track_form_mutations = true,
        }),
    [](const ::testing::TestParamInfo<FormMutationTestParams>& info) {
      return std::string(info.param.name);
    });

namespace {

// HTML containing a form with two text fields in a container, and a class
// hiding the elements.
constexpr NSString* kHiddenFieldsTestHTML =
    @"<style>.gone { display: none; }</style>"
     "<div id='outer'>"
     "<form id='f'><input id='a'><input id='b'></form>"
     "</div>";

// Hides the form in `kHiddenFieldsTestHTML`.
constexpr NSString* kHideFormScript =
    @"document.getElementById('f').style.display = 'none';";

// Returns the value of the JS feature placeholder wired to
// `kAutofillReportHiddenFormsIos`.
constexpr NSString* kIsHiddenFormsFeatureEnabledScript =
    @"__gCrWeb.getRegisteredApi('autofill_form_features')"
     ".getFunction('isAutofillReportHiddenFormsEnabled')()";

// Returns true if `form.removal` messages were recorded and all of them report
// removed forms.
constexpr NSString* kRemovalMessagesReportRemovedFormsScript =
    @"window.__gCrRemovalMessages.length > 0 &&"
     " window.__gCrRemovalMessages.every(m => 'removedFormIDs' in m)";

// Records the `form.removal` messages sent to the browser in
// `window.__gCrRemovalMessages`, since `TestFormActivityObserver` only keeps
// the last one. Also records whether the last `input` event was trusted in
// `window.__gCrLastInputTrusted`.
constexpr NSString* kRecordFormRemovalMessagesScript =
    @"(() => {"
     "  window.__gCrRemovalMessages = [];"
     "  const proto = Object.getPrototypeOf("
     "      window.webkit.messageHandlers['FormHandlersMessage']);"
     "  const postMessage = proto.postMessage;"
     "  proto.postMessage = function(message) {"
     "    if (message && message.command === 'form.removal') {"
     "      window.__gCrRemovalMessages.push(message);"
     "    }"
     "    return postMessage.apply(this, arguments);"
     "  };"
     "  document.addEventListener('input', (event) => {"
     "    window.__gCrLastInputTrusted = event.isTrusted;"
     "  }, true);"
     "})();"
     "true;";

}  // namespace

// Test fixture base for the reports of typed-in fields that become hidden.
// Classes setting up features must be listed before it in the base classes, so
// that the features are initialized before the helper.
class FormHiddenFieldsTestBase : public FormActivityTabHelperTest {
 protected:
  // Loads `html`, tracks form mutations, focuses the web view so that typing
  // dispatches trusted events, and records the `form.removal` messages.
  [[nodiscard]] bool LoadHtmlAndTrack(NSString* html) {
    LoadHtml(html);
    WebFrame* main_frame = WaitForMainFrame();
    if (!main_frame) {
      return false;
    }
    TrackFormMutations(main_frame);
    if (HasFatalFailure() || !FocusWebViewInKeyWindow()) {
      return false;
    }
    if (![ExecuteJavaScript(kRecordFormRemovalMessagesScript) isEqual:@YES]) {
      ADD_FAILURE() << "Failed to record the form.removal messages.";
      return false;
    }
    return true;
  }

  // Focuses the field with `field_id` and types text in it, which must dispatch
  // a trusted `input` event.
  [[nodiscard]] bool TypeInto(NSString* field_id) {
    ExecuteJavaScript([NSString
        stringWithFormat:@"(() => {"
                          "  window.__gCrLastInputTrusted = false;"
                          "  document.getElementById('%@').focus();"
                          "  document.execCommand('insertText', false, 'abc');"
                          "})();"
                          "true;",
                         field_id]);
    if (![ExecuteJavaScript(@"window.__gCrLastInputTrusted") isEqual:@YES]) {
      ADD_FAILURE() << "Typing in '" << base::SysNSStringToUTF8(field_id)
                    << "' didn't dispatch a trusted input event.";
      return false;
    }
    return true;
  }

  // Waits until the pending checks for hidden typed-in fields ran. They are
  // scheduled before the timer used here, and with a shorter delay, which makes
  // the expectations of no report deterministic.
  [[nodiscard]] bool FlushChecks() {
    ExecuteJavaScript([NSString
        stringWithFormat:@"window.__gCrFlushed = false;"
                          "setTimeout(() => { window.__gCrFlushed = true; }, "
                          "%d);"
                          "true;",
                         3 * kTrackFormMutationsDelayInMs]);
    return WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
      return [ExecuteJavaScript(@"window.__gCrFlushed") isEqual:@YES];
    });
  }

  // Returns the renderer ID of the element with `element_id`.
  NSString* RendererId(NSString* element_id) {
    return ExecuteJavaScript([NSString
        stringWithFormat:
            @"document.getElementById('%@').getAttribute('__gCrUniqueID')",
            element_id]);
  }

  // Returns the renderer ID of the element with `element_id`, as parsed by the
  // browser.
  template <typename IDType>
  IDType ParsedRendererId(NSString* element_id) {
    uint32_t renderer_id = 0;
    EXPECT_TRUE(base::StringToUint(
        base::SysNSStringToUTF8(RendererId(element_id)), &renderer_id));
    return IDType(renderer_id);
  }

  // Waits until the browser passes the params of a `form.removal` message
  // reporting hidden elements to the observer, and returns a copy of them, or
  // `std::nullopt` if it doesn't. The copy stays valid when a later message
  // replaces the observer's params, e.g. while `ExecuteJavaScript()` spins the
  // run loop.
  std::optional<FormRemovalParams> WaitForHiddenElementsParams() {
    TestFormActivityObserver* block_observer = observer_.get();
    const bool received =
        WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
          const TestFormRemovalInfo* info = block_observer->form_removal_info();
          return info &&
                 (!info->form_removal_params.hidden_forms.empty() ||
                  !info->form_removal_params.hidden_unowned_fields.empty());
        });
    if (!received) {
      return std::nullopt;
    }
    return observer_->form_removal_info()->form_removal_params;
  }

  // Returns the `HiddenMessages()` entry of a message reporting the form with
  // `form_id` as hidden.
  NSString* HiddenFormEntry(NSString* form_id) {
    return [NSString stringWithFormat:@"[\"%@\"]|[]", RendererId(form_id)];
  }

  // Returns the `HiddenMessages()` entry of a message reporting the unowned
  // field with `field_id` as hidden.
  NSString* HiddenFieldEntry(NSString* field_id) {
    return [NSString stringWithFormat:@"[]|[\"%@\"]", RendererId(field_id)];
  }

  // Returns the hidden forms and fields of each recorded `form.removal` message
  // reporting hidden elements, as "<hiddenFormIDs>|<hiddenFieldIDs>" entries
  // separated by ";".
  NSString* HiddenMessages() {
    return ExecuteJavaScript(
        @"window.__gCrRemovalMessages"
        @"    .filter(m => 'hiddenFormIDs' in m || 'hiddenFieldIDs' in m)"
        @"    .map(m => m.hiddenFormIDs + '|' + m.hiddenFieldIDs)"
        @"    .join(';')");
  }

  // Waits until `HiddenMessages()` returns `expected`, and checks that it still
  // does once the pending checks ran, i.e. that no other message follows.
  [[nodiscard]] ::testing::AssertionResult WaitForHiddenMessages(
      NSString* expected) {
    const bool received =
        WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
          return [expected isEqual:HiddenMessages()];
        });
    if (!FlushChecks()) {
      return ::testing::AssertionFailure()
             << "The pending checks for hidden fields didn't run.";
    }
    NSString* messages = HiddenMessages();
    if (!received || ![expected isEqual:messages]) {
      return ::testing::AssertionFailure()
             << "Expected the hidden messages \""
             << base::SysNSStringToUTF8(expected) << "\", got \""
             << base::SysNSStringToUTF8([messages description]) << "\".";
    }
    return ::testing::AssertionSuccess();
  }
};

// Enables `kAutofillReportHiddenFormsIos` before `FormActivityTabHelperTest`
// constructs its `WebTaskEnvironment`, so that the JS feature placeholders are
// replaced with these values. `kAutofillSubmissionDetectionIframesIos` is
// disabled, so that only the edits of text and password fields are tracked.
class EnableHiddenFormsSetup {
 public:
  EnableHiddenFormsSetup() {
    scoped_feature_list_.InitWithFeatures(
        {kAutofillReportHiddenFormsIos},
        {kAutofillSubmissionDetectionIframesIos});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Test fixture verifying that the typed-in fields that become hidden are
// reported in `form.removal` messages. `EnableHiddenFormsSetup` must stay first
// for the feature flag to be initialized before the helper.
class FormHiddenFieldsTest : public EnableHiddenFormsSetup,
                             public FormHiddenFieldsTestBase {
 protected:
  // Types in a field of the form in `kHiddenFieldsTestHTML`, runs
  // `hide_script`, and expects the form to be reported once as hidden.
  void ExpectTrackedFormReportedAfter(NSString* hide_script) {
    ASSERT_TRUE(LoadHtmlAndTrack(kHiddenFieldsTestHTML));
    ASSERT_TRUE(TypeInto(@"a"));

    ExecuteJavaScript(hide_script);

    EXPECT_TRUE(WaitForHiddenMessages(HiddenFormEntry(@"f")));
    // The message has no batch metadata, so that the form mutation metrics are
    // unchanged.
    EXPECT_NSEQ(@NO, ExecuteJavaScript(@"window.__gCrRemovalMessages.some("
                                       @"    m => 'metadata' in m)"));
    // The browser passes the hidden form to the observers.
    std::optional<FormRemovalParams> params = WaitForHiddenElementsParams();
    ASSERT_TRUE(params);
    EXPECT_THAT(params->hidden_forms,
                ElementsAre(ParsedRendererId<FormRendererId>(@"f")));
    EXPECT_THAT(params->hidden_unowned_fields, IsEmpty());
    EXPECT_THAT(params->removed_forms, IsEmpty());
    EXPECT_THAT(params->removed_unowned_fields, IsEmpty());
  }
};

// Tests that `kAutofillReportHiddenFormsIos` is wired to the JS feature
// placeholder.
TEST_F(FormHiddenFieldsTest, FeatureWiredToPlaceholder) {
  LoadHtml(@"<div></div>");
  ASSERT_TRUE(WaitForMainFrame());

  EXPECT_NSEQ(@YES, ExecuteJavaScript(kIsHiddenFormsFeatureEnabledScript));
}

// Tests that the tracked form hidden with `display: none` is reported.
TEST_F(FormHiddenFieldsTest, HidesTrackedFormWithDisplayNone) {
  ExpectTrackedFormReportedAfter(kHideFormScript);
}

// Tests that the tracked form hidden with `visibility: hidden` is reported.
TEST_F(FormHiddenFieldsTest, HidesTrackedFormWithVisibilityHidden) {
  ExpectTrackedFormReportedAfter(
      @"document.getElementById('f').style.visibility = 'hidden';");
}

// Tests that the tracked form hidden with the `hidden` attribute is reported.
TEST_F(FormHiddenFieldsTest, HidesTrackedFormWithHiddenAttribute) {
  ExpectTrackedFormReportedAfter(
      @"document.getElementById('f').hidden = true;");
}

// Tests that the tracked form hidden by a class added to an ancestor is
// reported.
TEST_F(FormHiddenFieldsTest, HidesTrackedFormWithAncestorClass) {
  ExpectTrackedFormReportedAfter(
      @"document.getElementById('outer').classList.add('gone');");
}

// Tests that the tracked form hidden by the inline style of an ancestor is
// reported.
TEST_F(FormHiddenFieldsTest, HidesTrackedFormWithAncestorStyle) {
  ExpectTrackedFormReportedAfter(
      @"document.getElementById('outer').style.display = 'none';");
}

// Tests that the tracked form is reported when the `<dialog>` containing it is
// closed, which removes its `open` attribute.
TEST_F(FormHiddenFieldsTest, TrackedFormHiddenByClosingDialog) {
  ASSERT_TRUE(LoadHtmlAndTrack(
      @"<dialog id='d' open><form id='f'><input id='a'></form></dialog>"));
  ASSERT_TRUE(TypeInto(@"a"));

  ExecuteJavaScript(@"document.getElementById('d').close();");

  EXPECT_TRUE(WaitForHiddenMessages(HiddenFormEntry(@"f")));
}

// Tests that hiding a form where the user didn't type isn't reported.
TEST_F(FormHiddenFieldsTest, UntouchedFormNotReported) {
  ASSERT_TRUE(LoadHtmlAndTrack(@"<form id='f1'><input id='a1'></form>"
                                "<form id='f2'><input id='a2'></form>"));
  ASSERT_TRUE(TypeInto(@"a1"));

  ExecuteJavaScript(@"document.getElementById('f2').style.display = 'none';");
  ASSERT_TRUE(WaitForHiddenMessages(@""));

  ExecuteJavaScript(@"document.getElementById('f1').style.display = 'none';");
  EXPECT_TRUE(WaitForHiddenMessages(HiddenFormEntry(@"f1")));
}

// Tests that hiding a form isn't reported if the user didn't type.
TEST_F(FormHiddenFieldsTest, NoTypingNoReport) {
  ASSERT_TRUE(LoadHtmlAndTrack(kHiddenFieldsTestHTML));

  ExecuteJavaScript(kHideFormScript);

  EXPECT_TRUE(WaitForHiddenMessages(@""));
}

// Tests that fields edited with untrusted events aren't tracked.
TEST_F(FormHiddenFieldsTest, UntrustedInputNotTracked) {
  ASSERT_TRUE(LoadHtmlAndTrack(kHiddenFieldsTestHTML));
  ExecuteJavaScript(
      @"(() => {"
      @"  const field = document.getElementById('a');"
      @"  field.focus();"
      @"  field.value = 'abc';"
      @"  field.dispatchEvent(new Event('input', {bubbles: true}));"
      @"})();"
      @"true;");

  ExecuteJavaScript(kHideFormScript);

  EXPECT_TRUE(WaitForHiddenMessages(@""));
}

// Tests that the tracked form is reported when a container inside the form
// hides all its fields.
TEST_F(FormHiddenFieldsTest, ContainerInsideFormHidden) {
  ASSERT_TRUE(LoadHtmlAndTrack(@"<form id='f'><div id='inner'>"
                                "<input id='a'><input id='b'>"
                                "</div></form>"));
  ASSERT_TRUE(TypeInto(@"a"));

  ExecuteJavaScript(
      @"document.getElementById('inner').style.display = 'none';");

  EXPECT_TRUE(WaitForHiddenMessages(HiddenFormEntry(@"f")));
}

// Tests that the tracked form isn't reported while one of its fields is
// visible, and that it is reported once that field is hidden even though the
// user didn't type in it.
TEST_F(FormHiddenFieldsTest, FormReportedOnlyWhenAllFieldsHidden) {
  ASSERT_TRUE(LoadHtmlAndTrack(@"<form id='f'>"
                                "<div id='step1'><input id='a'></div>"
                                "<div id='step2'><input id='b'></div>"
                                "</form>"));
  ASSERT_TRUE(TypeInto(@"a"));

  ExecuteJavaScript(
      @"document.getElementById('step1').style.display = 'none';");
  ASSERT_TRUE(WaitForHiddenMessages(@""));

  ExecuteJavaScript(
      @"document.getElementById('step2').style.display = 'none';");
  EXPECT_TRUE(WaitForHiddenMessages(HiddenFormEntry(@"f")));
}

// Tests that a visible control that isn't autofillable, e.g. a submit input,
// doesn't keep the tracked form visible.
TEST_F(FormHiddenFieldsTest, VisibleNonAutofillableControlIgnored) {
  ASSERT_TRUE(LoadHtmlAndTrack(@"<form id='f'>"
                                "<div id='inner'><input id='a'></div>"
                                "<input type='submit'>"
                                "</form>"));
  ASSERT_TRUE(TypeInto(@"a"));

  ExecuteJavaScript(
      @"document.getElementById('inner').style.display = 'none';");

  EXPECT_TRUE(WaitForHiddenMessages(HiddenFormEntry(@"f")));
}

// Tests that the tracked form is reported when its controls are replaced with a
// confirmation message, since the form itself isn't removed.
TEST_F(FormHiddenFieldsTest, FormReplacedWithConfirmationReported) {
  ASSERT_TRUE(LoadHtmlAndTrack(@"<form id='f'><input id='a'>"
                                "<input type='submit'></form>"));
  ASSERT_TRUE(TypeInto(@"a"));

  ExecuteJavaScript(@"document.getElementById('f').innerHTML ="
                    @"    '<p>Thank you</p>'; true;");

  EXPECT_TRUE(WaitForHiddenMessages(HiddenFormEntry(@"f")));
}

// Tests that a hidden unowned typed-in field is reported.
TEST_F(FormHiddenFieldsTest, HiddenUnownedFieldReported) {
  ASSERT_TRUE(LoadHtmlAndTrack(@"<div id='c'><input id='u'></div>"));
  ASSERT_TRUE(TypeInto(@"u"));

  ExecuteJavaScript(@"document.getElementById('c').hidden = true;");

  EXPECT_TRUE(WaitForHiddenMessages(HiddenFieldEntry(@"u")));
  // The browser passes the hidden unowned field to the observers.
  std::optional<FormRemovalParams> params = WaitForHiddenElementsParams();
  ASSERT_TRUE(params);
  EXPECT_THAT(params->hidden_unowned_fields,
              ElementsAre(ParsedRendererId<FieldRendererId>(@"u")));
  EXPECT_THAT(params->hidden_forms, IsEmpty());
  EXPECT_THAT(params->removed_forms, IsEmpty());
  EXPECT_THAT(params->removed_unowned_fields, IsEmpty());
}

// Tests that typing in a `<textarea>`, which doesn't update the browser's last
// interacted form, neither replaces the tracked form nor is reported when it is
// hidden.
TEST_F(FormHiddenFieldsTest, TextAreaEditKeepsTrackedForm) {
  ASSERT_TRUE(LoadHtmlAndTrack(@"<form id='f'><input id='a'></form>"
                                "<textarea id='t'></textarea>"));
  ASSERT_TRUE(TypeInto(@"a"));
  ASSERT_TRUE(TypeInto(@"t"));

  ExecuteJavaScript(@"document.getElementById('f').style.display = 'none';"
                    @"document.getElementById('t').hidden = true;");

  EXPECT_TRUE(WaitForHiddenMessages(HiddenFormEntry(@"f")));
}

// Tests that a visible `<textarea>` keeps the tracked form visible until it is
// hidden too. Unlike the tracked field types (text fields and `<select>`
// elements), the controls that keep a form visible include every autofillable
// control.
TEST_F(FormHiddenFieldsTest, VisibleTextAreaKeepsTrackedFormVisible) {
  ASSERT_TRUE(LoadHtmlAndTrack(@"<form id='f'>"
                                "<div id='s1'><input id='a'></div>"
                                "<textarea id='t'></textarea>"
                                "</form>"));
  ASSERT_TRUE(TypeInto(@"a"));

  ExecuteJavaScript(@"document.getElementById('s1').hidden = true;");
  ASSERT_TRUE(WaitForHiddenMessages(@""));

  ExecuteJavaScript(@"document.getElementById('t').hidden = true;");
  EXPECT_TRUE(WaitForHiddenMessages(HiddenFormEntry(@"f")));
}

// Tests that each unowned typed-in field is reported once, when it is hidden.
TEST_F(FormHiddenFieldsTest, EachUnownedFieldReportedOnce) {
  ASSERT_TRUE(LoadHtmlAndTrack(@"<div id='c1'><input id='u1'></div>"
                                "<div id='c2'><input id='u2'></div>"));
  ASSERT_TRUE(TypeInto(@"u1"));
  ASSERT_TRUE(TypeInto(@"u2"));

  ExecuteJavaScript(@"document.getElementById('c1').hidden = true;");
  ASSERT_TRUE(WaitForHiddenMessages(HiddenFieldEntry(@"u1")));

  ExecuteJavaScript(@"document.getElementById('c2').hidden = true;");
  EXPECT_TRUE(WaitForHiddenMessages(
      [NSString stringWithFormat:@"%@;%@", HiddenFieldEntry(@"u1"),
                                 HiddenFieldEntry(@"u2")]));
}

// Tests that the tracked form is reported once while it stays hidden.
TEST_F(FormHiddenFieldsTest, ReportedOncePerHide) {
  ASSERT_TRUE(LoadHtmlAndTrack(kHiddenFieldsTestHTML));
  ASSERT_TRUE(TypeInto(@"a"));
  NSString* hidden_form_entry = HiddenFormEntry(@"f");

  ExecuteJavaScript(kHideFormScript);
  ASSERT_TRUE(WaitForHiddenMessages(hidden_form_entry));

  ExecuteJavaScript(@"document.getElementById('f').className = 'other';");
  EXPECT_TRUE(WaitForHiddenMessages(hidden_form_entry));
}

// Tests that the tracked form isn't reported again when it is shown and hidden
// again, since its first report submits it, until the user types in it again.
TEST_F(FormHiddenFieldsTest, ReportedAgainOnlyAfterNewEdit) {
  ASSERT_TRUE(LoadHtmlAndTrack(kHiddenFieldsTestHTML));
  ASSERT_TRUE(TypeInto(@"a"));
  NSString* hidden_form_entry = HiddenFormEntry(@"f");
  NSString* show_form_script =
      @"document.getElementById('f').style.display = '';";

  ExecuteJavaScript(kHideFormScript);
  ASSERT_TRUE(WaitForHiddenMessages(hidden_form_entry));

  ExecuteJavaScript(show_form_script);
  ASSERT_TRUE(WaitForHiddenMessages(hidden_form_entry));
  ExecuteJavaScript(kHideFormScript);
  ASSERT_TRUE(WaitForHiddenMessages(hidden_form_entry));

  ExecuteJavaScript(show_form_script);
  ASSERT_TRUE(TypeInto(@"a"));
  ExecuteJavaScript(kHideFormScript);
  EXPECT_TRUE(WaitForHiddenMessages([NSString
      stringWithFormat:@"%@;%@", hidden_form_entry, hidden_form_entry]));
}

// Tests that the tracked form is reported again once the user types in a field
// shown after the form was reported hidden, e.g. in the next step of a form,
// even though the nodes showing that field aren't observed.
TEST_F(FormHiddenFieldsTest, ReportedAgainAfterTypingInNewlyShownField) {
  ASSERT_TRUE(LoadHtmlAndTrack(@"<form id='f'>"
                                "<div id='step1'><input id='a'></div>"
                                "<div id='step2' hidden><input id='b'></div>"
                                "</form>"));
  ASSERT_TRUE(TypeInto(@"a"));
  NSString* hidden_form_entry = HiddenFormEntry(@"f");

  ExecuteJavaScript(@"document.getElementById('step1').hidden = true;");
  ASSERT_TRUE(WaitForHiddenMessages(hidden_form_entry));

  ExecuteJavaScript(@"document.getElementById('step2').hidden = false;");
  ASSERT_TRUE(TypeInto(@"b"));
  ExecuteJavaScript(@"document.getElementById('step2').hidden = true;");
  EXPECT_TRUE(WaitForHiddenMessages([NSString
      stringWithFormat:@"%@;%@", hidden_form_entry, hidden_form_entry]));
}

// Tests that the tracked form is replaced by the form of the last typed-in
// field, like the browser's last interacted form.
TEST_F(FormHiddenFieldsTest, TrackedScopeFollowsLastTypedForm) {
  ASSERT_TRUE(LoadHtmlAndTrack(@"<form id='f1'><input id='a1'></form>"
                                "<form id='f2'><input id='a2'></form>"));
  ASSERT_TRUE(TypeInto(@"a1"));
  ASSERT_TRUE(TypeInto(@"a2"));

  ExecuteJavaScript(@"document.getElementById('f1').style.display = 'none';");
  ASSERT_TRUE(WaitForHiddenMessages(@""));

  ExecuteJavaScript(@"document.getElementById('f2').style.display = 'none';");
  EXPECT_TRUE(WaitForHiddenMessages(HiddenFormEntry(@"f2")));
}

// Tests that a typed-in field moved to another form stops being tracked, and
// that it keeps the tracked form visible again once the user types in it after
// it moves back.
TEST_F(FormHiddenFieldsTest, FieldMovedToOtherFormAndBackTrackedAgain) {
  ASSERT_TRUE(LoadHtmlAndTrack(@"<form id='f'><div id='c1'><input id='a'></div>"
                                "<div id='c2'><input id='b'></div></form>"
                                "<form id='g'></form>"));
  ASSERT_TRUE(TypeInto(@"a"));
  ExecuteJavaScript(@"document.getElementById('g').appendChild("
                    @"    document.getElementById('a')); true;");
  ASSERT_TRUE(WaitForHiddenMessages(@""));
  ExecuteJavaScript(@"document.getElementById('c1').appendChild("
                    @"    document.getElementById('a')); true;");
  ASSERT_TRUE(TypeInto(@"a"));

  ExecuteJavaScript(@"document.getElementById('c2').hidden = true;");
  ASSERT_TRUE(WaitForHiddenMessages(@""));

  ExecuteJavaScript(@"document.getElementById('c1').hidden = true;");
  EXPECT_TRUE(WaitForHiddenMessages(HiddenFormEntry(@"f")));
}

// Tests that the ancestors of a form with a control named `parentElement`,
// which shadows `HTMLFormElement.parentElement`, are observed.
TEST_F(FormHiddenFieldsTest, AncestorOfFormWithControlNamedParentElement) {
  ASSERT_TRUE(LoadHtmlAndTrack(@"<div id='outer'><form id='f'><input id='a'>"
                                "<input name='parentElement'></form></div>"));
  ASSERT_TRUE(TypeInto(@"a"));

  ExecuteJavaScript(@"document.getElementById('outer').hidden = true;");

  EXPECT_TRUE(WaitForHiddenMessages(HiddenFormEntry(@"f")));
}

// Tests that a form with two controls named `parentElement`, for which
// `HTMLFormElement.parentElement` returns a `RadioNodeList`, is reported.
TEST_F(FormHiddenFieldsTest, FormWithControlsNamedParentElement) {
  ASSERT_TRUE(LoadHtmlAndTrack(@"<form id='f'><input id='a'>"
                                "<input name='parentElement'>"
                                "<input name='parentElement'></form>"));
  ASSERT_TRUE(TypeInto(@"a"));

  ExecuteJavaScript(kHideFormScript);

  EXPECT_TRUE(WaitForHiddenMessages(HiddenFormEntry(@"f")));
}

// Tests that a removed form with a control named `isConnected`, which shadows
// `HTMLFormElement.isConnected`, stops being tracked like other removed forms,
// so that hiding it after it is added back isn't reported.
TEST_F(FormHiddenFieldsTest, RemovedFormWithControlNamedIsConnected) {
  ASSERT_TRUE(LoadHtmlAndTrack(@"<form id='f'><input id='a'>"
                                "<input name='isConnected'></form>"));
  ASSERT_TRUE(TypeInto(@"a"));
  ExecuteJavaScript(@"window.__gCrTestForm = document.getElementById('f');"
                    @"window.__gCrTestForm.remove(); true;");
  ASSERT_TRUE(WaitForHiddenMessages(@""));

  ExecuteJavaScript(@"document.body.appendChild(window.__gCrTestForm);"
                    @"window.__gCrTestForm.style.display = 'none'; true;");

  EXPECT_TRUE(WaitForHiddenMessages(@""));
}

// Tests that, without `kAutofillSubmissionDetectionIframesIos`, typing in an
// email field doesn't replace the tracked form, since the browser's last
// interacted form only follows text and password fields.
TEST_F(FormHiddenFieldsTest, OtherTextFieldTypeEditKeepsTrackedForm) {
  ASSERT_TRUE(LoadHtmlAndTrack(@"<form id='f'><input id='a'></form>"
                                "<form id='g'><input id='e' type='email'>"
                                "</form>"));
  ASSERT_TRUE(TypeInto(@"a"));
  ASSERT_TRUE(TypeInto(@"e"));

  ExecuteJavaScript(@"document.getElementById('f').style.display = 'none';"
                    @"document.getElementById('g').style.display = 'none';");

  EXPECT_TRUE(WaitForHiddenMessages(HiddenFormEntry(@"f")));
}

// Tests that typing in an unowned field after typing in a form replaces the
// tracked form with the unowned fields, like the browser's last interacted
// form.
TEST_F(FormHiddenFieldsTest, TrackedScopeSwitchesFromFormToUnownedFields) {
  ASSERT_TRUE(LoadHtmlAndTrack(@"<form id='f'><input id='a'></form>"
                                "<div id='c'><input id='u'></div>"));
  ASSERT_TRUE(TypeInto(@"a"));
  ASSERT_TRUE(TypeInto(@"u"));

  ExecuteJavaScript(kHideFormScript);
  ASSERT_TRUE(WaitForHiddenMessages(@""));

  ExecuteJavaScript(@"document.getElementById('c').hidden = true;");
  EXPECT_TRUE(WaitForHiddenMessages(HiddenFieldEntry(@"u")));
}

// Tests that typing in a form after typing in an unowned field replaces the
// tracked unowned fields with the form.
TEST_F(FormHiddenFieldsTest, TrackedScopeSwitchesFromUnownedFieldsToForm) {
  ASSERT_TRUE(LoadHtmlAndTrack(@"<form id='f'><input id='a'></form>"
                                "<div id='c'><input id='u'></div>"));
  ASSERT_TRUE(TypeInto(@"u"));
  ASSERT_TRUE(TypeInto(@"a"));

  ExecuteJavaScript(@"document.getElementById('c').hidden = true;");
  ASSERT_TRUE(WaitForHiddenMessages(@""));

  ExecuteJavaScript(kHideFormScript);
  EXPECT_TRUE(WaitForHiddenMessages(HiddenFormEntry(@"f")));
}

// Tests that typing in a field in a shadow tree, which isn't extracted on iOS,
// doesn't replace the tracked form.
TEST_F(FormHiddenFieldsTest, ShadowTreeFieldNotTracked) {
  ASSERT_TRUE(LoadHtmlAndTrack(@"<form id='f'><input id='a'></form>"
                                "<div id='host'></div>"));
  ASSERT_TRUE(TypeInto(@"a"));
  ExecuteJavaScript(
      @"(() => {"
      @"  const root ="
      @"      document.getElementById('host').attachShadow({mode: 'open'});"
      @"  root.innerHTML = '<input id=\"s\">';"
      @"  window.__gCrLastInputTrusted = false;"
      @"  root.getElementById('s').focus();"
      @"  document.execCommand('insertText', false, 'abc');"
      @"})();"
      @"true;");
  ASSERT_NSEQ(@YES, ExecuteJavaScript(@"window.__gCrLastInputTrusted"));

  ExecuteJavaScript(kHideFormScript);

  EXPECT_TRUE(WaitForHiddenMessages(HiddenFormEntry(@"f")));
}

// Tests that the typed-in fields aren't tracked anymore once form mutations
// aren't tracked.
TEST_F(FormHiddenFieldsTest, StopTrackingStopsHiddenChecks) {
  ASSERT_TRUE(LoadHtmlAndTrack(kHiddenFieldsTestHTML));
  ASSERT_TRUE(TypeInto(@"a"));

  ExecuteJavaScript(@"__gCrWeb.getRegisteredApi('formHandlers')"
                    @"    .getFunction('trackFormMutations')(0);"
                    @"true;");
  ExecuteJavaScript(kHideFormScript);

  EXPECT_TRUE(WaitForHiddenMessages(@""));
}

// Enables `kAutofillReportHiddenFormsIos` and
// `kAutofillSubmissionDetectionIframesIos` before `FormActivityTabHelperTest`
// constructs its `WebTaskEnvironment`.
class EnableHiddenFormsAndIframesSetup {
 public:
  EnableHiddenFormsAndIframesSetup() {
    scoped_feature_list_.InitWithFeatures(
        {kAutofillReportHiddenFormsIos, kAutofillSubmissionDetectionIframesIos},
        {});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Test fixture for the typed-in fields that are only tracked with
// `kAutofillSubmissionDetectionIframesIos`.
class FormHiddenFieldsIframesTest : public EnableHiddenFormsAndIframesSetup,
                                    public FormHiddenFieldsTestBase {};

// Tests that, with `kAutofillSubmissionDetectionIframesIos`, typing in an email
// field replaces the tracked form, like the browser's last interacted form.
TEST_F(FormHiddenFieldsIframesTest, OtherTextFieldTypeEditReplacesTrackedForm) {
  ASSERT_TRUE(LoadHtmlAndTrack(@"<form id='f'><input id='a'></form>"
                                "<form id='g'><input id='e' type='email'>"
                                "</form>"));
  ASSERT_TRUE(TypeInto(@"a"));
  ASSERT_TRUE(TypeInto(@"e"));

  ExecuteJavaScript(@"document.getElementById('f').style.display = 'none';");
  ASSERT_TRUE(WaitForHiddenMessages(@""));

  ExecuteJavaScript(@"document.getElementById('g').style.display = 'none';");
  EXPECT_TRUE(WaitForHiddenMessages(HiddenFormEntry(@"g")));
}

// Parameters for `FormHiddenFieldsMutationTest` covering both form mutation
// tracking strategies.
struct FormHiddenFieldsMutationTestParams {
  const char* name;
  bool optimize_track_form_mutations;
};

void PrintTo(const FormHiddenFieldsMutationTestParams& params,
             std::ostream* os) {
  *os << params.name;
}

// Initializes feature flags before `FormActivityTabHelperTest` constructs its
// `WebTaskEnvironment`, so that the JS feature placeholders are replaced with
// these values.
class FormHiddenFieldsMutationFeatureSetup
    : public ::testing::WithParamInterface<FormHiddenFieldsMutationTestParams> {
 public:
  FormHiddenFieldsMutationFeatureSetup() {
    scoped_feature_list_.InitWithFeatureStates({
        {kAutofillReportHiddenFormsIos, true},
        {features::kAutofillTrackFormMutationsOptimizationIos,
         GetParam().optimize_track_form_mutations},
    });
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Test fixture verifying the reports of typed-in fields that become hidden
// together with the form mutations that both form mutation tracking strategies
// report. `FormHiddenFieldsMutationFeatureSetup` must stay first for the
// feature flags to be initialized before the helper.
class FormHiddenFieldsMutationTest
    : public FormHiddenFieldsMutationFeatureSetup,
      public FormHiddenFieldsTestBase {};

// Tests that the tracked form moved into a hidden container is reported.
TEST_P(FormHiddenFieldsMutationTest, FormMovedIntoHiddenContainer) {
  ASSERT_TRUE(LoadHtmlAndTrack(@"<div id='stash' hidden></div>"
                                "<div id='modal'>"
                                "<form id='f'><input id='a'></form>"
                                "</div>"));
  ASSERT_TRUE(TypeInto(@"a"));

  // The standard form mutation tracking may also report the moved form as
  // removed, so only the hidden elements are checked.
  ExecuteJavaScript(@"document.getElementById('stash').appendChild("
                    @"    document.getElementById('f'));"
                    @"true;");

  EXPECT_TRUE(WaitForHiddenMessages(HiddenFormEntry(@"f")));
}

// Tests that a removed tracked form is only reported as removed, without the
// hidden elements.
TEST_P(FormHiddenFieldsMutationTest, RemovedFormNotReportedAsHidden) {
  ASSERT_TRUE(LoadHtmlAndTrack(kHiddenFieldsTestHTML));
  ASSERT_TRUE(TypeInto(@"a"));

  ExecuteJavaScript(@"document.getElementById('f').remove();");

  TestFormActivityObserver* block_observer = observer_.get();
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return block_observer->form_removal_info() != nullptr;
  }));
  EXPECT_THAT(observer_->form_removal_info()->form_removal_params.removed_forms,
              SizeIs(1));
  EXPECT_TRUE(WaitForHiddenMessages(@""));
  EXPECT_NSEQ(@YES,
              ExecuteJavaScript(kRemovalMessagesReportRemovedFormsScript));
}

INSTANTIATE_TEST_SUITE_P(
    /* No InstantiationName */,
    FormHiddenFieldsMutationTest,
    ::testing::Values(
        FormHiddenFieldsMutationTestParams{
            .name = "Standard",
            .optimize_track_form_mutations = false,
        },
        FormHiddenFieldsMutationTestParams{
            .name = "TrackFormMutations",
            .optimize_track_form_mutations = true,
        }),
    [](const ::testing::TestParamInfo<FormHiddenFieldsMutationTestParams>&
           info) { return std::string(info.param.name); });

namespace {

// Disables `kAutofillReportHiddenFormsIos` before `FormActivityTabHelperTest`
// constructs its `WebState`, so that the test doesn't depend on the field trial
// configs.
class DisableHiddenFormsSetup {
 public:
  DisableHiddenFormsSetup() {
    scoped_feature_list_.InitAndDisableFeature(kAutofillReportHiddenFormsIos);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class FormHiddenFieldsDisabledTest : public DisableHiddenFormsSetup,
                                     public FormHiddenFieldsTestBase {};

// Tests that disabling `kAutofillReportHiddenFormsIos` wires the JS feature
// placeholder to false, and that the typed-in fields that become hidden aren't
// reported while the `form.removal` messages are unchanged.
TEST_F(FormHiddenFieldsDisabledTest, NoHiddenMessageWhenDisabled) {
  ASSERT_TRUE(LoadHtmlAndTrack(kHiddenFieldsTestHTML));
  EXPECT_NSEQ(@NO, ExecuteJavaScript(kIsHiddenFormsFeatureEnabledScript));
  ASSERT_TRUE(TypeInto(@"a"));

  ExecuteJavaScript(kHideFormScript);
  ASSERT_TRUE(WaitForHiddenMessages(@""));

  ExecuteJavaScript(@"document.getElementById('f').remove();");
  TestFormActivityObserver* block_observer = observer_.get();
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return block_observer->form_removal_info() != nullptr;
  }));
  EXPECT_TRUE(WaitForHiddenMessages(@""));
  EXPECT_NSEQ(@YES,
              ExecuteJavaScript(kRemovalMessagesReportRemovedFormsScript));
}

}  // namespace

namespace {

// Test fixture for the `form.removal` messages that the main frame sends to
// `FormActivityTabHelper`.
class FormActivityTabHelperFormRemovalTest : public PlatformTest {
 protected:
  FormActivityTabHelperFormRemovalTest() {
    auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
    web::FakeWebFramesManager* frames_manager_ptr = frames_manager.get();
    web_state_.SetWebFramesManager(ContentWorldForAutofillJavascriptFeatures(),
                                   std::move(frames_manager));
    auto main_frame =
        web::FakeWebFrame::CreateMainWebFrame(GURL("https://chromium.test/"));
    frame_id_ = main_frame->GetFrameId();
    frame_origin_ = main_frame->GetSecurityOrigin();
    frames_manager_ptr->AddWebFrame(std::move(main_frame));

    tab_helper_ = FormActivityTabHelper::GetOrCreateForWebState(&web_state_);
    tab_helper_->AddObserver(&test_observer_);
  }

  ~FormActivityTabHelperFormRemovalTest() override {
    tab_helper_->RemoveObserver(&test_observer_);
  }

  // Sends a `form.removal` message from the main frame, with the ids of the
  // removed and hidden elements in `ids`.
  void SendFormRemovalMessage(base::DictValue ids) {
    web::ScriptMessage message(
        std::make_unique<base::Value>(std::move(ids)
                                          .Set("command", "form.removal")
                                          .Set("frameID", frame_id_)),
        /*is_user_interacting=*/true,
        /*is_main_frame=*/true,
        /*request_url=*/std::nullopt, frame_origin_);
    tab_helper_->OnFormMessageReceived(&web_state_, message);
  }

  web::FakeWebState web_state_;
  TestFormActivityObserver test_observer_{&web_state_};
  std::string frame_id_;
  url::Origin frame_origin_;
  raw_ptr<FormActivityTabHelper> tab_helper_;
};

}  // namespace

// Tests that the `form.removal` messages only reporting hidden forms and fields
// are passed to the observers, without recording the form mutation metrics.
TEST_F(FormActivityTabHelperFormRemovalTest, HiddenOnlyFormRemovalReported) {
  base::HistogramTester histogram_tester;

  SendFormRemovalMessage(base::DictValue()
                             .Set("hiddenFormIDs", "[\"1\"]")
                             .Set("hiddenFieldIDs", "[\"2\"]"));

  ASSERT_TRUE(test_observer_.form_removal_info());
  EXPECT_EQ(1, test_observer_.number_of_events_received());
  const FormRemovalParams& params =
      test_observer_.form_removal_info()->form_removal_params;
  EXPECT_THAT(params.hidden_forms, ElementsAre(FormRendererId(1)));
  EXPECT_THAT(params.hidden_unowned_fields, ElementsAre(FieldRendererId(2)));
  EXPECT_THAT(params.removed_forms, IsEmpty());
  EXPECT_THAT(params.removed_unowned_fields, IsEmpty());
  histogram_tester.ExpectTotalCount("Autofill.iOS.FormActivity.SendCount", 0);
}

// Tests that the `form.removal` messages reporting neither removed nor hidden
// forms and fields are ignored.
TEST_F(FormActivityTabHelperFormRemovalTest, EmptyFormRemovalIgnored) {
  SendFormRemovalMessage(base::DictValue()
                             .Set("removedFormIDs", "[]")
                             .Set("removedFieldIDs", "[]")
                             .Set("hiddenFormIDs", "[]")
                             .Set("hiddenFieldIDs", "[]"));

  EXPECT_FALSE(test_observer_.form_removal_info());
  EXPECT_EQ(0, test_observer_.number_of_events_received());
}

class FormContentEditableTest : public base::test::WithFeatureOverride,
                                public FormActivityTabHelperTest {
 public:
  FormContentEditableTest()
      : base::test::WithFeatureOverride(kAutofillSupportContentEditableIos) {}
};

// Tests focusing a contenteditable element when the feature is enabled vs
// disabled.
TEST_P(FormContentEditableTest, FocusContentEditable) {
  LoadHtml(@"<div contenteditable='true' id='editable'>Hello</div>");
  ASSERT_FALSE(observer_->form_activity_info());
  ExecuteJavaScript(@"var el = document.getElementById('editable');"
                    @"el.focus();"
                    @"el.dispatchEvent(new Event('focus', {bubbles: true}));");
  TestFormActivityObserver* block_observer = observer_.get();
  if (IsParamFeatureEnabled()) {
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
      return block_observer->form_activity_info() != nullptr;
    }));
    TestFormActivityInfo* info = observer_->form_activity_info();
    ASSERT_TRUE(info);
    EXPECT_EQ(FormActivityParams::ActivityType::kFocus,
              info->form_activity.type);
    EXPECT_EQ(FormActivityParams::FieldType::kContentEditable,
              info->form_activity.field_type);
    EXPECT_EQ("editable", info->form_activity.field_identifier);
    EXPECT_EQ("", info->form_activity.value);
  } else {
    // Use 50ms to reduce waiting time for expected timeout.
    EXPECT_FALSE(WaitUntilConditionOrTimeout(base::Milliseconds(50), ^{
      return block_observer->form_activity_info() != nullptr;
    }));
  }
}

// Tests that focusing a child element inside a contenteditable container
// normalizes the activity to the outermost editing host when enabled, and
// delivers no event when disabled.
TEST_P(FormContentEditableTest, FocusContentEditableChildElement) {
  LoadHtml(@"<div contenteditable='true' id='editable'>"
           @"Hello <b id='child'>world</b></div>");
  ASSERT_FALSE(observer_->form_activity_info());
  ExecuteJavaScript(
      @"var container = document.getElementById('editable');"
      @"var child = document.getElementById('child');"
      @"container.focus();"
      @"child.dispatchEvent(new Event('focus', {bubbles: true}));");
  TestFormActivityObserver* block_observer = observer_.get();
  if (IsParamFeatureEnabled()) {
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
      return block_observer->form_activity_info() != nullptr;
    }));
    TestFormActivityInfo* info = observer_->form_activity_info();
    ASSERT_TRUE(info);
    EXPECT_EQ(FormActivityParams::ActivityType::kFocus,
              info->form_activity.type);
    EXPECT_EQ(FormActivityParams::FieldType::kContentEditable,
              info->form_activity.field_type);
    EXPECT_EQ("editable", info->form_activity.field_identifier);
    EXPECT_EQ("", info->form_activity.value);
  } else {
    // Use 50ms to reduce waiting time for expected timeout.
    EXPECT_FALSE(WaitUntilConditionOrTimeout(base::Milliseconds(50), ^{
      return block_observer->form_activity_info() != nullptr;
    }));
  }
}

// Tests that non-form `contenteditable` hosts with native `.type` or `.value`
// DOM properties (such as `<button>` or `<ol type='a'>`) still report
// `kContentEditable` and an empty value rather than leaking `.type`/`.value`.
TEST_P(FormContentEditableTest,
       FocusNonFormContentEditableIgnoresNativeTypeAndValue) {
  LoadHtml(@"<button contenteditable='true' id='btn'>Button text</button>"
           @"<ol contenteditable='true' id='list' type='a'>List text</ol>");
  ASSERT_FALSE(observer_->form_activity_info());
  ExecuteJavaScript(@"var btn = document.getElementById('btn');"
                    @"btn.focus();"
                    @"btn.dispatchEvent(new Event('focus', {bubbles: true}));");
  TestFormActivityObserver* block_observer = observer_.get();
  if (IsParamFeatureEnabled()) {
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
      return block_observer->form_activity_info() != nullptr;
    }));
    TestFormActivityInfo* info = observer_->form_activity_info();
    ASSERT_TRUE(info);
    EXPECT_EQ(FormActivityParams::FieldType::kContentEditable,
              info->form_activity.field_type);
    EXPECT_EQ("btn", info->form_activity.field_identifier);
    EXPECT_EQ("", info->form_activity.value);

    ExecuteJavaScript(
        @"var list = document.getElementById('list');"
        @"list.focus();"
        @"list.dispatchEvent(new Event('focus', {bubbles: true}));");
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
      return block_observer->form_activity_info() != nullptr &&
             block_observer->form_activity_info()
                     ->form_activity.field_identifier == "list";
    }));
    info = observer_->form_activity_info();
    EXPECT_EQ(FormActivityParams::FieldType::kContentEditable,
              info->form_activity.field_type);
    EXPECT_EQ("", info->form_activity.value);
  } else {
    // Use 50ms to reduce waiting time for expected timeout.
    EXPECT_FALSE(WaitUntilConditionOrTimeout(base::Milliseconds(50), ^{
      return block_observer->form_activity_info() != nullptr;
    }));
  }
}

// Tests that synthetic events targeting an unfocused `contenteditable` element
// are ignored when `document.activeElement` is the non-editable
// `document.body`.
TEST_P(FormContentEditableTest, UnfocusedContentEditableEventIgnored) {
  LoadHtml(@"<div contenteditable='true' id='editable'>Hello</div>"
           @"<input type='text' id='sentinel'/>");
  ASSERT_FALSE(observer_->form_activity_info());

  FormActivityRecorder recorder;
  base::ScopedObservation<FormActivityTabHelper, FormActivityObserver>
      observation(&recorder);
  observation.Observe(
      FormActivityTabHelper::GetOrCreateForWebState(web_state()));

  // Dispatch synthetic `focus`, `keyup`, and `input` events on the unfocused
  // `contenteditable` while `document.activeElement` is `document.body`, then
  // focus the sentinel input on the next macrotask so FIFO timer ordering
  // guarantees any spurious event would arrive first.
  ExecuteJavaScript(
      @"var el = document.getElementById('editable');"
      @"el.dispatchEvent(new Event('focus', {bubbles: true}));"
      @"el.dispatchEvent(new KeyboardEvent('keyup', {bubbles: true}));"
      @"el.dispatchEvent(new Event('input', {bubbles: true}));"
      @"setTimeout(function() {"
      @"  var s = document.getElementById('sentinel');"
      @"  s.focus();"
      @"  s.dispatchEvent(new Event('focus', {bubbles: true}));"
      @"}, 0);");

  FormActivityRecorder* recorder_ptr = &recorder;
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return std::ranges::any_of(
        recorder_ptr->records(),
        [](const FormActivityRecorder::ActivityRecord& record) {
          return record.field_identifier == "sentinel" &&
                 record.type == FormActivityParams::ActivityType::kFocus;
        });
  }));
  EXPECT_THAT(recorder.records(),
              Not(Contains(
                  Field(&FormActivityRecorder::ActivityRecord::field_identifier,
                        "editable"))));
  EXPECT_THAT(recorder.records(),
              Not(Contains(Field(&FormActivityRecorder::ActivityRecord::type,
                                 FormActivityParams::ActivityType::kInput))));
}

// Tests that events on a `contenteditable='false'` boundary, a non-editable
// descendant inside it, or a nested `contenteditable='true'` island separated
// by `contenteditable='false'` are ignored rather than leaking onto the outer
// editing host.
TEST_P(FormContentEditableTest, ContentEditableFalseBoundaryIgnored) {
  LoadHtml(@"<div contenteditable='true' id='outer'>Outer"
           @"  <div contenteditable='false' id='barrier' tabindex='0'>"
           @"    <span id='non_editable_child'>Static</span>"
           @"    <div contenteditable='true' id='isolated'>Isolated</div>"
           @"  </div>"
           @"</div>"
           @"<input type='text' id='sentinel'/>");
  ASSERT_TRUE(FocusWebViewInKeyWindow());
  ASSERT_FALSE(observer_->form_activity_info());

  FormActivityRecorder recorder;
  base::ScopedObservation<FormActivityTabHelper, FormActivityObserver>
      observation(&recorder);
  observation.Observe(
      FormActivityTabHelper::GetOrCreateForWebState(web_state()));

  // Focus `outer` and dispatch synthetic `input` events on `isolated`,
  // `barrier`, and `non_editable_child`, followed by focusing `sentinel` on
  // the next macrotask. `outer.focus()` itself legitimately emits `kFocus` for
  // `outer`, so assert that no `"isolated"` or `kInput` activity is recorded.
  ExecuteJavaScript(
      @"document.getElementById('outer').focus();"
      @"document.getElementById('isolated').dispatchEvent("
      @"    new Event('input', {bubbles: true}));"
      @"document.getElementById('barrier').dispatchEvent("
      @"    new Event('input', {bubbles: true}));"
      @"document.getElementById('non_editable_child').dispatchEvent("
      @"    new Event('input', {bubbles: true}));"
      @"setTimeout(function() {"
      @"  var s = document.getElementById('sentinel');"
      @"  s.focus();"
      @"  s.dispatchEvent(new Event('focus', {bubbles: true}));"
      @"}, 0);");

  FormActivityRecorder* recorder_ptr = &recorder;
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return std::ranges::any_of(
        recorder_ptr->records(),
        [](const FormActivityRecorder::ActivityRecord& record) {
          return record.field_identifier == "sentinel" &&
                 record.type == FormActivityParams::ActivityType::kFocus;
        });
  }));
  EXPECT_THAT(recorder.records(),
              Not(Contains(
                  Field(&FormActivityRecorder::ActivityRecord::field_identifier,
                        "isolated"))));
  EXPECT_THAT(recorder.records(),
              Not(Contains(Field(&FormActivityRecorder::ActivityRecord::type,
                                 FormActivityParams::ActivityType::kInput))));

  // Starting from `sentinel` (not `outer`), focus the `contenteditable='false'`
  // `barrier` widget inside `outer` and dispatch a synthetic `focus` on it,
  // then refocus `sentinel` on the next macrotask. Neither the native nor
  // synthetic `focus` on `barrier` should leak onto `outer`.
  recorder.Clear();
  ExecuteJavaScript(@"var b = document.getElementById('barrier');"
                    @"b.focus();"
                    @"b.dispatchEvent(new Event('focus', {bubbles: true}));"
                    @"setTimeout(function() {"
                    @"  var s = document.getElementById('sentinel');"
                    @"  s.focus();"
                    @"  s.dispatchEvent(new Event('focus', {bubbles: true}));"
                    @"}, 0);");

  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return std::ranges::any_of(
        recorder_ptr->records(),
        [](const FormActivityRecorder::ActivityRecord& record) {
          return record.field_identifier == "sentinel" &&
                 record.type == FormActivityParams::ActivityType::kFocus;
        });
  }));
  EXPECT_THAT(
      recorder.records(),
      Not(Contains(Field(
          &FormActivityRecorder::ActivityRecord::field_identifier, "outer"))));
}

// Tests that synthetic events on a sibling form control inside a shared
// `contenteditable` ancestor are ignored while another form control is focused.
TEST_P(FormContentEditableTest, SiblingFormControlsInContentEditableIgnored) {
  LoadHtml(@"<div contenteditable='true'>"
           @"  <input type='text' id='id1'/>"
           @"  <input type='text' id='id2'/>"
           @"</div>"
           @"<input type='text' id='sentinel'/>");
  ASSERT_FALSE(observer_->form_activity_info());

  FormActivityRecorder recorder;
  base::ScopedObservation<FormActivityTabHelper, FormActivityObserver>
      observation(&recorder);
  observation.Observe(
      FormActivityTabHelper::GetOrCreateForWebState(web_state()));

  ExecuteJavaScript(@"document.getElementById('id1').focus();"
                    @"document.getElementById('id2').dispatchEvent("
                    @"    new Event('input', {bubbles: true}));"
                    @"setTimeout(function() {"
                    @"  var s = document.getElementById('sentinel');"
                    @"  s.focus();"
                    @"  s.dispatchEvent(new Event('focus', {bubbles: true}));"
                    @"}, 0);");

  FormActivityRecorder* recorder_ptr = &recorder;
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return std::ranges::any_of(
        recorder_ptr->records(),
        [](const FormActivityRecorder::ActivityRecord& record) {
          return record.field_identifier == "sentinel" &&
                 record.type == FormActivityParams::ActivityType::kFocus;
        });
  }));
  EXPECT_THAT(
      recorder.records(),
      Not(Contains(Field(
          &FormActivityRecorder::ActivityRecord::field_identifier, "id2"))));
  EXPECT_THAT(recorder.records(),
              Not(Contains(Field(&FormActivityRecorder::ActivityRecord::type,
                                 FormActivityParams::ActivityType::kInput))));
}

// Tests focusing sibling contenteditable elements when enabled vs disabled.
TEST_P(FormContentEditableTest, FocusContentEditableSiblingElement) {
  LoadHtml(@"<div contenteditable='true' id='editable'>Hello</div>"
           @"<div contenteditable='true' id='sibling'>Other</div>");
  ASSERT_FALSE(observer_->form_activity_info());
  ExecuteJavaScript(
      @"var editable = document.getElementById('editable');"
      @"editable.focus();"
      @"editable.dispatchEvent(new Event('focus', {bubbles: true}));");
  TestFormActivityObserver* block_observer = observer_.get();
  if (IsParamFeatureEnabled()) {
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
      return block_observer->form_activity_info() != nullptr;
    }));
    FieldRendererId first_renderer_id =
        observer_->form_activity_info()->form_activity.field_renderer_id;
    EXPECT_EQ("editable",
              observer_->form_activity_info()->form_activity.field_identifier);
    EXPECT_EQ("", observer_->form_activity_info()->form_activity.value);

    // Focus the sibling element.
    ExecuteJavaScript(
        @"var sibling = document.getElementById('sibling');"
        @"sibling.focus();"
        @"sibling.dispatchEvent(new Event('focus', {bubbles: true}));");
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
      return block_observer->form_activity_info() != nullptr &&
             block_observer->form_activity_info()
                     ->form_activity.field_identifier == "sibling";
    }));
    TestFormActivityInfo* info = observer_->form_activity_info();
    ASSERT_TRUE(info);
    EXPECT_EQ(FormActivityParams::ActivityType::kFocus,
              info->form_activity.type);
    EXPECT_EQ(FormActivityParams::FieldType::kContentEditable,
              info->form_activity.field_type);
    EXPECT_EQ("sibling", info->form_activity.field_identifier);
    EXPECT_NE(first_renderer_id, info->form_activity.field_renderer_id);
    EXPECT_EQ("", info->form_activity.value);
  } else {
    // Use 50ms to reduce waiting time for expected timeout.
    EXPECT_FALSE(WaitUntilConditionOrTimeout(base::Milliseconds(50), ^{
      return block_observer->form_activity_info() != nullptr;
    }));
  }
}

// Tests that `input`, `keyup`, and `change` events on a focused
// `contenteditable` element do not emit IPCs, while `blur` still emits with an
// empty value.
TEST_P(FormContentEditableTest, DropsKeystrokeIpcsAndEmitsBlurWithEmptyValue) {
  LoadHtml(@"<div contenteditable='true' id='editable'>Long text</div>");
  ASSERT_FALSE(observer_->form_activity_info());

  ExecuteJavaScript(@"var el = document.getElementById('editable');"
                    @"el.focus();"
                    @"el.dispatchEvent(new Event('focus', {bubbles: true}));");

  TestFormActivityObserver* block_observer = observer_.get();
  if (!IsParamFeatureEnabled()) {
    EXPECT_FALSE(WaitUntilConditionOrTimeout(base::Milliseconds(50), ^{
      return block_observer->form_activity_info() != nullptr;
    }));
    return;
  }

  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return block_observer->form_activity_info() != nullptr;
  }));
  int count_after_focus = observer_->number_of_events_received();
  ASSERT_EQ(FormActivityParams::ActivityType::kFocus,
            observer_->form_activity_info()->form_activity.type);

  // Dispatching input, keyup, and change must not emit additional messages.
  // Ignore any delayed async `kFocus` event from `el.focus()` on earlier iOS
  // versions.
  ExecuteJavaScript(
      @"var el = document.getElementById('editable');"
      @"el.dispatchEvent(new Event('input', {bubbles: true}));"
      @"el.dispatchEvent(new KeyboardEvent('keyup', {bubbles: true}));"
      @"el.dispatchEvent(new Event('change', {bubbles: true}));");
  EXPECT_FALSE(WaitUntilConditionOrTimeout(base::Milliseconds(50), ^{
    return block_observer->number_of_events_received() > count_after_focus &&
           block_observer->form_activity_info()->form_activity.type !=
               FormActivityParams::ActivityType::kFocus;
  }));

  int count_before_blur = observer_->number_of_events_received();
  // Dispatching blur must still emit a blur event with empty value.
  ExecuteJavaScript(@"var el = document.getElementById('editable');"
                    @"el.blur();"
                    @"el.dispatchEvent(new Event('blur', {bubbles: true}));");
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return block_observer->number_of_events_received() > count_before_blur &&
           block_observer->form_activity_info()->form_activity.type ==
               FormActivityParams::ActivityType::kBlur;
  }));
  TestFormActivityInfo* info = observer_->form_activity_info();
  ASSERT_TRUE(info);
  EXPECT_EQ(FormActivityParams::ActivityType::kBlur, info->form_activity.type);
  EXPECT_EQ(FormActivityParams::FieldType::kContentEditable,
            info->form_activity.field_type);
  EXPECT_EQ("editable", info->form_activity.field_identifier);
  EXPECT_EQ("", info->form_activity.value);
}

// Tests that untrusted synthetic focus events on `<body
// contenteditable="true">` or `document.designMode = 'on'` do not emit form
// activity.
TEST_P(FormContentEditableTest,
       UntrustedEventOnEditableBodyDoesNotEmitActivity) {
  LoadHtml(@"<body contenteditable='true' id='body_editable'>Body</body>");
  ASSERT_FALSE(observer_->form_activity_info());

  ExecuteJavaScript(
      @"document.body.dispatchEvent(new Event('focus', {bubbles: true}));");

  TestFormActivityObserver* block_observer = observer_.get();
  EXPECT_FALSE(WaitUntilConditionOrTimeout(base::Milliseconds(50), ^{
    return block_observer->form_activity_info() != nullptr;
  }));

  LoadHtml(@"<div id='plain'>Plain</div>");
  ExecuteJavaScript(
      @"document.designMode = 'on';"
      @"document.getElementById('plain')"
      @"    .dispatchEvent(new Event('focus', {bubbles: true}));");
  EXPECT_FALSE(WaitUntilConditionOrTimeout(base::Milliseconds(50), ^{
    return block_observer->form_activity_info() != nullptr;
  }));
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(FormContentEditableTest);

// Test fixture verifying the behavior of FormActivityTabHelper when handling
// mutations involving form control elements.
class FormMutationFormControlElements
    : public FormActivityTabHelperTest,
      public testing::WithParamInterface<std::string> {};

// Tests that adding a formless control element is notified as a form changed
// mutation.
TEST_P(FormMutationFormControlElements, AddedFormlessControlElement) {
  // Basic HTML page in which we add HTML form control elements.
  NSString* const html = @"<html><body></body></html>";
  LoadHtml(html);

  web::WebFrame* main_frame = WaitForMainFrame();
  ASSERT_TRUE(main_frame);

  std::string element_tag = GetParam();
  TrackFormMutations(main_frame);

  // Add the element to the page.
  NSString* const insert_element_JS = [NSString
      stringWithFormat:@"const element = document.createElement('%@'); "
                        "document.body.append(element); ",
                       base::SysUTF8ToNSString(element_tag)];

  ExecuteJavaScript(insert_element_JS);

  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^bool() {
    return observer_->form_activity_info() != nullptr;
  }));

  ValidateParamsAfterFormChangedEvent(
      observer_->form_activity_info()->form_activity);
}

// Tests that adding a form control element is notified as a form changed
// mutation.
TEST_P(FormMutationFormControlElements, AddedFormControlElement) {
  // Basic HTML page in which we add HTML form control elements.
  NSString* const html = @"<html><body><form id='form'></form></body></html>";
  LoadHtml(html);

  web::WebFrame* main_frame = WaitForMainFrame();
  ASSERT_TRUE(main_frame);

  std::string element_tag = GetParam();
  TrackFormMutations(main_frame);

  // Add the element to the page.
  NSString* const insert_element_JS = [NSString
      stringWithFormat:@"const element = document.createElement('%@'); "
                        "document.getElementById('form').append(element); ",
                       base::SysUTF8ToNSString(element_tag)];

  ExecuteJavaScript(insert_element_JS);

  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^bool() {
    return observer_->form_activity_info() != nullptr;
  }));

  ValidateParamsAfterFormChangedEvent(
      observer_->form_activity_info()->form_activity);
}

INSTANTIATE_TEST_SUITE_P(
    /* No InstantiationName */,
    FormMutationFormControlElements,
    ::testing::Values("form", "input", "select", "option", "textarea"));

// Tests that, when `kAutofillOptimizationFormSearchIos` is enabled, a formless
// field without an `id` is identified by its renderer ID rather than its DOM
// index, so its identifier remains accurate when the DOM mutates between two
// focus events in the same task.
TEST_F(FormActivityTabHelperTest, FormlessFieldIdentifierIsRendererIdBased) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillOptimizationFormSearchIos);
  LoadHtml(@"<input><input>");
  ASSERT_TRUE(WaitForMainFrame());

  // Focus `a`, prepend a new `<input>` to shift DOM indices, and move focus to
  // `b` within the same task. Because `sendMessageOnNextLoop` only keeps the
  // last event in the same task, only the focus event for `b` is sent to the
  // browser.
  ExecuteJavaScript(@"const [a, b] = document.querySelectorAll('input');"
                    @"a.focus();"
                    @"a.dispatchEvent(new Event('focus', {bubbles: true}));"
                    @"document.body.prepend(document.createElement('input'));"
                    @"b.focus();"
                    @"b.dispatchEvent(new Event('focus', {bubbles: true}));");

  TestFormActivityObserver* block_observer = observer_.get();
  ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return block_observer->form_activity_info() != nullptr;
  }));
  const FormActivityParams& params =
      observer_->form_activity_info()->form_activity;
  EXPECT_EQ(FormActivityParams::ActivityType::kFocus, params.type);
  EXPECT_EQ(FieldRendererId(2), params.field_renderer_id);
  EXPECT_EQ("gChrome~field~rid~2", params.field_identifier);
}

// Test fixture for testing programmatic form submissions with/without Autofill
// in the isolated world enabled.
// TODO(crbug.com/359538514): Remove this fixture and move test back to
// FormActivityTabHelperTest once isolated world for Autofill is launched.
class FormSubmittedHookTest : public FormActivityTabHelperTest {
 public:
  FormSubmittedHookTest() : FormActivityTabHelperTest() {
    web::FakeWebClient* web_client =
        static_cast<web::FakeWebClient*>(GetWebClient());

    renderer_id_feature_ = test::CreateRendererIdTestJavaScriptFeature();

    web_client->SetJavaScriptFeatures({
        FormHandlersJavaScriptFeature::GetInstance(),
        AutofillJavaScriptFeature::GetInstance(),
        ProgrammaticFormSubmissionHandlerJavaScriptFeature::GetInstance(),
        renderer_id_feature_.get(),
    });
  }

 protected:
  // Runs the form extraction script in the isolated world and returns the
  // extracted forms.
  std::optional<std::vector<FormData>> FetchForms() {
    WebFrame* main_frame = WaitForMainFrame();
    if (!main_frame) {
      return std::nullopt;
    }
    __block bool finished = false;
    __block NSString* forms_json = nil;
    AutofillJavaScriptFeature::GetInstance()->FetchForms(
        main_frame, base::BindOnce(^(NSString* result) {
          forms_json = [result copy];
          finished = true;
        }));

    if (!WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^bool {
          return finished;
        })) {
      return std::nullopt;
    }
    return ExtractFormsData(
        forms_json, /*form_name_filter=*/std::nullopt,
        web_state()->GetLastCommittedURL(), main_frame->GetSecurityOrigin(),
        main_frame->GetUrl(),
        *FieldDataManagerFactoryIOS::GetRetainable(main_frame),
        main_frame->GetFrameId());
  }

 private:
  std::unique_ptr<web::JavaScriptFeature> renderer_id_feature_;
};

// Validate that programmatic form submissions are detected and sent to
// observers of the tab helper.
TEST_F(FormSubmittedHookTest, TestFormSubmittedHook) {
  LoadHtml(kTestHTMLForm);

  WebFrame* main_frame = WaitForMainFrame();
  ASSERT_TRUE(main_frame);

  web::test::ExecuteJavaScriptForFeature(
      web_state(),
      @"var form = document.forms[0];"
       "__gCrWeb.getRegisteredApi('renderer_id_test').getFunction('"
       "setUniqueIDIfNeeded')(form);"
       "var input = document.getElementById('text');"
       "__gCrWeb.getRegisteredApi('renderer_id_test').getFunction('"
       "setUniqueIDIfNeeded')(input);",
      AutofillJavaScriptFeature::GetInstance());

  ASSERT_FALSE(observer_->submit_document_info());

  // Make sure the script triggering the submission hooks runs in the page
  // content world.
  web::test::ExecuteJavaScriptForFeature(
      web_state(), @"document.forms[0].submit();",
      ProgrammaticFormSubmissionHandlerJavaScriptFeature::GetInstance());

  FormData test_form_data = BuildTestFormData(main_frame->GetFrameId());

  ASSERT_TRUE(observer_->submit_document_info());
  EXPECT_EQ(main_frame->GetFrameId(),
            observer_->submit_document_info()->sender_frame_id);
  EXPECT_THAT(
      WithoutUnserializedData(observer_->submit_document_info()->form_data),
      FormDataEq(WithoutUnserializedData(test_form_data)));
  EXPECT_FALSE(observer_->submit_document_info()->has_user_gesture);

  histogram_tester_.ExpectUniqueSample(kProgrammaticFormSubmissionHistogram,
                                       true, 1);

  // Verify that there isn't any form activity metric recorded as the form
  // submit signals aren't covered.
  histogram_tester_.ExpectTotalCount("Autofill.iOS.FormActivity.DropCount", 0);
  histogram_tester_.ExpectTotalCount("Autofill.iOS.FormActivity.SendCount", 0);
  histogram_tester_.ExpectTotalCount("Autofill.iOS.FormActivity.SendRatio", 0);
}

// Validate that programmatic form submissions are detected and sent to
// observers of the tab helper.
TEST_F(FormSubmittedHookTest, TestFormSubmittedHookAcrossIframes) {
  LoadHtml(kTestHTMLFormWithIframes);

  WebFrame* main_frame = WaitForMainFrame();
  ASSERT_TRUE(main_frame);

  // Trigger form extraction so child frame tokens are set in the isolated
  // world. Page scripts will be able to access the tokens through the fallback
  // stored in the DOM.
  std::optional<std::vector<FormData>> extracted_forms = FetchForms();
  ASSERT_TRUE(extracted_forms.has_value());
  ASSERT_THAT(*extracted_forms, ElementsAre(_));

  ASSERT_FALSE(observer_->submit_document_info());

  // Run script triggering the submission hooks in the page
  // content world.
  web::test::ExecuteJavaScriptForFeature(
      web_state(), @"document.forms[0].submit();",
      ProgrammaticFormSubmissionHandlerJavaScriptFeature::GetInstance());

  ASSERT_TRUE(observer_->submit_document_info());
  const FormData& submitted_form = observer_->submit_document_info()->form_data;
  // Make sure child frames are populated.
  EXPECT_THAT(submitted_form.child_frames(), SizeIs(2));
  EXPECT_THAT(submitted_form.child_frames(),
              Each(Field(&FrameTokenWithPredecessor::token,
                         VariantWith<RemoteFrameToken>(IsTrue()))));
  // Verify that the submitted form's child frame tokens match the tokens
  // originally generated in the isolated world (and were not overwritten by
  // the page content world).
  EXPECT_EQ(submitted_form.child_frames(),
            extracted_forms->at(0).child_frames());
}

}  // namespace autofill
