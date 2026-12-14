// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <Foundation/Foundation.h>

#import <optional>
#import <string>

#import "base/apple/foundation_util.h"
#import "base/json/json_writer.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/strcat.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/gmock_expected_support.h"
#import "base/test/ios/wait_util.h"
#import "base/test/scoped_feature_list.h"
#import "base/values.h"
#import "components/autofill/core/browser/test_utils/autofill_form_test_util.h"
#import "components/autofill/core/common/form_data.h"
#import "components/autofill/ios/browser/autofill_util.h"
#import "components/autofill/ios/common/autofill_optimization_features.h"
#import "components/autofill/ios/common/field_data_manager_factory_ios.h"
#import "components/password_manager/ios/password_form_helper.h"
#import "components/password_manager/ios/password_manager_java_script_feature.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/web/model/chrome_web_client.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/js_messaging/java_script_feature.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/test/js_test_util.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/public/test/web_state_test_util.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

using base::SysUTF8ToNSString;
using base::test::ValueIs;
using base::test::ios::kWaitForJSCompletionTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;
using ::testing::IsTrue;

@interface TestPasswordFormHelperDelegate
    : NSObject <PasswordFormHelperDelegate>
@property(nonatomic) NSInteger submittedFormMessageCalls;

@property(nonatomic) autofill::FormData lastSubmittedForm;
@property(nonatomic) web::WebFrame* lastSubmittedFormFrame;
@end

@implementation TestPasswordFormHelperDelegate {
  raw_ptr<web::WebFrame> _lastSubmittedFormFrame;
}

- (web::WebFrame*)lastSubmittedFormFrame {
  return _lastSubmittedFormFrame.get();
}

- (void)setLastSubmittedFormFrame:(web::WebFrame*)lastSubmittedFormFrame {
  _lastSubmittedFormFrame = lastSubmittedFormFrame;
}

- (void)formHelper:(PasswordFormHelper*)formHelper
     didSubmitForm:(const autofill::FormData&)form
           inFrame:(web::WebFrame*)frame {
  self.submittedFormMessageCalls++;
  self.lastSubmittedForm = form;
  self.lastSubmittedFormFrame = frame;
}

@end

// Unit tests for
// components/password_manager/ios/resources/password_controller.js
namespace {

// Serializes a dictionary value in a NSString.
NSString* SerializeDictValueToNSString(const base::DictValue& value) {
  std::optional<std::string> output = base::WriteJson(value);
  EXPECT_TRUE(output);
  return base::SysUTF8ToNSString(*output);
}

base::DictValue ParsedField(std::string renderer_id,
                            std::string control_type,
                            std::string identifier,
                            std::string value,
                            std::string label,
                            std::string name) {
  base::DictValue field = base::DictValue()
                              .Set("identifier", identifier)
                              .Set("name", name)
                              .Set("name_attribute", name)
                              .Set("id_attribute", "")
                              .Set("renderer_id", renderer_id)
                              .Set("form_control_type", control_type)
                              .Set("aria_label", "")
                              .Set("aria_description", "")
                              .Set("should_autocomplete", true)
                              .Set("is_focusable", true)
                              .Set("value", value)
                              .Set("label", label)
                              .Set("pattern_attribute", "")
                              .Set("placeholder_attribute", "");
  return field;
}

// Returns the fill result payload when filling failed.
base::Value FillResultForFailure() {
  return base::Value(base::DictValue()
                         .Set("didAttemptFill", base::Value(false))
                         .Set("didFillUsername", base::Value(false))
                         .Set("didFillPassword", base::Value(false)));
}

// Returns the fill result payload when filling succeeded.
base::Value FillResultForSuccess(bool did_fill_username,
                                 bool did_fill_password) {
  return base::Value(
      base::DictValue()
          .Set("didAttemptFill", base::Value(true))
          .Set("didFillUsername", base::Value(did_fill_username))
          .Set("didFillPassword", base::Value(did_fill_password)));
}

std::unique_ptr<base::Value> ParseFormFillResult(id wk_result) {
  base::DictValue parsed_result;
  if (wk_result[@"didAttemptFill"]) {
    parsed_result.Set(
        "didAttemptFill",
        static_cast<bool>([wk_result[@"didAttemptFill"] boolValue]));
  }
  if (wk_result[@"didFillUsername"]) {
    parsed_result.Set(
        "didFillUsername",
        static_cast<bool>([wk_result[@"didFillUsername"] boolValue]));
  }
  if (wk_result[@"didFillPassword"]) {
    parsed_result.Set(
        "didFillPassword",
        static_cast<bool>([wk_result[@"didFillPassword"] boolValue]));
  }
  return std::make_unique<base::Value>(std::move(parsed_result));
}

// Returns the generated password fill result payload.
base::Value GeneratedPasswordFillResult(bool did_fill_new_password,
                                        bool did_fill_confirm_password) {
  return base::Value(
      base::DictValue()
          .Set("didFillNewPassword", base::Value(did_fill_new_password))
          .Set("didFillConfirmPassword",
               base::Value(did_fill_confirm_password)));
}

// Parses the JS generated-password fill result into a `base::Value` dictionary
// containing `didFillNewPassword` and `didFillConfirmPassword`, or returns an
// empty dictionary `base::Value` if `wk_result` is not an `NSDictionary`.
base::Value ParseGeneratedPasswordFillResult(id wk_result) {
  base::DictValue parsed_result;
  NSDictionary* result_dict = base::apple::ObjCCast<NSDictionary>(wk_result);
  if (!result_dict) {
    return base::Value(std::move(parsed_result));
  }
  if (result_dict[@"didFillNewPassword"]) {
    parsed_result.Set(
        "didFillNewPassword",
        static_cast<bool>([result_dict[@"didFillNewPassword"] boolValue]));
  }
  if (result_dict[@"didFillConfirmPassword"]) {
    parsed_result.Set(
        "didFillConfirmPassword",
        static_cast<bool>([result_dict[@"didFillConfirmPassword"] boolValue]));
  }
  return base::Value(std::move(parsed_result));
}

class TestChromeWebClient : public ChromeWebClient {
 public:
  void SetFeatures(std::vector<raw_ptr<web::JavaScriptFeature>> features) {
    features_ = std::move(features);
  }

  std::vector<web::JavaScriptFeature*> GetJavaScriptFeatures(
      web::BrowserState* browser_state) const override {
    std::vector<web::JavaScriptFeature*> features =
        ChromeWebClient::GetJavaScriptFeatures(browser_state);
    features.insert(features.end(), features_.begin(), features_.end());
    return features;
  }

 private:
  std::vector<raw_ptr<web::JavaScriptFeature>> features_;
};

class PasswordControllerJsTest : public PlatformTest {
 public:
  PasswordControllerJsTest()
      : web_client_(std::make_unique<TestChromeWebClient>()) {
    profile_ = TestProfileIOS::Builder().Build();

    web::JavaScriptFeature::FeatureScript fill_test_script =
        web::JavaScriptFeature::FeatureScript::CreateWithFilename(
            "fill_util_test",
            web::JavaScriptFeature::FeatureScript::InjectionTime::
                kDocumentStart,
            web::JavaScriptFeature::FeatureScript::TargetFrames::kAllFrames);
    fill_test_feature_ = std::make_unique<web::JavaScriptFeature>(
        web::ContentWorld::kIsolatedWorld,
        std::vector<web::JavaScriptFeature::FeatureScript>{fill_test_script});

    static_cast<TestChromeWebClient*>(web_client_.Get())
        ->SetFeatures({fill_test_feature_.get()});

    web::WebState::CreateParams params(profile_.get());
    web_state_ = web::WebState::Create(params);
    web_state_->GetView();
    web_state_->SetKeepRenderProcessAlive(true);
  }

  bool SetUpUniqueIDs() {
    __block web::WebFrame* main_frame = nullptr;
    bool success =
        WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^bool {
          main_frame = GetMainWebFrame();
          return main_frame != nullptr;
        });
    if (!success) {
      return false;
    }
    DCHECK(main_frame);

    // Run password forms search to set up unique IDs.
    return FindPasswordFormsInFrame(GetMainWebFrame()) != nil;
  }

  web::WebFrame* GetMainWebFrame() {
    password_manager::PasswordManagerJavaScriptFeature* feature =
        password_manager::PasswordManagerJavaScriptFeature::GetInstance();
    return feature->GetWebFramesManager(web_state())->GetMainWebFrame();
  }

