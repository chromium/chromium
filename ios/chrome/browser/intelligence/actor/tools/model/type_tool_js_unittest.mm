// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <Foundation/Foundation.h>

#import <iterator>
#import <string>
#import <string_view>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/files/file_path.h"
#import "base/files/file_util.h"
#import "base/path_service.h"
#import "base/strings/stringprintf.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/scoped_feature_list.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/type_tool_java_script_feature.h"
#import "ios/web/common/features.h"
#import "ios/web/public/test/javascript_test.h"
#import "ios/web/public/test/js_test_util.h"
#import "testing/gtest/include/gtest/gtest.h"

namespace actor {

namespace {

struct EventInfo {
  std::string type;
  bool bubbles;
  bool cancelable;
  std::string key;
  int keyCode;

  bool operator==(const EventInfo& other) const {
    return type == other.type && bubbles == other.bubbles &&
           cancelable == other.cancelable && key == other.key &&
           keyCode == other.keyCode;
  }
};

}  // namespace

class TypeToolJavaScriptTestBase : public web::JavascriptTest {
 public:
  TypeToolJavaScriptTestBase() {
    scoped_feature_list_.InitAndEnableFeature(
        web::features::kAssertOnJavaScriptErrors);
    web_view().frame = CGRectMake(0.0, 0.0, 400.0, 400.0);
  }
  ~TypeToolJavaScriptTestBase() override = default;

 protected:
  void SetUp() override {
    web::JavascriptTest::SetUp();

    AddGCrWebScript();
    AddUserScript(@"autofill_form_features");
    AddUserScript(@"autofill_controller");
    AddUserScript(@"dom_node_ids_test");
    AddUserScript(@"type_tool");

    base::FilePath test_data_dir;
    ASSERT_TRUE(
        base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &test_data_dir));
    base::FilePath html_path = test_data_dir.Append(FILE_PATH_LITERAL(
        "ios/testing/data/http_server_files/actor/type_tool_test.html"));
    std::string html;
    ASSERT_TRUE(base::ReadFileToString(html_path, &html));
    ASSERT_TRUE(LoadHtml(base::SysUTF8ToNSString(html)));
  }

  NSDictionary* TypeByCoordinate(const char* selector,
                                 int pixelType,
                                 const std::string& text,
                                 int typeMode,
                                 bool followByEnter) {
    // Get the input fields coordinates from JS.
    NSString* coordinate_script =
        base::SysUTF8ToNSString(base::StringPrintf(R"(
      (function() {
        const input = document.querySelector('%s');
        const rect = input.getBoundingClientRect();
        const x = rect.left + rect.width / 2;
        const y = rect.top + rect.height / 2;
        return {x, y};
      })();
      )",
                                                   selector));
    id coordinate_result =
        web::test::ExecuteJavaScript(web_view(), coordinate_script);
    NSDictionary* coordinate_result_dict =
        base::apple::ObjCCast<NSDictionary>(coordinate_result);
    int x = [coordinate_result_dict[@"x"] intValue];
    int y = [coordinate_result_dict[@"y"] intValue];

    NSString* call_api_script = base::SysUTF8ToNSString(base::StringPrintf(
        R"(__gCrWeb.getRegisteredApi('type_tool').getFunction()"
        R"('type')({coordinate: {x: %d, y: %d, pixelType: %d}}, '%s', %d))",
        x, y, pixelType, text.c_str(), typeMode));

