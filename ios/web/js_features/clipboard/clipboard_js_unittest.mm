// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <Foundation/Foundation.h>
#import <WebKit/WebKit.h>

#import <string>
#import <string_view>

#import "base/apple/foundation_util.h"
#import "base/ios/ios_util.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/values.h"
#import "ios/web/js_features/clipboard/clipboard_constants.h"
#import "ios/web/public/js_messaging/web_view_js_utils.h"
#import "ios/web/public/test/fakes/crw_fake_script_message_handler.h"
#import "ios/web/public/test/javascript_test.h"
#import "ios/web/public/test/js_test_util.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"

using base::test::ios::kWaitForJSCompletionTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

namespace web {

namespace {
// Url used for tests. Must be https as the Clipboard api is not available in
// insecure contexts.
NSString* const kHttpsTestUrl = @"https://chromium.test/";
}  // namespace

// Test fixture for clipboard.ts tests.
class ClipboardJsTest : public web::JavascriptTest {
 public:
  ClipboardJsTest()
      : clipboard_handler_([[CRWFakeScriptMessageHandler alloc] init]) {
    [web_view().configuration.userContentController
        addScriptMessageHandler:clipboard_handler_
                           name:base::SysUTF8ToNSString(
                                    kScriptMessageHandlerName)];
  }

  void SetUp() override {
    web::JavascriptTest::SetUp();
    AddGCrWebScript();
    AddUserScript(@"clipboard");
    AddUserScript(@"paste_handler");

    ASSERT_TRUE(web::test::LoadHtml(web_view(), @"<html></html>",
                                    [NSURL URLWithString:kHttpsTestUrl]));
    web::test::ExecuteJavaScriptInWebView(web_view(),
                                          @"window.testState = {};");
    ASSERT_TRUE(web::test::WaitForInjectedScripts(web_view()));
  }

 protected:
  // Simulates a call to `navigator.clipboard.writeText` (or
  // `Clipboard.prototype.writeText.call(navigator.clipboard, ...)` when
  // `use_prototype` is true) from the webpage. The result of the promise is
  // stored in `window.testState[result_key]`.
  void WriteText(const std::string& text,
                 const std::string& result_key = "lastResult",
                 bool use_prototype = false) {
    NSString* call =
        use_prototype
            ? [NSString stringWithFormat:@"Clipboard.prototype.writeText.call("
                                          "navigator.clipboard, '%s')",
                                         text.c_str()]
            : [NSString stringWithFormat:@"navigator.clipboard.writeText('%s')",
                                         text.c_str()];
    NSString* script = [NSString
        stringWithFormat:@"(() => {"
                          "%@"
                          ".then(() => {"
                          "  window.testState.%s = 'resolved';"
                          "}).catch((err) => {"
                          "  window.testState.%s = err.message;"
                          "});"
                          "})();",
                         call, result_key.c_str(), result_key.c_str()];
    web::test::ExecuteJavaScriptInWebView(web_view(), script);
  }

  // Simulates a call to `navigator.clipboard.write` (or
  // `Clipboard.prototype.write.call(navigator.clipboard, ...)` when
  // `use_prototype` is true) from the webpage. The result of the promise is
  // stored in `window.testState[result_key]`.
  void Write(const std::string& result_key = "lastResult",
             bool use_prototype = false) {
    NSString* call =
        use_prototype
            ? @"Clipboard.prototype.write.call(navigator.clipboard, [item])"
            : @"navigator.clipboard.write([item])";
    NSString* script = [NSString
        stringWithFormat:@"(() => {"
                         @"const item = new ClipboardItem({"
                         @"  'text/plain': Promise.resolve('test')"
                         @"});"
                          "%@"
                          ".then(() => {"
                          "  window.testState.%s = 'resolved';"
                          "}).catch((err) => {"
                          "  window.testState.%s = err.message;"
                          "});"
                          "})();",
                         call, result_key.c_str(), result_key.c_str()];
    web::test::ExecuteJavaScriptInWebView(web_view(), script);
  }

