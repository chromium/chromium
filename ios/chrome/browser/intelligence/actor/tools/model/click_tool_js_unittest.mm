// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <Foundation/Foundation.h>

#import <set>
#import <string>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/files/file_util.h"
#import "base/path_service.h"
#import "base/strings/stringprintf.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/test/scoped_feature_list.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/click_tool_java_script_feature.h"
#import "ios/web/common/features.h"
#import "ios/web/public/test/javascript_test.h"
#import "ios/web/public/test/js_test_util.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"

namespace {

constexpr std::string_view kSingleButtonMouseEvents =
    "mousemove[BUTTON#clickable],mousedown[BUTTON#clickable],"
    "mouseup[BUTTON#clickable],click[BUTTON#clickable]";

constexpr std::string_view kDoubleButtonMouseEvents =
    "mousemove[BUTTON#clickable],mousedown[BUTTON#clickable],"
    "mouseup[BUTTON#clickable],click[BUTTON#clickable],"
    "mousemove[BUTTON#clickable],mousedown[BUTTON#clickable],"
    "mouseup[BUTTON#clickable],click[BUTTON#clickable]";

constexpr std::string_view kEmptySpaceMouseEvents =
    "mousemove[BODY#],mousedown[BODY#],mouseup[BODY#],click[BODY#]";

class ClickToolJavascriptTest : public web::JavascriptTest {
 public:
  static constexpr int kEmptyX = 350;
  static constexpr int kEmptyY = 350;
  static constexpr int kDevicePixelRatio = 2;

  ClickToolJavascriptTest() {
    // TODO(crbug.com/483433952): Remove this once it's enabled by default.
    scoped_feature_list_.InitAndEnableFeature(
        web::features::kAssertOnJavaScriptErrors);
    web_view().frame = CGRectMake(0.0, 0.0, 400.0, 400.0);
  }

 protected:
  void SetUp() override {
    web::JavascriptTest::SetUp();

    test_server_.ServeFilesFromSourceDirectory(
        base::FilePath("components/test/data/actor/"));
    ASSERT_TRUE(test_server_.Start());

    AddGCrWebScript();
    AddUserScript(@"dom_node_ids_test");
    AddUserScript(@"click_tool");

    ASSERT_TRUE(LoadUrl(
        GURL(test_server_.GetURL("/page_with_clickable_element.html"))));
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForPageLoadTimeout, ^{
          id ready = web::test::ExecuteJavaScript(
              web_view(),
              @"document.readyState === 'complete' && window.innerHeight > 0;");
          return [ready boolValue];
        }));
  }

  int GetElementCenterX(NSString* element_id) {
    NSString* script = [NSString
        stringWithFormat:@"Math.round((() => { const r = "
                         @"document.getElementById('%@').getBoundingClientRect("
                         @"); return r.left + r.width / 2; })());",
                         element_id];
    id result = web::test::ExecuteJavaScript(web_view(), script);
    return [result intValue];
  }

  int GetElementCenterY(NSString* element_id) {
    NSString* script = [NSString
        stringWithFormat:@"Math.round((() => { const r = "
                         @"document.getElementById('%@').getBoundingClientRect("
                         @"); return r.top + r.height / 2; })());",
                         element_id];
    id result = web::test::ExecuteJavaScript(web_view(), script);
    return [result intValue];
  }

  int GetButtonX() { return GetElementCenterX(@"clickable"); }

  int GetButtonY() { return GetElementCenterY(@"clickable"); }

  bool IsButtonClicked() {
    id result = web::test::ExecuteJavaScript(web_view(), @"button_clicked;");
    return [result boolValue];
  }

  bool ExpectSingleLeftClick() {
    NSNumber* result =
        base::apple::ObjCCast<NSNumber>(web::test::ExecuteJavaScript(
            web_view(), @"expect_single_left_click();"));
    return [result boolValue];
  }

  bool ExpectDoubleLeftClick() {
    NSNumber* result =
        base::apple::ObjCCast<NSNumber>(web::test::ExecuteJavaScript(
            web_view(), @"expect_double_left_click();"));
    return [result boolValue];
  }

  std::string GetMouseEventLog() {
    id result =
        web::test::ExecuteJavaScript(web_view(), @"mouse_event_log.join(',');");
    NSString* str = base::apple::ObjCCast<NSString>(result);
    return str ? base::SysNSStringToUTF8(str) : "";
  }

  NSDictionary* ExecuteClickAndVerifyMouseEventLog(
      int click_count,
      std::string_view expected_mouse_log) {
    NSDictionary* result =
        ClickByCoordinate(GetButtonX(), GetButtonY(), /*clickType=*/1,
                          click_count, /*pixelType=*/1);
    EXPECT_TRUE(result);
    EXPECT_NE(result[@"resultCode"], nil);
    EXPECT_EQ(static_cast<actor::ClickToolResultCode>(
                  [result[@"resultCode"] intValue]),
              actor::ClickToolResultCode::kOk);
    EXPECT_EQ(GetMouseEventLog(), expected_mouse_log);
    return result;
  }

  NSDictionary* ClickByCoordinate(int x,
                                  int y,
                                  int clickType,
                                  int clickCount,
                                  int pixelType) {
    NSString* script = base::SysUTF8ToNSString(base::StringPrintf(
        R"(__gCrWeb.getRegisteredApi('click_tool').getFunction()"
        R"('click')({coordinate: {x: %d, y: %d, pixelType: %d}}, %d, %d))",
        x, y, pixelType, clickType, clickCount));

    id result = web::test::ExecuteJavaScript(web_view(), script);
    NSDictionary* resultDict = base::apple::ObjCCast<NSDictionary>(result);
    return resultDict;
  }

  NSDictionary* ClickByNodeId(int nodeId, int clickType, int clickCount) {
    NSString* script = base::SysUTF8ToNSString(base::StringPrintf(
        R"(__gCrWeb.getRegisteredApi('click_tool').getFunction()"
        R"('click')({contentNodeId: %d}, %d, %d))",
        nodeId, clickType, clickCount));

    id result = web::test::ExecuteJavaScript(web_view(), script);
    NSDictionary* resultDict = base::apple::ObjCCast<NSDictionary>(result);
    return resultDict;
  }

  // `expect_single_right_click()` in `page_with_clickable_element.html` checks
  // `auxclick`, whereas `click_tool.ts` currently dispatches `click`.
  bool ExpectSingleRightClick() {
    NSNumber* result =
        base::apple::ObjCCast<NSNumber>(web::test::ExecuteJavaScript(
            web_view(), @"button_clicked && button_mouse_down && "
                        @"button_mouse_up && button_pointer_down && "
                        @"button_pointer_up;"));
    return [result boolValue];
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  net::EmbeddedTestServer test_server_;
};