    id result = web::test::ExecuteJavaScript(web_view(), call_api_script);
    NSDictionary* resultDict = base::apple::ObjCCast<NSDictionary>(result);
    MaybeSubmitWithEnterFallback(resultDict, followByEnter);
    return resultDict;
  }

  NSDictionary* TypeByNodeId(int nodeId,
                             const std::string& text,
                             int typeMode,
                             bool followByEnter) {
    NSString* script = base::SysUTF8ToNSString(base::StringPrintf(
        R"(__gCrWeb.getRegisteredApi('type_tool').getFunction()"
        R"('type')({contentNodeId: %d}, '%s', %d))",
        nodeId, text.c_str(), typeMode));

    id result = web::test::ExecuteJavaScript(web_view(), script);
    NSDictionary* resultDict = base::apple::ObjCCast<NSDictionary>(result);
    MaybeSubmitWithEnterFallback(resultDict, followByEnter);
    return resultDict;
  }

  NSDictionary* SubmitWithEnterFallback(int field_renderer_id) {
    NSString* enter_script = base::SysUTF8ToNSString(
        base::StringPrintf("window.__gCrWeb.getRegisteredApi('type_tool')"
                           ".getFunction('submitWithEnterFallback')(%d);",
                           field_renderer_id));
    return base::apple::ObjCCast<NSDictionary>(
        web::test::ExecuteJavaScript(web_view(), enter_script));
  }

  void MaybeSubmitWithEnterFallback(NSDictionary* dict_result,
                                    bool follow_by_enter) {
    if (follow_by_enter && dict_result &&
        [dict_result[@"resultCode"] intValue] ==
            static_cast<int>(TypeToolResultCode::kOk)) {
      ASSERT_NE(dict_result[@"fieldRendererId"], nil);
      int field_renderer_id = [dict_result[@"fieldRendererId"] intValue];
      NSDictionary* enter_dict = SubmitWithEnterFallback(field_renderer_id);
      ASSERT_NE(enter_dict, nil);
      EXPECT_EQ([enter_dict[@"resultCode"] intValue],
                static_cast<int>(TypeToolResultCode::kOk));
    }
  }

  std::vector<EventInfo> GetCapturedEvents() {
    NSString* eventsJson =
        web::test::ExecuteJavaScript(web_view(), base::SysUTF8ToNSString(R"(
          JSON.stringify(window.capturedEvents)
        )"));
    NSData* data = [eventsJson dataUsingEncoding:NSUTF8StringEncoding];
    NSArray* eventsArray = [NSJSONSerialization JSONObjectWithData:data
                                                           options:0
                                                             error:nil];
    std::vector<EventInfo> captured_events;
    for (NSDictionary* eventDict in eventsArray) {
      EventInfo info;
      info.type = base::SysNSStringToUTF8(eventDict[@"type"]);
      info.bubbles = [eventDict[@"bubbles"] boolValue];
      info.cancelable = [eventDict[@"cancelable"] boolValue];
      info.key = base::SysNSStringToUTF8(eventDict[@"key"]);
      info.keyCode = [eventDict[@"keyCode"] intValue];
      captured_events.push_back(info);
    }
    return captured_events;
  }

  std::string GetInputText(const char* selector) {
    id result = web::test::ExecuteJavaScript(
        web_view(), base::SysUTF8ToNSString(base::StringPrintf(
                        R"(
          (function() {
            const el = document.querySelector('%s');
            return (el.tagName === 'INPUT' || el.tagName === 'TEXTAREA')
                    ? el.value
                    : el.innerText;
          })();
        )",
                        selector)));
    NSString* resultString = base::apple::ObjCCast<NSString>(result);
    return base::SysNSStringToUTF8(resultString);
  }

  void SetInputText(const char* selector, const std::string& text) {
    (void)web::test::ExecuteJavaScript(
        web_view(), base::SysUTF8ToNSString(base::StringPrintf(
                        R"(
          (function() {
            const el = document.querySelector('%s');
            if (el.tagName === 'INPUT' || el.tagName === 'TEXTAREA') {
              el.value = '%s';
            } else {
              el.innerText = '%s';
            }
          })();
        )",
                        selector, text.c_str(), text.c_str())));
  }

  std::vector<EventInfo> ExpectedEvents(bool followByEnter = false) {
    std::vector<EventInfo> events;
    events.reserve(followByEnter ? 12 : 6);
    events.push_back({/*type=*/"keydown", /*bubbles=*/true,
                      /*cancelable=*/true, /*key=*/"", /*keyCode=*/0});
    events.push_back({/*type=*/"keypress", /*bubbles=*/true,
                      /*cancelable=*/true, /*key=*/"", /*keyCode=*/0});
    events.push_back({/*type=*/"beforeinput", /*bubbles=*/true,
                      /*cancelable=*/true, /*key=*/"", /*keyCode=*/0});
    events.push_back({/*type=*/"input", /*bubbles=*/true, /*cancelable=*/false,
                      /*key=*/"", /*keyCode=*/0});
    events.push_back({/*type=*/"keyup", /*bubbles=*/true,
                      /*cancelable=*/true, /*key=*/"", /*keyCode=*/0});
    events.push_back({/*type=*/"change", /*bubbles=*/true, /*cancelable=*/false,
                      /*key=*/"", /*keyCode=*/0});
    if (followByEnter) {
      events.push_back({/*type=*/"keydown", /*bubbles=*/true,
                        /*cancelable=*/true, /*key=*/"Enter", /*keyCode=*/13});
      events.push_back({/*type=*/"keypress", /*bubbles=*/true,
                        /*cancelable=*/true, /*key=*/"Enter", /*keyCode=*/13});
      events.push_back({/*type=*/"beforeinput", /*bubbles=*/true,
                        /*cancelable=*/true, /*key=*/"", /*keyCode=*/0});
      events.push_back({/*type=*/"input", /*bubbles=*/true,
                        /*cancelable=*/false, /*key=*/"", /*keyCode=*/0});
      events.push_back({/*type=*/"keyup", /*bubbles=*/true,
                        /*cancelable=*/true, /*key=*/"Enter", /*keyCode=*/13});
      events.push_back({/*type=*/"change", /*bubbles=*/true,
                        /*cancelable=*/false, /*key=*/"", /*keyCode=*/0});
    }
    return events;
  }

  // Returns the expected events for a single typing or Enter sequence where
  // `canceled_event` ("keydown", "keypress", or "beforeinput") has
  // `preventDefault()` called on it.
  std::vector<EventInfo> ExpectedEventsForCanceledSequence(
      std::string_view canceled_event,
      bool is_enter) {
    const char* key = is_enter ? "Enter" : "";
    const int key_code = is_enter ? 13 : 0;
    std::vector<EventInfo> events;
    events.reserve(4);
    events.push_back({/*type=*/"keydown", /*bubbles=*/true, /*cancelable=*/true,
                      key, key_code});
    if (canceled_event != "keydown") {
      events.push_back({/*type=*/"keypress", /*bubbles=*/true,
                        /*cancelable=*/true, key, key_code});
      if (canceled_event != "keypress") {
        events.push_back({/*type=*/"beforeinput", /*bubbles=*/true,
                          /*cancelable=*/true, /*key=*/"", /*keyCode=*/0});
      }
    }
    events.push_back({/*type=*/"keyup", /*bubbles=*/true, /*cancelable=*/true,
                      key, key_code});
    return events;
  }

  // Returns whether the `<form>` in `type_tool_test.html` was submitted.
  bool IsFormSubmitted() {
    NSNumber* form_submitted = base::apple::ObjCCast<NSNumber>(
        web::test::ExecuteJavaScript(web_view(), @"window.formSubmitted;"));
    EXPECT_NE(form_submitted, nil);
    return [form_submitted boolValue];
  }

  base::test::ScopedFeatureList scoped_feature_list_;
};

class TypeToolJavaScriptTest
    : public TypeToolJavaScriptTestBase,
      public ::testing::WithParamInterface<const char*> {
 protected:
  NSDictionary* TypeByCoordinate(int pixelType,
                                 const std::string& text,
                                 int typeMode,
                                 bool followByEnter) {
    return TypeToolJavaScriptTestBase::TypeByCoordinate(
        /*selector=*/GetParam(), pixelType, text, typeMode, followByEnter);
  }

  std::string GetInputText() {
    return TypeToolJavaScriptTestBase::GetInputText(/*selector=*/GetParam());
  }

  void SetInputText(const std::string& text) {
    TypeToolJavaScriptTestBase::SetInputText(/*selector=*/GetParam(), text);
  }
};

TEST_P(TypeToolJavaScriptTest, TypeByCoordinate_Success) {
  NSDictionary* result =
      TypeByCoordinate(/*pixelType=*/1, /*text=*/"hello", /*typeMode=*/3,
                       /*followByEnter=*/false);

  EXPECT_EQ([result[@"resultCode"] intValue],
            static_cast<int>(TypeToolResultCode::kOk));
  EXPECT_EQ(GetInputText(), "hello");
  EXPECT_EQ(GetCapturedEvents(), ExpectedEvents());
  EXPECT_FALSE(IsFormSubmitted());
}