  // Finds all password forms in the window and returns for data as a JSON
  // string.
  NSString* FindPasswordFormsInFrame(web::WebFrame* frame) {
    // Run password forms search to set up unique IDs.
    __block bool complete = false;
    __block NSString* result = nil;
    password_manager::PasswordManagerJavaScriptFeature::GetInstance()
        ->FindPasswordFormsInFrame(frame, base::BindOnce(^(NSString* forms) {
                                     result = forms;
                                     complete = true;
                                   }));

    EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^bool {
      return complete;
    }));

    return result;
  }

  std::string BaseUrl() { return web_state()->GetLastCommittedURL().spec(); }

  NSString* PageOrigin() { return SysUTF8ToNSString(BaseUrl() + "origin1"); }

  NSString* FormOrigin() { return SysUTF8ToNSString(BaseUrl() + "origin2"); }

  // Returns fill data for a form with prefilled values. Will leave the fill
  // data empty for the field if its renderer id is 0. Make sure that the names
  // used here correspond to the ones in the HTML content.
  base::DictValue FormFillData(int username_renderer_id,
                               int password_renderer_id) {
    auto fill_data = base::DictValue()
                         .Set("action", base::SysNSStringToUTF8(PageOrigin()))
                         .Set("origin", base::SysNSStringToUTF8(FormOrigin()))
                         .Set("name", "login_form")
                         .Set("renderer_id", 1);

    auto fields = base::ListValue();

    if (username_renderer_id) {
      fields.Append(base::DictValue()
                        .Set("name", "username")
                        .Set("value", "username")
                        .Set("renderer_id", username_renderer_id));
    } else {
      fields.Append(base::DictValue()
                        .Set("name", "")
                        .Set("value", "")
                        .Set("renderer_id", 0));
    }

    if (password_renderer_id) {
      fields.Append(base::DictValue()
                        .Set("name", "password")
                        .Set("value", "password")
                        .Set("renderer_id", password_renderer_id));
    } else {
      fields.Append(base::DictValue()
                        .Set("name", "")
                        .Set("value", "")
                        .Set("renderer_id", 0));
    }

    fill_data.Set("fields", std::move(fields));
    return fill_data;
  }

 protected:
  id ExecuteJavaScript(NSString* script) {
    password_manager::PasswordManagerJavaScriptFeature* feature =
        password_manager::PasswordManagerJavaScriptFeature::GetInstance();
    return web::test::ExecuteJavaScriptForFeatureAndReturnResult(
        web_state(), script, feature);
  }

  // Calls `fillPasswordFormWithGeneratedPassword` and returns the parsed fill
  // result dictionary (`didFillNewPassword`, `didFillConfirmPassword`).
  base::Value FillGeneratedPassword(uint32_t form_id,
                                    uint32_t new_password_id,
                                    uint32_t confirm_password_id,
                                    NSString* password) {
    return ParseGeneratedPasswordFillResult(ExecuteJavaScript([NSString
        stringWithFormat:@"__gCrWeb.getRegisteredApi('passwords')."
                          "getFunction('fillPasswordFormWithGeneratedPassword')"
                          "(%u, %u, %u, '%@')",
                         form_id, new_password_id, confirm_password_id,
                         password]));
  }

  // Returns the current `.value` of the element with `element_id` as an
  // `NSString`.
  NSString* GetInputValue(NSString* element_id) {
    return base::apple::ObjCCast<NSString>(ExecuteJavaScript([NSString
        stringWithFormat:@"document.getElementById('%@').value", element_id]));
  }

  web::WebState* web_state() { return web_state_.get(); }

  // Helper to load a page with specific container styling and target
  // positioning, and returns whether the password field is visible.
  bool IsPasswordFieldVisibleWithContainerStyle(NSString* container_style,
                                                NSString* target_position) {
    NSString* html = [NSString
        stringWithFormat:
            @"<html><body>"
             "  <div id=\"container\" style=\"width:10px; height:10px; "
             "overflow:hidden; %@\">"
             "    <form id=\"login_form\">"
             "      <input id=\"Email\" name=\"Email\" type=\"email\">"
             "      <input id=\"Passwd\" name=\"Passwd\" type=\"password\" "
             "style=\"position:%@; margin-top:50px;\">"
             "    </form>"
             "  </div>"
             "</body></html>",
            container_style, target_position];
    web::test::LoadHtml(html, GURL("https://example.com/login"), web_state());
    if (!SetUpUniqueIDs()) {
      ADD_FAILURE() << "SetUpUniqueIDs failed";
      return false;
    }

    id uniqueIdObj = ExecuteJavaScript(
        @"document.getElementById('Passwd').getAttribute('__gCrUniqueID')");
    if (!uniqueIdObj) {
      ADD_FAILURE() << "Failed to get unique ID for Passwd element";
      return false;
    }
    int uniqueId = [uniqueIdObj intValue];

    id result = ExecuteJavaScript([NSString
        stringWithFormat:@"__gCrWeb.getRegisteredApi('passwords')."
                          "getFunction('scrollAndCheckViewAreaVisible')(%d)",
                         uniqueId]);
    return [result boolValue];
  }

  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<web::JavaScriptFeature> fill_test_feature_;
  web::ScopedTestingWebClient web_client_;
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<web::WebState> web_state_;
};

// IDs used in the Username and Password <input> elements.
NSString* const kEmailInputID = @"Email";
NSString* const kPasswordInputID = @"Passwd";

// Fake username and password used for sign-in.
NSString* const kUsername = @"john.doe@gmail.com";
NSString* const kPassword = @"super!secret";

// Returns an autoreleased string of an HTML form that is similar to the
// Google Accounts sign in form. `email` may be nil if the form does not
// need to be pre-filled with the username. Use `isReadOnly` flag to indicate
// if the email field should be read-only.
NSString* GAIASignInForm(NSString* formAction,
                         NSString* email,
                         BOOL isReadOnly,
                         BOOL isDisabled) {
  return [NSString
      stringWithFormat:
          @"<html><body>"
           "<form novalidate action=\"%@\" "
           "id=\"gaia_loginform\">"
           "  <input name=\"GALX\" type=\"hidden\" value=\"abcdefghij\">"
           "  <input name=\"service\" type=\"hidden\" value=\"mail\">"
           "  <input id=\"%@\" name=\"Email\" type=\"email\" value=\"%@\" %@ "
           "%@>"
           "  <input id=\"%@\" name=\"Passwd\" type=\"password\" "
           "    placeholder=\"Password\">"
           "</form></body></html>",
          formAction, kEmailInputID, email ? email : @"",
          isReadOnly ? @"readonly" : @"", isDisabled ? @"disabled" : @"",
          kPasswordInputID];
}

// Returns an autoreleased string of JSON for a parsed form.
NSString* GAIASignInFormData(NSString* formOrigin, NSString* formName) {
  return
      [NSString stringWithFormat:
                    @"{"
                     "  \"origin\":\"%@\","
                     "  \"name\":\"%@\","
                     "  \"renderer_id\":1,"
                     "  \"fields\":["
                     "    {\"name\":\"%@\", \"value\":\"\", \"renderer_id\":2},"
                     "    {\"name\":\"%@\",\"value\":\"\", \"renderer_id\":3},"
                     "  ]"
                     "}",
                    formOrigin, formName, kEmailInputID, kPasswordInputID];
}