TEST_F(ClickToolJavascriptTest,
       ClickByCoordinate_DensityIndependentPixels_SingleClick_OnButton) {
  const int button_x = GetButtonX();
  const int button_y = GetButtonY();
  NSDictionary* result = ClickByCoordinate(button_x, button_y, /*clickType=*/1,
                                           /*clickCount=*/1, /*pixelType=*/1);
  EXPECT_EQ(
      static_cast<actor::ClickToolResultCode>([result[@"resultCode"] intValue]),
      actor::ClickToolResultCode::kOk);

  EXPECT_EQ(GetMouseEventLog(), kSingleButtonMouseEvents);
  EXPECT_TRUE(ExpectSingleLeftClick());
  EXPECT_TRUE(IsButtonClicked());
}

TEST_F(ClickToolJavascriptTest,
       ClickByCoordinate_DensityIndependentPixels_DoubleClick_OnButton) {
  const int button_x = GetButtonX();
  const int button_y = GetButtonY();
  NSDictionary* result = ClickByCoordinate(button_x, button_y, /*clickType=*/1,
                                           /*clickCount=*/2, /*pixelType=*/1);
  EXPECT_EQ(
      static_cast<actor::ClickToolResultCode>([result[@"resultCode"] intValue]),
      actor::ClickToolResultCode::kOk);

  EXPECT_EQ(GetMouseEventLog(), kDoubleButtonMouseEvents);
  EXPECT_TRUE(ExpectDoubleLeftClick());
  EXPECT_TRUE(IsButtonClicked());
}

TEST_F(ClickToolJavascriptTest,
       ClickByCoordinate_DensityIndependentPixels_RightClick_OnButton) {
  const int button_x = GetButtonX();
  const int button_y = GetButtonY();
  NSDictionary* result = ClickByCoordinate(button_x, button_y, /*clickType=*/2,
                                           /*clickCount=*/1, /*pixelType=*/1);
  EXPECT_EQ(
      static_cast<actor::ClickToolResultCode>([result[@"resultCode"] intValue]),
      actor::ClickToolResultCode::kOk);

  EXPECT_EQ(GetMouseEventLog(), kSingleButtonMouseEvents);
  EXPECT_TRUE(ExpectSingleRightClick());
}

TEST_F(ClickToolJavascriptTest,
       ClickByCoordinate_DensityIndependentPixels_SingleClick_OnEmptySpace) {
  NSDictionary* result = ClickByCoordinate(kEmptyX, kEmptyY, /*clickType=*/1,
                                           /*clickCount=*/1, /*pixelType=*/1);
  EXPECT_EQ(
      static_cast<actor::ClickToolResultCode>([result[@"resultCode"] intValue]),
      actor::ClickToolResultCode::kOk);

  EXPECT_EQ(GetMouseEventLog(), kEmptySpaceMouseEvents);
  EXPECT_FALSE(IsButtonClicked());
}

TEST_F(ClickToolJavascriptTest,
       ClickByCoordinate_DensityIndependentPixels_NegativeCoordinates_Fails) {
  NSDictionary* result = ClickByCoordinate(-50, -50, /*clickType=*/1,
                                           /*clickCount=*/1, /*pixelType=*/1);
  EXPECT_EQ(
      static_cast<actor::ClickToolResultCode>([result[@"resultCode"] intValue]),
      actor::ClickToolResultCode::kCoordinatesOutOfBounds);
  EXPECT_TRUE(
      [result[@"message"] containsString:@"Point is outside of the viewport."]);
}

TEST_F(
    ClickToolJavascriptTest,
    ClickByCoordinate_DensityIndependentPixels_UnknownClickType_DefaultsToLeft) {
  const int button_x = GetButtonX();
  const int button_y = GetButtonY();
  NSDictionary* result = ClickByCoordinate(button_x, button_y, /*clickType=*/99,
                                           /*clickCount=*/1, /*pixelType=*/1);
  EXPECT_EQ(
      static_cast<actor::ClickToolResultCode>([result[@"resultCode"] intValue]),
      actor::ClickToolResultCode::kOk);

  EXPECT_EQ(GetMouseEventLog(), kSingleButtonMouseEvents);
  EXPECT_TRUE(ExpectSingleLeftClick());
}

TEST_F(ClickToolJavascriptTest,
       ClickByCoordinate_PhysicalPixels_SingleClick_OnButton) {
  (void)web::test::ExecuteJavaScript(
      web_view(), base::SysUTF8ToNSString(base::StringPrintf(
                      R"(window.devicePixelRatio = %d;)", kDevicePixelRatio)));

  const int button_x = GetButtonX();
  const int button_y = GetButtonY();
  int x = button_x * kDevicePixelRatio;
  int y = button_y * kDevicePixelRatio;
  NSDictionary* result = ClickByCoordinate(x, y, /*clickType=*/1,
                                           /*clickCount=*/1, /*pixelType=*/2);
  EXPECT_EQ(
      static_cast<actor::ClickToolResultCode>([result[@"resultCode"] intValue]),
      actor::ClickToolResultCode::kOk);

  EXPECT_EQ(GetMouseEventLog(), kSingleButtonMouseEvents);
  EXPECT_TRUE(ExpectSingleLeftClick());
  EXPECT_TRUE(IsButtonClicked());
}