TEST_P(TypeToolJavaScriptTest, TypeByNodeId_Success) {
  id nodeIdResult = web::test::ExecuteJavaScript(
      web_view(), base::SysUTF8ToNSString(base::StringPrintf(R"(
        var el = document.querySelector('%s');
        __gCrWeb.getRegisteredApi('dom_node_ids_test')
                .getFunction('getOrCreateNodeId')(el);
      )",
                                                             GetParam())));
  int nodeId = [nodeIdResult intValue];

  NSDictionary* result = TypeByNodeId(nodeId, /*text=*/"world", /*typeMode=*/3,
                                      /*followByEnter=*/false);

  EXPECT_EQ([result[@"resultCode"] intValue],
            static_cast<int>(TypeToolResultCode::kOk));
  EXPECT_EQ(GetInputText(), "world");
  EXPECT_EQ(GetCapturedEvents(), ExpectedEvents());
  EXPECT_FALSE(IsFormSubmitted());
}

TEST_P(TypeToolJavaScriptTest, TypeMode_Append) {
  SetInputText(/*text=*/"hello-");

  TypeByCoordinate(/*pixelType=*/1, /*text=*/"world", /*typeMode=*/3,
                   /*followByEnter=*/false);

  EXPECT_EQ(GetInputText(), "hello-world");
  EXPECT_EQ(GetCapturedEvents(), ExpectedEvents());
}

TEST_P(TypeToolJavaScriptTest, TypeMode_Prepend) {
  SetInputText(/*text=*/"-world");

  TypeByCoordinate(/*pixelType=*/1, /*text=*/"hello", /*typeMode=*/2,
                   /*followByEnter=*/false);

  EXPECT_EQ(GetInputText(), "hello-world");
  EXPECT_EQ(GetCapturedEvents(), ExpectedEvents());
}

TEST_P(TypeToolJavaScriptTest, TypeMode_DeleteExisting) {
  SetInputText(/*text=*/"old text");

  TypeByCoordinate(/*pixelType=*/1, /*text=*/"new text", /*typeMode=*/1,
                   /*followByEnter=*/false);

  EXPECT_EQ(GetInputText(), "new text");
  EXPECT_EQ(GetCapturedEvents(), ExpectedEvents());
}

TEST_P(TypeToolJavaScriptTest, TypeMode_UnknownModeUnsupported) {
  SetInputText(/*text=*/"old text");

  NSDictionary* result =
      TypeByCoordinate(/*pixelType=*/1, /*text=*/"new text", /*typeMode=*/0,
                       /*followByEnter=*/false);

  ASSERT_NE(result, nil);
  EXPECT_EQ([result[@"resultCode"] intValue],
            static_cast<int>(TypeToolResultCode::kInvalidArguments));
  EXPECT_EQ(GetInputText(), "old text");
  EXPECT_TRUE(GetCapturedEvents().empty());
}

TEST_P(TypeToolJavaScriptTest, FollowByEnter) {
  NSDictionary* result =
      TypeByCoordinate(/*pixelType=*/1, /*text=*/"submit", /*typeMode=*/3,
                       /*followByEnter=*/true);

  EXPECT_EQ([result[@"resultCode"] intValue],
            static_cast<int>(TypeToolResultCode::kOk));
  EXPECT_EQ(GetCapturedEvents(), ExpectedEvents(/*followByEnter=*/true));
  EXPECT_EQ(IsFormSubmitted(), std::string_view(GetParam()) == "form > input");
}

TEST_P(TypeToolJavaScriptTest, TargetedElementDisabled_Fails) {
  SetInputText(/*text=*/"old text");
  // Disable the <input>
  (void)web::test::ExecuteJavaScript(
      web_view(),
      base::SysUTF8ToNSString(base::StringPrintf(
          "document.querySelector('%s').disabled = true;", GetParam())));

  NSDictionary* result =
      TypeByCoordinate(/*pixelType=*/1, /*text=*/"new text", /*typeMode=*/3,
                       /*followByEnter=*/false);

  EXPECT_EQ(GetInputText(), "old text");
  EXPECT_EQ(static_cast<TypeToolResultCode>([result[@"resultCode"] intValue]),
            TypeToolResultCode::kElementDisabled);
}

// Test that typing focuses the target element.
TEST_P(TypeToolJavaScriptTest, TypeFocusesTargetElement) {
  NSDictionary* result =
      TypeByCoordinate(/*pixelType=*/1, /*text=*/"hello", /*typeMode=*/3,
                       /*followByEnter=*/false);

  ASSERT_NE(result, nil);
  ASSERT_NE(result[@"resultCode"], nil);
  EXPECT_EQ(static_cast<TypeToolResultCode>([result[@"resultCode"] intValue]),
            TypeToolResultCode::kOk);

  NSNumber* is_active =
      base::apple::ObjCCast<NSNumber>(web::test::ExecuteJavaScript(
          web_view(),
          base::SysUTF8ToNSString(base::StringPrintf(
              R"(document.activeElement === document.querySelector('%s'))",
              GetParam()))));
  ASSERT_NE(is_active, nil);
  EXPECT_TRUE([is_active boolValue]);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    TypeToolJavaScriptTest,
    // These are used by document.querySelector to get the target element.
    ::testing::Values("input",
                      "form > input",
                      "textarea",
                      "div[contenteditable]"),
    // Output the selector for context when debugging.
    [](const ::testing::TestParamInfo<TypeToolJavaScriptTest::ParamType>&
           info) {
      std::string name = info.param;
      if (name == "div[contenteditable]") {
        return std::string("div_contenteditable");
      }
      if (name == "form > input") {
        return std::string("form_input");
      }
      return name;
    });