// Tests that an attempt to fill in credentials when the username field is
// read-only succeeds, but by only filling the password while skipping filling
// the username.
TEST_F(PasswordControllerJsTest,
       FillPasswordFormWithPrefilledUsername_SucceedsWhenReadOnly) {
  const std::string origin = "https://accounts.google.com/ServiceLoginAuth";
  NSString* const formOrigin = [NSString stringWithUTF8String:origin.c_str()];
  NSString* const formName = @"gaia_loginform";
  NSString* const username2 = @"jane.doe@gmail.com";
  web::test::LoadHtml(GAIASignInForm(formOrigin, kUsername, /*isReadOnly=*/YES,
                                     /*isDisabled=*/NO),
                      GURL(origin), web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  // Expect the attempt to succeeds where the username is skipped and the
  // password filled.
  auto expected_result =
      base::Value(base::DictValue()
                      .Set("didAttemptFill", base::Value(true))
                      .Set("didFillUsername", base::Value(false))
                      .Set("didFillPassword", base::Value(true)));

  auto result = ParseFormFillResult(ExecuteJavaScript([NSString
      stringWithFormat:@"__gCrWeb.getRegisteredApi('passwords')."
                        "getFunction('fillPasswordForm')(%@, '%@', '%@')",
                       GAIASignInFormData(formOrigin, formName), username2,
                       kPassword]));
  // Expect success but without filling the username field.
  EXPECT_EQ(FillResultForSuccess(/*did_fill_username=*/false,
                                 /*did_fill_password=*/true),
            *result);

  // Verifies that the sign-in form has been filled with username/password.
  NSString* email_js = [NSString
      stringWithFormat:@"document.getElementById('%@').value", kEmailInputID];
  EXPECT_NSEQ(kUsername, ExecuteJavaScript(email_js));

  NSString* password_js =
      [NSString stringWithFormat:@"document.getElementById('%@').value",
                                 kPasswordInputID];
  EXPECT_NSEQ(kPassword, ExecuteJavaScript(password_js));
}

// Loads a page with a password form containing a username value already.
// Checks that an attempt to fill in credentials with a different username
// succeeds, as long as the field is editable.
TEST_F(
    PasswordControllerJsTest,
    FillPasswordFormWithPrefilledUsername_SucceedsByOverridingUsernameWhenEditable) {
  const std::string origin = "https://accounts.google.com/ServiceLoginAuth";
  NSString* const formOrigin = [NSString stringWithUTF8String:origin.c_str()];
  NSString* const formName = @"gaia_loginform";
  NSString* const username2 = @"jane.doe@gmail.com";
  web::test::LoadHtml(GAIASignInForm(formOrigin, kUsername, /*isReadOnly=*/NO,
                                     /*isDisabled=*/NO),
                      GURL(origin), web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  auto result = ParseFormFillResult(ExecuteJavaScript([NSString
      stringWithFormat:@"__gCrWeb.getRegisteredApi('passwords')."
                        "getFunction('fillPasswordForm')(%@, '%@', '%@')",
                       GAIASignInFormData(formOrigin, formName), username2,
                       kPassword]));
  // Expect success with both fields filled.
  EXPECT_EQ(FillResultForSuccess(/*did_fill_username=*/true,
                                 /*did_fill_password=*/true),
            *result);

  // Verifies that the sign-in form has been filled with the new username
  // and password.

  NSString* email_js = [NSString
      stringWithFormat:@"document.getElementById('%@').value", kEmailInputID];
  EXPECT_NSEQ(username2, ExecuteJavaScript(email_js));

  NSString* password_js =
      [NSString stringWithFormat:@"document.getElementById('%@').value",
                                 kPasswordInputID];
  EXPECT_NSEQ(kPassword, ExecuteJavaScript(password_js));
}

// Loads a page with a password form containing a disabled input with username
// value already. Checks that an attempt to fill in credentials succeeds, and
// the password is filled while the skipping filling the username.
TEST_F(
    PasswordControllerJsTest,
    FillPasswordFormWithPrefilledUsername_SucceedsWhenUsernameMatchesAndIsDisabled) {
  const std::string origin = "https://accounts.google.com/ServiceLoginAuth";
  NSString* const formOrigin = [NSString stringWithUTF8String:origin.c_str()];
  NSString* const formName = @"gaia_loginform";
  NSString* const username2 = @"jane.doe@gmail.com";
  web::test::LoadHtml(GAIASignInForm(formOrigin, kUsername, /*isReadOnly=*/NO,
                                     /*isDisabled=*/YES),
                      GURL(origin), web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  auto result = ParseFormFillResult(ExecuteJavaScript([NSString
      stringWithFormat:@"__gCrWeb.getRegisteredApi('passwords')."
                        "getFunction('fillPasswordForm')(%@, '%@', '%@')",
                       GAIASignInFormData(formOrigin, formName), username2,
                       kPassword]));
  // Expect success without filling the username field.
  EXPECT_EQ(FillResultForSuccess(/*did_fill_username=*/false,
                                 /*did_fill_password=*/true),
            *result);

  // Verifies that the sign-in form has been filled with password and username
  // value remained the same.
  NSString* email_js = [NSString
      stringWithFormat:@"document.getElementById('%@').value", kEmailInputID];
  EXPECT_NSEQ(kUsername, ExecuteJavaScript(email_js));

  NSString* password_js =
      [NSString stringWithFormat:@"document.getElementById('%@').value",
                                 kPasswordInputID];
  EXPECT_NSEQ(kPassword, ExecuteJavaScript(password_js));
}

// Check that one password form is identified and serialized correctly.
TEST_F(PasswordControllerJsTest, GetPasswordForms_SingleFrameAndSingleForm) {
  const std::string kLoginDomain = "http://example.com";
  const std::string kLoginFormPath = "/loginform";
  const std::string kLoginFormQuery = "?param=42";
  const std::string kActionPath = "/generic_submit";

  NSString* html = base::SysUTF8ToNSString(
      base::StrCat({"<html><body><form action='", kActionPath, "'",
                    "  method='post' name='login_form'>",
                    "  Name: <input type='text' name='username'>"
                    "  Password: <input type='password' name='password'>"
                    "  <input type='submit' value='Submit'>"
                    "</form></body></html>"}));
  web::test::LoadHtml(
      html, GURL(base::StrCat({kLoginDomain, kLoginFormPath, kLoginFormQuery})),
      web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  auto expected_form =
      base::DictValue()
          .Set("name", "login_form")
          .Set("origin", base::StrCat({kLoginDomain, kLoginFormPath}))
          .Set("action", base::StrCat({kLoginDomain, kActionPath}))
          .Set("name_attribute", "login_form")
          .Set("id_attribute", "")
          .Set("renderer_id", "1")
          .Set("host_frame", GetMainWebFrame()->GetFrameId());
  base::DictValue expected_username_field =
      ParsedField(/*renderer_id=*/"2", /*contole_type=*/"text",
                  /*identifier=*/"username", /*value=*/"",
                  /*label=*/"Name:", /*name=*/"username");
  base::DictValue expected_password_field = ParsedField(
      /*renderer_id=*/"3", /*contole_type=*/"password",
      /*identifier=*/"password", /*value=*/"",
      /*label=*/"Password:", /*name=*/"password");
  auto expected_fields = base::ListValue()
                             .Append(std::move(expected_username_field))
                             .Append(std::move(expected_password_field));
  expected_form.Set("fields", std::move(expected_fields));
  base::ListValue expected_results =
      base::ListValue().Append(std::move(expected_form));

  std::unique_ptr<base::Value> results =
      autofill::ParseJson(FindPasswordFormsInFrame(GetMainWebFrame()));
  ASSERT_TRUE(results);

  EXPECT_EQ(expected_results, *results);
}

// Check that one password form is identified and serialized correctly, when it
// is inside an iframe that inherits the origin from the parent frame.
TEST_F(PasswordControllerJsTest, GetPasswordForms_SingleFormInIframe) {
  const std::string kLoginDomain = "http://example.com";
  const std::string kLoginFormPath = "/loginform";
  const std::string kLoginFormQuery = "?param=42";
  const std::string kActionPath = "/generic_submit";

  NSString* html = base::SysUTF8ToNSString(
      base::StrCat({"<html><iframe srcdoc=\"<body><form action='", kActionPath,
                    "'", "  method='post' name='login_form'>",
                    "  Name: <input type='text' name='username'>"
                    "  Password: <input type='password' name='password'>"
                    "  <input type='submit' value='Submit'>"
                    "</form></body>\"></iframe></html>"}));
  web::test::LoadHtml(
      html, GURL(base::StrCat({kLoginDomain, kLoginFormPath, kLoginFormQuery})),
      web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  std::set<web::WebFrame*> all_frames =
      password_manager::PasswordManagerJavaScriptFeature::GetInstance()
          ->GetWebFramesManager(web_state())
          ->GetAllWebFrames();
  auto it = std::ranges::find_if(
      all_frames, [](web::WebFrame* frame) { return !frame->IsMainFrame(); });
  ASSERT_TRUE(it != all_frames.end());
  web::WebFrame* iframe = *it;

  auto expected_form =
      base::DictValue()
          .Set("name", "login_form")
          // The iframe has no own URL and no access to the path of the parent
          // frame.
          .Set("origin", kLoginDomain)
          .Set("action", base::StrCat({kLoginDomain, kActionPath}))
          .Set("name_attribute", "login_form")
          .Set("id_attribute", "")
          .Set("renderer_id", "1")
          .Set("host_frame", iframe->GetFrameId());
  base::DictValue expected_username_field =
      ParsedField(/*renderer_id=*/"2", /*contole_type=*/"text",
                  /*identifier=*/"username", /*value=*/"",
                  /*label=*/"Name:", /*name=*/"username");
  base::DictValue expected_password_field = ParsedField(
      /*renderer_id=*/"3", /*contole_type=*/"password",
      /*identifier=*/"password", /*value=*/"",
      /*label=*/"Password:", /*name=*/"password");
  auto expected_fields = base::ListValue()
                             .Append(std::move(expected_username_field))
                             .Append(std::move(expected_password_field));
  expected_form.Set("fields", std::move(expected_fields));
  base::ListValue expected_results =
      base::ListValue().Append(std::move(expected_form));

  std::unique_ptr<base::Value> results =
      autofill::ParseJson(FindPasswordFormsInFrame(iframe));
  ASSERT_TRUE(results);

  EXPECT_EQ(expected_results, *results);
}

// Check that multiple password forms are identified and parsed & serialized
// correctly.
TEST_F(PasswordControllerJsTest, GetPasswordForms_SingleFrameAndMultipleForms) {
  web::test::LoadHtml(@"<html><body>"
                       "<form action='/generic_submit1' name='login_form1'>"
                       "  Name: <input type='text' name='username'>"
                       "  Password: <input type='password' name='password'>"
                       "  <input type='submit' value='Submit'>"
                       "</form>"
                       "<form action='/generic_submit2' name='login_form2'>"
                       "  Name: <input type='text' name='username2'>"
                       "  Password: <input type='password' name='password2'>"
                       "  <input type='submit' value='Submit'>"
                       "</form>"
                       "</body></html>",
                      web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  // Build expected parsed forms results.
  base::ListValue expected_results = base::ListValue();
  // Set expected form 1.
  {
    auto expected_form =
        base::DictValue()
            .Set("name", "login_form1")
            .Set("origin", BaseUrl())
            .Set("action", base::StrCat({BaseUrl(), "generic_submit1"}))
            .Set("name_attribute", "login_form1")
            .Set("id_attribute", "")
            .Set("renderer_id", "1")
            .Set("host_frame", GetMainWebFrame()->GetFrameId());

    base::DictValue expected_username_field =
        ParsedField(/*renderer_id=*/"2", /*contole_type=*/"text",
                    /*identifier=*/"username", /*value=*/"",
                    /*label=*/"Name:", /*name=*/"username");
    base::DictValue expected_password_field = ParsedField(
        /*renderer_id=*/"3", /*contole_type=*/"password",
        /*identifier=*/"password", /*value=*/"",
        /*label=*/"Password:", /*name=*/"password");
    auto expected_fields = base::ListValue()
                               .Append(std::move(expected_username_field))
                               .Append(std::move(expected_password_field));
    expected_form.Set("fields", std::move(expected_fields));

    expected_results.Append(std::move(expected_form));
  }
  // Set expected form 2.
  {
    auto expected_form =
        base::DictValue()
            .Set("name", "login_form2")
            .Set("origin", BaseUrl())
            .Set("action", base::StrCat({BaseUrl(), "generic_submit2"}))
            .Set("name_attribute", "login_form2")
            .Set("id_attribute", "")
            .Set("renderer_id", "4")
            .Set("host_frame", GetMainWebFrame()->GetFrameId());
    base::DictValue expected_username_field =
        ParsedField(/*renderer_id=*/"5", /*contole_type=*/"text",
                    /*identifier=*/"username2", /*value=*/"",
                    /*label=*/"Name:", /*name=*/"username2");
    base::DictValue expected_password_field = ParsedField(
        /*renderer_id=*/"6", /*contole_type=*/"password",
        /*identifier=*/"password2", /*value=*/"",
        /*label=*/"Password:", /*name=*/"password2");
    auto expected_fields = base::ListValue()
                               .Append(std::move(expected_username_field))
                               .Append(std::move(expected_password_field));
    expected_form.Set("fields", std::move(expected_fields));

    expected_results.Append(std::move(expected_form));
  }

  std::unique_ptr<base::Value> results =
      autofill::ParseJson(FindPasswordFormsInFrame(GetMainWebFrame()));
  ASSERT_TRUE(results);

  EXPECT_EQ(expected_results, *results);
}

// Test serializing of password forms by directly calling the javascript code.
TEST_F(PasswordControllerJsTest, GetPasswordForms_DirectJsCall) {
  web::test::LoadHtml(@"<html><body>"
                       "<form name='login_form' action='/generic_submit'>"
                       "  Name: <input type='text' name='username'>"
                       "  Password: <input type='password' name='password'>"
                       "  <input type='submit' value='Submit'>"
                       "</form>"
                       "</body></html>",
                      web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  auto expected_form =
      base::DictValue()
          .Set("name", "login_form")
          .Set("origin", BaseUrl())
          .Set("action", base::StrCat({BaseUrl(), "generic_submit"}))
          .Set("name_attribute", "login_form")
          .Set("id_attribute", "")
          .Set("renderer_id", "1")
          .Set("host_frame", GetMainWebFrame()->GetFrameId())
          .Set("fields", base::ListValue());

  base::DictValue expected_username_field =
      ParsedField(/*renderer_id=*/"2", /*contole_type=*/"text",
                  /*identifier=*/"username", /*value=*/"",
                  /*label=*/"Name:", /*name=*/"username");
  base::DictValue expected_password_field = ParsedField(
      /*renderer_id=*/"3", /*contole_type=*/"password",
      /*identifier=*/"password", /*value=*/"",
      /*label=*/"Password:", /*name=*/"password");
  auto expected_fields = base::ListValue()
                             .Append(std::move(expected_username_field))
                             .Append(std::move(expected_password_field));
  expected_form.Set("fields", std::move(expected_fields));

  NSString* parameter = @"window.document.getElementsByTagName('form')[0]";

  std::unique_ptr<base::Value> results =
      autofill::ParseJson(ExecuteJavaScript([NSString
          stringWithFormat:@"__gCrWeb.getRegisteredApi('fill_test_api')."
                           @"getFunction('stringify')("
                           @"__gCrWeb.getRegisteredApi('passwords')."
                           @"getFunction('getPasswordFormData')(%@, window))",
                           parameter]));
  ASSERT_TRUE(results);

  EXPECT_EQ(expected_form, *results);
}

// Check that if a form action is not set then the action is parsed to the
// current url.
TEST_F(PasswordControllerJsTest, GetPasswordForms_FormActionIsNotSet) {
  web::test::LoadHtml(@"<html><body>"
                       "<form name='login_form'>"
                       "  Name: <input type='text' name='username'>"
                       "  Password: <input type='password' name='password'>"
                       "  <input type='submit' value='Submit'>"
                       "</form>"
                       "</body></html>",
                      web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  auto expected_form = base::DictValue()
                           .Set("name", "login_form")
                           .Set("origin", BaseUrl())
                           .Set("action", BaseUrl())
                           .Set("name_attribute", "login_form")
                           .Set("id_attribute", "")
                           .Set("renderer_id", "1")
                           .Set("host_frame", GetMainWebFrame()->GetFrameId());
  base::DictValue expected_username_field =
      ParsedField(/*renderer_id=*/"2", /*contole_type=*/"text",
                  /*identifier=*/"username", /*value=*/"",
                  /*label=*/"Name:", /*name=*/"username");
  base::DictValue expected_password_field = ParsedField(
      /*renderer_id=*/"3", /*contole_type=*/"password",
      /*identifier=*/"password", /*value=*/"",
      /*label=*/"Password:", /*name=*/"password");
  auto expected_fields = base::ListValue()
                             .Append(std::move(expected_username_field))
                             .Append(std::move(expected_password_field));
  expected_form.Set("fields", std::move(expected_fields));
  base::ListValue expected_results =
      base::ListValue().Append(std::move(expected_form));

  std::unique_ptr<base::Value> results =
      autofill::ParseJson(FindPasswordFormsInFrame(GetMainWebFrame()));
  ASSERT_TRUE(results);

  EXPECT_EQ(expected_results, *results);
}

// Check that a single username form can be extracted when its input has a
// "username" autocomplete value.
TEST_F(PasswordControllerJsTest,
       GetPasswordForms_UsernameField_WithUsernameAutocompleteAttribute) {
  web::test::LoadHtml(@"<html><body>"
                       "<form name='login_form' action='/generic_submit'>"
                       "  Name: <input type='text' name='username' "
                       "autocomplete='username'>"
                       "</form>"
                       "</body></html>",
                      web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  auto expected_form =
      base::DictValue()
          .Set("name", "login_form")
          .Set("origin", BaseUrl())
          .Set("action", base::StrCat({BaseUrl(), "generic_submit"}))
          .Set("name_attribute", "login_form")
          .Set("id_attribute", "")
          .Set("renderer_id", "1")
          .Set("host_frame", GetMainWebFrame()->GetFrameId());
  base::DictValue expected_username_field =
      ParsedField(/*renderer_id=*/"2", /*contole_type=*/"text",
                  /*identifier=*/"username", /*value=*/"",
                  /*label=*/"Name:", /*name=*/"username");
  // Set the autocomplete_attribute key here which is only set if there is an
  // autocomplete attribute in the input field.
  expected_username_field.Set("autocomplete_attribute", "username");
  auto expected_fields =
      base::ListValue().Append(std::move(expected_username_field));
  expected_form.Set("fields", std::move(expected_fields));
  base::ListValue expected_results =
      base::ListValue().Append(std::move(expected_form));

  std::unique_ptr<base::Value> results =
      autofill::ParseJson(FindPasswordFormsInFrame(GetMainWebFrame()));
  ASSERT_TRUE(results);

  EXPECT_EQ(expected_results, *results);
}

// Check that the form can be extracted when one of its input has a "webauthn"
// autocomplete value.
TEST_F(PasswordControllerJsTest,
       GetPasswordForms_UsernameField_WithWebauthnAutocompleteAttribute) {
  web::test::LoadHtml(@"<html><body>"
                       "<form name='login_form' action='/generic_submit'>"
                       "  Name: <input type='text' name='username' "
                       "autocomplete='webauthn'>"
                       "</form>"
                       "</body></html>",
                      web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  auto expected_form =
      base::DictValue()
          .Set("name", "login_form")
          .Set("origin", BaseUrl())
          .Set("action", base::StrCat({BaseUrl(), "generic_submit"}))
          .Set("name_attribute", "login_form")
          .Set("id_attribute", "")
          .Set("renderer_id", "1")
          .Set("host_frame", GetMainWebFrame()->GetFrameId());
  base::DictValue expected_username_field =
      ParsedField(/*renderer_id=*/"2", /*contole_type=*/"text",
                  /*identifier=*/"username", /*value=*/"",
                  /*label=*/"Name:", /*name=*/"username");
  // Set the autocomplete_attribute field here which is only set if there is
  // an autocomplete attribute in the field.
  expected_username_field.Set("autocomplete_attribute", "webauthn");
  auto expected_fields =
      base::ListValue().Append(std::move(expected_username_field));
  expected_form.Set("fields", std::move(expected_fields));
  base::ListValue expected_results =
      base::ListValue().Append(std::move(expected_form));

  std::unique_ptr<base::Value> results =
      autofill::ParseJson(FindPasswordFormsInFrame(GetMainWebFrame()));
  ASSERT_TRUE(results);

  EXPECT_EQ(expected_results, *results);
}

// Check that a form that isn't identified as a password form is rejected.
TEST_F(PasswordControllerJsTest,
       GetPasswordForms_UsernameField_NonPwdFormRejected) {
  web::test::LoadHtml(@"<html><body>"
                       "<form name='np' id='np1' action='/generic_submit'>"
                       "  Name: <input type='text' name='name' "
                       "autocomplete='address'>"
                       "</form>"
                       "</body></html>",
                      web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  std::string mainFrameID = GetMainWebFrame()->GetFrameId();
  NSString* expected_result = [NSString stringWithFormat:@"[]"];

  std::unique_ptr<base::Value> expected_result_json =
      autofill::ParseJson(expected_result);
  ASSERT_TRUE(expected_result);

  std::unique_ptr<base::Value> result_json =
      autofill::ParseJson(FindPasswordFormsInFrame(GetMainWebFrame()));
  ASSERT_TRUE(result_json);

  EXPECT_EQ(*expected_result_json, *result_json);
}

// Check that a form is filled if url of a page and url in form fill data are
// different only in paths.
TEST_F(PasswordControllerJsTest, OriginsAreDifferentInPaths) {
  web::test::LoadHtml(
      @"<html><body>"
       "<form name='login_form' action='action1'>"
       "  Name: <input type='text' name='name' id='name'>"
       "  Password: <input type='password' name='password' id='password'>"
       "  <input type='submit' value='Submit'>"
       "</form>"
       "</body></html>",
      web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  NSString* form_fill_data = SerializeDictValueToNSString(
      FormFillData(/*username_renderer_id=*/2, /*password_renderer_id=*/3));
  auto result = ParseFormFillResult(ExecuteJavaScript([NSString
      stringWithFormat:@"__gCrWeb.getRegisteredApi('passwords')."
                        "getFunction('fillPasswordForm')(%@, '%@', '%@')",
                       form_fill_data, kUsername, kPassword]));
  // Expect success with both fields filled.
  EXPECT_EQ(FillResultForSuccess(/*did_fill_username=*/true,
                                 /*did_fill_password=*/true),
            *result);

  // Verifies that the sign-in form has been filled with username/password.
  EXPECT_NSEQ(kUsername,
              ExecuteJavaScript(@"document.getElementById('name').value"));
  EXPECT_NSEQ(kPassword,
              ExecuteJavaScript(@"document.getElementById('password').value"));
}

// Check that when instructed to fill a form named "bar", a form named "foo"
// is not filled with generated password.
TEST_F(PasswordControllerJsTest,
       FillPasswordFormWithGeneratedPassword_FailsWhenFormNotFound) {
  web::test::LoadHtml(@"<html>"
                       "  <body>"
                       "    <form name=\"foo\">"
                       "      <input type=\"password\" id=\"ps1\" name=\"ps\">"
                       "    </form>"
                       "  </body"
                       "</html>",
                      web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  uint32_t formIdentifier = 404;
  uint32_t newPasswordIdentifier = 2;
  EXPECT_EQ(GeneratedPasswordFillResult(/*did_fill_new_password=*/false,
                                        /*did_fill_confirm_password=*/false),
            FillGeneratedPassword(formIdentifier, newPasswordIdentifier, 0,
                                  kPassword));
}

// Check that filling a form without password fields fails.
TEST_F(PasswordControllerJsTest,
       FillPasswordFormWithGeneratedPassword_FailsWhenNoPasswordFields) {
  web::test::LoadHtml(@"<html>"
                       "  <body>"
                       "    <form name=\"foo\">"
                       "      <input type=\"text\" name=\"user\">"
                       "      <input type=\"submit\" name=\"go\">"
                       "    </form>"
                       "  </body"
                       "</html>",
                      web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  uint32_t formIdentifier = 1;
  uint32_t const newPasswordIdentifier = 4;
  uint32_t const confirmPasswordIdentifier = 5;
  EXPECT_EQ(GeneratedPasswordFillResult(/*did_fill_new_password=*/false,
                                        /*did_fill_confirm_password=*/false),
            FillGeneratedPassword(formIdentifier, newPasswordIdentifier,
                                  confirmPasswordIdentifier, kPassword));
}

// Check that a matching and complete password form is successfully filled
// with the generated password.
TEST_F(PasswordControllerJsTest,
       FillPasswordFormWithGeneratedPassword_SucceedsWhenFieldsFilled) {
  web::test::LoadHtml(@"<html>"
                       "  <body>"
                       "    <form name=\"foo\">"
                       "      <input type=\"text\" id=\"user\" name=\"user\">"
                       "      <input type=\"password\" id=\"ps1\" name=\"ps1\">"
                       "      <input type=\"password\" id=\"ps2\" name=\"ps2\">"
                       "      <input type=\"submit\" name=\"go\">"
                       "    </form>"
                       "  </body"
                       "</html>",
                      web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  uint32_t formIdentifier = 1;
  uint32_t const newPasswordIdentifier = 3;
  uint32_t const confirmPasswordIdentifier = 4;
  EXPECT_EQ(GeneratedPasswordFillResult(/*did_fill_new_password=*/true,
                                        /*did_fill_confirm_password=*/true),
            FillGeneratedPassword(formIdentifier, newPasswordIdentifier,
                                  confirmPasswordIdentifier, kPassword));
  EXPECT_NSEQ(
      @YES,
      ExecuteJavaScript([NSString
          stringWithFormat:@"document.getElementById('ps1').value == '%@'",
                           kPassword]));
  EXPECT_NSEQ(
      @YES,
      ExecuteJavaScript([NSString
          stringWithFormat:@"document.getElementById('ps2').value == '%@'",
                           kPassword]));
  EXPECT_NSEQ(
      @NO,
      ExecuteJavaScript([NSString
          stringWithFormat:@"document.getElementById('user').value == '%@'",
                           kPassword]));
}

// Check that a matching and complete password field is successfully filled
// with the generated password and that confirm field is untouched.
TEST_F(
    PasswordControllerJsTest,
    FillPasswordFormWithGeneratedPassword_SucceedsWhenOnlyNewPasswordFilled) {
  web::test::LoadHtml(@"<html>"
                       "  <body>"
                       "    <form name=\"foo\">"
                       "      <input type=\"text\" id=\"user\" name=\"user\">"
                       "      <input type=\"password\" id=\"ps1\" name=\"ps1\">"
                       "      <input type=\"password\" id=\"ps2\" name=\"ps2\">"
                       "      <input type=\"submit\" name=\"go\">"
                       "    </form>"
                       "  </body"
                       "</html>",
                      web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  uint32_t formIdentifier = 1;
  uint32_t const newPasswordIdentifier = 3;
  EXPECT_EQ(GeneratedPasswordFillResult(/*did_fill_new_password=*/true,
                                        /*did_fill_confirm_password=*/false),
            FillGeneratedPassword(formIdentifier, newPasswordIdentifier, 0,
                                  kPassword));
  EXPECT_NSEQ(
      @YES,
      ExecuteJavaScript([NSString
          stringWithFormat:@"document.getElementById('ps1').value == '%@'",
                           kPassword]));
  EXPECT_NSEQ(
      @YES,
      ExecuteJavaScript([NSString
          stringWithFormat:@"document.getElementById('ps2').value == '%@'",
                           @""]));
  EXPECT_NSEQ(
      @NO,
      ExecuteJavaScript([NSString
          stringWithFormat:@"document.getElementById('user').value == '%@'",
                           kPassword]));
}

// Check that a matching and complete confirm password field is successfully
// filled with the generated password and that new password field is untouched.
TEST_F(
    PasswordControllerJsTest,
    FillPasswordFormWithGeneratedPassword_FailsWhenOnlyConfirmPasswordFilled) {
  web::test::LoadHtml(@"<html>"
                       "  <body>"
                       "    <form name=\"foo\">"
                       "      <input type=\"text\" id=\"user\" name=\"user\">"
                       "      <input type=\"password\" id=\"ps1\" name=\"ps1\">"
                       "      <input type=\"password\" id=\"ps2\" name=\"ps2\">"
                       "      <input type=\"submit\" name=\"go\">"
                       "    </form>"
                       "  </body"
                       "</html>",
                      web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  uint32_t formIdentifier = 1;
  uint32_t const confirmPasswordIdentifier = 4;
  EXPECT_EQ(GeneratedPasswordFillResult(/*did_fill_new_password=*/false,
                                        /*did_fill_confirm_password=*/false),
            FillGeneratedPassword(formIdentifier, 0, confirmPasswordIdentifier,
                                  kPassword));
  EXPECT_NSEQ(@YES,
              ExecuteJavaScript(@"document.getElementById('ps1').value == ''"));
  EXPECT_NSEQ(@YES,
              ExecuteJavaScript(@"document.getElementById('ps2').value == ''"));
  EXPECT_NSEQ(
      @YES, ExecuteJavaScript(@"document.getElementById('user').value == ''"));
}

// Check that unknown or null identifiers are handled gracefully.
TEST_F(
    PasswordControllerJsTest,
    FillPasswordFormWithGeneratedPassword_SucceedsOnUnknownOrNullIdentifiers) {
  web::test::LoadHtml(@"<html>"
                       "  <body>"
                       "    <form name=\"foo\">"
                       "      <input type=\"text\" id=\"user\" name=\"user\">"
                       "      <input type=\"password\" id=\"ps1\" name=\"ps1\">"
                       "      <input type=\"password\" id=\"ps2\" name=\"ps2\">"
                       "      <input type=\"submit\" name=\"go\">"
                       "    </form>"
                       "  </body"
                       "</html>",
                      web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  uint32_t formIdentifier = 1;
  EXPECT_EQ(GeneratedPasswordFillResult(/*did_fill_new_password=*/false,
                                        /*did_fill_confirm_password=*/false),
            ParseGeneratedPasswordFillResult(ExecuteJavaScript([NSString
                stringWithFormat:
                    @"__gCrWeb.getRegisteredApi('passwords')."
                    @"getFunction('fillPasswordFormWithGeneratedPassword')(%u, "
                    @"'%@', null, '%@')",
                    formIdentifier, @"hello", kPassword])));
  EXPECT_NSEQ(@YES,
              ExecuteJavaScript(@"document.getElementById('ps1').value == ''"));
  EXPECT_NSEQ(@YES,
              ExecuteJavaScript(@"document.getElementById('ps2').value == ''"));
  EXPECT_NSEQ(
      @NO,
      ExecuteJavaScript([NSString
          stringWithFormat:@"document.getElementById('user').value == '%@'",
                           kPassword]));

  // Null new-password identifier fails without modifying any field.
  EXPECT_EQ(GeneratedPasswordFillResult(/*did_fill_new_password=*/false,
                                        /*did_fill_confirm_password=*/false),
            ParseGeneratedPasswordFillResult(ExecuteJavaScript([NSString
                stringWithFormat:
                    @"__gCrWeb.getRegisteredApi('passwords')."
                    @"getFunction('fillPasswordFormWithGeneratedPassword')"
                    @"(%u, null, 4, '%@')",
                    formIdentifier, kPassword])));
  EXPECT_NSEQ(@"", GetInputValue(@"ps1"));
  EXPECT_NSEQ(@"", GetInputValue(@"ps2"));

  // Null confirmation identifier still fills the new-password field.
  EXPECT_EQ(GeneratedPasswordFillResult(/*did_fill_new_password=*/true,
                                        /*did_fill_confirm_password=*/false),
            ParseGeneratedPasswordFillResult(ExecuteJavaScript([NSString
                stringWithFormat:
                    @"__gCrWeb.getRegisteredApi('passwords')."
                    @"getFunction('fillPasswordFormWithGeneratedPassword')"
                    @"(%u, 3, null, '%@')",
                    formIdentifier, kPassword])));
  EXPECT_NSEQ(kPassword, GetInputValue(@"ps1"));
  EXPECT_NSEQ(@"", GetInputValue(@"ps2"));
}

// Check that a matching and complete password form is successfully filled
// with the generated password.
TEST_F(PasswordControllerJsTest,
       FillPasswordFormWithGeneratedPassword_SucceedsOutsideFormTag) {
  web::test::LoadHtml(@"<html>"
                       "  <body>"
                       "    <input type=\"text\" id=\"user\" name=\"user\">"
                       "    <input type=\"password\" id=\"ps1\" name=\"ps1\">"
                       "    <input type=\"password\" id=\"ps2\" name=\"ps2\">"
                       "    <input type=\"submit\" name=\"go\">"
                       "  </body>"
                       "</html>",
                      web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  uint32_t const newPasswordIdentifier = 2;
  uint32_t const confirmPasswordIdentifier = 3;
  EXPECT_EQ(GeneratedPasswordFillResult(/*did_fill_new_password=*/true,
                                        /*did_fill_confirm_password=*/true),
            FillGeneratedPassword(0, newPasswordIdentifier,
                                  confirmPasswordIdentifier, kPassword));
  EXPECT_NSEQ(
      @YES,
      ExecuteJavaScript([NSString
          stringWithFormat:@"document.getElementById('ps1').value == '%@'",
                           kPassword]));
  EXPECT_NSEQ(
      @YES,
      ExecuteJavaScript([NSString
          stringWithFormat:@"document.getElementById('ps2').value == '%@'",
                           kPassword]));
  EXPECT_NSEQ(
      @NO,
      ExecuteJavaScript([NSString
          stringWithFormat:@"document.getElementById('user').value == '%@'",
                           kPassword]));
}

// Tests that filling a generated password rejects non-password, disabled, and
// readonly new-password targets without modifying fields, and skips them when
// targeted as confirmation fields while still filling a valid new-password.
TEST_F(PasswordControllerJsTest,
       FillPasswordFormWithGeneratedPassword_SkipsNonFillableFields) {
  for (NSString* non_fillable in @[
         @"type=\"text\"", @"type=\"password\" disabled",
         @"type=\"password\" readonly"
       ]) {
    SCOPED_TRACE(base::SysNSStringToUTF8(non_fillable));
    web::test::LoadHtml(
        [NSString stringWithFormat:
                      @"<html><body><form name=\"foo\">"
                       "  <input %@ id=\"f1\" name=\"f1\">"
                       "  <input type=\"password\" id=\"f2\" name=\"f2\">"
                       "</form></body></html>",
                      non_fillable],
        web_state());
    ASSERT_TRUE(SetUpUniqueIDs());

    // Non-fillable new-password field fails without filling confirmation.
    EXPECT_EQ(GeneratedPasswordFillResult(/*did_fill_new_password=*/false,
                                          /*did_fill_confirm_password=*/false),
              FillGeneratedPassword(1, 2, 3, kPassword));
    EXPECT_NSEQ(@"", GetInputValue(@"f1"));
    EXPECT_NSEQ(@"", GetInputValue(@"f2"));

    // Non-fillable confirmation field is skipped while new-password is filled.
    EXPECT_EQ(GeneratedPasswordFillResult(/*did_fill_new_password=*/true,
                                          /*did_fill_confirm_password=*/false),
              FillGeneratedPassword(1, 3, 2, kPassword));
    EXPECT_NSEQ(kPassword, GetInputValue(@"f2"));
    EXPECT_NSEQ(@"", GetInputValue(@"f1"));
  }
}

// Tests that an editable `type="text"` field whose value already matches the
// edited password reports `didFillNewPassword: true` and syncs an editable
// password confirmation field, while skipping non-password confirmation fields
// and rejecting overwrites or empty/non-editable/non-text fields.
TEST_F(
    PasswordControllerJsTest,
    FillPasswordFormWithGeneratedPassword_AllowsEditedRevealedPasswordField) {
  web::test::LoadHtml(@"<html><body><form name=\"foo\">"
                       "  <input type=\"text\" id=\"ps1\" name=\"ps1\" "
                       "value=\"edited_password\">"
                       "  <input type=\"password\" id=\"ps2\" name=\"ps2\">"
                       "</form></body></html>",
                      web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  // Matching revealed `ps1` succeeds and syncs editable `ps2`.
  EXPECT_EQ(GeneratedPasswordFillResult(/*did_fill_new_password=*/true,
                                        /*did_fill_confirm_password=*/true),
            FillGeneratedPassword(1, 2, 3, @"edited_password"));
  EXPECT_NSEQ(@"edited_password", GetInputValue(@"ps2"));

  // Overwriting `ps1` with a different value fails without modifying `ps2`.
  EXPECT_EQ(GeneratedPasswordFillResult(/*did_fill_new_password=*/false,
                                        /*did_fill_confirm_password=*/false),
            FillGeneratedPassword(1, 2, 3, @"different_password"));
  EXPECT_NSEQ(@"edited_password", GetInputValue(@"ps1"));
  EXPECT_NSEQ(@"edited_password", GetInputValue(@"ps2"));

  // Rejected `ps1` states fail even when the value already matches.
  struct RejectedState {
    NSString* setup_js;
    NSString* password;
  };
  const RejectedState kRejectedStates[] = {
      {@"p.readOnly = true;", @"edited_password"},
      {@"p.readOnly = false; p.disabled = true;", @"edited_password"},
      {@"p.disabled = false; p.type = 'hidden';", @"edited_password"},
      {@"p.type = 'text'; p.value = '';", @""},
  };
  for (const RejectedState& state : kRejectedStates) {
    SCOPED_TRACE(base::SysNSStringToUTF8(state.setup_js));
    ExecuteJavaScript([NSString
        stringWithFormat:@"{ const p = document.getElementById('ps1'); %@ }",
                         state.setup_js]);
    EXPECT_EQ(GeneratedPasswordFillResult(/*did_fill_new_password=*/false,
                                          /*did_fill_confirm_password=*/false),
              FillGeneratedPassword(1, 2, 3, state.password));
  }

  // When `ps2` is also `type="text"`, matching `ps1` still reports
  // `didFillNewPassword: true` while skipping `ps2`.
  ExecuteJavaScript(@"document.getElementById('ps1').value = 'edited_again';"
                     "document.getElementById('ps2').type = 'text';");
  EXPECT_EQ(GeneratedPasswordFillResult(/*did_fill_new_password=*/true,
                                        /*did_fill_confirm_password=*/false),
            FillGeneratedPassword(1, 2, 3, @"edited_again"));
  EXPECT_NSEQ(@"edited_password", GetInputValue(@"ps2"));
}

// Check that a form with only a password field (i.e. w/o username) is filled.
TEST_F(PasswordControllerJsTest, FillPasswordField_Alone) {
  web::test::LoadHtml(
      @"<html><body>"
       "<form name='login_form' action='action1'>"
       "  Password: <input type='password' name='password' id='password'>"
       "</form>"
       "</body></html>",
      web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  // Expect the attempt to succeeds where only the password is filled.
  NSString* form_fill_data = SerializeDictValueToNSString(
      FormFillData(/*username_renderer_id=*/0, /*password_renderer_id=*/2));
  auto result = ParseFormFillResult(ExecuteJavaScript([NSString
      stringWithFormat:@"__gCrWeb.getRegisteredApi('passwords')."
                        "getFunction('fillPasswordForm')(%@, '', '%@')",
                       form_fill_data, kPassword]));
  // Expect success without filling the username field.
  EXPECT_EQ(FillResultForSuccess(/*did_fill_username=*/false,
                                 /*did_fill_password=*/true),
            *result);

  // Verifies that the sign-in form has been filled with `kPassword`.
  EXPECT_NSEQ(kPassword,
              ExecuteJavaScript(@"document.getElementById('password').value"));
}

// Check that no fill attempt is made if the password input field is disabled.
TEST_F(PasswordControllerJsTest, FillPasswordField_InputDisabled) {
  web::test::LoadHtml(@"<html><body>"
                       "<form name='login_form' action='action1'>"
                       "  Password: <input type='password' name='password' "
                       "id='password' disabled>"
                       "</form>"
                       "</body></html>",
                      web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  NSString* form_fill_data = SerializeDictValueToNSString(
      FormFillData(/*username_renderer_id=*/0, /*password_renderer_id=*/2));
  auto result = ParseFormFillResult(ExecuteJavaScript([NSString
      stringWithFormat:@"__gCrWeb.getRegisteredApi('passwords')."
                        "getFunction('fillPasswordForm')(%@, '', '%@')",
                       form_fill_data, kPassword]));
  // Expect fill to fail.
  EXPECT_EQ(FillResultForFailure(), *result);

  // Verifies that the password field isn't filled.
  EXPECT_NSEQ(@"",
              ExecuteJavaScript(@"document.getElementById('password').value"));
}

// Check that no fill attempt is made if the password input field isn't of
// password type.
TEST_F(PasswordControllerJsTest, FillPasswordField_NotPasswordInput) {
  web::test::LoadHtml(
      @"<html><body>"
       "<form name='login_form' action='action1'>"
       "  Password: <input type='text' name='password' id='password'>"
       "</form>"
       "</body></html>",
      web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  NSString* form_fill_data = SerializeDictValueToNSString(
      FormFillData(/*username_renderer_id=*/0, /*password_renderer_id=*/2));
  auto result = ParseFormFillResult(ExecuteJavaScript([NSString
      stringWithFormat:@"__gCrWeb.getRegisteredApi('passwords')."
                        "getFunction('fillPasswordForm')(%@, '', '%@')",
                       form_fill_data, kPassword]));
  // Expect fill to fail.
  EXPECT_EQ(FillResultForFailure(), *result);

  // Verifies that the password field isn't filled.
  EXPECT_NSEQ(@"",
              ExecuteJavaScript(@"document.getElementById('password').value"));
}

// Check that no fill attempt is made if the password field ID doesn't match.
TEST_F(PasswordControllerJsTest, FillPasswordField_NoMatchForID) {
  web::test::LoadHtml(@"<html><body>"
                       "<form name='login_form' action='action1'>"
                       "  Password: "
                       "<input type='password' name='password' id='password'>"
                       "</form>"
                       "</body></html>",
                      web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  NSString* form_fill_data = SerializeDictValueToNSString(
      FormFillData(/*username_renderer_id=*/0, /*password_renderer_id=*/3));
  auto result = ParseFormFillResult(ExecuteJavaScript([NSString
      stringWithFormat:@"__gCrWeb.getRegisteredApi('passwords')."
                        "getFunction('fillPasswordForm')(%@, '', '%@')",
                       form_fill_data, kPassword]));
  // Expect fill to fail.
  EXPECT_EQ(FillResultForFailure(), *result);

  // Verifies that the password field isn't filled.
  EXPECT_NSEQ(@"",
              ExecuteJavaScript(@"document.getElementById('password').value"));
}

// Check that filling aborts if the username input field isn't of text type.
TEST_F(PasswordControllerJsTest, FillUsernameField_NonText) {
  web::test::LoadHtml(
      @"<html><body>"
       "<form name='login_form' action='action1'>"
       "  Username: <select name='username' id='username'><option "
       "value=on></option></select>"
       "  Password: <input type='password' name='password' id='password'>"
       "</form>"
       "</body></html>",
      web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  NSString* form_fill_data = SerializeDictValueToNSString(
      FormFillData(/*username_renderer_id=*/2, /*password_renderer_id=*/0));
  auto result = ParseFormFillResult(ExecuteJavaScript([NSString
      stringWithFormat:@"__gCrWeb.getRegisteredApi('passwords')."
                        "getFunction('fillPasswordForm')(%@, '%@', '')",
                       form_fill_data, kUsername]));
  EXPECT_EQ(FillResultForFailure(), *result);

  // Verifies that the input value is still the default value for the type.
  EXPECT_NSEQ(@"on",
              ExecuteJavaScript(@"document.getElementById('username').value"));
}

// Check that the username field isn't filled if disabled in a single username
// form.
TEST_F(PasswordControllerJsTest,
       SingleUsername_FillUsernameField_InputDisabled) {
  web::test::LoadHtml(
      @"<html><body>"
       "<form name='login_form' action='action1'>"
       "  Username: <input type='text' name='username' id='username' disabled>"
       "</form>"
       "</body></html>",
      web_state());

  ASSERT_TRUE(SetUpUniqueIDs());

  NSString* form_fill_data = SerializeDictValueToNSString(
      FormFillData(/*username_renderer_id=*/2, /*password_renderer_id=*/0));
  auto result = ParseFormFillResult(ExecuteJavaScript([NSString
      stringWithFormat:@"__gCrWeb.getRegisteredApi('passwords')."
                        "getFunction('fillPasswordForm')(%@, '%@', '')",
                       form_fill_data, kUsername]));
  // Expect fill to succeeds despite no fields being filled.
  EXPECT_EQ(FillResultForSuccess(/*did_fill_username=*/false,
                                 /*did_fill_password=*/false),
            *result);

  // Verifies that the username field was filled.
  EXPECT_NSEQ(@"",
              ExecuteJavaScript(@"document.getElementById('username').value"));
}

// Check that the username field isn't filled if readonly in a single username
// form.
TEST_F(PasswordControllerJsTest, SingleUsername_FillUsernameField_ReadOnly) {
  web::test::LoadHtml(
      @"<html><body>"
       "<form name='login_form' action='action1'>"
       "  Username: <input type='text' name='username' id='username' readonly>"
       "</form>"
       "</body></html>",
      web_state());

  ASSERT_TRUE(SetUpUniqueIDs());

  NSString* form_fill_data = SerializeDictValueToNSString(
      FormFillData(/*username_renderer_id=*/2, /*password_renderer_id=*/0));
  auto result = ParseFormFillResult(ExecuteJavaScript([NSString
      stringWithFormat:@"__gCrWeb.getRegisteredApi('passwords')."
                        "getFunction('fillPasswordForm')(%@, '%@', '')",
                       form_fill_data, kUsername]));
  // Expect fill to succeeds despite no fields being filled.
  EXPECT_EQ(FillResultForSuccess(/*did_fill_username=*/false,
                                 /*did_fill_password=*/false),
            *result);

  // Verifies that the username field was filled.
  EXPECT_NSEQ(@"",
              ExecuteJavaScript(@"document.getElementById('username').value"));
}

// Check that the username can be filled in single username form.
TEST_F(PasswordControllerJsTest, SingleUsername_FillUsernameField) {
  web::test::LoadHtml(
      @"<html><body>"
       "<form name='login_form' action='action1'>"
       "  Username: <input type='text' name='username' id='username'>"
       "</form>"
       "</body></html>",
      web_state());

  ASSERT_TRUE(SetUpUniqueIDs());

  NSString* form_fill_data = SerializeDictValueToNSString(
      FormFillData(/*username_renderer_id=*/2, /*password_renderer_id=*/0));
  auto result = ParseFormFillResult(ExecuteJavaScript([NSString
      stringWithFormat:@"__gCrWeb.getRegisteredApi('passwords')."
                        "getFunction('fillPasswordForm')(%@, '%@', '')",
                       form_fill_data, kUsername]));
  EXPECT_EQ(FillResultForSuccess(/*did_fill_username=*/true,
                                 /*did_fill_password=*/false),
            *result);

  // Verifies that the username field was filled.
  EXPECT_NSEQ(kUsername,
              ExecuteJavaScript(@"document.getElementById('username').value"));
}

// Check that filling is skipped alltogether when the password input to fill is
// missing, and this, even if the username input can be filled. Partial filling
// isn't an option in that case.
TEST_F(PasswordControllerJsTest, FillUsernameAndPassword_MissingPasswordInput) {
  web::test::LoadHtml(
      @"<html><body>"
       "<form name='login_form' action='action1'>"
       "  Username: <input type='text' name='username' id='username'>"
       "</form>"
       "</body></html>",
      web_state());

  ASSERT_TRUE(SetUpUniqueIDs());

  NSString* form_fill_data = SerializeDictValueToNSString(
      FormFillData(/*username_renderer_id=*/2, /*password_renderer_id=*/3));
  auto result = ParseFormFillResult(ExecuteJavaScript([NSString
      stringWithFormat:@"__gCrWeb.getRegisteredApi('passwords')."
                        "getFunction('fillPasswordForm')(%@, '%@', '%@')",
                       form_fill_data, kUsername, kPassword]));
  EXPECT_EQ(FillResultForFailure(), *result);

  // Verifies that the username fields wasn't filled.
  EXPECT_NSEQ(@"",
              ExecuteJavaScript(@"document.getElementById('username').value"));
}

// Check that filling is skipped alltogether when the username input to fill is
// missing, and this, even if the password input can be filled. Partial filling
// isn't an option in that case.
TEST_F(PasswordControllerJsTest, FillUsernameAndPassword_MissingUsernameInput) {
  web::test::LoadHtml(
      @"<html><body>"
       "<form name='login_form' action='action1'>"
       "  Password: <input type='password' name='password' id='password'>"
       "</form>"
       "</body></html>",
      web_state());

  ASSERT_TRUE(SetUpUniqueIDs());

  NSString* form_fill_data = SerializeDictValueToNSString(
      FormFillData(/*username_renderer_id=*/3, /*password_renderer_id=*/2));
  auto result = ParseFormFillResult(ExecuteJavaScript([NSString
      stringWithFormat:@"__gCrWeb.getRegisteredApi('passwords')."
                        "getFunction('fillPasswordForm')(%@, '%@', '%@')",
                       form_fill_data, kUsername, kPassword]));
  EXPECT_EQ(FillResultForFailure(), *result);

  // Verifies that the password field wasn't filled.
  EXPECT_NSEQ(@"",
              ExecuteJavaScript(@"document.getElementById('password').value"));
}

// Test fixture parameterized on whether `kAutofillOptimizationFormSearchIos`
// is enabled.
class PasswordControllerJsFormSearchTest
    : public PasswordControllerJsTest,
      public testing::WithParamInterface<bool> {
 protected:
  PasswordControllerJsFormSearchTest() {
    feature_list_.InitWithFeatureState(
        autofill::features::kAutofillOptimizationFormSearchIos, GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Check that password form outside the <form> tag is extracted correctly.
TEST_P(PasswordControllerJsFormSearchTest, ExtractFormOutsideTheFormTag) {
  constexpr char kLoginUrl[] = "http://example.com/loginform";
  web::test::LoadHtml(@"<html><body>"
                       "  Name: <input type='text' name='username'>"
                       "  Password: <input type='password' name='password'>"
                       "  <input type='submit' value='Submit'>"
                       "</body></html>",
                      GURL(kLoginUrl), web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  const bool use_renderer_id_identifiers = GetParam();
  auto expected_form = base::DictValue()
                           .Set("name", "")
                           .Set("origin", kLoginUrl)
                           .Set("action", "");
  base::DictValue expected_username_field = ParsedField(
      /*renderer_id=*/"1", /*control_type=*/"text",
      /*identifier=*/
      use_renderer_id_identifiers ? "gChrome~field~rid~1"
                                  : "gChrome~field~~INPUT~0",
      /*value=*/"", /*label=*/"Name:", /*name=*/"username");
  base::DictValue expected_password_field = ParsedField(
      /*renderer_id=*/"2", /*control_type=*/"password",
      /*identifier=*/
      use_renderer_id_identifiers ? "gChrome~field~rid~2"
                                  : "gChrome~field~~INPUT~1",
      /*value=*/"", /*label=*/"Password:", /*name=*/"password");
  auto expected_fields = base::ListValue()
                             .Append(std::move(expected_username_field))
                             .Append(std::move(expected_password_field));
  expected_form.Set("fields", std::move(expected_fields));

  std::unique_ptr<base::Value> results = autofill::ParseJson(
      ExecuteJavaScript(@"__gCrWeb.getRegisteredApi('passwords')."
                         "getFunction('getPasswordFormDataAsString')(0)"));
  ASSERT_TRUE(results);
  // Verify that the returned `results` correspond to a dictionary with
  // key/value pairs.
  ASSERT_TRUE(results->is_dict());

  base::DictValue& results_content = results->GetDict();

  // Verify that there is the "host_frame" key in the returned `results`.
  const std::string* results_host_frame =
      results_content.FindString("host_frame");
  ASSERT_TRUE(results_host_frame);
  ASSERT_THAT(autofill::DeserializeJavaScriptFrameId(*results_host_frame),
              IsTrue());

  // Remove the key as it was already verified to make the expected results and
  // the actual results comparable, since the host_frame is randomly generated.
  results_content.Remove("host_frame");

  EXPECT_EQ(expected_form, *results);
}

INSTANTIATE_TEST_SUITE_P(/* No InstantiationName */,
                         PasswordControllerJsFormSearchTest,
                         testing::Bool());

// Tests that scrollAndCheckViewAreaVisible returns true for a visible password
// field.
TEST_F(PasswordControllerJsTest, ScrollAndCheckViewAreaVisible_VisibleElement) {
  const std::string origin = "https://example.com/login";
  NSString* const formOrigin = [NSString stringWithUTF8String:origin.c_str()];
  web::test::LoadHtml(GAIASignInForm(formOrigin, kUsername, /*isReadOnly=*/NO,
                                     /*isDisabled=*/NO),
                      GURL(origin), web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  id uniqueIdObj = ExecuteJavaScript(
      @"document.getElementById('Passwd').getAttribute('__gCrUniqueID')");
  ASSERT_TRUE(uniqueIdObj != nil);
  int uniqueId = [uniqueIdObj intValue];

  id result = ExecuteJavaScript([NSString
      stringWithFormat:@"__gCrWeb.getRegisteredApi('passwords')."
                        "getFunction('scrollAndCheckViewAreaVisible')(%d)",
                       uniqueId]);
  EXPECT_NSEQ(@YES, result);
}

// Tests containing block detection for absolute positioned element with static
// container.
TEST_F(PasswordControllerJsTest,
       ScrollAndCheckViewAreaVisible_StaticContainerAbsoluteTarget) {
  EXPECT_TRUE(IsPasswordFieldVisibleWithContainerStyle(@"position: static;",
                                                       @"absolute"));
}

// Tests containing block detection for absolute positioned element with
// relative container.
TEST_F(PasswordControllerJsTest,
       ScrollAndCheckViewAreaVisible_RelativeContainerAbsoluteTarget) {
  EXPECT_FALSE(IsPasswordFieldVisibleWithContainerStyle(@"position: relative;",
                                                        @"absolute"));
}

// Tests containing block detection for absolute positioned element with
// transform container.
TEST_F(PasswordControllerJsTest,
       ScrollAndCheckViewAreaVisible_TransformContainerAbsoluteTarget) {
  EXPECT_FALSE(IsPasswordFieldVisibleWithContainerStyle(
      @"transform: scale(0.5);", @"absolute"));
}

// Tests containing block detection for fixed positioned element with transform
// container.
TEST_F(PasswordControllerJsTest,
       ScrollAndCheckViewAreaVisible_TransformContainerFixedTarget) {
  EXPECT_FALSE(IsPasswordFieldVisibleWithContainerStyle(
      @"transform: translate(10px);", @"fixed"));
}

// Tests containing block detection for fixed positioned element with
// will-change transform container.
TEST_F(PasswordControllerJsTest,
       ScrollAndCheckViewAreaVisible_WillChangeTransformContainerFixedTarget) {
  EXPECT_FALSE(IsPasswordFieldVisibleWithContainerStyle(
      @"will-change: transform;", @"fixed"));
}

// Tests containing block detection for fixed positioned element with
// will-change unrelated container.
TEST_F(PasswordControllerJsTest,
       ScrollAndCheckViewAreaVisible_WillChangeUnrelatedContainerFixedTarget) {
  EXPECT_TRUE(IsPasswordFieldVisibleWithContainerStyle(@"will-change: color;",
                                                       @"fixed"));
}

// Tests containing block detection for fixed positioned element with contain
// paint container.
TEST_F(PasswordControllerJsTest,
       ScrollAndCheckViewAreaVisible_ContainPaintContainerFixedTarget) {
  EXPECT_FALSE(
      IsPasswordFieldVisibleWithContainerStyle(@"contain: paint;", @"fixed"));
}

// Tests containing block detection for absolute positioned element with contain
// layout container.
TEST_F(PasswordControllerJsTest,
       ScrollAndCheckViewAreaVisible_ContainLayoutContainerAbsoluteTarget) {
  EXPECT_FALSE(IsPasswordFieldVisibleWithContainerStyle(@"contain: layout;",
                                                        @"absolute"));
}

// Tests containing block detection for absolute positioned element with display
// contents container.
TEST_F(PasswordControllerJsTest,
       ScrollAndCheckViewAreaVisible_DisplayContentsContainerAbsoluteTarget) {
  EXPECT_TRUE(IsPasswordFieldVisibleWithContainerStyle(
      @"display: contents; position: relative;", @"absolute"));
}

// Tests that scrollAndCheckViewAreaVisible returns true for a partially clipped
// element where a portion of the element remains visible.
TEST_F(PasswordControllerJsTest,
       ScrollAndCheckViewAreaVisible_PartiallyClippedElement) {
  const std::string origin = "https://example.com/login";
  NSString* html = @"<html><body>"
                    "<div style='width:100px; height:100px; overflow:hidden; "
                    "position:relative;'>"
                    "  <form id='login_form'>"
                    "    <input id='Email' name='Email' type='email'>"
                    // Position target so that its top 50px is clipped by the
                    // container, but the bottom 50px is visible.
                    "    <input id='Passwd' name='Passwd' type='password' "
                    "           style='position:absolute; width:100px; "
                    "height:100px; top:-50px; left:0; margin:0;'>"
                    "  </form>"
                    "</div>"
                    "</body></html>";
  web::test::LoadHtml(html, GURL(origin), web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  id uniqueIdObj = ExecuteJavaScript(
      @"document.getElementById('Passwd').getAttribute('__gCrUniqueID')");
  ASSERT_TRUE(uniqueIdObj != nil);
  int uniqueId = [uniqueIdObj intValue];

  id result = ExecuteJavaScript([NSString
      stringWithFormat:@"__gCrWeb.getRegisteredApi('passwords')."
                        "getFunction('scrollAndCheckViewAreaVisible')(%d)",
                       uniqueId]);
  EXPECT_NSEQ(@YES, result);
}

// Tests that scrollAndCheckViewAreaVisible returns false when an element is
// completely clipped by the combination of its parent and grandparent
// containers.
TEST_F(PasswordControllerJsTest,
       ScrollAndCheckViewAreaVisible_FullyClippedByMultipleContainers) {
  const std::string origin = "https://example.com/login";
  NSString* html = @"<html><body>"
                    // Grandparent container: covers y = 0 to 50.
                    "<div style='position:absolute; top:0px; height:50px; "
                    "width:100px; overflow:hidden;'>"
                    // Parent container: positioned at top: 50px (completely
                    // clipped by grandparent).
                    "  <div style='position:absolute; top:50px; height:50px; "
                    "width:100px; overflow:hidden;'>"
                    "    <form id='login_form'>"
                    "      <input id='Email' name='Email' type='email'>"
                    "      <input id='Passwd' name='Passwd' type='password' "
                    "style='position:absolute; height:100px; top:0;'>"
                    "    </form>"
                    "  </div>"
                    "</div>"
                    "</body></html>";
  web::test::LoadHtml(html, GURL(origin), web_state());
  ASSERT_TRUE(SetUpUniqueIDs());

  id uniqueIdObj = ExecuteJavaScript(
      @"document.getElementById('Passwd').getAttribute('__gCrUniqueID')");
  ASSERT_TRUE(uniqueIdObj != nil);
  int uniqueId = [uniqueIdObj intValue];

  id result = ExecuteJavaScript([NSString
      stringWithFormat:@"__gCrWeb.getRegisteredApi('passwords')."
                        "getFunction('scrollAndCheckViewAreaVisible')(%d)",
                       uniqueId]);
  EXPECT_NSEQ(@NO, result);
}

}  // namespace