  // Simulates a call to `navigator.clipboard.readText` (or
  // `Clipboard.prototype.readText.call(navigator.clipboard)` when
  // `use_prototype` is true) from the webpage. The result of the promise is
  // stored in `window.testState[result_key]`.
  void ReadText(const std::string& result_key = "lastResult",
                bool use_prototype = false) {
    NSString* call =
        use_prototype
            ? @"Clipboard.prototype.readText.call(navigator.clipboard)"
            : @"navigator.clipboard.readText()";
    NSString* script = [NSString
        stringWithFormat:@"(() => {"
                          "%@"
                          ".then((text) => {"
                          "  window.testState.%s = text;"
                          "}).catch((err) => {"
                          "  window.testState.%s = err.message;"
                          "});"
                          "})();",
                         call, result_key.c_str(), result_key.c_str()];
    web::test::ExecuteJavaScriptInWebView(web_view(), script);
  }

  // Simulates a call to `navigator.clipboard.read` (or
  // `Clipboard.prototype.read.call(navigator.clipboard)` when `use_prototype`
  // is true) from the webpage. The result of the promise is stored in
  // `window.testState[result_key]`.
  void Read(const std::string& result_key = "lastResult",
            bool use_prototype = false) {
    NSString* call = use_prototype
                         ? @"Clipboard.prototype.read.call(navigator.clipboard)"
                         : @"navigator.clipboard.read()";
    NSString* script = [NSString
        stringWithFormat:@"(() => {"
                         @"%@"
                         @".then(async (items) => {"
                         @"  if (items.length === 0) {"
                         @"    window.testState.%s = 'empty';"
                         @"    return;"
                         @"  }"
                         @"  const blob = await items[0].getType('text/plain');"
                         @"  const text = await blob.text();"
                         @"  window.testState.%s = text;"
                         @"}).catch((err) => {"
                         @"  window.testState.%s = err.message;"
                         @"});"
                         @"})();",
                         call, result_key.c_str(), result_key.c_str(),
                         result_key.c_str()];
    web::test::ExecuteJavaScriptInWebView(web_view(), script);
  }

  // Simulates the native code's response to a clipboard request.
  void ResolveRequest(int request_id, bool is_allowed) {
    NSString* script = [NSString
        stringWithFormat:@"__gCrWeb.getRegisteredApi('clipboard').getFunction("
                         @"'resolveRequest')(%d, %s);",
                         request_id, is_allowed ? "true" : "false"];
    web::test::ExecuteJavaScriptInWebView(web_view(), script);
  }

  // Retrieves a result from the global test state object.
  std::string GetTestStateResult(const std::string& key) {
    NSString* script =
        [NSString stringWithFormat:@"window.testState.%s;", key.c_str()];
    id result = web::test::ExecuteJavaScript(web_view(), script);
    if ([result isKindOfClass:[NSString class]]) {
      return base::SysNSStringToUTF8(result);
    }
    return "";
  }

  // Waits for a clipboard script message matching `expected_request_id` and
  // verifies its command equals `expected_command`.
  void WaitForClipboardMessage(int expected_request_id,
                               std::string_view expected_command) {
    NSString* request_id_key = base::SysUTF8ToNSString(kRequestIdKey);
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
      if (!clipboard_handler_.lastReceivedScriptMessage) {
        return false;
      }
      NSDictionary* message = base::apple::ObjCCast<NSDictionary>(
          clipboard_handler_.lastReceivedScriptMessage.body);
      NSNumber* request_id =
          base::apple::ObjCCast<NSNumber>(message[request_id_key]);
      return request_id && request_id.intValue == expected_request_id;
    }));

    NSDictionary* message = base::apple::ObjCCast<NSDictionary>(
        clipboard_handler_.lastReceivedScriptMessage.body);
    ASSERT_TRUE(message);
    EXPECT_NSEQ(base::SysUTF8ToNSString(expected_command),
                message[base::SysUTF8ToNSString(kCommandKey)]);
    EXPECT_NSEQ(@(expected_request_id), message[request_id_key]);
  }

  // Resolves `request_id` with `is_allowed`, waits for `window.testState`
  // `result_key` to populate, and verifies it equals `expected_result`.
  void ResolveAndExpectResult(int request_id,
                              bool is_allowed,
                              const std::string& result_key,
                              std::string_view expected_result) {
    ResolveRequest(request_id, is_allowed);
    ASSERT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
      return !GetTestStateResult(result_key).empty();
    }));
    EXPECT_EQ(expected_result, GetTestStateResult(result_key));
  }

  CRWFakeScriptMessageHandler* clipboard_handler_;
};