// Test that text discarded by the element's value sanitizer still reports
// `kOk`. `<input type="number">` sanitizes a non-numeric assignment to the
// empty string, discarding the previous value with it.
TEST_F(TypeToolJavaScriptTestBase, TypeNonNumericIntoNumberInput_ReturnsOk) {
  SetInputText(/*selector=*/"input", /*text=*/"42");
  (void)web::test::ExecuteJavaScript(
      web_view(), @"document.querySelector('input').type = 'number';");

  NSDictionary* result = TypeByCoordinate(
      /*selector=*/"input", /*pixelType=*/1, /*text=*/"abc",
      /*typeMode=*/3, /*followByEnter=*/false);

  ASSERT_NE(result, nil);
  ASSERT_NE(result[@"resultCode"], nil);
  EXPECT_EQ(static_cast<TypeToolResultCode>([result[@"resultCode"] intValue]),
            TypeToolResultCode::kOk);
  EXPECT_EQ(GetInputText("input"), "");
  EXPECT_EQ(GetCapturedEvents(), ExpectedEvents());
}

// Test that targeting a `contentEditable` container wrapping a single-child
// chain (`<div contenteditable="true"><p><span id="leaf">Foo</span></p></div>`)
// unwraps to the leaf `<span>` (ignoring formatting whitespace between tags),
// updates its text without clobbering `<p>` or `<span>`, and focuses the
// editing host.
TEST_F(TypeToolJavaScriptTestBase,
       TypeContentEditableSingleChildChain_UnwrapsWithoutClobbering) {
  (void)web::test::ExecuteJavaScript(web_view(), base::SysUTF8ToNSString(R"(
        document.querySelector('div[contenteditable]').innerHTML = `
          <p>
            <span id="leaf">hello-</span>
          </p>
        `;
      )"));
  NSNumber* node_id_result =
      base::apple::ObjCCast<NSNumber>(web::test::ExecuteJavaScript(
          web_view(), @"__gCrWeb.getRegisteredApi('dom_node_ids_test')"
                      @".getFunction('getOrCreateNodeId')("
                      @"document.querySelector('div[contenteditable]'));"));
  ASSERT_NE(node_id_result, nil);

  NSDictionary<NSString*, id>* result = TypeByNodeId(
      /*nodeId=*/[node_id_result intValue], /*text=*/"world", /*typeMode=*/3,
      /*followByEnter=*/false);

  ASSERT_NE(result, nil);
  ASSERT_NE(result[@"resultCode"], nil);
  EXPECT_EQ(static_cast<TypeToolResultCode>([result[@"resultCode"] intValue]),
            TypeToolResultCode::kOk);
  EXPECT_EQ(GetInputText("div[contenteditable] > p > span#leaf"),
            "hello-world");
  NSNumber* is_active = base::apple::ObjCCast<NSNumber>(
      web::test::ExecuteJavaScript(web_view(), @"document.activeElement === "
                                               @"document.querySelector("
                                               @"'div[contenteditable]');"));
  ASSERT_NE(is_active, nil);
  EXPECT_TRUE([is_active boolValue]);
  EXPECT_EQ(GetCapturedEvents(), ExpectedEvents());
}

// Test that a `contentEditable` element containing a `<br>` placeholder is
// treated as a leaf editable element and succeeds.
TEST_F(TypeToolJavaScriptTestBase,
       TypeContentEditableWithBrPlaceholder_ReturnsOk) {
  (void)web::test::ExecuteJavaScript(
      web_view(),
      @"document.querySelector('div[contenteditable]').innerHTML = '<br>';");

  NSDictionary<NSString*, id>* result = TypeByCoordinate(
      /*selector=*/"div[contenteditable]", /*pixelType=*/1, /*text=*/"typed",
      /*typeMode=*/1, /*followByEnter=*/false);

  ASSERT_NE(result, nil);
  ASSERT_NE(result[@"resultCode"], nil);
  EXPECT_EQ(static_cast<TypeToolResultCode>([result[@"resultCode"] intValue]),
            TypeToolResultCode::kOk);
  EXPECT_EQ(GetInputText("div[contenteditable]"), "typed");
  EXPECT_EQ(GetCapturedEvents(), ExpectedEvents());
}

// Test that targeting a `contentEditable` container wrapping a single `<input>`
// unwraps to the child `<input>`, updates its `.value` without destroying the
// `<input>` element, and returns `kElementDisabled` if the wrapped `<input>` is
// disabled.
TEST_F(TypeToolJavaScriptTestBase,
       TypeContentEditableWrappingInput_TypesIntoInput) {
  (void)web::test::ExecuteJavaScript(
      web_view(), @"document.querySelector('div[contenteditable]').innerHTML = "
                  @"'<input id=\"nested-input\" value=\"start-\">';");
  NSNumber* node_id_result =
      base::apple::ObjCCast<NSNumber>(web::test::ExecuteJavaScript(
          web_view(), @"__gCrWeb.getRegisteredApi('dom_node_ids_test')"
                      @".getFunction('getOrCreateNodeId')("
                      @"document.querySelector('div[contenteditable]'));"));
  ASSERT_NE(node_id_result, nil);

  NSDictionary<NSString*, id>* result = TypeByNodeId(
      /*nodeId=*/[node_id_result intValue], /*text=*/"end", /*typeMode=*/3,
      /*followByEnter=*/false);

  ASSERT_NE(result, nil);
  ASSERT_NE(result[@"resultCode"], nil);
  EXPECT_EQ(static_cast<TypeToolResultCode>([result[@"resultCode"] intValue]),
            TypeToolResultCode::kOk);
  EXPECT_EQ(GetInputText("#nested-input"), "start-end");
  NSNumber* is_active =
      base::apple::ObjCCast<NSNumber>(web::test::ExecuteJavaScript(
          web_view(), @"document.activeElement === "
                      @"document.querySelector('#nested-input');"));
  ASSERT_NE(is_active, nil);
  EXPECT_TRUE([is_active boolValue]);
  EXPECT_EQ(GetCapturedEvents(), ExpectedEvents());

  // When the wrapped `<input>` is disabled, typing into the container returns
  // `kElementDisabled`.
  (void)web::test::ExecuteJavaScript(
      web_view(), @"window.capturedEvents = [];"
                  @"document.querySelector('#nested-input').disabled = true;");
  NSDictionary<NSString*, id>* disabled_result = TypeByNodeId(
      /*nodeId=*/[node_id_result intValue], /*text=*/"blocked", /*typeMode=*/3,
      /*followByEnter=*/false);
  ASSERT_NE(disabled_result, nil);
  ASSERT_NE(disabled_result[@"resultCode"], nil);
  EXPECT_EQ(static_cast<TypeToolResultCode>(
                [disabled_result[@"resultCode"] intValue]),
            TypeToolResultCode::kElementDisabled);
  EXPECT_EQ(GetInputText("#nested-input"), "start-end");
  EXPECT_TRUE(GetCapturedEvents().empty());
}

// Test that targeting a `contentEditable` container with multiple child
// elements returns `kTypeTargetNotFocusable` without clobbering the children.
TEST_F(TypeToolJavaScriptTestBase,
       TypeContentEditableContainerWithMultipleChildren_ReturnsNotFocusable) {
  (void)web::test::ExecuteJavaScript(
      web_view(), @"document.querySelector('div[contenteditable]').innerHTML = "
                  @"'<p id=\"child1\">first</p><p id=\"child2\">second</p>';");
  NSNumber* container_node_id =
      base::apple::ObjCCast<NSNumber>(web::test::ExecuteJavaScript(
          web_view(), @"__gCrWeb.getRegisteredApi('dom_node_ids_test')"
                      @".getFunction('getOrCreateNodeId')("
                      @"document.querySelector('div[contenteditable]'));"));
  ASSERT_NE(container_node_id, nil);

  NSDictionary<NSString*, id>* result = TypeByNodeId(
      /*nodeId=*/[container_node_id intValue], /*text=*/"clobber",
      /*typeMode=*/1, /*followByEnter=*/false);

  ASSERT_NE(result, nil);
  ASSERT_NE(result[@"resultCode"], nil);
  EXPECT_EQ(static_cast<TypeToolResultCode>([result[@"resultCode"] intValue]),
            TypeToolResultCode::kTypeTargetNotFocusable);
  EXPECT_EQ(GetInputText("#child1"), "first");
  EXPECT_EQ(GetInputText("#child2"), "second");
  EXPECT_TRUE(GetCapturedEvents().empty());
}

// Test that targeting a specific editable child inside a multi-child
// `contentEditable` container updates only that child and focuses the root
// editing host.
TEST_F(TypeToolJavaScriptTestBase,
       TypeContentEditableSpecificChild_UpdatesChildAndFocusesHost) {
  (void)web::test::ExecuteJavaScript(
      web_view(), @"document.querySelector('div[contenteditable]').innerHTML = "
                  @"'<p id=\"child1\">first</p><p id=\"child2\">second</p>';");
  NSNumber* child1_node_id =
      base::apple::ObjCCast<NSNumber>(web::test::ExecuteJavaScript(
          web_view(), @"__gCrWeb.getRegisteredApi('dom_node_ids_test')"
                      @".getFunction('getOrCreateNodeId')("
                      @"document.querySelector('#child1'));"));
  ASSERT_NE(child1_node_id, nil);

  NSDictionary<NSString*, id>* result = TypeByNodeId(
      /*nodeId=*/[child1_node_id intValue], /*text=*/"updated",
      /*typeMode=*/1, /*followByEnter=*/false);

  ASSERT_NE(result, nil);
  ASSERT_NE(result[@"resultCode"], nil);
  EXPECT_EQ(static_cast<TypeToolResultCode>([result[@"resultCode"] intValue]),
            TypeToolResultCode::kOk);
  EXPECT_EQ(GetInputText("#child1"), "updated");
  EXPECT_EQ(GetInputText("#child2"), "second");
  NSNumber* is_active = base::apple::ObjCCast<NSNumber>(
      web::test::ExecuteJavaScript(web_view(), @"document.activeElement === "
                                               @"document.querySelector("
                                               @"'div[contenteditable]');"));
  ASSERT_NE(is_active, nil);
  EXPECT_TRUE([is_active boolValue]);
  EXPECT_EQ(GetCapturedEvents(), ExpectedEvents());
}

// Test that targeting a `contentEditable` container that mixes direct
// non-whitespace text with a child element returns `kTypeTargetNotFocusable`
// without clobbering the child element.
TEST_F(TypeToolJavaScriptTestBase,
       TypeContentEditableMixedTextAndChildElement_ReturnsNotFocusable) {
  (void)web::test::ExecuteJavaScript(
      web_view(), @"document.querySelector('div[contenteditable]').innerHTML = "
                  @"'prefix <span id=\"mixed-child\">suffix</span>';");
  NSNumber* container_node_id =
      base::apple::ObjCCast<NSNumber>(web::test::ExecuteJavaScript(
          web_view(), @"__gCrWeb.getRegisteredApi('dom_node_ids_test')"
                      @".getFunction('getOrCreateNodeId')("
                      @"document.querySelector('div[contenteditable]'));"));
  ASSERT_NE(container_node_id, nil);

  NSDictionary<NSString*, id>* result = TypeByNodeId(
      /*nodeId=*/[container_node_id intValue], /*text=*/"clobber",
      /*typeMode=*/1, /*followByEnter=*/false);

  ASSERT_NE(result, nil);
  ASSERT_NE(result[@"resultCode"], nil);
  EXPECT_EQ(static_cast<TypeToolResultCode>([result[@"resultCode"] intValue]),
            TypeToolResultCode::kTypeTargetNotFocusable);
  EXPECT_EQ(GetInputText("#mixed-child"), "suffix");
  EXPECT_TRUE(GetCapturedEvents().empty());
}

// Test that targeting a `contentEditable` container wrapping a child with
// `contenteditable="false"` returns `kTypeTargetNotFocusable` without modifying
// the non-editable child.
TEST_F(TypeToolJavaScriptTestBase,
       TypeContentEditableNonEditableChild_ReturnsNotFocusable) {
  (void)web::test::ExecuteJavaScript(
      web_view(),
      @"document.querySelector('div[contenteditable]').innerHTML = "
      @"'<span id=\"non-editable\" contenteditable=\"false\">locked</span>';");
  NSNumber* container_node_id =
      base::apple::ObjCCast<NSNumber>(web::test::ExecuteJavaScript(
          web_view(), @"__gCrWeb.getRegisteredApi('dom_node_ids_test')"
                      @".getFunction('getOrCreateNodeId')("
                      @"document.querySelector('div[contenteditable]'));"));
  ASSERT_NE(container_node_id, nil);

  NSDictionary<NSString*, id>* result = TypeByNodeId(
      /*nodeId=*/[container_node_id intValue], /*text=*/"clobber",
      /*typeMode=*/1, /*followByEnter=*/false);

  ASSERT_NE(result, nil);
  ASSERT_NE(result[@"resultCode"], nil);
  EXPECT_EQ(static_cast<TypeToolResultCode>([result[@"resultCode"] intValue]),
            TypeToolResultCode::kTypeTargetNotFocusable);
  EXPECT_EQ(GetInputText("#non-editable"), "locked");
  EXPECT_TRUE(GetCapturedEvents().empty());
}

// Tests that typing into a non-text `<input>` (e.g., `type="checkbox"`) inside
// a `<form>` when `followByEnter` is `true` does not submit the form.
TEST_F(TypeToolJavaScriptTestBase,
       FollowByEnter_NonTextInputInForm_DoesNotTriggerSubmit) {
  (void)web::test::ExecuteJavaScript(
      web_view(), @"document.querySelector('form > input').type = 'checkbox';");

  NSDictionary<NSString*, id>* result = TypeByCoordinate(
      /*selector=*/"form > input", /*pixelType=*/1, /*text=*/"submit",
      /*typeMode=*/3, /*followByEnter=*/true);

  ASSERT_NE(result, nil);
  NSNumber* result_code =
      base::apple::ObjCCast<NSNumber>(result[@"resultCode"]);
  ASSERT_NE(result_code, nil);
  EXPECT_EQ(static_cast<TypeToolResultCode>([result_code intValue]),
            TypeToolResultCode::kOk);
  EXPECT_EQ(GetCapturedEvents(), ExpectedEvents(/*followByEnter=*/true));
  EXPECT_FALSE(IsFormSubmitted());
}

// Tests that if `form.requestSubmit()` throws an exception, the exception is
// caught and the tool still returns `kOk`.
TEST_F(TypeToolJavaScriptTestBase,
       FollowByEnter_RequestSubmitThrows_ReturnsOk) {
  (void)web::test::ExecuteJavaScript(
      web_view(), @"(function() {"
                  @"  window.requestSubmitInvoked = false;"
                  @"  document.querySelector('form').requestSubmit = () => {"
                  @"    window.requestSubmitInvoked = true;"
                  @"    throw new DOMException('Failed', 'InvalidStateError');"
                  @"  };"
                  @"})();");

  NSDictionary<NSString*, id>* result = TypeByCoordinate(
      /*selector=*/"form > input", /*pixelType=*/1, /*text=*/"submit",
      /*typeMode=*/3, /*followByEnter=*/true);

  ASSERT_NE(result, nil);
  NSNumber* result_code =
      base::apple::ObjCCast<NSNumber>(result[@"resultCode"]);
  ASSERT_NE(result_code, nil);
  EXPECT_EQ(static_cast<TypeToolResultCode>([result_code intValue]),
            TypeToolResultCode::kOk);
  EXPECT_EQ(GetCapturedEvents(), ExpectedEvents(/*followByEnter=*/true));
  NSNumber* request_submit_invoked =
      base::apple::ObjCCast<NSNumber>(web::test::ExecuteJavaScript(
          web_view(), @"window.requestSubmitInvoked;"));
  ASSERT_NE(request_submit_invoked, nil);
  EXPECT_TRUE([request_submit_invoked boolValue]);
  EXPECT_FALSE(IsFormSubmitted());
}

// Parameterized by the canceled event name ("keydown", "keypress", or
// "beforeinput") to verify that the tool still succeeds on `<input>`.
class TypeToolPreventDefaultTest
    : public TypeToolJavaScriptTestBase,
      public ::testing::WithParamInterface<const char*> {
 protected:
  static constexpr char kInputSelector[] = "form > input";

  const char* canceled_event() const { return GetParam(); }

  // Installs a one-time listener that calls `preventDefault()` on
  // `canceled_event()` and records that it ran. When `after_change` is set,
  // this listener is preceded by a one-time `change` listener, to intercept
  // the Enter sequence that follows the initial typing.
  void CancelNextEvent(bool after_change) {
    std::string listener = base::StringPrintf(
        R"(document.addEventListener('%s', (e) => {
             window.testPreventDefaultInvoked = true;
             e.preventDefault();
           }, {once: true});)",
        canceled_event());
    if (after_change) {
      listener = base::StringPrintf(
          R"(document.addEventListener('change', () => { %s }, {once: true});)",
          listener.c_str());
    }
    (void)web::test::ExecuteJavaScript(
        web_view(),
        base::SysUTF8ToNSString("window.testPreventDefaultInvoked = false;" +
                                listener));
  }

  bool PreventDefaultInvoked() {
    NSNumber* invoked =
        base::apple::ObjCCast<NSNumber>(web::test::ExecuteJavaScript(
            web_view(), @"window.testPreventDefaultInvoked;"));
    return invoked != nil && [invoked boolValue];
  }
};