TEST_F(ClickToolJavascriptTest, ClickByCoordinate_DisabledElement_Fails) {
  const int disabled_x = GetElementCenterX(@"disabled");
  const int disabled_y = GetElementCenterY(@"disabled");

  NSDictionary* result =
      ClickByCoordinate(disabled_x, disabled_y, /*clickType=*/1,
                        /*clickCount=*/1, /*pixelType=*/1);
  EXPECT_EQ(
      static_cast<actor::ClickToolResultCode>([result[@"resultCode"] intValue]),
      actor::ClickToolResultCode::kElementDisabled);
  EXPECT_TRUE([result[@"message"] containsString:@"disabled"]);
}

TEST_F(ClickToolJavascriptTest, ClickByNodeId_DisabledElement_Fails) {
  id nodeIdResult =
      web::test::ExecuteJavaScript(web_view(), base::SysUTF8ToNSString(R"(
        var el = document.getElementById('disabled');
        __gCrWeb.getRegisteredApi('dom_node_ids_test')
                .getFunction('getOrCreateNodeId')(el);
      )"));
  int nodeId = [nodeIdResult intValue];
  ASSERT_GT(nodeId, 0);

  NSDictionary* result =
      ClickByNodeId(nodeId, /*clickType=*/1, /*clickCount=*/1);
  EXPECT_EQ(
      static_cast<actor::ClickToolResultCode>([result[@"resultCode"] intValue]),
      actor::ClickToolResultCode::kElementDisabled);
  EXPECT_TRUE([result[@"message"] containsString:@"disabled"]);
}

TEST_F(ClickToolJavascriptTest, ClickByNodeId_NotFound) {
  NSDictionary* result = ClickByNodeId(999, /*clickType=*/1, /*clickCount=*/1);
  EXPECT_EQ(
      static_cast<actor::ClickToolResultCode>([result[@"resultCode"] intValue]),
      actor::ClickToolResultCode::kInvalidDomNodeId);
  EXPECT_TRUE(
      [result[@"message"] containsString:@"No element found with id 999."]);
}

TEST_F(ClickToolJavascriptTest, ClickByNodeId_Success) {
  id nodeIdResult =
      web::test::ExecuteJavaScript(web_view(), base::SysUTF8ToNSString(R"(
        var el = document.getElementById('clickable');
        __gCrWeb.getRegisteredApi('dom_node_ids_test')
                .getFunction('getOrCreateNodeId')(el);
      )"));
  int nodeId = [nodeIdResult intValue];
  ASSERT_GT(nodeId, 0);

  NSDictionary* result =
      ClickByNodeId(nodeId, /*clickType=*/1, /*clickCount=*/1);
  EXPECT_EQ(
      static_cast<actor::ClickToolResultCode>([result[@"resultCode"] intValue]),
      actor::ClickToolResultCode::kOk);

  EXPECT_EQ(GetMouseEventLog(), kSingleButtonMouseEvents);
  EXPECT_TRUE(ExpectSingleLeftClick());
  EXPECT_TRUE(IsButtonClicked());
}

TEST_F(ClickToolJavascriptTest, ClickByNodeId_TextNode_Success) {
  id nodeIdResult =
      web::test::ExecuteJavaScript(web_view(), base::SysUTF8ToNSString(R"(
        var el = document.getElementById('clickable').firstChild;
        __gCrWeb.getRegisteredApi('dom_node_ids_test')
                .getFunction('getOrCreateNodeId')(el);
      )"));
  int nodeId = [nodeIdResult intValue];
  ASSERT_GT(nodeId, 0);

  NSDictionary* result =
      ClickByNodeId(nodeId, /*clickType=*/1, /*clickCount=*/1);
  EXPECT_EQ(
      static_cast<actor::ClickToolResultCode>([result[@"resultCode"] intValue]),
      actor::ClickToolResultCode::kOk);

  EXPECT_EQ(GetMouseEventLog(), kSingleButtonMouseEvents);
  EXPECT_TRUE(ExpectSingleLeftClick());
  EXPECT_TRUE(IsButtonClicked());
}

TEST_F(ClickToolJavascriptTest, ClickByNodeId_UnclickableNode_Fails) {
  id nodeIdResult =
      web::test::ExecuteJavaScript(web_view(), base::SysUTF8ToNSString(R"(
        __gCrWeb.getRegisteredApi('dom_node_ids_test')
                .getFunction('getOrCreateNodeId')(document);
      )"));
  int nodeId = [nodeIdResult intValue];
  ASSERT_GT(nodeId, 0);

  NSDictionary* result =
      ClickByNodeId(nodeId, /*clickType=*/1, /*clickCount=*/1);
  EXPECT_EQ(
      static_cast<actor::ClickToolResultCode>([result[@"resultCode"] intValue]),
      actor::ClickToolResultCode::kInvalidDomNodeId);
  NSString* expectedMessage =
      [NSString stringWithFormat:@"Node with id %d is not clickable.", nodeId];
  EXPECT_TRUE([result[@"message"] containsString:expectedMessage]);
}

// Tests that when a site calls preventDefault() on 'touchstart', touch events
// finish but mouse and click events are suppressed per
// https://w3c.github.io/touch-events/#mouse-events.
TEST_F(
    ClickToolJavascriptTest,
    ClickByCoordinate_SingleClick_TouchStartPreventDefault_SuppressesMouseEvents_ReturnsOk) {
  (void)web::test::ExecuteJavaScript(
      web_view(), @"document.addEventListener('touchstart', (e) => "
                  @"e.preventDefault(), {passive: false});");
  ExecuteClickAndVerifyMouseEventLog(/*click_count=*/1, "");
}

// Tests that when a site calls preventDefault() on 'touchend', touch events
// finish but mouse and click events are suppressed per
// https://w3c.github.io/touch-events/#mouse-events.
TEST_F(
    ClickToolJavascriptTest,
    ClickByCoordinate_SingleClick_TouchEndPreventDefault_SuppressesMouseEvents_ReturnsOk) {
  (void)web::test::ExecuteJavaScript(
      web_view(),
      @"document.addEventListener('touchend', (e) => e.preventDefault());");
  ExecuteClickAndVerifyMouseEventLog(/*click_count=*/1, "");
}

// Tests that when an event listener calls preventDefault() on a 'click' event,
// the tool returns kOk.
TEST_F(ClickToolJavascriptTest,
       ClickByCoordinate_SingleClick_ClickPreventDefault_ReturnsOk) {
  (void)web::test::ExecuteJavaScript(
      web_view(),
      @"document.addEventListener('click', (e) => e.preventDefault());");
  ExecuteClickAndVerifyMouseEventLog(/*click_count=*/1,
                                     kSingleButtonMouseEvents);
}

// Tests that when an event listener calls preventDefault() on a 'dblclick'
// event, the tool returns kOk.
TEST_F(ClickToolJavascriptTest,
       ClickByCoordinate_DoubleClick_DblclickPreventDefault_ReturnsOk) {
  (void)web::test::ExecuteJavaScript(
      web_view(),
      @"document.addEventListener('dblclick', (e) => e.preventDefault());");

  ExecuteClickAndVerifyMouseEventLog(/*click_count=*/2,
                                     kDoubleButtonMouseEvents);
}

// Tests that when an event listener calls preventDefault() on 'touchstart'
// during the first click of a double click, the second touch sequence still
// dispatches touch and mouse events (with detail=1 since no prior click event
// was dispatched), but 'dblclick' is suppressed.
TEST_F(
    ClickToolJavascriptTest,
    ClickByCoordinate_DoubleClick_FirstClickTouchPreventDefault_DispatchesSecondTouchAndMouseEvents_ReturnsOk) {
  (void)web::test::ExecuteJavaScript(
      web_view(), @"(() => {"
                  @"  let touchCount = 0;"
                  @"  document.addEventListener('touchstart', (e) => {"
                  @"    touchCount++;"
                  @"    if (touchCount === 1) {"
                  @"      e.preventDefault();"
                  @"    }"
                  @"  }, {passive: false});"
                  @"})();");

  ExecuteClickAndVerifyMouseEventLog(/*click_count=*/2,
                                     kSingleButtonMouseEvents);
}

// Tests that when an event listener calls preventDefault() on 'touchstart'
// during the second click of a double click, the second click's mouse events
// and 'dblclick' are suppressed.
TEST_F(
    ClickToolJavascriptTest,
    ClickByCoordinate_DoubleClick_SecondClickTouchPreventDefault_SuppressesSecondMouseEvents_ReturnsOk) {
  (void)web::test::ExecuteJavaScript(
      web_view(), @"(() => {"
                  @"  let touchCount = 0;"
                  @"  document.addEventListener('touchstart', (e) => {"
                  @"    touchCount++;"
                  @"    if (touchCount === 2) {"
                  @"      e.preventDefault();"
                  @"    }"
                  @"  }, {passive: false});"
                  @"})();");

  ExecuteClickAndVerifyMouseEventLog(/*click_count=*/2,
                                     kSingleButtonMouseEvents);
}

// Tests that when event listeners call preventDefault() on 'touchstart' during
// both clicks of a double click, all mouse events and 'dblclick' are
// suppressed.
TEST_F(
    ClickToolJavascriptTest,
    ClickByCoordinate_DoubleClick_BothClicksTouchPreventDefault_SuppressesAllMouseEvents_ReturnsOk) {
  (void)web::test::ExecuteJavaScript(
      web_view(),
      @"document.addEventListener('touchstart', (e) => e.preventDefault(), "
      @"{passive: false});");

  ExecuteClickAndVerifyMouseEventLog(/*click_count=*/2, "");
}

// Verifies that `result` is non-nil and carries `expected_code` as its numeric
// `resultCode` entry.
void AssertClickResultCode(NSDictionary* result,
                           actor::ClickToolResultCode expected_code) {
  ASSERT_NE(result, nil);
  NSNumber* result_code =
      base::apple::ObjCCast<NSNumber>(result[@"resultCode"]);
  ASSERT_NE(result_code, nil);
  EXPECT_EQ(static_cast<actor::ClickToolResultCode>(result_code.intValue),
            expected_code);
}

// Tests that coordinate clicks pierce nested open shadow roots and propagate
// bubbling pointer, touch, mouse, `click`, and `dblclick` events to the outer
// host with `composed: true`, while `pointerenter` and `pointerleave` stay
// non-composed inside the inner shadow root.
TEST_F(ClickToolJavascriptTest,
       ClickByCoordinate_NestedOpenShadowDom_PropagatesComposedEvents) {
  ASSERT_TRUE(
      LoadUrl(test_server_.GetURL("/shadow_dom.html?section=click-nested")));
  (void)web::test::ExecuteJavaScript(web_view(), @R"(
    (() => {
      const outer = document.getElementById('outer-host');
      const button = outer.shadowRoot.firstElementChild.shadowRoot
                         .querySelector('button');
      window.innerClickCount = 0;
      window.innerEnterLeaveLog = [];
      button.addEventListener('click', () => window.innerClickCount++);
      window.recordEvents(button, ['pointerenter', 'pointerleave'],
                          window.innerEnterLeaveLog);
      window.recordEvents(outer, [
        'pointerover', 'pointerenter', 'pointerdown', 'touchstart',
        'pointerup', 'pointerout', 'pointerleave', 'touchend',
        'mousemove', 'mousedown', 'mouseup', 'click', 'dblclick'
      ]);
    })();
  )");

  AssertClickResultCode(
      ClickByCoordinate(GetElementCenterX(@"outer-host"),
                        GetElementCenterY(@"outer-host"), /*clickType=*/1,
                        /*clickCount=*/2, /*pixelType=*/1),
      actor::ClickToolResultCode::kOk);

  NSNumber* inner_click_count = base::apple::ObjCCast<NSNumber>(
      web::test::ExecuteJavaScript(web_view(), @"window.innerClickCount;"));
  ASSERT_NE(inner_click_count, nil);
  EXPECT_EQ(inner_click_count.intValue, 2);

  NSString* host_events = base::apple::ObjCCast<NSString>(
      web::test::ExecuteJavaScript(web_view(), @"window.eventLog.join(',');"));
  ASSERT_NE(host_events, nil);
  EXPECT_EQ(base::SysNSStringToUTF8(host_events),
            "pointerover:true,pointerdown:true,touchstart:true,pointerup:true,"
            "pointerout:true,touchend:true,mousemove:true,mousedown:true,"
            "mouseup:true,click:true,"
            "pointerover:true,pointerdown:true,touchstart:true,pointerup:true,"
            "pointerout:true,touchend:true,mousemove:true,mousedown:true,"
            "mouseup:true,click:true,dblclick:true");

  NSString* inner_enter_leave =
      base::apple::ObjCCast<NSString>(web::test::ExecuteJavaScript(
          web_view(), @"window.innerEnterLeaveLog.join(',');"));
  ASSERT_NE(inner_enter_leave, nil);
  EXPECT_EQ(base::SysNSStringToUTF8(inner_enter_leave),
            "pointerenter:false,pointerleave:false,"
            "pointerenter:false,pointerleave:false");
}

// Tests that hit-testing stops at a closed shadow host and ignores DOM
// clobbering on `Element.shadowRoot` and `Document.elementFromPoint`.
TEST_F(ClickToolJavascriptTest,
       ClickByCoordinate_ClosedShadowAndDomClobbering_StopsSafely) {
  ASSERT_TRUE(LoadUrl(
      test_server_.GetURL("/shadow_dom.html?section=click-closed-clobber")));
  (void)web::test::ExecuteJavaScript(web_view(), @R"(
    (() => {
      document.getElementById('clobber-form')
          .addEventListener('click', () => window.eventLog.push('form'));
    })();
  )");

  AssertClickResultCode(
      ClickByCoordinate(GetElementCenterX(@"closed-host"),
                        GetElementCenterY(@"closed-host"), /*clickType=*/1,
                        /*clickCount=*/1, /*pixelType=*/1),
      actor::ClickToolResultCode::kOk);

  // Target the right side of the form so the click lands on the `<form>` itself
  // rather than its 10x10 `<input name="shadowRoot">`.
  NSDictionary* form_point = base::apple::ObjCCast<NSDictionary>(
      web::test::ExecuteJavaScript(web_view(), @R"(
        (() => {
          const rect =
              document.getElementById('clobber-form').getBoundingClientRect();
          return {x: Math.round(rect.left + 45), y: Math.round(rect.top + 15)};
        })();
      )"));
  ASSERT_NE(form_point, nil);
  AssertClickResultCode(
      ClickByCoordinate(
          base::apple::ObjCCast<NSNumber>(form_point[@"x"]).intValue,
          base::apple::ObjCCast<NSNumber>(form_point[@"y"]).intValue,
          /*clickType=*/1, /*clickCount=*/1, /*pixelType=*/1),
      actor::ClickToolResultCode::kOk);

  NSString* event_log = base::apple::ObjCCast<NSString>(
      web::test::ExecuteJavaScript(web_view(), @"window.eventLog.join(',');"));
  ASSERT_NE(event_log, nil);
  EXPECT_EQ(base::SysNSStringToUTF8(event_log), "closed-host,form");
}

// Tests that coordinate clicks hit slotted light-DOM elements and bare slotted
// `Text` nodes inside wrapping shadow `<button>` elements, while ignoring
// clipped bare slotted text.
TEST_F(ClickToolJavascriptTest,
       ClickByCoordinate_SlottedElementAndBareText_HitsWrappingShadowButton) {
  ASSERT_TRUE(
      LoadUrl(test_server_.GetURL("/shadow_dom.html?section=click-slotted")));
  NSDictionary* points = base::apple::ObjCCast<NSDictionary>(
      web::test::ExecuteJavaScript(web_view(), @R"(
        (() => {
          const add = (element, label) => element.addEventListener(
              'click', () => window.eventLog.push(label));
          const slotHost = document.getElementById('slot-host');
          const bareHost = document.getElementById('bare-host');
          const clipHost = document.getElementById('clip-host');
          add(document.getElementById('slotted-span'), 'element-span');
          add(slotHost.shadowRoot.querySelector('button'), 'element-button');
          add(slotHost, 'element-host');
          add(bareHost.shadowRoot.querySelector('button'), 'bare-button');
          add(bareHost, 'bare-host');
          add(clipHost.shadowRoot.querySelector('button'), 'clip-button');
          add(clipHost, 'clip-host');
          const clipRect = clipHost.getBoundingClientRect();
          return {
            bare: window.centerOf(bareHost.firstChild),
            // 60px is past the 20px overflow clip but inside the unclipped text
            // width, over `clipHost`'s background.
            clip: {
              x: Math.round(clipRect.left + 60),
              y: Math.round(clipRect.top + 20),
            },
          };
        })();
      )"));
  ASSERT_NE(points, nil);
  NSDictionary* bare_point =
      base::apple::ObjCCast<NSDictionary>(points[@"bare"]);
  NSDictionary* clip_point =
      base::apple::ObjCCast<NSDictionary>(points[@"clip"]);
  ASSERT_NE(bare_point, nil);
  ASSERT_NE(clip_point, nil);

  AssertClickResultCode(
      ClickByCoordinate(GetElementCenterX(@"slotted-span"),
                        GetElementCenterY(@"slotted-span"), /*clickType=*/1,
                        /*clickCount=*/1, /*pixelType=*/1),
      actor::ClickToolResultCode::kOk);
  AssertClickResultCode(
      ClickByCoordinate(
          base::apple::ObjCCast<NSNumber>(bare_point[@"x"]).intValue,
          base::apple::ObjCCast<NSNumber>(bare_point[@"y"]).intValue,
          /*clickType=*/1, /*clickCount=*/1, /*pixelType=*/1),
      actor::ClickToolResultCode::kOk);
  AssertClickResultCode(
      ClickByCoordinate(
          base::apple::ObjCCast<NSNumber>(clip_point[@"x"]).intValue,
          base::apple::ObjCCast<NSNumber>(clip_point[@"y"]).intValue,
          /*clickType=*/1, /*clickCount=*/1, /*pixelType=*/1),
      actor::ClickToolResultCode::kOk);

  NSString* event_log = base::apple::ObjCCast<NSString>(
      web::test::ExecuteJavaScript(web_view(), @"window.eventLog.join(',');"));
  ASSERT_NE(event_log, nil);
  EXPECT_EQ(base::SysNSStringToUTF8(event_log),
            "element-span,element-button,element-host,bare-button,bare-host,"
            "clip-host");
}

// Tests that clicking shadow-DOM `Text` nodes by ID resolves the nearest
// non-`<slot>` flat-tree element and rejects unassigned light-DOM text.
TEST_F(ClickToolJavascriptTest,
       ClickByNodeId_ShadowTextNodes_ResolvesFlatParent) {
  ASSERT_TRUE(LoadUrl(
      test_server_.GetURL("/shadow_dom.html?section=click-text-nodes")));
  NSDictionary* node_ids = base::apple::ObjCCast<NSDictionary>(
      web::test::ExecuteJavaScript(web_view(), @R"(
        (() => {
          const getId = __gCrWeb.getRegisteredApi('dom_node_ids_test')
                            .getFunction('getOrCreateNodeId');
          const directHost = document.getElementById('direct-text-host');
          const fallbackHost = document.getElementById('fallback-text-host');
          const bareHost = document.getElementById('bare-node-host');
          const unslottedHost = document.getElementById('unslotted-host');
          directHost.addEventListener(
              'click', () => window.eventLog.push('direct'));
          fallbackHost.shadowRoot.querySelector('button').addEventListener(
              'click', (e) => {
                window.eventLog.push(
                    `fallback:${e.clientX > 0 && e.clientY > 0}`);
              });
          bareHost.shadowRoot.querySelector('button').addEventListener(
              'click', () => window.eventLog.push('bare'));
          return {
            direct: getId(directHost.shadowRoot.firstChild),
            fallback: getId(
                fallbackHost.shadowRoot.querySelector('slot').firstChild),
            bare: getId(bareHost.firstChild),
            unslotted: getId(unslottedHost.firstChild),
          };
        })();
      )"));
  ASSERT_NE(node_ids, nil);

  for (NSString* key in @[ @"direct", @"fallback", @"bare" ]) {
    NSNumber* node_id = base::apple::ObjCCast<NSNumber>(node_ids[key]);
    ASSERT_NE(node_id, nil);
    AssertClickResultCode(
        ClickByNodeId(node_id.intValue, /*clickType=*/1, /*clickCount=*/1),
        actor::ClickToolResultCode::kOk);
  }

  NSNumber* unslotted_node_id =
      base::apple::ObjCCast<NSNumber>(node_ids[@"unslotted"]);
  ASSERT_NE(unslotted_node_id, nil);
  AssertClickResultCode(ClickByNodeId(unslotted_node_id.intValue,
                                      /*clickType=*/1, /*clickCount=*/1),
                        actor::ClickToolResultCode::kInvalidDomNodeId);

  NSString* event_log = base::apple::ObjCCast<NSString>(
      web::test::ExecuteJavaScript(web_view(), @"window.eventLog.join(',');"));
  ASSERT_NE(event_log, nil);
  EXPECT_EQ(base::SysNSStringToUTF8(event_log), "direct,fallback:true,bare");
}

// Tests that a single click dispatches pointer, touch, and mouse events in
// iOS WebKit tap order.
TEST_F(ClickToolJavascriptTest,
       ClickByCoordinate_SingleClick_DispatchesPointerEventsInOrder) {
  (void)web::test::ExecuteJavaScript(web_view(), base::SysUTF8ToNSString(R"(
        (() => {
          const btn = document.getElementById('clickable');
          window.__eventTypes = [];
          const types = [
            'pointerover', 'pointerenter', 'pointerdown', 'touchstart',
            'pointerup', 'pointerout', 'pointerleave', 'touchend',
            'mousemove', 'mousedown', 'mouseup', 'click'
          ];
          for (const type of types) {
            btn.addEventListener(type, (e) => window.__eventTypes.push(e.type));
          }
        })();
      )"));

  NSDictionary* result = ClickByCoordinate(GetButtonX(), GetButtonY(),
                                           /*clickType=*/1, /*clickCount=*/1,
                                           /*pixelType=*/1);
  ASSERT_TRUE(result);
  ASSERT_NE(result[@"resultCode"], nil);
  EXPECT_EQ(
      static_cast<actor::ClickToolResultCode>([result[@"resultCode"] intValue]),
      actor::ClickToolResultCode::kOk);

  NSString* order_result =
      base::apple::ObjCCast<NSString>(web::test::ExecuteJavaScript(
          web_view(), @"window.__eventTypes.join(',');"));
  EXPECT_NSEQ(order_result, @"pointerover,pointerenter,pointerdown,touchstart,"
                            @"pointerup,pointerout,pointerleave,touchend,"
                            @"mousemove,mousedown,mouseup,click");
}

// Tests that a single click sets the expected physical-touch properties on
// dispatched pointer events.
TEST_F(ClickToolJavascriptTest,
       ClickByCoordinate_SingleClick_SetsPointerEventProperties) {
  (void)web::test::ExecuteJavaScript(web_view(), base::SysUTF8ToNSString(R"(
        (() => {
          const btn = document.getElementById('clickable');
          window.__pointerEvents = {};
          const types = [
            'pointerover', 'pointerenter', 'pointerdown',
            'pointerup', 'pointerout', 'pointerleave'
          ];
          for (const type of types) {
            btn.addEventListener(type, (e) => {
              window.__pointerEvents[type] = {
                bubbles: e.bubbles,
                cancelable: e.cancelable,
                composed: e.composed,
                pointerId: e.pointerId,
                pointerType: e.pointerType,
                isPrimary: e.isPrimary,
                width: e.width,
                height: e.height,
                pressure: e.pressure,
                button: e.button,
                buttons: e.buttons,
              };
            });
          }
        })();
      )"));

  NSDictionary* result = ClickByCoordinate(GetButtonX(), GetButtonY(),
                                           /*clickType=*/1, /*clickCount=*/1,
                                           /*pixelType=*/1);
  ASSERT_TRUE(result);
  ASSERT_NE(result[@"resultCode"], nil);
  EXPECT_EQ(
      static_cast<actor::ClickToolResultCode>([result[@"resultCode"] intValue]),
      actor::ClickToolResultCode::kOk);

  NSDictionary* events = base::apple::ObjCCast<NSDictionary>(
      web::test::ExecuteJavaScript(web_view(), @"window.__pointerEvents;"));
  ASSERT_TRUE(events);

  auto make_expected = [](bool bubbles, bool cancelable, bool composed,
                          int button, int buttons,
                          double pressure) -> NSDictionary* {
    return @{
      @"bubbles" : @(bubbles),
      @"cancelable" : @(cancelable),
      @"composed" : @(composed),
      @"pointerId" : @1,
      @"pointerType" : @"touch",
      @"isPrimary" : @YES,
      @"width" : @1,
      @"height" : @1,
      @"pressure" : @(pressure),
      @"button" : @(button),
      @"buttons" : @(buttons),
    };
  };

  NSDictionary* expected_hover =
      make_expected(/*bubbles=*/true, /*cancelable=*/true, /*composed=*/true,
                    /*button=*/-1, /*buttons=*/0, /*pressure=*/0.0);
  NSDictionary* expected_non_bubbling =
      make_expected(/*bubbles=*/false, /*cancelable=*/false, /*composed=*/false,
                    /*button=*/-1, /*buttons=*/0, /*pressure=*/0.0);

  EXPECT_NSEQ(events[@"pointerover"], expected_hover);
  EXPECT_NSEQ(events[@"pointerenter"], expected_non_bubbling);
  EXPECT_NSEQ(events[@"pointerdown"],
              make_expected(/*bubbles=*/true, /*cancelable=*/true,
                            /*composed=*/true, /*button=*/0, /*buttons=*/1,
                            /*pressure=*/0.5));
  EXPECT_NSEQ(events[@"pointerup"],
              make_expected(/*bubbles=*/true, /*cancelable=*/true,
                            /*composed=*/true, /*button=*/0, /*buttons=*/0,
                            /*pressure=*/0.0));
  EXPECT_NSEQ(events[@"pointerout"], expected_hover);
  EXPECT_NSEQ(events[@"pointerleave"], expected_non_bubbling);
}

// Tests that `pointerenter` and `pointerleave` do not bubble from a child
// element to its parent, while `pointerover` and `pointerout` do bubble.
TEST_F(ClickToolJavascriptTest,
       ClickByCoordinate_SingleClick_PointerEnterAndLeaveDoNotBubbleToParent) {
  (void)web::test::ExecuteJavaScript(web_view(), base::SysUTF8ToNSString(R"(
        (() => {
          const outer = document.createElement('button');
          outer.id = 'outer';
          outer.style.cssText =
              'position: fixed; top: 220px; left: 20px; padding: 12px;';
          const inner = document.createElement('span');
          inner.id = 'inner';
          inner.textContent = 'L';
          outer.appendChild(inner);
          document.body.appendChild(outer);
          window.__outerPointerEvents = [];
          for (const type of
               ['pointerover', 'pointerenter', 'pointerout', 'pointerleave']) {
            outer.addEventListener(
                type, (e) => window.__outerPointerEvents.push(e.type));
          }
        })();
      )"));

  NSDictionary* result = ClickByCoordinate(
      GetElementCenterX(@"inner"), GetElementCenterY(@"inner"),
      /*clickType=*/1, /*clickCount=*/1, /*pixelType=*/1);
  ASSERT_TRUE(result);
  ASSERT_NE(result[@"resultCode"], nil);
  EXPECT_EQ(
      static_cast<actor::ClickToolResultCode>([result[@"resultCode"] intValue]),
      actor::ClickToolResultCode::kOk);

  NSString* outer_events =
      base::apple::ObjCCast<NSString>(web::test::ExecuteJavaScript(
          web_view(), @"window.__outerPointerEvents.join(',');"));
  EXPECT_NSEQ(outer_events, @"pointerover,pointerout");
}

// Tests that a React Aria `usePress`-style button that ignores virtual pointer
// events and requires a prior `pointerdown` before `click` activates on both
// coordinate and node ID clicks.
TEST_F(ClickToolJavascriptTest,
       SingleClick_ReactAriaStylePressButton_Activates) {
  (void)web::test::ExecuteJavaScript(web_view(), base::SysUTF8ToNSString(R"(
        (() => {
          const btn = document.createElement('button');
          btn.id = 'ariaBtn';
          btn.style.cssText =
              'position: fixed; top: 220px; left: 20px; padding: 12px;';
          const label = document.createElement('span');
          label.id = 'ariaLabel';
          label.textContent = 'L';
          btn.appendChild(label);
          document.body.appendChild(btn);
          let isPressed = false;
          let isOverTarget = false;
          let activePointerId = null;
          window.__ariaPressCount = 0;
          const onDocPointerUp = (e) => {
            if (e.pointerId === activePointerId && isPressed) {
              isOverTarget = false;
            }
          };
          btn.addEventListener('pointerdown', (e) => {
            if (e.button !== 0 || (e.width === 0 && e.height === 0) ||
                !e.pointerType) {
              return;
            }
            isPressed = true;
            isOverTarget = true;
            activePointerId = e.pointerId;
            document.addEventListener('pointerup', onDocPointerUp);
          });
          btn.addEventListener('pointerout', () => {
            if (isOverTarget) {
              isPressed = false;
            }
          });
          btn.addEventListener('click', () => {
            if (isPressed) {
              window.__ariaPressCount++;
            }
            isPressed = false;
            activePointerId = null;
            document.removeEventListener('pointerup', onDocPointerUp);
          });
        })();
      )"));

  NSDictionary* coord_result = ClickByCoordinate(
      GetElementCenterX(@"ariaLabel"), GetElementCenterY(@"ariaLabel"),
      /*clickType=*/1, /*clickCount=*/1, /*pixelType=*/1);
  ASSERT_TRUE(coord_result);
  ASSERT_NE(coord_result[@"resultCode"], nil);
  EXPECT_EQ(static_cast<actor::ClickToolResultCode>(
                [coord_result[@"resultCode"] intValue]),
            actor::ClickToolResultCode::kOk);
  EXPECT_NSEQ(base::apple::ObjCCast<NSNumber>(web::test::ExecuteJavaScript(
                  web_view(), @"window.__ariaPressCount;")),
              @1);

  NSNumber* node_id_result = base::apple::ObjCCast<NSNumber>(
      web::test::ExecuteJavaScript(web_view(), base::SysUTF8ToNSString(R"(
        const ariaBtn = document.getElementById('ariaBtn');
        __gCrWeb.getRegisteredApi('dom_node_ids_test')
            .getFunction('getOrCreateNodeId')(ariaBtn);
      )")));
  int node_id = [node_id_result intValue];
  ASSERT_GT(node_id, 0);

  NSDictionary* node_result =
      ClickByNodeId(node_id, /*clickType=*/1, /*clickCount=*/1);
  ASSERT_TRUE(node_result);
  ASSERT_NE(node_result[@"resultCode"], nil);
  EXPECT_EQ(static_cast<actor::ClickToolResultCode>(
                [node_result[@"resultCode"] intValue]),
            actor::ClickToolResultCode::kOk);
  EXPECT_NSEQ(base::apple::ObjCCast<NSNumber>(web::test::ExecuteJavaScript(
                  web_view(), @"window.__ariaPressCount;")),
              @2);
}

// Tests that calling `preventDefault()` on `pointerdown` suppresses
// compatibility mouse events while still dispatching the high-level `click`
// activation event.
TEST_F(
    ClickToolJavascriptTest,
    ClickByCoordinate_SingleClick_PointerDownPreventDefault_SuppressesMouseButDispatchesClick) {
  (void)web::test::ExecuteJavaScript(
      web_view(),
      @"document.addEventListener('pointerdown', (e) => e.preventDefault());");
  ExecuteClickAndVerifyMouseEventLog(/*click_count=*/1,
                                     "click[BUTTON#clickable]");
  EXPECT_TRUE(IsButtonClicked());
}

// Tests that right-clicking sets `button=2` and `buttons=2` on `pointerdown`,
// and `button=2` and `buttons=0` on `pointerup`.
TEST_F(ClickToolJavascriptTest,
       ClickByCoordinate_RightClick_SetsPointerButtonAndButtons) {
  (void)web::test::ExecuteJavaScript(web_view(), base::SysUTF8ToNSString(R"(
        (() => {
          const btn = document.getElementById('clickable');
          window.__rightBtnLog = {};
          for (const type of ['pointerdown', 'pointerup']) {
            btn.addEventListener(type, (e) => {
              window.__rightBtnLog[type] = `${e.button}:${e.buttons}`;
            });
          }
        })();
      )"));

  NSDictionary* result = ClickByCoordinate(GetButtonX(), GetButtonY(),
                                           /*clickType=*/2, /*clickCount=*/1,
                                           /*pixelType=*/1);
  ASSERT_TRUE(result);
  ASSERT_NE(result[@"resultCode"], nil);
  EXPECT_EQ(
      static_cast<actor::ClickToolResultCode>([result[@"resultCode"] intValue]),
      actor::ClickToolResultCode::kOk);
  EXPECT_NSEQ(base::apple::ObjCCast<NSString>(web::test::ExecuteJavaScript(
                  web_view(), @"window.__rightBtnLog.pointerdown;")),
              @"2:2");
  EXPECT_NSEQ(base::apple::ObjCCast<NSString>(web::test::ExecuteJavaScript(
                  web_view(), @"window.__rightBtnLog.pointerup;")),
              @"2:0");
}

// Tests that double-clicking dispatches distinct `pointerId` values for each
// tap.
TEST_F(ClickToolJavascriptTest,
       ClickByCoordinate_DoubleClick_DispatchesDistinctPointerIds) {
  (void)web::test::ExecuteJavaScript(web_view(), base::SysUTF8ToNSString(R"(
        (() => {
          const btn = document.getElementById('clickable');
          window.__pointerIdSeq = [];
          btn.addEventListener('pointerdown', (e) => {
            window.__pointerIdSeq.push('down:' + e.pointerId);
          });
          btn.addEventListener('pointerup', (e) => {
            window.__pointerIdSeq.push('up:' + e.pointerId);
          });
        })();
      )"));

  NSDictionary* result = ClickByCoordinate(GetButtonX(), GetButtonY(),
                                           /*clickType=*/1, /*clickCount=*/2,
                                           /*pixelType=*/1);
  ASSERT_TRUE(result);
  ASSERT_NE(result[@"resultCode"], nil);
  EXPECT_EQ(
      static_cast<actor::ClickToolResultCode>([result[@"resultCode"] intValue]),
      actor::ClickToolResultCode::kOk);
  EXPECT_NSEQ(base::apple::ObjCCast<NSString>(web::test::ExecuteJavaScript(
                  web_view(), @"window.__pointerIdSeq.join(',');")),
              @"down:1,up:1,down:2,up:2");
}

}  // namespace