// Parameterized test fixture that exercises clipboard operations via both
// `navigator.clipboard` (`false`) and `Clipboard.prototype` (`true`).
class ClipboardJsOperationTest : public ClipboardJsTest,
                                 public testing::WithParamInterface<bool> {
 protected:
  bool UsePrototype() const { return GetParam(); }
};

// Tests that a single writeText request can be successfully fulfilled.
TEST_P(ClipboardJsOperationTest, TestWriteTextAndAllow) {
  WriteText(/*text=*/"test", /*result_key=*/"lastResult", UsePrototype());
  ASSERT_NO_FATAL_FAILURE(
      WaitForClipboardMessage(/*expected_request_id=*/0, kWriteCommand));
  ASSERT_NO_FATAL_FAILURE(ResolveAndExpectResult(
      /*request_id=*/0, /*is_allowed=*/true, "lastResult", "resolved"));
}

// Tests that a single write request can be successfully fulfilled.
TEST_P(ClipboardJsOperationTest, TestWriteAndAllow) {
  Write(/*result_key=*/"lastResult", UsePrototype());
  ASSERT_NO_FATAL_FAILURE(
      WaitForClipboardMessage(/*expected_request_id=*/0, kWriteCommand));
  ASSERT_NO_FATAL_FAILURE(ResolveAndExpectResult(
      /*request_id=*/0, /*is_allowed=*/true, "lastResult", "resolved"));
}

// Tests that a single readText request can be successfully fulfilled.
// Skipped on iOS 26.6.x due to a WebKit regression where `evaluateJavaScript:`
// does not record UIProcess transient user activation for clipboard reads:
// https://github.com/WebKit/WebKit/commit/c6e788e4464624d8daf7fff185da705537d714d3
// Fixed in iOS 27; this test can be fully re-enabled once all of the test
// device fleet is on iOS 27+.
TEST_P(ClipboardJsOperationTest, TestReadTextAndAllow) {
  if (base::ios::IsRunningOnOrLater(26, 6, 0) &&
      !base::ios::IsRunningOnIOS27OrLater()) {
    GTEST_SKIP() << "Skipping on iOS 26.6.x due to WebKit regression.";
  }

  // First, write text to the clipboard to ensure there's something to read.
  WriteText(/*text=*/"test");
  ASSERT_NO_FATAL_FAILURE(
      WaitForClipboardMessage(/*expected_request_id=*/0, kWriteCommand));
  ASSERT_NO_FATAL_FAILURE(ResolveAndExpectResult(
      /*request_id=*/0, /*is_allowed=*/true, "lastResult", "resolved"));

  // Now, read the text back.
  ReadText(/*result_key=*/"readResult", UsePrototype());
  ASSERT_NO_FATAL_FAILURE(
      WaitForClipboardMessage(/*expected_request_id=*/1, kReadCommand));
  ASSERT_NO_FATAL_FAILURE(ResolveAndExpectResult(
      /*request_id=*/1, /*is_allowed=*/true, "readResult", "test"));
}