// Tests that when an event listener calls `preventDefault()` on a cancelable
// typing event, the tool returns `kOk`, leaves the value untouched, and
// suppresses subsequent events.
TEST_P(TypeToolPreventDefaultTest, Type_PreventDefaultCalled_ReturnsOk) {
  CancelNextEvent(/*after_change=*/false);

  NSDictionary* result =
      TypeByCoordinate(/*selector=*/kInputSelector, /*pixelType=*/1,
                       /*text=*/"hello", /*typeMode=*/3,
                       /*followByEnter=*/false);

  ASSERT_NE(result, nil);
  ASSERT_NE(result[@"resultCode"], nil);
  EXPECT_EQ(static_cast<TypeToolResultCode>([result[@"resultCode"] intValue]),
            TypeToolResultCode::kOk);
  // The canceled event suppresses the insertion, so the field stays empty.
  EXPECT_EQ(GetInputText(kInputSelector), "");
  EXPECT_EQ(GetCapturedEvents(),
            ExpectedEventsForCanceledSequence(canceled_event(),
                                              /*is_enter=*/false));
  EXPECT_TRUE(PreventDefaultInvoked());
  EXPECT_FALSE(IsFormSubmitted());
}

// Tests that when an event listener calls `preventDefault()` on a cancelable
// Enter event, the tool returns `kOk`, keeps the typed text, suppresses
// subsequent Enter events per W3C UI Events, and does not submit the form.
TEST_P(TypeToolPreventDefaultTest,
       FollowByEnter_PreventDefaultCalled_ReturnsOk) {
  CancelNextEvent(/*after_change=*/true);

  NSDictionary* result =
      TypeByCoordinate(/*selector=*/kInputSelector, /*pixelType=*/1,
                       /*text=*/"submit", /*typeMode=*/3,
                       /*followByEnter=*/true);

  ASSERT_NE(result, nil);
  ASSERT_NE(result[@"resultCode"], nil);
  EXPECT_EQ(static_cast<TypeToolResultCode>([result[@"resultCode"] intValue]),
            TypeToolResultCode::kOk);
  EXPECT_EQ(GetInputText(kInputSelector), "submit");

  std::vector<EventInfo> expected = ExpectedEvents(/*followByEnter=*/false);
  std::vector<EventInfo> enter_events =
      ExpectedEventsForCanceledSequence(canceled_event(), /*is_enter=*/true);
  expected.reserve(expected.size() + enter_events.size());
  expected.insert(expected.end(), std::make_move_iterator(enter_events.begin()),
                  std::make_move_iterator(enter_events.end()));
  EXPECT_EQ(GetCapturedEvents(), expected);

  EXPECT_TRUE(PreventDefaultInvoked());
  EXPECT_FALSE(IsFormSubmitted());
}

INSTANTIATE_TEST_SUITE_P(
    ,
    TypeToolPreventDefaultTest,
    // These are the events that can be canceled with `preventDefault()`.
    ::testing::Values("keydown", "keypress", "beforeinput"),
    [](const ::testing::TestParamInfo<TypeToolPreventDefaultTest::ParamType>&
           info) { return std::string(info.param); });

// Tests that `type` returns a valid `fieldRendererId` and that calling
// `submitWithEnterFallback` with that ID dispatches the synthetic `Enter`
// sequence and submits the form.
TEST_F(TypeToolJavaScriptTestBase,
       SubmitWithEnterFallback_DispatchesEnterAndSubmitsForm) {
  NSDictionary<NSString*, id>* result = TypeByCoordinate(
      /*selector=*/"form > input", /*pixelType=*/1, /*text=*/"submit",
      /*typeMode=*/3, /*followByEnter=*/false);

  ASSERT_NE(result, nil);
  NSNumber* result_code =
      base::apple::ObjCCast<NSNumber>(result[@"resultCode"]);
  ASSERT_NE(result_code, nil);
  EXPECT_EQ(result_code.intValue, static_cast<int>(TypeToolResultCode::kOk));

  NSNumber* field_renderer_id =
      base::apple::ObjCCast<NSNumber>(result[@"fieldRendererId"]);
  ASSERT_NE(field_renderer_id, nil);
  EXPECT_GT(field_renderer_id.intValue, 0);
  EXPECT_EQ(GetCapturedEvents(), ExpectedEvents(/*followByEnter=*/false));
  EXPECT_FALSE(IsFormSubmitted());

  NSDictionary* fallback_result =
      SubmitWithEnterFallback(field_renderer_id.intValue);
  ASSERT_NE(fallback_result, nil);
  NSNumber* fallback_code =
      base::apple::ObjCCast<NSNumber>(fallback_result[@"resultCode"]);
  ASSERT_NE(fallback_code, nil);
  EXPECT_EQ(fallback_code.intValue, static_cast<int>(TypeToolResultCode::kOk));
  EXPECT_EQ(GetCapturedEvents(), ExpectedEvents(/*followByEnter=*/true));
  EXPECT_TRUE(IsFormSubmitted());
}