// Tests that a single read request can be successfully fulfilled.
// Skipped on iOS 26.6.x due to a WebKit regression where `evaluateJavaScript:`
// does not record UIProcess transient user activation for clipboard reads:
// https://github.com/WebKit/WebKit/commit/c6e788e4464624d8daf7fff185da705537d714d3
// Fixed in iOS 27; this test can be fully re-enabled once all of the test
// device fleet is on iOS 27+.
TEST_P(ClipboardJsOperationTest, TestReadAndAllow) {
  if (base::ios::IsRunningOnOrLater(26, 6, 0) &&
      !base::ios::IsRunningOnIOS27OrLater()) {
    GTEST_SKIP() << "Skipping on iOS 26.6.x due to WebKit regression.";
  }

  // First, write text to the clipboard to ensure there's something to read.
  WriteText(/*text=*/"test");
  ASSERT_NO_FATAL_FAILURE(
      WaitForClipboardMessage(/*expected_request_id=*/0, kWriteCommand));
  ASSERT_NO_FATAL_FAILURE(ResolveAndExpectResult(
      /*request_id=*/0, /*is_allowed=*/true, "lastResult", "resolved"));

  // Now, read the text back.
  Read(/*result_key=*/"readResult", UsePrototype());
  ASSERT_NO_FATAL_FAILURE(
      WaitForClipboardMessage(/*expected_request_id=*/1, kReadCommand));
  ASSERT_NO_FATAL_FAILURE(ResolveAndExpectResult(
      /*request_id=*/1, /*is_allowed=*/true, "readResult", "test"));
}

// Tests that a single writeText request can be denied.
TEST_P(ClipboardJsOperationTest, TestWriteTextAndDeny) {
  WriteText(/*text=*/"test", /*result_key=*/"lastResult", UsePrototype());
  ASSERT_NO_FATAL_FAILURE(
      WaitForClipboardMessage(/*expected_request_id=*/0, kWriteCommand));
  ASSERT_NO_FATAL_FAILURE(ResolveAndExpectResult(
      /*request_id=*/0, /*is_allowed=*/false, "lastResult",
      "Clipboard access denied."));
}

// Tests that a single readText request can be denied.
TEST_P(ClipboardJsOperationTest, TestReadTextAndDeny) {
  ReadText(/*result_key=*/"lastResult", UsePrototype());
  ASSERT_NO_FATAL_FAILURE(
      WaitForClipboardMessage(/*expected_request_id=*/0, kReadCommand));
  ASSERT_NO_FATAL_FAILURE(ResolveAndExpectResult(
      /*request_id=*/0, /*is_allowed=*/false, "lastResult",
      "Clipboard access denied."));
}

INSTANTIATE_TEST_SUITE_P(
    /* No InstantiationName */,
    ClipboardJsOperationTest,
    testing::Bool(),
    [](const testing::TestParamInfo<bool>& info) {
      return info.param ? "Prototype" : "Instance";
    });

// Tests that fulfilling a newer request correctly rejects an older one.
TEST_F(ClipboardJsTest, TestSupersededRequest) {
  WriteText(/*text_to_write=*/"A", /*result_key=*/"result0");
  WriteText(/*text_to_write=*/"B", /*result_key=*/"result1");

  // Wait for the second message to arrive to ensure both have been processed.
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    if (!clipboard_handler_.lastReceivedScriptMessage) {
      return false;
    }
    NSDictionary* message = base::apple::ObjCCastStrict<NSDictionary>(
        clipboard_handler_.lastReceivedScriptMessage.body);
    return [message[@"requestId"] intValue] == 1;
  }));

  // Fulfill the NEWER request (ID 1).
  ResolveRequest(/*request_id=*/1, /*is_allowed=*/true);

  // Verify that the older request (ID 0) was rejected as superseded.
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return !GetTestStateResult("result0").empty();
  }));
  EXPECT_EQ("Clipboard request was superseded by a newer one.",
            GetTestStateResult("result0"));

  // Verify that the newer request (ID 1) was resolved successfully.
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return !GetTestStateResult("result1").empty();
  }));
  EXPECT_EQ("resolved", GetTestStateResult("result1"));
}