// Tests that `submitWithEnterFallback()` returns `kTypeTargetNotElement` when
// called with an unknown `fieldRendererId` or when the typed element has been
// detached from the DOM.
TEST_F(TypeToolJavaScriptTestBase,
       SubmitWithEnterFallback_UnknownOrDetachedElement_ReturnsError) {
  NSDictionary* unknown_result = SubmitWithEnterFallback(999999);
  ASSERT_NE(unknown_result, nil);
  NSNumber* unknown_code =
      base::apple::ObjCCast<NSNumber>(unknown_result[@"resultCode"]);
  ASSERT_NE(unknown_code, nil);
  EXPECT_EQ(unknown_code.intValue,
            static_cast<int>(TypeToolResultCode::kTypeTargetNotElement));

  NSDictionary<NSString*, id>* type_result = TypeByCoordinate(
      /*selector=*/"form > input", /*pixelType=*/1, /*text=*/"submit",
      /*typeMode=*/3, /*followByEnter=*/false);
  ASSERT_NE(type_result, nil);
  NSNumber* field_renderer_id =
      base::apple::ObjCCast<NSNumber>(type_result[@"fieldRendererId"]);
  ASSERT_NE(field_renderer_id, nil);

  (void)web::test::ExecuteJavaScript(
      web_view(), @"document.querySelector('form > input').remove();"
                  @"window.capturedEvents = [];");

  NSDictionary* detached_result =
      SubmitWithEnterFallback(field_renderer_id.intValue);
  ASSERT_NE(detached_result, nil);
  NSNumber* detached_code =
      base::apple::ObjCCast<NSNumber>(detached_result[@"resultCode"]);
  ASSERT_NE(detached_code, nil);
  EXPECT_EQ(detached_code.intValue,
            static_cast<int>(TypeToolResultCode::kTypeTargetNotElement));
  EXPECT_TRUE(GetCapturedEvents().empty());
  EXPECT_FALSE(IsFormSubmitted());
}

namespace {

constexpr base::FilePath::CharType kShadowDomFixturePath[] =
    FILE_PATH_LITERAL("components/test/data/actor/shadow_dom.html");

// Reads the shared shadow DOM fixture HTML from the test data root. Returns
// `false` if the file cannot be located or read.
bool ReadShadowDomFixtureHtml(std::string* html) {
  base::FilePath test_data_dir;
  if (!base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &test_data_dir)) {
    return false;
  }
  return base::ReadFileToString(test_data_dir.Append(kShadowDomFixturePath),
                                html);
}