// Tests that a superseded request is still rejected even if the newer request
// is denied.
TEST_F(ClipboardJsTest, TestSupersededRequestWhenNewerIsDenied) {
  WriteText(/*text_to_write=*/"A", /*result_key=*/"result0");
  WriteText(/*text_to_write=*/"B", /*result_key=*/"result1");

  // Wait for the second message to arrive to ensure both have been processed.
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    if (!clipboard_handler_.lastReceivedScriptMessage) {
      return false;
    }
    NSDictionary* message = base::apple::ObjCCastStrict<NSDictionary>(
        clipboard_handler_.lastReceivedScriptMessage.body);
    return [message[@"requestId"] intValue] == 1;
  }));

  // Deny the NEWER request (ID 1).
  ResolveRequest(/*request_id=*/1, /*is_allowed=*/false);

  // Verify that the older request (ID 0) was still rejected as superseded.
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return !GetTestStateResult("result0").empty();
  }));
  EXPECT_EQ("Clipboard request was superseded by a newer one.",
            GetTestStateResult("result0"));

  // Verify that the newer request (ID 1) was rejected with the correct error.
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return !GetTestStateResult("result1").empty();
  }));
  EXPECT_EQ("Clipboard access denied.", GetTestStateResult("result1"));
}

// Tests that the oldest request is evicted when the queue is full.
TEST_F(ClipboardJsTest, TestEvictionLogic) {
  // Create 101 pending requests.
  WriteText(/*text_to_write=*/"A", /*result_key=*/"result0");
  for (int i = 1; i < 100; ++i) {
    WriteText("B");
  }
  WriteText(/*text_to_write=*/"C", /*result_key=*/"result100");

  // Wait for the 101st message to arrive to ensure all have been processed.
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    if (!clipboard_handler_.lastReceivedScriptMessage) {
      return false;
    }
    NSDictionary* message = base::apple::ObjCCastStrict<NSDictionary>(
        clipboard_handler_.lastReceivedScriptMessage.body);
    return [message[base::SysUTF8ToNSString(kRequestIdKey)] intValue] == 100;
  }));

  // Verify that the oldest request (ID 0) was rejected with the correct error.
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return !GetTestStateResult("result0").empty();
  }));
  EXPECT_EQ("Too many pending clipboard requests.",
            GetTestStateResult("result0"));

  // Fulfill the NEWER request (ID 100).
  ResolveRequest(/*request_id=*/100, /*is_allowed=*/true);

  // Verify that the newest request (ID 100) was resolved successfully.
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return !GetTestStateResult("result100").empty();
  }));
  EXPECT_EQ("resolved", GetTestStateResult("result100"));
}

// Tests that a paste event sends a message to the browser.
TEST_F(ClipboardJsTest, TestPasteEvent) {
  // Simulate a paste event.
  web::test::ExecuteJavaScriptInWebView(
      web_view(), @"document.dispatchEvent(new Event('paste'));");

  // Verify that a message was sent to the native code.
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return !!clipboard_handler_.lastReceivedScriptMessage;
  }));
  NSDictionary* message = base::apple::ObjCCastStrict<NSDictionary>(
      clipboard_handler_.lastReceivedScriptMessage.body);
  EXPECT_NSEQ(base::SysUTF8ToNSString(kDidFinishClipboardReadCommand),
              message[base::SysUTF8ToNSString(kCommandKey)]);
}

// Tests that a successful readText() sends a `didFinishClipboardRead`
// notification.
TEST_F(ClipboardJsTest, TestReadFulfillmentSendsNotification) {
  // Set up the clipboard with text to read, then read it. This is necessary to
  // test that the `didFinishClipboardRead` message is sent after a successful
  // read operation.
  WriteText("test");
  ResolveRequest(/*request_id=*/0, /*is_allowed=*/true);
  ReadText("readResult");
  ResolveRequest(/*request_id=*/1, /*is_allowed=*/true);

  // Verify that the `didFinishClipboardRead` message was sent.
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    if (!clipboard_handler_.lastReceivedScriptMessage) {
      return false;
    }
    NSDictionary* message = base::apple::ObjCCastStrict<NSDictionary>(
        clipboard_handler_.lastReceivedScriptMessage.body);
    return [base::SysUTF8ToNSString(kDidFinishClipboardReadCommand)
        isEqualToString:message[base::SysUTF8ToNSString(kCommandKey)]];
  }));
}

// Test that clipboard requests without user activation (e.g., triggered by an
// untrusted programmatic click in setTimeout) bypass the native handler and
// are rejected directly by WebKit's original clipboard function.
TEST_F(ClipboardJsTest, TestWriteTextWithoutUserActivationDenied) {
  NSString* html = @"<html><body>"
                    "<button id=\"triggerBtn\">CLICK ME</button>"
                    "<script>"
                    "window.testState = {};"
                    "const btn = document.getElementById('triggerBtn');"
                    "btn.addEventListener('click', async (event) => {"
                    "  window.testState.isTrusted = String(event.isTrusted);"
                    "  window.testState.isActive = "
                    "String(navigator.userActivation.isActive);"
                    "  try {"
                    "    await navigator.clipboard.writeText('TEST-123');"
                    "    window.testState.lastResult = 'resolved';"
                    "  } catch (e) {"
                    "    window.testState.lastResult = e.name;"
                    "  }"
                    "});"
                    "window.onload = () => {"
                    "  setTimeout(() => {"
                    "    btn.click();"
                    "  }, 0);"
                    "};"
                    "</script>"
                    "</body></html>";

  ASSERT_TRUE(web::test::LoadHtml(web_view(), html,
                                  [NSURL URLWithString:kHttpsTestUrl]));
  ASSERT_TRUE(web::test::WaitForInjectedScripts(web_view()));

  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForJSCompletionTimeout, ^{
    return !GetTestStateResult("lastResult").empty();
  }));

  EXPECT_EQ("false", GetTestStateResult("isTrusted"));
  EXPECT_EQ("false", GetTestStateResult("isActive"));
  EXPECT_EQ("NotAllowedError", GetTestStateResult("lastResult"));
  EXPECT_FALSE(clipboard_handler_.lastReceivedScriptMessage);
}

// Tests that deleting own properties on `navigator.clipboard` does not bypass
// prototype interception.
TEST_F(ClipboardJsTest, TestDeleteOwnPropertyDoesNotBypassInterception) {
  web::test::ExecuteJavaScriptInWebView(
      web_view(),
      @"(() => {"
       "delete navigator.clipboard.writeText;"
       "window.testState.hasOwn = String("
       "Object.prototype.hasOwnProperty.call("
       "navigator.clipboard, 'writeText'));"
       "navigator.clipboard.writeText('after-delete')"
       ".then(() => { window.testState.lastResult = 'resolved'; })"
       ".catch((err) => { window.testState.lastResult = err.message; });"
       "})();");

  ASSERT_NO_FATAL_FAILURE(
      WaitForClipboardMessage(/*expected_request_id=*/0, kWriteCommand));
  EXPECT_EQ("false", GetTestStateResult("hasOwn"));
  ASSERT_NO_FATAL_FAILURE(ResolveAndExpectResult(
      /*request_id=*/0, /*is_allowed=*/false, "lastResult",
      "Clipboard access denied."));
}