// Verifies that `result` is non-nil and carries `expected_code` as its numeric
// `resultCode` entry.
void AssertTypeResultCode(NSDictionary* result,
                          TypeToolResultCode expected_code) {
  ASSERT_NE(result, nil);
  NSNumber* result_code =
      base::apple::ObjCCast<NSNumber>(result[@"resultCode"]);
  ASSERT_NE(result_code, nil);
  EXPECT_EQ(result_code.intValue, static_cast<int>(expected_code));
}

}  // namespace

// Tests that typing by coordinate and submitting via `submitWithEnterFallback`
// inside an open shadow root propagates key and input events to the host with
// `composed: true` while keeping `change` non-composed.
TEST_F(TypeToolJavaScriptTestBase,
       TypeByCoordinate_OpenShadowDom_ComposedEventsExceptChange) {
  std::string html;
  ASSERT_TRUE(ReadShadowDomFixtureHtml(&html));
  ASSERT_TRUE(LoadHtml(base::SysUTF8ToNSString(html)));
  (void)web::test::ExecuteJavaScript(web_view(), @R"(
    (() => {
      window.showSection('type');
      const host = document.getElementById('type-host');
      const input = host.shadowRoot.querySelector('input');
      window.inputChanges = [];
      window.recordEvents(host, [
        'keydown', 'keypress', 'beforeinput', 'input', 'keyup', 'change'
      ]);
      window.recordEvents(input, ['change'], window.inputChanges);
    })();
  )");

  NSDictionary* result = base::apple::ObjCCast<NSDictionary>(
      web::test::ExecuteJavaScript(web_view(), @R"(
        (() => {
          const point = window.centerOf(document.getElementById('type-host'));
          return __gCrWeb.getRegisteredApi('type_tool').getFunction('type')(
              {coordinate: {x: point.x, y: point.y, pixelType: 1}}, 'hello', 1);
        })();
      )"));
  AssertTypeResultCode(result, TypeToolResultCode::kOk);

  NSString* value =
      base::apple::ObjCCast<NSString>(web::test::ExecuteJavaScript(
          web_view(), @"document.getElementById('type-host').shadowRoot"
                      @".querySelector('input').value;"));
  ASSERT_NE(value, nil);
  EXPECT_EQ(base::SysNSStringToUTF8(value), "hello");

  NSNumber* field_renderer_id =
      base::apple::ObjCCast<NSNumber>(result[@"fieldRendererId"]);
  ASSERT_NE(field_renderer_id, nil);
  AssertTypeResultCode(SubmitWithEnterFallback(field_renderer_id.intValue),
                       TypeToolResultCode::kOk);

  NSString* host_events = base::apple::ObjCCast<NSString>(
      web::test::ExecuteJavaScript(web_view(), @"window.eventLog.join(',');"));
  ASSERT_NE(host_events, nil);
  EXPECT_EQ(base::SysNSStringToUTF8(host_events),
            "keydown:true,keypress:true,beforeinput:true,input:true,keyup:true,"
            "keydown:true,keypress:true,beforeinput:true,input:true,"
            "keyup:true");

  NSString* input_changes =
      base::apple::ObjCCast<NSString>(web::test::ExecuteJavaScript(
          web_view(), @"window.inputChanges.join(',');"));
  ASSERT_NE(input_changes, nil);
  EXPECT_EQ(base::SysNSStringToUTF8(input_changes),
            "change:false,change:false");
}

// Tests that `type` rejects unwrapping a `contentEditable` wrapper into a
// `<slot>` and refuses to cross a `ShadowRoot` from a direct shadow `Text` node
// into a `contentEditable` host.
TEST_F(TypeToolJavaScriptTestBase,
       TypeByNodeId_ContentEditableSlotAndShadowText_Rejected) {
  std::string html;
  ASSERT_TRUE(ReadShadowDomFixtureHtml(&html));
  ASSERT_TRUE(LoadHtml(base::SysUTF8ToNSString(html)));
  NSDictionary* node_ids = base::apple::ObjCCast<NSDictionary>(
      web::test::ExecuteJavaScript(web_view(), @R"(
        (() => {
          window.showSection('type');
          const getId = __gCrWeb.getRegisteredApi('dom_node_ids_test')
                            .getFunction('getOrCreateNodeId');
          const editable = document.getElementById('slot-editable-host')
                               .shadowRoot.firstElementChild;
          const shadowText = document.getElementById('contenteditable-host')
                                 .shadowRoot.firstChild;
          return {editable: getId(editable), shadowText: getId(shadowText)};
        })();
      )"));
  ASSERT_NE(node_ids, nil);

  NSNumber* editable_node_id =
      base::apple::ObjCCast<NSNumber>(node_ids[@"editable"]);
  ASSERT_NE(editable_node_id, nil);
  AssertTypeResultCode(TypeByNodeId(editable_node_id.intValue, /*text=*/"x",
                                    /*typeMode=*/1, /*followByEnter=*/false),
                       TypeToolResultCode::kTypeTargetNotFocusable);
  NSString* slot_text =
      base::apple::ObjCCast<NSString>(web::test::ExecuteJavaScript(
          web_view(),
          @"document.getElementById('slot-editable-host').shadowRoot"
          @".querySelector('slot').textContent;"));
  ASSERT_NE(slot_text, nil);
  EXPECT_EQ(base::SysNSStringToUTF8(slot_text), "fallback");

  NSNumber* shadow_text_node_id =
      base::apple::ObjCCast<NSNumber>(node_ids[@"shadowText"]);
  ASSERT_NE(shadow_text_node_id, nil);
  AssertTypeResultCode(TypeByNodeId(shadow_text_node_id.intValue, /*text=*/"x",
                                    /*typeMode=*/1, /*followByEnter=*/false),
                       TypeToolResultCode::kTypeTargetNotElement);
  NSString* host_text =
      base::apple::ObjCCast<NSString>(web::test::ExecuteJavaScript(
          web_view(),
          @"document.getElementById('contenteditable-host').textContent;"));
  ASSERT_NE(host_text, nil);
  EXPECT_EQ(base::SysNSStringToUTF8(host_text), "light");
}

}  // namespace actor