// Tests that `Clipboard.prototype` methods remain writable and configurable so
// strict-mode page wrappers assigning `navigator.clipboard.writeText = ...` do
// not throw TypeError.
TEST_F(ClipboardJsTest, TestStrictModeReassignmentAllowed) {
  web::test::ExecuteJavaScriptInWebView(
      web_view(),
      @"(() => {"
       "'use strict';"
       "const desc = Object.getOwnPropertyDescriptor("
       "Clipboard.prototype, 'writeText');"
       "window.testState.descriptor = `${desc.writable},"
       "${desc.enumerable},${desc.configurable}`;"
       "const orig = navigator.clipboard.writeText;"
       "navigator.clipboard.writeText = function(text) {"
       "  window.testState.wrapped = 'true';"
       "  return orig.call(this, text);"
       "};"
       "navigator.clipboard.writeText('strict-wrap')"
       ".then(() => { window.testState.lastResult = 'resolved'; })"
       ".catch((err) => { window.testState.lastResult = err.message; });"
       "})();");

  ASSERT_NO_FATAL_FAILURE(
      WaitForClipboardMessage(/*expected_request_id=*/0, kWriteCommand));
  EXPECT_EQ("true,true,true", GetTestStateResult("descriptor"));
  EXPECT_EQ("true", GetTestStateResult("wrapped"));
  ASSERT_NO_FATAL_FAILURE(ResolveAndExpectResult(
      /*request_id=*/0, /*is_allowed=*/false, "lastResult",
      "Clipboard access denied."));
}

// Tests that shadowing `Navigator.prototype.userActivation`,
// `UserActivation.prototype.isActive`, and `navigator.userActivation` to return
// false does not bypass interception.
TEST_F(ClipboardJsTest, TestSpoofedUserActivationDoesNotBypassInterception) {
  web::test::ExecuteJavaScriptInWebView(
      web_view(),
      @"(() => {"
       "Object.defineProperty(Navigator.prototype, 'userActivation', "
       "{ get: () => ({ isActive: false }), configurable: true });"
       "Object.defineProperty(UserActivation.prototype, "
       "'isActive', { get: () => false, configurable: true });"
       "Object.defineProperty(navigator, 'userActivation', "
       "{ value: { isActive: false }, configurable: true });"
       "window.testState.spoofedIsActive = "
       "String(navigator.userActivation.isActive);"
       "navigator.clipboard.writeText('spoofed-activation')"
       ".then(() => { window.testState.lastResult = 'resolved'; })"
       ".catch((err) => { window.testState.lastResult = err.message; });"
       "})();");

  ASSERT_NO_FATAL_FAILURE(
      WaitForClipboardMessage(/*expected_request_id=*/0, kWriteCommand));
  EXPECT_EQ("false", GetTestStateResult("spoofedIsActive"));
  ASSERT_NO_FATAL_FAILURE(ResolveAndExpectResult(
      /*request_id=*/0, /*is_allowed=*/false, "lastResult",
      "Clipboard access denied."));
}

// Tests that overriding `Function.prototype.apply` and `Reflect.apply` does not
// interfere with invoking the saved native clipboard method or user activation
// getters.
TEST_F(ClipboardJsTest, TestOverriddenFunctionApplyDoesNotBreakInterception) {
  web::test::ExecuteJavaScriptInWebView(
      web_view(),
      @"(() => {"
       "const userActivation = navigator.userActivation;"
       "const realApply = Function.prototype.apply;"
       "Function.prototype.apply = function(thisArg, argArray) {"
       "  if (thisArg === navigator.clipboard || "
       "      thisArg === navigator || "
       "      thisArg === userActivation) {"
       "    throw new Error('Function.prototype.apply used');"
       "  }"
       "  return realApply.call(this, thisArg, argArray);"
       "};"
       "Reflect.apply = () => { throw new Error('Reflect.apply used'); };"
       "navigator.clipboard.writeText('apply-override')"
       ".then(() => { window.testState.lastResult = 'resolved'; })"
       ".catch((err) => { window.testState.lastResult = err.message; });"
       "})();");

  ASSERT_NO_FATAL_FAILURE(
      WaitForClipboardMessage(/*expected_request_id=*/0, kWriteCommand));
  ASSERT_NO_FATAL_FAILURE(ResolveAndExpectResult(
      /*request_id=*/0, /*is_allowed=*/true, "lastResult", "resolved"));
}

}  // namespace web
